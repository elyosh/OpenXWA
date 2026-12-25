#include "xwa/flight/object/static.h"

#include "xwa/assets/object_type_info.h"
#include "xwa/audio/fsfx.h"
#include "xwa/flight/ai/pai.h"
#include "xwa/flight/ai/paifight.h"
#include "xwa/flight/death_star.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/object/collision.h"
#include "xwa/flight/object/collision_opt.h"
#include "xwa/flight/object/damage.h"
#include "xwa/flight/object/laser.h"
#include "xwa/flight/object/object.h"
#include "xwa/flight/player/player.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/input/forcefeedback.h"
#include "xwa/math/trig2.h"
#include "xwa/render/renderer.h"
#include "xwa/util/random.h"
#include "xwa/util/time.h"
#include "xwa_runtime/runtime/wide_arithmetic.h"
#ifdef XWA_MODERN
#include "xwa_runtime/models/craft_sounds.h"
#include "xwa_runtime/models/effect_records.h"
#include "xwa_runtime/models/weapon_stats.h"
#include "xwa_runtime/timing/modern_flight_timing.h"
#endif

#include <stddef.h>

// FUNCTION: XWA 0x4E40B0
void RenderNonCraftSceneObject(uint16_t objectIndex) {
	uint16_t objectType;
	uint16_t frame;
	int objectTypeIdx;

	objectType = g_objectTable[objectIndex].objectType;
	objectTypeIdx = (uint16_t)objectType;

	if (g_objectTypes[objectTypeIdx].texLevels == NULL) {
		if (g_objectTable[objectIndex].typeSpecificByte[0] == 0) {
			Damage_QueueCraftBillboards(objectIndex);
			RenderScene_DrawObjectModel(&g_objectTable[objectIndex]);
		}
	} else {
		frame = g_objectTable[objectIndex].typeSpecificByte[0];
		if (viewZ >= 0) {
			int matrixX;
			int matrixY;
			uint16_t billboardAngle;
			int screenX;
			int absR0Z;
			int absR1Z;

			absR0Z = g_objViewMat_R0_Z;
			absR1Z = g_objViewMat_R1_Z;
			if (absR0Z < 0) {
				absR0Z = -absR0Z;
			}
			if (absR1Z < 0) {
				absR1Z = -absR1Z;
			}

			if (absR0Z < absR1Z) {
				matrixX = g_objViewMat_R0_X;
				matrixY = g_objViewMat_R0_Y;
			} else {
				matrixX = g_objViewMat_R1_X;
				matrixY = g_objViewMat_R1_Y;
			}

			if (matrixX < 0) {
				billboardAngle = trig2_arctan(matrixY, -matrixX);
			} else {
				billboardAngle = trig2_arctan(matrixY, matrixX);
				billboardAngle = -billboardAngle;
			}

			screenX = TRANSFM2_ProjectScreenX(viewX, viewZ);
			if ((int)(screenX & 0xffff0000) <= 0 && (int)(screenX & 0xffff0000) >= -0x10000) {
				int screenY;

				screenY = TRANSFM2_ProjectScreenY(viewY, viewZ);
				if ((int)(screenY & 0xffff0000) <= 0 && (int)(screenY & 0xffff0000) >= -0x10000) {
					int16_t queuedScreenX;
					int16_t queuedScreenY;

					queuedScreenX = (int16_t)screenX;
					queuedScreenY = (int16_t)(2 * ((uint16_t)g_flightVpHeight >> 1) - screenY);
					SceneBillboard_QueueProjectedTextured((uint16_t)objectType, frame, 256, queuedScreenX,
														  queuedScreenY, viewZ, (uint16_t)billboardAngle);
				}
			}
		}
	}
}

// FUNCTION: XWA 0x4E4210
uint16_t static_laserstaticcollide(unsigned int sourceObjIdx, unsigned int staticObjIdx) {
	unsigned int sourceSourceObjIdx;
	unsigned int staticGenusId;
	ObjectTypeId staticObjectType;
	int hitRadius;
	int broadRadius;
	int dx;
	int dy;
	int dz;
	unsigned int sourceToStaticDistance;
	int staticSweepAbs;

	sourceSourceObjIdx = (uint16_t)g_objectTable[sourceObjIdx].mobj->sourceObjIdx;
	if (sourceSourceObjIdx >= staticObjIdx && sourceSourceObjIdx != 0xffffu) {
		return 0;
	}

	staticGenusId = g_objectTable[staticObjIdx].genusId;
	if (staticGenusId == GENUS_Debris) {
		return 0;
	}
	if (staticGenusId != GENUS_Asteroid && sourceSourceObjIdx >= g_activeRegionObjectSlotStart &&
		sourceSourceObjIdx < g_activeRegionCraftObjectSlotEnd) {
		if (g_objectTable[sourceSourceObjIdx].playerOwnerIdx == -1 &&
			pai_GetEffectiveAIController(g_objectTable[sourceSourceObjIdx].mobj->pCraft)->targetObjIdx !=
				staticObjIdx) {
			return 0;
		}
	}

	staticObjectType = g_objectTable[staticObjIdx].objectType;
	Mission_ResolveObjectOrMissionPointWorldLoc(staticObjIdx, 0, 0, 0);
	g_collisionSweepStartX = worldlocx;
	g_collisionSweepEndX = worldlocx;
	g_collisionSweepStartY = worldlocy;
	g_collisionSweepEndY = worldlocy;
	g_collisionSweepStartZ = worldlocz;
	g_collisionSweepEndZ = worldlocz;

	hitRadius = g_objectTypes[staticObjectType].maxBoundsExtent +
				g_objectTypes[(uint16_t)g_objectTable[sourceObjIdx].objectType].maxBoundsExtent;
	broadRadius = hitRadius + 0x20000;

	dx = g_collisionProbeWorldX - worldlocx;
	if (dx < 0) {
		dx = -dx;
	}
	if (dx > broadRadius) {
		return 0;
	}
	dy = g_collisionProbeWorldY - worldlocy;
	if (dy < 0) {
		dy = -dy;
	}
	if (dy > broadRadius) {
		return 0;
	}
	dz = g_collisionProbeWorldZ - worldlocz;
	if (dz < 0) {
		dz = -dz;
	}
	if (dz > broadRadius) {
		return 0;
	}

	sourceToStaticDistance = collide_roughdistance3du((unsigned int)dx, (unsigned int)dy, (unsigned int)dz);
	if ((int)sourceToStaticDistance > broadRadius) {
		return 0;
	}

	dx = g_collisionProbeWorldX - g_collisionSegmentStartWorldX;
	if (dx < 0) {
		dx = -dx;
	}
	dy = g_collisionProbeWorldY - g_collisionSegmentStartWorldY;
	if (dy < 0) {
		dy = -dy;
	}
	dz = g_collisionProbeWorldZ - g_collisionSegmentStartWorldZ;
	if (dz < 0) {
		dz = -dz;
	}

	staticSweepAbs = g_collisionSweepEndX - g_collisionSweepStartX;
	if (staticSweepAbs < 0) {
		staticSweepAbs = -staticSweepAbs;
	}
	dx += staticSweepAbs;
	staticSweepAbs = g_collisionSweepEndY - g_collisionSweepStartY;
	if (staticSweepAbs < 0) {
		staticSweepAbs = -staticSweepAbs;
	}
	dy += staticSweepAbs;
	staticSweepAbs = g_collisionSweepEndZ - g_collisionSweepStartZ;
	if (staticSweepAbs < 0) {
		staticSweepAbs = -staticSweepAbs;
	}
	dz += staticSweepAbs;

	if (sourceToStaticDistance > collide_roughdistance3du((unsigned int)(hitRadius + dx),
														  (unsigned int)(hitRadius + dy),
														  (unsigned int)(hitRadius + dz))) {
		return 0;
	}

	if (hitRadius >= 1095 || g_objectTable[staticObjIdx].objectType == OBJ_ContainerGem ||
		g_objectTable[staticObjIdx].genusId == GENUS_DeathStarTunnelSegment) {
		return (uint16_t)collide_CheckSweptModelCollision(sourceObjIdx, staticObjIdx);
	}
	hitRadius >>= 2;
	return collide_checkboxcollision(hitRadius + (hitRadius >> 1));
}

// FUNCTION: XWA 0x4E4480
// Apply a projectile/object hit to a static or special object slot (XWA equivalent of
// TIE's static_laserhitstatic): update mission flight-group outcome stats, handle mine
// retaliation and DeathStar power nodes, select ion vs normal impact effects, apply
// warhead proximity damage, and spawn the impact effect object with SFX/force feedback.
void static_laserhitstatic(unsigned int sourceObjIdx, unsigned int staticObjIdx,
						   unsigned int hitComponentId) {
	uint16_t effectType;
	uint16_t genusId;
	unsigned int genus;
#ifdef XWA_MODERN
	const uint16_t modernStaticType = g_objectTable[staticObjIdx].objectType;
	const uint16_t modernWeaponType = g_objectTable[sourceObjIdx].genusId == GENUS_PlayerProjectile ||
											  g_objectTable[sourceObjIdx].genusId == GENUS_NpcProjectile
										  ? g_objectTable[sourceObjIdx].objectType
										  : 0;
#endif

	genusId = g_objectTable[staticObjIdx].genusId;
	genus = genusId;
	if (genus != GENUS_Asteroid) {
		if (genus != GENUS_DeathStarTunnelSegment) {
			if (sourceObjIdx >= g_activeRegionObjectSlotStart &&
				sourceObjIdx < g_activeRegionCraftObjectSlotEnd) {
				uint16_t flightGroupIdx = g_objectTable[staticObjIdx].flightGroupIdx;
				++g_missionFgStats[flightGroupIdx].outcomeCount[2];
				effectType = OBJ_ExplosionTextureGroup2002;
				g_objectTable[staticObjIdx].objectType = OBJ_None;
				Mission_CreditDestructionDamageContributors((uint16_t)sourceObjIdx, (uint16_t)staticObjIdx);
			} else {
				uint16_t srcType = g_objectTable[sourceObjIdx].objectType;
				if (srcType != OBJ_LaserIon && srcType != OBJ_LaserIonTurbo) {
					uint16_t flightGroupIdx = g_objectTable[staticObjIdx].flightGroupIdx;
					++g_missionFgStats[flightGroupIdx].outcomeCount[2];
					effectType = OBJ_ExplosionTextureGroup2002;
					if (g_objectTable[staticObjIdx].objectType == OBJ_Mine3)
						laser_createprojectilefromstatic((uint16_t)staticObjIdx,
														 g_objectTable[sourceObjIdx].mobj->sourceObjIdx);
					g_objectTable[staticObjIdx].objectType = OBJ_None;
					Mission_CreditDestructionDamageContributors(
						g_objectTable[sourceObjIdx].mobj->sourceObjIdx, (uint16_t)staticObjIdx);
				} else {
					g_objectTable[staticObjIdx].typeSpecificWord = 0;
					++g_missionFgStats[g_objectTable[staticObjIdx].flightGroupIdx].outcomeCount[14];
					effectType = OBJ_SparkTextureGroup3001;
				}
			}
		} else {
			effectType = (ObjectTypeId)(uint16_t)DeathStar_HandlePowerNodeHit(sourceObjIdx, staticObjIdx,
																			  hitComponentId);
		}
	} else {
		uint16_t srcType;
		srcType = g_objectTable[sourceObjIdx].objectType;
		if (srcType == OBJ_LaserIon || srcType == OBJ_LaserIonTurbo) {
			effectType = OBJ_SparkTextureGroup3001;
		} else {
			effectType = OBJ_SparkTextureGroup3000;
		}
	}

#ifdef XWA_MODERN
	if (laser_GetProjectileWarheadClass(g_objectTable[sourceObjIdx].objectType) > 0) {
#else
	if (g_projectileWarheadClassByType[(uint16_t)g_objectTable[sourceObjIdx].objectType - OBJ_LaserRebel]) {
#endif
		effectType = OBJ_ExplosionTextureGroup2002;
		collide_ApplyDefaultProximityDamage(sourceObjIdx, g_objectTable[sourceObjIdx].mobj->damageAmount,
											(int)staticObjIdx);
	}

	if (effectType) {
		if (sourceObjIdx >= g_activeRegionObjectSlotStart &&
			sourceObjIdx < g_activeRegionCraftObjectSlotEnd) {
			sourceObjIdx = (uint16_t)Object_AllocSlotForGenus(GENUS_Explosion);
			if (sourceObjIdx == 0xFFFF) {
#ifdef XWA_MODERN
				XwaExplosionRecord unplaced;

				XwaEffectRecords_InitRecord(
					&unplaced, XwaEffectRecords_StaticHitCause(staticObjIdx, modernStaticType, genusId));
				XwaEffectRecords_SetStaticHit(&unplaced, staticObjIdx, modernStaticType, modernWeaponType);
				XwaEffectRecords_AddUnplaced(&unplaced, g_collisionSegmentStartWorldX + g_collisionHitOffsetX,
											 g_collisionSegmentStartWorldY + g_collisionHitOffsetY,
											 g_collisionSegmentStartWorldZ + g_collisionHitOffsetZ);
#endif
				return;
			}
			g_objectTable[sourceObjIdx].objectType = OBJ_LaserRebel;
		}

		g_objectTable[sourceObjIdx].world_x = g_collisionSegmentStartWorldX + g_collisionHitOffsetX;
		g_objectTable[sourceObjIdx].world_y = g_collisionSegmentStartWorldY + g_collisionHitOffsetY;
		g_objectTable[sourceObjIdx].world_z = g_collisionSegmentStartWorldZ + g_collisionHitOffsetZ;
		g_objectTable[sourceObjIdx].objectType = effectType;
		g_objectTable[sourceObjIdx].genusId = GENUS_Explosion;
		g_objectTable[sourceObjIdx].mobj->state = 5;
		g_objectTable[sourceObjIdx].typeSpecificByte[0] = 1;
		g_objectTable[sourceObjIdx].mobj->speed = 0;
		g_objectTable[sourceObjIdx].mobj->instanceExtent =
			g_objectTypes[(uint16_t)g_objectTable[sourceObjIdx].objectType].maxBoundsExtent;
		g_objectTable[sourceObjIdx].mobj->framesAlive = 0;
		g_objectTable[sourceObjIdx].mobj->lifetimeTimer = 0;
		g_objectTable[sourceObjIdx].mobj->sourceObjIdx = -1;
		g_objectTable[sourceObjIdx].pitch = 0;
		g_objectTable[sourceObjIdx].yaw = 0;
		g_objectTable[sourceObjIdx].roll = 0;
		g_objectTable[sourceObjIdx].angleD = 0;
		g_objectTable[sourceObjIdx].mobj->orientMatrixDirty = 1;
		g_objectTable[sourceObjIdx].mobj->moveVectorDirty = 1;
		if (genusId == GENUS_DeathStarTunnelSegment &&
			(uint16_t)effectType >= OBJ_ExplosionTextureGroup2000 &&
			(uint16_t)effectType <= OBJ_ExplosionTextureGroup2005)
			*(unsigned int*)&g_objectTable[sourceObjIdx].mobj->instanceExtent >>= 2;
#ifdef XWA_MODERN
		XwaEffectRecords_SetStaticHit(
			XwaEffectRecords_StartExplosion(
				sourceObjIdx, XwaEffectRecords_StaticHitCause(staticObjIdx, modernStaticType, genusId)),
			staticObjIdx, modernStaticType, modernWeaponType);
#endif

		if (effectType == OBJ_SparkTextureGroup3000 || effectType == OBJ_SparkTextureGroup3001) {
			fsfx_PlaySound(34, sourceObjIdx, g_localPlayer);
			return;
		}
#ifdef XWA_MODERN
		fsfx_PlaySound(XwaCraftSounds_Explosion(sourceObjIdx, fsfx_PickRandomSmallExplosionSfx()),
					   sourceObjIdx, g_localPlayer);
#else
		fsfx_PlaySound(fsfx_PickRandomSmallExplosionSfx(), sourceObjIdx, g_localPlayer);
#endif
		ForceFeedback_PlayProximityEffectForObject(1, sourceObjIdx);
	}
}

// FUNCTION: XWA 0x4E4820
void laser_UpdateMineWeaponFire(int mineObjIdx) {
	int mineX;
	int mineY;
	int mineZ;
	int mineIdx;
	uint16_t flightGroupIdx;
	int regionIdx;
	uint16_t targetRef;
	int targetObjIdx;
	int leadTargetX;
	int leadTargetY;
	int leadTargetZ;
	uint16_t mineType;
	Q16Angle projectileYaw;
	Q16Angle projectilePitch;
	uint16_t offset;
	int distanceValue;
	uint16_t accuracyThreshold;
	uint16_t targetSpeedFrac;

	mineIdx = (uint16_t)mineObjIdx;
	if (g_objectTable[mineIdx].typeSpecificWord == 0) {
		return;
	}

	{
		uint16_t cooldownStep;
		uint8_t cooldown;

		cooldown = g_objectTable[mineIdx].typeSpecificByte[1];
#ifdef XWA_MODERN
		/* A mine's cooldown runs out with any step size. With 1-tick steps, the
		   stock step of 0 would stop it for good. */
		cooldownStep =
			(uint16_t)XwaModernFlightTiming_ScaleStepTicks(g_gameTime, (uint16_t)g_elapsedTicks, 1, 2);
#else
		cooldownStep = (uint16_t)g_elapsedTicks >> 1;
#endif
		if ((uint16_t)cooldown > cooldownStep) {
			g_objectTable[mineIdx].typeSpecificByte[1] = (uint8_t)(cooldown - cooldownStep);
			return;
		}
	}
	g_objectTable[mineIdx].typeSpecificByte[1] = (uint8_t)-20;

	mineX = g_paifightSearchOriginX = g_objectTable[mineIdx].world_x;
	mineY = g_paifightSearchOriginY = g_objectTable[mineIdx].world_y;
	mineZ = g_paifightSearchOriginZ = g_objectTable[mineIdx].world_z;

	flightGroupIdx = g_objectTable[mineIdx].flightGroupIdx;
	g_paiContext.aiRequireLiveOrderTarget = (uint8_t)(g_objectTable[mineIdx].objectType == OBJ_Mine2);
	regionIdx = g_objectTable[mineIdx].regionIdx;

	targetRef = paifight_FindNearestMatchingTargetFromOrigin(
		(MissionTriggerVariableType)g_missionFlightGroups[flightGroupIdx]
			.fg.orders[4 * regionIdx]
			.target1Type,
		g_missionFlightGroups[flightGroupIdx].fg.orders[4 * regionIdx].target1,
		(int16_t)g_missionFlightGroups[flightGroupIdx].fg.orders[4 * regionIdx].target1OrTarget2,
		(MissionTriggerVariableType)g_missionFlightGroups[flightGroupIdx]
			.fg.orders[4 * regionIdx]
			.target2Type,
		g_missionFlightGroups[flightGroupIdx].fg.orders[4 * regionIdx].target2, 0);
	if (targetRef == 0xffffu) {
		targetRef = paifight_FindNearestMatchingTargetFromOrigin(
			(MissionTriggerVariableType)g_missionFlightGroups[flightGroupIdx]
				.fg.orders[4 * regionIdx]
				.secondaryTargetTypes[XWA_ORDER_TARGET_3],
			g_missionFlightGroups[flightGroupIdx]
				.fg.orders[4 * regionIdx]
				.secondaryTargets[XWA_ORDER_TARGET_3],
			(int16_t)g_missionFlightGroups[flightGroupIdx].fg.orders[4 * regionIdx].target3OrTarget4,
			(MissionTriggerVariableType)g_missionFlightGroups[flightGroupIdx]
				.fg.orders[4 * regionIdx]
				.secondaryTargetTypes[XWA_ORDER_TARGET_4],
			g_missionFlightGroups[flightGroupIdx]
				.fg.orders[4 * regionIdx]
				.secondaryTargets[XWA_ORDER_TARGET_4],
			0);
		if (targetRef == 0xffffu) {
			return;
		}
	}

	targetObjIdx = targetRef;
	{
		int targetX;
		int targetY;
		int targetZ;

		Mission_ResolveObjectOrMissionPointWorldLoc(targetRef, 0, 0, 0);
		targetX = worldlocx;
		targetY = worldlocy;
		targetZ = worldlocz;
		if ((unsigned int)collide_roughdistance3d(targetX - mineX, targetY - mineY, targetZ - mineZ) >=
			0x10000u) {
			return;
		}

		if (g_objectTable[targetObjIdx].mobj != NULL) {
			int leadFrames;
			uint8_t randomValue;
			MobileObject* targetMobj;

			trig2_ctop(g_objectTable[targetObjIdx].world_x - mineX,
					   g_objectTable[targetObjIdx].world_y - mineY,
					   g_objectTable[targetObjIdx].world_z - mineZ);
			leadFrames = (uint16_t)g_simStepScale * trig2_polardistance;
			trig2_polardistance = leadFrames;
			if (g_objectTable[mineIdx].objectType == OBJ_Mine2) {
				leadFrames >>= 15;
			} else {
				leadFrames >>= 14;
			}
			trig2_polardistance = leadFrames;

			randomValue = GameRand();
			targetMobj = g_objectTable[targetObjIdx].mobj;
			leadFrames = (uint16_t)((randomValue & 3) + leadFrames - 1);
			leadTargetX = g_objectTable[targetObjIdx].world_x +
						  leadFrames * (g_objectTable[targetObjIdx].world_x - targetMobj->prevWorldX);
			leadTargetY = g_objectTable[targetObjIdx].world_y +
						  leadFrames * (g_objectTable[targetObjIdx].world_y - targetMobj->prevWorldY);
			leadTargetZ = g_objectTable[targetObjIdx].world_z +
						  leadFrames * (g_objectTable[targetObjIdx].world_z - targetMobj->prevWorldZ);
		} else {
			leadTargetX = targetX;
			leadTargetY = targetY;
			leadTargetZ = targetZ;
		}
	}

	trig2_ctop(leadTargetX - mineX, leadTargetY - mineY, leadTargetZ - mineZ);
	mineType = g_objectTable[mineIdx].objectType;
	projectilePitch = targetPitch;
	projectileYaw = trig2_xyangle;
	offset = (uint16_t)(mineType > OBJ_Mine2 ? 170 : 150);
	if (targetPitch < 0x2000u) {
		mineZ += offset;
	} else if (targetPitch > 0x6000u) {
		if ((uint16_t)mineType >= OBJ_Mine3) {
			return;
		}
		mineZ -= offset;
	} else if (trig2_xyangle < 0x2000u || trig2_xyangle > 0xe000u) {
		mineY += offset;
	} else if (trig2_xyangle < 0x6000u) {
		mineX += offset;
	} else if (trig2_xyangle < 0xa000u) {
		mineY -= offset;
	} else {
		mineX -= offset;
	}

	distanceValue = trig2_polardistance;
	if (distanceValue >= 0x10000) {
		distanceValue = 0xffff;
	}
	distanceValue = ~distanceValue;
	if (g_objectTable[targetObjIdx].mobj == NULL) {
		targetSpeedFrac = 0xffffu;
	} else if (g_objectTable[targetObjIdx].mobj->speed < 0xbcu) {
		targetSpeedFrac = 0xffffu;
	} else {
		targetSpeedFrac = (uint16_t)(0x5dffu - ((uint16_t)g_objectTable[targetObjIdx].mobj->speed << 7));
	}

	accuracyThreshold = MATH2_fraction((uint16_t)distanceValue, targetSpeedFrac);
	if ((uint16_t)GameRand() > accuracyThreshold) {
		int aimError;

		aimError = ((uint16_t)GameRand() - 0x100) & 0x3ff;
		if ((uint16_t)GameRand() >= 0x8000u) {
			aimError = -aimError;
		}
		projectileYaw += aimError;

		aimError = ((uint16_t)GameRand() - 0x100) & 0x3ff;
		if ((uint16_t)GameRand() >= 0x8000u) {
			projectilePitch -= aimError;
			if ((projectilePitch & 0x8000u) != 0) {
				projectilePitch = 0;
			}
		} else {
			projectilePitch += aimError;
			if ((projectilePitch & 0x8000u) != 0) {
				projectilePitch = 0x7fff;
			}
		}
	}

	{
		ObjectTypeId projectileType;
		uint16_t projectileObjIdx;
		unsigned int projectileTypeIdx;
		WarheadGuidanceState* guidance;

		projectileObjIdx = Object_AllocSlotForGenus(GENUS_NpcProjectile);
		if (projectileObjIdx == 0xffffu) {
			return;
		}

		g_objectTable[projectileObjIdx].mobj->state = 1;
		g_objectTable[projectileObjIdx].genusId = GENUS_NpcProjectile;
		if (g_objectTable[mineIdx].objectType == OBJ_Mine2) {
			projectileType = OBJ_LaserIonTurbo;
		} else if (g_missionFlightGroups[flightGroupIdx].fg.iff == 1 ||
				   g_missionFlightGroups[flightGroupIdx].fg.iff == 4) {
			projectileType = OBJ_LaserImperialTurbo;
		} else {
			projectileType = OBJ_LaserRebelTurbo;
		}

		g_objectTable[projectileObjIdx].objectType = projectileType;
		projectileTypeIdx = (unsigned int)(projectileType - OBJ_LaserRebel);
		g_objectTable[projectileObjIdx].mobj->framesAlive = 1;
		g_objectTable[projectileObjIdx].mobj->sourceObjIdx = (int16_t)mineObjIdx;
		g_objectTable[projectileObjIdx].mobj->sourceObjectType = 0;
		g_objectTable[projectileObjIdx].mobj->iff =
			(int8_t)g_missionFlightGroups[g_objectTable[mineIdx].flightGroupIdx].fg.iff;
		g_objectTable[projectileObjIdx].pitch = (Q16Angle)projectilePitch;
		g_objectTable[projectileObjIdx].roll = 0;
		g_objectTable[projectileObjIdx].angleD = 0;
		g_objectTable[projectileObjIdx].yaw = (Q16Angle)projectileYaw;
		g_objectTable[projectileObjIdx].mobj->orientMatrixDirty = 1;
		g_objectTable[projectileObjIdx].mobj->moveVectorDirty = 1;
#ifdef XWA_MODERN
		g_objectTable[projectileObjIdx].mobj->speed =
			(uint16_t)((uint16_t)XwaWeaponStats_Value(mineObjIdx, projectileType, XWA_WEAPON_STAT_SPEED,
													  g_projectileSpeedByType[projectileTypeIdx]) >>
					   1);
		g_objectTable[projectileObjIdx].mobj->lifetimeTimer =
			2 * (uint16_t)(236u * (uint16_t)XwaWeaponStats_Value(
									  mineObjIdx, projectileType, XWA_WEAPON_STAT_DURATION_SECONDS,
									  g_projectileLifetimeSecondsByType[projectileTypeIdx]) +
						   MATH2_fraction((uint16_t)XwaWeaponStats_Value(
											  mineObjIdx, projectileType, XWA_WEAPON_STAT_DURATION_FRACTION,
											  g_projectileLifetimeFracQ16ByType[projectileTypeIdx]),
										  236u));
		g_objectTable[projectileObjIdx].mobj->damageAmount = XwaWeaponStats_Value(
			mineObjIdx, projectileType, XWA_WEAPON_STAT_POWER, g_projectileDamageByType[projectileTypeIdx]);
#else
		g_objectTable[projectileObjIdx].mobj->speed =
			(uint16_t)(g_projectileSpeedByType[projectileTypeIdx] >> 1);
		g_objectTable[projectileObjIdx].mobj->lifetimeTimer =
			2 * laser_GetProjectileLifetimeTicks(projectileType);
		g_objectTable[projectileObjIdx].mobj->damageAmount = g_projectileDamageByType[projectileTypeIdx];
#endif

		FVIEW_calcrotatemove((int16_t)projectilePitch, (int16_t)projectileYaw,
							 &g_objectTable[projectileObjIdx]);
		g_objectTable[projectileObjIdx].mobj->prevWorldX = mineX;
		g_objectTable[projectileObjIdx].mobj->prevWorldY = mineY;
		g_objectTable[projectileObjIdx].mobj->prevWorldZ = mineZ;
		{
			int offsetX;
			int offsetY;
			int offsetZ;

			offsetX = Math_MulQ15(g_fviewMoveX_Q15, g_projectileLaunchOffsetByType[projectileTypeIdx]);
			offsetY = Math_MulQ15(g_fviewMoveY_Q15, g_projectileLaunchOffsetByType[projectileTypeIdx]);
			offsetZ = Math_MulQ15(g_fviewMoveZ_Q15, g_projectileLaunchOffsetByType[projectileTypeIdx]);
			g_objectTable[projectileObjIdx].world_x = mineX + offsetX;
			g_objectTable[projectileObjIdx].world_y = mineY + offsetY;
			g_objectTable[projectileObjIdx].world_z = mineZ + offsetZ;
		}

		fsfx_triggerweaponsfx(projectileObjIdx, (unsigned int)g_localPlayer);
		guidance = g_objectTable[projectileObjIdx].mobj->pWarheadGuidance;
		guidance->homingTier = 0;
		guidance->targetObjIdx = targetRef;
		{
			int targetSignature;

			if (targetRef < 0x8000u) {
				targetSignature = g_objectTable[targetObjIdx].objectSignature;
			} else {
				targetSignature = 0;
			}
			guidance->sourcePlayerIdx = -1;
			guidance->targetSignature = (uint16_t)targetSignature;
		}
	}
}
