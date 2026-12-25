#ifndef XWA_RUNTIME_ORDER_OF_BATTLE_H
#define XWA_RUNTIME_ORDER_OF_BATTLE_H

#include "xwa/assets/ship_list.h"
#include "xwa/frontend/frontend_mission.h"
#include "xwa/frontend/frontend_rect.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The changes that a mission's settings can make to the briefing room's order of
   battle (BriefingRoom_DrawOrderOfBattle). */

/* When the mission's settings list flight groups, the order of battle shows the
   listed flight groups that aren't fighters, whatever their team and arrival.
   Returns 1 when the order of battle shows the flight group, 0 when it doesn't,
   and -1 when there is no list. */
int XwaOrderOfBattle_IsListed(int flightGroupIndex);
/* The ship list name that the mission gives the flight group's craft type, or
   else the stock ship list name. */
const char* XwaOrderOfBattle_ShipName(const XwaFlightGroup* flightGroup, const ShipListEntry* shipEntry);
/* Draws the order of battle title with the mission's text lines under it, in
   place of the order of battle. The settings can set their top. Returns 0 and
   draws nothing when the mission has no such lines. */
int XwaOrderOfBattle_DrawLines(const FrontendRect* rect, int revealCount);

#ifdef __cplusplus
}
#endif

#endif
