#ifndef XWA_NET_FLIGHT_NET_H
#define XWA_NET_FLIGHT_NET_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#pragma pack(push, 1)
typedef struct FlightNetOptionsWire {
	uint32_t flightResolutionMode;
	uint32_t pilotRating;
	int32_t cockpitLookAvailable;
	int32_t cockpitToggleAvailable;
	uint32_t throttlePreset0;
	uint32_t laserPreset0;
	uint32_t shieldPreset0;
	uint32_t beamPreset0;
	uint32_t throttlePreset1;
	uint32_t laserPreset1;
	uint32_t shieldPreset1;
	uint32_t beamPreset1;
	uint32_t yawRollSwap;
} FlightNetOptionsWire;

typedef struct FlightNetOptionsPacket {
	uint32_t packetType;
	FlightNetOptionsWire options;
} FlightNetOptionsPacket;

typedef struct FlightNetRosterOptionsPacket {
	uint32_t packetType;
	uint32_t newNet;
	FlightNetOptionsWire options[8];
} FlightNetRosterOptionsPacket;

typedef struct FlightNetTauntPacket {
	uint32_t packetType;
	uint32_t playerIdx;
	char taunts[280];
} FlightNetTauntPacket;
#pragma pack(pop)

typedef char flight_net_options_wire_size[(sizeof(FlightNetOptionsWire) == 52) ? 1 : -1];
typedef char flight_net_options_packet_size[(sizeof(FlightNetOptionsPacket) == 56) ? 1 : -1];
typedef char flight_net_roster_options_packet_size[(sizeof(FlightNetRosterOptionsPacket) == 424) ? 1 : -1];
typedef char flight_net_taunt_packet_size[(sizeof(FlightNetTauntPacket) == 288) ? 1 : -1];

extern int g_flightNetResyncPlayerDplayId;
extern int g_playerAbortFlags[8];
extern int g_pingIndicator;
extern int g_lagIndicator;
extern uint32_t g_flightNetScratchPacket[128];
extern uint32_t g_flightNetInputDeltaBatchPacket[128];
extern int g_flightNetInputDeltaBatchLen;
extern int g_flightNetLastInputBatchSendTime;
extern int g_flightNetInputBatchIntervalTicks;
extern const int g_flightNetSmallSessionPlayerThreshold;
extern int g_playerConnected[8];
extern char g_playerTauntText[8][280];

char* FlightNet_GetStatusPlayerName(void);
int FlightNet_BroadcastStillLoadingPulse(void);
int FlightNet_SendStillLoadingPulse(void);
int FlightNet_BroadcastLocalPlayerLeft(void);
int FlightNet_BroadcastPlayerDisconnected(int playerIdx);
int FlightNet_BroadcastPlayerAbort(int playerIdx);
int FlightNet_SyncPlayerOptionsAndTaunts(void);
int FlightNet_SendWorldChecksumToLocalPlayer(const int* worldChecksum, const int* peerChecksum,
											 int checksumDwordCount);
int FlightNet_BroadcastWorldChecksum(const int* worldChecksum, const int* peerChecksum,
									 int checksumDwordCount);
void FlightNet_MarkPilotNetworkPlayerLeft(int playerIdx);
void FlightNet_ProcessIncomingPackets(void);
int FlightNet_WaitForMissionStart(void);
int FlightNet_WaitForWorldStateChunkAcks(int directPlayId, int chunkCount);
int FlightNet_SendWorldStateResyncApplyRequest(int directPlayId, int worldStateSize);
int FlightNet_SendWorldStateResyncToPlayer(int directPlayId, uint8_t* worldState, int worldStateSize);
int FlightNet_SampleAndSendInput(void);

#ifdef __cplusplus
}
#endif

#endif
