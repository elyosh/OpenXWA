#ifndef XWA_RUNTIME_NET_NETWORK_SESSION_H
#define XWA_RUNTIME_NET_NETWORK_SESSION_H

/* The connection of a multiplayer game. It replaces Net_StartNetworkSession
 * @ 0x52B3A0, which waits inside the call: here each frame does a part of the
 * work. The players find each other through aeron's lobby directory. */

#include "aeron/compat/dplay_directory.h"
#include "xwa/net/net.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The connection needs more frames. */
enum { XWA_NETWORK_PENDING = -1 };

typedef enum XwaNetworkSessionState {
	XWA_NETWORK_SESSION_IDLE,
	XWA_NETWORK_SESSION_PENDING,
	/* The player asked to join, and the host hasn't answered yet. */
	XWA_NETWORK_SESSION_ADMISSION,
	XWA_NETWORK_SESSION_ESTABLISHED,
	XWA_NETWORK_SESSION_FAILED
} XwaNetworkSessionState;

typedef struct XwaNetworkSessionStatus {
	XwaNetworkSessionState state;
	AeronDplayDirectoryError error;
} XwaNetworkSessionStatus;

/* The version of OpenXWA. All players of a game must have the same one. */
void XwaNetworkSession_GameVersion(char* out, size_t capacity);
/* Gives the lobby server's address to aeron. */
AeronDplayDirectoryError XwaNetworkSession_Configure(void);
/* These close the previous session and start a new one. Then call
 * XwaNetworkSession_Tick on each frame. It returns XWA_NETWORK_PENDING until
 * the connection works (1) or failed (0). */
int XwaNetworkSession_BeginHost(const char* info, const char* player, const char* name);
int XwaNetworkSession_BeginJoin(const char* info, const char* player, const GUID* room);
int XwaNetworkSession_Tick(void);
XwaNetworkSessionStatus XwaNetworkSession_GetStatus(void);
/* Returns 1 while Tick reads the packets itself. */
int XwaNetworkSession_IsConnecting(void);
/* Call after the game's work of each frame: time limits, the end of a close,
 * and the room's details in the lobby. */
void XwaNetworkSession_Service(void);
void XwaNetworkSession_Leave(void);
/* The recovered close function calls this first. */
void XwaNetworkSession_OnClose(void);
/* Returns 1 if the packet that admits `player` is valid. */
int XwaNetworkSession_Admission(int sender, int player);
/* The host refused the player. */
void XwaNetworkSession_Reject(void);
/* The connection to the host broke. The frontend's own code handles it after
 * the player has joined. */
void XwaNetworkSession_HostLost(void);
int XwaNetworkSession_IsLost(void);
void XwaNetworkSession_BeginFlight(void);
void XwaNetworkSession_EndFlight(void);
void XwaNetworkSession_Shutdown(void);
/* Copies the names of a name change message. Returns 0 if a name isn't
 * terminated. */
int XwaNetworkSession_CopyPlayerNames(const NetPlayerNameMessage* message, char* short_name,
									  size_t short_capacity, char* long_name, size_t long_capacity);

#ifdef __cplusplus
}
#endif

#endif
