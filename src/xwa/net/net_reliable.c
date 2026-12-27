#include "xwa/net/net_reliable.h"

#include "xwa/net/net_packets.h"
#include "xwa/net/net_session.h"
#include "xwa/util/time.h"
#ifdef XWA_MODERN
#include "xwa_runtime/net/network_packets.h"
#endif

#include <string.h>

// GLOBAL: XWA 0x749AA4
int g_netRecvQueueWriteIndex;
// GLOBAL: XWA 0x749AA8
int g_netRecvQueueReadIndex;
// GLOBAL: XWA 0x749AAC
int g_netRecvQueueCount;
// GLOBAL: XWA 0x694280
NetQueuedPacket g_netSessionRecvQueue[1024];
// GLOBAL: XWA 0x749A94
int g_netLastDeliveredRecvSequence;

// FUNCTION: XWA 0x49E610
int NetReliable_IsDuplicateRecvSequence(int directPlayId, int sequence, int channelA, int channelB) {
	uint32_t savedSlotCount;
	unsigned int slot;
	int recvSeq;
	int delta;

	savedSlotCount = g_netSession.reliablePeerSlotCount;
	slot = NetReliable_FindOrCreatePeerSlot(directPlayId);
	if (savedSlotCount != g_netSession.reliablePeerSlotCount || slot >= 40u) {
		return 0;
	}

	if (channelA) {
		recvSeq = g_netSession.reliablePeerSlots[slot].recvSeqChannelA;
	} else if (channelB) {
		recvSeq = g_netSession.reliablePeerSlots[slot].recvSeqChannelB;
	} else {
		recvSeq = g_netSession.reliablePeerSlots[slot].recvSeqDefault;
	}

	delta = sequence - recvSeq;
	if (delta >= -64 && (delta <= 0 || delta >= 64)) {
		return 1;
	}

	if (channelA) {
		g_netSession.reliablePeerSlots[slot].recvSeqChannelA = sequence;
	} else if (channelB) {
		g_netSession.reliablePeerSlots[slot].recvSeqChannelB = sequence;
	} else {
		g_netSession.reliablePeerSlots[slot].recvSeqDefault = sequence;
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
			while (slot < g_netSession.reliablePeerSlotCount) {
				if (g_netSession.reliablePeerSlots[slot].directPlayId == packet->directPlayId) {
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

// FUNCTION: XWA 0x49E890
unsigned int NetReliable_FindOrCreatePeerSlot(int directPlayId) {
	unsigned int slot;

	for (slot = 0; slot < g_netSession.reliablePeerSlotCount; ++slot) {
		if (g_netSession.reliablePeerSlots[slot].directPlayId == directPlayId) {
			return slot;
		}
	}

	if (slot == g_netSession.reliablePeerSlotCount && slot < 40u) {
		g_netSession.reliablePeerSlots[slot].directPlayId = directPlayId;
		g_netSession.reliablePeerSlots[slot].prevRecvSeqDefault = 127;
		g_netSession.reliablePeerSlots[slot].prevRecvSeqChannelA = 127;
		g_netSession.reliablePeerSlots[slot].prevRecvSeqChannelB = 127;
		g_netSession.reliablePeerSlots[slot].recvSeqDefault = 127;
		g_netSession.reliablePeerSlots[slot].recvSeqChannelA = 127;
		g_netSession.reliablePeerSlots[slot].recvSeqChannelB = 127;
		g_netSession.reliablePeerSlots[slot].sendSeq = 0;
		g_netSession.reliablePeerSlots[slot].lastPiggybackType = NET_PACKET_NOP;
		g_netSession.reliablePeerSlots[slot].piggybackLength = 1;
		g_netSession.reliablePeerSlots[slot].lastActivityMs = timeGetTime();
		g_netSession.reliablePeerSlots[slot].packetCount = 0;
		g_netSession.reliablePeerSlots[slot].packetDropCount = 0;
		++g_netSession.reliablePeerSlotCount;
	}

	return slot;
}

// FUNCTION: XWA 0x49E950
void NetReliable_ResetRecvQueueState(void) {
	uint32_t slot;

	g_netRecvQueueReadIndex = g_netRecvQueueWriteIndex;
	g_netRecvQueueCount = 0;

	for (slot = 0; slot < g_netSession.reliablePeerSlotCount; ++slot) {
		NetReliablePeerSlot* peer;

		peer = &g_netSession.reliablePeerSlots[slot];
		peer->prevRecvSeqDefault = peer->recvSeqDefault;
		peer->prevRecvSeqChannelA = peer->recvSeqChannelA;
		peer->prevRecvSeqChannelB = peer->recvSeqChannelB;
		peer->lastActivityMs = timeGetTime();
	}
}

// FUNCTION: XWA 0x49E9B0
int NetReliable_GetPeerPacketDropCountByDpid(int directPlayId) {
	uint32_t slot;

	if (g_netSession.reliablePeerSlotCount == 0) {
		return -1;
	}

	for (slot = 0; slot < g_netSession.reliablePeerSlotCount; ++slot) {
		if (g_netSession.reliablePeerSlots[slot].directPlayId == directPlayId) {
			return g_netSession.reliablePeerSlots[slot].packetDropCount;
		}
	}

	return -1;
}

// FUNCTION: XWA 0x49E9F0
int NetReliable_CompactLocalReceiveQueue(void) {
	unsigned int dstIndex;
	unsigned int srcIndex;
	unsigned int keptCount;
	unsigned int slot;

#ifdef XWA_MODERN
	XwaNetworkPackets_LogLoss(XWA_NETWORK_LOSS_QUEUE_FULL, 0);
#endif
	dstIndex = (unsigned int)g_netRecvQueueReadIndex;
	srcIndex = (unsigned int)g_netRecvQueueReadIndex;
	keptCount = 0;

	while (g_netRecvQueueCount > 0) {
		if (g_netSessionRecvQueue[srcIndex].directPlayId == 0 ||
			g_netSessionRecvQueue[srcIndex].directPlayId == g_netSession.hostDplayId) {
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

	for (slot = 0; slot < g_netSession.reliablePeerSlotCount; ++slot) {
		if (g_netSession.reliablePeerSlots[slot].directPlayId != g_netSession.hostDplayId) {
			g_netSession.reliablePeerSlots[slot].prevRecvSeqDefault =
				g_netSession.reliablePeerSlots[slot].recvSeqDefault;
			g_netSession.reliablePeerSlots[slot].prevRecvSeqChannelA =
				g_netSession.reliablePeerSlots[slot].recvSeqChannelA;
			g_netSession.reliablePeerSlots[slot].prevRecvSeqChannelB =
				g_netSession.reliablePeerSlots[slot].recvSeqChannelB;
			g_netSession.reliablePeerSlots[slot].lastActivityMs = timeGetTime();
		}
	}

	return 1;
}
