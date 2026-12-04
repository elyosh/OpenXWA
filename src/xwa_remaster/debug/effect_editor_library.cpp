/*
 * The effect editor's library, on the left: the effects, the emitters and the lights of both files, each
 * marked stock, mod, or mod replacing stock, with a search, and new, duplicate, rename, delete and Edit in
 * mod. Its Rules tab lists every rule instead, marked mod when the mod has a rule for it, and its only action
 * is Back to stock. Built only with the debug UI.
 */

#include "xwa_remaster/debug/effect_editor_internal.h"

#include "xwa_remaster/debug/effect_editor_assets.h"
#include "xwa_remaster/debug/widgets.h"

#include <algorithm>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

struct Entry {
	const char* name;
	bool in_mod, in_stock;
};

enum NameAction { NAME_NEW = 0, NAME_RENAME };

/* the popup that asks for a name */
struct NamePopup {
	bool open;
	NameAction action;
	XwaEffectDocSection section;
	char from[XWA_EFFECT_NAME_MAX];
	char name[XWA_EFFECT_NAME_MAX];
};

NamePopup s_popup;

const char* const TAB_LABELS[XWA_EFFECT_DOC_SECTION_COUNT] = { "Effects", "Emitters", "Lights", "Rules" };

std::vector<Entry> Library_Entries(XwaEffectDocSection section) {
	std::vector<Entry> entries;
	const AeronConfigNode* mod = XwaEffectDoc_ModSection(section, 0);
	const AeronConfigNode* stock = XwaEffectDoc_StockSection(section);
	for (size_t i = 0; i < AeronConfigNode_MapCount(mod); ++i) {
		const char* name = AeronConfigNode_MapKeyAt(mod, i);
		entries.push_back({ name, true, AeronConfigNode_MapGet(stock, name) != nullptr });
	}
	for (size_t i = 0; i < AeronConfigNode_MapCount(stock); ++i) {
		const char* name = AeronConfigNode_MapKeyAt(stock, i);
		if (!AeronConfigNode_MapGet(mod, name))
			entries.push_back({ name, false, true });
	}
	std::sort(entries.begin(), entries.end(),
			  [](const Entry& a, const Entry& b) { return strcmp(a.name, b.name) < 0; });
	return entries;
}

/* What a new entry starts with. */
AeronConfigNode* Library_NewValue(XwaEffectDocSection section) {
	char yaml[256];
	if (section == XWA_EFFECT_DOC_EFFECTS) {
		/* one six-way layer of the first flipbook found, or none */
		if (XwaEffectAssets_Count(XWA_EFFECT_ASSET_SIXWAY) > 0)
			snprintf(yaml, sizeof yaml, "{layers: [{sixway: %s, size: {of: source, scale: 1.0}}]}",
					 XwaEffectAssets_Name(XWA_EFFECT_ASSET_SIXWAY, 0));
		else
			snprintf(yaml, sizeof yaml, "{layers: []}");
		return XwaEffectDoc_Parse(yaml);
	}
	if (section == XWA_EFFECT_DOC_LIGHTS)
		return XwaEffectDoc_Parse("{color: [1.0, 0.8, 0.5], power_w: 1000.0}");
	/* an emitter: a burst of the first flipbook found, or of the look of the first stock emitter that has one
	 */
	AeronConfigNode* emitter = XwaEffectDoc_Parse(
		"{burst: 20, lifetime_ms: 1000.0, speed_m_per_s: 20.0, size_m: 2.0, opacity: {start: 1.0, "
		"end: 0.0}}");
	AeronConfigNode* look = nullptr;
	if (XwaEffectAssets_Count(XWA_EFFECT_ASSET_SIXWAY) > 0) {
		snprintf(yaml, sizeof yaml, "{sixway: %s}", XwaEffectAssets_Name(XWA_EFFECT_ASSET_SIXWAY, 0));
		look = XwaEffectDoc_Parse(yaml);
	} else if (XwaEffectAssets_Count(XWA_EFFECT_ASSET_FLAT) > 0) {
		snprintf(yaml, sizeof yaml, "{sprite: %s}", XwaEffectAssets_Name(XWA_EFFECT_ASSET_FLAT, 0));
		look = XwaEffectDoc_Parse(yaml);
	} else {
		const AeronConfigNode* stock = XwaEffectDoc_StockSection(XWA_EFFECT_DOC_EMITTERS);
		for (size_t i = 0; !look && i < AeronConfigNode_MapCount(stock); ++i) {
			const AeronConfigNode* found =
				AeronConfigNode_MapGet(AeronConfigNode_MapValueAt(stock, i), "look");
			if (AeronConfigNode_Type(found) == AERON_CONFIG_MAP)
				look = AeronConfigNode_Copy(found);
		}
	}
	if (look && (!emitter || !AeronConfigNode_MapInsertAt(emitter, 0, "look", look)))
		AeronConfigNode_Free(look);
	return emitter;
}

void Library_OpenNamePopup(NameAction action, XwaEffectDocSection section, const char* from) {
	s_popup.open = true;
	s_popup.action = action;
	s_popup.section = section;
	snprintf(s_popup.from, sizeof s_popup.from, "%s", from ? from : "");
	if (action == NAME_NEW) {
		static const char* const bases[XWA_EFFECT_DOC_SECTION_COUNT] = { "new_effect", "new_emitter",
																		 "new_light" };
		XwaEffectDoc_FreeName(section, bases[section], s_popup.name, sizeof s_popup.name);
	} else {
		snprintf(s_popup.name, sizeof s_popup.name, "%s", from);
	}
}

void Library_NamePopup(void) {
	if (s_popup.open) {
		ImGui::OpenPopup("Name");
		s_popup.open = false;
	}
	if (!ImGui::BeginPopupModal("Name", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		return;
	static const char* const singular[XWA_EFFECT_DOC_SECTION_COUNT] = { "effect", "emitter", "light" };
	if (s_popup.action == NAME_NEW)
		ImGui::Text("Name of the new %s:", singular[s_popup.section]);
	else
		ImGui::Text("Rename the %s %s to:", singular[s_popup.section], s_popup.from);
	if (ImGui::IsWindowAppearing())
		ImGui::SetKeyboardFocusHere();
	ImGui::SetNextItemWidth(280.0f);
	const bool entered =
		ImGui::InputText("##name", s_popup.name, sizeof s_popup.name, ImGuiInputTextFlags_EnterReturnsTrue);
	const bool valid = XwaEffectDoc_ValidName(s_popup.name);
	const bool same = s_popup.action == NAME_RENAME && strcmp(s_popup.name, s_popup.from) == 0;
	const bool taken =
		!same && AeronConfigNode_MapGet(XwaEffectDoc_ModSection(s_popup.section, 0), s_popup.name);
	static const char* const taken_texts[XWA_EFFECT_DOC_SECTION_COUNT] = {
		"The mod already has an effect with that name.", "The mod already has an emitter with that name.",
		"The mod already has a light with that name."
	};
	const char* problem = !valid  ? "Use only lower-case letters, digits and '_'."
						  : taken ? taken_texts[s_popup.section]
								  : nullptr;
	if (problem)
		ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(EdW::COLOR_WARNING), "%s", problem);
	else if (s_popup.action == NAME_NEW &&
			 AeronConfigNode_MapGet(XwaEffectDoc_StockSection(s_popup.section), s_popup.name))
		ImGui::TextDisabled("It will replace the stock %s with that name.", singular[s_popup.section]);
	else if (s_popup.action == NAME_RENAME)
		ImGui::TextDisabled("Uses of the old name in the mod change too.");
	const bool ok = !problem && !same;
	ImGui::BeginDisabled(!ok);
	if (ImGui::Button(s_popup.action == NAME_NEW ? "Make" : "Rename") || (entered && ok)) {
		const XwaEffectDocSection section = s_popup.section;
		std::string name = s_popup.name, from = s_popup.from;
		const NameAction action = s_popup.action;
		Ed_Queue([section, name, from, action] {
			if (action == NAME_NEW) {
				AeronConfigNode* value = Library_NewValue(section);
				if (XwaEffectDoc_AddEntry(section, name.c_str(), value))
					Ed_OpenEntry(section, name.c_str());
				else
					AeronConfigNode_Free(value);
			} else if (XwaEffectDoc_Rename(section, from.c_str(), name.c_str())) {
				Ed_OpenEntry(section, name.c_str());
			}
		});
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
		ImGui::CloseCurrentPopup();
	ImGui::EndPopup();
}

/* The actions on one entry, in its context menu and in the buttons under the list. */
void Library_Actions(XwaEffectDocSection section, const Entry& entry, bool menu) {
	const std::string name = entry.name;
	/* the buttons wrap to the panel's width */
	const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
	bool first = true;
	auto action = [&](const char* label, const char* tooltip, bool enabled) {
		bool chosen;
		if (menu) {
			chosen = ImGui::MenuItem(label, nullptr, false, enabled);
		} else {
			const ImGuiStyle& style = ImGui::GetStyle();
			const float width = ImGui::CalcTextSize(label).x + style.FramePadding.x * 2.0f;
			if (!first && ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= right)
				ImGui::SameLine();
			first = false;
			ImGui::BeginDisabled(!enabled);
			chosen = ImGui::Button(label);
			ImGui::EndDisabled();
		}
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
			ImGui::SetTooltip("%s", tooltip);
		return chosen && enabled;
	};
	if (action("Duplicate", "Copies it into the mod under a new name (Ctrl+D).", true)) {
		char copy[XWA_EFFECT_NAME_MAX];
		XwaEffectDoc_FreeName(section, entry.name, copy, sizeof copy);
		const std::string made = copy;
		const bool stock = !entry.in_mod;
		Ed_Queue([section, name, made, stock] {
			if (XwaEffectDoc_Duplicate(section, stock, name.c_str(), made.c_str()))
				Ed_OpenEntry(section, made.c_str());
		});
	}
	if (action("Rename", "Renames it and updates every use of the name in the mod.", entry.in_mod))
		Library_OpenNamePopup(NAME_RENAME, section, entry.name);
	const char* remove = entry.in_mod && entry.in_stock ? "Back to stock" : "Delete";
	if (action(remove,
			   entry.in_stock ? "Removes the mod's copy, so the stock one is used again."
							  : "Removes it from the mod (Delete).",
			   entry.in_mod))
		Ed_Queue([section, name] {
			if (XwaEffectDoc_Delete(section, name.c_str()))
				Ed_OpenEntry(section, name.c_str());
		});
	if (action("Edit in mod", "Copies it into the mod under the same name, so you can change it.",
			   !entry.in_mod))
		Ed_Queue([section, name] {
			if (XwaEffectDoc_EditInMod(section, name.c_str()))
				Ed_OpenEntry(section, name.c_str());
		});
}

/* The Rules tab's list: every rule that the game reads, under its heading, and Back to stock for the selected
   one. Clicking a rule shows the mod's rule and the stock rule in the inspector. */
void Library_Rules(void) {
	static const char* const headings[] = { "Explosions", "Events", "Craft" };
	const AeronConfigNode* mod = XwaEffectDoc_ModSection(XWA_EFFECT_DOC_RULES, 0);
	XwaEffectDocSection selected_section;
	const char* selected_name = nullptr;
	const bool has_selected = EdPath_EntryOf(&g_ed.selection, &selected_section, &selected_name) &&
							  selected_section == XWA_EFFECT_DOC_RULES;
	const char* current = nullptr;
	const float buttons_h = ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y + 4.0f;
	if (ImGui::BeginChild("entries", ImVec2(0.0f, -buttons_h), ImGuiChildFlags_None)) {
		int shown = 0, group = -1;
		for (int i = 0; i < XwaEffects_RuleCount(); ++i) {
			const XwaEffectRuleInfo* rule = XwaEffects_Rule(i);
			if (rule->group == XWA_EFFECT_RULES_UNLISTED ||
				(g_ed.search[0] && !strstr(rule->name, g_ed.search)))
				continue;
			if (rule->group != group) {
				group = rule->group;
				ImGui::SeparatorText(headings[group]);
			}
			++shown;
			const bool in_mod = AeronConfigNode_MapGet(mod, rule->name) != nullptr;
			const bool is_selected = has_selected && strcmp(selected_name, rule->name) == 0;
			if (is_selected)
				current = rule->name;
			ImGui::PushID(rule->name);
			const ImVec2 start = ImGui::GetCursorScreenPos();
			const float right = start.x + ImGui::GetContentRegionAvail().x;
			if (ImGui::Selectable("##rule", is_selected, ImGuiSelectableFlags_AllowOverlap,
								  ImVec2(0.0f, ImGui::GetTextLineHeight())))
				Ed_OpenEntry(XWA_EFFECT_DOC_RULES, rule->name);
			EdW::HelpTooltip(rule->help);
			if (in_mod && ImGui::BeginPopupContextItem("rule_menu")) {
				if (ImGui::MenuItem("Back to stock")) {
					const std::string name = rule->name;
					Ed_Queue([name] {
						if (XwaEffectDoc_Delete(XWA_EFFECT_DOC_RULES, name.c_str()))
							Ed_OpenEntry(XWA_EFFECT_DOC_RULES, name.c_str());
					});
				}
				ImGui::EndPopup();
			}
			ImDrawList* list = ImGui::GetWindowDrawList();
			const float line = ImGui::GetTextLineHeight();
			if (in_mod)
				list->AddCircleFilled(ImVec2(start.x + line * 0.5f, start.y + line * 0.5f), line * 0.18f,
									  EdW::COLOR_MOD);
			const float x = start.x + line + 4.0f;
			list->AddText(ImVec2(x, start.y), ImGui::GetColorU32(ImGuiCol_Text), rule->name);
			const char* tag = in_mod ? "mod" : "stock";
			const float tag_w = ImGui::CalcTextSize(tag).x;
			if (right - tag_w > x + ImGui::CalcTextSize(rule->name).x + 8.0f)
				list->AddText(ImVec2(right - tag_w, start.y), in_mod ? EdW::COLOR_MOD : EdW::COLOR_STOCK,
							  tag);
			ImGui::PopID();
		}
		if (!shown)
			ImGui::TextDisabled("Nothing matches.");
	}
	ImGui::EndChild();

	ImGui::Separator();
	const bool in_mod = current && AeronConfigNode_MapGet(mod, current);
	ImGui::BeginDisabled(!in_mod);
	if (ImGui::Button("Back to stock") && in_mod) {
		const std::string name = current;
		Ed_Queue([name] {
			if (XwaEffectDoc_Delete(XWA_EFFECT_DOC_RULES, name.c_str()))
				Ed_OpenEntry(XWA_EFFECT_DOC_RULES, name.c_str());
		});
	}
	ImGui::EndDisabled();
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
		ImGui::SetTooltip("Removes the mod's rule, so the stock rule gives every effect again (Delete).");
}

} /* namespace */

void EdLibrary_Draw(void) {
	if (g_ed.library_folded) {
		if (EdW::IconButton("##unfold", EdW::ICON_FOLD_RIGHT, "Shows the library"))
			g_ed.library_folded = false, g_ed.respawn = true;
		return;
	}
	/* the tabs shrink rather than scroll, so that all of them show in a narrow library */
	if (ImGui::BeginTabBar("sections", ImGuiTabBarFlags_FittingPolicyShrink)) {
		/* the tab follows the selection, as when an emitter is opened from its layer; ImGui shows a tab that
		   it's asked to select from the next frame */
		static int shown = -1;
		const int request = shown != g_ed.library_tab ? g_ed.library_tab : -1;
		int active = -1;
		for (int s = 0; s < XWA_EFFECT_DOC_SECTION_COUNT; ++s)
			if (ImGui::BeginTabItem(TAB_LABELS[s], nullptr,
									s == request ? ImGuiTabItemFlags_SetSelected : 0)) {
				active = s;
				ImGui::EndTabItem();
			}
		if (request < 0 && active >= 0)
			g_ed.library_tab = active;
		shown = active;
		if (ImGui::TabItemButton("\xC2\xAB", ImGuiTabItemFlags_Trailing))
			g_ed.library_folded = true, g_ed.respawn = true;
		ImGui::SetItemTooltip("Hides the library");
		ImGui::EndTabBar();
	}
	const XwaEffectDocSection section = (XwaEffectDocSection)g_ed.library_tab;
	if (section == XWA_EFFECT_DOC_RULES) {
		ImGui::SetNextItemWidth(-FLT_MIN);
		ImGui::InputTextWithHint("##search", "Search", g_ed.search, sizeof g_ed.search);
		Library_Rules();
		return;
	}

	ImGui::SetNextItemWidth(-ImGui::GetFrameHeight() - ImGui::GetStyle().ItemSpacing.x);
	ImGui::InputTextWithHint("##search", "Search", g_ed.search, sizeof g_ed.search);
	ImGui::SameLine();
	static const char* const new_tooltips[XWA_EFFECT_DOC_SECTION_COUNT] = { "New effect", "New emitter",
																			"New light" };
	if (EdW::IconButton("##new", EdW::ICON_PLUS, new_tooltips[section]))
		Library_OpenNamePopup(NAME_NEW, section, nullptr);

	const std::vector<Entry> entries = Library_Entries(section);
	XwaEffectDocSection selected_section;
	const char* selected_name = nullptr;
	const bool has_selected =
		EdPath_EntryOf(&g_ed.selection, &selected_section, &selected_name) && selected_section == section;
	const Entry* current = nullptr;
	/* room for two rows of buttons */
	const float buttons_h =
		ImGui::GetFrameHeightWithSpacing() * 2.0f + ImGui::GetStyle().ItemSpacing.y + 4.0f;
	if (ImGui::BeginChild("entries", ImVec2(0.0f, -buttons_h), ImGuiChildFlags_None)) {
		int shown = 0;
		for (const Entry& entry : entries) {
			if (g_ed.search[0] && !strstr(entry.name, g_ed.search))
				continue;
			++shown;
			const bool is_selected = has_selected && strcmp(selected_name, entry.name) == 0;
			if (is_selected)
				current = &entry;
			ImGui::PushID(entry.name);
			const ImVec2 start = ImGui::GetCursorScreenPos();
			const float right = start.x + ImGui::GetContentRegionAvail().x;
			if (ImGui::Selectable("##entry", is_selected, ImGuiSelectableFlags_AllowOverlap,
								  ImVec2(0.0f, ImGui::GetTextLineHeight())))
				Ed_OpenEntry(section, entry.name);
			if (ImGui::BeginPopupContextItem("entry_menu")) {
				Library_Actions(section, entry, true);
				ImGui::EndPopup();
			}
			ImDrawList* list = ImGui::GetWindowDrawList();
			const float line = ImGui::GetTextLineHeight();
			float x = start.x;
			if (!entry.in_mod) {
				EdW::DrawIcon(list, ImVec2(x + line * 0.5f, start.y + line * 0.5f), line * 0.75f,
							  EdW::ICON_LOCK, EdW::COLOR_STOCK);
			} else {
				list->AddCircleFilled(ImVec2(x + line * 0.5f, start.y + line * 0.5f), line * 0.18f,
									  entry.in_stock ? EdW::COLOR_ACCENT : EdW::COLOR_MOD);
			}
			x += line + 4.0f;
			list->AddText(ImVec2(x, start.y),
						  ImGui::GetColorU32(entry.in_mod ? ImGuiCol_Text : ImGuiCol_TextDisabled),
						  entry.name);
			const char* tag = entry.in_mod ? (entry.in_stock ? "replaces stock" : "mod") : "stock";
			const float tag_w = ImGui::CalcTextSize(tag).x;
			if (right - tag_w > x + ImGui::CalcTextSize(entry.name).x + 8.0f)
				list->AddText(ImVec2(right - tag_w, start.y),
							  entry.in_mod ? (entry.in_stock ? EdW::COLOR_ACCENT : EdW::COLOR_MOD)
										   : EdW::COLOR_STOCK,
							  tag);
			ImGui::PopID();
		}
		if (!shown)
			ImGui::TextDisabled(entries.empty() ? "None yet." : "Nothing matches.");
	}
	ImGui::EndChild();

	ImGui::Separator();
	if (current)
		Library_Actions(section, *current, false);
	Library_NamePopup();
}
