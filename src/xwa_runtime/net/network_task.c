#include "xwa_runtime/net/network_task.h"

#include "xwa/assets/ui_string.h"
#include "xwa/config/game_config.h"
#include "xwa/config/pilot.h"
#include "xwa/frontend/family_transport_room.h"
#include "xwa/frontend/frontend_button.h"
#include "xwa/frontend/frontend_cursor.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_draw.h"
#include "xwa/frontend/frontend_image.h"
#include "xwa/frontend/frontend_input.h"
#include "xwa/frontend/frontend_resources.h"
#include "xwa/frontend/frontend_string.h"
#include "xwa/frontend/frontend_text.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/net/frontend_net.h"
#include "xwa_runtime/frontend/modal_dialogs.h"
#include "xwa_runtime/net/network_packets.h"
#include "xwa_runtime/net/network_session.h"

#include <string.h>

static int s_hosting;
static NetSessionGuid s_joinSession;
static int s_askingPassword;
static int s_missingMission;

/* Draws the same screen as FrontendNet_AccessAllianceNetworkScreen, which the
 * original shows to a player who joins. Returns 1 if the player cancels. */
static int XwaNetworkTask_DrawAccessing(void) {
	FrontendRect rect;
	int cancel = 0;

	FrontendDraw_RectAssign(&rect, 65, 60, 575, 420);
	FrontendText_DrawCentered(15, FrontendString_Get(STR_ACCESSING), &rect, g_colorLightBlue);
	FrontendNet_AnimateAccessAllianceRightBar();
	if (g_frontendRightBarAnimState == 1) {
		FrontendDraw_RectCopy(&rect, &g_frontendSidebarButtonRects[9]);
		cancel = FrontendButton_DrawSpriteWithHoverText(&rect, "back", "back",
														(void*)FrontendString_Get(STR_CANCEL),
														g_colorPaleBlue, g_colorLightBlue, 8, "buttonsound");
	}
	if (Keyboard_BufferContains(27)) {
		Keyboard_FlushCharBuffer();
		cancel = 1;
	}
	return cancel;
}

int XwaNetworkTask_Host(void) {
	int result;

	if (!s_hosting) {
		const char info[2] = { (char)(g_pilotData.pilotRating + 1), 0 };
		XwaNetworkSession_BeginHost(info, g_pilotData.name, g_pilotData.multiplayerGameName);
		s_hosting = 1;
		g_frontendRightBarAnimState = 0;
		FrontImage_SetSpriteFrame("rightbar1", 0);
		FrontendDisplay_EnableOffscreenRestore();
		FrontendCursor_Show();
	}
	if (XwaNetworkTask_DrawAccessing()) {
		XwaNetworkSession_Leave();
		s_hosting = 0;
		return 0;
	}
	result = XwaNetworkSession_Tick();
	if (result == XWA_NETWORK_PENDING) {
		return result;
	}
	s_hosting = 0;
	if (!result) {
		XwaNetworkTask_ShowError(XwaNetworkSession_GetStatus().error);
	}
	return result;
}

void XwaNetworkTask_BeginJoin(const NetSessionGuid* session) {
	const char info[2] = { (char)(g_pilotData.pilotRating + 1), 0 };
	GUID room;

	s_joinSession = *session;
	s_askingPassword = 0;
	/* The list screen has loaded the mission's number. */
	s_missingMission = !XwaNetworkPackets_HasMission();
	if (s_missingMission) {
		return;
	}
	memcpy(&room, session, sizeof(room));
	XwaNetworkSession_BeginJoin(info, g_pilotData.name, &room);
}

int XwaNetworkTask_UpdateJoin(void) {
	XwaNetworkSessionState state;
	int result;

	if (s_askingPassword) {
		if (!XwaModalDialog_TakeLabeledTextResult(&result)) {
			return XWA_NETWORK_PENDING;
		}
		s_askingPassword = 0;
		if (!result) {
			return 0;
		}
		XwaNetworkTask_BeginJoin(&s_joinSession);
	}
	if (s_missingMission) {
		XwaNetworkTask_ShowMissingMission();
		return 0;
	}
	state = XwaNetworkSession_GetStatus().state;
	if (state == XWA_NETWORK_SESSION_ADMISSION || state == XWA_NETWORK_SESSION_ESTABLISHED) {
		return 1;
	}
	result = XwaNetworkSession_Tick();
	if (!result) {
		XwaNetworkTask_ShowError(XwaNetworkSession_GetStatus().error);
	}
	return result;
}

void XwaNetworkTask_AskPassword(void) {
	s_askingPassword = 1;
	XwaModalDialog_BeginLabeledText(FrontendString_Get(STR_WRONG_PASSWORD1), g_gameConfig.password,
									sizeof(g_gameConfig.password), NULL, FrontendString_Get(STR_OKAY),
									FrontendString_Get(STR_CANCEL));
}

void XwaNetworkTask_ShowMissingMission(void) {
	XwaModalDialog_ShowMessage("The host chose a mission that you don't have.",
							   "All players need the same game files and mods.", NULL);
}

void XwaNetworkTask_ShowError(AeronDplayDirectoryError error) {
	const char* line1;
	const char* line2 = "";

	switch (error) {
		case AERON_DPLAY_DIRECTORY_ERROR_NOT_CONFIGURED:
			line1 = "The address of the lobby server is missing.";
			line2 = "Check network.lobby_url in config.yaml.";
			break;
		case AERON_DPLAY_DIRECTORY_ERROR_INVALID_REQUEST:
			line1 = "The lobby server did not accept this game.";
			break;
		case AERON_DPLAY_DIRECTORY_ERROR_INCOMPATIBLE:
			line1 = "This game uses another version.";
			break;
		case AERON_DPLAY_DIRECTORY_ERROR_FULL:
			line1 = "This game is full.";
			break;
		case AERON_DPLAY_DIRECTORY_ERROR_NOT_JOINABLE:
			line1 = "This game does not accept players now.";
			break;
		case AERON_DPLAY_DIRECTORY_ERROR_CLOSED:
		case AERON_DPLAY_DIRECTORY_ERROR_NOT_FOUND:
			line1 = "This game does not exist any more.";
			break;
		case AERON_DPLAY_DIRECTORY_ERROR_TIMEOUT:
			line1 = "The connection took too long.";
			line2 = "Please try again.";
			break;
		case AERON_DPLAY_DIRECTORY_ERROR_CONNECTION_FAILED:
			line1 = "The connection to the game failed.";
			line2 = "Please try again.";
			break;
		default:
			line1 = "The lobby server does not answer.";
			line2 = "Please try again.";
			break;
	}
	XwaModalDialog_ShowMessage(line1, line2, NULL);
}
