#include "xwa_runtime/net/coop_missions.h"

#include "xwa/assets/model_def.h"
#include "xwa/assets/object_type.h"
#include "xwa/assets/object_type_info.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/object/object.h"
#include "xwa/flight/player/player.h"
#include "xwa/frontend/frontend_mission_session.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/render/renderer.h"
#include "xwa_runtime/runtime/wide_arithmetic.h"

#include "aeron/log.h"

#include <stdio.h>
#include <string.h>

/* A wingman's place is searched on a grid with this distance between two
 * places, about 125 m. */
#define COOP_PLACE_STEP 0x1400
/* The space kept free around the sides of every craft, about 50 m. */
#define COOP_PLACE_MARGIN 0x800
#define COOP_PLACE_COLUMNS 5
/* A new craft appears at least this many steps behind the leader. */
#define COOP_NEW_CRAFT_FIRST_ROW 4
/* Enough to get past the largest stations, about 2.5 km. */
#define COOP_PLACE_ROWS 20

/* The mission's own player group, and the wingmen added after its groups. The
 * count is 0 when the mission has no wingmen. */
static int s_sourceGroup;
static int s_firstWingman;
static int s_wingmanCount;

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

static XwaFlightGroup* Coop_Group(XwaFlightGroup* groups, size_t stride, int index) {
	return (XwaFlightGroup*)((unsigned char*)groups + (size_t)index * stride);
}

/* Returns the only player group, or -1 when there is none or more than one. */
static int Coop_FindSinglePlayerGroup(XwaFlightGroup* groups, size_t stride, int count) {
	int found = -1;

	for (int i = 0; i < count; ++i) {
		if (Coop_Group(groups, stride, i)->playerNumber == 0) {
			continue;
		}
		if (found >= 0) {
			return -1;
		}
		found = i;
	}
	return found;
}

static void Coop_MakeWingman(XwaFlightGroup* wingman, const XwaFlightGroup* source, int playerNumber) {
	memcpy(wingman, source, sizeof(*wingman));
	snprintf(wingman->name, sizeof(wingman->name), "Wingman %d", playerNumber);
	wingman->playerNumber = (uint8_t)playerNumber;
	wingman->arriveOnlyIfHuman = 1;
	wingman->numberOfCraft = 1;
	wingman->playerCraft = 0;
	wingman->numberOfWaves = 0;
	for (int i = 0; i < 10; ++i) {
		wingman->numberOfOptionalCraft[i] = 1;
		wingman->numberOfOptionalCraftWaves[i] = 0;
	}
	wingman->formation = 0;
	wingman->linkId = 0;
	wingman->missionPoints[XWA_FG_POINT_START_2].enabled = 0;

	/* This difficulty never lets a group arrive on its own. Only a player's
	 * group is created then, and the mission's triggers and goals ignore it,
	 * so a lost wingman doesn't count as a loss. */
	wingman->arrivalDifficulty = 6;
	wingman->arrivalMethod = 0;
	/* The briefing counts the groups whose arrival trigger has type 1. */
	memset(wingman->arrival, 0, sizeof(wingman->arrival));
	wingman->arrivals12OrArrivals34 = 0;
	wingman->arrivalDelayMinutes = 0;
	wingman->arrivalDelaySeconds = 0;
	wingman->arrivalRandDelayMinutes = 0;
	wingman->arrivalRandDelaySeconds = 0;
	wingman->stopArrivingWhen = 0;

	/* These are the values that mission files use for "never". */
	memset(&wingman->departure, 0, sizeof(wingman->departure));
	for (int i = 0; i < 2; ++i) {
		wingman->departure.triggers[i].condition = 10;
		wingman->departure.triggers[i].variableType = 1;
	}
	wingman->departureDelayMinutes = 0;
	wingman->departureDelaySeconds = 0;
	wingman->departureClockMin = 0;
	wingman->departureClockSec = 0;
	memset(wingman->fgGoals, 0, sizeof(wingman->fgGoals));
	for (int i = 0; i < 8; ++i) {
		wingman->fgGoals[i].payload.condition = 10;
	}

	/* Triggers can also look for a group's number, role or cargo. */
	wingman->globalGroup = 0;
	wingman->globalUnit = 0;
	wingman->enableDesignation = 0xFF;
	wingman->enableDesignation2 = 0xFF;
	wingman->designation1 = 0;
	wingman->designation2 = 0;
	memset(wingman->craftRole, 0, sizeof(wingman->craftRole));
	wingman->globalCargoIndex = 0xFF;
	wingman->globalSpecialCargoIndex = 0xFF;
	wingman->specialCargoCraft = 0xFF;
	wingman->randomSpecialCargoCraft = 0;
	memset(wingman->specialCargo, 0, sizeof(wingman->specialCargo));
}

int XwaCoop_AddWingmen(XwaFlightGroup* groups, size_t stride, int count, int capacity) {
	int source;

	if (!XwaCoop_IsTourSession()) {
		return count;
	}
	source = Coop_FindSinglePlayerGroup(groups, stride, count);
	if (source < 0) {
		return count;
	}
	for (int playerNumber = 2; playerNumber <= XWA_PLAYER_COUNT && count < capacity; ++playerNumber) {
		Coop_MakeWingman(Coop_Group(groups, stride, count), Coop_Group(groups, stride, source), playerNumber);
		++count;
	}
	return count;
}

void XwaCoop_AddFlightWingmen(void) {
	const size_t stride = sizeof(g_missionFlightGroups[0]);
	const int count = (int16_t)g_missionHeader.numFlightGroups;
	int newCount;

	s_wingmanCount = 0;
	s_sourceGroup = Coop_FindSinglePlayerGroup(&g_missionFlightGroups[0].fg, stride, count);
	/* The array has two more entries, for hangar objects and ejected pilots. */
	newCount = XwaCoop_AddWingmen(&g_missionFlightGroups[0].fg, stride, count, 192);
	if (newCount == count) {
		return;
	}
	s_firstWingman = count;
	s_wingmanCount = newCount - count;
	g_missionHeader.numFlightGroups = (int16_t)newCount;
	Aeron_LogInfo("xwa.network", "%d wingmen added to flight group %d", s_wingmanCount, s_sourceGroup);
}

int XwaCoop_IsWingman(int flightGroupIdx) {
	return flightGroupIdx >= s_firstWingman && flightGroupIdx < s_firstWingman + s_wingmanCount;
}

int XwaCoop_SourceFlightGroup(int flightGroupIdx) {
	return XwaCoop_IsWingman(flightGroupIdx) ? s_sourceGroup : flightGroupIdx;
}

void XwaCoop_AllowNewCraft(int flightGroupIdx) {
	if (XwaCoop_IsWingman(flightGroupIdx)) {
		g_missionFgStats[flightGroupIdx].wavesRemaining = 1;
		/* The game creates no craft when all the expected ones have arrived. */
		g_missionFgStats[flightGroupIdx].outcomeCount[0] =
			g_missionFgStats[flightGroupIdx].outcomeCount[1] + 1;
	}
}

/* Returns the player's craft if it is in flight, else NULL. */
static const ObjectRecord* Coop_FlyingCraft(int playerIdx) {
	const PlayerData* player = &g_players[playerIdx];
	const ObjectRecord* object;

	if (player->connectedFlag != 1 || player->objectIndex == 0xFFFF ||
		player->hyperspacePhase != PLAYER_HYPERSPACE_PHASE_NONE) {
		return NULL;
	}
	object = &g_objectTable[player->objectIndex];
	if (object->objectType == OBJ_None || object->objectSignature != player->boundObjectSignature ||
		object->mobj == NULL || object->mobj->pCraft == NULL ||
		object->mobj->pCraft->craftState == CRAFT_STATE_DYING ||
		object->mobj->pCraft->craftState == CRAFT_STATE_DESTROYED) {
		return NULL;
	}
	return object;
}

/* Returns the craft that a new craft of this wingman joins: the first
 * player's, or another player's when the first player isn't in flight. */
static const ObjectRecord* Coop_FindLeader(int flightGroupIdx) {
	const int first = g_missionFlightGroups[s_sourceGroup].playerOwnerIdx;
	const ObjectRecord* leader = first >= 0 ? Coop_FlyingCraft(first) : NULL;

	for (int i = 0; leader == NULL && i < g_flightPlayerCount; ++i) {
		if (i != g_missionFlightGroups[flightGroupIdx].playerOwnerIdx) {
			leader = Coop_FlyingCraft(i);
		}
	}
	return leader;
}

int XwaCoop_SpawnRegion(int flightGroupIdx, int missionRegion) {
	const ObjectRecord* leader;

	if (!XwaCoop_IsWingman(flightGroupIdx)) {
		return missionRegion;
	}
	leader = Coop_FindLeader(flightGroupIdx);
	return leader != NULL ? leader->regionIdx : missionRegion;
}

static int Coop_IsInside(int distance, int size, int space) {
	const int limit = size / 2 + space;

	return distance > -limit && distance < limit;
}

/* Returns 1 if a craft at this position is outside the boxes of all craft in
 * the active region. `space` is the distance to keep from their sides. */
static int Coop_IsPlaceFree(int x, int y, int z, int space) {
	for (uint32_t slot = g_activeRegionObjectSlotStart; slot < g_activeRegionCraftObjectSlotEnd; ++slot) {
		const ObjectRecord* object = &g_objectTable[slot];
		const ModelDef* model;
		int dx, dy, dz;

		if (object->objectType == OBJ_None || object->mobj == NULL || object->mobj->pCraft == NULL ||
			(uint16_t)object->mobj->pCraft->modelDefIndex == 0xFFFF) {
			continue;
		}
		model = &g_modelDefs[object->mobj->pCraft->modelDefIndex];
		dx = x - object->world_x;
		dy = y - object->world_y;
		dz = z - object->world_z;
		FVIEW_calcrotatemove(object->pitch, object->yaw, NULL);
		FVIEW_calcrotateorient(object->roll, object->angleD, NULL);
		if (Coop_IsInside(Math_Dot3Q15(dx, dy, dz, g_fviewSideX_Q15, g_fviewSideY_Q15, g_fviewSideZ_Q15),
						  (int)model->boundSizeX << model->boundSizeShift, space) &&
			Coop_IsInside(Math_Dot3Q15(dx, dy, dz, g_fviewUpX_Q15, g_fviewUpY_Q15, g_fviewUpZ_Q15),
						  (int)model->boundSizeZ << model->boundSizeShift, space) &&
			Coop_IsInside(Math_Dot3Q15(dx, dy, dz, g_fviewFwdX_Q15, g_fviewFwdY_Q15, g_fviewFwdZ_Q15),
						  (int)model->boundSizeY << model->boundSizeShift, space)) {
			return 0;
		}
	}
	return 1;
}

/* Returns half of the longest side of the craft that is about to be created. */
static int Coop_NewCraftRadius(void) {
	const uint8_t craftType = g_missionFlightGroups[g_currentFlightGroupIdx].fg.craftType;
	const uint16_t modelIndex =
		(uint16_t)GetModelDefIndexFromType(g_objectTypeTables.craftTypeToObjectType[craftType]);
	const ModelDef* model;
	int size;

	if (modelIndex == 0xFFFF) {
		return 0;
	}
	model = &g_modelDefs[modelIndex];
	size = model->boundSizeX;
	size = model->boundSizeY > size ? model->boundSizeY : size;
	size = model->boundSizeZ > size ? model->boundSizeZ : size;
	return (size << model->boundSizeShift) / 2;
}

void XwaCoop_PlaceWingman(int missionRunning) {
	static const int8_t columns[COOP_PLACE_COLUMNS] = { 0, 1, -1, 2, -2 };
	const ObjectRecord* leader;
	int space, firstRow, rowStep;
	int originX, originY, originZ;
	int sideX, sideY, sideZ, fwdX, fwdY, fwdZ;
	int hasPlace = 0;

	if (!XwaCoop_IsWingman(g_currentFlightGroupIdx)) {
		return;
	}
	leader = missionRunning ? Coop_FindLeader(g_currentFlightGroupIdx) : NULL;
	if (leader != NULL) {
		g_spawnRegionIdx = leader->regionIdx;
		g_spawnWorldX = leader->world_x;
		g_spawnWorldY = leader->world_y;
		g_spawnWorldZ = leader->world_z;
		g_spawnYaw = leader->yaw;
		g_spawnPitch = leader->pitch;
	}
	originX = g_spawnWorldX;
	originY = g_spawnWorldY;
	originZ = g_spawnWorldZ;
	FVIEW_calcrotatemove(g_spawnPitch, g_spawnYaw, NULL);
	FVIEW_calcrotateorient(0, 0, NULL);
	sideX = g_fviewSideX_Q15;
	sideY = g_fviewSideY_Q15;
	sideZ = g_fviewSideZ_Q15;
	fwdX = g_fviewFwdX_Q15;
	fwdY = g_fviewFwdY_Q15;
	fwdZ = g_fviewFwdZ_Q15;

	/* At the start of the mission, the rows go ahead of the player group's
	 * start point, because that point can be at the mouth of a hangar. */
	firstRow = leader != NULL ? -COOP_NEW_CRAFT_FIRST_ROW : 0;
	rowStep = leader != NULL ? -1 : 1;
	space = COOP_PLACE_MARGIN + Coop_NewCraftRadius();
	for (int i = 0; i < COOP_PLACE_ROWS * COOP_PLACE_COLUMNS; ++i) {
		const int forward = (firstRow + rowStep * (i / COOP_PLACE_COLUMNS)) * COOP_PLACE_STEP;
		const int side = columns[i % COOP_PLACE_COLUMNS] * COOP_PLACE_STEP;
		const int x = originX + Math_MulQ15(sideX, side) + Math_MulQ15(fwdX, forward);
		const int y = originY + Math_MulQ15(sideY, side) + Math_MulQ15(fwdY, forward);
		const int z = originZ + Math_MulQ15(sideZ, side) + Math_MulQ15(fwdZ, forward);
		int isFree;

		if (forward == 0 && side == 0) {
			continue;
		}
		isFree = Coop_IsPlaceFree(x, y, z, space);
		if (isFree || !hasPlace) {
			g_spawnWorldX = x;
			g_spawnWorldY = y;
			g_spawnWorldZ = z;
			hasPlace = 1;
		}
		if (isFree) {
			return;
		}
	}
	Aeron_LogWarn("xwa.network", "no free place found for flight group %d", g_currentFlightGroupIdx);
}

int XwaCoop_IsLeaderLost(int team) {
	int leader;

	if (s_wingmanCount == 0 || g_missionFlightGroups[s_sourceGroup].fg.team != team) {
		return 0;
	}
	leader = g_missionFlightGroups[s_sourceGroup].playerOwnerIdx;
	return leader >= 0 && g_players[leader].connectedFlag != 1;
}
