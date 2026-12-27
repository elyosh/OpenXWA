#include "xwa/assets/model_def.h"

#include "aeron/log.h"
#include "xwa/assets/file_io.h"
#include "xwa/assets/model_bounds.h"
#include "xwa/assets/model_mesh.h"
#include "xwa/assets/object_type_info.h"
#include "xwa/flight/object/laser.h"
#include "xwa/frontend/frontend_display.h"
#ifdef XWA_MODERN
#include "xwa_runtime/models/tech_ratings.h"
#endif

#include "xwa/assets/model_def_static_data.inc"

// GLOBAL: XWA 0x9E9080
MemoryHandle g_modelFloatHardpointDataHandles[XWA_LOADED_MODEL_COUNT];
// GLOBAL: XWA 0x7FFB80
OptEngineGlow* g_cockpitEngineGlows[XWA_CRAFT_ENGINE_EMITTER_COUNT];
// GLOBAL: XWA 0x7FFBC0
uint8_t g_cockpitEngineGlowMeshIdx[XWA_CRAFT_ENGINE_EMITTER_COUNT];
// GLOBAL: XWA 0x7FFBD0
uint8_t g_cockpitEngineGlowCount;
// GLOBAL: XWA 0x7FFBD1
CockpitSparkHardpoint g_cockpitSparkHardpoints[16];
// GLOBAL: XWA 0x7FFD61
uint8_t g_cockpitSparkHardpointCount;
// GLOBAL: XWA 0x910960
OptEngineGlow* g_exteriorEngineGlows[XWA_CRAFT_ENGINE_EMITTER_COUNT];
// GLOBAL: XWA 0x9109A0
uint8_t g_exteriorEngineGlowMeshIdx[XWA_CRAFT_ENGINE_EMITTER_COUNT];
// GLOBAL: XWA 0x9109B0
uint8_t g_exteriorEngineGlowCount;
// GLOBAL: XWA 0x8D5760
OptEngineGlow* g_spaceBombEngineGlows[XWA_CRAFT_ENGINE_EMITTER_COUNT];
// GLOBAL: XWA 0x8D57A0
uint8_t g_spaceBombEngineGlowMeshIdx[XWA_CRAFT_ENGINE_EMITTER_COUNT];
// GLOBAL: XWA 0x8D57B0
uint8_t g_spaceBombEngineGlowCount;
// GLOBAL: XWA 0x8D5941
uint8_t g_unusedSpaceBombEngineGlowInitByte;

// FUNCTION: XWA 0x4DD160
int ComputeCraftCombatRating(ObjectTypeId objectType) {
	uint16_t modelIndex;
	ModelDef* modelDef;
	ModelGenusId genusId;
	int shieldScore;
	int durabilityScore;
	int maneuverScore;
	int speedScore;
	int weaponScore;
	int rating;
	int group;
	int slotCount;
#ifdef XWA_MODERN
	ModelDef profiledRecord;
#endif

	if ((uint16_t)objectType < OBJ_Count) {
		modelIndex = (uint16_t)g_objectTypes[(uint16_t)objectType].modelDefIndex;
	} else {
		modelIndex = 0xffff;
	}
	if (modelIndex == 0xffff) {
		return 5;
	}

#ifdef XWA_MODERN
	/* Use the values of the model's default stats profile, both for the ratings
	   and for the points that the craft is worth. */
	profiledRecord = g_modelDefs[modelIndex];
	XwaTechRatings_ProfileRecord((unsigned int)objectType, &profiledRecord);
	/* A mod can give a laser group without a weapon type. */
	for (group = 0; group < 3; ++group) {
		if (profiledRecord.laserGroupWeaponType[group] < OBJ_LaserRebel ||
			profiledRecord.laserGroupWeaponType[group] >= OBJ_LaserRebel + XWA_PROJECTILE_TYPE_COUNT) {
			profiledRecord.laserGroupSlotCount[group] = 0;
		}
	}
	modelDef = &profiledRecord;
#else
	modelDef = &g_modelDefs[modelIndex];
#endif
	if (modelDef->hasShields) {
		shieldScore = modelDef->shieldStrength / 100;
	} else {
		shieldScore = 10;
	}

	durabilityScore = (int)(modelDef->hullStrength / 100 + shieldScore) / 2;
	genusId = g_objectTypes[objectType].genusId;
	if (genusId == GENUS_Starship || genusId == GENUS_Platform) {
		durabilityScore *= 16;
	} else if (genusId == GENUS_Freighter || genusId == GENUS_Container) {
		durabilityScore *= 4;
	}

	maneuverScore = (((uint16_t)modelDef->pitchRate >> 8) + ((uint16_t)modelDef->yawRate >> 8) +
					 ((uint16_t)modelDef->rollRate >> 8)) /
					3;
	speedScore = modelDef->maxSpeed >> 1;

	weaponScore = 0;
	if (g_objectTypes[objectType].flags & 0x800) {
		for (group = 0; group < 3; ++group) {
			slotCount = modelDef->laserGroupSlotCount[group];
			if (slotCount) {
				weaponScore +=
					g_projectileDamageByType[modelDef->laserGroupWeaponType[group] - OBJ_LaserRebel] *
					(modelDef->laserGroupFireRange[group] / 0x10000) * slotCount / 10;
			}
		}
	} else {
		for (group = 0; group < 3; ++group) {
			slotCount = modelDef->laserGroupSlotCount[group];
			if (slotCount) {
				int fireRange;
				int score;

				fireRange = modelDef->laserGroupFireRange[group];
				if (!fireRange) {
					fireRange = 0x10000;
				}
				score = g_projectileDamageByType[modelDef->laserGroupWeaponType[group] - OBJ_LaserRebel] *
						slotCount * (fireRange / 0x10000) / 10;
				if (modelDef->laserGroupWeaponKind[group] == 4) {
					score *= 2;
				}
				weaponScore += score;
			}
		}
	}

	rating = (int)((double)(durabilityScore + maneuverScore + speedScore + weaponScore) * 0.25 * 0.727);
	if (genusId == GENUS_Starship || genusId == GENUS_Platform) {
		rating = 50 * ((rating + 25) / 50);
		if (!rating) {
			return 50;
		}
		return rating;
	}

	rating = 5 * ((rating + 2) / 5);
	if (!rating) {
		return 5;
	}
	return rating;
}
