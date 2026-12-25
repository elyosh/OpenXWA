#include "xwa_runtime/runtime/flight_modal.h"

#include "xwa/audio/sound.h"
#include "xwa/config/game_config.h"
#include "xwa/flight/film.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/flight_display.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_screen.h"
#include "xwa/frontend/frontend_state.h"
#include "xwa/input/dinput.h"
#include "xwa/render/renderer.h"
#include "xwa/render/renderer_internal.h"
#include "xwa_runtime/timing/host_clock.h"

#include <string.h>

static uint8_t g_xwaFlightModalSavedSound3DEnabled;
static int g_xwaFlightModalActive;
static uint64_t g_xwaFlightModalNextFrameElapsedUs;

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

static void XwaFlightModal_ArmClock(void) {
	g_xwaFlightModalNextFrameElapsedUs =
		XwaTime_GetElapsedUs() + XwaTime_GetLegacyTimerIntervalUs((uint32_t)g_frontState.frameIntervalMs);
}

static FrontendScreenModalStatus XwaFlightModal_PumpFrame(void) {
	FrontendScreenModalStatus modalStatus;
	uint64_t nowUs;

	/* Draw-then-present: tick the modal (which renders into the frontend back
	   buffer), then PresentFrame composites and submits it via the shim. The
	   flight sim is paused while the modal is up, so it submits nothing and no
	   render-submission clearing is needed. */
	modalStatus = FrontendScreen_GetModalStatus();
	if (modalStatus == FRONTEND_SCREEN_MODAL_RUNNING) {
		nowUs = XwaTime_GetElapsedUs();
		if (nowUs < g_xwaFlightModalNextFrameElapsedUs) {
			return modalStatus;
		}
		g_xwaFlightModalNextFrameElapsedUs =
			nowUs + XwaTime_GetLegacyTimerIntervalUs((uint32_t)g_frontState.frameIntervalMs);
		modalStatus = FrontendScreen_TickModal();
	}
	FrontendDisplay_PresentFrame();
	return modalStatus;
}

int XwaFlightModal_Pump(void) {
	FrontendScreenModalStatus modalStatus;

	if (!g_xwaFlightModalActive) {
		return 1;
	}

	modalStatus = XwaFlightModal_PumpFrame();
	return modalStatus == FRONTEND_SCREEN_MODAL_DONE || modalStatus == FRONTEND_SCREEN_MODAL_QUIT ||
		   modalStatus == FRONTEND_SCREEN_MODAL_FAILED || modalStatus == FRONTEND_SCREEN_MODAL_INACTIVE;
}

static int XwaFlightModal_Tick(void) {
	FrontendScreenModalStatus modalStatus;

	modalStatus = XwaFlightModal_PumpFrame();
	if (modalStatus == FRONTEND_SCREEN_MODAL_DONE || modalStatus == FRONTEND_SCREEN_MODAL_QUIT ||
		modalStatus == FRONTEND_SCREEN_MODAL_FAILED) {
		FrontendScreen_EndModal();
		/* A completed nested dialog resumes the outer flight options modal. */
		return !FrontendScreen_IsModalActive();
	}

	return modalStatus == FRONTEND_SCREEN_MODAL_INACTIVE;
}

int XwaFlightModal_RunRestrictedOptions(void) {
	int finished;
	int result;

	if (!g_xwaFlightModalActive) {
		DInput_DrainKeyboardEvents();
		if (!XwaFlightModal_AttachSurfaces()) {
			return 0;
		}
		result = Config_RunRestrictedOptionsModal();
		if (FrontendScreen_GetModalStatus() == FRONTEND_SCREEN_MODAL_FAILED) {
			XwaFlightModal_DetachSurfaces();
			return result;
		}
		XwaFlightModal_ArmClock();
	}

	finished = XwaFlightModal_Tick();
	result = Config_RunRestrictedOptionsModal();
	if (!finished && FrontendScreen_GetModalStatus() != FRONTEND_SCREEN_MODAL_INACTIVE) {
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
		filmName = FilmNamePrompt_Run();
		if (FrontendScreen_GetModalStatus() == FRONTEND_SCREEN_MODAL_FAILED) {
			XwaFlightModal_DetachSurfaces();
			return filmName;
		}
		XwaFlightModal_ArmClock();
	}

	finished = XwaFlightModal_Tick();
	filmName = FilmNamePrompt_Run();
	if (!finished && FrontendScreen_GetModalStatus() != FRONTEND_SCREEN_MODAL_INACTIVE) {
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
