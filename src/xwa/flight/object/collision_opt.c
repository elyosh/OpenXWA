#include "xwa/flight/object/collision_opt.h"

#include "xwa/assets/model_bounds.h"
#include "xwa/assets/model_def.h"
#include "xwa/assets/model_mesh.h"
#include "xwa/assets/object_type_info.h"
#include "xwa/assets/opt_model.h"
#include "xwa/audio/fsfx.h"
#include "xwa/flight/ai/pai.h"
#include "xwa/flight/fediskio.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/object/collision.h"
#include "xwa/flight/object/laser.h"
#include "xwa/flight/object/object.h"
#include "xwa/flight/player/player.h"
#include "xwa/flight/user.h"
#include "xwa/input/forcefeedback.h"
#include "xwa/math/trig2.h"
#include "xwa/render/effects.h"
#include "xwa/render/renderer.h"
#include "xwa/util/random.h"
#include "xwa_runtime/models/model_roles.h"
#include "xwa_runtime/runtime/wide_arithmetic.h"
#ifdef XWA_MODERN
#include "xwa_runtime/collision/sweep_cull.h"
#include "xwa_runtime/compat/rank_tables.h"
#include "xwa_runtime/models/collision_bvh.h"
#include "xwa_runtime/models/craft_sounds.h"
#include "xwa_runtime/models/craft_weapons.h"
#include "xwa_runtime/models/effect_records.h"
#include "xwa_runtime/models/jamming.h"
#include "xwa_runtime/models/mission_settings.h"
#include "xwa_runtime/models/opt_synth.h"
#include "xwa_runtime/models/turret_hardpoints.h"
#include "xwa_runtime/models/weapon_stats.h"
#include "xwa_runtime/timing/modern_flight_timing.h"
#endif

#include <math.h>
#include <stddef.h>
#include <string.h>

/* The code of the original file that works with the OPT models of craft: swept
 * collision tests, damage of components and engines, hull explosions, the
 * warhead launcher, engine wash and weapon jamming. */

// GLOBAL: XWA 0x5A9EB4
float g_collideSweepHitBackoff = 0.1f;
// GLOBAL: XWA 0x5A9EB8
float g_collideZeroFloat = 0.0f;
// GLOBAL: XWA 0x5A9EC0
float g_collideQ15ToUnitScale = 0.000030517578f;
// GLOBAL: XWA 0x5A9EC8
const float g_engineEmitterNearestDistSqInit = 9.0000001e31f;
// GLOBAL: XWA 0x5A9ECC
float g_engineWashFullIntensity = 1.0f;
// GLOBAL: XWA 0x5A9ED0
float g_engineOutputScaleMax = 65535.0f;
// GLOBAL: XWA 0x5A9ED8
double g_engineWashMinimumIntensity = 0.01;
// GLOBAL: XWA 0x5FE730
int g_collideFaceGroupChildSelector = 1;
// GLOBAL: XWA 0x5FE738
const uint16_t g_warheadLeadErrorModulusByAiLevel[6] = { 15, 10, 6, 5, 2, 0 };
// GLOBAL: XWA 0x5FE748
const uint16_t g_warheadFireChanceThresholdByAiLevel[6] = {
	0xc000, 0xa000, 0x9000, 0x8000, 0x6000, 0x4000,
};
// GLOBAL: XWA 0x5FE758
const uint8_t g_projectileRequiredIffByShooterIff[8] = { 0, 1, 0, 1, 1, 0, 0, 0 };
// GLOBAL: XWA 0x761DE8
float g_collideLooseSweepEdgeThreshold;
// GLOBAL: XWA 0x761DEC
float g_collidePlaneEpsilonNeg;
// GLOBAL: XWA 0x761DF0
Vec3f g_collideSweepWalkerStart;
// GLOBAL: XWA 0x761E00
Vec3f g_collideSweepWalkerEnd;
// GLOBAL: XWA 0x761E0C
int g_savedCollisionSegmentStartWorldX;
// GLOBAL: XWA 0x761E10
int g_savedCollisionSegmentStartWorldY;
// GLOBAL: XWA 0x761E14
int g_savedCollisionSegmentStartWorldZ;
// GLOBAL: XWA 0x761E18
int g_collideSweepHitMeshOrdinal;
// GLOBAL: XWA 0x761E1C
int g_savedCollisionSweepEndZ;
// GLOBAL: XWA 0x761E20
int g_savedCollisionSweepEndX;
// GLOBAL: XWA 0x761E24
int g_savedCollisionSweepEndY;
// GLOBAL: XWA 0x761E28
int g_savedCollisionHitOffsetX;
// GLOBAL: XWA 0x761E2C
int g_savedCollisionProbeWorldX;
// GLOBAL: XWA 0x761E30
int g_savedCollisionProbeWorldY;
// GLOBAL: XWA 0x761E34
int g_savedCollisionProbeWorldZ;
// GLOBAL: XWA 0x761E38
float g_collidePlaneEpsilonPos;
// GLOBAL: XWA 0x761E3C
float g_collidePolygonEdgeCrossScratch;
// GLOBAL: XWA 0x761E40
int g_savedCollisionHitOffsetZ;
// GLOBAL: XWA 0x761E44
OptRotationScale* g_collideCurrentRotScaleData;
// GLOBAL: XWA 0x761E48
int g_savedCollisionHitOffsetY;
// GLOBAL: XWA 0x761E4C
int g_savedCollisionSweepStartX;
// GLOBAL: XWA 0x761E50
int g_collideSweepCurrentMeshOrdinal;
// GLOBAL: XWA 0x761E54
int g_savedCollisionSweepStartY;
// GLOBAL: XWA 0x761E58
float g_collideCurrentMeshRotationAngle;
// GLOBAL: XWA 0x761E5C
int g_collideSweepSkipSsdMeshOrdinal;
// GLOBAL: XWA 0x761E60
int g_savedCollisionSweepStartZ;
// GLOBAL: XWA 0x761E64
float g_collideSweepHitFraction;
// GLOBAL: XWA 0x761E68
int g_collideSweepRejectNearStartHits;
// GLOBAL: XWA 0x761E6C
OptNode* g_collideCurrentMeshVertsNode;
// GLOBAL: XWA 0x91B3D0
Vec3f g_collideSweepLocalStart;
// GLOBAL: XWA 0x91B3E0
Vec3f g_collideSweepLocalEnd;

// FUNCTION: XWA 0x4DE9B0
int collide_CheckSweptModelCollision(unsigned int sourceObjIdx, uint16_t targetObjIdx) {
	ObjectRecord* targetObj;
	MemoryHandle modelHandle;
	OptimizedPolyObject* model;
	unsigned int targetObjSlot;
	int auxHardpointIdx;
	int continueAuxSearch;
	int worldStart[3];
	int worldEnd[3];

	targetObjSlot = (uint16_t)targetObjIdx;
	targetObj = &g_objectTable[targetObjSlot];

	if (g_provingGroundsModeActive &&
		(uint16_t)g_objectTable[(uint16_t)sourceObjIdx].objectType >= (uint16_t)OBJ_ChuteMouth &&
		(uint16_t)g_objectTable[(uint16_t)sourceObjIdx].objectType <= (uint16_t)OBJ_ContainerGrandePG) {
		return 0;
	}

	if (targetObj->mobj != NULL) {
		g_curCraft = targetObj->mobj->pCraft;
	}

	modelHandle = g_loadedModels[(uint16_t)targetObj->objectType];
	if (modelHandle == 0) {
		return 0;
	}

	model = (OptimizedPolyObject*)Memory_LockHandle(modelHandle);
	OptModel_AdjustOptimizedPolyObjectPointers(model);

	g_collidePlaneEpsilonPos = 10.0f;
	g_collidePlaneEpsilonNeg = -10.0f;
	g_collideSweepAuxHardpointIdx = -1;
	auxHardpointIdx = -1;

	for (;;) {
		ObjectRecord* sourceObj;

		worldEnd[0] = g_collisionProbeWorldX;
		worldEnd[1] = g_collisionProbeWorldY;
		worldEnd[2] = g_collisionProbeWorldZ;
		worldStart[0] = g_collisionSegmentStartWorldX;
		worldStart[1] = g_collisionSegmentStartWorldY;
		worldStart[2] = g_collisionSegmentStartWorldZ;

		sourceObj = &g_objectTable[(uint16_t)sourceObjIdx];
		if (sourceObj->mobj != NULL && g_objectTypes[(uint16_t)sourceObj->objectType].modelDefIndex != -1 &&
			(((g_collideSweepAllowUnownedTargets & 1) != 0) || sourceObj->playerOwnerIdx != -1) &&
			!g_collisionStagedModelProbe) {
			ModelDef* modelDef;

			g_collideSweepAuxHardpointIdx = auxHardpointIdx + 1;
			modelDef = &g_modelDefs[(uint16_t)g_objectTypes[(uint16_t)sourceObj->objectType].modelDefIndex];
			if ((unsigned int)g_collideSweepAuxHardpointIdx >= modelDef->auxHardpointCount) {
				g_collideSweepAuxHardpointIdx = -1;
				continueAuxSearch = 0;
			} else {
				int auxHardpointIdxForVector;

				auxHardpointIdxForVector = g_collideSweepAuxHardpointIdx;
				pai_RotateLocalVectorToWorldScratch(sourceObj,
													modelDef->auxHardpoints[auxHardpointIdxForVector].x,
													modelDef->auxHardpoints[auxHardpointIdxForVector].z,
													modelDef->auxHardpoints[auxHardpointIdxForVector].y);
				worldEnd[0] += g_rotatedX;
				worldEnd[1] += g_rotatedY;
				worldEnd[2] += g_rotatedZ;
				worldStart[0] += g_rotatedX;
				worldStart[1] += g_rotatedY;
				worldStart[2] += g_rotatedZ;
				g_collideSweepAuxHardpointWorldOffsetX = g_rotatedX;
				g_collideSweepAuxHardpointWorldOffsetY = g_rotatedY;
				g_collideSweepAuxHardpointWorldOffsetZ = g_rotatedZ;
				continueAuxSearch = (unsigned int)g_collideSweepAuxHardpointIdx <
									(unsigned int)modelDef->auxHardpointCount - 1u;
			}
		} else {
			continueAuxSearch = 0;
		}

		collide_TransformSweepToModelLocal(targetObj, worldEnd, worldStart);
		g_collideSweepHitMeshOrdinal = 0;
		g_collideSweepHitFraction = 2.0f;
		g_collideSweepCurrentMeshOrdinal = 0;
		g_collideCurrentMeshVertsNode = NULL;
		collide_TestSweepAgainstModelMeshes((uint16_t)sourceObjIdx, targetObjSlot, model);
		if (g_collideSweepHitMeshOrdinal != 0) {
			break;
		}
		if (!continueAuxSearch) {
			break;
		}
		auxHardpointIdx = g_collideSweepAuxHardpointIdx;
	}

	if (g_collideSweepHitMeshOrdinal != 0) {
		g_collideSweepHitFraction -= g_collideSweepHitBackoff;
		if (g_collideSweepHitFraction < g_collideZeroFloat) {
			g_collideSweepHitFraction = 0.0f;
		}
		g_collisionHitOffsetX = (int)((double)(g_collisionProbeWorldX - g_collisionSegmentStartWorldX) *
									  g_collideSweepHitFraction);
		g_collisionHitOffsetY = (int)((double)(g_collisionProbeWorldY - g_collisionSegmentStartWorldY) *
									  g_collideSweepHitFraction);
		g_collisionHitOffsetZ = (int)((double)(g_collisionProbeWorldZ - g_collisionSegmentStartWorldZ) *
									  g_collideSweepHitFraction);
	}

	Memory_UnlockHandle(modelHandle);
	return g_collideSweepHitMeshOrdinal;
}

// FUNCTION: XWA 0x4DED00
void collide_TransformSweepToModelLocal(ObjectRecord* targetObj, int* worldEnd, int* worldStart) {
	MobileObject* mobj;
	int endDx;
	int endDy;
	int endDz;
	int startDx;
	int startDy;
	int startDz;
	int endFwd;
	int startFwd;
	struct {
		int endSide;
		int pad0;
		int endUp;
		int startSide;
		int startUp;
	} projected;

	endDx = worldEnd[0] - targetObj->world_x;
	startDx = worldStart[0] - targetObj->world_x;
	endDy = worldEnd[1] - targetObj->world_y;
	startDy = worldStart[1] - targetObj->world_y;
	endDz = worldEnd[2] - targetObj->world_z;
	startDz = worldStart[2] - targetObj->world_z;
	mobj = targetObj->mobj;

	if (mobj != NULL) {
		if (mobj->orientMatrixDirty) {
			FVIEW_calcrotatemove(targetObj->pitch, targetObj->yaw, targetObj);
			FVIEW_calcrotateorient(targetObj->roll, targetObj->angleD, targetObj);
		}

		projected.endSide =
			Math_Dot3Q15(mobj->cachedSideX, mobj->cachedSideY, mobj->cachedSideZ, endDx, endDy, endDz);
		endFwd = Math_Dot3Q15(mobj->cachedFwdX, mobj->cachedFwdY, mobj->cachedFwdZ, endDx, endDy, endDz);
		projected.endUp =
			Math_Dot3Q15(mobj->cachedUpX, mobj->cachedUpY, mobj->cachedUpZ, endDx, endDy, endDz);
		projected.startSide =
			Math_Dot3Q15(mobj->cachedSideX, mobj->cachedSideY, mobj->cachedSideZ, startDx, startDy, startDz);
		startFwd =
			Math_Dot3Q15(mobj->cachedFwdX, mobj->cachedFwdY, mobj->cachedFwdZ, startDx, startDy, startDz);
		projected.startUp =
			Math_Dot3Q15(mobj->cachedUpX, mobj->cachedUpY, mobj->cachedUpZ, startDx, startDy, startDz);
	} else {
		FVIEW_calcrotatemove(targetObj->pitch, targetObj->yaw, NULL);
		FVIEW_calcrotateorient(targetObj->roll, targetObj->angleD, NULL);

		projected.endSide =
			Math_Dot3Q15(g_fviewSideX_Q15, g_fviewSideY_Q15, g_fviewSideZ_Q15, endDx, endDy, endDz);
		endFwd = Math_Dot3Q15(g_fviewFwdX_Q15, g_fviewFwdY_Q15, g_fviewFwdZ_Q15, endDx, endDy, endDz);
		projected.endUp = Math_Dot3Q15(g_fviewUpX_Q15, g_fviewUpY_Q15, g_fviewUpZ_Q15, endDx, endDy, endDz);
		projected.startSide =
			Math_Dot3Q15(g_fviewSideX_Q15, g_fviewSideY_Q15, g_fviewSideZ_Q15, startDx, startDy, startDz);
		startFwd = Math_Dot3Q15(g_fviewFwdX_Q15, g_fviewFwdY_Q15, g_fviewFwdZ_Q15, startDx, startDy, startDz);
		projected.startUp =
			Math_Dot3Q15(g_fviewUpX_Q15, g_fviewUpY_Q15, g_fviewUpZ_Q15, startDx, startDy, startDz);
	}

	g_collideSweepWalkerStart.x = (float)projected.startSide;
	g_collideSweepLocalStart.x = (float)projected.startSide;
	g_collideSweepWalkerStart.y = (float)-startFwd;
	g_collideSweepLocalStart.y = (float)-startFwd;
	g_collideSweepWalkerStart.z = (float)projected.startUp;
	g_collideSweepLocalStart.z = (float)projected.startUp;

	g_collideSweepWalkerEnd.x = (float)projected.endSide;
	g_collideSweepLocalEnd.x = (float)projected.endSide;
	g_collideSweepWalkerEnd.y = (float)-endFwd;
	g_collideSweepLocalEnd.y = (float)-endFwd;
	g_collideSweepWalkerEnd.z = (float)projected.endUp;
	g_collideSweepLocalEnd.z = (float)projected.endUp;
}

// FUNCTION: XWA 0x4DF130
void collide_TestSweepAgainstModelMeshes(unsigned int sourceObjIdx, unsigned int targetObjIdx,
										 OptimizedPolyObject* model) {
	ObjectRecord* targetObj;
	int i;

	targetObj = &g_objectTable[targetObjIdx];
	g_collideFaceGroupChildSelector = 1;
	if ((g_objectTypes[targetObj->objectType].flags & OBJECT_TYPE_FLAG_COLLISION_FACEGROUPS) != 0) {
		ObjectRecord* sourceObj;

		g_collideFaceGroupChildSelector = 2;
		sourceObj = &g_objectTable[sourceObjIdx];
		if (sourceObj->playerOwnerIdx != -1 || targetObj->playerOwnerIdx != -1 ||
			sourceObj->genusId == GENUS_PlayerProjectile) {
			g_collideFaceGroupChildSelector = 1;
		} else if (sourceObj->genusId == GENUS_NpcProjectile && sourceObj->mobj != NULL &&
				   sourceObj->mobj->pWarheadGuidance != NULL) {
			WarheadGuidanceState* guidance;

			guidance = sourceObj->mobj->pWarheadGuidance;
			if (guidance->sourcePlayerIdx != -1 || guidance->targetComponentIdx != 0xffffu) {
				g_collideFaceGroupChildSelector = 1;
			} else if (guidance->targetObjIdx != 0xffffu && guidance->targetObjIdx < 0x8000u) {
				ObjectRecord* guidanceTarget;

				guidanceTarget = &g_objectTable[guidance->targetObjIdx];
				if (guidanceTarget->objectSignature == guidance->targetSignature &&
					guidanceTarget->playerOwnerIdx != -1) {
					g_collideFaceGroupChildSelector = 1;
				}
			}
		}
	}

#ifdef XWA_MODERN
	if (XwaSweepCull_SweepMissesEveryMesh(sourceObjIdx, targetObjIdx, targetObj, model)) {
		return;
	}
#endif

	for (i = 0; i < model->rootNodeCount; i++) {
		OptNode* node;

		g_collideCurrentMeshRotationAngle = 0.0f;
		node = model->rootNodes[i];
		if (node->nodeType == OPT_TEXTURE || node->nodeType == OPT_TEXTURE_REF) {
			continue;
		}

		++g_collideSweepCurrentMeshOrdinal;

		if (g_provingGroundsModeActive) {
			if (g_objectTable[sourceObjIdx].objectType == OBJ_LaserRebelTurbo_301 &&
				targetObj->objectType == OBJ_SmeltingRoom &&
				g_collideSweepCurrentMeshOrdinal - 1 !=
					XWA_MODEL_ROLE(OBJ_SmeltingRoom, XWA_ROLE_SMELTINGROOM_TARGET, 9)) {
				continue;
			}

			{
				unsigned int targetObjectType;

				targetObjectType = (uint16_t)targetObj->objectType;
				switch (targetObjectType) {
					case OBJ_AccelRing2:
					case OBJ_AccelRing3:
						if (g_collisionStagedModelProbe &&
							targetObj->mobj->pCraft->componentHp[XWA_MODEL_ROLE(
								targetObj->objectType, XWA_ROLE_ACCELRING_CORE, 4)] != 0 &&
							g_collideSweepCurrentMeshOrdinal - 1 !=
								XWA_MODEL_ROLE(targetObj->objectType, XWA_ROLE_ACCELRING_CORE, 4)) {
							continue;
						}
						break;

					default:
						break;
				}
			}
		}

		if (sourceObjIdx == targetObjIdx) {
			MeshType meshType;

			meshType =
				ModelMesh_GetObjectTypeMeshType(targetObj->objectType, g_collideSweepCurrentMeshOrdinal - 1);
			if (meshType == MESH_GunTurret || meshType == MESH_SmallGun || meshType == MESH_RotaryGunTurret) {
				continue;
			}
			if (targetObj->objectType == OBJ_SuperStarDestroyer &&
				g_collideSweepCurrentMeshOrdinal - 1 == g_collideSweepSkipSsdMeshOrdinal) {
				continue;
			}
		}

		{
			MeshDescriptor* descriptor;

#ifdef XWA_MODERN
			/* Nothing collides with a mesh that the model's `collision.off` set
			   lists, such as the force field of a hangar opening. Without a
			   descriptor, the loop skips the mesh. */
			descriptor = OptSynth_MeshCollides(model, g_collideSweepCurrentMeshOrdinal - 1)
							 ? ModelMesh_GetObjectTypeMeshDescriptor(targetObj->objectType,
																	 g_collideSweepCurrentMeshOrdinal - 1)
							 : NULL;
#else
			descriptor = ModelMesh_GetObjectTypeMeshDescriptor(targetObj->objectType,
															   g_collideSweepCurrentMeshOrdinal - 1);
#endif
			if (descriptor != NULL) {
				MobileObject* targetMobj;

				targetMobj = targetObj->mobj;
				if (targetMobj != NULL && targetMobj->pCraft != NULL) {
					CraftData* craft;
					unsigned int meshRotation;

					craft = targetMobj->pCraft;
					if (craft->componentHp[g_collideSweepCurrentMeshOrdinal - 1] == 0) {
						continue;
					}

					meshRotation = craft->meshRotation[g_collideSweepCurrentMeshOrdinal - 1];
					if (meshRotation != 0 && !g_provingGroundsModeActive &&
						g_objectTable[sourceObjIdx].playerOwnerIdx != -1) {
						continue;
					}

					g_collideCurrentMeshRotationAngle = meshRotation * 0.024543673f;
					if (meshRotation != 0) {
						OptRotationScale* rotScale;

#ifdef XWA_MODERN
						XwaSweepCullRotScale* rotScaleEntry;

						rotScaleEntry = XwaSweepCull_RotScaleEntry(targetObj->objectType,
																   g_collideSweepCurrentMeshOrdinal - 1);
						rotScale = rotScaleEntry != NULL ? rotScaleEntry->rotScale : NULL;
#else
						rotScale = ModelMesh_GetRotScaleData(targetObj->objectType,
															 g_collideSweepCurrentMeshOrdinal - 1);
#endif
						if (rotScale != NULL) {
#ifdef XWA_MODERN
							Matrix3x3 matrix;
#else
							float axisAngle[4];
							Matrix3x3 matrix;
#endif

							g_collideSweepWalkerStart.x -= rotScale->pivot.x;
							g_collideSweepWalkerStart.y -= rotScale->pivot.y;
							g_collideSweepWalkerStart.z -= rotScale->pivot.z;
							g_collideSweepWalkerEnd.x -= rotScale->pivot.x;
							g_collideSweepWalkerEnd.y -= rotScale->pivot.y;
							g_collideSweepWalkerEnd.z -= rotScale->pivot.z;

#ifdef XWA_MODERN
							matrix = *XwaSweepCull_RotScaleMatrix(rotScaleEntry, meshRotation);
#else
							axisAngle[0] = rotScale->rotationAxis.x * g_collideQ15ToUnitScale;
							axisAngle[1] = rotScale->rotationAxis.y * g_collideQ15ToUnitScale;
							axisAngle[2] = rotScale->rotationAxis.z * g_collideQ15ToUnitScale;
							axisAngle[3] = g_collideCurrentMeshRotationAngle;
							Math3D_BuildAxisAngleMatrix(&matrix, axisAngle);
#endif
							Math3D_RotateVec3(&g_collideSweepWalkerStart, &matrix);
							Math3D_RotateVec3(&g_collideSweepWalkerEnd, &matrix);

							g_collideSweepWalkerStart.x += rotScale->pivot.x;
							g_collideSweepWalkerStart.y += rotScale->pivot.y;
							g_collideSweepWalkerStart.z += rotScale->pivot.z;
							g_collideSweepWalkerEnd.x += rotScale->pivot.x;
							g_collideSweepWalkerEnd.y += rotScale->pivot.y;
							g_collideSweepWalkerEnd.z += rotScale->pivot.z;
						}
					}
				}

				if ((g_collideSweepWalkerEnd.x >= descriptor->boxMin.x ||
					 g_collideSweepWalkerStart.x >= descriptor->boxMin.x) &&
					(g_collideSweepWalkerEnd.y >= descriptor->boxMin.y ||
					 g_collideSweepWalkerStart.y >= descriptor->boxMin.y) &&
					(g_collideSweepWalkerEnd.z >= descriptor->boxMin.z ||
					 g_collideSweepWalkerStart.z >= descriptor->boxMin.z) &&
					(g_collideSweepWalkerEnd.x <= descriptor->boxMax.x ||
					 g_collideSweepWalkerStart.x <= descriptor->boxMax.x) &&
					(g_collideSweepWalkerEnd.y <= descriptor->boxMax.y ||
					 g_collideSweepWalkerStart.y <= descriptor->boxMax.y) &&
					(g_collideSweepWalkerEnd.z <= descriptor->boxMax.z ||
					 g_collideSweepWalkerStart.z <= descriptor->boxMax.z)) {
					MobileObject* sourceMobj;

					ModelMesh_ReleaseObjectTypeMeshDescriptor(targetObj->objectType,
															  g_collideSweepCurrentMeshOrdinal - 1);
					sourceMobj = g_objectTable[sourceObjIdx].mobj;
					if (g_collideUpdateCollisionObjLink) {
						if (sourceMobj != NULL && sourceObjIdx != targetObjIdx &&
							sourceMobj->collisionObjIdx != (int)targetObjIdx) {
							if (sourceMobj->collisionObjIdx != 0xffff) {
								int targetMaxExtent;
								int oldMaxExtent;

								targetMaxExtent = ModelBounds_GetMaxExtent(targetObj->objectType);
								oldMaxExtent = ModelBounds_GetMaxExtent(
									g_objectTable[sourceMobj->collisionObjIdx].objectType);
								if (targetMaxExtent < oldMaxExtent) {
									sourceMobj->collisionObjIdx = (int)targetObjIdx;
								}
							} else {
								sourceMobj->collisionObjIdx = (int)targetObjIdx;
							}
						}
					}
					collide_TestSweepAgainstOptNode(model, node);
					g_collideSweepWalkerStart = g_collideSweepLocalStart;
					g_collideSweepWalkerEnd = g_collideSweepLocalEnd;
				} else {
					ModelMesh_ReleaseObjectTypeMeshDescriptor(targetObj->objectType,
															  g_collideSweepCurrentMeshOrdinal - 1);
					g_collideSweepWalkerStart = g_collideSweepLocalStart;
					g_collideSweepWalkerEnd = g_collideSweepLocalEnd;
				}
			}
		}
	}
}

// FUNCTION: XWA 0x4DF750
int collide_TestSweepAgainstOptNode(OptimizedPolyObject* model, OptNode* node) {
	OptNode* curNode;
	int childSelector;
	int faceIndex;
#ifndef XWA_MODERN
	Vec3f point;
	float axisAngle[4];
	float rotationMatrix[16];
	float hitT;
#endif
	const float* bounds;
	const int* faceIndices;
	const float* vertexBase;
	const Vec3f* faceNormal;
#ifndef XWA_MODERN
	Vec3f* normal;
	Vec3f* uAxisRef;
	const Vec3f* faceVertex;
#endif
	int childIndex;
	int result;

	curNode = OptModel_ResolveNodeRef(node, model);
	if (curNode == NULL) {
		return 0;
	}

	childSelector = 0;
	switch (curNode->nodeType) {
		case OPT_ROTSCALE:
			g_collideCurrentRotScaleData = (OptRotationScale*)curNode->param2;
			break;

		case OPT_FACEGROUP:
			childSelector = g_collideFaceGroupChildSelector;
			break;

		case OPT_MESHVERTS:
			g_collideCurrentMeshVertsNode = curNode;
			bounds = (const float*)curNode->param2 + 3 * ((int)curNode->param1 - 2);
			if (g_collideSweepWalkerStart.x < bounds[0]) {
				if (g_collideSweepWalkerEnd.x < bounds[0]) {
					return 1;
				}
			}
			if (g_collideSweepWalkerStart.y < bounds[1]) {
				if (g_collideSweepWalkerEnd.y < bounds[1]) {
					return 1;
				}
			}
			if (g_collideSweepWalkerStart.z < bounds[2]) {
				if (g_collideSweepWalkerEnd.z < bounds[2]) {
					return 1;
				}
			}

			bounds += 3;
			if (g_collideSweepWalkerStart.x > bounds[0]) {
				if (g_collideSweepWalkerEnd.x > bounds[0]) {
					return 1;
				}
			}
			if (g_collideSweepWalkerStart.y > bounds[1]) {
				if (g_collideSweepWalkerEnd.y > bounds[1]) {
					return 1;
				}
			}
			if (g_collideSweepWalkerStart.z > bounds[2]) {
				if (g_collideSweepWalkerEnd.z > bounds[2]) {
					return 1;
				}
			}
			break;

		case OPT_FACEDATA:
		case OPT_FACEDATA_15:
		case OPT_FACEDATA_16:
		case OPT_FACEDATA_17:
#ifdef XWA_MODERN
			if (OptSynth_IsSynthesized(model)) {
				CollisionBvh_TestFaceData(model, curNode);
				break;
			}
			faceIndices = (const int*)((const uint8_t*)curNode->param2 + 4);
			vertexBase = (const float*)g_collideCurrentMeshVertsNode->param2;
			faceNormal = (const Vec3f*)&faceIndices[16 * (int)curNode->param1];
			for (faceIndex = 0; faceIndex < (int)curNode->param1; ++faceIndex) {
				collide_TestSweepFace(faceIndices, faceNormal, vertexBase);
				++faceNormal;
				faceIndices += 16;
			}
			break;
#else
			faceIndices = (const int*)((const uint8_t*)curNode->param2 + 4);
			vertexBase = (const float*)g_collideCurrentMeshVertsNode->param2;
			faceNormal = (const Vec3f*)&faceIndices[16 * (int)curNode->param1];
			faceIndex = 0;
			if ((int)curNode->param1 <= 0) {
				break;
			}

			do {
				if (collide_IntersectSegmentWithFacePlane(&faceNormal->x, &vertexBase[3 * faceIndices[0]],
														  &g_collideSweepWalkerStart.x,
														  &g_collideSweepWalkerEnd.x, &hitT) &&
					(!g_collideSweepRejectNearStartHits || hitT >= g_collideSweepHitBackoff) &&
					hitT < g_collideSweepHitFraction) {
					point.x = (g_collideSweepWalkerEnd.x - g_collideSweepWalkerStart.x) * hitT +
							  g_collideSweepWalkerStart.x;
					point.y = (g_collideSweepWalkerEnd.y - g_collideSweepWalkerStart.y) * hitT +
							  g_collideSweepWalkerStart.y;
					point.z = (g_collideSweepWalkerEnd.z - g_collideSweepWalkerStart.z) * hitT +
							  g_collideSweepWalkerStart.z;

					if (collide_PointInFacePolygon(&faceNormal->x, vertexBase, faceIndices, &point.x)) {
						g_collideSweepHitMeshOrdinal = g_collideSweepCurrentMeshOrdinal;
						g_collideSweepHitFraction = hitT;
						g_glowMarkWorldSegmentMode = 0;

						if (g_collideCurrentMeshRotationAngle != g_collideZeroFloat) {
							float rotationAxisZ;

							normal = g_glowMarkScratchNormalVec;
							*normal = *faceNormal;
							faceVertex = (const Vec3f*)&vertexBase[3 * faceIndices[0]];
							uAxisRef = g_glowMarkScratchUAxisRefVec;
							*uAxisRef = *faceVertex;

							axisAngle[0] =
								g_collideCurrentRotScaleData->rotationAxis.x * g_collideQ15ToUnitScale;
							axisAngle[1] =
								g_collideCurrentRotScaleData->rotationAxis.y * g_collideQ15ToUnitScale;
							rotationAxisZ =
								g_collideCurrentRotScaleData->rotationAxis.z * g_collideQ15ToUnitScale;
							axisAngle[3] = g_collideCurrentMeshRotationAngle;
							axisAngle[2] = rotationAxisZ;
							Math3D_BuildAxisAngleMatrix((Matrix3x3*)rotationMatrix, axisAngle);
							Math3D_RotateVec3(g_glowMarkScratchNormalVec, (Matrix3x3*)rotationMatrix);
							Math3D_RotateVec3(g_glowMarkScratchUAxisRefVec, (Matrix3x3*)rotationMatrix);
							g_glowMarkPlaneScratch.center.x =
								(g_collideSweepLocalEnd.x - g_collideSweepLocalStart.x) * hitT +
								g_collideSweepLocalStart.x;
							g_glowMarkPlaneScratch.center.y =
								(g_collideSweepLocalEnd.y - g_collideSweepLocalStart.y) * hitT +
								g_collideSweepLocalStart.y;
							g_glowMarkPlaneScratch.center.z =
								(g_collideSweepLocalEnd.z - g_collideSweepLocalStart.z) * hitT +
								g_collideSweepLocalStart.z;
						} else {
							g_glowMarkPlaneScratch.center = point;
							normal = g_glowMarkScratchNormalVec;
							*normal = *faceNormal;
							faceVertex = (const Vec3f*)&vertexBase[3 * faceIndices[0]];
							uAxisRef = g_glowMarkScratchUAxisRefVec;
							*uAxisRef = *faceVertex;
						}
					}
				}

				++faceNormal;
				faceIndices += 16;
				++faceIndex;
			} while (faceIndex < (int)curNode->param1);
			break;
#endif

		default:
			break;
	}

	if (curNode->childCount == 0) {
		return 0;
	}
	if (childSelector != 0) {
		if (childSelector == -1) {
			return 0;
		}
		result = collide_TestSweepAgainstOptNode(model, curNode->pChildren[childSelector - 1]);
	} else {
		childIndex = 0;
		if (curNode->childCount <= 0) {
			return 0;
		}
		while (childIndex < curNode->childCount) {
			if (collide_TestSweepAgainstOptNode(model, curNode->pChildren[childIndex])) {
				return 1;
			}
			++childIndex;
		}
		return 0;
	}
	return result;
}

// FUNCTION: XWA 0x4DFC30
int collide_IntersectSegmentWithFacePlane(const float* faceNormal, const float* faceVertex,
										  const float* segmentStart, const float* segmentEnd, float* outT) {
	float endDistance;
	float startDistance;
	float t;

	endDistance =
		(segmentEnd[2] - faceVertex[2]) * faceNormal[2] +
		((segmentEnd[0] - faceVertex[0]) * faceNormal[0] + (segmentEnd[1] - faceVertex[1]) * faceNormal[1]);
	startDistance = (segmentStart[2] - faceVertex[2]) * faceNormal[2] +
					((segmentStart[0] - faceVertex[0]) * faceNormal[0] +
					 (segmentStart[1] - faceVertex[1]) * faceNormal[1]);

	if (startDistance < g_collidePlaneEpsilonPos && startDistance > g_collidePlaneEpsilonNeg) {
		startDistance = 0.0f;
	}
	if (endDistance < g_collidePlaneEpsilonPos && endDistance > g_collidePlaneEpsilonNeg) {
		endDistance = 0.0f;
	}

	if (startDistance == g_collideZeroFloat) {
		*outT = 0.0f;
		return 1;
	}
	if (endDistance == g_collideZeroFloat) {
		*outT = 1.0f;
		return 1;
	}

	if (startDistance < g_collideZeroFloat && endDistance > g_collideZeroFloat) {
		t = startDistance / (endDistance - startDistance);
		if ((*outT = t) >= g_collideZeroFloat) {
			return 1;
		}
		*outT = -t;
		return 1;
	}

	if (endDistance < g_collideZeroFloat && startDistance > g_collideZeroFloat) {
		t = startDistance / (startDistance - endDistance);
		if ((*outT = t) < g_collideZeroFloat) {
			*outT = -t;
		}
		return 1;
	}

	return 0;
}

// FUNCTION: XWA 0x4DFDE0
int collide_PointInFacePolygon(const float* faceNormal, const float* vertexBase, const int* faceIndices,
							   const float* point) {
	float absY;
	float absZ;
	float absX;
	float pointProjected[3];
	int axisU;
	int axisV;
	int vertex0Base;
	int vertex1Base;
	float vertex1U;
	float vertex1V;
	float vertex0U;
	float vertex0V;
	int firstEdgeNegative;
	const int* indices;
	int vertex2Base;
	float vertex2U;
	float vertex2V;
	int vertex3Index;

	memcpy(pointProjected, point, sizeof(pointProjected));
	absX = faceNormal[0];
	absY = faceNormal[1];
	absZ = faceNormal[2];
	if (absX < g_collideZeroFloat) {
		absX = -absX;
	}
	if (absY < g_collideZeroFloat) {
		absY = -absY;
	}
	if (absZ < g_collideZeroFloat) {
		absZ = -absZ;
	}

	if (absZ < absY || absZ < absX) {
		if (absY < absX || absY < absZ) {
			axisU = 1;
			axisV = 2;
		} else {
			axisU = 0;
			axisV = 2;
			pointProjected[1] = pointProjected[0];
		}
	} else {
		axisU = 0;
		axisV = 1;
		pointProjected[2] = pointProjected[1];
		pointProjected[1] = pointProjected[0];
	}

	vertex1Base = 3 * faceIndices[1];
	vertex0Base = 3 * faceIndices[0];
	vertex1U = vertexBase[axisU + vertex1Base];
	vertex1V = vertexBase[axisV + vertex1Base];
	vertex0U = vertexBase[axisU + vertex0Base];
	vertex0V = vertexBase[axisV + vertex0Base];
	g_collidePolygonEdgeCrossScratch = (pointProjected[1] - vertex0U) * (vertex1V - vertex0V) -
									   (pointProjected[2] - vertex0V) * (vertex1U - vertex0U);
	firstEdgeNegative = g_collidePolygonEdgeCrossScratch < g_collideZeroFloat;
	indices = faceIndices;

	vertex2Base = 3 * indices[2];
	vertex2U = vertexBase[axisU + vertex2Base];
	vertex2V = vertexBase[axisV + vertex2Base];
	g_collidePolygonEdgeCrossScratch = (pointProjected[1] - vertex1U) * (vertex2V - vertex1V) -
									   (pointProjected[2] - vertex1V) * (vertex2U - vertex1U);
	if (g_collidePolygonEdgeCrossScratch < g_collideZeroFloat && !firstEdgeNegative) {
		return 0;
	}
	if (g_collidePolygonEdgeCrossScratch >= g_collideZeroFloat && firstEdgeNegative) {
		return 0;
	}

	vertex3Index = indices[3];
	if (vertex3Index != -1) {
		int vertex3Base;
		float vertex3U;
		float vertex3V;

		vertex3Base = 3 * vertex3Index;
		vertex3U = vertexBase[axisU + vertex3Base];
		vertex3V = vertexBase[axisV + vertex3Base];
		g_collidePolygonEdgeCrossScratch = (pointProjected[1] - vertex2U) * (vertex3V - vertex2V) -
										   (pointProjected[2] - vertex2V) * (vertex3U - vertex2U);
		if (g_collidePolygonEdgeCrossScratch < g_collideZeroFloat && !firstEdgeNegative) {
			return 0;
		}
		if (g_collidePolygonEdgeCrossScratch >= g_collideZeroFloat && firstEdgeNegative) {
			return 0;
		}
		vertex2U = vertex3U;
		vertex2V = vertex3V;
	}

	vertex0Base = 3 * indices[0];
	vertex0U = vertexBase[axisU + vertex0Base];
	vertex0V = vertexBase[axisV + vertex0Base];
	g_collidePolygonEdgeCrossScratch = (pointProjected[1] - vertex2U) * (vertex0V - vertex2V) -
									   (pointProjected[2] - vertex2V) * (vertex0U - vertex2U);
	if (g_collidePolygonEdgeCrossScratch < g_collideZeroFloat && !firstEdgeNegative) {
		return 0;
	}
	if (g_collidePolygonEdgeCrossScratch >= g_collideZeroFloat && firstEdgeNegative) {
		return 0;
	}
	return 1;
}

// FUNCTION: XWA 0x4E0100
unsigned int Craft_DamageComponent(uint16_t objIdx, uint16_t componentId, unsigned int damageAmount,
								   uint16_t sourceObjIdx) {
	uint16_t componentIdx;
	unsigned int relatedObjIdx;
	int playerIdx;

	componentIdx = componentId - 1;
	if (g_curCraft->componentHp[componentIdx] == 0) {
		return damageAmount;
	}

	if (g_curCraft->componentHp[componentIdx] == 0xffu &&
		(g_objectTable[objIdx].objectType != OBJ_SuperStarDestroyer ||
		 ModelMesh_GetObjectTypeMeshType(OBJ_SuperStarDestroyer, componentIdx) != MESH_Bridge)) {
		return damageAmount;
	}

	if (g_curCraft->shieldFront + g_curCraft->shieldRear > 0) {
		if (ModelMesh_GetObjectTypeMeshType(g_objectTable[objIdx].objectType, componentIdx) == MESH_Hatch) {
			return damageAmount;
		}

#ifdef XWA_MODERN
		{
			int scaled;

			if (XwaWeaponStats_DamageByDifficulty((int)damageAmount, &scaled)) {
				damageAmount = (unsigned int)scaled;
			} else if (g_flightDifficulty == 1) {
				damageAmount >>= 2;
			} else if (g_flightDifficulty == 0) {
				damageAmount >>= 1;
			}
		}
#else
		if (g_flightDifficulty == 1) {
			damageAmount >>= 2;
		} else if (g_flightDifficulty == 0) {
			damageAmount >>= 1;
		}
#endif
	}
	if (damageAmount == 0) {
		damageAmount = 1;
	}

	if (g_missionFormatVersion >= 14 && g_objectTable[objIdx].objectType == OBJ_SuperStarDestroyer &&
		ModelMesh_GetObjectTypeMeshType(OBJ_SuperStarDestroyer, componentIdx) == MESH_Bridge) {
		int meshCount;
		int liveShieldGeneratorCount;
		int meshIdx;

		meshCount = ModelMesh_GetObjectTypeMeshCount(g_objectTable[objIdx].objectType);
		liveShieldGeneratorCount = 0;
		for (meshIdx = 0; meshIdx < meshCount; ++meshIdx) {
			if (ModelMesh_GetObjectTypeMeshType(g_objectTable[objIdx].objectType, meshIdx) ==
					MESH_ShieldGenerator &&
				g_curCraft->componentHp[meshIdx] != 0) {
				++liveShieldGeneratorCount;
			}
		}

		if (liveShieldGeneratorCount != 0 || g_curCraft->shieldFront != 0 || g_curCraft->shieldRear != 0 ||
			sourceObjIdx == 0xffffu) {
			return damageAmount;
		}

		if (g_objectTable[sourceObjIdx].objectType == OBJ_Corvette2) {
			int hullMax;
			int hullDamage;
			int componentHp;

			hullMax = g_curCraft->hullMax;
			hullDamage = g_curCraft->hullDamage;
			componentHp = g_curCraft->componentHp[componentIdx];
			damageAmount =
				(unsigned int)(hullMax - 5 * (int)((uint32_t)hullMax / 100u) - hullDamage + 16 * componentHp);
		} else if (g_objectTable[sourceObjIdx].objectType == OBJ_AWing &&
				   g_objectTable[sourceObjIdx].mobj->pCraft->craftState == CRAFT_STATE_DYING) {
			int hullMax;
			int hullDamage;
			int componentHp;

			hullMax = g_curCraft->hullMax;
			hullDamage = g_curCraft->hullDamage;
			componentHp = g_curCraft->componentHp[componentIdx];
			damageAmount = (unsigned int)(hullMax - hullDamage + 16 * componentHp);
		} else {
			return damageAmount;
		}
	}

	{
		int remainingHp;

		remainingHp = (16 * g_curCraft->componentHp[componentIdx] - (int)damageAmount) >> 4;
		if (remainingHp <= 0) {
			remainingHp = 0;
		}
		g_curCraft->componentHp[componentIdx] = (uint8_t)remainingHp;
	}

	damageAmount = 0;
	if (g_curCraft->componentHp[componentIdx] != 0) {
		return damageAmount;
	}

	relatedObjIdx = objIdx;

	{
		if (ModelMesh_GetObjectTypeMeshType(g_objectTable[relatedObjIdx].objectType, componentIdx) ==
			MESH_ShieldGenerator) {
			int liveShieldGeneratorCount;
			int meshCount;
			int meshIdx;

			liveShieldGeneratorCount = 0;
			meshCount = ModelMesh_GetObjectTypeMeshCount(g_objectTable[relatedObjIdx].objectType);
			for (meshIdx = 0; meshIdx < meshCount; ++meshIdx) {
				if (meshIdx != componentIdx &&
					ModelMesh_GetObjectTypeMeshType(g_objectTable[relatedObjIdx].objectType, meshIdx) ==
						MESH_ShieldGenerator &&
					g_curCraft->componentHp[meshIdx] != 0) {
					++liveShieldGeneratorCount;
				}
			}
			if (liveShieldGeneratorCount == 0) {
				g_curCraft->shieldRear = 0;
				g_curCraft->shieldFront = 0;
			}
		}

		if (g_objectTable[relatedObjIdx].objectType == OBJ_ImperialResearchCenter &&
			ModelMesh_GetObjectTypeMeshType(OBJ_ImperialResearchCenter, componentIdx) ==
				MESH_EnergyGenerator) {
			g_curCraft->shieldFront = 0;
			damageAmount = (unsigned int)(g_curCraft->hullMax - g_curCraft->hullDamage +
										  16 * g_curCraft->componentHp[componentIdx]);
		}

		if (!ModelMesh_IsObjectTypeMeshDamageable(g_objectTable[relatedObjIdx].objectType, componentIdx)) {
			return damageAmount;
		}

		g_curCraft->componentState[componentIdx] = 4;
		for (playerIdx = 0; playerIdx < 8; ++playerIdx) {
			PlayerData* player;

			player = &g_players[playerIdx];
			if (player->connectedFlag != 0 && objIdx == (uint16_t)player->currentTargetObjectIdx &&
				componentIdx == (uint16_t)player->selectedTargetComponent) {
				MeshType oldMeshType;
				int meshCount;

				oldMeshType = ModelMesh_GetObjectTypeMeshType(g_objectTable[relatedObjIdx].objectType,
															  player->selectedTargetComponent);
				meshCount = ModelMesh_GetObjectTypeMeshCount(g_objectTable[relatedObjIdx].objectType);

				do {
					++player->selectedTargetComponent;
					if ((uint16_t)player->selectedTargetComponent >= meshCount) {
						player->selectedTargetComponent = 0;
					}

					if (g_curCraft->componentState[(uint16_t)player->selectedTargetComponent] == 0 &&
						Craft_IsSelectableDamageComponentMesh(g_objectTable[relatedObjIdx].objectType,
															  (uint16_t)player->selectedTargetComponent) &&
						ModelMesh_GetObjectTypeMeshType(g_objectTable[relatedObjIdx].objectType,
														(uint16_t)player->selectedTargetComponent) ==
							oldMeshType) {
						break;
					}
				} while ((uint16_t)player->selectedTargetComponent != componentIdx);

				if ((uint16_t)player->selectedTargetComponent == componentIdx) {
					do {
						++player->selectedTargetComponent;
						if ((uint16_t)player->selectedTargetComponent >= meshCount) {
							player->selectedTargetComponent = 0;
						}

						if (g_curCraft->componentState[(uint16_t)player->selectedTargetComponent] == 0 &&
							Craft_IsSelectableDamageComponentMesh(
								g_objectTable[relatedObjIdx].objectType,
								(uint16_t)player->selectedTargetComponent)) {
							break;
						}
					} while ((uint16_t)player->selectedTargetComponent != componentIdx);
				}
			}
		}

		{
			uint16_t explosionObjIdx;
#ifdef XWA_MODERN
			XwaExplosionRecord modernRecord;
			XwaExplosionRecord* record;

			/* The component's explosion: its record, or without a slot, an unplaced explosion. The centre is
			   in the model's axes. */
			XwaEffectRecords_InitRecord(&modernRecord, XWA_EFFECT_CAUSE_COMPONENT_DESTROYED);
			XwaEffectRecords_SetSource(&modernRecord, relatedObjIdx);
			modernRecord.weapon_type = XwaEffectRecords_DamageWeapon();
			modernRecord.component = componentIdx;
			modernRecord.model_type = g_objectTable[relatedObjIdx].objectType;
			modernRecord.source_length =
				ModelMesh_GetComponentMaxExtent(g_objectTable[relatedObjIdx].objectType, componentIdx);
			modernRecord.local_position[0] =
				(float)ModelMesh_GetCenterX(g_objectTable[relatedObjIdx].objectType, componentIdx);
			modernRecord.local_position[1] =
				(float)ModelMesh_GetCenterY(g_objectTable[relatedObjIdx].objectType, componentIdx);
			modernRecord.local_position[2] =
				(float)ModelMesh_GetCenterZ(g_objectTable[relatedObjIdx].objectType, componentIdx);
			modernRecord.flags |= XWA_EXPLOSION_RECORD_HAS_POINT;
			record = &modernRecord;
#endif

			explosionObjIdx = Object_AllocSlotForGenus(GENUS_Explosion);
#ifdef XWA_MODERN
			if (explosionObjIdx == 0xffffu) {
				XwaEffectRecords_AddUnplacedOnSource(&modernRecord);
			}
#endif
			if (explosionObjIdx != 0xffffu) {
				int centerY;
				int centerX;
				int sfxSlot;

				g_objectTable[explosionObjIdx].world_x = g_objectTable[relatedObjIdx].world_x;
				g_objectTable[explosionObjIdx].world_y = g_objectTable[relatedObjIdx].world_y;
				g_objectTable[explosionObjIdx].world_z = g_objectTable[relatedObjIdx].world_z;

				centerX = ModelMesh_GetCenterX(g_objectTable[relatedObjIdx].objectType, componentIdx);
				centerY = ModelMesh_GetCenterY(g_objectTable[relatedObjIdx].objectType, componentIdx);
				g_rotatedY = ModelMesh_GetCenterZ(g_objectTable[relatedObjIdx].objectType, componentIdx);
				g_rotatedX = centerX;
				g_rotatedZ = -centerY;
				pai_RotateLocalVectorToWorldScratch(&g_objectTable[relatedObjIdx], centerX, g_rotatedY,
													-centerY);
				g_objectTable[explosionObjIdx].world_x += g_rotatedX;
				g_objectTable[explosionObjIdx].world_y += g_rotatedY;
				g_objectTable[explosionObjIdx].world_z += g_rotatedZ;

				g_objectTable[explosionObjIdx].objectType =
					(ObjectTypeId)(OBJ_ExplosionTextureGroup2001 + (GameRand() & 3u));
				g_objectTable[explosionObjIdx].genusId = GENUS_Explosion;
				g_objectTable[explosionObjIdx].mobj->state = 5;
				g_objectTable[explosionObjIdx].typeSpecificByte[0] = 1;
				g_objectTable[explosionObjIdx].mobj->framesAlive = 0;
				g_objectTable[explosionObjIdx].mobj->lifetimeTimer = 0;
				g_objectTable[explosionObjIdx].mobj->sourceObjIdx = -1;
				g_objectTable[explosionObjIdx].mobj->speed = g_objectTable[relatedObjIdx].mobj->speed;
				g_objectTable[explosionObjIdx].pitch = g_objectTable[relatedObjIdx].pitch;
				g_objectTable[explosionObjIdx].yaw = g_objectTable[relatedObjIdx].yaw;
				g_objectTable[explosionObjIdx].roll = 0;
				g_objectTable[explosionObjIdx].angleD = 0;
				g_objectTable[explosionObjIdx].mobj->orientMatrixDirty = 1;
				g_objectTable[explosionObjIdx].mobj->moveVectorDirty = 1;
				sfxSlot = fsfx_PickRandomSmallExplosionSfx();
#ifdef XWA_MODERN
				sfxSlot = XwaCraftSounds_Explosion(explosionObjIdx, sfxSlot);
#endif
				fsfx_PlaySound(sfxSlot, explosionObjIdx, (unsigned int)g_localPlayer);
				ForceFeedback_PlayProximityEffectForObject(1, explosionObjIdx);
				g_objectTable[explosionObjIdx].mobj->instanceExtent =
					ModelMesh_GetComponentMaxExtent(g_objectTable[relatedObjIdx].objectType, componentIdx);
#ifdef XWA_MODERN
				record = XwaEffectRecords_SetExplosion(explosionObjIdx, &modernRecord);
				if (record == NULL) {
					record = &modernRecord;
				}
#endif

				if (g_useHardware3D) {
					int minX;
					int minY;
					int maxX;
					int maxY;

					g_savedCollisionSegmentStartWorldY = g_collisionSegmentStartWorldY;
					g_savedCollisionSegmentStartWorldX = g_collisionSegmentStartWorldX;
					g_savedCollisionSegmentStartWorldZ = g_collisionSegmentStartWorldZ;
					g_savedCollisionProbeWorldY = g_collisionProbeWorldY;
					g_savedCollisionProbeWorldX = g_collisionProbeWorldX;
					g_savedCollisionProbeWorldZ = g_collisionProbeWorldZ;
					g_savedCollisionSweepStartY = g_collisionSweepStartY;
					g_savedCollisionSweepStartX = g_collisionSweepStartX;
					g_savedCollisionSweepStartZ = g_collisionSweepStartZ;
					g_savedCollisionSweepEndY = g_collisionSweepEndY;
					g_savedCollisionSweepEndX = g_collisionSweepEndX;
					g_savedCollisionSweepEndZ = g_collisionSweepEndZ;
					g_savedCollisionHitOffsetY = g_collisionHitOffsetY;
					g_savedCollisionHitOffsetX = g_collisionHitOffsetX;
					g_savedCollisionHitOffsetZ = g_collisionHitOffsetZ;

					minX = ModelMesh_GetBoundsMinX(g_objectTable[relatedObjIdx].objectType, componentIdx);
					minY = ModelMesh_GetBoundsMinY(g_objectTable[relatedObjIdx].objectType, componentIdx);
					g_rotatedY =
						ModelMesh_GetBoundsMinZ(g_objectTable[relatedObjIdx].objectType, componentIdx);
					g_rotatedX = minX;
					g_rotatedZ = -minY;
					pai_RotateLocalVectorToWorldScratch(&g_objectTable[relatedObjIdx], minX, g_rotatedY,
														-minY);
					g_collisionSegmentStartWorldX = g_rotatedX + g_objectTable[relatedObjIdx].world_x;
					g_collisionSegmentStartWorldY = g_rotatedY + g_objectTable[relatedObjIdx].world_y;
					g_collisionSegmentStartWorldZ = g_rotatedZ + g_objectTable[relatedObjIdx].world_z;

					maxX = ModelMesh_GetBoundsMaxX(g_objectTable[relatedObjIdx].objectType, componentIdx);
					maxY = ModelMesh_GetBoundsMaxY(g_objectTable[relatedObjIdx].objectType, componentIdx);
					g_rotatedY =
						ModelMesh_GetBoundsMaxZ(g_objectTable[relatedObjIdx].objectType, componentIdx);
					g_rotatedX = maxX;
					g_rotatedZ = -maxY;
					pai_RotateLocalVectorToWorldScratch(&g_objectTable[relatedObjIdx], maxX, g_rotatedY,
														-maxY);
					g_collisionProbeWorldX = g_rotatedX + g_objectTable[relatedObjIdx].world_x;
					g_collisionProbeWorldY = g_rotatedY + g_objectTable[relatedObjIdx].world_y;
					g_collisionProbeWorldZ = g_rotatedZ + g_objectTable[relatedObjIdx].world_z;

					if (collide_CheckSweptModelCollision(objIdx, objIdx) > 0) {
						float maxBoundsSize;

						maxBoundsSize = (float)ModelMesh_GetBoundsSizeX(
							g_objectTable[relatedObjIdx].objectType, componentIdx);
						if ((float)ModelMesh_GetBoundsSizeY(g_objectTable[relatedObjIdx].objectType,
															componentIdx) < maxBoundsSize) {
							maxBoundsSize = (float)ModelMesh_GetBoundsSizeX(
								g_objectTable[relatedObjIdx].objectType, componentIdx);
						} else {
							maxBoundsSize = (float)ModelMesh_GetBoundsSizeY(
								g_objectTable[relatedObjIdx].objectType, componentIdx);
						}
						if ((float)ModelMesh_GetBoundsSizeZ(g_objectTable[relatedObjIdx].objectType,
															componentIdx) < maxBoundsSize) {
							maxBoundsSize = (float)ModelMesh_GetBoundsSizeX(
								g_objectTable[relatedObjIdx].objectType, componentIdx);
							if ((float)ModelMesh_GetBoundsSizeY(g_objectTable[relatedObjIdx].objectType,
																componentIdx) < maxBoundsSize) {
								maxBoundsSize = (float)ModelMesh_GetBoundsSizeX(
									g_objectTable[relatedObjIdx].objectType, componentIdx);
							} else {
								maxBoundsSize = (float)ModelMesh_GetBoundsSizeY(
									g_objectTable[relatedObjIdx].objectType, componentIdx);
							}
						} else {
							maxBoundsSize = (float)ModelMesh_GetBoundsSizeZ(
								g_objectTable[relatedObjIdx].objectType, componentIdx);
						}

#ifdef XWA_MODERN
						/* The swept test found the component's surface: the explosion's point and normal,
						   before the classic code tests whether the craft was drawn. */
						XwaEffectRecords_SetPointFromHit(record);
#endif
						if (g_objRenderState[relatedObjIdx].drawnThisFrame) {
							ParticleEffect* effect;

							Particle_AttachEffectToObject(11, objIdx, &g_glowMarkPlaneScratch.center,
														  g_glowMarkScratchNormalVec);
							effect = Particle_AttachEffectToObject(8, objIdx, &g_glowMarkPlaneScratch.center,
																   g_glowMarkScratchNormalVec);
							if (effect != NULL) {
								effect->yawRandomRad = 0.52359873f;
								effect->pitchRandomRad = 0.52359873f;
							}
						}

						maxBoundsSize = maxBoundsSize * 0.75f;
						GlowMark_QueueRequest(objIdx, objIdx, OBJ_BlastMarkTextureGroup3050, maxBoundsSize,
											  maxBoundsSize);
					}

					g_collisionSegmentStartWorldX = g_savedCollisionSegmentStartWorldX;
					g_collisionSegmentStartWorldY = g_savedCollisionSegmentStartWorldY;
					g_collisionSegmentStartWorldZ = g_savedCollisionSegmentStartWorldZ;
					g_collisionProbeWorldX = g_savedCollisionProbeWorldX;
					g_collisionProbeWorldY = g_savedCollisionProbeWorldY;
					g_collisionProbeWorldZ = g_savedCollisionProbeWorldZ;
					g_collisionSweepStartX = g_savedCollisionSweepStartX;
					g_collisionSweepStartY = g_savedCollisionSweepStartY;
					g_collisionSweepStartZ = g_savedCollisionSweepStartZ;
					g_collisionSweepEndX = g_savedCollisionSweepEndX;
					g_collisionSweepEndY = g_savedCollisionSweepEndY;
					g_collisionSweepEndZ = g_savedCollisionSweepEndZ;
					g_collisionHitOffsetX = g_savedCollisionHitOffsetX;
					g_collisionHitOffsetY = g_savedCollisionHitOffsetY;
					g_collisionHitOffsetZ = g_savedCollisionHitOffsetZ;
				}
			}
		}
	}

	if (sourceObjIdx != g_players[g_localPlayer].objectIndex) {
		return damageAmount;
	}

	switch (ModelMesh_GetObjectTypeMeshType(g_objectTable[relatedObjIdx].objectType, componentIdx)) {
		case MESH_ShieldGenerator:
			fsfx_speakorderack(g_localPlayer, -1, 40, 3, relatedObjIdx, 0xffffu);
			break;

		case MESH_GunTurret:
		case MESH_SmallGun:
		case MESH_RotaryGunTurret:
			fsfx_speakorderack(g_localPlayer, -1, 40, 2, relatedObjIdx, 0x4000u);
			break;

		case MESH_Launcher:
		case MESH_RotaryLauncher:
			fsfx_speakorderack(g_localPlayer, -1, 40, 1, relatedObjIdx, 0xffffu);
			break;

		case MESH_CommunicationSystem:
		case MESH_BeamSystem:
		case MESH_RotaryCommSystem:
		case MESH_RotaryBeamSystem:
			fsfx_speakorderack(g_localPlayer, -1, 40, 4, relatedObjIdx, 0xffffu);
			break;

		default:
			break;
	}

	return damageAmount;
}

// FUNCTION: XWA 0x4E0E10
unsigned int Craft_DamageNearestEngineEmitterForMesh(uint16_t objIdx, int16_t componentId,
													 unsigned int damage) {
	ModelDefIndex modelIndex;
	float nearestDistSq;
	int emitterIdx;
	int meshIdx;
	int selectedEmitter;
	uint16_t engineGlowCount;

	selectedEmitter = -1;
	modelIndex = GetModelDefIndexFromType(g_objectTable[objIdx].objectType);
	nearestDistSq = g_engineEmitterNearestDistSqInit;
	meshIdx = componentId;
	meshIdx += 0xffff;
	engineGlowCount = g_modelDefs[modelIndex].engineGlowCount;

	for (emitterIdx = 0; emitterIdx < engineGlowCount; ++emitterIdx) {
		if (g_curCraft->engineEmitterHealth[emitterIdx] != 0 &&
			(uint16_t)g_modelDefs[modelIndex].engineGlowMeshIdx[emitterIdx] == (uint16_t)meshIdx) {
			OptEngineGlow* glow;
			float distSq;
			float radius;

			glow = g_modelDefs[modelIndex].engineGlows[emitterIdx];
			distSq = (g_glowMarkPlaneScratch.center.x - glow->position.x) *
					 (g_glowMarkPlaneScratch.center.x - glow->position.x);
			distSq += (g_glowMarkPlaneScratch.center.y - glow->position.y) *
					  (g_glowMarkPlaneScratch.center.y - glow->position.y);
			distSq += (g_glowMarkPlaneScratch.center.z - glow->position.z) *
					  (g_glowMarkPlaneScratch.center.z - glow->position.z);
			if (distSq < nearestDistSq) {
				radius = (double)glow->dimensions.z < ((double)glow->dimensions.x > (double)glow->dimensions.y
														   ? glow->dimensions.x
														   : glow->dimensions.y)
							 ? ((double)glow->dimensions.x > (double)glow->dimensions.y ? glow->dimensions.x
																						: glow->dimensions.y)
							 : glow->dimensions.z;
				if (distSq < radius * radius) {
					nearestDistSq = distSq;
					selectedEmitter = emitterIdx;
				}
			}
		}
	}

	if ((uint16_t)selectedEmitter != 0xffffu) {
		return Craft_ApplyEngineEmitterDamage(objIdx, (uint16_t)selectedEmitter, damage);
	}
	return damage;
}

// FUNCTION: XWA 0x4E0FA0
unsigned int Craft_ApplyEngineEmitterDamage(uint16_t objIdx, uint16_t engineEmitterIdx, unsigned int damage) {
	uint8_t* health;
	unsigned int remainingDamage;
	unsigned int scaledHealth;

	health = &g_curCraft->engineEmitterHealth[engineEmitterIdx];
	if (*health == 0 || *health == 0xffu) {
		return damage;
	}

	remainingDamage = damage;
	if (remainingDamage == 0) {
		remainingDamage = 1;
	}

	scaledHealth = 16u * (unsigned int)*health;
	if (scaledHealth <= remainingDamage) {
		unsigned int destroyedCount;
		unsigned int engineGlowCount;
		unsigned int glowIndex;

		destroyedCount = 0;
		remainingDamage -= scaledHealth;
		*health = (uint8_t)destroyedCount;
		engineGlowCount = g_modelDefs[g_curCraft->modelDefIndex].engineGlowCount;
		for (glowIndex = 0; glowIndex < engineGlowCount; ++glowIndex) {
			if (g_curCraft->engineEmitterHealth[glowIndex] == 0) {
				++destroyedCount;
			}
		}

		g_curCraft->engineOutputScale =
			(uint16_t)(int)((g_engineWashFullIntensity - (float)destroyedCount / (float)engineGlowCount) *
							g_engineOutputScaleMax);
		if (g_useHardware3D) {
			GlowMark_CreateEngineKnockoutBlastMark(objIdx, engineEmitterIdx);
		}
	} else {
		int newHealth;

		newHealth = (int)(scaledHealth - remainingDamage) >> 4;
		if (newHealth == 0) {
			newHealth = 1;
		}
		*health = (uint8_t)newHealth;
		remainingDamage = 0;
	}

	return remainingDamage;
}

// FUNCTION: XWA 0x4E10B0
// Spawn main-hull explosion effects for a craft and apply nearby damage/SFX. Collects
// up to 16 MESH_MainHull meshes: forced mode explodes the first hull mesh (and applies
// proximity damage from the craft's own damage value); otherwise it randomly picks a
// still-intact hull mesh and attaches an explosion + particle effect. Only fires on a
// 1-in-~4 random roll unless forced. genus 18 objects skip the proximity damage.
void Craft_SpawnMainHullExplosionEffects(uint16_t sourceObjIdx, uint16_t forceAtFirstHullMesh) {
	uint16_t result;
	uint16_t objectType;
	uint16_t genusId;
	int meshCount;
	uint8_t hullMeshes[16];
	uint16_t hullMeshCount;
	uint16_t meshIdx;

	result = GameRand();
	if (result >= 0x1FFFu && !forceAtFirstHullMesh)
		return;

	g_curCraft = g_objectTable[sourceObjIdx].mobj->pCraft;
	objectType = g_objectTable[sourceObjIdx].objectType;
	genusId = g_objectTable[sourceObjIdx].genusId;
	if (g_objectTable[sourceObjIdx].mobj->orientMatrixDirty)
		FVIEW_SetObjectTransform(g_objectTable[sourceObjIdx].roll, g_objectTable[sourceObjIdx].pitch,
								 g_objectTable[sourceObjIdx].yaw, g_objectTable[sourceObjIdx].angleD,
								 &g_objectTable[sourceObjIdx]);

	meshCount = ModelMesh_GetObjectTypeMeshCount(objectType);
	hullMeshCount = 0;
	for (meshIdx = 0; meshIdx < meshCount; ++meshIdx) {
		if (ModelMesh_GetObjectTypeMeshType((uint16_t)objectType, meshIdx) == MESH_MainHull) {
			hullMeshes[hullMeshCount++] = (uint8_t)meshIdx;
		}
		if (hullMeshCount == 16)
			break;
	}
	if (!hullMeshCount) {
		hullMeshes[0] = 0;
		hullMeshCount = 1;
	}

	if (forceAtFirstHullMesh) {
		unsigned int explosionIdx = Craft_SpawnExplosionObjectAtMesh(
			sourceObjIdx, hullMeshes[0], g_objectTypes[(uint16_t)objectType].maxBoundsExtent >> 4, 0);
		fsfx_PlaySound(24, sourceObjIdx, g_localPlayer);
		if (explosionIdx != 0xFFFF && genusId != 18) {
			if (g_objectTable[sourceObjIdx].objectType == OBJ_XiytiarTransport) {
				collide_ApplyDefaultProximityDamage(explosionIdx, 0x3E8u, sourceObjIdx);
				return;
			}
			collide_ApplyDefaultProximityDamage(explosionIdx, g_objectTable[sourceObjIdx].mobj->damageAmount,
												sourceObjIdx);
		}
		return;
	}

	result = hullMeshes[(uint16_t)((uint16_t)GameRand() % hullMeshCount)];
	if (g_curCraft->componentHp[result]) {
		result = (uint16_t)Craft_SpawnExplosionObjectAtMesh(
			sourceObjIdx, result, g_objectTypes[(uint16_t)objectType].maxBoundsExtent >> 4, 1);
		if (result != 0xFFFF && genusId != 18) {
			collide_ApplyDefaultProximityDamage(result, 0x7D0u, sourceObjIdx);
#ifdef XWA_MODERN
			fsfx_PlaySound(XwaCraftSounds_Explosion(result, fsfx_PickRandomSmallExplosionSfx()), result,
						   g_localPlayer);
#else
			fsfx_PlaySound(fsfx_PickRandomSmallExplosionSfx(), result, g_localPlayer);
#endif
			ForceFeedback_PlayProximityEffectForObject(1, result);
		}
	}
}

// FUNCTION: XWA 0x4E12E0
unsigned int Craft_SpawnExplosionObjectAtMesh(uint16_t sourceObjIdx, uint16_t meshIdx, int instanceExtent,
											  int useRandomVertex) {
	ObjectRecord* sourceObj;
	ObjectTypeId sourceObjectType;
	Vec3f* vertices;
	int vertexCount;
	int selectedVertexIdx;
	int objectType;
	int localX;
	int localY;
	int localZ;
	uint16_t explosionObjIdx;
#ifdef XWA_MODERN
	XwaExplosionRecord modernRecord;
#endif

	vertices = NULL;
	sourceObj = &g_objectTable[sourceObjIdx];
	sourceObjectType = sourceObj->objectType;
	objectType = (uint16_t)sourceObjectType;
	selectedVertexIdx = useRandomVertex;

	if (!useRandomVertex) {
		localX = ModelMesh_GetCenterX(objectType, meshIdx);
		localY = ModelMesh_GetCenterY((uint16_t)sourceObjectType, meshIdx);
		localZ = ModelMesh_GetCenterZ(objectType, meshIdx);
	} else {
		ModelMesh_GetVerticesData(objectType, meshIdx, &vertices, &vertexCount);
		if (vertices == NULL) {
			return 0xffff;
		}
		selectedVertexIdx = (uint16_t)GameRand() % vertexCount;
		localX = (int)vertices[(uint16_t)selectedVertexIdx].x;
		localY = (int)vertices[(uint16_t)selectedVertexIdx].y;
		localZ = (int)vertices[(uint16_t)selectedVertexIdx].z;
	}

	pai_RotateLocalVectorToWorldScratch(sourceObj, localX, localZ, -localY);
#ifdef XWA_MODERN
	/* The hull explosion's record: the vertex, or the mesh's centre, and the vertex's normal, which draws no
	   random number. localX is overwritten below. */
	XwaEffectRecords_InitRecord(&modernRecord, XWA_EFFECT_CAUSE_HULL_EXPLOSION);
	XwaEffectRecords_SetSource(&modernRecord, sourceObjIdx);
	modernRecord.component = meshIdx;
	modernRecord.model_type = modernRecord.source_type;
	modernRecord.local_position[0] = (float)localX;
	modernRecord.local_position[1] = (float)localY;
	modernRecord.local_position[2] = (float)localZ;
	modernRecord.flags |= XWA_EXPLOSION_RECORD_HAS_POINT;
	if (!useRandomVertex) {
		/* Only the explosion forced at the end of a dying ship takes the mesh's centre. */
		modernRecord.flags |= XWA_EXPLOSION_RECORD_FINAL;
	} else {
		Vec3f* modernNormals = NULL;

		ModelMesh_GetVertexNormalsData(objectType, meshIdx, &modernNormals);
		if (modernNormals != NULL) {
			const Vec3f* n = &modernNormals[(uint16_t)selectedVertexIdx];
			const double length = sqrt((double)n->x * n->x + (double)n->y * n->y + (double)n->z * n->z);

			if (length > 0.0) {
				modernRecord.normal[0] = (float)(n->x / length);
				modernRecord.normal[1] = (float)(n->y / length);
				modernRecord.normal[2] = (float)(n->z / length);
				modernRecord.flags |= XWA_EXPLOSION_RECORD_HAS_NORMAL;
			}
		}
	}
#endif
	explosionObjIdx = Object_AllocSlotForGenus(GENUS_Explosion);
	if (explosionObjIdx == 0xffffu) {
#ifdef XWA_MODERN
		XwaEffectRecords_AddUnplaced(&modernRecord, sourceObj->world_x + g_rotatedX,
									 sourceObj->world_y + g_rotatedY, sourceObj->world_z + g_rotatedZ);
#endif
		return 0xffff;
	}

	localX = explosionObjIdx;
	g_objectTable[localX].world_x = sourceObj->world_x + g_rotatedX;
	g_objectTable[localX].world_y = sourceObj->world_y + g_rotatedY;
	g_objectTable[localX].world_z = sourceObj->world_z + g_rotatedZ;
	if ((uint16_t)selectedVertexIdx == 0u) {
		g_objectTable[localX].objectType = (ObjectTypeId)(OBJ_ExplosionTextureGroup2002 + (GameRand() & 3u));
	} else {
		g_objectTable[localX].objectType = (ObjectTypeId)(OBJ_ExplosionTextureGroup2000 + (GameRand() & 3u));
	}
	g_objectTable[localX].genusId = GENUS_Explosion;
	g_objectTable[localX].mobj->state = 5;
	g_objectTable[localX].typeSpecificByte[0] = 1;
	g_objectTable[localX].mobj->framesAlive = 0;
	g_objectTable[localX].mobj->lifetimeTimer = 0;
	g_objectTable[localX].mobj->instanceExtent = instanceExtent;
	g_objectTable[localX].mobj->speed = 0;
	g_objectTable[localX].mobj->sourceObjIdx = (int16_t)sourceObjIdx;
	g_objectTable[localX].pitch = 0;
	g_objectTable[localX].yaw = 0;
	g_objectTable[localX].roll = 0;
	g_objectTable[localX].angleD = 0;
	g_objectTable[localX].mobj->rollImpulseRate = 0;
	g_objectTable[localX].mobj->spinRate = 0;
	g_objectTable[localX].mobj->spinRateFrac = 0;
	g_objectTable[localX].mobj->velocityOverrideActive = 0;
	g_objectTable[localX].mobj->spinAngleQ16 = 0;
	g_objectTable[localX].mobj->orientMatrixDirty = 1;
	g_objectTable[localX].mobj->moveVectorDirty = 1;
#ifdef XWA_MODERN
	(void)XwaEffectRecords_SetExplosion(explosionObjIdx, &modernRecord);
#endif

	if (g_useHardware3D && g_flightSideEffectsEnabled && g_objRenderState[localX].drawnThisFrame) {
		uint16_t particleRand;
		Vec3f localOffset;
		Vec3f direction;

		particleRand = GameRand2();
		if (vertices == NULL) {
			ModelMesh_GetVerticesData(objectType, meshIdx, &vertices, &vertexCount);
			if (vertices == NULL) {
				return 4095;
			}
			selectedVertexIdx = (uint16_t)GameRand2() % vertexCount;
		}

		localOffset.x = vertices[(uint16_t)selectedVertexIdx].x;
		localOffset.y = vertices[(uint16_t)selectedVertexIdx].y;
		localOffset.z = vertices[(uint16_t)selectedVertexIdx].z;
		if (particleRand < 0x6000u) {
			Vec3f* normals;

			normals = NULL;
			ModelMesh_GetVertexNormalsData(objectType, meshIdx, &normals);
			if (normals != NULL) {
				direction.x = normals[(uint16_t)selectedVertexIdx].x;
				direction.y = normals[(uint16_t)selectedVertexIdx].y;
				direction.z = normals[(uint16_t)selectedVertexIdx].z;
			} else {
				float invLength;

				invLength = 1.0f / (float)sqrt((double)(localOffset.x * localOffset.x +
														localOffset.y * localOffset.y +
														localOffset.z * localOffset.z));
				direction.x = invLength * localOffset.x;
				direction.y = invLength * localOffset.y;
				direction.z = invLength * localOffset.z;
			}

			if (particleRand < 0x1000u) {
				Particle_AttachEffectToObject(8, sourceObjIdx, &localOffset, &direction);
			} else {
				Particle_AttachEffectToObject(5, sourceObjIdx, &localOffset, &direction);
			}
		} else if (particleRand < 0xa000u) {
			direction.x = 0.0f;
			direction.y = 1.0f;
			direction.z = 0.0f;
			Particle_AttachEffectToObject(0, sourceObjIdx, &localOffset, &direction);
		}
	}

	return explosionObjIdx;
}

// FUNCTION: XWA 0x4E1760
void laser_firewarheadlauncher(unsigned int ownerObjIdx, uint16_t launcherIdx, uint16_t targetRef) {
	ModelDefIndex modelIndex;
	ObjectRecord* ownerObj;
	uint16_t meshIdx;
	uint8_t hardpointIdx;
	int launchX;
	int launchY;
	int launchZ;
	int targetX;
	int targetY;
	int targetZ;
	int dx;
	int dy;
	int dz;
	uint16_t projectileType;
	uint16_t yaw;
	int16_t pitch;
	uint16_t projectileObjIdx;
	MobileObject* projectileMobj;

	if (g_curCraft->workingSubsystems == 0) {
		return;
	}

	if (g_objectTable[targetRef].objectType == OBJ_None) {
		g_curCraft->warheadData[launcherIdx].turretTargetObjIdx = -1;
		return;
	}

	modelIndex = g_curCraft->modelDefIndex;
	ownerObj = &g_objectTable[(uint16_t)ownerObjIdx];

	if (!(g_objectTypes[ownerObj->objectType].flags & OBJECT_TYPE_FLAG_FLOAT_HARDPOINT_WEAPONS)) {
		meshIdx = g_modelDefs[modelIndex].weaponHardpoints[launcherIdx].meshIdx;
		hardpointIdx = g_modelDefs[modelIndex].weaponHardpoints[launcherIdx].alternateMeshHardpointIdx;
		if (g_curCraft->componentHp[meshIdx] == 0) {
			return;
		}
	}

#ifdef XWA_MODERN
	if (g_curCraft->beamEffectAccum[2] >=
		(XwaMissionSettings_OneJammingBeamStopsTurrets() ? 0xffffu : 0x28000u)) {
#else
	if (g_curCraft->beamEffectAccum[2] >= 0x28000u) {
#endif
		return;
	}
	if (g_curCraft->beamEffectAccum[2] >= 0x18000u) {
		if (g_missionElapsedClock.subsecondTicks < 118) {
			g_curCraft->warheadData[launcherIdx].turretRotBucket =
				(int16_t)(g_curCraft->warheadData[launcherIdx].turretRotBucket + (uint16_t)g_elapsedTicks);
			return;
		}
#ifdef XWA_MODERN
		if (XwaModernFlightTiming_IsHighRate() && !XwaModernFlightTiming_IsLegacyCadenceDue()) {
			return;
		}
#endif
		++g_curCraft->warheadData[launcherIdx].turretRotBucket;
	} else if (g_curCraft->beamEffectAccum[2] >= 0x8000u) {
		if (g_missionElapsedClock.subsecondTicks < 118) {
			g_curCraft->warheadData[launcherIdx].turretRotBucket =
				(int16_t)(g_curCraft->warheadData[launcherIdx].turretRotBucket + (uint16_t)g_elapsedTicks);
			return;
		}
#ifdef XWA_MODERN
		if (XwaModernFlightTiming_IsHighRate() && !XwaModernFlightTiming_IsLegacyCadenceDue()) {
			return;
		}
#endif
		g_curCraft->warheadData[launcherIdx].turretRotBucket =
			(int16_t)(g_curCraft->warheadData[launcherIdx].turretRotBucket + 2);
	}
	if (g_curCraft->warheadData[launcherIdx].turretRotBucket > 0) {
		return;
	}

	{
		int ownerPlayerIdx;
		uint16_t cooldown;

		ownerPlayerIdx = ownerObj->playerOwnerIdx;
		if (ownerPlayerIdx != -1) {
			if ((g_curCraft->workingSubsystems & 0x10u) == 0) {
				return;
			}
			if (g_modelDefs[g_curCraft->modelDefIndex].weaponHardpoints[launcherIdx].z < -64) {
				uint8_t inputDisabledFlag;

				if (g_curCraft->carriedObjectIndex != 0xffffu) {
					return;
				}
				inputDisabledFlag = g_players[ownerPlayerIdx].inputDisabledFlag;
				if (inputDisabledFlag != 0 && inputDisabledFlag != 5) {
					return;
				}
			}
		}

		cooldown = g_modelDefs[modelIndex]
					   .laserGroupFireCooldownTicks[g_curCraft->warheadData[launcherIdx].weaponGroupIdx];
#ifdef XWA_MODERN
		/* A mod's weapon profile can change the fire ratio. When the craft swaps
		   its weapons for its side's weapons, the profile of the new weapon is
		   used. */
		{
			unsigned int weapon = g_curCraft->warheadData[launcherIdx].projectileTypeId;

			if (XwaCraftWeapons_SwitchByIff(g_objectTable[ownerObjIdx].objectType) == 1) {
				weapon = XwaCraftWeapons_IffWeaponType((int)ownerObjIdx, weapon);
			}
			cooldown = (uint16_t)XwaWeaponStats_Value((int)ownerObjIdx, weapon, XWA_WEAPON_STAT_FIRE_RATIO,
													  cooldown);
		}
#endif
		if (cooldown == 0) {
			cooldown = (uint16_t)(g_curCraft->warheadData[launcherIdx].weaponType != 4 ? 236u : 118u);
		}
		if (ownerPlayerIdx == -1) {
#ifdef XWA_MODERN
			/* A mod can scale the fire ratio by the flight group's rank instead of
			   the AI's skill. */
			if (XwaWeaponStats_HasFireRatioByRank()) {
				cooldown = (uint16_t)XwaWeaponStats_FireRatioByRank(ownerObjIdx, cooldown);
			} else
#endif
			{
				uint16_t skill;

				skill = pai_GetEffectiveSkillValue(g_curCraft);
				if (skill < 0x4000u) {
					cooldown = (uint16_t)(4u * cooldown);
				} else if (skill < 0x5555u) {
					cooldown = (uint16_t)(3u * cooldown);
				} else if (skill >= 0xaaaau) {
					cooldown = (uint16_t)(2u * cooldown);
				}
			}
		}
		g_curCraft->warheadData[launcherIdx].turretRotBucket = (int16_t)cooldown;
	}

	launchX = ownerObj->world_x;
	launchY = ownerObj->world_y;
	launchZ = ownerObj->world_z;
	if (g_objectTypes[ownerObj->objectType].flags & OBJECT_TYPE_FLAG_FLOAT_HARDPOINT_WEAPONS) {
		Mission_ResolveObjectOrMissionPointWorldLoc(targetRef, 0, 0, 0);
		dx = worldlocx - launchX;
		dy = worldlocy - launchY;
		dz = worldlocz - launchZ;
		if (ownerObj->mobj == NULL) {
			return;
		}
		if (ownerObj->mobj->orientMatrixDirty != 0) {
			FVIEW_calcrotatemove(ownerObj->pitch, ownerObj->yaw, ownerObj);
			FVIEW_calcrotateorient(ownerObj->roll, ownerObj->angleD, ownerObj);
		}
		{
			int sideX;
			int sideY;
			int sideZ;
			int fwdX;
			int fwdY;
			int fwdZ;
			int upX;
			int upY;
			int upZ;

			sideZ = ownerObj->mobj->cachedSideZ;
			sideY = ownerObj->mobj->cachedSideY;
			sideX = ownerObj->mobj->cachedSideX;
			g_rotatedX = Math_Dot3Q15(sideX, sideY, sideZ, dx, dy, dz);
			fwdZ = ownerObj->mobj->cachedFwdZ;
			fwdY = ownerObj->mobj->cachedFwdY;
			fwdX = ownerObj->mobj->cachedFwdX;
			g_rotatedY = -Math_Dot3Q15(fwdX, fwdY, fwdZ, dx, dy, dz);
			upZ = ownerObj->mobj->cachedUpZ;
			upY = ownerObj->mobj->cachedUpY;
			upX = ownerObj->mobj->cachedUpX;
			g_rotatedZ = Math_Dot3Q15(upX, upY, upZ, dx, dy, dz);
		}
		{
			int excludedHardpointIndices[256];
			int localSide;
			int localUp;
			int localFwd;

			localSide = 0;
			localUp = 0;
			localFwd = 0;
			meshIdx = 0xffu;
			hardpointIdx = 0xffu;

			if (g_modelDefs[modelIndex].floatHardpointCount != 0) {
				ModelFloatHardpoint* floatHardpoints;
				int excludedCount;
				int slotIdx;

				excludedCount = 0;
				for (slotIdx = 0; slotIdx < g_curCraft->laserSlotCount; ++slotIdx) {
					if (slotIdx != launcherIdx) {
						excludedHardpointIndices[excludedCount++] =
							g_curCraft->warheadData[slotIdx].lastFireHardpointIdx;
					}
				}

				floatHardpoints = FeDiskIo_GetMeshFloatHardpoint(ownerObj->objectType, 0);
#ifdef XWA_MODERN
				/* A mod can stop a gun turret mesh from firing at a target behind
				   it. */
				if (XwaMissionSettings_GunTurretHardpoints()) {
					hardpointIdx = XwaTurretHardpoints_FindNearestLive(
						ownerObj->objectType, g_rotatedX, g_rotatedY, g_rotatedZ, excludedCount,
						excludedHardpointIndices, floatHardpoints, g_curCraft);
				} else
#endif
					hardpointIdx = ModelMesh_FindNearestLiveFloatHardpoint(
						ownerObj->objectType, g_rotatedX, g_rotatedY, g_rotatedZ, excludedCount,
						excludedHardpointIndices, floatHardpoints, g_curCraft);
				if (hardpointIdx == 0xffu) {
					return;
				}

				localSide = floatHardpoints[hardpointIdx].x;
				localUp = floatHardpoints[hardpointIdx].z;
				localFwd = -floatHardpoints[hardpointIdx].negY;
				meshIdx = floatHardpoints[hardpointIdx].componentIndex;
			} else {
				uint8_t* vertexComponentMap;
				int excludedCount;
				int slotIdx;

				meshIdx = (uint16_t)ModelMesh_FindNearestLiveMainHullByBounds(
					ownerObj->objectType, g_rotatedX, g_rotatedY, g_rotatedZ, g_curCraft);
				excludedCount = 0;
				for (slotIdx = 0; slotIdx < g_curCraft->laserSlotCount; ++slotIdx) {
					if ((uint16_t)g_curCraft->warheadData[slotIdx].lastFireMeshIdx == meshIdx &&
						slotIdx != launcherIdx) {
						excludedHardpointIndices[excludedCount++] =
							g_curCraft->warheadData[slotIdx].lastFireHardpointIdx;
					}
				}

				vertexComponentMap = FeDiskIo_GetMeshVertexComponentMap(ownerObj->objectType, meshIdx);
				hardpointIdx = ModelMesh_FindNearestVertexForPoint(
					ownerObj->objectType, g_rotatedX, g_rotatedY, g_rotatedZ, meshIdx, excludedCount,
					excludedHardpointIndices, vertexComponentMap, g_curCraft);
				if (hardpointIdx == 0xffu) {
					return;
				}

				localSide = ModelMesh_GetVertexX(ownerObj->objectType, meshIdx, hardpointIdx);
				localFwd = -ModelMesh_GetVertexY(ownerObj->objectType, meshIdx, hardpointIdx);
				localUp = ModelMesh_GetVertexZ(ownerObj->objectType, meshIdx, hardpointIdx);
			}

			{
				int sideX;
				int sideY;
				int sideZ;
				int upX;
				int upY;
				int upZ;
				int fwdX;
				int fwdY;
				int fwdZ;

				fwdX = ownerObj->mobj->cachedFwdX;
				upX = ownerObj->mobj->cachedUpX;
				sideX = ownerObj->mobj->cachedSideX;
				g_rotatedX = Math_Dot3Q15(sideX, upX, fwdX, localSide, localUp, localFwd);
				upY = ownerObj->mobj->cachedUpY;
				fwdY = ownerObj->mobj->cachedFwdY;
				sideY = ownerObj->mobj->cachedSideY;
				g_rotatedY = Math_Dot3Q15(sideY, upY, fwdY, localSide, localUp, localFwd);
				fwdZ = ownerObj->mobj->cachedFwdZ;
				upZ = ownerObj->mobj->cachedUpZ;
				sideZ = ownerObj->mobj->cachedSideZ;
				g_rotatedZ = Math_Dot3Q15(sideZ, upZ, fwdZ, localSide, localUp, localFwd);
			}
		}
	} else {
		ModelHardpointCoord localSide;
		ModelHardpointCoord localUp;
		ModelHardpointCoord localFwd;

		if (hardpointIdx != 0xffu && (((uint16_t)g_missionElapsedClock.subsecondTicks & 1u) != 0)) {
			if (ownerObj->objectType == OBJ_ImperialStarDestroyer2) {
				localSide = ModelMesh_GetHardpointX(OBJ_ImperialStarDestroyer2, meshIdx, hardpointIdx) >> 1;
				localFwd = ModelMesh_GetHardpointY(ownerObj->objectType, meshIdx, hardpointIdx) >> 1;
				localUp = ModelMesh_GetHardpointZ(ownerObj->objectType, meshIdx, hardpointIdx) >> 1;
			} else {
				localSide = ModelMesh_GetHardpointX(ownerObj->objectType, meshIdx, hardpointIdx);
				localFwd = ModelMesh_GetHardpointY(ownerObj->objectType, meshIdx, hardpointIdx);
				localUp = ModelMesh_GetHardpointZ(ownerObj->objectType, meshIdx, hardpointIdx);
			}
		} else {
			localSide = g_modelDefs[modelIndex].weaponHardpoints[launcherIdx].x;
			localUp = g_modelDefs[modelIndex].weaponHardpoints[launcherIdx].z;
			localFwd = g_modelDefs[modelIndex].weaponHardpoints[launcherIdx].y;
		}

		if (ModelMesh_GetObjectTypeMeshType(ownerObj->objectType, meshIdx) == MESH_RotaryGunTurret) {
			int rotateSide;
			int rotateFwd;
			int rotateUp;

			rotateSide = localSide;
			rotateFwd = localFwd;
			rotateUp = localUp;
			g_rotatedX = rotateSide;
			g_rotatedY = rotateFwd;
			g_rotatedZ = rotateUp;
			if (ownerObj->objectType == OBJ_ImperialStarDestroyer2) {
#ifdef XWA_MODERN
				rotateSide *= 2;
				rotateFwd *= 2;
				rotateUp *= 2;
#else
				rotateSide <<= 1;
				rotateFwd <<= 1;
				rotateUp <<= 1;
#endif
				g_rotatedX = rotateSide;
				g_rotatedY = rotateFwd;
				g_rotatedZ = rotateUp;
			}
			ModelMesh_ApplyAnimatedMeshRotationToPoint((uint16_t)g_curCraft->meshRotation[meshIdx] << 8,
													   ownerObj->objectType, meshIdx, rotateSide, rotateFwd,
													   rotateUp);
			if (ownerObj->objectType == OBJ_ImperialStarDestroyer2) {
				g_rotatedX >>= 1;
				g_rotatedY >>= 1;
				g_rotatedZ >>= 1;
			}
			localSide = g_rotatedX;
			localFwd = g_rotatedY;
			localUp = g_rotatedZ;
		}

		pai_calcrotatedpoint(ownerObj, localSide, localUp, localFwd);
		if (ownerObj->objectType == OBJ_ImperialStarDestroyer2) {
#ifdef XWA_MODERN
			g_rotatedX *= 2;
			g_rotatedY *= 2;
			g_rotatedZ *= 2;
#else
			g_rotatedX <<= 1;
			g_rotatedY <<= 1;
			g_rotatedZ <<= 1;
#endif
		}
	}

	launchX += g_rotatedX;
	launchY += g_rotatedY;
	launchZ += g_rotatedZ;

	Mission_ResolveObjectOrMissionPointWorldLoc(targetRef, 0, 0, 0);
	targetX = worldlocx;
	targetY = worldlocy;
	targetZ = worldlocz;
	dx = targetX - launchX;
	dy = targetY - launchY;
	dz = targetZ - launchZ;

	{
		uint32_t rangeLimit;
		uint32_t rangeScore;

		rangeLimit = (uint32_t)g_modelDefs[modelIndex]
						 .laserGroupFireRange[g_curCraft->warheadData[launcherIdx].weaponGroupIdx];
#ifdef XWA_MODERN
		rangeLimit = (uint32_t)XwaWeaponStats_Value((int)ownerObjIdx,
													g_curCraft->warheadData[launcherIdx].projectileTypeId,
													XWA_WEAPON_STAT_RANGE, (int)rangeLimit);
#endif
		if (rangeLimit == 0) {
			rangeLimit = (g_curCraft->warheadData[launcherIdx].weaponType != 5) ? 81920u : 163840u;
		}
		rangeScore = (uint32_t)collide_roughdistance3d(dx, dy, dz);
		g_targetRangeScore = (int)rangeScore;
		if (rangeScore > rangeLimit) {
			return;
		}
		if (g_curCraft->warheadData[launcherIdx].weaponType == 5 && rangeScore < 0x4000u) {
			return;
		}
	}

	g_collisionProbeWorldY = targetY;
	g_collisionProbeWorldX = targetX;
	g_collisionSegmentStartWorldY = launchY;
	g_collisionSegmentStartWorldZ = launchZ;
	g_collisionSegmentStartWorldX = launchX;
	g_collisionProbeWorldZ = targetZ;
	g_collisionStagedModelProbe = 1;
	{
		int collisionBlocked;

		if (g_objectTypes[ownerObj->objectType].flags & OBJECT_TYPE_FLAG_FLOAT_HARDPOINT_WEAPONS) {
			g_collideSweepRejectNearStartHits = 1;
			g_collideSweepSkipSsdMeshOrdinal = meshIdx;
			collisionBlocked = collide_CheckSweptModelCollision(ownerObjIdx, ownerObjIdx);
			g_collideSweepRejectNearStartHits = 0;
		} else {
			collisionBlocked = collide_CheckSweptModelCollision(ownerObjIdx, ownerObjIdx);
		}
		g_collisionStagedModelProbe = 0;
		if (collisionBlocked != 0) {
			return;
		}
	}

	if (g_curCraft->warheadData[launcherIdx].count != 0) {
		int isIonLauncherGroup;
		int groupIdx;
		int groupsLeft;

		isIonLauncherGroup = 0;
		for (groupsLeft = 3, groupIdx = 0; groupsLeft != 0; --groupsLeft, ++groupIdx) {
			if (launcherIdx >= g_modelDefs[modelIndex].laserGroupFirstSlot[groupIdx] &&
				launcherIdx <= g_modelDefs[modelIndex].laserGroupLastSlot[groupIdx] &&
				(g_modelDefs[modelIndex].laserGroupWeaponType[groupIdx] == OBJ_WarheadLaser1 ||
				 g_modelDefs[modelIndex].laserGroupWeaponType[groupIdx] == OBJ_WarheadLaser2)) {
				isIonLauncherGroup = 1;
			}
		}
		projectileType = (uint16_t)(OBJ_LaserIon + (isIonLauncherGroup != 0));
	} else {
		uint8_t requiredIff;

		projectileType = g_curCraft->warheadData[launcherIdx].projectileTypeId;
#ifdef XWA_MODERN
		/* The craft's weapon profile can change which side the weapon
		   belongs to, and which weapon replaces it. A mod can also turn off
		   the swap to the weapon of the craft's side. */
		requiredIff = XwaCraftWeapons_SwitchByIff(ownerObj->objectType) == 0
						  ? 0xffu
						  : XwaCraftWeapons_WeaponSide((int)(ownerObj - g_objectTable), projectileType);
#else
		requiredIff = g_projectileRequiredIffByType[projectileType - OBJ_LaserRebel];
#endif
		if (requiredIff != 0xffu &&
			g_projectileRequiredIffByShooterIff[(uint8_t)ownerObj->mobj->iff] != requiredIff) {
#ifdef XWA_MODERN
			projectileType = (uint16_t)XwaCraftWeapons_OtherSideWeaponType((int)(ownerObj - g_objectTable),
																		   projectileType);
#else
			projectileType = g_projectileAlternateIffTypeByType[projectileType - OBJ_LaserRebel];
#endif
		}
	}
	if (g_objectTable[targetRef].mobj != NULL) {
		MobileObject* targetMobj;
		uint16_t leadFrames;

		targetMobj = g_objectTable[targetRef].mobj;
		if (targetMobj->speed != 0) {
			uint16_t projectileSpeed;
			uint16_t speedDenom;

			trig2_ctop(dx, dy, dz);
#ifdef XWA_MODERN
			projectileSpeed =
				(uint16_t)XwaWeaponStats_Value((int)ownerObjIdx, projectileType, XWA_WEAPON_STAT_SPEED,
											   g_projectileSpeedByType[projectileType - OBJ_LaserRebel]);
#else
			projectileSpeed = g_projectileSpeedByType[projectileType - OBJ_LaserRebel];
#endif
			speedDenom = (uint16_t)(projectileSpeed / 5 + 18 * projectileSpeed);
			speedDenom = (uint16_t)(speedDenom / (uint16_t)g_simStepScale);
			if (speedDenom == 0) {
				speedDenom = 19;
			}
			leadFrames = (uint16_t)((int)trig2_polardistance / speedDenom);
		} else {
			leadFrames = 0;
		}

		{
			uint16_t leadError;
			uint8_t groupAi;

			groupAi = g_missionFlightGroups[ownerObj->flightGroupIdx].fg.groupAI;
#ifdef XWA_MODERN
			leadError = GameRandRange(XwaRankTables_WarheadLeadError(groupAi));
#else
			leadError = GameRandRange(g_warheadLeadErrorModulusByAiLevel[groupAi]);
#endif
			if ((GameRand() & 1) != 0) {
				leadFrames = (uint16_t)(leadFrames + leadError);
			} else {
				leadFrames = (uint16_t)(leadFrames - leadError);
				if (leadFrames >= 0x8000u) {
					leadFrames = 0;
				}
			}
		}

		targetMobj = g_objectTable[targetRef].mobj;
		targetX += leadFrames * (targetX - targetMobj->prevWorldX);
		targetY += leadFrames * (targetY - targetMobj->prevWorldY);
		targetZ += leadFrames * (targetZ - targetMobj->prevWorldZ);
	}

	trig2_ctop(targetX - launchX, targetY - launchY, targetZ - launchZ);
	pitch = (int16_t)targetPitch;
	yaw = trig2_xyangle;
	{
		ObjectRecord* targetObj;
		int yawError;
		int pitchError;
#ifdef XWA_MODERN
		/* A mod's weapon profile can change the spread. An AI turret that isn't
		   precise spreads its shots like a player. */
		const unsigned int spreadMask = (unsigned int)XwaWeaponStats_Value((int)ownerObjIdx, projectileType,
																		   XWA_WEAPON_STAT_SPREAD_MASK, 0xff);
		const unsigned int halfSpreadMask = spreadMask >= 0xffu ? 0x7fu : (spreadMask + 1u) / 2u - 1u;

		targetObj = &g_objectTable[targetRef];
		if (ownerObj->playerOwnerIdx != -1 ||
			!XwaWeaponStats_Value((int)ownerObjIdx, projectileType, XWA_WEAPON_STAT_PRECISE, 1)) {
			MobileObject* targetMobj;

			targetMobj = targetObj->mobj;
			if (targetMobj != NULL && targetMobj->speed != 0) {
				yawError = (int)(GameRand() & halfSpreadMask);
				yawError += (int)(GameRand() & spreadMask);
			} else {
				yawError = (int)(GameRand() & spreadMask);
			}
			if ((uint16_t)GameRand() >= 0x8000u) {
				yawError = -yawError;
			}
			yaw = (uint16_t)(yaw + yawError);
			pitchError = (int)(GameRand() & spreadMask);
#else

		targetObj = &g_objectTable[targetRef];
		if (ownerObj->playerOwnerIdx != -1) {
			MobileObject* targetMobj;

			targetMobj = targetObj->mobj;
			if (targetMobj != NULL && targetMobj->speed != 0) {
				yawError = GameRand() & 0x7f;
				yawError += (uint8_t)GameRand();
			} else {
				yawError = (uint8_t)GameRand();
			}
			if ((uint16_t)GameRand() >= 0x8000u) {
				yawError = -yawError;
			}
			yaw = (uint16_t)(yaw + yawError);
			pitchError = (uint8_t)GameRand();
#endif
			if ((uint16_t)GameRand() >= 0x8000u) {
				pitch = (int16_t)(pitch - pitchError);
				if (((uint16_t)pitch & 0x8000u) != 0) {
					pitch = 0;
				}
			} else {
				pitch = (int16_t)(pitch + pitchError);
				if (((uint16_t)pitch & 0x8000u) != 0) {
					pitch = 0x7fff;
				}
			}
		} else if (targetObj->genusId == GENUS_PlayerProjectile ||
				   targetObj->genusId == GENUS_NpcProjectile) {
			uint16_t fireRoll;
			uint8_t groupAi;

			fireRoll = GameRand();
			groupAi = g_missionFlightGroups[ownerObj->flightGroupIdx].fg.groupAI;
#ifdef XWA_MODERN
			if (fireRoll < XwaRankTables_WarheadFireChance(groupAi)) {
#else
			if (fireRoll < g_warheadFireChanceThresholdByAiLevel[groupAi]) {
#endif
				yawError = (GameRand() & 0x3f) + 32;
				if ((uint16_t)GameRand() >= 0x8000u) {
					yawError = -yawError;
				}
				yaw = (uint16_t)(yaw + yawError);
				pitchError = GameRand() & 0x5f;
				if ((uint16_t)GameRand() >= 0x8000u) {
					pitch = (int16_t)(pitch - pitchError);
					if (((uint16_t)pitch & 0x8000u) != 0) {
						pitch = 0;
					}
				} else {
					pitch = (int16_t)(pitch + pitchError);
					if (((uint16_t)pitch & 0x8000u) != 0) {
						pitch = 0x7fff;
					}
				}
			}
		}
	}

	projectileObjIdx = Object_AllocSlotForGenus(GENUS_NpcProjectile);
	if (projectileObjIdx == 0xffffu) {
		return;
	}

	g_objectTable[projectileObjIdx].objectType = projectileType;
	g_objectTable[projectileObjIdx].genusId = GENUS_NpcProjectile;
	g_objectTable[projectileObjIdx].yaw = yaw;
	g_objectTable[projectileObjIdx].pitch = (uint16_t)pitch;
	g_objectTable[projectileObjIdx].roll = 0;
	g_objectTable[projectileObjIdx].angleD = 0;
	if (g_flightPlayerCount > 1 || g_filmRecording || g_filmPlaybackMode) {
		g_objectTable[projectileObjIdx].objectSignature = 1;
	}

	memset(g_objectTable[projectileObjIdx].mobj, 0, offsetof(MobileObject, pWarheadGuidance));
	g_objectTable[projectileObjIdx].mobj->state = 1;
	g_objectTable[projectileObjIdx].mobj->iff = ownerObj->mobj->iff;
	g_objectTable[projectileObjIdx].mobj->framesAlive = 1;
	g_objectTable[projectileObjIdx].mobj->sourceObjIdx = (int16_t)ownerObjIdx;
	g_objectTable[projectileObjIdx].mobj->sourceObjectType = ownerObj->objectType;
#ifdef XWA_MODERN
	/* A mod can set the bolt's markings from the firing craft's markings, so
	   the bolt can take the craft's colour. Without settings they are 0, as in
	   the stock game. */
	g_objectTable[projectileObjIdx].mobj->nodeSwitchIndex =
		XwaCraftWeapons_BoltMarkings(ownerObj->objectType, ownerObj->mobj->nodeSwitchIndex, projectileType);
#endif
	g_objectTable[projectileObjIdx].mobj->orientMatrixDirty = 1;
	g_objectTable[projectileObjIdx].mobj->moveVectorDirty = 1;
#ifdef XWA_MODERN
	g_objectTable[projectileObjIdx].mobj->speed =
		(uint16_t)XwaWeaponStats_Value((int)ownerObjIdx, projectileType, XWA_WEAPON_STAT_SPEED,
									   g_projectileSpeedByType[projectileType - OBJ_LaserRebel]);
	g_objectTable[projectileObjIdx].mobj->damageAmount =
		XwaWeaponStats_Value((int)ownerObjIdx, projectileType, XWA_WEAPON_STAT_POWER,
							 g_projectileDamageByType[projectileType - OBJ_LaserRebel]);
#else
	g_objectTable[projectileObjIdx].mobj->speed = g_projectileSpeedByType[projectileType - OBJ_LaserRebel];
	g_objectTable[projectileObjIdx].mobj->damageAmount =
		g_projectileDamageByType[projectileType - OBJ_LaserRebel];
#endif

	{
		uint16_t speedTicks;
		uint16_t wholeSeconds;
		uint16_t frac;

#ifdef XWA_MODERN
		speedTicks = (uint16_t)XwaWeaponStats_Value((int)ownerObjIdx, projectileType, XWA_WEAPON_STAT_SPEED,
													g_projectileSpeedByType[projectileType - OBJ_LaserRebel]);
		speedTicks = (uint16_t)(speedTicks / 5 + 18u * speedTicks);
#else
		speedTicks = (uint16_t)(g_projectileSpeedByType[projectileType - OBJ_LaserRebel] / 5 +
								18u * g_projectileSpeedByType[projectileType - OBJ_LaserRebel]);
#endif
		wholeSeconds = (uint16_t)((int)trig2_polardistance / speedTicks);
		frac = (uint16_t)((int)trig2_polardistance % speedTicks);
		frac = MATH2_divide(frac, speedTicks);
		g_objectTable[projectileObjIdx].mobj->lifetimeTimer = 236 * wholeSeconds;
		projectileMobj = g_objectTable[projectileObjIdx].mobj;
		projectileMobj->lifetimeTimer += (uint16_t)MATH2_fraction(frac, 236u);
#ifdef XWA_MODERN
		g_objectTable[projectileObjIdx].mobj->lifetimeTimer +=
			XwaWeaponStats_Value((int)ownerObjIdx, projectileType, XWA_WEAPON_STAT_DURATION_OFFSET, 59);
#else
		g_objectTable[projectileObjIdx].mobj->lifetimeTimer += 59;
#endif
		projectileMobj = g_objectTable[projectileObjIdx].mobj;
		projectileMobj->lifetimeTimer += GameRand() & 0x1f;
	}

	FVIEW_calcrotatemove(pitch, yaw, &g_objectTable[projectileObjIdx]);
	projectileMobj->prevWorldX = launchX;
	projectileMobj->prevWorldY = launchY;
	projectileMobj->prevWorldZ = launchZ;
	{
		int offsetX;
		int offsetY;
		int offsetZ;

		offsetX =
			Math_MulQ15(g_fviewMoveX_Q15, g_projectileLaunchOffsetByType[projectileType - OBJ_LaserRebel]);
		offsetY =
			Math_MulQ15(g_fviewMoveY_Q15, g_projectileLaunchOffsetByType[projectileType - OBJ_LaserRebel]);
		offsetZ =
			Math_MulQ15(g_fviewMoveZ_Q15, g_projectileLaunchOffsetByType[projectileType - OBJ_LaserRebel]);
		g_objectTable[projectileObjIdx].world_x = launchX + offsetX;
		g_objectTable[projectileObjIdx].world_y = launchY + offsetY;
		g_objectTable[projectileObjIdx].world_z = launchZ + offsetZ;
	}

	{
		WarheadGuidanceState* guidance;
		uint16_t targetSignature;

		guidance = g_objectTable[projectileObjIdx].mobj->pWarheadGuidance;
		guidance->sourcePlayerIdx = (int8_t)ownerObj->playerOwnerIdx;
		guidance->homingTier = 0;
		guidance->targetComponentIdx = 0xffffu;
		guidance->targetObjIdx = targetRef;
		if (targetRef == 0xffffu || targetRef >= 0x8000u) {
			targetSignature = 0;
		} else {
			targetSignature = g_objectTable[targetRef].objectSignature;
		}
		guidance->targetSignature = targetSignature;
		guidance->minSpeed = g_objectTable[projectileObjIdx].mobj->speed;
	}

	g_curCraft->warheadData[launcherIdx].lastFireMeshIdx = (uint8_t)meshIdx;
	g_curCraft->warheadData[launcherIdx].lastFireHardpointIdx = hardpointIdx;
	fsfx_triggerweaponsfx(projectileObjIdx, g_localPlayer);
}

// FUNCTION: XWA 0x4E28F0
// Apply engine-wash damage from sourceObjIdx to victimObjIdx when the victim lies
// inside one of the source's engine mesh plumes. Transforms the victim into the
// source's local axes, tests each MESH_Engine box with an expanding wake volume,
// scales intensity by the engine emitter's health, records the strongest player
// engine-wash source, halves damage 8x for unshielded victims, then applies it via
// the synthetic-starship-damage path of collide_damagecraft.
void collide_ApplyEngineWashDamage(int victimObjIdx, int sourceObjIdx) {
	ObjectRecord* sourceObj = &g_objectTable[sourceObjIdx];
	int sourceBoundsExtent;
	int localUp;
	int deltaX;
	int deltaY;
	int deltaZ;
	MobileObject* sm;
	int localSide, localForward;
	CraftData* sourceCraft;
	int meshIndex;
	int meshCount;

	{
		uint16_t sourceType = sourceObj->objectType;
		sourceBoundsExtent = g_objectTypes[sourceType].maxBoundsExtent;
	}
	deltaX = g_objectTable[victimObjIdx].world_x - sourceObj->world_x;
	deltaY = g_objectTable[victimObjIdx].world_y - sourceObj->world_y;
	deltaZ = g_objectTable[victimObjIdx].world_z - sourceObj->world_z;

	if (collide_roughdistance3d(deltaX, deltaY, deltaZ) > 3 * sourceBoundsExtent)
		return;
	sm = sourceObj->mobj;
	if (!sm)
		return;
	if (sm->orientMatrixDirty) {
		FVIEW_calcrotatemove(sourceObj->pitch, sourceObj->yaw, sourceObj);
		FVIEW_calcrotateorient(sourceObj->roll, sourceObj->angleD, sourceObj);
	}

	localSide = Math_Dot3Q15(sourceObj->mobj->cachedSideX, sourceObj->mobj->cachedSideY,
							 sourceObj->mobj->cachedSideZ, deltaX, deltaY, deltaZ);
	localForward = -Math_Dot3Q15(sourceObj->mobj->cachedFwdX, sourceObj->mobj->cachedFwdY,
								 sourceObj->mobj->cachedFwdZ, deltaX, deltaY, deltaZ);
	if (localForward < -sourceBoundsExtent)
		return;
	localUp = Math_Dot3Q15(sourceObj->mobj->cachedUpX, sourceObj->mobj->cachedUpY, sourceObj->mobj->cachedUpZ,
						   deltaX, deltaY, deltaZ);

	sourceCraft = sourceObj->mobj->pCraft;
	meshCount = ModelMesh_GetObjectTypeMeshCount(sourceObj->objectType);
	for (meshIndex = 0; meshIndex < meshCount; ++meshIndex) {
		MeshDescriptor* desc = ModelMesh_GetObjectTypeMeshDescriptor(sourceObj->objectType, meshIndex);
		uint16_t objType;
		int xExtent, zExtent, engineMeshExtent;
		int washLength, depthIntoWash;
		double intensity;
		ModelDefIndex modelIdx;
		int washDamage, playerOwnerIdx;
		MobileObject* vm;

		if (!desc)
			continue;
		if (desc->meshType != MESH_Engine) {
			ModelMesh_ReleaseObjectTypeMeshDescriptor(sourceObj->objectType, meshIndex);
			continue;
		}

		engineMeshExtent = (int)(desc->boxMax.y - desc->boxMin.y);
		objType = sourceObj->objectType;
		if (objType == OBJ_SuperStarDestroyer)
			engineMeshExtent >>= 6;
		xExtent = (int)(desc->boxMax.x - desc->boxMin.x);
		zExtent = (int)(desc->boxMax.z - desc->boxMin.z);
		if (objType == OBJ_SuperStarDestroyer && (float)localUp > desc->boxMax.z) {
			ModelMesh_ReleaseObjectTypeMeshDescriptor(objType, meshIndex);
			continue;
		}
		if (objType == OBJ_CalamariCruiserNew && desc->center.z < g_collideZeroFloat &&
			(float)localUp > desc->boxMax.z) {
			ModelMesh_ReleaseObjectTypeMeshDescriptor(objType, meshIndex);
			continue;
		}

		if (xExtent > engineMeshExtent)
			engineMeshExtent = xExtent;
		if (zExtent > engineMeshExtent)
			engineMeshExtent = zExtent;
		washLength = 8 * engineMeshExtent;
		if (washLength > 2 * sourceBoundsExtent)
			washLength = 2 * sourceBoundsExtent;
		if (objType == OBJ_SuperStarDestroyer) {
			depthIntoWash = localForward + (washLength >> 8) - (int)desc->boxMax.y;
		} else {
			depthIntoWash = localForward - (int)desc->boxMin.y;
		}
		if (depthIntoWash <= 0 || depthIntoWash > washLength) {
			ModelMesh_ReleaseObjectTypeMeshDescriptor(objType, meshIndex);
			continue;
		}

		{
			int offSide = localSide - (int)desc->center.x;
			int offUp = localUp - (int)desc->center.z;
			int extentExpansion;
			xExtent += xExtent >> 1;
			extentExpansion = xExtent * depthIntoWash / washLength;
			xExtent += extentExpansion;
			zExtent += zExtent >> 1;
			extentExpansion = zExtent * depthIntoWash / washLength;
			zExtent += extentExpansion;
			if (offSide < 0)
				offSide = -offSide;
			if (offUp < 0)
				offUp = -offUp;
			if (offSide > xExtent || offUp > zExtent) {
				ModelMesh_ReleaseObjectTypeMeshDescriptor(objType, meshIndex);
				continue;
			}

			ModelMesh_ReleaseObjectTypeMeshDescriptor(objType, meshIndex);
			modelIdx = GetModelDefIndexFromType(sourceObj->objectType);
			intensity = g_engineWashFullIntensity;
			if (modelIdx != (ModelDefIndex)0xFFFF) {
				unsigned int g;
				for (g = 0; g < g_modelDefs[modelIdx].engineGlowCount; ++g) {
					if (g_modelDefs[modelIdx].engineGlowMeshIdx[g] == meshIndex) {
						intensity = (double)(sourceCraft->engineEmitterHealth[g] /
											 (int)g_modelDefs[modelIdx].componentMaxHp);
						break;
					}
				}
			}
			if (intensity < g_engineWashMinimumIntensity)
				continue;

			washDamage = (washLength >> 8) *
						 (100 * (washLength - depthIntoWash) / washLength *
						  (100 * (zExtent + xExtent - offSide - offUp) / (zExtent + xExtent)) / 100) /
						 100;
		}
		if (sourceObj->objectType == OBJ_SuperStarDestroyer) {
			washDamage >>= 4;
			washDamage += washDamage >> 1;
		}
		washDamage = (int)((double)washDamage * intensity);
		if (washDamage > 64)
			washDamage = 64;

		playerOwnerIdx = g_objectTable[victimObjIdx].playerOwnerIdx;
		if (playerOwnerIdx != -1 && washDamage > g_players[playerOwnerIdx].engineWashStrength) {
			g_players[playerOwnerIdx].engineWashSourceObjIdx = (ObjectIndex)sourceObjIdx;
			g_players[playerOwnerIdx].engineWashStrength = (uint16_t)washDamage;
		}

		vm = g_objectTable[victimObjIdx].mobj;
		if (vm) {
			CraftData* vc = vm->pCraft;
			if (vc && !(vc->shieldFront + vc->shieldRear))
				washDamage >>= 3;
		}
		if (washDamage < 1)
			washDamage = 1;
		collide_damagecraft(victimObjIdx, 0xFFFFu, 0xFFFFFFFEu, washDamage, 0);
	}
}

// FUNCTION: XWA 0x4E2E40
void collide_ApplyHostileProximityWeaponDisruption(int ownerObjIdx, int hostileObjIdx) {
	ObjectRecord* hostileObj;
	CraftData* hostileCraft;
	uint16_t hostileType;
	int16_t modelIndex;
	int deltaX;
	int deltaY;
	int targetBoundsExtent;
	int localUp;
	int withinDisruptionPoint;
	int disruptionRadius;
	int localSide;
	int localFwd;
	int attachSide;
	int attachFwd;
	int attachUp;
	int deltaZ;
#ifdef XWA_MODERN
	XwaJammingRule rule;
	int hasModelRule;

	if (!XwaMissionSettings_PlayerWeaponJamming()) {
		return;
	}
#endif

	hostileObj = &g_objectTable[hostileObjIdx];
	withinDisruptionPoint = 0;
	targetBoundsExtent = g_objectTypes[(uint16_t)hostileObj->objectType].maxBoundsExtent;
	deltaX = g_objectTable[ownerObjIdx].world_x - hostileObj->world_x;
	deltaY = g_objectTable[ownerObjIdx].world_y - hostileObj->world_y;
	deltaZ = g_objectTable[ownerObjIdx].world_z - hostileObj->world_z;
	hostileObjIdx = collide_roughdistance3d(deltaX, deltaY, deltaZ);
	if (hostileObjIdx > 2 * targetBoundsExtent) {
		return;
	}

	if (hostileObj->mobj == NULL) {
		return;
	}

	hostileCraft = hostileObj->mobj->pCraft;
	if (hostileCraft == NULL) {
		return;
	}
	if (hostileCraft->workingSubsystems == 0) {
		return;
	}
	if (hostileCraft->modelDefIndex == 0xffffu) {
		return;
	}

	hostileType = hostileObj->objectType;
#ifdef XWA_MODERN
	/* The model can set its own jamming rule. The fields it doesn't set keep
	   the stock rule of the type. The tests below apply the rule in place of
	   the stock type checks. */
	hasModelRule = XwaJamming_Rule(hostileType, &rule);
	if (!rule.enabled) {
		return;
	}
#else
	if (hostileType == OBJ_ImperialResearchCenter) {
		return;
	}
#endif

	modelIndex = GetModelDefIndexFromType(hostileType);
	if ((uint16_t)modelIndex == 0xffffu) {
		return;
	}

#ifdef XWA_MODERN
	if (rule.range >= 0) {
		if (hostileObjIdx <= rule.range) {
#else
	if (hostileObj->objectType == OBJ_Factory) {
		if (hostileObjIdx <= 4096) {
#endif
		} else {
			return;
		}
	} else {

		{
			MobileObject* hostileMobj;

			hostileMobj = hostileObj->mobj;
			if (hostileMobj->orientMatrixDirty) {
				FVIEW_calcrotatemove(hostileObj->pitch, hostileObj->yaw, hostileObj);
				FVIEW_calcrotateorient(hostileObj->roll, hostileObj->angleD, hostileObj);
			}
		}

		localSide = Math_Dot3Q15(hostileObj->mobj->cachedSideX, hostileObj->mobj->cachedSideY,
								 hostileObj->mobj->cachedSideZ, deltaX, deltaY, deltaZ);
		localFwd = Math_Dot3Q15(hostileObj->mobj->cachedFwdX, hostileObj->mobj->cachedFwdY,
								hostileObj->mobj->cachedFwdZ, deltaX, deltaY, deltaZ);
		localUp = Math_Dot3Q15(hostileObj->mobj->cachedUpX, hostileObj->mobj->cachedUpY,
							   hostileObj->mobj->cachedUpZ, deltaX, deltaY, deltaZ);

		attachSide = g_modelDefs[(uint16_t)modelIndex].meshAttachData[5];
		attachUp = g_modelDefs[(uint16_t)modelIndex].meshAttachData[6];
		attachFwd = g_modelDefs[(uint16_t)modelIndex].meshAttachData[7];

#ifdef XWA_MODERN
		if (rule.direction == XWA_JAMMING_DOWN) {
			if (localUp > 0) {
				return;
			}
		}
		if (rule.direction == XWA_JAMMING_UP) {
			if (localUp < 0) {
				return;
			}
		}
		if (rule.behavior == XWA_JAMMING_RULE_NONE) {
			return;
		}

		if (rule.behavior == XWA_JAMMING_RULE_HANGAR_POINT) {
#else
		if (hostileObj->objectType == OBJ_ImperialStarDestroyer2 ||
			hostileObj->objectType == OBJ_Interdictor2 ||
			hostileObj->objectType == OBJ_VictoryStarDestroyer2) {
			if (localUp > 0) {
				return;
			}
		}

		if (hostileObj->objectType == OBJ_SuperStarDestroyer) {
#endif
			int upDelta;
			int absAttachUp;

			upDelta = localUp - attachUp;
			if (upDelta < 0) {
				upDelta = -upDelta;
			}
			absAttachUp = attachUp;
			if (absAttachUp < 0) {
				absAttachUp = -absAttachUp;
			}

			if (upDelta > absAttachUp - (absAttachUp >> 2)) {
				return;
			}
			if (collide_roughdistance3d(localSide - attachSide, localFwd - attachFwd, upDelta) >
				targetBoundsExtent >> 3) {
				return;
			}
#ifdef XWA_MODERN
			/* The stock code never jams here, so the Super Star Destroyer never
			   jams. Here a craft jams if its model has its own jamming rule, or
			   if the mod sets super_star_destroyer_jamming. */
			withinDisruptionPoint = hasModelRule || XwaMissionSettings_SuperStarDestroyerJamming();
#endif
		} else {
#ifdef XWA_MODERN
			if (rule.behavior == XWA_JAMMING_RULE_HANGAR_MESH_CENTER) {
#else
			if (hostileObj->objectType == OBJ_RepairYard) {
#endif
				int meshCount;
				int meshIdx;
				int distance;
				ObjectTypeId repairYardType;

				distance =
					collide_roughdistance3d(localSide - attachSide, localFwd - attachFwd, localUp - attachUp);
				disruptionRadius = targetBoundsExtent / 6;
				if (distance <= disruptionRadius) {
				} else {
					repairYardType = hostileObj->objectType;
					meshCount = ModelMesh_GetObjectTypeMeshCount(repairYardType);
					meshIdx = 0;
					if (meshCount <= 0) {
						return;
					}

					for (; meshIdx < meshCount; ++meshIdx) {
						if (ModelMesh_GetObjectTypeMeshType(repairYardType, meshIdx) == MESH_Hangar) {
							int centerX;
							int centerY;
							int centerZ;

							centerX = ModelMesh_GetCenterX(repairYardType, meshIdx);
							centerZ = ModelMesh_GetCenterZ(repairYardType, meshIdx);
							centerY = ModelMesh_GetCenterY(repairYardType, meshIdx);
							pai_RotateLocalVectorToWorldScratch(hostileObj, centerX, centerZ, -centerY);
							if (collide_roughdistance3d(localSide - g_rotatedX, localFwd - g_rotatedY,
														localUp - g_rotatedZ) < disruptionRadius) {
								withinDisruptionPoint = 1;
								break;
							}
						}
					}
				}
			} else if (g_modelDefs[(uint16_t)modelIndex].jammingPointCount != 0) {
				int pointIdx;
				int distance;

				distance =
					collide_roughdistance3d(localSide - attachSide, localFwd - attachFwd, localUp - attachUp);
				disruptionRadius = targetBoundsExtent / 6;
				if (distance < disruptionRadius) {
					withinDisruptionPoint = 1;
				}

				pointIdx = 0;
				while (pointIdx < g_modelDefs[(uint16_t)modelIndex].jammingPointCount) {
					if (withinDisruptionPoint) {
						break;
					}
					pai_RotateLocalVectorToWorldScratch(
						hostileObj, g_modelDefs[(uint16_t)modelIndex].jammingPoints[pointIdx].x,
						g_modelDefs[(uint16_t)modelIndex].jammingPoints[pointIdx].z,
						g_modelDefs[(uint16_t)modelIndex].jammingPoints[pointIdx].y);
					if (collide_roughdistance3d(localSide - g_rotatedX, localFwd - g_rotatedY,
												localUp - g_rotatedZ) < disruptionRadius) {
						withinDisruptionPoint = 1;
						break;
					}
					++pointIdx;
				}
			} else {
				int distance;

				distance =
					collide_roughdistance3d(localSide - attachSide, localFwd - attachFwd, localUp - attachUp);
				disruptionRadius = targetBoundsExtent / 6;
				if (distance <= disruptionRadius) {
					withinDisruptionPoint = 1;
				}
			}
		}
		if (!withinDisruptionPoint) {
			return;
		}
	}

	{
		MobileObject* ownerMobj;
		CraftData* ownerCraft;

		ownerMobj = g_objectTable[ownerObjIdx].mobj;
		if (ownerMobj != NULL) {
			ownerCraft = ownerMobj->pCraft;
			if (ownerCraft != NULL) {
				ownerCraft->beamEffectAccum[2] = 0x28000u;
				ownerCraft->chaffActiveTimer = 0;
			}
		}
	}
}

// FUNCTION: XWA 0x4E3310
int collide_CheckLocalSweepAgainstObjectModel(unsigned int sourceObjIdx, unsigned int targetObjIdx,
											  float* localSegmentEnd, float* localSegmentStart,
											  int skipRootNodeIndex, char useExactFaceHit) {
	ObjectRecord* targetObj;
	MobileObject* targetMobj;
	MemoryHandle modelHandle;
	OptimizedPolyObject* model;
	int rootIndex;
	int meshOrdinal;

	targetObjIdx = (uint16_t)targetObjIdx;
	targetMobj = g_objectTable[targetObjIdx].mobj;
	if (targetMobj != NULL) {
		g_curCraft = targetMobj->pCraft;
	}

	g_collideSweepWalkerStart.x = localSegmentStart[0];
	g_collideSweepLocalStart.x = g_collideSweepWalkerStart.x;
	g_collideSweepWalkerStart.y = localSegmentStart[1];
	g_collideSweepLocalStart.y = g_collideSweepWalkerStart.y;
	g_collideSweepWalkerStart.z = localSegmentStart[2];
	g_collideSweepLocalStart.z = g_collideSweepWalkerStart.z;
	g_collideSweepWalkerEnd.x = localSegmentEnd[0];
	g_collideSweepLocalEnd.x = g_collideSweepWalkerEnd.x;
	g_collideSweepWalkerEnd.y = localSegmentEnd[1];
	g_collideSweepLocalEnd.y = g_collideSweepWalkerEnd.y;
	g_collideSweepWalkerEnd.z = localSegmentEnd[2];
	g_collideSweepLocalEnd.z = g_collideSweepWalkerEnd.z;

	modelHandle = g_loadedModels[(uint16_t)g_objectTable[targetObjIdx].objectType];
	if (modelHandle == 0) {
		return 0;
	}

	model = (OptimizedPolyObject*)Memory_LockHandle(modelHandle);
	OptModel_AdjustOptimizedPolyObjectPointers(model);
	sourceObjIdx = (uint16_t)sourceObjIdx;

	g_collidePlaneEpsilonPos = 0.000099999997f;
	g_collidePlaneEpsilonNeg = -0.000099999997f;
	g_collideSweepHitMeshOrdinal = 0;
	g_collideSweepHitFraction = 2.0f;
	g_collideSweepCurrentMeshOrdinal = 0;
	g_collideCurrentMeshVertsNode = NULL;

	meshOrdinal = 0;
	targetObj = &g_objectTable[targetObjIdx];
	for (rootIndex = 0; rootIndex < model->rootNodeCount; ++rootIndex) {
		OptNode* rootNode;
		OptNodeType nodeType;

		g_collideCurrentMeshRotationAngle = 0.0f;
		if (skipRootNodeIndex == rootIndex) {
			continue;
		}

		rootNode = model->rootNodes[rootIndex];
		nodeType = rootNode->nodeType;
		if (nodeType == OPT_TEXTURE || nodeType == OPT_TEXTURE_REF) {
			continue;
		}

		++meshOrdinal;
		g_collideSweepCurrentMeshOrdinal = meshOrdinal;

		targetMobj = targetObj->mobj;
		if (targetMobj != NULL) {
			CraftData* craft;
			int meshIdx;
			unsigned int meshRotation;

			craft = targetMobj->pCraft;
			if (craft != NULL) {
				meshIdx = meshOrdinal - 1;
				if (craft->componentHp[meshIdx] == 0) {
					continue;
				}
				meshRotation = craft->meshRotation[meshIdx];
				if (meshRotation != 0) {
					if (!g_provingGroundsModeActive && g_objectTable[sourceObjIdx].playerOwnerIdx != -1) {
						continue;
					}
					g_collideCurrentMeshRotationAngle = meshRotation * 0.024543673f;
				}
			}
		}

		{
			MeshDescriptor* descriptor;
			int bound;

			descriptor = ModelMesh_GetObjectTypeMeshDescriptor(targetObj->objectType, meshOrdinal - 1);
			if (descriptor != NULL) {
				bound = (int)descriptor->boxMin.x;
				if (g_collideSweepWalkerEnd.x >= (float)bound ||
					g_collideSweepWalkerStart.x >= (float)bound) {
					bound = (int)descriptor->boxMin.y;
					if (g_collideSweepWalkerEnd.y >= (float)bound ||
						g_collideSweepWalkerStart.y >= (float)bound) {
						bound = (int)descriptor->boxMin.z;
						if (g_collideSweepWalkerEnd.z >= (float)bound ||
							g_collideSweepWalkerStart.z >= (float)bound) {
							bound = (int)descriptor->boxMax.x;
							if (g_collideSweepWalkerEnd.x <= (float)bound ||
								g_collideSweepWalkerStart.x <= (float)bound) {
								bound = (int)descriptor->boxMax.y;
								if (g_collideSweepWalkerEnd.y <= (float)bound ||
									g_collideSweepWalkerStart.y <= (float)bound) {
									bound = (int)descriptor->boxMax.z;
									if (g_collideSweepWalkerEnd.z <= (float)bound ||
										g_collideSweepWalkerStart.z <= (float)bound) {
										ModelMesh_ReleaseObjectTypeMeshDescriptor(targetObj->objectType,
																				  meshOrdinal - 1);
										if (useExactFaceHit) {
											collide_TestSweepAgainstOptNode(model, rootNode);
										} else {
											g_collideLooseSweepEdgeThreshold = 50.0f;
											collide_TestSweepAgainstOptNodeLoose(model, rootNode);
										}

										g_collideSweepWalkerStart = g_collideSweepLocalStart;
										g_collideSweepWalkerEnd = g_collideSweepLocalEnd;
									}
								}
							}
						}
					}
				}
			}
		}

		meshOrdinal = g_collideSweepCurrentMeshOrdinal;
	}

	if (g_collideSweepHitMeshOrdinal != 0) {
		g_collideSweepHitFraction -= g_collideSweepHitBackoff;
		if (g_collideSweepHitFraction < g_collideZeroFloat) {
			g_collideSweepHitFraction = 0.0f;
		}
		g_collisionHitOffsetX = (int)((double)(g_collisionProbeWorldX - g_collisionSegmentStartWorldX) *
									  g_collideSweepHitFraction);
		g_collisionHitOffsetY = (int)((double)(g_collisionProbeWorldY - g_collisionSegmentStartWorldY) *
									  g_collideSweepHitFraction);
		g_collisionHitOffsetZ = (int)((double)(g_collisionProbeWorldZ - g_collisionSegmentStartWorldZ) *
									  g_collideSweepHitFraction);
	}

	Memory_UnlockHandle(modelHandle);
	return g_collideSweepHitMeshOrdinal;
}

// FUNCTION: XWA 0x4E37A0
int collide_TestSweepAgainstOptNodeLoose(OptimizedPolyObject* model, OptNode* node) {
	int childSelector;
	int childIndex;

	node = OptModel_ResolveNodeRef(node, model);
	if (node == NULL) {
		return 0;
	}

	childSelector = 0;
	switch (node->nodeType) {
		case OPT_ROTSCALE:
			if (g_collideCurrentMeshRotationAngle != g_collideZeroFloat) {
				OptRotationScale* rotScale;
				float axisAngle[4];
				Matrix3x3 matrix;
				float rotationAxisZ;

				rotScale = (OptRotationScale*)node->param2;
				g_collideSweepWalkerStart.x -= rotScale->pivot.x;
				g_collideSweepWalkerStart.y -= rotScale->pivot.y;
				g_collideSweepWalkerStart.z -= rotScale->pivot.z;
				g_collideSweepWalkerEnd.x -= rotScale->pivot.x;
				g_collideSweepWalkerEnd.y -= rotScale->pivot.y;
				g_collideSweepWalkerEnd.z -= rotScale->pivot.z;

				axisAngle[0] = rotScale->rotationAxis.x * g_collideQ15ToUnitScale;
				axisAngle[1] = rotScale->rotationAxis.y * g_collideQ15ToUnitScale;
				rotationAxisZ = rotScale->rotationAxis.z * g_collideQ15ToUnitScale;
				axisAngle[3] = g_collideCurrentMeshRotationAngle;
				axisAngle[2] = rotationAxisZ;
				Math3D_BuildAxisAngleMatrix(&matrix, axisAngle);
				Math3D_RotateVec3(&g_collideSweepWalkerStart, &matrix);
				Math3D_RotateVec3(&g_collideSweepWalkerEnd, &matrix);

				g_collideSweepWalkerStart.x += rotScale->pivot.x;
				g_collideSweepWalkerStart.y += rotScale->pivot.y;
				g_collideSweepWalkerStart.z += rotScale->pivot.z;
				g_collideSweepWalkerEnd.x += rotScale->pivot.x;
				g_collideSweepWalkerEnd.y += rotScale->pivot.y;
				g_collideSweepWalkerEnd.z += rotScale->pivot.z;
			}
			break;

		case OPT_FACEGROUP:
			childSelector = 1;
			break;

		case OPT_MESHVERTS: {
			const float* bounds;
			const float* meshVerts;
			int meshParam1;

			g_collideCurrentMeshVertsNode = node;
			meshParam1 = (int)node->param1;
			meshVerts = (const float*)node->param2;
			bounds = meshVerts + 3 * (meshParam1 - 2);
			if (g_collideSweepWalkerStart.x < bounds[0] && g_collideSweepWalkerEnd.x < bounds[0]) {
				return 1;
			}
			if (g_collideSweepWalkerStart.y < bounds[1] && g_collideSweepWalkerEnd.y < bounds[1]) {
				return 1;
			}
			if (g_collideSweepWalkerStart.z < bounds[2] && g_collideSweepWalkerEnd.z < bounds[2]) {
				return 1;
			}

			bounds += 3;
			if (g_collideSweepWalkerStart.x > bounds[0] && g_collideSweepWalkerEnd.x > bounds[0]) {
				return 1;
			}
			if (g_collideSweepWalkerStart.y > bounds[1] && g_collideSweepWalkerEnd.y > bounds[1]) {
				return 1;
			}
			if (g_collideSweepWalkerStart.z > bounds[2] && g_collideSweepWalkerEnd.z > bounds[2]) {
				return 1;
			}
			break;
		}

		case OPT_FACEDATA:
		case OPT_FACEDATA_15:
		case OPT_FACEDATA_16:
		case OPT_FACEDATA_17: {
			const int* faceIndices;
			const float* vertexBase;
			const float* faceNormal;
			int faceIndex;

#ifdef XWA_MODERN
			if (OptSynth_IsSynthesized(model)) {
				CollisionBvh_TestFaceDataLoose(model, node);
				break;
			}
			faceIndices = (const int*)((const uint8_t*)node->param2 + 4);
			vertexBase = (const float*)g_collideCurrentMeshVertsNode->param2;
			faceNormal = (const float*)&faceIndices[16 * (int)node->param1];
			for (faceIndex = 0; faceIndex < (int)node->param1; ++faceIndex) {
				collide_TestSweepFaceLoose(faceIndices, faceNormal, vertexBase);
				faceNormal += 3;
				faceIndices += 16;
			}
			break;
#else
			faceIndices = (const int*)((const uint8_t*)node->param2 + 4);
			vertexBase = (const float*)g_collideCurrentMeshVertsNode->param2;
			faceNormal = (const float*)&faceIndices[16 * (int)node->param1];
			faceIndex = 0;
			if ((int)node->param1 <= 0) {
				break;
			}

			do {
				float hitT;

				if (collide_IntersectSegmentWithFacePlane(faceNormal, &vertexBase[3 * faceIndices[0]],
														  &g_collideSweepWalkerStart.x,
														  &g_collideSweepWalkerEnd.x, &hitT) &&
					(!g_collideSweepRejectNearStartHits || hitT >= g_collideSweepHitBackoff) &&
					hitT < g_collideSweepHitFraction) {
					float hitPoint[3];
					float absX;
					float absY;
					float absZ;
					int axisU;
					int axisV;
					float pointProjected[3];
					int vertex0Base;
					int vertex1Base;
					int vertex2Base;
					float vertex0U;
					float vertex0V;
					float vertex1U;
					float vertex1V;
					float vertex2U;
					float vertex2V;
					int firstEdgeNegative;
					char inside;

					hitPoint[0] = (g_collideSweepWalkerEnd.x - g_collideSweepWalkerStart.x) * hitT +
								  g_collideSweepWalkerStart.x;
					absX = faceNormal[0];
					hitPoint[1] = (g_collideSweepWalkerEnd.y - g_collideSweepWalkerStart.y) * hitT +
								  g_collideSweepWalkerStart.y;
					pointProjected[0] = hitPoint[0];
					hitPoint[2] = (g_collideSweepWalkerEnd.z - g_collideSweepWalkerStart.z) * hitT +
								  g_collideSweepWalkerStart.z;
					pointProjected[1] = hitPoint[1];
					pointProjected[2] = hitPoint[2];
					absY = faceNormal[1];
					absZ = faceNormal[2];

					if (absX < g_collideZeroFloat) {
						absX = -absX;
					}
					if (absY < g_collideZeroFloat) {
						absY = -absY;
					}
					if (absZ < g_collideZeroFloat) {
						absZ = -absZ;
					}
					if (absZ < absY || absZ < absX) {
						if (absY < absX || absY < absZ) {
							axisU = 1;
							axisV = 2;
						} else {
							axisU = 0;
							axisV = 2;
							pointProjected[1] = pointProjected[0];
						}
					} else {
						axisU = 0;
						axisV = 1;
						pointProjected[2] = pointProjected[1];
						pointProjected[1] = pointProjected[0];
					}

					vertex0Base = 3 * faceIndices[0];
					vertex1Base = 3 * faceIndices[1];
					vertex0U = vertexBase[vertex0Base + axisU];
					vertex0V = vertexBase[vertex0Base + axisV];
					vertex1U = vertexBase[vertex1Base + axisU];
					vertex1V = vertexBase[vertex1Base + axisV];
					g_collidePolygonEdgeCrossScratch =
						(pointProjected[1] - vertex0U) * (vertex1V - vertex0V) -
						(pointProjected[2] - vertex0V) * (vertex1U - vertex0U);
					firstEdgeNegative = g_collidePolygonEdgeCrossScratch < g_collideZeroFloat;

					vertex2Base = 3 * faceIndices[2];
					vertex2U = vertexBase[vertex2Base + axisU];
					vertex2V = vertexBase[vertex2Base + axisV];
					g_collidePolygonEdgeCrossScratch =
						(pointProjected[1] - vertex1U) * (vertex2V - vertex1V) -
						(pointProjected[2] - vertex1V) * (vertex2U - vertex1U);
					inside = g_collidePolygonEdgeCrossScratch >= g_collideZeroFloat || firstEdgeNegative;
					if (g_collidePolygonEdgeCrossScratch >= g_collideZeroFloat && firstEdgeNegative) {
						inside = 0;
					}
					if (g_collidePolygonEdgeCrossScratch < g_collideZeroFloat) {
						g_collidePolygonEdgeCrossScratch = -g_collidePolygonEdgeCrossScratch;
					}

					if (faceIndices[3] != -1) {
						int vertex3Base;
						float vertex3U;
						float vertex3V;

						vertex3Base = 3 * faceIndices[3];
						vertex3U = vertexBase[vertex3Base + axisU];
						vertex3V = vertexBase[vertex3Base + axisV];
						g_collidePolygonEdgeCrossScratch =
							(pointProjected[1] - vertex2U) * (vertex3V - vertex2V) -
							(pointProjected[2] - vertex2V) * (vertex3U - vertex2U);
						if (g_collidePolygonEdgeCrossScratch < g_collideZeroFloat && !firstEdgeNegative) {
							inside = 0;
						}
						if (g_collidePolygonEdgeCrossScratch >= g_collideZeroFloat && firstEdgeNegative) {
							inside = 0;
						}
						if (g_collidePolygonEdgeCrossScratch < g_collideZeroFloat) {
							g_collidePolygonEdgeCrossScratch = -g_collidePolygonEdgeCrossScratch;
						}
						vertex2U = vertex3U;
						vertex2V = vertex3V;
					}

					vertex0Base = 3 * faceIndices[0];
					vertex0U = vertexBase[vertex0Base + axisU];
					vertex0V = vertexBase[vertex0Base + axisV];
					g_collidePolygonEdgeCrossScratch =
						(pointProjected[1] - vertex2U) * (vertex0V - vertex2V) -
						(pointProjected[2] - vertex2V) * (vertex0U - vertex2U);
					if (g_collidePolygonEdgeCrossScratch < g_collideZeroFloat && !firstEdgeNegative) {
						inside = 0;
					}
					if (g_collidePolygonEdgeCrossScratch >= g_collideZeroFloat && firstEdgeNegative) {
						inside = 0;
					}
					if (g_collidePolygonEdgeCrossScratch < g_collideZeroFloat) {
						g_collidePolygonEdgeCrossScratch = -g_collidePolygonEdgeCrossScratch;
					}

					if (inside) {
						Vec3f* normal;
						Vec3f* uAxisRef;
						const float* firstFaceVertex;

						g_collideSweepHitFraction = hitT;
						g_collideSweepHitMeshOrdinal = g_collideSweepCurrentMeshOrdinal;
						g_glowMarkPlaneScratch.center.x = hitPoint[0];
						g_glowMarkPlaneScratch.center.y = hitPoint[1];
						g_glowMarkPlaneScratch.center.z = hitPoint[2];
						normal = g_glowMarkScratchNormalVec;
						normal->x = faceNormal[0];
						normal->y = faceNormal[1];
						normal->z = faceNormal[2];
						uAxisRef = g_glowMarkScratchUAxisRefVec;
						firstFaceVertex = &vertexBase[vertex0Base];
						uAxisRef->x = firstFaceVertex[0];
						uAxisRef->y = firstFaceVertex[1];
						uAxisRef->z = firstFaceVertex[2];
						g_glowMarkWorldSegmentMode = 0;
					} else if (g_collidePolygonEdgeCrossScratch < g_collideLooseSweepEdgeThreshold) {
						const float* looseHitVertex;
						const float* firstFaceVertex;

						g_collideSweepHitFraction = hitT;
						g_collideSweepHitMeshOrdinal = g_collideSweepCurrentMeshOrdinal;
						looseHitVertex = &vertexBase[vertex1Base];
						g_glowMarkPlaneScratch.center.x = looseHitVertex[0];
						g_glowMarkPlaneScratch.center.y = looseHitVertex[1];
						g_glowMarkPlaneScratch.center.z = looseHitVertex[2];
						g_glowMarkScratchNormalVec->x = faceNormal[0];
						g_glowMarkScratchNormalVec->y = faceNormal[1];
						g_glowMarkScratchNormalVec->z = faceNormal[2];
						firstFaceVertex = &vertexBase[vertex0Base];
						g_glowMarkScratchUAxisRefVec->x = firstFaceVertex[0];
						g_glowMarkScratchUAxisRefVec->y = firstFaceVertex[1];
						g_glowMarkScratchUAxisRefVec->z = firstFaceVertex[2];
						g_glowMarkWorldSegmentMode = 0;
					}
				}

				faceNormal += 3;
				faceIndices += 16;
				++faceIndex;
			} while (faceIndex < (int)node->param1);
			break;
#endif
		}

		default:
			break;
	}

	if (node->childCount == 0) {
		return 0;
	}
	if (childSelector != 0) {
		int result;

		if (childSelector == -1) {
			return 0;
		}
		result = collide_TestSweepAgainstOptNodeLoose(model, node->pChildren[childSelector - 1]);
		return result;
	}

	childIndex = 0;
	while (childIndex < node->childCount) {
		if (collide_TestSweepAgainstOptNodeLoose(model, node->pChildren[childIndex])) {
			return 1;
		}
		++childIndex;
	}
	return 0;
}
