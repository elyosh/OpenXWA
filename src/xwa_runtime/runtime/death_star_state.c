#include "xwa_runtime/runtime/death_star_state.h"

#include "xwa/flight/death_star.h"
#include "xwa/flight/film.h"
#include "xwa/util/memory.h"

#include <string.h>

XwaDeathStarReactorState g_xwaDeathStarReactor;

int XwaDeathStar_ScaleWithRemainder(int value, int elapsedTicks, int divisor, int* remainder) {
	const int numerator = value * elapsedTicks + *remainder;

	*remainder = numerator % divisor;
	return numerator / divisor;
}

/* The numbers that films use for the update functions of the segments. */
typedef enum XwaDeathStarUpdateFnId {
	XWA_DEATH_STAR_UPDATE_NONE = 0,
	XWA_DEATH_STAR_UPDATE_ENTRANCE,
	XWA_DEATH_STAR_UPDATE_CLEAR_ACCEL_CONTAINERS,
	XWA_DEATH_STAR_UPDATE_ACCEL_CHAMBER,
	XWA_DEATH_STAR_UPDATE_ENABLE_FOLLOW_OVERRIDE,
	XWA_DEATH_STAR_UPDATE_CONTAINER_COLLISIONS,
	XWA_DEATH_STAR_UPDATE_ACTIVATE_TRIPOD_GUNS,
	XWA_DEATH_STAR_UPDATE_REACTOR_CYLINDER_AND_FOLLOW,
	XWA_DEATH_STAR_UPDATE_LASER_CHAMBER,
	XWA_DEATH_STAR_UPDATE_TUNNEL_EXIT,
} XwaDeathStarUpdateFnId;

#pragma pack(push, 1)
typedef struct XwaDeathStarFilmSet {
	uint16_t count;
	Q16Angle baseYaw;
	Q16Angle basePitch;
	ObjectTypeId fixedSegmentObjectType;
} XwaDeathStarFilmSet;

typedef struct XwaDeathStarFilmSegment {
	uint16_t objectType;
	uint32_t flags;
	int worldX;
	int worldY;
	int worldZ;
	Q16Angle yaw;
	Q16Angle pitch;
	uint16_t nextSegmentSet;
	int16_t nextSegmentIdx;
	uint16_t activeSegmentCount;
	uint16_t updateFnId;
	DeathStarChildObjectRef childObjects[10];
} XwaDeathStarFilmSegment;
#pragma pack(pop)

static uint16_t DeathStarState_UpdateFnId(DeathStarSegmentUpdateFn updateFn) {
	if (updateFn == NULL) {
		return XWA_DEATH_STAR_UPDATE_NONE;
	}
	if (updateFn == DeathStar_UpdateEntranceSegment) {
		return XWA_DEATH_STAR_UPDATE_ENTRANCE;
	}
	if (updateFn == DeathStar_ClearAccelChamberContainersAtSegment) {
		return XWA_DEATH_STAR_UPDATE_CLEAR_ACCEL_CONTAINERS;
	}
	if (updateFn == DeathStar_UpdateAccelChamberSegment) {
		return XWA_DEATH_STAR_UPDATE_ACCEL_CHAMBER;
	}
	if (updateFn == DeathStar_EnableFollowOverrideAtSegment) {
		return XWA_DEATH_STAR_UPDATE_ENABLE_FOLLOW_OVERRIDE;
	}
	if (updateFn == DeathStar_UpdateContainerCollisions) {
		return XWA_DEATH_STAR_UPDATE_CONTAINER_COLLISIONS;
	}
	if (updateFn == DeathStar_ActivateTripodGunsNearFocusChamber) {
		return XWA_DEATH_STAR_UPDATE_ACTIVATE_TRIPOD_GUNS;
	}
	if (updateFn == DeathStar_UpdateReactorCylinderAndFollowMode) {
		return XWA_DEATH_STAR_UPDATE_REACTOR_CYLINDER_AND_FOLLOW;
	}
	if (updateFn == DeathStar_UpdateLaserChamberFiring) {
		return XWA_DEATH_STAR_UPDATE_LASER_CHAMBER;
	}
	if (updateFn == DeathStar_UpdateTunnelExitSegment) {
		return XWA_DEATH_STAR_UPDATE_TUNNEL_EXIT;
	}
	return XWA_DEATH_STAR_UPDATE_NONE;
}

static DeathStarSegmentUpdateFn DeathStarState_UpdateFnById(uint16_t updateFnId) {
	switch (updateFnId) {
		case XWA_DEATH_STAR_UPDATE_ENTRANCE:
			return DeathStar_UpdateEntranceSegment;
		case XWA_DEATH_STAR_UPDATE_CLEAR_ACCEL_CONTAINERS:
			return DeathStar_ClearAccelChamberContainersAtSegment;
		case XWA_DEATH_STAR_UPDATE_ACCEL_CHAMBER:
			return DeathStar_UpdateAccelChamberSegment;
		case XWA_DEATH_STAR_UPDATE_ENABLE_FOLLOW_OVERRIDE:
			return DeathStar_EnableFollowOverrideAtSegment;
		case XWA_DEATH_STAR_UPDATE_CONTAINER_COLLISIONS:
			return DeathStar_UpdateContainerCollisions;
		case XWA_DEATH_STAR_UPDATE_ACTIVATE_TRIPOD_GUNS:
			return DeathStar_ActivateTripodGunsNearFocusChamber;
		case XWA_DEATH_STAR_UPDATE_REACTOR_CYLINDER_AND_FOLLOW:
			return DeathStar_UpdateReactorCylinderAndFollowMode;
		case XWA_DEATH_STAR_UPDATE_LASER_CHAMBER:
			return DeathStar_UpdateLaserChamberFiring;
		case XWA_DEATH_STAR_UPDATE_TUNNEL_EXIT:
			return DeathStar_UpdateTunnelExitSegment;
		default:
			return NULL;
	}
}

void XwaDeathStar_WriteFilmSegments(void) {
	int segmentSetIdx;
	uint16_t segmentIdx;

	for (segmentSetIdx = 0; segmentSetIdx < 8; ++segmentSetIdx) {
		const DeathStarSegmentSet* segmentSet;
		XwaDeathStarFilmSet state;

		segmentSet = &g_deathStarSegmentSets[segmentSetIdx];
		state.count = segmentSet->count;
		state.baseYaw = segmentSet->baseYaw;
		state.basePitch = segmentSet->basePitch;
		state.fixedSegmentObjectType = segmentSet->fixedSegmentObjectType;
		Film_WriteBytesBuffered(&state, sizeof(state));
	}

	for (segmentSetIdx = 0; segmentSetIdx < 8; ++segmentSetIdx) {
		const DeathStarSegmentSet* segmentSet;

		segmentSet = &g_deathStarSegmentSets[segmentSetIdx];
		for (segmentIdx = 0; segmentIdx < segmentSet->count; ++segmentIdx) {
			const DeathStarSegmentDef* segment;
			XwaDeathStarFilmSegment state;

			segment = &segmentSet->segments[segmentIdx];
			state.objectType = segment->objectType;
			state.flags = segment->flags;
			state.worldX = segment->worldX;
			state.worldY = segment->worldY;
			state.worldZ = segment->worldZ;
			state.yaw = segment->yaw;
			state.pitch = segment->pitch;
			state.nextSegmentSet = segment->nextSegmentSet;
			state.nextSegmentIdx = segment->nextSegmentIdx;
			state.activeSegmentCount = segment->activeSegmentCount;
			state.updateFnId = DeathStarState_UpdateFnId(segment->updateFn);
			memcpy(state.childObjects, segment->childObjects, sizeof(state.childObjects));
			Film_WriteBytesBuffered(&state, sizeof(state));
		}
	}
}

void XwaDeathStar_ReadFilmSegments(void) {
	XwaDeathStarFilmSet setStates[8];
	int segmentSetIdx;
	uint16_t segmentIdx;

	for (segmentSetIdx = 0; segmentSetIdx < 8; ++segmentSetIdx) {
		Film_ReadBytes(&setStates[segmentSetIdx], sizeof(setStates[segmentSetIdx]));
	}

	for (segmentSetIdx = 0; segmentSetIdx < 8; ++segmentSetIdx) {
		DeathStarSegmentSet* segmentSet;
		const XwaDeathStarFilmSet* state;

		segmentSet = &g_deathStarSegmentSets[segmentSetIdx];
		state = &setStates[segmentSetIdx];
		if (segmentSet->segments == NULL || segmentSet->count != state->count) {
			if (segmentSet->segments != NULL) {
				Memory_FreeTagged("DSSEGMENT", segmentSet->segments);
			}
			segmentSet->segments = NULL;
			if (state->count != 0) {
				segmentSet->segments = (DeathStarSegmentDef*)Memory_AllocTagged(
					"DSSEGMENT", sizeof(DeathStarSegmentDef) * state->count);
			}
		}

		segmentSet->count = state->count;
		segmentSet->baseYaw = state->baseYaw;
		segmentSet->basePitch = state->basePitch;
		segmentSet->fixedSegmentObjectType = state->fixedSegmentObjectType;
	}

	for (segmentSetIdx = 0; segmentSetIdx < 8; ++segmentSetIdx) {
		DeathStarSegmentSet* segmentSet;

		segmentSet = &g_deathStarSegmentSets[segmentSetIdx];
		for (segmentIdx = 0; segmentIdx < segmentSet->count; ++segmentIdx) {
			XwaDeathStarFilmSegment state;
			DeathStarSegmentDef* segment;

			Film_ReadBytes(&state, sizeof(state));
			segment = &segmentSet->segments[segmentIdx];
			segment->objectType = state.objectType;
			segment->flags = state.flags;
			segment->worldX = state.worldX;
			segment->worldY = state.worldY;
			segment->worldZ = state.worldZ;
			segment->yaw = state.yaw;
			segment->pitch = state.pitch;
			segment->nextSegmentSet = state.nextSegmentSet;
			segment->nextSegmentIdx = state.nextSegmentIdx;
			segment->activeSegmentCount = state.activeSegmentCount;
			segment->updateFn = DeathStarState_UpdateFnById(state.updateFnId);
			memcpy(segment->childObjects, state.childObjects, sizeof(segment->childObjects));
		}
	}
}
