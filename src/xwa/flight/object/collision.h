#ifndef XWA_FLIGHT_OBJECT_COLLISION_H
#define XWA_FLIGHT_OBJECT_COLLISION_H

#include "xwa/assets/model_mesh.h"
#include "xwa/flight/object/object.h"
#include "xwa/math/vec3f.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

extern int g_collideSweepAllowUnownedTargets;
extern float g_collideRicochetDamageScale;
extern int g_collisionStagedModelProbe;
extern uint8_t g_applyingProximityDamage;
extern int g_collideUpdateCollisionObjLink;
extern uint8_t g_craftImpactBounceEnabled;

extern Vec3f g_collisionImpactEffectCenter;
extern Vec3f g_collisionImpactEffectNormal;
extern int g_collisionProbeWorldX;
extern int g_collisionProbeWorldY;
extern int g_collisionProbeWorldZ;
extern int g_collisionSegmentStartWorldX;
extern int g_collisionSegmentStartWorldY;
extern int g_collisionSegmentStartWorldZ;
extern int g_collisionSweepStartX;
extern int g_collisionSweepStartY;
extern int g_collisionSweepStartZ;
extern int g_collisionSweepEndX;
extern int g_collisionSweepEndY;
extern int g_collisionSweepEndZ;
extern int g_collisionHitOffsetX;
extern int g_collisionHitOffsetY;
extern int g_collisionHitOffsetZ;
extern int g_collisionScratchBackupSegmentStartWorldX;
extern int g_collisionScratchBackupSegmentStartWorldY;
extern int g_collisionScratchBackupSegmentStartWorldZ;
extern int g_collisionScratchBackupSweepEndZ;
extern int g_collisionScratchBackupSweepEndX;
extern int g_collisionScratchBackupSweepEndY;
extern int g_collisionScratchBackupHitOffsetX;
extern int g_collisionScratchBackupProbeWorldX;
extern int g_collisionScratchBackupProbeWorldY;
extern int g_collisionScratchBackupProbeWorldZ;
extern int g_collisionScratchBackupHitOffsetZ;
extern int g_collisionScratchBackupHitOffsetY;
extern int g_collisionScratchBackupSweepStartX;
extern int g_collisionScratchBackupSweepStartY;
extern int g_collisionScratchBackupSweepStartZ;
extern int g_collideSweepAuxHardpointIdx;
extern int g_collideSweepAuxHardpointWorldOffsetX;
extern int g_collideSweepAuxHardpointWorldOffsetY;
extern int g_collideSweepAuxHardpointWorldOffsetZ;
extern const int g_laserConvergenceDistanceByLevel[3];

unsigned int collide_roughdistance3du(unsigned int abs_dx, unsigned int abs_dy, unsigned int abs_dz);
int collide_roughdistance3d(int dx, int dy, int dz);
uint16_t collide_checkboxcollision(int radius);
uint16_t collide_lasercraftcollide(unsigned int attackerObjIdx, unsigned int targetObjIdx);
uint16_t collide_targetinrange(int16_t shooterObjIdx, int16_t targetObjIdx, int16_t hardpointIndex);
uint16_t collide_craftstarshipcollision(uint16_t craftObjIdx, int lookaheadFrames);
void collide_applyCraftImpactBounce(unsigned int sourceObjIdx, unsigned int impactObjIdx);
void collide_applySurfaceRicochet(unsigned int objectObjIdx, unsigned int hitAgainstObjIdx);
int collide_GetMobileObjectProximitySpeedQ12(unsigned int objIdx);
void collide_InsertMobileObjectProximityCandidate(MobileObjectProximityList* list, unsigned int ownerObjIdx,
												  unsigned int candidateObjIdx);
void collide_RefreshMobileObjectProximityCandidates(MobileObjectProximityList* list,
													unsigned int ownerObjIdx);
void collide_ResetObjectProximityForSlot(uint16_t objIdx);
void collide_ResetNeighborProximityLists(uint16_t objIdx);
int collide_GetSweptHitRadius(unsigned int attackerObjIdx, unsigned int targetObjIdx, int* allowModelSweep);
int collide_GetHyperRegionDesignationForPlayer(unsigned int playerObjIdx, unsigned int regionMarkerObjIdx,
											   int designationSlot);
void collide_TransformHitIntoObjectLocalFrame(unsigned int objIdx, int* outDirX, int* outDirY, int* outDirZ,
											  int* outLocalX, int* outLocalY, int* outLocalZ);
char collide_damagecraft(unsigned int targetObjIdx, uint16_t componentId, unsigned int damageSourceObjIdx,
						 uint16_t shieldSide, uint16_t damageDirection);
void collide_laserhitcraft(unsigned int projectileObjIdx, unsigned int targetObjIdx,
						   unsigned int hitComponentId);
int collide_ApplyProximityDamageFalloff(unsigned int sourceObjIdx, unsigned int maxDamage,
										unsigned int radius, int excludedObjIdx);
int collide_ApplyDefaultProximityDamage(unsigned int sourceObjIdx, unsigned int maxDamage,
										int excludedObjIdx);
void collide_ConvertObjectToExplosion(unsigned int objIdx, ObjectTypeId explosionObjectType,
									  char playSfxAndFeedback);
void collide_collisions(void);

#ifdef __cplusplus
}
#endif

#endif
