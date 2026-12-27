#include "xwa_runtime/net/coop_missions.h"

#include "xwa/assets/model_def.h"
#include "xwa/assets/model_mesh.h"
#include "xwa/assets/object_type.h"
#include "xwa/assets/object_type_info.h"
#include "xwa/assets/ship_list.h"
#include "xwa/audio/fsfx.h"
#include "xwa/flight/ai/pai.h"
#include "xwa/flight/ai/pai_plan.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/flight_light.h"
#include "xwa/flight/hud/hud.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/object/object.h"
#include "xwa/flight/player/player.h"
#include "xwa/flight/starfield.h"
#include "xwa/flight/user.h"
#include "xwa/frontend/frontend_cursor.h"
#include "xwa/frontend/frontend_mission_session.h"
#include "xwa/frontend/frontend_string.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/math/trig2.h"
#include "xwa/render/renderer.h"
#include "xwa/util/time.h"
#include "xwa_runtime/runtime/wide_arithmetic.h"

#include "aeron/log.h"

#include <stdio.h>
#include <string.h>

/* The place of an added player is searched on a grid with this distance between
 * two places, about 125 m. */
#define COOP_PLACE_STEP 0x1400
/* The space kept free around the sides of every craft, about 50 m. */
#define COOP_PLACE_MARGIN 0x800
#define COOP_PLACE_COLUMNS 5
/* A new craft appears at least this many steps behind the craft that it
 * joins. */
#define COOP_NEW_CRAFT_FIRST_ROW 4
/* Enough to get past the largest stations, about 2.5 km. */
#define COOP_PLACE_ROWS 20

/* These are outcomes of Mission_RecordCraftOutcome. */
#define COOP_OUTCOME_DESTROYED 2
#define COOP_OUTCOME_LANDED 18
#define COOP_OUTCOME_LANDED_ON_ALTERNATE 19

/* The destination of a jump that leaves the mission, instead of a region. */
#define COOP_JUMP_LEAVES_MISSION 4

/* These are the numbers of the conditions in the mission files. */
enum {
	COOP_CONDITION_ATTACKED = 3,
	COOP_CONDITION_INSPECTED = 5,
	COOP_CONDITION_BOARDED = 6,
	COOP_CONDITION_DOCKED = 7,
	COOP_CONDITION_DISABLED = 8,
	COOP_CONDITION_SHIELDS_DEPLETED = 21,
	COOP_CONDITION_HULL_DAMAGE_50 = 22,
	COOP_CONDITION_NO_WARHEADS = 23,
	COOP_CONDITION_SYSTEM_DAMAGED = 24,
	COOP_CONDITION_DOCKING_STARTED = 32,
	COOP_CONDITION_SHIELDS_BELOW_50 = 34,
	COOP_CONDITION_SHIELDS_BELOW_25 = 35,
	COOP_CONDITION_HULL_DAMAGE_25 = 36,
	COOP_CONDITION_HULL_DAMAGE_75 = 37,
	COOP_CONDITION_ARRIVED_IN_REGION = 47,
	COOP_CONDITION_LEFT_REGION = 48,
};

/* s_sourceGroup is the mission's own player group. The groups of the added
 * players come after the mission's groups. Their count is 0 when none were
 * added. */
static int s_sourceGroup;
static int s_firstAddedGroup;
static int s_addedGroupCount;
/* This is 1 if the mission that was loaded last, for the menus or the flight,
 * got added players. */
static int s_missionHasAddedPlayers;

static int XwaCoop_InSession(void) {
	return g_frontendMissionSessionMode == FRONTEND_MISSION_SESSION_NET_HOST ||
		   g_frontendMissionSessionMode == FRONTEND_MISSION_SESSION_NET_CLIENT;
}

int XwaCoop_IsMissionAvailable(int missionIdx) {
	return XwaCoop_InSession() || g_pilotData.tourOfDutyMissions[missionIdx].completedCount != 0;
}

int XwaCoop_IsMissionHidden(const char* fileName) {
	return XwaCoop_InSession() && strcmp(fileName, "1b7m4w.tie") == 0;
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

int XwaCoop_HasGunnerSeat(int craftType) {
	if (g_shipList[g_shipTypeToShipListIndex[craftType]].flyable == 2) {
		return 1;
	}
	if (!XwaCoop_IsTourSession()) {
		return 0;
	}
	switch (g_objectTypeTables.craftTypeToObjectType[craftType]) {
		case OBJ_CorellianTransport2:
		case OBJ_MilleniumFalcon2:
		case OBJ_FamilyTransport:
			return 1;
		default:
			return 0;
	}
}

void XwaCoop_ShowGunnerLabel(void) {
	char label[64];
	size_t length;

	/* The game's text ends with a colon. */
	snprintf(label, sizeof(label), "%s", FrontendString_Get(STR_GAME_GUNNER));
	length = strlen(label);
	while (length > 0 && (label[length - 1] == ':' || label[length - 1] == ' ')) {
		label[--length] = '\0';
	}
	FrontendCursor_SetLabel(label);
}

int XwaCoop_IsPilotMissing(void) {
	if (!XwaCoop_IsTourSession()) {
		return 0;
	}
	for (size_t i = 0; i < sizeof(g_combatSimSlots) / sizeof(g_combatSimSlots[0]); ++i) {
		if (g_combatSimSlots[i].gunnerPlayerId != 0 && g_combatSimSlots[i].ownerPlayerId == 0) {
			return 1;
		}
	}
	return 0;
}

int XwaCoop_CanChooseCraftCount(void) { return XwaCoop_IsTourSession() && s_missionHasAddedPlayers; }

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

static void Coop_MakeAddedGroup(XwaFlightGroup* group, const XwaFlightGroup* source, int playerNumber) {
	memcpy(group, source, sizeof(*group));
	snprintf(group->name, sizeof(group->name), "Player %d", playerNumber);
	group->playerNumber = (uint8_t)playerNumber;
	group->arriveOnlyIfHuman = 1;
	group->numberOfCraft = 1;
	group->playerCraft = 0;
	for (int i = 0; i < 10; ++i) {
		group->numberOfOptionalCraft[i] = 1;
		group->numberOfOptionalCraftWaves[i] = 0;
	}
	group->formation = 0;
	group->linkId = 0;
	group->missionPoints[XWA_FG_POINT_START_2].enabled = 0;

	/* This difficulty never lets a group arrive on its own. Only a player's
	 * group is created then, and the mission doesn't count it as one of its
	 * groups. */
	group->arrivalDifficulty = 6;
	group->arrivalMethod = 0;
	/* The briefing counts the groups whose arrival trigger has type 1. */
	memset(group->arrival, 0, sizeof(group->arrival));
	group->arrivals12OrArrivals34 = 0;
	group->arrivalDelayMinutes = 0;
	group->arrivalDelaySeconds = 0;
	group->arrivalRandDelayMinutes = 0;
	group->arrivalRandDelaySeconds = 0;
	group->stopArrivingWhen = 0;

	/* These are the values that mission files use for "never". */
	memset(&group->departure, 0, sizeof(group->departure));
	for (int i = 0; i < 2; ++i) {
		group->departure.triggers[i].condition = 10;
		group->departure.triggers[i].variableType = 1;
	}
	group->departureDelayMinutes = 0;
	group->departureDelaySeconds = 0;
	group->departureClockMin = 0;
	group->departureClockSec = 0;
	memset(group->fgGoals, 0, sizeof(group->fgGoals));
	for (int i = 0; i < 8; ++i) {
		group->fgGoals[i].payload.condition = 10;
	}

	/* Triggers can also look for a group's number, role or cargo. */
	group->globalGroup = 0;
	group->globalUnit = 0;
	group->enableDesignation = 0xFF;
	group->enableDesignation2 = 0xFF;
	group->designation1 = 0;
	group->designation2 = 0;
	memset(group->craftRole, 0, sizeof(group->craftRole));
	group->globalCargoIndex = 0xFF;
	group->globalSpecialCargoIndex = 0xFF;
	group->specialCargoCraft = 0xFF;
	group->randomSpecialCargoCraft = 0;
	memset(group->specialCargo, 0, sizeof(group->specialCargo));
}

int XwaCoop_AddPlayers(XwaFlightGroup* groups, size_t stride, int count, int capacity) {
	int source;

	s_missionHasAddedPlayers = 0;
	if (!XwaCoop_IsTourSession()) {
		return count;
	}
	source = Coop_FindSinglePlayerGroup(groups, stride, count);
	if (source < 0) {
		return count;
	}
	s_missionHasAddedPlayers = 1;
	for (int playerNumber = 2; playerNumber <= XWA_PLAYER_COUNT && count < capacity; ++playerNumber) {
		Coop_MakeAddedGroup(Coop_Group(groups, stride, count), Coop_Group(groups, stride, source),
							playerNumber);
		++count;
	}
	return count;
}

void XwaCoop_AddFlightPlayers(void) {
	const size_t stride = sizeof(g_missionFlightGroups[0]);
	const int count = (int16_t)g_missionHeader.numFlightGroups;
	int newCount;

	s_addedGroupCount = 0;
	s_sourceGroup = Coop_FindSinglePlayerGroup(&g_missionFlightGroups[0].fg, stride, count);
	/* The array has two more entries, for hangar objects and ejected pilots. */
	newCount = XwaCoop_AddPlayers(&g_missionFlightGroups[0].fg, stride, count, 192);
	if (newCount == count) {
		return;
	}
	s_firstAddedGroup = count;
	s_addedGroupCount = newCount - count;
	g_missionHeader.numFlightGroups = (int16_t)newCount;
	Aeron_LogInfo("xwa.network", "added %d player groups, copied from flight group %d", s_addedGroupCount,
				  s_sourceGroup);
}

int XwaCoop_IsAddedPlayer(int flightGroupIdx) {
	return flightGroupIdx >= s_firstAddedGroup && flightGroupIdx < s_firstAddedGroup + s_addedGroupCount;
}

int XwaCoop_SourceFlightGroup(int flightGroupIdx) {
	return XwaCoop_IsAddedPlayer(flightGroupIdx) ? s_sourceGroup : flightGroupIdx;
}

/* Returns 1 if the order target matches player 1's group and 0 if it doesn't.
 * Returns -1 if this type of target isn't about a group. */
static int Coop_LeaderGroupMatches(uint16_t targetType, uint16_t target) {
	const XwaFlightGroup* leader = &g_missionFlightGroups[s_sourceGroup].fg;

	switch (targetType) {
		case TRIGVAR_FLIGHT_GROUP:
			return target == s_sourceGroup;
		case TRIGVAR_NOT_FLIGHT_GROUP:
			return target != s_sourceGroup;
		case TRIGVAR_GLOBAL_GROUP:
			return target == leader->globalGroup;
		case TRIGVAR_NOT_GLOBAL_GROUP:
			return target != leader->globalGroup;
		case TRIGVAR_GLOBAL_UNIT:
			return target == leader->globalUnit;
		case TRIGVAR_NOT_GLOBAL_UNIT:
			return target != leader->globalUnit;
		default:
			return -1;
	}
}

static uint8_t Coop_CurrentOrderPlan(void) {
	const PaiOrderCoord* current = &g_paiContext.curOrderCoord;
	const XwaOrder* order = &g_missionFlightGroups[current->flightGroupIdx]
								 .fg.orders[current->orderSlot + 4 * current->regionIdx];

	return g_builtinPlanIdByNameIndex[g_orderLeaderBuiltinPlanNameIndex[order->order]];
}

int XwaCoop_ObjectMatchesOrder(uint16_t objectIdx, uint16_t targetType, uint16_t target) {
	if (XwaCoop_IsAddedPlayer(g_objectTable[objectIdx].flightGroupIdx)) {
		const int matches = Coop_LeaderGroupMatches(targetType, target);

		if (matches >= 0) {
			/* Orders to park and to transfer cargo use the same search as
			 * attack orders, but they must not find the added
			 * players. */
			const char* plan = g_planTable[Coop_CurrentOrderPlan()].name;

			if (strcmp(plan, "park1pln") != 0 && strcmp(plan, "transfercargopln") != 0) {
				return matches;
			}
		}
	}
	return Mission_ObjectMatchesTriggerVariable(objectIdx, targetType, target);
}

int XwaCoop_ObjectMatchesCurrentOrder(uint16_t objectIdx, uint16_t targetType, uint16_t target) {
	if (XwaCoop_IsAddedPlayer(g_objectTable[objectIdx].flightGroupIdx) &&
		pai_IsBoardingPlanId(Coop_CurrentOrderPlan())) {
		return Mission_ObjectMatchesTriggerVariable(objectIdx, targetType, target);
	}
	return XwaCoop_ObjectMatchesOrder(objectIdx, targetType, target);
}

uint16_t XwaCoop_GroupMatchesOrder(uint16_t flightGroupIdx, uint16_t targetType, uint16_t target) {
	if (XwaCoop_IsAddedPlayer(flightGroupIdx)) {
		const int matches = Coop_LeaderGroupMatches(targetType, target);

		if (matches >= 0) {
			return (uint16_t)matches;
		}
	}
	return Mission_FlightGroupMatchesTriggerVariable(flightGroupIdx, targetType, target);
}

/* Returns 1 if a trigger or goal counts what the craft of a group did, or the
 * state of its craft. The conditions about arrival, loss, departure and survival
 * aren't in the list: they depend on the number of craft that the mission
 * expects. */
static int Coop_ConditionCountsActions(int condition) {
	switch (condition) {
		case COOP_CONDITION_ATTACKED:
		case COOP_CONDITION_INSPECTED:
		case COOP_CONDITION_BOARDED:
		case COOP_CONDITION_DOCKED:
		case COOP_CONDITION_DISABLED:
		case COOP_CONDITION_SHIELDS_DEPLETED:
		case COOP_CONDITION_HULL_DAMAGE_50:
		case COOP_CONDITION_NO_WARHEADS:
		case COOP_CONDITION_SYSTEM_DAMAGED:
		case COOP_CONDITION_DOCKING_STARTED:
		case COOP_CONDITION_SHIELDS_BELOW_50:
		case COOP_CONDITION_SHIELDS_BELOW_25:
		case COOP_CONDITION_HULL_DAMAGE_25:
		case COOP_CONDITION_HULL_DAMAGE_75:
		case COOP_CONDITION_ARRIVED_IN_REGION:
		case COOP_CONDITION_LEFT_REGION:
			return 1;
		default:
			return 0;
	}
}

static int Coop_NamesPlayerGroup(int variableType, int variable) {
	switch (variableType) {
		case TRIGVAR_FLIGHT_GROUP:
		case TRIGVAR_GLOBAL_GROUP:
		case TRIGVAR_GLOBAL_UNIT:
			return Coop_LeaderGroupMatches((uint16_t)variableType, (uint16_t)variable);
		default:
			return 0;
	}
}

int XwaCoop_GroupCountsForCondition(int flightGroupIdx, int condition, int variableType, int variable) {
	return XwaCoop_IsAddedPlayer(flightGroupIdx) && Coop_ConditionCountsActions(condition) &&
		   Coop_NamesPlayerGroup(variableType, variable);
}

int XwaCoop_ObjectMatchesCondition(uint16_t objectIdx, int variableType, int variable) {
	return XwaCoop_IsAddedPlayer(g_objectTable[objectIdx].flightGroupIdx) &&
		   Coop_NamesPlayerGroup(variableType, variable);
}

int XwaCoop_IgnoresLoss(int objIdx, int flightGroupIdx) {
	const ObjectRecord* object = &g_objectTable[objIdx];

	if (s_addedGroupCount == 0) {
		return 0;
	}
	if (object->playerOwnerIdx != -1 || XwaCoop_IsAddedPlayer(flightGroupIdx)) {
		return 1;
	}
	/* The AI flies the craft of a player who has quit. */
	return flightGroupIdx == s_sourceGroup && g_missionFlightGroups[s_sourceGroup].playerOwnerIdx != -1 &&
		   object->mobj->pCraft->waveNumber == g_missionFlightGroups[s_sourceGroup].fg.playerCraft;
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

/* Returns the craft that this player's next craft joins, or NULL when nobody
 * else flies. A craft in `region` comes first. */
static const ObjectRecord* Coop_FindCraftToJoin(int playerIdx, int region) {
	const ObjectRecord* found = NULL;

	for (int i = 0; i < g_flightPlayerCount; ++i) {
		const ObjectRecord* craft = i != playerIdx ? Coop_FlyingCraft(i) : NULL;

		if (craft != NULL && craft->regionIdx == region) {
			return craft;
		}
		if (found == NULL) {
			found = craft;
		}
	}
	return found;
}

/* Returns 1 if this position, in the axes of the model, is inside the box of
 * one of its parts. `space` is added to each side of the boxes. */
static int Coop_IsInsidePart(int objectType, int x, int y, int z, int space) {
	const int partCount = ModelMesh_GetObjectTypeMeshCount(objectType);

	for (int part = 0; part < partCount; ++part) {
		if (x > ModelMesh_GetBoundsMinX(objectType, part) - space &&
			x < ModelMesh_GetBoundsMaxX(objectType, part) + space &&
			y > ModelMesh_GetBoundsMinY(objectType, part) - space &&
			y < ModelMesh_GetBoundsMaxY(objectType, part) + space &&
			z > ModelMesh_GetBoundsMinZ(objectType, part) - space &&
			z < ModelMesh_GetBoundsMaxZ(objectType, part) + space) {
			return 1;
		}
	}
	return 0;
}

/* Returns 1 if a craft at this position keeps the distance `space` from all
 * craft in the active region. The box of a whole station can contain a lot of
 * open space, so this looks at the box of each part. */
static int Coop_IsPlaceFree(int x, int y, int z, int space) {
	for (uint32_t slot = g_activeRegionObjectSlotStart; slot < g_activeRegionCraftObjectSlotEnd; ++slot) {
		const ObjectRecord* object = &g_objectTable[slot];
		int dx, dy, dz;
		int side, up, forward;

		if (object->objectType == OBJ_None || object->mobj == NULL || object->mobj->pCraft == NULL) {
			continue;
		}
		dx = x - object->world_x;
		dy = y - object->world_y;
		dz = z - object->world_z;
		FVIEW_calcrotatemove(object->pitch, object->yaw, NULL);
		FVIEW_calcrotateorient(object->roll, object->angleD, NULL);
		side = Math_Dot3Q15(dx, dy, dz, g_fviewSideX_Q15, g_fviewSideY_Q15, g_fviewSideZ_Q15);
		up = Math_Dot3Q15(dx, dy, dz, g_fviewUpX_Q15, g_fviewUpY_Q15, g_fviewUpZ_Q15);
		forward = Math_Dot3Q15(dx, dy, dz, g_fviewFwdX_Q15, g_fviewFwdY_Q15, g_fviewFwdZ_Q15);
		/* The Y axis of a model points backward. */
		if (Coop_IsInsidePart(object->objectType, side, -forward, up, space)) {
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

/* Moves the start point of the next craft to the place where jumps to this
 * region arrive. */
static void Coop_StartAtArrivalPoint(int region) {
	const XwaFlightGroup* group = &g_missionFlightGroups[g_currentFlightGroupIdx].fg;

	g_spawnRegionIdx = (uint8_t)region;
	g_spawnWorldX = 0;
	g_spawnWorldY = 0;
	g_spawnWorldZ = 0;
	for (int from = 0; from < 5; ++from) {
		if (g_missionRegionHyperPoints.arrivalPointValid[region][from]) {
			g_spawnWorldX = g_missionRegionHyperPoints.arrivalPoint[region][from].x;
			g_spawnWorldY = g_missionRegionHyperPoints.arrivalPoint[region][from].y;
			g_spawnWorldZ = g_missionRegionHyperPoints.arrivalPoint[region][from].z;
			break;
		}
	}
	/* The direction is the same as after a jump. */
	g_spawnYaw = 0;
	g_spawnPitch = 0x4000;
	if (group->orders[4 * region].waypoints[0].enabled) {
		Mission_ResolveObjectOrMissionPointWorldLoc(0x8004u, g_currentFlightGroupIdx, region, 0);
		trig2_ctop(worldlocx - g_spawnWorldX, worldlocy - g_spawnWorldY, worldlocz - g_spawnWorldZ);
		g_spawnYaw = trig2_xyangle;
		g_spawnPitch = targetPitch;
	}
}

void XwaCoop_PlaceCraft(int missionRunning) {
	static const int8_t columns[COOP_PLACE_COLUMNS] = { 0, 1, -1, 2, -2 };
	const int isReplacement = missionRunning && XwaCoop_CountsCraft(g_currentFlightGroupIdx);
	const ObjectRecord* leader = NULL;
	int space, firstRow, rowStep;
	int originX, originY, originZ;
	int sideX, sideY, sideZ, fwdX, fwdY, fwdZ;
	int hasPlace = 0;

	if (!isReplacement && !XwaCoop_IsAddedPlayer(g_currentFlightGroupIdx)) {
		return;
	}
	if (isReplacement) {
		const int player = g_missionFlightGroups[g_currentFlightGroupIdx].playerOwnerIdx;
		const int region = g_players[player].regionIndex;

		leader = Coop_FindCraftToJoin(player, region);
		if (leader != NULL) {
			g_spawnRegionIdx = leader->regionIdx;
			g_spawnWorldX = leader->world_x;
			g_spawnWorldY = leader->world_y;
			g_spawnWorldZ = leader->world_z;
			g_spawnYaw = leader->yaw;
			g_spawnPitch = leader->pitch;
		} else if (region != g_spawnRegionIdx) {
			Coop_StartAtArrivalPoint(region);
		}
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

		/* Player 1 has this place at the start of the mission. */
		if (forward == 0 && side == 0 && !isReplacement) {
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

int XwaCoop_CountsCraft(int flightGroupIdx) {
	return s_addedGroupCount > 0 && g_missionFlightGroups[flightGroupIdx].playerOwnerIdx != -1;
}

int XwaCoop_IsAiCraftOfPlayer(const ObjectRecord* object) {
	return XwaCoop_CountsCraft(object->flightGroupIdx) &&
		   object->mobj->pCraft->waveNumber != g_missionFlightGroups[object->flightGroupIdx].fg.playerCraft;
}

void XwaCoop_SetExtraCraft(void) {
	for (int i = 0; i < XWA_PLAYER_COUNT; ++i) {
		const PilotNetworkPlayer* player = &g_pilotData.networkPlayers[i];

		if (player->directPlayId != 0 && player->m20 == 0 && XwaCoop_CountsCraft(player->flightGroupId)) {
			g_missionFgStats[player->flightGroupId].wavesRemaining = (uint8_t)player->wavesCount;
		}
	}
}

void XwaCoop_ClearExtraCraft(int flightGroupIdx) {
	if (XwaCoop_CountsCraft(flightGroupIdx)) {
		g_missionFgStats[flightGroupIdx].wavesRemaining = 0;
	}
}

/* Returns 1 if the player's own craft of this group still exists. */
static int Coop_HasOwnCraft(int flightGroupIdx) {
	const uint32_t regionSlots = g_regionObjectSlotEnd / (uint32_t)g_missionRegionCount;
	const uint32_t craftSlots = g_craftObjectSlotsTotal / (uint32_t)g_missionRegionCount;

	for (int region = 0; region < g_missionRegionCount - 1; ++region) {
		for (uint32_t slot = region * regionSlots; slot < region * regionSlots + craftSlots; ++slot) {
			const ObjectRecord* object = &g_objectTable[slot];

			if (object->objectType != OBJ_None && object->flightGroupIdx == flightGroupIdx &&
				object->mobj->state == 0 && !XwaCoop_IsAiCraftOfPlayer(object) &&
				object->mobj->pCraft->craftState != CRAFT_STATE_DYING &&
				object->mobj->pCraft->craftState != CRAFT_STATE_DESTROYED) {
				return 1;
			}
		}
	}
	return 0;
}

/* Frees a craft slot of the active region if all are in use. It takes an
 * explosion or else a craft that is breaking up, as the original does for a new
 * wave. */
static void Coop_FreeCraftSlot(void) {
	int explosion = -1;
	int wreck = -1;
	int slot;

	for (slot = (int)g_activeRegionObjectSlotStart; slot < (int)g_activeRegionCraftObjectSlotEnd; ++slot) {
		const ObjectRecord* object = &g_objectTable[slot];

		if (object->objectType == OBJ_None) {
			return;
		}
		if (object->playerOwnerIdx != -1) {
			continue;
		}
		if (object->genusId == GENUS_Explosion) {
			explosion = explosion == -1 ? slot : explosion;
		} else if (wreck == -1 && object->mobj->state == 0 &&
				   (object->mobj->pCraft->craftState == CRAFT_STATE_DYING ||
					object->mobj->pCraft->craftState == CRAFT_STATE_DESTROYED)) {
			wreck = slot;
		}
	}
	slot = explosion != -1 ? explosion : wreck;
	if (slot == -1) {
		return;
	}
	g_objectTable[slot].objectType = OBJ_None;
	if (slot == wreck) {
		Craft_ClearEffectiveAiObjectLink(g_objectTable[slot].mobj->pCraft);
	}
	Mission_RecordCraftOutcome((uint16_t)slot, g_objectTable[slot].flightGroupIdx, COOP_OUTCOME_DESTROYED);
}

void XwaCoop_ReplaceCraft(int flightGroupIdx) {
	const XwaFlightGroup* group = &g_missionFlightGroups[flightGroupIdx].fg;
	const int player = g_missionFlightGroups[flightGroupIdx].playerOwnerIdx;
	const uint8_t* goals = g_missionFlightRuntimeState.teamGoalStatus[group->team];
	MissionFgRuntimeStats* stats = &g_missionFgStats[flightGroupIdx];
	const int savedRegion = regionIdx;
	const uint16_t savedFlightGroup = g_currentFlightGroupIdx;
	const uint16_t arrived = stats->outcomeCount[1];
	const uint8_t arrivedSpecialCargo = stats->specialCargoOutcome[1];
	const ObjectRecord* leader;

	if (g_flightSimSideEffectsSuppressed || stats->wavesRemaining == 0 ||
		g_players[player].connectedFlag != 1 || Coop_HasOwnCraft(flightGroupIdx)) {
		return;
	}
	/* As in the original, no craft arrives any more once the mission is
	 * decided. */
	if (goals[TEAM_GOAL_PRIMARY] != 0 && goals[TEAM_GOAL_SECONDARY] != 0 &&
		(goals[TEAM_GOAL_PRIMARY] == 1 || goals[TEAM_GOAL_SECONDARY] == 1)) {
		return;
	}

	leader = Coop_FindCraftToJoin(player, g_players[player].regionIndex);
	Mission_SetActiveRegionObjectRanges(leader != NULL ? leader->regionIdx : g_players[player].regionIndex);
	Coop_FreeCraftSlot();
	g_currentFlightGroupIdx = (uint16_t)flightGroupIdx;
	/* The mission doesn't expect another craft in this group, so it counts this
	 * one as the same craft. */
	stats->outcomeCount[1] = 0;
	if (Mission_SpawnFlightGroupWaveCraft(group->playerCraft)) {
		--stats->wavesRemaining;
	}
	stats->outcomeCount[1] = arrived;
	stats->specialCargoOutcome[1] = arrivedSpecialCargo;
	g_currentFlightGroupIdx = savedFlightGroup;
	Mission_SetActiveRegionObjectRanges(savedRegion);
}

int XwaCoop_LandPlayer(int playerIdx, int mothershipObjIdx) {
	PlayerData* player = &g_players[playerIdx];
	const int objIdx = player->objectIndex;
	const int flightGroupIdx = player->boundFlightGroupIdx;
	const XwaFlightGroup* group = &g_missionFlightGroups[flightGroupIdx].fg;
	const int gunner = Player_FindLinkedGunnerForFlightGroup(playerIdx);
	CraftData* craft;
	uint16_t modelIndex;

	if (!XwaCoop_InSession()) {
		return 0;
	}
	if (objIdx == 0xFFFF || g_objectTable[objIdx].objectType == OBJ_None) {
		return 1;
	}
	craft = g_objectTable[objIdx].mobj->pCraft;
	Player_ReleaseCarriedObject((unsigned int)playerIdx);
	Mission_RecordCraftOutcome((uint16_t)objIdx, (uint16_t)flightGroupIdx,
							   g_objectTable[mothershipObjIdx].flightGroupIdx == group->departureMothership
								   ? COOP_OUTCOME_LANDED
								   : COOP_OUTCOME_LANDED_ON_ALTERNATE);
	modelIndex = (uint16_t)GetModelDefIndexFromType(g_objectTable[objIdx].objectType);
	/* The points are the same as for a jump out of the mission. */
	if (g_missionHeader.body.missionType != XWA_MISSION_TYPE_QUICK_START &&
		g_playerFlightGroupWaveMode == 1 && group->numberOfWaves != 99 && modelIndex != 0xFFFF) {
		player->missionStats.missionScore += g_modelDefs[modelIndex].craftPointValue;
	}
	fsfx_UpdateBeamSystemLoop(0, (unsigned int)playerIdx);
	if (playerIdx == g_localPlayer) {
		fsfx_UpdateIncomingMissileWarning(0);
	}
	g_objectTable[objIdx].objectType = OBJ_None;
	Player_SaveCraftSettings(playerIdx);
	Craft_ClearEffectiveAiObjectLink(craft);
	XwaCoop_ClearExtraCraft(flightGroupIdx);
	Mission_ProcessFlightGroupWaveCompletion(flightGroupIdx);
	if (Player_BindToAvailableCraft((unsigned int)playerIdx, 0xFFFFu, 0, 0) == 0) {
		if (playerIdx == g_localPlayer) {
			msg_emitLocalPlayerCraftMessage(MSG_PREVIOUS_ENTERED_HANGAR);
		}
		return 1;
	}
	Player_EndFlightParticipation(playerIdx);
	Player_EmitRemotePlayerDepartedMessages((unsigned int)playerIdx);
	if (gunner != -1) {
		Player_EndFlightParticipation(gunner);
		Player_EmitRemotePlayerDepartedMessages((unsigned int)gunner);
	}
	return 1;
}

static int Coop_IsGunnerJumping(int playerIdx) {
	return g_players[playerIdx].hasCheckpointFlag &&
		   g_players[playerIdx].hyperspacePhase != PLAYER_HYPERSPACE_PHASE_NONE &&
		   g_players[playerIdx].hyperspaceRuntime.targetRegionOrMode != COOP_JUMP_LEAVES_MISSION;
}

int XwaCoop_JumpPilot(int playerIdx) {
	if (!Coop_IsGunnerJumping(playerIdx)) {
		return -1;
	}
	for (int i = 0; i < XWA_PLAYER_COUNT; ++i) {
		if (i != playerIdx && g_players[i].connectedFlag && !g_players[i].hasCheckpointFlag &&
			g_players[i].boundFlightGroupIdx == g_players[playerIdx].boundFlightGroupIdx) {
			return i;
		}
	}
	return -1;
}

int XwaCoop_JumpGunner(int pilotIdx) {
	const int gunner = Player_FindLinkedGunnerForFlightGroup(pilotIdx);

	return gunner != -1 && Coop_IsGunnerJumping(gunner) ? gunner : -1;
}

void XwaCoop_StartGunnerJump(int pilotIdx) {
	const int gunnerIdx = Player_FindLinkedGunnerForFlightGroup(pilotIdx);
	PlayerData* gunner;

	if (gunnerIdx == -1) {
		return;
	}
	gunner = &g_players[gunnerIdx];
	gunner->padlockActive = 0;
	gunner->lookYawOffset = 0;
	gunner->lookPitchOffset = 0;
	if (gunnerIdx == g_localPlayer) {
		Hud_ClearReadyMessageQueue();
		Flight_InitOutboundHyperspaceStreaks();
		FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_TRANSFER, 0);
		FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_ARRIVAL, 0);
		FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_JUMP, 1);
		g_cockpitLights[COCKPIT_LIGHT_HYPERSPACE_JUMP].startTime = g_gameTime;
	}
	gunner->hyperspacePhase = PLAYER_HYPERSPACE_OUTBOUND;
	gunner->hyperspaceRuntime.targetRegionOrMode = g_players[pilotIdx].hyperspaceRuntime.targetRegionOrMode;
	gunner->hyperspaceRuntime.phaseElapsedTicks = 0;
	gunner->viewState.externalCameraActive = 0;
	gunner->viewState.playerInputBlocked = 0;
	gunner->viewState.cameraFocusObjIdx = gunner->objectIndex;
	Hud_SetHudViewState(19, gunnerIdx);
	gunner->viewState.hudAimX = 0;
	gunner->viewState.hudAimY = 0;
	gunner->viewState.cameraPanDeltaX = 0;
	gunner->viewState.cameraPanDeltaY = 0;
	gunner->viewState.cameraPanDeltaZ = 0;
	gunner->viewState.cameraPitchDelta = 0;
	gunner->viewState.cameraYawDelta = 0;
	gunner->viewState.cameraRollDelta = 0;
	gunner->viewState.field_32 = 0;
}

void XwaCoop_MoveGunnerToPilot(int gunnerIdx, int pilotIdx) {
	PlayerData* gunner = &g_players[gunnerIdx];
	const PlayerData* pilot = &g_players[pilotIdx];

	if (pilot->hyperspacePhase == PLAYER_HYPERSPACE_REGION_TRANSFER) {
		/* The other region has no room yet, and the pilot tries again later. */
		gunner->hyperspaceRuntime.phaseElapsedTicks = pilot->hyperspaceRuntime.phaseElapsedTicks;
		return;
	}
	gunner->objectIndex = pilot->objectIndex;
	gunner->regionIndex = pilot->regionIndex;
	gunner->viewState.cameraFocusObjIdx = pilot->objectIndex;
	gunner->targetCycleStart = gunner->currentTargetObjectIdx;
	gunner->currentTargetObjectIdx = 0xFFFF;
	/* The gunner may fly the craft later. This keeps the mission from counting
	 * the same arrival twice. */
	memcpy(gunner->hyperspaceRuntime.regionTransferArrivalCounted,
		   pilot->hyperspaceRuntime.regionTransferArrivalCounted,
		   sizeof(gunner->hyperspaceRuntime.regionTransferArrivalCounted));
	if (gunnerIdx == g_localPlayer) {
		/* The camera looks along the jump in all other phases. */
		gunner->hyperspacePhase = PLAYER_HYPERSPACE_PHASE_NONE;
		FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_TRANSFER, 0);
		FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_ARRIVAL, 1);
		g_cockpitLights[COCKPIT_LIGHT_HYPERSPACE_ARRIVAL].startTime = g_gameTime - 236;
		FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_JUMP, 0);
		FlightView_UpdatePlayerCamera(gunnerIdx);
		Flight_InitInboundHyperspaceStreaks();
	}
	gunner->hyperspacePhase = pilot->hyperspacePhase;
	gunner->hyperspaceRuntime.phaseElapsedTicks = pilot->hyperspaceRuntime.phaseElapsedTicks;
}

void XwaCoop_SpreadArrival(int playerIdx, int objIdx) {
	ObjectRecord* object = &g_objectTable[objIdx];
	/* 0, 1, -1, 2, -2 and so on */
	const int column = (playerIdx & 1) != 0 ? (playerIdx + 1) / 2 : -(playerIdx / 2);
	const int side = column * COOP_PLACE_STEP;

	if (!XwaCoop_InSession()) {
		return;
	}
	object->world_x += Math_MulQ15(g_fviewSideX_Q15, side);
	object->world_y += Math_MulQ15(g_fviewSideY_Q15, side);
	object->world_z += Math_MulQ15(g_fviewSideZ_Q15, side);
	object->mobj->prevWorldX = object->world_x;
	object->mobj->prevWorldY = object->world_y;
	object->mobj->prevWorldZ = object->world_z;
}

static int Coop_RegionHasCraft(int region) {
	for (uint32_t slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		const ObjectRecord* object = &g_objectTable[slot];

		if (object->objectType != OBJ_None && object->genusId != GENUS_Explosion &&
			object->regionIdx == region && object->mobj != NULL && object->mobj->pCraft != NULL) {
			return 1;
		}
	}
	return 0;
}

void XwaCoop_WatchNextRegion(int playerIdx) {
	PlayerData* player = &g_players[playerIdx];
	/* The last region is the hangar's. */
	const int regionCount = g_missionRegionCount - 1;
	int region = player->regionIndex;

	if (!XwaCoop_InSession() || region >= regionCount) {
		return;
	}
	/* Some missions leave a region between two others empty. */
	do {
		region = (region + 1) % regionCount;
	} while (region != player->regionIndex && !Coop_RegionHasCraft(region));
	if (region == player->regionIndex) {
		return;
	}
	player->regionIndex = (uint8_t)region;
	player->currentTargetObjectIdx = 0xFFFF;
	player->viewState.cameraFocusObjIdx = 0xFFFF;
	player->viewState.aimTargetIdx = 0xFFFF;
	player->viewState.savedTargetX = 0;
	player->viewState.savedTargetY = 0;
	player->viewState.savedTargetZ = 0x40000;
	player->viewState.cameraDistance = 0x40000;
	for (int i = 0; i < g_flightPlayerCount; ++i) {
		const ObjectRecord* object = Coop_FlyingCraft(i);

		if (object != NULL && object->regionIdx == player->regionIndex) {
			player->viewState.savedTargetX = object->world_x;
			player->viewState.savedTargetY = object->world_y;
			break;
		}
	}
	if (playerIdx == g_localPlayer) {
		FlightLight_ClearDirectionalLights();
		FlightLight_AddCurrentRegionBackdropLights();
	}
}

void XwaCoop_SuperlaserOrigin(int region, int* x, int* y, int* z) {
	if (!XwaCoop_InSession()) {
		return;
	}
	*x = 0;
	*y = 0;
	*z = 0;
	for (int i = 0; i < g_flightPlayerCount; ++i) {
		const ObjectRecord* object = Coop_FlyingCraft(i);

		if (object != NULL && object->regionIdx == region) {
			*x = object->world_x;
			*y = object->world_y;
			*z = object->world_z;
			return;
		}
	}
}
