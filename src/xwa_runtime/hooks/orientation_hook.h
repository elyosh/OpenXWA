#ifndef XWA_RUNTIME_ORIENTATION_HOOK_H
#define XWA_RUNTIME_ORIENTATION_HOOK_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Turns a craft around its own pitch and yaw axes, as the community gimbal lock fix does, so it doesn't
   lock up when it points straight up or down. */
void XwaOrientation_TurnObject(uint16_t objectIdx, int pitchDeltaQ16, int negYawDeltaQ16);

#ifdef __cplusplus
}
#endif

#endif
