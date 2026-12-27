#include "xwa/flight/player/player.h"

#include "xwa/assets/model_def.h"
#include "xwa/assets/object_type_info.h"
#include "xwa/audio/fsfx.h"
#include "xwa/flight/ai/pai.h"
#include "xwa/flight/ai/pai_plan.h"
#include "xwa/flight/ai/paifight.h"
#include "xwa/flight/ai/paiman.h"
#include "xwa/flight/ai/paiorder.h"
#include "xwa/flight/film.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/flight_light.h"
#include "xwa/flight/hud/hud.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/object/collision.h"
#include "xwa/flight/object/object.h"
#include "xwa/flight/user.h"
#include "xwa/input/dinput.h"
#include "xwa/input/forcefeedback.h"
#include "xwa/render/renderer.h"
#include "xwa/util/debug.h"
#ifdef XWA_MODERN
#include "xwa_runtime/models/articulation.h"
#include "xwa_runtime/models/craft_sounds.h"
#include "xwa_runtime/models/stats_profiles.h"
#include "xwa_runtime/net/coop_missions.h"
#endif

#include <stddef.h>
#include <string.h>

// GLOBAL: XWA 0x8B94E0
PlayerData g_players[XWA_PLAYER_COUNT];
// GLOBAL: XWA 0x8C1D00
PlayerData g_localPlayerSnapshotOnFlightExit;
// GLOBAL: XWA 0x8C1CC8
int g_localPlayer;
// GLOBAL: XWA 0x77129C
uint8_t g_padlockMouseLookEnabled;
// GLOBAL: XWA 0x771298
uint8_t g_padlockMouseLookInvertPitch;
// GLOBAL: XWA 0x7712A0
uint8_t g_padlockMouseLookIgnoreNextDelta;

// FUNCTION: XWA 0x41EF60
int Player_BindToAvailableCraft(unsigned int playerIdx, unsigned int previousObjIdx,
								unsigned int preferredObjectSignature, int resetTargetState) {
	int savedRegionIdx;
	int originalRegionIdx;
	uint32_t selectedObjIdx;
	int searchRegionIdx;
	int regionsRemaining;
	int foundCraft;
	int matchedPreferredSignature;
	CraftData* selectedCraft;
	int linkedPlayerIdx;
	int groupIdx;
	unsigned int launcherIdx;

	memset(&g_unusedForceFeedbackPrevSpeedSnapshot, 0, sizeof(g_unusedForceFeedbackPrevSpeedSnapshot));
	memset(&g_forceFeedbackLocalSpeedSnapshot, 0, sizeof(g_forceFeedbackLocalSpeedSnapshot));
	savedRegionIdx = regionIdx;

	originalRegionIdx = g_players[playerIdx].regionIndex;
	foundCraft = 0;
	matchedPreferredSignature = 0;

	if (preferredObjectSignature != 0) {
		searchRegionIdx = g_players[playerIdx].regionIndex;
		regionsRemaining = g_missionRegionCount - 1;
		if (regionsRemaining != 0) {
			do {
				Mission_SetActiveRegionObjectRanges(searchRegionIdx);
				selectedObjIdx = g_activeRegionObjectSlotStart;
				while (selectedObjIdx < g_activeRegionCraftObjectSlotEnd) {
					ObjectRecord* candidate;
					MobileObject* candidateMobj;
					uint8_t craftState;

					candidate = &g_objectTable[selectedObjIdx];
					if (candidate->objectType != OBJ_None) {
						candidateMobj = candidate->mobj;
						if (g_missionFlightGroups[candidate->flightGroupIdx].playerOwnerIdx ==
							(int)playerIdx) {
							craftState = candidateMobj->pCraft->craftState;
							if (craftState != CRAFT_STATE_DYING &&
								craftState != CRAFT_STATE_ENTERING_HYPERSPACE &&
								craftState != CRAFT_STATE_DESTROYED &&
								candidate->objectSignature == preferredObjectSignature) {
								foundCraft = 1;
								matchedPreferredSignature = 1;
								break;
							}
						}
					}
					++selectedObjIdx;
				}

				if (foundCraft == 1) {
					break;
				}

				++searchRegionIdx;
				if (searchRegionIdx >= g_missionRegionCount - 1) {
					searchRegionIdx = 0;
				}
				--regionsRemaining;
			} while (regionsRemaining != 0);
		}
	}

	if (!foundCraft) {
		searchRegionIdx = originalRegionIdx;
		regionsRemaining = g_missionRegionCount - 1;
		if (regionsRemaining != 0) {
			do {
				uint32_t scanObjIdx;
				uint32_t objectsRemaining;

				Mission_SetActiveRegionObjectRanges(searchRegionIdx);
				if (searchRegionIdx == originalRegionIdx && previousObjIdx != 0xffffu) {
					scanObjIdx = previousObjIdx;
				} else {
					scanObjIdx = g_activeRegionObjectSlotStart - 1u;
				}

				objectsRemaining = g_activeRegionCraftObjectSlotEnd - g_activeRegionObjectSlotStart;
				if (objectsRemaining != 0) {
					do {
						ObjectRecord* candidate;
						MobileObject* candidateMobj;

						++scanObjIdx;
						if (scanObjIdx >= g_activeRegionCraftObjectSlotEnd) {
							scanObjIdx = g_activeRegionObjectSlotStart;
						}
						candidate = &g_objectTable[scanObjIdx];
						if (candidate->objectType != OBJ_None) {
							candidateMobj = candidate->mobj;
#ifdef XWA_MODERN
							if (g_missionFlightGroups[candidate->flightGroupIdx].playerOwnerIdx ==
									(int)playerIdx &&
								(previousObjIdx != 0xffffu || !XwaCoop_IsAiCraftOfPlayer(candidate))) {
#else
							if (g_missionFlightGroups[candidate->flightGroupIdx].playerOwnerIdx ==
								(int)playerIdx) {
#endif
								uint8_t craftState;

								craftState = candidateMobj->pCraft->craftState;
								if (craftState != CRAFT_STATE_DYING &&
									craftState != CRAFT_STATE_ENTERING_HYPERSPACE &&
									craftState != CRAFT_STATE_DESTROYED) {
									selectedObjIdx = scanObjIdx;
									foundCraft = 1;
									break;
								}
							}
						}

						--objectsRemaining;
					} while (objectsRemaining != 0);
				}

				if (foundCraft) {
					break;
				}

				++searchRegionIdx;
				if (searchRegionIdx >= g_missionRegionCount - 1) {
					searchRegionIdx = 0;
				}
				--regionsRemaining;
			} while (regionsRemaining != 0);
		}
	}

	if (!foundCraft) {
		Mission_SetActiveRegionObjectRanges(savedRegionIdx);
		return 1;
	}

	linkedPlayerIdx = Player_FindLinkedGunnerForFlightGroup((int)playerIdx);

	g_objectTable[selectedObjIdx].playerOwnerIdx = playerIdx;
	g_objectTable[selectedObjIdx].mobj->orientMatrixDirty = 1;
	g_objectTable[selectedObjIdx].mobj->moveVectorDirty = 1;
	collide_ResetObjectProximityForSlot((uint16_t)selectedObjIdx);
	selectedCraft = g_objectTable[selectedObjIdx].mobj->pCraft;

	if (g_objectTable[selectedObjIdx].objectType == OBJ_CorellianTransport2 ||
		g_objectTable[selectedObjIdx].objectType == OBJ_MilleniumFalcon2) {
		uint16_t systemFlags;

		systemFlags = selectedCraft->systemFlags;
		if ((systemFlags & 0x10u) == 0) {
			systemFlags = (uint16_t)(systemFlags | 0x10u);
			selectedCraft->workingSubsystems = (uint16_t)(selectedCraft->workingSubsystems | 0x10u);
			selectedCraft->systemFlags = systemFlags;
		}
	}

	for (groupIdx = 0; groupIdx < 3; ++groupIdx) {
		ModelDefIndex modelIndex;
		uint8_t mountType;

		selectedCraft->laserLinkMode[groupIdx] = 1;
		selectedCraft->laserLinkMode[groupIdx + 3u] = 0;
		selectedCraft->laserLinkNextSlot[groupIdx] = 0;
		selectedCraft->laserFireCooldownTicks[groupIdx] = 0;
		selectedCraft->laserLastFireTimestamp[groupIdx] = 0;

		modelIndex = (ModelDefIndex)GetModelDefIndexFromType(g_objectTable[selectedObjIdx].objectType);
		if (selectedCraft->laserProjectileTypeId[groupIdx] != 0) {
			mountType = g_modelDefs[(uint16_t)modelIndex].laserGroupWeaponKind[groupIdx];
			if (mountType == 1 || mountType == 2) {
				selectedCraft->laserLinkNextSlot[groupIdx] =
					g_modelDefs[(uint16_t)modelIndex].laserGroupFirstSlot[groupIdx];
			}
		}
	}
	selectedCraft->laserLinkMode[0] = (uint8_t)g_players[playerIdx].savedCraftSettingsRaw[6];
	selectedCraft->laserLinkMode[1] = (uint8_t)g_players[playerIdx].savedCraftSettingsRaw[7];

	for (launcherIdx = 0; launcherIdx < 2u; ++launcherIdx) {
		selectedCraft->warheadLauncherFlags[launcherIdx] =
			(uint8_t)((selectedCraft->warheadLauncherFlags[launcherIdx] & 0x80u) | 1u);
		selectedCraft->warheadLauncherCooldownTicks[launcherIdx] = 0;
	}
	selectedCraft->warheadLauncherFlags[0] =
		(uint8_t)((selectedCraft->warheadLauncherFlags[0] & 0x80u) |
				  (uint8_t)g_players[playerIdx].savedCraftSettingsRaw[8]);
	selectedCraft->warheadLauncherFlags[1] =
		(uint8_t)((selectedCraft->warheadLauncherFlags[1] & 0x80u) |
				  (uint8_t)g_players[playerIdx].savedCraftSettingsRaw[9]);
	selectedCraft->warheadLockTicks = 0;

	{
		int maxShieldPerFace;
		uint8_t shieldMode;

#ifdef XWA_MODERN
		maxShieldPerFace =
			2 * XwaStatsProfiles_Value(selectedObjIdx, XWA_STATS_SHIELDS,
									   g_modelDefs[selectedCraft->modelDefIndex].shieldStrength);
#else
		maxShieldPerFace = 2 * g_modelDefs[selectedCraft->modelDefIndex].shieldStrength;
#endif
		shieldMode = (uint8_t)g_players[playerIdx].savedCraftSettingsRaw[5];
		selectedCraft->shieldDistribMode = shieldMode;
		switch (shieldMode) {
			case 0: {
				int shieldFront;

				shieldFront = selectedCraft->shieldFront;
				if (shieldFront > maxShieldPerFace) {
					selectedCraft->shieldFront = maxShieldPerFace;
					selectedCraft->shieldRear = shieldFront - maxShieldPerFace;
				}
				break;
			}
			case 1: {
				int halfFront;

				halfFront = selectedCraft->shieldFront >> 1;
				selectedCraft->shieldFront = halfFront;
				selectedCraft->shieldRear = halfFront;
				break;
			}
			case 2: {
				int shieldFront;

				shieldFront = selectedCraft->shieldFront;
				selectedCraft->shieldFront = 0;
				selectedCraft->shieldRear = shieldFront;
				if (shieldFront > maxShieldPerFace) {
					selectedCraft->shieldRear = maxShieldPerFace;
					selectedCraft->shieldFront = shieldFront - maxShieldPerFace;
				}
				break;
			}
		}
	}

	selectedCraft->shieldRedirect = (uint8_t)g_players[playerIdx].savedCraftSettingsRaw[3];
	selectedCraft->laserRedirect = (uint8_t)g_players[playerIdx].savedCraftSettingsRaw[2];
	selectedCraft->beamLevel = (uint8_t)g_players[playerIdx].savedCraftSettingsRaw[4];

	g_players[playerIdx].objectIndex = (uint16_t)selectedObjIdx;
	g_players[playerIdx].boundObjectSignature = g_objectTable[selectedObjIdx].objectSignature;
	g_players[playerIdx].regionIndex = g_objectTable[selectedObjIdx].regionIdx;
	if (g_players[playerIdx].savedHudEnabled) {
		Hud_SetHudEnabled((int)playerIdx, 1);
	}
	g_players[playerIdx].regionSessionId = 0;
	g_players[playerIdx].hyperspacePhase = PLAYER_HYPERSPACE_PHASE_NONE;
	if (g_players[playerIdx].hasCheckpointFlag) {
		g_players[playerIdx].currentSeatIdx = 1;
	}
	if (playerIdx == (unsigned int)g_localPlayer) {
		FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_TRANSFER, 0);
		FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_ARRIVAL, 0);
		FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_JUMP, 0);
		ForceFeedback_EnableEffects();
	}
	g_objPrevX[playerIdx] = g_objectTable[selectedObjIdx].world_x;
	g_objPrevY[playerIdx] = g_objectTable[selectedObjIdx].world_y;
	g_objPrevZ[playerIdx] = g_objectTable[selectedObjIdx].world_z;

	if (matchedPreferredSignature || previousObjIdx != 0xffffu) {
		selectedCraft->throttleSpeed =
			(uint16_t)((uint8_t)g_players[playerIdx].savedCraftSettingsRaw[0] |
					   ((uint16_t)(uint8_t)g_players[playerIdx].savedCraftSettingsRaw[1] << 8));
	}

	if (!matchedPreferredSignature) {
		g_players[playerIdx].selectedWarhead = 0;
		g_players[playerIdx].selectedWeaponMode = 0;
	}
	g_players[playerIdx].targetCycleStart = -1;
	g_players[playerIdx].targetingState = -1;
	g_players[playerIdx].selectedTargetComponent = 0;
	if (resetTargetState == 1) {
		g_players[playerIdx].hyperspaceRuntime.targetBoxEnabled = 1;
		g_players[playerIdx].currentTargetObjectIdx = 0xffffu;
		g_players[playerIdx].targetSubState = 0;
		g_players[playerIdx].targetPresetSlot[0] = -1;
		g_players[playerIdx].targetPresetSlot[1] = -1;
		g_players[playerIdx].targetPresetSlot[2] = -1;
		g_players[playerIdx].targetPresetSlot[3] = -1;
	}
	if (previousObjIdx != 0xffffu && g_objectTable[previousObjIdx].mobj != NULL) {
		AiController* ai;
		uint16_t targetObjIdx;

		g_players[playerIdx].currentTargetObjectIdx = 0xffffu;
		ai = pai_GetEffectiveAIController(selectedCraft);
		targetObjIdx = ai->targetObjIdx;
		if (targetObjIdx < 0x8000u) {
			g_players[playerIdx].currentTargetObjectIdx = (int16_t)targetObjIdx;
			g_players[playerIdx].selectedTargetComponent = 0;
		}
	}
	if ((uint16_t)g_players[playerIdx].currentTargetObjectIdx == (uint16_t)selectedObjIdx) {
		g_players[playerIdx].currentTargetObjectIdx = 0xffffu;
	}
	Player_ValidateCurrentTargets((int)playerIdx);
	g_players[playerIdx].missileLockState = 0;
	if (g_players[playerIdx].regionIndex != originalRegionIdx) {
		g_players[playerIdx].currentTargetObjectIdx = 0xffffu;
#ifdef XWA_MODERN
		/* The original keeps the lights of the previous region. */
		if (playerIdx == (unsigned int)g_localPlayer) {
			FlightLight_ClearDirectionalLights();
			FlightLight_AddCurrentRegionBackdropLights();
		}
#endif
	}
	selectedCraft->aiController.pendingPlanId = (uint8_t)pai_findplanbyname("nullpln");
	selectedCraft->aiController.targetObjIdx = -1;

	g_players[playerIdx].pendingActionTimer = 0;
	g_players[playerIdx].beamFireCooldownTimer = 0;
	g_players[playerIdx].gap71_field16 = 0;
	g_players[playerIdx].smoothedInputYaw = 0;
	g_players[playerIdx].smoothedInputPitch = 0;
	memset(&g_playerFlightTransientTimers[playerIdx], 0, 0x18u);
	g_players[playerIdx].smoothedInputRoll = 0;
	g_players[playerIdx].savedKeyMods = 0;
	g_players[playerIdx].keyModsHoldTimer = 0;
	g_players[playerIdx].engineWashSourceObjIdx = -1;
	g_playerFlightTransientTimers[playerIdx].field_18 = 0;

	(void)GetModelDefIndexFromType(g_objectTable[g_players[playerIdx].objectIndex].objectType);
	g_players[playerIdx].viewState.hudAimXSnapState = 0;
	g_players[playerIdx].lookYawOffset = 0;
	g_players[playerIdx].lookPitchOffset = 0;
	g_players[playerIdx].viewState.hudAimX = 0;
	g_players[playerIdx].viewState.hudAimY = 0;
	g_players[playerIdx].viewState.externalCameraActive = 0;
	g_players[playerIdx].viewState.cameraDistance = 1024;
	g_players[playerIdx].viewState.playerInputBlocked = 0;
	g_players[playerIdx].viewState.transitionTimer = 0;
	g_players[playerIdx].viewState.transitionDuration = 0;
	g_players[playerIdx].viewState.cameraFocusObjIdx = g_players[playerIdx].objectIndex;
	g_players[playerIdx].viewState.cameraPanDeltaX = 0;
	g_players[playerIdx].viewState.cameraPanDeltaY = 0;
	g_players[playerIdx].viewState.cameraPanDeltaZ = 0;
	g_players[playerIdx].viewState.cameraPitchDelta = 0;
	g_players[playerIdx].viewState.cameraYawDelta = 0;
	g_players[playerIdx].viewState.cameraRollDelta = 0;
	g_players[playerIdx].viewState.field_32 = 0;
	Hud_SetHudViewState(19, (int)playerIdx);
	if (playerIdx == (unsigned int)g_localPlayer) {
#ifdef XWA_MODERN
		fsfx_PlaySound(XwaCraftSounds_Interface(XWA_SOUND_BANK_MAP_EXIT, 17), 0xffffu, playerIdx);
#else
		fsfx_PlaySound(17, 0xffffu, playerIdx);
#endif
	}

	if (linkedPlayerIdx != -1) {
		g_players[linkedPlayerIdx].objectIndex = (uint16_t)selectedObjIdx;
		g_players[linkedPlayerIdx].boundObjectSignature = g_objectTable[selectedObjIdx].objectSignature;
		g_players[linkedPlayerIdx].regionIndex = g_objectTable[selectedObjIdx].regionIdx;
		g_players[linkedPlayerIdx].regionSessionId = 0;
		g_players[linkedPlayerIdx].hyperspacePhase = PLAYER_HYPERSPACE_PHASE_NONE;
		if (g_players[linkedPlayerIdx].hasCheckpointFlag) {
			g_players[linkedPlayerIdx].currentSeatIdx = 1;
		}
		if (linkedPlayerIdx == g_localPlayer) {
			FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_TRANSFER, 0);
			FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_ARRIVAL, 0);
			FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_JUMP, 0);
			ForceFeedback_EnableEffects();
		}
		g_objPrevX[linkedPlayerIdx] = g_objectTable[selectedObjIdx].world_x;
		g_objPrevY[linkedPlayerIdx] = g_objectTable[selectedObjIdx].world_y;
		g_objPrevZ[linkedPlayerIdx] = g_objectTable[selectedObjIdx].world_z;

		if (!matchedPreferredSignature) {
			g_players[linkedPlayerIdx].selectedWarhead = 0;
			g_players[linkedPlayerIdx].selectedWeaponMode = 0;
		}
		g_players[linkedPlayerIdx].targetCycleStart = -1;
		g_players[linkedPlayerIdx].targetingState = -1;
		g_players[linkedPlayerIdx].selectedTargetComponent = 0;
		if (resetTargetState == 1) {
			g_players[linkedPlayerIdx].hyperspaceRuntime.targetBoxEnabled = 1;
			g_players[linkedPlayerIdx].currentTargetObjectIdx = 0xffffu;
			g_players[linkedPlayerIdx].targetSubState = 0;
			g_players[linkedPlayerIdx].targetPresetSlot[0] = -1;
			g_players[linkedPlayerIdx].targetPresetSlot[1] = -1;
			g_players[linkedPlayerIdx].targetPresetSlot[2] = -1;
			g_players[linkedPlayerIdx].targetPresetSlot[3] = -1;
		}
		if (previousObjIdx != 0xffffu && g_objectTable[previousObjIdx].mobj != NULL) {
			AiController* ai;
			uint16_t targetObjIdx;

			g_players[linkedPlayerIdx].currentTargetObjectIdx = 0xffffu;
			ai = pai_GetEffectiveAIController(selectedCraft);
			targetObjIdx = ai->targetObjIdx;
			if (targetObjIdx < 0x8000u) {
				g_players[linkedPlayerIdx].currentTargetObjectIdx = (int16_t)targetObjIdx;
				g_players[linkedPlayerIdx].selectedTargetComponent = 0;
			}
		}
		if ((uint16_t)g_players[linkedPlayerIdx].currentTargetObjectIdx == (uint16_t)selectedObjIdx) {
			g_players[linkedPlayerIdx].currentTargetObjectIdx = 0xffffu;
		}
		Player_ValidateCurrentTargets((int)linkedPlayerIdx);
		g_players[linkedPlayerIdx].missileLockState = 0;
		if (g_players[linkedPlayerIdx].regionIndex != originalRegionIdx) {
			g_players[linkedPlayerIdx].currentTargetObjectIdx = 0xffffu;
		}

		g_players[linkedPlayerIdx].pendingActionTimer = 0;
		g_players[linkedPlayerIdx].beamFireCooldownTimer = 0;
		g_players[linkedPlayerIdx].gap71_field16 = 0;
		g_players[linkedPlayerIdx].smoothedInputYaw = 0;
		g_players[linkedPlayerIdx].smoothedInputPitch = 0;
		g_players[linkedPlayerIdx].smoothedInputRoll = 0;
		g_players[linkedPlayerIdx].savedKeyMods = 0;
		g_players[linkedPlayerIdx].keyModsHoldTimer = 0;
		memset(&g_playerFlightTransientTimers[linkedPlayerIdx], 0, 0x18u);
		g_playerFlightTransientTimers[linkedPlayerIdx].field_18 = 0;
		g_players[linkedPlayerIdx].engineWashSourceObjIdx = -1;

		(void)GetModelDefIndexFromType(g_objectTable[g_players[linkedPlayerIdx].objectIndex].objectType);
		g_players[linkedPlayerIdx].viewState.hudAimXSnapState = 0;
		g_players[linkedPlayerIdx].viewState.hudAimX = 0;
		g_players[linkedPlayerIdx].viewState.hudAimY = 0;
		g_players[linkedPlayerIdx].viewState.externalCameraActive = 0;
		g_players[linkedPlayerIdx].viewState.cameraDistance = 1024;
		g_players[linkedPlayerIdx].viewState.transitionTimer = 0;
		g_players[linkedPlayerIdx].viewState.transitionDuration = 0;
		g_players[linkedPlayerIdx].viewState.playerInputBlocked = 0;
		g_players[linkedPlayerIdx].viewState.cameraFocusObjIdx = g_players[linkedPlayerIdx].objectIndex;
		g_players[linkedPlayerIdx].viewState.cameraPanDeltaX = 0;
		g_players[linkedPlayerIdx].viewState.cameraPanDeltaY = 0;
		g_players[linkedPlayerIdx].viewState.cameraPanDeltaZ = 0;
		g_players[linkedPlayerIdx].viewState.cameraPitchDelta = 0;
		g_players[linkedPlayerIdx].viewState.cameraYawDelta = 0;
		g_players[linkedPlayerIdx].viewState.cameraRollDelta = 0;
		g_players[linkedPlayerIdx].viewState.field_32 = 0;
		Hud_SetHudViewState(19, (int)linkedPlayerIdx);
		if (linkedPlayerIdx == g_localPlayer) {
			fsfx_PlaySound(17, 0xffffu, linkedPlayerIdx);
		}
	}

	Mission_SetActiveRegionObjectRanges(savedRegionIdx);
	return 0;
}

// FUNCTION: XWA 0x41FA00
int Player_UnbindFromCurrentCraft(int playerIdx, int requireAnotherOwnedCraft, int restoreMissionAiPlan) {
	int objectIndex;
	int sharingPlayerIdx;
	unsigned int i;
	int savedRegionIdx;

	savedRegionIdx = regionIdx;

	if (requireAnotherOwnedCraft == 1) {
		int regionCursor;
		int remainingRegions;
		int craftCount;
		int found;

		craftCount = 0;
		found = 0;
		remainingRegions = g_missionRegionCount - 1;
		regionCursor = g_players[playerIdx].regionIndex;

		if (remainingRegions != 0) {
			do {
				uint32_t objectSlot;

				Mission_SetActiveRegionObjectRanges(regionCursor);
				for (objectSlot = g_activeRegionObjectSlotStart;
					 objectSlot < g_activeRegionCraftObjectSlotEnd; ++objectSlot) {
					ObjectRecord* scanObj;

					scanObj = &g_objectTable[objectSlot];
					if (scanObj->objectType != OBJ_None) {
						MobileObject* mobj;
						CraftData* scanCraft;
						uint8_t craftState;

						mobj = scanObj->mobj;
						scanCraft = mobj->pCraft;
						if (g_missionFlightGroups[scanObj->flightGroupIdx].playerOwnerIdx == playerIdx) {
							craftState = scanCraft->craftState;
							if (craftState != CRAFT_STATE_DYING &&
								craftState != CRAFT_STATE_ENTERING_HYPERSPACE &&
								craftState != CRAFT_STATE_DESTROYED) {
								++craftCount;
								if ((uint16_t)craftCount > 1u) {
									found = 1;
									break;
								}
							}
						}
					}
				}

				if (found) {
					break;
				}

				++regionCursor;
				if (regionCursor >= g_missionRegionCount - 1) {
					regionCursor = 0;
				}
				--remainingRegions;
			} while (remainingRegions != 0);
		}

		Mission_SetActiveRegionObjectRanges(savedRegionIdx);
		if ((uint16_t)craftCount <= 1u) {
			return 0;
		}
	}

	sharingPlayerIdx = -1;
	for (i = 0; i < XWA_PLAYER_COUNT; ++i) {
		if (i != (unsigned int)playerIdx && g_players[i].connectedFlag != 0 &&
			g_players[i].objectIndex == g_players[playerIdx].objectIndex) {
			sharingPlayerIdx = i;
		}
	}

	objectIndex = g_players[playerIdx].objectIndex;
	if (objectIndex == 0xffff) {
		return 0;
	}

	if (sharingPlayerIdx == -1) {
		CraftData* craft;
		int shieldTotal;

		g_objectTable[objectIndex].playerOwnerIdx = -1;
		g_objectTable[objectIndex].mobj->orientMatrixDirty = 1;
		g_objectTable[objectIndex].mobj->moveVectorDirty = 1;
		collide_ResetNeighborProximityLists((uint16_t)objectIndex);
		collide_ResetObjectProximityForSlot((uint16_t)objectIndex);
		Player_SaveCraftSettings(playerIdx);

		craft = g_objectTable[objectIndex].mobj->pCraft;
		for (i = 0; i < 3; ++i) {
			craft->laserLinkMode[i] = 0;
			craft->laserLinkMode[i + 3] = 0;
			craft->laserLinkNextSlot[i] = 0;
			craft->laserFireCooldownTicks[i] = 0;
			craft->laserLastFireTimestamp[i] = 0;
		}
		for (i = 0; i < 2; ++i) {
			craft->warheadLauncherFlags[i] = (uint8_t)((craft->warheadLauncherFlags[i] & 0x80u) | 1u);
			craft->warheadLauncherCooldownTicks[i] = 0;
		}
		shieldTotal = craft->shieldFront + craft->shieldRear;
		craft->warheadLockTicks = 0;
		craft->shieldFront = shieldTotal;
		craft->shieldRear = 0;
		craft->shieldDistribMode = 0;

		g_players[playerIdx].objectIndex = 0xffff;
		g_players[playerIdx].regionSessionId = 0;
		g_players[playerIdx].hyperspacePhase = PLAYER_HYPERSPACE_PHASE_NONE;
		if (playerIdx == g_localPlayer) {
			FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_TRANSFER, 0);
			FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_ARRIVAL, 0);
			FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_JUMP, 0);
		}
		g_players[playerIdx].missileLockState = 0;
		g_players[playerIdx].gap71_field16 = 0;
		g_players[playerIdx].smoothedInputYaw = 0;
		g_players[playerIdx].smoothedInputPitch = 0;
		g_players[playerIdx].smoothedInputRoll = 0;
		g_players[playerIdx].savedKeyMods = 0;
		g_players[playerIdx].keyModsHoldTimer = 0;
		g_players[playerIdx].engineWashSourceObjIdx = -1;

		g_curCraft->aiController.currentOrderSlot = 0;
		if (restoreMissionAiPlan) {
			uint16_t planId;
			PlanRecord* plan;
			uint16_t throttle;

			planId = g_builtinPlanIdByNameIndex
				[g_orderLeaderBuiltinPlanNameIndex
					 [g_missionFlightGroups[g_objectTable[objectIndex].flightGroupIdx]
						  .fg.orders[4 * g_objectTable[objectIndex].regionIdx]
						  .order]];
			g_curCraft->aiController.currentPlanId = planId;
			g_curCraft->aiController.pendingPlanId = planId;
			plan = &g_planTable[planId];

			if (strcmp(plan->name, "nullpln") == 0 || strcmp(plan->name, "stationaryldrpln") == 0 ||
				strcmp(plan->name, "stationaryflwpln") == 0 || strcmp(plan->name, "disabledpln") == 0) {
				throttle = 0;
			} else if (strcmp(plan->name, "escortldr1pln") == 0) {
				throttle = 0x8000u;
			} else {
				throttle = g_orderThrottleToCraftThrottleSpeed
					[g_missionFlightGroups[g_objectTable[objectIndex].flightGroupIdx]
						 .fg.orders[4 * g_objectTable[objectIndex].regionIdx]
						 .throttle];
			}

			craft->throttleSpeed = throttle;
			g_objectTable[objectIndex].mobj->speed =
				(uint16_t)MATH2_fraction(g_modelDefs[craft->modelDefIndex].maxSpeed, throttle);
			g_objectTable[objectIndex].mobj->speedRemainder = 0;
#ifdef XWA_MODERN
			/* The lines above set the speed from the model's top speed. Scale
			   it to the craft's own top speed, which its stats profile can
			   change. */
			XwaStatsProfiles_ScaleSpeed(objectIndex);
#endif

			g_curCraft = craft;
			pai_setupcraftcontext(objectIndex);
			pai_ApplyPendingPlanTargetAndManeuver(objectIndex);

			if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
				uint32_t targetObjIdx;

				targetObjIdx = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;
				if ((targetObjIdx >= g_activeRegionObjectSlotStart &&
					 targetObjIdx < g_activeRegionCraftObjectSlotEnd) ||
					(targetObjIdx >= g_objScanStart && targetObjIdx < g_regionStaticObjectSlotEnd)) {
					int matchesOrderTarget;
					unsigned int orderSlot;

					matchesOrderTarget = 0;
					for (orderSlot = 0; orderSlot < 3u; ++orderSlot) {
						g_paiContext.curOrderCoord.orderSlot = orderSlot;
						if (pai_CurrentOrderTargetsMatchObject(
								(uint16_t)g_players[playerIdx].currentTargetObjectIdx)) {
							matchesOrderTarget = 1;
						}
					}
					if (matchesOrderTarget) {
						pai_GetEffectiveAIController(craft)->candidateTargetIdx =
							(uint16_t)g_players[playerIdx].currentTargetObjectIdx;
						return 1;
					}
				}
			}

			return 1;
		}

		g_curCraft->aiController.pendingPlanId = (uint8_t)pai_findplanbyname("nullpln");
		g_curCraft->aiController.currentPlanId = g_curCraft->aiController.pendingPlanId;
		g_curCraft = craft;
		pai_setupcraftcontext(objectIndex);
		pai_ApplyPendingPlanTargetAndManeuver(objectIndex);
		craft->aiFlight.enterFlag = 0;
		craft->aiFlight.headingState = 0;
		craft->aiFlight.turnState = 0;
		craft->aiFlight.climbState = 0;
		craft->aiFlight.diveState = 0;
		return 1;
	}

	if (!g_players[playerIdx].hasCheckpointFlag) {
		Player_SaveCraftSettings(playerIdx);
		g_players[playerIdx].objectIndex = 0xffff;
		g_players[playerIdx].regionSessionId = 0;
		g_players[playerIdx].hyperspacePhase = PLAYER_HYPERSPACE_PHASE_NONE;
		if (playerIdx == g_localPlayer) {
			FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_TRANSFER, 0);
			FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_ARRIVAL, 0);
			FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_JUMP, 0);
		}
		g_players[playerIdx].missileLockState = 0;
		g_players[playerIdx].gap71_field16 = 0;
		g_players[playerIdx].smoothedInputYaw = 0;
		g_players[playerIdx].smoothedInputPitch = 0;
		g_players[playerIdx].smoothedInputRoll = 0;
		g_players[playerIdx].savedKeyMods = 0;
		g_players[playerIdx].keyModsHoldTimer = 0;
		g_players[playerIdx].engineWashSourceObjIdx = -1;
		g_objectTable[objectIndex].playerOwnerIdx = sharingPlayerIdx;
		g_objectTable[objectIndex].mobj->orientMatrixDirty = 1;
		g_objectTable[objectIndex].mobj->moveVectorDirty = 1;
		g_players[sharingPlayerIdx].hasCheckpointFlag = 0;
		return 1;
	}

	g_players[playerIdx].hasCheckpointFlag = 0;
	Player_SaveCraftSettings(playerIdx);
	objectIndex = 0xffff;
	g_players[playerIdx].objectIndex = objectIndex;
	g_players[playerIdx].regionSessionId = 0;
	g_players[playerIdx].hyperspacePhase = PLAYER_HYPERSPACE_PHASE_NONE;
	if (playerIdx == g_localPlayer) {
		FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_TRANSFER, 0);
		FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_ARRIVAL, 0);
		FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_JUMP, 0);
	}
	g_players[playerIdx].missileLockState = 0;
	g_players[playerIdx].gap71_field16 = 0;
	g_players[playerIdx].smoothedInputYaw = 0;
	g_players[playerIdx].smoothedInputPitch = 0;
	g_players[playerIdx].smoothedInputRoll = 0;
	g_players[playerIdx].savedKeyMods = 0;
	g_players[playerIdx].keyModsHoldTimer = 0;
	g_players[playerIdx].engineWashSourceObjIdx = (ObjectIndex)objectIndex;
	return 1;
}

// FUNCTION: XWA 0x420240
void Player_SaveCraftSettings(int playerIdx) {
	int objectIdx;
	CraftData* craft;
	char* saved;

	if (g_players[playerIdx].mapCameraState) {
		objectIdx = g_players[playerIdx].altViewObjectIdx;
	} else {
		objectIdx = g_players[playerIdx].objectIndex;
	}

	craft = g_objectTable[objectIdx].mobj->pCraft;
	if (craft == NULL) {
		DebugPrintf("NULL craft data pointer in Save_Player_Craft_Settings()!\n");
		return;
	}

	saved = g_players[playerIdx].savedCraftSettingsRaw;
	*(uint16_t*)saved = craft->throttleSpeed;
	saved[2] = (char)craft->laserRedirect;
	saved[3] = (char)craft->shieldRedirect;
	saved[4] = (char)craft->beamLevel;
	saved[5] = (char)craft->shieldDistribMode;
	saved[6] = (char)craft->laserLinkMode[0];
	saved[7] = (char)craft->laserLinkMode[1];
	saved[8] = (char)(craft->warheadLauncherFlags[0] & 3u);
	saved[9] = (char)(craft->warheadLauncherFlags[1] & 3u);
}

// FUNCTION: XWA 0x4201E0
int Player_ResetGunnerSeatCameraState(unsigned int playerIdx, int objectIndex, int resetFlags) {
	g_players[playerIdx].lookYawOffset = 0;
	g_players[playerIdx].lookPitchOffset = 0;
	FlightView_UpdatePlayerCamera((int)playerIdx);
	if (g_players[playerIdx].inputDisabledFlag == 5) {
		g_players[playerIdx].inputDisabledFlag = 0;
	}
	if (playerIdx == (unsigned int)g_localPlayer) {
#ifdef XWA_MODERN
		fsfx_PlaySound(XwaCraftSounds_Interface(XWA_SOUND_BANK_TURRET_SWITCH, 17), 0xffffu, playerIdx);
#else
		fsfx_PlaySound(17, 0xffffu, playerIdx);
#endif
	}
	return 0;
}
