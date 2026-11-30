#ifndef XWA_RUNTIME_MODELS_EXPLOSION_EFFECTS_H
#define XWA_RUNTIME_MODELS_EXPLOSION_EFFECTS_H

/* Explosion effects: named effects made of layers, and the rules that pick an effect for each explosion
 * (modding/explosions.md). OpenXWA's stock file, resources/remaster/effects/explosion_effects.yaml, is read
 * first, then the mod's flight/effects/explosion_effects.yaml. A mod's effect replaces the stock effect with
 * the same name. A mod's rule for a cause comes first; when it gives an explosion no effect, the stock rule
 * for that cause is used.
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
 * nothing in the simulation.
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

#define XWA_EXPLOSION_EFFECTS_MOD_PATH "flight/effects/explosion_effects.yaml"
#define XWA_EXPLOSION_EFFECTS_STOCK_PATH "remaster/effects/explosion_effects.yaml"
/* The mod's folders of the six-way flipbooks (<name>_sixway.yaml) and the volumes (<name>.volume and
 * <name>.yaml) that the effects use. */
#define XWA_EXPLOSION_EFFECTS_FLIPBOOK_DIR "flight/effects/flipbooks"
#define XWA_EXPLOSION_EFFECTS_VOLUME_DIR "flight/effects/volumes"

/* The effect of an explosion that no rule matches. It isn't drawn. */
#define XWA_EXPLOSION_EFFECT_NONE 0xffffu
/* The effect of an explosion whose rule says `none`. It isn't drawn. */
#define XWA_EXPLOSION_EFFECT_HIDDEN 0xfffeu

/* A value from the file: a number (low == high), or a range [low, high]. Each explosion picks its own value
 * in the range and keeps it. */
typedef struct XwaEffectRange {
	float low, high;
} XwaEffectRange;

/* A length: `value` times the length of what blew up (of_source), or `value` metres. */
typedef struct XwaEffectLength {
	uint8_t of_source;
	/* a sprite's size only: the length is per pixel of the group's widest image, at its atlas size
	   (classic_w), so a mod's bigger images draw bigger. XwaEffectCopyTiming.size_m, and so the speed that
	   follows the size and the light's power_w_per_m, leave this factor out. */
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

typedef enum XwaEffectLayerKind {
	XWA_EFFECT_LAYER_SIXWAY = 0,
	XWA_EFFECT_LAYER_VOLUME,
	XWA_EFFECT_LAYER_SPRITE,
	XWA_EFFECT_LAYER_FLASH,
	XWA_EFFECT_LAYER_SHOCKWAVE,
} XwaEffectLayerKind;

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
#define XWA_EFFECT_RAMP_MAX 8
#define XWA_EFFECT_CURVE_MAX 16

/* A layer of an effect, as the file gives it. Times are in milliseconds and angles in degrees. Vectors are in
 * the effect's axes: x right, y up, z forward. */
typedef struct XwaEffectLayer {
	uint8_t kind; /* XwaEffectLayerKind */
	/* sixway: the flipbook flight/effects/flipbooks/<asset>_sixway.yaml; volume: the volume
	   flight/effects/volumes/<asset>.volume */
	char asset[XWA_EFFECT_NAME_MAX];
	/* sprite: the image group; flash and shockwave: the image group (0 for none) and the image in it, from 1
	 */
	int image_group, frame;
	XwaEffectRange count; /* how many copies, whole numbers */
	/* -1, or a mesh type (AERON_FLIGHT_MESH_TYPES): then the layer has one copy per mesh of that type in its
	   source's model, instead of `count` */
	int8_t count_per_mesh;
	/* the size; for a shockwave, its width at the start and at the end */
	XwaEffectLength size, size_end;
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
	XwaEffectRange start_ms, frames_per_s, duration_ms, fade_in_ms, fade_out_ms, opacity;
	uint8_t has_frames_per_s, has_duration, loop, linger;
	/* sixway, with `loop`: the stretch of the flipbook that loops (AeronSixwayEffectLoop), in flipbook time
	   like start_ms; loop_to_ms 0 means the flipbook's end */
	float loop_from_ms, loop_to_ms, loop_blend_ms;
	uint8_t random_roll; /* 1: a random starting roll; 0: roll_degrees */
	XwaEffectRange roll_degrees, roll_rate_degrees;
	uint8_t mirror; /* XwaEffectMirror */
	/* volume: the effect axis that its up (+Y) turns to, or XWA_EFFECT_AXIS_RANDOM; the layer drawn where it
	   gets no volume, an index for XwaExplosionEffects_Layer, or -1 for the volume's flat flipbook */
	uint8_t volume_up_axis;
	int fallback_layer;
	/* sixway: how it changes the flipbook's look (AeronSceneSixwayEffectLook) */
	XwaEffectRange smoke_tint[3], fire_tint[3], fire_brightness, smoke_lighting;
	int fire_ramp_count;
	float fire_ramp_at[XWA_EFFECT_RAMP_MAX], fire_ramp_color[XWA_EFFECT_RAMP_MAX][3];
	/* sprite, flash and shockwave: the linear RGB that multiplies the image */
	XwaEffectRange color[3];
	/* flash: the lens flare's strength at lens_flare_ms after the flash starts, linear in between.
	   lens_flare_count is 0 for the default curve (a short peak at the start) and -1 for no lens flare. */
	int lens_flare_count;
	float lens_flare_ms[XWA_EFFECT_CURVE_MAX];
	XwaEffectRange lens_flare_strength[XWA_EFFECT_CURVE_MAX];
	/* shockwave: the effect axis that its plane is across, or XWA_EFFECT_AXIS_RANDOM */
	uint8_t plane_normal;
	float min_screen_px;
	/* sprite, sixway and flash: when the camera is closer than this, the layer is drawn as big as it looks
	   from this distance, so it stops getting bigger on screen. 0 for no limit. */
	XwaEffectLength min_distance;
	/* flash: no lens flare farther than this from the camera, in metres; 0 for no limit */
	float max_distance_m;
} XwaEffectLayer;

typedef enum XwaEffectLightFrom {
	XWA_EFFECT_LIGHT_NONE = 0,
	XWA_EFFECT_LIGHT_SIXWAY, /* the light curve of the effect's first six-way flipbook */
	XWA_EFFECT_LIGHT_VOLUME, /* the light curve of the effect's first volume */
	XWA_EFFECT_LIGHT_CURVE,  /* the effect's own curve */
} XwaEffectLightFrom;

/* The light of an effect, placed at the explosion. */
typedef struct XwaEffectLight {
	uint8_t from; /* XwaEffectLightFrom */
	XwaEffectRange strength;
	/* from a curve: the linear colour and the power in watts at curve_ms after the explosion starts, linear
	   in between and none after the last point */
	int curve_count;
	float curve_ms[XWA_EFFECT_CURVE_MAX], curve_rgb[XWA_EFFECT_CURVE_MAX][3],
		curve_power_w[XWA_EFFECT_CURVE_MAX];
	/* the light's radius, and the watts added for each metre of the first layer's size while the curve
	   lasts */
	float radius_m, power_w_per_m;
} XwaEffectLight;

/* A variant of an effect: layers first_layer to first_layer + layer_count - 1. An effect with `layers`
 * instead of `variants` has one variant. A variant with its own `light` (has_light) uses it instead of the
 * effect's. */
typedef struct XwaEffectVariant {
	float weight;
	int first_layer, layer_count;
	uint8_t has_light;
	XwaEffectLight light;
} XwaEffectVariant;

/* An entry of an effect's `while_dying`: the effects that the renderer starts on a dying craft, some at a
 * rate and some at once. `place` holds where each one goes and how it moves: its offset, spread and motion,
 * read as a layer's are. */
typedef struct XwaEffectDyingEntry {
	/* the effect to start: an index for XwaExplosionEffects_Effect, or XWA_EXPLOSION_EFFECT_NONE when no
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
} XwaEffectDyingEntry;

typedef struct XwaExplosionEffect {
	char name[XWA_EFFECT_NAME_MAX];
	/* `lifetime_ms`: how long the game keeps the explosion. Without it, the explosion lasts as long as its
	   layers play (XwaExplosionEffects_LifetimeTicks). With `lifetime_ms: images`, lifetime_images is 1: the
	   game ends the explosion after the last image of its image group, as in the original. */
	uint8_t has_lifetime, lifetime_images;
	XwaEffectRange lifetime_ms;
	XwaEffectLight light;
	/* 0 variants for an effect with only `while_dying` */
	int first_variant, variant_count;
	int first_dying_entry, dying_entry_count;
	/* where it was written, for messages */
	const char* path;
	int line;
} XwaExplosionEffect;

/* The part of a rule that gave an explosion its effect, for the debug window. */
enum {
	XWA_EXPLOSION_RULE_NONE = 0,
	XWA_EXPLOSION_RULE_DEFAULT,
	XWA_EXPLOSION_RULE_GENUS,
	XWA_EXPLOSION_RULE_TYPE,
	XWA_EXPLOSION_RULE_WEAPON,
	/* added when the entry was in the rule's `shielded` part */
	XWA_EXPLOSION_RULE_SHIELDED = 8,
	/* added when the rule was the model's own, from the `effects` group of its settings file */
	XWA_EXPLOSION_RULE_MODEL = 16,
};

/* The effect that the rules give an explosion. */
typedef struct XwaExplosionPick {
	uint16_t effect;  /* an index for XwaExplosionEffects_Effect, XWA_EXPLOSION_EFFECT_NONE or _HIDDEN */
	uint16_t variant; /* from 0 */
	/* for an explosion that the game dropped because it had no free slot: 0 when its rule says
	   `draw_dropped: false` */
	uint8_t unplaced;
	uint8_t rule_entry; /* XWA_EXPLOSION_RULE_* */
	/* the `scale` of the source's model settings, 1 without one: it multiplies every length of the effect */
	float scale;
} XwaExplosionPick;

/* Reads the stock file and the mod's file, again if they were read before, and the lengths of the six-way
 * flipbooks and volumes that the effects use. */
void XwaExplosionEffects_Init(void);
void XwaExplosionEffects_Shutdown(void);
/* Counts the images of the image groups that the sprite layers use, for a mission: the mission can bring its
 * own images (mission_art.h). Call it when a mission loads, after its art is known. */
void XwaExplosionEffects_LoadMission(void);
/* Reads the effect files again during a flight (the debug window's Reload). Model rules are resolved again,
 * and living explosions and dying craft get their effects picked again. Their lifetimes don't change. If the
 * mod's file can't be read, nothing changes and it returns 0 with the reason in `error`. */
int XwaExplosionEffects_Reload(char* error, size_t error_size);

int XwaExplosionEffects_Count(void);
const XwaExplosionEffect* XwaExplosionEffects_Effect(int index);
const XwaEffectVariant* XwaExplosionEffects_Variant(int index);
const XwaEffectLayer* XwaExplosionEffects_Layer(int index);
const XwaEffectDyingEntry* XwaExplosionEffects_DyingEntry(int index);
/* Variant `variant` of effect `effect`, or NULL when either doesn't exist. */
const XwaEffectVariant* XwaExplosionEffects_EffectVariant(int effect, int variant);
/* The index of the effect named `name`, or -1. */
int XwaExplosionEffects_Find(const char* name);

/* Picks the effect and variant for the explosion described by `record`. `explosion_id` and the record's start
 * tick select the variant: pass the explosion's slot, or XwaEffectHash_WorldPoint of its position when it has
 * no slot. A record without a cause takes the `unrecorded` rule, whose `type` entries match the record's
 * source type: the caller sets it to the explosion's own type. When the mod's rule for a cause gives no
 * effect, the stock rule for that cause is tried. */
XwaExplosionPick XwaExplosionEffects_Pick(const XwaExplosionRecord* record, uint32_t explosion_id);
/* Picks the effect of a craft of `object_type` that starts dying, from its model's settings and the `dying`
 * rule, and its variant from the craft's slot and the tick it started dying. */
XwaExplosionPick XwaExplosionEffects_PickDying(int object_type, uint32_t slot, uint32_t start_tick);
/* The variant of effect `effect` for the explosion `explosion_id` that started at `start_tick`: each variant
 * as likely as its weight. 0 for an effect with one variant or none. */
uint16_t XwaExplosionEffects_PickVariant(int effect, uint32_t explosion_id, uint32_t start_tick);

struct AeronConfigNode;
/* The `effects` group of the model settings files (model_settings.h). */
void XwaExplosionEffects_ClearModelSettings(void);
void XwaExplosionEffects_ReadModelSettings(unsigned int objectType, const char* path,
										   const struct AeronConfigNode* group);

/* How many game ticks (4 ms) the game keeps the explosion that `record` describes, from its start: the
 * effect's `lifetime_ms`, or else the time until its last layer that doesn't loop ends. 0 when the record has
 * no effect, the effect says `lifetime_ms: images`, or it has no such layer: then the explosion ends after
 * the last image of its image group, as in the original game. `explosion_id` is as for
 * XwaExplosionEffects_Pick. The game calls it when the explosion starts. */
uint32_t XwaExplosionEffects_LifetimeTicks(const XwaExplosionRecord* record, uint32_t explosion_id);

/* The most copies of a layer. */
#define XWA_EFFECT_MAX_LAYER_COPIES 64

/* How many copies of layer `layer_index` the explosion of `record` has, from 0 to
 * XWA_EFFECT_MAX_LAYER_COPIES. `explosion_id` is the explosion's, as for XwaEffectHash. */
int XwaExplosionEffects_CopyCount(const XwaExplosionRecord* record, uint32_t explosion_id, int layer_index);

/* When a copy of a layer plays. The game and the renderer both use these values, so the renderer draws
 * each copy for as long as the game counted it. */
typedef struct XwaEffectCopyTiming {
	float size_m;       /* its size in metres (XwaEffectLayer.size) */
	float delay_s;      /* when it starts, after the explosion */
	float play_speed;   /* how fast it plays, with the speed that follows its size */
	float start_s;      /* where it starts in its flipbook or volume */
	float duration_s;   /* how long it shows, 0 when the layer has no duration_ms */
	float frames_per_s; /* a sprite's images per second, 0 when the layer has no frames_per_s */
} XwaEffectCopyTiming;

/* The timing of copy `copy_index` of layer `layer_index`, for the explosion that `record` describes:
 * `explosion_id` is as for XwaExplosionEffects_Pick. */
void XwaExplosionEffects_CopyTiming(const XwaExplosionRecord* record, uint32_t explosion_id, int layer_index,
									uint32_t copy_index, XwaEffectCopyTiming* out);
/* The length of what blew up that `length` multiplies, in metres: the record's source length, divided by the
 * count of its series for a `shared` length. */
float XwaExplosionEffects_SourceLength(const XwaEffectLength* length, const XwaExplosionRecord* record);
/* What the record's lengths are multiplied by: its model's `scale`, 1 without one. */
float XwaExplosionEffects_Scale(const XwaExplosionRecord* record);

/* What the effects use, so that it can be loaded with a mission: the image groups of the sprite, flash and
 * shockwave layers, the six-way flipbooks and the volumes, each listed once. */
int XwaExplosionEffects_ImageGroupCount(void);
int XwaExplosionEffects_ImageGroupAt(int index);
int XwaExplosionEffects_SixwayCount(void);
const char* XwaExplosionEffects_SixwayAt(int index);
int XwaExplosionEffects_VolumeCount(void);
const char* XwaExplosionEffects_VolumeAt(int index);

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
} XwaEffectKey;

/* A hash of an explosion (its id and start tick), a layer, a copy of the layer and a key. */
uint32_t XwaEffectHash(uint32_t explosion_id, uint32_t start_tick, uint32_t layer, uint32_t copy,
					   uint32_t key);
/* The id of an explosion without a slot, from its position. */
uint32_t XwaEffectHash_WorldPoint(const int32_t world[3]);
/* A hash turned into a number from 0 to 1, 1 excluded. */
float XwaEffectHash_Fraction(uint32_t hash);
/* The value of `range` at `fraction` (0 to 1) of the way from low to high. With `log_scale`, when both ends
 * are above 0, the steps are even on a log scale, so [0.5, 2] is as likely to halve as to double. Sizes,
 * lengths and speeds use it. */
float XwaEffectRange_Value(const XwaEffectRange* range, float fraction, int log_scale);

#ifdef __cplusplus
}
#endif

#endif
