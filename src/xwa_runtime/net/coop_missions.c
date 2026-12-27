#include "xwa_runtime/net/coop_missions.h"

#include "xwa/flight/mission/mission.h"
#include "xwa/frontend/frontend_mission_session.h"
#include "xwa/frontend/mission_setup.h"

#include <string.h>

static int XwaCoop_InSession(void) {
	return g_frontendMissionSessionMode == FRONTEND_MISSION_SESSION_NET_HOST ||
		   g_frontendMissionSessionMode == FRONTEND_MISSION_SESSION_NET_CLIENT;
}

int XwaCoop_IsMissionAvailable(int missionIdx) {
	return XwaCoop_InSession() || g_pilotData.tourOfDutyMissions[missionIdx].completedCount != 0;
}

int XwaCoop_IsTourSession(void) {
	return XwaCoop_InSession() && g_pilotData.missionDirectoryId == MISSION_DIRECTORY_TOUR;
}

int XwaCoop_UsesMeleeLayout(void) {
	return g_pilotData.missionDirectoryId == MISSION_DIRECTORY_MELEE || XwaCoop_IsTourSession();
}

void XwaCoop_CheckTourMission(void) {
	int first = -1;

	if (!XwaCoop_IsTourSession()) {
		return;
	}
	MissionSetup_LoadMissionList(MISSION_DIRECTORY_TOUR);
	for (int i = 0; g_missionList != NULL && i < g_missionCount; ++i) {
		if (g_missionList[i].lockedFlag) {
			continue;
		}
		if (g_missionList[i].missionIdx == g_pilotData.missionDescriptionIds[MISSION_DIRECTORY_TOUR]) {
			return;
		}
		if (first < 0) {
			first = i;
		}
	}
	if (first >= 0) {
		g_pilotData.missionDescriptionIds[MISSION_DIRECTORY_TOUR] = g_missionList[first].missionIdx;
	}
}

void XwaCoop_LoadSlotOptions(void) {
	CombatSimSlot slots[sizeof(g_combatSimSlots) / sizeof(g_combatSimSlots[0])];

	if (g_pilotData.missionDirectoryId == MISSION_DIRECTORY_SKIRMISH) {
		return;
	}
	memcpy(slots, g_combatSimSlots, sizeof(slots));
	MissionSetup_RebuildCombatSimSlotsFromFrontendMission();
	memcpy(g_combatSimSlots, slots, sizeof(slots));
}

int XwaCoop_IsFirstPlayer(int playerIdx) {
	for (int i = 0; i < (int16_t)g_missionHeader.numFlightGroups; ++i) {
		if (g_missionFlightGroups[i].fg.playerNumber != 0 && g_missionFlightGroups[i].playerOwnerIdx != -1) {
			return g_missionFlightGroups[i].playerOwnerIdx == playerIdx;
		}
	}
	return playerIdx == 0;
}
