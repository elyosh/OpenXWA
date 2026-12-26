// FLAGS: XWA /O2 /G6

#include "xwa/net/net.h"
#include "aeron/byte_order.h"

#include "xwa/audio/music.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_draw.h"
#include "xwa/frontend/frontend_resources.h"
#include "xwa/frontend/frontend_state.h"
#include "xwa/net/frontend_net.h"
#include "xwa/net/net_packets.h"
#include "xwa/net/net_session.h"
#include "xwa/util/time.h"
#include "xwa_runtime/compat/win32_api.h"

#include <stdio.h>
#include <string.h>

#ifndef XWA_MODERN
// GLOBAL: XWA 0x7829D0
static uint8_t g_netSavedEnableAutoDialValue[5];
// GLOBAL: XWA 0x7829D8
int g_netActiveTransportType;
// GLOBAL: XWA 0x7829DC
int g_netSessionStartContinue;
// GLOBAL: XWA 0x782DD4
static int g_netAutoDialRegistryChanged;
#endif
// GLOBAL: XWA 0x5AB8D0
const GUID g_netXwaDirectPlayAppGuid = {
	0x09438c20u,
	0xe01fu,
	0x11cfu,
	{ 0x86u, 0x81u, 0x11u, 0xaau, 0x15u, 0x3du, 0x4eu, 0x58u },
};
// GLOBAL: XWA 0x7829E0
static GUID g_netMatchedSessionInstanceGuid;
// GLOBAL: XWA 0x7829F8
static GUID g_netDirectPlayServiceProviderGuidScratch;
// GLOBAL: XWA 0x782DC8
static int g_netEnumSessionCount;
// GLOBAL: XWA 0x782DCC
static int g_netMatchedSessionFound;
// GLOBAL: XWA 0x782DD0
static int g_netEnumSessionCapacity;
// GLOBAL: XWA 0x782A08
NetPlayerConnectionStats g_netPlayerConnectionStats[40];

#ifndef XWA_MODERN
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
#endif

// FUNCTION: XWA 0x52C130
int Net_PumpIncomingPackets(void) {
	/*
	 * Original 0x52C130 pumps IDirectPlay4::Receive, decodes the compact
	 * reliable-packet stream, and queues packets into g_netSessionRecvQueue.
	 * DirectPlay is a legacy platform boundary in the port; local delivery is
	 * handled by NetSession_SendPacket and related helpers instead.
	 *
	 * TODO: Replace this boundary stub with Aeron-backed network ingress when
	 * multiplayer transport is implemented.
	 */
	return 0;
}

// FUNCTION: XWA 0x531670
int Net_SetNetworkPort(const unsigned short* port) {
	g_frontState.networkPort = *port;
	return 1;
}

// FUNCTION: XWA 0x531690
int Net_SetSerialPortSettings(const NetSerialPortSettings* serialSettings) {
	g_frontState.netSerialPortSettings = *serialSettings;
	return 1;
}

#ifdef XWA_MODERN
// FUNCTION: XWA 0x52B3A0
int Net_StartNetworkSession(GUID appGuid, const char* localPlayerInfo, const char* localPlayerName,
							int isHost, const char* sessionName, NetworkTransportType networkType,
							int waitForPlayerCount, int unusedA11, const char* connectionAddress,
							const GUID* joinSessionInstanceGuid) {
	(void)unusedA11;
	{
		char displaySessionName[32];

		(void)appGuid;
		(void)connectionAddress;
		(void)joinSessionInstanceGuid;
		if (networkType == NET_TRANSPORT_TCPIP) {
			strcpy(displaySessionName, "TCPIP game.");
		} else if (networkType == NET_TRANSPORT_MODEM) {
			strcpy(displaySessionName, "Dial a New Number.");
		} else if (networkType == NET_TRANSPORT_SERIAL) {
			strcpy(displaySessionName, "Direct serial game.");
		} else if (sessionName[0] != '\0') {
			strncpy(displaySessionName, sessionName, sizeof(displaySessionName));
			displaySessionName[sizeof(displaySessionName) - 1] = '\0';
		} else {
			snprintf(displaySessionName, sizeof(displaySessionName), "%s's Game.", localPlayerName);
		}

		g_frontState.netIsHost = isHost;
		if (!NetSession_InitGameSession(displaySessionName, localPlayerName, 1, sessionName, networkType,
										waitForPlayerCount > 0 ? waitForPlayerCount : 1, 0)) {
			return 0;
		}
		strncpy(g_frontState.netPlayers[0].playerName, localPlayerInfo,
				sizeof(g_frontState.netPlayers[0].playerName));
		g_frontState.netPlayers[0].playerName[sizeof(g_frontState.netPlayers[0].playerName) - 1] = '\0';
		strncpy(g_frontState.netPlayers[0].sessionName, localPlayerName,
				sizeof(g_frontState.netPlayers[0].sessionName));
		g_frontState.netPlayers[0].sessionName[sizeof(g_frontState.netPlayers[0].sessionName) - 1] = '\0';
		return 1;
	}
}
#else
// FUNCTION: XWA 0x52B3A0
int Net_StartNetworkSession(GUID appGuid, const char* localPlayerInfo, const char* localPlayerName,
							int isHost, const char* sessionName, NetworkTransportType networkType,
							int waitForPlayerCount, int unusedA11, const char* connectionAddress,
							const GUID* joinSessionInstanceGuid) {
	(void)unusedA11;
	{
		uint32_t startTick;
		int hostPlayerId;
		uint32_t hostTimestamp;
		int wasBackBufferLocked;
		char modemSessionName[32] = "Dial a New Number.";
		char tcpIpSessionName[32] = "TCPIP game.";
		unsigned int packetSize;
		uint32_t ackPacket[6];
		char displaySessionName[32];
		char serialSessionName[32] = "Direct serial game.";
		DPCAPS caps;
		NetReliablePeerSlot savedHostPeer;
		char errorText[256];
		g_netSessionStartContinue = 1;
		startTick = GetTickCount();
		for (;;) {
			unsigned int slot;
			const GUID* providerGuid;
			int localPlayerId;
			wasBackBufferLocked = g_frontState.backBufferLocked;
			FrontendDisplay_UnlockBackBuffer();
			Net_DisableAutoDialRegistrySetting();
			g_frontState.netAppGuid = g_netXwaDirectPlayAppGuid;
			g_frontState.netRuntimeRecvHistoryCount = 0;
			g_frontState.netRuntimeBroadcastSeqCounter = 0;
			g_frontState.netRuntimeBroadcastPendingPayload.pendingFlush = 1;
			g_frontState.netRuntimeBroadcastPendingPayload.payload[0] = NET_PACKET_NOP;
			g_frontState.netRuntimeBroadcastPendingPayload.payloadLength = 1;
			g_frontState.netRuntimeGroupSeqCounter = 0;
			g_frontState.netRuntimeGroupPendingPayload.pendingFlush = 1;
			g_frontState.netRuntimeGroupPendingPayload.payload[0] = NET_PACKET_NOP;
			g_frontState.netRuntimeGroupPendingPayload.payloadLength = 1;
			g_frontState.netSequenceCount = 0;
			g_frontState.netReliableRetryLongTimeoutMode = 0;
			g_frontState.netGroupDplayId = 0;
			g_frontState.netHostPlayerId = 0;
			g_frontState.netExportRecvQueuePtr = NULL;
			g_frontState.netExportRecvQueueHighWater = 0;

			for (slot = 0; slot < 40; ++slot) {
				NetReliablePeerSlot* peer;

				peer = &g_frontState.netRuntimeReliablePeerSlots[slot];
				peer->prevRecvSeqDefault = 127;
				peer->prevRecvSeqChannelA = 127;
				peer->prevRecvSeqChannelB = 127;
				peer->recvSeqDefault = 127;
				peer->recvSeqChannelA = 127;
				peer->recvSeqChannelB = 127;
				peer->sendSeq = 0;
				peer->directPlayId = 0;
				peer->lastPiggybackType = NET_PACKET_NOP;
				peer->piggybackLength = 1;
				peer->lastActivityMs = 0;
				peer->lastKeepaliveMs = 0;
				peer->packetCount = 0;
				peer->packetDropCount = 0;
				peer->packetRetryCount = 0;
			}
			memset(g_frontState.netRuntimeRecvHistory, 0, sizeof(g_frontState.netRuntimeRecvHistory));
			memset(g_netPlayerConnectionStats, 0, sizeof(g_netPlayerConnectionStats));
			g_frontState.directDraw->lpVtbl->FlipToGDISurface(g_frontState.directDraw);

			if (g_frontState.netDirectPlay != NULL) {
				if (wasBackBufferLocked) {
					g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
				}
				Net_RestoreAutoDialRegistrySetting();
				if (g_netSessionStartContinue == 0) {
					return 0;
				}
				g_netSessionStartContinue = 0;
				if ((int)(GetTickCount() - startTick) >= 60000) {
					return 0;
				}
				continue;
			}
			providerGuid = Net_GetDirectPlayServiceProviderGuid(networkType);
			if (providerGuid == NULL) {
				if (wasBackBufferLocked) {
					g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
				}
				Net_RestoreAutoDialRegistrySetting();
				if (g_netSessionStartContinue == 0) {
					return 0;
				}
				g_netSessionStartContinue = 0;
				if ((int)(GetTickCount() - startTick) >= 60000) {
					return 0;
				}
				continue;
			}
			localPlayerId = DirectPlayCreate(providerGuid, &g_frontState.netTempDirectPlay, NULL);
			if (localPlayerId != 0) {
				if (!ErrorText_LoadLine(6, errorText)) {
					FrontendDisplay_ShowGameMessageBox(
						"WARNING:  Connection failure!\n\nMake sure your Windows 95/98 network\n"
						"settings are properly configured\nfor this type of network game.\n\n"
						"Press Enter to continue.");
				} else {
					FrontendDisplay_ShowGameMessageBox(errorText);
				}
				if (wasBackBufferLocked) {
					g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
				}
				Net_RestoreAutoDialRegistrySetting();
				return 0;
			}

			g_frontState.netTempDirectPlay->lpVtbl->Release(g_frontState.netTempDirectPlay);
			g_frontState.netTempDirectPlay = NULL;
			g_frontState.netIsHost = isHost;
			strncpy(g_frontState.netPlayers[0].playerName, localPlayerInfo, 16);
			g_frontState.netPlayers[0].playerName[15] = '\0';
			strncpy(g_frontState.netPlayers[0].sessionName, localPlayerName, 16);
			g_frontState.netPlayers[0].sessionName[15] = '\0';

			if (networkType == NET_TRANSPORT_TCPIP) {
				strcpy(displaySessionName, tcpIpSessionName);
			} else if (networkType == NET_TRANSPORT_MODEM) {
				strcpy(displaySessionName, modemSessionName);
			} else if (networkType == NET_TRANSPORT_SERIAL) {
				strcpy(displaySessionName, serialSessionName);
			} else if (sessionName[0] == '\0') {
				sprintf(displaySessionName, "%s's Game.", localPlayerName);
			} else {
				strcpy(displaySessionName, sessionName);
			}
			strncpy(g_frontState.netSessionName, displaySessionName, 32);
			g_frontState.netSessionName[31] = '\0';

			localPlayerId = Net_OpenDirectPlaySession(appGuid, isHost, displaySessionName, networkType,
													  connectionAddress, joinSessionInstanceGuid);
			if (localPlayerId == 0) {
				if (wasBackBufferLocked) {
					g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
				}
				Net_RestoreAutoDialRegistrySetting();
				if (g_netSessionStartContinue == 0) {
					return 0;
				}
				g_netSessionStartContinue = 0;
				if ((int)(GetTickCount() - startTick) >= 60000) {
					return 0;
				}
				continue;
			}
			memset(&caps, 0, sizeof(caps));
			caps.dwSize = sizeof(caps);
			g_frontState.netDirectPlay->lpVtbl->GetCaps(g_frontState.netDirectPlay, &caps, 0);

			localPlayerId = Net_CreateDirectPlayPlayer(localPlayerInfo, localPlayerName);
			if (localPlayerId == 0) {
				g_frontState.netDirectPlay->lpVtbl->Close(g_frontState.netDirectPlay);
				g_frontState.netDirectPlay->lpVtbl->Release(g_frontState.netDirectPlay);
				g_frontState.netDirectPlay = NULL;
				if (g_frontState.netUnusedComInterface != NULL) {
					g_frontState.netUnusedComInterface->lpVtbl->Release(g_frontState.netUnusedComInterface);
					g_frontState.netUnusedComInterface = NULL;
				}
				if (wasBackBufferLocked) {
					g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
				}
				Net_RestoreAutoDialRegistrySetting();
				if (g_netSessionStartContinue == 0) {
					return 0;
				}
				g_netSessionStartContinue = 0;
				if ((int)(GetTickCount() - startTick) >= 60000) {
					return 0;
				}
				continue;
			}

			g_frontState.netPlayers[0].playerId = localPlayerId;
			g_frontState.netRuntimeLocalPlayer = g_frontState.netPlayers[0];
			if (isHost != 0) {
				localPlayerId = g_frontState.netDirectPlay->lpVtbl->CreateGroup(
					g_frontState.netDirectPlay, &g_frontState.netGroupDplayId, NULL, NULL, 0, 0);
				if (localPlayerId != 0) {
					g_frontState.netDirectPlay->lpVtbl->DestroyPlayer(
						g_frontState.netDirectPlay, g_frontState.netRuntimeLocalPlayer.playerId);
					g_frontState.netDirectPlay->lpVtbl->Close(g_frontState.netDirectPlay);
					g_frontState.netDirectPlay->lpVtbl->Release(g_frontState.netDirectPlay);
					g_frontState.netDirectPlay = NULL;
					if (g_frontState.netUnusedComInterface != NULL) {
						g_frontState.netUnusedComInterface->lpVtbl->Release(
							g_frontState.netUnusedComInterface);
						g_frontState.netUnusedComInterface = NULL;
					}
					if (wasBackBufferLocked) {
						g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
					}
					Net_RestoreAutoDialRegistrySetting();
					if (g_netSessionStartContinue == 0) {
						return 0;
					}
					g_netSessionStartContinue = 0;
					if ((int)(GetTickCount() - startTick) >= 60000) {
						return 0;
					}
					continue;
				}
				g_frontState.netRuntimeReliablePeerSlots[0].directPlayId = g_frontState.netGroupDplayId;
				g_frontState.netSequenceCount = 1;
			}

			g_frontState.netPlayerCount = 1;
			Net_RefreshPlayerRoster();
			g_frontState.netRuntimeRecvQueueWriteIndex = 0;
			g_frontState.netRuntimeRecvQueueReadIndex = 0;
			g_frontState.netRuntimeRecvQueueCount = 0;
			if (waitForPlayerCount > 0) {
				while (Net_GetPlayerCount() < waitForPlayerCount) {
					Net_PumpIncomingPackets();
				}
			} else if (isHost != 0) {
				g_frontState.netHostPlayerId = g_frontState.netRuntimeLocalPlayer.playerId;
			} else {
				const NetRosterSyncPacket* rosterPacket;
				const uint8_t* peerData;
				unsigned int peerCount;
				int* packetData;

				do {
					packetData = Net_WaitForAppPacket(&hostPlayerId, &packetSize, 5);
					if (packetData == NULL) {
						break;
					}
				} while (packetData[0] != NET_PACKET_SEQUENCE_STATUS);
				if (packetData == NULL) {
					g_frontState.netDirectPlay->lpVtbl->DestroyPlayer(
						g_frontState.netDirectPlay, g_frontState.netRuntimeLocalPlayer.playerId);
					g_frontState.netDirectPlay->lpVtbl->Close(g_frontState.netDirectPlay);
					g_frontState.netDirectPlay->lpVtbl->Release(g_frontState.netDirectPlay);
					g_frontState.netDirectPlay = NULL;
					if (g_frontState.netUnusedComInterface != NULL) {
						g_frontState.netUnusedComInterface->lpVtbl->Release(
							g_frontState.netUnusedComInterface);
						g_frontState.netUnusedComInterface = NULL;
					}
					if (wasBackBufferLocked) {
						g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
					}
					Net_RestoreAutoDialRegistrySetting();
					if (g_netSessionStartContinue == 0) {
						return 0;
					}
					g_netSessionStartContinue = 0;
					if ((int)(GetTickCount() - startTick) >= 60000) {
						return 0;
					}
					continue;
				}
				g_frontState.netHostPlayerId = hostPlayerId;
				memset(&savedHostPeer, 0, sizeof(savedHostPeer));
				for (slot = 0; slot < g_frontState.netSequenceCount; ++slot) {
					if (g_frontState.netRuntimeReliablePeerSlots[slot].directPlayId == hostPlayerId) {
						savedHostPeer = g_frontState.netRuntimeReliablePeerSlots[slot];
						break;
					}
				}

				rosterPacket = (const NetRosterSyncPacket*)packetData;
				peerCount = rosterPacket->peerCount;
				g_frontState.netSequenceCount = peerCount;
				hostTimestamp = rosterPacket->hostTimestamp;
				peerData = (const uint8_t*)rosterPacket->peers;
				for (slot = 0; slot < peerCount; ++slot) {
					g_frontState.netRuntimeReliablePeerSlots[slot].directPlayId = *(const int32_t*)peerData;
					peerData += sizeof(int32_t);
					g_frontState.netRuntimeReliablePeerSlots[slot].prevRecvSeqChannelA = *peerData++;
					g_frontState.netRuntimeReliablePeerSlots[slot].prevRecvSeqChannelB = *peerData++;
					g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqChannelA = *peerData++;
					g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqChannelB = *peerData++;
					g_frontState.netRuntimeReliablePeerSlots[slot].prevRecvSeqDefault = 127;
					g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqDefault = 127;
					g_frontState.netRuntimeReliablePeerSlots[slot].sendSeq = 0;
					g_frontState.netRuntimeReliablePeerSlots[slot].lastPiggybackType = NET_PACKET_NOP;
					g_frontState.netRuntimeReliablePeerSlots[slot].piggybackLength = 1;
					g_frontState.netRuntimeReliablePeerSlots[slot].lastActivityMs = GetTickCount();
					g_frontState.netRuntimeReliablePeerSlots[slot].lastKeepaliveMs = GetTickCount();
					peerCount = g_frontState.netSequenceCount;
				}

				if (savedHostPeer.directPlayId != 0) {
					for (slot = 0; slot < peerCount; ++slot) {
						if (g_frontState.netRuntimeReliablePeerSlots[slot].directPlayId ==
							g_frontState.netHostPlayerId) {
							g_frontState.netRuntimeReliablePeerSlots[slot].prevRecvSeqDefault =
								savedHostPeer.prevRecvSeqDefault;
							g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqDefault =
								savedHostPeer.recvSeqDefault;
							g_frontState.netRuntimeReliablePeerSlots[slot].sendSeq = savedHostPeer.sendSeq;
							memcpy(&g_frontState.netRuntimeReliablePeerSlots[slot].lastPiggybackType,
								   &savedHostPeer.lastPiggybackType, savedHostPeer.piggybackLength);
							g_frontState.netRuntimeReliablePeerSlots[slot].piggybackLength =
								savedHostPeer.piggybackLength;
							g_frontState.netRuntimeReliablePeerSlots[slot].lastActivityMs =
								savedHostPeer.lastActivityMs;
							g_frontState.netRuntimeReliablePeerSlots[slot].lastKeepaliveMs =
								savedHostPeer.lastKeepaliveMs;
							peerCount = g_frontState.netSequenceCount;
						}
					}
				}

				ackPacket[0] = NET_PACKET_KEEPALIVE_ACK;
				ackPacket[1] = hostTimestamp;
				ackPacket[2] = 0;
				ackPacket[3] = 0;
				ackPacket[4] = 0;
				Net_SendDirectPlayPacket(g_frontState.netHostPlayerId, ackPacket, 20, 0);
			}
			if (wasBackBufferLocked) {
				g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
			}
			Net_RestoreAutoDialRegistrySetting();
			g_netActiveTransportType = networkType;
			return 1;
		}
	}
}
#endif

// FUNCTION: XWA 0x52EFF0
int Net_GetLocalPlayerId(void) { return g_frontState.netPlayers[0].playerId; }

// FUNCTION: XWA 0x52DD60
// Session player count, clamped to a minimum of 1.
int Net_GetPlayerCount(void) {
	if (g_frontState.netPlayerCount == 0) {
		return 1;
	}
	return g_frontState.netPlayerCount;
}

// FUNCTION: XWA 0x52DD70
int Net_DidReadyPlayerLeaveThisFrame(void) { return g_frontState.netReadyPlayerLeftThisFrame; }

// FUNCTION: XWA 0x52F1B0
int Net_CountReadyPlayers(void) {
	int count;
	int i;

	count = 0;
	for (i = 0; i < 32; ++i) {
		if (g_frontState.netPlayers[i].readyFlag == 1) {
			++count;
		}
	}

	return count;
}

// FUNCTION: XWA 0x52F1D0
void Net_ClearPlayerReadyFlags(void) {
	int playerIndex;

	for (playerIndex = 0; playerIndex < 32; ++playerIndex) {
		g_frontState.netPlayers[playerIndex].readyFlag = 0;
	}
}

// FUNCTION: XWA 0x52F1F0
int NetSession_ImportRuntimeState(
	IDirectPlay4A** dplayInterfaceOut, GUID* appGuidOut, GUID* sessionGuidOut, int* groupIdOut,
	int* hostPlayerIdOut, NetPlayerInfo* localPlayerOut, NetQueuedPacket* recvQueueOut, int* recvQueueReadOut,
	int* recvQueueCountOut, int* recvQueueWriteOut, NetReliablePeerSlot* reliablePeerSlotsOut,
	unsigned int* reliablePeerSlotCountOut, int* broadcastSeqCounterOut, uint8_t* broadcastPayloadOut,
	int* broadcastPayloadLengthOut, int* broadcastPendingFlushOut, int* groupSeqCounterOut,
	uint8_t* groupPayloadOut, int* groupPayloadLengthOut, int* groupPendingFlushOut,
	NetQueuedPacket* sentHistoryOut, int* sentHistoryWriteIndexOut) {
	(void)dplayInterfaceOut;
	(void)appGuidOut;
	(void)sessionGuidOut;
	(void)groupIdOut;
	(void)hostPlayerIdOut;
	(void)localPlayerOut;
	(void)recvQueueOut;
	(void)recvQueueReadOut;
	(void)recvQueueCountOut;
	(void)recvQueueWriteOut;
	(void)reliablePeerSlotsOut;
	(void)reliablePeerSlotCountOut;
	(void)broadcastSeqCounterOut;
	(void)broadcastPayloadOut;
	(void)broadcastPayloadLengthOut;
	(void)broadcastPendingFlushOut;
	(void)groupSeqCounterOut;
	(void)groupPayloadOut;
	(void)groupPayloadLengthOut;
	(void)groupPendingFlushOut;
	(void)sentHistoryOut;
	(void)sentHistoryWriteIndexOut;

	/* TODO: Reimplement NetSession_ImportRuntimeState @ 0x52F1F0. */
	return 0;
}

// FUNCTION: XWA 0x52F3D0
int NetSession_ExportRuntimeState(
	IDirectPlay4A** dplayInterface, const GUID* appGuid, const GUID* sessionGuid, const int* groupId,
	const int* hostPlayerId, const NetPlayerInfo* localPlayer, const NetQueuedPacket* recvQueue,
	const int* recvQueueRead, const int* recvQueueCount, const int* recvQueueWrite,
	const NetReliablePeerSlot* reliablePeerSlots, const unsigned int* reliablePeerSlotCount,
	const int* broadcastSeqCounter, const uint8_t* broadcastPayload, const int* broadcastPayloadLength,
	const int* broadcastPendingFlush, const int* groupSeqCounter, const uint8_t* groupPayload,
	const int* groupPayloadLength, const int* groupPendingFlush, const NetQueuedPacket* sentHistory,
	const int* sentHistoryWriteIndex, NetQueuedPacket* sentType2Packets, const int* sentType2WriteIndex) {
	(void)dplayInterface;
	(void)appGuid;
	(void)sessionGuid;
	(void)groupId;
	(void)hostPlayerId;
	(void)localPlayer;
	(void)recvQueue;
	(void)recvQueueRead;
	(void)recvQueueCount;
	(void)recvQueueWrite;
	(void)reliablePeerSlots;
	(void)reliablePeerSlotCount;
	(void)broadcastSeqCounter;
	(void)broadcastPayload;
	(void)broadcastPayloadLength;
	(void)broadcastPendingFlush;
	(void)groupSeqCounter;
	(void)groupPayload;
	(void)groupPayloadLength;
	(void)groupPendingFlush;
	(void)sentHistory;
	(void)sentHistoryWriteIndex;
	(void)sentType2Packets;
	(void)sentType2WriteIndex;

	/* TODO: Reimplement NetSession_ExportRuntimeState @ 0x52F3D0. */
	return 0;
}

// FUNCTION: XWA 0x52DD40
NetPlayerInfo* Net_GetPlayerRoster(int* outCount) {
	*outCount = g_frontState.netPlayerCount;
	return g_frontState.netPlayers;
}

// FUNCTION: XWA 0x52FAC0
unsigned int Net_GetAverageLatencyMs(int playerId) {
	int playerIndex;

	for (playerIndex = 0; playerIndex < 40; ++playerIndex) {
		if (g_netPlayerConnectionStats[playerIndex].playerId == playerId) {
			if (g_netPlayerConnectionStats[playerIndex].latencySampleCount == 0) {
				return 1;
			}

			return g_netPlayerConnectionStats[playerIndex].latencyTotalMs /
				   g_netPlayerConnectionStats[playerIndex].latencySampleCount;
		}
	}

	return 0;
}

// FUNCTION: XWA 0x52FB00
int Net_SetPlayerLatencyMs(int playerId, int latencyMs) {
	int playerIndex;

	for (playerIndex = 0; playerIndex < 40; ++playerIndex) {
		if (g_netPlayerConnectionStats[playerIndex].playerId == playerId ||
			g_netPlayerConnectionStats[playerIndex].playerId == 0) {
			g_netPlayerConnectionStats[playerIndex].playerId = playerId;
			g_netPlayerConnectionStats[playerIndex].latencyTotalMs = latencyMs;
			g_netPlayerConnectionStats[playerIndex].latencySampleCount = 1;
			return 1;
		}
	}
	return 1;
}

// FUNCTION: XWA 0x52FD10
int Net_GetPacketDropRateBasisPoints(int playerId) {
	int packetCount;
	int droppedPacketCount;
	int dropRate;

	if (g_frontState.netIsHost) {
		unsigned int slot;
		int playerIndex;

		slot = Net_AddSequence(playerId);
		if (slot < g_frontState.netSequenceCount && slot < 40) {
			packetCount = g_frontState.netRuntimeReliablePeerSlots[slot].packetCount;
			droppedPacketCount = g_frontState.netRuntimeReliablePeerSlots[slot].packetDropCount +
								 2 * g_frontState.netRuntimeReliablePeerSlots[slot].packetRetryCount;
		} else {
			packetCount = 0;
			droppedPacketCount = 0;
		}

		for (playerIndex = 0; playerIndex < 40; ++playerIndex) {
			if (g_netPlayerConnectionStats[playerIndex].playerId == playerId) {
				packetCount += g_netPlayerConnectionStats[playerIndex].packetCount;
				droppedPacketCount += g_netPlayerConnectionStats[playerIndex].packetDropCount +
									  2 * g_netPlayerConnectionStats[playerIndex].packetRetryCount;
			}
		}

		if (packetCount == 0) {
			packetCount = 1;
		}

		dropRate = droppedPacketCount * 10000 / packetCount;
	} else {
		int playerIndex;

		for (playerIndex = 0; playerIndex < 40; ++playerIndex) {
			if (g_netPlayerConnectionStats[playerIndex].playerId == playerId) {
				packetCount = g_netPlayerConnectionStats[playerIndex].packetCount;
				if (packetCount == 0) {
					packetCount = 1;
				}

				droppedPacketCount = g_netPlayerConnectionStats[playerIndex].packetDropCount +
									 2 * g_netPlayerConnectionStats[playerIndex].packetRetryCount;
				dropRate = (unsigned int)(droppedPacketCount * 10000) / (unsigned int)packetCount;
				if (dropRate > 10000) {
					dropRate = 10000;
				}

				return dropRate;
			}
		}

		return 0;
	}

	if (dropRate > 10000) {
		dropRate = 10000;
	}

	return dropRate;
}

// FUNCTION: XWA 0x530130
int Net_GetPlayerPacketCount(int playerId) {
	unsigned int slot;
	int packetCount;
	int playerIndex;

	slot = Net_AddSequence(playerId);
	if (slot < g_frontState.netSequenceCount && slot < 40) {
		packetCount = g_frontState.netRuntimeReliablePeerSlots[slot].packetCount;
	} else {
		packetCount = 0;
	}

	for (playerIndex = 0; playerIndex < 40; ++playerIndex) {
		if (g_netPlayerConnectionStats[playerIndex].playerId == playerId) {
			return packetCount + g_netPlayerConnectionStats[playerIndex].packetCount;
		}
	}

	return packetCount;
}

// FUNCTION: XWA 0x530190
int Net_GetPlayerPacketDropCount(int playerId) {
	unsigned int slot;
	int dropCount;
	int playerIndex;

	slot = Net_AddSequence(playerId);
	if (slot < g_frontState.netSequenceCount && slot < 40) {
		dropCount = g_frontState.netRuntimeReliablePeerSlots[slot].packetDropCount;
	} else {
		dropCount = 0;
	}

	for (playerIndex = 0; playerIndex < 40; ++playerIndex) {
		if (g_netPlayerConnectionStats[playerIndex].playerId == playerId) {
			Net_AddSequence(playerId);
			return dropCount + g_netPlayerConnectionStats[playerIndex].packetDropCount;
		}
	}

	return dropCount;
}

// FUNCTION: XWA 0x530200
int Net_GetPlayerPacketRetryCount(int playerId) {
	unsigned int slot;
	int retryCount;
	int playerIndex;

	slot = Net_AddSequence(playerId);
	if (slot < g_frontState.netSequenceCount && slot < 40) {
		retryCount = g_frontState.netRuntimeReliablePeerSlots[slot].packetRetryCount;
	} else {
		retryCount = 0;
	}

	for (playerIndex = 0; playerIndex < 40; ++playerIndex) {
		if (g_netPlayerConnectionStats[playerIndex].playerId == playerId) {
			return retryCount + g_netPlayerConnectionStats[playerIndex].packetRetryCount;
		}
	}

	return retryCount;
}

// FUNCTION: XWA 0x530260
int Net_SetPlayerPacketCount(int playerId, int packetCount) {
	int playerIndex;

	for (playerIndex = 0; playerIndex < 40; ++playerIndex) {
		if (g_netPlayerConnectionStats[playerIndex].playerId == playerId) {
			g_netPlayerConnectionStats[playerIndex].playerId = playerId;
			g_netPlayerConnectionStats[playerIndex].packetCount = packetCount;
			break;
		}
	}
	if (playerIndex == 40) {
		for (playerIndex = 0; playerIndex < 40; ++playerIndex) {
			if (g_netPlayerConnectionStats[playerIndex].playerId == 0) {
				g_netPlayerConnectionStats[playerIndex].playerId = playerId;
				g_netPlayerConnectionStats[playerIndex].latencyTotalMs = 1;
				g_netPlayerConnectionStats[playerIndex].packetCount = packetCount;
				g_netPlayerConnectionStats[playerIndex].packetDropCount = 0;
				g_netPlayerConnectionStats[playerIndex].packetRetryCount = 0;
				break;
			}
		}
	}
	return 1;
}

// FUNCTION: XWA 0x530300
int Net_SetPlayerPacketDropCount(int playerId, int packetDropCount) {
	int playerIndex;

	for (playerIndex = 0; playerIndex < 40; ++playerIndex) {
		if (g_netPlayerConnectionStats[playerIndex].playerId == playerId) {
			g_netPlayerConnectionStats[playerIndex].playerId = playerId;
			g_netPlayerConnectionStats[playerIndex].packetDropCount = packetDropCount;
			break;
		}
	}
	if (playerIndex == 40) {
		for (playerIndex = 0; playerIndex < 40; ++playerIndex) {
			if (g_netPlayerConnectionStats[playerIndex].playerId == 0) {
				g_netPlayerConnectionStats[playerIndex].playerId = playerId;
				g_netPlayerConnectionStats[playerIndex].latencyTotalMs = 1;
				g_netPlayerConnectionStats[playerIndex].packetCount = 0;
				g_netPlayerConnectionStats[playerIndex].packetDropCount = packetDropCount;
				g_netPlayerConnectionStats[playerIndex].packetRetryCount = 0;
				break;
			}
		}
	}
	return 1;
}

// FUNCTION: XWA 0x5303A0
int Net_SetPlayerPacketRetryCount(int playerId, int packetRetryCount) {
	int playerIndex;

	for (playerIndex = 0; playerIndex < 40; ++playerIndex) {
		if (g_netPlayerConnectionStats[playerIndex].playerId == playerId) {
			g_netPlayerConnectionStats[playerIndex].playerId = playerId;
			g_netPlayerConnectionStats[playerIndex].packetRetryCount = packetRetryCount;
			break;
		}
	}
	if (playerIndex == 40) {
		for (playerIndex = 0; playerIndex < 40; ++playerIndex) {
			if (g_netPlayerConnectionStats[playerIndex].playerId == 0) {
				g_netPlayerConnectionStats[playerIndex].playerId = playerId;
				g_netPlayerConnectionStats[playerIndex].latencyTotalMs = 1;
				g_netPlayerConnectionStats[playerIndex].packetCount = 0;
				g_netPlayerConnectionStats[playerIndex].packetDropCount = 0;
				g_netPlayerConnectionStats[playerIndex].packetRetryCount = packetRetryCount;
				break;
			}
		}
	}
	return 1;
}

// FUNCTION: XWA 0x530440
int Net_DisableAutoDialRegistrySetting(void) {
#ifdef XWA_MODERN
	return 0;
#else
	void* registryKey;
	unsigned int dataSize;
	unsigned int disabledValue;

	g_netAutoDialRegistryChanged = 0;
	if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings", 0,
					  KEY_ALL_ACCESS, &registryKey) != 0) {
		return 0;
	}
	dataSize = sizeof(g_netSavedEnableAutoDialValue);
	if (RegQueryValueExA(registryKey, "EnableAutodial", NULL, NULL, g_netSavedEnableAutoDialValue,
						 &dataSize) != 0) {
		RegCloseKey(registryKey);
		return 0;
	}
	if (g_netSavedEnableAutoDialValue[0] == 0) {
		RegCloseKey(registryKey);
		return 0;
	}
	disabledValue = 0;
	if (RegSetValueExA(registryKey, "EnableAutodial", 0, REG_BINARY, &disabledValue, 4) != 0) {
		RegCloseKey(registryKey);
		return 0;
	}
	g_netAutoDialRegistryChanged = 1;
	RegCloseKey(registryKey);
	return 1;
#endif
}

// FUNCTION: XWA 0x530520
int Net_RestoreAutoDialRegistrySetting(void) {
#ifdef XWA_MODERN
	return 0;
#else
	void* registryKey;

	if (!g_netAutoDialRegistryChanged) {
		return 0;
	}
	if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings", 0,
					  KEY_ALL_ACCESS, &registryKey) != 0) {
		return 0;
	}
	if (RegSetValueExA(registryKey, "EnableAutodial", 0, REG_BINARY, g_netSavedEnableAutoDialValue, 4) != 0) {
		RegCloseKey(registryKey);
		return 0;
	}
	g_netAutoDialRegistryChanged = 0;
	RegCloseKey(registryKey);
	return 1;
#endif
}

// FUNCTION: XWA 0x5305A0
int Net_WaitForShutdownHandshakeAcks(void) {
	/* TODO: Reimplement Net_WaitForShutdownHandshakeAcks @ 0x5305A0. */
	return 0;
}

// FUNCTION: XWA 0x5306C0
HRESULT Net_BuildDirectPlayAddress(NetworkTransportType networkType, const char* address,
								   IDirectPlayLobby3A* directPlayLobby, void** outConnectionBuffer,
								   uint32_t* outConnectionBufferSize) {
	(void)networkType;
	(void)address;
	(void)directPlayLobby;
	(void)outConnectionBuffer;
	(void)outConnectionBufferSize;

	/* TODO: Reimplement Net_BuildDirectPlayAddress @ 0x5306C0. */
	return 0;
}

// FUNCTION: XWA 0x530D40
int Net_OpenDirectPlaySession(GUID appGuid, int isHost, const char* sessionName,
							  NetworkTransportType networkType, const char* connectionAddress,
							  const GUID* joinSessionInstanceGuid) {
	(void)appGuid;
	(void)isHost;
	(void)sessionName;
	(void)networkType;
	(void)connectionAddress;
	(void)joinSessionInstanceGuid;

	/* TODO: Reimplement Net_OpenDirectPlaySession @ 0x530D40. */
	return 0;
}

// FUNCTION: XWA 0x530EE0
int Net_HostDirectPlaySession(const char* sessionName) {
	DPSESSIONDESC2 sessionDesc;
	HRESULT result;

	memset(&sessionDesc, 0, sizeof(sessionDesc));
	sessionDesc.dwSize = sizeof(sessionDesc);
	sessionDesc.dwFlags = DPSESSION_KEEPALIVE;
	sessionDesc.guidApplication = g_netXwaDirectPlayAppGuid;
	sessionDesc.dwMaxPlayers = 32;
	sessionDesc.lpszSessionNameA = (char*)sessionName;

	result =
		g_frontState.netDirectPlay->lpVtbl->Open(g_frontState.netDirectPlay, &sessionDesc, DPOPEN_CREATE);
	return result == 0;
}

// FUNCTION: XWA 0x530F60
int Net_JoinDirectPlaySession(const char* sessionName, const GUID* sessionInstanceGuid) {
	(void)sessionName;
	(void)sessionInstanceGuid;

	/* TODO: Reimplement Net_JoinDirectPlaySession @ 0x530F60. */
	return 0;
}

#ifndef XWA_MODERN
// FUNCTION: XWA 0x531110
const GUID* Net_FindSessionByInstanceGuid(const GUID* sessionInstanceGuid) {
	DPSESSIONDESC2 sessionDesc;
	HRESULT result;
	unsigned int startTick;
	unsigned int lastMusicTick;
	unsigned int now;

	memset(&sessionDesc, 0, sizeof(sessionDesc));
	sessionDesc.dwSize = sizeof(sessionDesc);
	sessionDesc.guidApplication = g_netXwaDirectPlayAppGuid;
	g_netMatchedSessionFound = 0;
	startTick = lastMusicTick = GetTickCount();
	for (;;) {
		result = g_frontState.netDirectPlay->lpVtbl->EnumSessions(
			g_frontState.netDirectPlay, &sessionDesc, 0, Net_EnumSessionsMatchInstanceGuidCallback,
			(void*)sessionInstanceGuid, DPENUMSESSIONS_AVAILABLE | DPENUMSESSIONS_RETURNSTATUS);
		FrontendDisplay_PumpMessagesUntilAppActive();
		if (result == 0) {
			if (g_netMatchedSessionFound) {
				break;
			}
		} else if (result != DPERR_CONNECTING) {
			return NULL;
		}
		if (GetAsyncKeyState(VK_ESCAPE) & 0x80000000) {
			g_netSessionStartContinue = 0;
			return NULL;
		}
		now = GetTickCount();
		if ((int)(now - lastMusicTick) > 125) {
			Music_Update();
			lastMusicTick = now;
		}
		if ((int)(now - startTick) > 10000) {
			return NULL;
		}
	}
	return &g_netMatchedSessionInstanceGuid;
}
#endif

// FUNCTION: XWA 0x531210
int AERON_DXAPI Net_EnumSessionsMatchInstanceGuidCallback(const DPSESSIONDESC2* sessionDesc,
														  uint32_t* timeoutMs, uint32_t flags,
														  void* context) {
	const GUID* sessionGuid;
	unsigned int byteIndex;

	(void)timeoutMs;

	if (sessionDesc == NULL || (flags & DPESC_TIMEDOUT) != 0) {
		return 0;
	}
	sessionGuid = &sessionDesc->guidInstance;
	for (byteIndex = 0; byteIndex < sizeof(GUID); ++byteIndex) {
		if (((const uint8_t*)context)[byteIndex] != ((const uint8_t*)sessionGuid)[byteIndex]) {
			break;
		}
	}
	if (byteIndex == sizeof(GUID)) {
		g_netMatchedSessionInstanceGuid = *sessionGuid;
		g_netMatchedSessionFound = 1;
		return 0;
	}
	return 1;
}

#ifndef XWA_MODERN
// FUNCTION: XWA 0x531280
const GUID* Net_FindSessionByName(const char* sessionName) {
	DPSESSIONDESC2 sessionDesc;
	HRESULT result;
	unsigned int startTick;
	unsigned int lastMusicTick;
	unsigned int now;

	memset(&sessionDesc, 0, sizeof(sessionDesc));
	sessionDesc.dwSize = sizeof(sessionDesc);
	g_netMatchedSessionFound = 0;
	sessionDesc.guidApplication = g_netXwaDirectPlayAppGuid;
	lastMusicTick = GetTickCount();
	startTick = 0;
	for (;;) {
		result = g_frontState.netDirectPlay->lpVtbl->EnumSessions(
			g_frontState.netDirectPlay, &sessionDesc, 0, Net_EnumSessionsMatchNameCallback,
			(void*)sessionName,
			DPENUMSESSIONS_AVAILABLE | DPENUMSESSIONS_ASYNC | DPENUMSESSIONS_RETURNSTATUS);
		if (startTick == 0) {
			startTick = GetTickCount();
		}
		FrontendDisplay_PumpMessagesUntilAppActive();
		if (result == 0) {
			if (g_netMatchedSessionFound) {
				return &g_netMatchedSessionInstanceGuid;
			}
		} else if (result != DPERR_CONNECTING) {
			break;
		}
		if (GetAsyncKeyState(VK_ESCAPE) & 0x80000000) {
			g_netSessionStartContinue = 0;
			break;
		}
		now = GetTickCount();
		if ((int)(now - lastMusicTick) > 125) {
			Music_Update();
			lastMusicTick = now;
		}
		if ((int)(now - startTick) > 60000) {
			break;
		}
	}
	if (!g_netMatchedSessionFound) {
		g_frontState.netDirectPlay->lpVtbl->EnumSessions(g_frontState.netDirectPlay, &sessionDesc, 0,
														 Net_EnumSessionsMatchNameCallback,
														 (void*)sessionName, DPENUMSESSIONS_STOPASYNC);
		return NULL;
	}
	return &g_netMatchedSessionInstanceGuid;
}
#endif

// FUNCTION: XWA 0x5313A0
int AERON_DXAPI Net_EnumSessionsMatchNameCallback(const DPSESSIONDESC2* sessionDesc, uint32_t* timeoutMs,
												  uint32_t flags, void* context) {
	(void)timeoutMs;

	if ((flags & DPESC_TIMEDOUT) != 0) {
		return 0;
	}
	if (sessionDesc != NULL && strcmp(sessionDesc->lpszSessionNameA, (const char*)context) == 0) {
		g_netMatchedSessionInstanceGuid = sessionDesc->guidInstance;
		g_netMatchedSessionFound = 1;
	}
	return 1;
}

#ifndef XWA_MODERN
// FUNCTION: XWA 0x531430
int AERON_DXAPI Net_EnumModemAddressElementCallback(const GUID* dataTypeGuid, uint32_t dataSize,
													const void* data, void* context) {
	const char* deviceName;
	int deviceCount;

	(void)dataSize;
	(void)context;

	deviceName = (const char*)data;
	if (memcmp(dataTypeGuid, &DPAID_Modem, sizeof(GUID)) == 0) {
		deviceCount = 0;
		while (lstrlenA(deviceName) != 0 && deviceCount < 8) {
			strcpy(g_frontState.netModemDevices.names[deviceCount], deviceName);
			++deviceCount;
			deviceName += lstrlenA(deviceName) + 1;
		}
		g_frontState.netModemDevices.count = (uint8_t)deviceCount;
	}
	return 1;
}
#endif

// FUNCTION: XWA 0x5314C0
HRESULT Net_EnumerateModemDevices(void) {
	/* TODO: Reimplement Net_EnumerateModemDevices @ 0x5314C0. */
	return 0;
}

// FUNCTION: XWA 0x531640
NetModemDeviceList* Net_GetModemDeviceNames(void) { return &g_frontState.netModemDevices; }

// FUNCTION: XWA 0x531650
int Net_SetSelectedModemDevice(unsigned int selectedIndex) {
	if (selectedIndex < g_frontState.netModemDevices.count) {
		g_frontState.netModemDevices.selectedIndex = (uint8_t)selectedIndex;
	}
	return 1;
}

// FUNCTION: XWA 0x52F0B0
NetPlayerInfo* Net_FindPlayer(int playerId) {
	int playerIndex;

	for (playerIndex = 0; playerIndex < g_frontState.netPlayerCount; ++playerIndex) {
		if (g_frontState.netPlayers[playerIndex].playerId == playerId) {
			break;
		}
	}

	if (playerIndex == g_frontState.netPlayerCount) {
		return NULL;
	}

	return &g_frontState.netPlayers[playerIndex];
}

// FUNCTION: XWA 0x52F000
int Net_MarkPlayerReadyNoLock(int playerId) {
	int playerIndex;

	for (playerIndex = 0; playerIndex < g_frontState.netPlayerCount; ++playerIndex) {
		if (g_frontState.netPlayers[playerIndex].playerId == playerId) {
			break;
		}
	}

	if (playerIndex != g_frontState.netPlayerCount) {
		g_frontState.netPlayers[playerIndex].readyFlag = 1;
	}

	return playerIndex;
}

// FUNCTION: XWA 0x52F040
void Net_ClearPlayerReadyFlag(int playerId) {
	int playerIndex;

	for (playerIndex = 0; playerIndex < 32; ++playerIndex) {
		if (g_frontState.netPlayers[playerIndex].playerId == playerId) {
			break;
		}
	}
	if (playerIndex != 32) {
		g_frontState.netPlayers[playerIndex].readyFlag = 0;
	}
}

// FUNCTION: XWA 0x52F070
int Net_IsPlayerReady(int playerId) {
	int playerIndex;

	for (playerIndex = 0; playerIndex < g_frontState.netPlayerCount; ++playerIndex) {
		if (g_frontState.netPlayers[playerIndex].playerId == playerId) {
			break;
		}
	}
	if (playerIndex == g_frontState.netPlayerCount) {
		return 0;
	}
	return g_frontState.netPlayers[playerIndex].readyFlag;
}

// FUNCTION: XWA 0x52F0F0
int Net_SetPlayerReady(int playerId) {
	int wasBackBufferLocked;
	int playerIndex;

	if (g_frontState.netDirectPlay == NULL) {
		return 0;
	}

	wasBackBufferLocked = g_frontState.backBufferLocked;
	FrontendDisplay_UnlockBackBuffer();

	for (playerIndex = 0; playerIndex < g_frontState.netPlayerCount; ++playerIndex) {
		if (g_frontState.netPlayers[playerIndex].playerId == playerId) {
			break;
		}
	}

	if (playerIndex == g_frontState.netPlayerCount) {
		if (wasBackBufferLocked) {
			g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
		}
		return 0;
	}

	g_frontState.netPlayers[playerIndex].readyFlag = 1;
	if (wasBackBufferLocked) {
		g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	}
	return 1;
}

// FUNCTION: XWA 0x52FE10
int Net_UpdateKeepaliveSequences(void) {
	int playerIdx;
	unsigned int slot;
	uint32_t packet;
	uint32_t nextSequence;

	if (g_frontState.netIsHost) {
		for (playerIdx = 0; playerIdx < 32; ++playerIdx) {
			if (g_frontState.netPlayers[playerIdx].playerId != 0 &&
				g_frontState.netPlayers[playerIdx].playerId != g_frontState.netRuntimeLocalPlayer.playerId &&
				g_frontState.netPlayers[playerIdx].playerId != g_frontState.netGroupDplayId &&
				g_frontState.netPlayers[playerIdx].readyFlag != 0) {
				slot = Net_AddSequence(g_frontState.netPlayers[playerIdx].playerId);
				if (slot < g_frontState.netSequenceCount &&
					GetTickCount() - g_frontState.netRuntimeReliablePeerSlots[slot].lastKeepaliveMs > 45000) {
					g_frontState.netRuntimeReliablePeerSlots[slot].lastKeepaliveMs = GetTickCount();
					if (g_frontState.netRuntimeRecvQueueCount < 1024) {
						packet = 91;
						Net_SendPacketAndFlush(g_frontState.netPlayers[playerIdx].playerId, &packet, 4);
						*(uint32_t*)g_frontState
							 .netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex]
							 .payload = 71;
						g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex]
							.directPlayId = g_frontState.netPlayers[playerIdx].playerId;
						g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex]
							.payloadSize = 4;
						g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].aux = 0;
						g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].meta0 =
							0;
						g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex]
							.queuedFlag = 0;
						g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex]
							.packetClass = 1;
						nextSequence = g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqDefault + 1;
						if (nextSequence > 0x7f) {
							nextSequence = 0;
						}
						g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqDefault = nextSequence;
						g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex]
							.sequenceByte = (uint8_t)nextSequence;
						++g_frontState.netRuntimeRecvQueueCount;
						++g_frontState.netRuntimeRecvQueueWriteIndex;
						if (g_frontState.netRuntimeRecvQueueWriteIndex >= 1024) {
							g_frontState.netRuntimeRecvQueueWriteIndex = 0;
						}
					}
				}
			}
		}
	} else {
		slot = Net_AddSequence(g_frontState.netHostPlayerId);
		if (slot >= g_frontState.netSequenceCount) {
			return 0;
		}
		if (GetTickCount() - g_frontState.netRuntimeReliablePeerSlots[slot].lastKeepaliveMs > 45000) {
			g_frontState.netRuntimeReliablePeerSlots[slot].lastKeepaliveMs = GetTickCount();
			if (g_frontState.netRuntimeRecvQueueCount < 1024) {
				*(uint32_t*)g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex]
					 .payload = 70;
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].directPlayId =
					g_frontState.netHostPlayerId;
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].payloadSize = 4;
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].aux = 0;
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].meta0 = 0;
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].queuedFlag = 0;
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].packetClass = 0;
				nextSequence = g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqChannelA + 1;
				if (nextSequence > 0x7f) {
					nextSequence = 0;
				}
				g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqChannelA = nextSequence;
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].sequenceByte =
					(uint8_t)nextSequence;
				++g_frontState.netRuntimeRecvQueueCount;
				++g_frontState.netRuntimeRecvQueueWriteIndex;
				if (g_frontState.netRuntimeRecvQueueWriteIndex >= 1024) {
					g_frontState.netRuntimeRecvQueueWriteIndex = 0;
				}
			}
		}
	}

	return 1;
}

// FUNCTION: XWA 0x52F740
int Net_SendSequenceKeepalives(void) {
	NetPlayerInfo* players;
	uint32_t playerCount;
	uint32_t playerIdx;
	uint32_t tickNow;
	unsigned int slot;
	uint32_t packet[128];
	uint32_t nextSequence;

	players = Net_GetPlayerRoster((int*)&playerCount);
	for (playerIdx = 0; playerIdx < playerCount; ++playerIdx) {
		tickNow = GetTickCount();
		if (players[playerIdx].playerId != g_frontState.netRuntimeLocalPlayer.playerId) {
			slot = Net_AddSequence(players[playerIdx].playerId);
			if (slot < g_frontState.netSequenceCount && slot < 40 &&
				tickNow - g_frontState.netRuntimeReliablePeerSlots[slot].lastActivityMs > 3000) {
				g_frontState.netRuntimeReliablePeerSlots[slot].lastActivityMs = tickNow;
				packet[0] = NET_PACKET_KEEPALIVE;
				nextSequence = g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqChannelA + 1;
				if (nextSequence > 0x7f) {
					nextSequence = 0;
				}
				packet[1] = nextSequence;
				nextSequence = g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqChannelB + 1;
				if (nextSequence > 0x7f) {
					nextSequence = 0;
				}
				packet[2] = nextSequence;
				nextSequence = g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqDefault + 1;
				if (nextSequence > 0x7f) {
					nextSequence = 0;
				}
				packet[3] = nextSequence;
				packet[4] = GetTickCount();
				Net_SendDirectPlayPacket(g_frontState.netRuntimeReliablePeerSlots[slot].directPlayId, packet,
										 20, 0);
			}
		}
	}
	return 1;
}

// FUNCTION: XWA 0x52BBE0
void Net_ShutdownDirectPlaySession(void) {
#ifdef XWA_MODERN
	NetSession_Shutdown();
#else
	Net_ShutdownDirectPlaySessionEx(0, 1);
#endif
}

// FUNCTION: XWA 0x52BBF0
void Net_ShutdownDirectPlaySessionNoJoinAbort(void) {
	/* TODO: Reimplement Net_ShutdownDirectPlaySessionNoJoinAbort @ 0x52BBF0. */
}

// FUNCTION: XWA 0x52BC00
int Net_ShutdownDirectPlaySessionEx(int suppressRestart, int allowJoinAbortExit) {
	(void)suppressRestart;
	(void)allowJoinAbortExit;

	/* TODO: Reimplement Net_ShutdownDirectPlaySessionEx @ 0x52BC00. */
	return 0;
}

// FUNCTION: XWA 0x52BE20
int Net_RefreshPlayerRoster(void) {
	int wasBackBufferLocked;
	int playerIndex;
	int oldPlayerIndex;
	NetPlayerInfo oldPlayers[32];

	if (g_frontState.netDirectPlay == NULL) {
		return 0;
	}
	wasBackBufferLocked = g_frontState.backBufferLocked;
	FrontendDisplay_UnlockBackBuffer();
	memcpy(oldPlayers, g_frontState.netPlayers, sizeof(oldPlayers));
	memset(&g_frontState.netPlayers[1], 0, sizeof(g_frontState.netPlayers) - sizeof(NetPlayerInfo));
	g_frontState.netPlayerCount = 1;
	g_frontState.netDirectPlay->lpVtbl->EnumPlayers(g_frontState.netDirectPlay, NULL, Net_EnumPlayersCallback,
													NULL, 0);
	for (playerIndex = 0; playerIndex < g_frontState.netPlayerCount; ++playerIndex) {
		for (oldPlayerIndex = 0; oldPlayerIndex < 32; ++oldPlayerIndex) {
			if (oldPlayers[oldPlayerIndex].playerId == g_frontState.netPlayers[playerIndex].playerId) {
				g_frontState.netPlayers[playerIndex].readyFlag = oldPlayers[oldPlayerIndex].readyFlag;
				break;
			}
		}
	}
	if (wasBackBufferLocked) {
		g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	}
	return 1;
}

// FUNCTION: XWA 0x52BEF0
int AERON_DXAPI Net_EnumPlayersCallback(DPID playerId, uint32_t playerType, const DPNAME* name,
										uint32_t flags, void* context) {
	(void)flags;
	(void)context;

	if (g_frontState.netPlayerCount >= 32) {
		return 0;
	}
	if (playerType == 0) {
		return 1;
	}
	if ((int32_t)playerId == g_frontState.netPlayers[0].playerId) {
		return 1;
	}
	strncpy(g_frontState.netPlayers[g_frontState.netPlayerCount].playerName, name->lpszLongNameA, 16);
	strncpy(g_frontState.netPlayers[g_frontState.netPlayerCount].sessionName, name->lpszShortNameA, 16);
	g_frontState.netPlayers[g_frontState.netPlayerCount].playerName[15] = '\0';
	g_frontState.netPlayers[g_frontState.netPlayerCount].sessionName[15] = '\0';
	g_frontState.netPlayers[g_frontState.netPlayerCount].playerId = playerId;
	g_frontState.netPlayers[g_frontState.netPlayerCount].readyFlag = 0;
	++g_frontState.netPlayerCount;
	return 1;
}

// FUNCTION: XWA 0x52BFC0
int Net_CreateDirectPlayPlayer(const char* longPlayerInfo, const char* shortPlayerName) {
	int attemptsLeft;
	DPID playerId;
	DPNAME playerName;

	attemptsLeft = 5;
	memset(&playerName, 0, sizeof(playerName));
	playerName.dwSize = sizeof(playerName);
	playerName.lpszShortNameA = (char*)shortPlayerName;
	playerName.lpszLongNameA = (char*)longPlayerInfo;
	for (; attemptsLeft != 0; --attemptsLeft) {
		if (g_frontState.netDirectPlay->lpVtbl->CreatePlayer(g_frontState.netDirectPlay, &playerId,
															 &playerName, NULL, NULL, 0, 0) == 0) {
			break;
		}
	}
	if (attemptsLeft == 0) {
		return 0;
	}
	return playerId;
}

// FUNCTION: XWA 0x52C030
const GUID* Net_GetDirectPlayServiceProviderGuid(NetworkTransportType networkType) {
	switch (networkType) {
		case NET_TRANSPORT_IPX:
			g_netDirectPlayServiceProviderGuidScratch = DPSPGUID_IPX;
			return &g_netDirectPlayServiceProviderGuidScratch;
		case NET_TRANSPORT_TCPIP:
			g_netDirectPlayServiceProviderGuidScratch = DPSPGUID_TCPIP;
			return &g_netDirectPlayServiceProviderGuidScratch;
		case NET_TRANSPORT_MODEM:
			g_netDirectPlayServiceProviderGuidScratch = DPSPGUID_MODEM;
			return &g_netDirectPlayServiceProviderGuidScratch;
		case NET_TRANSPORT_SERIAL:
			g_netDirectPlayServiceProviderGuidScratch = DPSPGUID_SERIAL;
			return &g_netDirectPlayServiceProviderGuidScratch;
		default:
			return NULL;
	}
}

// FUNCTION: XWA 0x52BBD0
void Net_ShutdownDirectPlaySessionForQuit(void) {
#ifdef XWA_MODERN
	Net_ShutdownDirectPlaySession();
#else
	Net_ShutdownDirectPlaySessionEx(1, 1);
#endif
}

// FUNCTION: XWA 0x52DD80
int Net_IsHost(void) { return g_frontState.netIsHost; }

// FUNCTION: XWA 0x52DD90
int Net_HasQueuedPacketTypeOrBacklog(int packetType) {
	int wasBackBufferLocked;
	int queueIndex;
	int remaining;

	if (g_frontState.netDirectPlay != 0) {
		wasBackBufferLocked = g_frontState.backBufferLocked;
		FrontendDisplay_UnlockBackBuffer();
		Net_PumpIncomingPackets();
		if (g_frontState.netRuntimeRecvQueueCount > 512) {
			if (wasBackBufferLocked) {
				g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
			}
			return 1;
		}

		queueIndex = g_frontState.netRuntimeRecvQueueReadIndex;
		remaining = g_frontState.netRuntimeRecvQueueCount;
		while (remaining > 0) {
			int directPlayId;

			directPlayId = g_frontState.netRuntimeRecvQueue[queueIndex].directPlayId;
#ifdef XWA_MODERN
			if (directPlayId != 0 &&
				Aeron_ReadI32Le(g_frontState.netRuntimeRecvQueue[queueIndex].payload) == packetType) {
#else
			if (directPlayId != 0 &&
				*(const int32_t*)g_frontState.netRuntimeRecvQueue[queueIndex].payload == packetType) {
#endif
				if (wasBackBufferLocked) {
					g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
				}
				return 1;
			}
			if (++queueIndex >= 1024) {
				queueIndex = 0;
			}
			--remaining;
		}

		if (wasBackBufferLocked) {
			g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
		}
	}
	return 0;
}

// FUNCTION: XWA 0x52DE30
int Net_HasQueuedJoinRequestOrBacklog(void) {
	int wasBackBufferLocked;
	int queueIndex;
	int remaining;

	if (g_frontState.netDirectPlay != 0) {
		wasBackBufferLocked = g_frontState.backBufferLocked;
		FrontendDisplay_UnlockBackBuffer();
		Net_PumpIncomingPackets();
		if (g_frontState.netRuntimeRecvQueueCount > 512) {
			if (wasBackBufferLocked) {
				g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
			}
			return 1;
		}

		queueIndex = g_frontState.netRuntimeRecvQueueReadIndex;
		remaining = g_frontState.netRuntimeRecvQueueCount;
		while (remaining > 0) {
			int directPlayId;

			directPlayId = g_frontState.netRuntimeRecvQueue[queueIndex].directPlayId;
#ifdef XWA_MODERN
			if (directPlayId == 0 &&
				Aeron_ReadI32Le(g_frontState.netRuntimeRecvQueue[queueIndex].payload) == 3) {
#else
			if (directPlayId == 0 &&
				*(const int32_t*)g_frontState.netRuntimeRecvQueue[queueIndex].payload == 3) {
#endif
				if (wasBackBufferLocked) {
					g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
				}
				return 1;
			}
			if (++queueIndex >= 1024) {
				queueIndex = 0;
			}
			--remaining;
		}

		if (wasBackBufferLocked) {
			g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
		}
	}
	return 0;
}

// FUNCTION: XWA 0x52DED0
int* Net_GetNextAppPacket(int* outSenderId, unsigned int* outPacketSize) {
	(void)outSenderId;
	(void)outPacketSize;

	/* TODO: Reimplement Net_GetNextAppPacket @ 0x52DED0. */
	return NULL;
}

// FUNCTION: XWA 0x52DF30
void Net_HandleFrontendRosterPacket(int packetType, const void* packet) {
	(void)packetType;
	(void)packet;

	/* TODO: Reimplement Net_HandleFrontendRosterPacket @ 0x52DF30. */
}

// FUNCTION: XWA 0x52E350
int* Net_DequeueIncomingPacket(int* outSenderId, unsigned int* outPacketSize) {
	(void)outSenderId;
	(void)outPacketSize;

	/* TODO: Reimplement Net_DequeueIncomingPacket @ 0x52E350. */
	return NULL;
}

// FUNCTION: XWA 0x52EF80
int* Net_WaitForAppPacket(int* outSenderId, unsigned int* outPacketSize, int timeoutSeconds) {
	(void)outSenderId;
	(void)outPacketSize;
	(void)timeoutSeconds;

	/* TODO: Reimplement Net_WaitForAppPacket @ 0x52EF80. */
	return NULL;
}

// FUNCTION: XWA 0x52CEE0
int Net_SendPacketAndFlush(int toPlayerId, const void* packet, unsigned int packetSize) {
	(void)toPlayerId;
	(void)packet;
	(void)packetSize;

	/* TODO: Reimplement Net_SendPacketAndFlush @ 0x52CEE0. */
	return 1;
}

// FUNCTION: XWA 0x52CF50
int Net_SendPacketInternal(int toPlayerId, const void* packet, unsigned int packetSize) {
	(void)toPlayerId;
	(void)packet;
	(void)packetSize;

	/* TODO: Reimplement Net_SendPacketInternal @ 0x52CF50. */
	return 0;
}

// FUNCTION: XWA 0x52D6F0
int Net_SendDirectPlayPacket(int destPlayerId, const void* packet, int packetSize, int flags) {
	uint16_t compactPacket[512];
	uint32_t packetType;
	uint16_t headerWord;
	uint8_t* payloadDst;
	int compactSize;
	int hasSizeTrailer;
	int sequenceMode;
	int sendResult;

	sendResult = 0;
	if (g_frontState.netDirectPlay == NULL) {
		return 1;
	}

	packetType = *(const uint32_t*)packet;
	headerWord = (uint8_t)(packetType & 0x7fu);
	hasSizeTrailer = packetType < NET_PACKET_RESYNC_CHECKSUMS || packetType >= NET_PACKET_PROBE_REQUEST;
	if (destPlayerId == 0) {
		sequenceMode = 0;
	} else {
		sequenceMode = destPlayerId == g_frontState.netGroupDplayId ? 2 : 0;
	}
	if (sequenceMode == 2) {
		headerWord |= 0x8080u;
	} else if (sequenceMode == 1) {
		headerWord |= 0x8000u;
	}
	compactPacket[0] = headerWord;
	payloadDst = (uint8_t*)&compactPacket[1];
	compactSize = 2;
	if (hasSizeTrailer && NetSession_ExitStub((int)packetType) == 0) {
		compactPacket[1] = (uint16_t)(packetSize - 4);
		payloadDst = (uint8_t*)&compactPacket[2];
		compactSize = 4;
	}

	memcpy(payloadDst, (const uint32_t*)packet + 1, packetSize - 4);
	compactSize += packetSize - 4;
	if (hasSizeTrailer) {
		payloadDst[packetSize - 4] = NET_PACKET_NOP;
		++compactSize;
	}

	if (destPlayerId != g_frontState.netRuntimeLocalPlayer.playerId) {
		sendResult = g_frontState.netDirectPlay->lpVtbl->Send(
			g_frontState.netDirectPlay, g_frontState.netRuntimeLocalPlayer.playerId, destPlayerId, 0,
			compactPacket, (uint32_t)compactSize);
	}

	(void)flags;
	return sendResult == 0;
}

// FUNCTION: XWA 0x52D840
int Net_SendSequencedDirectPlayPacket(int destPlayerId, int sequenceMode, int sequenceId, const void* packet,
									  unsigned int packetSize) {
	uint16_t compactPacket[512];
	char debugLabel[256];
	uint32_t packetType;
	uint8_t packetTypeByte;
	uint16_t headerWord;
	uint8_t* compactBytes;
	uint8_t* payloadDst;
	int compactSize;
	int hasSizeTrailer;
	int sendResult;

	sendResult = 0;
	if (g_frontState.netDirectPlay == NULL) {
		return 1;
	}

	packetType = *(const uint32_t*)packet;
	packetTypeByte = (uint8_t)packetType;
	packetTypeByte = (uint8_t)(packetTypeByte & 0x7fu);
	headerWord = packetTypeByte;
	hasSizeTrailer = packetType < NET_PACKET_RESYNC_CHECKSUMS || packetType >= NET_PACKET_PROBE_REQUEST;
	if (sequenceMode == 0) {
		sprintf(debugLabel, "(RSB %u) ", sequenceId);
	} else if (sequenceMode == 2) {
		sprintf(debugLabel, "(RSG %u) ", sequenceId);
	} else {
		sprintf(debugLabel, "(RSS %u) ", sequenceId);
	}
	(void)debugLabel;

	compactBytes = (uint8_t*)compactPacket;
	compactBytes[2] = (uint8_t)sequenceMode;
	payloadDst = compactBytes + 3;
	compactSize = 3;
	compactPacket[0] = (uint16_t)(headerWord | (((uint16_t)sequenceId & 0x7fu) << 8) | 0x80u);

	if (hasSizeTrailer && NetSession_ExitStub((int)packetType) == 0) {
#ifdef XWA_MODERN
		Aeron_WriteU16Le(payloadDst, (uint16_t)(packetSize - 4u));
#else
		*(uint16_t*)payloadDst = (uint16_t)(packetSize - 4u);
#endif
		payloadDst = compactBytes + 5;
		compactSize = 5;
	}

	memcpy(payloadDst, (const uint32_t*)packet + 1, packetSize - 4u);
	compactSize += packetSize - 4u;
	if (hasSizeTrailer) {
		payloadDst[packetSize - 4u] = NET_PACKET_NOP;
		++compactSize;
	}

	if (destPlayerId != g_frontState.netRuntimeLocalPlayer.playerId) {
		sendResult = g_frontState.netDirectPlay->lpVtbl->Send(
			g_frontState.netDirectPlay, g_frontState.netRuntimeLocalPlayer.playerId, destPlayerId, 0,
			compactPacket, (uint32_t)compactSize);
	} else if (g_frontState.netRuntimeRecvQueueCount < 1024) {
		memcpy(g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].payload, packet,
			   packetSize);
		g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].directPlayId =
			g_frontState.netRuntimeLocalPlayer.playerId;
		g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].payloadSize =
			(int32_t)packetSize;
		g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].packetClass =
			(uint8_t)sequenceMode;
		g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].sequenceByte =
			(uint8_t)sequenceId;
		g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].queuedFlag = 1;
		g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].aux = 0;
		g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].meta0 = 0;

		++g_frontState.netRuntimeRecvQueueCount;
		++g_frontState.netRuntimeRecvQueueWriteIndex;
		if (g_frontState.netRuntimeRecvQueueWriteIndex >= 1024) {
			g_frontState.netRuntimeRecvQueueWriteIndex = 0;
		}
	}

	return sendResult == 0;
}

// FUNCTION: XWA 0x52DAE0
int Net_EnumerateAppSessions(GUID appGuid, NetSessionEnumEntry* outSessions, int maxSessions,
							 NetworkTransportType networkType) {
	(void)appGuid;
	(void)outSessions;
	(void)maxSessions;
	(void)networkType;

	/* TODO: Reimplement Net_EnumerateAppSessions @ 0x52DAE0. */
	return 0;
}

// FUNCTION: XWA 0x52DC70
int AERON_DXAPI Net_EnumerateAppSessionsCallback(const DPSESSIONDESC2* sessionDesc, uint32_t* timeoutMs,
												 uint32_t flags, void* context) {
	NetSessionEnumEntry* outSessions;

	(void)timeoutMs;

	outSessions = (NetSessionEnumEntry*)context;
	if (sessionDesc == NULL || (flags & DPESC_TIMEDOUT) != 0) {
		return 0;
	}
	if (g_netEnumSessionCount < g_netEnumSessionCapacity) {
		strncpy(outSessions[g_netEnumSessionCount].sessionName, sessionDesc->lpszSessionNameA, 32);
		outSessions[g_netEnumSessionCount].sessionName[31] = '\0';
		memcpy(&outSessions[g_netEnumSessionCount].sessionGuid, &sessionDesc->guidInstance, sizeof(GUID));
		++g_netEnumSessionCount;
		return 1;
	}
	return 0;
}

// FUNCTION: XWA 0x52DD00
int Net_CompareSessionEnumEntriesByName(const NetSessionEnumEntry* lhs, const NetSessionEnumEntry* rhs) {
	return strcmp(lhs->sessionName, rhs->sessionName);
}

// FUNCTION: XWA 0x52EFE0
int Net_GetHostPlayerId(void) {
#ifdef XWA_MODERN
	/* TODO: The original returns g_frontState.netHostPlayerId. Check what the callers
	   need without a network session before doing the same here: skirmish
	   gives the first roster player ID 1 and doesn't set the host ID. */
	return g_mpRoster[0].playerId;
#else
	return g_frontState.netHostPlayerId;
#endif
}

// FUNCTION: XWA 0x52F170
int Net_ClearPlayerReadyFlagWithLockGuard(int playerId) {
	(void)playerId;

	/* TODO: Reimplement Net_ClearPlayerReadyFlagWithLockGuard @ 0x52F170. */
	return 1;
}

// FUNCTION: XWA 0x52F550
int NetSession_CompactReliablePeerSlotsForRoster(void) {
	/* TODO: Reimplement NetSession_CompactReliablePeerSlotsForRoster @ 0x52F550. */
	return 1;
}

// FUNCTION: XWA 0x52FC20
unsigned int Net_AddSequence(int directPlayId) {
	unsigned int slot;
	char debugMessage[256];

	for (slot = 0; slot < g_frontState.netSequenceCount; ++slot) {
		if (g_frontState.netRuntimeReliablePeerSlots[slot].directPlayId == directPlayId) {
			return slot;
		}
	}

	if (slot == g_frontState.netSequenceCount && slot < 40u) {
		g_frontState.netRuntimeReliablePeerSlots[slot].directPlayId = directPlayId;
		g_frontState.netRuntimeReliablePeerSlots[slot].prevRecvSeqDefault = 127;
		g_frontState.netRuntimeReliablePeerSlots[slot].prevRecvSeqChannelA = 127;
		g_frontState.netRuntimeReliablePeerSlots[slot].prevRecvSeqChannelB = 127;
		g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqDefault = 127;
		g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqChannelA = 127;
		g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqChannelB = 127;
		g_frontState.netRuntimeReliablePeerSlots[slot].sendSeq = 0;
		g_frontState.netRuntimeReliablePeerSlots[slot].lastPiggybackType = NET_PACKET_NOP;
		g_frontState.netRuntimeReliablePeerSlots[slot].piggybackLength = 1;
		g_frontState.netRuntimeReliablePeerSlots[slot].lastActivityMs = GetTickCount();
		g_frontState.netRuntimeReliablePeerSlots[slot].lastKeepaliveMs = GetTickCount();
		g_frontState.netRuntimeReliablePeerSlots[slot].packetCount = 0;
		g_frontState.netRuntimeReliablePeerSlots[slot].packetDropCount = 0;
		g_frontState.netRuntimeReliablePeerSlots[slot].packetRetryCount = 0;
		++g_frontState.netSequenceCount;
		sprintf(debugMessage, "SAdding new net sequence %u\n", (unsigned int)directPlayId);
	}

	return slot;
}

// FUNCTION: XWA 0x52F850
int Net_CheckAndRecordIncomingSequence(int playerId, int sequenceId, int useChannel0, int useChannel2) {
	uint32_t oldSequenceCount;
	unsigned int slot;
	int recvSeq;
	int delta;

	oldSequenceCount = g_frontState.netSequenceCount;
	slot = Net_AddSequence(playerId);
	if (oldSequenceCount != g_frontState.netSequenceCount || slot >= 40u) {
		return 0;
	}

	if (useChannel0) {
		recvSeq = g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqChannelA;
	} else if (useChannel2) {
		recvSeq = g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqChannelB;
	} else {
		recvSeq = g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqDefault;
	}

	delta = sequenceId - recvSeq;
	if (delta >= -64 && (delta <= 0 || delta >= 64)) {
		return 1;
	}

	if (useChannel0) {
		g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqChannelA = sequenceId;
	} else if (useChannel2) {
		g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqChannelB = sequenceId;
	} else {
		g_frontState.netRuntimeReliablePeerSlots[slot].recvSeqDefault = sequenceId;
	}
	return 0;
}

// FUNCTION: XWA 0x52F910
int Net_FindQueuedSequencedPacket(int unusedQueueIndex, int sequenceId, int useChannel0, int useChannel2,
								  int sequenceEntryIndex) {
	unsigned int remaining;
	unsigned int queueIndex;
	int senderId;
	int packetSequence;
	int isChannel0;
	int isChannel2;
	unsigned int slot;

	(void)unusedQueueIndex;

	queueIndex = g_frontState.netRuntimeRecvQueueReadIndex;
	for (remaining = g_frontState.netRuntimeRecvQueueCount; remaining > 0; --remaining) {
		if (g_frontState.netRuntimeRecvQueue[queueIndex].queuedFlag != 0) {
			senderId = g_frontState.netRuntimeRecvQueue[queueIndex].directPlayId;
			packetSequence = g_frontState.netRuntimeRecvQueue[queueIndex].sequenceByte;
			isChannel0 = g_frontState.netRuntimeRecvQueue[queueIndex].packetClass == 0;
			isChannel2 = g_frontState.netRuntimeRecvQueue[queueIndex].packetClass == 2;
			for (slot = 0; slot < g_frontState.netSequenceCount; ++slot) {
				if (g_frontState.netRuntimeReliablePeerSlots[slot].directPlayId == senderId) {
					break;
				}
			}
			if (slot == (unsigned int)sequenceEntryIndex) {
				if (useChannel0) {
					if (isChannel0 && packetSequence == sequenceId) {
						return queueIndex;
					}
				} else if (useChannel2) {
					if (isChannel2 && packetSequence == sequenceId) {
						return queueIndex;
					}
				} else if (!isChannel0 && !isChannel2 && packetSequence == sequenceId) {
					return queueIndex;
				}
			}
		}
		if (++queueIndex >= 1024) {
			queueIndex = 0;
		}
	}
	return -1;
}

// FUNCTION: XWA 0x52F9E0
int Net_RemoveIncomingPacketAtIndex(unsigned int queueIndex) {
	unsigned int nextIndex;
	unsigned int endIndex;

	if (queueIndex == (unsigned int)g_frontState.netRuntimeRecvQueueReadIndex) {
		++g_frontState.netRuntimeRecvQueueReadIndex;
		--g_frontState.netRuntimeRecvQueueCount;
		if (g_frontState.netRuntimeRecvQueueReadIndex >= 1024) {
			g_frontState.netRuntimeRecvQueueReadIndex = 0;
		}
		return 1;
	}

	nextIndex = queueIndex + 1;
	if (nextIndex >= 1024) {
		nextIndex = 0;
	}
	endIndex = g_frontState.netRuntimeRecvQueueReadIndex + g_frontState.netRuntimeRecvQueueCount;
	if (endIndex >= 1024) {
		endIndex -= 1024;
	}
	while (nextIndex != endIndex) {
		memcpy(&g_frontState.netRuntimeRecvQueue[queueIndex], &g_frontState.netRuntimeRecvQueue[nextIndex],
			   sizeof(NetQueuedPacket));
		if (++queueIndex >= 1024) {
			queueIndex = 0;
		}
		if (++nextIndex >= 1024) {
			nextIndex = 0;
		}
	}
	--g_frontState.netRuntimeRecvQueueCount;
	if (g_frontState.netRuntimeRecvQueueWriteIndex == 0) {
		g_frontState.netRuntimeRecvQueueWriteIndex = 1023;
	} else {
		--g_frontState.netRuntimeRecvQueueWriteIndex;
	}
	return 0;
}

// FUNCTION: XWA 0x52FB50
int Net_SetPlayerNameWithLockGuard(int playerId, const char* longName, const char* shortName) {
	IDirectPlay4A* dplay;
	DPNAME name;
	int wasBackBufferLocked;
	HRESULT result;

	wasBackBufferLocked = g_frontState.backBufferLocked;
	FrontendDisplay_UnlockBackBuffer();
	dplay = g_frontState.netDirectPlay;
	if (dplay == NULL) {
		return 0;
	}

	memset(&name, 0, sizeof(name));
	name.lpszLongNameA = (char*)longName;
	name.dwSize = sizeof(name);
	name.lpszShortNameA = (char*)shortName;
	result = dplay->lpVtbl->SetPlayerName(dplay, (uint32_t)playerId, &name, 0);

	if (wasBackBufferLocked) {
		g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	}

	return result == 0;
}

// FUNCTION: XWA 0x52FBD0
int Net_ResetRosterToLocalPlayerWithLockGuard(void) {
	/* TODO: Reimplement Net_ResetRosterToLocalPlayerWithLockGuard @ 0x52FBD0. */
	return 1;
}
