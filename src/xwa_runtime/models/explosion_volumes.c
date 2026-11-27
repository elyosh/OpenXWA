#include "xwa_runtime/models/explosion_volumes.h"

#include "xwa_runtime/models/mod_files.h"

#include "aeron/aeron.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Modern port module; no original counterpart. */

#define EV_PATH XWA_EXPLOSION_VOLUMES_FOLDER "/explosions.yaml"
#define EV_MAX 8
/* the game moves an explosion to its next frame every 64 ms, and counts at most 255 of them */
#define EV_STEP_SECONDS 0.064
#define EV_MAX_STEPS 255

static struct {
	int                read;
	int                count;
	XwaExplosionVolume entries[EV_MAX];
} g_ev;

static int ev_explosion_group(int group) {
	return (group >= 2000 && group <= 2006) || group == 3000;
}

/* A pack's name is used as a file name: letters, digits, '_' and '-'. */
static int ev_valid_name(const char* name) {
	if (!name || !name[0] || strlen(name) >= sizeof g_ev.entries[0].volume)
		return 0;
	for (const char* c = name; *c; ++c)
		if (!((*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == '_' || *c == '-'))
			return 0;
	return 1;
}

static int ev_fail(const AeronConfigNode* node, const char* message) {
	XwaModFiles_Fatal(EV_PATH, AeronConfigNode_Line(node), message);
	g_ev.count = 0;
	return 0;
}

static int ev_read_entry(const char* key, const AeronConfigNode* value) {
	char*      end   = NULL;
	const long group = strtol(key, &end, 10);
	if (!end || *end || !ev_explosion_group((int)group))
		return ev_fail(value, "each key is an explosion group: 2000 to 2006, or 3000 for the hit sparks");
	for (int i = 0; i < g_ev.count; ++i)
		if (g_ev.entries[i].group == (int)group)
			return ev_fail(value, "a group is listed twice");
	const AeronConfigNode*    volume = AeronConfigNode_MapGet(value, "volume");
	const AeronConfigNode*    sixway = AeronConfigNode_MapGet(value, "sixway");
	const AeronConfigNode*    scale  = AeronConfigNode_MapGet(value, "scale");
	const AeronConfigNode*    speed  = AeronConfigNode_MapGet(value, "speed");
	const char*               name   = AeronConfigNode_String(sixway ? sixway : volume, NULL);
	const AeronConfigNodeType type   = AeronConfigNode_Type(scale);
	const double              factor = AeronConfigNode_Float(scale, 0.0);
	const AeronConfigNodeType stype  = AeronConfigNode_Type(speed);
	const double              rate   = speed ? AeronConfigNode_Float(speed, 0.0) : 1.0;
	if (AeronConfigNode_Type(value) != AERON_CONFIG_MAP || (!volume == !sixway) ||
		AeronConfigNode_MapCount(value) != (size_t)(speed ? 3 : 2) || !ev_valid_name(name) ||
		(type != AERON_CONFIG_INT && type != AERON_CONFIG_FLOAT) || !(factor > 0.0 && factor <= 1000.0))
		return ev_fail(value, "a group needs either `volume`, a pack's name, or `sixway`, a six-way flipbook's name, with only "
							  "letters, digits, _ and -; and `scale`, its largest smoke box over the explosion's extent (above 0, at "
							  "most 1000); a six-way flipbook can also have `speed`");
	if (speed && (volume || (stype != AERON_CONFIG_INT && stype != AERON_CONFIG_FLOAT) || !(rate > 0.0 && rate <= 100.0)))
		return ev_fail(speed, "`speed` is how fast a six-way flipbook plays, 1 as baked: above 0, at most 100");
	XwaExplosionVolume* e = &g_ev.entries[g_ev.count];
	memset(e, 0, sizeof *e);
	e->group  = (int)group;
	e->scale  = (float)factor;
	e->sixway = sixway != NULL;
	e->speed  = (float)rate;
	snprintf(e->volume, sizeof e->volume, "%s", name);
	if (e->sixway) {
		/* its duration as it plays and its pictures' size, from its file */
		char path[160];
		XwaExplosionVolumes_SixwayPath(e, path, sizeof path);
		AeronConfigFile* file = NULL;
		if (XwaModFiles_Load(path, 0, &file) != XWA_MOD_FILE_LOADED)
			return ev_fail(value, "the six-way flipbook, <name>_sixway.yaml beside this file, is missing");
		const AeronConfigNode* root     = AeronConfigFile_Root(file);
		const AeronConfigNode* duration = AeronConfigNode_MapGet(root, "duration_s");
		const AeronConfigNode* pixels   = AeronConfigNode_MapGet(root, "pixels");
		const double           seconds  = AeronConfigNode_Float(duration, 0.0);
		e->pixels                       = (int)AeronConfigNode_Int(pixels, 0);
		const int line                  = AeronConfigNode_Line(!(seconds > 0.0) ? duration : pixels);
		AeronConfigFile_Destroy(file);
		if (!(seconds > 0.0) || e->pixels <= 0) {
			XwaModFiles_Fatal(path, line, "a six-way flipbook needs duration_s and pixels, both above 0");
			g_ev.count = 0;
			return 0;
		}
		const double steps = ceil(seconds / (rate * EV_STEP_SECONDS) - 1e-6);
		if (steps > EV_MAX_STEPS) {
			char message[192];
			snprintf(message, sizeof message,
					 "at this speed the explosion lasts %.0f steps of 64 ms (%.2f s), more than the game's %d (%.1f s)", steps,
					 seconds / rate, EV_MAX_STEPS, EV_MAX_STEPS * EV_STEP_SECONDS);
			return ev_fail(speed ? speed : value, message);
		}
		e->frames = steps < 1 ? 1 : (int)steps;
		++g_ev.count;
		return 1;
	}
	char base[128], path[160];
	XwaExplosionVolumes_FlipbookBase(e, base, sizeof base);
	snprintf(path, sizeof path, "%s.yaml", base);
	AeronConfigFile* flipbook = NULL;
	if (XwaModFiles_Load(path, 0, &flipbook) != XWA_MOD_FILE_LOADED)
		return ev_fail(value, "the volume's flipbook, <volume>_flipbook.yaml beside this file, is missing");
	const AeronConfigNode* brightness = AeronConfigNode_MapGet(AeronConfigFile_Root(flipbook), "volume_brightness");
	e->flipbook_brightness            = (float)AeronConfigNode_Float(brightness, 0.0);
	const int brightness_ok           = !brightness || e->flipbook_brightness > 0.0f;
	AeronConfigFile_Destroy(flipbook);
	if (!brightness_ok) {
		XwaModFiles_Fatal(path, AeronConfigNode_Line(brightness), "volume_brightness is a number above 0");
		g_ev.count = 0;
		return 0;
	}
	++g_ev.count;
	return 1;
}

static void ev_read(void) {
	if (g_ev.read)
		return;
	g_ev.read = 1;
	AeronConfigFile* file = NULL;
	if (XwaModFiles_Load(EV_PATH, 0, &file) != XWA_MOD_FILE_LOADED)
		return;
	const AeronConfigNode* root   = AeronConfigFile_Root(file);
	const AeronConfigNode* groups = AeronConfigNode_MapGet(root, "groups");
	if (AeronConfigNode_MapCount(root) != 1 || AeronConfigNode_Type(groups) != AERON_CONFIG_MAP ||
		AeronConfigNode_MapCount(groups) > EV_MAX)
		ev_fail(groups ? groups : root, "it needs `groups`, a map of explosion groups to their volumes");
	else
		for (size_t i = 0; i < AeronConfigNode_MapCount(groups); ++i)
			if (!ev_read_entry(AeronConfigNode_MapKeyAt(groups, i), AeronConfigNode_MapValueAt(groups, i)))
				break;
	AeronConfigFile_Destroy(file);
}

int XwaExplosionVolumes_Count(void) {
	ev_read();
	return g_ev.count;
}

const XwaExplosionVolume* XwaExplosionVolumes_At(int index) {
	ev_read();
	return index >= 0 && index < g_ev.count ? &g_ev.entries[index] : NULL;
}

const XwaExplosionVolume* XwaExplosionVolumes_Find(int group) {
	ev_read();
	for (int i = 0; i < g_ev.count; ++i)
		if (g_ev.entries[i].group == group)
			return &g_ev.entries[i];
	return NULL;
}

void XwaExplosionVolumes_FlipbookBase(const XwaExplosionVolume* entry, char* path, size_t size) {
	snprintf(path, size, XWA_EXPLOSION_VOLUMES_FOLDER "/%s_flipbook", entry->volume);
}

int XwaExplosionVolumes_IsSixwayGroup(int group) {
	const XwaExplosionVolume* e = XwaExplosionVolumes_Find(group);
	return e != NULL && e->sixway;
}

void XwaExplosionVolumes_SixwayPath(const XwaExplosionVolume* entry, char* path, size_t size) {
	snprintf(path, size, XWA_EXPLOSION_VOLUMES_FOLDER "/%s_sixway.yaml", entry->volume);
}

void XwaExplosionVolumes_Shutdown(void) {
	memset(&g_ev, 0, sizeof g_ev);
}
