#ifndef XWA_ASSETS_MODEL_DEF_H
#define XWA_ASSETS_MODEL_DEF_H

#include "xwa/assets/model_mesh.h"
#include "xwa/assets/opt_model.h"
#include "xwa/flight/object/object.h"
#include "xwa/math/vec3i.h"
#include "xwa/util/memory.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { XWA_MODEL_DEF_COUNT = 265 };

typedef struct ModelWeaponHardpoint {
	ModelHardpointCoord x;
	ModelHardpointCoord z;
	ModelHardpointCoord y;
	uint8_t alternateMeshHardpointIdx;
	uint8_t meshIdx;
} ModelWeaponHardpoint;

#pragma pack(push, 1)
typedef struct CockpitSparkHardpoint {
	float localX;
	float localZ;
	float localY;
	uint8_t gap0C[12];
	uint8_t hardpointIndex;
} CockpitSparkHardpoint;
typedef char cockpit_spark_hardpoint_size[(sizeof(CockpitSparkHardpoint) == 0x19) ? 1 : -1];

typedef struct ModelFloatHardpoint {
	int x;
	int z;
	int negY;
	uint8_t componentIndex;
} ModelFloatHardpoint;
#pragma pack(pop)

typedef struct ModelDef {
	char* shortName; /* the species short name, or the default model name */
	char* longName;  /* the species long name, without its gender */
	uint16_t craftPointValue;
	uint16_t ratingWeight;
	uint8_t hasHyperdrive;
	uint8_t laserConvergeMode;
	uint8_t hasShields;
	int shieldStrength;
	uint8_t field_13;
	uint8_t gap_14;
	int hullStrength;
	int systemDamageHullThreshold;
	uint16_t systemStrength;
	uint8_t componentMaxHp;
	uint16_t maxSpeed;
	uint16_t accelRate;
	uint16_t decelRate;
	int16_t yawRate;
	uint16_t autoBankFactor;
	int16_t rollRate;
	int16_t pitchRate;
	uint16_t maxTumbleAngle;
	uint16_t maxPushRate;
	char name[256];
	uint16_t laserGroupWeaponType[3];
	uint8_t laserGroupFirstSlot[3];
	uint8_t laserGroupLastSlot[3];
	uint8_t laserGroupSlotCount[3];
	/* The weaponType that the group's slots get (WarheadInventoryEntry): 1 laser
	   cannon, 2 ion cannon, 4 turret, 5 turret with twice the firing range. */
	uint8_t laserGroupWeaponKind[3];
	int laserGroupFireRange[3];
	uint16_t laserGroupFireCooldownTicks[3];
	uint16_t warheadLauncherType[2];
	uint8_t warheadLauncherFirstSlot[2];
	uint8_t warheadLauncherLastSlot[2];
	uint8_t warheadLauncherSlotCount[2];
	uint8_t warheadLauncherCapacity[2]; /* the ammunition, scaled by g_warheadAmmoCounts */
	ModelWeaponHardpoint weaponHardpoints[XWA_CRAFT_WEAPON_SLOT_COUNT];
	OptEngineGlow* engineGlows[XWA_CRAFT_ENGINE_EMITTER_COUNT];
	uint8_t engineGlowMeshIdx[XWA_CRAFT_ENGINE_EMITTER_COUNT];
	uint8_t engineGlowCount;
	uint8_t countermeasureCount;
	int gunsightOffsetY;
	/* Pilot eye in the craft model's frame (+0x238). FlightView_ComputeSeatEyeOffset
	   places it at (X, -Y, Z); a Cockpit hardpoint (type 31) on the craft
	   model sets Y and Z (FeDiskIo_BuildModelDef). */
	int16_t cockpitEyeY;
	int16_t cockpitEyeZ;
	int16_t cockpitEyeX;
	int16_t turretSeatPosY[2];
	int16_t turretSeatPosZ[2];
	int16_t turretSeatPosX[2];
	int16_t turretMountAngleB[2];
	int16_t turretMountAngleA[2];
	uint16_t turretObjectType[2]; /* the object type of each turret seat's model */
	int16_t turretAimLimitA[2];
	int16_t turretAimLimitB[2];
	int meshAttachData[11];
	uint16_t boundSizeShift;
	uint16_t boundSizeX;
	uint16_t boundSizeZ;
	uint16_t boundSizeY;
	uint16_t dockPointCount;
	Vec3i dockPoints[9];
	int childMountPoints[6];
	uint8_t floatHardpointCount;
	uint8_t auxHardpointCount;
	Vec3i auxHardpoints[8];
	uint8_t jammingPointCount;
	Vec3i jammingPoints[8];
} ModelDef;

extern ModelDef g_modelDefs[XWA_MODEL_DEF_COUNT];
extern MemoryHandle g_modelFloatHardpointDataHandles[XWA_LOADED_MODEL_COUNT];
extern OptEngineGlow* g_cockpitEngineGlows[XWA_CRAFT_ENGINE_EMITTER_COUNT];
extern uint8_t g_cockpitEngineGlowMeshIdx[XWA_CRAFT_ENGINE_EMITTER_COUNT];
extern uint8_t g_cockpitEngineGlowCount;
extern CockpitSparkHardpoint g_cockpitSparkHardpoints[16];
extern uint8_t g_cockpitSparkHardpointCount;
extern OptEngineGlow* g_exteriorEngineGlows[XWA_CRAFT_ENGINE_EMITTER_COUNT];
extern uint8_t g_exteriorEngineGlowMeshIdx[XWA_CRAFT_ENGINE_EMITTER_COUNT];
extern uint8_t g_exteriorEngineGlowCount;
extern OptEngineGlow* g_spaceBombEngineGlows[XWA_CRAFT_ENGINE_EMITTER_COUNT];
extern uint8_t g_spaceBombEngineGlowMeshIdx[XWA_CRAFT_ENGINE_EMITTER_COUNT];
extern uint8_t g_spaceBombEngineGlowCount;
extern uint8_t g_unusedSpaceBombEngineGlowInitByte;

int ModelDef_IsFloatingHardpointModel(uint16_t loadedModelSlot);
int ComputeCraftCombatRating(ObjectTypeId objectType);

#ifdef __cplusplus
}
#endif

#endif
