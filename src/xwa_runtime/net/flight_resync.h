#ifndef XWA_RUNTIME_NET_FLIGHT_RESYNC_H
#define XWA_RUNTIME_NET_FLIGHT_RESYNC_H

/* Repairs the confirmed world of a client that is different from the host's.
 * It replaces FlightNet_SendWorldStateResyncToPlayer @ 0x4EDE30 and
 * FlightSync_ReplayResyncMessages @ 0x4F91C0.
 *
 * Each computer keeps a copy of its last compared world, and a client also
 * keeps the world messages that came after it. When the checksums are
 * different:
 *   1. The client sends one checksum for each piece of its copy.
 *   2. The host sends the pieces of its own copy that are different.
 *   3. The client puts them into its copy and goes back to this world. Then it
 *      runs the kept messages again until it is back at the current time.
 * Everybody continues to fly during the transfer, also the client. The
 * original stops the flight for all players.
 *
 * Pieces: each object slot with its records is one piece, and the rest of the
 * image is cut into blocks. The original cuts the whole image into 125 blocks,
 * and first sends a map of all objects, so that the blocks of both computers
 * have the same content.
 *
 * Packets:
 *   client: NET_PACKET_RESYNC_CHECKSUMS: u32 type, i32 tick, u16 first piece, u16 number of pieces, then one
 *     u32 per piece
 *   host: NET_PACKET_RESYNC_CHUNK: u32 type, i32 tick, u32 offset, then the next bytes of the data. The data
 *     has for each different piece: u16 piece, u16 size, the bytes
 *   client: NET_PACKET_RESYNC_CHUNK_ACK: u32 type, i32 tick, u32 number of bytes that arrived
 *   host, after the data: NET_PACKET_RESYNC_APPLY: u32 type, i32 tick, u32 size and u32 checksum of the
 *     data, u32 number of pieces, then the layout of the host's copy (XwaFlightWorldImage) and its checksums
 */

#include "xwa_runtime/net/flight_checksum.h"
#include "xwa_runtime/net/flight_packets.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Call it when the clocks start. */
void XwaFlightResync_Begin(void);
/* Frees the memory. */
void XwaFlightResync_End(void);

/* Call it for each compared world, with its checksums. Copies the world. */
void XwaFlightResync_WorldCompared(int tick, const XwaFlightWorldImage* image, const uint32_t* checksums);
/* Client: call it when the host's checksums of this world are different. */
void XwaFlightResync_Request(int tick);

/* Client: keeps a world message that arrived. */
void XwaFlightResync_KeepMessage(const XwaFlightWorldMessage* message);
/* Client: after a repair, writes the next message that must run again. Returns
 * 0 if there is none. */
int XwaFlightResync_NextMessage(XwaFlightWorldMessage* message);

void XwaFlightResync_HandlePacket(int player, const uint32_t* packet, int size);
/* Host: sends the next packets of a repair. Call it once per frame. */
void XwaFlightResync_Send(void);

#ifdef __cplusplus
}
#endif

#endif
