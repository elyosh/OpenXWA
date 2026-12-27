// FLAGS: XWA /O2 /G6
#include "xwa/net/frontend_net.h"

#include "xwa/assets/ship_list.h"
#include "xwa/assets/ui_string.h"
#include "xwa/config/game_config.h"
#include "xwa/frontend/briefing_script.h"
#include "xwa/frontend/combat_sim_menu.h"
#include "xwa/frontend/concourse.h"
#include "xwa/frontend/family_transport_room.h"
#include "xwa/frontend/frontend_button.h"
#include "xwa/frontend/frontend_color.h"
#include "xwa/frontend/frontend_cursor.h"
#include "xwa/frontend/frontend_dialog.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_draw.h"
#include "xwa/frontend/frontend_escape.h"
#include "xwa/frontend/frontend_image.h"
#include "xwa/frontend/frontend_input.h"
#include "xwa/frontend/frontend_mission_list.h"
#include "xwa/frontend/frontend_mission_session.h"
#include "xwa/frontend/frontend_resources.h"
#include "xwa/frontend/frontend_scratch.h"
#include "xwa/frontend/frontend_screen.h"
#include "xwa/frontend/frontend_scrollbar.h"
#include "xwa/frontend/frontend_sound.h"
#include "xwa/frontend/frontend_string.h"
#include "xwa/frontend/frontend_text.h"
#include "xwa/frontend/mission_briefing.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/net/net.h"
#include "xwa/net/net_packets.h"
#include "xwa/util/debug.h"
#include "xwa/util/memory.h"
#include "xwa/util/string.h"
#include "xwa/util/time.h"
#include "xwa_runtime/net/network_browser.h"
#include "xwa/frontend/frontend_state.h"
#include "xwa_runtime/net/network_packets.h"
#include "xwa_runtime/net/network_session.h"
#include "xwa_runtime/net/network_task.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The screen to open when the side bars have closed. */
typedef enum FrontendNetJoinTransition {
	FRONTEND_NET_JOIN_TRANSITION_NONE = 0,
	FRONTEND_NET_JOIN_TRANSITION_CONCOURSE = 1,
	FRONTEND_NET_JOIN_TRANSITION_ACCESS = 2,
	FRONTEND_NET_JOIN_TRANSITION_MULTIPLAYER_SETUP = 3,
} FrontendNetJoinTransition;

typedef enum AccessAllianceTransition {
	ACCESS_ALLIANCE_TRANSITION_NONE = 0,
	ACCESS_ALLIANCE_TRANSITION_JOIN_GAME = 1,
	ACCESS_ALLIANCE_TRANSITION_MULTIPLAYER_SETUP = 2,
	ACCESS_ALLIANCE_TRANSITION_MISSION_SETUP = 3,
} AccessAllianceTransition;

// GLOBAL: XWA 0x604EA0
static int g_frontendNetSelectedSessionIdx = -1;
// GLOBAL: XWA 0x783EB0
static char g_frontendNetSelectedGameName[32];
// GLOBAL: XWA 0x9EADA0
static FrontendNetSessionEntry g_frontendNetSessionList[32];
// GLOBAL: XWA 0x9EB804
static int g_frontendNetSessionCount;
// GLOBAL: XWA 0x9EAD90
static int g_frontendNetProbeVersion;
// GLOBAL: XWA 0x9EB560
static int g_frontendNetProbePlayersNeeded;
// GLOBAL: XWA 0x9EB564
static int g_frontendNetProbePasswordRequired;
// GLOBAL: XWA 0x9EB800
static int g_frontendNetProbeResponseType;
// GLOBAL: XWA 0x783EA0
static FrontendNetJoinTransition g_frontendNetJoinPendingTransition;
// GLOBAL: XWA 0x783EA4
static AccessAllianceTransition g_accessAlliancePendingTransition;
// GLOBAL: XWA 0x783EA8
static int g_frontendNetSessionListScrollOffset;
// GLOBAL: XWA 0x9EAC40
MpRosterEntry g_mpRoster[8];
// GLOBAL: XWA 0x9EB8C0
int g_mpRosterReadyFlags[8];
// GLOBAL: XWA 0x9EAC20
int g_missionSetupIsHost;
// GLOBAL: XWA 0xABD7CC
int g_localPilotNetworkPlayerIndex;
// GLOBAL: XWA 0x783ED0
int g_frontendChatTeamOnly;
// GLOBAL: XWA 0x783EAC
static int g_frontendChatScrollOffset;
// GLOBAL: XWA 0x783ED4
static int g_frontendChatExpanded;
// GLOBAL: XWA 0x9EB580
static char g_frontendChatInputBuffer[100];
// GLOBAL: XWA 0x783FE0
int g_frontendNetPacketArg0;
// GLOBAL: XWA 0x783FE4
int g_frontendNetPacketArg1;
// GLOBAL: XWA 0x783FDC
int g_frontendNetPacketSenderPlayerId;
// GLOBAL: XWA 0x5AB8C0
const GUID g_frontendNetXwaDirectPlayAppGuid = {
	0x09438c20u,
	0xe01fu,
	0x11cfu,
	{ 0x86u, 0x81u, 0x11u, 0xaau, 0x15u, 0x3du, 0x4eu, 0x58u },
};
// GLOBAL: XWA 0x9EB600
FrontendNetPacket g_frontendNetPacketScratch;

// FUNCTION: XWA 0x56D9C0
int FrontendNet_DrawJoinGameList(int frameCounter) {
	FrontendRect rect;
#ifndef XWA_MODERN
	FrontendRect textRect;
	unsigned int tickCount;
#endif
	int cursorX;
	int cursorY;
	int clickedIndex;
	int sessionIndex;
	uint16_t textColor;

	if (frameCounter == 0) {
		g_frontendNetSessionListScrollOffset = 0;
	}
#ifdef XWA_MODERN
	/* The port shows the mod of each game in place of the last query. */
	FrontendDraw_RectAssign(&rect, 88, 79, 530, 94);
	XwaNetworkBrowser_DrawTitles(&rect);
#else
	tickCount = GetTickCount();
	FrontendDraw_RectAssign(&rect, 88, 79, 530, 94);
	FrontendText_DrawAlignedInRect(12, FrontendString_Get(STR_JOIN_GAME_NAME), &rect, 0, 1, g_colorLightBlue);
	rect.left = 335;
	FrontendText_DrawAlignedInRect(12, FrontendString_Get(STR_JOIN_PLAYERS_NEEDED), &rect, 0, 1,
								   g_colorLightBlue);
	rect.left = 464;
	FrontendText_DrawAlignedInRect(12, FrontendString_Get(STR_JOIN_LAST_QUERY), &rect, 0, 1,
								   g_colorLightBlue);
#endif
	FrontendCursor_GetPos(&cursorX, &cursorY);
	if (g_frontendNetSessionCount > 6) {
		FrontendDraw_RectAssign(&rect, 536, 99, 555, 189);
		g_frontendNetSessionListScrollOffset = FrontendScrollbar_Draw(
			&rect, g_frontendNetSessionListScrollOffset, g_frontendNetSessionCount, 0, 5, g_colorNavy, 5);
	}

	FrontendDraw_RectAssign(&rect, 88, 99, 530, 113);
	clickedIndex = -1;
	for (sessionIndex = g_frontendNetSessionListScrollOffset;
		 sessionIndex < g_frontendNetSessionListScrollOffset + 6; ++sessionIndex) {
		if (sessionIndex >= g_frontendNetSessionCount) {
			break;
		}
		if (sessionIndex == g_frontendNetSelectedSessionIdx) {
			FrontendDraw_Rect(&rect, 0, 0, g_colorNavy, 1);
		}
		if (g_frontendNetSessionList[sessionIndex].version != FRONTEND_NET_VERSION) {
			textColor = (uint16_t)g_colorGray;
		} else if (g_frontendNetSessionList[sessionIndex].playersNeeded == 0) {
			if (g_frontendNetSessionList[sessionIndex].queryState != 0) {
				textColor = (uint16_t)g_colorRed;
			} else {
				textColor = (uint16_t)g_colorLightBlue;
			}
		} else {
			textColor = (uint16_t)g_colorPaleBlue;
			if (g_frontendNetSessionList[sessionIndex].playersNeeded <= 8) {
				textColor = (uint16_t)g_colorGreen2;
			}
		}
		if (g_frontendNetSessionList[sessionIndex].passwordRequired != 0) {
			FrontImage_DrawSprite("key", rect.left - 6, rect.top + 1);
		}
#ifdef XWA_MODERN
		XwaNetworkBrowser_DrawGame(&g_frontendNetSessionList[sessionIndex], &rect, textColor);
#else
		if (g_frontendNetSessionList[sessionIndex].version != FRONTEND_NET_VERSION) {
			if (g_frontendNetSessionList[sessionIndex].version == 0) {
				sprintf(g_frontendScratchBuffer, "%s v. ???",
						g_frontendNetSessionList[sessionIndex].gameName);
			} else {
				/* The version number is a text of up to 3 characters, such as "2.0". */
				sprintf(g_frontendScratchBuffer, "%s v. %s", g_frontendNetSessionList[sessionIndex].gameName,
						(const char*)&g_frontendNetSessionList[sessionIndex].version);
			}
			FrontendText_DrawAlignedInRect(12, g_frontendScratchBuffer, &rect, 0, 1, textColor);
		} else {
			FrontendText_DrawAlignedInRect(12, g_frontendNetSessionList[sessionIndex].gameName, &rect, 0, 1,
										   textColor);
		}
		if (g_frontendNetSessionList[sessionIndex].playersNeeded <= 8) {
			FrontendDraw_RectCopy(&textRect, &rect);
			textRect.left = 335;
			sprintf(g_frontendScratchBuffer, "%d", g_frontendNetSessionList[sessionIndex].playersNeeded);
			FrontendText_DrawAlignedInRect(12, g_frontendScratchBuffer, &textRect, 0, 1, textColor);
			textRect.left = 464;
			Frontend_FormatSecondsToClockString(
				(tickCount - g_frontendNetSessionList[sessionIndex].lastQueryTick) / 1000);
			FrontendText_DrawAlignedInRect(12, g_frontendScratchBuffer, &textRect, 0, 1, textColor);
		}
#endif
		if (FrontendDraw_PointInRect(&rect, cursorX, cursorY)) {
			FrontendDraw_RectOutline(&rect, 0, 0, g_colorGreen);
			if (FrontendMouse_GetLeftClick() || FrontendMouse_GetRightClick()) {
				if (g_gameConfig.sfxDatapadEnabled) {
					FrontendSound_PlayUISound("jewelsound", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume,
											  63);
				}
				clickedIndex = sessionIndex;
			}
		}
		FrontendDraw_RectOffsetXY(&rect, 0, 15);
	}
	return clickedIndex;
}

// FUNCTION: XWA 0x56DDB0
int FrontendNet_JoinGameScreen(int frameCounter) {
	FrontendRect rect;
	FrontendRect screenRect;
	int cursorX;
	int cursorY;
	int packetType;
	int clickedIndex;
#ifndef XWA_MODERN
	int hostPlayerId;
#endif

	g_unusedFrontendConcourseHostLatch = 0;
	if (frameCounter == 0) {
#ifdef XWA_MODERN
		DebugPrintf(NULL);
#else
		DebugPrintf();
#endif
	}
#ifndef XWA_MODERN
	/* Only IPX has a list of games. The port has one for its TCP/IP games. */
	if (g_gameConfig.networkType != NET_TRANSPORT_IPX) {
		if (g_skipFrontendEntryMovie != 0) {
			g_frontendMissionSessionMode = FRONTEND_MISSION_SESSION_NONE;
			FrontendScreen_SetCallbacks(Concourse_Update, Concourse_Exit);
			return 0;
		}
		if (g_frontendMissionSessionMode == FRONTEND_MISSION_SESSION_NET_CLIENT) {
			switch (g_gameConfig.networkType) {
				case NET_TRANSPORT_TCPIP:
					if (g_gameConfig.ipAddress[0] == '\0') {
						if (!FrontendDialog_ShowConfirmDialog(FrontendString_Get(STR_NO_IP_ADDRESS1),
															  FrontendString_Get(STR_NO_IP_ADDRESS2),
															  FrontendString_Get(STR_NO_IP_ADDRESS3),
															  FrontendString_Get(STR_OKAY), NULL)) {
							g_frontendMissionSessionMode = FRONTEND_MISSION_SESSION_NONE;
							FrontendScreen_SetCallbacks(Concourse_Update, Concourse_Exit);
							return 0;
						}
						g_skipFrontendEntryMovie = 1;
						FrontendScreen_SetCallbacks(MultiplayerSetup_Update, MultiplayerSetup_Exit);
						return 0;
					}
					break;
				case NET_TRANSPORT_MODEM:
					if (g_gameConfig.phoneNumber[0] == '\0') {
						if (!FrontendDialog_ShowConfirmDialog(FrontendString_Get(STR_NO_PHONE_NUMBER1),
															  FrontendString_Get(STR_NO_PHONE_NUMBER2),
															  FrontendString_Get(STR_NO_PHONE_NUMBER3),
															  FrontendString_Get(STR_OKAY), NULL)) {
							g_frontendMissionSessionMode = FRONTEND_MISSION_SESSION_NONE;
							FrontendScreen_SetCallbacks(Concourse_Update, Concourse_Exit);
							return 0;
						}
						g_skipFrontendEntryMovie = 1;
						FrontendScreen_SetCallbacks(MultiplayerSetup_Update, MultiplayerSetup_Exit);
						return 0;
					}
					break;
			}
		}
		return FrontendNet_ConnectToSelectedGameScreen(frameCounter);
	}
#endif

	if (frameCounter == 0) {
		FrontendCursor_SetPos(415, 106);
		FrontendText_SetGlyphGradientBg(g_colorNearBlack);
		g_frontendLeftBarAnimState = 0;
		FrontImage_SetSpriteFrame("leftbar1", 0);
		g_frontendRightBarAnimState = 0;
		g_frontendRightBarPanelIndex = 1;
		FrontImage_SetSpriteFrame("rightbar1", 0);
		FrontImage_SetSpriteFrame("rightbar2", 0);
		FrontImage_SetSpriteFrame("rightbar3", 0);
		g_frontendNetJoinPendingTransition = FRONTEND_NET_JOIN_TRANSITION_NONE;
		memset(g_mpRoster, 0, sizeof(g_mpRoster));
		Net_ClearPlayerReadyFlags();
		memset(g_frontendNetSelectedGameName, 0, sizeof(g_frontendNetSelectedGameName));
		if (g_frontendChatLogBuffer != NULL) {
			memset(g_frontendChatLogBuffer, 0, 1024);
			g_frontendChatLogUsedBytes = 0;
		}
		if (g_skipFrontendEntryMovie == 0) {
			memset(g_frontendNetSessionList, 0, sizeof(g_frontendNetSessionList));
			g_frontendNetSessionCount = 0;
		}
		g_frontendFirstVisibleLine = 0;
		g_unusedFrontendConcourseHostLatch = 0;
		g_frontendSinglePlayerFlightSessionActive = 0;
		g_frontendNetSelectedSessionIdx = -1;
		g_missionSetupRosterAuthoritative = 0;
		g_skipFrontendEntryMovie = 0;
		if (g_briefingText == NULL) {
			g_briefingText = (char*)Mem_Alloc(0x1000);
		}
		FrontImage_RegisterResourceDefault("frontres\\combat\\multiplayer.bmp", "background");
		FrontImage_DrawSpriteOpaque("background", 0, 0);
		FrontendDisplay_LockOffscreenSurface();
		FrontImage_DrawSpriteOpaque("background", 0, 0);
		FrontendDisplay_UnlockOffscreenSurface(1);
		FrontendText_ResetGlyphScratchBuffer(20);
		FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
	}

	if (g_frontendNetJoinPendingTransition != FRONTEND_NET_JOIN_TRANSITION_NONE) {
		FrontendNet_DrawJoinGameSidebarsAndQueryAll();
		if (g_frontendLeftBarAnimState == 3 && g_frontendRightBarAnimState == 3) {
			switch (g_frontendNetJoinPendingTransition) {
				case FRONTEND_NET_JOIN_TRANSITION_CONCOURSE:
					FrontendScreen_SetCallbacks(Concourse_Update, Concourse_Exit);
					break;
				case FRONTEND_NET_JOIN_TRANSITION_ACCESS:
					g_pilotData.factionStatistics[2].team = g_pilotData.team;
					g_pilotData.factionStatistics[2].missionDirectoryId = g_pilotData.missionDirectoryId;
					memcpy(g_pilotData.factionStatistics[2].missionDescriptionIds,
						   g_pilotData.missionDescriptionIds, sizeof(g_pilotData.missionDescriptionIds));
					g_pilotData.factionStatistics[2].m0048 = g_pilotData.unk2;
					FrontendScreen_SetCallbacks(FrontendNet_AccessAllianceNetworkScreen, NULL);
					break;
				case FRONTEND_NET_JOIN_TRANSITION_MULTIPLAYER_SETUP:
					g_skipFrontendEntryMovie = 1;
					FrontendScreen_SetCallbacks(MultiplayerSetup_Update, MultiplayerSetup_Exit);
					break;
				default:
					break;
			}
		}
		return 0;
	}

	FrontendDraw_RectAssign(&rect, 158, 52, 491, 68);
	FrontendText_DrawCentered(12, g_frontendNetSelectedGameName, &rect, g_colorLightBlue);
#ifdef XWA_MODERN
	if (XwaNetworkBrowser_Update(frameCounter == 0)) {
		FrontendNet_RefreshSessionList();
	}
#else
	if (g_frontendLeftBarAnimState == 1 && g_frontendRightBarAnimState == 1 && frameCounter % 160 == 30 &&
		g_frontendNetSelectedSessionIdx == -1) {
		FrontendNet_RefreshSessionList();
	}
#endif
	if (g_frontendNetSelectedSessionIdx != -1) {
		while (1) {
			packetType = FrontendNet_ProcessNetworkPackets();
			if (packetType == NET_PACKET_NONE) {
				break;
			}
			if (packetType == NET_PACKET_STATE) {
				g_frontendNetSessionList[g_frontendNetSelectedSessionIdx].lastQueryTick = GetTickCount();
				g_frontendNetSessionList[g_frontendNetSelectedSessionIdx].playersNeeded =
					g_frontendNetProbePlayersNeeded;
				g_frontendNetSessionList[g_frontendNetSelectedSessionIdx].passwordRequired =
					(uint8_t)g_frontendNetProbePasswordRequired;
				MpRoster_CompactActiveEntries();
				MissionSetup_LoadMissionList((MissionDirectoryId)g_pilotData.missionDirectoryId);
				MissionSetup_LoadMissionDescText(g_briefingText);
				if (g_missionList != NULL) {
					for (g_selectedMissionListIndex = 0;
						 (unsigned int)g_selectedMissionListIndex < (unsigned int)g_missionCount;
						 ++g_selectedMissionListIndex) {
						if (g_missionList[g_selectedMissionListIndex].missionIdx ==
							g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId]) {
							break;
						}
					}
				}
				g_frontendFirstVisibleLine = 0;
			} else if (packetType == NET_PACKET_HOST_CANCELLED ||
					   packetType == NET_PACKET_RETURN_TO_MISSION_SELECTION ||
					   packetType == NET_PACKET_STATE_ENTER_BRIEFING ||
					   packetType == NET_PACKET_STATE_LEAVE_DEBRIEFING) {
				Net_ShutdownDirectPlaySession();
				FrontendNet_RefreshSessionList();
				g_frontendNetSelectedSessionIdx = -1;
				g_frontendNetProbeResponseType = 0;
				memset(g_frontendNetSelectedGameName, 0, sizeof(g_frontendNetSelectedGameName));
				memset(g_briefingText, 0, 0x1000);
				break;
			} else if (packetType == NET_PACKET_PLAYER_UNAVAILABLE) {
				Net_ShutdownDirectPlaySession();
				g_frontendNetSelectedSessionIdx = -1;
				g_frontendNetProbeResponseType = 0;
				FrontendNet_RefreshSessionList();
				memset(g_frontendNetSelectedGameName, 0, sizeof(g_frontendNetSelectedGameName));
				memset(g_briefingText, 0, 0x1000);
				break;
			} else if (packetType == NET_PACKET_GAME_FULL || packetType == NET_PACKET_VERSION_MISMATCH ||
					   packetType == NET_PACKET_PASSWORD_REQUIRED || packetType == NET_PACKET_ROSTER_LOCKED) {
				Net_ShutdownDirectPlaySession();
				switch (packetType) {
					case NET_PACKET_GAME_FULL:
						FrontendDialog_ShowConfirmDialog(FrontendString_Get(STR_NO_FREE_SLOTS1),
														 FrontendString_Get(STR_NO_FREE_SLOTS2),
														 FrontendString_Get(STR_NO_FREE_SLOTS3), NULL, NULL);
						break;
					case NET_PACKET_VERSION_MISMATCH:
						FrontendDialog_ShowConfirmDialog(FrontendString_Get(STR_WRONG_VERSION1),
														 FrontendString_Get(STR_WRONG_VERSION2),
														 FrontendString_Get(STR_WRONG_VERSION3), NULL, NULL);
						break;
					case NET_PACKET_PASSWORD_REQUIRED:
						FrontendDialog_ShowConfirmDialog(FrontendString_Get(STR_WRONG_PASSWORD1),
														 FrontendString_Get(STR_WRONG_PASSWORD2),
														 FrontendString_Get(STR_WRONG_PASSWORD3), NULL, NULL);
						FrontendDraw_RectAssign(&screenRect, 0, 0, 640, 480);
						FrontendScreen_QueuePush(Config_OptionsDatapadUpdate, &screenRect);
						break;
					case NET_PACKET_ROSTER_LOCKED:
						FrontendDialog_ShowConfirmDialog(FrontendString_Get(STR_GAME_STARTED1),
														 FrontendString_Get(STR_GAME_STARTED2),
														 FrontendString_Get(STR_GAME_STARTED3), NULL, NULL);
						break;
				}
				g_frontendNetSelectedSessionIdx = -1;
				g_frontendNetProbeResponseType = 0;
				FrontendNet_RefreshSessionList();
				memset(g_frontendNetSelectedGameName, 0, sizeof(g_frontendNetSelectedGameName));
				memset(g_briefingText, 0, 0x1000);
				break;
			}
		}
	}

	clickedIndex = FrontendNet_DrawJoinGameList(frameCounter);
	if (clickedIndex != -1) {
		if (clickedIndex == g_frontendNetSelectedSessionIdx) {
			g_frontendNetSelectedSessionIdx = -1;
			g_frontendNetProbeResponseType = 0;
			memset(g_frontendNetSelectedGameName, 0, sizeof(g_frontendNetSelectedGameName));
			memset(g_briefingText, 0, 0x1000);
			Net_ShutdownDirectPlaySession();
		} else {
			g_frontendNetSelectedSessionIdx = clickedIndex;
			g_combatSimSkirmishFileName[0] = '\0';
			memset(g_briefingText, 0, 0x1000);
			if (!FrontendNet_ProbeSessionByIndex(g_frontendNetSelectedSessionIdx)) {
				Net_ShutdownDirectPlaySession();
				g_frontendNetSelectedSessionIdx = -1;
				g_frontendNetProbeResponseType = 0;
				FrontendNet_RefreshSessionList();
				memset(g_frontendNetSelectedGameName, 0, sizeof(g_frontendNetSelectedGameName));
				memset(g_briefingText, 0, 0x1000);
			} else {
				FrontendNet_SortSessions();
				if (g_frontendNetSessionList[g_frontendNetSelectedSessionIdx].playersNeeded > 0
#ifdef XWA_MODERN
					/* There is no "Join" button for a game with another mod or version. */
					&&
					g_frontendNetSessionList[g_frontendNetSelectedSessionIdx].version == FRONTEND_NET_VERSION
#endif
				) {
					FrontendMouse_ClearClicks();
					FrontendCursor_SetPos(
						g_frontendSidebarButtonRects[9].left +
							((g_frontendSidebarButtonRects[9].right - g_frontendSidebarButtonRects[9].left) >>
							 1),
						g_frontendSidebarButtonRects[9].top +
							((g_frontendSidebarButtonRects[9].bottom - g_frontendSidebarButtonRects[9].top) >>
							 1));
				}
			}
		}
	}

	FrontendNet_DrawJoinGamePlayerRoster();
	FrontendNet_DrawJoinGameMissionBriefing();
#ifdef XWA_MODERN
	if (g_frontendNetSelectedSessionIdx != -1) {
		XwaNetworkBrowser_DrawSwitchButton();
	}
#endif
	FrontendNet_DrawJoinGameSidebarsAndQueryAll();
	if (Frontend_HandleEscapeQuit(0) == 1) {
		return 1;
	}
	FrontendCursor_GetPos(&cursorX, &cursorY);
	if (g_frontendRightBarAnimState == 1) {
		if (g_frontendRightBarPanelIndex == 1) {
			FrontendDraw_RectCopy(&rect, &g_frontendSidebarButtonRects[9]);
		} else {
			FrontendDraw_RectCopy(&rect, &g_frontendSidebarButtonRects[8]);
		}
		if (FrontendButton_DrawSpriteWithHoverText(&rect, "back", "back", (void*)FrontendString_Get(STR_BACK),
												   g_colorPaleBlue, g_colorLightBlue, 8, "buttonsound")) {
			g_frontendMissionSessionMode = FRONTEND_MISSION_SESSION_NONE;
			Net_ShutdownDirectPlaySession();
			g_frontendNetJoinPendingTransition = FRONTEND_NET_JOIN_TRANSITION_MULTIPLAYER_SETUP;
			g_frontendLeftBarAnimState = 2;
			g_frontendRightBarAnimState = 2;
			FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
		}
		if (g_frontendNetSelectedSessionIdx != -1 &&
			g_frontendNetSessionList[g_frontendNetSelectedSessionIdx].playersNeeded > 0 &&
			g_frontendNetSessionList[g_frontendNetSelectedSessionIdx].version == FRONTEND_NET_VERSION) {
			FrontendDraw_RectCopy(&rect, &g_frontendSidebarButtonRects[9]);
			if (g_frontendRightBarPanelIndex != 2) {
				if (g_frontendRightBarAnimState != 4) {
					g_frontendRightBarAnimState = 4;
					FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
				}
			} else if (FrontendButton_DrawSpriteWithHoverText(
						   &rect, "join", "join", (void*)FrontendString_Get(STR_JOIN), g_colorPaleBlue,
						   g_colorLightBlue, 7, "flysound")) {
				strcpy(g_pilotData.multiplayerGameName,
					   g_frontendNetSessionList[g_frontendNetSelectedSessionIdx].gameName);
				g_missionSetupIsHost = 0;
#ifndef XWA_MODERN
				/* The port connects in the access screen, and asks to join then. */
				hostPlayerId = Net_GetHostPlayerId();
				g_frontendNetPacketScratch.packetType = NET_PACKET_JOIN_REQUEST;
				*(uint32_t*)g_frontendNetPacketScratch.payload = FRONTEND_NET_VERSION;
				memcpy(&g_frontendNetPacketScratch.payload[4], g_gameConfig.password,
					   sizeof(g_gameConfig.password));
				Net_SendPacketAndFlush(hostPlayerId, &g_frontendNetPacketScratch, 24);
#endif
				g_frontendNetJoinPendingTransition = FRONTEND_NET_JOIN_TRANSITION_ACCESS;
				g_frontendLeftBarAnimState = 2;
				g_frontendRightBarAnimState = 2;
				FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
			}
		} else if (g_frontendRightBarPanelIndex == 2 && g_frontendRightBarAnimState != 5) {
			g_frontendRightBarAnimState = 5;
			FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
		}
	}
	return 0;
}

// FUNCTION: XWA 0x56E7D0
int FrontendNet_AccessAllianceNetworkScreen(int frameCounter) {
	FrontendRect rect;
	int cursorX;
	int cursorY;
	int packetType;
	int retry;
	int cancelPressed;
#ifdef XWA_MODERN
	int connected;
#endif

	if (frameCounter == 0) {
#ifdef XWA_MODERN
		XwaNetworkTask_BeginJoin(&g_frontendNetSessionList[g_frontendNetSelectedSessionIdx].sessionGuid);
#endif
		g_accessAlliancePendingTransition = ACCESS_ALLIANCE_TRANSITION_NONE;
		g_frontendRightBarAnimState = 0;
		FrontImage_SetSpriteFrame("rightbar1", 0);
		g_frontendLeftBarAnimState = 0;
		FrontImage_RegisterResourceDefault("frontres\\combat\\multiplayer.bmp", "background");
		FrontImage_DrawSpriteOpaque("background", 0, 0);
		FrontendDisplay_LockOffscreenSurface();
		FrontImage_DrawSpriteOpaque("background", 0, 0);
		FrontendDisplay_UnlockOffscreenSurface(1);
		FrontendText_ResetGlyphScratchBuffer(20);
		FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
	}

	if (g_accessAlliancePendingTransition != ACCESS_ALLIANCE_TRANSITION_NONE) {
		FrontendNet_AnimateAccessAllianceRightBar();
		if (g_frontendRightBarAnimState == 3) {
			switch (g_accessAlliancePendingTransition) {
				case ACCESS_ALLIANCE_TRANSITION_JOIN_GAME:
					FrontendScreen_SetCallbacks(FrontendNet_JoinGameScreen,
												FrontendMissionList_FreeScreenResources);
					FrontImage_FreeResourceByName("background");
					break;
				case ACCESS_ALLIANCE_TRANSITION_MULTIPLAYER_SETUP:
					g_skipFrontendEntryMovie = 1;
					FrontendScreen_SetCallbacks(MultiplayerSetup_Update, MultiplayerSetup_Exit);
					FrontImage_FreeResourceByName("background");
					break;
				case ACCESS_ALLIANCE_TRANSITION_MISSION_SETUP:
					FrontendScreen_SetCallbacks(MissionSetup_Update, MissionSetup_Exit);
					FrontImage_FreeResourceByName("background");
					break;
				default:
					break;
			}
		}
		return 0;
	}

	FrontendDraw_RectAssign(&rect, 65, 60, 575, 420);
	FrontendText_DrawCentered(15, FrontendString_Get(STR_ACCESSING), &rect, g_colorLightBlue);
#ifdef XWA_MODERN
	connected = XwaNetworkTask_UpdateJoin();
	if (connected == 0) {
		g_skipFrontendEntryMovie = 1;
		g_frontendRightBarAnimState = 2;
		g_accessAlliancePendingTransition = ACCESS_ALLIANCE_TRANSITION_JOIN_GAME;
		FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
	}
	while (connected == 1) {
#else
	while (1) {
#endif
		packetType = FrontendNet_ProcessNetworkPackets();
		if (packetType == NET_PACKET_NONE) {
			break;
		}
#ifdef XWA_MODERN
		/* Only the host can admit or refuse the player. */
		if (g_frontendNetPacketSenderPlayerId != Net_GetHostPlayerId()) {
			continue;
		}
#endif
		if (packetType == NET_PACKET_GAME_FULL || packetType == NET_PACKET_VERSION_MISMATCH ||
			packetType == NET_PACKET_PASSWORD_REQUIRED || packetType == NET_PACKET_ROSTER_LOCKED ||
			packetType == NET_PACKET_HOST_CANCELLED || packetType == NET_PACKET_FRONTEND_GAME_STARTED ||
			packetType == NET_PACKET_STATE_ENTER_BRIEFING) {
#ifdef XWA_MODERN
			XwaNetworkSession_Reject();
#else
			Net_ShutdownDirectPlaySessionNoJoinAbort();
#endif
			retry = 0;
			switch (packetType) {
				case NET_PACKET_GAME_FULL:
					FrontendDialog_ShowConfirmDialog(FrontendString_Get(STR_NO_FREE_SLOTS1),
													 FrontendString_Get(STR_NO_FREE_SLOTS2),
													 FrontendString_Get(STR_NO_FREE_SLOTS3), NULL, NULL);
					break;
				case NET_PACKET_VERSION_MISMATCH:
					FrontendDialog_ShowConfirmDialog(FrontendString_Get(STR_WRONG_VERSION1),
													 FrontendString_Get(STR_WRONG_VERSION2),
													 FrontendString_Get(STR_WRONG_VERSION3), NULL, NULL);
					break;
				case NET_PACKET_PASSWORD_REQUIRED:
#ifdef XWA_MODERN
					/* The player types it over several frames. */
					XwaNetworkTask_AskPassword();
					return 0;
#endif
					if (FrontendDialog_EditLabeledText(FrontendString_Get(STR_WRONG_PASSWORD1),
													   g_gameConfig.password, sizeof(g_gameConfig.password),
													   NULL, FrontendString_Get(STR_OKAY),
													   FrontendString_Get(STR_CANCEL))) {
						retry = 1;
					}
					break;
				case NET_PACKET_FRONTEND_GAME_STARTED:
				case NET_PACKET_STATE_ENTER_BRIEFING:
				case NET_PACKET_ROSTER_LOCKED:
					FrontendDialog_ShowConfirmDialog(FrontendString_Get(STR_GAME_STARTED1),
													 FrontendString_Get(STR_GAME_STARTED2),
													 FrontendString_Get(STR_GAME_STARTED3), NULL, NULL);
					break;
				case NET_PACKET_HOST_CANCELLED:
					FrontendDialog_ShowConfirmDialog(FrontendString_Get(STR_HOST_QUIT1),
													 FrontendString_Get(STR_HOST_QUIT2),
													 FrontendString_Get(STR_HOST_QUIT3), NULL, NULL);
					break;
			}
			if (retry) {
				if (g_gameConfig.networkType != NET_TRANSPORT_IPX) {
					g_frontendRightBarAnimState = 3;
					g_accessAlliancePendingTransition = ACCESS_ALLIANCE_TRANSITION_JOIN_GAME;
				} else if (!FrontendNet_ProbeSessionByIndex(g_frontendNetSelectedSessionIdx)) {
					Net_ShutdownDirectPlaySession();
					g_skipFrontendEntryMovie = 1;
					g_frontendRightBarAnimState = 2;
					g_accessAlliancePendingTransition = ACCESS_ALLIANCE_TRANSITION_JOIN_GAME;
				} else {
					FrontendNet_SortSessions();
					if (g_frontendNetSessionList[g_frontendNetSelectedSessionIdx].playersNeeded > 0) {
						strcpy(g_pilotData.multiplayerGameName,
							   g_frontendNetSessionList[g_frontendNetSelectedSessionIdx].gameName);
						g_frontendNetPacketScratch.packetType = NET_PACKET_JOIN_REQUEST;
						*(uint32_t*)g_frontendNetPacketScratch.payload = FRONTEND_NET_VERSION;
						memcpy(&g_frontendNetPacketScratch.payload[4], g_gameConfig.password,
							   sizeof(g_gameConfig.password));
						Net_SendPacketAndFlush(Net_GetHostPlayerId(), &g_frontendNetPacketScratch, 24);
					} else {
						Net_ShutdownDirectPlaySession();
						g_skipFrontendEntryMovie = 1;
						g_frontendRightBarAnimState = 2;
						g_accessAlliancePendingTransition = ACCESS_ALLIANCE_TRANSITION_JOIN_GAME;
						FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume,
												  63);
					}
				}
#ifndef XWA_MODERN
			} else if (g_gameConfig.networkType != NET_TRANSPORT_IPX) {
				g_frontendRightBarAnimState = 2;
				g_accessAlliancePendingTransition = ACCESS_ALLIANCE_TRANSITION_MULTIPLAYER_SETUP;
				FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
#endif
			} else {
				g_skipFrontendEntryMovie = 1;
				g_frontendRightBarAnimState = 2;
				g_accessAlliancePendingTransition = ACCESS_ALLIANCE_TRANSITION_JOIN_GAME;
				FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
			}
			break;
		}
		if (packetType == NET_PACKET_PLAYER_ADMITTED) {
			memset(g_mpRoster, 0, sizeof(g_mpRoster));
			g_frontendRightBarAnimState = 2;
			g_accessAlliancePendingTransition = ACCESS_ALLIANCE_TRANSITION_MISSION_SETUP;
			FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
			break;
		}
	}

	if (Frontend_HandleEscapeQuit(0) == 1) {
		return 1;
	}
	FrontendNet_AnimateAccessAllianceRightBar();
	cancelPressed = 0;
	FrontendCursor_GetPos(&cursorX, &cursorY);
	if (g_frontendRightBarAnimState == 1) {
		FrontendDraw_RectCopy(&rect, &g_frontendSidebarButtonRects[9]);
		cancelPressed = FrontendButton_DrawSpriteWithHoverText(
			&rect, "back", "back", (void*)FrontendString_Get(STR_CANCEL), g_colorPaleBlue, g_colorLightBlue,
			8, "buttonsound");
	}
#ifdef XWA_MODERN
	/* The connection has its own time limit. */
	if (cancelPressed) {
#else
	if (cancelPressed || frameCounter == 480) {
#endif
		Net_ShutdownDirectPlaySessionNoJoinAbort();
		g_skipFrontendEntryMovie = 1;
		g_frontendRightBarAnimState = 2;
		g_accessAlliancePendingTransition = ACCESS_ALLIANCE_TRANSITION_JOIN_GAME;
		FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
	}
	return 0;
}

// FUNCTION: XWA 0x56ED70
int FrontendNet_AnimateAccessAllianceRightBar(void) {
	FrontendRect rightBarRect;

	FrontImage_GetResourceRect("rightbar1", &rightBarRect);
	if (g_frontendRightBarAnimState == 0) {
		FrontImage_DrawSprite("rightbar1", rightBarRect.left - rightBarRect.right + 639,
							  rightBarRect.top - rightBarRect.bottom + 479);
		FrontImage_AdvanceSpriteFrame("rightbar1", 1);
		if (FrontImage_GetSpriteFrame("rightbar1") == 9) {
			g_frontendRightBarAnimState = 1;
			return 1;
		}
	} else if (g_frontendRightBarAnimState == 1) {
		FrontImage_DrawSprite("rightbar1", rightBarRect.left - rightBarRect.right + 639,
							  rightBarRect.top - rightBarRect.bottom + 479);
		return 1;
	} else if (g_frontendRightBarAnimState == 2) {
		FrontImage_DrawSprite("rightbar1", rightBarRect.left - rightBarRect.right + 639,
							  rightBarRect.top - rightBarRect.bottom + 479);
		FrontImage_AdvanceSpriteFrame("rightbar1", 1);
		if (!FrontImage_GetSpriteFrame("rightbar1")) {
			g_frontendRightBarAnimState = 3;
			return 1;
		}
	} else if (g_frontendRightBarAnimState == 4) {
		FrontImage_DrawSprite("rightbar1", rightBarRect.left - rightBarRect.right + 639,
							  rightBarRect.top - rightBarRect.bottom + 479);
		FrontImage_AdvanceSpriteFrame("rightbar1", 1);
		if (!FrontImage_GetSpriteFrame("rightbar1")) {
			g_frontendRightBarAnimState = 0;
			FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
		}
	}
	return 1;
}

// FUNCTION: XWA 0x56EF30
int FrontendNet_DrawJoinGameMissionBriefing(void) {
	FrontendRect rect;
	int lineCount;

	FrontendDraw_RectAssign(&rect, 88, 294, 555, 309);
	if (g_frontendNetSelectedSessionIdx != -1) {
		if (g_pilotData.missionDirectoryId == MISSION_DIRECTORY_SKIRMISH) {
			if (g_combatSimSkirmishFileName[0] == '\0') {
				sprintf(g_frontendScratchBuffer, "%s %c%s", FrontendString_Get(STR_MISSION_NAME_CAPS), 4,
						FrontendString_Get(STR_QUICK_SKIRMISH));
			} else {
				sprintf(g_frontendScratchBuffer, "%s %c%s", FrontendString_Get(STR_MISSION_NAME_CAPS), 4,
						g_combatSimSkirmishFileName);
			}
		} else if (g_missionList != NULL &&
				   (unsigned int)g_selectedMissionListIndex < (unsigned int)g_missionCount) {
			sprintf(g_frontendScratchBuffer, "%s %c%s", FrontendString_Get(STR_MISSION_NAME_CAPS), 4,
					g_missionList[g_selectedMissionListIndex].description);
		} else {
			strcpy(g_frontendScratchBuffer, FrontendString_Get(STR_MISSION_NAME_CAPS));
		}
		FrontendText_DrawAlignedInRect(12, g_frontendScratchBuffer, &rect, 0, 1, g_colorLightBlue);
	} else {
		FrontendText_DrawAlignedInRect(12, FrontendString_Get(STR_MISSION_NAME_CAPS), &rect, 0, 1,
									   g_colorLightBlue);
	}

	if (g_frontendNetSelectedSessionIdx != -1 && g_briefingText != NULL) {
		FrontendDraw_RectAssign(&rect, 88, 313, 555, 409);
		if ((unsigned int)(FrontendText_DrawWrappedClipped(12, g_briefingText, &rect, g_colorLightBlue, 4,
														   4096) +
						   1) > 6) {
			FrontendDraw_RectAssign(&rect, 88, 313, 535, 409);
			lineCount =
				FrontendText_DrawWrappedClipped(12, g_briefingText, &rect, g_colorLightBlue, 4, 4096) + 1;
			FrontendDraw_RectAssign(&rect, 536, 313, 555, 409);
			g_frontendFirstVisibleLine =
				FrontendScrollbar_Draw(&rect, g_frontendFirstVisibleLine, lineCount, 0, 5, g_colorNavy, 6);
		}
		FrontendDraw_RectAssign(&rect, 88, 313, 545, 409);
		FrontendText_DrawWrappedClipped(12, g_briefingText, &rect, g_colorLightBlue, 4,
										g_frontendFirstVisibleLine);
	}
	return 1;
}

// FUNCTION: XWA 0x56F180
int FrontendNet_DrawJoinGamePlayerRoster(void) {
	FrontendRect rect;
	FrontendRect savedClipRect;
	int displayedCount;
	int rosterIndex;

	FrontendDraw_RectAssign(&rect, 88, 203, 555, 218);
	FrontendText_DrawAlignedInRect(12, FrontendString_Get(STR_PLAYERS_IN_GAME), &rect, 0, 1,
								   g_colorLightBlue);
	if (g_frontendNetSelectedSessionIdx != -1) {
		Net_CountReadyPlayers();
		displayedCount = 0;
		FrontendDraw_RectAssign(&rect, 88, 223, 319, 237);
		for (rosterIndex = 0; rosterIndex < 8; ++rosterIndex) {
			if (g_mpRoster[rosterIndex].playerId != 0) {
				FrontendDisplay_GetScreenClipRect(&savedClipRect);
				FrontendDisplay_SetScreenClipRect640x480(&rect);
				sprintf(g_frontendScratchBuffer, "%c%s %c%s", 6,
						FrontendString_Get(
							(UIString)(g_mpRoster[rosterIndex].pilotRating + STR_TARGET_DRONE_ABR)),
						4, g_mpRoster[rosterIndex].name);
				FrontendText_DrawAlignedInRect(10, g_frontendScratchBuffer, &rect, 0, 1, g_colorYellow);
				++displayedCount;
				FrontendDisplay_SetScreenClipRect640x480(&savedClipRect);
				if (displayedCount == 4) {
					FrontendDraw_RectAssign(&rect, 324, 223, 555, 237);
				} else {
					FrontendDraw_RectOffsetXY(&rect, 0, 15);
				}
			}
		}
	}
	return 1;
}

// FUNCTION: XWA 0x5718F0
int FrontendNet_HostGameExit(int frameCounter) {
	(void)frameCounter;

	FrontImage_FreeResourceByName("background");
	Frontend_ResetScrollableControls();
	return 0;
}

// FUNCTION: XWA 0x571910
int FrontendNet_HostGameScreen(int frameCounter) {
	uint16_t port;
	char localPlayerInfo[2];
	NetSerialPortSettings serialSettings;
	FrontendRect rect;
#ifdef XWA_MODERN
	int connected;
#endif

	if (frameCounter == 0) {
		g_unusedFrontendConcourseHostLatch = 1;
		g_skipFrontendEntryMovie = 0;
		g_frontendQuickStartLaunchFlag = 0;
		g_frontendSinglePlayerFlightSessionActive = 0;
		if (g_frontendChatLogBuffer != NULL) {
			memset(g_frontendChatLogBuffer, 0, 1024);
			g_frontendChatLogUsedBytes = 0;
		}
		FrontendCursor_SetPos(417, 291);
		memset(g_mpRoster, 0, sizeof(g_mpRoster));
		Keyboard_FlushCharBuffer();
		FrontImage_RegisterResourceDefault("frontres\\combat\\multiplayer.bmp", "background");
		FrontImage_DrawSpriteOpaque("background", 0, 0);
		FrontendDisplay_LockOffscreenSurface();
		FrontImage_DrawSpriteOpaque("background", 0, 0);
		FrontendDisplay_UnlockOffscreenSurface(1);
		switch (g_gameConfig.networkType) {
			case NET_TRANSPORT_TCPIP:
				break;
			case NET_TRANSPORT_MODEM:
			case NET_TRANSPORT_SERIAL:
				FrontendDraw_RectAssign(&rect, 65, 60, 575, 80);
				FrontendText_DrawCentered(12, FrontendString_Get(STR_PRESS_ALT_F4_TO_CANCEL), &rect,
										  g_colorRed);
				FrontendDraw_RectAssign(&rect, 65, 400, 575, 420);
				FrontendText_DrawCentered(12, FrontendString_Get(STR_PRESS_ALT_F4_TO_CANCEL), &rect,
										  g_colorRed);
				break;
		}
		FrontendDisplay_DisableOffscreenRestore();
	} else {
#ifdef XWA_MODERN
		connected = XwaNetworkTask_Host();
		if (connected == XWA_NETWORK_PENDING) {
			return 0;
		}
#endif
		switch (g_gameConfig.networkType) {
			case NET_TRANSPORT_TCPIP:
				break;
			case NET_TRANSPORT_MODEM:
			case NET_TRANSPORT_SERIAL:
				FrontendDraw_RectAssign(&rect, 65, 60, 575, 80);
				FrontendText_DrawCentered(12, FrontendString_Get(STR_PRESS_ALT_F4_TO_CANCEL), &rect,
										  g_colorRed);
				FrontendDraw_RectAssign(&rect, 65, 400, 575, 420);
				FrontendText_DrawCentered(12, FrontendString_Get(STR_PRESS_ALT_F4_TO_CANCEL), &rect,
										  g_colorRed);
				break;
		}
		g_missionSetupIsHost = 1;
		FrontendCursor_Show();
		switch (g_gameConfig.networkType) {
			case NET_TRANSPORT_IPX:
				break;
			case NET_TRANSPORT_TCPIP:
				if (g_gameConfig.firewall != 0) {
					port = (uint16_t)(g_gameConfig.portNumber - 32436);
					Net_SetNetworkPort(&port);
				} else {
					port = 0;
					Net_SetNetworkPort(&port);
				}
				break;
			case NET_TRANSPORT_MODEM:
				Net_SetSelectedModemDevice(g_gameConfig.curModem);
				break;
			case NET_TRANSPORT_SERIAL:
				serialSettings.comPort = g_gameConfig.comPort;
				serialSettings.baudRate = g_gameConfig.baudRate;
				serialSettings.stopBits = g_gameConfig.stopBits;
				serialSettings.parity = g_gameConfig.parity;
				serialSettings.flowControl = g_gameConfig.flowControl;
				Net_SetSerialPortSettings(&serialSettings);
				break;
		}
		switch (g_gameConfig.networkType) {
			case NET_TRANSPORT_IPX:
				FrontendCursor_ShowOsCursor();
				g_frontendScratchBuffer[0] = '\0';
				break;
			case NET_TRANSPORT_TCPIP:
				FrontendDisplay_FlipDirectDrawToGDISurface();
				FrontendDraw_RectAssign(&rect, 65, 60, 575, 420);
				FrontendDisplay_DrawGdiTextOnSecondaryDisplay(&rect, FrontendString_Get(STR_ACCESSING), NULL);
				FrontendCursor_ShowOsCursor();
				strcpy(g_frontendScratchBuffer, g_gameConfig.ipAddress);
				break;
			case NET_TRANSPORT_MODEM:
				FrontendDisplay_FlipDirectDrawToGDISurface();
				FrontendCursor_ShowOsCursor();
				strcpy(g_frontendScratchBuffer, g_gameConfig.phoneNumber);
				break;
			case NET_TRANSPORT_SERIAL:
				FrontendDisplay_FlipDirectDrawToGDISurface();
				FrontendCursor_ShowOsCursor();
				break;
		}

		localPlayerInfo[0] = (char)(g_pilotData.pilotRating + 1);
		localPlayerInfo[1] = '\0';
#ifdef XWA_MODERN
		if (!connected) {
#else
		if (!Net_StartNetworkSession(g_frontendNetXwaDirectPlayAppGuid, localPlayerInfo, g_pilotData.name,
									 g_missionSetupIsHost, g_pilotData.multiplayerGameName,
									 (NetworkTransportType)g_gameConfig.networkType, 0, 0,
									 g_frontendScratchBuffer, NULL)) {
#endif
			FrontendDisplay_UnlockBackBuffer();
			FrontendCursor_HideOsCursor();
			g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
			g_frontendMissionSessionMode = FRONTEND_MISSION_SESSION_NONE;
			FrontendScreen_SetCallbacks(Concourse_Update, Concourse_Exit);
		} else {
			FrontendDisplay_UnlockBackBuffer();
			switch (g_gameConfig.networkType) {
				case NET_TRANSPORT_TCPIP:
					FrontendDraw_RectAssign(&rect, 65, 60, 575, 420);
					FrontendDisplay_ClearSecondaryDisplayGdi(&rect);
					break;
			}
			FrontendCursor_HideOsCursor();
			g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
			Net_SetPlayerReady(Net_GetLocalPlayerId());
			memset(g_mpRoster, 0, sizeof(g_mpRoster));
			strcpy(g_mpRoster[0].name, g_pilotData.name);
			g_mpRoster[0].playerId = Net_GetLocalPlayerId();
			g_mpRoster[0].pilotRating = g_pilotData.pilotRating;
			FrontendDisplay_ClearOffscreenSurface();
			FrontendScreen_SetCallbacks(MissionSetup_Update, MissionSetup_Exit);
		}
		FrontendDisplay_EnableOffscreenRestore();
	}
	return 0;
}

// FUNCTION: XWA 0x571090
int FrontendNet_IsTeamLocalPlayer(int team) {
	int slotIndex;

	for (slotIndex = 0; slotIndex < 16; ++slotIndex) {
		if (g_frontendMission->flightGroups[(int16_t)g_combatSimSlots[slotIndex].fgIndex].team == team &&
			g_combatSimSlots[slotIndex].ownerPlayerId != 0) {
			return g_combatSimSlots[slotIndex].ownerPlayerId == Net_GetLocalPlayerId();
		}
	}

	return 0;
}

// FUNCTION: XWA 0x571DE0
int FrontendNet_ProcessNetworkPackets(void) {
	int senderPlayerId;
	unsigned int packetSize;
	int* payload;
	const uint8_t* data;
	uint8_t* chatText;
	const char* chatSource;
	const MissionSetupLobbySelectionPayload* lobby;
	NetPlayerInfo* player;
	int debugPlayerIds[8];
	int teamSlotCounts[10];
	int packetType;
	int rosterIndex;
	int slotIndex;
	int targetSlotIndex;
	int slotsPerTeam;
	int teamIndex;
	int teamCount;
	int previousTeamCount;
	int team;
	int wasTeamLocalPlayer;
	int teamGoalChanged;
	int readyPlayerCount;
	int wordIndex;
	uint16_t missionDescriptionId;
	int playerId;
	int latencyMs;
	int ownerPlayerId;
	int gunnerPlayerId;
	int fgIndex;
	int chunkIndex;
	int charIndex;
	int remainingBytes;
	int excessBytes;

	Net_GetHostPlayerId();
#ifdef XWA_MODERN
	/* The original uses all packets without checks. */
	do {
		payload = Net_GetNextAppPacket(&senderPlayerId, &packetSize);
	} while (payload != NULL && !XwaNetworkPackets_CheckFrontend(senderPlayerId, payload, packetSize));
#else
	payload = Net_GetNextAppPacket(&senderPlayerId, &packetSize);
#endif
	if (Net_DidReadyPlayerLeaveThisFrame()) {
		MissionSetup_BroadcastStatePacket(0);
#ifdef XWA_MODERN
		/* The host also receives its own packet. If another packet arrives in the same frame, the
		   original sends the state again for each packet that it reads, without end. */
		g_frontState.netReadyPlayerLeftThisFrame = 0;
#endif
	}
	if (payload == NULL) {
		return 0;
	}

	packetType = *payload++;
	g_frontendNetPacketSenderPlayerId = senderPlayerId;
	switch (packetType) {
		case NET_PACKET_PROBE_REQUEST:
			MissionSetup_BroadcastStatePacket(0);
			MissionSetup_BroadcastSkirmishMetadata();
			g_frontendNetPacketScratch.packetType = NET_PACKET_PROBE_RESPONSE;
			*(int32_t*)&g_frontendNetPacketScratch.payload[0] = 0;
			*(int32_t*)&g_frontendNetPacketScratch.payload[4] = FRONTEND_NET_VERSION;
			*(int32_t*)&g_frontendNetPacketScratch.payload[8] = g_gameConfig.requirePassword;
			Net_SendPacketAndFlush(senderPlayerId, &g_frontendNetPacketScratch, 16);
			break;
		case NET_PACKET_PLAYER_UNAVAILABLE:
			if (Net_IsHost()) {
				if (g_gameConfig.sfxDatapadEnabled) {
					FrontendSound_PlayUISound("exitpsound", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume,
											  63);
				}
				memset(g_mpRosterReadyFlags, 0, sizeof(g_mpRosterReadyFlags));
				Net_ClearPlayerReadyFlag(senderPlayerId);
				MissionSetup_BroadcastStatePacket(0);
			}
			packetType = NET_PACKET_NONE;
			break;
		case NET_PACKET_STATE:
		case NET_PACKET_STATE_LEAVE_DEBRIEFING:
		case NET_PACKET_STATE_ENTER_BRIEFING:
		case NET_PACKET_STATE_CLEAR_READY:
			/* The data that MissionSetup_BroadcastStatePacket writes. */
			Net_ClearPlayerReadyFlags();
			memcpy(g_pilotData.multiplayerGameName, payload, sizeof(g_pilotData.multiplayerGameName));
			data = (const uint8_t*)payload + sizeof(g_pilotData.multiplayerGameName);
			g_frontendNetPacketArg0 = g_pilotData.missionDirectoryId != *data;
			g_pilotData.missionDirectoryId = *data++;
			memcpy(&missionDescriptionId, data, sizeof(missionDescriptionId));
			g_frontendNetPacketArg1 =
				g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId] != missionDescriptionId;
			g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId] = missionDescriptionId;
			data += 2;
			g_frontendNetProbePlayersNeeded = *data++;
			g_frontendNetProbePlayersNeeded -= *data++;
			previousTeamCount = g_gameConfig.numberOfTeams;
			memset(g_mpRoster, 0, sizeof(g_mpRoster));
			for (rosterIndex = 0; rosterIndex < 8; ++rosterIndex) {
				memcpy(&playerId, data, sizeof(playerId));
				if (playerId == 0) {
					g_mpRoster[rosterIndex].playerId = 0;
					data += 4;
					memcpy(&g_mpRoster[rosterIndex].pilotRating, data, 4);
					data += 8;
				} else {
					player = Net_FindPlayer(playerId);
					if (player != NULL) {
						memcpy(&playerId, data, sizeof(playerId));
						Net_MarkPlayerReadyNoLock(playerId);
						data += 4;
						strncpy(g_mpRoster[rosterIndex].name, player->sessionName, 13);
						g_mpRoster[rosterIndex].playerId = player->playerId;
						memcpy(&g_mpRoster[rosterIndex].pilotRating, data, 4);
						data += 4;
						if (!Net_IsHost()) {
							memcpy(&latencyMs, data, sizeof(latencyMs));
							Net_SetPlayerLatencyMs(g_mpRoster[rosterIndex].playerId, latencyMs);
						}
						data += 4;
					} else {
						strcpy(g_mpRoster[rosterIndex].name, "No name");
						memcpy(&g_mpRoster[rosterIndex].playerId, data, 4);
						data += 4;
						memcpy(&g_mpRoster[rosterIndex].pilotRating, data, 4);
						data += 8;
					}
				}
			}
			for (rosterIndex = 0; rosterIndex < 8; ++rosterIndex) {
				debugPlayerIds[rosterIndex] = g_mpRoster[rosterIndex].playerId;
			}
			DebugPrintf((const char*)debugPlayerIds);
			for (rosterIndex = 0; rosterIndex < 8; ++rosterIndex) {
				if (g_mpRoster[rosterIndex].playerId != 0 &&
					g_mpRoster[rosterIndex].playerId == Net_GetLocalPlayerId()) {
					break;
				}
			}
			if (rosterIndex < 8) {
				g_gameConfig.difficulty = *data++;
				g_gameConfig.collisions = *data++;
				++data; /* requirePassword */
				g_gameConfig.inProgressJoin = *data++;
				if (g_gameConfig.craftSelection != *data) {
					g_missionSetupCraftSelectionChangedFlag = 1;
				}
				g_gameConfig.craftSelection = *data++;
				g_gameConfig.locatePlayers = *data++;
				g_gameConfig.lastTeamTimeLimit = *data++;
				g_gameConfig.eachTeamOwnRegion = *data++;
				g_gameConfig.numberOfTeams = *data++;
				g_gameConfig.environment = *data++;
				g_gameConfig.asyncFlag = *data++;
				g_gameConfig.laps = *data++;
				g_gameConfig.initialDistance = *data++;
				g_gameConfig.serverUpdateRate = *data++;
				g_gameConfig.maxPoints = *data++;
				g_gameConfig.goalType = *data++;
				g_gameConfig.timeLimit = *data++;
				memcpy(&g_gameConfig.randomSeed, data, sizeof(g_gameConfig.randomSeed));
				data += 4;
				for (teamIndex = 0; teamIndex < 10; ++teamIndex) {
					g_gameConfig.teamGoals[teamIndex] = *data++;
				}
			} else {
				data += 31;
			}

			wasTeamLocalPlayer = 0;
#ifdef XWA_MODERN
			/* The exe doesn't set it when the local player had no slot. */
			team = -1;
#endif
			for (slotIndex = 0; slotIndex < 16; ++slotIndex) {
				if (g_combatSimSlots[slotIndex].ownerPlayerId != 0 &&
					g_combatSimSlots[slotIndex].ownerPlayerId == Net_GetLocalPlayerId()) {
					team = g_frontendMission->flightGroups[g_combatSimSlots[slotIndex].fgIndex].team;
					wasTeamLocalPlayer = FrontendNet_IsTeamLocalPlayer(team);
					break;
				}
			}
			if (packetType == NET_PACKET_STATE && previousTeamCount != g_gameConfig.numberOfTeams) {
				for (slotIndex = 0; slotIndex < 16; ++slotIndex) {
					g_frontendMission->flightGroups[slotIndex].team =
						(uint8_t)(slotIndex / (16 / g_gameConfig.numberOfTeams));
				}
			}
			memcpy(g_combatSimSlots, data, sizeof(g_combatSimSlots));
#ifdef XWA_MODERN
			if (rosterIndex < 8) {
				g_gameConfig.craftJumping = data[sizeof(g_combatSimSlots)];
				g_gameConfig.aiOpponents = data[sizeof(g_combatSimSlots) + 1];
			}
#endif
			if (packetType == NET_PACKET_STATE_CLEAR_READY) {
				memset(g_mpRosterReadyFlags, 0, sizeof(g_mpRosterReadyFlags));
			}

			/* Free the slots of the players that are not in the game any more. */
			for (slotIndex = 0; slotIndex < 16; ++slotIndex) {
				if (g_combatSimSlots[slotIndex].ownerPlayerId != 0) {
					for (rosterIndex = 0; rosterIndex < 8; ++rosterIndex) {
						if (g_mpRoster[rosterIndex].playerId == g_combatSimSlots[slotIndex].ownerPlayerId) {
							break;
						}
					}
					if (rosterIndex >= 8) {
						g_combatSimSlots[slotIndex].ownerPlayerId = 0;
					}
				}
			}
			/* A player without a slot isn't ready. */
			for (rosterIndex = 0; rosterIndex < 8; ++rosterIndex) {
				if (g_mpRoster[rosterIndex].playerId != 0) {
					for (slotIndex = 0; slotIndex < 16; ++slotIndex) {
						if (g_combatSimSlots[slotIndex].ownerPlayerId == g_mpRoster[rosterIndex].playerId ||
							(g_combatSimSlots[slotIndex].gunnerPlayerId == g_mpRoster[rosterIndex].playerId &&
							 g_combatSimSlots[slotIndex].ownerPlayerId != 0)) {
							break;
						}
					}
					if (slotIndex >= 16) {
						g_mpRosterReadyFlags[rosterIndex] = 0;
					}
				}
			}
			/* Remove the gunners from the craft that have no gunner seat. */
			for (slotIndex = 0; slotIndex < 16; ++slotIndex) {
				if (g_combatSimSlots[slotIndex].gunnerPlayerId != 0 &&
#ifdef XWA_MODERN
					!XwaCoop_HasGunnerSeat(g_combatSimSlots[slotIndex].craftType)) {
#else
					g_shipList[g_shipTypeToShipListIndex[g_combatSimSlots[slotIndex].craftType]].flyable !=
						2) {
#endif
					for (rosterIndex = 0; rosterIndex < 8; ++rosterIndex) {
						if (g_mpRoster[rosterIndex].playerId == g_combatSimSlots[slotIndex].gunnerPlayerId) {
							g_mpRosterReadyFlags[rosterIndex] = 0;
							break;
						}
					}
					g_combatSimSlots[slotIndex].gunnerPlayerId = 0;
				}
			}
			for (rosterIndex = 0; rosterIndex < 8; ++rosterIndex) {
				if (g_mpRoster[rosterIndex].playerId != 0) {
					/* The host of a skirmish is only ready when two teams have craft. */
					if (g_pilotData.missionDirectoryId == MISSION_DIRECTORY_SKIRMISH &&
						g_mpRoster[rosterIndex].playerId == Net_GetHostPlayerId()) {
						memset(teamSlotCounts, 0, sizeof(teamSlotCounts));
						for (slotIndex = 0; slotIndex < 16; ++slotIndex) {
							if (g_combatSimSlots[slotIndex].craftType != 0) {
								++teamSlotCounts[g_frontendMission
													 ->flightGroups[g_combatSimSlots[slotIndex].fgIndex]
													 .team];
							}
						}
						teamCount = 0;
						for (teamIndex = 0; teamIndex < 10; ++teamIndex) {
							if (teamSlotCounts[teamIndex] != 0) {
								++teamCount;
								if (teamCount > 1) {
									break;
								}
							}
						}
						if (teamCount < 2) {
							g_mpRosterReadyFlags[rosterIndex] = 0;
						}
					}
					for (slotIndex = 0; slotIndex < 16; ++slotIndex) {
						if (g_combatSimSlots[slotIndex].ownerPlayerId == g_mpRoster[rosterIndex].playerId) {
							if (!MissionSetup_IsSlotWithinPointLimit(slotIndex)) {
								g_mpRosterReadyFlags[rosterIndex] = 0;
							}
							break;
						}
					}
				}
			}

			teamGoalChanged = 0;
			for (slotIndex = 0; slotIndex < 16; ++slotIndex) {
				if (g_combatSimSlots[slotIndex].ownerPlayerId != 0 &&
					g_combatSimSlots[slotIndex].ownerPlayerId == Net_GetLocalPlayerId()) {
					if (team != g_frontendMission->flightGroups[g_combatSimSlots[slotIndex].fgIndex].team) {
						team = g_frontendMission->flightGroups[g_combatSimSlots[slotIndex].fgIndex].team;
						teamGoalChanged = 1;
					} else if (wasTeamLocalPlayer != FrontendNet_IsTeamLocalPlayer(team)) {
						teamGoalChanged = 1;
					}
					break;
				}
			}
			if (teamGoalChanged == 1) {
				g_missionSetupRemoteTeamGoalType = g_gameConfig.teamGoals[team];
			}
			break;
		case NET_PACKET_READY_ROSTER:
			Net_ClearPlayerReadyFlags();
			g_frontendNetProbePlayersNeeded = payload[0] - payload[1];
			readyPlayerCount = payload[1];
			wordIndex = 2;
			memset(g_mpRoster, 0, sizeof(g_mpRoster));
			for (rosterIndex = 0; rosterIndex < readyPlayerCount; ++rosterIndex) {
				if (payload[wordIndex] == 0) {
					g_mpRoster[rosterIndex].playerId = 0;
					++wordIndex;
					g_mpRoster[rosterIndex].pilotRating = payload[wordIndex];
					wordIndex += 2;
				} else {
					player = Net_FindPlayer(payload[wordIndex]);
					if (player != NULL) {
						Net_MarkPlayerReadyNoLock(payload[wordIndex]);
						++wordIndex;
						strncpy(g_mpRoster[rosterIndex].name, player->sessionName, 13);
						g_mpRoster[rosterIndex].playerId = player->playerId;
						g_mpRoster[rosterIndex].pilotRating = payload[wordIndex];
						++wordIndex;
						if (!Net_IsHost()) {
							Net_SetPlayerLatencyMs(g_mpRoster[rosterIndex].playerId, payload[wordIndex]);
						}
						++wordIndex;
					} else {
						strcpy(g_mpRoster[rosterIndex].name, "No name");
						g_mpRoster[rosterIndex].playerId = payload[wordIndex];
						++wordIndex;
						g_mpRoster[rosterIndex].pilotRating = payload[wordIndex];
						wordIndex += 2;
					}
				}
			}
			for (rosterIndex = 0; rosterIndex < 8; ++rosterIndex) {
				debugPlayerIds[rosterIndex] = g_mpRoster[rosterIndex].playerId;
			}
			DebugPrintf((const char*)debugPlayerIds);
			break;
		case NET_PACKET_LOBBY_SELECTION:
			lobby = (const MissionSetupLobbySelectionPayload*)payload;
			readyPlayerCount = lobby->readyOrRosterCount;
			for (rosterIndex = 0; rosterIndex < readyPlayerCount; ++rosterIndex) {
				if (!Net_IsHost()) {
					Net_SetPlayerLatencyMs(lobby->players[rosterIndex].playerId,
										   lobby->players[rosterIndex].averageLatencyMs);
					Net_SetPlayerPacketCount(lobby->players[rosterIndex].playerId,
											 lobby->players[rosterIndex].packetCount);
					Net_SetPlayerPacketDropCount(lobby->players[rosterIndex].playerId,
												 lobby->players[rosterIndex].packetDropCount);
					Net_SetPlayerPacketRetryCount(lobby->players[rosterIndex].playerId,
												  lobby->players[rosterIndex].packetRetryCount);
				}
			}
			break;
		case NET_PACKET_FRONTEND_GAME_STARTED:
		case NET_PACKET_PROBE_RESPONSE:
			g_frontendNetProbeResponseType = payload[0];
			g_frontendNetProbeVersion = payload[1];
			g_frontendNetProbePasswordRequired = payload[2];
			break;
		case NET_PACKET_JOIN_REQUEST:
			readyPlayerCount = Net_CountReadyPlayers();
			if (g_missionSetupRosterAuthoritative != 0) {
				g_frontendNetPacketScratch.packetType = NET_PACKET_ROSTER_LOCKED;
				Net_SendPacketAndFlush(senderPlayerId, &g_frontendNetPacketScratch, 4);
			} else if (readyPlayerCount >= 8) {
				g_frontendNetPacketScratch.packetType = NET_PACKET_GAME_FULL;
				Net_SendPacketAndFlush(senderPlayerId, &g_frontendNetPacketScratch, 4);
			} else if (payload[0] != FRONTEND_NET_VERSION) {
				g_frontendNetPacketScratch.packetType = NET_PACKET_VERSION_MISMATCH;
				Net_SendPacketAndFlush(senderPlayerId, &g_frontendNetPacketScratch, 4);
			} else if (g_gameConfig.requirePassword &&
					   strncmp(g_gameConfig.password, (const char*)&payload[1],
							   sizeof(g_gameConfig.password)) != 0) {
				g_frontendNetPacketScratch.packetType = NET_PACKET_PASSWORD_REQUIRED;
				Net_SendPacketAndFlush(senderPlayerId, &g_frontendNetPacketScratch, 4);
			} else if (Net_SetPlayerReady(senderPlayerId)) {
				g_missionSetupJoinBroadcastCooldownFrames = 100;
				if (MISSION_SETUP_IS_MELEE_LAYOUT) {
					for (slotIndex = 0; slotIndex < 16; ++slotIndex) {
						if (g_combatSimSlots[slotIndex].fgIndex >= 0 &&
							g_combatSimSlots[slotIndex].ownerPlayerId == 0) {
							g_combatSimSlots[slotIndex].ownerPlayerId = senderPlayerId;
							break;
						}
					}
				}
				g_frontendNetPacketScratch.packetType = NET_PACKET_PLAYER_ADMITTED;
				*(int32_t*)g_frontendNetPacketScratch.payload = senderPlayerId;
				Net_SendPacketAndFlush(0, &g_frontendNetPacketScratch, 8);
				MissionSetup_BroadcastStatePacket(0);
				MissionSetup_BroadcastSkirmishMetadata();
				g_frontendNetPacketScratch.packetType = NET_PACKET_READY_QUERY;
				*(int32_t*)g_frontendNetPacketScratch.payload = senderPlayerId;
				Net_SendPacketAndFlush(0, &g_frontendNetPacketScratch, 8);
			} else {
				g_frontendNetPacketScratch.packetType = NET_PACKET_GAME_FULL;
				Net_SendPacketAndFlush(senderPlayerId, &g_frontendNetPacketScratch, 4);
			}
			break;
		case NET_PACKET_READY_QUERY:
			if (payload[0] != Net_GetLocalPlayerId()) {
				for (rosterIndex = 0; rosterIndex < 8; ++rosterIndex) {
					if (g_mpRoster[rosterIndex].playerId == Net_GetLocalPlayerId()) {
						g_frontendNetPacketScratch.packetType = NET_PACKET_PLAYER_READY;
						if (g_mpRosterReadyFlags[rosterIndex] == 0) {
							g_frontendNetPacketScratch.packetType = NET_PACKET_PLAYER_UNREADY;
						}
						Net_SendPacketAndFlush(0, &g_frontendNetPacketScratch, 4);
					}
				}
			} else {
				g_frontendNetPacketScratch.packetType = NET_PACKET_PLAYER_UNREADY;
				Net_SendPacketAndFlush(0, &g_frontendNetPacketScratch, 4);
			}
			break;
		case NET_PACKET_PLAYER_ADMITTED:
#ifdef XWA_MODERN
			if (payload[0] == Net_GetLocalPlayerId()) {
				/* The original asks for the chat of a game when the player selects it in the list. */
				g_frontendNetPacketScratch.packetType = NET_PACKET_CHAT_SYNC_REQUEST;
				Net_SendPacketAndFlush(senderPlayerId, &g_frontendNetPacketScratch, 4);
			}
#endif
			for (rosterIndex = 0; rosterIndex < 8; ++rosterIndex) {
				if (g_mpRoster[rosterIndex].playerId != 0 &&
					g_mpRoster[rosterIndex].playerId == Net_GetLocalPlayerId()) {
					break;
				}
			}
			if (rosterIndex >= 8 && payload[0] != Net_GetLocalPlayerId()) {
				packetType = NET_PACKET_NONE;
				break;
			}
			if (g_gameConfig.sfxDatapadEnabled) {
				FrontendSound_PlayUISound("newpsound", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
			}
			Net_MarkPlayerReadyNoLock(payload[0]);
			break;
		case NET_PACKET_PLAYER_LEFT:
			readyPlayerCount = Net_CountReadyPlayers();
			for (rosterIndex = 0; rosterIndex < readyPlayerCount; ++rosterIndex) {
				if (g_mpRoster[rosterIndex].playerId == senderPlayerId) {
					if (g_gameConfig.sfxDatapadEnabled) {
						FrontendSound_PlayUISound("exitpsound", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume,
												  63);
					}
					memset(g_mpRosterReadyFlags, 0, sizeof(g_mpRosterReadyFlags));
					Net_ClearPlayerReadyFlagWithLockGuard(senderPlayerId);
					MissionSetup_BroadcastStatePacket(3);
					break;
				}
			}
			break;
		case NET_PACKET_CHAT_SYNC_CHUNK:
			chunkIndex = payload[0];
			packetSize -= 8;
			if (chunkIndex == 0) {
				memset(g_frontendChatLogBuffer, 0, 1024);
				g_frontendChatLogUsedBytes = 0;
			}
			chatText = (uint8_t*)&payload[1];
			for (charIndex = 0; charIndex < (int)packetSize; ++charIndex) {
				if (chatText[charIndex] <= 6) {
					chatText[charIndex] = 6;
				}
			}
			memcpy(&g_frontendChatLogBuffer[400 * chunkIndex], chatText, packetSize);
			g_frontendChatLogUsedBytes += packetSize;
			break;
		case NET_PACKET_CHAT_SYNC_REQUEST:
			if (g_frontendChatLogBuffer != NULL) {
				chunkIndex = 0;
				remainingBytes = g_frontendChatLogUsedBytes;
				chatSource = g_frontendChatLogBuffer;
				if (remainingBytes == 0) {
					g_frontendNetPacketScratch.packetType = NET_PACKET_CHAT_SYNC_CHUNK;
					*(int32_t*)g_frontendNetPacketScratch.payload = 0;
					Net_SendPacketAndFlush(senderPlayerId, &g_frontendNetPacketScratch, 8);
				} else {
					while (remainingBytes > 0) {
						g_frontendNetPacketScratch.packetType = NET_PACKET_CHAT_SYNC_CHUNK;
						*(int32_t*)g_frontendNetPacketScratch.payload = chunkIndex;
						packetSize = remainingBytes >= 400 ? 400 : remainingBytes;
						memcpy(&g_frontendNetPacketScratch.payload[4], chatSource, packetSize);
						chatSource += packetSize;
						remainingBytes -= packetSize;
						++chunkIndex;
						Net_SendPacketAndFlush(senderPlayerId, &g_frontendNetPacketScratch, packetSize + 8);
					}
				}
			}
			break;
		case NET_PACKET_CHAT:
			if (g_frontendChatLogBuffer != NULL) {
				/* Drop the oldest text when the new message doesn't fit. */
				packetSize -= 4;
				excessBytes = 1022 - packetSize - g_frontendChatLogUsedBytes;
				if (excessBytes < 0) {
					excessBytes = -excessBytes;
					memmove(g_frontendChatLogBuffer, &g_frontendChatLogBuffer[excessBytes],
							1024 - excessBytes);
					g_frontendChatLogUsedBytes -= excessBytes;
				}
				memcpy(&g_frontendChatLogBuffer[g_frontendChatLogUsedBytes], payload, packetSize);
				if (senderPlayerId == Net_GetLocalPlayerId()) {
					g_frontendChatLogBuffer[g_frontendChatLogUsedBytes] = 5;
				}
				g_frontendChatLogUsedBytes += packetSize;
				g_frontendChatLogBuffer[g_frontendChatLogUsedBytes] = '\n';
				++g_frontendChatLogUsedBytes;
				g_frontendChatLogBuffer[g_frontendChatLogUsedBytes] = '\0';
			}
			break;
		case NET_PACKET_PLAYER_READY:
			for (rosterIndex = 0; rosterIndex < 8; ++rosterIndex) {
				if (g_mpRoster[rosterIndex].playerId == senderPlayerId) {
					g_mpRosterReadyFlags[rosterIndex] = 1;
					break;
				}
			}
			break;
		case NET_PACKET_PLAYER_UNREADY:
			for (rosterIndex = 0; rosterIndex < 8; ++rosterIndex) {
				if (g_mpRoster[rosterIndex].playerId == senderPlayerId) {
					g_mpRosterReadyFlags[rosterIndex] = 0;
					break;
				}
			}
			break;
		case NET_PACKET_RETURN_TO_SETUP:
			g_skipFrontendEntryMovie = 1;
			break;
		case NET_PACKET_GAME_OPTIONS:
			/* The data that MissionSetup_BroadcastGameConfigPacket writes. */
			for (rosterIndex = 0; rosterIndex < 8; ++rosterIndex) {
				if (g_mpRoster[rosterIndex].playerId != 0 &&
					g_mpRoster[rosterIndex].playerId == Net_GetLocalPlayerId()) {
					break;
				}
			}
			if (rosterIndex < 8) {
				data = (const uint8_t*)payload;
				g_gameConfig.difficulty = data[0];
				g_gameConfig.collisions = data[1];
				g_gameConfig.inProgressJoin = data[3];
				g_gameConfig.craftSelection = data[4];
				g_gameConfig.locatePlayers = data[5];
				g_gameConfig.lastTeamTimeLimit = data[6];
				g_gameConfig.eachTeamOwnRegion = data[7];
				g_gameConfig.numberOfTeams = data[8];
				g_gameConfig.environment = data[9];
				g_gameConfig.asyncFlag = data[10];
				g_gameConfig.laps = data[11];
				g_gameConfig.initialDistance = data[12];
				g_gameConfig.serverUpdateRate = data[13];
				g_gameConfig.maxPoints = data[14];
				g_gameConfig.goalType = data[15];
				g_gameConfig.timeLimit = data[16];
				memcpy(&g_gameConfig.randomSeed, &data[17], sizeof(g_gameConfig.randomSeed));
#ifdef XWA_MODERN
				g_gameConfig.craftJumping = data[21];
				g_gameConfig.aiOpponents = data[22];
#endif
			}
			break;
		case NET_PACKET_BRIEFING_ENTERED:
			++g_frontendMissionOpcode99Count;
			break;
		case NET_PACKET_BRIEFING_COUNTDOWN:
		case NET_PACKET_LAUNCH_COUNTDOWN:
			g_frontendNetPacketArg0 = payload[0];
			break;
		case NET_PACKET_TEAM_RESERVATION:
		case NET_PACKET_BRIEFING_PLAYER_READY:
			g_frontendNetPacketArg0 = payload[0];
			g_frontendNetPacketArg1 = payload[1];
			break;
		case NET_PACKET_DRAGGED_PLAYER:
		case NET_PACKET_RELEASE_TEAM_RESERVATION:
		case NET_PACKET_BRIEFING_PLAYER_UNREADY:
			g_frontendNetPacketArg0 = payload[0];
			break;
		case NET_PACKET_PILOT_RATING:
			g_frontendNetPacketArg0 = payload[0];
			break;
		case 47:
		case 48:
		case 49:
		case 50:
		case 51:
			DebugPrintf((const char*)(payload - 1), senderPlayerId, packetSize);
			break;
		case NET_PACKET_SLOT:
			if (g_missionSetupRosterAuthoritative == 0) {
				memcpy(&g_combatSimSlots[payload[0]], &payload[1], sizeof(CombatSimSlot));
				MissionSetup_BroadcastStatePacket(0);
			}
			break;
		case NET_PACKET_SLOT_ALL_TEAMS:
			if (g_missionSetupRosterAuthoritative == 0) {
				slotIndex = payload[0];
				memcpy(&g_combatSimSlots[slotIndex], &payload[1], sizeof(CombatSimSlot));
				if (g_gameConfig.craftSelection == 2 && g_gameConfig.goalType != 0 &&
					g_pilotData.missionDirectoryId == MISSION_DIRECTORY_SKIRMISH) {
					slotsPerTeam = 16 / g_gameConfig.numberOfTeams;
					targetSlotIndex = slotIndex + slotsPerTeam;
					if (targetSlotIndex >= 16) {
						targetSlotIndex -= 16;
					}
					while (targetSlotIndex != slotIndex) {
						ownerPlayerId = g_combatSimSlots[targetSlotIndex].ownerPlayerId;
						fgIndex = g_combatSimSlots[targetSlotIndex].fgIndex;
						gunnerPlayerId = g_combatSimSlots[targetSlotIndex].gunnerPlayerId;
						memcpy(&g_combatSimSlots[targetSlotIndex], &payload[1], sizeof(CombatSimSlot));
						g_combatSimSlots[targetSlotIndex].ownerPlayerId = ownerPlayerId;
						g_combatSimSlots[targetSlotIndex].fgIndex = (int16_t)fgIndex;
						g_combatSimSlots[targetSlotIndex].gunnerPlayerId = gunnerPlayerId;
						targetSlotIndex += slotsPerTeam;
						if (targetSlotIndex >= 16) {
							targetSlotIndex -= 16;
						}
					}
				}
				MissionSetup_BroadcastStatePacket(0);
			}
			break;
		case NET_PACKET_SLOT_NAME:
			if (g_missionSetupRosterAuthoritative == 0) {
				memcpy(g_combatSimSlotNames[payload[0]], &payload[1], sizeof(g_combatSimSlotNames[0]));
				MissionSetup_BroadcastSkirmishMetadata();
			}
			break;
		case NET_PACKET_SKIRMISH_METADATA:
			memcpy(g_combatSimSlotNames, payload, sizeof(g_combatSimSlotNames));
			memcpy(g_combatSimSkirmishFileName, (const char*)payload + sizeof(g_combatSimSlotNames),
				   sizeof(g_combatSimSkirmishFileName));
			break;
		case NET_PACKET_TEAM_GOAL_TYPE:
			if (g_missionSetupRosterAuthoritative == 0) {
				g_gameConfig.teamGoals[payload[0]] = *(uint8_t*)&payload[1];
				MissionSetup_BroadcastStatePacket(0);
			}
			break;
		case NET_PACKET_GAME_FULL:
		case NET_PACKET_HOST_CANCELLED:
		case NET_PACKET_PLAYER_KICKED:
		case NET_PACKET_SESSION_CANCELLED:
		case NET_PACKET_VERSION_MISMATCH:
		case NET_PACKET_PASSWORD_REQUIRED:
		case NET_PACKET_ROSTER_LOCKED:
		case NET_PACKET_RETURN_TO_MISSION_SELECTION:
		case NET_PACKET_LAUNCH_MISSION:
		case NET_PACKET_MOVIE_SYNC:
			break;
		default:
			packetType = NET_PACKET_NONE;
			break;
	}
	return packetType;
}

// FUNCTION: XWA 0x56F2D0
int FrontendNet_UpdateAndDrawPanel(int frameCounter) {
	FrontendRect rect;
	FrontendRect lightRect;
	int cursorX;
	int cursorY;
	int panelY;
	int clicked;
	int messageLength;
	int slotIndex;
	int targetIndex;
	int lineCount;
	int firstLine;

	if (frameCounter == 0) {
		Keyboard_FlushCharBuffer();
		g_frontendChatScrollOffset = 0;
	}
	FrontendCursor_GetPos(&cursorX, &cursorY);
	if (g_frontendChatExpanded == 1) {
		panelY = 0;
		FrontImage_DrawSpriteTranslucent("chatbox", 5, panelY);
		FrontImage_DrawSprite("chatarm", 5, panelY);
	} else {
		/* Only the last two lines of the box are on the screen. */
		FrontImage_GetResourceRect("chatbox", &lightRect);
		panelY = lightRect.top - lightRect.bottom + 51;
		FrontImage_DrawSpriteTranslucent("chatbox", 5, panelY);
		FrontImage_DrawSprite("chatarm", 5, panelY);
	}

	FrontImage_GetResourceRect("chatarm", &rect);
	FrontendDraw_RectOffsetXY(&rect, 5, panelY);
	rect.top = rect.bottom - 13;
	rect.bottom = rect.top + 8;
	rect.left += 559;
	rect.right = rect.left + 8;
	if (g_frontendChatExpanded != 0) {
		clicked = FrontendButton_DrawSpriteHitTest(&rect, "sdropbtnup", "sdropbtndown",
												   FrontendString_Get(STR_SHRINK_CHAT_BOX), 15,
												   g_colorLightBlue, 102, "buttonsound");
		FrontImage_GetResourceRect("chatarm", &rect);
		FrontendDraw_RectOffsetXY(&rect, 5, panelY);
		FrontImage_GetResourceRect("chatlight", &lightRect);
		FrontendDraw_RectOffsetXY(&lightRect, rect.left + 533, rect.bottom - 14);
		clicked |= FrontendButton_DrawSpriteHitTest(&lightRect, "chatlight", "chatlight",
													FrontendString_Get(STR_SHRINK_CHAT_BOX), 15,
													g_colorLightBlue, 103, "buttonsound");
	} else {
		clicked = FrontendButton_DrawSpriteHitTest(&rect, "sdropbtnup", "sdropbtndown",
												   FrontendString_Get(STR_EXPAND_CHAT_BOX), 15,
												   g_colorLightBlue, 102, "buttonsound");
		FrontImage_GetResourceRect("chatarm", &rect);
		FrontendDraw_RectOffsetXY(&rect, 5, panelY);
		FrontImage_GetResourceRect("chatlight", &lightRect);
		FrontendDraw_RectOffsetXY(&lightRect, rect.left + 533, rect.bottom - 14);
		clicked |= FrontendButton_DrawSpriteHitTest(&lightRect, g_emptyString, g_emptyString,
													FrontendString_Get(STR_EXPAND_CHAT_BOX), 15,
													g_colorLightBlue, 103, "buttonsound");
	}
	if (clicked) {
		g_frontendChatExpanded ^= 1;
		g_frontendChatScrollOffset = 0;
		FrontendMouse_ClearClicks();
	}

	if (g_frontendChatTeamOnly == 0) {
		FrontImage_GetResourceRect("chatarm", &rect);
		FrontendDraw_RectOffsetXY(&rect, 5, panelY);
		rect.top = rect.bottom - 16;
		rect.bottom = rect.top + 12;
		rect.left += 124;
		rect.right = rect.left + 12;
		FrontendText_DrawCentered(10, FrontendString_Get(STR_CHAT_TEAM), &rect, g_colorPaleBlue);
		clicked = FrontendButton_DrawSimpleSpriteHitTest(&rect, g_emptyString, g_emptyString,
														 FrontendString_Get(STR_TEAM), 15, g_colorLightBlue,
														 106, "buttonsound");
		FrontImage_GetResourceRect("chatlight", &lightRect);
		FrontendDraw_RectOffsetXY(&lightRect, rect.left + 14, rect.top + 2);
		clicked |= FrontendButton_DrawSpriteHitTest(&lightRect, g_emptyString, g_emptyString,
													FrontendString_Get(STR_TEAM), 15, g_colorLightBlue, 107,
													"buttonsound");
		if (clicked) {
			g_frontendChatTeamOnly = 1;
			DebugPrintf(NULL, 0);
		}
		FrontImage_GetResourceRect("chatarm", &rect);
		FrontendDraw_RectOffsetXY(&rect, 5, panelY);
		rect.top = rect.bottom - 16;
		rect.bottom = rect.top + 12;
		rect.left += 72;
		rect.right = rect.left + 12;
		FrontendText_DrawCentered(10, FrontendString_Get(STR_CHAT_ALL), &rect, g_colorGreen);
		FrontendButton_DrawSpriteAtOriginWithTooltip(&rect, g_emptyString, FrontendString_Get(STR_ALL), 15,
													 g_colorLightBlue);
		FrontImage_GetResourceRect("chatlight", &lightRect);
		FrontendDraw_RectOffsetXY(&lightRect, rect.left + 15, rect.top + 2);
		FrontendButton_DrawSpriteAndTooltip(&lightRect, "chatlight", FrontendString_Get(STR_ALL), 15,
											g_colorLightBlue);
	} else {
		FrontImage_GetResourceRect("chatarm", &rect);
		FrontendDraw_RectOffsetXY(&rect, 5, panelY);
		rect.top = rect.bottom - 16;
		rect.bottom = rect.top + 12;
		rect.left += 72;
		rect.right = rect.left + 12;
		FrontendText_DrawCentered(10, FrontendString_Get(STR_CHAT_ALL), &rect, g_colorPaleBlue);
		clicked = FrontendButton_DrawSimpleSpriteHitTest(&rect, g_emptyString, g_emptyString,
														 FrontendString_Get(STR_ALL), 15, g_colorLightBlue,
														 104, "buttonsound");
		FrontImage_GetResourceRect("chatlight", &lightRect);
		FrontendDraw_RectOffsetXY(&lightRect, rect.left + 15, rect.top + 2);
		clicked |= FrontendButton_DrawSpriteHitTest(&lightRect, g_emptyString, g_emptyString,
													FrontendString_Get(STR_ALL), 15, g_colorLightBlue, 105,
													"buttonsound");
		if (clicked) {
			g_frontendChatTeamOnly = 0;
			DebugPrintf(NULL, 2);
		}
		FrontImage_GetResourceRect("chatarm", &rect);
		FrontendDraw_RectOffsetXY(&rect, 5, panelY);
		rect.top = rect.bottom - 16;
		rect.bottom = rect.top + 12;
		rect.left += 124;
		rect.right = rect.left + 12;
		FrontendText_DrawCentered(10, FrontendString_Get(STR_CHAT_TEAM), &rect, g_colorGreen);
		FrontendButton_DrawSpriteAtOriginWithTooltip(&rect, g_emptyString, FrontendString_Get(STR_TEAM), 15,
													 g_colorLightBlue);
		FrontImage_GetResourceRect("chatlight", &lightRect);
		FrontendDraw_RectOffsetXY(&lightRect, rect.left + 14, rect.top + 2);
		FrontendButton_DrawSpriteAndTooltip(&lightRect, "chatlight", FrontendString_Get(STR_TEAM), 15,
											g_colorLightBlue);
	}

	if (Keyboard_IsKeyDown(0x70) && (frameCounter & 1)) {
#ifdef XWA_MODERN
		DebugPrintf(NULL);
#else
		DebugPrintf();
#endif
	}

	if (g_frontendChatExpanded != 0) {
		FrontendDraw_RectAssign(&rect, 67, 240, 560, 256);
	} else {
		FrontendDraw_RectAssign(&rect, 67, 24, 560, 40);
	}
	if (FrontendText_DrawEditableField(&rect, g_frontendChatInputBuffer, 100, 0, 10, NULL) &&
		g_frontendChatInputBuffer[0] != '\0' && g_frontendChatInputBuffer[0] != '$') {
		g_frontendNetPacketScratch.packetType = NET_PACKET_CHAT;
		/* The bytes 1 to 4 are colour codes for the name and the message. */
		if (Net_IsPlayerReady(Net_GetLocalPlayerId())) {
			if (g_frontendChatTeamOnly == 1) {
				g_frontendScratchBuffer[0] = 2;
			} else {
				g_frontendScratchBuffer[0] = 3;
			}
		} else {
			g_frontendScratchBuffer[0] = 1;
		}
		g_frontendScratchBuffer[1] = '\0';
		strcat(g_frontendScratchBuffer, g_pilotData.name);
		strcat(g_frontendScratchBuffer, ": ");
		messageLength = strlen(g_frontendScratchBuffer);
		g_frontendScratchBuffer[messageLength] = 4;
		g_frontendScratchBuffer[messageLength + 1] = '\0';
		strcat(g_frontendScratchBuffer, g_frontendChatInputBuffer);
		memcpy(g_frontendNetPacketScratch.payload, g_frontendScratchBuffer, strlen(g_frontendScratchBuffer));
		if (g_frontendChatTeamOnly != 0) {
			for (slotIndex = 0; slotIndex < 16; ++slotIndex) {
				if (g_combatSimSlots[slotIndex].ownerPlayerId == Net_GetLocalPlayerId()) {
					break;
				}
			}
			if (slotIndex != 16) {
				for (targetIndex = 0; targetIndex < 16; ++targetIndex) {
					if (g_combatSimSlots[targetIndex].ownerPlayerId != 0 &&
						g_frontendMission->flightGroups[g_combatSimSlots[targetIndex].fgIndex].team ==
							g_frontendMission->flightGroups[g_combatSimSlots[slotIndex].fgIndex].team) {
						Net_SendPacketAndFlush(g_combatSimSlots[targetIndex].ownerPlayerId,
											   &g_frontendNetPacketScratch,
											   strlen(g_frontendScratchBuffer) + 4);
					}
				}
			} else {
				Net_SendPacketAndFlush(0, &g_frontendNetPacketScratch, strlen(g_frontendScratchBuffer) + 4);
			}
		} else {
			Net_SendPacketAndFlush(0, &g_frontendNetPacketScratch, strlen(g_frontendScratchBuffer) + 4);
		}
		memset(g_frontendChatInputBuffer, 0, sizeof(g_frontendChatInputBuffer));
	}

	if (g_frontendChatExpanded != 0) {
		FrontendDraw_RectAssign(&rect, 67, 0, 570, 240);
		lineCount = FrontendText_DrawWrappedClipped(10, g_frontendChatLogBuffer, &rect, 0xFFFF, 2, 1024);
		if (lineCount > 20) {
			firstLine = lineCount - 20;
		} else {
			firstLine = 0;
		}
		if (firstLine > 0) {
			++firstLine;
			if (firstLine == g_frontendChatScrollOffset) {
				--g_frontendChatScrollOffset;
			}
			if (g_frontendChatExpanded != 0) {
				FrontendDraw_RectAssign(&rect, 570, 0, 589, 240);
			} else {
				FrontendDraw_RectAssign(&rect, 580, 0, 589, 27);
			}
			g_frontendChatScrollOffset =
				firstLine -
				FrontendScrollbar_Draw(&rect, firstLine - g_frontendChatScrollOffset - 1, firstLine, 0, 5,
									   g_colorNavy, 7) -
				1;
		}
		FrontendDraw_RectAssign(&rect, 67, 0, 570, 240);
		return FrontendText_DrawWrappedClipped(10, g_frontendChatLogBuffer, &rect, 0xFFFF, 2,
											   firstLine - g_frontendChatScrollOffset - 1);
	} else {
		FrontendDraw_RectAssign(&rect, 67, 0, 570, 24);
		lineCount = FrontendText_DrawWrappedClipped(10, g_frontendChatLogBuffer, &rect, 0xFFFF, 2, 1024);
		if (lineCount > 2) {
			firstLine = lineCount - 2;
		} else {
			firstLine = 0;
		}
		FrontendDraw_RectAssign(&rect, 67, 0, 570, 24);
		return FrontendText_DrawWrappedClipped(10, g_frontendChatLogBuffer, &rect, 0xFFFF, 2, firstLine);
	}
}

// FUNCTION: XWA 0x56FD20
int FrontendNet_ConnectToSelectedGameScreen(int frameCounter) {
	uint16_t port;
	char localPlayerInfo[2];
	NetSerialPortSettings serialSettings;
	FrontendRect rect;
	int hostPlayerId;

	if (frameCounter == 0) {
		Net_ClearPlayerReadyFlags();
		if (g_frontendChatLogBuffer != NULL) {
			memset(g_frontendChatLogBuffer, 0, 1024);
			g_frontendChatLogUsedBytes = 0;
		}
		g_frontendNetSelectedSessionIdx = -1;
		g_missionSetupRosterAuthoritative = 0;
		if (g_briefingText == NULL) {
			g_briefingText = (char*)Mem_Alloc(0x1000);
		}
		FrontImage_RegisterResourceDefault("frontres\\combat\\multiplayer.bmp", "background");
		FrontImage_DrawSpriteOpaque("background", 0, 0);
		FrontendDisplay_LockOffscreenSurface();
		FrontImage_DrawSpriteOpaque("background", 0, 0);
		FrontendDraw_RectAssign(&rect, 65, 60, 575, 420);
		FrontendText_DrawCentered(15, FrontendString_Get(STR_CONNECTING), &rect, g_colorLightBlue);
		FrontendDisplay_UnlockOffscreenSurface(1);
		FrontendText_ResetGlyphScratch();
	} else if (frameCounter > 0 && frameCounter < 5) {
		FrontendCursor_Hide();
		switch (g_gameConfig.networkType) {
			case NET_TRANSPORT_MODEM:
			case NET_TRANSPORT_SERIAL:
				FrontendDraw_RectAssign(&rect, 65, 400, 575, 420);
				FrontendText_DrawCentered(12, FrontendString_Get(STR_PRESS_ALT_F4_TO_CANCEL), &rect,
										  g_colorRed);
				FrontendDraw_RectAssign(&rect, 65, 60, 575, 80);
				FrontendText_DrawCentered(12, FrontendString_Get(STR_PRESS_ALT_F4_TO_CANCEL), &rect,
										  g_colorRed);
				break;
			case NET_TRANSPORT_TCPIP:
				FrontendDraw_RectAssign(&rect, 65, 400, 575, 420);
				FrontendText_DrawCentered(12, FrontendString_Get(STR_IF_CONNECTION_FAILS), &rect, g_colorRed);
				FrontendDraw_RectAssign(&rect, 65, 60, 575, 80);
				FrontendText_DrawCentered(12, FrontendString_Get(STR_IF_CONNECTION_FAILS), &rect, g_colorRed);
				break;
		}
		if (frameCounter == 4) {
			FrontendDisplay_DisableOffscreenRestore();
		}
	} else if (frameCounter == 5) {
		switch (g_gameConfig.networkType) {
			case NET_TRANSPORT_MODEM:
			case NET_TRANSPORT_SERIAL:
				FrontendDraw_RectAssign(&rect, 65, 400, 575, 420);
				FrontendText_DrawCentered(12, FrontendString_Get(STR_PRESS_ALT_F4_TO_CANCEL), &rect,
										  g_colorRed);
				FrontendDraw_RectAssign(&rect, 65, 60, 575, 80);
				FrontendText_DrawCentered(12, FrontendString_Get(STR_PRESS_ALT_F4_TO_CANCEL), &rect,
										  g_colorRed);
				break;
			case NET_TRANSPORT_TCPIP:
				FrontendDraw_RectAssign(&rect, 65, 400, 575, 420);
				FrontendText_DrawCentered(12, FrontendString_Get(STR_IF_CONNECTION_FAILS), &rect, g_colorRed);
				FrontendDraw_RectAssign(&rect, 65, 60, 575, 80);
				FrontendText_DrawCentered(12, FrontendString_Get(STR_IF_CONNECTION_FAILS), &rect, g_colorRed);
				break;
		}
		g_missionSetupIsHost = 0;
		Net_ShutdownDirectPlaySession();
		switch (g_gameConfig.networkType) {
			case NET_TRANSPORT_IPX:
			case NET_TRANSPORT_SERIAL:
				g_frontendScratchBuffer[0] = '\0';
				break;
			case NET_TRANSPORT_TCPIP:
				FrontendDisplay_FlipDirectDrawToGDISurface();
				FrontendDraw_RectAssign(&rect, 65, 60, 575, 420);
				strcpy(g_frontendScratchBuffer, g_gameConfig.ipAddress);
				break;
			case NET_TRANSPORT_MODEM:
				strcpy(g_frontendScratchBuffer, g_gameConfig.phoneNumber);
				break;
		}
		localPlayerInfo[0] = (char)(g_pilotData.pilotRating + 1);
		localPlayerInfo[1] = '\0';
		FrontendDisplay_UnlockBackBuffer();
		FrontendCursor_ShowOsCursor();
		g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
		switch (g_gameConfig.networkType) {
			case NET_TRANSPORT_IPX:
				break;
			case NET_TRANSPORT_TCPIP:
				if (g_gameConfig.firewall != 0) {
					port = (uint16_t)(g_gameConfig.portNumber - 32436);
					Net_SetNetworkPort(&port);
				} else {
					port = 0;
					Net_SetNetworkPort(&port);
				}
				break;
			case NET_TRANSPORT_MODEM:
				Net_SetSelectedModemDevice(g_gameConfig.curModem);
				break;
			case NET_TRANSPORT_SERIAL:
				serialSettings.comPort = g_gameConfig.comPort;
				serialSettings.baudRate = g_gameConfig.baudRate;
				serialSettings.stopBits = g_gameConfig.stopBits;
				serialSettings.parity = g_gameConfig.parity;
				serialSettings.flowControl = g_gameConfig.flowControl;
				Net_SetSerialPortSettings(&serialSettings);
				break;
		}
		if (Net_StartNetworkSession(g_frontendNetXwaDirectPlayAppGuid, localPlayerInfo, g_pilotData.name,
									g_missionSetupIsHost, g_frontendNetSessionList[0].gameName,
									(NetworkTransportType)g_gameConfig.networkType, 0, 1,
									g_frontendScratchBuffer, NULL)) {
			hostPlayerId = Net_GetHostPlayerId();
			g_frontendNetPacketScratch.packetType = NET_PACKET_JOIN_REQUEST;
			*(uint32_t*)g_frontendNetPacketScratch.payload = FRONTEND_NET_VERSION;
			memcpy(&g_frontendNetPacketScratch.payload[4], g_gameConfig.password,
				   sizeof(g_gameConfig.password));
			Net_SendPacketAndFlush(hostPlayerId, &g_frontendNetPacketScratch, 24);
			FrontendScreen_SetCallbacks(FrontendNet_AccessAllianceNetworkScreen, NULL);
		} else {
			g_frontendMissionSessionMode = FRONTEND_MISSION_SESSION_SINGLEPLAYER;
			g_skipFrontendEntryMovie = 1;
			FrontendScreen_SetCallbacks(MultiplayerSetup_Update, MultiplayerSetup_Exit);
		}
		FrontendDisplay_UnlockBackBuffer();
		switch (g_gameConfig.networkType) {
			case NET_TRANSPORT_TCPIP:
				FrontendDraw_RectAssign(&rect, 65, 60, 575, 420);
				break;
		}
		FrontendCursor_HideOsCursor();
		g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
		FrontendCursor_Show();
		FrontendDisplay_EnableOffscreenRestore();
		if (g_frontendMissionSessionMode == FRONTEND_MISSION_SESSION_SINGLEPLAYER) {
			FrontendDialog_ShowConfirmDialog(NULL, FrontendString_Get(STR_CONNECT_FAILED1), NULL,
											 FrontendString_Get(STR_OKAY), NULL);
		}
	}
	return 0;
}

// FUNCTION: XWA 0x570310
int FrontendNet_DrawJoinGameSidebarsAndQueryAll(void) {
	char rightBarName[32] = "rightbar3";
	FrontendRect rect;
	FrontendRect leftBarRect;
	FrontendRect rightBarRect;
	int cursorX;
	int cursorY;

	rightBarName[8] = (char)(g_frontendRightBarPanelIndex + '0');
	FrontImage_GetResourceRect("leftbar1", &leftBarRect);
	FrontImage_GetResourceRect(rightBarName, &rightBarRect);
	if (g_frontendRightBarAnimState == 0) {
		FrontImage_DrawSprite(rightBarName, rightBarRect.left - rightBarRect.right + 639,
							  rightBarRect.top - rightBarRect.bottom + 479);
		FrontImage_AdvanceSpriteFrame(rightBarName, 1);
		if (FrontImage_GetSpriteFrame(rightBarName) == 9) {
			g_frontendRightBarAnimState = 1;
		}
	} else if (g_frontendRightBarAnimState == 1) {
		FrontImage_DrawSprite(rightBarName, rightBarRect.left - rightBarRect.right + 639,
							  rightBarRect.top - rightBarRect.bottom + 479);
	} else if (g_frontendRightBarAnimState == 2) {
		FrontImage_DrawSprite(rightBarName, rightBarRect.left - rightBarRect.right + 639,
							  rightBarRect.top - rightBarRect.bottom + 479);
		FrontImage_AdvanceSpriteFrame(rightBarName, 1);
		if (!FrontImage_GetSpriteFrame(rightBarName)) {
			g_frontendRightBarAnimState = 3;
		}
	} else if (g_frontendRightBarAnimState == 4) {
		FrontImage_DrawSprite(rightBarName, rightBarRect.left - rightBarRect.right + 639,
							  rightBarRect.top - rightBarRect.bottom + 479);
		FrontImage_AdvanceSpriteFrame(rightBarName, 1);
		if (!FrontImage_GetSpriteFrame(rightBarName)) {
			g_frontendRightBarAnimState = 0;
			g_frontendRightBarPanelIndex = 2;
			FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
		}
	} else if (g_frontendRightBarAnimState == 5) {
		FrontImage_DrawSprite(rightBarName, rightBarRect.left - rightBarRect.right + 639,
							  rightBarRect.top - rightBarRect.bottom + 479);
		FrontImage_AdvanceSpriteFrame(rightBarName, 1);
		if (!FrontImage_GetSpriteFrame(rightBarName)) {
			g_frontendRightBarAnimState = 0;
			g_frontendRightBarPanelIndex = 1;
			FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
		}
	}

	if (g_frontendLeftBarAnimState == 0) {
		FrontImage_DrawSprite("leftbar1", 0, leftBarRect.top - leftBarRect.bottom + 479);
		FrontImage_AdvanceSpriteFrame("leftbar1", 1);
		if (FrontImage_GetSpriteFrame("leftbar1") == 9) {
			g_frontendLeftBarAnimState = 1;
		}
	} else if (g_frontendLeftBarAnimState == 1) {
		FrontImage_DrawSprite("leftbar1", 0, leftBarRect.top - leftBarRect.bottom + 479);
		FrontendDraw_RectCopy(&rect, &g_frontendSidebarButtonRects[0]);
		FrontendCursor_GetPos(&cursorX, &cursorY);
		if (FrontendButton_DrawSpriteWithHoverText(&rect, "queryall", "queryall",
												   (void*)FrontendString_Get(STR_QUERY_ALL_GAMES),
												   g_colorPaleBlue, g_colorLightBlue, 11, "jewelsound")) {
			FrontendNet_ProbeAllSessions();
		}
		return 1;
	} else if (g_frontendLeftBarAnimState == 2) {
		FrontImage_DrawSprite("leftbar1", 0, leftBarRect.top - leftBarRect.bottom + 479);
		FrontImage_AdvanceSpriteFrame("leftbar1", 1);
		if (!FrontImage_GetSpriteFrame("leftbar1")) {
			g_frontendLeftBarAnimState = 3;
		}
	}
	return 0;
}

// FUNCTION: XWA 0x5706D0
int FrontendNet_MakeSessionGuidKey(NetSessionGuid sessionGuid) {
	return (sessionGuid.data2 << 16) + sessionGuid.data4[1] + sessionGuid.data1 + sessionGuid.data4[0] +
		   sessionGuid.data3;
}

// FUNCTION: XWA 0x570700
int FrontendNet_RefreshSessionList(void) {
#ifdef XWA_MODERN
	/* The lobby server gives the complete list, with the details of each game. */
	g_frontendNetSessionCount =
		XwaNetworkBrowser_ReadList(g_frontendNetSessionList, 32, &g_frontendNetSelectedSessionIdx);
	/* The list shows 6 games. Show the last ones when the games at the scroll position are gone. */
	if (g_frontendNetSessionCount <= 6) {
		g_frontendNetSessionListScrollOffset = 0;
	} else if (g_frontendNetSessionListScrollOffset >= g_frontendNetSessionCount) {
		g_frontendNetSessionListScrollOffset = g_frontendNetSessionCount - 6;
	}
	if (g_frontendNetSelectedSessionIdx != -1) {
		FrontendNet_ProbeSessionByIndex(g_frontendNetSelectedSessionIdx);
	} else {
		memset(g_frontendNetSelectedGameName, 0, sizeof(g_frontendNetSelectedGameName));
		memset(g_briefingText, 0, 0x1000);
	}
	return g_frontendNetSessionCount;
#else
	NetSessionEnumEntry foundSessions[32];
	unsigned int foundCount;
	unsigned int foundIndex;
	unsigned int sessionIndex;
	unsigned int nextIndex;
	int sessionKey;
	int foundKey;
	int hasNewSession;

	hasNewSession = 0;
	if (g_frontendNetSelectedSessionIdx != -1) {
		return 0;
	}

	foundCount = Net_EnumerateAppSessions(g_frontendNetXwaDirectPlayAppGuid, foundSessions, 32,
										  (NetworkTransportType)g_gameConfig.networkType);
	for (sessionIndex = 0; sessionIndex < (unsigned int)g_frontendNetSessionCount; ++sessionIndex) {
		sessionKey = FrontendNet_MakeSessionGuidKey(g_frontendNetSessionList[sessionIndex].sessionGuid);
		if (sessionKey != 0) {
			for (foundIndex = 0; foundIndex < foundCount; ++foundIndex) {
				foundKey = FrontendNet_MakeSessionGuidKey(foundSessions[foundIndex].sessionGuid);
				if (foundKey != 0 && sessionKey == foundKey) {
					memset(&foundSessions[foundIndex].sessionGuid, 0, sizeof(NetSessionGuid));
					break;
				}
			}
			if (foundIndex == foundCount) {
				memset(&g_frontendNetSessionList[sessionIndex], 0, sizeof(FrontendNetSessionEntry));
			}
		}
	}

	for (foundIndex = 0; foundIndex < foundCount; ++foundIndex) {
		if (FrontendNet_MakeSessionGuidKey(foundSessions[foundIndex].sessionGuid) != 0) {
			strcpy(g_frontendNetSessionList[g_frontendNetSessionCount].gameName,
				   foundSessions[foundIndex].sessionName);
			g_frontendNetSessionList[g_frontendNetSessionCount].sessionGuid =
				foundSessions[foundIndex].sessionGuid;
			/* 9 means that the host has not said yet how many players it needs. */
			g_frontendNetSessionList[g_frontendNetSessionCount].playersNeeded = 9;
			g_frontendNetSessionList[g_frontendNetSessionCount].lastQueryTick = 0;
			g_frontendNetSessionList[g_frontendNetSessionCount].version = FRONTEND_NET_VERSION;
			g_frontendNetSessionList[g_frontendNetSessionCount].passwordRequired = 0;
			++g_frontendNetSessionCount;
			hasNewSession = 1;
		}
	}
	if (hasNewSession && g_gameConfig.sfxDatapadEnabled) {
		FrontendSound_PlayUISound("newpsound", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
	}

	for (sessionIndex = 0; sessionIndex < (unsigned int)g_frontendNetSessionCount; ++sessionIndex) {
		if (FrontendNet_MakeSessionGuidKey(g_frontendNetSessionList[sessionIndex].sessionGuid) == 0) {
			for (nextIndex = sessionIndex + 1; nextIndex < (unsigned int)g_frontendNetSessionCount;
				 ++nextIndex) {
				if (FrontendNet_MakeSessionGuidKey(g_frontendNetSessionList[nextIndex].sessionGuid) != 0) {
					memcpy(&g_frontendNetSessionList[sessionIndex], &g_frontendNetSessionList[nextIndex],
						   sizeof(FrontendNetSessionEntry));
					memset(&g_frontendNetSessionList[nextIndex], 0, sizeof(FrontendNetSessionEntry));
					break;
				}
			}
		}
	}

	g_frontendNetSessionCount = 0;
	while ((unsigned int)g_frontendNetSessionCount < 32) {
		if (FrontendNet_MakeSessionGuidKey(g_frontendNetSessionList[g_frontendNetSessionCount].sessionGuid) ==
			0) {
			break;
		}
		++g_frontendNetSessionCount;
	}
	FrontendNet_SortSessions();
	return g_frontendNetSessionCount;
#endif
}

// FUNCTION: XWA 0x570A70
int FrontendNet_CompareSessionListEntries(const FrontendNetSessionEntry* lhs,
										  const FrontendNetSessionEntry* rhs) {
	int result;

	result = (rhs->version == FRONTEND_NET_VERSION) - (lhs->version == FRONTEND_NET_VERSION);
	if (result == 0) {
		result = (rhs->queryState == 0) - (lhs->queryState == 0);
		if (result == 0) {
			result = (rhs->playersNeeded > 0) - (lhs->playersNeeded > 0);
			if (result == 0) {
				result = strcmp(lhs->gameName, rhs->gameName);
			}
		}
	}
	return result;
}

// FUNCTION: XWA 0x570B10
int FrontendNet_SortSessions(void) {
	int selectedKey;
	unsigned int sessionIndex;

	if (g_frontendNetSessionCount == 0) {
		return -1;
	}
	if (g_frontendNetSelectedSessionIdx != -1) {
		selectedKey = FrontendNet_MakeSessionGuidKey(
			g_frontendNetSessionList[g_frontendNetSelectedSessionIdx].sessionGuid);
	}
	qsort(g_frontendNetSessionList, g_frontendNetSessionCount, sizeof(FrontendNetSessionEntry),
		  (int (*)(const void*, const void*))FrontendNet_CompareSessionListEntries);
	if (g_frontendNetSelectedSessionIdx != -1) {
		for (sessionIndex = 0; sessionIndex < (unsigned int)g_frontendNetSessionCount; ++sessionIndex) {
			if (FrontendNet_MakeSessionGuidKey(g_frontendNetSessionList[sessionIndex].sessionGuid) ==
				selectedKey) {
				g_frontendNetSelectedSessionIdx = sessionIndex;
				break;
			}
		}
		if (sessionIndex == (unsigned int)g_frontendNetSessionCount) {
			g_frontendNetSelectedSessionIdx = -1;
			memset(g_frontendNetSelectedGameName, 0, sizeof(g_frontendNetSelectedGameName));
			memset(g_briefingText, 0, 0x1000);
			Net_ShutdownDirectPlaySession();
		}
	}
	return g_frontendNetSelectedSessionIdx;
}

// FUNCTION: XWA 0x570C20
int FrontendNet_ProbeAllSessions(void) {
#ifdef XWA_MODERN
	XwaNetworkBrowser_Refresh();
	return g_frontendNetSessionCount;
#else
	int sessionIndex;

	g_frontendNetSelectedSessionIdx = -1;
	g_frontendNetProbeResponseType = 0;
	memset(g_frontendNetSelectedGameName, 0, sizeof(g_frontendNetSelectedGameName));
	memset(g_briefingText, 0, 0x1000);
	Net_ShutdownDirectPlaySession();
	FrontendNet_RefreshSessionList();
	for (sessionIndex = 0; sessionIndex < g_frontendNetSessionCount; ++sessionIndex) {
		FrontendNet_ProbeSessionByIndex(sessionIndex);
	}
	Net_ShutdownDirectPlaySession();
	FrontendNet_SortSessions();
	return g_frontendNetSessionCount;
#endif
}

// FUNCTION: XWA 0x570C90
int FrontendNet_ProbeSessionByIndex(int sessionIdx) {
#ifdef XWA_MODERN
	/* The port shows what the lobby server knows. The Join button connects. */
	strcpy(g_frontendNetSelectedGameName, g_frontendNetSessionList[sessionIdx].gameName);
	return XwaNetworkBrowser_ShowGame(&g_frontendNetSessionList[sessionIdx].sessionGuid);
#else
	uint16_t port;
	char localPlayerInfo[2];
	NetSerialPortSettings serialSettings;
	unsigned int startTick;
	unsigned int now;
	int hostPlayerId;
	int packetType;

	Net_ShutdownDirectPlaySession();
	strcpy(g_frontendNetSelectedGameName, g_frontendNetSessionList[sessionIdx].gameName);
	switch (g_gameConfig.networkType) {
		case NET_TRANSPORT_IPX:
			g_frontendScratchBuffer[0] = '\0';
			break;
		case NET_TRANSPORT_TCPIP:
			strcpy(g_frontendScratchBuffer, g_gameConfig.ipAddress);
			break;
		case NET_TRANSPORT_MODEM:
			strcpy(g_frontendScratchBuffer, g_gameConfig.phoneNumber);
			break;
	}
	switch (g_gameConfig.networkType) {
		case NET_TRANSPORT_IPX:
			break;
		case NET_TRANSPORT_TCPIP:
			if (g_gameConfig.firewall != 0) {
				port = (uint16_t)(g_gameConfig.portNumber - 32436);
				Net_SetNetworkPort(&port);
			} else {
				port = 0;
				Net_SetNetworkPort(&port);
			}
			break;
		case NET_TRANSPORT_MODEM:
			Net_SetSelectedModemDevice(g_gameConfig.curModem);
			break;
		case NET_TRANSPORT_SERIAL:
			serialSettings.comPort = g_gameConfig.comPort;
			serialSettings.baudRate = g_gameConfig.baudRate;
			serialSettings.stopBits = g_gameConfig.stopBits;
			serialSettings.parity = g_gameConfig.parity;
			serialSettings.flowControl = g_gameConfig.flowControl;
			Net_SetSerialPortSettings(&serialSettings);
			break;
	}

	localPlayerInfo[0] = (char)(g_pilotData.pilotRating + 1);
	localPlayerInfo[1] = '\0';
	if (!Net_StartNetworkSession(
			g_frontendNetXwaDirectPlayAppGuid, localPlayerInfo, g_pilotData.name, 0,
			g_frontendNetSelectedGameName, (NetworkTransportType)g_gameConfig.networkType, 0, 1,
			g_frontendScratchBuffer, (const GUID*)&g_frontendNetSessionList[sessionIdx].sessionGuid)) {
		if (g_frontendNetSelectedSessionIdx != -1) {
			g_frontendNetSelectedSessionIdx = -1;
			g_frontendNetProbeResponseType = 0;
			memset(g_frontendNetSelectedGameName, 0, sizeof(g_frontendNetSelectedGameName));
			memset(g_briefingText, 0, 0x1000);
			FrontendNet_RefreshSessionList();
		}
		g_frontendNetSessionList[sessionIdx].playersNeeded = 0;
		g_frontendNetSessionList[sessionIdx].lastQueryTick = GetTickCount();
		g_frontendNetSessionList[sessionIdx].version = 0;
		g_frontendNetSessionList[sessionIdx].passwordRequired = 0;
		g_frontendNetSessionList[sessionIdx].queryState = 0;
		return 0;
	}

	hostPlayerId = Net_GetHostPlayerId();
	g_frontendNetPacketScratch.packetType = NET_PACKET_PROBE_REQUEST;
	Net_SendPacketAndFlush(hostPlayerId, &g_frontendNetPacketScratch, 4);
	if (g_frontendNetSelectedSessionIdx != -1 && sessionIdx == g_frontendNetSelectedSessionIdx) {
		g_frontendNetPacketScratch.packetType = NET_PACKET_CHAT_SYNC_REQUEST;
		Net_SendPacketAndFlush(hostPlayerId, &g_frontendNetPacketScratch, 4);
	}
	g_frontendNetProbePlayersNeeded = 0;
	g_frontendNetProbeResponseType = 0;
	/* Wait for the host's answer. The time is only checked when no packet is left. */
	startTick = now = GetTickCount();
	while (now - startTick < 2000) {
		while (1) {
			now = GetTickCount();
			packetType = FrontendNet_ProcessNetworkPackets();
			if (packetType == NET_PACKET_NONE) {
				break;
			}
			if (packetType == NET_PACKET_FRONTEND_GAME_STARTED || packetType == NET_PACKET_PROBE_RESPONSE) {
				goto answered;
			}
			if (packetType == NET_PACKET_STATE && g_frontendNetSelectedSessionIdx != -1 &&
				sessionIdx == g_frontendNetSelectedSessionIdx) {
				MissionSetup_LoadMissionList((MissionDirectoryId)g_pilotData.missionDirectoryId);
				MissionSetup_LoadMissionDescText(g_briefingText);
				if (g_missionList != NULL) {
					for (g_selectedMissionListIndex = 0;
						 (unsigned int)g_selectedMissionListIndex < (unsigned int)g_missionCount;
						 ++g_selectedMissionListIndex) {
						if (g_missionList[g_selectedMissionListIndex].missionIdx ==
							g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId]) {
							break;
						}
					}
				}
				g_frontendFirstVisibleLine = 0;
			}
		}
	}

answered:
	if (packetType == NET_PACKET_FRONTEND_GAME_STARTED) {
		g_frontendNetSessionList[sessionIdx].lastQueryTick = GetTickCount();
		g_frontendNetSessionList[sessionIdx].playersNeeded = g_frontendNetProbePlayersNeeded;
		g_frontendNetSessionList[sessionIdx].version = g_frontendNetProbeVersion;
		g_frontendNetSessionList[sessionIdx].passwordRequired = (uint8_t)g_frontendNetProbePasswordRequired;
		g_frontendNetSessionList[sessionIdx].queryState = 1;
	} else if (packetType == NET_PACKET_PROBE_RESPONSE) {
		g_frontendNetSessionList[sessionIdx].lastQueryTick = GetTickCount();
		g_frontendNetSessionList[sessionIdx].playersNeeded = g_frontendNetProbePlayersNeeded;
		g_frontendNetSessionList[sessionIdx].version = g_frontendNetProbeVersion;
		g_frontendNetSessionList[sessionIdx].passwordRequired = (uint8_t)g_frontendNetProbePasswordRequired;
		g_frontendNetSessionList[sessionIdx].queryState = 0;
	} else {
		g_frontendNetSessionList[sessionIdx].lastQueryTick = GetTickCount();
		g_frontendNetSessionList[sessionIdx].playersNeeded = 0;
		g_frontendNetSessionList[sessionIdx].version = 0;
		g_frontendNetSessionList[sessionIdx].passwordRequired = 0;
		g_frontendNetSessionList[sessionIdx].queryState = 0;
	}
	return 1;
#endif
}

// FUNCTION: XWA 0x57E850
int MpRoster_CompactActiveEntries(void) {
	unsigned int emptyIndex;
	unsigned int activeIndex;

	for (emptyIndex = 0; emptyIndex < 8; ++emptyIndex) {
		if (g_mpRoster[emptyIndex].playerId == 0) {
			for (activeIndex = emptyIndex + 1; activeIndex < 8; ++activeIndex) {
				if (g_mpRoster[activeIndex].playerId != 0) {
					g_mpRoster[emptyIndex] = g_mpRoster[activeIndex];
					memset(&g_mpRoster[activeIndex], 0, sizeof(g_mpRoster[activeIndex]));
					break;
				}
			}
		}
	}

	return 1;
}

// FUNCTION: XWA 0x57E7F0
int CombatSim_ClearDisconnectedSlotOwners(void) {
	NetPlayerInfo* players;
	int playerCount;
	int slotIndex;
	int playerIndex;

	players = Net_GetPlayerRoster(&playerCount);
	for (slotIndex = 0; slotIndex < 16; ++slotIndex) {
		if (g_combatSimSlots[slotIndex].ownerPlayerId != 0) {
			for (playerIndex = 0; playerIndex < playerCount; ++playerIndex) {
				if (players[playerIndex].playerId == g_combatSimSlots[slotIndex].ownerPlayerId) {
					break;
				}
			}
			if (playerIndex >= playerCount) {
				g_combatSimSlots[slotIndex].ownerPlayerId = 0;
			}
		}
	}
	return 1;
}
