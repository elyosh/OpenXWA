#include "xwa_remaster/cockpit_buttons.h"

#include "aeron/aeron.h"
#include "aeron/scene/draw_list2d.h"
#include "aeron/scene/mesh.h"
#include "aeron/xr.h"
#include "xwa_remaster/color.h"
#include "xwa_remaster/text.h"
#include "xwa_remaster/vr_hands.h"
#include "xwa_runtime/input/actions.h"
#include "xwa_runtime/input/controller_mapping.h"
#include "xwa_runtime/input/vr_stick.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The lengths of the haptic ticks: one when the hand moves onto a button,
 * one when it presses it. */
#define BUTTON_TICK_ENTER_MS 10u
#define BUTTON_TICK_PRESS_MS 20u
#define BUTTON_TICK_STRENGTH 0x3000u
/* The models whose unknown action names were already reported. */
#define BUTTON_CHECKED_MODELS 8
/* Touch mode: the longest distance from the fingertip to a button, as in
 * XWAU (GLOVE_NEAR_THRESHOLD_METERS). */
#define BUTTON_TOUCH_M 0.05f
/* Point mode: the beam shows while the trigger is touched, and for a short
 * time after the ray leaves a panel that has buttons. */
#define BUTTON_AIM_TRIGGER 0.05f
#define BUTTON_PANEL_HOLD_US 250000u
/* Pulling the trigger moves the controller a little, and the ray with it.
 * So a press uses the button that the ray was on this long before. */
#define BUTTON_PRESS_LOOKBACK_US 80000u
/* Older samples are ignored. */
#define BUTTON_PRESS_LOOKBACK_MAX_US 250000u
/* The ray stays on its button until it is this far outside it, as a
 * fraction of the button's size. This stops it from flicking between two
 * buttons at their shared edge. */
#define BUTTON_KEEP 0.15f
/* How many recent ray samples a press can look back at. */
#define BUTTON_SAMPLES 32
/* The beam: its width, and its alpha from the hand to its end. */
#define BUTTON_BEAM_WIDTH_M 0.003f
#define BUTTON_BEAM_PIECES 12
#define BUTTON_BEAM_ALPHA_NEAR 0.85f
#define BUTTON_BEAM_ALPHA_FAR 0.25f

typedef enum ButtonMarker {
	BUTTON_MARKER_NONE = 0,
	BUTTON_MARKER_SURFACE, /* Point mode: the beam ends on the cockpit, away from the buttons */
	BUTTON_MARKER_PANEL,   /* on a material that has buttons, between them */
	BUTTON_MARKER_BUTTON,
} ButtonMarker;

/* The button under the ray at one moment. */
typedef struct ButtonSample {
	uint64_t us;
	const AeronSceneMesh* mesh;
	int button;
} ButtonSample;

typedef struct ButtonHand {
	/* The input frame that Update last tested the hand in. */
	uint64_t frame;
	/* The dot, and where it is in the seat camera's eye space. The cockpit
	 * doesn't move in that space, so the point is still right when the next
	 * frame's HUD is prepared. */
	ButtonMarker marker;
	float seat_point[3];
	/* Point mode: whether the beam shows, and where it starts. It ends at
	 * seat_point. `units_per_m` is the number of scene units in a metre. */
	int has_beam;
	float seat_beam_start[3];
	float units_per_m;
	/* Point mode: when the ray was last on a panel that has buttons. */
	uint64_t panel_us;
	/* The button that the hand is on: its model and index, or -1. */
	const AeronSceneMesh* mesh;
	int button;
	char label[AERON_GLTF_BUTTON_NAME_MAX];
	/* The button that the trigger presses: the one that the hand is on, or in
	 * Point mode the one that the ray was on a moment ago. */
	const AeronSceneMesh* press_mesh;
	int press_button;
	XwaInputAction press_action;
	/* Touch mode: set while the trigger is held on a button. `touch_offset`
	 * is the scene offset that puts the fingertip on the button. */
	int touching;
	float touch_offset[3];
	int trigger_down;
	/* The action that the trigger holds, and the mapping's press number. */
	XwaInputAction held;
	uint32_t held_press;
	ButtonSample samples[BUTTON_SAMPLES];
	uint32_t sample_next;
} ButtonHand;

static struct {
	int enabled;
	int point_mode;
	float ray_m;
	int haptics;
	ButtonHand hands[2];
	const AeronSceneMesh* checked[BUTTON_CHECKED_MODELS];
	uint32_t checked_next;
	AeronDrawList2D* list;
	int list_has_markers;
} g_buttons = { .enabled = 1, .ray_m = 1.5f, .haptics = 1 };

void XwaRemasterCockpitButtons_SetOptions(int enabled, int point_mode, float ray_m, int haptics) {
	g_buttons.enabled = enabled != 0;
	g_buttons.point_mode = point_mode != 0;
	g_buttons.ray_m = ray_m > 0.0f ? ray_m : 1.5f;
	g_buttons.haptics = haptics != 0;
}

/* Whether Update tested the hand in this input frame or the one before. The
 * bindings' mask is set before the frame's scene is built, so it reads the
 * last frame's result. */
static int button_hand_fresh(const ButtonHand* hand) {
	const AeronInputSnapshot* input = Aeron_InputSnapshot();
	return input && hand->frame != 0 && input->frame_id - hand->frame <= 1;
}

int XwaRemasterCockpitButtons_Pointing(int hand) {
	if (hand < 0 || hand > 1 || !button_hand_fresh(&g_buttons.hands[hand])) {
		return 0;
	}
	const ButtonHand* state = &g_buttons.hands[hand];
	return g_buttons.point_mode ? state->has_beam : state->marker == BUTTON_MARKER_BUTTON;
}

int XwaRemasterCockpitButtons_OnButton(int hand) {
	return hand >= 0 && hand < 2 && button_hand_fresh(&g_buttons.hands[hand]) &&
		   g_buttons.hands[hand].press_button >= 0;
}

int XwaRemasterCockpitButtons_FingerOffset(int hand, float out[3]) {
	if (hand < 0 || hand > 1 || !button_hand_fresh(&g_buttons.hands[hand]) ||
		!g_buttons.hands[hand].touching) {
		return 0;
	}
	memcpy(out, g_buttons.hands[hand].touch_offset, 3 * sizeof out[0]);
	return 1;
}

/* Reports, once for each model, the buttons whose action the game doesn't
 * know. Such a button does nothing. */
static void button_check_model(const AeronSceneMesh* mesh) {
	for (int i = 0; i < BUTTON_CHECKED_MODELS; i++) {
		if (g_buttons.checked[i] == mesh) {
			return;
		}
	}
	g_buttons.checked[g_buttons.checked_next++ % BUTTON_CHECKED_MODELS] = mesh;
	for (uint32_t b = 0; b < mesh->button_count; b++) {
		if (XwaInputActions_FromName(mesh->buttons[b].action) == XWA_INPUT_ACTION_NONE) {
			Aeron_LogWarn("xwa.remaster", "cockpit buttons: the action '%s' of a button isn't known",
						  mesh->buttons[b].action);
		}
	}
}

/* Inverts an instance's transform: rotation, scale and translation. */
static int button_invert(const float m[16], float out[12]) {
	const float a[3] = { m[0], m[1], m[2] }, b[3] = { m[4], m[5], m[6] }, c[3] = { m[8], m[9], m[10] };
	const float bc[3] = { b[1] * c[2] - b[2] * c[1], b[2] * c[0] - b[0] * c[2], b[0] * c[1] - b[1] * c[0] };
	const float ca[3] = { c[1] * a[2] - c[2] * a[1], c[2] * a[0] - c[0] * a[2], c[0] * a[1] - c[1] * a[0] };
	const float ab[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
	const float determinant = a[0] * bc[0] + a[1] * bc[1] + a[2] * bc[2];
	if (!(fabsf(determinant) > 1e-20f)) {
		return 0;
	}
	for (int row = 0; row < 3; row++) {
		out[row * 4 + 0] = bc[row] / determinant;
		out[row * 4 + 1] = ca[row] / determinant;
		out[row * 4 + 2] = ab[row] / determinant;
		out[row * 4 + 3] = -(out[row * 4 + 0] * m[3] + out[row * 4 + 1] * m[7] + out[row * 4 + 2] * m[11]);
	}
	return 1;
}

/* A hit on a model: the pick result, and the hit point in the scene. */
typedef struct ButtonHit {
	const AeronSceneMesh* mesh; /* NULL: nothing */
	AeronSceneMeshPick pick;
	float point[3];
} ButtonHit;

/* Tests a ray of the scene against an instance. `distance` is the nearest
 * hit so far, in scene units, and is lowered when the instance is nearer. */
static int button_pick_instance(const AeronSceneMeshInstance* instance, const float origin[3],
								const float direction[3], float* distance, ButtonHit* hit) {
	float inverse[12], local_origin[3], local_direction[3];
	AeronSceneMeshPick pick;
	if (!instance || !instance->mesh || !instance->mesh->button_count ||
		!button_invert(instance->transform, inverse)) {
		return 0;
	}
	button_check_model(instance->mesh);
	for (int row = 0; row < 3; row++) {
		const float* r = &inverse[row * 4];
		local_origin[row] = r[0] * origin[0] + r[1] * origin[1] + r[2] * origin[2] + r[3];
		/* Not normalised: a distance along the ray stays in scene units. */
		local_direction[row] = r[0] * direction[0] + r[1] * direction[1] + r[2] * direction[2];
	}
	if (!AeronSceneMesh_Pick(instance->mesh, instance->mesh_table, instance->variant,
							 instance->hidden_tag_groups, local_origin, local_direction, *distance, &pick)) {
		return 0;
	}
	*distance = pick.distance;
	hit->mesh = instance->mesh;
	hit->pick = pick;
	for (int axis = 0; axis < 3; axis++) {
		hit->point[axis] = origin[axis] + direction[axis] * pick.distance;
	}
	return 1;
}

/* Finds the point on the instance's button materials that is nearest to
 * `point`, a point in the scene. `distance` is the nearest distance so far,
 * in scene units, and is lowered when the instance is nearer. The instance
 * must have the same scale on all axes. */
static int button_nearest_instance(const AeronSceneMeshInstance* instance, const float point[3],
								   float* distance, ButtonHit* hit) {
	float inverse[12], local[3];
	AeronSceneMeshPick pick;
	if (!instance || !instance->mesh || !instance->mesh->button_count ||
		!button_invert(instance->transform, inverse)) {
		return 0;
	}
	button_check_model(instance->mesh);
	const float* m = instance->transform;
	const float determinant = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) +
							  m[2] * (m[4] * m[9] - m[5] * m[8]);
	const float scale = cbrtf(fabsf(determinant));
	for (int row = 0; row < 3; row++) {
		const float* r = &inverse[row * 4];
		local[row] = r[0] * point[0] + r[1] * point[1] + r[2] * point[2] + r[3];
	}
	if (!(scale > 0.0f) ||
		!AeronSceneMesh_Nearest(instance->mesh, instance->mesh_table, instance->variant,
								instance->hidden_tag_groups, local, *distance / scale, &pick)) {
		return 0;
	}
	*distance = pick.distance * scale;
	hit->mesh = instance->mesh;
	hit->pick = pick;
	for (int row = 0; row < 3; row++) {
		hit->point[row] = m[row * 4 + 0] * pick.point[0] + m[row * 4 + 1] * pick.point[1] +
						  m[row * 4 + 2] * pick.point[2] + m[row * 4 + 3];
	}
	return 1;
}

/* Whether the pick is inside `button` grown by BUTTON_KEEP of its size on
 * each side. The button must belong to the pick's material. */
static int button_keeps(const AeronSceneMesh* mesh, int button, const AeronSceneMeshPick* pick) {
	const AeronSceneMeshPickMaterial* material = &mesh->cpu_materials[pick->material];
	if (button < (int)material->button_first ||
		button >= (int)(material->button_first + material->button_count)) {
		return 0;
	}
	const float* rect = mesh->buttons[button].rect;
	const float grow_u = (rect[2] - rect[0]) * BUTTON_KEEP, grow_v = (rect[3] - rect[1]) * BUTTON_KEEP;
	return pick->uv[0] >= rect[0] - grow_u && pick->uv[0] <= rect[2] + grow_u &&
		   pick->uv[1] >= rect[1] - grow_v && pick->uv[1] <= rect[3] + grow_v;
}

static XwaInputAction button_action(const AeronSceneMesh* mesh, int button) {
	return mesh && button >= 0 && (uint32_t)button < mesh->button_count
			   ? XwaInputActions_FromName(mesh->buttons[button].action)
			   : XWA_INPUT_ACTION_NONE;
}

static void button_label(const AeronSceneMesh* mesh, int button, XwaInputAction action, char* out,
						 size_t size) {
	const char* label = mesh->buttons[button].label;
	snprintf(out, size, "%s", label[0] ? label : XwaInputActions_DisplayName(action));
}

static void button_tick(int hand, uint32_t duration_ms) {
	if (g_buttons.haptics) {
		Aeron_RumbleController(hand ? AERON_VR_HAND_INSTANCE_RIGHT : AERON_VR_HAND_INSTANCE_LEFT,
							   BUTTON_TICK_STRENGTH, BUTTON_TICK_STRENGTH, duration_ms);
	}
}

static void button_release(ButtonHand* state) {
	if (state->held != XWA_INPUT_ACTION_NONE) {
		XwaControllerMapping_ReleaseAction(state->held, state->held_press);
		state->held = XWA_INPUT_ACTION_NONE;
	}
}

/* AERON_XR_INPUT_LOG=1 in the environment also logs the button that a hand
 * is on and each press. */
static int button_log(void) {
	static int log = -1;
	if (log < 0) {
		const char* value = getenv("AERON_XR_INPUT_LOG");
		log = value && value[0] && value[0] != '0';
	}
	return log;
}

/* Whether the hand's trigger is pulled, from its entry in the snapshot. */
static int button_trigger_down(const AeronInputSnapshot* input, int hand) {
	const uint32_t id = hand ? AERON_VR_HAND_INSTANCE_RIGHT : AERON_VR_HAND_INSTANCE_LEFT;
	for (int i = 0; i < AERON_CONTROLLER_MAX; i++) {
		const AeronControllerSnapshot* device = &input->controllers[i];
		if (device->connected && device->kind == AERON_CONTROLLER_KIND_VR_HAND && device->instance_id == id) {
			return Aeron_ControllerButtonBit(device->raw_buttons, AERON_VR_HAND_BUTTON_TRIGGER);
		}
	}
	return 0;
}

/* From the scene to the seat camera's eye space. */
static void button_to_seat(const float seat_rows[9], const float seat_pos[3], const float point[3],
						   float out[3]) {
	const float d[3] = { point[0] - seat_pos[0], point[1] - seat_pos[1], point[2] - seat_pos[2] };
	for (int row = 0; row < 3; row++) {
		out[row] =
			seat_rows[row * 3 + 0] * d[0] + seat_rows[row * 3 + 1] * d[1] + seat_rows[row * 3 + 2] * d[2];
	}
}

/* From the seat camera's eye space to the scene. */
static void button_from_seat(const float seat_rows[9], const float seat_pos[3], const float point[3],
							 float out[3]) {
	for (int axis = 0; axis < 3; axis++) {
		out[axis] = seat_pos[axis] + seat_rows[0 * 3 + axis] * point[0] + seat_rows[1 * 3 + axis] * point[1] +
					seat_rows[2 * 3 + axis] * point[2];
	}
}

/* Point mode: picks the button to press from the samples. It is the button
 * that the ray was on BUTTON_PRESS_LOOKBACK_US ago, if there was one and its
 * model is still drawn. Otherwise the press keeps the current button. */
static void button_press_lookback(ButtonHand* state, uint64_t now, const AeronSceneMesh* cockpit,
								  const AeronSceneMesh* other) {
	for (uint32_t i = 1; i <= BUTTON_SAMPLES; i++) {
		const ButtonSample* sample = &state->samples[(state->sample_next - i) % BUTTON_SAMPLES];
		if (sample->us == 0 || now - sample->us > BUTTON_PRESS_LOOKBACK_MAX_US) {
			return;
		}
		if (now - sample->us < BUTTON_PRESS_LOOKBACK_US) {
			continue;
		}
		const XwaInputAction action = button_action(sample->mesh, sample->button);
		if (action != XWA_INPUT_ACTION_NONE && (sample->mesh == cockpit || sample->mesh == other)) {
			state->press_mesh = sample->mesh;
			state->press_button = sample->button;
			state->press_action = action;
		}
		return;
	}
}

void XwaRemasterCockpitButtons_Update(const AeronSceneMeshInstance* cockpit, const float seat_rows[9],
									  const float seat_pos[3]) {
	const AeronInputSnapshot* input = Aeron_InputSnapshot();
	if (!input) {
		return;
	}
	const uint64_t now = Aeron_NowUs();
	for (int hand = 0; hand < 2; hand++) {
		ButtonHand* state = &g_buttons.hands[hand];
		const int was_fresh = button_hand_fresh(state);
		const AeronSceneMesh* previous_mesh = was_fresh ? state->mesh : NULL;
		const int previous_button = was_fresh ? state->button : -1;
		const int was_down = was_fresh && state->trigger_down;
		float origin[3], direction[3], units_per_m = 1.0f;

		state->frame = input->frame_id;
		state->marker = BUTTON_MARKER_NONE;
		state->has_beam = 0;
		state->mesh = NULL;
		state->button = -1;
		state->press_mesh = NULL;
		state->press_button = -1;
		state->press_action = XWA_INPUT_ACTION_NONE;
		state->touching = 0;
		state->trigger_down = button_trigger_down(input, hand);
		if (!state->trigger_down) {
			button_release(state);
		}
		/* A hand that holds the stick or the throttle fires and isn't tested.
		 * Neither is a hand that points at the virtual screen. */
		if (!g_buttons.enabled || XwaVrStick_Held(hand) || hand == Aeron_XrPointerHand() ||
			!XwaRemasterVrHands_Ray(hand, seat_rows, seat_pos, origin, direction, &units_per_m)) {
			continue;
		}
		state->units_per_m = units_per_m;
		/* The other hand's model can have buttons too, on its wrist. */
		AeronSceneMeshInstance other;
		const int has_other = XwaRemasterVrHands_Instance(!hand, seat_rows, seat_pos, &other);
		ButtonHit hit = { 0 };
		float beam_end[3] = { 0.0f, 0.0f, 0.0f };
		if (g_buttons.point_mode) {
			float distance = g_buttons.ray_m * units_per_m;
			button_pick_instance(cockpit, origin, direction, &distance, &hit);
			if (has_other) {
				button_pick_instance(&other, origin, direction, &distance, &hit);
			}
			for (int axis = 0; axis < 3; axis++) {
				beam_end[axis] = origin[axis] + direction[axis] * distance;
			}
		} else {
			/* Like XWAU, use the nearest point on a button material, whether
			 * the fingertip is in front of the surface or behind it. */
			float distance = BUTTON_TOUCH_M * units_per_m;
			button_nearest_instance(cockpit, origin, &distance, &hit);
			if (has_other) {
				button_nearest_instance(&other, origin, &distance, &hit);
			}
		}
		const int on_panel = hit.mesh && hit.pick.has_buttons;
		if (on_panel) {
			state->panel_us = now;
		}
		if (g_buttons.point_mode) {
			state->has_beam = XwaRemasterVrHands_Trigger(hand) >= BUTTON_AIM_TRIGGER ||
							  (state->panel_us != 0 && now - state->panel_us < BUTTON_PANEL_HOLD_US);
			if (state->has_beam) {
				button_to_seat(seat_rows, seat_pos, origin, state->seat_beam_start);
				button_to_seat(seat_rows, seat_pos, beam_end, state->seat_point);
				state->marker = hit.mesh ? BUTTON_MARKER_SURFACE : BUTTON_MARKER_NONE;
			}
		}
		if (on_panel) {
			button_to_seat(seat_rows, seat_pos, hit.point, state->seat_point);
			state->marker = BUTTON_MARKER_PANEL;
			/* Point mode: the ray stays on its button near the button's edge. */
			if (g_buttons.point_mode && hit.mesh == previous_mesh && previous_button >= 0 &&
				hit.pick.button != previous_button && button_keeps(hit.mesh, previous_button, &hit.pick)) {
				hit.pick.button = previous_button;
			}
			const XwaInputAction action = button_action(hit.mesh, hit.pick.button);
			if (action != XWA_INPUT_ACTION_NONE) {
				state->marker = BUTTON_MARKER_BUTTON;
				state->mesh = hit.mesh;
				state->button = hit.pick.button;
				state->press_mesh = hit.mesh;
				state->press_button = hit.pick.button;
				state->press_action = action;
				button_label(hit.mesh, hit.pick.button, action, state->label, sizeof state->label);
				if (hit.mesh != previous_mesh || hit.pick.button != previous_button) {
					button_tick(hand, BUTTON_TICK_ENTER_MS);
					if (button_log()) {
						Aeron_LogInfo("xwa.remaster", "cockpit buttons: the %s hand is on '%s' (%s)",
									  hand ? "right" : "left", state->label,
									  hit.mesh->buttons[hit.pick.button].action);
					}
				}
			}
		}
		if (g_buttons.point_mode) {
			button_press_lookback(state, now, cockpit ? cockpit->mesh : NULL, has_other ? other.mesh : NULL);
			state->samples[state->sample_next++ % BUTTON_SAMPLES] =
				(ButtonSample) { .us = now, .mesh = state->mesh, .button = state->button };
		} else if (state->trigger_down && state->button >= 0) {
			/* As in XWAU, the glove moves so that the fingertip touches the
			 * button while the trigger is held. */
			state->touching = 1;
			for (int axis = 0; axis < 3; axis++) {
				state->touch_offset[axis] = hit.point[axis] - origin[axis];
			}
		}
		if (state->trigger_down && !was_down && state->press_button >= 0) {
			const XwaInputAction action = state->press_action;
			button_release(state);
			if (XwaInputActions_Kind(action) == XWA_INPUT_ACTION_KIND_HOST) {
				XwaControllerMapping_PressHostAction(action);
			} else {
				state->held_press = XwaControllerMapping_PressAction(action);
				state->held = action;
			}
			button_tick(hand, BUTTON_TICK_PRESS_MS);
			if (button_log()) {
				char label[AERON_GLTF_BUTTON_NAME_MAX];
				button_label(state->press_mesh, state->press_button, action, label, sizeof label);
				if (state->press_mesh != state->mesh || state->press_button != state->button) {
					Aeron_LogInfo(
						"xwa.remaster",
						"cockpit buttons: the %s hand pressed '%s', where the ray was %u ms earlier",
						hand ? "right" : "left", label, BUTTON_PRESS_LOOKBACK_US / 1000u);
				} else {
					Aeron_LogInfo("xwa.remaster", "cockpit buttons: the %s hand pressed '%s'",
								  hand ? "right" : "left", label);
				}
			}
		}
	}
}

static void button_color(float r, float g, float b, float a, float out[4]) {
	out[0] = XwaRemaster_SrgbToLinear(r) * a;
	out[1] = XwaRemaster_SrgbToLinear(g) * a;
	out[2] = XwaRemaster_SrgbToLinear(b) * a;
	out[3] = a;
}

static float button_normalise(float v[3]) {
	const float length = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	if (length > 1e-12f) {
		for (int i = 0; i < 3; i++) {
			v[i] /= length;
		}
	}
	return length;
}

/* Adds the beam from `start` to `end`, points in the scene, as a strip that
 * faces the head. On the strip's plane, one pixel is one millimetre. */
static int button_add_beam(const XwaRemasterHudPlanes* planes, const float start[3], const float end[3],
						   float units_per_m) {
	float along[3], to_head[3], side[3];
	for (int i = 0; i < 3; i++) {
		along[i] = end[i] - start[i];
		to_head[i] = planes->head_pos[i] - start[i];
	}
	const float length = button_normalise(along);
	const float unit = units_per_m * 0.001f;
	if (!(length > 2.0f * unit)) {
		return 0;
	}
	side[0] = along[1] * to_head[2] - along[2] * to_head[1];
	side[1] = along[2] * to_head[0] - along[0] * to_head[2];
	side[2] = along[0] * to_head[1] - along[1] * to_head[0];
	if (!(button_normalise(side) > 1e-12f)) {
		return 0;
	}
	float plane[9];
	for (int axis = 0; axis < 3; axis++) {
		plane[axis * 3 + 0] = along[axis] * unit;
		plane[axis * 3 + 1] = side[axis] * unit;
		plane[axis * 3 + 2] = start[axis];
	}
	const int index = AeronDrawList_AddPlane(g_buttons.list, plane, 1.0f);
	if (index < 0) {
		return 0;
	}
	AeronDrawList_UsePlane(g_buttons.list, index);
	const float length_mm = length / unit, width_mm = BUTTON_BEAM_WIDTH_M * 1000.0f;
	for (int piece = 0; piece < BUTTON_BEAM_PIECES; piece++) {
		const float t = ((float)piece + 0.5f) / BUTTON_BEAM_PIECES;
		float rgba[4];
		button_color(0.55f, 0.85f, 1.0f,
					 BUTTON_BEAM_ALPHA_NEAR + (BUTTON_BEAM_ALPHA_FAR - BUTTON_BEAM_ALPHA_NEAR) * t, rgba);
		AeronDrawList_AddFill(g_buttons.list, length_mm * (float)piece / BUTTON_BEAM_PIECES, -width_mm * 0.5f,
							  length_mm / BUTTON_BEAM_PIECES, width_mm, rgba, AERON_BLIT2D_BLEND_PMA, NULL);
	}
	return 1;
}

void XwaRemasterCockpitButtons_PrepareMarkers(AeronCommandBuffer* cmd, XwaRemasterAssets* assets,
											  const XwaRemasterHudPlanes* planes, const float seat_rows[9],
											  const float seat_pos[3], int target_w, int target_h) {
	g_buttons.list_has_markers = 0;
	if (!cmd || target_w <= 0 || target_h <= 0) {
		return;
	}
	if (!g_buttons.list) {
		g_buttons.list = AeronDrawList_Create(256);
		if (!g_buttons.list) {
			return;
		}
	}
	/* The label's font: the middle flight font, at about 1.2 degrees. */
	const float text_px = planes ? planes->focal_px * 0.022f : 0.0f;
	const float dot_px = planes ? fmaxf(planes->focal_px * 0.009f, 4.0f) : 0.0f;
	XwaRemasterFlightFace face;
	int has_face = 0;
	const AeronFontAtlas* font = NULL;
	int any = 0;
	for (int hand = 0; hand < 2 && planes; hand++) {
		any |=
			button_hand_fresh(&g_buttons.hands[hand]) && g_buttons.hands[hand].marker == BUTTON_MARKER_BUTTON;
	}
	if (any && assets) {
		XwaRemasterText_PrepareFlightFace(cmd, assets, 1, text_px);
		has_face = XwaRemasterText_FlightFace(assets, 1, text_px, &face);
		font = XwaRemasterAssets_FlightFont(assets, 1, NULL);
	}
	AeronDrawList_Begin(g_buttons.list, NULL, target_w, target_h, AERON_DRAWLIST2D_LOAD, NULL);
	for (int hand = 0; hand < 2 && planes && seat_rows && seat_pos; hand++) {
		const ButtonHand* state = &g_buttons.hands[hand];
		if (!button_hand_fresh(state)) {
			continue;
		}
		float point[3];
		button_from_seat(seat_rows, seat_pos, state->seat_point, point);
		if (state->has_beam) {
			float start[3];
			button_from_seat(seat_rows, seat_pos, state->seat_beam_start, start);
			g_buttons.list_has_markers |= button_add_beam(planes, start, point, state->units_per_m);
		}
		if (state->marker == BUTTON_MARKER_NONE) {
			continue;
		}
		/* The label's plane is aligned with the screen's pixels, so the text
		 * stays sharp. The dot's plane is exactly at the point, so the dot
		 * doesn't jump by whole pixels. */
		float label_plane[9], dot_plane[9];
		if (!(XwaHudPlanes_AtPoint(planes, point, label_plane) > 0.0f)) {
			continue;
		}
		memcpy(dot_plane, label_plane, sizeof dot_plane);
		for (int axis = 0; axis < 3; axis++) {
			dot_plane[axis * 3 + 2] = point[axis] - planes->center_x * dot_plane[axis * 3 + 0] -
									  planes->center_y * dot_plane[axis * 3 + 1];
		}
		const int index = AeronDrawList_AddPlane(g_buttons.list, dot_plane, 1.0f);
		if (index < 0) {
			continue;
		}
		AeronDrawList_UsePlane(g_buttons.list, index);
		/* Faint where the beam ends away from the buttons, white on a panel,
		 * green with a ring on a button, blue while the trigger is pulled on
		 * it. */
		float rgba[4];
		float size = dot_px;
		const int on_button = state->marker == BUTTON_MARKER_BUTTON;
		if (state->marker == BUTTON_MARKER_SURFACE) {
			button_color(1.0f, 1.0f, 1.0f, 0.5f, rgba);
			size *= 0.7f;
		} else if (!on_button) {
			button_color(1.0f, 1.0f, 1.0f, 0.9f, rgba);
		} else if (state->trigger_down) {
			button_color(0.3f, 0.6f, 1.0f, 1.0f, rgba);
		} else {
			button_color(0.3f, 1.0f, 0.3f, 1.0f, rgba);
		}
		const float x = planes->center_x, y = planes->center_y;
		AeronDrawList_AddFill(g_buttons.list, x - size * 0.5f, y - size * 0.5f, size, size, rgba,
							  AERON_BLIT2D_BLEND_PMA, NULL);
		if (on_button) {
			const float ring = dot_px * 2.6f;
			AeronDrawList_AddFrame(g_buttons.list, x - ring * 0.5f, y - ring * 0.5f, ring, ring,
								   fmaxf(dot_px * 0.25f, 1.0f), rgba, AERON_BLIT2D_BLEND_PMA, NULL);
			const int label_index = AeronDrawList_AddPlane(g_buttons.list, label_plane, 1.0f);
			if (label_index >= 0 && (font || has_face)) {
				AeronDrawList_UsePlane(g_buttons.list, label_index);
				XwaRemasterText_AddFlightString(g_buttons.list, font, has_face ? &face : NULL, state->label,
												x, y - ring * 0.5f - text_px * 1.3f, text_px,
												XWA_REMASTER_TEXT_ALIGN_CENTER, 0xffffffffu, NULL);
			}
		}
		g_buttons.list_has_markers = 1;
	}
	(void)AeronDrawList_Prepare(g_buttons.list, cmd);
}

void XwaRemasterCockpitButtons_RenderMarkers(AeronCommandBuffer* cmd, AeronRenderPass* pass,
											 AeronRenderTarget* target, const float view[12]) {
	if (g_buttons.list && g_buttons.list_has_markers && cmd && pass && target && view) {
		AeronDrawList_RenderPlanes(g_buttons.list, cmd, pass, target, view, 1.0f);
	}
}

void XwaRemasterCockpitButtons_Shutdown(void) {
	AeronDrawList_Destroy(g_buttons.list);
	g_buttons.list = NULL;
	g_buttons.list_has_markers = 0;
	memset(g_buttons.hands, 0, sizeof g_buttons.hands);
	memset(g_buttons.checked, 0, sizeof g_buttons.checked);
}
