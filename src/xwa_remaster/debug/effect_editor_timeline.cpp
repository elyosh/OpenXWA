/*
 * The effect editor's timeline, at the bottom: the preview's stage and controls, the effect's variants as
 * tabs, then a row for each layer and while_dying entry, which can be added, moved, duplicated and removed.
 * The layers' bars on a time axis come with the timeline's step (docs/effect_editor_plan.md, step 4). Built
 * only with the debug UI.
 */

#include "xwa_remaster/debug/effect_editor_internal.h"

#include "xwa_remaster/debug/effect_editor_assets.h"
#include "xwa_remaster/debug/widgets.h"
#include "xwa_remaster/effect_layers.h"
#include "xwa_runtime/runtime/test_craft.h"
#include "xwa_runtime/snapshot/snapshot.h"

#include "xwa/assets/object_type.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

/* a row being dragged to another place in its list */
struct RowPayload {
	EdPath list;
	int index;
};

/* The node of the open effect, and whether it's the stock one. */
const AeronConfigNode* Timeline_Effect(EdPath* path) {
	const bool in_mod =
		AeronConfigNode_MapGet(XwaEffectDoc_ModSection(XWA_EFFECT_DOC_EFFECTS, 0), g_ed.effect) != nullptr;
	EdPath_Entry(path, XWA_EFFECT_DOC_EFFECTS, g_ed.effect, !in_mod);
	return g_ed.effect[0] ? EdPath_Resolve(path) : nullptr;
}

/* A number of a map, for a row's summary. */
bool Timeline_Number(const AeronConfigNode* map, const char* key, float* out) {
	const AeronConfigNode* value = AeronConfigNode_MapGet(map, key);
	const AeronConfigNodeType type = AeronConfigNode_Type(value);
	if (type == AERON_CONFIG_SEQUENCE)
		value = AeronConfigNode_SequenceGet(value, 0);
	if (AeronConfigNode_Type(value) != AERON_CONFIG_INT && AeronConfigNode_Type(value) != AERON_CONFIG_FLOAT)
		return false;
	*out = (float)AeronConfigNode_Float(value, 0.0);
	return true;
}

/* What a layer shows, in a few words. */
void Timeline_Summary(const AeronConfigNode* layer, int kind, char* out, size_t size) {
	out[0] = '\0';
	const AeronConfigNode* kind_map = kind >= 0 && kind < XWA_EFFECT_LAYER_VARIANTS
										  ? AeronConfigNode_MapGet(layer, Ed_KindLabel(kind))
										  : nullptr;
	auto key = [&](const char* name) {
		const AeronConfigNode* value = AeronConfigNode_MapGet(layer, name);
		return value ? value : AeronConfigNode_MapGet(kind_map, name);
	};
	float number;
	switch (kind) {
		case XWA_EFFECT_LAYER_SIXWAY:
		case XWA_EFFECT_LAYER_VOLUME:
		case XWA_EFFECT_LAYER_PARTICLES:
			snprintf(out, size, "%s",
					 AeronConfigNode_String(
						 AeronConfigNode_MapGet(layer, kind == XWA_EFFECT_LAYER_SIXWAY   ? "sixway"
													   : kind == XWA_EFFECT_LAYER_VOLUME ? "volume"
																						 : "particles"),
						 "?"));
			break;
		case XWA_EFFECT_LAYER_SPRITE: {
			const AeronConfigNode* sprite = AeronConfigNode_MapGet(layer, "sprite");
			if (AeronConfigNode_Type(sprite) == AERON_CONFIG_INT)
				snprintf(out, size, "group %lld", (long long)AeronConfigNode_Int(sprite, 0));
			else
				snprintf(out, size, "%s", AeronConfigNode_String(sprite, "?"));
			break;
		}
		case XWA_EFFECT_LAYER_FLASH:
		case XWA_EFFECT_LAYER_SHOCKWAVE:
		case XWA_EFFECT_LAYER_RIBBON:
			if (AeronConfigNode_Type(key("image_group")) == AERON_CONFIG_INT)
				snprintf(out, size, "group %lld", (long long)AeronConfigNode_Int(key("image_group"), 0));
			else
				snprintf(out, size, "lens flare");
			break;
		case XWA_EFFECT_LAYER_VARIANTS:
			snprintf(out, size, "%zu variants",
					 AeronConfigNode_SequenceCount(AeronConfigNode_MapGet(layer, "variants")));
			break;
		default:
			snprintf(out, size, "no kind");
			break;
	}
	const size_t length = strlen(out);
	if (Timeline_Number(layer, "delay_ms", &number) && number > 0.0f && length < size)
		snprintf(out + length, size - length, "  +%g ms", number);
	if (AeronConfigNode_Type(AeronConfigNode_MapGet(layer, "count")) == AERON_CONFIG_MAP) {
		const size_t at = strlen(out);
		if (at < size)
			snprintf(out + at, size - at, "  per %s",
					 AeronConfigNode_String(
						 AeronConfigNode_MapGet(AeronConfigNode_MapGet(layer, "count"), "per_mesh"), "mesh"));
	} else if (Timeline_Number(layer, "count", &number) && number != 1.0f) {
		const size_t at = strlen(out);
		if (at < size)
			snprintf(out + at, size - at, "  \xC3\x97%g", number);
	}
}

/* The image group that the stock file's first layer of `kind` shows, or the first group listed. */
int Timeline_DefaultGroup(const char* kind_key) {
	const AeronConfigNode* effects = XwaEffectDoc_StockSection(XWA_EFFECT_DOC_EFFECTS);
	for (size_t i = 0; i < AeronConfigNode_MapCount(effects); ++i) {
		const AeronConfigNode* layers =
			AeronConfigNode_MapGet(AeronConfigNode_MapValueAt(effects, i), "layers");
		for (size_t j = 0; j < AeronConfigNode_SequenceCount(layers); ++j) {
			const AeronConfigNode* layer = AeronConfigNode_SequenceGet(layers, j);
			if (!AeronConfigNode_MapGet(layer, kind_key))
				continue;
			const AeronConfigNode* group = AeronConfigNode_MapGet(layer, "image_group");
			if (!group)
				group = AeronConfigNode_MapGet(AeronConfigNode_MapGet(layer, kind_key), "image_group");
			if (AeronConfigNode_Type(group) == AERON_CONFIG_INT)
				return (int)AeronConfigNode_Int(group, 1);
		}
	}
	return XwaEffectAssets_GroupCount() > 0 ? XwaEffectAssets_Group(0, nullptr) : 1;
}

/* The first emitter's name, the mod's or else the stock file's. */
const char* Timeline_FirstEmitter(void) {
	const AeronConfigNode* mod = XwaEffectDoc_ModSection(XWA_EFFECT_DOC_EMITTERS, 0);
	if (AeronConfigNode_MapCount(mod))
		return AeronConfigNode_MapKeyAt(mod, 0);
	const AeronConfigNode* stock = XwaEffectDoc_StockSection(XWA_EFFECT_DOC_EMITTERS);
	return AeronConfigNode_MapCount(stock) ? AeronConfigNode_MapKeyAt(stock, 0) : nullptr;
}

/* The first effect other than `name`, the mod's or else the stock file's: an entry of while_dying doesn't
   start its own effect. */
const char* Timeline_OtherEffect(const char* name) {
	const AeronConfigNode* sections[2] = { XwaEffectDoc_ModSection(XWA_EFFECT_DOC_EFFECTS, 0),
										   XwaEffectDoc_StockSection(XWA_EFFECT_DOC_EFFECTS) };
	for (int s = 0; s < 2; ++s)
		for (size_t i = 0; i < AeronConfigNode_MapCount(sections[s]); ++i)
			if (strcmp(AeronConfigNode_MapKeyAt(sections[s], i), name) != 0)
				return AeronConfigNode_MapKeyAt(sections[s], i);
	return "none";
}

/* A new layer of `kind`, with the keys it needs. */
AeronConfigNode* Timeline_NewLayer(int kind) {
	char yaml[320];
	yaml[0] = '\0';
	switch (kind) {
		case XWA_EFFECT_LAYER_SIXWAY:
			snprintf(yaml, sizeof yaml, "{sixway: %s, size: {of: source, scale: 1.0}}",
					 XwaEffectAssets_Name(XWA_EFFECT_ASSET_SIXWAY, 0));
			break;
		case XWA_EFFECT_LAYER_VOLUME:
			snprintf(yaml, sizeof yaml, "{volume: %s, size: {of: source, scale: 1.0}}",
					 XwaEffectAssets_Name(XWA_EFFECT_ASSET_VOLUME, 0));
			break;
		case XWA_EFFECT_LAYER_SPRITE:
			if (XwaEffectAssets_Count(XWA_EFFECT_ASSET_FLAT) > 0)
				snprintf(yaml, sizeof yaml,
						 "{sprite: %s, size: {of: source, scale: 1.0}, duration_ms: 1000.0}",
						 XwaEffectAssets_Name(XWA_EFFECT_ASSET_FLAT, 0));
			else
				snprintf(yaml, sizeof yaml,
						 "{sprite: %d, size: {of: source, scale: 1.0}, duration_ms: 1000.0}",
						 Timeline_DefaultGroup("sprite"));
			break;
		case XWA_EFFECT_LAYER_FLASH:
			snprintf(yaml, sizeof yaml, "{flash: null, duration_ms: 300.0}");
			break;
		case XWA_EFFECT_LAYER_SHOCKWAVE:
			snprintf(yaml, sizeof yaml,
					 "{shockwave: null, image_group: %d, size: {start: {of: source, scale: 0.5}, end: {of: "
					 "source, "
					 "scale: 3.0}}, duration_ms: 1000.0}",
					 Timeline_DefaultGroup("shockwave"));
			break;
		case XWA_EFFECT_LAYER_PARTICLES:
			snprintf(yaml, sizeof yaml, "{particles: %s}",
					 Timeline_FirstEmitter() ? Timeline_FirstEmitter() : "none");
			break;
		case XWA_EFFECT_LAYER_RIBBON:
			snprintf(yaml, sizeof yaml,
					 "{ribbon: null, image_group: %d, size: {metres: 1.0}, lifetime_ms: 500.0}",
					 Timeline_DefaultGroup("ribbon"));
			break;
		case XWA_EFFECT_LAYER_VARIANTS:
			snprintf(yaml, sizeof yaml, "{variants: [{weight: 1.0, layers: []}]}");
			break;
	}
	return XwaEffectDoc_Parse(yaml);
}

/* The menu of the kinds of layers. Adds a layer of the chosen kind to `list` at `index`, and selects it.
   Without a list, first makes the list in `owner`, the effect or the variant. */
void Timeline_AddLayerMenu(const EdPath& list_path, AeronConfigNode* list, int index,
						   AeronConfigNode* owner) {
	static const struct {
		int kind;
		const char* label;
		const char* help;
	} kinds[] = {
		{ XWA_EFFECT_LAYER_SIXWAY, "Six-way flipbook", "Smoke and fire lit by the scene." },
		{ XWA_EFFECT_LAYER_VOLUME, "Volume", "A volume of smoke and fire, lit by the scene." },
		{ XWA_EFFECT_LAYER_SPRITE, "Sprite", "A flat flipbook or an image group, unlit and glowing." },
		{ XWA_EFFECT_LAYER_FLASH, "Flash", "A lens flare, and an image if it has an image group." },
		{ XWA_EFFECT_LAYER_SHOCKWAVE, "Shockwave", "A flat ring fixed in the world, growing." },
		{ XWA_EFFECT_LAYER_PARTICLES, "Particles", "An emitter of particles." },
		{ XWA_EFFECT_LAYER_RIBBON, "Ribbon", "A strip of an image along the layer's path, such as a trail." },
		{ XWA_EFFECT_LAYER_VARIANTS, "Layer of variants",
		  "Several lists of layers. Each explosion draws one of them." },
	};
	for (const auto& k : kinds) {
		bool enabled = true;
		const char* why = nullptr;
		if (k.kind == XWA_EFFECT_LAYER_SIXWAY && !XwaEffectAssets_Count(XWA_EFFECT_ASSET_SIXWAY))
			enabled = false, why = "The mod has no six-way flipbooks in flight/effects/flipbooks.";
		if (k.kind == XWA_EFFECT_LAYER_VOLUME && !XwaEffectAssets_Count(XWA_EFFECT_ASSET_VOLUME))
			enabled = false, why = "The mod has no volumes in flight/effects/volumes.";
		if (k.kind == XWA_EFFECT_LAYER_PARTICLES && !Timeline_FirstEmitter())
			enabled = false, why = "There are no emitters yet. Make one in the library's Emitters tab.";
		ImGui::PushStyleColor(ImGuiCol_Text,
							  enabled ? Ed_KindColor(k.kind) : ImGui::GetColorU32(ImGuiCol_TextDisabled));
		const bool chosen = ImGui::MenuItem(k.label, nullptr, false, enabled);
		ImGui::PopStyleColor();
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled))
			ImGui::SetTooltip("%s", why ? why : k.help);
		if (chosen) {
			const int kind = k.kind;
			EdPath made = list_path;
			EdPath_PushIndex(&made, index);
			Ed_QueueTreeEdit([list, owner, index, kind, made] {
				AeronConfigNode* layers = list;
				if (!layers && owner) {
					AeronConfigNode* made_list = XwaEffectDoc_NewList();
					if (!made_list || !AeronConfigNode_MapSet(owner, "layers", made_list)) {
						AeronConfigNode_Free(made_list);
						return;
					}
					layers = AeronConfigNode_MapValueAtMutable(owner,
															   AeronConfigNode_MapFindIndex(owner, "layers"));
				}
				AeronConfigNode* layer = layers ? Timeline_NewLayer(kind) : nullptr;
				if (layer && AeronConfigNode_SequenceInsertAt(layers, (size_t)index, layer))
					Ed_Select(made);
				else
					AeronConfigNode_Free(layer);
			});
		}
	}
}

void Timeline_RowMenu(const EdPath& list_path, AeronConfigNode* list, int index, int count) {
	if (ImGui::MenuItem("Duplicate", "Ctrl+D")) {
		EdPath copy = list_path;
		EdPath_PushIndex(&copy, index + 1);
		const AeronConfigNode* item = AeronConfigNode_SequenceGet(list, (size_t)index);
		Ed_QueueTreeEdit([list, item, index, copy] {
			AeronConfigNode* made = AeronConfigNode_Copy(item);
			if (made && AeronConfigNode_SequenceInsertAt(list, (size_t)index + 1, made))
				Ed_Select(copy);
			else
				AeronConfigNode_Free(made);
		});
	}
	if (ImGui::MenuItem("Move up", nullptr, false, index > 0))
		Ed_QueueTreeEdit([list, index, list_path] {
			AeronConfigNode_SequenceMove(list, (size_t)index, (size_t)index - 1);
			EdPath moved = list_path;
			EdPath_PushIndex(&moved, index - 1);
			Ed_Select(moved);
		});
	if (ImGui::MenuItem("Move down", nullptr, false, index + 1 < count))
		Ed_QueueTreeEdit([list, index, list_path] {
			AeronConfigNode_SequenceMove(list, (size_t)index, (size_t)index + 1);
			EdPath moved = list_path;
			EdPath_PushIndex(&moved, index + 1);
			Ed_Select(moved);
		});
	ImGui::Separator();
	if (ImGui::MenuItem("Remove", "Delete"))
		Ed_QueueTreeEdit([list, index] { AeronConfigNode_SequenceRemoveAt(list, (size_t)index); });
}

/* One row: its colour, its label and its summary. Returns true when it was clicked. */
bool Timeline_Row(const EdPath& path, int depth, ImU32 color, const char* label, const char* summary) {
	const bool selected = EdPath_Equal(&path, &g_ed.selection);
	ImGui::PushID(path.count);
	ImGui::PushID(path.seg[path.count - 1].index >= 0 ? path.seg[path.count - 1].index : 999);
	const ImVec2 start = ImGui::GetCursorScreenPos();
	const bool clicked = ImGui::Selectable("##row", selected, ImGuiSelectableFlags_AllowOverlap,
										   ImVec2(0.0f, ImGui::GetTextLineHeight()));
	ImDrawList* list = ImGui::GetWindowDrawList();
	const float line = ImGui::GetTextLineHeight();
	const float x = start.x + 16.0f * (float)depth;
	list->AddRectFilled(ImVec2(x, start.y + 2.0f), ImVec2(x + 4.0f, start.y + line - 2.0f), color, 1.0f);
	list->AddText(ImVec2(x + 10.0f, start.y), color, label);
	list->AddText(ImVec2(x + 10.0f + fmaxf(150.0f, ImGui::CalcTextSize(label).x + 12.0f), start.y),
				  ImGui::GetColorU32(ImGuiCol_Text), summary);
	ImGui::PopID();
	ImGui::PopID();
	return clicked;
}

} /* namespace */

/* Draws the rows of a list of layers, and of the variants and fallbacks in them. */
static void Timeline_Layers(const EdPath& list_path, const AeronConfigNode* list, int depth, bool read_only);

static void Timeline_LayerRow(const EdPath& path, const AeronConfigNode* layer, int depth, bool read_only,
							  const EdPath* list_path, AeronConfigNode* list, int index, int count) {
	const int kind = Ed_LayerKind(layer);
	char label[64], summary[160];
	if (index >= 0)
		snprintf(label, sizeof label, "%d  %s", index + 1, Ed_KindLabel(kind));
	else
		snprintf(label, sizeof label, "fallback  %s", Ed_KindLabel(kind));
	Timeline_Summary(layer, kind, summary, sizeof summary);
	if (Timeline_Row(path, depth, Ed_KindColor(kind), label, summary))
		Ed_Select(path);
	if (list_path && !read_only) {
		if (ImGui::BeginPopupContextItem("row_menu")) {
			Timeline_RowMenu(*list_path, list, index, count);
			ImGui::EndPopup();
		}
		/* drag a row onto another of its list to move it there */
		if (ImGui::BeginDragDropSource()) {
			RowPayload payload;
			payload.list = *list_path;
			payload.index = index;
			ImGui::SetDragDropPayload("effect_layer_row", &payload, sizeof payload);
			ImGui::Text("%s", label);
			ImGui::EndDragDropSource();
		}
		if (ImGui::BeginDragDropTarget()) {
			if (const ImGuiPayload* dropped = ImGui::AcceptDragDropPayload("effect_layer_row")) {
				const RowPayload* from = (const RowPayload*)dropped->Data;
				if (EdPath_Equal(&from->list, list_path) && from->index != index) {
					const int from_index = from->index;
					EdPath moved = *list_path;
					EdPath_PushIndex(&moved, index);
					Ed_QueueTreeEdit([list, from_index, index, moved] {
						AeronConfigNode_SequenceMove(list, (size_t)from_index, (size_t)index);
						Ed_Select(moved);
					});
				}
			}
			ImGui::EndDragDropTarget();
		}
	}
	if (kind == XWA_EFFECT_LAYER_VARIANTS) {
		const AeronConfigNode* variants = AeronConfigNode_MapGet(layer, "variants");
		for (size_t v = 0; v < AeronConfigNode_SequenceCount(variants); ++v) {
			const AeronConfigNode* variant = AeronConfigNode_SequenceGet(variants, v);
			EdPath variant_path = path;
			EdPath_PushKey(&variant_path, "variants");
			EdPath_PushIndex(&variant_path, (int)v);
			float weight = 1.0f;
			Timeline_Number(variant, "weight", &weight);
			char variant_label[48], variant_summary[64];
			snprintf(variant_label, sizeof variant_label, "variant %zu", v + 1);
			snprintf(variant_summary, sizeof variant_summary, "weight %g", weight);
			if (Timeline_Row(variant_path, depth + 1, Ed_KindColor(XWA_EFFECT_LAYER_VARIANTS), variant_label,
							 variant_summary))
				Ed_Select(variant_path);
			EdPath layers_path = variant_path;
			EdPath_PushKey(&layers_path, "layers");
			Timeline_Layers(layers_path, AeronConfigNode_MapGet(variant, "layers"), depth + 2, read_only);
		}
	}
	const AeronConfigNode* fallback =
		kind == XWA_EFFECT_LAYER_VOLUME ? AeronConfigNode_MapGet(layer, "fallback") : nullptr;
	if (fallback) {
		EdPath fallback_path = path;
		EdPath_PushKey(&fallback_path, "fallback");
		Timeline_LayerRow(fallback_path, fallback, depth + 1, read_only, nullptr, nullptr, -1, 0);
	}
}

static void Timeline_Layers(const EdPath& list_path, const AeronConfigNode* list, int depth, bool read_only) {
	const int count = (int)AeronConfigNode_SequenceCount(list);
	AeronConfigNode* mutable_list = Ed_Mutable(list, read_only);
	for (int i = 0; i < count; ++i) {
		EdPath path = list_path;
		EdPath_PushIndex(&path, i);
		ImGui::PushID(i);
		Timeline_LayerRow(path, AeronConfigNode_SequenceGet(list, (size_t)i), depth, read_only, &list_path,
						  mutable_list, i, count);
		ImGui::PopID();
	}
	if (count == 0)
		ImGui::TextDisabled("%*sNo layers.", depth * 4, "");
}

/* The test craft's list: the types that can be test crafts, with a search. */
static void Timeline_TestCraftPopup(void) {
	static std::vector<int> types;
	static char search[64];
	if (!ImGui::BeginPopup("test_craft"))
		return;
	if (ImGui::IsWindowAppearing()) {
		types.clear();
		for (int type = 1; type < OBJ_Count; ++type)
			if (XwaTestCraft_TypeAllowed(type))
				types.push_back(type);
		search[0] = '\0';
		ImGui::SetKeyboardFocusHere();
	}
	ImGui::SetNextItemWidth(280.0f);
	ImGui::InputTextWithHint("##search", "Search", search, sizeof search);
	for (char* c = search; *c; ++c)
		*c = (char)tolower((unsigned char)*c);
	ImGui::TextDisabled("It appears at the camera's target. Exit removes it.");
	if (ImGui::BeginChild("types", ImVec2(280.0f, 320.0f))) {
		for (int type : types) {
			char buffer[32];
			const char* name = Ed_TypeName(type, buffer, sizeof buffer);
			if (search[0] && !strstr(name, search))
				continue;
			ImGui::PushID(type);
			if (ImGui::Selectable(name)) {
				/* it changes the game and the snapshot: once the window is drawn */
				Ed_Queue([type] { EdView_MakeTestCraft(type); });
				ImGui::CloseCurrentPopup();
			}
			ImGui::PopID();
		}
	}
	ImGui::EndChild();
	ImGui::EndPopup();
}

/* Where the preview plays: in front, moving, on a craft of the camera's region, or on a test craft. */
static void Timeline_Stage(void) {
	char label[64], name[32];
	if (g_ed.stage == ED_STAGE_CRAFT) {
		const XwaSnapshot* snap = XwaSnapshot_Current();
		const XwaFlightObject* craft = snap && g_ed.craft_slot >= 0
										   ? XwaSnapshot_FlightObjectAtSlot(snap, (uint32_t)g_ed.craft_slot)
										   : nullptr;
		snprintf(label, sizeof label, "On %s",
				 craft ? Ed_TypeName(craft->object_type, name, sizeof name) : "a craft");
	} else {
		snprintf(label, sizeof label, "%s", g_ed.stage == ED_STAGE_MOVING ? "Moving" : "In front");
	}
	bool test_craft = false;
	ImGui::SetNextItemWidth(170.0f);
	if (ImGui::BeginCombo("##stage", label, ImGuiComboFlags_HeightLarge)) {
		if (ImGui::Selectable("In front", g_ed.stage == ED_STAGE_FRONT))
			EdView_StageFront();
		ImGui::SetItemTooltip("At the camera's target");
		if (ImGui::Selectable("Moving", g_ed.stage == ED_STAGE_MOVING))
			EdView_StageMoving();
		ImGui::SetItemTooltip(
			"On something that moves in a straight line across the view, through the camera's target. For "
			"trails, and effects that follow what they're on.");
		ImGui::SeparatorText("On a craft");
		if (ImGui::Selectable("Test craft\xE2\x80\xA6"))
			test_craft = true;
		ImGui::SetItemTooltip("Makes a craft of any type, to try the effect on it. Exit removes it.");
		static EdCraft crafts[512];
		const int count = EdView_Crafts(crafts, 512);
		for (int i = 0; i < count; ++i) {
			char item[96];
			snprintf(item, sizeof item, "%s  \xC2\xB7  %.0f m%s",
					 Ed_TypeName(crafts[i].object_type, name, sizeof name), crafts[i].distance_m,
					 crafts[i].test     ? "  (test craft)"
					 : crafts[i].player ? "  (yours)"
										: "");
			ImGui::PushID(crafts[i].slot);
			if (ImGui::Selectable(item, g_ed.stage == ED_STAGE_CRAFT && g_ed.craft_slot == crafts[i].slot))
				EdView_StageCraft(crafts[i].slot);
			ImGui::PopID();
		}
		if (count == 0)
			ImGui::TextDisabled("No craft in the camera's region.");
		ImGui::EndCombo();
	}
	ImGui::SetItemTooltip("Where the preview plays");
	if (test_craft)
		ImGui::OpenPopup("test_craft");
	Timeline_TestCraftPopup();

	ImGui::SameLine();
	if (g_ed.stage == ED_STAGE_CRAFT) {
		static const char* const points[] = { "Centre", "On the hull" };
		int point = g_ed.on_hull ? 1 : 0;
		if (EdW::Combo("##point", &point, points, 2, nullptr, ImGui::CalcTextSize("On the hull").x + 36.0f)) {
			g_ed.on_hull = point == 1;
			EdView_FollowPreview();
		}
		ImGui::SetItemTooltip("Centre: as when the whole craft blows up. On the hull: a point on its "
							  "surface, with the surface's "
							  "normal, as for a hit.");
		if (g_ed.on_hull) {
			ImGui::SameLine();
			if (EdW::IconButton("##point_dice", EdW::ICON_DICE, "Another point on the hull")) {
				++g_ed.hull_seed;
				EdView_FollowPreview();
			}
		}
		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		ImGui::TextDisabled("source %.1f m", EdView_CraftLength(g_ed.craft_slot));
		ImGui::SetItemTooltip("On a craft, the length of what blew up is the craft's length.");
	} else {
		if (g_ed.stage == ED_STAGE_MOVING) {
			ImGui::SetNextItemWidth(100.0f);
			ImGui::DragFloat("##move_speed", &g_ed.move_speed, fmaxf(0.5f, g_ed.move_speed * 0.01f), 1.0f,
							 5000.0f, "%.0f m/s", ImGuiSliderFlags_AlwaysClamp);
			if (ImGui::IsItemDeactivatedAfterEdit())
				g_ed.respawn = true;
			ImGui::SetItemTooltip(
				"How fast it moves. The preview restarts when it reaches the end of the line.");
			ImGui::SameLine();
		}
		ImGui::SetNextItemWidth(130.0f);
		ImGui::DragFloat("##source", &g_ed.source_m, fmaxf(0.05f, g_ed.source_m * 0.01f), 0.5f, 20000.0f,
						 "source %.1f m", ImGuiSliderFlags_AlwaysClamp);
		if (ImGui::IsItemDeactivatedAfterEdit())
			g_ed.respawn = true;
		ImGui::SetItemTooltip(
			"The length of what blew up, in metres. Lengths in \xC3\x97 source scale with it.");
	}
	ImGui::SameLine();
	ImGui::SetNextItemWidth(120.0f);
	ImGui::DragFloat("##distance", &g_ed.distance_m, fmaxf(0.5f, g_ed.distance_m * 0.01f), 1.0f, 200000.0f,
					 "camera %.0f m", ImGuiSliderFlags_AlwaysClamp);
	ImGui::SetItemTooltip(
		"How far the camera is from its target. In the view, drag to turn around the target, right-drag to "
		"move the target, scroll to zoom, and press F to frame the effect.");
}

/* The preview's controls: its stage, its seed, then play, pause, start again, its time and its speed. */
static void Timeline_Controls(void) {
	Timeline_Stage();

	ImGui::SameLine(0.0f, 24.0f);
	int seed = (int)XwaEffectLayers_PreviewSeed();
	ImGui::SetNextItemWidth(100.0f);
	if (ImGui::DragInt("##seed", &seed, 0.2f, 0, 1000000, "seed %d"))
		XwaEffectLayers_SetPreviewSeed((uint32_t)seed);
	ImGui::SetItemTooltip(
		"The seed of the preview's random values. In the game, each explosion has its own seed.");
	ImGui::SameLine();
	if (EdW::IconButton("##next_seed", EdW::ICON_DICE, "Another seed", false))
		XwaEffectLayers_SetPreviewSeed((uint32_t)seed + 1u);
	ImGui::SameLine();
	if (ImGui::Checkbox("New seed each run", &g_ed.new_seed))
		XwaEffectLayers_SetPreviewNewSeed(g_ed.new_seed);

	ImGui::SameLine(0.0f, 24.0f);
	if (EdW::IconButton("##play", g_ed.playing ? EdW::ICON_PAUSE : EdW::ICON_PLAY,
						g_ed.playing ? "Pause (Space)" : "Play (Space)")) {
		g_ed.playing = !g_ed.playing;
		XwaEffectLayers_SetPreviewSpeed(g_ed.playing ? g_ed.speed : 0.0f);
	}
	ImGui::SameLine();
	if (EdW::IconButton("##restart", EdW::ICON_RESTART, "Restarts the effect"))
		g_ed.respawn = true;
	ImGui::SameLine();
	XwaEffectPreviewState state;
	ImGui::AlignTextToFramePadding();
	if (XwaEffectLayers_PreviewState(&state)) {
		if (std::isfinite(state.explosion_end_s))
			ImGui::Text("%6.2f s / %.2f s", state.t, state.explosion_end_s);
		else
			ImGui::Text("%6.2f s", state.t);
		ImGui::SetItemTooltip(
			"The preview's time, and when the game ends the explosion. The preview restarts once everything "
			"has played.");
	} else {
		ImGui::TextDisabled("No preview");
	}
	ImGui::SameLine();
	static const float speeds[] = { 0.1f, 0.25f, 0.5f, 1.0f, 2.0f };
	static const char* const speed_labels[] = { "0.1\xC3\x97", "0.25\xC3\x97", "0.5\xC3\x97", "1\xC3\x97",
												"2\xC3\x97" };
	int speed = 3;
	for (int i = 0; i < 5; ++i)
		if (fabsf(g_ed.speed - speeds[i]) < 1e-4f)
			speed = i;
	if (EdW::Combo("##speed", &speed, speed_labels, 5, nullptr,
				   ImGui::CalcTextSize("0.25\xC3\x97").x + 36.0f)) {
		g_ed.speed = speeds[speed];
		XwaEffectLayers_SetPreviewSpeed(g_ed.playing ? g_ed.speed : 0.0f);
	}
	ImGui::SetItemTooltip("Playback speed");
}

/* The effect's variants as tabs, when it has `variants`. */
static void Timeline_VariantTabs(const EdPath& effect_path, const AeronConfigNode* effect, bool read_only) {
	const AeronConfigNode* variants = AeronConfigNode_MapGet(effect, "variants");
	const int count = (int)AeronConfigNode_SequenceCount(variants);
	if (g_ed.variant >= count)
		g_ed.variant = count > 0 ? count - 1 : 0;
	if (!ImGui::BeginTabBar("variants", ImGuiTabBarFlags_FittingPolicyScroll))
		return;
	EdPath list_path = effect_path;
	EdPath_PushKey(&list_path, "variants");
	AeronConfigNode* list = Ed_Mutable(variants, read_only);
	static int shown = -1;
	const int request = shown != g_ed.variant ? g_ed.variant : -1;
	int active = -1;
	for (int v = 0; v < count; ++v) {
		char label[32];
		float weight = 1.0f;
		Timeline_Number(AeronConfigNode_SequenceGet(variants, (size_t)v), "weight", &weight);
		snprintf(label, sizeof label, "Variant %d##%d", v + 1, v);
		const bool open =
			ImGui::BeginTabItem(label, nullptr, v == request ? ImGuiTabItemFlags_SetSelected : 0);
		ImGui::SetItemTooltip("Weight %g: how often it's picked, compared with the other variants", weight);
		if (ImGui::IsItemClicked()) {
			EdPath path = list_path;
			EdPath_PushIndex(&path, v);
			Ed_Select(path);
		}
		if (!read_only && ImGui::BeginPopupContextItem("variant_menu")) {
			Timeline_RowMenu(list_path, list, v, count);
			ImGui::EndPopup();
		}
		if (open) {
			active = v;
			ImGui::EndTabItem();
		}
	}
	if (request < 0 && active >= 0 && active != g_ed.variant) {
		g_ed.variant = active;
		g_ed.respawn = true;
	}
	shown = active;
	if (!read_only && ImGui::TabItemButton("+", ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoTooltip)) {
		/* a copy of the variant shown */
		const AeronConfigNode* from = AeronConfigNode_SequenceGet(variants, (size_t)g_ed.variant);
		EdPath made = list_path;
		EdPath_PushIndex(&made, count);
		Ed_QueueTreeEdit([list, from, count, made] {
			AeronConfigNode* copy =
				from ? AeronConfigNode_Copy(from) : XwaEffectDoc_Parse("{weight: 1.0, layers: []}");
			if (copy && AeronConfigNode_SequenceInsertAt(list, (size_t)count, copy))
				Ed_Select(made);
			else
				AeronConfigNode_Free(copy);
		});
	}
	ImGui::SetItemTooltip("A new variant, copied from the one shown");
	ImGui::EndTabBar();
}

/* Moves an effect's layers into its first variant. */
static void Timeline_SplitIntoVariants(AeronConfigNode* effect, const EdPath& effect_path) {
	Ed_QueueTreeEdit([effect, effect_path] {
		const size_t at = AeronConfigNode_MapFindIndex(effect, "layers");
		AeronConfigNode* layers =
			at != SIZE_MAX ? AeronConfigNode_MapTakeAt(effect, at) : XwaEffectDoc_NewList();
		AeronConfigNode* variant = XwaEffectDoc_Parse("{weight: 1.0}");
		AeronConfigNode* variants = XwaEffectDoc_NewList();
		if (!layers || !variant || !variants || !AeronConfigNode_MapSet(variant, "layers", layers)) {
			AeronConfigNode_Free(layers);
			AeronConfigNode_Free(variant);
			AeronConfigNode_Free(variants);
			return;
		}
		if (!AeronConfigNode_SequenceInsertAt(variants, 0, variant)) {
			AeronConfigNode_Free(variant);
			AeronConfigNode_Free(variants);
			return;
		}
		if (!AeronConfigNode_MapInsertAt(effect, at != SIZE_MAX ? at : 0, "variants", variants))
			AeronConfigNode_Free(variants);
		g_ed.variant = 0;
		EdPath first = effect_path;
		EdPath_PushKey(&first, "variants");
		EdPath_PushIndex(&first, 0);
		Ed_Select(first);
	});
}

void EdTimeline_Draw(void) {
	Timeline_Controls();
	ImGui::Separator();
	EdPath effect_path;
	const AeronConfigNode* effect = Timeline_Effect(&effect_path);
	if (!effect) {
		ImGui::TextDisabled("Open an effect in the library to see its layers.");
		return;
	}
	const bool read_only = effect_path.stock;
	const bool has_variants = AeronConfigNode_MapGet(effect, "variants") != nullptr;
	if (has_variants)
		Timeline_VariantTabs(effect_path, effect, read_only);

	/* the list shown: the variant's layers, or the effect's */
	EdPath list_path = effect_path;
	const AeronConfigNode* owner = effect;
	if (has_variants) {
		EdPath_PushKey(&list_path, "variants");
		EdPath_PushIndex(&list_path, g_ed.variant);
		owner = EdPath_Resolve(&list_path);
	}
	EdPath_PushKey(&list_path, "layers");
	const AeronConfigNode* layers = AeronConfigNode_MapGet(owner, "layers");

	if (ImGui::BeginChild("rows", ImVec2(0.0f, -ImGui::GetFrameHeightWithSpacing()))) {
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, 3.0f));
		if (layers || has_variants)
			Timeline_Layers(list_path, layers, 0, read_only);
		const AeronConfigNode* dying = AeronConfigNode_MapGet(effect, "while_dying");
		const int dying_count = (int)AeronConfigNode_SequenceCount(dying);
		if (dying_count > 0) {
			ImGui::Spacing();
			ImGui::TextDisabled("While dying");
			EdPath dying_list = effect_path;
			EdPath_PushKey(&dying_list, "while_dying");
			for (int i = 0; i < dying_count; ++i) {
				const AeronConfigNode* entry = AeronConfigNode_SequenceGet(dying, (size_t)i);
				EdPath path = dying_list;
				EdPath_PushIndex(&path, i);
				char label[48], summary[160];
				snprintf(label, sizeof label, "%d  starts", i + 1);
				float rate = 0.0f, count = 0.0f;
				const bool has_rate = Timeline_Number(entry, "rate_per_s", &rate);
				const bool has_count = Timeline_Number(entry, "count", &count);
				snprintf(summary, sizeof summary, "%s%s%s",
						 AeronConfigNode_String(AeronConfigNode_MapGet(entry, "effect"), "?"),
						 has_rate ? "  at a rate" : "", has_count ? "  at once" : "");
				ImGui::PushID(1000 + i);
				if (Timeline_Row(path, 0, IM_COL32(220, 120, 160, 255), label, summary))
					Ed_Select(path);
				if (!read_only && ImGui::BeginPopupContextItem("dying_menu")) {
					Timeline_RowMenu(dying_list, Ed_Mutable(dying, false), i, dying_count);
					ImGui::EndPopup();
				}
				ImGui::PopID();
			}
		}
		ImGui::PopStyleVar();
	}
	ImGui::EndChild();

	if (read_only) {
		EdW::DrawIcon(ImGui::GetWindowDrawList(),
					  ImVec2(ImGui::GetCursorScreenPos().x + 8.0f,
							 ImGui::GetCursorScreenPos().y + ImGui::GetFrameHeight() * 0.5f),
					  12.0f, EdW::ICON_LOCK, EdW::COLOR_STOCK);
		ImGui::Dummy(ImVec2(18.0f, ImGui::GetFrameHeight()));
		ImGui::SameLine();
		ImGui::AlignTextToFramePadding();
		ImGui::TextDisabled("A stock effect can't be changed.");
		ImGui::SameLine();
		if (ImGui::SmallButton("Edit in mod")) {
			const std::string name = g_ed.effect;
			Ed_Queue([name] {
				if (XwaEffectDoc_EditInMod(XWA_EFFECT_DOC_EFFECTS, name.c_str()))
					Ed_OpenEntry(XWA_EFFECT_DOC_EFFECTS, name.c_str());
			});
		}
		return;
	}
	/* new layers go after the selected one, when it's in the list shown, else at its end */
	EdPath target_list = list_path;
	int target_index = (int)AeronConfigNode_SequenceCount(layers);
	if (EdPath_Kind(&g_ed.selection) == ED_SEL_LAYER &&
		g_ed.selection.seg[g_ed.selection.count - 1].index >= 0 &&
		EdPath_StartsWith(&g_ed.selection, &effect_path)) {
		EdPath parent = g_ed.selection;
		--parent.count;
		if (AeronConfigNode_Type(EdPath_Resolve(&parent)) == AERON_CONFIG_SEQUENCE) {
			target_list = parent;
			target_index = g_ed.selection.seg[g_ed.selection.count - 1].index + 1;
		}
	} else if (EdPath_Kind(&g_ed.selection) == ED_SEL_VARIANT &&
			   EdPath_StartsWith(&g_ed.selection, &effect_path) && g_ed.selection.count > list_path.count) {
		/* a variant of a layer of variants: its own layers */
		target_list = g_ed.selection;
		EdPath_PushKey(&target_list, "layers");
		target_index = (int)AeronConfigNode_SequenceCount(EdPath_Resolve(&target_list));
	}
	if (ImGui::Button("+ Add layer"))
		ImGui::OpenPopup("add_layer");
	if (ImGui::BeginPopup("add_layer")) {
		AeronConfigNode* list = Ed_Mutable(EdPath_Resolve(&target_list), false);
		/* an effect or a variant without layers gets its list when its first layer is added */
		EdPath owner_path = target_list;
		--owner_path.count;
		AeronConfigNode* owner = list ? nullptr : Ed_Mutable(EdPath_Resolve(&owner_path), false);
		Timeline_AddLayerMenu(target_list, list, list ? target_index : 0, owner);
		if (!has_variants) {
			ImGui::Separator();
			if (ImGui::MenuItem("Split into variants"))
				Timeline_SplitIntoVariants(Ed_Mutable(effect, false), effect_path);
			ImGui::SetItemTooltip("Moves the layers into a first variant, so you can add others.");
		}
		ImGui::EndPopup();
	}
	ImGui::SameLine();
	if (ImGui::Button("+ While dying"))
		Ed_QueueTreeEdit([effect, effect_path] {
			AeronConfigNode* map = Ed_Mutable(effect, false);
			size_t at = AeronConfigNode_MapFindIndex(map, "while_dying");
			if (at == SIZE_MAX) {
				AeronConfigNode* made = XwaEffectDoc_NewList();
				if (!AeronConfigNode_MapSet(map, "while_dying", made)) {
					AeronConfigNode_Free(made);
					return;
				}
				at = AeronConfigNode_MapFindIndex(map, "while_dying");
			}
			AeronConfigNode* list = AeronConfigNode_MapValueAtMutable(map, at);
			char yaml[128];
			snprintf(yaml, sizeof yaml, "{effect: %s, rate_per_s: 2.0}", Timeline_OtherEffect(g_ed.effect));
			AeronConfigNode* entry = XwaEffectDoc_Parse(yaml);
			const size_t index = AeronConfigNode_SequenceCount(list);
			if (entry && AeronConfigNode_SequenceInsertAt(list, index, entry)) {
				EdPath path = effect_path;
				EdPath_PushKey(&path, "while_dying");
				EdPath_PushIndex(&path, (int)index);
				Ed_Select(path);
			} else {
				AeronConfigNode_Free(entry);
			}
		});
	ImGui::SetItemTooltip("For a dying craft's effect: another effect to start on the craft while it dies.");
}
