#ifndef XWA_NET_NET_H
#define XWA_NET_NET_H

#include "aeron/compat/dplay.h"
#include "xwa/net/net_types.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct NetPlayerInfo {
	char playerName[16];
	char sessionName[16];
	int32_t playerId;
	int32_t readyFlag;
} NetPlayerInfo;

typedef struct NetPlayerConnectionStats {
	int32_t playerId;
	uint32_t latencyTotalMs;
	int32_t packetCount;
	int32_t packetDropCount;
	int32_t packetRetryCount;
	uint32_t latencySampleCount;
} NetPlayerConnectionStats;

/* DirectPlay's message for a name change. The two names follow the structure, the short one first. */
typedef struct NetPlayerNameMessage {
	DPMSG_SETPLAYERORGROUPNAME header;
	char names[512 - sizeof(DPMSG_SETPLAYERORGROUPNAME)];
} NetPlayerNameMessage;

/* The first packet that the host sends to a new player: the state of the reliable queue for each player. */
typedef struct NetRosterPeerRecord {
	int32_t directPlayId;
	uint8_t prevRecvSeqChannelA;
	uint8_t prevRecvSeqChannelB;
	uint8_t recvSeqChannelA;
	uint8_t recvSeqChannelB;
} NetRosterPeerRecord;

typedef struct NetRosterSyncPacket {
	uint32_t packetType;
	uint32_t unused;
	uint32_t peerCount;
	uint32_t hostTimestamp;
	NetRosterPeerRecord peers[40];
} NetRosterSyncPacket;

typedef char xwa_net_player_info_size[(sizeof(NetPlayerInfo) == 0x28) ? 1 : -1];
typedef char xwa_net_player_connection_stats_size[(sizeof(NetPlayerConnectionStats) == 0x18) ? 1 : -1];

extern NetPlayerConnectionStats g_netPlayerConnectionStats[40];

int Net_PumpIncomingPackets(void);
int Net_SetNetworkPort(const unsigned short* port);
int Net_SetSerialPortSettings(const NetSerialPortSettings* serialSettings);
int Net_StartNetworkSession(GUID appGuid, const char* localPlayerInfo, const char* localPlayerName,
							int isHost, const char* sessionName, NetworkTransportType networkType,
							int waitForPlayerCount, int unusedA11, const char* connectionAddress,
							const GUID* joinSessionInstanceGuid);
int Net_CountReadyPlayers(void);
void Net_ClearPlayerReadyFlags(void);
int NetSession_ImportRuntimeState(
	IDirectPlay4A** dplayInterfaceOut, GUID* appGuidOut, GUID* sessionGuidOut, int* groupIdOut,
	int* hostPlayerIdOut, NetPlayerInfo* localPlayerOut, NetQueuedPacket* recvQueueOut, int* recvQueueReadOut,
	int* recvQueueCountOut, int* recvQueueWriteOut, NetReliablePeerSlot* reliablePeerSlotsOut,
	unsigned int* reliablePeerSlotCountOut, int* broadcastSeqCounterOut, uint8_t* broadcastPayloadOut,
	int* broadcastPayloadLengthOut, int* broadcastPendingFlushOut, int* groupSeqCounterOut,
	uint8_t* groupPayloadOut, int* groupPayloadLengthOut, int* groupPendingFlushOut,
	NetQueuedPacket* sentHistoryOut, int* sentHistoryWriteIndexOut);
int NetSession_ExportRuntimeState(
	IDirectPlay4A** dplayInterface, const GUID* appGuid, const GUID* sessionGuid, const int* groupId,
	const int* hostPlayerId, const NetPlayerInfo* localPlayer, const NetQueuedPacket* recvQueue,
	const int* recvQueueRead, const int* recvQueueCount, const int* recvQueueWrite,
	const NetReliablePeerSlot* reliablePeerSlots, const unsigned int* reliablePeerSlotCount,
	const int* broadcastSeqCounter, const uint8_t* broadcastPayload, const int* broadcastPayloadLength,
	const int* broadcastPendingFlush, const int* groupSeqCounter, const uint8_t* groupPayload,
	const int* groupPayloadLength, const int* groupPendingFlush, const NetQueuedPacket* sentHistory,
	const int* sentHistoryWriteIndex, NetQueuedPacket* sentType2Packets, const int* sentType2WriteIndex);
NetPlayerInfo* Net_GetPlayerRoster(int* outCount);
unsigned int Net_GetAverageLatencyMs(int playerId);
int Net_SetPlayerLatencyMs(int playerId, int latencyMs);
int Net_GetPacketDropRateBasisPoints(int playerId);
int Net_GetPlayerPacketCount(int playerId);
int Net_GetPlayerPacketDropCount(int playerId);
int Net_GetPlayerPacketRetryCount(int playerId);
int Net_SetPlayerPacketCount(int playerId, int packetCount);
int Net_SetPlayerPacketDropCount(int playerId, int packetDropCount);
int Net_SetPlayerPacketRetryCount(int playerId, int packetRetryCount);
int Net_DisableAutoDialRegistrySetting(void);
int Net_RestoreAutoDialRegistrySetting(void);
int Net_WaitForShutdownHandshakeAcks(void);
HRESULT Net_BuildDirectPlayAddress(NetworkTransportType networkType, const char* address,
								   IDirectPlayLobby3A* directPlayLobby, void** outConnectionBuffer,
								   uint32_t* outConnectionBufferSize);
int Net_OpenDirectPlaySession(GUID appGuid, int isHost, const char* sessionName,
							  NetworkTransportType networkType, const char* connectionAddress,
							  const GUID* joinSessionInstanceGuid);
int Net_HostDirectPlaySession(const char* sessionName);
int Net_JoinDirectPlaySession(const char* sessionName, const GUID* sessionInstanceGuid);
const GUID* Net_FindSessionByInstanceGuid(const GUID* sessionInstanceGuid);
int AERON_DXAPI Net_EnumSessionsMatchInstanceGuidCallback(const DPSESSIONDESC2* sessionDesc,
														  uint32_t* timeoutMs, uint32_t flags, void* context);
const GUID* Net_FindSessionByName(const char* sessionName);
int AERON_DXAPI Net_EnumSessionsMatchNameCallback(const DPSESSIONDESC2* sessionDesc, uint32_t* timeoutMs,
												  uint32_t flags, void* context);
int AERON_DXAPI Net_EnumModemAddressElementCallback(const GUID* dataTypeGuid, uint32_t dataSize,
													const void* data, void* context);
HRESULT Net_EnumerateModemDevices(void);
NetModemDeviceList* Net_GetModemDeviceNames(void);
int Net_SetSelectedModemDevice(unsigned int selectedIndex);
int Net_GetLocalPlayerId(void);
int Net_GetPlayerCount(void);
int Net_DidReadyPlayerLeaveThisFrame(void);
NetPlayerInfo* Net_FindPlayer(int playerId);
int Net_MarkPlayerReadyNoLock(int playerId);
void Net_ClearPlayerReadyFlag(int playerId);
int Net_IsPlayerReady(int playerId);
int Net_SetPlayerReady(int playerId);
int Net_UpdateKeepaliveSequences(void);
int Net_SendSequenceKeepalives(void);
void Net_ShutdownDirectPlaySession(void);
void Net_ShutdownDirectPlaySessionNoJoinAbort(void);
int Net_ShutdownDirectPlaySessionEx(int suppressRestart, int allowJoinAbortExit);
int Net_RefreshPlayerRoster(void);
int AERON_DXAPI Net_EnumPlayersCallback(DPID playerId, uint32_t playerType, const DPNAME* name,
										uint32_t flags, void* context);
int Net_CreateDirectPlayPlayer(const char* longPlayerInfo, const char* shortPlayerName);
const GUID* Net_GetDirectPlayServiceProviderGuid(NetworkTransportType networkType);
void Net_ShutdownDirectPlaySessionForQuit(void);
int Net_IsHost(void);
int Net_HasQueuedPacketTypeOrBacklog(int packetType);
int Net_HasQueuedJoinRequestOrBacklog(void);
int* Net_GetNextAppPacket(int* outSenderId, unsigned int* outPacketSize);
void Net_HandleFrontendRosterPacket(int packetType, const void* packet);
int* Net_DequeueIncomingPacket(int* outSenderId, unsigned int* outPacketSize);
int* Net_WaitForAppPacket(int* outSenderId, unsigned int* outPacketSize, int timeoutSeconds);
int Net_SendPacketAndFlush(int toPlayerId, const void* packet, unsigned int packetSize);
int Net_SendPacketInternal(int toPlayerId, const void* packet, unsigned int packetSize);
int Net_SendDirectPlayPacket(int destPlayerId, const void* packet, int packetSize, int flags);
int Net_SendSequencedDirectPlayPacket(int destPlayerId, int sequenceMode, int sequenceId, const void* packet,
									  unsigned int packetSize);
int Net_EnumerateAppSessions(GUID appGuid, NetSessionEnumEntry* outSessions, int maxSessions,
							 NetworkTransportType networkType);
int AERON_DXAPI Net_EnumerateAppSessionsCallback(const DPSESSIONDESC2* sessionDesc, uint32_t* timeoutMs,
												 uint32_t flags, void* context);
int Net_CompareSessionEnumEntriesByName(const NetSessionEnumEntry* lhs, const NetSessionEnumEntry* rhs);
int Net_GetHostPlayerId(void);
void Net_ClearPlayerReadyFlagWithLockGuard(int playerId);
int Net_SetPlayerNameWithLockGuard(int playerId, const char* longName, const char* shortName);
int Net_ResetRosterToLocalPlayerWithLockGuard(void);
int NetSession_CompactReliablePeerSlotsForRoster(void);
unsigned int Net_AddSequence(int directPlayId);
int Net_CheckAndRecordIncomingSequence(int playerId, int sequenceId, int useChannel0, int useChannel2);
int Net_FindQueuedSequencedPacket(int unusedQueueIndex, int sequenceId, int useChannel0, int useChannel2,
								  int sequenceEntryIndex);
int Net_RemoveIncomingPacketAtIndex(unsigned int queueIndex);

#ifdef __cplusplus
}
#endif

#endif
