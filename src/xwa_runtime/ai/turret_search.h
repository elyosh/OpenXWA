#ifndef XWA_RUNTIME_AI_TURRET_SEARCH_H
#define XWA_RUNTIME_AI_TURRET_SEARCH_H

/* Faster target searches for the AI turrets of paifight.c.
 *
 * The searches sweep the line of fire to their candidates from the nearest
 * one, and stop at the first clear line. They find the same targets as the
 * original scans, with fewer sweeps. The turret sweeps go through
 * XwaTurretSearch_CheckSweep, which uses the line-of-fire maps of
 * turret_lof.h when the sweep starts at a weapon hardpoint. */

#include "xwa/assets/model_def.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The scans of paifight_FindNearestGunnerTargetInCandidateSet, nearest
   first. Sets `bestObjIdx` and `bestRangeScore` as the scans would, and
   returns 1. Returns 0 when the original scans must run. */
int XwaTurretSearch_FindGunnerTarget(uint16_t target1Type, uint16_t target1, int16_t target1OrTarget2,
									 uint16_t target2Type, uint16_t target2, int candidateSetIdx,
									 uint16_t* bestObjIdx, uint32_t* bestRangeScore);

/* The scan of the craft that attack the turret's craft, in
   paifight_gunnerselfdefenseorder, nearest first. Sets the best targets and
   ranges as the scan would, and returns 1. Returns 0 when the original scan
   must run. */
int XwaTurretSearch_FindSelfDefenseTargets(unsigned char weaponType, uint16_t* bestLargeObjIdx,
										   uint32_t* bestLargeRange, uint16_t* bestOtherObjIdx,
										   uint32_t* bestOtherRange);

/* The gunner orders call it when they set the sweep's start at the weapon
   hardpoint `hardpoint` of the AI's craft. */
void XwaTurretSearch_NoteSweepOrigin(const ModelWeaponHardpoint* hardpoint);

/* The sweep of a turret's line of fire against the AI craft's own hull:
   collide_CheckSweptModelCollision(aiObjIdx, aiObjIdx), from a line-of-fire
   map when the sweep starts at the noted hardpoint. */
int XwaTurretSearch_CheckSweep(void);

#ifdef __cplusplus
}
#endif

#endif
