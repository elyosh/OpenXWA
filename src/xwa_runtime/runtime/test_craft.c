#include "xwa_runtime/runtime/test_craft.h"

#include "aeron/log.h"
#include "aeron/vfs.h"
#include "xwa/assets/file_io.h"
#include "xwa/assets/model_bounds.h"
#include "xwa/assets/model_mesh.h"
#include "xwa/assets/object_type.h"
#include "xwa/assets/object_type_info.h"
#include "xwa/assets/opt_model.h"
#include "xwa/flight/ai/pai.h"
#include "xwa/flight/fediskio.h"
#include "xwa/flight/flight_light.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/object/object.h"
#include "xwa/flight/player/player.h"
#include "xwa/render/renderer.h"
#include "xwa/util/memory.h"
#include "xwa/util/random.h"
#include "xwa_runtime/models/craft_definitions.h"
#include "xwa_runtime/models/skins.h"
#include "xwa_runtime/runtime/flight_task.h"
#include "xwa_runtime/runtime/port.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* Modern port module; no original counterpart. */

static int s_slot = -1;
static uint16_t s_type, s_signature;

/* Whether objects of genus `genus` take a craft slot: the genera that Mission_SetActiveRegionObjectRanges
   gives the region's craft slots. Only those slots have craft data, which the creation writes without
   checking. */
static int TestCraft_InCraftSlots(int genus) {
	return (genus >= GENUS_Fighter && genus <= GENUS_Platform) || genus == GENUS_SatelliteBuoy ||
		   genus == GENUS_LargeScenery || (genus >= GENUS_Container && genus <= GENUS_Rubble);
}

/* Whether another loaded type uses the model definition of `objectType`. Building the definition for a new
   model would point that type's crafts at the new model. */
static int TestCraft_DefinitionShared(int objectType) {
	const int16_t definition = g_objectTypes[objectType].modelDefIndex;
	if (definition < 0)
		return 0;
	for (int other = 1; other < XWA_LOADED_MODEL_COUNT; ++other)
		if (other != objectType && g_objectTypes[other].modelDefIndex == definition &&
			g_loadedModels.byObjectType[other] != 0)
			return 1;
	return 0;
}

int XwaTestCraft_TypeAllowed(int objectType) {
	if (objectType <= 0 || objectType >= XWA_LOADED_MODEL_COUNT)
		return 0;
	const ObjectTypeInfo* info = &g_objectTypes[objectType];
	/* Mission_InitFlightGroupObjectSlot refuses the types with flag 0x20 */
	if (!TestCraft_InCraftSlots(info->genusId) || (info->flags & 0x20) != 0 || info->modelDefIndex < 0)
		return 0;
	if (g_loadedModels.byObjectType[objectType] != 0)
		return 1;
	return (info->recordFlags & OBJECT_TYPE_RECORD_TEXTURE_BACKED) != 0 &&
		   (info->assetFlags & OBJECT_TYPE_ASSET_MODEL_LOADED) != 0 &&
		   info->textureGroup <= OBJECT_TYPE_LIST_EQUIPMENT && !TestCraft_DefinitionShared(objectType);
}

/* The model file of `objectType`: its row in its model list, read as FeDiskIo_LoadResources reads it, with
   the rows that the mod's object type files add. */
static int TestCraft_ModelFile(int objectType, char* out, size_t size) {
	const ObjectTypeInfo* info = &g_objectTypes[objectType];
	char path[256];
	char line[256];
	snprintf(path, sizeof path, "FlightModels\\%s.LST", g_craftModelListNames[info->textureGroup]);
	XwaFile* stream = File_Open(AERON_VFS_ROOT_ASSET, path, "rb");
	if (stream == NULL)
		return 0;
	int rowIndex = 0;
	int found = 0;
	while (!found && (File_ReadLine(stream, line, sizeof line) ||
					  XwaCraftDefinitions_NextAddedRow(info->textureGroup, &rowIndex, line, sizeof line))) {
		char* cursor = line;
		while (*cursor != '\0' && *cursor != '\r' && *cursor != '\n')
			++cursor;
		*cursor = '\0';
		if (line[0] == '\0')
			continue;
		++rowIndex;
		if (info->frameCount == (uint16_t)(rowIndex - 1)) {
			snprintf(out, size, "%s", line);
			found = 1;
		}
	}
	File_Close(stream);
	return found;
}

/* Loads the model of `objectType` when the mission didn't, with the steps of Hangar_LoadCraftModelByType: the
   handle, the model definition, which gives the length, and the mesh cache, which per_mesh counts read. The
   mesh of each float hardpoint, which the mission's load sets, is left out: only firing reads it. */
static int TestCraft_LoadModel(int objectType, char* message, size_t message_size) {
	if (g_loadedModels.byObjectType[objectType] != 0)
		return 1;
	char file[256];
	if (!TestCraft_ModelFile(objectType, file, sizeof file)) {
		snprintf(message, message_size, "Its model isn't in the game's model lists.");
		return 0;
	}
	/* the bounds of the type's last model, as when the hangar loads another model */
	g_modelBoundsCached[objectType] = 0;
	const uint16_t handle = OptModel_LoadHandle(file);
	if (handle == 0) {
		snprintf(message, message_size, "Its model %s can't be loaded.", file);
		return 0;
	}
	TexLevel* texLevel = (TexLevel*)Memory_LockHandle(handle);
	if (texLevel == NULL) {
		OptModel_FreeHandle(handle);
		snprintf(message, message_size, "Its model %s can't be loaded.", file);
		return 0;
	}
	g_loadedModels.byObjectType[objectType] = handle;
	g_objectTypes[objectType].curTexLevel = texLevel;
	FeDiskIo_BuildModelDef((uint16_t)g_objectTypes[objectType].modelDefIndex, (uint16_t)objectType);
	const int meshCount = ModelMesh_GetCount(objectType);
	g_objectTypeMeshCache[objectType].meshCount = meshCount;
	for (int mesh = 0; mesh < meshCount; ++mesh) {
		g_objectTypeMeshCache[objectType].meshTypes[mesh] = ModelMesh_GetType(objectType, mesh);
		g_objectTypeMeshCache[objectType].meshDescriptors[mesh] = ModelMesh_GetDescriptor(objectType, mesh);
	}
	Aeron_LogInfo("xwa", "effect editor: loaded %s for a test craft", file);
	return 1;
}

/* The game's state that the creation changes, and that is put back right after it: the spawn settings, the
   counts, the active region's slot ranges, the random generator, and the AI's scratch state. */
typedef struct TestCraftSaved {
	uint16_t currentFlightGroupIdx;
	uint8_t spawnTeamId, spawnIff, spawnFormationSpacing, spawnRegionIdx, spawnGroupAI;
	uint8_t spawnOutOfHyperspaceFlag, spawnStatus1, spawnStatus2, spawnLinkedObjectFlag;
	uint8_t spawnFromMothershipFlag, spawnUseExactPosition, spawnCraftState, spawnLastAssignedIff;
	uint8_t spawnFormation;
	int spawnLeaderObjIdx;
	Q16Angle spawnYaw, spawnPitch;
	uint16_t spawnCraftOrdinal, spawnObjectType;
	int spawnWorldX, spawnWorldY, spawnWorldZ;
	ModelGenusId spawnGenusId;
	uint16_t spawnedCraftCount;
	int globalUnitCraftCount[41];
	int regionIdx;
	uint32_t ranges[16];
	ObjectSlotRange rangeByGenus[22];
	CraftData* curCraft;
	PaiContext paiContext;
	int worldloc[3];
} TestCraftSaved;

/* the active region's slot ranges, which Mission_SetActiveRegionObjectRanges sets */
static uint32_t* const s_ranges[16] = {
	&g_activeRegionObjectSlotStart, &g_regionMainObjectSlotStart,  &g_activeRegionCraftObjectSlotEnd,
	&g_projectileObjectSlotEnd,     &g_salvageJunkObjectSlotStart, &g_debrisObjectSlotStart,
	&g_salvageJunkObjectSlotEnd,    &g_projectileObjectSlotStart,  &g_debrisObjectSlotEnd,
	&g_explosionObjectSlotStart,    &g_explosionObjectSlotEnd,     &g_mobileObjectCharDataSlotStart,
	&g_mobileObjectCharDataSlotEnd, &g_regionMainObjectSlotEnd,    &g_objScanStart,
	&g_regionStaticObjectSlotEnd,
};

static void TestCraft_Save(TestCraftSaved* s, int flightGroup) {
	s->currentFlightGroupIdx = g_currentFlightGroupIdx;
	s->spawnTeamId = g_spawnTeamId;
	s->spawnIff = g_spawnIff;
	s->spawnFormationSpacing = g_spawnFormationSpacing;
	s->spawnRegionIdx = g_spawnRegionIdx;
	s->spawnGroupAI = g_spawnGroupAI;
	s->spawnOutOfHyperspaceFlag = g_spawnOutOfHyperspaceFlag;
	s->spawnStatus1 = g_spawnStatus1;
	s->spawnStatus2 = g_spawnStatus2;
	s->spawnLinkedObjectFlag = g_spawnLinkedObjectFlag;
	s->spawnFromMothershipFlag = g_spawnFromMothershipFlag;
	s->spawnUseExactPosition = g_spawnUseExactPosition;
	s->spawnCraftState = g_spawnCraftState;
	s->spawnLastAssignedIff = g_spawnLastAssignedIff;
	s->spawnFormation = g_spawnFormation;
	s->spawnLeaderObjIdx = g_spawnLeaderObjIdx;
	s->spawnYaw = g_spawnYaw;
	s->spawnPitch = g_spawnPitch;
	s->spawnCraftOrdinal = g_spawnCraftOrdinal;
	s->spawnObjectType = g_spawnObjectType;
	s->spawnWorldX = g_spawnWorldX;
	s->spawnWorldY = g_spawnWorldY;
	s->spawnWorldZ = g_spawnWorldZ;
	s->spawnGenusId = g_spawnGenusId;
	s->spawnedCraftCount = g_missionFgStats[flightGroup].spawnedCraftCount;
	memcpy(s->globalUnitCraftCount, g_missionGlobalUnitCraftCount, sizeof s->globalUnitCraftCount);
	s->regionIdx = regionIdx;
	for (int i = 0; i < 16; ++i)
		s->ranges[i] = *s_ranges[i];
	memcpy(s->rangeByGenus, g_objectSlotRangeByGenus, sizeof s->rangeByGenus);
	s->curCraft = g_curCraft;
	s->paiContext = g_paiContext;
	s->worldloc[0] = worldlocx;
	s->worldloc[1] = worldlocy;
	s->worldloc[2] = worldlocz;
	GameRand_SavePrimarySeed();
}

static void TestCraft_Restore(const TestCraftSaved* s, int flightGroup) {
	g_currentFlightGroupIdx = s->currentFlightGroupIdx;
	g_spawnTeamId = s->spawnTeamId;
	g_spawnIff = s->spawnIff;
	g_spawnFormationSpacing = s->spawnFormationSpacing;
	g_spawnRegionIdx = s->spawnRegionIdx;
	g_spawnGroupAI = s->spawnGroupAI;
	g_spawnOutOfHyperspaceFlag = s->spawnOutOfHyperspaceFlag;
	g_spawnStatus1 = s->spawnStatus1;
	g_spawnStatus2 = s->spawnStatus2;
	g_spawnLinkedObjectFlag = s->spawnLinkedObjectFlag;
	g_spawnFromMothershipFlag = s->spawnFromMothershipFlag;
	g_spawnUseExactPosition = s->spawnUseExactPosition;
	g_spawnCraftState = s->spawnCraftState;
	g_spawnLastAssignedIff = s->spawnLastAssignedIff;
	g_spawnFormation = s->spawnFormation;
	g_spawnLeaderObjIdx = s->spawnLeaderObjIdx;
	g_spawnYaw = s->spawnYaw;
	g_spawnPitch = s->spawnPitch;
	g_spawnCraftOrdinal = s->spawnCraftOrdinal;
	g_spawnObjectType = s->spawnObjectType;
	g_spawnWorldX = s->spawnWorldX;
	g_spawnWorldY = s->spawnWorldY;
	g_spawnWorldZ = s->spawnWorldZ;
	g_spawnGenusId = s->spawnGenusId;
	g_missionFgStats[flightGroup].spawnedCraftCount = s->spawnedCraftCount;
	memcpy(g_missionGlobalUnitCraftCount, s->globalUnitCraftCount, sizeof s->globalUnitCraftCount);
	regionIdx = s->regionIdx;
	for (int i = 0; i < 16; ++i)
		*s_ranges[i] = s->ranges[i];
	memcpy(g_objectSlotRangeByGenus, s->rangeByGenus, sizeof s->rangeByGenus);
	g_curCraft = s->curCraft;
	g_paiContext = s->paiContext;
	worldlocx = s->worldloc[0];
	worldlocy = s->worldloc[1];
	worldlocz = s->worldloc[2];
	GameRand_RestorePrimarySeed();
}

/* Removes the test craft from the game, as a departure does, without recording an outcome. */
static void TestCraft_RemoveCraft(void) {
	const int slot = s_slot;
	s_slot = -1;
	if (slot < 0 || !XwaFlightTask_IsActive() || g_objectTable == NULL)
		return;
	ObjectRecord* object = &g_objectTable[slot];
	if (object->objectType != s_type || object->objectSignature != s_signature)
		return;
	if (object->mobj != NULL && object->mobj->pCraft != NULL)
		Craft_ClearEffectiveAiObjectLink(object->mobj->pCraft);
	object->objectType = OBJ_None;
}

int XwaTestCraft_Create(int objectType, int region, const int32_t world[3], const float forward[3],
						char* message, size_t message_size) {
	message[0] = '\0';
	if (!XwaPort_DebugPausesGame() || !XwaFlightTask_IsActive() || g_objectTable == NULL) {
		snprintf(message, message_size, "A test craft can only be made while the editor pauses the game.");
		return -1;
	}
	if (!XwaTestCraft_TypeAllowed(objectType)) {
		snprintf(message, message_size, "This type can't be a test craft.");
		return -1;
	}
	if (region < 0 || region >= g_missionRegionCount) {
		snprintf(message, message_size, "The camera isn't in a region of the mission.");
		return -1;
	}
	TestCraft_RemoveCraft();
	if (!TestCraft_LoadModel(objectType, message, message_size)) {
		XwaPort_CapturePausedFlight();
		return -1;
	}

	/* the player's flight group gives the craft its side */
	const int playerSlot = g_players[g_localPlayer].objectIndex;
	const int flightGroup = playerSlot >= 0 ? g_objectTable[playerSlot].flightGroupIdx : 0;
	const XwaFlightGroup* fg = &g_missionFlightGroups[flightGroup].fg;
	TestCraftSaved saved;
	TestCraft_Save(&saved, flightGroup);

	/* The settings of the arrival code (Mission_SpawnFlightGroupWaveCraft), with the hangar's linked-object
	   setting, which gives the craft no AI plan, and an exact position. Its number in its group is past the
	   group's craft count, so that it isn't the group's special cargo. */
	g_currentFlightGroupIdx = (uint16_t)flightGroup;
	g_spawnIff = fg->iff;
	g_spawnTeamId = fg->team;
	g_spawnStatus1 = fg->status1;
	g_spawnStatus2 = fg->status2;
	g_spawnGroupAI = fg->groupAI;
	g_spawnGenusId = (ModelGenusId)g_objectTypes[objectType].genusId;
	g_spawnCraftState = CRAFT_STATE_NORMAL;
	g_spawnFormation = 0;
	g_spawnFormationSpacing = 0;
	g_spawnLeaderObjIdx = -1;
	g_spawnFromMothershipFlag = 0;
	g_spawnOutOfHyperspaceFlag = 0;
	g_spawnLinkedObjectFlag = 1;
	g_spawnCraftOrdinal = fg->numberOfCraft;
	if (g_spawnCraftOrdinal == fg->specialCargoCraft)
		++g_spawnCraftOrdinal;
	g_spawnUseExactPosition = 1;
	g_spawnWorldX = world[0];
	g_spawnWorldY = world[1];
	g_spawnWorldZ = world[2];
	/* FVIEW_calcrotatemove's angles: the yaw turns from +Y toward +X, and the pitch is the angle from +Z, a
	   quarter turn when level */
	const float turn = 65536.0f / 6.28318530718f;
	g_spawnYaw = (Q16Angle)(int32_t)lroundf(atan2f(forward[0], forward[1]) * turn);
	g_spawnPitch = (Q16Angle)(int32_t)lroundf(acosf(fmaxf(-1.0f, fminf(1.0f, forward[2]))) * turn);
	g_spawnRegionIdx = (uint8_t)region;
	Mission_SetActiveRegionObjectRanges(region);

	const int slot = (int16_t)Mission_InitFlightGroupObjectSlot((uint16_t)objectType, 0xFFFF);
	if (slot >= 0) {
		ObjectRecord* object = &g_objectTable[slot];
		object->roll = 0;
		object->angleD = 0;
		object->mobj->speed = 0;
		object->mobj->speedRemainder = 0;
		object->mobj->pCraft->throttleSpeed = 0;
		FVIEW_calcrotatemove(object->pitch, object->yaw, object);
		FVIEW_calcrotateorient(object->roll, object->angleD, object);
		/* the game registers the markings of the crafts it shows after its frame, which doesn't run */
		XwaSkins_UseMarkings((uint16_t)objectType, object->mobj->nodeSwitchIndex);
		s_slot = slot;
		s_type = (uint16_t)objectType;
		s_signature = object->objectSignature;
	}
	TestCraft_Restore(&saved, flightGroup);
	if (slot < 0)
		snprintf(message, message_size, "This region can't hold another craft.");
	XwaPort_CapturePausedFlight();
	return slot;
}

void XwaTestCraft_Remove(void) {
	if (s_slot < 0)
		return;
	TestCraft_RemoveCraft();
	XwaPort_CapturePausedFlight();
}

int XwaTestCraft_Slot(void) { return s_slot; }
