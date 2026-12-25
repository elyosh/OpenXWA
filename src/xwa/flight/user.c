#include "xwa/flight/user.h"

#include "xwa/assets/file_io.h"
#include "xwa/assets/flight_model.h"
#include "xwa/assets/model_def.h"
#include "xwa/assets/model_mesh.h"
#include "xwa/assets/object_type.h"
#include "xwa/assets/object_type_info.h"
#include "xwa/audio/fsfx.h"
#include "xwa/audio/music.h"
#include "xwa/audio/sound.h"
#include "xwa/config/game_config.h"
#include "xwa/console/console.h"
#include "xwa/flight/ai/pai.h"
#include "xwa/flight/ai/pai_plan.h"
#include "xwa/flight/ai/paiman.h"
#include "xwa/flight/film.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/flight_display.h"
#include "xwa/flight/flight_light.h"
#include "xwa/flight/flight_map.h"
#include "xwa/flight/flight_net.h"
#include "xwa/flight/hangar.h"
#include "xwa/flight/hud/hud.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/net_session.h"
#include "xwa/flight/object/collision.h"
#include "xwa/flight/object/laser.h"
#include "xwa/flight/object/object.h"
#include "xwa/flight/player/player.h"
#include "xwa/flight/starfield.h"
#include "xwa/flight/yard.h"
#include "xwa/frontend/frontend_color.h"
#include "xwa/frontend/frontend_mission.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/input/dinput.h"
#include "xwa/input/forcefeedback.h"
#include "xwa/math/trig2.h"
#include "xwa/render/renderer.h"
#include "xwa/render/renderer_internal.h"
#include "xwa/util/random.h"
#include "xwa/util/time.h"
#include "xwa_runtime/compat/win32_api.h"
#include "xwa_runtime/models/model_roles.h"
#include "xwa_runtime/runtime/wide_arithmetic.h"
#ifdef XWA_MODERN
#include "xwa_runtime/camera/exterior_hud.h"
#include "xwa_runtime/hooks/orientation_hook.h"
#include "xwa_runtime/input/flight_controls.h"
#include "xwa_runtime/input/throttle_steps.h"
#include "xwa_runtime/models/articulation.h"
#include "xwa_runtime/models/craft_hyperspace.h"
#include "xwa_runtime/models/craft_sounds.h"
#include "xwa_runtime/models/effect_records.h"
#include "xwa_runtime/models/gunner_seats.h"
#include "xwa_runtime/models/mission_settings.h"
#include "xwa_runtime/models/opt_synth.h"
#include "xwa_runtime/models/slam.h"
#include "xwa_runtime/models/stats_profiles.h"
#include "xwa_runtime/models/warhead_launchers.h"
#include "xwa_runtime/models/weapon_rates.h"
#include "xwa_runtime/models/weapon_stats.h"
#include "xwa_runtime/runtime/flight_dialogs.h"
#include "xwa_runtime/runtime/flight_modal.h"
#include "xwa_runtime/runtime/flight_pause_task.h"
#include "xwa_runtime/runtime/port.h"
#include "xwa_runtime/snapshot/snapshot_hud.h"
#include "xwa_runtime/timing/high_rate_motion.h"
#include "xwa_runtime/timing/modern_flight_timing.h"
#endif

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// GLOBAL: XWA 0x7CA180
uint16_t g_targetAngleScore;
// GLOBAL: XWA 0x5FFB90
int g_filmFeatureEnabled = 1;
// GLOBAL: XWA 0x5FFBE8
const uint16_t g_planReportMessageIdByPlanId[PAI_PLAN_REPORT_MESSAGE_COUNT] = {
	0x00b7,
	0x00b7,
	0x00b7,
	0x00cf,
	0x00ca,
	0x00d2,
	0x00cf,
	0x00ca,
	0x00cf,
	0x00ca,
	0x00cf,
	0x00ca,
	0x00ba,
	0x00bc,
	0x00be,
	0x00bb,
	0x00ba,
	0x00bd,
	0x00bd,
	0x00bf,
	0x00bc,
	0x00be,
	0x00bd,
	0x00bd,
	0x00c0,
	0x00c1,
	0x00bc,
	0x00be,
	0x00bd,
	0x00c1,
	0x00bc,
	0x00be,
	0x00bd,
	0x00c2,
	0x00c5,
	0x00c2,
	0x00c2,
	0x00c3,
	0x00c2,
	0x00c4,
	0x00c2,
	0x00c6,
	0x00d5,
	0x00d5,
	0x00c6,
	0x00c7,
	0x00c6,
	0x00c8,
	0x00c9,
	0x00d3,
	0x00cd,
	0x00cb,
	0x00cd,
	0x00cc,
	0x00ce,
	0x00cd,
	0x00b7,
	0x00ca,
	0x00cf,
	0x00cf,
	0x00d0,
	0x00d1,
	0x00b9,
	0x00b9,
	0x00cf,
	0x00cf,
	0x00d3,
	0x00d4,
	0x00d6,
	0x00c2,
	0x00ba,
	0x00d7,
	0x00d7,
	0x00d7,
	0x00cd,
	0x00d9,
	0x00d8,
	0x00da,
	0x00db,
	0x00dc,
	0x00dd,
	0x00de,
	0x00df,
	0x00e0,
	0x00e1,
	0x00e2,
	0x00e3,
	0x00e5,
	0x00e6,
	0x00e7,
	0x00e8,
	0x00e9,
	0x00f9,
	0x00eb,
	0x00ea,
	0x00ec,
	0x00ed,
	0x00ee,
	0x00ef,
	0x00f0,
	0x00f1,
	0x00f2,
	0x00f3,
	0x00f4,
	0x00f5,
	0x00f6,
	0x00f7,
	0x00f8,
	0x00fa,
	0x00fb,
	0x00fc,
	0x00fd,
	0x00fe,
	0x00ff,
	0x0100,
	0x0101,
#ifdef XWA_MODERN
	/* The original table ends here. Plans 116 to 118 read the first values of
	   the table after it, g_debrisDensityByGraphicsDetail. */
	0x0002,
	0x0003,
	0x0005,
#endif
};
// GLOBAL: XWA 0x5FFCD0
const uint16_t g_debrisDensityByGraphicsDetail[4] = { 2, 3, 5, 7 };
// GLOBAL: XWA 0x5FFCD8
const uint16_t g_starDensityByGraphicsDetail[4] = { 4, 3, 2, 1 };
// GLOBAL: XWA 0x5FFCE0
const uint16_t g_backdropsByGraphicsDetail[4] = { 0, 0, 0, 1 };
// GLOBAL: XWA 0x5FFCE8
const uint16_t g_debrisByGraphicsDetail[4] = { 0, 0, 1, 1 };
// GLOBAL: XWA 0x5FFCF0
const uint16_t g_localLightsByGraphicsDetail[4] = { 0, 0, 1, 2 };
// GLOBAL: XWA 0x5FFCF8
const uint16_t g_specularByGraphicsDetail[4] = { 0, 0, 0, 1 };
// GLOBAL: XWA 0x5FFD00
const uint16_t g_dirLightingByGraphicsDetail[4] = { 1, 1, 1, 1 };
// GLOBAL: XWA 0x5FFD08
const uint16_t g_hitEffectsByGraphicsDetail[4] = { 0, 0, 1, 1 };
// GLOBAL: XWA 0x5FFD10
const uint16_t g_particleEffectsByGraphicsDetail[4] = { 0, 0, 1, 1 };
// GLOBAL: XWA 0x5FFD18
const uint16_t g_trailsByGraphicsDetail[4] = { 0, 0, 1, 1 };
// GLOBAL: XWA 0x5FFD20
const uint16_t g_engineGlowByGraphicsDetail[4] = { 0, 0, 1, 1 };
// GLOBAL: XWA 0x5FFD28
const uint16_t g_lensFlareByGraphicsDetail[4] = { 0, 0, 1, 1 };
// GLOBAL: XWA 0x5FFD30
const uint16_t g_yardLodByGraphicsDetail[4] = { 3, 8, 12, 16 };

extern __inline char Object_HasActiveDecoyBeam(uint16_t objIdx);

#ifndef XWA_MODERN
int Console_HandleKey(uint16_t key, unsigned int playerIdx);
#endif

// FUNCTION: XWA 0x4F9320
void Flight_UpdateEntity(unsigned int playerIdx) {
#ifndef XWA_MODERN
	GameConfig oldConfig;
#endif
	int seatIdx;

	if (g_flightMissionEndPending == 1) {
		return;
	}

	if (!g_flightSimSideEffectsSuppressed) {
		int focusObjIdx;

		focusObjIdx = g_players[playerIdx].viewState.cameraFocusObjIdx;
		if (focusObjIdx != 0xffff &&
			(g_objectTable[focusObjIdx].objectType == OBJ_None ||
			 (g_objectTable[focusObjIdx].objectType >= OBJ_ExplosionTextureGroup2000 &&
			  g_objectTable[focusObjIdx].objectType <= OBJ_AnimationTextureGroup2008))) {
			if (g_players[playerIdx].mapCameraState) {
				g_players[playerIdx].viewState.cameraFocusObjIdx = 0xffff;
			} else {
				g_players[playerIdx].viewState.transitionTimer = 0;
				g_players[playerIdx].viewState.cameraFocusObjIdx = g_players[playerIdx].objectIndex;
				if (g_filmPlaybackMode && g_filmOverlayActive == 1) {
					g_filmOverlayViewState.cameraFocusObjIdx = g_players[playerIdx].objectIndex;
				}
				Player_StepExtView((int)playerIdx);
				if (g_players[playerIdx].savedHudEnabled) {
					Hud_SetHudEnabled((int)playerIdx, 1);
				}
			}
		}

		if (g_players[playerIdx].mapCameraState && g_players[playerIdx].viewState.aimTargetIdx != 0xffff &&
			g_objectTable[g_players[playerIdx].viewState.aimTargetIdx].objectType == OBJ_None) {
			g_players[playerIdx].viewState.aimTargetIdx = 0xffff;
		}

		if (g_filmPlaybackMode && g_filmOverlayActive == 1 && playerIdx == (unsigned int)g_localPlayer) {
			if (g_filmOverlayViewState.cameraFocusObjIdx != 0xffff &&
				(g_objectTable[g_filmOverlayViewState.cameraFocusObjIdx].objectType == OBJ_None ||
				 (g_objectTable[g_filmOverlayViewState.cameraFocusObjIdx].objectType >=
					  OBJ_ExplosionTextureGroup2000 &&
				  g_objectTable[g_filmOverlayViewState.cameraFocusObjIdx].objectType <=
					  OBJ_AnimationTextureGroup2008))) {
				int objectIndex = g_players[g_localPlayer].objectIndex;

				g_filmOverlayViewState.transitionTimer = 0;
				if (g_filmOverlayViewState.cameraFocusObjIdx == objectIndex) {
					g_filmOverlayActive = 0;
				} else {
					g_filmOverlayViewState.cameraFocusObjIdx = objectIndex;
					if (objectIndex == g_filmOverlayViewState.aimTargetIdx) {
						g_filmOverlayViewState.aimTargetIdx = 0xffff;
					}
				}
			}
			if (g_filmOverlayViewState.aimTargetIdx != 0xffff &&
				g_objectTable[g_filmOverlayViewState.aimTargetIdx].objectType == OBJ_None) {
				g_filmOverlayViewState.aimTargetIdx = 0xffff;
			}
		}
	}
	FlightInput_Read((int)playerIdx);
	FlightInput_ScaleAxesForFlight();

#ifdef XWA_MODERN
	/* A mission can choose whether the player is put in the
	   turret, and at what mission time. A mission that doesn't set it keeps
	   the stock test. */
	if ((XwaMissionSettings_ForcePlayerInTurret() >= 0
			 ? XwaMissionSettings_ForcePlayerInTurretAt(
				   g_missionElapsedClock.hours, g_missionElapsedClock.minutes, g_missionElapsedClock.seconds)
			 : g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId] == 1 &&
				   !g_missionElapsedClock.hours && !g_missionElapsedClock.minutes &&
				   g_missionElapsedClock.seconds == 8u) &&
		!g_players[playerIdx].currentSeatIdx) {
#else
	if (g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId] == 1 &&
		!g_missionElapsedClock.hours && !g_missionElapsedClock.minutes &&
		g_missionElapsedClock.seconds == 8u && !g_players[playerIdx].currentSeatIdx) {
#endif
		g_currentActionKey = KEY_G;
	}

	if (g_players[playerIdx].consoleKeyDelay) {
		--g_players[playerIdx].consoleKeyDelay;
	} else if (g_players[playerIdx].hudEnabled && !g_players[playerIdx].viewState.externalCameraActive &&
			   g_players[playerIdx].mfd.consolePageAvailable &&
			   g_players[playerIdx].mfd.page[g_players[playerIdx].mfd.activeIndex] == 7 &&
			   g_currentActionKey != KEY_CONSOLE_TOGGLE
#ifndef XWA_MODERN
			   && !Console_HandleKey(g_currentActionKey, playerIdx)
#endif
	) {
#ifdef XWA_MODERN
		/* The port doesn't include the original console command parser.
		   Keys on the console page are still dropped here, so they don't
		   trigger flight actions. */
#endif
		g_currentActionKey = KEY_NONE;
	}

	if (playerIdx == (unsigned int)g_localPlayer && !g_flightSimSideEffectsSuppressed) {
#ifdef XWA_MODERN
		if (XwaFlightDialogs_IsFlightOptionsPending() || XwaFlightModal_IsActive()) {
			if (XwaFlightDialogs_RunFlightOptions(playerIdx)) {
				return;
			}
		} else
#endif
			switch (g_currentActionKey) {
				case KEY_ESCAPE:
#ifdef XWA_MODERN
					if (XwaFlightDialogs_RunFlightOptions(playerIdx)) {
						return;
					}
#else
				if (g_flightPlayerCount == 1) {
					if (g_filmPlaybackMode || g_filmRecording) {
						g_actionKey = KEY_NONE;
						if (g_filmPlaybackMode != 2 && g_filmRecording) {
							msg_emitInFlightMessage(MSG_FILM_NO_OPTIONS, (int)playerIdx);
							fsfx_PlaySound(63, 0xffffu, playerIdx);
						}
					} else {
						int exitToFrontend;

						g_inputTimestamp = Time_GetFrameDelta() + g_inputTimestamp;
						Sound_StopAllInstances();
						oldConfig = g_gameConfig;
						exitToFrontend = FlightDisplay_RunRestrictedOptionsModal();
						Flight_ApplyConfigToRuntime(&oldConfig, &g_gameConfig);
						Time_GetFrameDelta();
						if (!exitToFrontend) {
							msg_emitInFlightMessage(MSG_MISSION_RESUMED, (int)playerIdx);
						}
						g_actionKey = KEY_NONE;
						sub_4D4640();
						if (exitToFrontend) {
							g_flightReturnToFrontendRequested = 1;
							Player_EndFlightParticipation((int)playerIdx);
							if (playerIdx != (unsigned int)g_localPlayer) {
								msg_addMessagePtr(0, NetSession_GetPlayerName((int)playerIdx));
								msg_emitInFlightMessage(MSG_PLAYER_QUIT, g_localPlayer);
							}
							if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_QUICK_START &&
								g_pilotData.numHumanPlayersLastMission == 1) {
								int playerIff = (uint16_t)g_players[playerIdx].playerIff;
								if (g_missionFlightRuntimeState
										.teamGoalStatus[playerIff][TEAM_GOAL_PRIMARY] != 1) {
									g_missionFlightRuntimeState
										.teamScores[TEAM_SCORE_BONUS_TENTHS][playerIff] -= 2000;
								}
							}
						} else if (!g_useHardware3D) {
							Hud_RedrawSoftwareHudFrame();
						}
					}
				}
#endif
					break;
				case 152:
					g_flightRenderStatsDumpRequested = 1;
					break;
				case KEY_ALT_F: {
					unsigned int strength = ForceFeedback_GetStrength() + 1250;
					if (strength > 10000u) {
						strength = 0;
					}
					ForceFeedback_SetStrength(strength);
					fsfx_PlaySound(68, 0xffffu, playerIdx);
					g_msgArgTable[0] = (uint16_t)(strength / 1250u);
					g_msgArgTable[1] = 8;
					msg_emitInFlightMessage(MSG_FFEEDBACK, (int)playerIdx);
					break;
				}
				case 134: {
					unsigned int strength = ForceFeedback_GetCenteringStrength() + 1250;
					if (strength > 10000u) {
						strength = 0;
					}
					ForceFeedback_SetCenteringStrength(strength);
					fsfx_PlaySound(68, 0xffffu, playerIdx);
					g_msgArgTable[0] = (uint16_t)(strength / 1250u);
					g_msgArgTable[1] = 8;
					msg_emitInFlightMessage(MSG_FFEEDBACK_CENTERING, (int)playerIdx);
					break;
				}
				case 136:
					g_sw3dSkipOddScanlines = g_sw3dSkipOddScanlines == 0;
					break;
				case 143:
#ifdef XWA_MODERN
					XwaFlightPauseTask_Request(playerIdx);
#else
				if (g_flightPlayerCount == 1) {
					if (g_filmPlaybackMode || g_filmRecording) {
						g_actionKey = KEY_NONE;
						if (g_filmRecording) {
							msg_emitInFlightMessage(MSG_FILM_NO_PAUSE, (int)playerIdx);
							fsfx_PlaySound(63, 0xffffu, playerIdx);
						}
					} else {
						int16_t nextKey;

						g_inputTimestamp = Time_GetFrameDelta() + g_inputTimestamp;
						fsfx_PlaySound(68, 0xffffu, playerIdx);
						msg_emitInFlightMessage(MSG_MISSION_PAUSED, (int)playerIdx);
						if (!g_useHardware3D) {
							FlightSw_SetRenderTarget(NULL, 0, 0, 0);
							FlightSurface_Lock();
							FlightText_SetClipRect(0, 0, g_screenWidth, g_screenHeight);
							g_flightFillClipRectFn();
							FlightSurface_Unlock();
							Hud_BlitSoftwareHudTextPanes();
						} else {
							RenderScene_Initialize(1);
							FlightText_FlushQueue();
							RenderScene_DrawVisibleFaces();
						}
						FlightDisplay_Flip();
						Sound_StopAllInstances();
						Music_PauseIfInitialized();
						do {
							nextKey = 0;
							if (FlightInput_HasKeyReady()) {
								nextKey = FlightInput_GetNextKey();
							}
						} while (!nextKey);
						Music_ResumeIfInitialized();
						Time_GetFrameDelta();
						msg_emitInFlightMessage(MSG_MISSION_RESUMED, (int)playerIdx);
						g_actionKey = KEY_NONE;
						sub_4D4640();
					}
				}
#endif
					break;
				case 149:
					fsfx_PlaySound(68, 0xffffu, playerIdx);
					msg_emitInFlightMessage(MSG_VERSION, (int)playerIdx);
					break;
				case 232:
					if (!g_filmPlaybackMode) {
						fsfx_PlaySound(68, 0xffffu, playerIdx);
						FlightScreenshot_Capture();
					}
					break;
				case 131:
					if (!g_filmPlaybackMode && !g_filmRecording) {
						g_flightGraphicsDetailPreset = (uint8_t)(g_flightGraphicsDetailPreset + 1);
						if (g_flightGraphicsDetailPreset >= 4u) {
							g_flightGraphicsDetailPreset = 0;
						}
						Flight_ApplyGraphicsDetailPreset(g_flightGraphicsDetailPreset);
						msg_emitInFlightMessage((uint16_t)(g_flightGraphicsDetailPreset + 109),
												(int)playerIdx);
						fsfx_PlaySound(68, 0xffffu, playerIdx);
					}
					break;
				case 140:
					g_unusedFlightAction140ToggleFlag = g_unusedFlightAction140ToggleFlag == 0;
					break;
				case 146:
					if (g_flightSystemMessagesEnabled) {
						g_flightSystemMessagesEnabled = 0;
						msg_emitInFlightMessage(MSG_SYSTEMSGS_DISABLED, (int)playerIdx);
					} else {
						g_flightSystemMessagesEnabled = 1;
						msg_emitInFlightMessage(MSG_SYSTEMSGS_ENABLED, (int)playerIdx);
					}
					break;
				case KEY_SCROLL_LOCK:
					if (!g_players[playerIdx].currentSeatIdx && g_flightPlayerCount == 1 &&
						!g_filmPlaybackMode) {
						uint8_t oldEnabled = g_padlockMouseLookEnabled;
						g_padlockMouseLookEnabled = oldEnabled == 0;
						if (!oldEnabled) {
							g_padlockMouseLookIgnoreNextDelta = 1;
						}
					}
					break;
				default:
					break;
			}
		DInput_ReadKeyboardState();
		/* The keyboard look actions, keypad 2, 4, 5, 6 and 8 by default. */
		if (!g_players[playerIdx].viewState.externalCameraActive &&
			g_players[playerIdx].hyperspacePhase == PLAYER_HYPERSPACE_PHASE_NONE &&
			g_players[playerIdx].cockpitVisible && !g_players[playerIdx].currentSeatIdx &&
			g_players[playerIdx].cockpitLookAvailable && g_flightPlayerCount == 1) {
#ifdef XWA_MODERN
			XwaFlightControls_UpdateCockpitLook(playerIdx);
#else
			if (g_dinputKeyboardState[0x4b] || g_currentActionKey == KEY_PAD_4) {
				g_players[playerIdx].lookYawOffset -= 1200;
			}
			if (g_dinputKeyboardState[0x4d] || g_currentActionKey == KEY_PAD_6) {
				g_players[playerIdx].lookYawOffset += 1200;
			}
			if (g_dinputKeyboardState[0x48] || g_currentActionKey == KEY_PAD_8) {
				g_players[playerIdx].lookPitchOffset += 1200;
			}
			if (g_dinputKeyboardState[0x50] || g_currentActionKey == KEY_PAD_2) {
				g_players[playerIdx].lookPitchOffset -= 1200;
			}
			if (g_dinputKeyboardState[0x4c] || g_currentActionKey == KEY_PAD_5) {
				g_players[playerIdx].lookYawOffset = 0;
				g_players[playerIdx].lookPitchOffset = 0;
			}
#endif
			if (g_padlockMouseLookEnabled && !g_filmRecording && !g_filmPlaybackMode) {
				DInput_PollMouseState();
				if (!g_padlockMouseLookIgnoreNextDelta && (g_dinputMouseState.lX || g_dinputMouseState.lY)) {
#ifdef XWA_MODERN
					int scale =
						(abs(g_dinputMouseState.lX) > 85 || abs(g_dinputMouseState.lY) > 85) ? 40 : 15;
					g_players[playerIdx].lookYawOffset = (int16_t)(g_players[playerIdx].lookYawOffset +
																   scale * (int16_t)g_dinputMouseState.lX);
					g_players[playerIdx].lookPitchOffset =
						(int16_t)(g_players[playerIdx].lookPitchOffset +
								  (g_padlockMouseLookInvertPitch ? scale : -scale) *
									  (int16_t)g_dinputMouseState.lY);
#else
					if (abs(g_dinputMouseState.lX) <= 85 && abs(g_dinputMouseState.lY) <= 85) {
						g_players[playerIdx].lookYawOffset += (int16_t)(15 * g_dinputMouseState.lX);
						if (g_padlockMouseLookInvertPitch) {
							g_players[playerIdx].lookPitchOffset += (int16_t)(15 * g_dinputMouseState.lY);
						} else {
							g_players[playerIdx].lookPitchOffset -= (int16_t)(15 * g_dinputMouseState.lY);
						}
					} else {
						g_players[playerIdx].lookYawOffset += (int16_t)(40 * g_dinputMouseState.lX);
						if (g_padlockMouseLookInvertPitch) {
							g_players[playerIdx].lookPitchOffset += (int16_t)(40 * g_dinputMouseState.lY);
						} else {
							g_players[playerIdx].lookPitchOffset -= (int16_t)(40 * g_dinputMouseState.lY);
						}
					}
#endif
				}
				if (g_dinputMouseState.rgbButtons[0]) {
					g_players[playerIdx].lookYawOffset = 0;
					g_players[playerIdx].lookPitchOffset = 0;
				}
				if (g_padlockMouseLookIgnoreNextDelta) {
					g_padlockMouseLookIgnoreNextDelta = 0;
				}
			}
		}
	}

	if (!g_players[playerIdx].viewState.externalCameraActive &&
		g_players[playerIdx].hyperspacePhase == PLAYER_HYPERSPACE_PHASE_NONE &&
		g_players[playerIdx].cockpitVisible &&
		((g_players[playerIdx].currentSeatIdx > 0 && g_players[playerIdx].cockpitToggleAvailable) ||
		 (!g_players[playerIdx].currentSeatIdx && g_players[playerIdx].cockpitLookAvailable))) {
		if (g_players[playerIdx].padlockActive) {
			uint16_t targetObjIdx = g_players[playerIdx].currentTargetObjectIdx;

			if (targetObjIdx == 0xffffu || g_players[playerIdx].viewState.cameraFocusObjIdx == 0xffff) {
				g_players[playerIdx].lookYawOffset = 0;
				g_players[playerIdx].lookPitchOffset = 0;
			} else {
				int dx = g_objectTable[targetObjIdx].world_x -
						 g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].world_x;
				int dy = g_objectTable[targetObjIdx].world_y -
						 g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].world_y;
				int dz = g_objectTable[targetObjIdx].world_z -
						 g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].world_z;
				int side;
				int fwd;
				int up;

				if (g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].mobj->orientMatrixDirty) {
					FVIEW_calcrotatemove(
						g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].pitch,
						g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].yaw,
						&g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx]);
					FVIEW_calcrotateorient(
						g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].roll,
						g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].angleD,
						&g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx]);
				}
				side = Math_Dot3Q15(
					g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].mobj->cachedSideX,
					g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].mobj->cachedSideY,
					g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].mobj->cachedSideZ, dx, dy,
					dz);
				fwd = Math_Dot3Q15(
					g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].mobj->cachedFwdX,
					g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].mobj->cachedFwdY,
					g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].mobj->cachedFwdZ, dx, dy,
					dz);
				up = Math_Dot3Q15(
					g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].mobj->cachedUpX,
					g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].mobj->cachedUpY,
					g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].mobj->cachedUpZ, dx, dy,
					dz);
				trig2_ctop(side, -fwd, up);
				g_players[playerIdx].lookYawOffset = (int16_t)(32760 - trig2_xyangle);
				g_players[playerIdx].lookPitchOffset = (int16_t)(16380 - targetPitch);
			}
		}
#ifdef XWA_MODERN
		/* With a headset, the player's head turns the view, so the cockpit
		 * look stays straight ahead. */
		if (XwaPort_CockpitLookSuppressed()) {
			g_players[playerIdx].lookYawOffset = 0;
			g_players[playerIdx].lookPitchOffset = 0;
		}
#endif
	}

	if (g_flightRegionSessionGateMode > 1u && g_dormantFlightRegionSessionEarlyReturnFlag) {
		return;
	}

	if (g_players[playerIdx].regionSessionId) {
		if (!g_flightSimSideEffectsSuppressed && g_players[playerIdx].objectIndex != 0xffff &&
			!g_players[playerIdx].hasCheckpointFlag &&
			g_objectTable[g_players[playerIdx].objectIndex].objectType == OBJ_None) {
			int partner;
			int connectedCount;
			unsigned int i;

			Mission_ProcessFlightGroupWaveCompletion(g_players[playerIdx].boundFlightGroupIdx);
			if (g_missionHeader.body.missionType != XWA_MISSION_TYPE_SKIRMISH ||
				Player_BindToAvailableCraft(playerIdx, 0xffffu, 0, 0)) {
				Player_EndFlightParticipation((int)playerIdx);
				if (playerIdx != (unsigned int)g_localPlayer) {
					msg_addMessagePtr(0, NetSession_GetPlayerName((int)playerIdx));
					msg_emitInFlightMessage(MSG_PLAYER_NO_MORE, g_localPlayer);
					connectedCount = 0;
					for (i = 0; i < XWA_PLAYER_COUNT; ++i) {
						if (g_players[i].connectedFlag == 1) {
							++connectedCount;
						}
					}
					if (g_players[g_localPlayer].connectedFlag == 1) {
						if (connectedCount == 1) {
							msg_emitInFlightMessage(MSG_1_PLAYER, g_localPlayer);
						} else {
							g_msgArgTable[0] = (uint16_t)connectedCount;
							msg_emitInFlightMessage(MSG_MORE_PLAYERS, g_localPlayer);
						}
					}
				}
				for (partner = 0; partner < XWA_PLAYER_COUNT; ++partner) {
					if (partner != (int)playerIdx && g_players[partner].connectedFlag &&
						g_players[partner].hasCheckpointFlag &&
						g_players[partner].boundFlightGroupIdx == g_players[playerIdx].boundFlightGroupIdx) {
						goto ended_partner_found;
					}
				}
				partner = -1;
			ended_partner_found:
				if (partner != -1) {
					Player_EndFlightParticipation(partner);
					if (partner != g_localPlayer) {
						msg_addMessagePtr(0, NetSession_GetPlayerName(partner));
						msg_emitInFlightMessage(MSG_PLAYER_NO_MORE, g_localPlayer);
						connectedCount = 0;
						for (i = 0; i < XWA_PLAYER_COUNT; ++i) {
							if (g_players[i].connectedFlag == 1) {
								++connectedCount;
							}
						}
						if (g_players[g_localPlayer].connectedFlag == 1) {
							if (connectedCount == 1) {
								msg_emitInFlightMessage(MSG_1_PLAYER, g_localPlayer);
							} else {
								g_msgArgTable[0] = (uint16_t)connectedCount;
								msg_emitInFlightMessage(MSG_MORE_PLAYERS, g_localPlayer);
							}
						}
					}
				}
			} else {
				if (playerIdx == (unsigned int)g_localPlayer) {
					msg_emitLocalPlayerCraftMessage(MSG_PREVIOUS_DESTROYED);
				}
				for (partner = 0; partner < XWA_PLAYER_COUNT; ++partner) {
					if (partner != (int)playerIdx && g_players[partner].connectedFlag &&
						g_players[partner].hasCheckpointFlag &&
						g_players[partner].boundFlightGroupIdx == g_players[playerIdx].boundFlightGroupIdx) {
						goto rebound_partner_found;
					}
				}
				partner = -1;
			rebound_partner_found:
				if (partner != -1 && partner == g_localPlayer) {
					msg_emitLocalPlayerCraftMessage(MSG_PREVIOUS_DESTROYED);
				}
			}
		}
		goto finish;
	}

	if (!g_players[playerIdx].hyperspacePhase) {
		if ((g_flightKeyMods & 0x0d) == 1 && !g_players[playerIdx].viewState.playerInputBlocked &&
			!g_players[playerIdx].mapCameraState) {
			laser_fireplayerweapon((int)playerIdx);
		}
		{
			uint16_t keyMods = g_flightKeyMods;
			uint16_t targetKeyMods = (uint16_t)(keyMods & 0x0e);
			uint16_t savedTargetKeyMods = (uint16_t)(g_players[playerIdx].savedKeyMods & 0x0e);

			if (targetKeyMods == 2) {
				if (savedTargetKeyMods == targetKeyMods) {
					g_players[playerIdx].keyModsHoldTimer =
						(uint16_t)(g_players[playerIdx].keyModsHoldTimer + (uint16_t)g_elapsedTicks);
				} else {
					g_players[playerIdx].keyModsHoldTimer = (uint16_t)g_elapsedTicks;
				}
				g_players[playerIdx].savedKeyMods = keyMods;
				if (g_players[playerIdx].keyModsHoldTimer < 59u) {
					keyMods &= 0xfffdu;
					g_flightKeyMods = keyMods;
				}
			} else {
				if (savedTargetKeyMods == 2 && g_players[playerIdx].keyModsHoldTimer < 59u) {
					uint16_t target;

					if (g_players[playerIdx].mapCameraState) {
						target = (uint16_t)FlightMap_PickObjectNearestScreenCenter((int)playerIdx);
						if (target != 0xffffu) {
							Player_SetTarget(target, (int)playerIdx);
						}
					} else if (!g_players[playerIdx].viewState.playerInputBlocked) {
						target = (uint16_t)Player_PickTargetInSight((int)playerIdx);
						if (target != 0xffffu) {
							Player_SetTarget(target, (int)playerIdx);
						}
					}
				}
				g_players[playerIdx].savedKeyMods = g_flightKeyMods;
				g_players[playerIdx].keyModsHoldTimer = 0;
			}
		}
	}

	if (!g_players[playerIdx].msgTypeId) {
#ifdef XWA_MODERN
		/* The record's throttle position applies after the actions, so it wins
		   over a throttle key in the same record. A map, hyperspace or craft
		   change during the actions drops it. */
		const int throttleEligible = XwaFlightControls_ThrottleEligible(playerIdx);
		const int throttleObject = g_players[playerIdx].objectIndex;
		const unsigned int throttleSignature = g_players[playerIdx].boundObjectSignature;
#endif
		Flight_ProcessPlayerActions(playerIdx);
#ifdef XWA_MODERN
		if (throttleEligible && XwaFlightControls_ThrottleEligible(playerIdx) &&
			g_players[playerIdx].objectIndex == throttleObject &&
			g_players[playerIdx].boundObjectSignature == throttleSignature) {
			XwaFlightControls_ApplyThrottle(playerIdx, &g_replayInputs[playerIdx]);
		}
#endif
	} else {
		unsigned int dst;
		int emit;

		switch (g_currentActionKey) {
			case KEY_ESCAPE:
				g_players[playerIdx].msgTypeId = 0;
				msg_emitInFlightMessage(MSG_MESSAGE_ABORTED, (int)playerIdx);
				break;
			case KEY_TAB:
				++g_players[playerIdx].msgTypeId;
				if (g_players[playerIdx].msgTypeId > 3u) {
					g_players[playerIdx].msgTypeId = 1;
				}
				msg_addMessagePtr(0, g_players[playerIdx].msgText);
				msg_emitInFlightMessage(g_players[playerIdx].msgTypeId + MSG_PLAYER_MESSAGE, (int)playerIdx);
				break;
			case KEY_BACKSPACE:
				if (g_players[playerIdx].msgLength) {
					--g_players[playerIdx].msgLength;
					g_players[playerIdx].msgText[g_players[playerIdx].msgLength] = '_';
					g_players[playerIdx].msgText[g_players[playerIdx].msgLength + 1] = '\0';
				}
				msg_addMessagePtr(0, g_players[playerIdx].msgText);
				msg_emitInFlightMessage(g_players[playerIdx].msgTypeId + MSG_PLAYER_MESSAGE, (int)playerIdx);
				break;
			case KEY_ENTER:
				g_players[playerIdx].msgText[g_players[playerIdx].msgLength] = '\0';
				msg_addMessagePtr(0, NetSession_GetPlayerName((int)playerIdx));
				msg_addMessagePtr(1, g_players[playerIdx].msgText);
				for (dst = 0; dst < XWA_PLAYER_COUNT; ++dst) {
					if (g_players[dst].connectedFlag) {
						emit = 0;
						g_msgSenderIff = 3;
						if (g_players[playerIdx].msgTypeId == 1) {
							if (g_players[playerIdx].playerIff == g_players[dst].playerIff) {
								emit = 1;
							}
						} else if (g_players[playerIdx].msgTypeId == 2) {
							if (g_players[playerIdx].playerIff != g_players[dst].playerIff &&
								!g_missionTeams[(uint16_t)g_players[dst].playerIff]
									 .allies[(uint16_t)g_players[playerIdx].playerIff]) {
								emit = 1;
							}
						} else {
							emit = 1;
						}
						if (emit) {
							msg_emitInFlightMessage(MSG_PLAYER_MESSAGE, (int)dst);
						}
					}
				}
				g_players[playerIdx].msgTypeId = 0;
				msg_emitInFlightMessage(MSG_MESSAGE_SENT, (int)playerIdx);
				break;
			case KEY_ALT_1:
			case KEY_ALT_2:
			case KEY_ALT_3:
			case KEY_ALT_4:
				g_players[playerIdx].msgText[g_players[playerIdx].msgLength] = '\0';
				msg_addMessagePtr(0, NetSession_GetPlayerName((int)playerIdx));
				msg_addMessagePtr(1, &g_playerTauntText[playerIdx][(g_currentActionKey - KEY_ALT_1) * 70]);
				for (dst = 0; dst < XWA_PLAYER_COUNT; ++dst) {
					if (g_players[dst].connectedFlag) {
						emit = 0;
						g_msgSenderIff = 3;
						if (g_players[playerIdx].msgTypeId == 1) {
							if (g_players[playerIdx].playerIff == g_players[dst].playerIff) {
								emit = 1;
							}
						} else if (g_players[playerIdx].msgTypeId == 2) {
							if (g_players[playerIdx].playerIff != g_players[dst].playerIff &&
								!g_missionTeams[(uint16_t)g_players[dst].playerIff]
									 .allies[(uint16_t)g_players[playerIdx].playerIff]) {
								emit = 1;
							}
						} else {
							emit = 1;
						}
						if (emit) {
							msg_emitInFlightMessage(MSG_PLAYER_MESSAGE, (int)dst);
						}
					}
				}
				g_players[playerIdx].msgTypeId = 0;
				msg_emitInFlightMessage(MSG_MESSAGE_SENT, (int)playerIdx);
				break;
			default:
				if (g_currentActionKey) {
					if (g_players[playerIdx].msgLength < 48u) {
						g_players[playerIdx].msgText[g_players[playerIdx].msgLength] =
							(char)g_currentActionKey;
						g_players[playerIdx].msgText[g_players[playerIdx].msgLength + 1] = '_';
						g_players[playerIdx].msgText[g_players[playerIdx].msgLength + 2] = '\0';
						++g_players[playerIdx].msgLength;
					}
				} else if (playerIdx != (unsigned int)g_localPlayer ||
						   (int16_t)g_playerFlightTransientTimers[playerIdx].flightGroupMessagePaneTimer >=
							   236) {
					break;
				}
				msg_addMessagePtr(0, g_players[playerIdx].msgText);
				msg_emitInFlightMessage(g_players[playerIdx].msgTypeId + MSG_PLAYER_MESSAGE, (int)playerIdx);
				break;
		}
	}
	if (!g_players[playerIdx].connectedFlag) {
		goto finish;
	}
	seatIdx = g_players[playerIdx].currentSeatIdx - 1;
	if (g_players[playerIdx].objectIndex != 0xffff &&
		g_objectTable[g_players[playerIdx].objectIndex].mobj->pCraft->craftState ==
			CRAFT_STATE_DEATH_STAR_GUIDED) {
		goto finish;
	}

	FlightInput_ApplyDeadzone();
	g_scaledInputPitch = (int16_t)((uint16_t)g_scaledInputPitch << 1);

	if (g_players[playerIdx].viewState.playerInputBlocked || g_players[playerIdx].mapCameraState) {
		do {
			int16_t yawDelta;
			int16_t pitchDelta;
			int16_t zoomMode;
			int16_t step;

			if (g_players[playerIdx].mapCameraState) {
				int16_t timer;

				timer = (int16_t)(g_players[playerIdx].mapCameraState & 0x7f);
				if (g_players[playerIdx].mapCameraState & 0x80) {
					if (timer < 127) {
						if (!g_flightSimSideEffectsSuppressed) {
							if (timer + g_elapsedTicks > 127) {
								timer = (int16_t)(127 - g_elapsedTicks);
							}
							timer += g_elapsedTicks;
							g_players[playerIdx].mapCameraState = (uint8_t)(timer | 0x80);
						}
					} else {
						if (g_players[playerIdx].viewState.cameraFocusObjIdx != 0xffff) {
							g_players[playerIdx].viewState.savedTargetX =
								g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].world_x;
							g_players[playerIdx].viewState.savedTargetY =
								g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].world_y;
							g_players[playerIdx].viewState.savedTargetZ =
								g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].world_z;
							g_players[playerIdx].viewState.savedTargetZ +=
								g_players[playerIdx].viewState.cameraDistance;
						}
						g_players[playerIdx].viewState.cameraFocusObjIdx = 0xffff;
					}
				} else if (timer > 1 && !g_flightSimSideEffectsSuppressed) {
					if (timer <= g_elapsedTicks) {
						timer = (int16_t)(g_elapsedTicks + 1);
					}
					timer -= g_elapsedTicks;
					g_players[playerIdx].mapCameraState = (uint8_t)timer;
				}
			}

			if (g_players[playerIdx].mapCameraState) {
#ifdef XWA_MODERN
				if (abs((int16_t)g_scaledInputYaw) < 128) {
					g_scaledInputYaw = 0;
				}
				if (abs((int16_t)g_scaledInputPitch) < 48) {
					g_scaledInputPitch = 0;
				}
#else
				int16_t yawMagnitude;
				int16_t pitchMagnitude;

				yawMagnitude = g_scaledInputYaw;
				pitchMagnitude = g_scaledInputPitch;
				if (yawMagnitude < 0) {
					yawMagnitude = (int16_t)-yawMagnitude;
				}
				if (pitchMagnitude < 0) {
					pitchMagnitude = (int16_t)-pitchMagnitude;
				}
				if (yawMagnitude < 128) {
					g_scaledInputYaw = 0;
				}
				if (pitchMagnitude < 48) {
					g_scaledInputPitch = 0;
				}
#endif
			}
			yawDelta = (int16_t)MATH2_ABoverC32(g_scaledInputYaw, (uint16_t)g_elapsedTicks, 236);
			pitchDelta = (int16_t)MATH2_ABoverC32(g_scaledInputPitch, (uint16_t)g_elapsedTicks, 236);

			if (g_players[playerIdx].mapCameraState & 0x80) {
				g_players[playerIdx].viewState.savedTargetX +=
					((g_players[playerIdx].viewState.savedTargetZ >> 14) + 1) * yawDelta;
				g_players[playerIdx].viewState.savedTargetY +=
					((g_players[playerIdx].viewState.savedTargetZ >> 14) + 1) * pitchDelta;
			} else if (g_players[playerIdx].viewState.cameraFocusObjIdx != 0xffff) {
				g_players[playerIdx].viewState.hudAimY += yawDelta;
				g_players[playerIdx].viewState.hudAimX += pitchDelta;
			} else if (pitchDelta || yawDelta) {
				FlightView_RotateViewByInput(pitchDelta, -yawDelta, (int)playerIdx);
			}

			zoomMode = (int16_t)(g_flightKeyMods & 0x0f);
			if (zoomMode != 1 && zoomMode != 2) {
				if (g_players[playerIdx].mapCameraState &&
					g_players[playerIdx].viewState.cameraDistanceStep > 0x100u) {
#ifdef XWA_MODERN
					g_players[playerIdx].viewState.cameraDistanceStep =
						(uint16_t)(g_players[playerIdx].viewState.cameraDistanceStep -
								   XwaHighRateMotion_ScaleMapCameraStep(
									   (g_players[playerIdx].viewState.cameraDistanceStep >> 3) + 32,
									   playerIdx, -1));
#else
					g_players[playerIdx].viewState.cameraDistanceStep =
						(uint16_t)(g_players[playerIdx].viewState.cameraDistanceStep -
								   (g_players[playerIdx].viewState.cameraDistanceStep >> 3) - 32);
#endif
				} else {
					g_players[playerIdx].viewState.cameraDistanceStep = 32;
#ifdef XWA_MODERN
					XwaHighRateMotion_ResetMapCameraStep(playerIdx);
#endif
				}
			} else {
				if (g_players[playerIdx].mapCameraState > 1u) {
#ifdef XWA_MODERN
					XwaHighRateMotion_ResetMapCameraStep(playerIdx);
#endif
					if ((g_players[playerIdx].viewState.savedTargetZ & ~1) > 57344) {
						g_players[playerIdx].viewState.cameraDistanceStep = 28672;
					} else {
						g_players[playerIdx].viewState.cameraDistanceStep =
							(uint16_t)(g_players[playerIdx].viewState.savedTargetZ >> 1);
					}
					if (g_players[playerIdx].viewState.cameraDistanceStep < 0x800u) {
						g_players[playerIdx].viewState.cameraDistanceStep = 0x800;
					}
				} else if (g_players[playerIdx].mapCameraState == 1) {
					if (g_players[playerIdx].viewState.cameraFocusObjIdx != 0xffff) {
#ifdef XWA_MODERN
						XwaHighRateMotion_ResetMapCameraStep(playerIdx);
#endif
						if ((g_players[playerIdx].viewState.cameraDistance & ~1) > 57344) {
							g_players[playerIdx].viewState.cameraDistanceStep = 28672;
						} else {
							g_players[playerIdx].viewState.cameraDistanceStep =
								(uint16_t)(g_players[playerIdx].viewState.cameraDistance >> 1);
						}
						if (g_players[playerIdx].viewState.cameraDistanceStep < 0x100u) {
							g_players[playerIdx].viewState.cameraDistanceStep = 0x100;
						}
					} else if (g_players[playerIdx].viewState.aimTargetIdx != 0xffff) {
						int dist = collide_roughdistance3d(
							g_objectTable[g_players[playerIdx].viewState.aimTargetIdx].world_x -
								g_players[playerIdx].viewState.savedTargetX,
							g_objectTable[g_players[playerIdx].viewState.aimTargetIdx].world_y -
								g_players[playerIdx].viewState.savedTargetY,
							g_objectTable[g_players[playerIdx].viewState.aimTargetIdx].world_z -
								g_players[playerIdx].viewState.savedTargetZ);

#ifdef XWA_MODERN
						XwaHighRateMotion_ResetMapCameraStep(playerIdx);
#endif
						if (dist > 28672) {
							g_players[playerIdx].viewState.cameraDistanceStep = 28672;
						} else {
							g_players[playerIdx].viewState.cameraDistanceStep = (uint16_t)dist;
						}
						if (g_players[playerIdx].viewState.cameraDistanceStep < 0x400u) {
							g_players[playerIdx].viewState.cameraDistanceStep = 0x400;
						}
					} else {
#ifdef XWA_MODERN
						g_players[playerIdx].viewState.cameraDistanceStep =
							(uint16_t)(g_players[playerIdx].viewState.cameraDistanceStep +
									   XwaHighRateMotion_ScaleMapCameraStep(
										   ((uint16_t)(g_players[playerIdx].viewState.cameraDistanceStep +
													   32) >>
											3) +
											   32,
										   playerIdx, 1));
#else
						g_players[playerIdx].viewState.cameraDistanceStep =
							(uint16_t)(((uint16_t)(g_players[playerIdx].viewState.cameraDistanceStep + 32) >>
										3) +
									   g_players[playerIdx].viewState.cameraDistanceStep + 32);
#endif
						if (g_players[playerIdx].viewState.cameraDistanceStep > 0x4000u) {
							g_players[playerIdx].viewState.cameraDistanceStep = 0x4000;
#ifdef XWA_MODERN
							XwaHighRateMotion_ResetMapCameraStep(playerIdx);
#endif
						}
					}
				} else {
#ifdef XWA_MODERN
					g_players[playerIdx].viewState.cameraDistanceStep =
						(uint16_t)(g_players[playerIdx].viewState.cameraDistanceStep +
								   XwaHighRateMotion_ScaleMapCameraStep(32, playerIdx, 1));
#else
					g_players[playerIdx].viewState.cameraDistanceStep =
						(uint16_t)(g_players[playerIdx].viewState.cameraDistanceStep + 32);
#endif
					if (g_players[playerIdx].viewState.cameraDistanceStep > 0x400u) {
						g_players[playerIdx].viewState.cameraDistanceStep = 0x400;
#ifdef XWA_MODERN
						XwaHighRateMotion_ResetMapCameraStep(playerIdx);
#endif
					}
				}

				if (zoomMode == 1) {
					if (!g_players[playerIdx].mapCameraState) {
						step = (int16_t)MATH2_ABoverC32(
							(int16_t)g_players[playerIdx].viewState.cameraDistanceStep,
							(uint16_t)g_elapsedTicks, 236);
						g_players[playerIdx].viewState.cameraDistance -= step;
						if (g_players[playerIdx].viewState.cameraDistance < 80) {
							g_players[playerIdx].viewState.cameraDistance = 80;
						}
					} else if (g_players[playerIdx].viewState.cameraFocusObjIdx != 0xffff) {
						int minDist;
						step = (int16_t)MATH2_ABoverC32(
							(int16_t)g_players[playerIdx].viewState.cameraDistanceStep,
							(uint16_t)g_elapsedTicks, 236);
						g_players[playerIdx].viewState.cameraDistance -= step;
						minDist =
							g_objectTypes[(uint16_t)
											  g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx]
												  .objectType]
								.maxBoundsExtent +
							512;
						if (g_players[playerIdx].viewState.cameraDistance < minDist) {
							g_players[playerIdx].viewState.cameraDistance = minDist;
						}
					} else {
						FVIEW_BuildCameraOrient(0, (int16_t)g_players[playerIdx].viewState.viewPitch,
												(int16_t)g_players[playerIdx].viewState.viewYaw, 0,
												g_players[playerIdx].viewState.aimTargetIdx == 0xffff
													? (int16_t)g_players[playerIdx].viewState.hudAimX
													: 0,
												g_players[playerIdx].viewState.aimTargetIdx == 0xffff
													? (int16_t)g_players[playerIdx].viewState.hudAimY
													: 0,
												NULL, (int)playerIdx);
						g_players[playerIdx].viewState.savedTargetX +=
							Math_MulQ15((int16_t)MATH2_ABoverC32(
											(int16_t)g_players[playerIdx].viewState.cameraDistanceStep,
											(uint16_t)g_elapsedTicks, 236),
										g_camMatR2_X);
						g_players[playerIdx].viewState.savedTargetY +=
							Math_MulQ15((int16_t)MATH2_ABoverC32(
											(int16_t)g_players[playerIdx].viewState.cameraDistanceStep,
											(uint16_t)g_elapsedTicks, 236),
										g_camMatR2_Y);
						g_players[playerIdx].viewState.savedTargetZ +=
							Math_MulQ15((int16_t)MATH2_ABoverC32(
											(int16_t)g_players[playerIdx].viewState.cameraDistanceStep,
											(uint16_t)g_elapsedTicks, 236),
										g_camMatR2_Z);
						if (g_players[playerIdx].viewState.aimTargetIdx != 0xffff) {
							int targetDistance = collide_roughdistance3d(
								g_objectTable[g_players[playerIdx].viewState.aimTargetIdx].world_x -
									g_players[playerIdx].viewState.savedTargetX,
								g_objectTable[g_players[playerIdx].viewState.aimTargetIdx].world_y -
									g_players[playerIdx].viewState.savedTargetY,
								g_objectTable[g_players[playerIdx].viewState.aimTargetIdx].world_z -
									g_players[playerIdx].viewState.savedTargetZ);
							if (targetDistance <
								g_objectTypes[(uint16_t)
												  g_objectTable[g_players[playerIdx].viewState.aimTargetIdx]
													  .objectType]
										.maxBoundsExtent +
									512) {
#ifdef XWA_MODERN
								int correction =
									targetDistance -
									g_objectTypes
										[(uint16_t)g_objectTable[g_players[playerIdx].viewState.aimTargetIdx]
											 .objectType]
											.maxBoundsExtent -
									512;
#else
								int correction =
									targetDistance -
									g_objectTypes[(uint16_t)g_objectTable[g_players[playerIdx]
																			  .viewState.cameraFocusObjIdx]
													  .objectType]
										.maxBoundsExtent -
									512;
#endif
								g_players[playerIdx].viewState.savedTargetX +=
									Math_MulQ15(correction, g_camMatR2_X);
								g_players[playerIdx].viewState.savedTargetY +=
									Math_MulQ15(correction, g_camMatR2_Y);
								g_players[playerIdx].viewState.savedTargetZ +=
									Math_MulQ15(correction, g_camMatR2_Z);
							}
						}
						if (g_players[playerIdx].mapCameraState > 1u &&
							g_players[playerIdx].viewState.savedTargetZ < 80) {
							g_players[playerIdx].viewState.savedTargetZ = 80;
						}
						if (g_players[playerIdx].viewState.savedTargetX < -0x1000000) {
							g_players[playerIdx].viewState.savedTargetX = -0x1000000;
						}
						if (g_players[playerIdx].viewState.savedTargetX > 0x1000000) {
							g_players[playerIdx].viewState.savedTargetX = 0x1000000;
						}
						if (g_players[playerIdx].viewState.savedTargetY < -0x1000000) {
							g_players[playerIdx].viewState.savedTargetY = -0x1000000;
						}
						if (g_players[playerIdx].viewState.savedTargetY > 0x1000000) {
							g_players[playerIdx].viewState.savedTargetY = 0x1000000;
						}
						if (g_players[playerIdx].viewState.savedTargetZ < -0x1000000) {
							g_players[playerIdx].viewState.savedTargetZ = -0x1000000;
						}
						if (g_players[playerIdx].viewState.savedTargetZ > 0x1000000) {
							g_players[playerIdx].viewState.savedTargetZ = 0x1000000;
						}
					}
				} else {
					if (!g_players[playerIdx].mapCameraState) {
						step = (int16_t)MATH2_ABoverC32(
							(int16_t)g_players[playerIdx].viewState.cameraDistanceStep,
							(uint16_t)g_elapsedTicks, 236);
						g_players[playerIdx].viewState.cameraDistance += step;
						if (g_players[playerIdx].viewState.cameraDistance > 0x2000) {
							g_players[playerIdx].viewState.cameraDistance = 0x2000;
						}
					} else if (g_players[playerIdx].viewState.cameraFocusObjIdx != 0xffff) {
						step = (int16_t)MATH2_ABoverC32(
							(int16_t)g_players[playerIdx].viewState.cameraDistanceStep,
							(uint16_t)g_elapsedTicks, 236);
						g_players[playerIdx].viewState.cameraDistance += step;
					} else {
						if (g_players[playerIdx].viewState.aimTargetIdx != 0xffff) {
							FVIEW_BuildCameraOrient(0, g_players[playerIdx].viewState.viewPitch,
													g_players[playerIdx].viewState.viewYaw, 0, 0, 0, NULL,
													(int)playerIdx);
						} else {
							FVIEW_BuildCameraOrient(0, g_players[playerIdx].viewState.viewPitch,
													g_players[playerIdx].viewState.viewYaw, 0,
													g_players[playerIdx].viewState.hudAimX,
													g_players[playerIdx].viewState.hudAimY, NULL,
													(int)playerIdx);
						}
						g_players[playerIdx].viewState.savedTargetX -=
							Math_MulQ15((int16_t)MATH2_ABoverC32(
											(int16_t)g_players[playerIdx].viewState.cameraDistanceStep,
											(uint16_t)g_elapsedTicks, 236),
										g_camMatR2_X);
						g_players[playerIdx].viewState.savedTargetY -=
							Math_MulQ15((int16_t)MATH2_ABoverC32(
											(int16_t)g_players[playerIdx].viewState.cameraDistanceStep,
											(uint16_t)g_elapsedTicks, 236),
										g_camMatR2_Y);
						g_players[playerIdx].viewState.savedTargetZ -=
							Math_MulQ15((int16_t)MATH2_ABoverC32(
											(int16_t)g_players[playerIdx].viewState.cameraDistanceStep,
											(uint16_t)g_elapsedTicks, 236),
										g_camMatR2_Z);
						if (g_players[playerIdx].viewState.savedTargetX < -0x1000000) {
							g_players[playerIdx].viewState.savedTargetX = -0x1000000;
						}
						if (g_players[playerIdx].viewState.savedTargetX > 0x1000000) {
							g_players[playerIdx].viewState.savedTargetX = 0x1000000;
						}
						if (g_players[playerIdx].viewState.savedTargetY < -0x1000000) {
							g_players[playerIdx].viewState.savedTargetY = -0x1000000;
						}
						if (g_players[playerIdx].viewState.savedTargetY > 0x1000000) {
							g_players[playerIdx].viewState.savedTargetY = 0x1000000;
						}
						if (g_players[playerIdx].viewState.savedTargetZ < -0x1000000) {
							g_players[playerIdx].viewState.savedTargetZ = -0x1000000;
						}
						if (g_players[playerIdx].viewState.savedTargetZ > 0x1000000) {
							g_players[playerIdx].viewState.savedTargetZ = 0x1000000;
						}
					}
				}
			}
		} while (0);
		goto finish;
	}

	if (g_players[playerIdx].hyperspacePhase == PLAYER_HYPERSPACE_PHASE_NONE) {
		CraftData* craft;
		uint16_t throttleScale;
		uint16_t swappedControls;
		int16_t powerMargin;
		uint16_t powerScale;
		uint16_t rollRate;
		uint16_t pitchRate;
		int16_t yawTarget;
		int16_t rollTarget;
		int16_t pitchTargetLocal;
		uint16_t rollWhole;
		uint16_t rollFrac;
		uint16_t pitchWhole;
		uint16_t pitchFrac;

		craft = g_objectTable[g_players[playerIdx].objectIndex].mobj->pCraft;

		if (seatIdx == -1) {
			throttleScale = craft->throttleSpeed;
			if ((craft->workingSubsystems & 0x40) == 0) {
				throttleScale = 0;
			}
#ifdef XWA_MODERN
			if (XwaMissionSettings_NoThrottleTurnRate()) {
				throttleScale = 0xffffu;
			} else if (throttleScale < 0x5555u) {
#else
			if (throttleScale < 0x5555u) {
#endif
				throttleScale = (uint16_t)(2 * throttleScale + 0x5555u);
			} else {
				throttleScale = (uint16_t)(0xffff - (throttleScale - 0x5555) / 2);
			}
			if (g_players[playerIdx].yawRollSwap) {
				int16_t tmp = g_scaledInputRoll;
				g_scaledInputRoll = g_scaledInputYaw;
				g_scaledInputYaw = tmp;
			}
		} else {
			throttleScale = 0xffffu;
		}

		swappedControls = 0;
		if ((g_flightKeyMods & 0x0e) == 2) {
			swappedControls = 1;
		}
		if (swappedControls) {
			int16_t tmp = g_scaledInputRoll;
			g_scaledInputRoll = g_scaledInputYaw;
			g_scaledInputYaw = tmp;
		}

		powerMargin = craft->laserRedirect;
		if (craft->systemFlags & 1) {
			powerMargin += craft->shieldRedirect;
		} else {
			powerMargin += craft->laserRedirect;
		}
		powerMargin = 4 - powerMargin;
#ifdef XWA_MODERN
		if (XwaMissionSettings_NoEnergyTurnRate()) {
			powerMargin = 0;
		}
#endif
		if (powerMargin < 0) {
			powerScale = powerMargin * 62464;
		} else {
			powerScale = powerMargin * 3072;
		}
		rollRate = (uint16_t)MATH2_fraction((uint16_t)craft->aiFlight.rollRate, throttleScale);
		if (seatIdx == -1) {
			rollRate = (uint16_t)MATH2_fraction(rollRate, (uint16_t)craft->aiFlight.motionScale);
		}
		if (powerMargin > 0) {
			rollRate = (uint16_t)(rollRate + MATH2_fraction(rollRate, (uint16_t)powerScale));
		} else {
			rollRate = (uint16_t)(rollRate - MATH2_fraction(rollRate, (uint16_t)powerScale));
		}
		rollWhole = rollRate / 14336;
		rollFrac = (uint16_t)MATH2_divide((uint16_t)(rollRate % 14336), 0x3800u);
		yawTarget = g_scaledInputYaw;
		if ((uint16_t)g_scaledInputYaw >= 0x8000u) {
			yawTarget = -yawTarget;
		}
		yawTarget = yawTarget * rollWhole + (int)MATH2_fraction((uint16_t)yawTarget, rollFrac);
		if ((uint16_t)g_scaledInputYaw >= 0x8000u) {
			yawTarget = -yawTarget;
		}
		rollTarget = g_scaledInputRoll;
		if ((uint16_t)g_scaledInputRoll >= 0x8000u) {
			rollTarget = -rollTarget;
		}
		rollTarget = rollTarget * rollWhole + (int)MATH2_fraction((uint16_t)rollTarget, rollFrac);
		if ((uint16_t)g_scaledInputRoll >= 0x8000u) {
			rollTarget = -rollTarget;
		}

		pitchRate = (uint16_t)MATH2_fraction((uint16_t)craft->aiFlight.pitchRate, throttleScale);
		if (seatIdx == -1) {
			pitchRate = (uint16_t)MATH2_fraction(pitchRate, (uint16_t)craft->aiFlight.motionScale);
		}
		if (powerMargin > 0) {
			pitchRate = (uint16_t)(pitchRate + MATH2_fraction(pitchRate, (uint16_t)powerScale));
		} else {
			pitchRate = (uint16_t)(pitchRate - MATH2_fraction(pitchRate, (uint16_t)powerScale));
		}
		pitchWhole = pitchRate / 5120;
		pitchFrac = (uint16_t)MATH2_divide((uint16_t)(pitchRate % 5120), 0x1400u);
		pitchTargetLocal = g_scaledInputPitch;
		if ((uint16_t)g_scaledInputPitch >= 0x8000u) {
			pitchTargetLocal = -pitchTargetLocal;
		}
		pitchTargetLocal =
			pitchTargetLocal * pitchWhole + (int)MATH2_fraction((uint16_t)pitchTargetLocal, pitchFrac);
		if ((uint16_t)g_scaledInputPitch >= 0x8000u) {
			pitchTargetLocal = -pitchTargetLocal;
		}

		g_forceFeedbackLocalSpeedSnapshot.rollTarget = (uint16_t)rollTarget;
		if (seatIdx == -1 && ((craft->workingSubsystems & 0x20) == 0 ||
							  (craft->beamEffectAccum[1] && !craft->chaffActiveTimer))) {
			yawTarget = 0;
			pitchTargetLocal = 0;
			rollTarget = 0;
		}

		if (g_players[playerIdx].gap71_field16 == (int16_t)swappedControls) {
			int16_t delta;
			int16_t step;
#ifdef XWA_MODERN
			const uint16_t stepScale = g_simStepScale;

			if (seatIdx >= 0 && !swappedControls && !g_players[playerIdx].viewState.externalCameraActive &&
				XwaModernFlightTiming_IsHighRate()) {
				/* The turret input is cleared after each aiming step, so smooth it with the original
				   step of eight ticks. */
				g_simStepScale = 236 / 8;
			}
#endif

			delta = (int16_t)(yawTarget - g_players[playerIdx].smoothedInputYaw);
			if (delta != 0) {
				step = delta;
				if (delta < 0) {
					step = (int16_t)-step;
				}
				if (step < 8) {
					g_players[playerIdx].smoothedInputYaw += delta;
				} else {
					if (g_simStepScale > 4u) {
						step = (int16_t)(step / g_simStepScale);
						if (step == 0) {
							step = 1;
						}
						step = (int16_t)(step * 4);
					}
					if (delta < 0) {
						g_players[playerIdx].smoothedInputYaw -= step;
					} else {
						g_players[playerIdx].smoothedInputYaw += step;
					}
				}
			}
			delta = (int16_t)(pitchTargetLocal - g_players[playerIdx].smoothedInputPitch);
			if (delta != 0) {
				step = delta;
				if (delta < 0) {
					step = (int16_t)-step;
				}
				if (step < 8) {
					g_players[playerIdx].smoothedInputPitch += delta;
				} else {
					if (g_simStepScale > 4u) {
						step = (int16_t)(step / g_simStepScale);
						if (step == 0) {
							step = 1;
						}
						step = (int16_t)(step * 4);
					}
					if (delta < 0) {
						g_players[playerIdx].smoothedInputPitch -= step;
					} else {
						g_players[playerIdx].smoothedInputPitch += step;
					}
				}
			}
			delta = (int16_t)(rollTarget - g_players[playerIdx].smoothedInputRoll);
			if (delta != 0) {
				step = delta;
				if (delta < 0) {
					step = (int16_t)-step;
				}
				if (step < 8) {
					g_players[playerIdx].smoothedInputRoll += delta;
				} else {
					if (g_simStepScale > 4u) {
						step = (int16_t)(step / g_simStepScale);
						if (step == 0) {
							step = 1;
						}
						step = (int16_t)(step * 4);
					}
					if (delta < 0) {
						g_players[playerIdx].smoothedInputRoll -= step;
					} else {
						g_players[playerIdx].smoothedInputRoll += step;
					}
				}
			}
#ifdef XWA_MODERN
			g_simStepScale = stepScale;
#endif
		} else {
			g_players[playerIdx].smoothedInputYaw = 0;
			g_players[playerIdx].smoothedInputRoll = 0;
		}
		g_players[playerIdx].gap71_field16 = (int16_t)swappedControls;

		yawTarget = MATH2_ABoverC32(g_players[playerIdx].smoothedInputYaw, (uint16_t)g_elapsedTicks, 236);
		pitchTargetLocal =
			MATH2_ABoverC32(g_players[playerIdx].smoothedInputPitch, (uint16_t)g_elapsedTicks, 236);
		rollTarget = MATH2_ABoverC32(g_players[playerIdx].smoothedInputRoll, (uint16_t)g_elapsedTicks, 236);
		if (((craft->workingSubsystems & 0x20) == 0 || g_players[playerIdx].inputDisabledFlag ||
			 (craft->beamEffectAccum[1] && !craft->chaffActiveTimer)) &&
			(seatIdx == -1 || swappedControls)) {
			yawTarget = 0;
			pitchTargetLocal = 0;
			rollTarget = 0;
		}
		if (g_players[playerIdx].inputDisabledFlag) {
			swappedControls = 0;
			rollTarget = 0;
		}

		if ((swappedControls || seatIdx == -1) && !g_players[playerIdx].aiControlledFlag) {
			if (pitchTargetLocal || yawTarget) {
				USER_calcdeltapitch(pitchTargetLocal, -yawTarget, (uint16_t)g_players[playerIdx].objectIndex);
				g_objectTable[g_players[playerIdx].objectIndex].mobj->orientMatrixDirty = 1;
				g_objectTable[g_players[playerIdx].objectIndex].mobj->moveVectorDirty = 1;
			}
			if (rollTarget) {
				g_objectTable[g_players[playerIdx].objectIndex].roll =
					(Q16Angle)(g_objectTable[g_players[playerIdx].objectIndex].roll -
							   2 * (int16_t)rollTarget);
				g_objectTable[g_players[playerIdx].objectIndex].mobj->orientMatrixDirty = 1;
				g_objectTable[g_players[playerIdx].objectIndex].mobj->moveVectorDirty = 1;
			}
			if (g_objectTable[g_players[playerIdx].objectIndex].genusId == GENUS_Fighter && yawTarget) {
				g_objectTable[g_players[playerIdx].objectIndex].roll =
					(Q16Angle)(g_objectTable[g_players[playerIdx].objectIndex].roll - (uint16_t)yawTarget);
			}
		}

		if (seatIdx >= 0 && !swappedControls && !g_players[playerIdx].viewState.externalCameraActive) {
			ModelDefIndex modelIndex = (ModelDefIndex)GetModelDefIndexFromType(
				(ObjectTypeId)g_objectTable[g_players[playerIdx].objectIndex].objectType);
			if (g_objectTable[g_players[playerIdx].objectIndex].objectType != OBJ_None &&
				modelIndex != (ModelDefIndex)0xffffu) {
				int16_t limitA;
				int16_t limitB;
#ifdef XWA_MODERN
				XwaHighRateMotion_UpdateTurretAim(playerIdx, seatIdx, craft);
#else
				{
					double accum = g_players[playerIdx].smoothedInputPitch * 0.1f -
								   craft->turretAim.aimAccumA[seatIdx] * 0.25f;
					accum += craft->turretAim.aimAccumA[seatIdx];
					craft->turretAim.aimAccumA[seatIdx] = (float)accum;
					craft->turretAim.aimAngleA[seatIdx] =
						(Q16Angle)(craft->turretAim.aimAngleA[seatIdx] + (int)accum);
				}
				{
					double accum = g_players[playerIdx].smoothedInputYaw * 0.1f -
								   craft->turretAim.aimAccumB[seatIdx] * 0.25f;
					accum += craft->turretAim.aimAccumB[seatIdx];
					craft->turretAim.aimAccumB[seatIdx] = (float)accum;
					craft->turretAim.aimAngleB[seatIdx] =
						(Q16Angle)(craft->turretAim.aimAngleB[seatIdx] + (int)accum);
				}
#endif
#ifdef XWA_MODERN
				limitA = (int16_t)XwaGunnerSeats_Value(
					g_objectTable[g_players[playerIdx].objectIndex].objectType, seatIdx,
					XWA_GUNNER_SEAT_AIM_LIMIT_A, g_modelDefs[(uint16_t)modelIndex].turretAimLimitA[seatIdx]);
				limitB = (int16_t)XwaGunnerSeats_Value(
					g_objectTable[g_players[playerIdx].objectIndex].objectType, seatIdx,
					XWA_GUNNER_SEAT_AIM_LIMIT_B, g_modelDefs[(uint16_t)modelIndex].turretAimLimitB[seatIdx]);
				XwaHighRateMotion_LimitTurretAim(playerIdx, seatIdx, craft, limitA, limitB);
#else
				limitA = g_modelDefs[(uint16_t)modelIndex].turretAimLimitA[seatIdx];
				limitB = g_modelDefs[(uint16_t)modelIndex].turretAimLimitB[seatIdx];
#endif
				if ((int16_t)craft->turretAim.aimAngleA[seatIdx] > limitA) {
					craft->turretAim.aimAngleA[seatIdx] = (uint16_t)limitA;
				}
				if ((int16_t)craft->turretAim.aimAngleA[seatIdx] < -limitA) {
					craft->turretAim.aimAngleA[seatIdx] = (uint16_t)-limitA;
				}
				if ((int16_t)craft->turretAim.aimAngleB[seatIdx] > limitB) {
					craft->turretAim.aimAngleB[seatIdx] = (uint16_t)limitB;
				}
				if ((int16_t)craft->turretAim.aimAngleB[seatIdx] < -limitB) {
					craft->turretAim.aimAngleB[seatIdx] = (uint16_t)-limitB;
				}
				g_players[playerIdx].smoothedInputYaw = 0;
				g_players[playerIdx].smoothedInputPitch = 0;
				g_players[playerIdx].smoothedInputRoll = 0;
			}
		}
	}

finish:
	if (g_players[playerIdx].inputDisabledFlag) {
		if (g_players[playerIdx].inputDisabledFlag == 4) {
			if (paiman_UpdatePlayerDeliveryAutopilot(playerIdx)) {
				g_players[playerIdx].inputDisabledFlag = 0;
			}
		} else if (g_players[playerIdx].inputDisabledFlag == 5) {
			if (paiman_UpdatePlayerTargetTrackingAutopilot(playerIdx)) {
				g_players[playerIdx].inputDisabledFlag = 0;
			}
		} else {
			if (paiman_UpdateBoardOrPickupAutopilot(playerIdx)) {
				g_players[playerIdx].inputDisabledFlag = 0;
			}
		}
	}

	if (g_players[playerIdx].objectIndex != 0xffff) {
		int objIdx = g_players[playerIdx].objectIndex;
		uint16_t carriedObjIdx = g_objectTable[objIdx].mobj->pCraft->carriedObjectIndex;

		if (carriedObjIdx != 0xffffu && g_objectTable[carriedObjIdx].mobj != NULL) {
			g_objectTable[carriedObjIdx].pitch = g_objectTable[objIdx].pitch;
			g_objectTable[carriedObjIdx].yaw = g_objectTable[objIdx].yaw;
			g_objectTable[carriedObjIdx].roll = g_objectTable[objIdx].roll;
			g_objectTable[carriedObjIdx].angleD = g_objectTable[objIdx].angleD;
			g_objectTable[carriedObjIdx].mobj->moveVectorDirty = 1;
			g_objectTable[carriedObjIdx].mobj->orientMatrixDirty = 1;
		}
	}
}

// FUNCTION: XWA 0x4FBA80
void Flight_ProcessPlayerActions(unsigned int playerIdx) {
	int objIdx;
	CraftData* craft = NULL;
	int tauntIndex = 0;

	objIdx = g_players[playerIdx].objectIndex;
	if (objIdx != 0xffff) {
		craft = g_objectTable[objIdx].mobj->pCraft;
	}

	if (g_players[playerIdx].hyperspacePhase) {
		FlightObject_UpdatePlayerHyperspaceTransition(playerIdx);
		return;
	}

	if (!g_players[playerIdx].mapCameraState) {
		switch (g_currentActionKey) {
			case KEY_BACKSPACE:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					craft->throttleSpeed = 0xffffu;
					fsfx_PlaySound(68, 0xffffu, playerIdx);
					msg_emitInFlightMessage(MSG_ENGINE_FULL, (int)playerIdx);
				}
				break;
			case KEY_ENTER:
				if (!g_players[playerIdx].hasCheckpointFlag &&
					g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
					MobileObject* targetMobj =
						g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].mobj;

					if (targetMobj == NULL) {
						craft->throttleSpeed = 0;
					} else if (targetMobj->pCraft != NULL) {
						uint16_t targetSpeed = targetMobj->speed;
						uint16_t powerMargin =
							(uint16_t)(6 - craft->shieldRedirect - craft->laserRedirect - craft->beamLevel);
						uint16_t maxSpeed;

						if (powerMargin >= 0x8000u) {
							maxSpeed = (uint16_t)(craft->aiFlight.maxSpeedCache -
												  MATH2_fraction((uint16_t)(-8192 * powerMargin),
																 craft->aiFlight.maxSpeedCache));
						} else {
							maxSpeed = (uint16_t)(craft->aiFlight.maxSpeedCache +
												  MATH2_fraction((uint16_t)(powerMargin << 13),
																 craft->aiFlight.maxSpeedCache));
						}
						if (targetSpeed >= maxSpeed) {
							craft->throttleSpeed = 0xffffu;
							msg_emitInFlightMessage(MSG_TRY_MATCHING, (int)playerIdx);
						} else {
							craft->throttleSpeed = (uint16_t)MATH2_divide(targetSpeed, maxSpeed);
							msg_emitInFlightMessage(MSG_MATCHING_SPEEDS, (int)playerIdx);
						}
					} else {
						craft->throttleSpeed = 0xffffu;
					}
					fsfx_PlaySound(68, 0xffffu, playerIdx);
				}
				break;
			case KEY_QUOTES:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					if (craft->systemFlags & 1) {
						if (craft->workingSubsystems & 1) {
							int maxShield =
								Craft_GetObjectMaxShield((unsigned short)g_players[playerIdx].objectIndex);
							int shieldDeficit = 2 * maxShield - craft->shieldFront - craft->shieldRear;

							if (shieldDeficit < 0) {
								shieldDeficit = 0;
							}
							if (shieldDeficit != 0) {
								int shieldStep;
								uint16_t laserCharge;
								unsigned int slot;

#ifdef XWA_MODERN
								shieldStep = XwaWeaponRates_EnergyTransfer(
									(unsigned int)g_players[playerIdx].objectIndex,
									GetModelDefIndexFromType(
										g_objectTable[g_players[playerIdx].objectIndex].objectType) ==
											GetModelDefIndexFromType(OBJ_MissileBoat)
										? 32
										: 4);
#else
								shieldStep =
									GetModelDefIndexFromType(
										g_objectTable[g_players[playerIdx].objectIndex].objectType) ==
											GetModelDefIndexFromType(OBJ_MissileBoat)
										? 32
										: 4;
#endif
								laserCharge = 0;
								for (slot = 0; slot < craft->laserSlotCount; ++slot) {
									if (craft->warheadData[slot].laserCharge > 0 &&
										craft->warheadData[slot].weaponType < 4) {
										laserCharge += craft->warheadData[slot].laserCharge;
									}
								}

								if (laserCharge != 0) {
									slot = 0;
									do {
										if (craft->warheadData[slot].laserCharge > 0 &&
											craft->warheadData[slot].weaponType < 4) {
											--craft->warheadData[slot].laserCharge;
											--laserCharge;
											if (craft->shieldFront < maxShield) {
												if (craft->shieldRear < maxShield) {
													craft->shieldFront += shieldStep / 2;
												} else {
													craft->shieldFront += shieldStep;
												}
											}
											if (craft->shieldRear < maxShield) {
												if (craft->shieldFront < maxShield) {
													craft->shieldRear += shieldStep / 2;
												} else {
													craft->shieldRear += shieldStep;
												}
											}
											if (craft->shieldFront >= maxShield &&
												craft->shieldRear >= maxShield) {
												break;
											}
										}
										++slot;
										if (slot >= craft->laserSlotCount) {
											slot = 0;
										}
									} while (laserCharge != 0);
									fsfx_PlaySound(67, 0xffffu, playerIdx);
									msg_emitInFlightMessage(MSG_TRANSFERRING_ALL, (int)playerIdx);
								} else {
									fsfx_PlaySound(68, 0xffffu, playerIdx);
								}

								if (craft->shieldDistribMode == 0) {
									craft->shieldFront += shieldStep;
								} else if (craft->shieldDistribMode == 2) {
									craft->shieldRear += shieldStep;
								} else {
									craft->shieldFront += shieldStep / 2;
									craft->shieldRear += shieldStep / 2;
								}
							} else {
								fsfx_PlaySound(68, 0xffffu, playerIdx);
							}
						} else {
							g_msgArgTable[0] = MSG_SHIELDS;
							g_msgArgTable[1] = MSG_DAMAGED;
							msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
						}
					} else {
						msg_emitInFlightMessage(MSG_NOT_EQUIPPED_SHIELDS, (int)playerIdx);
					}
				}
				break;
			case KEY_PERIOD:
				if (!g_flightSimSideEffectsSuppressed) {
					if (!g_players[playerIdx].viewState.externalCameraActive &&
						(g_players[playerIdx].cockpitLookAvailable ||
						 g_players[playerIdx].cockpitToggleAvailable)) {
						if (g_players[playerIdx].padlockActive) {
							g_players[playerIdx].padlockActive = 0;
						}
						g_players[playerIdx].cockpitVisible = g_players[playerIdx].cockpitVisible == 0;
					}
					g_players[playerIdx].viewState.hudAimY = 0;
					g_players[playerIdx].viewState.hudAimX = 0;
					g_players[playerIdx].lookYawOffset = 0;
					g_players[playerIdx].lookPitchOffset = 0;
				}
				break;
			case KEY_J:
#ifdef XWA_MODERN
				if (!g_flightSimSideEffectsSuppressed &&
					(g_missionHeader.body.missionType == XWA_MISSION_TYPE_QUICK_START ||
					 g_missionHeader.body.missionType == XWA_MISSION_TYPE_SKIRMISH ||
					 XwaMissionSettings_CraftJumpingAnyMission())) {
#else
				if (!g_flightSimSideEffectsSuppressed &&
					(g_missionHeader.body.missionType == XWA_MISSION_TYPE_QUICK_START ||
					 g_missionHeader.body.missionType == XWA_MISSION_TYPE_SKIRMISH)) {
#endif
					if (g_flightCraftJumpingEnabled) {
						uint16_t oldObjIdx = (uint16_t)g_players[playerIdx].objectIndex;

						if (Player_UnbindFromCurrentCraft((int)playerIdx, 1, 1)) {
							Player_BindToAvailableCraft(playerIdx, oldObjIdx, 0, 0);
							if (playerIdx == (unsigned int)g_localPlayer) {
								msg_emitLocalPlayerCraftMessage(MSG_JUMP_TO_NEW_CRAFT);
							}
						} else {
							msg_emitInFlightMessage(MSG_NO_WINGMEN, (int)playerIdx);
						}
					} else {
						msg_emitInFlightMessage(MSG_NO_JUMPING, (int)playerIdx);
					}
				}
				break;
			case KEY_PAD_0:
				if (!g_flightSimSideEffectsSuppressed &&
					(g_players[playerIdx].viewState.hudStateLive < 0x10u ||
					 g_players[playerIdx].viewState.externalCameraActive)) {
					g_players[playerIdx].viewState.hudAimXSnapState ^= 8u;
					g_players[playerIdx].viewState.hudAimX =
						(uint16_t)(g_players[playerIdx].viewState.hudAimXSnapState << 10);
					if (!g_players[playerIdx].viewState.externalCameraActive &&
						g_players[playerIdx].viewState.cameraFocusObjIdx ==
							g_players[playerIdx].objectIndex) {
						Hud_SetHudViewState(g_players[playerIdx].viewState.hudStateLive ^ 8, (int)playerIdx);
					}
				}
				break;
			case KEY_MFD_OVERLAY:
				if (!g_players[playerIdx].viewState.externalCameraActive) {
					Hud_ToggleMfdOverlay((int)playerIdx);
				}
				break;
			case KEY_Z:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					uint8_t convergeMode = g_modelDefs[craft->modelDefIndex].laserConvergeMode;
#ifdef XWA_MODERN
					if (XwaMissionSettings_NoPlayerLaserConvergence()) {
						convergeMode = 0;
					}
#endif
					if (convergeMode == 1) {
						++craft->laserConvergeLevel;
						if (craft->laserConvergeLevel == 4) {
							craft->laserConvergeLevel = 0;
						}
						msg_emitInFlightMessage(craft->laserConvergeLevel + MSG_LASERS_CONVERGE_OFF,
												(int)playerIdx);
						fsfx_PlaySound(68, 0xffffu, playerIdx);
					} else if (convergeMode == 2) {
						craft->laserConvergeLevel ^= 4u;
						msg_emitInFlightMessage(craft->laserConvergeLevel + MSG_LASERS_CONVERGE_OFF,
												(int)playerIdx);
						fsfx_PlaySound(68, 0xffffu, playerIdx);
					} else {
						msg_emitInFlightMessage(MSG_LASERS_CONVERGE_NA, (int)playerIdx);
						fsfx_PlaySound(67, 0xffffu, playerIdx);
					}
				}
				break;
			case KEY_THROTTLE_1:
			case KEY_THROTTLE_2:
			case KEY_THROTTLE_3:
			case KEY_THROTTLE_4:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					craft->throttleSpeed = (uint16_t)((g_currentActionKey + 6) << 12);
				}
				break;
			case KEY_THROTTLE_6:
			case KEY_THROTTLE_7:
			case KEY_THROTTLE_8:
			case KEY_THROTTLE_9:
			case KEY_THROTTLE_10:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					craft->throttleSpeed = (uint16_t)((g_currentActionKey + 7) << 12);
				}
				break;
			case KEY_THROTTLE_12:
			case KEY_THROTTLE_13:
			case KEY_THROTTLE_14:
			case KEY_THROTTLE_15:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					craft->throttleSpeed = (uint16_t)((g_currentActionKey + 8) << 12);
				}
				break;
			case KEY_PLUS:
			case KEY_EQUAL:
			case KEY_PAD_PLUS:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					uint16_t oldSpeed = g_objectTable[objIdx].mobj->pCraft->throttleSpeed;

					g_objectTable[objIdx].mobj->pCraft->throttleSpeed += 2048;
					if (g_objectTable[g_players[playerIdx].objectIndex].mobj->pCraft->throttleSpeed <
						oldSpeed) {
						g_objectTable[g_players[playerIdx].objectIndex].mobj->pCraft->throttleSpeed = 0xffffu;
					}
					fsfx_PlaySound(68, 0xffffu, playerIdx);
				}
				break;
			case KEY_RIGHT_BRACKET:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					craft->throttleSpeed = 43690u;
					fsfx_PlaySound(68, 0xffffu, playerIdx);
					msg_emitInFlightMessage(MSG_ENGINE_23, (int)playerIdx);
				}
				break;
			case KEY_MINUS:
			case KEY_PAD_MINUS:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					uint16_t oldSpeed = g_objectTable[objIdx].mobj->pCraft->throttleSpeed;

					g_objectTable[objIdx].mobj->pCraft->throttleSpeed -= 2048;
					if (g_objectTable[g_players[playerIdx].objectIndex].mobj->pCraft->throttleSpeed >
						oldSpeed) {
						g_objectTable[g_players[playerIdx].objectIndex].mobj->pCraft->throttleSpeed = 0;
					}
					fsfx_PlaySound(68, 0xffffu, playerIdx);
				}
				break;
			case KEY_LEFT_BRACKET:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					craft->throttleSpeed = 21845;
					fsfx_PlaySound(68, 0xffffu, playerIdx);
					msg_emitInFlightMessage(MSG_ENGINE_13, (int)playerIdx);
				}
				break;
			case KEY_BACKSLASH:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					craft->throttleSpeed = 0;
					fsfx_PlaySound(68, 0xffffu, playerIdx);
					msg_emitInFlightMessage(MSG_ENGINE_NO, (int)playerIdx);
				}
				break;
#ifdef XWA_MODERN
			case KEY_THROTTLE_STEP_UP:
				if (!g_players[playerIdx].hasCheckpointFlag)
					XwaThrottleSteps_MoveThird(playerIdx, craft, 1);
				break;
			case KEY_THROTTLE_STEP_DOWN:
				if (!g_players[playerIdx].hasCheckpointFlag)
					XwaThrottleSteps_MoveThird(playerIdx, craft, 0);
				break;
			case KEY_THROTTLE_PRESET_UP:
				if (!g_players[playerIdx].hasCheckpointFlag)
					XwaThrottleSteps_SnapPreset(playerIdx, craft, 1, 1);
				break;
			case KEY_THROTTLE_PRESET_DOWN:
				if (!g_players[playerIdx].hasCheckpointFlag)
					XwaThrottleSteps_SnapPreset(playerIdx, craft, 0, 1);
				break;
			case KEY_THROTTLE_PRESET_SILENT_UP:
				if (!g_players[playerIdx].hasCheckpointFlag)
					XwaThrottleSteps_SnapPreset(playerIdx, craft, 1, 0);
				break;
			case KEY_THROTTLE_PRESET_SILENT_DOWN:
				if (!g_players[playerIdx].hasCheckpointFlag)
					XwaThrottleSteps_SnapPreset(playerIdx, craft, 0, 0);
				break;
#endif
			case KEY_SHIFT_F11:
			case KEY_SHIFT_F12:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					int preset = g_currentActionKey != KEY_SHIFT_F11;

					g_players[playerIdx].throttlePreset[preset] = (int16_t)craft->throttleSpeed;
					g_players[playerIdx].laserPreset[preset] = craft->laserRedirect;
					g_players[playerIdx].shieldPreset[preset] = craft->shieldRedirect;
					g_players[playerIdx].beamPreset[preset] = craft->beamLevel;
					if (playerIdx == (unsigned int)g_localPlayer) {
						g_gameConfig.presetThrottle[preset] = 100u * craft->throttleSpeed / 0xffffu;
						g_gameConfig.presetLaser[preset] = craft->laserRedirect;
						g_gameConfig.presetShield[preset] = craft->shieldRedirect;
						g_gameConfig.presetBeam[preset] = craft->beamLevel;
					}
					msg_emitInFlightMessage(MSG_CONFIGURATION_SAVED, (int)playerIdx);
					fsfx_PlaySound(68, 0xffffu, playerIdx);
				}
				break;
			case KEY_F11:
			case KEY_F12:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					int preset = g_currentActionKey != KEY_F11;

					craft->throttleSpeed = (uint16_t)g_players[playerIdx].throttlePreset[preset];
					craft->laserRedirect = g_players[playerIdx].laserPreset[preset];
					if (craft->systemFlags & 1) {
						craft->shieldRedirect = g_players[playerIdx].shieldPreset[preset];
					}
					if (craft->systemFlags & 0x100) {
						craft->beamLevel = g_players[playerIdx].beamPreset[preset];
					}
					fsfx_PlaySound(68, 0xffffu, playerIdx);
				}
				break;
#ifdef XWA_MODERN
			case KEY_CTRL_L:
#endif
			case KEY_V:
#ifdef XWA_MODERN
				/* Articulated models toggle their S-foils (V) or landing gear
				   (Ctrl+L). The original ignores Ctrl+L. */
				if (objIdx != 0xffff) {
					uint16_t refusal = 0;
					const XwaArticulationTriggerResult articulation = XwaArticulation_Trigger(
						(uint16_t)objIdx,
						g_currentActionKey == KEY_CTRL_L ? XWA_ARTICULATION_KEY_LANDING_GEAR
														 : XWA_ARTICULATION_KEY_SFOILS,
						&refusal);

					if (articulation == XWA_ARTICULATION_STOCK && g_currentActionKey == KEY_CTRL_L) {
						break;
					}
					if (articulation == XWA_ARTICULATION_REFUSED ||
						articulation == XWA_ARTICULATION_NOT_EQUIPPED) {
						msg_emitInFlightMessage(refusal, (int)playerIdx);
						break;
					}
					if (articulation == XWA_ARTICULATION_PASS) {
						if ((craft->sFoilState & 1) == 0) {
							craft->sFoilState ^= 2u;
							craft->sFoilState |= 1u;
							if (playerIdx == (unsigned int)g_localPlayer) {
								fsfx_PlaySound(XwaCraftSounds_SFoil(playerIdx, 120), 0xffffu, playerIdx);
							}
							msg_emitInFlightMessage(
								XwaArticulation_Message((uint16_t)objIdx, (craft->sFoilState & 2)
																			  ? MSG_SFOILS_CLOSING
																			  : MSG_SFOILS_OPENING),
								(int)playerIdx);
						}
						break;
					}
				} else {
					if (g_currentActionKey != KEY_CTRL_L) {
						msg_emitInFlightMessage(MSG_NOT_EQUIPPED_SFOIL, (int)playerIdx);
					}
					break;
				}
#endif
				if (g_objectTable[objIdx].objectType == OBJ_XWing ||
					g_objectTable[objIdx].objectType == OBJ_BWing) {
					if ((g_objectTable[objIdx].mobj->pCraft->sFoilState & 1) == 0) {
						g_objectTable[objIdx].mobj->pCraft->sFoilState ^= 2u;
						g_objectTable[g_players[playerIdx].objectIndex].mobj->pCraft->sFoilState |= 1u;
						if (playerIdx == (unsigned int)g_localPlayer) {
#ifdef XWA_MODERN
							fsfx_PlaySound(XwaCraftSounds_SFoil(playerIdx, 120), 0xffffu, playerIdx);
#else
							fsfx_PlaySound(120, 0xffffu, playerIdx);
#endif
						}
						if (g_objectTable[g_players[playerIdx].objectIndex].mobj->pCraft->sFoilState & 2) {
							msg_emitInFlightMessage(MSG_SFOILS_CLOSING, (int)playerIdx);
						} else {
							msg_emitInFlightMessage(MSG_SFOILS_OPENING, (int)playerIdx);
						}
					}
				} else {
					msg_emitInFlightMessage(MSG_NOT_EQUIPPED_SFOIL, (int)playerIdx);
				}
				break;
			case KEY_W:
#ifdef XWA_MODERN
				if (!g_players[playerIdx].hasCheckpointFlag &&
					(!g_players[playerIdx].currentSeatIdx || XwaMissionSettings_GunnerWeaponSelectInSeat())) {
#else
				if (!g_players[playerIdx].hasCheckpointFlag && !g_players[playerIdx].currentSeatIdx) {
#endif
					++g_players[playerIdx].selectedWarhead;
					if (!g_players[playerIdx].selectedWeaponMode) {
						if (g_players[playerIdx].selectedWarhead >= craft->cannonClassCount) {
							if (craft->warheadLauncherCount) {
								ModelDefIndex modelIndex;
								unsigned int firstSlot;
								uint8_t* primaryCount;
								uint8_t* secondaryCount;
								int ammo;

								if (g_objectTable[g_players[playerIdx].objectIndex].objectType == OBJ_None) {
									break;
								}
								modelIndex = (ModelDefIndex)GetModelDefIndexFromType(
									g_objectTable[g_players[playerIdx].objectIndex].objectType);
								if (modelIndex == (ModelDefIndex)0xffffu) {
									break;
								}
								firstSlot = g_modelDefs[(uint16_t)modelIndex].warheadLauncherFirstSlot[0];
								secondaryCount = &craft->warheadData[firstSlot + 1].count;
								primaryCount = &craft->warheadData[firstSlot].count;
								ammo = *primaryCount + *secondaryCount;
								if (ammo == 0 && craft->warheadLauncherCount > 1u) {
									firstSlot += 2;
									secondaryCount = &craft->warheadData[firstSlot + 1].count;
									primaryCount = &craft->warheadData[firstSlot].count;
									ammo = *primaryCount + *secondaryCount;
								}
								if (ammo != 0) {
									g_players[playerIdx].selectedWeaponMode = 1;
									g_players[playerIdx].missileLockState = 0;
									craft->warheadLockTicks = 0;
									if ((craft->warheadLauncherFlags[0] & 0x7f) != 3) {
										if (craft->warheadLauncherFlags[0] & 0x80) {
											if (*secondaryCount < *primaryCount) {
												craft->warheadLauncherFlags[0] &= 0x7f;
											}
										} else if (*primaryCount < *secondaryCount) {
											craft->warheadLauncherFlags[0] |= 0x80;
										}
									}
								}
							}
							g_players[playerIdx].selectedWarhead = 0;
#ifdef XWA_MODERN
							/* Switching to the warheads selects the second launcher
							   when the first one is empty. */
							if (XwaMissionSettings_TwoLauncherFixes() &&
								g_players[playerIdx].selectedWeaponMode == 1 &&
								craft->warheadLauncherCount > 1 &&
								XwaWarheadLaunchers_Warheads(craft, 0) == 0) {
								g_players[playerIdx].selectedWarhead = 1;
							}
#endif
						}
					} else {
#ifdef XWA_MODERN
						/* An empty second launcher is skipped. */
						if (g_players[playerIdx].selectedWarhead >= craft->warheadLauncherCount ||
							(XwaMissionSettings_TwoLauncherFixes() &&
							 XwaWarheadLaunchers_Warheads(craft, 1) == 0)) {
#else
						if (g_players[playerIdx].selectedWarhead >= craft->warheadLauncherCount) {
#endif
							if (craft->cannonClassCount) {
								g_players[playerIdx].selectedWeaponMode = 0;
							}
							g_players[playerIdx].selectedWarhead = 0;
						}
					}

					g_msgArgTable[1] = MSG_DAMAGED;
					if (!g_players[playerIdx].selectedWeaponMode) {
						if (craft->workingSubsystems & 0x10) {
							msg_emitInFlightMessage(g_players[playerIdx].selectedWarhead + MSG_LASERS_ARMED,
													(int)playerIdx);
							if (!g_players[playerIdx].selectedWarhead) {
								fsfx_PlaySound(71, 0xffffu, playerIdx);
							} else {
								fsfx_PlaySound(72, 0xffffu, playerIdx);
							}
						} else {
							g_msgArgTable[0] = (uint16_t)(g_players[playerIdx].selectedWarhead + MSG_LASER);
							msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
							fsfx_PlaySound(70, 0xffffu, playerIdx);
						}
					} else {
						if (craft->workingSubsystems & 8) {
							uint16_t messageBase;

							switch (craft->warheadSlotTypeIds[g_players[playerIdx].selectedWarhead]) {
								case OBJ_WarheadTorpedo:
									messageBase = 0;
									break;
								case OBJ_WarheadMissile:
									messageBase = 1;
									break;
								case OBJ_WarheadAdvancedTorpedo:
									messageBase = 2;
									break;
								case OBJ_WarheadAdvancedMissile:
									messageBase = 3;
									break;
								case OBJ_WarheadSpaceBomb:
									messageBase = 4;
									break;
								case OBJ_WarheadRocket:
									messageBase = 5;
									break;
								case OBJ_WarheadMagPulse:
									messageBase = 6;
									break;
								case OBJ_WarheadIonPulse:
									messageBase = 7;
									break;
#ifdef XWA_MODERN
								default:
									/* The original uses the variable without setting it. */
									messageBase = (uint16_t)playerIdx;
									break;
#endif
							}
							msg_emitInFlightMessage(messageBase + MSG_LAUNCHER_ARMED_PROTON, (int)playerIdx);
							fsfx_PlaySound(73, 0xffffu, playerIdx);
						} else {
							g_msgArgTable[0] = MSG_PROTON;
							msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
							fsfx_PlaySound(70, 0xffffu, playerIdx);
						}
					}
				}
				break;
			case KEY_C:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					if (craft->workingSubsystems & 2) {
						if (craft->cmFireCooldownTimer == 0) {
							if (craft->cmTypeId != 0) {
								if (craft->cmAmmoCount != 0) {
									if (craft->cmTypeId == 1) {
										craft->chaffActiveTimer += 10;
										msg_emitInFlightMessage(MSG_CHAFF_FIRED, (int)playerIdx);
										if (g_missionFlightGroups
													[g_objectTable[g_players[playerIdx].objectIndex]
														 .flightGroupIdx]
														.fg.status1 != 21 &&
											g_missionFlightGroups
													[g_objectTable[g_players[playerIdx].objectIndex]
														 .flightGroupIdx]
														.fg.status2 != 21) {
											--craft->cmAmmoCount;
										}
										fsfx_PlaySound(21, 0xffffu, playerIdx);
									} else if (laser_createcountermeasureprojectile(
												   objIdx, OBJ_WarheadFlare) != 0xffff) {
										msg_emitInFlightMessage(MSG_FLARE_FIRED, (int)playerIdx);
										fsfx_PlaySound(23, 0xffffu, playerIdx);
									}
								} else {
									msg_emitInFlightMessage(craft->cmTypeId + 456, (int)playerIdx);
									fsfx_PlaySound(68, 0xffffu, playerIdx);
								}
							} else {
								msg_emitInFlightMessage(MSG_NO_DCM, (int)playerIdx);
								fsfx_PlaySound(68, 0xffffu, playerIdx);
							}
						}
					} else {
						fsfx_PlaySound(68, 0xffffu, playerIdx);
						g_msgArgTable[0] = MSG_COUNTERMEASURE;
						g_msgArgTable[1] = MSG_UNAVAILABLE;
						msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
					}
				}
				break;
			case KEY_X:
				if (!g_players[playerIdx].hasCheckpointFlag && !g_players[playerIdx].currentSeatIdx) {
					if (g_objectTable[objIdx].genusId == GENUS_Fighter) {
						if (!g_players[playerIdx].selectedWeaponMode) {
							if (GetModelDefIndexFromType(g_objectTable[objIdx].objectType) != 0xffffu &&
								g_modelDefs[(uint16_t)GetModelDefIndexFromType(
												g_objectTable[objIdx].objectType)]
										.laserGroupSlotCount[g_players[playerIdx].selectedWarhead] != 1) {
								uint16_t linkMode =
									(uint16_t)(craft->laserLinkMode[g_players[playerIdx].selectedWarhead] +
											   1);

#ifdef XWA_MODERN
								if (linkMode == 4 && craft->cannonClassCount == 2 &&
									!XwaWeaponStats_LinkingRule(
										(uint16_t)objIdx,
										XWA_WEAPON_LINKING_PREVENT_PLAYER_LINKED_LASERS_ION)) {
#else
								if (linkMode == 4 && craft->cannonClassCount == 2) {
#endif
									craft->laserLinkMode[0] = 4;
									craft->laserLinkMode[1] = 4;
								}
								if (craft->cannonClassCount == 2) {
#ifdef XWA_MODERN
									if (linkMode > (XwaWeaponStats_LinkingRule(
														(uint16_t)objIdx,
														XWA_WEAPON_LINKING_PREVENT_PLAYER_LINKED_LASERS_ION)
														? 3
														: 4)) {
#else
									if (linkMode > 4) {
#endif
										linkMode = 1;
										if (g_players[playerIdx].selectedWarhead) {
											craft->laserLinkMode[0] = 1;
										} else {
											craft->laserLinkMode[1] = 1;
										}
									}
								} else if (linkMode > 3) {
									linkMode = 1;
								}
								if (g_modelDefs[(uint16_t)GetModelDefIndexFromType(
													g_objectTable[objIdx].objectType)]
											.laserGroupSlotCount[g_players[playerIdx].selectedWarhead] != 4 &&
									linkMode == 2) {
									linkMode = 3;
								}
#ifdef XWA_MODERN
								/* A weapon profile that sets the link mode replaces
								   the mode the key picked. */
								linkMode = (uint16_t)XwaWeaponStats_LaserLink((uint16_t)objIdx, linkMode);
#endif
								craft->laserLinkMode[g_players[playerIdx].selectedWarhead] =
									(uint8_t)linkMode;
								craft->laserLinkNextSlot[g_players[playerIdx].selectedWarhead] =
									g_modelDefs[(uint16_t)GetModelDefIndexFromType(
													g_objectTable[objIdx].objectType)]
										.laserGroupFirstSlot[g_players[playerIdx].selectedWarhead];
								if (playerIdx == (unsigned int)g_localPlayer) {
									msg_emitInFlightMessage(linkMode + MSG_LASERS_ARMED + 1, (int)playerIdx);
								}
							}
						} else {
							uint16_t messageBase;

							craft->warheadLauncherFlags[g_players[playerIdx].selectedWarhead] ^= 2u;
							switch (craft->warheadSlotTypeIds[g_players[playerIdx].selectedWarhead]) {
								case OBJ_WarheadTorpedo:
									messageBase = 0;
									break;
								case OBJ_WarheadMissile:
									messageBase = 1;
									break;
								case OBJ_WarheadAdvancedTorpedo:
									messageBase = 2;
									break;
								case OBJ_WarheadAdvancedMissile:
									messageBase = 3;
									break;
								case OBJ_WarheadSpaceBomb:
									messageBase = 4;
									break;
								case OBJ_WarheadRocket:
									messageBase = 5;
									break;
								case OBJ_WarheadMagPulse:
									messageBase = 6;
									break;
								case OBJ_WarheadIonPulse:
									messageBase = 7;
									break;
#ifdef XWA_MODERN
								default:
									/* The original uses the variable without setting it. */
									messageBase = (uint16_t)playerIdx;
									break;
#endif
							}
							if (craft->warheadLauncherFlags[g_players[playerIdx].selectedWarhead] & 2) {
								msg_emitInFlightMessage(messageBase + MSG_LAUNCHER_DUAL_PROTON,
														(int)playerIdx);
							} else {
								msg_emitInFlightMessage(messageBase + MSG_LAUNCHER_SINGLE_PROTON,
														(int)playerIdx);
							}
						}
					} else if (!g_players[playerIdx].selectedWeaponMode) {
						if (g_players[playerIdx].turretAutoFireState) {
							uint16_t slot;

							g_players[playerIdx].turretAutoFireState = 0;
							msg_emitInFlightMessage(MSG_GUNNER_LINKED, (int)playerIdx);
							for (slot = 0; slot < craft->laserSlotCount; ++slot) {
								if (craft->warheadData[slot].weaponType >= 4) {
									craft->warheadData[slot].turretTargetObjIdx = -1;
								}
							}
						} else {
							g_players[playerIdx].turretAutoFireState = 1;
							msg_emitInFlightMessage(MSG_GUNNER_DEFENSIVE, (int)playerIdx);
						}
					} else {
						uint16_t messageBase;

						craft->warheadLauncherFlags[g_players[playerIdx].selectedWarhead] ^= 2u;
						switch (craft->warheadSlotTypeIds[g_players[playerIdx].selectedWarhead]) {
							case OBJ_WarheadTorpedo:
								messageBase = 0;
								break;
							case OBJ_WarheadMissile:
								messageBase = 1;
								break;
							case OBJ_WarheadAdvancedTorpedo:
								messageBase = 2;
								break;
							case OBJ_WarheadAdvancedMissile:
								messageBase = 3;
								break;
							case OBJ_WarheadSpaceBomb:
								messageBase = 4;
								break;
							case OBJ_WarheadRocket:
								messageBase = 5;
								break;
							case OBJ_WarheadMagPulse:
								messageBase = 6;
								break;
							case OBJ_WarheadIonPulse:
								messageBase = 7;
								break;
#ifdef XWA_MODERN
							default:
								/* The original uses the variable without setting it. */
								messageBase = (uint16_t)playerIdx;
								break;
#endif
						}
						if (craft->warheadLauncherFlags[g_players[playerIdx].selectedWarhead] & 2) {
							msg_emitInFlightMessage(messageBase + MSG_LAUNCHER_DUAL_PROTON, (int)playerIdx);
						} else {
							msg_emitInFlightMessage(messageBase + MSG_LAUNCHER_SINGLE_PROTON, (int)playerIdx);
						}
					}
					fsfx_PlaySound(133, 0xffffu, playerIdx);
				}
				break;
			case KEY_F:
				if (!g_provingGroundsModeActive && !g_players[playerIdx].hasCheckpointFlag &&
					!g_players[playerIdx].aiControlledFlag) {
					Player_AutoGunnerToggle(playerIdx);
				}
				break;
			case KEY_F9:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					++craft->laserRedirect;
					if (craft->laserRedirect >= 5) {
						craft->laserRedirect = 0;
					}
					if (playerIdx == (unsigned int)g_localPlayer) {
						if (craft->workingSubsystems & 0x10) {
							msg_emitInFlightMessage(craft->laserRedirect + MSG_LASER_REDIRECT_OFF,
													(int)playerIdx);
						} else {
							g_msgArgTable[0] = MSG_LASER;
							g_msgArgTable[1] = MSG_DAMAGED;
							msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
						}
						fsfx_PlaySound(craft->laserRedirect + 70, 0xffffu, playerIdx);
						if (!g_useHardware3D) {
							g_hudElementEnabled[9].enabled = 1;
						}
					}
				}
				break;
			case KEY_SEMICOLON:
			case KEY_SHIFT_F9:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					if (craft->systemFlags & 1) {
						int16_t laserDeficit = 0;
						int shieldStep;
						int shieldRequested;
						int shieldRemoved;
						int chargesToAdd;
						uint16_t attempts;
						unsigned int slot;
#ifdef XWA_MODERN
						int laserLimit;
#endif

						for (slot = 0; slot < craft->laserSlotCount; ++slot) {
							if (craft->warheadData[slot].weaponType < 4) {
								laserDeficit += 127 - craft->warheadData[slot].laserCharge;
							}
						}

#ifdef XWA_MODERN
						/* A mod can change how much charge one transfer moves. */
						shieldStep = XwaWeaponRates_EnergyTransfer(
							(unsigned int)objIdx,
							GetModelDefIndexFromType(g_objectTable[objIdx].objectType) ==
									GetModelDefIndexFromType(OBJ_MissileBoat)
								? 32
								: 4);
						laserLimit = XwaWeaponRates_EnergyTransferLaserLimit((unsigned int)objIdx);
						shieldRequested =
							(laserDeficit > laserLimit ? laserLimit : laserDeficit) * shieldStep;
#else
						shieldStep = GetModelDefIndexFromType(g_objectTable[objIdx].objectType) ==
											 GetModelDefIndexFromType(OBJ_MissileBoat)
										 ? 32
										 : 4;
						if (laserDeficit > 100) {
							laserDeficit = 100;
						}
						shieldRequested = (int16_t)(laserDeficit * shieldStep);
#endif
						if (craft->shieldDistribMode == 0) {
							if (craft->shieldFront < shieldRequested) {
								shieldRequested = craft->shieldFront;
							}
							craft->shieldFront -= shieldRequested;
							shieldRemoved = shieldRequested;
						} else if (craft->shieldDistribMode == 2) {
							if (craft->shieldRear < shieldRequested) {
								shieldRequested = craft->shieldRear;
							}
							craft->shieldRear -= shieldRequested;
							shieldRemoved = shieldRequested;
						} else {
							int rearRemoved = shieldRequested >> 1;

							shieldRemoved = shieldRequested >> 1;
							if (craft->shieldFront < shieldRemoved) {
								shieldRemoved = craft->shieldFront;
							}
							craft->shieldFront -= shieldRemoved;
							if (craft->shieldRear < shieldRequested) {
								rearRemoved = craft->shieldRear;
							}
							craft->shieldRear -= rearRemoved;
							shieldRemoved += rearRemoved;
						}

						chargesToAdd = shieldRemoved / shieldStep;
						if (chargesToAdd != 0) {
							slot = 0;
#ifdef XWA_MODERN
							for (attempts = 0; chargesToAdd > 0 && attempts < laserLimit; ++attempts) {
#else
							for (attempts = 0; chargesToAdd > 0 && attempts < 100; ++attempts) {
#endif
								if (craft->warheadData[slot].laserCharge < 127 &&
									craft->warheadData[slot].weaponType < 4) {
									++craft->warheadData[slot].laserCharge;
								}
								--chargesToAdd;
								++slot;
								if (slot >= craft->laserSlotCount) {
									slot = 0;
								}
							}
							fsfx_PlaySound(67, 0xffffu, playerIdx);
							msg_emitInFlightMessage(MSG_TRANSFER_TO_LASER, (int)playerIdx);
						} else {
							fsfx_PlaySound(68, 0xffffu, playerIdx);
						}
					} else {
						fsfx_PlaySound(68, 0xffffu, playerIdx);
						msg_emitInFlightMessage(MSG_NOT_EQUIPPED_SHIELDS, (int)playerIdx);
					}
				}
				break;
			case KEY_S:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					if (craft->systemFlags & 1) {
						if (craft->workingSubsystems & 1) {
							if (GetModelDefIndexFromType(g_objectTable[objIdx].objectType) != 0xffffu) {
								g_hudShieldPercentLabelsInitialized = 0;
								++craft->shieldDistribMode;
								if (craft->shieldDistribMode > 2) {
									craft->shieldDistribMode = 0;
									Player_TransferShieldBankEnergy(0, 1, (int)playerIdx);
								} else if (craft->shieldDistribMode == 2) {
									Player_TransferShieldBankEnergy(1, 0, (int)playerIdx);
								} else {
									int16_t totalShield;
									int shieldScale;

#ifdef XWA_MODERN
									shieldScale = (uint16_t)MATH2_percentage(
										(uint32_t)XwaStatsProfiles_Value(
											(unsigned int)g_players[playerIdx].objectIndex, XWA_STATS_SHIELDS,
											g_modelDefs[(uint16_t)GetModelDefIndexFromType(
															g_objectTable[g_players[playerIdx].objectIndex]
																.objectType)]
												.shieldStrength),
										(uint32_t)Craft_GetObjectMaxShield(
											(unsigned short)g_players[playerIdx].objectIndex));
#else
									shieldScale = (uint16_t)MATH2_percentage(
										g_modelDefs[(uint16_t)GetModelDefIndexFromType(
														g_objectTable[g_players[playerIdx].objectIndex]
															.objectType)]
											.shieldStrength,
										(uint32_t)Craft_GetObjectMaxShield(
											(unsigned short)g_players[playerIdx].objectIndex));
#endif
									totalShield = (int16_t)(craft->shieldFront + craft->shieldRear);
									if (totalShield > 0) {
										int frontShield =
											(uint16_t)MATH2_fraction((uint16_t)totalShield, shieldScale);

										craft->shieldFront = frontShield;
										craft->shieldRear = totalShield - frontShield;
									}
								}
								msg_emitInFlightMessage(craft->shieldDistribMode + MSG_SHIELD_FULL_FWD,
														(int)playerIdx);
								fsfx_PlaySound(67, 0xffffu, playerIdx);
							}
						} else {
							fsfx_PlaySound(68, 0xffffu, playerIdx);
							g_msgArgTable[0] = MSG_SHIELDS;
							g_msgArgTable[1] = MSG_DAMAGED;
							msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
						}
					} else {
						fsfx_PlaySound(68, 0xffffu, playerIdx);
						msg_emitInFlightMessage(MSG_NOT_EQUIPPED_SHIELDS, (int)playerIdx);
					}
				}
				break;
			case KEY_F10:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					if (craft->systemFlags & 1) {
						if (craft->workingSubsystems & 1) {
							++craft->shieldRedirect;
							if (craft->shieldRedirect >= 5) {
								craft->shieldRedirect = 0;
							}
							msg_emitInFlightMessage(craft->shieldRedirect + MSG_SHIELD_REDIRECT_OFF,
													(int)playerIdx);
							fsfx_PlaySound(craft->shieldRedirect + 70, 0xffffu, playerIdx);
						} else {
							g_msgArgTable[0] = MSG_SHIELDS;
							g_msgArgTable[1] = MSG_DAMAGED;
							msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
							fsfx_PlaySound(68, 0xffffu, playerIdx);
						}
						if (!g_useHardware3D) {
							g_hudElementEnabled[9].enabled = 1;
						}
					} else {
						msg_emitInFlightMessage(MSG_NOT_EQUIPPED_SHIELDS, (int)playerIdx);
						fsfx_PlaySound(68, 0xffffu, playerIdx);
					}
				}
				break;
#ifdef XWA_MODERN
			case KEY_K:
				/* The original game ignores this key. */
				XwaSlam_Toggle(playerIdx, (unsigned int)objIdx);
				break;
#endif
			case KEY_L:
				if (!g_players[playerIdx].viewState.externalCameraActive &&
					!g_flightSimSideEffectsSuppressed && (g_flightPlayerCount == 1 || !g_asyncFlag) &&
					!g_players[playerIdx].currentSeatIdx && !g_players[playerIdx].aiControlledFlag &&
					g_players[playerIdx].currentTargetObjectIdx != 0xffffu &&
					g_players[playerIdx].cockpitLookAvailable) {
					g_players[playerIdx].cockpitVisible = 1;
					g_players[playerIdx].padlockActive = g_players[playerIdx].padlockActive == 0;
					if (!g_players[playerIdx].padlockActive) {
						g_players[playerIdx].lookYawOffset = 0;
						g_players[playerIdx].lookPitchOffset = 0;
					}
				}
				break;
			case KEY_ALT_F12:
				/* The original stops in the debugger here. */
				break;
			case KEY_APOSTROPHE:
			case KEY_SHIFT_F10:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					if (craft->systemFlags & 1) {
						if (craft->workingSubsystems & 1) {
							if (GetModelDefIndexFromType(g_objectTable[objIdx].objectType) != 0xffffu) {
								int maxShield;
								int shieldDeficit;
								int shieldStep;
								int chargesToDrain;
								uint16_t attempts;
								unsigned int slot;
#ifdef XWA_MODERN
								int laserLimit;

								maxShield = 2 * XwaStatsProfiles_Value(
													(unsigned int)objIdx, XWA_STATS_SHIELDS,
													g_modelDefs[(uint16_t)GetModelDefIndexFromType(
																	g_objectTable[objIdx].objectType)]
														.shieldStrength);
#else
								maxShield =
									2 * g_modelDefs[(uint16_t)GetModelDefIndexFromType(
														g_objectTable[g_players[playerIdx].objectIndex]
															.objectType)]
											.shieldStrength;
#endif
								shieldDeficit = 2 * maxShield - craft->shieldFront - craft->shieldRear;
								if (shieldDeficit < 0) {
									shieldDeficit = 0;
								}
#ifdef XWA_MODERN
								/* A mod can change how much shield energy one transfer moves, and
								   what one unit of laser charge is worth. The loop below is then
								   capped by the laser limit instead of 100. */
								if (shieldDeficit >
									XwaWeaponRates_EnergyTransferShieldLimit((unsigned int)objIdx)) {
									shieldDeficit =
										XwaWeaponRates_EnergyTransferShieldLimit((unsigned int)objIdx);
								}
								shieldStep = XwaWeaponRates_EnergyTransferToShields(
									(unsigned int)objIdx,
									XwaWeaponRates_EnergyTransfer(
										(unsigned int)objIdx,
										GetModelDefIndexFromType(g_objectTable[objIdx].objectType) ==
												GetModelDefIndexFromType(OBJ_MissileBoat)
											? 32
											: 4));
								laserLimit = XwaWeaponRates_EnergyTransferLaserLimit((unsigned int)objIdx);
								chargesToDrain = shieldDeficit / shieldStep;
#else
								if (shieldDeficit > 800) {
									shieldDeficit = 800;
								}
								if (GetModelDefIndexFromType(
										g_objectTable[g_players[playerIdx].objectIndex].objectType) ==
									GetModelDefIndexFromType(OBJ_MissileBoat)) {
									shieldStep = 32;
									chargesToDrain = shieldDeficit / 32;
								} else {
									shieldStep = 4;
									chargesToDrain = shieldDeficit / 4;
								}
#endif
								if (chargesToDrain != 0) {
									slot = 0;
#ifdef XWA_MODERN
									for (attempts = 0; chargesToDrain > 0 && attempts < laserLimit;
										 ++attempts) {
#else
									for (attempts = 0; chargesToDrain > 0 && attempts < 100; ++attempts) {
#endif
										if (craft->warheadData[slot].laserCharge > 0 &&
											craft->warheadData[slot].weaponType < 4) {
											--craft->warheadData[slot].laserCharge;
											--chargesToDrain;
											if (craft->shieldDistribMode == 0) {
												if (craft->shieldFront < maxShield) {
													craft->shieldFront += shieldStep;
												} else if (craft->shieldRear < maxShield) {
													craft->shieldRear += shieldStep;
												}
											} else if (craft->shieldDistribMode == 2) {
												if (craft->shieldRear < maxShield) {
													craft->shieldRear += shieldStep;
												} else if (craft->shieldFront < maxShield) {
													craft->shieldFront += shieldStep;
												}
											} else {
												craft->shieldFront += shieldStep / 2;
												craft->shieldRear += shieldStep / 2;
											}
										}
										++slot;
										if (slot >= craft->laserSlotCount) {
											slot = 0;
										}
									}
									if (craft->shieldFront > maxShield) {
										craft->shieldFront = maxShield;
									}
									if (craft->shieldRear > maxShield) {
										craft->shieldRear = maxShield;
									}
									fsfx_PlaySound(67, 0xffffu, playerIdx);
									msg_emitInFlightMessage(MSG_TRANSFER_TO_SHIELDS, (int)playerIdx);
								} else {
									fsfx_PlaySound(68, 0xffffu, playerIdx);
								}
							} else {
								g_msgArgTable[0] = MSG_SHIELDS;
								g_msgArgTable[1] = MSG_DAMAGED;
								msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
							}
						}
					} else {
						msg_emitInFlightMessage(MSG_NOT_EQUIPPED_SHIELDS, (int)playerIdx);
					}
				}
				break;
			case KEY_B:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					if (craft->systemFlags & 0x100) {
						if (craft->workingSubsystems & 0x100) {
							if (!craft->beamActive) {
								if (craft->beamPresent) {
									craft->beamActive = 1;
									craft->beamTimer = -1;
									if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu ||
										craft->beamTypeId == 3) {
										msg_emitInFlightMessage(craft->beamTypeId + 301, (int)playerIdx);
									} else {
										msg_emitInFlightMessage(craft->beamTypeId + 313, (int)playerIdx);
									}
									if (craft->beamTypeId == 1) {
										fsfx_PlaySound(79, 0xffffu, playerIdx);
									}
									if (craft->beamTypeId == 2) {
										fsfx_PlaySound(82, 0xffffu, playerIdx);
									}
									if (craft->beamTypeId == 3) {
										fsfx_PlaySound(85, 0xffffu, playerIdx);
									}
									if (craft->beamTypeId == 4) {
										fsfx_PlaySound(87, 0xffffu, playerIdx);
									}
								} else {
									fsfx_PlaySound(68, 0xffffu, playerIdx);
									msg_emitInFlightMessage(MSG_BEAM_NO_ENERGY, (int)playerIdx);
								}
							} else {
								craft->beamActive = 0;
								craft->beamTimer = 0;
								fsfx_PlaySound(68, 0xffffu, playerIdx);
								msg_emitInFlightMessage(craft->beamTypeId + 307, (int)playerIdx);
							}
						} else {
							fsfx_PlaySound(68, 0xffffu, playerIdx);
							g_msgArgTable[0] = MSG_BEAM;
							g_msgArgTable[1] = MSG_DAMAGED;
							msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
						}
					} else {
						msg_emitInFlightMessage(MSG_NOT_EQUIPPED_BEAM, (int)playerIdx);
					}
				}
				break;
			case KEY_F8:
				if (!g_players[playerIdx].hasCheckpointFlag) {
					if (craft->systemFlags & 0x100) {
						if (craft->workingSubsystems & 0x100) {
							++craft->beamLevel;
							if (craft->beamLevel >= 5) {
								craft->beamLevel = 0;
							}
							msg_emitInFlightMessage(craft->beamLevel + MSG_BEAM_REDIRECT_OFF, (int)playerIdx);
							fsfx_PlaySound(craft->beamLevel + 70, 0xffffu, playerIdx);
						} else {
							g_msgArgTable[0] = MSG_BEAM;
							g_msgArgTable[1] = MSG_DAMAGED;
							msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
							fsfx_PlaySound(68, 0xffffu, playerIdx);
						}
						if (!g_useHardware3D) {
							g_hudElementEnabled[9].enabled = 1;
						}
					} else {
						msg_emitInFlightMessage(MSG_NOT_EQUIPPED_BEAM, (int)playerIdx);
						fsfx_PlaySound(68, 0xffffu, playerIdx);
					}
				}
				break;
			case KEY_ALT_1:
				if (!g_players[playerIdx].viewState.playerInputBlocked) {
					Player_SetTarget(Player_PickTargetInSight((int)playerIdx), (int)playerIdx);
				}
				break;
			case KEY_ALT_2:
				if (!g_players[playerIdx].viewState.playerInputBlocked) {
					laser_fireplayerweapon((int)playerIdx);
				}
				break;
			case KEY_H:
				if (playerIdx == (unsigned int)g_localPlayer && !g_flightSimSideEffectsSuppressed &&
					g_flightPlayerCount == 1) {
					fsfx_PlaySound(61, 0xffffu, playerIdx);
					msg_emitInFlightMessage(MSG_HANGAR_RESTART, (int)playerIdx);
					g_players[playerIdx].pendingActionId = 11;
					g_players[playerIdx].pendingActionTimer = 1416;
				}
				break;
			case KEY_ALT_E:
				if (!g_flightSimSideEffectsSuppressed && !g_players[playerIdx].hasCheckpointFlag) {
					Player_ReleaseCarriedObject(playerIdx);
					Player_HandleCraftDestruction(playerIdx);
				}
				break;
			case KEY_SHIFT_C:
				Player_HandleCoverMeCommand((int)playerIdx, 0xffff);
				break;
			case KEY_SHIFT_B:
				if (!g_players[playerIdx].aiControlledFlag) {
					Player_HandleResupplyCommand(playerIdx, 0xffff);
				}
				break;
			case KEY_SHIFT_D:
				if (!g_players[playerIdx].aiControlledFlag) {
					Player_HandleDockBoardCommand(playerIdx);
				}
				break;
			case KEY_SHIFT_P:
				if (!g_players[playerIdx].aiControlledFlag) {
					Player_HandlePickupCommand(playerIdx);
				}
				break;
			case KEY_SHIFT_R:
				if (!g_players[playerIdx].aiControlledFlag) {
					Player_ReleaseCarriedObject(playerIdx);
				}
				break;
			default:
				break;
		}
	} else {
		switch (g_currentActionKey) {
			case KEY_PAD_MINUS:
				if (g_players[playerIdx].viewState.aimTargetIdx != 0xffff) {
					g_players[playerIdx].viewState.aimTargetIdx = 0xffff;
				} else if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
					g_players[playerIdx].viewState.aimTargetIdx =
						(uint16_t)g_players[playerIdx].currentTargetObjectIdx;
					if (g_players[playerIdx].mapCameraState > 1) {
						g_players[playerIdx].mapCameraState = 1;
						g_players[playerIdx].viewState.hudAimX = 0;
					}
				}
				break;
			case KEY_H:
				if ((g_players[playerIdx].mfd.enabled[1] != 1 || g_players[playerIdx].mfd.page[1] != 8) &&
					(g_players[playerIdx].mfd.enabled[2] != 1 || g_players[playerIdx].mfd.page[2] != 8)) {
					if (!g_players[playerIdx].mfd.enabled[1] && !g_players[playerIdx].mfd.enabled[2]) {
						Hud_ToggleMfdSide((int)playerIdx, 1);
						Hud_SetMfdPage((int)playerIdx, 1, 8);
					} else if (g_players[playerIdx].mfd.enabled[1] == 1 &&
							   g_players[playerIdx].mfd.enabled[2] == 1) {
						Hud_SetMfdPage((int)playerIdx, 1, 8);
					} else if (g_players[playerIdx].mfd.enabled[1] == 1) {
						Hud_ToggleMfdSide((int)playerIdx, 2);
						Hud_SetMfdPage((int)playerIdx, 2, 8);
					} else {
						Hud_ToggleMfdSide((int)playerIdx, 1);
						Hud_SetMfdPage((int)playerIdx, 1, 8);
					}
				}
				break;
			case KEY_C:
				if (g_players[playerIdx].mapCameraState > 1 &&
					g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
					g_players[playerIdx].viewState.savedTargetX =
						g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].world_x;
					g_players[playerIdx].viewState.savedTargetY =
						g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].world_y;
				}
				break;
			case KEY_Z:
				if (g_players[playerIdx].mapCameraState > 1) {
					if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
						g_players[playerIdx].viewState.savedTargetX =
							g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].world_x;
						g_players[playerIdx].viewState.savedTargetY =
							g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].world_y;
						g_players[playerIdx].viewState.savedTargetZ =
							g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].world_z;
						g_players[playerIdx].viewState.savedTargetZ +=
							16 * g_objectTypes[(uint16_t)g_objectTable[(uint16_t)g_players[playerIdx]
																		   .currentTargetObjectIdx]
												   .objectType]
									 .maxBoundsExtent;
					}
				} else if (g_players[playerIdx].viewState.cameraFocusObjIdx != 0xffff) {
					g_players[playerIdx].viewState.cameraDistance =
						g_objectTypes[(uint16_t)
										  g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx]
											  .objectType]
							.maxBoundsExtent +
						512;
				} else if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
					g_players[playerIdx].viewState.savedTargetX =
						g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].world_x;
					g_players[playerIdx].viewState.savedTargetY =
						g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].world_y;
					g_players[playerIdx].viewState.savedTargetZ =
						g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].world_z;
					g_players[playerIdx].viewState.cameraDistance =
						g_objectTypes[(uint16_t)
										  g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx]
											  .objectType]
							.maxBoundsExtent +
						512;
					FVIEW_BuildCameraOrient(0, (int16_t)g_players[playerIdx].viewState.viewPitch,
											(int16_t)g_players[playerIdx].viewState.viewYaw, 0, 0, 0, NULL,
											-1);
					g_players[playerIdx].viewState.savedTargetX -=
						Math_MulQ15(g_players[playerIdx].viewState.cameraDistance, g_camMatR2_X);
					g_players[playerIdx].viewState.savedTargetY -=
						Math_MulQ15(g_players[playerIdx].viewState.cameraDistance, g_camMatR2_Y);
					g_players[playerIdx].viewState.savedTargetZ -=
						Math_MulQ15(g_players[playerIdx].viewState.cameraDistance, g_camMatR2_Z);
				}
				break;
			default:
				break;
		}
	}
	switch (g_currentActionKey) {
		case KEY_CTRL_ENTER:
			if (g_players[playerIdx].mapCameraState || (craft->workingSubsystems & 0x200)) {
				if (g_activeFlightPlayerCount != 1 && !g_players[playerIdx].msgTypeId) {
					g_players[playerIdx].msgTypeId = 1;
					g_players[playerIdx].msgLength = 0;
					g_players[playerIdx].msgText[0] = '_';
					g_players[playerIdx].msgText[1] = '\0';
					msg_addMessagePtr(0, g_players[playerIdx].msgText);
					msg_emitInFlightMessage(MSG_ENTER_MESSAGE_TEAM, (int)playerIdx);
				}
			} else {
				g_msgArgTable[0] = MSG_COMMUNICATIONS;
				g_msgArgTable[1] = MSG_DAMAGED;
				msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
			}
			break;
		case KEY_TAB:
			if (g_players[playerIdx].hudEnabled) {
				if (!g_players[playerIdx].mfd.enabled[1] && g_players[playerIdx].mfd.enabled[2] == 1) {
					if (g_players[playerIdx].mfd.page[2] == 6) {
						Hud_ToggleMfdSide((int)playerIdx, 2);
					} else {
						Hud_ToggleMfdSide((int)playerIdx, 1);
						Hud_SetMfdPage((int)playerIdx, 1, 6);
					}
				} else if (!g_players[playerIdx].mfd.enabled[2] && g_players[playerIdx].mfd.enabled[1] == 1) {
					if (g_players[playerIdx].mfd.page[1] == 6) {
						Hud_ToggleMfdSide((int)playerIdx, 1);
					} else {
						Hud_ToggleMfdSide((int)playerIdx, 2);
						Hud_SetMfdPage((int)playerIdx, 2, 6);
					}
				} else if (!g_players[playerIdx].mfd.enabled[1] && !g_players[playerIdx].mfd.enabled[2]) {
					Hud_ToggleMfdSide((int)playerIdx, 1);
					Hud_SetMfdPage((int)playerIdx, 1, 6);
				} else if (g_players[playerIdx].mfd.page[1] == 6 && g_players[playerIdx].mfd.page[2] == 6) {
					Hud_ToggleMfdSide((int)playerIdx, 1);
					Hud_ToggleMfdSide((int)playerIdx, 2);
				} else if (g_players[playerIdx].mfd.page[1] == 6) {
					Hud_ToggleMfdSide((int)playerIdx, 1);
				} else if (g_players[playerIdx].mfd.page[2] == 6) {
					Hud_ToggleMfdSide((int)playerIdx, 2);
				} else {
					Hud_SetMfdPage((int)playerIdx, 1, 6);
				}
			}
			break;
		case KEY_SPACE:
			if (g_provingGroundsModeActive && g_yardChallengeMode >= 6u) {
				Yard_PickUpR2D2Objective(playerIdx);
			}
			switch (g_players[playerIdx].pendingActionId) {
				case 0:
					if (g_players[playerIdx].mapCameraState) {
						if (g_players[playerIdx].mapCameraState == 1) {
							if (g_players[playerIdx].viewState.cameraFocusObjIdx != 0xffff) {
								g_players[playerIdx].viewState.cameraDistance = collide_roughdistance3d(
									g_players[playerIdx].viewState.savedTargetX -
										g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx]
											.world_x,
									g_players[playerIdx].viewState.savedTargetY -
										g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx]
											.world_y,
									g_players[playerIdx].viewState.savedTargetZ -
										g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx]
											.world_z);
								g_players[playerIdx].viewState.savedTargetX =
									g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].world_x;
								g_players[playerIdx].viewState.savedTargetY =
									g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx].world_y;
							} else if (g_players[playerIdx].viewState.aimTargetIdx != 0xffff) {
								g_players[playerIdx].viewState.cameraDistance = collide_roughdistance3d(
									g_players[playerIdx].viewState.savedTargetX -
										g_objectTable[g_players[playerIdx].viewState.aimTargetIdx].world_x,
									g_players[playerIdx].viewState.savedTargetY -
										g_objectTable[g_players[playerIdx].viewState.aimTargetIdx].world_y,
									g_players[playerIdx].viewState.savedTargetZ -
										g_objectTable[g_players[playerIdx].viewState.aimTargetIdx].world_z);
								g_players[playerIdx].viewState.savedTargetX =
									g_objectTable[g_players[playerIdx].viewState.aimTargetIdx].world_x;
								g_players[playerIdx].viewState.savedTargetY =
									g_objectTable[g_players[playerIdx].viewState.aimTargetIdx].world_y;
								g_players[playerIdx].viewState.cameraFocusObjIdx =
									g_players[playerIdx].viewState.aimTargetIdx;
							} else if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
								g_players[playerIdx].viewState.cameraDistance = collide_roughdistance3d(
									g_players[playerIdx].viewState.savedTargetX -
										g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx]
											.world_x,
									g_players[playerIdx].viewState.savedTargetY -
										g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx]
											.world_y,
									g_players[playerIdx].viewState.savedTargetZ -
										g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx]
											.world_z);
								g_players[playerIdx].viewState.savedTargetX =
									g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx]
										.world_x;
								g_players[playerIdx].viewState.savedTargetY =
									g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx]
										.world_y;
								g_players[playerIdx].viewState.cameraFocusObjIdx =
									(uint16_t)g_players[playerIdx].currentTargetObjectIdx;
							} else {
								g_players[playerIdx].viewState.cameraDistance = 0x40000;
								g_players[playerIdx].viewState.savedTargetZ = 0x40000;
							}
							g_players[playerIdx].viewState.aimTargetIdx = 0xffff;
						} else if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
							g_players[playerIdx].viewState.cameraFocusObjIdx =
								(uint16_t)g_players[playerIdx].currentTargetObjectIdx;
							g_players[playerIdx].viewState.cameraDistance = collide_roughdistance3d(
								g_players[playerIdx].viewState.savedTargetX -
									g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx]
										.world_x,
								g_players[playerIdx].viewState.savedTargetY -
									g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx]
										.world_y,
								g_players[playerIdx].viewState.savedTargetZ -
									g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx]
										.world_z);
						}
						g_players[playerIdx].mapCameraState ^= 0x80u;
					}
					break;
				case 1:
				case 5:
					if (!g_players[playerIdx].mapCameraState) {
						if (craft->workingSubsystems & 4) {
							g_players[playerIdx].currentTargetObjectIdx =
								g_players[playerIdx].pendingActionParam;
							g_players[playerIdx].missileLockState = 0;
							craft->warheadLockTicks = 0;
							if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu &&
								g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx]
										.objectType != OBJ_None) {
								msg_emitInFlightMessage(MSG_OBJECT_TARGETED, (int)playerIdx);
							} else {
								msg_emitInFlightMessage(MSG_OBJECT_DESTROYED, (int)playerIdx);
							}
							if ((uint16_t)g_players[playerIdx].pendingActionIssuerPlayerIdx ==
								(unsigned int)g_localPlayer) {
								int playerObjIdx = g_players[playerIdx].objectIndex;
								CraftData* playerCraft = g_objectTable[playerObjIdx].mobj->pCraft;

								if (g_players[playerIdx].pendingActionId == 1) {
									msg_radioMessage((uint16_t)playerObjIdx, playerCraft,
													 MSG_ACK_USING_TARGET, 6, 0);
								} else {
									msg_radioMessage((uint16_t)playerObjIdx, playerCraft, MSG_ACK_COVER_ME, 9,
													 0);
								}
							}
						} else {
							g_msgArgTable[0] = MSG_TARGCOMPUTER;
							g_msgArgTable[1] = MSG_DAMAGED;
							msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
						}
					}
					break;
				case 2:
					if (!g_flightSimSideEffectsSuppressed) {
						if (g_players[playerIdx].pendingActionParam == -1) {
							if (g_players[playerIdx].connectedFlag == 1) {
								unsigned int connectedCount;
								uint16_t i;

								if (g_flightPlayerCount == 1) {
									if (g_missionFlightRuntimeState
												.teamGoalStatus[(uint16_t)g_players[playerIdx].playerIff]
															   [TEAM_GOAL_PRIMARY] == 1 &&
										Mission_ShouldApplyEndMissionPenalty(playerIdx)) {
										g_missionFlightRuntimeState
											.teamGoalStatus[(uint16_t)g_players[playerIdx].playerIff]
														   [TEAM_GOAL_PRIMARY] = 2;
									}
									if (g_missionFlightRuntimeState
											.teamGoalStatus[(uint16_t)g_players[playerIdx].playerIff]
														   [TEAM_GOAL_PRIMARY] == 1) {
										g_flightExitRequest = 1;
									} else {
										/* The original also compares g_hangarBackdropObjectType with 0
										   here, but doesn't use the result. */
										g_flightExitRequest = 1;
										if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_SKIRMISH &&
											g_missionHeader.body.goalsUnimportant &&
											g_pilotData.numHumanPlayersLastMission == 1) {
											g_missionFlightRuntimeState
												.teamScores[TEAM_SCORE_MISSION]
														   [(uint16_t)g_players[playerIdx].playerIff] -= 2000;
										}
										break;
									}
								}
								connectedCount = 0;
								for (i = 0; i < 8; ++i) {
									if (g_players[i].connectedFlag == 1) {
										++connectedCount;
									}
								}
								if (connectedCount > 1) {
									if (g_players[playerIdx].objectIndex != 0xffff) {
										fsfx_UpdateBeamSystemLoop(0, playerIdx);
										fsfx_UpdateIncomingMissileWarning(0);
									}
									Player_UnbindFromCurrentCraft(playerIdx, 0, 1);
								}
								Player_EndFlightParticipation((int)playerIdx);
								if (playerIdx != (unsigned int)g_localPlayer) {
									msg_addMessagePtr(0, NetSession_GetPlayerName((int)playerIdx));
									msg_emitInFlightMessage(MSG_PLAYER_QUIT, g_localPlayer);
								}
								if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_SKIRMISH &&
									g_missionHeader.body.goalsUnimportant &&
									g_pilotData.numHumanPlayersLastMission == 1 &&
									g_missionFlightRuntimeState
											.teamGoalStatus[(uint16_t)g_players[playerIdx].playerIff]
														   [TEAM_GOAL_PRIMARY] != 1) {
									g_missionFlightRuntimeState
										.teamScores[TEAM_SCORE_MISSION]
												   [(uint16_t)g_players[playerIdx].playerIff] -= 2000;
								}
							} else {
								if (playerIdx == (unsigned int)g_localPlayer) {
									g_flightMissionEndPending = 1;
								}
								g_players[playerIdx].connectedFlag = 0;
								Flight_UpdateActivePlayerCount();
								if (NetSession_GetHostDplayId() !=
									g_players[playerIdx].network.directPlayId) {
									FlightNet_MarkPilotNetworkPlayerLeft((int)playerIdx);
								}
								if (playerIdx == (unsigned int)g_localPlayer &&
									NetSession_GetLocalPlayerId() != 0) {
									FlightNet_BroadcastLocalPlayerLeft();
								}
							}
						} else {
							if (!g_players[playerIdx].hasCheckpointFlag) {
								if (g_filmPlaybackMode && g_filmOverlayActive == 1) {
									Hud_SetHudViewState(g_players[g_localPlayer].viewState.hudStateLive,
														g_localPlayer);
									g_filmOverlayActive = 0;
									Hud_SyncLocalSoftwareHudMasks(1);
								}
								Hangar_EnterCraft((uint16_t)g_players[playerIdx].pendingActionParam);
							}
						}
					}
					break;
				case 3:
					if (!g_players[playerIdx].hasCheckpointFlag) {
						g_players[playerIdx].mfd.reinforcementCommandAvailable = 0;
						g_missionFlightRuntimeState
							.teamReinforcementCalled[(uint16_t)g_players[playerIdx].playerIff] = 1;
						g_missionFlightRuntimeState
							.teamScores[TEAM_SCORE_BONUS_TENTHS][(uint16_t)g_players[playerIdx].playerIff] -=
							5000;
						if (g_players[playerIdx].iff == g_players[g_localPlayer].iff) {
							msg_emitInFlightMessage(MSG_REINFORCE, (int)playerIdx);
							fsfx_SpeakTacticalOfficerEvent(15, 176, 0xffffu, 0xffffu);
						}
					}
					break;
				case 4:
					if (!g_players[playerIdx].mapCameraState) {
						if (craft->workingSubsystems & 4) {
							if (g_players[playerIdx].currentTargetObjectIdx ==
								(uint16_t)g_players[playerIdx].pendingActionParam) {
								uint16_t target = (uint16_t)Player_FindNearestEnemyFighter(
									(int)playerIdx, (uint16_t)g_players[playerIdx].pendingActionParam);

								if (target == 0xffffu) {
									g_players[playerIdx].currentTargetObjectIdx = target;
								} else {
									Player_SetTarget(target, playerIdx);
								}
								if (g_players[playerIdx].pendingActionParam != -1) {
									if (g_objectTable[(uint16_t)g_players[playerIdx].pendingActionParam]
											.objectType != OBJ_None) {
										msg_emitInFlightMessage(MSG_OBJECT_IGNORED, (int)playerIdx);
									} else {
										msg_emitInFlightMessage(MSG_OBJECT_DESTROYED, (int)playerIdx);
									}
									if ((uint16_t)g_players[playerIdx].pendingActionIssuerPlayerIdx ==
										(unsigned int)g_localPlayer) {
										int playerObjIdx = g_players[playerIdx].objectIndex;

										msg_radioMessage((uint16_t)playerObjIdx,
														 g_objectTable[playerObjIdx].mobj->pCraft,
														 MSG_ACK_IGNORE_TARGET, (GameRand2() & 1) + 7, 0);
									}
								}
							}
						} else {
							g_msgArgTable[0] = MSG_TARGCOMPUTER;
							g_msgArgTable[1] = MSG_DAMAGED;
							msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
						}
					}
					break;
				case 6:
					if (!g_players[playerIdx].mapCameraState && !g_players[playerIdx].hasCheckpointFlag) {
						int partner;

						if ((uint16_t)g_players[playerIdx].pendingActionIssuerPlayerIdx ==
							(unsigned int)g_localPlayer) {
							int playerObjIdx = g_players[playerIdx].objectIndex;

							msg_radioMessage((uint16_t)playerObjIdx, g_objectTable[playerObjIdx].mobj->pCraft,
											 MSG_ACK_HEAD_HOME, 3, 0);
						}
						Player_HandleHyperspaceCommand(craft, playerIdx, 4);
						for (partner = 0; partner < XWA_PLAYER_COUNT; ++partner) {
							if (partner != (int)playerIdx && g_players[partner].connectedFlag &&
								g_players[partner].hasCheckpointFlag &&
								g_players[partner].boundFlightGroupIdx ==
									g_players[playerIdx].boundFlightGroupIdx) {
								goto home_partner_found;
							}
						}
						partner = -1;
					home_partner_found:
						if (partner != -1) {
							Player_HandleHyperspaceCommand(craft, partner, 4);
						}
					}
					break;
				case 7:
					if (!g_players[playerIdx].mapCameraState && !g_players[playerIdx].hasCheckpointFlag) {
						craft->throttleSpeed = 0;
						fsfx_PlaySound(68, 0xffffu, playerIdx);
						msg_emitInFlightMessage(MSG_WAITING_ENGINE_NO, (int)playerIdx);
						if ((uint16_t)g_players[playerIdx].pendingActionIssuerPlayerIdx ==
							(unsigned int)g_localPlayer) {
							int playerObjIdx = g_players[playerIdx].objectIndex;

							msg_radioMessage((uint16_t)playerObjIdx, g_objectTable[playerObjIdx].mobj->pCraft,
											 MSG_ACK_WAITING, 4, 0);
						}
					}
					break;
				case 8:
					if (!g_players[playerIdx].mapCameraState && !g_players[playerIdx].hasCheckpointFlag) {
						craft->throttleSpeed = 0xffffu;
						fsfx_PlaySound(68, 0xffffu, playerIdx);
						msg_emitInFlightMessage(MSG_GOING_ENGINE_FULL, (int)playerIdx);
						if ((uint16_t)g_players[playerIdx].pendingActionIssuerPlayerIdx ==
							(unsigned int)g_localPlayer) {
							int playerObjIdx = g_players[playerIdx].objectIndex;

							msg_radioMessage((uint16_t)playerObjIdx, g_objectTable[playerObjIdx].mobj->pCraft,
											 MSG_ACK_GOING, 5, 0);
						}
					}
					break;
				case 9:
					if (!g_players[playerIdx].mapCameraState && !g_players[playerIdx].hasCheckpointFlag) {
						uint16_t target = (uint16_t)Player_FindNearestEnemyFighter(
							(int)playerIdx, (uint16_t)g_players[playerIdx].pendingActionParam);

						if (target == 0xffffu) {
							g_players[playerIdx].currentTargetObjectIdx = target;
						} else {
							Player_SetTarget(target, playerIdx);
						}
						msg_emitInFlightMessage(MSG_OBJECT_TARGETED, (int)playerIdx);
					}
					break;
				case 10:
					if (!g_players[playerIdx].mapCameraState && !g_players[playerIdx].hasCheckpointFlag) {
						int partner;

						if (g_flightPlayerCount == 1) {
							Player_CycleGunnerSeat(playerIdx, (void*)1);
						}
						Player_HandleHyperspaceCommand(craft, playerIdx,
													   (char)g_players[playerIdx].pendingActionParam);
						for (partner = 0; partner < XWA_PLAYER_COUNT; ++partner) {
							if (partner != (int)playerIdx && g_players[partner].connectedFlag &&
								g_players[partner].hasCheckpointFlag &&
								g_players[partner].boundFlightGroupIdx ==
									g_players[playerIdx].boundFlightGroupIdx) {
								goto hyperspace_partner_found;
							}
						}
						partner = -1;
					hyperspace_partner_found:
						if (partner != -1) {
							Player_HandleHyperspaceCommand(craft, partner, 4);
						}
					}
					break;
				case 11:
					if (!g_filmPlaybackMode) {
						g_flightExitRequest = 2;
						Hud_ClearFlightSurface();
					}
					break;
				default:
					break;
			}
			g_players[playerIdx].pendingActionId = 0;
			break;
		case KEY_Q:
			if (g_players[playerIdx].connectedFlag == 1) {
				if ((g_missionHeader.body.missionType == XWA_MISSION_TYPE_SKIRMISH &&
					 g_missionHeader.body.goalsUnimportant && g_pilotData.numHumanPlayersLastMission == 1 &&
					 g_missionFlightRuntimeState.teamGoalStatus[(uint16_t)g_players[playerIdx].playerIff]
															   [TEAM_GOAL_PRIMARY] != 1) ||
					(g_flightPlayerCount == 1 &&
					 g_missionFlightRuntimeState.teamGoalStatus[(uint16_t)g_players[playerIdx].playerIff]
															   [TEAM_GOAL_PRIMARY] == 1 &&
					 Mission_ShouldApplyEndMissionPenalty(playerIdx))) {
					fsfx_PlaySound(61, 0xffffu, playerIdx);
					msg_emitInFlightMessage(MSG_END_MISSION_PENALTY, (int)playerIdx);
				} else {
					fsfx_PlaySound(67, 0xffffu, playerIdx);
					msg_emitInFlightMessage(MSG_END_MISSION, (int)playerIdx);
				}
				g_players[playerIdx].pendingActionId = 2;
				g_players[playerIdx].pendingActionParam = -1;
				g_players[playerIdx].pendingActionTimer = 1888;
			} else {
				msg_emitInFlightMessage(MSG_YOU_MUST_WAIT, (int)playerIdx);
			}
			break;
		case KEY_ALT_Q:
			if (g_players[playerIdx].connectedFlag != 1) {
				fsfx_PlaySound(67, 0xffffu, playerIdx);
				fsfx_PlaySound(67, 0xffffu, playerIdx);
				fsfx_PlaySound(61, 0xffffu, playerIdx);
				if (g_players[playerIdx].network.directPlayId == NetSession_GetHostDplayId()) {
					msg_emitInFlightMessage(MSG_END_MISSION_ABORT, (int)playerIdx);
				} else {
					msg_emitInFlightMessage(MSG_END_MISSION_DISCONNECT, (int)playerIdx);
				}
				g_players[playerIdx].pendingActionId = 2;
				g_players[playerIdx].pendingActionParam = -1;
				g_players[playerIdx].pendingActionTimer = 1888;
			}
			break;
		case KEY_N: {
			uint16_t candidate = (uint16_t)(g_players[playerIdx].currentTargetObjectIdx + 1);
			uint32_t remaining;

			if (candidate < g_activeRegionObjectSlotStart) {
				candidate = (uint16_t)g_activeRegionObjectSlotStart;
			}
			if (candidate >= g_activeRegionCraftObjectSlotEnd) {
				candidate = (uint16_t)g_activeRegionObjectSlotStart;
			}
			remaining = g_activeRegionCraftObjectSlotEnd - g_activeRegionObjectSlotStart;
			while (remaining-- != 0) {
				if (g_objectTable[candidate].objectType != OBJ_None &&
					(g_objectTypes[(uint16_t)g_objectTable[candidate].objectType].flags & 4)) {
					if (candidate != (uint16_t)g_players[playerIdx].currentTargetObjectIdx) {
						Player_SetTarget(candidate, playerIdx);
					}
					remaining = 0;
				}
				++candidate;
				if (candidate < g_activeRegionObjectSlotStart) {
					candidate = (uint16_t)g_activeRegionObjectSlotStart;
				}
				if (candidate >= g_activeRegionCraftObjectSlotEnd) {
					candidate = (uint16_t)g_activeRegionObjectSlotStart;
				}
			}
			break;
		}
		case KEY_CONSOLE_TOGGLE:
			if (g_consoleEnabled && g_flightPlayerCount <= 1 && g_players[playerIdx].hudEnabled) {
				if (!g_players[playerIdx].mfd.consolePageAvailable) {
					g_players[playerIdx].mfd.consolePageAvailable = 1;
					if (!g_players[playerIdx].mfd.enabled[1]) {
						Hud_ToggleMfdSide((int)playerIdx, 1);
						Hud_ForceHudRefresh((int)playerIdx, 1);
					}
					Hud_SetMfdPage((int)playerIdx, 1, 7);
				} else {
					g_players[playerIdx].mfd.consolePageAvailable = 0;
					if (g_players[playerIdx].mfd.page[1] == 7) {
						Hud_SetMfdPage((int)playerIdx, 1, 1);
						Hud_ToggleMfdSide((int)playerIdx, 1);
						if (g_players[playerIdx].mfd.enabled[2]) {
							Hud_ForceHudRefresh((int)playerIdx, 2);
						}
					}
					if (g_players[playerIdx].mfd.page[2] == 7) {
						Hud_SetMfdPage((int)playerIdx, 2, 2);
						Hud_ToggleMfdSide((int)playerIdx, 2);
						if (g_players[playerIdx].mfd.enabled[1]) {
							Hud_ForceHudRefresh((int)playerIdx, 1);
						}
					}
				}
			}
			break;
		case KEY_UP:
			if (g_players[playerIdx].hudEnabled &&
				g_players[playerIdx].mfd.page[g_players[playerIdx].mfd.activeIndex] == 6) {
				unsigned int maxItem;

				if (g_players[playerIdx].mfd.menuRow == 0) {
					maxItem = g_players[playerIdx].mfdCommandMenuItemCount[0] - 1;
				} else if (g_players[playerIdx].mfd.menuRow <= 8) {
					maxItem = g_players[playerIdx].mfdCommandMenuItemCount[g_players[playerIdx].mfd.menuRow];
				} else {
					maxItem = g_mfdCommandSubMenuItemCount[g_players[playerIdx].mfd.menuRow / 10];
				}
				if (maxItem != 0) {
					uint16_t attempts;

					--g_players[playerIdx].mfd.menuItem;
					if (g_players[playerIdx].mfd.menuItem > maxItem) {
						g_players[playerIdx].mfd.menuItem = (uint8_t)maxItem;
					}
					attempts = 0;
					while (!Mfd_IsCommandMenuItemAvailable((uint16_t)playerIdx,
														   g_players[playerIdx].mfd.menuRow,
														   g_players[playerIdx].mfd.menuItem) &&
						   attempts < maxItem) {
						--g_players[playerIdx].mfd.menuItem;
						++attempts;
						if (g_players[playerIdx].mfd.menuItem > maxItem) {
							g_players[playerIdx].mfd.menuItem = (uint8_t)maxItem;
						}
					}
				}
			}
			break;
		case KEY_DOWN:
			if (g_players[playerIdx].hudEnabled &&
				g_players[playerIdx].mfd.page[g_players[playerIdx].mfd.activeIndex] == 6) {
				unsigned int maxItem;

				if (g_players[playerIdx].mfd.menuRow == 0) {
					maxItem = g_players[playerIdx].mfdCommandMenuItemCount[0] - 1;
				} else if (g_players[playerIdx].mfd.menuRow <= 8) {
					maxItem = g_players[playerIdx].mfdCommandMenuItemCount[g_players[playerIdx].mfd.menuRow];
				} else {
					maxItem = g_mfdCommandSubMenuItemCount[g_players[playerIdx].mfd.menuRow / 10];
				}
				if (maxItem != 0) {
					uint16_t attempts;

					++g_players[playerIdx].mfd.menuItem;
					if (g_players[playerIdx].mfd.menuItem > maxItem) {
						g_players[playerIdx].mfd.menuItem = 0;
					}
					attempts = 0;
					while (!Mfd_IsCommandMenuItemAvailable((uint16_t)playerIdx,
														   g_players[playerIdx].mfd.menuRow,
														   g_players[playerIdx].mfd.menuItem) &&
						   attempts < maxItem) {
						++g_players[playerIdx].mfd.menuItem;
						++attempts;
						if (g_players[playerIdx].mfd.menuItem > maxItem) {
							g_players[playerIdx].mfd.menuItem = 0;
						}
					}
				}
			}
			break;
		case KEY_PAD_ENTER:
			if (g_players[playerIdx].mfd.page[g_players[playerIdx].mfd.activeIndex] == 6) {
				if (g_players[playerIdx].mfd.menuRow == 0 &&
					Mfd_IsCommandMenuItemAvailable((uint16_t)playerIdx, 0,
												   g_players[playerIdx].mfd.menuItem)) {
					++g_players[playerIdx].mfd.menuItem;
				}
				Mfd_SelectCommandMenuItem((int)playerIdx);
			}
			break;
		case KEY_1:
		case KEY_2:
		case KEY_3:
		case KEY_4:
		case KEY_5:
		case KEY_6:
		case KEY_7:
		case KEY_9:
			if (g_players[playerIdx].hudEnabled &&
				((g_players[playerIdx].mfd.enabled[1] == 1 && g_players[playerIdx].mfd.page[1] == 6) ||
				 (g_players[playerIdx].mfd.enabled[2] == 1 && g_players[playerIdx].mfd.page[2] == 6))) {
				int item = g_currentActionKey - KEY_0;
				uint8_t menuRow = g_players[playerIdx].mfd.menuRow;

				if (menuRow <= 8) {
					if ((unsigned int)item > g_players[playerIdx].mfdCommandMenuItemCount[menuRow]) {
						break;
					}
				} else if ((unsigned int)item > (unsigned int)g_mfdCommandSubMenuItemCount[menuRow / 10]) {
					break;
				}
				if (g_players[playerIdx].mfd.menuRow == 0) {
					if (item <= 6) {
						if (g_players[playerIdx]
								.mfd.commandMenu.targetSlotValid[g_currentActionKey - KEY_0] != 1) {
							break;
						}
					} else if (item == 7) {
						if (g_players[playerIdx].mfd.commandMenu.commandableTargetCount < 2) {
							break;
						}
					} else if (item == 9) {
						if (!g_players[playerIdx].mfd.reinforcementCommandAvailable) {
							break;
						}
					}
				}
				g_players[playerIdx].mfd.menuItem = (uint8_t)(g_currentActionKey - KEY_0);
				Mfd_SelectCommandMenuItem((int)playerIdx);
			}
			break;
		case KEY_0:
			if ((g_players[playerIdx].mfd.enabled[1] == 1 && g_players[playerIdx].mfd.page[1] == 6) ||
				(g_players[playerIdx].mfd.enabled[2] == 1 && g_players[playerIdx].mfd.page[2] == 6)) {
				g_players[playerIdx].mfd.menuRow = 0;
				g_players[playerIdx].mfd.menuItem = 0;
				g_players[playerIdx].mfd.commandMenu.selectedTargetSlot = 0;
			}
			break;
		case KEY_SHIFT_1:
		case KEY_SHIFT_2:
		case KEY_SHIFT_3:
		case KEY_SHIFT_4: {
			uint16_t i;

			switch (g_currentActionKey) {
				case KEY_SHIFT_1:
					tauntIndex = 0;
					break;
				case KEY_SHIFT_2:
					tauntIndex = 1;
					break;
				case KEY_SHIFT_3:
					tauntIndex = 2;
					break;
				case KEY_SHIFT_4:
					tauntIndex = 3;
					break;
			}
			msg_addMessagePtr(0, NetSession_GetPlayerName((int)playerIdx));
			msg_addMessagePtr(1, &g_playerTauntText[playerIdx][tauntIndex * 70]);
			for (i = 0; i < 8; ++i) {
				if (g_players[i].connectedFlag) {
					g_msgSenderIff = 3;
					msg_emitInFlightMessage(MSG_PLAYER_MESSAGE, i);
				}
			}
			msg_emitInFlightMessage(MSG_MESSAGE_SENT, (int)playerIdx);
			break;
		}
		case KEY_T:
			if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
				Player_SetTarget(
					Player_CycleTargetAnyIFF(g_players[playerIdx].currentTargetObjectIdx, 1, (int)playerIdx),
					playerIdx);
			} else {
				Player_SetTarget(
					Player_CycleTargetAnyIFF(g_players[playerIdx].targetCycleStart, 1, (int)playerIdx),
					playerIdx);
			}
			break;
		case KEY_Y:
			if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
				Player_SetTarget(
					Player_CycleTargetAnyIFF(g_players[playerIdx].currentTargetObjectIdx, -1, (int)playerIdx),
					playerIdx);
			} else {
				Player_SetTarget(
					Player_CycleTargetAnyIFF(g_players[playerIdx].targetCycleStart, -1, (int)playerIdx),
					playerIdx);
			}
			break;
		case KEY_NEXT_PLAYER_CRAFT: {
			uint16_t candidate = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;
			uint16_t target = 0xffffu;
			uint16_t remaining = (uint16_t)(g_activeRegionCraftObjectSlotEnd - g_activeRegionObjectSlotStart);

			while (remaining-- != 0) {
				++candidate;
				if (candidate >= g_activeRegionCraftObjectSlotEnd) {
					candidate = (uint16_t)g_activeRegionObjectSlotStart;
				}
				if (candidate < g_activeRegionObjectSlotStart) {
					candidate = (uint16_t)g_activeRegionObjectSlotStart;
				}
				if (g_objectTable[candidate].objectType == OBJ_None ||
					g_objectTable[candidate].playerOwnerIdx == -1 ||
					g_objectTable[candidate].playerOwnerIdx == (int)playerIdx ||
					g_objectTable[candidate].genusId == GENUS_Explosion) {
					continue;
				}
				/* A craft that uses its decoy beam can't be targeted. */
				if (Object_HasActiveDecoyBeam(candidate)) {
					continue;
				}
				if (g_objectTable[candidate].regionIdx != g_players[playerIdx].regionIndex) {
					continue;
				}
				if (!g_flightLocatePlayersEnabled) {
					int playerTeam = (uint16_t)g_players[playerIdx].playerIff;
					int team = g_objectTable[candidate].mobj != NULL
								   ? g_objectTable[candidate].mobj->team
								   : g_missionFlightGroups[g_objectTable[candidate].flightGroupIdx].fg.team;

					if (team != playerTeam && !g_missionTeams[playerTeam].allies[team]) {
						continue;
					}
				}
				if (g_objectTable[candidate].mobj->state == 0) {
					g_curCraft = g_objectTable[candidate].mobj->pCraft;
					if (g_curCraft->craftState == CRAFT_STATE_DYING ||
						g_curCraft->craftState == CRAFT_STATE_DESTROYED ||
						g_curCraft->craftState == CRAFT_STATE_IN_HYPERSPACE) {
						continue;
					}
				}
				target = candidate;
				break;
			}
			if (target != 0xffffu) {
				Player_SetTarget(target, playerIdx);
			} else if (!g_flightLocatePlayersEnabled) {
				msg_emitInFlightMessage(MSG_NO_PLAYER_LOCATING, (int)playerIdx);
			}
			break;
		}
		case KEY_P:
			if (g_flightLocatePlayersEnabled) {
				uint16_t candidate = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;
				uint32_t bestDistance = 0xffffffffu;
				uint16_t target = 0xffffu;
				uint16_t remaining =
					(uint16_t)(g_activeRegionCraftObjectSlotEnd - g_activeRegionObjectSlotStart);

				while (remaining-- != 0) {
					int playerTeam;
					int team;

					++candidate;
					if (candidate >= g_activeRegionCraftObjectSlotEnd) {
						candidate = (uint16_t)g_activeRegionObjectSlotStart;
					}
					if (candidate < g_activeRegionObjectSlotStart) {
						candidate = (uint16_t)g_activeRegionObjectSlotStart;
					}
					if (g_objectTable[candidate].objectType == OBJ_None ||
						g_objectTable[candidate].playerOwnerIdx == -1 ||
						g_objectTable[candidate].playerOwnerIdx == (int)playerIdx ||
						g_objectTable[candidate].genusId == GENUS_Explosion ||
						g_objectTable[candidate].regionIdx != g_players[playerIdx].regionIndex) {
						continue;
					}
					playerTeam = (uint16_t)g_players[playerIdx].playerIff;
					team = g_objectTable[candidate].mobj != NULL
							   ? g_objectTable[candidate].mobj->team
							   : g_missionFlightGroups[g_objectTable[candidate].flightGroupIdx].fg.team;
					if (team == playerTeam || g_missionTeams[playerTeam].allies[team]) {
						continue;
					}
					if (Object_HasActiveDecoyBeam(candidate)) {
						continue;
					}
					if (g_objectTable[candidate].mobj->state == 0) {
						g_curCraft = g_objectTable[candidate].mobj->pCraft;
						if (g_curCraft->craftState == CRAFT_STATE_DYING ||
							g_curCraft->craftState == CRAFT_STATE_DESTROYED ||
							g_curCraft->craftState == CRAFT_STATE_IN_HYPERSPACE) {
							continue;
						}
					}
					if (g_players[playerIdx].objectIndex == 0xffff) {
						Mission_ResolveObjectOrMissionPointWorldLoc(candidate, 0, 0, 0);
						trig2_ctop(worldlocx - g_players[playerIdx].viewState.savedTargetX,
								   worldlocy - g_players[playerIdx].viewState.savedTargetY,
								   worldlocz - g_players[playerIdx].viewState.savedTargetZ);
					} else {
						pai_ObjectRefDirectionToObjectRef((unsigned int)g_players[playerIdx].objectIndex,
														  candidate);
					}
					if ((uint32_t)trig2_polardistance < bestDistance) {
						bestDistance = (uint32_t)trig2_polardistance;
						target = candidate;
					}
				}
				Player_SetTarget(target, playerIdx);
			}
			break;
		case KEY_U: {
			uint16_t candidate;
			uint16_t target = 0xffffu;
			uint16_t bestFramesAlive = 0xffffu;

			for (candidate = (uint16_t)g_activeRegionObjectSlotStart;
				 candidate < g_activeRegionCraftObjectSlotEnd; ++candidate) {
				if (g_objectTable[candidate].objectType != OBJ_None &&
					candidate != g_players[playerIdx].objectIndex &&
					g_objectTable[candidate].genusId != GENUS_Explosion &&
					g_objectTable[candidate].mobj->pCraft->leader_obj_idx == -1 &&
					(g_objectTable[candidate].mobj->pCraft->craftState == CRAFT_STATE_NORMAL ||
					 g_objectTable[candidate].mobj->pCraft->craftState == CRAFT_STATE_2 ||
					 g_objectTable[candidate].mobj->pCraft->craftState == CRAFT_STATE_LEAVING_HYPERSPACE) &&
					!Object_HasActiveDecoyBeam(candidate) &&
					g_objectTable[candidate].mobj->framesAlive < bestFramesAlive) {
					bestFramesAlive = g_objectTable[candidate].mobj->framesAlive;
					target = candidate;
				}
			}
			Player_SetTarget(target, playerIdx);
			break;
		}
		case KEY_R:
			Player_SetTarget((uint16_t)Player_FindNearestEnemyFighter((int)playerIdx, 0xffff), playerIdx);
			break;
		case KEY_E:
			if (g_players[playerIdx].objectIndex != 0xffff) {
				uint16_t candidate = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;
				uint16_t target = 0xffffu;
				int16_t remaining =
					(int16_t)(g_activeRegionCraftObjectSlotEnd - g_activeRegionObjectSlotStart);

				while (remaining-- != 0) {
					CraftData* candidateCraft;

					++candidate;
					if (candidate >= g_activeRegionCraftObjectSlotEnd) {
						candidate = (uint16_t)g_activeRegionObjectSlotStart;
					}
					if (candidate < g_activeRegionObjectSlotStart) {
						candidate = (uint16_t)g_activeRegionObjectSlotStart;
					}
					if (g_objectTable[candidate].objectType == OBJ_None || candidate == objIdx ||
						g_objectTable[candidate].genusId == GENUS_Explosion) {
						continue;
					}
					candidateCraft = g_objectTable[candidate].mobj->pCraft;
					if (candidateCraft->workingSubsystems == 0 ||
						candidateCraft->craftState != CRAFT_STATE_NORMAL ||
						Object_HasActiveDecoyBeam(candidate)) {
						continue;
					}
					if (g_objectTable[candidate].playerOwnerIdx == -1) {
						AiController* ai = pai_GetEffectiveAIController(candidateCraft);

						if (ai->targetObjIdx == objIdx &&
							(ai->maneuverMode == 12 || ai->maneuverMode == 23)) {
							target = candidate;
						} else {
							unsigned int slot;

							for (slot = 0; slot < candidateCraft->laserSlotCount; ++slot) {
								if (candidateCraft->warheadData[slot].weaponType == 4 &&
									(uint16_t)candidateCraft->warheadData[slot].turretTargetObjIdx ==
										objIdx) {
									target = candidate;
									break;
								}
							}
						}
						if (target != 0xffffu) {
							break;
						}
					} else if (craft->lastAttackerObjIdx == candidate &&
							   (uint16_t)Mission_GameTimeToSeconds(g_missionElapsedClock.hours,
																   g_missionElapsedClock.minutes,
																   g_missionElapsedClock.seconds) -
									   craft->lastHitTimestamp <
								   5) {
						target = candidate;
						break;
					} else if ((uint16_t)g_players[g_objectTable[candidate].playerOwnerIdx]
								   .currentTargetObjectIdx == objIdx) {
						int playerTeam = (uint16_t)g_players[playerIdx].playerIff;
						int team =
							g_objectTable[candidate].mobj != NULL
								? g_objectTable[candidate].mobj->team
								: g_missionFlightGroups[g_objectTable[candidate].flightGroupIdx].fg.team;

						if (team != playerTeam && !g_missionTeams[playerTeam].allies[team]) {
							target = candidate;
							break;
						}
					}
				}
				Player_SetTarget(target, playerIdx);
			}
			break;
		case KEY_I: {
			uint16_t candidate;
			uint32_t bestDistance = 0xffffffffu;
			uint16_t target = 0xffffu;

			for (candidate = (uint16_t)g_projectileObjectSlotStart; candidate < g_projectileObjectSlotEnd;
				 ++candidate) {
				if (g_objectTable[candidate].objectType != OBJ_None &&
					(g_objectTable[candidate].genusId == GENUS_PlayerProjectile ||
					 g_objectTable[candidate].genusId == GENUS_NpcProjectile) &&
					g_projectileWarheadClassByType[g_objectTable[candidate].objectType - OBJ_LaserRebel] &&
					g_objectTable[candidate].mobj->pWarheadGuidance != NULL &&
					g_objectTable[candidate].mobj->pWarheadGuidance->targetObjIdx ==
						g_players[playerIdx].objectIndex) {
					pai_ObjectRefDirectionToObjectRef((unsigned int)g_players[playerIdx].objectIndex,
													  candidate);
					if ((uint32_t)trig2_polardistance < bestDistance) {
						bestDistance = (uint32_t)trig2_polardistance;
						target = candidate;
					}
				}
			}
			if (target == 0xffffu) {
				for (candidate = (uint16_t)g_projectileObjectSlotStart; candidate < g_projectileObjectSlotEnd;
					 ++candidate) {
					if (g_objectTable[candidate].objectType != OBJ_None &&
						(g_objectTable[candidate].genusId == GENUS_PlayerProjectile ||
						 g_objectTable[candidate].genusId == GENUS_NpcProjectile) &&
						g_projectileWarheadClassByType[g_objectTable[candidate].objectType -
													   OBJ_LaserRebel] &&
						g_objectTable[candidate].mobj->pWarheadGuidance != NULL) {
						uint16_t targetObjIdx = g_objectTable[candidate].mobj->pWarheadGuidance->targetObjIdx;

						if (targetObjIdx != 0xffffu && g_objectTable[targetObjIdx].mobj != NULL &&
							g_objectTable[targetObjIdx].mobj->state == 0) {
							int team = g_objectTable[targetObjIdx].mobj->team;
							int playerTeam = (uint16_t)g_players[playerIdx].playerIff;

							if (playerTeam == team || g_missionTeams[team].allies[playerTeam] == 1) {
								pai_ObjectRefDirectionToObjectRef(
									(unsigned int)g_players[playerIdx].objectIndex, candidate);
								if ((uint32_t)trig2_polardistance < bestDistance) {
									bestDistance = (uint32_t)trig2_polardistance;
									target = candidate;
								}
							}
						}
					}
				}
			}
			Player_SetTarget(target, playerIdx);
			break;
		}
		case KEY_A:
			Player_SetTarget(
				Player_FindAttackerOfTarget((uint16_t)g_players[playerIdx].currentTargetObjectIdx,
											(int16_t)g_players[playerIdx].objectIndex),
				playerIdx);
			break;
		case KEY_F1:
			if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
				Player_SetTarget(
					Player_CycleTarget(g_players[playerIdx].currentTargetObjectIdx, 1, (int)playerIdx, 2, 5),
					playerIdx);
			} else {
				Player_SetTarget(
					Player_CycleTarget(g_players[playerIdx].targetCycleStart, 1, (int)playerIdx, 2, 5),
					playerIdx);
			}
			break;
		case KEY_SHIFT_F1:
			if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
				Player_SetTarget(
					Player_CycleTarget(g_players[playerIdx].currentTargetObjectIdx, -1, (int)playerIdx, 2, 5),
					playerIdx);
			} else {
				Player_SetTarget(
					Player_CycleTarget(g_players[playerIdx].targetCycleStart, -1, (int)playerIdx, 2, 5),
					playerIdx);
			}
			break;
		case KEY_F2:
			if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
				Player_SetTarget(
					Player_CycleTarget(g_players[playerIdx].currentTargetObjectIdx, 1, (int)playerIdx, 5, 5),
					playerIdx);
			} else {
				Player_SetTarget(
					Player_CycleTarget(g_players[playerIdx].targetCycleStart, 1, (int)playerIdx, 5, 5),
					playerIdx);
			}
			break;
		case KEY_SHIFT_F2:
			if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
				Player_SetTarget(
					Player_CycleTarget(g_players[playerIdx].currentTargetObjectIdx, -1, (int)playerIdx, 5, 5),
					playerIdx);
			} else {
				Player_SetTarget(
					Player_CycleTarget(g_players[playerIdx].targetCycleStart, -1, (int)playerIdx, 5, 5),
					playerIdx);
			}
			break;
		case KEY_F3:
			if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
				Player_SetTarget(
					Player_CycleTarget(g_players[playerIdx].currentTargetObjectIdx, 1, (int)playerIdx, 3, 5),
					playerIdx);
			} else {
				Player_SetTarget(
					Player_CycleTarget(g_players[playerIdx].targetCycleStart, 1, (int)playerIdx, 3, 5),
					playerIdx);
			}
			break;
		case KEY_F4:
		case KEY_SHIFT_F3:
			if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
				Player_SetTarget(
					Player_CycleTarget(g_players[playerIdx].currentTargetObjectIdx, -1, (int)playerIdx, 3, 5),
					playerIdx);
			} else {
				Player_SetTarget(
					Player_CycleTarget(g_players[playerIdx].targetCycleStart, -1, (int)playerIdx, 3, 5),
					playerIdx);
			}
			break;
		case KEY_O:
			if (g_provingGroundsModeActive) {
				Yard_TargetCurrentObjective(playerIdx);
#ifdef XWA_MODERN
				/* A mission can make the O key target craft of some flight
				   groups. */
			} else if (XwaMissionSettings_TargetKey((int)playerIdx)) {
#endif
			} else {
				uint16_t target = (uint16_t)Player_FindNearestObjective(0, (int)playerIdx);

				if (target != 0xffffu) {
					Player_SetTarget(target, playerIdx);
				} else {
					target = (uint16_t)Player_FindNearestObjective(2, (int)playerIdx);
					if (target != 0xffffu) {
						Player_SetTarget(target, playerIdx);
					}
				}
			}
			break;
		case KEY_F5:
		case KEY_F6:
		case KEY_F7: {
			uint16_t target = (uint16_t)g_players[playerIdx].targetPresetSlot[g_currentActionKey - KEY_F5];

			if (target != 0xffffu && g_objectTable[target].objectType != OBJ_None &&
				!Object_HasActiveDecoyBeam(target)) {
				Player_SetTarget(target, playerIdx);
			}
			break;
		}
		case KEY_SHIFT_F5:
		case KEY_SHIFT_F6:
		case KEY_SHIFT_F7:
			if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
				g_players[playerIdx].targetPresetSlot[g_currentActionKey - KEY_SHIFT_F5] =
					g_players[playerIdx].currentTargetObjectIdx;
				fsfx_PlaySound(75, 0xffffu, playerIdx);
			} else {
				fsfx_PlaySound(68, 0xffffu, playerIdx);
			}
			break;
		case KEY_ALT_C:
			g_players[playerIdx].currentTargetObjectIdx = 0xffffu;
			break;
		case KEY_SHIFT_H:
			if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_DEATH_STAR) {
				break;
			}
			if (!g_players[playerIdx].mapCameraState &&
				(craft == NULL || (craft->workingSubsystems & 0x200) == 0)) {
				g_msgArgTable[0] = MSG_COMMUNICATIONS;
				g_msgArgTable[1] = MSG_DAMAGED;
				msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
			} else if (Player_CanRadioCommandCraft((uint16_t)g_players[playerIdx].currentTargetObjectIdx,
												   (int)playerIdx)) {
				uint16_t target = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;
				AiController* ai;

				g_curCraft = g_objectTable[target].mobj->pCraft;
				ai = pai_GetEffectiveAIController(g_curCraft);
				if (strcmp(g_planTable[ai->pendingPlanId].name, "flyhomeevadepln") &&
					strcmp(g_planTable[ai->pendingPlanId].name, "starshipintohyperpln")) {
					if (!g_curCraft->aiFlight.missionAbortedFlag) {
						++g_missionFgStats[g_objectTable[target].flightGroupIdx].outcomeCount[21];
						if (g_missionFlightGroups[g_objectTable[target].flightGroupIdx]
								.fg.specialCargoCraft == g_curCraft->waveNumber) {
							g_missionFgStats[g_objectTable[target].flightGroupIdx].specialCargoOutcome[21] =
								1;
						}
					}
					g_curCraft->aiFlight.missionAbortedFlag = 1;
					if (g_objectTable[target].genusId == GENUS_Starship) {
						ai->pendingPlanId = (uint8_t)pai_findplanbyname("starshipintohyperpln");
					} else {
						ai->pendingPlanId = (uint8_t)pai_findplanbyname("flyhomeevadepln");
					}
					pai_setupcraftcontext(target);
					pai_ApplyPendingPlanTargetAndManeuver(target);
				}
				msg_radioMessage(target, g_curCraft, MSG_ACK_HEAD_HOME, 3, 0);
			}
			break;
		case KEY_SHIFT_W:
			if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_DEATH_STAR) {
				break;
			}
			if (!g_players[playerIdx].mapCameraState &&
				(craft == NULL || (craft->workingSubsystems & 0x200) == 0)) {
				g_msgArgTable[0] = MSG_COMMUNICATIONS;
				g_msgArgTable[1] = MSG_DAMAGED;
				msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
			} else if (Player_CanRadioCommandCraft((uint16_t)g_players[playerIdx].currentTargetObjectIdx,
												   (int)playerIdx)) {
				AiController* ai;

				g_curCraft =
					g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].mobj->pCraft;
				ai = pai_GetEffectiveAIController(g_curCraft);
				if (strcmp(g_planTable[ai->pendingPlanId].name, "craftwaitforgopln") &&
					strcmp(g_planTable[ai->pendingPlanId].name, "intohyperspacepln") &&
					strcmp(g_planTable[ai->pendingPlanId].name, "outofhyperspacepln")) {
					unsigned int slot;

					ai->savedPlanId = ai->pendingPlanId;
					if (g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].genusId ==
						GENUS_Starship) {
						ai->pendingPlanId = (uint8_t)pai_findplanbyname("starshipwaitforgopln");
					} else {
						ai->pendingPlanId = (uint8_t)pai_findplanbyname("craftwaitforgopln");
					}
					pai_setupcraftcontext((uint16_t)g_players[playerIdx].currentTargetObjectIdx);
					pai_ApplyPendingPlanTargetAndManeuver(
						(uint16_t)g_players[playerIdx].currentTargetObjectIdx);
					for (slot = 0; slot < g_curCraft->laserSlotCount; ++slot) {
						if (g_curCraft->warheadData[slot].weaponType >= 4) {
							g_curCraft->warheadData[slot].turretTargetObjIdx = -1;
						}
					}
					msg_radioMessage((uint16_t)g_players[playerIdx].currentTargetObjectIdx, g_curCraft,
									 MSG_ACK_WAITING, 4, 0);
				}
			} else {
				uint16_t i;

				for (i = 0; i < 8; ++i) {
					if (g_players[i].objectIndex == (uint16_t)g_players[playerIdx].currentTargetObjectIdx) {
						if (g_players[playerIdx].playerIff == g_players[i].playerIff) {
							g_players[i].pendingActionId = 7;
							g_players[i].pendingActionIssuerPlayerIdx = (int16_t)playerIdx;
							g_players[i].pendingActionTimer = 1416;
							if (i == g_localPlayer) {
								fsfx_PlaySound(127, 0xffffu, (unsigned int)g_localPlayer);
								msg_addMessagePtr(0, NetSession_GetPlayerName((int)playerIdx));
								msg_emitInFlightMessage(MSG_WAIT_FOR_ORDERS, g_localPlayer);
							}
						} else {
							g_msgSenderIff = g_players[playerIdx].iff;
							msg_emitInFlightMessage(MSG_NO_COMMLINK, (int)playerIdx);
						}
					}
				}
			}
			break;
		case KEY_SHIFT_G:
			if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_DEATH_STAR) {
				break;
			}
			if (!g_players[playerIdx].mapCameraState &&
				(craft == NULL || (craft->workingSubsystems & 0x200) == 0)) {
				g_msgArgTable[0] = MSG_COMMUNICATIONS;
				g_msgArgTable[1] = MSG_DAMAGED;
				msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
			} else if (Player_CanRadioCommandCraft((uint16_t)g_players[playerIdx].currentTargetObjectIdx,
												   (int)playerIdx)) {
				AiController* ai;

				g_curCraft =
					g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].mobj->pCraft;
				ai = pai_GetEffectiveAIController(g_curCraft);
				if (!strcmp(g_planTable[ai->pendingPlanId].name, "craftwaitforgopln")) {
					ai->pendingPlanId = ai->savedPlanId;
					pai_setupcraftcontext((uint16_t)g_players[playerIdx].currentTargetObjectIdx);
					pai_ApplyPendingPlanTargetAndManeuver(
						(uint16_t)g_players[playerIdx].currentTargetObjectIdx);
					msg_radioMessage((uint16_t)g_players[playerIdx].currentTargetObjectIdx, g_curCraft,
									 MSG_ACK_GOING, 5, 0);
				}
			} else {
				uint16_t i;

				for (i = 0; i < 8; ++i) {
					if (g_players[i].objectIndex == (uint16_t)g_players[playerIdx].currentTargetObjectIdx) {
						if (g_players[playerIdx].playerIff == g_players[i].playerIff) {
							g_players[i].pendingActionId = 8;
							g_players[i].pendingActionIssuerPlayerIdx = (int16_t)playerIdx;
							g_players[i].pendingActionTimer = 1416;
							if (i == g_localPlayer) {
								fsfx_PlaySound(127, 0xffffu, (unsigned int)g_localPlayer);
								msg_addMessagePtr(0, NetSession_GetPlayerName((int)playerIdx));
								msg_emitInFlightMessage(MSG_GO_AHEAD, g_localPlayer);
							}
						} else {
							g_msgSenderIff = g_players[playerIdx].iff;
							msg_emitInFlightMessage(MSG_NO_COMMLINK, (int)playerIdx);
						}
					}
				}
			}
			break;
		case KEY_SHIFT_E:
			if (g_missionHeader.body.missionType != XWA_MISSION_TYPE_DEATH_STAR) {
				Player_HandleEvadeCommand((int)playerIdx, 0xffff);
			}
			break;
		case KEY_SHIFT_A:
			if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_DEATH_STAR) {
				break;
			}
			if (!g_players[playerIdx].mapCameraState &&
				(craft == NULL || (craft->workingSubsystems & 0x200) == 0)) {
				g_msgArgTable[0] = MSG_COMMUNICATIONS;
				g_msgArgTable[1] = MSG_DAMAGED;
				msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
			} else if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
				uint16_t i;

				if (craft != NULL && g_players[playerIdx].currentTargetObjectIdx ==
										 (uint16_t)craft->playerCommandAvoidTargetObjIdx) {
					craft->playerCommandAvoidTargetObjIdx = -1;
				}
				Player_IssueAiWingmanTargetOrder((uint16_t)g_players[playerIdx].currentTargetObjectIdx,
												 0xffffu, MSG_ACK_USING_TARGET, 6, (int)playerIdx);
				for (i = 0; i < 8; ++i) {
					if (i != playerIdx && g_players[i].connectedFlag == 1 &&
						g_players[i].playerIff == g_players[playerIdx].playerIff &&
						g_players[i].objectIndex != 0xffff &&
						(uint16_t)g_players[playerIdx].currentTargetObjectIdx != g_players[i].objectIndex &&
						!g_players[i].pendingActionId &&
						g_objectTable[g_players[i].objectIndex].mobj->pCraft != NULL &&
						(g_objectTable[g_players[i].objectIndex].mobj->pCraft->workingSubsystems & 0x200)) {
						g_players[i].pendingActionId = 1;
						g_players[i].pendingActionParam = g_players[playerIdx].currentTargetObjectIdx;
						g_players[i].pendingActionIssuerPlayerIdx = (int16_t)playerIdx;
						g_players[i].pendingActionTimer = 1416;
						if (i == (unsigned int)g_localPlayer) {
							fsfx_PlaySound(127, 0xffffu, (unsigned int)g_localPlayer);
							msg_addMessagePtr(0, NetSession_GetPlayerName((int)playerIdx));
							msg_emitInFlightMessage(MSG_USE_MY_TARGET, g_localPlayer);
						}
					}
				}
			}
			break;
		case KEY_SHIFT_I:
			if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_DEATH_STAR) {
				break;
			}
			if (!g_players[playerIdx].mapCameraState &&
				(craft == NULL || (craft->workingSubsystems & 0x200) == 0)) {
				g_msgArgTable[0] = MSG_COMMUNICATIONS;
				g_msgArgTable[1] = MSG_DAMAGED;
				msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
			} else if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
				uint16_t i;

				if (craft != NULL) {
					craft->playerCommandAvoidTargetObjIdx = g_players[playerIdx].currentTargetObjectIdx;
				}
				Player_IssueAiWingmanTargetOrder((uint16_t)g_players[playerIdx].currentTargetObjectIdx,
												 0xffffu, MSG_ACK_IGNORE_TARGET, (GameRand2() & 1) + 7,
												 (int)playerIdx);
				for (i = 0; i < 8; ++i) {
					if (i != playerIdx && g_players[i].connectedFlag == 1 &&
						g_players[i].playerIff == g_players[playerIdx].playerIff &&
						g_players[i].objectIndex != 0xffff &&
						g_players[i].currentTargetObjectIdx == g_players[playerIdx].currentTargetObjectIdx &&
						(uint16_t)g_players[i].currentTargetObjectIdx != g_players[i].objectIndex &&
						!g_players[i].pendingActionId &&
						g_objectTable[g_players[i].objectIndex].mobj->pCraft != NULL &&
						(g_objectTable[g_players[i].objectIndex].mobj->pCraft->workingSubsystems & 0x200)) {
						g_players[i].pendingActionId = 4;
						g_players[i].pendingActionParam = g_players[playerIdx].currentTargetObjectIdx;
						g_players[i].pendingActionIssuerPlayerIdx = (int16_t)playerIdx;
						g_players[i].pendingActionTimer = 1416;
						if (i == (unsigned int)g_localPlayer) {
							fsfx_PlaySound(127, 0xffffu, (unsigned int)g_localPlayer);
							msg_addMessagePtr(0, NetSession_GetPlayerName((int)playerIdx));
							msg_emitInFlightMessage(MSG_IGNORE_MY_TARGET, g_localPlayer);
						}
					}
				}
			}
			break;
		case KEY_SHIFT_U:
			Player_HandleReportInCommand((int)playerIdx, 0xffff);
			break;
		case KEY_SHIFT_S:
			if (!g_players[playerIdx].mapCameraState &&
				(craft == NULL || (craft->workingSubsystems & 0x200) == 0)) {
				g_msgArgTable[0] = MSG_COMMUNICATIONS;
				g_msgArgTable[1] = MSG_DAMAGED;
				msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
			} else if (!g_players[playerIdx].pendingActionId) {
				uint16_t fgIdx;
				uint8_t reinforcementsExist = 0;

				for (fgIdx = 0; fgIdx < (int16_t)g_missionHeader.numFlightGroups; ++fgIdx) {
					if (g_missionFgStats[fgIdx].arrivalEnabled) {
						if ((g_missionFlightGroups[fgIdx].fg.arrival[0].triggers[0].condition == 20 &&
							 g_missionFlightGroups[fgIdx].fg.arrival[0].triggers[0].variable ==
								 g_players[playerIdx].playerIff) ||
							(g_missionFlightGroups[fgIdx].fg.arrival[0].triggers[1].condition == 20 &&
							 g_missionFlightGroups[fgIdx].fg.arrival[0].triggers[1].variable ==
								 g_players[playerIdx].playerIff)) {
							reinforcementsExist = 1;
						}
						if ((g_missionFlightGroups[fgIdx].fg.arrival[1].triggers[0].condition == 20 &&
							 g_missionFlightGroups[fgIdx].fg.arrival[1].triggers[0].variable ==
								 g_players[playerIdx].playerIff) ||
							(g_missionFlightGroups[fgIdx].fg.arrival[1].triggers[1].condition == 20 &&
							 g_missionFlightGroups[fgIdx].fg.arrival[1].triggers[1].variable ==
								 g_players[playerIdx].playerIff)) {
							reinforcementsExist = 1;
						}
					}
				}
				g_msgSenderIff = g_players[playerIdx].iff;
				if (!reinforcementsExist) {
					if (g_players[playerIdx].iff == g_players[g_localPlayer].iff) {
						msg_emitInFlightMessage(MSG_NO_REINFORCE, (int)playerIdx);
						fsfx_SpeakTacticalOfficerEvent(15, 175, 0xffffu, 0xffffu);
					}
				} else if (!g_missionFlightRuntimeState
								.teamReinforcementCalled[(uint16_t)g_players[playerIdx].playerIff]) {
					if (g_players[playerIdx].iff == g_players[g_localPlayer].iff) {
						msg_emitInFlightMessage(MSG_REINFORCE_CONFIRM, (int)playerIdx);
					}
					g_players[playerIdx].pendingActionId = 3;
					g_players[playerIdx].pendingActionTimer = 1888;
				} else {
					if (g_players[playerIdx].iff == g_players[g_localPlayer].iff) {
						msg_emitInFlightMessage(MSG_NOMORE_REINFORCE, (int)playerIdx);
						fsfx_SpeakTacticalOfficerEvent(15, 177, 0xffffu, 0xffffu);
					}
				}
			}
			break;
		case KEY_SLASH:
		case KEY_PAD_SLASH:
			if (!g_flightSimSideEffectsSuppressed && !g_players[playerIdx].mapCameraState) {
				if (g_players[playerIdx].viewState.cameraFocusObjIdx == g_players[playerIdx].objectIndex) {
					Player_StepExtView((int)playerIdx);
				}
				if (!g_players[playerIdx].mapCameraState &&
					g_players[playerIdx].viewState.cameraFocusObjIdx == g_players[playerIdx].objectIndex) {
					if (g_players[playerIdx].viewState.externalCameraActive) {
						Hud_SetHudEnabled((int)playerIdx, 0);
					} else if (g_players[playerIdx].savedHudEnabled) {
						Hud_SetHudEnabled((int)playerIdx, 1);
					}
				}
			}
			break;
		case KEY_ALT_J:
			if (!g_flightSimSideEffectsSuppressed && g_players[playerIdx].viewState.externalCameraActive) {
				if (g_players[playerIdx].viewState.transitionTimer) {
					g_players[playerIdx].viewState.transitionTimer = 0;
				} else {
					FlightView_FinishCameraFocusTransition((int)playerIdx, 5);
				}
			}
			break;
		case KEY_ALT_U:
			if (!g_flightSimSideEffectsSuppressed && !g_players[playerIdx].mapCameraState) {
				if (g_players[playerIdx].viewState.cameraFocusObjIdx != g_players[playerIdx].objectIndex) {
					g_players[playerIdx].viewState.cameraFocusObjIdx = g_players[playerIdx].objectIndex;
					Player_StepExtView((int)playerIdx);
					if (g_players[playerIdx].viewState.externalCameraActive) {
						Hud_SetHudEnabled((int)playerIdx, 0);
					} else if (g_players[playerIdx].savedHudEnabled) {
						Hud_SetHudEnabled((int)playerIdx, 1);
					}
				} else {
					if (g_players[playerIdx].currentTargetObjectIdx == 0xffffu) {
						break;
					}
					g_players[playerIdx].viewState.cameraFocusObjIdx =
						(uint16_t)g_players[playerIdx].currentTargetObjectIdx;
					g_players[playerIdx].viewState.cameraDistance =
						4 * g_objectTypes[(uint16_t)
											  g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx]
												  .objectType]
								.maxBoundsExtent;
					if (g_players[playerIdx].viewState.cameraDistance > 0x2000) {
						g_players[playerIdx].viewState.cameraDistance = 0x2000;
					}
					Player_StepExtView((int)playerIdx);
					if (g_players[playerIdx].viewState.externalCameraActive) {
						Hud_SetHudEnabled((int)playerIdx, 0);
					} else if (g_players[playerIdx].savedHudEnabled) {
						Hud_SetHudEnabled((int)playerIdx, 1);
					}
				}
			}
			break;
		case KEY_ALT_N:
			if (!g_flightSimSideEffectsSuppressed && !g_players[playerIdx].mapCameraState) {
				if (g_players[playerIdx].viewState.cameraFocusObjIdx != g_players[playerIdx].objectIndex) {
					g_players[playerIdx].viewState.cameraFocusObjIdx = g_players[playerIdx].objectIndex;
					Player_StepExtView((int)playerIdx);
				} else {
					uint32_t bestFramesAlive = 99999;
					uint32_t candidate = g_regionObjectSlotEnd / (uint32_t)g_missionRegionCount *
											 g_players[playerIdx].regionIndex +
										 g_craftObjectSlotsTotal / (uint32_t)g_missionRegionCount;
					uint32_t candidateEnd =
						candidate + g_projectileObjectSlotsTotal / (uint32_t)g_missionRegionCount;

					for (; candidate < candidateEnd; ++candidate) {
						if (g_objectTable[candidate].objectType != OBJ_None &&
							g_players[playerIdx].objectIndex ==
								(uint16_t)g_objectTable[candidate].mobj->sourceObjIdx &&
							g_objectTable[candidate].mobj->framesAlive <= bestFramesAlive) {
							bestFramesAlive = g_objectTable[candidate].mobj->framesAlive;
							g_players[playerIdx].viewState.cameraFocusObjIdx = (int)candidate;
							g_players[playerIdx].viewState.externalCameraActive = 1;
							g_players[playerIdx].viewState.transitionTimer = 0;
							g_players[playerIdx].viewState.savedHudStateByte =
								g_players[playerIdx].viewState.hudStateLive;
							g_players[playerIdx].viewState.savedHudAimX =
								g_players[playerIdx].viewState.hudAimX;
							g_players[playerIdx].viewState.savedHudAimY =
								g_players[playerIdx].viewState.hudAimY;
							g_players[playerIdx].viewState.cameraDistance =
								4 *
								g_objectTypes
									[(uint16_t)g_objectTable[g_players[playerIdx].viewState.cameraFocusObjIdx]
										 .objectType]
										.maxBoundsExtent;
							if (g_players[playerIdx].viewState.cameraDistance > 0x2000) {
								g_players[playerIdx].viewState.cameraDistance = 0x2000;
							}
						}
					}
					Player_UpdateHudViewForCameraFocus((int)playerIdx);
				}
				if (g_players[playerIdx].viewState.externalCameraActive) {
					Hud_SetHudEnabled((int)playerIdx, 0);
				} else if (g_players[playerIdx].savedHudEnabled) {
					Hud_SetHudEnabled((int)playerIdx, 1);
				}
			}
			break;
		case KEY_HUD_TOGGLE:
			if (!g_players[playerIdx].viewState.externalCameraActive &&
				g_players[playerIdx].hyperspacePhase == PLAYER_HYPERSPACE_PHASE_NONE) {
				Hud_SetHudEnabled((int)playerIdx, g_players[playerIdx].hudEnabled == 0);
				if (!g_players[playerIdx].mapCameraState && !g_inHangarReady) {
					g_players[playerIdx].savedHudEnabled = g_players[playerIdx].hudEnabled;
				}
			}
			break;
		case KEY_STAR:
		case KEY_PAD_STAR:
			if (!g_flightSimSideEffectsSuppressed && !g_replayViewMode) {
				if (g_players[playerIdx].mapCameraState) {
					if (g_players[playerIdx].viewState.cameraFocusObjIdx != 0xffff) {
						g_players[playerIdx].viewState.cameraFocusObjIdx = 0xffff;
					} else {
						Player_StepExtView((int)playerIdx);
					}
				} else if (g_players[playerIdx].viewState.externalCameraActive) {
					g_players[playerIdx].viewState.playerInputBlocked =
						g_players[playerIdx].viewState.playerInputBlocked == 0;
					fsfx_PlaySound(67, 0xffffu, playerIdx);
				} else {
					fsfx_PlaySound(68, 0xffffu, playerIdx);
				}
			}
			break;
		case KEY_COMMA:
			if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu &&
				(uint16_t)g_players[playerIdx].currentTargetObjectIdx >= g_activeRegionObjectSlotStart &&
				(uint16_t)g_players[playerIdx].currentTargetObjectIdx < g_activeRegionCraftObjectSlotEnd) {
				CraftData* targetCraft =
					g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].mobj->pCraft;
				uint16_t meshCount = (uint16_t)ModelMesh_GetObjectTypeMeshCount(
					g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].objectType);
				uint16_t attempts;

				for (attempts = 0; attempts < meshCount; ++attempts) {
					int component;

					++g_players[playerIdx].selectedTargetComponent;
					if ((uint16_t)g_players[playerIdx].selectedTargetComponent >= meshCount) {
						g_players[playerIdx].selectedTargetComponent = 0;
					}
					component = (uint16_t)g_players[playerIdx].selectedTargetComponent;
#ifdef XWA_MODERN
					/* A model's `targetable` set limits the components that the
					   player can target. */
					if (targetCraft->componentState[component] == 0 &&
						OptSynth_TypeMeshTargetable(
							(unsigned int)g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx]
								.objectType,
							component)) {
#else
					if (targetCraft->componentState[component] == 0) {
#endif
						int objectType =
							(uint16_t)g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx]
								.objectType;
						MeshType meshType = ModelMesh_GetObjectTypeMeshType(objectType, component);

						if (meshType != MESH_MiscHull && meshType != MESH_Antenna) {
							int targetId = ModelMesh_GetTargetId(objectType, component);

							/* Meshes with the same type and target id form one
							   component. Only the first of them can be selected. */
							if (targetId != 0 &&
								(targetId != 1 || meshType == MESH_MainHull || meshType == MESH_Fuselage)) {
								int typeMeshCount = ModelMesh_GetObjectTypeMeshCount(objectType);
								int firstMesh;

								for (firstMesh = 0; firstMesh < typeMeshCount; ++firstMesh) {
									if (ModelMesh_GetTargetId(objectType, firstMesh) == targetId &&
										ModelMesh_GetObjectTypeMeshType(objectType, firstMesh) == meshType) {
										break;
									}
								}
								if (firstMesh >= typeMeshCount || firstMesh != component) {
									continue;
								}
							}
							if (targetCraft
									->componentHp[(uint16_t)g_players[playerIdx].selectedTargetComponent] !=
								0) {
								break;
							}
						}
					}
				}
				fsfx_PlaySound(67, 0xffffu, playerIdx);
			}
			break;
		case KEY_LESS_THAN:
			if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu &&
				(uint16_t)g_players[playerIdx].currentTargetObjectIdx >= g_activeRegionObjectSlotStart &&
				(uint16_t)g_players[playerIdx].currentTargetObjectIdx < g_activeRegionCraftObjectSlotEnd) {
				CraftData* targetCraft =
					g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].mobj->pCraft;
				uint16_t meshCount = (uint16_t)ModelMesh_GetObjectTypeMeshCount(
					g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].objectType);
				uint16_t attempts;

				for (attempts = 0; attempts < meshCount; ++attempts) {
					int component;

					--g_players[playerIdx].selectedTargetComponent;
					if (g_players[playerIdx].selectedTargetComponent == -1) {
						g_players[playerIdx].selectedTargetComponent = (int16_t)(meshCount - 1);
					}
					component = (uint16_t)g_players[playerIdx].selectedTargetComponent;
#ifdef XWA_MODERN
					/* A model's `targetable` set limits the components that the
					   player can target. */
					if (targetCraft->componentState[component] == 0 &&
						OptSynth_TypeMeshTargetable(
							(unsigned int)g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx]
								.objectType,
							component)) {
#else
					if (targetCraft->componentState[component] == 0) {
#endif
						int objectType =
							(uint16_t)g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx]
								.objectType;
						MeshType meshType = ModelMesh_GetObjectTypeMeshType(objectType, component);

						if (meshType != MESH_MiscHull && meshType != MESH_Antenna) {
							int targetId = ModelMesh_GetTargetId(objectType, component);

							/* Meshes with the same type and target id form one
							   component. Only the first of them can be selected. */
							if (targetId != 0 &&
								(targetId != 1 || meshType == MESH_MainHull || meshType == MESH_Fuselage)) {
								int typeMeshCount = ModelMesh_GetObjectTypeMeshCount(objectType);
								int firstMesh;

								for (firstMesh = 0; firstMesh < typeMeshCount; ++firstMesh) {
									if (ModelMesh_GetTargetId(objectType, firstMesh) == targetId &&
										ModelMesh_GetObjectTypeMeshType(objectType, firstMesh) == meshType) {
										break;
									}
								}
								if (firstMesh >= typeMeshCount || firstMesh != component) {
									continue;
								}
							}
							if (targetCraft
									->componentHp[(uint16_t)g_players[playerIdx].selectedTargetComponent] !=
								0) {
								break;
							}
						}
					}
				}
				fsfx_PlaySound(67, 0xffffu, playerIdx);
			}
			break;
		case KEY_LEFT:
			if (g_players[playerIdx].hudEnabled) {
				Hud_CycleActiveMfdPage((uint16_t)playerIdx, 0);
			}
			break;
		case KEY_RIGHT:
			if (g_players[playerIdx].hudEnabled) {
				Hud_CycleActiveMfdPage((uint16_t)playerIdx, 1);
			}
			break;
		case KEY_DELETE:
			if (!g_players[playerIdx].hyperspacePhase && g_players[playerIdx].hudEnabled &&
				(!g_players[playerIdx].mfd.enabled[0] || g_players[playerIdx].mapCameraState)) {
				if (g_players[playerIdx].mfd.enabled[1] == 1) {
					if (g_players[playerIdx].mfd.activeIndex == 1) {
						Hud_ToggleMfdSide((int)playerIdx, 1);
					} else {
						Hud_ForceHudRefresh((int)playerIdx, 1);
					}
				} else {
					Hud_ToggleMfdSide((int)playerIdx, 1);
				}
			}
			break;
		case KEY_PAGEDOWN:
			if (!g_players[playerIdx].hyperspacePhase && g_players[playerIdx].hudEnabled &&
				(!g_players[playerIdx].mfd.enabled[0] || g_players[playerIdx].mapCameraState)) {
				if (g_players[playerIdx].mfd.enabled[2] == 1) {
					if (g_players[playerIdx].mfd.activeIndex == 2) {
						Hud_ToggleMfdSide((int)playerIdx, 2);
					} else {
						Hud_ForceHudRefresh((int)playerIdx, 2);
					}
				} else {
					Hud_ToggleMfdSide((int)playerIdx, 2);
				}
			}
			break;
		case KEY_END:
			if (!g_flightSimSideEffectsSuppressed && playerIdx == (unsigned int)g_localPlayer &&
				g_players[g_localPlayer].hudEnabled &&
				(!g_players[g_localPlayer].mfd.enabled[0] || g_players[g_localPlayer].mapCameraState)) {
				g_hudElementEnabled[0].enabled = g_hudElementEnabled[0].enabled == 0;
				if (!g_players[g_localPlayer].mapCameraState) {
					g_savedHudCmdPanelEnabled = g_hudElementEnabled[0].enabled;
				}
				if (!g_useHardware3D) {
					if (!g_filmPlaybackMode) {
						Hud_UpdateHUDMask(3, g_hudElementEnabled[0].enabled);
						Hud_RedrawSoftwareHudFrame();
					} else if (!g_filmOverlayActive) {
						Hud_UpdateHUDMask(3, g_hudElementEnabled[0].enabled);
						Hud_RedrawSoftwareHudFrame();
					}
				}
			}
			break;
		case KEY_INSERT:
			if (!g_flightSimSideEffectsSuppressed && playerIdx == (unsigned int)g_localPlayer &&
				g_players[g_localPlayer].hudEnabled && !g_players[g_localPlayer].mfd.enabled[0] &&
				!g_players[g_localPlayer].mapCameraState) {
				g_hudElementEnabled[1].enabled = g_hudElementEnabled[1].enabled == 0;
				if (!g_useHardware3D) {
					g_hudElementEnabled[4].enabled = 1;
					if (!g_filmPlaybackMode) {
						Hud_UpdateHUDMask(0, g_hudElementEnabled[1].enabled);
						Hud_RedrawSoftwareHudFrame();
					} else if (!g_filmOverlayActive) {
						Hud_UpdateHUDMask(0, g_hudElementEnabled[1].enabled);
						Hud_RedrawSoftwareHudFrame();
					}
				}
			}
			break;
		case KEY_HOME:
			if (!g_flightSimSideEffectsSuppressed && playerIdx == (unsigned int)g_localPlayer &&
				g_players[g_localPlayer].hudEnabled && !g_players[g_localPlayer].mfd.enabled[0] &&
				!g_players[g_localPlayer].mapCameraState) {
				g_hudElementEnabled[3].enabled = g_hudElementEnabled[3].enabled == 0;
				if (!g_useHardware3D) {
					g_hudElementEnabled[6].enabled = 1;
					if (!g_filmPlaybackMode) {
						Hud_UpdateHUDMask(2, g_hudElementEnabled[3].enabled);
						Hud_RedrawSoftwareHudFrame();
					} else if (!g_filmOverlayActive) {
						Hud_UpdateHUDMask(2, g_hudElementEnabled[3].enabled);
						Hud_RedrawSoftwareHudFrame();
					}
				}
			}
			break;
		case KEY_PAGEUP:
			if (!g_flightSimSideEffectsSuppressed && playerIdx == (unsigned int)g_localPlayer &&
				g_players[g_localPlayer].hudEnabled && !g_players[g_localPlayer].mfd.enabled[0] &&
				!g_players[g_localPlayer].mapCameraState) {
				g_hudElementEnabled[2].enabled = g_hudElementEnabled[2].enabled == 0;
				if (!g_useHardware3D) {
					g_hudElementEnabled[5].enabled = 1;
					if (!g_filmPlaybackMode) {
						Hud_UpdateHUDMask(1, g_hudElementEnabled[2].enabled);
						Hud_RedrawSoftwareHudFrame();
					} else if (!g_filmOverlayActive) {
						Hud_UpdateHUDMask(1, g_hudElementEnabled[2].enabled);
						Hud_RedrawSoftwareHudFrame();
					}
				}
			}
			break;
		case KEY_M:
			if (!g_flightSimSideEffectsSuppressed && !g_provingGroundsModeActive &&
				g_missionHeader.body.missionType != XWA_MISSION_TYPE_DEATH_STAR &&
				!g_players[playerIdx].hasCheckpointFlag &&
#ifdef XWA_MODERN
				/* No map in a mission that forces the player into the
				   turret. */
				(XwaMissionSettings_ForcePlayerInTurret() >= 0
					 ? !XwaMissionSettings_ForcePlayerInTurret()
					 : g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId] != 1)) {
#else
				g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId] != 1) {
#endif
				int partner;

				for (partner = 0; partner < XWA_PLAYER_COUNT; ++partner) {
					if (partner != (int)playerIdx && g_players[partner].connectedFlag &&
						g_players[partner].hasCheckpointFlag &&
						g_players[partner].boundFlightGroupIdx == g_players[playerIdx].boundFlightGroupIdx) {
						goto map_partner_found;
					}
				}
				partner = -1;
			map_partner_found:
				if (partner == -1 && g_players[playerIdx].hyperspacePhase == PLAYER_HYPERSPACE_PHASE_NONE) {
					if (g_players[playerIdx].mapCameraState) {
						if (g_players[playerIdx].connectedFlag != 2) {
							uint16_t oldMapCameraState;

							Mission_ProcessFlightGroupWaveCompletion(
								g_players[playerIdx].boundFlightGroupIdx);
							oldMapCameraState = g_players[playerIdx].mapCameraState;
							g_players[playerIdx].mapCameraState = 0;
							if (!Player_BindToAvailableCraft(playerIdx, 0xffffu,
															 g_players[playerIdx].boundObjectSignature, 0)) {
								Hud_RestorePlayerHudState((int)playerIdx);
								g_players[playerIdx].mapCameraState = 0;
								if (playerIdx == (unsigned int)g_localPlayer) {
									ForceFeedback_EnableEffects();
								}
							} else {
								g_players[playerIdx].mapCameraState = (uint8_t)oldMapCameraState;
							}
						}
					} else {
						uint16_t mapTargetObjIdx;

						if (g_filmPlaybackMode && g_filmOverlayActive == 1) {
							g_filmOverlayActive = 0;
							Hud_SyncLocalSoftwareHudMasks(1);
						}
						fsfx_UpdateBeamSystemLoop(0, playerIdx);
						fsfx_UpdateIncomingMissileWarning(0);
						fsfx_UpdateTargetingTone(0);
						mapTargetObjIdx = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;
						if (mapTargetObjIdx == 0xffffu) {
							mapTargetObjIdx = (uint16_t)g_players[playerIdx].objectIndex;
						}
						g_players[playerIdx].altViewObjectIdx = g_players[playerIdx].objectIndex;
						Player_UnbindFromCurrentCraft(playerIdx, 0, 0);
						Hud_EnterPlayerMapView((int)playerIdx);
						Hud_SetHudViewState(21, (int)playerIdx);
						g_players[playerIdx].viewState.playerInputBlocked = 1;
						g_players[playerIdx].viewState.externalCameraActive = 1;
						g_players[playerIdx].viewState.transitionTimer = 0;
						g_players[playerIdx].viewState.cameraDistance = 0x40000;
						if (mapTargetObjIdx != 0xffffu) {
#ifdef XWA_MODERN
							/* In this call, a mod's map enter sound replaces the
							   target select sound. */
							XwaCraftSounds_SetMapEnter(1);
							Player_SetTarget(mapTargetObjIdx, playerIdx);
							XwaCraftSounds_SetMapEnter(0);
#else
							Player_SetTarget(mapTargetObjIdx, playerIdx);
#endif
						}
						g_players[playerIdx].viewState.cameraFocusObjIdx = 0xffff;
						g_players[playerIdx].viewState.aimTargetIdx = 0xffff;
						g_players[playerIdx].viewState.savedTargetZ = 0x40000;
						if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
							g_players[playerIdx].viewState.savedTargetX =
								g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].world_x;
							g_players[playerIdx].viewState.savedTargetY =
								g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].world_y;
							g_players[playerIdx].viewState.cameraDistance =
								16 * g_objectTypes[(uint16_t)g_objectTable[(uint16_t)g_players[playerIdx]
																			   .currentTargetObjectIdx]
													   .objectType]
										 .maxBoundsExtent;
						}
						g_players[playerIdx].pendingActionTimer = 0;
						g_players[playerIdx].pendingActionId = 0;
						fsfx_UpdatePlayerEngineLoop();
						fsfx_UpdateChaffLoop();
						fsfx_UpdateBeamEffectLoops();
						if (playerIdx == (unsigned int)g_localPlayer) {
							ForceFeedback_StopAllEffects();
						}
					}
				}
			}
			break;
		case KEY_SHIFT_F:
			if (g_flightPlayerCount == 1 && g_filmFeatureEnabled &&
				g_players[playerIdx].objectIndex != 0xffff && !g_provingGroundsModeActive &&
				g_objectTable[g_players[playerIdx].objectIndex].mobj->pCraft->craftState !=
					CRAFT_STATE_DEATH_STAR_GUIDED) {
				if (!g_filmPlaybackMode) {
					if (!g_filmRecording) {
						fsfx_PlaySound(67, 0xffffu, (unsigned int)g_localPlayer);
						g_filmRecording = 1;
#ifdef XWA_MODERN
						g_filmFile = File_Open(AERON_VFS_ROOT_USER, "film\\tempfilm.tmp", "wb");
#else
						g_filmFile = fopen("film\\tempfilm.tmp", "wb");
#endif
						if (g_filmFile == NULL) {
							g_filmRecording = 0;
						}
						g_filmWriteBufferedBytes = 0;
					} else if (g_filmRecording == 1) {
						/* The film header has not been written yet. */
					} else if (g_filmRecording == 2) {
#ifndef XWA_MODERN
						char* filmName;
						char filmPath[256];
#endif

						Film_FlushWriteBuffer();
#ifdef XWA_MODERN
						File_Close(g_filmFile);
#else
						fclose((FILE*)g_filmFile);
#endif
						g_filmFile = NULL;
						g_filmRecording = 0;
						g_inputTimestamp = Time_GetFrameDelta() + g_inputTimestamp;
						Sound_StopAllInstances();
						Music_PauseIfInitialized();
#ifdef XWA_MODERN
						XwaFlightDialogs_BeginFilmSave(XWA_FLIGHT_FILM_SAVE_STOP_KEY);
#else
						filmName = FlightFilm_RunNamePrompt();
						if (filmName != NULL && filmName[0] != '\0') {
							sprintf(filmPath, "film\\%s.flm", filmName);
							remove(filmPath);
							rename("film\\tempfilm.tmp", filmPath);
						}
						Music_ResumeIfInitialized();
						Time_GetFrameDelta();
						g_actionKey = KEY_NONE;
						sub_4D4640();
#endif
					}
				} else if (g_filmPlaybackMode == 2) {
					g_filmPlaybackMode = 3;
				}
			}
			break;
		case KEY_G:
		case KEY_ALT_W:
			if (g_players[playerIdx].viewState.externalCameraActive) {
				Player_StepExtView((int)playerIdx);
				Player_CycleGunnerSeat(playerIdx, NULL);
				Hud_SetHudEnabled((int)playerIdx, g_players[playerIdx].savedHudEnabled);
			} else {
				Player_CycleGunnerSeat(playerIdx, NULL);
			}
			break;
		default:
			break;
	}
}

// FUNCTION: XWA 0x501D90
void Player_CycleGunnerSeat(int playerIdx, void* forcePilotFlag) {
	CraftData* craft;
	int objectIndex;
	int objectType;
	int otherPlayerIdx;
#ifdef XWA_MODERN
	int seatCount;
#endif

	objectIndex = g_players[playerIdx].objectIndex;
	if (objectIndex != 0xffff) {
		craft = g_objectTable[objectIndex].mobj->pCraft;
	} else {
		craft = NULL;
	}

	if (g_flightSimSideEffectsSuppressed == 0 && objectIndex != 0xffff) {
		if (g_players[playerIdx].padlockActive != 0) {
			g_players[playerIdx].padlockActive = 0;
		}

		objectIndex = g_players[playerIdx].objectIndex;
		objectType = g_objectTable[objectIndex].objectType;
#ifdef XWA_MODERN
		/* A mod can give any craft gunner seats. The craft then cycles through
		   its own seats, as the Falcon does. */
		seatCount = XwaGunnerSeats_Count((unsigned int)objectType);
		if (seatCount > 0) {
			if (g_players[playerIdx].hasCheckpointFlag != 0) {
				++g_players[playerIdx].currentSeatIdx;
				if (g_players[playerIdx].currentSeatIdx > seatCount) {
					g_players[playerIdx].currentSeatIdx = 1;
				}
				Player_ResetGunnerSeatCameraState(playerIdx, g_players[playerIdx].objectIndex, 0);
			} else {
				otherPlayerIdx = 0;
				for (;;) {
					if (otherPlayerIdx >= XWA_PLAYER_COUNT) {
						otherPlayerIdx = -1;
						break;
					}
					if (otherPlayerIdx != (int)playerIdx && g_players[otherPlayerIdx].connectedFlag != 0 &&
						g_players[otherPlayerIdx].hasCheckpointFlag != 0 &&
						g_players[otherPlayerIdx].boundFlightGroupIdx ==
							g_players[playerIdx].boundFlightGroupIdx) {
						break;
					}
					++otherPlayerIdx;
				}
				if (otherPlayerIdx == -1) {
					++g_players[playerIdx].currentSeatIdx;
					if (forcePilotFlag != NULL || g_players[playerIdx].currentSeatIdx > seatCount) {
						g_players[playerIdx].currentSeatIdx = 0;
					}
					Player_ResetGunnerSeatCameraState(playerIdx, g_players[playerIdx].objectIndex, 0);
				}
			}
		} else if (seatCount < 0)
#endif
			switch (objectType) {
				case OBJ_MilleniumFalcon2:
				case OBJ_FamilyTransport:
					if (g_players[playerIdx].hasCheckpointFlag != 0) {
						++g_players[playerIdx].currentSeatIdx;
						if (g_players[playerIdx].currentSeatIdx > 2) {
							g_players[playerIdx].currentSeatIdx = 1;
						}
						Player_ResetGunnerSeatCameraState(playerIdx, g_players[playerIdx].objectIndex, 0);
					} else {
						otherPlayerIdx = 0;
						for (;;) {
							if (otherPlayerIdx >= XWA_PLAYER_COUNT) {
								otherPlayerIdx = -1;
								break;
							}
							if (otherPlayerIdx != (int)playerIdx &&
								g_players[otherPlayerIdx].connectedFlag != 0 &&
								g_players[otherPlayerIdx].hasCheckpointFlag != 0 &&
								g_players[otherPlayerIdx].boundFlightGroupIdx ==
									g_players[playerIdx].boundFlightGroupIdx) {
								break;
							}
							++otherPlayerIdx;
						}
						if (otherPlayerIdx == -1) {
							++g_players[playerIdx].currentSeatIdx;
							if (forcePilotFlag != NULL || g_players[playerIdx].currentSeatIdx > 2) {
								g_players[playerIdx].currentSeatIdx = 0;
							}
							Player_ResetGunnerSeatCameraState(playerIdx, g_players[playerIdx].objectIndex, 0);
						}
					}
					break;

				case OBJ_CorellianTransport2:
					if (g_players[playerIdx].hasCheckpointFlag == 0) {
						otherPlayerIdx = 0;
						for (;;) {
							if (otherPlayerIdx >= XWA_PLAYER_COUNT) {
								otherPlayerIdx = -1;
								break;
							}
							if (otherPlayerIdx != (int)playerIdx &&
								g_players[otherPlayerIdx].connectedFlag != 0 &&
								g_players[otherPlayerIdx].hasCheckpointFlag != 0 &&
								g_players[otherPlayerIdx].boundFlightGroupIdx ==
									g_players[playerIdx].boundFlightGroupIdx) {
								break;
							}
							++otherPlayerIdx;
						}
						if (otherPlayerIdx == -1) {
							++g_players[playerIdx].currentSeatIdx;
							if (forcePilotFlag != NULL || g_players[playerIdx].currentSeatIdx > 1) {
								g_players[playerIdx].currentSeatIdx = 0;
							}
							Player_ResetGunnerSeatCameraState(playerIdx, g_players[playerIdx].objectIndex, 0);
						}
					}
					break;
			}

		objectIndex = g_players[playerIdx].objectIndex;
		objectType = g_objectTable[objectIndex].objectType;
#ifdef XWA_MODERN
		if (seatCount > 0 || (seatCount < 0 && objectType >= OBJ_CorellianTransport2 &&
							  (objectType <= OBJ_MilleniumFalcon2 || objectType == OBJ_FamilyTransport))) {
#else
		if (objectType >= OBJ_CorellianTransport2 &&
			(objectType <= OBJ_MilleniumFalcon2 || objectType == OBJ_FamilyTransport)) {
#endif
			if (g_players[playerIdx].currentSeatIdx != 0) {
				g_players[playerIdx].turretAutoFireState = 1;
				msg_emitInFlightMessage(MSG_GUNNER, (int)playerIdx);
			} else {
				g_players[playerIdx].turretAutoFireState = 0;
				msg_emitInFlightMessage(MSG_PILOTING, (int)playerIdx);
			}

			{
				uint16_t slotIdx;

				for (slotIdx = 0; slotIdx < craft->laserSlotCount; ++slotIdx) {
					if (craft->warheadData[slotIdx].weaponType >= 4u) {
						craft->warheadData[slotIdx].turretTargetObjIdx = -1;
					}
				}
			}
		}
	}

#ifdef XWA_MODERN
	/* A mod can keep the selected weapon in a gunner seat. */
	if (g_players[playerIdx].currentSeatIdx > 0 && XwaMissionSettings_GunnerWeaponSelectInSeat()) {
		g_players[playerIdx].lookYawOffset = 0;
		g_players[playerIdx].lookPitchOffset = 0;
		if (playerIdx == (unsigned int)g_localPlayer) {
			g_padlockMouseLookEnabled = 0;
		}
	} else
#endif
		if (g_players[playerIdx].currentSeatIdx > 0) {
		g_players[playerIdx].selectedWarhead = 0;
		g_players[playerIdx].selectedWeaponMode = 0;
		g_players[playerIdx].lookYawOffset = 0;
		g_players[playerIdx].lookPitchOffset = 0;
		if (playerIdx == (unsigned int)g_localPlayer) {
			g_padlockMouseLookEnabled = 0;
		}
	}
}

// FUNCTION: XWA 0x501FF0
int16_t Player_FindNearestObjective(int goalCondType, int playerIdx) {
	unsigned int playerIff;
	uint32_t bestActionableDistance;
	uint16_t bestActionableObjIdx;
	uint32_t bestFallbackDistance;
	uint16_t bestFallbackObjIdx;
	uint32_t objIdx;

	playerIff = (uint16_t)g_players[playerIdx].playerIff;
	bestActionableDistance = UINT32_MAX;
	bestFallbackDistance = UINT32_MAX;
	bestActionableObjIdx = 0xffffu;
	bestFallbackObjIdx = 0xffffu;

	for (objIdx = g_activeRegionObjectSlotStart; objIdx < g_activeRegionCraftObjectSlotEnd; ++objIdx) {
		ObjectTypeId objectType;
		unsigned int flightGroupIdx;
		int goalMatches;
		int goalIdx;
		unsigned int triggerCondition;

		objectType = g_objectTable[objIdx].objectType;
		if (objectType == OBJ_None || objIdx == (uint32_t)g_players[playerIdx].objectIndex ||
			(g_objectTypes[(uint16_t)objectType].flags & 3u) == 0) {
			continue;
		}

		if (Object_HasActiveDecoyBeam((uint16_t)objIdx)) {
			continue;
		}

		if (objectType == OBJ_RebelPilot || objectType == OBJ_ImperialPilot ||
			objectType == OBJ_CivilianPilot) {
			continue;
		}

		flightGroupIdx = g_objectTable[objIdx].flightGroupIdx;
		if (flightGroupIdx > (unsigned int)(int16_t)g_missionHeader.numFlightGroups) {
			continue;
		}

		goalMatches = 0;
		for (goalIdx = 0; goalIdx < 8; ++goalIdx) {
			const XwaFlightGroupGoalPayload* goal;

			goal = &g_missionFlightGroups[flightGroupIdx].fg.fgGoals[goalIdx].payload;
			if (goal->enabledForTeam[playerIff] != 0 && goal->condition == (uint8_t)goalCondType &&
				goal->points >= 0 &&
				g_missionFgStats[flightGroupIdx].goalState[8 * playerIff + goalIdx] == 4) {
				goalMatches = 1;
			}
		}

		triggerCondition =
			g_missionGlobalGoals[playerIff][goalCondType].triggerPairs[0].triggers[0].condition;
		if (triggerCondition != TRIGVAR_STATUS) {
			if (triggerCondition != TRIGVAR_NONE &&
				(uint16_t)Mission_ObjectMatchesTriggerVariable(
					(uint16_t)objIdx,
					g_missionGlobalGoals[playerIff][goalCondType].triggerPairs[0].triggers[0].variableType,
					g_missionGlobalGoals[playerIff][goalCondType].triggerPairs[0].triggers[0].variable) &&
				Mission_EvaluateCondition(
					&g_missionGlobalGoals[playerIff][goalCondType].triggerPairs[0].triggers[0], 0,
					playerIff) == 4) {
				goalMatches = 1;
			}
		}
		triggerCondition =
			g_missionGlobalGoals[playerIff][goalCondType].triggerPairs[0].triggers[1].condition;
		if (triggerCondition != TRIGVAR_STATUS) {
			if (triggerCondition != TRIGVAR_NONE &&
				(uint16_t)Mission_ObjectMatchesTriggerVariable(
					(uint16_t)objIdx,
					g_missionGlobalGoals[playerIff][goalCondType].triggerPairs[0].triggers[1].variableType,
					g_missionGlobalGoals[playerIff][goalCondType].triggerPairs[0].triggers[1].variable) &&
				Mission_EvaluateCondition(
					&g_missionGlobalGoals[playerIff][goalCondType].triggerPairs[0].triggers[1], 0,
					playerIff) == 4) {
				goalMatches = 1;
			}
		}
		triggerCondition =
			g_missionGlobalGoals[playerIff][goalCondType].triggerPairs[1].triggers[0].condition;
		if (triggerCondition != TRIGVAR_STATUS) {
			if (triggerCondition != TRIGVAR_NONE &&
				(uint16_t)Mission_ObjectMatchesTriggerVariable(
					(uint16_t)objIdx,
					g_missionGlobalGoals[playerIff][goalCondType].triggerPairs[1].triggers[0].variableType,
					g_missionGlobalGoals[playerIff][goalCondType].triggerPairs[1].triggers[0].variable) &&
				Mission_EvaluateCondition(
					&g_missionGlobalGoals[playerIff][goalCondType].triggerPairs[1].triggers[0], 0,
					playerIff) == 4) {
				goalMatches = 1;
			}
		}
		triggerCondition =
			g_missionGlobalGoals[playerIff][goalCondType].triggerPairs[1].triggers[1].condition;
		if (triggerCondition != TRIGVAR_STATUS) {
			if (triggerCondition != TRIGVAR_NONE &&
				(uint16_t)Mission_ObjectMatchesTriggerVariable(
					(uint16_t)objIdx,
					g_missionGlobalGoals[playerIff][goalCondType].triggerPairs[1].triggers[1].variableType,
					g_missionGlobalGoals[playerIff][goalCondType].triggerPairs[1].triggers[1].variable) &&
				Mission_EvaluateCondition(
					&g_missionGlobalGoals[playerIff][goalCondType].triggerPairs[1].triggers[1], 0,
					playerIff) == 4) {
				goalMatches = 1;
			}
		}

		if (goalMatches) {
			CraftData* craft;

			craft = g_objectTable[objIdx].mobj->pCraft;
			if (craft->craftState == CRAFT_STATE_NORMAL ||
				craft->craftState == CRAFT_STATE_LEAVING_HYPERSPACE) {
				uint32_t objectRef;
				int playerObjectIdx;

				objectRef = objIdx;
				playerObjectIdx = g_players[playerIdx].objectIndex;
				if (playerObjectIdx == 0xffff) {
					Mission_ResolveObjectOrMissionPointWorldLoc(objectRef, 0, 0, 0);
					trig2_ctop(worldlocx - g_players[playerIdx].viewState.savedTargetX,
							   worldlocy - g_players[playerIdx].viewState.savedTargetY,
							   worldlocz - g_players[playerIdx].viewState.savedTargetZ);
				} else {
					pai_ObjectRefDirectionToObjectRef(playerObjectIdx, objectRef);
				}

				if (msg_BuildTargetDescription((int16_t)objectRef, playerIdx, 0, 1)) {
					if ((uint32_t)trig2_polardistance < bestActionableDistance) {
						bestActionableObjIdx = (uint16_t)objectRef;
						bestActionableDistance = (uint32_t)trig2_polardistance;
					}
				} else if ((uint32_t)trig2_polardistance < bestFallbackDistance) {
					bestFallbackObjIdx = (uint16_t)objectRef;
					bestFallbackDistance = (uint32_t)trig2_polardistance;
				}
			}
		}
	}

	for (objIdx = g_objScanStart; objIdx < g_regionStaticObjectSlotEnd; ++objIdx) {
		ObjectTypeId objectType;
		unsigned int flightGroupIdx;
		int goalIdx;

		objectType = g_objectTable[objIdx].objectType;
		if (objectType == OBJ_None || (g_objectTypes[(uint16_t)objectType].flags & 3u) == 0) {
			continue;
		}

		flightGroupIdx = g_objectTable[objIdx].flightGroupIdx;
		if (flightGroupIdx > (unsigned int)(int16_t)g_missionHeader.numFlightGroups ||
			(uint16_t)g_players[playerIdx].playerIff == g_missionFlightGroups[flightGroupIdx].fg.team) {
			continue;
		}

		for (goalIdx = 0; goalIdx < 8; ++goalIdx) {
			const XwaFlightGroupGoalPayload* goal;

			goal = &g_missionFlightGroups[flightGroupIdx].fg.fgGoals[goalIdx].payload;
			if (goal->enabledForTeam[playerIff] != 0 && goal->condition == (uint8_t)goalCondType &&
				goal->points >= 0 &&
				g_missionFgStats[flightGroupIdx].goalState[8 * playerIff + goalIdx] == 4) {
				int playerObjectIdx;

				playerObjectIdx = g_players[playerIdx].objectIndex;
				if (playerObjectIdx == 0xffff) {
					Mission_ResolveObjectOrMissionPointWorldLoc(objIdx, 0, 0, 0);
					trig2_ctop(worldlocx - g_players[playerIdx].viewState.savedTargetX,
							   worldlocy - g_players[playerIdx].viewState.savedTargetY,
							   worldlocz - g_players[playerIdx].viewState.savedTargetZ);
				} else {
					pai_ObjectRefDirectionToObjectRef(playerObjectIdx, objIdx);
				}
				if ((uint32_t)trig2_polardistance < bestActionableDistance) {
					bestActionableObjIdx = (uint16_t)objIdx;
					bestActionableDistance = (uint32_t)trig2_polardistance;
				}
			}
		}
	}

	if (bestActionableObjIdx == 0xffffu) {
		return (int16_t)bestFallbackObjIdx;
	}
	return (int16_t)bestActionableObjIdx;
}

// FUNCTION: XWA 0x502570
void Player_TransferShieldBankEnergy(uint16_t dstBank, uint16_t srcBank, int playerIdx) {
	CraftData* craft;
	int* dstShield;
	int maxShield;
	int16_t dstCapacity;

	if ((&g_objectTable[g_players[playerIdx].objectIndex].mobj->pCraft->shieldFront)[srcBank] <= 0) {
		return;
	}

	maxShield = Craft_GetObjectMaxShield((uint16_t)g_players[playerIdx].objectIndex);
	craft = g_objectTable[g_players[playerIdx].objectIndex].mobj->pCraft;
	dstShield = &(&craft->shieldFront)[dstBank];
	dstCapacity = (int16_t)(maxShield - *dstShield);
	if (dstCapacity <= 0) {
		return;
	}

	if (dstCapacity < (&craft->shieldFront)[srcBank]) {
		*dstShield += dstCapacity;
		(&g_objectTable[g_players[playerIdx].objectIndex].mobj->pCraft->shieldFront)[srcBank] -= dstCapacity;
	} else {
		*dstShield += (&craft->shieldFront)[srcBank];
		(&g_objectTable[g_players[playerIdx].objectIndex].mobj->pCraft->shieldFront)[srcBank] = 0;
	}
}

// FUNCTION: XWA 0x502670
void Player_UpdateHudViewForCameraFocus(int playerIdx) {
	if (g_players[playerIdx].viewState.externalCameraActive) {
		Hud_SetHudViewState(18, playerIdx);
		return;
	}

	g_players[playerIdx].viewState.playerInputBlocked = 0;
	if (g_players[playerIdx].viewState.cameraFocusObjIdx == g_players[playerIdx].objectIndex) {
		g_players[playerIdx].viewState.hudAimX = g_players[playerIdx].viewState.savedHudAimX;
		g_players[playerIdx].viewState.hudAimY = g_players[playerIdx].viewState.savedHudAimY;
		Hud_SetHudViewState(g_players[playerIdx].viewState.savedHudStateByte, playerIdx);
	} else {
		g_players[playerIdx].viewState.hudAimX = 0;
		g_players[playerIdx].viewState.hudAimY = 0;
		Hud_SetHudViewState(18, playerIdx);
		g_players[playerIdx].viewState.externalCameraActive = 1;
		g_players[playerIdx].viewState.transitionTimer = 0;
	}
}

// FUNCTION: XWA 0x502710
uint16_t Player_PickTargetInSight(int playerIdx) {
	uint16_t priorityObjIdx;
	uint16_t bestAngle;
	uint16_t bestAngleIndex;
	uint32_t bestRange;
	unsigned int objIdx;

	bestRange = UINT32_MAX;
	bestAngleIndex = 0xffffu;
	bestAngle = bestAngleIndex;
	priorityObjIdx = bestAngleIndex;

	objIdx = g_regionMainObjectSlotStart;
	while ((uint16_t)objIdx < g_regionMainObjectSlotEnd) {
		int objectIndex;
		uint16_t objectType;

		objectIndex = (uint16_t)objIdx;
		objectType = g_objectTable[objectIndex].objectType;
		if (objectType != OBJ_None && objectIndex != g_players[playerIdx].objectIndex &&
			(g_objectTypes[objectType].flags & 1u) != 0) {
			if (Targeting_ScoreCandidate(objIdx, 1, playerIdx, 0xffffu)) {
				if ((uint32_t)g_targetRangeScore < bestRange) {
					priorityObjIdx = (uint16_t)objIdx;
					bestRange = (uint32_t)g_targetRangeScore;
				}
			} else if (g_targetAngleScore < bestAngle) {
				bestAngleIndex = (uint16_t)objIdx;
				bestAngle = g_targetAngleScore;
			}
		}
		++objIdx;
	}

	objIdx = g_objScanStart;
	while ((uint16_t)objIdx < g_regionStaticObjectSlotEnd) {
		int objectIndex;
		uint16_t objectType;

		objectIndex = (uint16_t)objIdx;
		objectType = g_objectTable[objectIndex].objectType;
		if (objectType != OBJ_None && (g_objectTypes[objectType].flags & 1u) != 0) {
			if (Targeting_ScoreCandidate(objIdx, 1, playerIdx, 0xffffu)) {
				if ((uint32_t)g_targetRangeScore < bestRange) {
					priorityObjIdx = (uint16_t)objIdx;
					bestRange = (uint32_t)g_targetRangeScore;
				}
			} else if (g_targetAngleScore < bestAngle) {
				bestAngleIndex = (uint16_t)objIdx;
				bestAngle = g_targetAngleScore;
			}
		}
		++objIdx;
	}

	if (priorityObjIdx == 0xffffu) {
		if (g_players[playerIdx].mapCameraState != 0) {
			if (bestAngle < 0xfau) {
				priorityObjIdx = bestAngleIndex;
			}
		} else if (bestAngle < 0x32u) {
			priorityObjIdx = bestAngleIndex;
		}
	}
	if (g_players[playerIdx].mapCameraState == 0) {
		if (Object_HasActiveDecoyBeam(priorityObjIdx) == 1) {
			priorityObjIdx = 0xffffu;
			msg_emitInFlightMessage(MSG_TARGET_BLOCKED, playerIdx);
		}
	}

	bestAngleIndex = 0xffffu;
	bestAngle = 0xffffu;
	if ((priorityObjIdx == (uint16_t)g_players[playerIdx].currentTargetObjectIdx ||
		 priorityObjIdx == 0xffffu) &&
		g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
		MeshType selectedMeshType;
		uint16_t targetType;

		targetType = g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].objectType;
		selectedMeshType = ModelMesh_GetObjectTypeMeshType(
			targetType, (uint16_t)g_players[playerIdx].selectedTargetComponent);
		if (selectedMeshType == MESH_WeaponSystem1 || selectedMeshType == MESH_WeaponSystem2) {
			uint16_t meshCount;
			uint16_t subsystemIdx;
			MobileObject* targetMobile;

			meshCount = (uint16_t)ModelMesh_GetObjectTypeMeshCount(targetType);
			subsystemIdx = 0;
			targetMobile = g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].mobj;
			if (subsystemIdx < meshCount) {
				int meshIdx;
				uint8_t* componentHp;

				meshIdx = 0;
				componentHp = targetMobile->pCraft->componentHp;
				do {
					if (*componentHp != 0) {
						MeshType meshType;

						meshType = ModelMesh_GetObjectTypeMeshType(targetType, meshIdx);
						if ((meshType == MESH_WeaponSystem1 || meshType == MESH_WeaponSystem2) &&
							Targeting_ScoreCandidate(g_players[playerIdx].currentTargetObjectIdx, 1,
													 playerIdx, subsystemIdx)) {
							if (g_targetAngleScore < bestAngle) {
								bestAngleIndex = subsystemIdx;
								bestAngle = g_targetAngleScore;
							}
						}
					}
					++subsystemIdx;
					++meshIdx;
					++componentHp;
				} while (subsystemIdx < meshCount);
			}
		}
	}

	if (bestAngleIndex != 0xffffu) {
		g_players[playerIdx].selectedTargetComponent = (int16_t)bestAngleIndex;
	}

	return priorityObjIdx;
}

// FUNCTION: XWA 0x502A60
uint16_t Player_CycleTargetAnyIFF(uint16_t startObjIdx, int direction, int playerIdx) {
	uint16_t remaining;

	remaining = (uint16_t)(g_regionStaticObjectSlotEnd - g_activeRegionObjectSlotStart);
	while (remaining-- != 0) {
		ObjectRecord* obj;

		startObjIdx += direction;
		if (startObjIdx >= 0x8000u || startObjIdx < g_activeRegionObjectSlotStart) {
			startObjIdx = (uint16_t)(g_regionStaticObjectSlotEnd - 1);
		} else if (startObjIdx >= g_regionStaticObjectSlotEnd) {
			startObjIdx = (uint16_t)g_activeRegionObjectSlotStart;
		}
		if (startObjIdx == g_players[playerIdx].objectIndex) {
			continue;
		}

		obj = &g_objectTable[startObjIdx];
		if (g_provingGroundsModeActive) {
			int checkpointObjIdx;

			if (g_yardContext.playerChallengeStates[playerIdx].nextCourseSide == 1) {
				checkpointObjIdx = g_yardContext
									   .courseSide1Checkpoints[g_yardContext.playerChallengeStates[playerIdx]
																   .nextCheckpointIdx]
									   .objectIdx;
			} else {
				checkpointObjIdx = g_yardContext
									   .courseSide2Checkpoints[g_yardContext.playerChallengeStates[playerIdx]
																   .nextCheckpointIdx]
									   .objectIdx;
			}
			if (checkpointObjIdx != startObjIdx && obj->objectType >= OBJ_ChuteMouth &&
				obj->objectType <= OBJ_MoltenBlock) {
				continue;
			}
		}
		if (obj->objectType == OBJ_None ||
			(g_objectTypes[obj->objectType].flags & OBJECT_TYPE_FLAG_FILM_OVERLAY_SELECTABLE) == 0) {
			continue;
		}
		if (obj->mobj == NULL) {
			return startObjIdx;
		}
		if (obj->genusId == GENUS_Explosion) {
			continue;
		}
		if (Object_HasActiveDecoyBeam(startObjIdx) ||
			g_missionFlightGroups[obj->flightGroupIdx].fg.status1 == 27) {
			continue;
		}

		if (obj->mobj->state != 0) {
			return startObjIdx;
		}
		g_curCraft = obj->mobj->pCraft;
		if (g_curCraft->craftState != CRAFT_STATE_DYING && g_curCraft->craftState != CRAFT_STATE_DESTROYED &&
			g_curCraft->craftState != CRAFT_STATE_IN_HYPERSPACE) {
			return startObjIdx;
		}
	}

	return 0xffffu;
}

// FUNCTION: XWA 0x502C50
uint16_t Player_CycleTarget(uint16_t startObjIdx, int direction, int playerIdx, int iffCategory,
							char modeFlags) {
	uint32_t firstObjIdx;
	uint32_t endObjIdx;
	uint32_t remaining;
	uint16_t objectCount;
	ObjectRecord* obj;
	MobileObject* mobj;

	firstObjIdx = g_activeRegionObjectSlotStart;
	endObjIdx = g_regionStaticObjectSlotEnd;
	remaining = endObjIdx;
	remaining -= firstObjIdx;
	objectCount = (uint16_t)remaining;
	remaining += 0xffffu;
	if (objectCount == 0) {
		return 0xffffu;
	}
	for (;;) {
		startObjIdx += direction;
		if ((uint16_t)startObjIdx >= 0x8000u || (uint16_t)startObjIdx < firstObjIdx) {
			startObjIdx = (int)(endObjIdx - 1);
		} else if ((uint16_t)startObjIdx >= endObjIdx) {
			startObjIdx = (int)firstObjIdx;
		}
		if ((uint16_t)startObjIdx != g_players[playerIdx].objectIndex &&
			((modeFlags & 4) == 0 || (uint16_t)startObjIdx < g_projectileObjectSlotStart ||
			 (uint16_t)startObjIdx >= g_projectileObjectSlotEnd) &&
			((modeFlags & 2) == 0 || (uint16_t)startObjIdx < g_objScanStart)) {
			uint16_t objectType;

			obj = &g_objectTable[(uint16_t)startObjIdx];
			objectType = g_objectTable[(uint16_t)startObjIdx].objectType;
			if (objectType != OBJ_None &&
				(g_objectTypes[(uint16_t)objectType].flags & OBJECT_TYPE_FLAG_FILM_OVERLAY_SELECTABLE) != 0 &&
				((modeFlags & 1) == 0 || obj->genusId != GENUS_Mine)) {
				int team;
				int playerIff;

				mobj = obj->mobj;
				if (mobj == NULL) {
					team = g_missionFlightGroups[obj->flightGroupIdx].fg.team;
				} else {
					team = mobj->team;
				}

				switch (iffCategory) {
					case 0:
						goto target_iff_matches;
					case 1:
						playerIff = (uint16_t)g_players[playerIdx].playerIff;
						if (team != playerIff) {
							break;
						}
						goto target_iff_matches;
					case 2:
						playerIff = (uint16_t)g_players[playerIdx].playerIff;
						if (team == playerIff) {
							goto target_iff_matches;
						}
						if (g_missionTeams[playerIff].allies[team] != 1) {
							break;
						}
						goto target_iff_matches;
					case 3:
						playerIff = (uint16_t)g_players[playerIdx].playerIff;
						if (team == playerIff) {
							break;
						}
						if (g_missionTeams[playerIff].allies[team] != 0) {
							break;
						}
						goto target_iff_matches;
					case 4:
						if (obj->playerOwnerIdx == -1) {
							break;
						}
						goto target_iff_matches;
					case 5:
						playerIff = (uint16_t)g_players[playerIdx].playerIff;
						if (team == playerIff) {
							break;
						}
						if (g_missionTeams[playerIff].allies[team] == 1) {
							break;
						}
						if (team == (uint16_t)g_players[playerIdx].playerIff ||
							g_missionTeams[(uint16_t)g_players[playerIdx].playerIff].allies[team] != 0) {
							goto target_iff_matches;
						}
						break;
					default:
					target_iff_matches:
						if (mobj == NULL) {
							return (uint16_t)startObjIdx;
						}

						if (obj->genusId != GENUS_Explosion &&
							!Object_HasActiveDecoyBeam((uint16_t)startObjIdx) &&
							g_missionFlightGroups[obj->flightGroupIdx].fg.status1 != 27) {
							if (mobj->state != 0) {
								return (uint16_t)startObjIdx;
							}

							g_curCraft = mobj->pCraft;
							if (g_curCraft->craftState != CRAFT_STATE_DYING &&
								g_curCraft->craftState != CRAFT_STATE_DESTROYED &&
								g_curCraft->craftState != CRAFT_STATE_IN_HYPERSPACE) {
								return (uint16_t)startObjIdx;
							}
						}
						break;
				}
			}
		}

		objectCount = (uint16_t)remaining;
		remaining += 0xffffu;
		if (objectCount == 0) {
			return 0xffffu;
		}
		endObjIdx = g_regionStaticObjectSlotEnd;
		firstObjIdx = g_activeRegionObjectSlotStart;
	}
}

// FUNCTION: XWA 0x502F50
int16_t Targeting_ScoreCandidate(uint16_t candidateObjIdx, int16_t mode, int playerIdx,
								 uint16_t subSystemIdx) {
	ObjectRecord* playerObj;
	unsigned int candidateRef;
	int deltaX;
	int deltaY;
	int deltaZ;
	int forwardScore;
	int shift;
	int sideScore;
	int upScore;
	int weightedUpScore;
	int maxBoundsExtent;
	int boundsScore;

	g_targetAngleScore = 0xffffu;

	if (g_players[playerIdx].objectIndex == 0xffff) {
		return false;
	}

	candidateRef = (uint16_t)candidateObjIdx;
	pai_ObjectRefUpdateApproxRangeScore(candidateRef, (unsigned int)g_players[playerIdx].objectIndex);

	if ((uint32_t)g_targetRangeScore < 0xa0000u) {
		Mission_ResolveObjectOrMissionPointWorldLoc(candidateRef, 0, 0, 0);
		if ((uint16_t)candidateObjIdx == (uint16_t)g_players[playerIdx].currentTargetObjectIdx) {
			if (g_objectTable[candidateRef].objectType != 0) {
				if (candidateRef >= (uint32_t)g_activeRegionObjectSlotStart &&
					candidateRef < (uint32_t)g_activeRegionCraftObjectSlotEnd &&
					g_objectTable[candidateRef].mobj->pCraft != NULL) {
					int targetX;
					int targetY;
					int targetZ;

					if (subSystemIdx != 0xffffu) {
						pai_RotateLocalVectorToWorldScratch(
							&g_objectTable[candidateRef],
							ModelMesh_GetCenterX(g_objectTable[candidateRef].objectType, subSystemIdx),
							ModelMesh_GetCenterZ(g_objectTable[candidateRef].objectType, subSystemIdx),
							-ModelMesh_GetCenterY(g_objectTable[candidateRef].objectType, subSystemIdx));
						worldlocx += g_rotatedX;
						worldlocy += g_rotatedY;
						worldlocz += g_rotatedZ;
						targetX = worldlocx;
						targetY = worldlocy;
						targetZ = worldlocz;
					} else {
						targetX = worldlocx;
						targetY = worldlocy;
						targetZ = worldlocz;
					}

					g_targetRangeScore = collide_roughdistance3d(
						targetX - g_objectTable[g_players[playerIdx].objectIndex].world_x,
						targetY - g_objectTable[g_players[playerIdx].objectIndex].world_y,
						targetZ - g_objectTable[g_players[playerIdx].objectIndex].world_z);
				}
			}
		}

		shift = 4;
		playerObj = &g_objectTable[g_players[playerIdx].objectIndex];
		deltaX = (worldlocx - playerObj->world_x) >> 4;
		deltaY = (worldlocy - playerObj->world_y) >> 4;
		deltaZ = (worldlocz - playerObj->world_z) >> 4;
	} else {
		Mission_ResolveObjectOrMissionPointWorldLoc(candidateRef, 0, 0, 0);
		shift = 8;
		playerObj = &g_objectTable[g_players[playerIdx].objectIndex];
		deltaX = (worldlocx - playerObj->world_x) >> 8;
		deltaY = (worldlocy - playerObj->world_y) >> 8;
		deltaZ = (worldlocz - playerObj->world_z) >> 8;
	}

	if (playerObj->mobj->orientMatrixDirty) {
		FVIEW_calcrotatemove(playerObj->pitch, playerObj->yaw, playerObj);
		FVIEW_calcrotateorient(g_objectTable[g_players[playerIdx].objectIndex].roll,
							   g_objectTable[g_players[playerIdx].objectIndex].angleD,
							   &g_objectTable[g_players[playerIdx].objectIndex]);
	}

	if (g_players[playerIdx].currentSeatIdx != 0) {
		forwardScore = Math_MulQ15((int16_t)deltaX, g_players[playerIdx].turretCamMat[0]) +
					   Math_MulQ15((int16_t)deltaY, g_players[playerIdx].turretCamMat[1]) +
					   Math_MulQ15((int16_t)deltaZ, g_players[playerIdx].turretCamMat[2]);
	} else {
		forwardScore =
			Math_MulQ15((int16_t)deltaX, g_objectTable[g_players[playerIdx].objectIndex].mobj->cachedFwdX) +
			Math_MulQ15((int16_t)deltaY, g_objectTable[g_players[playerIdx].objectIndex].mobj->cachedFwdY) +
			Math_MulQ15((int16_t)deltaZ, g_objectTable[g_players[playerIdx].objectIndex].mobj->cachedFwdZ);
	}

	if (forwardScore <= 0 || forwardScore > 0x20000) {
		return false;
	}

	if (mode != 0 && forwardScore < 0x2000) {
		++shift;
	}

	if (g_players[playerIdx].currentSeatIdx != 0) {
		sideScore = Math_MulQ15((int16_t)deltaX, g_players[playerIdx].turretCamMat[3]) +
					Math_MulQ15((int16_t)deltaY, g_players[playerIdx].turretCamMat[4]) +
					Math_MulQ15((int16_t)deltaZ, g_players[playerIdx].turretCamMat[5]);
	} else {
		sideScore =
			Math_MulQ15((int16_t)deltaX, g_objectTable[g_players[playerIdx].objectIndex].mobj->cachedSideX) +
			Math_MulQ15((int16_t)deltaY, g_objectTable[g_players[playerIdx].objectIndex].mobj->cachedSideY) +
			Math_MulQ15((int16_t)deltaZ, g_objectTable[g_players[playerIdx].objectIndex].mobj->cachedSideZ);
	}

	if (sideScore < 0) {
		sideScore = -sideScore;
	}

	sideScore = Math_RatioQ8Saturated(sideScore, forwardScore);
	if (sideScore > 160) {
		return false;
	}

	if (g_players[playerIdx].currentSeatIdx != 0) {
		upScore = Math_MulQ15((int16_t)deltaX, g_players[playerIdx].turretCamMat[6]) +
				  Math_MulQ15((int16_t)deltaY, g_players[playerIdx].turretCamMat[7]) +
				  Math_MulQ15((int16_t)deltaZ, g_players[playerIdx].turretCamMat[8]);
	} else {
		upScore =
			Math_MulQ15((int16_t)deltaX, g_objectTable[g_players[playerIdx].objectIndex].mobj->cachedUpX) +
			Math_MulQ15((int16_t)deltaY, g_objectTable[g_players[playerIdx].objectIndex].mobj->cachedUpY) +
			Math_MulQ15((int16_t)deltaZ, g_objectTable[g_players[playerIdx].objectIndex].mobj->cachedUpZ);
	}

	if (upScore < 0) {
		upScore = -upScore;
	}

	upScore = Math_RatioQ8Saturated(upScore, forwardScore);
	if (upScore > 100) {
		return false;
	}

	weightedUpScore = (29789 * upScore * 2) >> 16;
	if (g_objectTable[candidateRef].mobj != NULL) {
		if (g_objectTable[candidateRef].mobj->pCraft != NULL) {
			ModelDef* modelDef;

			modelDef = &g_modelDefs[g_objectTable[candidateRef].mobj->pCraft->modelDefIndex];
			maxBoundsExtent =
				((int16_t)(modelDef->boundSizeX + modelDef->boundSizeY + modelDef->boundSizeZ) / 3)
				<< (uint8_t)modelDef->boundSizeShift;
		} else {
			maxBoundsExtent = g_objectTypes[(uint16_t)g_objectTable[candidateRef].objectType].maxBoundsExtent;
		}
	} else {
		maxBoundsExtent = g_objectTypes[(uint16_t)g_objectTable[candidateRef].objectType].maxBoundsExtent;
	}

	boundsScore = maxBoundsExtent >> shift;
	boundsScore = Math_RatioQ8Saturated(boundsScore, forwardScore);
	if (boundsScore <= 0) {
		boundsScore = 1;
	}

	if (mode == 0) {
		boundsScore *= 3;
		if (boundsScore < 10) {
			boundsScore = 9;
		}
	}

	g_targetAngleScore = (uint16_t)(weightedUpScore + sideScore);
	if (sideScore < boundsScore) {
		if (weightedUpScore < boundsScore) {
			return (int16_t)1;
		}
	}
	return (int16_t)0;
}

// FUNCTION: XWA 0x5036F0
void Targeting_DrawSceneObjectBoxes(void) {
	uint8_t missionType;
	int leadingTeam;
	int leadingScore;
	uint32_t teamIdx;
	uint32_t objectIdx;

	missionType = g_missionHeader.body.missionType;
	leadingTeam = 10;
	if ((missionType == XWA_MISSION_TYPE_QUICK_START || missionType == XWA_MISSION_TYPE_SKIRMISH) &&
		g_missionHeader.body.goalsUnimportant) {
		leadingScore = 0;
		for (teamIdx = 0; teamIdx < 8; ++teamIdx) {
			int score;

			score = g_missionFlightRuntimeState.teamScores[TEAM_SCORE_MISSION][teamIdx] +
					g_missionFlightRuntimeState.teamScores[TEAM_SCORE_BONUS_TENTHS][teamIdx];
			if (score > leadingScore) {
				leadingScore = score;
				leadingTeam = teamIdx;
			}
		}
	}

	objectIdx = g_activeRegionObjectSlotStart;
	if (objectIdx >= g_activeRegionCraftObjectSlotEnd) {
		return;
	}
	do {
		MobileObject* mobj;
		ObjectRecord* obj;
		uint8_t colorIndex;
		int playerIff;
		int objTeam;
		int objTeamScore;

		obj = &g_objectTable[objectIdx];
		if (obj->objectType == 0) {
			continue;
		}
		if (g_players[g_localPlayer].objectIndex == (int)objectIdx) {
			continue;
		}
		if (obj->objectType >= 0x196u && obj->objectType <= 0x1a1u) {
			continue;
		}

		mobj = obj->mobj;
		colorIndex = 0;
		objTeam = (uint8_t)mobj->team;
		objTeamScore = g_missionFlightRuntimeState.teamScores[TEAM_SCORE_MISSION][objTeam] +
					   g_missionFlightRuntimeState.teamScores[TEAM_SCORE_BONUS_TENTHS][objTeam];
		if ((g_missionHeader.body.missionType == XWA_MISSION_TYPE_QUICK_START ||
			 g_missionHeader.body.missionType == XWA_MISSION_TYPE_SKIRMISH) &&
			objTeam == (uint16_t)g_players[g_localPlayer].playerIff && obj->genusId == 0) {
			colorIndex = 47;
		} else {
			playerIff = (uint16_t)g_players[g_localPlayer].playerIff;
			if (leadingTeam == 10 || objTeamScore != leadingScore) {
				if (obj->playerOwnerIdx != -1 && obj->playerOwnerIdx != g_localPlayer) {
					if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_QUICK_START) {
						playerIff = (uint16_t)g_players[g_localPlayer].playerIff;
						if (g_objectTable[(uint16_t)objectIdx].mobj != NULL) {
							objTeam = g_objectTable[(uint16_t)objectIdx].mobj->team;
						} else {
							objTeam = g_missionFlightGroups[g_objectTable[(uint16_t)objectIdx].flightGroupIdx]
										  .fg.team;
						}
						colorIndex =
							objTeam == playerIff || g_missionTeams[playerIff].allies[objTeam] ? 211 : 51;
					} else {
						switch ((uint8_t)mobj->iff) {
							case 0:
								colorIndex = 63;
								break;
							case 1:
							case 4:
								colorIndex = 55;
								break;
							case 2:
								colorIndex = 51;
								break;
							default:
								colorIndex = 59;
								break;
						}
					}
				}
			} else {
				colorIndex = 212;
			}
		}

		if (colorIndex == 0) {
			continue;
		}

		{
			CraftData* craft;

			craft = mobj->pCraft;
			if (!g_flightLocatePlayersEnabled) {
				playerIff = (uint16_t)g_players[g_localPlayer].playerIff;
				if ((int8_t)craft->iffVisibility[playerIff] <= 0) {
					if (g_objectTable[(uint16_t)objectIdx].mobj != NULL) {
						objTeam = g_objectTable[(uint16_t)objectIdx].mobj->team;
					} else {
						objTeam =
							g_missionFlightGroups[g_objectTable[(uint16_t)objectIdx].flightGroupIdx].fg.team;
					}
					if (objTeam != playerIff && !g_missionTeams[playerIff].allies[objTeam]) {
						continue;
					}
				}
			}
		}

		if (!Object_HasActiveDecoyBeam((uint16_t)objectIdx)) {
			if ((uint16_t)g_players[g_localPlayer].currentTargetObjectIdx != objectIdx) {
				Targeting_DrawObjectBox((uint16_t)objectIdx, 0xffffu, colorIndex);
			}
		}
	} while (++objectIdx < g_activeRegionCraftObjectSlotEnd);
}

// FUNCTION: XWA 0x503A30
void Targeting_DrawObjectBox(uint16_t objectIdx, uint16_t componentIdx, uint8_t colorIndex) {
	int worldX;
	int worldY;
	int worldZ;
	int relX;
	int relY;
	int relZ;
	int objViewX;
	int objViewY;
	int objViewZ;
	int screenX;
	int screenY;
	int extent;
	int minBoxSize;
	int maxBoxSize;
	int boxWidth;
	int boxHeight;
	int playerIdx;
	int objectRef;
	int componentRef;
	int rotatedX;
	int rotatedY;
	int rotatedZ;

	if (objectIdx == 0xffffu || g_replayViewMode ||
		!g_players[g_localPlayer].hyperspaceRuntime.targetBoxEnabled) {
		return;
	}

#ifdef XWA_MODERN
	{
		const ObjectRecord* captureObj = &g_objectTable[objectIdx];
		const int captureExtent =
			componentIdx == 0xffffu
				? Targeting_GetObjectBoxExtent(objectIdx)
				: ModelMesh_GetComponentMaxExtent((uint16_t)captureObj->objectType, componentIdx) / 3;
		const PlayerData* capturePlayer = &g_players[g_localPlayer];
		/* The classic component-size branch only compares the component index.
		 * Keep that exact test, even when another object's box uses the same
		 * component index. For a whole-object box, `selected` is only for
		 * diagnostics. */
		const int selected = componentIdx == 0xffffu
								 ? objectIdx == (uint16_t)capturePlayer->currentTargetObjectIdx
								 : componentIdx == (uint16_t)capturePlayer->selectedTargetComponent;
		XwaSnapshotHud_NoteTargetBox(objectIdx, captureObj->objectSignature, componentIdx, colorIndex,
									 selected, captureExtent);
	}
#endif

	objectRef = objectIdx;
	componentRef = componentIdx;
	Mission_ResolveObjectOrMissionPointWorldLoc(objectRef, 0, 0, 0);

	if (componentRef != 0xffff) {
		pai_RotateLocalVectorToWorldScratch(
			&g_objectTable[objectRef],
			ModelMesh_GetCenterX(g_objectTable[objectRef].objectType, componentRef),
			ModelMesh_GetCenterZ(g_objectTable[objectRef].objectType, componentRef),
			-ModelMesh_GetCenterY(g_objectTable[objectRef].objectType, componentRef));
		rotatedY = g_rotatedY;
		rotatedX = g_rotatedX;
		rotatedZ = g_rotatedZ;
		worldY = worldlocy + rotatedY;
		worldX = worldlocx + rotatedX;
		worldZ = worldlocz + rotatedZ;
		worldlocx = worldX;
		worldlocy = worldY;
		worldlocz = worldZ;
	} else {
		worldX = worldlocx;
		worldY = worldlocy;
		worldZ = worldlocz;
	}

	relX = worldX - g_players[g_localPlayer].viewState.savedTargetX;
	relY = worldY - g_players[g_localPlayer].viewState.savedTargetY;
	relZ = worldZ - g_players[g_localPlayer].viewState.savedTargetZ;
	objViewZ = TRANSFM2_CamMatDotRow2(relX, relY, relZ);
	if (objViewZ > 0) {
		objViewX = TRANSFM2_CamMatDotRow0(relX, relY, relZ);
		objViewY = TRANSFM2_CamMatDotRow1(relX, relY, relZ);
		screenX = TRANSFM2_ProjectScreenX(objViewX, objViewZ);
		screenY = TRANSFM2_ProjectScreenY(objViewY, objViewZ);
	}
	if (objViewZ <= 0) {
		return;
	}

	if (componentRef != 0xffff) {
		MeshType meshType;
		int componentExtent;

		componentExtent = ModelMesh_GetComponentMaxExtent(g_objectTable[objectRef].objectType, componentRef);
		meshType = ModelMesh_GetObjectTypeMeshType(g_objectTable[objectRef].objectType, componentRef);
		if (meshType == MESH_WeaponSystem1 || meshType == MESH_WeaponSystem2) {
			extent = componentExtent / 3;
		} else {
			extent = componentExtent / 3;
		}

		playerIdx = g_localPlayer;
		if (g_players[playerIdx].selectedTargetComponent != (int16_t)componentRef) {
			if (objViewZ > 0x8000) {
				extent = 0;
			}
			minBoxSize = 1;
		} else {
			minBoxSize = 2;
		}
	} else {
		extent = Targeting_GetObjectBoxExtent(objectRef);
		playerIdx = g_localPlayer;
		minBoxSize = 8;
	}

	boxHeight = (int)((uint32_t)(g_projScaleInt * extent) / (uint32_t)objViewZ);
	maxBoxSize = (int)(((uint32_t)g_screenWidth >> 2) + ((uint32_t)g_screenWidth >> 1));
	if (boxHeight < minBoxSize) {
		boxHeight = minBoxSize;
	}
	if (boxHeight > maxBoxSize) {
		boxHeight = maxBoxSize;
	}
	if (componentRef != 0xffff) {
		boxWidth = boxHeight;
	} else {
		boxWidth = boxHeight + 8;
		boxHeight += 8;
	}

	if (g_players[playerIdx].mapCameraState) {
		FlightMap_DrawObjectBoxCorners(screenX - boxWidth / 2, screenY - boxHeight / 2, boxWidth, boxHeight,
									   colorIndex);
		return;
	}

	if (objViewZ > 1024) {
		objViewZ -= 1024;
	}
	Hud_DrawBoxInXTrans(screenX - boxWidth / 2, screenY - boxHeight / 2, boxWidth, boxHeight, colorIndex,
						objViewZ);
}

// FUNCTION: XWA 0x503D60
int Targeting_GetObjectBoxExtent(int objectIdx) {
	ObjectRecord* obj;
	MobileObject* mobj;
	CraftData* craft;
	int modelIndex;
	int extent;

	mobj = g_objectTable[objectIdx].mobj;
	obj = &g_objectTable[objectIdx];
	if (mobj != NULL) {
		craft = mobj->pCraft;
		if (craft != NULL) {
			modelIndex = craft->modelDefIndex;
			if (modelIndex != 0xffff) {
				extent = ((int16_t)g_modelDefs[modelIndex].boundSizeZ +
						  (int16_t)g_modelDefs[modelIndex].boundSizeY +
						  (int16_t)g_modelDefs[modelIndex].boundSizeX) /
						 3;
				extent <<= (uint8_t)g_modelDefs[modelIndex].boundSizeShift;
				return extent;
			}
			return g_objectTypes[(uint16_t)obj->objectType].maxBoundsExtent;
		}
		return g_objectTypes[(uint16_t)obj->objectType].maxBoundsExtent;
	}

	return g_objectTypes[(uint16_t)obj->objectType].maxBoundsExtent;
}

// FUNCTION: XWA 0x503E10
void Player_SetTarget(uint16_t newTargetObjIdx, unsigned int playerIdx) {
	unsigned int targetObjIdx;
	int playerObjIdx;
	int targetingAvailable;

	if ((uint16_t)newTargetObjIdx == 0xffffu) {
		return;
	}

	targetObjIdx = (uint16_t)newTargetObjIdx;
	if (g_objectTable[targetObjIdx].objectType == OBJ_None) {
		return;
	}
	if (g_objectTable[targetObjIdx].genusId == GENUS_Explosion) {
		return;
	}

	playerObjIdx = g_players[playerIdx].objectIndex;
	if (playerObjIdx == targetObjIdx && !g_inHangarReady) {
		return;
	}

	targetingAvailable = 1;
	if (playerObjIdx != 0xffff) {
		if ((g_objectTable[playerObjIdx].mobj->pCraft->workingSubsystems & 4u) == 0) {
			targetingAvailable = 0;
		}
	}
	if (targetingAvailable) {
#ifdef XWA_MODERN
		/* A mod can change the target select sound. When the map calls this and
		   the mod has a map enter sound, that sound plays instead and the slot
		   is -1. */
		const int targetSelectSlot = XwaCraftSounds_TargetSelect(playerIdx, 75);
#endif
		if ((uint16_t)newTargetObjIdx == (uint16_t)g_players[playerIdx].currentTargetObjectIdx) {
			return;
		}

#ifdef XWA_MODERN
		if (targetSelectSlot != -1) {
			fsfx_PlaySound(targetSelectSlot, 0xffffu, playerIdx);
		}
#else
		fsfx_PlaySound(75, 0xffffu, playerIdx);
#endif
		g_players[playerIdx].currentTargetObjectIdx = (int16_t)newTargetObjIdx;
		g_players[playerIdx].selectedTargetComponent = 0;
		g_players[playerIdx].targetSubState = 0;

		if (targetObjIdx >= g_activeRegionObjectSlotStart &&
			targetObjIdx < g_activeRegionCraftObjectSlotEnd) {
			if (g_players[playerIdx].mapCameraState) {
				int meshCount;
				uint16_t meshIdx;

				meshCount = ModelMesh_GetObjectTypeMeshCount(
					g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].objectType);
				for (meshIdx = 0; meshIdx < meshCount; ++meshIdx) {
					MeshType meshType;

					meshType = ModelMesh_GetObjectTypeMeshType(
						g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].objectType,
						meshIdx);
					if ((meshType == MESH_MainHull || meshType == MESH_Fuselage)
#ifdef XWA_MODERN
						&& OptSynth_ObjectMeshTargetable(
							   (uint16_t)g_players[playerIdx].currentTargetObjectIdx, meshIdx)
#endif
					) {
						g_players[playerIdx].selectedTargetComponent = (int16_t)(uint16_t)meshIdx;
						break;
					}
				}
			} else {
				ObjectRecord* objectTable;
				uint16_t selectedMeshIdx;
				uint16_t targetGenus;
				uint16_t nearestMeshIdx;
				unsigned int bestDistance;

				objectTable = g_objectTable;
				selectedMeshIdx = 0;
				bestDistance = 0x1000000u;
				nearestMeshIdx = 0;
				targetGenus = objectTable[targetObjIdx].genusId;
				if (targetGenus == GENUS_Starship || targetGenus == GENUS_Platform) {
					int meshCount;
					uint16_t meshIdx;

					meshCount = ModelMesh_GetObjectTypeMeshCount(objectTable[targetObjIdx].objectType);
					for (meshIdx = 0; meshIdx < meshCount; ++meshIdx) {
						MeshType meshType;

						meshType =
							ModelMesh_GetObjectTypeMeshType(g_objectTable[targetObjIdx].objectType, meshIdx);
						if ((meshType == MESH_MainHull || meshType == MESH_Fuselage)
#ifdef XWA_MODERN
							&& OptSynth_ObjectMeshTargetable(targetObjIdx, meshIdx)
#endif
						) {
							unsigned int distance;

							distance = Object_DirectionAndDistanceToMeshCenter(
								g_players[playerIdx].objectIndex, newTargetObjIdx, meshIdx);
							if (distance < bestDistance) {
								nearestMeshIdx = (uint16_t)meshIdx;
								bestDistance = distance;
							}
						}
					}
					selectedMeshIdx = nearestMeshIdx;
				} else {
					int meshCount;

					meshCount = ModelMesh_GetObjectTypeMeshCount(objectTable[targetObjIdx].objectType);
					for (;;) {
						MeshType meshType;

						if (selectedMeshIdx >= meshCount) {
							selectedMeshIdx = 0;
							break;
						}
						meshType = ModelMesh_GetObjectTypeMeshType(g_objectTable[targetObjIdx].objectType,
																   selectedMeshIdx);
						if ((meshType == MESH_MainHull || meshType == MESH_Fuselage)
#ifdef XWA_MODERN
							&& OptSynth_ObjectMeshTargetable(targetObjIdx, selectedMeshIdx)
#endif
						) {
							break;
						}
						++selectedMeshIdx;
					}
				}

				g_players[playerIdx].selectedTargetComponent = (int16_t)selectedMeshIdx;
				if (g_provingGroundsModeActive) {
					unsigned int targetObjectType;

					targetObjectType = (uint16_t)g_objectTable[targetObjIdx].objectType;
					switch (targetObjectType) {
						case OBJ_AccelRing2:
							if (g_objectTable[targetObjIdx].mobj->pCraft->componentHp[XWA_MODEL_ROLE(
									targetObjectType, XWA_ROLE_ACCELRING_CORE, 4)] != 0) {
								g_players[playerIdx].selectedTargetComponent =
									(int16_t)XWA_MODEL_ROLE(targetObjectType, XWA_ROLE_ACCELRING_CORE, 4);
							}
							break;
						case OBJ_AccelRing3:
							if (g_objectTable[targetObjIdx].mobj->pCraft->componentHp[XWA_MODEL_ROLE(
									targetObjectType, XWA_ROLE_ACCELRING_CORE, 4)] != 0) {
								g_players[playerIdx].selectedTargetComponent =
									(int16_t)XWA_MODEL_ROLE(targetObjectType, XWA_ROLE_ACCELRING_CORE, 4);
							}
							break;
					}
				}
			}
		}

		g_players[playerIdx].missileLockState = 0;
		playerObjIdx = g_players[playerIdx].objectIndex;
		if (playerObjIdx != 0xffff) {
			CraftData* craft;

			craft = g_objectTable[playerObjIdx].mobj->pCraft;
			craft->warheadLockTicks = 0;
		}

		if (g_players[playerIdx].mapCameraState) {
			msg_BuildTargetDescription((int16_t)newTargetObjIdx, (int)playerIdx, 1, 0);
			return;
		}

		playerObjIdx = g_players[playerIdx].objectIndex;
		if ((g_objectTable[playerObjIdx].mobj->pCraft->activeHudFeatureMask & 1u) == 0) {
			return;
		}

#ifdef XWA_MODERN
		/* The exterior HUD uses the cockpit's HUD view state. */
		if (XwaExteriorHud_HudViewState(playerIdx) == 19 || XwaExteriorHud_HudViewState(playerIdx) == 0 ||
			XwaExteriorHud_HudViewState(g_localPlayer) == 20) {
#else
		if (g_players[playerIdx].viewState.hudStateLive == 19 ||
			g_players[playerIdx].viewState.hudStateLive == 0 ||
			g_players[g_localPlayer].viewState.hudStateLive == 20) {
#endif
			msg_BuildTargetDescription((int16_t)newTargetObjIdx, (int)playerIdx, 1, 0);
		}
	} else {
		g_msgArgTable[0] = MSG_TARGCOMPUTER;
		g_msgArgTable[1] = MSG_DAMAGED;
		msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
	}
}

// FUNCTION: XWA 0x5041C0
unsigned int Object_DirectionAndDistanceToMeshCenter(uint16_t fromObjIdx, uint16_t targetObjIdx,
													 unsigned int meshIdx) {
	int fromWorldX;
	int fromWorldY;
	int fromWorldZ;
	int targetWorldX;
	int targetWorldY;
	int targetWorldZ;
	uint16_t targetObjectType;
	int dx;
	int dy;
	int dz;

	fromWorldX = g_objectTable[fromObjIdx].world_x;
	fromWorldY = g_objectTable[fromObjIdx].world_y;
	fromWorldZ = g_objectTable[fromObjIdx].world_z;

	Mission_ResolveObjectOrMissionPointWorldLoc(targetObjIdx, 0, 0, 0);
	targetWorldX = worldlocx;
	targetWorldY = worldlocy;
	targetWorldZ = worldlocz;

	targetObjectType = g_objectTable[targetObjIdx].objectType;
	g_rotatedX = ModelMesh_GetCenterX(targetObjectType, (int)meshIdx);
	g_rotatedY = ModelMesh_GetCenterZ(targetObjectType, (int)meshIdx);
	g_rotatedZ = -ModelMesh_GetCenterY(targetObjectType, (int)meshIdx);
	pai_RotateLocalVectorToWorldScratch(&g_objectTable[targetObjIdx], g_rotatedX, g_rotatedY, g_rotatedZ);

	dx = g_rotatedX + targetWorldX - fromWorldX;
	dy = g_rotatedY + targetWorldY - fromWorldY;
	dz = g_rotatedZ + targetWorldZ - fromWorldZ;
	trig2_ctop(dx, dy, dz);
	return (unsigned int)collide_roughdistance3d(dx, dy, dz);
}

// FUNCTION: XWA 0x5042F0
void USER_calcdeltapitch(int16_t pitchQ16, int16_t negYawQ16, uint16_t shipObjIdx) {
	int yawRawQ16;
	int yawNegQ16;
	int newPitchQ16;
	int16_t cosYaw;
	int16_t sinYaw;
	int16_t cosPitch;
	int16_t sinPitch;
	int16_t cosPitchSinYaw;
	int16_t sinPitchSinYaw;
	int negSinYaw;
	int16_t cosPitchCosYaw;
	int16_t sinPitchCosYaw;
	int negSinPitch;
	int16_t newX;
	int16_t newY;
	int16_t newZ;
	int rollQ16;

#ifdef XWA_MODERN
	/* The original math below locks up when the craft points straight up or down. */
	XwaOrientation_TurnObject(shipObjIdx, pitchQ16, negYawQ16);
	return;
#endif
	if (g_objectTable[shipObjIdx].mobj->orientMatrixDirty) {
		FVIEW_calcrotatemove(g_objectTable[shipObjIdx].pitch, g_objectTable[shipObjIdx].yaw,
							 &g_objectTable[shipObjIdx]);
		FVIEW_calcrotateorient(g_objectTable[shipObjIdx].roll, g_objectTable[shipObjIdx].angleD,
							   &g_objectTable[shipObjIdx]);
	}

	g_curMatR2_X = -g_objectTable[shipObjIdx].mobj->cachedFwdX;
	g_curMatR2_Y = -g_objectTable[shipObjIdx].mobj->cachedFwdY;
	g_curMatR2_Z = -g_objectTable[shipObjIdx].mobj->cachedFwdZ;
	g_curMatR1_X = g_objectTable[shipObjIdx].mobj->cachedUpX;
	g_curMatR1_Y = g_objectTable[shipObjIdx].mobj->cachedUpY;
	g_curMatR1_Z = g_objectTable[shipObjIdx].mobj->cachedUpZ;
	g_curMatR0_X = g_objectTable[shipObjIdx].mobj->cachedSideX;
	g_curMatR0_Y = g_objectTable[shipObjIdx].mobj->cachedSideY;
	g_curMatR0_Z = g_objectTable[shipObjIdx].mobj->cachedSideZ;

	FVIEW_transformaxes(g_curMatR0_X, g_curMatR0_Y, g_curMatR0_Z, pitchQ16);
	FVIEW_transformaxes(g_curMatR1_X, g_curMatR1_Y, g_curMatR1_Z, negYawQ16);

	newPitchQ16 = trig2_w_arcsin(-g_curMatR2_Z);
	g_objectTable[shipObjIdx].pitch = (uint16_t)newPitchQ16;
	yawRawQ16 = trig2_arctan(g_curMatR2_X, -g_curMatR2_Y);
	yawNegQ16 = -yawRawQ16;

	cosYaw = trig2_getsignedcos((int16_t)yawNegQ16);
	sinYaw = trig2_getsignedsin((int16_t)yawNegQ16);
	cosPitch = trig2_getsignedcos((int16_t)newPitchQ16);
	sinPitch = trig2_getsignedsin((int16_t)newPitchQ16);
	cosPitchSinYaw = (int16_t)Math_MulQ15(sinYaw, cosPitch);
	sinPitchSinYaw = (int16_t)Math_MulQ15(sinYaw, sinPitch);
	cosPitchCosYaw = (int16_t)Math_MulQ15(cosYaw, cosPitch);
	sinPitchCosYaw = (int16_t)Math_MulQ15(cosYaw, sinPitch);
	negSinYaw = (int16_t)-sinYaw;
	negSinPitch = (int16_t)-sinPitch;

	newX = (int16_t)Math_Dot3Q15Wrapped(g_curMatR0_X, g_curMatR0_Y, g_curMatR0_Z, cosYaw, negSinYaw, 0);
	newY = (int16_t)Math_Dot3Q15Wrapped(g_curMatR0_X, g_curMatR0_Y, g_curMatR0_Z, cosPitchSinYaw,
										cosPitchCosYaw, negSinPitch);
	newZ = (int16_t)Math_Dot3Q15Wrapped(g_curMatR0_X, g_curMatR0_Y, g_curMatR0_Z, sinPitchSinYaw,
										sinPitchCosYaw, cosPitch);
	g_curMatR0_X = newX;
	g_curMatR0_Y = newY;
	g_curMatR0_Z = newZ;

	newX = (int16_t)Math_Dot3Q15Wrapped(g_curMatR1_X, g_curMatR1_Y, g_curMatR1_Z, cosYaw, negSinYaw, 0);
	newY = (int16_t)Math_Dot3Q15Wrapped(g_curMatR1_X, g_curMatR1_Y, g_curMatR1_Z, cosPitchSinYaw,
										cosPitchCosYaw, negSinPitch);
	newZ = (int16_t)Math_Dot3Q15Wrapped(g_curMatR1_X, g_curMatR1_Y, g_curMatR1_Z, sinPitchSinYaw,
										sinPitchCosYaw, cosPitch);
	g_curMatR1_X = newX;
	g_curMatR1_Y = newY;
	g_curMatR1_Z = newZ;

	newX = (int16_t)Math_Dot3Q15Wrapped(g_curMatR2_X, g_curMatR2_Y, g_curMatR2_Z, cosYaw, negSinYaw, 0);
	newY = (int16_t)Math_Dot3Q15Wrapped(g_curMatR2_X, g_curMatR2_Y, g_curMatR2_Z, cosPitchSinYaw,
										cosPitchCosYaw, negSinPitch);
	newZ = (int16_t)Math_Dot3Q15Wrapped(g_curMatR2_X, g_curMatR2_Y, g_curMatR2_Z, sinPitchSinYaw,
										sinPitchCosYaw, cosPitch);
	g_curMatR2_X = newX;
	g_curMatR2_Y = newY;
	g_curMatR2_Z = newZ;

	rollQ16 = -trig2_arctan(g_curMatR0_Y, g_curMatR0_X);
	g_objectTable[shipObjIdx].yaw = (uint16_t)yawNegQ16;
	g_objectTable[shipObjIdx].roll = (uint16_t)rollQ16;
}

// FUNCTION: XWA 0x5048B0
void Flight_ApplyGraphicsDetailPreset(uint16_t graphicsDetailPreset) {
	g_gameConfig.yardLod[g_flightPlayerCount > 1] = (uint8_t)g_yardLodByGraphicsDetail[graphicsDetailPreset];
	g_debrisDensityLevel = g_debrisDensityByGraphicsDetail[graphicsDetailPreset];
	g_starDensity = g_starDensityByGraphicsDetail[graphicsDetailPreset];
	g_backdropsEnabled = (uint8_t)g_backdropsByGraphicsDetail[graphicsDetailPreset];
	g_debrisEnabled = (uint8_t)g_debrisByGraphicsDetail[graphicsDetailPreset];

	if ((uint16_t)Renderer_IsTextureClampSupported() &&
		(uint8_t)g_hitEffectsByGraphicsDetail[graphicsDetailPreset]) {
		g_hitEffectsEnabled = 1;
	} else {
		g_hitEffectsEnabled = 0;
	}

	g_particleEffectsEnabled = (uint8_t)g_particleEffectsByGraphicsDetail[graphicsDetailPreset];
	g_trailsEnabled = (uint8_t)g_trailsByGraphicsDetail[graphicsDetailPreset];
	g_localLightsLevel = g_localLightsByGraphicsDetail[graphicsDetailPreset];

	if (!g_gameConfig.use3dHardware[g_flightPlayerCount > 1]) {
		g_specularEnabled = g_specularByGraphicsDetail[graphicsDetailPreset];
	} else {
		g_specularEnabled = 0;
	}

	g_dirLightingEnabled = g_dirLightingByGraphicsDetail[graphicsDetailPreset];
	g_gameConfig.debrisDensity[g_flightPlayerCount > 1] = (uint8_t)g_debrisDensityLevel;

	switch (g_starDensity) {
		case 0:
		case 1:
			g_gameConfig.starDensity[g_flightPlayerCount > 1] = 0;
			break;
		case 2:
		case 3:
			g_gameConfig.starDensity[g_flightPlayerCount > 1] = 1;
			break;
		case 4:
			g_gameConfig.starDensity[g_flightPlayerCount > 1] = 2;
			break;
		default:
			break;
	}

	g_gameConfig.backdrop[g_flightPlayerCount > 1] = (uint8_t)g_backdropsEnabled;
	g_gameConfig.debris[g_flightPlayerCount > 1] = (uint8_t)g_debrisEnabled;
	g_gameConfig.hitEffects[g_flightPlayerCount > 1] = (uint8_t)g_hitEffectsEnabled;
	g_gameConfig.particleEffects[g_flightPlayerCount > 1] = (uint8_t)g_particleEffectsEnabled;
	g_gameConfig.trails[g_flightPlayerCount > 1] = (uint8_t)g_trailsEnabled;
	g_gameConfig.engineGlow[g_flightPlayerCount > 1] =
		(uint8_t)g_engineGlowByGraphicsDetail[graphicsDetailPreset];
	g_gameConfig.lensFlare[NetSession_GetPlayerCount() > 1] =
		(uint8_t)g_lensFlareByGraphicsDetail[graphicsDetailPreset];
	g_gameConfig.localLights[g_flightPlayerCount > 1] = (uint8_t)g_localLightsLevel;
	g_gameConfig.specular[g_flightPlayerCount > 1] = (uint8_t)g_specularEnabled;
	g_gameConfig.diffuse[g_flightPlayerCount > 1] = (uint8_t)g_dirLightingEnabled;
}

// FUNCTION: XWA 0x504A70
int8_t Player_CanRadioCommandCraft(unsigned int targetObjIdx, int playerIdx) {
	uint8_t radio;
	uint16_t playerFlightGroupIdx;
	uint8_t targetFlightGroupIdx;

	if (targetObjIdx == 0xffffu) {
		return 0;
	}

	if (targetObjIdx >= g_activeRegionCraftObjectSlotEnd) {
		return 0;
	}

	if (g_objectTable[targetObjIdx].playerOwnerIdx != -1) {
		return 0;
	}

	if (g_objectTable[targetObjIdx].mobj != NULL) {
		g_curCraft = g_objectTable[targetObjIdx].mobj->pCraft;
		if (g_curCraft != NULL) {
			if (g_curCraft->craftState != CRAFT_STATE_NORMAL) {
				return 0;
			}

			if (g_curCraft->workingSubsystems == 0) {
				return 0;
			}
		}
	}

	targetFlightGroupIdx = g_objectTable[targetObjIdx].flightGroupIdx;
	radio = g_missionFlightGroups[targetFlightGroupIdx].fg.radio;
	if (radio == 0) {
		return 0;
	}

	playerFlightGroupIdx = g_players[playerIdx].boundFlightGroupIdx;
	if (targetFlightGroupIdx == playerFlightGroupIdx) {
		return 1;
	}

	if (g_missionFlightGroups[targetFlightGroupIdx].fg.team == g_players[playerIdx].playerIff) {
		return 1;
	}

	if (g_missionFlightGroups[targetFlightGroupIdx].fg.globalUnit != 0 &&
		g_missionFlightGroups[targetFlightGroupIdx].fg.globalUnit ==
			g_missionFlightGroups[playerFlightGroupIdx].fg.globalUnit) {
		return 1;
	}

	if (radio == g_missionFlightGroups[playerFlightGroupIdx].fg.playerNumber + 8u) {
		return 1;
	}

	return radio == (uint16_t)g_players[playerIdx].playerIff + 1u;
}

// FUNCTION: XWA 0x504BC0
void Player_IssueAiWingmanTargetOrder(uint16_t targetObjIdx, int wingmanObjIdx, int16_t hudMessageId,
									  uint16_t voiceVariant, int playerIdx) {
	int playerIff;
	ObjectRecord* targetObj;
	MobileObject* targetMobj;
	int targetTeam;
	int16_t commandedCount;
	uint16_t scanObjIdx;
	int objectIdx;
	uint16_t lastCommandedObjIdx;
	CraftData* craft;

	if (targetObjIdx != 0xffffu) {
		playerIff = (uint16_t)g_players[playerIdx].playerIff;
		targetObj = &g_objectTable[targetObjIdx];
		targetMobj = targetObj->mobj;
		if (targetMobj != NULL) {
			targetTeam = targetMobj->team;
		} else {
			targetTeam = g_missionFlightGroups[targetObj->flightGroupIdx].fg.team;
		}
		if (targetTeam == playerIff || g_missionTeams[playerIff].allies[targetTeam] == 1) {
			return;
		}
	}

	if (wingmanObjIdx == 0xffffu) {
		lastCommandedObjIdx = wingmanObjIdx;
		commandedCount = 0;
		scanObjIdx = g_activeRegionObjectSlotStart;
		objectIdx = (uint16_t)g_activeRegionObjectSlotStart;
		if ((uint16_t)g_activeRegionObjectSlotStart < g_activeRegionCraftObjectSlotEnd) {
			do {
				if (objectIdx != g_players[playerIdx].objectIndex) {
					ObjectRecord* scanObj;
					uint8_t scanFlightGroupIdx;

					scanObj = &g_objectTable[objectIdx];
					scanFlightGroupIdx = scanObj->flightGroupIdx;
					if (scanObj->playerOwnerIdx == -1 && scanObj->objectType != OBJ_None &&
						g_missionFlightGroups[scanFlightGroupIdx].fg.team == g_players[playerIdx].playerIff) {
						craft = scanObj->mobj->pCraft;
						if (craft->craftState == CRAFT_STATE_NORMAL) {
							int boundPlayerNumber;

							boundPlayerNumber =
								g_missionFlightGroups[(uint16_t)g_players[playerIdx].boundFlightGroupIdx]
									.fg.playerNumber -
								1;
							if (scanFlightGroupIdx == (uint16_t)g_players[playerIdx].boundFlightGroupIdx ||
								((g_missionFlightGroups[scanFlightGroupIdx].fg.globalUnit != 0 &&
								  g_missionFlightGroups[scanFlightGroupIdx].fg.globalUnit ==
									  g_missionFlightGroups[(uint16_t)g_players[playerIdx]
																.boundFlightGroupIdx]
										  .fg.globalUnit) ||
								 g_missionFlightGroups[scanFlightGroupIdx].fg.radio ==
									 boundPlayerNumber + 9)) {
								AiController* aiController;

								aiController = pai_GetEffectiveAIController(craft);
								if (hudMessageId != MSG_ACK_IGNORE_TARGET) {
									PlanRecord* pendingPlan;

									pendingPlan = &g_planTable[aiController->pendingPlanId];
									if (strcmp(pendingPlan->name, "nullpln") != 0 &&
										strcmp(pendingPlan->name, "stationaryldrpln") != 0 &&
										strcmp(pendingPlan->name, "stationaryflwpln") != 0 &&
										strcmp(pendingPlan->name, "formldr1pln") != 0 &&
										strcmp(pendingPlan->name, "formflw1pln") != 0 &&
										strcmp(pendingPlan->name, "formevadeldr1pln") != 0 &&
										strcmp(pendingPlan->name, "formevadeflw1pln") != 0 &&
										strcmp(pendingPlan->name, "flyhomeevadepln") != 0 &&
										strcmp(pendingPlan->name, "intohyperspacepln") != 0 &&
										strcmp(pendingPlan->name, "enterhangarpln") != 0) {
										if (strcmp(pendingPlan->name, "craftwaitforgopln") == 0) {
											aiController->pendingPlanId = (uint8_t)aiController->savedPlanId;
											g_curCraft = craft;
											pai_setupcraftcontext(objectIdx);
											pai_ApplyPendingPlanTargetAndManeuver(objectIdx);
										}

										aiController->candidateTargetIdx = targetObjIdx;
										if (targetObjIdx == (uint16_t)craft->playerCommandAvoidTargetObjIdx) {
											craft->playerCommandAvoidTargetObjIdx = -1;
										}
										lastCommandedObjIdx = scanObjIdx;
										++commandedCount;
									}
								} else {
									craft->playerCommandAvoidTargetObjIdx = (int16_t)targetObjIdx;
									if (aiController->candidateTargetIdx == targetObjIdx) {
										aiController->candidateTargetIdx = 0xffffu;
									}
									lastCommandedObjIdx = scanObjIdx;
									++commandedCount;
								}
							}
						}
					}
				}

				++scanObjIdx;
				objectIdx = scanObjIdx;
			} while (scanObjIdx < g_activeRegionCraftObjectSlotEnd);
		}
	} else {
		craft = g_objectTable[wingmanObjIdx].mobj->pCraft;
		if (craft->craftState == CRAFT_STATE_NORMAL) {
			AiController* aiController;

			aiController = pai_GetEffectiveAIController(craft);
			if (hudMessageId != MSG_ACK_IGNORE_TARGET) {
				PlanRecord* pendingPlan;

				pendingPlan = &g_planTable[aiController->pendingPlanId];
				if (strcmp(pendingPlan->name, "nullpln") != 0 &&
					strcmp(pendingPlan->name, "stationaryldrpln") != 0 &&
					strcmp(pendingPlan->name, "stationaryflwpln") != 0 &&
					strcmp(pendingPlan->name, "formldr1pln") != 0 &&
					strcmp(pendingPlan->name, "formflw1pln") != 0 &&
					strcmp(pendingPlan->name, "formevadeldr1pln") != 0 &&
					strcmp(pendingPlan->name, "formevadeflw1pln") != 0 &&
					strcmp(pendingPlan->name, "flyhomeevadepln") != 0 &&
					strcmp(pendingPlan->name, "intohyperspacepln") != 0 &&
					strcmp(pendingPlan->name, "enterhangarpln") != 0) {
					if (strcmp(pendingPlan->name, "craftwaitforgopln") == 0) {
						aiController->pendingPlanId = (uint8_t)aiController->savedPlanId;
						g_curCraft = craft;
						pai_setupcraftcontext(wingmanObjIdx);
						pai_ApplyPendingPlanTargetAndManeuver(wingmanObjIdx);
					}

					aiController->candidateTargetIdx = targetObjIdx;
					if (targetObjIdx == (uint16_t)craft->playerCommandAvoidTargetObjIdx) {
						craft->playerCommandAvoidTargetObjIdx = -1;
					}
				} else {
					return;
				}
			} else {
				craft->playerCommandAvoidTargetObjIdx = (int16_t)targetObjIdx;
				if (aiController->candidateTargetIdx == targetObjIdx) {
					aiController->candidateTargetIdx = 0xffffu;
				}
			}
		}
	}

	if (wingmanObjIdx == 0xffffu) {
		if (playerIdx == g_localPlayer && lastCommandedObjIdx != 0xffffu) {
			craft = g_objectTable[lastCommandedObjIdx].mobj->pCraft;
			if (commandedCount == 1) {
				msg_radioMessage(lastCommandedObjIdx, craft, hudMessageId, voiceVariant, 0);
				return;
			}
			msg_radioMessage(lastCommandedObjIdx, craft, hudMessageId, voiceVariant, 1);
		}
	} else {
		msg_radioMessage(wingmanObjIdx, g_objectTable[wingmanObjIdx].mobj->pCraft, hudMessageId, voiceVariant,
						 0);
	}
}

// FUNCTION: XWA 0x505450
int16_t Player_FindAttackerOfTarget(uint16_t targetObjIdx, int16_t playerObjIdx) {
	uint32_t bestRange;
	uint16_t bestObjIdx;
	uint16_t scanIdx;

	if (targetObjIdx == 0xffffu) {
		return (int16_t)0xffffu;
	}

	bestObjIdx = 0xffffu;
	bestRange = UINT32_MAX;
	for (scanIdx = (uint16_t)g_activeRegionObjectSlotStart; scanIdx < g_activeRegionCraftObjectSlotEnd;
		 ++scanIdx) {
		CraftData* candidateCraft;
		int qualifies;

		if (g_objectTable[scanIdx].objectType == OBJ_None || scanIdx == targetObjIdx ||
			scanIdx == (uint16_t)playerObjIdx || g_objectTable[scanIdx].genusId == GENUS_Explosion) {
			continue;
		}

		qualifies = 0;
		candidateCraft = g_objectTable[scanIdx].mobj->pCraft;
		if (candidateCraft->workingSubsystems == 0 || candidateCraft->craftState != CRAFT_STATE_NORMAL) {
			continue;
		}

		if (Object_HasActiveDecoyBeam(scanIdx)) {
			continue;
		}

		if (g_objectTable[scanIdx].playerOwnerIdx == -1) {
			AiController* ai;

			ai = pai_GetEffectiveAIController(candidateCraft);
			if (ai->targetObjIdx != targetObjIdx) {
				continue;
			}
			if (ai->maneuverMode != 12 && ai->maneuverMode != 23) {
				continue;
			}
			qualifies = 1;
		} else {
			int playerOwnerIdx;

			if ((uint32_t)targetObjIdx >= g_activeRegionObjectSlotStart &&
				(uint32_t)targetObjIdx < g_activeRegionCraftObjectSlotEnd) {
				CraftData* targetCraft;

				targetCraft = g_objectTable[targetObjIdx].mobj->pCraft;
				if (targetCraft->lastAttackerObjIdx == scanIdx) {
					if (g_objectTable[targetObjIdx].playerOwnerIdx != -1) {
						int nowSeconds;

						nowSeconds = Mission_GameTimeToSeconds(g_missionElapsedClock.hours,
															   g_missionElapsedClock.minutes,
															   g_missionElapsedClock.seconds);
						if ((uint16_t)nowSeconds - targetCraft->lastHitTimestamp < 5) {
							qualifies = 1;
						}
					} else {
						qualifies = 1;
					}
				}
			}

			playerOwnerIdx = g_objectTable[scanIdx].playerOwnerIdx;
			if ((uint16_t)g_players[playerOwnerIdx].currentTargetObjectIdx == targetObjIdx) {
				pai_ObjectRefUpdateApproxRangeScore(scanIdx, targetObjIdx);
				if ((uint32_t)g_targetRangeScore < 0x10000u &&
					Targeting_ScoreCandidate(targetObjIdx, 0, playerOwnerIdx, 0xffffu)) {
					qualifies = 1;
				}

				if (candidateCraft->warheadLockTicks != 0) {
					qualifies = 1;
				}
			}
		}

		if (qualifies) {
			pai_ObjectRefDirectionToObjectRef(targetObjIdx, scanIdx);
			if ((uint32_t)trig2_polardistance < bestRange) {
				bestObjIdx = scanIdx;
				bestRange = (uint32_t)trig2_polardistance;
			}
		}
	}

	return (int16_t)bestObjIdx;
}

// FUNCTION: XWA 0x5056F0
void Player_StartPostDestructionState(unsigned int playerIdx, unsigned int killerObjIdx,
									  int killerPlayerIdx) {
	char nameBuffer[64];
	char assistNameBuffer[64];
	ObjectRecord* object;
	MobileObject* mobj;
	int modelIndex;
	int modelForwardOffset;

	g_players[playerIdx].hyperspacePhase = PLAYER_HYPERSPACE_PHASE_NONE;

	if (g_players[playerIdx].mapCameraState) {
		if ((int)playerIdx == g_localPlayer) {
			Hud_ClearReadyMessageQueue();
			g_players[playerIdx].regionSessionId = 1;
		} else {
			g_players[playerIdx].regionSessionId = 1;
		}
		return;
	}

	if (g_filmPlaybackMode && g_filmOverlayActive == 1) {
		g_filmOverlayActive = 0;
		Hud_SyncLocalSoftwareHudMasks(1);
	}

	g_players[playerIdx].viewState.cameraFocusObjIdx = 0xffff;
	g_players[playerIdx].viewState.savedTargetX =
		g_objectTable[g_players[playerIdx].objectIndex].mobj->prevWorldX;
	g_players[playerIdx].viewState.savedTargetY =
		g_objectTable[g_players[playerIdx].objectIndex].mobj->prevWorldY;
	g_players[playerIdx].viewState.savedTargetZ =
		g_objectTable[g_players[playerIdx].objectIndex].mobj->prevWorldZ;
	object = &g_objectTable[g_players[playerIdx].objectIndex];
	mobj = object->mobj;
	if (mobj != NULL) {
		modelIndex = GetModelDefIndexFromType(object->objectType);
		if (modelIndex != 0xffff) {
			modelForwardOffset = ((int16_t)g_modelDefs[modelIndex].boundSizeY
								  << (uint8_t)g_modelDefs[modelIndex].boundSizeShift) +
								 1;
			g_players[playerIdx].viewState.savedTargetX -= Math_MulQ15(mobj->cachedFwdX, modelForwardOffset);
			g_players[playerIdx].viewState.savedTargetY -= Math_MulQ15(mobj->cachedFwdY, modelForwardOffset);
			g_players[playerIdx].viewState.savedTargetZ -= Math_MulQ15(mobj->cachedFwdZ, modelForwardOffset);
		}
	}
	object = &g_objectTable[g_players[playerIdx].objectIndex];
	mobj = object->mobj;
	if (mobj != NULL) {
		modelIndex = GetModelDefIndexFromType(object->objectType);
		if (modelIndex != 0xffff) {
			modelForwardOffset = ((int16_t)g_modelDefs[modelIndex].boundSizeY
								  << (uint8_t)g_modelDefs[modelIndex].boundSizeShift) +
								 1;
			g_players[playerIdx].viewState.savedTargetX -= Math_MulQ15(mobj->cachedFwdX, modelForwardOffset);
			g_players[playerIdx].viewState.savedTargetY -= Math_MulQ15(mobj->cachedFwdY, modelForwardOffset);
			g_players[playerIdx].viewState.savedTargetZ -= Math_MulQ15(mobj->cachedFwdZ, modelForwardOffset);
		}
	}

	g_players[playerIdx].viewState.externalCameraActive = 1;
	g_players[playerIdx].viewState.transitionTimer = 0;
	g_players[playerIdx].viewState.playerInputBlocked = 1;
	g_players[playerIdx].padlockActive = 0;
	g_players[playerIdx].viewState.hudAimX = 0;
	g_players[playerIdx].viewState.hudAimY = 0;
	g_players[playerIdx].lookYawOffset = 0;
	g_players[playerIdx].lookPitchOffset = 0;

	Hud_SetHudEnabled((int)playerIdx, 0);
	if ((int)playerIdx == g_localPlayer) {
		Hud_ClearReadyMessageQueue();
	}
	fsfx_UpdateBeamSystemLoop(0, (int)playerIdx);
	fsfx_UpdateIncomingMissileWarning(0);
	fsfx_PlaySound(66, 0xffffu, playerIdx);
	Hud_SetHudViewState(18, (int)playerIdx);

	if ((int)playerIdx == g_localPlayer && killerObjIdx != 0xffffu &&
		killerObjIdx >= (unsigned int)g_activeRegionObjectSlotStart &&
		killerObjIdx < (unsigned int)g_activeRegionCraftObjectSlotEnd) {
		if (g_activeFlightPlayerCount > 1) {
			if (killerPlayerIdx != -1 && killerPlayerIdx != g_objectTable[killerObjIdx].playerOwnerIdx &&
				g_players[killerPlayerIdx].objectIndex != 0xffff) {
				Player_AppendKillMessageActorName(0, nameBuffer, (int)killerObjIdx);
				Player_AppendKillMessageActorName(1u, assistNameBuffer,
												  g_players[killerPlayerIdx].objectIndex);
				msg_emitInFlightMessage(MSG_KILLED_BY_MOST_DAMAGE, g_localPlayer);
			} else {
				Player_AppendKillMessageActorName(0, nameBuffer, (int)killerObjIdx);
				msg_emitInFlightMessage(MSG_KILLED_BY, g_localPlayer);
			}
		} else {
			Hud_AppendObjectDisplayName((uint16_t)killerObjIdx, 3);
			msg_addMessagePtr(0, g_flightTextScratchBuffer);
			msg_emitInFlightMessage(MSG_KILLED_BY, g_localPlayer);
		}
	}

	g_players[playerIdx].regionSessionId = 1;
}

// FUNCTION: XWA 0x505AF0
int Player_AppendKillMessageActorName(unsigned int msgSlot, char* nameBuffer, int objIdx) {
	ObjectRecord* obj;
	ObjectRecord* objectTable;
	CraftData* craft;
	int ownerPlayerIdx;
	int playerIff;
	int team;
	char* actorName;

	objectTable = g_objectTable;
	ownerPlayerIdx = objectTable[objIdx].playerOwnerIdx;
	craft = objectTable[objIdx].mobj->pCraft;

	if (!g_flightLocatePlayersEnabled &&
		(playerIff = (uint16_t)g_players[g_localPlayer].playerIff,
		 (int8_t)craft->iffVisibility[playerIff] < 1) &&
		(obj = &objectTable[(uint16_t)objIdx],
		 obj->mobj != NULL ? (team = obj->mobj->team)
						   : (team = g_missionFlightGroups[obj->flightGroupIdx].fg.team),
		 team != playerIff) &&
		g_missionTeams[playerIff].allies[team] == 0) {
		if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_QUICK_START ||
			g_missionHeader.body.missionType == XWA_MISSION_TYPE_SKIRMISH) {
			Hud_AppendObjectDisplayName(objIdx, 1);
		} else {
			Hud_AppendObjectDisplayName(objIdx, 3);
		}
		actorName = g_flightTextScratchBuffer;
	} else if (ownerPlayerIdx != -1) {
		actorName = NetSession_GetPlayerName(ownerPlayerIdx);
	} else {
		Hud_AppendObjectDisplayName(objIdx, 3);
		actorName = g_flightTextScratchBuffer;
	}

	strcpy(nameBuffer, actorName);
	msg_addMessagePtr(msgSlot, nameBuffer);
	return 1;
}

// FUNCTION: XWA 0x505C10
int ObjectType_GetWarheadKindIndex(uint16_t objectType) {
	switch (objectType) {
		case OBJ_WarheadTorpedo:
			return 0;
		case OBJ_WarheadMissile:
			return 1;
		case OBJ_WarheadAdvancedTorpedo:
			return 2;
		case OBJ_WarheadAdvancedMissile:
			return 3;
		case OBJ_WarheadSpaceBomb:
			return 4;
		case OBJ_WarheadRocket:
			return 5;
		case OBJ_WarheadMagPulse:
			return 6;
		case OBJ_WarheadIonPulse:
			return 7;
		default:
			return objectType;
	}
}

// FUNCTION: XWA 0x505C90
int Craft_IsSelectableDamageComponentMesh(ObjectTypeId objectType, int meshIndex) {
	MeshType meshType;
	int targetId;
	int meshCount;
	int candidateMesh;

	meshType = ModelMesh_GetObjectTypeMeshType(objectType, meshIndex);
	if (meshType == MESH_MiscHull || meshType == MESH_Antenna) {
		return 0;
	}

	targetId = ModelMesh_GetTargetId(objectType, meshIndex);
	if (targetId == 0) {
		return 1;
	}

	if (targetId == 1 && meshType != MESH_MainHull && meshType != MESH_Fuselage) {
		return targetId;
	}

	meshCount = ModelMesh_GetObjectTypeMeshCount(objectType);
	for (candidateMesh = 0; candidateMesh < meshCount; ++candidateMesh) {
		if (ModelMesh_GetTargetId(objectType, candidateMesh) == targetId &&
			ModelMesh_GetObjectTypeMeshType(objectType, candidateMesh) == meshType) {
			return candidateMesh == meshIndex;
		}
	}

	return 0;
}

// FUNCTION: XWA 0x505D40
int Object_IsHostileToTeam(uint16_t objectIdx, int teamIdx) {
	ObjectRecord* objectTable;
	ObjectRecord* obj;
	MobileObject* mobj;
	int objectTeam;

	objectTable = g_objectTable;
	obj = &g_objectTable[objectIdx];
	mobj = obj->mobj;
	if (mobj != NULL) {
		objectTeam = mobj->team;
	} else {
		objectTeam = g_missionFlightGroups[objectTable[objectIdx].flightGroupIdx].fg.team;
	}

	if (objectTeam == teamIdx) {
		return 0;
	}

	return g_missionTeams[teamIdx].allies[objectTeam] == 0;
}

// FUNCTION: XWA 0x505DC0
int Team_IsHostileToTeam(int otherTeamIdx, int teamIdx) {
	if (otherTeamIdx == teamIdx) {
		return 0;
	}

	return g_missionTeams[teamIdx].allies[otherTeamIdx] == 0;
}

// FUNCTION: XWA 0x505DF0
int Object_IsFriendlyToTeam(uint16_t objectIdx, int teamIdx) {
	ObjectRecord* objectTable;
	ObjectRecord* obj;
	MobileObject* mobj;
	int objectTeam;

	objectTable = g_objectTable;
	obj = &g_objectTable[objectIdx];
	mobj = obj->mobj;
	if (mobj != NULL) {
		objectTeam = mobj->team;
	} else {
		objectTeam = g_missionFlightGroups[objectTable[objectIdx].flightGroupIdx].fg.team;
	}

	if (objectTeam == teamIdx) {
		return 1;
	}

	return g_missionTeams[teamIdx].allies[objectTeam] == 1;
}

// FUNCTION: XWA 0x505E70
int Team_IsFriendlyToTeam(int otherTeamIdx, int teamIdx) {
	if (otherTeamIdx == teamIdx) {
		return 1;
	}

	return g_missionTeams[teamIdx].allies[otherTeamIdx] == 1;
}

// FUNCTION: XWA 0x505EB0
extern __inline char Object_HasActiveDecoyBeam(uint16_t objIdx) {
	CraftData* craft;

	if (objIdx == 0xffffu || objIdx >= g_activeRegionCraftObjectSlotEnd) {
		return 0;
	}

	if (g_objectTable[objIdx].playerOwnerIdx == -1) {
		return 0;
	}

	craft = g_objectTable[objIdx].mobj->pCraft;
	if (craft == NULL) {
		return 0;
	}

	if ((craft->workingSubsystems & 0x100u) == 0 || craft->beamActive == 0 || craft->beamTypeId != 3 ||
		craft->beamTimer == 0) {
		return 0;
	}

	return 1;
}

// FUNCTION: XWA 0x505F20
void Player_ComputePolarToObjectRef(int playerIdx, unsigned int objectRef) {
	unsigned int objectIndex;

	objectIndex = (unsigned int)g_players[playerIdx].objectIndex;
	if (objectIndex == 0xffffu) {
		int relativeX;
		int relativeY;
		int relativeZ;

		Mission_ResolveObjectOrMissionPointWorldLoc(objectRef, 0, 0, 0);
		relativeX = worldlocx;
		relativeY = worldlocy;
		relativeZ = worldlocz;
		trig2_ctop(relativeX - g_players[playerIdx].viewState.savedTargetX,
				   relativeY - g_players[playerIdx].viewState.savedTargetY,
				   relativeZ - g_players[playerIdx].viewState.savedTargetZ);
	} else {
		pai_ObjectRefDirectionToObjectRef(objectIndex, objectRef);
	}
}

// FUNCTION: XWA 0x505FA0
void Player_EndFlightParticipation(int playerIdx) {
	PlayerData* player;
	int activePlayerCount;
	int i;

	player = &g_players[playerIdx];
	player->connectedFlag = 2;
	activePlayerCount = 0;
	for (i = 0; i < XWA_PLAYER_COUNT; ++i) {
		if (g_players[i].connectedFlag == 1) {
			++activePlayerCount;
		}
	}

	if (activePlayerCount != 0) {
		Hud_EnterPlayerMapView(playerIdx);
		g_players[playerIdx].mapCameraState = 0xffu;
		Hud_SetHudViewState(21, playerIdx);
		g_players[playerIdx].viewState.playerInputBlocked = 1;
		g_players[playerIdx].viewState.externalCameraActive = 1;
		g_players[playerIdx].viewState.transitionTimer = 0;
		g_players[playerIdx].viewState.cameraDistance = 0x40000;
		g_players[playerIdx].viewState.cameraFocusObjIdx = 0xffff;
		g_players[playerIdx].viewState.aimTargetIdx = 0xffff;
		g_players[playerIdx].viewState.savedTargetZ = 0x40000;
		if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
			ObjectRecord* objectTable;

			objectTable = g_objectTable;
			g_players[playerIdx].viewState.savedTargetX =
				g_objectTable[g_players[playerIdx].currentTargetObjectIdx].world_x;
			g_players[playerIdx].viewState.savedTargetY =
				objectTable[g_players[playerIdx].currentTargetObjectIdx].world_y;
			g_players[playerIdx].viewState.cameraDistance =
				16 *
				g_objectTypes[(uint16_t)objectTable[g_players[playerIdx].currentTargetObjectIdx].objectType]
					.maxBoundsExtent;
		}
		g_players[playerIdx].regionSessionId = 0;
		g_players[playerIdx].objectIndex = 0xffff;
		g_players[playerIdx].pendingActionTimer = 0;
		g_players[playerIdx].pendingActionId = 0;
		fsfx_UpdatePlayerEngineLoop();
		fsfx_UpdateChaffLoop();
		fsfx_UpdateBeamEffectLoops();
		return;
	}

	g_flightMissionEndPending = 1;
	if (g_flightPlayerCount == 1) {
		unsigned int playerIff;

		playerIff = (uint16_t)g_players[playerIdx].playerIff;
		if (g_missionFlightRuntimeState.teamGoalStatus[playerIff][TEAM_GOAL_PRIMARY] == 1) {
			if (!g_flightExitRequest &&
				g_missionHeader.body.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN) {
				g_missionFlightRuntimeState.teamGoalStatus[playerIff][TEAM_GOAL_PRIMARY] = 2;
			}
			if (Mission_ShouldApplyEndMissionPenalty((unsigned int)playerIdx)) {
				g_missionFlightRuntimeState
					.teamGoalStatus[(uint16_t)g_players[playerIdx].playerIff][TEAM_GOAL_PRIMARY] = 2;
			}
		}
	}
}

// FUNCTION: XWA 0x506130
void Player_EmitRemotePlayerDepartedMessages(unsigned int playerIdx) {
	int connectedCount;
	unsigned int i;

	if (playerIdx != (unsigned int)g_localPlayer) {
		msg_addMessagePtr(0, NetSession_GetPlayerName((int)playerIdx));
		msg_emitInFlightMessage(MSG_PLAYER_NO_MORE, g_localPlayer);

		connectedCount = 0;
		for (i = 0; i < XWA_PLAYER_COUNT; ++i) {
			if (g_players[i].connectedFlag == 1) {
				++connectedCount;
			}
		}

		if (g_players[g_localPlayer].connectedFlag == 1) {
			if (connectedCount == 1) {
				msg_emitInFlightMessage(MSG_1_PLAYER, g_localPlayer);
				return;
			}

			g_msgArgTable[0] = (uint16_t)connectedCount;
			msg_emitInFlightMessage(MSG_MORE_PLAYERS, g_localPlayer);
		}
	}
}

// FUNCTION: XWA 0x5061C0
void Player_ValidateCurrentTargets(int playerIdx) {
	uint16_t targetObjIdx;
	ObjectRecord* targetObj;
	int playerObjIdx;

	targetObjIdx = g_players[playerIdx].currentTargetObjectIdx;
	if (targetObjIdx != 0xffffu) {
		targetObj = &g_objectTable[targetObjIdx];
		if (targetObj->mobj != NULL) {
			if (targetObj->objectType == OBJ_None || targetObj->genusId == GENUS_Explosion ||
				Object_HasActiveDecoyBeam(targetObjIdx) ||
				(targetObj->mobj->pCraft != NULL &&
				 targetObj->mobj->pCraft->craftState == CRAFT_STATE_IN_HYPERSPACE)) {
				g_players[playerIdx].currentTargetObjectIdx = 0xffffu;
			}
		} else if (targetObj->objectType == OBJ_None || targetObj->genusId == GENUS_Explosion) {
			g_players[playerIdx].currentTargetObjectIdx = 0xffffu;
		}

		playerObjIdx = g_players[playerIdx].objectIndex;
		if (playerObjIdx != 0xffff && !g_players[playerIdx].mapCameraState &&
			(g_objectTable[playerObjIdx].mobj->pCraft->workingSubsystems & 4u) == 0) {
			g_players[playerIdx].currentTargetObjectIdx = 0xffffu;
		}

		if (g_players[playerIdx].currentTargetObjectIdx == 0xffffu) {
			g_players[playerIdx].targetCycleStart = targetObjIdx;
			g_players[playerIdx].targetingState = 0;
		}
	}

	if (g_players[playerIdx].turretAutoFireState == 2) {
		playerObjIdx = g_players[playerIdx].objectIndex;
		if (playerObjIdx != 0xffff) {
			CraftData* craft;
			int i;

			craft = g_objectTable[playerObjIdx].mobj->pCraft;
			for (i = 0; i < craft->laserSlotCount; ++i) {
				ObjectRecord* turretTargetObj;

				if (craft->warheadData[i].weaponType >= 4u &&
					craft->warheadData[i].turretTargetObjIdx != -1) {
					turretTargetObj = &g_objectTable[(uint16_t)craft->warheadData[i].turretTargetObjIdx];
					if (turretTargetObj->objectType == OBJ_None ||
						turretTargetObj->genusId == GENUS_Explosion) {
						craft->warheadData[i].turretTargetObjIdx = -1;
						g_players[playerIdx].turretAutoFireState = 0;
					}
				}
			}
		}
	}
}

// FUNCTION: XWA 0x506370
void Player_ValidateAllCurrentTargets(void) {
	int playerIdx;

	for (playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
		if (g_players[playerIdx].connectedFlag) {
			Mission_SetActiveRegionObjectRanges(g_players[playerIdx].regionIndex);
			Player_ValidateCurrentTargets(playerIdx);
		}
	}
}

// FUNCTION: XWA 0x5063B0
int Player_HasAvailableOwnedCraft(int playerIdx) {
	int savedRegionIdx;
	int regionCursor;
	int found;
	int remainingRegions;

	savedRegionIdx = regionIdx;
	regionCursor = g_players[playerIdx].regionIndex;
	found = 0;
	remainingRegions = g_missionRegionCount - 1;

	if (remainingRegions != 0) {
		do {
			uint32_t objectSlotStart;
			uint32_t slotCount;
			uint32_t objIdx;

			Mission_SetActiveRegionObjectRanges(regionCursor);
			objectSlotStart = g_activeRegionObjectSlotStart;
			slotCount = g_activeRegionCraftObjectSlotEnd - objectSlotStart;
			objIdx = objectSlotStart - 1u;

			if (slotCount != 0) {
				ObjectRecord* objectTable;

				objectTable = g_objectTable;
				while (slotCount != 0) {
					ObjectRecord* obj;

					++objIdx;
					if (objIdx >= g_activeRegionCraftObjectSlotEnd) {
						objIdx = objectSlotStart;
					}
					if (objIdx < objectSlotStart) {
						objIdx = objectSlotStart;
					}

					obj = &objectTable[objIdx];
					if (obj->objectType != OBJ_None) {
						CraftData* craft;

						craft = obj->mobj->pCraft;
						if (g_missionFlightGroups[obj->flightGroupIdx].playerOwnerIdx == playerIdx) {
							uint8_t craftState;

							craftState = craft->craftState;
							if (craftState != CRAFT_STATE_DYING &&
								craftState != CRAFT_STATE_ENTERING_HYPERSPACE &&
								craftState != CRAFT_STATE_DESTROYED &&
								craftState != CRAFT_STATE_IN_HYPERSPACE) {
								found = 1;
								break;
							}
						}
					}

					--slotCount;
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
	return found;
}

// FUNCTION: XWA 0x5064D0
// Per-step cleanup for player flight participation. Handles players whose craft
// binding disappeared or went stale, attempts skirmish/proving rebinding when
// allowed, ends participation when no craft remains (with checkpoint-partner
// handling), updates the player-count HUD messages, and processes explicit
// player abort/quit flags.
void Player_UpdateParticipationState(void) {
	int p;
	PlayerData* pl;

	for (p = 0, pl = g_players; p < g_flightPlayerCount; ++p, ++pl) {
		int objectIndex;
		int partner;

		if (pl->connectedFlag) {
			Mission_SetActiveRegionObjectRanges(pl->regionIndex);

			if (pl->regionSessionId) {
				// In-region player: detect a destroyed/replaced bound craft.
				if (!g_flightSimSideEffectsSuppressed) {
					objectIndex = pl->objectIndex;
					if (objectIndex != 0xFFFF && !pl->hasCheckpointFlag) {
						if (g_objectTable[objectIndex].objectType == OBJ_None ||
							pl->boundObjectSignature != g_objectTable[objectIndex].objectSignature) {
							Mission_ProcessFlightGroupWaveCompletion(pl->boundFlightGroupIdx);
#ifdef XWA_MODERN
							if ((g_missionHeader.body.missionType != XWA_MISSION_TYPE_SKIRMISH &&
								 !XwaMissionSettings_PlayerWavesAnyMission() &&
								 !g_provingGroundsModeActive) ||
								Player_BindToAvailableCraft(p, 0xFFFFu, 0, 0)) {
#else
							if ((g_missionHeader.body.missionType != XWA_MISSION_TYPE_SKIRMISH &&
								 !g_provingGroundsModeActive) ||
								Player_BindToAvailableCraft(p, 0xFFFFu, 0, 0)) {
#endif
								Player_EndFlightParticipation(p);
								if (p != g_localPlayer) {
									int activePlayerCount;
									unsigned int i;

									msg_addMessagePtr(0, NetSession_GetPlayerName(p));
									msg_emitInFlightMessage(MSG_PLAYER_NO_MORE, g_localPlayer);
									activePlayerCount = 0;
									i = 0;
									do {
										if (g_players[i].connectedFlag == 1) {
											++activePlayerCount;
										}
										++i;
									} while (i < (unsigned)XWA_PLAYER_COUNT);
									if (g_players[g_localPlayer].connectedFlag == 1) {
										if (activePlayerCount == 1) {
											msg_emitInFlightMessage(MSG_1_PLAYER, g_localPlayer);
										} else {
											g_msgArgTable[0] = (uint16_t)activePlayerCount;
											msg_emitInFlightMessage(MSG_MORE_PLAYERS, g_localPlayer);
										}
									}
								}

								partner = 0;
								for (;;) {
									if (partner != p && g_players[partner].connectedFlag &&
										g_players[partner].hasCheckpointFlag &&
										g_players[partner].boundFlightGroupIdx == pl->boundFlightGroupIdx) {
										break;
									}
									++partner;
									if (partner < XWA_PLAYER_COUNT) {
										continue;
									}
									partner = -1;
									break;
								}
								if (partner != -1) {
									Player_EndFlightParticipation(partner);
									if (partner != g_localPlayer) {
										int activePlayerCount;
										unsigned int i;

										msg_addMessagePtr(0, NetSession_GetPlayerName(partner));
										msg_emitInFlightMessage(MSG_PLAYER_NO_MORE, g_localPlayer);
										activePlayerCount = 0;
										i = 0;
										do {
											if (g_players[i].connectedFlag == 1) {
												++activePlayerCount;
											}
											++i;
										} while (i < (unsigned)XWA_PLAYER_COUNT);
										if (g_players[g_localPlayer].connectedFlag == 1) {
											if (activePlayerCount == 1) {
												msg_emitInFlightMessage(MSG_1_PLAYER, g_localPlayer);
											} else {
												g_msgArgTable[0] = (uint16_t)activePlayerCount;
												msg_emitInFlightMessage(MSG_MORE_PLAYERS, g_localPlayer);
											}
										}
									}
								}
							} else {
								if (p == g_localPlayer) {
									msg_emitLocalPlayerCraftMessage(MSG_PREVIOUS_DESTROYED);
								}

								partner = 0;
								for (;;) {
									if (partner != p && g_players[partner].connectedFlag &&
										g_players[partner].hasCheckpointFlag &&
										g_players[partner].boundFlightGroupIdx == pl->boundFlightGroupIdx) {
										break;
									}
									++partner;
									if (partner < XWA_PLAYER_COUNT) {
										continue;
									}
									partner = -1;
									break;
								}
								if (partner != -1 && partner == g_localPlayer) {
									msg_emitLocalPlayerCraftMessage(MSG_PREVIOUS_DESTROYED);
								}
							}
						}
					}
				}
			} else {
				// Out-of-region / map-camera player: end participation only when no
				// owned craft remains, even after running wave completion.
				if (pl->mapCameraState && pl->connectedFlag != 2 && !g_flightSimSideEffectsSuppressed) {
					if (!Player_HasAvailableOwnedCraft(p)) {
						Mission_ProcessFlightGroupWaveCompletion(pl->boundFlightGroupIdx);
						if (!Player_HasAvailableOwnedCraft(p)) {
							Player_EndFlightParticipation(p);
							if (p != g_localPlayer) {
								int activePlayerCount;
								unsigned int i;

								msg_addMessagePtr(0, NetSession_GetPlayerName(p));
								msg_emitInFlightMessage(MSG_PLAYER_NO_MORE, g_localPlayer);
								activePlayerCount = 0;
								i = 0;
								do {
									if (g_players[i].connectedFlag == 1) {
										++activePlayerCount;
									}
									++i;
								} while (i < (unsigned)XWA_PLAYER_COUNT);
								if (g_players[g_localPlayer].connectedFlag == 1) {
									if (activePlayerCount == 1) {
										msg_emitInFlightMessage(MSG_1_PLAYER, g_localPlayer);
									} else {
										g_msgArgTable[0] = (uint16_t)activePlayerCount;
										msg_emitInFlightMessage(MSG_MORE_PLAYERS, g_localPlayer);
									}
								}
							}
						}
					}
				}
			}
		}
	}

	// Explicit abort/quit flags: detach, clear the slot, sync, and broadcast.
	if (!g_flightSimSideEffectsSuppressed) {
		p = 0;
		do {
			if (g_playerAbortFlags[p] && g_players[p].connectedFlag) {
				if (g_players[p].objectIndex != 0xFFFF)
					Player_UnbindFromCurrentCraft(p, 0, 1);
				if (p == g_localPlayer)
					g_flightMissionEndPending = 1;
				g_players[p].connectedFlag = 0;
				Flight_UpdateActivePlayerCount();
				if (NetSession_GetHostDplayId() != g_players[p].network.directPlayId)
					FlightNet_MarkPilotNetworkPlayerLeft(p);
				msg_addMessagePtr(0, NetSession_GetPlayerName(p));
				msg_emitInFlightMessage(MSG_PLAYER_QUIT, g_localPlayer);
				if (p == g_localPlayer && NetSession_GetLocalPlayerId())
					FlightNet_BroadcastLocalPlayerLeft();
			}
			++p;
		} while (p < XWA_PLAYER_COUNT);
	}
}

// FUNCTION: XWA 0x506910
int Player_FindNearestEnemyFighter(int playerIdx, int excludeObjIdx) {
	uint32_t bestRange;
	uint16_t objectType;
	MobileObject* mobj;
	int bestObjIdx;
	uint16_t objIdx;

	bestRange = UINT32_MAX;
	bestObjIdx = 0xffff;

	for (objIdx = (uint16_t)g_activeRegionObjectSlotStart; objIdx < g_activeRegionCraftObjectSlotEnd;
		 ++objIdx) {
		ObjectRecord* obj;

		objectType = g_objectTable[objIdx].objectType;
		obj = &g_objectTable[objIdx];
		if (objectType != OBJ_None) {
			if (objIdx != g_players[playerIdx].objectIndex && objIdx != excludeObjIdx) {
				mobj = obj->mobj;
				if (mobj->team != g_players[playerIdx].playerIff) {
					int playerTeam;
					int candidateTeam;

					playerTeam = (uint16_t)g_players[playerIdx].playerIff;
					if (mobj != NULL) {
						candidateTeam = mobj->team;
					} else {
						candidateTeam = g_missionFlightGroups[obj->flightGroupIdx].fg.team;
					}

					if (candidateTeam != playerTeam &&
						g_missionTeams[playerTeam].allies[candidateTeam] == 0) {
						ModelGenusId genusId;

						genusId = obj->genusId;
						if (genusId != GENUS_Explosion && genusId != GENUS_Starship &&
							genusId != GENUS_Rubble && genusId != GENUS_Freighter &&
							genusId != GENUS_Container && genusId != GENUS_Platform &&
							(genusId != GENUS_PilotDroid || objectType == OBJ_ZeroGStormtrooper) &&
							genusId != GENUS_SatelliteBuoy && genusId != GENUS_Utility &&
							(g_objectTypes[(uint16_t)objectType].flags & 4u) == 0) {
							CraftData* craft;

							if (!Object_HasActiveDecoyBeam(objIdx)) {
								craft = mobj->pCraft;
								if (craft->workingSubsystems != 0) {
									uint8_t craftState;

									craftState = craft->craftState;
									if (craftState == CRAFT_STATE_NORMAL ||
										craftState == CRAFT_STATE_LEAVING_HYPERSPACE) {
										unsigned int objectIndex;

										objectIndex = (unsigned int)g_players[playerIdx].objectIndex;
										if (objectIndex == 0xffffu) {
											int dx;
											int dy;
											int dz;

											Mission_ResolveObjectOrMissionPointWorldLoc(objIdx, 0, 0, 0);
											dz = worldlocz - g_players[playerIdx].viewState.savedTargetZ;
											dy = worldlocy - g_players[playerIdx].viewState.savedTargetY;
											dx = worldlocx - g_players[playerIdx].viewState.savedTargetX;
											trig2_ctop(dx, dy, dz);
										} else {
											pai_ObjectRefDirectionToObjectRef(objectIndex, objIdx);
										}
										if ((uint32_t)trig2_polardistance < bestRange) {
											bestObjIdx = objIdx;
											bestRange = (uint32_t)trig2_polardistance;
										}
									}
								}
							}
						}
					}
				}
			}
		}
	}

	for (objIdx = (uint16_t)g_objScanStart; objIdx < g_regionStaticObjectSlotEnd; ++objIdx) {
		ObjectRecord* obj;

		obj = &g_objectTable[objIdx];
		if (obj->objectType != OBJ_None && obj->genusId == GENUS_Mine && objIdx != excludeObjIdx &&
			obj->typeSpecificWord != 0) {
			int candidateTeam;
			int playerTeam;

			playerTeam = (uint16_t)g_players[playerIdx].playerIff;
			mobj = obj->mobj;
			if (mobj != NULL) {
				candidateTeam = mobj->team;
			} else {
				candidateTeam = g_missionFlightGroups[obj->flightGroupIdx].fg.team;
			}

			if (candidateTeam != playerTeam && g_missionTeams[playerTeam].allies[candidateTeam] == 0) {
				if (g_players[playerIdx].objectIndex == 0xffff) {
					int dx;
					int dy;
					int dz;

					Mission_ResolveObjectOrMissionPointWorldLoc(objIdx, 0, 0, 0);
					dz = worldlocz - g_players[playerIdx].viewState.savedTargetZ;
					dy = worldlocy - g_players[playerIdx].viewState.savedTargetY;
					dx = worldlocx - g_players[playerIdx].viewState.savedTargetX;
					trig2_ctop(dx, dy, dz);
				} else {
					pai_ObjectRefDirectionToObjectRef((unsigned int)g_players[playerIdx].objectIndex, objIdx);
				}
				if ((uint32_t)trig2_polardistance < bestRange) {
					bestObjIdx = objIdx;
					bestRange = (uint32_t)trig2_polardistance;
				}
			}
		}
	}

	return bestObjIdx;
}

// FUNCTION: XWA 0x506CB0
void Player_HandleDockBoardCommand(unsigned int playerIdx) {
	CraftData* craft;
	unsigned int activeObjIdx;
	uint16_t targetObjIdx;
	uint8_t flightGroupIdx;
	int bestDockX;
	int bestDockY;
	int bestDockZ;

	craft = NULL;
	bestDockX = 0;
	bestDockY = 0;
	bestDockZ = 0;
	if (g_players[playerIdx].mapCameraState) {
		activeObjIdx = (unsigned int)g_players[playerIdx].altViewObjectIdx;
	} else {
		activeObjIdx = (unsigned int)g_players[playerIdx].objectIndex;
	}

	if (activeObjIdx != 0xffffu) {
		craft = g_objectTable[activeObjIdx].mobj->pCraft;
	}

	if (!g_players[playerIdx].inputDisabledFlag) {
		if (craft->carriedObjectIndex == 0xffffu) {
			ObjectRecord* objectTable;
			uint16_t rangeLimit;

			targetObjIdx = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;
			objectTable = g_objectTable;
			if (targetObjIdx != 0xffffu) {
				if ((unsigned int)targetObjIdx >= g_activeRegionObjectSlotStart &&
					(unsigned int)targetObjIdx < g_activeRegionCraftObjectSlotEnd &&
					(objectTable[targetObjIdx].objectType < OBJ_Rubble01 ||
					 objectTable[targetObjIdx].objectType > OBJ_Rubble12)) {

					if (objectTable[targetObjIdx].mobj == NULL ||
						objectTable[targetObjIdx].mobj->speed == 0) {
						if (objectTable[targetObjIdx].genusId == GENUS_Starship ||
							objectTable[targetObjIdx].genusId == GENUS_Platform) {
							rangeLimit = 0xc000u;
						} else {
							rangeLimit = 0x3000u;
						}
						pai_ObjectRefDirectionToObjectRef(targetObjIdx, activeObjIdx);
						if ((unsigned int)trig2_polardistance < rangeLimit) {
							AiController* aiController;
							unsigned int orderSlot;

							objectTable = g_objectTable;
							flightGroupIdx = objectTable[activeObjIdx].flightGroupIdx;
							orderSlot = 0;
							do {
								unsigned int planId;

								objectTable = g_objectTable;
								planId = g_builtinPlanIdByNameIndex
									[g_orderLeaderBuiltinPlanNameIndex
										 [g_missionFlightGroups[flightGroupIdx]
											  .fg.orders[4 * objectTable[activeObjIdx].regionIdx + orderSlot]
											  .order]];
								if (pai_IsBoardingPlanId(planId)) {
									g_paiContext.curOrderCoord.orderSlot = (uint16_t)orderSlot;
									g_paiContext.curOrderCoord.regionIdx =
										g_objectTable[activeObjIdx].regionIdx;
									g_paiContext.curOrderCoord.flightGroupIdx = flightGroupIdx;
									if (pai_CurrentOrderTargetsMatchObject(targetObjIdx)) {
										break;
									}
								}
								++orderSlot;
							} while (orderSlot < 4u);

							aiController = pai_GetEffectiveAIController(craft);
							if (orderSlot < 4u) {
								aiController->currentOrderSlot = (char)orderSlot;
								aiController->currentPlanId = g_builtinPlanIdByNameIndex
									[g_orderLeaderBuiltinPlanNameIndex
										 [g_missionFlightGroups[flightGroupIdx]
											  .fg
											  .orders[4 * g_objectTable[activeObjIdx].regionIdx + orderSlot]
											  .order]];
								g_players[playerIdx].inputDisabledFlag = 1;
							} else {
								g_players[playerIdx].inputDisabledFlag = 3;
							}
							aiController->maneuverMode = 18;
							aiController->maneuverPhase = 0;
							aiController->aiPlanState = 0;
							aiController->targetObjIdx = targetObjIdx;
							aiController->targetSignature = g_objectTable[targetObjIdx].objectSignature;
							aiController->hasLiveTarget = 1;
							craft->throttleSpeed = 0;
							craft->aiFlight.rollAccel = 0x4000;
							craft->aiFlight.turnAccel = 0x4000;
							craft->aiFlight.pitchAccel = 0x4000;
							msg_emitInFlightMessage(MSG_INITIATE_BOARDING, (int)playerIdx);
							return;
						}

						fsfx_PlaySound(63, 0xffffu, playerIdx);
						if (g_objectTable[targetObjIdx].genusId != GENUS_Starship &&
							g_objectTable[targetObjIdx].genusId != GENUS_Platform) {
							msg_emitInFlightMessage(MSG_DOCK_TOO_FAR_AWAY1, (int)playerIdx);
							return;
						}
					} else {
						fsfx_PlaySound(63, 0xffffu, playerIdx);
						msg_emitInFlightMessage(MSG_DOCK_NOT_STATIONARY, (int)playerIdx);
						return;
					}
				} else {
					fsfx_PlaySound(63, 0xffffu, playerIdx);
					msg_emitInFlightMessage(MSG_DOCK_NOT_VALID, (int)playerIdx);
					return;
				}
			} else {
				fsfx_PlaySound(63, 0xffffu, playerIdx);
				msg_emitInFlightMessage(MSG_DOCK_NOT_VALID, (int)playerIdx);
				return;
			}
		} else {
			ObjectRecord* objectTable;

			targetObjIdx = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;

			if (targetObjIdx == 0xffffu || (unsigned int)targetObjIdx < g_activeRegionObjectSlotStart ||
				(unsigned int)targetObjIdx >= g_activeRegionCraftObjectSlotEnd) {
				fsfx_PlaySound(63, 0xffffu, playerIdx);
				msg_emitInFlightMessage(MSG_DOCK_NOT_VALID, (int)playerIdx);
				return;
			}
			objectTable = g_objectTable;
			if (objectTable[targetObjIdx].mobj->speed == 0) {
				pai_ObjectRefDirectionToObjectRef(targetObjIdx, activeObjIdx);
				if ((unsigned int)trig2_polardistance < 0xa000u) {

					{
						ModelDefIndex modelIndex;
						uint16_t dockPointCount;
						uint16_t bestDockPointIdx;
						uint32_t bestRangeScore;
						unsigned int dockIdx;

						objectTable = g_objectTable;
						modelIndex =
							g_objectTypes[(uint16_t)objectTable[targetObjIdx].objectType].modelDefIndex;
						dockPointCount = g_modelDefs[modelIndex].dockPointCount;
						if (dockPointCount != 0) {

							bestDockPointIdx = 0xffffu;
							bestRangeScore = UINT32_MAX;
							g_collisionSegmentStartWorldX = objectTable[activeObjIdx].world_x;
							g_collisionSegmentStartWorldY = objectTable[activeObjIdx].world_y;
							g_collisionSegmentStartWorldZ = objectTable[activeObjIdx].world_z;

							for (dockIdx = 0; dockIdx < dockPointCount; ++dockIdx) {
								int dockWorldX;
								int dockWorldY;
								int dockWorldZ;
								uint32_t rangeScore;
								uint8_t occupied;
								uint32_t objIdx;

								objectTable = g_objectTable;
								dockWorldX = objectTable[targetObjIdx].world_x +
											 g_modelDefs[modelIndex].dockPoints[dockIdx].x;
								dockWorldY = objectTable[targetObjIdx].world_y +
											 g_modelDefs[modelIndex].dockPoints[dockIdx].y;
								dockWorldZ = objectTable[targetObjIdx].world_z +
											 g_modelDefs[modelIndex].dockPoints[dockIdx].z;
								rangeScore = (uint32_t)collide_roughdistance3d(
									dockWorldX - objectTable[activeObjIdx].world_x,
									dockWorldY - objectTable[activeObjIdx].world_y,
									dockWorldZ - objectTable[activeObjIdx].world_z);
								g_targetRangeScore = (int)rangeScore;
								if (rangeScore >= bestRangeScore) {
									continue;
								}

								occupied = 0;
								for (objIdx = g_activeRegionObjectSlotStart;
									 objIdx < g_activeRegionCraftObjectSlotEnd; ++objIdx) {
									objectTable = g_objectTable;
									if (objectTable[objIdx].objectType != OBJ_None &&
										objIdx != targetObjIdx) {
										AiController* scanAi;

										scanAi =
											pai_GetEffectiveAIController(objectTable[objIdx].mobj->pCraft);
										if (dockWorldX == scanAi->aimPointX &&
											dockWorldY == scanAi->aimPointY &&
											dockWorldZ == scanAi->aimPointZ) {
											occupied = 1;
											break;
										}
									}
								}

								if (!occupied) {
									g_collisionProbeWorldX = dockWorldX;
									g_collisionProbeWorldY = dockWorldY;
									g_collisionProbeWorldZ = dockWorldZ + 16;
									if (!collide_CheckSweptModelCollision(targetObjIdx, targetObjIdx)) {
										bestDockPointIdx = dockIdx;
										bestRangeScore = (uint32_t)g_targetRangeScore;
										bestDockX = dockWorldX;
										bestDockY = dockWorldY;
										bestDockZ = dockWorldZ;
									}
								}
							}

							if (bestDockPointIdx != 0xffffu) {
								{
									AiController* aiController;
									unsigned int orderSlot;

									aiController = pai_GetEffectiveAIController(craft);
									objectTable = g_objectTable;
									flightGroupIdx = objectTable[activeObjIdx].flightGroupIdx;
									orderSlot = 0;
									do {
										unsigned int planId;

										planId = g_builtinPlanIdByNameIndex
											[g_orderLeaderBuiltinPlanNameIndex
												 [g_missionFlightGroups[flightGroupIdx]
													  .fg
													  .orders[4 * g_objectTable[activeObjIdx].regionIdx +
															  orderSlot]
													  .order]];
										if (strcmp(g_planTable[planId].name, "deliverpln") == 0) {
											g_paiContext.curOrderCoord.orderSlot = (uint16_t)orderSlot;
											g_paiContext.curOrderCoord.regionIdx =
												g_objectTable[activeObjIdx].regionIdx;
											g_paiContext.curOrderCoord.flightGroupIdx = flightGroupIdx;
											if (pai_CurrentOrderTargetsMatchObject(
													craft->carriedObjectIndex) &&
												g_objectTable[targetObjIdx].flightGroupIdx ==
													g_missionFlightGroups[flightGroupIdx]
														.fg
														.orders[4 * g_paiContext.curOrderCoord.regionIdx +
																orderSlot]
														.variable1) {
												break;
											}
										}
										++orderSlot;
									} while (orderSlot < 4u);

									aiController = pai_GetEffectiveAIController(craft);
									if (orderSlot < 4u) {
										aiController->currentOrderSlot = (char)orderSlot;
										aiController->currentPlanId = g_builtinPlanIdByNameIndex
											[g_orderLeaderBuiltinPlanNameIndex
												 [g_missionFlightGroups[flightGroupIdx]
													  .fg
													  .orders[4 * g_objectTable[activeObjIdx].regionIdx +
															  orderSlot]
													  .order]];
										g_players[playerIdx].inputDisabledFlag = 1;
										aiController->maneuverMode = 35;
									} else {
										g_players[playerIdx].inputDisabledFlag = 3;
										aiController->maneuverMode = 18;
									}
									aiController->maneuverPhase = 0;
									aiController->aiPlanState = 0;
									aiController->targetObjIdx = targetObjIdx;
									aiController->targetSignature =
										g_objectTable[targetObjIdx].objectSignature;
									aiController->hasLiveTarget = 1;
									aiController->aimPointX = bestDockX;
									aiController->aimPointY = bestDockY;
									aiController->aimPointZ = bestDockZ;
									g_players[playerIdx].inputDisabledFlag = 4;
									craft->throttleSpeed = 0;
									craft->aiFlight.rollAccel = 0x4000;
									craft->aiFlight.turnAccel = 0x4000;
									craft->aiFlight.pitchAccel = 0x4000;
									if (aiController->maneuverMode == 35) {
										msg_emitInFlightMessage(MSG_INITIATE_DOCKING, (int)playerIdx);
										return;
									}
									msg_emitInFlightMessage(MSG_INITIATE_BOARDING, (int)playerIdx);
									return;
								}
							}

							fsfx_PlaySound(63, 0xffffu, playerIdx);
							msg_emitInFlightMessage(MSG_DOCK_NO_LOCATIONS, (int)playerIdx);
							return;
						}

						fsfx_PlaySound(63, 0xffffu, playerIdx);
						msg_emitInFlightMessage(MSG_DOCK_NO_SERVICE, (int)playerIdx);
						return;
					}
				}

				fsfx_PlaySound(63, 0xffffu, playerIdx);
			} else {
				fsfx_PlaySound(63, 0xffffu, playerIdx);
				msg_emitInFlightMessage(MSG_DOCK_NOT_STATIONARY, (int)playerIdx);
				return;
			}
		}
		msg_emitInFlightMessage(MSG_DOCK_TOO_FAR_AWAY2, (int)playerIdx);
		return;
	}

	{
		AiController* aiController;

		aiController = pai_GetEffectiveAIController(craft);
		aiController->maneuverMode = 0;
		aiController->targetObjIdx = 0xffffu;
		aiController->targetSignature = 0;
		aiController->hasLiveTarget = 0;
		g_players[playerIdx].inputDisabledFlag = 0;
		msg_emitInFlightMessage(MSG_DOCK_ABORT, (int)playerIdx);
		return;
	}
}

// FUNCTION: XWA 0x507510
void Player_HandlePickupCommand(unsigned int playerIdx) {
	CraftData* craft;
	unsigned int activeObjIdx;

	craft = NULL;
	if (g_players[playerIdx].mapCameraState) {
		activeObjIdx = (unsigned int)g_players[playerIdx].altViewObjectIdx;
	} else {
		activeObjIdx = (unsigned int)g_players[playerIdx].objectIndex;
	}

	if (activeObjIdx != 0xffffu) {
		craft = g_objectTable[activeObjIdx].mobj->pCraft;
	}

	if (!g_players[playerIdx].inputDisabledFlag) {
		uint16_t targetObjIdx;
		unsigned int targetObjIdxWide;

		targetObjIdx = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;
		if (targetObjIdx != 0xffffu) {
			targetObjIdxWide = targetObjIdx;
			if (targetObjIdxWide >= g_activeRegionObjectSlotStart &&
				targetObjIdxWide < g_activeRegionCraftObjectSlotEnd &&
				g_objectTable[targetObjIdxWide].playerOwnerIdx == -1 &&
				(g_objectTable[targetObjIdxWide].objectType < OBJ_Rubble01 ||
				 g_objectTable[targetObjIdxWide].objectType > OBJ_Rubble12)) {
				if (craft->carriedObjectIndex == 0xffffu) {
					uint16_t fetchingObjIdx;

					fetchingObjIdx = (uint16_t)g_activeRegionObjectSlotStart;
					if ((unsigned int)fetchingObjIdx < g_activeRegionCraftObjectSlotEnd) {
						for (;;) {
							if (g_objectTable[fetchingObjIdx].objectType != OBJ_None) {
								MobileObject* mobj;

								mobj = g_objectTable[fetchingObjIdx].mobj;
								if (g_players[playerIdx].playerIff == mobj->team && mobj->pCraft != NULL) {
									AiController* aiController;

									aiController = pai_GetEffectiveAIController(mobj->pCraft);
									if (aiController->targetObjIdx == targetObjIdx &&
										aiController->maneuverMode == 18) {
										break;
									}
								}
							}

							++fetchingObjIdx;
							if ((unsigned int)fetchingObjIdx >= g_activeRegionCraftObjectSlotEnd) {
								fetchingObjIdx = 0xffffu;
								break;
							}
						}
					} else {
						fetchingObjIdx = 0xffffu;
					}

					if (fetchingObjIdx == 0xffffu) {
						unsigned int targetObjOffset;
						unsigned int targetHalfExtent;
						ObjectRecord* targetObj;

						targetObjOffset = targetObjIdxWide;
						targetObj = &g_objectTable[targetObjOffset];
						if ((targetObj->mobj == NULL || targetObj->mobj->speed == 0 ||
							 g_provingGroundsModeActive) &&
							(g_objectTypes[(uint16_t)targetObj->objectType].flags & 4u) == 0) {
							targetHalfExtent = (unsigned int)g_objectTypes[(uint16_t)targetObj->objectType]
												   .maxBoundsExtent >>
											   1;
							if (targetObj->genusId == GENUS_Fighter || targetObj->genusId == GENUS_Utility ||
								targetObj->genusId == GENUS_PilotDroid ||
								targetObj->genusId == GENUS_WeaponEmplacement ||
								(unsigned int)g_objectTypes[(uint16_t)g_objectTable[activeObjIdx].objectType]
										.maxBoundsExtent > targetHalfExtent ||
								targetObj->objectType == OBJ_PropaneTank) {
								pai_ObjectRefDirectionToObjectRef(targetObjIdxWide, activeObjIdx);
								if ((unsigned int)trig2_polardistance < 0x2000u) {
									if (g_provingGroundsModeActive) {
										CraftData* targetCraft;

										targetCraft = g_objectTable[targetObjOffset].mobj->pCraft;
										if (targetCraft != NULL && targetCraft->carrierObjIdx == 0xffffu) {
											uint16_t workingSubsystems;

											workingSubsystems = targetCraft->workingSubsystems;
											paiman_TransferObjectToAiTeam(targetObjIdxWide, targetCraft,
																		  0x80u);
											craft->carriedObjectIndex = targetObjIdx;
											targetCraft->carrierObjIdx = (uint16_t)activeObjIdx;
											targetCraft->workingSubsystems = workingSubsystems;
											msg_emitInFlightMessage(MSG_PICKUP_SECURED, (int)playerIdx);
											return;
										}

										return;
									}

									{
										AiController* aiController;
										uint16_t objectSignature;
										uint8_t order;

										aiController = pai_GetEffectiveAIController(craft);
										aiController->currentOrderSlot = 0;
										order =
											g_missionFlightGroups[g_objectTable[activeObjIdx].flightGroupIdx]
												.fg.orders[4 * g_objectTable[activeObjIdx].regionIdx]
												.order;
										aiController->currentPlanId = g_builtinPlanIdByNameIndex
											[g_orderLeaderBuiltinPlanNameIndex[order]];
										aiController->maneuverMode = 18;
										aiController->maneuverPhase = 0;
										aiController->aiPlanState = 0;
										aiController->targetObjIdx = targetObjIdx;
										objectSignature = g_objectTable[targetObjOffset].objectSignature;
										aiController->hasLiveTarget = 1;
										aiController->targetSignature = objectSignature;
										g_players[playerIdx].inputDisabledFlag = 2;
										craft->throttleSpeed = 0;
										craft->aiFlight.rollAccel = 0x4000;
										craft->aiFlight.turnAccel = 0x4000;
										craft->aiFlight.pitchAccel = 0x4000;
										msg_emitInFlightMessage(MSG_INITIATE_PICKUP, (int)playerIdx);
										return;
									}
								}

								fsfx_PlaySound(63, 0xffffu, playerIdx);
								msg_emitInFlightMessage(MSG_PICKUP_TOO_FAR_AWAY, (int)playerIdx);
								return;
							}

							fsfx_PlaySound(63, 0xffffu, playerIdx);
							msg_emitInFlightMessage(MSG_PICKUP_TOO_LARGE, (int)playerIdx);
							return;
						}

						fsfx_PlaySound(63, 0xffffu, playerIdx);
						msg_emitInFlightMessage(MSG_PICKUP_NOT_STATIONARY, (int)playerIdx);
						return;
					}

					fsfx_PlaySound(63, 0xffffu, playerIdx);
					msg_addMessagePtr(
						0, g_missionFlightGroups[g_objectTable[fetchingObjIdx].flightGroupIdx].fg.name);
					msg_emitInFlightMessage(MSG_ALREADY_TARGETED, (int)playerIdx);
					return;
				}

				fsfx_PlaySound(63, 0xffffu, playerIdx);
				msg_emitInFlightMessage(MSG_PICKUP_ALREADY_CARRY, (int)playerIdx);
				return;
			}
		}

		fsfx_PlaySound(63, 0xffffu, playerIdx);
		if (targetObjIdx == 0xffffu) {
			msg_emitInFlightMessage(MSG_PICKUP_NO_TARGET, (int)playerIdx);
			return;
		}
		msg_emitInFlightMessage(MSG_PICKUP_NOT_VALID, (int)playerIdx);
		return;
	} else {
		AiController* aiController;

		aiController = pai_GetEffectiveAIController(craft);
		aiController->maneuverMode = 0;
		aiController->targetObjIdx = 0xffffu;
		aiController->targetSignature = 0;
		aiController->hasLiveTarget = 0;
		g_players[playerIdx].inputDisabledFlag = 0;
		msg_emitInFlightMessage(MSG_PICKUP_ABORTED, (int)playerIdx);
		return;
	}
}

// FUNCTION: XWA 0x5079F0
void Player_ReleaseCarriedObject(unsigned int playerIdx) {
	CraftData* craft;
	int activeObjIdx;
	uint16_t carriedObjIdx;
	uint16_t invalidIndex;

	craft = NULL;
	invalidIndex = 0xffffu;
	if (g_players[playerIdx].mapCameraState) {
		activeObjIdx = g_players[playerIdx].altViewObjectIdx;
	} else {
		activeObjIdx = g_players[playerIdx].objectIndex;
	}

	if (activeObjIdx != invalidIndex) {
		craft = g_objectTable[activeObjIdx].mobj->pCraft;
	}
	if (craft->carriedObjectIndex == invalidIndex) {
		return;
	}

	carriedObjIdx = craft->carriedObjectIndex;
	craft->carriedObjectIndex = invalidIndex;
	craft->lastReleasedObjectIdx = carriedObjIdx;
	craft->aiFlight.motionScale = invalidIndex;
	craft->releaseClearTimer = 3;

	g_curCraft = g_objectTable[carriedObjIdx].mobj->pCraft;
	g_curCraft->carrierObjIdx = invalidIndex;

	if (g_provingGroundsModeActive) {
		g_objectTable[carriedObjIdx].mobj->speed = 0;
	} else {
		g_objectTable[carriedObjIdx].mobj->speed = g_objectTable[activeObjIdx].mobj->speed;
		if (g_objectTable[carriedObjIdx].mobj->speed > 5u) {
			g_objectTable[carriedObjIdx].mobj->speed =
				(uint16_t)(g_objectTable[carriedObjIdx].mobj->speed - 5u);
		}
	}

	fsfx_PlaySound(18, invalidIndex, playerIdx);
	msg_emitInFlightMessage(353, (int)playerIdx);
}

// FUNCTION: XWA 0x507B20
void Player_AutoGunnerToggle(unsigned int playerIdx) {
	unsigned int slotIdx;
	int playerObjIdx;
	CraftData* craft;

	craft = NULL;
	if (g_players[playerIdx].mapCameraState) {
		playerObjIdx = g_players[playerIdx].altViewObjectIdx;
	} else {
		playerObjIdx = g_players[playerIdx].objectIndex;
	}

	if (playerObjIdx != 0xffff) {
		MobileObject* mobj;

		mobj = g_objectTable[playerObjIdx].mobj;
		if (mobj != NULL) {
			craft = mobj->pCraft;
		}
	}

	if (craft == NULL) {
		OutputDebugStringA("NULL Craft data pointer in AutoGunnerToggle()!\n");
		return;
	}

	if (g_objectTable[playerObjIdx].objectType == OBJ_None) {
		return;
	}

	if (g_objectTable[playerObjIdx].genusId == GENUS_Fighter) {
		ModelDefIndex modelIndex;

		modelIndex = (ModelDefIndex)GetModelDefIndexFromType(g_objectTable[playerObjIdx].objectType);
#ifdef XWA_MODERN
		/* A mod can give any craft gunner seats. A count of -1 means that the
		   model has no gunner seat settings, so the stock test of the turret
		   cockpits applies. */
		if (XwaGunnerSeats_Count(g_objectTable[playerObjIdx].objectType) == 0 ||
			(XwaGunnerSeats_Count(g_objectTable[playerObjIdx].objectType) < 0 &&
			 g_modelDefs[(uint16_t)modelIndex].turretObjectType[0] == 0 &&
			 g_modelDefs[(uint16_t)modelIndex].turretObjectType[1] == 0)) {
			return;
		}
#else
		if (g_modelDefs[(uint16_t)modelIndex].turretObjectType[0] == 0 &&
			g_modelDefs[(uint16_t)modelIndex].turretObjectType[1] == 0) {
			return;
		}
#endif
	}

	if (g_players[playerIdx].currentSeatIdx == 0) {
		if (g_players[playerIdx].currentTargetObjectIdx == 0xffffu) {
			g_players[playerIdx].turretAutoFireState = 1;
			msg_emitInFlightMessage(MSG_GUNNER_DEFENSIVE, (int)playerIdx);
		} else {
			uint16_t targetObjIdx;
			MobileObject* targetMobj;
			int targetTeam;
			int playerIff;

			targetObjIdx = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;
			playerIff = (uint16_t)g_players[playerIdx].playerIff;
			targetMobj = g_objectTable[targetObjIdx].mobj;
			if (targetMobj != NULL) {
				targetTeam = targetMobj->team;
			} else {
				targetTeam = g_missionFlightGroups[g_objectTable[targetObjIdx].flightGroupIdx].fg.team;
			}

			if (targetTeam == playerIff) {
				g_players[playerIdx].turretAutoFireState = 1;
				msg_emitInFlightMessage(MSG_GUNNER_DEFENSIVE, (int)playerIdx);
			} else {
				if (g_missionTeams[playerIff].allies[targetTeam] == 1) {
					g_players[playerIdx].turretAutoFireState = 1;
					msg_emitInFlightMessage(MSG_GUNNER_DEFENSIVE, (int)playerIdx);
				} else {
					for (slotIdx = 0; slotIdx < craft->laserSlotCount; ++slotIdx) {
						WarheadInventoryEntry* weapon;

						weapon = &craft->warheadData[slotIdx];
						if (weapon->weaponType >= 4u) {
							if (g_players[playerIdx].currentTargetObjectIdx == weapon->turretTargetObjIdx) {
								weapon->turretTargetObjIdx = -1;
								g_players[playerIdx].turretAutoFireState = 1;
								msg_emitInFlightMessage(MSG_GUNNER_DEFENSIVE, (int)playerIdx);
							} else {
								weapon->turretTargetObjIdx = g_players[playerIdx].currentTargetObjectIdx;
								weapon->turretRotBucket = (int16_t)(59 * (slotIdx & 3u));
								g_players[playerIdx].turretAutoFireState = 2;
								msg_emitInFlightMessage(MSG_GUNNER_AUTOFIRE, (int)playerIdx);
							}
						}
					}
				}
			}
		}
	} else if (g_players[playerIdx].inputDisabledFlag == 0) {
		if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
			g_players[playerIdx].inputDisabledFlag = 5;
			msg_emitInFlightMessage(MSG_PILOT_TARGET_FOLLOW_ON, (int)playerIdx);
		}
	} else if (g_players[playerIdx].inputDisabledFlag == 5) {
		g_players[playerIdx].inputDisabledFlag = 0;
		msg_emitInFlightMessage(MSG_PILOT_TARGET_FOLLOW_OFF, (int)playerIdx);
	}

	fsfx_PlaySound(SFX_AUTOGUNNER_TOGGLE, 0xffffu, playerIdx);
}

// FUNCTION: XWA 0x507D60
// Handles destruction/loss of a player's current (or map-camera) craft. Saves
// player craft settings, processes flight-group wave completion for map-camera
// exits, records the craft loss and top attacker, notifies a linked checkpoint
// player, and finally turns the craft object into a tumbling destroyed object
// with a short lifetime. Returns 20 (the craft's post-destruction speed floor),
// or the fsfx_PlaySound result on the hyperspace/replay early-out.
int Player_HandleCraftDestruction(unsigned int playerIdx) {
	int altViewObjectIdx;
	int checkpointPlayerIdx;
	int i;
	CraftData* pCraft;
	int topAttackerPlayerIdx;
	uint16_t modelIndex;
	uint16_t maxTumbleAngle;
	uint16_t spinRate;
	MobileObject* mobj;

	pCraft = NULL;
	i = 0;
	altViewObjectIdx = g_players[playerIdx].mapCameraState ? g_players[playerIdx].altViewObjectIdx
														   : g_players[playerIdx].objectIndex;

	// Find a connected checkpoint partner bound to the same craft object.
	checkpointPlayerIdx = -1;
	do {
		if (g_players[i].connectedFlag && g_players[i].hasCheckpointFlag &&
			g_players[i].objectIndex == altViewObjectIdx)
			checkpointPlayerIdx = i;
		++i;
	} while (i < XWA_PLAYER_COUNT);

	if (altViewObjectIdx != 0xFFFF)
		pCraft = g_objectTable[altViewObjectIdx].mobj->pCraft;

	// Proving-grounds: stamp recovery state and impose a short respawn penalty.
	if (g_provingGroundsModeActive && altViewObjectIdx != 0xFFFF) {
		int seconds;
		int penaltyUntilSeconds;

		seconds = Mission_GameTimeToSeconds(g_missionElapsedClock.hours, g_missionElapsedClock.minutes,
											g_missionElapsedClock.seconds);
		Yard_SavePlayerRecoveryState(altViewObjectIdx);
		penaltyUntilSeconds = g_yardContext.playerChallengeStates[playerIdx].penaltyUntilSeconds;
		if (penaltyUntilSeconds > seconds)
			g_yardContext.playerChallengeStates[playerIdx].penaltyUntilSeconds = penaltyUntilSeconds + 5;
		else
			g_yardContext.playerChallengeStates[playerIdx].penaltyUntilSeconds = seconds + 5;
	}

	Player_SaveCraftSettings(playerIdx);
	if (checkpointPlayerIdx != -1)
		Player_SaveCraftSettings(checkpointPlayerIdx);

	if (g_players[playerIdx].mapCameraState) {
		Mission_ProcessFlightGroupWaveCompletion(g_players[playerIdx].boundFlightGroupIdx);
		g_players[playerIdx].mapCameraState = 0;
		if (!Player_BindToAvailableCraft(playerIdx, 0xFFFFu, g_players[playerIdx].boundObjectSignature, 0)) {
			Hud_RestorePlayerHudState(playerIdx);
			g_players[playerIdx].mapCameraState = 0;
			g_players[playerIdx].altViewObjectIdx = 0xFFFF;
			if (playerIdx == (unsigned int)g_localPlayer)
				ForceFeedback_EnableEffects();
		}
	}

	if (g_players[playerIdx].hyperspacePhase || g_replayViewMode)
		return fsfx_PlaySound(68, 0xFFFFu, playerIdx);

	topAttackerPlayerIdx = Mission_RecordPlayerCraftLoss(altViewObjectIdx, 1);
	Player_StartPostDestructionState(playerIdx, 0xFFFFu, topAttackerPlayerIdx);
	if (checkpointPlayerIdx != -1)
		Player_StartPostDestructionState(checkpointPlayerIdx, 0xFFFFu, topAttackerPlayerIdx);

	// Turn the craft into a tumbling destroyed object with a short lifetime.
	modelIndex = pCraft->modelDefIndex;
	spinRate = (uint16_t)((GameRand() & 0x3FFF) + 0x2000);
	maxTumbleAngle = g_modelDefs[modelIndex].maxTumbleAngle;
	while (spinRate > maxTumbleAngle)
		spinRate >>= 1;
	g_objectTable[altViewObjectIdx].mobj->rollImpulseRate = 0;
	g_objectTable[altViewObjectIdx].mobj->spinRate = spinRate;
	g_objectTable[altViewObjectIdx].mobj->spinRateFrac = 0;
	g_objectTable[altViewObjectIdx].mobj->renderOffsetX = 0;
	g_objectTable[altViewObjectIdx].mobj->renderOffsetY = 0;
	g_objectTable[altViewObjectIdx].mobj->renderOffsetZ = 0;
	MobileObject_SetRandomSpinAxis(altViewObjectIdx);
	pCraft->craftState = CRAFT_STATE_DYING;
	g_objectTable[altViewObjectIdx].mobj->lifetimeTimer = 472;
#ifdef XWA_MODERN
	XwaEffectRecords_StartDying(altViewObjectIdx, 472);
#endif
	mobj = g_objectTable[altViewObjectIdx].mobj;
	if (mobj->speed < 20u)
		mobj->speed = 20;
	return 20;
}

// FUNCTION: XWA 0x508020
void Player_HandleReportInCommand(int playerIdx, int targetObjIdx) {
	int activeObjIdx;
	CraftData* craft;
	uint8_t mapCameraState;

	mapCameraState = g_players[playerIdx].mapCameraState;
	craft = NULL;
	if (mapCameraState) {
		activeObjIdx = g_players[playerIdx].altViewObjectIdx;
	} else {
		activeObjIdx = g_players[playerIdx].objectIndex;
	}

	if (activeObjIdx != 0xffff) {
		craft = g_objectTable[activeObjIdx].mobj->pCraft;
	}

	if (!mapCameraState && (craft == NULL || (craft->workingSubsystems & 0x200u) == 0)) {
		g_msgArgTable[0] = MSG_COMMUNICATIONS;
		g_msgArgTable[1] = MSG_DAMAGED;
		msg_emitInFlightMessage(MSG_SYSTEMCOND, playerIdx);
		return;
	}

	if (targetObjIdx == 0xffff) {
		uint16_t currentTargetObjIdx;
		ObjectRecord* targetObj;
		MobileObject* targetMobj;
		int targetTeam;
		uint16_t playerIff;

		currentTargetObjIdx = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;
		if (currentTargetObjIdx != 0xffffu && currentTargetObjIdx >= g_activeRegionObjectSlotStart &&
			currentTargetObjIdx < g_activeRegionCraftObjectSlotEnd) {
			playerIff = (uint16_t)g_players[playerIdx].playerIff;
			targetObj = &g_objectTable[currentTargetObjIdx];
			targetMobj = targetObj->mobj;
			if (targetMobj != NULL) {
				targetTeam = targetMobj->team;
			} else {
				targetTeam = g_missionFlightGroups[targetObj->flightGroupIdx].fg.team;
			}

			if (targetTeam == playerIff || g_missionTeams[playerIff].allies[targetTeam] != 0) {
				if (targetObj->playerOwnerIdx == -1) {
					AiController* aiController;
					CraftData* reportCraft;
					uint16_t reportMessageId;
					uint16_t reportObjIdx;

					g_curCraft = targetObj->mobj->pCraft;
					aiController = pai_GetEffectiveAIController(g_curCraft);
					reportCraft = g_curCraft;
					reportMessageId = g_planReportMessageIdByPlanId[aiController->pendingPlanId];
					reportObjIdx = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;
					msg_reportmessage(reportObjIdx, reportCraft, reportMessageId);
					return;
				} else {
					int requesterIff;
					int otherPlayerIdx;
					int result;

					requesterIff = g_players[playerIdx].playerIff;
					result = g_localPlayer;
					for (otherPlayerIdx = 0; otherPlayerIdx < XWA_PLAYER_COUNT; ++otherPlayerIdx) {
						PlayerData* otherPlayer;

						otherPlayer = &g_players[otherPlayerIdx];
						if (otherPlayerIdx != playerIdx && otherPlayer->connectedFlag == 1 &&
							otherPlayer->playerIff == requesterIff &&
							otherPlayer->objectIndex == currentTargetObjIdx && otherPlayerIdx == result) {
							fsfx_PlaySound(SFX_REPORT_REQUEST, 0xffffu, (unsigned int)result);
							msg_addMessagePtr(0, NetSession_GetPlayerName(playerIdx));
							msg_emitInFlightMessage(MSG_REPORT_IN, g_localPlayer);
							result = g_localPlayer;
						}
					}
				}
			}
		}
	} else {
		ObjectRecord* targetObj;
		int targetPlayerIdx;

		targetObj = &g_objectTable[targetObjIdx];
		targetPlayerIdx = targetObj->playerOwnerIdx;
		if (targetPlayerIdx == -1) {
			AiController* aiController;

			g_curCraft = targetObj->mobj->pCraft;
			aiController = pai_GetEffectiveAIController(g_curCraft);
			msg_reportmessage(targetObjIdx, g_curCraft,
							  g_planReportMessageIdByPlanId[aiController->pendingPlanId]);
		} else {
			int requesterIff;
			int otherPlayerIdx;
			int result;

			requesterIff = g_players[playerIdx].playerIff;
			result = g_localPlayer;
			for (otherPlayerIdx = 0; otherPlayerIdx < XWA_PLAYER_COUNT; ++otherPlayerIdx) {
				PlayerData* otherPlayer;

				otherPlayer = &g_players[otherPlayerIdx];
				if (otherPlayerIdx != playerIdx && otherPlayer->connectedFlag == 1 &&
					otherPlayer->playerIff == requesterIff && otherPlayer->objectIndex == targetObjIdx &&
					otherPlayerIdx == result) {
					fsfx_PlaySound(SFX_REPORT_REQUEST, 0xffffu, (unsigned int)result);
					msg_addMessagePtr(0, NetSession_GetPlayerName(playerIdx));
					msg_emitInFlightMessage(MSG_REPORT_IN, g_localPlayer);
					result = g_localPlayer;
				}
			}
		}
	}
}

// FUNCTION: XWA 0x5082F0
void Player_HandleEvadeCommand(int playerIdx, int targetObjIdx) {
	CraftData* craft;
	int activeObjIdx;
	unsigned int otherPlayerIdx;

	craft = NULL;
	if (g_players[playerIdx].mapCameraState) {
		activeObjIdx = g_players[playerIdx].altViewObjectIdx;
	} else {
		activeObjIdx = g_players[playerIdx].objectIndex;
	}

	if (activeObjIdx != 0xffff) {
		craft = g_objectTable[activeObjIdx].mobj->pCraft;
	}

	if (!g_players[playerIdx].mapCameraState && (craft == NULL || (craft->workingSubsystems & 0x200u) == 0)) {
		g_msgArgTable[0] = MSG_COMMUNICATIONS;
		g_msgArgTable[1] = MSG_DAMAGED;
		msg_emitInFlightMessage(MSG_SYSTEMCOND, playerIdx);
		return;
	}

	if (targetObjIdx == 0xffff) {
		int16_t canCommand;

		canCommand =
			Player_CanRadioCommandCraft((uint16_t)g_players[playerIdx].currentTargetObjectIdx, playerIdx);
		if (canCommand) {
			AiController* aiController;

			g_curCraft = g_objectTable[(uint16_t)g_players[playerIdx].currentTargetObjectIdx].mobj->pCraft;
			aiController = pai_GetEffectiveAIController(g_curCraft);
			if (strcmp(g_planTable[aiController->pendingPlanId].name, "craftwaitforgopln") == 0) {
				aiController->pendingPlanId = (uint8_t)aiController->savedPlanId;
				pai_setupcraftcontext((uint16_t)g_players[playerIdx].currentTargetObjectIdx);
				pai_ApplyPendingPlanTargetAndManeuver((uint16_t)g_players[playerIdx].currentTargetObjectIdx);
				aiController->candidateTargetIdx = 251;
				return;
			}

			aiController->candidateTargetIdx = 251;
			return;
		}

		for (otherPlayerIdx = 0; otherPlayerIdx < XWA_PLAYER_COUNT; ++otherPlayerIdx) {
			if (g_players[otherPlayerIdx].objectIndex ==
				(int)(uint16_t)g_players[playerIdx].currentTargetObjectIdx) {
				if (g_players[playerIdx].playerIff == g_players[otherPlayerIdx].playerIff) {
					g_players[otherPlayerIdx].pendingActionId = 9;
					g_players[otherPlayerIdx].pendingActionIssuerPlayerIdx = (int16_t)playerIdx;
					g_players[otherPlayerIdx].pendingActionTimer = 1416;
					if (otherPlayerIdx == g_localPlayer) {
						fsfx_PlaySound(127, 0xffffu, (unsigned int)g_localPlayer);
						msg_addMessagePtr(0, NetSession_GetPlayerName(playerIdx));
						msg_emitInFlightMessage(MSG_EVADE, g_localPlayer);
					}
				} else {
					g_msgSenderIff = (uint16_t)g_players[playerIdx].iff;
					msg_emitInFlightMessage(MSG_NO_COMMLINK, playerIdx);
				}
			}
		}
	} else {
		ObjectRecord* targetObj;

		targetObj = &g_objectTable[targetObjIdx];
		if (g_objectTable[targetObjIdx].playerOwnerIdx == -1) {
			AiController* aiController;

			g_curCraft = targetObj->mobj->pCraft;
			aiController = pai_GetEffectiveAIController(g_curCraft);
			if (strcmp(g_planTable[aiController->pendingPlanId].name, "craftwaitforgopln") == 0) {
				aiController->pendingPlanId = (uint8_t)aiController->savedPlanId;
				pai_setupcraftcontext(targetObjIdx);
				pai_ApplyPendingPlanTargetAndManeuver(targetObjIdx);
			}

			aiController->candidateTargetIdx = 251;
			return;
		} else {
			for (otherPlayerIdx = 0; otherPlayerIdx < XWA_PLAYER_COUNT; ++otherPlayerIdx) {
				if (g_players[otherPlayerIdx].objectIndex == targetObjIdx) {
					if (g_players[playerIdx].playerIff == g_players[otherPlayerIdx].playerIff) {
						g_players[otherPlayerIdx].pendingActionId = 9;
						g_players[otherPlayerIdx].pendingActionIssuerPlayerIdx = (int16_t)playerIdx;
						g_players[otherPlayerIdx].pendingActionTimer = 1416;
						if (otherPlayerIdx == g_localPlayer) {
							fsfx_PlaySound(127, 0xffffu, (unsigned int)g_localPlayer);
							msg_addMessagePtr(0, NetSession_GetPlayerName(playerIdx));
							msg_emitInFlightMessage(MSG_EVADE, g_localPlayer);
						}
					} else {
						g_msgSenderIff = (uint16_t)g_players[playerIdx].iff;
						msg_emitInFlightMessage(MSG_NO_COMMLINK, playerIdx);
					}
				}
			}
		}
	}
}

// FUNCTION: XWA 0x508630
void Player_HandleCoverMeCommand(int playerIdx, int targetObjIdx) {
	CraftData* craft;
	int activeObjIdx;
	uint16_t attackerObjIdx;
	unsigned int otherPlayerIdx;

	craft = NULL;
	if (g_players[playerIdx].mapCameraState) {
		activeObjIdx = g_players[playerIdx].altViewObjectIdx;
	} else {
		activeObjIdx = g_players[playerIdx].objectIndex;
	}

	if (activeObjIdx != 0xffff) {
		craft = g_objectTable[activeObjIdx].mobj->pCraft;
	}

	if ((craft->workingSubsystems & 0x200u) != 0) {
		attackerObjIdx = (uint16_t)Player_FindAttackerOfTarget((uint16_t)activeObjIdx, (int16_t)activeObjIdx);

		if (attackerObjIdx != 0xffffu) {
			if (targetObjIdx != 0xffff) {
				if (g_objectTable[targetObjIdx].playerOwnerIdx == -1) {
					Player_IssueAiWingmanTargetOrder(attackerObjIdx, targetObjIdx, MSG_ACK_COVER_ME, 9u,
													 playerIdx);
				}
			} else {
				Player_IssueAiWingmanTargetOrder(attackerObjIdx, 0xffffu, MSG_ACK_COVER_ME, 9u, playerIdx);
			}
		}

		for (otherPlayerIdx = 0; otherPlayerIdx < XWA_PLAYER_COUNT; ++otherPlayerIdx) {
			int otherObjIdx;
			unsigned int otherPlayerIff;
			unsigned int playerIff;

			if (otherPlayerIdx == playerIdx || g_players[otherPlayerIdx].connectedFlag != 1) {
				continue;
			}

			otherObjIdx = g_players[otherPlayerIdx].objectIndex;
			if (attackerObjIdx == otherObjIdx || otherObjIdx == 0xffff) {
				continue;
			}

			otherPlayerIff = (uint16_t)g_players[otherPlayerIdx].playerIff;
			playerIff = (uint16_t)g_players[playerIdx].playerIff;
			if (playerIff != otherPlayerIff && g_missionTeams[otherPlayerIff].allies[playerIff] == 0) {
				continue;
			}

			if (g_players[otherPlayerIdx].pendingActionId != 0) {
				continue;
			}

			craft = g_objectTable[otherObjIdx].mobj->pCraft;
			if (craft == NULL || (craft->workingSubsystems & 0x200u) == 0) {
				continue;
			}

			g_players[otherPlayerIdx].pendingActionId = 5;
			g_players[otherPlayerIdx].pendingActionIssuerPlayerIdx = (int16_t)playerIdx;
			if (attackerObjIdx != 0xffffu) {
				g_players[otherPlayerIdx].pendingActionParam = (int16_t)attackerObjIdx;
			} else {
				g_players[otherPlayerIdx].pendingActionParam = (int16_t)activeObjIdx;
			}

			g_players[otherPlayerIdx].pendingActionTimer = 1416;
			if (otherPlayerIdx == g_localPlayer) {
				fsfx_PlaySound(127, 0xffffu, (unsigned int)g_localPlayer);
				msg_addMessagePtr(0, NetSession_GetPlayerName(playerIdx));
				if (attackerObjIdx != 0xffffu) {
					msg_emitInFlightMessage(MSG_COVER_ME_ATTACKER, g_localPlayer);
				} else {
					msg_emitInFlightMessage(MSG_COVER_ME, g_localPlayer);
				}
			}
		}
	} else {
		g_msgArgTable[0] = MSG_COMMUNICATIONS;
		g_msgArgTable[1] = MSG_DAMAGED;
		msg_emitInFlightMessage(MSG_SYSTEMCOND, playerIdx);
	}
}

// FUNCTION: XWA 0x508860
void Player_HandleResupplyCommand(int playerIdx, int targetObjIdx) {
	CraftData* craft;
	int activeObjIdx;
	AiController* aiController;
	const char* pendingPlanName;

	craft = NULL;
	if (g_players[playerIdx].mapCameraState) {
		activeObjIdx = g_players[playerIdx].altViewObjectIdx;
	} else {
		activeObjIdx = g_players[playerIdx].objectIndex;
	}

	if (activeObjIdx != 0xffff) {
		craft = g_objectTable[activeObjIdx].mobj->pCraft;
	}

	if ((craft->workingSubsystems & 0x200u) != 0) {
		if (targetObjIdx == 0xffff) {
			uint16_t currentTargetObjIdx;

			currentTargetObjIdx = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;
			if (currentTargetObjIdx == 0xffffu || currentTargetObjIdx < g_activeRegionObjectSlotStart ||
				currentTargetObjIdx >= g_activeRegionCraftObjectSlotEnd) {
				return;
			}

			g_curCraft = g_objectTable[currentTargetObjIdx].mobj->pCraft;
			aiController = pai_GetEffectiveAIController(g_curCraft);
			pai_setupcraftcontext((uint16_t)g_players[playerIdx].currentTargetObjectIdx);
			pendingPlanName = g_planTable[aiController->pendingPlanId].name;
			if ((strcmp(pendingPlanName, "boardtogivepln") == 0 ||
				 strcmp(pendingPlanName, "board3pln") == 0) &&
				pai_CurrentOrderTargetsMatchObject((uint16_t)activeObjIdx)) {
				aiController->candidateTargetIdx = (uint16_t)activeObjIdx;
				msg_radioMessage((uint16_t)g_players[playerIdx].currentTargetObjectIdx, g_curCraft,
								 MSG_RELOAD_ON_WAY, 0, 0);
				return;
			}
		} else {
			g_curCraft = g_objectTable[targetObjIdx].mobj->pCraft;
			aiController = pai_GetEffectiveAIController(g_curCraft);
			pai_setupcraftcontext(targetObjIdx);
			pendingPlanName = g_planTable[aiController->pendingPlanId].name;
			if ((strcmp(pendingPlanName, "boardtogivepln") == 0 ||
				 strcmp(pendingPlanName, "board3pln") == 0) &&
				pai_CurrentOrderTargetsMatchObject((uint16_t)activeObjIdx)) {
				aiController->candidateTargetIdx = (uint16_t)activeObjIdx;
				msg_radioMessage((uint16_t)g_players[playerIdx].currentTargetObjectIdx, g_curCraft,
								 MSG_RELOAD_ON_WAY, 0, 0);
				return;
			}
		}

		g_msgSenderIff = (uint16_t)g_players[playerIdx].iff;
		msg_emitInFlightMessage(MSG_NO_COMMLINK, playerIdx);
		return;
	}

	g_msgArgTable[0] = MSG_COMMUNICATIONS;
	g_msgArgTable[1] = MSG_DAMAGED;
	msg_emitInFlightMessage(MSG_SYSTEMCOND, playerIdx);
}

// FUNCTION: XWA 0x508AF0
void Player_HandleHyperspaceCommand(CraftData* craft, unsigned int playerIdx, char hyperMode) {
	if (g_flightSimSideEffectsSuppressed) {
		return;
	}

	if (craft->systemFlags & 0x80u) {
		uint16_t gravityWellActive;
		uint16_t objIdx;

		if (g_provingGroundsModeActive) {
			g_flightMissionEndPending = 1;
			g_players[playerIdx].connectedFlag = 2;
			return;
		}

		if ((craft->workingSubsystems & 0x80u) == 0 && !g_inHangarReady) {
			g_msgArgTable[0] = MSG_HYPERDRIVE;
			g_msgArgTable[1] = MSG_DAMAGED;
			msg_emitInFlightMessage(MSG_SYSTEMCOND, (int)playerIdx);
			return;
		}

		gravityWellActive = 0;
		for (objIdx = g_activeRegionObjectSlotStart; objIdx < g_activeRegionCraftObjectSlotEnd; ++objIdx) {
#ifdef XWA_MODERN
			/* A model can add a gravity well, or remove the one that its
			   object type has. */
			if (XwaCraftHyperspace_HasGravityWell(g_objectTable[objIdx].objectType)) {
#else
			if (g_objectTable[objIdx].objectType == OBJ_Interdictor2 ||
				g_objectTable[objIdx].objectType == OBJ_ModStrikeCruiser) {
#endif
				MobileObject* mobj;

				mobj = g_objectTable[objIdx].mobj;
				if ((uint8_t)mobj->iff != g_players[playerIdx].iff && mobj->pCraft->workingSubsystems) {
					gravityWellActive = 1;
				}
			}
		}

		if (gravityWellActive) {
			msg_emitInFlightMessage(MSG_NO_HYPERSPACE, (int)playerIdx);
			fsfx_PlaySound(119, 0xffffu, playerIdx);
			return;
		}

		if (g_filmPlaybackMode && g_filmOverlayActive == 1) {
			Hud_SetHudViewState(g_players[g_localPlayer].viewState.hudStateLive, g_localPlayer);
			g_filmOverlayActive = 0;
			Hud_SyncLocalSoftwareHudMasks(1);
		}
		if (g_players[playerIdx].viewState.externalCameraActive) {
			Hud_SetHudEnabled((int)playerIdx, 1);
		}
		g_players[playerIdx].padlockActive = 0;
		g_players[playerIdx].lookYawOffset = 0;
		g_players[playerIdx].lookPitchOffset = 0;
		if ((int)playerIdx == g_localPlayer) {
			if (!g_useHardware3D) {
				Hud_EnableHudDrawElements();
			}
			Hud_ClearReadyMessageQueue();
			Flight_InitOutboundHyperspaceStreaks();
			FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_TRANSFER, 0);
			FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_ARRIVAL, 0);
			FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_JUMP, 1);
			g_cockpitLights[COCKPIT_LIGHT_HYPERSPACE_JUMP].startTime = g_gameTime;
		}

		msg_emitInFlightMessage(MSG_HYPER_PREPARE, (int)playerIdx);
		g_players[playerIdx].hyperspacePhase = PLAYER_HYPERSPACE_OUTBOUND;
		g_players[playerIdx].hyperspaceRuntime.targetRegionOrMode = hyperMode;
		g_players[playerIdx].hyperspaceRuntime.phaseElapsedTicks = 0;
		g_players[playerIdx].viewState.externalCameraActive = 0;
		g_players[playerIdx].viewState.playerInputBlocked = 0;
		g_players[playerIdx].viewState.cameraFocusObjIdx = g_players[playerIdx].objectIndex;
		Hud_SetHudViewState(19, (int)playerIdx);
		g_players[playerIdx].viewState.hudAimX = 0;
		g_players[playerIdx].viewState.hudAimY = 0;
		g_players[playerIdx].viewState.cameraPanDeltaX = 0;
		g_players[playerIdx].viewState.cameraPanDeltaY = 0;
		g_players[playerIdx].viewState.cameraPanDeltaZ = 0;
		g_players[playerIdx].viewState.cameraPitchDelta = 0;
		g_players[playerIdx].viewState.cameraYawDelta = 0;
		g_players[playerIdx].viewState.cameraRollDelta = 0;
		g_players[playerIdx].viewState.field_32 = 0;
		*(uint32_t*)&g_players[playerIdx].targetPresetSlot[0] = 0xffffffffu;
		*(uint32_t*)&g_players[playerIdx].targetPresetSlot[2] = 0xffffffffu;

		if (g_players[playerIdx].turretAutoFireState == 2) {
			uint16_t slotIdx;

			for (slotIdx = 0; slotIdx < craft->laserSlotCount; ++slotIdx) {
				if (craft->warheadData[slotIdx].weaponType >= 4u) {
					craft->warheadData[slotIdx].turretTargetObjIdx = -1;
				}
			}
		}

		if (!g_players[playerIdx].hasCheckpointFlag) {
			int16_t objectType;

			objectType = g_objectTable[g_players[playerIdx].objectIndex].objectType;
#ifdef XWA_MODERN
			/* Articulated models close their S-foils only with
			   sfoils.close_in_hyperspace. */
			if (XwaArticulation_TriggerPasses(g_players[playerIdx].objectIndex,
											  XWA_ARTICULATION_HYPERSPACE_DEPARTURE,
											  objectType == OBJ_XWing || objectType == OBJ_BWing) &&
				(craft->sFoilState & 2u) == 0) {
#else
			if ((objectType == OBJ_XWing || objectType == OBJ_BWing) && (craft->sFoilState & 2u) == 0) {
#endif
				craft->sFoilState = (uint8_t)(craft->sFoilState | 3u);
				if ((int)playerIdx == g_localPlayer) {
#ifdef XWA_MODERN
					fsfx_PlaySound(XwaCraftSounds_SFoil(playerIdx, 120), 0xffffu, playerIdx);
#else
					fsfx_PlaySound(120, 0xffffu, playerIdx);
#endif
				}
			}
		}

		if ((int)playerIdx == g_localPlayer) {
			return;
		}

		msg_addMessagePtr(0, NetSession_GetPlayerName((int)playerIdx));
		msg_emitInFlightMessage(MSG_INITIATING_HYPER, g_localPlayer);
		return;
	}

	{
		uint16_t alternateMothershipObjIdx;
		uint16_t departureMothershipObjIdx;
		uint16_t objIdx;
		uint8_t alternateMothershipUsed;
		uint8_t departureMethod;

		objIdx = (uint16_t)g_activeRegionObjectSlotStart;
		departureMothershipObjIdx = 0xffffu;
		alternateMothershipObjIdx = 0xffffu;
		for (; objIdx < g_activeRegionCraftObjectSlotEnd; ++objIdx) {
			departureMethod =
				g_missionFlightGroups[g_objectTable[g_players[playerIdx].objectIndex].flightGroupIdx]
					.fg.departMethod;
			alternateMothershipUsed =
				g_missionFlightGroups[g_objectTable[g_players[playerIdx].objectIndex].flightGroupIdx]
					.fg.alternateMothershipUsed;
			if (departureMethod == 1 && g_objectTable[objIdx].objectType != OBJ_None &&
				g_objectTable[objIdx].flightGroupIdx ==
					g_missionFlightGroups[g_objectTable[g_players[playerIdx].objectIndex].flightGroupIdx]
						.fg.departureMothership) {
				departureMothershipObjIdx = objIdx;
			}
			if (alternateMothershipUsed == 1 && g_objectTable[objIdx].objectType != OBJ_None &&
				g_objectTable[objIdx].flightGroupIdx ==
					g_missionFlightGroups[g_objectTable[g_players[playerIdx].objectIndex].flightGroupIdx]
						.fg.alternateMothership) {
				alternateMothershipObjIdx = objIdx;
			}
		}

		if (departureMothershipObjIdx != 0xffffu && alternateMothershipObjIdx != 0xffffu) {
			msg_formatObjectName(departureMothershipObjIdx, 0, g_flightTextScratchBuffer);
			msg_addMessagePtr(0, g_flightTextScratchBuffer);
			msg_formatObjectName(alternateMothershipObjIdx, 0, outName);
			msg_addMessagePtr(1, outName);
			msg_emitInFlightMessage(MSG_RETURN_HANGAR2, (int)playerIdx);
		} else if (departureMothershipObjIdx != 0xffffu) {
			msg_formatObjectName(departureMothershipObjIdx, 0, g_flightTextScratchBuffer);
			msg_addMessagePtr(0, g_flightTextScratchBuffer);
			msg_emitInFlightMessage(MSG_RETURN_HANGAR, (int)playerIdx);
		} else if (alternateMothershipObjIdx != 0xffffu) {
			msg_formatObjectName(alternateMothershipObjIdx, 0, g_flightTextScratchBuffer);
			msg_addMessagePtr(0, g_flightTextScratchBuffer);
			msg_emitInFlightMessage(MSG_RETURN_HANGAR, (int)playerIdx);
		}
	}
}

// FUNCTION: XWA 0x508FF0
int Player_FindLinkedGunnerForFlightGroup(int playerIdx) {
	int i;

	for (i = 0; i < XWA_PLAYER_COUNT; ++i) {
		if (i != playerIdx && g_players[i].connectedFlag && g_players[i].hasCheckpointFlag &&
			g_players[i].boundFlightGroupIdx == g_players[playerIdx].boundFlightGroupIdx) {
			return i;
		}
	}

	return -1;
}

// FUNCTION: XWA 0x509040
int Flight_ApplyConfigToRuntime(GameConfig* oldConfig, GameConfig* newConfig) {
	unsigned int ffStrength;
	unsigned int ffCenterStrength;
	int musicWasStarted;
	int boundFlightGroupIdx;
	uint8_t oldFfEnabled;
	uint8_t ffEnabled;

	if (g_pilotData.missionDirectoryId == MISSION_DIRECTORY_SKIRMISH || !g_pilotData.campaignMode) {
		g_flightCollisionsEnabled = newConfig->collisions;
	} else {
		g_flightCollisionsEnabled = newConfig->tourCollisions;
	}

	if (g_flightPlayerCount == 1 && g_pilotData.missionDirectoryId != MISSION_DIRECTORY_SKIRMISH) {
		if (g_pilotData.campaignMode) {
			if (newConfig->tourInvulnerable) {
				boundFlightGroupIdx = g_players[g_localPlayer].boundFlightGroupIdx;
				g_missionFlightGroups[boundFlightGroupIdx].fg.status1 = 20;
			}
			if (newConfig->tourUnlimitedAmmo) {
				boundFlightGroupIdx = g_players[g_localPlayer].boundFlightGroupIdx;
				g_missionFlightGroups[boundFlightGroupIdx].fg.status2 = 21;
			}
		} else {
			if (newConfig->invulnerable) {
				boundFlightGroupIdx = g_players[g_localPlayer].boundFlightGroupIdx;
				g_missionFlightGroups[boundFlightGroupIdx].fg.status1 = 20;
			}
			if (newConfig->unlimitedAmmo) {
				boundFlightGroupIdx = g_players[g_localPlayer].boundFlightGroupIdx;
				g_missionFlightGroups[boundFlightGroupIdx].fg.status2 = 21;
			}
		}
	}

	g_players[0].throttlePreset[0] = (int16_t)(0xffffu * (unsigned int)newConfig->presetThrottle[0] / 100u);
	g_players[0].laserPreset[0] = newConfig->presetLaser[0];
	g_players[0].shieldPreset[0] = newConfig->presetShield[0];
	g_players[0].beamPreset[0] = newConfig->presetBeam[0];
	g_players[0].throttlePreset[1] = (int16_t)(0xffffu * (unsigned int)newConfig->presetThrottle[1] / 100u);
	g_players[0].laserPreset[1] = newConfig->presetLaser[1];
	g_players[0].shieldPreset[1] = newConfig->presetShield[1];
	g_players[0].beamPreset[1] = newConfig->presetBeam[1];

	musicWasStarted = 0;
	if (oldConfig->musicEnabled) {
		if (!newConfig->musicEnabled) {
			Music_Stop();
		}
	} else if (newConfig->musicEnabled) {
		musicWasStarted = 1;
	}

	if (newConfig->musicEnabled) {
		Music_SetState(g_selectedMusicState);
		Music_Update();
		if (musicWasStarted == 1 || oldConfig->musicVolume != newConfig->musicVolume) {
			if (newConfig->musicVolume == 10) {
				Music_SetVolume(127);
			} else {
				Music_SetVolume(13 * newConfig->musicVolume);
			}
		}
	} else {
		Music_Stop();
	}

	g_hudColors[0] = (uint32_t)FrontendColor_GetIndexed(newConfig->hudColor[g_flightPlayerCount > 1]);
	g_hudColors[1] = g_hudColors[newConfig->hudColor[g_flightPlayerCount > 1] + 2];

	g_backdropsEnabled = newConfig->backdrop[g_flightPlayerCount > 1];
	g_debrisEnabled = newConfig->debris[g_flightPlayerCount > 1];

	switch (newConfig->starDensity[g_flightPlayerCount > 1]) {
		case 0:
			g_starDensity = 4;
			break;
		case 1:
			g_starDensity = 2;
			break;
		case 2:
			g_starDensity = 1;
			break;
	}

	switch (newConfig->localLights[g_flightPlayerCount > 1]) {
		case 0:
			g_localLightsLevel = 0;
			break;
		case 1:
			g_localLightsLevel = 1;
			break;
		case 2:
			g_localLightsLevel = 2;
			break;
	}

	if (!newConfig->use3dHardware[g_flightPlayerCount > 1]) {
		g_specularEnabled = newConfig->specular[g_flightPlayerCount > 1] != 0;
	} else {
		g_specularEnabled = 0;
	}
	g_dirLightingEnabled = newConfig->diffuse[g_flightPlayerCount > 1] != 0;

	if (!(uint16_t)Renderer_IsTextureClampSupported() || !g_gameConfig.hitEffects[g_flightPlayerCount > 1]) {
		g_hitEffectsEnabled = 0;
	} else {
		g_hitEffectsEnabled = 1;
	}
	g_particleEffectsEnabled = g_gameConfig.particleEffects[g_flightPlayerCount > 1];
	g_trailsEnabled = g_gameConfig.trails[g_flightPlayerCount > 1];

	oldFfEnabled = oldConfig->ffEnabled;
	ffEnabled = newConfig->ffEnabled;
	if (oldFfEnabled && !ffEnabled) {
		ForceFeedback_ShutdownDevice();
	} else if (ffEnabled && !oldFfEnabled) {
		ForceFeedback_Init();
	}

	ffStrength = 1250u * (unsigned int)newConfig->ffStrength;
	if (ffStrength > 10000u) {
		ffStrength = 10000u;
	}
	ffCenterStrength = 1250u * (unsigned int)newConfig->ffCenter;
	if (ffCenterStrength > 10000u) {
		ffCenterStrength = 10000u;
	}
	ForceFeedback_SetCenteringStrength(ffCenterStrength);
	ForceFeedback_SetStrength(ffStrength);
	return 1;
}

// FUNCTION: XWA 0x509410
void Player_StepExtView(int playerIdx) {
	PlayerData* player;
	PlayerViewState* viewState;
	int16_t currentTargetObjectIdx;

	player = &g_players[playerIdx];
	viewState = &player->viewState;

	if (player->mapCameraState != 0) {
		currentTargetObjectIdx = player->currentTargetObjectIdx;
		if ((uint16_t)currentTargetObjectIdx != 0xffffu) {
			uint16_t targetObjIdx;

			targetObjIdx = (uint16_t)currentTargetObjectIdx;
			viewState->cameraFocusObjIdx = targetObjIdx;
			viewState->cameraDistance =
				4 * g_objectTypes[(uint16_t)g_objectTable[targetObjIdx].objectType].maxBoundsExtent;
			if (player->mapCameraState > 1u) {
				player->mapCameraState = 1;
				viewState->hudAimX = 0;
			}
		}
		return;
	}

	viewState->externalCameraActive = (uint16_t)(viewState->externalCameraActive == 0);
	viewState->transitionTimer = 0;
	viewState->hudAimY = 0;
	viewState->hudAimX = 0;

	if (playerIdx == g_localPlayer && viewState->externalCameraActive == 0) {
		FlightObject_AnimateCrewMeshRotations((uint16_t)player->objectIndex, 1);
	}

	if (viewState->externalCameraActive != 0 && viewState->cameraFocusObjIdx == player->objectIndex) {
		viewState->savedHudStateByte = viewState->hudStateLive;
		viewState->savedHudAimX = viewState->hudAimX;
		viewState->savedHudAimY = viewState->hudAimY;
	}

	Player_UpdateHudViewForCameraFocus(playerIdx);
}

// FUNCTION: XWA 0x509530
char Mission_ShouldApplyEndMissionPenalty(unsigned int playerIdx) {
	unsigned int missionRegionCount;
	ObjectRecord* objects;
	unsigned int regionObjIdx;
	unsigned int regionObjEnd;
	unsigned int hostileFighterCount;
	unsigned int friendlyFighterCount;
	unsigned int nearestHostileRange;
	unsigned int nearestFriendlyRange;
	int savedTargetX;
	int savedTargetY;
	int savedTargetZ;

	missionRegionCount = (uint32_t)g_missionRegionCount;
	regionObjEnd = g_regionObjectSlotEnd / missionRegionCount;
	regionObjIdx = regionObjEnd * g_players[playerIdx].regionIndex;
	regionObjEnd = regionObjIdx + g_craftObjectSlotsTotal / missionRegionCount;
	savedTargetX = g_players[playerIdx].viewState.savedTargetX;
	savedTargetY = g_players[playerIdx].viewState.savedTargetY;
	savedTargetZ = g_players[playerIdx].viewState.savedTargetZ;
	hostileFighterCount = 0;
	friendlyFighterCount = 0;
	nearestHostileRange = 0xffffffffu;
	nearestFriendlyRange = 0xffffffffu;

	if (regionObjIdx < regionObjEnd) {
		MobileObject* mobj;
		CraftData* craft;
		unsigned int team;
		unsigned int playerIff;

		objects = g_objectTable;
		do {
			if (objects[regionObjIdx].objectType != OBJ_None) {
				mobj = objects[regionObjIdx].mobj;
				craft = mobj->pCraft;
				if (craft->workingSubsystems != 0) {
					playerIff = (uint16_t)g_players[playerIdx].playerIff;
					team = mobj->team;
					if (playerIff != team && g_missionTeams[team].allies[playerIff] == 0) {
						switch (objects[regionObjIdx].genusId) {
							case GENUS_Fighter:
								++hostileFighterCount;
								break;

							case GENUS_Transport:
							case GENUS_Freighter:
							case GENUS_Starship:
							case GENUS_Platform:
								if (pai_IsObjectTargetable(regionObjIdx)) {
									unsigned int range;

									range = (unsigned int)collide_roughdistance3d(
										savedTargetX - g_objectTable[regionObjIdx].world_x,
										savedTargetY - g_objectTable[regionObjIdx].world_y,
										savedTargetZ - g_objectTable[regionObjIdx].world_z);
									g_targetRangeScore = (int)range;
									if (range < nearestHostileRange) {
										nearestHostileRange = range;
									}
								}
								objects = g_objectTable;
								break;

							default:
								break;
						}
					} else if (playerIff == team || g_missionTeams[team].allies[playerIff] == 1) {
						switch (objects[regionObjIdx].genusId) {
							case GENUS_Fighter:
								++friendlyFighterCount;
								break;

							case GENUS_Transport:
							case GENUS_Freighter:
							case GENUS_Starship:
							case GENUS_Platform:
								if (pai_IsObjectTargetable(regionObjIdx)) {
									unsigned int range;

									range = (unsigned int)collide_roughdistance3d(
										savedTargetX - g_objectTable[regionObjIdx].world_x,
										savedTargetY - g_objectTable[regionObjIdx].world_y,
										savedTargetZ - g_objectTable[regionObjIdx].world_z);
									g_targetRangeScore = (int)range;
									if (range < nearestFriendlyRange) {
										nearestFriendlyRange = range;
									}
								}
								objects = g_objectTable;
								break;

							default:
								break;
						}
					}
				}
			}

			++regionObjIdx;
		} while (regionObjIdx < regionObjEnd);
	}

	if (g_players[playerIdx].objectIndex == 0xffff ||
		objects[g_players[playerIdx].objectIndex].objectType == OBJ_None) {
		return nearestHostileRange < nearestFriendlyRange;
	}

	return hostileFighterCount > 1u && hostileFighterCount > friendlyFighterCount;
}

// FUNCTION: XWA 0x5097C0
int Pause_ProcessInput(void) {
	int key;

	key = g_currentInputFrame.key;
	if (key <= 0x2f) {
		if (key == 47) {
			goto toggle_film_overlay;
		}
		if (key == 42) {
			goto clear_film_aim_target;
		}
		goto process_film_overlay_input;
	}

	switch (key) {
		case 114:
			Music_SetState(MUSIC_STATE_NONE);
			Hud_MarkFilmOverlayElementsVisible();
			g_flightMissionEndPending = 1;
			g_filmPlaybackMode = 3;
			fsfx_PlaySound(67, 0xffffu, (unsigned int)g_localPlayer);
			break;

		case 102:
			if (g_pauseState < 3u) {
				fsfx_PlaySound(67, 0xffffu, (unsigned int)g_localPlayer);
				g_pauseState = 3;
			} else {
				fsfx_PlaySound(67, 0xffffu, (unsigned int)g_localPlayer);
				g_pauseState = 0;
			}
			break;

		case 113:
			g_flightMissionEndPending = 1;
			g_filmPlaybackMode = 4;
			fsfx_PlaySound(67, 0xffffu, (unsigned int)g_localPlayer);
			break;

		case 115:
			if (g_pauseState == 0) {
				g_pauseState = 1;
				fsfx_PlaySound(67, 0xffffu, (unsigned int)g_localPlayer);
			} else {
				g_pauseState = 2;
				fsfx_PlaySound(67, 0xffffu, (unsigned int)g_localPlayer);
			}
			break;

		case KEY_LEFT:
			if (g_pauseState == 1) {
				g_pauseState = 2;
				fsfx_PlaySound(67, 0xffffu, (unsigned int)g_localPlayer);
			}
			break;

		case 112:
			if (g_pauseState) {
				fsfx_PlaySound(67, 0xffffu, (unsigned int)g_localPlayer);
			}
			g_pauseState = 0;
			break;

		case 189:
			goto toggle_film_overlay;

		case 99:
			if (g_filmOverlayActive != 1) {
				return 1;
			}
			Hud_MarkFilmOverlayElementsVisible();
			if (g_missionHeader.body.missionType != XWA_MISSION_TYPE_DEATH_STAR &&
				g_missionHeader.body.missionType != XWA_MISSION_TYPE_SIMULATOR_2 &&
				g_missionHeader.body.missionType != 0) {
				if (g_filmOverlayViewState.cameraFocusObjIdx == 0xffff) {
					g_filmOverlayViewState.cameraFocusObjIdx = g_players[g_localPlayer].objectIndex;
					if (g_filmOverlayViewState.cameraFocusObjIdx != 0xffff) {
						g_filmOverlayViewState.cameraDistance =
							g_objectTypes[g_objectTable[g_filmOverlayViewState.cameraFocusObjIdx].objectType]
								.maxBoundsExtent +
							512;
					}
					g_filmOverlayViewState.hudAimX = (uint16_t)(int16_t)-2790;
					g_filmOverlayViewState.hudAimY = 0;
				} else {
					g_filmOverlayViewState.cameraFocusObjIdx = 0xffff;
					g_filmOverlayViewState.aimTargetIdx = 0xffff;
				}
			}
			break;

		case 116:
			if (g_filmOverlayActive != 1) {
				return 1;
			}
			if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_DEATH_STAR ||
				g_provingGroundsModeActive) {
				break;
			}
			Hud_MarkFilmOverlayElementsVisible();
			{
				int previousFocusObjIdx;
				int nextFocusObjIdx;

				previousFocusObjIdx = g_filmOverlayViewState.cameraFocusObjIdx;
				if (g_filmOverlayViewState.cameraFocusObjIdx != 0xffff) {
					nextFocusObjIdx = (uint16_t)FilmOverlay_FindNextSelectableObject(
						(ObjectIndex)g_filmOverlayViewState.cameraFocusObjIdx, 1, g_localPlayer, 0xffff);
				} else {
					nextFocusObjIdx = g_players[g_localPlayer].objectIndex;
				}
				g_filmOverlayViewState.cameraFocusObjIdx = nextFocusObjIdx;
				fsfx_PlaySound(67, 0xffffu, (unsigned int)g_localPlayer);
				if (g_filmOverlayViewState.cameraFocusObjIdx != 0xffff) {
					g_filmOverlayViewState.cameraDistance =
						g_objectTypes[g_objectTable[g_filmOverlayViewState.cameraFocusObjIdx].objectType]
							.maxBoundsExtent +
						512;
					g_filmOverlayViewState.hudAimX = (uint16_t)(int16_t)-2790;
					g_filmOverlayViewState.hudAimY = 0;
				}
				if (g_filmOverlayViewState.aimTargetIdx != 0xffff) {
					g_filmOverlayViewState.aimTargetIdx = previousFocusObjIdx;
				}
			}
			break;

		case 121:
			if (g_filmOverlayActive != 1) {
				return 1;
			}
			if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_DEATH_STAR ||
				g_provingGroundsModeActive) {
				break;
			}
			Hud_MarkFilmOverlayElementsVisible();
			{
				int previousFocusObjIdx;
				int nextFocusObjIdx;

				previousFocusObjIdx = g_filmOverlayViewState.cameraFocusObjIdx;
				if (g_filmOverlayViewState.cameraFocusObjIdx != 0xffff) {
					nextFocusObjIdx = (uint16_t)FilmOverlay_FindNextSelectableObject(
						(ObjectIndex)g_filmOverlayViewState.cameraFocusObjIdx, -1, g_localPlayer, 0xffff);
				} else {
					nextFocusObjIdx = g_players[g_localPlayer].objectIndex;
				}
				g_filmOverlayViewState.cameraFocusObjIdx = nextFocusObjIdx;
				fsfx_PlaySound(67, 0xffffu, (unsigned int)g_localPlayer);
				if (g_filmOverlayViewState.cameraFocusObjIdx != 0xffff) {
					g_filmOverlayViewState.cameraDistance =
						g_objectTypes[g_objectTable[g_filmOverlayViewState.cameraFocusObjIdx].objectType]
							.maxBoundsExtent +
						512;
					g_filmOverlayViewState.hudAimX = (uint16_t)(int16_t)-2790;
					g_filmOverlayViewState.hudAimY = 0;
				}
				if (g_filmOverlayViewState.aimTargetIdx != 0xffff) {
					g_filmOverlayViewState.aimTargetIdx = previousFocusObjIdx;
				}
			}
			break;

		case 103: {
			int objectIdx;

			if (g_filmOverlayActive != 1) {
				return 1;
			}
			Hud_MarkFilmOverlayElementsVisible();
			if (g_filmOverlayViewState.aimTargetIdx != 0xffff) {
				objectIdx = (uint16_t)FilmOverlay_FindNextSelectableObject(
					(ObjectIndex)g_filmOverlayViewState.aimTargetIdx, 1, g_localPlayer,
					g_filmOverlayViewState.cameraFocusObjIdx);
			} else {
				objectIdx = g_players[g_localPlayer].objectIndex;
				if (g_filmOverlayViewState.cameraFocusObjIdx == objectIdx) {
					objectIdx = (uint16_t)g_players[g_localPlayer].currentTargetObjectIdx;
					if ((uint16_t)objectIdx == 0xffffu) {
						objectIdx = (uint16_t)FilmOverlay_FindNextSelectableObject(
							(ObjectIndex)g_filmOverlayViewState.cameraFocusObjIdx, 1, g_localPlayer,
							g_filmOverlayViewState.cameraFocusObjIdx);
					}
				}
			}
			g_filmOverlayViewState.aimTargetIdx = objectIdx;
			fsfx_PlaySound(67, 0xffffu, (unsigned int)g_localPlayer);
			break;
		}

		case 104: {
			int objectIdx;

			if (g_filmOverlayActive != 1) {
				return 1;
			}
			Hud_MarkFilmOverlayElementsVisible();
			if (g_filmOverlayViewState.aimTargetIdx != 0xffff) {
				objectIdx = (uint16_t)FilmOverlay_FindNextSelectableObject(
					(ObjectIndex)g_filmOverlayViewState.aimTargetIdx, -1, g_localPlayer,
					g_filmOverlayViewState.cameraFocusObjIdx);
			} else {
				objectIdx = g_players[g_localPlayer].objectIndex;
				if (g_filmOverlayViewState.cameraFocusObjIdx == objectIdx) {
					objectIdx = (uint16_t)g_players[g_localPlayer].currentTargetObjectIdx;
					if ((uint16_t)objectIdx == 0xffffu) {
						objectIdx = (uint16_t)FilmOverlay_FindNextSelectableObject(
							(ObjectIndex)g_filmOverlayViewState.cameraFocusObjIdx, 1, g_localPlayer,
							g_filmOverlayViewState.cameraFocusObjIdx);
					}
				}
			}
			g_filmOverlayViewState.aimTargetIdx = objectIdx;
			fsfx_PlaySound(67, 0xffffu, (unsigned int)g_localPlayer);
			break;
		}

		case 190:
			goto clear_film_aim_target;

		case 300:
			if (g_filmPlaybackMode) {
				Hud_SetFilmOverlayMfdVisible((char)!g_filmOverlayMfdVisible);
			}
			break;

		default:
			break;
	}

	goto process_film_overlay_input;

toggle_film_overlay:
	if (!g_players[g_localPlayer].mapCameraState &&
		g_players[g_localPlayer].hyperspacePhase == PLAYER_HYPERSPACE_PHASE_NONE && !g_inHangarReady) {
		if (!g_filmOverlayActive) {
			uint8_t hudStateLive;
			int defaultHudAimX;

			defaultHudAimX = -2790;
			memcpy(&g_filmOverlayViewState, &g_players[g_localPlayer].viewState,
				   sizeof(g_filmOverlayViewState));
			hudStateLive = g_filmOverlayViewState.hudStateLive;
			g_filmOverlayViewState.hudAimX = (uint16_t)defaultHudAimX;
			g_filmOverlayViewState.savedHudAimX = (uint16_t)defaultHudAimX;
			g_filmOverlayViewState.hudStateLive = 18;
			g_filmOverlayViewState.hudStateMirror = 18;
			g_filmOverlayViewState.externalCameraActive = 1;
			g_filmOverlayViewState.playerInputBlocked = 0;
			g_filmOverlayViewState.aimTargetIdx = 0xffff;
			g_filmOverlayViewState.transitionTimer = 0;
			g_filmOverlayViewState.hudAimY = 0;
			g_filmOverlayViewState.savedHudStateByte = hudStateLive;
			g_filmOverlayViewState.savedHudAimY = 0;
			if (g_filmOverlayViewState.cameraFocusObjIdx != 0xffff) {
				g_filmOverlayViewState.cameraDistance =
					g_objectTypes[g_objectTable[g_filmOverlayViewState.cameraFocusObjIdx].objectType]
						.maxBoundsExtent +
					512;
			} else {
				g_filmOverlayViewState.cameraDistance = 1024;
			}
			g_filmOverlayActive = 1;
			Hud_SyncLocalSoftwareHudMasks(0);
			fsfx_PlaySound(67, 0xffffu, (unsigned int)g_localPlayer);
		} else {
			Hud_SetHudViewState(g_players[g_localPlayer].viewState.hudStateLive, g_localPlayer);
			g_filmOverlayActive = 0;
			Hud_SyncLocalSoftwareHudMasks(1);
			fsfx_PlaySound(67, 0xffffu, (unsigned int)g_localPlayer);
		}
	}

	goto process_film_overlay_input;

clear_film_aim_target:
	if (g_filmOverlayActive != 1) {
		return 1;
	}
	Hud_MarkFilmOverlayElementsVisible();
	fsfx_PlaySound(67, 0xffffu, (unsigned int)g_localPlayer);
	if (g_filmOverlayViewState.cameraFocusObjIdx != 0xffff) {
		g_filmOverlayViewState.cameraDistance =
			g_objectTypes[g_objectTable[g_filmOverlayViewState.cameraFocusObjIdx].objectType]
				.maxBoundsExtent +
			512;
		g_filmOverlayViewState.hudAimX = (uint16_t)(int16_t)-2790;
		g_filmOverlayViewState.hudAimY = 0;
	}
	g_filmOverlayViewState.aimTargetIdx = 0xffff;

process_film_overlay_input:
	if (g_filmOverlayActive == 1) {
		int hudAimXDelta;
		int hudAimYDelta;
		int16_t scaledPitch;
		int scaledRoll;
		int16_t scaledYaw;
		int16_t keyMods;
		int16_t distanceMode;
		int16_t distanceStep;

		scaledYaw = (int16_t)(120 * g_currentInputFrame.axisX);
		scaledPitch = (int16_t)(50 * g_currentInputFrame.axisY);
		scaledRoll = 120 * g_currentInputFrame.axisR;
		keyMods = (int8_t)g_currentInputFrame.keyMods;
		(void)scaledRoll;
		if ((int16_t)((uint16_t)scaledYaw >= 0x8000u ? -scaledYaw : scaledYaw) <= 64) {
			scaledYaw = 0;
		}
		if ((int16_t)((uint16_t)scaledPitch >= 0x8000u ? -scaledPitch : scaledPitch) <= 24) {
			scaledPitch = 0;
		}

		hudAimYDelta = MATH2_ABoverC32(scaledYaw, (uint16_t)g_elapsedTicks, 236);
		hudAimXDelta = MATH2_ABoverC32((int16_t)(2 * scaledPitch), (uint16_t)g_elapsedTicks, 236);
		if (g_filmOverlayViewState.cameraFocusObjIdx != 0xffff) {
			g_filmOverlayViewState.hudAimY += (uint16_t)hudAimYDelta;
			g_filmOverlayViewState.hudAimX += (uint16_t)hudAimXDelta;
		} else if ((int16_t)hudAimXDelta != 0 || (int16_t)hudAimYDelta != 0) {
			FlightView_RotateFilmOverlayFreeCameraByInput((int16_t)hudAimXDelta,
														  (int16_t)-(int16_t)hudAimYDelta, g_localPlayer);
		}

		distanceMode = keyMods & 0xf;
		if (distanceMode != 1 && distanceMode != 2) {
			g_filmOverlayViewState.cameraDistanceStep = 32;
			return 1;
		}

		distanceStep = (int16_t)(g_filmOverlayViewState.cameraDistanceStep + 32);
		g_filmOverlayViewState.cameraDistanceStep = (uint16_t)distanceStep;
		if (g_filmOverlayViewState.cameraFocusObjIdx == 0xffff) {
			int moveStep;

			if ((uint16_t)distanceStep > 0x2000u) {
				distanceStep = 0x2000;
				g_filmOverlayViewState.cameraDistanceStep = 0x2000;
			}
			if (distanceMode == 1) {
				moveStep = (int16_t)MATH2_ABoverC32(distanceStep, (uint16_t)g_elapsedTicks, 236);
				g_filmOverlayViewState.savedTargetX += Math_MulQ15(moveStep, g_camMatR2_X);
				moveStep = (int16_t)MATH2_ABoverC32(distanceStep, (uint16_t)g_elapsedTicks, 236);
				g_filmOverlayViewState.savedTargetY += Math_MulQ15(moveStep, g_camMatR2_Y);
				moveStep = (int16_t)MATH2_ABoverC32(distanceStep, (uint16_t)g_elapsedTicks, 236);
				g_filmOverlayViewState.savedTargetZ += Math_MulQ15(moveStep, g_camMatR2_Z);
			} else {
				moveStep = (int16_t)MATH2_ABoverC32(distanceStep, (uint16_t)g_elapsedTicks, 236);
				g_filmOverlayViewState.savedTargetX -= Math_MulQ15(moveStep, g_camMatR2_X);
				moveStep = (int16_t)MATH2_ABoverC32(distanceStep, (uint16_t)g_elapsedTicks, 236);
				g_filmOverlayViewState.savedTargetY -= Math_MulQ15(moveStep, g_camMatR2_Y);
				moveStep = (int16_t)MATH2_ABoverC32(distanceStep, (uint16_t)g_elapsedTicks, 236);
				g_filmOverlayViewState.savedTargetZ -= Math_MulQ15(moveStep, g_camMatR2_Z);
			}

			if (g_filmOverlayViewState.savedTargetX < -0x1000000) {
				g_filmOverlayViewState.savedTargetX = -0x1000000;
			}
			if (g_filmOverlayViewState.savedTargetX > 0x1000000) {
				g_filmOverlayViewState.savedTargetX = 0x1000000;
			}
			if (g_filmOverlayViewState.savedTargetY < -0x1000000) {
				g_filmOverlayViewState.savedTargetY = -0x1000000;
			}
			if (g_filmOverlayViewState.savedTargetY > 0x1000000) {
				g_filmOverlayViewState.savedTargetY = 0x1000000;
			}
			if (g_filmOverlayViewState.savedTargetZ < -0x1000000) {
				g_filmOverlayViewState.savedTargetZ = -0x1000000;
			}
			if (g_filmOverlayViewState.savedTargetZ > 0x1000000) {
				g_filmOverlayViewState.savedTargetZ = 0x1000000;
			}
			return 1;
		}

		if ((uint16_t)distanceStep > 0x400u) {
			distanceStep = 0x400;
			g_filmOverlayViewState.cameraDistanceStep = 0x400;
		}
		if (distanceMode == 1) {
			g_filmOverlayViewState.cameraDistance -=
				(int16_t)MATH2_ABoverC32(distanceStep, (uint16_t)g_elapsedTicks, 236);
			if (g_filmOverlayViewState.cameraDistance < 80) {
				g_filmOverlayViewState.cameraDistance = 80;
			}
		} else {
			g_filmOverlayViewState.cameraDistance +=
				(int16_t)MATH2_ABoverC32(distanceStep, (uint16_t)g_elapsedTicks, 236);
			if (g_filmOverlayViewState.cameraDistance > 0x2000) {
				g_filmOverlayViewState.cameraDistance = 0x2000;
			}
		}
	}

	return 1;
}

// FUNCTION: XWA 0x50A2B0
uint16_t FilmOverlay_FindNextSelectableObject(uint16_t currentObjIdx, int16_t step, int unusedPlayerIdx,
											  int excludedObjIdx) {
	uint16_t remaining;

	(void)unusedPlayerIdx;

	if (g_provingGroundsModeActive) {
		return currentObjIdx;
	}

	remaining = (uint16_t)(g_regionStaticObjectSlotEnd - g_activeRegionObjectSlotStart);
	while (remaining-- != 0) {
		ObjectRecord* obj;

		currentObjIdx += step;
		if (currentObjIdx >= 0x8000u || currentObjIdx < g_activeRegionObjectSlotStart) {
			currentObjIdx = (uint16_t)(g_regionStaticObjectSlotEnd - 1);
		} else if (currentObjIdx >= g_regionStaticObjectSlotEnd) {
			currentObjIdx = (uint16_t)g_activeRegionObjectSlotStart;
		}
		if (currentObjIdx == excludedObjIdx) {
			continue;
		}

		obj = &g_objectTable[currentObjIdx];
		if (obj->objectType == OBJ_None ||
			(g_objectTypes[obj->objectType].flags & OBJECT_TYPE_FLAG_FILM_OVERLAY_SELECTABLE) == 0) {
			continue;
		}
		if (obj->mobj == NULL) {
			return currentObjIdx;
		}
		if (obj->genusId == GENUS_Explosion) {
			continue;
		}
		if (Object_HasActiveDecoyBeam(currentObjIdx) ||
			g_missionFlightGroups[obj->flightGroupIdx].fg.status1 == 27) {
			continue;
		}

		if (obj->mobj->state != 0) {
			return currentObjIdx;
		}
		g_curCraft = obj->mobj->pCraft;
		if (g_curCraft->craftState != CRAFT_STATE_DYING && g_curCraft->craftState != CRAFT_STATE_DESTROYED &&
			g_curCraft->craftState != CRAFT_STATE_IN_HYPERSPACE) {
			return currentObjIdx;
		}
	}

	return currentObjIdx;
}

// FUNCTION: XWA 0x50A420
int FlightFilm_SaveTempRecordingWithPrompt(void) {
	char filmPath[256];
	char* filmName;

	filmName = FlightFilm_RunNamePrompt();
	if (filmName == NULL) {
		return 0;
	}
	if (filmName[0] == '\0') {
		return 0;
	}

	sprintf(filmPath, "film\\%s.flm", filmName);
	File_Remove(AERON_VFS_ROOT_USER, filmPath);
	File_Rename(AERON_VFS_ROOT_USER, "film\\tempfilm.tmp", filmPath);
	return 1;
}
