#include "xwa_runtime/runtime/proximity_targets.h"

#include "xwa/flight/object/object.h"
#include "xwa_runtime/net/coop_missions.h"

#include <stddef.h>

/* Object slots never go past XWA_MAX_OBJECTS: other tables indexed by slot have
   that size. */
static uint16_t s_targets[XWA_MAX_OBJECTS];
static uint32_t s_targetCount;
static uint32_t s_base;
static uint32_t s_end;
static int s_valid;

void XwaProximityTargets_Reset(void) { s_valid = 0; }

const uint16_t* XwaProximityTargets_Find(uint32_t base, uint32_t end, uint8_t targetFgIdx, int craftOnly,
										 uint32_t* count) {
	if (!s_valid || base != s_base || end != s_end) {
		uint32_t slot;

		s_targetCount = 0;
		for (slot = base; slot < end && s_targetCount < XWA_MAX_OBJECTS; ++slot) {
			const ObjectRecord* object = &g_objectTable[slot];

			if (object->objectType != 0 && XwaCoop_SourceFlightGroup(object->flightGroupIdx) == targetFgIdx &&
				(!craftOnly || (object->mobj != NULL && object->mobj->pCraft != NULL))) {
				s_targets[s_targetCount++] = (uint16_t)slot;
			}
		}
		s_base = base;
		s_end = end;
		s_valid = 1;
	}
	*count = s_targetCount;
	return s_targets;
}
