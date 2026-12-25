#ifndef XWA_RUNTIME_FRONTEND_MODAL_SCREEN_H
#define XWA_RUNTIME_FRONTEND_MODAL_SCREEN_H

/* The port's version of FrontendScreen_RunModal @ 0x541890. The exe's function
 * only returns when the modal screen closes. The port can't wait inside a call,
 * so its modal screens run over several ticks: XwaModalScreen_Begin opens the
 * screen, the frontend task or the flight modal calls XwaModalScreen_Tick for
 * each frame, and XwaModalScreen_End closes the screen. */

#include "xwa/frontend/frontend_screen.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum XwaModalScreenStatus {
	XWA_MODAL_SCREEN_INACTIVE = -1,
	XWA_MODAL_SCREEN_RUNNING = 0,
	XWA_MODAL_SCREEN_DONE = 1,
	XWA_MODAL_SCREEN_QUIT = 2,
	XWA_MODAL_SCREEN_FAILED = 3,
} XwaModalScreenStatus;

/* Opens a modal screen over the current one. `cleanupFn` runs when the screen
 * closes and can be NULL. Returns 0 when the screen can't open. */
int XwaModalScreen_Begin(FrontendScreenUpdateFn updateFn, FrontendRect* screenRect, void (*cleanupFn)(void));
/* Runs one frame of the modal screen. */
XwaModalScreenStatus XwaModalScreen_Tick(void);
/* Closes the top modal screen. Does nothing when none is open. */
void XwaModalScreen_End(void);
int XwaModalScreen_IsActive(void);
XwaModalScreenStatus XwaModalScreen_GetStatus(void);
/* Forgets all modal screens, for a new frontend session. */
void XwaModalScreen_Reset(void);

/* Runs one frame of the top screen: the part that FrontendDisplay_RunMainLoop
 * @ 0x53E760 and FrontendDisplay_RunFrame @ 0x53FD00 have in common. Returns
 * the result of the screen's update function. The host handles the window
 * messages, the frame rate and the presentation. */
int XwaModalScreen_RunTopScreen(void);

#ifdef __cplusplus
}
#endif

#endif
