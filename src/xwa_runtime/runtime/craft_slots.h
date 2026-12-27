#ifndef XWA_RUNTIME_CRAFT_SLOTS_H
#define XWA_RUNTIME_CRAFT_SLOTS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The last used craft slot of each region.
 *
 * The original has 96 craft slots per region. A mod can raise this to
 * thousands, and most of them then stay empty. The loops over all craft that
 * run on every simulation step would spend most of their time on empty slots,
 * so they stop after the last used slot instead of at
 * g_activeRegionCraftObjectSlotEnd. The result is the same, because these
 * loops do nothing for an empty slot.
 *
 * Code that looks for a free slot must keep using the full range. */

/* Forgets all used slots. Called when the object table of a mission is freed. */
void XwaCraftSlots_Reset(void);
/* Finds the last used slot of the active region. Called when the simulation
   step of a region starts. */
void XwaCraftSlots_BeginRegionStep(void);
/* Called after the step of the last region. Until the next step, the
   functions below return the full range. */
void XwaCraftSlots_EndStep(void);
/* Called for every slot that gets a new object. */
void XwaCraftSlots_Use(uint32_t slot);
/* The end of a loop over the craft slots of the active region. It can grow
   during the loop, when the loop creates an object. */
uint32_t XwaCraftSlots_End(void);
/* The same for the region whose craft slots go from `start` to `end`. Returns
   `end` when the current step is for another region. */
uint32_t XwaCraftSlots_RegionEnd(uint32_t start, uint32_t end);

#ifdef __cplusplus
}
#endif

#endif
