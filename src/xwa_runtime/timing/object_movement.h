#ifndef XWA_RUNTIME_OBJECT_MOVEMENT_H
#define XWA_RUNTIME_OBJECT_MOVEMENT_H

#include "xwa/flight/object/object.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Movement of objects with the short steps of the modern flight timing. The
   original drops the remainder of every division, which is too much when the
   steps are short. */

/* Forward distance that an object with this speed covers in the current step. */
int XwaObjectMovement_ForwardDistance(uint16_t speed);
/* Adds the forward move of the current step to trig2_xmovedist, trig2_ymovedist
   and trig2_zmovedist, and keeps the fraction for the next step. */
void XwaObjectMovement_AddForwardMove(MobileObject* mobj, uint16_t distance);
/* Clears the kept fraction. Called for every new object. */
void XwaObjectMovement_ResetFraction(MobileObject* mobj);

#ifdef __cplusplus
}
#endif

#endif
