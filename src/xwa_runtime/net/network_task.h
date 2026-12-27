#ifndef XWA_RUNTIME_NET_NETWORK_TASK_H
#define XWA_RUNTIME_NET_NETWORK_TASK_H

/* The parts of the multiplayer screens that connect to other players. */

#include "aeron/compat/dplay_directory.h"
#include "xwa/net/net_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Creates the hosted game. The host screen calls it on each frame: it draws
 * the screen and returns XWA_NETWORK_PENDING until the game is in the lobby's
 * list (1), or until the connection failed or the player cancelled (0). */
int XwaNetworkTask_Host(void);
/* Starts to join a game of the list. Then the access screen calls
 * XwaNetworkTask_UpdateJoin on each frame. It returns XWA_NETWORK_PENDING while
 * it connects, 1 when the host's answer can be read, and 0 when the player goes
 * back to the list. */
void XwaNetworkTask_BeginJoin(const NetSessionGuid* session);
int XwaNetworkTask_UpdateJoin(void);
/* The host refused the password. Asks for another one, and UpdateJoin then
 * connects again. */
void XwaNetworkTask_AskPassword(void);
/* Tells the player that the host chose a mission that this computer doesn't
 * have. */
void XwaNetworkTask_ShowMissingMission(void);
/* Tells the player why a connection failed. */
void XwaNetworkTask_ShowError(AeronDplayDirectoryError error);

#ifdef __cplusplus
}
#endif

#endif
