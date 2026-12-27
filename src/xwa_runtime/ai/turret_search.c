#include "xwa_runtime/ai/turret_search.h"

#include "xwa/assets/object_type_info.h"
#include "xwa/flight/ai/pai.h"
#include "xwa/flight/ai/pai_plan.h"
#include "xwa/flight/ai/paifight.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/object/collision.h"
#include "xwa/flight/object/collision_opt.h"
#include "xwa/flight/object/object.h"
#include "xwa_runtime/collision/turret_lof.h"
#include "xwa_runtime/models/turret_ignore.h"

#include <stdlib.h>
#include <string.h>

/* The weapon hardpoint that a turret's sweeps start from, for
   XwaTurretLof_Check. The gunner orders note it when they set the
   sweep's start at a hardpoint. A sweep uses it only when it has the start
   noted, for the same craft. */
static struct {
	uint16_t objIdx;
	uint8_t noted;
	int hardpoint[3]; /* in the model's frame */
	int start[3];     /* the sweep's start in the world */
} s_sweepOrigin;

void XwaTurretSearch_NoteSweepOrigin(const ModelWeaponHardpoint* hardpoint) {
	/* The ISD2's hardpoints are at twice their distance. */
	const int scale = g_objectTable[g_paiContext.aiObjIdx].objectType == OBJ_ImperialStarDestroyer2 ? 2 : 1;

	s_sweepOrigin.objIdx = (uint16_t)g_paiContext.aiObjIdx;
	s_sweepOrigin.noted = 1;
	/* pai_calcrotatedpoint takes x to the side, z up and y forward, and the
	   model's frame has forward along -y. */
	s_sweepOrigin.hardpoint[0] = scale * hardpoint->x;
	s_sweepOrigin.hardpoint[1] = -scale * hardpoint->y;
	s_sweepOrigin.hardpoint[2] = scale * hardpoint->z;
	s_sweepOrigin.start[0] = g_collisionSegmentStartWorldX;
	s_sweepOrigin.start[1] = g_collisionSegmentStartWorldY;
	s_sweepOrigin.start[2] = g_collisionSegmentStartWorldZ;
}

/* The sweep of a turret's line of fire against the craft's own hull:
   collide_CheckSweptModelCollision(aiObjIdx, aiObjIdx), from a map when the
   start is a noted hardpoint. */
int XwaTurretSearch_CheckSweep(void) {
	if (s_sweepOrigin.noted && s_sweepOrigin.objIdx == (uint16_t)g_paiContext.aiObjIdx &&
		s_sweepOrigin.start[0] == g_collisionSegmentStartWorldX &&
		s_sweepOrigin.start[1] == g_collisionSegmentStartWorldY &&
		s_sweepOrigin.start[2] == g_collisionSegmentStartWorldZ) {
		return XwaTurretLof_Check((uint16_t)g_paiContext.aiObjIdx, s_sweepOrigin.hardpoint);
	}
	return collide_CheckSweptModelCollision((uint16_t)g_paiContext.aiObjIdx, (uint16_t)g_paiContext.aiObjIdx);
}

/* Turret target searches, nearest first.

   A turret's target search scans the candidates in slot order. It sweeps the
   line of fire to each candidate that is nearer than the best one so far, and
   keeps the candidate when the sweep is clear. So it ends with the nearest
   candidate whose line of fire is clear, and among candidates at the same
   range, with the first one in the scan. A sweep against a large model costs
   a lot, and the scan runs about ten of them for each turret, most of them
   for candidates that end up beaten by a nearer one.

   The modern searches score the candidates in one scan, with the same calls
   in the same order, then sweep them from the nearest, in scan order among
   equal ranges, and stop at the first clear one. That is the same target,
   with fewer sweeps. The sweeps leave their scratch globals (the probe, the
   hit offsets, the glow-mark scratch) from another sweep than the original
   scan's last one. */
typedef struct TurretSearchCandidate {
	uint32_t rangeScore;
	uint16_t objectIdx;
	uint8_t group;        /* the search can keep a best target for each group */
	uint8_t staticObject; /* found by the scan of the static objects */
	uint8_t swept;
	int worldX; /* the position of a static object, which the scan resolves */
	int worldY;
	int worldZ;
} TurretSearchCandidate;

static TurretSearchCandidate* s_candidates;
static size_t s_candidateCapacity;

/* The number of slots that a scan from `start` to `end` visits. */
static size_t TurretSearch_SlotSpan(uint32_t start, uint32_t end) {
	return end > start ? (size_t)(end - start) : 0;
}

/* Makes room for `count` candidates. Returns 0 when out of memory: the
   search then runs its original scan. */
static int TurretSearch_Reserve(size_t count) {
	if (count > s_candidateCapacity) {
		TurretSearchCandidate* candidates = realloc(s_candidates, count * sizeof *candidates);

		if (candidates == NULL) {
			return 0;
		}
		s_candidates = candidates;
		s_candidateCapacity = count;
	}
	return 1;
}

/* Sweeps the candidates of `group` from the nearest, the first scanned
   first among equal ranges, until one has a clear line of fire. Returns that
   candidate, or NULL. */
static const TurretSearchCandidate*
TurretSearch_FirstClear(size_t count, uint8_t group,
						int (*hasClearShot)(const TurretSearchCandidate* candidate)) {
	for (;;) {
		TurretSearchCandidate* nearest = NULL;
		size_t i;

		for (i = 0; i < count; ++i) {
			TurretSearchCandidate* candidate = &s_candidates[i];

			if (candidate->group == group && !candidate->swept &&
				(nearest == NULL || candidate->rangeScore < nearest->rangeScore)) {
				nearest = candidate;
			}
		}
		if (nearest == NULL) {
			return NULL;
		}
		nearest->swept = 1;
		if (hasClearShot(nearest)) {
			return nearest;
		}
	}
}

static void TurretSearch_Add(size_t* count, uint16_t objectIdx, uint32_t rangeScore, uint8_t group) {
	TurretSearchCandidate* candidate = &s_candidates[(*count)++];

	candidate->rangeScore = rangeScore;
	candidate->objectIdx = objectIdx;
	candidate->group = group;
	candidate->staticObject = 0;
	candidate->swept = 0;
	candidate->worldX = 0;
	candidate->worldY = 0;
	candidate->worldZ = 0;
}

/* The sweeps of paifight_FindNearestGunnerTargetInCandidateSet's two scans. */
static int TurretSearch_GunnerHasClearShot(const TurretSearchCandidate* candidate) {
	int hasClearSweep;

	if (!candidate->staticObject) {
		Mission_ResolveObjectOrMissionPointWorldLoc(candidate->objectIdx, 0, 0, 0);
		g_collisionProbeWorldX = worldlocx;
		g_collisionProbeWorldY = worldlocy;
		g_collisionProbeWorldZ = worldlocz;
		g_collisionStagedModelProbe = 1;
		hasClearSweep = XwaTurretSearch_CheckSweep() == 0;
		g_collisionStagedModelProbe = 0;
	} else {
		g_collisionProbeWorldX = candidate->worldX;
		g_collisionProbeWorldY = candidate->worldY;
		g_collisionProbeWorldZ = candidate->worldZ;
		hasClearSweep = XwaTurretSearch_CheckSweep() == 0;
	}
	return hasClearSweep;
}

/* The scans of paifight_FindNearestGunnerTargetInCandidateSet, nearest
   first. Sets `bestObjIdx` and `bestRangeScore` as the scans would, and
   returns 1. Returns 0 when the original scans must run: a turret that fires
   from float hardpoints runs no sweeps. */
int XwaTurretSearch_FindGunnerTarget(uint16_t target1Type, uint16_t target1, int16_t target1OrTarget2,
									 uint16_t target2Type, uint16_t target2, int candidateSetIdx,
									 uint16_t* bestObjIdx, uint32_t* bestRangeScore) {
	const TurretSearchCandidate* clear;
	size_t count;
	uint16_t objectIdx;

	if (g_paiContext.aiSelfModelFiresFromFloatHardpoints ||
		!TurretSearch_Reserve(
			TurretSearch_SlotSpan(g_activeRegionObjectSlotStart, g_activeRegionCraftObjectSlotEnd) +
			TurretSearch_SlotSpan(g_objScanStart, g_regionStaticObjectSlotEnd))) {
		return 0;
	}

	count = 0;
	objectIdx = (uint16_t)g_activeRegionObjectSlotStart;
	while ((uint32_t)objectIdx < g_activeRegionCraftObjectSlotEnd) {
		if (g_paifightGunnerTargetCandidateSet[2u * objectIdx + (uint32_t)candidateSetIdx] != 0) {
			uint32_t rangeScore;

			if (XwaTurretIgnore_Skips(objectIdx)) {
				++objectIdx;
				continue;
			}
			rangeScore =
				(uint32_t)collide_roughdistance3d(g_objectTable[objectIdx].world_x - g_paifightSearchOriginX,
												  g_objectTable[objectIdx].world_y - g_paifightSearchOriginY,
												  g_objectTable[objectIdx].world_z - g_paifightSearchOriginZ);
			g_targetRangeScore = (int)rangeScore;

			if ((g_paiContext.aiTargetSearchFlags != 0x50u ||
				 (g_objectTable[objectIdx].genusId != GENUS_Fighter &&
				  g_objectTable[objectIdx].genusId != GENUS_Transport) ||
				 rangeScore >= 0x10000u) &&
				rangeScore < *bestRangeScore) {
				TurretSearch_Add(&count, objectIdx, rangeScore, 0);
			}
		}

		++objectIdx;
	}

	objectIdx = (uint16_t)g_objScanStart;
	while ((uint32_t)objectIdx < g_regionStaticObjectSlotEnd) {
		if (g_objectTable[objectIdx].objectType != OBJ_None &&
			(g_objectTypes[(uint16_t)g_objectTable[objectIdx].objectType].flags & 2u) != 0) {
			int matchesTarget1;
			int matchesTarget2;

			if (XwaTurretIgnore_Skips(objectIdx)) {
				++objectIdx;
				continue;
			}
			matchesTarget1 = Mission_ObjectMatchesTriggerVariable(objectIdx, target1Type, target1);
			matchesTarget2 = Mission_ObjectMatchesTriggerVariable(objectIdx, target2Type, target2);
			if (target1OrTarget2 == 1) {
				matchesTarget1 |= matchesTarget2;
			} else {
				matchesTarget1 &= matchesTarget2;
			}

			if ((uint16_t)matchesTarget1 && pai_IsObjectTargetable(objectIdx)) {
				uint32_t rangeScore;

				Mission_ResolveObjectOrMissionPointWorldLoc(objectIdx, 0, 0, 0);
				rangeScore = (uint32_t)collide_roughdistance3d(worldlocx - g_paifightSearchOriginX,
															   worldlocy - g_paifightSearchOriginY,
															   worldlocz - g_paifightSearchOriginZ);
				g_targetRangeScore = (int)rangeScore;
				if (rangeScore < *bestRangeScore) {
					TurretSearchCandidate* candidate = &s_candidates[count];

					TurretSearch_Add(&count, objectIdx, rangeScore, 0);
					candidate->staticObject = 1;
					candidate->worldX = worldlocx;
					candidate->worldY = worldlocy;
					candidate->worldZ = worldlocz;
				}
			}
		}

		++objectIdx;
	}

	clear = TurretSearch_FirstClear(count, 0, TurretSearch_GunnerHasClearShot);
	if (clear != NULL) {
		*bestRangeScore = clear->rangeScore;
		*bestObjIdx = clear->objectIdx;
	}
	return 1;
}

enum {
	TURRET_SEARCH_LARGE, /* starships, platforms and freighters */
	TURRET_SEARCH_OTHER,
};

/* The line of fire check of paifight_gunnerselfdefenseorder. Only for turrets
   that fire from model hardpoints. */
static int TurretSearch_SelfDefenseHasClearShot(const TurretSearchCandidate* candidate) {
	int collisionBlocked;

	Mission_ResolveObjectOrMissionPointWorldLoc(candidate->objectIdx, 0, 0, 0);
	g_collisionProbeWorldX = worldlocx;
	g_collisionProbeWorldY = worldlocy;
	g_collisionProbeWorldZ = worldlocz;
	g_collisionStagedModelProbe = 1;
	collisionBlocked = XwaTurretSearch_CheckSweep();
	g_collisionStagedModelProbe = 0;
	return !collisionBlocked;
}

/* The check of paifight_gunnerselfdefenseorder for a craft that attacks the
   turret's craft: by its AI order, or with one of its own turrets. */
static int TurretSearch_IsCraftAttackingSelf(CraftData* craft) {
	const AiController* ai = pai_GetEffectiveAIController(craft);

	if (ai->targetObjIdx == g_paiContext.aiObjIdx && (ai->maneuverMode == 12 || ai->maneuverMode == 23) &&
		strcmp(g_planTable[ai->currentPlanId].name, "inspectldr1pln") != 0) {
		return 1;
	}
	for (int laserSlot = 0; laserSlot < craft->laserSlotCount; ++laserSlot) {
		const WarheadInventoryEntry* weapon = &craft->warheadData[laserSlot];

		if ((uint16_t)weapon->turretTargetObjIdx == g_paiContext.aiObjIdx && weapon->weaponType >= 4u) {
			return 1;
		}
	}
	return 0;
}

/* The scan of the craft that attack the turret's craft, in
   paifight_gunnerselfdefenseorder, nearest first. Sets the best targets and
   ranges as the scan would, and returns 1. Returns 0 when the original scan
   must run: a turret that fires from float hardpoints runs no sweeps. */
int XwaTurretSearch_FindSelfDefenseTargets(unsigned char weaponType, uint16_t* bestLargeObjIdx,
										   uint32_t* bestLargeRange, uint16_t* bestOtherObjIdx,
										   uint32_t* bestOtherRange) {
	const TurretSearchCandidate* clear;
	uint16_t candidateObjIdx;
	size_t count;

	if (g_paiContext.aiSelfModelFiresFromFloatHardpoints ||
		!TurretSearch_Reserve(
			TurretSearch_SlotSpan(g_activeRegionObjectSlotStart, g_activeRegionCraftObjectSlotEnd))) {
		return 0;
	}

	count = 0;
	for (candidateObjIdx = (uint16_t)g_activeRegionObjectSlotStart;
		 candidateObjIdx < (uint32_t)g_activeRegionCraftObjectSlotEnd; ++candidateObjIdx) {
		CraftData* candidateCraft;
		uint32_t rangeScore;
		ModelGenusId genusId;

		if (g_objectTable[candidateObjIdx].objectType == OBJ_None) {
			continue;
		}
		/* Must come before pai_GetEffectiveAIController, which can clear the
		   candidate's AI link. */
		if (XwaTurretIgnore_Skips(candidateObjIdx)) {
			continue;
		}

		candidateCraft = g_objectTable[candidateObjIdx].mobj->pCraft;
		if (!TurretSearch_IsCraftAttackingSelf(candidateCraft)) {
			continue;
		}
		if (!pai_IsObjectTargetable(candidateObjIdx)) {
			continue;
		}

		rangeScore = (uint32_t)collide_roughdistance3d(
			g_objectTable[candidateObjIdx].world_x - g_paifightSearchOriginX,
			g_objectTable[candidateObjIdx].world_y - g_paifightSearchOriginY,
			g_objectTable[candidateObjIdx].world_z - g_paifightSearchOriginZ);
		g_targetRangeScore = (int)rangeScore;
		if (weaponType == 5u &&
			(g_objectTable[candidateObjIdx].genusId == GENUS_Fighter ||
			 g_objectTable[candidateObjIdx].genusId == GENUS_Transport) &&
			rangeScore < 0x10000u) {
			continue;
		}

		genusId = g_objectTable[candidateObjIdx].genusId;
		if (genusId == GENUS_Starship || genusId == GENUS_Platform || genusId == GENUS_Freighter) {
			if (rangeScore < *bestLargeRange) {
				TurretSearch_Add(&count, candidateObjIdx, rangeScore, TURRET_SEARCH_LARGE);
			}
		} else if (rangeScore < *bestOtherRange) {
			TurretSearch_Add(&count, candidateObjIdx, rangeScore, TURRET_SEARCH_OTHER);
		}
	}

	clear = TurretSearch_FirstClear(count, TURRET_SEARCH_LARGE, TurretSearch_SelfDefenseHasClearShot);
	if (clear != NULL) {
		*bestLargeRange = clear->rangeScore;
		*bestLargeObjIdx = clear->objectIdx;
	}
	clear = TurretSearch_FirstClear(count, TURRET_SEARCH_OTHER, TurretSearch_SelfDefenseHasClearShot);
	if (clear != NULL) {
		*bestOtherRange = clear->rangeScore;
		*bestOtherObjIdx = clear->objectIdx;
	}
	return 1;
}
