/* Writes OpenXWA's stock explosion effects:
 *
 *   xwa_stock_effects --game-data <game folder> --config resources/remaster/config.yaml
 *                     --out resources/remaster/effects/explosion_effects.yaml
 *
 * Each stock effect draws the images of the groups that the original picks from, at the size that the
 * original gives the explosion, with the original's light and lens flare. It keeps the original's timing
 * (`lifetime_ms: images`), so the simulation is the same as without effects. Three things that the original's
 * renderer does are kept as data:
 *   - a sprite's size is per pixel of its images (`per_pixel`), so a mod's bigger images draw bigger;
 *   - the breakup cloud (group 2006) is moved half the ship's length toward the camera, so it shows in
 *     front of the dying ship;
 *   - a sprite stops getting bigger on screen when the camera is closer than twice its extent
 *     (`min_distance`), as the original caps its projected scale at 1024.
 * Left out: the depth bias, the Super Star Destroyer's fixed breakup size, the classic rule for a sprite's
 * first roll, and a sprite's size following the projection scale, which a cockpit's field of view changes.
 *
 * The flames over a dying craft (group 2008) are the stock `dying` rule's effect, `wreck_flames`. Left out
 * there: in the original, the flames turn with the craft's roll, the second one twice as fast as the first,
 * and so on; the images move on once for each fuselage mesh, so they play faster on a model with several; a
 * fuselage part that broke off loses its flame; and in films and multiplayer games every dying craft gets
 * the flames.
 *
 * Where the values come from:
 *   - how many images each group has, from the game's DAT files;
 *   - the game's light law (XwaSnapshotExport_PointLightForObject), sampled image by image and turned into
 *     watts as the HD renderer turns it into a scene light, with the values of config.yaml;
 *   - the lens flare's strengths (flareSpriteOrColor);
 *   - each cause's rules, written down below from the spawn sites: which groups the game picks from, and
 *     the size it gives the explosion. */

#include "aeron/asset/opt_model.h"
#include "aeron/config_file.h"
#include "aeron/vfs.h"
#include "bake_source.h"
#include "xwa/assets/object_type.h"
#include "xwa/assets/object_type_info.h"
#include "xwa/flight/object/laser.h"
#include "xwa/flight/object/object.h"
#include "xwa/render/renderer.h"
#include "xwa_remaster/color.h"
#include "xwa_remaster/ship.h"
#include "xwa_runtime/models/names.h"
#include "xwa_runtime/runtime/flight_task.h"
#include "xwa_runtime/snapshot/snapshot.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The game steps the images of an explosion in the main slots every 16 ticks of 4 ms, and in the local
   transient slots every 8 ticks. */
#define MAIN_STEP_MS 64.0
#define TRANSIENT_STEP_MS 32.0
/* The light of a ring of the Death Star's shockwave lasts until the mission ends: as long as this. */
#define SHOCKWAVE_LIGHT_MS 600000.0
#define MAX_CURVE 16

/* The images of an explosion type's group. */
typedef struct Group {
	int type;
	int number;
	int images;
} Group;

/* The size that the game gives an explosion: `low` to `high` times the length of its source (divided by
   the count of its series when `shared`), or that many game units. */
typedef struct Size {
	int of_source;
	double low, high;
	int shared;
} Size;

/* One of the groups that the game picks from, how likely it is, and the explosion's size with it. */
typedef struct Pick {
	int type;
	double weight;
	Size size;
} Pick;

typedef struct StockEffect {
	const char* name;
	const char* comment;
	int transient; /* in a local transient slot */
	/* drawn this many times the source's length toward the camera (group 2006) */
	double toward_camera;
	int pick_count;
	Pick picks[8];
} StockEffect;

#define SOURCE(l, h) { 1, (l), (h), 0 }
#define SHARED(l, h) { 1, (l), (h), 1 }
#define UNITS(l, h) { 0, (l), (h), 0 }
#define PICK(type, weight, size) { (type), (weight), size }

static const StockEffect kEffects[] = {
	{ "craft_fighter",
	  "a fighter, or another craft that blows up at once: as long as the craft",
	  0,
	  0,
	  4,
	  { PICK(OBJ_ExplosionTextureGroup2000, 1, SOURCE(1, 1)),
		PICK(OBJ_ExplosionTextureGroup2001, 1, SOURCE(1, 1)),
		PICK(OBJ_ExplosionTextureGroup2002, 1, SOURCE(1, 1)),
		PICK(OBJ_ExplosionTextureGroup2003, 1, SOURCE(1, 1)) } },
	{ "craft_small",
	  "a utility craft, a buoy, a pilot or an emplacement: a quarter of its length",
	  0,
	  0,
	  2,
	  { PICK(OBJ_ExplosionTextureGroup2003, 1, SOURCE(0.25, 0.25)),
		PICK(OBJ_ExplosionTextureGroup2004, 1, SOURCE(0.25, 0.25)) } },
	{ "craft_large",
	  "a transport, a freighter, a container, a starship or a station: an eighth of its length",
	  0,
	  0,
	  4,
	  { PICK(OBJ_ExplosionTextureGroup2000, 1, SOURCE(0.125, 0.125)),
		PICK(OBJ_ExplosionTextureGroup2001, 1, SOURCE(0.125, 0.125)),
		PICK(OBJ_ExplosionTextureGroup2002, 1, SOURCE(0.125, 0.125)),
		PICK(OBJ_ExplosionTextureGroup2003, 1, SOURCE(0.125, 0.125)) } },
	{ "rubble",
	  "rubble: half its length",
	  0,
	  0,
	  2,
	  { PICK(OBJ_ExplosionTextureGroup2003, 1, SOURCE(0.5, 0.5)),
		PICK(OBJ_ExplosionTextureGroup2004, 1, SOURCE(0.5, 0.5)) } },
	{ "part",
	  "a part that broke off a craft: as long as its mesh. The original draws nothing: it gives it a size of "
	  "0",
	  0,
	  0,
	  4,
	  { PICK(OBJ_ExplosionTextureGroup2000, 1, SOURCE(1, 1)),
		PICK(OBJ_ExplosionTextureGroup2001, 1, SOURCE(1, 1)),
		PICK(OBJ_ExplosionTextureGroup2002, 1, SOURCE(1, 1)),
		PICK(OBJ_ExplosionTextureGroup2003, 1, SOURCE(1, 1)) } },
	{ "warhead",
	  "a warhead that detonates, or that a shot hits: as long as the warhead",
	  0,
	  0,
	  4,
	  { PICK(OBJ_ExplosionTextureGroup2002, 1, SOURCE(1, 1)),
		PICK(OBJ_ExplosionTextureGroup2003, 1, SOURCE(1, 1)),
		PICK(OBJ_ExplosionTextureGroup2004, 1, SOURCE(1, 1)),
		PICK(OBJ_ExplosionTextureGroup2005, 1, SOURCE(1, 1)) } },
	{ "shot",
	  "a shot that runs out, or a laser that hits a shot: as long as the shot",
	  0,
	  0,
	  1,
	  { PICK(OBJ_SparkTextureGroup3000, 1, SOURCE(1, 1)) } },
	{ "ion_shot",
	  "an ion shot that hits a shot: as long as the shot",
	  0,
	  0,
	  1,
	  { PICK(OBJ_SparkTextureGroup3001, 1, SOURCE(1, 1)) } },
	{ "breakup_cloud",
	  "a dying ship's 1 to 4 explosions along its length, or 6 for the Super Star Destroyer: its length "
	  "divided by "
	  "their count",
	  0,
	  0.5,
	  1,
	  { PICK(OBJ_ExplosionTextureGroup2006, 1, SHARED(1, 1)) } },
	{ "hull_explosion",
	  "a dying ship's explosion at a point of its hull: a sixteenth of its length",
	  0,
	  0,
	  4,
	  { PICK(OBJ_ExplosionTextureGroup2000, 1, SOURCE(0.0625, 0.0625)),
		PICK(OBJ_ExplosionTextureGroup2001, 1, SOURCE(0.0625, 0.0625)),
		PICK(OBJ_ExplosionTextureGroup2002, 1, SOURCE(0.0625, 0.0625)),
		PICK(OBJ_ExplosionTextureGroup2003, 1, SOURCE(0.0625, 0.0625)) } },
	{ "fragment",
	  "a burning fragment thrown off a dying craft or a part",
	  0,
	  0,
	  2,
	  { PICK(OBJ_SparkTextureGroup3002, 1, UNITS(1280, 1280)),
		PICK(OBJ_SparkTextureGroup3003, 1, UNITS(1280, 1280)) } },
	{ "component",
	  "a destroyed component: as long as the component",
	  0,
	  0,
	  4,
	  { PICK(OBJ_ExplosionTextureGroup2001, 1, SOURCE(1, 1)),
		PICK(OBJ_ExplosionTextureGroup2002, 1, SOURCE(1, 1)),
		PICK(OBJ_ExplosionTextureGroup2003, 1, SOURCE(1, 1)),
		PICK(OBJ_ExplosionTextureGroup2004, 1, SOURCE(1, 1)) } },
	{ "warhead_hit",
	  "a warhead that hits a craft",
	  0,
	  0,
	  4,
	  { PICK(OBJ_ExplosionTextureGroup2002, 1, UNITS(2560, 2560)),
		PICK(OBJ_ExplosionTextureGroup2003, 1, UNITS(2560, 2560)),
		PICK(OBJ_ExplosionTextureGroup2004, 1, UNITS(2560, 2560)),
		PICK(OBJ_ExplosionTextureGroup2005, 1, UNITS(2560, 2560)) } },
	{ "warhead_hit_shields",
	  "a warhead that hits a craft's shields: half the size",
	  0,
	  0,
	  4,
	  { PICK(OBJ_ExplosionTextureGroup2002, 1, UNITS(1280, 1280)),
		PICK(OBJ_ExplosionTextureGroup2003, 1, UNITS(1280, 1280)),
		PICK(OBJ_ExplosionTextureGroup2004, 1, UNITS(1280, 1280)),
		PICK(OBJ_ExplosionTextureGroup2005, 1, UNITS(1280, 1280)) } },
	{ "laser_spark",
	  "a laser that hits a hull without shields",
	  1,
	  0,
	  1,
	  { PICK(OBJ_SparkTextureGroup3000, 1, UNITS(1664, 1664)) } },
	{ "mag_pulse_spark",
	  "a mag pulse that hits a craft",
	  1,
	  0,
	  1,
	  { PICK(OBJ_AnimationTextureGroup2007, 1, UNITS(1664, 1664)) } },
	{ "static_hit",
	  "a shot that hits a mine, an asteroid or a Death Star segment",
	  0,
	  0,
	  1,
	  { PICK(OBJ_SparkTextureGroup3000, 1, UNITS(1664, 1664)) } },
	{ "static_hit_ion",
	  "an ion shot that hits a mine, an asteroid or a Death Star segment",
	  0,
	  0,
	  1,
	  { PICK(OBJ_SparkTextureGroup3001, 1, UNITS(1664, 1664)) } },
	{ "static_destroyed",
	  "a shot that destroys a mine or an asteroid",
	  0,
	  0,
	  1,
	  { PICK(OBJ_ExplosionTextureGroup2002, 1, UNITS(2560, 2560)) } },
	{ "emplacement_collision",
	  "an emplacement that hits a craft: four times its length",
	  0,
	  0,
	  4,
	  { PICK(OBJ_ExplosionTextureGroup2002, 1, SOURCE(4, 4)),
		PICK(OBJ_ExplosionTextureGroup2003, 1, SOURCE(4, 4)),
		PICK(OBJ_ExplosionTextureGroup2004, 1, SOURCE(4, 4)),
		PICK(OBJ_ExplosionTextureGroup2005, 1, SOURCE(4, 4)) } },
	{ "chaff",
	  "chaff that a craft drops, when the game doesn't draw it as particles",
	  1,
	  0,
	  1,
	  { PICK(OBJ_ChaffTextureGroup5000, 1, UNITS(-1, -1)) } },
	{ "death_star_node",
	  "a destroyed power node or power source of the Death Star",
	  0,
	  0,
	  5,
	  { PICK(OBJ_ExplosionTextureGroup2000, 1, UNITS(640, 640)),
		PICK(OBJ_ExplosionTextureGroup2001, 1, UNITS(640, 640)),
		PICK(OBJ_ExplosionTextureGroup2002, 1, UNITS(640, 640)),
		PICK(OBJ_ExplosionTextureGroup2003, 1, UNITS(640, 640)),
		PICK(OBJ_ExplosionTextureGroup2004, 1, UNITS(640, 640)) } },
	{ "death_star_reactor_hit",
	  "a shot that hits the Death Star's reactor",
	  0,
	  0,
	  4,
	  { PICK(OBJ_ExplosionTextureGroup2002, 1, UNITS(2560, 2560)),
		PICK(OBJ_ExplosionTextureGroup2006, 1, UNITS(2560, 2560)),
		PICK(OBJ_SparkTextureGroup3000, 1, UNITS(1664, 1664)),
		PICK(OBJ_SparkTextureGroup3001, 1, UNITS(1664, 1664)) } },
	{ "death_star_reactor_blast",
	  "the 36 explosions of the Death Star's reactor. The original makes them grow over time; here each "
	  "picks a "
	  "size in the same range. Two of them, of group 2006, are much larger",
	  0,
	  0,
	  6,
	  { PICK(OBJ_ExplosionTextureGroup2000, 6.8, UNITS(640, 7040)),
		PICK(OBJ_ExplosionTextureGroup2001, 6.8, UNITS(640, 7040)),
		PICK(OBJ_ExplosionTextureGroup2002, 6.8, UNITS(640, 7040)),
		PICK(OBJ_ExplosionTextureGroup2003, 6.8, UNITS(640, 7040)),
		PICK(OBJ_ExplosionTextureGroup2004, 6.8, UNITS(640, 7040)),
		PICK(OBJ_ExplosionTextureGroup2006, 2, UNITS(81920, 179200)) } },
	{ "death_star_shockwave",
	  "a ring of the Death Star's shockwave, with the light of the four rings that don't flicker",
	  0,
	  0,
	  1,
	  { PICK(OBJ_DeathStarIITextureGroup17002, 1, UNITS(-1, -1)) } },
};

/* The explosion types that an explosion without a record can have. */
static const int kUnrecordedTypes[] = {
	OBJ_ExplosionTextureGroup2000, OBJ_ExplosionTextureGroup2001,
	OBJ_ExplosionTextureGroup2002, OBJ_ExplosionTextureGroup2003,
	OBJ_ExplosionTextureGroup2004, OBJ_ExplosionTextureGroup2005,
	OBJ_ExplosionTextureGroup2006, OBJ_SparkTextureGroup3000,
	OBJ_SparkTextureGroup3001,     OBJ_SparkTextureGroup3002,
	OBJ_SparkTextureGroup3003,     OBJ_SparkTextureGroup3004,
	OBJ_AnimationTextureGroup3005, OBJ_AnimationTextureGroup3006_Sprite000,
	OBJ_AnimationTextureGroup2007, OBJ_AnimationTextureGroup2008,
	OBJ_ChaffTextureGroup5000,     OBJ_DeathStarIITextureGroup17002,
};

static Group s_groups[OBJ_Count];
static FILE* s_out;
static int s_failed;
/* from config.yaml: the HD renderer's light calibration, and how much brighter it draws explosion sprites */
static double s_watts_per_intensity;
static double s_sprite_brightness;

static void Fail(const char* message, const char* detail) {
	fprintf(stderr, "xwa_stock_effects: %s%s%s\n", message, detail ? ": " : "", detail ? detail : "");
	s_failed = 1;
}

static const Group* GroupOf(int type) {
	return type > 0 && type < OBJ_Count && s_groups[type].images > 0 ? &s_groups[type] : NULL;
}

/* Reads the images of `type`'s group from the game's DAT files. */
static int ReadGroup(const BakeDatCatalog* catalog, int type) {
	Group* group = &s_groups[type];
	Xwa2dFrameSet frames;
	char error[256] = "";
	group->type = type;
	group->number = g_objectTypes[type].textureGroup;
	if (!BakeSource_LoadDatGroup(catalog, (uint16_t)group->number, &frames, error, sizeof error)) {
		char detail[320];
		snprintf(detail, sizeof detail, "group %d: %s", group->number, error);
		Fail("an image group can't be read", detail);
		return 0;
	}
	group->images = frames.count;
	Xwa2dFrameSet_Free(&frames);
	return 1;
}

/* Turns `config.yaml`'s values into the factors that the effects need. */
static int ReadConfig(const char* path) {
	char folder[1024];
	snprintf(folder, sizeof folder, "%s", path);
	char* slash = strrchr(folder, '/');
	const char* name = slash ? slash + 1 : path;
	if (slash)
		*slash = '\0';
	else
		snprintf(folder, sizeof folder, ".");
	AeronVfsConfig cfg;
	memset(&cfg, 0, sizeof cfg);
	cfg.org_name = "xwa";
	cfg.app_name = "xwa_stock_effects";
	cfg.asset_root = folder;
	AeronVfs* vfs = AeronVfs_Create(&cfg);
	AeronConfigFile* file = NULL;
	AeronConfigError error;
	memset(&error, 0, sizeof error);
	if (!vfs || !AeronConfigFile_LoadYamlEx(vfs, AERON_VFS_ROOT_ASSET, name, &file, &error)) {
		Fail("the configuration can't be read", path);
		AeronVfs_Destroy(vfs);
		return 0;
	}
	const double match_m = AeronConfigFile_GetFloat(file, "point_lights.match_distance_m", 0.0);
	const double illuminance = AeronConfigFile_GetFloat(file, "classic_lighting.illuminance", 0.0);
	s_sprite_brightness = AeronConfigFile_GetFloat(file, "effects.explosion_genus_emissive_strength", 0.0);
	AeronConfigFile_Destroy(file);
	AeronVfs_Destroy(vfs);
	if (!(match_m > 0.0) || !(illuminance > 0.0) || !(s_sprite_brightness > 0.0)) {
		Fail("the configuration lacks point_lights.match_distance_m, classic_lighting.illuminance or "
			 "effects.explosion_genus_emissive_strength",
			 path);
		return 0;
	}
	/* The HD renderer makes a classic light of intensity I a scene light of I * 0.5 * D * U * G
	   (XwaRemasterShip_ScenePointLight), and a light of P watts one of P / (4 pi) * U^2
	   (AeronScene_FlightLight): they're the same for P = I * 2 pi * D * G / U. */
	s_watts_per_intensity = 2.0 * M_PI * match_m * illuminance / AERON_OPT_UNITS_PER_METER;
	return 1;
}

/* How wide an image is per pixel, in game units, for an extent of 1: the original draws an image `width`
   pixels wide as width * 8 * extent / the projection scale (XwaRemasterFlight_ClassicBillboardBaseSize). */
static double WidthPerPixel(void) { return 8.0 / (double)XWA_FLIGHT_SCREEN_PROJ_SCALE; }

static void WriteNumber(double value) {
	char text[64];
	snprintf(text, sizeof text, "%.6g", value);
	fputs(text, s_out);
}

/* Writes `factor` times the explosion's size (its extent) as a length: of the source's length, or in metres.
   With `per_pixel`, per pixel of the images, as a sprite's size is. */
static void WriteLength(const Group* group, const Size* size, double factor, int per_pixel) {
	double low = size->low, high = size->high;
	if (!size->of_source && low < 0.0)
		low = high = (double)g_objectTypes[group->type].maxBoundsExtent; /* the type's own size */
	low *= factor, high *= factor;
	if (size->of_source) {
		fputs(size->shared ? "{of: source, shared: true, scale: " : "{of: source, scale: ", s_out);
	} else {
		fputs("{metres: ", s_out);
		low /= AERON_OPT_UNITS_PER_METER, high /= AERON_OPT_UNITS_PER_METER;
	}
	if (high > low) {
		fputs("[", s_out);
		WriteNumber(low);
		fputs(", ", s_out);
		WriteNumber(high);
		fputs("]", s_out);
	} else {
		WriteNumber(low);
	}
	fputs(per_pixel ? ", per_pixel: true}" : "}", s_out);
}

static void WriteSize(const Group* group, const Size* size) { WriteLength(group, size, WidthPerPixel(), 1); }

/* The light of `type`'s explosions, sampled image by image: a curve of watts, and the watts that grow with
   the explosion's size. Returns 0 when the type gives no light. */
typedef struct Light {
	int count;
	double ms[64], watts[64];
	float rgb[3];
	double watts_per_metre;
} Light;

static int SampleLight(int type, int image, int extent, float rgb[3], double* intensity) {
	float value = 0.0f;
	int cull = 0;
	/* a shockwave ring's light value: the four that don't flicker have 1000 */
	if (!XwaSnapshotExport_PointLightForObject(type, GENUS_Explosion, image, 1000, extent, 256, rgb, &value,
											   &cull) ||
		!(value > 0.0f))
		return 0;
	*intensity = value;
	return 1;
}

static int ReadLight(const Group* group, double step_ms, Light* light) {
	memset(light, 0, sizeof *light);
	const int loops = (g_objectTypes[group->type].flags & OBJECT_TYPE_FLAG_ANIMATION_LOOPS) != 0;
	double values[64];
	int first = 0, last = 0;
	float rgb[3];
	for (int image = 1; image < 64; ++image) {
		double value;
		if (!SampleLight(group->type, image, 0, rgb, &value)) {
			if (first)
				break;
			continue;
		}
		if (!first) {
			first = image;
			memcpy(light->rgb, rgb, sizeof rgb);
		}
		last = image;
		values[image] = value;
		/* a light that doesn't change with the image lasts as long as the images, or for good */
		if (image == group->images && !loops)
			break;
	}
	if (!first)
		return 0;
	/* the part that grows with the extent */
	double big;
	if (SampleLight(group->type, first, 32000, rgb, &big) && big > values[first]) {
		const double per_extent = (big - values[first]) / 32000.0;
		/* power_w_per_m counts the layer's size before per_pixel: WidthPerPixel units for an extent of 1 */
		light->watts_per_metre =
			s_watts_per_intensity * per_extent * AERON_OPT_UNITS_PER_METER / WidthPerPixel();
	}
	for (int c = 0; c < 3; ++c)
		light->rgb[c] = XwaRemaster_SrgbToLinear(light->rgb[c]);
	/* one point at the start of each image, and one at the end of the last; points between two of the same
	   value are left out */
	double ms[66], watts[66];
	int n = 0;
	const int end = loops ? first : last;
	for (int image = first; image <= end; ++image) {
		ms[n] = (image - 1) * step_ms;
		watts[n++] = values[image] * s_watts_per_intensity;
	}
	ms[n] = loops ? SHOCKWAVE_LIGHT_MS : end * step_ms;
	watts[n] = watts[n - 1];
	++n;
	for (int i = 0; i < n; ++i) {
		const int keep = i == 0 || i == n - 1 || watts[i] != watts[i - 1] || watts[i] != watts[i + 1];
		if (keep) {
			light->ms[light->count] = ms[i];
			light->watts[light->count++] = watts[i];
		}
	}
	if (light->count > MAX_CURVE) {
		char detail[64];
		snprintf(detail, sizeof detail, "group %d", group->number);
		Fail("a light curve has more points than an effect takes", detail);
		return 0;
	}
	return 1;
}

static void WriteLight(const Light* light, const char* indent) {
	fprintf(s_out, "%slight:\n%s  from: curve\n%s  radius_m: ", indent, indent, indent);
	WriteNumber(XWA_SHIP_POINT_LIGHT_RADIUS_M);
	fputs("\n", s_out);
	if (light->watts_per_metre > 0.0) {
		fprintf(s_out, "%s  power_w_per_m: ", indent);
		WriteNumber(light->watts_per_metre);
		fputs("\n", s_out);
	}
	fprintf(s_out, "%s  curve:\n", indent);
	for (int i = 0; i < light->count; ++i) {
		fprintf(s_out, "%s    - [", indent);
		WriteNumber(light->ms[i]);
		fputs(", [", s_out);
		for (int c = 0; c < 3; ++c) {
			WriteNumber(light->rgb[c]);
			fputs(c < 2 ? ", " : "], ", s_out);
		}
		WriteNumber(light->watts[i]);
		fputs("]\n", s_out);
	}
}

/* The lens flare of groups 2001 to 2006 in the main slots: while the explosion is 4 to 9 images before its
   last (flareSpriteOrColor's frames 5 to 0), and closer than 16384 game units (flight_view.c). */
static void WriteFlash(const Group* group, const char* indent) {
	const int last = group->images - 4;
	int start = group->images - 9;
	if (last < 1)
		return;
	if (start < 1)
		start = 1;
	fprintf(s_out, "%s- flash:\n%s    delay_ms: ", indent, indent);
	WriteNumber((start - 1) * MAIN_STEP_MS);
	fprintf(s_out, "\n%s    duration_ms: ", indent);
	WriteNumber((last - start + 1) * MAIN_STEP_MS);
	fprintf(s_out, "\n%s    max_distance_m: ", indent);
	WriteNumber(16384.0 / AERON_OPT_UNITS_PER_METER);
	fprintf(s_out, "\n%s    lens_flare: [", indent);
	for (int image = start; image <= last; ++image) {
		const double strength =
			(double)(((uint32_t)flareSpriteOrColor[group->images - 4 - image] >> 24) & 0xffu) / 255.0;
		const double at = (image - start) * MAIN_STEP_MS;
		fputs(image > start ? ", [" : "[", s_out);
		WriteNumber(at);
		fputs(", ", s_out);
		WriteNumber(strength);
		fputs("], [", s_out);
		WriteNumber(at + MAIN_STEP_MS - 1.0);
		fputs(", ", s_out);
		WriteNumber(strength);
		fputs("]", s_out);
	}
	fputs("]\n", s_out);
}

static void WriteVariant(const Pick* pick, int transient, double toward_camera) {
	const Group* group = GroupOf(pick->type);
	const double step_ms = transient ? TRANSIENT_STEP_MS : MAIN_STEP_MS;
	const int loops = (g_objectTypes[pick->type].flags & OBJECT_TYPE_FLAG_ANIMATION_LOOPS) != 0;
	Light light;
	fputs("      - weight: ", s_out);
	WriteNumber(pick->weight);
	fputs("\n", s_out);
	if (ReadLight(group, step_ms, &light))
		WriteLight(&light, "        ");
	fprintf(s_out, "        layers:\n          - sprite: %d\n            size: ", group->number);
	WriteSize(group, &pick->size);
	/* The original caps a sprite's projected scale at 1024 (fl_object_billboard_geometry), so the sprite
	   stops getting bigger on screen when the camera is closer than twice its extent. */
	fputs("\n            min_distance: ", s_out);
	WriteLength(group, &pick->size, 2.0, 0);
	fputs("\n            frames_per_s: ", s_out);
	WriteNumber(1000.0 / step_ms);
	fputs("\n            color: [", s_out);
	WriteNumber(s_sprite_brightness);
	fputs(", ", s_out);
	WriteNumber(s_sprite_brightness);
	fputs(", ", s_out);
	WriteNumber(s_sprite_brightness);
	fputs("]\n", s_out);
	if (toward_camera > 0.0) {
		fputs("            offset: {along: camera, of: source, scale: ", s_out);
		WriteNumber(toward_camera);
		fputs("}\n", s_out);
	}
	if (loops)
		fputs("            loop: true\n", s_out);
	if (!transient && pick->type >= OBJ_ExplosionTextureGroup2001 &&
		pick->type <= OBJ_ExplosionTextureGroup2006)
		WriteFlash(group, "          ");
}

static void WriteEffect(const char* name, const char* comment, int transient, double toward_camera,
						const Pick* picks, int count) {
	fprintf(s_out, "  %s:\n", name);
	if (comment)
		fprintf(s_out, "    # %s\n", comment);
	fputs("    lifetime_ms: images\n    variants:\n", s_out);
	for (int i = 0; i < count; ++i)
		WriteVariant(&picks[i], transient, toward_camera);
}

/* The flames over a dying craft (Damage_QueueCraftBillboards): one sprite of group 2008 for each fuselage
   mesh, at the craft's centre. The original draws them with a size of 256, which is an explosion's size for
   an extent of the type's maxBoundsExtent / 8. It gives them to 3 dying craft in 8 (GameRand2() <= 0x6000,
   collision.c); the others get smoke, particle effect 1, which the effects don't draw yet. The images move on
   every 16 ticks (FlightObject_UpdateSpecialBehavior) and stop at the last, unless the group loops. The
   flames end when the craft blows up. */
static void WriteWreckFlames(void) {
	const int type = OBJ_AnimationTextureGroup2008;
	const Group* group = GroupOf(type);
	const double extent = (double)g_objectTypes[type].maxBoundsExtent / 8.0;
	const Size size = UNITS(extent, extent);
	fprintf(s_out,
			"  wreck_flames:\n"
			"    # the flames over a dying craft, one sprite per fuselage mesh, on 3 dying craft in 8\n"
			"    variants:\n"
			"      - weight: 3\n"
			"        layers:\n"
			"          - sprite: %d\n"
			"            count: {per_mesh: fuselage}\n"
			"            size: ",
			group->number);
	WriteSize(group, &size);
	fputs("\n            min_distance: ", s_out);
	WriteLength(group, &size, 2.0, 0);
	fputs("\n            frames_per_s: ", s_out);
	WriteNumber(1000.0 / MAIN_STEP_MS);
	/* the explosion sprites' brightness (effects.explosion_genus_emissive_strength), so the flames glow as
	   much as they do */
	fputs("\n            color: [", s_out);
	WriteNumber(s_sprite_brightness);
	fputs(", ", s_out);
	WriteNumber(s_sprite_brightness);
	fputs(", ", s_out);
	WriteNumber(s_sprite_brightness);
	fputs("]\n", s_out);
	if (g_objectTypes[type].flags & OBJECT_TYPE_FLAG_ANIMATION_LOOPS)
		fputs("            loop: true\n", s_out);
	fputs("            linger: false\n      - weight: 5\n        layers: []\n", s_out);
}

static const char* TypeName(int type) { return XwaNames_StockName(&g_xwaObjectTypeNames, type); }

static const char* GenusName(int genus) { return XwaNames_StockName(&g_xwaGenusNames, genus); }

/* A rule with a default effect and no other entry. */
static void WriteSimpleRule(const char* cause, const char* effect) {
	fprintf(s_out, "  %s:\n    default: %s\n    draw_dropped: false\n", cause, effect);
}

static void WriteRules(void) {
	fputs("rules:\n", s_out);
	/* an explosion without a record counts as its own source */
	fputs("  # explosions that were playing when a film from an older OpenXWA starts, by their own type\n"
		  "  unrecorded:\n    type:\n",
		  s_out);
	for (size_t i = 0; i < sizeof kUnrecordedTypes / sizeof kUnrecordedTypes[0]; ++i)
		fprintf(s_out, "      %s: unrecorded_%d\n", TypeName(kUnrecordedTypes[i]),
				g_objectTypes[kUnrecordedTypes[i]].textureGroup);

	fputs("  craft_destroyed:\n    default: craft_fighter\n    genus:\n", s_out);
	static const int small[] = { GENUS_Utility, GENUS_SatelliteBuoy, GENUS_PilotDroid,
								 GENUS_WeaponEmplacement };
	static const int large[] = { GENUS_Transport, GENUS_Freighter, GENUS_Container, GENUS_Starship,
								 GENUS_Platform };
	for (size_t i = 0; i < sizeof small / sizeof small[0]; ++i)
		fprintf(s_out, "      %s: craft_small\n", GenusName(small[i]));
	for (size_t i = 0; i < sizeof large / sizeof large[0]; ++i)
		fprintf(s_out, "      %s: craft_large\n", GenusName(large[i]));
	fputs("    draw_dropped: false\n", s_out);

	WriteSimpleRule("hull_explosion", "hull_explosion");
	WriteSimpleRule("dying_fragment", "fragment");
	WriteSimpleRule("part_fragment", "fragment");
	WriteSimpleRule("breakup_cloud", "breakup_cloud");
	WriteSimpleRule("component_destroyed", "component");
	WriteSimpleRule("part_destroyed", "part");
	WriteSimpleRule("rubble_destroyed", "rubble");
	fputs(
		"  warhead_hit:\n    default: warhead_hit\n    shielded: warhead_hit_shields\n    draw_dropped: false\n",
		s_out);
	WriteSimpleRule("warhead_detonated", "warhead");
	WriteSimpleRule("shot_destroyed", "shot");
	/* a shot that hits a shot counts as its source: a warhead's group is 2002 to 2005, an ion shot's 3001 */
	fputs("  shot_hit_shot:\n    default: shot\n    type:\n", s_out);
	for (int type = OBJ_LaserRebel; type <= OBJ_LaserImperialDS; ++type) {
		if (type == OBJ_ChaffTextureGroup5000)
			continue;
		/* as collide_GetProjectileWarheadClass decides */
		if (laser_GetProjectileWarheadClass((ObjectTypeId)type) > 0)
			fprintf(s_out, "      %s: warhead\n", TypeName(type));
		else if (type == OBJ_LaserIon || type == OBJ_LaserIonTurbo || type == OBJ_WarheadIonPulse)
			fprintf(s_out, "      %s: ion_shot\n", TypeName(type));
	}
	fputs("    draw_dropped: false\n", s_out);
	WriteSimpleRule("laser_spark", "laser_spark");
	WriteSimpleRule("mag_pulse_spark", "mag_pulse_spark");
	fprintf(s_out,
			"  static_hit:\n    default: static_hit\n    weapon:\n      %s: static_hit_ion\n      %s: "
			"static_hit_ion\n"
			"    draw_dropped: false\n",
			XwaNames_StockName(&g_xwaWeaponTypeNames, OBJ_LaserIon),
			XwaNames_StockName(&g_xwaWeaponTypeNames, OBJ_LaserIonTurbo));
	WriteSimpleRule("static_destroyed", "static_destroyed");
	WriteSimpleRule("emplacement_collision", "emplacement_collision");
	WriteSimpleRule("chaff", "chaff");
	WriteSimpleRule("death_star_node", "death_star_node");
	WriteSimpleRule("death_star_reactor_hit", "death_star_reactor_hit");
	WriteSimpleRule("death_star_reactor_blast", "death_star_reactor_blast");
	WriteSimpleRule("death_star_shockwave", "death_star_shockwave");
	/* every dying craft: a model without a fuselage mesh gets no flames */
	fputs("  dying:\n    default: wreck_flames\n", s_out);
}

int main(int argc, char** argv) {
	const char* game_folder = NULL;
	const char* config_path = NULL;
	const char* out_path = NULL;
	for (int i = 1; i + 1 < argc; i += 2) {
		if (strcmp(argv[i], "--game-data") == 0)
			game_folder = argv[i + 1];
		else if (strcmp(argv[i], "--config") == 0)
			config_path = argv[i + 1];
		else if (strcmp(argv[i], "--out") == 0)
			out_path = argv[i + 1];
	}
	if (argc != 7 || !game_folder || !config_path || !out_path) {
		fprintf(stderr,
				"usage: xwa_stock_effects --game-data <game folder> --config <config.yaml> --out <file>\n");
		return 2;
	}
	if (!ReadConfig(config_path))
		return 1;
	AeronVfsConfig cfg;
	memset(&cfg, 0, sizeof cfg);
	cfg.org_name = "xwa";
	cfg.app_name = "xwa_stock_effects";
	cfg.asset_root = game_folder;
	AeronVfs* vfs = AeronVfs_Create(&cfg);
	BakeDatCatalog catalog;
	char error[256] = "";
	if (!vfs ||
		!AeronVfs_SetRootOptions(vfs, AERON_VFS_ROOT_ASSET, AERON_VFS_ROOT_OPTION_CASE_INSENSITIVE_LOOKUP) ||
		!BakeSource_InitDatCatalog(vfs, &catalog, error, sizeof error)) {
		Fail("the game's DAT files can't be read", error);
		AeronVfs_Destroy(vfs);
		return 1;
	}
	for (size_t i = 0; i < sizeof kUnrecordedTypes / sizeof kUnrecordedTypes[0]; ++i)
		(void)ReadGroup(&catalog, kUnrecordedTypes[i]);
	BakeSource_FreeDatCatalog(&catalog);
	AeronVfs_Destroy(vfs);
	if (s_failed)
		return 1;

	s_out = fopen(out_path, "w");
	if (!s_out) {
		Fail("can't write", out_path);
		return 1;
	}
	fputs(
		"# OpenXWA's stock explosion effects and rules. tools/xwa_stock_effects.c writes this file from the\n"
		"# original game's values: don't edit it, run the tool again. The format is the same as a mod's\n"
		"# flight/effects/explosion_effects.yaml (modding/explosions.md). A mod's effect replaces the stock\n"
		"# effect with the same name, and a mod's rule for a cause comes before the stock rule. This file\n"
		"# uses the stock names of object types and weapons, even when a mod renames them.\n"
		"#\n"
		"# Each effect draws the images of the groups that the original game picks from, one variant each,\n"
		"# at the original's size, with its light and lens flare, and keeps its timing (lifetime_ms: "
		"images).\n"
		"effects:\n",
		s_out);
	for (size_t i = 0; i < sizeof kEffects / sizeof kEffects[0]; ++i)
		WriteEffect(kEffects[i].name, kEffects[i].comment, kEffects[i].transient, kEffects[i].toward_camera,
					kEffects[i].picks, kEffects[i].pick_count);
	for (size_t i = 0; i < sizeof kUnrecordedTypes / sizeof kUnrecordedTypes[0]; ++i) {
		const int type = kUnrecordedTypes[i];
		char name[64], comment[128];
		const Pick pick = PICK(type, 1, SOURCE(1, 1));
		snprintf(name, sizeof name, "unrecorded_%d", g_objectTypes[type].textureGroup);
		snprintf(comment, sizeof comment,
				 "an explosion of group %d that was playing when a film from an older OpenXWA starts",
				 g_objectTypes[type].textureGroup);
		WriteEffect(name, comment, 0, type == OBJ_ExplosionTextureGroup2006 ? 0.5 : 0.0, &pick, 1);
	}
	WriteWreckFlames();
	WriteRules();
	if (fclose(s_out) != 0)
		Fail("can't write", out_path);
	return s_failed ? 1 : 0;
}
