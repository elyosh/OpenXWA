#ifndef XWA_RUNTIME_MODELS_EFFECTS_H
#define XWA_RUNTIME_MODELS_EFFECTS_H

/* Effects: named effects made of layers, the emitters of their particles, and the rules that pick an effect
 * for each explosion (modding/effects.md). OpenXWA's stock file, resources/remaster/effects/effects.yaml, is
 * read first, then the mod's flight/effects/effects.yaml. A mod's effect or emitter replaces the stock one
 * with the same name. A mod's rule for a cause comes first; when it gives an explosion no effect, the stock
 * rule for that cause is used.
 *
 * A rule picks the effect from the explosion's record (effect_records.h): its cause, the genus and object
 * type of what blew up or was hit, the weapon, and whether the target still had shields. A model's settings
 * file can have its own rules and scale its explosions (the `effects` group). Its rule for a cause comes
 * first; when it gives an explosion no effect, the mod's rule is used, then the stock rule. The variant comes
 * from a hash of the explosion's slot and start tick, not from the game's random generators, so a film always
 * picks the same variants.
 *
 * The `dying` rule picks an effect for a craft while it dies. Its `while_dying` entries start other effects
 * on the craft, and its layers are drawn on the craft. The renderer starts them, not the game, so they change
 * nothing in the simulation. The `chaff` rule picks an effect for a craft while it drops chaff.
 *
 * Events without an explosion (effect_records.h) have rules too, by cause. Their effect is alive while its
 * source exists, or until its `lifetime_ms`.
 *
 * Read the files after the mod renames object types (XwaCraftDefinitions_Apply): the mod's rules use the new
 * names. The stock file uses the stock names. Mistakes are logged with their line and the entry is skipped. A
 * mod file that can't be read stops the game, as other mod files do. */

#include <stddef.h>
#include <stdint.h>

#include "xwa_runtime/models/effect_records.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The tables' entries keep the node of the file's tree that each was read from (effects.c keeps the trees),
 * so that the effect editor can go from one to the other. The nodes change with every read and rebuild. */
struct AeronConfigNode;
struct AeronConfigFile;

#define XWA_EFFECTS_MOD_PATH "flight/effects/effects.yaml"
#define XWA_EFFECTS_STOCK_PATH "remaster/effects/effects.yaml"
/* The mod's folders of the flipbooks (<name>.yaml, six-way or flat) and the volumes (<name>.volume and
 * <name>.yaml) that the effects use. */
#define XWA_EFFECTS_FLIPBOOK_DIR "flight/effects/flipbooks"
#define XWA_EFFECTS_VOLUME_DIR "flight/effects/volumes"

/* What a flipbook file is, as its `kind` says. */
typedef enum XwaEffectFlipbookKind {
	XWA_EFFECT_FLIPBOOK_MISSING = 0, /* there's no such file, or it can't be read */
	XWA_EFFECT_FLIPBOOK_SIXWAY,      /* `kind: sixway`: a six-way flipbook, lit by the scene */
	XWA_EFFECT_FLIPBOOK_FLAT,        /* `kind: flat`: a flat flipbook, unlit */
} XwaEffectFlipbookKind;

/* Returns the kind of the flipbook XWA_EFFECTS_FLIPBOOK_DIR/<name>.yaml. Reads each file once, until
 * XwaEffects_ForgetFlipbooks or the effects are loaded again. */
XwaEffectFlipbookKind XwaEffects_FlipbookKind(const char* name);
/* Forgets what XwaEffects_FlipbookKind read, so that its next calls read the files again, for files that
 * changed while the game runs. */
void XwaEffects_ForgetFlipbooks(void);

/* The effect of an explosion that no rule matches. It isn't drawn. */
#define XWA_EFFECT_NONE 0xffffu
/* The effect of an explosion whose rule says `none`. It isn't drawn. */
#define XWA_EFFECT_HIDDEN 0xfffeu

/* A value from the file: a number (low == high), or a range [low, high]. Each explosion picks its own value
 * in the range and keeps it. */
typedef struct XwaEffectRange {
	float low, high;
} XwaEffectRange;

/* A length: `value` times the length of what blew up (of_source), or `value` metres. */
typedef struct XwaEffectLength {
	uint8_t of_source;
	/* a flat flipbook's size only: the length is per pixel of its pictures, of an image group's widest image
	   at its atlas size (classic_w), so a mod's bigger images draw bigger. XwaEffectCopyTiming.size_m, and so
	   the speed that follows the size and the light's power_w_per_m, leave this factor out. */
	uint8_t per_pixel;
	/* for of_source: the source's length is divided by the count of the explosion's series
	   (XwaExplosionRecord.count). A breakup cloud's 1 to 4 explosions, or 6 for the Super Star Destroyer,
	   share their ship's length. */
	uint8_t shared;
	XwaEffectRange value;
	float min_m, max_m; /* for of_source: the shortest and longest length in metres, 0 for no limit */
} XwaEffectLength;

/* The axes of an effect, fixed when the explosion starts. */
typedef enum XwaEffectAxis {
	XWA_EFFECT_AXIS_FORWARD = 0,
	XWA_EFFECT_AXIS_UP,
	XWA_EFFECT_AXIS_RIGHT,
	XWA_EFFECT_AXIS_NORMAL, /* the outward normal of the surface that exploded or was hit */
	/* For an offset only: toward the camera, on every frame. It isn't one of the effect's fixed axes. */
	XWA_EFFECT_AXIS_CAMERA,
	/* For a shockwave's plane and a volume's up: a random direction for each explosion. */
	XWA_EFFECT_AXIS_RANDOM = 0xff,
} XwaEffectAxis;

/* A layer's kind. A `flipbook` layer is a six-way flipbook layer or a flat flipbook layer, as its file says;
 * an image group is a flat flipbook. */
typedef enum XwaEffectLayerKind {
	XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK = 0,
	XWA_EFFECT_LAYER_VOLUME,
	XWA_EFFECT_LAYER_FLAT_FLIPBOOK,
	XWA_EFFECT_LAYER_FLASH,
	XWA_EFFECT_LAYER_SHOCKWAVE,
	XWA_EFFECT_LAYER_PARTICLES, /* an emitter of particles */
	/* a strip of an image along the path of the layer as it moves, such as a warhead's trail */
	XWA_EFFECT_LAYER_RIBBON,
	/* a list of variants, one of which is drawn for each explosion: first_variant and variant_count */
	XWA_EFFECT_LAYER_VARIANTS,
} XwaEffectLayerKind;

/* A fact of a layer's `when` (XwaEffectLayer.when): the layer is drawn whatever it is, only when it's true,
 * or only when it's false. */
typedef enum XwaEffectWhen {
	XWA_EFFECT_WHEN_ALWAYS = 0,
	XWA_EFFECT_WHEN_TRUE,
	XWA_EFFECT_WHEN_FALSE,
} XwaEffectWhen;

/* The facts that a layer's `when` tests (XwaEffectLayer.when). */
typedef enum XwaEffectFact {
	XWA_EFFECT_FACT_OBJECT = 0, /* the game placed an explosion object for the event */
	/* the game found the face where it happened, with its normal (XWA_EXPLOSION_RECORD_HAS_NORMAL): false for
	   a hit on the model's box, and for a component whose swept test found nothing */
	XWA_EFFECT_FACT_SURFACE,
	XWA_EFFECT_FACT_HULL_MARK, /* the hit left a new mark on the hull */
	XWA_EFFECT_FACT_COUNT
} XwaEffectFact;

typedef enum XwaEffectOffsetKind {
	XWA_EFFECT_OFFSET_NONE = 0,
	XWA_EFFECT_OFFSET_ALONG_AXIS, /* `offset`: a length along offset_axis */
	XWA_EFFECT_OFFSET_VECTOR,     /* `offset_m`: offset_vector_m */
} XwaEffectOffsetKind;

typedef enum XwaEffectSpreadShape {
	XWA_EFFECT_SPREAD_NONE = 0,
	XWA_EFFECT_SPREAD_SPHERE,
	XWA_EFFECT_SPREAD_SHELL,
	XWA_EFFECT_SPREAD_DISC,
	XWA_EFFECT_SPREAD_RING,
	XWA_EFFECT_SPREAD_LINE,
	XWA_EFFECT_SPREAD_HULL, /* on the model of what blew up, as it was posed when the explosion started */
} XwaEffectSpreadShape;

typedef enum XwaEffectMotion {
	XWA_EFFECT_MOTION_OBJECT = 0, /* follows the game's explosion object */
	XWA_EFFECT_MOTION_STILL,      /* stays where it started */
	XWA_EFFECT_MOTION_THROWN,     /* thrown from where it started, then slowed by drag */
	/* stays at its point on what blew up or was hit, moving and turning with it while it exists, then moves
	   on at its last velocity. Without a source, as `object`. */
	XWA_EFFECT_MOTION_SOURCE,
} XwaEffectMotion;

/* The direction a thrown layer starts in. */
typedef enum XwaEffectDirection {
	XWA_EFFECT_DIRECTION_OUTWARD = 0, /* from the explosion through the copy's starting point */
	XWA_EFFECT_DIRECTION_RANDOM,
	XWA_EFFECT_DIRECTION_AXIS,   /* along direction_axis */
	XWA_EFFECT_DIRECTION_VECTOR, /* along direction_vector, in the effect's axes */
} XwaEffectDirection;

typedef enum XwaEffectMirror {
	XWA_EFFECT_MIRROR_NO = 0,
	XWA_EFFECT_MIRROR_YES,
	XWA_EFFECT_MIRROR_RANDOM,
} XwaEffectMirror;

#define XWA_EFFECT_NAME_MAX 64
/* The most flipbooks that an emitter's look picks from. */
#define XWA_EFFECT_LOOK_CHOICES 8
#define XWA_EFFECT_RAMP_MAX 8
#define XWA_EFFECT_CURVE_MAX 16

/* A layer of an effect, as the file gives it. Times are in milliseconds and angles in degrees. Vectors are in
 * the effect's axes: x right, y up, z forward. */
typedef struct XwaEffectLayer {
	uint8_t kind; /* XwaEffectLayerKind */
	/* a six-way flipbook, or a flat flipbook with image_group 0: the flipbook
	   flight/effects/flipbooks/<asset>.yaml; volume: the volume flight/effects/volumes/<asset>.volume */
	char asset[XWA_EFFECT_NAME_MAX];
	/* a flat flipbook: the image group, or 0 for a flat flipbook file; flash, shockwave and ribbon: the image
	   group (0 for none) and the image in it, from 1 */
	int image_group, frame;
	/* a flat flipbook, and flash, shockwave or ribbon with an image: the flat flipbook it shows; volume
	   without a `fallback`: its flat flipbook, which it draws where it gets no volume. An index for
	   XwaEffects_FlatAt, or -1. */
	int flat;
	XwaEffectRange count; /* how many copies, whole numbers */
	/* -1, or a mesh type (AERON_FLIGHT_MESH_TYPES): then the layer has one copy per mesh of that type in its
	   source's model, instead of `count` */
	int8_t count_per_mesh;
	/* the size; for a shockwave, its width at the start and at the end; for a ribbon, its width at a point's
	   birth and at its death, when has_size_end is set (else it keeps `size`) */
	XwaEffectLength size, size_end;
	uint8_t has_size_end;
	uint8_t offset_kind; /* XwaEffectOffsetKind */
	uint8_t offset_axis; /* XwaEffectAxis */
	XwaEffectLength offset;
	float offset_vector_m[3];
	uint8_t spread;      /* XwaEffectSpreadShape */
	uint8_t spread_axis; /* disc and ring: the axis across them; line: the axis along it */
	uint8_t spread_even; /* the copies are spread evenly instead of at random */
	XwaEffectLength spread_length;
	XwaEffectRange jitter_degrees;
	uint8_t motion;    /* XwaEffectMotion */
	uint8_t direction; /* XwaEffectDirection */
	uint8_t direction_axis;
	float direction_vector[3];
	/* a thrown layer: the share of the explosion's velocity it keeps, its starting speed, the angle it can
	   turn from its direction, and how fast drag slows it */
	XwaEffectRange inherit, speed_m_per_s, cone_degrees, drag_per_s;
	float acceleration_m_per_s2[3];
	XwaEffectRange delay_ms;
	/* The playback speed. With speed_reference_m, the speed also follows the size: a layer k times wider than
	   speed_reference_m metres plays at k^(-speed_follows_size) times `speed`. */
	XwaEffectRange speed;
	float speed_reference_m, speed_follows_size;
	/* A ribbon's fades are those of each of its points, at the start and at the end of the point's life. */
	XwaEffectRange start_ms, frames_per_s, duration_ms, fade_in_ms, fade_out_ms, opacity;
	uint8_t has_frames_per_s, has_duration, loop, linger;
	/* ribbon: how long each point lives, and how many times the image repeats over a point's life */
	XwaEffectRange lifetime_ms;
	float repeat;
	/* a six-way or a flat flipbook file, with `loop`: the stretch of the flipbook that loops
	   (AeronSixwayFlipbookLoop), in flipbook time like start_ms; loop_to_ms 0 means the flipbook's end */
	float loop_from_ms, loop_to_ms, loop_blend_ms;
	uint8_t random_roll; /* 1: a random starting roll; 0: roll_degrees */
	XwaEffectRange roll_degrees, roll_rate_degrees;
	uint8_t mirror; /* XwaEffectMirror */
	/* volume: the effect axis that its up (+Y) turns to, or XWA_EFFECT_AXIS_RANDOM; the layer drawn where it
	   gets no volume, an index for XwaEffects_Layer, or -1 for the volume's flat flipbook */
	uint8_t volume_up_axis;
	int fallback_layer;
	/* a six-way flipbook: how it changes the flipbook's look (AeronSceneSixwaySpriteLook) */
	XwaEffectRange smoke_tint[3], fire_tint[3], fire_brightness, smoke_lighting;
	int fire_ramp_count;
	float fire_ramp_at[XWA_EFFECT_RAMP_MAX], fire_ramp_color[XWA_EFFECT_RAMP_MAX][3];
	/* a flat flipbook, flash, shockwave and ribbon: the linear RGB that multiplies the image */
	XwaEffectRange color[3];
	/* flash: the lens flare's strength at lens_flare_ms after the flash starts, linear in between.
	   lens_flare_count is 0 for the default curve (a short peak at the start) and -1 for no lens flare. */
	int lens_flare_count;
	float lens_flare_ms[XWA_EFFECT_CURVE_MAX];
	XwaEffectRange lens_flare_strength[XWA_EFFECT_CURVE_MAX];
	/* shockwave: the effect axis that its plane is across, or XWA_EFFECT_AXIS_RANDOM */
	uint8_t plane_normal;
	float min_screen_px;
	/* a flipbook and a flash: when the camera is closer than this, the layer is drawn as big as it looks
	   from this distance, so it stops getting bigger on screen. 0 for no limit. */
	XwaEffectLength min_distance;
	/* flash: no lens flare farther than this from the camera, in metres; 0 for no limit */
	float max_distance_m;
	/* particles: the emitter, an index for XwaEffects_Emitter, or -1 when there's none of its name. With its
	   own `emitter` keys, the layer has an emitter of its own, without a name. */
	int emitter;
	/* variants: the layer's variants, an index for XwaEffects_Variant, and their count */
	int first_variant, variant_count;
	/* `when`: an XwaEffectWhen for each fact (XwaEffectFact); the layer is drawn when they all hold */
	uint8_t when[XWA_EFFECT_FACT_COUNT];
	/* the layer's map in the file */
	const struct AeronConfigNode* node;
} XwaEffectLayer;

/* A light's colour, power and size: a light of the `lights` section, or one written in an effect's or an
 * emitter's `light`. Its time starts when the effect starts, or for an emitter's light, when the emitter
 * starts. An emitter's light ends when the emitter's last particle dies. An effect's light without a curve
 * ends when the effect's last layer ends. */
typedef struct XwaEffectLightDefinition {
	/* Without a curve (curve_count 0): power_w watts of the linear colour `color`, until the light ends. With
	   `fade`, the power drops to 0 at the end. With a curve: the linear colour and the power in watts at
	   curve_ms, linear in between, and no light after the last point. */
	float color[3], power_w;
	uint8_t fade;
	int curve_count;
	float curve_ms[XWA_EFFECT_CURVE_MAX], curve_rgb[XWA_EFFECT_CURVE_MAX][3],
		curve_power_w[XWA_EFFECT_CURVE_MAX];
	/* with a curve: the watts added for each metre of the effect's first layer's size */
	float power_w_per_m;
	/* the light's radius: a hull next to a larger light gets softer light */
	float radius_m;
} XwaEffectLightDefinition;

/* What an emitter's particles look like. */
typedef enum XwaEffectLookKind {
	XWA_EFFECT_LOOK_NONE = 0,        /* nothing: its particles only carry their trails */
	XWA_EFFECT_LOOK_SIXWAY_FLIPBOOK, /* six-way flipbooks, named in look_assets */
	/* flat flipbooks: image groups of look_groups, or where it's 0, the flat flipbook
	   flipbooks/<look_assets>.yaml */
	XWA_EFFECT_LOOK_FLAT_FLIPBOOK,
} XwaEffectLookKind;

/* The direction an emitter's particles leave in. */
typedef enum XwaEffectEmitDirection {
	XWA_EFFECT_EMIT_RANDOM = 0,
	XWA_EFFECT_EMIT_NORMAL, /* the effect's normal */
	XWA_EFFECT_EMIT_VECTOR, /* direction_vector, in the effect's axes */
} XwaEffectEmitDirection;

/* How a particle plays its look. */
typedef enum XwaEffectPlay {
	XWA_EFFECT_PLAY_LIFE = 0, /* play_rate times the flipbook or the pictures over its life: once with 1 */
	XWA_EFFECT_PLAY_SPEED,    /* a flipbook file at play_rate times its speed */
	XWA_EFFECT_PLAY_FRAMES_PER_S, /* an image group's pictures at play_rate a second */
} XwaEffectPlay;

/* An emitter of particles, as the file gives it (15.3 and 15.4 of the effects' keys). Times are in
 * milliseconds and angles in degrees. Vectors are in the effect's axes: x right, y up, z forward. Each range
 * is drawn for each copy of its layer (the emitter's own values) or for each particle (the particles'
 * values). */
typedef struct XwaEffectEmitter {
	char name[XWA_EFFECT_NAME_MAX]; /* "" for a layer's own emitter */
	/* the look: its kind, its flipbook, whether it loops (a flipbook file: from loop_from_ms to
	   loop_to_ms, 0 for the end; an image group: its pictures play again), and the six-way settings of
	   13.1 */
	uint8_t look_kind; /* XwaEffectLookKind */
	/* its flipbooks, look_count of them: each copy of its layer shows one, picked with the hash */
	int look_count;
	char look_assets[XWA_EFFECT_LOOK_CHOICES][XWA_EFFECT_NAME_MAX];
	int look_groups[XWA_EFFECT_LOOK_CHOICES];
	uint8_t look_loop;
	float loop_from_ms, loop_to_ms;
	float smoke_tint[3], fire_tint[3], smoke_lighting;
	int fire_ramp_count;
	float fire_ramp_at[XWA_EFFECT_RAMP_MAX], fire_ramp_color[XWA_EFFECT_RAMP_MAX][3];
	uint8_t mirror; /* XwaEffectMirror */
	/* where particles are born: offset_m from the layer's copy, plus a point in `spread` (a sphere or a disc
	   across spread_axis), and in which direction they leave: within cone_degrees of `direction`, or with
	   cone_pair, up to cone_pair_degrees[0] up or down and then cone_pair_degrees[1] sideways */
	float offset_m[3];
	uint8_t direction; /* XwaEffectEmitDirection */
	float direction_vector[3];
	XwaEffectRange cone_degrees;
	uint8_t cone_pair;
	float cone_pair_degrees[2];
	uint8_t spread;      /* XWA_EFFECT_SPREAD_NONE, _SPHERE or _DISC */
	uint8_t spread_axis; /* XwaEffectAxis */
	XwaEffectLength spread_length;
	/* how many: a burst when it starts, with its directions spread evenly over the cone (even, moved by up to
	   jitter_degrees), then rate_per_s a second and rate_per_m a metre that it travels, for emit_ms or, with
	   emit_whole_life, as long as its effect is alive; at most max_alive alive at once */
	XwaEffectRange burst;
	uint8_t even;
	XwaEffectRange jitter_degrees, rate_per_s, rate_per_m, emit_ms, max_alive, inherit_velocity;
	uint8_t emit_whole_life, has_emit_ms;
	/* `light`: a light at the emitter, its own or one of the `lights` section. light_name is the name until
	   both files are read and the named light is copied into `light`. */
	uint8_t has_light;
	XwaEffectLightDefinition light;
	char light_name[XWA_EFFECT_NAME_MAX];
	/* each particle */
	XwaEffectRange lifetime_ms, birth_age_ms, speed_m_per_s, birth_distance_m, drag_per_s;
	float acceleration_m_per_s2[3];
	XwaEffectRange size_start_m, size_end_m, size_power, opacity_start, opacity_end;
	XwaEffectRange color_start[3], color_end[3], fire_start, fire_end;
	/* a single value instead of {start, end}: one draw for both */
	uint8_t size_same, opacity_same, color_same, fire_same;
	uint8_t random_roll; /* 1: a random roll; 0: roll_degrees */
	XwaEffectRange roll_degrees, roll_rate_degrees, stretch_ms;
	uint8_t play; /* XwaEffectPlay */
	XwaEffectRange play_rate;
	/* the emitter that each particle carries, an index for XwaEffects_Emitter, or -1 */
	int trail;
	char trail_name[XWA_EFFECT_NAME_MAX];
	/* where it was written, for messages */
	const char* path;
	int line;
	/* its map in the file (a layer's own emitter: the layer's `emitter` map), and its `trail` and `light`
	 * keys */
	const struct AeronConfigNode *node, *trail_node, *light_node;
} XwaEffectEmitter;

typedef enum XwaEffectLightFrom {
	XWA_EFFECT_LIGHT_NONE = 0,
	XWA_EFFECT_LIGHT_FLIPBOOK, /* `from: flipbook`: the light curve of the effect's first six-way flipbook */
	XWA_EFFECT_LIGHT_VOLUME,   /* the light curve of the effect's first volume */
	XWA_EFFECT_LIGHT_DEFINED,  /* `definition`: the effect's own curve, or a light of the `lights` section */
} XwaEffectLightFrom;

/* The light of an effect, placed at the explosion. */
typedef struct XwaEffectLight {
	uint8_t from; /* XwaEffectLightFrom */
	XwaEffectRange strength;
	/* from: curve, or a light of the `lights` section, which is copied here once both files are read.
	   light_name is its name until then. */
	XwaEffectLightDefinition definition;
	char light_name[XWA_EFFECT_NAME_MAX];
	/* the `light` key's value in the file */
	const struct AeronConfigNode* node;
} XwaEffectLight;

/* A variant of an effect: layers first_layer to first_layer + layer_count - 1. An effect with `layers`
 * instead of `variants` has one variant. A variant with its own `light` (has_light) uses it instead of the
 * effect's. */
typedef struct XwaEffectVariant {
	float weight;
	int first_layer, layer_count;
	uint8_t has_light;
	XwaEffectLight light;
	/* the variant's map in the file; for an effect with `layers`, the effect's map */
	const struct AeronConfigNode* node;
} XwaEffectVariant;

/* An entry of an effect's `while_dying`: the effects that the renderer starts on a dying craft, some at a
 * rate and some at once. `place` holds where each one goes and how it moves: its offset, spread and motion,
 * read as a layer's are. */
typedef struct XwaEffectDyingEntry {
	/* the effect to start: an index for XwaEffects_Effect, or XWA_EFFECT_NONE when no
	   effect has that name */
	uint16_t effect;
	char effect_name[XWA_EFFECT_NAME_MAX];
	/* how many to start per second, at the killing hit and at the end of the craft's time, linear in
	   between */
	float rate_start, rate_end;
	/* how many to start at delay_ms, whole numbers */
	XwaEffectRange count;
	/* when the entry starts, after the killing hit */
	XwaEffectRange delay_ms;
	XwaEffectLayer place;
	/* where it was written, for messages */
	const char* path;
	int line;
	/* the entry's map in the file, and its `effect` key */
	const struct AeronConfigNode *node, *effect_node;
} XwaEffectDyingEntry;

typedef struct XwaEffect {
	char name[XWA_EFFECT_NAME_MAX];
	/* `lifetime_ms`: how long the game keeps the explosion. Without it, the explosion lasts as long as its
	   layers play (XwaEffects_LifetimeTicks). With `lifetime_ms: flipbook`, lifetime_flipbook is 1, and the
	   explosion lasts as long as its six-way and flat flipbook files play. An effect that shows none ends
	   after the last image of the image group that the game picked, as in the original. */
	uint8_t has_lifetime, lifetime_flipbook;
	XwaEffectRange lifetime_ms;
	XwaEffectLight light;
	/* 0 variants for an effect with only `while_dying` */
	int first_variant, variant_count;
	int first_dying_entry, dying_entry_count;
	/* where it was written, for messages */
	const char* path;
	int line;
	/* the effect's map in the file */
	const struct AeronConfigNode* node;
} XwaEffect;

/* The part of a rule that gave an explosion its effect, for the debug window. */
enum {
	XWA_EFFECT_RULE_NONE = 0,
	XWA_EFFECT_RULE_DEFAULT,
	XWA_EFFECT_RULE_GENUS,
	XWA_EFFECT_RULE_TYPE,
	XWA_EFFECT_RULE_WEAPON,
	/* added when the entry was in the rule's `shielded` part */
	XWA_EFFECT_RULE_SHIELDED = 8,
	/* added when the rule was the model's own, from the `effects` group of its settings file */
	XWA_EFFECT_RULE_MODEL = 16,
};

/* The effect that the rules give an explosion. */
typedef struct XwaEffectPick {
	uint16_t effect;  /* an index for XwaEffects_Effect, XWA_EFFECT_NONE or _HIDDEN */
	uint16_t variant; /* from 0 */
	/* for an explosion that the game dropped because it had no free slot: 0 when its rule says
	   `draw_dropped: false` */
	uint8_t unplaced;
	uint8_t rule_entry; /* XWA_EFFECT_RULE_* */
	/* the `scale` of the source's model settings, 1 without one: it multiplies every length of the effect */
	float scale;
} XwaEffectPick;

/* Reads the stock file and the mod's file, again if they were read before, and the lengths of the six-way
 * flipbooks and volumes that the effects use. */
void XwaEffects_Init(void);
void XwaEffects_Shutdown(void);
/* Counts the images of the image groups that the flat flipbook layers show, for a mission: the mission can
 * bring its own images for an image group (mission_art.h). Call it when a mission loads, after its art is
 * known. */
void XwaEffects_LoadMission(void);
/* Reads the effect files again during a flight (the debug window's Reload). Model rules are resolved again,
 * and living explosions and dying craft get their effects picked again. Their lifetimes don't change. If the
 * mod's file can't be read, nothing changes and it returns 0 with the reason in `error`. */
int XwaEffects_Reload(char* error, size_t error_size);

/* ---- the effect editor ----
 * effects.c keeps the trees of both files for the run. The editor changes the mod's tree, then rebuilds the
 * tables from both trees, without reading any file: the effects, their assets' lists, the model rules, and
 * the effects of the explosions and dying craft that are alive, picked again. The renderer must then drop
 * what it made from the old tables (XwaEffectLayers_RequestRebuild). */

const struct AeronConfigFile* XwaEffects_StockTree(void);
/* The mod's tree: an empty map when the mod has no effects file. */
struct AeronConfigFile* XwaEffects_ModTree(void);
/* Rebuilds the tables from the trees. With `quiet`, the problems go only to the problem sink, not to the log.
   Returns the number of problems, or -1 when the mod's tree isn't a map and nothing changed. */
int XwaEffects_Rebuild(int quiet);
/* Takes `mod` as the mod's tree, such as a step of the editor's undo, rebuilds, then frees the old tree.
   Returns as XwaEffects_Rebuild; on -1, `mod` isn't taken. */
int XwaEffects_ReplaceModTree(struct AeronConfigFile* mod, int quiet);
/* Keeps the current order of the six-way flipbooks, flat flipbooks and volumes in the lists: from then on,
   each rebuild starts its lists with these, in this order, so an edit that adds no asset keeps every index
   that the renderer uses. The renderer calls it once it has loaded the assets. An asset that no effect
   uses stays listed until the next full read. */
void XwaEffects_KeepAssetOrder(void);

/* These keep the mod's file as it was last read or written. XwaEffects_ModFileBytes gives its bytes and
   returns whether the file existed then. The editor's Save checks that the file on disk still has these
   bytes, then passes the bytes it wrote to XwaEffects_SetModFileBytes, which returns 0 when it can't keep
   them. */
int XwaEffects_ModFileBytes(const uint8_t** data, size_t* size);
int XwaEffects_SetModFileBytes(const void* data, size_t size);

/* Gets each problem of the reads and rebuilds, with the node of the trees it's about, or NULL when it's about
   no node, such as an asset's file. Each build starts with a call with a NULL message: the problems of the
   build before don't hold any more. NULL stops. */
typedef void (*XwaEffectsProblemSink)(void* user, const struct AeronConfigNode* node, const char* message);
void XwaEffects_SetProblemSink(XwaEffectsProblemSink sink, void* user);

int XwaEffects_Count(void);
const XwaEffect* XwaEffects_Effect(int index);
const XwaEffectVariant* XwaEffects_Variant(int index);
const XwaEffectLayer* XwaEffects_Layer(int index);
const XwaEffectDyingEntry* XwaEffects_DyingEntry(int index);
int XwaEffects_EmitterCount(void);
const XwaEffectEmitter* XwaEffects_Emitter(int index);
/* Returns variant `variant` of effect `effect`, or NULL when either doesn't exist. */
const XwaEffectVariant* XwaEffects_EffectVariant(int effect, int variant);
/* Finds the effect named `name` and returns its index, or -1. */
int XwaEffects_Find(const char* name);

/* ---- the rules that the effect editor shows ---- */

typedef enum XwaEffectRuleGroup {
	XWA_EFFECT_RULES_EXPLOSIONS = 0,
	XWA_EFFECT_RULES_EVENTS,   /* the causes of events without an explosion */
	XWA_EFFECT_RULES_CRAFT,    /* `dying` and `chaff`, for a craft while it dies or drops chaff */
	XWA_EFFECT_RULES_UNLISTED, /* `unrecorded`, which only the films of older versions need */
} XwaEffectRuleGroup;

/* A rule of the `rules` map: a cause's, or `dying` or `chaff`, which aren't causes. */
typedef struct XwaEffectRuleInfo {
	const char* name;   /* its key in `rules` */
	const char* help;   /* when it applies */
	const char* source; /* what its genus and object type entries match, such as "the craft" */
	unsigned facts;     /* XwaEffectCauseFact bits */
	uint32_t where;     /* its place in XWA_EFFECT_KEYS_RULE: XWA_EFFECT_WHERE_CAUSE_RULE or _DYING_RULE */
	uint8_t group;      /* XwaEffectRuleGroup */
} XwaEffectRuleInfo;

/* These list the rules in the docs' order: the causes', then `dying` and `chaff`, then `unrecorded`. The
   chaff objects' cause has no rule of its own, since the `chaff` rule has its name. */
int XwaEffects_RuleCount(void);
const XwaEffectRuleInfo* XwaEffects_Rule(int index);
/* Returns the rule whose key in `rules` is `name`, or NULL. */
const XwaEffectRuleInfo* XwaEffects_FindRule(const char* name);

/* Picks the effect and variant for the explosion described by `record`. `explosion_id` and the record's start
 * tick select the variant: pass the explosion's slot, or XwaEffectHash_WorldPoint of its position when it has
 * no slot. A record without a cause takes the `unrecorded` rule, whose `type` entries match the record's
 * source type: the caller sets it to the explosion's own type. When the mod's rule for a cause gives no
 * effect, the stock rule for that cause is tried. */
XwaEffectPick XwaEffects_Pick(const XwaExplosionRecord* record, uint32_t explosion_id);
/* Picks the effect of a craft of `object_type` that starts dying, from its model's settings and the `dying`
 * rule, and its variant from the craft's slot and the tick it started dying. */
XwaEffectPick XwaEffects_PickDying(int object_type, uint32_t slot, uint32_t start_tick);
/* Picks the effect of a craft of `object_type` that starts dropping chaff, from its model's settings and the
 * `chaff` rule, and its variant from the craft's slot and the tick it started. */
XwaEffectPick XwaEffects_PickChaff(int object_type, uint32_t slot, uint32_t start_tick);
/* Picks the variant of effect `effect` for the explosion `explosion_id` that started at `start_tick`, each
 * variant as likely as its weight. Returns 0 for an effect with one variant or none. */
uint16_t XwaEffects_PickVariant(int effect, uint32_t explosion_id, uint32_t start_tick);

/* These clear and read the `effects` groups of the model settings files (model_settings.h). */
void XwaEffects_ClearModelSettings(void);
void XwaEffects_ReadModelSettings(unsigned int objectType, const char* path,
								  const struct AeronConfigNode* group);

/* Returns how many game ticks (4 ms) the game keeps the explosion that `record` describes, from its start:
 * the effect's `lifetime_ms`, or else the time until its last layer that doesn't loop ends. With
 * `lifetime_ms: flipbook`, only the layers that play a six-way or flat flipbook file count. Returns 0 when
 * the record has no effect or no such layer ends: the explosion then ends after the last image of its image
 * group, as in the original game. `explosion_id` is as for XwaEffects_Pick. The game calls it when the
 * explosion starts. */
uint32_t XwaEffects_LifetimeTicks(const XwaExplosionRecord* record, uint32_t explosion_id);
/* Returns the variant that layer of variants `layer_index` plays: an index for XwaEffects_Variant, or -1 to
 * let XwaEffects_LayerVariant pick it. */
typedef int (*XwaEffectVariantChoice)(int layer_index, void* user);
/* Returns what XwaEffects_LifetimeTicks returns when `choose` picks the variants of the layers of variants,
 * where it returns one. The effect editor's preview uses it, as it plays the variants that the author
 * selects. */
uint32_t XwaEffects_LifetimeTicksChoosing(const XwaExplosionRecord* record, uint32_t explosion_id,
										  XwaEffectVariantChoice choose, void* user);

/* The most copies of a layer. */
#define XWA_EFFECT_MAX_LAYER_COPIES 64

/* Returns how many copies of layer `layer_index` the explosion of `record` has, from 0 to
 * XWA_EFFECT_MAX_LAYER_COPIES. `explosion_id` is the explosion's, as for XwaEffectHash. */
int XwaEffects_CopyCount(const XwaExplosionRecord* record, uint32_t explosion_id, int layer_index);

/* When a copy of a layer plays. The game and the renderer both use these values, so the renderer draws
 * each copy for as long as the game counted it. */
typedef struct XwaEffectCopyTiming {
	float size_m;       /* its size in metres (XwaEffectLayer.size) */
	float delay_s;      /* when it starts, after the explosion */
	float play_speed;   /* how fast it plays, with the speed that follows its size */
	float start_s;      /* where it starts in its flipbook or volume */
	float duration_s;   /* how long it shows, 0 when the layer has no duration_ms */
	float frames_per_s; /* an image group's images per second, 0 when the layer has no frames_per_s */
} XwaEffectCopyTiming;

/* Gets the timing of copy `copy_index` of layer `layer_index` for the explosion that `record` describes.
 * `explosion_id` is as for XwaEffects_Pick. */
void XwaEffects_CopyTiming(const XwaExplosionRecord* record, uint32_t explosion_id, int layer_index,
						   uint32_t copy_index, XwaEffectCopyTiming* out);
/* Returns the length of what blew up that `length` multiplies, in metres: the record's source length,
 * divided by the count of its series for a `shared` length. */
float XwaEffects_SourceLength(const XwaEffectLength* length, const XwaExplosionRecord* record);
/* Returns what the record's lengths are multiplied by: its model's `scale`, or 1 without one. */
float XwaEffects_Scale(const XwaExplosionRecord* record);
/* Returns the `scale` of the effects of the model that object type `object_type` loads (its model
   settings), which a record with that source gets, or 1 without one. */
float XwaEffects_ModelScale(int object_type);

/* Picks the variant of layer of variants `layer_index` for the explosion of `record`, each as likely as
 * its weight, apart from the effect's variant and from the other such layers. Returns an index for
 * XwaEffects_Variant, or -1 when it has none. */
int XwaEffects_LayerVariant(const XwaExplosionRecord* record, uint32_t explosion_id, int layer_index);
/* Returns whether layer `layer_index` is drawn for the event of `record`, according to its `when`.
 * `has_object` tells whether the event has an explosion object. */
int XwaEffects_LayerWhen(int layer_index, const XwaExplosionRecord* record, int has_object);

/* These list what the effects use, each once, so that it can be loaded with a mission: the six-way
 * flipbooks of the six-way flipbook layers and of the emitters' looks; the flat flipbooks of the flat
 * flipbook layers, of the flash, shockwave and ribbon layers' images, of the volume layers without a
 * `fallback` and of the emitters' looks; and the volumes. */
int XwaEffects_SixwayCount(void);
const char* XwaEffects_SixwayAt(int index);

/* Where a flat flipbook's pictures are. */
typedef enum XwaEffectFlatKind {
	XWA_EFFECT_FLAT_GROUP = 0, /* an image group */
	XWA_EFFECT_FLAT_FILE,      /* the flat flipbook flight/effects/flipbooks/<name>.yaml */
	XWA_EFFECT_FLAT_VOLUME,    /* a volume's flat flipbook: flight/effects/volumes/<name>_flipbook.yaml */
} XwaEffectFlatKind;

int XwaEffects_FlatCount(void);
/* Returns the kind (XwaEffectFlatKind) of flat flipbook `index`, and gets its image group or its name. */
int XwaEffects_FlatAt(int index, int* group, const char** name);
int XwaEffects_VolumeCount(void);
const char* XwaEffects_VolumeAt(int index);
/* These return whether an effect uses six-way flipbook, flat flipbook or volume `index`, through any of its
 * layers, variants, fallbacks, or emitters' looks and trails. A stock effect or emitter that a mod replaced
 * keeps its assets in the lists, and the renderer loads nothing for the ones that only it used. */
int XwaEffects_SixwayUsed(int index);
int XwaEffects_FlatUsed(int index);
int XwaEffects_VolumeUsed(int index);

/* ---- random values ---- */

/* Each random value of a layer copy hashes its own key, so that changing one key in a file doesn't change the
 * other values. */
typedef enum XwaEffectKey {
	XWA_EFFECT_KEY_VARIANT = 1,
	XWA_EFFECT_KEY_COUNT,
	XWA_EFFECT_KEY_SIZE,
	XWA_EFFECT_KEY_SIZE_END,
	XWA_EFFECT_KEY_OFFSET,
	XWA_EFFECT_KEY_SPREAD_LENGTH,
	XWA_EFFECT_KEY_SPREAD_A,
	XWA_EFFECT_KEY_SPREAD_B,
	XWA_EFFECT_KEY_SPREAD_C,
	XWA_EFFECT_KEY_PATTERN,
	XWA_EFFECT_KEY_JITTER,
	XWA_EFFECT_KEY_JITTER_ANGLE,
	XWA_EFFECT_KEY_INHERIT,
	XWA_EFFECT_KEY_SPEED_M_PER_S,
	XWA_EFFECT_KEY_DIRECTION_A,
	XWA_EFFECT_KEY_DIRECTION_B,
	XWA_EFFECT_KEY_CONE,
	XWA_EFFECT_KEY_CONE_ANGLE,
	XWA_EFFECT_KEY_DRAG,
	XWA_EFFECT_KEY_DELAY,
	XWA_EFFECT_KEY_SPEED,
	XWA_EFFECT_KEY_START,
	XWA_EFFECT_KEY_FRAMES_PER_S,
	XWA_EFFECT_KEY_DURATION,
	XWA_EFFECT_KEY_FADE_IN,
	XWA_EFFECT_KEY_FADE_OUT,
	XWA_EFFECT_KEY_OPACITY,
	XWA_EFFECT_KEY_ROLL,
	XWA_EFFECT_KEY_ROLL_RATE,
	XWA_EFFECT_KEY_MIRROR,
	XWA_EFFECT_KEY_ROTATION,
	XWA_EFFECT_KEY_SMOKE_TINT, /* one key per channel: this one and the next two */
	XWA_EFFECT_KEY_FIRE_TINT = XWA_EFFECT_KEY_SMOKE_TINT + 3,
	XWA_EFFECT_KEY_FIRE_BRIGHTNESS = XWA_EFFECT_KEY_FIRE_TINT + 3,
	XWA_EFFECT_KEY_SMOKE_LIGHTING,
	XWA_EFFECT_KEY_COLOR,                                 /* one key per channel */
	XWA_EFFECT_KEY_LENS_FLARE = XWA_EFFECT_KEY_COLOR + 3, /* one key per point of the curve */
	XWA_EFFECT_KEY_PLANE = XWA_EFFECT_KEY_LENS_FLARE + XWA_EFFECT_CURVE_MAX,
	XWA_EFFECT_KEY_LIGHT_STRENGTH,
	XWA_EFFECT_KEY_LIFETIME,
	XWA_EFFECT_KEY_MIN_DISTANCE,
	/* a dying craft's `while_dying` entries: the id of each effect they start, when it starts, and how many
	   start at once */
	XWA_EFFECT_KEY_DYING_EFFECT,
	XWA_EFFECT_KEY_DYING_TIME,
	XWA_EFFECT_KEY_DYING_COUNT,
	XWA_EFFECT_KEY_DYING_DELAY,
	/* a layer of variants: the one it draws */
	XWA_EFFECT_KEY_LAYER_VARIANT,
	/* the values of the emitter of a copy of a particles layer: the seed of its particles' values, and its
	   own */
	XWA_EFFECT_KEY_EMITTER_SEED,
	XWA_EFFECT_KEY_BURST,
	XWA_EFFECT_KEY_RATE_PER_S,
	XWA_EFFECT_KEY_RATE_PER_M,
	XWA_EFFECT_KEY_EMIT,
	XWA_EFFECT_KEY_MAX_ALIVE,
	/* a cockpit hit: the cockpit's spark hardpoint it starts at */
	XWA_EFFECT_KEY_HARDPOINT,
	/* a box hit, a broken-off part or a ship's last hull explosion: the vertex of its mesh it starts at */
	XWA_EFFECT_KEY_VERTEX,
	/* an emitter whose look has several flipbooks: the one it shows */
	XWA_EFFECT_KEY_LOOK,
	/* a ribbon: how long its points live */
	XWA_EFFECT_KEY_POINT_LIFETIME,
} XwaEffectKey;

/* Hashes an explosion (its id and start tick), a layer, a copy of the layer and a key. */
uint32_t XwaEffectHash(uint32_t explosion_id, uint32_t start_tick, uint32_t layer, uint32_t copy,
					   uint32_t key);
/* Returns an id for an explosion without a slot, made from its position. */
uint32_t XwaEffectHash_WorldPoint(const int32_t world[3]);
/* Turns a hash into a number from 0 to 1, 1 excluded. */
float XwaEffectHash_Fraction(uint32_t hash);
/* Returns the value of `range` at `fraction` (0 to 1) of the way from low to high. With `log_scale`, when
 * both ends are above 0, the steps are even on a log scale, so [0.5, 2] is as likely to halve as to
 * double. Sizes, lengths and speeds use it. */
float XwaEffectRange_Value(const XwaEffectRange* range, float fraction, int log_scale);

#ifdef __cplusplus
}
#endif

#endif
