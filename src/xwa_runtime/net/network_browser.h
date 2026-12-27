#ifndef XWA_RUNTIME_NET_NETWORK_BROWSER_H
#define XWA_RUNTIME_NET_NETWORK_BROWSER_H

/* The list of games of the join screen. The original asks the computers of the
 * local network, then each host. The port gets the list and the details of all
 * games from the lobby server. */

#include "xwa/frontend/frontend_rect.h"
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
/* Draws the titles of the columns, and a line of the list with the mod of the game. The original has the time
 * of the last answer of the host in place of the mod. */
void XwaNetworkBrowser_DrawTitles(const FrontendRect* rect);
void XwaNetworkBrowser_DrawGame(const FrontendNetSessionEntry* game, const FrontendRect* rect, int color);
/* Loads the players, the mission and its description for the panels below the
 * list. When the player can't join because of the mod or the version, the
 * text says so in place of the description. Returns 0 when the game is gone. */
int XwaNetworkBrowser_ShowGame(const NetSessionGuid* session);
/* Draws the "Switch Mod" button when the player has the mod of the selected game. A click asks first, and
 * then restarts OpenXWA with this mod. */
void XwaNetworkBrowser_DrawSwitchButton(void);

#ifdef __cplusplus
}
#endif

#endif
