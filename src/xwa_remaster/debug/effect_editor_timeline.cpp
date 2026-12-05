/*
 * The effect editor's timeline, at the bottom of the window. It shows the preview's controls, the effect's
 * variants as tabs, and a row for each layer and while_dying entry. Rows can be added, moved, duplicated and
 * removed. A fixed column on the left holds each row's label and, for a layer, an eye that hides it in the
 * preview. The bars and the ruler are on the right (effect_editor_bars.cpp).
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

/* The width of the label column, and of the eye at the start of a layer's row, in points at 100% display
   scaling. */
const float COLUMN_W = 400.0f;
const float EYE_W = 20.0f;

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
										  ? AeronConfigNode_MapGet(layer, Ed_KindKey(kind))
										  : nullptr;
	auto key = [&](const char* name) {
		const AeronConfigNode* value = AeronConfigNode_MapGet(layer, name);
		return value ? value : AeronConfigNode_MapGet(kind_map, name);
	};
	float number;
	switch (kind) {
		case XWA_EFFECT_LAYER_VOLUME:
		case XWA_EFFECT_LAYER_PARTICLES:
			snprintf(out, size, "%s",
					 AeronConfigNode_String(AeronConfigNode_MapGet(layer, Ed_KindKey(kind)), "?"));
			break;
		case XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK:
		case XWA_EFFECT_LAYER_FLAT_FLIPBOOK: {
			const AeronConfigNode* flipbook = AeronConfigNode_MapGet(layer, "flipbook");
			if (Ed_Flipbook(layer) == ED_FLIPBOOK_GROUP)
				snprintf(out, size, "group %d", (int)AeronConfigNode_Float(flipbook, 0.0));
			else
				snprintf(out, size, "%s", AeronConfigNode_String(flipbook, "?"));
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

/* Returns the image group of the stock file's first layer that has the key `kind_key` and an image group, or
   else the first group listed. A flipbook layer gives its group as its `flipbook` number, the other kinds as
   their image_group. */
int Timeline_DefaultGroup(const char* kind_key) {
	const AeronConfigNode* effects = XwaEffectDoc_StockSection(XWA_EFFECT_DOC_EFFECTS);
	for (size_t i = 0; i < AeronConfigNode_MapCount(effects); ++i) {
		const AeronConfigNode* layers =
			AeronConfigNode_MapGet(AeronConfigNode_MapValueAt(effects, i), "layers");
		for (size_t j = 0; j < AeronConfigNode_SequenceCount(layers); ++j) {
			const AeronConfigNode* layer = AeronConfigNode_SequenceGet(layers, j);
			const AeronConfigNode* kind = AeronConfigNode_MapGet(layer, kind_key);
			if (!kind)
				continue;
			const AeronConfigNode* group = AeronConfigNode_Type(kind) == AERON_CONFIG_INT
											   ? kind
											   : AeronConfigNode_MapGet(layer, "image_group");
			if (!group)
				group = AeronConfigNode_MapGet(kind, "image_group");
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
		case XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK:
		case XWA_EFFECT_LAYER_FLAT_FLIPBOOK:
			/* the mod's first flipbook, of either kind, which has its own times; else an image group, which
			   needs a duration */
			if (XwaEffectAssets_Count(XWA_EFFECT_ASSET_FLIPBOOK) > 0)
				snprintf(yaml, sizeof yaml, "{flipbook: %s, size: {of: source, scale: 1.0}}",
						 XwaEffectAssets_Name(XWA_EFFECT_ASSET_FLIPBOOK, 0));
			else
				snprintf(yaml, sizeof yaml,
						 "{flipbook: %d, size: {of: source, scale: 1.0}, duration_ms: 1000.0}",
						 Timeline_DefaultGroup("flipbook"));
			break;
		case XWA_EFFECT_LAYER_VOLUME:
			snprintf(yaml, sizeof yaml, "{volume: %s, size: {of: source, scale: 1.0}}",
					 XwaEffectAssets_Name(XWA_EFFECT_ASSET_VOLUME, 0));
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
		{ XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK, "Flipbook",
		  "Pictures played over time: a six-way flipbook, lit by the scene, a flat flipbook or an image "
		  "group." },
		{ XWA_EFFECT_LAYER_VOLUME, "Volume", "A volume of smoke and fire, lit by the scene." },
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

/* Draws the items of a layer's menu that hide layers in the preview. */
void Timeline_MuteMenu(const EdPath& path, const AeronConfigNode* layer) {
	if (ImGui::MenuItem("Show only this layer")) {
		EdPath effect = path;
		effect.count = 2;
		EdMute_ShowOnly(EdPath_Resolve(&effect), layer);
	}
	if (ImGui::MenuItem("Show all layers", nullptr, false, EdMute_Any()))
		EdMute_Clear();
}

/* Draws one row: its colour, label and summary in the label column, dimmed when `dim` is set. The row also
   spans the bars, so clicking a bar selects its layer. Returns true when the row was clicked, and sets
   `start` to its top left corner. */
bool Timeline_Row(const EdPath& path, int depth, ImU32 color, const char* label, const char* summary,
				  bool dim, ImVec2* start = nullptr) {
	const bool selected = EdPath_Equal(&path, &g_ed.selection);
	ImGui::PushID(path.count);
	ImGui::PushID(path.seg[path.count - 1].index >= 0 ? path.seg[path.count - 1].index : 999);
	const ImVec2 min = ImGui::GetCursorScreenPos();
	const bool clicked = ImGui::Selectable("##row", selected, ImGuiSelectableFlags_AllowOverlap,
										   ImVec2(0.0f, ImGui::GetTextLineHeight()));
	ImDrawList* list = ImGui::GetWindowDrawList();
	const float line = ImGui::GetTextLineHeight();
	const float s = XwaDebug_Scale();
	const float x = min.x + (EYE_W + 16.0f * (float)depth) * s;
	if (dim)
		color = (color & 0x00ffffffu) | 0x70000000u;
	list->PushClipRect(min, ImVec2(min.x + (COLUMN_W - 8.0f) * s, min.y + line), true);
	list->AddRectFilled(ImVec2(x, min.y + 2.0f * s), ImVec2(x + 4.0f * s, min.y + line - 2.0f * s), color,
						1.0f * s);
	list->AddText(ImVec2(x + 10.0f * s, min.y), color, label);
	list->AddText(ImVec2(x + 10.0f * s + fmaxf(150.0f * s, ImGui::CalcTextSize(label).x + 12.0f * s), min.y),
				  ImGui::GetColorU32(dim ? ImGuiCol_TextDisabled : ImGuiCol_Text), summary);
	list->PopClipRect();
	ImGui::PopID();
	ImGui::PopID();
	if (start)
		*start = min;
	return clicked;
}

/* Draws the eye button at `min`, the start of a layer's row. Clicking it hides the layer in the preview, or
   shows it again. */
void Timeline_Eye(const AeronConfigNode* layer, ImVec2 min) {
	const float line = ImGui::GetTextLineHeight();
	const float eye_w = (EYE_W - 2.0f) * XwaDebug_Scale();
	const bool muted = EdMute_Has(layer);
	ImGui::SetCursorScreenPos(min);
	if (ImGui::InvisibleButton("##eye", ImVec2(eye_w, line)))
		EdMute_Toggle(layer);
	const bool hovered = ImGui::IsItemHovered();
	ImGui::SetItemTooltip("%s", muted ? "Show in the preview" : "Hide in the preview");
	const ImU32 color = hovered ? ImGui::GetColorU32(ImGuiCol_Text)
						: muted ? EdW::COLOR_ACCENT
								: ImGui::GetColorU32(ImGuiCol_TextDisabled);
	EdW::DrawIcon(ImGui::GetWindowDrawList(), ImVec2(min.x + eye_w * 0.5f, min.y + line * 0.5f), line * 0.85f,
				  muted ? EdW::ICON_EYE_CLOSED : EdW::ICON_EYE, color);
}

} /* namespace */

/* Draws the rows of a list of layers, and of the variants and fallbacks in them. */
static void Timeline_Layers(const EdPath& list_path, const AeronConfigNode* list, int depth, bool read_only);

static void Timeline_LayerRow(const EdPath& path, const AeronConfigNode* layer, int depth, bool read_only,
							  const EdPath* list_path, AeronConfigNode* list, int index, int count) {
	const int kind = Ed_LayerKind(layer);
	char label[64], kind_label[48], summary[160];
	Ed_LayerLabel(layer, kind_label, sizeof kind_label);
	if (index >= 0)
		snprintf(label, sizeof label, "%d  %s", index + 1, kind_label);
	else
		snprintf(label, sizeof label, "fallback  %s", kind_label);
	Timeline_Summary(layer, kind, summary, sizeof summary);
	ImVec2 min;
	if (Timeline_Row(path, depth, Ed_KindColor(kind), label, summary, EdMute_Has(layer), &min))
		Ed_Select(path);
	if (ImGui::BeginPopupContextItem("row_menu")) {
		Timeline_MuteMenu(path, layer);
		if (list_path && !read_only) {
			ImGui::Separator();
			Timeline_RowMenu(*list_path, list, index, count);
		}
		ImGui::EndPopup();
	}
	if (list_path && !read_only) {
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
	/* The eye is drawn over the start of the row after the row's menu and drag, which apply to the last item.
	   It has the row's height, so the next row starts below it as usual. */
	Timeline_Eye(layer, min);
	/* a layer of variants has no copies of its own, so it has no bar; the layers of the variant it picks
	   do */
	if (kind != XWA_EFFECT_LAYER_VARIANTS)
		EdBars_Row(layer, min.y, min.y + ImGui::GetTextLineHeight(), Ed_KindColor(kind));
	if (kind == XWA_EFFECT_LAYER_VARIANTS) {
		const AeronConfigNode* variants = AeronConfigNode_MapGet(layer, "variants");
		const int variant_count = (int)AeronConfigNode_SequenceCount(variants);
		AeronConfigNode* mutable_variants = Ed_Mutable(variants, read_only);
		EdPath variants_path = path;
		EdPath_PushKey(&variants_path, "variants");
		for (int v = 0; v < variant_count; ++v) {
			ImGui::PushID(v);
			const AeronConfigNode* variant = AeronConfigNode_SequenceGet(variants, (size_t)v);
			EdPath variant_path = variants_path;
			EdPath_PushIndex(&variant_path, v);
			float weight = 1.0f;
			Timeline_Number(variant, "weight", &weight);
			char variant_label[48], variant_summary[64];
			snprintf(variant_label, sizeof variant_label, "variant %d", v + 1);
			snprintf(variant_summary, sizeof variant_summary, "weight %g", weight);
			if (Timeline_Row(variant_path, depth + 1, Ed_KindColor(XWA_EFFECT_LAYER_VARIANTS), variant_label,
							 variant_summary, false))
				Ed_Select(variant_path);
			if (!read_only && ImGui::BeginPopupContextItem("variant_menu")) {
				Timeline_RowMenu(variants_path, mutable_variants, v, variant_count);
				ImGui::EndPopup();
			}
			EdPath layers_path = variant_path;
			EdPath_PushKey(&layers_path, "layers");
			Timeline_Layers(layers_path, AeronConfigNode_MapGet(variant, "layers"), depth + 2, read_only);
			ImGui::PopID();
		}
	}
	const AeronConfigNode* fallback =
		kind == XWA_EFFECT_LAYER_VOLUME ? AeronConfigNode_MapGet(layer, "fallback") : nullptr;
	if (fallback) {
		EdPath fallback_path = path;
		EdPath_PushKey(&fallback_path, "fallback");
		ImGui::PushID("fallback");
		Timeline_LayerRow(fallback_path, fallback, depth + 1, read_only, nullptr, nullptr, -1, 0);
		ImGui::PopID();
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
	EdPreview_Controls();
	ImGui::Separator();
	EdPath effect_path;
	const AeronConfigNode* effect = Timeline_Effect(&effect_path);
	EdMute_Update(effect);
	EdPreview_UpdateVariants();
	if (!effect) {
		ImGui::TextDisabled("Open an effect in the library to see its layers.");
		return;
	}
	const bool read_only = effect_path.stock;
	const bool has_variants = AeronConfigNode_MapGet(effect, "variants") != nullptr;

	/* The top line has the variant tabs above the label column, and the ruler above the bars. The bars stop
	   where the rows' scroll bar would start, so they line up with the ruler whether or not it shows. */
	const ImVec2 top = ImGui::GetCursorScreenPos();
	const float line_h = ImGui::GetFrameHeight();
	const float s = XwaDebug_Scale();
	const float bars_x0 = top.x + COLUMN_W * s;
	const float bars_x1 =
		top.x + ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ScrollbarSize - 6.0f * s;
	EdBars_Update(bars_x0, bars_x1);
	if (has_variants) {
		if (ImGui::BeginChild("tabs", ImVec2((COLUMN_W - 8.0f) * s, line_h + 3.0f * s), 0,
							  ImGuiWindowFlags_NoScrollbar))
			Timeline_VariantTabs(effect_path, effect, read_only);
		ImGui::EndChild();
	}
	EdBars_Ruler(ImVec2(bars_x0, top.y), ImVec2(bars_x1, top.y + line_h));
	ImGui::SetCursorScreenPos(ImVec2(top.x, top.y + line_h + ImGui::GetStyle().ItemSpacing.y));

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
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f * s, 3.0f * s));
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
				if (Timeline_Row(path, 0, IM_COL32(220, 120, 160, 255), label, summary, false))
					Ed_Select(path);
				if (!read_only && ImGui::BeginPopupContextItem("dying_menu")) {
					Timeline_RowMenu(dying_list, Ed_Mutable(dying, false), i, dying_count);
					ImGui::EndPopup();
				}
				ImGui::PopID();
			}
		}
		ImGui::PopStyleVar();
		EdBars_Lines(ImGui::GetWindowPos().y, ImGui::GetWindowPos().y + ImGui::GetWindowSize().y);
	}
	ImGui::EndChild();

	if (read_only) {
		EdW::DrawIcon(ImGui::GetWindowDrawList(),
					  ImVec2(ImGui::GetCursorScreenPos().x + 8.0f * s,
							 ImGui::GetCursorScreenPos().y + ImGui::GetFrameHeight() * 0.5f),
					  12.0f * s, EdW::ICON_LOCK, EdW::COLOR_STOCK);
		ImGui::Dummy(ImVec2(18.0f * s, ImGui::GetFrameHeight()));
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
