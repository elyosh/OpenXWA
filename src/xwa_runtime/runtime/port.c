#include "xwa_runtime/runtime/port.h"

#include "aeron/aeron.h"
#include "aeron/compat/ddraw.h"
#include "aeron/compat/dplay_directory.h"
#include "aeron/compat/host.h"
#include "aeron/time.h"
#include "aeron/vfs.h"
#include "xwa/assets/file_io.h"
#include "xwa/assets/linez.h"
#include "xwa/assets/opt_model.h"
#include "xwa/assets/sprite_resource.h"
#include "xwa/assets/string_table.h"
#include "xwa/assets/ui_string.h"
#include "xwa/audio/imuse/imhost.h"
#include "xwa/config/game_config.h"
#include "xwa/config/pilot.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/flight_display.h"
#include "xwa/frontend/frontend_dialog.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_flight.h"
#include "xwa/frontend/frontend_input.h"
#include "xwa/frontend/frontend_mission_session.h"
#include "xwa/frontend/frontend_resources.h"
#include "xwa/frontend/frontend_state.h"
#include "xwa/frontend/frontend_string.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/input/forcefeedback.h"
#include "xwa/net/net.h"
#include "xwa/render/renderer.h"
#include "xwa/util/debug.h"
#include "xwa/util/memory.h"
#include "xwa/xwa_options.h"
#include "xwa_runtime/audio/sound_banks.h"
#include "xwa_runtime/camera/camera_motion.h"
#include "xwa_runtime/config/modern_audio_options.h"
#include "xwa_runtime/config/modern_camera_shake_options.h"
#include "xwa_runtime/config/modern_input_options.h"
#include "xwa_runtime/config/modern_speed_effect_options.h"
#include "xwa_runtime/config/modern_sun_options.h"
#include "xwa_runtime/config/modern_video_options.h"
#include "xwa_runtime/frontend/awards.h"
#include "xwa_runtime/frontend/concourse_layout.h"
#include "xwa_runtime/frontend/family_missions.h"
#include "xwa_runtime/frontend/frontend_config.h"
#include "xwa_runtime/frontend/frontend_fonts.h"
#include "xwa_runtime/frontend/frontend_geometry.h"
#include "xwa_runtime/frontend/frontend_screens.h"
#include "xwa_runtime/frontend/frontend_video.h"
#include "xwa_runtime/frontend/room_anims.h"
#include "xwa_runtime/frontend/side_panels.h"
#include "xwa_runtime/input/capture.h"
#include "xwa_runtime/input/controller_mapping.h"
#include "xwa_runtime/input/input_bridge.h"
#include "xwa_runtime/input/keyboard_mapping.h"
#include "xwa_runtime/input/mouse_flight.h"
#include "xwa_runtime/input/rumble_provider.h"
#include "xwa_runtime/input/winmm_joystick_provider.h"
#include "xwa_runtime/models/ai_attack.h"
#include "xwa_runtime/models/cockpit_lights.h"
#include "xwa_runtime/models/craft_definitions.h"
#include "xwa_runtime/models/craft_hud.h"
#include "xwa_runtime/models/craft_hyperspace.h"
#include "xwa_runtime/models/craft_weapons.h"
#include "xwa_runtime/models/docking.h"
#include "xwa_runtime/models/effects.h"
#include "xwa_runtime/models/explosions.h"
#include "xwa_runtime/models/flight_config.h"
#include "xwa_runtime/models/formations.h"
#include "xwa_runtime/models/hangar_crafts.h"
#include "xwa_runtime/models/hangars.h"
#include "xwa_runtime/models/headlights.h"
#include "xwa_runtime/models/mag_pulse.h"
#include "xwa_runtime/models/mission_backdrops.h"
#include "xwa_runtime/models/mission_settings.h"
#include "xwa_runtime/models/model_source.h"
#include "xwa_runtime/models/object_limits.h"
#include "xwa_runtime/models/projectiles.h"
#include "xwa_runtime/models/shield_recharge.h"
#include "xwa_runtime/models/turret_ignore.h"
#include "xwa_runtime/models/vr_hands.h"
#include "xwa_runtime/models/warhead_lock.h"
#include "xwa_runtime/models/weapon_rates.h"
#include "xwa_runtime/models/weapon_stats.h"
#include "xwa_runtime/net/network_session.h"
#include "xwa_runtime/render/render_device.h"
#include "xwa_runtime/runtime/fatal_error.h"
#include "xwa_runtime/runtime/film_benchmark.h"
#include "xwa_runtime/runtime/flight_modal.h"
#include "xwa_runtime/runtime/flight_pause_task.h"
#include "xwa_runtime/runtime/flight_task.h"
#include "xwa_runtime/runtime/frontend_launch.h"
#include "xwa_runtime/runtime/frontend_task.h"
#include "xwa_runtime/runtime/game_files.h"
#include "xwa_runtime/runtime/movie_task.h"
#include "xwa_runtime/runtime/original_film.h"
#include "xwa_runtime/runtime/presentation.h"
#include "xwa_runtime/snapshot/snapshot.h"
#include "xwa_runtime/text/game_strings.h"
#include "xwa_runtime/text/text_overrides.h"
#include "xwa_runtime/timing/host_clock.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

static int g_xwaPortInitialized;
static int g_xwaPortShouldQuit;
static int g_xwaPortHadFocus;
/* One-way latch: the window has held input focus at least once since init.
 * The frontend/movie focus pause only engages after this is set, so a launch
 * where the OS never handed focus back (setup dialogs, background start) does
 * not begin as a silent freeze. */
static int g_xwaPortEverHadFocus;
static int g_xwaPortClassicFlightRenderingEnabled = 1;
static char g_xwaPortCommandLine[1024];
/* Flight mouse capture. Relative mode is re-asserted on every flight tick, so a
 * manual release has to be latched here instead of applied once. */
static int g_xwaPortMouseCaptureSuspended;
/* Cached OS cursor visibility. Aeron_SetRelativeMouseMode hides the cursor on
 * every transition and never restores it, so visibility is driven explicitly
 * next to each capture decision; -1 forces the first call through. */
static int g_xwaPortHostCursorVisible = -1;

/* A classic surface keeps its own shape in the frame: 4:3 for the frontend's
 * 640x480 surfaces, 16:9 for the 1920x1080 flight screen. */
static AeronDx5Rect XwaPort_Dx5PresentationRect(void* context, int surfaceWidth, int surfaceHeight) {
	XwaPresentationRect rect =
		XwaPresentation_AspectFit(surfaceWidth, surfaceHeight, XwaPresentation_Frame2D());
	(void)context;
	if (rect.width <= 0 || rect.height <= 0) {
		rect = XwaPresentation_ClassicSafeFrame();
	}
	return (AeronDx5Rect) { rect.x, rect.y, rect.width, rect.height };
}

static void XwaPort_Dx5Presented(void* context, int surfaceWidth, int surfaceHeight) {
	(void)context;
	XwaSnapshot_EmitSurfaceEvent(XWA_SURFACE_EVENT_PRESENT, 0, 0, surfaceWidth - 1, surfaceHeight - 1);
}

static const char XWA_STRING_DATA_TAG[] = "STRINGDATA";

enum {
	XWA_STRING_DATA_INITIAL_BYTES = 0xa410,
};

static void XwaPort_FreeStartupAssets(void) {
	if (g_stringDataHandle != 0) {
		Memory_FreeHandle(XWA_STRING_DATA_TAG, g_stringDataHandle);
		g_stringDataHandle = 0;
	}

	Linez_FreeDict();
	SpriteResource_FreeGroups();
}

static void XwaPort_ApplyClassicFlightRenderingPolicy(void) {
	/* While the loading screen is held, keep its last classic image on screen.
	 * This hides the black flip of the detach, and anything presented after it,
	 * until the hold ends. */
	const int suppress =
		(XwaFlightTask_IsActive() && !XwaFlightModal_IsActive() && !g_xwaPortClassicFlightRenderingEnabled) ||
		XwaFlightTask_IsHoldingLoadingScreen();
	AeronDx5_SetClassicFlightRenderingSuppressed(suppress);
}

void XwaPort_SetClassicFlightRenderingEnabled(int enabled) {
	g_xwaPortClassicFlightRenderingEnabled = enabled ? 1 : 0;
}

void XwaPort_SubmitRetainedClassicFrame(void) { AeronDx5_ForceSubmitRetainedFrame(); }

void XwaPort_SetClassicFlightFrameActive(int active) { AeronDx5_SetClassicFlightFrameActive(active); }

int XwaPort_IsClassicFlightFrameDiscarded(void) { return AeronDx5_IsClassicFlightFrameDiscarded(); }

uint64_t XwaPort_GetClassicFlightFrameSerial(void) { return AeronDx5_GetClassicFlightFrameSerial(); }

void XwaPort_SetCommandLine(const char* commandLine) {
	if (commandLine == 0) {
		commandLine = "";
	}

	snprintf(g_xwaPortCommandLine, sizeof(g_xwaPortCommandLine), "%s", commandLine);
	g_cmdLine = g_xwaPortCommandLine;
}

/* Reimplements the command-line switch parsing prefix of GameMain @ 0x53DED0. */
static void XwaPort_ParseCommandLine(const char* commandLine) {
	if (commandLine == 0) {
		commandLine = "";
	}

	g_optWkey = strstr(commandLine, "wkey") != 0;
	g_optMultiRegion = strstr(commandLine, "multiregion") != 0;
	g_bmpSaveEnabled = 1;
	g_optGenerate = strstr(commandLine, "generate") != 0;
	g_noPageFlip = 1;
	g_optNoFullscreen = strstr(commandLine, "nopageflip") != 0 || strstr(commandLine, "nofullscreen") != 0;
	g_optSkipIntro = strstr(commandLine, "skipintro") != 0;
	g_optIsHost = strstr(commandLine, "ishost") != 0;
	g_optIsClient = strstr(commandLine, "isclient") != 0;
}

int XwaPort_Init(void) {
	AeronDx5_Configure(&(AeronDx5Config) {
		.presentation_rect = XwaPort_Dx5PresentationRect,
		.presented = XwaPort_Dx5Presented,
	});
	XwaWinmmJoystick_RegisterSource();
	XwaRumble_RegisterProvider();
	XwaTime_Reset();
	XwaRenderDevice_Init();
	/* Original _WinMain@16. The "deusdbg" debug output isn't in the port. */
	DebugPrintfChannel = (int (*)(int, const char*, ...))Xwa_NoOp;
	g_fileVfs = Aeron_GetVfs();
	/* The game saves recorded films in the film folder and doesn't create it.
	   The installer of the original game did. */
	if (!AeronVfs_CreateDirectory(Aeron_GetVfs(), AERON_VFS_ROOT_USER, "film")) {
		Aeron_LogError("xwa", "Failed to create the film folder in the user folder");
	}
	XwaText_Load();
	XwaGameFiles_Load();
	/* The object type files can rename object types, and the other mod files
	   use the new names, so read them first. */
	XwaCraftDefinitions_Apply();
	XwaMissionBackdrops_Init();
	XwaMissionSettings_Init();
	XwaDocking_Init();
	XwaObjectLimits_Init();
	XwaFormations_Init();
	XwaProjectiles_Init();
	XwaOriginalFilm_Init();
	XwaHeadlights_Init();
	XwaCameraMotion_Init();
	XwaOptionSection_ReadMod(XwaModernSunOptions_Section(), XwaFlightConfig_Root());
	XwaOptionSection_ReadMod(XwaModernSpeedEffectOptions_Section(), XwaFlightConfig_Root());
	XwaOptionSection_ReadMod(XwaModernCameraShakeOptions_Section(), XwaFlightConfig_Root());
	XwaCockpitLights_Init();
	XwaVrHands_Init();
	XwaModelSource_Init();
	XwaHangars_Init();
	XwaHangarCrafts_Init();
	XwaCraftHud_Init();
	XwaCraftWeapons_Init();
	XwaShieldRecharge_Init();
	XwaCraftHyperspace_Init();
	XwaWeaponRates_Init();
	XwaWeaponStats_Init();
	XwaTurretIgnore_Init();
	XwaWarheadLock_Init();
	XwaAiAttack_Init();
	XwaMagPulse_Init();
	XwaExplosions_Init();
	XwaEffects_Init();
	XwaSoundBanks_Init();
	if (SpriteResource_LoadCatalog("Resdata.txt") != 0) {
		Aeron_LogError("xwa.assets", "Failed to load required sprite catalog 'Resdata.txt'");
	}
	Linez_LoadDict("xwa.tab");
	/* Original _WinMain@16 gives the string loader a valid initial handle. Large
	   string tables replace this allocation after measuring the file. */
	g_stringDataHandle = Memory_AllocHandle(XWA_STRING_DATA_TAG, XWA_STRING_DATA_INITIAL_BYTES);
	if (g_stringDataHandle == 0) {
		Aeron_LogError("xwa.assets", "Failed to allocate initial game string data buffer");
		XwaPort_FreeStartupAssets();
		return 0;
	}
	if (XwaGameStrings_Load() != 0) {
		Aeron_LogError("xwa.assets", "Failed to load game string table 'strings.txt'");
		XwaPort_FreeStartupAssets();
		return 0;
	}
	XwaCraftDefinitions_ApplyNames();
	/* Original _WinMain@16 render startup: allocate scene buffers, initialize the
	   D3D texture pool, then enable the frontend model-render path. */
	sw3d_InitSceneBuffers();
	D3DInfo_InitPool();
	XwaFrontendTask_InitRenderSettings();
	g_flightRenderToFrontend = 1;
	/* TODO: Reimplement remaining original WinMain @ 0x50A4A0 early init:
	   deusdbg command-line setup, nopilots/console flags. */
	XwaPort_ParseCommandLine(g_cmdLine);
	if (!XwaFrontendTask_Init()) {
		return 0;
	}

	g_xwaPortInitialized = 1;
	g_xwaPortShouldQuit = 0;
	g_xwaPortHadFocus = 1;
	g_xwaPortEverHadFocus = 0;
	g_xwaPortClassicFlightRenderingEnabled = 1;
	return 1;
}

int XwaPort_EverHadFocus(void) { return g_xwaPortEverHadFocus; }

static void XwaPort_SetHostCursorVisible(int visible) {
	visible = visible != 0;
	if (g_xwaPortHostCursorVisible != visible) {
		g_xwaPortHostCursorVisible = visible;
		Aeron_SetHostCursorVisible(visible);
	}
}

int XwaPort_QueueMouseLookToggle(void) {
	if (!XwaFlightTask_IsActive() || XwaFlightModal_IsActive()) {
		return 0;
	}

	if (g_injectedKeyCount >= (int)(sizeof g_injectedKeyStack / sizeof g_injectedKeyStack[0])) {
		Aeron_LogWarn("xwa", "could not queue cockpit mouse-look toggle: flight key stack is full");
		return 1;
	}

	g_injectedKeyStack[g_injectedKeyCount++] = KEY_SCROLL_LOCK;
	return 1;
}

void XwaPort_ToggleMouseCapture(void) {
	g_xwaPortMouseCaptureSuspended = !g_xwaPortMouseCaptureSuspended;
	Aeron_LogInfo("xwa", "%s", g_xwaPortMouseCaptureSuspended ? "mouse released to OS" : "mouse captured");
}

int XwaPort_IsMouseCaptureSuspended(void) { return g_xwaPortMouseCaptureSuspended; }

static int g_xwaPortOptionsWindowRequested;
static int g_xwaPortOptionsWindowCloseRequested;
static int g_xwaPortOptionsWindowOpen;
static int g_xwaPortShortcutsCaptured;

void XwaPort_RequestOptionsWindow(void) { g_xwaPortOptionsWindowRequested = 1; }

int XwaPort_ConsumeOptionsWindowRequest(void) {
	const int requested = g_xwaPortOptionsWindowRequested;
	g_xwaPortOptionsWindowRequested = 0;
	return requested;
}

void XwaPort_RequestOptionsWindowClose(void) { g_xwaPortOptionsWindowCloseRequested = 1; }

int XwaPort_ConsumeOptionsWindowCloseRequest(void) {
	const int requested = g_xwaPortOptionsWindowCloseRequested;
	g_xwaPortOptionsWindowCloseRequested = 0;
	return requested;
}

void XwaPort_SetOptionsWindowOpen(int open) { g_xwaPortOptionsWindowOpen = open != 0; }

int XwaPort_OptionsWindowOpen(void) { return g_xwaPortOptionsWindowOpen; }

static int g_xwaPortUpdateAvailable;

void XwaPort_SetUpdateAvailable(int available) { g_xwaPortUpdateAvailable = available != 0; }

int XwaPort_UpdateAvailable(void) { return g_xwaPortUpdateAvailable; }

static char g_xwaPortModName[256];

void XwaPort_SetModName(const char* name) {
	snprintf(g_xwaPortModName, sizeof g_xwaPortModName, "%s", name ? name : "");
}

const char* XwaPort_ModName(void) { return g_xwaPortModName; }

static XwaPortModListFunction g_xwaPortModList;
static int g_xwaPortCanSwitchMod;

void XwaPort_SetModList(XwaPortModListFunction list, int canSwitch) {
	g_xwaPortModList = list;
	g_xwaPortCanSwitchMod = canSwitch;
}

XwaPortMod* XwaPort_ListMods(size_t* count) {
	*count = 0;
	return g_xwaPortModList != NULL ? g_xwaPortModList(count) : NULL;
}

int XwaPort_CanSwitchMod(void) { return g_xwaPortCanSwitchMod; }

static int g_xwaPortModRequested;
static char g_xwaPortRequestedMod[sizeof(((XwaPortMod*)0)->path)];

void XwaPort_RequestMod(const char* path) {
	snprintf(g_xwaPortRequestedMod, sizeof g_xwaPortRequestedMod, "%s", path);
	g_xwaPortModRequested = 1;
}

int XwaPort_ConsumeModRequest(char* path, size_t capacity) {
	const int requested = g_xwaPortModRequested;

	g_xwaPortModRequested = 0;
	if (requested) {
		snprintf(path, capacity, "%s", g_xwaPortRequestedMod);
	}
	return requested;
}

static char g_xwaPortLobbyUrl[AERON_DPLAY_DIRECTORY_URL_CAPACITY];

void XwaPort_SetLobbyUrl(const char* url) {
	snprintf(g_xwaPortLobbyUrl, sizeof g_xwaPortLobbyUrl, "%s", url ? url : "");
}

const char* XwaPort_LobbyUrl(void) { return g_xwaPortLobbyUrl; }

int XwaPort_InNetworkSession(void) {
	return g_frontState.netDirectPlay != NULL ||
		   g_frontendMissionSessionMode == FRONTEND_MISSION_SESSION_NET_CLIENT ||
		   g_frontendMissionSessionMode == FRONTEND_MISSION_SESSION_NET_HOST;
}

int XwaPort_OptionsWindowPausesGame(void) {
	return g_xwaPortOptionsWindowOpen && !XwaPort_InNetworkSession();
}

static int g_xwaPortDebugPause;

void XwaPort_SetDebugPause(int pause) { g_xwaPortDebugPause = pause != 0; }

int XwaPort_DebugPausesGame(void) { return g_xwaPortDebugPause && !XwaPort_InNetworkSession(); }

int XwaPort_CapturePausedFlight(void) {
	const XwaSnapshot* last = XwaSnapshot_Current();
	if (!XwaPort_DebugPausesGame() || !XwaFlightTask_IsActive() || !last ||
		last->scene_kind != XWA_SCENE_FLIGHT) {
		return 0;
	}
	/* The calls of a flight frame around the game's frame (XwaPort_TickBody). The capture takes the game's
	   pending explosion events, and the game made none since the last capture. */
	XwaSnapshot_BeginTick();
	XwaSnapshot_SetSceneKind(XWA_SCENE_FLIGHT);
	XwaSnapshot_CaptureMission();
	XwaSnapshot_CaptureFlight();
	XwaSnapshot_Commit();
	return 1;
}

int XwaPort_InFlight(void) { return XwaFlightTask_IsActive(); }

int XwaPort_HasPilot(void) { return g_pilotData.name[0] != '\0'; }

static int g_xwaPortCockpitLookSuppressed;

void XwaPort_SetCockpitLookSuppressed(int suppressed) { g_xwaPortCockpitLookSuppressed = suppressed != 0; }

int XwaPort_CockpitLookSuppressed(void) { return g_xwaPortCockpitLookSuppressed; }

void XwaPort_SetShortcutsCaptured(int captured) { g_xwaPortShortcutsCaptured = captured != 0; }

int XwaPort_ShortcutsCaptured(void) { return g_xwaPortShortcutsCaptured; }

static void XwaPort_ReinitializeJoysticks(void) {
	memset((unsigned char*)&g_frontState + offsetof(FrontendGlobalState, joyDeviceIds), 0,
		   offsetof(FrontendGlobalState, keyState) - offsetof(FrontendGlobalState, joyDeviceIds));
	memset(g_joyCalibrated, 0, sizeof(g_joyCalibrated));
	memset(g_joyDeviceId, 0, sizeof(g_joyDeviceId));
	g_joystickDetectionCached = 0;
	g_joystickDetectionProbeInProgress = 0;
	g_joystickActive = 0;
	g_joyDeviceIndex = 0;
	Joystick_InitDevices();
}

/* A session, or a connection that is being made, breaks when the frontend
 * waits for the window to get the focus back. */
static int XwaPort_NetworkRequiresProgress(void) {
	return AeronDplay_IsActive() || XwaNetworkSession_IsConnecting();
}

/* One frame before the flight, while other players are still in the briefing.
 * The last image of the frontend stays on screen. */
static void XwaPort_WaitForPlayers(int32_t delta_us) {
	int status;

	Aeron_SetRelativeMouseMode(0);
	XwaPort_SetHostCursorVisible(XwaInput_IsCaptured());
	XwaInputBridge_UpdateFrontend(Aeron_InputSnapshot());
	XwaTime_AdvanceHostClock(delta_us);
	XwaSnapshot_SetSceneKind(XWA_SCENE_LOADING);
	status = XwaFlightTask_WaitForPlayers();
	if (status == XWA_NETWORK_PENDING || status == 1) {
		XwaSnapshot_RetainFrame();
		FrontendDisplay_ClearPresentFrameReady();
	} else {
		XwaPort_ApplyClassicFlightRenderingPolicy();
		XwaFrontendLaunch_Complete(status);
		if (!status && !Net_IsHost()) {
			FrontendDialog_ShowConfirmDialog(FrontendString_Get(STR_HOST_QUIT1),
											 FrontendString_Get(STR_HOST_QUIT2),
											 FrontendString_Get(STR_HOST_QUIT3), NULL, NULL);
		}
	}
	XwaSnapshot_Commit();
}

static void XwaPort_TickBody(int32_t delta_us) {
	const AeronInputSnapshot* input;
	int flightResult;

	if (!g_xwaPortInitialized) {
		return;
	}
	/* The recovered joystick state only follows whether a saved controller is
	 * connected, not each device change. */
	if (XwaControllerMapping_ConsumePresenceChange()) {
		XwaPort_ReinitializeJoysticks();
		if (XwaFlightTask_IsActive()) {
			/* Flight normally detects a joystick only during initialization. */
			const uint16_t joystickActive = (uint16_t)Input_DetectActiveJoystick();
			g_joystickDetectResultWord = joystickActive;
			g_joystickEnabled = joystickActive != 0;
		}
	}
	if (XwaControllerMapping_ConsumeRumbleChange()) {
		XwaRumble_ReconfigureForceFeedback();
	}
	XwaPort_ApplyClassicFlightRenderingPolicy();

	input = Aeron_InputSnapshot();
	if (input != 0 && input->has_focus) {
		g_xwaPortEverHadFocus = 1;
	}

	XwaSnapshot_BeginTick();

	if (XwaMovieTask_IsActive()) {
		Aeron_SetRelativeMouseMode(0);
		XwaPort_SetHostCursorVisible(XwaInput_IsCaptured());
		input = Aeron_InputSnapshot();
		XwaInputBridge_UpdateFrontend(input);
		XwaTime_AdvanceHostClock(delta_us);
		XwaSnapshot_SetSceneKind(XWA_SCENE_CUTSCENE);
		XwaMovieTask_Tick();
		XwaSnapshot_Commit();
		return;
	}

	if (XwaFlightTask_IsWaitingForPlayers()) {
		XwaPort_WaitForPlayers(delta_us);
		return;
	}

	if (XwaFlightTask_IsActive()) {
		const int wasPaused = XwaFlightPauseTask_IsActive();
		int fastForwarding;
		XwaSnapshot_SetSceneKind(XWA_SCENE_FLIGHT);
		input = Aeron_InputSnapshot();
		/* Capture this host frame's keyboard/mouse edges into the DirectInput shim so
		 * buffered key events are not lost on frames the fixed-step flight loop skips. */
		AeronCompat_Update(0);
		/* Same for mouse flight: fold this host frame's mouse deltas into its
		 * accumulator so motion on unsampled frames is not lost. */
		XwaMouseFlight_Pump();
		/* Run this frame's keys through the bindings, and drain the raw
		 * DirectInput buffer while they are used. */
		XwaInput_UpdateFlight(0);
		if (XwaFlightModal_IsActive()) {
			Aeron_SetRelativeMouseMode(0);
			/* The modal draws the frontend software cursor; keep the OS one hidden
			 * even if the capture was released by hotkey before it opened. It
			 * stays visible while the options window has the input. */
			XwaPort_SetHostCursorVisible(XwaInput_IsCaptured());
			XwaInputBridge_UpdateFrontend(input);
			XwaTime_AdvanceHostClock(delta_us);
			XwaFrontendTask_ServiceFrameSystems();
			if (!XwaFlightModal_Pump()) {
				XwaSnapshot_SetSceneKind(XWA_SCENE_FRONTEND_MODAL);
				FrontendDisplay_ClearPresentFrameReady();
				XwaSnapshot_Commit();
				return;
			}
		} else {
			/* A click inside the window re-captures a released pointer. The shim
			 * already dropped this frame's buttons -- capture was still off when
			 * AeronCompat_Update ran -- so the restoring click is not also delivered
			 * to the flight sim. */
			if (g_xwaPortMouseCaptureSuspended && input != 0 && input->has_focus &&
				input->mouse.inside_content && input->mouse.pressed_buttons != 0u) {
				g_xwaPortMouseCaptureSuspended = 0;
				Aeron_LogInfo("xwa", "mouse captured");
			}
			const int capture =
				input != 0 && input->has_focus && !g_xwaPortMouseCaptureSuspended && !XwaInput_IsCaptured();
			Aeron_SetRelativeMouseMode(capture);
			XwaPort_SetHostCursorVisible(!capture);
			/* Flight keyboard/mouse is served through the DirectInput compat shim,
			 * which samples the Aeron snapshot on demand from the recovered DInput_*
			 * calls during the tick -- no bridge feeding needed here. */
			XwaTime_AdvanceHostClock(delta_us);
		}

		{
			const uint32_t framesBefore = XwaFlightTask_FramesRun();
			const uint64_t tickStartUs = Aeron_NowUs();

			XwaFlightTask_Tick();
			fastForwarding = XwaFilmBenchmark_FastForward();
			XwaFilmBenchmark_NoteFlight(XwaFlightTask_FramesRun() != framesBefore,
										Aeron_NowUs() - tickStartUs);
		}
		if (fastForwarding || XwaFlightTask_KeepsPicture()) {
			/* No snapshot: the remaster keeps showing the last frame. */
			return;
		}
		if (wasPaused) {
			/* Retain the complete paused view, including captured HUD draws.
			 * The resume frame also skips simulation and snapshot publication. */
			return;
		}
		if (XwaFlightTask_IsComplete()) {
			flightResult = XwaFlightTask_Shutdown();
			/* Shutdown ends the flight-only suppression scope. Frontend surface
			   initialization below must populate its GPU flip chain normally. */
			XwaPort_ApplyClassicFlightRenderingPolicy();
			XwaFrontendLaunch_Complete(flightResult);
			/* The original launch callback returns 1 after flight result 2,
			   terminating the frontend main loop. */
			if (flightResult == 2) {
				g_xwaPortShouldQuit = 1;
			}
		} else if (XwaFlightModal_IsActive()) {
			/* In-flight frontend modals emit the same fixed 640x480 draw stream
			   as the normal frontend. Route it through the HD frontend
			   reconstruction instead of presenting a flight-resolution surface. */
			XwaSnapshot_SetSceneKind(XWA_SCENE_FRONTEND_MODAL);
			FrontendDisplay_ClearPresentFrameReady();
		} else if (XwaFlightTask_AreFrontendSurfacesAttached()) {
			/* The loading screen is frontend 2D rendered into surfaces temporarily
			   attached to flight. Its snapshot already contains the sprite/glyph/PRESENT
			   records, so route this tick to the frontend reconstruction and do not expose
			   partially initialized flight state to the HD flight renderer. */
			XwaSnapshot_SetSceneKind(XWA_SCENE_LOADING);
			FrontendDisplay_ClearPresentFrameReady();
			XwaSnapshot_CaptureMission();
		} else if (XwaFlightTask_IsHoldingLoadingScreen()) {
			/* The loading screen is held (XwaFlightTask_IsHoldingLoadingScreen).
			   Its surfaces are detached and the instance setup has run, but no
			   frame has run yet. Keep showing the last loading image. The renderer
			   still creates the models that the setup loaded. */
			XwaSnapshot_SetSceneKind(XWA_SCENE_LOADING);
			XwaSnapshot_RetainFrame();
			FrontendDisplay_ClearPresentFrameReady();
			XwaSnapshot_CaptureMission();
		} else {
			const uint64_t captureStartUs = Aeron_NowUs();

			XwaSnapshot_CaptureMission();
			XwaSnapshot_CaptureFlight();
			XwaSnapshot_Commit();
			XwaFilmBenchmark_NoteCapture(Aeron_NowUs() - captureStartUs);
			XwaFilmBenchmark_NoteFlightCommit();
			return;
		}
		XwaSnapshot_Commit();
		return;
	}

	Aeron_SetRelativeMouseMode(0);
	/* The frontend draws its own software cursor and the capture release does not
	 * carry across a flight session. */
	XwaPort_SetHostCursorVisible(XwaInput_IsCaptured());
	g_xwaPortMouseCaptureSuspended = 0;
	input = Aeron_InputSnapshot();
	XwaInputBridge_UpdateFrontend(input);
	if (input != 0 && !input->has_focus && g_xwaPortEverHadFocus && !XwaPort_NetworkRequiresProgress()) {
		g_xwaPortHadFocus = 0;
		XwaFrontendTask_Pause();
		XwaSnapshot_Commit();
		return;
	}

	if (!g_xwaPortHadFocus) {
		g_frontState.frontendDisplayReactivated = 1;
	}
	g_xwaPortHadFocus = 1;
	XwaTime_AdvanceHostClock(delta_us);
	XwaSnapshot_SetSceneKind(XWA_SCENE_FRONTEND);
	XwaFrontendTask_Tick();
	if (XwaFrontendLaunch_IsPending()) {
		XwaFrontendLaunch_Begin();
	}
	XwaSnapshot_Commit();
}

void XwaPort_Tick(int32_t delta_us) {
	AeronDplay_Update();
	XwaMovieTask_ReapFinished();
	/* The last tick's frame has been drawn, so videos closed during it can be freed. */
	XwaFrontendVideo_StartTick();
	const int movieTick = XwaMovieTask_IsActive();
	XwaPort_TickBody(delta_us);
	XwaNetworkSession_Service();
	if (movieTick || XwaMovieTask_IsActive()) {
		return;
	}
	/* Complete the compatibility renderer's host frame after all recovered
	 * presents have been coalesced and before remaster layers are submitted.
	 * While the loading screen is held, classic presentation is suppressed
	 * (see XwaPort_ApplyClassicFlightRenderingPolicy), so the last loading
	 * image has to be submitted here. */
	if (XwaFlightTask_IsHoldingLoadingScreen()) {
		AeronDx5_ForceSubmitRetainedFrame();
	} else {
		AeronDx5_EndFrame();
	}
}

void XwaPort_PausedFrame(void) {
	AeronDplay_Update();
	XwaNetworkSession_Service();
	XwaPort_ApplyClassicFlightRenderingPolicy();
	if (XwaFlightTask_IsActive()) {
		AeronCompat_Update(1);
	}
	XwaMovieTask_ReapFinished();
	if (XwaMovieTask_IsActive()) {
		XwaMovieTask_PausedFrame();
		return;
	}
	AeronDx5_EndFrame();
}

void XwaPort_Shutdown(void) {
	Aeron_SetRelativeMouseMode(0);
	XwaPort_SetHostCursorVisible(1);
	XwaModernVideoOptions_Flush();
	XwaModernAudioOptions_Flush();
	XwaModernInputOptions_Flush();
	XwaOptionSection_FlushAll();
	/* TODO: Run recovered shutdown paths in original-compatible order. */
	if (XwaFlightTask_IsActive()) {
		XwaFlightTask_Shutdown();
	}
	XwaMovieTask_Shutdown();
	Net_ShutdownDirectPlaySessionForQuit();
	AeronDplay_Shutdown();
	XwaNetworkSession_Shutdown();
	/* As the original does when it quits (Frontend_SavePersistentState), but
	   only once a pilot is loaded: before that, config.cfg may not be read
	   yet, and writing it would lose the player's settings. */
	if (XwaPort_HasPilot()) {
		Config_Write();
	}
	Pilot_Save(0);
	XwaFrontendTask_Shutdown();
	XwaSnapshot_Shutdown();
	XwaFrontendGeometry_Shutdown();
	XwaFrontendScreens_Shutdown();
	XwaFamilyMissions_Shutdown();
	XwaSidePanels_Shutdown();
	XwaFrontendConfig_Shutdown();
	XwaFlightConfig_Shutdown();
	XwaConcourseLayout_Shutdown();
	XwaAwards_Shutdown();
	XwaRoomAnims_Shutdown();
	XwaFrontendVideo_Shutdown();
	XwaFrontendFonts_Shutdown();
	XwaFlightTask_FreeSurfaces();
	XwaFrontendTask_FreeSurfaces();
	AeronDx5_Shutdown();
	XwaPort_FreeStartupAssets();
	XwaKeyboardMapping_Suspend();
	XwaInput_ResetCapture();
	XwaControllerMapping_Shutdown();
	g_xwaPortInitialized = 0;
	g_xwaPortShouldQuit = 0;
	g_xwaPortHadFocus = 0;
	g_xwaPortEverHadFocus = 0;
	g_xwaPortClassicFlightRenderingEnabled = 1;
}

int XwaPort_ShouldQuit(void) {
	return g_xwaPortShouldQuit || g_fileFatalErrorPending || XwaFrontendTask_ShouldQuit() ||
		   XwaFilmBenchmark_ShouldQuit();
}

int XwaPort_GetExitCode(void) {
	if (g_fileFatalErrorPending) {
		return g_fileFatalExitCode;
	}

	return XwaFilmBenchmark_ExitCode();
}

static uint64_t XwaPort_NextTaskDelayUs(void) {
	if (XwaMovieTask_IsActive()) {
		return XwaMovieTask_NextWakeDelayUs();
	}
	if (XwaFlightTask_IsActive()) {
		if (XwaFlightModal_IsActive()) {
			return XwaFlightModal_NextWakeDelayUs();
		}
		return XwaFlightTask_NextWakeDelayUs();
	}

	if (XwaFrontendLaunch_IsPending()) {
		return 0;
	}

	return XwaFrontendTask_NextWakeDelayUs();
}

uint64_t XwaPort_NextWakeDelayUs(void) {
	const uint64_t task = XwaPort_NextTaskDelayUs();
	const uint64_t network = AeronDplay_NextWakeDelayUs();
	return network < task ? network : task;
}
