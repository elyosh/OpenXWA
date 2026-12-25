#include "xwa_runtime/runtime/flight_modal.h"

#include "xwa/audio/sound.h"
#include "xwa/config/game_config.h"
#include "xwa/flight/film.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/flight_display.h"
#include "xwa/frontend/frontend_color.h"
#include "xwa/frontend/frontend_cursor.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_draw.h"
#include "xwa/frontend/frontend_image.h"
#include "xwa/frontend/frontend_input.h"
#include "xwa/frontend/frontend_sound.h"
#include "xwa/frontend/frontend_state.h"
#include "xwa/frontend/frontend_text.h"
#include "xwa/input/dinput.h"
#include "xwa/render/renderer.h"
#include "xwa/render/renderer_internal.h"
#include "xwa_runtime/frontend/modal_screen.h"
#include "xwa_runtime/timing/host_clock.h"

#include <string.h>

static uint8_t g_xwaFlightModalSavedSound3DEnabled;
static int g_xwaFlightModalActive;
static uint64_t g_xwaFlightModalNextFrameElapsedUs;
static int g_xwaFlightModalOptionsOpen;
static int g_xwaFlightModalFilmNameOpen;

/* Clear a flight surface to black via DDBLT_COLORFILL, restoring the primary on
 * DDERR_SURFACELOST and retrying on DDERR_WASSTILLDRAWING. */
static void XwaFlightModal_ClearSurfaceToBlack(IDirectDrawSurface* surface) {
	DDBLTFX fx;
	HRESULT hr;

	fx.dwSize = 100;
	fx.dwFillColor = 0;
	do {
		hr = surface->lpVtbl->Blt(surface, NULL, NULL, NULL, DDBLT_COLORFILL, &fx);
	} while (
		hr &&
		(hr != DX_DDERR_SURFACELOST || !g_flightPrimarySurface->lpVtbl->Restore(g_flightPrimarySurface)) &&
		hr == DX_DDERR_WASSTILLDRAWING);
}

/* Gives the frontend the flight's primary and back buffers, and two new surfaces of the same size to draw on,
 * like the start of FlightDisplay_RunRestrictedOptionsModal @ 0x50C740. */
static int XwaFlightModal_AttachSurfaces(void) {
	DDSURFACEDESC desc;

	if (g_surfaceWidth <= 0 || g_surfaceHeight <= 0) {
		return 0;
	}

	memset(&desc, 0, sizeof(desc));
	desc.dwSize = 108;
	desc.dwFlags = DDSD_CAPS | DDSD_HEIGHT | DDSD_WIDTH;
	desc.ddsCaps.dwCaps =
		g_useHardware3D ? (DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY) : DDSCAPS_OFFSCREENPLAIN;
	desc.dwHeight = g_surfaceHeight;
	desc.dwWidth = g_surfaceWidth;
	if (g_flightDirectDraw->lpVtbl->CreateSurface(g_flightDirectDraw, &desc, &g_flightOverlayOffscreenSurface,
												  NULL)) {
		return 0;
	}
	if (g_flightDirectDraw->lpVtbl->CreateSurface(g_flightDirectDraw, &desc,
												  &g_flightOverlayBackBufferSurface, NULL)) {
		if (g_flightOverlayOffscreenSurface) {
			g_flightOverlayOffscreenSurface->lpVtbl->Release(g_flightOverlayOffscreenSurface);
			g_flightOverlayOffscreenSurface = NULL;
		}
		return 0;
	}

	XwaFlightModal_ClearSurfaceToBlack(g_flightPrimarySurface);
	XwaFlightModal_ClearSurfaceToBlack(g_flightBackBufferSurface);
	XwaFlightModal_ClearSurfaceToBlack(g_flightOverlayBackBufferSurface);
	XwaFlightModal_ClearSurfaceToBlack(g_flightOverlayOffscreenSurface);
	FrontendDisplay_AttachExternalSurfaces(g_flightPrimarySurface, g_flightBackBufferSurface,
										   g_flightOverlayBackBufferSurface, g_flightOverlayOffscreenSurface,
										   g_surfaceWidth, g_surfaceHeight);

	g_xwaFlightModalSavedSound3DEnabled = g_sound3DEnabled;
	g_sound3DEnabled = 0;
	g_xwaFlightModalActive = 1;
	return 1;
}

void XwaFlightModal_DetachSurfaces(void) {
	if (!g_xwaFlightModalActive) {
		return;
	}

	g_sound3DEnabled = g_xwaFlightModalSavedSound3DEnabled;
	FrontendDisplay_DetachExternalSurfaces();
	XwaFlightModal_ClearSurfaceToBlack(g_flightPrimarySurface);
	XwaFlightModal_ClearSurfaceToBlack(g_flightBackBufferSurface);
	if (g_flightOverlayBackBufferSurface) {
		XwaFlightModal_ClearSurfaceToBlack(g_flightOverlayBackBufferSurface);
		g_flightOverlayBackBufferSurface->lpVtbl->Release(g_flightOverlayBackBufferSurface);
		g_flightOverlayBackBufferSurface = NULL;
	}
	if (g_flightOverlayOffscreenSurface) {
		g_flightOverlayOffscreenSurface->lpVtbl->Release(g_flightOverlayOffscreenSurface);
		g_flightOverlayOffscreenSurface = NULL;
	}
	g_xwaFlightModalActive = 0;
	g_xwaFlightModalNextFrameElapsedUs = 0;
	DInput_DrainKeyboardEvents();
}

/* Opens a frontend screen over the flight. */
static int XwaFlightModal_OpenScreen(FrontendScreenUpdateFn updateFn) {
	FrontendRect rect;

	Keyboard_FlushCharBuffer();
	FrontendCursor_LoadResources();
	FrontImage_RebuildPaletteCache();
	FrontendColor_Init();
	FrontendText_SetGlyphGradientBg(g_colorNearBlack);
	FrontendSound_LoadList("sfx\\sfx.lst");
	FrontendCursor_Show();
	FrontendDraw_RectAssign(&rect, 0, 0, 639, 479);
	g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	if (!XwaModalScreen_Begin(updateFn, &rect, NULL)) {
		FrontendCursor_Hide();
		FrontendDisplay_UnlockBackBuffer();
		FrontendCursor_FreeResources();
		FrontendSound_UnloadList("sfx\\sfx.lst");
		return 0;
	}
	return 1;
}

/* Returns 1 when the screen has ended, after freeing its resources. */
static int XwaFlightModal_CloseEndedScreen(void) {
	XwaModalScreenStatus status;

	status = XwaModalScreen_GetStatus();
	if (status != XWA_MODAL_SCREEN_INACTIVE && status != XWA_MODAL_SCREEN_DONE) {
		return 0;
	}

	FrontendCursor_Hide();
	FrontendDisplay_UnlockBackBuffer();
	FrontendDisplay_ClearBackBuffer();
	FrontendDisplay_ClearOffscreenSurface();
	FrontendDisplay_PresentFrame();
	FrontendDisplay_ClearBackBuffer();
	FrontendCursor_FreeResources();
	FrontendSound_UnloadList("sfx\\sfx.lst");
	return 1;
}

/* The port's version of Config_RunRestrictedOptionsModal @ 0x528150. Returns 0
 * until the options close. */
static int XwaFlightModal_RunOptionsScreen(void) {
	if (g_xwaFlightModalOptionsOpen) {
		if (!XwaFlightModal_CloseEndedScreen()) {
			return 0;
		}
		g_configRestrictedOptionsModalActive = 0;
		g_xwaFlightModalOptionsOpen = 0;
		return g_configDatapadQuitConfirmed;
	}

	g_configRestrictedOptionsModalActive = 1;
	g_configDatapadQuitConfirmed = 0;
	g_xwaFlightModalOptionsOpen = XwaFlightModal_OpenScreen(Config_OptionsDatapadUpdate);
	if (!g_xwaFlightModalOptionsOpen) {
		g_configRestrictedOptionsModalActive = 0;
	}
	return 0;
}

/* The port's version of FilmNamePrompt_Run @ 0x541760. Returns NULL until the
 * prompt closes. */
static char* XwaFlightModal_RunFilmNameScreen(void) {
	if (g_xwaFlightModalFilmNameOpen) {
		if (!XwaFlightModal_CloseEndedScreen()) {
			return NULL;
		}
		g_xwaFlightModalFilmNameOpen = 0;
		return g_filmNamePromptName;
	}

	g_xwaFlightModalFilmNameOpen = XwaFlightModal_OpenScreen(FilmNamePrompt_Update);
	return NULL;
}

static void XwaFlightModal_ArmClock(void) {
	g_xwaFlightModalNextFrameElapsedUs =
		XwaTime_GetElapsedUs() + XwaTime_GetLegacyTimerIntervalUs((uint32_t)g_frontState.frameIntervalMs);
}

static XwaModalScreenStatus XwaFlightModal_PumpFrame(void) {
	XwaModalScreenStatus modalStatus;
	uint64_t nowUs;

	/* Draw-then-present: tick the modal (which renders into the frontend back
	   buffer), then PresentFrame composites and submits it via the shim. The
	   flight sim is paused while the modal is up, so it submits nothing and no
	   render-submission clearing is needed. */
	modalStatus = XwaModalScreen_GetStatus();
	if (modalStatus == XWA_MODAL_SCREEN_RUNNING) {
		nowUs = XwaTime_GetElapsedUs();
		if (nowUs < g_xwaFlightModalNextFrameElapsedUs) {
			return modalStatus;
		}
		g_xwaFlightModalNextFrameElapsedUs =
			nowUs + XwaTime_GetLegacyTimerIntervalUs((uint32_t)g_frontState.frameIntervalMs);
		modalStatus = XwaModalScreen_Tick();
	}
	FrontendDisplay_PresentFrame();
	return modalStatus;
}

int XwaFlightModal_Pump(void) {
	XwaModalScreenStatus modalStatus;

	if (!g_xwaFlightModalActive) {
		return 1;
	}

	modalStatus = XwaFlightModal_PumpFrame();
	return modalStatus == XWA_MODAL_SCREEN_DONE || modalStatus == XWA_MODAL_SCREEN_QUIT ||
		   modalStatus == XWA_MODAL_SCREEN_FAILED || modalStatus == XWA_MODAL_SCREEN_INACTIVE;
}

static int XwaFlightModal_Tick(void) {
	XwaModalScreenStatus modalStatus;

	modalStatus = XwaFlightModal_PumpFrame();
	if (modalStatus == XWA_MODAL_SCREEN_DONE || modalStatus == XWA_MODAL_SCREEN_QUIT ||
		modalStatus == XWA_MODAL_SCREEN_FAILED) {
		XwaModalScreen_End();
		/* A completed nested dialog resumes the outer flight options modal. */
		return !XwaModalScreen_IsActive();
	}

	return modalStatus == XWA_MODAL_SCREEN_INACTIVE;
}

int XwaFlightModal_RunRestrictedOptions(void) {
	int finished;
	int result;

	if (!g_xwaFlightModalActive) {
		DInput_DrainKeyboardEvents();
		if (!XwaFlightModal_AttachSurfaces()) {
			return 0;
		}
		result = XwaFlightModal_RunOptionsScreen();
		if (XwaModalScreen_GetStatus() == XWA_MODAL_SCREEN_FAILED) {
			XwaFlightModal_DetachSurfaces();
			return result;
		}
		XwaFlightModal_ArmClock();
	}

	finished = XwaFlightModal_Tick();
	result = XwaFlightModal_RunOptionsScreen();
	if (!finished && XwaModalScreen_GetStatus() != XWA_MODAL_SCREEN_INACTIVE) {
		return 0;
	}

	XwaFlightModal_DetachSurfaces();
	return result;
}

char* XwaFlightModal_RunFilmNamePrompt(void) {
	int finished;
	char* filmName;

	if (!g_xwaFlightModalActive) {
		DInput_DrainKeyboardEvents();
		if (!XwaFlightModal_AttachSurfaces()) {
			return NULL;
		}
		filmName = XwaFlightModal_RunFilmNameScreen();
		if (XwaModalScreen_GetStatus() == XWA_MODAL_SCREEN_FAILED) {
			XwaFlightModal_DetachSurfaces();
			return filmName;
		}
		XwaFlightModal_ArmClock();
	}

	finished = XwaFlightModal_Tick();
	filmName = XwaFlightModal_RunFilmNameScreen();
	if (!finished && XwaModalScreen_GetStatus() != XWA_MODAL_SCREEN_INACTIVE) {
		return NULL;
	}

	XwaFlightModal_DetachSurfaces();
	return filmName;
}

int XwaFlightModal_IsActive(void) { return g_xwaFlightModalActive; }

uint64_t XwaFlightModal_NextWakeDelayUs(void) {
	uint64_t nowUs;

	if (!g_xwaFlightModalActive || g_xwaFlightModalNextFrameElapsedUs == 0) {
		return 0;
	}
	nowUs = XwaTime_GetElapsedUs();
	return g_xwaFlightModalNextFrameElapsedUs > nowUs ? g_xwaFlightModalNextFrameElapsedUs - nowUs : 0;
}
