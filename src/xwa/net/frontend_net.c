// FLAGS: XWA /O2 /G6
#include "xwa/net/frontend_net.h"

#include "xwa/frontend/frontend_image.h"
#include "xwa/frontend/frontend_resources.h"
#include "xwa/frontend/frontend_scrollbar.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/net/net.h"

#include <string.h>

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
GUID g_frontendNetXwaDirectPlayAppGuid;
// GLOBAL: XWA 0x9EB600
FrontendNetPacket g_frontendNetPacketScratch;

// FUNCTION: XWA 0x56D9C0
int FrontendNet_DrawJoinGameList(int frameCounter) {
	(void)frameCounter;

	/* TODO: Reimplement FrontendNet_DrawJoinGameList @ 0x56D9C0. */
	return 0;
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
	/* TODO: Reimplement FrontendNet_AnimateAccessAllianceRightBar @ 0x56ED70. */
	return 0;
}

// FUNCTION: XWA 0x56EF30
int FrontendNet_DrawJoinGameMissionBriefing(void) {
	/* TODO: Reimplement FrontendNet_DrawJoinGameMissionBriefing @ 0x56EF30. */
	return 0;
}

// FUNCTION: XWA 0x56F180
int FrontendNet_DrawJoinGamePlayerRoster(void) {
	/* TODO: Reimplement FrontendNet_DrawJoinGamePlayerRoster @ 0x56F180. */
	return 0;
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
	(void)frameCounter;

	/* TODO: Reimplement FrontendNet_HostGameScreen @ 0x571910. */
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
	/* TODO: Reimplement FrontendNet_RefreshSessionList @ 0x570700. */
	return 0;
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
	/* TODO: Reimplement FrontendNet_SortSessions @ 0x570B10. */
	return 0;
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
