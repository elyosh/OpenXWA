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

#ifdef __cplusplus
}
#endif

#endif
