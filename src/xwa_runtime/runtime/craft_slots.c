#include "xwa_runtime/runtime/craft_slots.h"

#include "xwa/flight/object/object.h"
#include "xwa/render/renderer.h"

#include <string.h>

enum { CRAFT_SLOTS_REGION_MAX = 8 };

/* For each region, the slot after the last one that was used in this mission.
   It never goes down: the movement step still advances the clock
   (simStateTimestamp) of a slot whose object is gone. */
static uint32_t s_ends[CRAFT_SLOTS_REGION_MAX];
/* The region whose step is running and its first slot, or -1. */
static int s_stepRegion = -1;
static uint32_t s_stepRegionStart;

void XwaCraftSlots_Reset(void) {
	memset(s_ends, 0, sizeof s_ends);
	s_stepRegion = -1;
}

void XwaCraftSlots_BeginRegionStep(void) {
	uint32_t used;
	uint32_t end;

	if (regionIdx < 0 || regionIdx >= CRAFT_SLOTS_REGION_MAX) {
		s_stepRegion = -1;
		return;
	}
	used =
		s_ends[regionIdx] > g_activeRegionObjectSlotStart ? s_ends[regionIdx] : g_activeRegionObjectSlotStart;
	end = g_activeRegionCraftObjectSlotEnd;
	while (end > used && g_objectTable[end - 1].objectType == OBJ_None) {
		--end;
	}
	s_ends[regionIdx] = end;
	s_stepRegion = regionIdx;
	s_stepRegionStart = g_activeRegionObjectSlotStart;
}

void XwaCraftSlots_EndStep(void) { s_stepRegion = -1; }

void XwaCraftSlots_Use(uint32_t slot) {
	if (regionIdx >= 0 && regionIdx < CRAFT_SLOTS_REGION_MAX && slot >= g_activeRegionObjectSlotStart &&
		slot < g_activeRegionCraftObjectSlotEnd && slot >= s_ends[regionIdx]) {
		s_ends[regionIdx] = slot + 1;
	}
}

uint32_t XwaCraftSlots_RegionEnd(uint32_t start, uint32_t end) {
	return s_stepRegion >= 0 && start == s_stepRegionStart ? s_ends[s_stepRegion] : end;
}

uint32_t XwaCraftSlots_End(void) {
	return XwaCraftSlots_RegionEnd(g_activeRegionObjectSlotStart, g_activeRegionCraftObjectSlotEnd);
}
