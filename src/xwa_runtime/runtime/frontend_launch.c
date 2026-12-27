#include "xwa_runtime/runtime/frontend_launch.h"

#include "aeron/log.h"
#include "xwa/assets/ui_string.h"
#include "xwa/audio/music.h"
#include "xwa/config/game_config.h"
#include "xwa/config/pilot.h"
#include "xwa/flight/flight.h"
#include "xwa/frontend/concourse.h"
#include "xwa/frontend/film_room.h"
#include "xwa/frontend/flight_loading.h"
#include "xwa/frontend/frontend_color.h"
#include "xwa/frontend/frontend_cursor.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_file_stream.h"
#include "xwa/frontend/frontend_flight.h"
#include "xwa/frontend/frontend_image.h"
#include "xwa/frontend/frontend_mission_session.h"
#include "xwa/frontend/frontend_resources.h"
#include "xwa/frontend/frontend_screen.h"
#include "xwa/frontend/frontend_sound.h"
#include "xwa/frontend/frontend_state.h"
#include "xwa/frontend/frontend_string.h"
#include "xwa/frontend/frontend_text.h"
#include "xwa/frontend/frontend_wave_stream.h"
#include "xwa/frontend/mission_briefing.h"
#include "xwa/frontend/mission_debrief.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/net/frontend_net.h"
#include "xwa/net/net.h"
#include "xwa/util/debug.h"
#include "xwa/util/memory.h"
#include "xwa/xwa_options.h"
#include "xwa_runtime/frontend/family_missions.h"
#include "xwa_runtime/net/flight_data.h"
#include "xwa_runtime/net/network_session.h"
#include "xwa_runtime/runtime/film_benchmark.h"
#include "xwa_runtime/runtime/flight_task.h"

#include <stdio.h>
#include <string.h>

enum {
	FRONTEND_FLIGHT_STREAM_SLOT = 1,
	FRONTEND_FLIGHT_STREAM_TOTAL_BYTES = 1024000,
	FRONTEND_FLIGHT_STREAM_INITIAL_FILL = 512000,
};

extern PilotData g_pilotDataSnapshot;

static int g_xwaFrontendLaunchPending;

static const char* XwaFrontendLaunch_GetLocalNetworkPilotName(void) {
	if (g_localPilotNetworkPlayerIndex < 0 || g_localPilotNetworkPlayerIndex >= 8) {
		return "";
	}

	return g_pilotData.networkPlayers[g_localPilotNetworkPlayerIndex].formalName;
}

static void XwaFrontendLaunch_SetMusicAndShowCursor(int state) {
	musicState = state;
	if (g_gameConfig.datapadMusicEnabled) {
		Music_SetState(state);
	} else {
		Music_Stop();
	}

	FrontendCursor_Show();
}

static void XwaFrontendLaunch_SetPostFlightCallbacks(FrontendScreenUpdateFn updateFn,
													 FrontendScreenExitFn exitFn) {
	FrontendScreen_SetCallbacks(updateFn, exitFn);
	/* XwaFrontendLaunch_Complete runs from XwaPort, outside
	   XwaModalScreen_RunTopScreen. The original SetCallbacks dirty bit is only
	   meaningful while replacing the current callback from inside that frame. */
	g_frontState.screenCallbacksDirty = 0;
	g_frontState.frameCounter = 0;
}

int XwaFrontendLaunch_Request(int frameCounter) {
	if (!frameCounter) {
		g_xwaFrontendLaunchPending = 1;
	}

	return 0;
}

int XwaFrontendLaunch_IsPending(void) { return g_xwaFrontendLaunchPending; }

int XwaFrontendLaunch_Begin(void) {
	int playerCount;
	unsigned int missionListIndex;
	const char* missionFileName;
	const char* pageFlipString;
	const char* fullscreenString;

	if (!g_xwaFrontendLaunchPending) {
		return 0;
	}
	g_xwaFrontendLaunchPending = 0;
	XwaNetworkSession_BeginFlight();

	Config_Write();
	Pilot_Save(0);

	/* Port: original CD-drive probing/retry dialogs are replaced by the staged VFS asset root. */
	FrontendCursor_Hide();
	Frontend_MarkHostCdAvailable();

	DebugPrintf(0);
	FrontendWaveStream_Shutdown();
	/* The original also unloads seven resource lists here when the computer has 32 MB of memory or less. */

	FrontImage_FreeAtlasResources();
	FrontendCursor_FreeResources();
	if (g_frontState.frontendDisplayLifecycleScratch) {
		Mem_Free(g_frontState.frontendDisplayLifecycleScratch);
		g_frontState.frontendDisplayLifecycleScratch = 0;
	}
	if (g_frontState.offscreenBackupBuffer) {
		Mem_Free(g_frontState.offscreenBackupBuffer);
		g_frontState.offscreenBackupBuffer = 0;
	}

	FrontendFileStream_FreeSlot(FRONTEND_FLIGHT_STREAM_SLOT);
	FrontendDisplay_FlipDirectDrawToGDISurface();
	FrontendDisplay_ReleaseSurfacesForFlight();
	FrontendSound_UnloadList("sfx\\sfx.lst");
	FrontendSound_ReleaseForFlight();
	playerCount = Net_GetPlayerCount();
	FrontendDisplay_SelectDriver(g_gameConfig.threedDevice[playerCount > 1]);
	FrontendDisplay_SelectActiveDirectDrawDevice();
	FrontendDisplay_SetWndProcMode(1);

	MissionSetup_LoadMissionList((MissionDirectoryId)g_pilotData.missionDirectoryId);
	memcpy(&g_pilotDataSnapshot, &g_pilotData, sizeof(g_pilotDataSnapshot));
	if (!g_missionList) {
		XwaFrontendLaunch_Complete(0);
		return 0;
	}

	missionListIndex = 0;
	if (g_missionCount) {
		while (missionListIndex < (unsigned int)g_missionCount &&
			   g_missionList[missionListIndex].missionIdx !=
				   g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId]) {
			++missionListIndex;
		}
	}

	/* The original game doesn't check that the search found the mission, and
	   reads past the end of the list. A film has its own mission name, so it can
	   still play. */
	missionFileName = "";
	if (missionListIndex < (unsigned int)g_missionCount) {
		missionFileName = g_missionList[missionListIndex].fileName;
	} else if (!g_filmFilePath[0]) {
		Aeron_LogError("xwa.frontend", "Cannot launch: mission id %d not found in directory %d",
					   g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId],
					   g_pilotData.missionDirectoryId);
		Mem_Free(g_missionList);
		g_missionList = 0;
		XwaFrontendLaunch_Complete(0);
		return 0;
	}

	pageFlipString = g_optNoFullscreen ? "nopageflip" : "pageflip";
	fullscreenString = g_optNoFullscreen ? "nofullscreen" : "fullscreen";
	sprintf(cmdLine, "~%s\\%s~ ~%s~ ~%s~ %u ~%s~ 0 %u %s %s",
			g_campaignDirNames[g_pilotData.missionDirectoryId], missionFileName,
			XwaFrontendLaunch_GetLocalNetworkPilotName(), g_pilotData.name,
			(unsigned int)g_missionSetupIsHost, g_pilotData.multiplayerGameName,
			(unsigned int)g_frontendLaunchHumanPlayerCount, pageFlipString, fullscreenString);

	Mem_Free(g_missionList);
	g_missionList = 0;
	if (g_filmFilePath[0]) {
		memcpy(&g_pilotDataSnapshot, &g_pilotData, sizeof(g_pilotDataSnapshot));
	}

	if (!XwaFlightTask_Init(cmdLine, g_filmFilePath)) {
		if (g_filmFilePath[0]) {
			memcpy(&g_pilotData, &g_pilotDataSnapshot, sizeof(g_pilotData));
		}
		XwaFrontendLaunch_Complete(0);
		return 0;
	}

	return 1;
}

void XwaFrontendLaunch_Complete(int flightResult) {
	XwaFilmBenchmark_FlightEnded();
	if (g_filmFilePath[0]) {
		memcpy(&g_pilotData, &g_pilotDataSnapshot, sizeof(g_pilotData));
	}

	if (g_frontState.frontendDisplayLifecycleScratch) {
		Mem_Free(g_frontState.frontendDisplayLifecycleScratch);
		g_frontState.frontendDisplayLifecycleScratch = 0;
	}
	g_frontState.frontendDisplayLifecycleScratch =
		Mem_Alloc((size_t)307200 * (size_t)(g_frontState.displayBpp >> 2));
	FrontendDisplay_SelectPrimaryDirectDrawDevice();
	FrontendDisplay_ReinitSurfaces();
	XwaNetworkSession_EndFlight();
	FrontendDisplay_SetWndProcMode(0);
	FrontendFileStream_InitSlotBuffer(FRONTEND_FLIGHT_STREAM_SLOT, FRONTEND_FLIGHT_STREAM_TOTAL_BYTES,
									  FRONTEND_FLIGHT_STREAM_INITIAL_FILL);
	FrontendSound_RecreateAfterFlight(0);
	FrontendSound_LoadList("sfx\\sfx.lst");
	if (g_frontendMissionSessionMode != FRONTEND_MISSION_SESSION_SINGLEPLAYER) {
		DebugPrintf(0);
	}

	if (!g_gameConfig.use3dHardware[0]) {
		g_gameConfig.screenRes[0] = 0;
	}
	if (!g_gameConfig.use3dHardware[1]) {
		g_gameConfig.screenRes[1] = 0;
	}

	Music_Stop();
	Music_SetVolume(127 * g_gameConfig.datapadMusicVolume / 10);
	Config_Write();
	strcpy(g_pilotData.pilotRatingName,
		   FrontendString_Get((UIString)(g_pilotData.pilotRating + STR_TARGET_DRONE)));
	Pilot_Save(0);

	FrontImage_RebuildPaletteCache();
	FrontendColor_Init();
	FrontendText_SetGlyphGradientBg(g_colorNearBlack);
	FrontendCursor_LoadResources();
	FrontImage_InitAtlasSprites();

	if (!flightResult) {
		FrontendCursor_Show();
		Net_ShutdownDirectPlaySession();
		if (g_filmFilePath[0]) {
			g_filmFilePath[0] = '\0';
			g_skipFrontendEntryMovie = 1;
			XwaFrontendLaunch_SetPostFlightCallbacks(FilmRoom_Update, FilmRoom_Exit);
		} else {
			XwaFrontendLaunch_SetPostFlightCallbacks(Concourse_Update, Concourse_Exit);
			XwaFlightData_ShowDifference();
		}
		FrontendCursor_Show();
		return;
	}

	if (flightResult == 2) {
		if (g_pilotData.campaignMode) {
			int savedValue;

			MissionDebrief_Prepare();
			if (g_missionOutcome != 1) {
				savedValue = g_pilotData.factionStatistics[1]
								 .stats.killsPerCraftPerMT[1][12 * g_currentMissionId + 29];
				memcpy(&g_pilotData, &g_pilotDataSnapshot, sizeof(g_pilotData));
				g_pilotData.factionStatistics[1].stats.killsPerCraftPerMT[1][12 * g_currentMissionId + 29] =
					savedValue;
			}
		}

		XwaFrontendLaunch_SetPostFlightCallbacks(Concourse_Update, Concourse_Exit);
		return;
	}

	if (flightResult != 3) {
		XwaFrontendLaunch_SetPostFlightCallbacks(MissionDebrief_Update, MissionDebrief_Exit);
		return;
	}

	if (g_pilotData.missionDirectoryId == MISSION_DIRECTORY_TOUR) {
		int state;

		if (XwaFamilyMissions_MissionLoaded()) {
			if ((unsigned int)g_currentMissionId >= 7u) {
				state = g_pilotData.campaignMode ? MUSIC_STATE_FRONTEND_1230 : MUSIC_STATE_FRONTEND_1240;
			} else {
				state = MUSIC_STATE_FRONTEND_1210;
			}
		} else {
			state = MUSIC_STATE_FRONTEND_1240;
		}

		if (g_frontendQuickStartLaunchFlag) {
			g_skipFrontendEntryMovie = 1;
			g_frontendQuickStartLaunchFlag = 0;
			XwaFrontendLaunch_SetPostFlightCallbacks(MissionSetup_Update, MissionSetup_Exit);
		} else {
			XwaFrontendLaunch_SetPostFlightCallbacks(MissionBriefing_Update, MissionBriefing_Exit);
		}
		XwaFrontendLaunch_SetMusicAndShowCursor(state);
		return;
	}

	if (g_pilotData.missionDirectoryId == MISSION_DIRECTORY_MELEE &&
		g_pilotData.missionDescriptionIds[MISSION_DIRECTORY_MELEE] == 66) {
		XwaFrontendLaunch_SetPostFlightCallbacks(Concourse_Update, Concourse_Exit);
		XwaFrontendLaunch_SetMusicAndShowCursor(MUSIC_STATE_FRONTEND_1200);
		return;
	}

	g_skipFrontendEntryMovie = 1;
	if (g_pilotData.missionDirectoryId != MISSION_DIRECTORY_MELEE) {
		g_frontendQuickStartLaunchFlag = 0;
	}

	XwaFrontendLaunch_SetPostFlightCallbacks(MissionSetup_Update, MissionSetup_Exit);
	if (XwaFamilyMissions_MissionLoaded()) {
		XwaFrontendLaunch_SetMusicAndShowCursor(
			(unsigned int)g_currentMissionId < 7u ? MUSIC_STATE_FRONTEND_1210 : MUSIC_STATE_FRONTEND_1240);
	} else {
		XwaFrontendLaunch_SetMusicAndShowCursor(MUSIC_STATE_FRONTEND_1240);
	}
}
