// FLAGS: XWA /O2 /G6

#include "xwa/net/net.h"
#include "aeron/byte_order.h"

#include "xwa/assets/ui_string.h"
#include "xwa/audio/cd_audio.h"
#include "xwa/audio/music.h"
#include "xwa/frontend/frontend_dialog.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_draw.h"
#include "xwa/frontend/frontend_escape.h"
#include "xwa/frontend/frontend_resources.h"
#include "xwa/frontend/frontend_sound.h"
#include "xwa/frontend/frontend_state.h"
#include "xwa/frontend/frontend_string.h"
#include "xwa/net/frontend_net.h"
#include "xwa/net/net_packets.h"
#include "xwa/net/net_session.h"
#include "xwa/util/time.h"
#include "xwa/util/win32.h"
#include "xwa_runtime/compat/win32_api.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// GLOBAL: XWA 0x7829D8
int g_netActiveTransportType;
#ifndef XWA_MODERN
// GLOBAL: XWA 0x7829D0
static uint8_t g_netSavedEnableAutoDialValue[5];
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
	int wasBackBufferLocked;
	int fromId;
	int toId;
	uint32_t wireSize;
	uint32_t response[6];
	NetSessionWirePacket wire;

	wasBackBufferLocked = g_frontState.backBufferLocked;
	FrontendDisplay_UnlockBackBuffer();
	if (g_frontState.netDirectPlay != NULL) {
		Net_SendSequenceKeepalives();
		Net_UpdateKeepaliveSequences();
		while (1) {
			unsigned int packetType;
			unsigned int peerSlot;
			int sequence;
			int isChannelA;
			int isChannelB;
			int hasSizeTrailer;
			uint8_t* payload;
			unsigned int payloadSize;

			if (g_frontState.netRuntimeRecvQueueCount >= 1023) {
				if (wasBackBufferLocked) {
					g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
				}
				return 0;
			}

			wireSize = sizeof(wire);
			if (g_frontState.netDirectPlay->lpVtbl->Receive(g_frontState.netDirectPlay, (DPID*)&fromId,
															(DPID*)&toId, DPRECEIVE_ALL, &wire,
															&wireSize) != 0) {
				if (wasBackBufferLocked) {
					g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
				}
				return 0;
			}

			if (fromId == 0) {
				if (wireSize > 512) {
					wireSize = 512;
				}
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].directPlayId = 0;
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].payloadSize =
					wireSize;
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].queuedFlag = 0;
				memcpy(g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].payload,
					   &wire, wireSize);
				++g_frontState.netRuntimeRecvQueueWriteIndex;
				++g_frontState.netRuntimeRecvQueueCount;
				if (g_frontState.netRuntimeRecvQueueWriteIndex >= 1024) {
					g_frontState.netRuntimeRecvQueueWriteIndex = 0;
				}
				continue;
			}
			if (toId != g_frontState.netRuntimeLocalPlayer.playerId) {
				continue;
			}

			packetType = wire.header & 0x7f;
			isChannelB = (wire.header & 0x80) != 0;
			isChannelA = (wire.header & 0x8000) == 0;
			sequence = (wire.header >> 8) & 0x7f;
			payload = (uint8_t*)&wire.payloadSize;
			if (packetType < NET_PACKET_RESYNC_CHECKSUMS || packetType >= NET_PACKET_PROBE_REQUEST) {
				hasSizeTrailer = 1;
				payloadSize = NetSession_ExitStub(packetType);
				if (payloadSize == 0) {
					payloadSize = wire.payloadSize;
					payload = wire.payload;
				}
			} else {
				hasSizeTrailer = 0;
			}

			if (packetType == NET_PACKET_PING) {
				response[0] = NET_PACKET_PONG;
				Net_SendPacketAndFlush(fromId, response, 4);
				continue;
			}

			if (packetType == NET_PACKET_KEEPALIVE_ACK) {
				const int32_t* values;
				uint32_t sentTick;
				uint32_t now;
				uint32_t latencyMs;
				uint32_t averageMs;
				unsigned int statsIndex;

				values = (const int32_t*)payload;
				peerSlot = Net_AddSequence(fromId);
				g_frontState.netRuntimeReliablePeerSlots[peerSlot].lastKeepaliveMs = GetTickCount();
				sentTick = values[0];
				now = GetTickCount() - 40;
				if (now <= sentTick) {
					latencyMs = 1;
				} else {
					latencyMs = now - sentTick;
				}
				for (statsIndex = 0; statsIndex < 40; ++statsIndex) {
					if (g_netPlayerConnectionStats[statsIndex].playerId == fromId) {
						if (latencyMs < 750) {
							if (g_netPlayerConnectionStats[statsIndex].latencySampleCount > 0) {
								averageMs = g_netPlayerConnectionStats[statsIndex].latencyTotalMs /
											g_netPlayerConnectionStats[statsIndex].latencySampleCount;
								if (latencyMs > averageMs &&
									(latencyMs * 100 - averageMs * 100) / averageMs > 50) {
									g_netPlayerConnectionStats[statsIndex].packetCount = values[1];
									g_netPlayerConnectionStats[statsIndex].packetDropCount = values[2];
									g_netPlayerConnectionStats[statsIndex].packetRetryCount = values[3];
								} else {
									g_netPlayerConnectionStats[statsIndex].latencyTotalMs += latencyMs;
									g_netPlayerConnectionStats[statsIndex].packetCount = values[1];
									g_netPlayerConnectionStats[statsIndex].packetDropCount = values[2];
									g_netPlayerConnectionStats[statsIndex].packetRetryCount = values[3];
									++g_netPlayerConnectionStats[statsIndex].latencySampleCount;
								}
							}
						} else {
							g_netPlayerConnectionStats[statsIndex].packetCount = values[1];
							g_netPlayerConnectionStats[statsIndex].packetDropCount = values[2];
							g_netPlayerConnectionStats[statsIndex].packetRetryCount = values[3];
						}
						break;
					}
				}
				if (statsIndex >= 40) {
					for (statsIndex = 0; statsIndex < 40; ++statsIndex) {
						if (g_netPlayerConnectionStats[statsIndex].playerId == 0) {
							if (latencyMs > 750) {
								latencyMs = 750;
							}
							g_netPlayerConnectionStats[statsIndex].playerId = fromId;
							g_netPlayerConnectionStats[statsIndex].latencyTotalMs = latencyMs;
							g_netPlayerConnectionStats[statsIndex].packetCount = values[1];
							g_netPlayerConnectionStats[statsIndex].packetDropCount = values[2];
							g_netPlayerConnectionStats[statsIndex].packetRetryCount = values[3];
							g_netPlayerConnectionStats[statsIndex].latencySampleCount = 1;
							break;
						}
					}
				}
				continue;
			}

			if (packetType == NET_PACKET_WORLD_NACK) {
				int worldTick;
				int resendSequence;
				int historyIndex;
				unsigned int searched;

				if (g_frontState.netExportRecvQueuePtr != NULL) {
					memcpy(&worldTick, payload, sizeof(worldTick));
					memcpy(&resendSequence, payload + 4, sizeof(resendSequence));
					peerSlot = Net_AddSequence(fromId);
					if ((unsigned int)g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetCount > 20) {
						++g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetDropCount;
					}
					historyIndex = g_frontState.netExportRecvQueueHighWater;
					searched = 0;
					while (searched < 256) {
						if (g_frontState.netExportRecvQueuePtr[historyIndex].payloadSize != 0 &&
							worldTick ==
								(*(int*)&g_frontState.netExportRecvQueuePtr[historyIndex].payload[4] &
								 0x7fffffff)) {
							Net_SendSequencedDirectPlayPacket(
								fromId, 0, g_frontState.netExportRecvQueuePtr[historyIndex].sequenceByte,
								g_frontState.netExportRecvQueuePtr[historyIndex].payload,
								g_frontState.netExportRecvQueuePtr[historyIndex].payloadSize);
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
						Net_SendSequencedDirectPlayPacket(fromId, 0, resendSequence, response, 4);
					}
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
				peerSlot = Net_AddSequence(fromId);
				g_frontState.netRuntimeReliablePeerSlots[peerSlot].lastKeepaliveMs = GetTickCount();
				if ((unsigned int)g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetCount > 20) {
					++g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetDropCount;
				}
				historyIndex = g_frontState.netRuntimeRecvHistoryCount;
				searched = 0;
				while (searched < 128) {
					if (g_frontState.netRuntimeRecvHistory[historyIndex].payloadSize != 0) {
						if (resendClass == 0 || resendClass == 2) {
							if (g_frontState.netRuntimeRecvHistory[historyIndex].sequenceByte ==
									resendSequence &&
								g_frontState.netRuntimeRecvHistory[historyIndex].packetClass == resendClass) {
								Net_SendSequencedDirectPlayPacket(
									fromId, resendClass, resendSequence,
									g_frontState.netRuntimeRecvHistory[historyIndex].payload,
									g_frontState.netRuntimeRecvHistory[historyIndex].payloadSize);
								break;
							}
						} else if (g_frontState.netRuntimeRecvHistory[historyIndex].directPlayId == fromId &&
								   g_frontState.netRuntimeRecvHistory[historyIndex].sequenceByte ==
									   resendSequence &&
								   g_frontState.netRuntimeRecvHistory[historyIndex].packetClass ==
									   resendClass) {
							Net_SendSequencedDirectPlayPacket(
								fromId, resendClass, resendSequence,
								g_frontState.netRuntimeRecvHistory[historyIndex].payload,
								g_frontState.netRuntimeRecvHistory[historyIndex].payloadSize);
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
					Net_SendSequencedDirectPlayPacket(fromId, resendClass, resendSequence, response, 4);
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
				if (fromId == g_frontState.netHostPlayerId) {
					peerSlot = Net_AddSequence(fromId);
					g_frontState.netRuntimeReliablePeerSlots[peerSlot].lastKeepaliveMs = GetTickCount();
					response[0] = NET_PACKET_KEEPALIVE_ACK;
					memcpy(&response[1], payload + 12, sizeof(response[1]));
					response[2] = g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetCount;
					response[3] = g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetDropCount;
					response[4] = g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetRetryCount;
					Net_SendDirectPlayPacket(g_frontState.netHostPlayerId, response, 20, 0);
				}
				if (nextBroadcast == (int)g_frontState.netRuntimeBroadcastSeqCounter) {
					nextBroadcast = 128;
				}
				if (nextGroup == (int)g_frontState.netRuntimeGroupSeqCounter) {
					nextGroup = 128;
				}
				peerSlot = Net_AddSequence(fromId);
				if (peerSlot == g_frontState.netSequenceCount ||
					g_frontState.netRuntimeReliablePeerSlots[peerSlot].sendSeq == nextDirected) {
					nextDirected = 128;
				}
				historyIndex = g_frontState.netRuntimeRecvHistoryCount;
				searched = 0;
				while (searched < 128) {
					if (nextBroadcast == 128 && nextGroup == 128 && nextDirected == 128) {
						break;
					}
					if (g_frontState.netRuntimeRecvHistory[historyIndex].payloadSize != 0) {
						if (g_frontState.netRuntimeRecvHistory[historyIndex].packetClass == 0) {
							if (g_frontState.netRuntimeRecvHistory[historyIndex].sequenceByte ==
								nextBroadcast) {
								Net_SendSequencedDirectPlayPacket(
									fromId, 0, nextBroadcast,
									g_frontState.netRuntimeRecvHistory[historyIndex].payload,
									g_frontState.netRuntimeRecvHistory[historyIndex].payloadSize);
								nextBroadcast = 128;
							}
						} else if (g_frontState.netRuntimeRecvHistory[historyIndex].packetClass == 2) {
							if (g_frontState.netRuntimeRecvHistory[historyIndex].sequenceByte == nextGroup) {
								Net_SendSequencedDirectPlayPacket(
									fromId, 2, nextGroup,
									g_frontState.netRuntimeRecvHistory[historyIndex].payload,
									g_frontState.netRuntimeRecvHistory[historyIndex].payloadSize);
								nextGroup = 128;
							}
						} else if (g_frontState.netRuntimeRecvHistory[historyIndex].directPlayId == fromId &&
								   g_frontState.netRuntimeRecvHistory[historyIndex].sequenceByte ==
									   nextDirected) {
							Net_SendSequencedDirectPlayPacket(
								fromId, 1, nextDirected,
								g_frontState.netRuntimeRecvHistory[historyIndex].payload,
								g_frontState.netRuntimeRecvHistory[historyIndex].payloadSize);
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

			peerSlot = Net_AddSequence(fromId);
			g_frontState.netRuntimeReliablePeerSlots[peerSlot].lastKeepaliveMs = GetTickCount();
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
					payloadSize = NetSession_ExitStub(packetType);
					if (payloadSize == 0) {
						payloadSize = resent->payloadSize;
						payload = resent->payload;
					}
				} else {
					payloadSize = wireSize - 2;
				}
				if (payloadSize > 508) {
					payloadSize = 508;
				}
				memcpy(g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].payload,
					   &packetType, sizeof(packetType));
				memcpy(
					&g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].payload[4],
					payload, payloadSize);
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].directPlayId =
					fromId;
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].payloadSize =
					payloadSize + 4;
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].aux = 0;
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].meta0 = 0;
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].queuedFlag = 1;
				peerSlot = Net_AddSequence(fromId);
				if (isChannelA) {
					g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].packetClass =
						0;
					if (peerSlot < g_frontState.netSequenceCount && peerSlot < 40) {
						unsigned int nextSequence;

						nextSequence = g_frontState.netRuntimeReliablePeerSlots[peerSlot].recvSeqChannelA + 1;
						if (nextSequence > 127) {
							nextSequence = 0;
						}
						if (sequence == (int)nextSequence) {
							g_frontState.netRuntimeReliablePeerSlots[peerSlot].recvSeqChannelA = nextSequence;
						}
					}
				} else if (isChannelB) {
					g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].packetClass =
						2;
					if (peerSlot < g_frontState.netSequenceCount && peerSlot < 40) {
						unsigned int nextSequence;

						nextSequence = g_frontState.netRuntimeReliablePeerSlots[peerSlot].recvSeqChannelB + 1;
						if (nextSequence > 127) {
							nextSequence = 0;
						}
						if (sequence == (int)nextSequence) {
							g_frontState.netRuntimeReliablePeerSlots[peerSlot].recvSeqChannelB = nextSequence;
						}
					}
				} else {
					g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].packetClass =
						1;
					if (peerSlot < g_frontState.netSequenceCount && peerSlot < 40) {
						unsigned int nextSequence;

						nextSequence = g_frontState.netRuntimeReliablePeerSlots[peerSlot].recvSeqDefault + 1;
						if (nextSequence > 127) {
							nextSequence = 0;
						}
						if (sequence == (int)nextSequence) {
							g_frontState.netRuntimeReliablePeerSlots[peerSlot].recvSeqDefault = nextSequence;
						}
					}
				}
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].sequenceByte =
					(uint8_t)sequence;
				++g_frontState.netRuntimeRecvQueueWriteIndex;
				++g_frontState.netRuntimeRecvQueueCount;
				if (g_frontState.netRuntimeRecvQueueWriteIndex >= 1024) {
					g_frontState.netRuntimeRecvQueueWriteIndex = 0;
				}
				continue;
			}

			if (hasSizeTrailer && !Net_CheckAndRecordIncomingSequence(
									  fromId, sequence == 0 ? 127 : sequence - 1, isChannelA, isChannelB)) {
				uint32_t previousType;

				/* The packet before this one is missing: take the copy at the end of this packet. */
				if ((unsigned int)g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetCount > 20) {
					++g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetDropCount;
				}
				payload += payloadSize;
				previousType = *payload++;
				if (previousType != NET_PACKET_NOP) {
					unsigned int previousSize;

					previousSize = wireSize - (uint16_t)(payload - (uint8_t*)&wire);
					if (previousSize > 508) {
						previousSize = 508;
					}
					memcpy(
						g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].payload,
						&previousType, sizeof(previousType));
					memcpy(&g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex]
								.payload[4],
						   payload, previousSize);
					g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex]
						.directPlayId = fromId;
					g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].payloadSize =
						previousSize + 4;
					g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].aux = 0;
					g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].meta0 = 0;
					g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].queuedFlag =
						0;
					if (isChannelA) {
						g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex]
							.packetClass = 0;
					} else if (isChannelB) {
						g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex]
							.packetClass = 2;
					} else {
						g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex]
							.packetClass = 1;
					}
					if (sequence == 0) {
						g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex]
							.sequenceByte = 127;
					} else {
						g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex]
							.sequenceByte = (uint8_t)(sequence - 1);
					}
					++g_frontState.netRuntimeRecvQueueWriteIndex;
					++g_frontState.netRuntimeRecvQueueCount;
					if (g_frontState.netRuntimeRecvQueueWriteIndex >= 1024) {
						g_frontState.netRuntimeRecvQueueWriteIndex = 0;
					}
				}
			}

			if (Net_CheckAndRecordIncomingSequence(fromId, sequence, isChannelA, isChannelB)) {
				continue;
			}
			payload = (uint8_t*)&wire.payloadSize;
			if (hasSizeTrailer) {
				payloadSize = NetSession_ExitStub(packetType);
				if (payloadSize == 0) {
					payloadSize = wire.payloadSize;
					payload = wire.payload;
				}
			} else {
				payloadSize = wireSize - 2;
			}
			if (payloadSize > 508) {
				payloadSize = 508;
			}
			memcpy(g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].payload,
				   &packetType, sizeof(packetType));
			memcpy(&g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].payload[4],
				   payload, payloadSize);
			g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].directPlayId =
				fromId;
			g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].payloadSize =
				payloadSize + 4;
			g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].aux = 0;
			g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].meta0 = 0;
			g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].queuedFlag = 0;
			g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].queuedFlag = 0;
			if (isChannelA) {
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].packetClass = 0;
			} else if (isChannelB) {
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].packetClass = 2;
			} else {
				g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].packetClass = 1;
			}
			g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].sequenceByte =
				(uint8_t)sequence;
			++g_frontState.netRuntimeRecvQueueWriteIndex;
			++g_frontState.netRuntimeRecvQueueCount;
			if (g_frontState.netRuntimeRecvQueueWriteIndex >= 1024) {
				g_frontState.netRuntimeRecvQueueWriteIndex = 0;
			}
		}
	}

	if (wasBackBufferLocked) {
		g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	}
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
		(void)waitForPlayerCount;
		memset(g_frontState.netPlayers, 0, sizeof(g_frontState.netPlayers));
		strcpy(g_frontState.netSessionName, displaySessionName);
		strncpy(g_frontState.netPlayers[0].playerName, localPlayerInfo,
				sizeof(g_frontState.netPlayers[0].playerName));
		g_frontState.netPlayers[0].playerName[sizeof(g_frontState.netPlayers[0].playerName) - 1] = '\0';
		strncpy(g_frontState.netPlayers[0].sessionName, localPlayerName,
				sizeof(g_frontState.netPlayers[0].sessionName));
		g_frontState.netPlayers[0].sessionName[sizeof(g_frontState.netPlayers[0].sessionName) - 1] = '\0';
		g_frontState.netPlayers[0].playerId = 1;
		g_frontState.netRuntimeLocalPlayer = g_frontState.netPlayers[0];
		g_frontState.netHostPlayerId = 1;
		g_frontState.netPlayerCount = 1;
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
	int index;
	int queueIndex;

	*dplayInterfaceOut = g_frontState.netDirectPlay;
	*appGuidOut = g_netXwaDirectPlayAppGuid;
	*sessionGuidOut = g_frontState.netJoinedSessionGuid;
	*groupIdOut = g_frontState.netGroupDplayId;
	*hostPlayerIdOut = g_frontState.netHostPlayerId;
	*localPlayerOut = g_frontState.netRuntimeLocalPlayer;
	*recvQueueCountOut = g_frontState.netRuntimeRecvQueueCount;
	*recvQueueReadOut = g_frontState.netRuntimeRecvQueueReadIndex;
	*recvQueueWriteOut = g_frontState.netRuntimeRecvQueueWriteIndex;
	queueIndex = g_frontState.netRuntimeRecvQueueReadIndex;
	for (index = 0; index < g_frontState.netRuntimeRecvQueueCount; ++index) {
		memcpy(&recvQueueOut[queueIndex], &g_frontState.netRuntimeRecvQueue[queueIndex],
			   sizeof(NetQueuedPacket));
		++queueIndex;
		if (queueIndex >= 1024) {
			queueIndex = 0;
		}
	}

	*reliablePeerSlotCountOut = g_frontState.netSequenceCount;
	for (index = 0; index < (int)g_frontState.netSequenceCount; ++index) {
		memcpy(&reliablePeerSlotsOut[index], &g_frontState.netRuntimeReliablePeerSlots[index],
			   sizeof(NetReliablePeerSlot));
	}

	*broadcastSeqCounterOut = g_frontState.netRuntimeBroadcastSeqCounter;
	memcpy(broadcastPayloadOut, g_frontState.netRuntimeBroadcastPendingPayload.payload,
		   sizeof(g_frontState.netRuntimeBroadcastPendingPayload.payload));
	*broadcastPayloadLengthOut = g_frontState.netRuntimeBroadcastPendingPayload.payloadLength;
	*broadcastPendingFlushOut = g_frontState.netRuntimeBroadcastPendingPayload.pendingFlush;
	*groupSeqCounterOut = g_frontState.netRuntimeGroupSeqCounter;
	memcpy(groupPayloadOut, g_frontState.netRuntimeGroupPendingPayload.payload,
		   sizeof(g_frontState.netRuntimeGroupPendingPayload.payload));
	*groupPayloadLengthOut = g_frontState.netRuntimeGroupPendingPayload.payloadLength;
	*groupPendingFlushOut = g_frontState.netRuntimeGroupPendingPayload.pendingFlush;

	memset(sentHistoryOut, 0, sizeof(g_frontState.netRuntimeRecvHistory));
	for (index = 0; index < 128; ++index) {
		memcpy(&sentHistoryOut[index], &g_frontState.netRuntimeRecvHistory[index], sizeof(NetQueuedPacket));
	}
	*sentHistoryWriteIndexOut = g_frontState.netRuntimeRecvHistoryCount;
	return 1;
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
	int index;
	int queueIndex;

	(void)dplayInterface;
	(void)appGuid;
	(void)sessionGuid;
	(void)groupId;
	(void)hostPlayerId;

	g_frontState.netRuntimeLocalPlayer = *localPlayer;
	g_frontState.netRuntimeRecvQueueCount = *recvQueueCount;
	queueIndex = *recvQueueRead;
	g_frontState.netRuntimeRecvQueueReadIndex = *recvQueueRead;
	g_frontState.netRuntimeRecvQueueWriteIndex = *recvQueueWrite;
	for (index = 0; index < g_frontState.netRuntimeRecvQueueCount; ++index) {
		memcpy(&g_frontState.netRuntimeRecvQueue[queueIndex], &recvQueue[queueIndex],
			   sizeof(NetQueuedPacket));
		++queueIndex;
		if (queueIndex >= 1024) {
			queueIndex = 0;
		}
	}

	g_frontState.netSequenceCount = *reliablePeerSlotCount;
	for (index = 0; index < (int)g_frontState.netSequenceCount; ++index) {
		memcpy(&g_frontState.netRuntimeReliablePeerSlots[index], &reliablePeerSlots[index],
			   sizeof(NetReliablePeerSlot));
		g_frontState.netRuntimeReliablePeerSlots[index].lastKeepaliveMs = GetTickCount();
	}

	g_frontState.netRuntimeBroadcastSeqCounter = *broadcastSeqCounter;
	memcpy(g_frontState.netRuntimeBroadcastPendingPayload.payload, broadcastPayload,
		   sizeof(g_frontState.netRuntimeBroadcastPendingPayload.payload));
	g_frontState.netRuntimeBroadcastPendingPayload.payloadLength = *broadcastPayloadLength;
	g_frontState.netRuntimeBroadcastPendingPayload.pendingFlush = *broadcastPendingFlush;
	g_frontState.netRuntimeGroupSeqCounter = *groupSeqCounter;
	memcpy(g_frontState.netRuntimeGroupPendingPayload.payload, groupPayload,
		   sizeof(g_frontState.netRuntimeGroupPendingPayload.payload));
	g_frontState.netRuntimeGroupPendingPayload.payloadLength = *groupPayloadLength;
	g_frontState.netRuntimeGroupPendingPayload.pendingFlush = *groupPendingFlush;

	memset(g_frontState.netRuntimeRecvHistory, 0, sizeof(g_frontState.netRuntimeRecvHistory));
	for (index = 0; index < 128; ++index) {
		memcpy(&g_frontState.netRuntimeRecvHistory[index], &sentHistory[index], sizeof(NetQueuedPacket));
	}
	g_frontState.netRuntimeRecvHistoryCount = *sentHistoryWriteIndex;
	g_frontState.netExportRecvQueuePtr = sentType2Packets;
	g_frontState.netExportRecvQueueHighWater = *sentType2WriteIndex;
	return 1;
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
	uint32_t request[2];
	int senderId;
	unsigned int packetSize;
	int ackedPlayerIds[32];
	uint32_t startTick;
	uint32_t lastSendTick;
	uint32_t now;
	int ackCount;
	unsigned int ackIndex;
	int* packet;

	memset(ackedPlayerIds, 0, sizeof(ackedPlayerIds));
	request[0] = NET_PACKET_PING;
	Net_SendDirectPlayPacket(0, request, 4, 0);
	now = startTick = GetTickCount();
	lastSendTick = GetTickCount();
	ackCount = 1;
	while (now - startTick < 10000) {
		now = GetTickCount();
		if (now - lastSendTick > 1000) {
			request[0] = NET_PACKET_PING;
			Net_SendDirectPlayPacket(0, request, 4, 0);
			lastSendTick = now;
		}
		packet = Net_GetNextAppPacket(&senderId, &packetSize);
		if (packet != NULL && *packet == NET_PACKET_PONG) {
			for (ackIndex = 0; ackIndex < 32; ++ackIndex) {
				if (ackedPlayerIds[ackIndex] == senderId) {
					break;
				}
			}
			if (ackIndex >= 32) {
				++ackCount;
				for (ackIndex = 0; ackIndex < 32; ++ackIndex) {
					if (ackedPlayerIds[ackIndex] == 0) {
						ackedPlayerIds[ackIndex] = senderId;
						break;
					}
				}
			}
		}
		if (ackCount >= g_frontState.netPlayerCount) {
			return 1;
		}
	}
	return 0;
}

#ifndef XWA_MODERN
// FUNCTION: XWA 0x5306C0
HRESULT Net_BuildDirectPlayAddress(NetworkTransportType networkType, const char* address,
								   IDirectPlayLobby3A* directPlayLobby, void** outConnectionBuffer,
								   uint32_t* outConnectionBufferSize) {
	GUID serviceProviderGuid;
	DPCOMPOUNDADDRESSELEMENT elements[3];
	DPCOMPORTADDRESS comPortAddress;
	char modemName[128];
	char phoneNumber[128];
	char ipAddress[128];
	uint16_t networkPort;
	void* addressBuffer;
	uint32_t addressSize;
	uint32_t elementCount;
	HRESULT result;

	addressBuffer = NULL;
	addressSize = 0;
	switch (networkType) {
		case NET_TRANSPORT_IPX:
			serviceProviderGuid = DPSPGUID_IPX;
			break;
		case NET_TRANSPORT_TCPIP:
			serviceProviderGuid = DPSPGUID_TCPIP;
			break;
		case NET_TRANSPORT_MODEM:
			serviceProviderGuid = DPSPGUID_MODEM;
			break;
		case NET_TRANSPORT_SERIAL:
			serviceProviderGuid = DPSPGUID_SERIAL;
			break;
	}

	elementCount = 0;
	if (memcmp(&serviceProviderGuid, &DPSPGUID_MODEM, sizeof(GUID)) == 0) {
		elements[elementCount].guidDataType = DPAID_ServiceProvider;
		elements[elementCount].dwDataSize = sizeof(GUID);
		elements[elementCount].lpData = (void*)&DPSPGUID_MODEM;
		++elementCount;
		if (g_frontState.netModemDevices.names[g_frontState.netModemDevices.selectedIndex][0] != '\0') {
			strcpy(modemName, g_frontState.netModemDevices.names[g_frontState.netModemDevices.selectedIndex]);
			elements[elementCount].guidDataType = DPAID_Modem;
			elements[elementCount].dwDataSize = lstrlenA(modemName) + 1;
			elements[elementCount].lpData = modemName;
			++elementCount;
		}
		if (address[0] != '\0') {
			strcpy(phoneNumber, address);
			elements[elementCount].guidDataType = DPAID_Phone;
			elements[elementCount].dwDataSize = lstrlenA(phoneNumber) + 1;
			elements[elementCount].lpData = phoneNumber;
			++elementCount;
		}
	} else if (memcmp(&serviceProviderGuid, &DPSPGUID_TCPIP, sizeof(GUID)) == 0) {
		elements[elementCount].guidDataType = DPAID_ServiceProvider;
		elements[elementCount].dwDataSize = sizeof(GUID);
		elements[elementCount].lpData = (void*)&DPSPGUID_TCPIP;
		++elementCount;
		strcpy(ipAddress, address);
		elements[elementCount].guidDataType = DPAID_INet;
		elements[elementCount].dwDataSize = lstrlenA(ipAddress) + 1;
		elements[elementCount].lpData = ipAddress;
		++elementCount;
		networkPort = g_frontState.networkPort;
		if (networkPort > 5000) {
			elements[elementCount].guidDataType = DPAID_INetPort;
			elements[elementCount].dwDataSize = sizeof(networkPort);
			elements[elementCount].lpData = &networkPort;
			++elementCount;
		}
	} else if (memcmp(&serviceProviderGuid, &DPSPGUID_IPX, sizeof(GUID)) == 0) {
		elements[elementCount].guidDataType = DPAID_ServiceProvider;
		elements[elementCount].dwDataSize = sizeof(GUID);
		elements[elementCount].lpData = (void*)&DPSPGUID_IPX;
		++elementCount;
	} else if (memcmp(&serviceProviderGuid, &DPSPGUID_SERIAL, sizeof(GUID)) == 0) {
		elements[elementCount].guidDataType = DPAID_ServiceProvider;
		elements[elementCount].dwDataSize = sizeof(GUID);
		elements[elementCount].lpData = (void*)&DPSPGUID_SERIAL;
		++elementCount;
		comPortAddress.dwComPort = g_frontState.netSerialPortSettings.comPort + 1;
		switch (g_frontState.netSerialPortSettings.baudRate) {
			case 0:
				comPortAddress.dwBaudRate = 110;
				break;
			case 1:
				comPortAddress.dwBaudRate = 300;
				break;
			case 2:
				comPortAddress.dwBaudRate = 600;
				break;
			case 3:
				comPortAddress.dwBaudRate = 1200;
				break;
			case 4:
				comPortAddress.dwBaudRate = 2400;
				break;
			case 5:
				comPortAddress.dwBaudRate = 4800;
				break;
			case 6:
				comPortAddress.dwBaudRate = 9600;
				break;
			case 7:
				comPortAddress.dwBaudRate = 14400;
				break;
			case 8:
				comPortAddress.dwBaudRate = 19200;
				break;
			case 9:
				comPortAddress.dwBaudRate = 38400;
				break;
			case 10:
				comPortAddress.dwBaudRate = 56000;
				break;
			case 11:
				comPortAddress.dwBaudRate = 57600;
				break;
			case 13:
				comPortAddress.dwBaudRate = 128000;
				break;
			case 14:
				comPortAddress.dwBaudRate = 256000;
				break;
			default:
				comPortAddress.dwBaudRate = 115200;
				break;
		}
		switch (g_frontState.netSerialPortSettings.stopBits) {
			case 0:
				comPortAddress.dwStopBits = 0;
				break;
			case 1:
				comPortAddress.dwStopBits = 1;
				break;
			case 2:
				comPortAddress.dwStopBits = 2;
				break;
			default:
				comPortAddress.dwStopBits = 0;
				break;
		}
		switch (g_frontState.netSerialPortSettings.parity) {
			case 0:
				comPortAddress.dwParity = 0;
				break;
			case 1:
				comPortAddress.dwParity = 1;
				break;
			case 2:
				comPortAddress.dwParity = 2;
				break;
			case 3:
				comPortAddress.dwParity = 3;
				break;
			default:
				comPortAddress.dwParity = 0;
				break;
		}
		switch (g_frontState.netSerialPortSettings.flowControl) {
			case 0:
				comPortAddress.dwFlowControl = 0;
				break;
			case 1:
				comPortAddress.dwFlowControl = 3;
				break;
			case 2:
				comPortAddress.dwFlowControl = 2;
				break;
			case 3:
				comPortAddress.dwFlowControl = 4;
				break;
			case 4:
				comPortAddress.dwFlowControl = 1;
				break;
			default:
				comPortAddress.dwFlowControl = 0;
				break;
		}
		elements[elementCount].guidDataType = DPAID_ComPort;
		elements[elementCount].dwDataSize = sizeof(DPCOMPORTADDRESS);
		elements[elementCount].lpData = &comPortAddress;
		++elementCount;
	} else {
		elements[elementCount].guidDataType = DPAID_ServiceProvider;
		elements[elementCount].dwDataSize = sizeof(GUID);
		elements[elementCount].lpData = &serviceProviderGuid;
		++elementCount;
	}

	result = directPlayLobby->lpVtbl->CreateCompoundAddress(directPlayLobby, elements, elementCount, NULL,
															&addressSize);
	if (result == DPERR_BUFFERTOOSMALL) {
		addressBuffer = GlobalLock(GlobalAlloc(GHND, addressSize));
		if (addressBuffer == NULL) {
			result = DPERR_NOMEMORY;
		} else {
			result = directPlayLobby->lpVtbl->CreateCompoundAddress(directPlayLobby, elements, elementCount,
																	addressBuffer, &addressSize);
			if (result >= 0) {
				*outConnectionBuffer = addressBuffer;
				*outConnectionBufferSize = addressSize;
				return 0;
			}
		}
	}
	if (addressBuffer != NULL) {
		GlobalUnlock(GlobalHandle(addressBuffer));
		GlobalFree(GlobalHandle(addressBuffer));
	}
	return result;
}
#endif

#ifndef XWA_MODERN
// FUNCTION: XWA 0x530D40
int Net_OpenDirectPlaySession(GUID appGuid, int isHost, const char* sessionName,
							  NetworkTransportType networkType, const char* connectionAddress,
							  const GUID* joinSessionInstanceGuid) {
	char modemSessionName[32] = "modem game";
	void* connectionBuffer;
	uint32_t connectionBufferSize;
	int result;

	(void)appGuid;
	(void)modemSessionName;

	if (CoCreateInstance(&CLSID_DirectPlayLobby, NULL, CLSCTX_INPROC_SERVER, &IID_IDirectPlayLobby3A,
						 (void**)&g_frontState.netDirectPlayLobby) != 0) {
		return 0;
	}
	if (Net_BuildDirectPlayAddress(networkType, connectionAddress, g_frontState.netDirectPlayLobby,
								   &connectionBuffer, &connectionBufferSize) >= 0 &&
		CoCreateInstance(&CLSID_DirectPlay, NULL, CLSCTX_INPROC_SERVER, &IID_IDirectPlay4A,
						 (void**)&g_frontState.netDirectPlay) >= 0 &&
		g_frontState.netDirectPlay->lpVtbl->InitializeConnection(g_frontState.netDirectPlay, connectionBuffer,
																 0) >= 0) {
		if (isHost) {
			result = Net_HostDirectPlaySession(sessionName);
		} else if (networkType == NET_TRANSPORT_IPX) {
			result = Net_JoinDirectPlaySession(sessionName, joinSessionInstanceGuid);
		} else {
			result = Net_JoinDirectPlaySession(sessionName, NULL);
		}
		if (result == 1) {
			if (g_frontState.netDirectPlayLobby != NULL) {
				g_frontState.netDirectPlayLobby->lpVtbl->Release(g_frontState.netDirectPlayLobby);
				g_frontState.netDirectPlayLobby = NULL;
			}
			if (connectionBuffer != NULL) {
				GlobalUnlock(GlobalHandle(connectionBuffer));
				GlobalFree(GlobalHandle(connectionBuffer));
			}
			return 1;
		}
	}

	if (g_frontState.netDirectPlayLobby != NULL) {
		g_frontState.netDirectPlayLobby->lpVtbl->Release(g_frontState.netDirectPlayLobby);
		g_frontState.netDirectPlayLobby = NULL;
	}
	if (g_frontState.netDirectPlay != NULL) {
		g_frontState.netDirectPlay->lpVtbl->Close(g_frontState.netDirectPlay);
		g_frontState.netDirectPlay->lpVtbl->Release(g_frontState.netDirectPlay);
		g_frontState.netDirectPlay = NULL;
	}
	if (connectionBuffer != NULL) {
		GlobalUnlock(GlobalHandle(connectionBuffer));
		GlobalFree(GlobalHandle(connectionBuffer));
	}
	return 0;
}
#endif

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

#ifndef XWA_MODERN
// FUNCTION: XWA 0x530F60
int Net_JoinDirectPlaySession(const char* sessionName, const GUID* sessionInstanceGuid) {
	DPSESSIONDESC2 sessionDesc;
	const GUID* matchedGuid;
	int joinByGuid;
	HRESULT result;
	unsigned int startTick;
	unsigned int lastMusicTick;
	unsigned int now;

	if (sessionInstanceGuid == NULL) {
		joinByGuid = 0;
		matchedGuid = Net_FindSessionByName(sessionName);
	} else {
		joinByGuid = 1;
		matchedGuid = Net_FindSessionByInstanceGuid(sessionInstanceGuid);
	}
	if (matchedGuid == NULL) {
		return 0;
	}

	memset(&sessionDesc, 0, sizeof(sessionDesc));
	sessionDesc.dwSize = sizeof(sessionDesc);
	sessionDesc.dwFlags = DPSESSION_KEEPALIVE;
	sessionDesc.guidApplication = g_netXwaDirectPlayAppGuid;
	sessionDesc.guidInstance = *matchedGuid;
	startTick = lastMusicTick = GetTickCount();
	while (1) {
		result = g_frontState.netDirectPlay->lpVtbl->Open(g_frontState.netDirectPlay, &sessionDesc,
														  DPOPEN_JOIN | DPOPEN_RETURNSTATUS);
		FrontendDisplay_PumpMessagesUntilAppActive();
		if (result != 0) {
			if (result != DPERR_CONNECTING && result != DPERR_NOSESSIONS) {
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
			if (joinByGuid) {
				if ((int)(now - startTick) > 10000) {
					break;
				}
			} else if ((int)(now - startTick) > 60000) {
				break;
			}
		} else {
			g_frontState.netDirectPlay->lpVtbl->EnumSessions(g_frontState.netDirectPlay, &sessionDesc, 0,
															 Net_EnumSessionsMatchNameCallback,
															 (void*)sessionName, DPENUMSESSIONS_STOPASYNC);
			g_frontState.netJoinedSessionGuid = *matchedGuid;
			return 1;
		}
	}
	g_frontState.netDirectPlay->lpVtbl->EnumSessions(g_frontState.netDirectPlay, &sessionDesc, 0,
													 Net_EnumSessionsMatchNameCallback, (void*)sessionName,
													 DPENUMSESSIONS_STOPASYNC);
	return 0;
}
#endif

#ifndef XWA_MODERN
// FUNCTION: XWA 0x531110
const GUID* Net_FindSessionByInstanceGuid(const GUID* sessionInstanceGuid) {
	DPSESSIONDESC2 sessionDesc;
	HRESULT result;
	unsigned int startTick;
	unsigned int lastMusicTick;
	unsigned int now;

	g_netMatchedSessionFound = 0;
	memset(&sessionDesc, 0, sizeof(sessionDesc));
	sessionDesc.dwSize = sizeof(sessionDesc);
	sessionDesc.guidApplication = g_netXwaDirectPlayAppGuid;
	startTick = lastMusicTick = GetTickCount();
	while (1) {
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

	g_netMatchedSessionFound = 0;
	memset(&sessionDesc, 0, sizeof(sessionDesc));
	sessionDesc.dwSize = sizeof(sessionDesc);
	sessionDesc.guidApplication = g_netXwaDirectPlayAppGuid;
	lastMusicTick = GetTickCount();
	startTick = 0;
	while (1) {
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

#ifndef XWA_MODERN
// FUNCTION: XWA 0x5314C0
HRESULT Net_EnumerateModemDevices(void) {
	GUID modemProviderGuid;
	IDirectPlay* baseDirectPlay;
	IDirectPlay4A* directPlay;
	IDirectPlayLobby3A* directPlayLobby;
	void* addressBuffer;
	uint32_t addressSize;
	HRESULT result;
	int deviceIndex;

	modemProviderGuid = DPSPGUID_MODEM;
	baseDirectPlay = NULL;
	directPlay = NULL;
	addressBuffer = NULL;
	addressSize = 0;
	directPlayLobby = NULL;
	g_frontState.netModemDevices.count = 0;
	g_frontState.netModemDevices.selectedIndex = 0;
	for (deviceIndex = 0; deviceIndex < 8; ++deviceIndex) {
		g_frontState.netModemDevices.names[deviceIndex][0] = '\0';
	}

	result = DirectPlayCreate(&modemProviderGuid, &baseDirectPlay, NULL);
	if (result >= 0) {
		result =
			baseDirectPlay->lpVtbl->QueryInterface(baseDirectPlay, &IID_IDirectPlay4A, (void**)&directPlay);
		if (result >= 0) {
			result = directPlay->lpVtbl->GetPlayerAddress(directPlay, 0, NULL, &addressSize);
			if (result == DPERR_BUFFERTOOSMALL) {
				addressBuffer = GlobalLock(GlobalAlloc(GHND, addressSize));
				if (addressBuffer == NULL) {
					result = DPERR_NOMEMORY;
				} else {
					result = directPlay->lpVtbl->GetPlayerAddress(directPlay, 0, addressBuffer, &addressSize);
					if (result >= 0) {
						result = CoCreateInstance(&CLSID_DirectPlayLobby, NULL, CLSCTX_INPROC_SERVER,
												  &IID_IDirectPlayLobby3A, (void**)&directPlayLobby);
						if (result >= 0) {
							result = directPlayLobby->lpVtbl->EnumAddress(directPlayLobby,
																		  Net_EnumModemAddressElementCallback,
																		  addressBuffer, addressSize, NULL);
							if (result >= 0) {
								g_frontState.netModemDevices.selectedIndex = 0;
							}
						}
					}
				}
			}
		}
	}

	if (directPlayLobby != NULL) {
		directPlayLobby->lpVtbl->Release(directPlayLobby);
	}
	if (baseDirectPlay != NULL) {
		baseDirectPlay->lpVtbl->Release(baseDirectPlay);
	}
	if (directPlay != NULL) {
		directPlay->lpVtbl->Release(directPlay);
	}
	if (addressBuffer != NULL) {
		GlobalUnlock(GlobalHandle(addressBuffer));
		GlobalFree(GlobalHandle(addressBuffer));
	}
	return result;
}
#endif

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
void Net_ShutdownDirectPlaySessionNoJoinAbort(void) { Net_ShutdownDirectPlaySessionEx(0, 0); }

// FUNCTION: XWA 0x52BC00
int Net_ShutdownDirectPlaySessionEx(int suppressRestart, int allowJoinAbortExit) {
	int wasBackBufferLocked;
	int peerSlot;
#ifndef XWA_MODERN
	uint32_t startTick;
	void* process;
#endif

	wasBackBufferLocked = g_frontState.backBufferLocked;
	FrontendDisplay_UnlockBackBuffer();
	if (g_frontState.netDirectPlay != NULL) {
#ifdef XWA_MODERN
		(void)suppressRestart;
		(void)allowJoinAbortExit;
#else
		if (g_netActiveTransportType == NET_TRANSPORT_TCPIP && allowJoinAbortExit != 0 &&
			Net_WaitForShutdownHandshakeAcks() == 0) {
			if (suppressRestart != 0) {
				Music_Shutdown();
				Frontend_SavePersistentState();
				FrontendDisplay_Shutdown(0);
				CDAudio_CloseDevice();
				ExitProcess(0);
			} else {
				Music_Shutdown();
				Frontend_SavePersistentState();
				FrontendDisplay_Shutdown(0);
				CDAudio_CloseDevice();
				if (g_frontState.hWnd != NULL) {
					SetWindowTextA(g_frontState.hWnd, "X-Wing Alliance - Exiting");
				}
				Win32_CreateProcessFromCommandLine("xwingalliance.exe skipintro");
				ExitProcess(0);
			}
		}
#endif
		g_netActiveTransportType = NET_TRANSPORT_IPX;
#ifndef XWA_MODERN
		startTick = GetTickCount();
#endif
		g_frontState.netDirectPlay->lpVtbl->DestroyPlayer(g_frontState.netDirectPlay,
														  g_frontState.netRuntimeLocalPlayer.playerId);
#ifndef XWA_MODERN
		if (GetTickCount() - startTick > 20000) {
			if (suppressRestart == 0) {
				FrontendDialog_ShowNetworkAbortError(FrontendString_Get(STR_NETWORK_ERROR_ABORT1),
													 FrontendString_Get(STR_NETWORK_ERROR_ABORT2),
													 FrontendString_Get(STR_NETWORK_ERROR_ABORT3),
													 FrontendString_Get(STR_EXIT), NULL);
			}
			Music_Shutdown();
			FrontendSound_ShutdownDirectSound();
			CDAudio_CloseDevice();
			process = GetCurrentProcess();
			TerminateProcess(process, 0);
		}
#endif
		if (g_frontState.netGroupDplayId != 0) {
			g_frontState.netDirectPlay->lpVtbl->DestroyGroup(g_frontState.netDirectPlay,
															 g_frontState.netGroupDplayId);
			g_frontState.netGroupDplayId = 0;
		}
		g_frontState.netDirectPlay->lpVtbl->Close(g_frontState.netDirectPlay);
		g_frontState.netDirectPlay->lpVtbl->Release(g_frontState.netDirectPlay);
		g_frontState.netDirectPlay = NULL;
	}

	g_frontState.netRuntimeRecvQueueWriteIndex = 0;
	g_frontState.netRuntimeRecvQueueReadIndex = 0;
	g_frontState.netRuntimeRecvQueueCount = 0;
	g_frontState.netRuntimeBroadcastSeqCounter = 0;
	g_frontState.netRuntimeBroadcastPendingPayload.pendingFlush = 1;
	g_frontState.netRuntimeGroupSeqCounter = 0;
	g_frontState.netRuntimeGroupPendingPayload.pendingFlush = 1;
	g_frontState.netSequenceCount = 0;
	g_frontState.netReliableRetryLongTimeoutMode = 0;
	for (peerSlot = 0; peerSlot < 40; ++peerSlot) {
		g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqDefault = 127;
		g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqChannelA = 127;
		g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqChannelB = 127;
		g_frontState.netRuntimeReliablePeerSlots[peerSlot].recvSeqDefault = 127;
		g_frontState.netRuntimeReliablePeerSlots[peerSlot].recvSeqChannelA = 127;
		g_frontState.netRuntimeReliablePeerSlots[peerSlot].recvSeqChannelB = 127;
		g_frontState.netRuntimeReliablePeerSlots[peerSlot].sendSeq = 0;
		g_frontState.netRuntimeReliablePeerSlots[peerSlot].directPlayId = 0;
		g_frontState.netRuntimeReliablePeerSlots[peerSlot].lastPiggybackType = NET_PACKET_NOP;
		g_frontState.netRuntimeReliablePeerSlots[peerSlot].piggybackLength = 1;
		g_frontState.netRuntimeReliablePeerSlots[peerSlot].lastActivityMs = 0;
		g_frontState.netRuntimeReliablePeerSlots[peerSlot].lastKeepaliveMs = 0;
		g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetCount = 0;
		g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetDropCount = 0;
		g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetRetryCount = 0;
	}
	if (wasBackBufferLocked) {
		g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	}
	return 1;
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
	int wasBackBufferLocked;
	int* packet;

	wasBackBufferLocked = g_frontState.backBufferLocked;
	FrontendDisplay_UnlockBackBuffer();
	while (1) {
		packet = Net_DequeueIncomingPacket(outSenderId, outPacketSize);
		if (packet == NULL || *outSenderId != 0) {
			break;
		}
		Net_HandleFrontendRosterPacket(*packet, packet);
	}
	if (wasBackBufferLocked) {
		g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	}
	return packet;
}

// FUNCTION: XWA 0x52DF30
void Net_HandleFrontendRosterPacket(int packetType, const void* packet) {
	const int* message;
	const NetPlayerNameMessage* nameMessage;
	uint32_t reply[128];
	uint8_t* peerData;
	unsigned int playerIndex;
	unsigned int peerSlot;

	switch (packetType) {
		case DPSYS_CREATEPLAYERORGROUP:
			message = (const int*)packet;
			if (g_frontState.netIsHost != 0) {
				if (message[1] == DPPLAYERTYPE_PLAYER && message[2] != g_frontState.netHostPlayerId) {
					g_frontState.netPlayerCount = 1;
					Net_RefreshPlayerRoster();
					reply[0] = NET_PACKET_SEQUENCE_STATUS;
					reply[1] = g_frontState.netPlayerCount;
					reply[2] = g_frontState.netSequenceCount;
					reply[3] = GetTickCount();
					peerData = (uint8_t*)&reply[4];
					for (peerSlot = 0; peerSlot < g_frontState.netSequenceCount; ++peerSlot) {
						*(int32_t*)peerData = g_frontState.netRuntimeReliablePeerSlots[peerSlot].directPlayId;
						peerData += 4;
						*peerData++ =
							(uint8_t)g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqChannelA;
						*peerData++ =
							(uint8_t)g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqChannelB;
						*peerData++ =
							(uint8_t)g_frontState.netRuntimeReliablePeerSlots[peerSlot].recvSeqChannelA;
						*peerData++ =
							(uint8_t)g_frontState.netRuntimeReliablePeerSlots[peerSlot].recvSeqChannelB;
					}
					Net_SendPacketAndFlush(message[2], reply, 8 * g_frontState.netSequenceCount + 16);
				}
			} else {
				g_frontState.netPlayerCount = 1;
				Net_RefreshPlayerRoster();
			}
			break;

		case DPSYS_DESTROYPLAYERORGROUP:
			message = (const int*)packet;
			if (g_frontState.netIsHost != 0) {
				if (message[1] == DPPLAYERTYPE_PLAYER) {
					for (playerIndex = 0; playerIndex < (unsigned int)g_frontState.netPlayerCount;
						 ++playerIndex) {
						if (g_frontState.netPlayers[playerIndex].playerId == message[2]) {
							if (g_frontState.netPlayers[playerIndex].readyFlag != 0) {
								g_frontState.netReadyPlayerLeftThisFrame = 1;
							}
							break;
						}
					}
					Net_ClearPlayerReadyFlagWithLockGuard(message[2]);
					for (peerSlot = 0; peerSlot < g_frontState.netSequenceCount; ++peerSlot) {
						if (g_frontState.netRuntimeReliablePeerSlots[peerSlot].directPlayId == message[2]) {
							--g_frontState.netSequenceCount;
							memcpy(&g_frontState.netRuntimeReliablePeerSlots[peerSlot],
								   &g_frontState.netRuntimeReliablePeerSlots[g_frontState.netSequenceCount],
								   sizeof(NetReliablePeerSlot));
							g_frontState.netRuntimeReliablePeerSlots[g_frontState.netSequenceCount]
								.directPlayId = 0;
							g_frontState.netRuntimeReliablePeerSlots[g_frontState.netSequenceCount]
								.prevRecvSeqDefault = 127;
							g_frontState.netRuntimeReliablePeerSlots[g_frontState.netSequenceCount]
								.prevRecvSeqChannelA = 127;
							g_frontState.netRuntimeReliablePeerSlots[g_frontState.netSequenceCount]
								.prevRecvSeqChannelB = 127;
							g_frontState.netRuntimeReliablePeerSlots[g_frontState.netSequenceCount]
								.recvSeqDefault = 127;
							g_frontState.netRuntimeReliablePeerSlots[g_frontState.netSequenceCount]
								.recvSeqChannelA = 127;
							g_frontState.netRuntimeReliablePeerSlots[g_frontState.netSequenceCount]
								.recvSeqChannelB = 127;
							g_frontState.netRuntimeReliablePeerSlots[g_frontState.netSequenceCount].sendSeq =
								0;
							g_frontState.netRuntimeReliablePeerSlots[g_frontState.netSequenceCount]
								.lastPiggybackType = NET_PACKET_NOP;
							g_frontState.netRuntimeReliablePeerSlots[g_frontState.netSequenceCount]
								.piggybackLength = 1;
							g_frontState.netRuntimeReliablePeerSlots[g_frontState.netSequenceCount]
								.lastKeepaliveMs = 0;
							g_frontState.netRuntimeReliablePeerSlots[g_frontState.netSequenceCount]
								.lastActivityMs = 0;
							g_frontState.netRuntimeReliablePeerSlots[g_frontState.netSequenceCount]
								.packetCount = 0;
							g_frontState.netRuntimeReliablePeerSlots[g_frontState.netSequenceCount]
								.packetDropCount = 0;
							g_frontState.netRuntimeReliablePeerSlots[g_frontState.netSequenceCount]
								.packetRetryCount = 0;
							break;
						}
					}
					for (playerIndex = 0; playerIndex < 40; ++playerIndex) {
						if (g_netPlayerConnectionStats[playerIndex].playerId == message[2]) {
							g_netPlayerConnectionStats[playerIndex].playerId = 0;
							g_netPlayerConnectionStats[playerIndex].latencyTotalMs = 0;
							g_netPlayerConnectionStats[playerIndex].packetCount = 0;
							g_netPlayerConnectionStats[playerIndex].packetDropCount = 0;
							g_netPlayerConnectionStats[playerIndex].packetRetryCount = 0;
							g_netPlayerConnectionStats[playerIndex].latencySampleCount = 0;
							break;
						}
					}
				}
			} else if (message[1] == DPPLAYERTYPE_PLAYER && message[2] == g_frontState.netHostPlayerId) {
				reply[0] = NET_PACKET_HOST_CANCELLED;
				Net_SendPacketAndFlush(g_frontState.netRuntimeLocalPlayer.playerId, reply, 4);
			}
			g_frontState.netPlayerCount = 1;
			Net_RefreshPlayerRoster();
			break;

		case DPSYS_SETPLAYERORGROUPNAME:
			nameMessage = (const NetPlayerNameMessage*)packet;
			if (nameMessage->header.dwPlayerType == DPPLAYERTYPE_PLAYER) {
				for (playerIndex = 0; playerIndex < (unsigned int)g_frontState.netPlayerCount;
					 ++playerIndex) {
					if (g_frontState.netPlayers[playerIndex].playerId == (int)nameMessage->header.dpId) {
						strcpy(g_frontState.netPlayers[playerIndex].sessionName, nameMessage->names);
						strcpy(g_frontState.netPlayers[playerIndex].playerName,
							   &nameMessage
									->names[strlen(g_frontState.netPlayers[playerIndex].sessionName) + 1]);
						g_frontState.netPlayers[playerIndex].sessionName[12] = '\0';
						g_frontState.netPlayers[playerIndex].playerName[12] = '\0';
					}
				}
			}
			break;
	}
}

// FUNCTION: XWA 0x52E350
int* Net_DequeueIncomingPacket(int* outSenderId, unsigned int* outPacketSize) {
	int queueIndex;
	int remaining;
	int expectedSequence;
	int useChannel0;
	int useChannel2;
	int sequence;
	unsigned int peerSlot;
	int delta;
	uint8_t lastSequences[40][3];
	uint8_t scannedCounts[40];
	uint8_t scanLimits[40];
	char debugText[256];
	uint32_t request[128];

	Net_PumpIncomingPackets();
	Net_SendSequenceKeepalives();
	if (g_frontState.netRuntimeRecvQueueCount == 0) {
		return NULL;
	}

	memset(scannedCounts, 0, sizeof(scannedCounts));
	memset(scanLimits, 90, sizeof(scanLimits));
	memset(lastSequences, 0, sizeof(lastSequences));
	for (queueIndex = 0; queueIndex < (int)g_frontState.netSequenceCount; ++queueIndex) {
		lastSequences[queueIndex][0] =
			(uint8_t)g_frontState.netRuntimeReliablePeerSlots[queueIndex].prevRecvSeqChannelA;
		lastSequences[queueIndex][1] =
			(uint8_t)g_frontState.netRuntimeReliablePeerSlots[queueIndex].prevRecvSeqDefault;
		lastSequences[queueIndex][2] =
			(uint8_t)g_frontState.netRuntimeReliablePeerSlots[queueIndex].prevRecvSeqChannelB;
	}

	queueIndex = g_frontState.netRuntimeRecvQueueReadIndex;
	remaining = g_frontState.netRuntimeRecvQueueCount;
	while (remaining > 0) {
		unsigned int peerCount;
		unsigned int packetType;

		if (g_frontState.netRuntimeRecvQueue[queueIndex].directPlayId == 0) {
			if (queueIndex == g_frontState.netRuntimeRecvQueueReadIndex) {
				g_frontState.netRuntimeRecvScratchPacket = g_frontState.netRuntimeRecvQueue[queueIndex];
				*outSenderId = g_frontState.netRuntimeRecvQueue[queueIndex].directPlayId;
				*outPacketSize = g_frontState.netRuntimeRecvQueue[queueIndex].payloadSize;
				--g_frontState.netRuntimeRecvQueueCount;
				++g_frontState.netRuntimeRecvQueueReadIndex;
				if (g_frontState.netRuntimeRecvQueueReadIndex >= 1024) {
					g_frontState.netRuntimeRecvQueueReadIndex = 0;
				}
				return (int*)g_frontState.netRuntimeRecvScratchPacket.payload;
			}
			++queueIndex;
			if (queueIndex >= 1024) {
				queueIndex = 0;
			}
			--remaining;
			continue;
		}

		sequence = g_frontState.netRuntimeRecvQueue[queueIndex].sequenceByte;
		useChannel0 = g_frontState.netRuntimeRecvQueue[queueIndex].packetClass == 0;
		useChannel2 = g_frontState.netRuntimeRecvQueue[queueIndex].packetClass == 2;
		packetType = *(const uint32_t*)g_frontState.netRuntimeRecvQueue[queueIndex].payload;
		peerCount = g_frontState.netSequenceCount;
		peerSlot = Net_AddSequence(g_frontState.netRuntimeRecvQueue[queueIndex].directPlayId);
		if (peerSlot == peerCount && peerSlot < 40) {
			lastSequences[peerSlot][0] = 127;
			lastSequences[peerSlot][1] = 127;
			lastSequences[peerSlot][2] = 127;
		}

		if (peerSlot < g_frontState.netSequenceCount) {
			if (packetType < NET_PACKET_WORLD_NACK) {
				/* A packet of the flight: drop it. */
				if (g_frontState.netRuntimeRecvQueue[queueIndex].queuedFlag == 0) {
					if (useChannel0) {
						g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqChannelA = sequence;
						lastSequences[peerSlot][0] = (uint8_t)sequence;
					} else if (useChannel2) {
						g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqChannelB = sequence;
						lastSequences[peerSlot][2] = (uint8_t)sequence;
					} else {
						g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqDefault = sequence;
						lastSequences[peerSlot][1] = (uint8_t)sequence;
					}
				}
				if (Net_RemoveIncomingPacketAtIndex(queueIndex)) {
					++queueIndex;
					if (queueIndex >= 1024) {
						queueIndex = 0;
					}
				}
				--remaining;
				continue;
			}
			if (scannedCounts[peerSlot] > scanLimits[peerSlot]) {
				++queueIndex;
				if (queueIndex >= 1024) {
					queueIndex = 0;
				}
				--remaining;
				continue;
			}
			g_frontState.netRuntimeReliablePeerSlots[peerSlot].lastKeepaliveMs = GetTickCount();
			if (g_frontState.netRuntimeRecvQueue[queueIndex].queuedFlag == 0) {
				++scannedCounts[peerSlot];
			}
			if (useChannel0) {
				expectedSequence = g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqChannelA + 1;
				if (expectedSequence > 127) {
					expectedSequence = 0;
				}
			} else if (useChannel2) {
				expectedSequence = g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqChannelB + 1;
				if (expectedSequence > 127) {
					expectedSequence = 0;
				}
			} else {
				expectedSequence = g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqDefault + 1;
				if (expectedSequence > 127) {
					expectedSequence = 0;
				}
			}
		}

		delta = sequence - expectedSequence;
		if (peerSlot < g_frontState.netSequenceCount && (delta < -28 || (delta >= 0 && delta < 100))) {
			if (expectedSequence == sequence) {
				g_frontState.netRuntimeReliablePeerSlots[peerSlot].lastActivityMs = GetTickCount();
				if (useChannel0) {
					sprintf(debugText, "(RB %u) ", sequence);
					g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqChannelA = sequence;
				} else if (useChannel2) {
					sprintf(debugText, "(RG %u) ", sequence);
					g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqChannelB = sequence;
				} else {
					sprintf(debugText, "(RS %u) ", sequence);
					g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqDefault = sequence;
				}
				++g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetCount;
				g_frontState.netRuntimeRecvScratchPacket = g_frontState.netRuntimeRecvQueue[queueIndex];
				Net_RemoveIncomingPacketAtIndex(queueIndex);
				*outSenderId = g_frontState.netRuntimeRecvScratchPacket.directPlayId;
				*outPacketSize = g_frontState.netRuntimeRecvScratchPacket.payloadSize;
				return (int*)g_frontState.netRuntimeRecvScratchPacket.payload;
			}

			if (g_frontState.netRuntimeRecvQueue[queueIndex].queuedFlag == 0) {
				int channel;
				int missingSequence;
				int firstMissingSequence;
				int missingCount;
				int requestSent;
				int foundIndex;

				channel = useChannel0 ? 0 : (useChannel2 ? 2 : 1);
				missingSequence = lastSequences[peerSlot][channel] + 1;
				lastSequences[peerSlot][channel] = (uint8_t)sequence;
				if (missingSequence > 127) {
					missingSequence = 0;
				}
				missingCount = sequence - missingSequence;
				if (missingCount < 0) {
					missingCount += 128;
				}
				requestSent = 0;
				firstMissingSequence = missingSequence;
				if (scanLimits[peerSlot] < missingCount) {
					scanLimits[peerSlot] = 0;
				} else {
					scanLimits[peerSlot] -= (uint8_t)missingCount;
				}
				while (missingSequence != sequence) {
					foundIndex = Net_FindQueuedSequencedPacket(queueIndex, missingSequence, useChannel0,
															   useChannel2, peerSlot);
					if (foundIndex < 1024 && foundIndex >= 0) {
						if (missingSequence == expectedSequence) {
							g_frontState.netRuntimeReliablePeerSlots[peerSlot].lastActivityMs =
								GetTickCount();
							g_frontState.netRuntimeRecvScratchPacket =
								g_frontState.netRuntimeRecvQueue[foundIndex];
							if (useChannel0) {
								sprintf(debugText, "(ROOB %u) ", expectedSequence);
								g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqChannelA =
									expectedSequence;
							} else if (useChannel2) {
								sprintf(debugText, "(ROOG %u) ", expectedSequence);
								g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqChannelB =
									expectedSequence;
							} else {
								sprintf(debugText, "(ROOS %u) ", expectedSequence);
								g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqDefault =
									expectedSequence;
							}
							++g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetCount;
							*outSenderId = g_frontState.netRuntimeRecvScratchPacket.directPlayId;
							*outPacketSize = g_frontState.netRuntimeRecvScratchPacket.payloadSize;
							if (missingCount <= 1) {
								g_frontState.netRuntimeRecvQueue[queueIndex].meta0 = 0;
								g_frontState.netRuntimeRecvQueue[queueIndex].aux = 0;
							}
							Net_RemoveIncomingPacketAtIndex(foundIndex);
							return (int*)g_frontState.netRuntimeRecvScratchPacket.payload;
						}
						--missingCount;
					} else if (g_frontState.netRuntimeRecvQueue[queueIndex].meta0 == 0) {
						sprintf(debugText, "(RP %d) ", missingSequence);
						if ((unsigned int)g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetCount >
							20) {
							++g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetRetryCount;
						}
						channel = useChannel0 ? 0 : (useChannel2 ? 2 : 1);
						request[0] = NET_PACKET_NACK;
						request[1] = missingSequence;
						request[2] = channel;
						Net_SendDirectPlayPacket(g_frontState.netRuntimeRecvQueue[queueIndex].directPlayId,
												 request, 12, 1);
						requestSent = 1;
					} else {
						uint32_t now;
						uint32_t retryDelayMs;
						unsigned int retryLimit;

						now = GetTickCount();
						if (g_frontState.netReliableRetryLongTimeoutMode == 1) {
							retryDelayMs = 20000;
							retryLimit = 0;
						} else {
							retryLimit = 20;
							retryDelayMs = 1000;
						}
						if (now - (uint32_t)g_frontState.netRuntimeRecvQueue[queueIndex].aux > retryDelayMs) {
							if (g_frontState.netRuntimeRecvQueue[queueIndex].meta0 <= retryLimit) {
								sprintf(debugText, "(RP %d) ", missingSequence);
								channel = useChannel0 ? 0 : (useChannel2 ? 2 : 1);
								request[0] = NET_PACKET_NACK;
								request[1] = missingSequence;
								request[2] = channel;
								Net_SendDirectPlayPacket(
									g_frontState.netRuntimeRecvQueue[queueIndex].directPlayId, request, 12,
									1);
								requestSent = 1;
							} else {
								/* The sender did not answer: continue with the next packet that is here. */
								g_frontState.netRuntimeReliablePeerSlots[peerSlot].lastActivityMs =
									GetTickCount();
								missingSequence = firstMissingSequence;
								for (;;) {
									foundIndex = Net_FindQueuedSequencedPacket(
										queueIndex, missingSequence, useChannel0, useChannel2, peerSlot);
									if (foundIndex >= 0 && foundIndex <= 1024) {
										g_frontState.netRuntimeRecvScratchPacket =
											g_frontState.netRuntimeRecvQueue[foundIndex];
										Net_RemoveIncomingPacketAtIndex(foundIndex);
										if (useChannel0) {
											sprintf(debugText, "(ROOB %u) ", expectedSequence);
											g_frontState.netRuntimeReliablePeerSlots[peerSlot]
												.prevRecvSeqChannelA = missingSequence;
										} else if (useChannel2) {
											sprintf(debugText, "(ROOG %u) ", expectedSequence);
											g_frontState.netRuntimeReliablePeerSlots[peerSlot]
												.prevRecvSeqChannelB = missingSequence;
										} else {
											sprintf(debugText, "(ROOS %u) ", expectedSequence);
											g_frontState.netRuntimeReliablePeerSlots[peerSlot]
												.prevRecvSeqDefault = missingSequence;
										}
										++g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetCount;
										*outSenderId = g_frontState.netRuntimeRecvScratchPacket.directPlayId;
										*outPacketSize = g_frontState.netRuntimeRecvScratchPacket.payloadSize;
										return (int*)g_frontState.netRuntimeRecvScratchPacket.payload;
									}
									if (missingSequence == sequence) {
										if (useChannel0) {
											sprintf(debugText, "(ROOB %u) ", sequence);
											g_frontState.netRuntimeReliablePeerSlots[peerSlot]
												.prevRecvSeqChannelA = sequence;
										} else if (useChannel2) {
											sprintf(debugText, "(ROOG %u) ", sequence);
											g_frontState.netRuntimeReliablePeerSlots[peerSlot]
												.prevRecvSeqChannelB = sequence;
										} else {
											sprintf(debugText, "(ROOS %u) ", sequence);
											g_frontState.netRuntimeReliablePeerSlots[peerSlot]
												.prevRecvSeqDefault = sequence;
										}
										++g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetCount;
										g_frontState.netRuntimeRecvScratchPacket =
											g_frontState.netRuntimeRecvQueue[queueIndex];
										Net_RemoveIncomingPacketAtIndex(queueIndex);
										*outSenderId = g_frontState.netRuntimeRecvScratchPacket.directPlayId;
										*outPacketSize = g_frontState.netRuntimeRecvScratchPacket.payloadSize;
										return (int*)g_frontState.netRuntimeRecvScratchPacket.payload;
									}
									if (++missingSequence > 127) {
										missingSequence = 0;
									}
								}
							}
						}
					}
					if (++missingSequence > 127) {
						missingSequence = 0;
					}
				}
				if (missingCount <= 0) {
					g_frontState.netRuntimeRecvQueue[queueIndex].meta0 = 0;
					g_frontState.netRuntimeRecvQueue[queueIndex].aux = 0;
				} else if (requestSent == 1) {
					++g_frontState.netRuntimeRecvQueue[queueIndex].meta0;
					g_frontState.netRuntimeRecvQueue[queueIndex].aux = GetTickCount();
				}
			} else if (queueIndex == g_frontState.netRuntimeRecvQueueReadIndex) {
				if (Net_RemoveIncomingPacketAtIndex(queueIndex)) {
					++queueIndex;
					if (queueIndex >= 1024) {
						queueIndex = 0;
					}
				}
				--remaining;
				continue;
			}
			++queueIndex;
			if (queueIndex >= 1024) {
				queueIndex = 0;
			}
			--remaining;
			continue;
		}
		if (Net_RemoveIncomingPacketAtIndex(queueIndex)) {
			++queueIndex;
			if (queueIndex >= 1024) {
				queueIndex = 0;
			}
		}
		--remaining;
	}

	if (g_frontState.netRuntimeRecvQueueCount < 1023) {
		return NULL;
	}

	/* The queue is full: accept the first packet that waits for a missing one. */
	queueIndex = g_frontState.netRuntimeRecvQueueReadIndex;
	remaining = g_frontState.netRuntimeRecvQueueCount;
	while (remaining > 0) {
		if (g_frontState.netRuntimeRecvQueue[queueIndex].directPlayId == 0) {
			++queueIndex;
			if (queueIndex >= 1024) {
				queueIndex = 0;
			}
			--remaining;
			continue;
		}

		sequence = g_frontState.netRuntimeRecvQueue[queueIndex].sequenceByte;
		useChannel0 = g_frontState.netRuntimeRecvQueue[queueIndex].packetClass == 0;
		useChannel2 = g_frontState.netRuntimeRecvQueue[queueIndex].packetClass == 2;
		peerSlot = Net_AddSequence(g_frontState.netRuntimeRecvQueue[queueIndex].directPlayId);
		if (peerSlot < g_frontState.netSequenceCount && peerSlot < 40) {
			if (useChannel0) {
				expectedSequence = g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqChannelA + 1;
				if (expectedSequence > 127) {
					expectedSequence = 0;
				}
			} else if (useChannel2) {
				expectedSequence = g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqChannelB + 1;
				if (expectedSequence > 127) {
					expectedSequence = 0;
				}
			} else {
				expectedSequence = g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqDefault + 1;
				if (expectedSequence > 127) {
					expectedSequence = 0;
				}
			}
		}

		delta = sequence - expectedSequence;
		if (peerSlot < g_frontState.netSequenceCount && (delta < -27 || (delta >= 0 && delta < 100))) {
			if (g_frontState.netRuntimeRecvQueue[queueIndex].meta0 != 0) {
				if (useChannel0) {
					sprintf(debugText, "(ROOB %u) ", sequence);
					g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqChannelA = sequence;
				} else if (useChannel2) {
					sprintf(debugText, "(ROOG %u) ", sequence);
					g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqChannelB = sequence;
				} else {
					sprintf(debugText, "(ROOS %u) ", sequence);
					g_frontState.netRuntimeReliablePeerSlots[peerSlot].prevRecvSeqDefault = sequence;
				}
				++g_frontState.netRuntimeReliablePeerSlots[peerSlot].packetCount;
				g_frontState.netRuntimeRecvScratchPacket = g_frontState.netRuntimeRecvQueue[queueIndex];
				Net_RemoveIncomingPacketAtIndex(queueIndex);
				*outSenderId = g_frontState.netRuntimeRecvScratchPacket.directPlayId;
				*outPacketSize = g_frontState.netRuntimeRecvScratchPacket.payloadSize;
				return (int*)g_frontState.netRuntimeRecvScratchPacket.payload;
			}
			++queueIndex;
			if (queueIndex >= 1024) {
				queueIndex = 0;
			}
		} else {
			if (Net_RemoveIncomingPacketAtIndex(queueIndex)) {
				++queueIndex;
			}
			if (queueIndex >= 1024) {
				queueIndex = 0;
			}
		}
		--remaining;
	}
	return NULL;
}

// FUNCTION: XWA 0x52EF80
int* Net_WaitForAppPacket(int* outSenderId, unsigned int* outPacketSize, int timeoutSeconds) {
	uint32_t timeoutMs;
	uint32_t startTick;
	int senderId;
	unsigned int packetSize;
	int* packet;

	timeoutMs = timeoutSeconds * 1000;
	startTick = GetTickCount();
	while (1) {
		if (GetTickCount() - startTick > timeoutMs) {
			return NULL;
		}
		packet = Net_GetNextAppPacket(&senderId, &packetSize);
		if (packet != NULL) {
			break;
		}
	}
	*outSenderId = senderId;
	*outPacketSize = packetSize;
	return packet;
}

// FUNCTION: XWA 0x52CEE0
int Net_SendPacketAndFlush(int toPlayerId, const void* packet, unsigned int packetSize) {
	int wasBackBufferLocked;
	int result;
	uint32_t flushPacket;

	if (g_frontState.netDirectPlay == NULL) {
		return 1;
	}
	wasBackBufferLocked = g_frontState.backBufferLocked;
	FrontendDisplay_UnlockBackBuffer();
	result = Net_SendPacketInternal(toPlayerId, packet, packetSize);
	flushPacket = NET_PACKET_NOP;
	Net_SendPacketInternal(toPlayerId, &flushPacket, 4);
	if (wasBackBufferLocked) {
		g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	}
	return result;
}

// FUNCTION: XWA 0x52CF50
int Net_SendPacketInternal(int toPlayerId, const void* packet, unsigned int packetSize) {
	uint32_t packetType;
	uint8_t packetTypeByte;
	uint16_t packetHeader;
	int hasSizeTrailer;
	unsigned int peerSlot;
	NetSessionWirePacket wirePacket;
	uint8_t* wirePayload;
	unsigned int wireSize;
	HRESULT sendResult;
	char debugText[256];
	char errorText[80];

	sendResult = 0;
	packetType = *(const uint32_t*)packet;
	packetTypeByte = (uint8_t)(packetType & 0x7f);
	packetHeader = packetTypeByte;
	hasSizeTrailer = packetType < NET_PACKET_RESYNC_CHECKSUMS || packetType >= NET_PACKET_PROBE_REQUEST;

	if (toPlayerId == 0) {
		sprintf(debugText, "(SB %u) ", g_frontState.netRuntimeBroadcastSeqCounter);
		packetHeader |= (g_frontState.netRuntimeBroadcastSeqCounter & 0x7f) << 8;
		++g_frontState.netRuntimeBroadcastSeqCounter;
		if ((int)g_frontState.netRuntimeBroadcastSeqCounter > 127) {
			g_frontState.netRuntimeBroadcastSeqCounter = 0;
		}
		wirePacket.header = packetHeader;
		wirePayload = (uint8_t*)&wirePacket.payloadSize;
		wireSize = 2;
		if (hasSizeTrailer && NetSession_ExitStub(packetType) == 0) {
			wirePacket.payloadSize = (uint16_t)(packetSize - 4);
			wirePayload = wirePacket.payload;
			wireSize = 4;
		}
		memcpy(wirePayload, (const uint8_t*)packet + 4, packetSize - 4);
		wirePayload += packetSize - 4;
		wireSize += packetSize - 4;
		if (hasSizeTrailer) {
			if (g_frontState.netRuntimeBroadcastPendingPayload.pendingFlush) {
				*wirePayload = NET_PACKET_NOP;
				++wireSize;
				g_frontState.netRuntimeBroadcastPendingPayload.pendingFlush = 0;
			} else {
				memcpy(wirePayload, g_frontState.netRuntimeBroadcastPendingPayload.payload,
					   g_frontState.netRuntimeBroadcastPendingPayload.payloadLength);
				wireSize += g_frontState.netRuntimeBroadcastPendingPayload.payloadLength;
			}
		}
		g_frontState.netRuntimeBroadcastPendingPayload.payload[0] = packetTypeByte;
		memcpy(&g_frontState.netRuntimeBroadcastPendingPayload.payload[1], (const uint8_t*)packet + 4,
			   packetSize - 4);
		g_frontState.netRuntimeBroadcastPendingPayload.payloadLength = packetSize - 3;
	} else if (toPlayerId == g_frontState.netGroupDplayId) {
		sprintf(debugText, "(SG %u) ", g_frontState.netRuntimeBroadcastSeqCounter);
		packetHeader |= (g_frontState.netRuntimeGroupSeqCounter & 0x7f) << 8;
		packetHeader |= 0x8080;
		++g_frontState.netRuntimeGroupSeqCounter;
		if ((int)g_frontState.netRuntimeGroupSeqCounter > 127) {
			g_frontState.netRuntimeGroupSeqCounter = 0;
		}
		wirePacket.header = packetHeader;
		wirePayload = (uint8_t*)&wirePacket.payloadSize;
		wireSize = 2;
		if (hasSizeTrailer && NetSession_ExitStub(packetType) == 0) {
			wirePacket.payloadSize = (uint16_t)(packetSize - 4);
			wirePayload = wirePacket.payload;
			wireSize = 4;
		}
		memcpy(wirePayload, (const uint8_t*)packet + 4, packetSize - 4);
		wirePayload += packetSize - 4;
		wireSize += packetSize - 4;
		if (hasSizeTrailer) {
			if (g_frontState.netRuntimeGroupPendingPayload.pendingFlush) {
				*wirePayload = NET_PACKET_NOP;
				++wireSize;
				g_frontState.netRuntimeGroupPendingPayload.pendingFlush = 0;
			} else {
				memcpy(wirePayload, g_frontState.netRuntimeGroupPendingPayload.payload,
					   g_frontState.netRuntimeGroupPendingPayload.payloadLength);
				wireSize += g_frontState.netRuntimeGroupPendingPayload.payloadLength;
			}
		}
		g_frontState.netRuntimeGroupPendingPayload.payload[0] = packetTypeByte;
		memcpy(&g_frontState.netRuntimeGroupPendingPayload.payload[1], (const uint8_t*)packet + 4,
			   packetSize - 4);
		g_frontState.netRuntimeGroupPendingPayload.payloadLength = packetSize - 3;
	} else {
		peerSlot = Net_AddSequence(toPlayerId);
		if (peerSlot < g_frontState.netSequenceCount && peerSlot < 40) {
			sprintf(debugText, "(SS %u) ", g_frontState.netRuntimeReliablePeerSlots[peerSlot].sendSeq);
			packetHeader |= (g_frontState.netRuntimeReliablePeerSlots[peerSlot].sendSeq & 0x7f) << 8;
			++g_frontState.netRuntimeReliablePeerSlots[peerSlot].sendSeq;
			if (g_frontState.netRuntimeReliablePeerSlots[peerSlot].sendSeq > 127) {
				g_frontState.netRuntimeReliablePeerSlots[peerSlot].sendSeq = 0;
			}
		}
		packetHeader |= 0x8000;
		wirePacket.header = packetHeader;
		wirePayload = (uint8_t*)&wirePacket.payloadSize;
		wireSize = 2;
		if (hasSizeTrailer && NetSession_ExitStub(packetType) == 0) {
			wirePacket.payloadSize = (uint16_t)(packetSize - 4);
			wirePayload = wirePacket.payload;
			wireSize = 4;
		}
		memcpy(wirePayload, (const uint8_t*)packet + 4, packetSize - 4);
		wirePayload += packetSize - 4;
		wireSize += packetSize - 4;
		if (hasSizeTrailer) {
			memcpy(wirePayload, &g_frontState.netRuntimeReliablePeerSlots[peerSlot].lastPiggybackType,
				   g_frontState.netRuntimeReliablePeerSlots[peerSlot].piggybackLength);
			wireSize += g_frontState.netRuntimeReliablePeerSlots[peerSlot].piggybackLength;
		}
		g_frontState.netRuntimeReliablePeerSlots[peerSlot].lastPiggybackType = packetTypeByte;
		memcpy(g_frontState.netRuntimeReliablePeerSlots[peerSlot].piggybackPayload,
			   (const uint8_t*)packet + 4, packetSize - 4);
		g_frontState.netRuntimeReliablePeerSlots[peerSlot].piggybackLength = packetSize - 3;
	}

	if (toPlayerId != g_frontState.netRuntimeLocalPlayer.playerId) {
		memcpy(g_frontState.netRuntimeRecvHistory[g_frontState.netRuntimeRecvHistoryCount].payload, packet,
			   packetSize);
		g_frontState.netRuntimeRecvHistory[g_frontState.netRuntimeRecvHistoryCount].directPlayId = toPlayerId;
		g_frontState.netRuntimeRecvHistory[g_frontState.netRuntimeRecvHistoryCount].payloadSize = packetSize;
		g_frontState.netRuntimeRecvHistory[g_frontState.netRuntimeRecvHistoryCount].aux = 0;
		g_frontState.netRuntimeRecvHistory[g_frontState.netRuntimeRecvHistoryCount].meta0 = 0;
		if (toPlayerId == 0) {
			g_frontState.netRuntimeRecvHistory[g_frontState.netRuntimeRecvHistoryCount].packetClass = 0;
		} else if (toPlayerId == g_frontState.netGroupDplayId) {
			g_frontState.netRuntimeRecvHistory[g_frontState.netRuntimeRecvHistoryCount].packetClass = 2;
		} else {
			g_frontState.netRuntimeRecvHistory[g_frontState.netRuntimeRecvHistoryCount].packetClass = 1;
		}
		packetHeader = wirePacket.header;
		g_frontState.netRuntimeRecvHistory[g_frontState.netRuntimeRecvHistoryCount].sequenceByte =
			(packetHeader >> 8) & 0x7f;
		++g_frontState.netRuntimeRecvHistoryCount;
		if (g_frontState.netRuntimeRecvHistoryCount >= 128) {
			g_frontState.netRuntimeRecvHistoryCount = 0;
		}
	}

	if ((toPlayerId == g_frontState.netRuntimeLocalPlayer.playerId || toPlayerId == 0 ||
		 g_frontState.netDirectPlay == NULL || toPlayerId == g_frontState.netGroupDplayId) &&
		g_frontState.netRuntimeRecvQueueCount < 1024) {
		memcpy(g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].payload, packet,
			   packetSize);
		g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].directPlayId =
			g_frontState.netRuntimeLocalPlayer.playerId;
		g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].payloadSize = packetSize;
		g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].aux = 0;
		g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].meta0 = 0;
		g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].queuedFlag = 0;
		peerSlot = Net_AddSequence(g_frontState.netRuntimeLocalPlayer.playerId);
		if (toPlayerId == 0) {
			g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].packetClass = 0;
			if (peerSlot < g_frontState.netSequenceCount && peerSlot < 40) {
				g_frontState.netRuntimeReliablePeerSlots[peerSlot].recvSeqChannelA =
					(packetHeader >> 8) & 0x7f;
			}
		} else if (toPlayerId == g_frontState.netGroupDplayId) {
			g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].packetClass = 2;
			if (peerSlot < g_frontState.netSequenceCount && peerSlot < 40) {
				g_frontState.netRuntimeReliablePeerSlots[peerSlot].recvSeqChannelB =
					(packetHeader >> 8) & 0x7f;
			}
		} else {
			g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].packetClass = 1;
			if (peerSlot < g_frontState.netSequenceCount && peerSlot < 40) {
				g_frontState.netRuntimeReliablePeerSlots[peerSlot].recvSeqDefault =
					(packetHeader >> 8) & 0x7f;
			}
		}
		g_frontState.netRuntimeRecvQueue[g_frontState.netRuntimeRecvQueueWriteIndex].sequenceByte =
			(wirePacket.header >> 8) & 0x7f;
		++g_frontState.netRuntimeRecvQueueCount;
		++g_frontState.netRuntimeRecvQueueWriteIndex;
		if (g_frontState.netRuntimeRecvQueueWriteIndex >= 1024) {
			g_frontState.netRuntimeRecvQueueWriteIndex = 0;
		}
	}

	if (g_frontState.netDirectPlay == NULL) {
		return 1;
	}
	if (toPlayerId != g_frontState.netRuntimeLocalPlayer.playerId) {
		sendResult = g_frontState.netDirectPlay->lpVtbl->Send(g_frontState.netDirectPlay,
															  g_frontState.netRuntimeLocalPlayer.playerId,
															  toPlayerId, 0, &wirePacket, wireSize);
	}
	if (sendResult != 0) {
		sprintf(errorText, "Send Returned: %-8x\n", (unsigned int)sendResult);
	}
	return sendResult == 0;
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
#ifdef XWA_MODERN
	(void)appGuid;
	(void)outSessions;
	(void)maxSessions;
	(void)networkType;
	/* The port cannot search for sessions yet. */
	return 0;
#else
	int wasBackBufferLocked;
	const GUID* serviceProviderGuid;
	DPSESSIONDESC2 sessionDesc;
	char errorText[256];

	wasBackBufferLocked = g_frontState.backBufferLocked;
	FrontendDisplay_UnlockBackBuffer();
	if (g_frontState.netDirectPlay == NULL) {
		serviceProviderGuid = Net_GetDirectPlayServiceProviderGuid(networkType);
		if (serviceProviderGuid == NULL) {
			if (wasBackBufferLocked) {
				g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
			}
			return 0;
		}
		if (DirectPlayCreate(serviceProviderGuid, &g_frontState.netTempDirectPlay, NULL) != 0) {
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
			return 0;
		}
		g_frontState.netTempDirectPlay->lpVtbl->QueryInterface(
			g_frontState.netTempDirectPlay, &IID_IDirectPlay4A, (void**)&g_frontState.netDirectPlay);
		g_frontState.netTempDirectPlay->lpVtbl->Release(g_frontState.netTempDirectPlay);
		g_frontState.netTempDirectPlay = NULL;
	}

	g_netEnumSessionCapacity = maxSessions;
	g_netEnumSessionCount = 0;
	memset(&sessionDesc, 0, sizeof(sessionDesc));
	sessionDesc.dwSize = sizeof(sessionDesc);
	sessionDesc.guidApplication = appGuid;
	g_frontState.netDirectPlay->lpVtbl->EnumSessions(g_frontState.netDirectPlay, &sessionDesc, 0,
													 Net_EnumerateAppSessionsCallback, outSessions,
													 DPENUMSESSIONS_AVAILABLE);
	g_frontState.netDirectPlay->lpVtbl->Release(g_frontState.netDirectPlay);
	g_frontState.netDirectPlay = NULL;
	if (wasBackBufferLocked) {
		g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	}
	qsort(outSessions, g_netEnumSessionCount, sizeof(NetSessionEnumEntry),
		  (int (*)(const void*, const void*))Net_CompareSessionEnumEntriesByName);
	return g_netEnumSessionCount;
#endif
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
void Net_ClearPlayerReadyFlagWithLockGuard(int playerId) {
	int wasBackBufferLocked;

	if (g_frontState.netDirectPlay != NULL) {
		wasBackBufferLocked = g_frontState.backBufferLocked;
		FrontendDisplay_UnlockBackBuffer();
		Net_ClearPlayerReadyFlag(playerId);
		if (wasBackBufferLocked) {
			g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
		}
	}
}

// FUNCTION: XWA 0x52F550
int NetSession_CompactReliablePeerSlotsForRoster(void) {
	int playerCount;
	NetPlayerInfo* players;
	int slotIndex;
	int playerIndex;
	int nextSlotIndex;

	players = Net_GetPlayerRoster(&playerCount);
	for (slotIndex = 0; slotIndex < (int)g_frontState.netSequenceCount; ++slotIndex) {
		for (playerIndex = 0; playerIndex < playerCount; ++playerIndex) {
			if (g_frontState.netRuntimeReliablePeerSlots[slotIndex].directPlayId ==
				players[playerIndex].playerId) {
				break;
			}
		}
		if (playerIndex >= playerCount && g_frontState.netRuntimeReliablePeerSlots[slotIndex].directPlayId !=
											  g_frontState.netGroupDplayId) {
			g_frontState.netRuntimeReliablePeerSlots[slotIndex].directPlayId = 0;
			g_frontState.netRuntimeReliablePeerSlots[slotIndex].prevRecvSeqDefault = 127;
			g_frontState.netRuntimeReliablePeerSlots[slotIndex].prevRecvSeqChannelA = 127;
			g_frontState.netRuntimeReliablePeerSlots[slotIndex].prevRecvSeqChannelB = 127;
			g_frontState.netRuntimeReliablePeerSlots[slotIndex].recvSeqDefault = 127;
			g_frontState.netRuntimeReliablePeerSlots[slotIndex].recvSeqChannelA = 127;
			g_frontState.netRuntimeReliablePeerSlots[slotIndex].recvSeqChannelB = 127;
			g_frontState.netRuntimeReliablePeerSlots[slotIndex].sendSeq = 0;
			g_frontState.netRuntimeReliablePeerSlots[slotIndex].lastPiggybackType = NET_PACKET_NOP;
			g_frontState.netRuntimeReliablePeerSlots[slotIndex].piggybackLength = 1;
			g_frontState.netRuntimeReliablePeerSlots[slotIndex].lastActivityMs = 0;
			g_frontState.netRuntimeReliablePeerSlots[slotIndex].lastKeepaliveMs = 0;
			g_frontState.netRuntimeReliablePeerSlots[slotIndex].packetCount = 0;
			g_frontState.netRuntimeReliablePeerSlots[slotIndex].packetDropCount = 0;
			g_frontState.netRuntimeReliablePeerSlots[slotIndex].packetRetryCount = 0;
		}
	}

	for (slotIndex = 0; slotIndex < (int)g_frontState.netSequenceCount - 1; ++slotIndex) {
		if (g_frontState.netRuntimeReliablePeerSlots[slotIndex].directPlayId == 0) {
			for (nextSlotIndex = slotIndex + 1; nextSlotIndex < (int)g_frontState.netSequenceCount;
				 ++nextSlotIndex) {
				if (g_frontState.netRuntimeReliablePeerSlots[nextSlotIndex].directPlayId != 0) {
					memcpy(&g_frontState.netRuntimeReliablePeerSlots[slotIndex],
						   &g_frontState.netRuntimeReliablePeerSlots[nextSlotIndex],
						   sizeof(NetReliablePeerSlot));
					g_frontState.netRuntimeReliablePeerSlots[nextSlotIndex].directPlayId = 0;
					g_frontState.netRuntimeReliablePeerSlots[nextSlotIndex].prevRecvSeqDefault = 127;
					g_frontState.netRuntimeReliablePeerSlots[nextSlotIndex].prevRecvSeqChannelA = 127;
					g_frontState.netRuntimeReliablePeerSlots[nextSlotIndex].prevRecvSeqChannelB = 127;
					g_frontState.netRuntimeReliablePeerSlots[nextSlotIndex].recvSeqDefault = 127;
					g_frontState.netRuntimeReliablePeerSlots[nextSlotIndex].recvSeqChannelA = 127;
					g_frontState.netRuntimeReliablePeerSlots[nextSlotIndex].recvSeqChannelB = 127;
					g_frontState.netRuntimeReliablePeerSlots[nextSlotIndex].sendSeq = 0;
					g_frontState.netRuntimeReliablePeerSlots[nextSlotIndex].lastPiggybackType =
						NET_PACKET_NOP;
					g_frontState.netRuntimeReliablePeerSlots[nextSlotIndex].piggybackLength = 1;
					g_frontState.netRuntimeReliablePeerSlots[nextSlotIndex].lastActivityMs = 0;
					g_frontState.netRuntimeReliablePeerSlots[nextSlotIndex].lastKeepaliveMs = 0;
					g_frontState.netRuntimeReliablePeerSlots[nextSlotIndex].packetCount = 0;
					g_frontState.netRuntimeReliablePeerSlots[nextSlotIndex].packetDropCount = 0;
					g_frontState.netRuntimeReliablePeerSlots[nextSlotIndex].packetRetryCount = 0;
					break;
				}
			}
		}
	}

	g_frontState.netSequenceCount = 0;
	for (slotIndex = 0; slotIndex < 40; ++slotIndex) {
		if (g_frontState.netRuntimeReliablePeerSlots[slotIndex].directPlayId != 0) {
			++g_frontState.netSequenceCount;
		}
	}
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
	int wasBackBufferLocked;

	if (g_frontState.netDirectPlay == NULL) {
		return 0;
	}
	wasBackBufferLocked = g_frontState.backBufferLocked;
	FrontendDisplay_UnlockBackBuffer();
	g_frontState.netPlayerCount = 1;
	Net_RefreshPlayerRoster();
	if (wasBackBufferLocked) {
		g_drawSurfacePtr = FrontendDisplay_LockBackBuffer();
	}
	return 1;
}
