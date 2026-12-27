#include "xwa_runtime/runtime/flight_task.h"
#include "xwa/flight/hangar.h"
#include "xwa_runtime/net/flight_checksum.h"
#include "xwa_runtime/net/flight_data.h"
#include "xwa_runtime/net/flight_frame.h"
#include "xwa_runtime/net/flight_network.h"
#include "xwa_runtime/net/flight_resync.h"
#include "xwa_runtime/net/network_session.h"
#include "xwa_runtime/runtime/film_benchmark.h"
#include "xwa_runtime/runtime/film_state.h"
#include "xwa_runtime/runtime/flight_modal.h"
#include "xwa_runtime/runtime/flight_pause_task.h"
#include "xwa_runtime/runtime/original_film.h"
#include "xwa_runtime/runtime/port.h"
#include "xwa_runtime/telemetry/telemetry.h"

#include "aeron/aeron.h"
#include "xwa/assets/file_io.h"
#include "xwa/assets/flight_model.h"
#include "xwa/assets/string_table.h"
#include "xwa/audio/fsfx.h"
#include "xwa/audio/music.h"
#include "xwa/audio/sound.h"
#include "xwa/config/game_config.h"
#include "xwa/config/pilot.h"
#include "xwa/console/console.h"
#include "xwa/flight/ai/pai.h"
#include "xwa/flight/ai/pai_plan.h"
#include "xwa/flight/ai/paifight.h"
#include "xwa/flight/ai/paiman.h"
#include "xwa/flight/ai/paiorder.h"
#include "xwa/flight/death_star.h"
#include "xwa/flight/fediskio.h"
#include "xwa/flight/film.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/flight_display.h"
#include "xwa/flight/flight_light.h"
#include "xwa/flight/flight_text.h"
#include "xwa/flight/hud/hud.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/object/collision.h"
#include "xwa/flight/object/debris.h"
#include "xwa/flight/object/object.h"
#include "xwa/flight/player/player.h"
#include "xwa/flight/starfield.h"
#include "xwa/flight/user.h"
#include "xwa/flight/yard.h"
#include "xwa/frontend/flight_loading.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/input/dinput.h"
#include "xwa/input/forcefeedback.h"
#include "xwa/math/scalar.h"
#include "xwa/net/flight_net.h"
#include "xwa/net/flight_sync.h"
#include "xwa/net/net_reliable.h"
#include "xwa/net/net_session.h"
#include "xwa/render/effects.h"
#include "xwa/render/renderer.h"
#include "xwa/render/renderer_internal.h"
#include "xwa/util/debug.h"
#include "xwa/util/memory.h"
#include "xwa/util/random.h"
#include "xwa/util/time.h"
#include "xwa_runtime/camera/camera_motion.h"
#include "xwa_runtime/config/game_config_load.h"
#include "xwa_runtime/frontend/frontend_fonts.h"
#include "xwa_runtime/models/articulation.h"
#include "xwa_runtime/models/cockpit_view.h"
#include "xwa_runtime/models/hangars.h"
#include "xwa_runtime/models/object_limits.h"
#include "xwa_runtime/render/render_state_presets.h"
#include "xwa_runtime/runtime/flight_dialogs.h"
#include "xwa_runtime/timing/high_rate_motion.h"
#include "xwa_runtime/timing/host_clock.h"
#include "xwa_runtime/timing/modern_flight_timing.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
	XWA_FLIGHT_FRAME_US = 4000u,
	XWA_FLIGHT_LOADING_MIN_VISIBLE_MS = 3000u,
	XWA_FLIGHT_ARG_COUNT = 7,
	XWA_FILM_PLAYBACK_ABORTED = 3,
};

typedef enum XwaFlightTaskPhase {
	XWA_FLIGHT_TASK_PHASE_INACTIVE = 0,
	/* Waits for the other players (XwaFlightTask_WaitForPlayers). */
	XWA_FLIGHT_TASK_PHASE_SESSION,
	XWA_FLIGHT_TASK_PHASE_MAIN_LOOP_INIT,
	XWA_FLIGHT_TASK_PHASE_LOADING,
	XWA_FLIGHT_TASK_PHASE_MISSION_INSTANCE_INIT,
	XWA_FLIGHT_TASK_PHASE_HANGAR_READY,
	/* With several players: exchanges their options. The loading screen is still shown. */
	XWA_FLIGHT_TASK_PHASE_OPTIONS,
	XWA_FLIGHT_TASK_PHASE_MISSION_START,
	/* With several players: waits until all of them have loaded the mission. */
	XWA_FLIGHT_TASK_PHASE_START,
	XWA_FLIGHT_TASK_PHASE_FRAME,
	XWA_FLIGHT_TASK_PHASE_INSTANCE_CLEANUP,
	XWA_FLIGHT_TASK_PHASE_FINAL_CLEANUP,
	XWA_FLIGHT_TASK_PHASE_DONE,
} XwaFlightTaskPhase;

typedef enum XwaFlightLoadingStage {
	XWA_FLIGHT_LOADING_STAGE_STEP0 = 0,
	XWA_FLIGHT_LOADING_STAGE_MISSION_INIT,
	XWA_FLIGHT_LOADING_STAGE_VOICE,
	XWA_FLIGHT_LOADING_STAGE_RESOURCES,
	XWA_FLIGHT_LOADING_STAGE_RUNTIME_INIT,
	XWA_FLIGHT_LOADING_STAGE_DEBRIS,
	XWA_FLIGHT_LOADING_STAGE_DETACH,
} XwaFlightLoadingStage;

typedef enum XwaFlightTaskHangarContinuation {
	XWA_FLIGHT_TASK_HANGAR_CONTINUE_MISSION_START = 0,
	XWA_FLIGHT_TASK_HANGAR_CONTINUE_FLIGHT,
} XwaFlightTaskHangarContinuation;

static int g_xwaFlightTaskActive;
static int g_xwaFlightTaskComplete;
static int g_xwaFlightTaskResult;
static int g_xwaFlightTaskFilmPathWasSet;
static XwaFlightTaskPhase g_xwaFlightTaskPhase;
static XwaFlightLoadingStage g_xwaFlightTaskLoadingStage;
static uint32_t g_xwaFlightTaskLoadingStartTick;
static int g_xwaFlightTaskLoadingHold;
static uint64_t g_xwaFlightTaskNextWakeElapsedUs;
static XwaFlightTaskPhase g_xwaFlightTaskLastLoggedPhase = XWA_FLIGHT_TASK_PHASE_INACTIVE;
static const char* g_xwaFlightTaskFilmPath;
static uint32_t g_xwaFlightTaskTickLogCount;
static int g_xwaFlightTaskLastStepTargetTimestamp;
static int g_xwaFlightTaskOverlayTargetTimestamp;
static int g_xwaFlightTaskPredictedFrameDelta;
static int g_xwaFlightTaskRestartMission;
static int g_xwaFlightTaskMissionLoaded;
static int g_xwaFlightTaskPingPrevHostDropCount;
static int g_xwaFlightTaskPingDropScore;
static int g_xwaFlightTaskRecoveryCountdownState;
/* The client waits for the host (XwaFlightTask_WaitForHost). */
static struct {
	int active;
	int pulseTicks;
} g_xwaFlightTaskHostWait;
static int g_xwaFlightTaskDirectWorldCleanup;
static uint32_t g_xwaFlightTaskFramesRun;
static int g_xwaFlightTaskKeepsPicture;
/* The objects of the other players have the positions of the picture, not those of the world. */
static int g_xwaFlightTaskShipsSmoothed;
/* The cleanup waits for the film name prompt, and keeps its state meanwhile. */
static int g_xwaFlightTaskFilmSavePending;
static int g_xwaFlightTaskFilmSaveRestartMission;
static int g_xwaFlightTaskFilmSaveDirectWorldCleanup;
static XwaFlightTaskHangarContinuation g_xwaFlightTaskHangarContinuation;
static int g_xwaFlightTaskPendingHangarTicks;
static int g_xwaHangarReadyLoopRequested;

// GLOBAL: XWA 0x78287C
int g_flightTimestampScaleOverride;
// GLOBAL: XWA 0x7CA3A0
int g_flightTickOverlayWindowTicks;
// GLOBAL: XWA 0x7D4BC4
int g_flightTickOverlayLastLoopTicks;
// GLOBAL: XWA 0x91ACA8
int g_flightTickOverlaySampleCount;

extern uint8_t g_flightStepRanThisFrame;
extern int g_filmPlaybackTimestampOverrideApplied;
extern int g_filmPlaybackStepCatchupTicks;
extern int g_lastLocalReplayInputTimestamp;
extern uint8_t g_unusedFlightStepResetFlag;
extern int dtMs;
extern PilotData g_pilotDataSnapshot;

typedef struct XwaFlightTaskLoopTiming {
	int frameStartTimestamp;
	int preStepTimestamp;
	int networkProcessTicks;
} XwaFlightTaskLoopTiming;

static void XwaFlightTask_RequestInstanceCleanup(int restartMission);

#if !defined(NDEBUG)
static const char* XwaFlightTask_PhaseName(XwaFlightTaskPhase phase) {
	switch (phase) {
		case XWA_FLIGHT_TASK_PHASE_INACTIVE:
			return "inactive";
		case XWA_FLIGHT_TASK_PHASE_SESSION:
			return "session";
		case XWA_FLIGHT_TASK_PHASE_MAIN_LOOP_INIT:
			return "main-loop-init";
		case XWA_FLIGHT_TASK_PHASE_LOADING:
			return "loading";
		case XWA_FLIGHT_TASK_PHASE_MISSION_INSTANCE_INIT:
			return "mission-instance-init";
		case XWA_FLIGHT_TASK_PHASE_HANGAR_READY:
			return "hangar-ready";
		case XWA_FLIGHT_TASK_PHASE_OPTIONS:
			return "options";
		case XWA_FLIGHT_TASK_PHASE_MISSION_START:
			return "mission-start";
		case XWA_FLIGHT_TASK_PHASE_START:
			return "start";
		case XWA_FLIGHT_TASK_PHASE_FRAME:
			return "frame";
		case XWA_FLIGHT_TASK_PHASE_INSTANCE_CLEANUP:
			return "instance-cleanup";
		case XWA_FLIGHT_TASK_PHASE_FINAL_CLEANUP:
			return "final-cleanup";
		case XWA_FLIGHT_TASK_PHASE_DONE:
			return "done";
		default:
			return "unknown";
	}
}

static void XwaFlightTask_Log(const char* event) {
	Aeron_LogTrace("xwa.flight.task",
				   "%s: phase=%s active=%d complete=%d now=%llu next=%llu input=%d game=%d", event,
				   XwaFlightTask_PhaseName(g_xwaFlightTaskPhase), g_xwaFlightTaskActive,
				   g_xwaFlightTaskComplete, (unsigned long long)XwaTime_GetElapsedUs(),
				   (unsigned long long)g_xwaFlightTaskNextWakeElapsedUs, g_inputTimestamp, g_gameTime);
}
#else
static void XwaFlightTask_Log(const char* event) { (void)event; }
#endif

static void XwaFlightTask_LogPhaseEntry(void) {
	if (g_xwaFlightTaskPhase != g_xwaFlightTaskLastLoggedPhase) {
		g_xwaFlightTaskLastLoggedPhase = g_xwaFlightTaskPhase;
		XwaFlightTask_Log("phase-enter");
	}
}

static void XwaFlightTask_AdvanceLoadingStage(XwaFlightLoadingStage nextStage) {
	g_xwaFlightTaskLoadingStage = nextStage;
	g_xwaFlightTaskNextWakeElapsedUs = XwaTime_GetElapsedUs() + XWA_FLIGHT_FRAME_US;
}

/* Port deviation: the loading screen stays visible for at least
 * XWA_FLIGHT_LOADING_MIN_VISIBLE_MS so the player can read the mission hints.
 * The original removes it as soon as loading ends.
 *
 * The hold starts after the last loading stage and ends here, just before the
 * first hangar or flight frame. The mission instance setup loads the cockpit,
 * exterior and hangar models after the loading screen is detached, as in the
 * original, so these loads also happen while the hints are shown. While the
 * hold is active, XwaPort_TickBody and XwaPort_Tick keep the last loading
 * image on screen.
 *
 * Returns 1 while holding. The tick that ends the hold does not run a frame
 * either. It discards the frame time that passed during the hold, like the
 * original does after the instance setup (0x510635), and gives classic
 * presentation one tick to restart before the first frame is drawn. */
static int XwaFlightTask_HoldLoadingScreen(uint64_t nowUs) {
	if (!g_xwaFlightTaskLoadingHold) {
		return 0;
	}
	g_xwaFlightTaskNextWakeElapsedUs = nowUs + XWA_FLIGHT_FRAME_US;
	if (XwaTime_GetElapsedTicks() - g_xwaFlightTaskLoadingStartTick < XWA_FLIGHT_LOADING_MIN_VISIBLE_MS) {
		return 1;
	}
	g_xwaFlightTaskLoadingHold = 0;
	Time_GetFrameDelta();
	XwaFlightTask_Log("loading-hold-done");
	return 1;
}

static int XwaFlightTask_FileExists(AeronVfsRoot root, const char* path) {
	XwaFile* file;

	file = File_Open(root, path, "rb");
	if (file == 0) {
		return 0;
	}

	File_Close(file);
	return 1;
}

static int XwaFlightTask_ParseCommandLine(char* missionCmdLine) {
	char** args[XWA_FLIGHT_ARG_COUNT];
	int cursor;
	int quoted;
	int argCount;
	int argIndex;
	char c;

	args[0] = &g_argMissionPath;
	args[1] = &sessionName;
	args[2] = &g_argPilotName;
	args[3] = &g_argLocalIdStr;
	args[4] = &g_argMpGameName;
	args[5] = &g_argUnusedZeroStr;
	args[6] = &g_argNumPlayersStr;

	g_argProgramName = "xtie";
	g_argSentinel = "/trebla";
	cursor = 0;
	quoted = 0;
	argCount = 2;
	argIndex = 0;
	if (missionCmdLine[0] != '\0') {
		while (argIndex < XWA_FLIGHT_ARG_COUNT) {
			*args[argIndex] = &missionCmdLine[cursor];
			while (1) {
				c = missionCmdLine[cursor];
				if (c == ' ' && quoted != 1) {
					break;
				}
				if (c == '\0') {
					goto token_done;
				}
				if (c == '~') {
					if (quoted) {
						missionCmdLine[cursor] = '\0';
						quoted = 0;
						++cursor;
					} else {
						quoted = 1;
						*args[argIndex] = &missionCmdLine[++cursor];
					}
				} else {
					++cursor;
				}
			}

		token_done:
			++argCount;
			++argIndex;
			if (missionCmdLine[cursor] != '\0') {
				missionCmdLine[cursor] = '\0';
				if (missionCmdLine[++cursor] != '\0') {
					continue;
				}
			}
			break;
		}
	}

	return argCount >= 9;
}

static void XwaFlightTask_ApplyFlightConfig(void) {
	int configIndex;
	int starDensity;
	int textureRes;
	int explosionRes;
	int localLights;
	double lodScale;
	double mipScale;

	configIndex = NetSession_GetPlayerCount() > 1;
	g_flightBrightnessScaleQ8 = (g_gameConfig.brightness[configIndex] + 4) << 6;
	if (g_flightBrightnessScaleQ8 < 0x100) {
		g_flightBrightnessScaleQ8 = 0x100;
	} else if (g_flightBrightnessScaleQ8 > 0x2c0) {
		g_flightBrightnessScaleQ8 = 0x2c0;
	}

	g_backdropsEnabled = g_gameConfig.backdrop[configIndex];
	g_debrisEnabled = g_gameConfig.debris[configIndex];
	starDensity = g_gameConfig.starDensity[configIndex];
	if (starDensity == 0) {
		g_starDensity = 4;
	} else if (starDensity == 1) {
		g_starDensity = 2;
	} else if (starDensity == 2) {
		g_starDensity = 1;
	}

	/* Port policy: only the hardware renderer is supported. The original software
	   fallback branches remain outside the task split until they can be removed at
	   recovered call sites. */
	g_useHardware3D = 1;
	g_bilinearEnabled = g_gameConfig.bilinear[configIndex];
	g_usePalettizedTextures = g_gameConfig.palettizedTextures[configIndex];
	g_hwMipmapFilter = std3D_SetMipmapFilter(g_gameConfig.hardwareMipmap[configIndex]);
	g_hitEffectsEnabled = g_gameConfig.hitEffects[configIndex];
	g_particleEffectsEnabled = g_gameConfig.particleEffects[configIndex];
	g_trailsEnabled = g_gameConfig.trails[configIndex];

	lodScale = (double)(g_gameConfig.lod[configIndex] + 5);
	if (lodScale > 20.0) {
		lodScale = 20.0;
	}
	lodScale = lodScale * 0.039999999 + lodScale * 0.039999999;
	if (lodScale > 1.0) {
		lodScale = 1.0 / (2.0 - lodScale);
	}
	g_forcedLodLevel = 0;
	g_lodDistanceScale = (float)(1.0 / lodScale);

	mipScale = (double)g_gameConfig.mipmap[configIndex] * 0.052631579 +
			   (double)g_gameConfig.mipmap[configIndex] * 0.052631579;
	if (mipScale > 1.0) {
		mipScale = 1.0 / (2.0 - mipScale);
	}
	g_mipLodScale = (float)(1.0 / mipScale);

	textureRes = g_gameConfig.textureRes[configIndex];
	if (textureRes == 0) {
		g_keepFullResTextures = 0;
	} else if (textureRes == 1) {
		g_keepFullResTextures = 1;
	} else {
		g_keepFullResTextures = 2;
	}

	explosionRes = g_gameConfig.explosionRes[configIndex];
	if (explosionRes == 0) {
		g_explosionResLevel = 0;
	} else if (explosionRes == 1) {
		g_explosionResLevel = 1;
	} else {
		g_explosionResLevel = 2;
	}

	localLights = g_gameConfig.localLights[configIndex];
	if (localLights == 0) {
		g_localLightsLevel = 0;
	} else if (localLights == 1) {
		g_localLightsLevel = 1;
	} else {
		g_localLightsLevel = 2;
	}
	g_specularEnabled = g_gameConfig.specular[configIndex] != 0;
	g_dirLightingEnabled = g_gameConfig.diffuse[configIndex] != 0;
}

static void XwaFlightTask_ApplyFlightResolution(void) {
	/* The original reads g_gameConfig.screenRes[NetSession_GetPlayerCount() > 1]
	   here. OpenXWA ignores the setting and uses its flight screen. */
	g_flightResolutionMode = FLIGHT_RES_1600x1200;
	switch (g_flightResolutionMode) {
		case FLIGHT_RES_800x600:
			width = 800;
			height = 600;
			break;
		case FLIGHT_RES_1024x768:
			width = 1024;
			height = 768;
			break;
		case FLIGHT_RES_1152x864:
			width = 1152;
			height = 864;
			break;
		case FLIGHT_RES_1280x1024:
			width = 1280;
			height = 1024;
			break;
		case FLIGHT_RES_1600x1200:
			width = 1600;
			height = 1200;
			break;
		default:
			width = 640;
			height = 480;
			g_flightResolutionMode = FLIGHT_RES_640x480;
			break;
	}
	width = XWA_FLIGHT_SCREEN_WIDTH;
	height = XWA_FLIGHT_SCREEN_HEIGHT;

	g_surfaceWidth = width;
	g_surfaceHeight = height;
	g_screenWidth = width;
	g_screenHeight = height;
	g_renderTargetWidth = width;
	g_unusedFlightDisplayBytesPerPixelMirror = g_flight16bppBytesPerPixel;
	g_unusedFlightDisplayHardware3DMirror = g_useHardware3D;
}

static void XwaFlightTask_StoreActualConfigAfterDisplayInit(void) {
	int configIndex;

	configIndex = NetSession_GetPlayerCount() > 1;
	/* The original also stores g_flightResolutionMode in screenRes. OpenXWA
	   doesn't, so the player's choice is kept. */
	g_gameConfig.use3dHardware[configIndex] = (uint8_t)g_useHardware3D;
	g_gameConfig.hitEffects[configIndex] = (uint8_t)g_hitEffectsEnabled;
}

static int XwaFlightTask_LoadFilmHeader(const char* filmFilePath) {
	int16_t ignored;

	XwaObjectLimits_ClearFilmCounts();
	if (filmFilePath == 0 || filmFilePath[0] == '\0') {
		return 1;
	}

	g_filmFile = File_Open(AERON_VFS_ROOT_USER, filmFilePath, "rb");
	if (g_filmFile == 0) {
		g_filmPlaybackMode = 0;
		return 0;
	}

	g_filmPlaybackMode = 1;
	if (!Film_ReadBytes(&ignored, sizeof(ignored)) ||
		!Film_ReadBytes(&g_filmVersion, sizeof(g_filmVersion)) ||
		!Film_ReadBytes(g_currentMissionFile, sizeof(g_currentMissionFile))) {
		g_filmPlaybackMode = 0;
		File_Close(g_filmFile);
		g_filmFile = 0;
		return 0;
	}

	if (g_filmPlaybackMode == XWA_FILM_PLAYBACK_ABORTED) {
		g_filmPlaybackMode = 0;
		File_Close(g_filmFile);
		g_filmFile = 0;
		return 0;
	}

	Film_SeekPastHeaderAndMissionName();
	if (!Film_ReadBytes(&g_pilotData, sizeof(g_pilotData)) ||
		g_filmPlaybackMode == XWA_FILM_PLAYBACK_ABORTED) {
		g_filmPlaybackMode = 0;
		File_Close(g_filmFile);
		g_filmFile = 0;
		return 0;
	}

	g_cockpitObjectTypeForFilmHeader = g_pilotData.networkPlayers[0].craftId;
	if ((uint16_t)g_filmVersion <= 4u) {
		g_filmHeaderDifficulty = 1;
		g_filmHeaderCollisionsEnabled = 1;
	} else {
		Film_ReadBytes(&g_filmHeaderDifficulty, sizeof(g_filmHeaderDifficulty));
		Film_ReadBytes(&g_filmHeaderCollisionsEnabled, sizeof(g_filmHeaderCollisionsEnabled));
	}
	/* Films save objects by slot index, so the object table must use the
	   film's counts. Films from version 8 on store them in a layout block. Films
	   from the original game store them at the end of the world state. */
	if ((uint16_t)g_filmVersion >= 8u) {
		XwaFilmState_UseLayoutCounts();
	} else if ((uint16_t)g_filmVersion <= 5u && !XwaOriginalFilm_UseTailCounts()) {
		g_filmPlaybackMode = 0;
		File_Close(g_filmFile);
		g_filmFile = 0;
		return 0;
	}
	return 1;
}

static void XwaFlightTask_ResetPlayersForMissionStart(int playerCount) {
	memset(g_players, 0, sizeof(g_players));
	memset(g_flightNetWorldChecksumPeerStatus, 0, sizeof(g_flightNetWorldChecksumPeerStatus));
	for (int playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
		g_playerConnected[playerIdx] = 1;
		g_players[playerIdx].connectedFlag = playerIdx < playerCount ? 1 : 0;
		g_players[playerIdx].impactDamageCooldownTime = 0;
	}
	memset(g_inputFrameCount, 0, sizeof(g_inputFrameCount));
}

static void XwaFlightTask_ResetPlayersForMissionRestart(int playerCount) {
	for (int playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
		uint8_t cockpitLookAvailable;
		uint32_t networkTailWord;

		cockpitLookAvailable = g_players[playerIdx].cockpitLookAvailable;
		memcpy(&networkTailWord, ((uint8_t*)&g_players[playerIdx]) + 2967, sizeof(networkTailWord));
		memset(&g_players[playerIdx], 0, sizeof(g_players[playerIdx]));
		g_players[playerIdx].pendingActionTimer = 0;
		g_players[playerIdx].hasCheckpointFlag = 0;
		g_players[playerIdx].cockpitLookAvailable = cockpitLookAvailable;
		memcpy(((uint8_t*)&g_players[playerIdx]) + 2967, &networkTailWord, sizeof(networkTailWord));
		if (cockpitLookAvailable) {
			g_players[playerIdx].cockpitVisible = 1;
		}
		g_players[playerIdx].connectedFlag = playerIdx < playerCount ? 1 : 0;
		g_players[playerIdx].impactDamageCooldownTime = 0;
	}

	memset(g_flightNetWorldChecksumPeerStatus, 0, sizeof(g_flightNetWorldChecksumPeerStatus));
	for (int playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
		g_playerConnected[playerIdx] = 1;
	}
	memset(g_inputFrameCount, 0, sizeof(g_inputFrameCount));
}

static void XwaFlightTask_ResetCockpitLights(void) {
	for (int lightIdx = 0; lightIdx < COCKPIT_LIGHT_COUNT; ++lightIdx) {
		g_cockpitLights[lightIdx].enabled = 0;
	}
}

static int XwaFlightTask_ShouldSkipHangarReady(void) {
	if (g_flightPlayerCount > 1) {
		return 1;
	}
	if (g_pilotData.campaignMode) {
		int missionDesc;

		missionDesc = g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId];
		return missionDesc == 50 || missionDesc == 51;
	}
	return !g_provingGroundsModeActive &&
		   g_missionHeader.body.missionType != XWA_MISSION_TYPE_ALLIANCE_CAMPAIGN &&
		   g_missionHeader.body.missionType != XWA_MISSION_TYPE_DEATH_STAR &&
		   g_missionHeader.body.missionType != XWA_MISSION_TYPE_FAMILY_CAMPAIGN;
}

static void XwaFlightTask_InitProjectionAndPalette(void) {
	RgbTriplet palette[256];

	g_screenHeight = height;
	g_screenWidth = width;
	g_surfacePitch = FlightDisplay_GetPrimarySurfacePitch();
	perspShift = 9;
	g_projAspectY = 0;
	switch (g_flightResolutionMode) {
		case FLIGHT_RES_800x600:
			g_flightHudScaleFactor = 1.0f;
			g_flightSwPointSpriteScale = 1.25f;
			g_projScaleInt = 640;
			g_projScaleHalfInt = 320;
			break;
		case FLIGHT_RES_1024x768:
			g_flightHudScaleFactor = 1.28f;
			g_flightSwPointSpriteScale = 1.6f;
			g_projScaleInt = 819;
			g_projScaleHalfInt = 409;
			break;
		case FLIGHT_RES_1152x864:
			g_flightHudScaleFactor = 1.4400001f;
			g_flightSwPointSpriteScale = 2.0f;
			g_projScaleInt = 922;
			g_projScaleHalfInt = 461;
			break;
		case FLIGHT_RES_1280x1024:
			g_flightHudScaleFactor = 1.8f;
			g_flightSwPointSpriteScale = 2.0f;
			g_projScaleInt = 960;
			g_projScaleHalfInt = 480;
			break;
		case FLIGHT_RES_1600x1200:
			g_flightHudScaleFactor = 2.0f;
			g_flightSwPointSpriteScale = 2.5f;
			g_projScaleInt = 1280;
			g_projScaleHalfInt = 640;
			break;
		case FLIGHT_RES_640x480:
		default:
			g_flightHudScaleFactor = 1.0f;
			g_flightSwPointSpriteScale = 1.0f;
			g_projScaleInt = 512;
			g_projScaleHalfInt = 256;
			break;
	}
	/* The point sprite scale keeps the slot's value. */
	g_flightHudScaleFactor = XWA_FLIGHT_SCREEN_HUD_SCALE;
	g_projScaleInt = XWA_FLIGHT_SCREEN_PROJ_SCALE;
	g_projScaleHalfInt = XWA_FLIGHT_SCREEN_PROJ_SCALE / 2;
	g_projScale = (float)(unsigned int)g_projScaleInt;
	g_projScaleDiv512 = g_projScale * (1.0f / 512.0f);
	XwaCockpitView_SaveStockProjection();

	FlightSurface_Lock();
	FlightSw_InitLineBuffer();
	FlightSurface_Unlock();
	DebugPrintf("");
	FlightDisplay_Flip();
	FlightRender_InstallCallbacks(3u);
	FeDiskIo_ReadAllBytesOrFatal("newpal.act", palette);
	for (int colorIdx = 0; colorIdx < 128; ++colorIdx) {
		RgbTriplet low;
		RgbTriplet high;
		int highIdx;

		highIdx = 255 - colorIdx;
		low = palette[colorIdx];
		high = palette[highIdx];
		palette[colorIdx].r = (uint8_t)(high.r >> 2);
		palette[colorIdx].g = (uint8_t)(high.g >> 2);
		palette[colorIdx].b = (uint8_t)(high.b >> 2);
		palette[highIdx].r = (uint8_t)(low.r >> 2);
		palette[highIdx].g = (uint8_t)(low.g >> 2);
		palette[highIdx].b = (uint8_t)(low.b >> 2);
	}
	g_flightSetPaletteRangeFn(palette, 0, 0x100u);
	FlightPalette_Reset();
}

static int XwaFlightTask_WaitForFrameStepDue(void) {
	if (g_filmPlaybackMode) {
		return 1;
	}
	g_inputTimestamp += (int)Time_GetFrameDelta();
	return g_inputTimestamp - g_gameTime >= XwaModernFlightTiming_StepTicks();
}

/* Port deviation: a negative prediction counts as 0. The original moves the
   target toward `desiredTimestamp` by at most an eighth of the prediction.
   From a negative prediction, that moves it away instead, further on each
   frame, and the game time runs away. With steps of at least 8 ticks the
   prediction stays near 8, and normal flight waits until the input clock is
   ahead of the game time, which keeps it positive. But film playback doesn't
   wait, and with the high-rate timing a recorded step can be 1 tick, so the
   prediction can reach -1 there. */
static int XwaFlightTask_SmoothedStepTarget(int desiredTimestamp, int currentGameTime) {
	const int predicted = g_xwaFlightTaskPredictedFrameDelta > 0 ? g_xwaFlightTaskPredictedFrameDelta : 0;
	int target;

	if (g_xwaFlightTaskLastStepTargetTimestamp != 0) {
		target = g_xwaFlightTaskLastStepTargetTimestamp + predicted;
		if (target < desiredTimestamp) {
			int delta;

			delta = desiredTimestamp - target;
			if (delta > (predicted >> 3)) {
				delta = predicted >> 3;
			}
			if (delta == 0) {
				delta = 1;
			}
			if (delta > 4) {
				delta = desiredTimestamp - target;
			}
			target += delta;
		} else if (target > desiredTimestamp) {
			int delta;

			delta = target - desiredTimestamp;
			if (delta > (predicted >> 3)) {
				delta = predicted >> 3;
			}
			if (delta == 0) {
				delta = 1;
			}
			if (delta > 4) {
				delta = target - desiredTimestamp;
			}
			target -= delta;
		}
	} else {
		target = desiredTimestamp;
	}

	if (XwaModernFlightTiming_StepTicks() != 1 && target - currentGameTime < 4) {
		target = currentGameTime + 4;
	}
	return target;
}

static void XwaFlightTask_UpdateNetworkIndicators(void) {
	int clockLead;

	clockLead = g_inputTimestamp - g_serverTickTime - g_flightNetClockLeadAllowanceMs;
	if (clockLead >= 472) {
		g_lagIndicator = clockLead >= 944 ? (clockLead >= 1416) + 2 : 1;
	} else {
		g_lagIndicator = 0;
	}

	if (g_xwaFlightTaskPingPrevHostDropCount != 0) {
		int hostDplayId;
		int hostDropCount;

		hostDplayId = NetSession_GetHostDplayId();
		hostDropCount = NetReliable_GetPeerPacketDropCountByDpid(hostDplayId);
		g_xwaFlightTaskPingDropScore += 10 * (hostDropCount - g_xwaFlightTaskPingPrevHostDropCount);
		if (g_xwaFlightTaskPingDropScore != 0) {
			g_pingIndicator =
				g_xwaFlightTaskPingDropScore >= 10 ? (g_xwaFlightTaskPingDropScore >= 20) + 2 : 1;
		} else {
			g_pingIndicator = 0;
		}
		g_xwaFlightTaskPingPrevHostDropCount = hostDropCount;
		if (g_xwaFlightTaskPingDropScore != 0) {
			--g_xwaFlightTaskPingDropScore;
		}
	} else {
		g_pingIndicator = 0;
	}
}

/* Makes the game calculate the direction vectors of the other players' ships again, after their angles have
   changed. The original restores the world before each step, but the port also runs steps after a picture. */
static void XwaFlightTask_MarkRemoteShipsTurned(void) {
	int playerIdx;

	if (g_flightPlayerCount <= 1) {
		return;
	}
	for (playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
		const ObjectRecord* object;

		if (playerIdx == g_localPlayer || !g_players[playerIdx].connectedFlag ||
			g_players[playerIdx].objectIndex == 0xffff) {
			continue;
		}
		object = &g_objectTable[g_players[playerIdx].objectIndex];
		if (object->objectType != OBJ_None && object->mobj != NULL) {
			object->mobj->moveVectorDirty = 1;
			object->mobj->orientMatrixDirty = 1;
		}
	}
}

/* Moves the other players' ships to the places where this picture shows them. They stay there until the next
   frame, because the modern renderer copies the objects after this one (XwaSnapshot_CaptureFlight). */
static void XwaFlightTask_SmoothRemoteShips(void) {
	FlightSync_ApplyRemotePlayerRenderSmoothing();
	XwaFlightTask_MarkRemoteShipsTurned();
	g_xwaFlightTaskShipsSmoothed = 1;
}

/* Moves the ships back to their places in the world. */
static void XwaFlightTask_RestoreRemoteShips(void) {
	if (!g_xwaFlightTaskShipsSmoothed) {
		return;
	}
	g_xwaFlightTaskShipsSmoothed = 0;
	FlightSync_CaptureRemotePlayerRenderSamples();
	XwaFlightTask_MarkRemoteShipsTurned();
}

static void XwaFlightTask_RenderFrameAndAudio(const XwaFlightTaskLoopTiming* timing) {
	int renderStartTimestamp;
	int renderTicks;
	int loopTicks;
	int updateTicks;

	if (XwaFlightModal_IsActive()) {
		return;
	}

	g_inputTimestamp += (int)Time_GetFrameDelta();
	updateTicks = g_inputTimestamp - timing->preStepTimestamp;
	g_inputTimestamp += (int)Time_GetFrameDelta();
	XwaFlightTask_UpdateNetworkIndicators();
	renderStartTimestamp = g_inputTimestamp;
	FlightSync_ApplyRemotePlayerRenderSmoothing();
	if (g_inHangarReady) XwaTelemetry_TickHangar();
	else XwaTelemetry_Tick();
	XwaFlightTask_SmoothRemoteShips();
	if (g_flightPlayerCount > 1) {
		g_flightSfxSideEffectGate = 1;
	}
	/* While classic rendering is suppressed, nothing shows this frame, so the
	   back-buffer clear in it can wait (AeronDx5_SetClassicFlightFrameActive). */
	XwaPort_SetClassicFlightFrameActive(1);
	XwaCameraMotion_Update();
	if (g_inHangarReady) {
		Hangar_RenderReadyScreen();
	} else {
		FlightView_RenderFrame();
	}
	XwaPort_SetClassicFlightFrameActive(0);
	g_flightSfxSideEffectGate = 0;
	Sound_FlushQueuedEffects();
	/* The stock loop only updates the 3D sound state g_sound3DUpdatesPerSecond
	   (8) times a game second: when more than 236 / 8 = 29 ticks have passed.
	   Sources then jump in direction and volume 8 times a second, which is
	   audible. Updating every frame moves them smoothly. The update itself
	   still runs at most once per game time step. It only reads the
	   simulation, and the original already runs it here on any frame. */
	Sound_Update3DListenerAndSources();
	g_inputTimestamp += (int)Time_GetFrameDelta();
	renderTicks = g_inputTimestamp - renderStartTimestamp;
	loopTicks = g_inputTimestamp - timing->frameStartTimestamp;
	if (loopTicks == 0) {
		loopTicks = 1;
	}
	if (g_flightTimestampScaleOverride) {
		g_inputTimestamp += g_flightTimestampScaleOverride * loopTicks;
	}
	if (g_flightConfTickCounter) {
		char overlay[160];

		if (g_flightTickOverlayWindowTicks > 944) {
			g_flightTickOverlaySampleCount = 0;
			g_flightTickOverlayWindowTicks = 0;
		}
		g_flightTickOverlayWindowTicks += loopTicks;
		g_flightTickOverlayLastLoopTicks = loopTicks;
		++g_flightTickOverlaySampleCount;
		sprintf(overlay, "R:%-2d U:%-2d N:%-2d O:%-2d T:%-2d FR:%-2d NOW:%-7dL:%-7dS:%-7dW:%-3dD:%-3dA%d\n",
				renderTicks, updateTicks, timing->networkProcessTicks,
				loopTicks - renderTicks - updateTicks - timing->networkProcessTicks, loopTicks,
				236 / loopTicks, g_inputTimestamp, g_gameTime, g_serverTickTime,
				g_inputTimestamp - g_serverTickTime, g_flightNetClockLeadAllowanceMs,
				g_flightNetClockAdjustAccumTicks);
		sprintf(overlay, "lT:%-6d LlT:%-6d LlD:%-6d Target:%-6d\n", g_gameTime,
				g_xwaFlightTaskLastStepTargetTimestamp, g_xwaFlightTaskPredictedFrameDelta,
				g_xwaFlightTaskOverlayTargetTimestamp);
		(void)overlay;
	} else {
		g_flightTickOverlaySampleCount = 0;
		g_flightTickOverlayWindowTicks = 0;
	}
}

static void XwaFlightTask_EnterHangarReady(XwaFlightTaskHangarContinuation continuation) {
	g_xwaFlightTaskHangarContinuation = continuation;
	g_xwaFlightTaskPendingHangarTicks = 0;
	g_xwaFlightTaskPhase = XWA_FLIGHT_TASK_PHASE_HANGAR_READY;
}

static int XwaFlightTask_EnterRequestedHangarReady(XwaFlightTaskHangarContinuation continuation) {
	if (!g_xwaHangarReadyLoopRequested) {
		return 0;
	}
	g_xwaHangarReadyLoopRequested = 0;

	XwaFlightTask_EnterHangarReady(continuation);
	return 1;
}

static int XwaFlightTask_UpdateHangarFromFlightFrame(int elapsedTicks) {
	int stepTicks;
	int advanceTicks;
	uint16_t savedElapsedTicks;
	int result;

	if (!g_inHangarReady) {
		g_xwaFlightTaskPendingHangarTicks = 0;
		return 0;
	}
	if (elapsedTicks > 0) {
		g_xwaFlightTaskPendingHangarTicks += elapsedTicks;
	}

	stepTicks = XwaModernFlightTiming_HangarStepTicks();
	if (g_xwaFlightTaskPendingHangarTicks < stepTicks) {
		return 0;
	}

	advanceTicks = g_xwaFlightTaskPendingHangarTicks - g_xwaFlightTaskPendingHangarTicks % stepTicks;
	g_xwaFlightTaskPendingHangarTicks -= advanceTicks;
	/* The hangar step sees the ticks it covers as g_elapsedTicks, as in the
	   hangar-ready loop and the original, where both were one frame; the last
	   flight step's may be shorter. */
	savedElapsedTicks = g_elapsedTicks;
	g_elapsedTicks = (uint16_t)advanceTicks;
	result = Hangar_UpdateLaunch(advanceTicks);
	g_elapsedTicks = savedElapsedTicks;
	return result;
}

static void XwaFlightTask_RunHangarReadyFrame(void) {
	int startGameTime;
	int elapsed;
	int off;
	int playerIdx;

	g_inputTimestamp += (int)Time_GetFrameDelta();
	if (g_inputTimestamp - g_gameTime < XwaModernFlightTiming_HangarStepTicks()) {
		return;
	}

	startGameTime = g_gameTime;
	elapsed = g_inputTimestamp - startGameTime;
	g_elapsedTicks = (uint16_t)elapsed;
	XwaModernFlightTiming_BeginAdvance((uint16_t)elapsed);

	for (off = 0; off < (int)sizeof(PlayerFlightTransientTimers); off += 2) {
		for (playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
			if (g_players[playerIdx].connectedFlag) {
				uint16_t* timer;
				int16_t nextValue;

				timer = (uint16_t*)((char*)&g_playerFlightTransientTimers[playerIdx] + off);
				nextValue = (int16_t)(*timer - elapsed);
				if (*timer) {
					*timer = (uint16_t)nextValue;
					if (nextValue < 0) {
						*timer = 0;
					}
				}
			}
		}
	}

	{
		int16_t clockWord;

		clockWord = g_missionElapsedClock.subsecondTicks;
		clockWord -= (int16_t)elapsed;
		g_missionElapsedClock.subsecondTicks = clockWord;
		if (clockWord <= 0) {
			clockWord += 236;
			g_missionElapsedClock.subsecondTicks = clockWord;
			Hud_AdvanceFlightMessagePaneTimers();
		}
	}

	{
		int fire;

		fire = (g_flightGlobalCountdownTimers[2] == 0);
		if (!fire) {
			int16_t nextValue;

			nextValue = (int16_t)(g_flightGlobalCountdownTimers[2] - elapsed);
			g_flightGlobalCountdownTimers[2] = (uint16_t)nextValue;
			if (nextValue < 0) {
				g_flightGlobalCountdownTimers[2] = 0;
			}
			fire = (g_flightGlobalCountdownTimers[2] == 0);
		}
		if (fire) {
			g_flightGlobalCountdownTimers[2] = 15;
			/* Models with crew.always_animate also animate their crew in the
			   hangar, on every object and in every view. */
			if (g_flightPlayerCount == 1 && g_players[g_localPlayer].viewState.externalCameraActive &&
				!XwaArticulation_CrewAlwaysAnimates(g_players[g_localPlayer].objectIndex)) {
				FlightObject_AnimateCrewMeshRotations((uint16_t)g_players[g_localPlayer].objectIndex, 0);
			}
			XwaArticulation_StepHangarCrew();
		}
	}
	XwaArticulation_StepHangarCrewAngles();

	Hud_UpdateFlightMessagePanes();
	Flight_UpdateDynamicMusicState();
	Hangar_UpdateLaunch(elapsed);
	if (XwaFlightModal_IsActive()) {
		return;
	}
	g_gameTime = g_inputTimestamp;
	Sound_FlushQueuedEffects();
	/* Every frame, as in the flight loop above. */
	Sound_Update3DListenerAndSources();
	if (g_launchAnimDone || g_flightExitRequest || !g_inHangarReady) {
		/* Leaving the hangar: the other objects get their own models back
		   from the hangar's swaps. */
		XwaHangars_LeaveHangar();
		if (g_xwaFlightTaskHangarContinuation == XWA_FLIGHT_TASK_HANGAR_CONTINUE_MISSION_START) {
			g_xwaFlightTaskPhase = XWA_FLIGHT_TASK_PHASE_MISSION_START;
		} else if (g_flightExitRequest) {
			XwaFlightTask_RequestInstanceCleanup(0);
		} else {
			g_xwaFlightTaskPhase = XWA_FLIGHT_TASK_PHASE_FRAME;
		}
		return;
	}
	Hangar_RenderReadyScreen();
	XwaTelemetry_TickHangar();
	g_gameTime = g_inputTimestamp;
}

static void XwaFlightTask_RequestInstanceCleanup(int restartMission) {
	XwaFlightPauseTask_Shutdown();
	g_xwaFlightTaskRestartMission = restartMission;
	g_xwaFlightTaskPhase = XWA_FLIGHT_TASK_PHASE_INSTANCE_CLEANUP;
}

static void XwaFlightTask_MarkComplete(void) {
	g_xwaFlightTaskPhase = XWA_FLIGHT_TASK_PHASE_DONE;
	g_xwaFlightTaskComplete = 1;
}

static void XwaFlightTask_ReturnFromMissionEntryFailure(int shutdownSoundEngine) {
	if (shutdownSoundEngine) {
		Sound_Shutdown_Sound_Engine();
	}
	FeDiskIo_FreeModelResources();
	memcpy(&g_localPlayerSnapshotOnFlightExit, &g_players[g_localPlayer],
		   sizeof(g_localPlayerSnapshotOnFlightExit));
	Backdrop_FreeCoordinateBuffers();
	Console_FreeMacros();
	FlightStarfield_Shutdown();
	XwaFlightTask_MarkComplete();
}

static void XwaFlightTask_FailMissionStart(void) {
	Aeron_LogWarn("xwa.network", "the flight didn't start");
	g_flightDisplaySurfacesActive = 0;
	Sound_StopAllInstances();
	XwaFlightTask_Log("mission-start-sync-failed");
	XwaFlightTask_ReturnFromMissionEntryFailure(0);
}

/* The state of the flight before its first frame. */
static void XwaFlightTask_BeginFrames(void) {
	g_flightReturnToMissionSetupRequested = 0;
	if (g_filmPlaybackMode) {
		g_filmPlaybackTimestampOverrideApplied = 1;
	}
	g_filmPlaybackStepCatchupTicks = 0;
	g_xwaFlightTaskLastStepTargetTimestamp = 0;
	g_xwaFlightTaskOverlayTargetTimestamp = 0;
	g_lastLocalReplayInputTimestamp = 0;
	g_flightSfxSideEffectGate = 0;
	g_xwaFlightTaskPredictedFrameDelta = 0;
	g_xwaFlightTaskPingPrevHostDropCount = 0;
	g_xwaFlightTaskPingDropScore = 0;
	g_xwaFlightTaskRecoveryCountdownState = 0;
	memset(&g_xwaFlightTaskHostWait, 0, sizeof(g_xwaFlightTaskHostWait));
	g_xwaFlightTaskPhase = XWA_FLIGHT_TASK_PHASE_FRAME;
}

static int XwaFlightTask_RunSinglePlayerFrame(void) {
	int targetTimestamp;
	int realInputTimestamp;
	int missionEndPending;
	XwaFlightTaskLoopTiming timing;

	g_inputTimestamp += (int)Time_GetFrameDelta();
	timing.frameStartTimestamp = g_inputTimestamp;
	if (!XwaFlightTask_WaitForFrameStepDue()) {
		return 1;
	}

	timing.preStepTimestamp = g_inputTimestamp;
	FlightNet_ProcessIncomingPackets();
	if (!NetSession_GetLocalPlayerId() && g_flightNetHostTimeoutElapsedMs > 7080) {
		int localPlayer;

		localPlayer = g_localPlayer;
		g_players[localPlayer].connectedFlag = 0;
		FlightNet_MarkPilotNetworkPlayerLeft(localPlayer);
		XwaFlightTask_RequestInstanceCleanup(0);
		return 1;
	}
	g_inputTimestamp += (int)Time_GetFrameDelta();
	timing.networkProcessTicks = g_inputTimestamp - timing.preStepTimestamp;
	missionEndPending = Flight_CheckMissionEndAndExitRequest();
	/* The mission ended during a recording, and the film name prompt is open.
	   The check runs again once it closes. */
	if (XwaFlightDialogs_IsFilmSavePending()) {
		return 1;
	}
	if (XwaFlightTask_EnterRequestedHangarReady(XWA_FLIGHT_TASK_HANGAR_CONTINUE_FLIGHT)) {
		return 1;
	}
	if (missionEndPending) {
		if (g_gameTime == g_serverTickTime) {
			if (g_messageLogFileWriteRequested) {
				msg_writeMessageLogFile();
				g_messageLogFileWriteRequested = 0;
			}
			XwaFlightTask_RequestInstanceCleanup(0);
			return 1;
		}
		if (g_inputTimestamp - g_gameTime > 1180) {
			XwaFlightTask_RequestInstanceCleanup(0);
			return 1;
		}
		XwaFlightTask_WaitForFrameStepDue();
		return 1;
	}
	if (g_flightExitRequest) {
		XwaFlightTask_RequestInstanceCleanup(0);
		return 1;
	}

	timing.preStepTimestamp = g_inputTimestamp;
	g_inputTimestamp += (int)Time_GetFrameDelta();
	targetTimestamp = XwaFlightTask_SmoothedStepTarget(g_inputTimestamp, g_gameTime);
	g_xwaFlightTaskOverlayTargetTimestamp = targetTimestamp;
	realInputTimestamp = g_inputTimestamp;
	g_inputTimestamp = targetTimestamp;
	g_xwaFlightTaskPredictedFrameDelta = targetTimestamp - g_xwaFlightTaskLastStepTargetTimestamp;
	FlightNet_SampleAndSendInput();
	g_flightSimSideEffectsSuppressed = 0;
	dtMs = g_inputTimestamp - g_gameTime;
	Flight_StepSimToTime(g_inputTimestamp);
	XwaFlightTask_EnterRequestedHangarReady(XWA_FLIGHT_TASK_HANGAR_CONTINUE_FLIGHT);
	if (!g_filmPlaybackMode || g_flightStepRanThisFrame) {
		if (g_inHangarReady) {
			if (XwaFlightTask_UpdateHangarFromFlightFrame(dtMs)) {
				XwaFlightTask_RequestInstanceCleanup(0);
				return 1;
			}
		} else {
			g_xwaFlightTaskPendingHangarTicks = 0;
			if (g_provingGroundsModeActive && !g_flightMissionEndPending) {
				Yard_UpdateChallengeTick(dtMs);
			}
		}
		if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_DEATH_STAR) {
			DeathStarTunnel_Update();
		}
		g_flightStepRanThisFrame = 0;
	}
	if (g_filmPlaybackTimestampOverrideApplied) {
		targetTimestamp = g_inputTimestamp;
		realInputTimestamp = g_inputTimestamp;
		g_xwaFlightTaskOverlayTargetTimestamp = g_inputTimestamp;
		g_xwaFlightTaskPredictedFrameDelta = g_gameTime - g_xwaFlightTaskLastStepTargetTimestamp;
	}
	g_gameTime = g_inputTimestamp;
	g_serverTickTime = g_inputTimestamp;
	g_xwaFlightTaskLastStepTargetTimestamp = g_inputTimestamp;
	g_inputTimestamp = realInputTimestamp + g_inputTimestamp - targetTimestamp;
	if (g_filmPlaybackMode == 2 && XwaFilmBenchmark_IsPlaying()) {
		/* A film played with --play-film must show the same frames on every
		   run. g_gameTime follows the real clock, and the render code reads
		   it: trail points get their age from it. So the frame is rendered
		   with the film's time. */
		const int realGameTime = g_gameTime;

		g_gameTime = g_filmStepInputTimestamp;
		XwaFlightTask_RenderFrameAndAudio(&timing);
		g_gameTime = realGameTime;
		return 1;
	}
	XwaFlightTask_RenderFrameAndAudio(&timing);
	return 1;
}

/* The host's messages stopped, so this client's clock is too far ahead. The original waits for the host in a
   loop, for at most 30 seconds. Here each tick does one turn of that loop (XwaFlightTask_WaitForHost). */
static void XwaFlightTask_BeginHostWait(void) {
	char line[256];
	char* statusPlayerName;

	Aeron_LogWarn("xwa.network", "tick %d: no messages from the host, waiting (%d ticks ahead of the host)",
				  g_serverTickTime, g_inputTimestamp - g_serverTickTime);
	FlightNet_BroadcastPlayerDisconnected(g_localPlayer);
	g_flightNetHostTimeoutElapsedMs = 0;
	g_inputTimestamp += (int)Time_GetFrameDelta();
	g_xwaFlightTaskHostWait.active = 1;
	g_xwaFlightTaskHostWait.pulseTicks = 0;
	FlightAlert_SaveBoxBackground();
	strcpy(line, g_strDiskIoMessages[24]);
	statusPlayerName = FlightNet_GetStatusPlayerName();
	if (statusPlayerName != NULL) {
		strcat(line, statusPlayerName);
	}
	FlightAlert_DrawBox(1, line, NULL, 0x34u);
}

static void XwaFlightTask_DrawHostWaitCountdown(void) {
	const int timeoutBucket = (7080 - g_flightNetHostTimeoutElapsedMs) / 118;
	char line[256];

	if (timeoutBucket == g_xwaFlightTaskRecoveryCountdownState) {
		return;
	}
	g_xwaFlightTaskRecoveryCountdownState = timeoutBucket;
	if (timeoutBucket < 50) {
		sprintf(line, g_strDiskIoMessages[31], timeoutBucket / 2, 5 * (timeoutBucket & 1));
		FlightAlert_DrawBox(3, line, NULL, 0x34u);
	} else if ((timeoutBucket & 1) != 0) {
		FlightAlert_DrawBox(3, g_strDiskIoMessages[30], NULL, 0x34u);
	} else {
		FlightAlert_DrawBox(3, g_strDiskIoMessages[26], NULL, 0x34u);
	}
}

/* The local player leaves the flight, because the host doesn't answer any more or the connection is lost. */
static void XwaFlightTask_LeaveWithoutHost(void) {
	g_xwaFlightTaskHostWait.active = 0;
	g_flightMissionEndPending = 1;
	FlightNet_BroadcastPlayerAbort(g_localPlayer);
	g_playerAbortFlags[g_localPlayer] = 1;
	XwaFlightFrame_DropPrediction();
	FlightNet_MarkPilotNetworkPlayerLeft(g_localPlayer);
	XwaFlightTask_RequestInstanceCleanup(0);
}

static void XwaFlightTask_WaitForHost(void) {
	const int savedTimestamp = g_inputTimestamp;
	int leave;
	int recovered;
	int elapsed;

	leave = FlightInput_HasKeyReady() && FlightInput_GetNextKey() == 27;
	if (!leave) {
		XwaFlightFrame_Confirm();
		g_inputTimestamp += (int)Time_GetFrameDelta();
		elapsed = g_inputTimestamp - savedTimestamp;
		g_xwaFlightTaskHostWait.pulseTicks += elapsed;
		g_flightNetHostTimeoutElapsedMs += elapsed;
		g_inputTimestamp = savedTimestamp;
		leave = g_flightNetHostTimeoutElapsedMs > 7080;
	}
	recovered = 0;
	if (!leave) {
		if (g_xwaFlightTaskHostWait.pulseTicks > 236) {
			FlightNet_SendStillLoadingPulse();
			g_xwaFlightTaskHostWait.pulseTicks = 0;
		}
		XwaFlightTask_DrawHostWaitCountdown();
		recovered = Flight_CheckMissionEndAndExitRequest() && g_gameTime == g_serverTickTime;
	}
	if (recovered || g_inputTimestamp - g_serverTickTime <= g_flightNetClockLeadAllowanceMs) {
		g_xwaFlightTaskHostWait.active = 0;
		FlightAlert_RestoreBoxBackground();
		Time_GetFrameDelta();
		if (Flight_CheckMissionEndAndExitRequest() && g_gameTime == g_serverTickTime) {
			XwaFlightTask_RequestInstanceCleanup(0);
			return;
		}
		g_flightNetClockAdjustAccumTicks +=
			g_inputTimestamp - (g_serverTickTime + g_flightNetClockLeadAllowanceMs);
		g_inputTimestamp = g_serverTickTime + g_flightNetClockLeadAllowanceMs;
		Aeron_LogInfo("xwa.network", "tick %d: receiving messages from the host again", g_serverTickTime);
		return;
	}
	if (leave) {
		Aeron_LogWarn("xwa.network", "flight ended at tick %d: %s", g_serverTickTime,
					  g_flightNetHostTimeoutElapsedMs > 7080 ? "no message from the host for 30 seconds"
															 : "the player stopped waiting for the host");
		XwaFlightTask_LeaveWithoutHost();
	}
}

static void XwaFlightTask_LogEnd(void) {
	int compared;
	int different;

	XwaFlightChecksum_Counts(&compared, &different);
	Aeron_LogInfo("xwa.network", "flight ended at tick %d: %s (worlds different in %d of %d comparisons)",
				  g_serverTickTime,
				  g_flightNetHostAbortReceived             ? "a player ended it for everybody"
				  : g_players[g_localPlayer].connectedFlag ? "the mission is over"
														   : "this player left",
				  different, compared);
}

static void XwaFlightTask_RunMultiplayerFrame(void) {
	const int drawnTick = g_xwaFlightTaskLastStepTargetTimestamp;
	XwaFlightTaskLoopTiming timing;
	int lagIndicator;

	/* The debriefing then shows the message that the host left (XwaNetworkSession_EndFlight). */
	if (XwaNetworkSession_IsLost()) {
		Aeron_LogWarn("xwa.network", "flight ended at tick %d: the connection to the host is lost",
					  g_serverTickTime);
		XwaFlightTask_LeaveWithoutHost();
		return;
	}
	if (g_xwaFlightTaskHostWait.active) {
		XwaFlightTask_WaitForHost();
		return;
	}
	timing.frameStartTimestamp = g_inputTimestamp;
	timing.preStepTimestamp = g_inputTimestamp;
	timing.networkProcessTicks = 0;
	switch (XwaFlightFrame_Run()) {
		case XWA_FLIGHT_FRAME_END:
			if (g_messageLogFileWriteRequested) {
				msg_writeMessageLogFile();
				g_messageLogFileWriteRequested = 0;
			}
			XwaFlightTask_LogEnd();
			XwaFlightTask_RequestInstanceCleanup(0);
			return;
		case XWA_FLIGHT_FRAME_HOST_SILENT:
			XwaFlightTask_BeginHostWait();
			return;
		case XWA_FLIGHT_FRAME_UNFINISHED:
			g_xwaFlightTaskKeepsPicture = 1;
			g_xwaFlightTaskNextWakeElapsedUs = XwaTime_GetElapsedUs();
			return;
		case XWA_FLIGHT_FRAME_UNCHANGED:
			/* When the host's messages are late, the prediction stops and nothing else redraws the picture.
			   Redraw it so that the "High Latency" text appears and disappears. */
			lagIndicator = g_lagIndicator;
			XwaFlightTask_UpdateNetworkIndicators();
			if (g_lagIndicator != lagIndicator) {
				break;
			}
			g_xwaFlightTaskKeepsPicture = 1;
			return;
		case XWA_FLIGHT_FRAME_DRAW:
			break;
	}
	XwaFlightTask_EnterRequestedHangarReady(XWA_FLIGHT_TASK_HANGAR_CONTINUE_FLIGHT);
	if (g_inHangarReady) {
		XwaFlightTask_UpdateHangarFromFlightFrame(g_gameTime - drawnTick);
	} else {
		g_xwaFlightTaskPendingHangarTicks = 0;
	}
	g_xwaFlightTaskLastStepTargetTimestamp = g_gameTime;
	XwaFlightTask_RenderFrameAndAudio(&timing);
}

/* Releases the flight surfaces, like the end of Flight_Main @ 0x50A7E0. */
void XwaFlightTask_FreeSurfaces(void) {
	XwaFlightModal_DetachSurfaces();

	if (g_flightOffscreenSurface) {
		g_flightOffscreenSurface->lpVtbl->Release(g_flightOffscreenSurface);
		g_flightOffscreenSurface = 0;
	}
	if (g_flightBackBufferSurface) {
		g_flightBackBufferSurface->lpVtbl->Release(g_flightBackBufferSurface);
		g_flightBackBufferSurface = 0;
	}
	if (g_flightPrimarySurface) {
		g_flightPrimarySurface->lpVtbl->Release(g_flightPrimarySurface);
		g_flightPrimarySurface = 0;
	}
}

/* The part of the start that comes after the connection to the other players. */
static int XwaFlightTask_InitDevices(void) {
	int configIndex;

	XwaFlightTask_ApplyFlightConfig();
	XwaFlightTask_ApplyFlightResolution();
	if (!FlightDisplay_Init()) {
		NetSession_Shutdown();
		return 0;
	}
	XwaFlightTask_StoreActualConfigAfterDisplayInit();
	if (g_flightConfPowerVr) {
		FlightText_SetHardwareGlyphDepth(0.000001f);
	} else {
		FlightText_SetHardwareGlyphDepth(1.0f);
	}
	if (g_useHardware3D) {
		g_bilinearEnabled = Renderer_CanUseBilinearFiltering() && g_bilinearEnabled;
		if (!g_bilinearEnabled && !g_explosionResLevel) {
			g_explosionResLevel = 1;
		}
	}
	XwaRenderStatePresets_Init();

	DebugPrintf("Init Dinput\n");
	if (g_flightConfDirectInput && !DInput_Init()) {
		g_flightConfDirectInput = 0;
	}
	DebugPrintf("Init Dsound\n");
	g_flightSoundInitStartTimeMs = (int)XwaTime_GetElapsedTicks();
	Sound_Init_Sound_Engine(0);
	strcpy(g_currentMissionFile, g_argMissionPath);
	g_filmPlaybackMode = 0;
	if (!XwaFlightTask_LoadFilmHeader(g_xwaFlightTaskFilmPath)) {
		return 0;
	}

	configIndex = NetSession_GetPlayerCount() > 1;
	(void)configIndex;
	g_xwaFlightTaskActive = 1;
	g_xwaFlightTaskPhase = XWA_FLIGHT_TASK_PHASE_MAIN_LOOP_INIT;
	g_xwaFlightTaskNextWakeElapsedUs = XwaTime_GetElapsedUs();
	g_xwaFlightTaskResult = 1;
	XwaFlightTask_Log("init-complete");
	return 1;
}

int XwaFlightTask_Init(char* missionCmdLine, const char* filmFilePath) {
	int numHumanPlayers;
	int localId;
	int connected;

	XwaFlightPauseTask_Shutdown();
	g_xwaFlightTaskShipsSmoothed = 0;
	g_xwaFlightTaskActive = 0;
	g_xwaFlightTaskComplete = 0;
	g_xwaFlightTaskResult = 0;
	g_xwaFlightTaskPhase = XWA_FLIGHT_TASK_PHASE_INACTIVE;
	g_xwaFlightTaskLoadingStage = XWA_FLIGHT_LOADING_STAGE_STEP0;
	g_xwaFlightTaskLoadingStartTick = 0;
	g_xwaFlightTaskLoadingHold = 0;
	g_xwaFlightTaskLastLoggedPhase = XWA_FLIGHT_TASK_PHASE_INACTIVE;
	g_xwaFlightTaskTickLogCount = 0;
	g_xwaFlightTaskFilmPathWasSet = filmFilePath != 0 && filmFilePath[0] != '\0';
	g_xwaFlightTaskLastStepTargetTimestamp = 0;
	g_xwaFlightTaskOverlayTargetTimestamp = 0;
	g_xwaFlightTaskPredictedFrameDelta = 0;
	g_xwaFlightTaskRestartMission = 0;
	g_xwaFlightTaskMissionLoaded = 0;
	g_xwaFlightTaskPingPrevHostDropCount = 0;
	g_xwaFlightTaskPingDropScore = 0;
	g_xwaFlightTaskRecoveryCountdownState = 0;
	g_xwaFlightTaskDirectWorldCleanup = 0;
	g_xwaFlightTaskFilmSavePending = 0;
	g_xwaFlightTaskHangarContinuation = XWA_FLIGHT_TASK_HANGAR_CONTINUE_MISSION_START;
	g_xwaFlightTaskPendingHangarTicks = 0;
	g_xwaHangarReadyLoopRequested = 0;

	DebugPrintf("Entering Flight_Main:");
	g_flightRenderToFrontend = 0;
	if (missionCmdLine == 0) {
		return 0;
	}

	g_filmPlaybackMode = 0;
	g_filmRecording = 0;
	XwaGameConfig_Load();
	g_flightConfFlicker = XwaFlightTask_FileExists(AERON_VFS_ROOT_ASSET, "flicker.txt") ? 0 : 1;
	g_FlightConfRivaTxt = XwaFlightTask_FileExists(AERON_VFS_ROOT_ASSET, "riva.txt") ? 1 : 0;
	g_flightConfPowerVr = XwaFlightTask_FileExists(AERON_VFS_ROOT_ASSET, "powervr.txt") ? 1 : 0;

	g_asyncFlag = g_gameConfig.asyncFlag;
	g_flightConfTrainCourse = strstr(missionCmdLine, "traincourse") != 0;
	g_flightConfNoPilot = strstr(missionCmdLine, "nopilot") != 0;
	g_flightConfDirectInput = strstr(missionCmdLine, "nodinput") != 0 ? 0 : 1;
	g_flightConfSfxEnabled = strstr(missionCmdLine, "nosfx") != 0 ? 0 : 1;
	g_flightConfMusicEnabled = strstr(missionCmdLine, "nomusic") != 0 ? 0 : 1;
	g_flightConfVoiceEnabled = strstr(missionCmdLine, "novoice") != 0 ? 0 : 1;
	g_flightConfTickCounter =
		strstr(missionCmdLine, "notickcounter") != 0 ? 0 : strstr(missionCmdLine, "tickcounter") != 0;
	inProgressLaunch = strstr(missionCmdLine, "inprogress") != 0;
	g_flightConfNewNet = strstr(missionCmdLine, "newnet") != 0;
	g_flightConfNoLauncher = strstr(missionCmdLine, "nolauncher") != 0;
	if (strstr(missionCmdLine, "nofullscreen") != 0) {
		g_flightFullscreen = 0;
	} else if (strstr(missionCmdLine, "fullscreen") != 0) {
		g_flightFullscreen = 1;
	}
	if (strstr(missionCmdLine, "nopageflip") != 0) {
		g_flightPageFlip = 0;
	} else if (strstr(missionCmdLine, "pageflip") != 0) {
		g_flightPageFlip = 1;
	}
	if (missionCmdLine[0] == '-') {
		g_flightStartedWithDashArg = 1;
	} else if (missionCmdLine[0] == '/' && missionCmdLine[1] == '+') {
		g_unusedFlightCmdLinePlusSwitchFlag = 1;
	}

	if (!XwaFlightTask_ParseCommandLine(missionCmdLine)) {
		return 0;
	}

	numHumanPlayers = atoi(g_argNumPlayersStr);
	localId = atoi(g_argLocalIdStr);
	connected = NetSession_InitGameSession(sessionName, g_argPilotName, localId, g_argMpGameName,
										   (NetworkTransportType)g_gameConfig.networkType, numHumanPlayers,
										   inProgressLaunch);
	if (!connected) {
		NetSession_Shutdown();
		return 0;
	}
	g_xwaFlightTaskFilmPath = filmFilePath;
	if (connected == XWA_NETWORK_PENDING) {
		g_xwaFlightTaskActive = 1;
		g_xwaFlightTaskPhase = XWA_FLIGHT_TASK_PHASE_SESSION;
		g_xwaFlightTaskNextWakeElapsedUs = XwaTime_GetElapsedUs();
		return 1;
	}
	return XwaFlightTask_InitDevices();
}

int XwaFlightTask_IsWaitingForPlayers(void) {
	return g_xwaFlightTaskActive && g_xwaFlightTaskPhase == XWA_FLIGHT_TASK_PHASE_SESSION;
}

int XwaFlightTask_WaitForPlayers(void) {
	const int status = XwaFlightNetwork_Session();

	if (status == XWA_NETWORK_PENDING) {
		g_xwaFlightTaskNextWakeElapsedUs = XwaTime_GetElapsedUs() + XWA_FLIGHT_FRAME_US;
		return status;
	}
	g_xwaFlightTaskActive = 0;
	g_xwaFlightTaskPhase = XWA_FLIGHT_TASK_PHASE_INACTIVE;
	if (status == 1) {
		return XwaFlightTask_InitDevices();
	}
	NetSession_Shutdown();
	return status;
}

/* `now`: run the next frame without waiting for its wake time
   (XwaFlightTask_RunFrameNow). */
static void XwaFlightTask_TickPhases(int now) {
	uint64_t nowUs;

	if (!g_xwaFlightTaskActive || g_xwaFlightTaskComplete) {
		if (g_xwaFlightTaskTickLogCount < 8u) {
			++g_xwaFlightTaskTickLogCount;
			XwaFlightTask_Log("tick-inactive-or-complete");
		}
		return;
	}
	g_xwaFlightTaskKeepsPicture = 0;
	nowUs = XwaTime_GetElapsedUs();
	if (XwaFlightPauseTask_Tick()) {
		g_xwaFlightTaskNextWakeElapsedUs = nowUs + XWA_FLIGHT_FRAME_US;
		return;
	}
	/* Modal continuations discard their elapsed host time; do not simulate on the completion frame. */
	if (XwaFlightDialogs_ContinueFlightOptions() || XwaFlightDialogs_ContinueHangarOptions() ||
		XwaFlightDialogs_ContinueFilmSave()) {
		g_xwaFlightTaskNextWakeElapsedUs = nowUs + XWA_FLIGHT_FRAME_US;
		return;
	}

	if (!now) {
		if (nowUs < g_xwaFlightTaskNextWakeElapsedUs) {
			if (g_xwaFlightTaskTickLogCount < 8u) {
				++g_xwaFlightTaskTickLogCount;
				XwaFlightTask_Log("tick-before-wake");
			}
			g_xwaFlightTaskKeepsPicture =
				g_xwaFlightTaskPhase == XWA_FLIGHT_TASK_PHASE_FRAME && g_flightPlayerCount > 1;
			return;
		}
		if (g_xwaFlightTaskTickLogCount < 8u) {
			++g_xwaFlightTaskTickLogCount;
			XwaFlightTask_Log("tick-run");
		}
		g_xwaFlightTaskNextWakeElapsedUs += XWA_FLIGHT_FRAME_US;
	}

	while (!g_xwaFlightTaskComplete) {
		XwaFlightTask_RestoreRemoteShips();
		XwaFlightTask_LogPhaseEntry();
		switch (g_xwaFlightTaskPhase) {
			case XWA_FLIGHT_TASK_PHASE_MAIN_LOOP_INIT: {
				int playerCount;

				Math_SetFpuSinglePrecisionMode();
				Flight_PumpWindowMessages();
				memset(g_playerAbortFlags, 0, sizeof(g_playerAbortFlags));
				g_pingIndicator = 0;
				g_lagIndicator = 0;
				g_flightReturnToMissionSetupRequested = 1;
				g_pauseState = 0;
				g_filmOverlayActive = 0;
				g_unusedFlightStepResetFlag = 0;
				g_filmPlaybackTimestampOverrideApplied = 0;
				g_flightStepRanThisFrame = 0;
				g_sw3dSkipOddScanlines = 0;
				g_flightNetHostAbortReceived = 0;
				fsfx_ClearSfxNameTable();
				FlightSync_ResetRemotePlayerRenderSmoothing();
				Time_ResetFrameDeltaClocks();
				g_flightDisplaySurfacesActive = 1;
				g_flightSimSideEffectsSuppressed = 0;
				g_flightReturnToFrontendRequested = 0;
				g_collideUpdateCollisionObjLink = 0;
				g_localPlayer = NetSession_FindPlayerSlotByDpid(NetSession_GetLocalDplayId());
				playerCount = NetSession_GetPlayerCount();
				memset(g_replayInputs, 0, sizeof(g_replayInputs));
				memset(&g_currentInputFrame, 0, sizeof(g_currentInputFrame));
				g_activeFlightPlayerCount = playerCount;
				g_flightPlayerCount = playerCount;
				/* The port's multiplayer always works like the original's
				   "async" setting: the clients send their inputs only to the host. */
				if (playerCount > 1) {
					g_asyncFlag = 1;
				}
				g_remotePlayerRenderSmoothingEnabled = g_asyncFlag;
				g_connectedPlayerCount = playerCount;
				g_maxConnectedPlayerCountThisMission = playerCount;
				if (g_filmPlaybackMode) {
					g_flightDifficulty = g_filmHeaderDifficulty;
					g_flightCollisionsEnabled = g_filmHeaderCollisionsEnabled;
				} else if (g_pilotData.missionDirectoryId == MISSION_DIRECTORY_SKIRMISH) {
					g_flightDifficulty = 1;
					g_flightCollisionsEnabled = g_gameConfig.collisions;
				} else if (!g_pilotData.campaignMode) {
					g_flightDifficulty = g_gameConfig.difficulty;
					g_flightCollisionsEnabled = g_gameConfig.collisions;
				} else {
					g_flightDifficulty = g_gameConfig.tourDifficulty;
					g_flightCollisionsEnabled = g_gameConfig.tourCollisions;
				}
				g_flightCraftJumpingEnabled = g_gameConfig.craftJumping;
				g_provingGroundsModeActive = g_pilotData.missionDirectoryId == MISSION_DIRECTORY_MELEE;
				g_missionRandomVariationEnabled = 0;
				g_flightLocatePlayersEnabled = g_gameConfig.locatePlayers;
				g_playerFlightGroupWaveMode = 1;
				g_missionTimeLimitActive = 0xffu;
				if ((unsigned int)g_pilotData.numHumanPlayersLastMission <= 1u) {
					g_teamVictoryTimeLimitMinutes = 1;
					g_aiOpponentsEnabled = 1;
				} else {
					g_teamVictoryTimeLimitMinutes = g_gameConfig.lastTeamTimeLimit;
					g_aiOpponentsEnabled = g_provingGroundsModeActive ? g_gameConfig.aiOpponents : 1;
				}
				g_craftImpactBounceEnabled = 1;
				Math_SeedRandom(g_gameConfig.randomSeed);
				GameRand_SetSavedSeed(0xACEDu);
				/* The original adds timeGetTime(). */
				GameRand_SetSecondarySeed((int16_t)(GameRand_GetPrimarySeed() + XwaTime_RandomSeedClock()));
				XwaFlightTask_ResetPlayersForMissionStart(playerCount);
				g_singleObjectUpdateOverrideIdx = -1;
				g_flightNetBufferWorldMessagesUntilChecksum = 0;
				g_flightNetWorldChecksumEpoch = 0;
				if (!g_flightConfNoPilot) {
					Mission_SyncPilotNetworkPlayersToSessionSlots();
				}
				pai_loadplans("paiplan");
				pai_cacheBuiltinPlanIds();
				XwaFlightTask_InitProjectionAndPalette();
				g_messageLogWriteIndex = 0xffffu;
				g_messageLogTotalCount = 0;
				g_flightSystemMessagesEnabled = 1;
				FeDiskIo_InitGlobalBuffers();
				FlightLoading_ShowInitialProgressScreen(1);
				g_xwaFlightTaskLoadingStartTick = XwaTime_GetElapsedTicks();
				g_xwaFlightTaskPhase = XWA_FLIGHT_TASK_PHASE_LOADING;
				XwaFlightTask_AdvanceLoadingStage(XWA_FLIGHT_LOADING_STAGE_STEP0);
				return;
			}

			case XWA_FLIGHT_TASK_PHASE_LOADING:
				switch (g_xwaFlightTaskLoadingStage) {
					case XWA_FLIGHT_LOADING_STAGE_STEP0:
						FlightInput_ResetRuntimeState();
						FlightLoading_PulseAndDrawProgressScreen(0);
						XwaFlightTask_AdvanceLoadingStage(XWA_FLIGHT_LOADING_STAGE_MISSION_INIT);
						return;

					case XWA_FLIGHT_LOADING_STAGE_MISSION_INIT:
						DebugPrintf("LOADING MISSION:%s", g_currentMissionFile);
						if ((uint16_t)Mission_Init(g_currentMissionFile) == 0) {
							XwaFlightTask_Log("mission-init-failed");
							XwaFlightTask_MarkComplete();
							return;
						}
						g_xwaFlightTaskMissionLoaded = 1;
						FeDiskIo_LoadFlightSfxBanks();
						FlightLoading_PulseAndDrawProgressScreen(1);
						XwaFlightTask_AdvanceLoadingStage(XWA_FLIGHT_LOADING_STAGE_VOICE);
						return;

					case XWA_FLIGHT_LOADING_STAGE_VOICE:
						fsfx_LoadMissionVoiceSfx();
						FlightLoading_PulseAndDrawProgressScreen(2);
						XwaFlightTask_AdvanceLoadingStage(XWA_FLIGHT_LOADING_STAGE_RESOURCES);
						return;

					case XWA_FLIGHT_LOADING_STAGE_RESOURCES:
						FeDiskIo_InitResources();
						XwaFlightTask_AdvanceLoadingStage(XWA_FLIGHT_LOADING_STAGE_RUNTIME_INIT);
						return;

					case XWA_FLIGHT_LOADING_STAGE_RUNTIME_INIT: {
						if (g_useHardware3D) {
							FlightText_BuildWidthTables();
							/* A flight font with metrics: font replaces the
							   widths that the game measured. */
							XwaFlightFonts_WriteWidthTables();
							Math_SetFpuSinglePrecisionMode();
						}
						FlightLight_InitCockpitLights();
						Math_SetFpuSinglePrecisionMode();
						FlightSurface_Lock();
						Mission_InitFlightRuntimeState();
						FlightSurface_Unlock();
						FlightStarfield_Init();
						Backdrop_BuildCoordinateBuffers();
						Hud_InitHUD();
						Console_RunAutoexec();
						for (int playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
							if (g_players[playerIdx].cockpitLookAvailable) {
								g_players[playerIdx].cockpitVisible = 1;
							}
						}
						FlightLoading_ShowInitialProgressScreen(0);
						FlightLoading_PulseAndDrawProgressScreen(7);
						XwaFlightTask_AdvanceLoadingStage(XWA_FLIGHT_LOADING_STAGE_DEBRIS);
						return;
					}

					case XWA_FLIGHT_LOADING_STAGE_DEBRIS:
						if (!Debris_InitRubbleModelTables()) {
							DebugPrintf("  *** UNABLE TO SETUP  STARSHIP DEBRIS ***\n");
							DebugPrintf("*** A RUBBLE MODEL MAY BE BAD OR MISSING ***\n");
						}
						g_currentQuadTexCoords = g_defaultQuadTexCoords;
						g_glowMarkScratchNormalVec = &g_glowMarkPlaneScratch.normal;
						g_glowMarkScratchUAxisRefVec = &g_glowMarkPlaneScratch.uAxis;
						FlightLoading_PulseAndDrawProgressScreen(8);
						/* Start the hold one tick early, so the black flip of the detach
						   tick is never shown. */
						g_xwaFlightTaskLoadingHold = 1;
						XwaFlightTask_AdvanceLoadingStage(XWA_FLIGHT_LOADING_STAGE_DETACH);
						return;

					case XWA_FLIGHT_LOADING_STAGE_DETACH:
					default:
						FlightLoading_DetachFrontendSurfaces();
						XwaFlightTask_Log("loading-detached");
						FlightSurface_ClearToBlack();
						FlightDisplay_Flip();
						g_hangarInitialReadyEntryPending = 1;
						g_exteriorModel = 0;
						g_cockpitModel = 0;
						g_xwaFlightTaskPhase = XWA_FLIGHT_TASK_PHASE_MISSION_INSTANCE_INIT;
						continue;
				}

			case XWA_FLIGHT_TASK_PHASE_MISSION_INSTANCE_INIT: {
				int skipHangarReady;

				g_flightExitRequest = 0;
				g_collideSweepAllowUnownedTargets = 0;
				g_collideRicochetDamageScale = 1.0f;
				RenderScene_ResetDepthProjectionScale();
				fsfx_ResetFlightSfxState(0);
				g_loadingModel = 1;
				FeDiskIo_LoadCockpitModel();
				FeDiskIo_LoadExteriorModel();
				g_loadingModel = 0;
				g_inHangarReady = 0;
				skipHangarReady = XwaFlightTask_ShouldSkipHangarReady();
				if (g_useHardware3D) {
					if (g_objRenderState != NULL) {
						Memory_FreeTagged("OBJECT3D", g_objRenderState);
					}
					g_objRenderState = (ObjectRenderState*)Memory_AllocTagged(
						"OBJECT3D", sizeof(ObjectRenderState) * (size_t)g_regionObjectSlotEnd);
					if (g_objRenderState != NULL) {
						memset(g_objRenderState, 0,
							   sizeof(ObjectRenderState) * (size_t)g_regionObjectSlotEnd);
					}
					GlowMark_ShutdownFrameScalesAndPools();
					RenderBatch_FreeDataPoolsThunk();
					Particle_InitEffectTemplates();
					GlowMark_InitFrameScalesAndPools();
					RenderBatch_AllocMeshPassBatches();
					FlightText_DetectStretchBug();
					RenderScene_End3D();
				}
				XwaFlightTask_ResetCockpitLights();
				Math_SetFpuSinglePrecisionMode();
				if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_DEATH_STAR) {
					skipHangarReady = 1;
					g_debrisEnabled = 0;
					DeathStar_Init();
				}
				g_hangarBackdropObjectType = 0;
				if (g_provingGroundsModeActive) {
					if (g_pilotData.meleeMissionIndex == -1) {
						g_yardChallengeMode = g_pilotData.provingGroundsMissionPerPlayer[0];
					} else {
						g_yardChallengeMode = (uint8_t)g_pilotData.meleeMissionIndex;
						skipHangarReady = 1;
					}
				}
				XwaModernFlightTiming_BeginSession(g_flightPlayerCount);
				XwaHighRateMotion_Reset();
				/* Original flight starts from a zeroed mission clock before
				   hangar entry captures its camera delay timestamps. */
				g_gameTime = 0;
				g_serverTickTime = 0;
				g_inputTimestamp = 0;
				g_hangarSceneRegionIdx = g_missionRegionCount - 1;
				Time_GetFrameDelta();
				if (g_flightPlayerCount != 1 ||
					g_missionHeader.body.missionType == XWA_MISSION_TYPE_DEATH_STAR ||
					g_missionHeader.body.missionType == XWA_MISSION_TYPE_SKIRMISH) {
					Hangar_ClearSceneObjectCount();
				} else {
					Hangar_SetupReadyScene();
				}
				if (skipHangarReady || g_filmPlaybackMode) {
					/* The mission starts in flight: its objects get their own
					   models, not the hangar's swaps. */
					XwaHangars_LeaveHangar();
					if (g_provingGroundsModeActive) {
						Yard_InitChallengeScene();
					}
				} else {
					if (Hangar_EnterCraft(0xffffu)) {
						g_flightDisplaySurfacesActive = 0;
						Sound_FlushQueuedEffects();
						Sound_StopAllInstances();
						XwaFlightTask_Log("hangar-begin-enter-failed");
						XwaFlightTask_ReturnFromMissionEntryFailure(1);
						return;
					}
					g_xwaHangarReadyLoopRequested = 0;
					XwaFlightTask_EnterHangarReady(XWA_FLIGHT_TASK_HANGAR_CONTINUE_MISSION_START);
					XwaFlightTask_Log("enter-hangar-ready");
					return;
				}
				g_xwaFlightTaskPhase = g_activeFlightPlayerCount > 1 ? XWA_FLIGHT_TASK_PHASE_OPTIONS
																	 : XWA_FLIGHT_TASK_PHASE_MISSION_START;
				continue;
			}

			case XWA_FLIGHT_TASK_PHASE_HANGAR_READY:
				if (XwaFlightTask_HoldLoadingScreen(nowUs)) {
					return;
				}
				XwaFlightTask_RunHangarReadyFrame();
				return;

			case XWA_FLIGHT_TASK_PHASE_OPTIONS: {
				const int status = FlightNet_SyncPlayerOptionsAndTaunts();

				if (status == XWA_NETWORK_PENDING) {
					return;
				}
				if (!status) {
					XwaFlightTask_FailMissionStart();
					return;
				}
				g_xwaFlightTaskPhase = XWA_FLIGHT_TASK_PHASE_MISSION_START;
				continue;
			}

			case XWA_FLIGHT_TASK_PHASE_MISSION_START:
				if (XwaFlightTask_HoldLoadingScreen(nowUs)) {
					return;
				}
				if (g_inputTimestamp == 0) {
					g_inputTimestamp += (int)Time_GetFrameDelta();
					if (g_inputTimestamp == 0) {
						XwaFlightTask_Log("mission-start-wait-frame-delta");
						return;
					}
				}
				/* With several players, the options phase did this. */
				if (g_activeFlightPlayerCount <= 1 && !FlightNet_SyncPlayerOptionsAndTaunts()) {
					XwaFlightTask_FailMissionStart();
					return;
				}
				/* Software rotated-sprite viewport reset omitted with the software renderer path. */
				if (g_useHardware3D) {
					Renderer_FlushTextureCacheAndReturnTrue();
				}
				for (uint32_t objectIdx = 0; objectIdx < g_regionObjectSlotEnd; ++objectIdx) {
					if (g_objectTable[objectIdx].mobj != NULL) {
						g_objectTable[objectIdx].mobj->simStateTimestamp = 0;
					}
				}
				if (g_flightPlayerCount <= 1) {
					FlightSync_ResetWorldMessageBufferCursor();
				} else {
					Flight_AllocWorldStateBuffers();
					FlightSync_ResetWorldMessageBufferCursor();
					Flight_SaveWorldState();
				}
				ForceFeedback_EnableEffects();
				Flight_UpdateFighterWarnings(1);
				g_renderFlags = 31;
				XwaCameraMotion_Update();
				FlightView_RenderStartupFrame();
				XwaFlightTask_Log("startup-frame-rendered");
				NetSession_StubReturnTrue();
				g_xwaFlightTaskPhase = XWA_FLIGHT_TASK_PHASE_START;
				if (FlightNet_WaitForMissionStart() == 1) {
					XwaFlightTask_BeginFrames();
				}
				return;

			case XWA_FLIGHT_TASK_PHASE_START: {
				const int status = XwaFlightNetwork_Start();

				if (status == XWA_NETWORK_PENDING) {
					return;
				}
				if (!status) {
					g_xwaFlightTaskDirectWorldCleanup = 1;
					XwaFlightTask_Log("wait-for-mission-start-failed");
					XwaFlightTask_RequestInstanceCleanup(0);
					continue;
				}
				XwaFlightTask_BeginFrames();
				return;
			}

			case XWA_FLIGHT_TASK_PHASE_FRAME:
				++g_xwaFlightTaskFramesRun;
				if (g_flightPlayerCount == 1) {
					XwaFlightTask_RunSinglePlayerFrame();
					/* Alt+P requested by Flight_UpdateEntity takes ownership only
					 * after the frame's simulation, audio and rendering finish. */
					if (XwaFlightPauseTask_Tick()) {
						g_xwaFlightTaskNextWakeElapsedUs = nowUs + XWA_FLIGHT_FRAME_US;
					}
					return;
				}
				XwaFlightTask_RunMultiplayerFrame();
				return;

			case XWA_FLIGHT_TASK_PHASE_INSTANCE_CLEANUP: {
				int restartMission;
				int directWorldCleanup;

				if (!g_xwaFlightTaskFilmSavePending) {
					g_xwaFlightTaskLoadingHold = 0;
					XwaModernFlightTiming_EndSession();
					directWorldCleanup = g_xwaFlightTaskDirectWorldCleanup;
					g_xwaFlightTaskDirectWorldCleanup = 0;
					restartMission = g_xwaFlightTaskRestartMission;
					if (!directWorldCleanup && g_flightExitRequest == 2) {
						restartMission = !g_provingGroundsModeActive || g_pilotData.meleeMissionIndex == -1;
					}
					if (!directWorldCleanup) {
						ForceFeedback_StopAllEffects();
						ForceFeedback_EnableEffects();
					}
					if (directWorldCleanup || g_flightPlayerCount > 1) {
						Flight_FreeWorldStateBuffers();
						XwaFlightResync_End();
					}
					Sound_StopAllInstances();
					if (!g_filmPlaybackMode && g_filmRecording) {
						Music_PauseIfInitialized();
						Film_FlushWriteBuffer();
						if (g_filmFile != NULL) {
							File_Close(g_filmFile);
							g_filmFile = NULL;
						}
						g_filmRecording = 0;
						g_xwaFlightTaskFilmSavePending = 1;
						g_xwaFlightTaskFilmSaveRestartMission = restartMission;
						g_xwaFlightTaskFilmSaveDirectWorldCleanup = directWorldCleanup;
					}
				} else {
					restartMission = g_xwaFlightTaskFilmSaveRestartMission;
					directWorldCleanup = g_xwaFlightTaskFilmSaveDirectWorldCleanup;
				}
				if (g_xwaFlightTaskFilmSavePending) {
					/* The film name prompt runs over several ticks. The cleanup
					   goes on once it closes. */
					FlightFilm_SaveTempRecordingWithPrompt();
					if (XwaFlightModal_IsActive()) {
						return;
					}
					g_xwaFlightTaskFilmSavePending = 0;
					Music_ResumeIfInitialized();
				}
				if (!g_flightReturnToMissionSetupRequested && !g_filmPlaybackMode) {
					FeDiskIo_CommitFlightResults();
				}
				g_flightDisplaySurfacesActive = 0;
				if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_DEATH_STAR) {
					DeathStar_Shutdown();
				}
				if (g_useHardware3D) {
					/* FlightAlert_DrawBox leaves the scene open for the next flight frame. When the flight ends
					   with a box on screen, no frame closes it. The original has the same problem, but there
					   closing the scene in the next flight only returns an error. */
					RenderScene_End3D();
					if (g_objRenderState != NULL) {
						Memory_FreeTagged("OBJECT3D", g_objRenderState);
						g_objRenderState = NULL;
					}
					GlowMark_ShutdownFrameScalesAndPools();
					RenderBatch_FreeDataPoolsThunk();
				}
				Backdrop_FreeCoordinateBuffers();
				FlightStarfield_Shutdown();
				/* A film plays again from the start when it ends. The film
				   benchmark ends the flight instead. At the end of the file a
				   read fails, which can stop the playback with mode 3. The
				   flight then asks for a restart (exit request 2), so clear it
				   too. */
				if (XwaFilmBenchmark_IsPlaying()) {
					restartMission = 0;
				}
				if ((restartMission || g_filmPlaybackMode == 3 || g_filmPlaybackMode == 2) &&
					!XwaFilmBenchmark_IsPlaying()) {
					int playerCount;

					g_flightDisplaySurfacesActive = 1;
					memset(g_playerAbortFlags, 0, sizeof(g_playerAbortFlags));
					FlightSync_ResetRemotePlayerRenderSmoothing();
					Time_ResetFrameDeltaClocks();
					g_localPlayer = NetSession_FindPlayerSlotByDpid(NetSession_GetLocalDplayId());
					playerCount = NetSession_GetPlayerCount();
					g_activeFlightPlayerCount = playerCount;
					g_flightPlayerCount = playerCount;
					XwaFlightTask_ResetPlayersForMissionRestart(playerCount);
					g_missionTimeLimitActive = 0xffu;
					DebugPrintf("Reloading mission:%s", g_currentMissionFile);
					FlightSurface_Lock();
					Mission_Init(g_currentMissionFile);
					FlightSurface_Unlock();
					if (g_provingGroundsModeActive && g_yardSelectedCraftType) {
						g_missionFlightGroups[g_pilotData.networkPlayers[0].flightGroupId].fg.craftType =
							g_yardSelectedCraftType;
					}
					FlightSurface_Lock();
					Mission_InitFlightRuntimeState();
					FlightSurface_Unlock();
					XwaFlightTask_ResetCockpitLights();
					FlightStarfield_Init();
					Backdrop_BuildCoordinateBuffers();
					Hud_FreeHUDResources();
					Hud_ResetHudRuntimeState();
					Hud_InitHUD();
					Hud_ResetFlightMessagePanes(1);
					if (g_filmPlaybackMode) {
						Music_SetState(MUSIC_STATE_NONE);
						restartMission = 1;
						Film_SeekPastHeaderAndMissionName();
						Film_ReadBytes(&g_pilotData, sizeof(g_pilotData));
						g_filmOverlayActive = 0;
						g_pauseState = 0;
						g_filmPlaybackMode = 1;
					} else {
						int campaignPreservedKillStat;

						memset(g_pilotData.killsFullOnPlayer, 0, sizeof(g_pilotData.killsFullOnPlayer));
						memset(g_pilotData.killsSharedOnPlayer, 0, sizeof(g_pilotData.killsSharedOnPlayer));
						memset(g_pilotData.killsFullOnFlightGroup, 0,
							   sizeof(g_pilotData.killsFullOnFlightGroup));
						memset(g_pilotData.killsSharedOnFlightGroup, 0,
							   sizeof(g_pilotData.killsSharedOnFlightGroup));
						memset(g_pilotData.killsFullFromPlayer, 0, sizeof(g_pilotData.killsFullFromPlayer));
						memset(g_pilotData.killsSharedFromPlayer, 0,
							   sizeof(g_pilotData.killsSharedFromPlayer));
						memset(g_pilotData.killsFullFromFlightGroup, 0,
							   sizeof(g_pilotData.killsFullFromFlightGroup));
						memset(g_pilotData.killsSharedFromFlightGroup, 0,
							   sizeof(g_pilotData.killsSharedFromFlightGroup));
						memset(&g_pilotData.objectStats, 0, sizeof(g_pilotData.objectStats));
						memset(g_pilotData.teamsStatistics, 0, sizeof(g_pilotData.teamsStatistics));
						for (int playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
							g_pilotData.networkPlayers[playerIdx].totalScore = 0;
							g_pilotData.networkPlayers[playerIdx].kills = 0;
							g_pilotData.networkPlayers[playerIdx].killsShared = 0;
							g_pilotData.networkPlayers[playerIdx].m38 = 0;
							g_pilotData.networkPlayers[playerIdx].killsAssist = 0;
							g_pilotData.networkPlayers[playerIdx].totalLosses = 0;
							g_pilotData.networkPlayers[playerIdx].m60 = 0;
						}
						if (g_pilotData.campaignMode) {
							campaignPreservedKillStat =
								g_pilotData.factionStatistics[1]
									.stats
									.killsPerCraftPerMT[1][12 * g_pilotData.missionDescriptionIds[4] + 29];
							memcpy(&g_pilotData, &g_pilotDataSnapshot, sizeof(g_pilotData));
							g_pilotData.factionStatistics[1]
								.stats.killsPerCraftPerMT[1][12 * g_pilotData.missionDescriptionIds[4] + 29] =
								campaignPreservedKillStat;
						}
					}
				}
				if (restartMission) {
					g_xwaFlightTaskRestartMission = 0;
					g_xwaFlightTaskPhase = XWA_FLIGHT_TASK_PHASE_MISSION_INSTANCE_INIT;
					continue;
				}
				g_xwaFlightTaskPhase = XWA_FLIGHT_TASK_PHASE_FINAL_CLEANUP;
				continue;
			}

			case XWA_FLIGHT_TASK_PHASE_FINAL_CLEANUP:
				if (g_filmPlaybackMode && g_filmFile != NULL) {
					File_Close(g_filmFile);
					g_filmFile = NULL;
				}
				g_flightDebugPrintFn("");
				FeDiskIo_FreeModelResources();
				Hud_FreeHUDResources();
				Console_FreeMacros();
				Hud_ResetHudRuntimeState();
				Pilot_Save(0);
				ForceFeedback_ShutdownDevice();
				XwaFlightTask_MarkComplete();
				return;

			case XWA_FLIGHT_TASK_PHASE_DONE:
			case XWA_FLIGHT_TASK_PHASE_INACTIVE:
			default:
				XwaFlightTask_MarkComplete();
				return;
		}
	}
}

int XwaFlightTask_Shutdown(void) {
	int frontendModalActive;

	XwaFlightPauseTask_Shutdown();
	XwaModernFlightTiming_EndSession();
	if (!g_xwaFlightTaskActive && !g_xwaFlightTaskComplete) {
		return g_xwaFlightTaskResult;
	}
	if (XwaFlightTask_IsWaitingForPlayers()) {
		/* Only the network is ready at this point. */
		NetSession_Shutdown();
		g_xwaFlightTaskActive = 0;
		return 0;
	}

	/* The original in-flight modals block until they close, but the port runs
	 * them over several ticks, so quitting the game can end the session while
	 * one is open. XwaFlightTask_FreeSurfaces then closes it, and closing it
	 * reads the keyboard. In that case keep DirectInput until the surfaces are
	 * freed. */
	frontendModalActive = XwaFlightModal_IsActive();
	g_sw3dSkipOddScanlines = 0;
	Sound_Shutdown_Sound_Engine();
	if (g_flightConfDirectInput && !frontendModalActive) {
		DInput_Shutdown();
	}
	NetSession_Shutdown();
	if (g_useHardware3D) {
		D3DInfo_ReleaseAll();
		std3D_Close(0);
		std3D_Shutdown();
	}
	/* A session that ends during loading (a fatal asset error) still lends
	 * the flight surfaces to the frontend; take them back before releasing
	 * them, or the frontend releases them again at shutdown. */
	if (XwaFlightTask_AreFrontendSurfacesAttached()) {
		FlightLoading_DetachFrontendSurfaces();
	}
	XwaFlightTask_FreeSurfaces();
	if (g_flightConfDirectInput && frontendModalActive) {
		DInput_Shutdown();
	}

	g_useHardware3D = 0;
	g_flightRenderToFrontend = 1;
	if (g_xwaFlightTaskFilmPathWasSet) {
		g_xwaFlightTaskResult = 0;
	} else if (XwaFlightData_IsDifferent()) {
		/* There was no flight, so there is no debriefing. The frontend closes
		 * the connection and shows the reason. */
		g_xwaFlightTaskResult = 0;
	} else if (g_flightReturnToFrontendRequested) {
		DebugPrintf("Exiting Flight_Main:");
		DebugPrintf("Exiting Flight_Main:");
		g_xwaFlightTaskResult = 2;
	} else if (g_flightReturnToMissionSetupRequested) {
		DebugPrintf("Exiting Flight_Main:");
		DebugPrintf("Exiting Flight_Main:");
		g_xwaFlightTaskResult = 3;
	} else if (g_provingGroundsModeActive && g_pilotData.missionDirectoryId == 1 &&
			   g_pilotData.missionDescriptionIds[1] == 66) {
		DebugPrintf("Exiting Flight_Main:");
		DebugPrintf("Exiting Flight_Main:");
		g_xwaFlightTaskResult = 0;
	} else {
		DebugPrintf("Exiting Flight_Main:");
		DebugPrintf("Exiting Flight_Main:");
		g_xwaFlightTaskResult = 1;
	}

	if (g_filmFile != 0) {
		File_Close(g_filmFile);
		g_filmFile = 0;
	}
	g_xwaFlightTaskActive = 0;
	g_xwaFlightTaskComplete = 0;
	return g_xwaFlightTaskResult;
}

int XwaFlightTask_IsActive(void) { return g_xwaFlightTaskActive != 0; }

int XwaFlightTask_IsComplete(void) { return g_xwaFlightTaskComplete != 0; }

int XwaFlightTask_IsHoldingLoadingScreen(void) {
	return XwaFlightTask_IsWaitingForPlayers() ||
		   (g_xwaFlightTaskActive && !g_xwaFlightTaskComplete && g_xwaFlightTaskLoadingHold);
}

void XwaFlightTask_RequestHangarReadyLoop(void) { g_xwaHangarReadyLoopRequested = 1; }

/* Port task-shell glue (no original counterpart): the tick shell queries
 * whether the in-flight frontend overlay surfaces are currently attached. */
int XwaFlightTask_AreFrontendSurfacesAttached(void) {
	return g_flightOverlayBackBufferSurface != 0 || g_flightOverlayOffscreenSurface != 0;
}

int XwaFlightTask_GetResult(void) { return g_xwaFlightTaskResult; }

void XwaFlightTask_Tick(void) { XwaFlightTask_TickPhases(0); }

int XwaFlightTask_RunFrameNow(void) {
	const uint32_t framesBefore = g_xwaFlightTaskFramesRun;

	if (!g_xwaFlightTaskActive || g_xwaFlightTaskComplete ||
		g_xwaFlightTaskPhase != XWA_FLIGHT_TASK_PHASE_FRAME || g_flightPlayerCount != 1 ||
		g_filmPlaybackMode != 2 || g_flightMissionEndPending || XwaFlightPauseTask_IsActive() ||
		XwaFlightModal_IsActive()) {
		return 0;
	}
	XwaFlightTask_TickPhases(1);
	return g_xwaFlightTaskFramesRun != framesBefore;
}

void XwaFlightTask_EndFilmFastForward(void) {
	g_inputTimestamp = g_filmStepInputTimestamp;
	g_gameTime = g_filmStepInputTimestamp;
	g_serverTickTime = g_filmStepInputTimestamp;
	g_xwaFlightTaskLastStepTargetTimestamp = g_filmStepInputTimestamp;
	g_filmPlaybackStepCatchupTicks = 0;
	(void)Time_GetFrameDelta();
	g_xwaFlightTaskNextWakeElapsedUs = XwaTime_GetElapsedUs() + XWA_FLIGHT_FRAME_US;
}

uint64_t XwaFlightTask_NextWakeDelayUs(void) {
	const uint64_t nowUs = XwaTime_GetElapsedUs();
	return g_xwaFlightTaskNextWakeElapsedUs > nowUs ? g_xwaFlightTaskNextWakeElapsedUs - nowUs : 0;
}

void XwaFlightTask_DelayNextFrame(uint64_t delayUs) {
	const uint64_t wakeUs = XwaTime_GetElapsedUs() + delayUs;

	if (g_xwaFlightTaskNextWakeElapsedUs < wakeUs) {
		g_xwaFlightTaskNextWakeElapsedUs = wakeUs;
	}
}

uint32_t XwaFlightTask_FramesRun(void) { return g_xwaFlightTaskFramesRun; }

int XwaFlightTask_KeepsPicture(void) { return g_xwaFlightTaskKeepsPicture; }
