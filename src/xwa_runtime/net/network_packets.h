#ifndef XWA_RUNTIME_NET_NETWORK_PACKETS_H
#define XWA_RUNTIME_NET_NETWORK_PACKETS_H

/* Checks of the packets that other computers send. The original trusts them
 * all. A wrong packet is dropped before the recovered code reads it. */

#include "xwa/assets/ui_string.h"
#include "xwa/net/net_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The highest pilot rating that has a name. */
enum { XWA_NETWORK_MAX_RATING = STR_JEDI_MASTER5_ABR - STR_TARGET_DRONE_ABR };

typedef enum XwaNetworkLoss {
	XWA_NETWORK_LOSS_OVERDUE, /* a packet is missing, and the sender didn't send it again */
	XWA_NETWORK_LOSS_SKIPPED, /* the game stopped waiting for a missing packet */
	XWA_NETWORK_LOSS_QUEUE_FULL
} XwaNetworkLoss;

/* Logs each kind of loss at most once per second. `player_id` is the DirectPlay
 * id of the sender, or 0 if the queue is full. */
void XwaNetworkPackets_LogLoss(XwaNetworkLoss loss, int player_id);

/* Returns 1 if the sizes in a packet from DirectPlay are right. */
int XwaNetworkPackets_CheckWire(const NetSessionWirePacket* wire, uint32_t size);
/* Returns 1 if FrontendNet_ProcessNetworkPackets can use the packet: it has a
 * known type, the right size, and valid numbers where the game uses them as an
 * index. It ends the texts that have no terminator, and replaces the ratings
 * that don't exist. The sender is only checked for the state of the game and
 * for the admission of a player: only the host sends these. */
int XwaNetworkPackets_CheckFrontend(int sender, void* packet, unsigned int size);
/* Returns 1 for the folders that a multiplayer game can use. */
int XwaNetworkPackets_CheckDirectory(int directory);
/* Returns 1 if this computer has the mission that the host chose. */
int XwaNetworkPackets_HasMission(void);

#ifdef __cplusplus
}
#endif

#endif
