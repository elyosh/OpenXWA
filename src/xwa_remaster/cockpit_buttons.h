#ifndef XWA_REMASTER_COCKPIT_BUTTONS_H
#define XWA_REMASTER_COCKPIT_BUTTONS_H

/* The buttons of the cockpit that a VR hand presses.
 *
 * A material of a model can have buttons: rectangles in its texture
 * coordinates, each with the name of an input action (the `buttons` of its
 * AERON_flight_model extension). The cockpit and the other hand's model can
 * have them. Each frame, each hand is tested in one of two ways:
 *
 * - Touch, as in XWAU: the nearest point on a button material, up to 5 cm
 *   from the fingertip. The hand's model points when that point is on a
 *   button. While the trigger is held there, the model moves so that the
 *   fingertip touches the button.
 * - Point: a ray from the fingertip along the controller's aim, up to the
 *   first surface it hits. A beam shows it while the trigger is touched or
 *   the ray is on a material that has buttons. The ray stays on a button a
 *   little past its edge. Because pulling the trigger moves the ray, the
 *   trigger presses the button that the ray was on a moment before.
 *
 * A dot is drawn on the material. On a button, the button's label is drawn
 * too, and pulling the trigger does the button's action. */

#include "aeron/render.h"
#include "aeron/scene/scene3d.h"
#include "xwa_remaster/assets.h"
#include "xwa_remaster/hud_planes.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Sets the options: Cockpit Buttons on or off, Point mode (otherwise Touch
 * mode), the length of the ray in metres, and whether a hand gets a short
 * haptic tick on a button. */
void XwaRemasterCockpitButtons_SetOptions(int enabled, int point_mode, float ray_m, int haptics);

/* Tests the hands against the cockpit that the flight scene draws in this
 * frame, and does the press. `cockpit` is the cockpit's scene instance, and
 * `seat_rows` and `seat_pos` are the seat camera, as for
 * XwaRemasterVrHands_Instance. In a frame that draws no cockpit this isn't
 * called, and no hand is on a button. */
void XwaRemasterCockpitButtons_Update(const AeronSceneMeshInstance* cockpit, const float seat_rows[9],
									  const float seat_pos[3]);

/* Whether the hand's model points: in Touch mode the fingertip is near a
 * button, and in Point mode the beam shows. `hand` is 0 for the left hand, 1
 * for the right. */
int XwaRemasterCockpitButtons_Pointing(int hand);
/* Whether the hand's trigger would press a button. The trigger must then
 * not reach the bindings. */
int XwaRemasterCockpitButtons_OnButton(int hand);
/* Touch mode: while the trigger is held on a button, gives the scene offset
 * that moves the hand's fingertip onto the button. Returns 0 otherwise. */
int XwaRemasterCockpitButtons_FingerOffset(int hand, float out[3]);

/* Prepares the beams, the dots and the labels on the HUD's planes, outside
 * any pass.
 * `planes` is NULL when the HUD's markers aren't on planes: nothing is
 * drawn then. The seat camera is this frame's. */
void XwaRemasterCockpitButtons_PrepareMarkers(AeronCommandBuffer* cmd, XwaRemasterAssets* assets,
											  const XwaRemasterHudPlanes* planes, const float seat_rows[9],
											  const float seat_pos[3], int target_w, int target_h);
/* Draws them into a view's image, after the HUD's markers. `view` is as for
 * XwaRemasterHud_RenderMarkerPlanes. */
void XwaRemasterCockpitButtons_RenderMarkers(AeronCommandBuffer* cmd, AeronRenderPass* pass,
											 AeronRenderTarget* target, const float view[12]);
void XwaRemasterCockpitButtons_Shutdown(void);

#ifdef __cplusplus
}
#endif

#endif
