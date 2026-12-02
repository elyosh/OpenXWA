/*
 * The effect editor's view: the free area between its panels, where the game's view shows
 * (docs/effect_editor_plan.md, 7 and 10.3).
 *
 * The camera orbits a target. It's a head pose relative to the game camera (XwaEffectEditor_SetViewPose), so
 * the flight view needs no camera of its own. The camera doesn't look straight at its target: it turns so
 * that the target shows at the centre of the free area, not of the screen. When the editor opens, the target
 * is on the ray through the free area's centre and the camera is the game camera, so the view doesn't jump.
 *
 * The view also draws a circle around each copy of the selected layer, shows the player's craft once the
 * camera is outside it, and gives the preview its stage. Built only with the debug UI.
 */

#include "xwa_remaster/debug/effect_editor_internal.h"

#include "xwa_remaster/effect_editor_mode.h"
#include "xwa_remaster/effect_layers.h"
#include "xwa_remaster/flight.h"
#include "xwa_runtime/models/effect_records.h"
#include "xwa_runtime/models/names.h"
#include "xwa_runtime/runtime/test_craft.h"
#include "xwa_runtime/snapshot/snapshot.h"

#include "xwa/assets/object_type_info.h"

#include "aeron/asset/opt_model.h"
#include "aeron/render.h"
#include "aeron/scene/view_rig.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {

/* The camera's target, and its turn around it, from `base`: the rows of a camera that looks at the target
   from the game camera, when the editor opened. The distance is g_ed.distance_m. */
struct Orbit {
	bool ready;
	double target[3];
	float yaw, pitch;
	float base[9];
};

Orbit s_orbit;
/* the free area, in points */
ImVec2 s_min, s_max;
bool s_has_area;
/* The target moves to the preview once it shows on its new stage: on a frame after the one that spawned it,
   as the renderer starts a preview on its next frame. */
bool s_follow;
int s_spawn_frame;

/* ---- vectors and rows ---- */

float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

void Cross(const float a[3], const float b[3], float out[3]) {
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

void Normalize(float v[3]) {
	const float length = sqrtf(Dot(v, v));
	if (length > 0.0f)
		for (int i = 0; i < 3; ++i)
			v[i] /= length;
}

/* A camera's world-to-eye rows (right, down and forward in the world) from its quaternion (w, x, y, z). */
void Rows(const float q[4], float m[9]) {
	const float w = q[0], x = q[1], y = q[2], z = q[3];
	m[0] = 1.0f - 2.0f * (y * y + z * z);
	m[1] = 2.0f * (x * y - w * z);
	m[2] = 2.0f * (x * z + w * y);
	m[3] = 2.0f * (x * y + w * z);
	m[4] = 1.0f - 2.0f * (x * x + z * z);
	m[5] = 2.0f * (y * z - w * x);
	m[6] = 2.0f * (x * z - w * y);
	m[7] = 2.0f * (y * z + w * x);
	m[8] = 1.0f - 2.0f * (x * x + y * y);
}

/* The quaternion (x, y, z, w) of rotation `m`, as AeronViewPose_Rotation makes rotations from them. */
void Quaternion(const float m[9], float q[4]) {
	const float trace = m[0] + m[4] + m[8];
	float x, y, z, w;
	if (trace > 0.0f) {
		const float s = sqrtf(trace + 1.0f) * 2.0f;
		w = 0.25f * s, x = (m[7] - m[5]) / s, y = (m[2] - m[6]) / s, z = (m[3] - m[1]) / s;
	} else if (m[0] > m[4] && m[0] > m[8]) {
		const float s = sqrtf(1.0f + m[0] - m[4] - m[8]) * 2.0f;
		w = (m[7] - m[5]) / s, x = 0.25f * s, y = (m[1] + m[3]) / s, z = (m[2] + m[6]) / s;
	} else if (m[4] > m[8]) {
		const float s = sqrtf(1.0f + m[4] - m[0] - m[8]) * 2.0f;
		w = (m[2] - m[6]) / s, x = (m[1] + m[3]) / s, y = 0.25f * s, z = (m[5] + m[7]) / s;
	} else {
		const float s = sqrtf(1.0f + m[8] - m[0] - m[4]) * 2.0f;
		w = (m[3] - m[1]) / s, x = (m[2] + m[6]) / s, y = (m[5] + m[7]) / s, z = 0.25f * s;
	}
	q[0] = x, q[1] = y, q[2] = z, q[3] = w;
}

/* a = b * c, for rows */
void Multiply(const float b[9], const float c[9], float a[9]) {
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j)
			a[3 * i + j] = b[3 * i] * c[j] + b[3 * i + 1] * c[3 + j] + b[3 * i + 2] * c[6 + j];
}

void Transpose(const float m[9], float t[9]) {
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j)
			t[3 * i + j] = m[3 * j + i];
}

/* A view's camera in the game's world. */
void CameraWorld(const XwaRemasterFlightView& view, double out[3]) {
	for (int i = 0; i < 3; ++i)
		out[i] = (double)view.origin_world[i] + (double)view.camera.pos[i];
}

/* ---- points and pixels ---- */

/* ImGui's points to the main view's pixels: points to the drawable's pixels, then to the render target's,
   which fills the content rect. */
bool ToPixel(const XwaRemasterFlightView& view, ImVec2 point, float* x, float* y) {
	AeronRectI content;
	if (!Aeron_GetContentPixelRect(&content) || content.width <= 0 || content.height <= 0)
		return false;
	const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
	*x = (float)view.viewport.x +
		 (point.x * scale.x - (float)content.x) * (float)view.viewport.width / (float)content.width;
	*y = (float)view.viewport.y +
		 (point.y * scale.y - (float)content.y) * (float)view.viewport.height / (float)content.height;
	return true;
}

bool ToPoint(const XwaRemasterFlightView& view, float x, float y, ImVec2* point) {
	AeronRectI content;
	if (!Aeron_GetContentPixelRect(&content) || view.viewport.width <= 0 || view.viewport.height <= 0)
		return false;
	const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
	point->x = ((x - (float)view.viewport.x) * (float)content.width / (float)view.viewport.width +
				(float)content.x) /
			   scale.x;
	point->y = ((y - (float)view.viewport.y) * (float)content.height / (float)view.viewport.height +
				(float)content.y) /
			   scale.y;
	return true;
}

/* The direction through `point` in the eye space of `view` (x right, y down, z forward), with z = 1, as
   XwaRemasterFlight_PixelRay finds it. It comes from the view's projection only, not from where the view
   looks, so the camera's pose, which is worked out from it, stays the same from frame to frame while the
   camera doesn't move. */
bool EyeDirection(const XwaRemasterFlightView& view, ImVec2 point, float out[3]) {
	float x, y;
	if (view.viewport.width <= 0 || view.viewport.height <= 0 || !ToPixel(view, point, &x, &y))
		return false;
	const float ndc_x = 2.0f * (x - (float)view.viewport.x) / (float)view.viewport.width - 1.0f;
	const float ndc_y = 1.0f - 2.0f * (y - (float)view.viewport.y) / (float)view.viewport.height;
	out[0] = (ndc_x - view.camera.proj_x_offset) * tanf(view.camera.h_half_rad);
	out[1] = -(ndc_y - view.camera.proj_y_offset) * tanf(view.camera.v_half_rad);
	out[2] = 1.0f;
	return true;
}

/* The turn from a camera that looks at the target to one that shows it at the free area's centre: its columns
   are the new right, down and forward, in the eye space of the camera that looks at the target. */
bool Framing(const XwaRemasterFlightView& view, float q[9]) {
	float e[3];
	const ImVec2 center((s_min.x + s_max.x) * 0.5f, (s_min.y + s_max.y) * 0.5f);
	if (!s_has_area || !EyeDirection(view, center, e))
		return false;
	Normalize(e);
	/* right' = y x e, down' = e x right' */
	float right[3] = { e[2], 0.0f, -e[0] }, down[3];
	Normalize(right);
	Cross(e, right, down);
	for (int i = 0; i < 3; ++i)
		q[3 * i] = right[i], q[3 * i + 1] = down[i], q[3 * i + 2] = e[i];
	return true;
}

/* ---- the orbit ---- */

/* The rows of the camera that looks at the target, from the orbit's turn. */
void LookRows(float out[9]) {
	const float cy = cosf(s_orbit.yaw), sy = sinf(s_orbit.yaw), cp = cosf(s_orbit.pitch),
				sp = sinf(s_orbit.pitch);
	/* in the axes of `base`: x right, y down, z forward */
	const float f[3] = { sy * cp, -sp, cy * cp };
	const float r[3] = { cy, 0.0f, -sy };
	float d[3];
	Cross(f, r, d);
	const float* vectors[3] = { r, d, f };
	for (int row = 0; row < 3; ++row)
		for (int i = 0; i < 3; ++i)
			out[3 * row + i] = vectors[row][0] * s_orbit.base[i] + vectors[row][1] * s_orbit.base[3 + i] +
							   vectors[row][2] * s_orbit.base[6 + i];
}

/* The editor's camera: its rows and its place in the world. */
bool Camera(const XwaRemasterFlightView& view, float rows[9], double world[3]) {
	float q[9], look[9];
	if (!s_orbit.ready || !Framing(view, q))
		return false;
	LookRows(look);
	Multiply(q, look, rows);
	const double distance = (double)g_ed.distance_m * (double)AERON_OPT_UNITS_PER_METER;
	for (int i = 0; i < 3; ++i)
		world[i] = s_orbit.target[i] - (double)look[6 + i] * distance;
	return true;
}

/* Starts the orbit at the game camera, with its target on the ray through the free area's centre. */
bool StartOrbit(void) {
	XwaRemasterFlightView seat;
	float q[9], qt[9], seat_rows[9], e[3];
	const ImVec2 center((s_min.x + s_max.x) * 0.5f, (s_min.y + s_max.y) * 0.5f);
	if (!s_has_area || !XwaRemasterFlight_GetSeatView(&seat) || !Framing(seat, q) ||
		!EyeDirection(seat, center, e))
		return false;
	Rows(seat.camera.ori, seat_rows);
	Transpose(q, qt);
	Multiply(qt, seat_rows, s_orbit.base);
	Normalize(e);
	double camera[3];
	CameraWorld(seat, camera);
	const double distance = (double)g_ed.distance_m * (double)AERON_OPT_UNITS_PER_METER;
	for (int i = 0; i < 3; ++i) {
		const float direction = seat_rows[i] * e[0] + seat_rows[3 + i] * e[1] + seat_rows[6 + i] * e[2];
		s_orbit.target[i] = camera[i] + (double)direction * distance;
	}
	s_orbit.yaw = s_orbit.pitch = 0.0f;
	s_orbit.ready = true;
	memcpy(g_ed.front_world, s_orbit.target, sizeof g_ed.front_world);
	return true;
}

/* Gives the flight view the camera as a head pose: its place and turn relative to the game camera. */
void UpdatePose(void) {
	XwaRemasterFlightView seat, view;
	float rows[9], seat_rows[9];
	double world[3], seat_world[3];
	if (!XwaRemasterFlight_GetSeatView(&seat) || !XwaRemasterFlight_GetMainView(&view) ||
		!Camera(view, rows, world))
		return;
	Rows(seat.camera.ori, seat_rows);
	CameraWorld(seat, seat_world);
	AeronViewPose pose;
	/* AeronViewPose_ComposeCamera, the other way: the place in the seat's eye space, Y and Z negated */
	float offset[3];
	for (int i = 0; i < 3; ++i)
		offset[i] = (float)(world[i] - seat_world[i]);
	pose.position_m[0] = Dot(seat_rows, offset) / AERON_OPT_UNITS_PER_METER;
	pose.position_m[1] = -Dot(seat_rows + 3, offset) / AERON_OPT_UNITS_PER_METER;
	pose.position_m[2] = -Dot(seat_rows + 6, offset) / AERON_OPT_UNITS_PER_METER;
	/* the turn: F * seat * view^T * F, with F negating Y and Z */
	float rt[9], turn[9];
	Transpose(rows, rt);
	Multiply(seat_rows, rt, turn);
	static const float flip[3] = { 1.0f, -1.0f, -1.0f };
	for (int i = 0; i < 3; ++i)
		for (int j = 0; j < 3; ++j)
			turn[3 * i + j] *= flip[i] * flip[j];
	Quaternion(turn, pose.orientation);
	XwaEffectEditor_SetViewPose(&pose);

	/* the craft that the camera sits in shows once the camera is farther from its centre than its length */
	const XwaSnapshot* snap = XwaSnapshot_Current();
	bool shows = false;
	if (snap && snap->flight_camera_valid) {
		const XwaFlightCamera& cam = snap->flight_camera;
		const int32_t slot = cam.in_hangar ? cam.player_obj_idx : cam.focus_obj_idx;
		const XwaFlightObject* craft =
			slot >= 0 ? XwaSnapshot_FlightObjectAtSlot(snap, (uint32_t)slot) : nullptr;
		if (craft && craft->object_type < OBJ_Count) {
			double d2 = 0.0;
			for (int i = 0; i < 3; ++i)
				d2 += (world[i] - (double)craft->world_pos[i]) * (world[i] - (double)craft->world_pos[i]);
			shows = sqrt(d2) > (double)g_objectTypes[craft->object_type].maxBoundsExtent;
		}
	}
	XwaRemasterFlight_SetEditorShowsCraft(shows);
}

/* Moves the target, and sets the distance when `distance_m` is above 0. A jump: the upscaler's history starts
   again. */
void MoveTarget(const double world[3], float distance_m) {
	memcpy(s_orbit.target, world, sizeof s_orbit.target);
	if (distance_m > 0.0f)
		g_ed.distance_m = std::min(std::max(distance_m, 1.0f), 200000.0f);
	XwaRemasterFlight_ResetUpscalerHistory();
}

/* The distance at which something `radius_m` round fills the free area. */
float FitDistance(float radius_m) {
	XwaRemasterFlightView view;
	float tan_half = 0.5f;
	if (XwaRemasterFlight_GetMainView(&view) && s_has_area && view.viewport.height > 0) {
		/* the free area's height, as a share of the view's */
		float y0, y1, x;
		if (ToPixel(view, s_min, &x, &y0) && ToPixel(view, s_max, &x, &y1))
			tan_half = tanf(view.camera.v_half_rad) * fabsf(y1 - y0) / (float)view.viewport.height;
	}
	return 1.3f * std::max(radius_m, 1.0f) / std::max(tan_half, 0.05f);
}

} /* namespace */

float EdView_CraftLength(int slot) {
	const XwaSnapshot* snap = XwaSnapshot_Current();
	const XwaFlightObject* craft =
		snap && slot >= 0 ? XwaSnapshot_FlightObjectAtSlot(snap, (uint32_t)slot) : nullptr;
	return craft && craft->object_type < OBJ_Count
			   ? (float)g_objectTypes[craft->object_type].maxBoundsExtent / AERON_OPT_UNITS_PER_METER
			   : 0.0f;
}

namespace {

/* ---- the controls ---- */

void Controls(void) {
	XwaRemasterFlightView view;
	float rows[9];
	double world[3];
	const ImGuiIO& io = ImGui::GetIO();
	if (!XwaRemasterFlight_GetMainView(&view) || !Camera(view, rows, world))
		return;
	const bool left = ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f);
	const bool right = ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f);
	if (left) {
		/* turn around the target: the drag turns the world with the mouse */
		s_orbit.yaw += io.MouseDelta.x * 0.006f;
		s_orbit.pitch = std::min(std::max(s_orbit.pitch - io.MouseDelta.y * 0.006f, -1.55f), 1.55f);
	} else if (right && view.viewport.height > 0) {
		/* move the target across the view: the world follows the mouse */
		float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
		ToPixel(view, ImVec2(0.0f, 0.0f), &x0, &y0);
		ToPixel(view, io.MouseDelta, &x1, &y1);
		const double units_per_pixel = (double)g_ed.distance_m * (double)AERON_OPT_UNITS_PER_METER * 2.0 *
									   tan((double)view.camera.v_half_rad) / (double)view.viewport.height;
		for (int i = 0; i < 3; ++i)
			s_orbit.target[i] -=
				((double)(x1 - x0) * rows[i] + (double)(y1 - y0) * rows[3 + i]) * units_per_pixel;
	}
	if (ImGui::IsItemHovered() && io.MouseWheel != 0.0f)
		g_ed.distance_m = std::min(std::max(g_ed.distance_m * powf(1.15f, -io.MouseWheel), 1.0f), 200000.0f);
	if (!io.WantTextInput && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) &&
		ImGui::Shortcut(ImGuiKey_F, ImGuiInputFlags_RouteGlobal))
		EdView_Frame();
}

/* ---- the outlines ---- */

/* Whether copies of `layer` are copies of what's selected: the selected layer, or a layer in the selected
   variant or layer of variants. */
bool CopyIsSelected(const XwaEffectLayer* layer, const AeronConfigNode* selected) {
	return layer && layer->node && selected && XwaEffectDoc_NodeIsIn(layer->node, selected);
}

void Outlines(void) {
	const EdSelKind kind = EdPath_Kind(&g_ed.selection);
	if (kind != ED_SEL_LAYER && kind != ED_SEL_VARIANT)
		return;
	const AeronConfigNode* selected = EdPath_Resolve(&g_ed.selection);
	XwaRemasterFlightView view;
	if (!selected || !XwaRemasterFlight_GetMainView(&view))
		return;
	float rows[9];
	Rows(view.camera.ori, rows);
	static XwaEffectPreviewCopy copies[512];
	const int count = XwaEffectLayers_PreviewCopies(copies, 512);
	ImDrawList* list = ImGui::GetWindowDrawList();
	list->PushClipRect(s_min, s_max, true);
	for (int k = 0; k < count; ++k) {
		const XwaEffectPreviewCopy& copy = copies[k];
		const XwaEffectLayer* layer = XwaEffects_Layer(copy.layer);
		if (!CopyIsSelected(layer, selected))
			continue;
		const float radius = 0.5f * std::max(copy.size_m, copy.size_end_m) * AERON_OPT_UNITS_PER_METER;
		float local[3], edge[3];
		for (int i = 0; i < 3; ++i) {
			local[i] = (float)(copy.world[i] - (double)view.origin_world[i]);
			edge[i] = local[i] + rows[i] * radius;
		}
		float x, y, ex, ey;
		ImVec2 center, side;
		if (!XwaRemasterFlight_ProjectLocal(&view, local, &x, &y, nullptr) ||
			!XwaRemasterFlight_ProjectLocal(&view, edge, &ex, &ey, nullptr) ||
			!ToPoint(view, x, y, &center) || !ToPoint(view, ex, ey, &side))
			continue;
		const float r = std::max(hypotf(side.x - center.x, side.y - center.y), 4.0f);
		const ImU32 color = (Ed_KindColor(copy.kind) & 0x00ffffffu) | 0xd0000000u;
		list->AddCircle(center, r, color, 0, 1.5f);
		list->AddCircleFilled(center, 2.0f, color);
	}
	list->PopClipRect();
}

/* ---- the stage ---- */

/* Whether the craft of the stage is still there. */
bool StageCraftThere(void) {
	const XwaSnapshot* snap = XwaSnapshot_Current();
	const XwaFlightObject* craft = snap && g_ed.craft_slot >= 0
									   ? XwaSnapshot_FlightObjectAtSlot(snap, (uint32_t)g_ed.craft_slot)
									   : nullptr;
	return craft && craft->has_mobj && craft->signature == g_ed.craft_signature &&
		   craft->render_region == snap->flight_camera.region;
}

} /* namespace */

const char* Ed_TypeName(int object_type, char* buffer, size_t size) {
	const char* name = XwaNames_Name(&g_xwaObjectTypeNames, object_type);
	if (name)
		return name;
	snprintf(buffer, size, "type %d", object_type);
	return buffer;
}

void EdView_Reset(void) {
	s_orbit.ready = false;
	s_follow = false;
	g_ed.stage = ED_STAGE_FRONT;
	g_ed.craft_slot = -1;
}

int EdView_Crafts(EdCraft* out, int max) {
	const XwaSnapshot* snap = XwaSnapshot_Current();
	XwaRemasterFlightView view;
	if (!snap || !snap->flight_camera_valid || !XwaRemasterFlight_GetMainView(&view))
		return 0;
	double camera[3];
	CameraWorld(view, camera);
	int count = 0;
	for (uint32_t i = 0; i < snap->flight_object_count && count < max; ++i) {
		const XwaFlightObject& f = snap->flight_objects[i];
		if (!f.has_craft || !f.has_mobj || f.render_region != snap->flight_camera.region ||
			f.genus == XWA_SNAP_GENUS_EXPLOSION)
			continue;
		double d2 = 0.0;
		for (int a = 0; a < 3; ++a)
			d2 += ((double)f.world_pos[a] - camera[a]) * ((double)f.world_pos[a] - camera[a]);
		EdCraft& craft = out[count++];
		craft.slot = f.slot;
		craft.object_type = f.object_type;
		craft.distance_m = (float)(sqrt(d2) / (double)AERON_OPT_UNITS_PER_METER);
		craft.player = (int32_t)f.slot == snap->flight_camera.player_obj_idx;
		craft.test = (int)f.slot == XwaTestCraft_Slot();
	}
	std::sort(out, out + count,
			  [](const EdCraft& a, const EdCraft& b) { return a.distance_m < b.distance_m; });
	return count;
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
	s_spawn_frame = ImGui::GetFrameCount();
	if (g_ed.stage == ED_STAGE_CRAFT && StageCraftThere()) {
		/* the craft's record, as a hit on it has it */
		preview.has_source = 1;
		memset(&preview.source, 0, sizeof preview.source);
		XwaEffectRecords_SetSource(&preview.source, (uint32_t)g_ed.craft_slot);
		preview.source.scale = XwaEffects_ModelScale(preview.source.source_type);
		preview.on_hull = g_ed.on_hull;
		preview.hull_seed = g_ed.hull_seed;
	} else if (g_ed.stage == ED_STAGE_MOVING) {
		preview.moving = 1;
		memcpy(preview.path_start, g_ed.path_start, sizeof preview.path_start);
		memcpy(preview.path_end, g_ed.path_end, sizeof preview.path_end);
		memcpy(preview.path_up, g_ed.path_up, sizeof preview.path_up);
		preview.speed_mps = g_ed.move_speed;
	} else {
		g_ed.stage = ED_STAGE_FRONT;
		preview.has_world = s_orbit.ready;
		memcpy(preview.world, g_ed.front_world, sizeof preview.world);
	}
	XwaEffectLayers_SpawnPreview(&preview);
}

void EdView_StageFront(void) {
	if (!s_orbit.ready)
		return;
	g_ed.stage = ED_STAGE_FRONT;
	memcpy(g_ed.front_world, s_orbit.target, sizeof g_ed.front_world);
	g_ed.respawn = true;
}

void EdView_StageCraft(int slot) {
	const XwaSnapshot* snap = XwaSnapshot_Current();
	const XwaFlightObject* craft =
		snap && slot >= 0 ? XwaSnapshot_FlightObjectAtSlot(snap, (uint32_t)slot) : nullptr;
	if (!craft || !s_orbit.ready)
		return;
	g_ed.stage = ED_STAGE_CRAFT;
	g_ed.craft_slot = slot;
	g_ed.craft_signature = craft->signature;
	g_ed.respawn = true;
	const double world[3] = { (double)craft->world_pos[0], (double)craft->world_pos[1],
							  (double)craft->world_pos[2] };
	MoveTarget(world, FitDistance(0.5f * EdView_CraftLength(slot)));
	/* on the hull, the effect is off the centre: the target follows it once it shows */
	s_follow = g_ed.on_hull;
}

void EdView_FollowPreview(void) {
	s_follow = true;
	g_ed.respawn = true;
}

void EdView_StageMoving(void) {
	XwaRemasterFlightView view;
	float rows[9], left[3], center[3], right[3];
	double world[3];
	const float middle = (s_min.y + s_max.y) * 0.5f;
	if (!XwaRemasterFlight_GetMainView(&view) || !Camera(view, rows, world) ||
		!EyeDirection(view, ImVec2(s_min.x, middle), left) ||
		!EyeDirection(view, ImVec2((s_min.x + s_max.x) * 0.5f, middle), center) ||
		!EyeDirection(view, ImVec2(s_max.x, middle), right))
		return;
	/* A line through the target along the camera's right axis, from the free area's left edge to its right
	   edge. The target is along `center` at the camera's distance; a point s along the line from it is along
	   the eye direction whose x is center.x + s / depth. */
	const double depth =
		(double)g_ed.distance_m * (double)AERON_OPT_UNITS_PER_METER / sqrt((double)Dot(center, center));
	const double to_left = 0.9 * depth * (double)(center[0] - left[0]);
	const double to_right = 0.9 * depth * (double)(right[0] - center[0]);
	for (int i = 0; i < 3; ++i) {
		g_ed.path_start[i] = s_orbit.target[i] - (double)rows[i] * to_left;
		g_ed.path_end[i] = s_orbit.target[i] + (double)rows[i] * to_right;
		g_ed.path_up[i] = -rows[3 + i];
	}
	g_ed.stage = ED_STAGE_MOVING;
	g_ed.respawn = true;
}

void EdView_MakeTestCraft(int object_type) {
	XwaRemasterFlightView view;
	float rows[9];
	double world[3];
	const XwaSnapshot* snap = XwaSnapshot_Current();
	if (!snap || !snap->flight_camera_valid || !XwaRemasterFlight_GetMainView(&view) ||
		!Camera(view, rows, world))
		return;
	/* side on to the camera: it faces the camera's right */
	const int32_t at[3] = { (int32_t)llround(s_orbit.target[0]), (int32_t)llround(s_orbit.target[1]),
							(int32_t)llround(s_orbit.target[2]) };
	char message[256];
	const int slot =
		XwaTestCraft_Create(object_type, snap->flight_camera.region, at, rows, message, sizeof message);
	char name[32];
	if (slot < 0) {
		Ed_SetStatus(true, "Can't make a test craft: %s", message);
		return;
	}
	Ed_SetStatus(false, "Made a test craft: %s.", Ed_TypeName(object_type, name, sizeof name));
	EdView_StageCraft(slot);
}

void EdView_Frame(void) {
	XwaEffectPreviewState state;
	if (!XwaEffectLayers_PreviewState(&state)) {
		if (g_ed.stage == ED_STAGE_CRAFT && StageCraftThere()) {
			const XwaSnapshot* snap = XwaSnapshot_Current();
			const XwaFlightObject* craft = XwaSnapshot_FlightObjectAtSlot(snap, (uint32_t)g_ed.craft_slot);
			const double world[3] = { (double)craft->world_pos[0], (double)craft->world_pos[1],
									  (double)craft->world_pos[2] };
			MoveTarget(world, FitDistance(0.5f * EdView_CraftLength(g_ed.craft_slot)));
		}
		return;
	}
	/* the middle of the way, or where the preview is */
	double center[3];
	for (int i = 0; i < 3; ++i)
		center[i] =
			g_ed.stage == ED_STAGE_MOVING ? 0.5 * (g_ed.path_start[i] + g_ed.path_end[i]) : state.world[i];
	float radius = 0.0f;
	if (g_ed.stage == ED_STAGE_MOVING) {
		double d2 = 0.0;
		for (int i = 0; i < 3; ++i)
			d2 += (g_ed.path_end[i] - center[i]) * (g_ed.path_end[i] - center[i]);
		radius = (float)(sqrt(d2) / (double)AERON_OPT_UNITS_PER_METER);
	}
	static XwaEffectPreviewCopy copies[512];
	const int count = XwaEffectLayers_PreviewCopies(copies, 512);
	for (int k = 0; k < count; ++k) {
		double d2 = 0.0;
		for (int i = 0; i < 3; ++i)
			d2 += (copies[k].world[i] - center[i]) * (copies[k].world[i] - center[i]);
		radius = std::max(radius, (float)(sqrt(d2) / (double)AERON_OPT_UNITS_PER_METER) +
									  0.5f * std::max(copies[k].size_m, copies[k].size_end_m));
	}
	if (g_ed.stage == ED_STAGE_CRAFT)
		radius = std::max(radius, 0.5f * EdView_CraftLength(g_ed.craft_slot));
	MoveTarget(center, FitDistance(radius));
}

void EdView_Draw(ImVec2 min, ImVec2 max) {
	/* the area takes the clicks, so they don't reach the windows behind it */
	ImGui::SetCursorScreenPos(min);
	ImGui::InvisibleButton(
		"##view",
		ImVec2(max.x - min.x > 1.0f ? max.x - min.x : 1.0f, max.y - min.y > 1.0f ? max.y - min.y : 1.0f),
		ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
	s_min = min, s_max = max;
	s_has_area = true;
	if (!s_orbit.ready && StartOrbit())
		g_ed.respawn = true;
	Controls();
	UpdatePose();

	/* the craft of the stage is gone, as when a test craft of another type replaced it */
	if (g_ed.stage == ED_STAGE_CRAFT && !StageCraftThere()) {
		g_ed.stage = ED_STAGE_FRONT;
		g_ed.craft_slot = -1;
		memcpy(g_ed.front_world, s_orbit.target, sizeof g_ed.front_world);
		g_ed.respawn = true;
	}
	if (g_ed.respawn && !ImGui::IsAnyItemActive()) {
		g_ed.respawn = false;
		EdView_SpawnPreview();
	}
	XwaEffectPreviewState state;
	if (s_follow && !g_ed.respawn && ImGui::GetFrameCount() > s_spawn_frame &&
		XwaEffectLayers_PreviewState(&state)) {
		s_follow = false;
		MoveTarget(state.world, 0.0f);
	}
	/* an effect whose name the preview doesn't know any more, after a rename or an undo */
	if (g_ed.effect[0] && !XwaEffectLayers_PreviewShowing() && XwaEffects_Find(g_ed.effect) >= 0) {
		const XwaEffect* effect = XwaEffects_Effect(XwaEffects_Find(g_ed.effect));
		if (effect && effect->variant_count > 0)
			g_ed.respawn = true;
	}
	Outlines();
	if (!XwaEffectLayers_PreviewShowing()) {
		const char* text = !g_ed.effect[0]                    ? "Open an effect in the library."
						   : XwaEffects_Find(g_ed.effect) < 0 ? "The effect has a problem, so it isn't drawn."
															  : "The effect has no layers to show.";
		const ImVec2 size = ImGui::CalcTextSize(text);
		const ImVec2 center((min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f);
		ImGui::GetWindowDrawList()->AddText(ImVec2(center.x - size.x * 0.5f, center.y - size.y * 0.5f),
											IM_COL32(220, 220, 220, 200), text);
	}
}
