// FLAGS: XWA /O2 /G6
#include "xwa/frontend/combat_sim_menu.h"
#ifdef XWA_MODERN
#include "xwa_runtime/frontend/concourse_layout.h"
#include "xwa_runtime/frontend/family_missions.h"
#include "xwa_runtime/runtime/movie_task.h"
#endif

#include "xwa/assets/ui_string.h"
#include "xwa/config/game_config.h"
#include "xwa/flight/user.h"
#include "xwa/frontend/concourse.h"
#include "xwa/frontend/family_transport_room.h"
#include "xwa/frontend/film_room.h"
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
#include "xwa/frontend/mission_setup.h"
#include "xwa/movie/movie.h"
#include "xwa/net/frontend_net.h"
#include "xwa/net/net.h"

#include <stdio.h>
#include <string.h>

enum {
	COMBAT_SIM_MENU_PENDING_MULTIPLAYER_POD = 1,
	COMBAT_SIM_MENU_PENDING_SINGLE_POD = 2,
	COMBAT_SIM_MENU_PENDING_MULTIPLAYER = 3,
	COMBAT_SIM_MENU_PENDING_SINGLE_PLAYER = 4,
};

/* The first two have the values of the setup panels
   MISSION_SETUP_PANEL_TEAM_ASSIGNMENT and MISSION_SETUP_PANEL_SELECTED_SLOT_EDIT,
   which this screen uses for "join" and "host". */
enum {
	MULTIPLAYER_SETUP_PENDING_JOIN = 1,
	MULTIPLAYER_SETUP_PENDING_HOST = 2,
	MULTIPLAYER_SETUP_PENDING_CONCOURSE = 3,
	MULTIPLAYER_SETUP_PENDING_ZONE = 4,
};

// GLOBAL: XWA 0x782FF8
int g_combatSimMenuTranslucentFillColor;
// GLOBAL: XWA 0x782FFC
int g_combatSimMenuPendingTransition;
// GLOBAL: XWA 0x783000
int g_multiplayerSetupPanelFillColor;
// GLOBAL: XWA 0x783004
int g_multiplayerSetupPendingTransition;
// GLOBAL: XWA 0xABC968
int g_openZoneUrlOnExit;

// FUNCTION: XWA 0x53B500
int CombatSimMenu_Update(int frameCounter) {
	FrontendRect rect;
	int mouseX;
	int mouseY;
	int color;
	unsigned int textWidth;

	if (frameCounter == 0) {
		g_combatSimMenuTranslucentFillColor = FrontendDisplay_PackRGB(0x60u, 0x0cu, 0x0cu);
		FrontendText_SetGlyphGradientBg(g_combatSimMenuTranslucentFillColor);
		g_combatSimMenuPendingTransition = 0;
		g_activeTextFieldId = 0;

#ifdef XWA_MODERN
		if (XwaFamilyMissions_MissionLoaded() && (unsigned int)g_currentMissionId < 7u) {
#else
		if (g_frontendMissionLoaded && (unsigned int)g_currentMissionId < 7u) {
#endif
			if (g_filmFeatureEnabled) {
				FrontendCursor_SetPos(320, 100);
			} else {
				FrontendCursor_SetPos(320, 160);
			}
		} else {
			FrontendCursor_SetPos(360, 260);
		}

#ifdef XWA_MODERN
		if (XwaFamilyMissions_MissionLoaded() && (unsigned int)g_currentMissionId < 7u) {
#else
		if (g_frontendMissionLoaded && (unsigned int)g_currentMissionId < 7u) {
#endif
			FrontImage_RegisterResourceDefault("frontres\\combat\\podopen.bmp", "background");
		} else {
			FrontImage_RegisterResourceDefault("frontres\\combat\\combat.bmp", "background");
			FrontImage_RegisterResourceDefault("frontres\\combat\\doors.flc", "doors");
			FrontImage_RegisterResourceDefault("frontres\\combat\\multi.flc", "multi");
			FrontImage_RegisterResourceDefault("frontres\\combat\\single.flc", "single");
		}

		FrontImage_DrawSpriteOpaque("background", 0, 0);
		FrontendDisplay_LockOffscreenSurface();
		FrontImage_DrawSpriteOpaque("background", 0, 0);
		FrontendDisplay_UnlockOffscreenSurface(1);
		FrontImage_SetSpriteFrame("doors", 0);
		FrontImage_SetSpriteFrame("multi", 0);
		FrontImage_SetSpriteFrame("single", 0);
	}

	FrontendCursor_GetPos(&mouseX, &mouseY);

	if (g_combatSimMenuPendingTransition != 0) {
		switch (g_combatSimMenuPendingTransition) {
			case COMBAT_SIM_MENU_PENDING_MULTIPLAYER_POD:
				if (Keyboard_BufferContains(27) || Keyboard_BufferContains(32) ||
					Keyboard_BufferContains(13) || Keyboard_BufferContains(8) ||
					FrontendMouse_GetLeftClick() || FrontendMouse_GetRightClick()) {
					Keyboard_FlushCharBuffer();
					FrontendScreen_SetCallbacks(MultiplayerSetup_Update, MultiplayerSetup_Exit);
				} else if (FrontImage_GetSpriteFrame("multi") == 34) {
					FrontendSound_PlayUISound("podopen", 1, 0, 255, 10 * g_gameConfig.sfxDatapadVolume, 63);
					FrontImage_RewindSpriteFrame("multi", 0);
				} else if (FrontImage_GetSpriteFrame("multi") != 0) {
					FrontImage_RewindSpriteFrame("multi", 0);
				} else {
					FrontendScreen_SetCallbacks(MultiplayerSetup_Update, MultiplayerSetup_Exit);
				}
#ifdef XWA_MODERN
				/* Frontend/concourse/layout.yaml can move the pod doors and
				   their selection areas. */
				XwaConcourseLayout_DrawSprite("multi", "combat_room.multiplayer.door", 24, 140);
#else
				FrontImage_DrawSprite("multi", 24, 140);
#endif
				return 0;

			case COMBAT_SIM_MENU_PENDING_SINGLE_POD:
				if (Keyboard_BufferContains(27) || Keyboard_BufferContains(32) ||
					Keyboard_BufferContains(13) || Keyboard_BufferContains(8) ||
					FrontendMouse_GetLeftClick() || FrontendMouse_GetRightClick()) {
					Keyboard_FlushCharBuffer();
					FrontendScreen_SetCallbacks(MissionSetup_Update, MissionSetup_Exit);
				} else if (FrontImage_GetSpriteFrame("single") == 0) {
					FrontendSound_PlayUISound("podopen", 1, 0, 255, 10 * g_gameConfig.sfxDatapadVolume, 63);
					FrontImage_AdvanceSpriteFrame("single", 0);
				} else if (FrontImage_GetSpriteFrame("single") != 35) {
					FrontImage_AdvanceSpriteFrame("single", 0);
				} else {
					FrontendScreen_SetCallbacks(MissionSetup_Update, MissionSetup_Exit);
				}
#ifdef XWA_MODERN
				XwaConcourseLayout_DrawSprite("single", "combat_room.single_player.door", 373, 313);
#else
				FrontImage_DrawSprite("single", 373, 313);
#endif
				return 0;

			case COMBAT_SIM_MENU_PENDING_MULTIPLAYER:
				FrontendScreen_SetCallbacks(MultiplayerSetup_Update, MultiplayerSetup_Exit);
				return 0;

			case COMBAT_SIM_MENU_PENDING_SINGLE_PLAYER:
				FrontendScreen_SetCallbacks(MissionSetup_Update, MissionSetup_Exit);
				return 0;

			default:
				return 0;
		}
	}

#ifdef XWA_MODERN
	if (XwaFamilyMissions_MissionLoaded() && (unsigned int)g_currentMissionId < 7u) {
#else
	if (g_frontendMissionLoaded && (unsigned int)g_currentMissionId < 7u) {
#endif
		textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_BACK_TO_FAMILY_TRANSPORT), 15);
		rect.left = 300 - (textWidth >> 1);
		rect.right = textWidth + rect.left + 40;
		if (g_filmFeatureEnabled) {
			rect.top = 100;
			rect.bottom = 140;
		} else {
			rect.top = 140;
			rect.bottom = 180;
		}
		FrontendDraw_FillRectTranslucent(&rect, 0, 0, (unsigned int)g_combatSimMenuTranslucentFillColor);

		color = g_colorLightBlue;
		if (FrontendDraw_PointInRect(&rect, mouseX, mouseY)) {
			color = g_colorYellow;
			if (FrontendMouse_GetLeftClick() || FrontendMouse_GetRightClick()) {
				color = g_colorRed;
				FrontendSound_PlayUISound("jewelsound", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
				memset(g_mpRoster, 0, sizeof(g_mpRoster));
				g_frontendMissionSessionMode = FRONTEND_MISSION_SESSION_SINGLEPLAYER;
				g_combatSimMenuPendingTransition = COMBAT_SIM_MENU_PENDING_SINGLE_PLAYER;
			}
		}
		FrontendText_DrawCentered(15, FrontendString_Get(STR_SINGLE_PLAYER), &rect, color);
	} else {
#ifdef XWA_MODERN
		XwaConcourseLayout_AssignRect(&rect, "combat_room.single_player.selection", 384, 252, 630, 424);
#else
		FrontendDraw_RectAssign(&rect, 384, 252, 630, 424);
#endif
		if (FrontendDraw_PointInRect(&rect, mouseX, mouseY)) {
			textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_SINGLE_PLAYER), 15);
			rect.left = 300 - (textWidth >> 1);
			rect.top = 400;
			rect.right = textWidth + rect.left + 40;
			rect.bottom = 440;
			FrontendDraw_FillRectTranslucent(&rect, 0, 0, (unsigned int)g_combatSimMenuTranslucentFillColor);
			FrontendText_DrawCentered(15, FrontendString_Get(STR_SINGLE_PLAYER), &rect, 0xffff);

			if (FrontendMouse_GetLeftClick() || FrontendMouse_GetRightClick()) {
				g_frontendMissionSessionMode = FRONTEND_MISSION_SESSION_SINGLEPLAYER;
				g_combatSimMenuPendingTransition = COMBAT_SIM_MENU_PENDING_SINGLE_POD;
				memset(g_mpRoster, 0, sizeof(g_mpRoster));
			}
		}
	}

#ifdef XWA_MODERN
	if (XwaFamilyMissions_MissionLoaded() && (unsigned int)g_currentMissionId < 7u) {
#else
	if (g_frontendMissionLoaded && (unsigned int)g_currentMissionId < 7u) {
#endif
		textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_BACK_TO_FAMILY_TRANSPORT), 15);
		rect.left = 300 - (textWidth >> 1);
		rect.right = textWidth + rect.left + 40;
		if (g_filmFeatureEnabled) {
			rect.top = 180;
			rect.bottom = 220;
		} else {
			rect.top = 220;
			rect.bottom = 260;
		}
		FrontendDraw_FillRectTranslucent(&rect, 0, 0, (unsigned int)g_combatSimMenuTranslucentFillColor);

		color = g_colorLightBlue;
		if (FrontendDraw_PointInRect(&rect, mouseX, mouseY)) {
			color = g_colorYellow;
			if (FrontendMouse_GetLeftClick() || FrontendMouse_GetRightClick()) {
				color = g_colorRed;
				FrontendSound_PlayUISound("jewelsound", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
				g_combatSimMenuPendingTransition = COMBAT_SIM_MENU_PENDING_MULTIPLAYER;
			}
		}
		FrontendText_DrawCentered(15, FrontendString_Get(STR_MULTIPLAYER), &rect, color);
	} else {
#ifdef XWA_MODERN
		XwaConcourseLayout_AssignRect(&rect, "combat_room.multiplayer.selection", 36, 148, 318, 256);
#else
		FrontendDraw_RectAssign(&rect, 36, 148, 318, 256);
#endif
		if (FrontendDraw_PointInRect(&rect, mouseX, mouseY)) {
			textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_MULTIPLAYER), 15);
			rect.left = 300 - (textWidth >> 1);
			rect.top = 400;
			rect.right = textWidth + rect.left + 40;
			rect.bottom = 440;
			FrontendDraw_FillRectTranslucent(&rect, 0, 0, (unsigned int)g_combatSimMenuTranslucentFillColor);
			FrontendText_DrawCentered(15, FrontendString_Get(STR_MULTIPLAYER), &rect, 0xffff);

			if (FrontendMouse_GetLeftClick() || FrontendMouse_GetRightClick()) {
				g_combatSimMenuPendingTransition = COMBAT_SIM_MENU_PENDING_MULTIPLAYER_POD;
				FrontImage_SetSpriteFrame("multi", 34);
			}
		}
	}

#ifdef XWA_MODERN
	if (XwaFamilyMissions_MissionLoaded() && (unsigned int)g_currentMissionId < 7u && g_filmFeatureEnabled) {
#else
	if (g_frontendMissionLoaded && (unsigned int)g_currentMissionId < 7u && g_filmFeatureEnabled) {
#endif
		textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_BACK_TO_FAMILY_TRANSPORT), 15);
		rect.left = 300 - (textWidth >> 1);
		rect.top = 260;
		rect.right = textWidth + rect.left + 40;
		rect.bottom = 300;
		FrontendDraw_FillRectTranslucent(&rect, 0, 0, (unsigned int)g_combatSimMenuTranslucentFillColor);

		color = g_colorLightBlue;
		if (FrontendDraw_PointInRect(&rect, mouseX, mouseY)) {
			color = g_colorYellow;
			if (FrontendMouse_GetLeftClick() || FrontendMouse_GetRightClick()) {
				color = g_colorRed;
				FrontendSound_PlayUISound("jewelsound", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
				FrontendScreen_SetCallbacks(FilmRoom_Update, FilmRoom_Exit);
			}
		}
		FrontendText_DrawCentered(15, FrontendString_Get(STR_CONCOURSE_FILM_ROOM), &rect, color);
	}

#ifdef XWA_MODERN
	if (XwaFamilyMissions_MissionLoaded() && (unsigned int)g_currentMissionId < 7u) {
#else
	if (g_frontendMissionLoaded && (unsigned int)g_currentMissionId < 7u) {
#endif
		textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_BACK_TO_FAMILY_TRANSPORT), 15);
		rect.left = 300 - (textWidth >> 1);
		rect.right = textWidth + rect.left + 40;
		if (g_filmFeatureEnabled) {
			rect.top = 340;
			rect.bottom = 380;
		} else {
			rect.top = 300;
			rect.bottom = 340;
		}
		FrontendDraw_FillRectTranslucent(&rect, 0, 0, (unsigned int)g_combatSimMenuTranslucentFillColor);

		color = g_colorLightBlue;
		if (FrontendDraw_PointInRect(&rect, mouseX, mouseY)) {
			color = g_colorYellow;
			if (FrontendMouse_GetLeftClick() || FrontendMouse_GetRightClick()) {
				color = g_colorRed;
				FrontendSound_PlayUISound("jewelsound", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
				FrontendScreen_SetCallbacks(Concourse_Update, Concourse_Exit);
			}
		}
		FrontendText_DrawCentered(15, FrontendString_Get(STR_BACK_TO_FAMILY_TRANSPORT), &rect, color);
	} else {
#ifdef XWA_MODERN
		/* The back door's hit area moves with the door. */
		XwaConcourseLayout_AssignMovedRect(&rect, "combat_room.back_door", 299, 90, 326, 22, 412, 148);
#else
		FrontendDraw_RectAssign(&rect, 326, 22, 412, 148);
#endif
		if (FrontendDraw_PointInRect(&rect, mouseX, mouseY)) {
			if (FrontImage_GetSpriteFrame("doors") == 0) {
				FrontendSound_PlayUISound("tourdooropen", 1, 0, 255, 8 * g_gameConfig.sfxDatapadVolume, 63);
			}
			FrontImage_AdvanceSpriteFrame("doors", 0);

#ifdef XWA_MODERN
			if (XwaFamilyMissions_MissionLoaded() && (unsigned int)g_currentMissionId < 7u) {
#else
			if (g_frontendMissionLoaded && (unsigned int)g_currentMissionId < 7u) {
#endif
				textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_BACK_TO_FAMILY_TRANSPORT), 15);
			} else {
				textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_BACK_TO_CONCOURSE), 15);
			}
			rect.left = 300 - (textWidth >> 1);
			rect.top = 400;
			rect.right = textWidth + rect.left + 40;
			rect.bottom = 440;

			if (FrontImage_GetSpriteFrame("doors") != 0) {
#ifdef XWA_MODERN
				XwaConcourseLayout_DrawSprite("doors", "combat_room.back_door", 299, 90);
#else
				FrontImage_DrawSprite("doors", 299, 90);
#endif
			}
			FrontendDraw_FillRectTranslucent(&rect, 0, 0, (unsigned int)g_combatSimMenuTranslucentFillColor);
			FrontendText_DrawCentered(15, FrontendString_Get(STR_BACK_TO_CONCOURSE), &rect, 0xffff);

			if (FrontendMouse_GetLeftClick() || FrontendMouse_GetRightClick()) {
				FrontendScreen_SetCallbacks(Concourse_Update, Concourse_Exit);
			}
		} else {
			if (FrontImage_GetSpriteFrame("doors") == 1) {
				FrontendSound_PlayUISound("tourdoorclose", 1, 0, 255, 8 * g_gameConfig.sfxDatapadVolume, 63);
			}
			FrontImage_RewindSpriteFrame("doors", 0);
			if (FrontImage_GetSpriteFrame("doors") != 0) {
#ifdef XWA_MODERN
				XwaConcourseLayout_DrawSprite("doors", "combat_room.back_door", 299, 90);
#else
				FrontImage_DrawSprite("doors", 299, 90);
#endif
			}
		}
	}

	if (Frontend_HandleEscapeQuit(1) == 1) {
		return 1;
	}
	return 0;
}

// FUNCTION: XWA 0x53B4C0
int CombatSimMenu_Exit(int frameCounter) {
	(void)frameCounter;

	FrontImage_FreeResourceByName("background");
	FrontImage_FreeResourceByName("multi");
	FrontImage_FreeResourceByName("doors");
	FrontImage_FreeResourceByName("single");
	Frontend_ResetScrollableControls();
	return 0;
}

// FUNCTION: XWA 0x53C120
int MultiplayerSetup_Update(int frameCounter) {
	FrontendRect rect;
	FrontendRect textRect;
	int mouseX;
	int mouseY;
#ifndef XWA_MODERN
	int x;
#endif
	int y;
	int i;
	int textWidth;
#ifndef XWA_MODERN
	int textColor;
#endif
	int pressed;
	int result;
#ifndef XWA_MODERN
	uint8_t predictionRate;
#endif
	NetModemDeviceList* modems;
#ifdef XWA_MODERN
	static int entryMoviePending;

	if (frameCounter == 0 || entryMoviePending) {
		/* A mod can choose the pod's movie in frontend/movies/movies.yaml; it
		   is "pod" otherwise. */
		if (!entryMoviePending && !g_skipFrontendEntryMovie &&
			Movie_Play(XwaMovieTask_RoomMovie(XWA_MOVIE_ROOM_MULTIPLAYER_POD), 1)) {
			entryMoviePending = 1;
			return 0;
		}
		entryMoviePending = 0;
		/* The only transport of the port. asyncFlag is the Internet setting,
		   which shows the connection statistics. */
		g_gameConfig.networkType = NET_TRANSPORT_TCPIP;
		g_gameConfig.asyncFlag = 1;
#else
	if (frameCounter == 0) {
		if (!g_skipFrontendEntryMovie) {
			Movie_Play("pod", 1);
		}
#endif
		g_skipFrontendEntryMovie = 0;
		g_openZoneUrlOnExit = 0;
		g_missionSetupActivePanel = MISSION_SETUP_PANEL_DEFAULT;
		MultiplayerSetup_LoadTransportSprites();
		FrontendText_SetGlyphGradientBg(g_colorNearBlack);
		g_multiplayerSetupPanelFillColor = FrontendDisplay_PackRGB(0, 0, 0x40);
		g_frontendSetupNeedsBaseRedraw = 0;
		if (g_gameConfig.networkType == NET_TRANSPORT_IPX ||
			g_gameConfig.networkType == NET_TRANSPORT_SERIAL) {
			g_activeTextFieldId = 1;
		} else {
			g_activeTextFieldId = 0;
		}
		g_multiplayerSetupPendingTransition = 0;
		g_frontendLeftBarAnimState = 3;
		g_frontendRightBarAnimState = 0;
		g_frontendRightBarPanelIndex = 1;
		FrontImage_SetSpriteFrame("rightbar1", 0);
		FrontImage_SetSpriteFrame("rightbar2", 0);
		FrontImage_SetSpriteFrame("rightbar3", 0);
		strcpy(g_pilotData.multiplayerGameName, g_pilotData.multiplayerHostName);
		FrontendCursor_SetPos(320, 240);
		Keyboard_FlushCharBuffer();
		FrontImage_RegisterResourceDefault("frontres\\combat\\multiplayer.bmp", "background");
		MultiplayerSetup_DrawBaseScreen();
		FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
	}

	if (g_multiplayerSetupPendingTransition != 0) {
		MultiplayerSetup_AnimateRightBar();
		if (g_frontendLeftBarAnimState == 3 && g_frontendRightBarAnimState == 3) {
			switch (g_multiplayerSetupPendingTransition) {
				case MULTIPLAYER_SETUP_PENDING_JOIN:
					g_frontendMissionSessionMode = FRONTEND_MISSION_SESSION_NET_CLIENT;
					FrontendScreen_SetCallbacks(FrontendNet_JoinGameScreen,
												FrontendMissionList_FreeScreenResources);
					break;
				case MULTIPLAYER_SETUP_PENDING_HOST:
					g_frontendMissionSessionMode = FRONTEND_MISSION_SESSION_NET_HOST;
					FrontendScreen_SetCallbacks(FrontendNet_HostGameScreen, FrontendNet_HostGameExit);
					break;
				case MULTIPLAYER_SETUP_PENDING_CONCOURSE:
					g_frontendMissionSessionMode = FRONTEND_MISSION_SESSION_SINGLEPLAYER;
					FrontendScreen_SetCallbacks(Concourse_Update, Concourse_Exit);
					break;
				case MULTIPLAYER_SETUP_PENDING_ZONE:
					g_openZoneUrlOnExit = 1;
					return 1;
			}
		}
		return 0;
	}

	if (g_frontendSetupNeedsBaseRedraw) {
		MultiplayerSetup_DrawBaseScreen();
	}
	g_frontendSetupNeedsBaseRedraw = 0;
	FrontendCursor_GetPos(&mouseX, &mouseY);

	if (g_missionSetupActivePanel == MISSION_SETUP_PANEL_DEFAULT) {
		FrontendDraw_RectAssign(&rect, 90, 90, 280, 300);
		if (FrontendDraw_PointInRect(&rect, mouseX, mouseY)) {
			FrontendDraw_RectAssign(&textRect, 90, 90, 280, 110);
			FrontendText_DrawCentered(12, FrontendString_Get(STR_CREATE_GAME), &textRect, g_colorYellow);
			if (FrontendMouse_GetLeftClick() || FrontendMouse_GetRightClick()) {
				if (g_gameConfig.sfxDatapadEnabled) {
					FrontendSound_PlayUISound("settingsound", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume,
											  63);
				}
				g_missionSetupActivePanel = MISSION_SETUP_PANEL_SELECTED_SLOT_EDIT;
				g_frontendSetupNeedsBaseRedraw = 1;
				g_frontendRightBarAnimState = 4;
			}
		} else {
			FrontendDraw_RectAssign(&textRect, 90, 90, 280, 110);
			FrontendText_DrawCentered(12, FrontendString_Get(STR_CREATE_GAME), &textRect, g_colorPaleBlue);
		}

		FrontendDraw_RectAssign(&rect, 360, 90, 550, 300);
		if (FrontendDraw_PointInRect(&rect, mouseX, mouseY)) {
			FrontendDraw_RectAssign(&textRect, 360, 90, 550, 110);
			FrontendText_DrawCentered(12, FrontendString_Get(STR_JOIN_GAME), &textRect, g_colorYellow);
			if (FrontendMouse_GetLeftClick() || FrontendMouse_GetRightClick()) {
				if (g_gameConfig.sfxDatapadEnabled) {
					FrontendSound_PlayUISound("settingsound", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume,
											  63);
				}
#ifdef XWA_MODERN
				/* The list of games needs no address, so it opens at once. */
				g_multiplayerSetupPendingTransition = MULTIPLAYER_SETUP_PENDING_JOIN;
				g_frontendRightBarAnimState = 2;
#else
				g_missionSetupActivePanel = MISSION_SETUP_PANEL_TEAM_ASSIGNMENT;
				g_frontendSetupNeedsBaseRedraw = 1;
				g_frontendRightBarAnimState = 4;
#endif
			}
		} else {
			FrontendDraw_RectAssign(&textRect, 360, 90, 550, 110);
			FrontendText_DrawCentered(12, FrontendString_Get(STR_JOIN_GAME), &textRect, g_colorPaleBlue);
		}

#ifndef XWA_MODERN
		FrontImage_GetResourceRect("igz", &rect);
		x = 320 - ((rect.right - rect.left + 1) >> 1);
		FrontendDraw_RectOffsetXY(&rect, x, 340);
		rect.bottom += 20;
		if (FrontendDraw_PointInRect(&rect, mouseX, mouseY)) {
			FrontendDraw_RectAssign(&textRect, 65, 340, 575, 360);
			FrontendText_DrawCentered(10, FrontendString_Get(STR_COMBAT_PLAY_IT_ON_ZONE), &textRect,
									  g_colorYellow);
			if (FrontendMouse_GetLeftClick() || FrontendMouse_GetRightClick()) {
				if (FrontendDialog_ShowConfirmDialog(FrontendString_Get(STR_COMBAT_IGZ_CONFIRM1),
													 FrontendString_Get(STR_COMBAT_IGZ_CONFIRM2),
													 FrontendString_Get(STR_COMBAT_IGZ_CONFIRM3),
													 FrontendString_Get(STR_OKAY),
													 FrontendString_Get(STR_CANCEL))) {
					g_multiplayerSetupPendingTransition = MULTIPLAYER_SETUP_PENDING_ZONE;
					g_frontendRightBarAnimState = 2;
				}
			}
		} else {
			FrontendDraw_RectAssign(&textRect, 65, 340, 575, 360);
			FrontendText_DrawCentered(10, FrontendString_Get(STR_COMBAT_PLAY_IT_ON_ZONE), &textRect,
									  g_colorPaleBlue);
		}
		FrontImage_DrawSprite("igz", x, 360);
#endif

		MultiplayerSetup_AnimateRightBar();
		if (g_frontendRightBarAnimState == 1) {
			FrontendDraw_RectCopy(&rect, &g_frontendSidebarButtonRects[9]);
#ifdef XWA_MODERN
			if (XwaFamilyMissions_MissionLoaded() && (unsigned int)g_currentMissionId < 7u) {
#else
			if (g_frontendMissionLoaded && (unsigned int)g_currentMissionId < 7u) {
#endif
				pressed = FrontendButton_DrawSpriteWithHoverText(
					&rect, "back", "back", (void*)FrontendString_Get(STR_BACK_TO_FAMILY_TRANSPORT),
					g_colorPaleBlue, g_colorLightBlue, 240, "jewelsound");
			} else {
				pressed = FrontendButton_DrawSpriteWithHoverText(
					&rect, "back", "back", (void*)FrontendString_Get(STR_BACK_TO_CONCOURSE), g_colorPaleBlue,
					g_colorLightBlue, 240, "jewelsound");
			}
			if (pressed) {
				g_frontendRightBarAnimState = 2;
				FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
				g_multiplayerSetupPendingTransition = MULTIPLAYER_SETUP_PENDING_CONCOURSE;
			}
		}
	} else {
		FrontendDraw_RectAssign(&rect, 65, 60, 575, 76);
		if (g_missionSetupActivePanel == MISSION_SETUP_PANEL_SELECTED_SLOT_EDIT) {
			FrontendText_DrawCentered(15, FrontendString_Get(STR_COMBAT_HOST), &rect, g_colorLightBlue);
		} else {
			FrontendText_DrawCentered(15, FrontendString_Get(STR_COMBAT_JOIN), &rect, g_colorLightBlue);
		}

		y = 120;
		switch (g_gameConfig.networkType) {
			case NET_TRANSPORT_IPX:
				break;
			case NET_TRANSPORT_TCPIP:
				if (g_missionSetupActivePanel == MISSION_SETUP_PANEL_TEAM_ASSIGNMENT) {
					FrontendText_Draw(12, FrontendString_Get(STR_IPADDRESS), 320, y, g_colorLightBlue);
					FrontendDraw_RectAssign(&rect, 350, y + 20, 570, y + 40);
					FrontendDraw_FillRectTranslucent(&rect, 0, 0, g_colorSlateBlue);
					FrontendDraw_RectInsetXY(&rect, 2, 0);
					FrontendText_DrawEditableField(&rect, g_gameConfig.ipAddress, 64, 0, 12, NULL);
				}
				break;
			case NET_TRANSPORT_MODEM:
				if (g_missionSetupActivePanel == MISSION_SETUP_PANEL_TEAM_ASSIGNMENT) {
					FrontendText_Draw(12, FrontendString_Get(STR_PHONE_NUMBER), 320, y, g_colorLightBlue);
					FrontendDraw_RectAssign(&rect, 350, y + 20, 570, y + 40);
					FrontendDraw_FillRectTranslucent(&rect, 0, 0, g_colorSlateBlue);
					FrontendDraw_RectInsetXY(&rect, 2, 0);
					FrontendText_DrawEditableField(&rect, g_gameConfig.phoneNumber, 64, 0, 12, NULL);
					y += 50;
				}
				modems = Net_GetModemDeviceNames();
				if (modems->count != 0) {
					FrontendText_Draw(12, FrontendString_Get(STR_COMBAT_AVAILABLE_MODEMS), 320, y,
									  g_colorLightBlue);
					y += 20;
					FrontendDraw_RectAssign(&rect, 320, y, 570, y + 104);
					FrontendDraw_FillRectTranslucent(&rect, 0, 0, g_colorSlateBlue);
					FrontendDraw_RectInsetXY(&rect, 2, 0);
					FrontendDisplay_SetScreenClipRect640x480(&rect);
					for (i = 0; i < modems->count; i++) {
						if (i == g_gameConfig.curModem) {
							FrontendText_Draw(10, modems->names[i], 322, y, g_colorGreen);
						} else if (FrontendButton_DrawMenuButton(322, y, modems->names[i], 10,
																 g_colorPaleBlue, i + 21, 0,
																 "settingsound")) {
							g_gameConfig.curModem = i;
						}
						y += 12;
					}
					FrontendDisplay_ResetScreenClipRect();
				}
				break;
			case NET_TRANSPORT_SERIAL:
				textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_COMBAT_COM_PORT), 12);
				FrontendText_Draw(12, FrontendString_Get(STR_COMBAT_COM_PORT), 460 - textWidth, 120,
								  g_colorLightBlue);
				sprintf(g_frontendScratchBuffer, "%d              ", g_gameConfig.comPort + 1);
				pressed = FrontendButton_DrawMenuButton(470, 120, g_frontendScratchBuffer, 12,
														g_colorPaleBlue, 21, 0, "settingsound");
				if (pressed == 1) {
					g_gameConfig.comPort++;
					if (g_gameConfig.comPort > 3) {
						g_gameConfig.comPort = 0;
					}
				} else if (pressed == 2) {
					if (g_gameConfig.comPort == 0) {
						g_gameConfig.comPort = 3;
					} else {
						g_gameConfig.comPort--;
					}
				}

				textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_COMBAT_BAUD_RATE), 12);
				FrontendText_Draw(12, FrontendString_Get(STR_COMBAT_BAUD_RATE), 460 - textWidth, 140,
								  g_colorLightBlue);
				pressed = FrontendButton_DrawMenuButton(
					470, 140, FrontendString_Get(g_gameConfig.baudRate + STR_COMBAT_BAUD110), 12,
					g_colorPaleBlue, 22, 0, "settingsound");
				if (pressed == 1) {
					g_gameConfig.baudRate++;
					if (g_gameConfig.baudRate > 12) {
						g_gameConfig.baudRate = 0;
					}
				} else if (pressed == 2) {
					if (g_gameConfig.baudRate == 0) {
						g_gameConfig.baudRate = 12;
					} else {
						g_gameConfig.baudRate--;
					}
				}

				textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_COMBAT_STOP_BITS), 12);
				FrontendText_Draw(12, FrontendString_Get(STR_COMBAT_STOP_BITS), 460 - textWidth, 160,
								  g_colorLightBlue);
				sprintf(g_frontendScratchBuffer, "%s              ",
						FrontendString_Get(g_gameConfig.stopBits + STR_COMBAT_STOP_BITS1));
				pressed = FrontendButton_DrawMenuButton(470, 160, g_frontendScratchBuffer, 12,
														g_colorPaleBlue, 23, 0, "settingsound");
				if (pressed == 1) {
					g_gameConfig.stopBits++;
					if (g_gameConfig.stopBits > 2) {
						g_gameConfig.stopBits = 0;
					}
				} else if (pressed == 2) {
					if (g_gameConfig.stopBits == 0) {
						g_gameConfig.stopBits = 2;
					} else {
						g_gameConfig.stopBits--;
					}
				}

				textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_COMBAT_PARITY), 12);
				FrontendText_Draw(12, FrontendString_Get(STR_COMBAT_PARITY), 460 - textWidth, 180,
								  g_colorLightBlue);
				pressed = FrontendButton_DrawMenuButton(
					470, 180, FrontendString_Get(g_gameConfig.parity + STR_COMBAT_PARITY_NO), 12,
					g_colorPaleBlue, 24, 0, "settingsound");
				if (pressed == 1) {
					g_gameConfig.parity++;
					if (g_gameConfig.parity > 3) {
						g_gameConfig.parity = 0;
					}
				} else if (pressed == 2) {
					if (g_gameConfig.parity == 0) {
						g_gameConfig.parity = 3;
					} else {
						g_gameConfig.parity--;
					}
				}

				textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_COMBAT_FLOW_CONTROL), 12);
				FrontendText_Draw(12, FrontendString_Get(STR_COMBAT_FLOW_CONTROL), 460 - textWidth, 200,
								  g_colorLightBlue);
				pressed = FrontendButton_DrawMenuButton(
					470, 200, FrontendString_Get(g_gameConfig.flowControl + STR_COMBAT_FC_NONE), 12,
					g_colorPaleBlue, 25, 0, "settingsound");
				if (pressed == 1) {
					g_gameConfig.flowControl++;
					if (g_gameConfig.flowControl > 4) {
						g_gameConfig.flowControl = 0;
					}
				} else if (pressed == 2) {
					if (g_gameConfig.flowControl == 0) {
						g_gameConfig.flowControl = 4;
					} else {
						g_gameConfig.flowControl--;
					}
				}

				textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_CONFIG_RESTORE_DEFAULTS), 12);
				if (FrontendButton_DrawMenuButton(465 - (textWidth >> 1), 230,
												  FrontendString_Get(STR_CONFIG_RESTORE_DEFAULTS), 12,
												  g_colorPaleBlue, 26, 0, "settingsound")) {
					if (FrontendDialog_ShowConfirmDialog(FrontendString_Get(STR_RESTORING_DEFAULTS_WILL1),
														 FrontendString_Get(STR_RESTORING_DEFAULTS_WILL2),
														 FrontendString_Get(STR_RESTORING_DEFAULTS_WILL3),
														 FrontendString_Get(STR_OKAY),
														 FrontendString_Get(STR_CANCEL))) {
						g_gameConfig.comPort = 0;
						g_gameConfig.baudRate = 12;
						g_gameConfig.stopBits = 0;
						g_gameConfig.parity = 0;
						g_gameConfig.flowControl = 0;
					}
				}
				break;
			default:
				break;
		}

		if (g_missionSetupActivePanel == MISSION_SETUP_PANEL_SELECTED_SLOT_EDIT) {
			textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_JOIN_GAME_NAME), 12);
			FrontendText_Draw(12, FrontendString_Get(STR_JOIN_GAME_NAME), 160 - (textWidth >> 1), 280,
							  g_colorLightBlue);
			FrontendDraw_RectAssign(&rect, 70, 300, 250, 320);
			FrontendDraw_FillRectTranslucent(&rect, 0, 0, g_colorSlateBlue);
			if (FrontendText_DrawEditableField(&rect, g_pilotData.multiplayerGameName, 32, 0, 12, NULL)) {
				g_activeTextFieldId = 1;
			}

			textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_PASSWORD), 12);
			FrontendText_Draw(12, FrontendString_Get(STR_PASSWORD), 270, 280, g_colorLightBlue);
			FrontendDraw_RectAssign(&rect, 270, 300, 390, 320);
			if (FrontendButton_DrawMenuButton(
					textWidth + 280, 280, FrontendString_Get(g_gameConfig.requirePassword + STR_CONFIG_NO),
					12, g_colorPaleBlue, 26, 0, "settingsound")) {
				g_gameConfig.requirePassword ^= 1;
			}
			FrontendDraw_FillRectTranslucent(&rect, 0, 0, g_colorSlateBlue);
			if (FrontendText_DrawEditableField(&rect, g_gameConfig.password, 16, 1, 12, NULL)) {
				g_activeTextFieldId = 0;
			}

#ifndef XWA_MODERN
			textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_NETWORK_MODEL), 12);
			FrontendText_Draw(12, FrontendString_Get(STR_NETWORK_MODEL), 410, 280, g_colorLightBlue);
			if (FrontendButton_DrawMenuButton(textWidth + 420, 280,
											  FrontendString_Get(g_gameConfig.asyncFlag + STR_CONFIG_NO), 12,
											  g_colorPaleBlue, 27, 0, "settingsound")) {
				g_gameConfig.asyncFlag ^= 1;
			}

			textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_SERVER_PREDICTION_RATE), 12);
			FrontendText_Draw(12, FrontendString_Get(STR_SERVER_PREDICTION_RATE), 410, 303, g_colorLightBlue);
			textWidth += 10;
			predictionRate = (g_gameConfig.serverUpdateRate - 6) >> 1;
			if (predictionRate > 1) {
				predictionRate = 0;
			}
			if (FrontendButton_DrawMenuButton(textWidth + 410, 303,
											  FrontendString_Get(predictionRate + STR_MEDIUM_PREDICTION), 12,
											  g_colorPaleBlue, 28, 0, "settingsound")) {
				predictionRate ^= 1;
			}
			g_gameConfig.serverUpdateRate = (predictionRate + 3) * 2;
#endif
		}

#ifndef XWA_MODERN
		FrontendDraw_RectAssign(&rect, 120, 351, 219, 425);
		FrontendDraw_RectCopy(&textRect, &rect);
		FrontendDraw_RectClipToBounds(&textRect);
		textColor = g_colorPaleBlue;
		FrontendDraw_RectAssign(&rect, 120, 351, 219, 363);
		if (g_gameConfig.networkType == NET_TRANSPORT_IPX) {
			textColor = g_colorGreen2;
			FrontImage_DrawSprite("sipxbmp", 120, 351);
			FrontendText_DrawCentered(10, FrontendString_Get(STR_IPX), &rect, textColor);
		} else {
			if (FrontendDraw_PointInRect(&textRect, mouseX, mouseY)) {
				textColor = g_colorYellow;
			}
			FrontendText_DrawCentered(10, FrontendString_Get(STR_IPX), &rect, textColor);
			if (FrontendButton_DrawSpriteHitTest(&textRect, "sipxbmp", "sipxbmp", NULL, 10, g_colorLightBlue,
												 50, "settingsound")) {
				g_gameConfig.networkType = NET_TRANSPORT_IPX;
				g_gameConfig.asyncFlag = 0;
				g_frontendSetupNeedsBaseRedraw = 1;
			}
		}

		FrontendDraw_RectAssign(&rect, 220, 351, 319, 425);
		FrontendDraw_RectCopy(&textRect, &rect);
		FrontendDraw_RectClipToBounds(&textRect);
		textColor = g_colorPaleBlue;
		FrontendDraw_RectAssign(&rect, 220, 351, 319, 363);
		if (g_gameConfig.networkType == NET_TRANSPORT_TCPIP) {
			textColor = g_colorGreen2;
			FrontImage_DrawSprite("stcpipbmp", 220, 351);
			FrontendText_DrawCentered(10, FrontendString_Get(STR_TCPIP), &rect, textColor);
		} else {
			if (FrontendDraw_PointInRect(&textRect, mouseX, mouseY)) {
				textColor = g_colorYellow;
			}
			FrontendText_DrawCentered(10, FrontendString_Get(STR_TCPIP), &rect, textColor);
			if (FrontendButton_DrawSpriteHitTest(&textRect, "stcpipbmp", "stcpipbmp", NULL, 10,
												 g_colorLightBlue, 51, "settingsound")) {
				g_gameConfig.networkType = NET_TRANSPORT_TCPIP;
				g_gameConfig.asyncFlag = 1;
				g_frontendSetupNeedsBaseRedraw = 1;
			}
		}

		FrontendDraw_RectAssign(&rect, 320, 351, 419, 425);
		FrontendDraw_RectCopy(&textRect, &rect);
		FrontendDraw_RectClipToBounds(&textRect);
		textColor = g_colorPaleBlue;
		FrontendDraw_RectAssign(&rect, 320, 351, 419, 363);
		if (g_gameConfig.networkType == NET_TRANSPORT_MODEM) {
			textColor = g_colorGreen2;
			FrontImage_DrawSprite("smodembmp", 320, 351);
			FrontendText_DrawCentered(10, FrontendString_Get(STR_MODEM), &rect, textColor);
		} else {
			if (FrontendDraw_PointInRect(&textRect, mouseX, mouseY)) {
				textColor = g_colorYellow;
			}
			FrontendText_DrawCentered(10, FrontendString_Get(STR_MODEM), &rect, textColor);
			if (FrontendButton_DrawSpriteHitTest(&textRect, "smodembmp", "smodembmp", NULL, 10,
												 g_colorLightBlue, 52, "settingsound")) {
				g_gameConfig.networkType = NET_TRANSPORT_MODEM;
				g_gameConfig.asyncFlag = 0;
				g_frontendSetupNeedsBaseRedraw = 1;
			}
		}

		FrontendDraw_RectAssign(&rect, 420, 351, 519, 425);
		FrontendDraw_RectCopy(&textRect, &rect);
		FrontendDraw_RectClipToBounds(&textRect);
		textColor = g_colorPaleBlue;
		FrontendDraw_RectAssign(&rect, 420, 351, 519, 363);
		if (g_gameConfig.networkType == NET_TRANSPORT_SERIAL) {
			textColor = g_colorGreen2;
			FrontImage_DrawSprite("sserialbmp", 420, 351);
			FrontendText_DrawCentered(10, FrontendString_Get(STR_DIRECT_SERIAL), &rect, textColor);
		} else {
			if (FrontendDraw_PointInRect(&textRect, mouseX, mouseY)) {
				textColor = g_colorYellow;
			}
			FrontendText_DrawCentered(10, FrontendString_Get(STR_DIRECT_SERIAL), &rect, textColor);
			if (FrontendButton_DrawSpriteHitTest(&textRect, "sserialbmp", "sserialbmp", NULL, 10,
												 g_colorLightBlue, 53, "settingsound")) {
				g_gameConfig.networkType = NET_TRANSPORT_SERIAL;
				g_gameConfig.asyncFlag = 0;
				g_frontendSetupNeedsBaseRedraw = 1;
			}
		}
#endif

		MultiplayerSetup_AnimateRightBar();
		if (g_frontendRightBarAnimState == 1) {
			FrontendDraw_RectCopy(&rect, &g_frontendSidebarButtonRects[8]);
			if (FrontendButton_DrawSpriteWithHoverText(&rect, "back", "back",
													   (void*)FrontendString_Get(STR_BACK), g_colorPaleBlue,
													   g_colorLightBlue, 240, "jewelsound")) {
				g_frontendRightBarAnimState = 5;
				FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
			}
			FrontendDraw_RectCopy(&rect, &g_frontendSidebarButtonRects[9]);
			if (g_missionSetupActivePanel == MISSION_SETUP_PANEL_SELECTED_SLOT_EDIT) {
				pressed = FrontendButton_DrawSpriteWithHoverText(
					&rect, "connect", "connect", (void*)FrontendString_Get(STR_BEGIN), g_colorPaleBlue,
					g_colorLightBlue, 241, "jewelsound");
			} else {
				pressed = FrontendButton_DrawSpriteWithHoverText(
					&rect, "connect", "connect", (void*)FrontendString_Get(STR_CONNECT), g_colorPaleBlue,
					g_colorLightBlue, 241, "jewelsound");
			}
			if (pressed) {
				g_frontendRightBarAnimState = 2;
				FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
				g_multiplayerSetupPendingTransition = g_missionSetupActivePanel;
			}
		}
	}

	result = Frontend_HandleEscapeQuit(1);
	return result == 1;
}

// FUNCTION: XWA 0x53D7B0
int MultiplayerSetup_DrawBaseScreen(void) {
	FrontendRect rect;

	if (g_missionSetupActivePanel == MISSION_SETUP_PANEL_DEFAULT) {
		FrontImage_DrawSpriteOpaque("background", 0, 0);
		FrontImage_DrawSprite("bighost", 90, 110);
		FrontImage_DrawSprite("bigjoin", 350, 110);
		FrontendDisplay_LockOffscreenSurface();
		FrontImage_DrawSpriteOpaque("background", 0, 0);
		FrontImage_DrawSprite("bighost", 90, 110);
		FrontImage_DrawSprite("bigjoin", 350, 110);
		FrontendDisplay_UnlockOffscreenSurface(1);
	} else {
		FrontImage_DrawSpriteOpaque("background", 0, 0);
#ifndef XWA_MODERN
		FrontImage_DrawSprite("settingbar", 57, 348);
#endif
		switch (g_gameConfig.networkType) {
			case NET_TRANSPORT_IPX:
				FrontImage_GetResourceRect("ipxbmp", &rect);
				FrontImage_DrawSprite("ipxbmp", 320 - ((rect.right - rect.left + 1) >> 1), 120);
				FrontendDraw_RectAssign(&rect, 65, 100, 575, 120);
				FrontendText_DrawCentered(12, FrontendString_Get(STR_IPX), &rect, g_colorPaleBlue);
				break;
			case NET_TRANSPORT_TCPIP:
				if (g_missionSetupActivePanel == MISSION_SETUP_PANEL_SELECTED_SLOT_EDIT) {
					FrontImage_GetResourceRect("tcpipbmp", &rect);
					FrontImage_DrawSprite("tcpipbmp", 320 - ((rect.right - rect.left + 1) >> 1), 120);
					FrontendDraw_RectAssign(&rect, 65, 100, 575, 120);
				} else {
					FrontImage_DrawSprite("tcpipbmp", 70, 120);
					FrontendDraw_RectAssign(&rect, 70, 100, 310, 120);
				}
				FrontendText_DrawCentered(12, FrontendString_Get(STR_TCPIP), &rect, g_colorPaleBlue);
				break;
			case NET_TRANSPORT_MODEM:
				FrontImage_DrawSprite("modembmp", 70, 120);
				FrontendDraw_RectAssign(&rect, 70, 100, 310, 120);
				FrontendText_DrawCentered(12, FrontendString_Get(STR_MODEM), &rect, g_colorPaleBlue);
				break;
			case NET_TRANSPORT_SERIAL:
				FrontImage_DrawSprite("serialbmp", 70, 120);
				FrontendDraw_RectAssign(&rect, 70, 100, 310, 120);
				FrontendText_DrawCentered(12, FrontendString_Get(STR_DIRECT_SERIAL), &rect, g_colorPaleBlue);
				break;
		}
		FrontendDisplay_LockOffscreenSurface();
		FrontImage_DrawSpriteOpaque("background", 0, 0);
#ifndef XWA_MODERN
		FrontImage_DrawSprite("settingbar", 57, 348);
#endif
		switch (g_gameConfig.networkType) {
			case NET_TRANSPORT_IPX:
				FrontImage_GetResourceRect("ipxbmp", &rect);
				FrontImage_DrawSprite("ipxbmp", 320 - ((rect.right - rect.left + 1) >> 1), 120);
				FrontendDraw_RectAssign(&rect, 65, 100, 575, 120);
				FrontendText_DrawCentered(12, FrontendString_Get(STR_IPX), &rect, g_colorPaleBlue);
				break;
			case NET_TRANSPORT_TCPIP:
				if (g_missionSetupActivePanel == MISSION_SETUP_PANEL_SELECTED_SLOT_EDIT) {
					FrontImage_GetResourceRect("tcpipbmp", &rect);
					FrontImage_DrawSprite("tcpipbmp", 320 - ((rect.right - rect.left + 1) >> 1), 120);
					FrontendDraw_RectAssign(&rect, 65, 100, 575, 120);
				} else {
					FrontImage_DrawSprite("tcpipbmp", 70, 120);
					FrontendDraw_RectAssign(&rect, 70, 100, 310, 120);
				}
				FrontendText_DrawCentered(12, FrontendString_Get(STR_TCPIP), &rect, g_colorPaleBlue);
				break;
			case NET_TRANSPORT_MODEM:
				FrontImage_DrawSprite("modembmp", 70, 120);
				FrontendDraw_RectAssign(&rect, 70, 100, 310, 120);
				FrontendText_DrawCentered(12, FrontendString_Get(STR_MODEM), &rect, g_colorPaleBlue);
				break;
			case NET_TRANSPORT_SERIAL:
				FrontImage_DrawSprite("serialbmp", 70, 120);
				FrontendDraw_RectAssign(&rect, 70, 100, 310, 120);
				FrontendText_DrawCentered(12, FrontendString_Get(STR_DIRECT_SERIAL), &rect, g_colorPaleBlue);
				break;
		}
		FrontendDisplay_UnlockOffscreenSurface(1);
	}
	return 1;
}

// FUNCTION: XWA 0x53DBE0
int MultiplayerSetup_AnimateRightBar(void) {
	FrontendRect rightBarRect;
	char rightBarName[32] = "rightbar3";

	rightBarName[8] = (char)(g_frontendRightBarPanelIndex + '0');
	FrontImage_GetResourceRect(rightBarName, &rightBarRect);
	if (g_frontendRightBarAnimState == 0) {
		FrontImage_DrawSprite(rightBarName, rightBarRect.left - rightBarRect.right + 639,
							  rightBarRect.top - rightBarRect.bottom + 479);
		FrontImage_AdvanceSpriteFrame(rightBarName, 1);
		if (FrontImage_GetSpriteFrame(rightBarName) == 9) {
			g_frontendRightBarAnimState = 1;
			return 1;
		}
	} else if (g_frontendRightBarAnimState == 1) {
		FrontImage_DrawSprite(rightBarName, rightBarRect.left - rightBarRect.right + 639,
							  rightBarRect.top - rightBarRect.bottom + 479);
		return 1;
	} else if (g_frontendRightBarAnimState == 2) {
		FrontImage_DrawSprite(rightBarName, rightBarRect.left - rightBarRect.right + 639,
							  rightBarRect.top - rightBarRect.bottom + 479);
		FrontImage_AdvanceSpriteFrame(rightBarName, 1);
		if (!FrontImage_GetSpriteFrame(rightBarName)) {
			g_frontendRightBarAnimState = 3;
			return 1;
		}
	} else if (g_frontendRightBarAnimState == 4) {
		FrontImage_DrawSprite(rightBarName, rightBarRect.left - rightBarRect.right + 639,
							  rightBarRect.top - rightBarRect.bottom + 479);
		FrontImage_AdvanceSpriteFrame(rightBarName, 1);
		if (!FrontImage_GetSpriteFrame(rightBarName)) {
			g_frontendRightBarAnimState = 0;
			g_frontendRightBarPanelIndex = 2;
			FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
			FrontendCursor_SetPos(g_frontendSidebarButtonRects[9].left + 10,
								  g_frontendSidebarButtonRects[9].top + 10);
			return 1;
		}
	} else if (g_frontendRightBarAnimState == 5) {
		FrontImage_DrawSprite(rightBarName, rightBarRect.left - rightBarRect.right + 639,
							  rightBarRect.top - rightBarRect.bottom + 479);
		FrontImage_AdvanceSpriteFrame(rightBarName, 1);
		if (!FrontImage_GetSpriteFrame(rightBarName)) {
			g_frontendRightBarAnimState = 0;
			g_missionSetupActivePanel = MISSION_SETUP_PANEL_DEFAULT;
			g_frontendRightBarPanelIndex = 1;
			g_frontendSetupNeedsBaseRedraw = 1;
			FrontendSound_PlayUISound("panelarm", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
			FrontendCursor_SetPos(g_frontendSidebarButtonRects[9].left + 10,
								  g_frontendSidebarButtonRects[9].top + 10);
		}
	}
	return 1;
}

// FUNCTION: XWA 0x53C0D0
int MultiplayerSetup_Exit(int frameCounter) {
	(void)frameCounter;

	FrontImage_FreeResourceByName("background");
	MultiplayerSetup_FreeTransportSprites();
	Keyboard_FlushCharBuffer();
	Frontend_ResetScrollableControls();
	strcpy(g_pilotData.multiplayerHostName, g_pilotData.multiplayerGameName);
	return 0;
}
