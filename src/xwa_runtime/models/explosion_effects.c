#include "xwa_runtime/models/explosion_effects.h"

#include "aeron/aeron.h"
#include "aeron/asset/flight_names.h"
#include "aeron/asset/opt_model.h"
#include "aeron/config_file.h"
#include "aeron/log.h"
#include "xwa/assets/model_mesh.h"
#include "xwa/assets/object_type.h"
#include "xwa/assets/object_type_info.h"
#include "xwa/assets/sprite_resource.h"
#include "xwa_runtime/frontend/frontend_geometry.h"
#include "xwa_runtime/models/mod_files.h"
#include "xwa_runtime/models/model_settings.h"
#include "xwa_runtime/models/names.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Modern port module; no original counterpart. */

#define EFFECTS_LOG "xwa.models"
#define GENUS_COUNT 22
/* The rules: one for each cause, then the `dying` rule. */
#define RULE_DYING XWA_EXPLOSION_CAUSE_COUNT
#define RULE_COUNT (XWA_EXPLOSION_CAUSE_COUNT + 1)

/* ---- rules, once the effects are known ---- */

/* A rule's entry for one object type or weapon type. Effects are indices, XWA_EXPLOSION_EFFECT_HIDDEN for
 * `none`, or XWA_EXPLOSION_EFFECT_NONE where the rule gives nothing. */
typedef struct RuleEntry {
	int value;
	uint16_t effect;
} RuleEntry;

typedef struct RuleTable {
	uint16_t default_effect;
	uint16_t by_genus[GENUS_COUNT];
	RuleEntry* by_type;
	int type_count;
	RuleEntry* by_weapon;
	int weapon_count;
} RuleTable;

typedef struct CauseRules {
	uint8_t present;
	uint8_t unplaced;
	uint8_t has_shielded;
	RuleTable rule, shielded;
} CauseRules;

/* ---- rules as read, with effect names ----
 * A rule can name an effect from the other file, so the names become indices only once both files are read.
 */

typedef struct NamedEntry {
	int value;
	char effect[XWA_EFFECT_NAME_MAX];
} NamedEntry;

typedef struct NamedRuleTable {
	char default_effect[XWA_EFFECT_NAME_MAX];
	char by_genus[GENUS_COUNT][XWA_EFFECT_NAME_MAX];
	NamedEntry* by_type;
	int type_count;
	NamedEntry* by_weapon;
	int weapon_count;
} NamedRuleTable;

typedef struct NamedCauseRules {
	uint8_t present, unplaced, has_shielded;
	NamedRuleTable rule, shielded;
	/* where the rule was written, for messages about effect names that don't exist */
	char path[128];
	int line;
} NamedCauseRules;

static struct {
	XwaExplosionEffect* effects;
	int effect_count, effect_capacity;
	XwaEffectVariant* variants;
	int variant_count, variant_capacity;
	XwaEffectLayer* layers;
	int layer_count, layer_capacity;
	/* causes: each cause's rule, the mod's if it has one, else the stock one. stock_causes: the stock rule of
	   a cause that the mod also has a rule for, used when the mod's rule gives no effect. The `dying` rule
	   comes after the causes, at RULE_DYING. */
	CauseRules causes[RULE_COUNT];
	CauseRules stock_causes[RULE_COUNT];
	XwaEffectDyingEntry* dying_entries;
	int dying_entry_count, dying_entry_capacity;
	int* image_groups;
	int image_group_count, image_group_capacity;
	char (*sixways)[XWA_EFFECT_NAME_MAX];
	int sixway_count, sixway_capacity;
	char (*volumes)[XWA_EFFECT_NAME_MAX];
	int volume_count, volume_capacity;
	/* How long each six-way flipbook and volume plays at speed 1, in seconds, in the order of `sixways` and
	   `volumes`, and how many images each image group has, in the order of `image_groups`. 0 when it isn't
	   known. */
	float* sixway_seconds;
	float* volume_seconds;
	int* image_counts;
} s_effects;

/* the rules of the mod's file, and of the stock file */
static NamedCauseRules s_namedRules[RULE_COUNT];
static NamedCauseRules s_stockNamedRules[RULE_COUNT];

/* The file being read. The stock file uses the stock names of object types and weapons. */
typedef struct SourceFile {
	const char* path;
	int uses_stock_names;
} SourceFile;

/* ---- arrays ---- */

static int ExplosionEffects_Reserve(void** data, int* capacity, int count, size_t size) {
	if (count <= *capacity)
		return 1;
	int grown_capacity = *capacity ? *capacity : 16;
	while (grown_capacity < count)
		grown_capacity *= 2;
	void* grown = realloc(*data, (size_t)grown_capacity * size);
	if (!grown)
		return 0;
	*data = grown;
	*capacity = grown_capacity;
	return 1;
}

/* Adds `name` to a list of names, once. */
static void ExplosionEffects_AddName(char (**list)[XWA_EFFECT_NAME_MAX], int* count, int* capacity,
									 const char* name) {
	for (int i = 0; i < *count; ++i)
		if (strcmp((*list)[i], name) == 0)
			return;
	if (!ExplosionEffects_Reserve((void**)list, capacity, *count + 1, sizeof **list))
		return;
	snprintf((*list)[*count], XWA_EFFECT_NAME_MAX, "%s", name);
	++*count;
}

static void ExplosionEffects_AddImageGroup(int group) {
	if (group <= 0)
		return;
	for (int i = 0; i < s_effects.image_group_count; ++i)
		if (s_effects.image_groups[i] == group)
			return;
	if (ExplosionEffects_Reserve((void**)&s_effects.image_groups, &s_effects.image_group_capacity,
								 s_effects.image_group_count + 1, sizeof *s_effects.image_groups))
		s_effects.image_groups[s_effects.image_group_count++] = group;
}

/* ---- values ---- */

static int ExplosionEffects_Line(const AeronConfigNode* node) {
	return node ? AeronConfigNode_Line(node) : 0;
}

static int ExplosionEffects_IsNumber(const AeronConfigNode* node) {
	const AeronConfigNodeType type = AeronConfigNode_Type(node);
	return (type == AERON_CONFIG_INT || type == AERON_CONFIG_FLOAT) &&
		   isfinite(AeronConfigNode_Float(node, NAN));
}

static int ExplosionEffects_IsName(const AeronConfigNode* node, const char* text) {
	const char* s =
		AeronConfigNode_Type(node) == AERON_CONFIG_STRING ? AeronConfigNode_String(node, NULL) : NULL;
	return s && strcmp(s, text) == 0;
}

/* Reads a number, or a range [low, high]. */
static int ExplosionEffects_ReadRange(const SourceFile* file, const AeronConfigNode* node, const char* key,
									  XwaEffectRange* out) {
	if (ExplosionEffects_IsNumber(node)) {
		out->low = out->high = (float)AeronConfigNode_Float(node, 0.0);
		return 1;
	}
	if (AeronConfigNode_Type(node) == AERON_CONFIG_SEQUENCE && AeronConfigNode_SequenceCount(node) == 2 &&
		ExplosionEffects_IsNumber(AeronConfigNode_SequenceGet(node, 0)) &&
		ExplosionEffects_IsNumber(AeronConfigNode_SequenceGet(node, 1))) {
		out->low = (float)AeronConfigNode_Float(AeronConfigNode_SequenceGet(node, 0), 0.0);
		out->high = (float)AeronConfigNode_Float(AeronConfigNode_SequenceGet(node, 1), 0.0);
		if (out->high < out->low) {
			const float swap = out->low;
			out->low = out->high;
			out->high = swap;
		}
		return 1;
	}
	Aeron_LogWarn(EFFECTS_LOG, "%s:%d: %s must be a number or a range [low, high]", file->path,
				  ExplosionEffects_Line(node), key);
	return 0;
}

/* Reads a number or a range whose values can't be below `min`. */
static int ExplosionEffects_ReadRangeFrom(const SourceFile* file, const AeronConfigNode* node,
										  const char* key, float min, XwaEffectRange* out) {
	if (!ExplosionEffects_ReadRange(file, node, key, out))
		return 0;
	if (out->low < min) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: %s can't be below %g", file->path, ExplosionEffects_Line(node),
					  key, min);
		return 0;
	}
	return 1;
}

static int ExplosionEffects_ReadBool(const SourceFile* file, const AeronConfigNode* node, const char* key,
									 uint8_t* out) {
	if (AeronConfigNode_Type(node) != AERON_CONFIG_BOOL) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: %s must be true or false", file->path, ExplosionEffects_Line(node),
					  key);
		return 0;
	}
	*out = (uint8_t)AeronConfigNode_Bool(node, 0);
	return 1;
}

static int ExplosionEffects_ReadVector(const SourceFile* file, const AeronConfigNode* node, const char* key,
									   float out[3]) {
	if (AeronConfigNode_Type(node) == AERON_CONFIG_SEQUENCE && AeronConfigNode_SequenceCount(node) == 3) {
		int ok = 1;
		for (int i = 0; i < 3 && ok; ++i) {
			ok = ExplosionEffects_IsNumber(AeronConfigNode_SequenceGet(node, (size_t)i));
			out[i] = (float)AeronConfigNode_Float(AeronConfigNode_SequenceGet(node, (size_t)i), 0.0);
		}
		if (ok)
			return 1;
	}
	Aeron_LogWarn(EFFECTS_LOG, "%s:%d: %s must be three numbers", file->path, ExplosionEffects_Line(node),
				  key);
	return 0;
}

/* Reads a colour [r, g, b] whose channels can each be a range. */
static int ExplosionEffects_ReadColor(const SourceFile* file, const AeronConfigNode* node, const char* key,
									  XwaEffectRange out[3]) {
	if (AeronConfigNode_Type(node) != AERON_CONFIG_SEQUENCE || AeronConfigNode_SequenceCount(node) != 3) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: %s must be [r, g, b]", file->path, ExplosionEffects_Line(node),
					  key);
		return 0;
	}
	for (int i = 0; i < 3; ++i)
		if (!ExplosionEffects_ReadRangeFrom(file, AeronConfigNode_SequenceGet(node, (size_t)i), key, 0.0f,
											&out[i]))
			return 0;
	return 1;
}

/* Reads an axis of the effect. With `allow_camera`, `camera` too (an offset toward the camera). */
static int ExplosionEffects_ReadAxisOrCamera(const SourceFile* file, const AeronConfigNode* node,
											 const char* key, int allow_camera, uint8_t* out) {
	static const char* const names[] = { "forward", "up", "right", "normal", "camera" };
	for (int i = 0; i < (allow_camera ? 5 : 4); ++i)
		if (ExplosionEffects_IsName(node, names[i])) {
			*out = (uint8_t)i;
			return 1;
		}
	Aeron_LogWarn(EFFECTS_LOG, "%s:%d: %s must be forward, up, right%s", file->path,
				  ExplosionEffects_Line(node), key, allow_camera ? ", normal or camera" : " or normal");
	return 0;
}

static int ExplosionEffects_ReadAxis(const SourceFile* file, const AeronConfigNode* node, const char* key,
									 uint8_t* out) {
	return ExplosionEffects_ReadAxisOrCamera(file, node, key, 0, out);
}

/* Warns about each key of `map` that isn't in `keys`. */
static void ExplosionEffects_WarnUnknownKeys(const SourceFile* file, const AeronConfigNode* map,
											 const char* what, const char* const* keys, size_t count) {
	for (size_t i = 0; i < AeronConfigNode_MapCount(map); ++i) {
		const char* key = AeronConfigNode_MapKeyAt(map, i);
		size_t k = 0;
		while (k < count && strcmp(keys[k], key) != 0)
			++k;
		if (k == count)
			Aeron_LogWarn(EFFECTS_LOG, "%s:%d: %s doesn't take %s; it's ignored", file->path,
						  ExplosionEffects_Line(AeronConfigNode_MapValueAt(map, i)), what, key);
	}
}

/* Reads a length from the keys of `map`: `of: source` with `scale`, `min_m` and `max_m`, or `metres`. With
   `required` 0, a map with neither is accepted as no length. */
static int ExplosionEffects_ReadLength(const SourceFile* file, const AeronConfigNode* map, const char* key,
									   int required, XwaEffectLength* out) {
	memset(out, 0, sizeof *out);
	const AeronConfigNode* of = AeronConfigNode_MapGet(map, "of");
	const AeronConfigNode* metres = AeronConfigNode_MapGet(map, "metres");
	if (AeronConfigNode_Type(map) != AERON_CONFIG_MAP || (of && metres) || (!of && !metres && required)) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: %s must be {of: source, scale: S} or {metres: M}", file->path,
					  ExplosionEffects_Line(map), key);
		return 0;
	}
	if (metres)
		return ExplosionEffects_ReadRangeFrom(file, metres, key, 0.0f, &out->value);
	if (!of)
		return 1;
	if (!ExplosionEffects_IsName(of, "source")) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: %s: `of` can only be source", file->path,
					  ExplosionEffects_Line(of), key);
		return 0;
	}
	out->of_source = 1;
	const AeronConfigNode* shared = AeronConfigNode_MapGet(map, "shared");
	if (shared && !ExplosionEffects_ReadBool(file, shared, key, &out->shared))
		return 0;
	const AeronConfigNode* scale = AeronConfigNode_MapGet(map, "scale");
	const AeronConfigNode* min_m = AeronConfigNode_MapGet(map, "min_m");
	const AeronConfigNode* max_m = AeronConfigNode_MapGet(map, "max_m");
	XwaEffectRange limit;
	if (!scale) {
		out->value.low = out->value.high = 1.0f;
	} else if (!ExplosionEffects_ReadRangeFrom(file, scale, key, 0.0f, &out->value)) {
		return 0;
	}
	if (min_m) {
		if (!ExplosionEffects_ReadRangeFrom(file, min_m, key, 0.0f, &limit))
			return 0;
		out->min_m = limit.low;
	}
	if (max_m) {
		if (!ExplosionEffects_ReadRangeFrom(file, max_m, key, 0.0f, &limit))
			return 0;
		out->max_m = limit.low;
	}
	return 1;
}

/* ---- layers ---- */

static const char* const KIND_NAMES[] = { "sixway", "volume", "sprite", "flash", "shockwave" };

/* The layer kinds that take each key, one bit per XwaEffectLayerKind. */
enum {
	FOR_SIXWAY = 1u << XWA_EFFECT_LAYER_SIXWAY,
	FOR_VOLUME = 1u << XWA_EFFECT_LAYER_VOLUME,
	FOR_SPRITE = 1u << XWA_EFFECT_LAYER_SPRITE,
	FOR_FLASH = 1u << XWA_EFFECT_LAYER_FLASH,
	FOR_SHOCKWAVE = 1u << XWA_EFFECT_LAYER_SHOCKWAVE,
	FOR_ALL = FOR_SIXWAY | FOR_VOLUME | FOR_SPRITE | FOR_FLASH | FOR_SHOCKWAVE,
};

typedef struct LayerKey {
	const char* name;
	uint8_t kinds;
} LayerKey;

static const LayerKey LAYER_KEYS[] = {
	{ "size", FOR_ALL },
	{ "count", FOR_ALL },
	{ "offset", FOR_ALL },
	{ "offset_m", FOR_ALL },
	{ "spread", FOR_ALL },
	{ "motion", FOR_ALL },
	{ "delay_ms", FOR_ALL },
	{ "speed", FOR_SIXWAY | FOR_SPRITE | FOR_VOLUME },
	{ "start_ms", FOR_SIXWAY | FOR_VOLUME },
	{ "frames_per_s", FOR_SPRITE },
	{ "loop", FOR_SIXWAY | FOR_SPRITE },
	{ "duration_ms", FOR_SPRITE | FOR_FLASH | FOR_SHOCKWAVE },
	{ "fade_in_ms", FOR_ALL },
	{ "fade_out_ms", FOR_ALL },
	{ "opacity", FOR_ALL },
	{ "roll", FOR_SIXWAY | FOR_SPRITE | FOR_FLASH },
	{ "roll_rate_degrees", FOR_SIXWAY | FOR_SPRITE | FOR_FLASH },
	{ "mirror", FOR_SIXWAY | FOR_SPRITE },
	{ "rotation", FOR_VOLUME },
	{ "fallback", FOR_VOLUME },
	{ "smoke_tint", FOR_SIXWAY },
	{ "fire_tint", FOR_SIXWAY },
	{ "fire_brightness", FOR_SIXWAY },
	{ "fire_ramp", FOR_SIXWAY },
	{ "smoke_lighting", FOR_SIXWAY },
	{ "color", FOR_SPRITE | FOR_FLASH | FOR_SHOCKWAVE },
	{ "lens_flare", FOR_FLASH },
	{ "image_group", FOR_FLASH | FOR_SHOCKWAVE },
	{ "frame", FOR_FLASH | FOR_SHOCKWAVE },
	{ "plane", FOR_SHOCKWAVE },
	{ "linger", FOR_ALL },
	{ "min_screen_px", FOR_ALL },
	{ "min_distance", FOR_SIXWAY | FOR_SPRITE | FOR_FLASH },
	{ "max_distance_m", FOR_FLASH },
};

/* Where a layer's keys are: its own map, and for a flash or a shockwave written as `flash: {...}`, that map
 * too. */
typedef struct LayerMaps {
	const AeronConfigNode* layer;
	const AeronConfigNode* kind;
} LayerMaps;

static const AeronConfigNode* ExplosionEffects_LayerKey(const LayerMaps* maps, const char* key) {
	const AeronConfigNode* value = AeronConfigNode_MapGet(maps->layer, key);
	return value ? value : maps->kind ? AeronConfigNode_MapGet(maps->kind, key) : NULL;
}

static int ExplosionEffects_ReadLayer(const SourceFile* file, const AeronConfigNode* map, int allow_volume,
									  XwaEffectLayer* layer);

/* `offset: {along: AXIS, ...a length}` */
static int ExplosionEffects_ReadOffset(const SourceFile* file, const AeronConfigNode* node,
									   XwaEffectLayer* layer) {
	static const char* const keys[] = { "along", "of", "scale", "min_m", "max_m", "metres", "shared" };
	const AeronConfigNode* along = AeronConfigNode_MapGet(node, "along");
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP || !along) {
		Aeron_LogWarn(EFFECTS_LOG,
					  "%s:%d: offset must be {along: AXIS, metres: M} or {along: AXIS, of: source, scale: S}",
					  file->path, ExplosionEffects_Line(node));
		return 0;
	}
	ExplosionEffects_WarnUnknownKeys(file, node, "offset", keys, sizeof keys / sizeof keys[0]);
	if (!ExplosionEffects_ReadAxisOrCamera(file, along, "offset.along", 1, &layer->offset_axis) ||
		!ExplosionEffects_ReadLength(file, node, "offset", 1, &layer->offset))
		return 0;
	layer->offset_kind = XWA_EFFECT_OFFSET_ALONG_AXIS;
	return 1;
}

/* `spread: {shape, along, even, jitter_degrees, ...a length}`. A `hull` spread takes no length. */
static int ExplosionEffects_ReadSpread(const SourceFile* file, const AeronConfigNode* node,
									   XwaEffectLayer* layer) {
	static const char* const keys[] = { "shape", "along", "even",  "jitter_degrees", "of",
										"scale", "min_m", "max_m", "metres",         "shared" };
	static const char* const shapes[] = { "sphere", "shell", "disc", "ring", "line", "hull" };
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: spread must be a map: {shape: SHAPE, metres: M}", file->path,
					  ExplosionEffects_Line(node));
		return 0;
	}
	ExplosionEffects_WarnUnknownKeys(file, node, "spread", keys, sizeof keys / sizeof keys[0]);
	const AeronConfigNode* shape = AeronConfigNode_MapGet(node, "shape");
	layer->spread = XWA_EFFECT_SPREAD_SPHERE;
	if (shape) {
		layer->spread = XWA_EFFECT_SPREAD_NONE;
		for (int i = 0; i < 6; ++i)
			if (ExplosionEffects_IsName(shape, shapes[i]))
				layer->spread = (uint8_t)(XWA_EFFECT_SPREAD_SPHERE + i);
		if (layer->spread == XWA_EFFECT_SPREAD_NONE) {
			Aeron_LogWarn(EFFECTS_LOG, "%s:%d: spread.shape must be sphere, shell, disc, ring, line or hull",
						  file->path, ExplosionEffects_Line(shape));
			return 0;
		}
	}
	const int on_hull = layer->spread == XWA_EFFECT_SPREAD_HULL;
	layer->spread_axis =
		layer->spread == XWA_EFFECT_SPREAD_LINE ? XWA_EFFECT_AXIS_FORWARD : XWA_EFFECT_AXIS_NORMAL;
	const AeronConfigNode* along = AeronConfigNode_MapGet(node, "along");
	const AeronConfigNode* even = AeronConfigNode_MapGet(node, "even");
	const AeronConfigNode* jitter = AeronConfigNode_MapGet(node, "jitter_degrees");
	if ((along && !ExplosionEffects_ReadAxis(file, along, "spread.along", &layer->spread_axis)) ||
		(even && !ExplosionEffects_ReadBool(file, even, "spread.even", &layer->spread_even)) ||
		(jitter && !ExplosionEffects_ReadRangeFrom(file, jitter, "spread.jitter_degrees", 0.0f,
												   &layer->jitter_degrees)) ||
		(!on_hull && !ExplosionEffects_ReadLength(file, node, "spread", 1, &layer->spread_length)))
		return 0;
	return 1;
}

/* `motion: object`, `still`, `source`, or a map of how the layer is thrown. */
static int ExplosionEffects_ReadMotion(const SourceFile* file, const AeronConfigNode* node,
									   XwaEffectLayer* layer) {
	static const char* const keys[] = { "inherit",      "speed_m_per_s", "direction",
										"cone_degrees", "drag_per_s",    "acceleration_m_per_s2" };
	if (ExplosionEffects_IsName(node, "object")) {
		layer->motion = XWA_EFFECT_MOTION_OBJECT;
		return 1;
	}
	if (ExplosionEffects_IsName(node, "still")) {
		layer->motion = XWA_EFFECT_MOTION_STILL;
		return 1;
	}
	if (ExplosionEffects_IsName(node, "source")) {
		layer->motion = XWA_EFFECT_MOTION_SOURCE;
		return 1;
	}
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Aeron_LogWarn(EFFECTS_LOG,
					  "%s:%d: motion must be object, still, source, or a map of how the layer is thrown",
					  file->path, ExplosionEffects_Line(node));
		return 0;
	}
	ExplosionEffects_WarnUnknownKeys(file, node, "motion", keys, sizeof keys / sizeof keys[0]);
	layer->motion = XWA_EFFECT_MOTION_THROWN;
	const AeronConfigNode* value;
	if ((value = AeronConfigNode_MapGet(node, "inherit")) &&
		!ExplosionEffects_ReadRangeFrom(file, value, "motion.inherit", 0.0f, &layer->inherit))
		return 0;
	if ((value = AeronConfigNode_MapGet(node, "speed_m_per_s")) &&
		!ExplosionEffects_ReadRangeFrom(file, value, "motion.speed_m_per_s", 0.0f, &layer->speed_m_per_s))
		return 0;
	if ((value = AeronConfigNode_MapGet(node, "cone_degrees")) &&
		!ExplosionEffects_ReadRangeFrom(file, value, "motion.cone_degrees", 0.0f, &layer->cone_degrees))
		return 0;
	if ((value = AeronConfigNode_MapGet(node, "drag_per_s")) &&
		!ExplosionEffects_ReadRangeFrom(file, value, "motion.drag_per_s", 0.0f, &layer->drag_per_s))
		return 0;
	if ((value = AeronConfigNode_MapGet(node, "acceleration_m_per_s2")) &&
		!ExplosionEffects_ReadVector(file, value, "motion.acceleration_m_per_s2",
									 layer->acceleration_m_per_s2))
		return 0;
	if ((value = AeronConfigNode_MapGet(node, "direction"))) {
		if (ExplosionEffects_IsName(value, "outward")) {
			layer->direction = XWA_EFFECT_DIRECTION_OUTWARD;
		} else if (ExplosionEffects_IsName(value, "random")) {
			layer->direction = XWA_EFFECT_DIRECTION_RANDOM;
		} else if (AeronConfigNode_Type(value) == AERON_CONFIG_SEQUENCE) {
			if (!ExplosionEffects_ReadVector(file, value, "motion.direction", layer->direction_vector))
				return 0;
			layer->direction = XWA_EFFECT_DIRECTION_VECTOR;
		} else {
			if (!ExplosionEffects_ReadAxis(file, value, "motion.direction", &layer->direction_axis)) {
				Aeron_LogWarn(EFFECTS_LOG, "%s:%d: motion.direction can also be outward, random or [x, y, z]",
							  file->path, ExplosionEffects_Line(value));
				return 0;
			}
			layer->direction = XWA_EFFECT_DIRECTION_AXIS;
		}
	}
	return 1;
}

/* A flash's `lens_flare`: false, or a list of [ms, strength]. */
static int ExplosionEffects_ReadLensFlare(const SourceFile* file, const AeronConfigNode* node,
										  XwaEffectLayer* layer) {
	if (AeronConfigNode_Type(node) == AERON_CONFIG_BOOL && !AeronConfigNode_Bool(node, 1)) {
		layer->lens_flare_count = -1;
		return 1;
	}
	const size_t count = AeronConfigNode_SequenceCount(node);
	if (AeronConfigNode_Type(node) != AERON_CONFIG_SEQUENCE || count < 1 || count > XWA_EFFECT_CURVE_MAX) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: lens_flare must be false or a list of 1 to %d [ms, strength]",
					  file->path, ExplosionEffects_Line(node), XWA_EFFECT_CURVE_MAX);
		return 0;
	}
	for (size_t i = 0; i < count; ++i) {
		const AeronConfigNode* point = AeronConfigNode_SequenceGet(node, i);
		XwaEffectRange ms;
		if (AeronConfigNode_SequenceCount(point) != 2 ||
			!ExplosionEffects_ReadRangeFrom(file, AeronConfigNode_SequenceGet(point, 0), "lens_flare's time",
											0.0f, &ms) ||
			!ExplosionEffects_ReadRangeFrom(file, AeronConfigNode_SequenceGet(point, 1),
											"lens_flare's strength", 0.0f, &layer->lens_flare_strength[i]) ||
			(i > 0 && ms.low < layer->lens_flare_ms[i - 1])) {
			Aeron_LogWarn(EFFECTS_LOG, "%s:%d: lens_flare's points are [ms, strength], in order of time",
						  file->path, ExplosionEffects_Line(point));
			return 0;
		}
		layer->lens_flare_ms[i] = ms.low;
	}
	layer->lens_flare_count = (int)count;
	return 1;
}

/* A six-way layer's `loop`: true, false, or {from_ms, to_ms, blend_ms}, each one optional. The blend uses the
   part of the flipbook just before from_ms, so a longer one than from_ms or than the loop is cut. */
static int ExplosionEffects_ReadLoop(const SourceFile* file, const AeronConfigNode* node,
									 XwaEffectLayer* layer) {
	if (AeronConfigNode_Type(node) == AERON_CONFIG_BOOL) {
		layer->loop = (uint8_t)AeronConfigNode_Bool(node, 0);
		return 1;
	}
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: loop must be true, false or {from_ms, to_ms, blend_ms}",
					  file->path, ExplosionEffects_Line(node));
		return 0;
	}
	static const char* const keys[] = { "from_ms", "to_ms", "blend_ms" };
	ExplosionEffects_WarnUnknownKeys(file, node, "loop", keys, sizeof keys / sizeof keys[0]);
	float* const out[3] = { &layer->loop_from_ms, &layer->loop_to_ms, &layer->loop_blend_ms };
	for (int k = 0; k < 3; ++k) {
		const AeronConfigNode* value = AeronConfigNode_MapGet(node, keys[k]);
		if (!value)
			continue;
		if (!ExplosionEffects_IsNumber(value) || AeronConfigNode_Float(value, 0.0) < 0.0) {
			Aeron_LogWarn(EFFECTS_LOG, "%s:%d: loop.%s must be a number, 0 or more", file->path,
						  ExplosionEffects_Line(value), keys[k]);
			return 0;
		}
		*out[k] = (float)AeronConfigNode_Float(value, 0.0);
	}
	if (AeronConfigNode_MapGet(node, "to_ms") && !(layer->loop_to_ms > layer->loop_from_ms)) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: loop.to_ms must come after from_ms", file->path,
					  ExplosionEffects_Line(node));
		return 0;
	}
	const float longest = layer->loop_to_ms > 0.0f
							  ? fminf(layer->loop_from_ms, layer->loop_to_ms - layer->loop_from_ms)
							  : layer->loop_from_ms;
	if (layer->loop_blend_ms > longest) {
		Aeron_LogWarn(
			EFFECTS_LOG,
			"%s:%d: loop.blend_ms is cut to %g: the blend uses the part of the flipbook just before from_ms, "
			"so it can't be longer than from_ms or than the loop",
			file->path, ExplosionEffects_Line(node), longest);
		layer->loop_blend_ms = longest;
	}
	layer->loop = 1;
	return 1;
}

/* `fire_ramp`: a list of [place, [r, g, b]], with places from 0 to 1 in order. */
static int ExplosionEffects_ReadFireRamp(const SourceFile* file, const AeronConfigNode* node,
										 XwaEffectLayer* layer) {
	const size_t count = AeronConfigNode_SequenceCount(node);
	if (AeronConfigNode_Type(node) != AERON_CONFIG_SEQUENCE || count < 1 || count > XWA_EFFECT_RAMP_MAX) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: fire_ramp must be a list of 1 to %d [place, [r, g, b]]",
					  file->path, ExplosionEffects_Line(node), XWA_EFFECT_RAMP_MAX);
		return 0;
	}
	for (size_t i = 0; i < count; ++i) {
		const AeronConfigNode* stop = AeronConfigNode_SequenceGet(node, i);
		const AeronConfigNode* at = AeronConfigNode_SequenceGet(stop, 0);
		const float place = (float)AeronConfigNode_Float(at, -1.0);
		if (AeronConfigNode_SequenceCount(stop) != 2 || !ExplosionEffects_IsNumber(at) || place < 0.0f ||
			place > 1.0f || (i > 0 && place < layer->fire_ramp_at[i - 1]) ||
			!ExplosionEffects_ReadVector(file, AeronConfigNode_SequenceGet(stop, 1), "fire_ramp's colour",
										 layer->fire_ramp_color[i])) {
			Aeron_LogWarn(EFFECTS_LOG,
						  "%s:%d: fire_ramp's stops are [place, [r, g, b]], places from 0 to 1 in order",
						  file->path, ExplosionEffects_Line(stop));
			return 0;
		}
		layer->fire_ramp_at[i] = place;
	}
	layer->fire_ramp_count = (int)count;
	return 1;
}

/* Adds a layer to the list of all layers. Returns its index, or -1. */
static int ExplosionEffects_AddLayer(const XwaEffectLayer* layer) {
	if (!ExplosionEffects_Reserve((void**)&s_effects.layers, &s_effects.layer_capacity,
								  s_effects.layer_count + 1, sizeof *s_effects.layers))
		return -1;
	s_effects.layers[s_effects.layer_count] = *layer;
	return s_effects.layer_count++;
}

static void ExplosionEffects_SetLayerDefaults(XwaEffectLayer* layer) {
	memset(layer, 0, sizeof *layer);
	layer->count.low = layer->count.high = 1.0f;
	layer->count_per_mesh = -1;
	layer->speed.low = layer->speed.high = 1.0f;
	layer->opacity.low = layer->opacity.high = 1.0f;
	layer->fire_brightness.low = layer->fire_brightness.high = 1.0f;
	layer->smoke_lighting.low = layer->smoke_lighting.high = 1.0f;
	for (int c = 0; c < 3; ++c) {
		layer->smoke_tint[c].low = layer->smoke_tint[c].high = 1.0f;
		layer->fire_tint[c].low = layer->fire_tint[c].high = 1.0f;
		layer->color[c].low = layer->color[c].high = 1.0f;
	}
	layer->random_roll = 1;
	layer->linger = 1;
	layer->volume_up_axis = XWA_EFFECT_AXIS_RANDOM;
	layer->plane_normal = XWA_EFFECT_AXIS_RANDOM;
	layer->fallback_layer = -1;
}

/* Reads a layer from its map. A volume's fallback can't be a volume (`allow_volume` 0). Returns 0, after a
   warning, when the layer is skipped. */
static int ExplosionEffects_ReadLayer(const SourceFile* file, const AeronConfigNode* map, int allow_volume,
									  XwaEffectLayer* layer) {
	ExplosionEffects_SetLayerDefaults(layer);
	if (AeronConfigNode_Type(map) != AERON_CONFIG_MAP) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: a layer must be a map; it's skipped", file->path,
					  ExplosionEffects_Line(map));
		return 0;
	}
	/* its kind: the one key of KIND_NAMES that it has */
	int kind = -1;
	const AeronConfigNode* kind_value = NULL;
	for (int k = 0; k < 5; ++k) {
		const AeronConfigNode* value = AeronConfigNode_MapGet(map, KIND_NAMES[k]);
		if (!value)
			continue;
		if (kind >= 0) {
			Aeron_LogWarn(EFFECTS_LOG, "%s:%d: a layer has both %s and %s; it's skipped", file->path,
						  ExplosionEffects_Line(map), KIND_NAMES[kind], KIND_NAMES[k]);
			return 0;
		}
		kind = k;
		kind_value = value;
	}
	if (kind < 0) {
		if (AeronConfigNode_MapGet(map, "particles"))
			Aeron_LogWarn(EFFECTS_LOG, "%s:%d: particles layers aren't drawn yet; the layer is skipped",
						  file->path, ExplosionEffects_Line(map));
		else
			Aeron_LogWarn(
				EFFECTS_LOG,
				"%s:%d: a layer needs one of sixway, volume, sprite, flash or shockwave; it's skipped",
				file->path, ExplosionEffects_Line(map));
		return 0;
	}
	if (kind == XWA_EFFECT_LAYER_VOLUME && !allow_volume) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: a volume's fallback can't be a volume; it's skipped", file->path,
					  ExplosionEffects_Line(map));
		return 0;
	}
	layer->kind = (uint8_t)kind;
	LayerMaps maps = { map, NULL };
	const char* kind_name = KIND_NAMES[kind];
	if (kind == XWA_EFFECT_LAYER_SIXWAY || kind == XWA_EFFECT_LAYER_VOLUME) {
		const char* name = AeronConfigNode_Type(kind_value) == AERON_CONFIG_STRING
							   ? AeronConfigNode_String(kind_value, NULL)
							   : NULL;
		if (!name || !XwaNames_ValidName(name) || strlen(name) >= sizeof layer->asset) {
			Aeron_LogWarn(
				EFFECTS_LOG,
				"%s:%d: %s must be a file name of lower-case letters, digits and '_'; the layer is skipped",
				file->path, ExplosionEffects_Line(kind_value), kind_name);
			return 0;
		}
		snprintf(layer->asset, sizeof layer->asset, "%s", name);
	} else if (kind == XWA_EFFECT_LAYER_SPRITE) {
		layer->image_group =
			ExplosionEffects_IsNumber(kind_value) ? (int)AeronConfigNode_Int(kind_value, 0) : 0;
		if (layer->image_group <= 0) {
			Aeron_LogWarn(EFFECTS_LOG,
						  "%s:%d: sprite must be the number of an image group; the layer is skipped",
						  file->path, ExplosionEffects_Line(kind_value));
			return 0;
		}
	} else if (AeronConfigNode_Type(kind_value) == AERON_CONFIG_MAP) {
		maps.kind = kind_value;
		for (size_t i = 0; i < AeronConfigNode_MapCount(kind_value); ++i)
			if (AeronConfigNode_MapGet(map, AeronConfigNode_MapKeyAt(kind_value, i))) {
				Aeron_LogWarn(EFFECTS_LOG, "%s:%d: %s is given twice; the layer is skipped", file->path,
							  ExplosionEffects_Line(map), AeronConfigNode_MapKeyAt(kind_value, i));
				return 0;
			}
	} else if (AeronConfigNode_Type(kind_value) != AERON_CONFIG_NULL &&
			   !(AeronConfigNode_Type(kind_value) == AERON_CONFIG_BOOL &&
				 AeronConfigNode_Bool(kind_value, 0))) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: %s must be a map of its keys; the layer is skipped", file->path,
					  ExplosionEffects_Line(kind_value), kind_name);
		return 0;
	}
	/* warn about keys that are unknown, or that this kind doesn't take */
	const AeronConfigNode* key_maps[2] = { map, maps.kind };
	for (int m = 0; m < 2; ++m)
		for (size_t i = 0; key_maps[m] && i < AeronConfigNode_MapCount(key_maps[m]); ++i) {
			const char* key = AeronConfigNode_MapKeyAt(key_maps[m], i);
			const int line = ExplosionEffects_Line(AeronConfigNode_MapValueAt(key_maps[m], i));
			if (m == 0 && strcmp(key, kind_name) == 0)
				continue;
			int known = 0, taken = 0;
			for (size_t k = 0; k < sizeof LAYER_KEYS / sizeof LAYER_KEYS[0] && !known; ++k)
				if (strcmp(LAYER_KEYS[k].name, key) == 0) {
					known = 1;
					taken = (LAYER_KEYS[k].kinds >> kind) & 1u;
				}
			if (!known)
				Aeron_LogWarn(EFFECTS_LOG, "%s:%d: a layer doesn't take %s; it's ignored", file->path, line,
							  key);
			else if (!taken)
				Aeron_LogWarn(EFFECTS_LOG, "%s:%d: a %s layer doesn't take %s; it's ignored", file->path,
							  line, kind_name, key);
		}
	const AeronConfigNode* value;
	if (kind == XWA_EFFECT_LAYER_FLASH || kind == XWA_EFFECT_LAYER_SHOCKWAVE) {
		const AeronConfigNode* group = ExplosionEffects_LayerKey(&maps, "image_group");
		const AeronConfigNode* frame = ExplosionEffects_LayerKey(&maps, "frame");
		layer->image_group =
			group && ExplosionEffects_IsNumber(group) ? (int)AeronConfigNode_Int(group, 0) : 0;
		layer->frame = frame && ExplosionEffects_IsNumber(frame) ? (int)AeronConfigNode_Int(frame, 0) : 1;
		if ((group && layer->image_group <= 0) || layer->frame < 1) {
			Aeron_LogWarn(EFFECTS_LOG,
						  "%s:%d: image_group and frame must be numbers from 1; the layer is skipped",
						  file->path, ExplosionEffects_Line(group ? group : frame));
			return 0;
		}
		if (kind == XWA_EFFECT_LAYER_SHOCKWAVE && layer->image_group == 0) {
			Aeron_LogWarn(EFFECTS_LOG, "%s:%d: a shockwave needs image_group; the layer is skipped",
						  file->path, ExplosionEffects_Line(map));
			return 0;
		}
	}
	const AeronConfigNode* size = ExplosionEffects_LayerKey(&maps, "size");
	if (kind == XWA_EFFECT_LAYER_SHOCKWAVE) {
		static const char* const keys[] = { "start", "end" };
		const AeronConfigNode* start = AeronConfigNode_MapGet(size, "start");
		const AeronConfigNode* end = AeronConfigNode_MapGet(size, "end");
		if (!size || !start || !end) {
			Aeron_LogWarn(EFFECTS_LOG,
						  "%s:%d: a shockwave needs size: {start: LENGTH, end: LENGTH}; the layer is skipped",
						  file->path, ExplosionEffects_Line(size ? size : map));
			return 0;
		}
		ExplosionEffects_WarnUnknownKeys(file, size, "size", keys, 2);
		if (!ExplosionEffects_ReadLength(file, start, "size.start", 1, &layer->size) ||
			!ExplosionEffects_ReadLength(file, end, "size.end", 1, &layer->size_end))
			return 0;
	} else if (size) {
		static const char* const keys[] = {
			"of", "scale", "min_m", "max_m", "metres", "shared", "per_pixel"
		};
		const AeronConfigNode* per_pixel = AeronConfigNode_MapGet(size, "per_pixel");
		ExplosionEffects_WarnUnknownKeys(file, size, "size", keys, kind == XWA_EFFECT_LAYER_SPRITE ? 7 : 6);
		if (!ExplosionEffects_ReadLength(file, size, "size", 1, &layer->size))
			return 0;
		if (per_pixel && kind == XWA_EFFECT_LAYER_SPRITE &&
			!ExplosionEffects_ReadBool(file, per_pixel, "size.per_pixel", &layer->size.per_pixel))
			return 0;
	} else if (kind != XWA_EFFECT_LAYER_FLASH || layer->image_group != 0) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: a %s layer needs size; it's skipped", file->path,
					  ExplosionEffects_Line(map), kind_name);
		return 0;
	}
	/* the other keys; a wrong value skips the layer */
	int ok = 1;
	if ((value = ExplosionEffects_LayerKey(&maps, "count")) && ok &&
		AeronConfigNode_Type(value) == AERON_CONFIG_MAP) {
		/* {per_mesh: TYPE}: one copy per mesh of that type in the source's model */
		static const char* const keys[] = { "per_mesh" };
		const AeronConfigNode* per_mesh = AeronConfigNode_MapGet(value, "per_mesh");
		const char* name = AeronConfigNode_Type(per_mesh) == AERON_CONFIG_STRING
							   ? AeronConfigNode_String(per_mesh, NULL)
							   : NULL;
		const int type = Aeron_FlightNameFind(AERON_FLIGHT_MESH_TYPES, name);
		ExplosionEffects_WarnUnknownKeys(file, value, "count", keys, 1);
		if (type < 0 || type > INT8_MAX) {
			Aeron_LogWarn(EFFECTS_LOG,
						  "%s:%d: count.per_mesh must be a mesh type, such as fuselage or engine", file->path,
						  ExplosionEffects_Line(value));
			ok = 0;
		}
		layer->count_per_mesh = (int8_t)type;
	} else if (value && ok) {
		ok = ExplosionEffects_ReadRangeFrom(file, value, "count", 0.0f, &layer->count);
		layer->count.low = floorf(layer->count.low), layer->count.high = floorf(layer->count.high);
	}
	if ((value = ExplosionEffects_LayerKey(&maps, "offset")) && ok)
		ok = ExplosionEffects_ReadOffset(file, value, layer);
	if ((value = ExplosionEffects_LayerKey(&maps, "offset_m")) && ok) {
		if (layer->offset_kind != XWA_EFFECT_OFFSET_NONE) {
			Aeron_LogWarn(EFFECTS_LOG, "%s:%d: a layer takes offset or offset_m, not both", file->path,
						  ExplosionEffects_Line(value));
			ok = 0;
		} else {
			ok = ExplosionEffects_ReadVector(file, value, "offset_m", layer->offset_vector_m);
			layer->offset_kind = XWA_EFFECT_OFFSET_VECTOR;
		}
	}
	if ((value = ExplosionEffects_LayerKey(&maps, "spread")) && ok)
		ok = ExplosionEffects_ReadSpread(file, value, layer);
	if ((value = ExplosionEffects_LayerKey(&maps, "motion")) && ok)
		ok = ExplosionEffects_ReadMotion(file, value, layer);
	if ((value = ExplosionEffects_LayerKey(&maps, "delay_ms")) && ok)
		ok = ExplosionEffects_ReadRangeFrom(file, value, "delay_ms", 0.0f, &layer->delay_ms);
	if ((value = ExplosionEffects_LayerKey(&maps, "speed")) && ok &&
		(kind == XWA_EFFECT_LAYER_SIXWAY || kind == XWA_EFFECT_LAYER_SPRITE ||
		 kind == XWA_EFFECT_LAYER_VOLUME)) {
		if (AeronConfigNode_Type(value) == AERON_CONFIG_MAP) {
			/* {reference_m, follows_size, times}: the speed follows the size */
			static const char* const keys[] = { "reference_m", "follows_size", "times" };
			const AeronConfigNode* reference = AeronConfigNode_MapGet(value, "reference_m");
			const AeronConfigNode* follows = AeronConfigNode_MapGet(value, "follows_size");
			const AeronConfigNode* times = AeronConfigNode_MapGet(value, "times");
			ExplosionEffects_WarnUnknownKeys(file, value, "speed", keys, 3);
			XwaEffectRange read;
			ok = reference &&
				 ExplosionEffects_ReadRangeFrom(file, reference, "speed.reference_m", 1e-3f, &read);
			layer->speed_reference_m = read.low;
			if (ok && follows) {
				ok = ExplosionEffects_ReadRange(file, follows, "speed.follows_size", &read);
				layer->speed_follows_size = read.low;
			}
			if (ok && times)
				ok = ExplosionEffects_ReadRangeFrom(file, times, "speed.times", 1e-3f, &layer->speed);
			if (!reference)
				Aeron_LogWarn(EFFECTS_LOG, "%s:%d: speed needs reference_m", file->path,
							  ExplosionEffects_Line(value));
		} else {
			ok = ExplosionEffects_ReadRangeFrom(file, value, "speed", 1e-3f, &layer->speed);
		}
	}
	if (ok && (kind == XWA_EFFECT_LAYER_SIXWAY || kind == XWA_EFFECT_LAYER_VOLUME) &&
		(value = ExplosionEffects_LayerKey(&maps, "start_ms")))
		ok = ExplosionEffects_ReadRangeFrom(file, value, "start_ms", 0.0f, &layer->start_ms);
	if (ok && kind == XWA_EFFECT_LAYER_SPRITE && (value = ExplosionEffects_LayerKey(&maps, "frames_per_s"))) {
		ok = ExplosionEffects_ReadRangeFrom(file, value, "frames_per_s", 1e-3f, &layer->frames_per_s);
		layer->has_frames_per_s = 1;
	}
	if (ok && kind == XWA_EFFECT_LAYER_SIXWAY && (value = ExplosionEffects_LayerKey(&maps, "loop")))
		ok = ExplosionEffects_ReadLoop(file, value, layer);
	else if (ok && kind == XWA_EFFECT_LAYER_SPRITE && (value = ExplosionEffects_LayerKey(&maps, "loop")))
		ok = ExplosionEffects_ReadBool(file, value, "loop", &layer->loop);
	if (ok && kind != XWA_EFFECT_LAYER_SIXWAY && kind != XWA_EFFECT_LAYER_VOLUME &&
		(value = ExplosionEffects_LayerKey(&maps, "duration_ms"))) {
		ok = ExplosionEffects_ReadRangeFrom(file, value, "duration_ms", 1.0f, &layer->duration_ms);
		layer->has_duration = 1;
	}
	if (ok && (kind == XWA_EFFECT_LAYER_FLASH || kind == XWA_EFFECT_LAYER_SHOCKWAVE) &&
		!layer->has_duration) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: a %s layer needs duration_ms; it's skipped", file->path,
					  ExplosionEffects_Line(map), kind_name);
		ok = 0;
	}
	if (ok && kind == XWA_EFFECT_LAYER_SPRITE && !layer->has_duration && !layer->has_frames_per_s) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: a sprite layer needs duration_ms or frames_per_s; it's skipped",
					  file->path, ExplosionEffects_Line(map));
		ok = 0;
	}
	if (ok && (value = ExplosionEffects_LayerKey(&maps, "fade_in_ms")))
		ok = ExplosionEffects_ReadRangeFrom(file, value, "fade_in_ms", 0.0f, &layer->fade_in_ms);
	if (ok && (value = ExplosionEffects_LayerKey(&maps, "fade_out_ms")))
		ok = ExplosionEffects_ReadRangeFrom(file, value, "fade_out_ms", 0.0f, &layer->fade_out_ms);
	if (ok && (value = ExplosionEffects_LayerKey(&maps, "opacity")))
		ok = ExplosionEffects_ReadRangeFrom(file, value, "opacity", 0.0f, &layer->opacity);
	if (ok && kind != XWA_EFFECT_LAYER_VOLUME && kind != XWA_EFFECT_LAYER_SHOCKWAVE) {
		if ((value = ExplosionEffects_LayerKey(&maps, "roll")) && !ExplosionEffects_IsName(value, "random")) {
			ok = ExplosionEffects_ReadRange(file, value, "roll", &layer->roll_degrees);
			layer->random_roll = 0;
		}
		if (ok && (value = ExplosionEffects_LayerKey(&maps, "roll_rate_degrees")))
			ok = ExplosionEffects_ReadRange(file, value, "roll_rate_degrees", &layer->roll_rate_degrees);
	}
	if (ok && (kind == XWA_EFFECT_LAYER_SIXWAY || kind == XWA_EFFECT_LAYER_SPRITE) &&
		(value = ExplosionEffects_LayerKey(&maps, "mirror"))) {
		if (ExplosionEffects_IsName(value, "random"))
			layer->mirror = XWA_EFFECT_MIRROR_RANDOM;
		else
			ok = ExplosionEffects_ReadBool(file, value, "mirror", &layer->mirror);
	}
	if (ok && kind == XWA_EFFECT_LAYER_VOLUME && (value = ExplosionEffects_LayerKey(&maps, "rotation")) &&
		!ExplosionEffects_IsName(value, "random")) {
		const AeronConfigNode* along = AeronConfigNode_MapGet(value, "along");
		ok = along && ExplosionEffects_ReadAxis(file, along, "rotation.along", &layer->volume_up_axis);
		if (!along)
			Aeron_LogWarn(EFFECTS_LOG, "%s:%d: rotation must be random or {along: AXIS}", file->path,
						  ExplosionEffects_Line(value));
	}
	if (ok && kind == XWA_EFFECT_LAYER_SIXWAY) {
		if ((value = ExplosionEffects_LayerKey(&maps, "smoke_tint")))
			ok = ExplosionEffects_ReadColor(file, value, "smoke_tint", layer->smoke_tint);
		if (ok && (value = ExplosionEffects_LayerKey(&maps, "fire_tint")))
			ok = ExplosionEffects_ReadColor(file, value, "fire_tint", layer->fire_tint);
		if (ok && (value = ExplosionEffects_LayerKey(&maps, "fire_brightness")))
			ok =
				ExplosionEffects_ReadRangeFrom(file, value, "fire_brightness", 0.0f, &layer->fire_brightness);
		if (ok && (value = ExplosionEffects_LayerKey(&maps, "smoke_lighting")))
			ok = ExplosionEffects_ReadRangeFrom(file, value, "smoke_lighting", 0.0f, &layer->smoke_lighting);
		if (ok && (value = ExplosionEffects_LayerKey(&maps, "fire_ramp")))
			ok = ExplosionEffects_ReadFireRamp(file, value, layer);
	}
	if (ok &&
		(kind == XWA_EFFECT_LAYER_SPRITE || kind == XWA_EFFECT_LAYER_FLASH ||
		 kind == XWA_EFFECT_LAYER_SHOCKWAVE) &&
		(value = ExplosionEffects_LayerKey(&maps, "color")))
		ok = ExplosionEffects_ReadColor(file, value, "color", layer->color);
	if (ok && kind == XWA_EFFECT_LAYER_FLASH && (value = ExplosionEffects_LayerKey(&maps, "lens_flare")))
		ok = ExplosionEffects_ReadLensFlare(file, value, layer);
	if (ok && kind == XWA_EFFECT_LAYER_SHOCKWAVE && (value = ExplosionEffects_LayerKey(&maps, "plane")) &&
		!ExplosionEffects_IsName(value, "random")) {
		ok = ExplosionEffects_ReadAxis(file, value, "plane", &layer->plane_normal);
		if (!ok)
			Aeron_LogWarn(EFFECTS_LOG, "%s:%d: plane can also be random", file->path,
						  ExplosionEffects_Line(value));
	}
	if (ok && (value = ExplosionEffects_LayerKey(&maps, "linger")))
		ok = ExplosionEffects_ReadBool(file, value, "linger", &layer->linger);
	if (ok && kind == XWA_EFFECT_LAYER_FLASH &&
		(value = ExplosionEffects_LayerKey(&maps, "max_distance_m"))) {
		XwaEffectRange distance;
		ok = ExplosionEffects_ReadRangeFrom(file, value, "max_distance_m", 0.0f, &distance);
		layer->max_distance_m = distance.low;
	}
	if (ok && (value = ExplosionEffects_LayerKey(&maps, "min_distance"))) {
		static const char* const keys[] = { "of", "scale", "min_m", "max_m", "metres", "shared" };
		ExplosionEffects_WarnUnknownKeys(file, value, "min_distance", keys, sizeof keys / sizeof keys[0]);
		ok = ExplosionEffects_ReadLength(file, value, "min_distance", 1, &layer->min_distance);
	}
	if (ok && (value = ExplosionEffects_LayerKey(&maps, "min_screen_px"))) {
		XwaEffectRange px;
		ok = ExplosionEffects_ReadRangeFrom(file, value, "min_screen_px", 0.0f, &px);
		layer->min_screen_px = px.low;
	}
	if (ok && kind == XWA_EFFECT_LAYER_VOLUME && (value = ExplosionEffects_LayerKey(&maps, "fallback"))) {
		XwaEffectLayer fallback;
		ok = ExplosionEffects_ReadLayer(file, value, 0, &fallback);
		if (ok)
			layer->fallback_layer = ExplosionEffects_AddLayer(&fallback);
		ok = ok && layer->fallback_layer >= 0;
	}
	if (!ok) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: the %s layer is skipped", file->path, ExplosionEffects_Line(map),
					  kind_name);
		return 0;
	}
	/* list what a mission will need to load for it */
	if (kind == XWA_EFFECT_LAYER_SIXWAY)
		ExplosionEffects_AddName(&s_effects.sixways, &s_effects.sixway_count, &s_effects.sixway_capacity,
								 layer->asset);
	else if (kind == XWA_EFFECT_LAYER_VOLUME)
		ExplosionEffects_AddName(&s_effects.volumes, &s_effects.volume_count, &s_effects.volume_capacity,
								 layer->asset);
	ExplosionEffects_AddImageGroup(layer->image_group);
	return 1;
}

/* ---- effects ---- */

/* Reads a list of layers and adds the ones without mistakes to the list of all layers, one after the other.
   Returns 0 when `list` isn't a list. */
static int ExplosionEffects_ReadLayers(const SourceFile* file, const AeronConfigNode* list, int* first,
									   int* count) {
	if (AeronConfigNode_Type(list) != AERON_CONFIG_SEQUENCE) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: layers must be a list", file->path, ExplosionEffects_Line(list));
		return 0;
	}
	/* A volume's fallback is added to the list of all layers as soon as it's read, so read the whole list
	   first: its layers must stay one after the other. */
	const size_t total = AeronConfigNode_SequenceCount(list);
	XwaEffectLayer* read = calloc(total ? total : 1, sizeof *read);
	int kept = 0;
	for (size_t i = 0; read && i < total; ++i)
		if (ExplosionEffects_ReadLayer(file, AeronConfigNode_SequenceGet(list, i), 1, &read[kept]))
			++kept;
	*first = s_effects.layer_count;
	for (int i = 0; i < kept; ++i)
		(void)ExplosionEffects_AddLayer(&read[i]);
	*count = kept;
	free(read);
	return 1;
}

static int ExplosionEffects_ReadLight(const SourceFile* file, const AeronConfigNode* node,
									  XwaEffectLight* light) {
	static const char* const keys[] = { "from", "strength", "curve", "radius_m", "power_w_per_m" };
	if (ExplosionEffects_IsName(node, "none")) {
		light->from = XWA_EFFECT_LIGHT_NONE;
		return 1;
	}
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: light must be none or a map", file->path,
					  ExplosionEffects_Line(node));
		return 0;
	}
	ExplosionEffects_WarnUnknownKeys(file, node, "light", keys, sizeof keys / sizeof keys[0]);
	const AeronConfigNode* from = AeronConfigNode_MapGet(node, "from");
	const AeronConfigNode* value;
	if (from) {
		static const char* const names[] = { "none", "sixway", "volume", "curve" };
		int found = -1;
		for (int i = 0; i < 4; ++i)
			if (ExplosionEffects_IsName(from, names[i]))
				found = i;
		if (found < 0) {
			Aeron_LogWarn(EFFECTS_LOG, "%s:%d: light.from must be sixway, volume, curve or none", file->path,
						  ExplosionEffects_Line(from));
			return 0;
		}
		light->from = (uint8_t)found;
	}
	if ((value = AeronConfigNode_MapGet(node, "strength")) &&
		!ExplosionEffects_ReadRangeFrom(file, value, "light.strength", 0.0f, &light->strength))
		return 0;
	if ((value = AeronConfigNode_MapGet(node, "radius_m"))) {
		XwaEffectRange read;
		if (!ExplosionEffects_ReadRangeFrom(file, value, "light.radius_m", 0.0f, &read))
			return 0;
		light->radius_m = read.low;
	}
	if ((value = AeronConfigNode_MapGet(node, "power_w_per_m"))) {
		XwaEffectRange read;
		if (!ExplosionEffects_ReadRangeFrom(file, value, "light.power_w_per_m", 0.0f, &read))
			return 0;
		light->power_w_per_m = read.low;
	}
	const AeronConfigNode* curve = AeronConfigNode_MapGet(node, "curve");
	if (light->from == XWA_EFFECT_LIGHT_CURVE) {
		const size_t count = AeronConfigNode_SequenceCount(curve);
		if (!curve || AeronConfigNode_Type(curve) != AERON_CONFIG_SEQUENCE || count < 1 ||
			count > XWA_EFFECT_CURVE_MAX) {
			Aeron_LogWarn(
				EFFECTS_LOG,
				"%s:%d: a light from a curve needs curve: a list of 1 to %d [ms, [r, g, b], power_w]",
				file->path, ExplosionEffects_Line(curve ? curve : node), XWA_EFFECT_CURVE_MAX);
			return 0;
		}
		for (size_t i = 0; i < count; ++i) {
			const AeronConfigNode* point = AeronConfigNode_SequenceGet(curve, i);
			const AeronConfigNode* ms = AeronConfigNode_SequenceGet(point, 0);
			const AeronConfigNode* power = AeronConfigNode_SequenceGet(point, 2);
			light->curve_ms[i] = (float)AeronConfigNode_Float(ms, -1.0);
			light->curve_power_w[i] = (float)AeronConfigNode_Float(power, -1.0);
			if (AeronConfigNode_SequenceCount(point) != 3 || !ExplosionEffects_IsNumber(ms) ||
				!ExplosionEffects_IsNumber(power) || light->curve_ms[i] < 0.0f ||
				light->curve_power_w[i] < 0.0f || (i > 0 && light->curve_ms[i] < light->curve_ms[i - 1]) ||
				!ExplosionEffects_ReadVector(file, AeronConfigNode_SequenceGet(point, 1),
											 "light.curve's colour", light->curve_rgb[i])) {
				Aeron_LogWarn(EFFECTS_LOG,
							  "%s:%d: light.curve's points are [ms, [r, g, b], power_w], in order of time",
							  file->path, ExplosionEffects_Line(point));
				return 0;
			}
		}
		light->curve_count = (int)count;
	} else if (curve) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: light.curve needs from: curve; it's ignored", file->path,
					  ExplosionEffects_Line(curve));
	}
	return 1;
}

/* When the effect's light doesn't say where it comes from: the first six-way flipbook, else the first
   volume, else none. */
/* The light that layers first to first + count - 1 give by default: a six-way flipbook's, else a volume's,
   else none. */
static uint8_t ExplosionEffects_LayersLight(int first, int count) {
	uint8_t from = XWA_EFFECT_LIGHT_NONE;
	for (int k = first; k < first + count; ++k) {
		if (s_effects.layers[k].kind == XWA_EFFECT_LAYER_SIXWAY)
			return XWA_EFFECT_LIGHT_SIXWAY;
		if (s_effects.layers[k].kind == XWA_EFFECT_LAYER_VOLUME)
			from = XWA_EFFECT_LIGHT_VOLUME;
	}
	return from;
}

static uint8_t ExplosionEffects_DefaultLight(const XwaExplosionEffect* effect) {
	uint8_t from = XWA_EFFECT_LIGHT_NONE;
	for (int v = effect->first_variant; v < effect->first_variant + effect->variant_count; ++v) {
		const XwaEffectVariant* variant = &s_effects.variants[v];
		const uint8_t layers = ExplosionEffects_LayersLight(variant->first_layer, variant->layer_count);
		if (layers == XWA_EFFECT_LIGHT_SIXWAY)
			return layers;
		if (layers == XWA_EFFECT_LIGHT_VOLUME)
			from = layers;
	}
	return from;
}

static int ExplosionEffects_AddVariant(const XwaEffectVariant* variant) {
	if (!ExplosionEffects_Reserve((void**)&s_effects.variants, &s_effects.variant_capacity,
								  s_effects.variant_count + 1, sizeof *s_effects.variants))
		return 0;
	s_effects.variants[s_effects.variant_count++] = *variant;
	return 1;
}

static int ExplosionEffects_ReadEffectName(const SourceFile* file, const AeronConfigNode* node,
										   const char* key, char out[XWA_EFFECT_NAME_MAX]);

/* Reads an effect's `while_dying`: a list of {effect, rate_per_s, count, delay_ms, spread, offset, motion}.
   The effect names become indices once both files are read. A wrong entry is skipped. */
static void ExplosionEffects_ReadDyingEntries(const SourceFile* file, const AeronConfigNode* node,
											  const char* name, XwaExplosionEffect* effect) {
	static const char* const keys[] = { "effect",     "spread", "offset",  "motion",
										"rate_per_s", "count",  "delay_ms" };
	effect->first_dying_entry = s_effects.dying_entry_count;
	effect->dying_entry_count = 0;
	if (AeronConfigNode_Type(node) != AERON_CONFIG_SEQUENCE) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: effect %s: while_dying must be a list of entries; it's ignored",
					  file->path, ExplosionEffects_Line(node), name);
		return;
	}
	for (size_t i = 0; i < AeronConfigNode_SequenceCount(node); ++i) {
		const AeronConfigNode* item = AeronConfigNode_SequenceGet(node, i);
		const AeronConfigNode* value;
		XwaEffectDyingEntry entry;
		memset(&entry, 0, sizeof entry);
		entry.effect = XWA_EXPLOSION_EFFECT_NONE;
		entry.path = file->path;
		entry.line = ExplosionEffects_Line(item);
		if (AeronConfigNode_Type(item) != AERON_CONFIG_MAP ||
			!(value = AeronConfigNode_MapGet(item, "effect"))) {
			Aeron_LogWarn(EFFECTS_LOG, "%s:%d: effect %s: a while_dying entry needs effect; it's skipped",
						  file->path, entry.line, name);
			continue;
		}
		ExplosionEffects_WarnUnknownKeys(file, item, "a while_dying entry", keys,
										 sizeof keys / sizeof keys[0]);
		int ok = ExplosionEffects_ReadEffectName(file, value, "while_dying's effect", entry.effect_name);
		if (ok && (value = AeronConfigNode_MapGet(item, "spread")))
			ok = ExplosionEffects_ReadSpread(file, value, &entry.place);
		if (ok && (value = AeronConfigNode_MapGet(item, "offset"))) {
			ok = ExplosionEffects_ReadOffset(file, value, &entry.place);
			if (ok && entry.place.offset_axis == XWA_EFFECT_AXIS_CAMERA) {
				Aeron_LogWarn(EFFECTS_LOG, "%s:%d: while_dying's offset can't be along the camera",
							  file->path, ExplosionEffects_Line(value));
				ok = 0;
			}
		}
		if (ok && (value = AeronConfigNode_MapGet(item, "motion")))
			ok = ExplosionEffects_ReadMotion(file, value, &entry.place);
		if (ok && (value = AeronConfigNode_MapGet(item, "rate_per_s"))) {
			/* a number, or {start, end} */
			XwaEffectRange start, end;
			if (AeronConfigNode_Type(value) == AERON_CONFIG_MAP) {
				static const char* const rate_keys[] = { "start", "end" };
				const AeronConfigNode* at_start = AeronConfigNode_MapGet(value, "start");
				const AeronConfigNode* at_end = AeronConfigNode_MapGet(value, "end");
				ExplosionEffects_WarnUnknownKeys(file, value, "rate_per_s", rate_keys, 2);
				ok = at_start && at_end &&
					 ExplosionEffects_ReadRangeFrom(file, at_start, "rate_per_s.start", 0.0f, &start) &&
					 ExplosionEffects_ReadRangeFrom(file, at_end, "rate_per_s.end", 0.0f, &end);
				if (!at_start || !at_end)
					Aeron_LogWarn(EFFECTS_LOG, "%s:%d: rate_per_s must be a number or {start, end}",
								  file->path, ExplosionEffects_Line(value));
			} else {
				ok = ExplosionEffects_ReadRangeFrom(file, value, "rate_per_s", 0.0f, &start);
				end = start;
			}
			entry.rate_start = start.low, entry.rate_end = end.low;
		}
		if (ok && (value = AeronConfigNode_MapGet(item, "count"))) {
			ok = ExplosionEffects_ReadRangeFrom(file, value, "count", 0.0f, &entry.count);
			entry.count.low = floorf(entry.count.low), entry.count.high = floorf(entry.count.high);
		}
		if (ok && (value = AeronConfigNode_MapGet(item, "delay_ms")))
			ok = ExplosionEffects_ReadRangeFrom(file, value, "delay_ms", 0.0f, &entry.delay_ms);
		if (!ok) {
			Aeron_LogWarn(EFFECTS_LOG, "%s:%d: effect %s: that while_dying entry is skipped", file->path,
						  entry.line, name);
			continue;
		}
		if (!(entry.rate_start > 0.0f) && !(entry.rate_end > 0.0f) && !(entry.count.high > 0.0f)) {
			Aeron_LogWarn(EFFECTS_LOG,
						  "%s:%d: effect %s: a while_dying entry with no rate_per_s or count starts nothing; "
						  "it's skipped",
						  file->path, entry.line, name);
			continue;
		}
		if (!ExplosionEffects_Reserve((void**)&s_effects.dying_entries, &s_effects.dying_entry_capacity,
									  s_effects.dying_entry_count + 1, sizeof *s_effects.dying_entries))
			return;
		s_effects.dying_entries[s_effects.dying_entry_count++] = entry;
		++effect->dying_entry_count;
	}
}

/* Whether every layer of `variant` loops, so that none of them ends. */
static int ExplosionEffects_OnlyLoops(const XwaEffectVariant* variant) {
	for (int k = variant->first_layer; k < variant->first_layer + variant->layer_count; ++k) {
		const XwaEffectLayer* layer = &s_effects.layers[k];
		if (!layer->loop || (layer->kind == XWA_EFFECT_LAYER_SPRITE && layer->has_duration))
			return 0;
	}
	return 1;
}

/* Reads effect `name`. It replaces an effect of the same name that was read before, from the stock file. */
static void ExplosionEffects_ReadEffect(const SourceFile* file, const char* name,
										const AeronConfigNode* node) {
	static const char* const keys[] = { "layers", "variants", "light", "lifetime_ms", "while_dying" };
	if (!XwaNames_ValidName(name) || strlen(name) >= XWA_EFFECT_NAME_MAX) {
		Aeron_LogWarn(EFFECTS_LOG,
					  "%s:%d: the effect name %s must be lower-case letters, digits and '_'; it's skipped",
					  file->path, ExplosionEffects_Line(node), name);
		return;
	}
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: effect %s must be a map; it's skipped", file->path,
					  ExplosionEffects_Line(node), name);
		return;
	}
	ExplosionEffects_WarnUnknownKeys(file, node, "an effect", keys, sizeof keys / sizeof keys[0]);
	XwaExplosionEffect effect;
	memset(&effect, 0, sizeof effect);
	snprintf(effect.name, sizeof effect.name, "%s", name);
	effect.light.strength.low = effect.light.strength.high = 1.0f;
	const AeronConfigNode* layers = AeronConfigNode_MapGet(node, "layers");
	const AeronConfigNode* variants = AeronConfigNode_MapGet(node, "variants");
	const AeronConfigNode* light = AeronConfigNode_MapGet(node, "light");
	const AeronConfigNode* lifetime = AeronConfigNode_MapGet(node, "lifetime_ms");
	const AeronConfigNode* while_dying = AeronConfigNode_MapGet(node, "while_dying");
	if ((layers && variants) || (!layers && !variants && !while_dying)) {
		Aeron_LogWarn(EFFECTS_LOG,
					  "%s:%d: effect %s needs layers or variants, not both, or while_dying; it's skipped",
					  file->path, ExplosionEffects_Line(node), name);
		return;
	}
	if (lifetime && ExplosionEffects_IsName(lifetime, "images")) {
		effect.lifetime_images = 1;
	} else if (lifetime) {
		if (!ExplosionEffects_ReadRangeFrom(file, lifetime, "lifetime_ms", 1.0f, &effect.lifetime_ms)) {
			Aeron_LogWarn(EFFECTS_LOG, "%s:%d: effect %s is skipped", file->path, ExplosionEffects_Line(node),
						  name);
			return;
		}
		effect.has_lifetime = 1;
	}
	if (light && !ExplosionEffects_ReadLight(file, light, &effect.light)) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: effect %s is skipped", file->path, ExplosionEffects_Line(node),
					  name);
		return;
	}
	effect.first_variant = s_effects.variant_count;
	if (layers) {
		XwaEffectVariant variant;
		memset(&variant, 0, sizeof variant);
		variant.weight = 1.0f;
		if (!ExplosionEffects_ReadLayers(file, layers, &variant.first_layer, &variant.layer_count) ||
			!ExplosionEffects_AddVariant(&variant))
			return;
	} else if (variants) {
		if (AeronConfigNode_Type(variants) != AERON_CONFIG_SEQUENCE ||
			AeronConfigNode_SequenceCount(variants) == 0) {
			Aeron_LogWarn(EFFECTS_LOG,
						  "%s:%d: effect %s: variants must be a list of {weight, layers}; it's skipped",
						  file->path, ExplosionEffects_Line(variants), name);
			return;
		}
		for (size_t i = 0; i < AeronConfigNode_SequenceCount(variants); ++i) {
			static const char* const variant_keys[] = { "weight", "layers", "light" };
			const AeronConfigNode* item = AeronConfigNode_SequenceGet(variants, i);
			const AeronConfigNode* weight = AeronConfigNode_MapGet(item, "weight");
			const AeronConfigNode* list = AeronConfigNode_MapGet(item, "layers");
			const AeronConfigNode* variant_light = AeronConfigNode_MapGet(item, "light");
			XwaEffectVariant variant;
			memset(&variant, 0, sizeof variant);
			variant.weight = 1.0f;
			XwaEffectRange read;
			if (AeronConfigNode_Type(item) != AERON_CONFIG_MAP || !list) {
				Aeron_LogWarn(EFFECTS_LOG, "%s:%d: effect %s: a variant needs layers; it's skipped",
							  file->path, ExplosionEffects_Line(item), name);
				continue;
			}
			ExplosionEffects_WarnUnknownKeys(file, item, "a variant", variant_keys, 3);
			if (weight) {
				if (!ExplosionEffects_ReadRangeFrom(file, weight, "weight", 0.0f, &read))
					continue;
				variant.weight = read.low;
			}
			variant.light.strength.low = variant.light.strength.high = 1.0f;
			if (variant_light && !ExplosionEffects_ReadLight(file, variant_light, &variant.light))
				continue;
			if (!ExplosionEffects_ReadLayers(file, list, &variant.first_layer, &variant.layer_count))
				continue;
			if (variant_light) {
				/* without `from`, the default of the variant's own layers */
				variant.has_light = 1;
				if (!ExplosionEffects_IsName(variant_light, "none") &&
					!AeronConfigNode_MapGet(variant_light, "from"))
					variant.light.from =
						ExplosionEffects_LayersLight(variant.first_layer, variant.layer_count);
			}
			(void)ExplosionEffects_AddVariant(&variant);
		}
	}
	effect.variant_count = s_effects.variant_count - effect.first_variant;
	if (while_dying)
		ExplosionEffects_ReadDyingEntries(file, while_dying, name, &effect);
	if ((layers || variants) && effect.variant_count == 0) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: effect %s has no variant left; it's skipped", file->path,
					  ExplosionEffects_Line(node), name);
		return;
	}
	if (!layers && !variants && effect.dying_entry_count == 0) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: effect %s has no while_dying entry left; it's skipped", file->path,
					  ExplosionEffects_Line(node), name);
		return;
	}
	effect.path = file->path;
	effect.line = ExplosionEffects_Line(node);
	const int light_source_given =
		light && (ExplosionEffects_IsName(light, "none") || AeronConfigNode_MapGet(light, "from") != NULL);
	if (!light_source_given)
		effect.light.from = ExplosionEffects_DefaultLight(&effect);
	/* The replaced effect's variants and layers stay in their lists, unused. */
	const int replaced = XwaExplosionEffects_Find(name);
	if (replaced >= 0) {
		s_effects.effects[replaced] = effect;
		return;
	}
	if (ExplosionEffects_Reserve((void**)&s_effects.effects, &s_effects.effect_capacity,
								 s_effects.effect_count + 1, sizeof *s_effects.effects))
		s_effects.effects[s_effects.effect_count++] = effect;
}

/* Warns when effect `index` would never end as an explosion's effect: every layer of one of its variants
   loops, and it has no lifetime_ms. As a dying craft's effect, its loops end when the craft blows up. */
static void ExplosionEffects_WarnIfEndless(uint16_t index) {
	const XwaExplosionEffect* effect = XwaExplosionEffects_Effect(index);
	if (!effect || effect->has_lifetime || effect->lifetime_images)
		return;
	for (int v = 0; v < effect->variant_count; ++v)
		if (ExplosionEffects_OnlyLoops(&s_effects.variants[effect->first_variant + v])) {
			Aeron_LogWarn(EFFECTS_LOG,
						  "%s:%d: effect %s: every layer of a variant loops, so as an explosion's effect it "
						  "needs lifetime_ms. Without it, the explosion lasts as long as the game's images.",
						  effect->path, effect->line, effect->name);
			return;
		}
}

static void ExplosionEffects_CheckOne(uint16_t effect, uint8_t* checked) {
	if (effect < s_effects.effect_count && !checked[effect]) {
		checked[effect] = 1;
		ExplosionEffects_WarnIfEndless(effect);
	}
}

/* Warns about each effect of rule table `table` that would never end; `checked` marks those already seen. */
static void ExplosionEffects_CheckEndless(const RuleTable* table, uint8_t* checked) {
	ExplosionEffects_CheckOne(table->default_effect, checked);
	for (int i = 0; i < GENUS_COUNT; ++i)
		ExplosionEffects_CheckOne(table->by_genus[i], checked);
	for (int i = 0; i < table->type_count; ++i)
		ExplosionEffects_CheckOne(table->by_type[i].effect, checked);
	for (int i = 0; i < table->weapon_count; ++i)
		ExplosionEffects_CheckOne(table->by_weapon[i].effect, checked);
}

/* ---- rules ---- */

static void ExplosionEffects_FreeNamedTable(NamedRuleTable* table) {
	free(table->by_type);
	free(table->by_weapon);
	memset(table, 0, sizeof *table);
}

/* Reads the effect name of a rule entry: an effect, or `none`. */
static int ExplosionEffects_ReadEffectName(const SourceFile* file, const AeronConfigNode* node,
										   const char* key, char out[XWA_EFFECT_NAME_MAX]) {
	const char* name =
		AeronConfigNode_Type(node) == AERON_CONFIG_STRING ? AeronConfigNode_String(node, NULL) : NULL;
	if (!name || strlen(name) >= XWA_EFFECT_NAME_MAX) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: %s must name an effect, or none", file->path,
					  ExplosionEffects_Line(node), key);
		return 0;
	}
	snprintf(out, XWA_EFFECT_NAME_MAX, "%s", name);
	return 1;
}

/* Reads a map of names (genera, object types or weapons) to effects. */
static void ExplosionEffects_ReadNamedEntries(const SourceFile* file, const AeronConfigNode* node,
											  const XwaNameTable* names, const char* key, NamedEntry** out,
											  int* count) {
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: %s must be a map of names to effects", file->path,
					  ExplosionEffects_Line(node), key);
		return;
	}
	const size_t total = AeronConfigNode_MapCount(node);
	*out = calloc(total ? total : 1, sizeof **out);
	*count = 0;
	for (size_t i = 0; *out && i < total; ++i) {
		const char* name = AeronConfigNode_MapKeyAt(node, i);
		const AeronConfigNode* value = AeronConfigNode_MapValueAt(node, i);
		const int found =
			file->uses_stock_names ? XwaNames_FindStock(names, name) : XwaNames_Find(names, name);
		if (found < 0) {
			XwaNames_LogUnknown(names, file->path, ExplosionEffects_Line(value), key, name);
			continue;
		}
		if (!ExplosionEffects_ReadEffectName(file, value, key, (*out)[*count].effect))
			continue;
		(*out)[(*count)++].value = found;
	}
}

/* The kinds of rules, by the keys they take. */
enum {
	RULE_READ_CAUSE = 0,      /* a cause's rule: all the keys */
	RULE_READ_SHIELDED,       /* a cause's `shielded` part: no `shielded` or `draw_dropped` */
	RULE_READ_DYING,          /* the `dying` rule: no `weapon`, `shielded` or `draw_dropped` */
	RULE_READ_MODEL,          /* a model's own rule for a cause: `default`, `weapon` and `shielded` */
	RULE_READ_MODEL_SHIELDED, /* its `shielded` part: `default` and `weapon` */
	RULE_READ_MODEL_DYING,    /* a model's own `dying`: `default` */
};

static const char* const RULE_KEYS[] = { "default", "genus", "type", "weapon", "shielded", "draw_dropped" };
static const char* const MODEL_RULE_KEYS[] = { "default", "weapon", "shielded" };

/* The keys that each kind of rule takes: the first key_count of `keys`. */
static const struct {
	const char* const* keys;
	int key_count;
	uint8_t genus_and_type, weapon, unplaced;
	int shielded_mode; /* the kind of its `shielded` part, or -1 when it has none */
	const char* what;  /* for messages */
} RULE_READ_MODES[] = {
	[RULE_READ_CAUSE] = { RULE_KEYS, 6, 1, 1, 1, RULE_READ_SHIELDED, "a rule" },
	[RULE_READ_SHIELDED] = { RULE_KEYS, 4, 1, 1, 0, -1, "shielded" },
	[RULE_READ_DYING] = { RULE_KEYS, 3, 1, 0, 0, -1, "a rule" },
	[RULE_READ_MODEL] = { MODEL_RULE_KEYS, 3, 0, 1, 0, RULE_READ_MODEL_SHIELDED, "a model's effect" },
	[RULE_READ_MODEL_SHIELDED] = { MODEL_RULE_KEYS, 2, 0, 1, 0, -1, "shielded" },
	[RULE_READ_MODEL_DYING] = { MODEL_RULE_KEYS, 1, 0, 0, 0, -1, "a model's effect" },
};

/* Reads a rule of kind `mode`: an effect name, or a map. The map of a cause's rule can also have `shielded`,
   a rule of its own, and `draw_dropped`. */
static void ExplosionEffects_ReadRule(const SourceFile* file, const AeronConfigNode* node, const char* cause,
									  int mode, NamedCauseRules* rules, NamedRuleTable* table) {
	const int shielded_mode = RULE_READ_MODES[mode].shielded_mode;
	memset(table, 0, sizeof *table);
	if (AeronConfigNode_Type(node) == AERON_CONFIG_STRING) {
		(void)ExplosionEffects_ReadEffectName(file, node, cause, table->default_effect);
		return;
	}
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: the rule for %s must be an effect name or a map", file->path,
					  ExplosionEffects_Line(node), cause);
		return;
	}
	ExplosionEffects_WarnUnknownKeys(file, node, RULE_READ_MODES[mode].what, RULE_READ_MODES[mode].keys,
									 RULE_READ_MODES[mode].key_count);
	const AeronConfigNode* value;
	if ((value = AeronConfigNode_MapGet(node, "default")))
		(void)ExplosionEffects_ReadEffectName(file, value, "default", table->default_effect);
	if (RULE_READ_MODES[mode].genus_and_type && (value = AeronConfigNode_MapGet(node, "genus"))) {
		NamedEntry* genus = NULL;
		int count = 0;
		ExplosionEffects_ReadNamedEntries(file, value, &g_xwaGenusNames, "genus", &genus, &count);
		for (int i = 0; i < count; ++i)
			memcpy(table->by_genus[genus[i].value], genus[i].effect, XWA_EFFECT_NAME_MAX);
		free(genus);
	}
	if (RULE_READ_MODES[mode].genus_and_type && (value = AeronConfigNode_MapGet(node, "type")))
		ExplosionEffects_ReadNamedEntries(file, value, &g_xwaObjectTypeNames, "type", &table->by_type,
										  &table->type_count);
	if (RULE_READ_MODES[mode].weapon && (value = AeronConfigNode_MapGet(node, "weapon")))
		ExplosionEffects_ReadNamedEntries(file, value, &g_xwaWeaponTypeNames, "weapon", &table->by_weapon,
										  &table->weapon_count);
	if (shielded_mode >= 0 && (value = AeronConfigNode_MapGet(node, "shielded"))) {
		ExplosionEffects_ReadRule(file, value, "shielded", shielded_mode, rules, &rules->shielded);
		rules->has_shielded = 1;
	}
	if (RULE_READ_MODES[mode].unplaced && (value = AeronConfigNode_MapGet(node, "draw_dropped")))
		(void)ExplosionEffects_ReadBool(file, value, "draw_dropped", &rules->unplaced);
}

/* Reads the `rules` map. A cause's rule replaces the one read before for it, from the stock file. */
static void ExplosionEffects_ReadRules(const SourceFile* file, const AeronConfigNode* node) {
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: rules must be a map of causes", file->path,
					  ExplosionEffects_Line(node));
		return;
	}
	for (size_t i = 0; i < AeronConfigNode_MapCount(node); ++i) {
		const char* cause_name = AeronConfigNode_MapKeyAt(node, i);
		const AeronConfigNode* value = AeronConfigNode_MapValueAt(node, i);
		int cause = strcmp(cause_name, "dying") == 0 ? RULE_DYING : -1;
		for (int c = 0; c < XWA_EXPLOSION_CAUSE_COUNT && cause < 0; ++c)
			if (strcmp(XwaExplosionCause_Name(c), cause_name) == 0)
				cause = c;
		if (cause < 0) {
			Aeron_LogWarn(EFFECTS_LOG, "%s:%d: %s isn't a cause or dying; it's ignored", file->path,
						  ExplosionEffects_Line(value), cause_name);
			continue;
		}
		NamedCauseRules* rules = file->uses_stock_names ? &s_stockNamedRules[cause] : &s_namedRules[cause];
		ExplosionEffects_FreeNamedTable(&rules->rule);
		ExplosionEffects_FreeNamedTable(&rules->shielded);
		memset(rules, 0, sizeof *rules);
		rules->present = 1;
		rules->unplaced = 1;
		snprintf(rules->path, sizeof rules->path, "%s", file->path);
		rules->line = ExplosionEffects_Line(value);
		ExplosionEffects_ReadRule(file, value, cause_name,
								  cause == RULE_DYING ? RULE_READ_DYING : RULE_READ_CAUSE, rules,
								  &rules->rule);
	}
}

/* The index of the effect that a rule names. An empty name means the rule gives nothing. */
static uint16_t ExplosionEffects_EffectIndex(const NamedCauseRules* rules, const char* name) {
	if (!name[0])
		return XWA_EXPLOSION_EFFECT_NONE;
	if (strcmp(name, "none") == 0)
		return XWA_EXPLOSION_EFFECT_HIDDEN;
	const int found = XwaExplosionEffects_Find(name);
	if (found < 0) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: there's no effect named %s; that part of the rule is ignored",
					  rules->path, rules->line, name);
		return XWA_EXPLOSION_EFFECT_NONE;
	}
	return (uint16_t)found;
}

/* Turns the effect names of a rule into effect indices. */
static void ExplosionEffects_ResolveRule(const NamedCauseRules* rules, const NamedRuleTable* named,
										 RuleTable* table) {
	table->default_effect = ExplosionEffects_EffectIndex(rules, named->default_effect);
	for (int i = 0; i < GENUS_COUNT; ++i)
		table->by_genus[i] = ExplosionEffects_EffectIndex(rules, named->by_genus[i]);
	table->by_type = calloc(named->type_count ? (size_t)named->type_count : 1, sizeof *table->by_type);
	table->by_weapon =
		calloc(named->weapon_count ? (size_t)named->weapon_count : 1, sizeof *table->by_weapon);
	for (int i = 0; table->by_type && i < named->type_count; ++i)
		table->by_type[table->type_count++] =
			(RuleEntry) { named->by_type[i].value,
						  ExplosionEffects_EffectIndex(rules, named->by_type[i].effect) };
	for (int i = 0; table->by_weapon && i < named->weapon_count; ++i)
		table->by_weapon[table->weapon_count++] =
			(RuleEntry) { named->by_weapon[i].value,
						  ExplosionEffects_EffectIndex(rules, named->by_weapon[i].effect) };
}

/* Turns a cause's rule, as read, into effect indices. */
static void ExplosionEffects_ResolveCause(const NamedCauseRules* named, CauseRules* rules) {
	rules->present = 1;
	rules->unplaced = named->unplaced;
	rules->has_shielded = named->has_shielded;
	ExplosionEffects_ResolveRule(named, &named->rule, &rules->rule);
	if (named->has_shielded)
		ExplosionEffects_ResolveRule(named, &named->shielded, &rules->shielded);
}

/* ---- loading ---- */

static void ExplosionEffects_ReadFile(const SourceFile* file, const AeronConfigNode* root) {
	static const char* const keys[] = { "effects", "rules" };
	if (!root || AeronConfigNode_Type(root) != AERON_CONFIG_MAP)
		return;
	ExplosionEffects_WarnUnknownKeys(file, root, "the file", keys, 2);
	const AeronConfigNode* effects = AeronConfigNode_MapGet(root, "effects");
	const AeronConfigNode* rules = AeronConfigNode_MapGet(root, "rules");
	if (effects && AeronConfigNode_Type(effects) != AERON_CONFIG_MAP) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: effects must be a map of names to effects", file->path,
					  ExplosionEffects_Line(effects));
	} else {
		for (size_t i = 0; effects && i < AeronConfigNode_MapCount(effects); ++i)
			ExplosionEffects_ReadEffect(file, AeronConfigNode_MapKeyAt(effects, i),
										AeronConfigNode_MapValueAt(effects, i));
	}
	if (rules)
		ExplosionEffects_ReadRules(file, rules);
}

/* How long the six-way flipbook or the volume in the mod file `path` plays at speed 1, in seconds: a
   flipbook's duration_s, or a volume's frames times its frame_seconds. 0 when the file can't be read. */
static float ExplosionEffects_ReadAssetSeconds(const char* path, int volume) {
	AeronConfigFile* file = NULL;
	AeronConfigError error;
	memset(&error, 0, sizeof error);
	if (!AeronConfigFile_LoadYamlEx(Aeron_GetVfs(), AERON_VFS_ROOT_MOD, path, &file, &error)) {
		Aeron_LogWarn(EFFECTS_LOG,
					  "explosion effects: %s can't be read, so its layers don't make explosions last longer",
					  path);
		return 0.0f;
	}
	const AeronConfigNode* root = AeronConfigFile_Root(file);
	double seconds;
	if (volume) {
		/* aeron's default frame time when the file has none (volume_effect.c) */
		seconds = (double)AeronConfigNode_Int(AeronConfigNode_MapGet(root, "frames"), 0) *
				  AeronConfigNode_Float(AeronConfigNode_MapGet(root, "frame_seconds"), 1.0 / 24.0);
	} else {
		seconds = AeronConfigNode_Float(AeronConfigNode_MapGet(root, "duration_s"), 0.0);
	}
	AeronConfigFile_Destroy(file);
	if (!(seconds > 0.0)) {
		Aeron_LogWarn(EFFECTS_LOG,
					  "explosion effects: %s has no %s, so its layers don't make explosions last longer",
					  path, volume ? "frames" : "duration_s");
		return 0.0f;
	}
	return (float)seconds;
}

static void ExplosionEffects_ReadAssetLengths(void) {
	char path[192];
	s_effects.sixway_seconds =
		calloc(s_effects.sixway_count ? (size_t)s_effects.sixway_count : 1, sizeof(float));
	s_effects.volume_seconds =
		calloc(s_effects.volume_count ? (size_t)s_effects.volume_count : 1, sizeof(float));
	for (int i = 0; s_effects.sixway_seconds && i < s_effects.sixway_count; ++i) {
		snprintf(path, sizeof path, "%s/%s_sixway.yaml", XWA_EXPLOSION_EFFECTS_FLIPBOOK_DIR,
				 s_effects.sixways[i]);
		s_effects.sixway_seconds[i] = ExplosionEffects_ReadAssetSeconds(path, 0);
	}
	for (int i = 0; s_effects.volume_seconds && i < s_effects.volume_count; ++i) {
		snprintf(path, sizeof path, "%s/%s.yaml", XWA_EXPLOSION_EFFECTS_VOLUME_DIR, s_effects.volumes[i]);
		s_effects.volume_seconds[i] = ExplosionEffects_ReadAssetSeconds(path, 1);
	}
}

void XwaExplosionEffects_LoadMission(void) {
	free(s_effects.image_counts);
	s_effects.image_counts =
		calloc(s_effects.image_group_count ? (size_t)s_effects.image_group_count : 1, sizeof(int));
	for (int i = 0; s_effects.image_counts && i < s_effects.image_group_count; ++i) {
		/* the group's images, as SpriteResource_LoadGroup would find them, without loading it: the atlas of
		   the mod or of the mission's art, or else the original group's images in the catalog */
		const int group = s_effects.image_groups[i];
		const XwaGeometryAtlas* atlas = XwaFrontendGeometry_FindGroup(group);
		int images = 0;
		if (atlas != NULL) {
			images = atlas->frame_count;
		} else {
			for (int k = 0; k < SPRITE_RESOURCE_MAX_CATALOG; ++k)
				if (g_spriteCatalog[k].groupId == (uint16_t)group)
					images += g_spriteCatalog[k].spriteCount;
		}
		s_effects.image_counts[i] = images;
	}
}

static void ExplosionEffects_FreeRules(CauseRules* rules) {
	free(rules->rule.by_type);
	free(rules->rule.by_weapon);
	free(rules->shielded.by_type);
	free(rules->shielded.by_weapon);
}

static void ExplosionEffects_FreeNamedRules(NamedCauseRules* rules) {
	ExplosionEffects_FreeNamedTable(&rules->rule);
	ExplosionEffects_FreeNamedTable(&rules->shielded);
}

void XwaExplosionEffects_Shutdown(void) {
	for (int c = 0; c < RULE_COUNT; ++c) {
		ExplosionEffects_FreeRules(&s_effects.causes[c]);
		ExplosionEffects_FreeRules(&s_effects.stock_causes[c]);
		ExplosionEffects_FreeNamedRules(&s_namedRules[c]);
		ExplosionEffects_FreeNamedRules(&s_stockNamedRules[c]);
	}
	free(s_effects.effects);
	free(s_effects.variants);
	free(s_effects.layers);
	free(s_effects.image_groups);
	free(s_effects.dying_entries);
	free(s_effects.sixways);
	free(s_effects.volumes);
	free(s_effects.sixway_seconds);
	free(s_effects.volume_seconds);
	free(s_effects.image_counts);
	memset(&s_effects, 0, sizeof s_effects);
	memset(s_namedRules, 0, sizeof s_namedRules);
	memset(s_stockNamedRules, 0, sizeof s_stockNamedRules);
	XwaExplosionEffects_ClearModelSettings();
}

void XwaExplosionEffects_Init(void) {
	XwaExplosionEffects_Shutdown();
	AeronConfigFile* stock = NULL;
	AeronConfigError error;
	memset(&error, 0, sizeof error);
	if (AeronConfigFile_LoadYamlEx(Aeron_GetVfs(), AERON_VFS_ROOT_RESOURCE, XWA_EXPLOSION_EFFECTS_STOCK_PATH,
								   &stock, &error)) {
		const SourceFile file = { "resources/" XWA_EXPLOSION_EFFECTS_STOCK_PATH, 1 };
		ExplosionEffects_ReadFile(&file, AeronConfigFile_Root(stock));
		AeronConfigFile_Destroy(stock);
	} else if (error.code != AERON_CONFIG_ERROR_NOT_FOUND) {
		Aeron_LogError(
			EFFECTS_LOG,
			"OpenXWA's file resources/%s can't be read (line %d: %s), so there are no stock effects",
			XWA_EXPLOSION_EFFECTS_STOCK_PATH, error.line, error.message);
	}
	AeronConfigFile* mod = NULL;
	if (XwaModFiles_Load(XWA_EXPLOSION_EFFECTS_MOD_PATH, 1, &mod) == XWA_MOD_FILE_LOADED) {
		const SourceFile file = { XWA_EXPLOSION_EFFECTS_MOD_PATH, 0 };
		ExplosionEffects_ReadFile(&file, AeronConfigFile_Root(mod));
		AeronConfigFile_Destroy(mod);
	}
	/* The rules name effects of both files, so they're resolved once both are read. A cause uses the mod's
	   rule when there's one, and the stock rule when the mod's gives no effect. */
	int rule_count = 0;
	for (int c = 0; c < RULE_COUNT; ++c) {
		const int has_mod = s_namedRules[c].present, has_stock = s_stockNamedRules[c].present;
		if (has_mod || has_stock)
			ExplosionEffects_ResolveCause(has_mod ? &s_namedRules[c] : &s_stockNamedRules[c],
										  &s_effects.causes[c]);
		if (has_mod && has_stock)
			ExplosionEffects_ResolveCause(&s_stockNamedRules[c], &s_effects.stock_causes[c]);
		rule_count += has_mod || has_stock;
	}
	for (int c = 0; c < RULE_COUNT; ++c) {
		ExplosionEffects_FreeNamedRules(&s_namedRules[c]);
		ExplosionEffects_FreeNamedRules(&s_stockNamedRules[c]);
	}
	/* The effects that the causes' rules give explosions never end if they only loop. Each one is checked
	   once. */
	uint8_t* checked = calloc(s_effects.effect_count ? (size_t)s_effects.effect_count : 1, 1);
	for (int c = 0; c < XWA_EXPLOSION_CAUSE_COUNT && checked; ++c) {
		ExplosionEffects_CheckEndless(&s_effects.causes[c].rule, checked);
		ExplosionEffects_CheckEndless(&s_effects.causes[c].shielded, checked);
		ExplosionEffects_CheckEndless(&s_effects.stock_causes[c].rule, checked);
		ExplosionEffects_CheckEndless(&s_effects.stock_causes[c].shielded, checked);
	}
	free(checked);
	/* the effects that the while_dying entries start; an effect that a mod replaced keeps its entries in the
	   list, unused */
	for (int i = 0; i < s_effects.dying_entry_count; ++i) {
		XwaEffectDyingEntry* entry = &s_effects.dying_entries[i];
		const int found = XwaExplosionEffects_Find(entry->effect_name);
		entry->effect = found >= 0 ? (uint16_t)found : XWA_EXPLOSION_EFFECT_NONE;
		if (found < 0 && strcmp(entry->effect_name, "none") != 0)
			Aeron_LogWarn(EFFECTS_LOG, "%s:%d: there's no effect named %s; that while_dying entry is ignored",
						  entry->path, entry->line, entry->effect_name);
	}
	ExplosionEffects_ReadAssetLengths();
	if (s_effects.effect_count || rule_count)
		Aeron_LogInfo(
			EFFECTS_LOG,
			"explosion effects: %d effects, rules for %d causes, %d six-way flipbooks, %d volumes, %d "
			"image groups",
			s_effects.effect_count, rule_count, s_effects.sixway_count, s_effects.volume_count,
			s_effects.image_group_count);
}

/* ---- lookups ---- */

int XwaExplosionEffects_Count(void) { return s_effects.effect_count; }

const XwaExplosionEffect* XwaExplosionEffects_Effect(int index) {
	return index >= 0 && index < s_effects.effect_count ? &s_effects.effects[index] : NULL;
}

const XwaEffectVariant* XwaExplosionEffects_Variant(int index) {
	return index >= 0 && index < s_effects.variant_count ? &s_effects.variants[index] : NULL;
}

const XwaEffectLayer* XwaExplosionEffects_Layer(int index) {
	return index >= 0 && index < s_effects.layer_count ? &s_effects.layers[index] : NULL;
}

const XwaEffectDyingEntry* XwaExplosionEffects_DyingEntry(int index) {
	return index >= 0 && index < s_effects.dying_entry_count ? &s_effects.dying_entries[index] : NULL;
}

const XwaEffectVariant* XwaExplosionEffects_EffectVariant(int effect_index, int variant) {
	const XwaExplosionEffect* effect = XwaExplosionEffects_Effect(effect_index);
	return effect && variant >= 0 && variant < effect->variant_count
			   ? &s_effects.variants[effect->first_variant + variant]
			   : NULL;
}

int XwaExplosionEffects_Find(const char* name) {
	for (int i = 0; name && i < s_effects.effect_count; ++i)
		if (strcmp(s_effects.effects[i].name, name) == 0)
			return i;
	return -1;
}

int XwaExplosionEffects_ImageGroupCount(void) { return s_effects.image_group_count; }

int XwaExplosionEffects_ImageGroupAt(int index) {
	return index >= 0 && index < s_effects.image_group_count ? s_effects.image_groups[index] : 0;
}

int XwaExplosionEffects_SixwayCount(void) { return s_effects.sixway_count; }

const char* XwaExplosionEffects_SixwayAt(int index) {
	return index >= 0 && index < s_effects.sixway_count ? s_effects.sixways[index] : "";
}

int XwaExplosionEffects_VolumeCount(void) { return s_effects.volume_count; }

const char* XwaExplosionEffects_VolumeAt(int index) {
	return index >= 0 && index < s_effects.volume_count ? s_effects.volumes[index] : "";
}

/* ---- picking an effect ---- */

/* The effect that a rule table gives: the weapon's entry first, then the object type's, then the genus's,
   then the default. `rule_entry` is set to the entry that gave it. */
static uint16_t ExplosionEffects_TableEffect(const RuleTable* table, int source_type, int weapon_type,
											 uint8_t* rule_entry) {
	*rule_entry = XWA_EXPLOSION_RULE_WEAPON;
	for (int i = 0; weapon_type > 0 && i < table->weapon_count; ++i)
		if (table->by_weapon[i].value == weapon_type &&
			table->by_weapon[i].effect != XWA_EXPLOSION_EFFECT_NONE)
			return table->by_weapon[i].effect;
	*rule_entry = XWA_EXPLOSION_RULE_TYPE;
	for (int i = 0; source_type > 0 && i < table->type_count; ++i)
		if (table->by_type[i].value == source_type && table->by_type[i].effect != XWA_EXPLOSION_EFFECT_NONE)
			return table->by_type[i].effect;
	*rule_entry = XWA_EXPLOSION_RULE_GENUS;
	if (source_type > 0 && source_type < OBJ_Count) {
		const int genus = g_objectTypes[source_type].genusId;
		if (genus >= 0 && genus < GENUS_COUNT && table->by_genus[genus] != XWA_EXPLOSION_EFFECT_NONE)
			return table->by_genus[genus];
	}
	*rule_entry = table->default_effect != XWA_EXPLOSION_EFFECT_NONE ? XWA_EXPLOSION_RULE_DEFAULT
																	 : XWA_EXPLOSION_RULE_NONE;
	return table->default_effect;
}

/* The effect that a cause's rule gives the explosion of `record`: the `shielded` part first for a hit on
   shields. Sets the pick's effect, rule entry and `unplaced`. */
static void ExplosionEffects_RuleEffect(const CauseRules* rules, const XwaExplosionRecord* record,
										XwaExplosionPick* pick) {
	pick->unplaced = rules->unplaced;
	pick->effect = XWA_EXPLOSION_EFFECT_NONE;
	if (rules->has_shielded && (record->flags & XWA_EXPLOSION_RECORD_SHIELDED)) {
		pick->effect = ExplosionEffects_TableEffect(&rules->shielded, record->source_type,
													record->weapon_type, &pick->rule_entry);
		if (pick->effect != XWA_EXPLOSION_EFFECT_NONE)
			pick->rule_entry |= XWA_EXPLOSION_RULE_SHIELDED;
	}
	if (pick->effect == XWA_EXPLOSION_EFFECT_NONE)
		pick->effect = ExplosionEffects_TableEffect(&rules->rule, record->source_type, record->weapon_type,
													&pick->rule_entry);
}

int XwaExplosionEffects_Reload(char* error, size_t error_size) {
	if (!XwaModFiles_Check(XWA_EXPLOSION_EFFECTS_MOD_PATH, 1, error, error_size))
		return 0;
	XwaExplosionEffects_Init();
	XwaExplosionEffects_LoadMission();
	/* model rules point to effects by index, so resolve them again */
	XwaModelSettings_ReadGroupAgain("effects");
	XwaEffectRecords_PickAllEffects();
	return 1;
}

/* ---- the `effects` group of the model settings files ---- */

/* A model's own effects: a rule for each cause it names, and for `dying` at RULE_DYING. */
typedef struct ModelEffects {
	CauseRules rules[RULE_COUNT]; /* `present` where the model has an entry */
	float scale;                  /* 0 without one */
} ModelEffects;

static ModelEffects* s_modelEffects[OBJ_Count];

static void ExplosionEffects_FreeModel(ModelEffects* model) {
	if (!model)
		return;
	for (int r = 0; r < RULE_COUNT; ++r)
		ExplosionEffects_FreeRules(&model->rules[r]);
	free(model);
}

void XwaExplosionEffects_ClearModelSettings(void) {
	for (int i = 0; i < OBJ_Count; ++i) {
		ExplosionEffects_FreeModel(s_modelEffects[i]);
		s_modelEffects[i] = NULL;
	}
}

void XwaExplosionEffects_ReadModelSettings(unsigned int objectType, const char* path,
										   const struct AeronConfigNode* group) {
	if (objectType >= OBJ_Count || group == NULL)
		return;
	if (AeronConfigNode_Type(group) != AERON_CONFIG_MAP) {
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: effects isn't a map. It is ignored", path,
					  ExplosionEffects_Line(group));
		return;
	}
	ModelEffects* model = calloc(1, sizeof *model);
	uint8_t* checked = calloc(s_effects.effect_count ? (size_t)s_effects.effect_count : 1, 1);
	if (!model || !checked) {
		free(model);
		free(checked);
		return;
	}
	/* the model files use the mod's names */
	const SourceFile file = { path, 0 };
	for (size_t i = 0; i < AeronConfigNode_MapCount(group); ++i) {
		const char* key = AeronConfigNode_MapKeyAt(group, i);
		const AeronConfigNode* value = AeronConfigNode_MapValueAt(group, i);
		if (strcmp(key, "scale") == 0) {
			XwaEffectRange scale;
			if (ExplosionEffects_ReadRangeFrom(&file, value, "effects.scale", 1e-3f, &scale))
				model->scale = scale.low;
			continue;
		}
		int rule = strcmp(key, "dying") == 0 ? RULE_DYING : -1;
		for (int c = 1; c < XWA_EXPLOSION_CAUSE_COUNT && rule < 0; ++c)
			if (strcmp(XwaExplosionCause_Name(c), key) == 0)
				rule = c;
		if (rule < 0) {
			Aeron_LogWarn(EFFECTS_LOG, "%s:%d: effects.%s isn't a cause, dying or scale. It is ignored", path,
						  ExplosionEffects_Line(value), key);
			continue;
		}
		/* read as a rule, and resolved at once: the effect files are read by now */
		NamedCauseRules named;
		memset(&named, 0, sizeof named);
		named.present = 1;
		snprintf(named.path, sizeof named.path, "%s", path);
		named.line = ExplosionEffects_Line(value);
		ExplosionEffects_ReadRule(&file, value, key,
								  rule == RULE_DYING ? RULE_READ_MODEL_DYING : RULE_READ_MODEL, &named,
								  &named.rule);
		ExplosionEffects_FreeRules(&model->rules[rule]);
		ExplosionEffects_ResolveCause(&named, &model->rules[rule]);
		ExplosionEffects_FreeNamedRules(&named);
		if (rule != RULE_DYING) {
			ExplosionEffects_CheckEndless(&model->rules[rule].rule, checked);
			ExplosionEffects_CheckEndless(&model->rules[rule].shielded, checked);
		}
	}
	free(checked);
	ExplosionEffects_FreeModel(s_modelEffects[objectType]);
	s_modelEffects[objectType] = model;
}

/* The effects of the model that object type `type` loads, or NULL. */
static const ModelEffects* ExplosionEffects_ModelOf(int type) {
	if (type <= 0 || type >= OBJ_Count)
		return NULL;
	XwaModelSettings_Ensure((unsigned int)type);
	return s_modelEffects[type];
}

/* ---- picking an effect, from the model and the rules ---- */

/* Picks the effect of rule `rule` (a cause, or RULE_DYING) for `record`: the model's own rule first, then the
   mod's rule, then the stock rule, each when the one before gives no effect. Sets the pick's effect, rule
   entry, `unplaced` and scale. `unplaced` (the rule's `draw_dropped`) always comes from the mod's or the stock
   rule. */
static void ExplosionEffects_PickFromRules(int rule, const XwaExplosionRecord* record,
										   XwaExplosionPick* pick) {
	const ModelEffects* model = ExplosionEffects_ModelOf(record->source_type);
	if (model && model->scale > 0.0f)
		pick->scale = model->scale;
	if (model && model->rules[rule].present) {
		ExplosionEffects_RuleEffect(&model->rules[rule], record, pick);
		pick->unplaced = s_effects.causes[rule].present ? s_effects.causes[rule].unplaced : 1;
		if (pick->effect != XWA_EXPLOSION_EFFECT_NONE) {
			pick->rule_entry |= XWA_EXPLOSION_RULE_MODEL;
			return;
		}
	}
	if (!s_effects.causes[rule].present)
		return;
	ExplosionEffects_RuleEffect(&s_effects.causes[rule], record, pick);
	if (pick->effect == XWA_EXPLOSION_EFFECT_NONE && s_effects.stock_causes[rule].present)
		ExplosionEffects_RuleEffect(&s_effects.stock_causes[rule], record, pick);
}

uint16_t XwaExplosionEffects_PickVariant(int effect_index, uint32_t explosion_id, uint32_t start_tick) {
	const XwaExplosionEffect* effect = XwaExplosionEffects_Effect(effect_index);
	if (!effect || effect->variant_count <= 1)
		return 0;
	/* each variant is as likely as its share of the total weight */
	const XwaEffectVariant* variants = &s_effects.variants[effect->first_variant];
	float total = 0.0f;
	for (int i = 0; i < effect->variant_count; ++i)
		total += variants[i].weight;
	float remaining =
		XwaEffectHash_Fraction(XwaEffectHash(explosion_id, start_tick, 0, 0, XWA_EFFECT_KEY_VARIANT)) * total;
	int variant = 0;
	while (variant + 1 < effect->variant_count && remaining >= variants[variant].weight) {
		remaining -= variants[variant].weight;
		++variant;
	}
	return (uint16_t)variant;
}

XwaExplosionPick XwaExplosionEffects_Pick(const XwaExplosionRecord* record, uint32_t explosion_id) {
	XwaExplosionPick pick = { XWA_EXPLOSION_EFFECT_NONE, 0, 1, XWA_EXPLOSION_RULE_NONE, 1.0f };
	if (!record || record->cause >= XWA_EXPLOSION_CAUSE_COUNT)
		return pick;
	ExplosionEffects_PickFromRules(record->cause, record, &pick);
	pick.variant = XwaExplosionEffects_PickVariant(pick.effect, explosion_id, record->start_tick);
	return pick;
}

XwaExplosionPick XwaExplosionEffects_PickDying(int object_type, uint32_t slot, uint32_t start_tick) {
	XwaExplosionPick pick = { XWA_EXPLOSION_EFFECT_NONE, 0, 1, XWA_EXPLOSION_RULE_NONE, 1.0f };
	XwaExplosionRecord record;
	memset(&record, 0, sizeof record);
	record.source_type = (uint16_t)object_type;
	record.start_tick = start_tick;
	ExplosionEffects_PickFromRules(RULE_DYING, &record, &pick);
	pick.variant = XwaExplosionEffects_PickVariant(pick.effect, slot, start_tick);
	return pick;
}

/* ---- how long an effect plays ---- */

static float ExplosionEffects_RandomValue(uint32_t explosion_id, uint32_t start_tick, uint32_t layer,
										  uint32_t copy, const XwaEffectRange* range, uint32_t key,
										  int log_scale) {
	const float fraction =
		range->high > range->low
			? XwaEffectHash_Fraction(XwaEffectHash(explosion_id, start_tick, layer, copy, key))
			: 0.0f;
	return XwaEffectRange_Value(range, fraction, log_scale);
}

int XwaExplosionEffects_CopyCount(const XwaExplosionRecord* record, uint32_t explosion_id, int layer_index) {
	const XwaEffectLayer* layer = XwaExplosionEffects_Layer(layer_index);
	if (!layer || !record)
		return 0;
	int count = 0;
	if (layer->count_per_mesh >= 0) {
		/* the meshes of that type in the source's model */
		const int meshes = record->source_type > 0 && record->source_type < OBJ_Count
							   ? ModelMesh_GetObjectTypeMeshCount(record->source_type)
							   : 0;
		for (int m = 0; m < meshes; ++m)
			count += (int)ModelMesh_GetObjectTypeMeshType(record->source_type, m) == layer->count_per_mesh;
	} else {
		/* a whole number from low to high, each as likely */
		const int low = (int)layer->count.low, high = (int)layer->count.high;
		count = low;
		if (high > low)
			count += (int)(XwaEffectHash_Fraction(XwaEffectHash(explosion_id, record->start_tick,
																(uint32_t)layer_index, 0xffffffffu,
																XWA_EFFECT_KEY_COUNT)) *
						   (float)(high - low + 1));
		count = count > high ? high : count;
	}
	return count < 0 ? 0 : count > XWA_EFFECT_MAX_LAYER_COPIES ? XWA_EFFECT_MAX_LAYER_COPIES : count;
}

float XwaExplosionEffects_SourceLength(const XwaEffectLength* length, const XwaExplosionRecord* record) {
	float metres = (float)record->source_length * AERON_OPT_METERS_PER_UNIT;
	if (length->shared && record->count > 1)
		metres /= (float)record->count;
	return metres;
}

float XwaExplosionEffects_Scale(const XwaExplosionRecord* record) {
	return record && record->scale > 0.0f ? record->scale : 1.0f;
}

void XwaExplosionEffects_CopyTiming(const XwaExplosionRecord* record, uint32_t explosion_id, int layer_index,
									uint32_t copy_index, XwaEffectCopyTiming* out) {
	const XwaEffectLayer* layer = XwaExplosionEffects_Layer(layer_index);
	memset(out, 0, sizeof *out);
	if (!layer)
		return;
	const uint32_t l = (uint32_t)layer_index, c = copy_index, start_tick = record->start_tick;
	float size = ExplosionEffects_RandomValue(explosion_id, start_tick, l, c, &layer->size.value,
											  XWA_EFFECT_KEY_SIZE, 1);
	if (layer->size.of_source) {
		size *= XwaExplosionEffects_SourceLength(&layer->size, record);
		if (layer->size.min_m > 0.0f)
			size = fmaxf(size, layer->size.min_m);
		if (layer->size.max_m > 0.0f)
			size = fminf(size, layer->size.max_m);
	}
	size *= XwaExplosionEffects_Scale(record);
	out->size_m = size;
	out->delay_s = ExplosionEffects_RandomValue(explosion_id, start_tick, l, c, &layer->delay_ms,
												XWA_EFFECT_KEY_DELAY, 0) *
				   0.001f;
	out->play_speed =
		ExplosionEffects_RandomValue(explosion_id, start_tick, l, c, &layer->speed, XWA_EFFECT_KEY_SPEED, 1);
	if (layer->speed_reference_m > 0.0f && size > 0.0f)
		out->play_speed *= powf(size / layer->speed_reference_m, -layer->speed_follows_size);
	out->start_s = ExplosionEffects_RandomValue(explosion_id, start_tick, l, c, &layer->start_ms,
												XWA_EFFECT_KEY_START, 0) *
				   0.001f;
	if (layer->has_duration)
		out->duration_s = ExplosionEffects_RandomValue(explosion_id, start_tick, l, c, &layer->duration_ms,
													   XWA_EFFECT_KEY_DURATION, 1) *
						  0.001f;
	if (layer->has_frames_per_s)
		out->frames_per_s = ExplosionEffects_RandomValue(explosion_id, start_tick, l, c, &layer->frames_per_s,
														 XWA_EFFECT_KEY_FRAMES_PER_S, 1);
}

/* The index of `name` in a list of names, or -1. */
static int ExplosionEffects_NameIndex(char (*list)[XWA_EFFECT_NAME_MAX], int count, const char* name) {
	for (int i = 0; i < count; ++i)
		if (strcmp(list[i], name) == 0)
			return i;
	return -1;
}

/* When a copy of `layer` stops playing, in seconds from the explosion's start, or -1 when it loops and so
   never ends. */
static double ExplosionEffects_CopyEnd(const XwaEffectLayer* layer, const XwaEffectCopyTiming* timing) {
	double length = 0.0;
	int index;
	switch (layer->kind) {
		case XWA_EFFECT_LAYER_SIXWAY:
		case XWA_EFFECT_LAYER_VOLUME:
			if (layer->kind == XWA_EFFECT_LAYER_SIXWAY) {
				if (layer->loop)
					return -1.0;
				index = ExplosionEffects_NameIndex(s_effects.sixways, s_effects.sixway_count, layer->asset);
				length = index >= 0 && s_effects.sixway_seconds ? s_effects.sixway_seconds[index] : 0.0;
			} else {
				index = ExplosionEffects_NameIndex(s_effects.volumes, s_effects.volume_count, layer->asset);
				length = index >= 0 && s_effects.volume_seconds ? s_effects.volume_seconds[index] : 0.0;
			}
			if (!(timing->play_speed > 0.0f))
				return -1.0;
			return timing->delay_s + fmax(length - timing->start_s, 0.0) / timing->play_speed;
		case XWA_EFFECT_LAYER_SPRITE:
			if (timing->duration_s > 0.0f)
				return timing->delay_s + timing->duration_s;
			if (layer->loop)
				return -1.0;
			if (!(timing->frames_per_s > 0.0f) || !(timing->play_speed > 0.0f))
				return timing->delay_s;
			/* each image once */
			for (index = 0; index < s_effects.image_group_count; ++index)
				if (s_effects.image_groups[index] == layer->image_group)
					break;
			length = index < s_effects.image_group_count && s_effects.image_counts
						 ? (double)s_effects.image_counts[index]
						 : 0.0;
			return timing->delay_s + length / (timing->frames_per_s * timing->play_speed);
		default:
			return timing->delay_s + timing->duration_s;
	}
}

uint32_t XwaExplosionEffects_LifetimeTicks(const XwaExplosionRecord* record, uint32_t explosion_id) {
	const XwaExplosionEffect* effect = record ? XwaExplosionEffects_Effect(record->effect) : NULL;
	const XwaEffectVariant* variant =
		effect && record->variant < effect->variant_count
			? XwaExplosionEffects_Variant(effect->first_variant + record->variant)
			: NULL;
	if (!variant || effect->lifetime_images)
		return 0;
	double seconds = 0.0;
	if (effect->has_lifetime) {
		seconds = ExplosionEffects_RandomValue(explosion_id, record->start_tick, 0xffffu, 0,
											   &effect->lifetime_ms, XWA_EFFECT_KEY_LIFETIME, 1) *
				  0.001;
	} else {
		for (int k = variant->first_layer; k < variant->first_layer + variant->layer_count; ++k) {
			const int copies = XwaExplosionEffects_CopyCount(record, explosion_id, k);
			for (int c = 0; c < copies; ++c) {
				XwaEffectCopyTiming timing;
				XwaExplosionEffects_CopyTiming(record, explosion_id, k, (uint32_t)c, &timing);
				seconds = fmax(seconds, ExplosionEffects_CopyEnd(&s_effects.layers[k], &timing));
			}
		}
	}
	/* to the next tick: the game ends the explosion on the first step after its lifetime */
	const double ticks = ceil(seconds / 0.004 - 1e-6);
	if (!(ticks >= 1.0))
		return 0;
	return ticks >= 2147483647.0 ? 2147483647u : (uint32_t)ticks;
}

/* ---- random values ---- */

/* A 32-bit integer hash finaliser (Chris Wellons' "lowbias32"). */
static uint32_t ExplosionEffects_Mix(uint32_t x) {
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

uint32_t XwaEffectHash(uint32_t explosion_id, uint32_t start_tick, uint32_t layer, uint32_t copy,
					   uint32_t key) {
	uint32_t h = ExplosionEffects_Mix(explosion_id * 0x9e3779b9u + 0x632be5abu);
	h = ExplosionEffects_Mix(h ^ start_tick * 0x85ebca6bu);
	h = ExplosionEffects_Mix(h ^ layer * 0xc2b2ae35u);
	h = ExplosionEffects_Mix(h ^ copy * 0x27d4eb2fu);
	return ExplosionEffects_Mix(h ^ key * 0x165667b1u);
}

uint32_t XwaEffectHash_WorldPoint(const int32_t world[3]) {
	const uint32_t h =
		ExplosionEffects_Mix(ExplosionEffects_Mix((uint32_t)world[0]) ^ (uint32_t)world[1] * 0x9e3779b9u);
	return ExplosionEffects_Mix(h ^ (uint32_t)world[2] * 0x85ebca6bu);
}

float XwaEffectHash_Fraction(uint32_t hash) { return (float)(hash >> 8) * (1.0f / 16777216.0f); }

float XwaEffectRange_Value(const XwaEffectRange* range, float fraction, int log_scale) {
	if (!range)
		return 0.0f;
	if (range->high <= range->low)
		return range->low;
	if (log_scale && range->low > 0.0f)
		return range->low * powf(range->high / range->low, fraction);
	return range->low + (range->high - range->low) * fraction;
}
