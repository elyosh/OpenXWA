#ifndef XWA_RUNTIME_THROTTLE_STEPS_H
#define XWA_RUNTIME_THROTTLE_STEPS_H

#include "xwa/flight/object/object.h"

#ifdef __cplusplus
extern "C" {
#endif

/* A throttle flick moves a third of the range, silently, or snaps to the
 * game's own presets, optionally showing their message. The input side picks
 * which key to send, so replays and multiplayer stay deterministic. */
void XwaThrottleSteps_MoveThird(unsigned int playerIdx, CraftData* craft, int up);
void XwaThrottleSteps_SnapPreset(unsigned int playerIdx, CraftData* craft, int up, int showMessage);

#ifdef __cplusplus
}
#endif

#endif
