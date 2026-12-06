/* Writes OpenXWA's stock effects:
 *
 *   xwa_stock_effects --game-data <game folder> --config resources/remaster/config.yaml
 *                     --out resources/remaster/effects/effects.yaml
 *
 * Each stock effect draws the images of the groups that the original picks from, at the size that the
 * original gives the explosion, with the original's light and lens flare. It keeps the original's timing,
 * so the simulation is the same as without effects: with `lifetime_ms: flipbook` and only image groups, an
 * explosion ends after the last image of the group that the game picked. Three things that the original's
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
 * The original's particles are stock emitters, and the stock effects draw them where the original makes them,
 * with the same odds: see "the classic particles" below.
 *
 * The warheads' trails are ribbon layers of the effects that the `launched` rule gives the warheads: see "the
 * warheads' trails" below. Left out: the original draws a trail's whole width at the distance of its newest
 * point, turns each joint along the newer of its two segments, and adds a point each frame, so its points
 * follow the frame rate.
 *
 * Where the values come from:
 *   - how many images each group has, and how wide they are, from the game's DAT files;
 *   - the game's light law (XwaSnapshotExport_PointLightForObject), sampled image by image and turned into
 *     watts as the HD renderer turns it into a scene light, with the values of config.yaml;
 *   - the lens flare's strengths (flareSpriteOrColor);
 *   - each cause's rules, written down below from the spawn sites: which groups the game picks from, and
 *     the size it gives the explosion;
 *   - the particles' templates and types, written down below from the original's code. */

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
	int widest; /* the widest image's width, in pixels */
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
	group->widest = 0;
	for (int i = 0; i < frames.count; ++i)
		group->widest = frames.frames[i].width > group->widest ? frames.frames[i].width : group->widest;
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

/* Returns how wide an image is per pixel, in game units, for an extent of 1: the original draws an image
   `width` pixels wide as width * 8 * extent / the projection scale
   (XwaRemasterFlight_ClassicBillboardBaseSize). */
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

/* Writes the lens flare of groups 2001 to 2006 in the main slots: while the explosion is 4 to 9 images
   before its last (flareSpriteOrColor's frames 5 to 0), and closer than 16384 game units (flight_view.c). */
static void WriteFlash(const Group* group, const char* indent, int needs_object) {
	const int last = group->images - 4;
	int start = group->images - 9;
	if (last < 1)
		return;
	if (start < 1)
		start = 1;
	fprintf(s_out, "%s- flash:\n", indent);
	if (needs_object)
		fprintf(s_out, "%s    when: {object: true}\n", indent);
	fprintf(s_out, "%s    delay_ms: ", indent);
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

/* ---- the classic particles ----

   The classic particle types become stock emitters, and the stock effects of the causes where the game makes
   them draw them as particles layers. The values come from the original's templates
   (Particle_InitEffectTemplates) and each type's init function (Particle_InitEffectType0 to 12), in the
   emitters' units:
	 - times: ticks of 4 ms;
	 - speeds: a classic speed of 1 is 30 game units per 236 ticks, so 30 * 250 / 236 game units a second, and
   a particle is born that many game units out along its direction;
	 - drag: the damping per 236 ticks, so damping * 250 / 236 a second;
	 - acceleration: per 236 ticks, on a speed already 30 times larger, so a * (250 / 236)^2 game units a
   second squared;
	 - rates: the batch of each 8-tick update, 31.25 updates a second;
	 - sizes: a particle of size s, with its template's billboard multiplier m and an image w pixels wide, is
	   w * s * m / 256 game units wide (the widest image of its group); its size grows by growth * age on each
	   8-tick update, which adds up to growth * a * (a + 8) / 16 at age a, written with power 2;
	 - colours: from sRGB to linear, and the alpha is the opacity.
   Left out: type 11, which never emits; types 7 and 9 shrink through zero and grow again, flipped, as they
   fade, and here they shrink to a twentieth of their size instead; a type 3 effect's particles leave around a
   random direction, and here in every direction; type 5's random disc is across the normal here; type 4's
   spread of 20 to 30 degrees is 25. */

#define TICK_MS 4.0
#define CLASSIC_STEPS_PER_S (250.0 / 236.0)
#define CLASSIC_UPDATES_PER_S 31.25
#define PARTICLE_TEMPLATE_COUNT 13

typedef struct Template {
	double damping, speed, speed_random;
	double start[4], random[4], end[4]; /* alpha, red, green, blue */
	double size, growth, size_random;
	int life, age_random;
	double multiplier; /* the billboard multiplier */
} Template;

/* g_particleEffectTemplates, as Particle_InitEffectTemplates sets them; their pictures are in kParticleTypes
 */
static const Template kTemplates[PARTICLE_TEMPLATE_COUNT] = {
	{ 0.005, 0.85, 0.15, { 1, 1, 1, 1 }, { 0, 0, 0, 0 }, { 1, 1, 1, 1 }, 0.005, 0, 0, 708, 236, 512 },
	{ 0,
	  30,
	  20,
	  { 0.8, 0.9, 0.6, 0.2 },
	  { 0.15, 0.1, 0.25, 0.15 },
	  { 0, 0.2, 0.2, 0.2 },
	  0.085,
	  0.00050847459,
	  0,
	  157,
	  0,
	  512 },
	{ 0.04,
	  0.5,
	  0.03,
	  { 1, 0.8, 0.8, 0.8 },
	  { 0, 0.2, 0.2, 0.2 },
	  { 0, 0, 0, 0 },
	  0.001,
	  0.0000025423728,
	  0,
	  393,
	  275,
	  1664 },
	{ 0.012, 30, 15, { 1, 1, 1, 1 }, { 0, 0, 0, 0 }, { 0.5, 1, 1, 1 }, 0.95, 0, 0.3, 236, 39, 512 },
	{ 0.0025, 40, 20, { 1, 1, 0.7, 0 }, { 0, 0, 0, 0 }, { 0.8, 0, 0, 0 }, 0.075, 0, 0, 629, 157, 2560 },
	{ 0.3, 80, 40, { 1, 1, 1, 1 }, { 0, 0, 0, 0 }, { 1, 1, 1, 1 }, 1.4, 0, 0.6, 393, 39, 512 },
	{ 0.009, 30, 10, { 1, 1, 1, 1 }, { 0, 0, 0, 0 }, { 1, 1, 1, 1 }, 2.0, 0, 1.0, 236, 157, 1024 },
	{ 0.02,
	  12.5,
	  3.5,
	  { 1, 1, 0.7, 0.2 },
	  { 0, 0, 0, 0 },
	  { 0.1, 0.5, 0, 0 },
	  0.25,
	  -0.0025423728,
	  0,
	  78,
	  15,
	  512 },
	{ 0.0025,
	  10,
	  4,
	  { 0.8, 0.9, 0, 0.9 },
	  { 0, 0, 0, 0 },
	  { 0.2, 0, 0, 0 },
	  0.2,
	  0.0000095338992,
	  0,
	  236,
	  78,
	  2664 },
	{ 0.02,
	  12.5,
	  3.5,
	  { 1, 1, 1, 1 },
	  { 0, 0, 0, 0 },
	  { 0, 0.75, 0.75, 0.75 },
	  4.5,
	  -0.031779662,
	  0,
	  78,
	  15,
	  512 },
	{ 0.04, 25, 7, { 1, 1, 1, 1 }, { 0, 0, 0, 0 }, { 0, 1, 1, 1 }, 1.05, 0.0038135592, 0, 78, 0, 1024 },
	{ 0.04,
	  40,
	  5,
	  { 0.75, 0.75, 0.75, 0.75 },
	  { 0, 0.25, 0.25, 0.25 },
	  { 0.2, 0.2, 0.2, 0.2 },
	  0.2,
	  0.0006355932,
	  0,
	  157,
	  0,
	  1664 },
	{ 0.1, 20, 5, { 1, 0.2, 0.8, 1 }, { 0.2, 0.2, 0, 0 }, { 0, 0, 0.5, 0 }, 0.05, 0, 0, 78, 15, 1664 },
};

/* The direction an emitter's particles leave around. */
enum { LEAVE_EVERY_WAY = 0, LEAVE_AFT, LEAVE_UP, LEAVE_NORMAL };

typedef struct ParticleType {
	int type;         /* the classic type */
	const char* name; /* its stock emitter */
	const char* comment;
	int template_index;
	int pictures_type;    /* the object type of its pictures */
	int pictures_choices; /* how many groups it picks from: the object types from pictures_type on */
	/* how much of the group plays over a particle's life: 1 all of it, 0.5 half, 0 only its first picture */
	double play;
	double burst_low, burst_high;
	double batch;               /* particles of each 8-tick update; 0 for a burst */
	double emit_low, emit_high; /* in ticks, -1 for as long as its effect is alive */
	int max_alive;
	int leave;              /* LEAVE_* */
	double cone_a, cone_b;  /* degrees up or down, then sideways; 180 for every direction */
	double acceleration_up; /* in the classic's units */
	double inherit;         /* the share of the emitter's velocity that a particle starts with */
	double disc;            /* the radius of the disc it's born in, in game units; 0 for none */
	double stretch_ms, width;
	const char* light; /* a light of the `lights` section (WriteLights), or NULL */
	const char* trail;
} ParticleType;

/* Each type's init function (Particle_InitEffectType0 to 12), and the stock emitter it becomes. Type 10 is
   the chaff, which the original makes anew on every 8-tick step, each one making 2 batches: as a state, its
   rate is theirs. */
static const ParticleType kParticleTypes[] = {
	{ 0,
	  "debris_chips",
	  "7 to 16 debris chips thrown out at once",
	  3,
	  OBJ_DebrisTextureGroup4000,
	  4,
	  0.5,
	  7,
	  16,
	  0,
	  0,
	  0,
	  16,
	  LEAVE_EVERY_WAY,
	  180,
	  180,
	  0,
	  1,
	  0,
	  0,
	  1,
	  "craft_damage",
	  NULL },
	{ 1,
	  "wreck_smoke",
	  "grey smoke streaming behind a spinning wreck",
	  11,
	  OBJ_AnimationTextureGroup3006_Sprite000,
	  1,
	  0,
	  0,
	  0,
	  2,
	  -1,
	  -1,
	  100,
	  LEAVE_AFT,
	  30,
	  30,
	  0,
	  1,
	  0,
	  0,
	  1,
	  NULL,
	  NULL },
	{ 2,
	  "cockpit_smoke",
	  "faint smoke rising in the cockpit after a hit through the shields",
	  2,
	  OBJ_AnimationTextureGroup3006_Sprite000,
	  1,
	  0,
	  0,
	  0,
	  4,
	  78,
	  78,
	  100,
	  LEAVE_UP,
	  25,
	  25,
	  0.0125,
	  1,
	  0,
	  0,
	  1,
	  "cockpit_smoke",
	  NULL },
	{ 3,
	  "part_sparks",
	  "sparks from a part that broke off, while it lasts",
	  10,
	  OBJ_SparkTextureGroup3004,
	  1,
	  1,
	  0,
	  0,
	  2,
	  -1,
	  -1,
	  25,
	  LEAVE_EVERY_WAY,
	  180,
	  180,
	  0,
	  1,
	  0,
	  0,
	  1,
	  "craft_damage",
	  NULL },
	{ 4,
	  "cockpit_sparks",
	  "a shower of stretched sparks falling in the cockpit after a hit through the shields",
	  0,
	  OBJ_ParticleTextureGroup22007,
	  1,
	  1,
	  0,
	  0,
	  15,
	  47,
	  47,
	  100,
	  LEAVE_UP,
	  25,
	  25,
	  -20,
	  0,
	  0,
	  94,
	  4,
	  "cockpit_sparks",
	  NULL },
	{ 5,
	  "breach_fire",
	  "a narrow jet of fire turning to smoke",
	  1,
	  OBJ_LightingEffectTextureGroup1000,
	  1,
	  0,
	  0,
	  0,
	  5,
	  236,
	  551,
	  100,
	  LEAVE_NORMAL,
	  10,
	  10,
	  0,
	  1,
	  25,
	  0,
	  1,
	  "craft_damage",
	  NULL },
	{ 6,
	  "fighter_cloud",
	  "a cloud of 49 large puffs where a fighter blew up",
	  5,
	  OBJ_ParticleTextureGroup22000,
	  1,
	  1,
	  0,
	  0,
	  10,
	  39,
	  39,
	  49,
	  LEAVE_EVERY_WAY,
	  180,
	  180,
	  0,
	  1,
	  0,
	  0,
	  1,
	  NULL,
	  NULL },
	{ 7,
	  "hit_sparks",
	  "large sparks at a hit point",
	  9,
	  OBJ_SparkTextureGroup3004,
	  1,
	  1,
	  0,
	  0,
	  3,
	  551,
	  551,
	  50,
	  LEAVE_EVERY_WAY,
	  180,
	  180,
	  0,
	  0.75,
	  0,
	  0,
	  1,
	  "craft_damage",
	  NULL },
	{ 8,
	  "burning_fragment",
	  "one burning fragment, yellow to black, with a trail of fire",
	  4,
	  OBJ_SparkTextureGroup3004,
	  1,
	  1,
	  1,
	  1,
	  0,
	  0,
	  0,
	  1,
	  LEAVE_EVERY_WAY,
	  180,
	  180,
	  0,
	  1,
	  0,
	  0,
	  1,
	  "craft_damage",
	  "fragment_trail" },
	{ 9,
	  "fragment_trail",
	  "the trail of fire of a burning fragment",
	  7,
	  OBJ_LightingEffectTextureGroup1000,
	  1,
	  0,
	  0,
	  0,
	  5,
	  394,
	  394,
	  50,
	  LEAVE_EVERY_WAY,
	  180,
	  180,
	  0,
	  0.5,
	  0,
	  0,
	  1,
	  NULL,
	  NULL },
	{ 10,
	  "chaff",
	  "cyan streaks behind a craft that drops chaff",
	  12,
	  OBJ_AnimationTextureGroup3006_Sprite000,
	  1,
	  0,
	  0,
	  0,
	  40,
	  -1,
	  -1,
	  400,
	  LEAVE_EVERY_WAY,
	  180,
	  180,
	  0,
	  0,
	  0,
	  472,
	  1,
	  "craft_damage",
	  NULL },
	{ 12,
	  "flare_glow",
	  "a magenta glow trail behind a flare",
	  8,
	  OBJ_AnimationTextureGroup3006_Sprite000,
	  1,
	  0,
	  0,
	  0,
	  1,
	  -1,
	  -1,
	  50,
	  LEAVE_EVERY_WAY,
	  180,
	  180,
	  0,
	  0.8,
	  0,
	  0,
	  1,
	  "craft_damage",
	  NULL },
};

static void WriteRange(double low, double high) {
	if (high > low) {
		fputs("[", s_out);
		WriteNumber(low);
		fputs(", ", s_out);
		WriteNumber(high);
		fputs("]", s_out);
	} else {
		WriteNumber(low);
	}
}

/* Writes a colour channel and its random part as a range, from sRGB to linear. */
static void WriteChannel(double value, double random) {
	const double low = fmin(fmax(value - random, 0.0), 1.0), high = fmin(fmax(value + random, 0.0), 1.0);
	WriteRange(XwaRemaster_SrgbToLinear((float)low), XwaRemaster_SrgbToLinear((float)high));
}

static void WriteEmitter(const ParticleType* t) {
	const Template* k = &kTemplates[t->template_index];
	const Group* group = GroupOf(t->pictures_type);
	if (!group || group->widest <= 0) {
		Fail("a particle type's pictures can't be read", t->name);
		return;
	}
	fprintf(s_out, "  %s:\n    # type %d: %s\n", t->name, t->type, t->comment);
	if (t->pictures_choices > 1) {
		/* the original picks one group for each effect: each copy of the layer picks one. They play the same
		   share of their pictures over a particle's life, at one size, so the groups must be as wide. */
		fputs("    look: {flipbook: [", s_out);
		for (int c = 0; c < t->pictures_choices; ++c) {
			const Group* choice = GroupOf(t->pictures_type + c);
			if (!choice || choice->widest != group->widest) {
				Fail("a particle type's groups aren't as wide", t->name);
				return;
			}
			fprintf(s_out, c > 0 ? ", %d" : "%d", choice->number);
		}
		fputs("]}\n", s_out);
	} else {
		fprintf(s_out, "    look: {flipbook: %d}\n", group->number);
	}
	if (t->play == 0.0) {
		fputs("    play: {frames_per_s: 0}\n", s_out);
	} else if (t->play != 1.0) {
		fputs("    play: {life: ", s_out);
		WriteNumber(t->play);
		fputs("}\n", s_out);
	}
	if (t->burst_high > 0.0) {
		fputs("    burst: ", s_out);
		WriteRange(t->burst_low, t->burst_high);
		fputs("\n", s_out);
	}
	if (t->batch > 0.0) {
		fputs("    rate_per_s: ", s_out);
		WriteNumber(t->batch * CLASSIC_UPDATES_PER_S);
		fputs("\n", s_out);
	}
	if (t->emit_low < 0.0) {
		fputs("    emit_ms: whole_life\n", s_out);
	} else {
		fputs("    emit_ms: ", s_out);
		WriteRange(t->emit_low * TICK_MS, t->emit_high * TICK_MS);
		fputs("\n", s_out);
	}
	fprintf(s_out, "    max_alive: %d\n", t->max_alive);
	if (t->leave == LEAVE_AFT)
		fputs("    direction: [0, 0, -1]\n", s_out);
	else if (t->leave == LEAVE_UP)
		fputs("    direction: [0, 1, 0]\n", s_out);
	else if (t->leave == LEAVE_NORMAL)
		fputs("    direction: normal\n", s_out);
	if (t->cone_a < 180.0 || t->cone_b < 180.0) {
		fputs("    cone_degrees: [", s_out);
		WriteNumber(t->cone_a);
		fputs(", ", s_out);
		WriteNumber(t->cone_b);
		fputs("]\n", s_out);
	}
	if (t->disc > 0.0) {
		fputs("    spread: {shape: disc, metres: ", s_out);
		WriteNumber(t->disc / AERON_OPT_UNITS_PER_METER);
		fputs("}\n", s_out);
	}
	if (t->inherit != 1.0) {
		fputs("    inherit_velocity: ", s_out);
		WriteNumber(t->inherit);
		fputs("\n", s_out);
	}
	fputs("    lifetime_ms: ", s_out);
	WriteNumber(k->life * TICK_MS);
	fputs("\n", s_out);
	if (k->age_random > 0) {
		fputs("    birth_age_ms: [0, ", s_out);
		WriteNumber(k->age_random * TICK_MS);
		fputs("]\n", s_out);
	}
	const double speed_low = k->speed - k->speed_random, speed_high = k->speed + k->speed_random;
	fputs("    speed_m_per_s: ", s_out);
	WriteRange(speed_low * 30.0 * CLASSIC_STEPS_PER_S / AERON_OPT_UNITS_PER_METER,
			   speed_high * 30.0 * CLASSIC_STEPS_PER_S / AERON_OPT_UNITS_PER_METER);
	fputs("\n    birth_distance_m: ", s_out);
	WriteRange(speed_low / AERON_OPT_UNITS_PER_METER, speed_high / AERON_OPT_UNITS_PER_METER);
	fputs("\n", s_out);
	if (k->damping > 0.0) {
		fputs("    drag_per_s: ", s_out);
		WriteNumber(k->damping * CLASSIC_STEPS_PER_S);
		fputs("\n", s_out);
	}
	if (t->acceleration_up != 0.0) {
		fputs("    acceleration_m_per_s2: [0, ", s_out);
		WriteNumber(t->acceleration_up * CLASSIC_STEPS_PER_S * CLASSIC_STEPS_PER_S /
					AERON_OPT_UNITS_PER_METER);
		fputs(", 0]\n", s_out);
	}
	/* the size: start, and end after the growth of its life */
	const double metres = group->widest * k->multiplier / 256.0 / AERON_OPT_UNITS_PER_METER * t->width;
	const double start_low = fmax(k->size - k->size_random, 0.001) * metres;
	const double start_high = (k->size + k->size_random) * metres;
	fputs("    size_m: ", s_out);
	if (k->growth != 0.0) {
		double end = k->size + k->growth * k->life * (k->life + 8.0) / 16.0;
		end = fmax(end, k->size * 0.05);
		fputs("{start: ", s_out);
		WriteRange(start_low, start_high);
		fputs(", end: ", s_out);
		WriteNumber(end * metres);
		fputs(", power: 2}\n", s_out);
	} else {
		WriteRange(start_low, start_high);
		fputs("\n", s_out);
	}
	fputs("    opacity: {start: ", s_out);
	WriteRange(fmax(k->start[0] - k->random[0], 0.0), fmin(k->start[0] + k->random[0], 1.0));
	fputs(", end: ", s_out);
	WriteNumber(k->end[0]);
	fputs("}\n    color: {start: [", s_out);
	for (int c = 1; c < 4; ++c) {
		WriteChannel(k->start[c], k->random[c]);
		fputs(c < 3 ? ", " : "], end: [", s_out);
	}
	for (int c = 1; c < 4; ++c) {
		WriteChannel(k->end[c], 0.0);
		fputs(c < 3 ? ", " : "]}\n", s_out);
	}
	if (t->stretch_ms > 0.0) {
		fputs("    stretch_ms: ", s_out);
		WriteNumber(t->stretch_ms);
		fputs("\n", s_out);
	}
	if (t->light)
		fprintf(s_out, "    light: %s\n", t->light);
	if (t->trail)
		fprintf(s_out, "    trail: %s\n", t->trail);
}

/* Writes the lights of the emitters. The original gives every particle effect on an object, except type 1,
   a light of intensity 125 and colour (1, 1, 0.75) in sRGB at its emitter
   (Particle_AppendObjectEffectPointLights): craft_damage is that light, in watts as the HD renderer turns
   the game's lights into watts. The sparks and the smoke in the cockpit are a metre from the eye, where
   that light would wash out the cockpit: they get much less light, and the smoke none. */
static void WriteLights(void) {
	static const struct {
		const char* name;
		const char* comment;
		double power_w; /* < 0: the original's light */
	} kLights[] = {
		{ "craft_damage", "the original's light of a particle effect on an object", -1.0 },
		{ "cockpit_sparks", "the sparks in the cockpit after a hit through the shields", 30.0 },
		{ "cockpit_smoke", "the smoke in the cockpit after a hit through the shields: no light", 0.0 },
	};
	fputs("lights:\n", s_out);
	for (size_t i = 0; i < sizeof kLights / sizeof kLights[0]; ++i) {
		fprintf(s_out, "  %s:\n    # %s\n    color: [1, 1, ", kLights[i].name, kLights[i].comment);
		WriteNumber(XwaRemaster_SrgbToLinear(0.75f));
		fputs("]\n    power_w: ", s_out);
		WriteNumber(kLights[i].power_w < 0.0 ? 125.0 * s_watts_per_intensity : kLights[i].power_w);
		fputc('\n', s_out);
	}
}

static void WriteEmitters(void) {
	fputs("emitters:\n", s_out);
	for (size_t i = 0; i < sizeof kParticleTypes / sizeof kParticleTypes[0]; ++i)
		WriteEmitter(&kParticleTypes[i]);
}

/* The particles layers that an effect adds to each of its variants, from the classic call sites. */
enum {
	PARTICLES_NONE = 0,
	PARTICLES_FIGHTER_CLOUD,  /* collide_ConvertObjectToExplosion, for a fighter */
	PARTICLES_HULL_EXPLOSION, /* Craft_SpawnExplosionObjectAtMesh */
	PARTICLES_COMPONENT,      /* a destroyed component, when the swept test found its surface */
	/* a hit on a hull without shields (collide_laserhitcraft), and for a laser the hull mark's chips */
	PARTICLES_HIT_LASER,
	PARTICLES_HIT_MAG_PULSE,
	PARTICLES_HIT_WARHEAD,
	/* the same on the Smelting Room, which has odds of its own */
	PARTICLES_HIT_LASER_SMELTING,
	PARTICLES_HIT_MAG_PULSE_SMELTING,
	PARTICLES_HIT_WARHEAD_SMELTING,
};

/* The breach fire of a scrape or of a hit on the Smelting Room: half its classic life, so it emits for half
   its life less a particle's life, or a tick */
#define HALF_BREACH_FIRE "{particles: breach_fire, motion: source, emitter: {emit_ms: [156, 788]}}"

static void WriteParticleLayers(int set) {
	const char* const indent = "          ";
	switch (set) {
		case PARTICLES_FIGHTER_CLOUD:
			fprintf(s_out, "%s- particles: fighter_cloud\n", indent);
			return;
		case PARTICLES_HULL_EXPLOSION:
			/* 1 in 16 a burning fragment, 5 in 16 a jet of fire, 4 in 16 debris chips, on the dying ship */
			fprintf(s_out,
					"%s- variants:\n"
					"%s    - weight: 1\n%s      layers: [{particles: burning_fragment, motion: source}]\n"
					"%s    - weight: 5\n%s      layers: [{particles: breach_fire, motion: source}]\n"
					"%s    - weight: 4\n%s      layers: [{particles: debris_chips, motion: source}]\n"
					"%s    - weight: 6\n%s      layers: []\n",
					indent, indent, indent, indent, indent, indent, indent, indent, indent);
			return;
		case PARTICLES_COMPONENT:
			fprintf(s_out,
					"%s- particles: burning_fragment\n%s  motion: source\n%s  when: {surface: true}\n"
					"%s  emitter: {direction: normal, cone_degrees: [30, 30]}\n",
					indent, indent, indent, indent);
			return;
		default:
			break;
	}
	if (set < PARTICLES_HIT_LASER)
		return;
	const int smelting = set >= PARTICLES_HIT_LASER_SMELTING;
	const int kind = smelting ? set - PARTICLES_HIT_LASER_SMELTING : set - PARTICLES_HIT_LASER;
	/* on a face: 1 in 16 a burning fragment; 10 in 16 debris chips around the normal for a laser or a mag
	   pulse, nothing for a warhead; 5 in 16 a jet of fire, or on the Smelting Room, a short one, short smoke
	   or nothing */
	fprintf(s_out,
			"%s- when: {surface: true}\n%s  variants:\n"
			"%s    - weight: 16\n%s      layers: [{particles: burning_fragment, motion: source}]\n",
			indent, indent, indent, indent);
	if (kind != 2)
		fprintf(s_out,
				"%s    - weight: 160\n%s      layers: [{particles: debris_chips, motion: source, emitter: "
				"{direction: normal, cone_degrees: [90, 90]}}]\n",
				indent, indent);
	else
		fprintf(s_out, "%s    - weight: 160\n%s      layers: []\n", indent, indent);
	if (!smelting)
		fprintf(s_out, "%s    - weight: 80\n%s      layers: [{particles: breach_fire, motion: source}]\n",
				indent, indent);
	else
		fprintf(s_out,
				"%s    - weight: 20\n%s      layers: [" HALF_BREACH_FIRE "]\n"
				"%s    - weight: 20\n%s      layers: [{particles: wreck_smoke, motion: source, emitter: "
				"{emit_ms: 472, direction: [1, 0, 0]}}]\n"
				"%s    - weight: 40\n%s      layers: []\n",
				indent, indent, indent, indent, indent, indent);
	/* on the model's box: 1 in 4 large sparks, else debris chips, at a vertex of the nearest mesh */
	fprintf(s_out,
			"%s- when: {surface: false}\n%s  variants:\n"
			"%s    - weight: 1\n%s      layers: [{particles: hit_sparks, motion: source}]\n"
			"%s    - weight: 3\n%s      layers: [{particles: debris_chips, motion: source}]\n",
			indent, indent, indent, indent, indent, indent);
	/* a laser's hull mark comes with debris chips */
	if (kind == 0)
		fprintf(s_out, "%s- particles: debris_chips\n%s  motion: source\n%s  when: {hull_mark: true}\n",
				indent, indent, indent);
}

/* Writes the effects of the events without an explosion and of the chaff state, which draw particles. */
static void WriteEventEffects(void) {
	fputs("  flare_launched:\n"
		  "    # a flare's glow trail, while the flare lasts\n"
		  "    layers:\n"
		  "      - particles: flare_glow\n"
		  "        motion: source\n"
		  "  part_detached:\n"
		  "    # sparks from a part that broke off, at a vertex of its mesh, while the part lasts\n"
		  "    layers:\n"
		  "      - particles: part_sparks\n"
		  "        motion: source\n"
		  "  scrape:\n"
		  "    # fire where a craft scrapes a surface, for half the life of a jet of fire\n"
		  "    layers:\n"
		  "      - " HALF_BREACH_FIRE "\n"
		  "  cockpit_hit:\n"
		  "    # smoke, or 1 time in 4 sparks, at a spark hardpoint of the cockpit\n"
		  "    variants:\n"
		  "      - weight: 3\n"
		  "        layers: [{particles: cockpit_smoke}]\n"
		  "      - weight: 1\n"
		  "        layers: [{particles: cockpit_sparks}]\n"
		  "  chaff:\n"
		  "    # cyan streaks behind a craft while it drops chaff; the original picks a place across the "
		  "craft's\n"
		  "    # width and height, 1.25 times its front half behind it\n"
		  "    layers:\n"
		  "      - particles: chaff\n"
		  "        motion: source\n"
		  "        emitter: {offset_m: [0, 0, -6], spread: {shape: disc, along: forward, metres: 4}}\n",
		  s_out);
}

/* ---- the warheads' trails ---- */

/* The trails that the original gives warheads (ObjectTrail_CreateEmitter, 0x4CB8F0), with the values of their
   ObjectTrail_Init*Emitter functions (0x4CBC60 to 0x4CC080): how long a point lives, in ticks
   (lifetimeTicks); the ribbon's width (ribbonWidth) and its change over a point's life, the width being times
   1 + change * age (startAlphaBias); the image; and how many times it repeats over a point's life (texVRate
   times the point life). Every trail starts 300 game units behind its warhead (forwardOffset), is white
   (argbColor), and fades out from a fifth of a point's life to its end (alphaFadeStart 0.2,
   alphaFadeRate 1.25). The original draws half the ribbon's width as 256 * width / distance pixels of the
   classic projection, at the distance of its newest point, so it's 2 * 256 * width /
   XWA_FLIGHT_SCREEN_PROJ_SCALE game units wide. The stock ribbon has that width at every point's own
   distance. */
typedef struct ClassicTrail {
	int weapon, life_ticks;
	double width, change;
	int image_type, repeat;
} ClassicTrail;

static const ClassicTrail kTrails[] = {
	{ OBJ_WarheadTorpedo, 125, 35.0, -0.75, OBJ_TrailTextureGroup21000_Sprite000, 5 },
	{ OBJ_WarheadAdvancedTorpedo, 125, 35.0, 1.0, OBJ_TrailTextureGroup21015, 1 },
	{ OBJ_WarheadMissile, 75, 35.0, 0.0, OBJ_TrailTextureGroup21020, 1 },
	{ OBJ_WarheadAdvancedMissile, 75, 35.0, 1.0, OBJ_TrailTextureGroup21025, 1 },
	{ OBJ_WarheadRocket, 175, 100.0, 0.75, OBJ_TrailTextureGroup21020, 1 },
	{ OBJ_WarheadMagPulse, 125, 36.0, -0.5, OBJ_TrailTextureGroup21005, 5 },
	{ OBJ_WarheadIonPulse, 100, 35.0, -0.5, OBJ_TrailTextureGroup21010, 5 },
};
#define TRAIL_FADE_FROM 0.2
#define TRAIL_BEHIND 300.0

static void WriteTrailEffects(void) {
	for (size_t i = 0; i < sizeof kTrails / sizeof kTrails[0]; ++i) {
		const ClassicTrail* t = &kTrails[i];
		const char* weapon = XwaNames_StockName(&g_xwaWeaponTypeNames, t->weapon);
		const int group = g_objectTypes[t->image_type].textureGroup;
		const double life_ms = t->life_ticks * 4.0;
		const double width_m =
			2.0 * 256.0 * t->width / (double)XWA_FLIGHT_SCREEN_PROJ_SCALE / (double)AERON_OPT_UNITS_PER_METER;
		fprintf(s_out,
				"  %s_launched:\n    # the original's trail of the %s: a ribbon of group %d while it flies\n",
				weapon, weapon, group);
		fprintf(s_out, "    layers:\n      - ribbon: {image_group: %d, lifetime_ms: ", group);
		WriteNumber(life_ms);
		if (t->repeat != 1)
			fprintf(s_out, ", repeat: %d", t->repeat);
		fputs(",\n                 size: ", s_out);
		if (t->change != 0.0) {
			fputs("{start: {metres: ", s_out);
			WriteNumber(width_m);
			fputs("}, end: {metres: ", s_out);
			WriteNumber(width_m * (1.0 + t->change));
			fputs("}}", s_out);
		} else {
			fputs("{metres: ", s_out);
			WriteNumber(width_m);
			fputs("}", s_out);
		}
		fputs(", fade_out_ms: ", s_out);
		WriteNumber(life_ms * (1.0 - TRAIL_FADE_FROM));
		fputs("}\n        motion: source\n        offset_m: [0, 0, ", s_out);
		WriteNumber(-TRAIL_BEHIND / (double)AERON_OPT_UNITS_PER_METER);
		fputs("]\n", s_out);
	}
}

/* Writes a variant. With `needs_object`, its flipbook layer and flash are drawn only when the game made an
   explosion object, so a hit without one shows only its particles; `particles` adds those (PARTICLES_*). */
static void WriteVariant(const Pick* pick, int transient, double toward_camera, int needs_object,
						 int particles) {
	const Group* group = GroupOf(pick->type);
	const double step_ms = transient ? TRANSIENT_STEP_MS : MAIN_STEP_MS;
	const int loops = (g_objectTypes[pick->type].flags & OBJECT_TYPE_FLAG_ANIMATION_LOOPS) != 0;
	Light light;
	fputs("      - weight: ", s_out);
	WriteNumber(pick->weight);
	fputs("\n", s_out);
	if (ReadLight(group, step_ms, &light))
		WriteLight(&light, "        ");
	fprintf(s_out, "        layers:\n          - flipbook: %d\n", group->number);
	if (needs_object)
		fputs("            when: {object: true}\n", s_out);
	fputs("            size: ", s_out);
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
		WriteFlash(group, "          ", needs_object);
	WriteParticleLayers(particles);
}

/* Returns the particles that stock effect `name` draws (PARTICLES_*). */
static int ParticlesOf(const char* name) {
	static const struct {
		const char* name;
		int particles;
	} kParticles[] = {
		{ "craft_fighter", PARTICLES_FIGHTER_CLOUD },   { "hull_explosion", PARTICLES_HULL_EXPLOSION },
		{ "component", PARTICLES_COMPONENT },           { "laser_spark", PARTICLES_HIT_LASER },
		{ "mag_pulse_spark", PARTICLES_HIT_MAG_PULSE }, { "warhead_hit", PARTICLES_HIT_WARHEAD },
	};
	for (size_t i = 0; i < sizeof kParticles / sizeof kParticles[0]; ++i)
		if (strcmp(kParticles[i].name, name) == 0)
			return kParticles[i].particles;
	return PARTICLES_NONE;
}

/* Returns whether the flipbook layers of stock effect `name` need an explosion object: the hits' effects,
   whose rules draw the hits without one for their particles. */
static int NeedsObject(const char* name) {
	return strncmp(name, "laser_spark", 11) == 0 || strncmp(name, "mag_pulse_spark", 15) == 0 ||
		   strncmp(name, "warhead_hit", 11) == 0;
}

static void WriteEffect(const char* name, const char* comment, int transient, double toward_camera,
						const Pick* picks, int count, int particles) {
	fprintf(s_out, "  %s:\n", name);
	if (comment)
		fprintf(s_out, "    # %s\n", comment);
	fputs("    lifetime_ms: flipbook\n    variants:\n", s_out);
	for (int i = 0; i < count; ++i)
		WriteVariant(&picks[i], transient, toward_camera, NeedsObject(name), particles);
}

/* Returns the stock effect named `name`, or NULL. */
static const StockEffect* StockEffectNamed(const char* name) {
	for (size_t i = 0; i < sizeof kEffects / sizeof kEffects[0]; ++i)
		if (strcmp(kEffects[i].name, name) == 0)
			return &kEffects[i];
	return NULL;
}

/* Writes a hit's effect again as `<name><suffix>`, with other particles: without them on shields and with
   an ion weapon (`_plain`), and with the Smelting Room's odds (`_smelting`). */
static void WriteHitEffect(const char* name, const char* suffix, const char* comment, int particles) {
	const StockEffect* e = StockEffectNamed(name);
	char full[64];
	if (!e) {
		Fail("no stock effect is named", name);
		return;
	}
	snprintf(full, sizeof full, "%s%s", name, suffix);
	WriteEffect(full, comment, e->transient, e->toward_camera, e->picks, e->pick_count, particles);
}

/* Writes the flames over a dying craft (Damage_QueueCraftBillboards): one sprite of group 2008 for each
   fuselage mesh, at the craft's centre. The original draws them with a size of 256, which is an
   explosion's size for an extent of the type's maxBoundsExtent / 8. It gives them to 3 dying craft in 8
   (GameRand2() <= 0x6000, collision.c); the others get smoke, particle effect 1 (wreck_smoke). The images
   move on every 16 ticks (FlightObject_UpdateSpecialBehavior) and stop at the last, unless the group
   loops. The flames end when the craft blows up. */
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
			"          - flipbook: %d\n"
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
	/* the other dying craft trail smoke, particle type 1 (collide_HandleCraftDestruction) */
	fputs("            linger: false\n      - weight: 5\n        layers:\n"
		  "          - particles: wreck_smoke\n            motion: source\n",
		  s_out);
}

static const char* TypeName(int type) { return XwaNames_StockName(&g_xwaObjectTypeNames, type); }

static const char* GenusName(int genus) { return XwaNames_StockName(&g_xwaGenusNames, genus); }

/* Writes a rule with a default effect and no other entry. */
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
	/* A hit on a hull without shields has particles even without an explosion object: the rules of the hits
	   draw the hits that have none. On shields and with an ion weapon, there are no particles; the Smelting
	   Room has odds of its own. */
	fprintf(s_out,
			"  warhead_hit:\n    default: warhead_hit\n    shielded: warhead_hit_shields\n    type:\n"
			"      %s: warhead_hit_smelting\n    draw_dropped: true\n",
			TypeName(OBJ_SmeltingRoom));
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
	fprintf(s_out,
			"  laser_spark:\n    default: laser_spark\n    shielded: laser_spark_plain\n    type:\n"
			"      %s: laser_spark_smelting\n    weapon:\n      %s: laser_spark_plain\n      %s: "
			"laser_spark_plain\n    draw_dropped: true\n",
			TypeName(OBJ_SmeltingRoom), XwaNames_StockName(&g_xwaWeaponTypeNames, OBJ_LaserIon),
			XwaNames_StockName(&g_xwaWeaponTypeNames, OBJ_LaserIonTurbo));
	fprintf(
		s_out,
		"  mag_pulse_spark:\n    default: mag_pulse_spark\n    shielded: mag_pulse_spark_plain\n    type:\n"
		"      %s: mag_pulse_spark_smelting\n    draw_dropped: true\n",
		TypeName(OBJ_SmeltingRoom));
	fprintf(s_out,
			"  static_hit:\n    default: static_hit\n    weapon:\n      %s: static_hit_ion\n      %s: "
			"static_hit_ion\n"
			"    draw_dropped: false\n",
			XwaNames_StockName(&g_xwaWeaponTypeNames, OBJ_LaserIon),
			XwaNames_StockName(&g_xwaWeaponTypeNames, OBJ_LaserIonTurbo));
	WriteSimpleRule("static_destroyed", "static_destroyed");
	WriteSimpleRule("emplacement_collision", "emplacement_collision");
	/* the chaff objects' cause has no rule: the chaff state draws the chaff */
	fputs("  chaff:\n    default: chaff\n", s_out);
	WriteSimpleRule("death_star_node", "death_star_node");
	WriteSimpleRule("death_star_reactor_hit", "death_star_reactor_hit");
	WriteSimpleRule("death_star_reactor_blast", "death_star_reactor_blast");
	WriteSimpleRule("death_star_shockwave", "death_star_shockwave");
	/* the events without an explosion */
	fprintf(s_out, "  launched:\n    weapon:\n      %s: flare_launched\n",
			XwaNames_StockName(&g_xwaWeaponTypeNames, OBJ_WarheadFlare));
	for (size_t i = 0; i < sizeof kTrails / sizeof kTrails[0]; ++i) {
		const char* weapon = XwaNames_StockName(&g_xwaWeaponTypeNames, kTrails[i].weapon);
		fprintf(s_out, "      %s: %s_launched\n", weapon, weapon);
	}
	fputs("  part_detached:\n    default: part_detached\n", s_out);
	fputs("  scrape:\n    default: scrape\n", s_out);
	fputs("  cockpit_hit:\n    default: cockpit_hit\n", s_out);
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
	for (size_t i = 0; i < sizeof kParticleTypes / sizeof kParticleTypes[0]; ++i)
		for (int c = 0; c < kParticleTypes[i].pictures_choices; ++c)
			if (!GroupOf(kParticleTypes[i].pictures_type + c))
				(void)ReadGroup(&catalog, kParticleTypes[i].pictures_type + c);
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
		"# OpenXWA's stock effects and rules. tools/xwa_stock_effects.c writes this file from the\n"
		"# original game's values: don't edit it, run the tool again. The format is the same as a mod's\n"
		"# flight/effects/effects.yaml (modding/effects.md). A mod's effect replaces the stock effect\n"
		"# with the same name, and a mod's rule for a cause comes before the stock rule. This file uses\n"
		"# the stock names of object types and weapons, even when a mod renames them.\n"
		"#\n"
		"# Each effect draws the images of the groups that the original game picks from, one variant each,\n"
		"# at the original's size, with its light and lens flare. It keeps the original's timing: with\n"
		"# lifetime_ms: flipbook and only image groups, an explosion ends after the last image of the\n"
		"# group that the game picked.\n"
		"# The emitters are the original's particle types, with the original's values, and the effects\n"
		"# draw them where the original makes them, with the same odds. The lights are the original's\n"
		"# lights of the particle effects. The warheads' trails are the original's, as ribbon layers.\n",
		s_out);
	WriteLights();
	WriteEmitters();
	fputs("effects:\n", s_out);
	for (size_t i = 0; i < sizeof kEffects / sizeof kEffects[0]; ++i)
		WriteEffect(kEffects[i].name, kEffects[i].comment, kEffects[i].transient, kEffects[i].toward_camera,
					kEffects[i].picks, kEffects[i].pick_count, ParticlesOf(kEffects[i].name));
	WriteHitEffect("laser_spark", "_plain", "a laser that hits shields, or an ion shot: no particles",
				   PARTICLES_NONE);
	WriteHitEffect("mag_pulse_spark", "_plain", "a mag pulse that hits shields: no particles",
				   PARTICLES_NONE);
	WriteHitEffect("laser_spark", "_smelting", "a laser that hits the Smelting Room, with its own odds",
				   PARTICLES_HIT_LASER_SMELTING);
	WriteHitEffect("mag_pulse_spark", "_smelting",
				   "a mag pulse that hits the Smelting Room, with its own odds",
				   PARTICLES_HIT_MAG_PULSE_SMELTING);
	WriteHitEffect("warhead_hit", "_smelting", "a warhead that hits the Smelting Room, with its own odds",
				   PARTICLES_HIT_WARHEAD_SMELTING);
	WriteEventEffects();
	WriteTrailEffects();
	for (size_t i = 0; i < sizeof kUnrecordedTypes / sizeof kUnrecordedTypes[0]; ++i) {
		const int type = kUnrecordedTypes[i];
		char name[64], comment[128];
		const Pick pick = PICK(type, 1, SOURCE(1, 1));
		snprintf(name, sizeof name, "unrecorded_%d", g_objectTypes[type].textureGroup);
		snprintf(comment, sizeof comment,
				 "an explosion of group %d that was playing when a film from an older OpenXWA starts",
				 g_objectTypes[type].textureGroup);
		WriteEffect(name, comment, 0, type == OBJ_ExplosionTextureGroup2006 ? 0.5 : 0.0, &pick, 1,
					PARTICLES_NONE);
	}
	WriteWreckFlames();
	WriteRules();
	if (fclose(s_out) != 0)
		Fail("can't write", out_path);
	return s_failed ? 1 : 0;
}
