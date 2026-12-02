#ifndef XWA_REMASTER_EFFECT_EDITOR_MODE_H
#define XWA_REMASTER_EFFECT_EDITOR_MODE_H

/* The effect editor's mode (docs/effect_editor_plan.md). In flight, the debug overlay's Effects menu opens
 * the editor in place of the overlay's menu bar and windows. While it's open:
 *   - the game is paused by the debug pause (XwaPort_SetDebugPause), which changes nothing in the game, so it
 *     comes back as it was;
 *   - the HUD and the cockpit aren't drawn;
 *   - the mouse isn't captured, so it moves the editor's cursor.
 * It closes with its Exit button, when the overlay is hidden, or when the flight ends or shows the map.
 *
 * The editor's UI is in src/xwa_remaster/debug, built only with the debug UI. It gives its callbacks with
 * XwaEffectEditor_SetHooks; without them, the editor can't open. */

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
/* Whether it can open now: in flight, with the overlay shown, and not on the map or in hyperspace. */
int XwaEffectEditor_CanOpen(void);
int XwaEffectEditor_Open(void);
void XwaEffectEditor_Close(void);
int XwaEffectEditor_IsOpen(void);
/* Closes it when it can't stay open. Call it once a frame, after the key that shows the overlay is read. */
void XwaEffectEditor_Check(void);

#ifdef __cplusplus
}
#endif

#endif
