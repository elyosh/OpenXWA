#ifndef XWA_RUNTIME_NET_FLIGHT_CHECKSUM_H
#define XWA_RUNTIME_NET_FLIGHT_CHECKSUM_H

/* Compares the confirmed worlds of the computers in a multiplayer flight. It
 * replaces Flight_ChecksumWorldState @ 0x4F5C10 and the packets sent by
 * FlightSync_ApplyWorldMessagePacket @ 0x4F8A40.
 *
 * Every XWA_FLIGHT_CHECKSUM_TICKS each computer calculates one checksum for
 * each part of its saved world. The host sends its checksums to all players,
 * and each client sends its own to the host. A difference is only written to
 * the log, with the names of the parts.
 *
 * Packet (NET_PACKET_SERVER_CHECKSUM from the host, NET_PACKET_WORLD_CHECKSUM from a client):
 *   u32 type, i32 tick, then one u32 per part */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* About 2 seconds. A multiple of XWA_FLIGHT_WORLD_TICKS. */
enum { XWA_FLIGHT_CHECKSUM_TICKS = 472 };

/* Call it when the clocks start. */
void XwaFlightChecksum_Begin(void);
/* Call it each time the confirmed world is saved. */
void XwaFlightChecksum_WorldSaved(void);
/* Reads the checksums of another player. */
void XwaFlightChecksum_HandlePacket(int player, const uint32_t* packet, int size);
/* The number of checksums compared since the start of the flight, and how many
 * of them were different. */
void XwaFlightChecksum_Counts(int* compared, int* different);

#ifdef __cplusplus
}
#endif

#endif
