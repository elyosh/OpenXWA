#ifndef XWA_RUNTIME_MODELS_EFFECT_SETTINGS_H
#define XWA_RUNTIME_MODELS_EFFECT_SETTINGS_H

/* Works out what the effect editor shows for a map of settings in effects.yaml. The key table (effect_keys.h)
 * describes each setting, and this module applies it to a map's values: which settings apply, what the game
 * does when the map doesn't have a setting, which forms a setting can take, and the place of a map that a
 * setting holds. It only reads the maps; the editor draws the rows and writes the changes.
 *
 * The rules here follow what the loader (effects.c) does. When the loader changes how it reads a setting, the
 * key table may need the same change. */

#include "xwa_runtime/models/effect_keys.h"

#include "aeron/config_file.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A map of settings as the editor shows it. */
typedef struct XwaEffectPlace {
	XwaEffectKeyTableId table;
	uint32_t where; /* the place bits of the map in its table, such as 1 << the layer's kind */
	/* 1 shows only the settings that every place bit of `where` takes: for a flipbook layer whose file is
	   missing, where = both flipbook kinds' bits */
	uint8_t where_all;
	int layer_kind; /* the layer's kind for a layer and the maps in it, else -1 */
	/* the map, or NULL when it doesn't exist yet */
	const AeronConfigNode* map;
	/* a flash's, a shockwave's or a ribbon's own map, whose settings are the layer's too */
	const AeronConfigNode* kind_map;
	/* for a particles layer's changes to its emitter: the emitter's map, whose values show for the settings
	   that `map` doesn't have */
	const AeronConfigNode* inherited;
	/* the setting that holds the map, or NULL for an entry's own map */
	const XwaEffectKeyInfo* parent;
} XwaEffectPlace;

/* What the game does when the map doesn't have a setting. */
typedef enum XwaEffectSettingUnset {
	XWA_EFFECT_SETTING_DEFAULT = 0, /* it uses its default value */
	XWA_EFFECT_SETTING_AUTO,        /* the game works it out */
	XWA_EFFECT_SETTING_OFF,         /* it's off */
	XWA_EFFECT_SETTING_NEEDED,      /* the effect doesn't work without it */
} XwaEffectSettingUnset;

/* A setting of a map. */
typedef struct XwaEffectSetting {
	/* the key, or for a start or an end, a copy with its parent's type, unit and limits */
	const XwaEffectKeyInfo* key;
	const AeronConfigNode* value; /* the map's value, else the inherited one, else NULL */
	uint8_t changed;              /* the map has it */
	uint8_t inherited;            /* the map doesn't have it, and the emitter does */
	uint8_t unset;                /* XwaEffectSettingUnset: what the game does when the map doesn't have it */
	/* what the editor shows instead of a value when the map doesn't have it, such as "until its layers end"
	   or "needed". For a default, the default in words, such as "1 ms" or "off", or nothing for a colour */
	char text[64];
} XwaEffectSetting;

/* A row of the editor: a setting, a length whose keys are directly in the map, as in an offset, or a group of
   keys that exclude each other. */
typedef enum XwaEffectRowKind {
	XWA_EFFECT_ROW_SETTING = 0,
	XWA_EFFECT_ROW_LENGTH,
	XWA_EFFECT_ROW_GROUP,
} XwaEffectRowKind;

typedef struct XwaEffectRow {
	uint8_t kind;                   /* XwaEffectRowKind */
	uint8_t indent;                 /* 1 for a length's limits, which show under the length */
	const XwaEffectKeyInfo* key;    /* for a setting */
	const XwaEffectKeyGroup* group; /* for a group */
} XwaEffectRow;

/* A form that a setting's value can take, for the editor's form menu. */
typedef enum XwaEffectFormKind {
	XWA_EFFECT_FORM_UNSET = 0, /* what the game does without the setting */
	XWA_EFFECT_FORM_VALUE,     /* a value of the setting's type */
	XWA_EFFECT_FORM_WORD,      /* one of its words */
	XWA_EFFECT_FORM_MAP,       /* its map */
	XWA_EFFECT_FORM_VECTOR,    /* a vector [x, y, z] */
	XWA_EFFECT_FORM_KEY,       /* one of the keys of a group */
} XwaEffectFormKind;

typedef struct XwaEffectForm {
	uint8_t kind;      /* XwaEffectFormKind */
	const char* label; /* the form's name in the menu */
	const char* word;  /* for a word, the word that it writes */
	/* the key that the form writes: a group's key, or the one key of a map, such as a particle's play
	   {speed: S} */
	const char* key;
} XwaEffectForm;

#define XWA_EFFECT_FORM_MAX 12

/* Returns the value of setting `name` in the map. For a flash, a shockwave or a ribbon, the setting can also
   be in the kind's own map. Returns NULL when neither has it. */
const AeronConfigNode* XwaEffectSettings_Own(const XwaEffectPlace* place, const char* name);
/* Returns the value that shows for setting `name`: the map's own (XwaEffectSettings_Own), else the emitter's,
   else NULL. */
const AeronConfigNode* XwaEffectSettings_Value(const XwaEffectPlace* place, const char* name);

/* Returns the key that a row shows: `key` itself, or for a start or an end, a copy with the type, unit and
   limits of the setting that holds the map. The copies are kept until the game exits. */
const XwaEffectKeyInfo* XwaEffectSettings_Key(const XwaEffectPlace* place, const XwaEffectKeyInfo* key);

/* Whether `key` applies to the map, from its conditions on the map's other settings. */
int XwaEffectSettings_Applies(const XwaEffectPlace* place, const XwaEffectKeyInfo* key);

/* Lists the rows of the map, in table order: those of `section`, or of every section with -1. Each setting
   that the map's place allows and that applies gets a row, except lists, a layer's kind map and the settings
   that have a block of their own. A length whose keys are directly in the map, as in an offset, is one row,
   with its limits under it when it's a share of the source's length. A group of keys that exclude each other
   is one row, at the place of its first key. A map that holds one of several keys, such as a particle's play,
   only has a row for the key in use. Returns how many, at most `max`. */
int XwaEffectSettings_Rows(const XwaEffectPlace* place, int section, XwaEffectRow* out, int max);

/* Reads setting `key` of the map: its value, and what the game does without it. */
void XwaEffectSettings_Get(const XwaEffectPlace* place, const XwaEffectKeyInfo* key, XwaEffectSetting* out);
/* Reads the length whose keys are directly in the map, as in an offset. `changed` is set when the map has the
   length's mode, and `inherited` when only the emitter has it. A length is always needed. */
void XwaEffectSettings_GetLength(const XwaEffectPlace* place, XwaEffectSetting* out);

/* Lists the forms that a setting's form menu offers, in order, and sets `*current` to the form of the value.
   The first form's label can point into `setting->text`, so `setting` must stay as it is while the forms are
   used. Returns how many, at most XWA_EFFECT_FORM_MAX. */
int XwaEffectSettings_Forms(const XwaEffectPlace* place, const XwaEffectSetting* setting, XwaEffectForm* out,
							int* current);

/* Returns the key of the group that is in use: the first of the group's keys that the map has, else the first
   that the emitter has, else NULL. */
const XwaEffectKeyInfo* XwaEffectSettings_GroupKey(const XwaEffectPlace* place,
												   const XwaEffectKeyGroup* group);
/* The forms that a group's form menu offers: what the game does without any of its keys, then a form for each
   key. `*current` is the form of the key in use, or 0. Returns how many, at most XWA_EFFECT_FORM_MAX. */
int XwaEffectSettings_GroupForms(const XwaEffectPlace* place, const XwaEffectKeyGroup* group,
								 XwaEffectForm* out, int* current);

/* Gets the place of the map that setting `key` holds, where `value` is the value that shows for the setting.
   Returns 0 when the setting doesn't hold a map whose settings show as rows. */
int XwaEffectSettings_Child(const XwaEffectPlace* place, const XwaEffectKeyInfo* key,
							const AeronConfigNode* value, XwaEffectPlace* out);

/* Whether writing `word` for the setting is the same as removing it: the word is its default, or says what
   the game does without it, and the emitter doesn't have the setting. */
int XwaEffectSettings_IsShortest(const XwaEffectPlace* place, const XwaEffectSetting* setting,
								 const char* word);

/* Lists the settings of the same map that a value of `key` removes: those that its key table entry lists,
   such as a light's power for its curve, and the other keys of its group. Returns how many, at most `max`. */
int XwaEffectSettings_Replaced(const XwaEffectPlace* place, const XwaEffectKeyInfo* key, const char** out,
							   int max);

/* The text that the editor shows for a word of a setting: the label that the key table gives it, or "on" and
   "off" for a yes-or-no value. A word that the table doesn't list shows as it is. */
const char* XwaEffectSettings_WordLabel(const XwaEffectKeyInfo* key, const char* word);

#ifdef __cplusplus
}
#endif

#endif
