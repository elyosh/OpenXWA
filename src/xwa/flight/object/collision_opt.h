#ifndef XWA_FLIGHT_OBJECT_COLLISION_OPT_H
#define XWA_FLIGHT_OBJECT_COLLISION_OPT_H

#include "xwa/assets/model_mesh.h"
#include "xwa/flight/object/object.h"
#include "xwa/math/vec3f.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

extern float g_collidePlaneEpsilonPos;
extern float g_collidePlaneEpsilonNeg;
extern float g_collideSweepHitBackoff;
extern float g_collideZeroFloat;
extern float g_collideQ15ToUnitScale;
extern float g_engineWashFullIntensity;
extern float g_engineOutputScaleMax;
extern float g_collidePolygonEdgeCrossScratch;
extern float g_collideLooseSweepEdgeThreshold;
extern Vec3f g_collideSweepWalkerStart;
extern Vec3f g_collideSweepWalkerEnd;
extern Vec3f g_collideSweepLocalStart;
extern Vec3f g_collideSweepLocalEnd;
extern int g_savedCollisionSegmentStartWorldX;
extern int g_savedCollisionSegmentStartWorldY;
extern int g_savedCollisionSegmentStartWorldZ;
extern int g_savedCollisionProbeWorldX;
extern int g_savedCollisionProbeWorldY;
extern int g_savedCollisionProbeWorldZ;
extern int g_savedCollisionSweepStartX;
extern int g_savedCollisionSweepStartY;
extern int g_savedCollisionSweepStartZ;
extern int g_savedCollisionSweepEndX;
extern int g_savedCollisionSweepEndY;
extern int g_savedCollisionSweepEndZ;
extern int g_savedCollisionHitOffsetX;
extern int g_savedCollisionHitOffsetY;
extern int g_savedCollisionHitOffsetZ;
extern int g_collideFaceGroupChildSelector;
extern int g_collideSweepHitMeshOrdinal;
extern OptRotationScale* g_collideCurrentRotScaleData;
extern int g_collideSweepCurrentMeshOrdinal;
extern float g_collideCurrentMeshRotationAngle;
extern int g_collideSweepSkipSsdMeshOrdinal;
extern float g_collideSweepHitFraction;
extern int g_collideSweepRejectNearStartHits;
extern OptNode* g_collideCurrentMeshVertsNode;
extern const uint16_t g_warheadLeadErrorModulusByAiLevel[6];
extern const uint16_t g_warheadFireChanceThresholdByAiLevel[6];
extern const uint8_t g_projectileRequiredIffByShooterIff[8];

int collide_CheckSweptModelCollision(unsigned int sourceObjIdx, uint16_t targetObjIdx);
void collide_TransformSweepToModelLocal(ObjectRecord* targetObj, int* worldEnd, int* worldStart);
void collide_TestSweepAgainstModelMeshes(unsigned int sourceObjIdx, unsigned int targetObjIdx,
										 OptimizedPolyObject* model);
int collide_TestSweepAgainstOptNode(OptimizedPolyObject* model, OptNode* node);
int collide_IntersectSegmentWithFacePlane(const float* faceNormal, const float* faceVertex,
										  const float* segmentStart, const float* segmentEnd, float* outT);
int collide_PointInFacePolygon(const float* faceNormal, const float* vertexBase, const int* faceIndices,
							   const float* point);
unsigned int Craft_DamageComponent(uint16_t objIdx, uint16_t componentId, unsigned int damageAmount,
								   uint16_t sourceObjIdx);
unsigned int Craft_DamageNearestEngineEmitterForMesh(uint16_t objIdx, int16_t componentId,
													 unsigned int damage);
unsigned int Craft_ApplyEngineEmitterDamage(uint16_t objIdx, uint16_t engineEmitterIdx, unsigned int damage);
void Craft_SpawnMainHullExplosionEffects(uint16_t sourceObjIdx, uint16_t forceAtFirstHullMesh);
unsigned int Craft_SpawnExplosionObjectAtMesh(uint16_t sourceObjIdx, uint16_t meshIdx, int instanceExtent,
											  int useRandomVertex);
void laser_firewarheadlauncher(unsigned int ownerObjIdx, uint16_t launcherIdx, uint16_t targetRef);
void collide_ApplyEngineWashDamage(int victimObjIdx, int sourceObjIdx);
void collide_ApplyHostileProximityWeaponDisruption(int ownerObjIdx, int hostileObjIdx);
int collide_CheckLocalSweepAgainstObjectModel(unsigned int sourceObjIdx, unsigned int targetObjIdx,
											  float* localSegmentEnd, float* localSegmentStart,
											  int skipRootNodeIndex, char useExactFaceHit);
int collide_TestSweepAgainstOptNodeLoose(OptimizedPolyObject* model, OptNode* node);

#ifdef __cplusplus
}
#endif

#endif
