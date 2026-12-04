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

/* The words that keys accept instead of a value, with the text that the editor shows for each. */
static const XwaEffectWord W_RANDOM[] = { { "random", "random" }, { NULL, NULL } };
static const XwaEffectWord W_FLIPBOOK[] = { { "flipbook", "until its flipbooks end" }, { NULL, NULL } };
static const XwaEffectWord W_WHOLE_LIFE[] = { { "whole_life", "as long as its effect lasts" }, { NULL, NULL } };
static const XwaEffectWord W_MOTION[] = {
	{ "object", "with the explosion" },
	{ "still", "stays where it started" },
	{ "source", "on what blew up" },
	{ NULL, NULL },
};
static const XwaEffectWord W_MIRROR[] = {
	{ "false", "off" }, { "true", "on" }, { "random", "random" }, { NULL, NULL },
};
static const XwaEffectWord W_PLANE[] = {
	{ "random", "random" }, { "normal", "normal" }, { "forward", "forward" },
	{ "up", "up" },         { "right", "right" },   { NULL, NULL },
};
static const XwaEffectWord W_AXIS[] = {
	{ "forward", "forward" }, { "up", "up" }, { "right", "right" }, { "normal", "normal" }, { NULL, NULL },
};
static const XwaEffectWord W_AXIS_OR_CAMERA[] = {
	{ "forward", "forward" }, { "up", "up" }, { "right", "right" }, { "normal", "normal" },
	{ "camera", "toward the camera" }, { NULL, NULL },
};
static const XwaEffectWord W_SHAPE[] = {
	{ "sphere", "sphere" }, { "shell", "shell" }, { "disc", "disc" }, { "ring", "ring" },
	{ "line", "line" },     { "hull", "hull" },   { NULL, NULL },
};
static const XwaEffectWord W_THROW_DIRECTION[] = {
	{ "outward", "outward" }, { "random", "random" }, { "forward", "forward" }, { "up", "up" },
	{ "right", "right" },     { "normal", "normal" }, { NULL, NULL },
};
static const XwaEffectWord W_EMIT_DIRECTION[] = { { "random", "random" }, { "normal", "normal" }, { NULL, NULL } };
static const XwaEffectWord W_SOURCE[] = { { "source", "source" }, { NULL, NULL } };
static const XwaEffectWord W_NONE[] = { { "none", "none" }, { NULL, NULL } };
static const XwaEffectWord W_LIFE[] = { { "life", "over its life" }, { NULL, NULL } };
static const XwaEffectWord W_LIGHT_FROM[] = {
	{ "sixway", "sixway" }, { "volume", "volume" }, { "curve", "curve" }, { NULL, NULL },
};
/* false turns a lens flare off */
static const XwaEffectWord W_FALSE[] = { { "false", "none" }, { NULL, NULL } };

/* The rules about when keys apply and what the game does without them, which several keys share. Each one follows the
   loader function that its comment names. */

static const char* const SHAPES_WITH_AXIS[] = { "disc", "ring", "line", NULL };
static const char* const SHAPE_LINE[] = { "line", NULL };
static const char* const SHAPE_HULL[] = { "hull", NULL };

/* Effects_ReadLayer: a flash without an image group draws only a lens flare, so the settings of its image
   don't apply */
static const XwaEffectCondition NEEDS_FLASH_IMAGE[] = { { .key = "image_group", .where = FLA }, { .key = NULL } };
/* Effects_ReadSpread: only a disc, a ring and a line have an axis; a hull spread has no size */
static const XwaEffectCondition NEEDS_AXIS_SHAPE[] = { { .key = "shape", .any_of = SHAPES_WITH_AXIS },
													   { .key = NULL } };
static const XwaEffectCondition NEEDS_NOT_HULL[] = { { .key = "shape", .any_of = SHAPE_HULL, .negate = 1 },
													 { .key = NULL } };
/* Effects_ReadSpread, Effects_ReadEmitterKeys: jitter moves the copies off their even places */
static const XwaEffectCondition NEEDS_EVEN[] = { { .key = "even" }, { .key = NULL } };
/* Effects_ReadEmitterKeys: a colour is for a flat look, a fire brightness for a six-way look */
static const XwaEffectCondition NEEDS_SPRITE_LOOK[] = { { .key = "look.sprite" }, { .key = NULL } };
static const XwaEffectCondition NEEDS_SIXWAY_LOOK[] = { { .key = "look.sixway" }, { .key = NULL } };
/* Effects_ReadLightDefinition: a light has a curve, or a power with a colour and a fade */
static const XwaEffectCondition NEEDS_CURVE[] = { { .key = "curve" }, { .key = NULL } };
static const XwaEffectCondition NEEDS_NO_CURVE[] = { { .key = "curve", .negate = 1 }, { .key = NULL } };
static const char* const LIGHT_CURVE_REPLACES[] = { "power_w", "color", "fade", NULL };
/* Effects_ReadEmitterKeys: play is life, or a map with one of life, speed and frames_per_s. A flipbook with
   times plays at a speed, an image group at a frame rate. */
static const XwaEffectKeyForm PLAY_FORMS[] = {
	{ .key = "life", .label = "a share over its life" },
	{ .key = "speed", .label = "at a speed" },
	{ .key = "frames_per_s", .label = "at a frame rate", .needs = NEEDS_SPRITE_LOOK },
	{ .key = NULL },
};

/* Effects_CopyEnd: without a duration, a sprite of an image group with a frame rate plays its images once, or
   loops for as long as its effect lasts; a sprite flipbook file plays to its end */
static const XwaEffectCondition NEEDS_FRAME_RATE_LOOP[] = { { .key = "frames_per_s" }, { .key = "loop" },
															{ .key = NULL } };
static const XwaEffectCondition NEEDS_FRAME_RATE[] = { { .key = "frames_per_s" }, { .key = NULL } };
static const XwaEffectUnsetCase UNSET_SPRITE_DURATION[] = {
	{ .where = SPR, .needs = NEEDS_FRAME_RATE_LOOP, .unset = XWA_EFFECT_UNSET_AUTO,
	  .text = "as long as its effect lasts" },
	{ .where = SPR, .needs = NEEDS_FRAME_RATE, .unset = XWA_EFFECT_UNSET_AUTO, .text = "until its images end" },
	{ .where = SPR, .unset = XWA_EFFECT_UNSET_AUTO, .text = "until its flipbook ends" },
	{ .text = NULL },
};
/* Effects_ReadLayer: a flash's image is optional, but a shockwave and a ribbon need one */
static const XwaEffectUnsetCase UNSET_FLASH_IMAGE[] = {
	{ .where = FLA, .unset = XWA_EFFECT_UNSET_OFF, .text = "no image" },
	{ .text = NULL },
};
/* Effects_ReadSpread: without `along`, a line is along forward, and a disc or a ring is around the normal */
static const XwaEffectCondition NEEDS_LINE[] = { { .key = "shape", .any_of = SHAPE_LINE }, { .key = NULL } };
static const XwaEffectUnsetCase UNSET_SPREAD_AXIS[] = {
	{ .needs = NEEDS_LINE, .unset = XWA_EFFECT_UNSET_AUTO, .text = "forward" },
	{ .text = NULL },
};

/* the starting values of the maps and lists that several keys share */
#define LENGTH_YAML "{of: source, scale: 1.0}"
#define OFFSET_YAML "{along: camera, of: source, scale: 0.5}"
#define SPREAD_YAML "{shape: sphere, of: source, scale: 0.5}"
#define RAMP_YAML "[[0.0, [1.0, 0.3, 0.1]], [1.0, [1.0, 0.9, 0.6]]]"
#define LOOP_YAML "{from_ms: 0.0, to_ms: 1000.0}"
#define MOTION_YAML "{speed_m_per_s: 20.0}"

/* the keys of a length, in every table that has one */
#define LENGTH_KEYS(where_)                                                                                         \
	{ .name = "of", .where = (where_), .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_SIZE,         \
	  .label = "Of",                                                                                                \
	  .length_part = 1,                                                                                             \
	  .words = W_SOURCE, .sub_table = XWA_EFFECT_KEYS_NONE,                                                         \
	  .help = "The length scales with the length of what blew up, or of the target that was hit." },                \
	{ .name = "scale", .where = (where_), .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_SIZE,       \
	  .label = "Scale",                                                                                             \
	  .length_part = 1,                                                                                             \
	  .logarithmic = 1, .unit = "x source", .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "1",      \
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "How many times the length of what blew up." },                    \
	{ .name = "min_m", .where = (where_), .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_SIZE,      \
	  .label = "Shortest",                                                                                          \
	  .length_limit = 1,                                                                                            \
	  .unit = "m", .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f, .default_yaml = "0",                                \
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "The shortest length. 0 for no limit." },                          \
	{ .name = "max_m", .where = (where_), .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_SIZE,      \
	  .label = "Longest",                                                                                           \
	  .length_limit = 1,                                                                                            \
	  .unit = "m", .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f, .default_yaml = "0",                                \
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "The longest length. 0 for no limit." },                           \
	{ .name = "metres", .where = (where_), .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_SIZE,      \
	  .label = "Metres",                                                                                            \
	  .length_part = 1,                                                                                             \
	  .logarithmic = 1, .unit = "m", .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f,                                   \
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "A length in metres, whatever the size of what blew up." },        \
	{ .name = "shared", .where = (where_), .type = XWA_EFFECT_VALUE_BOOL, .section = XWA_EFFECT_SECTION_SIZE,       \
	  .label = "Shared",                                                                                            \
	  .length_limit = 1,                                                                                            \
	  .default_yaml = "false", .sub_table = XWA_EFFECT_KEYS_NONE,                                                   \
	  .help = "Divides the length of what blew up by the number of explosions in the series, as for a dying "       \
			  "ship's breakup cloud." }

static const XwaEffectKeyInfo FILE_KEYS[] = {
	{ .name = "effects", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The effects, by name." },
	{ .name = "emitters", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Emitters that particles layers use by name." },
	{ .name = "lights", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Lights that effects and emitters use by name." },
	{ .name = "rules", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Which effect each explosion gets, by its cause." },
};

static const XwaEffectKeyInfo EFFECT_KEYS[] = {
	{ .name = "layers", .where = ANY, .type = XWA_EFFECT_VALUE_LIST, .sub_table = XWA_EFFECT_KEYS_LAYER,
	  .label = "Layers",
	  .help = "What the effect draws. An effect has layers or variants." },
	{ .name = "variants", .where = ANY, .type = XWA_EFFECT_VALUE_LIST, .sub_table = XWA_EFFECT_KEYS_VARIANT,
	  .label = "Variants",
	  .help = "Lists of layers. Each explosion draws one of them, picked by weight." },
	{ .name = "light", .where = ANY, .type = XWA_EFFECT_VALUE_LIGHT, .section = XWA_EFFECT_SECTION_LIGHT,
	  .label = "Light",
	  .names = XWA_EFFECT_NAMES_LIGHT, .words = W_NONE, .sub_table = XWA_EFFECT_KEYS_EFFECT_LIGHT,
	  .help = "The light at the explosion. By default, the light of the first six-way layer, or else of the "
			  "first volume layer." },
	{ .name = "lifetime_ms", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_TIMING,
	  .label = "Lifetime",
	  .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 10.0f, .unset = XWA_EFFECT_UNSET_AUTO,
	  .unset_text = "until its layers end", .words = W_FLIPBOOK, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How long the game keeps the explosion. \"Until its layers end\" leaves out the layers that loop. "
			  "\"Until its flipbooks end\" counts only its six-way and sprite flipbooks. If it shows only image "
			  "groups, the explosion ends after the last image of the group that the game picked, as in the original game." },
	{ .name = "while_dying", .where = ANY, .type = XWA_EFFECT_VALUE_LIST, .sub_table = XWA_EFFECT_KEYS_DYING_ENTRY,
	  .label = "While dying",
	  .help = "For a dying craft's effect: other effects to start on the craft while it dies." },
};

static const XwaEffectKeyInfo VARIANT_KEYS[] = {
	{ .name = "weight", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .min = 0.0f, .max = NO_LIMIT,
	  .label = "Weight",
	  .speed = 0.1f, .default_yaml = "1", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How often the variant is picked, compared with the other variants." },
	{ .name = "layers", .where = ANY, .type = XWA_EFFECT_VALUE_LIST, .sub_table = XWA_EFFECT_KEYS_LAYER,
	  .label = "Layers",
	  .help = "What the variant draws." },
	{ .name = "light", .where = XWA_EFFECT_WHERE_EFFECT_VARIANT, .type = XWA_EFFECT_VALUE_LIGHT,
	  .label = "Light",
	  .section = XWA_EFFECT_SECTION_LIGHT, .names = XWA_EFFECT_NAMES_LIGHT, .words = W_NONE,
	  .sub_table = XWA_EFFECT_KEYS_EFFECT_LIGHT, .help = "The variant's own light, in place of the effect's." },
};

static const XwaEffectKeyInfo LAYER_VARIANTS_KEYS[] = {
	{ .name = "variants", .where = ANY, .type = XWA_EFFECT_VALUE_LIST,
	  .label = "Variants",
	  .sub_table = XWA_EFFECT_KEYS_VARIANT,
	  .help = "Lists of layers. Each explosion draws one of them, picked by weight, separately from the "
			  "effect's variant." },
	{ .name = "when", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_VISIBILITY,
	  .label = "Drawn",
	  .map_label = "only when", .map_yaml = "{object: true}", .drop_when_empty = 1,
	  .unset = XWA_EFFECT_UNSET_OFF, .unset_text = "always", .sub_table = XWA_EFFECT_KEYS_WHEN,
	  .help = "Draws the layer only when these facts about the explosion are true." },
};

/* Effects_ReadLayer: a layer can have offset or offset_m, not both */
static const XwaEffectKeyForm OFFSET_FORMS[] = {
	{ .key = "offset", .label = "along an axis" },
	{ .key = "offset_m", .label = "by x, y, z" },
	{ .key = NULL },
};
static const XwaEffectKeyGroup LAYER_GROUPS[] = {
	{ .label = "Offset", .unset_text = "none", .forms = OFFSET_FORMS,
	  .help = "Moves the layer along an axis or toward the camera, or by x, y and z metres in the effect's axes: x "
			  "to the right, y up, z forward." },
	{ .label = NULL },
};

static const XwaEffectKeyInfo LAYER_KEYS[] = {
	/* the kinds */
	{ .name = "sixway", .where = SIX, .type = XWA_EFFECT_VALUE_ASSET, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Six-way flipbook",
	  .layer_kind = 1,
	  .names = XWA_EFFECT_NAMES_SIXWAY, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A six-way flipbook (flipbooks/NAME_sixway.yaml), lit by the scene." },
	{ .name = "volume", .where = VOL, .type = XWA_EFFECT_VALUE_ASSET, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Volume",
	  .layer_kind = 1,
	  .names = XWA_EFFECT_NAMES_VOLUME, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A volume (volumes/NAME.volume), lit by the scene. Its fallback is drawn where the volume "
			  "isn't." },
	{ .name = "sprite", .where = SPR, .type = XWA_EFFECT_VALUE_ASSET, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Sprite",
	  .layer_kind = 1,
	  .names = XWA_EFFECT_NAMES_FLAT_OR_GROUP, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A sprite flipbook (flipbooks/NAME_sprite.yaml) or an image group, unlit and glowing." },
	{ .name = "flash", .where = FLA, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Flash",
	  .layer_kind = 1,
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A lens flare at the explosion, with an image if it has an image group." },
	{ .name = "shockwave", .where = SHO, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Shockwave",
	  .layer_kind = 1,
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A flat ring fixed in the world, growing from its start size to its end size." },
	{ .name = "particles", .where = PAR, .type = XWA_EFFECT_VALUE_NAME, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Emitter",
	  .layer_kind = 1,
	  .names = XWA_EFFECT_NAMES_EMITTER, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The emitter that makes the particles, from the Emitters tab." },
	{ .name = "ribbon", .where = RIB, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Ribbon",
	  .layer_kind = 1,
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A strip of an image along the layer's path as it moves, such as a warhead's trail." },
	/* the other keys */
	{ .name = "size", .where = PIC | RIB, .type = XWA_EFFECT_VALUE_SIZE, .section = XWA_EFFECT_SECTION_SIZE,
	  .label = "Size",
	  .sub_where = XWA_EFFECT_WHERE_SPRITE_SIZE, .sub_where_in = SPR,
	  .needs = NEEDS_FLASH_IMAGE, .new_yaml = LENGTH_YAML, .split_where = RIB | SHO, .split_only_where = SHO,
	  .sub_table = XWA_EFFECT_KEYS_LENGTH,
	  .help = "How big it is: a share of the length of what blew up, or metres. A shockwave grows from a "
			  "start size to an end size. A ribbon can too: its width when a point is made, and when the "
			  "point dies." },
	{ .name = "count", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_COUNT,
	  .label = "Count",
	  .map_label = "per mesh", .map_yaml = "{per_mesh: fuselage}",
	  .section = XWA_EFFECT_SECTION_PLACEMENT, .integer = 1, .min = 0.0f, .max = 64.0f, .speed = 0.1f,
	  .default_yaml = "1", .sub_table = XWA_EFFECT_KEYS_COUNT,
	  .help = "How many copies of the layer. Per mesh: one copy for each mesh of a type in the model of what "
			  "blew up. Spread places the copies." },
	{ .name = "offset", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_MAP,
	  .label = "Offset",
	  .map_label = "along an axis", .map_yaml = OFFSET_YAML,
	  .section = XWA_EFFECT_SECTION_PLACEMENT, .unset = XWA_EFFECT_UNSET_OFF, .unset_text = "none",
	  .sub_table = XWA_EFFECT_KEYS_OFFSET, .help = "Moves the layer along an axis, or toward the camera." },
	{ .name = "offset_m", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_VECTOR,
	  .label = "Offset",
	  .section = XWA_EFFECT_SECTION_PLACEMENT, .unit = "m", .min = -NO_LIMIT, .max = NO_LIMIT, .speed = 0.1f,
	  .default_yaml = "[0, 0, 0]", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Moves the layer by x, y and z metres in the effect's axes: x to the right, y up, z forward." },
	{ .name = "spread", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_MAP,
	  .label = "Spread",
	  .map_label = "in a shape", .map_yaml = SPREAD_YAML,
	  .section = XWA_EFFECT_SECTION_PLACEMENT, .unset = XWA_EFFECT_UNSET_OFF, .unset_text = "at one point",
	  .sub_table = XWA_EFFECT_KEYS_SPREAD,
	  .help = "Places each copy at its own point in a shape: a sphere, a shell, a disc, a ring, a line, or the "
			  "hull." },
	{ .name = "motion", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_CHOICE,
	  .label = "Motion",
	  .map_label = "thrown", .map_yaml = MOTION_YAML,
	  .section = XWA_EFFECT_SECTION_PLACEMENT, .default_yaml = "object", .words = W_MOTION,
	  .sub_table = XWA_EFFECT_KEYS_MOTION,
	  .help = "How it moves. \"On what blew up\" also means on the target that was hit, and \"thrown\" sends "
			  "it off at a speed, in a direction." },
	{ .name = "delay_ms", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_RANGE,
	  .label = "Delay",
	  .section = XWA_EFFECT_SECTION_TIMING, .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f,
	  .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE, .help = "When the layer starts, after the explosion." },
	{ .name = "speed", .where = SIX | SPR | VOL, .type = XWA_EFFECT_VALUE_RANGE,
	  .label = "Speed",
	  .map_label = "follows the size", .map_yaml = "{reference_m: 10.0, follows_size: 0.5}",
	  .section = XWA_EFFECT_SECTION_TIMING, .logarithmic = 1, .min = 0.0f, .max = NO_LIMIT,
	  .speed = 0.01f, .default_yaml = "1", .sub_table = XWA_EFFECT_KEYS_SPEED,
	  .help = "How fast it plays. With \"follows the size\", a bigger layer plays more slowly. Volumes only look "
			  "right up to 1." },
	{ .name = "start_ms", .where = SIX | SPR | VOL, .type = XWA_EFFECT_VALUE_RANGE,
	  .section = XWA_EFFECT_SECTION_TIMING, .label = "Start at",
	  .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How far into its flipbook or volume it starts. An image group has no times." },
	{ .name = "frames_per_s", .where = SPR, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_TIMING,
	  .label = "Frames per second",
	  .unit = "/s", .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f, .unset = XWA_EFFECT_UNSET_AUTO,
	  .unset_text = "once over the duration", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How fast an image group's images play. A sprite flipbook has its own times: use the speed." },
	{ .name = "loop", .where = SIX | SPR, .type = XWA_EFFECT_VALUE_BOOL, .section = XWA_EFFECT_SECTION_TIMING,
	  .label = "Loop",
	  .map_label = "a stretch", .map_yaml = LOOP_YAML, .map_where = SIX | SPR,
	  .default_yaml = "false", .sub_table = XWA_EFFECT_KEYS_LOOP,
	  .help = "Starts it again when it ends. A six-way or sprite flipbook can loop a stretch of it, but not "
			  "an image group." },
	{ .name = "duration_ms", .where = SPR | FLA | SHO, .type = XWA_EFFECT_VALUE_RANGE,
	  .label = "Duration",
	  .unset_cases = UNSET_SPRITE_DURATION,
	  .section = XWA_EFFECT_SECTION_TIMING, .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f,
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How long it shows. A sprite of an image group needs it, or a frame rate. A sprite flipbook "
			  "has its own times: use the speed." },
	{ .name = "lifetime_ms", .where = RIB, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_TIMING,
	  .label = "Lifetime",
	  .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How long each point of the ribbon lives." },
	{ .name = "repeat", .where = RIB, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Repeat",
	  .min = 0.0f, .max = NO_LIMIT, .speed = 0.05f, .default_yaml = "1", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How many times the image repeats over a point's life." },
	{ .name = "fade_in_ms", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_RANGE,
	  .label = "Fade in",
	  .section = XWA_EFFECT_SECTION_OPACITY, .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f,
	  .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How long the opacity takes to rise from 0 at the start. For a ribbon, at the start of each point's "
			  "life." },
	{ .name = "fade_out_ms", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_RANGE,
	  .label = "Fade out",
	  .section = XWA_EFFECT_SECTION_OPACITY, .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f,
	  .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How long the opacity takes to fall to 0 at the end. For a ribbon, at the end of each point's life." },
	{ .name = "opacity", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_RANGE,
	  .label = "Opacity",
	  .section = XWA_EFFECT_SECTION_OPACITY, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f,
	  .default_yaml = "1", .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Multiplies the opacity." },
	{ .name = "roll", .where = SIX | SPR | FLA, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Roll",
	  .needs = NEEDS_FLASH_IMAGE,
	  .unit = "deg", .min = -NO_LIMIT, .max = NO_LIMIT, .speed = 1.0f, .default_yaml = "random", .words = W_RANDOM,
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "The starting roll on screen, in degrees, or random." },
	{ .name = "roll_rate_degrees", .where = SIX | SPR | FLA, .type = XWA_EFFECT_VALUE_RANGE,
	  .label = "Roll rate",
	  .needs = NEEDS_FLASH_IMAGE,
	  .section = XWA_EFFECT_SECTION_LOOK, .unit = "deg/s", .min = -NO_LIMIT, .max = NO_LIMIT, .speed = 1.0f,
	  .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Turns it on screen, in degrees per second." },
	{ .name = "mirror", .where = SIX | SPR, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Mirror",
	  .default_yaml = "false", .words = W_MIRROR, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Flips the picture left to right. A six-way flipbook's lighting is flipped too." },
	{ .name = "rotation", .where = VOL, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .label = "Rotation",
	  .map_label = "along an axis", .map_yaml = "{along: up}",
	  .default_yaml = "random", .words = W_RANDOM, .sub_table = XWA_EFFECT_KEYS_ROTATION,
	  .help = "Which way the volume's up points: random, or along one of the effect's axes." },
	{ .name = "fallback", .where = VOL, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Fallback",
	  .own_block = 1,
	  .unset = XWA_EFFECT_UNSET_AUTO, .unset_text = "the volume's sprite flipbook", .sub_table = XWA_EFFECT_KEYS_LAYER,
	  .help = "A layer drawn where the volume isn't drawn." },
	{ .name = "smoke_tint", .where = SIX, .type = XWA_EFFECT_VALUE_COLOR, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Smoke tint",
	  .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "[1, 1, 1]", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Multiplies the smoke's colour, for black soot or green smoke." },
	{ .name = "fire_tint", .where = SIX, .type = XWA_EFFECT_VALUE_COLOR, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Fire tint",
	  .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "[1, 1, 1]", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Multiplies the fire's colour, for a redder or yellower fire." },
	{ .name = "fire_brightness", .where = SIX, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Fire brightness",
	  .logarithmic = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Multiplies the fire's brightness." },
	{ .name = "fire_ramp", .where = SIX, .type = XWA_EFFECT_VALUE_RAMP, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Fire ramp",
	  .new_yaml = RAMP_YAML,
	  .unset = XWA_EFFECT_UNSET_OFF, .unset_text = "none", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Recolours the fire by how bright it is, from 0, the darkest, to 1, the brightest." },
	{ .name = "smoke_lighting", .where = SIX, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Smoke lighting",
	  .logarithmic = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Multiplies the light that the scene gives the smoke." },
	{ .name = "color", .where = SPR | FLA | SHO | RIB, .type = XWA_EFFECT_VALUE_COLOR,
	  .label = "Colour",
	  .needs = NEEDS_FLASH_IMAGE,
	  .section = XWA_EFFECT_SECTION_LOOK, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f,
	  .default_yaml = "[1, 1, 1]", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A linear colour that multiplies the image. Above 1, it glows brighter." },
	{ .name = "lens_flare", .where = FLA, .type = XWA_EFFECT_VALUE_CURVE_STRENGTH, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Lens flare",
	  .new_yaml = "[[0.0, 0.0], [50.0, 0.2], [250.0, 0.0]]",
	  .unset = XWA_EFFECT_UNSET_AUTO, .unset_text = "a short peak at the start", .words = W_FALSE,
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "The flare's strength over time. 1 is as bright as a sun's flare." },
	{ .name = "image_group", .where = FLA | SHO | RIB, .type = XWA_EFFECT_VALUE_ASSET,
	  .label = "Image group",
	  .unset_cases = UNSET_FLASH_IMAGE,
	  .section = XWA_EFFECT_SECTION_LOOK, .names = XWA_EFFECT_NAMES_GROUP, .integer = 1, .min = 1.0f,
	  .max = NO_LIMIT, .speed = 1.0f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The image group that holds the image to draw. A flash without one draws only its lens flare." },
	{ .name = "frame", .where = FLA | SHO | RIB, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Frame",
	  .needs = NEEDS_FLASH_IMAGE,
	  .integer = 1, .min = 1.0f, .max = NO_LIMIT, .speed = 0.1f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "The image's number in its group, from 1." },
	{ .name = "plane", .where = SHO, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .label = "Plane",
	  .default_yaml = "random", .words = W_PLANE, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The axis that the ring's plane is perpendicular to, or random." },
	{ .name = "linger", .where = PIC | PAR, .type = XWA_EFFECT_VALUE_BOOL, .section = XWA_EFFECT_SECTION_TIMING,
	  .label = "Linger",
	  .default_yaml = "true", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Keeps playing after the game ends the explosion." },
	{ .name = "min_screen_px", .where = PIC | RIB, .type = XWA_EFFECT_VALUE_NUMBER,
	  .label = "Smallest on screen",
	  .section = XWA_EFFECT_SECTION_VISIBILITY, .unit = "px", .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f,
	  .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Not drawn while it's narrower than this on screen." },
	{ .name = "min_distance", .where = SIX | SPR | FLA, .type = XWA_EFFECT_VALUE_LENGTH,
	  .label = "Closest size",
	  .new_yaml = LENGTH_YAML,
	  .section = XWA_EFFECT_SECTION_VISIBILITY, .unset = XWA_EFFECT_UNSET_OFF, .unset_text = "no limit",
	  .sub_table = XWA_EFFECT_KEYS_LENGTH,
	  .help = "When the camera is closer than this, the layer stops getting bigger on screen." },
	{ .name = "max_distance_m", .where = FLA, .type = XWA_EFFECT_VALUE_NUMBER,
	  .label = "Farthest flare",
	  .section = XWA_EFFECT_SECTION_VISIBILITY, .unit = "m", .min = 0.0f, .max = NO_LIMIT, .speed = 1.0f,
	  .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "No lens flare when the flash is farther from the camera than this. 0 for no limit." },
	{ .name = "emitter", .where = PAR, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_EMISSION,
	  .label = "Emitter",
	  .own_block = 1, .drop_when_empty = 1,
	  .unset = XWA_EFFECT_UNSET_OFF, .unset_text = "none", .sub_table = XWA_EFFECT_KEYS_EMITTER,
	  .help = "Settings of the emitter that this layer changes for itself." },
	{ .name = "when", .where = PIC | PAR | RIB, .type = XWA_EFFECT_VALUE_MAP,
	  .label = "Drawn",
	  .map_label = "only when", .map_yaml = "{object: true}", .drop_when_empty = 1,
	  .section = XWA_EFFECT_SECTION_VISIBILITY, .unset = XWA_EFFECT_UNSET_OFF, .unset_text = "always",
	  .sub_table = XWA_EFFECT_KEYS_WHEN,
	  .help = "Draws the layer only when these facts about the explosion are true." },
};

static const XwaEffectKeyInfo LENGTH_KEYS[] = {
	LENGTH_KEYS(ANY),
	{ .name = "per_pixel", .where = XWA_EFFECT_WHERE_SPRITE_SIZE, .type = XWA_EFFECT_VALUE_BOOL,
	  .label = "Per pixel",
	  .section = XWA_EFFECT_SECTION_SIZE, .default_yaml = "false", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "For a sprite: the length is per pixel of the group's widest image, so larger images in a "
			  "mod's atlas draw larger." },
};

static const XwaEffectKeyInfo SIZE_START_END_KEYS[] = {
	{ .name = "start", .where = ANY, .type = XWA_EFFECT_VALUE_LENGTH, .section = XWA_EFFECT_SECTION_SIZE,
	  .label = "Start",
	  .new_yaml = LENGTH_YAML,
	  .sub_table = XWA_EFFECT_KEYS_LENGTH, .help = "The size at the start: a shockwave's, or a ribbon point's at its "
													"birth." },
	{ .name = "end", .where = ANY, .type = XWA_EFFECT_VALUE_LENGTH, .section = XWA_EFFECT_SECTION_SIZE,
	  .label = "End",
	  .new_yaml = LENGTH_YAML,
	  .sub_table = XWA_EFFECT_KEYS_LENGTH, .help = "The size at the end: a shockwave's, or a ribbon point's at its "
												  "death." },
};

static const XwaEffectKeyInfo COUNT_KEYS[] = {
	{ .name = "per_mesh", .where = ANY, .type = XWA_EFFECT_VALUE_NAME, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .label = "Per mesh of type",
	  .names = XWA_EFFECT_NAMES_MESH_TYPE, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "One copy for each mesh of this type, such as fuselage or engine, in the model of what blew "
			  "up." },
};

static const XwaEffectKeyInfo OFFSET_KEYS[] = {
	{ .name = "along", .where = ANY, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .label = "Along",
	  .words = W_AXIS_OR_CAMERA, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The axis it moves along: forward, up, right, normal, or camera, toward the camera wherever it "
			  "is." },
	LENGTH_KEYS(ANY),
};

static const XwaEffectKeyInfo SPREAD_KEYS[] = {
	{ .name = "shape", .where = ANY, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .label = "Shape",
	  .default_yaml = "sphere", .words = W_SHAPE, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Sphere: inside a ball. Shell: on its surface. Disc and ring: inside and on the edge of a disc. "
			  "Line: along an axis. Hull: on the model of what blew up." },
	{ .name = "along", .where = ANY, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .label = "Along",
	  .needs = NEEDS_AXIS_SHAPE, .unset_cases = UNSET_SPREAD_AXIS,
	  .unset = XWA_EFFECT_UNSET_AUTO, .unset_text = "normal", .words = W_AXIS, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The axis of a disc or a ring, or the direction of a line." },
	{ .name = "even", .where = ANY, .type = XWA_EFFECT_VALUE_BOOL, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .label = "Even",
	  .default_yaml = "false", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Spreads the copies evenly instead of at random." },
	{ .name = "jitter_degrees", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .label = "Jitter",
	  .needs = NEEDS_EVEN,
	  .unit = "deg", .min = 0.0f, .max = 180.0f, .speed = 0.5f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Moves each copy off its even place by up to this angle." },
	LENGTH_KEYS(ANY),
};

static const XwaEffectKeyInfo MOTION_KEYS[] = {
	{ .name = "inherit", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .label = "Inherit",
	  .min = 0.0f, .max = 1.0f, .speed = 0.01f, .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The share of the explosion's velocity it starts with, 0 to 1." },
	{ .name = "speed_m_per_s", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE,
	  .label = "Speed",
	  .section = XWA_EFFECT_SECTION_PLACEMENT, .logarithmic = 1, .unit = "m/s", .min = 0.0f,
	  .max = NO_LIMIT, .speed = 0.5f, .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Its starting speed along its direction." },
	{ .name = "direction", .where = ANY, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .label = "Direction",
	  .vector_form = 1,
	  .default_yaml = "outward", .words = W_THROW_DIRECTION, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Outward, random, along an axis, or a vector in the effect's axes." },
	{ .name = "cone_degrees", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .label = "Cone",
	  .unit = "deg", .min = 0.0f, .max = 180.0f, .speed = 0.5f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "How far it can turn away from its direction." },
	{ .name = "drag_per_s", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .label = "Drag",
	  .unit = "/s", .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Slows it down: after t seconds, its speed is e^(-drag \xC3\x97 t) times its starting speed." },
	{ .name = "acceleration_m_per_s2", .where = ANY, .type = XWA_EFFECT_VALUE_VECTOR,
	  .label = "Acceleration",
	  .section = XWA_EFFECT_SECTION_PLACEMENT, .unit = "m/s2", .min = -NO_LIMIT, .max = NO_LIMIT, .speed = 0.1f,
	  .default_yaml = "[0, 0, 0]", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A constant acceleration, in the effect's axes." },
};

static const XwaEffectKeyInfo SPEED_KEYS[] = {
	{ .name = "reference_m", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_TIMING,
	  .label = "Reference size",
	  .logarithmic = 1, .unit = "m", .min = 1e-3f, .max = NO_LIMIT, .speed = 0.5f,
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "A layer this wide, in metres, plays at speed 1." },
	{ .name = "follows_size", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_TIMING,
	  .label = "Follows size",
	  .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A layer k times wider plays at speed k to the power of minus this. 0 turns this off." },
	{ .name = "times", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_TIMING,
	  .label = "Times",
	  .logarithmic = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Multiplies the speed." },
};

static const XwaEffectKeyInfo LOOP_KEYS[] = {
	{ .name = "from_ms", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_TIMING,
	  .label = "From",
	  .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Where the loop starts, in flipbook time." },
	{ .name = "to_ms", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_TIMING,
	  .label = "To",
	  .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f, .unset = XWA_EFFECT_UNSET_AUTO,
	  .unset_text = "the flipbook's end", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Where the loop ends, in flipbook time." },
	{ .name = "blend_ms", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_TIMING,
	  .label = "Blend",
	  .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f, .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Blends the end of the loop into its start over this time, so that any stretch loops without a "
			  "seam. At most the loop's start, and at most the loop's length." },
};

static const XwaEffectKeyInfo WHEN_KEYS[XWA_EFFECT_FACT_COUNT] = {
	[XWA_EFFECT_FACT_OBJECT] = { .name = "object", .where = ANY, .type = XWA_EFFECT_VALUE_BOOL,
								 .label = "Object",
								 .section = XWA_EFFECT_SECTION_VISIBILITY, .unset = XWA_EFFECT_UNSET_OFF,
								 .unset_text = "any", .sub_table = XWA_EFFECT_KEYS_NONE,
								 .help = "The game made an explosion object. Dropped explosions, the effects "
										 "that a dying craft starts and events without an explosion have "
										 "none." },
	[XWA_EFFECT_FACT_SURFACE] = { .name = "surface", .where = ANY, .type = XWA_EFFECT_VALUE_BOOL,
								  .label = "Surface",
								  .section = XWA_EFFECT_SECTION_VISIBILITY, .unset = XWA_EFFECT_UNSET_OFF,
								  .unset_text = "any", .sub_table = XWA_EFFECT_KEYS_NONE,
								  .help = "The game found the face of the model that was hit, with its "
										  "normal. No for a hit on the model's box, as for most hits on "
										  "fighters." },
	[XWA_EFFECT_FACT_HULL_MARK] = { .name = "hull_mark", .where = ANY, .type = XWA_EFFECT_VALUE_BOOL,
									.label = "Hull mark",
									.section = XWA_EFFECT_SECTION_VISIBILITY, .unset = XWA_EFFECT_UNSET_OFF,
									.unset_text = "any", .sub_table = XWA_EFFECT_KEYS_NONE,
									.help = "The hit left a new mark on the hull." },
};

static const XwaEffectKeyInfo ROTATION_KEYS[] = {
	{ .name = "along", .where = ANY, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .label = "Along",
	  .words = W_AXIS, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The effect's axis that the volume's up points along." },
};

static const XwaEffectKeyInfo EFFECT_LIGHT_KEYS[] = {
	{ .name = "from", .where = ANY, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_LIGHT,
	  .label = "From",
	  .names = XWA_EFFECT_NAMES_LIGHT, .words = W_LIGHT_FROM, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "sixway or volume: the light of the first such layer; curve: a light of its own; or a light's "
			  "name." },
	{ .name = "strength", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_LIGHT,
	  .label = "Strength",
	  .logarithmic = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Multiplies the light." },
	{ .name = "curve", .where = ANY, .type = XWA_EFFECT_VALUE_CURVE_LIGHT, .section = XWA_EFFECT_SECTION_LIGHT,
	  .label = "Curve",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The light's colour and power over time. No light after the last point." },
	{ .name = "radius_m", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_LIGHT,
	  .label = "Radius",
	  .unit = "m", .min = 0.0f, .max = NO_LIMIT, .speed = 0.05f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "The light's size: a hull next to a larger light gets softer "
												 "light." },
	{ .name = "power_w_per_m", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_LIGHT,
	  .label = "Power per metre",
	  .unit = "W/m", .min = 0.0f, .max = NO_LIMIT, .speed = 10.0f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "The watts added for each metre of the effect's first layer's "
												 "size." },
};

static const XwaEffectKeyInfo DYING_ENTRY_KEYS[] = {
	{ .name = "effect", .where = ANY, .type = XWA_EFFECT_VALUE_NAME, .names = XWA_EFFECT_NAMES_EFFECT,
	  .label = "Effect",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "The effect to start." },
	{ .name = "rate_per_s", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_TIMING,
	  .label = "Rate per second",
	  .map_label = "start to end",
	  .unit = "/s", .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f, .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_RATE,
	  .help = "How many to start each second: one rate, or a rate that changes from the killing hit to when "
			  "the craft blows up." },
	{ .name = "count", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_TIMING,
	  .label = "Count",
	  .integer = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f, .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How many to start at once, after the delay." },
	{ .name = "delay_ms", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_TIMING,
	  .label = "Delay",
	  .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "When the entry starts, after the killing hit." },
	{ .name = "spread", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .label = "Spread",
	  .map_label = "in a shape", .map_yaml = SPREAD_YAML,
	  .unset = XWA_EFFECT_UNSET_OFF, .unset_text = "at the craft's centre", .sub_table = XWA_EFFECT_KEYS_SPREAD,
	  .help = "Where each effect starts, like a layer's spread, with the craft as what blew up. The hull shape "
			  "puts them on its hull." },
	{ .name = "offset", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .label = "Offset",
	  .map_label = "along an axis", .map_yaml = "{along: forward, of: source, scale: 0.5}",
	  .unset = XWA_EFFECT_UNSET_OFF, .unset_text = "none", .sub_table = XWA_EFFECT_KEYS_OFFSET,
	  .help = "Moves each effect along an axis, like a layer's offset." },
	{ .name = "motion", .where = ANY, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_PLACEMENT,
	  .label = "Motion",
	  .map_label = "thrown", .map_yaml = MOTION_YAML,
	  .default_yaml = "object", .words = W_MOTION, .sub_table = XWA_EFFECT_KEYS_MOTION,
	  .help = "How each effect moves, like a layer's motion. On what blew up keeps it on the craft." },
};

static const XwaEffectKeyInfo RATE_KEYS[] = {
	{ .name = "start", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_TIMING,
	  .label = "Start",
	  .unit = "/s", .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The rate at the killing hit." },
	{ .name = "end", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_TIMING,
	  .label = "End",
	  .unit = "/s", .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The rate when the craft blows up." },
};

#define RULE_ALL                                                                                                    \
	(XWA_EFFECT_WHERE_CAUSE_RULE | XWA_EFFECT_WHERE_SHIELDED_RULE | XWA_EFFECT_WHERE_DYING_RULE |                    \
	 XWA_EFFECT_WHERE_MODEL_RULE | XWA_EFFECT_WHERE_MODEL_SHIELDED | XWA_EFFECT_WHERE_MODEL_DYING)

/* In the order the game tries them (Effects_RuleEffect, Effects_TableEffect): the `shielded` part first for a hit
   on shields, then weapon, type, genus and default. */
static const XwaEffectKeyInfo RULE_KEYS[] = {
	{ .name = "shielded", .label = "On shields", .where = XWA_EFFECT_WHERE_CAUSE_RULE | XWA_EFFECT_WHERE_MODEL_RULE,
	  .type = XWA_EFFECT_VALUE_MAP, .sub_table = XWA_EFFECT_KEYS_RULE, .cause_needs = XWA_EFFECT_CAUSE_ON_SHIELDS,
	  .help = "For a hit on a target that still had shields. These entries come first; when none matches, the "
			  "rule's other entries are tried." },
	{ .name = "weapon", .label = "By weapon",
	  .where = XWA_EFFECT_WHERE_CAUSE_RULE | XWA_EFFECT_WHERE_SHIELDED_RULE | XWA_EFFECT_WHERE_MODEL_RULE |
			   XWA_EFFECT_WHERE_MODEL_SHIELDED,
	  .type = XWA_EFFECT_VALUE_MAP, .names = XWA_EFFECT_NAMES_WEAPON, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .cause_needs = XWA_EFFECT_CAUSE_HAS_WEAPON, .help = "Effects by the weapon of a hit or a detonation." },
	{ .name = "type", .label = "By object type",
	  .where = XWA_EFFECT_WHERE_CAUSE_RULE | XWA_EFFECT_WHERE_SHIELDED_RULE | XWA_EFFECT_WHERE_DYING_RULE,
	  .type = XWA_EFFECT_VALUE_MAP, .names = XWA_EFFECT_NAMES_OBJECT_TYPE, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Effects by the object type of what blew up or was hit." },
	{ .name = "genus", .label = "By genus",
	  .where = XWA_EFFECT_WHERE_CAUSE_RULE | XWA_EFFECT_WHERE_SHIELDED_RULE | XWA_EFFECT_WHERE_DYING_RULE,
	  .type = XWA_EFFECT_VALUE_MAP, .names = XWA_EFFECT_NAMES_GENUS, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Effects by the genus of what blew up or was hit." },
	{ .name = "default", .label = "Otherwise", .where = RULE_ALL, .type = XWA_EFFECT_VALUE_NAME,
	  .names = XWA_EFFECT_NAMES_EFFECT, .words = W_NONE, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The effect when no entry above matches. None draws nothing." },
	{ .name = "draw_dropped", .label = "Draw dropped", .where = XWA_EFFECT_WHERE_CAUSE_RULE,
	  .type = XWA_EFFECT_VALUE_BOOL, .default_yaml = "true", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .cause_needs = XWA_EFFECT_CAUSE_DROPPED,
	  .help = "Draws the explosions that the game dropped because there were too many. It applies to the "
			  "explosions that this rule gives an effect." },
};

static const XwaEffectKeyInfo EMITTER_KEYS[] = {
	{ .name = "look", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_LOOK,
	  .label = "Look",
	  .words = W_NONE, .sub_table = XWA_EFFECT_KEYS_LOOK,
	  .help = "What each particle shows: a six-way flipbook, a sprite flipbook or an image group, or none." },
	{ .name = "offset_m", .where = ANY, .type = XWA_EFFECT_VALUE_VECTOR, .section = XWA_EFFECT_SECTION_EMISSION,
	  .label = "Offset",
	  .unit = "m", .min = -NO_LIMIT, .max = NO_LIMIT, .speed = 0.1f, .default_yaml = "[0, 0, 0]",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Moves the emitter by x, y and z metres in the effect's axes." },
	{ .name = "direction", .where = ANY, .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_EMISSION,
	  .label = "Direction",
	  .vector_form = 1,
	  .default_yaml = "random", .words = W_EMIT_DIRECTION, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Which way the particles leave: random, along the surface's normal, or a vector." },
	{ .name = "cone_degrees", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_EMISSION,
	  .label = "Cone",
	  .pair = 1,
	  .unit = "deg", .min = 0.0f, .max = 180.0f, .speed = 0.5f, .default_yaml = "180",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Half the angle of the cone that particles leave in, around their direction. 180 is every "
			  "direction. With two angles, the first is up or down and the second sideways." },
	{ .name = "spread", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_EMISSION,
	  .label = "Spread",
	  .map_label = "in a shape", .map_yaml = SPREAD_YAML,
	  .unset = XWA_EFFECT_UNSET_OFF, .unset_text = "at the emitter", .sub_table = XWA_EFFECT_KEYS_SPREAD,
	  .help = "Where particles are born around the emitter: in a sphere or a disc." },
	{ .name = "burst", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_EMISSION,
	  .label = "Burst",
	  .integer = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.2f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "How many particles are born at once when the emitter "
												 "starts." },
	{ .name = "even", .where = ANY, .type = XWA_EFFECT_VALUE_BOOL, .section = XWA_EFFECT_SECTION_EMISSION,
	  .label = "Even",
	  .default_yaml = "false", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The burst leaves in directions spread evenly over the cone." },
	{ .name = "jitter_degrees", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_EMISSION,
	  .label = "Jitter",
	  .needs = NEEDS_EVEN,
	  .unit = "deg", .min = 0.0f, .max = 180.0f, .speed = 0.5f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Moves each direction off its even place by up to this angle." },
	{ .name = "rate_per_s", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_EMISSION,
	  .label = "Rate per second",
	  .logarithmic = 1, .unit = "/s", .min = 0.0f, .max = NO_LIMIT, .speed = 0.5f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Particles born each second while it emits." },
	{ .name = "rate_per_m", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_EMISSION,
	  .label = "Rate per metre",
	  .logarithmic = 1, .unit = "/m", .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Particles born for each metre the emitter travels. A trail then has no gaps at any speed." },
	{ .name = "emit_ms", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_EMISSION,
	  .label = "Emits for",
	  .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f, .default_yaml = "whole_life", .words = W_WHOLE_LIFE,
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "How long it emits." },
	{ .name = "max_alive", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_EMISSION,
	  .label = "Most alive",
	  .integer = 1, .min = 1.0f, .max = NO_LIMIT, .speed = 1.0f, .default_yaml = "100",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "The most particles it can have alive at once." },
	{ .name = "inherit_velocity", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE,
	  .label = "Inherit velocity",
	  .section = XWA_EFFECT_SECTION_EMISSION, .min = 0.0f, .max = 1.0f, .speed = 0.01f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "How much of the emitter's velocity a particle starts with, "
												 "from 0 to 1." },
	{ .name = "light", .where = ANY, .type = XWA_EFFECT_VALUE_LIGHT, .section = XWA_EFFECT_SECTION_LIGHT,
	  .label = "Light",
	  .map_label = "its own light", .map_yaml = "{color: [1.0, 0.8, 0.5], power_w: 500.0}",
	  .names = XWA_EFFECT_NAMES_LIGHT, .unset = XWA_EFFECT_UNSET_OFF, .unset_text = "none", .words = W_NONE,
	  .sub_table = XWA_EFFECT_KEYS_LIGHT, .help = "A light at the emitter until its last particle dies." },
	/* each particle */
	{ .name = "lifetime_ms", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .label = "Lifetime",
	  .unit = "ms", .min = 1.0f, .max = NO_LIMIT, .speed = 5.0f, .default_yaml = "1000",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "How long a particle lives." },
	{ .name = "birth_age_ms", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .label = "Age at birth",
	  .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 5.0f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How far into its life a particle is born, so that they don't all start together." },
	{ .name = "speed_m_per_s", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE,
	  .label = "Speed",
	  .section = XWA_EFFECT_SECTION_PARTICLES, .logarithmic = 1, .unit = "m/s", .min = 0.0f,
	  .max = NO_LIMIT, .speed = 0.5f, .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Its starting speed along its direction." },
	{ .name = "birth_distance_m", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE,
	  .label = "Distance at birth",
	  .section = XWA_EFFECT_SECTION_PARTICLES, .unit = "m", .min = 0.0f, .max = NO_LIMIT, .speed = 0.05f,
	  .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How far from the emitter it's born, along its direction." },
	{ .name = "drag_per_s", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .label = "Drag",
	  .unit = "/s", .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Slows it down: after t seconds, its speed is e^(-drag \xC3\x97 t) times its starting speed." },
	{ .name = "acceleration_m_per_s2", .where = ANY, .type = XWA_EFFECT_VALUE_VECTOR,
	  .label = "Acceleration",
	  .section = XWA_EFFECT_SECTION_PARTICLES, .unit = "m/s2", .min = -NO_LIMIT, .max = NO_LIMIT, .speed = 0.1f,
	  .default_yaml = "[0, 0, 0]", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A constant acceleration in the effect's axes, such as gravity." },
	{ .name = "size_m", .where = ANY, .type = XWA_EFFECT_VALUE_START_END, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .label = "Size",
	  .map_label = "start to end", .sub_where = XWA_EFFECT_WHERE_SIZE_OVER_LIFE,
	  .logarithmic = 1, .unit = "m", .min = 1e-3f, .max = NO_LIMIT, .speed = 0.05f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_START_END,
	  .help = "Its width: one value, or from a start to an end over its life." },
	{ .name = "opacity", .where = ANY, .type = XWA_EFFECT_VALUE_START_END, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .label = "Opacity",
	  .map_label = "start to end",
	  .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "1", .sub_table = XWA_EFFECT_KEYS_START_END,
	  .help = "One value, or from a start to an end over its life." },
	{ .name = "color", .where = ANY, .type = XWA_EFFECT_VALUE_COLOR, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .label = "Colour",
	  .needs = NEEDS_SPRITE_LOOK, .map_label = "start to end",
	  .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "[1, 1, 1]",
	  .sub_table = XWA_EFFECT_KEYS_START_END,
	  .help = "A linear colour that multiplies the picture: one value, or from a start to an end. Above 1, it "
			  "glows." },
	{ .name = "fire_brightness", .where = ANY, .type = XWA_EFFECT_VALUE_START_END,
	  .label = "Fire brightness",
	  .needs = NEEDS_SIXWAY_LOOK, .map_label = "start to end",
	  .section = XWA_EFFECT_SECTION_PARTICLES, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_START_END,
	  .help = "Multiplies the fire: one value, or from a start to an end." },
	{ .name = "roll", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .label = "Roll",
	  .unit = "deg", .min = -NO_LIMIT, .max = NO_LIMIT, .speed = 1.0f, .default_yaml = "random", .words = W_RANDOM,
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Its starting roll in degrees, or random." },
	{ .name = "roll_rate_degrees", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE,
	  .label = "Roll rate",
	  .section = XWA_EFFECT_SECTION_PARTICLES, .unit = "deg/s", .min = -NO_LIMIT, .max = NO_LIMIT, .speed = 1.0f,
	  .default_yaml = "0", .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Turns it, in degrees per second." },
	{ .name = "stretch_ms", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .label = "Stretch",
	  .unit = "ms", .min = 0.0f, .max = NO_LIMIT, .speed = 1.0f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Stretches it along its motion: its tail is where it was this long ago." },
	{ .name = "play", .where = ANY, .type = XWA_EFFECT_VALUE_MAP, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .label = "Play",
	  .map_forms = PLAY_FORMS,
	  .default_yaml = "life", .words = W_LIFE, .sub_table = XWA_EFFECT_KEYS_PLAY,
	  .help = "How its look plays: once over the particle's life, a share of it over its life, at a speed for a "
			  "six-way or sprite flipbook, or at a frame rate for an image group." },
	{ .name = "trail", .where = ANY, .type = XWA_EFFECT_VALUE_NAME, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .label = "Trail",
	  .names = XWA_EFFECT_NAMES_EMITTER, .unset = XWA_EFFECT_UNSET_OFF, .unset_text = "none", .words = W_NONE,
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "An emitter that each particle carries, from its birth to its death." },
};

static const XwaEffectKeyInfo LOOK_KEYS[] = {
	{ .name = "sixway", .where = XWA_EFFECT_WHERE_SIXWAY_LOOK, .type = XWA_EFFECT_VALUE_ASSET,
	  .label = "Six-way flipbook",
	  .section = XWA_EFFECT_SECTION_LOOK, .names = XWA_EFFECT_NAMES_SIXWAY,
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "A six-way flipbook, lit by the scene." },
	{ .name = "sprite", .where = XWA_EFFECT_WHERE_SPRITE_LOOK, .type = XWA_EFFECT_VALUE_ASSET,
	  .label = "Sprite",
	  .choice_list = 1,
	  .section = XWA_EFFECT_SECTION_LOOK, .names = XWA_EFFECT_NAMES_FLAT_OR_GROUP, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "A sprite flipbook or an image group, unlit. With several choices, each copy of the layer shows "
			  "one of them." },
	{ .name = "loop", .where = XWA_EFFECT_WHERE_SIXWAY_LOOK | XWA_EFFECT_WHERE_SPRITE_LOOK,
	  .label = "Loop",
	  .map_label = "a stretch", .map_yaml = LOOP_YAML,
	  .map_where = XWA_EFFECT_WHERE_SIXWAY_LOOK | XWA_EFFECT_WHERE_SPRITE_LOOK,
	  .type = XWA_EFFECT_VALUE_BOOL, .section = XWA_EFFECT_SECTION_LOOK, .default_yaml = "false",
	  .sub_table = XWA_EFFECT_KEYS_LOOP,
	  .help = "Plays it again after its end. A six-way or sprite flipbook can loop a stretch of it, but not "
			  "an image group." },
	{ .name = "smoke_tint", .where = XWA_EFFECT_WHERE_SIXWAY_LOOK, .type = XWA_EFFECT_VALUE_COLOR,
	  .label = "Smoke tint",
	  .section = XWA_EFFECT_SECTION_LOOK, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "[1, 1, 1]",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Multiplies the smoke's colour." },
	{ .name = "fire_tint", .where = XWA_EFFECT_WHERE_SIXWAY_LOOK, .type = XWA_EFFECT_VALUE_COLOR,
	  .label = "Fire tint",
	  .section = XWA_EFFECT_SECTION_LOOK, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "[1, 1, 1]",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Multiplies the fire's colour." },
	{ .name = "fire_ramp", .where = XWA_EFFECT_WHERE_SIXWAY_LOOK, .type = XWA_EFFECT_VALUE_RAMP,
	  .label = "Fire ramp",
	  .new_yaml = RAMP_YAML,
	  .section = XWA_EFFECT_SECTION_LOOK, .unset = XWA_EFFECT_UNSET_OFF, .unset_text = "none",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Recolours the fire by how bright it is, from 0, the darkest, to 1, the brightest." },
	{ .name = "smoke_lighting", .where = XWA_EFFECT_WHERE_SIXWAY_LOOK, .type = XWA_EFFECT_VALUE_NUMBER,
	  .label = "Smoke lighting",
	  .section = XWA_EFFECT_SECTION_LOOK, .logarithmic = 1, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f,
	  .default_yaml = "1", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Multiplies the light that the scene gives the smoke." },
	{ .name = "mirror", .where = XWA_EFFECT_WHERE_SIXWAY_LOOK | XWA_EFFECT_WHERE_SPRITE_LOOK,
	  .label = "Mirror",
	  .type = XWA_EFFECT_VALUE_CHOICE, .section = XWA_EFFECT_SECTION_LOOK, .default_yaml = "false",
	  .words = W_MIRROR, .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Flips the picture left to right." },
};

static const XwaEffectKeyInfo PLAY_KEYS[] = {
	{ .name = "life", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .label = "Share",
	  .new_yaml = "1.0",
	  .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Plays this share of its look over its life: 0.5 shows half of its pictures." },
	{ .name = "speed", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .label = "Speed",
	  .new_yaml = "1.0",
	  .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How fast its flipbook plays: 1 is the flipbook's own speed. Not for an image group." },
	{ .name = "frames_per_s", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .label = "Frame rate",
	  .unit = "/s", .min = 0.0f, .max = NO_LIMIT, .speed = 0.1f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "How many of its image group's pictures it shows each second." },
};

static const XwaEffectKeyInfo START_END_KEYS[] = {
	{ .name = "start", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .label = "Start",
	  .from_parent = 1,
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Its value at the particle's birth." },
	{ .name = "end", .where = ANY, .type = XWA_EFFECT_VALUE_RANGE, .section = XWA_EFFECT_SECTION_PARTICLES,
	  .label = "End",
	  .from_parent = 1,
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "Its value at the particle's death." },
	{ .name = "power", .where = XWA_EFFECT_WHERE_SIZE_OVER_LIFE, .type = XWA_EFFECT_VALUE_RANGE,
	  .label = "Power",
	  .section = XWA_EFFECT_SECTION_PARTICLES, .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "1",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "How the size goes from start to end: 1 is steady, above 1 "
												 "starts slowly, below 1 starts quickly." },
};

static const XwaEffectKeyInfo LIGHT_KEYS[] = {
	{ .name = "color", .where = ANY, .type = XWA_EFFECT_VALUE_COLOR, .section = XWA_EFFECT_SECTION_LIGHT,
	  .label = "Colour",
	  .needs = NEEDS_NO_CURVE,
	  .min = 0.0f, .max = NO_LIMIT, .speed = 0.01f, .default_yaml = "[1, 1, 0.522522]",
	  .sub_table = XWA_EFFECT_KEYS_NONE, .help = "The light's linear colour." },
	{ .name = "power_w", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_LIGHT,
	  .label = "Power",
	  .needs = NEEDS_NO_CURVE,
	  .logarithmic = 1, .unit = "W", .min = 0.0f, .max = NO_LIMIT, .speed = 10.0f, .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The power in watts, as for a Blender point light. 0 gives no light." },
	{ .name = "fade", .where = ANY, .type = XWA_EFFECT_VALUE_BOOL, .section = XWA_EFFECT_SECTION_LIGHT,
	  .label = "Fade",
	  .needs = NEEDS_NO_CURVE,
	  .default_yaml = "false", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Dims the light to nothing by the time it ends." },
	{ .name = "curve", .where = ANY, .type = XWA_EFFECT_VALUE_CURVE_LIGHT, .section = XWA_EFFECT_SECTION_LIGHT,
	  .label = "Curve",
	  .new_yaml = "[[0, [1.0, 0.6, 0.3], 200000.0], [400, [1.0, 0.6, 0.3], 0.0]]",
	  .replaces = LIGHT_CURVE_REPLACES,
	  .unset = XWA_EFFECT_UNSET_OFF, .unset_text = "none", .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The light's colour and power over time, from when it starts, in place of its power, colour and "
			  "fade. No light after the last point." },
	{ .name = "power_w_per_m", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_LIGHT,
	  .label = "Power per metre",
	  .needs = NEEDS_CURVE,
	  .unit = "W/m", .min = 0.0f, .max = NO_LIMIT, .speed = 10.0f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "Adds that many watts for each metre of the effect's first layer's size." },
	{ .name = "radius_m", .where = ANY, .type = XWA_EFFECT_VALUE_NUMBER, .section = XWA_EFFECT_SECTION_LIGHT,
	  .label = "Radius",
	  .unit = "m", .min = 0.0f, .max = NO_LIMIT, .speed = 0.05f, .default_yaml = "0",
	  .sub_table = XWA_EFFECT_KEYS_NONE,
	  .help = "The light's size: a hull next to a larger light gets softer light." },
};

#define TABLE(keys) { keys, (int)(sizeof keys / sizeof keys[0]), ANY, NULL, NULL, NULL, NULL }

static const XwaEffectKeyTable TABLES[XWA_EFFECT_KEY_TABLE_COUNT] = {
	[XWA_EFFECT_KEYS_FILE] = TABLE(FILE_KEYS),
	[XWA_EFFECT_KEYS_EFFECT] = TABLE(EFFECT_KEYS),
	[XWA_EFFECT_KEYS_VARIANT] = TABLE(VARIANT_KEYS),
	[XWA_EFFECT_KEYS_LAYER_VARIANTS] = TABLE(LAYER_VARIANTS_KEYS),
	[XWA_EFFECT_KEYS_LAYER] = { LAYER_KEYS, (int)(sizeof LAYER_KEYS / sizeof LAYER_KEYS[0]), ANY, NULL, NULL, NULL,
								LAYER_GROUPS },
	[XWA_EFFECT_KEYS_LENGTH] = { LENGTH_KEYS, (int)(sizeof LENGTH_KEYS / sizeof LENGTH_KEYS[0]),
								 XWA_EFFECT_WHERE_OTHER_LENGTH, NULL, NULL, NULL, NULL },
	[XWA_EFFECT_KEYS_SIZE_START_END] = TABLE(SIZE_START_END_KEYS),
	[XWA_EFFECT_KEYS_COUNT] = TABLE(COUNT_KEYS),
	[XWA_EFFECT_KEYS_OFFSET] = { OFFSET_KEYS, (int)(sizeof OFFSET_KEYS / sizeof OFFSET_KEYS[0]), ANY, "Distance",
								 "How far it moves: a share of the length of what blew up, or metres.", NULL, NULL },
	[XWA_EFFECT_KEYS_SPREAD] = { SPREAD_KEYS, (int)(sizeof SPREAD_KEYS / sizeof SPREAD_KEYS[0]), ANY, "Size",
								 "The shape's size: a share of the length of what blew up, or metres.",
								 NEEDS_NOT_HULL, NULL },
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
	[XWA_EFFECT_KEYS_START_END] = { START_END_KEYS, (int)(sizeof START_END_KEYS / sizeof START_END_KEYS[0]),
									XWA_EFFECT_WHERE_OTHER_OVER_LIFE, NULL, NULL, NULL, NULL },
	[XWA_EFFECT_KEYS_LIGHT] = TABLE(LIGHT_KEYS),
};

const XwaEffectKeyTable* XwaEffectKeys_TableInfo(XwaEffectKeyTableId table) {
	return table >= 0 && table < XWA_EFFECT_KEY_TABLE_COUNT ? &TABLES[table] : NULL;
}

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
