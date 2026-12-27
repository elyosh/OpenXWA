#ifndef XWA_RUNTIME_NET_NETWORK_BROWSER_H
#define XWA_RUNTIME_NET_NETWORK_BROWSER_H

/* The list of games of the join screen. The original asks the computers of the
 * local network, then each host. The port gets the list and the details of all
 * games from the lobby server. */

#include "xwa/net/frontend_net.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Asks the lobby server for a new list. */
void XwaNetworkBrowser_Refresh(void);
/* The join screen calls this on each frame, with `opened` set on the first
 * one. It refreshes the list every 10 seconds. Returns 1 when a new list has
 * arrived. */
int XwaNetworkBrowser_Update(int opened);
/* Writes the games into `list`, sorted as in the original, and returns their
 * number. `selected` keeps its game, and becomes -1 when that game is gone. */
int XwaNetworkBrowser_ReadList(FrontendNetSessionEntry* list, int capacity, int* selected);
/* The version of OpenXWA that a game needs, for a game that has another version than this one. "???" when it
 * isn't known. */
const char* XwaNetworkBrowser_GameVersion(const NetSessionGuid* session);
/* Loads the players, the mission and its description for the panels below the
 * list. Returns 0 when the game is gone. */
int XwaNetworkBrowser_ShowGame(const NetSessionGuid* session);

#ifdef __cplusplus
}
#endif

#endif
