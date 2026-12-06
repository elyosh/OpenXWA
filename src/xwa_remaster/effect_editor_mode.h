#ifndef XWA_REMASTER_EFFECT_EDITOR_MODE_H
#define XWA_REMASTER_EFFECT_EDITOR_MODE_H

/* The effect editor's mode. In flight, the debug overlay's Effects menu opens the editor in place of the
 * overlay's menu bar and windows. While it's open:
 *   - the game is paused by the debug pause (XwaPort_SetDebugPause), which changes nothing in the game, so it
 *     comes back as it was;
 *   - the HUD and the cockpit aren't drawn;
 *   - the mouse isn't captured, so it moves the editor's cursor;
 *   - the view shows the editor's camera, which is a head pose (XwaEffectEditor_SetViewPose).
 * It closes with its Exit button, when the overlay is hidden, or when the flight ends or shows the map.
 * Closing removes the test craft (test_craft.h) before the game goes on.
 *
 * The editor's UI is in src/xwa_remaster/debug. It gives its callbacks with XwaEffectEditor_SetHooks;
 * without them, the editor can't open. */

#ifdef __cplusplus
extern "C" {
#endif

typedef struct XwaEffectEditorHooks {
	/* draws the editor's window, each frame while it's open (Aeron_DebugSetApplication) */
	void (*draw)(void* user);
	/* after it opens, and before it closes */
	void (*opened)(void);
	void (*closing)(void);
} XwaEffectEditorHooks;

void XwaEffectEditor_SetHooks(const XwaEffectEditorHooks* hooks);
/* Returns whether it can open now: in flight, with the overlay shown, not on the map or in hyperspace, and
   not in a network session, where the debug pause doesn't pause and the test craft would change the game. */
int XwaEffectEditor_CanOpen(void);
int XwaEffectEditor_Open(void);
void XwaEffectEditor_Close(void);
int XwaEffectEditor_IsOpen(void);
/* Closes it when it can't stay open. Call it once a frame, after the key that shows the overlay is read. */
void XwaEffectEditor_Check(void);

struct AeronViewPose;
/* The editor's camera, as a head pose relative to the game camera (aeron/scene/view_rig.h). It's the identity
 * when the editor opens. */
void XwaEffectEditor_SetViewPose(const struct AeronViewPose* pose);
/* Gives the editor's camera while it's open; returns 0 when it's closed. */
int XwaEffectEditor_ViewPose(struct AeronViewPose* out);

#ifdef __cplusplus
}
#endif

#endif
