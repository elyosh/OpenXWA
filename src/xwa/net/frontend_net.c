// FLAGS: XWA /O2 /G6
#include "xwa/net/frontend_net.h"

#include "xwa/assets/ui_string.h"
#include "xwa/config/game_config.h"
#include "xwa/frontend/briefing_script.h"
#include "xwa/frontend/concourse.h"
#include "xwa/frontend/family_transport_room.h"
#include "xwa/frontend/frontend_color.h"
#include "xwa/frontend/frontend_cursor.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_draw.h"
#include "xwa/frontend/frontend_image.h"
#include "xwa/frontend/frontend_input.h"
#include "xwa/frontend/frontend_mission_session.h"
#include "xwa/frontend/frontend_resources.h"
#include "xwa/frontend/frontend_scratch.h"
#include "xwa/frontend/frontend_screen.h"
#include "xwa/frontend/frontend_scrollbar.h"
#include "xwa/frontend/frontend_sound.h"
#include "xwa/frontend/frontend_string.h"
#include "xwa/frontend/frontend_text.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/net/net.h"
#include "xwa/util/time.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// GLOBAL: XWA 0x604EA0
static int g_frontendNetSelectedSessionIdx = -1;
// GLOBAL: XWA 0x783EB0
static char g_frontendNetSelectedGameName[32];
// GLOBAL: XWA 0x9EADA0
static FrontendNetSessionEntry g_frontendNetSessionList[32];
// GLOBAL: XWA 0x9EB804
static int g_frontendNetSessionCount;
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
	FrontendRect textRect;
	unsigned int tickCount;
	int cursorX;
	int cursorY;
	int clickedIndex;
	int sessionIndex;
	uint16_t textColor;

	if (frameCounter == 0) {
		g_frontendNetSessionListScrollOffset = 0;
	}
	tickCount = GetTickCount();
	FrontendDraw_RectAssign(&rect, 88, 79, 530, 94);
	FrontendText_DrawAlignedInRect(12, FrontendString_Get(STR_JOIN_GAME_NAME), &rect, 0, 1, g_colorLightBlue);
	rect.left = 335;
	FrontendText_DrawAlignedInRect(12, FrontendString_Get(STR_JOIN_PLAYERS_NEEDED), &rect, 0, 1,
								   g_colorLightBlue);
	rect.left = 464;
	FrontendText_DrawAlignedInRect(12, FrontendString_Get(STR_JOIN_LAST_QUERY), &rect, 0, 1,
								   g_colorLightBlue);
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
	(void)frameCounter;

	/* TODO: Reimplement FrontendNet_JoinGameScreen @ 0x56DDB0. */
	return 0;
}

// FUNCTION: XWA 0x56E7D0
int FrontendNet_AccessAllianceNetworkScreen(int frameCounter) {
	(void)frameCounter;

	/* TODO: Reimplement FrontendNet_AccessAllianceNetworkScreen @ 0x56E7D0. */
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
		if (!Net_StartNetworkSession(g_frontendNetXwaDirectPlayAppGuid, localPlayerInfo, g_pilotData.name,
									 g_missionSetupIsHost, g_pilotData.multiplayerGameName,
									 (NetworkTransportType)g_gameConfig.networkType, 0, 0,
									 g_frontendScratchBuffer, NULL)) {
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
	/* TODO: Reimplement FrontendNet_ProcessNetworkPackets @ 0x571DE0. */
	return 0;
}

// FUNCTION: XWA 0x56F2D0
int FrontendNet_UpdateAndDrawPanel(int frameCounter) {
	(void)frameCounter;

	/* TODO: Reimplement FrontendNet_UpdateAndDrawPanel @ 0x56F2D0. */
	return 0;
}

// FUNCTION: XWA 0x56FD20
int FrontendNet_ConnectToSelectedGameScreen(int frameCounter) {
	(void)frameCounter;

	/* TODO: Reimplement FrontendNet_ConnectToSelectedGameScreen @ 0x56FD20. */
	return 0;
}

// FUNCTION: XWA 0x570310
int FrontendNet_DrawJoinGameSidebarsAndQueryAll(void) {
	/* TODO: Reimplement FrontendNet_DrawJoinGameSidebarsAndQueryAll @ 0x570310. */
	return 0;
}

// FUNCTION: XWA 0x5706D0
int FrontendNet_MakeSessionGuidKey(NetSessionGuid sessionGuid) {
	return (sessionGuid.data2 << 16) + sessionGuid.data4[1] + sessionGuid.data1 + sessionGuid.data4[0] +
		   sessionGuid.data3;
}

// FUNCTION: XWA 0x570700
int FrontendNet_RefreshSessionList(void) {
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
	/* TODO: Reimplement FrontendNet_ProbeAllSessions @ 0x570C20. */
	return 0;
}

// FUNCTION: XWA 0x570C90
int FrontendNet_ProbeSessionByIndex(int sessionIdx) {
	(void)sessionIdx;

	/* TODO: Reimplement FrontendNet_ProbeSessionByIndex @ 0x570C90. */
	return 0;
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
