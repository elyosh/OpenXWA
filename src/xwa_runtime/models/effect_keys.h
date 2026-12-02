#ifndef XWA_RUNTIME_MODELS_EFFECT_KEYS_H
#define XWA_RUNTIME_MODELS_EFFECT_KEYS_H

/* The keys of effects.yaml (modding/effects.md), in one table for each map that has keys: the file, an
 * effect, a layer and so on. The loader checks a map's keys against its table, and the effect editor builds
 * its widgets from the tables: each key's type, its section, its limits, its default and its help.
 *
 * A key's `where` bits say where it's taken: in the layer table, the layer kinds (1 << XwaEffectLayerKind);
 * in the other tables, the XWA_EFFECT_WHERE_* bits of that table, or XWA_EFFECT_WHERE_ANY. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The maps that have keys. */
typedef enum XwaEffectKeyTableId {
	XWA_EFFECT_KEYS_FILE = 0,       /* the file's sections */
	XWA_EFFECT_KEYS_EFFECT,         /* an effect */
	XWA_EFFECT_KEYS_VARIANT,        /* a variant of an effect, or of a layer of variants */
	XWA_EFFECT_KEYS_LAYER_VARIANTS, /* a layer of variants */
	XWA_EFFECT_KEYS_LAYER,          /* a layer, with its kind's key */
	XWA_EFFECT_KEYS_LENGTH,         /* a length: {of: source, scale, ...} or {metres} */
	XWA_EFFECT_KEYS_SIZE_START_END, /* a shockwave's or a ribbon's size: {start, end} */
	XWA_EFFECT_KEYS_COUNT,          /* count: {per_mesh} */
	XWA_EFFECT_KEYS_OFFSET,         /* offset */
	XWA_EFFECT_KEYS_SPREAD,         /* spread */
	XWA_EFFECT_KEYS_MOTION,         /* a thrown layer's motion */
	XWA_EFFECT_KEYS_SPEED,          /* speed that follows the size */
	XWA_EFFECT_KEYS_LOOP,           /* a six-way layer's loop */
	XWA_EFFECT_KEYS_WHEN,           /* when */
	XWA_EFFECT_KEYS_ROTATION,       /* a volume's rotation */
	XWA_EFFECT_KEYS_EFFECT_LIGHT,   /* an effect's or a variant's light */
	XWA_EFFECT_KEYS_DYING_ENTRY,    /* a while_dying entry */
	XWA_EFFECT_KEYS_RATE,           /* a while_dying entry's rate_per_s: {start, end} */
	XWA_EFFECT_KEYS_RULE,           /* a rule, of the file or of a model's settings */
	XWA_EFFECT_KEYS_EMITTER,        /* an emitter, with its particles' keys */
	XWA_EFFECT_KEYS_LOOK,           /* an emitter's look */
	XWA_EFFECT_KEYS_PLAY,           /* how a particle plays its look */
	XWA_EFFECT_KEYS_START_END,      /* a particle's value over its life: {start, end}, and power for size_m */
	XWA_EFFECT_KEYS_LIGHT,          /* a light of the lights section, or an emitter's own light */
	XWA_EFFECT_KEY_TABLE_COUNT,
	XWA_EFFECT_KEYS_NONE = -1,
} XwaEffectKeyTableId;

/* The types of values, for the editor's widgets. A key can also take the words of its `words` in place of its
 * value, such as `random` for a roll or `whole_life` for emit_ms. */
typedef enum XwaEffectValueType {
	XWA_EFFECT_VALUE_NUMBER = 0, /* one number */
	XWA_EFFECT_VALUE_RANGE,      /* a number or [low, high] */
	XWA_EFFECT_VALUE_COUNT,      /* a whole number or range, or {per_mesh: TYPE} */
	XWA_EFFECT_VALUE_LENGTH,     /* {of: source, scale, min_m, max_m, shared, per_pixel} or {metres} */
	XWA_EFFECT_VALUE_SIZE,       /* a length, or {start, end} of lengths */
	XWA_EFFECT_VALUE_VECTOR,     /* [x, y, z] */
	XWA_EFFECT_VALUE_COLOR,      /* [r, g, b], each channel a number or a range */
	XWA_EFFECT_VALUE_START_END,  /* a value, or {start, end}, with power for size_m */
	XWA_EFFECT_VALUE_CHOICE,     /* one of `words` */
	XWA_EFFECT_VALUE_BOOL,       /* true or false */
	XWA_EFFECT_VALUE_CURVE,      /* lens_flare [[ms, strength]], or a light's [[ms, [r, g, b], power_w]] */
	XWA_EFFECT_VALUE_RAMP,       /* fire_ramp [[place, [r, g, b]]] */
	XWA_EFFECT_VALUE_ASSET,      /* the name of a six-way or flat flipbook or a volume, or an image group */
	XWA_EFFECT_VALUE_NAME,       /* the name of an emitter, a light or an effect */
	XWA_EFFECT_VALUE_LIGHT,      /* a light's name, none, or a light of its own (a map) */
	XWA_EFFECT_VALUE_MAP,        /* keys of their own: `sub_table` */
	XWA_EFFECT_VALUE_LIST,       /* layers, variants, while_dying entries */
} XwaEffectValueType;

/* The inspector's sections. */
typedef enum XwaEffectKeySection {
	XWA_EFFECT_SECTION_GENERAL = 0,
	XWA_EFFECT_SECTION_LOOK,
	XWA_EFFECT_SECTION_SIZE,
	XWA_EFFECT_SECTION_TIMING,
	XWA_EFFECT_SECTION_PLACEMENT, /* placement and motion */
	XWA_EFFECT_SECTION_OPACITY,
	XWA_EFFECT_SECTION_VISIBILITY,
	XWA_EFFECT_SECTION_LIGHT,
	XWA_EFFECT_SECTION_EMISSION,  /* an emitter: how many particles, when and where */
	XWA_EFFECT_SECTION_PARTICLES, /* each particle */
	XWA_EFFECT_SECTION_COUNT,
} XwaEffectKeySection;

/* What a name names, for XWA_EFFECT_VALUE_ASSET and XWA_EFFECT_VALUE_NAME. */
typedef enum XwaEffectNameKind {
	XWA_EFFECT_NAMES_NONE = 0,
	XWA_EFFECT_NAMES_SIXWAY,        /* flight/effects/flipbooks/<name>_sixway.yaml */
	XWA_EFFECT_NAMES_VOLUME,        /* flight/effects/volumes/<name>.volume */
	XWA_EFFECT_NAMES_FLAT_OR_GROUP, /* flight/effects/flipbooks/<name>_flat.yaml, or an image group */
	XWA_EFFECT_NAMES_GROUP,         /* an image group */
	XWA_EFFECT_NAMES_EMITTER,
	XWA_EFFECT_NAMES_LIGHT,
	XWA_EFFECT_NAMES_EFFECT,
	XWA_EFFECT_NAMES_MESH_TYPE, /* a mesh type, such as fuselage */
	XWA_EFFECT_NAMES_GENUS,
	XWA_EFFECT_NAMES_OBJECT_TYPE,
	XWA_EFFECT_NAMES_WEAPON,
} XwaEffectNameKind;

/* Taken in every place of its table. */
#define XWA_EFFECT_WHERE_ANY 0xffffffffu

/* XWA_EFFECT_KEYS_VARIANT: an effect's variant, which can have its own light. */
#define XWA_EFFECT_WHERE_EFFECT_VARIANT (1u << 0)
#define XWA_EFFECT_WHERE_LAYER_VARIANT (1u << 1)
/* XWA_EFFECT_KEYS_LENGTH: a sprite's size, which can be per pixel. */
#define XWA_EFFECT_WHERE_SPRITE_SIZE (1u << 0)
#define XWA_EFFECT_WHERE_OTHER_LENGTH (1u << 1)
/* XWA_EFFECT_KEYS_START_END: a particle's size, which has a power. */
#define XWA_EFFECT_WHERE_SIZE_OVER_LIFE (1u << 0)
#define XWA_EFFECT_WHERE_OTHER_OVER_LIFE (1u << 1)
/* XWA_EFFECT_KEYS_LOOK: a six-way look, a sprite look. */
#define XWA_EFFECT_WHERE_SIXWAY_LOOK (1u << 0)
#define XWA_EFFECT_WHERE_SPRITE_LOOK (1u << 1)
/* XWA_EFFECT_KEYS_RULE: the kinds of rules. */
#define XWA_EFFECT_WHERE_CAUSE_RULE (1u << 0)     /* a cause's rule in effects.yaml */
#define XWA_EFFECT_WHERE_SHIELDED_RULE (1u << 1)  /* its `shielded` part */
#define XWA_EFFECT_WHERE_DYING_RULE (1u << 2)     /* the `dying` and `chaff` rules */
#define XWA_EFFECT_WHERE_MODEL_RULE (1u << 3)     /* a model's own rule for a cause */
#define XWA_EFFECT_WHERE_MODEL_SHIELDED (1u << 4) /* its `shielded` part */
#define XWA_EFFECT_WHERE_MODEL_DYING (1u << 5)    /* a model's own `dying` or `chaff` */

typedef struct XwaEffectKeyInfo {
	const char* name;
	uint32_t where;
	uint8_t type;    /* XwaEffectValueType */
	uint8_t section; /* XwaEffectKeySection */
	uint8_t names;   /* XwaEffectNameKind, for ASSET and NAME */
	uint8_t integer; /* written as a whole number */
	uint8_t main;    /* always shown in the inspector, with its default greyed out when it isn't set */
	uint8_t logarithmic;
	const char* unit; /* "ms", "m", "m/s", "deg" ..., or NULL */
	/* the widget's limits and how fast a drag changes the value; the loader has its own checks */
	float min, max, speed;
	const char* default_yaml; /* the default, as YAML text, or NULL when there's none */
	const char* const* words; /* the words it takes in place of a value, NULL-terminated, or NULL */
	int8_t sub_table;         /* XwaEffectKeyTableId of its keys, for a map, or XWA_EFFECT_KEYS_NONE */
	const char* help;
} XwaEffectKeyInfo;

/* The keys of a table, and their count. */
const XwaEffectKeyInfo* XwaEffectKeys_Table(XwaEffectKeyTableId table, int* count);
/* The key named `name` in a table, or NULL. */
const XwaEffectKeyInfo* XwaEffectKeys_Find(XwaEffectKeyTableId table, const char* name);
/* Whether `key` is taken in a place of `where` bits. */
static inline int XwaEffectKeys_Takes(const XwaEffectKeyInfo* key, uint32_t where) {
	return key && (key->where & where) != 0;
}

#ifdef __cplusplus
}
#endif

#endif
