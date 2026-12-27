#ifndef XWA_RUNTIME_NET_FLIGHT_DATA_H
#define XWA_RUNTIME_NET_FLIGHT_DATA_H

/* Checks before a multiplayer flight that a client has the same mission and
 * the same models as the host. The list of games can't compare them: a mod has
 * some gigabytes of models. A flight only loads the models of its mission, so
 * they are compared after loading.
 *
 * The host sends its checksums in packets of the type
 * NET_PACKET_DATA_CHECKSUMS, before the options of all players:
 *   u32 type, u32 checksum of the mission, u32 number of models in this packet,
 *   then u32 object type and u32 checksum for each model.
 * A client that has a difference leaves before the first step of the flight,
 * and the others start without it. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Call after the flight has loaded the mission and the mod's values for its
 * flight groups, and before it changes them. In a game with one player, it only
 * clears the result of the last check. */
void XwaFlightData_ReadMission(const char* missionPath);

/* Host: sends the checksums to all players. */
void XwaFlightData_Send(void);
/* Client: compares the checksums in the packet with those of this computer. */
void XwaFlightData_HandlePacket(const uint32_t* packet, int size);

/* Returns 1 when the last check found a difference. */
int XwaFlightData_IsDifferent(void);
/* Tells the player what is different, once. Call it when the menus are back. */
void XwaFlightData_ShowDifference(void);

#ifdef __cplusplus
}
#endif

#endif
