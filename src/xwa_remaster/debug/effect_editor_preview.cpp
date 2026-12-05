/*
 * Controls the effect editor's preview: where it plays (its stage), its seed, play and pause, its speed,
 * seeking, and which layers it hides. The controls are on the timeline's top line.
 */

#include "xwa_remaster/debug/effect_editor_internal.h"

#include "xwa_remaster/debug/widgets.h"
#include "xwa_remaster/effect_layers.h"
#include "xwa_runtime/runtime/test_craft.h"
#include "xwa_runtime/snapshot/snapshot.h"

#include "xwa/assets/object_type.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

/* how far the arrow keys move the preview, in seconds */
static const float STEP_S = 1.0f / 30.0f;

/* ---- playing and seeking ---- */

void EdPreview_TogglePlay(void) {
	g_ed.playing = !g_ed.playing;
	XwaEffectLayers_SetPreviewSpeed(g_ed.playing ? g_ed.speed : 0.0f);
}

void EdPreview_SeekTo(float t) {
	g_ed.playing = false;
	XwaEffectLayers_SetPreviewSpeed(0.0f);
	XwaEffectLayers_SeekPreview(t > 0.0f ? t : 0.0f);
}

void EdPreview_Step(int frames) {
	XwaEffectPreviewState state;
	if (XwaEffectLayers_PreviewState(&state))
		EdPreview_SeekTo(state.t + STEP_S * (float)frames);
}

/* ---- the hidden layers ---- */

namespace {

const int MUTED_MAX = 256;
const AeronConfigNode* s_muted[MUTED_MAX];
int s_muted_count;

void Mute_LayersOf(const AeronConfigNode* list, std::vector<const AeronConfigNode*>* out);

/* Adds the layers of each variant of a list of variants to `out`. */
void Mute_VariantsOf(const AeronConfigNode* variants, std::vector<const AeronConfigNode*>* out) {
	for (size_t v = 0; v < AeronConfigNode_SequenceCount(variants); ++v)
		Mute_LayersOf(AeronConfigNode_MapGet(AeronConfigNode_SequenceGet(variants, v), "layers"), out);
}

/* Adds each layer of a list to `out`, with the layers inside it: a volume's fallback, and the layers of each
   variant of a layer of variants. */
void Mute_LayersOf(const AeronConfigNode* list, std::vector<const AeronConfigNode*>* out) {
	for (size_t i = 0; i < AeronConfigNode_SequenceCount(list); ++i) {
		const AeronConfigNode* layer = AeronConfigNode_SequenceGet(list, i);
		out->push_back(layer);
		if (const AeronConfigNode* fallback = AeronConfigNode_MapGet(layer, "fallback"))
			out->push_back(fallback);
		Mute_VariantsOf(AeronConfigNode_MapGet(layer, "variants"), out);
	}
}

/* Puts every layer of the effect, in all its variants, in `out`. */
void Mute_EffectLayers(const AeronConfigNode* effect, std::vector<const AeronConfigNode*>* out) {
	out->clear();
	Mute_LayersOf(AeronConfigNode_MapGet(effect, "layers"), out);
	Mute_VariantsOf(AeronConfigNode_MapGet(effect, "variants"), out);
}

} /* namespace */

bool EdMute_Has(const AeronConfigNode* layer) {
	for (int i = 0; i < s_muted_count; ++i)
		if (s_muted[i] == layer)
			return true;
	return false;
}

void EdMute_Toggle(const AeronConfigNode* layer) {
	for (int i = 0; i < s_muted_count; ++i)
		if (s_muted[i] == layer) {
			memmove(&s_muted[i], &s_muted[i + 1], sizeof s_muted[0] * (size_t)(s_muted_count - i - 1));
			--s_muted_count;
			return;
		}
	if (s_muted_count < MUTED_MAX)
		s_muted[s_muted_count++] = layer;
}

void EdMute_ShowOnly(const AeronConfigNode* effect, const AeronConfigNode* layer) {
	std::vector<const AeronConfigNode*> layers;
	Mute_EffectLayers(effect, &layers);
	s_muted_count = 0;
	for (const AeronConfigNode* other : layers)
		if (!XwaEffectDoc_NodeIsIn(other, layer) && !XwaEffectDoc_NodeIsIn(layer, other) &&
			s_muted_count < MUTED_MAX)
			s_muted[s_muted_count++] = other;
}

void EdMute_Clear(void) { s_muted_count = 0; }

bool EdMute_Any(void) { return s_muted_count > 0; }

void EdMute_Update(const AeronConfigNode* effect) {
	static std::vector<const AeronConfigNode*> layers;
	Mute_EffectLayers(effect, &layers);
	int kept = 0;
	for (int i = 0; i < s_muted_count; ++i)
		for (const AeronConfigNode* layer : layers)
			if (layer == s_muted[i]) {
				s_muted[kept++] = s_muted[i];
				break;
			}
	s_muted_count = kept;
	XwaEffectLayers_SetPreviewMuted(s_muted, s_muted_count);
}

void EdPreview_UpdateVariants(void) {
	/* a layer of variants on the selection's path is a list index followed by `variants` and an index */
	const AeronConfigNode* layers[16];
	int variants[16];
	int count = 0;
	const EdPath& selection = g_ed.selection;
	for (int i = 1; i + 1 < selection.count && count < 16; ++i) {
		const EdSeg& seg = selection.seg[i];
		if (seg.index >= 0 || strcmp(seg.key, "variants") != 0 || selection.seg[i - 1].index < 0 ||
			selection.seg[i + 1].index < 0)
			continue;
		EdPath layer = selection;
		layer.count = i;
		if (const AeronConfigNode* node = EdPath_Resolve(&layer)) {
			layers[count] = node;
			variants[count++] = selection.seg[i + 1].index;
		}
	}
	XwaEffectLayers_SetPreviewVariants(layers, variants, count);
}

/* ---- the controls ---- */

namespace {

/* The test craft's list: the types that can be test crafts, with a search. */
void Preview_TestCraftPopup(void) {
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
	const float s = XwaDebug_Scale();
	ImGui::SetNextItemWidth(280.0f * s);
	ImGui::InputTextWithHint("##search", "Search", search, sizeof search);
	for (char* c = search; *c; ++c)
		*c = (char)tolower((unsigned char)*c);
	ImGui::TextDisabled("It appears at the camera's target. Exit removes it.");
	if (ImGui::BeginChild("types", ImVec2(280.0f * s, 320.0f * s))) {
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
void Preview_Stage(void) {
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
	const float s = XwaDebug_Scale();
	ImGui::SetNextItemWidth(170.0f * s);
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
	Preview_TestCraftPopup();

	ImGui::SameLine();
	if (g_ed.stage == ED_STAGE_CRAFT) {
		static const char* const points[] = { "Centre", "On the hull" };
		int point = g_ed.on_hull ? 1 : 0;
		if (EdW::Combo("##point", &point, points, 2, nullptr,
					   ImGui::CalcTextSize("On the hull").x + 36.0f * s)) {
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
			ImGui::SetNextItemWidth(100.0f * s);
			ImGui::DragFloat("##move_speed", &g_ed.move_speed, fmaxf(0.5f, g_ed.move_speed * 0.01f), 1.0f,
							 5000.0f, "%.0f m/s", ImGuiSliderFlags_AlwaysClamp);
			if (ImGui::IsItemDeactivatedAfterEdit())
				g_ed.respawn = true;
			ImGui::SetItemTooltip(
				"How fast it moves. The preview restarts when it reaches the end of the line.");
			ImGui::SameLine();
		}
		ImGui::SetNextItemWidth(130.0f * s);
		ImGui::DragFloat("##source", &g_ed.source_m, fmaxf(0.05f, g_ed.source_m * 0.01f), 0.5f, 20000.0f,
						 "source %.1f m", ImGuiSliderFlags_AlwaysClamp);
		if (ImGui::IsItemDeactivatedAfterEdit())
			g_ed.respawn = true;
		ImGui::SetItemTooltip(
			"The length of what blew up, in metres. Lengths in \xC3\x97 source scale with it.");
	}
	ImGui::SameLine();
	ImGui::SetNextItemWidth(120.0f * s);
	ImGui::DragFloat("##distance", &g_ed.distance_m, fmaxf(0.5f, g_ed.distance_m * 0.01f), 1.0f, 200000.0f,
					 "camera %.0f m", ImGuiSliderFlags_AlwaysClamp);
	ImGui::SetItemTooltip(
		"How far the camera is from its target. In the view, drag to turn around the target, right-drag to "
		"move the target, scroll to zoom, and press F to frame the effect.");
}

} /* namespace */

void EdPreview_Controls(void) {
	Preview_Stage();

	const float s = XwaDebug_Scale();
	ImGui::SameLine(0.0f, 24.0f * s);
	int seed = (int)XwaEffectLayers_PreviewSeed();
	ImGui::SetNextItemWidth(100.0f * s);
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

	ImGui::SameLine(0.0f, 24.0f * s);
	if (EdW::IconButton("##play", g_ed.playing ? EdW::ICON_PAUSE : EdW::ICON_PLAY,
						g_ed.playing ? "Pause (Space)" : "Play (Space)"))
		EdPreview_TogglePlay();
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
				   ImGui::CalcTextSize("0.25\xC3\x97").x + 36.0f * s)) {
		g_ed.speed = speeds[speed];
		XwaEffectLayers_SetPreviewSpeed(g_ed.playing ? g_ed.speed : 0.0f);
	}
	ImGui::SetItemTooltip("Playback speed");
}
