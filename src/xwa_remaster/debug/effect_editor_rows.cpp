/*
 * The inspector's rows (effect_editor_inspector.h). Every row is drawn the same way: its label, coloured by
 * the state of its setting; its value, with the form menu when the setting has two forms or more; its
 * buttons: the dice for a value that can be a random range, and reset for a changed setting; the problems
 * about its node; then the rows under it, for a map's settings or a list's items. A group of keys that
 * exclude each other has one row, whose value and rows under it are those of the key in use. Built only with
 * the debug UI.
 */

#include "xwa_remaster/debug/effect_editor_inspector.h"

#include "aeron/log.h"

#include <algorithm>
#include <string>
#include <vector>

/* ---- maps ---- */

EdTarget EdMap_ChildTarget(const EdMap& m, const XwaEffectKeyInfo* key,
						   AeronConfigNode* (*to_map)(const AeronConfigNode* old)) {
	return Ed_Child(m.target, key->name, AeronConfigNode_MapGet(m.place.kind_map, key->name) != nullptr,
					key->drop_when_empty != 0, to_map);
}

bool EdMap_Child(const EdMap& m, const XwaEffectKeyInfo* key, const AeronConfigNode* value, EdMap* out) {
	XwaEffectPlace place;
	if (!XwaEffectSettings_Child(&m.place, key, value, &place))
		return false;
	out->place = place;
	out->target = EdMap_ChildTarget(m, key);
	out->indent = m.indent + 1;
	return true;
}

void EdMap_Set(const EdMap& m, const char* key, std::function<AeronConfigNode*()> make) {
	const char* replaced[16];
	const int count = XwaEffectSettings_Replaced(&m.place, XwaEffectKeys_Find(m.place.table, key), replaced,
												 (int)(sizeof replaced / sizeof replaced[0]));
	Ed_Set(m.target, key, std::move(make), std::vector<std::string>(replaced, replaced + count));
}

/* ---- the frame of a row ---- */

void EdRow_Begin(const EdMap& m, const char* label, const char* help, EdW::LabelStyle style) {
	EdW::PropRow(label, help, style, m.indent);
	ImGui::BeginDisabled(m.target.read_only);
}

EdRowClick EdRow_End(const EdMap& m, const EdDice& dice, const char* reset_tooltip) {
	ImGui::EndDisabled();
	if (m.target.read_only || (!dice.shown && !reset_tooltip))
		return ED_ROW_NONE;
	EdRowClick click = ED_ROW_NONE;
	EdW::PropButtons();
	if (dice.shown) {
		if (EdW::IconButton("##dice", EdW::ICON_DICE, dice.tooltip, dice.on))
			click = ED_ROW_DICE;
	} else {
		ImGui::Dummy(ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()));
	}
	if (reset_tooltip) {
		ImGui::SameLine();
		if (EdW::IconButton("##reset", EdW::ICON_RESET, reset_tooltip))
			click = ED_ROW_RESET;
	}
	return click;
}

void EdRow_Problems(const AeronConfigNode* node, bool inside, int indent) {
	if (!node)
		return;
	for (int i = 0; i < XwaEffectDoc_ProblemCount(); ++i) {
		const AeronConfigNode* at = nullptr;
		const char* message = XwaEffectDoc_Problem(i, &at);
		if (at && (at == node || (inside && XwaEffectDoc_NodeIsIn(at, node))))
			EdW::PropNote(message, EdW::COLOR_WARNING, indent);
	}
}

namespace {

/* Logs a key that the inspector would show but that has no label in the key table, once for each key, so that
   a new key isn't left out of the editor without anyone noticing. */
void Report_MissingLabel(const XwaEffectKeyInfo* key) {
	static std::vector<const XwaEffectKeyInfo*> reported;
	if (std::find(reported.begin(), reported.end(), key) != reported.end())
		return;
	reported.push_back(key);
	Aeron_LogError("xwa.effects", "%s has no label in the key table, so the effect editor doesn't show it",
				   key->name);
}

/* The colour of a row's label: changed, changed for this layer only, needed, or not changed. */
EdW::LabelStyle Row_Style(const EdMap& m, const XwaEffectSetting& setting) {
	if (setting.changed)
		return EdMap_LayerChanges(m) ? EdW::LABEL_OVERRIDE : EdW::LABEL_SET;
	return !setting.value && setting.unset == XWA_EFFECT_SETTING_NEEDED ? EdW::LABEL_NEEDED
																		: EdW::LABEL_DEFAULT;
}

/* The reset button's tooltip: what the setting goes back to. */
std::string Reset_Tooltip(const EdMap& m, const char* text) {
	if (m.place.inherited)
		return "Use the emitter's value";
	if (!text[0])
		return "Reset to the default";
	return std::string("Reset to the default: ") + text;
}

void Rows_Under(const EdMap& m, const XwaEffectSetting& setting);

/* The form menu of a group of keys that exclude each other: what the game does without any of them, then a
   form for each key. Picking a key writes it, which removes the others; a key that the map already has keeps
   its value, as in a map that has two keys of the group. */
void Group_Menu(const EdMap& m, const XwaEffectKeyGroup* group, const XwaEffectKeyInfo* key,
				const std::vector<std::string>& keys) {
	XwaEffectForm forms[XWA_EFFECT_FORM_MAX];
	int current = 0;
	const int count = XwaEffectSettings_GroupForms(&m.place, group, forms, &current);
	const char* labels[XWA_EFFECT_FORM_MAX];
	for (int i = 0; i < count; ++i)
		labels[i] = forms[i].label;
	/* the button names the form when the row has no value: none, or a map with its rows under it */
	const bool show_label = !key || key->type == XWA_EFFECT_VALUE_MAP;
	const int form = EdW::FormMenu("##form", labels, count, current, show_label, !key);
	if (form == 0) {
		Ed_Remove(m.target, keys);
	} else if (form > 0) {
		const XwaEffectKeyInfo* picked = XwaEffectKeys_Find(m.place.table, forms[form].key);
		const AeronConfigNode* had = picked ? XwaEffectSettings_Own(&m.place, picked->name) : nullptr;
		if (picked)
			EdMap_Set(m, picked->name,
					  [picked, had] { return had ? AeronConfigNode_Copy(had) : EdValue_New(picked); });
	}
	if (key)
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
}

/* A row for a setting of `m`, or for a group of keys that exclude each other, such as a layer's offset along
   an axis or by x, y, z, and the rows under it. A group's row has the group's label, help and form menu; its
   value, its problems and the rows under it are those of the key in use. */
void Row_Setting(const EdMap& m, const XwaEffectKeyInfo* table_key, const XwaEffectKeyGroup* group) {
	if (!group) {
		if (!table_key)
			return;
		if (!table_key->label) {
			Report_MissingLabel(table_key);
			return;
		}
		if (table_key->type == XWA_EFFECT_VALUE_LIGHT &&
			table_key->sub_table == XWA_EFFECT_KEYS_EFFECT_LIGHT) {
			EdLight_Row(m, table_key);
			return;
		}
	}
	XwaEffectSetting setting = {};
	const XwaEffectKeyInfo* in_use = group ? XwaEffectSettings_GroupKey(&m.place, group) : table_key;
	if (in_use)
		XwaEffectSettings_Get(&m.place, in_use, &setting);
	/* for a start or an end, a copy with its parent's unit and limits */
	const XwaEffectKeyInfo* key = setting.key;
	std::vector<std::string> keys;
	for (const XwaEffectKeyForm* f = group ? group->forms : nullptr; f && f->key; ++f)
		keys.push_back(f->key);
	if (!group)
		keys.push_back(key->name);

	ImGui::PushID(group ? group->label : key->name);
	EdRow_Begin(m, group ? group->label : key->label, group ? group->help : key->help, Row_Style(m, setting));
	EdDice dice = {};
	if (group && !m.target.read_only)
		Group_Menu(m, group, key, keys);
	if (key)
		dice = EdValue_Draw(m, setting, !group);
	else if (m.target.read_only) {
		ImGui::AlignTextToFramePadding();
		ImGui::TextDisabled("%s", group->unset_text);
	}
	/* a layer's kind can't be removed, nor can a needed setting unless the emitter has it */
	const bool reset = group ? setting.changed != 0
							 : setting.changed && !key->layer_kind &&
								   (setting.unset != XWA_EFFECT_SETTING_NEEDED || m.place.inherited);
	const std::string tooltip = Reset_Tooltip(m, group ? group->unset_text : setting.text);
	const EdRowClick click = EdRow_End(m, dice, reset ? tooltip.c_str() : nullptr);
	if (click == ED_ROW_DICE)
		EdValue_ToggleRange(m, setting);
	else if (click == ED_ROW_RESET)
		Ed_Remove(m.target, keys);

	/* the problems of a map show under the rows of its settings; a curve's and a ramp's under their points */
	for (const std::string& name : keys) {
		const AeronConfigNode* own = XwaEffectSettings_Own(&m.place, name.c_str());
		if (!group && !setting.changed)
			own = nullptr;
		const bool inside =
			AeronConfigNode_Type(own) != AERON_CONFIG_MAP &&
			(group || (key->type != XWA_EFFECT_VALUE_CURVE_STRENGTH &&
					   key->type != XWA_EFFECT_VALUE_CURVE_LIGHT && key->type != XWA_EFFECT_VALUE_RAMP));
		EdRow_Problems(own, inside, m.indent);
	}
	if (setting.value)
		Rows_Under(m, setting);
	ImGui::PopID();
}

/* The row of a length whose keys are directly in the map, as in an offset or a spread. Its label and its help
   come from the key table. The effect needs it, so it has no reset button. */
void Row_Length(const EdMap& m) {
	const XwaEffectKeyTable* table = XwaEffectKeys_TableInfo(m.place.table);
	XwaEffectSetting length;
	XwaEffectSettings_GetLength(&m.place, &length);
	ImGui::PushID("length");
	EdRow_Begin(m, table->length_label, table->length_help, Row_Style(m, length));
	const EdDice dice = EdValue_OwnLength(m, length);
	if (EdRow_End(m, dice, nullptr) == ED_ROW_DICE)
		EdValue_ToggleRange(m, length);
	ImGui::PopID();
}

/* Draws the rows under a setting: a list's items, or a row for each setting of its map, such as the settings
   of a spread. When the map comes from a particles layer's emitter, its rows show the emitter's values. */
void Rows_Under(const EdMap& m, const XwaEffectSetting& setting) {
	if (EdList_Rows(m, setting))
		return;
	EdMap child;
	if (!EdMap_Child(m, setting.key, setting.value, &child))
		return;
	XwaEffectRow rows[96];
	const int count = XwaEffectSettings_Rows(&child.place, -1, rows, (int)(sizeof rows / sizeof rows[0]));
	for (int i = 0; i < count; ++i)
		EdRow_Draw(child, rows[i]);
}

} /* namespace */

void EdRow_Draw(const EdMap& m, const XwaEffectRow& row) {
	switch (row.kind) {
		case XWA_EFFECT_ROW_LENGTH:
			Row_Length(m);
			break;
		case XWA_EFFECT_ROW_GROUP:
			Row_Setting(m, nullptr, row.group);
			break;
		default: {
			EdMap indented = m;
			indented.indent += row.indent;
			Row_Setting(indented, row.key, nullptr);
			break;
		}
	}
}
