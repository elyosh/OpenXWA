#include "xwa_runtime/runtime/world_state.h"

#include "aeron/byte_order.h"
#include "aeron/log.h"
#include "xwa/assets/object_type_info.h"
#include "xwa/flight/ai/pai_plan.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/object/collision.h"
#include "xwa/flight/yard.h"
#include "xwa/util/random.h"
#include "xwa_runtime/models/effect_records.h"
#include "xwa_runtime/models/model_roles.h"
#include "xwa_runtime/net/flight_checkpoint.h"
#include "xwa_runtime/runtime/original_film.h"

#include <string.h>

size_t g_xwaWorldStateBufferCapacity;
XwaWorldStateSections g_xwaWorldStateSections;

typedef char xwa_flight_serialized_object_record_size[(sizeof(FlightSerializedObjectRecord) == 39) ? 1 : -1];
typedef char xwa_flight_serialized_mobile_object_size[(sizeof(FlightSerializedMobileObject) == 229) ? 1 : -1];
typedef char xwa_flight_serialized_craft_data_size[(sizeof(FlightSerializedCraftData) == 1017) ? 1 : -1];
typedef char xwa_flight_serialized_warhead_guidance_state_size
	[(sizeof(FlightSerializedWarheadGuidanceState) == 10) ? 1 : -1];
typedef char xwa_flight_serialized_mobile_object_char_data_size
	[(sizeof(FlightSerializedMobileObjectCharData) == 114) ? 1 : -1];
typedef char
	xwa_flight_serialized_proximity_list_size[(sizeof(FlightSerializedProximityList) == 101) ? 1 : -1];
typedef char xwa_flight_serialized_mission_state_block_size
	[(sizeof(FlightSerializedMissionStateBlock) == 0x2D32) ? 1 : -1];

/* Offsets from the IDB types ObjectRecord, MobileObject,
   MobileObjectProximityList and MissionFlightRuntimeState, and from the
   addresses of the mission globals. */
#define XWA_FLIGHT_SERIALIZED_OFFSET(type, field, offset)                                                    \
	typedef char xwa_flight_serialized_offset_##type##_##field[(offsetof(type, field) == (offset)) ? 1 : -1]
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedObjectRecord, objectType, 0x02);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedObjectRecord, world_x, 0x07);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedObjectRecord, yaw, 0x13);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedObjectRecord, playerOwnerIdx, 0x1F);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedObjectRecord, mobj, 0x23);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, proximityList, 0x16);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, rollImpulseRate, 0x7B);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, speed, 0x85);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, damageAmount, 0x89);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, collisionObjIdx, 0x9C);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, velocityOverrideActive, 0xA0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, spinAxisX, 0xB3);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, moveX, 0xC0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, orientMatrixDirty, 0xC6);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, cachedUpZ, 0xD7);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, pWarheadGuidance, 0xD9);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, pCraft, 0xDD);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, pCharData, 0xE1);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedProximityList, score, 0x01);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedProximityList, objIdx, 0x41);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedProximityList, overflowScore, 0x61);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, missionElapsedClock, 0x8053F4 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, nextObjectSignature, 0x805404 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, flightDifficulty, 0x80540A - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, craftImpactBounceEnabled,
							 0x805415 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, connectedPlayerCount, 0x805416 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, teamScores, 0x80541E - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, globalGoalStatusUnused,
							 0x80541E + 0x2621 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, globalGoalTriggerCounts,
							 0x80541E + 0x2660 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, teamReinforcementCalled,
							 0x80541E + 0x287C - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, missionMessageTriggered, 0x807CA4 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, missionMessageDelayCountdown,
							 0x807CE4 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, missionGlobalUnitCraftCount,
							 0x807DE4 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, activeMissionRegionCount,
							 0x807E84 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, missionRegionHyperPoints,
							 0x807E88 - 0x8053E0);
#undef XWA_FLIGHT_SERIALIZED_OFFSET

static FlightSerializedMissionStateBlock g_flightSerializedMissionStateBlock;
static uint8_t g_flightSerializedYardContextBlock[sizeof(YardContext)];

/* The world state stores each pointer into a pool as a byte offset plus 1,
 * or 0 for NULL. The offsets use the original's record sizes, which are
 * smaller than the port's (ObjectRecord 39 bytes, MobileObject 229, CraftData
 * 1017, WarheadGuidanceState 10, MobileObjectCharData 114). So an offset is
 * the entry index times the original record size, not a port byte offset. */
enum {
	FLIGHT_ORIGINAL_OBJECT_RECORD_SIZE = 39,
	FLIGHT_ORIGINAL_MOBILE_OBJECT_SIZE = 229,
	FLIGHT_ORIGINAL_CRAFT_DATA_SIZE = 1017,
	FLIGHT_ORIGINAL_WARHEAD_GUIDANCE_SIZE = 10,
	FLIGHT_ORIGINAL_CHAR_DATA_SIZE = 114,
};

static uint32_t XwaWorldState_EncodeEntry(const void* ptr, const void* base, size_t entrySize,
										  uint32_t originalSize) {
	if (ptr == NULL) {
		return 0;
	}

	return (uint32_t)((size_t)((const uint8_t*)ptr - (const uint8_t*)base) / entrySize * originalSize + 1u);
}

/* Returns NULL and logs an error when the offset doesn't point to one of the
   pool's `count` entries. Only a damaged film, or one recorded with another
   layout, does that. */
static void* XwaWorldState_DecodeEntry(uint32_t encoded, void* base, size_t entrySize, uint32_t originalSize,
									   size_t count, const char* pool) {
	uint32_t index;

	if (encoded == 0) {
		return NULL;
	}
	index = (encoded - 1u) / originalSize;
	if ((encoded - 1u) % originalSize != 0 || index >= count) {
		Aeron_LogError("xwa.film",
					   "world state: offset %u doesn't point to an entry of the %s pool (%u "
					   "entries); using a null pointer",
					   encoded - 1u, pool, (unsigned)count);
		return NULL;
	}
	return (uint8_t*)base + (size_t)index * entrySize;
}

#define FLIGHT_ENCODE_ENTRY(ptr, base, originalSize)                                                         \
	XwaWorldState_EncodeEntry((ptr), (base), sizeof(*(base)), (originalSize))
#define FLIGHT_DECODE_ENTRY(encoded, base, originalSize, count, pool)                                        \
	XwaWorldState_DecodeEntry((encoded), (base), sizeof(*(base)), (originalSize), (count), (pool))

/* The number of entries in the mobile object pool, as Mission_Init allocates it. */
static size_t XwaWorldState_MobileObjectCount(void) {
	return (size_t)g_localDebrisObjectSlotsTotal + g_localEffectObjectSlotsTotal +
		   g_regionMainObjectSlotsTotal;
}

static void XwaWorldState_WriteBlock(uint8_t** cursor, const void* src, size_t size) {
	memcpy(*cursor, src, size);
	*cursor += size;
}

/* Where XwaWorldState_Serialize writes. It counts every byte but copies
   only those that fit in `capacity`, so `size` ends as the size of the whole
   state, even when the buffer is too small for it. */
typedef struct XwaWorldStateWriter {
	uint8_t* buffer;
	size_t capacity;
	size_t size;
} XwaWorldStateWriter;

static void XwaWorldState_Write(XwaWorldStateWriter* writer, const void* src, size_t size) {
	if (size != 0 && writer->size <= writer->capacity && size <= writer->capacity - writer->size) {
		memcpy(writer->buffer + writer->size, src, size);
	}
	writer->size += size;
}

static void XwaWorldState_SerializeObjectRecord(FlightSerializedObjectRecord* dst, const ObjectRecord* src) {
	dst->objectSignature = src->objectSignature;
	dst->objectType = (uint16_t)src->objectType;
	dst->genusId = (uint8_t)src->genusId;
	dst->flightGroupIdx = src->flightGroupIdx;
	dst->regionIdx = src->regionIdx;
	dst->world_x = src->world_x;
	dst->world_y = src->world_y;
	dst->world_z = src->world_z;
	dst->yaw = src->yaw;
	dst->pitch = src->pitch;
	dst->roll = src->roll;
	dst->angleD = src->angleD;
	dst->typeSpecificWord = src->typeSpecificWord;
	dst->typeSpecificByte0 = src->typeSpecificByte[0];
	dst->typeSpecificByte1 = src->typeSpecificByte[1];
	dst->playerOwnerIdx = src->playerOwnerIdx;
	dst->mobj = FLIGHT_ENCODE_ENTRY(src->mobj, g_mobileObjectPoolBase, FLIGHT_ORIGINAL_MOBILE_OBJECT_SIZE);
}

static void XwaWorldState_SerializeProximityList(uint8_t dstBytes[101],
												 const MobileObjectProximityList* src) {
	FlightSerializedProximityList* dst;

	dst = (FlightSerializedProximityList*)dstBytes;
	dst->count = src->count;
	memcpy(dst->score, src->score, sizeof(dst->score));
	memcpy(dst->objIdx, src->objIdx, sizeof(dst->objIdx));
	dst->overflowScore = src->overflowScore;
}

static void XwaWorldState_SerializeMobileObject(FlightSerializedMobileObject* dst, const MobileObject* src) {
	dst->state = src->state;
	dst->motionFlags = src->motionFlags;
	dst->instanceExtent = src->instanceExtent;
	dst->simStateTimestamp = src->simStateTimestamp;
	dst->prevWorldX = src->prevWorldX;
	dst->prevWorldY = src->prevWorldY;
	dst->prevWorldZ = src->prevWorldZ;
	XwaWorldState_SerializeProximityList(dst->proximityList, &src->proximityList);
	dst->rollImpulseRate = src->rollImpulseRate;
	dst->spinRate = src->spinRate;
	dst->spinRateFrac = src->spinRateFrac;
	dst->spinDecelRate = src->spinDecelRate;
	dst->spinAngleQ16 = src->spinAngleQ16;
	dst->speed = src->speed;
	dst->speedRemainder = src->speedRemainder;
	dst->damageAmount = src->damageAmount;
	dst->lifetimeTimer = src->lifetimeTimer;
	dst->framesAlive = src->framesAlive;
	dst->sourceObjIdx = src->sourceObjIdx;
	dst->sourceObjectType = src->sourceObjectType;
	dst->iff = src->iff;
	dst->team = src->team;
	dst->nodeSwitchIndex = src->nodeSwitchIndex;
	dst->ejectionSpawnCount = src->ejectionSpawnCount;
	dst->collisionObjIdx = src->collisionObjIdx;
	dst->velocityOverrideActive = src->velocityOverrideActive;
	dst->velocityOverrideSpeed = src->velocityOverrideSpeed;
	dst->velocityOverrideElapsed = src->velocityOverrideElapsed;
	dst->velocityOverrideDuration = src->velocityOverrideDuration;
	dst->velocityOverrideDirX = src->velocityOverrideDirX;
	dst->velocityOverrideDirY = src->velocityOverrideDirY;
	dst->velocityOverrideDirZ = src->velocityOverrideDirZ;
	dst->renderOffsetX = src->renderOffsetX;
	dst->renderOffsetY = src->renderOffsetY;
	dst->renderOffsetZ = src->renderOffsetZ;
	dst->spinAxisX = src->spinAxisX;
	dst->spinAxisY = src->spinAxisY;
	dst->spinAxisZ = src->spinAxisZ;
	dst->moveVectorDirty = src->moveVectorDirty;
	dst->moveX = src->moveX;
	dst->moveY = src->moveY;
	dst->moveZ = src->moveZ;
	dst->orientMatrixDirty = src->orientMatrixDirty;
	dst->cachedFwdX = src->cachedFwdX;
	dst->cachedFwdY = src->cachedFwdY;
	dst->cachedFwdZ = src->cachedFwdZ;
	dst->cachedSideX = src->cachedSideX;
	dst->cachedSideY = src->cachedSideY;
	dst->cachedSideZ = src->cachedSideZ;
	dst->cachedUpX = src->cachedUpX;
	dst->cachedUpY = src->cachedUpY;
	dst->cachedUpZ = src->cachedUpZ;
	dst->pWarheadGuidance = FLIGHT_ENCODE_ENTRY(src->pWarheadGuidance, g_warheadGuidancePoolBase,
												FLIGHT_ORIGINAL_WARHEAD_GUIDANCE_SIZE);
	dst->pCraft = FLIGHT_ENCODE_ENTRY(src->pCraft, g_craftDataPoolBase, FLIGHT_ORIGINAL_CRAFT_DATA_SIZE);
	dst->pCharData =
		FLIGHT_ENCODE_ENTRY(src->pCharData, g_mobileObjectCharDataPool, FLIGHT_ORIGINAL_CHAR_DATA_SIZE);
}

/* The 1017-byte CraftData record keeps the original layout. The modern
 * CraftData grows its per-mesh, engine-emitter and rack arrays in place and
 * moves the componentState[49] byte to its own field, so each stock range is
 * copied to its original offset; the grown ranges travel in the world-state
 * extension block (XwaWorldState_WriteExtension). */
typedef struct FlightCraftWireRange {
	uint16_t wireOffset;
	uint16_t fieldOffset;
	uint16_t size;
} FlightCraftWireRange;

static const FlightCraftWireRange g_flightCraftWireRanges[] = {
	{ 0x000, 0, 0x22E },                                /* prefix */
	{ 0x22E, offsetof(CraftData, componentState), 49 }, /* 0x25F: anim frame */
	{ 0x260, offsetof(CraftData, meshRotation), XWA_STOCK_MESH_SLOT_COUNT },
	{ 0x292, offsetof(CraftData, componentHp), XWA_STOCK_MESH_SLOT_COUNT },
	{ 0x2C4, offsetof(CraftData, playerCommandAvoidTargetObjIdx), 0x2CF - 0x2C4 },
	{ 0x2CF, offsetof(CraftData, engineEmitterHealth), XWA_STOCK_ENGINE_EMITTER_COUNT },
	{ 0x2DF, offsetof(CraftData, warheadData), XWA_STOCK_WEAPON_SLOT_COUNT * sizeof(WarheadInventoryEntry) },
	{ 0x3BF, offsetof(CraftData, turretAim), 0x3F5 - 0x3BF },
};

typedef char xwa_flight_craft_wire_component_state[(offsetof(CraftData, componentState) == 0x22E) ? 1 : -1];
typedef char xwa_flight_craft_wire_between[(offsetof(CraftData, engineEmitterHealth) -
												offsetof(CraftData, playerCommandAvoidTargetObjIdx) ==
											0x2CF - 0x2C4)
											   ? 1
											   : -1];
typedef char
	xwa_flight_craft_wire_tail[(offsetof(CraftData, reserved3ED) + sizeof(((CraftData*)0)->reserved3ED) -
									offsetof(CraftData, turretAim) ==
								0x3F5 - 0x3BF)
								   ? 1
								   : -1];

enum {
	FLIGHT_SERIALIZED_CRAFT_ANIM_FRAME_OFFSET = 0x25F,
	FLIGHT_SERIALIZED_CRAFT_EFFECTIVE_LINK_OFFSET = 0x3F5
};

static void XwaWorldState_SerializeCraftData(FlightSerializedCraftData* dst, const CraftData* src) {
	uint32_t encodedLink;
	size_t range;

	memset(dst, 0, sizeof(*dst));
	for (range = 0; range < sizeof g_flightCraftWireRanges / sizeof g_flightCraftWireRanges[0]; ++range) {
		const FlightCraftWireRange* wire = &g_flightCraftWireRanges[range];
		memcpy(&dst->bytes[wire->wireOffset], (const uint8_t*)src + wire->fieldOffset, wire->size);
	}
	dst->bytes[FLIGHT_SERIALIZED_CRAFT_ANIM_FRAME_OFFSET] = XWA_CRAFT_ANIM_FRAME(src);
	encodedLink =
		FLIGHT_ENCODE_ENTRY(src->effectiveAiObjectLink, g_objectTable, FLIGHT_ORIGINAL_OBJECT_RECORD_SIZE);
	Aeron_WriteU32Le(&dst->bytes[FLIGHT_SERIALIZED_CRAFT_EFFECTIVE_LINK_OFFSET], encodedLink);
}

static void XwaWorldState_SerializeWarheadGuidance(FlightSerializedWarheadGuidanceState* dst,
												   const WarheadGuidanceState* src) {
	memcpy(&dst->bytes[0], &src->sourcePlayerIdx, 4);
	memcpy(&dst->bytes[4], &src->targetObjIdx, 4);
	memcpy(&dst->bytes[8], &src->minSpeed, 2);
}

static void XwaWorldState_BuildMissionStateBlock(FlightSerializedMissionStateBlock* block) {
	const MissionFlightRuntimeState* state = &g_missionFlightRuntimeState;

	memset(block, 0, sizeof(*block));
	block->missionFormatVersion = g_missionFormatVersion;
	block->flightMissionEndPending = g_flightMissionEndPending;
	block->provingGroundsModeActive = g_provingGroundsModeActive;
	block->missionStateByte8053E6 = g_missionStateByte8053E6;
	block->yardChallengeMode = g_yardChallengeMode;
	block->unusedMissionInitStateWord[0] = g_unusedMissionInitStateWord0;
	block->unusedMissionInitStateWord[1] = g_unusedMissionInitStateWord1;
	block->unusedMissionInitStateWord[2] = g_unusedMissionInitStateWord2;
	block->unusedMissionInitStateWord[3] = g_unusedMissionInitStateWord3;
	block->unusedMissionInitStateWord[4] = g_unusedMissionInitStateWord4;
	block->unusedMissionInitStateWord[5] = g_unusedMissionInitStateWord5;
	block->missionElapsedClock = g_missionElapsedClock;
	block->missionCountdownClock = g_missionCountdownClock;
	block->nextObjectSignature = g_nextObjectSignature;
	block->unusedMissionInitStateDword805406 = (uint32_t)g_unusedMissionInitStateDword805406;
	block->flightDifficulty = g_flightDifficulty;
	block->flightCollisionsEnabled = g_flightCollisionsEnabled;
	block->flightCraftJumpingEnabled = g_flightCraftJumpingEnabled;
	block->missionRandomVariationEnabled = g_missionRandomVariationEnabled;
	block->flightLocatePlayersEnabled = g_flightLocatePlayersEnabled;
	block->aiOpponentsEnabled = g_aiOpponentsEnabled;
	block->playerFlightGroupWaveMode = g_playerFlightGroupWaveMode;
	block->missionTimeLimitActive = g_missionTimeLimitActive;
	block->teamVictoryTimeLimitMinutes = g_teamVictoryTimeLimitMinutes;
	block->teamVictoryTimeLimitStarted = g_teamVictoryTimeLimitStarted;
	block->craftImpactBounceEnabled = g_craftImpactBounceEnabled;
	block->connectedPlayerCount = g_connectedPlayerCount;
	block->maxConnectedPlayerCountThisMission = g_maxConnectedPlayerCountThisMission;
	memcpy(block->teamScores, state->teamScores, sizeof(block->teamScores));
	memcpy(block->teamKillStats, state->teamKillStats, sizeof(block->teamKillStats));
	memcpy(block->teamFgCounters, state->teamFgCounters, sizeof(block->teamFgCounters));
	memcpy(block->teamFgDesignationCode, state->teamFgDesignationCode, sizeof(block->teamFgDesignationCode));
	block->globalPrimaryGoalStatus = state->globalPrimaryGoalStatus;
	block->globalGoalStatusUnused = state->globalGoalStatusUnused;
	block->globalBonusGoalStatus = state->globalBonusGoalStatus;
	memcpy(block->teamGlobalGoalState, state->teamGlobalGoalState, sizeof(block->teamGlobalGoalState));
	memcpy(block->teamGoalStatus, state->teamGoalStatus, sizeof(block->teamGoalStatus));
	memcpy(block->globalGoalTriggerCounts, state->globalGoalTriggerCounts,
		   sizeof(block->globalGoalTriggerCounts));
	memcpy(block->teamMissionCompletionTimeSeconds, state->teamMissionCompletionTimeSeconds,
		   sizeof(block->teamMissionCompletionTimeSeconds));
	memcpy(block->teamHasCountableCraft, state->teamHasCountableCraft, sizeof(block->teamHasCountableCraft));
	memcpy(block->teamActiveGoalSequence, state->teamActiveGoalSequence,
		   sizeof(block->teamActiveGoalSequence));
	memcpy(block->teamReinforcementCalled, state->teamReinforcementCalled,
		   sizeof(block->teamReinforcementCalled));
	memcpy(block->missionMessageTriggered, g_missionMessageTriggered, sizeof(block->missionMessageTriggered));
	memcpy(block->missionMessageDelayCountdown, g_missionMessageDelayCountdown,
		   sizeof(block->missionMessageDelayCountdown));
	memcpy(block->missionGlobalUnitCraftCount, g_missionGlobalUnitCraftCount,
		   sizeof(block->missionGlobalUnitCraftCount));
	block->activeMissionRegionCount = g_activeMissionRegionCount;
	memcpy(&block->missionRegionHyperPoints, &g_missionRegionHyperPoints, sizeof(g_missionRegionHyperPoints));
}

static void XwaWorldState_RestoreObjectRecord(ObjectRecord* dst, const FlightSerializedObjectRecord* src) {
	dst->objectSignature = src->objectSignature;
	dst->objectType = (ObjectTypeId)src->objectType;
	dst->genusId = src->genusId;
	dst->flightGroupIdx = src->flightGroupIdx;
	dst->regionIdx = src->regionIdx;
	dst->world_x = src->world_x;
	dst->world_y = src->world_y;
	dst->world_z = src->world_z;
	dst->yaw = src->yaw;
	dst->pitch = src->pitch;
	dst->roll = src->roll;
	dst->angleD = src->angleD;
	dst->typeSpecificWord = src->typeSpecificWord;
	dst->typeSpecificByte[0] = src->typeSpecificByte0;
	dst->typeSpecificByte[1] = src->typeSpecificByte1;
	dst->playerOwnerIdx = src->playerOwnerIdx;
	dst->mobj = (MobileObject*)FLIGHT_DECODE_ENTRY(src->mobj, g_mobileObjectPoolBase,
												   FLIGHT_ORIGINAL_MOBILE_OBJECT_SIZE,
												   XwaWorldState_MobileObjectCount(), "mobile object");
}

static void XwaWorldState_RestoreProximityList(MobileObjectProximityList* dst, const uint8_t srcBytes[101]) {
	const FlightSerializedProximityList* src;

	src = (const FlightSerializedProximityList*)srcBytes;
	dst->count = src->count;
	memcpy(dst->score, src->score, sizeof(dst->score));
	memcpy(dst->objIdx, src->objIdx, sizeof(dst->objIdx));
	dst->overflowScore = src->overflowScore;
}

static void XwaWorldState_RestoreMobileObject(MobileObject* dst, const FlightSerializedMobileObject* src) {
	dst->state = src->state;
	dst->motionFlags = src->motionFlags;
	dst->instanceExtent = src->instanceExtent;
	dst->simStateTimestamp = src->simStateTimestamp;
	dst->prevWorldX = src->prevWorldX;
	dst->prevWorldY = src->prevWorldY;
	dst->prevWorldZ = src->prevWorldZ;
	XwaWorldState_RestoreProximityList(&dst->proximityList, src->proximityList);
	dst->rollImpulseRate = src->rollImpulseRate;
	dst->spinRate = src->spinRate;
	dst->spinRateFrac = src->spinRateFrac;
	dst->spinDecelRate = src->spinDecelRate;
	dst->spinAngleQ16 = src->spinAngleQ16;
	dst->speed = src->speed;
	dst->speedRemainder = src->speedRemainder;
	dst->damageAmount = src->damageAmount;
	dst->lifetimeTimer = src->lifetimeTimer;
	dst->framesAlive = src->framesAlive;
	dst->sourceObjIdx = src->sourceObjIdx;
	dst->sourceObjectType = src->sourceObjectType;
	dst->iff = src->iff;
	dst->team = src->team;
	dst->nodeSwitchIndex = src->nodeSwitchIndex;
	dst->ejectionSpawnCount = src->ejectionSpawnCount;
	dst->collisionObjIdx = src->collisionObjIdx;
	dst->velocityOverrideActive = src->velocityOverrideActive;
	dst->velocityOverrideSpeed = src->velocityOverrideSpeed;
	dst->velocityOverrideElapsed = src->velocityOverrideElapsed;
	dst->velocityOverrideDuration = src->velocityOverrideDuration;
	dst->velocityOverrideDirX = src->velocityOverrideDirX;
	dst->velocityOverrideDirY = src->velocityOverrideDirY;
	dst->velocityOverrideDirZ = src->velocityOverrideDirZ;
	dst->renderOffsetX = src->renderOffsetX;
	dst->renderOffsetY = src->renderOffsetY;
	dst->renderOffsetZ = src->renderOffsetZ;
	dst->spinAxisX = src->spinAxisX;
	dst->spinAxisY = src->spinAxisY;
	dst->spinAxisZ = src->spinAxisZ;
	dst->moveVectorDirty = src->moveVectorDirty;
	dst->moveX = src->moveX;
	dst->moveY = src->moveY;
	dst->moveZ = src->moveZ;
	dst->orientMatrixDirty = src->orientMatrixDirty;
	dst->cachedFwdX = src->cachedFwdX;
	dst->cachedFwdY = src->cachedFwdY;
	dst->cachedFwdZ = src->cachedFwdZ;
	dst->cachedSideX = src->cachedSideX;
	dst->cachedSideY = src->cachedSideY;
	dst->cachedSideZ = src->cachedSideZ;
	dst->cachedUpX = src->cachedUpX;
	dst->cachedUpY = src->cachedUpY;
	dst->cachedUpZ = src->cachedUpZ;
	dst->pWarheadGuidance = (WarheadGuidanceState*)FLIGHT_DECODE_ENTRY(
		src->pWarheadGuidance, g_warheadGuidancePoolBase, FLIGHT_ORIGINAL_WARHEAD_GUIDANCE_SIZE,
		(size_t)g_projectileObjectSlotsTotal + 1, "warhead guidance");
	dst->pCraft = (CraftData*)FLIGHT_DECODE_ENTRY(
		src->pCraft, g_craftDataPoolBase, FLIGHT_ORIGINAL_CRAFT_DATA_SIZE, g_craftObjectSlotsTotal, "craft");
	dst->pCharData = (MobileObjectCharData*)FLIGHT_DECODE_ENTRY(
		src->pCharData, g_mobileObjectCharDataPool, FLIGHT_ORIGINAL_CHAR_DATA_SIZE,
		g_mobileObjectCharDataCount, "character data");
}

static void XwaWorldState_RestoreCraftData(CraftData* dst, const FlightSerializedCraftData* src) {
	uint32_t encodedLink;
	size_t range;

	for (range = 0; range < sizeof g_flightCraftWireRanges / sizeof g_flightCraftWireRanges[0]; ++range) {
		const FlightCraftWireRange* wire = &g_flightCraftWireRanges[range];
		memcpy((uint8_t*)dst + wire->fieldOffset, &src->bytes[wire->wireOffset], wire->size);
	}
	XWA_CRAFT_ANIM_FRAME(dst) = src->bytes[FLIGHT_SERIALIZED_CRAFT_ANIM_FRAME_OFFSET];
	encodedLink = Aeron_ReadU32Le(&src->bytes[FLIGHT_SERIALIZED_CRAFT_EFFECTIVE_LINK_OFFSET]);
	dst->effectiveAiObjectLink = (ObjectRecord*)FLIGHT_DECODE_ENTRY(
		encodedLink, g_objectTable, FLIGHT_ORIGINAL_OBJECT_RECORD_SIZE, g_objectTableSlotCount, "object");
}

/* World-state extension block (modern port; no original counterpart). It
 * carries the CraftData fields that the original doesn't have, after the last
 * original item (g_players):
 *   u8 magic[4] 'XWEX', u8 version 2, u16 record count, then per record, for
 *   craft whose model is a GLB replacement: u16 object slot,
 *   componentState[49..254], meshRotation[50..254], componentHp[50..254],
 *   engineEmitterHealth[16..254], warheadData[16..119];
 *   then u16 articulation record count, then per record, for craft whose
 *   articulation state isn't 0 (its value at spawn): u16 object slot,
 *   articulationTicks[6], articulationMotion, articulationAngles[255].
 * Version 1 has no articulation records. Without such craft no block is
 * written, so the state matches the original's byte for byte. */
static const uint8_t g_flightWorldExtensionMagic[4] = { 'X', 'W', 'E', 'X' };
enum {
	FLIGHT_WORLD_EXTENSION_VERSION = 2,
	FLIGHT_WORLD_EXTENSION_HEADER_SIZE = 7,
	FLIGHT_WORLD_EXTENSION_RECORD_SIZE =
		2 + (XWA_CRAFT_MESH_SLOT_COUNT - 49) + 2 * (XWA_CRAFT_MESH_SLOT_COUNT - XWA_STOCK_MESH_SLOT_COUNT) +
		(XWA_CRAFT_ENGINE_EMITTER_COUNT - XWA_STOCK_ENGINE_EMITTER_COUNT) +
		(XWA_CRAFT_WEAPON_SLOT_COUNT - XWA_STOCK_WEAPON_SLOT_COUNT) * (int)sizeof(WarheadInventoryEntry),
	FLIGHT_WORLD_EXTENSION_ARTICULATION_RECORD_SIZE = 2 + (int)sizeof(((CraftData*)0)->articulationTicks) +
													  1 + (int)sizeof(((CraftData*)0)->articulationAngles),
};
typedef char xwa_flight_world_extension_record_size[(FLIGHT_WORLD_EXTENSION_RECORD_SIZE == 2313) ? 1 : -1];
typedef char xwa_flight_world_extension_articulation_record_size
	[(FLIGHT_WORLD_EXTENSION_ARTICULATION_RECORD_SIZE == 525) ? 1 : -1];

size_t XwaWorldState_ExtensionCapacity(void) {
	const size_t extension =
		FLIGHT_WORLD_EXTENSION_HEADER_SIZE + 2 +
		(size_t)(FLIGHT_WORLD_EXTENSION_RECORD_SIZE + FLIGHT_WORLD_EXTENSION_ARTICULATION_RECORD_SIZE) *
			g_craftObjectSlotsTotal;
	/* A film from the original game is read into this buffer before its craft
	   records are converted, and those records can be larger (see
	   original_film.h). */
	const size_t originalFilm =
		(size_t)(XwaOriginalFilm_CraftRecordSize() - FLIGHT_ORIGINAL_CRAFT_DATA_SIZE) *
		g_craftObjectSlotsTotal;

	return (extension > originalFilm ? extension : originalFilm) +
		   (XwaFlightCheckpoint_IsUsed() ? XwaFlightCheckpoint_Maximum() : 0);
}

typedef struct FlightWorldExtensionRange {
	uint16_t fieldOffset;
	uint16_t size;
} FlightWorldExtensionRange;

static const FlightWorldExtensionRange g_flightWorldExtensionRanges[] = {
	{ offsetof(CraftData, componentState) + 49, XWA_CRAFT_MESH_SLOT_COUNT - 49 },
	{ offsetof(CraftData, meshRotation) + XWA_STOCK_MESH_SLOT_COUNT,
	  XWA_CRAFT_MESH_SLOT_COUNT - XWA_STOCK_MESH_SLOT_COUNT },
	{ offsetof(CraftData, componentHp) + XWA_STOCK_MESH_SLOT_COUNT,
	  XWA_CRAFT_MESH_SLOT_COUNT - XWA_STOCK_MESH_SLOT_COUNT },
	{ offsetof(CraftData, engineEmitterHealth) + XWA_STOCK_ENGINE_EMITTER_COUNT,
	  XWA_CRAFT_ENGINE_EMITTER_COUNT - XWA_STOCK_ENGINE_EMITTER_COUNT },
	{ offsetof(CraftData, warheadData) + XWA_STOCK_WEAPON_SLOT_COUNT * sizeof(WarheadInventoryEntry),
	  (XWA_CRAFT_WEAPON_SLOT_COUNT - XWA_STOCK_WEAPON_SLOT_COUNT) * sizeof(WarheadInventoryEntry) },
};

/* Returns the craft in `slot` if the world state saves its CraftData, or
   NULL. */
static CraftData* XwaWorldState_SerializedCraft(uint32_t slot) {
	const ObjectRecord* obj = &g_objectTable[slot];

	if (obj->objectType == OBJ_None || obj->mobj == NULL || obj->mobj->pCraft == NULL ||
		(g_objectTypes[(uint16_t)obj->objectType].recordFlags & 4u) != 0) {
		return NULL;
	}
	return obj->mobj->pCraft;
}

static int XwaWorldState_HasArticulation(const CraftData* craft) {
	size_t i;

	if (craft->articulationMotion != 0) {
		return 1;
	}
	for (i = 0; i < sizeof craft->articulationTicks / sizeof craft->articulationTicks[0]; ++i) {
		if (craft->articulationTicks[i] != 0) {
			return 1;
		}
	}
	for (i = 0; i < sizeof craft->articulationAngles / sizeof craft->articulationAngles[0]; ++i) {
		if (craft->articulationAngles[i] != 0) {
			return 1;
		}
	}
	return 0;
}

/* One record of the extension block: the slot, then the craft's extension
   ranges. */
static void XwaWorldState_WriteExtensionRecord(XwaWorldStateWriter* writer, uint16_t objectSlot,
											   const CraftData* craft) {
	size_t range;

	XwaWorldState_Write(writer, &objectSlot, sizeof objectSlot);
	for (range = 0; range < sizeof g_flightWorldExtensionRanges / sizeof g_flightWorldExtensionRanges[0];
		 ++range) {
		XwaWorldState_Write(writer, (const uint8_t*)craft + g_flightWorldExtensionRanges[range].fieldOffset,
							g_flightWorldExtensionRanges[range].size);
	}
}

size_t XwaWorldState_ExtensionRecordSize(void) { return FLIGHT_WORLD_EXTENSION_RECORD_SIZE; }

void XwaWorldState_EncodeExtensionRecord(uint8_t* dst, uint16_t objectSlot, const CraftData* craft) {
	XwaWorldStateWriter writer;

	writer.buffer = dst;
	writer.capacity = FLIGHT_WORLD_EXTENSION_RECORD_SIZE;
	writer.size = 0;
	XwaWorldState_WriteExtensionRecord(&writer, objectSlot, craft);
}

size_t XwaWorldState_EncodeExtensionBlock(uint8_t* dst, const uint8_t* records, uint16_t count) {
	uint8_t* cursor = dst;
	const uint16_t articulationCount = 0;

	XwaWorldState_WriteBlock(&cursor, g_flightWorldExtensionMagic, sizeof g_flightWorldExtensionMagic);
	*cursor++ = FLIGHT_WORLD_EXTENSION_VERSION;
	XwaWorldState_WriteBlock(&cursor, &count, sizeof count);
	XwaWorldState_WriteBlock(&cursor, records, (size_t)count * FLIGHT_WORLD_EXTENSION_RECORD_SIZE);
	XwaWorldState_WriteBlock(&cursor, &articulationCount, sizeof articulationCount);
	return (size_t)(cursor - dst);
}

static void XwaWorldState_WriteExtension(XwaWorldStateWriter* writer) {
	uint32_t slot;
	uint16_t count = 0;
	uint16_t articulationCount = 0;
	const uint8_t version = FLIGHT_WORLD_EXTENSION_VERSION;

	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		const CraftData* craft = XwaWorldState_SerializedCraft(slot);

		if (craft == NULL) {
			continue;
		}
		if (XwaModelRole_IsReplacement((unsigned short)g_objectTable[slot].objectType)) {
			++count;
		}
		if (XwaWorldState_HasArticulation(craft)) {
			++articulationCount;
		}
	}
	if (count == 0 && articulationCount == 0) {
		return;
	}
	XwaWorldState_Write(writer, g_flightWorldExtensionMagic, sizeof g_flightWorldExtensionMagic);
	XwaWorldState_Write(writer, &version, sizeof version);
	XwaWorldState_Write(writer, &count, sizeof count);
	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		const CraftData* craft = XwaWorldState_SerializedCraft(slot);

		if (craft == NULL || !XwaModelRole_IsReplacement((unsigned short)g_objectTable[slot].objectType)) {
			continue;
		}
		XwaWorldState_WriteExtensionRecord(writer, (uint16_t)slot, craft);
	}
	XwaWorldState_Write(writer, &articulationCount, sizeof articulationCount);
	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		const CraftData* craft = XwaWorldState_SerializedCraft(slot);
		const uint16_t objectSlot = (uint16_t)slot;

		if (craft == NULL || !XwaWorldState_HasArticulation(craft)) {
			continue;
		}
		XwaWorldState_Write(writer, &objectSlot, sizeof objectSlot);
		XwaWorldState_Write(writer, craft->articulationTicks, sizeof craft->articulationTicks);
		XwaWorldState_Write(writer, &craft->articulationMotion, sizeof craft->articulationMotion);
		XwaWorldState_Write(writer, craft->articulationAngles, sizeof craft->articulationAngles);
	}
}

/* Resets the extension ranges of every saved craft to their spawn values, then
   applies the extension block at `cursor` if the world state contains one. */
static void XwaWorldState_RestoreExtension(const uint8_t* cursor) {
	const uint8_t* end = g_worldStateBuffer + g_worldStateSize;
	uint32_t slot;
	uint16_t count;
	uint16_t record;
	uint8_t version;

	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		CraftData* craft = XwaWorldState_SerializedCraft(slot);

		if (craft == NULL) {
			continue;
		}
		memset(&craft->componentState[49], 0, XWA_CRAFT_MESH_SLOT_COUNT - 49);
		memset(&craft->meshRotation[XWA_STOCK_MESH_SLOT_COUNT], 0,
			   XWA_CRAFT_MESH_SLOT_COUNT - XWA_STOCK_MESH_SLOT_COUNT);
		memset(&craft->componentHp[XWA_STOCK_MESH_SLOT_COUNT], 0xFF,
			   XWA_CRAFT_MESH_SLOT_COUNT - XWA_STOCK_MESH_SLOT_COUNT);
		memset(&craft->engineEmitterHealth[XWA_STOCK_ENGINE_EMITTER_COUNT], 0,
			   XWA_CRAFT_ENGINE_EMITTER_COUNT - XWA_STOCK_ENGINE_EMITTER_COUNT);
		memset(&craft->warheadData[XWA_STOCK_WEAPON_SLOT_COUNT], 0,
			   (XWA_CRAFT_WEAPON_SLOT_COUNT - XWA_STOCK_WEAPON_SLOT_COUNT) * sizeof(WarheadInventoryEntry));
		memset(craft->articulationTicks, 0, sizeof craft->articulationTicks);
		craft->articulationMotion = 0;
		memset(craft->articulationAngles, 0, sizeof craft->articulationAngles);
	}
	if (cursor < g_worldStateBuffer || end - cursor < FLIGHT_WORLD_EXTENSION_HEADER_SIZE ||
		memcmp(cursor, g_flightWorldExtensionMagic, sizeof g_flightWorldExtensionMagic) != 0 ||
		(cursor[4] != 1 && cursor[4] != FLIGHT_WORLD_EXTENSION_VERSION)) {
		return;
	}
	version = cursor[4];
	memcpy(&count, cursor + 5, sizeof count);
	cursor += FLIGHT_WORLD_EXTENSION_HEADER_SIZE;
	for (record = 0; record < count && end - cursor >= FLIGHT_WORLD_EXTENSION_RECORD_SIZE; ++record) {
		uint16_t objectSlot;
		CraftData* craft;
		size_t range;

		memcpy(&objectSlot, cursor, sizeof objectSlot);
		craft = objectSlot < g_regionObjectSlotEnd ? XwaWorldState_SerializedCraft(objectSlot) : NULL;
		cursor += sizeof objectSlot;
		for (range = 0; range < sizeof g_flightWorldExtensionRanges / sizeof g_flightWorldExtensionRanges[0];
			 ++range) {
			if (craft != NULL) {
				memcpy((uint8_t*)craft + g_flightWorldExtensionRanges[range].fieldOffset, cursor,
					   g_flightWorldExtensionRanges[range].size);
			}
			cursor += g_flightWorldExtensionRanges[range].size;
		}
	}
	if (version < 2 || end - cursor < (ptrdiff_t)sizeof count) {
		return;
	}
	memcpy(&count, cursor, sizeof count);
	cursor += sizeof count;
	for (record = 0; record < count && end - cursor >= FLIGHT_WORLD_EXTENSION_ARTICULATION_RECORD_SIZE;
		 ++record) {
		uint16_t objectSlot;
		CraftData* craft;

		memcpy(&objectSlot, cursor, sizeof objectSlot);
		craft = objectSlot < g_regionObjectSlotEnd ? XwaWorldState_SerializedCraft(objectSlot) : NULL;
		cursor += sizeof objectSlot;
		if (craft != NULL) {
			memcpy(craft->articulationTicks, cursor, sizeof craft->articulationTicks);
			craft->articulationMotion = cursor[sizeof craft->articulationTicks];
			memcpy(craft->articulationAngles, cursor + sizeof craft->articulationTicks + 1,
				   sizeof craft->articulationAngles);
		}
		cursor += FLIGHT_WORLD_EXTENSION_ARTICULATION_RECORD_SIZE - sizeof objectSlot;
	}
}

static void XwaWorldState_RestoreWarheadGuidance(WarheadGuidanceState* dst,
												 const FlightSerializedWarheadGuidanceState* src) {
	memcpy(&dst->sourcePlayerIdx, &src->bytes[0], 4);
	memcpy(&dst->targetObjIdx, &src->bytes[4], 4);
	memcpy(&dst->minSpeed, &src->bytes[8], 2);
}

static void XwaWorldState_ApplyMissionStateBlock(const FlightSerializedMissionStateBlock* block) {
	MissionFlightRuntimeState* state = &g_missionFlightRuntimeState;

	g_missionFormatVersion = block->missionFormatVersion;
	g_flightMissionEndPending = block->flightMissionEndPending;
	g_provingGroundsModeActive = block->provingGroundsModeActive;
	g_missionStateByte8053E6 = block->missionStateByte8053E6;
	g_yardChallengeMode = block->yardChallengeMode;
	g_unusedMissionInitStateWord0 = block->unusedMissionInitStateWord[0];
	g_unusedMissionInitStateWord1 = block->unusedMissionInitStateWord[1];
	g_unusedMissionInitStateWord2 = block->unusedMissionInitStateWord[2];
	g_unusedMissionInitStateWord3 = block->unusedMissionInitStateWord[3];
	g_unusedMissionInitStateWord4 = block->unusedMissionInitStateWord[4];
	g_unusedMissionInitStateWord5 = block->unusedMissionInitStateWord[5];
	g_missionElapsedClock = block->missionElapsedClock;
	g_missionCountdownClock = block->missionCountdownClock;
	g_nextObjectSignature = block->nextObjectSignature;
	g_unusedMissionInitStateDword805406 = (int)block->unusedMissionInitStateDword805406;
	g_flightDifficulty = block->flightDifficulty;
	g_flightCollisionsEnabled = block->flightCollisionsEnabled;
	g_flightCraftJumpingEnabled = block->flightCraftJumpingEnabled;
	g_missionRandomVariationEnabled = block->missionRandomVariationEnabled;
	g_flightLocatePlayersEnabled = block->flightLocatePlayersEnabled;
	g_aiOpponentsEnabled = block->aiOpponentsEnabled;
	g_playerFlightGroupWaveMode = block->playerFlightGroupWaveMode;
	g_missionTimeLimitActive = block->missionTimeLimitActive;
	g_teamVictoryTimeLimitMinutes = block->teamVictoryTimeLimitMinutes;
	g_teamVictoryTimeLimitStarted = block->teamVictoryTimeLimitStarted;
	g_craftImpactBounceEnabled = block->craftImpactBounceEnabled;
	g_connectedPlayerCount = block->connectedPlayerCount;
	g_maxConnectedPlayerCountThisMission = block->maxConnectedPlayerCountThisMission;
	memcpy(state->teamScores, block->teamScores, sizeof(block->teamScores));
	memcpy(state->teamKillStats, block->teamKillStats, sizeof(block->teamKillStats));
	memcpy(state->teamFgCounters, block->teamFgCounters, sizeof(block->teamFgCounters));
	memcpy(state->teamFgDesignationCode, block->teamFgDesignationCode, sizeof(block->teamFgDesignationCode));
	state->globalPrimaryGoalStatus = block->globalPrimaryGoalStatus;
	state->globalGoalStatusUnused = block->globalGoalStatusUnused;
	state->globalBonusGoalStatus = block->globalBonusGoalStatus;
	memcpy(state->teamGlobalGoalState, block->teamGlobalGoalState, sizeof(block->teamGlobalGoalState));
	memcpy(state->teamGoalStatus, block->teamGoalStatus, sizeof(block->teamGoalStatus));
	memcpy(state->globalGoalTriggerCounts, block->globalGoalTriggerCounts,
		   sizeof(block->globalGoalTriggerCounts));
	memcpy(state->teamMissionCompletionTimeSeconds, block->teamMissionCompletionTimeSeconds,
		   sizeof(block->teamMissionCompletionTimeSeconds));
	memcpy(state->teamHasCountableCraft, block->teamHasCountableCraft, sizeof(block->teamHasCountableCraft));
	memcpy(state->teamActiveGoalSequence, block->teamActiveGoalSequence,
		   sizeof(block->teamActiveGoalSequence));
	memcpy(state->teamReinforcementCalled, block->teamReinforcementCalled,
		   sizeof(block->teamReinforcementCalled));
	memcpy(g_missionMessageTriggered, block->missionMessageTriggered, sizeof(block->missionMessageTriggered));
	memcpy(g_missionMessageDelayCountdown, block->missionMessageDelayCountdown,
		   sizeof(block->missionMessageDelayCountdown));
	memcpy(g_missionGlobalUnitCraftCount, block->missionGlobalUnitCraftCount,
		   sizeof(block->missionGlobalUnitCraftCount));
	g_activeMissionRegionCount = block->activeMissionRegionCount;
	memcpy(&g_missionRegionHyperPoints, &block->missionRegionHyperPoints, sizeof(g_missionRegionHyperPoints));
}

size_t XwaWorldState_Serialize(uint8_t* buffer, size_t capacity, XwaWorldStateSections* sections) {
	XwaWorldStateWriter writer;
	uint32_t slot;
	uint16_t randSeed;

	writer.buffer = buffer;
	writer.capacity = capacity;
	writer.size = 0;
	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		const ObjectRecord* obj;
		uint16_t objectType;

		obj = &g_objectTable[slot];
		objectType = (uint16_t)obj->objectType;
		XwaWorldState_Write(&writer, &objectType, sizeof(objectType));

		if (objectType != OBJ_None) {
			FlightSerializedObjectRecord serializedObj;
			uint8_t recordFlags;
			const MobileObject* mobj;

			XwaWorldState_SerializeObjectRecord(&serializedObj, obj);
			XwaWorldState_Write(&writer, &serializedObj, sizeof(serializedObj));

			recordFlags = g_objectTypes[objectType].recordFlags;
			mobj = obj->mobj;
			if (mobj != NULL) {
				FlightSerializedMobileObject serializedMobj;

				XwaWorldState_SerializeMobileObject(&serializedMobj, mobj);
				XwaWorldState_Write(&writer, &serializedMobj, sizeof(serializedMobj));

				if ((recordFlags & 4u) == 0 && mobj->pCraft != NULL) {
					FlightSerializedCraftData serializedCraft;

					XwaWorldState_SerializeCraftData(&serializedCraft, mobj->pCraft);
					XwaWorldState_Write(&writer, &serializedCraft, sizeof(serializedCraft));
				}

				if (mobj->pWarheadGuidance != NULL) {
					FlightSerializedWarheadGuidanceState serializedGuidance;

					XwaWorldState_SerializeWarheadGuidance(&serializedGuidance, mobj->pWarheadGuidance);
					XwaWorldState_Write(&writer, &serializedGuidance, sizeof(serializedGuidance));
				}

				if (mobj->pCharData != NULL) {
					XwaWorldState_Write(&writer, mobj->pCharData,
										sizeof(FlightSerializedMobileObjectCharData));
				}
			}
		}
	}

	if (sections != NULL) {
		sections->objectsEnd = writer.size;
	}

	XwaWorldState_Write(&writer, g_missionFgStats,
						sizeof(g_missionFgStats[0]) * (uint32_t)(int16_t)g_missionHeader.numFlightGroups);

	XwaWorldState_BuildMissionStateBlock(&g_flightSerializedMissionStateBlock);
	XwaWorldState_Write(&writer, &g_flightSerializedMissionStateBlock,
						sizeof(FlightSerializedMissionStateBlock));

	if (g_provingGroundsModeActive != 0) {
		memset(g_flightSerializedYardContextBlock, 0, sizeof(g_flightSerializedYardContextBlock));
		memcpy(g_flightSerializedYardContextBlock, &g_yardContext, sizeof(g_yardContext));
		XwaWorldState_Write(&writer, g_flightSerializedYardContextBlock,
							sizeof(g_flightSerializedYardContextBlock));
	}

	XwaWorldState_Write(&writer, g_flightGlobalCountdownTimers, sizeof(g_flightGlobalCountdownTimers));

	XwaWorldState_Write(&writer, &g_flightPlayerCount, sizeof(g_flightPlayerCount));
	XwaWorldState_Write(&writer, &g_craftObjectSlotsTotal, sizeof(g_craftObjectSlotsTotal));
	XwaWorldState_Write(&writer, &g_mobileObjectCharDataCount, sizeof(g_mobileObjectCharDataCount));
	XwaWorldState_Write(&writer, &g_projectileObjectSlotsTotal, sizeof(g_projectileObjectSlotsTotal));
	XwaWorldState_Write(&writer, &g_debrisObjectSlotsTotal, sizeof(g_debrisObjectSlotsTotal));
	XwaWorldState_Write(&writer, &g_explosionObjectSlotsTotal, sizeof(g_explosionObjectSlotsTotal));
	XwaWorldState_Write(&writer, &g_localDebrisObjectSlotsTotal, sizeof(g_localDebrisObjectSlotsTotal));
	XwaWorldState_Write(&writer, &g_regionMainObjectSlotsTotal, sizeof(g_regionMainObjectSlotsTotal));
	XwaWorldState_Write(&writer, &g_regionStaticObjectSlotsTotal, sizeof(g_regionStaticObjectSlotsTotal));

	XwaWorldState_Write(&writer, g_planTable, sizeof(g_planTable));
	XwaWorldState_Write(&writer, &g_planCount, sizeof(g_planCount));
	XwaWorldState_Write(&writer, &g_unusedWorldStateSerializedDword,
						sizeof(g_unusedWorldStateSerializedDword));
	XwaWorldState_Write(&writer, g_builtinPlanIdByNameIndex, PAI_BUILTIN_PLAN_ID_CACHE_COUNT);

	randSeed = GameRand_GetPrimarySeed();
	XwaWorldState_Write(&writer, &randSeed, sizeof(randSeed));
	if (sections != NULL) {
		sections->missionEnd = writer.size;
	}
	XwaWorldState_Write(&writer, g_players, sizeof(g_players[0]) * (uint32_t)g_flightPlayerCount);
	if (sections != NULL) {
		sections->playersEnd = writer.size;
	}
	XwaWorldState_WriteExtension(&writer);

	return writer.size;
}

void XwaWorldState_FindRecords(const uint8_t* slot, XwaWorldStateRecords* records) {
	const uint16_t type = Aeron_ReadU16Le(slot);
	const uint8_t* next = slot + 2;

	memset(records, 0, sizeof(*records));
	if (type != OBJ_None) {
		records->object = next;
		next += sizeof(FlightSerializedObjectRecord);
		if (Aeron_ReadU32Le(records->object + offsetof(FlightSerializedObjectRecord, mobj)) != 0) {
			records->mobile = next;
			next += sizeof(FlightSerializedMobileObject);
		}
	}
	if (records->mobile != NULL) {
		const uint8_t* mobile = records->mobile;

		/* Another computer's world can have a wrong type. */
		if (type < sizeof(g_objectTypes) / sizeof(g_objectTypes[0]) &&
			(g_objectTypes[type].recordFlags & 4u) == 0 &&
			Aeron_ReadU32Le(mobile + offsetof(FlightSerializedMobileObject, pCraft)) != 0) {
			records->craft = next;
			next += sizeof(FlightSerializedCraftData);
		}
		if (Aeron_ReadU32Le(mobile + offsetof(FlightSerializedMobileObject, pWarheadGuidance)) != 0) {
			records->warhead = next;
			next += sizeof(FlightSerializedWarheadGuidanceState);
		}
		if (Aeron_ReadU32Le(mobile + offsetof(FlightSerializedMobileObject, pCharData)) != 0) {
			records->character = next;
			next += sizeof(FlightSerializedMobileObjectCharData);
		}
	}
	records->size = (size_t)(next - slot);
}

int XwaWorldState_Save(void) {
	size_t size;

	if (XwaFlightCheckpoint_IsUsed()) {
		/* The effects of the explosions made after the step, by the proving grounds, set their lifetimes. */
		XwaEffectRecords_PickEffects(0);
	}
	size =
		XwaWorldState_Serialize(g_worldStateBuffer, g_xwaWorldStateBufferCapacity, &g_xwaWorldStateSections);
	if (size > g_xwaWorldStateBufferCapacity) {
		Aeron_LogError("xwa.flight", "world state: %zu bytes don't fit in the %zu-byte buffer", size,
					   g_xwaWorldStateBufferCapacity);
		size = g_xwaWorldStateBufferCapacity;
	} else if (XwaFlightCheckpoint_IsUsed()) {
		size = XwaFlightCheckpoint_Append(g_worldStateBuffer, size, g_xwaWorldStateBufferCapacity);
	}
	g_worldStateSize = (int)size;
	worldStateSize = g_worldStateSize;
	return g_worldStateSize;
}

void XwaWorldState_Restore(void) {
	uint8_t* cursor;
	uint32_t slot;
	uint32_t fgStatsSize;
	uint16_t randSeed;

	cursor = g_worldStateBuffer;
	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		ObjectRecord* obj;
		uint16_t objectType;

		obj = &g_objectTable[slot];
		memcpy(&objectType, cursor, sizeof(objectType));
		cursor += sizeof(objectType);
		obj->objectType = (ObjectTypeId)objectType;

		if (objectType != OBJ_None) {
			const FlightSerializedObjectRecord* serializedObj;
			uint8_t recordFlags;

			serializedObj = (const FlightSerializedObjectRecord*)cursor;
			cursor += sizeof(*serializedObj);
			recordFlags = g_objectTypes[objectType].recordFlags;
			XwaWorldState_RestoreObjectRecord(obj, serializedObj);

			if (obj->mobj != NULL) {
				const FlightSerializedMobileObject* serializedMobj;

				serializedMobj = (const FlightSerializedMobileObject*)cursor;
				cursor += sizeof(*serializedMobj);
				XwaWorldState_RestoreMobileObject(obj->mobj, serializedMobj);

				if ((recordFlags & 4u) == 0 && obj->mobj->pCraft != NULL) {
					const FlightSerializedCraftData* serializedCraft;

					serializedCraft = (const FlightSerializedCraftData*)cursor;
					cursor += sizeof(*serializedCraft);
					XwaWorldState_RestoreCraftData(obj->mobj->pCraft, serializedCraft);
				}

				if (obj->mobj->pWarheadGuidance != NULL) {
					const FlightSerializedWarheadGuidanceState* serializedGuidance;

					serializedGuidance = (const FlightSerializedWarheadGuidanceState*)cursor;
					cursor += sizeof(*serializedGuidance);
					XwaWorldState_RestoreWarheadGuidance(obj->mobj->pWarheadGuidance, serializedGuidance);
				}

				if (obj->mobj->pCharData != NULL) {
					memcpy(obj->mobj->pCharData, cursor, sizeof(FlightSerializedMobileObjectCharData));
					cursor += sizeof(FlightSerializedMobileObjectCharData);
				}
			}
		} else if (obj->objectSignature != 0) {
			Object_ClearSlotState((uint16_t)slot);
			obj->objectSignature = 0;
		}
	}

	fgStatsSize = 370u * (uint32_t)(int16_t)g_missionHeader.numFlightGroups;
	memcpy(g_missionFgStats, cursor, fgStatsSize);
	cursor += fgStatsSize;

	memcpy(&g_flightSerializedMissionStateBlock, cursor, sizeof(FlightSerializedMissionStateBlock));
	cursor += sizeof(FlightSerializedMissionStateBlock);
	XwaWorldState_ApplyMissionStateBlock(&g_flightSerializedMissionStateBlock);

	if (g_provingGroundsModeActive != 0) {
		memcpy(g_flightSerializedYardContextBlock, cursor, sizeof(g_flightSerializedYardContextBlock));
		memcpy(&g_yardContext, cursor, sizeof(g_yardContext));
		cursor += sizeof(g_yardContext);
	}

	memcpy(g_flightGlobalCountdownTimers, cursor, sizeof(g_flightGlobalCountdownTimers));
	cursor += sizeof(g_flightGlobalCountdownTimers);

	memcpy(&g_flightPlayerCount, cursor, sizeof(g_flightPlayerCount));
	cursor += sizeof(g_flightPlayerCount);
	memcpy(&g_craftObjectSlotsTotal, cursor, sizeof(g_craftObjectSlotsTotal));
	cursor += sizeof(g_craftObjectSlotsTotal);
	memcpy(&g_mobileObjectCharDataCount, cursor, sizeof(g_mobileObjectCharDataCount));
	cursor += sizeof(g_mobileObjectCharDataCount);
	memcpy(&g_projectileObjectSlotsTotal, cursor, sizeof(g_projectileObjectSlotsTotal));
	cursor += sizeof(g_projectileObjectSlotsTotal);
	memcpy(&g_debrisObjectSlotsTotal, cursor, sizeof(g_debrisObjectSlotsTotal));
	cursor += sizeof(g_debrisObjectSlotsTotal);
	memcpy(&g_explosionObjectSlotsTotal, cursor, sizeof(g_explosionObjectSlotsTotal));
	cursor += sizeof(g_explosionObjectSlotsTotal);
	memcpy(&g_localDebrisObjectSlotsTotal, cursor, sizeof(g_localDebrisObjectSlotsTotal));
	cursor += sizeof(g_localDebrisObjectSlotsTotal);
	memcpy(&g_regionMainObjectSlotsTotal, cursor, sizeof(g_regionMainObjectSlotsTotal));
	cursor += sizeof(g_regionMainObjectSlotsTotal);
	memcpy(&g_regionStaticObjectSlotsTotal, cursor, sizeof(g_regionStaticObjectSlotsTotal));
	cursor += sizeof(g_regionStaticObjectSlotsTotal);

	memcpy(g_planTable, cursor, sizeof(g_planTable));
	cursor += sizeof(g_planTable);
	memcpy(&g_planCount, cursor, sizeof(g_planCount));
	cursor += sizeof(g_planCount);
	memcpy(&g_unusedWorldStateSerializedDword, cursor, sizeof(g_unusedWorldStateSerializedDword));
	cursor += sizeof(g_unusedWorldStateSerializedDword);
	memcpy(g_builtinPlanIdByNameIndex, cursor, PAI_BUILTIN_PLAN_ID_CACHE_COUNT);
	cursor += PAI_BUILTIN_PLAN_ID_CACHE_COUNT;

	memcpy(&randSeed, cursor, sizeof(randSeed));
	cursor += sizeof(randSeed);
	Math_SeedRandom(randSeed);
	memcpy(g_players, cursor, 3023u * (uint32_t)g_flightPlayerCount);
	cursor += 3023u * (uint32_t)g_flightPlayerCount;
	XwaWorldState_RestoreExtension(cursor);
	if (XwaFlightCheckpoint_IsUsed()) {
		XwaFlightCheckpoint_Restore(g_worldStateBuffer, (size_t)g_worldStateSize);
	}
}
