#ifndef XWA_RUNTIME_NET_FLIGHT_NETWORK_H
#define XWA_RUNTIME_NET_FLIGHT_NETWORK_H

/* The network work before and during a multiplayer flight. */

#ifdef __cplusplus
extern "C" {
#endif

/* The host went back to the mission setup. The value is also the flight result
 * that opens the mission setup. */
enum { XWA_FLIGHT_NETWORK_SETUP = 3 };

/* The players leave the briefing at different times. These wait until all have
 * left it, and the clients have the host's player list. They replace the
 * waiting loops of NetSession_InitGameSession @ 0x49AFC0, which calls
 * XwaFlightNetwork_BeginSession. Then call XwaFlightNetwork_Session on each
 * frame. It returns XWA_NETWORK_PENDING while it waits, then 1. If the flight
 * can't start, it returns 0 or XWA_FLIGHT_NETWORK_SETUP. */
int XwaFlightNetwork_BeginSession(int in_progress);
int XwaFlightNetwork_Session(void);

/* Before the first frame, the players send each other their options and
 * taunts, then all of them start at the same time. These replace the waiting
 * loops of FlightNet_SyncPlayerOptionsAndTaunts @ 0x4EB090 and
 * FlightNet_WaitForMissionStart @ 0x4EBA20, which call XwaFlightNetwork_Options
 * and XwaFlightNetwork_BeginStart. Call XwaFlightNetwork_Options and
 * XwaFlightNetwork_Start on each frame. They return XWA_NETWORK_PENDING while
 * they wait, then 1, or 0 if the flight can't start. As in the original, they
 * fail when no packet arrives for 60 seconds. */
int XwaFlightNetwork_Options(void);
int XwaFlightNetwork_BeginStart(void);
int XwaFlightNetwork_Start(void);

#ifdef __cplusplus
}
#endif

#endif
