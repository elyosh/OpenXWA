#include "xwa_runtime/runtime/death_star_state.h"

#include "aeron/byte_order.h"
#include "xwa/flight/death_star.h"
#include "xwa/flight/film.h"
#include "xwa/util/memory.h"

#include <stddef.h>
#include <string.h>

XwaDeathStarReactorState g_xwaDeathStarReactor;

int XwaDeathStar_ScaleWithRemainder(int value, int elapsedTicks, int divisor, int* remainder) {
	const int numerator = value * elapsedTicks + *remainder;

	*remainder = numerator % divisor;
	return numerator / divisor;
}

/* The records of the original's films. They are the structs of the exe, with
   32-bit addresses. The fields before the addresses have the same offsets in
   the port. */
enum {
	FILM_SETS = 8,
	FILM_SET_SIZE = 0x10,
	FILM_SET_FIELDS = 4,
	FILM_SET_FIELDS_SIZE = 8,
	FILM_SEGMENT_SIZE = 0x70,
	FILM_SEGMENT_CHILDREN = 0x20,
	FILM_RULE_SIZE = 0x20,
	FILM_ADDRESS = 0x1C
};

_Static_assert(offsetof(DeathStarSegmentSet, rules) - offsetof(DeathStarSegmentSet, count) ==
				   FILM_SET_FIELDS_SIZE,
			   "the fields of a segment set must be contiguous");
_Static_assert(offsetof(DeathStarSegmentDef, updateFn) == FILM_ADDRESS,
			   "the fields of a segment must have the offsets of the exe");
_Static_assert(sizeof(((DeathStarSegmentDef*)0)->childObjects) == FILM_SEGMENT_SIZE - FILM_SEGMENT_CHILDREN,
			   "the child objects of a segment must have the size of the exe");
_Static_assert(offsetof(DeathStarSegmentRule, nextSegmentIdx) + sizeof(int16_t) == FILM_ADDRESS,
			   "the fields of a rule must have the offsets of the exe");

/* The entries of each rule table, with the empty last one. */
static const uint8_t s_ruleCounts[FILM_SETS] = { 9, 21, 9, 17, 12, 12, 12, 14 };

void XwaDeathStar_WriteFilmTables(void) {
	uint8_t bytes[FILM_SEGMENT_SIZE];
	int i;
	int j;

	for (i = 0; i < FILM_SETS + 1; ++i) {
		memset(bytes, 0, FILM_SET_SIZE);
		memcpy(bytes + FILM_SET_FIELDS, &g_deathStarSegmentSets[i].count, FILM_SET_FIELDS_SIZE);
		Film_WriteBytesBuffered(bytes, FILM_SET_SIZE);
	}
	for (i = 0; i < FILM_SETS; ++i) {
		for (j = 0; j < g_deathStarSegmentSets[i].count; ++j) {
			const DeathStarSegmentDef* segment = &g_deathStarSegmentSets[i].segments[j];

			memset(bytes, 0, FILM_SEGMENT_SIZE);
			memcpy(bytes, segment, FILM_ADDRESS);
			memcpy(bytes + FILM_SEGMENT_CHILDREN, segment->childObjects, sizeof segment->childObjects);
			Film_WriteBytesBuffered(bytes, FILM_SEGMENT_SIZE);
		}
	}
	for (i = 0; i < FILM_SETS; ++i) {
		for (j = 0; j < s_ruleCounts[i]; ++j) {
			memset(bytes, 0, FILM_RULE_SIZE);
			memcpy(bytes, &g_deathStarSegmentSets[i].rules[j], FILM_ADDRESS);
			Film_WriteBytesBuffered(bytes, FILM_RULE_SIZE);
		}
	}
}

void XwaDeathStar_ReadFilmTables(void) {
	uint8_t bytes[FILM_SEGMENT_SIZE];
	int i;
	int j;

	for (i = 0; i < FILM_SETS + 1; ++i) {
		DeathStarSegmentSet* set = &g_deathStarSegmentSets[i];
		const uint16_t oldCount = set->count;

		if (!Film_ReadBytes(bytes, FILM_SET_SIZE)) {
			return;
		}
		memcpy(&set->count, bytes + FILM_SET_FIELDS, FILM_SET_FIELDS_SIZE);
		if (i < FILM_SETS && set->count != 0 && (set->segments == NULL || set->count != oldCount)) {
			if (set->segments != NULL) {
				Memory_FreeTagged("DSSEGMENT", set->segments);
			}
			set->segments = Memory_AllocTagged("DSSEGMENT", sizeof *set->segments * set->count);
			memset(set->segments, 0, sizeof *set->segments * set->count);
		}
	}
	for (i = 0; i < FILM_SETS; ++i) {
		for (j = 0; j < g_deathStarSegmentSets[i].count; ++j) {
			DeathStarSegmentDef* segment = &g_deathStarSegmentSets[i].segments[j];

			if (!Film_ReadBytes(bytes, FILM_SEGMENT_SIZE)) {
				return;
			}
			memcpy(segment, bytes, FILM_ADDRESS);
			segment->updateFn = NULL;
			memcpy(segment->childObjects, bytes + FILM_SEGMENT_CHILDREN, sizeof segment->childObjects);
		}
	}
	for (i = 0; i < FILM_SETS; ++i) {
		const DeathStarSegmentSet* set = &g_deathStarSegmentSets[i];

		for (j = 0; j < s_ruleCounts[i]; ++j) {
			DeathStarSegmentRule* rule = &set->rules[j];
			int segmentIdx;

			if (!Film_ReadBytes(bytes, FILM_RULE_SIZE)) {
				return;
			}
			/* The rule keeps its own update function, and gives it to its
			   segment, as in DeathStar_BuildSegmentSets. */
			memcpy(rule, bytes, FILM_ADDRESS);
			segmentIdx = rule->segmentIdx < 0 ? rule->segmentIdx + set->count : rule->segmentIdx;
			if (rule->updateFn != NULL && segmentIdx >= 0 && segmentIdx < set->count) {
				set->segments[segmentIdx].updateFn = rule->updateFn;
			}
		}
	}
}

/* The original writes the superlaser state of each region to the film as its
   raw 114 bytes. The port's struct has 64-bit pointers and padding, so these
   functions write and read the original layout field by field. The two
   pointers are written as 0. On reading, the struct keeps the pointers that
   the mission load set: the film plays the same mission, and the addresses
   of the recording session mean nothing here. */
enum { FILM_SUPERLASER_SIZE = 0x72 };

void XwaDeathStar_WriteFilmSuperlaser(const DeathStarSuperlaserRegionState* laser) {
	uint8_t bytes[FILM_SUPERLASER_SIZE];
	uint32_t remainingDistance;
	int i;

	memset(bytes, 0, sizeof(bytes));
	Aeron_WriteU16Le(&bytes[0x00], (uint16_t)laser->enabled);
	Aeron_WriteU16Le(&bytes[0x02], (uint16_t)laser->shotActive);
	Aeron_WriteU16Le(&bytes[0x04], (uint16_t)laser->alternateDelayPhase);
	Aeron_WriteU16Le(&bytes[0x06], (uint16_t)laser->beamLightActive);
	Aeron_WriteU32Le(&bytes[0x08], (uint32_t)laser->warmupTicks);
	Aeron_WriteU32Le(&bytes[0x0C], (uint32_t)laser->holdTicks);
	Aeron_WriteU32Le(&bytes[0x10], (uint32_t)laser->travelTicks);
	Aeron_WriteU32Le(&bytes[0x14], (uint32_t)laser->shotStartGameTime);
	Aeron_WriteU32Le(&bytes[0x18], (uint32_t)laser->targetObjIdx);
	Aeron_WriteU32Le(&bytes[0x1C], (uint32_t)laser->laserObjIdx);
	Aeron_WriteU32Le(&bytes[0x20], (uint32_t)laser->firstShotDelayTicks);
	Aeron_WriteU32Le(&bytes[0x24], (uint32_t)laser->repeatShotDelayTicks);
	Aeron_WriteU16Le(&bytes[0x30], (uint16_t)laser->gap30);
	Aeron_WriteU32Le(&bytes[0x32], (uint32_t)laser->emitterOffsetX);
	Aeron_WriteU32Le(&bytes[0x36], (uint32_t)laser->emitterOffsetY);
	Aeron_WriteU32Le(&bytes[0x3A], (uint32_t)laser->emitterOffsetZ);
	for (i = 0; i < 4; ++i) {
		Aeron_WriteU32Le(&bytes[0x3E + 4 * i], (uint32_t)laser->targetFlightGroupIds[i]);
	}
	Aeron_WriteU32Le(&bytes[0x4E], (uint32_t)laser->targetFlightGroupCount);
	Aeron_WriteU32Le(&bytes[0x52], (uint32_t)laser->nextTargetFlightGroupIndex);
	Aeron_WriteU32Le(&bytes[0x56], (uint32_t)laser->beamStartX);
	Aeron_WriteU32Le(&bytes[0x5A], (uint32_t)laser->beamStartY);
	Aeron_WriteU32Le(&bytes[0x5E], (uint32_t)laser->beamStartZ);
	Aeron_WriteU32Le(&bytes[0x62], (uint32_t)laser->pointLightX);
	Aeron_WriteU32Le(&bytes[0x66], (uint32_t)laser->pointLightY);
	Aeron_WriteU32Le(&bytes[0x6A], (uint32_t)laser->pointLightZ);
	memcpy(&remainingDistance, &laser->remainingDistance, sizeof(remainingDistance));
	Aeron_WriteU32Le(&bytes[0x6E], remainingDistance);
	Film_WriteBytesBuffered(bytes, sizeof(bytes));
}

void XwaDeathStar_ReadFilmSuperlaser(DeathStarSuperlaserRegionState* laser) {
	uint8_t bytes[FILM_SUPERLASER_SIZE];
	uint32_t remainingDistance;
	int i;

	if (!Film_ReadBytes(bytes, sizeof(bytes))) {
		return;
	}
	laser->enabled = (int16_t)Aeron_ReadU16Le(&bytes[0x00]);
	laser->shotActive = (int16_t)Aeron_ReadU16Le(&bytes[0x02]);
	laser->alternateDelayPhase = (int16_t)Aeron_ReadU16Le(&bytes[0x04]);
	laser->beamLightActive = (int16_t)Aeron_ReadU16Le(&bytes[0x06]);
	laser->warmupTicks = Aeron_ReadI32Le(&bytes[0x08]);
	laser->holdTicks = Aeron_ReadI32Le(&bytes[0x0C]);
	laser->travelTicks = Aeron_ReadI32Le(&bytes[0x10]);
	laser->shotStartGameTime = Aeron_ReadI32Le(&bytes[0x14]);
	laser->targetObjIdx = Aeron_ReadI32Le(&bytes[0x18]);
	laser->laserObjIdx = Aeron_ReadI32Le(&bytes[0x1C]);
	laser->firstShotDelayTicks = Aeron_ReadI32Le(&bytes[0x20]);
	laser->repeatShotDelayTicks = Aeron_ReadI32Le(&bytes[0x24]);
	laser->gap30 = (int16_t)Aeron_ReadU16Le(&bytes[0x30]);
	laser->emitterOffsetX = Aeron_ReadI32Le(&bytes[0x32]);
	laser->emitterOffsetY = Aeron_ReadI32Le(&bytes[0x36]);
	laser->emitterOffsetZ = Aeron_ReadI32Le(&bytes[0x3A]);
	for (i = 0; i < 4; ++i) {
		laser->targetFlightGroupIds[i] = Aeron_ReadI32Le(&bytes[0x3E + 4 * i]);
	}
	laser->targetFlightGroupCount = Aeron_ReadI32Le(&bytes[0x4E]);
	laser->nextTargetFlightGroupIndex = Aeron_ReadI32Le(&bytes[0x52]);
	laser->beamStartX = Aeron_ReadI32Le(&bytes[0x56]);
	laser->beamStartY = Aeron_ReadI32Le(&bytes[0x5A]);
	laser->beamStartZ = Aeron_ReadI32Le(&bytes[0x5E]);
	laser->pointLightX = Aeron_ReadI32Le(&bytes[0x62]);
	laser->pointLightY = Aeron_ReadI32Le(&bytes[0x66]);
	laser->pointLightZ = Aeron_ReadI32Le(&bytes[0x6A]);
	remainingDistance = Aeron_ReadU32Le(&bytes[0x6E]);
	memcpy(&laser->remainingDistance, &remainingDistance, sizeof(laser->remainingDistance));
}

/* Twice the smallest step that DeathStar_SteerObjectAnglesToward turns an
   object by. */
enum { CHAMBER_ANGLE_TOLERANCE = 0x400 };

/* Returns how far apart two Q16 angles are, from 0 to 0x8000. */
static Q16Angle XwaDeathStar_AngleDistance(Q16Angle a, Q16Angle b) {
	Q16Angle delta = (Q16Angle)(a - b);

	return delta > 0x8000u ? (Q16Angle)-delta : delta;
}

int XwaDeathStar_TakeChamberAngles(ObjectRecord* targetObj, const ObjectRecord* chamberObj) {
	if (XwaDeathStar_AngleDistance(targetObj->yaw, chamberObj->yaw) > CHAMBER_ANGLE_TOLERANCE ||
		XwaDeathStar_AngleDistance(targetObj->pitch, chamberObj->pitch) > CHAMBER_ANGLE_TOLERANCE) {
		return 0;
	}
	targetObj->yaw = chamberObj->yaw;
	targetObj->pitch = chamberObj->pitch;
	targetObj->mobj->orientMatrixDirty = 1;
	targetObj->mobj->moveVectorDirty = 1;
	return 1;
}
