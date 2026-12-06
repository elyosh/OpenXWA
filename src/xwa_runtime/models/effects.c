#include "xwa_runtime/models/effects.h"

#include "xwa_runtime/models/effect_keys.h"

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
#include "xwa_runtime/models/flight_config.h"
#include "xwa_runtime/models/mod_files.h"
#include "xwa_runtime/models/model_settings.h"
#include "xwa_runtime/models/names.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Modern port module; no original counterpart. */

#define EFFECTS_LOG "xwa.models"
#define GENUS_COUNT 22
/* The rules: one for each cause, then the rules of the states, `dying` and `chaff`. */
#define RULE_DYING XWA_EFFECT_CAUSE_COUNT
#define RULE_CHAFF (XWA_EFFECT_CAUSE_COUNT + 1)
#define RULE_COUNT (XWA_EFFECT_CAUSE_COUNT + 2)

/* Returns the rule of the state named `name` (`dying` or `chaff`), or -1. The chaff objects' cause is also
   named "chaff", but this returns the state's rule. */
static int Effects_StateRule(const char* name) {
	return strcmp(name, "dying") == 0 ? RULE_DYING : strcmp(name, "chaff") == 0 ? RULE_CHAFF : -1;
}

/* ---- rules, once the effects are known ---- */

/* A rule's entry for one object type or weapon type. Effects are indices, XWA_EFFECT_HIDDEN for
 * `none`, or XWA_EFFECT_NONE where the rule gives nothing. */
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
	const AeronConfigNode* node; /* where the effect's name is, for messages */
} NamedEntry;

typedef struct NamedRuleTable {
	char default_effect[XWA_EFFECT_NAME_MAX];
	char by_genus[GENUS_COUNT][XWA_EFFECT_NAME_MAX];
	/* where each effect's name is, for messages */
	const AeronConfigNode* default_node;
	const AeronConfigNode* genus_nodes[GENUS_COUNT];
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
	XwaEffect* effects;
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
	char (*sixways)[XWA_EFFECT_NAME_MAX];
	int sixway_count, sixway_capacity;
	char (*volumes)[XWA_EFFECT_NAME_MAX];
	int volume_count, volume_capacity;
	/* 1 for each six-way flipbook and volume that an effect uses, in list order (Effects_MarkUsed) */
	uint8_t* sixway_used;
	uint8_t* volume_used;
	/* the emitters: the named ones of both files, then the layers' own */
	XwaEffectEmitter* emitters;
	int emitter_count, emitter_capacity;
	/* the lights of the `lights` sections of both files */
	struct {
		char name[XWA_EFFECT_NAME_MAX];
		XwaEffectLightDefinition definition;
		/* where it was written, for messages */
		const char* path;
		int line;
		const AeronConfigNode* node;
	}* lights;
	int light_count, light_capacity;
	/* The flat flipbooks of the flat flipbook layers, of the volume layers without a fallback, and of the
	   emitters' looks. Each has its kind (XwaEffectFlatKind), its image group or name, and whether an effect
	   uses it (Effects_MarkUsed). `images` is an image group's picture count in the current mission
	   (XwaEffects_LoadMission). `seconds` is how long a flat flipbook file in use plays at speed 1. Both
	   are 0 when unknown. */
	struct {
		uint8_t kind, used;
		int group;
		char name[XWA_EFFECT_NAME_MAX];
		int images;
		float seconds;
	}* flats;
	int flat_count, flat_capacity;
	/* While the files are read: the particles layers with `emitter` keys of their own, which are read once
	   both files are, on top of the emitter that has the layer's name then. */
	struct {
		int layer;
		const AeronConfigNode* keys;
		const char* path;
	}* own_emitters;
	int own_emitter_count, own_emitter_capacity;
	/* How long each six-way flipbook and volume plays at speed 1, in seconds, in the order of `sixways` and
	   `volumes`. 0 when it isn't known. */
	float* sixway_seconds;
	float* volume_seconds;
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

static int Effects_Reserve(void** data, int* capacity, int count, size_t size) {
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
static void Effects_AddName(char (**list)[XWA_EFFECT_NAME_MAX], int* count, int* capacity, const char* name) {
	for (int i = 0; i < *count; ++i)
		if (strcmp((*list)[i], name) == 0)
			return;
	if (!Effects_Reserve((void**)list, capacity, *count + 1, sizeof **list))
		return;
	snprintf((*list)[*count], XWA_EFFECT_NAME_MAX, "%s", name);
	++*count;
}

/* Finds `name` in a list of names and returns its index, or -1. */
static int Effects_NameIndex(char (*list)[XWA_EFFECT_NAME_MAX], int count, const char* name) {
	for (int i = 0; i < count; ++i)
		if (strcmp(list[i], name) == 0)
			return i;
	return -1;
}

/* Finds image group `group` (XWA_EFFECT_FLAT_GROUP) or the flat flipbook named `name` in the list, and
   returns its index, or -1. */
static int Effects_FindFlat(XwaEffectFlatKind kind, int group, const char* name) {
	if (kind != XWA_EFFECT_FLAT_GROUP)
		group = 0;
	for (int i = 0; i < s_effects.flat_count; ++i)
		if (s_effects.flats[i].kind == kind && s_effects.flats[i].group == group &&
			(kind == XWA_EFFECT_FLAT_GROUP || strcmp(s_effects.flats[i].name, name) == 0))
			return i;
	return -1;
}

/* Adds image group `group` (XWA_EFFECT_FLAT_GROUP) or the flat flipbook named `name` to the list, unless
   it's already there. Returns its index, or -1 when out of memory. */
static int Effects_AddFlat(XwaEffectFlatKind kind, int group, const char* name) {
	if (kind != XWA_EFFECT_FLAT_GROUP)
		group = 0;
	const int listed = Effects_FindFlat(kind, group, name);
	if (listed >= 0)
		return listed;
	if (!Effects_Reserve((void**)&s_effects.flats, &s_effects.flat_capacity, s_effects.flat_count + 1,
						 sizeof *s_effects.flats))
		return -1;
	memset(&s_effects.flats[s_effects.flat_count], 0, sizeof s_effects.flats[0]);
	s_effects.flats[s_effects.flat_count].kind = (uint8_t)kind;
	s_effects.flats[s_effects.flat_count].group = group;
	snprintf(s_effects.flats[s_effects.flat_count].name, XWA_EFFECT_NAME_MAX, "%s",
			 kind == XWA_EFFECT_FLAT_GROUP ? "" : name);
	return s_effects.flat_count++;
}

/* ---- values ---- */

static int Effects_Line(const AeronConfigNode* node) { return node ? AeronConfigNode_Line(node) : 0; }

/* ---- problems ----
 * Each problem is logged as "path:line: message", and given to the sink with the node it's about, so that the
 * effect editor can show it next to that node. */

static XwaEffectsProblemSink s_problemSink;
static void* s_problemUser;
static int s_problemCount;
/* set while a rebuild logs nothing: its problems only go to the sink */
static int s_quiet;

void XwaEffects_SetProblemSink(XwaEffectsProblemSink sink, void* user) {
	s_problemSink = sink;
	s_problemUser = user;
}

static void Effects_WarnV(const char* path, int line, const AeronConfigNode* node, const char* format,
						  va_list args) {
	char message[1536];
	vsnprintf(message, sizeof message, format, args);
	if (s_quiet)
		;
	else if (path)
		Aeron_LogWarn(EFFECTS_LOG, "%s:%d: %s", path, line, message);
	else
		Aeron_LogWarn(EFFECTS_LOG, "%s", message);
	++s_problemCount;
	if (s_problemSink)
		s_problemSink(s_problemUser, node, message);
}

/* Reports a problem about `node` in `file`, at the node's line. */
static void Effects_Warn(const SourceFile* file, const AeronConfigNode* node, const char* format, ...) {
	va_list args;
	va_start(args, format);
	Effects_WarnV(file->path, Effects_Line(node), node, format, args);
	va_end(args);
}

/* Reports a problem found after reading, at `line` of `path`, or at no place in a file when `path` is
   NULL. `node` is the node it's about, or NULL. */
static void Effects_WarnAt(const char* path, int line, const AeronConfigNode* node, const char* format, ...) {
	va_list args;
	va_start(args, format);
	Effects_WarnV(path, line, node, format, args);
	va_end(args);
}

static int Effects_IsNumber(const AeronConfigNode* node) {
	const AeronConfigNodeType type = AeronConfigNode_Type(node);
	return (type == AERON_CONFIG_INT || type == AERON_CONFIG_FLOAT) &&
		   isfinite(AeronConfigNode_Float(node, NAN));
}

static int Effects_IsName(const AeronConfigNode* node, const char* text) {
	const char* s =
		AeronConfigNode_Type(node) == AERON_CONFIG_STRING ? AeronConfigNode_String(node, NULL) : NULL;
	return s && strcmp(s, text) == 0;
}

/* Reads a number, or a range [low, high]. */
static int Effects_ReadRange(const SourceFile* file, const AeronConfigNode* node, const char* key,
							 XwaEffectRange* out) {
	if (Effects_IsNumber(node)) {
		out->low = out->high = (float)AeronConfigNode_Float(node, 0.0);
		return 1;
	}
	if (AeronConfigNode_Type(node) == AERON_CONFIG_SEQUENCE && AeronConfigNode_SequenceCount(node) == 2 &&
		Effects_IsNumber(AeronConfigNode_SequenceGet(node, 0)) &&
		Effects_IsNumber(AeronConfigNode_SequenceGet(node, 1))) {
		out->low = (float)AeronConfigNode_Float(AeronConfigNode_SequenceGet(node, 0), 0.0);
		out->high = (float)AeronConfigNode_Float(AeronConfigNode_SequenceGet(node, 1), 0.0);
		if (out->high < out->low) {
			const float swap = out->low;
			out->low = out->high;
			out->high = swap;
		}
		return 1;
	}
	Effects_Warn(file, node, "%s must be a number or a range [low, high]", key);
	return 0;
}

/* Reads a number or a range whose values can't be below `min`. */
static int Effects_ReadRangeFrom(const SourceFile* file, const AeronConfigNode* node, const char* key,
								 float min, XwaEffectRange* out) {
	if (!Effects_ReadRange(file, node, key, out))
		return 0;
	if (out->low < min) {
		Effects_Warn(file, node, "%s can't be below %g", key, min);
		return 0;
	}
	return 1;
}

static int Effects_ReadBool(const SourceFile* file, const AeronConfigNode* node, const char* key,
							uint8_t* out) {
	if (AeronConfigNode_Type(node) != AERON_CONFIG_BOOL) {
		Effects_Warn(file, node, "%s must be true or false", key);
		return 0;
	}
	*out = (uint8_t)AeronConfigNode_Bool(node, 0);
	return 1;
}

static int Effects_ReadVector(const SourceFile* file, const AeronConfigNode* node, const char* key,
							  float out[3]) {
	if (AeronConfigNode_Type(node) == AERON_CONFIG_SEQUENCE && AeronConfigNode_SequenceCount(node) == 3) {
		int ok = 1;
		for (int i = 0; i < 3 && ok; ++i) {
			ok = Effects_IsNumber(AeronConfigNode_SequenceGet(node, (size_t)i));
			out[i] = (float)AeronConfigNode_Float(AeronConfigNode_SequenceGet(node, (size_t)i), 0.0);
		}
		if (ok)
			return 1;
	}
	Effects_Warn(file, node, "%s must be three numbers", key);
	return 0;
}

/* Reads a colour [r, g, b] whose channels can each be a range. */
static int Effects_ReadColor(const SourceFile* file, const AeronConfigNode* node, const char* key,
							 XwaEffectRange out[3]) {
	if (AeronConfigNode_Type(node) != AERON_CONFIG_SEQUENCE || AeronConfigNode_SequenceCount(node) != 3) {
		Effects_Warn(file, node, "%s must be [r, g, b]", key);
		return 0;
	}
	for (int i = 0; i < 3; ++i)
		if (!Effects_ReadRangeFrom(file, AeronConfigNode_SequenceGet(node, (size_t)i), key, 0.0f, &out[i]))
			return 0;
	return 1;
}

/* Reads an axis of the effect. With `allow_camera`, `camera` too (an offset toward the camera). */
static int Effects_ReadAxisOrCamera(const SourceFile* file, const AeronConfigNode* node, const char* key,
									int allow_camera, uint8_t* out) {
	static const char* const names[] = { "forward", "up", "right", "normal", "camera" };
	for (int i = 0; i < (allow_camera ? 5 : 4); ++i)
		if (Effects_IsName(node, names[i])) {
			*out = (uint8_t)i;
			return 1;
		}
	Effects_Warn(file, node, "%s must be forward, up, right%s", key,
				 allow_camera ? ", normal or camera" : " or normal");
	return 0;
}

static int Effects_ReadAxis(const SourceFile* file, const AeronConfigNode* node, const char* key,
							uint8_t* out) {
	return Effects_ReadAxisOrCamera(file, node, key, 0, out);
}

/* Warns about each key of `map` that its table (effect_keys.h) doesn't have, or doesn't take in a place of
   `where` bits. */
static void Effects_WarnUnknownKeys(const SourceFile* file, const AeronConfigNode* map, const char* what,
									XwaEffectKeyTableId table, uint32_t where) {
	for (size_t i = 0; i < AeronConfigNode_MapCount(map); ++i) {
		const char* key = AeronConfigNode_MapKeyAt(map, i);
		if (!XwaEffectKeys_Takes(XwaEffectKeys_Find(table, key), where))
			Effects_Warn(file, AeronConfigNode_MapValueAt(map, i), "%s doesn't take %s; it's ignored", what,
						 key);
	}
}

/* Reads a length from the keys of `map`: `of: source` with `scale`, `min_m` and `max_m`, or `metres`. With
   `required` 0, a map with neither is accepted as no length. */
static int Effects_ReadLength(const SourceFile* file, const AeronConfigNode* map, const char* key,
							  int required, XwaEffectLength* out) {
	memset(out, 0, sizeof *out);
	const AeronConfigNode* of = AeronConfigNode_MapGet(map, "of");
	const AeronConfigNode* metres = AeronConfigNode_MapGet(map, "metres");
	if (AeronConfigNode_Type(map) != AERON_CONFIG_MAP || (of && metres) || (!of && !metres && required)) {
		Effects_Warn(file, map, "%s must be {of: source, scale: S} or {metres: M}", key);
		return 0;
	}
	if (metres)
		return Effects_ReadRangeFrom(file, metres, key, 0.0f, &out->value);
	if (!of)
		return 1;
	if (!Effects_IsName(of, "source")) {
		Effects_Warn(file, of, "%s: `of` can only be source", key);
		return 0;
	}
	out->of_source = 1;
	const AeronConfigNode* shared = AeronConfigNode_MapGet(map, "shared");
	if (shared && !Effects_ReadBool(file, shared, key, &out->shared))
		return 0;
	const AeronConfigNode* scale = AeronConfigNode_MapGet(map, "scale");
	const AeronConfigNode* min_m = AeronConfigNode_MapGet(map, "min_m");
	const AeronConfigNode* max_m = AeronConfigNode_MapGet(map, "max_m");
	XwaEffectRange limit;
	if (!scale) {
		out->value.low = out->value.high = 1.0f;
	} else if (!Effects_ReadRangeFrom(file, scale, key, 0.0f, &out->value)) {
		return 0;
	}
	if (min_m) {
		if (!Effects_ReadRangeFrom(file, min_m, key, 0.0f, &limit))
			return 0;
		out->min_m = limit.low;
	}
	if (max_m) {
		if (!Effects_ReadRangeFrom(file, max_m, key, 0.0f, &limit))
			return 0;
		out->max_m = limit.low;
	}
	return 1;
}

/* ---- layers ---- */

#define KIND_COUNT 7
/* The key that gives each layer kind, in XwaEffectLayerKind order. `flipbook` gives a six-way or a flat
   flipbook layer, as its file says (Effects_ReadFlipbook). */
static const char* const KIND_KEYS[KIND_COUNT] = { "flipbook",  "volume",    "flipbook", "flash",
												   "shockwave", "particles", "ribbon" };
/* What the messages call each layer kind, in the same order. */
static const char* const KIND_LABELS[KIND_COUNT] = {
	"a six-way flipbook layer", "a volume layer",    "a flat flipbook layer", "a flash layer",
	"a shockwave layer",        "a particles layer", "a ribbon layer",
};

/* Returns whether `key` gives a layer's kind (KIND_KEYS). */
static int Effects_IsKindKey(const char* key) {
	for (int k = 0; k < KIND_COUNT; ++k)
		if (strcmp(KIND_KEYS[k], key) == 0)
			return 1;
	return 0;
}

/* Returns what the messages call `layer`: its kind, or an image group layer. */
static const char* Effects_LayerLabel(const XwaEffectLayer* layer) {
	if (layer->kind == XWA_EFFECT_LAYER_FLAT_FLIPBOOK && layer->image_group > 0)
		return "an image group layer";
	return layer->kind < KIND_COUNT ? KIND_LABELS[layer->kind] : "a layer";
}

/* Reads a flipbook, `flipbook: NAME or GROUP`, of a layer or of a look's choice. A number is an image group,
   which is a flat flipbook. A name is the file XWA_EFFECTS_FLIPBOOK_DIR/NAME.yaml, whose kind says whether
   it's six-way or flat. Gets the name ("" for a group), the group (0 for a file) and the kind. Returns 0
   after a warning that ends with `skipped`, such as "the layer is skipped". */
static int Effects_ReadFlipbook(const SourceFile* file, const AeronConfigNode* node, const char* skipped,
								char* name, size_t name_size, int* group, XwaEffectFlipbookKind* kind) {
	name[0] = '\0';
	*group = 0;
	if (Effects_IsNumber(node)) {
		*group = (int)AeronConfigNode_Int(node, 0);
		*kind = XWA_EFFECT_FLIPBOOK_FLAT;
		if (*group > 0)
			return 1;
	} else {
		const char* text =
			AeronConfigNode_Type(node) == AERON_CONFIG_STRING ? AeronConfigNode_String(node, NULL) : NULL;
		if (text && XwaNames_ValidName(text) && strlen(text) < name_size) {
			snprintf(name, name_size, "%s", text);
			*kind = XwaEffects_FlipbookKind(text);
			if (*kind != XWA_EFFECT_FLIPBOOK_MISSING)
				return 1;
			Effects_Warn(
				file, node,
				"the flipbook %s/%s.yaml is missing, can't be read, or has no kind sixway or flat; %s",
				XWA_EFFECTS_FLIPBOOK_DIR, text, skipped);
			return 0;
		}
	}
	Effects_Warn(
		file, node,
		"flipbook must be the number of an image group from 1, or a file name of lower-case letters, "
		"digits and '_'; %s",
		skipped);
	return 0;
}

/* Where a layer's keys are: its own map, and for a flash, a shockwave or a ribbon written as `flash: {...}`,
 * that map too. */
typedef struct LayerMaps {
	const AeronConfigNode* layer;
	const AeronConfigNode* kind;
} LayerMaps;

static const AeronConfigNode* Effects_LayerKey(const LayerMaps* maps, const char* key) {
	const AeronConfigNode* value = AeronConfigNode_MapGet(maps->layer, key);
	return value ? value : maps->kind ? AeronConfigNode_MapGet(maps->kind, key) : NULL;
}

static int Effects_ReadLayer(const SourceFile* file, const AeronConfigNode* map, int allow_volume,
							 XwaEffectLayer* layer, const AeronConfigNode** emitter_keys);
static int Effects_ReadLayers(const SourceFile* file, const AeronConfigNode* list, int* first, int* count);

/* Reads `offset: {along: AXIS, ...a length}`. */
static int Effects_ReadOffset(const SourceFile* file, const AeronConfigNode* node, XwaEffectLayer* layer) {
	const AeronConfigNode* along = AeronConfigNode_MapGet(node, "along");
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP || !along) {
		Effects_Warn(file, node,
					 "offset must be {along: AXIS, metres: M} or {along: AXIS, of: source, scale: S}");
		return 0;
	}
	Effects_WarnUnknownKeys(file, node, "offset", XWA_EFFECT_KEYS_OFFSET, XWA_EFFECT_WHERE_ANY);
	if (!Effects_ReadAxisOrCamera(file, along, "offset.along", 1, &layer->offset_axis) ||
		!Effects_ReadLength(file, node, "offset", 1, &layer->offset))
		return 0;
	layer->offset_kind = XWA_EFFECT_OFFSET_ALONG_AXIS;
	return 1;
}

/* Reads `spread: {shape, along, even, jitter_degrees, ...a length}`. A `hull` spread takes no length. */
static int Effects_ReadSpread(const SourceFile* file, const AeronConfigNode* node, XwaEffectLayer* layer) {
	static const char* const shapes[] = { "sphere", "shell", "disc", "ring", "line", "hull" };
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Effects_Warn(file, node, "spread must be a map: {shape: SHAPE, metres: M}");
		return 0;
	}
	Effects_WarnUnknownKeys(file, node, "spread", XWA_EFFECT_KEYS_SPREAD, XWA_EFFECT_WHERE_ANY);
	const AeronConfigNode* shape = AeronConfigNode_MapGet(node, "shape");
	layer->spread = XWA_EFFECT_SPREAD_SPHERE;
	if (shape) {
		layer->spread = XWA_EFFECT_SPREAD_NONE;
		for (int i = 0; i < 6; ++i)
			if (Effects_IsName(shape, shapes[i]))
				layer->spread = (uint8_t)(XWA_EFFECT_SPREAD_SPHERE + i);
		if (layer->spread == XWA_EFFECT_SPREAD_NONE) {
			Effects_Warn(file, shape, "spread.shape must be sphere, shell, disc, ring, line or hull");
			return 0;
		}
	}
	const int on_hull = layer->spread == XWA_EFFECT_SPREAD_HULL;
	layer->spread_axis =
		layer->spread == XWA_EFFECT_SPREAD_LINE ? XWA_EFFECT_AXIS_FORWARD : XWA_EFFECT_AXIS_NORMAL;
	const AeronConfigNode* along = AeronConfigNode_MapGet(node, "along");
	const AeronConfigNode* even = AeronConfigNode_MapGet(node, "even");
	const AeronConfigNode* jitter = AeronConfigNode_MapGet(node, "jitter_degrees");
	if ((along && !Effects_ReadAxis(file, along, "spread.along", &layer->spread_axis)) ||
		(even && !Effects_ReadBool(file, even, "spread.even", &layer->spread_even)) ||
		(jitter &&
		 !Effects_ReadRangeFrom(file, jitter, "spread.jitter_degrees", 0.0f, &layer->jitter_degrees)) ||
		(!on_hull && !Effects_ReadLength(file, node, "spread", 1, &layer->spread_length)))
		return 0;
	return 1;
}

/* Reads `motion`: `object`, `still`, `source`, or a map of how the layer is thrown. */
static int Effects_ReadMotion(const SourceFile* file, const AeronConfigNode* node, XwaEffectLayer* layer) {
	if (Effects_IsName(node, "object")) {
		layer->motion = XWA_EFFECT_MOTION_OBJECT;
		return 1;
	}
	if (Effects_IsName(node, "still")) {
		layer->motion = XWA_EFFECT_MOTION_STILL;
		return 1;
	}
	if (Effects_IsName(node, "source")) {
		layer->motion = XWA_EFFECT_MOTION_SOURCE;
		return 1;
	}
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Effects_Warn(file, node, "motion must be object, still, source, or a map of how the layer is thrown");
		return 0;
	}
	Effects_WarnUnknownKeys(file, node, "motion", XWA_EFFECT_KEYS_MOTION, XWA_EFFECT_WHERE_ANY);
	layer->motion = XWA_EFFECT_MOTION_THROWN;
	const AeronConfigNode* value;
	if ((value = AeronConfigNode_MapGet(node, "inherit")) &&
		!Effects_ReadRangeFrom(file, value, "motion.inherit", 0.0f, &layer->inherit))
		return 0;
	if ((value = AeronConfigNode_MapGet(node, "speed_m_per_s")) &&
		!Effects_ReadRangeFrom(file, value, "motion.speed_m_per_s", 0.0f, &layer->speed_m_per_s))
		return 0;
	if ((value = AeronConfigNode_MapGet(node, "cone_degrees")) &&
		!Effects_ReadRangeFrom(file, value, "motion.cone_degrees", 0.0f, &layer->cone_degrees))
		return 0;
	if ((value = AeronConfigNode_MapGet(node, "drag_per_s")) &&
		!Effects_ReadRangeFrom(file, value, "motion.drag_per_s", 0.0f, &layer->drag_per_s))
		return 0;
	if ((value = AeronConfigNode_MapGet(node, "acceleration_m_per_s2")) &&
		!Effects_ReadVector(file, value, "motion.acceleration_m_per_s2", layer->acceleration_m_per_s2))
		return 0;
	if ((value = AeronConfigNode_MapGet(node, "direction"))) {
		if (Effects_IsName(value, "outward")) {
			layer->direction = XWA_EFFECT_DIRECTION_OUTWARD;
		} else if (Effects_IsName(value, "random")) {
			layer->direction = XWA_EFFECT_DIRECTION_RANDOM;
		} else if (AeronConfigNode_Type(value) == AERON_CONFIG_SEQUENCE) {
			if (!Effects_ReadVector(file, value, "motion.direction", layer->direction_vector))
				return 0;
			layer->direction = XWA_EFFECT_DIRECTION_VECTOR;
		} else {
			if (!Effects_ReadAxis(file, value, "motion.direction", &layer->direction_axis)) {
				Effects_Warn(file, value, "motion.direction can also be outward, random or [x, y, z]");
				return 0;
			}
			layer->direction = XWA_EFFECT_DIRECTION_AXIS;
		}
	}
	return 1;
}

/* Reads a flash's `lens_flare`: false, or a list of [ms, strength]. */
static int Effects_ReadLensFlare(const SourceFile* file, const AeronConfigNode* node, XwaEffectLayer* layer) {
	if (AeronConfigNode_Type(node) == AERON_CONFIG_BOOL && !AeronConfigNode_Bool(node, 1)) {
		layer->lens_flare_count = -1;
		return 1;
	}
	const size_t count = AeronConfigNode_SequenceCount(node);
	if (AeronConfigNode_Type(node) != AERON_CONFIG_SEQUENCE || count < 1 || count > XWA_EFFECT_CURVE_MAX) {
		Effects_Warn(file, node, "lens_flare must be false or a list of 1 to %d [ms, strength]",
					 XWA_EFFECT_CURVE_MAX);
		return 0;
	}
	for (size_t i = 0; i < count; ++i) {
		const AeronConfigNode* point = AeronConfigNode_SequenceGet(node, i);
		XwaEffectRange ms;
		if (AeronConfigNode_SequenceCount(point) != 2 ||
			!Effects_ReadRangeFrom(file, AeronConfigNode_SequenceGet(point, 0), "lens_flare's time", 0.0f,
								   &ms) ||
			!Effects_ReadRangeFrom(file, AeronConfigNode_SequenceGet(point, 1), "lens_flare's strength", 0.0f,
								   &layer->lens_flare_strength[i]) ||
			(i > 0 && ms.low < layer->lens_flare_ms[i - 1])) {
			Effects_Warn(file, point, "lens_flare's points are [ms, strength], in order of time");
			return 0;
		}
		layer->lens_flare_ms[i] = ms.low;
	}
	layer->lens_flare_count = (int)count;
	return 1;
}

/* Reads a six-way layer's `loop`: true, false, or {from_ms, to_ms, blend_ms}, each one optional. The blend
   uses the part of the flipbook just before from_ms, so a blend longer than from_ms or than the loop is
   cut. */
static int Effects_ReadLoop(const SourceFile* file, const AeronConfigNode* node, XwaEffectLayer* layer) {
	if (AeronConfigNode_Type(node) == AERON_CONFIG_BOOL) {
		layer->loop = (uint8_t)AeronConfigNode_Bool(node, 0);
		return 1;
	}
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Effects_Warn(file, node, "loop must be true, false or {from_ms, to_ms, blend_ms}");
		return 0;
	}
	static const char* const keys[] = { "from_ms", "to_ms", "blend_ms" };
	Effects_WarnUnknownKeys(file, node, "loop", XWA_EFFECT_KEYS_LOOP, XWA_EFFECT_WHERE_ANY);
	float* const out[3] = { &layer->loop_from_ms, &layer->loop_to_ms, &layer->loop_blend_ms };
	for (int k = 0; k < 3; ++k) {
		const AeronConfigNode* value = AeronConfigNode_MapGet(node, keys[k]);
		if (!value)
			continue;
		if (!Effects_IsNumber(value) || AeronConfigNode_Float(value, 0.0) < 0.0) {
			Effects_Warn(file, value, "loop.%s must be a number, 0 or more", keys[k]);
			return 0;
		}
		*out[k] = (float)AeronConfigNode_Float(value, 0.0);
	}
	if (AeronConfigNode_MapGet(node, "to_ms") && !(layer->loop_to_ms > layer->loop_from_ms)) {
		Effects_Warn(file, node, "loop.to_ms must come after from_ms");
		return 0;
	}
	const float longest = layer->loop_to_ms > 0.0f
							  ? fminf(layer->loop_from_ms, layer->loop_to_ms - layer->loop_from_ms)
							  : layer->loop_from_ms;
	if (layer->loop_blend_ms > longest) {
		Effects_Warn(
			file, node,
			"loop.blend_ms is cut to %g: the blend uses the part of the flipbook just before from_ms, "
			"so it can't be longer than from_ms or than the loop",
			longest);
		layer->loop_blend_ms = longest;
	}
	layer->loop = 1;
	return 1;
}

/* Reads `fire_ramp`: a list of [place, [r, g, b]], with places from 0 to 1 in order. */
static int Effects_ReadFireRamp(const SourceFile* file, const AeronConfigNode* node, XwaEffectLayer* layer) {
	const size_t count = AeronConfigNode_SequenceCount(node);
	if (AeronConfigNode_Type(node) != AERON_CONFIG_SEQUENCE || count < 1 || count > XWA_EFFECT_RAMP_MAX) {
		Effects_Warn(file, node, "fire_ramp must be a list of 1 to %d [place, [r, g, b]]",
					 XWA_EFFECT_RAMP_MAX);
		return 0;
	}
	for (size_t i = 0; i < count; ++i) {
		const AeronConfigNode* stop = AeronConfigNode_SequenceGet(node, i);
		const AeronConfigNode* at = AeronConfigNode_SequenceGet(stop, 0);
		const float place = (float)AeronConfigNode_Float(at, -1.0);
		if (AeronConfigNode_SequenceCount(stop) != 2 || !Effects_IsNumber(at) || place < 0.0f ||
			place > 1.0f || (i > 0 && place < layer->fire_ramp_at[i - 1]) ||
			!Effects_ReadVector(file, AeronConfigNode_SequenceGet(stop, 1), "fire_ramp's colour",
								layer->fire_ramp_color[i])) {
			Effects_Warn(file, stop, "fire_ramp's stops are [place, [r, g, b]], places from 0 to 1 in order");
			return 0;
		}
		layer->fire_ramp_at[i] = place;
	}
	layer->fire_ramp_count = (int)count;
	return 1;
}

/* Reads `when: {object: true or false, surface: ..., hull_mark: ...}`, the facts about the event that the
   layer needs (XwaEffectFact). */
static int Effects_ReadWhen(const SourceFile* file, const AeronConfigNode* node, XwaEffectLayer* layer) {
	static const char* const keys[XWA_EFFECT_FACT_COUNT] = { "object", "surface", "hull_mark" };
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Effects_Warn(file, node, "when must be a map, such as {object: true}");
		return 0;
	}
	Effects_WarnUnknownKeys(file, node, "when", XWA_EFFECT_KEYS_WHEN, XWA_EFFECT_WHERE_ANY);
	for (int f = 0; f < XWA_EFFECT_FACT_COUNT; ++f) {
		const AeronConfigNode* fact = AeronConfigNode_MapGet(node, keys[f]);
		char name[32];
		uint8_t value = 0;
		snprintf(name, sizeof name, "when.%s", keys[f]);
		if (fact && !Effects_ReadBool(file, fact, name, &value))
			return 0;
		layer->when[f] = !fact   ? XWA_EFFECT_WHEN_ALWAYS
						 : value ? XWA_EFFECT_WHEN_TRUE
								 : XWA_EFFECT_WHEN_FALSE;
	}
	return 1;
}

static int Effects_AddVariant(const XwaEffectVariant* variant);
static int Effects_ReadLight(const SourceFile* file, const AeronConfigNode* node, XwaEffectLight* light);
static int Effects_LightSaysFrom(const AeronConfigNode* node);
static uint8_t Effects_LayersLight(int first, int count);

/* Reads a list of variants, {weight, layers} and, with `allow_light`, `light`, and adds the ones without
   mistakes to the list of all variants, one after the other. `what` names their owner in messages. Returns 0
   when `node` isn't a list or no variant is left. */
static int Effects_ReadVariants(const SourceFile* file, const AeronConfigNode* node, const char* what,
								int allow_light, int* first, int* count) {
	*first = s_effects.variant_count, *count = 0;
	if (AeronConfigNode_Type(node) != AERON_CONFIG_SEQUENCE || AeronConfigNode_SequenceCount(node) == 0) {
		Effects_Warn(file, node, "%s: variants must be a list of {weight, layers}", what);
		return 0;
	}
	/* A variant's layers can have variants of their own, which are added to the list as they're read, so read
	   them all first: a list's variants must stay one after the other. */
	const size_t total = AeronConfigNode_SequenceCount(node);
	XwaEffectVariant* read = calloc(total, sizeof *read);
	int kept = 0;
	for (size_t i = 0; read && i < total; ++i) {
		const AeronConfigNode* item = AeronConfigNode_SequenceGet(node, i);
		const AeronConfigNode* weight = AeronConfigNode_MapGet(item, "weight");
		const AeronConfigNode* list = AeronConfigNode_MapGet(item, "layers");
		const AeronConfigNode* light = AeronConfigNode_MapGet(item, "light");
		XwaEffectVariant variant;
		memset(&variant, 0, sizeof variant);
		variant.weight = 1.0f;
		variant.node = item;
		variant.light.node = light;
		XwaEffectRange value;
		if (AeronConfigNode_Type(item) != AERON_CONFIG_MAP || !list) {
			Effects_Warn(file, item, "%s: a variant needs layers; it's skipped", what);
			continue;
		}
		Effects_WarnUnknownKeys(file, item, "a variant", XWA_EFFECT_KEYS_VARIANT,
								allow_light ? XWA_EFFECT_WHERE_EFFECT_VARIANT
											: XWA_EFFECT_WHERE_LAYER_VARIANT);
		if (weight) {
			if (!Effects_ReadRangeFrom(file, weight, "weight", 0.0f, &value))
				continue;
			variant.weight = value.low;
		}
		variant.light.strength.low = variant.light.strength.high = 1.0f;
		if (allow_light && light && !Effects_ReadLight(file, light, &variant.light))
			continue;
		if (!Effects_ReadLayers(file, list, &variant.first_layer, &variant.layer_count))
			continue;
		if (allow_light && light) {
			/* without `from`, the default of the variant's own layers */
			variant.has_light = 1;
			if (!Effects_LightSaysFrom(light))
				variant.light.from = Effects_LayersLight(variant.first_layer, variant.layer_count);
		}
		read[kept++] = variant;
	}
	*first = s_effects.variant_count;
	for (int i = 0; i < kept; ++i)
		if (Effects_AddVariant(&read[i]))
			++*count;
	free(read);
	return *count > 0;
}

/* Reads a layer of variants: its `variants` and `when`. */
static int Effects_ReadVariantsLayer(const SourceFile* file, const AeronConfigNode* map,
									 XwaEffectLayer* layer) {
	for (int k = 0; k < KIND_COUNT; ++k)
		if (AeronConfigNode_MapGet(map, KIND_KEYS[k])) {
			Effects_Warn(file, map, "a layer has both variants and %s; it's skipped", KIND_KEYS[k]);
			return 0;
		}
	Effects_WarnUnknownKeys(file, map, "a layer of variants", XWA_EFFECT_KEYS_LAYER_VARIANTS,
							XWA_EFFECT_WHERE_ANY);
	layer->kind = XWA_EFFECT_LAYER_VARIANTS;
	const AeronConfigNode* when = AeronConfigNode_MapGet(map, "when");
	if ((when && !Effects_ReadWhen(file, when, layer)) ||
		!Effects_ReadVariants(file, AeronConfigNode_MapGet(map, "variants"), "a layer of variants", 0,
							  &layer->first_variant, &layer->variant_count)) {
		Effects_Warn(file, map, "the layer of variants is skipped");
		return 0;
	}
	return 1;
}

/* Adds a layer to the list of all layers. Returns its index, or -1. */
static int Effects_AddLayer(const XwaEffectLayer* layer) {
	if (!Effects_Reserve((void**)&s_effects.layers, &s_effects.layer_capacity, s_effects.layer_count + 1,
						 sizeof *s_effects.layers))
		return -1;
	s_effects.layers[s_effects.layer_count] = *layer;
	return s_effects.layer_count++;
}

static void Effects_SetLayerDefaults(XwaEffectLayer* layer) {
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
	layer->emitter = -1;
	layer->flat = -1;
}

/* Reads a layer from its map. A volume's fallback can't be a volume (`allow_volume` 0), particles, a ribbon
   or variants (`emitter_keys` NULL). A particles layer's own `emitter` keys go to *emitter_keys, NULL without
   them. Returns 0, after a warning, when the layer is skipped. */
static int Effects_ReadLayer(const SourceFile* file, const AeronConfigNode* map, int allow_volume,
							 XwaEffectLayer* layer, const AeronConfigNode** emitter_keys) {
	Effects_SetLayerDefaults(layer);
	layer->node = map;
	if (emitter_keys)
		*emitter_keys = NULL;
	if (AeronConfigNode_Type(map) != AERON_CONFIG_MAP) {
		Effects_Warn(file, map, "a layer must be a map; it's skipped");
		return 0;
	}
	if (AeronConfigNode_MapGet(map, "variants")) {
		if (emitter_keys)
			return Effects_ReadVariantsLayer(file, map, layer);
		Effects_Warn(file, map, "a volume's fallback can't be a layer of variants; it's skipped");
		return 0;
	}
	/* its kind: the one key of KIND_KEYS that it has. `flipbook` is the key of both flipbook kinds. */
	int kind = -1;
	const AeronConfigNode* kind_value = NULL;
	for (int k = 0; k < KIND_COUNT; ++k) {
		const AeronConfigNode* value = AeronConfigNode_MapGet(map, KIND_KEYS[k]);
		if (!value || k == XWA_EFFECT_LAYER_FLAT_FLIPBOOK)
			continue;
		if (kind >= 0) {
			Effects_Warn(file, map, "a layer has both %s and %s; it's skipped", KIND_KEYS[kind],
						 KIND_KEYS[k]);
			return 0;
		}
		kind = k;
		kind_value = value;
	}
	if (kind < 0) {
		Effects_Warn(
			file, map,
			"a layer needs one of flipbook, volume, flash, shockwave, particles, ribbon or variants; "
			"it's skipped");
		return 0;
	}
	const char* kind_key = KIND_KEYS[kind];
	const int flipbook = kind == XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK;
	if (flipbook) {
		XwaEffectFlipbookKind flipbook_kind;
		if (!Effects_ReadFlipbook(file, kind_value, "the layer is skipped", layer->asset, sizeof layer->asset,
								  &layer->image_group, &flipbook_kind))
			return 0;
		kind = flipbook_kind == XWA_EFFECT_FLIPBOOK_SIXWAY ? XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK
														   : XWA_EFFECT_LAYER_FLAT_FLIPBOOK;
	}
	if ((kind == XWA_EFFECT_LAYER_VOLUME && !allow_volume) ||
		((kind == XWA_EFFECT_LAYER_PARTICLES || kind == XWA_EFFECT_LAYER_RIBBON) && !emitter_keys)) {
		Effects_Warn(file, map, "a volume's fallback can't be %s; it's skipped", KIND_LABELS[kind]);
		return 0;
	}
	layer->kind = (uint8_t)kind;
	LayerMaps maps = { map, NULL };
	if (flipbook) {
		/* Effects_ReadFlipbook read its name or group */
	} else if (kind == XWA_EFFECT_LAYER_VOLUME || kind == XWA_EFFECT_LAYER_PARTICLES) {
		const char* name = AeronConfigNode_Type(kind_value) == AERON_CONFIG_STRING
							   ? AeronConfigNode_String(kind_value, NULL)
							   : NULL;
		if (!name || !XwaNames_ValidName(name) || strlen(name) >= sizeof layer->asset) {
			Effects_Warn(file, kind_value,
						 "%s must be a file name of lower-case letters, digits and '_'; the layer is skipped",
						 kind_key);
			return 0;
		}
		snprintf(layer->asset, sizeof layer->asset, "%s", name);
	} else if (AeronConfigNode_Type(kind_value) == AERON_CONFIG_MAP) {
		maps.kind = kind_value;
		for (size_t i = 0; i < AeronConfigNode_MapCount(kind_value); ++i)
			if (AeronConfigNode_MapGet(map, AeronConfigNode_MapKeyAt(kind_value, i))) {
				Effects_Warn(file, map, "%s is given twice; the layer is skipped",
							 AeronConfigNode_MapKeyAt(kind_value, i));
				return 0;
			}
	} else if (AeronConfigNode_Type(kind_value) != AERON_CONFIG_NULL &&
			   !(AeronConfigNode_Type(kind_value) == AERON_CONFIG_BOOL &&
				 AeronConfigNode_Bool(kind_value, 0))) {
		Effects_Warn(file, kind_value, "%s must be a map of its keys; the layer is skipped", kind_key);
		return 0;
	}
	/* warn about keys that are unknown, or that this kind doesn't take. The kinds' own keys aren't layer
	 * keys. */
	const AeronConfigNode* key_maps[2] = { map, maps.kind };
	for (int m = 0; m < 2; ++m)
		for (size_t i = 0; key_maps[m] && i < AeronConfigNode_MapCount(key_maps[m]); ++i) {
			const char* key = AeronConfigNode_MapKeyAt(key_maps[m], i);
			const AeronConfigNode* key_value = AeronConfigNode_MapValueAt(key_maps[m], i);
			if (m == 0 && strcmp(key, kind_key) == 0)
				continue;
			const XwaEffectKeyInfo* info =
				Effects_IsKindKey(key) ? NULL : XwaEffectKeys_Find(XWA_EFFECT_KEYS_LAYER, key);
			if (!info)
				Effects_Warn(file, key_value, "a layer doesn't take %s; it's ignored", key);
			else if (!XwaEffectKeys_Takes(info, 1u << kind))
				Effects_Warn(file, key_value, "%s doesn't take %s; it's ignored", Effects_LayerLabel(layer),
							 key);
		}
	const AeronConfigNode* value;
	if (kind == XWA_EFFECT_LAYER_FLASH || kind == XWA_EFFECT_LAYER_SHOCKWAVE ||
		kind == XWA_EFFECT_LAYER_RIBBON) {
		const AeronConfigNode* group = Effects_LayerKey(&maps, "image_group");
		const AeronConfigNode* frame = Effects_LayerKey(&maps, "frame");
		layer->image_group = group && Effects_IsNumber(group) ? (int)AeronConfigNode_Int(group, 0) : 0;
		layer->frame = frame && Effects_IsNumber(frame) ? (int)AeronConfigNode_Int(frame, 0) : 1;
		if ((group && layer->image_group <= 0) || layer->frame < 1) {
			Effects_Warn(file, group ? group : frame,
						 "image_group and frame must be numbers from 1; the layer is skipped");
			return 0;
		}
		if ((kind == XWA_EFFECT_LAYER_SHOCKWAVE || kind == XWA_EFFECT_LAYER_RIBBON) &&
			layer->image_group == 0) {
			Effects_Warn(file, map, "a %s needs image_group; the layer is skipped", kind_key);
			return 0;
		}
	}
	const AeronConfigNode* size = Effects_LayerKey(&maps, "size");
	if (kind == XWA_EFFECT_LAYER_RIBBON && size &&
		(AeronConfigNode_MapGet(size, "start") || AeronConfigNode_MapGet(size, "end"))) {
		/* its width at a point's birth and at its death */
		const AeronConfigNode* start = AeronConfigNode_MapGet(size, "start");
		const AeronConfigNode* end = AeronConfigNode_MapGet(size, "end");
		if (!start || !end) {
			Effects_Warn(file, size,
						 "a ribbon's size is a length or {start: LENGTH, end: LENGTH}; the "
						 "layer is skipped");
			return 0;
		}
		Effects_WarnUnknownKeys(file, size, "size", XWA_EFFECT_KEYS_SIZE_START_END, XWA_EFFECT_WHERE_ANY);
		if (!Effects_ReadLength(file, start, "size.start", 1, &layer->size) ||
			!Effects_ReadLength(file, end, "size.end", 1, &layer->size_end))
			return 0;
		layer->has_size_end = 1;
	} else if (kind == XWA_EFFECT_LAYER_SHOCKWAVE) {
		const AeronConfigNode* start = AeronConfigNode_MapGet(size, "start");
		const AeronConfigNode* end = AeronConfigNode_MapGet(size, "end");
		if (!size || !start || !end) {
			Effects_Warn(file, size ? size : map,
						 "a shockwave needs size: {start: LENGTH, end: LENGTH}; the layer is skipped");
			return 0;
		}
		Effects_WarnUnknownKeys(file, size, "size", XWA_EFFECT_KEYS_SIZE_START_END, XWA_EFFECT_WHERE_ANY);
		if (!Effects_ReadLength(file, start, "size.start", 1, &layer->size) ||
			!Effects_ReadLength(file, end, "size.end", 1, &layer->size_end))
			return 0;
		layer->has_size_end = 1;
	} else if (size) {
		const AeronConfigNode* per_pixel = AeronConfigNode_MapGet(size, "per_pixel");
		Effects_WarnUnknownKeys(file, size, "size", XWA_EFFECT_KEYS_LENGTH,
								kind == XWA_EFFECT_LAYER_FLAT_FLIPBOOK ? XWA_EFFECT_WHERE_FLAT_SIZE
																	   : XWA_EFFECT_WHERE_OTHER_LENGTH);
		if (!Effects_ReadLength(file, size, "size", 1, &layer->size))
			return 0;
		if (per_pixel && kind == XWA_EFFECT_LAYER_FLAT_FLIPBOOK &&
			!Effects_ReadBool(file, per_pixel, "size.per_pixel", &layer->size.per_pixel))
			return 0;
	} else if (kind != XWA_EFFECT_LAYER_PARTICLES &&
			   (kind != XWA_EFFECT_LAYER_FLASH || layer->image_group != 0)) {
		Effects_Warn(file, map, "%s needs size; it's skipped", Effects_LayerLabel(layer));
		return 0;
	}
	/* the other keys; a wrong value skips the layer */
	int ok = 1;
	if ((value = Effects_LayerKey(&maps, "count")) && ok && AeronConfigNode_Type(value) == AERON_CONFIG_MAP) {
		/* {per_mesh: TYPE}: one copy per mesh of that type in the source's model */
		const AeronConfigNode* per_mesh = AeronConfigNode_MapGet(value, "per_mesh");
		const char* name = AeronConfigNode_Type(per_mesh) == AERON_CONFIG_STRING
							   ? AeronConfigNode_String(per_mesh, NULL)
							   : NULL;
		const int type = Aeron_FlightNameFind(AERON_FLIGHT_MESH_TYPES, name);
		Effects_WarnUnknownKeys(file, value, "count", XWA_EFFECT_KEYS_COUNT, XWA_EFFECT_WHERE_ANY);
		if (type < 0 || type > INT8_MAX) {
			Effects_Warn(file, value, "count.per_mesh must be a mesh type, such as fuselage or engine");
			ok = 0;
		}
		layer->count_per_mesh = (int8_t)type;
	} else if (value && ok) {
		ok = Effects_ReadRangeFrom(file, value, "count", 0.0f, &layer->count);
		layer->count.low = floorf(layer->count.low), layer->count.high = floorf(layer->count.high);
	}
	if ((value = Effects_LayerKey(&maps, "offset")) && ok)
		ok = Effects_ReadOffset(file, value, layer);
	if ((value = Effects_LayerKey(&maps, "offset_m")) && ok) {
		if (layer->offset_kind != XWA_EFFECT_OFFSET_NONE) {
			Effects_Warn(file, value, "a layer takes offset or offset_m, not both");
			ok = 0;
		} else {
			ok = Effects_ReadVector(file, value, "offset_m", layer->offset_vector_m);
			layer->offset_kind = XWA_EFFECT_OFFSET_VECTOR;
		}
	}
	if ((value = Effects_LayerKey(&maps, "spread")) && ok)
		ok = Effects_ReadSpread(file, value, layer);
	if ((value = Effects_LayerKey(&maps, "motion")) && ok)
		ok = Effects_ReadMotion(file, value, layer);
	if ((value = Effects_LayerKey(&maps, "delay_ms")) && ok)
		ok = Effects_ReadRangeFrom(file, value, "delay_ms", 0.0f, &layer->delay_ms);
	if ((value = Effects_LayerKey(&maps, "speed")) && ok &&
		(kind == XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK || kind == XWA_EFFECT_LAYER_FLAT_FLIPBOOK ||
		 kind == XWA_EFFECT_LAYER_VOLUME)) {
		if (AeronConfigNode_Type(value) == AERON_CONFIG_MAP) {
			/* {reference_m, follows_size, times}: the speed follows the size */
			const AeronConfigNode* reference = AeronConfigNode_MapGet(value, "reference_m");
			const AeronConfigNode* follows = AeronConfigNode_MapGet(value, "follows_size");
			const AeronConfigNode* times = AeronConfigNode_MapGet(value, "times");
			Effects_WarnUnknownKeys(file, value, "speed", XWA_EFFECT_KEYS_SPEED, XWA_EFFECT_WHERE_ANY);
			XwaEffectRange read;
			ok = reference && Effects_ReadRangeFrom(file, reference, "speed.reference_m", 1e-3f, &read);
			layer->speed_reference_m = read.low;
			if (ok && follows) {
				ok = Effects_ReadRange(file, follows, "speed.follows_size", &read);
				layer->speed_follows_size = read.low;
			}
			if (ok && times)
				ok = Effects_ReadRangeFrom(file, times, "speed.times", 1e-3f, &layer->speed);
			if (!reference)
				Effects_Warn(file, value, "speed needs reference_m");
		} else {
			ok = Effects_ReadRangeFrom(file, value, "speed", 1e-3f, &layer->speed);
		}
	}
	/* A flat flipbook file has its own times and plays as a six-way flipbook does; an image group's
	   pictures play at frames_per_s, or over duration_ms. */
	const int flat_file = kind == XWA_EFFECT_LAYER_FLAT_FLIPBOOK && layer->image_group <= 0;
	const int flat_group = kind == XWA_EFFECT_LAYER_FLAT_FLIPBOOK && layer->image_group > 0;
	if (ok && (value = Effects_LayerKey(&maps, "start_ms"))) {
		if (kind == XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK || kind == XWA_EFFECT_LAYER_VOLUME || flat_file)
			ok = Effects_ReadRangeFrom(file, value, "start_ms", 0.0f, &layer->start_ms);
		else if (flat_group)
			Effects_Warn(file, value, "an image group has no times, so start_ms is ignored");
	}
	if (ok && kind == XWA_EFFECT_LAYER_FLAT_FLIPBOOK && (value = Effects_LayerKey(&maps, "frames_per_s"))) {
		if (flat_file) {
			Effects_Warn(file, value, "the flipbook has its own times; use speed. frames_per_s is ignored");
		} else {
			ok = Effects_ReadRangeFrom(file, value, "frames_per_s", 1e-3f, &layer->frames_per_s);
			layer->has_frames_per_s = 1;
		}
	}
	if (ok && (kind == XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK || flat_file) &&
		(value = Effects_LayerKey(&maps, "loop")))
		ok = Effects_ReadLoop(file, value, layer);
	else if (ok && flat_group && (value = Effects_LayerKey(&maps, "loop")))
		ok = Effects_ReadBool(file, value, "loop", &layer->loop);
	if (ok && kind != XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK && kind != XWA_EFFECT_LAYER_VOLUME &&
		kind != XWA_EFFECT_LAYER_RIBBON && (value = Effects_LayerKey(&maps, "duration_ms"))) {
		if (flat_file) {
			Effects_Warn(file, value, "the flipbook has its own times; use speed. duration_ms is ignored");
		} else {
			ok = Effects_ReadRangeFrom(file, value, "duration_ms", 1.0f, &layer->duration_ms);
			layer->has_duration = 1;
		}
	}
	if (ok && (kind == XWA_EFFECT_LAYER_FLASH || kind == XWA_EFFECT_LAYER_SHOCKWAVE) &&
		!layer->has_duration) {
		Effects_Warn(file, map, "%s needs duration_ms; it's skipped", Effects_LayerLabel(layer));
		ok = 0;
	}
	if (ok && kind == XWA_EFFECT_LAYER_RIBBON) {
		if ((value = Effects_LayerKey(&maps, "lifetime_ms")))
			ok = Effects_ReadRangeFrom(file, value, "lifetime_ms", 1.0f, &layer->lifetime_ms);
		else {
			Effects_Warn(file, map, "a ribbon layer needs lifetime_ms; it's skipped");
			ok = 0;
		}
		layer->repeat = 1.0f;
		if (ok && (value = Effects_LayerKey(&maps, "repeat"))) {
			XwaEffectRange repeat;
			ok = Effects_ReadRangeFrom(file, value, "repeat", 0.0f, &repeat);
			layer->repeat = repeat.low;
			if (ok && repeat.high != repeat.low)
				Effects_Warn(file, value, "repeat takes one number; %g is used", (double)repeat.low);
		}
	}
	if (ok && flat_group && !layer->has_duration && !layer->has_frames_per_s) {
		Effects_Warn(file, map, "an image group layer needs duration_ms or frames_per_s; it's skipped");
		ok = 0;
	}
	if (ok && (value = Effects_LayerKey(&maps, "fade_in_ms")))
		ok = Effects_ReadRangeFrom(file, value, "fade_in_ms", 0.0f, &layer->fade_in_ms);
	if (ok && (value = Effects_LayerKey(&maps, "fade_out_ms")))
		ok = Effects_ReadRangeFrom(file, value, "fade_out_ms", 0.0f, &layer->fade_out_ms);
	if (ok && (value = Effects_LayerKey(&maps, "opacity")))
		ok = Effects_ReadRangeFrom(file, value, "opacity", 0.0f, &layer->opacity);
	if (ok && kind != XWA_EFFECT_LAYER_VOLUME && kind != XWA_EFFECT_LAYER_SHOCKWAVE &&
		kind != XWA_EFFECT_LAYER_PARTICLES && kind != XWA_EFFECT_LAYER_RIBBON) {
		if ((value = Effects_LayerKey(&maps, "roll")) && !Effects_IsName(value, "random")) {
			ok = Effects_ReadRange(file, value, "roll", &layer->roll_degrees);
			layer->random_roll = 0;
		}
		if (ok && (value = Effects_LayerKey(&maps, "roll_rate_degrees")))
			ok = Effects_ReadRange(file, value, "roll_rate_degrees", &layer->roll_rate_degrees);
	}
	if (ok && (kind == XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK || kind == XWA_EFFECT_LAYER_FLAT_FLIPBOOK) &&
		(value = Effects_LayerKey(&maps, "mirror"))) {
		if (Effects_IsName(value, "random"))
			layer->mirror = XWA_EFFECT_MIRROR_RANDOM;
		else
			ok = Effects_ReadBool(file, value, "mirror", &layer->mirror);
	}
	if (ok && kind == XWA_EFFECT_LAYER_VOLUME && (value = Effects_LayerKey(&maps, "rotation")) &&
		!Effects_IsName(value, "random")) {
		const AeronConfigNode* along = AeronConfigNode_MapGet(value, "along");
		ok = along && Effects_ReadAxis(file, along, "rotation.along", &layer->volume_up_axis);
		if (!along)
			Effects_Warn(file, value, "rotation must be random or {along: AXIS}");
	}
	if (ok && kind == XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK) {
		if ((value = Effects_LayerKey(&maps, "smoke_tint")))
			ok = Effects_ReadColor(file, value, "smoke_tint", layer->smoke_tint);
		if (ok && (value = Effects_LayerKey(&maps, "fire_tint")))
			ok = Effects_ReadColor(file, value, "fire_tint", layer->fire_tint);
		if (ok && (value = Effects_LayerKey(&maps, "fire_brightness")))
			ok = Effects_ReadRangeFrom(file, value, "fire_brightness", 0.0f, &layer->fire_brightness);
		if (ok && (value = Effects_LayerKey(&maps, "smoke_lighting")))
			ok = Effects_ReadRangeFrom(file, value, "smoke_lighting", 0.0f, &layer->smoke_lighting);
		if (ok && (value = Effects_LayerKey(&maps, "fire_ramp")))
			ok = Effects_ReadFireRamp(file, value, layer);
	}
	if (ok &&
		(kind == XWA_EFFECT_LAYER_FLAT_FLIPBOOK || kind == XWA_EFFECT_LAYER_FLASH ||
		 kind == XWA_EFFECT_LAYER_SHOCKWAVE || kind == XWA_EFFECT_LAYER_RIBBON) &&
		(value = Effects_LayerKey(&maps, "color")))
		ok = Effects_ReadColor(file, value, "color", layer->color);
	if (ok && kind == XWA_EFFECT_LAYER_FLASH && (value = Effects_LayerKey(&maps, "lens_flare")))
		ok = Effects_ReadLensFlare(file, value, layer);
	if (ok && kind == XWA_EFFECT_LAYER_SHOCKWAVE && (value = Effects_LayerKey(&maps, "plane")) &&
		!Effects_IsName(value, "random")) {
		ok = Effects_ReadAxis(file, value, "plane", &layer->plane_normal);
		if (!ok)
			Effects_Warn(file, value, "plane can also be random");
	}
	if (ok && (value = Effects_LayerKey(&maps, "linger")))
		ok = Effects_ReadBool(file, value, "linger", &layer->linger);
	if (ok && kind == XWA_EFFECT_LAYER_FLASH && (value = Effects_LayerKey(&maps, "max_distance_m"))) {
		XwaEffectRange distance;
		ok = Effects_ReadRangeFrom(file, value, "max_distance_m", 0.0f, &distance);
		layer->max_distance_m = distance.low;
	}
	if (ok && (value = Effects_LayerKey(&maps, "min_distance"))) {
		Effects_WarnUnknownKeys(file, value, "min_distance", XWA_EFFECT_KEYS_LENGTH,
								XWA_EFFECT_WHERE_OTHER_LENGTH);
		ok = Effects_ReadLength(file, value, "min_distance", 1, &layer->min_distance);
	}
	if (ok && (value = Effects_LayerKey(&maps, "min_screen_px"))) {
		XwaEffectRange px;
		ok = Effects_ReadRangeFrom(file, value, "min_screen_px", 0.0f, &px);
		layer->min_screen_px = px.low;
	}
	if (ok && (value = Effects_LayerKey(&maps, "when")))
		ok = Effects_ReadWhen(file, value, layer);
	if (ok && kind == XWA_EFFECT_LAYER_PARTICLES && (value = Effects_LayerKey(&maps, "emitter"))) {
		if (AeronConfigNode_Type(value) != AERON_CONFIG_MAP) {
			Effects_Warn(file, value, "emitter must be a map of emitter and particle keys");
			ok = 0;
		}
		*emitter_keys = value;
	}
	if (ok && kind == XWA_EFFECT_LAYER_VOLUME && (value = Effects_LayerKey(&maps, "fallback"))) {
		XwaEffectLayer fallback;
		ok = Effects_ReadLayer(file, value, 0, &fallback, NULL);
		if (ok)
			layer->fallback_layer = Effects_AddLayer(&fallback);
		ok = ok && layer->fallback_layer >= 0;
	}
	if (!ok) {
		Effects_Warn(file, map, "the layer is skipped");
		return 0;
	}
	/* list what a mission will need to load for it */
	if (kind == XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK)
		Effects_AddName(&s_effects.sixways, &s_effects.sixway_count, &s_effects.sixway_capacity,
						layer->asset);
	else if (kind == XWA_EFFECT_LAYER_VOLUME)
		Effects_AddName(&s_effects.volumes, &s_effects.volume_count, &s_effects.volume_capacity,
						layer->asset);
	if (kind == XWA_EFFECT_LAYER_FLAT_FLIPBOOK)
		layer->flat = Effects_AddFlat(layer->image_group > 0 ? XWA_EFFECT_FLAT_GROUP : XWA_EFFECT_FLAT_FILE,
									  layer->image_group, layer->asset);
	else if (kind == XWA_EFFECT_LAYER_VOLUME && layer->fallback_layer < 0)
		layer->flat = Effects_AddFlat(XWA_EFFECT_FLAT_VOLUME, 0, layer->asset);
	else if ((kind == XWA_EFFECT_LAYER_FLASH || kind == XWA_EFFECT_LAYER_SHOCKWAVE ||
			  kind == XWA_EFFECT_LAYER_RIBBON) &&
			 layer->image_group > 0)
		layer->flat = Effects_AddFlat(XWA_EFFECT_FLAT_GROUP, layer->image_group, "");
	return 1;
}

/* ---- effects ---- */

/* Reads a list of layers and adds the ones without mistakes to the list of all layers, one after the other.
   Returns 0 when `list` isn't a list. */
static int Effects_ReadLayers(const SourceFile* file, const AeronConfigNode* list, int* first, int* count) {
	if (AeronConfigNode_Type(list) != AERON_CONFIG_SEQUENCE) {
		Effects_Warn(file, list, "layers must be a list");
		return 0;
	}
	/* A volume's fallback and the layers of a layer's variants are added to the list of all layers as soon as
	   they're read, so read the whole list first: its layers must stay one after the other. */
	const size_t total = AeronConfigNode_SequenceCount(list);
	XwaEffectLayer* read = calloc(total ? total : 1, sizeof *read);
	const AeronConfigNode** keys = calloc(total ? total : 1, sizeof *keys);
	int kept = 0;
	for (size_t i = 0; read && keys && i < total; ++i)
		if (Effects_ReadLayer(file, AeronConfigNode_SequenceGet(list, i), 1, &read[kept], &keys[kept]))
			++kept;
	*first = s_effects.layer_count;
	*count = 0;
	for (int i = 0; i < kept; ++i) {
		const int index = Effects_AddLayer(&read[i]);
		if (index < 0)
			break;
		++*count;
		/* the layer's own emitter keys, read once both files are */
		if (keys[i] && Effects_Reserve((void**)&s_effects.own_emitters, &s_effects.own_emitter_capacity,
									   s_effects.own_emitter_count + 1, sizeof *s_effects.own_emitters)) {
			s_effects.own_emitters[s_effects.own_emitter_count].layer = index;
			s_effects.own_emitters[s_effects.own_emitter_count].keys = keys[i];
			s_effects.own_emitters[s_effects.own_emitter_count].path = file->path;
			++s_effects.own_emitter_count;
		}
	}
	free(read);
	free(keys);
	return 1;
}

/* The names that an effect's light.from takes besides the name of a light, in the order of XwaEffectLightFrom
   (`curve` is XWA_EFFECT_LIGHT_DEFINED). No light can have one of these names. */
static const char* const kLightFromNames[] = { "none", "flipbook", "volume", "curve" };

static int Effects_IsLightFromName(const char* name) {
	for (size_t i = 0; i < sizeof kLightFromNames / sizeof kLightFromNames[0]; ++i)
		if (strcmp(name, kLightFromNames[i]) == 0)
			return (int)i;
	return -1;
}

/* Reads the name of a light of the `lights` section into `out`. */
static int Effects_ReadLightName(const SourceFile* file, const AeronConfigNode* node,
								 char out[XWA_EFFECT_NAME_MAX]) {
	const char* name = AeronConfigNode_String(node, "");
	if (AeronConfigNode_Type(node) != AERON_CONFIG_STRING || !XwaNames_ValidName(name) ||
		strlen(name) >= XWA_EFFECT_NAME_MAX) {
		Effects_Warn(file, node, "a light's name is lower-case letters, digits and '_'");
		return 0;
	}
	snprintf(out, XWA_EFFECT_NAME_MAX, "%s", name);
	return 1;
}

/* Reads a light's colour, power and size: `curve`, or `power_w` with `color` and `fade`, and `radius_m` and
   `power_w_per_m`. With `curve_only`, as for an effect's `from: curve`, it needs a curve, and `power_w`,
   `color` and `fade` aren't read. The caller warns about unknown keys. */
static int Effects_ReadLightDefinition(const SourceFile* file, const AeronConfigNode* node, int curve_only,
									   XwaEffectLightDefinition* light) {
	const AeronConfigNode* curve = AeronConfigNode_MapGet(node, "curve");
	const AeronConfigNode* power = curve_only ? NULL : AeronConfigNode_MapGet(node, "power_w");
	const AeronConfigNode* color = curve_only ? NULL : AeronConfigNode_MapGet(node, "color");
	const AeronConfigNode* fade = curve_only ? NULL : AeronConfigNode_MapGet(node, "fade");
	const AeronConfigNode* value;
	memset(light, 0, sizeof *light);
	/* without a colour, the colour of the original game's particle lights: (1, 1, 0.75) in sRGB */
	light->color[0] = light->color[1] = 1.0f;
	light->color[2] = 0.522522f;
	if (!curve_only && (curve != NULL) == (power != NULL)) {
		Effects_Warn(file, node, "a light needs power_w or curve, but not both");
		return 0;
	}
	if ((value = AeronConfigNode_MapGet(node, "radius_m"))) {
		XwaEffectRange read;
		if (!Effects_ReadRangeFrom(file, value, "light.radius_m", 0.0f, &read))
			return 0;
		light->radius_m = read.low;
	}
	if ((value = AeronConfigNode_MapGet(node, "power_w_per_m"))) {
		XwaEffectRange read;
		if (!curve)
			Effects_Warn(file, value, "light.power_w_per_m needs a curve; it's ignored");
		else if (!Effects_ReadRangeFrom(file, value, "light.power_w_per_m", 0.0f, &read))
			return 0;
		else
			light->power_w_per_m = read.low;
	}
	if (!curve) {
		XwaEffectRange watts;
		if (!Effects_ReadRangeFrom(file, power, "light.power_w", 0.0f, &watts))
			return 0;
		light->power_w = watts.low;
		if (color && !Effects_ReadVector(file, color, "light.color", light->color))
			return 0;
		if (fade && !Effects_ReadBool(file, fade, "light.fade", &light->fade))
			return 0;
		return 1;
	}
	if (color || fade)
		Effects_Warn(file, node,
					 "a light with a curve takes its colour from the curve, and has no fade: "
					 "light.color and light.fade are ignored");
	const size_t count = AeronConfigNode_SequenceCount(curve);
	if (AeronConfigNode_Type(curve) != AERON_CONFIG_SEQUENCE || count < 1 || count > XWA_EFFECT_CURVE_MAX) {
		Effects_Warn(file, curve, "a light's curve is a list of 1 to %d [ms, [r, g, b], power_w]",
					 XWA_EFFECT_CURVE_MAX);
		return 0;
	}
	for (size_t i = 0; i < count; ++i) {
		const AeronConfigNode* point = AeronConfigNode_SequenceGet(curve, i);
		const AeronConfigNode* ms = AeronConfigNode_SequenceGet(point, 0);
		const AeronConfigNode* watts = AeronConfigNode_SequenceGet(point, 2);
		light->curve_ms[i] = (float)AeronConfigNode_Float(ms, -1.0);
		light->curve_power_w[i] = (float)AeronConfigNode_Float(watts, -1.0);
		if (AeronConfigNode_SequenceCount(point) != 3 || !Effects_IsNumber(ms) || !Effects_IsNumber(watts) ||
			light->curve_ms[i] < 0.0f || light->curve_power_w[i] < 0.0f ||
			(i > 0 && light->curve_ms[i] < light->curve_ms[i - 1]) ||
			!Effects_ReadVector(file, AeronConfigNode_SequenceGet(point, 1), "light.curve's colour",
								light->curve_rgb[i])) {
			Effects_Warn(file, point, "light.curve's points are [ms, [r, g, b], power_w], in order of time");
			return 0;
		}
	}
	light->curve_count = (int)count;
	return 1;
}

/* Returns whether an effect's or a variant's `light` says where the light comes from: none, a light's
   name, or `from`. If it doesn't, the light comes from the layers (Effects_LayersLight). */
static int Effects_LightSaysFrom(const AeronConfigNode* node) {
	return AeronConfigNode_Type(node) == AERON_CONFIG_STRING || AeronConfigNode_MapGet(node, "from") != NULL;
}

/* Reads an effect's or a variant's `light`: none, the name of a light of the `lights` section, or a map of
   `from` and `strength`, with the curve's keys for `from: curve`. */
static int Effects_ReadLight(const SourceFile* file, const AeronConfigNode* node, XwaEffectLight* light) {
	static const char* const keys[] = { "from", "strength", "curve", "radius_m", "power_w_per_m" };
	if (Effects_IsName(node, "none")) {
		light->from = XWA_EFFECT_LIGHT_NONE;
		return 1;
	}
	if (AeronConfigNode_Type(node) == AERON_CONFIG_STRING) {
		if (!Effects_ReadLightName(file, node, light->light_name))
			return 0;
		light->from = XWA_EFFECT_LIGHT_DEFINED;
		return 1;
	}
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Effects_Warn(file, node, "light must be none, the name of a light, or a map");
		return 0;
	}
	Effects_WarnUnknownKeys(file, node, "light", XWA_EFFECT_KEYS_EFFECT_LIGHT, XWA_EFFECT_WHERE_ANY);
	const AeronConfigNode* from = AeronConfigNode_MapGet(node, "from");
	const AeronConfigNode* value;
	int curve = 0;
	if (from) {
		const char* text = AeronConfigNode_String(from, "");
		const int is_string = AeronConfigNode_Type(from) == AERON_CONFIG_STRING;
		const int found = is_string ? Effects_IsLightFromName(text) : -1;
		if (found == XWA_EFFECT_LIGHT_DEFINED) {
			light->from = XWA_EFFECT_LIGHT_DEFINED;
			curve = 1;
		} else if (found >= 0) {
			light->from = (uint8_t)found;
		} else if (is_string && XwaNames_ValidName(text) && strlen(text) < XWA_EFFECT_NAME_MAX) {
			snprintf(light->light_name, sizeof light->light_name, "%s", text);
			light->from = XWA_EFFECT_LIGHT_DEFINED;
		} else {
			Effects_Warn(file, from,
						 "light.from must be flipbook, volume, curve, none or the name of a light");
			return 0;
		}
	}
	if ((value = AeronConfigNode_MapGet(node, "strength")) &&
		!Effects_ReadRangeFrom(file, value, "light.strength", 0.0f, &light->strength))
		return 0;
	if (curve) {
		if (!AeronConfigNode_MapGet(node, "curve")) {
			Effects_Warn(file, node,
						 "a light from a curve needs curve: a list of 1 to %d [ms, [r, g, b], power_w]",
						 XWA_EFFECT_CURVE_MAX);
			return 0;
		}
		return Effects_ReadLightDefinition(file, node, 1, &light->definition);
	}
	for (int k = 2; k < (int)(sizeof keys / sizeof keys[0]); ++k)
		if ((value = AeronConfigNode_MapGet(node, keys[k])))
			Effects_Warn(file, value, "light.%s needs from: curve; it's ignored", keys[k]);
	return 1;
}

/* When the effect's light doesn't say where it comes from: the first six-way flipbook layer, else the first
   volume layer, else none. */
/* Returns where the light of layers `first` to `first + count - 1` comes from by default: a six-way
   flipbook layer when there's one, else a volume layer, else none. */
static uint8_t Effects_LayersLight(int first, int count) {
	uint8_t from = XWA_EFFECT_LIGHT_NONE;
	for (int k = first; k < first + count; ++k) {
		if (s_effects.layers[k].kind == XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK)
			return XWA_EFFECT_LIGHT_FLIPBOOK;
		if (s_effects.layers[k].kind == XWA_EFFECT_LAYER_VOLUME)
			from = XWA_EFFECT_LIGHT_VOLUME;
	}
	return from;
}

static uint8_t Effects_DefaultLight(const XwaEffect* effect) {
	uint8_t from = XWA_EFFECT_LIGHT_NONE;
	for (int v = effect->first_variant; v < effect->first_variant + effect->variant_count; ++v) {
		const XwaEffectVariant* variant = &s_effects.variants[v];
		const uint8_t layers = Effects_LayersLight(variant->first_layer, variant->layer_count);
		if (layers == XWA_EFFECT_LIGHT_FLIPBOOK)
			return layers;
		if (layers == XWA_EFFECT_LIGHT_VOLUME)
			from = layers;
	}
	return from;
}

static int Effects_AddVariant(const XwaEffectVariant* variant) {
	if (!Effects_Reserve((void**)&s_effects.variants, &s_effects.variant_capacity,
						 s_effects.variant_count + 1, sizeof *s_effects.variants))
		return 0;
	s_effects.variants[s_effects.variant_count++] = *variant;
	return 1;
}

static int Effects_ReadEffectName(const SourceFile* file, const AeronConfigNode* node, const char* key,
								  char out[XWA_EFFECT_NAME_MAX]);

/* Reads an effect's `while_dying`: a list of {effect, rate_per_s, count, delay_ms, spread, offset, motion}.
   The effect names become indices once both files are read. A wrong entry is skipped. */
static void Effects_ReadDyingEntries(const SourceFile* file, const AeronConfigNode* node, const char* name,
									 XwaEffect* effect) {
	effect->first_dying_entry = s_effects.dying_entry_count;
	effect->dying_entry_count = 0;
	if (AeronConfigNode_Type(node) != AERON_CONFIG_SEQUENCE) {
		Effects_Warn(file, node, "effect %s: while_dying must be a list of entries; it's ignored", name);
		return;
	}
	for (size_t i = 0; i < AeronConfigNode_SequenceCount(node); ++i) {
		const AeronConfigNode* item = AeronConfigNode_SequenceGet(node, i);
		const AeronConfigNode* value;
		XwaEffectDyingEntry entry;
		memset(&entry, 0, sizeof entry);
		entry.effect = XWA_EFFECT_NONE;
		entry.path = file->path;
		entry.line = Effects_Line(item);
		entry.node = item;
		if (AeronConfigNode_Type(item) != AERON_CONFIG_MAP ||
			!(value = AeronConfigNode_MapGet(item, "effect"))) {
			Effects_Warn(file, item, "effect %s: a while_dying entry needs effect; it's skipped", name);
			continue;
		}
		entry.effect_node = value;
		Effects_WarnUnknownKeys(file, item, "a while_dying entry", XWA_EFFECT_KEYS_DYING_ENTRY,
								XWA_EFFECT_WHERE_ANY);
		int ok = Effects_ReadEffectName(file, value, "while_dying's effect", entry.effect_name);
		if (ok && (value = AeronConfigNode_MapGet(item, "spread")))
			ok = Effects_ReadSpread(file, value, &entry.place);
		if (ok && (value = AeronConfigNode_MapGet(item, "offset"))) {
			ok = Effects_ReadOffset(file, value, &entry.place);
			if (ok && entry.place.offset_axis == XWA_EFFECT_AXIS_CAMERA) {
				Effects_Warn(file, value, "while_dying's offset can't be along the camera");
				ok = 0;
			}
		}
		if (ok && (value = AeronConfigNode_MapGet(item, "motion")))
			ok = Effects_ReadMotion(file, value, &entry.place);
		if (ok && (value = AeronConfigNode_MapGet(item, "rate_per_s"))) {
			/* a number, or {start, end} */
			XwaEffectRange start, end;
			if (AeronConfigNode_Type(value) == AERON_CONFIG_MAP) {
				const AeronConfigNode* at_start = AeronConfigNode_MapGet(value, "start");
				const AeronConfigNode* at_end = AeronConfigNode_MapGet(value, "end");
				Effects_WarnUnknownKeys(file, value, "rate_per_s", XWA_EFFECT_KEYS_RATE,
										XWA_EFFECT_WHERE_ANY);
				ok = at_start && at_end &&
					 Effects_ReadRangeFrom(file, at_start, "rate_per_s.start", 0.0f, &start) &&
					 Effects_ReadRangeFrom(file, at_end, "rate_per_s.end", 0.0f, &end);
				if (!at_start || !at_end)
					Effects_Warn(file, value, "rate_per_s must be a number or {start, end}");
			} else {
				ok = Effects_ReadRangeFrom(file, value, "rate_per_s", 0.0f, &start);
				end = start;
			}
			entry.rate_start = start.low, entry.rate_end = end.low;
		}
		if (ok && (value = AeronConfigNode_MapGet(item, "count"))) {
			ok = Effects_ReadRangeFrom(file, value, "count", 0.0f, &entry.count);
			entry.count.low = floorf(entry.count.low), entry.count.high = floorf(entry.count.high);
		}
		if (ok && (value = AeronConfigNode_MapGet(item, "delay_ms")))
			ok = Effects_ReadRangeFrom(file, value, "delay_ms", 0.0f, &entry.delay_ms);
		if (!ok) {
			Effects_Warn(file, item, "effect %s: that while_dying entry is skipped", name);
			continue;
		}
		if (!(entry.rate_start > 0.0f) && !(entry.rate_end > 0.0f) && !(entry.count.high > 0.0f)) {
			Effects_Warn(file, item,
						 "effect %s: a while_dying entry with no rate_per_s or count starts nothing; "
						 "it's skipped",
						 name);
			continue;
		}
		if (!Effects_Reserve((void**)&s_effects.dying_entries, &s_effects.dying_entry_capacity,
							 s_effects.dying_entry_count + 1, sizeof *s_effects.dying_entries))
			return;
		s_effects.dying_entries[s_effects.dying_entry_count++] = entry;
		++effect->dying_entry_count;
	}
}

/* Returns whether no layer of `variant` ever ends: each one loops, or is an emitter that emits as long as
   its effect is alive. A layer of variants counts as looping when all its variants do. */
static int Effects_OnlyLoops(const XwaEffectVariant* variant) {
	for (int k = variant->first_layer; k < variant->first_layer + variant->layer_count; ++k) {
		const XwaEffectLayer* layer = &s_effects.layers[k];
		if (layer->kind == XWA_EFFECT_LAYER_VARIANTS) {
			for (int v = layer->first_variant; v < layer->first_variant + layer->variant_count; ++v)
				if (!Effects_OnlyLoops(&s_effects.variants[v]))
					return 0;
			continue;
		}
		if (layer->kind == XWA_EFFECT_LAYER_PARTICLES) {
			const XwaEffectEmitter* emitter = XwaEffects_Emitter(layer->emitter);
			if (!emitter || !(emitter->emit_whole_life || !emitter->has_emit_ms))
				return 0;
			continue;
		}
		/* a ribbon grows for as long as its effect lasts */
		if (layer->kind == XWA_EFFECT_LAYER_RIBBON)
			continue;
		if (!layer->loop || (layer->kind == XWA_EFFECT_LAYER_FLAT_FLIPBOOK && layer->has_duration))
			return 0;
	}
	return 1;
}

/* Reads effect `name`. It replaces an effect of the same name that was read before, from the stock file. */
static void Effects_ReadEffect(const SourceFile* file, const char* name, const AeronConfigNode* node) {
	if (!XwaNames_ValidName(name) || strlen(name) >= XWA_EFFECT_NAME_MAX) {
		Effects_Warn(file, node,
					 "the effect name %s must be lower-case letters, digits and '_'; it's skipped", name);
		return;
	}
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Effects_Warn(file, node, "effect %s must be a map; it's skipped", name);
		return;
	}
	Effects_WarnUnknownKeys(file, node, "an effect", XWA_EFFECT_KEYS_EFFECT, XWA_EFFECT_WHERE_ANY);
	XwaEffect effect;
	memset(&effect, 0, sizeof effect);
	snprintf(effect.name, sizeof effect.name, "%s", name);
	effect.light.strength.low = effect.light.strength.high = 1.0f;
	const AeronConfigNode* layers = AeronConfigNode_MapGet(node, "layers");
	const AeronConfigNode* variants = AeronConfigNode_MapGet(node, "variants");
	const AeronConfigNode* light = AeronConfigNode_MapGet(node, "light");
	const AeronConfigNode* lifetime = AeronConfigNode_MapGet(node, "lifetime_ms");
	const AeronConfigNode* while_dying = AeronConfigNode_MapGet(node, "while_dying");
	if ((layers && variants) || (!layers && !variants && !while_dying)) {
		Effects_Warn(file, node, "effect %s needs layers or variants, not both, or while_dying; it's skipped",
					 name);
		return;
	}
	if (lifetime && Effects_IsName(lifetime, "flipbook")) {
		effect.lifetime_flipbook = 1;
	} else if (lifetime) {
		if (AeronConfigNode_Type(lifetime) == AERON_CONFIG_STRING) {
			Effects_Warn(file, lifetime, "lifetime_ms must be a number, a range [low, high] or flipbook");
			Effects_Warn(file, node, "effect %s is skipped", name);
			return;
		}
		if (!Effects_ReadRangeFrom(file, lifetime, "lifetime_ms", 1.0f, &effect.lifetime_ms)) {
			Effects_Warn(file, node, "effect %s is skipped", name);
			return;
		}
		effect.has_lifetime = 1;
	}
	if (light && !Effects_ReadLight(file, light, &effect.light)) {
		Effects_Warn(file, node, "effect %s is skipped", name);
		return;
	}
	if (layers) {
		XwaEffectVariant variant;
		memset(&variant, 0, sizeof variant);
		variant.weight = 1.0f;
		variant.node = node;
		if (!Effects_ReadLayers(file, layers, &variant.first_layer, &variant.layer_count))
			return;
		/* after its layers, whose own variants come first in the list */
		effect.first_variant = s_effects.variant_count;
		if (Effects_AddVariant(&variant))
			effect.variant_count = 1;
	} else if (variants) {
		char what[XWA_EFFECT_NAME_MAX + 16];
		snprintf(what, sizeof what, "effect %s", name);
		(void)Effects_ReadVariants(file, variants, what, 1, &effect.first_variant, &effect.variant_count);
	}
	if (while_dying)
		Effects_ReadDyingEntries(file, while_dying, name, &effect);
	if ((layers || variants) && effect.variant_count == 0) {
		Effects_Warn(file, node, "effect %s has no variant left; it's skipped", name);
		return;
	}
	if (!layers && !variants && effect.dying_entry_count == 0) {
		Effects_Warn(file, node, "effect %s has no while_dying entry left; it's skipped", name);
		return;
	}
	effect.path = file->path;
	effect.line = Effects_Line(node);
	effect.node = node;
	effect.light.node = light;
	if (!light || !Effects_LightSaysFrom(light))
		effect.light.from = Effects_DefaultLight(&effect);
	/* The replaced effect's variants and layers stay in their lists, unused. */
	const int replaced = XwaEffects_Find(name);
	if (replaced >= 0) {
		s_effects.effects[replaced] = effect;
		return;
	}
	if (Effects_Reserve((void**)&s_effects.effects, &s_effects.effect_capacity, s_effects.effect_count + 1,
						sizeof *s_effects.effects))
		s_effects.effects[s_effects.effect_count++] = effect;
}

/* Warns when effect `index` would never end as an explosion's effect: every layer of one of its variants
   loops, and it has no lifetime_ms. As a dying craft's effect, its loops end when the craft blows up. */
static void Effects_WarnIfEndless(uint16_t index) {
	const XwaEffect* effect = XwaEffects_Effect(index);
	if (!effect || effect->has_lifetime || effect->lifetime_flipbook)
		return;
	for (int v = 0; v < effect->variant_count; ++v)
		if (Effects_OnlyLoops(&s_effects.variants[effect->first_variant + v])) {
			Effects_WarnAt(effect->path, effect->line, effect->node,
						   "effect %s: every layer of a variant loops, so as an explosion's effect it needs "
						   "lifetime_ms. Without it, the explosion lasts as long as the game's images.",
						   effect->name);
			return;
		}
}

static void Effects_CheckOne(uint16_t effect, uint8_t* checked) {
	if (effect < s_effects.effect_count && !checked[effect]) {
		checked[effect] = 1;
		Effects_WarnIfEndless(effect);
	}
}

/* Warns about each effect of rule table `table` that would never end; `checked` marks those already seen. */
static void Effects_CheckEndless(const RuleTable* table, uint8_t* checked) {
	Effects_CheckOne(table->default_effect, checked);
	for (int i = 0; i < GENUS_COUNT; ++i)
		Effects_CheckOne(table->by_genus[i], checked);
	for (int i = 0; i < table->type_count; ++i)
		Effects_CheckOne(table->by_type[i].effect, checked);
	for (int i = 0; i < table->weapon_count; ++i)
		Effects_CheckOne(table->by_weapon[i].effect, checked);
}

/* ---- rules ---- */

static void Effects_FreeNamedTable(NamedRuleTable* table) {
	free(table->by_type);
	free(table->by_weapon);
	memset(table, 0, sizeof *table);
}

/* Reads the effect name of a rule entry: an effect, or `none`. */
static int Effects_ReadEffectName(const SourceFile* file, const AeronConfigNode* node, const char* key,
								  char out[XWA_EFFECT_NAME_MAX]) {
	const char* name =
		AeronConfigNode_Type(node) == AERON_CONFIG_STRING ? AeronConfigNode_String(node, NULL) : NULL;
	if (!name || strlen(name) >= XWA_EFFECT_NAME_MAX) {
		Effects_Warn(file, node, "%s must name an effect, or none", key);
		return 0;
	}
	snprintf(out, XWA_EFFECT_NAME_MAX, "%s", name);
	return 1;
}

/* Reads a map of names (genera, object types or weapons) to effects. */
static void Effects_ReadNamedEntries(const SourceFile* file, const AeronConfigNode* node,
									 const XwaNameTable* names, const char* key, NamedEntry** out,
									 int* count) {
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Effects_Warn(file, node, "%s must be a map of names to effects", key);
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
			char message[1536];
			XwaNames_FormatUnknown(names, key, name, message, sizeof message);
			Effects_Warn(file, value, "%s", message);
			continue;
		}
		if (!Effects_ReadEffectName(file, value, key, (*out)[*count].effect))
			continue;
		(*out)[*count].node = value;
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

/* The keys that each kind of rule takes (XwaEffectKeys XWA_EFFECT_KEYS_RULE). */
static const struct {
	uint32_t where;
	uint8_t genus_and_type, weapon, unplaced;
	int shielded_mode; /* the kind of its `shielded` part, or -1 when it has none */
	const char* what;  /* for messages */
} RULE_READ_MODES[] = {
	[RULE_READ_CAUSE] = { XWA_EFFECT_WHERE_CAUSE_RULE, 1, 1, 1, RULE_READ_SHIELDED, "a rule" },
	[RULE_READ_SHIELDED] = { XWA_EFFECT_WHERE_SHIELDED_RULE, 1, 1, 0, -1, "shielded" },
	[RULE_READ_DYING] = { XWA_EFFECT_WHERE_DYING_RULE, 1, 0, 0, -1, "a rule" },
	[RULE_READ_MODEL] = { XWA_EFFECT_WHERE_MODEL_RULE, 0, 1, 0, RULE_READ_MODEL_SHIELDED,
						  "a model's effect" },
	[RULE_READ_MODEL_SHIELDED] = { XWA_EFFECT_WHERE_MODEL_SHIELDED, 0, 1, 0, -1, "shielded" },
	[RULE_READ_MODEL_DYING] = { XWA_EFFECT_WHERE_MODEL_DYING, 0, 0, 0, -1, "a model's effect" },
};

/* Reads a rule of kind `mode`: an effect name, or a map. The map of a cause's rule can also have `shielded`,
   a rule of its own, and `draw_dropped`. */
static void Effects_ReadRule(const SourceFile* file, const AeronConfigNode* node, const char* cause, int mode,
							 NamedCauseRules* rules, NamedRuleTable* table) {
	const int shielded_mode = RULE_READ_MODES[mode].shielded_mode;
	memset(table, 0, sizeof *table);
	if (AeronConfigNode_Type(node) == AERON_CONFIG_STRING) {
		(void)Effects_ReadEffectName(file, node, cause, table->default_effect);
		table->default_node = node;
		return;
	}
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Effects_Warn(file, node, "the rule for %s must be an effect name or a map", cause);
		return;
	}
	Effects_WarnUnknownKeys(file, node, RULE_READ_MODES[mode].what, XWA_EFFECT_KEYS_RULE,
							RULE_READ_MODES[mode].where);
	const AeronConfigNode* value;
	if ((value = AeronConfigNode_MapGet(node, "default"))) {
		(void)Effects_ReadEffectName(file, value, "default", table->default_effect);
		table->default_node = value;
	}
	if (RULE_READ_MODES[mode].genus_and_type && (value = AeronConfigNode_MapGet(node, "genus"))) {
		NamedEntry* genus = NULL;
		int count = 0;
		Effects_ReadNamedEntries(file, value, &g_xwaGenusNames, "genus", &genus, &count);
		for (int i = 0; i < count; ++i) {
			memcpy(table->by_genus[genus[i].value], genus[i].effect, XWA_EFFECT_NAME_MAX);
			table->genus_nodes[genus[i].value] = genus[i].node;
		}
		free(genus);
	}
	if (RULE_READ_MODES[mode].genus_and_type && (value = AeronConfigNode_MapGet(node, "type")))
		Effects_ReadNamedEntries(file, value, &g_xwaObjectTypeNames, "type", &table->by_type,
								 &table->type_count);
	if (RULE_READ_MODES[mode].weapon && (value = AeronConfigNode_MapGet(node, "weapon")))
		Effects_ReadNamedEntries(file, value, &g_xwaWeaponTypeNames, "weapon", &table->by_weapon,
								 &table->weapon_count);
	if (shielded_mode >= 0 && (value = AeronConfigNode_MapGet(node, "shielded"))) {
		Effects_ReadRule(file, value, "shielded", shielded_mode, rules, &rules->shielded);
		rules->has_shielded = 1;
	}
	if (RULE_READ_MODES[mode].unplaced && (value = AeronConfigNode_MapGet(node, "draw_dropped")))
		(void)Effects_ReadBool(file, value, "draw_dropped", &rules->unplaced);
}

/* Reads the `rules` map. A cause's rule replaces the one read before for it, from the stock file. */
static void Effects_ReadRules(const SourceFile* file, const AeronConfigNode* node) {
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Effects_Warn(file, node, "rules must be a map of causes");
		return;
	}
	for (size_t i = 0; i < AeronConfigNode_MapCount(node); ++i) {
		const char* cause_name = AeronConfigNode_MapKeyAt(node, i);
		const AeronConfigNode* value = AeronConfigNode_MapValueAt(node, i);
		int cause = Effects_StateRule(cause_name);
		for (int c = 0; c < XWA_EFFECT_CAUSE_COUNT && cause < 0; ++c)
			if (strcmp(XwaEffectCause_Name(c), cause_name) == 0)
				cause = c;
		if (cause < 0) {
			Effects_Warn(file, value, "%s isn't a cause, dying or chaff; it's ignored", cause_name);
			continue;
		}
		NamedCauseRules* rules = file->uses_stock_names ? &s_stockNamedRules[cause] : &s_namedRules[cause];
		Effects_FreeNamedTable(&rules->rule);
		Effects_FreeNamedTable(&rules->shielded);
		memset(rules, 0, sizeof *rules);
		rules->present = 1;
		rules->unplaced = 1;
		snprintf(rules->path, sizeof rules->path, "%s", file->path);
		rules->line = Effects_Line(value);
		Effects_ReadRule(file, value, cause_name, cause >= RULE_DYING ? RULE_READ_DYING : RULE_READ_CAUSE,
						 rules, &rules->rule);
	}
}

/* The index of the effect that a rule names. An empty name means the rule gives nothing. */
/* Returns the index of the effect named `name` for a rule, or XWA_EFFECT_HIDDEN for `none`. Returns
   XWA_EFFECT_NONE for no name, and for an unknown name after a warning. `node` is where the name is in the
   file, or NULL. */
static uint16_t Effects_EffectIndex(const NamedCauseRules* rules, const char* name,
									const AeronConfigNode* node) {
	if (!name[0])
		return XWA_EFFECT_NONE;
	if (strcmp(name, "none") == 0)
		return XWA_EFFECT_HIDDEN;
	const int found = XwaEffects_Find(name);
	if (found < 0) {
		Effects_WarnAt(rules->path, node ? Effects_Line(node) : rules->line, node,
					   "there's no effect named %s; that part of the rule is ignored", name);
		return XWA_EFFECT_NONE;
	}
	return (uint16_t)found;
}

/* Turns the effect names of a rule into effect indices. */
static void Effects_ResolveRule(const NamedCauseRules* rules, const NamedRuleTable* named, RuleTable* table) {
	table->default_effect = Effects_EffectIndex(rules, named->default_effect, named->default_node);
	for (int i = 0; i < GENUS_COUNT; ++i)
		table->by_genus[i] = Effects_EffectIndex(rules, named->by_genus[i], named->genus_nodes[i]);
	table->by_type = calloc(named->type_count ? (size_t)named->type_count : 1, sizeof *table->by_type);
	table->by_weapon =
		calloc(named->weapon_count ? (size_t)named->weapon_count : 1, sizeof *table->by_weapon);
	for (int i = 0; table->by_type && i < named->type_count; ++i)
		table->by_type[table->type_count++] =
			(RuleEntry) { named->by_type[i].value,
						  Effects_EffectIndex(rules, named->by_type[i].effect, named->by_type[i].node) };
	for (int i = 0; table->by_weapon && i < named->weapon_count; ++i)
		table->by_weapon[table->weapon_count++] =
			(RuleEntry) { named->by_weapon[i].value,
						  Effects_EffectIndex(rules, named->by_weapon[i].effect, named->by_weapon[i].node) };
}

/* Turns a cause's rule, as read, into effect indices. */
static void Effects_ResolveCause(const NamedCauseRules* named, CauseRules* rules) {
	rules->present = 1;
	rules->unplaced = named->unplaced;
	rules->has_shielded = named->has_shielded;
	Effects_ResolveRule(named, &named->rule, &rules->rule);
	if (named->has_shielded)
		Effects_ResolveRule(named, &named->shielded, &rules->shielded);
}

/* ---- loading ---- */

/* ---- emitters ---- */

static void Effects_SetRange(XwaEffectRange* range, float value) { range->low = range->high = value; }

static void Effects_SetLookDefaults(XwaEffectEmitter* emitter) {
	emitter->look_kind = XWA_EFFECT_LOOK_NONE;
	emitter->look_count = 0;
	memset(emitter->look_assets, 0, sizeof emitter->look_assets);
	memset(emitter->look_groups, 0, sizeof emitter->look_groups);
	emitter->look_loop = 0;
	emitter->loop_from_ms = emitter->loop_to_ms = 0.0f;
	for (int c = 0; c < 3; ++c)
		emitter->smoke_tint[c] = emitter->fire_tint[c] = 1.0f;
	emitter->smoke_lighting = 1.0f;
	emitter->fire_ramp_count = 0;
	emitter->mirror = XWA_EFFECT_MIRROR_NO;
}

static void Effects_SetEmitterDefaults(XwaEffectEmitter* emitter) {
	memset(emitter, 0, sizeof *emitter);
	Effects_SetLookDefaults(emitter);
	emitter->direction = XWA_EFFECT_EMIT_RANDOM;
	Effects_SetRange(&emitter->cone_degrees, 180.0f);
	emitter->spread_axis = XWA_EFFECT_AXIS_NORMAL;
	Effects_SetRange(&emitter->max_alive, 100.0f);
	Effects_SetRange(&emitter->inherit_velocity, 1.0f);
	Effects_SetRange(&emitter->lifetime_ms, 1000.0f);
	Effects_SetRange(&emitter->size_start_m, 1.0f);
	Effects_SetRange(&emitter->size_end_m, 1.0f);
	Effects_SetRange(&emitter->size_power, 1.0f);
	Effects_SetRange(&emitter->opacity_start, 1.0f);
	Effects_SetRange(&emitter->opacity_end, 1.0f);
	for (int c = 0; c < 3; ++c) {
		Effects_SetRange(&emitter->color_start[c], 1.0f);
		Effects_SetRange(&emitter->color_end[c], 1.0f);
	}
	Effects_SetRange(&emitter->fire_start, 1.0f);
	Effects_SetRange(&emitter->fire_end, 1.0f);
	emitter->size_same = emitter->opacity_same = emitter->color_same = emitter->fire_same = 1;
	emitter->random_roll = 1;
	Effects_SetRange(&emitter->play_rate, 1.0f);
	emitter->trail = -1;
}

/* Finds the emitter named `name` and returns its index, or -1. */
static int Effects_FindEmitter(const char* name) {
	for (int i = 0; name && name[0] && i < s_effects.emitter_count; ++i)
		if (strcmp(s_effects.emitters[i].name, name) == 0)
			return i;
	return -1;
}

/* Reads choice `index` of an emitter's look: a flipbook's name or an image group, and its kind. Returns 0
   after a warning. */
static int Effects_ReadLookChoice(const SourceFile* file, const AeronConfigNode* node,
								  XwaEffectEmitter* emitter, int index, XwaEffectFlipbookKind* kind) {
	return Effects_ReadFlipbook(file, node, "the look is left out", emitter->look_assets[index],
								sizeof emitter->look_assets[index], &emitter->look_groups[index], kind);
}

/* Counts the choices of an emitter's look that are image groups. The others are flipbook files, which have
   times. */
static int Effects_LookGroups(const XwaEffectEmitter* emitter) {
	int groups = 0;
	for (int c = 0; c < emitter->look_count; ++c)
		groups += emitter->look_groups[c] > 0;
	return groups;
}

/* Reads an emitter's `look`: none, or {flipbook: NAME or GROUP, ...}. A list of up to XWA_EFFECT_LOOK_CHOICES
   names or groups gives each copy of the layer one of them. The first choice gives the look's kind: its
   choices are all six-way flipbooks, or all flat flipbooks and image groups, and the others are left out. It
   replaces the whole look. */
static int Effects_ReadLook(const SourceFile* file, const AeronConfigNode* node, XwaEffectEmitter* emitter) {
	Effects_SetLookDefaults(emitter);
	if (Effects_IsName(node, "none"))
		return 1;
	const AeronConfigNode* flipbooks = AeronConfigNode_MapGet(node, "flipbook");
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP || !flipbooks) {
		Effects_Warn(file, node, "look must be none or {flipbook: NAME or GROUP}");
		return 0;
	}
	const int list = AeronConfigNode_Type(flipbooks) == AERON_CONFIG_SEQUENCE;
	const size_t count = list ? AeronConfigNode_SequenceCount(flipbooks) : 1;
	if (count < 1 || count > XWA_EFFECT_LOOK_CHOICES) {
		Effects_Warn(file, flipbooks, "look.flipbook takes a list of 1 to %d", XWA_EFFECT_LOOK_CHOICES);
		return 0;
	}
	XwaEffectFlipbookKind look = XWA_EFFECT_FLIPBOOK_MISSING;
	int kept = 0;
	for (size_t i = 0; i < count; ++i) {
		const AeronConfigNode* choice = list ? AeronConfigNode_SequenceGet(flipbooks, i) : flipbooks;
		XwaEffectFlipbookKind kind;
		if (!Effects_ReadLookChoice(file, choice, emitter, kept, &kind))
			return 0;
		if (look == XWA_EFFECT_FLIPBOOK_MISSING)
			look = kind;
		if (kind != look) {
			Effects_Warn(
				file, choice,
				"a look's flipbooks must be all six-way, or all flat and image groups, like its first "
				"one; this one is left out");
			continue;
		}
		++kept;
	}
	emitter->look_count = kept;
	const int sixway = look == XWA_EFFECT_FLIPBOOK_SIXWAY;
	emitter->look_kind = sixway ? XWA_EFFECT_LOOK_SIXWAY_FLIPBOOK : XWA_EFFECT_LOOK_FLAT_FLIPBOOK;
	Effects_WarnUnknownKeys(file, node, sixway ? "a look of six-way flipbooks" : "a look of flat flipbooks",
							XWA_EFFECT_KEYS_LOOK,
							sixway ? XWA_EFFECT_WHERE_SIXWAY_LOOK : XWA_EFFECT_WHERE_FLAT_LOOK);
	const AeronConfigNode* value;
	if ((value = AeronConfigNode_MapGet(node, "loop"))) {
		/* an image group loops all its pictures; a flipbook with times can loop a stretch */
		if ((!sixway && Effects_LookGroups(emitter) > 0) ||
			AeronConfigNode_Type(value) == AERON_CONFIG_BOOL) {
			if (!Effects_ReadBool(file, value, "look.loop", &emitter->look_loop))
				return 0;
		} else {
			/* {from_ms, to_ms}: the particles cross-fade from the end to the start, without a blend */
			XwaEffectLayer loop;
			memset(&loop, 0, sizeof loop);
			if (!Effects_ReadLoop(file, value, &loop))
				return 0;
			if (loop.loop_blend_ms > 0.0f)
				Effects_Warn(file, value, "a look's loop has no blend; blend_ms is ignored");
			emitter->look_loop = loop.loop;
			emitter->loop_from_ms = loop.loop_from_ms, emitter->loop_to_ms = loop.loop_to_ms;
		}
	}
	if ((value = AeronConfigNode_MapGet(node, "mirror"))) {
		if (Effects_IsName(value, "random"))
			emitter->mirror = XWA_EFFECT_MIRROR_RANDOM;
		else if (!Effects_ReadBool(file, value, "look.mirror", &emitter->mirror))
			return 0;
	}
	if (!sixway)
		return 1;
	if ((value = AeronConfigNode_MapGet(node, "smoke_tint")) &&
		!Effects_ReadVector(file, value, "look.smoke_tint", emitter->smoke_tint))
		return 0;
	if ((value = AeronConfigNode_MapGet(node, "fire_tint")) &&
		!Effects_ReadVector(file, value, "look.fire_tint", emitter->fire_tint))
		return 0;
	if ((value = AeronConfigNode_MapGet(node, "smoke_lighting"))) {
		XwaEffectRange lighting;
		if (!Effects_ReadRangeFrom(file, value, "look.smoke_lighting", 0.0f, &lighting))
			return 0;
		emitter->smoke_lighting = lighting.low;
	}
	if ((value = AeronConfigNode_MapGet(node, "fire_ramp"))) {
		XwaEffectLayer ramp;
		memset(&ramp, 0, sizeof ramp);
		if (!Effects_ReadFireRamp(file, value, &ramp))
			return 0;
		emitter->fire_ramp_count = ramp.fire_ramp_count;
		memcpy(emitter->fire_ramp_at, ramp.fire_ramp_at, sizeof emitter->fire_ramp_at);
		memcpy(emitter->fire_ramp_color, ramp.fire_ramp_color, sizeof emitter->fire_ramp_color);
	}
	return 1;
}

/* Reads a value over a particle's life: {start, end}, with `power` too for a size, or one value for both
   (`same`). */
static int Effects_ReadStartEnd(const SourceFile* file, const AeronConfigNode* node, const char* key,
								float min, XwaEffectRange* start, XwaEffectRange* end, XwaEffectRange* power,
								uint8_t* same) {
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		if (!Effects_ReadRangeFrom(file, node, key, min, start))
			return 0;
		*end = *start;
		*same = 1;
		return 1;
	}
	const AeronConfigNode* at_start = AeronConfigNode_MapGet(node, "start");
	const AeronConfigNode* at_end = AeronConfigNode_MapGet(node, "end");
	const AeronConfigNode* at_power = AeronConfigNode_MapGet(node, "power");
	Effects_WarnUnknownKeys(file, node, key, XWA_EFFECT_KEYS_START_END,
							power ? XWA_EFFECT_WHERE_SIZE_OVER_LIFE : XWA_EFFECT_WHERE_OTHER_OVER_LIFE);
	if (!at_start || !at_end) {
		Effects_Warn(file, node, "%s must be a number or {start, end}", key);
		return 0;
	}
	if (!Effects_ReadRangeFrom(file, at_start, key, min, start) ||
		!Effects_ReadRangeFrom(file, at_end, key, min, end))
		return 0;
	if (power) {
		Effects_SetRange(power, 1.0f);
		if (at_power && !Effects_ReadRangeFrom(file, at_power, key, 0.0f, power))
			return 0;
	}
	*same = 0;
	return 1;
}

/* A flat look's `color`: [r, g, b], or {start: [r, g, b], end: [r, g, b]}. */

/* Reads an emitter's `light`: none, the name of a light of the `lights` section, or a light of its own.
   With none, a particles layer's `emitter` keys can turn off its emitter's light. */
static int Effects_ReadEmitterLight(const SourceFile* file, const AeronConfigNode* node,
									XwaEffectEmitter* emitter) {
	if (Effects_IsName(node, "none")) {
		emitter->light_name[0] = '\0';
		emitter->has_light = 0;
		return 1;
	}
	if (AeronConfigNode_Type(node) == AERON_CONFIG_STRING) {
		if (!Effects_ReadLightName(file, node, emitter->light_name))
			return 0;
		emitter->has_light = 1;
		return 1;
	}
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Effects_Warn(file, node, "light must be none, the name of a light, or a light of its own");
		return 0;
	}
	Effects_WarnUnknownKeys(file, node, "light", XWA_EFFECT_KEYS_LIGHT, XWA_EFFECT_WHERE_ANY);
	if (!Effects_ReadLightDefinition(file, node, 0, &emitter->light))
		return 0;
	emitter->light_name[0] = '\0';
	emitter->has_light = 1;
	return 1;
}

static int Effects_ReadColors(const SourceFile* file, const AeronConfigNode* node,
							  XwaEffectEmitter* emitter) {
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		if (!Effects_ReadColor(file, node, "color", emitter->color_start))
			return 0;
		memcpy(emitter->color_end, emitter->color_start, sizeof emitter->color_end);
		emitter->color_same = 1;
		return 1;
	}
	const AeronConfigNode* at_start = AeronConfigNode_MapGet(node, "start");
	const AeronConfigNode* at_end = AeronConfigNode_MapGet(node, "end");
	Effects_WarnUnknownKeys(file, node, "color", XWA_EFFECT_KEYS_START_END, XWA_EFFECT_WHERE_OTHER_OVER_LIFE);
	if (!at_start || !at_end) {
		Effects_Warn(file, node, "color must be [r, g, b] or {start, end}");
		return 0;
	}
	if (!Effects_ReadColor(file, at_start, "color.start", emitter->color_start) ||
		!Effects_ReadColor(file, at_end, "color.end", emitter->color_end))
		return 0;
	emitter->color_same = 0;
	return 1;
}

/* Reads the emitter and particle keys of `map` into `emitter`; the keys it doesn't have keep their values.
   Returns 0, after a warning, when one has a wrong value. */
static int Effects_ReadEmitterKeys(const SourceFile* file, const AeronConfigNode* map,
								   XwaEffectEmitter* emitter) {
	Effects_WarnUnknownKeys(file, map, "an emitter", XWA_EFFECT_KEYS_EMITTER, XWA_EFFECT_WHERE_ANY);
	const AeronConfigNode* value;
	int ok = 1;
	if ((value = AeronConfigNode_MapGet(map, "look")))
		ok = Effects_ReadLook(file, value, emitter);
	if (ok && (value = AeronConfigNode_MapGet(map, "offset_m")))
		ok = Effects_ReadVector(file, value, "offset_m", emitter->offset_m);
	if (ok && (value = AeronConfigNode_MapGet(map, "direction"))) {
		if (Effects_IsName(value, "random")) {
			emitter->direction = XWA_EFFECT_EMIT_RANDOM;
		} else if (Effects_IsName(value, "normal")) {
			emitter->direction = XWA_EFFECT_EMIT_NORMAL;
		} else {
			ok = Effects_ReadVector(file, value, "direction", emitter->direction_vector);
			emitter->direction = XWA_EFFECT_EMIT_VECTOR;
			if (!ok)
				Effects_Warn(file, value, "direction can also be normal or random");
		}
	}
	if (ok && (value = AeronConfigNode_MapGet(map, "cone_degrees"))) {
		/* a number, or a pair [a, b]: up to a up or down, then up to b sideways */
		if (AeronConfigNode_Type(value) == AERON_CONFIG_SEQUENCE) {
			XwaEffectRange pair;
			ok = Effects_ReadRangeFrom(file, value, "cone_degrees", 0.0f, &pair);
			emitter->cone_pair = 1;
			emitter->cone_pair_degrees[0] =
				(float)AeronConfigNode_Float(AeronConfigNode_SequenceGet(value, 0), 0.0);
			emitter->cone_pair_degrees[1] =
				(float)AeronConfigNode_Float(AeronConfigNode_SequenceGet(value, 1), 0.0);
			ok = ok && emitter->cone_pair_degrees[0] <= 180.0f && emitter->cone_pair_degrees[1] <= 180.0f;
		} else {
			ok = Effects_ReadRangeFrom(file, value, "cone_degrees", 0.0f, &emitter->cone_degrees) &&
				 emitter->cone_degrees.high <= 180.0f;
			emitter->cone_pair = 0;
		}
		if (!ok)
			Effects_Warn(file, value, "cone_degrees must be 0 to 180, or a pair [a, b] of those");
	}
	if (ok && (value = AeronConfigNode_MapGet(map, "spread"))) {
		XwaEffectLayer spread;
		memset(&spread, 0, sizeof spread);
		ok = Effects_ReadSpread(file, value, &spread);
		if (ok && spread.spread != XWA_EFFECT_SPREAD_SPHERE && spread.spread != XWA_EFFECT_SPREAD_DISC) {
			Effects_Warn(file, value, "an emitter's spread is a sphere or a disc");
			ok = 0;
		}
		emitter->spread = spread.spread, emitter->spread_axis = spread.spread_axis;
		emitter->spread_length = spread.spread_length;
	}
	if (ok && (value = AeronConfigNode_MapGet(map, "burst"))) {
		ok = Effects_ReadRangeFrom(file, value, "burst", 0.0f, &emitter->burst);
		emitter->burst.low = floorf(emitter->burst.low), emitter->burst.high = floorf(emitter->burst.high);
	}
	if (ok && (value = AeronConfigNode_MapGet(map, "even")))
		ok = Effects_ReadBool(file, value, "even", &emitter->even);
	if (ok && (value = AeronConfigNode_MapGet(map, "jitter_degrees")))
		ok = Effects_ReadRangeFrom(file, value, "jitter_degrees", 0.0f, &emitter->jitter_degrees);
	if (ok && (value = AeronConfigNode_MapGet(map, "rate_per_s")))
		ok = Effects_ReadRangeFrom(file, value, "rate_per_s", 0.0f, &emitter->rate_per_s);
	if (ok && (value = AeronConfigNode_MapGet(map, "rate_per_m")))
		ok = Effects_ReadRangeFrom(file, value, "rate_per_m", 0.0f, &emitter->rate_per_m);
	if (ok && (value = AeronConfigNode_MapGet(map, "emit_ms"))) {
		emitter->has_emit_ms = 1;
		emitter->emit_whole_life = (uint8_t)Effects_IsName(value, "whole_life");
		if (!emitter->emit_whole_life)
			ok = Effects_ReadRangeFrom(file, value, "emit_ms", 0.0f, &emitter->emit_ms);
	}
	if (ok && (value = AeronConfigNode_MapGet(map, "max_alive"))) {
		ok = Effects_ReadRangeFrom(file, value, "max_alive", 1.0f, &emitter->max_alive);
		emitter->max_alive.low = floorf(emitter->max_alive.low),
		emitter->max_alive.high = floorf(emitter->max_alive.high);
	}
	if (ok && (value = AeronConfigNode_MapGet(map, "inherit_velocity"))) {
		ok = Effects_ReadRangeFrom(file, value, "inherit_velocity", 0.0f, &emitter->inherit_velocity) &&
			 emitter->inherit_velocity.high <= 1.0f;
		if (!ok)
			Effects_Warn(file, value, "inherit_velocity is 0 to 1");
	}
	if (ok && (value = AeronConfigNode_MapGet(map, "light"))) {
		ok = Effects_ReadEmitterLight(file, value, emitter);
		emitter->light_node = value;
	}
	if (ok && (value = AeronConfigNode_MapGet(map, "lifetime_ms")))
		ok = Effects_ReadRangeFrom(file, value, "lifetime_ms", 1.0f, &emitter->lifetime_ms);
	if (ok && (value = AeronConfigNode_MapGet(map, "birth_age_ms")))
		ok = Effects_ReadRangeFrom(file, value, "birth_age_ms", 0.0f, &emitter->birth_age_ms);
	if (ok && (value = AeronConfigNode_MapGet(map, "speed_m_per_s")))
		ok = Effects_ReadRangeFrom(file, value, "speed_m_per_s", 0.0f, &emitter->speed_m_per_s);
	if (ok && (value = AeronConfigNode_MapGet(map, "birth_distance_m")))
		ok = Effects_ReadRangeFrom(file, value, "birth_distance_m", 0.0f, &emitter->birth_distance_m);
	if (ok && (value = AeronConfigNode_MapGet(map, "drag_per_s")))
		ok = Effects_ReadRangeFrom(file, value, "drag_per_s", 0.0f, &emitter->drag_per_s);
	if (ok && (value = AeronConfigNode_MapGet(map, "acceleration_m_per_s2")))
		ok = Effects_ReadVector(file, value, "acceleration_m_per_s2", emitter->acceleration_m_per_s2);
	if (ok && (value = AeronConfigNode_MapGet(map, "size_m")))
		ok = Effects_ReadStartEnd(file, value, "size_m", 1e-3f, &emitter->size_start_m, &emitter->size_end_m,
								  &emitter->size_power, &emitter->size_same);
	if (ok && (value = AeronConfigNode_MapGet(map, "opacity")))
		ok = Effects_ReadStartEnd(file, value, "opacity", 0.0f, &emitter->opacity_start,
								  &emitter->opacity_end, NULL, &emitter->opacity_same);
	if (ok && (value = AeronConfigNode_MapGet(map, "color")))
		ok = Effects_ReadColors(file, value, emitter);
	if (ok && (value = AeronConfigNode_MapGet(map, "fire_brightness")))
		ok = Effects_ReadStartEnd(file, value, "fire_brightness", 0.0f, &emitter->fire_start,
								  &emitter->fire_end, NULL, &emitter->fire_same);
	if (ok && (value = AeronConfigNode_MapGet(map, "roll"))) {
		emitter->random_roll = (uint8_t)Effects_IsName(value, "random");
		if (!emitter->random_roll)
			ok = Effects_ReadRange(file, value, "roll", &emitter->roll_degrees);
	}
	if (ok && (value = AeronConfigNode_MapGet(map, "roll_rate_degrees")))
		ok = Effects_ReadRange(file, value, "roll_rate_degrees", &emitter->roll_rate_degrees);
	if (ok && (value = AeronConfigNode_MapGet(map, "stretch_ms")))
		ok = Effects_ReadRangeFrom(file, value, "stretch_ms", 0.0f, &emitter->stretch_ms);
	const AeronConfigNode* play = AeronConfigNode_MapGet(map, "play");
	if (ok && (value = play)) {
		/* life, {life: S}, {speed: S} or {frames_per_s: F} */
		const AeronConfigNode* life = AeronConfigNode_MapGet(value, "life");
		const AeronConfigNode* speed = AeronConfigNode_MapGet(value, "speed");
		const AeronConfigNode* frames = AeronConfigNode_MapGet(value, "frames_per_s");
		if (Effects_IsName(value, "life")) {
			emitter->play = XWA_EFFECT_PLAY_LIFE;
			Effects_SetRange(&emitter->play_rate, 1.0f);
		} else if (AeronConfigNode_Type(value) == AERON_CONFIG_MAP && AeronConfigNode_MapCount(value) == 1 &&
				   (life || speed || frames)) {
			emitter->play = life    ? XWA_EFFECT_PLAY_LIFE
							: speed ? XWA_EFFECT_PLAY_SPEED
									: XWA_EFFECT_PLAY_FRAMES_PER_S;
			ok = Effects_ReadRangeFrom(file,
									   life    ? life
									   : speed ? speed
											   : frames,
									   life    ? "play.life"
									   : speed ? "play.speed"
											   : "play.frames_per_s",
									   0.0f, &emitter->play_rate);
		} else {
			Effects_Warn(file, value, "play must be life, {life: S}, {speed: S} or {frames_per_s: F}");
			ok = 0;
		}
	}
	if (ok && (value = AeronConfigNode_MapGet(map, "trail"))) {
		emitter->trail_node = value;
		const char* name =
			AeronConfigNode_Type(value) == AERON_CONFIG_STRING ? AeronConfigNode_String(value, NULL) : NULL;
		if (name && strcmp(name, "none") == 0) {
			emitter->trail_name[0] = '\0';
		} else if (!name || !XwaNames_ValidName(name) || strlen(name) >= sizeof emitter->trail_name) {
			Effects_Warn(file, value, "trail must be the name of an emitter, or none");
			ok = 0;
		} else {
			snprintf(emitter->trail_name, sizeof emitter->trail_name, "%s", name);
		}
		emitter->trail = -1;
	}
	/* `play` that doesn't fit the look plays it over the particle's life: {speed: S} is for flipbooks with
	   times, {frames_per_s: F} for image groups. When only some of a flat look's choices don't fit, those
	   play over the particle's life (lx_birth). The warning points at `play`, or at the map when `play` comes
	   from the emitter that the layer changes. */
	const int groups = emitter->look_kind == XWA_EFFECT_LOOK_FLAT_FLIPBOOK ? Effects_LookGroups(emitter) : 0;
	const int files = emitter->look_kind == XWA_EFFECT_LOOK_FLAT_FLIPBOOK ? emitter->look_count - groups : 0;
	if (ok && emitter->play == XWA_EFFECT_PLAY_SPEED && groups > 0) {
		Effects_Warn(
			file, play ? play : map,
			"an image group plays with {frames_per_s: F}, not {speed: S}; it plays over the particles' "
			"life");
		if (files == 0)
			emitter->play = XWA_EFFECT_PLAY_LIFE;
	} else if (ok && emitter->play == XWA_EFFECT_PLAY_FRAMES_PER_S && files > 0) {
		Effects_Warn(file, play ? play : map,
					 "the flipbook has its own times; use {speed: S}. It plays over the particles' life");
		if (groups == 0)
			emitter->play = XWA_EFFECT_PLAY_LIFE;
	} else if (ok && emitter->play == XWA_EFFECT_PLAY_FRAMES_PER_S &&
			   emitter->look_kind == XWA_EFFECT_LOOK_SIXWAY_FLIPBOOK) {
		Effects_Warn(file, play ? play : map,
					 "a six-way flipbook plays with {speed: S}, not {frames_per_s: F}; it plays "
					 "over the particles' life");
		emitter->play = XWA_EFFECT_PLAY_LIFE;
	}
	return ok;
}

/* Reads emitter `name`. It replaces an emitter of the same name that was read before, from the stock file. */
static void Effects_ReadEmitter(const SourceFile* file, const char* name, const AeronConfigNode* node) {
	if (!XwaNames_ValidName(name) || strlen(name) >= XWA_EFFECT_NAME_MAX) {
		Effects_Warn(file, node,
					 "the emitter name %s must be lower-case letters, digits and '_'; it's skipped", name);
		return;
	}
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP || !AeronConfigNode_MapGet(node, "look")) {
		Effects_Warn(file, node, "emitter %s must be a map with a look; it's skipped", name);
		return;
	}
	XwaEffectEmitter emitter;
	Effects_SetEmitterDefaults(&emitter);
	if (!Effects_ReadEmitterKeys(file, node, &emitter)) {
		Effects_Warn(file, node, "emitter %s is skipped", name);
		return;
	}
	snprintf(emitter.name, sizeof emitter.name, "%s", name);
	emitter.path = file->path;
	emitter.line = Effects_Line(node);
	emitter.node = node;
	const int replaced = Effects_FindEmitter(name);
	if (replaced >= 0) {
		s_effects.emitters[replaced] = emitter;
		return;
	}
	if (Effects_Reserve((void**)&s_effects.emitters, &s_effects.emitter_capacity, s_effects.emitter_count + 1,
						sizeof *s_effects.emitters))
		s_effects.emitters[s_effects.emitter_count++] = emitter;
}

/* Adds what emitter `index`'s look draws to the lists of what a mission loads. */
static void Effects_AddLook(int index) {
	const XwaEffectEmitter* emitter = &s_effects.emitters[index];
	for (int c = 0; c < emitter->look_count; ++c) {
		if (emitter->look_kind == XWA_EFFECT_LOOK_SIXWAY_FLIPBOOK)
			Effects_AddName(&s_effects.sixways, &s_effects.sixway_count, &s_effects.sixway_capacity,
							emitter->look_assets[c]);
		else if (emitter->look_kind == XWA_EFFECT_LOOK_FLAT_FLIPBOOK)
			Effects_AddFlat(emitter->look_groups[c] > 0 ? XWA_EFFECT_FLAT_GROUP : XWA_EFFECT_FLAT_FILE,
							emitter->look_groups[c], emitter->look_assets[c]);
	}
}

/* Finds light `name` in the `lights` sections and returns its index, or -1. */
static int Effects_FindLight(const char* name) {
	for (int i = 0; name && name[0] && i < s_effects.light_count; ++i)
		if (strcmp(s_effects.lights[i].name, name) == 0)
			return i;
	return -1;
}

/* Reads light `name` of the `lights` section. It replaces a light of the same name that was read before, from
   the stock file. */
static void Effects_ReadNamedLight(const SourceFile* file, const char* name, const AeronConfigNode* node) {
	if (!XwaNames_ValidName(name) || strlen(name) >= XWA_EFFECT_NAME_MAX ||
		Effects_IsLightFromName(name) >= 0) {
		Effects_Warn(file, node,
					 "the light name %s must be lower-case letters, digits and '_', and not none, flipbook, "
					 "volume or curve; it's skipped",
					 name);
		return;
	}
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		Effects_Warn(file, node, "light %s must be a map; it's skipped", name);
		return;
	}
	Effects_WarnUnknownKeys(file, node, "a light", XWA_EFFECT_KEYS_LIGHT, XWA_EFFECT_WHERE_ANY);
	XwaEffectLightDefinition definition;
	if (!Effects_ReadLightDefinition(file, node, 0, &definition)) {
		Effects_Warn(file, node, "light %s is skipped", name);
		return;
	}
	int index = Effects_FindLight(name);
	if (index < 0) {
		if (!Effects_Reserve((void**)&s_effects.lights, &s_effects.light_capacity, s_effects.light_count + 1,
							 sizeof *s_effects.lights))
			return;
		index = s_effects.light_count++;
	}
	snprintf(s_effects.lights[index].name, sizeof s_effects.lights[index].name, "%s", name);
	s_effects.lights[index].definition = definition;
	s_effects.lights[index].path = file->path;
	s_effects.lights[index].line = Effects_Line(node);
	s_effects.lights[index].node = node;
}

/* Gives an emitter whose light names a light of the `lights` section a copy of that light. */
static void Effects_ResolveEmitterLight(XwaEffectEmitter* emitter, const char* path, int line) {
	if (!emitter->has_light || !emitter->light_name[0])
		return;
	const int index = Effects_FindLight(emitter->light_name);
	if (index >= 0) {
		emitter->light = s_effects.lights[index].definition;
	} else {
		Effects_WarnAt(path, line, emitter->light_node,
					   "there's no light named %s, so the emitter has no light", emitter->light_name);
		emitter->has_light = 0;
	}
	emitter->light_name[0] = '\0';
}

/* Gives an effect's or a variant's light that names a light of the `lights` section a copy of that light. */
static void Effects_ResolveEffectLight(XwaEffectLight* light, const char* path, int line) {
	if (light->from != XWA_EFFECT_LIGHT_DEFINED || !light->light_name[0])
		return;
	const int index = Effects_FindLight(light->light_name);
	if (index >= 0) {
		light->definition = s_effects.lights[index].definition;
	} else {
		Effects_WarnAt(path, line, light->node, "there's no light named %s, so the effect has no light",
					   light->light_name);
		light->from = XWA_EFFECT_LIGHT_NONE;
	}
	light->light_name[0] = '\0';
}

/* Once both files are read, copies the lights that the effects, their variants and the named emitters
   name. A mod's light replaces the stock light of the same name for the stock effects too. */
static void Effects_ResolveLights(void) {
	for (int i = 0; i < s_effects.effect_count; ++i) {
		XwaEffect* effect = &s_effects.effects[i];
		Effects_ResolveEffectLight(&effect->light, effect->path, effect->line);
		for (int v = effect->first_variant; v < effect->first_variant + effect->variant_count; ++v)
			if (s_effects.variants[v].has_light)
				Effects_ResolveEffectLight(&s_effects.variants[v].light, effect->path, effect->line);
	}
	for (int i = 0; i < s_effects.emitter_count; ++i)
		Effects_ResolveEmitterLight(&s_effects.emitters[i], s_effects.emitters[i].path,
									s_effects.emitters[i].line);
}

/* Once both files are read, finds each emitter's trail and each particles layer's emitter, with the
   layer's own keys on top of it, and lists what they draw. */
static void Effects_ResolveEmitters(void) {
	const int named = s_effects.emitter_count;
	for (int i = 0; i < named; ++i) {
		XwaEffectEmitter* emitter = &s_effects.emitters[i];
		emitter->trail = Effects_FindEmitter(emitter->trail_name);
		if (emitter->trail_name[0] && emitter->trail < 0)
			Effects_WarnAt(emitter->path, emitter->line, emitter->trail_node,
						   "emitter %s: there's no emitter named %s, so its particles carry no trail",
						   emitter->name, emitter->trail_name);
	}
	for (int i = 0; i < s_effects.layer_count; ++i) {
		XwaEffectLayer* layer = &s_effects.layers[i];
		if (layer->kind != XWA_EFFECT_LAYER_PARTICLES)
			continue;
		layer->emitter = Effects_FindEmitter(layer->asset);
	}
	for (int k = 0; k < s_effects.own_emitter_count; ++k) {
		XwaEffectLayer* layer = &s_effects.layers[s_effects.own_emitters[k].layer];
		const AeronConfigNode* keys = s_effects.own_emitters[k].keys;
		const SourceFile file = { s_effects.own_emitters[k].path, 0 };
		if (layer->emitter < 0)
			continue;
		XwaEffectEmitter emitter = s_effects.emitters[layer->emitter];
		emitter.name[0] = '\0';
		emitter.path = file.path;
		emitter.line = Effects_Line(keys);
		emitter.node = keys;
		if (!Effects_ReadEmitterKeys(&file, keys, &emitter)) {
			Effects_WarnAt(file.path, emitter.line, keys, "the particles layer of %s draws nothing",
						   layer->asset);
			layer->emitter = -1;
			continue;
		}
		Effects_ResolveEmitterLight(&emitter, file.path, emitter.line);
		if (AeronConfigNode_MapGet(keys, "trail")) {
			emitter.trail = Effects_FindEmitter(emitter.trail_name);
			if (emitter.trail_name[0] && emitter.trail < 0)
				Effects_WarnAt(file.path, emitter.line, emitter.trail_node,
							   "there's no emitter named %s, so the particles carry no trail",
							   emitter.trail_name);
		}
		if (!Effects_Reserve((void**)&s_effects.emitters, &s_effects.emitter_capacity,
							 s_effects.emitter_count + 1, sizeof *s_effects.emitters)) {
			layer->emitter = -1;
			continue;
		}
		s_effects.emitters[s_effects.emitter_count] = emitter;
		layer->emitter = s_effects.emitter_count++;
	}
	/* what the particles layers draw: their emitters' looks and their trails' */
	for (int i = 0; i < s_effects.layer_count; ++i) {
		const XwaEffectLayer* layer = &s_effects.layers[i];
		if (layer->kind != XWA_EFFECT_LAYER_PARTICLES)
			continue;
		if (layer->emitter < 0) {
			int told = 0;
			for (int k = 0; k < i && !told; ++k)
				told = s_effects.layers[k].kind == XWA_EFFECT_LAYER_PARTICLES &&
					   s_effects.layers[k].emitter < 0 &&
					   strcmp(s_effects.layers[k].asset, layer->asset) == 0;
			if (!told)
				Effects_WarnAt(NULL, 0, layer->node,
							   "there's no emitter named %s, so its particles layers draw nothing",
							   layer->asset);
			continue;
		}
		const XwaEffectEmitter* emitter = &s_effects.emitters[layer->emitter];
		Effects_AddLook(layer->emitter);
		if (emitter->trail < 0)
			continue;
		Effects_AddLook(emitter->trail);
		const XwaEffectEmitter* trail = &s_effects.emitters[emitter->trail];
		if (trail->trail >= 0)
			Effects_WarnAt(trail->path, trail->line, trail->trail_node,
						   "emitter %s is a trail, and a trail's particles don't carry trails of their own: "
						   "its trail %s "
						   "is ignored there",
						   trail->name, trail->trail_name);
	}
}

static void Effects_ReadFile(const SourceFile* file, const AeronConfigNode* root) {
	if (!root || AeronConfigNode_Type(root) != AERON_CONFIG_MAP)
		return;
	Effects_WarnUnknownKeys(file, root, "the file", XWA_EFFECT_KEYS_FILE, XWA_EFFECT_WHERE_ANY);
	const AeronConfigNode* lights = AeronConfigNode_MapGet(root, "lights");
	if (lights && AeronConfigNode_Type(lights) != AERON_CONFIG_MAP) {
		Effects_Warn(file, lights, "lights must be a map of names to lights");
	} else {
		for (size_t i = 0; lights && i < AeronConfigNode_MapCount(lights); ++i)
			Effects_ReadNamedLight(file, AeronConfigNode_MapKeyAt(lights, i),
								   AeronConfigNode_MapValueAt(lights, i));
	}
	const AeronConfigNode* effects = AeronConfigNode_MapGet(root, "effects");
	const AeronConfigNode* emitters = AeronConfigNode_MapGet(root, "emitters");
	const AeronConfigNode* rules = AeronConfigNode_MapGet(root, "rules");
	if (emitters && AeronConfigNode_Type(emitters) != AERON_CONFIG_MAP) {
		Effects_Warn(file, emitters, "emitters must be a map of names to emitters");
	} else {
		for (size_t i = 0; emitters && i < AeronConfigNode_MapCount(emitters); ++i)
			Effects_ReadEmitter(file, AeronConfigNode_MapKeyAt(emitters, i),
								AeronConfigNode_MapValueAt(emitters, i));
	}
	if (effects && AeronConfigNode_Type(effects) != AERON_CONFIG_MAP) {
		Effects_Warn(file, effects, "effects must be a map of names to effects");
	} else {
		for (size_t i = 0; effects && i < AeronConfigNode_MapCount(effects); ++i)
			Effects_ReadEffect(file, AeronConfigNode_MapKeyAt(effects, i),
							   AeronConfigNode_MapValueAt(effects, i));
	}
	if (rules)
		Effects_ReadRules(file, rules);
}

/* Reads how long the flipbook or volume in the mod file `path` plays at speed 1, in seconds: a six-way or
   flat flipbook's duration_s, or a volume's frames times its frame_seconds. Returns 0 when the file
   can't be read. */
static float Effects_ReadAssetSeconds(const char* path, int volume) {
	AeronConfigFile* file = NULL;
	AeronConfigError error;
	memset(&error, 0, sizeof error);
	if (!AeronConfigFile_LoadYamlEx(Aeron_GetVfs(), AERON_VFS_ROOT_MOD, path, &file, &error)) {
		Effects_WarnAt(NULL, 0, NULL,
					   "effects: %s can't be read, so its layers don't make explosions last longer", path);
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
		Effects_WarnAt(NULL, 0, NULL,
					   "effects: %s has no %s, so its layers don't make explosions last longer", path,
					   volume ? "frames" : "duration_s");
		return 0.0f;
	}
	return (float)seconds;
}

/* What the files of the assets say, by path, so that a rebuild reads no file (XwaEffects_Rebuild): the
   lengths of the six-way flipbooks, the flat flipbook files and the volumes. A full read clears it. */
typedef struct AssetFact {
	char path[192];
	float value;
} AssetFact;
static AssetFact* s_assetFacts;
static int s_assetFactCount, s_assetFactCapacity;

static const AssetFact* Effects_FindAssetFact(const char* path) {
	for (int i = 0; i < s_assetFactCount; ++i)
		if (strcmp(s_assetFacts[i].path, path) == 0)
			return &s_assetFacts[i];
	return NULL;
}

static void Effects_KeepAssetFact(const char* path, float value) {
	if (!Effects_Reserve((void**)&s_assetFacts, &s_assetFactCapacity, s_assetFactCount + 1,
						 sizeof *s_assetFacts))
		return;
	snprintf(s_assetFacts[s_assetFactCount].path, sizeof s_assetFacts[0].path, "%s", path);
	s_assetFacts[s_assetFactCount++].value = value;
}

/* The kinds of the flipbook files that XwaEffects_FlipbookKind read, by name, missing ones included. Like the
   asset facts, they spare a rebuild from reading files. */
typedef struct FlipbookFact {
	char name[XWA_EFFECT_NAME_MAX];
	uint8_t kind; /* XwaEffectFlipbookKind */
} FlipbookFact;
static FlipbookFact* s_flipbookFacts;
static int s_flipbookFactCount, s_flipbookFactCapacity;

/* Reads the kind of the flipbook file XWA_EFFECTS_FLIPBOOK_DIR/<name>.yaml of the mod. */
static XwaEffectFlipbookKind Effects_ReadFlipbookKind(const char* name) {
	char path[192];
	snprintf(path, sizeof path, "%s/%s.yaml", XWA_EFFECTS_FLIPBOOK_DIR, name);
	AeronConfigFile* file = NULL;
	AeronConfigError error;
	memset(&error, 0, sizeof error);
	if (!AeronConfigFile_LoadYamlEx(Aeron_GetVfs(), AERON_VFS_ROOT_MOD, path, &file, &error))
		return XWA_EFFECT_FLIPBOOK_MISSING;
	const AeronConfigNode* kind = AeronConfigNode_MapGet(AeronConfigFile_Root(file), "kind");
	const char* word =
		AeronConfigNode_Type(kind) == AERON_CONFIG_STRING ? AeronConfigNode_String(kind, NULL) : NULL;
	XwaEffectFlipbookKind result = XWA_EFFECT_FLIPBOOK_MISSING;
	if (word && strcmp(word, "sixway") == 0)
		result = XWA_EFFECT_FLIPBOOK_SIXWAY;
	else if (word && strcmp(word, "flat") == 0)
		result = XWA_EFFECT_FLIPBOOK_FLAT;
	AeronConfigFile_Destroy(file);
	return result;
}

XwaEffectFlipbookKind XwaEffects_FlipbookKind(const char* name) {
	if (!name || !name[0] || strlen(name) >= XWA_EFFECT_NAME_MAX)
		return XWA_EFFECT_FLIPBOOK_MISSING;
	for (int i = 0; i < s_flipbookFactCount; ++i)
		if (strcmp(s_flipbookFacts[i].name, name) == 0)
			return (XwaEffectFlipbookKind)s_flipbookFacts[i].kind;
	const XwaEffectFlipbookKind kind = Effects_ReadFlipbookKind(name);
	if (Effects_Reserve((void**)&s_flipbookFacts, &s_flipbookFactCapacity, s_flipbookFactCount + 1,
						sizeof *s_flipbookFacts)) {
		snprintf(s_flipbookFacts[s_flipbookFactCount].name, sizeof s_flipbookFacts[0].name, "%s", name);
		s_flipbookFacts[s_flipbookFactCount++].kind = (uint8_t)kind;
	}
	return kind;
}

void XwaEffects_ForgetFlipbooks(void) {
	free(s_flipbookFacts);
	s_flipbookFacts = NULL;
	s_flipbookFactCount = s_flipbookFactCapacity = 0;
}

/* Returns what Effects_ReadAssetSeconds reads for `path`, reading the file only once. A file that couldn't
   be used is read and reported again on each build. */
static float Effects_AssetSeconds(const char* path, int volume) {
	const AssetFact* fact = Effects_FindAssetFact(path);
	if (fact && fact->value > 0.0f)
		return fact->value;
	const float seconds = Effects_ReadAssetSeconds(path, volume);
	if (!fact)
		Effects_KeepAssetFact(path, seconds);
	return seconds;
}

/* ---- the assets in use ---- */

static void Effects_MarkSixway(const char* name) {
	const int index = Effects_NameIndex(s_effects.sixways, s_effects.sixway_count, name);
	if (index >= 0)
		s_effects.sixway_used[index] = 1;
}

/* Marks the flipbooks of emitter `index`'s look and of its trail's look. A trail's own trail isn't marked:
   the renderer ignores it. */
static void Effects_MarkEmitter(int index, int trail) {
	const XwaEffectEmitter* emitter = XwaEffects_Emitter(index);
	if (!emitter)
		return;
	for (int c = 0; c < emitter->look_count; ++c) {
		if (emitter->look_kind == XWA_EFFECT_LOOK_SIXWAY_FLIPBOOK) {
			Effects_MarkSixway(emitter->look_assets[c]);
		} else if (emitter->look_kind == XWA_EFFECT_LOOK_FLAT_FLIPBOOK) {
			const int group = emitter->look_groups[c];
			const int flat = Effects_FindFlat(group > 0 ? XWA_EFFECT_FLAT_GROUP : XWA_EFFECT_FLAT_FILE, group,
											  emitter->look_assets[c]);
			if (flat >= 0)
				s_effects.flats[flat].used = 1;
		}
	}
	if (!trail)
		Effects_MarkEmitter(emitter->trail, 1);
}

/* Marks the flipbooks and volumes that layers `first` to `first + count - 1` show, including those of their
   variants, volume fallbacks and emitters. */
static void Effects_MarkLayers(int first, int count, int depth) {
	for (int k = first; k < first + count && depth < 8; ++k) {
		const XwaEffectLayer* layer = &s_effects.layers[k];
		if (layer->flat >= 0 && layer->flat < s_effects.flat_count)
			s_effects.flats[layer->flat].used = 1;
		if (layer->kind == XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK) {
			Effects_MarkSixway(layer->asset);
		} else if (layer->kind == XWA_EFFECT_LAYER_VOLUME) {
			const int index = Effects_NameIndex(s_effects.volumes, s_effects.volume_count, layer->asset);
			if (index >= 0)
				s_effects.volume_used[index] = 1;
			if (layer->fallback_layer >= 0)
				Effects_MarkLayers(layer->fallback_layer, 1, depth + 1);
		} else if (layer->kind == XWA_EFFECT_LAYER_PARTICLES) {
			Effects_MarkEmitter(layer->emitter, 0);
		} else if (layer->kind == XWA_EFFECT_LAYER_VARIANTS) {
			for (int v = layer->first_variant; v < layer->first_variant + layer->variant_count; ++v)
				Effects_MarkLayers(s_effects.variants[v].first_layer, s_effects.variants[v].layer_count,
								   depth + 1);
		}
	}
}

/* Marks the six-way flipbooks, flat flipbooks and volumes that the effects use. A stock effect or emitter
   that a mod replaced keeps its layers in the lists, so the assets that only it showed stay listed but
   unmarked. */
static void Effects_MarkUsed(void) {
	s_effects.sixway_used = calloc(s_effects.sixway_count ? (size_t)s_effects.sixway_count : 1, 1);
	s_effects.volume_used = calloc(s_effects.volume_count ? (size_t)s_effects.volume_count : 1, 1);
	for (int i = 0; i < s_effects.flat_count; ++i)
		s_effects.flats[i].used = 0;
	if (!s_effects.sixway_used || !s_effects.volume_used)
		return;
	for (int e = 0; e < s_effects.effect_count; ++e) {
		const XwaEffect* effect = &s_effects.effects[e];
		for (int v = effect->first_variant; v < effect->first_variant + effect->variant_count; ++v)
			Effects_MarkLayers(s_effects.variants[v].first_layer, s_effects.variants[v].layer_count, 0);
	}
}

/* Reads how long the six-way flipbooks, flat flipbook files and volumes in use play. */
static void Effects_ReadAssetLengths(void) {
	char path[192];
	s_effects.sixway_seconds =
		calloc(s_effects.sixway_count ? (size_t)s_effects.sixway_count : 1, sizeof(float));
	s_effects.volume_seconds =
		calloc(s_effects.volume_count ? (size_t)s_effects.volume_count : 1, sizeof(float));
	for (int i = 0; s_effects.sixway_seconds && i < s_effects.sixway_count; ++i) {
		if (!XwaEffects_SixwayUsed(i))
			continue;
		snprintf(path, sizeof path, "%s/%s.yaml", XWA_EFFECTS_FLIPBOOK_DIR, s_effects.sixways[i]);
		s_effects.sixway_seconds[i] = Effects_AssetSeconds(path, 0);
	}
	for (int i = 0; s_effects.volume_seconds && i < s_effects.volume_count; ++i) {
		if (!XwaEffects_VolumeUsed(i))
			continue;
		snprintf(path, sizeof path, "%s/%s.yaml", XWA_EFFECTS_VOLUME_DIR, s_effects.volumes[i]);
		s_effects.volume_seconds[i] = Effects_AssetSeconds(path, 1);
	}
	for (int i = 0; i < s_effects.flat_count; ++i) {
		if (s_effects.flats[i].kind != XWA_EFFECT_FLAT_FILE || !s_effects.flats[i].used)
			continue;
		snprintf(path, sizeof path, "%s/%s.yaml", XWA_EFFECTS_FLIPBOOK_DIR, s_effects.flats[i].name);
		s_effects.flats[i].seconds = Effects_AssetSeconds(path, 0);
	}
}

void XwaEffects_LoadMission(void) {
	for (int i = 0; i < s_effects.flat_count; ++i) {
		const int group = s_effects.flats[i].group;
		int images = 0;
		if (s_effects.flats[i].kind == XWA_EFFECT_FLAT_GROUP) {
			/* the group's images, as SpriteResource_LoadGroup would find them, without loading it: the atlas
			   of the mod or of the mission's art, or else the original group's images in the catalog */
			const XwaGeometryAtlas* atlas = XwaFrontendGeometry_FindGroup(group);
			if (atlas != NULL) {
				images = atlas->frame_count;
			} else {
				for (int k = 0; k < SPRITE_RESOURCE_MAX_CATALOG; ++k)
					if (g_spriteCatalog[k].groupId == (uint16_t)group)
						images += g_spriteCatalog[k].spriteCount;
			}
		}
		s_effects.flats[i].images = images;
	}
}

static void Effects_FreeRules(CauseRules* rules) {
	free(rules->rule.by_type);
	free(rules->rule.by_weapon);
	free(rules->shielded.by_type);
	free(rules->shielded.by_weapon);
}

static void Effects_FreeNamedRules(NamedCauseRules* rules) {
	Effects_FreeNamedTable(&rules->rule);
	Effects_FreeNamedTable(&rules->shielded);
}

/* Frees the tables, and the model rules, which hold their indices. The trees stay. */
static void Effects_FreeTables(void) {
	for (int c = 0; c < RULE_COUNT; ++c) {
		Effects_FreeRules(&s_effects.causes[c]);
		Effects_FreeRules(&s_effects.stock_causes[c]);
		Effects_FreeNamedRules(&s_namedRules[c]);
		Effects_FreeNamedRules(&s_stockNamedRules[c]);
	}
	free(s_effects.effects);
	free(s_effects.variants);
	free(s_effects.layers);
	free(s_effects.dying_entries);
	free(s_effects.sixways);
	free(s_effects.volumes);
	free(s_effects.sixway_seconds);
	free(s_effects.volume_seconds);
	free(s_effects.sixway_used);
	free(s_effects.volume_used);
	free(s_effects.emitters);
	free(s_effects.lights);
	free(s_effects.flats);
	free(s_effects.own_emitters);
	memset(&s_effects, 0, sizeof s_effects);
	memset(s_namedRules, 0, sizeof s_namedRules);
	memset(s_stockNamedRules, 0, sizeof s_stockNamedRules);
	XwaEffects_ClearModelSettings();
}

/* The trees of the stock file and of the mod's file, kept for the run: the tables' entries point into them.
   The mod's tree is an empty map when the mod has no file. */
static AeronConfigFile* s_stockTree;
static AeronConfigFile* s_modTree;
/* The mod's file as it was last read or written (XwaEffects_ModFileBytes) */
static uint8_t* s_modBytes;
static size_t s_modByteCount;
static int s_modFileExists;

/* The assets that the renderer loaded, in their order (XwaEffects_KeepAssetOrder). Each build starts its
   lists of assets with them, so an edit that adds no asset keeps their indices. */
static struct {
	char (*sixways)[XWA_EFFECT_NAME_MAX];
	int sixway_count;
	char (*volumes)[XWA_EFFECT_NAME_MAX];
	int volume_count;
	struct {
		uint8_t kind;
		int group;
		char name[XWA_EFFECT_NAME_MAX];
	}* flats;
	int flat_count;
} s_keptAssets;

static void Effects_ForgetAssetOrder(void) {
	free(s_keptAssets.sixways);
	free(s_keptAssets.volumes);
	free(s_keptAssets.flats);
	memset(&s_keptAssets, 0, sizeof s_keptAssets);
}

void XwaEffects_KeepAssetOrder(void) {
	Effects_ForgetAssetOrder();
	const size_t name = XWA_EFFECT_NAME_MAX;
	s_keptAssets.sixways = calloc(s_effects.sixway_count ? (size_t)s_effects.sixway_count : 1, name);
	s_keptAssets.volumes = calloc(s_effects.volume_count ? (size_t)s_effects.volume_count : 1, name);
	s_keptAssets.flats =
		calloc(s_effects.flat_count ? (size_t)s_effects.flat_count : 1, sizeof *s_keptAssets.flats);
	if (!s_keptAssets.sixways || !s_keptAssets.volumes || !s_keptAssets.flats) {
		Effects_ForgetAssetOrder();
		return;
	}
	for (int i = 0; i < s_effects.sixway_count; ++i)
		memcpy(s_keptAssets.sixways[i], s_effects.sixways[i], name);
	for (int i = 0; i < s_effects.volume_count; ++i)
		memcpy(s_keptAssets.volumes[i], s_effects.volumes[i], name);
	for (int i = 0; i < s_effects.flat_count; ++i) {
		s_keptAssets.flats[i].kind = s_effects.flats[i].kind;
		s_keptAssets.flats[i].group = s_effects.flats[i].group;
		memcpy(s_keptAssets.flats[i].name, s_effects.flats[i].name, name);
	}
	s_keptAssets.sixway_count = s_effects.sixway_count;
	s_keptAssets.volume_count = s_effects.volume_count;
	s_keptAssets.flat_count = s_effects.flat_count;
}

/* Reads both trees into the tables. Returns the number of problems. */
static int Effects_Build(void) {
	s_problemCount = 0;
	/* the problems of the build before don't hold any more */
	if (s_problemSink)
		s_problemSink(s_problemUser, NULL, NULL);
	for (int i = 0; i < s_keptAssets.sixway_count; ++i)
		Effects_AddName(&s_effects.sixways, &s_effects.sixway_count, &s_effects.sixway_capacity,
						s_keptAssets.sixways[i]);
	for (int i = 0; i < s_keptAssets.volume_count; ++i)
		Effects_AddName(&s_effects.volumes, &s_effects.volume_count, &s_effects.volume_capacity,
						s_keptAssets.volumes[i]);
	for (int i = 0; i < s_keptAssets.flat_count; ++i)
		(void)Effects_AddFlat((XwaEffectFlatKind)s_keptAssets.flats[i].kind, s_keptAssets.flats[i].group,
							  s_keptAssets.flats[i].name);
	if (s_stockTree) {
		const SourceFile file = { "resources/" XWA_EFFECTS_STOCK_PATH, 1 };
		Effects_ReadFile(&file, AeronConfigFile_Root(s_stockTree));
	}
	if (s_modTree) {
		const SourceFile file = { XWA_EFFECTS_MOD_PATH, 0 };
		Effects_ReadFile(&file, AeronConfigFile_Root(s_modTree));
	}
	Effects_ResolveLights();
	Effects_ResolveEmitters();
	/* the particle lights of flight/flight.yaml are now this file's lights */
	const AeronConfigNode* old_lights = AeronConfigNode_MapGet(XwaFlightConfig_Root(), "particle_lights");
	if (old_lights)
		Effects_WarnAt(
			XWA_FLIGHT_CONFIG_PATH, Effects_Line(old_lights), NULL,
			"particle_lights is ignored: the lights of the effects are in the lights section of %s",
			XWA_EFFECTS_MOD_PATH);
	free(s_effects.own_emitters);
	s_effects.own_emitters = NULL;
	s_effects.own_emitter_count = s_effects.own_emitter_capacity = 0;
	/* The rules name effects of both files, so they're resolved once both are read. A cause uses the mod's
	   rule when there's one, and the stock rule when the mod's gives no effect. */
	int rule_count = 0;
	for (int c = 0; c < RULE_COUNT; ++c) {
		const int has_mod = s_namedRules[c].present, has_stock = s_stockNamedRules[c].present;
		if (has_mod || has_stock)
			Effects_ResolveCause(has_mod ? &s_namedRules[c] : &s_stockNamedRules[c], &s_effects.causes[c]);
		if (has_mod && has_stock)
			Effects_ResolveCause(&s_stockNamedRules[c], &s_effects.stock_causes[c]);
		rule_count += has_mod || has_stock;
	}
	for (int c = 0; c < RULE_COUNT; ++c) {
		Effects_FreeNamedRules(&s_namedRules[c]);
		Effects_FreeNamedRules(&s_stockNamedRules[c]);
	}
	/* The effects that the causes' rules give explosions never end if they only loop. Each one is checked
	   once. */
	uint8_t* checked = calloc(s_effects.effect_count ? (size_t)s_effects.effect_count : 1, 1);
	for (int c = 0; c < XWA_EFFECT_CAUSE_COUNT && checked; ++c) {
		/* the effect of an event without an explosion lasts as long as its source */
		if (!XwaEffectCause_HasExplosion(c))
			continue;
		Effects_CheckEndless(&s_effects.causes[c].rule, checked);
		Effects_CheckEndless(&s_effects.causes[c].shielded, checked);
		Effects_CheckEndless(&s_effects.stock_causes[c].rule, checked);
		Effects_CheckEndless(&s_effects.stock_causes[c].shielded, checked);
	}
	free(checked);
	/* the effects that the while_dying entries start; an effect that a mod replaced keeps its entries in the
	   list, unused */
	for (int i = 0; i < s_effects.dying_entry_count; ++i) {
		XwaEffectDyingEntry* entry = &s_effects.dying_entries[i];
		const int found = XwaEffects_Find(entry->effect_name);
		entry->effect = found >= 0 ? (uint16_t)found : XWA_EFFECT_NONE;
		if (found < 0 && strcmp(entry->effect_name, "none") != 0)
			Effects_WarnAt(entry->path, entry->line, entry->effect_node,
						   "there's no effect named %s; that while_dying entry is ignored",
						   entry->effect_name);
	}
	Effects_MarkUsed();
	Effects_ReadAssetLengths();
	if (!s_quiet && (s_effects.effect_count || rule_count)) {
		int sixways = 0, flats = 0, volumes = 0;
		for (int i = 0; i < s_effects.sixway_count; ++i)
			sixways += XwaEffects_SixwayUsed(i);
		for (int i = 0; i < s_effects.flat_count; ++i)
			flats += XwaEffects_FlatUsed(i);
		for (int i = 0; i < s_effects.volume_count; ++i)
			volumes += XwaEffects_VolumeUsed(i);
		Aeron_LogInfo(EFFECTS_LOG,
					  "effects: %d effects, %d emitters, %d lights, rules for %d causes; in use: %d six-way "
					  "flipbooks, %d flat flipbooks and image groups, %d volumes",
					  s_effects.effect_count, s_effects.emitter_count, s_effects.light_count, rule_count,
					  sixways, flats, volumes);
	}
	return s_problemCount;
}

void XwaEffects_Shutdown(void) {
	Effects_FreeTables();
	AeronConfigFile_Destroy(s_stockTree);
	AeronConfigFile_Destroy(s_modTree);
	s_stockTree = s_modTree = NULL;
	free(s_modBytes);
	s_modBytes = NULL;
	s_modByteCount = 0;
	s_modFileExists = 0;
	free(s_assetFacts);
	s_assetFacts = NULL;
	s_assetFactCount = s_assetFactCapacity = 0;
	XwaEffects_ForgetFlipbooks();
	Effects_ForgetAssetOrder();
}

void XwaEffects_Init(void) {
	XwaEffects_Shutdown();
	AeronConfigError error;
	memset(&error, 0, sizeof error);
	if (!AeronConfigFile_LoadYamlEx(Aeron_GetVfs(), AERON_VFS_ROOT_RESOURCE, XWA_EFFECTS_STOCK_PATH,
									&s_stockTree, &error)) {
		s_stockTree = NULL;
		if (error.code != AERON_CONFIG_ERROR_NOT_FOUND)
			Aeron_LogError(
				EFFECTS_LOG,
				"OpenXWA's file resources/%s can't be read (line %d: %s), so there are no stock effects",
				XWA_EFFECTS_STOCK_PATH, error.line, error.message);
	}
	const XwaModFileResult mod_file =
		XwaModFiles_LoadWithBytes(XWA_EFFECTS_MOD_PATH, 1, &s_modTree, &s_modBytes, &s_modByteCount);
	s_modFileExists = mod_file == XWA_MOD_FILE_LOADED;
	if (mod_file != XWA_MOD_FILE_LOADED ||
		AeronConfigNode_Type(AeronConfigFile_Root(s_modTree)) != AERON_CONFIG_MAP) {
		AeronConfigFile_Destroy(s_modTree);
		s_modTree = NULL;
		(void)AeronConfigFile_CreateMap(AERON_VFS_ROOT_MOD, XWA_EFFECTS_MOD_PATH, &s_modTree, &error);
	}
	(void)Effects_Build();
}

const AeronConfigFile* XwaEffects_StockTree(void) { return s_stockTree; }

int XwaEffects_ModFileBytes(const uint8_t** data, size_t* size) {
	*data = s_modBytes;
	*size = s_modByteCount;
	return s_modFileExists;
}

int XwaEffects_SetModFileBytes(const void* data, size_t size) {
	uint8_t* copy = malloc(size ? size : 1);
	if (!copy)
		return 0;
	if (size)
		memcpy(copy, data, size);
	free(s_modBytes);
	s_modBytes = copy;
	s_modByteCount = size;
	s_modFileExists = 1;
	return 1;
}

AeronConfigFile* XwaEffects_ModTree(void) { return s_modTree; }

int XwaEffects_Rebuild(int quiet) {
	if (AeronConfigNode_Type(AeronConfigFile_Root(s_modTree)) != AERON_CONFIG_MAP)
		return -1;
	s_quiet = quiet != 0;
	Effects_FreeTables();
	(void)Effects_Build();
	XwaEffects_LoadMission();
	/* model rules point to effects by index, so resolve them again */
	XwaModelSettings_ReadGroupAgain("effects");
	XwaEffectRecords_PickAllEffects();
	s_quiet = 0;
	return s_problemCount;
}

int XwaEffects_ReplaceModTree(AeronConfigFile* mod, int quiet) {
	if (!mod || AeronConfigNode_Type(AeronConfigFile_Root(mod)) != AERON_CONFIG_MAP)
		return -1;
	AeronConfigFile* old = s_modTree;
	s_modTree = mod;
	const int problems = XwaEffects_Rebuild(quiet);
	AeronConfigFile_Destroy(old);
	return problems;
}

/* ---- lookups ---- */

int XwaEffects_Count(void) { return s_effects.effect_count; }

const XwaEffect* XwaEffects_Effect(int index) {
	return index >= 0 && index < s_effects.effect_count ? &s_effects.effects[index] : NULL;
}

const XwaEffectVariant* XwaEffects_Variant(int index) {
	return index >= 0 && index < s_effects.variant_count ? &s_effects.variants[index] : NULL;
}

const XwaEffectLayer* XwaEffects_Layer(int index) {
	return index >= 0 && index < s_effects.layer_count ? &s_effects.layers[index] : NULL;
}

const XwaEffectDyingEntry* XwaEffects_DyingEntry(int index) {
	return index >= 0 && index < s_effects.dying_entry_count ? &s_effects.dying_entries[index] : NULL;
}

const XwaEffectVariant* XwaEffects_EffectVariant(int effect_index, int variant) {
	const XwaEffect* effect = XwaEffects_Effect(effect_index);
	return effect && variant >= 0 && variant < effect->variant_count
			   ? &s_effects.variants[effect->first_variant + variant]
			   : NULL;
}

int XwaEffects_Find(const char* name) {
	for (int i = 0; name && i < s_effects.effect_count; ++i)
		if (strcmp(s_effects.effects[i].name, name) == 0)
			return i;
	return -1;
}

int XwaEffects_EmitterCount(void) { return s_effects.emitter_count; }

/* ---- the rules that the effect editor shows ---- */

static XwaEffectRuleInfo s_ruleInfos[RULE_COUNT];
static int s_ruleInfoCount;

static void Effects_ListRules(void) {
	if (s_ruleInfoCount)
		return;
	for (int cause = 1; cause < XWA_EFFECT_CAUSE_COUNT; ++cause) {
		if (cause == XWA_EFFECT_CAUSE_CHAFF)
			continue;
		s_ruleInfos[s_ruleInfoCount++] = (XwaEffectRuleInfo) {
			XwaEffectCause_Name(cause),
			XwaEffectCause_Help(cause),
			XwaEffectCause_Source(cause),
			XwaEffectCause_Facts(cause),
			XWA_EFFECT_WHERE_CAUSE_RULE,
			XwaEffectCause_HasExplosion(cause) ? XWA_EFFECT_RULES_EXPLOSIONS : XWA_EFFECT_RULES_EVENTS,
		};
	}
	s_ruleInfos[s_ruleInfoCount++] = (XwaEffectRuleInfo) {
		"dying",
		"A craft dies before it blows up, for up to 11 seconds. The effect plays on the craft for that time.",
		"the craft",
		0,
		XWA_EFFECT_WHERE_DYING_RULE,
		XWA_EFFECT_RULES_CRAFT,
	};
	s_ruleInfos[s_ruleInfoCount++] = (XwaEffectRuleInfo) {
		"chaff",
		"A craft drops chaff. The effect plays on the craft from the first chaff it drops to the last.",
		"the craft",
		0,
		XWA_EFFECT_WHERE_DYING_RULE,
		XWA_EFFECT_RULES_CRAFT,
	};
	s_ruleInfos[s_ruleInfoCount++] = (XwaEffectRuleInfo) {
		XwaEffectCause_Name(XWA_EFFECT_CAUSE_NONE),
		XwaEffectCause_Help(XWA_EFFECT_CAUSE_NONE),
		XwaEffectCause_Source(XWA_EFFECT_CAUSE_NONE),
		0,
		XWA_EFFECT_WHERE_CAUSE_RULE,
		XWA_EFFECT_RULES_UNLISTED,
	};
}

int XwaEffects_RuleCount(void) {
	Effects_ListRules();
	return s_ruleInfoCount;
}

const XwaEffectRuleInfo* XwaEffects_Rule(int index) {
	Effects_ListRules();
	return index >= 0 && index < s_ruleInfoCount ? &s_ruleInfos[index] : NULL;
}

const XwaEffectRuleInfo* XwaEffects_FindRule(const char* name) {
	Effects_ListRules();
	for (int i = 0; name && i < s_ruleInfoCount; ++i)
		if (strcmp(s_ruleInfos[i].name, name) == 0)
			return &s_ruleInfos[i];
	return NULL;
}

const XwaEffectEmitter* XwaEffects_Emitter(int index) {
	return index >= 0 && index < s_effects.emitter_count ? &s_effects.emitters[index] : NULL;
}

int XwaEffects_FlatCount(void) { return s_effects.flat_count; }

int XwaEffects_FlatAt(int index, int* group, const char** name) {
	const int known = index >= 0 && index < s_effects.flat_count;
	if (group)
		*group = known ? s_effects.flats[index].group : 0;
	if (name)
		*name = known ? s_effects.flats[index].name : "";
	return known ? s_effects.flats[index].kind : XWA_EFFECT_FLAT_GROUP;
}

int XwaEffects_SixwayCount(void) { return s_effects.sixway_count; }

int XwaEffects_SixwayUsed(int index) {
	return index >= 0 && index < s_effects.sixway_count && s_effects.sixway_used &&
		   s_effects.sixway_used[index];
}

int XwaEffects_FlatUsed(int index) {
	return index >= 0 && index < s_effects.flat_count && s_effects.flats[index].used;
}

int XwaEffects_VolumeUsed(int index) {
	return index >= 0 && index < s_effects.volume_count && s_effects.volume_used &&
		   s_effects.volume_used[index];
}

const char* XwaEffects_SixwayAt(int index) {
	return index >= 0 && index < s_effects.sixway_count ? s_effects.sixways[index] : "";
}

int XwaEffects_VolumeCount(void) { return s_effects.volume_count; }

const char* XwaEffects_VolumeAt(int index) {
	return index >= 0 && index < s_effects.volume_count ? s_effects.volumes[index] : "";
}

/* ---- picking an effect ---- */

/* Returns the effect that a rule table gives: the weapon's entry first, then the object type's, then the
   genus's, then the default. Sets `rule_entry` to the entry that gave it. */
static uint16_t Effects_TableEffect(const RuleTable* table, int source_type, int weapon_type,
									uint8_t* rule_entry) {
	*rule_entry = XWA_EFFECT_RULE_WEAPON;
	for (int i = 0; weapon_type > 0 && i < table->weapon_count; ++i)
		if (table->by_weapon[i].value == weapon_type && table->by_weapon[i].effect != XWA_EFFECT_NONE)
			return table->by_weapon[i].effect;
	*rule_entry = XWA_EFFECT_RULE_TYPE;
	for (int i = 0; source_type > 0 && i < table->type_count; ++i)
		if (table->by_type[i].value == source_type && table->by_type[i].effect != XWA_EFFECT_NONE)
			return table->by_type[i].effect;
	*rule_entry = XWA_EFFECT_RULE_GENUS;
	if (source_type > 0 && source_type < OBJ_Count) {
		const int genus = g_objectTypes[source_type].genusId;
		if (genus >= 0 && genus < GENUS_COUNT && table->by_genus[genus] != XWA_EFFECT_NONE)
			return table->by_genus[genus];
	}
	*rule_entry = table->default_effect != XWA_EFFECT_NONE ? XWA_EFFECT_RULE_DEFAULT : XWA_EFFECT_RULE_NONE;
	return table->default_effect;
}

/* Picks the effect that a cause's rule gives the explosion of `record`, trying the `shielded` part first
   for a hit on shields. Sets the pick's effect, rule entry and `unplaced`. */
static void Effects_RuleEffect(const CauseRules* rules, const XwaExplosionRecord* record,
							   XwaEffectPick* pick) {
	pick->unplaced = rules->unplaced;
	pick->effect = XWA_EFFECT_NONE;
	if (rules->has_shielded && (record->flags & XWA_EXPLOSION_RECORD_SHIELDED)) {
		pick->effect = Effects_TableEffect(&rules->shielded, record->source_type, record->weapon_type,
										   &pick->rule_entry);
		if (pick->effect != XWA_EFFECT_NONE)
			pick->rule_entry |= XWA_EFFECT_RULE_SHIELDED;
	}
	if (pick->effect == XWA_EFFECT_NONE)
		pick->effect =
			Effects_TableEffect(&rules->rule, record->source_type, record->weapon_type, &pick->rule_entry);
}

int XwaEffects_Reload(char* error, size_t error_size) {
	if (!XwaModFiles_Check(XWA_EFFECTS_MOD_PATH, 1, error, error_size))
		return 0;
	XwaEffects_Init();
	XwaEffects_LoadMission();
	/* model rules point to effects by index, so resolve them again */
	XwaModelSettings_ReadGroupAgain("effects");
	XwaEffectRecords_PickAllEffects();
	return 1;
}

/* ---- the `effects` group of the model settings files ---- */

/* A model's own effects: a rule for each cause it names, and for `dying` and `chaff` at RULE_DYING and
   RULE_CHAFF. */
typedef struct ModelEffects {
	CauseRules rules[RULE_COUNT]; /* `present` where the model has an entry */
	float scale;                  /* 0 without one */
} ModelEffects;

static ModelEffects* s_modelEffects[OBJ_Count];

static void Effects_FreeModel(ModelEffects* model) {
	if (!model)
		return;
	for (int r = 0; r < RULE_COUNT; ++r)
		Effects_FreeRules(&model->rules[r]);
	free(model);
}

void XwaEffects_ClearModelSettings(void) {
	for (int i = 0; i < OBJ_Count; ++i) {
		Effects_FreeModel(s_modelEffects[i]);
		s_modelEffects[i] = NULL;
	}
}

void XwaEffects_ReadModelSettings(unsigned int objectType, const char* path,
								  const struct AeronConfigNode* group) {
	if (objectType >= OBJ_Count || group == NULL)
		return;
	if (AeronConfigNode_Type(group) != AERON_CONFIG_MAP) {
		Effects_WarnAt(path, Effects_Line(group), group, "effects isn't a map. It is ignored");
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
			if (Effects_ReadRangeFrom(&file, value, "effects.scale", 1e-3f, &scale))
				model->scale = scale.low;
			continue;
		}
		int rule = Effects_StateRule(key);
		for (int c = 1; c < XWA_EFFECT_CAUSE_COUNT && rule < 0; ++c)
			if (strcmp(XwaEffectCause_Name(c), key) == 0)
				rule = c;
		if (rule < 0) {
			Effects_WarnAt(path, Effects_Line(value), value,
						   "effects.%s isn't a cause, dying, chaff or scale. It is ignored", key);
			continue;
		}
		/* read as a rule, and resolved at once: the effect files are read by now */
		NamedCauseRules named;
		memset(&named, 0, sizeof named);
		named.present = 1;
		snprintf(named.path, sizeof named.path, "%s", path);
		named.line = Effects_Line(value);
		Effects_ReadRule(&file, value, key, rule >= RULE_DYING ? RULE_READ_MODEL_DYING : RULE_READ_MODEL,
						 &named, &named.rule);
		Effects_FreeRules(&model->rules[rule]);
		Effects_ResolveCause(&named, &model->rules[rule]);
		Effects_FreeNamedRules(&named);
		if (rule < XWA_EFFECT_CAUSE_COUNT && XwaEffectCause_HasExplosion(rule)) {
			Effects_CheckEndless(&model->rules[rule].rule, checked);
			Effects_CheckEndless(&model->rules[rule].shielded, checked);
		}
	}
	free(checked);
	Effects_FreeModel(s_modelEffects[objectType]);
	s_modelEffects[objectType] = model;
}

/* Returns the effects of the model that object type `type` loads, or NULL. */
static const ModelEffects* Effects_ModelOf(int type) {
	if (type <= 0 || type >= OBJ_Count)
		return NULL;
	XwaModelSettings_Ensure((unsigned int)type);
	return s_modelEffects[type];
}

/* ---- picking an effect, from the model and the rules ---- */

/* Picks the effect of rule `rule` (a cause, RULE_DYING or RULE_CHAFF) for `record`: the model's own rule
   first, then the mod's rule, then the stock rule, each when the one before gives no effect. Sets the pick's
   effect, rule entry, `unplaced` and scale. `unplaced` (the rule's `draw_dropped`) always comes from the
   mod's or the stock rule. */
static void Effects_PickFromRules(int rule, const XwaExplosionRecord* record, XwaEffectPick* pick) {
	const ModelEffects* model = Effects_ModelOf(record->source_type);
	if (model && model->scale > 0.0f)
		pick->scale = model->scale;
	if (model && model->rules[rule].present) {
		Effects_RuleEffect(&model->rules[rule], record, pick);
		pick->unplaced = s_effects.causes[rule].present ? s_effects.causes[rule].unplaced : 1;
		if (pick->effect != XWA_EFFECT_NONE) {
			pick->rule_entry |= XWA_EFFECT_RULE_MODEL;
			return;
		}
	}
	if (!s_effects.causes[rule].present)
		return;
	Effects_RuleEffect(&s_effects.causes[rule], record, pick);
	if (pick->effect == XWA_EFFECT_NONE && s_effects.stock_causes[rule].present)
		Effects_RuleEffect(&s_effects.stock_causes[rule], record, pick);
}

uint16_t XwaEffects_PickVariant(int effect_index, uint32_t explosion_id, uint32_t start_tick) {
	const XwaEffect* effect = XwaEffects_Effect(effect_index);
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

XwaEffectPick XwaEffects_Pick(const XwaExplosionRecord* record, uint32_t explosion_id) {
	XwaEffectPick pick = { XWA_EFFECT_NONE, 0, 1, XWA_EFFECT_RULE_NONE, 1.0f };
	if (!record || record->cause >= XWA_EFFECT_CAUSE_COUNT)
		return pick;
	/* a part that breaks off: the rules match the craft that lost it */
	XwaExplosionRecord craft;
	if (record->cause == XWA_EFFECT_CAUSE_PART_DETACHED && record->model_type != 0) {
		craft = *record;
		craft.source_type = record->model_type;
		Effects_PickFromRules(record->cause, &craft, &pick);
		pick.variant = XwaEffects_PickVariant(pick.effect, explosion_id, record->start_tick);
		return pick;
	}
	Effects_PickFromRules(record->cause, record, &pick);
	pick.variant = XwaEffects_PickVariant(pick.effect, explosion_id, record->start_tick);
	return pick;
}

XwaEffectPick XwaEffects_PickDying(int object_type, uint32_t slot, uint32_t start_tick) {
	XwaEffectPick pick = { XWA_EFFECT_NONE, 0, 1, XWA_EFFECT_RULE_NONE, 1.0f };
	XwaExplosionRecord record;
	memset(&record, 0, sizeof record);
	record.source_type = (uint16_t)object_type;
	record.start_tick = start_tick;
	Effects_PickFromRules(RULE_DYING, &record, &pick);
	pick.variant = XwaEffects_PickVariant(pick.effect, slot, start_tick);
	return pick;
}

XwaEffectPick XwaEffects_PickChaff(int object_type, uint32_t slot, uint32_t start_tick) {
	XwaEffectPick pick = { XWA_EFFECT_NONE, 0, 1, XWA_EFFECT_RULE_NONE, 1.0f };
	XwaExplosionRecord record;
	memset(&record, 0, sizeof record);
	record.source_type = (uint16_t)object_type;
	record.start_tick = start_tick;
	Effects_PickFromRules(RULE_CHAFF, &record, &pick);
	pick.variant = XwaEffects_PickVariant(pick.effect, slot, start_tick);
	return pick;
}

/* ---- how long an effect plays ---- */

static float Effects_RandomValue(uint32_t explosion_id, uint32_t start_tick, uint32_t layer, uint32_t copy,
								 const XwaEffectRange* range, uint32_t key, int log_scale) {
	const float fraction =
		range->high > range->low
			? XwaEffectHash_Fraction(XwaEffectHash(explosion_id, start_tick, layer, copy, key))
			: 0.0f;
	return XwaEffectRange_Value(range, fraction, log_scale);
}

int XwaEffects_LayerVariant(const XwaExplosionRecord* record, uint32_t explosion_id, int layer_index) {
	const XwaEffectLayer* layer = XwaEffects_Layer(layer_index);
	if (!layer || !record || layer->kind != XWA_EFFECT_LAYER_VARIANTS || layer->variant_count < 1)
		return -1;
	float total = 0.0f;
	for (int v = 0; v < layer->variant_count; ++v)
		total += fmaxf(s_effects.variants[layer->first_variant + v].weight, 0.0f);
	if (!(total > 0.0f))
		return layer->first_variant;
	const float at =
		XwaEffectHash_Fraction(XwaEffectHash(explosion_id, record->start_tick, (uint32_t)layer_index,
											 0xffffffffu, XWA_EFFECT_KEY_LAYER_VARIANT)) *
		total;
	float sum = 0.0f;
	for (int v = 0; v < layer->variant_count; ++v) {
		sum += fmaxf(s_effects.variants[layer->first_variant + v].weight, 0.0f);
		if (at < sum)
			return layer->first_variant + v;
	}
	return layer->first_variant + layer->variant_count - 1;
}

int XwaEffects_LayerWhen(int layer_index, const XwaExplosionRecord* record, int has_object) {
	const XwaEffectLayer* layer = XwaEffects_Layer(layer_index);
	if (!layer)
		return 0;
	const uint8_t flags = record ? record->flags : 0;
	const int facts[XWA_EFFECT_FACT_COUNT] = {
		[XWA_EFFECT_FACT_OBJECT] = has_object != 0,
		[XWA_EFFECT_FACT_SURFACE] = (flags & XWA_EXPLOSION_RECORD_HAS_NORMAL) != 0,
		[XWA_EFFECT_FACT_HULL_MARK] = (flags & XWA_EXPLOSION_RECORD_HULL_MARK) != 0,
	};
	for (int f = 0; f < XWA_EFFECT_FACT_COUNT; ++f)
		if (layer->when[f] != XWA_EFFECT_WHEN_ALWAYS && (layer->when[f] == XWA_EFFECT_WHEN_TRUE) != facts[f])
			return 0;
	return 1;
}

int XwaEffects_CopyCount(const XwaExplosionRecord* record, uint32_t explosion_id, int layer_index) {
	const XwaEffectLayer* layer = XwaEffects_Layer(layer_index);
	if (!layer || !record || layer->kind == XWA_EFFECT_LAYER_VARIANTS)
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

float XwaEffects_SourceLength(const XwaEffectLength* length, const XwaExplosionRecord* record) {
	float metres = (float)record->source_length * AERON_OPT_METERS_PER_UNIT;
	if (length->shared && record->count > 1)
		metres /= (float)record->count;
	return metres;
}

float XwaEffects_Scale(const XwaExplosionRecord* record) {
	return record && record->scale > 0.0f ? record->scale : 1.0f;
}

float XwaEffects_ModelScale(int object_type) {
	const ModelEffects* model = Effects_ModelOf(object_type);
	return model && model->scale > 0.0f ? model->scale : 1.0f;
}

void XwaEffects_CopyTiming(const XwaExplosionRecord* record, uint32_t explosion_id, int layer_index,
						   uint32_t copy_index, XwaEffectCopyTiming* out) {
	const XwaEffectLayer* layer = XwaEffects_Layer(layer_index);
	memset(out, 0, sizeof *out);
	if (!layer)
		return;
	const uint32_t l = (uint32_t)layer_index, c = copy_index, start_tick = record->start_tick;
	float size =
		Effects_RandomValue(explosion_id, start_tick, l, c, &layer->size.value, XWA_EFFECT_KEY_SIZE, 1);
	if (layer->size.of_source) {
		size *= XwaEffects_SourceLength(&layer->size, record);
		if (layer->size.min_m > 0.0f)
			size = fmaxf(size, layer->size.min_m);
		if (layer->size.max_m > 0.0f)
			size = fminf(size, layer->size.max_m);
	}
	size *= XwaEffects_Scale(record);
	out->size_m = size;
	out->delay_s =
		Effects_RandomValue(explosion_id, start_tick, l, c, &layer->delay_ms, XWA_EFFECT_KEY_DELAY, 0) *
		0.001f;
	out->play_speed =
		Effects_RandomValue(explosion_id, start_tick, l, c, &layer->speed, XWA_EFFECT_KEY_SPEED, 1);
	if (layer->speed_reference_m > 0.0f && size > 0.0f)
		out->play_speed *= powf(size / layer->speed_reference_m, -layer->speed_follows_size);
	out->start_s =
		Effects_RandomValue(explosion_id, start_tick, l, c, &layer->start_ms, XWA_EFFECT_KEY_START, 0) *
		0.001f;
	if (layer->has_duration)
		out->duration_s = Effects_RandomValue(explosion_id, start_tick, l, c, &layer->duration_ms,
											  XWA_EFFECT_KEY_DURATION, 1) *
						  0.001f;
	if (layer->has_frames_per_s)
		out->frames_per_s = Effects_RandomValue(explosion_id, start_tick, l, c, &layer->frames_per_s,
												XWA_EFFECT_KEY_FRAMES_PER_S, 1);
}

/* Returns when a copy of `layer` stops playing, in seconds from the explosion's start, or -1 when it never
   ends by itself: it loops, or it plays for as long as its effect lasts. */
static double Effects_CopyEnd(const XwaEffectLayer* layer, const XwaEffectCopyTiming* timing) {
	double length = 0.0;
	int index;
	switch (layer->kind) {
		case XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK:
		case XWA_EFFECT_LAYER_VOLUME:
			if (layer->kind == XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK) {
				if (layer->loop)
					return -1.0;
				index = Effects_NameIndex(s_effects.sixways, s_effects.sixway_count, layer->asset);
				length = index >= 0 && s_effects.sixway_seconds ? s_effects.sixway_seconds[index] : 0.0;
			} else {
				index = Effects_NameIndex(s_effects.volumes, s_effects.volume_count, layer->asset);
				length = index >= 0 && s_effects.volume_seconds ? s_effects.volume_seconds[index] : 0.0;
			}
			if (!(timing->play_speed > 0.0f))
				return -1.0;
			return timing->delay_s + fmax(length - timing->start_s, 0.0) / timing->play_speed;
		case XWA_EFFECT_LAYER_FLAT_FLIPBOOK:
			if (layer->image_group <= 0) {
				/* a flat flipbook file ends as a six-way flipbook does */
				if (layer->loop || !(timing->play_speed > 0.0f))
					return -1.0;
				length = layer->flat >= 0 && layer->flat < s_effects.flat_count
							 ? s_effects.flats[layer->flat].seconds
							 : 0.0;
				return timing->delay_s + fmax(length - timing->start_s, 0.0) / timing->play_speed;
			}
			if (timing->duration_s > 0.0f)
				return timing->delay_s + timing->duration_s;
			if (layer->loop)
				return -1.0;
			if (!(timing->frames_per_s > 0.0f) || !(timing->play_speed > 0.0f))
				return timing->delay_s;
			/* each image once */
			length = layer->flat >= 0 && layer->flat < s_effects.flat_count
						 ? (double)s_effects.flats[layer->flat].images
						 : 0.0;
			return timing->delay_s + length / (timing->frames_per_s * timing->play_speed);
		case XWA_EFFECT_LAYER_PARTICLES: {
			/* when its last particle can die: after it stops emitting, as long as its particles and their
			   trails' can live */
			const XwaEffectEmitter* emitter = XwaEffects_Emitter(layer->emitter);
			if (!emitter)
				return timing->delay_s;
			if (emitter->emit_whole_life || !emitter->has_emit_ms)
				return -1.0;
			const XwaEffectEmitter* trail = XwaEffects_Emitter(emitter->trail);
			return timing->delay_s +
				   0.001 * ((double)emitter->emit_ms.high + (double)emitter->lifetime_ms.high +
							(trail ? (double)trail->lifetime_ms.high : 0.0));
		}
		case XWA_EFFECT_LAYER_RIBBON:
			/* it grows for as long as its effect lasts */
			return -1.0;
		default:
			return timing->delay_s + timing->duration_s;
	}
}

/* Returns whether `layer` plays a six-way flipbook or a flat flipbook file. Only these count for
   `lifetime_ms: flipbook`. */
static int Effects_PlaysFlipbook(const XwaEffectLayer* layer) {
	return layer->kind == XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK ||
		   (layer->kind == XWA_EFFECT_LAYER_FLAT_FLIPBOOK && layer->image_group <= 0);
}

/* Returns when the last copy of layers `first` to `first + count - 1` ends, in seconds, for the lifetime of
   the explosion of `record`, which has an object. Returns 0 when none ends. A layer of variants counts with
   its variant's layers. With `flipbooks`, only the layers that play a six-way or flat flipbook file count. */
static double Effects_LayersEnd(const XwaExplosionRecord* record, uint32_t explosion_id, int first, int count,
								int flipbooks, XwaEffectVariantChoice choose, void* user, int depth) {
	double seconds = 0.0;
	for (int k = first; k < first + count; ++k) {
		const XwaEffectLayer* layer = &s_effects.layers[k];
		if (!XwaEffects_LayerWhen(k, record, 1))
			continue;
		if (layer->kind == XWA_EFFECT_LAYER_VARIANTS) {
			const int chosen = choose ? choose(k, user) : -1;
			const XwaEffectVariant* variant =
				XwaEffects_Variant(chosen >= 0 ? chosen : XwaEffects_LayerVariant(record, explosion_id, k));
			if (variant && depth < 8)
				seconds = fmax(seconds,
							   Effects_LayersEnd(record, explosion_id, variant->first_layer,
												 variant->layer_count, flipbooks, choose, user, depth + 1));
			continue;
		}
		if (flipbooks && !Effects_PlaysFlipbook(layer))
			continue;
		const int copies = XwaEffects_CopyCount(record, explosion_id, k);
		for (int c = 0; c < copies; ++c) {
			XwaEffectCopyTiming timing;
			XwaEffects_CopyTiming(record, explosion_id, k, (uint32_t)c, &timing);
			seconds = fmax(seconds, Effects_CopyEnd(layer, &timing));
		}
	}
	return seconds;
}

uint32_t XwaEffects_LifetimeTicks(const XwaExplosionRecord* record, uint32_t explosion_id) {
	return XwaEffects_LifetimeTicksChoosing(record, explosion_id, NULL, NULL);
}

uint32_t XwaEffects_LifetimeTicksChoosing(const XwaExplosionRecord* record, uint32_t explosion_id,
										  XwaEffectVariantChoice choose, void* user) {
	const XwaEffect* effect = record ? XwaEffects_Effect(record->effect) : NULL;
	const XwaEffectVariant* variant = effect && record->variant < effect->variant_count
										  ? XwaEffects_Variant(effect->first_variant + record->variant)
										  : NULL;
	if (!variant)
		return 0;
	double seconds = 0.0;
	if (effect->has_lifetime) {
		seconds = Effects_RandomValue(explosion_id, record->start_tick, 0xffffu, 0, &effect->lifetime_ms,
									  XWA_EFFECT_KEY_LIFETIME, 1) *
				  0.001;
	} else {
		seconds = Effects_LayersEnd(record, explosion_id, variant->first_layer, variant->layer_count,
									effect->lifetime_flipbook, choose, user, 0);
	}
	/* to the next tick: the game ends the explosion on the first step after its lifetime */
	const double ticks = ceil(seconds / 0.004 - 1e-6);
	if (!(ticks >= 1.0))
		return 0;
	return ticks >= 2147483647.0 ? 2147483647u : (uint32_t)ticks;
}

/* ---- random values ---- */

/* Mixes the bits of `x`: a 32-bit integer hash finaliser (Chris Wellons' "lowbias32"). */
static uint32_t Effects_Mix(uint32_t x) {
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

uint32_t XwaEffectHash(uint32_t explosion_id, uint32_t start_tick, uint32_t layer, uint32_t copy,
					   uint32_t key) {
	uint32_t h = Effects_Mix(explosion_id * 0x9e3779b9u + 0x632be5abu);
	h = Effects_Mix(h ^ start_tick * 0x85ebca6bu);
	h = Effects_Mix(h ^ layer * 0xc2b2ae35u);
	h = Effects_Mix(h ^ copy * 0x27d4eb2fu);
	return Effects_Mix(h ^ key * 0x165667b1u);
}

uint32_t XwaEffectHash_WorldPoint(const int32_t world[3]) {
	const uint32_t h = Effects_Mix(Effects_Mix((uint32_t)world[0]) ^ (uint32_t)world[1] * 0x9e3779b9u);
	return Effects_Mix(h ^ (uint32_t)world[2] * 0x85ebca6bu);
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
