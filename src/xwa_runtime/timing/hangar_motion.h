#ifndef XWA_RUNTIME_HANGAR_MOTION_H
#define XWA_RUNTIME_HANGAR_MOTION_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The motion of the crane and the droids of the hangar and of the family
   transport in high-rate mode.

   The original turns their parts by 2 on each hangar step, and keeps the
   direction of some parts in the low bit of meshRotation. In high-rate mode a
   step can be shorter, so these functions turn the parts by the elapsed ticks,
   keep the directions apart, and make the random draws every 2 ticks (the
   cadence). When the timing goes back to the original's, the
   PrepareOriginal functions put the direction back in the low bit. */

/* Starts the cadence again, and reads the directions of the crane and the
   droids from their mesh rotations. */
void XwaHangarMotion_Reset(void);
/* The same, but does nothing without the hangar scene. Film recording and
   playback call it at the film's first step. */
void XwaHangarMotion_RestartCadence(void);
/* Call it at the start of each hangar step. */
void XwaHangarMotion_BeginCadence(int dtTicks);
/* Whether this step makes the random draws and the moves by 1. Always 1 in
   compatibility timing. */
int XwaHangarMotion_IsCadenceDue(void);

int XwaHangarMotion_HasCraneArm(void);
void XwaHangarMotion_UpdateCrane(int dtTicks, uint16_t stopThreshold);
void XwaHangarMotion_PrepareOriginalCrane(void);

void XwaHangarMotion_UpdateHangarDroid(int sceneIdx, int objectIdx, int dtTicks);
void XwaHangarMotion_PrepareOriginalHangarDroid(int objectIdx);
void XwaHangarMotion_UpdateFamilyDroid(int sceneIdx, int objectIdx, int dtTicks);
void XwaHangarMotion_PrepareOriginalFamilyDroid(int sceneIdx, int objectIdx);
/* The motion of the hangar_droid parts, for hangar_droid_parts_from_model. */
void XwaHangarMotion_UpdateDroidParts(int sceneIdx, int objectIdx, int dtTicks);

#ifdef __cplusplus
}
#endif

#endif
