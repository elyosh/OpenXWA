#include "xwa_runtime/frontend/order_of_battle.h"

#include "xwa/assets/ship_list.h"
#include "xwa/frontend/frontend_color.h"
#include "xwa/frontend/frontend_draw.h"
#include "xwa/frontend/frontend_resources.h"
#include "xwa/frontend/frontend_scratch.h"
#include "xwa/frontend/frontend_string.h"
#include "xwa/frontend/frontend_text.h"
#include "xwa_runtime/models/craft_names.h"
#include "xwa_runtime/models/mission_settings.h"

#include <stddef.h>
#include <string.h>

int XwaOrderOfBattle_IsListed(int flightGroupIndex) {
	const XwaFlightGroup* flightGroup = &g_frontendMission->flightGroups[flightGroupIndex];
	const int listed = XwaMissionSettings_OrderOfBattleListed(flightGroupIndex);
	int category;

	if (listed <= 0) {
		return listed;
	}
	category = g_shipList[g_shipTypeToShipListIndex[flightGroup->craftType]].category;
	return category >= 2 && category <= 7;
}

const char* XwaOrderOfBattle_ShipName(const XwaFlightGroup* flightGroup, const ShipListEntry* shipEntry) {
	const char* name = XwaCraftNames_ShipListName(flightGroup->craftType);

	return name != NULL ? name : shipEntry->name;
}

int XwaOrderOfBattle_DrawLines(const FrontendRect* rect, int revealCount) {
	FrontendRect textRect;
	int line;

	if (XwaMissionSettings_OrderOfBattleLineCount() <= 0) {
		return 0;
	}
	FrontendDraw_RectCopy(&textRect, rect);
	if (XwaMissionSettings_OrderOfBattleLinesTop() >= 0) {
		textRect.top = XwaMissionSettings_OrderOfBattleLinesTop();
	}
	if (g_frontendMission->header.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN) {
		strcpy(g_frontendScratchBuffer, FrontendString_Get(STR_MISSION_CRAFT));
	} else {
		strcpy(g_frontendScratchBuffer, FrontendString_Get(STR_ORDER_OF_BATTLE));
	}
	FrontendText_DrawReveal(12, g_frontendScratchBuffer, textRect.left, textRect.top, g_colorLightBlue,
							revealCount);
	textRect.top += 20;
	for (line = 0; line < XwaMissionSettings_OrderOfBattleLineCount(); ++line) {
		FrontendText_DrawReveal(12, XwaMissionSettings_OrderOfBattleLine(line), textRect.left, textRect.top,
								g_colorLightBlue, revealCount);
		FrontendDraw_RectOffsetXY(&textRect, 0, 15);
	}
	return 1;
}
