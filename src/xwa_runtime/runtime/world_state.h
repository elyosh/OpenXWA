#ifndef XWA_RUNTIME_WORLD_STATE_H
#define XWA_RUNTIME_WORLD_STATE_H

#include "xwa/flight/mission/mission.h"
#include "xwa/flight/object/object.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The world state's records, in the original's byte layout. The original
 * copies ObjectRecord, MobileObject and the mission globals with memcpy, so
 * these structs follow the field order of the original's memory (the IDB
 * types), not of the port's structs. Films recorded by the original game
 * use this layout. */
#pragma pack(push, 1)
typedef struct FlightSerializedObjectRecord {
	uint16_t objectSignature;
	uint16_t objectType;
	uint8_t genusId;
	uint8_t flightGroupIdx;
	uint8_t regionIdx;
	int32_t world_x;
	int32_t world_y;
	int32_t world_z;
	uint16_t yaw;
	uint16_t pitch;
	uint16_t roll;
	uint16_t angleD;
	uint16_t typeSpecificWord;
	uint8_t typeSpecificByte0;
	uint8_t typeSpecificByte1;
	int32_t playerOwnerIdx;
	uint32_t mobj;
} FlightSerializedObjectRecord;

typedef struct FlightSerializedMobileObject {
	uint8_t state;
	uint8_t motionFlags;
	int32_t instanceExtent;
	int32_t simStateTimestamp;
	int32_t prevWorldX;
	int32_t prevWorldY;
	int32_t prevWorldZ;
	uint8_t proximityList[101];
	int16_t rollImpulseRate;
	int16_t spinRate;
	uint16_t spinRateFrac;
	uint16_t spinDecelRate;
	int16_t spinAngleQ16;
	uint16_t speed;
	uint16_t speedRemainder;
	int32_t damageAmount;
	int32_t lifetimeTimer;
	uint16_t framesAlive;
	int16_t sourceObjIdx;
	uint16_t sourceObjectType;
	int8_t iff;
	uint8_t team;
	uint8_t nodeSwitchIndex;
	uint16_t ejectionSpawnCount;
	int32_t collisionObjIdx;
	uint8_t velocityOverrideActive;
	uint16_t velocityOverrideSpeed;
	uint16_t velocityOverrideElapsed;
	uint16_t velocityOverrideDuration;
	int16_t velocityOverrideDirX;
	int16_t velocityOverrideDirY;
	int16_t velocityOverrideDirZ;
	int16_t renderOffsetX;
	int16_t renderOffsetY;
	int16_t renderOffsetZ;
	float spinAxisX;
	float spinAxisY;
	float spinAxisZ;
	char moveVectorDirty;
	int16_t moveX;
	int16_t moveY;
	int16_t moveZ;
	uint8_t orientMatrixDirty;
	int16_t cachedFwdX;
	int16_t cachedFwdY;
	int16_t cachedFwdZ;
	int16_t cachedSideX;
	int16_t cachedSideY;
	int16_t cachedSideZ;
	int16_t cachedUpX;
	int16_t cachedUpY;
	int16_t cachedUpZ;
	uint32_t pWarheadGuidance;
	uint32_t pCraft;
	uint32_t pCharData;
} FlightSerializedMobileObject;

typedef struct FlightSerializedCraftData {
	uint8_t bytes[1017];
} FlightSerializedCraftData;

typedef struct FlightSerializedWarheadGuidanceState {
	uint8_t bytes[10];
} FlightSerializedWarheadGuidanceState;

typedef struct FlightSerializedMobileObjectCharData {
	uint8_t bytes[114];
} FlightSerializedMobileObjectCharData;

typedef struct FlightSerializedProximityList {
	uint8_t count;
	int32_t score[16];
	uint16_t objIdx[16];
	int32_t overflowScore;
} FlightSerializedProximityList;

/* The 0x2D32 bytes of globals from g_missionFormatVersion (XWA 0x8053E0) to
 * g_stringDataHandle (0x808112), in address order. The middle part is
 * g_missionFlightRuntimeState (0x80541E), whose port struct isn't packed. */
typedef struct FlightSerializedMissionStateBlock {
	int32_t missionFormatVersion;
	uint8_t flightMissionEndPending;
	uint8_t provingGroundsModeActive;
	uint8_t missionStateByte8053E6;
	uint8_t yardChallengeMode;
	uint16_t unusedMissionInitStateWord[6];
	MissionClock missionElapsedClock;
	MissionClock missionCountdownClock;
	uint16_t nextObjectSignature;
	uint32_t unusedMissionInitStateDword805406;
	uint8_t flightDifficulty;
	uint8_t flightCollisionsEnabled;
	uint8_t flightCraftJumpingEnabled;
	uint8_t missionRandomVariationEnabled;
	uint8_t unusedMissionOptionByte80540E;
	uint8_t flightLocatePlayersEnabled;
	uint8_t aiOpponentsEnabled;
	uint8_t playerFlightGroupWaveMode;
	uint8_t missionTimeLimitActive;
	uint8_t teamVictoryTimeLimitMinutes;
	uint8_t teamVictoryTimeLimitStarted;
	uint8_t craftImpactBounceEnabled;
	int32_t connectedPlayerCount;
	int32_t maxConnectedPlayerCountThisMission;
	int32_t teamScores[TEAM_SCORE_KIND_COUNT][10];
	uint16_t teamKillStats[TEAM_KILL_STAT_COUNT][10];
	uint16_t teamFgCounters[TEAM_FG_COUNTER_COUNT][10][192];
	uint8_t teamFgDesignationCode[10][192];
	uint8_t globalPrimaryGoalStatus;
	uint16_t globalGoalStatusUnused;
	uint8_t globalBonusGoalStatus;
	uint8_t teamGlobalGoalState[10][TEAM_GOAL_KIND_COUNT];
	uint8_t teamGoalStatus[10][TEAM_GOAL_KIND_COUNT];
	uint16_t globalGoalTriggerCounts[GOAL_TRIGGER_COUNTER_COUNT][10][3][4];
	int32_t teamMissionCompletionTimeSeconds[10];
	uint8_t teamHasCountableCraft[10];
	uint8_t teamActiveGoalSequence[10];
	uint8_t teamReinforcementCalled[10];
	uint8_t missionMessageTriggered[64];
	int32_t missionMessageDelayCountdown[64];
	int32_t missionGlobalUnitCraftCount[40];
	int32_t activeMissionRegionCount;
	MissionRegionHyperPointTables missionRegionHyperPoints;
} FlightSerializedMissionStateBlock;
#pragma pack(pop)

/* The records of one object slot in a world state: its type, and for a used
   slot the object with its other records. NULL: the object doesn't have this
   record. */
typedef struct XwaWorldStateRecords {
	const uint8_t* object;
	const uint8_t* mobile;
	const uint8_t* craft;
	const uint8_t* warhead;
	const uint8_t* character;
	size_t size; /* of all records, with the type */
} XwaWorldStateRecords;

enum {
	XWA_WORLD_STATE_RECORDS_MAXIMUM =
		2 + sizeof(FlightSerializedObjectRecord) + sizeof(FlightSerializedMobileObject) +
		sizeof(FlightSerializedCraftData) + sizeof(FlightSerializedWarheadGuidanceState) +
		sizeof(FlightSerializedMobileObjectCharData)
};

/* `slot` is where the slot starts in the world state. */
void XwaWorldState_FindRecords(const uint8_t* slot, XwaWorldStateRecords* records);

/* The size of g_worldStateBuffer, for reading a film's world state. */
extern size_t g_xwaWorldStateBufferCapacity;

/* The largest extension block, for the world-state buffer. */
size_t XwaWorldState_ExtensionCapacity(void);

/* Write the world state's extension block. original_film.c uses them to
   convert films from the original game. EncodeExtensionRecord writes the
   record for `craft` in `objectSlot`. EncodeExtensionBlock writes the block
   header, `count` records and an empty articulation list, and returns the
   number of bytes written. */
size_t XwaWorldState_ExtensionRecordSize(void);
void XwaWorldState_EncodeExtensionRecord(uint8_t* dst, uint16_t objectSlot, const CraftData* craft);
size_t XwaWorldState_EncodeExtensionBlock(uint8_t* dst, const uint8_t* records, uint16_t count);

/* Where each part of a serialized world state ends, in bytes from its
   start. The extension block runs from playersEnd to the end. */
typedef struct XwaWorldStateSections {
	size_t objectsEnd; /* the objects, with their mobile objects, craft and warheads */
	size_t missionEnd; /* the flight groups, mission state, timers, plans and random seed */
	size_t playersEnd; /* the players */
} XwaWorldStateSections;

/* The parts of the world state that XwaWorldState_Save wrote last. */
extern XwaWorldStateSections g_xwaWorldStateSections;

/* Writes the world state to `buffer`, as Flight_SaveWorldState writes it to
   the world-state buffer, and returns its size. Like snprintf, it writes
   only what fits in `capacity` bytes: when the size is larger, the buffer
   doesn't hold the whole state. Changes no game state. `sections` can be
   NULL. */
size_t XwaWorldState_Serialize(uint8_t* buffer, size_t capacity, XwaWorldStateSections* sections);

/* The port's versions of Flight_SaveWorldState and Flight_RestoreWorldState.
   The original copies the records with memcpy, which gives another layout in
   the port, where pointers are 64-bit. */
int XwaWorldState_Save(void);
void XwaWorldState_Restore(void);

#ifdef __cplusplus
}
#endif

#endif
