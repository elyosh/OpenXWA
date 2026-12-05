/*
 * The inspector's value widgets (effect_editor_inspector.h): one for each kind of value, drawn in the value
 * column of a setting's row. Each one reads the setting that the settings module gives, and writes through
 * the map's target. A setting that the map doesn't have shows what the game does without it. Built only with
 * the debug UI.
 */

#include "xwa_remaster/debug/effect_editor_inspector.h"

#include "xwa_remaster/debug/effect_editor_assets.h"

#include "aeron/asset/flight_names.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

bool EdNode_Number(const AeronConfigNode* node, float* out) {
	const AeronConfigNodeType type = AeronConfigNode_Type(node);
	if (type != AERON_CONFIG_INT && type != AERON_CONFIG_FLOAT)
		return false;
	*out = (float)AeronConfigNode_Float(node, 0.0);
	return true;
}

bool EdNode_Pair(const AeronConfigNode* node, float* low, float* high) {
	return AeronConfigNode_Type(node) == AERON_CONFIG_SEQUENCE && AeronConfigNode_SequenceCount(node) == 2 &&
		   EdNode_Number(AeronConfigNode_SequenceGet(node, 0), low) &&
		   EdNode_Number(AeronConfigNode_SequenceGet(node, 1), high);
}

bool EdNode_Vector(const AeronConfigNode* node, float out[3]) {
	if (AeronConfigNode_Type(node) != AERON_CONFIG_SEQUENCE || AeronConfigNode_SequenceCount(node) != 3)
		return false;
	for (int i = 0; i < 3; ++i)
		if (!EdNode_Number(AeronConfigNode_SequenceGet(node, (size_t)i), &out[i]))
			return false;
	return true;
}

AeronConfigNode* EdNode_NewRange(float low, float high, bool integer) {
	if (low == high)
		return XwaEffectDoc_NewNumber(low, integer);
	return XwaEffectDoc_NewPair(low < high ? low : high, low < high ? high : low, integer);
}

const char* EdNode_Word(const AeronConfigNode* node) {
	if (AeronConfigNode_Type(node) == AERON_CONFIG_STRING)
		return AeronConfigNode_String(node, "");
	if (AeronConfigNode_Type(node) == AERON_CONFIG_BOOL)
		return AeronConfigNode_Bool(node, 0) ? "true" : "false";
	return nullptr;
}

std::vector<std::string> EdValue_Names(int kind) {
	std::vector<std::string> names;
	auto section = [&](XwaEffectDocSection s) {
		const AeronConfigNode* maps[2] = { XwaEffectDoc_ModSection(s, 0), XwaEffectDoc_StockSection(s) };
		for (int m = 0; m < 2; ++m)
			for (size_t i = 0; i < AeronConfigNode_MapCount(maps[m]); ++i) {
				const char* name = AeronConfigNode_MapKeyAt(maps[m], i);
				if (m == 0 || !AeronConfigNode_MapGet(maps[0], name))
					names.push_back(name);
			}
		std::sort(names.begin(), names.end());
	};
	auto assets = [&](XwaEffectAssetKind k) {
		for (int i = 0; i < XwaEffectAssets_Count(k); ++i)
			names.push_back(XwaEffectAssets_Name(k, i));
	};
	switch (kind) {
		case XWA_EFFECT_NAMES_EMITTER:
			section(XWA_EFFECT_DOC_EMITTERS);
			break;
		case XWA_EFFECT_NAMES_LIGHT:
			section(XWA_EFFECT_DOC_LIGHTS);
			break;
		case XWA_EFFECT_NAMES_EFFECT:
			section(XWA_EFFECT_DOC_EFFECTS);
			break;
		case XWA_EFFECT_NAMES_FLIPBOOK_OR_GROUP:
			assets(XWA_EFFECT_ASSET_FLIPBOOK);
			break;
		case XWA_EFFECT_NAMES_VOLUME:
			assets(XWA_EFFECT_ASSET_VOLUME);
			break;
		case XWA_EFFECT_NAMES_MESH_TYPE:
			for (uint32_t i = 0; i < Aeron_FlightNameCount(AERON_FLIGHT_MESH_TYPES); ++i)
				if (const char* name = Aeron_FlightName(AERON_FLIGHT_MESH_TYPES, i))
					if (name[0])
						names.push_back(name);
			break;
		default:
			break;
	}
	return names;
}

namespace {

/* ---- defaults and starting values ---- */

/* Returns a key's default, parsed once. */
const AeronConfigNode* Key_Default(const XwaEffectKeyInfo* key) {
	static std::unordered_map<const XwaEffectKeyInfo*, AeronConfigNode*> parsed;
	if (!key || !key->default_yaml)
		return nullptr;
	auto found = parsed.find(key);
	if (found != parsed.end())
		return found->second;
	AeronConfigNode* node = XwaEffectDoc_Parse(key->default_yaml);
	parsed[key] = node;
	return node;
}

/* Returns the number that a setting starts from when it gets a value: its default, else 0 or its minimum. */
float Key_StartNumber(const XwaEffectKeyInfo* key) {
	float value = 0.0f;
	if (!EdNode_Number(Key_Default(key), &value))
		value = key->min > 0.0f && key->min < FLT_MAX ? key->min : 0.0f;
	if (key->min > -FLT_MAX && value < key->min)
		value = key->min;
	return value;
}

bool Key_IsNumber(const XwaEffectKeyInfo* key) {
	return key->type == XWA_EFFECT_VALUE_NUMBER || key->type == XWA_EFFECT_VALUE_RANGE ||
		   key->type == XWA_EFFECT_VALUE_COUNT || key->type == XWA_EFFECT_VALUE_START_END;
}

/* Returns the value that shows for a setting: its value, else its default, else NULL. */
const AeronConfigNode* Setting_Shown(const XwaEffectSetting& setting) {
	if (setting.value)
		return setting.value;
	return setting.unset == XWA_EFFECT_SETTING_DEFAULT ? Key_Default(setting.key) : nullptr;
}

/* ---- settings that the map doesn't have ---- */

ImU32 Unset_Color(const XwaEffectSetting& setting) {
	return setting.unset == XWA_EFFECT_SETTING_NEEDED ? EdW::COLOR_WARNING
													  : ImGui::GetColorU32(ImGuiCol_TextDisabled);
}

/* Shows what the game does without the setting, instead of its value. */
void Unset_Text(const XwaEffectSetting& setting) {
	ImGui::AlignTextToFramePadding();
	ImGui::PushStyleColor(ImGuiCol_Text, Unset_Color(setting));
	ImGui::TextUnformatted(setting.text);
	ImGui::PopStyleColor();
}

} /* namespace */

/* ---- lists of words and names ---- */

bool EdValue_NameCombo(const char* id, const XwaEffectKeyInfo* key, const char* current,
					   const std::vector<std::string>& names, const XwaEffectWord* words,
					   const XwaEffectSetting* unset, std::string* out) {
	bool picked = false;
	const bool is_word = [&] {
		for (int i = 0; words && words[i].word; ++i)
			if (current && strcmp(current, words[i].word) == 0)
				return true;
		return false;
	}();
	const bool known = is_word || (current && std::find(names.begin(), names.end(), current) != names.end());
	const bool flipbooks = key && key->names == XWA_EFFECT_NAMES_FLIPBOOK_OR_GROUP;
	/* a flipbook that isn't in the list, such as a look's choice of the other kind, shows its kind instead of
	   "not found" */
	const char* unknown = "  (not found)";
	if (flipbooks && current && !known && XwaEffects_FlipbookKind(current) != XWA_EFFECT_FLIPBOOK_MISSING)
		unknown = XwaEffects_FlipbookKind(current) == XWA_EFFECT_FLIPBOOK_SIXWAY ? "  (six-way)" : "  (flat)";
	std::string preview;
	ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
	if (current && current[0])
		preview = is_word ? XwaEffectSettings_WordLabel(key, current)
						  : std::string(current) + (known ? "" : unknown);
	else if (unset)
		preview = unset->text, color = Unset_Color(*unset);
	if (EdW::BeginCombo(id, preview.c_str(), color)) {
		for (int i = 0; words && words[i].word; ++i)
			if (ImGui::Selectable(words[i].label, current && strcmp(current, words[i].word) == 0)) {
				*out = words[i].word;
				picked = true;
			}
		if (words && words[0].word && !names.empty())
			ImGui::Separator();
		/* each flipbook is marked six-way or flat, in a column after the longest name */
		float mark_x = 0.0f;
		if (flipbooks) {
			for (const std::string& name : names)
				mark_x = std::max(mark_x, ImGui::CalcTextSize(name.c_str()).x);
			mark_x += ImGui::GetCursorPosX() + ImGui::GetStyle().ItemSpacing.x * 4.0f;
		}
		for (const std::string& name : names) {
			if (ImGui::Selectable(name.c_str(), current && name == current)) {
				*out = name;
				picked = true;
			}
			if (flipbooks) {
				ImGui::SameLine(mark_x);
				ImGui::TextDisabled("%s", XwaEffects_FlipbookKind(name.c_str()) == XWA_EFFECT_FLIPBOOK_SIXWAY
											  ? "six-way"
											  : "flat");
			}
		}
		if (names.empty() && !(words && words[0].word))
			ImGui::TextDisabled("None found.");
		ImGui::EndCombo();
	}
	return picked && !(current && *out == current);
}

namespace {

/* Sets a word or a name picked from a list or a form menu. A word that means the same as no setting removes
   the setting, so the file keeps its shortest form (XwaEffectSettings_IsShortest). */
void Pick_Word(const EdMap& m, const XwaEffectSetting& setting, const std::string& picked) {
	if (XwaEffectSettings_IsShortest(&m.place, &setting, picked.c_str()))
		Ed_Remove(m.target, { setting.key->name });
	else
		EdMap_Set(m, setting.key->name, [picked] { return XwaEffectDoc_NewWord(picked.c_str()); });
}

/* ---- forms: a setting that can be a value, a word, a vector or a map ---- */

struct Forms {
	/* in the order of XwaEffectFormKind; UNSET is what the game does without the setting */
	enum Kind { UNSET, VALUE, WORD, MAP, VECTOR, KEY };
	std::vector<std::string> labels;
	std::vector<std::string> words; /* for WORD, the word */
	std::vector<std::string> keys;  /* for a MAP that holds one key, that key */
	std::vector<Kind> kinds;
	int current = -1;
	void add(const std::string& label, Kind kind, const std::string& word, const std::string& key) {
		labels.push_back(label);
		words.push_back(word);
		keys.push_back(key);
		kinds.push_back(kind);
	}
};

/* Returns the forms that a setting's form menu offers, from the settings module, with the one in use. */
Forms Setting_Forms(const EdMap& m, const XwaEffectSetting& setting) {
	XwaEffectForm forms[XWA_EFFECT_FORM_MAX];
	int current = 0;
	const int count = XwaEffectSettings_Forms(&m.place, &setting, forms, &current);
	Forms f;
	for (int i = 0; i < count; ++i)
		f.add(forms[i].label, (Forms::Kind)forms[i].kind, forms[i].word ? forms[i].word : "",
			  forms[i].key ? forms[i].key : "");
	f.current = count ? current : -1;
	return f;
}

/* Returns the map that a setting gets when its form changes to its map form. A start-to-end map starts with
   the setting's value at both ends; other maps start as the key table says. */
AeronConfigNode* Map_Starter(const XwaEffectKeyInfo* key, const AeronConfigNode* from) {
	if (key->map_yaml)
		return XwaEffectDoc_Parse(key->map_yaml);
	char yaml[256];
	float value = 0.0f;
	const bool number = EdNode_Number(from, &value) || EdNode_Number(Key_Default(key), &value);
	float low = 0.0f, high = 0.0f;
	if (EdNode_Pair(from, &low, &high))
		value = (low + high) * 0.5f;
	switch (key->sub_table) {
		case XWA_EFFECT_KEYS_START_END:
			if (key->type == XWA_EFFECT_VALUE_COLOR) {
				float rgb[3] = { 1.0f, 1.0f, 1.0f };
				if (!EdNode_Vector(from, rgb))
					EdNode_Vector(Key_Default(key), rgb);
				snprintf(yaml, sizeof yaml, "{start: [%.6g, %.6g, %.6g], end: [%.6g, %.6g, %.6g]}", rgb[0],
						 rgb[1], rgb[2], rgb[0], rgb[1], rgb[2]);
			} else {
				const float v = number ? value : 1.0f;
				snprintf(yaml, sizeof yaml, "{start: %.6g, end: %.6g}", v, v);
			}
			break;
		case XWA_EFFECT_KEYS_RATE:
			snprintf(yaml, sizeof yaml, "{start: %.6g, end: 0.0}", number ? value : 1.0f);
			break;
		default:
			snprintf(yaml, sizeof yaml, "{}");
			break;
	}
	return XwaEffectDoc_Parse(yaml);
}

/* Returns a map that holds only key `name` of the setting's map, with its starting value, such as a
   particle's play {speed: 1.0}. */
AeronConfigNode* Map_OneKey(const XwaEffectKeyInfo* key, const char* name) {
	const XwaEffectKeyInfo* inner = XwaEffectKeys_Find((XwaEffectKeyTableId)key->sub_table, name);
	AeronConfigNode* map = inner ? XwaEffectDoc_NewMap() : nullptr;
	AeronConfigNode* value = map ? EdValue_New(inner) : nullptr;
	if (value && AeronConfigNode_MapSet(map, name, value))
		return map;
	AeronConfigNode_Free(value);
	AeronConfigNode_Free(map);
	return nullptr;
}

/* Returns the node that a setting gets when its form changes to `form`. */
AeronConfigNode* Form_Node(const XwaEffectKeyInfo* key, const Forms& forms, int form,
						   const AeronConfigNode* from) {
	switch (forms.kinds[(size_t)form]) {
		case Forms::WORD:
			return XwaEffectDoc_NewWord(forms.words[(size_t)form].c_str());
		case Forms::VECTOR: {
			const float forward[3] = { 0.0f, 0.0f, 1.0f };
			return XwaEffectDoc_NewVector(forward);
		}
		case Forms::MAP:
			if (!forms.keys[(size_t)form].empty())
				return Map_OneKey(key, forms.keys[(size_t)form].c_str());
			return Map_Starter(key, from);
		case Forms::VALUE:
		default:
			break;
	}
	/* back to a value: from a map's start when it has one */
	const AeronConfigNode* start = AeronConfigNode_MapGet(from, "start");
	if (start && key->type != XWA_EFFECT_VALUE_LIGHT)
		return AeronConfigNode_Copy(start);
	return EdValue_New(key);
}

/* ---- numbers and ranges ---- */

/* A number or a range. Without a value, the field shows `unset`'s text, what the game does without the
   setting, until a drag or typing gives it a value. With `dice`, the value can be one number or a random
   range, and the row's dice button turns one into the other (Range_Toggle). */
EdDice Value_Range(const EdMap& m, const XwaEffectKeyInfo* key, const AeronConfigNode* value, bool dice,
				   const XwaEffectSetting* unset = nullptr) {
	const bool integer = key->integer != 0;
	const int decimals = EdW::Decimals(key->speed, integer);
	const float speed = key->speed > 0.0f ? key->speed : 0.01f;
	if (!value && unset && unset->unset != XWA_EFFECT_SETTING_DEFAULT) {
		float start = Key_StartNumber(key);
		ImGui::PushStyleColor(ImGuiCol_Text, Unset_Color(*unset));
		const bool changed = EdW::Number("##value", &start, speed, key->min, key->max, key->unit, decimals,
										 -1.0f, unset->text);
		ImGui::PopStyleColor();
		if (changed)
			EdMap_Set(m, key->name, [start, integer] { return XwaEffectDoc_NewNumber(start, integer); });
		return {};
	}
	float low = 0.0f, high = 0.0f;
	const bool pair = EdNode_Pair(value, &low, &high);
	if (!pair && !EdNode_Number(value, &low))
		low = Key_StartNumber(key);
	/* a pair, such as an emitter's two cone angles, isn't a random range: up or down, then sideways */
	const bool cone_pair = key->pair != 0;
	if (pair) {
		if (EdW::Range("##range", &low, &high, speed, key->min, key->max, key->unit, decimals))
			EdMap_Set(m, key->name, [low, high, integer, cone_pair] {
				return cone_pair ? XwaEffectDoc_NewPair(low, high, integer)
								 : EdNode_NewRange(low, high, integer);
			});
		if (cone_pair)
			EdW::HelpTooltip("The first angle is up or down, the second sideways.");
	} else if (EdW::Number("##value", &low, speed, key->min, key->max, key->unit, decimals)) {
		EdMap_Set(m, key->name, [low, integer] { return XwaEffectDoc_NewNumber(low, integer); });
	}
	if (!dice)
		return {};
	EdDice result;
	result.shown = true;
	result.on = pair;
	result.tooltip =
		cone_pair ? (pair ? "Use one cone angle" : "Use two angles: up or down, then sideways")
				  : (pair ? "Use one value" : "Use a random range: each copy or particle gets its own value");
	return result;
}

/* Turns the number `value` of setting `key` of `m` into a random range around it, or a range into its middle.
   A cone's pair of angles becomes two equal angles, and back. */
void Range_Toggle(const EdMap& m, const XwaEffectKeyInfo* key, const AeronConfigNode* value) {
	const bool integer = key->integer != 0;
	const bool cone_pair = key->pair != 0;
	float low = 0.0f, high = 0.0f;
	const bool pair = EdNode_Pair(value, &low, &high);
	if (!pair && !EdNode_Number(value, &low))
		low = Key_StartNumber(key);
	if (pair) {
		const float mean = integer ? floorf((low + high) * 0.5f + 0.5f) : (low + high) * 0.5f;
		EdMap_Set(m, key->name, [mean, integer] { return XwaEffectDoc_NewNumber(mean, integer); });
		return;
	}
	float a = low * 0.8f, b = low * 1.2f;
	if (integer)
		a = floorf(a), b = ceilf(b);
	if (a == b)
		b = a + 1.0f;
	if (key->min > -FLT_MAX && a < key->min)
		a = key->min;
	if (key->max < FLT_MAX && b > key->max)
		b = key->max;
	if (cone_pair)
		a = b = low;
	EdMap_Set(m, key->name, [a, b, integer] { return XwaEffectDoc_NewPair(a, b, integer); });
}

/* ---- lengths ---- */

/* The map that holds a length's keys, and the number that shows on the length's row. */
struct Length {
	EdMap map;                   /* the setting's own map, or for an offset's length, the offset's map */
	const AeronConfigNode* node; /* the length as it shows: the map, or the emitter's, or NULL */
	bool metres;                 /* {metres}, else a share of the source's length */
	const XwaEffectKeyInfo*
		number_key; /* `metres`, or `scale` without its unit: the button says "× source" */
	const AeronConfigNode* number;
};

/* Finds the length of `setting` in `m`. Without a key, it's the length whose keys are directly in `m`. */
Length Length_Of(const EdMap& m, const XwaEffectSetting& setting) {
	static XwaEffectKeyInfo scale = [] {
		XwaEffectKeyInfo key = *XwaEffectKeys_Find(XWA_EFFECT_KEYS_LENGTH, "scale");
		key.unit = nullptr;
		return key;
	}();
	Length length;
	length.map = m;
	if (setting.key && !EdMap_Child(m, setting.key, setting.value, &length.map)) {
		/* no length yet: a mode change makes the setting's map */
		length.map = m;
		length.map.place.table = XWA_EFFECT_KEYS_LENGTH;
		length.map.place.map = nullptr;
		length.map.place.kind_map = nullptr;
		length.map.place.inherited = nullptr;
		length.map.place.parent = setting.key;
		length.map.target = EdMap_ChildTarget(m, setting.key);
	}
	length.node = setting.value;
	length.metres = AeronConfigNode_MapGet(length.node, "metres") != nullptr;
	length.number_key = length.metres ? XwaEffectKeys_Find(XWA_EFFECT_KEYS_LENGTH, "metres") : &scale;
	length.number = AeronConfigNode_MapGet(length.node, length.metres ? "metres" : "scale");
	if (!length.number)
		length.number = Key_Default(length.number_key);
	return length;
}

/* Returns the keys that a new length replaces: all the keys of a map that is only a length, such as a size,
   or the length's keys of a map that has others, such as an offset. */
std::vector<std::string> Length_Replaced(const Length& length) {
	std::vector<std::string> keys;
	const XwaEffectKeyTable* table = XwaEffectKeys_TableInfo(length.map.place.table);
	if (table && table->length_label) {
		for (int i = 0; i < table->count; ++i)
			if (table->keys[i].length_part || table->keys[i].length_limit)
				keys.push_back(table->keys[i].name);
	} else {
		for (size_t i = 0; i < AeronConfigNode_MapCount(length.map.place.map); ++i)
			keys.push_back(AeronConfigNode_MapKeyAt(length.map.place.map, i));
	}
	return keys;
}

/* A length: {of: source, scale, min_m, max_m, shared} or {metres}. Its row shows its mode and its value, and
   its limits show as rows under it. The setting's map is the length or, for a setting without a key, the
   length's keys are directly in `m`, as in an offset. A mode change replaces the length's keys in that map.
   With `can_split`, a size can also become a start and an end. */
EdDice Value_Length(const EdMap& m, const XwaEffectSetting& setting, bool can_split) {
	const XwaEffectKeyInfo* key = setting.key;
	const Length length = Length_Of(m, setting);
	const bool unset_shown =
		setting.unset == XWA_EFFECT_SETTING_AUTO || setting.unset == XWA_EFFECT_SETTING_OFF;
	const bool off = !length.node && key && unset_shown;
	{
		/* the button shows the length's mode, so its value needs no unit; read-only, it's greyed out */
		std::vector<const char*> forms;
		const bool unset_form = key && unset_shown && !AeronConfigNode_MapGet(m.place.inherited, key->name);
		if (unset_form)
			forms.push_back(setting.text);
		const int first = (int)forms.size();
		forms.push_back("\xC3\x97 source");
		forms.push_back("metres");
		if (can_split)
			forms.push_back("start to end");
		const int current = off ? 0 : first + (length.metres ? 1 : 0);
		const int form = EdW::FormMenu("##length_form", forms.data(), (int)forms.size(),
									   length.node || off ? current : -1, true, off);
		if (form >= 0 && unset_form && form == 0) {
			Ed_Remove(m.target, { key->name });
		} else if (form >= 0 && form == first + 2) {
			const AeronConfigNode* from = length.node;
			EdMap_Set(m, key->name, [from] {
				AeronConfigNode* map = XwaEffectDoc_NewMap();
				AeronConfigNode* start =
					from ? AeronConfigNode_Copy(from) : XwaEffectDoc_Parse("{of: source, scale: 0.5}");
				AeronConfigNode* end =
					from ? AeronConfigNode_Copy(from) : XwaEffectDoc_Parse("{of: source, scale: 2.0}");
				if (map && start && AeronConfigNode_MapSet(map, "start", start)) {
					start = nullptr;
					if (end && AeronConfigNode_MapSet(map, "end", end))
						return map;
				}
				AeronConfigNode_Free(map);
				AeronConfigNode_Free(start);
				AeronConfigNode_Free(end);
				return (AeronConfigNode*)nullptr;
			});
		} else if (form >= 0) {
			/* keeps the length, and its range, for the preview's source: a share of it becomes metres, and
			   back */
			const bool to_metres = form == first + 1;
			float low = 1.0f, high = 1.0f;
			const AeronConfigNode* number =
				AeronConfigNode_MapGet(length.node, length.metres ? "metres" : "scale");
			if (EdNode_Number(number, &low))
				high = low;
			else
				EdNode_Pair(number, &low, &high);
			const float factor =
				to_metres ? g_ed.source_m : 1.0f / (g_ed.source_m > 0.0f ? g_ed.source_m : 1.0f);
			if (length.node && length.metres != to_metres)
				low *= factor, high *= factor;
			const bool per_pixel =
				AeronConfigNode_Bool(AeronConfigNode_MapGet(length.node, "per_pixel"), 0) != 0;
			Ed_SetKeys(length.map.target, Length_Replaced(length), [to_metres, low, high, per_pixel] {
				AeronConfigNode* made = XwaEffectDoc_Parse(to_metres ? "{}" : "{of: source}");
				AeronConfigNode* v =
					low == high ? XwaEffectDoc_NewNumber(low, 0) : XwaEffectDoc_NewPair(low, high, 0);
				if (!made || !v || !AeronConfigNode_MapSet(made, to_metres ? "metres" : "scale", v)) {
					AeronConfigNode_Free(made);
					AeronConfigNode_Free(v);
					return (AeronConfigNode*)nullptr;
				}
				AeronConfigNode* flag = per_pixel ? XwaEffectDoc_NewBool(1) : nullptr;
				if (flag && !AeronConfigNode_MapSet(made, "per_pixel", flag))
					AeronConfigNode_Free(flag);
				return made;
			});
		}
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	}
	if (!length.node) {
		/* the button shows what the game does without it */
		if (!off)
			Unset_Text(setting);
		return {};
	}
	return Value_Range(length.map, length.number_key, length.number, true);
}

/* ---- other values ---- */

/* A colour [r, g, b]. Channels that are ranges show as rows under it (List_Channels). */
void Value_Color(const EdMap& m, const XwaEffectKeyInfo* key, const AeronConfigNode* value) {
	float rgb[3] = { 1.0f, 1.0f, 1.0f };
	if (!EdNode_Vector(value, rgb)) {
		/* random channels: their rows show them */
		if (AeronConfigNode_Type(value) == AERON_CONFIG_SEQUENCE)
			return;
		EdNode_Vector(Key_Default(key), rgb);
	}
	if (EdW::Color("##color", rgb)) {
		const float r = rgb[0], g = rgb[1], b = rgb[2];
		EdMap_Set(m, key->name, [r, g, b] {
			const float v[3] = { r, g, b };
			return XwaEffectDoc_NewVector(v);
		});
	}
}

/* Three numbers [x, y, z], such as a direction. */
void Value_Vector(const EdMap& m, const XwaEffectKeyInfo* key, const AeronConfigNode* value, float speed,
				  const char* unit, int decimals, float z) {
	float v[3] = { 0.0f, 0.0f, z };
	EdNode_Vector(value, v);
	if (EdW::Vector("##vector", v, speed, unit, decimals)) {
		const float x = v[0], y = v[1], zz = v[2];
		EdMap_Set(m, key->name, [x, y, zz] {
			const float n[3] = { x, y, zz };
			return XwaEffectDoc_NewVector(n);
		});
	}
}

/* ---- flipbooks ---- */

/* Returns the place bit of a flipbook of `kind` in the map of `m`: the layer's kind in a layer, the look's
   kind in a look. Returns 0 for a flipbook that is missing, or in another map. */
uint32_t Flipbook_Where(const EdMap& m, XwaEffectFlipbookKind kind) {
	if (kind == XWA_EFFECT_FLIPBOOK_MISSING)
		return 0;
	const bool sixway = kind == XWA_EFFECT_FLIPBOOK_SIXWAY;
	if (m.place.table == XWA_EFFECT_KEYS_LAYER)
		return 1u << (sixway ? XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK : XWA_EFFECT_LAYER_FLAT_FLIPBOOK);
	if (m.place.table == XWA_EFFECT_KEYS_LOOK)
		return sixway ? XWA_EFFECT_WHERE_SIXWAY_LOOK : XWA_EFFECT_WHERE_FLAT_LOOK;
	return 0;
}

/* Lists the settings of the map of `m` that the place bit `to` doesn't take, such as smoke_tint when a
   six-way flipbook becomes a flat one. A setting's own map can change place too, so it also lists the
   settings of that map that no longer apply, such as "size.per_pixel" for a six-way flipbook. */
std::vector<std::string> Flipbook_Dropped(const EdMap& m, uint32_t to) {
	std::vector<std::string> dropped;
	XwaEffectPlace place = m.place;
	place.where = to;
	place.where_all = 0;
	for (size_t i = 0; i < AeronConfigNode_MapCount(m.place.map); ++i) {
		const char* name = AeronConfigNode_MapKeyAt(m.place.map, i);
		const XwaEffectKeyInfo* key = XwaEffectKeys_Find(m.place.table, name);
		if (!key)
			continue;
		if (!XwaEffectKeys_Takes(key, to)) {
			dropped.push_back(name);
			continue;
		}
		const AeronConfigNode* value = AeronConfigNode_MapValueAt(m.place.map, i);
		XwaEffectPlace child;
		if (!XwaEffectSettings_Child(&place, key, value, &child))
			continue;
		for (size_t j = 0; j < AeronConfigNode_MapCount(value); ++j) {
			const char* inner = AeronConfigNode_MapKeyAt(value, j);
			const XwaEffectKeyInfo* inner_key = XwaEffectKeys_Find(child.table, inner);
			if (inner_key && !XwaEffectKeys_Takes(inner_key, child.where))
				dropped.push_back(std::string(name) + "." + inner);
		}
	}
	return dropped;
}

/* Sets the flipbook of a layer or a look, setting `key` of `m`, to what `make` returns: a flipbook of `kind`,
   or an image group, which is flat. When the kind of flipbook changes, the same change removes the settings
   that the new kind doesn't take, so that one undo brings them back. */
void Flipbook_Set(const EdMap& m, const XwaEffectKeyInfo* key, XwaEffectFlipbookKind kind,
				  std::function<AeronConfigNode*()> make) {
	const char* replaced[16];
	const int count = XwaEffectSettings_Replaced(&m.place, XwaEffectKeys_Find(m.place.table, key->name),
												 replaced, (int)(sizeof replaced / sizeof replaced[0]));
	std::vector<std::string> removed(replaced, replaced + count);
	const uint32_t to = Flipbook_Where(m, kind);
	if (to && to != m.place.where) {
		const std::vector<std::string> dropped = Flipbook_Dropped(m, to);
		removed.insert(removed.end(), dropped.begin(), dropped.end());
	}
	Ed_Set(m.target, key->name, std::move(make), removed);
}

/* An asset: a flipbook's or a volume's name, or an image group. */
void Value_Asset(const EdMap& m, const XwaEffectSetting& setting) {
	const XwaEffectKeyInfo* key = setting.key;
	const AeronConfigNode* value = setting.value;
	const AeronConfigNodeType type = AeronConfigNode_Type(value);
	const bool flipbook = key->names == XWA_EFFECT_NAMES_FLIPBOOK_OR_GROUP;
	const bool group = key->names == XWA_EFFECT_NAMES_GROUP ||
					   (flipbook && (type == AERON_CONFIG_INT || type == AERON_CONFIG_FLOAT));
	if (flipbook && !m.target.read_only && type != AERON_CONFIG_SEQUENCE) {
		static const char* const forms[] = { "a flipbook", "an image group" };
		const int form = EdW::FormMenu("##asset_form", forms, 2, group ? 1 : 0);
		if (form == 0) {
			/* from an image group: a flat flipbook keeps the layer's settings, else the first flipbook */
			const XwaEffectAssetKind list = XwaEffectAssets_Count(XWA_EFFECT_ASSET_FLAT_FLIPBOOK)
												? XWA_EFFECT_ASSET_FLAT_FLIPBOOK
												: XWA_EFFECT_ASSET_FLIPBOOK;
			const std::string name = XwaEffectAssets_Count(list) ? XwaEffectAssets_Name(list, 0) : "name";
			Flipbook_Set(m, key, XwaEffects_FlipbookKind(name.c_str()),
						 [name] { return XwaEffectDoc_NewString(name.c_str()); });
		} else if (form == 1) {
			Flipbook_Set(m, key, XWA_EFFECT_FLIPBOOK_FLAT, [] {
				return XwaEffectDoc_NewNumber(
					XwaEffectAssets_GroupCount() ? XwaEffectAssets_Group(0, nullptr) : 1, 1);
			});
		}
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	}
	/* a list: its rows show the choices */
	if (type == AERON_CONFIG_SEQUENCE)
		return;
	ImGui::SetNextItemWidth(-FLT_MIN);
	if (group) {
		int number = (int)AeronConfigNode_Int(value, 1);
		bool changed = false;
		if (!value) {
			/* the field says what the game does without it, until a drag picks a group */
			char text[96];
			size_t n = 0;
			for (const char* ch = setting.text; *ch && n + 2 < sizeof text; ++ch) {
				if (*ch == '%')
					text[n++] = '%';
				text[n++] = *ch;
			}
			text[n] = '\0';
			number = XwaEffectAssets_GroupCount() ? XwaEffectAssets_Group(0, nullptr) : 1;
			ImGui::PushStyleColor(ImGuiCol_Text, Unset_Color(setting));
			changed = ImGui::DragInt("##group", &number, 0.2f, 1, 65535, text, ImGuiSliderFlags_AlwaysClamp);
			ImGui::PopStyleColor();
		} else {
			changed =
				ImGui::DragInt("##group", &number, 0.2f, 1, 65535, "group %d", ImGuiSliderFlags_AlwaysClamp);
		}
		if (changed && flipbook)
			Flipbook_Set(m, key, XWA_EFFECT_FLIPBOOK_FLAT,
						 [number] { return XwaEffectDoc_NewNumber(number, 1); });
		else if (changed)
			EdMap_Set(m, key->name, [number] { return XwaEffectDoc_NewNumber(number, 1); });
		if (value && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
			int images = -1;
			for (int i = 0; i < XwaEffectAssets_GroupCount() && images < 0; ++i) {
				int count = 0;
				if (XwaEffectAssets_Group(i, &count) == number)
					images = count;
			}
			if (images > 0)
				ImGui::SetTooltip("Image group %d: %d images", number, images);
			else
				ImGui::SetTooltip(images == 0 ? "Image group %d" : "Image group %d isn't found", number);
		}
		return;
	}
	std::string picked;
	if (!EdValue_NameCombo("##asset", key, EdNode_Word(value), EdValue_Names(key->names), nullptr, &setting,
						   &picked))
		return;
	if (flipbook)
		Flipbook_Set(m, key, XwaEffects_FlipbookKind(picked.c_str()),
					 [picked] { return XwaEffectDoc_NewString(picked.c_str()); });
	else
		EdMap_Set(m, key->name, [picked] { return XwaEffectDoc_NewString(picked.c_str()); });
}

/* Draws the row of an emitter's look: none, or {flipbook: NAME or GROUP, or a list of them, ...}. A new look
   starts with the mod's first flipbook, or else with an image group. */
void Value_Look(const EdMap& m, const XwaEffectSetting& setting) {
	const AeronConfigNode* value = setting.value;
	const int current = !value ? -1 : AeronConfigNode_MapGet(value, "flipbook") ? 1 : 0;
	static const char* const forms[] = { "none", "a flipbook" };
	if (!m.target.read_only) {
		const int form = EdW::FormMenu("##look_form", forms, 2, current);
		if (form >= 0)
			EdMap_Set(m, setting.key->name, [form] {
				char yaml[128];
				if (form == 1 && XwaEffectAssets_Count(XWA_EFFECT_ASSET_FLIPBOOK))
					snprintf(yaml, sizeof yaml, "{flipbook: %s}",
							 XwaEffectAssets_Name(XWA_EFFECT_ASSET_FLIPBOOK, 0));
				else if (form == 1)
					snprintf(yaml, sizeof yaml, "{flipbook: %d}",
							 XwaEffectAssets_GroupCount() ? XwaEffectAssets_Group(0, nullptr) : 1);
				else
					snprintf(yaml, sizeof yaml, "none");
				return XwaEffectDoc_Parse(yaml);
			});
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	}
	if (current < 0) {
		Unset_Text(setting);
		return;
	}
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(forms[current]);
}

/* A yes-or-no setting that the game can also leave out, such as a condition of "Drawn: only when": a list of
   what the game does without it, yes and no. Picking the first removes it. */
void Value_YesNo(const EdMap& m, const XwaEffectSetting& setting) {
	const char* const items[] = { setting.text, "yes", "no" };
	const int current = !setting.value ? 0 : AeronConfigNode_Bool(setting.value, 0) ? 1 : 2;
	if (EdW::BeginCombo("##fact", items[current],
						!setting.value ? Unset_Color(setting) : ImGui::GetColorU32(ImGuiCol_Text))) {
		for (int i = 0; i < 3; ++i)
			if (ImGui::Selectable(items[i], i == current) && i != current) {
				if (i == 0) {
					Ed_Remove(m.target, { setting.key->name });
				} else {
					const bool on = i == 1;
					EdMap_Set(m, setting.key->name, [on] { return XwaEffectDoc_NewBool(on); });
				}
			}
		ImGui::EndCombo();
	}
}

/* The name of an entry, such as an emitter or a light. An emitter's name has a button that opens it. */
void Value_Name(const EdMap& m, const XwaEffectSetting& setting, const char* word) {
	const XwaEffectKeyInfo* key = setting.key;
	const bool emitter = key->names == XWA_EFFECT_NAMES_EMITTER && word && strcmp(word, "none") != 0;
	if (emitter)
		ImGui::SetNextItemWidth(-ImGui::GetFrameHeight() - ImGui::GetStyle().ItemInnerSpacing.x);
	std::string picked;
	if (EdValue_NameCombo("##name", key, word, EdValue_Names(key->names),
						  key->type == XWA_EFFECT_VALUE_NAME ? key->words : nullptr, &setting, &picked))
		Pick_Word(m, setting, picked);
	if (!emitter)
		return;
	/* the button opens the emitter, in a read-only map too */
	ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	ImGui::EndDisabled();
	if (EdW::IconButton("##open", EdW::ICON_OPEN, "Opens the emitter")) {
		const EdPath back = g_ed.selection;
		const std::string name = word;
		Ed_Queue([back, name] {
			Ed_OpenEntry(XWA_EFFECT_DOC_EMITTERS, name.c_str());
			g_ed.back = back;
			g_ed.has_back = true;
		});
	}
	ImGui::BeginDisabled(m.target.read_only);
}

} /* namespace */

AeronConfigNode* EdValue_New(const XwaEffectKeyInfo* key) {
	if (const AeronConfigNode* def = Key_Default(key))
		return AeronConfigNode_Copy(def);
	if (key->new_yaml)
		return XwaEffectDoc_Parse(key->new_yaml);
	char yaml[192];
	switch (key->type) {
		case XWA_EFFECT_VALUE_NUMBER:
		case XWA_EFFECT_VALUE_RANGE:
		case XWA_EFFECT_VALUE_COUNT:
		case XWA_EFFECT_VALUE_START_END:
			return XwaEffectDoc_NewNumber(Key_StartNumber(key), key->integer);
		case XWA_EFFECT_VALUE_CHOICE:
			return XwaEffectDoc_NewWord(key->words && key->words[0].word ? key->words[0].word : "");
		case XWA_EFFECT_VALUE_ASSET: {
			if (key->names == XWA_EFFECT_NAMES_GROUP)
				return XwaEffectDoc_NewNumber(
					XwaEffectAssets_GroupCount() ? XwaEffectAssets_Group(0, nullptr) : 1, 1);
			const std::vector<std::string> names = EdValue_Names(key->names);
			if (names.empty() && key->names == XWA_EFFECT_NAMES_FLIPBOOK_OR_GROUP)
				return XwaEffectDoc_NewNumber(
					XwaEffectAssets_GroupCount() ? XwaEffectAssets_Group(0, nullptr) : 1, 1);
			return XwaEffectDoc_NewString(names.empty() ? "name" : names[0].c_str());
		}
		case XWA_EFFECT_VALUE_NAME: {
			const std::vector<std::string> names = EdValue_Names(key->names);
			return XwaEffectDoc_NewString(names.empty() ? "none" : names[0].c_str());
		}
		case XWA_EFFECT_VALUE_LIGHT: {
			const std::vector<std::string> names = EdValue_Names(XWA_EFFECT_NAMES_LIGHT);
			if (!names.empty())
				return XwaEffectDoc_NewString(names[0].c_str());
			return key->map_yaml ? XwaEffectDoc_Parse(key->map_yaml) : XwaEffectDoc_NewNull();
		}
		case XWA_EFFECT_VALUE_MAP:
			/* a look starts with the mod's first flipbook */
			if (key->sub_table == XWA_EFFECT_KEYS_LOOK) {
				if (XwaEffectAssets_Count(XWA_EFFECT_ASSET_FLIPBOOK)) {
					snprintf(yaml, sizeof yaml, "{flipbook: %s}",
							 XwaEffectAssets_Name(XWA_EFFECT_ASSET_FLIPBOOK, 0));
					return XwaEffectDoc_Parse(yaml);
				}
				return XwaEffectDoc_Parse("none");
			}
			return key->map_yaml ? XwaEffectDoc_Parse(key->map_yaml) : XwaEffectDoc_NewMap();
		default:
			return XwaEffectDoc_NewNull();
	}
}

EdDice EdValue_Draw(const EdMap& m, const XwaEffectSetting& setting, bool form_menu) {
	const XwaEffectKeyInfo* key = setting.key;
	const AeronConfigNode* value = setting.value;
	if (key->type == XWA_EFFECT_VALUE_LENGTH)
		return Value_Length(m, setting, false);
	if (key->type == XWA_EFFECT_VALUE_SIZE) {
		const bool can_split = (key->split_where & m.place.where) != 0;
		if (!AeronConfigNode_MapGet(value, "start"))
			return Value_Length(m, setting, can_split);
		/* its start and end rows show it; where a size can also be one length, a button makes it one */
		if (!m.target.read_only && can_split && !(key->split_only_where & m.place.where) &&
			ImGui::SmallButton("one size")) {
			const AeronConfigNode* start = AeronConfigNode_MapGet(value, "start");
			EdMap_Set(m, key->name, [start] { return AeronConfigNode_Copy(start); });
		}
		return {};
	}
	if (key->sub_table == XWA_EFFECT_KEYS_LOOK) {
		Value_Look(m, setting);
		return {};
	}
	if (key->type == XWA_EFFECT_VALUE_BOOL && setting.unset == XWA_EFFECT_SETTING_OFF) {
		Value_YesNo(m, setting);
		return {};
	}
	const AeronConfigNode* shown = Setting_Shown(setting);
	const Forms forms = Setting_Forms(m, setting);
	const Forms::Kind kind = forms.kinds.empty() ? Forms::VALUE : forms.kinds[(size_t)forms.current];
	const bool number = Key_IsNumber(key);
	if (!m.target.read_only && form_menu && forms.labels.size() > 1) {
		std::vector<const char*> labels;
		for (const std::string& label : forms.labels)
			labels.push_back(label.c_str());
		/* a map has no value on its row, and the game's own choice has none to show, so the button shows its
		   form */
		const bool show_label = kind == Forms::MAP || (kind == Forms::UNSET && !number);
		const int form = EdW::FormMenu("##form", labels.data(), (int)labels.size(), forms.current, show_label,
									   kind == Forms::UNSET);
		if (form >= 0 && forms.kinds[(size_t)form] == Forms::UNSET) {
			Ed_Remove(m.target, { key->name });
		} else if (form >= 0 && forms.kinds[(size_t)form] == Forms::WORD) {
			Pick_Word(m, setting, forms.words[(size_t)form]);
		} else if (form >= 0) {
			EdMap_Set(m, key->name, [key, forms, form, shown] { return Form_Node(key, forms, form, shown); });
		}
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	}
	ImGui::SetNextItemWidth(-FLT_MIN);
	if (kind == Forms::UNSET) {
		if (number)
			Value_Range(m, key, nullptr, false, &setting);
		else if (m.target.read_only || forms.labels.size() <= 1)
			Unset_Text(setting);
		return {};
	}
	const char* word = EdNode_Word(shown);
	if (kind == Forms::WORD) {
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(word ? XwaEffectSettings_WordLabel(key, word) : "");
		return {};
	}
	/* the map's rows show its settings */
	if (kind == Forms::MAP)
		return {};
	if (kind == Forms::VECTOR) {
		Value_Vector(m, key, shown, 0.01f, nullptr, 2, 1.0f);
		return {};
	}
	switch (key->type) {
		case XWA_EFFECT_VALUE_NUMBER:
		case XWA_EFFECT_VALUE_RANGE:
		case XWA_EFFECT_VALUE_COUNT:
		case XWA_EFFECT_VALUE_START_END:
			return Value_Range(m, key, shown, key->type != XWA_EFFECT_VALUE_NUMBER, &setting);
		case XWA_EFFECT_VALUE_VECTOR:
			Value_Vector(m, key, shown, key->speed, key->unit, EdW::Decimals(key->speed, false), 0.0f);
			break;
		case XWA_EFFECT_VALUE_COLOR:
			Value_Color(m, key, shown);
			break;
		case XWA_EFFECT_VALUE_BOOL: {
			bool on = AeronConfigNode_Bool(shown, 0) != 0;
			if (ImGui::Checkbox("##bool", &on))
				EdMap_Set(m, key->name, [on] { return XwaEffectDoc_NewBool(on); });
			break;
		}
		case XWA_EFFECT_VALUE_CHOICE: {
			std::vector<std::string> items;
			if (key->names == XWA_EFFECT_NAMES_LIGHT)
				items = EdValue_Names(XWA_EFFECT_NAMES_LIGHT);
			std::string picked;
			if (EdValue_NameCombo("##choice", key, word, items, key->words, &setting, &picked))
				Pick_Word(m, setting, picked);
			break;
		}
		case XWA_EFFECT_VALUE_NAME:
		case XWA_EFFECT_VALUE_LIGHT:
			Value_Name(m, setting, word);
			break;
		case XWA_EFFECT_VALUE_ASSET:
			Value_Asset(m, setting);
			break;
		case XWA_EFFECT_VALUE_CURVE_STRENGTH:
		case XWA_EFFECT_VALUE_CURVE_LIGHT:
		case XWA_EFFECT_VALUE_RAMP:
		case XWA_EFFECT_VALUE_MAP:
			/* the rows under it show its points, its stops or its settings */
			if (AeronConfigNode_Type(shown) != AERON_CONFIG_SEQUENCE &&
				AeronConfigNode_Type(shown) != AERON_CONFIG_MAP)
				Unset_Text(setting);
			break;
		default:
			break;
	}
	return {};
}

EdDice EdValue_OwnLength(const EdMap& m, const XwaEffectSetting& length) {
	return Value_Length(m, length, false);
}

void EdValue_ToggleRange(const EdMap& m, const XwaEffectSetting& setting) {
	const XwaEffectKeyInfo* key = setting.key;
	if (!key || key->type == XWA_EFFECT_VALUE_LENGTH || key->type == XWA_EFFECT_VALUE_SIZE) {
		/* a length's number, in the map that holds the length's keys */
		if (!setting.value || AeronConfigNode_MapGet(setting.value, "start"))
			return;
		const Length length = Length_Of(m, setting);
		Range_Toggle(length.map, length.number_key, length.number);
		return;
	}
	Range_Toggle(m, key, Setting_Shown(setting));
}
