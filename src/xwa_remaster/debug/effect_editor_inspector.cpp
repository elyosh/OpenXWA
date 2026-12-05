/*
 * The effect editor's inspector, on the right: the page of the selected effect, variant, layer, while_dying
 * entry, emitter or light. Its sections follow the order authors work in, each with the rows that the
 * settings module gives it (effect_editor_rows.cpp). A section starts open when it holds a changed or needed
 * setting, until the author opens or closes it.
 *
 * Under the sections come the blocks that are special on purpose: the settings of the variant that an effect
 * shows, a particles layer's emitter, where a change applies to that layer only, and a volume's fallback. The
 * title shows where the selection is and the problems of the last rebuild. Stock entries show the same rows,
 * read-only, with "Edit in mod".
 */

#include "xwa_remaster/debug/effect_editor_inspector.h"

#include "xwa_remaster/debug/effect_editor_assets.h"

#include <cstdio>
#include <map>
#include <string>

namespace {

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

/* ---- the page ---- */

/* A section's header. Until the author opens or closes the section, it opens when it holds a changed or
   needed setting, and stays open while the selection doesn't change. After that, it stays as the author left
   it, for every selection. `group` tells apart the sections with the same name, such as an emitter's and a
   layer's. */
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

/* Draws the sections of the settings of `m`, each with the rows that the settings module gives it. */
void Inspector_Sections(const EdMap& m) {
	for (XwaEffectKeySection section : SECTION_ORDER) {
		XwaEffectRow rows[96];
		const int count =
			XwaEffectSettings_Rows(&m.place, section, rows, (int)(sizeof rows / sizeof rows[0]));
		if (count == 0)
			continue;
		bool open = false;
		for (int i = 0; i < count; ++i) {
			const XwaEffectKeyInfo* key =
				rows[i].group ? XwaEffectSettings_GroupKey(&m.place, rows[i].group) : rows[i].key;
			XwaEffectSetting setting;
			XwaEffectSettings_Get(&m.place, key, &setting);
			open |= setting.changed ||
					(!rows[i].group && !setting.value && setting.unset == XWA_EFFECT_SETTING_NEEDED);
		}
		ImGui::PushID(section);
		if (Section_Header(EdMap_LayerChanges(m) ? -1 - (int)m.place.table : (int)m.place.table, section,
						   open) &&
			EdW::BeginProps("rows")) {
			for (int i = 0; i < count; ++i)
				EdRow_Draw(m, rows[i]);
			EdW::EndProps();
		}
		ImGui::PopID();
	}
}

/* For an effect with variants, the settings of the variant shown in the timeline and the preview, such as its
   weight and its light, under the effect's. */
void Inspector_ShownVariant(const EdMap& effect, const AeronConfigNode* node) {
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
	EdMap m = effect;
	m.place.map = variant;
	m.place.table = XWA_EFFECT_KEYS_VARIANT;
	m.place.where = XWA_EFFECT_WHERE_EFFECT_VARIANT;
	m.target = Ed_Target(path);
	ImGui::PushID("shown_variant");
	Inspector_Sections(m);
	ImGui::PopID();
}

/* The title and the place of the selection, its lock, and its problems. */
void Inspector_Header(const AeronConfigNode* node, EdSelKind kind) {
	XwaEffectDocSection section = XWA_EFFECT_DOC_EFFECTS;
	const char* name = "";
	EdPath_EntryOf(&g_ed.selection, &section, &name);
	char title[160], layer_label[64];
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
						 Ed_LayerLabel(node, layer_label, sizeof layer_label));
			else
				snprintf(title, sizeof title, "Fallback \xC2\xB7 %s",
						 Ed_LayerLabel(node, layer_label, sizeof layer_label));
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
	/* an emitter opened from its layer, or an effect opened from a rule */
	if (g_ed.has_back && (kind == ED_SEL_EMITTER || kind == ED_SEL_EFFECT)) {
		if (EdW::IconButton("##back", EdW::ICON_BACK,
							EdPath_Kind(&g_ed.back) == ED_SEL_RULE ? "Back to the rule"
																   : "Back to the layer")) {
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
		const float s = XwaDebug_Scale();
		ImGui::GetWindowDrawList()->AddRectFilled(
			ImVec2(pos.x, pos.y + 3.0f * s),
			ImVec2(pos.x + 4.0f * s, pos.y + ImGui::GetFrameHeight() - 3.0f * s), Ed_KindColor(layer_kind),
			1.0f * s);
		ImGui::Dummy(ImVec2(6.0f * s, ImGui::GetFrameHeight()));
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
		EdW::HelpTooltip("Counts the particles layers and trails that use it, in the stock effects and in "
						 "the mod. A change affects all of them.");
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
	EdInspector_Problems(node);
	ImGui::Separator();
}

/* The settings of the emitter that a particles layer names. They show the emitter's values. A change applies
   to this layer only and goes into its `emitter` map, which is removed when its last change is reset. */
void Inspector_LayerEmitter(const EdMap& layer, const AeronConfigNode* node) {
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
	EdMap m = layer;
	m.place.table = XWA_EFFECT_KEYS_EMITTER;
	m.place.where = XWA_EFFECT_WHERE_ANY;
	m.place.layer_kind = -1;
	m.place.map = AeronConfigNode_Type(overrides) == AERON_CONFIG_MAP ? overrides : nullptr;
	m.place.kind_map = nullptr;
	m.place.inherited = emitter;
	m.indent = 0;
	/* the layer's `emitter` map: a setting that it doesn't have yet starts from the emitter's value */
	const XwaEffectKeyInfo* key = XwaEffectKeys_Find(XWA_EFFECT_KEYS_LAYER, "emitter");
	m.target = Ed_Child(layer.target, "emitter", false, key && key->drop_when_empty, nullptr);
	m.target.inherit_from = m.target.count;
	EdPath_Entry(&m.target.emitter, XWA_EFFECT_DOC_EMITTERS, name, stock);
	ImGui::PushID("emitter");
	Inspector_Sections(m);
	ImGui::PopID();
}

/* A volume's fallback: the layer drawn where the volume isn't. */
void Inspector_Fallback(const EdMap& layer, const AeronConfigNode* node) {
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
	ImGui::TextDisabled("By default, the volume's own flipbook.");
	if (layer.target.read_only)
		return;
	ImGui::SameLine();
	if (ImGui::SmallButton("Make a flipbook layer"))
		EdMap_Set(layer, "fallback", [] {
			/* the mod's first flipbook, which has its own times, or else an image group, which needs a
			   duration */
			char yaml[160];
			if (XwaEffectAssets_Count(XWA_EFFECT_ASSET_FLIPBOOK))
				snprintf(yaml, sizeof yaml, "{flipbook: %s, size: {of: source, scale: 1.0}}",
						 XwaEffectAssets_Name(XWA_EFFECT_ASSET_FLIPBOOK, 0));
			else
				snprintf(yaml, sizeof yaml,
						 "{flipbook: %d, size: {of: source, scale: 1.0}, duration_ms: 1000.0}",
						 XwaEffectAssets_GroupCount() ? XwaEffectAssets_Group(0, nullptr) : 1);
			return XwaEffectDoc_Parse(yaml);
		});
}

} /* namespace */

void EdInspector_Problems(const AeronConfigNode* node) {
	int problems = 0;
	for (int i = 0; node && i < XwaEffectDoc_ProblemCount(); ++i) {
		const AeronConfigNode* at = nullptr;
		XwaEffectDoc_Problem(i, &at);
		problems += at && XwaEffectDoc_NodeIsIn(at, node);
	}
	if (problems == 0)
		return;
	ImGui::PushID(node);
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
	ImGui::PopID();
}

void EdInspector_Draw(void) {
	const EdSelKind kind = EdPath_Kind(&g_ed.selection);
	/* a rule's page shows the mod's rule and the stock rule, which may not exist */
	if (kind == ED_SEL_RULE) {
		EdRule_Draw(g_ed.selection.seg[1].key);
		return;
	}
	const AeronConfigNode* node = kind != ED_SEL_NONE ? EdPath_Resolve(&g_ed.selection) : nullptr;
	if (!node) {
		ImGui::TextDisabled("Select an effect, a layer, an emitter, a light or a rule.");
		return;
	}
	Inspector_Header(node, kind);
	if (AeronConfigNode_Type(node) != AERON_CONFIG_MAP) {
		ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(EdW::COLOR_WARNING),
						   "The editor can't show this as it's written. Fix it in the mod's effects.yaml.");
		return;
	}
	EdMap m = {};
	m.place.map = node;
	m.place.where = XWA_EFFECT_WHERE_ANY;
	m.place.layer_kind = -1;
	m.target = Ed_Target(g_ed.selection);
	switch (kind) {
		case ED_SEL_EFFECT:
			m.place.table = XWA_EFFECT_KEYS_EFFECT;
			break;
		case ED_SEL_VARIANT:
			/* a variant of a layer of variants: an effect's own variants show with their effect */
			m.place.table = XWA_EFFECT_KEYS_VARIANT;
			m.place.where = XWA_EFFECT_WHERE_LAYER_VARIANT;
			break;
		case ED_SEL_LAYER: {
			const int layer_kind = Ed_LayerKind(node);
			m.place.layer_kind = layer_kind;
			if (layer_kind == XWA_EFFECT_LAYER_VARIANTS) {
				m.place.table = XWA_EFFECT_KEYS_LAYER_VARIANTS;
				break;
			}
			if (layer_kind < 0) {
				ImGui::PushTextWrapPos(0.0f);
				ImGui::TextColored(
					ImGui::ColorConvertU32ToFloat4(EdW::COLOR_WARNING),
					"The layer has no kind. It needs a flipbook, a volume, a flash, a shockwave, particles "
					"or a ribbon.");
				ImGui::PopTextWrapPos();
				return;
			}
			m.place.table = XWA_EFFECT_KEYS_LAYER;
			m.place.where = 1u << layer_kind;
			/* until its flipbook's file exists, a flipbook layer shows the settings that both kinds of
			   flipbooks take */
			if (Ed_Flipbook(node) == ED_FLIPBOOK_MISSING) {
				m.place.where =
					(1u << XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK) | (1u << XWA_EFFECT_LAYER_FLAT_FLIPBOOK);
				m.place.where_all = 1;
			}
			if (layer_kind == XWA_EFFECT_LAYER_FLASH || layer_kind == XWA_EFFECT_LAYER_SHOCKWAVE ||
				layer_kind == XWA_EFFECT_LAYER_RIBBON) {
				const AeronConfigNode* own = AeronConfigNode_MapGet(node, Ed_KindKey(layer_kind));
				if (AeronConfigNode_Type(own) == AERON_CONFIG_MAP)
					m.place.kind_map = own;
				snprintf(m.target.kind_key, sizeof m.target.kind_key, "%s", Ed_KindKey(layer_kind));
			}
			break;
		}
		case ED_SEL_DYING_ENTRY:
			m.place.table = XWA_EFFECT_KEYS_DYING_ENTRY;
			break;
		case ED_SEL_EMITTER:
			m.place.table = XWA_EFFECT_KEYS_EMITTER;
			break;
		case ED_SEL_LIGHT:
			m.place.table = XWA_EFFECT_KEYS_LIGHT;
			break;
		default:
			return;
	}
	Inspector_Sections(m);
	if (kind == ED_SEL_LAYER && m.place.layer_kind == XWA_EFFECT_LAYER_VOLUME)
		Inspector_Fallback(m, node);
	if (kind == ED_SEL_LAYER && m.place.layer_kind == XWA_EFFECT_LAYER_PARTICLES)
		Inspector_LayerEmitter(m, node);
	if (kind == ED_SEL_EFFECT)
		Inspector_ShownVariant(m, node);
}
