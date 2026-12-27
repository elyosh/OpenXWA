#ifndef XWA_RUNTIME_ORIENTATION_HOOK_H
#define XWA_RUNTIME_ORIENTATION_HOOK_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct XwaOrientationAngles {
	uint16_t yaw;
	uint16_t pitch;
	uint16_t roll;
} XwaOrientationAngles;

/* Turns a craft around its own pitch and yaw axes, as the community gimbal lock fix does, so it doesn't
   lock up when it points straight up or down. */
void XwaOrientation_TurnObject(uint16_t objectIdx, int pitchDeltaQ16, int negYawDeltaQ16);

/* The same rotation with integers only, for flights with several players: all computers must get the
   same result. */
XwaOrientationAngles XwaOrientation_ApplyPitchYawFixed(XwaOrientationAngles current, int pitchDeltaQ16,
													   int negYawDeltaQ16);

#ifdef __cplusplus
}
#endif

#endif
