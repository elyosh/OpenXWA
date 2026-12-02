#include "xwa_runtime/models/effect_keys.h"

#include "xwa_runtime/models/effects.h"

#include <float.h>
#include <string.h>

/* Modern port module; no original counterpart. The keys and their help follow modding/effects.md. */

/* the layer kinds */
enum {
	SIX = 1u << XWA_EFFECT_LAYER_SIXWAY,
	VOL = 1u << XWA_EFFECT_LAYER_VOLUME,
	SPR = 1u << XWA_EFFECT_LAYER_SPRITE,
	FLA = 1u << XWA_EFFECT_LAYER_FLASH,
	SHO = 1u << XWA_EFFECT_LAYER_SHOCKWAVE,
	PAR = 1u << XWA_EFFECT_LAYER_PARTICLES,
	RIB = 1u << XWA_EFFECT_LAYER_RIBBON,
	/* the kinds that draw pictures of their own, but not along a path */
	PIC = SIX | VOL | SPR | FLA | SHO,
};

#define ANY XWA_EFFECT_WHERE_ANY
#define NO_LIMIT FLT_MAX

static const char* const W_RANDOM[] = { "random", NULL };
static const char* const W_IMAGES[] = { "images", NULL };
static const char* const W_WHOLE_LIFE[] = { "whole_life", NULL };
static const char* const W_MOTION[] = { "object", "still", "source", NULL };
static const char* const W_MIRROR[] = { "false", "true", "random", NULL };
static const char* const W_PLANE[] = { "random", "normal", "forward", "up", "right", NULL };
static const char* const W_AXIS[] = { "forward", "up", "right", "normal", NULL };
static const char* const W_AXIS_OR_CAMERA[] = { "forward", "up", "right", "normal", "camera", NULL };
static const char* const W_SHAPE[] = { "sphere", "shell", "disc", "ring", "line", "hull", NULL };
static const char* const W_THROW_DIRECTION[] = { "outward", "random", "forward", "up", "right", "normal", NULL };
static const char* const W_EMIT_DIRECTION[] = { "random", "normal", NULL };
static const char* const W_SOURCE[] = { "source", NULL };
static const char* const W_NONE[] = { "none", NULL };
static const char* const W_LIFE[] = { "life", NULL };
static const char* const W_LIGHT_FROM[] = { "sixway", "volume", "curve", NULL };
static const char* const W_FALSE[] = { "false", NULL };

/* the keys of a length, in every table that has one */
#define LENGTH_KEYS(where_)                                                                                         \
	{ .name = "of", .where = (where_), .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_SIZE,         \
	  .words = W_SOURCE, .sub_table = XWA_EFFECT_KEYS_NONE,                                                         \
	  .help = "source: the length is a share of the length of what blew up, or of the target that was hit." },     \
	{ .name = "scale", .where = (where_), .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_SIZE,       \
	  .logarithmic = 1, .unit = "x source", .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "1",      \
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "With of: source, how many times the source's length." },          \
	{ .name = "min_m", .where = (where_), .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_SIZE,      \
	  .unit = "m", .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f, .default_yaml = "0",                                \
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "With of: source, the shortest length. 0 for no limit." },          \
	{ .name = "max_m", .where = (where_), .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_SIZE,      \
	  .unit = "m", .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f, .default_yaml = "0",                                \
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "With of: source, the longest length. 0 for no limit." },           \
	{ .name = "metres", .where = (where_), .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_SIZE,      \
	  .logarithmic = 1, .unit = "m", .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f,                                   \
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "A length in metres, whatever the size of what blew up." },         \
	{ .name = "shared", .where = (where_), .type = XWA_EFFECT_VALUE_BOOL, .section = XWA_EFFECT_SECTION_SIZE,       \
	  .default_yaml = "false", .sub_table = XWA_EFFECT_KEYS_NONE,                                                   \
	  .help = "With of: source, divides the source's length by the number of explosions in the series, as for a "  \
			  "dying ship's breakup cloud." }

static const XwaEffectKeyInfo FILE_KEYS[] = {
	{ .name = "effects", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The effects, by name." },
	{ .name = "emitters", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The emitters of the particles layers, by name." },
	{ .name = "lights", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Lights that effects and emitters use by name." },
	{ .name = "rules", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Which effect each explosion gets, by its cause." },
};

static const XwaEffectKeyInfo EFFECT_KEYS[] = {
	{ .name = "layers", .where = ANY, .type = XWA_EFFECT_VALUE_LIST, .main = 1, .sub_table = XWA_EFFECT_KEYS_LAYER,
	  .help = "What the effect draws. An effect has layers or variants." },
	{ .name = "variants", .where = ANY, .type = XWA_EFFECT_VALUE_LIST, .sub_table = XWA_EFFECT_KEYS_VARIANT,
	  .help = "Lists of layers, of which each explosion draws one, picked by weight." },
	{ .name = "light", .where = ANY, .type = XWA_EFFECT_VALUE_LIGHT, .section = XWA_EFFECT_SECTION_LIGHT,
	  .names = XWA_EFFECT_NAMES_LIGHT, .words = W_NONE, .sub_table = XWA_EFFECT_KEYS_EFFECT_LIGHT,
	  .help = "The light at the explosion: a light's name, none, or {from: sixway, volume, curve or a light's "
			  "name, strength}. By default, the light of the first six-way or volume layer." },
	{ .name = "lifetime_ms", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_TIMING,
	  .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 10.0f, .words = W_IMAGES,
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How long the game keeps the explosion. images: until the last image of its image group, as in the "
			  "original. Without it, until its last layer that doesn't loop ends." },
	{ .name = "while_dying", .where = ANY, .type = XWA_EFFECT_VALUE_LIST, .sub_table = XWA_EFFECT_KEYS_DYING_ENTRY,
	  .help = "For a dying craft's effect: the other effects it starts on the craft while it dies." },
};

static const XwaEffectKeyInfo VARIANT_KEYS[] = {
	{ .name = "weight", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .main = 1, .min = 0.0f, .max = NO_LIMIT,
	  .speed = 0.1f, .default_yaml = "1", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How often the variant is picked, against the others' weights." },
	{ .name = "layers", .where = ANY, .type = XWA_EFFECT_VALUE_LIST, .main = 1, .sub_table = XWA_EFFECT_KEYS_LAYER,
	  .help = "What the variant draws." },
	{ .name = "light", .where = XWA_EFFECT_WHERE_EFFECT_VARIANT, .type = XWA_EFFECT_VALUE_LIGHT,
	  .section = XWA_EFFECT_SECTION_LIGHT, .names = XWA_EFFECT_NAMES_LIGHT, .words = W_NONE,
	  .sub_table = XWA_EFFECT_KEYS_EFFECT_LIGHT, .help = "The variant's own light, in place of the effect's." },
};

static const XwaEffectKeyInfo LAYER_VARIANTS_KEYS[] = {
	{ .name = "variants", .where = ANY, .type = XWA_EFFECT_VALUE_LIST, .main = 1,
	  .sub_table = XWA_EFFECT_KEYS_VARIANT,
	  .help = "Lists of layers, of which each explosion draws one, picked by weight, apart from the effect's "
			  "variant." },
	{ .name = "when", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_VISIBILITY,
	  .sub_table = XWA_EFFECT_KEYS_WHEN, .help = "Draws the layer only when facts about the explosion hold." },
};

static const XwaEffectKeyInfo LAYER_KEYS[] = {
	/* the kinds */
	{ .name = "sixway", .where = SIX, .type = XWA_EFFECT_VALUE_ASSET, .section = XWA_EFFECT_SECTION_LOOK,
	  .names = XWA_EFFECT_NAMES_SIXWAY, .main = 1, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A six-way flipbook, lit by the scene: flipbooks/NAME_sixway.yaml." },
	{ .name = "volume", .where = VOL, .type = XWA_EFFECT_VALUE_ASSET, .section = XWA_EFFECT_SECTION_LOOK,
	  .names = XWA_EFFECT_NAMES_VOLUME, .main = 1, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A volume, lit by the scene: volumes/NAME.volume, with a fallback where it isn't drawn." },
	{ .name = "sprite", .where = SPR, .type = XWA_EFFECT_VALUE_ASSET, .section = XWA_EFFECT_SECTION_LOOK,
	  .names = XWA_EFFECT_NAMES_FLAT_OR_GROUP, .main = 1, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A flat flipbook (flipbooks/NAME_flat.yaml) or an image group, unlit and glowing." },
	{ .name = "flash", .where = FLA, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_LOOK,
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A lens flare at the explosion, and an image if it has image_group. Its keys can be in its own map "
			  "or in the layer." },
	{ .name = "shockwave", .where = SHO, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_LOOK,
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A flat ring fixed in the world, in a plane, growing from size.start to size.end." },
	{ .name = "particles", .where = PAR, .type = XWA_EFFECT_VALUE_NAME, .section = XWA_EFFECT_SECTION_LOOK,
	  .names = XWA_EFFECT_NAMES_EMITTER, .main = 1, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "An emitter of the emitters section, which makes the particles." },
	{ .name = "ribbon", .where = RIB, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_LOOK,
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A strip of an image along the layer's path as it moves, such as a warhead's trail." },
	/* the other keys */
	{ .name = "size", .where = PIC | RIB, .type = XWA_EFFECT_VALUE_SIZE, .section = XWA_EFFECT_SECTION_SIZE,
	  .main = 1, .sub_table = XWA_EFFECT_KEYS_LENGTH,
	  .help = "A length: {of: source, scale: S} or {metres: M}. A shockwave's is {start, end}; a ribbon's can be "
			  "too, its width when a point is made and when it dies." },
	{ .name = "count", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_COUNT,
	  .section = XWA_EFFECT_SECTION_PLACEMENT, .integer = 1, .min = 0.0f, .max = 64.0f, .speed = 0.1f,
	  .default_yaml = "1", .sub_table = XWA_EFFECT_KEYS_COUNT,
	  .help = "How many copies of the layer, or {per_mesh: TYPE}: one for each mesh of that type in the source's "
			  "model. spread places them." },
	{ .name = "offset", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_MAP,
	  .section = XWA_EFFECT_SECTION_PLACEMENT, .sub_table = XWA_EFFECT_KEYS_OFFSET,
	  .help = "Moves the layer along an axis, or toward the camera: {along: AXIS, metres: M}." },
	{ .name = "offset_m", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_VECTOR,
	  .section = XWA_EFFECT_SECTION_PLACEMENT, .unit = "m", .min = -NO_LIMIT, .max = NO_LIMIT, .speed = 0.1f,
	  .default_yaml = "[0, 0, 0]", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Moves the layer by [x, y, z] metres in the effect's axes: +X right, +Y up, +Z forward." },
	{ .name = "spread", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_MAP,
	  .section = XWA_EFFECT_SECTION_PLACEMENT, .sub_table = XWA_EFFECT_KEYS_SPREAD,
	  .help = "Puts each copy at its own point: {shape: sphere, shell, disc, ring, line or hull, ...a length}." },
	{ .name = "motion", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_CHOICE,
	  .section = XWA_EFFECT_SECTION_PLACEMENT, .default_yaml = "object", .words = W_MOTION,
	  .sub_table = XWA_EFFECT_KEYS_MOTION,
	  .help = "object follows the explosion, still stays where it started, source stays on what blew up or was "
			  "hit. A map throws it: {speed_m_per_s, direction, cone_degrees, drag_per_s, ...}." },
	{ .name = "delay_ms", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_RANGE,
	  .section = XWA_EFFECT_SECTION_TIMING, .main = 1, .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f,
	  .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE, .help = "When the layer starts, after the explosion." },
	{ .name = "speed", .where = SIX | SPR | VOL, .type = XWA_EFFECT_VALUE_RANGE,
	  .section = XWA_EFFECT_SECTION_TIMING, .main = 1, .logarithmic = 1, .min = 0.0f, .max = NO_LIMIT,
	  .speed = 0.01f, .default_yaml = "1", .sub_table = XWA_EFFECT_KEYS_SPEED,
	  .help = "How fast it plays. {reference_m, follows_size, times} makes a bigger layer play more slowly. "
			  "Volumes only play well up to 1." },
	{ .name = "start_ms", .where = SIX | VOL, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_TIMING,
	  .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "How far into its flipbook or volume it starts." },
	{ .name = "frames_per_s", .where = SPR, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_TIMING,
	  .main = 1, .unit = "/s", .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How fast its images play. Without it, they play once over duration_ms." },
	{ .name = "loop", .where = SIX | SPR, .type = XWA_EFFECT_VALUE_BOOL, .section = XWA_EFFECT_SECTION_TIMING,
	  .default_yaml = "false", .sub_table = XWA_EFFECT_KEYS_LOOP,
	  .help = "true starts it again when it ends. A six-way layer can loop a stretch of its flipbook: {from_ms, "
			  "to_ms, blend_ms}." },
	{ .name = "duration_ms", .where = SPR | FLA | SHO, .type = XWA_EFFECT_VALUE_RANGE,
	  .section = XWA_EFFECT_SECTION_TIMING, .main = 1, .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f,
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How long it shows. A flash and a shockwave need it, a sprite needs it or frames_per_s." },
	{ .name = "lifetime_ms", .where = RIB, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_TIMING,
	  .main = 1, .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How long each point of the ribbon lives." },
	{ .name = "repeat", .where = RIB, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_LOOK,
	  .min = 0.0f, .max = NO_LIMIT, .speed = 0.05f, .default_yaml = "1", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How many times the image repeats over a point's life." },
	{ .name = "fade_in_ms", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_RANGE,
	  .section = XWA_EFFECT_SECTION_OPACITY, .main = 1, .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f,
	  .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How long the opacity takes to rise from 0 at the start. For a ribbon, at the start of each point's "
			  "life." },
	{ .name = "fade_out_ms", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_RANGE,
	  .section = XWA_EFFECT_SECTION_OPACITY, .main = 1, .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f,
	  .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How long the opacity takes to fall to 0 at the end. For a ribbon, at the end of each point's life." },
	{ .name = "opacity", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_RANGE,
	  .section = XWA_EFFECT_SECTION_OPACITY, .main = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f,
	  .default_yaml = "1", .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Multiplies the opacity." },
	{ .name = "roll", .where = SIX | SPR | FLA, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_LOOK,
	  .unit = "deg", .min = -NO_LIMIT, .max = NO_LIMIT, .speed = 1.0f, .default_yaml = "random", .words = W_RANDOM,
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "The starting roll on screen, in degrees, or random." },
	{ .name = "roll_rate_degrees", .where = SIX | SPR | FLA, .type = XWA_EFFECT_VALUE_RANGE,
	  .section = XWA_EFFECT_SECTION_LOOK, .unit = "deg/s", .min = -NO_LIMIT, .max = NO_LIMIT, .speed = 1.0f,
	  .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Turns it on screen, in degrees per second." },
	{ .name = "mirror", .where = SIX | SPR, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_LOOK,
	  .default_yaml = "false", .words = W_MIRROR, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Flips the picture left to right: true, false or random. A six-way flipbook's lighting is flipped "
			  "too." },
	{ .name = "rotation", .where = VOL, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .default_yaml = "random", .words = W_RANDOM, .sub_table = XWA_EFFECT_KEYS_ROTATION,
	  .help = "random, or {along: AXIS} to point the volume's up along one of the effect's axes." },
	{ .name = "fallback", .where = VOL, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_LOOK,
	  .sub_table = XWA_EFFECT_KEYS_LAYER,
	  .help = "A layer drawn where the volume isn't. Without it, the volume's flat flipbook." },
	{ .name = "smoke_tint", .where = SIX, .type = XWA_EFFECT_VALUE_COLOR, .section = XWA_EFFECT_SECTION_LOOK,
	  .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "[1, 1, 1]", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Multiplies the smoke's colour, for black soot or green smoke." },
	{ .name = "fire_tint", .where = SIX, .type = XWA_EFFECT_VALUE_COLOR, .section = XWA_EFFECT_SECTION_LOOK,
	  .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "[1, 1, 1]", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Multiplies the fire's colour, for a redder or yellower fire." },
	{ .name = "fire_brightness", .where = SIX, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_LOOK,
	  .logarithmic = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Multiplies the fire." },
	{ .name = "fire_ramp", .where = SIX, .type = XWA_EFFECT_VALUE_RAMP, .section = XWA_EFFECT_SECTION_LOOK,
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Recolours the fire by how bright it is: [[place, [r, g, b]], ...], places from 0 to 1." },
	{ .name = "smoke_lighting", .where = SIX, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_LOOK,
	  .logarithmic = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Multiplies the light that the scene gives the smoke." },
	{ .name = "color", .where = SPR | FLA | SHO | RIB, .type = XWA_EFFECT_VALUE_COLOR,
	  .section = XWA_EFFECT_SECTION_LOOK, .main = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f,
	  .default_yaml = "[1, 1, 1]", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Linear [r, g, b] that multiplies the image. Above 1 makes it glow brighter." },
	{ .name = "lens_flare", .where = FLA, .type = XWA_EFFECT_VALUE_CURVE, .section = XWA_EFFECT_SECTION_LOOK,
	  .words = W_FALSE, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The flare's strength over time, [[ms, strength], ...], or false for none. 1 is as bright as a sun's "
			  "flare. By default, a short peak at the start." },
	{ .name = "image_group", .where = FLA | SHO | RIB, .type = XWA_EFFECT_VALUE_ASSET,
	  .section = XWA_EFFECT_SECTION_LOOK, .names = XWA_EFFECT_NAMES_GROUP, .integer = 1, .main = 1, .min = 1.0f,
	  .max = NO_LIMIT, .speed = 1.0f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The image group of the image to draw. A shockwave and a ribbon need it." },
	{ .name = "frame", .where = FLA | SHO | RIB, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_LOOK,
	  .integer = 1, .min = 1.0f, .max = NO_LIMIT, .speed = 0.1f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "The image's number in its group, from 1." },
	{ .name = "plane", .where = SHO, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .main = 1, .default_yaml = "random", .words = W_PLANE, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "random, or the axis that the ring's plane is across: normal, forward, up or right." },
	{ .name = "linger", .where = PIC | PAR, .type = XWA_EFFECT_VALUE_BOOL, .section = XWA_EFFECT_SECTION_TIMING,
	  .default_yaml = "true", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Keeps playing after the game ends the explosion." },
	{ .name = "min_screen_px", .where = PIC | RIB, .type = XWA_EFFECT_VALUE_NUMBER,
	  .section = XWA_EFFECT_SECTION_VISIBILITY, .unit = "px", .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f,
	  .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Isn't drawn while it's narrower than this on screen." },
	{ .name = "min_distance", .where = SIX | SPR | FLA, .type = XWA_EFFECT_VALUE_LENGTH,
	  .section = XWA_EFFECT_SECTION_VISIBILITY, .sub_table = XWA_EFFECT_KEYS_LENGTH,
	  .help = "When the camera is closer than this, the layer stops getting bigger on screen." },
	{ .name = "max_distance_m", .where = FLA, .type = XWA_EFFECT_VALUE_NUMBER,
	  .section = XWA_EFFECT_SECTION_VISIBILITY, .unit = "m", .min = 0.0f, .max = NO_LIMIT, .speed = 1.0f,
	  .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "No lens flare when the flash is farther from the camera than this. 0 for no limit." },
	{ .name = "emitter", .where = PAR, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_EMISSION,
	  .sub_table = XWA_EFFECT_KEYS_EMITTER,
	  .help = "Emitter and particle keys that replace the emitter's for this layer only." },
	{ .name = "when", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_MAP,
	  .section = XWA_EFFECT_SECTION_VISIBILITY, .sub_table = XWA_EFFECT_KEYS_WHEN,
	  .help = "Draws the layer only when facts about the explosion hold: {object, surface, hull_mark}." },
};

static const XwaEffectKeyInfo LENGTH_KEYS[] = {
	LENGTH_KEYS(ANY),
	{ .name = "per_pixel", .where = XWA_EFFECT_WHERE_SPRITE_SIZE, .type = XWA_EFFECT_VALUE_BOOL,
	  .section = XWA_EFFECT_SECTION_SIZE, .default_yaml = "false", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "In a sprite's size: the length is per pixel of the group's widest image, so bigger images in a "
			  "mod's atlas draw bigger." },
};

static const XwaEffectKeyInfo SIZE_START_END_KEYS[] = {
	{ .name = "start", .where = ANY, .type = XWA_EFFECT_VALUE_LENGTH, .section = XWA_EFFECT_SECTION_SIZE, .main = 1,
	  .sub_table = XWA_EFFECT_KEYS_LENGTH, .help = "The size at the start: a shockwave's, or a ribbon point's at its "
													"birth." },
	{ .name = "end", .where = ANY, .type = XWA_EFFECT_VALUE_LENGTH, .section = XWA_EFFECT_SECTION_SIZE, .main = 1,
	  .sub_table = XWA_EFFECT_KEYS_LENGTH, .help = "The size at the end: a shockwave's, or a ribbon point's at its "
												  "death." },
};

static const XwaEffectKeyInfo COUNT_KEYS[] = {
	{ .name = "per_mesh", .where = ANY, .type = XWA_EFFECT_VALUE_NAME, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .names = XWA_EFFECT_NAMES_MESH_TYPE, .main = 1, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "One copy for each mesh of this type in the source's model, such as fuselage or engine." },
};

static const XwaEffectKeyInfo OFFSET_KEYS[] = {
	{ .name = "along", .where = ANY, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .main = 1, .words = W_AXIS_OR_CAMERA, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The axis it moves along: forward, up, right, normal, or camera, toward the camera on every frame." },
	LENGTH_KEYS(ANY),
};

static const XwaEffectKeyInfo SPREAD_KEYS[] = {
	{ .name = "shape", .where = ANY, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .main = 1, .default_yaml = "sphere", .words = W_SHAPE, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "sphere: inside a ball; shell: on its surface; disc and ring: inside and on the edge of a disc; line: "
			  "along an axis; hull: on the model of what blew up." },
	{ .name = "along", .where = ANY, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .words = W_AXIS, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A disc's or a ring's axis (default normal), or a line's (default forward)." },
	{ .name = "even", .where = ANY, .type = XWA_EFFECT_VALUE_BOOL, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .default_yaml = "false", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Spreads the copies evenly instead of at random." },
	{ .name = "jitter_degrees", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .unit = "deg", .min = 0.0f, .max = 180.0f, .speed = 0.5f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Moves each copy off its even place by up to this angle." },
	LENGTH_KEYS(ANY),
};

static const XwaEffectKeyInfo MOTION_KEYS[] = {
	{ .name = "inherit", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .min = 0.0f, .max = 1.0f, .speed = 0.01f, .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The share of the explosion's velocity it starts with, 0 to 1." },
	{ .name = "speed_m_per_s", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE,
	  .section = XWA_EFFECT_SECTION_PLACEMENT, .main = 1, .logarithmic = 1, .unit = "m/s", .min = 0.0f,
	  .max = NO_LIMIT, .speed = 0.5f, .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Its starting speed along its direction." },
	{ .name = "direction", .where = ANY, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .default_yaml = "outward", .words = W_THROW_DIRECTION, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "outward, random, an axis, or a vector [x, y, z] in the effect's axes." },
	{ .name = "cone_degrees", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .unit = "deg", .min = 0.0f, .max = 180.0f, .speed = 0.5f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "How far it can turn away from its direction." },
	{ .name = "drag_per_s", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .unit = "/s", .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Slows it down: after t seconds, its speed is e^(-drag_per_s t) times its starting speed." },
	{ .name = "acceleration_m_per_s2", .where = ANY, .type = XWA_EFFECT_VALUE_VECTOR,
	  .section = XWA_EFFECT_SECTION_PLACEMENT, .unit = "m/s2", .min = -NO_LIMIT, .max = NO_LIMIT, .speed = 0.1f,
	  .default_yaml = "[0, 0, 0]", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A constant acceleration, in the effect's axes." },
};

static const XwaEffectKeyInfo SPEED_KEYS[] = {
	{ .name = "reference_m", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_TIMING,
	  .main = 1, .logarithmic = 1, .unit = "m", .min = 1e-3f, .max = NO_LIMIT, .speed = 0.5f,
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "A layer this wide, in metres, plays at speed 1." },
	{ .name = "follows_size", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_TIMING,
	  .main = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A layer k times wider plays at speed k to the power of -follows_size. 0 turns this off." },
	{ .name = "times", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_TIMING,
	  .logarithmic = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "An extra factor on the speed." },
};

static const XwaEffectKeyInfo LOOP_KEYS[] = {
	{ .name = "from_ms", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_TIMING,
	  .main = 1, .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Where the loop starts, in flipbook time." },
	{ .name = "to_ms", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_TIMING,
	  .main = 1, .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Where the loop ends, in flipbook time. Without it, the flipbook's end." },
	{ .name = "blend_ms", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_TIMING,
	  .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Fades over the loop's last blend_ms so that any stretch loops without a seam. No longer than "
			  "from_ms, nor than the loop." },
};

static const XwaEffectKeyInfo WHEN_KEYS[XWA_EFFECT_FACT_COUNT] = {
	[XWA_EFFECT_FACT_OBJECT] = { .name = "object", .where = ANY, .type = XWA_EFFECT_VALUE_BOOL,
								 .section = XWA_EFFECT_SECTION_VISIBILITY, .sub_table = XWA_EFFECT_KEYS_NONE,
								 .help = "The game made an explosion object." },
	[XWA_EFFECT_FACT_SURFACE] = { .name = "surface", .where = ANY, .type = XWA_EFFECT_VALUE_BOOL,
								  .section = XWA_EFFECT_SECTION_VISIBILITY, .sub_table = XWA_EFFECT_KEYS_NONE,
								  .help = "The game found the face of the model where it happened, with its normal." },
	[XWA_EFFECT_FACT_HULL_MARK] = { .name = "hull_mark", .where = ANY, .type = XWA_EFFECT_VALUE_BOOL,
									.section = XWA_EFFECT_SECTION_VISIBILITY, .sub_table = XWA_EFFECT_KEYS_NONE,
									.help = "The hit left a new mark on the hull." },
};

static const XwaEffectKeyInfo ROTATION_KEYS[] = {
	{ .name = "along", .where = ANY, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .main = 1, .words = W_AXIS, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The effect's axis that the volume's up points along." },
};

static const XwaEffectKeyInfo EFFECT_LIGHT_KEYS[] = {
	{ .name = "from", .where = ANY, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_LIGHT, .main = 1,
	  .names = XWA_EFFECT_NAMES_LIGHT, .words = W_LIGHT_FROM, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "sixway or volume: the light of the first such layer; curve: a light of its own; or a light's "
			  "name." },
	{ .name = "strength", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_LIGHT,
	  .main = 1, .logarithmic = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Multiplies the light." },
	{ .name = "curve", .where = ANY, .type = XWA_EFFECT_VALUE_CURVE, .section = XWA_EFFECT_SECTION_LIGHT,
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "With from: curve, [[ms, [r, g, b], power_w], ...], with no light after the last point." },
	{ .name = "radius_m", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_LIGHT,
	  .unit = "m", .min = 0.0f, .max = NO_LIMIT, .speed = 0.05f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "The light's size: a hull next to a larger light gets softer "
												 "light." },
	{ .name = "power_w_per_m", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_LIGHT,
	  .unit = "W/m", .min = 0.0f, .max = NO_LIMIT, .speed = 10.0f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "With a curve, the watts added for each metre of the effect's first "
												 "layer's size." },
};

static const XwaEffectKeyInfo DYING_ENTRY_KEYS[] = {
	{ .name = "effect", .where = ANY, .type = XWA_EFFECT_VALUE_NAME, .main = 1, .names = XWA_EFFECT_NAMES_EFFECT,
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "The effect to start." },
	{ .name = "rate_per_s", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_TIMING,
	  .main = 1, .unit = "/s", .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f, .sub_table = XWA_EFFECT_KEYS_RATE,
	  .help = "How many to start per second: a number, or {start, end} from the killing hit to the end of the "
			  "craft's time." },
	{ .name = "count", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_TIMING,
	  .integer = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How many to start at once, at delay_ms." },
	{ .name = "delay_ms", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_TIMING,
	  .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "When the entry starts, after the killing hit." },
	{ .name = "spread", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .sub_table = XWA_EFFECT_KEYS_SPREAD, .help = "Where each effect starts, as a layer's spread, with the craft as "
												  "the source. {shape: hull} puts them on its hull." },
	{ .name = "offset", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .sub_table = XWA_EFFECT_KEYS_OFFSET, .help = "Moves each effect along an axis, as a layer's offset." },
	{ .name = "motion", .where = ANY, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .default_yaml = "object", .words = W_MOTION, .sub_table = XWA_EFFECT_KEYS_MOTION,
	  .help = "How each effect moves, as a layer's motion. source keeps it on the hull." },
};

static const XwaEffectKeyInfo RATE_KEYS[] = {
	{ .name = "start", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_TIMING,
	  .main = 1, .unit = "/s", .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The rate at the killing hit." },
	{ .name = "end", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_TIMING, .main = 1,
	  .unit = "/s", .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The rate at the end of the craft's time." },
};

#define RULE_ALL                                                                                                    \
	(XWA_EFFECT_WHERE_CAUSE_RULE | XWA_EFFECT_WHERE_SHIELDED_RULE | XWA_EFFECT_WHERE_DYING_RULE |                    \
	 XWA_EFFECT_WHERE_MODEL_RULE | XWA_EFFECT_WHERE_MODEL_SHIELDED | XWA_EFFECT_WHERE_MODEL_DYING)

static const XwaEffectKeyInfo RULE_KEYS[] = {
	{ .name = "default", .where = RULE_ALL, .type = XWA_EFFECT_VALUE_NAME, .main = 1,
	  .names = XWA_EFFECT_NAMES_EFFECT, .words = W_NONE, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The effect for this cause, or none." },
	{ .name = "genus",
	  .where = XWA_EFFECT_WHERE_CAUSE_RULE | XWA_EFFECT_WHERE_SHIELDED_RULE | XWA_EFFECT_WHERE_DYING_RULE,
	  .type = XWA_EFFECT_VALUE_MAP, .names = XWA_EFFECT_NAMES_GENUS, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Effects by the genus of what blew up or was hit." },
	{ .name = "type",
	  .where = XWA_EFFECT_WHERE_CAUSE_RULE | XWA_EFFECT_WHERE_SHIELDED_RULE | XWA_EFFECT_WHERE_DYING_RULE,
	  .type = XWA_EFFECT_VALUE_MAP, .names = XWA_EFFECT_NAMES_OBJECT_TYPE, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Effects by the object type of what blew up or was hit." },
	{ .name = "weapon",
	  .where = XWA_EFFECT_WHERE_CAUSE_RULE | XWA_EFFECT_WHERE_SHIELDED_RULE | XWA_EFFECT_WHERE_MODEL_RULE |
			   XWA_EFFECT_WHERE_MODEL_SHIELDED,
	  .type = XWA_EFFECT_VALUE_MAP, .names = XWA_EFFECT_NAMES_WEAPON, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Effects by the weapon of a hit or a detonation." },
	{ .name = "shielded", .where = XWA_EFFECT_WHERE_CAUSE_RULE | XWA_EFFECT_WHERE_MODEL_RULE,
	  .type = XWA_EFFECT_VALUE_MAP, .sub_table = XWA_EFFECT_KEYS_RULE,
	  .help = "For a hit on a target that still had shields: an effect's name, or a rule of its own." },
	{ .name = "draw_dropped", .where = XWA_EFFECT_WHERE_CAUSE_RULE, .type = XWA_EFFECT_VALUE_BOOL,
	  .default_yaml = "true", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "false doesn't draw the explosions that the game dropped because there were too many." },
};

static const XwaEffectKeyInfo EMITTER_KEYS[] = {
	{ .name = "look", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_LOOK, .main = 1,
	  .words = W_NONE, .sub_table = XWA_EFFECT_KEYS_LOOK,
	  .help = "What each particle shows: {sixway: NAME}, {sprite: NAME or GROUP}, or none." },
	{ .name = "offset_m", .where = ANY, .type = XWA_EFFECT_VALUE_VECTOR, .section = XWA_EFFECT_SECTION_EMISSION,
	  .unit = "m", .min = -NO_LIMIT, .max = NO_LIMIT, .speed = 0.1f, .default_yaml = "[0, 0, 0]",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Moves the emitter by [x, y, z] metres in the effect's axes." },
	{ .name = "direction", .where = ANY, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_EMISSION,
	  .default_yaml = "random", .words = W_EMIT_DIRECTION, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Which way the particles leave: random, normal, or a vector [x, y, z]." },
	{ .name = "cone_degrees", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_EMISSION,
	  .unit = "deg", .min = 0.0f, .max = 180.0f, .speed = 0.5f, .default_yaml = "180",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The half angle of the cone around direction that they leave in; 180 is every direction. A pair "
			  "[a, b] turns each one up to a up or down, then up to b sideways." },
	{ .name = "spread", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_EMISSION,
	  .sub_table = XWA_EFFECT_KEYS_SPREAD,
	  .help = "Where the particles are born around the emitter: {shape: sphere or disc, ...a length}." },
	{ .name = "burst", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_EMISSION,
	  .main = 1, .integer = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.2f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Particles born at once when the emitter starts." },
	{ .name = "even", .where = ANY, .type = XWA_EFFECT_VALUE_BOOL, .section = XWA_EFFECT_SECTION_EMISSION,
	  .default_yaml = "false", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The burst leaves in directions spread evenly over the cone." },
	{ .name = "jitter_degrees", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_EMISSION,
	  .unit = "deg", .min = 0.0f, .max = 180.0f, .speed = 0.5f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "With even, moves each direction off its place by up to this "
												 "angle." },
	{ .name = "rate_per_s", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_EMISSION,
	  .main = 1, .logarithmic = 1, .unit = "/s", .min = 0.0f, .max = NO_LIMIT, .speed = 0.5f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Particles born each second while it emits." },
	{ .name = "rate_per_m", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_EMISSION,
	  .logarithmic = 1, .unit = "/m", .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Particles born for each metre the emitter travels. A trail then has no gaps at any speed." },
	{ .name = "emit_ms", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_EMISSION,
	  .main = 1, .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f, .default_yaml = "whole_life",
	  .words = W_WHOLE_LIFE, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How long it emits, or whole_life: for as long as its effect lasts." },
	{ .name = "max_alive", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_EMISSION,
	  .integer = 1, .min = 1.0f, .max = NO_LIMIT, .speed = 1.0f, .default_yaml = "100",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "At most this many of its particles alive at once." },
	{ .name = "inherit_velocity", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE,
	  .section = XWA_EFFECT_SECTION_EMISSION, .min = 0.0f, .max = 1.0f, .speed = 0.01f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "The share of the emitter's velocity that a particle starts with." },
	{ .name = "light", .where = ANY, .type = XWA_EFFECT_VALUE_LIGHT, .section = XWA_EFFECT_SECTION_LIGHT,
	  .names = XWA_EFFECT_NAMES_LIGHT, .sub_table = XWA_EFFECT_KEYS_LIGHT,
	  .help = "A light at the emitter until its last particle dies: a light's name, or a light of its own." },
	/* each particle */
	{ .name = "lifetime_ms", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .main = 1, .unit = "ms", .min = 1.0f, .max = NO_LIMIT, .speed = 5.0f, .default_yaml = "1000",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "How long a particle lives." },
	{ .name = "birth_age_ms", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A particle is born this old, so that they don't all start their life together." },
	{ .name = "speed_m_per_s", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE,
	  .section = XWA_EFFECT_SECTION_PARTICLES, .main = 1, .logarithmic = 1, .unit = "m/s", .min = 0.0f,
	  .max = NO_LIMIT, .speed = 0.5f, .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Its starting speed along its direction." },
	{ .name = "birth_distance_m", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE,
	  .section = XWA_EFFECT_SECTION_PARTICLES, .unit = "m", .min = 0.0f, .max = NO_LIMIT, .speed = 0.05f,
	  .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How far from the emitter it's born, along its direction." },
	{ .name = "drag_per_s", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .unit = "/s", .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Slows it down: after t seconds, its speed is e^(-drag_per_s t) of its starting speed." },
	{ .name = "acceleration_m_per_s2", .where = ANY, .type = XWA_EFFECT_VALUE_VECTOR,
	  .section = XWA_EFFECT_SECTION_PARTICLES, .unit = "m/s2", .min = -NO_LIMIT, .max = NO_LIMIT, .speed = 0.1f,
	  .default_yaml = "[0, 0, 0]", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A constant acceleration in the effect's axes, such as gravity." },
	{ .name = "size_m", .where = ANY, .type = XWA_EFFECT_VALUE_START_END, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .main = 1, .logarithmic = 1, .unit = "m", .min = 1e-3f, .max = NO_LIMIT, .speed = 0.05f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_START_END,
	  .help = "Its width: one number, or {start, end, power}, start + (end - start) f^power over its life." },
	{ .name = "opacity", .where = ANY, .type = XWA_EFFECT_VALUE_START_END, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .main = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_START_END, .help = "One number, or {start, end}, linear over its life." },
	{ .name = "color", .where = ANY, .type = XWA_EFFECT_VALUE_COLOR, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "[1, 1, 1]",
	  .sub_table = XWA_EFFECT_KEYS_START_END,
	  .help = "Flat looks: linear [r, g, b], or {start, end}, that multiplies the picture. Above 1 makes it "
			  "glow." },
	{ .name = "fire_brightness", .where = ANY, .type = XWA_EFFECT_VALUE_START_END,
	  .section = XWA_EFFECT_SECTION_PARTICLES, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_START_END, .help = "Six-way looks: one number, or {start, end}." },
	{ .name = "roll", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .unit = "deg", .min = -NO_LIMIT, .max = NO_LIMIT, .speed = 1.0f, .default_yaml = "random", .words = W_RANDOM,
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Its starting roll in degrees, or random." },
	{ .name = "roll_rate_degrees", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE,
	  .section = XWA_EFFECT_SECTION_PARTICLES, .unit = "deg/s", .min = -NO_LIMIT, .max = NO_LIMIT, .speed = 1.0f,
	  .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Turns it, in degrees per second." },
	{ .name = "stretch_ms", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 1.0f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Stretches it along its motion: its tail is where it was this long ago." },
	{ .name = "play", .where = ANY, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .default_yaml = "life", .words = W_LIFE, .sub_table = XWA_EFFECT_KEYS_PLAY,
	  .help = "How it plays its look: life, once over its life; {life: S}, that share of it; {speed: S}, a six-way "
			  "flipbook at that speed; {frames_per_s: F}, a flat flipbook's pictures at that rate." },
	{ .name = "trail", .where = ANY, .type = XWA_EFFECT_VALUE_NAME, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .names = XWA_EFFECT_NAMES_EMITTER, .words = W_NONE, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "An emitter that each particle carries, from its birth to its death." },
};

static const XwaEffectKeyInfo LOOK_KEYS[] = {
	{ .name = "sixway", .where = XWA_EFFECT_WHERE_SIXWAY_LOOK, .type = XWA_EFFECT_VALUE_ASSET,
	  .section = XWA_EFFECT_SECTION_LOOK, .names = XWA_EFFECT_NAMES_SIXWAY, .main = 1,
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "A six-way flipbook, lit by the scene." },
	{ .name = "sprite", .where = XWA_EFFECT_WHERE_SPRITE_LOOK, .type = XWA_EFFECT_VALUE_ASSET,
	  .section = XWA_EFFECT_SECTION_LOOK, .names = XWA_EFFECT_NAMES_FLAT_OR_GROUP, .main = 1,
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A flat flipbook or an image group, unlit. A list of up to 8 gives each copy of the layer one of "
			  "them." },
	{ .name = "loop", .where = XWA_EFFECT_WHERE_SIXWAY_LOOK | XWA_EFFECT_WHERE_SPRITE_LOOK,
	  .type = XWA_EFFECT_VALUE_BOOL, .section = XWA_EFFECT_SECTION_LOOK, .default_yaml = "false",
	  .sub_table = XWA_EFFECT_KEYS_LOOP,
	  .help = "true plays it again after its end. A six-way look can loop {from_ms, to_ms}." },
	{ .name = "smoke_tint", .where = XWA_EFFECT_WHERE_SIXWAY_LOOK, .type = XWA_EFFECT_VALUE_COLOR,
	  .section = XWA_EFFECT_SECTION_LOOK, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "[1, 1, 1]",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Multiplies the smoke's colour." },
	{ .name = "fire_tint", .where = XWA_EFFECT_WHERE_SIXWAY_LOOK, .type = XWA_EFFECT_VALUE_COLOR,
	  .section = XWA_EFFECT_SECTION_LOOK, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "[1, 1, 1]",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Multiplies the fire's colour." },
	{ .name = "fire_ramp", .where = XWA_EFFECT_WHERE_SIXWAY_LOOK, .type = XWA_EFFECT_VALUE_RAMP,
	  .section = XWA_EFFECT_SECTION_LOOK, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Recolours the fire by how bright it is: [[place, [r, g, b]], ...]." },
	{ .name = "smoke_lighting", .where = XWA_EFFECT_WHERE_SIXWAY_LOOK, .type = XWA_EFFECT_VALUE_NUMBER,
	  .section = XWA_EFFECT_SECTION_LOOK, .logarithmic = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f,
	  .default_yaml = "1", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Multiplies the light that the scene gives the smoke." },
	{ .name = "mirror", .where = XWA_EFFECT_WHERE_SIXWAY_LOOK | XWA_EFFECT_WHERE_SPRITE_LOOK,
	  .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_LOOK, .default_yaml = "false",
	  .words = W_MIRROR, .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Flips the picture left to right." },
};

static const XwaEffectKeyInfo PLAY_KEYS[] = {
	{ .name = "life", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "That share of its look over its life, such as half of its pictures with 0.5." },
	{ .name = "speed", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A six-way flipbook at that speed." },
	{ .name = "frames_per_s", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .unit = "/s", .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A flat flipbook's pictures at that rate." },
};

static const XwaEffectKeyInfo START_END_KEYS[] = {
	{ .name = "start", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .main = 1, .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Its value at the particle's birth." },
	{ .name = "end", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .main = 1, .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Its value at the particle's death." },
	{ .name = "power", .where = XWA_EFFECT_WHERE_SIZE_OVER_LIFE, .type = XWA_EFFECT_VALUE_RANGE,
	  .section = XWA_EFFECT_SECTION_PARTICLES, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "How the size goes from start to end: start + (end - start) "
												 "f^power." },
};

static const XwaEffectKeyInfo LIGHT_KEYS[] = {
	{ .name = "color", .where = ANY, .type = XWA_EFFECT_VALUE_COLOR, .section = XWA_EFFECT_SECTION_LIGHT,
	  .main = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "[1, 1, 0.522522]",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "With power_w: the linear colour." },
	{ .name = "power_w", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_LIGHT,
	  .main = 1, .logarithmic = 1, .unit = "W", .min = 0.0f, .max = NO_LIMIT, .speed = 10.0f,
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The power in watts, as for a Blender point light. 0 gives no light. A light has power_w or curve." },
	{ .name = "fade", .where = ANY, .type = XWA_EFFECT_VALUE_BOOL, .section = XWA_EFFECT_SECTION_LIGHT,
	  .default_yaml = "false", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "With power_w: dims the light to nothing by the time it ends." },
	{ .name = "curve", .where = ANY, .type = XWA_EFFECT_VALUE_CURVE, .section = XWA_EFFECT_SECTION_LIGHT,
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "[[ms, [r, g, b], power_w], ...]: the colour and power at times after the light starts, with no "
			  "light after the last point." },
	{ .name = "power_w_per_m", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_LIGHT,
	  .unit = "W/m", .min = 0.0f, .max = NO_LIMIT, .speed = 10.0f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "With curve: adds that many watts for each metre of the effect's first layer's size." },
	{ .name = "radius_m", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_LIGHT,
	  .unit = "m", .min = 0.0f, .max = NO_LIMIT, .speed = 0.05f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The light's size: a hull next to a larger light gets softer light." },
};

#define TABLE(keys) { keys, (int)(sizeof keys / sizeof keys[0]) }

static const struct {
	const XwaEffectKeyInfo* keys;
	int count;
} TABLES[XWA_EFFECT_KEY_TABLE_COUNT] = {
	[XWA_EFFECT_KEYS_FILE] = TABLE(FILE_KEYS),
	[XWA_EFFECT_KEYS_EFFECT] = TABLE(EFFECT_KEYS),
	[XWA_EFFECT_KEYS_VARIANT] = TABLE(VARIANT_KEYS),
	[XWA_EFFECT_KEYS_LAYER_VARIANTS] = TABLE(LAYER_VARIANTS_KEYS),
	[XWA_EFFECT_KEYS_LAYER] = TABLE(LAYER_KEYS),
	[XWA_EFFECT_KEYS_LENGTH] = TABLE(LENGTH_KEYS),
	[XWA_EFFECT_KEYS_SIZE_START_END] = TABLE(SIZE_START_END_KEYS),
	[XWA_EFFECT_KEYS_COUNT] = TABLE(COUNT_KEYS),
	[XWA_EFFECT_KEYS_OFFSET] = TABLE(OFFSET_KEYS),
	[XWA_EFFECT_KEYS_SPREAD] = TABLE(SPREAD_KEYS),
	[XWA_EFFECT_KEYS_MOTION] = TABLE(MOTION_KEYS),
	[XWA_EFFECT_KEYS_SPEED] = TABLE(SPEED_KEYS),
	[XWA_EFFECT_KEYS_LOOP] = TABLE(LOOP_KEYS),
	[XWA_EFFECT_KEYS_WHEN] = TABLE(WHEN_KEYS),
	[XWA_EFFECT_KEYS_ROTATION] = TABLE(ROTATION_KEYS),
	[XWA_EFFECT_KEYS_EFFECT_LIGHT] = TABLE(EFFECT_LIGHT_KEYS),
	[XWA_EFFECT_KEYS_DYING_ENTRY] = TABLE(DYING_ENTRY_KEYS),
	[XWA_EFFECT_KEYS_RATE] = TABLE(RATE_KEYS),
	[XWA_EFFECT_KEYS_RULE] = TABLE(RULE_KEYS),
	[XWA_EFFECT_KEYS_EMITTER] = TABLE(EMITTER_KEYS),
	[XWA_EFFECT_KEYS_LOOK] = TABLE(LOOK_KEYS),
	[XWA_EFFECT_KEYS_PLAY] = TABLE(PLAY_KEYS),
	[XWA_EFFECT_KEYS_START_END] = TABLE(START_END_KEYS),
	[XWA_EFFECT_KEYS_LIGHT] = TABLE(LIGHT_KEYS),
};

const XwaEffectKeyInfo* XwaEffectKeys_Table(XwaEffectKeyTableId table, int* count) {
	if (table < 0 || table >= XWA_EFFECT_KEY_TABLE_COUNT) {
		if (count)
			*count = 0;
		return NULL;
	}
	if (count)
		*count = TABLES[table].count;
	return TABLES[table].keys;
}

const XwaEffectKeyInfo* XwaEffectKeys_Find(XwaEffectKeyTableId table, const char* name) {
	int count = 0;
	const XwaEffectKeyInfo* keys = XwaEffectKeys_Table(table, &count);
	for (int i = 0; name && i < count; ++i)
		if (strcmp(keys[i].name, name) == 0)
			return &keys[i];
	return NULL;
}
