#ifndef XWA_RUNTIME_AI_TURNS_H
#define XWA_RUNTIME_AI_TURNS_H

#include "xwa_runtime/runtime/state_cursor.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct XwaObjectSlotList; /* object_list.h */

/* The AI turns in high-rate mode. The AI runs every 8 ticks and turns the
   craft at once, but the craft moves on every step. These functions undo each
   turn that the AI makes, and apply it a little on each step after the AI
   step. */

/* Drops the AI turns that high-rate mode still has to apply. */
void XwaAiTurns_Reset(void);

/* Saves and restores the turns of the regions' craft, for a multiplayer
   flight (flight_checkpoint.h). */
size_t XwaAiTurns_StateMaximum(void);
void XwaAiTurns_PutState(XwaStateCursor* cursor, const struct XwaObjectSlotList* objects);
void XwaAiTurns_RestoreState(XwaStateCursor* cursor);
/* Runs the AI for `elapsedTicks` ticks, and spreads the turns it makes over
   the next steps. */
void XwaAiTurns_UpdateAllCraftAI(uint16_t elapsedTicks);
/* Applies the part of the AI turn of craft `slot` that is due at game time
   `time`. Call it when the craft has moved to that time. */
void XwaAiTurns_Apply(uint16_t slot, int time);

#ifdef __cplusplus
}
#endif

#endif
