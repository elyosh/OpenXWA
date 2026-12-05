#include "xwa_runtime/models/effect_settings.h"

#include "xwa_runtime/models/effects.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Modern port module; no original counterpart. */

const AeronConfigNode* XwaEffectSettings_Own(const XwaEffectPlace* place, const char* name) {
	const AeronConfigNode* value = AeronConfigNode_MapGet(place->map, name);
	return value ? value : AeronConfigNode_MapGet(place->kind_map, name);
}

const AeronConfigNode* XwaEffectSettings_Value(const XwaEffectPlace* place, const char* name) {
	const AeronConfigNode* value = XwaEffectSettings_Own(place, name);
	return value ? value : AeronConfigNode_MapGet(place->inherited, name);
}

/* ---- defaults and words ---- */

/* Reads a key's default when it's one number. The conditions and the texts only need defaults that are one
   number or one word, so they read the key table's text without parsing it as YAML. */
static int Settings_DefaultNumber(const XwaEffectKeyInfo* key, double* out) {
	const char* text = key ? key->default_yaml : NULL;
	if (!text || !text[0])
		return 0;
	char* end = NULL;
	const double value = strtod(text, &end);
	if (end == text || *end)
		return 0;
	*out = value;
	return 1;
}

/* Returns a key's default when it's one word, such as random or false, else NULL. */
static const char* Settings_DefaultWord(const XwaEffectKeyInfo* key) {
	const char* text = key ? key->default_yaml : NULL;
	double number = 0.0;
	if (!text || !text[0] || text[0] == '[' || text[0] == '{' || Settings_DefaultNumber(key, &number))
		return NULL;
	return text;
}

/* Returns the word that a value holds: a string, or true or false. */
static const char* Settings_Word(const AeronConfigNode* node) {
	if (AeronConfigNode_Type(node) == AERON_CONFIG_STRING)
		return AeronConfigNode_String(node, "");
	if (AeronConfigNode_Type(node) == AERON_CONFIG_BOOL)
		return AeronConfigNode_Bool(node, 0) ? "true" : "false";
	return NULL;
}

const char* XwaEffectSettings_WordLabel(const XwaEffectKeyInfo* key, const char* word) {
	if (!word)
		return "";
	for (int i = 0; key && key->words && key->words[i].word; ++i)
		if (strcmp(key->words[i].word, word) == 0)
			return key->words[i].label;
	if (strcmp(word, "true") == 0)
		return "on";
	if (strcmp(word, "false") == 0)
		return "off";
	return word;
}

/* ---- conditions ---- */

/* Returns the kind of the flipbooks of `look`, a look map: its first choice's. An image group counts as
   flat. */
static XwaEffectFlipbookKind Settings_LookKind(const AeronConfigNode* look) {
	const AeronConfigNode* choice = AeronConfigNode_MapGet(look, "flipbook");
	if (AeronConfigNode_Type(choice) == AERON_CONFIG_SEQUENCE)
		choice = AeronConfigNode_SequenceCount(choice) ? AeronConfigNode_SequenceGet(choice, 0) : NULL;
	const AeronConfigNodeType type = AeronConfigNode_Type(choice);
	if (type == AERON_CONFIG_INT || type == AERON_CONFIG_FLOAT)
		return XWA_EFFECT_FLIPBOOK_FLAT;
	return type == AERON_CONFIG_STRING ? XwaEffects_FlipbookKind(AeronConfigNode_String(choice, NULL))
									   : XWA_EFFECT_FLIPBOOK_MISSING;
}

/* Checks one condition on another setting of the map. */
static int Settings_Holds(const XwaEffectPlace* place, const XwaEffectCondition* condition) {
	if (condition->where && !(condition->where & place->where))
		return 1;
	const AeronConfigNode* value = XwaEffectSettings_Value(place, condition->key);
	const XwaEffectKeyInfo* other = XwaEffectKeys_Find(place->table, condition->key);
	int holds = 0;
	if (condition->flipbook) {
		holds = Settings_LookKind(value) == condition->flipbook;
	} else if (condition->any_of) {
		const char* word = value ? Settings_Word(value) : Settings_DefaultWord(other);
		for (int i = 0; word && condition->any_of[i]; ++i)
			holds |= strcmp(word, condition->any_of[i]) == 0;
	} else if (other && other->type == XWA_EFFECT_VALUE_BOOL) {
		const char* word = value ? Settings_Word(value) : Settings_DefaultWord(other);
		holds = word && strcmp(word, "true") == 0;
	} else {
		holds = value != NULL;
	}
	return condition->negate ? !holds : holds;
}

/* Returns whether all the conditions of a list hold. A NULL list always holds. */
static int Settings_AllHold(const XwaEffectPlace* place, const XwaEffectCondition* needs) {
	for (; needs && needs->key; ++needs)
		if (!Settings_Holds(place, needs))
			return 0;
	return 1;
}

int XwaEffectSettings_Applies(const XwaEffectPlace* place, const XwaEffectKeyInfo* key) {
	return key && Settings_AllHold(place, key->needs);
}

/* ---- groups and map forms ---- */

/* Returns the group of the place's table that key `name` is in, or NULL. */
static const XwaEffectKeyGroup* Settings_GroupOf(const XwaEffectPlace* place, const char* name) {
	const XwaEffectKeyTable* table = XwaEffectKeys_TableInfo(place->table);
	for (const XwaEffectKeyGroup* group = table ? table->groups : NULL; group && group->label; ++group)
		for (const XwaEffectKeyForm* form = group->forms; form->key; ++form)
			if (strcmp(form->key, name) == 0)
				return group;
	return NULL;
}

/* Returns the first key of `forms` that `map` has, or NULL. */
static const char* Settings_FormInUse(const XwaEffectKeyForm* forms, const AeronConfigNode* map) {
	for (; forms && forms->key; ++forms)
		if (AeronConfigNode_MapGet(map, forms->key))
			return forms->key;
	return NULL;
}

const XwaEffectKeyInfo* XwaEffectSettings_GroupKey(const XwaEffectPlace* place,
												   const XwaEffectKeyGroup* group) {
	for (const XwaEffectKeyForm* form = group->forms; form->key; ++form)
		if (XwaEffectSettings_Own(place, form->key))
			return XwaEffectKeys_Find(place->table, form->key);
	const char* inherited = Settings_FormInUse(group->forms, place->inherited);
	return inherited ? XwaEffectKeys_Find(place->table, inherited) : NULL;
}

/* ---- keys and rows ---- */

const XwaEffectKeyInfo* XwaEffectSettings_Key(const XwaEffectPlace* place, const XwaEffectKeyInfo* key) {
	if (!key || !key->from_parent || !place || !place->parent)
		return key;
	/* Only the start and the end of a particle's values take their parent's limits, under four settings, so a
	   short list is enough. */
	static struct {
		const XwaEffectKeyInfo* parent;
		const XwaEffectKeyInfo* key;
		XwaEffectKeyInfo info;
	} made[32];
	static int count;
	const XwaEffectKeyInfo* parent = place->parent;
	for (int i = 0; i < count; ++i)
		if (made[i].parent == parent && made[i].key == key)
			return &made[i].info;
	if (count >= (int)(sizeof made / sizeof made[0]))
		return key;
	XwaEffectKeyInfo info = *key;
	info.type = parent->type == XWA_EFFECT_VALUE_COLOR ? XWA_EFFECT_VALUE_COLOR : XWA_EFFECT_VALUE_RANGE;
	info.unit = parent->unit;
	info.min = parent->min;
	info.max = parent->max;
	info.speed = parent->speed;
	info.logarithmic = parent->logarithmic;
	info.integer = parent->integer;
	/* the game needs both the start and the end, so neither has a default */
	info.default_yaml = NULL;
	info.sub_table = XWA_EFFECT_KEYS_NONE;
	made[count].parent = parent;
	made[count].key = key;
	made[count].info = info;
	return &made[count++].info;
}

int XwaEffectSettings_Rows(const XwaEffectPlace* place, int section, XwaEffectRow* out, int max) {
	const XwaEffectKeyTable* table = XwaEffectKeys_TableInfo(place->table);
	if (!table)
		return 0;
	/* a map that holds one of several keys, such as a particle's play, shows only the key in use */
	const char* only = NULL;
	if (place->parent && place->parent->map_forms) {
		only = Settings_FormInUse(place->parent->map_forms, place->map);
		if (!only)
			only = Settings_FormInUse(place->parent->map_forms, place->inherited);
		if (!only)
			return 0;
	}
	/* a length's limits are only for a share of the source's length, not for metres */
	const AeronConfigNode* shown = place->map ? place->map : place->inherited;
	const int metres = AeronConfigNode_MapGet(shown, "metres") != NULL;
	/* a length whose keys are directly in the map is one row, at the place of its first key */
	const int own_length = table->length_label != NULL;
	const int length_applies = Settings_AllHold(place, table->length_needs);
	int count = 0, length_shown = 0;
	for (int i = 0; i < table->count && count < max; ++i) {
		const XwaEffectKeyInfo* key = &table->keys[i];
		if (section >= 0 && key->section != section)
			continue;
		const int takes = place->where_all ? (key->where & place->where) == place->where
										   : XwaEffectKeys_Takes(key, place->where);
		if (!takes || key->type == XWA_EFFECT_VALUE_LIST || key->own_block)
			continue;
		/* a flash's, a shockwave's or a ribbon's own map has no row: its settings show as the layer's */
		if (key->layer_kind && key->type == XWA_EFFECT_VALUE_MAP)
			continue;
		if (key->length_part) {
			if (own_length && length_applies && !length_shown) {
				out[count].kind = XWA_EFFECT_ROW_LENGTH;
				out[count].indent = 0;
				out[count].key = NULL;
				out[count].group = NULL;
				++count;
				length_shown = 1;
			}
			continue;
		}
		if (key->length_limit) {
			if (!metres && (!own_length || length_applies)) {
				out[count].kind = XWA_EFFECT_ROW_SETTING;
				out[count].indent = own_length ? 1 : 0;
				out[count].key = key;
				out[count].group = NULL;
				++count;
			}
			continue;
		}
		if (!XwaEffectSettings_Applies(place, key) || (only && strcmp(key->name, only) != 0))
			continue;
		/* a group of keys that exclude each other is one row, at the place of its first key */
		const XwaEffectKeyGroup* group = Settings_GroupOf(place, key->name);
		int listed = 0;
		for (int j = 0; group && j < count; ++j)
			listed |= out[j].group == group;
		if (listed)
			continue;
		out[count].kind = group ? XWA_EFFECT_ROW_GROUP : XWA_EFFECT_ROW_SETTING;
		out[count].indent = 0;
		out[count].key = group ? NULL : key;
		out[count].group = group;
		++count;
	}
	return count;
}

/* ---- a setting's value and what the game does without it ---- */

/* Works out what the game does when the map doesn't have `key`: the first of its special cases that holds,
   else what its table entry says. For a default, the text is the default in words. */
static void Settings_Unset(const XwaEffectPlace* place, const XwaEffectKeyInfo* key, XwaEffectSetting* out) {
	for (const XwaEffectUnsetCase* special = key->unset_cases; special && special->text; ++special)
		if ((!special->where || (special->where & place->where)) && Settings_AllHold(place, special->needs)) {
			out->unset =
				special->unset == XWA_EFFECT_UNSET_AUTO ? XWA_EFFECT_SETTING_AUTO : XWA_EFFECT_SETTING_OFF;
			snprintf(out->text, sizeof out->text, "%s", special->text);
			return;
		}
	if (key->unset == XWA_EFFECT_UNSET_AUTO || key->unset == XWA_EFFECT_UNSET_OFF) {
		out->unset = key->unset == XWA_EFFECT_UNSET_AUTO ? XWA_EFFECT_SETTING_AUTO : XWA_EFFECT_SETTING_OFF;
		snprintf(out->text, sizeof out->text, "%s", key->unset_text ? key->unset_text : "");
		return;
	}
	if (!key->default_yaml) {
		out->unset = XWA_EFFECT_SETTING_NEEDED;
		snprintf(out->text, sizeof out->text, "needed");
		return;
	}
	out->unset = XWA_EFFECT_SETTING_DEFAULT;
	double number = 0.0;
	if (Settings_DefaultNumber(key, &number))
		snprintf(out->text, sizeof out->text, "%g%s%s", number, key->unit ? " " : "",
				 key->unit ? key->unit : "");
	else
		snprintf(out->text, sizeof out->text, "%s",
				 XwaEffectSettings_WordLabel(key, Settings_DefaultWord(key)));
}

void XwaEffectSettings_Get(const XwaEffectPlace* place, const XwaEffectKeyInfo* key, XwaEffectSetting* out) {
	memset(out, 0, sizeof *out);
	out->key = XwaEffectSettings_Key(place, key);
	if (!out->key)
		return;
	const AeronConfigNode* own = XwaEffectSettings_Own(place, key->name);
	const AeronConfigNode* inherited = own ? NULL : AeronConfigNode_MapGet(place->inherited, key->name);
	out->value = own ? own : inherited;
	out->changed = own != NULL;
	out->inherited = inherited != NULL;
	Settings_Unset(place, out->key, out);
}

void XwaEffectSettings_GetLength(const XwaEffectPlace* place, XwaEffectSetting* out) {
	memset(out, 0, sizeof *out);
	const int own = XwaEffectSettings_Own(place, "of") || XwaEffectSettings_Own(place, "metres");
	const int inherited = !own && (AeronConfigNode_MapGet(place->inherited, "of") ||
								   AeronConfigNode_MapGet(place->inherited, "metres"));
	out->value = own ? place->map : inherited ? place->inherited : NULL;
	out->changed = (uint8_t)own;
	out->inherited = (uint8_t)inherited;
	out->unset = XWA_EFFECT_SETTING_NEEDED;
	snprintf(out->text, sizeof out->text, "needed");
}

/* ---- forms ---- */

static int Settings_IsNumber(const XwaEffectKeyInfo* key) {
	return key->type == XWA_EFFECT_VALUE_NUMBER || key->type == XWA_EFFECT_VALUE_RANGE ||
		   key->type == XWA_EFFECT_VALUE_COUNT || key->type == XWA_EFFECT_VALUE_START_END;
}

/* The name of the form of a value of the key's type, or NULL when the type has no form menu. */
static const char* Settings_ValueLabel(const XwaEffectKeyInfo* key) {
	switch (key->type) {
		case XWA_EFFECT_VALUE_NUMBER:
		case XWA_EFFECT_VALUE_RANGE:
		case XWA_EFFECT_VALUE_COUNT:
			return key->integer ? "a count" : "a value";
		case XWA_EFFECT_VALUE_START_END:
			return "one value";
		case XWA_EFFECT_VALUE_COLOR:
			return "one colour";
		case XWA_EFFECT_VALUE_BOOL:
			return "on or off";
		case XWA_EFFECT_VALUE_CURVE_STRENGTH:
		case XWA_EFFECT_VALUE_CURVE_LIGHT:
			return "a curve";
		case XWA_EFFECT_VALUE_RAMP:
			return "a ramp";
		case XWA_EFFECT_VALUE_CHOICE:
			return "a choice";
		case XWA_EFFECT_VALUE_NAME:
			return "a name";
		case XWA_EFFECT_VALUE_LIGHT:
			return "a named light";
		default:
			return NULL;
	}
}

static void Settings_AddForm(XwaEffectForm* out, int* count, uint8_t kind, const char* label,
							 const char* word, const char* key) {
	if (*count >= XWA_EFFECT_FORM_MAX)
		return;
	out[*count].kind = kind;
	out[*count].label = label;
	out[*count].word = word;
	out[*count].key = key;
	++*count;
}

int XwaEffectSettings_Forms(const XwaEffectPlace* place, const XwaEffectSetting* setting, XwaEffectForm* out,
							int* current) {
	const XwaEffectKeyInfo* key = setting->key;
	int count = 0;
	*current = 0;
	const char* value_label = Settings_ValueLabel(key);
	if (!value_label && key->type != XWA_EFFECT_VALUE_MAP)
		return 0;
	if (value_label)
		Settings_AddForm(out, &count, XWA_EFFECT_FORM_VALUE, value_label, NULL, NULL);
	/* the words that stand for something other than a value; a choice or a name has its words in its list */
	if (key->type != XWA_EFFECT_VALUE_CHOICE && key->type != XWA_EFFECT_VALUE_NAME)
		for (int i = 0; key->words && key->words[i].word; ++i)
			Settings_AddForm(out, &count, XWA_EFFECT_FORM_WORD, key->words[i].label, key->words[i].word,
							 NULL);
	if (key->vector_form)
		Settings_AddForm(out, &count, XWA_EFFECT_FORM_VECTOR, "a vector", NULL, NULL);
	if (key->map_label && (!key->map_where || (key->map_where & place->where)))
		Settings_AddForm(out, &count, XWA_EFFECT_FORM_MAP, key->map_label, NULL, NULL);
	/* a map that holds one of several keys has a form for each key that applies, and for the one in use */
	const char* in_use = AeronConfigNode_Type(setting->value) == AERON_CONFIG_MAP
							 ? Settings_FormInUse(key->map_forms, setting->value)
							 : NULL;
	for (const XwaEffectKeyForm* form = key->map_forms; form && form->key; ++form)
		if ((in_use && strcmp(in_use, form->key) == 0) || Settings_AllHold(place, form->needs))
			Settings_AddForm(out, &count, XWA_EFFECT_FORM_MAP, form->label, NULL, form->key);
	/* What the game does without the setting comes first, in place of a word that says the same. A choice and
	   a name have it in their list, and a number with no other form shows it in its field. When the emitter
	   has the setting, a layer goes back to the emitter's value with the reset button instead. */
	const int unset_form =
		(setting->unset == XWA_EFFECT_SETTING_AUTO || setting->unset == XWA_EFFECT_SETTING_OFF) &&
		!AeronConfigNode_MapGet(place->inherited, key->name) && key->type != XWA_EFFECT_VALUE_CHOICE &&
		key->type != XWA_EFFECT_VALUE_NAME && key->type != XWA_EFFECT_VALUE_ASSET &&
		key->type != XWA_EFFECT_VALUE_BOOL && (!Settings_IsNumber(key) || count > 1);
	if (unset_form) {
		for (int i = 0; i < count; ++i)
			if (out[i].kind == XWA_EFFECT_FORM_WORD && strcmp(out[i].label, setting->text) == 0) {
				memmove(&out[i], &out[i + 1], sizeof *out * (size_t)(count - i - 1));
				--count;
				break;
			}
		if (count < XWA_EFFECT_FORM_MAX) {
			memmove(&out[1], &out[0], sizeof *out * (size_t)count);
			out[0].kind = XWA_EFFECT_FORM_UNSET;
			out[0].label = setting->text;
			out[0].word = NULL;
			++count;
		}
	}
	/* the form in use: from the value, else from the default */
	const char* word = NULL;
	int is_map = 0, is_list = 0, shown = 1;
	if (setting->value) {
		word = Settings_Word(setting->value);
		is_map = AeronConfigNode_Type(setting->value) == AERON_CONFIG_MAP;
		is_list = AeronConfigNode_Type(setting->value) == AERON_CONFIG_SEQUENCE;
	} else if (setting->unset == XWA_EFFECT_SETTING_DEFAULT && key->default_yaml) {
		word = Settings_DefaultWord(key);
		is_map = key->default_yaml[0] == '{';
		is_list = key->default_yaml[0] == '[';
	} else {
		shown = 0;
	}
	for (int i = 0; i < count; ++i) {
		const int unset =
			out[i].kind == XWA_EFFECT_FORM_UNSET &&
			(!shown || (word && strcmp(XwaEffectSettings_WordLabel(key, word), setting->text) == 0));
		const int map = out[i].kind == XWA_EFFECT_FORM_MAP && is_map &&
						(!out[i].key || (in_use && strcmp(out[i].key, in_use) == 0));
		if (unset || (out[i].kind == XWA_EFFECT_FORM_WORD && word && strcmp(out[i].word, word) == 0) || map ||
			(out[i].kind == XWA_EFFECT_FORM_VECTOR && is_list)) {
			*current = i;
			return count;
		}
	}
	for (int i = 0; i < count; ++i)
		if (out[i].kind == XWA_EFFECT_FORM_VALUE) {
			*current = i;
			return count;
		}
	return count;
}

int XwaEffectSettings_GroupForms(const XwaEffectPlace* place, const XwaEffectKeyGroup* group,
								 XwaEffectForm* out, int* current) {
	const XwaEffectKeyInfo* in_use = XwaEffectSettings_GroupKey(place, group);
	int count = 0;
	*current = 0;
	Settings_AddForm(out, &count, XWA_EFFECT_FORM_UNSET, group->unset_text, NULL, NULL);
	for (const XwaEffectKeyForm* form = group->forms; form->key; ++form) {
		const int used = in_use && strcmp(in_use->name, form->key) == 0;
		if (!used && (!XwaEffectKeys_Takes(XwaEffectKeys_Find(place->table, form->key), place->where) ||
					  !Settings_AllHold(place, form->needs)))
			continue;
		if (used)
			*current = count;
		Settings_AddForm(out, &count, XWA_EFFECT_FORM_KEY, form->label, NULL, form->key);
	}
	return count;
}

/* ---- the map that a setting holds ---- */

int XwaEffectSettings_Child(const XwaEffectPlace* place, const XwaEffectKeyInfo* key,
							const AeronConfigNode* value, XwaEffectPlace* out) {
	if (AeronConfigNode_Type(value) != AERON_CONFIG_MAP)
		return 0;
	XwaEffectKeyTableId table;
	/* a size is a length, or a start and an end that are lengths */
	if (key->type == XWA_EFFECT_VALUE_LENGTH ||
		(key->type == XWA_EFFECT_VALUE_SIZE && !AeronConfigNode_MapGet(value, "start")))
		table = XWA_EFFECT_KEYS_LENGTH;
	else if (key->type == XWA_EFFECT_VALUE_SIZE)
		table = XWA_EFFECT_KEYS_SIZE_START_END;
	else if (key->sub_table == XWA_EFFECT_KEYS_NONE)
		return 0;
	else
		table = (XwaEffectKeyTableId)key->sub_table;
	const XwaEffectKeyTable* info = XwaEffectKeys_TableInfo(table);
	uint32_t where = info ? info->default_where : XWA_EFFECT_WHERE_ANY;
	if (key->sub_where && (!key->sub_where_in || (key->sub_where_in & place->where)))
		where = key->sub_where;
	/* a look's place bits come from the kind of its flipbooks */
	if (table == XWA_EFFECT_KEYS_LOOK)
		where = Settings_LookKind(value) == XWA_EFFECT_FLIPBOOK_SIXWAY ? XWA_EFFECT_WHERE_SIXWAY_LOOK
																	   : XWA_EFFECT_WHERE_FLAT_LOOK;
	const AeronConfigNode* own = XwaEffectSettings_Own(place, key->name);
	const AeronConfigNode* inherited = own ? NULL : AeronConfigNode_MapGet(place->inherited, key->name);
	memset(out, 0, sizeof *out);
	out->table = table;
	out->where = where;
	out->layer_kind = place->layer_kind;
	out->map = AeronConfigNode_Type(own) == AERON_CONFIG_MAP ? own : NULL;
	out->inherited = AeronConfigNode_Type(inherited) == AERON_CONFIG_MAP ? inherited : NULL;
	out->parent = key;
	return 1;
}

/* ---- writing in the shortest form ---- */

int XwaEffectSettings_IsShortest(const XwaEffectPlace* place, const XwaEffectSetting* setting,
								 const char* word) {
	const XwaEffectKeyInfo* key = setting->key;
	if (!key || !word || AeronConfigNode_MapGet(place->inherited, key->name))
		return 0;
	const char* def = Settings_DefaultWord(key);
	if (def && strcmp(def, word) == 0)
		return 1;
	return (setting->unset == XWA_EFFECT_SETTING_AUTO || setting->unset == XWA_EFFECT_SETTING_OFF) &&
		   strcmp(XwaEffectSettings_WordLabel(key, word), setting->text) == 0;
}

int XwaEffectSettings_Replaced(const XwaEffectPlace* place, const XwaEffectKeyInfo* key, const char** out,
							   int max) {
	int count = 0;
	for (const char* const* name = key ? key->replaces : NULL; name && *name && count < max; ++name)
		out[count++] = *name;
	const XwaEffectKeyGroup* group = key ? Settings_GroupOf(place, key->name) : NULL;
	for (const XwaEffectKeyForm* form = group ? group->forms : NULL; form && form->key && count < max; ++form)
		if (strcmp(form->key, key->name) != 0)
			out[count++] = form->key;
	return count;
}
