/*
 * The effect editor's view: the free area between its panels, where the game's view shows. The preview is
 * placed on the ray through the area's centre, so it shows in the middle of what the panels leave. The orbit
 * camera, the framing and the outlines come with the camera's step (docs/effect_editor_plan.md, step 3).
 * Built only with the debug UI.
 */

#include "xwa_remaster/debug/effect_editor_internal.h"

#include "xwa_remaster/effect_layers.h"
#include "xwa_remaster/flight.h"

#include "aeron/asset/opt_model.h"
#include "aeron/render.h"

static ImVec2 s_center;
static bool s_has_center;

/* The point `distance_m` along the ray through the free area's centre, in the game's world. */
static bool View_CenterPoint(double world[3]) {
	XwaRemasterFlightView view;
	AeronRectI content;
	if (!s_has_center || !XwaRemasterFlight_GetMainView(&view) || !Aeron_GetContentPixelRect(&content) ||
		content.width <= 0 || content.height <= 0)
		return false;
	/* ImGui's points to the drawable's pixels, then to the render target's, which fills the content rect */
	const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
	const float x =
		(s_center.x * scale.x - (float)content.x) * (float)view.viewport.width / (float)content.width;
	const float y =
		(s_center.y * scale.y - (float)content.y) * (float)view.viewport.height / (float)content.height;
	double origin[3];
	float direction[3];
	if (!XwaRemasterFlight_PixelRay(&view, (float)view.viewport.x + x, (float)view.viewport.y + y, origin,
									direction))
		return false;
	const double distance = (double)g_ed.distance_m * (double)AERON_OPT_UNITS_PER_METER;
	for (int i = 0; i < 3; ++i)
		world[i] = origin[i] + (double)direction[i] * distance;
	return true;
}

void EdView_SpawnPreview(void) {
	const int index = XwaEffects_Find(g_ed.effect);
	const XwaEffect* effect = XwaEffects_Effect(index);
	if (!effect || effect->variant_count < 1) {
		XwaEffectLayers_StopPreview();
		return;
	}
	XwaEffectPreview preview = {};
	preview.effect = index;
	preview.variant = g_ed.variant < effect->variant_count ? g_ed.variant : 0;
	preview.source_m = g_ed.source_m;
	preview.distance_m = g_ed.distance_m;
	preview.new_seed = g_ed.new_seed;
	preview.speed = g_ed.playing ? g_ed.speed : 0.0f;
	preview.has_world = View_CenterPoint(preview.world);
	XwaEffectLayers_SpawnPreview(&preview);
}

void EdView_Draw(ImVec2 min, ImVec2 max) {
	/* the area takes the clicks, so they don't reach the windows behind it */
	ImGui::SetCursorScreenPos(min);
	ImGui::InvisibleButton("##view", ImVec2(max.x - min.x > 1.0f ? max.x - min.x : 1.0f,
											max.y - min.y > 1.0f ? max.y - min.y : 1.0f));
	s_center = ImVec2((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);
	s_has_center = true;
	if (g_ed.respawn && !ImGui::IsAnyItemActive()) {
		g_ed.respawn = false;
		EdView_SpawnPreview();
	}
	/* an effect whose name the preview doesn't know any more, after a rename or an undo */
	if (g_ed.effect[0] && !XwaEffectLayers_PreviewShowing() && XwaEffects_Find(g_ed.effect) >= 0) {
		const XwaEffect* effect = XwaEffects_Effect(XwaEffects_Find(g_ed.effect));
		if (effect && effect->variant_count > 0)
			g_ed.respawn = true;
	}
	if (!XwaEffectLayers_PreviewShowing()) {
		const char* text = !g_ed.effect[0]                    ? "Open an effect in the library."
						   : XwaEffects_Find(g_ed.effect) < 0 ? "The effect has a problem, so it isn't drawn."
															  : "The effect has no layers to show.";
		const ImVec2 size = ImGui::CalcTextSize(text);
		ImGui::GetWindowDrawList()->AddText(ImVec2(s_center.x - size.x * 0.5f, s_center.y - size.y * 0.5f),
											IM_COL32(220, 220, 220, 200), text);
	}
}
