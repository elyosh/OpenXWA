#include "xwa_runtime/net/flight_inputs.h"

#include "xwa/flight/player/player.h"
#include "xwa/net/net_session.h"
#include "xwa_runtime/timing/modern_flight_timing.h"

#include <string.h>

enum {
	WIRE_KEY_MASK = 0x1ff,
	WIRE_FIRE = 1 << 9,
	WIRE_ROLL = 1 << 10,
	WIRE_THROTTLE = 1 << 11,
	KEY_MOD_FIRE = 1,
	KEY_MOD_ROLL = 2,
	/* A flight can't last this long (13 days). */
	MAX_TICK = 1 << 28
};

/* The last confirmed controls of each player. The history doesn't keep them:
 * the simulation removes the inputs that it has used. */
static struct {
	int tick; /* 0: none */
	FlightInputFrameRecord input;
} g_lastConfirmed[XWA_INPUT_HISTORY_PLAYER_COUNT];

void XwaFlightInputs_Reset(void) { memset(g_lastConfirmed, 0, sizeof(g_lastConfirmed)); }

void XwaFlightInputs_Put(XwaStateCursor* cursor, int tick, const FlightInputFrameRecord* input) {
	uint16_t bits = input->key & WIRE_KEY_MASK;

	if (input->keyMods & KEY_MOD_FIRE)
		bits |= WIRE_FIRE;
	if (input->keyMods & KEY_MOD_ROLL)
		bits |= WIRE_ROLL;
	if (input->keyMods & XWA_INPUT_THROTTLE_PRESENT)
		bits |= WIRE_THROTTLE;
	XwaStateCursor_PutI32(cursor, tick);
	XwaStateCursor_PutU16(cursor, bits);
	XwaStateCursor_PutU8(cursor, (uint8_t)input->axisX);
	XwaStateCursor_PutU8(cursor, (uint8_t)input->axisY);
	XwaStateCursor_PutU8(cursor, (uint8_t)input->axisR);
	XwaStateCursor_PutU16(cursor, input->throttle);
}

int XwaFlightInputs_Get(XwaStateCursor* cursor, int* tick, FlightInputFrameRecord* input) {
	uint16_t bits;

	memset(input, 0, sizeof(*input));
	*tick = XwaStateCursor_GetI32(cursor);
	bits = XwaStateCursor_GetU16(cursor);
	input->key = bits & WIRE_KEY_MASK;
	if (bits & WIRE_FIRE)
		input->keyMods |= KEY_MOD_FIRE;
	if (bits & WIRE_ROLL)
		input->keyMods |= KEY_MOD_ROLL;
	input->axisX = (int8_t)XwaStateCursor_GetU8(cursor);
	input->axisY = (int8_t)XwaStateCursor_GetU8(cursor);
	input->axisR = (int8_t)XwaStateCursor_GetU8(cursor);
	input->throttle = XwaStateCursor_GetU16(cursor);
	if (bits & WIRE_THROTTLE)
		input->keyMods |= XWA_INPUT_THROTTLE_PRESENT;
	else
		input->throttle = 0;
	return cursor->ok && *tick > 0 && *tick < MAX_TICK && *tick % XwaModernFlightTiming_StepTicks() == 0;
}

/* Returns the index of the first input that isn't before `tick`. */
static int XwaFlightInputs_Find(int player, int tick) {
	const InputFrame* history = g_inputHistory[player];
	int index = g_inputFrameCount[player];

	while (index > 0 && history[index - 1].timestamp >= tick)
		--index;
	return index;
}

int XwaFlightInputs_Has(int player, int tick) {
	const int index = XwaFlightInputs_Find(player, tick);

	return index < g_inputFrameCount[player] && g_inputHistory[player][index].timestamp == tick;
}

/* As FlightSync_InsertInputFrame @ 0x4F8350: a confirmed input, or one that
 * waits for its world message, stays as it is. */
static int XwaFlightInputs_Add(int player, int tick, const FlightInputFrameRecord* input,
							   XwaFlightInputState state) {
	const int count = g_inputFrameCount[player];
	const int index = XwaFlightInputs_Find(player, tick);
	InputFrame* frame = &g_inputHistory[player][index];

	if (index < count && frame->timestamp == tick) {
		if (frame->valid == XWA_FLIGHT_INPUT_CONFIRMED || frame->applied)
			return 1;
	} else {
		if (count == XWA_INPUT_HISTORY_FRAME_COUNT)
			return 0;
		memmove(frame + 1, frame, (size_t)(count - index) * sizeof(*frame));
		++g_inputFrameCount[player];
	}
	frame->timestamp = tick;
	frame->valid = state;
	frame->applied = 0;
	frame->input = *input;
	if (state == XWA_FLIGHT_INPUT_REAL)
		frame->applied = NetSession_GetLocalPlayerId() != 0;
	return 1;
}

int XwaFlightInputs_AddReal(int player, int tick, const FlightInputFrameRecord* input) {
	return XwaFlightInputs_Add(player, tick, input, XWA_FLIGHT_INPUT_REAL);
}

int XwaFlightInputs_AddConfirmed(int player, int tick, const FlightInputFrameRecord* input) {
	if (tick > g_lastConfirmed[player].tick) {
		g_lastConfirmed[player].tick = tick;
		g_lastConfirmed[player].input = *input;
	}
	return XwaFlightInputs_Add(player, tick, input, XWA_FLIGHT_INPUT_CONFIRMED);
}

void XwaFlightInputs_Restore(void) {
	for (int player = 0; player < XWA_INPUT_HISTORY_PLAYER_COUNT; ++player) {
		InputFrame* history = g_inputHistory[player];
		int kept = 0;

		for (int i = 0; i < g_inputFrameCount[player]; ++i) {
			if (history[i].valid != XWA_FLIGHT_INPUT_PREDICTED && g_players[player].connectedFlag &&
				history[i].timestamp > g_players[player].lockstepTimestamp)
				history[kept++] = history[i];
		}
		g_inputFrameCount[player] = kept;
	}
}

static void XwaFlightInputs_PredictPlayer(int player, int tick) {
	const InputFrame* history = g_inputHistory[player];
	const FlightInputFrameRecord* last = g_lastConfirmed[player].tick ? &g_lastConfirmed[player].input : NULL;
	int last_tick = g_lastConfirmed[player].tick;
	FlightInputFrameRecord input;

	for (int i = 0; i < g_inputFrameCount[player] && history[i].timestamp <= tick; ++i) {
		if (history[i].valid == XWA_FLIGHT_INPUT_PREDICTED)
			continue;
		if (history[i].timestamp == tick)
			return;
		if (history[i].timestamp >= last_tick) {
			last_tick = history[i].timestamp;
			last = &history[i].input;
		}
	}
	if (last == NULL)
		return;
	memset(&input, 0, sizeof(input));
	input.axisX = last->axisX;
	input.axisY = last->axisY;
	input.axisR = last->axisR;
	input.keyMods = last->keyMods & KEY_MOD_ROLL;
	/* With a full history, the player's craft only keeps its movement until
	 * the next world message. */
	XwaFlightInputs_Add(player, tick, &input, XWA_FLIGHT_INPUT_PREDICTED);
}

void XwaFlightInputs_Predict(int tick) {
	for (int player = 0; player < XWA_INPUT_HISTORY_PLAYER_COUNT; ++player) {
		if (player != g_localPlayer && g_players[player].connectedFlag)
			XwaFlightInputs_PredictPlayer(player, tick);
	}
}
