/*
 * The rows under a setting whose value is a list (effect_editor_inspector.h): a curve's points, a ramp's
 * stops, a colour's channels when one is a random range, and a look's choices. Each item has a row of its
 * own, with a button that removes it while the list keeps another; a last row adds one. A change of an item
 * writes through the map's target: in a particles layer, the list starts as a copy of the emitter's.
 */

#include "xwa_remaster/debug/effect_editor_inspector.h"

#include "xwa_remaster/debug/effect_editor_assets.h"

#include <cfloat>
#include <cstdio>
#include <string>
#include <vector>

namespace {

/* Starts an item's row, one indent under its setting's row. While the list is the emitter's, its label is
   greyed out. */
void Item_Begin(const EdMap& m, int index, const char* label, const char* help) {
	ImGui::PushID(index);
	EdW::PropRow(label, help, m.place.inherited ? EdW::LABEL_DEFAULT : EdW::LABEL_SET, m.indent + 1);
	ImGui::BeginDisabled(m.target.read_only);
}

/* Ends an item's row. It draws the button that removes the item, with `remove_tooltip`, unless the item is
   the only one. When the list isn't the emitter's, it also shows the problems about `item` and what's in
   it. */
void Item_End(const EdMap& m, const char* name, int index, int count, const char* remove_tooltip,
			  const AeronConfigNode* item) {
	ImGui::EndDisabled();
	if (!m.target.read_only && remove_tooltip && count > 1) {
		EdW::PropButtons();
		ImGui::Dummy(ImVec2(ImGui::GetFrameHeight(), ImGui::GetFrameHeight()));
		ImGui::SameLine();
		if (EdW::IconButton("##remove", EdW::ICON_CROSS, remove_tooltip))
			Ed_Change(m.target, name, { EdChange::REMOVE, index, -1 });
	}
	if (item && !m.place.inherited)
		EdRow_Problems(item, true, m.indent + 1);
	ImGui::PopID();
}

/* The last row, with a button that adds an item, while the list has fewer than `max`. Returns whether the
   button was clicked. */
bool Item_AddButton(const EdMap& m, const char* label, int count, int max) {
	if (m.target.read_only || count >= max)
		return false;
	EdW::PropRow("", nullptr, EdW::LABEL_SET, m.indent + 1);
	return ImGui::SmallButton(label);
}

/* A curve's points: a lens flare's [[ms, strength]], or a light's [[ms, [r, g, b], power_w]]. */
void List_Curve(const EdMap& m, const XwaEffectKeyInfo* key, const AeronConfigNode* list) {
	const bool light = key->type == XWA_EFFECT_VALUE_CURVE_LIGHT;
	const char* name = key->name;
	const int count = (int)AeronConfigNode_SequenceCount(list);
	for (int i = 0; i < count; ++i) {
		const AeronConfigNode* point = AeronConfigNode_SequenceGet(list, (size_t)i);
		char label[32];
		snprintf(label, sizeof label, "Point %d", i + 1);
		Item_Begin(m, i, label, light ? "Time, colour and power in watts" : "Time and flare strength");
		float ms = 0.0f;
		EdNode_Number(AeronConfigNode_SequenceGet(point, 0), &ms);
		const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
		const float width = (ImGui::GetContentRegionAvail().x - spacing * 2.0f) / 3.0f;
		if (EdW::Number("##ms", &ms, 5.0f, 0.0f, FLT_MAX, "ms", 0, width))
			Ed_Change(m.target, name, { EdChange::SET, i, 0 },
					  [ms] { return XwaEffectDoc_NewNumber(ms, 0); });
		ImGui::SameLine(0.0f, spacing);
		if (light) {
			float rgb[3] = { 1.0f, 1.0f, 1.0f }, watts = 0.0f;
			EdNode_Vector(AeronConfigNode_SequenceGet(point, 1), rgb);
			EdNode_Number(AeronConfigNode_SequenceGet(point, 2), &watts);
			if (ImGui::ColorEdit3("##rgb", rgb,
								  ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_Float |
									  ImGuiColorEditFlags_HDR)) {
				const float r = rgb[0], g = rgb[1], b = rgb[2];
				Ed_Change(m.target, name, { EdChange::SET, i, 1 }, [r, g, b] {
					const float v[3] = { r, g, b };
					return XwaEffectDoc_NewVector(v);
				});
			}
			ImGui::SameLine(0.0f, spacing);
			if (EdW::Number("##watts", &watts, 10.0f, 0.0f, FLT_MAX, "W", 0, -FLT_MIN))
				Ed_Change(m.target, name, { EdChange::SET, i, 2 },
						  [watts] { return XwaEffectDoc_NewNumber(watts, 0); });
		} else {
			float strength = 0.0f;
			EdNode_Number(AeronConfigNode_SequenceGet(point, 1), &strength);
			if (EdW::Number("##strength", &strength, 0.01f, 0.0f, FLT_MAX, nullptr, 2, -FLT_MIN))
				Ed_Change(m.target, name, { EdChange::SET, i, 1 },
						  [strength] { return XwaEffectDoc_NewNumber(strength, 0); });
		}
		Item_End(m, name, i, count, "Removes the point", point);
	}
	if (Item_AddButton(m, "+ point", count, XWA_EFFECT_CURVE_MAX)) {
		/* 100 ms after the last point */
		float last = 0.0f;
		EdNode_Number(AeronConfigNode_SequenceGet(AeronConfigNode_SequenceGet(list, (size_t)count - 1), 0),
					  &last);
		const float ms = count ? last + 100.0f : 0.0f;
		Ed_Change(m.target, name, { EdChange::INSERT, count, -1 }, [ms, light] {
			char yaml[96];
			snprintf(yaml, sizeof yaml, light ? "[%.6g, [1.0, 0.8, 0.5], 0.0]" : "[%.6g, 0.0]", ms);
			return XwaEffectDoc_Parse(yaml);
		});
	}
}

/* A fire ramp's stops: [[place, [r, g, b]], ...], places from 0 to 1. */
void List_Ramp(const EdMap& m, const XwaEffectKeyInfo* key, const AeronConfigNode* list) {
	const char* name = key->name;
	const int count = (int)AeronConfigNode_SequenceCount(list);
	for (int i = 0; i < count; ++i) {
		const AeronConfigNode* stop = AeronConfigNode_SequenceGet(list, (size_t)i);
		char label[32];
		snprintf(label, sizeof label, "Stop %d", i + 1);
		Item_Begin(m, i, label,
				   "Position from 0, the darkest fire, to 1, the brightest, and the colour there");
		float place = 0.0f, rgb[3] = { 1.0f, 1.0f, 1.0f };
		EdNode_Number(AeronConfigNode_SequenceGet(stop, 0), &place);
		EdNode_Vector(AeronConfigNode_SequenceGet(stop, 1), rgb);
		if (EdW::Number("##place", &place, 0.01f, 0.0f, 1.0f, nullptr, 2,
						ImGui::GetContentRegionAvail().x * 0.35f))
			Ed_Change(m.target, name, { EdChange::SET, i, 0 },
					  [place] { return XwaEffectDoc_NewNumber(place, 0); });
		ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
		if (EdW::Color("##rgb", rgb)) {
			const float r = rgb[0], g = rgb[1], b = rgb[2];
			Ed_Change(m.target, name, { EdChange::SET, i, 1 }, [r, g, b] {
				const float v[3] = { r, g, b };
				return XwaEffectDoc_NewVector(v);
			});
		}
		Item_End(m, name, i, count, "Removes the stop", stop);
	}
	if (Item_AddButton(m, "+ stop", count, XWA_EFFECT_RAMP_MAX))
		Ed_Change(m.target, name, { EdChange::INSERT, count, -1 }, [count] {
			return XwaEffectDoc_Parse(count ? "[1.0, [1.0, 1.0, 1.0]]" : "[0.0, [1.0, 0.3, 0.1]]");
		});
}

/* A colour's channels, when one of them is a random range: each one a number or a range. */
void List_Channels(const EdMap& m, const XwaEffectKeyInfo* key, const AeronConfigNode* list) {
	static const char* const channels[3] = { "Red", "Green", "Blue" };
	for (int i = 0; i < 3; ++i) {
		Item_Begin(m, i, channels[i], "One value, or a random range");
		float low = 0.0f, high = 0.0f;
		const AeronConfigNode* channel = AeronConfigNode_SequenceGet(list, (size_t)i);
		const bool pair = EdNode_Pair(channel, &low, &high);
		if (!pair)
			EdNode_Number(channel, &low);
		if (pair ? EdW::Range("##channel", &low, &high, 0.01f, 0.0f, FLT_MAX, nullptr, 2)
				 : EdW::Number("##channel", &low, 0.01f, 0.0f, FLT_MAX, nullptr, 2))
			Ed_Change(m.target, key->name, { EdChange::SET, i, -1 }, [low, high, pair] {
				return pair ? EdNode_NewRange(low, high, false) : XwaEffectDoc_NewNumber(low, 0);
			});
		Item_End(m, key->name, i, 3, nullptr, nullptr);
	}
}

/* Returns the names that a look's choice can take. A look's choices are all six-way flipbooks, or all flat
   flipbooks and image groups, so the list has only the flipbooks of the look's kind, which its first choice
   gives. */
std::vector<std::string> Choice_Names(const EdMap& m, const XwaEffectKeyInfo* key) {
	XwaEffectAssetKind kind;
	if (m.place.table == XWA_EFFECT_KEYS_LOOK && m.place.where == XWA_EFFECT_WHERE_SIXWAY_LOOK)
		kind = XWA_EFFECT_ASSET_SIXWAY_FLIPBOOK;
	else if (m.place.table == XWA_EFFECT_KEYS_LOOK && m.place.where == XWA_EFFECT_WHERE_FLAT_LOOK)
		kind = XWA_EFFECT_ASSET_FLAT_FLIPBOOK;
	else
		return EdValue_Names(key->names);
	std::vector<std::string> names;
	for (int i = 0; i < XwaEffectAssets_Count(kind); ++i)
		names.push_back(XwaEffectAssets_Name(kind, i));
	return names;
}

/* A look's choices of flipbooks or image groups. Each copy of the layer shows one of them. */
void List_Choices(const EdMap& m, const XwaEffectKeyInfo* key, const AeronConfigNode* list) {
	const char* name = key->name;
	const int count = (int)AeronConfigNode_SequenceCount(list);
	const std::vector<std::string> names = Choice_Names(m, key);
	for (int i = 0; i < count; ++i) {
		char label[24];
		snprintf(label, sizeof label, "Choice %d", i + 1);
		Item_Begin(m, i, label, "Each copy of the layer shows one of the choices.");
		const AeronConfigNode* item = AeronConfigNode_SequenceGet(list, (size_t)i);
		if (AeronConfigNode_Type(item) == AERON_CONFIG_INT) {
			int group = (int)AeronConfigNode_Int(item, 1);
			if (ImGui::DragInt("##group", &group, 0.2f, 1, 65535, "group %d", ImGuiSliderFlags_AlwaysClamp))
				Ed_Change(m.target, name, { EdChange::SET, i, -1 },
						  [group] { return XwaEffectDoc_NewNumber(group, 1); });
		} else {
			std::string picked;
			if (EdValue_NameCombo("##asset", key, EdNode_Word(item), names, nullptr, nullptr, &picked))
				Ed_Change(m.target, name, { EdChange::SET, i, -1 },
						  [picked] { return XwaEffectDoc_NewString(picked.c_str()); });
		}
		Item_End(m, name, i, count, "Removes the choice", nullptr);
	}
	if (Item_AddButton(m, "+ choice", count, XWA_EFFECT_LOOK_CHOICES)) {
		/* a copy of the last choice */
		const AeronConfigNode* last = AeronConfigNode_SequenceGet(list, (size_t)count - 1);
		Ed_Change(m.target, name, { EdChange::INSERT, count, -1 },
				  [last] { return AeronConfigNode_Copy(last); });
	}
}

} /* namespace */

bool EdList_Rows(const EdMap& m, const XwaEffectSetting& setting) {
	const XwaEffectKeyInfo* key = setting.key;
	const AeronConfigNode* value = setting.value;
	if (AeronConfigNode_Type(value) == AERON_CONFIG_SEQUENCE) {
		float rgb[3];
		if (key->type == XWA_EFFECT_VALUE_CURVE_STRENGTH || key->type == XWA_EFFECT_VALUE_CURVE_LIGHT)
			List_Curve(m, key, value);
		else if (key->type == XWA_EFFECT_VALUE_RAMP)
			List_Ramp(m, key, value);
		else if (key->type == XWA_EFFECT_VALUE_COLOR && !EdNode_Vector(value, rgb))
			List_Channels(m, key, value);
		else if (key->type == XWA_EFFECT_VALUE_ASSET)
			List_Choices(m, key, value);
		return true;
	}
	if (!key->choice_list || !value || m.target.read_only)
		return false;
	/* one choice can become a list; each copy of the layer shows one of its choices */
	EdW::PropRow("", nullptr, EdW::LABEL_SET, m.indent + 1);
	if (ImGui::SmallButton("+ choice")) {
		const AeronConfigNode* from = value;
		EdMap_Set(m, key->name, [from] {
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
	ImGui::SetItemTooltip("Gives each copy of the layer one of several flipbooks");
	return true;
}
