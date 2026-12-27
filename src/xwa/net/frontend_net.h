#ifndef XWA_NET_FRONTEND_NET_H
#define XWA_NET_FRONTEND_NET_H

#include "xwa/net/net_types.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	/* The hosts and the players must have the same version. */
	FRONTEND_NET_VERSION = 0x302E32,
};

typedef struct MpRosterEntry {
	char name[14];
	int32_t playerId;
	int32_t pilotRating;
	uint8_t gap_16[20];
} MpRosterEntry;

typedef struct FrontendNetPacket {
	uint32_t packetType;
	uint8_t payload[508];
} FrontendNetPacket;

/* One game in the list of the join screen. queryState is 1 if the host answered that
   its game has already started. */
typedef struct FrontendNetSessionEntry {
	char gameName[32];
	NetSessionGuid sessionGuid;
	unsigned int playersNeeded;
	unsigned int lastQueryTick;
	unsigned int version;
	uint8_t passwordRequired;
	uint8_t queryState;
} FrontendNetSessionEntry;

typedef char xwa_frontend_net_packet_size[(sizeof(FrontendNetPacket) == 0x200) ? 1 : -1];

extern MpRosterEntry g_mpRoster[8];
extern int g_mpRosterReadyFlags[8];
extern int g_missionSetupIsHost;
extern int g_localPilotNetworkPlayerIndex;
extern int g_frontendChatTeamOnly;
extern int g_frontendNetPacketArg0;
extern int g_frontendNetPacketArg1;
extern int g_frontendNetPacketSenderPlayerId;
extern const GUID g_frontendNetXwaDirectPlayAppGuid;
extern FrontendNetPacket g_frontendNetPacketScratch;

int FrontendNet_DrawJoinGameList(int frameCounter);
int FrontendNet_JoinGameScreen(int frameCounter);
int FrontendNet_AccessAllianceNetworkScreen(int frameCounter);
int FrontendNet_AnimateAccessAllianceRightBar(void);
int FrontendNet_DrawJoinGameMissionBriefing(void);
int FrontendNet_DrawJoinGamePlayerRoster(void);
int FrontendNet_HostGameExit(int frameCounter);
int FrontendNet_HostGameScreen(int frameCounter);
int FrontendNet_IsTeamLocalPlayer(int team);
int FrontendNet_ProcessNetworkPackets(void);
int FrontendNet_UpdateAndDrawPanel(int frameCounter);
int FrontendNet_ConnectToSelectedGameScreen(int frameCounter);
int FrontendNet_DrawJoinGameSidebarsAndQueryAll(void);
int FrontendNet_MakeSessionGuidKey(NetSessionGuid sessionGuid);
int FrontendNet_RefreshSessionList(void);
int FrontendNet_CompareSessionListEntries(const FrontendNetSessionEntry* lhs,
										  const FrontendNetSessionEntry* rhs);
int FrontendNet_SortSessions(void);
int FrontendNet_ProbeAllSessions(void);
int FrontendNet_ProbeSessionByIndex(int sessionIdx);
int MpRoster_CompactActiveEntries(void);
int CombatSim_ClearDisconnectedSlotOwners(void);

#ifdef __cplusplus
}
#endif

#endif
