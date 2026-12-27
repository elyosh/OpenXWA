#include "xwa_runtime/runtime/frontend_task.h"

#include "aeron/compat/host.h"
#include "xwa/audio/music.h"
#include "xwa/config/game_config.h"
#include "xwa/frontend/concourse.h"
#include "xwa/frontend/frontend_bootstrap.h"
#include "xwa/frontend/frontend_cursor.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_file_stream.h"
#include "xwa/frontend/frontend_input.h"
#include "xwa/frontend/frontend_resources.h"
#include "xwa/frontend/frontend_screen.h"
#include "xwa/frontend/frontend_sound.h"
#include "xwa/frontend/frontend_state.h"
#include "xwa/frontend/frontend_text.h"
#include "xwa/net/net.h"
#include "xwa/render/renderer.h"
#include "xwa/render/renderer_internal.h"
#include "xwa/render/std3d_device.h"
#include "xwa/util/memory.h"
#include "xwa/util/time.h"
#include "xwa/xwa_options.h"
#include "xwa_runtime/compat/crt_random.h"
#include "xwa_runtime/config/game_config_load.h"
#include "xwa_runtime/frontend/modal_dialogs.h"
#include "xwa_runtime/frontend/modal_screen.h"
#include "xwa_runtime/net/network_session.h"
#include "xwa_runtime/render/render_state_presets.h"
#include "xwa_runtime/runtime/film_benchmark.h"
#include "xwa_runtime/runtime/frontend_launch.h"
#include "xwa_runtime/snapshot/snapshot.h"
#include "xwa_runtime/timing/host_clock.h"

#include <string.h>

enum {
	XWA_FRONTEND_FPS = 24,
	XWA_FRONTEND_BPP = 16,
};

static uint64_t g_xwaFrontendNextFrameElapsedUs;
static int g_xwaFrontendShouldQuit;

/* Installs the callback state that original FrontendDisplay_Init @ 0x53ED60 wrote into
   g_frontState.screenStates[0] before entering FrontendDisplay_RunMainLoop. */
static void XwaFrontendTask_SetInitialCallbacks(FrontendScreenUpdateFn updateFn,
												FrontendScreenExitFn exitFn) {
	memset(g_frontState.screenStates, 0, sizeof(g_frontState.screenStates));
	g_frontState.screenStackTop = 0;
	g_frontState.screenCallbacksDirty = 0;
	g_frontState.pendingScreenUpdateFn = 0;
	XwaModalScreen_Reset();
	g_frontState.screenStates[0].updateFn = updateFn;
	g_frontState.screenStates[0].exitFn = exitFn;
	g_frontState.frameCounter = 0;
}

/* TODO: Port the rest of FrontendDisplay_Shutdown @ 0x53E160 (fonts, screen-stack images,
   resource tables, string table, surface/device release). */
void XwaFrontendTask_Shutdown(void) { FrontendSound_ShutdownDirectSound(); }

/* Start values for state that the original sets in FrontendDisplay_Init @ 0x53ED60 and when it
   lists the DirectDraw drivers. */
static int XwaFrontendTask_InitState(void) {
	DisplayDriverEntry* driver;

	if (g_frontState.resourceTable == NULL) {
		g_frontState.resourceTable =
			(ResourceEntry*)Mem_Alloc(FRONT_IMAGE_MAX_RESOURCES * sizeof(ResourceEntry));
		if (g_frontState.resourceTable == NULL) {
			return 0;
		}
		memset(g_frontState.resourceTable, 0, FRONT_IMAGE_MAX_RESOURCES * sizeof(ResourceEntry));
	}
	g_frontState.clipMaxX = 639;
	g_frontState.clipMaxY = 479;

	/* Aeron has one display driver, which supports every resolution. */
	driver = &g_frontState.displayDriverTable[0];
	strcpy(driver->name, "Aeron D3D Renderer");
	memset(driver->supports16bpp, 1, sizeof(driver->supports16bpp));
	memset(driver->supports8bpp, 1, sizeof(driver->supports8bpp));
	g_frontState.displayDriverCount = 1;
	return 1;
}

void XwaFrontendTask_InitRenderSettings(void) {
	/* Original frontend render globals before Flight_Main applies flight graphics config. */
	g_useHardware3D = 1;
	g_bilinearEnabled = 1;
	g_hwMipmapFilter = std3D_SetMipmapFilter(2);
	g_keepFullResTextures = 1;
	g_localLightsLevel = 1;
	g_specularEnabled = 1;
	g_dirLightingEnabled = 1;
	g_forcedLodLevel = 0;
	XwaRenderStatePresets_Init();
}

void XwaFrontendTask_FreeSurfaces(void) {
	if (g_frontState.backBufferLocked) {
		FrontendDisplay_UnlockBackBuffer();
	}
	Frontend3D_ShutdownDevice();
	if (g_frontState.offscreenSurface) {
		g_frontState.offscreenSurface->lpVtbl->Release(g_frontState.offscreenSurface);
	}
	if (g_frontState.backBufferSurface) {
		g_frontState.backBufferSurface->lpVtbl->Release(g_frontState.backBufferSurface);
	}
	if (g_frontState.frontSurface) {
		g_frontState.frontSurface->lpVtbl->Release(g_frontState.frontSurface);
	}
	if (g_frontState.primarySurface) {
		g_frontState.primarySurface->lpVtbl->Release(g_frontState.primarySurface);
	}
	if (g_frontState.ddPalette) {
		g_frontState.ddPalette->lpVtbl->Release(g_frontState.ddPalette);
	}
	Mem_Free(g_frontState.offscreenBackupBuffer);
	g_frontState.offscreenSurface = 0;
	g_frontState.backBufferSurface = 0;
	g_frontState.frontSurface = 0;
	g_frontState.primarySurface = 0;
	g_frontState.ddPalette = 0;
	g_frontState.offscreenBackupBuffer = 0;
	g_drawSurfacePtr = 0;
	g_frontState.drawSurfacePitch = 0;
	g_savedDrawSurfacePitch = 0;
	g_frontState.backBufferPitch = 0;
	g_frontState.offscreenSurfacePitch = 0;
	g_frontState.frontSurfacePitch = 0;
	g_frontState.backBufferLocked = 0;
}

/* Tick-model replacement for the non-returning original FrontendDisplay_Init @ 0x53ED60
   entry into FrontendDisplay_RunMainLoop @ 0x53E760. */
int XwaFrontendTask_Init(void) {
	FrontendScreenUpdateFn updateFn;
	FrontendScreenExitFn exitFn;
	int (*modeInitFn)(void);

	if (!XwaFrontendTask_InitState()) {
		return 0;
	}
	srand(GetTickCount());

	/* Allocate the frontend sound-buffer/voice tables (original FrontendDisplay_Init @ 0x53ED60) and
	   bring up the DirectSound->Aeron device (original FrontendSound_InitDirectSound @ 0x538100, invoked
	   from FrontendDisplay_InitMainWindow during boot). Allocation sizes use sizeof so the wider 64-bit
	   pointer in each record is accounted for instead of the original 32-bit byte counts. */
	if (g_frontState.frontendSoundBuffers == NULL) {
		g_frontState.frontendSoundBuffers =
			(FrontendSoundBufferRecord*)Mem_Alloc(128 * sizeof(FrontendSoundBufferRecord));
	}
	if (g_frontState.frontendSoundVoices == NULL) {
		g_frontState.frontendSoundVoices =
			(FrontendSoundVoice*)Mem_Alloc(FRONTEND_SOUND_VOICE_COUNT * sizeof(FrontendSoundVoice));
	}
	if (g_frontState.frontendSoundBuffers != NULL && g_frontState.frontendSoundVoices != NULL) {
		FrontendSound_InitDirectSound(0);
	}

	/* TODO: Recover remaining FrontendDisplay_Init startup side effects that are not yet covered by
	   Aeron/static storage replacements. */
	XwaGameConfig_Load();

	if (XwaFilmBenchmark_IsRequested()) {
		/* As with skipintro, but the first screen starts the film. */
		updateFn = XwaFilmBenchmark_StartScreen;
		exitFn = 0;
		modeInitFn = Frontend_LoadResources;
	} else if (g_optSkipIntro || g_optIsHost || g_optIsClient) {
		updateFn = Concourse_Update;
		exitFn = Concourse_Exit;
		modeInitFn = Frontend_LoadResources;
	} else {
		updateFn = FrontendBootstrap_RunIntroAndEnterConcourse;
		exitFn = 0;
		modeInitFn = FrontendBootstrap_InitMode;
	}

	g_frontState.displayBpp = XWA_FRONTEND_BPP;
	FrontendDisplay_SetFrameRate(XWA_FRONTEND_FPS);
	/* Bring up the DirectDraw device before the surfaces. The original does this in
	   FrontendDisplay_InitMainWindow @0x53EB30 (DirectDrawCreate -> g_frontState.directDrawPrimary,
	   then g_frontState.directDraw = g_frontState.directDrawPrimary); its Win32 window creation is owned by
	   Aeron in the port, so only the device bring-up is reproduced here. */
	if (DirectDrawCreate_Compat(NULL, &g_frontState.directDrawPrimary, NULL)) {
		XwaFrontendTask_Shutdown();
		return 0;
	}
	g_frontState.directDraw = g_frontState.directDrawPrimary;
	/* Enumerate WinMM joysticks (original FrontendDisplay_InitMainWindow also calls this). */
	Joystick_InitDevices();
	if (!FrontendDisplay_InitSurfaces()) {
		XwaFrontendTask_Shutdown();
		return 0;
	}
	if (FrontendText_LoadFont(20) != 1) {
		XwaFrontendTask_FreeSurfaces();
		XwaFrontendTask_Shutdown();
		return 0;
	}
	FrontendCursor_Init();
	FrontendCursor_HideOsCursor();

	XwaFrontendTask_SetInitialCallbacks(updateFn, exitFn);
	if (modeInitFn != 0 && modeInitFn()) {
		XwaFrontendTask_FreeSurfaces();
		XwaFrontendTask_Shutdown();
		return 0;
	}

	g_xwaFrontendShouldQuit = 0;
	g_xwaFrontendNextFrameElapsedUs = XwaTime_GetElapsedUs();
	return 1;
}

/* XwaPort-level replacement for the inactive g_appActive branch of original
   FrontendDisplay_RunMainLoop @ 0x53E760. Aeron already pumped events; keep the
   latest submitted frontend frame visible and prevent deadline catch-up. */
void XwaFrontendTask_Pause(void) {
	/* Aeron retains the last presented frame when a tick submits nothing, so the
	   paused (unfocused) frontend stays on screen with no re-present needed. */
	g_xwaFrontendNextFrameElapsedUs = XwaTime_GetElapsedUs();
}

void XwaFrontendTask_ServiceFrameSystems(void) {
	Joystick_UpdateState(0);
	Joystick_UpdateState(1);
	/* While it connects, the session reads the packets itself. */
	if (!XwaNetworkSession_IsConnecting()) {
		Net_PumpIncomingPackets();
	}
	Music_Update();
}

/* Tick-model replacement for the active loop body of original
   FrontendDisplay_RunMainLoop @ 0x53E760. */
void XwaFrontendTask_Tick(void) {
	XwaModalScreenStatus modalStatus;
	uint64_t nowUs;
	int result;

	if (g_xwaFrontendShouldQuit) {
		return;
	}

	FrontendFileStream_ServiceSlots();
	nowUs = XwaTime_GetElapsedUs();
	if (nowUs < g_xwaFrontendNextFrameElapsedUs) {
		return;
	}

	g_xwaFrontendNextFrameElapsedUs =
		nowUs + XwaTime_GetLegacyTimerIntervalUs((uint32_t)g_frontState.frameIntervalMs);
	g_frontState.netReadyPlayerLeftThisFrame = 0;
	XwaFrontendTask_ServiceFrameSystems();
	/* Original RunMainLoop also handled CDAudio resume/track-end work here. CD audio is intentionally
	   not ported because it is not used by the original game frontend flow. */

	if (XwaModalScreen_IsActive()) {
		modalStatus = XwaModalScreen_Tick();
		if (modalStatus == XWA_MODAL_SCREEN_DONE) {
			XwaModalScreen_End();
		} else if (modalStatus == XWA_MODAL_SCREEN_QUIT || modalStatus == XWA_MODAL_SCREEN_FAILED) {
			g_xwaFrontendShouldQuit = 1;
		}
	} else {
		result = XwaModalScreen_RunTopScreen();
		if (result == 1 || result == 2) {
			g_xwaFrontendShouldQuit = 1;
		}
		XwaModalDialog_OpenMessage();
	}

	/* Draw-then-present, matching the original RunMainLoop @0x53E760: the frame
	   update renders into the back buffer, then PresentFrame composites and
	   submits it via the DirectDraw shim. */
	FrontendFileStream_ServiceSlots();
	if (XwaFrontendLaunch_IsPending()) {
		/* The original starts the flight inside this frame, so it never shows
		   it. The image before it stays on screen while the players wait for
		   each other. */
		if (g_frontState.backBufferLocked) {
			FrontendDisplay_UnlockBackBuffer();
		}
		XwaSnapshot_RetainFrame();
	} else {
		FrontendDisplay_PresentFrame();
	}
	FrontendDisplay_ClearPresentFrameReady();
}

int XwaFrontendTask_ShouldQuit(void) { return g_xwaFrontendShouldQuit; }

/* Returns the delay until the original GetTickCount/g_frontState.frameIntervalMs throttle
   in FrontendDisplay_RunMainLoop @ 0x53E760 is ready for another iteration. */
uint64_t XwaFrontendTask_NextWakeDelayUs(void) {
	const uint64_t nowUs = XwaTime_GetElapsedUs();
	return g_xwaFrontendNextFrameElapsedUs > nowUs ? g_xwaFrontendNextFrameElapsedUs - nowUs : 0;
}
