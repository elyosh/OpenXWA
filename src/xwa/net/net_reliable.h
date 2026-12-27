#ifndef XWA_NET_NET_RELIABLE_H
#define XWA_NET_NET_RELIABLE_H

#include "xwa/net/net_types.h"

#ifdef __cplusplus
extern "C" {
#endif

extern int g_netRecvQueueWriteIndex;
extern int g_netRecvQueueReadIndex;
extern int g_netRecvQueueCount;
extern NetQueuedPacket g_netSessionRecvQueue[1024];
extern int g_netLastDeliveredRecvSequence;

int NetReliable_IsDuplicateRecvSequence(int directPlayId, int sequence, int channelA, int channelB);
int NetReliable_FindQueuedRecvPacket(int unused, int remoteSeq, int wantType0, int wantType2, int peerSlot);
int NetReliable_RemoveQueuedPacket(unsigned int queueIndex);
unsigned int NetReliable_FindOrCreatePeerSlot(int directPlayId);
void NetReliable_ResetRecvQueueState(void);
int NetReliable_GetPeerPacketDropCountByDpid(int directPlayId);
int NetReliable_CompactLocalReceiveQueue(void);

#ifdef __cplusplus
}
#endif

#endif
