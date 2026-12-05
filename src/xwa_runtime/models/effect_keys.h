#ifndef XWA_RUNTIME_MODELS_EFFECT_KEYS_H
#define XWA_RUNTIME_MODELS_EFFECT_KEYS_H

/* The keys of effects.yaml (modding/effects.md), in one table for each map that has keys: the file, an
 * effect, a layer and so on. The loader checks a map's keys against its table, and the effect editor builds
 * its widgets from the tables: each key's type, its section, its limits, what the game does without it, and
 * its help.
 *
 * A key's `where` bits say where the key is allowed. In the layer table, they're layer kinds
 * (1 << XwaEffectLayerKind). In the other tables, they're the table's XWA_EFFECT_WHERE_* bits, or
 * XWA_EFFECT_WHERE_ANY. */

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
	XWA_EFFECT_KEYS_LOOP,           /* the stretch that a layer or a look loops */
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
	XWA_EFFECT_VALUE_NUMBER = 0,     /* one number */
	XWA_EFFECT_VALUE_RANGE,          /* a number or [low, high] */
	XWA_EFFECT_VALUE_COUNT,          /* a whole number or range, or {per_mesh: TYPE} */
	XWA_EFFECT_VALUE_LENGTH,         /* {of: source, scale, min_m, max_m, shared, per_pixel} or {metres} */
	XWA_EFFECT_VALUE_SIZE,           /* a length, or {start, end} of lengths */
	XWA_EFFECT_VALUE_VECTOR,         /* [x, y, z] */
	XWA_EFFECT_VALUE_COLOR,          /* [r, g, b], each channel a number or a range */
	XWA_EFFECT_VALUE_START_END,      /* a value, or {start, end}, with power for size_m */
	XWA_EFFECT_VALUE_CHOICE,         /* one of `words` */
	XWA_EFFECT_VALUE_BOOL,           /* true or false */
	XWA_EFFECT_VALUE_CURVE_STRENGTH, /* a lens flare's strength over time: [[ms, strength], ...] */
	XWA_EFFECT_VALUE_CURVE_LIGHT, /* a light's colour and power over time: [[ms, [r, g, b], power_w], ...] */
	XWA_EFFECT_VALUE_RAMP,        /* fire_ramp [[place, [r, g, b]]] */
	XWA_EFFECT_VALUE_ASSET,       /* the name of a flipbook or a volume, or an image group */
	XWA_EFFECT_VALUE_NAME,        /* the name of an emitter, a light or an effect */
	XWA_EFFECT_VALUE_LIGHT,       /* a light's name, none, or a light of its own (a map) */
	XWA_EFFECT_VALUE_MAP,         /* keys of their own: `sub_table` */
	XWA_EFFECT_VALUE_LIST,        /* layers, variants, while_dying entries */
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
	/* a flipbook, flight/effects/flipbooks/<name>.yaml, six-way or flat, or an image group */
	XWA_EFFECT_NAMES_FLIPBOOK_OR_GROUP,
	XWA_EFFECT_NAMES_VOLUME, /* flight/effects/volumes/<name>.volume */
	XWA_EFFECT_NAMES_GROUP,         /* an image group */
	XWA_EFFECT_NAMES_EMITTER,
	XWA_EFFECT_NAMES_LIGHT,
	XWA_EFFECT_NAMES_EFFECT,
	XWA_EFFECT_NAMES_MESH_TYPE, /* a mesh type, such as fuselage */
	XWA_EFFECT_NAMES_GENUS,
	XWA_EFFECT_NAMES_OBJECT_TYPE,
	XWA_EFFECT_NAMES_WEAPON,
} XwaEffectNameKind;

/* A word that a key accepts instead of a value, and the text that the editor shows for it. Most words read
   well as they are, such as "random". Others get a label, such as `whole_life`, which the editor shows as "as
   long as its effect lasts". */
typedef struct XwaEffectWord {
	const char* word;
	const char* label;
} XwaEffectWord;

/* What the game does when a map doesn't have a key. */
typedef enum XwaEffectUnset {
	XWA_EFFECT_UNSET_DEFAULT = 0, /* it uses default_yaml; a key without one is needed */
	XWA_EFFECT_UNSET_AUTO,        /* the game works it out, as unset_text says */
	XWA_EFFECT_UNSET_OFF,         /* it's off; unset_text says what that means, such as "none" */
} XwaEffectUnset;

/* A condition on another setting of the same map. The editor shows some settings only when they apply, such
   as a spread's axis, which only a disc, a ring or a line has. */
typedef struct XwaEffectCondition {
	/* the other setting; NULL ends a list */
	const char* key;
	/* XwaEffectFlipbookKind: it holds when the other setting is a look of flipbooks of this kind; an image
	   group counts as flat. 0 for the other conditions */
	uint8_t flipbook;
	/* it holds when the other setting has one of these words, which end with NULL. Without words, it holds
	   when the other setting has a value, or, for a yes-or-no setting, when it's on */
	const char* const* any_of;
	uint8_t negate; /* turns the condition around */
	uint32_t where; /* it's checked only in these places of the map's table, and holds elsewhere; 0 for all */
} XwaEffectCondition;

/* What the game does without a setting in some places, or when some other settings have some values. It
   replaces the key's own `unset` and `unset_text`. In a list, the first case that holds wins. */
typedef struct XwaEffectUnsetCase {
	uint32_t where;                  /* the places of the table where the case applies; 0 for all */
	const XwaEffectCondition* needs; /* the conditions that must also hold, or NULL */
	uint8_t unset;                   /* XwaEffectUnset */
	const char* text;                /* what the editor shows; NULL ends a list */
} XwaEffectUnsetCase;

/* An entry of the editor's form menu that writes one key: one key of a group of keys that exclude each other,
   or a map that holds only this key. */
typedef struct XwaEffectKeyForm {
	const char* key;   /* the key that it writes; NULL ends a list */
	const char* label; /* the form's name in the form menu, such as "by x, y, z" */
	/* the conditions on the map's other settings for the menu to offer the form, ending with a NULL key, or
	   NULL for always. The menu always shows the form in use. */
	const XwaEffectCondition* needs;
} XwaEffectKeyForm;

/* Keys of a map that exclude each other, such as a layer's two offsets: the loader refuses a map that has
   more than one of them. The editor shows them as one row, with a form for each key. */
typedef struct XwaEffectKeyGroup {
	const char* label; /* NULL ends a list */
	const char* help;
	const char* unset_text; /* what the game does when the map has none of the keys, such as "none" */
	const XwaEffectKeyForm* forms;
} XwaEffectKeyGroup;

/* Allowed everywhere in its table. */
#define XWA_EFFECT_WHERE_ANY 0xffffffffu

/* XWA_EFFECT_KEYS_VARIANT: an effect's variant, which can have its own light. */
#define XWA_EFFECT_WHERE_EFFECT_VARIANT (1u << 0)
#define XWA_EFFECT_WHERE_LAYER_VARIANT (1u << 1)
/* XWA_EFFECT_KEYS_LENGTH: a flat flipbook's or an image group's size, which can be per pixel. */
#define XWA_EFFECT_WHERE_FLAT_SIZE (1u << 0)
#define XWA_EFFECT_WHERE_OTHER_LENGTH (1u << 1)
/* XWA_EFFECT_KEYS_START_END: a particle's size, which has a power. */
#define XWA_EFFECT_WHERE_SIZE_OVER_LIFE (1u << 0)
#define XWA_EFFECT_WHERE_OTHER_OVER_LIFE (1u << 1)
/* XWA_EFFECT_KEYS_LOOK: a look of six-way flipbooks, a look of flat flipbooks and image groups. */
#define XWA_EFFECT_WHERE_SIXWAY_LOOK (1u << 0)
#define XWA_EFFECT_WHERE_FLAT_LOOK (1u << 1)
/* XWA_EFFECT_KEYS_RULE: the kinds of rules. */
#define XWA_EFFECT_WHERE_CAUSE_RULE (1u << 0)     /* a cause's rule in effects.yaml */
#define XWA_EFFECT_WHERE_SHIELDED_RULE (1u << 1)  /* its `shielded` part */
#define XWA_EFFECT_WHERE_DYING_RULE (1u << 2)     /* the `dying` and `chaff` rules */
#define XWA_EFFECT_WHERE_MODEL_RULE (1u << 3)     /* a model's own rule for a cause */
#define XWA_EFFECT_WHERE_MODEL_SHIELDED (1u << 4) /* its `shielded` part */
#define XWA_EFFECT_WHERE_MODEL_DYING (1u << 5)    /* a model's own `dying` or `chaff` */

typedef struct XwaEffectKeyInfo {
	const char* name;
	/* what the editor calls the setting, such as "Rate per second". Keys that the editor doesn't show, such
	   as the file's sections, have none. */
	const char* label;
	uint32_t where;
	uint8_t type;    /* XwaEffectValueType */
	uint8_t section; /* XwaEffectKeySection */
	uint8_t names;   /* XwaEffectNameKind, for ASSET and NAME */
	uint8_t integer; /* written as a whole number */
	uint8_t unset;   /* XwaEffectUnset */
	uint8_t logarithmic;
	const char* unit; /* "ms", "m", "m/s", "deg" ..., or NULL */
	/* the widget's limits and how fast a drag changes the value; the loader has its own checks */
	float min, max, speed;
	const char* default_yaml; /* the default, as YAML text, or NULL when there's none */
	const char* unset_text;   /* for XWA_EFFECT_UNSET_AUTO and _OFF: what the game does, for the editor */
	const XwaEffectWord* words; /* words it accepts instead of a value, ending with a NULL word, or NULL */
	int8_t sub_table;         /* XwaEffectKeyTableId of its keys, for a map, or XWA_EFFECT_KEYS_NONE */
	const char* help;

	/* The rest is for the editor (effect_settings.h). The rules follow what the loader does. */

	/* the conditions under which the setting applies, ending with a NULL key; NULL when it always applies */
	const XwaEffectCondition* needs;
	/* special cases of `unset`: what the game does without it in some places or with some other settings */
	const XwaEffectUnsetCase* unset_cases;
	/* the settings of the same map that a value of this one removes, ending with NULL */
	const char* const* replaces;
	/* the value it starts with when the author gives it one and it has no default, as YAML text */
	const char* new_yaml;
	/* its map form: the form's name in the form menu, the map it starts with as YAML text, and the places of
	   its table that offer it (0 for all). A start and an end both start with the setting's value. */
	const char* map_label;
	const char* map_yaml;
	uint32_t map_where;
	/* for a map that holds one of several keys, such as how a particle plays its look: a form for each key,
	   instead of one map form, ending with a NULL key. Only the key in use shows as a row. */
	const XwaEffectKeyForm* map_forms;
	/* for a size: the places of its table where it can be a start and an end, and of those, the places
	   where it has to be */
	uint32_t split_where;
	uint32_t split_only_where;
	/* the place bits of the map it holds, instead of the default bits of that map's table, in the places of
	   this table given by `sub_where_in` (0 for all) */
	uint32_t sub_where;
	uint32_t sub_where_in;
	uint8_t vector_form; /* it can also be a vector [x, y, z], such as a direction */
	uint8_t pair; /* its two numbers are a pair, not a random range, such as an emitter's two cone angles */
	uint8_t layer_kind;   /* it says a layer's kind, so it can't be removed */
	uint8_t own_block;    /* the editor shows it in a block of its own, such as a volume's fallback */
	uint8_t choice_list;  /* it can be a list of choices, of which each copy of the layer shows one */
	uint8_t from_parent;  /* it takes its type, unit and limits from the setting whose map it's in */
	uint8_t length_part;  /* a length's mode or value, which the length's own row shows */
	uint8_t length_limit; /* a length's limit, which only a share of the source's length has */
	/* an empty map means the same as no map, so the editor removes the map when a change leaves it empty */
	uint8_t drop_when_empty;
	/* for a rule's key: what its cause must allow for the editor to show the key, an XwaEffectCauseFact bit
	   (effect_records.h), or 0 */
	uint8_t cause_needs;
} XwaEffectKeyInfo;

/* A table of keys, with what the editor needs about it. */
typedef struct XwaEffectKeyTable {
	const XwaEffectKeyInfo* keys;
	int count;
	/* the place bits of a map of this table, unless the setting that holds the map gives others */
	uint32_t default_where;
	/* when a length's keys are directly in a map of this table, as in an offset or a spread: the label and
	   the help of their row, and the conditions under which the map has a length (NULL: always) */
	const char* length_label;
	const char* length_help;
	const XwaEffectCondition* length_needs;
	/* the keys that exclude each other, each group shown as one row, ending with a NULL label, or NULL */
	const XwaEffectKeyGroup* groups;
} XwaEffectKeyTable;

/* Returns the keys of a table and their count. */
const XwaEffectKeyInfo* XwaEffectKeys_Table(XwaEffectKeyTableId table, int* count);
/* Returns what the editor needs about a table, or NULL. */
const XwaEffectKeyTable* XwaEffectKeys_TableInfo(XwaEffectKeyTableId table);
/* Returns the key named `name` in a table, or NULL. */
const XwaEffectKeyInfo* XwaEffectKeys_Find(XwaEffectKeyTableId table, const char* name);
/* Returns whether `key` is allowed in any of the places in `where`. */
static inline int XwaEffectKeys_Takes(const XwaEffectKeyInfo* key, uint32_t where) {
	return key && (key->where & where) != 0;
}

#ifdef __cplusplus
}
#endif

#endif
