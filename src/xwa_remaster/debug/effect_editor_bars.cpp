/*
 * The time axis of the effect editor's timeline. Each layer has a bar, made from the preview's copies of that
 * layer. Above the rows, a ruler shows the time, and clicking or dragging on it moves the preview to that
 * time. A playhead marks the preview's time. The bars show the preview's current run, so they change with its
 * seed when a layer has random delays or counts.
 */

#include "xwa_remaster/debug/effect_editor_internal.h"

#include "xwa_remaster/effect_layers.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace {

const int COPIES_MAX = 512;

/* A layer's bar goes from its first copy's start to its last copy's end. A lighter tail follows for what
   lives on after that: particles after their emitter stops, or a ribbon's points. An end is INFINITY when the
   layer plays as long as an explosion that never ends. */
struct Bar {
	const AeronConfigNode* layer;
	float start_s, end_s, tail_end_s;
	int copies;
};

/* A copy's start, for the ticks of a layer with several copies. */
struct Start {
	const AeronConfigNode* layer;
	float t;
};

struct Axis {
	bool shown;            /* a preview is shown */
	float t;               /* the preview's time */
	float explosion_end_s; /* INFINITY when the effect only loops */
	float length_s;        /* the time at the right end */
	float x0, x1;          /* where the axis is on screen */
	float scrubbed_t;      /* the time that the last scrub moved the preview to */
};

Bar s_bars[COPIES_MAX];
int s_bar_count;
Start s_starts[COPIES_MAX];
int s_start_count;
Axis s_axis;

/* Returns the x on screen of time `t`. An infinite time is at the right end. */
float X(float t) {
	if (!std::isfinite(t))
		return s_axis.x1;
	return s_axis.x0 + (s_axis.x1 - s_axis.x0) * std::min(std::max(t / s_axis.length_s, 0.0f), 1.0f);
}

/* Returns the time at `x` on screen. */
float TimeAt(float x) {
	return s_axis.length_s * std::min(std::max((x - s_axis.x0) / (s_axis.x1 - s_axis.x0), 0.0f), 1.0f);
}

/* Returns the bar of `layer`, or NULL when the preview has no copies of it. */
Bar* BarOf(const AeronConfigNode* layer) {
	for (int i = 0; i < s_bar_count; ++i)
		if (s_bars[i].layer == layer)
			return &s_bars[i];
	return nullptr;
}

/* Returns the time between the ruler's labels: the shortest step of this list that keeps them at least
   `min_px` apart. */
float RulerStep(float min_px) {
	static const float steps[] = { 0.01f, 0.02f, 0.05f, 0.1f,  0.2f,  0.5f,  1.0f,
								   2.0f,  5.0f,  10.0f, 20.0f, 30.0f, 60.0f, 120.0f };
	const float px_per_s = (s_axis.x1 - s_axis.x0) / s_axis.length_s;
	for (float step : steps)
		if (step * px_per_s >= min_px)
			return step;
	return steps[sizeof steps / sizeof steps[0] - 1];
}

/* Draws a vertical dashed line. */
void Dashes(ImDrawList* list, float x, float y0, float y1, ImU32 color) {
	const float s = XwaDebug_Scale();
	for (float y = y0; y < y1; y += 6.0f * s)
		list->AddLine(ImVec2(x, y), ImVec2(x, std::min(y + 3.0f * s, y1)), color, s);
}

const ImU32 PLAYHEAD_COLOR = IM_COL32(255, 255, 255, 220);
const ImU32 END_COLOR = IM_COL32(200, 200, 210, 150);

} /* namespace */

void EdBars_Update(float x0, float x1) {
	s_bar_count = s_start_count = 0;
	s_axis.x0 = x0;
	s_axis.x1 = std::max(x1, x0 + 1.0f);
	XwaEffectPreviewState state;
	s_axis.shown = XwaEffectLayers_PreviewState(&state) != 0;
	s_axis.t = s_axis.shown ? state.t : 0.0f;
	s_axis.explosion_end_s = s_axis.shown ? state.explosion_end_s : INFINITY;
	static XwaEffectPreviewCopy copies[COPIES_MAX];
	const int count = s_axis.shown ? XwaEffectLayers_PreviewCopies(copies, COPIES_MAX) : 0;
	float latest = std::isfinite(s_axis.explosion_end_s) ? s_axis.explosion_end_s : 0.0f;
	for (int k = 0; k < count; ++k) {
		const XwaEffectPreviewCopy& copy = copies[k];
		const XwaEffectLayer* layer = XwaEffects_Layer(copy.layer);
		/* skip the copy that draws a volume's own flipbook in place of the volume: it has the volume's
		   times and no row of its own */
		if (!layer || !layer->node || copy.kind != layer->kind)
			continue;
		/* a copy without an end, or that doesn't linger, ends with the explosion */
		float end = copy.end_s;
		if (!std::isfinite(end) || !copy.linger)
			end = std::min(end, s_axis.explosion_end_s);
		end = std::max(end, copy.delay_s);
		const float tail = copy.kind == XWA_EFFECT_LAYER_PARTICLES ? end + copy.particle_life_s
						   : copy.kind == XWA_EFFECT_LAYER_RIBBON  ? end + copy.point_life_s
																   : end;
		Bar* bar = BarOf(layer->node);
		if (!bar) {
			bar = &s_bars[s_bar_count++];
			*bar = { layer->node, copy.delay_s, end, tail, 0 };
		}
		bar->start_s = std::min(bar->start_s, copy.delay_s);
		bar->end_s = std::max(bar->end_s, end);
		bar->tail_end_s = std::max(bar->tail_end_s, tail);
		++bar->copies;
		s_starts[s_start_count++] = { layer->node, copy.delay_s };
		if (std::isfinite(tail))
			latest = std::max(latest, tail);
	}
	/* The axis reaches at least the preview's time, with no margin past it: a margin would make a drag at the
	   right end of the ruler grow the axis on every frame. */
	s_axis.length_s = std::max(std::max(1.1f * latest, 1.0f), s_axis.t);
}

void EdBars_Ruler(ImVec2 min, ImVec2 max) {
	ImDrawList* list = ImGui::GetWindowDrawList();
	ImGui::SetCursorScreenPos(min);
	ImGui::InvisibleButton("##ruler", ImVec2(std::max(max.x - min.x, 1.0f), std::max(max.y - min.y, 1.0f)));
	if (ImGui::IsItemActive() && s_axis.shown) {
		/* a seek back starts the preview again, so it only seeks when the time changes */
		const float t = TimeAt(ImGui::GetIO().MousePos.x);
		if (ImGui::IsItemActivated() || t != s_axis.scrubbed_t) {
			EdPreview_SeekTo(t);
			s_axis.scrubbed_t = t;
		}
	}
	ImGui::SetItemTooltip(
		"Click or drag to see the effect at that time. \xE2\x86\x90 and \xE2\x86\x92 step through it.");
	list->AddRectFilled(min, max, IM_COL32(34, 37, 43, 255));

	/* the labels, and a shorter tick halfway between them */
	const float s = XwaDebug_Scale();
	const float step = RulerStep(64.0f * s);
	const ImU32 tick = ImGui::GetColorU32(ImGuiCol_TextDisabled);
	for (int i = 0;; ++i) {
		const float t = step * (float)i;
		if (t > s_axis.length_s)
			break;
		const float x = X(t), half = X(t + 0.5f * step);
		list->AddLine(ImVec2(x, max.y - 7.0f * s), ImVec2(x, max.y), tick, s);
		if (t + 0.5f * step <= s_axis.length_s)
			list->AddLine(ImVec2(half, max.y - 4.0f * s), ImVec2(half, max.y), tick, s);
		char label[16];
		if (i == 0)
			snprintf(label, sizeof label, "0 s");
		else
			snprintf(label, sizeof label, step < 0.1f ? "%.2f" : step < 1.0f ? "%.1f" : "%.0f", (double)t);
		if (x + ImGui::CalcTextSize(label).x + 3.0f * s <= max.x)
			list->AddText(ImVec2(x + 3.0f * s, min.y + 1.0f * s), tick, label);
	}
	if (!s_axis.shown)
		return;
	if (std::isfinite(s_axis.explosion_end_s) && s_axis.explosion_end_s <= s_axis.length_s)
		Dashes(list, X(s_axis.explosion_end_s), min.y, max.y, END_COLOR);
	/* the playhead: a marker on the ruler, with a line down from it */
	const float x = X(s_axis.t);
	list->AddTriangleFilled(ImVec2(x - 5.0f * s, min.y), ImVec2(x + 5.0f * s, min.y),
							ImVec2(x, min.y + 7.0f * s), PLAYHEAD_COLOR);
	list->AddLine(ImVec2(x, min.y), ImVec2(x, max.y), PLAYHEAD_COLOR, s);
}

void EdBars_Row(const AeronConfigNode* layer, float y0, float y1, ImU32 color) {
	const Bar* bar = BarOf(layer);
	if (!bar)
		return;
	ImDrawList* list = ImGui::GetWindowDrawList();
	const float s = XwaDebug_Scale();
	const float top = y0 + 2.0f * s, bottom = y1 - 2.0f * s;
	const float start = X(bar->start_s), end = std::max(X(bar->end_s), start + 2.0f * s);
	const ImU32 rgb = color & 0x00ffffffu;
	if (bar->tail_end_s > bar->end_s)
		list->AddRectFilled(ImVec2(end, top + 3.0f * s),
							ImVec2(std::max(X(bar->tail_end_s), end), bottom - 3.0f * s), rgb | 0x50000000u,
							2.0f * s);
	list->AddRectFilled(ImVec2(start, top), ImVec2(end, bottom), rgb | 0xc0000000u, 2.0f * s);
	if (bar->copies < 2)
		return;
	/* a tick at each copy's start, so random delays show */
	for (int i = 0; i < s_start_count; ++i)
		if (s_starts[i].layer == layer) {
			const float x = X(s_starts[i].t);
			list->AddLine(ImVec2(x, top - 1.0f * s), ImVec2(x, bottom + 1.0f * s),
						  IM_COL32(255, 255, 255, 170), s);
		}
}

void EdBars_Lines(float y0, float y1) {
	if (!s_axis.shown)
		return;
	ImDrawList* list = ImGui::GetWindowDrawList();
	if (std::isfinite(s_axis.explosion_end_s) && s_axis.explosion_end_s <= s_axis.length_s) {
		const float x = X(s_axis.explosion_end_s);
		Dashes(list, x, y0, y1, END_COLOR);
		const char* label = "explosion ends";
		const ImVec2 size = ImGui::CalcTextSize(label);
		const float s = XwaDebug_Scale();
		if (x + 4.0f * s + size.x <= s_axis.x1)
			list->AddText(ImVec2(x + 4.0f * s, y1 - size.y - 2.0f * s), END_COLOR, label);
	}
	const float x = X(s_axis.t);
	list->AddLine(ImVec2(x, y0), ImVec2(x, y1), PLAYHEAD_COLOR, XwaDebug_Scale());
}
