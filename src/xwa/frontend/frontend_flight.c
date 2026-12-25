#include "xwa/frontend/frontend_flight.h"

#include "xwa/assets/file_io.h"
#include "xwa/assets/ui_string.h"
#include "xwa/audio/music.h"
#include "xwa/config/game_config.h"
#include "xwa/config/pilot.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/net_session.h"
#include "xwa/frontend/concourse.h"
#include "xwa/frontend/film_room.h"
#include "xwa/frontend/flight_loading.h"
#include "xwa/frontend/frontend_color.h"
#include "xwa/frontend/frontend_cursor.h"
#include "xwa/frontend/frontend_dialog.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_file_stream.h"
#include "xwa/frontend/frontend_image.h"
#include "xwa/frontend/frontend_mission_session.h"
#include "xwa/frontend/frontend_net.h"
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
#include "xwa/frontend/net_transport.h"
#include "xwa/util/debug.h"
#include "xwa/util/memory.h"
#include "xwa/xwa_options.h"
#ifdef XWA_MODERN
#include "xwa_runtime/runtime/frontend_launch.h"
#endif

#include <stdio.h>
#include <string.h>

enum {
	FRONTEND_FLIGHT_STREAM_SLOT = 1,
	FRONTEND_FLIGHT_STREAM_TOTAL_BYTES = 1024000,
	FRONTEND_FLIGHT_STREAM_INITIAL_FILL = 512000,
};

// GLOBAL: XWA 0x783ED8
char cmdLine[256];
// GLOBAL: XWA 0x9EAB20
char g_filmFilePath[256];
// GLOBAL: XWA 0xABD7E0
PilotData g_pilotDataSnapshot;

#ifndef XWA_MODERN
typedef struct FrontendFlightMemoryStatus {
	uint32_t dwLength;
	uint32_t dwMemoryLoad;
	uint32_t dwTotalPhys;
	uint32_t dwAvailPhys;
	uint32_t dwTotalPageFile;
	uint32_t dwAvailPageFile;
	uint32_t dwTotalVirtual;
	uint32_t dwAvailVirtual;
} FrontendFlightMemoryStatus;

__declspec(dllimport) void __stdcall GlobalMemoryStatus(FrontendFlightMemoryStatus* status);

extern int g_currentCdDisk;
int Flight_Main(char* missionCmdLine, char* filmFilePath);
#endif

// FUNCTION: XWA 0x5710F0
int FrontendFlight_LaunchSession(int frameCounter) {
#ifdef XWA_MODERN
	return XwaFrontendLaunch_Request(frameCounter);
#else
	char missionPath[128];
	FrontendFlightMemoryStatus memoryStatus;
	unsigned int totalMemory;
	unsigned int missionListIndex;
	int savedValue;
	int result;

	result = 0;
	if (!frameCounter) {
		Config_Write();
		Pilot_Save(0);
		while (1) {
			FrontendCursor_Show();
			result = 0;
			if (File_CheckGameCdPresent(0)) {
				g_currentCdDisk = 0;
				result = 1;
			} else if (File_CheckGameCdPresent(1)) {
				result = 1;
				g_currentCdDisk = 1;
			}
			if (result) {
				break;
			}
			if (!FrontendDialog_ShowConfirmDialog(FrontendString_Get(STR_FAILED_TO_DETECT_CD1),
												  FrontendString_Get(STR_FAILED_TO_DETECT_CD2),
												  FrontendString_Get(STR_FAILED_TO_DETECT_CD3),
												  FrontendString_Get(STR_OKAY),
												  FrontendString_Get(STR_CANCEL))) {
				FrontendCursor_Show();
				FrontendScreen_SetCallbacks(Concourse_Update, Concourse_Exit);
				return 0;
			}
		}

		FrontendCursor_Hide();
		Frontend_MarkHostCdAvailable();
		if (!g_hostCdAvailable && g_frontendMissionSessionMode != FRONTEND_MISSION_SESSION_NET_CLIENT) {
			FrontendCursor_Show();
			FrontendDialog_ShowConfirmDialog(FrontendString_Get(STR_YOU_SWITCHED_CD1),
											 FrontendString_Get(STR_YOU_SWITCHED_CD2),
											 FrontendString_Get(STR_YOU_SWITCHED_CD3), NULL, NULL);
			if (g_frontendMissionSessionMode != FRONTEND_MISSION_SESSION_SINGLEPLAYER) {
				g_frontendNetPacketScratch.packetType = 0x46;
				Net_SendPacketAndFlush(0, &g_frontendNetPacketScratch, 4);
				Net_ShutdownDirectPlaySession();
			}
			g_frontendMissionSessionMode = FRONTEND_MISSION_SESSION_NONE;
			FrontendScreen_SetCallbacks(Concourse_Update, Concourse_Exit);
			return 0;
		}

		DebugPrintf();
		FrontendWaveStream_Shutdown();
		memset(&memoryStatus, 0, sizeof(memoryStatus));
		memoryStatus.dwLength = sizeof(memoryStatus);
		GlobalMemoryStatus(&memoryStatus);
		totalMemory = memoryStatus.dwTotalPhys;
		if (totalMemory <= 0x2000000) {
			FrontImage_UnloadResourceList("frontres\\combat\\combat.lst");
			FrontImage_UnloadResourceList("frontres\\datapad\\top.lst");
			FrontImage_UnloadResourceList("frontres\\datapad\\awards.lst");
			FrontImage_UnloadResourceList("frontres\\icons\\icons.lst");
			FrontImage_UnloadResourceList("frontres\\skirmish\\skirmish.lst");
			FrontImage_UnloadResourceList("frontres\\family\\family.lst");
			FrontImage_UnloadResourceList("frontres\\cutscene\\cutscene.lst");
		}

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
		FrontendDisplay_SelectDriver(g_gameConfig.threedDevice[Net_GetPlayerCount() > 1]);
		FrontendDisplay_SelectActiveDirectDrawDevice();
		FrontendDisplay_SetWndProcMode(1);

		MissionSetup_LoadMissionList((MissionDirectoryId)g_pilotData.missionDirectoryId);
		memcpy(&g_pilotDataSnapshot, &g_pilotData, sizeof(g_pilotDataSnapshot));
		if (g_missionList) {
			for (missionListIndex = 0; missionListIndex < (unsigned int)g_missionCount; ++missionListIndex) {
				if (g_missionList[missionListIndex].missionIdx ==
					g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId]) {
					break;
				}
			}

			sprintf(missionPath, "%s\\%s", g_campaignDirNames[g_pilotData.missionDirectoryId],
					g_missionList[missionListIndex].fileName);
			if (g_optNoFullscreen) {
				sprintf(cmdLine, "~%s\\%s~ ~%s~ ~%s~ %u ~%s~ 0 %u nopageflip nofullscreen",
						g_campaignDirNames[g_pilotData.missionDirectoryId],
						g_missionList[missionListIndex].fileName,
						g_pilotData.networkPlayers[g_localPilotNetworkPlayerIndex].formalName,
						g_pilotData.name, isHost, g_pilotData.multiplayerGameName,
						g_frontendLaunchHumanPlayerCount);
			} else {
				sprintf(cmdLine, "~%s\\%s~ ~%s~ ~%s~ %u ~%s~ 0 %u pageflip fullscreen",
						g_campaignDirNames[g_pilotData.missionDirectoryId],
						g_missionList[missionListIndex].fileName,
						g_pilotData.networkPlayers[g_localPilotNetworkPlayerIndex].formalName,
						g_pilotData.name, isHost, g_pilotData.multiplayerGameName,
						g_frontendLaunchHumanPlayerCount);
			}
			Mem_Free(g_missionList);
			g_missionList = 0;
			if (g_filmFilePath[0]) {
				memcpy(&g_pilotDataSnapshot, &g_pilotData, sizeof(g_pilotDataSnapshot));
			}
			result = Flight_Main(cmdLine, g_filmFilePath);
			if (g_filmFilePath[0]) {
				memcpy(&g_pilotData, &g_pilotDataSnapshot, sizeof(g_pilotData));
			}
		}

		if (g_frontState.frontendDisplayLifecycleScratch) {
			Mem_Free(g_frontState.frontendDisplayLifecycleScratch);
			g_frontState.frontendDisplayLifecycleScratch = 0;
		}
		g_frontState.frontendDisplayLifecycleScratch = Mem_Alloc(307200 * (g_frontState.displayBpp >> 2));
		FrontendDisplay_SelectPrimaryDirectDrawDevice();
		FrontendDisplay_ReinitSurfaces();
		FrontendDisplay_SetWndProcMode(0);
		FrontendFileStream_InitSlotBuffer(FRONTEND_FLIGHT_STREAM_SLOT, FRONTEND_FLIGHT_STREAM_TOTAL_BYTES,
										  FRONTEND_FLIGHT_STREAM_INITIAL_FILL);
		FrontendSound_RecreateAfterFlight(g_frontState.hWnd);
		FrontendSound_LoadList("sfx\\sfx.lst");
		if (g_frontendMissionSessionMode != FRONTEND_MISSION_SESSION_SINGLEPLAYER) {
			DebugPrintf();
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
		if (totalMemory <= 0x2000000) {
			FrontImage_LoadResourceList("frontres\\combat\\combat.lst");
			FrontImage_LoadResourceList("frontres\\datapad\\top.lst");
			FrontImage_LoadResourceList("frontres\\datapad\\awards.lst");
			FrontImage_LoadResourceList("frontres\\icons\\icons.lst");
			FrontImage_LoadResourceList("frontres\\skirmish\\skirmish.lst");
			FrontImage_LoadResourceList("frontres\\family\\family.lst");
			FrontImage_LoadResourceList("frontres\\cutscene\\cutscene.lst");
		}

		FrontImage_RebuildPaletteCache();
		FrontendColor_Init();
		FrontendText_SetGlyphGradientBg(g_colorNearBlack);
		FrontendCursor_LoadResources();
		FrontImage_InitAtlasSprites();
	}

	if (!result) {
		FrontendCursor_Show();
		Net_ShutdownDirectPlaySession();
		if (g_filmFilePath[0]) {
			g_filmFilePath[0] = '\0';
			g_skipFrontendEntryMovie = 1;
			FrontendScreen_SetCallbacks(FilmRoom_Update, FilmRoom_Exit);
		} else {
			FrontendScreen_SetCallbacks(Concourse_Update, Concourse_Exit);
		}
		FrontendCursor_Show();
		return 0;
	}

	if (result == 2) {
		if (g_pilotData.campaignMode) {
			MissionDebrief_Prepare();
			if (g_missionOutcome != 1) {
				savedValue = g_pilotData.factionStatistics[1]
								 .stats.killsPerCraftPerMT[1][12 * g_currentMissionId + 29];
				memcpy(&g_pilotData, &g_pilotDataSnapshot, sizeof(g_pilotData));
				g_pilotData.factionStatistics[1].stats.killsPerCraftPerMT[1][12 * g_currentMissionId + 29] =
					savedValue;
			}
		}
		FrontendScreen_SetCallbacks(Concourse_Update, Concourse_Exit);
		return 1;
	}

	if (result == 3) {
		if (g_pilotData.missionDirectoryId == MISSION_DIRECTORY_TOUR) {
			if (g_frontendMissionLoaded) {
				if ((unsigned int)g_currentMissionId < 7u) {
					musicState = MUSIC_STATE_FRONTEND_1210;
				} else {
					musicState =
						g_pilotData.campaignMode ? MUSIC_STATE_FRONTEND_1230 : MUSIC_STATE_FRONTEND_1240;
				}
			} else {
				musicState = MUSIC_STATE_FRONTEND_1240;
			}
			if (g_frontendQuickStartLaunchFlag) {
				g_skipFrontendEntryMovie = 1;
				g_frontendQuickStartLaunchFlag = 0;
				FrontendScreen_SetCallbacks(MissionSetup_Update, MissionSetup_Exit);
			} else {
				FrontendScreen_SetCallbacks(MissionBriefing_Update, MissionBriefing_Exit);
			}
		} else if (g_pilotData.missionDirectoryId == MISSION_DIRECTORY_MELEE &&
				   g_pilotData.missionDescriptionIds[MISSION_DIRECTORY_MELEE] == 66) {
			FrontendScreen_SetCallbacks(Concourse_Update, Concourse_Exit);
			musicState = MUSIC_STATE_FRONTEND_1200;
		} else {
			if (g_pilotData.missionDirectoryId == MISSION_DIRECTORY_MELEE) {
				g_skipFrontendEntryMovie = 1;
			} else {
				g_skipFrontendEntryMovie = 1;
				g_frontendQuickStartLaunchFlag = 0;
			}
			FrontendScreen_SetCallbacks(MissionSetup_Update, MissionSetup_Exit);
			if (g_frontendMissionLoaded) {
				musicState = (unsigned int)g_currentMissionId < 7u ? MUSIC_STATE_FRONTEND_1210
																   : MUSIC_STATE_FRONTEND_1240;
			} else {
				musicState = MUSIC_STATE_FRONTEND_1240;
			}
		}

		if (g_gameConfig.datapadMusicEnabled) {
			Music_SetState(musicState);
		} else {
			Music_Stop();
		}
		FrontendCursor_Show();
		return 0;
	}

	FrontendScreen_SetCallbacks(MissionDebrief_Update, MissionDebrief_Exit);
	return 0;
#endif
}
