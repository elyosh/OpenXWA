#ifndef XWA_RUNTIME_FRONTEND_MODAL_DIALOGS_H
#define XWA_RUNTIME_FRONTEND_MODAL_DIALOGS_H

/* The port's versions of the frontend dialogs. In the exe, a call shows the
 * dialog and waits for the answer. In the port the dialog runs over several
 * frames (see modal_screen.h).
 *
 * modal_dialogs.c also has the port's versions of these functions from
 * xwa/frontend/frontend_dialog.h. The caller repeats the call on each frame
 * until it returns the answer:
 * - FrontendDialog_ShowConfirmDialog, _PromptForPilotName and _EditText return
 *   0 until the player answers.
 * - FrontendDialog_ShowDeathStarTourOutcome returns -1 until then. */

#ifdef __cplusplus
extern "C" {
#endif

/* Opens the confirmation dialog. Returns 0 when it can't open, such as when it
 * is already open. */
int XwaModalDialog_BeginConfirm(const char* line1, const char* line2, const char* line3,
								const char* okayLabel, const char* cancelLabel);
/* Returns 1 once after the player has answered, and sets `result` to 1 for OK
 * or 0 for Cancel. */
int XwaModalDialog_TakeConfirmResult(int* result);

/* The confirmations that a click on a button opens. */
typedef enum XwaConfirmClick {
	XWA_CONFIRM_CLICK_NONE = 0,
	XWA_CONFIRM_CLICK_DELETE_FILM,
	XWA_CONFIRM_CLICK_CLEAR_SKIRMISH,
	XWA_CONFIRM_CLICK_LEAVE_HOSTED_SETUP,
	XWA_CONFIRM_CLICK_LEAVE_JOINED_SETUP,
	XWA_CONFIRM_CLICK_RESTART_HOSTED_BRIEFING,
	XWA_CONFIRM_CLICK_LEAVE_JOINED_BRIEFING,
	XWA_CONFIRM_CLICK_FLY_AGAIN,
	XWA_CONFIRM_CLICK_DISCONNECT_DEBRIEF,
	XWA_CONFIRM_CLICK_SKIP_MISSION,
} XwaConfirmClick;

/* A confirmation that a click opens. The original shows it and waits for the
   answer in the same call. In the port the dialog runs over several frames,
   and the click happens on one frame only, so the caller can't just repeat
   its call. Call this on every frame of the screen, with `clicked` set on the
   frame of the click: it opens the dialog then and returns 0. On a later
   frame, it returns 1 if the player confirmed the dialog that `id` opened.
   `answered`, when not NULL, is set to 1 on the call that gets the answer,
   whether it is OK or Cancel. The lines are only used when `clicked` is
   set. */
int XwaModalDialog_ConfirmClick(XwaConfirmClick id, int clicked, int* answered, const char* line1,
								const char* line2, const char* line3, const char* okayLabel,
								const char* cancelLabel);
/* Returns 1 while the dialog that `id` opened waits for its answer to be
   taken. */
int XwaModalDialog_ConfirmClickPending(XwaConfirmClick id);

#ifdef __cplusplus
}
#endif

#endif
