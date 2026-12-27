#include "xwa_runtime/net/flight_frame.h"

#include "aeron/log.h"
#include "aeron/time.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/player/player.h"
#include "xwa/flight/yard.h"
#include "xwa/net/flight_net.h"
#include "xwa/net/net_session.h"
#include "xwa/render/renderer.h"
#include "xwa/util/time.h"
#include "xwa_runtime/input/flight_controls.h"
#include "xwa_runtime/net/flight_checksum.h"
#include "xwa_runtime/net/flight_inputs.h"
#include "xwa_runtime/net/flight_packets.h"
#include "xwa_runtime/net/flight_resync.h"
#include "xwa_runtime/timing/modern_flight_timing.h"

#include <string.h>

enum {
	/* The prediction goes at most this far (1.1 s). */
	MAX_PREDICTION_TICKS = 256,
	/* From the original: a client waits for the host when its clock is this
	 * far ahead (7 s). */
	HOST_SILENT_TICKS = 1652,
	/* The confirmed time advances by 8 ticks at once. The clock only changes when it is further from its
	 * target than this movement. */
	CLOCK_BEHIND_TICKS = XWA_FLIGHT_WORLD_TICKS / 2,
	CLOCK_AHEAD_TICKS = 3 * XWA_FLIGHT_WORLD_TICKS / 2,
	STATS_US = 1000000
};

/* The part of a display frame that the simulation can use. The rest is for the
 * drawing. */
static const double FRAME_SHARE = 0.6;

static struct {
	/* The world message whose steps are running, or NULL. */
	const XwaFlightWorldMessage* world;
	/* 1 after a world message, until the prediction is back at the time of the
	 * last picture. */
	int rebuilding;
	int drawn_tick;
	/* The controls are read once per frame, when the first step needs them. */
	int controls_read;
	FlightInputFrameRecord controls;
	uint64_t deadline;
	int steps;
	int in_predicted_step;
	/* For the log, once per second. */
	uint64_t stats_start;
	uint64_t longest_frame;
	int frames;
	int pictures;
	int unfinished;
	int messages;
	int confirmed_steps;
	int predicted_steps;
} g_frame;

void XwaFlightFrame_Begin(void) {
	memset(&g_frame, 0, sizeof(g_frame));
	XwaFlightPackets_Begin();
	XwaFlightChecksum_Begin();
	XwaFlightResync_Begin();
}

static void XwaFlightFrame_StartBudget(void) {
	double rate = Aeron_PresentationRate();

	if (!(rate >= 1.0 && rate <= 1000.0))
		rate = 60.0;
	g_frame.deadline = Aeron_NowUs() + (uint64_t)(FRAME_SHARE * 1000000.0 / rate);
	g_frame.steps = 0;
	g_frame.controls_read = 0;
}

/* Each frame runs at least one step. */
static int XwaFlightFrame_HasTime(void) { return g_frame.steps == 0 || Aeron_NowUs() < g_frame.deadline; }

static void XwaFlightFrame_Step(int predicted) {
	const int step = XwaModernFlightTiming_StepTicks();
	const int target = g_gameTime + step;

	g_flightSimSideEffectsSuppressed = predicted;
	g_frame.in_predicted_step = predicted;
	Flight_StepSimToTime(target);
	/* The original runs it here too, after the one in the step. */
	if (g_provingGroundsModeActive)
		Yard_UpdateChallengeTick(step);
	g_frame.in_predicted_step = 0;
	g_gameTime = target;
	++g_frame.steps;
}

int XwaFlightFrame_InPredictedStep(void) { return g_frame.in_predicted_step; }

/* Goes back to the confirmed world and gives it the inputs of the message. */
static void XwaFlightFrame_BeginWorld(const XwaFlightWorldMessage* world) {
	if (world->tick != g_serverTickTime + XWA_FLIGHT_WORLD_TICKS)
		Aeron_LogWarn("xwa.network", "world messages between %d and %d are missing", g_serverTickTime,
					  world->tick);
	Flight_RestoreWorldState();
	g_gameTime = g_serverTickTime;
	XwaFlightInputs_Restore();
	for (int i = 0; i < world->count; ++i) {
		const XwaFlightWorldInput* input = &world->inputs[i];

		if (g_players[input->player].connectedFlag &&
			!XwaFlightInputs_AddConfirmed(input->player, input->tick, &input->input))
			Aeron_LogWarn("xwa.network", "no space for the confirmed input of player %d at tick %d",
						  input->player, input->tick);
	}
	for (int player = 0; player < XWA_INPUT_HISTORY_PLAYER_COUNT; ++player) {
		g_playerAbortFlags[player] = (world->departed >> player) & 1;
	}
	g_frame.world = world;
	++g_frame.messages;
}

static void XwaFlightFrame_EndWorld(void) {
	/* The cameras move once for all the steps of the message. */
	g_elapsedTicks = XWA_FLIGHT_WORLD_TICKS;
	for (int player = 0; player < XWA_INPUT_HISTORY_PLAYER_COUNT; ++player) {
		if (g_players[player].connectedFlag && player != g_localPlayer)
			FlightView_UpdatePlayerCamera(player);
	}
	FlightView_UpdatePlayerCamera(g_localPlayer);
	g_gameTime = g_frame.world->tick;
	g_serverTickTime = g_frame.world->tick;
	Flight_SaveWorldState();
	XwaFlightChecksum_WorldSaved();
	g_frame.world = NULL;
	g_frame.rebuilding = 1;
}

/* The local player pressed a key or the host sent a packet that ends the
 * flight. */
static int XwaFlightFrame_HasLeft(void) {
	return !g_players[g_localPlayer].connectedFlag || g_flightNetHostAbortReceived;
}

void XwaFlightFrame_DropPrediction(void) {
	if (g_gameTime != g_serverTickTime) {
		Flight_RestoreWorldState();
		g_gameTime = g_serverTickTime;
		g_frame.world = NULL;
	}
	g_players[g_localPlayer].connectedFlag = 0;
}

static int XwaFlightFrame_RunWorldMessages(void) {
	for (;;) {
		if (g_frame.world == NULL) {
			const XwaFlightWorldMessage* world = XwaFlightPackets_Read();

			if (XwaFlightFrame_HasLeft())
				return 1;
			if (world == NULL) {
				/* The host then reads its own message. */
				if (XwaFlightPackets_SendWorldMessage())
					continue;
				return 1;
			}
			XwaFlightFrame_BeginWorld(world);
		}
		while (g_gameTime < g_frame.world->tick && g_flightMissionEndPending != 1) {
			if (!XwaFlightFrame_HasTime())
				return 0;
			XwaFlightFrame_Step(0);
			++g_frame.confirmed_steps;
		}
		XwaFlightFrame_EndWorld();
		if (g_flightMissionEndPending == 1)
			return 1;
	}
}

int XwaFlightFrame_Confirm(void) {
	XwaFlightFrame_StartBudget();
	return XwaFlightFrame_RunWorldMessages();
}

/* Moves the input clock toward the confirmed time plus its lead, by one tick
 * per frame, so that nobody sees it. */
static void XwaFlightFrame_AdjustClock(void) {
	const int target = g_serverTickTime + g_flightNetClockLeadAllowanceMs;
	const int behind = target - g_inputTimestamp;
	int change = 0;

	if (g_inputTimestamp < g_serverTickTime)
		change = behind;
	else if (behind > CLOCK_BEHIND_TICKS)
		change = 1;
	else if (behind < -CLOCK_AHEAD_TICKS)
		change = -1;
	g_inputTimestamp += change;
	g_flightNetClockAdjustAccumTicks -= change;
}

/* As the start of FlightNet_SampleAndSendInput @ 0x4ED7F0. */
static void XwaFlightFrame_ReadControls(void) {
	FlightInputFrameRecord* controls = &g_frame.controls;

	g_frame.controls_read = 1;
	FlightInput_Read(-2);
	memset(controls, 0, sizeof(*controls));
	controls->key = g_actionKey;
	controls->axisX = (int8_t)((uint8_t)g_ctrlAxisX & 0xfeu);
	controls->axisY = (int8_t)((uint8_t)g_ctrlAxisY & 0xfeu);
	controls->axisR = (int8_t)((uint8_t)g_ctrlAxisR & 0xfeu);
	controls->keyMods = (uint8_t)g_keyMods & 3u;
	XwaFlightControls_SampleThrottle(controls);
	g_currentInputFrame = *controls;
}

/* The steps of one frame get the same controls, but only the first one gets
 * the key press and the throttle change. */
static int XwaFlightFrame_AddLocalInput(int tick) {
	/* A step that runs again uses its input again. */
	if (XwaFlightInputs_Has(g_localPlayer, tick))
		return 1;
	if (g_inputFrameCount[g_localPlayer] >= XWA_INPUT_HISTORY_FRAME_COUNT)
		return 0;
	if (!g_frame.controls_read)
		XwaFlightFrame_ReadControls();
	XwaFlightInputs_AddReal(g_localPlayer, tick, &g_frame.controls);
	XwaFlightPackets_QueueInput(tick, &g_frame.controls);
	g_frame.controls.key = 0;
	g_frame.controls.throttle = 0;
	g_frame.controls.keyMods &= (uint8_t)~XWA_INPUT_THROTTLE_PRESENT;
	return 1;
}

static void XwaFlightFrame_Predict(void) {
	const int step = XwaModernFlightTiming_StepTicks();
	int target = g_inputTimestamp - g_inputTimestamp % step;

	/* The picture never goes back in time. */
	if (target < g_frame.drawn_tick)
		target = g_frame.drawn_tick;
	if (target > g_serverTickTime + MAX_PREDICTION_TICKS)
		target = g_serverTickTime + MAX_PREDICTION_TICKS;
	while (g_gameTime < target && XwaFlightFrame_HasTime()) {
		if (!XwaFlightFrame_AddLocalInput(g_gameTime + step))
			break;
		XwaFlightInputs_Predict(g_gameTime + step);
		XwaFlightFrame_Step(1);
		++g_frame.predicted_steps;
	}
}

static XwaFlightFrameResult XwaFlightFrame_RunStages(void) {
	g_inputTimestamp += (int)Time_GetFrameDelta();
	XwaFlightPackets_SendInputs();
	XwaFlightResync_Send();
	/* An unfinished prediction ends before the next message is used.
	 * Otherwise its steps are lost, and a slow computer needs longer until its
	 * next picture. */
	if (g_frame.world != NULL || !g_frame.rebuilding) {
		if (!XwaFlightFrame_RunWorldMessages())
			return XWA_FLIGHT_FRAME_UNFINISHED;
		if (XwaFlightFrame_HasLeft()) {
			XwaFlightFrame_DropPrediction();
			return XWA_FLIGHT_FRAME_END;
		}
		/* Only the confirmed world decides about the end of the mission. */
		if (g_gameTime == g_serverTickTime && (Flight_CheckMissionEndAndExitRequest() || g_flightExitRequest))
			return XWA_FLIGHT_FRAME_END;
		XwaFlightFrame_AdjustClock();
		if (!NetSession_GetLocalPlayerId() &&
			g_inputTimestamp - g_serverTickTime > g_flightNetClockLeadAllowanceMs + HOST_SILENT_TICKS)
			return XWA_FLIGHT_FRAME_HOST_SILENT;
	}
	XwaFlightFrame_Predict();
	XwaFlightPackets_SendInputs();
	if (g_gameTime < g_frame.drawn_tick)
		return XWA_FLIGHT_FRAME_UNFINISHED;
	if (!g_frame.rebuilding && g_gameTime == g_frame.drawn_tick)
		return XWA_FLIGHT_FRAME_UNCHANGED;
	g_frame.rebuilding = 0;
	g_frame.drawn_tick = g_gameTime;
	return XWA_FLIGHT_FRAME_DRAW;
}

static void XwaFlightFrame_LogStats(uint64_t start, XwaFlightFrameResult result) {
	const uint64_t now = Aeron_NowUs();
	int compared;
	int different;

	++g_frame.frames;
	g_frame.pictures += result == XWA_FLIGHT_FRAME_DRAW;
	g_frame.unfinished += result == XWA_FLIGHT_FRAME_UNFINISHED;
	if (now - start > g_frame.longest_frame)
		g_frame.longest_frame = now - start;
	if (g_frame.stats_start == 0)
		g_frame.stats_start = start;
	if (now - g_frame.stats_start < STATS_US)
		return;
	XwaFlightChecksum_Counts(&compared, &different);
	Aeron_LogVerbose(
		"xwa.netstats",
		"tick=%d ahead=%d lead=%d frames=%d pictures=%d unfinished=%d messages=%d steps[confirmed=%d "
		"predicted=%d] longest=%.1fms compared=%d different=%d",
		g_serverTickTime, g_inputTimestamp - g_serverTickTime, g_flightNetClockLeadAllowanceMs,
		g_frame.frames, g_frame.pictures, g_frame.unfinished, g_frame.messages, g_frame.confirmed_steps,
		g_frame.predicted_steps, (double)g_frame.longest_frame / 1000.0, compared, different);
	g_frame.stats_start = now;
	g_frame.longest_frame = 0;
	g_frame.frames = g_frame.pictures = g_frame.unfinished = g_frame.messages = 0;
	g_frame.confirmed_steps = g_frame.predicted_steps = 0;
}

XwaFlightFrameResult XwaFlightFrame_Run(void) {
	const uint64_t start = Aeron_NowUs();
	XwaFlightFrameResult result;

	XwaFlightFrame_StartBudget();
	result = XwaFlightFrame_RunStages();
	XwaFlightFrame_LogStats(start, result);
	return result;
}
