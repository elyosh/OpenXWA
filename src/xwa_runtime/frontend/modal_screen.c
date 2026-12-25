#include "xwa_runtime/frontend/modal_screen.h"

#include "xwa/frontend/frontend_cursor.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_input.h"
#include "xwa/frontend/frontend_state.h"

#include "xwa_runtime/frontend/frontend_screens.h"

#include <string.h>

static int s_active;
static int s_depth;
static XwaModalScreenStatus s_status = XWA_MODAL_SCREEN_INACTIVE;
/* Set while XwaModalScreen_RunTopScreen runs a screen's functions. */
static int s_runningTopScreen;
static void (*s_cleanupFns[FRONTEND_SCREEN_MAX_STACK])(void);

int XwaModalScreen_Begin(FrontendScreenUpdateFn updateFn, FrontendRect* screenRect, void (*cleanupFn)(void)) {
	if (s_depth >= FRONTEND_SCREEN_MAX_STACK) {
		return 0;
	}

	FrontendDisplay_UnlockBackBuffer();
	if (!FrontendScreen_PushState(updateFn, screenRect)) {
		s_status = XWA_MODAL_SCREEN_FAILED;
		return 0;
	}

	g_frontState.frameCounter = s_runningTopScreen ? -1 : 0;
	memset(g_frontState.joystickButtonReleased, 0, sizeof(g_frontState.joystickButtonReleased));
	if (g_frontState.glyphScratchTtl) {
		--g_frontState.glyphScratchTtl;
	}
	FrontendMouse_ClearClicks();
	s_cleanupFns[s_depth] = cleanupFn;
	++s_depth;
	s_active = 1;
	s_status = XWA_MODAL_SCREEN_RUNNING;
	return 1;
}

XwaModalScreenStatus XwaModalScreen_Tick(void) {
	int result;

	if (!s_active) {
		return XWA_MODAL_SCREEN_INACTIVE;
	}

	if (s_status != XWA_MODAL_SCREEN_RUNNING) {
		return s_status;
	}

	result = XwaModalScreen_RunTopScreen();
	if (result == 1) {
		s_status = XWA_MODAL_SCREEN_DONE;
	} else if (result == 2) {
		s_status = XWA_MODAL_SCREEN_QUIT;
	}

	return s_status;
}

void XwaModalScreen_End(void) {
	void (*cleanupFn)(void);

	if (!s_active) {
		return;
	}

	cleanupFn = NULL;
	if (s_depth > 0) {
		--s_depth;
		cleanupFn = s_cleanupFns[s_depth];
		s_cleanupFns[s_depth] = NULL;
	}

	Keyboard_FlushCharBuffer();
	FrontendScreen_PopState();
	g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	FrontendMouse_ClearClicks();
	if (cleanupFn) {
		cleanupFn();
	}

	if (s_depth > 0) {
		s_active = 1;
		s_status = XWA_MODAL_SCREEN_RUNNING;
	} else {
		s_active = 0;
		s_status = XWA_MODAL_SCREEN_INACTIVE;
	}
}

int XwaModalScreen_IsActive(void) { return s_depth > 0; }

XwaModalScreenStatus XwaModalScreen_GetStatus(void) { return s_status; }

int XwaModalScreen_RunTopScreen(void) {
	FrontendScreenState* state;
	FrontendScreenExitFn exitFn;
	int result;

	state = &g_frontState.screenStates[g_frontState.screenStackTop];
	if (state->updateFn == NULL) {
		return 0;
	}

	g_frontState.cursorLabelText[0] = 0;
	if (g_frontState.glyphScratchTtl) {
		memset(g_frontState.glyphScratchBuffer, 0, sizeof(g_frontState.glyphScratchBuffer));
	}

	g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	if (g_drawSurfacePtr == NULL) {
		return 0;
	}

	exitFn = state->exitFn;
	s_runningTopScreen = 1;
	/* Records the screen that runs this tick, since its layout is the frontend
	   frame's layout, and counts the frame. */
	XwaFrontendScreens_NoteRun();
	result = state->updateFn(g_frontState.frameCounter);
	XwaFrontendScreens_NoteDrawn();
	if (g_frontState.screenCallbacksDirty == 1 || result == 1) {
		g_frontState.screenCallbacksDirty = 0;
		if (exitFn != NULL) {
			exitFn(g_frontState.frameCounter);
		}
	}
	s_runningTopScreen = 0;

	FrontendDisplay_UnlockBackBuffer();
	g_frontState.frontendDisplayReactivated = 0;

	if (g_frontState.pendingScreenUpdateFn != NULL) {
		FrontendScreen_PushState(g_frontState.pendingScreenUpdateFn, &g_frontState.pendingScreenRect);
		g_frontState.pendingScreenUpdateFn = NULL;
	}

	if (g_frontState.cursorVisible == 1) {
		FrontendCursor_Draw();
	}

	memset(g_frontState.joystickButtonReleased, 0, sizeof(g_frontState.joystickButtonReleased));
	++g_frontState.frameCounter;
	if (g_frontState.glyphScratchTtl) {
		--g_frontState.glyphScratchTtl;
	}
	memset(&g_frontState.mouseClickLatch, 0, sizeof(g_frontState.mouseClickLatch));
	return result;
}

void XwaModalScreen_Reset(void) {
	s_active = 0;
	s_depth = 0;
	s_status = XWA_MODAL_SCREEN_INACTIVE;
}
