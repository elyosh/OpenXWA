// FLAGS: XWA /O2 /G6

#include "xwa/frontend/frontend_escape.h"

#include "xwa/config/game_config.h"
#include "xwa/config/pilot.h"
#include "xwa/frontend/frontend_button.h"
#include "xwa/frontend/frontend_cursor.h"
#include "xwa/frontend/frontend_draw.h"
#include "xwa/frontend/frontend_input.h"
#include "xwa/frontend/frontend_mission_session.h"
#include "xwa/frontend/frontend_net.h"
#include "xwa/frontend/frontend_screen.h"
#include "xwa/frontend/net_transport.h"
#include "xwa/net/net_packets.h"
#include "xwa/util/debug.h"
#ifdef XWA_MODERN
#include "xwa_runtime/frontend/options_datapad.h"
#endif

// FUNCTION: XWA 0x5298A0
int Frontend_SavePersistentState(void) {
	Pilot_Save(0);
	Config_Write();
	return 1;
}

// FUNCTION: XWA 0x529330
int Frontend_HandleEscapeQuit(int sessionContext) {
	int mouseX;
	int mouseY;
	int quitConfirmed;
#ifndef XWA_MODERN
	FrontendRect rc;
#endif

	FrontendCursor_GetPos(&mouseX, &mouseY);
	quitConfirmed = 0;
#ifdef XWA_MODERN
	quitConfirmed = XwaOptionsDatapad_UpdateEscape();
#else
	if (Keyboard_BufferContains(27)) {
		Keyboard_FlushCharBuffer();
		FrontendDraw_RectAssign(&rc, 0, 0, 639, 479);
		g_configDatapadQuitConfirmed = 0;
		FrontendScreen_RunModal(Config_OptionsDatapadUpdate, &rc);
		quitConfirmed = g_configDatapadQuitConfirmed;
	}
#endif
	if (quitConfirmed) {
		switch (sessionContext) {
			case 4:
				if (g_frontendMissionSessionMode != FRONTEND_MISSION_SESSION_SINGLEPLAYER) {
					if (Net_IsHost()) {
						g_frontendNetPacketScratch.packetType = NET_PACKET_SESSION_CANCELLED;
						Net_SendPacketAndFlush(0, &g_frontendNetPacketScratch, 4);
					} else {
						g_frontendNetPacketScratch.packetType = NET_PACKET_PLAYER_LEFT;
						Net_SendPacketAndFlush(Net_GetHostPlayerId(), &g_frontendNetPacketScratch, 4);
					}
				}
				break;
			case 1:
				if (g_frontendMissionSessionMode != FRONTEND_MISSION_SESSION_SINGLEPLAYER) {
					if (Net_IsHost()) {
						g_frontendNetPacketScratch.packetType = NET_PACKET_HOST_CANCELLED;
						Net_SendPacketAndFlush(0, &g_frontendNetPacketScratch, 4);
					} else {
						g_frontendNetPacketScratch.packetType = NET_PACKET_PLAYER_LEFT;
						Net_SendPacketAndFlush(Net_GetHostPlayerId(), &g_frontendNetPacketScratch, 4);
					}
				}
				break;
			default:
				Config_Write();
				Net_ShutdownDirectPlaySessionForQuit();
				FrontendButton_DisableOverlayText();
#ifdef XWA_MODERN
				DebugPrintf(NULL);
#else
				DebugPrintf();
#endif
				return 1;
		}

		Config_Write();
		Net_ShutdownDirectPlaySessionForQuit();
		FrontendButton_DisableOverlayText();
#ifdef XWA_MODERN
		DebugPrintf(NULL);
#else
		DebugPrintf();
#endif
		return 1;
	}
	return 0;
}
