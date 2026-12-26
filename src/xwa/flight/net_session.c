#include "xwa/flight/net_session.h"

#include "xwa/config/game_config.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/frontend/frontend_state.h"
#include "xwa/frontend/net_transport.h"
#include "xwa/net/directplay_private.h"
#include "xwa/util/string.h"
#include "xwa/util/time.h"

#include <string.h>

#pragma pack(push, 1)
typedef struct NetSessionWirePacket {
	uint16_t header;
	uint16_t payloadSize;
	uint8_t payload[1020];
} NetSessionWirePacket;

/* A packet that is sent again because a peer missed it. */
typedef struct NetSessionSequencedWirePacket {
	uint16_t header;
	uint8_t packetClass;
	uint16_t payloadSize;
	uint8_t payload[1019];
} NetSessionSequencedWirePacket;
#pragma pack(pop)

typedef char net_session_wire_packet_size[(sizeof(NetSessionWirePacket) == 1024) ? 1 : -1];
typedef char net_session_sequenced_wire_packet_size[(sizeof(NetSessionSequencedWirePacket) == 1024) ? 1 : -1];

// GLOBAL: XWA 0x9AFEE0
NetSessionState g_netSessionState;
// GLOBAL: XWA 0x749AA4
int g_netRecvQueueWriteIndex;
// GLOBAL: XWA 0x749AA8
int g_netRecvQueueReadIndex;
// GLOBAL: XWA 0x749AAC
int g_netRecvQueueCount;
// GLOBAL: XWA 0x694280
NetQueuedPacket g_netSessionRecvQueue[1024];
// GLOBAL: XWA 0x718290
NetQueuedPacket g_netSessionRecvHistory[128];
// GLOBAL: XWA 0x728A90
NetQueuedPacket g_netSessionExportRecvQueue[256];
// GLOBAL: XWA 0x749A9C
int g_netSentHistoryWriteIndex;
// GLOBAL: XWA 0x749AA0
int g_netSentType2WriteIndex;
// GLOBAL: XWA 0x749A94
int g_netLastDeliveredRecvSequence;
// GLOBAL: XWA 0x694078
uint32_t g_netSessionScratchPacket[128];
// GLOBAL: XWA 0x8C1648
uint8_t g_netSessionFlightHandshakeActive;
// GLOBAL: XWA 0x749AB0
int g_unusedNetReceiveLoopDrainBudget;

// FUNCTION: XWA 0x49C100
int NetSession_SendPacket(int directPlayId, const uint32_t* payload, int payloadSize) {
	uint32_t packetType;
	uint8_t packetTypeByte;
	uint16_t packetHeader;
	int hasSizeTrailer;
	NetSessionWirePacket wirePacket;
	uint8_t* wirePayload;
	int wireSize;
	int sendResult;

	sendResult = 0;
	if (payloadSize < 4) {
		return 0;
	}
	if (g_netSessionState.dplayInterface == NULL) {
		return 1;
	}

	packetType = payload[0];
	packetTypeByte = (uint8_t)(packetType & 0x7f);
	packetHeader = packetTypeByte;
	hasSizeTrailer = packetType < 0x3c || packetType >= 0x40;

	if (packetType == 1 && g_gameConfig.asyncFlag == 1) {
		packetHeader |= (g_netSessionState.groupSeqCounter & 0x7f) << 8;
		packetHeader |= 0x8080;
		++g_netSessionState.groupSeqCounter;
		if (g_netSessionState.groupSeqCounter > 127) {
			g_netSessionState.groupSeqCounter = 0;
		}
		wirePacket.header = packetHeader;
		wirePayload = (uint8_t*)&wirePacket.payloadSize;
		wireSize = 2;
		if (hasSizeTrailer) {
			wirePacket.payloadSize = (uint16_t)(payloadSize - 4);
			wirePayload = wirePacket.payload;
			wireSize = 4;
		}
		memcpy(wirePayload, payload + 1, payloadSize - 4);
		wirePayload += payloadSize - 4;
		wireSize += payloadSize - 4;
		if (hasSizeTrailer) {
			if (g_netSessionState.groupPendingPayload.pendingFlush) {
				*wirePayload = 57;
				++wireSize;
				g_netSessionState.groupPendingPayload.pendingFlush = 0;
			} else {
				memcpy(wirePayload, g_netSessionState.groupPendingPayload.payload,
					   g_netSessionState.groupPendingPayload.payloadLength);
				wireSize += g_netSessionState.groupPendingPayload.payloadLength;
			}
		}
		g_netSessionState.groupPendingPayload.payload[0] = 1;
		memcpy(&g_netSessionState.groupPendingPayload.payload[1], payload + 1, payloadSize - 4);
		g_netSessionState.groupPendingPayload.payloadLength = payloadSize - 3;
	} else if (directPlayId == 0) {
		packetHeader |= (g_netSessionState.broadcastSeqCounter & 0x7f) << 8;
		++g_netSessionState.broadcastSeqCounter;
		if (g_netSessionState.broadcastSeqCounter > 127) {
			g_netSessionState.broadcastSeqCounter = 0;
		}
		wirePacket.header = packetHeader;
		wirePayload = (uint8_t*)&wirePacket.payloadSize;
		wireSize = 2;
		if (hasSizeTrailer) {
			wirePacket.payloadSize = (uint16_t)(payloadSize - 4);
			wirePayload = wirePacket.payload;
			wireSize = 4;
		}
		memcpy(wirePayload, payload + 1, payloadSize - 4);
		wirePayload += payloadSize - 4;
		wireSize += payloadSize - 4;
		if (hasSizeTrailer) {
			if (g_netSessionState.broadcastPendingPayload.pendingFlush) {
				*wirePayload = 57;
				++wireSize;
				g_netSessionState.broadcastPendingPayload.pendingFlush = 0;
			} else {
				memcpy(wirePayload, g_netSessionState.broadcastPendingPayload.payload,
					   g_netSessionState.broadcastPendingPayload.payloadLength);
				wireSize += g_netSessionState.broadcastPendingPayload.payloadLength;
			}
		}
		g_netSessionState.broadcastPendingPayload.payload[0] = packetTypeByte;
		memcpy(&g_netSessionState.broadcastPendingPayload.payload[1], payload + 1, payloadSize - 4);
		g_netSessionState.broadcastPendingPayload.payloadLength = payloadSize - 3;
	} else if (directPlayId == g_netSessionState.groupDplayId) {
		packetHeader |= (g_netSessionState.groupSeqCounter & 0x7f) << 8;
		packetHeader |= 0x8080;
		++g_netSessionState.groupSeqCounter;
		if (g_netSessionState.groupSeqCounter > 127) {
			g_netSessionState.groupSeqCounter = 0;
		}
		wirePacket.header = packetHeader;
		wirePayload = (uint8_t*)&wirePacket.payloadSize;
		wireSize = 2;
		if (hasSizeTrailer) {
			wirePacket.payloadSize = (uint16_t)(payloadSize - 4);
			wirePayload = wirePacket.payload;
			wireSize = 4;
		}
		memcpy(wirePayload, payload + 1, payloadSize - 4);
		wirePayload += payloadSize - 4;
		wireSize += payloadSize - 4;
		if (hasSizeTrailer) {
			if (g_netSessionState.groupPendingPayload.pendingFlush) {
				*wirePayload = 57;
				++wireSize;
				g_netSessionState.groupPendingPayload.pendingFlush = 0;
			} else {
				memcpy(wirePayload, g_netSessionState.groupPendingPayload.payload,
					   g_netSessionState.groupPendingPayload.payloadLength);
				wireSize += g_netSessionState.groupPendingPayload.payloadLength;
			}
		}
		g_netSessionState.groupPendingPayload.payload[0] = packetTypeByte;
		memcpy(&g_netSessionState.groupPendingPayload.payload[1], payload + 1, payloadSize - 4);
		g_netSessionState.groupPendingPayload.payloadLength = payloadSize - 3;
	} else {
		unsigned int peerSlot;

		peerSlot = NetReliable_FindOrCreatePeerSlot(directPlayId);
		if (peerSlot < g_netSessionState.netSlotCount && peerSlot < 40) {
			packetHeader |= (g_netSessionState.reliablePeerSlots[peerSlot].sendSeq & 0x7f) << 8;
			++g_netSessionState.reliablePeerSlots[peerSlot].sendSeq;
			if (g_netSessionState.reliablePeerSlots[peerSlot].sendSeq > 127) {
				g_netSessionState.reliablePeerSlots[peerSlot].sendSeq = 0;
			}
		}
		packetHeader |= 0x8000;
		wirePacket.header = packetHeader;
		wirePayload = (uint8_t*)&wirePacket.payloadSize;
		wireSize = 2;
		if (hasSizeTrailer) {
			wirePacket.payloadSize = (uint16_t)(payloadSize - 4);
			wirePayload = wirePacket.payload;
			wireSize = 4;
		}
		memcpy(wirePayload, payload + 1, payloadSize - 4);
		wirePayload += payloadSize - 4;
		wireSize += payloadSize - 4;
#ifdef XWA_MODERN
		/* The original also does this for the peer slot after the last one when the table is full. */
		if (peerSlot < 40)
#endif
		{
			if (hasSizeTrailer) {
				memcpy(wirePayload, &g_netSessionState.reliablePeerSlots[peerSlot].lastPiggybackType,
					   g_netSessionState.reliablePeerSlots[peerSlot].piggybackLength);
				wireSize += g_netSessionState.reliablePeerSlots[peerSlot].piggybackLength;
			}
			g_netSessionState.reliablePeerSlots[peerSlot].lastPiggybackType = packetTypeByte;
			memcpy(g_netSessionState.reliablePeerSlots[peerSlot].piggybackPayload, payload + 1,
				   payloadSize - 4);
			g_netSessionState.reliablePeerSlots[peerSlot].piggybackLength = payloadSize - 3;
		}
	}

	if ((packetType != 1 || g_gameConfig.asyncFlag != 1) && directPlayId != g_netSessionState.localDplayId) {
		if (packetType == 2) {
			memcpy(g_netSessionExportRecvQueue[g_netSentType2WriteIndex].payload, payload, payloadSize);
			g_netSessionExportRecvQueue[g_netSentType2WriteIndex].directPlayId = directPlayId;
			g_netSessionExportRecvQueue[g_netSentType2WriteIndex].payloadSize = payloadSize;
			g_netSessionExportRecvQueue[g_netSentType2WriteIndex].aux = 0;
			g_netSessionExportRecvQueue[g_netSentType2WriteIndex].meta0 = 0;
			g_netSessionExportRecvQueue[g_netSentType2WriteIndex].packetClass = 0;
			g_netSessionExportRecvQueue[g_netSentType2WriteIndex].sequenceByte =
				(wirePacket.header & 0x7f00) >> 8;
			++g_netSentType2WriteIndex;
			if (g_netSentType2WriteIndex >= 256) {
				g_netSentType2WriteIndex = 0;
			}
		}

		memcpy(g_netSessionRecvHistory[g_netSentHistoryWriteIndex].payload, payload, payloadSize);
		g_netSessionRecvHistory[g_netSentHistoryWriteIndex].directPlayId = directPlayId;
		g_netSessionRecvHistory[g_netSentHistoryWriteIndex].payloadSize = payloadSize;
		g_netSessionRecvHistory[g_netSentHistoryWriteIndex].aux = 0;
		g_netSessionRecvHistory[g_netSentHistoryWriteIndex].meta0 = 0;
		if (directPlayId == 0) {
			g_netSessionRecvHistory[g_netSentHistoryWriteIndex].packetClass = 0;
		} else if (directPlayId == g_netSessionState.groupDplayId) {
			g_netSessionRecvHistory[g_netSentHistoryWriteIndex].packetClass = 2;
		} else {
			g_netSessionRecvHistory[g_netSentHistoryWriteIndex].packetClass = 1;
		}
		packetHeader = wirePacket.header;
		g_netSessionRecvHistory[g_netSentHistoryWriteIndex].sequenceByte = (packetHeader & 0x7f00) >> 8;
		++g_netSentHistoryWriteIndex;
		if (g_netSentHistoryWriteIndex >= 128) {
			g_netSentHistoryWriteIndex = 0;
		}
	}

	if (directPlayId == g_netSessionState.localDplayId || directPlayId == 0 ||
		g_netSessionState.dplayInterface == NULL || directPlayId == g_netSessionState.groupDplayId) {
		if (g_netRecvQueueCount >= 1024) {
			NetReliable_CompactLocalReceiveQueue();
		}
		if (g_netRecvQueueCount < 1024) {
			unsigned int peerSlot;

			memcpy(g_netSessionRecvQueue[g_netRecvQueueWriteIndex].payload, payload, payloadSize);
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].directPlayId = g_netSessionState.localDplayId;
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].payloadSize = payloadSize;
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].aux = 0;
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].meta0 = 0;
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].queuedFlag = 0;
			peerSlot = NetReliable_FindOrCreatePeerSlot(g_netSessionState.localDplayId);
			/* Three of the tests of peerSlot below are always true in the original. */
			if (packetType == 1 && g_gameConfig.asyncFlag == 1) {
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 2;
#ifdef XWA_MODERN
				if (peerSlot < g_netSessionState.netSlotCount && peerSlot < 40) {
#else
				if ((peerSlot < g_netSessionState.netSlotCount) < 40) {
#endif
					g_netSessionState.reliablePeerSlots[peerSlot].recvSeqChannelB =
						(packetHeader & 0x7f00) >> 8;
				}
			} else if (directPlayId == 0) {
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 0;
				if (peerSlot < g_netSessionState.netSlotCount && peerSlot < 40) {
					g_netSessionState.reliablePeerSlots[peerSlot].recvSeqChannelA =
						(packetHeader & 0x7f00) >> 8;
				}
			} else if (directPlayId == g_netSessionState.groupDplayId) {
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 2;
#ifdef XWA_MODERN
				if (peerSlot < g_netSessionState.netSlotCount && peerSlot < 40) {
#else
				if ((peerSlot < g_netSessionState.netSlotCount) < 40) {
#endif
					g_netSessionState.reliablePeerSlots[peerSlot].recvSeqChannelB =
						(packetHeader & 0x7f00) >> 8;
				}
			} else {
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 1;
#ifdef XWA_MODERN
				if (peerSlot < g_netSessionState.netSlotCount && peerSlot < 40) {
#else
				if ((peerSlot < g_netSessionState.netSlotCount) < 40) {
#endif
					g_netSessionState.reliablePeerSlots[peerSlot].recvSeqDefault =
						(packetHeader & 0x7f00) >> 8;
				}
			}
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].sequenceByte = (wirePacket.header & 0x7f00) >> 8;
			++g_netRecvQueueCount;
			++g_netRecvQueueWriteIndex;
			if (g_netRecvQueueWriteIndex >= 1024) {
				g_netRecvQueueWriteIndex = 0;
			}
		}
	}

	if (g_netSessionState.dplayInterface == NULL) {
		return 1;
	}
	if (directPlayId != g_netSessionState.localDplayId) {
		sendResult = g_netSessionState.dplayInterface->lpVtbl->Send(g_netSessionState.dplayInterface,
																	g_netSessionState.localDplayId,
																	directPlayId, 0, &wirePacket, wireSize);
	}
	return sendResult == 0;
}

// FUNCTION: XWA 0x49C0B0
int NetSession_BroadcastPacketToPlayers(const uint32_t* payload, int payloadSize) {
	int result;
	int playerIdx;

	result = g_netSessionState.playerCount;
	playerIdx = 0;
	while (playerIdx < result) {
		result = g_netSessionState.players[playerIdx].dplayId;
		if (result != 0 && g_netSessionState.players[playerIdx].activeFlag != 0) {
			NetSession_SendPacket(g_netSessionState.players[playerIdx].dplayId, payload, payloadSize);
		}
		result = g_netSessionState.playerCount;
		++playerIdx;
	}

	return result;
}

// FUNCTION: XWA 0x49C970
int* NetSession_ReceiveGamePacket(int* outSenderDpid, int* outAux) {
	int* packet;

	while (1) {
		packet = NetSession_ReceivePacket(outSenderDpid, outAux);
		if (packet == NULL || *outSenderDpid != 0) {
			break;
		}
		NetSession_HandleHandshakePacket(*packet, packet);
	}

	return packet;
}

// FUNCTION: XWA 0x49E320
int* NetSession_WaitForGamePacket(int* outDpid, int* outAux, int timeoutSeconds) {
	uint32_t timeoutMs;
	uint32_t startTime;
	int senderDpid;
	int aux;
	int* packet;

	timeoutMs = (uint32_t)(timeoutSeconds * 1000);
	startTime = timeGetTime();

	while (1) {
		if (timeGetTime() - startTime > timeoutMs) {
			return NULL;
		}

		while (1) {
			packet = NetSession_ReceivePacket(&senderDpid, &aux);
			if (packet == NULL || senderDpid != 0) {
				break;
			}
			NetSession_HandleHandshakePacket(*packet, packet);
		}

		if (packet != NULL) {
			break;
		}
	}

	*outDpid = senderDpid;
	*outAux = aux;
	return packet;
}

// FUNCTION: XWA 0x49C9A0
int* NetSession_ReceivePacket(int* outSenderDirectPlayId, int* outPayloadSize) {
	unsigned int queueIndex;
	int sequence;
	int isChannelA;
	int isChannelB;
	int expectedSequence;
	unsigned int peerSlot;
	int delta;
	int remaining;
	unsigned int playerCount;
	unsigned int playerIdx;
	uint32_t request[128];

	if (g_netSessionState.dplayInterface != NULL) {
		int32_t fromId;
		int32_t toId;
		uint32_t wireSize;
		uint32_t response[2];
		NetSessionWirePacket wire;

		g_netSessionState.unusedReceivePollFlag = 0;
		while (1) {
			unsigned int packetType;
			int hasSizeTrailer;
			uint8_t* payload;
			unsigned int payloadSize;
			int isDuplicate;

			if (g_netRecvQueueCount >= 1023) {
				NetReliable_CompactLocalReceiveQueue();
				break;
			}

			wireSize = sizeof(wire);
			if (g_netSessionState.dplayInterface->lpVtbl->Receive(g_netSessionState.dplayInterface, &fromId,
																  &toId, 1, &wire, &wireSize) != 0) {
				break;
			}

			if (fromId == 0) {
				if ((int)wireSize > 512) {
					wireSize = 512;
				}
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].directPlayId = 0;
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].payloadSize = wireSize;
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].queuedFlag = 0;
				memcpy(g_netSessionRecvQueue[g_netRecvQueueWriteIndex].payload, &wire, wireSize);
				++g_netRecvQueueWriteIndex;
				++g_netRecvQueueCount;
				if (g_netRecvQueueWriteIndex >= 1024) {
					g_netRecvQueueWriteIndex = 0;
				}
				continue;
			}

			if (g_unusedNetReceiveLoopDrainBudget != 0) {
				--g_unusedNetReceiveLoopDrainBudget;
				continue;
			}
			if (toId != g_netSessionState.localDplayId) {
				continue;
			}

			packetType = wire.header & 0x7f;
			isChannelB = (wire.header & 0x80) != 0;
			isChannelA = (wire.header & 0x8000) == 0;
			sequence = (wire.header >> 8) & 0x7f;
			payload = (uint8_t*)&wire.payloadSize;
			if (packetType < 0x3c || packetType >= 0x40) {
				hasSizeTrailer = 1;
				payloadSize = wire.payloadSize;
				payload = wire.payload;
			} else {
				hasSizeTrailer = 0;
			}

			if (packetType == 53) {
				response[0] = 52;
				NetSession_SendPacket(fromId, response, 4);
				continue;
			}
			if (packetType == 54) {
				continue;
			}

			if (packetType == 46) {
				int worldTick;
				int resendSequence;
				int historyIndex;
				unsigned int searched;

				memcpy(&worldTick, payload, sizeof(worldTick));
				memcpy(&resendSequence, payload + 4, sizeof(resendSequence));
				peerSlot = NetReliable_FindOrCreatePeerSlot(fromId);
				if (peerSlot < g_netSessionState.netSlotCount && peerSlot < 40) {
					++g_netSessionState.reliablePeerSlots[peerSlot].packetDropCount;
				}
				historyIndex = g_netSentType2WriteIndex;
				searched = 0;
				while (searched < 256) {
					if (g_netSessionExportRecvQueue[historyIndex].payloadSize != 0 &&
						worldTick ==
							(*(int*)&g_netSessionExportRecvQueue[historyIndex].payload[4] & 0x7fffffff)) {
						NetSession_SendSequencedGamePacket(
							fromId, 0, g_netSessionExportRecvQueue[historyIndex].sequenceByte,
							(const uint32_t*)g_netSessionExportRecvQueue[historyIndex].payload,
							g_netSessionExportRecvQueue[historyIndex].payloadSize);
						break;
					}
					++searched;
					++historyIndex;
					if ((unsigned int)historyIndex >= 256) {
						historyIndex = 0;
					}
				}
				if (searched >= 256) {
					response[0] = 57;
					NetSession_SendSequencedGamePacket(fromId, 0, (uint8_t)resendSequence, response, 4);
				}
				continue;
			}

			if (packetType == 56) {
				int resendSequence;
				int resendClass;
				int historyIndex;
				unsigned int searched;

				memcpy(&resendSequence, payload, sizeof(resendSequence));
				memcpy(&resendClass, payload + 4, sizeof(resendClass));
				peerSlot = NetReliable_FindOrCreatePeerSlot(fromId);
				if (peerSlot < g_netSessionState.netSlotCount && peerSlot < 40) {
					++g_netSessionState.reliablePeerSlots[peerSlot].packetDropCount;
				}
				historyIndex = g_netSentHistoryWriteIndex;
				searched = 0;
				while (searched < 128) {
					if (g_netSessionRecvHistory[historyIndex].payloadSize != 0) {
						if (resendClass == 0 || resendClass == 2) {
							if (g_netSessionRecvHistory[historyIndex].sequenceByte == resendSequence &&
								g_netSessionRecvHistory[historyIndex].packetClass == resendClass) {
								NetSession_SendSequencedGamePacket(
									fromId, (uint8_t)resendClass, (uint8_t)resendSequence,
									(const uint32_t*)g_netSessionRecvHistory[historyIndex].payload,
									g_netSessionRecvHistory[historyIndex].payloadSize);
								break;
							}
						} else if (g_netSessionRecvHistory[historyIndex].directPlayId == fromId &&
								   g_netSessionRecvHistory[historyIndex].sequenceByte == resendSequence &&
								   g_netSessionRecvHistory[historyIndex].packetClass == resendClass) {
							NetSession_SendSequencedGamePacket(
								fromId, (uint8_t)resendClass, (uint8_t)resendSequence,
								(const uint32_t*)g_netSessionRecvHistory[historyIndex].payload,
								g_netSessionRecvHistory[historyIndex].payloadSize);
							break;
						}
					}
					++searched;
					++historyIndex;
					if ((unsigned int)historyIndex >= 128) {
						historyIndex = 0;
					}
				}
				if (searched >= 128) {
					response[0] = 57;
					NetSession_SendSequencedGamePacket(fromId, (uint8_t)resendClass, (uint8_t)resendSequence,
													   response, 4);
				}
				continue;
			}

			if (packetType == 55) {
				int nextBroadcast;
				int nextGroup;
				int nextDirected;
				unsigned int historyIndex;
				unsigned int searched;

				memcpy(&nextBroadcast, payload, sizeof(nextBroadcast));
				memcpy(&nextGroup, payload + 4, sizeof(nextGroup));
				memcpy(&nextDirected, payload + 8, sizeof(nextDirected));
				if (nextBroadcast == g_netSessionState.broadcastSeqCounter) {
					nextBroadcast = 128;
				}
				if (nextGroup == g_netSessionState.groupSeqCounter) {
					nextGroup = 128;
				}
				peerSlot = NetReliable_FindOrCreatePeerSlot(fromId);
				if (peerSlot >= g_netSessionState.netSlotCount ||
					g_netSessionState.reliablePeerSlots[peerSlot].sendSeq == nextDirected) {
					nextDirected = 128;
				}
				historyIndex = g_netSentHistoryWriteIndex;
				searched = 0;
				while (searched < 128) {
					if (nextBroadcast == 128 && nextGroup == 128 && nextDirected == 128) {
						break;
					}
					if (g_netSessionRecvHistory[historyIndex].payloadSize != 0) {
						if (g_netSessionRecvHistory[historyIndex].packetClass == 0) {
							if (g_netSessionRecvHistory[historyIndex].sequenceByte == nextBroadcast) {
								NetSession_SendSequencedGamePacket(
									fromId, 0, (uint8_t)nextBroadcast,
									(const uint32_t*)g_netSessionRecvHistory[historyIndex].payload,
									g_netSessionRecvHistory[historyIndex].payloadSize);
								nextBroadcast = 128;
							}
						} else if (g_netSessionRecvHistory[historyIndex].packetClass == 2) {
							if (g_netSessionRecvHistory[historyIndex].sequenceByte == nextGroup) {
								NetSession_SendSequencedGamePacket(
									fromId, 2, (uint8_t)nextGroup,
									(const uint32_t*)g_netSessionRecvHistory[historyIndex].payload,
									g_netSessionRecvHistory[historyIndex].payloadSize);
								nextGroup = 128;
							}
						} else if (g_netSessionRecvHistory[historyIndex].directPlayId == fromId &&
								   g_netSessionRecvHistory[historyIndex].sequenceByte == nextDirected) {
							NetSession_SendSequencedGamePacket(
								fromId, 1, (uint8_t)nextDirected,
								(const uint32_t*)g_netSessionRecvHistory[historyIndex].payload,
								g_netSessionRecvHistory[historyIndex].payloadSize);
							nextDirected = 128;
						}
					}
					++searched;
					++historyIndex;
					if (historyIndex >= 128) {
						historyIndex = 0;
					}
				}
				continue;
			}

			NetReliable_FindOrCreatePeerSlot(fromId);
			if (isChannelA && isChannelB) {
				/* A packet that the sender sent again. The byte after the header gives its channel. */
				NetSessionSequencedWirePacket* resent;
				int packetClass;

				resent = (NetSessionSequencedWirePacket*)&wire;
				packetClass = resent->packetClass;
				if (packetClass == 0) {
					isChannelA = 1;
					isChannelB = 0;
				} else if (packetClass == 2) {
					isChannelB = 1;
					isChannelA = 0;
				} else {
					isChannelA = 0;
					isChannelB = 0;
				}
				payload = (uint8_t*)&resent->payloadSize;
				if (hasSizeTrailer) {
					payload = resent->payload;
					payloadSize = resent->payloadSize;
				} else {
					payloadSize = wireSize - 2;
				}
				if (payloadSize > 508) {
					payloadSize = 508;
				}
				memcpy(g_netSessionRecvQueue[g_netRecvQueueWriteIndex].payload, &packetType,
					   sizeof(packetType));
				memcpy(&g_netSessionRecvQueue[g_netRecvQueueWriteIndex].payload[4], payload, payloadSize);
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].directPlayId = fromId;
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].payloadSize = payloadSize + 4;
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].aux = 0;
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].meta0 = 0;
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].queuedFlag = 1;
				peerSlot = NetReliable_FindOrCreatePeerSlot(fromId);
				if (isChannelA) {
					g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 0;
					if (peerSlot < g_netSessionState.netSlotCount && peerSlot < 40) {
						unsigned int nextSequence;

						nextSequence = g_netSessionState.reliablePeerSlots[peerSlot].recvSeqChannelA + 1;
						if (nextSequence > 127) {
							nextSequence = 0;
						}
						if (sequence == (int)nextSequence) {
							g_netSessionState.reliablePeerSlots[peerSlot].recvSeqChannelA = nextSequence;
						}
					}
				} else if (isChannelB) {
					g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 2;
					if (peerSlot < g_netSessionState.netSlotCount && peerSlot < 40) {
						unsigned int nextSequence;

						nextSequence = g_netSessionState.reliablePeerSlots[peerSlot].recvSeqChannelB + 1;
						if (nextSequence > 127) {
							nextSequence = 0;
						}
						if (sequence == (int)nextSequence) {
							g_netSessionState.reliablePeerSlots[peerSlot].recvSeqChannelB = nextSequence;
						}
					}
				} else {
					g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 1;
					if (peerSlot < g_netSessionState.netSlotCount && peerSlot < 40) {
						unsigned int nextSequence;

						nextSequence = g_netSessionState.reliablePeerSlots[peerSlot].recvSeqDefault + 1;
						if (nextSequence > 127) {
							nextSequence = 0;
						}
						if (sequence == (int)nextSequence) {
							g_netSessionState.reliablePeerSlots[peerSlot].recvSeqDefault = nextSequence;
						}
					}
				}
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].sequenceByte = (uint8_t)sequence;
				++g_netRecvQueueWriteIndex;
				++g_netRecvQueueCount;
				if (g_netRecvQueueWriteIndex >= 1024) {
					g_netRecvQueueWriteIndex = 0;
				}
				continue;
			}

			peerSlot = NetReliable_FindOrCreatePeerSlot(fromId);
			if (hasSizeTrailer && !NetReliable_IsDuplicateRecvSequence(
									  fromId, sequence == 0 ? 127 : sequence - 1, isChannelA, isChannelB)) {
				uint32_t previousType;

				/* The packet before this one is missing: take the copy at the end of this packet. */
				if (peerSlot < g_netSessionState.netSlotCount && peerSlot < 40 && !isChannelB) {
					++g_netSessionState.reliablePeerSlots[peerSlot].packetDropCount;
				}
				payload += payloadSize;
				previousType = *payload++;
				if (previousType != 57) {
					unsigned int previousSize;

					previousSize = wireSize - (uint16_t)(payload - (uint8_t*)&wire);
					if (previousSize > 508) {
						previousSize = 508;
					}
					memcpy(g_netSessionRecvQueue[g_netRecvQueueWriteIndex].payload, &previousType,
						   sizeof(previousType));
					memcpy(&g_netSessionRecvQueue[g_netRecvQueueWriteIndex].payload[4], payload,
						   previousSize);
					g_netSessionRecvQueue[g_netRecvQueueWriteIndex].directPlayId = fromId;
					g_netSessionRecvQueue[g_netRecvQueueWriteIndex].payloadSize = previousSize + 4;
					g_netSessionRecvQueue[g_netRecvQueueWriteIndex].aux = 0;
					g_netSessionRecvQueue[g_netRecvQueueWriteIndex].meta0 = 0;
					g_netSessionRecvQueue[g_netRecvQueueWriteIndex].queuedFlag = 0;
					if (isChannelA) {
						g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 0;
					} else if (isChannelB) {
						g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 2;
					} else {
						g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 1;
					}
					if (sequence == 0) {
						g_netSessionRecvQueue[g_netRecvQueueWriteIndex].sequenceByte = 127;
					} else {
						g_netSessionRecvQueue[g_netRecvQueueWriteIndex].sequenceByte =
							(uint8_t)(sequence - 1);
					}
					++g_netRecvQueueWriteIndex;
					++g_netRecvQueueCount;
					if (g_netRecvQueueWriteIndex >= 1024) {
						g_netRecvQueueWriteIndex = 0;
					}
				}
			}

			isDuplicate = NetReliable_IsDuplicateRecvSequence(fromId, sequence, isChannelA, isChannelB);
			if (isChannelB && isDuplicate) {
				continue;
			}
			payload = (uint8_t*)&wire.payloadSize;
			if (hasSizeTrailer) {
				payload = wire.payload;
				payloadSize = wire.payloadSize;
			} else {
				payloadSize = wireSize - 2;
			}
			if (payloadSize > 508) {
				payloadSize = 508;
			}
			memcpy(g_netSessionRecvQueue[g_netRecvQueueWriteIndex].payload, &packetType, sizeof(packetType));
			memcpy(&g_netSessionRecvQueue[g_netRecvQueueWriteIndex].payload[4], payload, payloadSize);
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].directPlayId = fromId;
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].payloadSize = payloadSize + 4;
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].aux = 0;
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].meta0 = 0;
			if (isDuplicate) {
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].queuedFlag = 1;
			} else {
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].queuedFlag = 0;
			}
			if (isChannelA) {
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 0;
			} else if (isChannelB) {
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 2;
			} else {
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 1;
			}
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].sequenceByte = (uint8_t)sequence;
			++g_netRecvQueueWriteIndex;
			++g_netRecvQueueCount;
			if (g_netRecvQueueWriteIndex >= 1024) {
				g_netRecvQueueWriteIndex = 0;
			}
		}
	}

	/* Ask the peers that have been silent for three seconds to send again what we are missing. */
	playerCount = g_netSessionState.playerCount;
	for (playerIdx = 0; playerIdx < playerCount; ++playerIdx) {
		uint32_t now;

		now = timeGetTime();
		if (g_netSessionState.players[playerIdx].dplayId != g_netSessionState.localDplayId) {
			peerSlot = NetReliable_FindOrCreatePeerSlot(g_netSessionState.players[playerIdx].dplayId);
			if (peerSlot < g_netSessionState.netSlotCount && peerSlot < 8 &&
				now - g_netSessionState.reliablePeerSlots[peerSlot].lastActivityMs > 3000) {
				unsigned int nextSequence;

				g_netSessionState.reliablePeerSlots[peerSlot].lastActivityMs = now;
				g_netSessionScratchPacket[0] = 55;
				nextSequence = g_netSessionState.reliablePeerSlots[peerSlot].recvSeqChannelA + 1;
				if (nextSequence > 127) {
					nextSequence = 0;
				}
				g_netSessionScratchPacket[1] = nextSequence;
				nextSequence = g_netSessionState.reliablePeerSlots[peerSlot].recvSeqChannelB + 1;
				if (nextSequence > 127) {
					nextSequence = 0;
				}
				g_netSessionScratchPacket[2] = nextSequence;
				nextSequence = g_netSessionState.reliablePeerSlots[peerSlot].recvSeqDefault + 1;
				if (nextSequence > 127) {
					nextSequence = 0;
				}
				g_netSessionScratchPacket[3] = nextSequence;
				g_netSessionScratchPacket[4] = timeGetTime();
				NetSession_SendCompactGamePacket(g_netSessionState.reliablePeerSlots[peerSlot].directPlayId,
												 g_netSessionScratchPacket, 20, 0);
			}
		}
	}

	if (g_netRecvQueueCount == 0) {
		return NULL;
	}

	{
		uint8_t missingCounts[40];
		uint8_t inspectedCounts[40];
		uint8_t inspectionLimits[40];
		uint8_t lastSequences[40][3];
		unsigned int previousSlotCount;
		int nextSequence;
		int slot;

		memset(missingCounts, 0, sizeof(missingCounts));
		memset(inspectedCounts, 0, sizeof(inspectedCounts));
		memset(inspectionLimits, 90, sizeof(inspectionLimits));
		memset(lastSequences, 0, sizeof(lastSequences));
		for (slot = 0; slot < (int)g_netSessionState.netSlotCount; ++slot) {
			lastSequences[slot][0] = (uint8_t)g_netSessionState.reliablePeerSlots[slot].prevRecvSeqChannelA;
			lastSequences[slot][1] = (uint8_t)g_netSessionState.reliablePeerSlots[slot].prevRecvSeqDefault;
			lastSequences[slot][2] = (uint8_t)g_netSessionState.reliablePeerSlots[slot].prevRecvSeqChannelB;
		}

		queueIndex = g_netRecvQueueReadIndex;
		remaining = g_netRecvQueueCount;
		while (remaining > 0) {
			unsigned int packetType;
			int firstMissing;
			int missingSequence;
			int missingCount;
			int tickOffset;
			int requestSent;
			int channel;

			previousSlotCount = g_netSessionState.netSlotCount;
			if (g_netSessionRecvQueue[queueIndex].directPlayId == 0) {
				if ((int)queueIndex == g_netRecvQueueReadIndex) {
					memcpy(&g_netSessionState.receiveScratchPacket, &g_netSessionRecvQueue[queueIndex],
						   sizeof(g_netSessionState.receiveScratchPacket));
					*outSenderDirectPlayId = g_netSessionRecvQueue[queueIndex].directPlayId;
					*outPayloadSize = g_netSessionRecvQueue[queueIndex].payloadSize;
					--g_netRecvQueueCount;
					++g_netRecvQueueReadIndex;
					if (g_netRecvQueueReadIndex >= 1024) {
						g_netRecvQueueReadIndex = 0;
					}
					return (int*)g_netSessionState.receiveScratchPacket.payload;
				}
				++queueIndex;
				if ((int)queueIndex >= 1024) {
					queueIndex = 0;
				}
				--remaining;
				continue;
			}

			sequence = g_netSessionRecvQueue[queueIndex].sequenceByte;
			isChannelA = g_netSessionRecvQueue[queueIndex].packetClass == 0;
			isChannelB = g_netSessionRecvQueue[queueIndex].packetClass == 2;
			peerSlot = NetReliable_FindOrCreatePeerSlot(g_netSessionRecvQueue[queueIndex].directPlayId);
			if (previousSlotCount != g_netSessionState.netSlotCount && peerSlot < 40) {
				lastSequences[peerSlot][0] = 127;
				lastSequences[peerSlot][1] = 127;
				lastSequences[peerSlot][2] = 127;
			}
			if (peerSlot < g_netSessionState.netSlotCount) {
				if (inspectedCounts[peerSlot] > inspectionLimits[peerSlot]) {
					++queueIndex;
					if ((int)queueIndex >= 1024) {
						queueIndex = 0;
					}
					--remaining;
					continue;
				}
				if (g_netSessionRecvQueue[queueIndex].queuedFlag == 0) {
					++inspectedCounts[peerSlot];
				}
				if (isChannelA) {
					expectedSequence = g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqChannelA + 1;
					if (expectedSequence > 127) {
						expectedSequence = 0;
					}
					nextSequence = lastSequences[peerSlot][0] + 1;
					if (nextSequence > 127) {
						nextSequence = 0;
					}
				} else if (isChannelB) {
					expectedSequence = g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqChannelB + 1;
					if (expectedSequence > 127) {
						expectedSequence = 0;
					}
					nextSequence = lastSequences[peerSlot][2] + 1;
					if (nextSequence > 127) {
						nextSequence = 0;
					}
				} else {
					expectedSequence = g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqDefault + 1;
					if (expectedSequence > 127) {
						expectedSequence = 0;
					}
					nextSequence = lastSequences[peerSlot][1] + 1;
					if (nextSequence > 127) {
						nextSequence = 0;
					}
				}
			}
#ifdef XWA_MODERN
			else {
				expectedSequence = 0;
				nextSequence = 0;
			}
#endif

			packetType = *(uint32_t*)g_netSessionRecvQueue[queueIndex].payload;
			delta = sequence - expectedSequence;
			if (peerSlot >= g_netSessionState.netSlotCount || (delta >= -28 && (delta < 0 || delta >= 100))) {
				if (NetReliable_RemoveQueuedPacket(queueIndex)) {
					++queueIndex;
					if ((int)queueIndex >= 1024) {
						queueIndex = 0;
					}
				}
				--remaining;
				continue;
			}

			if (expectedSequence == sequence && expectedSequence == nextSequence) {
				g_netSessionState.reliablePeerSlots[peerSlot].lastActivityMs = timeGetTime();
				if (isChannelA) {
					g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqChannelA = sequence;
				} else if (isChannelB) {
					g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqChannelB = sequence;
				} else {
					g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqDefault = sequence;
				}
				g_netLastDeliveredRecvSequence = sequence;
				if (packetType != 1 || g_gameConfig.asyncFlag != 1) {
					++g_netSessionState.reliablePeerSlots[peerSlot].packetCount;
				}
				memcpy(&g_netSessionState.receiveScratchPacket, &g_netSessionRecvQueue[queueIndex],
					   sizeof(g_netSessionState.receiveScratchPacket));
				NetReliable_RemoveQueuedPacket(queueIndex);
				*outSenderDirectPlayId = g_netSessionState.receiveScratchPacket.directPlayId;
				*outPayloadSize = g_netSessionState.receiveScratchPacket.payloadSize;
				return (int*)g_netSessionState.receiveScratchPacket.payload;
			}

			if (packetType == 1 && g_gameConfig.asyncFlag == 1) {
				g_netSessionState.reliablePeerSlots[peerSlot].lastActivityMs = timeGetTime();
				if (isChannelA) {
					g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqChannelA = sequence;
				} else if (isChannelB) {
					g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqChannelB = sequence;
				} else {
					g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqDefault = sequence;
				}
				g_netLastDeliveredRecvSequence = sequence;
				memcpy(&g_netSessionState.receiveScratchPacket, &g_netSessionRecvQueue[queueIndex],
					   sizeof(g_netSessionState.receiveScratchPacket));
				NetReliable_RemoveQueuedPacket(queueIndex);
				*outSenderDirectPlayId = g_netSessionState.receiveScratchPacket.directPlayId;
				*outPayloadSize = g_netSessionState.receiveScratchPacket.payloadSize;
				return (int*)g_netSessionState.receiveScratchPacket.payload;
			}

			if (g_netSessionRecvQueue[queueIndex].queuedFlag == 0) {
				channel = isChannelA ? 0 : (isChannelB ? 2 : 1);
				missingSequence = lastSequences[peerSlot][channel] + 1;
				lastSequences[peerSlot][channel] = (uint8_t)sequence;
				if (missingSequence > 127) {
					missingSequence = 0;
				}
				missingCount = sequence - missingSequence;
				if (missingCount < 0) {
					missingCount += 128;
				}
				firstMissing = missingSequence;
				tickOffset = missingCount * dtMs;
				requestSent = 0;
				if (inspectedCounts[peerSlot] < 127) {
					inspectedCounts[peerSlot] += (uint8_t)missingCount;
				}
				if (missingCounts[peerSlot] > 25) {
					++queueIndex;
					if ((int)queueIndex >= 1024) {
						queueIndex = 0;
					}
					--remaining;
					continue;
				}

				while (missingSequence != sequence) {
					int foundIndex;

					foundIndex = NetReliable_FindQueuedRecvPacket(queueIndex, missingSequence, isChannelA,
																  isChannelB, peerSlot);
					if (foundIndex < 1024 && foundIndex >= 0) {
						if (missingSequence == expectedSequence) {
							g_netSessionState.reliablePeerSlots[peerSlot].lastActivityMs = timeGetTime();
							memcpy(&g_netSessionState.receiveScratchPacket,
								   &g_netSessionRecvQueue[foundIndex],
								   sizeof(g_netSessionState.receiveScratchPacket));
							NetReliable_RemoveQueuedPacket(foundIndex);
							if (isChannelA) {
								g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqChannelA =
									expectedSequence;
							} else if (isChannelB) {
								g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqChannelB =
									expectedSequence;
							} else {
								g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqDefault =
									expectedSequence;
							}
							g_netLastDeliveredRecvSequence = expectedSequence;
							++g_netSessionState.reliablePeerSlots[peerSlot].packetCount;
							*outSenderDirectPlayId = g_netSessionState.receiveScratchPacket.directPlayId;
							*outPayloadSize = g_netSessionState.receiveScratchPacket.payloadSize;
							if (missingCount <= 1) {
								g_netSessionRecvQueue[queueIndex].meta0 = 0;
								g_netSessionRecvQueue[queueIndex].aux = 0;
							}
							return (int*)g_netSessionState.receiveScratchPacket.payload;
						}
						--missingCount;
					} else {
						++missingCounts[peerSlot];
						if (g_netSessionRecvQueue[queueIndex].meta0 == 0) {
							channel = isChannelA ? 0 : (isChannelB ? 2 : 1);
							if (packetType == 2) {
								request[0] = 46;
								request[1] =
									(*(int*)&g_netSessionRecvQueue[queueIndex].payload[4] & 0x7fffffff) -
									tickOffset;
								request[2] = missingSequence;
								NetSession_SendCompactGamePacket(
									g_netSessionRecvQueue[queueIndex].directPlayId, request, 12, 1);
							} else {
								request[0] = 56;
								request[1] = missingSequence;
								request[2] = channel;
								NetSession_SendCompactGamePacket(
									g_netSessionRecvQueue[queueIndex].directPlayId, request, 12, 1);
							}
							++g_netSessionState.reliablePeerSlots[peerSlot].packetRetryCount;
							requestSent = 1;
						} else {
							uint32_t now;
							unsigned int resendTimeout;
							unsigned int maxRequests;

							now = timeGetTime();
							if (g_netSessionState.reliableUseFixedResendTimeouts) {
								resendTimeout = packetType == 2 ? 40000 : 3000;
								maxRequests = 0;
							} else {
								maxRequests = packetType == 2 ? 5 : 3;
								resendTimeout = (1 << g_netSessionRecvQueue[queueIndex].meta0) * 1000;
							}
							if (now - g_netSessionRecvQueue[queueIndex].aux > resendTimeout) {
								if (g_netSessionRecvQueue[queueIndex].meta0 > maxRequests) {
									/* Stop waiting for the missing packets and deliver the next one we have.
									 */
									g_netSessionState.reliablePeerSlots[peerSlot].lastActivityMs =
										timeGetTime();
									missingSequence = firstMissing;
									while (1) {
										foundIndex = NetReliable_FindQueuedRecvPacket(
											queueIndex, missingSequence, isChannelA, isChannelB, peerSlot);
										if (foundIndex >= 0 && foundIndex <= 1024) {
											break;
										}
										if (missingSequence == sequence) {
											if (isChannelA) {
												g_netSessionState.reliablePeerSlots[peerSlot]
													.prevRecvSeqChannelA = sequence;
											} else if (isChannelB) {
												g_netSessionState.reliablePeerSlots[peerSlot]
													.prevRecvSeqChannelB = sequence;
											} else {
												g_netSessionState.reliablePeerSlots[peerSlot]
													.prevRecvSeqDefault = sequence;
											}
											g_netLastDeliveredRecvSequence = sequence;
											++g_netSessionState.reliablePeerSlots[peerSlot].packetCount;
											memcpy(&g_netSessionState.receiveScratchPacket,
												   &g_netSessionRecvQueue[queueIndex],
												   sizeof(g_netSessionState.receiveScratchPacket));
											NetReliable_RemoveQueuedPacket(queueIndex);
											*outSenderDirectPlayId =
												g_netSessionState.receiveScratchPacket.directPlayId;
											*outPayloadSize =
												g_netSessionState.receiveScratchPacket.payloadSize;
											return (int*)g_netSessionState.receiveScratchPacket.payload;
										}
										++missingSequence;
										if (missingSequence > 127) {
											missingSequence = 0;
										}
									}
									memcpy(&g_netSessionState.receiveScratchPacket,
										   &g_netSessionRecvQueue[foundIndex],
										   sizeof(g_netSessionState.receiveScratchPacket));
									NetReliable_RemoveQueuedPacket(foundIndex);
									if (isChannelA) {
										g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqChannelA =
											missingSequence;
									} else if (isChannelB) {
										g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqChannelB =
											missingSequence;
									} else {
										g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqDefault =
											missingSequence;
									}
									g_netLastDeliveredRecvSequence = missingSequence;
									++g_netSessionState.reliablePeerSlots[peerSlot].packetCount;
									*outSenderDirectPlayId =
										g_netSessionState.receiveScratchPacket.directPlayId;
									*outPayloadSize = g_netSessionState.receiveScratchPacket.payloadSize;
									return (int*)g_netSessionState.receiveScratchPacket.payload;
								}
								channel = isChannelA ? 0 : (isChannelB ? 2 : 1);
								if (packetType == 2) {
									request[0] = 46;
									request[1] =
										(*(int*)&g_netSessionRecvQueue[queueIndex].payload[4] & 0x7fffffff) -
										tickOffset;
									request[2] = missingSequence;
									NetSession_SendCompactGamePacket(
										g_netSessionRecvQueue[queueIndex].directPlayId, request, 12, 1);
								} else {
									request[0] = 56;
									request[1] = missingSequence;
									request[2] = channel;
									NetSession_SendCompactGamePacket(
										g_netSessionRecvQueue[queueIndex].directPlayId, request, 12, 1);
								}
								requestSent = 1;
							}
						}
					}
					tickOffset -= dtMs;
					++missingSequence;
					if (missingSequence > 127) {
						missingSequence = 0;
					}
				}

				if (missingCount <= 0) {
					g_netSessionRecvQueue[queueIndex].meta0 = 0;
					g_netSessionRecvQueue[queueIndex].aux = 0;
				} else if (requestSent == 1) {
					++g_netSessionRecvQueue[queueIndex].meta0;
					g_netSessionRecvQueue[queueIndex].aux = timeGetTime();
				}
			} else if ((int)queueIndex == g_netRecvQueueReadIndex) {
				if (!NetReliable_RemoveQueuedPacket(queueIndex)) {
					--remaining;
					continue;
				}
			}
			++queueIndex;
			if ((int)queueIndex >= 1024) {
				queueIndex = 0;
			}
			--remaining;
		}
	}

	if (g_netRecvQueueCount >= 1023) {
		/* The queue is full: deliver the first packet that we have asked for again. */
		queueIndex = g_netRecvQueueReadIndex;
		for (remaining = g_netRecvQueueCount; remaining > 0; --remaining) {
			if (g_netSessionRecvQueue[queueIndex].directPlayId == 0) {
				++queueIndex;
				if ((int)queueIndex >= 1024) {
					queueIndex = 0;
				}
				continue;
			}

			sequence = g_netSessionRecvQueue[queueIndex].sequenceByte;
			isChannelA = g_netSessionRecvQueue[queueIndex].packetClass == 0;
			isChannelB = g_netSessionRecvQueue[queueIndex].packetClass == 2;
			peerSlot = NetReliable_FindOrCreatePeerSlot(g_netSessionRecvQueue[queueIndex].directPlayId);
			if (peerSlot < g_netSessionState.netSlotCount && peerSlot < 40) {
				if (isChannelA) {
					expectedSequence = g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqChannelA + 1;
					if (expectedSequence > 127) {
						expectedSequence = 0;
					}
				} else if (isChannelB) {
					expectedSequence = g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqChannelB + 1;
					if (expectedSequence > 127) {
						expectedSequence = 0;
					}
				} else {
					expectedSequence = g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqDefault + 1;
					if (expectedSequence > 127) {
						expectedSequence = 0;
					}
				}
			}
#ifdef XWA_MODERN
			else {
				expectedSequence = 0;
			}
#endif

			delta = sequence - expectedSequence;
			if (peerSlot >= g_netSessionState.netSlotCount || (delta >= -27 && (delta < 0 || delta >= 100))) {
				if (NetReliable_RemoveQueuedPacket(queueIndex)) {
					++queueIndex;
				}
				if ((int)queueIndex >= 1024) {
					queueIndex = 0;
				}
				continue;
			}
			if (g_netSessionRecvQueue[queueIndex].meta0 != 0) {
				if (isChannelA) {
					g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqChannelA = sequence;
				} else if (isChannelB) {
					g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqChannelB = sequence;
				} else {
					g_netSessionState.reliablePeerSlots[peerSlot].prevRecvSeqDefault = sequence;
				}
				g_netLastDeliveredRecvSequence = sequence;
				++g_netSessionState.reliablePeerSlots[peerSlot].packetCount;
				memcpy(&g_netSessionState.receiveScratchPacket, &g_netSessionRecvQueue[queueIndex],
					   sizeof(g_netSessionState.receiveScratchPacket));
				NetReliable_RemoveQueuedPacket(queueIndex);
				*outSenderDirectPlayId = g_netSessionState.receiveScratchPacket.directPlayId;
				*outPayloadSize = g_netSessionState.receiveScratchPacket.payloadSize;
				return (int*)g_netSessionState.receiveScratchPacket.payload;
			}
			++queueIndex;
			if ((int)queueIndex >= 1024) {
				queueIndex = 0;
			}
		}
	}

	return NULL;
}

// FUNCTION: XWA 0x49E040
int NetSession_SendCompactGamePacket(int destDplayId, const uint32_t* packet, int packetSize, int flags) {
	uint32_t packetType;
	uint16_t packetHeader;
	int hasSizeTrailer;
	NetSessionWirePacket wirePacket;
	uint8_t* wirePayload;
	int wireSize;
	int sendResult;

	(void)flags;

	sendResult = 0;
	if (g_netSessionState.dplayInterface == NULL) {
		return 1;
	}

	packetType = packet[0];
	packetHeader = (uint8_t)(packetType & 0x7f);
	hasSizeTrailer = packetType < 0x3c || packetType >= 0x40;
	if ((packetType == 1 && g_gameConfig.asyncFlag == 1) ||
		(destDplayId != 0 && destDplayId == g_netSessionState.groupDplayId)) {
		packetHeader |= 0x8080;
	}
	wirePacket.header = packetHeader;
	wirePayload = (uint8_t*)&wirePacket.payloadSize;
	wireSize = 2;
	if (hasSizeTrailer) {
		wirePacket.payloadSize = (uint16_t)(packetSize - 4);
		wirePayload = wirePacket.payload;
		wireSize = 4;
	}
	memcpy(wirePayload, packet + 1, packetSize - 4);
	wirePayload += packetSize - 4;
	wireSize += packetSize - 4;
	if (hasSizeTrailer) {
		*wirePayload = 57;
		++wireSize;
	}

	if (destDplayId != g_netSessionState.localDplayId) {
		sendResult = g_netSessionState.dplayInterface->lpVtbl->Send(g_netSessionState.dplayInterface,
																	g_netSessionState.localDplayId,
																	destDplayId, 0, &wirePacket, wireSize);
	}
	return sendResult == 0;
}

// FUNCTION: XWA 0x49E160
int NetSession_SendSequencedGamePacket(int destDplayId, uint8_t localSeq, uint8_t remoteSeq,
									   const uint32_t* packet, unsigned int packetSize) {
	uint32_t packetType;
	uint16_t packetHeader;
	int hasSizeTrailer;
	NetSessionSequencedWirePacket wirePacket;
	uint8_t* wirePayload;
	int wireSize;
	int sendResult;

	sendResult = 0;
	if (g_netSessionState.dplayInterface == NULL) {
		return 1;
	}

	packetType = packet[0];
	packetHeader = (uint8_t)(packetType & 0x7f);
	hasSizeTrailer = packetType < 0x3c || packetType >= 0x40;
	packetHeader |= (remoteSeq & 0x7f) << 8;
	packetHeader |= 0x80;
	packetHeader &= 0x7fff;
	wirePacket.header = packetHeader;
	wirePacket.packetClass = localSeq;
	wirePayload = (uint8_t*)&wirePacket.payloadSize;
	wireSize = 3;
	if (hasSizeTrailer) {
		wirePacket.payloadSize = (uint16_t)(packetSize - 4);
		wirePayload = wirePacket.payload;
		wireSize = 5;
	}
	memcpy(wirePayload, packet + 1, packetSize - 4);
	wirePayload += packetSize - 4;
	wireSize += packetSize - 4;
	if (hasSizeTrailer) {
		*wirePayload = 57;
		++wireSize;
	}

	if (destDplayId != g_netSessionState.localDplayId) {
		sendResult = g_netSessionState.dplayInterface->lpVtbl->Send(g_netSessionState.dplayInterface,
																	g_netSessionState.localDplayId,
																	destDplayId, 0, &wirePacket, wireSize);
	} else {
		if (g_netRecvQueueCount >= 1024) {
			NetReliable_CompactLocalReceiveQueue();
		}
		if (g_netRecvQueueCount < 1024) {
			memcpy(g_netSessionRecvQueue[g_netRecvQueueWriteIndex].payload, packet, packetSize);
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].directPlayId = g_netSessionState.localDplayId;
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].payloadSize = packetSize;
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = localSeq;
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].sequenceByte = remoteSeq;
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].queuedFlag = 1;
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].aux = 0;
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].meta0 = 0;
			++g_netRecvQueueCount;
			++g_netRecvQueueWriteIndex;
			if (g_netRecvQueueWriteIndex >= 1024) {
				g_netRecvQueueWriteIndex = 0;
			}
		}
	}
	return sendResult == 0;
}

// FUNCTION: XWA 0x49E950
void NetReliable_ResetRecvQueueState(void) {
	uint32_t slot;

	g_netRecvQueueReadIndex = g_netRecvQueueWriteIndex;
	g_netRecvQueueCount = 0;

	for (slot = 0; slot < g_netSessionState.netSlotCount; ++slot) {
		NetReliablePeerSlot* peer;

		peer = &g_netSessionState.reliablePeerSlots[slot];
		peer->prevRecvSeqDefault = peer->recvSeqDefault;
		peer->prevRecvSeqChannelA = peer->recvSeqChannelA;
		peer->prevRecvSeqChannelB = peer->recvSeqChannelB;
		peer->lastActivityMs = timeGetTime();
	}
}

// FUNCTION: XWA 0x49E890
unsigned int NetReliable_FindOrCreatePeerSlot(int directPlayId) {
	unsigned int slot;

	for (slot = 0; slot < g_netSessionState.netSlotCount; ++slot) {
		if (g_netSessionState.reliablePeerSlots[slot].directPlayId == directPlayId) {
			return slot;
		}
	}

	if (slot == g_netSessionState.netSlotCount && slot < 40u) {
		g_netSessionState.reliablePeerSlots[slot].directPlayId = directPlayId;
		g_netSessionState.reliablePeerSlots[slot].prevRecvSeqDefault = 127;
		g_netSessionState.reliablePeerSlots[slot].prevRecvSeqChannelA = 127;
		g_netSessionState.reliablePeerSlots[slot].prevRecvSeqChannelB = 127;
		g_netSessionState.reliablePeerSlots[slot].recvSeqDefault = 127;
		g_netSessionState.reliablePeerSlots[slot].recvSeqChannelA = 127;
		g_netSessionState.reliablePeerSlots[slot].recvSeqChannelB = 127;
		g_netSessionState.reliablePeerSlots[slot].sendSeq = 0;
		g_netSessionState.reliablePeerSlots[slot].lastPiggybackType = 57;
		g_netSessionState.reliablePeerSlots[slot].piggybackLength = 1;
		g_netSessionState.reliablePeerSlots[slot].lastActivityMs = timeGetTime();
		g_netSessionState.reliablePeerSlots[slot].packetCount = 0;
		g_netSessionState.reliablePeerSlots[slot].packetDropCount = 0;
		++g_netSessionState.netSlotCount;
	}

	return slot;
}

// FUNCTION: XWA 0x49E610
int NetReliable_IsDuplicateRecvSequence(int directPlayId, int sequence, int channelA, int channelB) {
	uint32_t savedSlotCount;
	unsigned int slot;
	int recvSeq;
	int delta;

	savedSlotCount = g_netSessionState.netSlotCount;
	slot = NetReliable_FindOrCreatePeerSlot(directPlayId);
	if (savedSlotCount != g_netSessionState.netSlotCount || slot >= 40u) {
		return 0;
	}

	if (channelA) {
		recvSeq = g_netSessionState.reliablePeerSlots[slot].recvSeqChannelA;
	} else if (channelB) {
		recvSeq = g_netSessionState.reliablePeerSlots[slot].recvSeqChannelB;
	} else {
		recvSeq = g_netSessionState.reliablePeerSlots[slot].recvSeqDefault;
	}

	delta = sequence - recvSeq;
	if (delta >= -64 && (delta <= 0 || delta >= 64)) {
		return 1;
	}

	if (channelA) {
		g_netSessionState.reliablePeerSlots[slot].recvSeqChannelA = sequence;
	} else if (channelB) {
		g_netSessionState.reliablePeerSlots[slot].recvSeqChannelB = sequence;
	} else {
		g_netSessionState.reliablePeerSlots[slot].recvSeqDefault = sequence;
	}
	return 0;
}

// FUNCTION: XWA 0x49E6D0
int NetReliable_FindQueuedRecvPacket(int unused, int remoteSeq, int wantType0, int wantType2, int peerSlot) {
	int queueIndex;
	int remaining;

	(void)unused;

	queueIndex = g_netRecvQueueReadIndex;
	remaining = g_netRecvQueueCount;
	while (remaining != 0) {
		NetQueuedPacket* packet;

		packet = &g_netSessionRecvQueue[queueIndex];
		if (packet->queuedFlag != 0) {
			uint8_t packetClass;
			int sequenceByte;
			int isClass0;
			int isClass2;
			uint32_t slot;

			packetClass = packet->packetClass;
			sequenceByte = packet->sequenceByte;
			isClass0 = packetClass == 0;
			isClass2 = packetClass == 2;

			slot = 0;
			while (slot < g_netSessionState.netSlotCount) {
				if (g_netSessionState.reliablePeerSlots[slot].directPlayId == packet->directPlayId) {
					break;
				}
				++slot;
			}

			if ((int)slot == peerSlot) {
				if (wantType0) {
					if (isClass0 && sequenceByte == remoteSeq) {
						return queueIndex;
					}
				} else if (wantType2) {
					if (isClass2 && sequenceByte == remoteSeq) {
						return queueIndex;
					}
				} else if (!isClass0 && !isClass2 && sequenceByte == remoteSeq) {
					return queueIndex;
				}
			}
		}

		++queueIndex;
		if ((unsigned int)queueIndex >= 1024u) {
			queueIndex = 0;
		}
		--remaining;
	}

	return -1;
}

// FUNCTION: XWA 0x49E7B0
int NetReliable_RemoveQueuedPacket(unsigned int queueIndex) {
	if ((int)queueIndex == g_netRecvQueueReadIndex) {
		++g_netRecvQueueReadIndex;
		--g_netRecvQueueCount;
		if (g_netRecvQueueReadIndex >= 1024) {
			g_netRecvQueueReadIndex = 0;
		}
		return 1;
	}

	{
		unsigned int dstIndex;
		unsigned int srcIndex;
		unsigned int endIndex;

		dstIndex = queueIndex;
		srcIndex = queueIndex + 1;
		if (srcIndex >= 1024u) {
			srcIndex = 0;
		}

		endIndex = (unsigned int)(g_netRecvQueueReadIndex + g_netRecvQueueCount);
		if (endIndex >= 1024u) {
			endIndex -= 1024u;
		}

		while (srcIndex != endIndex) {
			g_netSessionRecvQueue[dstIndex] = g_netSessionRecvQueue[srcIndex];
			++dstIndex;
			if (dstIndex >= 1024u) {
				dstIndex = 0;
			}
			++srcIndex;
			if (srcIndex >= 1024u) {
				srcIndex = 0;
			}
		}
	}

	--g_netRecvQueueCount;
	if (g_netRecvQueueWriteIndex == 0) {
		g_netRecvQueueWriteIndex = 1023;
	} else {
		--g_netRecvQueueWriteIndex;
	}
	return 0;
}

// FUNCTION: XWA 0x49E9F0
int NetReliable_CompactLocalReceiveQueue(void) {
	unsigned int dstIndex;
	unsigned int srcIndex;
	unsigned int keptCount;
	unsigned int slot;

	dstIndex = (unsigned int)g_netRecvQueueReadIndex;
	srcIndex = (unsigned int)g_netRecvQueueReadIndex;
	keptCount = 0;

	while (g_netRecvQueueCount > 0) {
		if (g_netSessionRecvQueue[srcIndex].directPlayId == 0 ||
			g_netSessionRecvQueue[srcIndex].directPlayId == g_netSessionState.hostDplayId) {
			memmove(&g_netSessionRecvQueue[dstIndex], &g_netSessionRecvQueue[srcIndex],
					sizeof(g_netSessionRecvQueue[srcIndex]));
			++dstIndex;
			if (dstIndex >= 1024u) {
				dstIndex = 0;
			}
			++keptCount;
		}

		++srcIndex;
		if (srcIndex >= 1024u) {
			srcIndex = 0;
		}
		--g_netRecvQueueCount;
	}

	g_netRecvQueueCount = (int)keptCount;
	g_netRecvQueueWriteIndex = (int)dstIndex;

	for (slot = 0; slot < g_netSessionState.netSlotCount; ++slot) {
		if (g_netSessionState.reliablePeerSlots[slot].directPlayId != g_netSessionState.hostDplayId) {
			g_netSessionState.reliablePeerSlots[slot].prevRecvSeqDefault =
				g_netSessionState.reliablePeerSlots[slot].recvSeqDefault;
			g_netSessionState.reliablePeerSlots[slot].prevRecvSeqChannelA =
				g_netSessionState.reliablePeerSlots[slot].recvSeqChannelA;
			g_netSessionState.reliablePeerSlots[slot].prevRecvSeqChannelB =
				g_netSessionState.reliablePeerSlots[slot].recvSeqChannelB;
			g_netSessionState.reliablePeerSlots[slot].lastActivityMs = timeGetTime();
		}
	}

	return 1;
}

// FUNCTION: XWA 0x49C960
int NetSession_GetLocalPlayerId(void) { return g_netSessionState.localPlayerId; }

// FUNCTION: XWA 0x49E3C0
int NetSession_GetHostDplayId(void) { return g_netSessionState.hostDplayId; }

// FUNCTION: XWA 0x49E3D0
int NetSession_GetLocalDplayId(void) { return g_netSessionState.localDplayId; }

// FUNCTION: XWA 0x49E5F0
int NetSession_StubReturnTrue(void) { return 1; }

// FUNCTION: XWA 0x49E600
int NetSession_ExitStub(int packetType) {
	(void)packetType;
	return 0;
}

// FUNCTION: XWA 0x49C950
int NetSession_GetPlayerCount(void) {
	if (g_netSessionState.playerCount == 0) {
		return 1;
	}

	return g_netSessionState.playerCount;
}

// FUNCTION: XWA 0x49E3E0
char* NetSession_GetPlayerName(int playerSlot) {
	int playerCount;
	int rosterIdx;

	playerCount = g_netSessionState.playerCount;
	if (playerCount == 1) {
		return g_netSessionState.localPlayerName;
	}

	rosterIdx = 0;
	while (rosterIdx < playerCount) {
		int directPlayId;
		int slot;

		directPlayId = g_netSessionState.players[rosterIdx].dplayId;
		slot = 0;
		while (slot < 8 && directPlayId != g_netSessionState.players[slot].dplayId) {
			++slot;
		}

		if (slot == playerSlot) {
			return g_netSessionState.players[rosterIdx].playerName;
		}

		++rosterIdx;
	}

	return g_emptyString;
}

// FUNCTION: XWA 0x49C930
SessionPlayerInfo* NetSession_GetPlayerRoster(int* outCount) {
	*outCount = g_netSessionState.playerCount;
	return g_netSessionState.players;
}

// FUNCTION: XWA 0x49E3A0
int NetSession_FindPlayerSlotByDpid(int dpid) {
	int slot;

	for (slot = 0; slot < 8; ++slot) {
		if (dpid == g_netSessionState.players[slot].dplayId) {
			break;
		}
	}
	return slot;
}

// FUNCTION: XWA 0x49E5D0
int NetSession_CountActivePlayers(void) {
	int count;
	int slot;

	count = 0;
	for (slot = 0; slot < 8; ++slot) {
		if (g_netSessionState.players[slot].activeFlag == 1) {
			++count;
		}
	}
	return count;
}

// FUNCTION: XWA 0x49E9B0
int NetReliable_GetPeerPacketDropCountByDpid(int directPlayId) {
	uint32_t slot;

	if (g_netSessionState.netSlotCount == 0) {
		return -1;
	}

	for (slot = 0; slot < g_netSessionState.netSlotCount; ++slot) {
		if (g_netSessionState.reliablePeerSlots[slot].directPlayId == directPlayId) {
			return g_netSessionState.reliablePeerSlots[slot].packetDropCount;
		}
	}

	return -1;
}

// FUNCTION: XWA 0x49BA80
int AERON_DXAPI NetSession_EnumPlayersCallback(int32_t dplayId, uint32_t playerType,
											   const XwaDirectPlayName* name, uint32_t flags, void* context) {
	(void)flags;
	(void)context;

	if (playerType != 0) {
		if (g_netSessionState.playerCount >= 8) {
			return 0;
		}
		if (PilotData_HasNetworkPlayerDpid(dplayId)) {
			strncpy(g_netSessionState.players[g_netSessionState.playerCount].sessionName, name->longName, 16);
			strncpy(g_netSessionState.players[g_netSessionState.playerCount].playerName, name->shortName, 16);
			g_netSessionState.players[g_netSessionState.playerCount].sessionName[15] = '\0';
			g_netSessionState.players[g_netSessionState.playerCount].playerName[15] = '\0';
			g_netSessionState.players[g_netSessionState.playerCount].dplayId = dplayId;
			g_netSessionState.players[g_netSessionState.playerCount].activeFlag = 1;
			++g_netSessionState.playerCount;
		}
	}
	return 1;
}

// FUNCTION: XWA 0x49BB50
void NetSession_HandleHandshakePacket(int packetOpcode, const int* packet) {
	int i;
	uint8_t* summary;

	switch (packetOpcode) {
		case 259:
			if (packet[1] == 1) {
				for (i = 0; i < g_netSessionState.playerCount; ++i) {
					if (g_netSessionState.players[i].dplayId == packet[2]) {
						strcpy(g_netSessionState.players[i].playerName, (const char*)packet + 28);
						strcpy(g_netSessionState.players[i].sessionName,
							   (const char*)packet + 28 + strlen(g_netSessionState.players[i].playerName) +
								   1);
						g_netSessionState.players[i].playerName[12] = '\0';
						g_netSessionState.players[i].sessionName[12] = '\0';
						break;
					}
				}
			}
			break;

		case 5:
			if (g_netSessionState.localPlayerId == 0) {
				break;
			}
			if (g_netSessionFlightHandshakeActive) {
				if (packet[1] != 1) {
					break;
				}
				for (i = 0; i < g_netSessionState.playerCount; ++i) {
					if (g_netSessionState.players[i].dplayId == packet[2]) {
						if (g_netSessionState.players[i].activeFlag) {
							g_netSessionScratchPacket[0] = 13;
							NetSession_SendPacket(g_netSessionState.localDplayId, g_netSessionScratchPacket,
												  4);
						}
						g_netSessionState.dplayInterface->lpVtbl->DeletePlayerFromGroup(
							g_netSessionState.dplayInterface, g_netSessionState.groupDplayId, packet[2]);
						g_netSessionState.players[i].activeFlag = 0;
						break;
					}
				}
				for (i = 0; i < (int)g_netSessionState.netSlotCount; ++i) {
					if (g_netSessionState.reliablePeerSlots[i].directPlayId == packet[2]) {
						--g_netSessionState.netSlotCount;
						memcpy(&g_netSessionState.reliablePeerSlots[i],
							   &g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount],
							   sizeof(g_netSessionState.reliablePeerSlots[i]));
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount].directPlayId = 0;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount]
							.prevRecvSeqDefault = 127;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount]
							.prevRecvSeqChannelA = 127;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount]
							.prevRecvSeqChannelB = 127;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount].recvSeqDefault =
							127;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount].recvSeqChannelA =
							127;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount].recvSeqChannelB =
							127;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount].sendSeq = 0;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount]
							.lastPiggybackType = 57;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount].piggybackLength =
							1;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount].lastActivityMs =
							0;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount].packetCount = 0;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount].packetDropCount =
							0;
						break;
					}
				}
			} else {
				if (packet[1] != 1) {
					break;
				}
				g_netSessionState.playerCount = 0;
				g_netSessionState.dplayInterface->lpVtbl->EnumPlayers(
					g_netSessionState.dplayInterface, NULL, NetSession_EnumPlayersCallback, NULL, 0);
				g_netSessionState.dplayInterface->lpVtbl->DeletePlayerFromGroup(
					g_netSessionState.dplayInterface, g_netSessionState.groupDplayId, packet[2]);
				for (i = 0; i < (int)g_netSessionState.netSlotCount; ++i) {
					if (g_netSessionState.reliablePeerSlots[i].directPlayId == packet[2]) {
						--g_netSessionState.netSlotCount;
						memcpy(&g_netSessionState.reliablePeerSlots[i],
							   &g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount],
							   sizeof(g_netSessionState.reliablePeerSlots[i]));
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount].directPlayId = 0;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount]
							.prevRecvSeqDefault = 127;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount]
							.prevRecvSeqChannelA = 127;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount]
							.prevRecvSeqChannelB = 127;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount].recvSeqDefault =
							127;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount].recvSeqChannelA =
							127;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount].recvSeqChannelB =
							127;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount].sendSeq = 0;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount]
							.lastPiggybackType = 57;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount].piggybackLength =
							1;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount].lastActivityMs =
							0;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount].packetCount = 0;
						g_netSessionState.reliablePeerSlots[g_netSessionState.netSlotCount].packetDropCount =
							0;
						break;
					}
				}
			}
			break;

		case 3:
			if (g_netSessionState.localPlayerId == 0) {
				break;
			}
			if (g_netSessionFlightHandshakeActive) {
				if (packet[1] == 1 && packet[2] != g_netSessionState.localDplayId) {
					g_netSessionScratchPacket[0] = 59;
					g_netSessionScratchPacket[1] = 0;
					g_netSessionScratchPacket[2] = g_netSessionState.netSlotCount;
					g_netSessionScratchPacket[3] = timeGetTime();
					summary = (uint8_t*)&g_netSessionScratchPacket[4];
					for (i = 0; i < (int)g_netSessionState.netSlotCount; ++i) {
						*(int32_t*)summary = g_netSessionState.reliablePeerSlots[i].directPlayId;
						summary += 4;
						*summary++ = (uint8_t)g_netSessionState.reliablePeerSlots[i].prevRecvSeqChannelA;
						*summary++ = (uint8_t)g_netSessionState.reliablePeerSlots[i].prevRecvSeqChannelB;
						*summary++ = (uint8_t)g_netSessionState.reliablePeerSlots[i].recvSeqChannelA;
						*summary++ = (uint8_t)g_netSessionState.reliablePeerSlots[i].recvSeqChannelB;
					}
					NetSession_SendPacket(packet[2], g_netSessionScratchPacket,
										  8 * g_netSessionState.netSlotCount + 16);

					g_netSessionScratchPacket[0] = 58;
					g_netSessionScratchPacket[1] = Mission_GetElapsedClockSeconds();
					g_netSessionScratchPacket[2] = 0x302e32; /* "2.0" */
					g_netSessionScratchPacket[3] = 0;
					NetSession_SendPacket(packet[2], g_netSessionScratchPacket, 16);
				}
			} else if (packet[1] == 1) {
				if (packet[2] != g_netSessionState.localDplayId) {
					g_netSessionScratchPacket[0] = 59;
					g_netSessionScratchPacket[1] = 0;
					g_netSessionScratchPacket[2] = g_netSessionState.netSlotCount;
					g_netSessionScratchPacket[3] = timeGetTime();
					summary = (uint8_t*)&g_netSessionScratchPacket[4];
					for (i = 0; i < (int)g_netSessionState.netSlotCount; ++i) {
						*(int32_t*)summary = g_netSessionState.reliablePeerSlots[i].directPlayId;
						summary += 4;
						*summary++ = (uint8_t)g_netSessionState.reliablePeerSlots[i].prevRecvSeqChannelA;
						*summary++ = (uint8_t)g_netSessionState.reliablePeerSlots[i].prevRecvSeqChannelB;
						*summary++ = (uint8_t)g_netSessionState.reliablePeerSlots[i].recvSeqChannelA;
						*summary++ = (uint8_t)g_netSessionState.reliablePeerSlots[i].recvSeqChannelB;
					}
					NetSession_SendPacket(packet[2], g_netSessionScratchPacket,
										  8 * g_netSessionState.netSlotCount + 16);

					g_netSessionScratchPacket[0] = 58;
					g_netSessionScratchPacket[1] = 0;
					NetSession_SendPacket(packet[2], g_netSessionScratchPacket, 8);
				}

				g_netSessionState.playerCount = 0;
				g_netSessionState.dplayInterface->lpVtbl->EnumPlayers(
					g_netSessionState.dplayInterface, NULL, NetSession_EnumPlayersCallback, NULL, 0);
				for (i = 0; i < g_netSessionState.playerCount; ++i) {
					if (g_netSessionState.players[i].dplayId != g_netSessionState.localDplayId) {
						g_netSessionState.dplayInterface->lpVtbl->AddPlayerToGroup(
							g_netSessionState.dplayInterface, g_netSessionState.groupDplayId,
							g_netSessionState.players[i].dplayId);
					}
				}
			}
			break;
	}
}

// FUNCTION: XWA 0x49AFC0
int NetSession_InitGameSession(const char* sessionName, const char* pilotName, int localId,
							   const char* mpGameName, const char* networkType, int numHumanPlayers,
							   int inProgressLaunch) {
	int slot;

	(void)mpGameName;
	(void)inProgressLaunch;

	/* TODO: Reimplement NetSession_InitGameSession @ 0x49AFC0. */
	g_frontState.netPlayerCount = numHumanPlayers > 0 ? numHumanPlayers : 1;
	if (g_frontState.netPlayerCount > 32) {
		g_frontState.netPlayerCount = 32;
	}

	memset(&g_netSessionState, 0, sizeof(g_netSessionState));
	memset(g_frontState.netPlayers, 0, sizeof(g_frontState.netPlayers));

	g_netSessionState.networkType = networkType;
	g_netSessionState.playerCount = numHumanPlayers > 0 ? numHumanPlayers : 1;
	if (g_netSessionState.playerCount > 8) {
		g_netSessionState.playerCount = 8;
	}
	g_netSessionState.localPlayerId = localId > 0 ? localId : 1;
	g_netSessionState.localDplayId = localId > 0 ? localId : 1;
	g_netSessionState.unusedLocalDplayIdMirror = g_netSessionState.localDplayId;
	g_netSessionState.hostDplayId = g_netSessionState.localDplayId;

	if (sessionName != 0) {
		int i;

		for (i = 0; i < 15 && sessionName[i] != '\0'; ++i) {
			g_netSessionState.sessionName[i] = sessionName[i];
			g_netSessionState.players[0].sessionName[i] = sessionName[i];
		}
		g_netSessionState.sessionName[i] = '\0';
		g_netSessionState.players[0].sessionName[i] = '\0';
	}
	if (pilotName != 0) {
		int i;

		for (i = 0; i < 15 && pilotName[i] != '\0'; ++i) {
			g_netSessionState.localPlayerName[i] = pilotName[i];
			g_frontState.netPlayers[0].playerName[i] = pilotName[i];
			g_netSessionState.players[0].playerName[i] = pilotName[i];
		}
		g_netSessionState.localPlayerName[i] = '\0';
		g_frontState.netPlayers[0].playerName[i] = '\0';
		g_netSessionState.players[0].playerName[i] = '\0';
	}
	for (slot = 0; slot < g_netSessionState.playerCount; ++slot) {
		int directPlayId;

		directPlayId = slot == 0 ? g_netSessionState.localDplayId : slot + 1;
		g_frontState.netPlayers[slot].playerId = directPlayId;
		g_frontState.netPlayers[slot].readyFlag = 1;
		g_netSessionState.players[slot].dplayId = directPlayId;
		g_netSessionState.players[slot].activeFlag = 1;
		if (slot != 0) {
			g_netSessionState.players[slot].sessionName[0] = '\0';
			g_netSessionState.players[slot].playerName[0] = '\0';
		}
	}
	return 1;
}

// FUNCTION: XWA 0x49B9D0
void NetSession_Shutdown(void) {
	/* TODO: Reimplement NetSession_Shutdown @ 0x49B9D0. */
	g_frontState.netPlayerCount = 0;
	g_netSessionState.playerCount = 0;
}
