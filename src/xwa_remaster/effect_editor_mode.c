#include "xwa_remaster/effect_editor_mode.h"

#include <string.h>

#include "aeron/aeron.h"
#include "aeron/debug.h"
#include "aeron/log.h"
#include "aeron/scene/view_rig.h"
#include "xwa_remaster/flight.h"
#include "xwa_runtime/runtime/port.h"
#include "xwa_runtime/runtime/test_craft.h"
#include "xwa_runtime/snapshot/snapshot.h"

/* Modern port module; no original counterpart. */

static XwaEffectEditorHooks s_hooks;
static int s_open;
static AeronViewPose s_pose;

void XwaEffectEditor_SetHooks(const XwaEffectEditorHooks* hooks) {
	if (hooks)
		s_hooks = *hooks;
}

/* Whether the game is in a flight that shows its world. */
static int XwaEffectEditor_InFlight(void) {
	const XwaSnapshot* snap = XwaSnapshot_Current();
	return snap && snap->scene_kind == XWA_SCENE_FLIGHT && snap->flight_camera_valid &&
		   !snap->flight_camera.map_mode && !snap->flight_camera.hyperspace_phase;
}

int XwaEffectEditor_CanOpen(void) {
	return s_hooks.draw && Aeron_DebugUiVisible() && XwaEffectEditor_InFlight() &&
		   !XwaPort_InNetworkSession();
}

int XwaEffectEditor_Open(void) {
	if (s_open)
		return 1;
	if (!XwaEffectEditor_CanOpen())
		return 0;
	s_open = 1;
	memset(&s_pose, 0, sizeof s_pose);
	s_pose.orientation[3] = 1.0f;
	XwaPort_SetDebugPause(1);
	XwaRemasterFlight_SetEditorHides(1);
	XwaRemasterFlight_SetEditorShowsCraft(0);
	/* the game's tick, which captures the mouse in flight, doesn't run while it's paused */
	Aeron_SetRelativeMouseMode(0);
	Aeron_DebugSetApplication(s_hooks.draw, NULL);
	Aeron_LogInfo("xwa", "effect editor opened");
	if (s_hooks.opened)
		s_hooks.opened();
	return 1;
}

void XwaEffectEditor_Close(void) {
	if (!s_open)
		return;
	if (s_hooks.closing)
		s_hooks.closing();
	s_open = 0;
	Aeron_DebugSetApplication(NULL, NULL);
	XwaRemasterFlight_SetEditorHides(0);
	XwaRemasterFlight_SetEditorShowsCraft(0);
	/* the view jumps back to the game camera */
	XwaRemasterFlight_ResetUpscalerHistory();
	/* while the game is still paused, so that it never sees the test craft */
	XwaTestCraft_Remove();
	/* the game's next tick captures the mouse again */
	XwaPort_SetDebugPause(0);
	Aeron_LogInfo("xwa", "effect editor closed");
}

int XwaEffectEditor_IsOpen(void) { return s_open; }

void XwaEffectEditor_Check(void) {
	if (s_open && (!Aeron_DebugUiVisible() || !XwaEffectEditor_InFlight()))
		XwaEffectEditor_Close();
}

void XwaEffectEditor_SetViewPose(const AeronViewPose* pose) {
	if (pose)
		s_pose = *pose;
}

int XwaEffectEditor_ViewPose(AeronViewPose* out) {
	if (!s_open)
		return 0;
	*out = s_pose;
	return 1;
}
