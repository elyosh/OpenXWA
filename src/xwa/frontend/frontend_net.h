#ifndef XWA_FRONTEND_FRONTEND_NET_H
#define XWA_FRONTEND_FRONTEND_NET_H

#include "xwa/net/net_types.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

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

typedef char xwa_frontend_net_packet_size[(sizeof(FrontendNetPacket) == 0x200) ? 1 : -1];

extern MpRosterEntry g_mpRoster[8];
extern int g_mpRosterReadyFlags[8];
extern int g_missionSetupIsHost;
extern int g_localPilotNetworkPlayerIndex;
extern int g_frontendChatTeamOnly;
extern int g_frontendNetPacketArg0;
extern int g_frontendNetPacketArg1;
extern int g_frontendNetPacketSenderPlayerId;
extern GUID g_frontendNetXwaDirectPlayAppGuid;
extern FrontendNetPacket g_frontendNetPacketScratch;

int FrontendNet_JoinGameScreen(int frameCounter);
int FrontendNet_HostGameExit(int frameCounter);
int FrontendNet_HostGameScreen(int frameCounter);
int FrontendNet_IsTeamLocalPlayer(int team);
int FrontendNet_ProcessNetworkPackets(void);
int FrontendNet_UpdateAndDrawPanel(int frameCounter);
int MpRoster_CompactActiveEntries(void);
int CombatSim_ClearDisconnectedSlotOwners(void);

#ifdef __cplusplus
}
#endif

#endif
