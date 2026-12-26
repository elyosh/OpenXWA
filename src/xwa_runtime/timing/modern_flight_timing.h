#ifndef XWA_RUNTIME_MODERN_FLIGHT_TIMING_H
#define XWA_RUNTIME_MODERN_FLIGHT_TIMING_H

#ifdef XWA_MODERN
#include "xwa_runtime/runtime/state_cursor.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum XwaModernFlightTimingReason {
	XWA_MODERN_TIMING_CONFIGURED,
	XWA_MODERN_TIMING_MULTIPLAYER
} XwaModernFlightTimingReason;

typedef struct XwaModernAiCadence {
	uint16_t elapsed_ticks;
	uint8_t due;
} XwaModernAiCadence;

void XwaModernFlightTiming_Configure(int requested_step_ticks);
/* The step length of a multiplayer flight. The host chooses it and sends it
   before the flight starts, because all computers must run the same steps.
   XwaModernFlightTiming_SetNetworkStepTicks returns 0 if the length can't be
   used: it must be 1, 2, 4 or 8. */
int XwaModernFlightTiming_HostStepTicks(void);
int XwaModernFlightTiming_SetNetworkStepTicks(int step_ticks);
void XwaModernFlightTiming_BeginSession(int player_count);
void XwaModernFlightTiming_EndSession(void);
int XwaModernFlightTiming_StepTicks(void);

/* Saves and restores the ticks that wait for the next step of 8 ticks, for a
   multiplayer flight (flight_checkpoint.h). Those of the local transient
   objects and the impact marks aren't saved: these only exist on this
   computer. */
enum { XWA_MODERN_FLIGHT_TIMING_STATE_SIZE = 5 };
void XwaModernFlightTiming_PutState(XwaStateCursor* cursor);
void XwaModernFlightTiming_RestoreState(XwaStateCursor* cursor);
/* How much Sound_FlushQueuedEffects lowers the priority of the playing
   sounds at game time `game_time`. The original flushes once per flight
   frame, and its flight frames are 8 ticks apart, so a playing sound loses 1
   every 8 ticks and new sounds can take its slot. With unlocked timing,
   flight frames come faster, and sounds would lose their slots sooner,
   depending on the frame rate. So in unlocked timing this counts the 8-tick
   steps of game time since the last call, and carries the rest over; in
   compatibility timing, it is 1, as in the original. */
int XwaModernFlightTiming_SoundPriorityDecay(int game_time);
/* Uses `step_ticks` for the rest of the flight session: a film plays with
   the step that it was recorded with. Values outside 1 to 8 are ignored. */
void XwaModernFlightTiming_UseFilmStepTicks(int step_ticks);
/* Films recorded by the original game don't save a timing step. Their steps
   ran the original code, so they play in compatibility timing, whatever the
   player's setting. */
void XwaModernFlightTiming_UseOriginalFilmTiming(void);
int XwaModernFlightTiming_HangarStepTicks(void);
int XwaModernFlightTiming_IsHighRate(void);

void XwaModernFlightTiming_BeginAdvance(uint16_t elapsed_ticks);
/* Starts the cadences again from 0, then begins the advance of the current
   step. Film recording and playback call it at the same step, so that the
   cadences run on the same steps in both. */
void XwaModernFlightTiming_RestartCadence(uint16_t elapsed_ticks);
/* Whether this step is one of the 8-tick steps of the original. Always 1 in
   compatibility timing. */
int XwaModernFlightTiming_IsLegacyCadenceDue(void);
XwaModernAiCadence XwaModernFlightTiming_BeginAiAdvance(uint16_t elapsed_ticks);
/* Number of AI steps started by XwaModernFlightTiming_BeginAiAdvance since
   the game started. */
uint32_t XwaModernFlightTiming_AiStepCount(void);
int XwaModernFlightTiming_AdvanceTransientAnimation(uint16_t elapsed_ticks);
int XwaModernFlightTiming_AdvanceGlowMarkAnimation(uint16_t elapsed_ticks);
int XwaModernFlightTiming_ScaleStepTicks(int step_start_time, uint16_t elapsed_ticks, uint32_t rate,
										 uint32_t divisor);

#ifdef __cplusplus
}
#endif
#else
#define XwaModernFlightTiming_ScaleStepTicks(stepStartTime, elapsedTicks, rate, divisor)                     \
	((elapsedTicks) * (rate) / (divisor))
#endif

#endif
