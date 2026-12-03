/*
 * The effect editor's inspector, on the right: the selected effect, variant, layer, while_dying entry,
 * emitter or light, built from the key table (effect_keys.h). Its sections follow the order authors work in.
 *
 * Every setting that applies to the selection has a row. A setting that isn't changed shows, greyed out, what
 * the game does without it: its default value, what the game works out, such as "until its layers end", what
 * it means to be off, such as "none", or "needed" when the effect doesn't work without it. A changed setting
 * has a reset button, which removes it from the mod's file. A particles layer shows its emitter's settings
 * with the emitter's values; a change applies to that layer only. A section starts open when it holds a
 * changed or needed setting, until the author opens or closes it.
 *
 * The problems of the last rebuild show under the row of their node. Stock entries show the same rows,
 * read-only, with "Edit in mod". Built only with the debug UI.
 */

#include "xwa_remaster/debug/effect_editor_inspector.h"

#include "xwa_remaster/debug/effect_editor_assets.h"
#include "xwa_remaster/debug/widgets.h"
#include "xwa_runtime/models/effect_settings.h"

#include "aeron/asset/flight_names.h"
#include "aeron/log.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

/* What the rows of a map are drawn from, and where their changes are written. */
struct Ctx {
	/* the map whose settings show, NULL while it doesn't exist; a flash's, shockwave's or ribbon's own map,
	   whose settings are the layer's too */
	const AeronConfigNode* map;
	const AeronConfigNode* kind_map;
	/* the values that show for the settings that `map` doesn't have: a particles layer's emitter */
	const AeronConfigNode* base;
	/* the settings are a particles layer's changes to its emitter */
	bool overrides;
	XwaEffectKeyTableId table;
	uint32_t where;
	int indent;
	int layer_kind; /* XwaEffectLayerKind of the layer whose settings show, or -1 */
	/* the setting whose value `map` is, or NULL for the selected entry's own map */
	const XwaEffectKeyInfo* parent;
	/* where `map` is in the mod's tree, for the changes of its settings; read-only for a stock entry */
	EdTarget target;
};

void Row_Key(const Ctx& c, const XwaEffectKeyInfo* key);
void Row_Draw(const Ctx& c, const XwaEffectRow& row);

/* the order of the sections */
const XwaEffectKeySection SECTION_ORDER[] = {
	XWA_EFFECT_SECTION_GENERAL,    XWA_EFFECT_SECTION_LOOK,      XWA_EFFECT_SECTION_SIZE,
	XWA_EFFECT_SECTION_TIMING,     XWA_EFFECT_SECTION_PLACEMENT, XWA_EFFECT_SECTION_OPACITY,
	XWA_EFFECT_SECTION_VISIBILITY, XWA_EFFECT_SECTION_LIGHT,     XWA_EFFECT_SECTION_EMISSION,
	XWA_EFFECT_SECTION_PARTICLES,
};

const char* Section_Label(int section) {
	static const char* const labels[XWA_EFFECT_SECTION_COUNT] = {
		"General", "Look",       "Size",  "Timing",   "Placement and motion",
		"Opacity", "Visibility", "Light", "Emission", "Each particle",
	};
	return section >= 0 && section < XWA_EFFECT_SECTION_COUNT ? labels[section] : "";
}

/* ---- labels ---- */

std::string Key_Help(const XwaEffectKeyInfo* key) { return key->help ? key->help : ""; }

/* Returns the text that the editor shows for a word of a setting (XwaEffectSettings_WordLabel). */
std::string Word_Text(const XwaEffectKeyInfo* key, const char* word) {
	return word ? XwaEffectSettings_WordLabel(key, word) : std::string();
}

/* Logs a key that the inspector would show but that has no label in the key table, once for each key, so that
   a new key isn't left out of the editor without anyone noticing. */
void Report_MissingLabel(const XwaEffectKeyInfo* key) {
	static std::vector<const XwaEffectKeyInfo*> reported;
	if (std::find(reported.begin(), reported.end(), key) != reported.end())
		return;
	reported.push_back(key);
	Aeron_LogError("xwa.effects", "the key table gives %s no label, so the effect editor doesn't show it",
				   key->name);
}

/* ---- reading values ---- */

bool Node_Number(const AeronConfigNode* node, float* out) {
	const AeronConfigNodeType type = AeronConfigNode_Type(node);
	if (type != AERON_CONFIG_INT && type != AERON_CONFIG_FLOAT)
		return false;
	*out = (float)AeronConfigNode_Float(node, 0.0);
	return true;
}

bool Node_Pair(const AeronConfigNode* node, float* low, float* high) {
	return AeronConfigNode_Type(node) == AERON_CONFIG_SEQUENCE && AeronConfigNode_SequenceCount(node) == 2 &&
		   Node_Number(AeronConfigNode_SequenceGet(node, 0), low) &&
		   Node_Number(AeronConfigNode_SequenceGet(node, 1), high);
}

bool Node_Vector(const AeronConfigNode* node, float out[3]) {
	if (AeronConfigNode_Type(node) != AERON_CONFIG_SEQUENCE || AeronConfigNode_SequenceCount(node) != 3)
		return false;
	for (int i = 0; i < 3; ++i)
		if (!Node_Number(AeronConfigNode_SequenceGet(node, (size_t)i), &out[i]))
			return false;
	return true;
}

/* The word a node holds: a string, or true or false. */
const char* Node_Word(const AeronConfigNode* node) {
	if (AeronConfigNode_Type(node) == AERON_CONFIG_STRING)
		return AeronConfigNode_String(node, "");
	if (AeronConfigNode_Type(node) == AERON_CONFIG_BOOL)
		return AeronConfigNode_Bool(node, 0) ? "true" : "false";
	return nullptr;
}

/* A key's default, parsed once. */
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

/* A number to start from when a setting gets a value: its default, else 0 or its minimum. */
float Key_StartNumber(const XwaEffectKeyInfo* key) {
	float value = 0.0f;
	if (!Node_Number(Key_Default(key), &value))
		value = key->min > 0.0f && key->min < FLT_MAX ? key->min : 0.0f;
	if (key->min > -FLT_MAX && value < key->min)
		value = key->min;
	return value;
}

/* Returns where the settings module finds the settings of `c`'s map. */
XwaEffectPlace Ctx_Place(const Ctx& c) {
	XwaEffectPlace place = {};
	place.table = c.table;
	place.where = c.where;
	place.layer_kind = c.layer_kind;
	place.map = c.map;
	place.kind_map = c.kind_map;
	place.inherited = c.base;
	place.parent = c.parent;
	return place;
}

/* Returns the value of a setting in `c`'s map. For a flash, a shockwave or a ribbon, the setting can also be
   in the kind's own map. Returns NULL when neither has it. */
const AeronConfigNode* Ctx_Own(const Ctx& c, const char* name) {
	const XwaEffectPlace place = Ctx_Place(c);
	return XwaEffectSettings_Own(&place, name);
}

/* ---- writing values, through the map's target (effect_editor_write.cpp) ---- */

/* The context of the map that setting `key` of `c` holds. While `c` doesn't have the map, the emitter's map
   shows, and a change makes the map as its target says: from a copy of the emitter's, else with `to_map`
   from the value that isn't a map, else empty. */
Ctx Ctx_Sub(const Ctx& c, const XwaEffectKeyInfo* key,
			AeronConfigNode* (*to_map)(const AeronConfigNode* old) = nullptr) {
	const AeronConfigNode* own = Ctx_Own(c, key->name);
	const AeronConfigNode* base = own ? nullptr : AeronConfigNode_MapGet(c.base, key->name);
	Ctx sub = c;
	sub.map = AeronConfigNode_Type(own) == AERON_CONFIG_MAP ? own : nullptr;
	sub.kind_map = nullptr;
	sub.base = AeronConfigNode_Type(base) == AERON_CONFIG_MAP ? base : nullptr;
	sub.target = Ed_Child(c.target, key->name, AeronConfigNode_MapGet(c.kind_map, key->name) != nullptr,
						  key->drop_when_empty != 0, to_map);
	return sub;
}

/* Sets setting `key` of `c`'s map to what `make` returns, and removes the settings that its value replaces,
   as a light's curve replaces its power, colour and fade, or an offset by x, y, z an offset along an axis. */
void Set(const Ctx& c, const char* key, std::function<AeronConfigNode*()> make) {
	const XwaEffectPlace place = Ctx_Place(c);
	const char* replaced[16];
	const int count = XwaEffectSettings_Replaced(&place, XwaEffectKeys_Find(c.table, key), replaced,
												 (int)(sizeof replaced / sizeof replaced[0]));
	Ed_Set(c.target, key, std::move(make), std::vector<std::string>(replaced, replaced + count));
}

AeronConfigNode* Make_Range(float low, float high, bool integer) {
	if (low == high)
		return XwaEffectDoc_NewNumber(low, integer);
	return XwaEffectDoc_NewPair(low < high ? low : high, low < high ? high : low, integer);
}

/* ---- names offered by NAME and ASSET values ---- */

std::vector<std::string> Names_Of(int kind) {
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
		case XWA_EFFECT_NAMES_SIXWAY:
			assets(XWA_EFFECT_ASSET_SIXWAY);
			break;
		case XWA_EFFECT_NAMES_VOLUME:
			assets(XWA_EFFECT_ASSET_VOLUME);
			break;
		case XWA_EFFECT_NAMES_FLAT_OR_GROUP:
			assets(XWA_EFFECT_ASSET_FLAT);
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

/* ---- what a setting that isn't changed gives ---- */

/* What the game does with a setting that the map doesn't have, in the same order as XwaEffectSettingUnset. */
enum UnsetKind {
	UNSET_DEFAULT = XWA_EFFECT_SETTING_DEFAULT,
	UNSET_AUTO = XWA_EFFECT_SETTING_AUTO,
	UNSET_OFF = XWA_EFFECT_SETTING_OFF,
	UNSET_NEEDED = XWA_EFFECT_SETTING_NEEDED,
};

/* What a setting that the map doesn't have shows: what the game does, and the text that says so. */
struct Unset {
	UnsetKind kind;
	std::string text;
};

Unset Unset_Of(const XwaEffectSetting& setting) { return { (UnsetKind)setting.unset, setting.text }; }

ImU32 Unset_Color(const Unset& unset) {
	return unset.kind == UNSET_NEEDED ? EdW::COLOR_WARNING : ImGui::GetColorU32(ImGuiCol_TextDisabled);
}

/* The text of a setting that isn't changed, in place of its value. */
void Unset_Text(const Unset& unset) {
	ImGui::AlignTextToFramePadding();
	ImGui::PushStyleColor(ImGuiCol_Text, Unset_Color(unset));
	ImGui::TextUnformatted(unset.text.c_str());
	ImGui::PopStyleColor();
}

/* A list whose shown value `text` has its own colour, such as greyed out for what the game does without the
   setting, while the list's arrow keeps its own. Returns whether it's open, as BeginCombo. */
bool Combo_Begin(const char* id, const char* text, ImU32 color) {
	ImDrawList* list = ImGui::GetWindowDrawList();
	const ImVec2 pos = ImGui::GetCursorScreenPos();
	const float width = ImGui::CalcItemWidth();
	const bool open = ImGui::BeginCombo(id, "", ImGuiComboFlags_HeightLarge);
	const ImGuiStyle& style = ImGui::GetStyle();
	const float height = ImGui::GetFrameHeight();
	const ImVec4 clip(pos.x, pos.y, pos.x + width - height, pos.y + height);
	list->AddText(ImGui::GetFont(), ImGui::GetFontSize(),
				  ImVec2(pos.x + style.FramePadding.x, pos.y + style.FramePadding.y),
				  ImGui::GetColorU32(color), text, nullptr, 0.0f, &clip);
	return open;
}

/* A list to pick from: `words` first, then `names`. `current` is the word or the name, or NULL when the
   setting has neither, and `unset` then shows in its place. Returns true with the picked word or name. */
bool Name_Combo(const char* id, const XwaEffectKeyInfo* key, const char* current,
				const std::vector<std::string>& names, const XwaEffectWord* words, const Unset* unset,
				std::string* out) {
	bool picked = false;
	const bool is_word = [&] {
		for (int i = 0; words && words[i].word; ++i)
			if (current && strcmp(current, words[i].word) == 0)
				return true;
		return false;
	}();
	const bool known = is_word || (current && std::find(names.begin(), names.end(), current) != names.end());
	std::string preview;
	ImU32 color = ImGui::GetColorU32(ImGuiCol_Text);
	if (current && current[0])
		preview = is_word ? Word_Text(key, current) : std::string(current) + (known ? "" : "  (not found)");
	else if (unset)
		preview = unset->text, color = Unset_Color(*unset);
	if (Combo_Begin(id, preview.c_str(), color)) {
		for (int i = 0; words && words[i].word; ++i)
			if (ImGui::Selectable(words[i].label, current && strcmp(current, words[i].word) == 0)) {
				*out = words[i].word;
				picked = true;
			}
		if (words && words[0].word && !names.empty())
			ImGui::Separator();
		for (const std::string& name : names)
			if (ImGui::Selectable(name.c_str(), current && name == current)) {
				*out = name;
				picked = true;
			}
		if (names.empty() && !(words && words[0].word))
			ImGui::TextDisabled("None found.");
		ImGui::EndCombo();
	}
	return picked && !(current && *out == current);
}

/* Sets a word or a name picked from a list or a form menu. A word that means the same as no setting removes
   the setting, so the file keeps its shortest form (XwaEffectSettings_IsShortest). */
void Pick_Word(const Ctx& c, const XwaEffectSetting& setting, const std::string& picked) {
	const XwaEffectPlace place = Ctx_Place(c);
	if (XwaEffectSettings_IsShortest(&place, &setting, picked.c_str()))
		Ed_Remove(c.target, { setting.key->name });
	else
		Set(c, setting.key->name, [picked] { return XwaEffectDoc_NewWord(picked.c_str()); });
}

/* Returns the value that a setting gets when the author gives it one: its default, else the value that the
   key table starts it with, else a value from its type. Names and assets come from the mod's lists, which the
   key table can't know. */
AeronConfigNode* Key_NewValue(const XwaEffectKeyInfo* key) {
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
			const std::vector<std::string> names = Names_Of(key->names);
			if (names.empty() && key->names == XWA_EFFECT_NAMES_FLAT_OR_GROUP)
				return XwaEffectDoc_NewNumber(
					XwaEffectAssets_GroupCount() ? XwaEffectAssets_Group(0, nullptr) : 1, 1);
			return XwaEffectDoc_NewString(names.empty() ? "name" : names[0].c_str());
		}
		case XWA_EFFECT_VALUE_NAME: {
			const std::vector<std::string> names = Names_Of(key->names);
			return XwaEffectDoc_NewString(names.empty() ? "none" : names[0].c_str());
		}
		case XWA_EFFECT_VALUE_LIGHT: {
			const std::vector<std::string> names = Names_Of(XWA_EFFECT_NAMES_LIGHT);
			if (!names.empty())
				return XwaEffectDoc_NewString(names[0].c_str());
			return key->map_yaml ? XwaEffectDoc_Parse(key->map_yaml) : XwaEffectDoc_NewNull();
		}
		case XWA_EFFECT_VALUE_MAP:
			/* a look starts with the mod's first six-way flipbook */
			if (key->sub_table == XWA_EFFECT_KEYS_LOOK) {
				if (XwaEffectAssets_Count(XWA_EFFECT_ASSET_SIXWAY)) {
					snprintf(yaml, sizeof yaml, "{sixway: %s}",
							 XwaEffectAssets_Name(XWA_EFFECT_ASSET_SIXWAY, 0));
					return XwaEffectDoc_Parse(yaml);
				}
				return XwaEffectDoc_Parse("none");
			}
			return key->map_yaml ? XwaEffectDoc_Parse(key->map_yaml) : XwaEffectDoc_NewMap();
		default:
			return XwaEffectDoc_NewNull();
	}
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

bool Key_IsNumber(const XwaEffectKeyInfo* key) {
	return key->type == XWA_EFFECT_VALUE_NUMBER || key->type == XWA_EFFECT_VALUE_RANGE ||
		   key->type == XWA_EFFECT_VALUE_COUNT || key->type == XWA_EFFECT_VALUE_START_END;
}

/* Returns the forms that a setting's form menu offers, from the settings module, with the one in use. */
Forms Key_Forms(const Ctx& c, const XwaEffectSetting& setting) {
	const XwaEffectPlace place = Ctx_Place(c);
	XwaEffectForm forms[XWA_EFFECT_FORM_MAX];
	int current = 0;
	const int count = XwaEffectSettings_Forms(&place, &setting, forms, &current);
	Forms f;
	for (int i = 0; i < count; ++i)
		f.add(forms[i].label, (Forms::Kind)forms[i].kind, forms[i].word ? forms[i].word : "",
			  forms[i].key ? forms[i].key : "");
	f.current = count ? current : -1;
	return f;
}

/* Returns the map that a setting gets when its form changes to its map form. A start and an end start from
   the value that the setting had; other maps start as the key table says. */
AeronConfigNode* Map_Starter(const XwaEffectKeyInfo* key, const AeronConfigNode* from) {
	if (key->map_yaml)
		return XwaEffectDoc_Parse(key->map_yaml);
	char yaml[256];
	float value = 0.0f;
	const bool number = Node_Number(from, &value) || Node_Number(Key_Default(key), &value);
	float low = 0.0f, high = 0.0f;
	if (Node_Pair(from, &low, &high))
		value = (low + high) * 0.5f;
	switch (key->sub_table) {
		case XWA_EFFECT_KEYS_START_END:
			if (key->type == XWA_EFFECT_VALUE_COLOR) {
				float rgb[3] = { 1.0f, 1.0f, 1.0f };
				if (!Node_Vector(from, rgb))
					Node_Vector(Key_Default(key), rgb);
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
	AeronConfigNode* value = map ? Key_NewValue(inner) : nullptr;
	if (value && AeronConfigNode_MapSet(map, name, value))
		return map;
	AeronConfigNode_Free(value);
	AeronConfigNode_Free(map);
	return nullptr;
}

/* The node a setting gets when its form changes to `form`. */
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
	return Key_NewValue(key);
}

/* ---- the row's buttons: the dice in the first place, the reset button in the second ---- */

struct Dice {
	bool shown, on;
	const char* tooltip;
	std::function<void()> click;
};

Dice s_dice;

/* ---- problems ---- */

/* The problems about `node`, and with `inside`, about what's in it too. */
void Problems_Under(const AeronConfigNode* node, bool inside, int indent) {
	if (!node)
		return;
	for (int i = 0; i < XwaEffectDoc_ProblemCount(); ++i) {
		const AeronConfigNode* at = nullptr;
		const char* message = XwaEffectDoc_Problem(i, &at);
		if (at && (at == node || (inside && XwaEffectDoc_NodeIsIn(at, node))))
			EdW::PropNote(message, EdW::COLOR_WARNING, indent);
	}
}

/* ---- values ---- */

/* A number or a range, with the dice that turns one into the other. Without a value, `unset` shows in the
   field until a drag or typing gives it one. */
void Value_Range(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* value, bool dice,
				 const Unset* unset = nullptr) {
	const bool integer = key->integer != 0;
	const int decimals = EdW::Decimals(key->speed, integer);
	const float speed = key->speed > 0.0f ? key->speed : 0.01f;
	if (!value && unset && unset->kind != UNSET_DEFAULT) {
		float start = Key_StartNumber(key);
		ImGui::PushStyleColor(ImGuiCol_Text, Unset_Color(*unset));
		const bool changed = EdW::Number("##value", &start, speed, key->min, key->max, key->unit, decimals,
										 -1.0f, unset->text.c_str());
		ImGui::PopStyleColor();
		if (changed)
			Set(c, key->name, [start, integer] { return XwaEffectDoc_NewNumber(start, integer); });
		return;
	}
	float low = 0.0f, high = 0.0f;
	const bool pair = Node_Pair(value, &low, &high);
	if (!pair && !Node_Number(value, &low))
		low = Key_StartNumber(key);
	/* a pair, as an emitter's two cone angles, isn't a random range: up or down, then sideways */
	const bool cone_pair = key->pair != 0;
	if (pair) {
		if (EdW::Range("##range", &low, &high, speed, key->min, key->max, key->unit, decimals))
			Set(c, key->name, [low, high, integer, cone_pair] {
				return cone_pair ? XwaEffectDoc_NewPair(low, high, integer) : Make_Range(low, high, integer);
			});
		if (cone_pair)
			EdW::HelpTooltip("The first angle is up or down, the second sideways.");
	} else if (EdW::Number("##value", &low, speed, key->min, key->max, key->unit, decimals)) {
		Set(c, key->name, [low, integer] { return XwaEffectDoc_NewNumber(low, integer); });
	}
	if (!dice)
		return;
	const Ctx ctx = c;
	const XwaEffectKeyInfo* k = key;
	s_dice.shown = true;
	s_dice.on = pair;
	s_dice.tooltip =
		cone_pair ? (pair ? "Use one cone angle" : "Use two angles: up or down, then sideways")
				  : (pair ? "Use one value" : "Use a random range: each copy or particle gets its own value");
	s_dice.click = [ctx, k, pair, low, high, integer, cone_pair] {
		if (pair) {
			const float mean = integer ? floorf((low + high) * 0.5f + 0.5f) : (low + high) * 0.5f;
			Set(ctx, k->name, [mean, integer] { return XwaEffectDoc_NewNumber(mean, integer); });
			return;
		}
		float a = low * 0.8f, b = low * 1.2f;
		if (integer)
			a = floorf(a), b = ceilf(b);
		if (a == b)
			b = a + 1.0f;
		if (k->min > -FLT_MAX && a < k->min)
			a = k->min;
		if (k->max < FLT_MAX && b > k->max)
			b = k->max;
		if (cone_pair)
			a = b = low;
		Set(ctx, k->name, [a, b, integer] { return XwaEffectDoc_NewPair(a, b, integer); });
	};
}

/* A length: {of: source, scale, min_m, max_m, shared} or {metres}. Its mode and its value show on its row,
   its other settings as rows under it. With `key`, the length is that setting's map; without, its keys are
   `c`'s own, as in an offset or a spread. With `can_split`, a size can become a start and an end. `length`
   is the map that shows, or NULL, and `unset` then says what shows. */
void Value_Length(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* length, bool can_split,
				  const Unset& unset) {
	const bool metres = AeronConfigNode_MapGet(length, "metres") != nullptr;
	const AeronConfigNode* number = AeronConfigNode_MapGet(length, metres ? "metres" : "scale");
	const bool off = !length && key && (unset.kind == UNSET_AUTO || unset.kind == UNSET_OFF);
	{
		/* the button shows the length's mode, so its value needs no unit; read-only, it's greyed out */
		std::vector<const char*> forms;
		const bool unset_form = key && (unset.kind == UNSET_AUTO || unset.kind == UNSET_OFF) &&
								!AeronConfigNode_MapGet(c.base, key->name);
		if (unset_form)
			forms.push_back(unset.text.c_str());
		const int first = (int)forms.size();
		forms.push_back("\xC3\x97 source");
		forms.push_back("metres");
		if (can_split)
			forms.push_back("start to end");
		const int current = off ? 0 : first + (metres ? 1 : 0);
		const int form = EdW::FormMenu("##length_form", forms.data(), (int)forms.size(),
									   length || off ? current : -1, true, off);
		if (form >= 0 && unset_form && form == 0) {
			Ed_Remove(c.target, { key->name });
		} else if (form >= 0 && form == first + 2) {
			const AeronConfigNode* from = length;
			Set(c, key->name, [from] {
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
			 * back */
			const bool to_metres = form == first + 1;
			float low = 1.0f, high = 1.0f;
			if (Node_Number(number, &low))
				high = low;
			else
				Node_Pair(number, &low, &high);
			const float factor =
				to_metres ? g_ed.source_m : 1.0f / (g_ed.source_m > 0.0f ? g_ed.source_m : 1.0f);
			if (length && metres != to_metres)
				low *= factor, high *= factor;
			const bool per_pixel = AeronConfigNode_Bool(AeronConfigNode_MapGet(length, "per_pixel"), 0) != 0;
			auto make = [to_metres, low, high, per_pixel] {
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
			};
			if (key) {
				Set(c, key->name, make);
			} else {
				/* the length's keys are the map's own: they're replaced, its other keys stay */
				std::vector<std::string> parts;
				int count = 0;
				const XwaEffectKeyInfo* keys = XwaEffectKeys_Table(c.table, &count);
				for (int i = 0; i < count; ++i)
					if (keys[i].length_part || keys[i].length_limit)
						parts.push_back(keys[i].name);
				Ed_SetKeys(c.target, parts, make);
			}
		}
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	}
	if (!length) {
		/* the button shows what the game does without it */
		if (!off)
			Unset_Text(unset);
		return;
	}
	const Ctx inner = key ? Ctx_Sub(c, key) : c;
	static XwaEffectKeyInfo scale = [] {
		XwaEffectKeyInfo key = *XwaEffectKeys_Find(XWA_EFFECT_KEYS_LENGTH, "scale");
		key.unit = nullptr;
		return key;
	}();
	const XwaEffectKeyInfo* value_key =
		metres ? XwaEffectKeys_Find(XWA_EFFECT_KEYS_LENGTH, "metres") : &scale;
	Value_Range(inner, value_key, number ? number : Key_Default(value_key), true);
}

/* A colour [r, g, b]. Channels that are ranges show as rows under it (Rows_Under). */
void Value_Color(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* value) {
	float rgb[3] = { 1.0f, 1.0f, 1.0f };
	if (!Node_Vector(value, rgb)) {
		/* random channels: their rows show them */
		if (AeronConfigNode_Type(value) == AERON_CONFIG_SEQUENCE)
			return;
		Node_Vector(Key_Default(key), rgb);
	}
	if (EdW::Color("##color", rgb)) {
		const float r = rgb[0], g = rgb[1], b = rgb[2];
		Set(c, key->name, [r, g, b] {
			const float v[3] = { r, g, b };
			return XwaEffectDoc_NewVector(v);
		});
	}
}

/* An asset: a flipbook's or a volume's name, or an image group. */
void Value_Asset(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* value,
				 const Unset& unset) {
	const AeronConfigNodeType type = AeronConfigNode_Type(value);
	const bool group =
		key->names == XWA_EFFECT_NAMES_GROUP || (key->names == XWA_EFFECT_NAMES_FLAT_OR_GROUP &&
												 (type == AERON_CONFIG_INT || type == AERON_CONFIG_FLOAT));
	if (key->names == XWA_EFFECT_NAMES_FLAT_OR_GROUP && !c.target.read_only &&
		type != AERON_CONFIG_SEQUENCE) {
		static const char* const forms[] = { "a flat flipbook", "an image group" };
		const int form = EdW::FormMenu("##asset_form", forms, 2, group ? 1 : 0);
		if (form == 0)
			Set(c, key->name, [] {
				return XwaEffectDoc_NewString(XwaEffectAssets_Count(XWA_EFFECT_ASSET_FLAT)
												  ? XwaEffectAssets_Name(XWA_EFFECT_ASSET_FLAT, 0)
												  : "name");
			});
		else if (form == 1)
			Set(c, key->name, [] {
				return XwaEffectDoc_NewNumber(
					XwaEffectAssets_GroupCount() ? XwaEffectAssets_Group(0, nullptr) : 1, 1);
			});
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
			for (const char* ch = unset.text.c_str(); *ch && n + 2 < sizeof text; ++ch) {
				if (*ch == '%')
					text[n++] = '%';
				text[n++] = *ch;
			}
			text[n] = '\0';
			number = XwaEffectAssets_GroupCount() ? XwaEffectAssets_Group(0, nullptr) : 1;
			ImGui::PushStyleColor(ImGuiCol_Text, Unset_Color(unset));
			changed = ImGui::DragInt("##group", &number, 0.2f, 1, 65535, text, ImGuiSliderFlags_AlwaysClamp);
			ImGui::PopStyleColor();
		} else {
			changed =
				ImGui::DragInt("##group", &number, 0.2f, 1, 65535, "group %d", ImGuiSliderFlags_AlwaysClamp);
		}
		if (changed)
			Set(c, key->name, [number] { return XwaEffectDoc_NewNumber(number, 1); });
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
	if (Name_Combo("##asset", key, Node_Word(value), Names_Of(key->names), nullptr, &unset, &picked))
		Set(c, key->name, [picked] { return XwaEffectDoc_NewString(picked.c_str()); });
}

/* An emitter's look: none, {sixway: NAME, ...} or {sprite: NAME or GROUP, ...}. */
void Value_Look(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* value, const Unset& unset) {
	const int current = !value                                    ? -1
						: AeronConfigNode_MapGet(value, "sixway") ? 1
						: AeronConfigNode_MapGet(value, "sprite") ? 2
																  : 0;
	static const char* const forms[] = { "none", "a six-way flipbook", "a sprite" };
	if (!c.target.read_only) {
		const int form = EdW::FormMenu("##look_form", forms, 3, current);
		if (form >= 0)
			Set(c, key->name, [form] {
				char yaml[128];
				if (form == 1)
					snprintf(yaml, sizeof yaml, "{sixway: %s}",
							 XwaEffectAssets_Count(XWA_EFFECT_ASSET_SIXWAY)
								 ? XwaEffectAssets_Name(XWA_EFFECT_ASSET_SIXWAY, 0)
								 : "name");
				else if (form == 2 && XwaEffectAssets_Count(XWA_EFFECT_ASSET_FLAT))
					snprintf(yaml, sizeof yaml, "{sprite: %s}",
							 XwaEffectAssets_Name(XWA_EFFECT_ASSET_FLAT, 0));
				else if (form == 2)
					snprintf(yaml, sizeof yaml, "{sprite: %d}",
							 XwaEffectAssets_GroupCount() ? XwaEffectAssets_Group(0, nullptr) : 1);
				else
					snprintf(yaml, sizeof yaml, "none");
				return XwaEffectDoc_Parse(yaml);
			});
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	}
	if (current < 0) {
		Unset_Text(unset);
		return;
	}
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(forms[current]);
}

/* A fact of `when`: any, yes or no. */
void Value_Fact(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* value, const Unset& unset) {
	const char* const items[] = { unset.text.c_str(), "yes", "no" };
	int current = !value ? 0 : AeronConfigNode_Bool(value, 0) ? 1 : 2;
	if (Combo_Begin("##fact", items[current],
					!value ? Unset_Color(unset) : ImGui::GetColorU32(ImGuiCol_Text))) {
		for (int i = 0; i < 3; ++i)
			if (ImGui::Selectable(items[i], i == current) && i != current) {
				if (i == 0) {
					Ed_Remove(c.target, { key->name });
				} else {
					const bool on = i == 1;
					Set(c, key->name, [on] { return XwaEffectDoc_NewBool(on); });
				}
			}
		ImGui::EndCombo();
	}
}

/* Draws the value of a setting: its form menu when it has two forms or more, then the widget of the form in
   use. Without a value, the widget shows what the game does without the setting. A group's row has its own
   form menu, and draws its key's value with `form_menu` off. */
void Value_Key(const Ctx& c, const XwaEffectSetting& setting, bool form_menu = true) {
	const XwaEffectKeyInfo* key = setting.key;
	const AeronConfigNode* value = setting.value;
	const Unset unset = Unset_Of(setting);
	if (key->type == XWA_EFFECT_VALUE_LENGTH) {
		Value_Length(c, key, value, false, unset);
		return;
	}
	if (key->type == XWA_EFFECT_VALUE_SIZE) {
		if (AeronConfigNode_MapGet(value, "start")) {
			/* its start and end rows show it; where a size can also be one length, a button makes it one */
			if (!c.target.read_only && (key->split_where & c.where) && !(key->split_only_where & c.where)) {
				if (ImGui::SmallButton("one size")) {
					const AeronConfigNode* start = AeronConfigNode_MapGet(value, "start");
					Set(c, key->name, [start] { return AeronConfigNode_Copy(start); });
				}
			}
		} else {
			Value_Length(c, key, value, (key->split_where & c.where) != 0, unset);
		}
		return;
	}
	if (key->sub_table == XWA_EFFECT_KEYS_LOOK) {
		Value_Look(c, key, value, unset);
		return;
	}
	if (key->type == XWA_EFFECT_VALUE_BOOL && unset.kind == UNSET_OFF) {
		Value_Fact(c, key, value, unset);
		return;
	}
	const AeronConfigNode* shown = value ? value : unset.kind == UNSET_DEFAULT ? Key_Default(key) : nullptr;
	const Forms forms = Key_Forms(c, setting);
	const Forms::Kind kind = forms.kinds.empty() ? Forms::VALUE : forms.kinds[(size_t)forms.current];
	const bool number = Key_IsNumber(key);
	if (!c.target.read_only && form_menu && forms.labels.size() > 1) {
		std::vector<const char*> labels;
		for (const std::string& label : forms.labels)
			labels.push_back(label.c_str());
		/* a map has no value on its row, and the game's own choice has none to show, so the button shows its
		   form */
		const bool show_label = kind == Forms::MAP || (kind == Forms::UNSET && !number);
		const int form = EdW::FormMenu("##form", labels.data(), (int)labels.size(), forms.current, show_label,
									   kind == Forms::UNSET);
		if (form >= 0 && forms.kinds[(size_t)form] == Forms::UNSET) {
			Ed_Remove(c.target, { key->name });
		} else if (form >= 0 && forms.kinds[(size_t)form] == Forms::WORD) {
			Pick_Word(c, setting, forms.words[(size_t)form]);
		} else if (form >= 0) {
			const XwaEffectKeyInfo* k = key;
			Set(c, key->name, [k, forms, form, shown] { return Form_Node(k, forms, form, shown); });
		}
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	}
	ImGui::SetNextItemWidth(-FLT_MIN);
	if (kind == Forms::UNSET) {
		if (number)
			Value_Range(c, key, nullptr, false, &unset);
		else if (c.target.read_only || forms.labels.size() <= 1)
			Unset_Text(unset);
		return;
	}
	const char* word = Node_Word(shown);
	if (kind == Forms::WORD) {
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(Word_Text(key, word).c_str());
		return;
	}
	/* the map's rows show its settings */
	if (kind == Forms::MAP)
		return;
	if (kind == Forms::VECTOR) {
		float v[3] = { 0.0f, 0.0f, 1.0f };
		Node_Vector(shown, v);
		if (EdW::Vector("##vector", v, 0.01f, nullptr, 2)) {
			const float x = v[0], y = v[1], z = v[2];
			Set(c, key->name, [x, y, z] {
				const float n[3] = { x, y, z };
				return XwaEffectDoc_NewVector(n);
			});
		}
		return;
	}
	switch (key->type) {
		case XWA_EFFECT_VALUE_NUMBER:
		case XWA_EFFECT_VALUE_RANGE:
		case XWA_EFFECT_VALUE_COUNT:
		case XWA_EFFECT_VALUE_START_END:
			Value_Range(c, key, shown, key->type != XWA_EFFECT_VALUE_NUMBER, &unset);
			break;
		case XWA_EFFECT_VALUE_VECTOR: {
			float v[3] = { 0.0f, 0.0f, 0.0f };
			Node_Vector(shown, v);
			if (EdW::Vector("##vector", v, key->speed, key->unit, EdW::Decimals(key->speed, false))) {
				const float x = v[0], y = v[1], z = v[2];
				Set(c, key->name, [x, y, z] {
					const float n[3] = { x, y, z };
					return XwaEffectDoc_NewVector(n);
				});
			}
			break;
		}
		case XWA_EFFECT_VALUE_COLOR:
			Value_Color(c, key, shown);
			break;
		case XWA_EFFECT_VALUE_BOOL: {
			bool on = AeronConfigNode_Bool(shown, 0) != 0;
			if (ImGui::Checkbox("##bool", &on))
				Set(c, key->name, [on] { return XwaEffectDoc_NewBool(on); });
			break;
		}
		case XWA_EFFECT_VALUE_CHOICE: {
			std::vector<std::string> items;
			if (key->names == XWA_EFFECT_NAMES_LIGHT)
				items = Names_Of(XWA_EFFECT_NAMES_LIGHT);
			std::string picked;
			if (Name_Combo("##choice", key, word, items, key->words, &unset, &picked))
				Pick_Word(c, setting, picked);
			break;
		}
		case XWA_EFFECT_VALUE_NAME:
		case XWA_EFFECT_VALUE_LIGHT: {
			const bool emitter = key->names == XWA_EFFECT_NAMES_EMITTER && word && strcmp(word, "none") != 0;
			if (emitter)
				ImGui::SetNextItemWidth(-ImGui::GetFrameHeight() - ImGui::GetStyle().ItemInnerSpacing.x);
			std::string picked;
			if (Name_Combo("##name", key, word, Names_Of(key->names),
						   key->type == XWA_EFFECT_VALUE_NAME ? key->words : nullptr, &unset, &picked))
				Pick_Word(c, setting, picked);
			if (emitter) {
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
				ImGui::BeginDisabled(c.target.read_only);
			}
			break;
		}
		case XWA_EFFECT_VALUE_ASSET:
			Value_Asset(c, key, value, unset);
			break;
		case XWA_EFFECT_VALUE_CURVE_STRENGTH:
		case XWA_EFFECT_VALUE_CURVE_LIGHT:
		case XWA_EFFECT_VALUE_RAMP:
		case XWA_EFFECT_VALUE_MAP:
			/* the rows under it show its points, its stops or its settings */
			if (AeronConfigNode_Type(shown) != AERON_CONFIG_SEQUENCE &&
				AeronConfigNode_Type(shown) != AERON_CONFIG_MAP)
				Unset_Text(unset);
			break;
		default:
			break;
	}
}

/* ---- the rows under a setting ---- */

void Rows_Map(const Ctx& c, const XwaEffectKeyInfo* parent_key, const XwaEffectPlace& child);

/* Draws the length whose keys are the map's own, as in an offset or a spread, as a row of its own. Its label
   and its help come from the key table. */
void Row_InlineLength(const Ctx& c) {
	const XwaEffectKeyTable* table = XwaEffectKeys_TableInfo(c.table);
	const XwaEffectPlace place = Ctx_Place(c);
	XwaEffectSetting length;
	XwaEffectSettings_GetLength(&place, &length);
	ImGui::PushID("length");
	EdW::PropRow(table->length_label, table->length_help,
				 length.changed     ? (c.overrides ? EdW::LABEL_OVERRIDE : EdW::LABEL_SET)
				 : length.inherited ? EdW::LABEL_DEFAULT
									: EdW::LABEL_NEEDED,
				 c.indent);
	s_dice = Dice();
	ImGui::BeginDisabled(c.target.read_only);
	Value_Length(c, nullptr, length.value, false, Unset_Of(length));
	ImGui::EndDisabled();
	if (!c.target.read_only && s_dice.shown) {
		EdW::PropButtons();
		if (EdW::IconButton("##dice", EdW::ICON_DICE, s_dice.tooltip, s_dice.on))
			s_dice.click();
	}
	s_dice = Dice();
	ImGui::PopID();
}

/* A curve: a lens flare's [[ms, strength]], or a light's [[ms, [r, g, b], power_w]]. */
void Rows_Curve(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* list) {
	const bool light = key->type == XWA_EFFECT_VALUE_CURVE_LIGHT;
	const char* name = key->name;
	const int count = (int)AeronConfigNode_SequenceCount(list);
	const int indent = c.indent + 1;
	for (int i = 0; i < count; ++i) {
		const AeronConfigNode* point = AeronConfigNode_SequenceGet(list, (size_t)i);
		ImGui::PushID(i);
		char label[32];
		snprintf(label, sizeof label, "Point %d", i + 1);
		EdW::PropRow(label, light ? "Time, colour and power in watts" : "Time and flare strength",
					 c.base ? EdW::LABEL_DEFAULT : EdW::LABEL_SET, indent);
		float ms = 0.0f;
		Node_Number(AeronConfigNode_SequenceGet(point, 0), &ms);
		const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
		const float width = (ImGui::GetContentRegionAvail().x - spacing * 2.0f) / 3.0f;
		ImGui::BeginDisabled(c.target.read_only);
		if (EdW::Number("##ms", &ms, 5.0f, 0.0f, FLT_MAX, "ms", 0, width))
			Ed_Change(c.target, name, { EdChange::SET, i, 0 },
					  [ms] { return XwaEffectDoc_NewNumber(ms, 0); });
		ImGui::SameLine(0.0f, spacing);
		if (light) {
			float rgb[3] = { 1.0f, 1.0f, 1.0f }, watts = 0.0f;
			Node_Vector(AeronConfigNode_SequenceGet(point, 1), rgb);
			Node_Number(AeronConfigNode_SequenceGet(point, 2), &watts);
			if (ImGui::ColorEdit3("##rgb", rgb,
								  ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float |
									  ImGuiColorEditFlags_HDR)) {
				const float r = rgb[0], g = rgb[1], b = rgb[2];
				Ed_Change(c.target, name, { EdChange::SET, i, 1 }, [r, g, b] {
					const float v[3] = { r, g, b };
					return XwaEffectDoc_NewVector(v);
				});
			}
			ImGui::SameLine(0.0f, spacing);
			if (EdW::Number("##watts", &watts, 10.0f, 0.0f, FLT_MAX, "W", 0, -FLT_MIN))
				Ed_Change(c.target, name, { EdChange::SET, i, 2 },
						  [watts] { return XwaEffectDoc_NewNumber(watts, 0); });
		} else {
			float strength = 0.0f;
			Node_Number(AeronConfigNode_SequenceGet(point, 1), &strength);
			if (EdW::Number("##strength", &strength, 0.01f, 0.0f, FLT_MAX, nullptr, 2, -FLT_MIN))
				Ed_Change(c.target, name, { EdChange::SET, i, 1 },
						  [strength] { return XwaEffectDoc_NewNumber(strength, 0); });
		}
		ImGui::EndDisabled();
		if (!c.target.read_only && count > 1) {
			EdW::PropButtons();
			ImGui::Dummy(ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()));
			ImGui::SameLine();
			if (EdW::IconButton("##remove", EdW::ICON_CROSS, "Removes the point"))
				Ed_Change(c.target, name, { EdChange::REMOVE, i, -1 });
		}
		if (!c.base)
			Problems_Under(point, true, indent);
		ImGui::PopID();
	}
	if (!c.target.read_only && count < XWA_EFFECT_CURVE_MAX) {
		EdW::PropRow("", nullptr, EdW::LABEL_SET, indent);
		if (ImGui::SmallButton("+ point")) {
			float last = 0.0f;
			Node_Number(AeronConfigNode_SequenceGet(AeronConfigNode_SequenceGet(list, (size_t)count - 1), 0),
						&last);
			const float ms = count ? last + 100.0f : 0.0f;
			Ed_Change(c.target, name, { EdChange::INSERT, count, -1 }, [ms, light] {
				char yaml[96];
				snprintf(yaml, sizeof yaml, light ? "[%.6g, [1.0, 0.8, 0.5], 0.0]" : "[%.6g, 0.0]", ms);
				return XwaEffectDoc_Parse(yaml);
			});
		}
	}
}

/* A fire ramp: [[place, [r, g, b]], ...], places from 0 to 1. */
void Rows_Ramp(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* list) {
	const char* name = key->name;
	const int count = (int)AeronConfigNode_SequenceCount(list);
	const int indent = c.indent + 1;
	for (int i = 0; i < count; ++i) {
		const AeronConfigNode* stop = AeronConfigNode_SequenceGet(list, (size_t)i);
		ImGui::PushID(i);
		char label[32];
		snprintf(label, sizeof label, "Stop %d", i + 1);
		EdW::PropRow(label, "Position from 0, the darkest fire, to 1, the brightest, and the colour there",
					 c.base ? EdW::LABEL_DEFAULT : EdW::LABEL_SET, indent);
		float place = 0.0f, rgb[3] = { 1.0f, 1.0f, 1.0f };
		Node_Number(AeronConfigNode_SequenceGet(stop, 0), &place);
		Node_Vector(AeronConfigNode_SequenceGet(stop, 1), rgb);
		ImGui::BeginDisabled(c.target.read_only);
		if (EdW::Number("##place", &place, 0.01f, 0.0f, 1.0f, nullptr, 2,
						ImGui::GetContentRegionAvail().x * 0.35f))
			Ed_Change(c.target, name, { EdChange::SET, i, 0 },
					  [place] { return XwaEffectDoc_NewNumber(place, 0); });
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
		if (EdW::Color("##rgb", rgb)) {
			const float r = rgb[0], g = rgb[1], b = rgb[2];
			Ed_Change(c.target, name, { EdChange::SET, i, 1 }, [r, g, b] {
				const float v[3] = { r, g, b };
				return XwaEffectDoc_NewVector(v);
			});
		}
		ImGui::EndDisabled();
		if (!c.target.read_only && count > 1) {
			EdW::PropButtons();
			ImGui::Dummy(ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()));
			ImGui::SameLine();
			if (EdW::IconButton("##remove", EdW::ICON_CROSS, "Removes the stop"))
				Ed_Change(c.target, name, { EdChange::REMOVE, i, -1 });
		}
		if (!c.base)
			Problems_Under(stop, true, indent);
		ImGui::PopID();
	}
	if (!c.target.read_only && count < XWA_EFFECT_RAMP_MAX) {
		EdW::PropRow("", nullptr, EdW::LABEL_SET, indent);
		if (ImGui::SmallButton("+ stop"))
			Ed_Change(c.target, name, { EdChange::INSERT, count, -1 }, [count] {
				return XwaEffectDoc_Parse(count ? "[1.0, [1.0, 1.0, 1.0]]" : "[0.0, [1.0, 0.3, 0.1]]");
			});
	}
}

/* A colour's channels, when one of them is a range. */
void Rows_Channels(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* list) {
	static const char* const channels[3] = { "Red", "Green", "Blue" };
	for (int i = 0; i < 3; ++i) {
		ImGui::PushID(i);
		EdW::PropRow(channels[i], "One value, or a random range",
					 c.base ? EdW::LABEL_DEFAULT : EdW::LABEL_SET, c.indent + 1);
		float low = 0.0f, high = 0.0f;
		const AeronConfigNode* channel = AeronConfigNode_SequenceGet(list, (size_t)i);
		const bool pair = Node_Pair(channel, &low, &high);
		if (!pair)
			Node_Number(channel, &low);
		ImGui::BeginDisabled(c.target.read_only);
		if (pair ? EdW::Range("##channel", &low, &high, 0.01f, 0.0f, FLT_MAX, nullptr, 2)
				 : EdW::Number("##channel", &low, 0.01f, 0.0f, FLT_MAX, nullptr, 2))
			Ed_Change(c.target, key->name, { EdChange::SET, i, -1 }, [low, high, pair] {
				return pair ? Make_Range(low, high, false) : XwaEffectDoc_NewNumber(low, 0);
			});
		ImGui::EndDisabled();
		ImGui::PopID();
	}
}

/* A look's list of flipbooks or groups, of which each copy shows one. */
void Rows_Choices(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* list) {
	const char* name = key->name;
	const int count = (int)AeronConfigNode_SequenceCount(list);
	for (int i = 0; i < count; ++i) {
		ImGui::PushID(i);
		char label[24];
		snprintf(label, sizeof label, "Choice %d", i + 1);
		EdW::PropRow(label, "Each copy of the layer shows one of the choices.",
					 c.base ? EdW::LABEL_DEFAULT : EdW::LABEL_SET, c.indent + 1);
		const AeronConfigNode* item = AeronConfigNode_SequenceGet(list, (size_t)i);
		ImGui::BeginDisabled(c.target.read_only);
		if (AeronConfigNode_Type(item) == AERON_CONFIG_INT) {
			int group = (int)AeronConfigNode_Int(item, 1);
			if (ImGui::DragInt("##group", &group, 0.2f, 1, 65535, "group %d", ImGuiSliderFlags_AlwaysClamp))
				Ed_Change(c.target, name, { EdChange::SET, i, -1 },
						  [group] { return XwaEffectDoc_NewNumber(group, 1); });
		} else {
			std::string picked;
			if (Name_Combo("##asset", key, Node_Word(item), Names_Of(key->names), nullptr, nullptr, &picked))
				Ed_Change(c.target, name, { EdChange::SET, i, -1 },
						  [picked] { return XwaEffectDoc_NewString(picked.c_str()); });
		}
		ImGui::EndDisabled();
		if (!c.target.read_only && count > 1) {
			EdW::PropButtons();
			ImGui::Dummy(ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()));
			ImGui::SameLine();
			if (EdW::IconButton("##remove", EdW::ICON_CROSS, "Removes the choice"))
				Ed_Change(c.target, name, { EdChange::REMOVE, i, -1 });
		}
		ImGui::PopID();
	}
	if (!c.target.read_only && count < XWA_EFFECT_LOOK_CHOICES) {
		EdW::PropRow("", nullptr, EdW::LABEL_SET, c.indent + 1);
		if (ImGui::SmallButton("+ choice")) {
			/* a copy of the last choice */
			const AeronConfigNode* last = AeronConfigNode_SequenceGet(list, (size_t)count - 1);
			Ed_Change(c.target, name, { EdChange::INSERT, count, -1 },
					  [last] { return AeronConfigNode_Copy(last); });
		}
	}
}

/* Draws the rows under a setting whose value is a map, a list of points or choices, or a colour with ranges.
 */
void Rows_Under(const Ctx& c, const XwaEffectKeyInfo* key, const AeronConfigNode* value) {
	const AeronConfigNodeType type = AeronConfigNode_Type(value);
	if (type == AERON_CONFIG_SEQUENCE) {
		float rgb[3];
		if (key->type == XWA_EFFECT_VALUE_CURVE_STRENGTH || key->type == XWA_EFFECT_VALUE_CURVE_LIGHT)
			Rows_Curve(c, key, value);
		else if (key->type == XWA_EFFECT_VALUE_RAMP)
			Rows_Ramp(c, key, value);
		else if (key->type == XWA_EFFECT_VALUE_COLOR && !Node_Vector(value, rgb))
			Rows_Channels(c, key, value);
		else if (key->type == XWA_EFFECT_VALUE_ASSET)
			Rows_Choices(c, key, value);
		return;
	}
	if (key->choice_list && value && !c.target.read_only) {
		/* one choice can become a list, of which each copy shows one */
		EdW::PropRow("", nullptr, EdW::LABEL_SET, c.indent + 1);
		if (ImGui::SmallButton("+ choice")) {
			const AeronConfigNode* from = value;
			Set(c, key->name, [from] {
				AeronConfigNode* list = XwaEffectDoc_NewList();
				for (size_t i = 0; list && i < 2; ++i) {
					AeronConfigNode* item = AeronConfigNode_Copy(from);
					if (!item || !AeronConfigNode_SequenceInsertAt(list, i, item)) {
						AeronConfigNode_Free(item);
						AeronConfigNode_Free(list);
						return (AeronConfigNode*)nullptr;
					}
				}
				return list;
			});
		}
		ImGui::SetItemTooltip("Gives each copy of the layer one of several sprites");
		return;
	}
	const XwaEffectPlace place = Ctx_Place(c);
	XwaEffectPlace child;
	if (XwaEffectSettings_Child(&place, key, value, &child))
		Rows_Map(c, key, child);
}

/* Draws a row for each setting of a map that is the value of another setting, such as the settings of a
   spread. When the map comes from a particles layer's emitter, its rows show the emitter's values. */
void Rows_Map(const Ctx& c, const XwaEffectKeyInfo* parent_key, const XwaEffectPlace& child) {
	Ctx inner = Ctx_Sub(c, parent_key);
	inner.table = child.table;
	inner.where = child.where;
	inner.parent = parent_key;
	inner.indent = c.indent + 1;
	const XwaEffectPlace place = Ctx_Place(inner);
	XwaEffectRow rows[96];
	const int count = XwaEffectSettings_Rows(&place, -1, rows, (int)(sizeof rows / sizeof rows[0]));
	for (int i = 0; i < count; ++i)
		Row_Draw(inner, rows[i]);
}

/* ---- an effect's or a variant's light ---- */

/* Where an effect's light comes from: what its `from` says, a light of the `lights` section, or, without
   either, the default. */
enum LightFrom { LIGHT_DEFAULT = 0, LIGHT_SIXWAY, LIGHT_VOLUME, LIGHT_CURVE, LIGHT_NONE, LIGHT_NAMED };

const char* Light_Label(LightFrom from) {
	switch (from) {
		case LIGHT_SIXWAY:
			return "first six-way layer";
		case LIGHT_VOLUME:
			return "first volume layer";
		case LIGHT_CURVE:
			return "its own curve";
		case LIGHT_NONE:
			return "none";
		default:
			return "";
	}
}

/* The light that a list of layers gives by default, as the loader finds it: a six-way layer's, else a
   volume layer's, else none. */
LightFrom Light_OfLayers(const AeronConfigNode* layers) {
	LightFrom from = LIGHT_NONE;
	for (size_t i = 0; i < AeronConfigNode_SequenceCount(layers); ++i) {
		const int kind = Ed_LayerKind(AeronConfigNode_SequenceGet(layers, i));
		if (kind == XWA_EFFECT_LAYER_SIXWAY)
			return LIGHT_SIXWAY;
		if (kind == XWA_EFFECT_LAYER_VOLUME)
			from = LIGHT_VOLUME;
	}
	return from;
}

/* An effect's default light: a six-way layer's in any of its variants, else a volume layer's, else none. */
LightFrom Light_EffectDefault(const AeronConfigNode* effect) {
	const AeronConfigNode* variants = AeronConfigNode_MapGet(effect, "variants");
	if (!variants)
		return Light_OfLayers(AeronConfigNode_MapGet(effect, "layers"));
	LightFrom from = LIGHT_NONE;
	for (size_t i = 0; i < AeronConfigNode_SequenceCount(variants); ++i) {
		const LightFrom layers =
			Light_OfLayers(AeronConfigNode_MapGet(AeronConfigNode_SequenceGet(variants, i), "layers"));
		if (layers == LIGHT_SIXWAY)
			return layers;
		if (layers == LIGHT_VOLUME)
			from = layers;
	}
	return from;
}

/* A `light` value: where it comes from, its light's name, and its map's keys. */
struct LightValue {
	LightFrom from;
	std::string name;
	const AeronConfigNode* map;
};

/* The word of `from` that says where the light comes from. */
const char* Light_Word(LightFrom from) {
	switch (from) {
		case LIGHT_SIXWAY:
			return "sixway";
		case LIGHT_VOLUME:
			return "volume";
		case LIGHT_CURVE:
			return "curve";
		case LIGHT_NONE:
			return "none";
		default:
			return "";
	}
}

/* Reads a `light` as the loader does: none, a light's name, or a map whose `from` is sixway, volume, curve,
   none or a light's name. */
LightValue Light_Read(const AeronConfigNode* value) {
	LightValue light = { LIGHT_DEFAULT, std::string(), nullptr };
	if (AeronConfigNode_Type(value) == AERON_CONFIG_STRING) {
		light.name = AeronConfigNode_String(value, "");
		light.from = light.name == "none" ? LIGHT_NONE : LIGHT_NAMED;
		if (light.from == LIGHT_NONE)
			light.name.clear();
		return light;
	}
	if (AeronConfigNode_Type(value) != AERON_CONFIG_MAP)
		return light;
	light.map = value;
	const AeronConfigNode* from = AeronConfigNode_MapGet(value, "from");
	if (AeronConfigNode_Type(from) != AERON_CONFIG_STRING)
		return light;
	const std::string word = AeronConfigNode_String(from, "");
	for (LightFrom known : { LIGHT_SIXWAY, LIGHT_VOLUME, LIGHT_CURVE, LIGHT_NONE })
		if (word == Light_Word(known)) {
			light.from = known;
			return light;
		}
	light.from = LIGHT_NAMED;
	light.name = word;
	return light;
}

/* Writes the `light` of `holder` in its shortest form: without a strength of 1, as a light's name or none
   rather than a map with only `from`, and, for an effect, no key rather than an empty map. */
void Light_Tidy(AeronConfigNode* holder, bool variant) {
	if (!holder)
		return;
	const size_t at = AeronConfigNode_MapFindIndex(holder, "light");
	if (at == SIZE_MAX)
		return;
	AeronConfigNode* light = AeronConfigNode_MapValueAtMutable(holder, at);
	if (AeronConfigNode_Type(light) != AERON_CONFIG_MAP)
		return;
	float strength = 0.0f;
	if (Node_Number(AeronConfigNode_MapGet(light, "strength"), &strength) && strength == 1.0f)
		AeronConfigNode_MapRemoveAt(light, AeronConfigNode_MapFindIndex(light, "strength"));
	const AeronConfigNode* from = AeronConfigNode_MapGet(light, "from");
	if (!from) {
		/* a variant's light without `from` is its own layers' default, not the effect's light */
		if (!variant && AeronConfigNode_MapCount(light) == 0)
			AeronConfigNode_MapRemoveAt(holder, at);
		return;
	}
	/* a bare word other than none is a light's name */
	const std::string word = AeronConfigNode_String(from, "");
	if (AeronConfigNode_MapCount(light) == 1 && AeronConfigNode_Type(from) == AERON_CONFIG_STRING &&
		word != Light_Word(LIGHT_SIXWAY) && word != Light_Word(LIGHT_VOLUME) &&
		word != Light_Word(LIGHT_CURVE)) {
		AeronConfigNode* short_form = XwaEffectDoc_NewString(word.c_str());
		if (!AeronConfigNode_MapSet(holder, "light", short_form))
			AeronConfigNode_Free(short_form);
	}
}

/* The tidy of an effect's and of a variant's light target. */
void Light_TidyEffect(AeronConfigNode* effect) { Light_Tidy(effect, false); }
void Light_TidyVariant(AeronConfigNode* variant) { Light_Tidy(variant, true); }

/* The light from `from` (a light's `name` for LIGHT_NAMED), with the strength and the curve of `now`. */
AeronConfigNode* Light_Node(const LightValue& now, LightFrom from, const std::string& name) {
	if (from == LIGHT_NONE)
		return XwaEffectDoc_NewWord("none");
	AeronConfigNode* map = XwaEffectDoc_NewMap();
	if (!map)
		return nullptr;
	auto put = [map](const char* key, AeronConfigNode* value) {
		if (value && !AeronConfigNode_MapSet(map, key, value))
			AeronConfigNode_Free(value);
	};
	if (from != LIGHT_DEFAULT)
		put("from", XwaEffectDoc_NewString(from == LIGHT_NAMED ? name.c_str() : Light_Word(from)));
	if (const AeronConfigNode* strength = AeronConfigNode_MapGet(now.map, "strength"))
		put("strength", AeronConfigNode_Copy(strength));
	if (from == LIGHT_CURVE) {
		const AeronConfigNode* curve = AeronConfigNode_MapGet(now.map, "curve");
		put("curve",
			curve ? AeronConfigNode_Copy(curve)
				  : XwaEffectDoc_Parse("[[0, [1.0, 0.6, 0.3], 200000.0], [400, [1.0, 0.6, 0.3], 0.0]]"));
		for (const char* key : { "radius_m", "power_w_per_m" })
			if (const AeronConfigNode* value = AeronConfigNode_MapGet(now.map, key))
				put(key, AeronConfigNode_Copy(value));
	}
	return map;
}

/* Makes the map of a light whose value isn't a map, for its strength: a light's name becomes {from: NAME}. */
AeronConfigNode* Light_ToMap(const AeronConfigNode* old) {
	const LightValue light = Light_Read(old);
	return light.from == LIGHT_NAMED ? Light_Node(light, LIGHT_NAMED, light.name) : XwaEffectDoc_NewMap();
}

/* An effect's or a variant's light: a row that says where it comes from, and the rows of its strength and,
   for its own curve, of the curve. The file keeps the shortest form (Light_Tidy). */
void Row_EffectLight(const Ctx& c, const XwaEffectKeyInfo* key) {
	const bool variant = c.table == XWA_EFFECT_KEYS_VARIANT;
	const AeronConfigNode* value = AeronConfigNode_MapGet(c.map, key->name);
	LightValue now = Light_Read(value);
	/* a variant's map without `from` is its own layers' default */
	if (variant && now.map && now.from == LIGHT_DEFAULT)
		now.from = Light_OfLayers(AeronConfigNode_MapGet(c.map, "layers"));
	const LightFrom fallback = variant ? LIGHT_DEFAULT : Light_EffectDefault(c.map);
	const std::vector<std::string> names = Names_Of(XWA_EFFECT_NAMES_LIGHT);
	std::string preview;
	/* the row's label is greyed out for the default */
	if (now.from == LIGHT_DEFAULT)
		preview = variant ? "the effect's light" : Light_Label(fallback);
	else if (now.from == LIGHT_NAMED)
		preview = now.name +
				  (std::find(names.begin(), names.end(), now.name) == names.end() ? "  (not found)" : "");
	else
		preview = Light_Label(now.from);

	ImGui::PushID(key->name);
	EdW::PropRow(key->label, Key_Help(key).c_str(), value ? EdW::LABEL_SET : EdW::LABEL_DEFAULT, c.indent);
	/* the light's changes go through a target that writes it in its shortest form after each one */
	Ctx with_tidy = c;
	with_tidy.target.tidy = variant ? Light_TidyVariant : Light_TidyEffect;
	const EdTarget target = with_tidy.target;
	const std::string light_key = key->name;
	const LightValue before = now;
	auto choose = [target, light_key, variant, before](LightFrom from, const std::string& name) {
		if (variant && from == LIGHT_DEFAULT)
			Ed_Remove(target, { light_key });
		else
			Ed_Set(target, light_key.c_str(),
				   [before, from, name] { return Light_Node(before, from, name); });
	};
	ImGui::BeginDisabled(c.target.read_only);
	ImGui::SetNextItemWidth(-FLT_MIN);
	if (Combo_Begin("##from", preview.c_str(),
					ImGui::GetColorU32(value ? ImGuiCol_Text : ImGuiCol_TextDisabled))) {
		const std::string first =
			variant ? "the effect's light  (default)" : std::string(Light_Label(fallback)) + "  (default)";
		/* an effect's `from` that names its default light gives the same light */
		const bool is_default = now.from == LIGHT_DEFAULT || (!variant && now.from == fallback);
		if (ImGui::Selectable(first.c_str(), is_default) && now.from != LIGHT_DEFAULT)
			choose(LIGHT_DEFAULT, std::string());
		for (LightFrom from : { LIGHT_SIXWAY, LIGHT_VOLUME, LIGHT_CURVE, LIGHT_NONE }) {
			if (!variant && from == fallback)
				continue;
			if (ImGui::Selectable(Light_Label(from), now.from == from) && now.from != from)
				choose(from, std::string());
		}
		if (!names.empty())
			ImGui::SeparatorText("Named lights");
		for (const std::string& name : names)
			if (ImGui::Selectable(name.c_str(), now.from == LIGHT_NAMED && now.name == name) &&
				!(now.from == LIGHT_NAMED && now.name == name))
				choose(LIGHT_NAMED, name);
		ImGui::EndCombo();
	}
	ImGui::EndDisabled();
	if (!c.target.read_only && value) {
		EdW::PropButtons();
		ImGui::Dummy(ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()));
		ImGui::SameLine();
		const std::string tooltip = variant ? std::string("Use the effect's light")
											: std::string("Reset to the default: ") + Light_Label(fallback);
		if (EdW::IconButton("##reset", EdW::ICON_RESET, tooltip.c_str()))
			Ed_Remove(c.target, { key->name });
	}
	Problems_Under(value, AeronConfigNode_Type(value) != AERON_CONFIG_MAP, c.indent);

	/* its strength, and its curve, when there is a light of its own */
	const LightFrom shown = now.from == LIGHT_DEFAULT ? fallback : now.from;
	if (shown != LIGHT_NONE && !(variant && now.from == LIGHT_DEFAULT)) {
		Ctx light = Ctx_Sub(with_tidy, key, Light_ToMap);
		light.table = XWA_EFFECT_KEYS_EFFECT_LIGHT;
		light.where = XWA_EFFECT_WHERE_ANY;
		light.indent = c.indent + 1;
		Row_Key(light, XwaEffectKeys_Find(XWA_EFFECT_KEYS_EFFECT_LIGHT, "strength"));
		if (now.from == LIGHT_CURVE)
			for (const char* name : { "curve", "radius_m", "power_w_per_m" })
				Row_Key(light, XwaEffectKeys_Find(XWA_EFFECT_KEYS_EFFECT_LIGHT, name));
	}
	ImGui::PopID();
}

/* The reset button's tooltip: what the setting goes back to. */
std::string Reset_Tooltip(const Ctx& c, const Unset& unset) {
	if (c.base)
		return "Use the emitter's value";
	if (unset.text.empty())
		return "Reset to the default";
	return "Reset to the default: " + unset.text;
}

/* A row for `key` of the map of `c`, and the rows under it. */
void Row_Key(const Ctx& c, const XwaEffectKeyInfo* table_key) {
	if (!table_key)
		return;
	if (!table_key->label) {
		Report_MissingLabel(table_key);
		return;
	}
	if (table_key->type == XWA_EFFECT_VALUE_LIGHT && table_key->sub_table == XWA_EFFECT_KEYS_EFFECT_LIGHT) {
		Row_EffectLight(c, table_key);
		return;
	}
	const XwaEffectPlace place = Ctx_Place(c);
	XwaEffectSetting setting;
	XwaEffectSettings_Get(&place, table_key, &setting);
	const XwaEffectKeyInfo* key = setting.key;
	const AeronConfigNode* own = setting.changed ? setting.value : nullptr;
	const AeronConfigNode* value = setting.value;
	const Unset unset = Unset_Of(setting);
	const bool needed = !value && unset.kind == UNSET_NEEDED;
	const EdW::LabelStyle style = own      ? (c.overrides ? EdW::LABEL_OVERRIDE : EdW::LABEL_SET)
								  : needed ? EdW::LABEL_NEEDED
										   : EdW::LABEL_DEFAULT;
	ImGui::PushID(key->name);
	EdW::PropRow(key->label, Key_Help(key).c_str(), style, c.indent);
	s_dice = Dice();
	ImGui::BeginDisabled(c.target.read_only);
	Value_Key(c, setting);
	ImGui::EndDisabled();
	/* a layer's kind is what it is, and a needed setting can't be removed */
	const bool reset = own && !key->layer_kind && (unset.kind != UNSET_NEEDED || c.base);
	if (!c.target.read_only && (s_dice.shown || reset)) {
		EdW::PropButtons();
		if (s_dice.shown) {
			if (EdW::IconButton("##dice", EdW::ICON_DICE, s_dice.tooltip, s_dice.on))
				s_dice.click();
		} else {
			ImGui::Dummy(ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()));
		}
		if (reset) {
			ImGui::SameLine();
			if (EdW::IconButton("##reset", EdW::ICON_RESET, Reset_Tooltip(c, unset).c_str()))
				Ed_Remove(c.target, { key->name });
		}
	}
	s_dice = Dice();
	/* the problems of a map show under the rows of its settings; an emitter's under its own rows */
	const AeronConfigNodeType type = AeronConfigNode_Type(own);
	Problems_Under(own,
				   type != AERON_CONFIG_MAP && key->type != XWA_EFFECT_VALUE_CURVE_STRENGTH &&
					   key->type != XWA_EFFECT_VALUE_CURVE_LIGHT && key->type != XWA_EFFECT_VALUE_RAMP,
				   c.indent);
	if (value)
		Rows_Under(c, key, value);
	ImGui::PopID();
}

/* A row for a group of keys that exclude each other, such as a layer's offset along an axis or by x, y, z.
   Its form menu picks one of the keys, which removes the others, and its reset button removes them all. The
   value and the rows under it are those of the key in use. */
void Row_Group(const Ctx& c, const XwaEffectKeyGroup* group) {
	const XwaEffectPlace place = Ctx_Place(c);
	XwaEffectForm forms[XWA_EFFECT_FORM_MAX];
	int current = 0;
	const int count = XwaEffectSettings_GroupForms(&place, group, forms, &current);
	const XwaEffectKeyInfo* key = XwaEffectSettings_GroupKey(&place, group);
	XwaEffectSetting setting = {};
	if (key)
		XwaEffectSettings_Get(&place, key, &setting);
	ImGui::PushID(group->label);
	EdW::PropRow(group->label, group->help,
				 setting.changed ? (c.overrides ? EdW::LABEL_OVERRIDE : EdW::LABEL_SET) : EdW::LABEL_DEFAULT,
				 c.indent);
	s_dice = Dice();
	ImGui::BeginDisabled(c.target.read_only);
	const Unset unset = { UNSET_OFF, group->unset_text };
	/* removes every key of the group, in one change */
	auto remove_all = [&c, group] {
		std::vector<std::string> keys;
		for (const XwaEffectKeyForm* f = group->forms; f->key; ++f)
			keys.push_back(f->key);
		Ed_Remove(c.target, keys);
	};
	if (!c.target.read_only) {
		const char* labels[XWA_EFFECT_FORM_MAX];
		for (int i = 0; i < count; ++i)
			labels[i] = forms[i].label;
		/* the button names the form when the row has no value: none, or a map with its rows under it */
		const bool show_label = !key || key->type == XWA_EFFECT_VALUE_MAP;
		const int form = EdW::FormMenu("##form", labels, count, current, show_label, !key);
		if (form == 0) {
			remove_all();
		} else if (form > 0) {
			/* a key that the map already has keeps its value, as in a map that has two keys of the group */
			const XwaEffectKeyInfo* picked = XwaEffectKeys_Find(c.table, forms[form].key);
			const AeronConfigNode* had = picked ? Ctx_Own(c, picked->name) : nullptr;
			if (picked)
				Set(c, picked->name,
					[picked, had] { return had ? AeronConfigNode_Copy(had) : Key_NewValue(picked); });
		}
		if (key)
			ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	}
	if (key)
		Value_Key(c, setting, false);
	else if (c.target.read_only)
		Unset_Text(unset);
	ImGui::EndDisabled();
	if (!c.target.read_only && (s_dice.shown || setting.changed)) {
		EdW::PropButtons();
		if (s_dice.shown) {
			if (EdW::IconButton("##dice", EdW::ICON_DICE, s_dice.tooltip, s_dice.on))
				s_dice.click();
		} else {
			ImGui::Dummy(ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()));
		}
		if (setting.changed) {
			ImGui::SameLine();
			if (EdW::IconButton("##reset", EdW::ICON_RESET, Reset_Tooltip(c, unset).c_str()))
				remove_all();
		}
	}
	s_dice = Dice();
	/* the problems of each key, such as a map that has two of them */
	for (const XwaEffectKeyForm* f = group->forms; f->key; ++f) {
		const AeronConfigNode* own = Ctx_Own(c, f->key);
		Problems_Under(own, AeronConfigNode_Type(own) != AERON_CONFIG_MAP, c.indent);
	}
	if (setting.value)
		Rows_Under(c, key, setting.value);
	ImGui::PopID();
}

/* Draws a row that the settings module gives, and the rows under it. */
void Row_Draw(const Ctx& c, const XwaEffectRow& row) {
	switch (row.kind) {
		case XWA_EFFECT_ROW_LENGTH:
			Row_InlineLength(c);
			break;
		case XWA_EFFECT_ROW_GROUP:
			Row_Group(c, row.group);
			break;
		default: {
			Ctx indented = c;
			indented.indent += row.indent;
			Row_Key(indented, row.key);
			break;
		}
	}
}

/* ---- the inspector ---- */

/* A section's header. It starts open when it holds a changed or needed setting, and stays open while the
   same thing is selected, until the author opens or closes that section, which then stays so for every
   selection. `group` tells apart the sections of the same name, such as an emitter's and a layer's. */
bool Section_Header(int group, int section, bool open_by_default) {
	struct State {
		bool chosen, open;
		EdPath selection;
	};
	static std::map<std::pair<int, int>, State> states;
	const auto found = states.find({ group, section });
	State& state = states[{ group, section }];
	if (found == states.end() || (!state.chosen && !EdPath_Equal(&state.selection, &g_ed.selection))) {
		state.open = open_by_default;
		state.selection = g_ed.selection;
	} else if (!state.chosen) {
		state.open |= open_by_default;
	}
	ImGui::SetNextItemOpen(state.open, ImGuiCond_Always);
	const bool open = ImGui::CollapsingHeader(Section_Label(section));
	if (open != state.open) {
		state.chosen = true;
		state.open = open;
	}
	return open;
}

/* Draws the sections of the settings of `c`'s map, each with the rows that the settings module gives it. A
   section starts open when it holds a changed or needed setting. */
void Inspector_Sections(const Ctx& c) {
	const XwaEffectPlace place = Ctx_Place(c);
	for (XwaEffectKeySection section : SECTION_ORDER) {
		XwaEffectRow rows[96];
		const int count = XwaEffectSettings_Rows(&place, section, rows, (int)(sizeof rows / sizeof rows[0]));
		if (count == 0)
			continue;
		bool open = false;
		for (int i = 0; i < count; ++i) {
			const XwaEffectKeyInfo* key =
				rows[i].group ? XwaEffectSettings_GroupKey(&place, rows[i].group) : rows[i].key;
			XwaEffectSetting setting;
			XwaEffectSettings_Get(&place, key, &setting);
			open |= setting.changed ||
					(!rows[i].group && !setting.value && setting.unset == XWA_EFFECT_SETTING_NEEDED);
		}
		ImGui::PushID(section);
		if (Section_Header(c.overrides ? -1 - (int)c.table : (int)c.table, section, open) &&
			EdW::BeginProps("rows")) {
			for (int i = 0; i < count; ++i)
				Row_Draw(c, rows[i]);
			EdW::EndProps();
		}
		ImGui::PopID();
	}
}

/* For an effect with variants, the settings of the variant shown in the timeline and the preview, such as its
   weight and its light, under the effect's. */
void Inspector_ShownVariant(const Ctx& effect, const AeronConfigNode* node) {
	const AeronConfigNode* variants = AeronConfigNode_MapGet(node, "variants");
	const int count = (int)AeronConfigNode_SequenceCount(variants);
	if (count <= 0)
		return;
	const int index = g_ed.variant < count ? g_ed.variant : 0;
	const AeronConfigNode* variant = AeronConfigNode_SequenceGet(variants, (size_t)index);
	if (AeronConfigNode_Type(variant) != AERON_CONFIG_MAP)
		return;
	char title[32];
	snprintf(title, sizeof title, "Variant %d", index + 1);
	ImGui::Spacing();
	ImGui::SeparatorText(title);
	EdPath path = effect.target.node;
	EdPath_PushKey(&path, "variants");
	EdPath_PushIndex(&path, index);
	Ctx c = effect;
	c.map = variant;
	c.target = Ed_Target(path);
	c.table = XWA_EFFECT_KEYS_VARIANT;
	c.where = XWA_EFFECT_WHERE_EFFECT_VARIANT;
	ImGui::PushID("shown_variant");
	Inspector_Sections(c);
	ImGui::PopID();
}

/* The title and the place of the selection, its lock, and its problems. */
void Inspector_Header(const AeronConfigNode* node, EdSelKind kind) {
	XwaEffectDocSection section = XWA_EFFECT_DOC_EFFECTS;
	const char* name = "";
	EdPath_EntryOf(&g_ed.selection, &section, &name);
	char title[160];
	const int layer_kind = kind == ED_SEL_LAYER ? Ed_LayerKind(node) : -1;
	const EdSeg& last = g_ed.selection.seg[g_ed.selection.count - 1];
	switch (kind) {
		case ED_SEL_EFFECT:
			snprintf(title, sizeof title, "Effect \xC2\xB7 %s", name);
			break;
		case ED_SEL_VARIANT:
			snprintf(title, sizeof title, "Variant %d", last.index + 1);
			break;
		case ED_SEL_LAYER:
			if (last.index >= 0)
				snprintf(title, sizeof title, "Layer %d \xC2\xB7 %s", last.index + 1,
						 Ed_KindLabel(layer_kind));
			else
				snprintf(title, sizeof title, "Fallback \xC2\xB7 %s", Ed_KindLabel(layer_kind));
			break;
		case ED_SEL_DYING_ENTRY:
			snprintf(title, sizeof title, "While dying %d", last.index + 1);
			break;
		case ED_SEL_EMITTER:
			snprintf(title, sizeof title, "Emitter \xC2\xB7 %s", name);
			break;
		case ED_SEL_LIGHT:
			snprintf(title, sizeof title, "Light \xC2\xB7 %s", name);
			break;
		default:
			title[0] = '\0';
			break;
	}
	if (g_ed.has_back && kind == ED_SEL_EMITTER) {
		if (EdW::IconButton("##back", EdW::ICON_BACK, "Back to the layer")) {
			const EdPath back = g_ed.back;
			Ed_Queue([back] {
				g_ed.has_back = false;
				Ed_Select(back);
			});
		}
		ImGui::SameLine();
	}
	if (layer_kind >= 0) {
		const ImVec2 pos = ImGui::GetCursorScreenPos();
		ImGui::GetWindowDrawList()->AddRectFilled(
			ImVec2(pos.x, pos.y + 3.0f), ImVec2(pos.x + 4.0f, pos.y + ImGui::GetFrameHeight() - 3.0f),
			Ed_KindColor(layer_kind), 1.0f);
		ImGui::Dummy(ImVec2(6.0f, ImGui::GetFrameHeight()));
		ImGui::SameLine();
	}
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(title);
	/* where it is, as links to what it's in */
	if (g_ed.selection.count > 2) {
		EdPath path = g_ed.selection;
		path.count = 2;
		ImGui::TextDisabled("in");
		ImGui::SameLine();
		if (ImGui::TextLink(name))
			Ed_Select(path);
		for (int i = 2; i + 1 < g_ed.selection.count; ++i) {
			path.seg[path.count++] = g_ed.selection.seg[i];
			const EdSelKind link_kind = EdPath_Kind(&path);
			const bool variant = link_kind == ED_SEL_VARIANT || EdPath_IsEffectVariant(&path);
			if (!variant && link_kind != ED_SEL_LAYER)
				continue;
			char link[48];
			snprintf(link, sizeof link, "%s %d##%d", variant ? "variant" : "layer",
					 path.seg[path.count - 1].index + 1, i);
			ImGui::SameLine();
			ImGui::TextDisabled("\xE2\x80\xBA");
			ImGui::SameLine();
			if (ImGui::TextLink(link))
				Ed_Select(path);
		}
	}
	if (kind == ED_SEL_EMITTER) {
		const int uses = Ed_EmitterUses(name);
		if (uses == 1)
			ImGui::TextDisabled("Used once.");
		else
			ImGui::TextDisabled("Used %d times.", uses);
		EdW::HelpTooltip("Counts the particles layers and trails that use it, in both files. A change "
						 "affects all of them.");
	}
	if (g_ed.selection.stock) {
		const ImVec2 pos = ImGui::GetCursorScreenPos();
		const float h = ImGui::GetFrameHeight();
		EdW::DrawIcon(ImGui::GetWindowDrawList(), ImVec2(pos.x + h * 0.5f, pos.y + h * 0.5f), h * 0.6f,
					  EdW::ICON_LOCK, EdW::COLOR_STOCK);
		ImGui::Dummy(ImVec2(h, h));
		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		ImGui::TextDisabled("Stock: read-only.");
		ImGui::SameLine();
		if (ImGui::Button("Edit in mod")) {
			const std::string entry = name;
			const EdPath selection = g_ed.selection;
			Ed_Queue([section, entry, selection] {
				if (XwaEffectDoc_EditInMod(section, entry.c_str())) {
					EdPath in_mod = selection;
					in_mod.stock = false;
					g_ed.has_back = false;
					Ed_Select(in_mod);
				}
			});
		}
		EdW::HelpTooltip("Copies it into the mod under the same name, so you can change it. The mod's copy "
						 "replaces the stock one.");
	}
	/* the problems of the selection */
	int problems = 0;
	for (int i = 0; i < XwaEffectDoc_ProblemCount(); ++i) {
		const AeronConfigNode* at = nullptr;
		XwaEffectDoc_Problem(i, &at);
		problems += at && XwaEffectDoc_NodeIsIn(at, node);
	}
	if (problems > 0) {
		ImGui::PushStyleColor(ImGuiCol_Text, EdW::COLOR_WARNING);
		const bool open = ImGui::TreeNodeEx("##problems", ImGuiTreeNodeFlags_DefaultOpen, "%d %s", problems,
											problems == 1 ? "problem" : "problems");
		ImGui::PopStyleColor();
		if (open) {
			for (int i = 0; i < XwaEffectDoc_ProblemCount(); ++i) {
				const AeronConfigNode* at = nullptr;
				const char* message = XwaEffectDoc_Problem(i, &at);
				if (!at || !XwaEffectDoc_NodeIsIn(at, node))
					continue;
				ImGui::PushID(i);
				ImGui::PushTextWrapPos(0.0f);
				if (ImGui::Selectable(message)) {
					EdPath path;
					if (EdPath_Find(at, &path))
						Ed_Select(path);
				}
				ImGui::PopTextWrapPos();
				ImGui::PopID();
			}
			ImGui::TreePop();
		}
	}
	ImGui::Separator();
}

/* The settings of the emitter that a particles layer names. They show the emitter's values; a change applies
   to this layer only, in its `emitter` map, which goes away with its last change. */
void Inspector_LayerEmitter(const Ctx& layer, const AeronConfigNode* node) {
	const char* name = AeronConfigNode_String(AeronConfigNode_MapGet(node, "particles"), nullptr);
	const AeronConfigNode* emitter =
		name ? AeronConfigNode_MapGet(XwaEffectDoc_ModSection(XWA_EFFECT_DOC_EMITTERS, 0), name) : nullptr;
	const bool stock = !emitter;
	if (!emitter && name)
		emitter = AeronConfigNode_MapGet(XwaEffectDoc_StockSection(XWA_EFFECT_DOC_EMITTERS), name);
	if (!emitter)
		return;
	const AeronConfigNode* overrides = AeronConfigNode_MapGet(node, "emitter");
	char title[96];
	snprintf(title, sizeof title, "Emitter %s", name);
	ImGui::Spacing();
	ImGui::SeparatorText(title);
	Ctx c = layer;
	c.map = AeronConfigNode_Type(overrides) == AERON_CONFIG_MAP ? overrides : nullptr;
	c.kind_map = nullptr;
	c.base = emitter;
	c.overrides = true;
	c.table = XWA_EFFECT_KEYS_EMITTER;
	c.where = XWA_EFFECT_WHERE_ANY;
	c.indent = 0;
	c.layer_kind = -1;
	/* the layer's `emitter` map, whose first keys start from the emitter's values */
	const XwaEffectKeyInfo* key = XwaEffectKeys_Find(XWA_EFFECT_KEYS_LAYER, "emitter");
	c.target = Ed_Child(layer.target, "emitter", false, key && key->drop_when_empty, nullptr);
	c.target.inherit_from = c.target.count;
	EdPath_Entry(&c.target.emitter, XWA_EFFECT_DOC_EMITTERS, name, stock);
	ImGui::PushID("emitter");
	Inspector_Sections(c);
	ImGui::PopID();
}

/* A volume's fallback: the layer drawn where the volume isn't. */
void Inspector_Fallback(const Ctx& layer, const AeronConfigNode* node) {
	if (!ImGui::CollapsingHeader("Fallback", ImGuiTreeNodeFlags_DefaultOpen))
		return;
	const AeronConfigNode* fallback = AeronConfigNode_MapGet(node, "fallback");
	if (fallback) {
		ImGui::AlignTextToFramePadding();
		ImGui::Text("A %s layer.", Ed_KindLabel(Ed_LayerKind(fallback)));
		ImGui::SameLine();
		if (ImGui::SmallButton("Select it")) {
			EdPath path = g_ed.selection;
			EdPath_PushKey(&path, "fallback");
			Ed_Select(path);
		}
		return;
	}
	ImGui::AlignTextToFramePadding();
	ImGui::TextDisabled("By default, the volume's own flat flipbook.");
	if (layer.target.read_only)
		return;
	ImGui::SameLine();
	if (ImGui::SmallButton("Make a sprite layer"))
		Set(layer, "fallback", [] {
			char yaml[160];
			if (XwaEffectAssets_Count(XWA_EFFECT_ASSET_FLAT))
				snprintf(yaml, sizeof yaml,
						 "{sprite: %s, size: {of: source, scale: 1.0}, duration_ms: 1000.0}",
						 XwaEffectAssets_Name(XWA_EFFECT_ASSET_FLAT, 0));
			else
				snprintf(yaml, sizeof yaml,
						 "{sprite: %d, size: {of: source, scale: 1.0}, duration_ms: 1000.0}",
						 XwaEffectAssets_GroupCount() ? XwaEffectAssets_Group(0, nullptr) : 1);
			return XwaEffectDoc_Parse(yaml);
		});
}

} /* namespace */

void EdInspector_Draw(void) {
	const EdSelKind kind = EdPath_Kind(&g_ed.selection);
	const AeronConfigNode* node = kind != ED_SEL_NONE ? EdPath_Resolve(&g_ed.selection) : nullptr;
	if (!node) {
		ImGui::TextDisabled("Select an effect, a layer, an emitter or a light.");
		return;
	}
	Inspector_Header(node, kind);
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		ImGui::TextColored(
			ImGui::ColorConvertU32ToFloat4(EdW::COLOR_WARNING),
			"It's written in a way that the editor can't show. Fix it in the mod's effects.yaml.");
		return;
	}
	Ctx c = {};
	c.map = node;
	c.where = XWA_EFFECT_WHERE_ANY;
	c.layer_kind = -1;
	c.target = Ed_Target(g_ed.selection);
	switch (kind) {
		case ED_SEL_EFFECT:
			c.table = XWA_EFFECT_KEYS_EFFECT;
			break;
		case ED_SEL_VARIANT:
			/* a variant of a layer of variants: an effect's own variants show with their effect */
			c.table = XWA_EFFECT_KEYS_VARIANT;
			c.where = XWA_EFFECT_WHERE_LAYER_VARIANT;
			break;
		case ED_SEL_LAYER: {
			const int layer_kind = Ed_LayerKind(node);
			c.layer_kind = layer_kind;
			if (layer_kind == XWA_EFFECT_LAYER_VARIANTS) {
				c.table = XWA_EFFECT_KEYS_LAYER_VARIANTS;
				break;
			}
			if (layer_kind < 0) {
				ImGui::PushTextWrapPos(0.0f);
				ImGui::TextColored(
					ImGui::ColorConvertU32ToFloat4(EdW::COLOR_WARNING),
					"The layer has no kind. It needs a six-way flipbook, a volume, a sprite, a flash, "
					"a shockwave, particles or a ribbon.");
				ImGui::PopTextWrapPos();
				return;
			}
			c.table = XWA_EFFECT_KEYS_LAYER;
			c.where = 1u << layer_kind;
			if (layer_kind == XWA_EFFECT_LAYER_FLASH || layer_kind == XWA_EFFECT_LAYER_SHOCKWAVE ||
				layer_kind == XWA_EFFECT_LAYER_RIBBON) {
				const AeronConfigNode* own = AeronConfigNode_MapGet(node, Ed_KindLabel(layer_kind));
				if (AeronConfigNode_Type(own) == AERON_CONFIG_MAP)
					c.kind_map = own;
				snprintf(c.target.kind_key, sizeof c.target.kind_key, "%s", Ed_KindLabel(layer_kind));
			}
			break;
		}
		case ED_SEL_DYING_ENTRY:
			c.table = XWA_EFFECT_KEYS_DYING_ENTRY;
			break;
		case ED_SEL_EMITTER:
			c.table = XWA_EFFECT_KEYS_EMITTER;
			break;
		case ED_SEL_LIGHT:
			c.table = XWA_EFFECT_KEYS_LIGHT;
			break;
		default:
			return;
	}
	Inspector_Sections(c);
	if (kind == ED_SEL_LAYER && c.layer_kind == XWA_EFFECT_LAYER_VOLUME)
		Inspector_Fallback(c, node);
	if (kind == ED_SEL_LAYER && c.layer_kind == XWA_EFFECT_LAYER_PARTICLES)
		Inspector_LayerEmitter(c, node);
	if (kind == ED_SEL_EFFECT)
		Inspector_ShownVariant(c, node);
}
