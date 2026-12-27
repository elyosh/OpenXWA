#include "xwa/net/net_session.h"

#include "xwa/config/game_config.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/frontend/frontend_state.h"
#include "xwa/net/net.h"
#include "xwa/net/net_packets.h"
#include "xwa/net/net_reliable.h"
#include "xwa/util/string.h"
#include "xwa/util/time.h"
#ifdef XWA_MODERN
#include "xwa_runtime/net/flight_network.h"
#include "xwa_runtime/net/network_packets.h"
#include "xwa_runtime/net/network_session.h"
#endif

#include <string.h>

// GLOBAL: XWA 0x9AFEE0
NetSessionState g_netSession;
// GLOBAL: XWA 0x718290
NetQueuedPacket g_netSessionRecvHistory[128];
// GLOBAL: XWA 0x728A90
NetQueuedPacket g_netSessionExportRecvQueue[256];
// GLOBAL: XWA 0x749A9C
int g_netSentHistoryWriteIndex;
// GLOBAL: XWA 0x749AA0
int g_netSentType2WriteIndex;
/* The last item is outside the 512-byte packet. NetSession_InitGameSession clears it and nothing reads it. */
// GLOBAL: XWA 0x694078
uint32_t g_netSessionScratchPacket[129];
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
	if (g_netSession.dplayInterface == NULL) {
		return 1;
	}

	packetType = payload[0];
	packetTypeByte = (uint8_t)(packetType & 0x7f);
	packetHeader = packetTypeByte;
	hasSizeTrailer = packetType < NET_PACKET_RESYNC_CHECKSUMS || packetType >= NET_PACKET_PROBE_REQUEST;

	if (packetType == NET_PACKET_REMOTE_INPUT && g_gameConfig.asyncFlag == 1) {
		packetHeader |= (g_netSession.groupSeqCounter & 0x7f) << 8;
		packetHeader |= 0x8080;
		++g_netSession.groupSeqCounter;
		if (g_netSession.groupSeqCounter > 127) {
			g_netSession.groupSeqCounter = 0;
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
			if (g_netSession.groupPendingPayload.pendingFlush) {
				*wirePayload = NET_PACKET_NOP;
				++wireSize;
				g_netSession.groupPendingPayload.pendingFlush = 0;
			} else {
				memcpy(wirePayload, g_netSession.groupPendingPayload.payload,
					   g_netSession.groupPendingPayload.payloadLength);
				wireSize += g_netSession.groupPendingPayload.payloadLength;
			}
		}
		g_netSession.groupPendingPayload.payload[0] = 1;
		memcpy(&g_netSession.groupPendingPayload.payload[1], payload + 1, payloadSize - 4);
		g_netSession.groupPendingPayload.payloadLength = payloadSize - 3;
	} else if (directPlayId == 0) {
		packetHeader |= (g_netSession.broadcastSeqCounter & 0x7f) << 8;
		++g_netSession.broadcastSeqCounter;
		if (g_netSession.broadcastSeqCounter > 127) {
			g_netSession.broadcastSeqCounter = 0;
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
			if (g_netSession.broadcastPendingPayload.pendingFlush) {
				*wirePayload = NET_PACKET_NOP;
				++wireSize;
				g_netSession.broadcastPendingPayload.pendingFlush = 0;
			} else {
				memcpy(wirePayload, g_netSession.broadcastPendingPayload.payload,
					   g_netSession.broadcastPendingPayload.payloadLength);
				wireSize += g_netSession.broadcastPendingPayload.payloadLength;
			}
		}
		g_netSession.broadcastPendingPayload.payload[0] = packetTypeByte;
		memcpy(&g_netSession.broadcastPendingPayload.payload[1], payload + 1, payloadSize - 4);
		g_netSession.broadcastPendingPayload.payloadLength = payloadSize - 3;
	} else if (directPlayId == g_netSession.groupDplayId) {
		packetHeader |= (g_netSession.groupSeqCounter & 0x7f) << 8;
		packetHeader |= 0x8080;
		++g_netSession.groupSeqCounter;
		if (g_netSession.groupSeqCounter > 127) {
			g_netSession.groupSeqCounter = 0;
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
			if (g_netSession.groupPendingPayload.pendingFlush) {
				*wirePayload = NET_PACKET_NOP;
				++wireSize;
				g_netSession.groupPendingPayload.pendingFlush = 0;
			} else {
				memcpy(wirePayload, g_netSession.groupPendingPayload.payload,
					   g_netSession.groupPendingPayload.payloadLength);
				wireSize += g_netSession.groupPendingPayload.payloadLength;
			}
		}
		g_netSession.groupPendingPayload.payload[0] = packetTypeByte;
		memcpy(&g_netSession.groupPendingPayload.payload[1], payload + 1, payloadSize - 4);
		g_netSession.groupPendingPayload.payloadLength = payloadSize - 3;
	} else {
		unsigned int peerSlot;

		peerSlot = NetReliable_FindOrCreatePeerSlot(directPlayId);
		if (peerSlot < g_netSession.reliablePeerSlotCount && peerSlot < 40) {
			packetHeader |= (g_netSession.reliablePeerSlots[peerSlot].sendSeq & 0x7f) << 8;
			++g_netSession.reliablePeerSlots[peerSlot].sendSeq;
			if (g_netSession.reliablePeerSlots[peerSlot].sendSeq > 127) {
				g_netSession.reliablePeerSlots[peerSlot].sendSeq = 0;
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
				memcpy(wirePayload, &g_netSession.reliablePeerSlots[peerSlot].lastPiggybackType,
					   g_netSession.reliablePeerSlots[peerSlot].piggybackLength);
				wireSize += g_netSession.reliablePeerSlots[peerSlot].piggybackLength;
			}
			g_netSession.reliablePeerSlots[peerSlot].lastPiggybackType = packetTypeByte;
			memcpy(g_netSession.reliablePeerSlots[peerSlot].piggybackPayload, payload + 1, payloadSize - 4);
			g_netSession.reliablePeerSlots[peerSlot].piggybackLength = payloadSize - 3;
		}
	}

	if ((packetType != NET_PACKET_REMOTE_INPUT || g_gameConfig.asyncFlag != 1) &&
		directPlayId != g_netSession.localPlayerInfo.directPlayId) {
		if (packetType == NET_PACKET_WORLD_MESSAGE) {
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
		} else if (directPlayId == g_netSession.groupDplayId) {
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

	if (directPlayId == g_netSession.localPlayerInfo.directPlayId || directPlayId == 0 ||
		g_netSession.dplayInterface == NULL || directPlayId == g_netSession.groupDplayId) {
		if (g_netRecvQueueCount >= 1024) {
			NetReliable_CompactLocalReceiveQueue();
		}
		if (g_netRecvQueueCount < 1024) {
			unsigned int peerSlot;

			memcpy(g_netSessionRecvQueue[g_netRecvQueueWriteIndex].payload, payload, payloadSize);
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].directPlayId =
				g_netSession.localPlayerInfo.directPlayId;
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].payloadSize = payloadSize;
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].aux = 0;
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].meta0 = 0;
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].queuedFlag = 0;
			peerSlot = NetReliable_FindOrCreatePeerSlot(g_netSession.localPlayerInfo.directPlayId);
			/* Three of the tests of peerSlot below are always true in the original. */
			if (packetType == NET_PACKET_REMOTE_INPUT && g_gameConfig.asyncFlag == 1) {
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 2;
#ifdef XWA_MODERN
				if (peerSlot < g_netSession.reliablePeerSlotCount && peerSlot < 40) {
#else
				if ((peerSlot < g_netSession.reliablePeerSlotCount) < 40) {
#endif
					g_netSession.reliablePeerSlots[peerSlot].recvSeqChannelB = (packetHeader & 0x7f00) >> 8;
				}
			} else if (directPlayId == 0) {
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 0;
				if (peerSlot < g_netSession.reliablePeerSlotCount && peerSlot < 40) {
					g_netSession.reliablePeerSlots[peerSlot].recvSeqChannelA = (packetHeader & 0x7f00) >> 8;
				}
			} else if (directPlayId == g_netSession.groupDplayId) {
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 2;
#ifdef XWA_MODERN
				if (peerSlot < g_netSession.reliablePeerSlotCount && peerSlot < 40) {
#else
				if ((peerSlot < g_netSession.reliablePeerSlotCount) < 40) {
#endif
					g_netSession.reliablePeerSlots[peerSlot].recvSeqChannelB = (packetHeader & 0x7f00) >> 8;
				}
			} else {
				g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 1;
#ifdef XWA_MODERN
				if (peerSlot < g_netSession.reliablePeerSlotCount && peerSlot < 40) {
#else
				if ((peerSlot < g_netSession.reliablePeerSlotCount) < 40) {
#endif
					g_netSession.reliablePeerSlots[peerSlot].recvSeqDefault = (packetHeader & 0x7f00) >> 8;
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

	if (g_netSession.dplayInterface == NULL) {
		return 1;
	}
	if (directPlayId != g_netSession.localPlayerInfo.directPlayId) {
		sendResult = g_netSession.dplayInterface->lpVtbl->Send(g_netSession.dplayInterface,
															   g_netSession.localPlayerInfo.directPlayId,
															   directPlayId, 0, &wirePacket, wireSize);
	}
	return sendResult == 0;
}

// FUNCTION: XWA 0x49C0B0
int NetSession_BroadcastPacketToPlayers(const uint32_t* payload, int payloadSize) {
	int result;
	int playerIdx;

	result = g_netSession.playerCount;
	playerIdx = 0;
	while (playerIdx < result) {
		result = g_netSession.players[playerIdx].directPlayId;
		if (result != 0 && g_netSession.players[playerIdx].activeFlag != 0) {
			NetSession_SendPacket(g_netSession.players[playerIdx].directPlayId, payload, payloadSize);
		}
		result = g_netSession.playerCount;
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
extern __inline int* NetSession_WaitForGamePacket(int* outDpid, int* outAux, int timeoutSeconds) {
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

	if (g_netSession.dplayInterface != NULL) {
		int32_t fromId;
		int32_t toId;
		uint32_t wireSize;
		uint32_t response[2];
		NetSessionWirePacket wire;

		g_netSession.unusedReceivePollFlag = 0;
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
			if (g_netSession.dplayInterface->lpVtbl->Receive(g_netSession.dplayInterface, (DPID*)&fromId,
															 (DPID*)&toId, DPRECEIVE_ALL, &wire,
															 &wireSize) != 0) {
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
			if (toId != g_netSession.localPlayerInfo.directPlayId) {
				continue;
			}

			packetType = wire.header & 0x7f;
			isChannelB = (wire.header & 0x80) != 0;
			isChannelA = (wire.header & 0x8000) == 0;
			sequence = (wire.header >> 8) & 0x7f;
			payload = (uint8_t*)&wire.payloadSize;
			if (packetType < NET_PACKET_RESYNC_CHECKSUMS || packetType >= NET_PACKET_PROBE_REQUEST) {
				hasSizeTrailer = 1;
				payloadSize = wire.payloadSize;
				payload = wire.payload;
			} else {
				hasSizeTrailer = 0;
			}

			if (packetType == NET_PACKET_PING) {
				response[0] = NET_PACKET_PONG;
				NetSession_SendPacket(fromId, response, 4);
				continue;
			}
			if (packetType == NET_PACKET_KEEPALIVE_ACK) {
				continue;
			}

			if (packetType == NET_PACKET_WORLD_NACK) {
				int worldTick;
				int resendSequence;
				int historyIndex;
				unsigned int searched;

				memcpy(&worldTick, payload, sizeof(worldTick));
				memcpy(&resendSequence, payload + 4, sizeof(resendSequence));
				peerSlot = NetReliable_FindOrCreatePeerSlot(fromId);
				if (peerSlot < g_netSession.reliablePeerSlotCount && peerSlot < 40) {
					++g_netSession.reliablePeerSlots[peerSlot].packetDropCount;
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
					response[0] = NET_PACKET_NOP;
					NetSession_SendSequencedGamePacket(fromId, 0, (uint8_t)resendSequence, response, 4);
				}
				continue;
			}

			if (packetType == NET_PACKET_NACK) {
				int resendSequence;
				int resendClass;
				int historyIndex;
				unsigned int searched;

				memcpy(&resendSequence, payload, sizeof(resendSequence));
				memcpy(&resendClass, payload + 4, sizeof(resendClass));
				peerSlot = NetReliable_FindOrCreatePeerSlot(fromId);
				if (peerSlot < g_netSession.reliablePeerSlotCount && peerSlot < 40) {
					++g_netSession.reliablePeerSlots[peerSlot].packetDropCount;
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
					response[0] = NET_PACKET_NOP;
					NetSession_SendSequencedGamePacket(fromId, (uint8_t)resendClass, (uint8_t)resendSequence,
													   response, 4);
				}
				continue;
			}

			if (packetType == NET_PACKET_KEEPALIVE) {
				int nextBroadcast;
				int nextGroup;
				int nextDirected;
				unsigned int historyIndex;
				unsigned int searched;

				memcpy(&nextBroadcast, payload, sizeof(nextBroadcast));
				memcpy(&nextGroup, payload + 4, sizeof(nextGroup));
				memcpy(&nextDirected, payload + 8, sizeof(nextDirected));
				if (nextBroadcast == g_netSession.broadcastSeqCounter) {
					nextBroadcast = 128;
				}
				if (nextGroup == g_netSession.groupSeqCounter) {
					nextGroup = 128;
				}
				peerSlot = NetReliable_FindOrCreatePeerSlot(fromId);
				if (peerSlot >= g_netSession.reliablePeerSlotCount ||
					g_netSession.reliablePeerSlots[peerSlot].sendSeq == nextDirected) {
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
					if (peerSlot < g_netSession.reliablePeerSlotCount && peerSlot < 40) {
						unsigned int nextSequence;

						nextSequence = g_netSession.reliablePeerSlots[peerSlot].recvSeqChannelA + 1;
						if (nextSequence > 127) {
							nextSequence = 0;
						}
						if (sequence == (int)nextSequence) {
							g_netSession.reliablePeerSlots[peerSlot].recvSeqChannelA = nextSequence;
						}
					}
				} else if (isChannelB) {
					g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 2;
					if (peerSlot < g_netSession.reliablePeerSlotCount && peerSlot < 40) {
						unsigned int nextSequence;

						nextSequence = g_netSession.reliablePeerSlots[peerSlot].recvSeqChannelB + 1;
						if (nextSequence > 127) {
							nextSequence = 0;
						}
						if (sequence == (int)nextSequence) {
							g_netSession.reliablePeerSlots[peerSlot].recvSeqChannelB = nextSequence;
						}
					}
				} else {
					g_netSessionRecvQueue[g_netRecvQueueWriteIndex].packetClass = 1;
					if (peerSlot < g_netSession.reliablePeerSlotCount && peerSlot < 40) {
						unsigned int nextSequence;

						nextSequence = g_netSession.reliablePeerSlots[peerSlot].recvSeqDefault + 1;
						if (nextSequence > 127) {
							nextSequence = 0;
						}
						if (sequence == (int)nextSequence) {
							g_netSession.reliablePeerSlots[peerSlot].recvSeqDefault = nextSequence;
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
				if (peerSlot < g_netSession.reliablePeerSlotCount && peerSlot < 40 && !isChannelB) {
					++g_netSession.reliablePeerSlots[peerSlot].packetDropCount;
				}
				payload += payloadSize;
				previousType = *payload++;
				if (previousType != NET_PACKET_NOP) {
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
	playerCount = g_netSession.playerCount;
	for (playerIdx = 0; playerIdx < playerCount; ++playerIdx) {
		uint32_t now;

		now = timeGetTime();
		if (g_netSession.players[playerIdx].directPlayId != g_netSession.localPlayerInfo.directPlayId) {
			peerSlot = NetReliable_FindOrCreatePeerSlot(g_netSession.players[playerIdx].directPlayId);
			if (peerSlot < g_netSession.reliablePeerSlotCount && peerSlot < 8 &&
				now - g_netSession.reliablePeerSlots[peerSlot].lastActivityMs > 3000) {
				unsigned int nextSequence;

				g_netSession.reliablePeerSlots[peerSlot].lastActivityMs = now;
				g_netSessionScratchPacket[0] = NET_PACKET_KEEPALIVE;
				nextSequence = g_netSession.reliablePeerSlots[peerSlot].recvSeqChannelA + 1;
				if (nextSequence > 127) {
					nextSequence = 0;
				}
				g_netSessionScratchPacket[1] = nextSequence;
				nextSequence = g_netSession.reliablePeerSlots[peerSlot].recvSeqChannelB + 1;
				if (nextSequence > 127) {
					nextSequence = 0;
				}
				g_netSessionScratchPacket[2] = nextSequence;
				nextSequence = g_netSession.reliablePeerSlots[peerSlot].recvSeqDefault + 1;
				if (nextSequence > 127) {
					nextSequence = 0;
				}
				g_netSessionScratchPacket[3] = nextSequence;
				g_netSessionScratchPacket[4] = timeGetTime();
				NetSession_SendCompactGamePacket(g_netSession.reliablePeerSlots[peerSlot].directPlayId,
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
		for (slot = 0; slot < (int)g_netSession.reliablePeerSlotCount; ++slot) {
			lastSequences[slot][0] = (uint8_t)g_netSession.reliablePeerSlots[slot].prevRecvSeqChannelA;
			lastSequences[slot][1] = (uint8_t)g_netSession.reliablePeerSlots[slot].prevRecvSeqDefault;
			lastSequences[slot][2] = (uint8_t)g_netSession.reliablePeerSlots[slot].prevRecvSeqChannelB;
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

			previousSlotCount = g_netSession.reliablePeerSlotCount;
			if (g_netSessionRecvQueue[queueIndex].directPlayId == 0) {
				if ((int)queueIndex == g_netRecvQueueReadIndex) {
					memcpy(&g_netSession.receiveScratchPacket, &g_netSessionRecvQueue[queueIndex],
						   sizeof(g_netSession.receiveScratchPacket));
					*outSenderDirectPlayId = g_netSessionRecvQueue[queueIndex].directPlayId;
					*outPayloadSize = g_netSessionRecvQueue[queueIndex].payloadSize;
					--g_netRecvQueueCount;
					++g_netRecvQueueReadIndex;
					if (g_netRecvQueueReadIndex >= 1024) {
						g_netRecvQueueReadIndex = 0;
					}
					return (int*)g_netSession.receiveScratchPacket.payload;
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
			if (previousSlotCount != g_netSession.reliablePeerSlotCount && peerSlot < 40) {
				lastSequences[peerSlot][0] = 127;
				lastSequences[peerSlot][1] = 127;
				lastSequences[peerSlot][2] = 127;
			}
			if (peerSlot < g_netSession.reliablePeerSlotCount) {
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
					expectedSequence = g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqChannelA + 1;
					if (expectedSequence > 127) {
						expectedSequence = 0;
					}
					nextSequence = lastSequences[peerSlot][0] + 1;
					if (nextSequence > 127) {
						nextSequence = 0;
					}
				} else if (isChannelB) {
					expectedSequence = g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqChannelB + 1;
					if (expectedSequence > 127) {
						expectedSequence = 0;
					}
					nextSequence = lastSequences[peerSlot][2] + 1;
					if (nextSequence > 127) {
						nextSequence = 0;
					}
				} else {
					expectedSequence = g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqDefault + 1;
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
			if (peerSlot >= g_netSession.reliablePeerSlotCount ||
				(delta >= -28 && (delta < 0 || delta >= 100))) {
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
				g_netSession.reliablePeerSlots[peerSlot].lastActivityMs = timeGetTime();
				if (isChannelA) {
					g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqChannelA = sequence;
				} else if (isChannelB) {
					g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqChannelB = sequence;
				} else {
					g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqDefault = sequence;
				}
				g_netLastDeliveredRecvSequence = sequence;
				if (packetType != NET_PACKET_REMOTE_INPUT || g_gameConfig.asyncFlag != 1) {
					++g_netSession.reliablePeerSlots[peerSlot].packetCount;
				}
				memcpy(&g_netSession.receiveScratchPacket, &g_netSessionRecvQueue[queueIndex],
					   sizeof(g_netSession.receiveScratchPacket));
				NetReliable_RemoveQueuedPacket(queueIndex);
				*outSenderDirectPlayId = g_netSession.receiveScratchPacket.directPlayId;
				*outPayloadSize = g_netSession.receiveScratchPacket.payloadSize;
				return (int*)g_netSession.receiveScratchPacket.payload;
			}

			if (packetType == NET_PACKET_REMOTE_INPUT && g_gameConfig.asyncFlag == 1) {
				g_netSession.reliablePeerSlots[peerSlot].lastActivityMs = timeGetTime();
				if (isChannelA) {
					g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqChannelA = sequence;
				} else if (isChannelB) {
					g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqChannelB = sequence;
				} else {
					g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqDefault = sequence;
				}
				g_netLastDeliveredRecvSequence = sequence;
				memcpy(&g_netSession.receiveScratchPacket, &g_netSessionRecvQueue[queueIndex],
					   sizeof(g_netSession.receiveScratchPacket));
				NetReliable_RemoveQueuedPacket(queueIndex);
				*outSenderDirectPlayId = g_netSession.receiveScratchPacket.directPlayId;
				*outPayloadSize = g_netSession.receiveScratchPacket.payloadSize;
				return (int*)g_netSession.receiveScratchPacket.payload;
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
							g_netSession.reliablePeerSlots[peerSlot].lastActivityMs = timeGetTime();
							memcpy(&g_netSession.receiveScratchPacket, &g_netSessionRecvQueue[foundIndex],
								   sizeof(g_netSession.receiveScratchPacket));
							NetReliable_RemoveQueuedPacket(foundIndex);
							if (isChannelA) {
								g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqChannelA =
									expectedSequence;
							} else if (isChannelB) {
								g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqChannelB =
									expectedSequence;
							} else {
								g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqDefault =
									expectedSequence;
							}
							g_netLastDeliveredRecvSequence = expectedSequence;
							++g_netSession.reliablePeerSlots[peerSlot].packetCount;
							*outSenderDirectPlayId = g_netSession.receiveScratchPacket.directPlayId;
							*outPayloadSize = g_netSession.receiveScratchPacket.payloadSize;
							if (missingCount <= 1) {
								g_netSessionRecvQueue[queueIndex].meta0 = 0;
								g_netSessionRecvQueue[queueIndex].aux = 0;
							}
							return (int*)g_netSession.receiveScratchPacket.payload;
						}
						--missingCount;
					} else {
						++missingCounts[peerSlot];
						if (g_netSessionRecvQueue[queueIndex].meta0 == 0) {
							channel = isChannelA ? 0 : (isChannelB ? 2 : 1);
#ifdef XWA_MODERN
							/* The original asks for a world message by its time. In the port, a
							   message can have several parts with the same time, so it asks by the
							   sequence number, as for the other packets. */
							(void)tickOffset;
#else
							if (packetType == NET_PACKET_WORLD_MESSAGE) {
								request[0] = NET_PACKET_WORLD_NACK;
								request[1] =
									(*(int*)&g_netSessionRecvQueue[queueIndex].payload[4] & 0x7fffffff) -
									tickOffset;
								request[2] = missingSequence;
								NetSession_SendCompactGamePacket(
									g_netSessionRecvQueue[queueIndex].directPlayId, request, 12, 1);
							} else
#endif
							{
								request[0] = NET_PACKET_NACK;
								request[1] = missingSequence;
								request[2] = channel;
								NetSession_SendCompactGamePacket(
									g_netSessionRecvQueue[queueIndex].directPlayId, request, 12, 1);
							}
							++g_netSession.reliablePeerSlots[peerSlot].packetRetryCount;
							requestSent = 1;
						} else {
							uint32_t now;
							unsigned int resendTimeout;
							unsigned int maxRequests;

							now = timeGetTime();
							if (g_netSession.reliableUseFixedResendTimeouts) {
								resendTimeout = packetType == NET_PACKET_WORLD_MESSAGE ? 40000 : 3000;
								maxRequests = 0;
							} else {
								maxRequests = packetType == NET_PACKET_WORLD_MESSAGE ? 5 : 3;
								resendTimeout = (1 << g_netSessionRecvQueue[queueIndex].meta0) * 1000;
							}
							if (now - g_netSessionRecvQueue[queueIndex].aux > resendTimeout) {
								if (g_netSessionRecvQueue[queueIndex].meta0 > maxRequests) {
									/* Stop waiting for the missing packets and deliver the next one we have.
									 */
#ifdef XWA_MODERN
									XwaNetworkPackets_LogLoss(XWA_NETWORK_LOSS_SKIPPED,
															  g_netSessionRecvQueue[queueIndex].directPlayId);
#endif
									g_netSession.reliablePeerSlots[peerSlot].lastActivityMs = timeGetTime();
									missingSequence = firstMissing;
									while (1) {
										foundIndex = NetReliable_FindQueuedRecvPacket(
											queueIndex, missingSequence, isChannelA, isChannelB, peerSlot);
										if (foundIndex >= 0 && foundIndex <= 1024) {
											break;
										}
										if (missingSequence == sequence) {
											if (isChannelA) {
												g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqChannelA =
													sequence;
											} else if (isChannelB) {
												g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqChannelB =
													sequence;
											} else {
												g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqDefault =
													sequence;
											}
											g_netLastDeliveredRecvSequence = sequence;
											++g_netSession.reliablePeerSlots[peerSlot].packetCount;
											memcpy(&g_netSession.receiveScratchPacket,
												   &g_netSessionRecvQueue[queueIndex],
												   sizeof(g_netSession.receiveScratchPacket));
											NetReliable_RemoveQueuedPacket(queueIndex);
											*outSenderDirectPlayId =
												g_netSession.receiveScratchPacket.directPlayId;
											*outPayloadSize = g_netSession.receiveScratchPacket.payloadSize;
											return (int*)g_netSession.receiveScratchPacket.payload;
										}
										++missingSequence;
										if (missingSequence > 127) {
											missingSequence = 0;
										}
									}
									memcpy(&g_netSession.receiveScratchPacket,
										   &g_netSessionRecvQueue[foundIndex],
										   sizeof(g_netSession.receiveScratchPacket));
									NetReliable_RemoveQueuedPacket(foundIndex);
									if (isChannelA) {
										g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqChannelA =
											missingSequence;
									} else if (isChannelB) {
										g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqChannelB =
											missingSequence;
									} else {
										g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqDefault =
											missingSequence;
									}
									g_netLastDeliveredRecvSequence = missingSequence;
									++g_netSession.reliablePeerSlots[peerSlot].packetCount;
									*outSenderDirectPlayId = g_netSession.receiveScratchPacket.directPlayId;
									*outPayloadSize = g_netSession.receiveScratchPacket.payloadSize;
									return (int*)g_netSession.receiveScratchPacket.payload;
								}
								channel = isChannelA ? 0 : (isChannelB ? 2 : 1);
#ifdef XWA_MODERN
								XwaNetworkPackets_LogLoss(XWA_NETWORK_LOSS_OVERDUE,
														  g_netSessionRecvQueue[queueIndex].directPlayId);
#else
								if (packetType == NET_PACKET_WORLD_MESSAGE) {
									request[0] = NET_PACKET_WORLD_NACK;
									request[1] =
										(*(int*)&g_netSessionRecvQueue[queueIndex].payload[4] & 0x7fffffff) -
										tickOffset;
									request[2] = missingSequence;
									NetSession_SendCompactGamePacket(
										g_netSessionRecvQueue[queueIndex].directPlayId, request, 12, 1);
								} else
#endif
								{
									request[0] = NET_PACKET_NACK;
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
			if (peerSlot < g_netSession.reliablePeerSlotCount && peerSlot < 40) {
				if (isChannelA) {
					expectedSequence = g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqChannelA + 1;
					if (expectedSequence > 127) {
						expectedSequence = 0;
					}
				} else if (isChannelB) {
					expectedSequence = g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqChannelB + 1;
					if (expectedSequence > 127) {
						expectedSequence = 0;
					}
				} else {
					expectedSequence = g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqDefault + 1;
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
			if (peerSlot >= g_netSession.reliablePeerSlotCount ||
				(delta >= -27 && (delta < 0 || delta >= 100))) {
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
					g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqChannelA = sequence;
				} else if (isChannelB) {
					g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqChannelB = sequence;
				} else {
					g_netSession.reliablePeerSlots[peerSlot].prevRecvSeqDefault = sequence;
				}
				g_netLastDeliveredRecvSequence = sequence;
				++g_netSession.reliablePeerSlots[peerSlot].packetCount;
				memcpy(&g_netSession.receiveScratchPacket, &g_netSessionRecvQueue[queueIndex],
					   sizeof(g_netSession.receiveScratchPacket));
				NetReliable_RemoveQueuedPacket(queueIndex);
				*outSenderDirectPlayId = g_netSession.receiveScratchPacket.directPlayId;
				*outPayloadSize = g_netSession.receiveScratchPacket.payloadSize;
				return (int*)g_netSession.receiveScratchPacket.payload;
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
	if (g_netSession.dplayInterface == NULL) {
		return 1;
	}

	packetType = packet[0];
	packetHeader = (uint8_t)(packetType & 0x7f);
	hasSizeTrailer = packetType < NET_PACKET_RESYNC_CHECKSUMS || packetType >= NET_PACKET_PROBE_REQUEST;
	if ((packetType == NET_PACKET_REMOTE_INPUT && g_gameConfig.asyncFlag == 1) ||
		(destDplayId != 0 && destDplayId == g_netSession.groupDplayId)) {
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
		*wirePayload = NET_PACKET_NOP;
		++wireSize;
	}

	if (destDplayId != g_netSession.localPlayerInfo.directPlayId) {
		sendResult = g_netSession.dplayInterface->lpVtbl->Send(g_netSession.dplayInterface,
															   g_netSession.localPlayerInfo.directPlayId,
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
	if (g_netSession.dplayInterface == NULL) {
		return 1;
	}

	packetType = packet[0];
	packetHeader = (uint8_t)(packetType & 0x7f);
	hasSizeTrailer = packetType < NET_PACKET_RESYNC_CHECKSUMS || packetType >= NET_PACKET_PROBE_REQUEST;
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
		*wirePayload = NET_PACKET_NOP;
		++wireSize;
	}

	if (destDplayId != g_netSession.localPlayerInfo.directPlayId) {
		sendResult = g_netSession.dplayInterface->lpVtbl->Send(g_netSession.dplayInterface,
															   g_netSession.localPlayerInfo.directPlayId,
															   destDplayId, 0, &wirePacket, wireSize);
	} else {
		if (g_netRecvQueueCount >= 1024) {
			NetReliable_CompactLocalReceiveQueue();
		}
		if (g_netRecvQueueCount < 1024) {
			memcpy(g_netSessionRecvQueue[g_netRecvQueueWriteIndex].payload, packet, packetSize);
			g_netSessionRecvQueue[g_netRecvQueueWriteIndex].directPlayId =
				g_netSession.localPlayerInfo.directPlayId;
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

// FUNCTION: XWA 0x49C960
int NetSession_GetLocalPlayerId(void) { return g_netSession.localPlayerId; }

// FUNCTION: XWA 0x49E3C0
int NetSession_GetHostDplayId(void) { return g_netSession.hostDplayId; }

// FUNCTION: XWA 0x49E3D0
int NetSession_GetLocalDplayId(void) { return g_netSession.localPlayerInfo.directPlayId; }

// FUNCTION: XWA 0x49E5F0
int NetSession_StubReturnTrue(void) { return 1; }

// FUNCTION: XWA 0x49E600
int NetSession_ExitStub(int packetType) {
	(void)packetType;
	return 0;
}

// FUNCTION: XWA 0x49C950
int NetSession_GetPlayerCount(void) {
	if (g_netSession.playerCount == 0) {
		return 1;
	}

	return g_netSession.playerCount;
}

// FUNCTION: XWA 0x49E3E0
char* NetSession_GetPlayerName(int playerSlot) {
	int playerCount;
	int rosterIdx;

	playerCount = g_netSession.playerCount;
	if (playerCount == 1) {
		return g_netSession.localPlayerInfo.playerName;
	}

	rosterIdx = 0;
	while (rosterIdx < playerCount) {
		int directPlayId;
		int slot;

		directPlayId = g_netSession.players[rosterIdx].directPlayId;
		slot = 0;
		while (slot < 8 && directPlayId != g_netSession.players[slot].directPlayId) {
			++slot;
		}

		if (slot == playerSlot) {
			return g_netSession.players[rosterIdx].playerName;
		}

		++rosterIdx;
	}

	return g_emptyString;
}

// FUNCTION: XWA 0x49E450
int NetSession_BroadcastPlayerRoster(int toPlayerId) {
	int senderDpid;
	int outAux;
	int* packet;
	int playerIndex;

	g_netSessionScratchPacket[0] = NET_PACKET_ROSTER_COUNT;
	g_netSessionScratchPacket[1] = g_netSession.playerCount;
	NetSession_SendPacket(toPlayerId, g_netSessionScratchPacket, 8);
	if (toPlayerId == 0) {
		do {
			packet = NetSession_WaitForGamePacket(&senderDpid, &outAux, 60);
			if (packet == NULL) {
				return 0;
			}
		} while (*packet != NET_PACKET_ROSTER_COUNT);
	}

	for (playerIndex = 0; playerIndex < g_netSession.playerCount; ++playerIndex) {
		g_netSessionScratchPacket[0] = NET_PACKET_ROSTER_ENTRY;
		g_netSessionScratchPacket[1] = playerIndex;
		memcpy(&g_netSessionScratchPacket[2], &g_netSession.players[playerIndex], sizeof(SessionPlayerInfo));
		NetSession_SendPacket(toPlayerId, g_netSessionScratchPacket, 8 + sizeof(SessionPlayerInfo));
		if (toPlayerId == 0) {
			do {
				packet = NetSession_WaitForGamePacket(&senderDpid, &outAux, 60);
				if (packet == NULL) {
					return 0;
				}
			} while (*packet != NET_PACKET_ROSTER_ENTRY);
		}
	}
	return 1;
}

// FUNCTION: XWA 0x49E5B0
extern __inline int NetSession_AddPlayerToGroup(const SessionPlayerInfo* playerInfo) {
	return g_netSession.dplayInterface->lpVtbl->AddPlayerToGroup(
		g_netSession.dplayInterface, g_netSession.groupDplayId, playerInfo->directPlayId);
}

// FUNCTION: XWA 0x49C930
SessionPlayerInfo* NetSession_GetPlayerRoster(int* outCount) {
	*outCount = g_netSession.playerCount;
	return g_netSession.players;
}

// FUNCTION: XWA 0x49E3A0
int NetSession_FindPlayerSlotByDpid(int dpid) {
	int slot;

	for (slot = 0; slot < 8; ++slot) {
		if (dpid == g_netSession.players[slot].directPlayId) {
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
		if (g_netSession.players[slot].activeFlag == 1) {
			++count;
		}
	}
	return count;
}

// FUNCTION: XWA 0x49BA80
int AERON_DXAPI NetSession_EnumPlayersCallback(DPID dplayId, uint32_t playerType, const DPNAME* name,
											   uint32_t flags, void* context) {
	(void)flags;
	(void)context;

	if (playerType != 0) {
		if (g_netSession.playerCount >= 8) {
			return 0;
		}
		if (PilotData_HasNetworkPlayerDpid(dplayId)) {
			strncpy(g_netSession.players[g_netSession.playerCount].sessionName, name->lpszLongNameA, 16);
			strncpy(g_netSession.players[g_netSession.playerCount].playerName, name->lpszShortNameA, 16);
			g_netSession.players[g_netSession.playerCount].sessionName[15] = '\0';
			g_netSession.players[g_netSession.playerCount].playerName[15] = '\0';
			g_netSession.players[g_netSession.playerCount].directPlayId = dplayId;
			g_netSession.players[g_netSession.playerCount].activeFlag = 1;
			++g_netSession.playerCount;
		}
	}
	return 1;
}

// FUNCTION: XWA 0x49BB50
extern __inline void NetSession_HandleHandshakePacket(int packetOpcode, const int* packet) {
	int i;
	uint8_t* summary;

	switch (packetOpcode) {
		case 259:
			if (packet[1] == 1) {
				for (i = 0; i < g_netSession.playerCount; ++i) {
					if (g_netSession.players[i].directPlayId == packet[2]) {
#ifdef XWA_MODERN
						/* The names come from another computer and may be too long. */
						XwaNetworkSession_CopyPlayerNames((const NetPlayerNameMessage*)packet,
														  g_netSession.players[i].playerName, 13,
														  g_netSession.players[i].sessionName, 13);
						break;
#endif
						strcpy(g_netSession.players[i].playerName, (const char*)packet + 28);
						strcpy(g_netSession.players[i].sessionName,
							   (const char*)packet + 28 + strlen(g_netSession.players[i].playerName) + 1);
						g_netSession.players[i].playerName[12] = '\0';
						g_netSession.players[i].sessionName[12] = '\0';
						break;
					}
				}
			}
			break;

		case 5:
#ifdef XWA_MODERN
			if (packet[1] == DPPLAYERTYPE_PLAYER && packet[2] == g_netSession.hostDplayId) {
				XwaNetworkSession_HostLost();
			}
#endif
			if (g_netSession.localPlayerId == 0) {
				break;
			}
			if (g_netSessionFlightHandshakeActive) {
				if (packet[1] != 1) {
					break;
				}
				for (i = 0; i < g_netSession.playerCount; ++i) {
					if (g_netSession.players[i].directPlayId == packet[2]) {
						if (g_netSession.players[i].activeFlag) {
							g_netSessionScratchPacket[0] = NET_PACKET_STARTUP_READY;
							NetSession_SendPacket(g_netSession.localPlayerInfo.directPlayId,
												  g_netSessionScratchPacket, 4);
						}
						g_netSession.dplayInterface->lpVtbl->DeletePlayerFromGroup(
							g_netSession.dplayInterface, g_netSession.groupDplayId, packet[2]);
						g_netSession.players[i].activeFlag = 0;
						break;
					}
				}
				for (i = 0; i < (int)g_netSession.reliablePeerSlotCount; ++i) {
					if (g_netSession.reliablePeerSlots[i].directPlayId == packet[2]) {
						--g_netSession.reliablePeerSlotCount;
						memcpy(&g_netSession.reliablePeerSlots[i],
							   &g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount],
							   sizeof(g_netSession.reliablePeerSlots[i]));
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].directPlayId = 0;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount]
							.prevRecvSeqDefault = 127;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount]
							.prevRecvSeqChannelA = 127;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount]
							.prevRecvSeqChannelB = 127;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].recvSeqDefault =
							127;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].recvSeqChannelA =
							127;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].recvSeqChannelB =
							127;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].sendSeq = 0;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].lastPiggybackType =
							NET_PACKET_NOP;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].piggybackLength =
							1;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].lastActivityMs = 0;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].packetCount = 0;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].packetDropCount =
							0;
						break;
					}
				}
			} else {
				if (packet[1] != 1) {
					break;
				}
				g_netSession.playerCount = 0;
				NetSession_EnumeratePlayers();
				g_netSession.dplayInterface->lpVtbl->DeletePlayerFromGroup(
					g_netSession.dplayInterface, g_netSession.groupDplayId, packet[2]);
				for (i = 0; i < (int)g_netSession.reliablePeerSlotCount; ++i) {
					if (g_netSession.reliablePeerSlots[i].directPlayId == packet[2]) {
						--g_netSession.reliablePeerSlotCount;
						memcpy(&g_netSession.reliablePeerSlots[i],
							   &g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount],
							   sizeof(g_netSession.reliablePeerSlots[i]));
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].directPlayId = 0;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount]
							.prevRecvSeqDefault = 127;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount]
							.prevRecvSeqChannelA = 127;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount]
							.prevRecvSeqChannelB = 127;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].recvSeqDefault =
							127;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].recvSeqChannelA =
							127;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].recvSeqChannelB =
							127;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].sendSeq = 0;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].lastPiggybackType =
							NET_PACKET_NOP;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].piggybackLength =
							1;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].lastActivityMs = 0;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].packetCount = 0;
						g_netSession.reliablePeerSlots[g_netSession.reliablePeerSlotCount].packetDropCount =
							0;
						break;
					}
				}
			}
			break;

		case 3:
			if (g_netSession.localPlayerId == 0) {
				break;
			}
			if (g_netSessionFlightHandshakeActive) {
				if (packet[1] == 1 && packet[2] != g_netSession.localPlayerInfo.directPlayId) {
					g_netSessionScratchPacket[0] = NET_PACKET_SEQUENCE_STATUS;
					g_netSessionScratchPacket[1] = 0;
					g_netSessionScratchPacket[2] = g_netSession.reliablePeerSlotCount;
					g_netSessionScratchPacket[3] = timeGetTime();
					summary = (uint8_t*)&g_netSessionScratchPacket[4];
					for (i = 0; i < (int)g_netSession.reliablePeerSlotCount; ++i) {
						*(int32_t*)summary = g_netSession.reliablePeerSlots[i].directPlayId;
						summary += 4;
						*summary++ = (uint8_t)g_netSession.reliablePeerSlots[i].prevRecvSeqChannelA;
						*summary++ = (uint8_t)g_netSession.reliablePeerSlots[i].prevRecvSeqChannelB;
						*summary++ = (uint8_t)g_netSession.reliablePeerSlots[i].recvSeqChannelA;
						*summary++ = (uint8_t)g_netSession.reliablePeerSlots[i].recvSeqChannelB;
					}
					NetSession_SendPacket(packet[2], g_netSessionScratchPacket,
										  8 * g_netSession.reliablePeerSlotCount + 16);

					g_netSessionScratchPacket[0] = NET_PACKET_FLIGHT_SESSION_STATUS;
					g_netSessionScratchPacket[1] = Mission_GetElapsedClockSeconds();
					g_netSessionScratchPacket[2] = 0x302e32; /* "2.0" */
					g_netSessionScratchPacket[3] = 0;
					NetSession_SendPacket(packet[2], g_netSessionScratchPacket, 16);
				}
			} else if (packet[1] == 1) {
				if (packet[2] != g_netSession.localPlayerInfo.directPlayId) {
					g_netSessionScratchPacket[0] = NET_PACKET_SEQUENCE_STATUS;
					g_netSessionScratchPacket[1] = 0;
					g_netSessionScratchPacket[2] = g_netSession.reliablePeerSlotCount;
					g_netSessionScratchPacket[3] = timeGetTime();
					summary = (uint8_t*)&g_netSessionScratchPacket[4];
					for (i = 0; i < (int)g_netSession.reliablePeerSlotCount; ++i) {
						*(int32_t*)summary = g_netSession.reliablePeerSlots[i].directPlayId;
						summary += 4;
						*summary++ = (uint8_t)g_netSession.reliablePeerSlots[i].prevRecvSeqChannelA;
						*summary++ = (uint8_t)g_netSession.reliablePeerSlots[i].prevRecvSeqChannelB;
						*summary++ = (uint8_t)g_netSession.reliablePeerSlots[i].recvSeqChannelA;
						*summary++ = (uint8_t)g_netSession.reliablePeerSlots[i].recvSeqChannelB;
					}
					NetSession_SendPacket(packet[2], g_netSessionScratchPacket,
										  8 * g_netSession.reliablePeerSlotCount + 16);

					g_netSessionScratchPacket[0] = NET_PACKET_FLIGHT_SESSION_STATUS;
					g_netSessionScratchPacket[1] = 0;
					NetSession_SendPacket(packet[2], g_netSessionScratchPacket, 8);
				}

				g_netSession.playerCount = 0;
				NetSession_EnumeratePlayers();
				for (i = 0; i < g_netSession.playerCount; ++i) {
					if (g_netSession.players[i].directPlayId != g_netSession.localPlayerInfo.directPlayId) {
						NetSession_AddPlayerToGroup(&g_netSession.players[i]);
					}
				}
			}
			break;
	}
}

// FUNCTION: XWA 0x49AFC0
int NetSession_InitGameSession(const char* sessionName, const char* pilotName, int localId,
							   const char* mpGameName, NetworkTransportType networkType, int numHumanPlayers,
							   int inProgressLaunch) {
	char modemSessionName[32] = "Dial a New Number.";
	DPCAPS caps;
	int peerIndex;
#ifndef XWA_MODERN
	int senderDpid;
	int outAux;
	int* packet;
	int remainingPlayers;
	int receivedEntries;
#endif

	(void)mpGameName;
	(void)modemSessionName;

	memset(&g_netSession, 0, sizeof(g_netSession));
	g_netSession.networkType = networkType;
	g_netSessionFlightHandshakeActive = 1;
	g_netSessionScratchPacket[128] = 0;
	g_netSession.broadcastSeqCounter = 0;
	g_netSession.broadcastPendingPayload.pendingFlush = 1;
	g_netSession.broadcastPendingPayload.payload[0] = NET_PACKET_NOP;
	g_netSession.broadcastPendingPayload.payloadLength = 1;
	g_netSession.groupSeqCounter = 0;
	g_netSession.groupPendingPayload.pendingFlush = 1;
	g_netSession.groupPendingPayload.payload[0] = NET_PACKET_NOP;
	g_netSession.groupPendingPayload.payloadLength = 1;
	g_netSession.reliableUseFixedResendTimeouts = 0;
	for (peerIndex = 0; peerIndex < 40; ++peerIndex) {
		g_netSession.reliablePeerSlots[peerIndex].prevRecvSeqDefault = 127;
		g_netSession.reliablePeerSlots[peerIndex].prevRecvSeqChannelA = 127;
		g_netSession.reliablePeerSlots[peerIndex].prevRecvSeqChannelB = 127;
		g_netSession.reliablePeerSlots[peerIndex].recvSeqDefault = 127;
		g_netSession.reliablePeerSlots[peerIndex].recvSeqChannelA = 127;
		g_netSession.reliablePeerSlots[peerIndex].recvSeqChannelB = 127;
		g_netSession.reliablePeerSlots[peerIndex].sendSeq = 0;
		g_netSession.reliablePeerSlots[peerIndex].directPlayId = 0;
		g_netSession.reliablePeerSlots[peerIndex].lastPiggybackType = NET_PACKET_NOP;
		g_netSession.reliablePeerSlots[peerIndex].piggybackLength = 1;
		g_netSession.reliablePeerSlots[peerIndex].lastActivityMs = 0;
		g_netSession.reliablePeerSlots[peerIndex].packetCount = 0;
		g_netSession.reliablePeerSlots[peerIndex].packetDropCount = 0;
	}
	g_netSentType2WriteIndex = 0;
	memset(g_netSessionExportRecvQueue, 0, sizeof(g_netSessionExportRecvQueue));
	g_netRecvQueueCount = 0;
	g_netSession.reliablePeerSlotCount = 0;

	if (numHumanPlayers == 1 && localId == 1) {
		NetSession_ImportRuntimeState(
			&g_netSession.dplayInterface, &g_netSession.appGuid, &g_netSession.sessionInstanceGuid,
			&g_netSession.groupDplayId, &g_netSession.hostDplayId,
			(NetPlayerInfo*)&g_netSession.localPlayerInfo, g_netSessionRecvQueue, &g_netRecvQueueReadIndex,
			&g_netRecvQueueCount, &g_netRecvQueueWriteIndex, g_netSession.reliablePeerSlots,
			&g_netSession.reliablePeerSlotCount, &g_netSession.broadcastSeqCounter,
			g_netSession.broadcastPendingPayload.payload, &g_netSession.broadcastPendingPayload.payloadLength,
			&g_netSession.broadcastPendingPayload.pendingFlush, &g_netSession.groupSeqCounter,
			g_netSession.groupPendingPayload.payload, &g_netSession.groupPendingPayload.payloadLength,
			&g_netSession.groupPendingPayload.pendingFlush, g_netSessionRecvHistory,
			&g_netSentHistoryWriteIndex);

		if (g_netSession.dplayInterface == NULL) {
			g_netSession.localPlayerInfo.directPlayId = 1;
			g_netSession.localPlayerInfo.activeFlag = 1;
		} else {
			memset(&caps, 0, sizeof(caps));
			caps.dwSize = sizeof(caps);
			g_netSession.dplayInterface->lpVtbl->GetCaps(g_netSession.dplayInterface, &caps, 0);
		}
		strncpy(g_netSession.localPlayerInfo.sessionName, sessionName, 16);
		strncpy(g_netSession.localPlayerInfo.playerName, pilotName, 16);
		g_netSession.players[0] = g_netSession.localPlayerInfo;
		g_netSession.playerCount = 1;
		g_netSession.localPlayerId = localId;
		return 1;
	}

	NetSession_ImportRuntimeState(
		&g_netSession.dplayInterface, &g_netSession.appGuid, &g_netSession.sessionInstanceGuid,
		&g_netSession.groupDplayId, &g_netSession.hostDplayId, (NetPlayerInfo*)&g_netSession.localPlayerInfo,
		g_netSessionRecvQueue, &g_netRecvQueueReadIndex, &g_netRecvQueueCount, &g_netRecvQueueWriteIndex,
		g_netSession.reliablePeerSlots, &g_netSession.reliablePeerSlotCount,
		&g_netSession.broadcastSeqCounter, g_netSession.broadcastPendingPayload.payload,
		&g_netSession.broadcastPendingPayload.payloadLength,
		&g_netSession.broadcastPendingPayload.pendingFlush, &g_netSession.groupSeqCounter,
		g_netSession.groupPendingPayload.payload, &g_netSession.groupPendingPayload.payloadLength,
		&g_netSession.groupPendingPayload.pendingFlush, g_netSessionRecvHistory, &g_netSentHistoryWriteIndex);

	memset(&caps, 0, sizeof(caps));
	caps.dwSize = sizeof(caps);
	g_netSession.dplayInterface->lpVtbl->GetCaps(g_netSession.dplayInterface, &caps, 0);
	g_netSession.localPlayerId = localId;
	g_netSession.playerCount = 0;
	NetSession_EnumeratePlayers();
	g_netSessionFlightHandshakeActive = 1;
#ifndef XWA_MODERN
	remainingPlayers = numHumanPlayers;
#endif
	timeGetTime();
	g_netSessionScratchPacket[0] = NET_PACKET_STARTUP_READY;
	NetSession_SendPacket(g_netSession.hostDplayId, g_netSessionScratchPacket, 4);
	g_netSessionScratchPacket[0] = NET_PACKET_NOP;
	NetSession_SendPacket(g_netSession.hostDplayId, g_netSessionScratchPacket, 4);

#ifdef XWA_MODERN
	return XwaFlightNetwork_BeginSession(inProgressLaunch);
#else
	if (g_netSession.localPlayerId != 0 && numHumanPlayers != 0) {
		do {
			packet = NetSession_WaitForGamePacket(&senderDpid, &outAux, 60);
			if (packet == NULL) {
				g_netSession.dplayInterface = NULL;
				return 0;
			}
			if (*packet == NET_PACKET_STARTUP_READY) {
				--remainingPlayers;
			}
		} while (remainingPlayers != 0);
	}

	if (g_netSession.localPlayerId != 0) {
		if (numHumanPlayers > 1) {
			NetSession_BroadcastPlayerRoster(0);
			g_netSessionScratchPacket[0] = NET_PACKET_NOP;
			NetSession_SendPacket(0, g_netSessionScratchPacket, 4);
		}
	} else if (inProgressLaunch == 0) {
		do {
			packet = NetSession_WaitForGamePacket(&senderDpid, &outAux, 60);
			if (packet == NULL) {
				g_netSession.dplayInterface = NULL;
				return 0;
			}
		} while (*packet != NET_PACKET_ROSTER_COUNT);

		g_netSession.playerCount = packet[1];
		for (receivedEntries = 0; receivedEntries < g_netSession.playerCount; ++receivedEntries) {
			do {
				packet = NetSession_WaitForGamePacket(&senderDpid, &outAux, 60);
				if (packet == NULL) {
					return 0;
				}
			} while (*packet != NET_PACKET_ROSTER_ENTRY);
			memcpy(&g_netSession.players[packet[1]], &packet[2], sizeof(SessionPlayerInfo));
		}
	}
	return 1;
#endif
}

// FUNCTION: XWA 0x49B9D0
char NetSession_Shutdown(void) {
	NetSession_ExportRuntimeState(
		&g_netSession.dplayInterface, &g_netSession.appGuid, &g_netSession.sessionInstanceGuid,
		&g_netSession.groupDplayId, &g_netSession.hostDplayId,
		(const NetPlayerInfo*)&g_netSession.localPlayerInfo, g_netSessionRecvQueue, &g_netRecvQueueReadIndex,
		&g_netRecvQueueCount, &g_netRecvQueueWriteIndex, g_netSession.reliablePeerSlots,
		&g_netSession.reliablePeerSlotCount, &g_netSession.broadcastSeqCounter,
		g_netSession.broadcastPendingPayload.payload, &g_netSession.broadcastPendingPayload.payloadLength,
		&g_netSession.broadcastPendingPayload.pendingFlush, &g_netSession.groupSeqCounter,
		g_netSession.groupPendingPayload.payload, &g_netSession.groupPendingPayload.payloadLength,
		&g_netSession.groupPendingPayload.pendingFlush, g_netSessionRecvHistory, &g_netSentHistoryWriteIndex,
		g_netSessionExportRecvQueue, &g_netSentType2WriteIndex);
	g_netSession.dplayInterface = NULL;
	return 1;
}

// FUNCTION: XWA 0x49BA60
extern __inline int NetSession_EnumeratePlayers(void) {
	g_netSession.dplayInterface->lpVtbl->EnumPlayers(g_netSession.dplayInterface, NULL,
													 NetSession_EnumPlayersCallback, NULL, 0);
	return 1;
}
