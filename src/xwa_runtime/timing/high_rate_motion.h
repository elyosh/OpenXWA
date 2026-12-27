#ifndef XWA_RUNTIME_HIGH_RATE_MOTION_H
#define XWA_RUNTIME_HIGH_RATE_MOTION_H

#include "xwa/flight/object/object.h"
#include "xwa_runtime/runtime/state_cursor.h"

#ifdef __cplusplus
extern "C" {
#endif

struct XwaObjectSlotList; /* object_list.h */

/* Movements that the original advances by a fixed amount on each flight step
   of 8 ticks: the turret view, the head look and the map camera. In high-rate
   mode a step is shorter, so these functions scale the amount to the elapsed
   ticks. The turret and the map camera also carry the rest of the division
   over to the next step. In compatibility timing, the amounts are the
   original ones. */

/* Drops the values carried over, and those of the AI (ai_turns.h, ai_lead.h). */
void XwaHighRateMotion_Reset(void);

/* Saves and restores these values, for a multiplayer flight
   (flight_checkpoint.h). */
size_t XwaHighRateMotion_StateMaximum(void);
void XwaHighRateMotion_PutState(XwaStateCursor* cursor, const struct XwaObjectSlotList* objects);
void XwaHighRateMotion_RestoreState(XwaStateCursor* cursor);
/* The part of `value`, the amount for one step of 8 ticks, for this step. */
int XwaHighRateMotion_ScaleAdvanceValue(int value);
/* The same for the distance step of the map camera of a player. `direction`
   is 1 when the step grows and -1 when it shrinks: a change of direction
   drops the rest of the last step. */
int XwaHighRateMotion_ScaleMapCameraStep(int value, unsigned int playerIdx, int direction);
void XwaHighRateMotion_ResetMapCameraStep(unsigned int playerIdx);
/* Moves the aim of a turret of the player's craft by the player's input. */
void XwaHighRateMotion_UpdateTurretAim(unsigned int playerIdx, int seatIdx, CraftData* craft);
/* Drops the values carried over for the turret's axes that are past their
   limits. Call it before the angles are set back to the limits. */
void XwaHighRateMotion_LimitTurretAim(unsigned int playerIdx, int seatIdx, const CraftData* craft, int limitA,
									  int limitB);

#ifdef __cplusplus
}
#endif

#endif
