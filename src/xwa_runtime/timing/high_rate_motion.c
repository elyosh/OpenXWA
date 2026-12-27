#include "xwa_runtime/timing/high_rate_motion.h"

#include "xwa/flight/flight.h"
#include "xwa/flight/player/player.h"
#include "xwa_runtime/runtime/object_list.h"
#include "xwa_runtime/timing/ai_lead.h"
#include "xwa_runtime/timing/ai_turns.h"
#include "xwa_runtime/timing/modern_flight_timing.h"

#include <string.h>

typedef struct XwaTurretAngleRemainder {
	uint16_t objectIdx;
	uint16_t objectSignature;
	uint8_t initialized;
	double axisA;
	double axisB;
} XwaTurretAngleRemainder;

typedef struct XwaMapCameraStepRemainder {
	int numerator;
	int direction;
} XwaMapCameraStepRemainder;

static XwaTurretAngleRemainder s_turretAngleRemainders[XWA_PLAYER_COUNT][2];
static XwaMapCameraStepRemainder s_mapCameraStepRemainders[XWA_PLAYER_COUNT];

void XwaHighRateMotion_Reset(void) {
	memset(s_turretAngleRemainders, 0, sizeof(s_turretAngleRemainders));
	memset(s_mapCameraStepRemainders, 0, sizeof(s_mapCameraStepRemainders));
	XwaAiTurns_Reset();
	XwaAiLead_Reset();
}

size_t XwaHighRateMotion_StateMaximum(void) {
	return sizeof(s_turretAngleRemainders) + sizeof(s_mapCameraStepRemainders) + XwaAiTurns_StateMaximum() +
		   XwaAiLead_StateMaximum();
}

void XwaHighRateMotion_PutState(XwaStateCursor* cursor, const XwaObjectSlotList* objects) {
	int player;
	int seat;

	for (player = 0; player < XWA_PLAYER_COUNT; ++player) {
		for (seat = 0; seat < 2; ++seat) {
			const XwaTurretAngleRemainder* angles = &s_turretAngleRemainders[player][seat];

			XwaStateCursor_PutU16(cursor, angles->objectIdx);
			XwaStateCursor_PutU16(cursor, angles->objectSignature);
			XwaStateCursor_PutU8(cursor, angles->initialized);
			XwaStateCursor_PutF64(cursor, angles->axisA);
			XwaStateCursor_PutF64(cursor, angles->axisB);
		}
		XwaStateCursor_PutI32(cursor, s_mapCameraStepRemainders[player].numerator);
		XwaStateCursor_PutI32(cursor, s_mapCameraStepRemainders[player].direction);
	}
	XwaAiTurns_PutState(cursor, objects);
	XwaAiLead_PutState(cursor, objects);
}

void XwaHighRateMotion_RestoreState(XwaStateCursor* cursor) {
	int player;
	int seat;

	for (player = 0; player < XWA_PLAYER_COUNT; ++player) {
		for (seat = 0; seat < 2; ++seat) {
			XwaTurretAngleRemainder* angles = &s_turretAngleRemainders[player][seat];

			angles->objectIdx = XwaStateCursor_GetU16(cursor);
			angles->objectSignature = XwaStateCursor_GetU16(cursor);
			angles->initialized = XwaStateCursor_GetU8(cursor);
			angles->axisA = XwaStateCursor_GetF64(cursor);
			angles->axisB = XwaStateCursor_GetF64(cursor);
		}
		s_mapCameraStepRemainders[player].numerator = XwaStateCursor_GetI32(cursor);
		s_mapCameraStepRemainders[player].direction = XwaStateCursor_GetI32(cursor);
	}
	XwaAiTurns_RestoreState(cursor);
	XwaAiLead_RestoreState(cursor);
}

int XwaHighRateMotion_ScaleAdvanceValue(int value) {
	if (!XwaModernFlightTiming_IsHighRate()) {
		return value;
	}
	return value * (uint16_t)g_elapsedTicks / 8;
}

int XwaHighRateMotion_ScaleMapCameraStep(int value, unsigned int playerIdx, int direction) {
	XwaMapCameraStepRemainder* state;
	int numerator;
	int scaled;

	if (!XwaModernFlightTiming_IsHighRate()) {
		s_mapCameraStepRemainders[playerIdx].numerator = 0;
		s_mapCameraStepRemainders[playerIdx].direction = 0;
		return value;
	}
	state = &s_mapCameraStepRemainders[playerIdx];
	if (state->direction != direction) {
		state->numerator = 0;
		state->direction = direction;
	}
	numerator = value * (uint16_t)g_elapsedTicks + state->numerator;
	scaled = numerator / 8;
	state->numerator = numerator % 8;
	return scaled;
}

void XwaHighRateMotion_ResetMapCameraStep(unsigned int playerIdx) {
	s_mapCameraStepRemainders[playerIdx].numerator = 0;
	s_mapCameraStepRemainders[playerIdx].direction = 0;
}

void XwaHighRateMotion_UpdateTurretAim(unsigned int playerIdx, int seatIdx, CraftData* craft) {
	double accumA;
	double accumB;
	double integrationScale;
	XwaTurretAngleRemainder* angleRemainder;

	if (XwaModernFlightTiming_IsHighRate()) {
		integrationScale = (double)(uint16_t)g_elapsedTicks / 8.0;
		accumA =
			craft->turretAim.aimAccumA[seatIdx] + ((double)g_players[playerIdx].smoothedInputPitch * 0.1 -
												   craft->turretAim.aimAccumA[seatIdx] * 0.25) *
													  integrationScale;
		accumB = craft->turretAim.aimAccumB[seatIdx] + ((double)g_players[playerIdx].smoothedInputYaw * 0.1 -
														craft->turretAim.aimAccumB[seatIdx] * 0.25) *
														   integrationScale;
	} else {
		integrationScale = 1.0;
		accumA = (double)g_players[playerIdx].smoothedInputPitch * 0.1 -
				 craft->turretAim.aimAccumA[seatIdx] * 0.25 + craft->turretAim.aimAccumA[seatIdx];
		accumB = (double)g_players[playerIdx].smoothedInputYaw * 0.1 -
				 craft->turretAim.aimAccumB[seatIdx] * 0.25 + craft->turretAim.aimAccumB[seatIdx];
	}
	angleRemainder = &s_turretAngleRemainders[playerIdx][seatIdx];
	if (!angleRemainder->initialized || angleRemainder->objectIdx != g_players[playerIdx].objectIndex ||
		angleRemainder->objectSignature != g_objectTable[g_players[playerIdx].objectIndex].objectSignature) {
		angleRemainder->objectIdx = (uint16_t)g_players[playerIdx].objectIndex;
		angleRemainder->objectSignature = g_objectTable[g_players[playerIdx].objectIndex].objectSignature;
		angleRemainder->initialized = 1;
		angleRemainder->axisA = 0.0;
		angleRemainder->axisB = 0.0;
	}
	craft->turretAim.aimAccumA[seatIdx] = (float)accumA;
	{
		double angleStep = accumA * integrationScale;
		int angleDelta;
		if (XwaModernFlightTiming_IsHighRate()) {
			angleStep += angleRemainder->axisA;
		} else {
			angleRemainder->axisA = 0.0;
		}
		angleDelta = (int)angleStep;
		angleRemainder->axisA = angleStep - angleDelta;
		craft->turretAim.aimAngleA[seatIdx] = (Q16Angle)(craft->turretAim.aimAngleA[seatIdx] + angleDelta);
	}
	craft->turretAim.aimAccumB[seatIdx] = (float)accumB;
	{
		double angleStep = accumB * integrationScale;
		int angleDelta;
		if (XwaModernFlightTiming_IsHighRate()) {
			angleStep += angleRemainder->axisB;
		} else {
			angleRemainder->axisB = 0.0;
		}
		angleDelta = (int)angleStep;
		angleRemainder->axisB = angleStep - angleDelta;
		craft->turretAim.aimAngleB[seatIdx] = (Q16Angle)(craft->turretAim.aimAngleB[seatIdx] + angleDelta);
	}
}

void XwaHighRateMotion_LimitTurretAim(unsigned int playerIdx, int seatIdx, const CraftData* craft, int limitA,
									  int limitB) {
	const int angleA = (int16_t)craft->turretAim.aimAngleA[seatIdx];
	const int angleB = (int16_t)craft->turretAim.aimAngleB[seatIdx];

	if (angleA > limitA || angleA < -limitA) {
		s_turretAngleRemainders[playerIdx][seatIdx].axisA = 0.0;
	}
	if (angleB > limitB || angleB < -limitB) {
		s_turretAngleRemainders[playerIdx][seatIdx].axisB = 0.0;
	}
}
