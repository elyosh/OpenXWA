#include "xwa_runtime/timing/modern_flight_timing.h"

#include "aeron/log.h"

#include <stdint.h>

enum {
	XWA_MODERN_UNLOCKED_STEP_TICKS = 1,
	XWA_MODERN_HANGAR_STEP_TICKS = 4,
	XWA_MODERN_COMPATIBILITY_STEP_TICKS = 8,
	/* The step length that a host chooses for a multiplayer flight. A longer
	   one needs less CPU time, but the picture changes less often. */
	XWA_MODERN_HOST_STEP_TICKS = 2,
};

static int g_requestedStepTicks = XWA_MODERN_UNLOCKED_STEP_TICKS;
static int g_effectiveStepTicks = XWA_MODERN_COMPATIBILITY_STEP_TICKS;
static XwaModernFlightTimingReason g_timingReason = XWA_MODERN_TIMING_CONFIGURED;
static uint16_t g_pendingLegacyCadenceTicks;
static int g_legacyCadenceDue;
static uint16_t g_pendingAiTicks;
/* AI steps since the game started, for --frame-times-out. */
static uint32_t g_aiStepCount;
static uint16_t g_pendingTransientAnimationTicks;
static uint16_t g_pendingGlowMarkAnimationTicks;

static const char* XwaModernFlightTiming_ReasonName(XwaModernFlightTimingReason reason) {
	switch (reason) {
		case XWA_MODERN_TIMING_MULTIPLAYER:
			return "multiplayer";
		case XWA_MODERN_TIMING_CONFIGURED:
		default:
			return "configured";
	}
}

static uint16_t XwaModernFlightTiming_SaturatingAdd(uint16_t accumulated, uint16_t elapsed_ticks) {
	const uint32_t sum = (uint32_t)accumulated + elapsed_ticks;
	return sum > UINT16_MAX ? UINT16_MAX : (uint16_t)sum;
}

static void XwaModernFlightTiming_ResetAccumulators(void) {
	g_pendingLegacyCadenceTicks = 0;
	g_legacyCadenceDue = 0;
	g_pendingAiTicks = 0;
	g_pendingTransientAnimationTicks = 0;
	g_pendingGlowMarkAnimationTicks = 0;
}

void XwaModernFlightTiming_Configure(int requested_step_ticks) {
	g_requestedStepTicks = requested_step_ticks;
}

int XwaModernFlightTiming_HostStepTicks(void) { return XWA_MODERN_HOST_STEP_TICKS; }

int XwaModernFlightTiming_SetNetworkStepTicks(int step_ticks) {
	if (step_ticks != 1 && step_ticks != 2 && step_ticks != 4 && step_ticks != 8) {
		return 0;
	}
	g_effectiveStepTicks = step_ticks;
	Aeron_LogInfo("xwa.flight.timing", "multiplayer step=%d", step_ticks);
	return 1;
}

void XwaModernFlightTiming_BeginSession(int player_count) {
	XwaModernFlightTiming_ResetAccumulators();

	if (player_count != 1) {
		/* The clients get the host's length later, with the players' options. */
		g_effectiveStepTicks = XWA_MODERN_HOST_STEP_TICKS;
		g_timingReason = XWA_MODERN_TIMING_MULTIPLAYER;
	} else {
		g_effectiveStepTicks = g_requestedStepTicks;
		g_timingReason = XWA_MODERN_TIMING_CONFIGURED;
	}

	Aeron_LogInfo("xwa.flight.timing", "session requested=%d effective=%d reason=%s", g_requestedStepTicks,
				  g_effectiveStepTicks, XwaModernFlightTiming_ReasonName(g_timingReason));
}

void XwaModernFlightTiming_EndSession(void) {
	g_effectiveStepTicks = XWA_MODERN_COMPATIBILITY_STEP_TICKS;
	g_timingReason = XWA_MODERN_TIMING_CONFIGURED;
	XwaModernFlightTiming_ResetAccumulators();
}

int XwaModernFlightTiming_StepTicks(void) { return g_effectiveStepTicks; }

void XwaModernFlightTiming_PutState(XwaStateCursor* cursor) {
	XwaStateCursor_PutU16(cursor, g_pendingLegacyCadenceTicks);
	XwaStateCursor_PutU8(cursor, (uint8_t)(g_legacyCadenceDue != 0));
	XwaStateCursor_PutU16(cursor, g_pendingAiTicks);
}

void XwaModernFlightTiming_RestoreState(XwaStateCursor* cursor) {
	g_pendingLegacyCadenceTicks = XwaStateCursor_GetU16(cursor);
	g_legacyCadenceDue = XwaStateCursor_GetU8(cursor);
	g_pendingAiTicks = XwaStateCursor_GetU16(cursor);
}

int XwaModernFlightTiming_SoundPriorityDecay(int game_time) {
	static int lastGameTime;
	static int pendingTicks;
	int decay;

	if (!XwaModernFlightTiming_IsHighRate()) {
		lastGameTime = game_time;
		pendingTicks = 0;
		return 1;
	}
	/* A new flight starts its game time again. */
	if (game_time < lastGameTime) {
		lastGameTime = game_time;
		pendingTicks = 0;
	}
	pendingTicks += game_time - lastGameTime;
	lastGameTime = game_time;
	decay = pendingTicks / XWA_MODERN_COMPATIBILITY_STEP_TICKS;
	pendingTicks %= XWA_MODERN_COMPATIBILITY_STEP_TICKS;
	return decay;
}

void XwaModernFlightTiming_UseFilmStepTicks(int step_ticks) {
	if (step_ticks < XWA_MODERN_UNLOCKED_STEP_TICKS || step_ticks > XWA_MODERN_COMPATIBILITY_STEP_TICKS ||
		step_ticks == g_effectiveStepTicks) {
		return;
	}
	Aeron_LogInfo("xwa.flight.timing", "film: step %d instead of %d", step_ticks, g_effectiveStepTicks);
	g_effectiveStepTicks = step_ticks;
}

void XwaModernFlightTiming_UseOriginalFilmTiming(void) {
	XwaModernFlightTiming_UseFilmStepTicks(XWA_MODERN_COMPATIBILITY_STEP_TICKS);
}

int XwaModernFlightTiming_HangarStepTicks(void) {
	return XwaModernFlightTiming_IsHighRate() ? XWA_MODERN_HANGAR_STEP_TICKS : g_effectiveStepTicks;
}

int XwaModernFlightTiming_IsHighRate(void) {
	return g_effectiveStepTicks < XWA_MODERN_COMPATIBILITY_STEP_TICKS;
}

void XwaModernFlightTiming_BeginAdvance(uint16_t elapsed_ticks) {
	if (!XwaModernFlightTiming_IsHighRate()) {
		g_pendingLegacyCadenceTicks = 0;
		g_legacyCadenceDue = 1;
		return;
	}

	g_pendingLegacyCadenceTicks =
		XwaModernFlightTiming_SaturatingAdd(g_pendingLegacyCadenceTicks, elapsed_ticks);
	if (g_pendingLegacyCadenceTicks >= XWA_MODERN_COMPATIBILITY_STEP_TICKS) {
		g_pendingLegacyCadenceTicks -= XWA_MODERN_COMPATIBILITY_STEP_TICKS;
		g_legacyCadenceDue = 1;
	} else {
		g_legacyCadenceDue = 0;
	}
}

void XwaModernFlightTiming_RestartCadence(uint16_t elapsed_ticks) {
	XwaModernFlightTiming_ResetAccumulators();
	XwaModernFlightTiming_BeginAdvance(elapsed_ticks);
}

int XwaModernFlightTiming_IsLegacyCadenceDue(void) {
	return !XwaModernFlightTiming_IsHighRate() || g_legacyCadenceDue;
}

XwaModernAiCadence XwaModernFlightTiming_BeginAiAdvance(uint16_t elapsed_ticks) {
	XwaModernAiCadence cadence;

	if (!XwaModernFlightTiming_IsHighRate()) {
		cadence.elapsed_ticks = elapsed_ticks;
		cadence.due = 1;
		++g_aiStepCount;
		return cadence;
	}

	g_pendingAiTicks = XwaModernFlightTiming_SaturatingAdd(g_pendingAiTicks, elapsed_ticks);
	if (g_pendingAiTicks >= XWA_MODERN_COMPATIBILITY_STEP_TICKS) {
		cadence.elapsed_ticks = XWA_MODERN_COMPATIBILITY_STEP_TICKS;
		cadence.due = 1;
		++g_aiStepCount;
		g_pendingAiTicks -= XWA_MODERN_COMPATIBILITY_STEP_TICKS;
	} else {
		cadence.elapsed_ticks = 0;
		cadence.due = 0;
	}
	return cadence;
}

int XwaModernFlightTiming_AdvanceTransientAnimation(uint16_t elapsed_ticks) {
	if (!XwaModernFlightTiming_IsHighRate()) {
		return 1;
	}

	g_pendingTransientAnimationTicks =
		XwaModernFlightTiming_SaturatingAdd(g_pendingTransientAnimationTicks, elapsed_ticks);
	if (g_pendingTransientAnimationTicks < XWA_MODERN_COMPATIBILITY_STEP_TICKS) {
		return 0;
	}
	g_pendingTransientAnimationTicks -= XWA_MODERN_COMPATIBILITY_STEP_TICKS;
	return 1;
}

int XwaModernFlightTiming_AdvanceGlowMarkAnimation(uint16_t elapsed_ticks) {
	if (!XwaModernFlightTiming_IsHighRate()) {
		return 1;
	}

	g_pendingGlowMarkAnimationTicks =
		XwaModernFlightTiming_SaturatingAdd(g_pendingGlowMarkAnimationTicks, elapsed_ticks);
	if (g_pendingGlowMarkAnimationTicks < XWA_MODERN_COMPATIBILITY_STEP_TICKS) {
		return 0;
	}
	g_pendingGlowMarkAnimationTicks -= XWA_MODERN_COMPATIBILITY_STEP_TICKS;
	return 1;
}

/* Returns elapsed_ticks * rate / divisor, for the stock code that scales a
   step's ticks this way, such as elapsed_ticks >> 1 (rate 1, divisor 2) or
   a rate per second (divisor 236). The division drops the remainder on each
   step. The stock steps are at least 8 ticks long, so little is lost, but a
   high-rate step can be 1 tick long: 1 >> 1 is 0, and so is any rate below
   236 per second. So in high-rate mode, this returns how much
   game time * rate / divisor grows over the step, from `step_start_time`.
   Over several steps, the results then add up to the full rate, whatever the
   size of the steps. */
int XwaModernFlightTiming_ScaleStepTicks(int step_start_time, uint16_t elapsed_ticks, uint32_t rate,
										 uint32_t divisor) {
	int64_t start_time;

	if (!XwaModernFlightTiming_IsHighRate()) {
		return (int)((int64_t)elapsed_ticks * rate / divisor);
	}
	start_time = step_start_time;
	return (int)((start_time + elapsed_ticks) * rate / divisor - start_time * rate / divisor);
}

uint32_t XwaModernFlightTiming_AiStepCount(void) { return g_aiStepCount; }
