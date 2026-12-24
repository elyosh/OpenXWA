#ifndef XWA_FLIGHT_FLIGHT_LIGHT_H
#define XWA_FLIGHT_FLIGHT_LIGHT_H

#include "xwa/flight/object/object.h"
#include "xwa/math/vec3i.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct DirectionalLightFadeFields {
	float baseIntensity;
	float baseField1C;
	float baseColorR;
	float baseColorB;
	float baseColorG;
	float targetIntensity;
	float targetField1C;
	float targetColorR;
	float targetColorB;
	float targetColorG;
} DirectionalLightFadeFields;

typedef struct DirectionalLight {
	int worldDirX_Q15;
	int worldDirY_Q15;
	int worldDirZ_Q15;
	float localDirX;
	float localDirY;
	float localDirZ;
	float intensity;
	float field_1C;
	float colorR;
	float colorB;
	float colorG;
	DirectionalLightFadeFields fade;
} DirectionalLight;

#pragma pack(push, 1)
typedef struct CockpitLight {
	uint16_t enabled;
	int startTime;
	float cycleTicks;
	float invCycleTicks;
	float fadeTicks;
	float field12;
	float colorR;
	float colorG;
	float colorB;
	float intensity;
	float cullRadius;
} CockpitLight;
#pragma pack(pop)

/* The cockpit lights, by slot in g_cockpitLights. Slots 0 to 2 are the HUD
 * warning lights, and slots 3 to 5 the hyperspace lights. */
typedef enum CockpitLightSlot {
	COCKPIT_LIGHT_HULL_CRITICAL = 0,
	COCKPIT_LIGHT_WARHEAD_LOCK = 1,
	COCKPIT_LIGHT_BEAM_WARNING = 2,
	COCKPIT_LIGHT_HYPERSPACE_JUMP = 3,
	COCKPIT_LIGHT_HYPERSPACE_TRANSFER = 4,
	COCKPIT_LIGHT_HYPERSPACE_ARRIVAL = 5,
	COCKPIT_LIGHT_COUNT = 6,
} CockpitLightSlot;

typedef struct PointLight {
	Vec3i fixed;
	float x;
	float y;
	float z;
	float intensity;
	int cullRadius;
	float field20;
	float colorR;
	float colorB;
	float colorG;
} PointLight;

enum {
	XWA_OBJECT_POINT_LIGHT_COUNT = 8,
	XWA_SCENE_POINT_LIGHT_COUNT = 128,
};

typedef char xwa_cockpit_light_size[(sizeof(CockpitLight) == 0x2a) ? 1 : -1];
typedef char xwa_point_light_size[(sizeof(PointLight) == 0x30) ? 1 : -1];

extern int g_dirLightCount;
extern DirectionalLight g_directionalLights[8];
#ifdef XWA_MODERN
/* For the modern snapshot: the index, in the current region's backdrops, of the
 * backdrop that each directional light comes from, or -1 when the light doesn't
 * come from a backdrop. Kept outside the recovered light layout. */
extern int16_t g_directionalLightBackdropIndices[8];
#endif
extern const float g_lightDirQ15ToFloatScale;
extern int g_objectPointLightCount;
extern PointLight g_objectPointLights[XWA_OBJECT_POINT_LIGHT_COUNT];
extern int g_scenePointLightCount;
extern PointLight g_scenePointLights[XWA_SCENE_POINT_LIGHT_COUNT];
extern int g_cockpitLightsActive;
extern CockpitLight g_cockpitLights[COCKPIT_LIGHT_COUNT];
/* Point-light intensity tables (flight_light.c; consumed by the
 * classic append law and the remaster side accessor). */
extern const int g_flightLightSparkIntensityBySubtype[16];
extern const int g_flightLightExplosionIntensityOffsetBySubtype[16];
extern const int g_explosionPointLightIntensityOffsetBySubtype[15];
extern ObjectRecord* g_swFaceLightCachedObject;
extern void* g_swFaceLightCachedFace;

struct SceneFace;

void FlightLight_ResetSoftwareFaceSampleCache(void);
float FlightLight_ComputeSoftwareFaceSampleIntensity(struct SceneFace* face, int screenX, int screenY,
													 float viewZ);
ObjectRecord* Craft_ClearEffectiveAiObjectLink(CraftData* craft);
unsigned int Craft_ApplyEngineEmitterDamage(uint16_t objIdx, uint16_t engineEmitterIdx, unsigned int damage);
unsigned int Craft_DamageNearestEngineEmitterForMesh(uint16_t objIdx, int16_t componentId,
													 unsigned int damage);
int FlightLight_ClearDirectionalLights(void);
int FlightLight_AddDirectionalLight(int dx, int dy, int dz, float intensity, float red, float green,
									float blue);
void FlightLight_BlendDirectionalLightTargets(float blendFactor);
unsigned int FlightLight_AddCurrentRegionBackdropLights(void);
void FlightLight_InitCockpitLights(void);
void FlightLight_AppendCockpitLights(void);
void FlightLight_SetCockpitLightEnabled(CockpitLightSlot slot, int enabled);
void FlightLight_AppendScenePointLightForObject(ObjectRecord* obj);
void FlightLight_BuildObjectPointLights(ObjectRecord* obj);
void FlightLight_SetupObjectLighting(ObjectRecord* obj);
void FlightLight_SetupTargetInsetObjectLighting(unsigned int objectIdx);

#ifdef __cplusplus
}
#endif

#endif
