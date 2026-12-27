#include "xwa/flight/object/laser.h"

#include "xwa/assets/model_bounds.h"
#include "xwa/assets/model_def.h"
#include "xwa/assets/model_mesh.h"
#include "xwa/assets/object_type_info.h"
#include "xwa/audio/fsfx.h"
#include "xwa/flight/ai/pai.h"
#include "xwa/flight/ai/pai_plan.h"
#include "xwa/flight/ai/paiman.h"
#include "xwa/flight/ai/paiorder.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/hud/hud.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/object/collision.h"
#include "xwa/flight/object/collision_opt.h"
#include "xwa/flight/object/object.h"
#include "xwa/flight/object/static.h"
#include "xwa/flight/player/player.h"
#include "xwa/input/dinput.h"
#include "xwa/input/forcefeedback.h"
#include "xwa/math/trig2.h"
#include "xwa/render/effects.h"
#include "xwa/render/renderer.h"
#include "xwa/render/renderer_internal.h"
#include "xwa/util/random.h"
#ifdef XWA_MODERN
#include "xwa/util/time.h"
#include "xwa_runtime/models/articulation.h"
#include "xwa_runtime/models/craft_sounds.h"
#include "xwa_runtime/models/craft_weapons.h"
#include "xwa_runtime/models/effect_records.h"
#include "xwa_runtime/models/gunner_seats.h"
#include "xwa_runtime/models/mission_settings.h"
#include "xwa_runtime/models/object_limits.h"
#include "xwa_runtime/models/shield_recharge.h"
#include "xwa_runtime/models/slam.h"
#include "xwa_runtime/models/stats_profiles.h"
#include "xwa_runtime/models/warhead_lock.h"
#include "xwa_runtime/models/weapon_rates.h"
#include "xwa_runtime/models/weapon_stats.h"
#include "xwa_runtime/runtime/craft_slots.h"
#include "xwa_runtime/timing/modern_flight_timing.h"
#include "xwa_runtime/timing/object_movement.h"
#endif
#include "xwa_runtime/runtime/wide_arithmetic.h"

#include "xwa/flight/object/projectile_tables.inc"
#include "xwa/flight/user.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

// FUNCTION: XWA 0x490EB0
uint16_t laser_GetProjectileLifetimeTicks(ObjectTypeId projectileObjectType) {
	uint16_t wholeSecondsTicks;

	wholeSecondsTicks =
		(uint16_t)(236u * g_projectileLifetimeSecondsByType[projectileObjectType - OBJ_LaserRebel]);
	wholeSecondsTicks =
		(uint16_t)(wholeSecondsTicks +
				   MATH2_fraction(g_projectileLifetimeFracQ16ByType[projectileObjectType - OBJ_LaserRebel],
								  236u));
	return wholeSecondsTicks;
}

// FUNCTION: XWA 0x48FC00
void laser_weaponsfire(void) {
	char doPeriodicPowerUpdate;
	uint16_t objectIdx;

	doPeriodicPowerUpdate = 0;
	if (g_flightGlobalCountdownTimers[10] == 0) {
		if (regionIdx == g_activeMissionRegionCount - 1) {
			g_flightGlobalCountdownTimers[10] = 236;
		}
		doPeriodicPowerUpdate = 1;
	}

	{
		uint16_t clearObjIdx;

		for (clearObjIdx = g_activeRegionObjectSlotStart;
#ifdef XWA_MODERN
			 clearObjIdx < XwaCraftSlots_End();
#else
			 clearObjIdx < g_activeRegionCraftObjectSlotEnd;
#endif
			 ++clearObjIdx) {
			if (g_objectTable[clearObjIdx].objectType == OBJ_None) {
				continue;
			}
			if (g_objectTable[clearObjIdx].mobj->state == 0) {
				memset(g_objectTable[clearObjIdx].mobj->pCraft->beamEffectAccum, 0,
					   sizeof(g_objectTable[clearObjIdx].mobj->pCraft->beamEffectAccum));
			}
		}
	}

	for (objectIdx = g_activeRegionObjectSlotStart;
#ifdef XWA_MODERN
		 (uint16_t)objectIdx < XwaCraftSlots_End();
#else
		 (uint16_t)objectIdx < g_activeRegionCraftObjectSlotEnd;
#endif
		 ++objectIdx) {
		int shieldRechargeRate;

		if (g_objectTable[objectIdx].objectType == OBJ_None) {
			continue;
		}
		if (g_objectTable[objectIdx].mobj->state != 0) {
			continue;
		}

		if (g_objectTable[objectIdx].playerOwnerIdx != -1) {
			int playerIdx;
			unsigned int scanObjIdx;

			g_curCraft = g_objectTable[objectIdx].mobj->pCraft;
			playerIdx = g_objectTable[objectIdx].playerOwnerIdx;
			if (g_players[playerIdx].selectedWeaponMode != 0) {
				uint16_t currentTargetObjIdx;
				uint16_t loadedWarheadCount;
				ModelDefIndex modelIndex;

#ifdef XWA_MODERN
				loadedWarheadCount = 0;
#endif
				if ((int16_t)GetModelDefIndexFromType(g_objectTable[objectIdx].objectType) != -1) {
					uint16_t firstSlot;

					modelIndex = (ModelDefIndex)GetModelDefIndexFromType(g_objectTable[objectIdx].objectType);
					firstSlot = g_modelDefs[modelIndex]
									.warheadLauncherFirstSlot[g_players[playerIdx].selectedWarhead];
					loadedWarheadCount = g_curCraft->warheadData[firstSlot + 1u].count +
										 g_curCraft->warheadData[firstSlot].count;
				}

				currentTargetObjIdx = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;
				if (currentTargetObjIdx == 0xffffu || loadedWarheadCount == 0) {
					g_players[playerIdx].missileLockState = 0;
					g_curCraft->warheadLockTicks = 0;
				} else {
					uint32_t lockRange;
					uint16_t lockThreshold;
					int lockTicks;
					unsigned int targetingScore;

					if (g_objectTable[currentTargetObjIdx].genusId == GENUS_Starship ||
						g_objectTable[currentTargetObjIdx].genusId == GENUS_Platform) {
						Object_DirectionAndDistanceToMeshCenter(
							objectIdx, currentTargetObjIdx,
							(uint16_t)g_players[playerIdx].selectedTargetComponent);
					} else {
						pai_ObjectRefDirectionToObjectRef(objectIdx, currentTargetObjIdx);
					}

#ifdef XWA_MODERN
					lockRange =
						(uint32_t)XwaWarheadLock_Value(objectIdx, XWA_WARHEAD_LOCK_RANGE_SMALL, 101805);
#else
					lockRange = 101805u;
#endif
					if (currentTargetObjIdx >= g_activeRegionObjectSlotStart &&
						currentTargetObjIdx < g_activeRegionCraftObjectSlotEnd) {
						if (g_objectTable[currentTargetObjIdx].genusId == GENUS_Starship ||
							g_objectTable[currentTargetObjIdx].genusId == GENUS_Platform ||
							g_objectTable[currentTargetObjIdx].genusId == GENUS_Container ||
							g_objectTable[currentTargetObjIdx].genusId == GENUS_Freighter) {
#ifdef XWA_MODERN
							lockRange =
								(uint32_t)XwaWarheadLock_Value(objectIdx, XWA_WARHEAD_LOCK_RANGE_BIG, 244332);
#else
							lockRange = 244332u;
#endif
						} else if (g_objectTable[currentTargetObjIdx].genusId == GENUS_Transport) {
#ifdef XWA_MODERN
							lockRange = (uint32_t)XwaWarheadLock_Value(
								objectIdx, XWA_WARHEAD_LOCK_RANGE_TRANSPORT, 162888);
#else
							lockRange = 162888u;
#endif
						}
					}

					if (g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].genusId ==
							GENUS_Starship ||
						g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].genusId ==
							GENUS_Platform) {
						targetingScore = (uint16_t)Targeting_ScoreCandidate(
							currentTargetObjIdx, 0, playerIdx,
							(uint16_t)g_players[playerIdx].selectedTargetComponent);
					} else {
						targetingScore =
							(uint16_t)Targeting_ScoreCandidate(currentTargetObjIdx, 0, playerIdx, 0xffffu);
					}

					if ((uint32_t)trig2_polardistance < lockRange && targetingScore) {
						g_curCraft->warheadLockTicks =
							(uint16_t)(g_curCraft->warheadLockTicks + (uint16_t)g_elapsedTicks);
						if ((int16_t)g_curCraft->warheadLockTicks < 0) {
							g_curCraft->warheadLockTicks = 708;
						}

						if (currentTargetObjIdx >= g_activeRegionObjectSlotStart &&
							currentTargetObjIdx < g_activeRegionCraftObjectSlotEnd) {
							CraftData* targetCraft;

							targetCraft = g_objectTable[currentTargetObjIdx].mobj->pCraft;
							if (targetCraft->cmTypeId == 1 && targetCraft->chaffActiveTimer != 0) {
#ifdef XWA_MODERN
								/* Chaff halves the lock's growth with any step size. */
								g_curCraft->warheadLockTicks =
									(uint16_t)(g_curCraft->warheadLockTicks -
											   (uint16_t)XwaModernFlightTiming_ScaleStepTicks(
												   g_gameTime, (uint16_t)g_elapsedTicks, 1, 2));
#else
								g_curCraft->warheadLockTicks = (uint16_t)(g_curCraft->warheadLockTicks -
																		  ((uint16_t)g_elapsedTicks >> 1));
#endif
							}
						}

						{
							ModelDefIndex missileBoatModelIndex;

							missileBoatModelIndex = (ModelDefIndex)GetModelDefIndexFromType(OBJ_MissileBoat);
							modelIndex =
								(ModelDefIndex)GetModelDefIndexFromType(g_objectTable[objectIdx].objectType);
							lockThreshold = (uint16_t)(modelIndex != missileBoatModelIndex ? 708u : 354u);
#ifdef XWA_MODERN
							/* A mod can change how long a lock takes for each craft. It
							   only changes the HUD and the sounds, not the warhead's
							   homing. */
							lockThreshold = (uint16_t)XwaWarheadLock_Value(objectIdx, XWA_WARHEAD_LOCK_TICKS,
																		   lockThreshold);
#endif
						}
						lockTicks = (int16_t)g_curCraft->warheadLockTicks;
						if (lockTicks >= (int)lockThreshold) {
							g_players[playerIdx].missileLockState = 3;
						} else {
							g_players[playerIdx].missileLockState = 2;
						}

						if (playerIdx == g_localPlayer && !g_fsfxEnemyFighterAttackCalloutPlayed &&
#ifdef XWA_MODERN
							!g_flightSimSideEffectsSuppressed &&
#endif
							lockTicks >= (int)(lockThreshold >> 1) && lockTicks < (int)lockThreshold &&
							(g_objectTable[currentTargetObjIdx].genusId == GENUS_Starship ||
							 g_objectTable[currentTargetObjIdx].genusId == GENUS_Platform ||
							 g_objectTable[currentTargetObjIdx].genusId == GENUS_Container ||
							 g_objectTable[currentTargetObjIdx].genusId == GENUS_Freighter)) {
							unsigned int scanObjIdx;

							for (scanObjIdx = g_activeRegionObjectSlotStart;
								 (uint16_t)scanObjIdx < g_activeRegionCraftObjectSlotEnd; ++scanObjIdx) {
								ObjectRecord* scanObj;
								MobileObject* scanMobj;
								CraftData* scanCraft;
								uint16_t groupIdx;

								scanObj = &g_objectTable[(uint16_t)scanObjIdx];
								if (scanObj->genusId != GENUS_Fighter) {
									continue;
								}

								scanMobj = scanObj->mobj;
								if (scanMobj == NULL) {
									continue;
								}

								scanCraft = scanMobj->pCraft;
								if (scanCraft == NULL || scanCraft->aiController.targetObjIdx != playerIdx) {
									continue;
								}

								for (groupIdx = 0; groupIdx < scanCraft->cannonClassCount; ++groupIdx) {
									if (scanCraft->laserLinkMode[groupIdx] != 0) {
										fsfx_speakorderack(g_localPlayer, -1, 34, 3, 0xffffu, 0xffffu);
										g_fsfxEnemyFighterAttackCalloutPlayed = 1;
										break;
									}
								}
							}
						}
					} else {
						if ((int16_t)g_curCraft->warheadLockTicks > 0) {
#ifdef XWA_MODERN
							/* A lost lock falls 1.5 ticks per tick with any step size. */
							g_curCraft->warheadLockTicks =
								(uint16_t)(g_curCraft->warheadLockTicks -
										   (uint16_t)XwaModernFlightTiming_ScaleStepTicks(
											   g_gameTime, (uint16_t)g_elapsedTicks, 1, 2) -
										   (uint16_t)g_elapsedTicks);
#else
							g_curCraft->warheadLockTicks =
								(uint16_t)(g_curCraft->warheadLockTicks - ((uint16_t)g_elapsedTicks >> 1) -
										   (uint16_t)g_elapsedTicks);
#endif
							if ((int16_t)g_curCraft->warheadLockTicks < 0) {
								g_curCraft->warheadLockTicks = 0;
							}
						}
						g_players[playerIdx].missileLockState = 0;
					}
				}
			}
			{
				uint16_t beamTargetObjIdx;

				beamTargetObjIdx = 0xffffu;
				if ((g_curCraft->workingSubsystems & 0x100u) != 0 && g_curCraft->beamActive != 0 &&
					g_curCraft->beamTypeId != 0 && g_players[playerIdx].regionSessionId == 0) {
					if (g_players[playerIdx].beamFireCooldownTimer == 0) {
						int16_t beamPresent;

						g_players[playerIdx].beamFireCooldownTimer = 59;
						beamPresent = (int16_t)(g_curCraft->beamPresent - 125);
						if (beamPresent < 0) {
							beamPresent = 0;
						}
						g_curCraft->beamPresent = (uint16_t)beamPresent;
						if (beamPresent == 0 && g_curCraft->beamActive != 0) {
							g_curCraft->beamActive = 0;
							g_curCraft->beamTimer = 0;
							if (playerIdx == g_localPlayer) {
								msg_emitInFlightMessage(g_curCraft->beamTypeId + 307, g_localPlayer);
							}
						}
					}

					if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
						uint16_t currentTargetObjIdx;

						currentTargetObjIdx = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;
						if (currentTargetObjIdx >= g_activeRegionObjectSlotStart &&
							currentTargetObjIdx < g_activeRegionCraftObjectSlotEnd &&
							g_objectTable[currentTargetObjIdx].mobj->pCraft->craftState ==
								CRAFT_STATE_NORMAL &&
							Targeting_ScoreCandidate(currentTargetObjIdx, 0, playerIdx, 0xffffu) &&
							(uint32_t)g_targetRangeScore < 0x20000u) {
							beamTargetObjIdx = currentTargetObjIdx;
						}
					}

					if (beamTargetObjIdx != 0xffffu) {
						CraftData* targetCraft;

						targetCraft = g_objectTable[(uint16_t)beamTargetObjIdx].mobj->pCraft;
						if (g_curCraft->beamTypeId == 1 || g_curCraft->beamTypeId == 2) {
							if (targetCraft->cmTypeId == 1 && targetCraft->chaffActiveTimer != 0) {
								if (playerIdx == g_localPlayer &&
									Hud_GetSystemMessagePaneState() != MSG_BEAM_DISRUPTED) {
									msg_emitInFlightMessage(MSG_BEAM_DISRUPTED, playerIdx);
								}
								beamTargetObjIdx = 0xffffu;
							} else {
								targetCraft->beamEffectAccum[g_curCraft->beamTypeId] +=
									(uint16_t)g_curCraft->beamTimer;
							}
						}
					}

					if (playerIdx == g_localPlayer) {
						g_localBeamTargetObjIdx = beamTargetObjIdx;
						fsfx_UpdateBeamSystemLoop(1, playerIdx);
					}
				} else if (playerIdx == g_localPlayer) {
					g_localBeamTargetObjIdx = beamTargetObjIdx;
					if ((g_curCraft->systemFlags & 0x100u) != 0) {
						fsfx_UpdateBeamSystemLoop(0, playerIdx);
					}
				}
			}

			shieldRechargeRate = 20;
#ifdef XWA_MODERN
			XwaShieldRecharge_Rate(objectIdx, 0, &shieldRechargeRate);
#endif
			for (scanObjIdx = g_activeRegionObjectSlotStart;
#ifdef XWA_MODERN
				 (uint16_t)scanObjIdx < XwaCraftSlots_End();
#else
				 (uint16_t)scanObjIdx < g_activeRegionCraftObjectSlotEnd;
#endif
				 ++scanObjIdx) {
				if (g_missionHeader.body.missionType != XWA_MISSION_TYPE_DEATH_STAR) {
					if (g_objectTable[(uint16_t)scanObjIdx].objectType != OBJ_None &&
						(g_objectTable[(uint16_t)scanObjIdx].genusId == GENUS_Starship ||
						 g_objectTable[(uint16_t)scanObjIdx].genusId == GENUS_Platform) &&
						Object_IsHostileToTeam(objectIdx, g_objectTable[(uint16_t)scanObjIdx].mobj->team)) {
						collide_ApplyHostileProximityWeaponDisruption(objectIdx, (uint16_t)scanObjIdx);
					}
				}
			}
		} else {
			if (!doPeriodicPowerUpdate) {
				continue;
			}
			g_curCraft = g_objectTable[objectIdx].mobj->pCraft;
			if (g_objectTable[objectIdx].genusId == GENUS_Fighter) {
				AiController* ai;
				uint16_t groupAI;

				ai = pai_GetEffectiveAIController(g_curCraft);
				g_curCraft->shieldRedirect = 2;
				g_curCraft->laserRedirect = 2;
				if ((g_curCraft->systemFlags & 1u) != 0) {
					int shieldMax;

					groupAI = g_missionFlightGroups[g_objectTable[objectIdx].flightGroupIdx].fg.groupAI;
					if (ai->maneuverMode == 32) {
						if (groupAI == 5) {
							g_curCraft->shieldRedirect = 0;
						} else if (groupAI == 4 || groupAI == 3) {
							g_curCraft->shieldRedirect = 1;
						} else {
							g_curCraft->shieldRedirect = 2;
						}
						g_curCraft->laserRedirect = 3;
					}

#ifdef XWA_MODERN
					shieldMax =
						(XwaMissionSettings_AiShieldsChargeToFull() ? 2 : 4) *
						XwaStatsProfiles_Value(
							objectIdx, XWA_STATS_SHIELDS,
							g_modelDefs[g_objectTable[objectIdx].mobj->pCraft->modelDefIndex].shieldStrength);
#else
					shieldMax =
						4 * g_modelDefs[g_objectTable[objectIdx].mobj->pCraft->modelDefIndex].shieldStrength;
#endif
					if (g_curCraft->shieldFront < shieldMax) {
						int chargeBudget;
						int16_t totalLaserCharge;
						uint16_t drainSlotIdx;
						unsigned int budgetTicks;
						int shieldStep;

						if (g_curCraft->laserRedirect == 2) {
							g_curCraft->laserRedirect = 4;
						}
						if (g_curCraft->shieldFront <= 0) {
							if (g_curCraft->shieldRedirect == 2) {
								g_curCraft->shieldRedirect = 4;
							}
							if (groupAI < 2u) {
								chargeBudget = 250;
							} else {
								chargeBudget = groupAI < 3u ? 500 : 10000;
							}
						} else {
							if (groupAI < 2u) {
								chargeBudget = 0;
							} else {
								uint16_t mask;

								if (groupAI == 5) {
									mask = 1;
								} else if (groupAI == 4) {
									mask = 3;
								} else {
									mask = groupAI == 3 ? 7 : 15;
								}
								chargeBudget = 100 * ((g_missionElapsedClock.time[2] & mask) == mask);
							}
						}

						totalLaserCharge = 0;
						for (drainSlotIdx = 0; drainSlotIdx < g_curCraft->laserSlotCount; ++drainSlotIdx) {
							if ((int8_t)g_curCraft->warheadData[drainSlotIdx].laserCharge > 0) {
								totalLaserCharge =
									(int16_t)(totalLaserCharge +
											  (int8_t)g_curCraft->warheadData[drainSlotIdx].laserCharge);
							}
						}

						shieldStep = g_objectTable[objectIdx].objectType == OBJ_MissileBoat ? 32 : 4;
						for (drainSlotIdx = 0, budgetTicks = 0;
							 totalLaserCharge != 0 && budgetTicks < (uint16_t)chargeBudget; ++budgetTicks) {
							if ((int8_t)g_curCraft->warheadData[drainSlotIdx].laserCharge > 0) {
								--totalLaserCharge;
								g_curCraft->warheadData[drainSlotIdx].laserCharge =
									(uint8_t)(g_curCraft->warheadData[drainSlotIdx].laserCharge - 1u);
								g_curCraft->shieldFront += shieldStep;
								if (g_curCraft->shieldFront >= shieldMax) {
									totalLaserCharge = 0;
								}
							}
							++drainSlotIdx;
							if (drainSlotIdx >= g_curCraft->laserSlotCount) {
								drainSlotIdx = 0;
							}
						}
					}
				}

				if (g_curCraft->laserRedirect == 2) {
					int16_t totalCharge;
					uint16_t chargedSlotCount;
					uint16_t slotIdx;

					totalCharge = 0;
					chargedSlotCount = 0;
					for (slotIdx = 0; slotIdx < g_curCraft->laserSlotCount; ++slotIdx) {
						if (g_curCraft->warheadData[slotIdx].weaponType != 0) {
							totalCharge =
								(int16_t)(totalCharge + (int8_t)g_curCraft->warheadData[slotIdx].laserCharge);
							++chargedSlotCount;
						}
					}
					if (chargedSlotCount != 0) {
						int average;

						average = totalCharge / (int)chargedSlotCount;
						if ((int16_t)average < 32) {
							g_curCraft->laserRedirect = 4;
						} else {
							g_curCraft->laserRedirect = (uint8_t)(((int16_t)average < 96) + 2);
						}
					}
				}

				shieldRechargeRate = 20;
			} else {
				int liveShieldGenerators;

				g_curCraft->shieldRedirect = 2;
				g_curCraft->laserRedirect = 2;

				liveShieldGenerators = 0;
				if (g_flightDifficulty >= 1u && g_objectTable[objectIdx].genusId == GENUS_Starship) {
					if (g_objectTable[objectIdx].objectType == OBJ_Interdictor2 ||
						g_objectTable[objectIdx].objectType == OBJ_VictoryStarDestroyer2 ||
						g_objectTable[objectIdx].objectType == OBJ_VictoryStarDestroyer2_149 ||
						g_objectTable[objectIdx].objectType == OBJ_ImperialStarDestroyer2 ||
						g_objectTable[objectIdx].objectType == OBJ_ImperialStarDestroyer2_150 ||
						g_objectTable[objectIdx].objectType == OBJ_SuperStarDestroyer) {
						int meshCount;
						int meshIdx;

						meshCount = ModelMesh_GetObjectTypeMeshCount(g_objectTable[objectIdx].objectType);
						for (meshIdx = 0; meshIdx < meshCount; ++meshIdx) {
							if (ModelMesh_GetObjectTypeMeshType(g_objectTable[objectIdx].objectType,
																meshIdx) == MESH_ShieldGenerator &&
								g_curCraft->componentHp[meshIdx] != 0) {
								++liveShieldGenerators;
							}
						}
					} else {
						liveShieldGenerators = 1;
					}
					g_curCraft->shieldRedirect = 3;
				}
				if (g_objectTable[objectIdx].playerOwnerIdx == -1) {
					shieldRechargeRate = 5 * liveShieldGenerators;
				} else {
					shieldRechargeRate = 20;
				}
			}
#ifdef XWA_MODERN
			XwaShieldRecharge_Rate(objectIdx, 1, &shieldRechargeRate);
#endif
		}

		if (doPeriodicPowerUpdate) {
			g_curCraft = g_objectTable[objectIdx].mobj->pCraft;

			if (g_objectTable[objectIdx].objectType == OBJ_YWing) {
				shieldRechargeRate *= 2;
			}

			if ((g_curCraft->workingSubsystems & 1u) != 0 && shieldRechargeRate != 0) {
				int shieldDelta;

				shieldDelta = shieldRechargeRate * ((int)g_curCraft->shieldRedirect - 2);
				if (shieldDelta != 0) {
					if (g_curCraft->shieldDistribMode == 0) {
						int maxShield;

						g_curCraft->shieldFront += shieldDelta;
#ifdef XWA_MODERN
						/* A mod can double the cap of a starfighter's
						   shields. */
						maxShield =
							2 * XwaShieldRecharge_MaxShield(
									objectIdx, XwaStatsProfiles_Value(
												   objectIdx, XWA_STATS_SHIELDS,
												   g_modelDefs[g_curCraft->modelDefIndex].shieldStrength));
#else
						maxShield = 2 * g_modelDefs[g_curCraft->modelDefIndex].shieldStrength;
#endif
						if (g_curCraft->shieldFront < 0) {
							g_curCraft->shieldFront = 0;
						}
						if (g_curCraft->shieldFront > maxShield) {
							g_curCraft->shieldFront = maxShield;
						}
					} else if (g_curCraft->shieldDistribMode == 2) {
						int maxShield;

						g_curCraft->shieldRear += shieldDelta;
#ifdef XWA_MODERN
						/* A mod can double the cap of a starfighter's
						   shields. */
						maxShield =
							2 * XwaShieldRecharge_MaxShield(
									objectIdx, XwaStatsProfiles_Value(
												   objectIdx, XWA_STATS_SHIELDS,
												   g_modelDefs[g_curCraft->modelDefIndex].shieldStrength));
#else
						maxShield = 2 * g_modelDefs[g_curCraft->modelDefIndex].shieldStrength;
#endif
						if (g_curCraft->shieldRear < 0) {
							g_curCraft->shieldRear = 0;
						}
						if (g_curCraft->shieldRear > maxShield) {
							g_curCraft->shieldRear = maxShield;
						}
					} else {
						int maxShield;

						g_curCraft->shieldFront += shieldDelta / 2;
#ifdef XWA_MODERN
						maxShield =
							2 * XwaStatsProfiles_Value(objectIdx, XWA_STATS_SHIELDS,
													   g_modelDefs[g_curCraft->modelDefIndex].shieldStrength);
#else
						maxShield = 2 * g_modelDefs[g_curCraft->modelDefIndex].shieldStrength;
#endif
						if (g_curCraft->shieldFront < 0) {
							g_curCraft->shieldFront = 0;
						}
						if (g_curCraft->shieldFront > maxShield) {
							g_curCraft->shieldFront = maxShield;
						}
						g_curCraft->shieldRear += shieldDelta / 2;
#ifdef XWA_MODERN
						maxShield =
							2 * XwaStatsProfiles_Value(objectIdx, XWA_STATS_SHIELDS,
													   g_modelDefs[g_curCraft->modelDefIndex].shieldStrength);
#else
						maxShield = 2 * g_modelDefs[g_curCraft->modelDefIndex].shieldStrength;
#endif
						if (g_curCraft->shieldRear < 0) {
							g_curCraft->shieldRear = 0;
						}
						if (g_curCraft->shieldRear > maxShield) {
							g_curCraft->shieldRear = maxShield;
						}
					}
				}
			}

			if ((g_curCraft->workingSubsystems & 0x10u) != 0) {
				uint16_t slotIdx;

				for (slotIdx = 0; slotIdx < g_curCraft->laserSlotCount; ++slotIdx) {
					if (g_curCraft->warheadData[slotIdx].weaponType != 0 &&
						g_curCraft->warheadData[slotIdx].weaponType < 4u) {
						int16_t chargeBasis;
						int16_t chargeDelta;

						chargeBasis = (int16_t)((int)g_curCraft->laserRedirect - 2);
						if (g_curCraft->slamActive != 0) {
							chargeBasis -= 4;
						}
						chargeDelta = (int16_t)(2 * chargeBasis);
						if (g_objectTable[objectIdx].objectType == OBJ_TIEFighter ||
							g_objectTable[objectIdx].objectType == OBJ_TIEBomber) {
							chargeDelta = (int16_t)(3 * chargeBasis);
						}
#ifdef XWA_MODERN
						XwaWeaponRates_Recharge(objectIdx, slotIdx, chargeBasis, &chargeDelta);
#endif
						g_curCraft->warheadData[slotIdx].laserCharge =
							(uint8_t)(g_curCraft->warheadData[slotIdx].laserCharge + chargeDelta);
						if (chargeDelta < 0 && (int8_t)g_curCraft->warheadData[slotIdx].laserCharge < 0) {
							g_curCraft->warheadData[slotIdx].laserCharge = 0;
						}
						if (chargeDelta > 0 && (int8_t)g_curCraft->warheadData[slotIdx].laserCharge < 0) {
							g_curCraft->warheadData[slotIdx].laserCharge = 127;
						}
					}
				}
			}

			if (g_curCraft->slamActive != 0) {
				int anyLaserCharge;
				uint16_t slotIdx;

				anyLaserCharge = 0;
				for (slotIdx = 0; slotIdx < g_curCraft->laserSlotCount; ++slotIdx) {
					if ((int8_t)g_curCraft->warheadData[slotIdx].laserCharge > 0) {
						anyLaserCharge = 1;
					}
				}
				if (!anyLaserCharge) {
					g_curCraft->slamActive = 0;
					msg_emitInFlightMessage(MSG_OVERDRIVE_OFF, g_localPlayer);
#ifdef XWA_MODERN
					/* The same sound as when the player turns SLAM off. Slot
					   130 of the original game has no sound. */
					fsfx_PlaySound(XwaSlam_OffSound(), 0xffffu, (unsigned int)g_localPlayer);
#else
					fsfx_PlaySound(130, 0xffffu, (unsigned int)g_localPlayer);
#endif
				}
			}

			if ((g_curCraft->workingSubsystems & 0x100u) != 0) {
				int16_t beamPresent;

				beamPresent = (int16_t)(g_curCraft->beamPresent + 125 * ((int)g_curCraft->beamLevel - 2));
				if (beamPresent < 0) {
					beamPresent = 0;
				}
				if (beamPresent > 9999) {
					beamPresent = 9999;
				}
				g_curCraft->beamPresent = (uint16_t)beamPresent;
				if (beamPresent == 0 && g_curCraft->beamActive != 0) {
					g_curCraft->beamActive = 0;
					g_curCraft->beamTimer = 0;
					if (g_objectTable[objectIdx].playerOwnerIdx == g_localPlayer) {
						msg_emitInFlightMessage(g_curCraft->beamTypeId + 307, g_localPlayer);
					}
				}
			}

			if (g_curCraft->chaffActiveTimer != 0) {
				g_curCraft->chaffActiveTimer = (uint16_t)(g_curCraft->chaffActiveTimer - 1u);
				if (g_curCraft->cmTypeId == 1 && g_curCraft->chaffActiveTimer == 0 &&
					g_objectTable[objectIdx].playerOwnerIdx != -1) {
					msg_emitInFlightMessage(MSG_CHAFF_DONE, g_objectTable[objectIdx].playerOwnerIdx);
				}
			}
		}
	}

	for (objectIdx = g_activeRegionObjectSlotStart;
#ifdef XWA_MODERN
		 (uint16_t)objectIdx < XwaCraftSlots_End();
#else
		 (uint16_t)objectIdx < g_activeRegionCraftObjectSlotEnd;
#endif
		 ++objectIdx) {
		if (g_objectTable[objectIdx].objectType == OBJ_None) {
			continue;
		}
		if (g_objectTable[objectIdx].mobj->state != 0) {
			continue;
		}

		g_curCraft = g_objectTable[objectIdx].mobj->pCraft;
		if (g_curCraft->craftState != CRAFT_STATE_DESTROYED && g_curCraft->craftState != CRAFT_STATE_DYING &&
			g_curCraft->weaponFireInhibitTimer == 0) {
			uint16_t slotIdx;
			uint16_t launcherIdx;

			if (g_curCraft->beamEffectAccum[2] == 0) {
				uint16_t groupIdx;

				for (groupIdx = 0; groupIdx < g_curCraft->cannonClassCount; ++groupIdx) {
					int16_t cooldown;

					cooldown = (int16_t)g_curCraft->laserFireCooldownTicks[groupIdx];
					if (cooldown != 0) {
						cooldown = (int16_t)(cooldown - (int16_t)g_elapsedTicks);
						if (cooldown < 0) {
							cooldown = 0;
						}
						g_curCraft->laserFireCooldownTicks[groupIdx] = (uint16_t)cooldown;
					}

					if (g_objectTable[objectIdx].playerOwnerIdx == -1 && cooldown < (int16_t)g_elapsedTicks &&
						g_curCraft->laserLinkMode[groupIdx] != 0) {
						if ((g_curCraft->workingSubsystems & 0x10u) != 0 &&
							g_curCraft->craftState == CRAFT_STATE_NORMAL) {
							laser_firelasersystem(objectIdx, groupIdx, -1, 1u);
						}
						--g_curCraft->laserLinkMode[groupIdx + 3];
						g_curCraft->laserFireCooldownTicks[groupIdx] =
							(uint16_t)(g_curCraft->laserFireCooldownTicks[groupIdx] +
									   2u * (uint16_t)g_elapsedTicks);
						g_curCraft->laserLastFireTimestamp[groupIdx] += 2u * (uint16_t)g_elapsedTicks;
						if (g_curCraft->laserLinkMode[groupIdx + 3] == 0) {
							g_curCraft->laserLinkMode[groupIdx] = 0;
						}
					}
				}
			}

			for (slotIdx = 0; slotIdx < g_curCraft->laserSlotCount; ++slotIdx) {
				if (g_curCraft->warheadData[slotIdx].weaponType >= 4u &&
					g_curCraft->warheadData[slotIdx].turretTargetObjIdx != -1) {
					laser_firewarheadlauncher(objectIdx, slotIdx,
											  (uint16_t)g_curCraft->warheadData[slotIdx].turretTargetObjIdx);
				}
			}

			for (launcherIdx = 0; launcherIdx < g_curCraft->warheadLauncherCount; ++launcherIdx) {
				int16_t cooldown;

				cooldown = (int16_t)g_curCraft->warheadLauncherCooldownTicks[launcherIdx];
				if (cooldown != 0) {
					cooldown = (int16_t)(cooldown - (int16_t)g_elapsedTicks);
					if (cooldown < 0) {
						cooldown = 0;
					}
					g_curCraft->warheadLauncherCooldownTicks[launcherIdx] = (uint16_t)cooldown;
				}
			}
		}
	}

	for (objectIdx = g_objScanStart; (uint16_t)objectIdx < g_regionStaticObjectSlotEnd; ++objectIdx) {
		if (g_objectTable[objectIdx].objectType != OBJ_None &&
			g_objectTable[objectIdx].genusId == GENUS_Mine) {
			laser_UpdateMineWeaponFire(objectIdx);
		}
	}
}

// FUNCTION: XWA 0x491EB0
int laser_createprojectile(unsigned int firerObjIdx, int weaponSlotIdx, ObjectTypeId projectileType,
						   int playerIdx) {
	int projectileGenus;
	uint16_t projectileObjIdx;
	ObjectRecord* firerObj;
	CraftData* firerCraft;
	WarheadGuidanceState* guidance;
	ModelDefIndex firerModelIndex;
	uint16_t firerObjectType;
	int turretSeatIdx;
	ModelHardpointCoord localSide;
	ModelHardpointCoord localUp;
	ModelHardpointCoord localFwd;
	int spawnX;
	int spawnY;
	int spawnZ;
	unsigned int projectileTypeIdx;

#ifdef XWA_MODERN
	if (XwaMissionSettings_NoFireFromDestroyedHardpoints() && g_curCraft != NULL && weaponSlotIdx >= 0 &&
		weaponSlotIdx < XWA_CRAFT_WEAPON_SLOT_COUNT) {
		const uint8_t meshIdx =
			g_modelDefs[g_curCraft->modelDefIndex].weaponHardpoints[weaponSlotIdx].meshIdx;

		if (meshIdx < XWA_CRAFT_MESH_SLOT_COUNT && g_curCraft->componentHp[meshIdx] == 0) {
			return 0xffff;
		}
	}
#endif
	if (playerIdx != -1) {
		uint16_t slotEnd;

		projectileGenus = GENUS_PlayerProjectile;
#ifdef XWA_MODERN
		/* Each player's block has the size of the mod's player_projectiles. */
		projectileObjIdx = (uint16_t)(g_objectSlotRangeByGenus[GENUS_PlayerProjectile].next +
									  XwaObjectLimits_PlayerProjectiles() * (uint32_t)playerIdx);
		slotEnd = (uint16_t)(projectileObjIdx + XwaObjectLimits_PlayerProjectiles());
#else
		projectileObjIdx =
			(uint16_t)(g_objectSlotRangeByGenus[GENUS_PlayerProjectile].next + 12u * (uint32_t)playerIdx);
		slotEnd = (uint16_t)(projectileObjIdx + 12u);
#endif
		if (g_projectileWarheadClassByType[projectileType - OBJ_LaserRebel] != 0) {
			projectileObjIdx = (uint16_t)(projectileObjIdx + 8u);
		}

		while (projectileObjIdx < slotEnd) {
			if (g_objectTable[projectileObjIdx].objectType == OBJ_None) {
				g_objectTable[projectileObjIdx].mobj->sourceObjIdx = -1;
				g_objectTable[projectileObjIdx].mobj->instanceExtent = 0;
				break;
			}
			++projectileObjIdx;
		}
		if (projectileObjIdx >= slotEnd) {
			projectileObjIdx = (uint16_t)(g_objectSlotRangeByGenus[GENUS_PlayerProjectile].next +
										  g_playerProjectileSlotsTotal);
			slotEnd = (uint16_t)(projectileObjIdx + g_sharedPlayerProjectileSlotsPerRegion);
			if (projectileObjIdx >= slotEnd) {
				return 0xffff;
			}
			while (projectileObjIdx < slotEnd) {
				if (g_objectTable[projectileObjIdx].objectType == OBJ_None) {
					g_objectTable[projectileObjIdx].mobj->sourceObjIdx = -1;
					g_objectTable[projectileObjIdx].mobj->instanceExtent = 0;
					break;
				}
				++projectileObjIdx;
			}
			if (projectileObjIdx >= slotEnd) {
				return 0xffff;
			}
		}

		collide_ResetObjectProximityForSlot(projectileObjIdx);
		if (g_flightPlayerCount > 1 || g_filmRecording || g_filmPlaybackMode) {
			g_objectTable[projectileObjIdx].objectSignature = 1;
		}
	} else {
		projectileGenus = GENUS_NpcProjectile;
		projectileObjIdx = Object_AllocSlotForGenus(GENUS_NpcProjectile);
	}
	if (projectileObjIdx != 0xffffu) {

		memset(g_objectTable[projectileObjIdx].mobj, 0, offsetof(MobileObject, pWarheadGuidance));
#ifdef XWA_MODERN
		/* Player projectile slots bypass Object_AllocSlotForGenus. */
		if (playerIdx != -1) {
			XwaObjectMovement_ResetFraction(g_objectTable[projectileObjIdx].mobj);
		}
#endif
		g_objectTable[projectileObjIdx].mobj->sourceObjIdx = -1;
		g_objectTable[projectileObjIdx].mobj->instanceExtent = 0;

		firerObj = &g_objectTable[firerObjIdx];
		firerObjectType = firerObj->objectType;
#ifdef XWA_MODERN
		/* A mod can make every shot of some craft take the weapon of the
		   craft's side. The player's projectile slot above was chosen with the
		   original type. */
		if (XwaCraftWeapons_SwitchByIff(firerObjectType) == 1) {
			projectileType = (ObjectTypeId)XwaCraftWeapons_IffWeaponType((int)firerObjIdx, projectileType);
		}
#endif

		projectileTypeIdx = (unsigned int)(projectileType - OBJ_LaserRebel);
		g_objectTable[projectileObjIdx].mobj->state = 1;
		g_objectTable[projectileObjIdx].genusId = projectileGenus;
		g_objectTable[projectileObjIdx].objectType = projectileType;
		g_objectTable[projectileObjIdx].regionIdx = (uint8_t)regionIdx;
		g_objectTable[projectileObjIdx].typeSpecificWord = 0;
		g_objectTable[projectileObjIdx].mobj->framesAlive = 1;
		g_objectTable[projectileObjIdx].mobj->sourceObjIdx = (int16_t)firerObjIdx;
		g_objectTable[projectileObjIdx].mobj->sourceObjectType = firerObjectType;
		firerModelIndex = (ModelDefIndex)GetModelDefIndexFromType(firerObjectType);
		g_objectTable[projectileObjIdx].mobj->iff = firerObj->mobj->iff;
#ifdef XWA_MODERN
		/* A mod can set the bolt's markings from the firing craft's markings,
		   so the bolt can take the craft's colour. Without settings they are 0,
		   as in the stock game. */
		g_objectTable[projectileObjIdx].mobj->nodeSwitchIndex =
			XwaCraftWeapons_BoltMarkings(firerObjectType, firerObj->mobj->nodeSwitchIndex, projectileType);
#endif
#ifdef XWA_MODERN
		if (playerIdx != -1 && g_players[playerIdx].objectIndex == (int)firerObjIdx) {
#else
		if (g_players[playerIdx].objectIndex == (int)firerObjIdx) {
#endif
			turretSeatIdx = g_players[playerIdx].currentSeatIdx - 1;
		} else {
			turretSeatIdx = -1;
		}

		if (turretSeatIdx == -1) {
			g_objectTable[projectileObjIdx].pitch = firerObj->pitch;
			g_objectTable[projectileObjIdx].roll = firerObj->roll;
			g_objectTable[projectileObjIdx].yaw = firerObj->yaw;
			g_objectTable[projectileObjIdx].angleD = 0;
		} else {
			CraftData* turretCraft;

			turretCraft = g_objectTable[g_players[playerIdx].objectIndex].mobj->pCraft;
			g_objectTable[projectileObjIdx].pitch = turretCraft->turretAim.aimAngleA[turretSeatIdx];
			g_objectTable[projectileObjIdx].roll = firerObj->roll;
			g_objectTable[projectileObjIdx].angleD = 0;
			g_objectTable[projectileObjIdx].yaw = turretCraft->turretAim.aimAngleB[turretSeatIdx];
		}

		guidance = g_objectTable[projectileObjIdx].mobj->pWarheadGuidance;
#ifdef XWA_MODERN
		/* A mod's weapon profile can change the speed, the power and the
		   lifetime. It also sets how much of the firing craft's speed is added
		   to the power. */
		{
			const uint16_t speed =
				(uint16_t)XwaWeaponStats_Value((int)firerObjIdx, projectileType, XWA_WEAPON_STAT_SPEED,
											   g_projectileSpeedByType[projectileTypeIdx]);
			const int power = XwaWeaponStats_Value((int)firerObjIdx, projectileType, XWA_WEAPON_STAT_POWER,
												   g_projectileDamageByType[projectileTypeIdx]);
			uint16_t lifetimeTimer;

			if (g_objectTable[projectileObjIdx].objectType == OBJ_WarheadSpaceBomb) {
				g_objectTable[projectileObjIdx].mobj->speed = firerObj->mobj->speed;
				guidance->minSpeed = (uint16_t)(g_objectTable[projectileObjIdx].mobj->speed + speed);
			} else {
				g_objectTable[projectileObjIdx].mobj->speed = (uint16_t)(firerObj->mobj->speed + speed);
				guidance->minSpeed = g_objectTable[projectileObjIdx].mobj->speed;
			}

			if (firerObj->genusId != GENUS_PilotDroid || g_projectileWarheadClassByType[projectileTypeIdx]) {
				g_objectTable[projectileObjIdx].mobj->damageAmount =
					power + (int)firerObj->mobj->speed *
								XwaWeaponStats_Value((int)firerObjIdx, projectileType,
													 XWA_WEAPON_STAT_POWER_SPEED_PERCENT, 100) /
								100;
				if ((uint32_t)g_objectTable[projectileObjIdx].mobj->damageAmount < (uint32_t)power) {
					g_objectTable[projectileObjIdx].mobj->damageAmount = power;
				}
			} else {
				g_objectTable[projectileObjIdx].mobj->damageAmount = (uint32_t)power >> 2;
			}

			lifetimeTimer =
				(uint16_t)(236u * (uint16_t)XwaWeaponStats_Value(
									  (int)firerObjIdx, projectileType, XWA_WEAPON_STAT_DURATION_SECONDS,
									  g_projectileLifetimeSecondsByType[projectileType - OBJ_LaserRebel]));
			lifetimeTimer =
				(uint16_t)(lifetimeTimer +
						   MATH2_fraction(
							   (uint16_t)XwaWeaponStats_Value(
								   (int)firerObjIdx, projectileType, XWA_WEAPON_STAT_DURATION_FRACTION,
								   g_projectileLifetimeFracQ16ByType[projectileType - OBJ_LaserRebel]),
							   236u));
			g_objectTable[projectileObjIdx].mobj->lifetimeTimer = lifetimeTimer;
		}
#else
		if (g_objectTable[projectileObjIdx].objectType == OBJ_WarheadSpaceBomb) {
			g_objectTable[projectileObjIdx].mobj->speed = firerObj->mobj->speed;
			guidance->minSpeed = (uint16_t)(g_objectTable[projectileObjIdx].mobj->speed +
											g_projectileSpeedByType[projectileTypeIdx]);
		} else {
			g_objectTable[projectileObjIdx].mobj->speed =
				(uint16_t)(firerObj->mobj->speed + g_projectileSpeedByType[projectileTypeIdx]);
			guidance->minSpeed = g_objectTable[projectileObjIdx].mobj->speed;
		}

		if (firerObj->genusId != GENUS_PilotDroid || g_projectileWarheadClassByType[projectileTypeIdx]) {
			g_objectTable[projectileObjIdx].mobj->damageAmount =
				g_projectileDamageByType[projectileTypeIdx] + firerObj->mobj->speed;
			if ((uint32_t)g_objectTable[projectileObjIdx].mobj->damageAmount <
				(uint32_t)g_projectileDamageByType[projectileTypeIdx]) {
				g_objectTable[projectileObjIdx].mobj->damageAmount =
					g_projectileDamageByType[projectileTypeIdx];
			}
		} else {
			g_objectTable[projectileObjIdx].mobj->damageAmount =
				(uint32_t)g_projectileDamageByType[projectileTypeIdx] >> 2;
		}
		{
			uint16_t lifetimeTimer;

			lifetimeTimer =
				(uint16_t)(236u * g_projectileLifetimeSecondsByType[projectileType - OBJ_LaserRebel]);
			lifetimeTimer =
				(uint16_t)(lifetimeTimer +
						   MATH2_fraction(g_projectileLifetimeFracQ16ByType[projectileType - OBJ_LaserRebel],
										  236u));
			g_objectTable[projectileObjIdx].mobj->lifetimeTimer = lifetimeTimer;
		}
#endif

		spawnX = firerObj->world_x;
		spawnY = firerObj->world_y;
		spawnZ = firerObj->world_z;
		if (turretSeatIdx == -1) {
			localSide = g_modelDefs[firerModelIndex].weaponHardpoints[(uint16_t)weaponSlotIdx].x;
			localUp = g_modelDefs[firerModelIndex].weaponHardpoints[(uint16_t)weaponSlotIdx].z;
			localFwd = g_modelDefs[firerModelIndex].weaponHardpoints[(uint16_t)weaponSlotIdx].y;
		} else {
			uint16_t turretObjectType;
			uint16_t meshCount;
			OptRotationScale* gunTurretRotScale;
			OptRotationScale* launcherRotScale;
			OptRotationScale* beamRotScale;
			ModelDefIndex turretModelIndex;
			ModelDef* turretModelDef;
			uint16_t hardpointSlot;
			uint16_t meshIdx;

			gunTurretRotScale = NULL;
			launcherRotScale = NULL;
			beamRotScale = NULL;
#ifdef XWA_MODERN
			/* A mod can give the seat its own cockpit, and the shots leave from its
			   hardpoints. */
			turretObjectType = (uint16_t)XwaGunnerSeats_Value(
				g_objectTable[g_players[playerIdx].objectIndex].objectType, turretSeatIdx,
				XWA_GUNNER_SEAT_COCKPIT, g_modelDefs[firerModelIndex].turretObjectType[turretSeatIdx]);
#else
			turretObjectType = g_modelDefs[firerModelIndex].turretObjectType[turretSeatIdx];
#endif
			meshCount = (uint16_t)ModelMesh_GetObjectTypeMeshCount(turretObjectType);
			for (meshIdx = 0; meshIdx < meshCount; ++meshIdx) {
				MeshType meshType;

				meshType = ModelMesh_GetObjectTypeMeshType(turretObjectType, meshIdx);
				switch (meshType) {
					case MESH_RotaryGunTurret:
						gunTurretRotScale = ModelMesh_GetRotScaleData(turretObjectType, meshIdx);
						break;
					case MESH_RotaryLauncher:
						launcherRotScale = ModelMesh_GetRotScaleData(turretObjectType, meshIdx);
						break;
					case MESH_RotaryBeamSystem:
						beamRotScale = ModelMesh_GetRotScaleData(turretObjectType, meshIdx);
						break;
				}
			}

			++g_players[playerIdx].gunnerHardpointToggle;
			if (g_players[playerIdx].gunnerHardpointToggle > 1u) {
				g_players[playerIdx].gunnerHardpointToggle = 0;
			}
			hardpointSlot = g_players[playerIdx].gunnerHardpointToggle;
			turretModelIndex = (ModelDefIndex)GetModelDefIndexFromType((ObjectTypeId)turretObjectType);
			turretModelDef = &g_modelDefs[turretModelIndex];
			localSide = turretModelDef->weaponHardpoints[hardpointSlot].x;
			localUp = turretModelDef->weaponHardpoints[hardpointSlot].z;
			localFwd = turretModelDef->weaponHardpoints[hardpointSlot].y;

			if (beamRotScale != NULL && launcherRotScale != NULL) {
				CraftData* turretCraft;
				Matrix3x3 out;
				float axisAngle[4];
				Vec3f vec;

				turretCraft = g_objectTable[g_players[playerIdx].objectIndex].mobj->pCraft;
				vec.y = (float)-localFwd;
				vec.z = (float)localUp;
				vec.x = (float)localSide;
				vec.x -= gunTurretRotScale->pivot.x;
				vec.y -= gunTurretRotScale->pivot.y;
				vec.z -= gunTurretRotScale->pivot.z;
				axisAngle[0] = gunTurretRotScale->rotationAxis.x * 0.000030517578f;
				axisAngle[1] = gunTurretRotScale->rotationAxis.y * 0.000030517578f;
				axisAngle[2] = gunTurretRotScale->rotationAxis.z * 0.000030517578f;
				axisAngle[3] =
					(float)(-(int16_t)turretCraft->turretAim.aimAngleA[turretSeatIdx] * 0.000095873722f);
				Math3D_BuildAxisAngleMatrix(&out, axisAngle);
				Math3D_RotateVec3(&vec, &out);

				vec.x += gunTurretRotScale->pivot.x;
				vec.y += gunTurretRotScale->pivot.y;
				vec.z += gunTurretRotScale->pivot.z;
				vec.x -= beamRotScale->pivot.x;
				vec.y -= beamRotScale->pivot.y;
				vec.z -= beamRotScale->pivot.z;
				axisAngle[0] = beamRotScale->rotationAxis.x * 0.000030517578f;
				axisAngle[1] = beamRotScale->rotationAxis.y * 0.000030517578f;
				axisAngle[2] = beamRotScale->rotationAxis.z * 0.000030517578f;
				axisAngle[3] =
					(float)((int16_t)turretCraft->turretAim.aimAngleB[turretSeatIdx] * 0.000095873722f);
				Math3D_BuildAxisAngleMatrix(&out, axisAngle);
				Math3D_RotateVec3(&vec, &out);

				vec.x = vec.x + beamRotScale->pivot.x;
				vec.y = vec.y + beamRotScale->pivot.y;
				vec.z = vec.z + beamRotScale->pivot.z;
#ifdef XWA_MODERN
				if (XwaGunnerSeats_Value(g_objectTable[g_players[playerIdx].objectIndex].objectType,
										 turretSeatIdx, XWA_GUNNER_SEAT_INVERTED, turretSeatIdx == 1)) {
#else
				if (turretSeatIdx == 1) {
#endif
					Matrix3x3 mirror = { { 1.0f, 0.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, 0.0f, -1.0f } };

					vec.x -= g_players[playerIdx].seatEyeLocalX;
					vec.y -= g_players[playerIdx].seatEyeLocalY;
					vec.z -= g_players[playerIdx].seatEyeLocalZ;
					Math3D_RotateVec3(&vec, &mirror);
					vec.x += g_players[playerIdx].seatEyeLocalX;
					vec.y += g_players[playerIdx].seatEyeLocalY;
					vec.z += g_players[playerIdx].seatEyeLocalZ;
				}

				localSide = (ModelHardpointCoord)(int)vec.x;
				localFwd = (ModelHardpointCoord)(int)-vec.y;
				localUp = (ModelHardpointCoord)(int)vec.z;
			}
		}
		pai_calcrotatedpoint(firerObj, localSide, localUp, localFwd);
		if (firerObjectType == OBJ_ImperialStarDestroyer2) {
			g_rotatedX *= 2;
			g_rotatedY *= 2;
			g_rotatedZ *= 2;
		}
		spawnX += g_rotatedX;
		spawnY += g_rotatedY;
		spawnZ += g_rotatedZ;
		g_objectTable[projectileObjIdx].mobj->prevWorldX = spawnX;
		g_objectTable[projectileObjIdx].mobj->prevWorldY = spawnY;
		g_objectTable[projectileObjIdx].mobj->prevWorldZ = spawnZ;
		if (playerIdx != -1) {
			g_objectTable[projectileObjIdx].mobj->simStateTimestamp = g_players[playerIdx].lockstepTimestamp;
		}

		if (g_projectileWarheadClassByType[projectileTypeIdx] &&
			(firerObj->genusId == GENUS_Starship || firerObj->genusId == GENUS_Freighter ||
			 firerObj->genusId == GENUS_Container || firerObj->genusId == GENUS_Platform)) {
			int16_t muzzleOffset;

			muzzleOffset = g_projectileLaunchOffsetByType[projectileTypeIdx];
			if (localUp < 0) {
				g_objectTable[projectileObjIdx].pitch = 0x8000u;
				spawnZ -= muzzleOffset;
			} else {
				g_objectTable[projectileObjIdx].pitch = 0;
				spawnZ += muzzleOffset;
			}
			g_objectTable[projectileObjIdx].mobj->orientMatrixDirty = 1;
			g_objectTable[projectileObjIdx].mobj->moveVectorDirty = 1;
			g_objectTable[projectileObjIdx].world_x = spawnX;
			g_objectTable[projectileObjIdx].world_y = spawnY;
			g_objectTable[projectileObjIdx].world_z = spawnZ;
		} else {
			uint8_t useConvergedAim;
			int convergeDistance;
			int16_t muzzleOffset;

			firerCraft = firerObj->mobj->pCraft;
			if (firerCraft->laserConvergeLevel != 0 &&
				(firerObj->genusId == GENUS_Fighter || firerObj->objectType == OBJ_EscortShuttle)) {
				if (firerCraft->laserConvergeLevel == 4) {
					if (playerIdx != -1) {
						uint16_t currentTargetObjectIdx;

						currentTargetObjectIdx = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;
						if (currentTargetObjectIdx != 0xffffu) {
							ObjectRecord* targetObj;

							targetObj = &g_objectTable[currentTargetObjectIdx];
							if (targetObj->genusId == GENUS_Freighter ||
								targetObj->genusId == GENUS_Starship) {
								Object_DirectionAndDistanceToMeshCenter(
									(uint16_t)firerObjIdx, currentTargetObjectIdx,
									(uint16_t)g_players[playerIdx].selectedTargetComponent);
							} else {
								pai_ObjectRefDirectionToObjectRef(currentTargetObjectIdx, firerObjIdx);
							}
							convergeDistance = trig2_polardistance;
							if (convergeDistance < 4096) {
								convergeDistance = 4096;
							}
							if (convergeDistance > 0x10000) {
								convergeDistance = 0x10000;
							}
							useConvergedAim = 1;
							if (g_provingGroundsModeActive && (targetObj->objectType == OBJ_AccelRing ||
															   targetObj->objectType == OBJ_R2D2)) {
								useConvergedAim = 0;
							}
						} else {
							convergeDistance = projectileType;
							useConvergedAim = 0;
						}
					} else {
						AiController* ai;

						ai = pai_GetEffectiveAIController(firerCraft);
						if (ai->targetObjIdx != 0xffffu) {
							trig2_ctop(g_objectTable[firerObjIdx].world_x - ai->aimPointX,
									   g_objectTable[firerObjIdx].world_y - ai->aimPointY,
									   g_objectTable[firerObjIdx].world_z - ai->aimPointZ);
							convergeDistance = trig2_polardistance;
							if (convergeDistance < 4096) {
								convergeDistance = 4096;
							}
							if (convergeDistance > 0x10000) {
								convergeDistance = 0x10000;
							}
							useConvergedAim = 1;
						} else {
							convergeDistance = projectileType;
							useConvergedAim = 0;
						}
					}
				} else {
					convergeDistance = g_laserConvergenceDistanceByLevel[firerCraft->laserConvergeLevel - 1];
					useConvergedAim = 1;
				}
			} else {
				convergeDistance = projectileType;
				useConvergedAim = 0;
			}

			if (useConvergedAim) {
				int aimTargetX;
				int aimTargetY;
				int aimTargetZ;
				float deltaX;
				float deltaY;
				float deltaZ;
				float invLen;
				int16_t moveX;
				int16_t moveY;
				int16_t moveZ;

				aimTargetX = firerObj->world_x + Math_MulQ15(convergeDistance, firerObj->mobj->cachedFwdX);
				aimTargetY = firerObj->world_y + Math_MulQ15(convergeDistance, firerObj->mobj->cachedFwdY);
				aimTargetZ = firerObj->world_z + Math_MulQ15(convergeDistance, firerObj->mobj->cachedFwdZ);
				deltaX = (double)(aimTargetX - spawnX);
				deltaY = (double)(aimTargetY - spawnY);
				deltaZ = (double)(aimTargetZ - spawnZ);
				invLen = 1.0 / sqrt(deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ);
				moveX = (int16_t)(int)(invLen * deltaX * 32768.0);
				moveY = (int16_t)(int)(invLen * deltaY * 32768.0);
				moveZ = (int16_t)(int)(invLen * deltaZ * 32768.0);
				g_objectTable[projectileObjIdx].mobj->moveX = moveX;
				g_objectTable[projectileObjIdx].mobj->moveY = moveY;
				g_objectTable[projectileObjIdx].mobj->moveZ = moveZ;
				trig2_ctop(moveX, moveY, moveZ);
				g_objectTable[projectileObjIdx].yaw = trig2_xyangle;
				g_objectTable[projectileObjIdx].pitch = targetPitch;
				g_objectTable[projectileObjIdx].roll = 0;
				g_objectTable[projectileObjIdx].angleD = 0;
				g_objectTable[projectileObjIdx].mobj->moveVectorDirty = 1;
				g_objectTable[projectileObjIdx].mobj->orientMatrixDirty = 1;
			} else if (turretSeatIdx == -1) {
				g_objectTable[projectileObjIdx].mobj->moveX = firerObj->mobj->moveX;
				g_objectTable[projectileObjIdx].mobj->moveY = firerObj->mobj->moveY;
				g_objectTable[projectileObjIdx].mobj->moveZ = firerObj->mobj->moveZ;
				g_objectTable[projectileObjIdx].mobj->cachedSideX = firerObj->mobj->cachedSideX;
				g_objectTable[projectileObjIdx].mobj->cachedSideY = firerObj->mobj->cachedSideY;
				g_objectTable[projectileObjIdx].mobj->cachedSideZ = firerObj->mobj->cachedSideZ;
				g_objectTable[projectileObjIdx].mobj->cachedUpX = firerObj->mobj->cachedUpX;
				g_objectTable[projectileObjIdx].mobj->cachedUpY = firerObj->mobj->cachedUpY;
				g_objectTable[projectileObjIdx].mobj->cachedUpZ = firerObj->mobj->cachedUpZ;
				g_objectTable[projectileObjIdx].mobj->cachedFwdX =
					g_objectTable[projectileObjIdx].mobj->moveX;
				g_objectTable[projectileObjIdx].mobj->cachedFwdY =
					g_objectTable[projectileObjIdx].mobj->moveY;
				g_objectTable[projectileObjIdx].mobj->cachedFwdZ =
					g_objectTable[projectileObjIdx].mobj->moveZ;
				g_objectTable[projectileObjIdx].mobj->orientMatrixDirty = 0;
				g_objectTable[projectileObjIdx].mobj->moveVectorDirty = 0;
			} else {
				g_objectTable[projectileObjIdx].mobj->moveX = g_players[playerIdx].turretCamMat[0];
				g_objectTable[projectileObjIdx].mobj->moveY = g_players[playerIdx].turretCamMat[1];
				g_objectTable[projectileObjIdx].mobj->moveZ = g_players[playerIdx].turretCamMat[2];
				trig2_ctop(g_players[playerIdx].turretCamMat[0], g_players[playerIdx].turretCamMat[1],
						   g_players[playerIdx].turretCamMat[2]);
				g_objectTable[projectileObjIdx].yaw = trig2_xyangle;
				g_objectTable[projectileObjIdx].pitch = targetPitch;
				g_objectTable[projectileObjIdx].roll = 0;
				g_objectTable[projectileObjIdx].angleD = 0;
				g_objectTable[projectileObjIdx].mobj->orientMatrixDirty = 1;
				g_objectTable[projectileObjIdx].mobj->moveVectorDirty = 1;
			}

			{
				int offsetX;
				int offsetY;
				int offsetZ;

				muzzleOffset = g_projectileLaunchOffsetByType[projectileTypeIdx];
				offsetX = Math_MulQ15(muzzleOffset, g_objectTable[projectileObjIdx].mobj->moveX);
				offsetY = Math_MulQ15(muzzleOffset, g_objectTable[projectileObjIdx].mobj->moveY);
				offsetZ = Math_MulQ15(muzzleOffset, g_objectTable[projectileObjIdx].mobj->moveZ);
				g_objectTable[projectileObjIdx].world_x = spawnX + offsetX;
				g_objectTable[projectileObjIdx].world_y = spawnY + offsetY;
				g_objectTable[projectileObjIdx].world_z = spawnZ + offsetZ;
			}
		}

		guidance->homingTier = 0;
		guidance->targetObjIdx = 0xffffu;
		guidance->targetSignature = 0;
		guidance->targetComponentIdx = 0xffffu;
		guidance->sourcePlayerIdx = -1;

#ifdef XWA_MODERN
		/* A warhead's `launched` event, for its effect, such as its trail: before the classic trail's tests,
		   so the trail option and the region decide only the classic trail. Its point is the warhead's
		   centre. A flare has its own event, where countermeasures are launched. */
		if (g_projectileWarheadClassByType[projectileTypeIdx] && projectileType != OBJ_WarheadFlare) {
			XwaExplosionRecord launched;

			XwaEffectRecords_InitEvent(&launched, XWA_EFFECT_CAUSE_LAUNCHED, projectileObjIdx);
			launched.weapon_type = (uint16_t)projectileType;
			launched.flags |= XWA_EXPLOSION_RECORD_HAS_POINT;
			launched.local_position[0] = launched.local_position[1] = launched.local_position[2] = 0.0f;
			XwaEffectRecords_AddEvent(&launched);
		}
#endif
		if (g_useHardware3D && g_projectileWarheadClassByType[projectileTypeIdx] &&
			g_players[g_localPlayer].regionIndex == g_objectTable[projectileObjIdx].regionIdx) {
			ObjectTrail_CreateEmitter(projectileObjIdx, projectileType);
		}
		if (projectileType == OBJ_WarheadSpaceBomb) {
			ObjectRecord* projectileObj;

			projectileObj = &g_objectTable[projectileObjIdx];
			projectileObj->mobj->velocityOverrideDirX = (int16_t)-firerObj->mobj->cachedUpX;
			projectileObj->mobj->velocityOverrideDirY = (int16_t)-firerObj->mobj->cachedUpY;
			projectileObj->mobj->velocityOverrideDirZ = (int16_t)-firerObj->mobj->cachedUpZ;
#ifdef XWA_MODERN
			projectileObj->mobj->velocityOverrideSpeed =
				(uint16_t)((uint16_t)XwaWeaponStats_Value(
							   (int)firerObjIdx, OBJ_WarheadSpaceBomb, XWA_WEAPON_STAT_SPEED,
							   g_projectileSpeedByType[OBJ_WarheadSpaceBomb - OBJ_LaserRebel]) >>
						   2);
#else
			projectileObj->mobj->velocityOverrideSpeed =
				(uint16_t)(g_projectileSpeedByType[OBJ_WarheadSpaceBomb - OBJ_LaserRebel] >> 2);
#endif
			projectileObj->mobj->velocityOverrideElapsed = 0;
			projectileObj->mobj->velocityOverrideActive = 1;
		}

		return projectileObjIdx;
	}
	return 0xffff;
}

// FUNCTION: XWA 0x491B90
int laser_firemissile(int firerObjIdx, int warheadSlot, int projectileType, unsigned int fireMode) {
	int playerOwnerIdx;
	AiController* effectiveAi;
	int projectileObjIdx;
	WarheadGuidanceState* guidance;

	playerOwnerIdx = g_objectTable[firerObjIdx].playerOwnerIdx;
	effectiveAi = pai_GetEffectiveAIController(g_curCraft);
	projectileObjIdx = 0xffff;
	if (g_curCraft->warheadData[warheadSlot].weaponType == 3 &&
		g_curCraft->warheadData[warheadSlot].count > 0) {
#ifdef XWA_MODERN
		projectileObjIdx = XwaWeaponRates_CanFire((unsigned int)firerObjIdx, (unsigned int)warheadSlot, 0)
							   ? laser_createprojectile((unsigned int)firerObjIdx, warheadSlot,
														(ObjectTypeId)projectileType, playerOwnerIdx)
							   : 0xffff;
#else
		projectileObjIdx = laser_createprojectile((unsigned int)firerObjIdx, warheadSlot,
												  (ObjectTypeId)projectileType, playerOwnerIdx);
#endif
		if (projectileObjIdx != 0xffff) {

			++g_curCraft->warheadsFiredCount;
			if ((unsigned int)playerOwnerIdx != 0xffffffffu) {
				++g_players[playerOwnerIdx].warheadsFired;
			}
			fsfx_triggerweaponsfx((unsigned int)projectileObjIdx, (unsigned int)playerOwnerIdx);
			if (g_missionFlightGroups[g_objectTable[firerObjIdx].flightGroupIdx].fg.status1 != 21 &&
				g_missionFlightGroups[g_objectTable[firerObjIdx].flightGroupIdx].fg.status2 != 21) {
				--g_curCraft->warheadData[warheadSlot].count;
			}

			guidance = g_objectTable[projectileObjIdx].mobj->pWarheadGuidance;
			if (fireMode < 2u) {
				int homingTier;

#ifdef XWA_MODERN
				homingTier = (int16_t)g_curCraft->warheadLockTicks /
							 XwaWarheadLock_Value(firerObjIdx, XWA_WARHEAD_LOCK_TICKS_PER_HOMING_LEVEL, 236);
#else
				homingTier = (int16_t)g_curCraft->warheadLockTicks / 236;
#endif
				guidance->homingTier = (uint8_t)homingTier;
				if (guidance->homingTier > 6u) {
					guidance->homingTier = 6;
				}
			}

			if (playerOwnerIdx != -1) {
				guidance->targetObjIdx = g_players[playerOwnerIdx].currentTargetObjectIdx;
				guidance->targetComponentIdx = (uint16_t)g_players[playerOwnerIdx].selectedTargetComponent;
				if (g_players[playerOwnerIdx].currentTargetObjectIdx != 0xffffu) {
					guidance->targetSignature =
						g_objectTable[g_players[playerOwnerIdx].currentTargetObjectIdx].objectSignature;
				} else {
					guidance->targetSignature = 0;
				}
			} else {
				guidance->targetObjIdx = effectiveAi->targetObjIdx;
				guidance->targetComponentIdx = effectiveAi->targetComponent;
				if (effectiveAi->targetObjIdx != 0xffffu && effectiveAi->targetObjIdx < 0x8000u) {
					guidance->targetSignature = g_objectTable[effectiveAi->targetObjIdx].objectSignature;
				} else {
					guidance->targetSignature = 0;
				}
			}
			guidance->sourcePlayerIdx = (int8_t)playerOwnerIdx;

			if (guidance->targetObjIdx != 0xffffu) {
				if (g_objectTable[guidance->targetObjIdx].playerOwnerIdx != -1) {
					int targetPlayerIdx;

					targetPlayerIdx = g_objectTable[g_objectTable[(uint16_t)projectileObjIdx]
														.mobj->pWarheadGuidance->targetObjIdx]
										  .playerOwnerIdx;
					if (targetPlayerIdx != -1 && g_players[targetPlayerIdx].pendingActionId == 0) {
						g_players[targetPlayerIdx].pendingActionId = 1;
						g_players[targetPlayerIdx].pendingActionIssuerPlayerIdx = 0xffffu;
						g_players[targetPlayerIdx].pendingActionParam = (int16_t)projectileObjIdx;
						g_players[targetPlayerIdx].pendingActionTimer = 1416;
						if (targetPlayerIdx == g_localPlayer) {
							msg_emitInFlightMessage(MSG_MISSILE_WARNING, targetPlayerIdx);
							fsfx_speakorderack(g_localPlayer, (int16_t)0xffffu, 25, 0,
											   (unsigned int)g_players[g_localPlayer].objectIndex, 0xffffu);
							fsfx_PlaySound(65, 0xffffu, (unsigned int)g_localPlayer);
							g_incomingMissileWarningFlashActive = 1;
						}
					}
				}
			}

			if (fireMode < 2u) {
				unsigned int firstSlot;

				firstSlot = g_modelDefs[g_curCraft->modelDefIndex].warheadLauncherFirstSlot[fireMode];
				if (g_curCraft->warheadData[firstSlot].count >=
					g_curCraft->warheadData[firstSlot + 1].count) {
					g_curCraft->warheadLauncherFlags[fireMode] &= 0x7fu;
				} else {
					g_curCraft->warheadLauncherFlags[fireMode] |= 0x80u;
				}
			}
		}
	}

	return projectileObjIdx;
}

// FUNCTION: XWA 0x4912C0
void laser_firelasersystem(unsigned int shooterObjIdx, int laserGroupIdx, int playerIdx,
						   uint16_t updateFireDelay) {
	AiController* effectiveAi;
	ModelDefIndex modelIndex;
	uint16_t firstSlot;
	uint16_t lastSlot;
	uint16_t remainingShots;
	uint16_t firedCount;
	uint16_t projectileTypeId;
	uint16_t slotIdx;
	uint16_t slotStep;

	firstSlot = 0;
	lastSlot = 0;
	remainingShots = 0;
	slotStep = 0;
	g_curCraft = g_objectTable[shooterObjIdx].mobj->pCraft;
	effectiveAi = pai_GetEffectiveAIController(g_curCraft);
	modelIndex = g_curCraft->modelDefIndex;
#ifdef XWA_MODERN
	/* Articulated models can't fire with moving S-foils, closed S-foils unless
	   sfoils.allow_fire_closed, or lowered landing gear. */
	if (XwaArticulation_FireBlocked(shooterObjIdx, g_curCraft->sFoilState != 0)) {
#else
	if (g_curCraft->sFoilState != 0) {
#endif
		if (playerIdx == g_localPlayer) {
#ifdef XWA_MODERN
			msg_emitInFlightMessage(XwaArticulation_Message(shooterObjIdx, MSG_SFOILS_NO_FIRE),
									g_localPlayer);
#else
			msg_emitInFlightMessage(MSG_SFOILS_NO_FIRE, g_localPlayer);
#endif
		}
		return;
	}

	firedCount = 0;
#ifdef XWA_MODERN
	switch (XwaWeaponStats_LaserLink(shooterObjIdx, g_curCraft->laserLinkMode[laserGroupIdx])) {
#else
	switch (g_curCraft->laserLinkMode[laserGroupIdx]) {
#endif
		case 3:
			slotStep = 1;
			firstSlot = g_modelDefs[modelIndex].laserGroupFirstSlot[laserGroupIdx];
			lastSlot = g_modelDefs[modelIndex].laserGroupLastSlot[laserGroupIdx];
			remainingShots = (uint16_t)(lastSlot - firstSlot + 1);
			break;
		case 0:
		case 1:
			if (g_curCraft->laserLinkNextSlot[laserGroupIdx] <
					g_modelDefs[modelIndex].laserGroupFirstSlot[laserGroupIdx] ||
				g_curCraft->laserLinkNextSlot[laserGroupIdx] >
					g_modelDefs[modelIndex].laserGroupLastSlot[laserGroupIdx]) {
				g_curCraft->laserLinkNextSlot[laserGroupIdx] =
					g_modelDefs[modelIndex].laserGroupFirstSlot[laserGroupIdx];
			}
			firstSlot = g_curCraft->laserLinkNextSlot[laserGroupIdx];
			lastSlot = firstSlot;
			++g_curCraft->laserLinkNextSlot[laserGroupIdx];
			if (g_curCraft->laserLinkNextSlot[laserGroupIdx] >
				g_modelDefs[modelIndex].laserGroupLastSlot[laserGroupIdx]) {
				g_curCraft->laserLinkNextSlot[laserGroupIdx] =
					g_modelDefs[modelIndex].laserGroupFirstSlot[laserGroupIdx];
			}
			remainingShots = 1;
			slotStep = 1;
			if (playerIdx != -1 &&
				g_modelDefs[g_curCraft->modelDefIndex].laserGroupWeaponKind[laserGroupIdx] == 4 &&
				g_modelDefs[g_curCraft->modelDefIndex].weaponHardpoints[firstSlot].z < -64) {
				if (g_curCraft->carriedObjectIndex != 0xffffu) {
					return;
				}
				if (g_players[playerIdx].inputDisabledFlag != 0 &&
					g_players[playerIdx].inputDisabledFlag != 5) {
					return;
				}
			}
			break;
		case 2:
			if (g_curCraft->laserLinkNextSlot[laserGroupIdx] <
					g_modelDefs[modelIndex].laserGroupFirstSlot[laserGroupIdx] ||
				g_curCraft->laserLinkNextSlot[laserGroupIdx] >
					g_modelDefs[modelIndex].laserGroupLastSlot[laserGroupIdx]) {
				g_curCraft->laserLinkNextSlot[laserGroupIdx] =
					g_modelDefs[modelIndex].laserGroupFirstSlot[laserGroupIdx];
			}
			firstSlot = g_curCraft->laserLinkNextSlot[laserGroupIdx];
			g_curCraft->laserLinkNextSlot[laserGroupIdx] ^= 1;
			if (g_curCraft->laserLinkNextSlot[laserGroupIdx] >
				g_modelDefs[modelIndex].laserGroupLastSlot[laserGroupIdx]) {
				g_curCraft->laserLinkNextSlot[laserGroupIdx] =
					g_modelDefs[modelIndex].laserGroupFirstSlot[laserGroupIdx];
			}
			lastSlot = g_modelDefs[modelIndex].laserGroupLastSlot[laserGroupIdx];
			remainingShots =
				(uint16_t)((lastSlot - g_modelDefs[modelIndex].laserGroupFirstSlot[laserGroupIdx] + 1) / 2);
			slotStep = 2;
			break;
		default:
			break;
	}

	if (g_objectTable[shooterObjIdx].objectType == OBJ_CorellianTransportGunner) {
		if (g_players[playerIdx].gunnerHardpointToggle > 0) {
			++firstSlot;
		} else {
			--lastSlot;
		}
	}

	projectileTypeId = updateFireDelay;
	for (slotIdx = firstSlot; slotIdx <= lastSlot; slotIdx = (uint16_t)(slotIdx + slotStep)) {
		if (g_curCraft->warheadData[slotIdx].weaponType != 0) {
			int8_t laserCharge;

			laserCharge = (int8_t)g_curCraft->warheadData[slotIdx].laserCharge;
			if (laserCharge > 0) {
				unsigned int projectileObjIdx;

				projectileTypeId = g_curCraft->warheadData[slotIdx].projectileTypeId;
#ifdef XWA_MODERN
				/* A mod's weapon profile can change the charge at which a laser
				   fires its high-power shot. */
				if ((projectileTypeId == OBJ_LaserRebel || projectileTypeId == OBJ_LaserImperial ||
					 projectileTypeId == OBJ_LaserIon) &&
					laserCharge >= XwaWeaponStats_Value((int)shooterObjIdx, projectileTypeId,
														XWA_WEAPON_STAT_HIGH_POWER_CHARGE, 64)) {
					projectileTypeId = (uint16_t)(projectileTypeId + 1u);
				}
#else
				if ((projectileTypeId == OBJ_LaserRebel || projectileTypeId == OBJ_LaserImperial ||
					 projectileTypeId == OBJ_LaserIon) &&
					laserCharge >= 64) {
					projectileTypeId = (uint16_t)(projectileTypeId + 1u);
				}
#endif
#ifdef XWA_MODERN
				projectileObjIdx = XwaWeaponRates_CanFire(shooterObjIdx, slotIdx, 1)
									   ? laser_createprojectile(shooterObjIdx, slotIdx,
																(ObjectTypeId)projectileTypeId, playerIdx)
									   : 0xffff;
#else
				projectileObjIdx =
					laser_createprojectile(shooterObjIdx, slotIdx, (ObjectTypeId)projectileTypeId, playerIdx);
#endif
				if (projectileObjIdx != 0xffff) {
					WarheadGuidanceState* guidance;

					if (playerIdx == g_localPlayer) {
						ForceFeedback_PlayLaserFireEffect();
					}
					if (g_missionFlightGroups[g_objectTable[shooterObjIdx].flightGroupIdx].fg.status1 != 21 &&
						g_missionFlightGroups[g_objectTable[shooterObjIdx].flightGroupIdx].fg.status2 != 21) {
						if (playerIdx != -1) {
#ifdef XWA_MODERN
							int dechargeRate;

							/* A mod can change how much charge a player's shot
							   takes. The stock game drains every rack of a
							   fighter that fires, turret racks included. A mod
							   can make the turret racks keep their charge. */
							if (XwaWeaponRates_Decharge(shooterObjIdx, slotIdx, &dechargeRate)) {
								if (g_curCraft->warheadData[slotIdx].weaponType < 4u) {
									g_curCraft->warheadData[slotIdx].laserCharge =
										(uint8_t)(g_curCraft->warheadData[slotIdx].laserCharge -
												  dechargeRate);
								}
							} else if (XwaMissionSettings_PlayerTurretRacksKeepCharge() &&
									   g_curCraft->warheadData[slotIdx].weaponType >= 4u) {
								/* A turret rack keeps its charge. */
							} else
#endif
								if (g_objectTable[shooterObjIdx].genusId) {
								if (g_curCraft->warheadData[slotIdx].weaponType < 4u) {
									g_curCraft->warheadData[slotIdx].laserCharge =
										(uint8_t)(g_curCraft->warheadData[slotIdx].laserCharge - 3u);
								}
							} else if (modelIndex == GetModelDefIndexFromType(OBJ_TIEFighter) ||
									   modelIndex == GetModelDefIndexFromType(OBJ_TIEBomber)) {
								g_curCraft->warheadData[slotIdx].laserCharge =
									(uint8_t)(g_curCraft->warheadData[slotIdx].laserCharge - 3u);
							} else {
								g_curCraft->warheadData[slotIdx].laserCharge =
									(uint8_t)(g_curCraft->warheadData[slotIdx].laserCharge - 4u);
							}
						} else {
							--g_curCraft->warheadData[slotIdx].laserCharge;
						}
					}

					if (remainingShots >= 2) {
						if ((firedCount & 1u) == 0) {
							fsfx_triggerweaponsfx((unsigned int)projectileObjIdx,
												  (unsigned int)g_localPlayer);
						}
					} else if (firedCount < 2u) {
						fsfx_triggerweaponsfx((unsigned int)projectileObjIdx, (unsigned int)g_localPlayer);
					}
					if ((int8_t)g_curCraft->warheadData[slotIdx].laserCharge < 0) {
						g_curCraft->warheadData[slotIdx].laserCharge = 0;
					}

					guidance = g_objectTable[projectileObjIdx].mobj->pWarheadGuidance;
					if (playerIdx != -1) {
						guidance->targetObjIdx = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;
						if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
							guidance->targetSignature =
								g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx]
									.objectSignature;
						} else {
							guidance->targetSignature = 0;
						}
					} else {
						guidance->targetObjIdx = effectiveAi->targetObjIdx;
						if (effectiveAi->targetObjIdx != 0xffffu && effectiveAi->targetObjIdx < 0x8000u) {
							guidance->targetSignature =
								g_objectTable[effectiveAi->targetObjIdx].objectSignature;
						} else {
							guidance->targetSignature = 0;
						}
					}
					guidance->sourcePlayerIdx = (int8_t)playerIdx;
					++firedCount;
				}
			}
		}

		--remainingShots;
		if (remainingShots == 0) {
			break;
		}
	}

	if (projectileTypeId == OBJ_LaserIon || projectileTypeId == OBJ_LaserIonTurbo) {
		g_curCraft->ionShotsFiredCount = (uint16_t)(g_curCraft->ionShotsFiredCount + firedCount);
		if (playerIdx != -1) {
			g_players[playerIdx].missionStats.ionShotsFired =
				(uint16_t)(g_players[playerIdx].missionStats.ionShotsFired + firedCount);
		}
	} else {
		g_curCraft->laserShotsFiredCount = (uint16_t)(g_curCraft->laserShotsFiredCount + firedCount);
		if (playerIdx != -1) {
			g_players[playerIdx].missionStats.laserShotsFired =
				(uint16_t)(g_players[playerIdx].missionStats.laserShotsFired + firedCount);
		}
	}

	if ((uint8_t)updateFireDelay != 0) {
		if (firedCount == 0) {
			firedCount = 1;
		}
#ifdef XWA_MODERN
		{
			const int cooldown = XwaWeaponRates_Cooldown(shooterObjIdx, projectileTypeId);

			if (playerIdx != -1) {
				g_curCraft->laserFireCooldownTicks[0] =
					(uint16_t)(g_curCraft->laserFireCooldownTicks[0] + cooldown * firedCount + 2);
				g_curCraft->laserLastFireTimestamp[0] += cooldown * firedCount + 2;
			} else {
				g_curCraft->laserFireCooldownTicks[laserGroupIdx] =
					(uint16_t)(g_curCraft->laserFireCooldownTicks[laserGroupIdx] + cooldown * firedCount + 2);
				g_curCraft->laserLastFireTimestamp[laserGroupIdx] += cooldown * firedCount + 2;
			}
		}
#else
		if (playerIdx != -1) {
			g_curCraft->laserFireCooldownTicks[0] =
				(uint16_t)(g_curCraft->laserFireCooldownTicks[0] + 47 * firedCount + 2);
			g_curCraft->laserLastFireTimestamp[0] += 47 * firedCount + 2;
		} else {
			g_curCraft->laserFireCooldownTicks[laserGroupIdx] =
				(uint16_t)(g_curCraft->laserFireCooldownTicks[laserGroupIdx] + 47 * firedCount + 2);
			g_curCraft->laserLastFireTimestamp[laserGroupIdx] += 47 * firedCount + 2;
		}
#endif
	}
}

// FUNCTION: XWA 0x4918F0
void laser_firerocketsystem(int firerObjIdx, unsigned int fireMode) {
	uint16_t fireFlags;
	uint16_t firstSlot;
	uint16_t firedCount;
	uint16_t blockedByLoadedSlot;

	g_curCraft = g_objectTable[firerObjIdx].mobj->pCraft;
	fireFlags = g_curCraft->warheadLauncherFlags[fireMode];
	firstSlot = g_modelDefs[g_curCraft->modelDefIndex].warheadLauncherFirstSlot[fireMode];
	firedCount = 0;
	blockedByLoadedSlot = 0;

	if ((fireFlags & 0x7f) == 3) {
		if (laser_firemissile(firerObjIdx, firstSlot, g_curCraft->warheadSlotTypeIds[fireMode], fireMode) !=
			0xffff) {
			firedCount = 1;
		} else if (g_curCraft->warheadData[firstSlot].count > 0) {
			blockedByLoadedSlot = 1;
		}

		if (laser_firemissile(firerObjIdx, (uint16_t)(firstSlot + 1u),
							  g_curCraft->warheadSlotTypeIds[fireMode], fireMode) != 0xffff) {
			++firedCount;
		} else if (g_curCraft->warheadData[(uint16_t)(firstSlot + 1u)].count > 0) {
			blockedByLoadedSlot = 1;
		}
	} else if ((fireFlags & 0x80) != 0) {
		uint16_t secondSlot;

		secondSlot = (uint16_t)(firstSlot + 1u);
		if (laser_firemissile(firerObjIdx, secondSlot, g_curCraft->warheadSlotTypeIds[fireMode], fireMode) !=
			0xffff) {
			firedCount = 1;
		} else if (g_curCraft->warheadData[secondSlot].count > 0) {
			blockedByLoadedSlot = 1;
		}
	} else {
		if (laser_firemissile(firerObjIdx, firstSlot, g_curCraft->warheadSlotTypeIds[fireMode], fireMode) !=
			0xffff) {
			firedCount = 1;
		} else if (g_curCraft->warheadData[firstSlot].count > 0) {
			blockedByLoadedSlot = 1;
		}
	}

#ifdef XWA_MODERN
	/* A mod's weapon profile can change the fire rate. A mod can also multiply
	   it by the number of warheads fired. */
	{
		int fireRate = XwaWeaponStats_Value(
			firerObjIdx, g_curCraft->warheadSlotTypeIds[fireMode], XWA_WEAPON_STAT_FIRE_RATE,
			g_objectTable[firerObjIdx].objectType == OBJ_TIEWarheads ? 118 : 472);

		if (XwaWeaponStats_LimitLinkedWarheadFireRate()) {
			fireRate *= firedCount;
		}
		g_curCraft->warheadLauncherCooldownTicks[fireMode] =
			(uint16_t)(g_curCraft->warheadLauncherCooldownTicks[fireMode] + fireRate);
	}
#else
	if (g_objectTable[firerObjIdx].objectType == OBJ_TIEWarheads) {
		g_curCraft->warheadLauncherCooldownTicks[fireMode] =
			(uint16_t)(g_curCraft->warheadLauncherCooldownTicks[fireMode] + 118u);
	} else {
		g_curCraft->warheadLauncherCooldownTicks[fireMode] =
			(uint16_t)(g_curCraft->warheadLauncherCooldownTicks[fireMode] + 472u);
	}
#endif

	if (g_objectTable[firerObjIdx].playerOwnerIdx == g_localPlayer && !blockedByLoadedSlot) {
		uint16_t warheadKindIndex;

		warheadKindIndex = (uint16_t)ObjectType_GetWarheadKindIndex(
			(ObjectTypeId)g_curCraft->warheadSlotTypeIds[g_players[g_localPlayer].selectedWarhead]);
		if (firedCount == 0) {
			msg_emitInFlightMessage(warheadKindIndex + 45u, g_localPlayer);
			return;
		}

		ForceFeedback_PlayWarheadFireEffect();
		if (firedCount == 1) {
			msg_emitInFlightMessage(warheadKindIndex + 55u, g_localPlayer);
			return;
		}
		if (firedCount == 2) {
			msg_emitInFlightMessage(warheadKindIndex + 65u, g_localPlayer);
		}
	}
}

// FUNCTION: XWA 0x490EE0
void laser_fireplayerweapon(int playerIdx) {
	int objectIndex;
	CraftData* craft;
	int16_t fireCooldown;
	int lockstepTimestamp;
	int16_t fireGateTicks;
	int16_t currentSeatIdx;

	objectIndex = g_players[playerIdx].objectIndex;
	if (objectIndex == 0xffff) {
		return;
	}
#ifdef XWA_MODERN
	if (XwaMissionSettings_PlayerLasersDisabled() && XwaMissionSettings_PlayerWarheadsDisabled()) {
		return;
	}
#endif

	craft = g_objectTable[objectIndex].mobj->pCraft;
	if (craft->beamEffectAccum[2] != 0 && (craft->cmTypeId != 1 || craft->chaffActiveTimer == 0)) {
		msg_emitInFlightMessage(MSG_WEAPONS_JAMMED, playerIdx);
		return;
	}
#ifdef XWA_MODERN
	if (g_players[playerIdx].selectedWeaponMode == 0 ? XwaMissionSettings_PlayerLasersDisabled()
													 : XwaMissionSettings_PlayerWarheadsDisabled()) {
		return;
	}
#endif

	if (g_players[playerIdx].selectedWeaponMode == 0) {
		fireCooldown = (int16_t)craft->laserFireCooldownTicks[0];
		lockstepTimestamp = g_players[playerIdx].lockstepTimestamp;
		if (fireCooldown != 0) {
			if (lockstepTimestamp > (int)craft->laserLastFireTimestamp[0]) {
				fireCooldown = 0;
				craft->laserLastFireTimestamp[0] = lockstepTimestamp;
			} else {
				fireCooldown = (int16_t)(2 * g_elapsedTicks);
			}
		} else {
			craft->laserLastFireTimestamp[0] = lockstepTimestamp;
		}

		currentSeatIdx = g_players[playerIdx].currentSeatIdx;
#ifdef XWA_MODERN
		/* When a mod sets the seats, a carried object blocks every seat that
		   faces down, like the stock second seat. */
		if (XwaGunnerSeats_Count(g_objectTable[objectIndex].objectType) >= 0
				? currentSeatIdx != 0 &&
					  (uint16_t)XwaGunnerSeats_Value(g_objectTable[objectIndex].objectType,
													 currentSeatIdx - 1, XWA_GUNNER_SEAT_MOUNT_ANGLE_A,
													 0) > 0xA000u &&
					  (uint16_t)XwaGunnerSeats_Value(g_objectTable[objectIndex].objectType,
													 currentSeatIdx - 1, XWA_GUNNER_SEAT_MOUNT_ANGLE_A,
													 0) < 0xE000u
				: currentSeatIdx == 2) {
#else
		if (currentSeatIdx == 2) {
#endif
			if (craft->carriedObjectIndex != 0xffffu) {
				msg_emitInFlightMessage(MSG_GUNNER_BLOCKED, playerIdx);
				return;
			}
			if (g_players[playerIdx].inputDisabledFlag != 0 && g_players[playerIdx].inputDisabledFlag != 5) {
				msg_emitInFlightMessage(MSG_GUNNER_DISABLED, playerIdx);
				return;
			}
		}

		fireGateTicks = (int16_t)(g_elapsedTicks + ((uint16_t)g_elapsedTicks >> 1));
		if (fireCooldown >= fireGateTicks) {
			return;
		}

		if ((craft->workingSubsystems & 0x10u) != 0) {
			if (currentSeatIdx == 0) {
				if (craft->cannonClassCount != 0) {
					unsigned int selectedWarhead;

					selectedWarhead = g_players[playerIdx].selectedWarhead;
					if (craft->laserLinkMode[selectedWarhead] == 4) {
						uint8_t savedMode0;
						uint8_t savedMode1;

						savedMode0 = craft->laserLinkMode[0];
						savedMode1 = craft->laserLinkMode[1];
						craft->laserLinkMode[0] = 3;
						craft->laserLinkMode[1] = 3;
						laser_firelasersystem((unsigned int)g_players[playerIdx].objectIndex, 0, playerIdx,
											  1u);
						laser_firelasersystem((unsigned int)g_players[playerIdx].objectIndex, 1, playerIdx,
											  0);
						craft->laserLinkMode[0] = savedMode0;
						craft->laserLinkMode[1] = savedMode1;
					} else {
						laser_firelasersystem((unsigned int)g_players[playerIdx].objectIndex,
											  (int)selectedWarhead, playerIdx, 1u);
					}
				}
			} else {
				uint8_t* laserGroupWeaponKind;
				int laserGroupIdx;
				int remainingGroups;

				laserGroupWeaponKind =
					g_modelDefs[(uint16_t)GetModelDefIndexFromType(
									g_objectTable[g_players[playerIdx].objectIndex].objectType)]
						.laserGroupWeaponKind;
#ifdef XWA_MODERN
				/* Instead of every turret group, a mod can make a seat fire
				   only the first turret group, or the first ion group when the
				   player selected the ions. It fires only when the seat's
				   cockpit has a hardpoint for that weapon. */
				if (XwaMissionSettings_GunnerFiresSelectedGroup()) {
					const unsigned int objectType =
						g_objectTable[g_players[playerIdx].objectIndex].objectType;
					const uint16_t cockpitType = (uint16_t)XwaGunnerSeats_Value(
						objectType, currentSeatIdx - 1, XWA_GUNNER_SEAT_COCKPIT,
						g_modelDefs[(uint16_t)GetModelDefIndexFromType(objectType)]
							.turretObjectType[(currentSeatIdx - 1) & 1]);
					const int wantedKind = g_players[playerIdx].selectedWarhead == 0   ? 4
										   : g_players[playerIdx].selectedWarhead == 1 ? 2
																					   : -1;

					for (laserGroupIdx = 0; wantedKind != -1 && laserGroupIdx < 3; ++laserGroupIdx) {
						if (laserGroupWeaponKind[laserGroupIdx] == wantedKind) {
							if (XwaGunnerSeats_CockpitHasHardpoint(
									cockpitType, wantedKind == 4 ? XWA_GUNNER_HARDPOINT_LASER
																 : XWA_GUNNER_HARDPOINT_ION)) {
								laser_firelasersystem((unsigned int)g_players[playerIdx].objectIndex,
													  laserGroupIdx, playerIdx, 1u);
							}
							break;
						}
					}
				} else {
#endif
					laserGroupIdx = 0;
					remainingGroups = 3;
					do {
						if (*laserGroupWeaponKind == 4) {
							laser_firelasersystem((unsigned int)g_players[playerIdx].objectIndex,
												  laserGroupIdx, playerIdx, 1u);
						}
						++laserGroupIdx;
						++laserGroupWeaponKind;
						--remainingGroups;
					} while (remainingGroups != 0);
#ifdef XWA_MODERN
				}
#endif
			}
#ifdef XWA_MODERN
			/* A mod can stop the turret groups from also firing forward. */
			if (g_players[playerIdx].turretAutoFireState == 0 &&
				XwaGunnerSeats_ForwardFire(g_objectTable[g_players[playerIdx].objectIndex].objectType)) {
#else
			if (g_players[playerIdx].turretAutoFireState == 0) {
#endif
				if (g_players[playerIdx].selectedWarhead == 0 ||
					craft->laserLinkMode[g_players[playerIdx].selectedWarhead] == 4) {
					uint8_t* laserGroupWeaponKind;
					int laserGroupIdx;
					int remainingGroups;

					laserGroupWeaponKind =
						g_modelDefs[(uint16_t)GetModelDefIndexFromType(
										g_objectTable[g_players[playerIdx].objectIndex].objectType)]
							.laserGroupWeaponKind;
					laserGroupIdx = 0;
					remainingGroups = 3;
					do {
						if (*laserGroupWeaponKind == 4) {
							laser_firelasersystem((unsigned int)g_players[playerIdx].objectIndex,
												  laserGroupIdx, playerIdx, 0);
						}
						++laserGroupIdx;
						++laserGroupWeaponKind;
						--remainingGroups;
					} while (remainingGroups != 0);
				}
			}
			return;
		}

		if (playerIdx == g_localPlayer) {
			g_msgArgTable[0] = (uint16_t)(g_players[playerIdx].selectedWarhead + 99u);
			g_msgArgTable[1] = 94;
			msg_emitInFlightMessage(MSG_SYSTEMCOND, playerIdx);
		}
		return;
	}

	{
		unsigned int selectedWarhead;

		fireGateTicks = (int16_t)(g_elapsedTicks + ((uint16_t)g_elapsedTicks >> 1));
		selectedWarhead = g_players[playerIdx].selectedWarhead;
		if ((int16_t)craft->warheadLauncherCooldownTicks[selectedWarhead] >= fireGateTicks) {
			return;
		}

		if ((craft->workingSubsystems & 8u) != 0) {
#ifdef XWA_MODERN
			/* With a mod's rule, a seat fires warheads only when its cockpit
			   has a warhead hardpoint. */
			if (g_players[playerIdx].currentSeatIdx == 0 ||
				!XwaMissionSettings_GunnerWarheadsNeedCockpitHardpoint() ||
				XwaGunnerSeats_CockpitHasHardpoint(
					(uint16_t)XwaGunnerSeats_Value(
						g_objectTable[objectIndex].objectType, g_players[playerIdx].currentSeatIdx - 1,
						XWA_GUNNER_SEAT_COCKPIT,
						g_modelDefs[(uint16_t)GetModelDefIndexFromType(g_objectTable[objectIndex].objectType)]
							.turretObjectType[(g_players[playerIdx].currentSeatIdx - 1) & 1]),
					XWA_GUNNER_HARDPOINT_WARHEAD))
#endif
				laser_firerocketsystem(objectIndex, selectedWarhead);
			craft = g_objectTable[objectIndex].mobj->pCraft;
			{
				unsigned int firstSlot;

				firstSlot = g_modelDefs[craft->modelDefIndex]
								.warheadLauncherFirstSlot[g_players[playerIdx].selectedWarhead];
				if (craft->warheadData[firstSlot + 1u].count + craft->warheadData[firstSlot].count == 0) {
					g_players[playerIdx].selectedWeaponMode = 0;
					g_players[playerIdx].selectedWarhead = 0;
					craft->laserFireCooldownTicks[0] = 118;
					craft->laserLastFireTimestamp[0] =
						(unsigned int)(g_players[playerIdx].lockstepTimestamp + 118);
				}
			}
			return;
		}
	}

	if (playerIdx == g_localPlayer) {
		g_msgArgTable[0] = 101;
		g_msgArgTable[1] = 94;
		msg_emitInFlightMessage(MSG_SYSTEMCOND, playerIdx);
	}
}

// FUNCTION: XWA 0x492F20
uint16_t laser_createprojectilefromstatic(uint16_t staticObjIdx, uint16_t shooterObjIdx) {
	uint16_t flightGroupIdx;
	ObjectTypeId projectileObjectType;
	uint16_t projectileObjIdx;
	MobileObject* projectileMobj;
	WarheadGuidanceState* guidance;
	int spawnX;
	int spawnY;
	int spawnZ;
	int targetSignature;
	int targetPlayerIdx;

	flightGroupIdx = g_objectTable[staticObjIdx].flightGroupIdx;
	projectileObjectType = (ObjectTypeId)g_warheadTypeIds[g_missionFlightGroups[flightGroupIdx].fg.warhead];
	if (projectileObjectType == OBJ_None) {
		return 0xffffu;
	}

	projectileObjIdx = Object_AllocSlotForGenus(GENUS_NpcProjectile);
	if (projectileObjIdx == 0xffffu) {
		projectileObjIdx = (uint16_t)(g_projectileObjectSlotStart + g_playerProjectileSlotsTotal +
									  g_sharedPlayerProjectileSlotsPerRegion);
		while ((uint32_t)projectileObjIdx < g_projectileObjectSlotEnd) {
			ObjectRecord* scanObj;

			scanObj = &g_objectTable[projectileObjIdx];
#ifdef XWA_MODERN
			if (laser_GetProjectileWarheadClass(scanObj->objectType) == 0 &&
#else
			if (g_projectileWarheadClassByType[scanObj->objectType - OBJ_LaserRebel] == 0 &&
#endif
				scanObj->mobj->team == g_missionFlightGroups[flightGroupIdx].fg.team) {
				break;
			}
			++projectileObjIdx;
		}
	}

	if ((uint32_t)projectileObjIdx == g_projectileObjectSlotEnd) {
		return 0xffffu;
	}

	g_objectTable[projectileObjIdx].mobj->state = 1;
	g_objectTable[projectileObjIdx].genusId = GENUS_NpcProjectile;
	g_objectTable[projectileObjIdx].objectType = projectileObjectType;
	g_objectTable[projectileObjIdx].regionIdx = (uint8_t)regionIdx;
	g_objectTable[projectileObjIdx].mobj->framesAlive = 1;
	g_objectTable[projectileObjIdx].mobj->sourceObjIdx = (int16_t)staticObjIdx;
	g_objectTable[projectileObjIdx].mobj->sourceObjectType = g_objectTable[staticObjIdx].objectType;
	g_objectTable[projectileObjIdx].mobj->iff = (int8_t)g_missionFlightGroups[flightGroupIdx].fg.iff;
	g_objectTable[projectileObjIdx].pitch = 0;
	g_objectTable[projectileObjIdx].roll = 0;
	g_objectTable[projectileObjIdx].angleD = 0;
	g_objectTable[projectileObjIdx].yaw = 0;
	projectileMobj = g_objectTable[projectileObjIdx].mobj;
#ifdef XWA_MODERN
	/* A static launcher can replace an occupied projectile if no free slot is available. */
	XwaObjectMovement_ResetFraction(projectileMobj);
#endif
	guidance = projectileMobj->pWarheadGuidance;
#ifdef XWA_MODERN
	projectileMobj->speed =
		(uint16_t)XwaWeaponStats_Value(staticObjIdx, projectileObjectType, XWA_WEAPON_STAT_SPEED,
									   g_projectileSpeedByType[projectileObjectType - OBJ_LaserRebel]);
	guidance->minSpeed = g_objectTable[projectileObjIdx].mobj->speed;
	g_objectTable[projectileObjIdx].mobj->damageAmount =
		XwaWeaponStats_Value(staticObjIdx, projectileObjectType, XWA_WEAPON_STAT_POWER,
							 g_projectileDamageByType[projectileObjectType - OBJ_LaserRebel]);
	g_objectTable[projectileObjIdx].mobj->lifetimeTimer =
		(int)(uint16_t)(236u * (uint16_t)XwaWeaponStats_Value(
								   staticObjIdx, projectileObjectType, XWA_WEAPON_STAT_DURATION_SECONDS,
								   g_projectileLifetimeSecondsByType[projectileObjectType - OBJ_LaserRebel]) +
						MATH2_fraction(
							(uint16_t)XwaWeaponStats_Value(
								staticObjIdx, projectileObjectType, XWA_WEAPON_STAT_DURATION_FRACTION,
								g_projectileLifetimeFracQ16ByType[projectileObjectType - OBJ_LaserRebel]),
							236u));
#else
	projectileMobj->speed = g_projectileSpeedByType[projectileObjectType - OBJ_LaserRebel];
	guidance->minSpeed = g_objectTable[projectileObjIdx].mobj->speed;
	g_objectTable[projectileObjIdx].mobj->damageAmount =
		g_projectileDamageByType[projectileObjectType - OBJ_LaserRebel];
	g_objectTable[projectileObjIdx].mobj->lifetimeTimer =
		(int)(uint16_t)(236u * g_projectileLifetimeSecondsByType[projectileObjectType - OBJ_LaserRebel] +
						MATH2_fraction(
							g_projectileLifetimeFracQ16ByType[projectileObjectType - OBJ_LaserRebel], 236u));
#endif

	Mission_ResolveObjectOrMissionPointWorldLoc(staticObjIdx, 0, 0, 0);
	spawnX = worldlocx;
	spawnY = worldlocy;
	spawnZ = worldlocz + 384;
	g_objectTable[projectileObjIdx].mobj->prevWorldX = spawnX;
	g_objectTable[projectileObjIdx].world_x = spawnX;
	g_objectTable[projectileObjIdx].mobj->prevWorldY = spawnY;
	g_objectTable[projectileObjIdx].world_y = spawnY;
	g_objectTable[projectileObjIdx].mobj->prevWorldZ = spawnZ;
	g_objectTable[projectileObjIdx].world_z = spawnZ;

	guidance->homingTier = (uint8_t)(((uint16_t)GameRand() & 3u) + 3u);
	guidance->targetObjIdx = shooterObjIdx;
	if (shooterObjIdx == 0xffffu || shooterObjIdx >= 0x8000u) {
		targetSignature = 0;
	} else {
		targetSignature = g_objectTable[shooterObjIdx].objectSignature;
	}
	guidance->targetSignature = (uint16_t)targetSignature;
	guidance->sourcePlayerIdx = -1;

	if (g_objectTable[shooterObjIdx].playerOwnerIdx != -1) {
		targetPlayerIdx = g_objectTable[g_objectTable[projectileObjIdx].mobj->pWarheadGuidance->targetObjIdx]
							  .playerOwnerIdx;
		if (targetPlayerIdx != -1 && g_players[targetPlayerIdx].pendingActionId == 0) {
			g_players[targetPlayerIdx].pendingActionId = 1;
			g_players[targetPlayerIdx].pendingActionIssuerPlayerIdx = -1;
			g_players[targetPlayerIdx].pendingActionParam = (int16_t)projectileObjIdx;
			g_players[targetPlayerIdx].pendingActionTimer = 1416;
			if (targetPlayerIdx == g_localPlayer) {
				msg_emitInFlightMessage(MSG_MISSILE_WARNING, targetPlayerIdx);
				fsfx_speakorderack(g_localPlayer, -1, 25, 0,
								   (unsigned int)g_players[g_localPlayer].objectIndex, 0xffffu);
				fsfx_PlaySound(65, 0xffffu, (unsigned int)g_localPlayer);
				g_incomingMissileWarningFlashActive = 1;
			}
		}
	}

	return projectileObjIdx;
}

// FUNCTION: XWA 0x4932F0
int laser_createcountermeasureprojectile(unsigned int ownerObjIdx, ObjectTypeId projectileObjectType) {
	ObjectRecord* ownerObj;
	int projectileGenus;
	unsigned int projectileObjIdx;
	ObjectRecord* projectileObj;
	WarheadGuidanceState* guidance;
	CraftData* ownerCraft;
	uint16_t ownerObjectType;

	if (g_objectTable[ownerObjIdx].playerOwnerIdx != -1) {
		uint32_t playerSlotStart;
		uint32_t playerSlotEnd;

		projectileGenus = GENUS_PlayerProjectile;
#ifdef XWA_MODERN
		playerSlotStart =
			g_objectSlotRangeByGenus[GENUS_PlayerProjectile].next +
			XwaObjectLimits_PlayerProjectiles() * (uint32_t)g_objectTable[ownerObjIdx].playerOwnerIdx;
		playerSlotEnd = playerSlotStart + XwaObjectLimits_PlayerProjectiles();
#else
		playerSlotStart = g_objectSlotRangeByGenus[GENUS_PlayerProjectile].next +
						  12u * (uint32_t)g_objectTable[ownerObjIdx].playerOwnerIdx;
		playerSlotEnd = playerSlotStart + 12u;
#endif
		if (g_projectileWarheadClassByType[projectileObjectType - OBJ_LaserRebel] != 0) {
			playerSlotStart += 8u;
		}

		projectileObjIdx = playerSlotStart;
		while ((uint16_t)projectileObjIdx < playerSlotEnd) {
			if (g_objectTable[(uint16_t)projectileObjIdx].objectType == OBJ_None) {
				g_objectTable[(uint16_t)projectileObjIdx].mobj->sourceObjIdx = -1;
				g_objectTable[(uint16_t)projectileObjIdx].mobj->instanceExtent = 0;
				break;
			}
			++projectileObjIdx;
		}
		if ((uint16_t)projectileObjIdx >= playerSlotEnd) {
			playerSlotStart =
				g_objectSlotRangeByGenus[GENUS_PlayerProjectile].next + g_playerProjectileSlotsTotal;
			playerSlotEnd = playerSlotStart + g_sharedPlayerProjectileSlotsPerRegion;
			projectileObjIdx = playerSlotStart;
			while ((uint16_t)projectileObjIdx < playerSlotEnd) {
				if (g_objectTable[(uint16_t)projectileObjIdx].objectType == OBJ_None) {
					g_objectTable[(uint16_t)projectileObjIdx].mobj->sourceObjIdx = -1;
					g_objectTable[(uint16_t)projectileObjIdx].mobj->instanceExtent = 0;
					break;
				}
				++projectileObjIdx;
			}
		}

		if ((uint16_t)projectileObjIdx >= playerSlotEnd) {
			return 0xffff;
		}
		if (g_flightPlayerCount > 1 || g_filmRecording || g_filmPlaybackMode) {
			g_objectTable[(uint16_t)projectileObjIdx].objectSignature = 1;
		}
	} else {
		projectileGenus = GENUS_NpcProjectile;
		projectileObjIdx = Object_AllocSlotForGenus(GENUS_NpcProjectile);
	}

	if ((uint16_t)projectileObjIdx != 0xffffu) {
		int resultObjIdx;

		resultObjIdx = (uint16_t)projectileObjIdx;
#ifdef XWA_MODERN
		/* Player projectile slots bypass Object_AllocSlotForGenus. */
		if (projectileGenus == GENUS_PlayerProjectile) {
			XwaObjectMovement_ResetFraction(g_objectTable[resultObjIdx].mobj);
		}
#endif

		ownerObj = &g_objectTable[ownerObjIdx];
		ownerObjectType = ownerObj->objectType;
		g_objectTable[(uint16_t)projectileObjIdx].mobj->state = 1;
		g_objectTable[(uint16_t)projectileObjIdx].genusId = (ModelGenusId)projectileGenus;
		g_objectTable[(uint16_t)projectileObjIdx].objectType = projectileObjectType;
		g_objectTable[(uint16_t)projectileObjIdx].regionIdx = (uint8_t)regionIdx;
		g_objectTable[(uint16_t)projectileObjIdx].mobj->framesAlive = 1;
		g_objectTable[(uint16_t)projectileObjIdx].mobj->sourceObjIdx = (int16_t)ownerObjIdx;
		g_objectTable[(uint16_t)projectileObjIdx].mobj->sourceObjectType = ownerObjectType;
		(void)GetModelDefIndexFromType(ownerObjectType);
		g_objectTable[(uint16_t)projectileObjIdx].mobj->iff = ownerObj->mobj->iff;
		g_objectTable[(uint16_t)projectileObjIdx].mobj->team = ownerObj->mobj->team;
		g_objectTable[(uint16_t)projectileObjIdx].pitch = (Q16Angle)(0x8000u - ownerObj->pitch);
		g_objectTable[(uint16_t)projectileObjIdx].roll = ownerObj->roll;
		g_objectTable[(uint16_t)projectileObjIdx].angleD = 0;
		g_objectTable[(uint16_t)projectileObjIdx].yaw = (Q16Angle)(ownerObj->yaw + 0x8000u);
		guidance = g_objectTable[(uint16_t)projectileObjIdx].mobj->pWarheadGuidance;
#ifdef XWA_MODERN
		/* A mod's weapon profile can change the speed, the power and the
		   lifetime. It also sets how much of the owner's speed is added to the
		   power. */
		{
			const uint16_t speed = (uint16_t)XwaWeaponStats_Value(
				(int)ownerObjIdx, projectileObjectType, XWA_WEAPON_STAT_SPEED,
				g_projectileSpeedByType[projectileObjectType - OBJ_LaserRebel]);
			const int power =
				XwaWeaponStats_Value((int)ownerObjIdx, projectileObjectType, XWA_WEAPON_STAT_POWER,
									 g_projectileDamageByType[projectileObjectType - OBJ_LaserRebel]);
			uint16_t wholeSecondsTicks;

			g_objectTable[(uint16_t)projectileObjIdx].mobj->speed = (uint16_t)(speed >> 1);
			guidance->minSpeed = (uint16_t)(speed + ownerObj->mobj->speed);
			g_objectTable[(uint16_t)projectileObjIdx].mobj->damageAmount =
				power + (int)ownerObj->mobj->speed *
							XwaWeaponStats_Value((int)ownerObjIdx, projectileObjectType,
												 XWA_WEAPON_STAT_POWER_SPEED_PERCENT, 100) /
							100;
			if ((uint32_t)g_objectTable[(uint16_t)projectileObjIdx].mobj->damageAmount < (uint32_t)power) {
				g_objectTable[(uint16_t)projectileObjIdx].mobj->damageAmount = power;
			}
			wholeSecondsTicks =
				(uint16_t)(236u *
						   (uint16_t)XwaWeaponStats_Value(
							   (int)ownerObjIdx, projectileObjectType, XWA_WEAPON_STAT_DURATION_SECONDS,
							   g_projectileLifetimeSecondsByType[projectileObjectType - OBJ_LaserRebel]));
			wholeSecondsTicks =
				(uint16_t)(wholeSecondsTicks +
						   MATH2_fraction(
							   (uint16_t)XwaWeaponStats_Value(
								   (int)ownerObjIdx, projectileObjectType, XWA_WEAPON_STAT_DURATION_FRACTION,
								   g_projectileLifetimeFracQ16ByType[projectileObjectType - OBJ_LaserRebel]),
							   236u));
			g_objectTable[(uint16_t)projectileObjIdx].mobj->lifetimeTimer = wholeSecondsTicks;
		}
#else
		g_objectTable[(uint16_t)projectileObjIdx].mobj->speed =
			(uint16_t)(g_projectileSpeedByType[projectileObjectType - OBJ_LaserRebel] >> 1);
		guidance->minSpeed = (uint16_t)(g_projectileSpeedByType[projectileObjectType - OBJ_LaserRebel] +
										ownerObj->mobj->speed);
		g_objectTable[(uint16_t)projectileObjIdx].mobj->damageAmount =
			g_projectileDamageByType[projectileObjectType - OBJ_LaserRebel] + ownerObj->mobj->speed;
		if ((uint32_t)g_objectTable[(uint16_t)projectileObjIdx].mobj->damageAmount <
			(uint32_t)g_projectileDamageByType[projectileObjectType - OBJ_LaserRebel]) {
			g_objectTable[(uint16_t)projectileObjIdx].mobj->damageAmount =
				g_projectileDamageByType[projectileObjectType - OBJ_LaserRebel];
		}
		{
			uint16_t wholeSecondsTicks;

			wholeSecondsTicks =
				(uint16_t)(236u * g_projectileLifetimeSecondsByType[projectileObjectType - OBJ_LaserRebel]);
			wholeSecondsTicks =
				(uint16_t)(wholeSecondsTicks +
						   MATH2_fraction(
							   g_projectileLifetimeFracQ16ByType[projectileObjectType - OBJ_LaserRebel],
							   236u));
			g_objectTable[(uint16_t)projectileObjIdx].mobj->lifetimeTimer = wholeSecondsTicks;
		}
#endif
		g_objectTable[(uint16_t)projectileObjIdx].mobj->orientMatrixDirty = 1;
		g_objectTable[(uint16_t)projectileObjIdx].mobj->moveVectorDirty = 1;

		projectileObj = &g_objectTable[(uint16_t)projectileObjIdx];
		projectileObj->mobj->prevWorldX = projectileObj->world_x = ownerObj->world_x;
		projectileObj->mobj->prevWorldY = projectileObj->world_y = ownerObj->world_y;
		projectileObj->mobj->prevWorldZ = projectileObj->world_z = ownerObj->world_z;

		{
			int launchOffset;

			launchOffset = ModelBounds_GetSizeY(projectileObj->objectType);
			launchOffset += ModelBounds_GetMaxY(ownerObjectType);
			FVIEW_calcrotatemove(projectileObj->pitch, projectileObj->yaw, projectileObj);
			trig2_xmovedist = Math_MulQ15(projectileObj->mobj->moveX, (uint16_t)launchOffset);
			trig2_ymovedist = Math_MulQ15(projectileObj->mobj->moveY, (uint16_t)launchOffset);
			trig2_zmovedist = Math_MulQ15(projectileObj->mobj->moveZ, (uint16_t)launchOffset);
			Object_AddTrigMoveDeltaAndClampWorldPosition(projectileObj);
		}

		guidance->homingTier = 0;
		guidance->targetObjIdx = 0xffffu;
		guidance->targetSignature = 0;
		guidance->targetComponentIdx = 0xffffu;
		guidance->sourcePlayerIdx = (int8_t)g_objectTable[ownerObjIdx].playerOwnerIdx;
		ownerCraft = g_objectTable[ownerObjIdx].mobj->pCraft;
		if (g_missionFlightGroups[g_objectTable[ownerObjIdx].flightGroupIdx].fg.status1 != 21 &&
			g_missionFlightGroups[g_objectTable[ownerObjIdx].flightGroupIdx].fg.status2 != 21) {
			--ownerCraft->cmAmmoCount;
		}
		ownerCraft->cmFireCooldownTimer = 472;

		if (projectileObjectType == OBJ_WarheadFlare) {
			uint32_t scanObjIdx;
			uint32_t targetCandidateObjIdx;
			uint32_t targetCandidateDistance;
			uint32_t fallbackFlareTargetObjIdx;
			uint32_t fallbackFlareTargetDistance;
			int validTarget;
			int flareTargetingThisProjectileCount;

#ifdef XWA_MODERN
			{
				XwaExplosionRecord launched;

				XwaEffectRecords_InitEvent(&launched, XWA_EFFECT_CAUSE_LAUNCHED, projectileObjIdx);
				launched.weapon_type = (uint16_t)projectileObjectType;
				XwaEffectRecords_AddEvent(&launched);
			}
#endif
			if (g_useHardware3D) {
				Particle_AttachEffectToObject(12, projectileObjIdx, NULL, NULL);
			}

			targetCandidateDistance = UINT32_MAX;
			fallbackFlareTargetDistance = UINT32_MAX;
			targetCandidateObjIdx = 0xffffu;
			fallbackFlareTargetObjIdx = 0xffffu;

			for (scanObjIdx = g_projectileObjectSlotStart; scanObjIdx < g_projectileObjectSlotEnd;
				 ++scanObjIdx) {
				uint16_t scanType;

				scanType = g_objectTable[scanObjIdx].objectType;
				if (scanType == OBJ_None) {
					continue;
				}
				if (g_objectTable[scanObjIdx].mobj->state == 1 &&
#ifdef XWA_MODERN
					laser_GetProjectileWarheadClass((ObjectTypeId)scanType) > 0 &&
#else
					g_projectileWarheadClassByType[scanType - OBJ_LaserRebel] != 0 &&
#endif
					(unsigned int)g_objectTable[scanObjIdx].mobj->pWarheadGuidance->targetObjIdx ==
						ownerObjIdx) {
					uint32_t flareObjIdx;

					flareTargetingThisProjectileCount = 0;
					for (flareObjIdx = g_projectileObjectSlotStart; flareObjIdx < g_projectileObjectSlotEnd;
						 ++flareObjIdx) {
						if (scanType == OBJ_WarheadFlare &&
							(unsigned int)g_objectTable[flareObjIdx].mobj->pWarheadGuidance->targetObjIdx ==
								scanObjIdx) {
							++flareTargetingThisProjectileCount;
						}
					}

					pai_ObjectRefDirectionToObjectRef(ownerObjIdx, scanObjIdx);
					if (flareTargetingThisProjectileCount == 0) {
						if ((uint32_t)trig2_polardistance < targetCandidateDistance) {
							targetCandidateObjIdx = scanObjIdx;
							targetCandidateDistance = (uint32_t)trig2_polardistance;
						}
					} else if ((uint32_t)trig2_polardistance < fallbackFlareTargetDistance) {
						fallbackFlareTargetObjIdx = scanObjIdx;
						fallbackFlareTargetDistance = (uint32_t)trig2_polardistance;
					}
				}
			}

			if ((uint16_t)targetCandidateObjIdx == 0xffffu) {
				for (scanObjIdx = g_activeRegionObjectSlotStart;
					 (uint16_t)scanObjIdx < g_activeRegionCraftObjectSlotEnd; ++scanObjIdx) {
					ObjectRecord* scanObj;
					CraftData* scanCraft;

					scanObj = &g_objectTable[(uint16_t)scanObjIdx];
					if (scanObj->objectType == OBJ_None) {
						continue;
					}
					scanCraft = scanObj->mobj->pCraft;
					if (scanCraft->craftState != CRAFT_STATE_NORMAL) {
						continue;
					}

					validTarget = 0;
					if (scanObj->playerOwnerIdx == -1) {
						if ((unsigned int)pai_GetEffectiveAIController(scanCraft)->targetObjIdx ==
							ownerObjIdx) {
							validTarget = 1;
						}
					} else if (Object_IsHostileToTeam(
								   ownerObjIdx, (uint16_t)g_players[scanObj->playerOwnerIdx].playerIff)) {
						validTarget = 1;
					}

					if (validTarget) {
						pai_ObjectRefDirectionToObjectRef(ownerObjIdx, (uint16_t)scanObjIdx);
						if ((uint32_t)trig2_polardistance < targetCandidateDistance &&
							trig2_polardistance < 0x8000) {
							targetCandidateDistance = (uint32_t)trig2_polardistance;
							targetCandidateObjIdx = scanObjIdx;
						}
					}
				}
			}

			if ((uint16_t)targetCandidateObjIdx == 0xffffu) {
				targetCandidateObjIdx = fallbackFlareTargetObjIdx;
			}
			if ((uint16_t)targetCandidateObjIdx != 0xffffu) {
				guidance->targetObjIdx = (uint16_t)targetCandidateObjIdx;
				guidance->homingTier = 6;
				guidance->targetSignature = g_objectTable[(uint16_t)targetCandidateObjIdx].objectSignature;
			}
		}

		if ((unsigned int)(uint16_t)guidance->targetObjIdx >= g_activeRegionObjectSlotStart &&
			(unsigned int)(uint16_t)guidance->targetObjIdx < g_activeRegionCraftObjectSlotEnd) {
			g_objectTable[(uint16_t)projectileObjIdx].mobj->lifetimeTimer >>= 1;
		}

		if (guidance->targetObjIdx != 0xffffu &&
			g_objectTable[guidance->targetObjIdx].playerOwnerIdx == g_localPlayer) {
#ifdef XWA_MODERN
			fsfx_QueueVoiceSfx(XwaCraftSounds_Interface(XWA_SOUND_BANK_PLAYER_TARGETED, 61), 0, 0, 0, 0xffff,
							   0xffff);
#else
			fsfx_QueueVoiceSfx(61, 0, 0, 0, 0xffff, 0xffff);
#endif
		}
		if (g_objectTable[ownerObjIdx].playerOwnerIdx != -1) {
			fsfx_triggerweaponsfx((unsigned int)resultObjIdx,
								  (unsigned int)g_objectTable[ownerObjIdx].playerOwnerIdx);
		}
		return resultObjIdx;
	}
	return 0xffff;
}
