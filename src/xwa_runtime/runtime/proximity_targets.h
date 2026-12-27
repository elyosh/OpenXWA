#ifndef XWA_RUNTIME_PROXIMITY_TARGETS_H
#define XWA_RUNTIME_PROXIMITY_TARGETS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The objects that a proximity trigger measures against: see the proximity
   branch of Mission_EvaluateCondition. The original scans every slot of the
   region for each matching object, and a battle can have hundreds of them.
   Instead, the port walks this list of the region's slots that pass the same
   tests, in slot order. Nothing in the loop changes what the tests read, so
   the range checks run in the same order and give the same result. */

/* Drops the list. Called for each trigger that is evaluated. */
void XwaProximityTargets_Reset(void);
/* The slots from `base` to `end` with an object of flight group `targetFgIdx`,
   and their number in `count`. With `craftOnly`, objects without craft data are
   left out. The list is kept while the next calls ask for the same slots. */
const uint16_t* XwaProximityTargets_Find(uint32_t base, uint32_t end, uint8_t targetFgIdx, int craftOnly,
										 uint32_t* count);

#ifdef __cplusplus
}
#endif

#endif
