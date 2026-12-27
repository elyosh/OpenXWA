#include "xwa/flight/flight.h"
#include "xwa/flight/fediskio.h"
#include "xwa/flight/hangar.h"

#include "aeron/byte_order.h"
#include "aeron/compat/mmsystem.h"
#include "aeron/log.h"
#include "xwa/assets/flight_model.h"
#include "xwa/assets/model_bounds.h"
#include "xwa/assets/model_def.h"
#include "xwa/assets/model_mesh.h"
#include "xwa/assets/model_texture.h"
#include "xwa/assets/object_type_info.h"
#include "xwa/assets/opt_model.h"
#include "xwa/assets/string_table.h"
#include "xwa/audio/fsfx.h"
#include "xwa/audio/music.h"
#include "xwa/audio/sound.h"
#include "xwa/config/game_config.h"
#include "xwa/console/console.h"
#include "xwa/flight/ai/pai.h"
#include "xwa/flight/ai/pai_plan.h"
#include "xwa/flight/ai/paifight.h"
#include "xwa/flight/ai/paiorder.h"
#include "xwa/flight/death_star.h"
#include "xwa/flight/film.h"
#include "xwa/flight/flight_light.h"
#include "xwa/flight/hud/hud.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/object/collision.h"
#include "xwa/flight/object/collision_opt.h"
#include "xwa/flight/object/damage.h"
#include "xwa/flight/object/laser.h"
#include "xwa/flight/player/player.h"
#include "xwa/flight/starfield.h"
#include "xwa/flight/user.h"
#include "xwa/flight/yard.h"
#include "xwa/frontend/frontend_input.h"
#include "xwa/frontend/frontend_mission.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/input/dinput.h"
#include "xwa/input/forcefeedback.h"
#include "xwa/math/scalar.h"
#include "xwa/math/trig2.h"
#include "xwa/net/flight_net.h"
#include "xwa/net/net_session.h"
#include "xwa/render/effects.h"
#include "xwa/render/renderer.h"
#include "xwa/render/renderer_internal.h"
#include "xwa/util/debug.h"
#include "xwa/util/memory.h"
#include "xwa/util/random.h"
#include "xwa/util/time.h"
#include "xwa_runtime/compat/win32_api.h"
#include "xwa_runtime/models/craft_hyperspace.h"
#include "xwa_runtime/runtime/wide_arithmetic.h"
#include "xwa_runtime/runtime/world_state.h"
#ifdef XWA_MODERN
#include "xwa_runtime/input/flight_controls.h"
#include "xwa_runtime/models/articulation.h"
#include "xwa_runtime/models/craft_sounds.h"
#include "xwa_runtime/models/effect_records.h"
#include "xwa_runtime/models/mission_settings.h"
#include "xwa_runtime/models/stats_profiles.h"
#include "xwa_runtime/models/weapon_stats.h"
#include "xwa_runtime/net/coop_missions.h"
#include "xwa_runtime/runtime/craft_slots.h"
#include "xwa_runtime/runtime/death_star_state.h"
#include "xwa_runtime/runtime/film_benchmark.h"
#include "xwa_runtime/runtime/film_state.h"
#include "xwa_runtime/runtime/flight_dialogs.h"
#include "xwa_runtime/runtime/flight_task.h"
#include "xwa_runtime/runtime/original_film.h"
#include "xwa_runtime/timing/ai_turns.h"
#include "xwa_runtime/timing/hangar_motion.h"
#include "xwa_runtime/timing/high_rate_motion.h"
#include "xwa_runtime/timing/modern_flight_timing.h"
#endif

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

// GLOBAL: XWA 0x7827F4
int g_asyncFlag;
// GLOBAL: XWA 0x773334
int g_flightConfFlicker;
// GLOBAL: XWA 0x7B1CFC
char g_FlightConfRivaTxt;
// GLOBAL: XWA 0x773320
int g_flightConfTrainCourse;
// GLOBAL: XWA 0x7F5260
char g_flightConfNoPilot;
// GLOBAL: XWA 0x5FFDAC
int g_flightConfDirectInput = 1;
// GLOBAL: XWA 0x91AD30
char g_flightInputNonBlockingMsgPump;
// GLOBAL: XWA 0x91AD48
signed char g_lastKeyCode;
// GLOBAL: XWA 0x91AE60
int g_keyReady;
// GLOBAL: XWA 0x80B615
unsigned char g_flightConfSfxEnabled = 1;
// GLOBAL: XWA 0x80DC64
int g_flightConfMusicEnabled = 1;
// GLOBAL: XWA 0x7D4B68
unsigned char g_flightConfVoiceEnabled = 1;
// GLOBAL: XWA 0x7827E4
int g_flightSimSideEffectsSuppressed;
// GLOBAL: XWA 0x80B616
int16_t g_localBeamTargetObjIdx;
// GLOBAL: XWA 0x7827E8
int g_flightSfxSideEffectGate;
// GLOBAL: XWA 0x782830
int g_flightConfTickCounter;
// GLOBAL: XWA 0x782878
int inProgressLaunch;
// GLOBAL: XWA 0x917E4C
int g_flightConfNewNet;
// GLOBAL: XWA 0x773338
int g_flightConfNoLauncher;
// GLOBAL: XWA 0x5FFDA4
int g_flightFullscreen = 1;
// GLOBAL: XWA 0x5FFDA8
int g_flightPageFlip = 1;
// GLOBAL: XWA 0x91AD40
int g_flightStartedWithDashArg;
// GLOBAL: XWA 0x773328
int g_unusedFlightCmdLinePlusSwitchFlag;
// GLOBAL: XWA 0x7732E8
char* g_argProgramName;
// GLOBAL: XWA 0x7732EC
char* g_argSentinel;
// GLOBAL: XWA 0x7732F0
char* g_argMissionPath;
// GLOBAL: XWA 0x7732F4
char* sessionName;
// GLOBAL: XWA 0x7732F8
char* g_argPilotName;
// GLOBAL: XWA 0x7732FC
char* g_argLocalIdStr;
// GLOBAL: XWA 0x773300
char* g_argMpGameName;
// GLOBAL: XWA 0x773304
char* g_argUnusedZeroStr;
// GLOBAL: XWA 0x773308
char* g_argNumPlayersStr;
// GLOBAL: XWA 0x6002C8
int g_flightBrightnessScaleQ8;
// GLOBAL: XWA 0x7D4B84
int g_flightSideEffectsEnabled;
// GLOBAL: XWA 0x771264
int g_fighterWarningLastScanTime;
// GLOBAL: XWA 0x771268
int g_fighterWarningTailCooldownUntil;
// GLOBAL: XWA 0x77126C
int g_fighterWarningForwardCooldownUntil;
// GLOBAL: XWA 0x771270
int g_fighterWarningUnusedState;
// GLOBAL: XWA 0x771274
int g_fighterWarningPrevNearbyHostileCount;
// GLOBAL: XWA 0x771278
int g_fighterWarningPrevForwardThreatCount;
// GLOBAL: XWA 0x77127C
int g_fighterWarningPrevTailAttackerCount;
// GLOBAL: XWA 0x910DF4
uint8_t g_backdropsEnabled;
// GLOBAL: XWA 0x7CA1E8
uint8_t g_debrisEnabled;
// GLOBAL: XWA 0x6002C4
uint16_t g_starDensity;
// GLOBAL: XWA 0x7827D4
int g_flightResolutionMode;
// GLOBAL: XWA 0x5FFDB4
int g_renderTargetWidth;
// GLOBAL: XWA 0x5FFDB8
int g_unusedFlightDisplayBytesPerPixelMirror;
// GLOBAL: XWA 0x5FFDBC
int g_unusedFlightDisplayHardware3DMirror;
// GLOBAL: XWA 0x5AA0AC
int g_flight16bppBytesPerPixel = 2;
// GLOBAL: XWA 0x91AD4C
int g_flightSoundInitStartTimeMs;
// GLOBAL: XWA 0x6002E8
char g_currentMissionFile[128];
// GLOBAL: XWA 0x6003B8
uint16_t g_messageLogWriteIndex = 0xffff;
// GLOBAL: XWA 0x8BF388
XwaFile* g_filmFile;
// GLOBAL: XWA 0x7B329C
int16_t g_filmVersion;
// GLOBAL: XWA 0x7D4C4D
uint8_t g_filmRecording;
// GLOBAL: XWA 0x7FFD6C
int g_cockpitObjectTypeForFilmHeader;
// GLOBAL: XWA 0x8C1608
uint8_t g_filmHeaderDifficulty;
// GLOBAL: XWA 0x917E44
uint8_t g_filmHeaderCollisionsEnabled;
// GLOBAL: XWA 0x80540A
uint8_t g_flightDifficulty;
// GLOBAL: XWA 0x80540B
uint8_t g_flightCollisionsEnabled;
// GLOBAL: XWA 0x7827DC
int g_sw3dSkipOddScanlines;
// GLOBAL: XWA 0x8C28E0
uint8_t g_flightReturnToFrontendRequested;
// GLOBAL: XWA 0x9C6E2C
int g_flightReturnToMissionSetupRequested;
// GLOBAL: XWA 0x8053E5
uint8_t g_provingGroundsModeActive;
// GLOBAL: XWA 0x80B604
int g_flightExitRequest;
// GLOBAL: XWA 0x80540C
uint8_t g_flightCraftJumpingEnabled;
// GLOBAL: XWA 0x80B60C
uint8_t g_pauseState;
// GLOBAL: XWA 0x910DEC
int g_flightPlayerCount;
// GLOBAL: XWA 0x8D4240
int g_activeFlightPlayerCount;
// GLOBAL: XWA 0x9C6954
int g_launchTriggered;
// GLOBAL: XWA 0x8D9740
int g_lastLocalReplayInputTimestamp;
// GLOBAL: XWA 0x8D93EC
int g_filmStepInputTimestamp;
// GLOBAL: XWA 0x6002D0
int dtMs;
// GLOBAL: XWA 0xABC96C
int g_currentCdDisk;
// GLOBAL: XWA 0x782810
int g_fpsSampleRingIndex;
// GLOBAL: XWA 0x7CAB5C
int g_pingIndicator;
// GLOBAL: XWA 0x8BF360
int g_lagIndicator;
// GLOBAL: XWA 0x8D9620
uint8_t g_unusedFlightStepResetFlag;
// GLOBAL: XWA 0x910DE0
int g_filmPlaybackTimestampOverrideApplied;
// GLOBAL: XWA 0x7CA174
uint8_t g_flightStepRanThisFrame;
// GLOBAL: XWA 0x808114
int g_filmPlaybackStepCatchupTicks;
// GLOBAL: XWA 0x8053E7
uint8_t g_yardChallengeMode;
// GLOBAL: XWA 0x5BA87C
int g_unusedFlightResumeResetSlot0;
// GLOBAL: XWA 0x5BA880
int g_unusedFlightResumeResetSlot1;
// GLOBAL: XWA 0x771218
uint8_t* g_worldMessageBuffer;
// GLOBAL: XWA 0x771280
int g_flightNetDirtyAllObjectTransformsAfterRestore;
// GLOBAL: XWA 0x771288
int g_worldMessageBufferCapacity;
// GLOBAL: XWA 0x60E760
uint16_t g_flightObjectAnimFrameScratch;
// GLOBAL: XWA 0x771290
int g_worldMessageBufferedCount;
// GLOBAL: XWA 0x77128C
int g_worldMessageBufferBytesFree;
// GLOBAL: XWA 0x771294
MemoryHandle g_worldMessageBufferHandle;
// GLOBAL: XWA 0x76E5E0
int g_flightNetWorldStateChunkAcked[16];
// GLOBAL: XWA 0x80AD00
int g_flightNetWorldChecksumPeerStatus[8];
// GLOBAL: XWA 0x7827EC
int g_flightNetBufferWorldMessagesUntilChecksum;
// GLOBAL: XWA 0x7827F0
uint32_t g_flightNetWorldChecksumEpoch;
// GLOBAL: XWA 0x8C1620
// FlightGlobalCountdownTimers: 12 uint16 timers (24 bytes), serialized whole in the
// world-state snapshot (Flight_SaveWorldState copies sizeof(FlightGlobalCountdownTimers)).
uint16_t g_flightGlobalCountdownTimers[12];
// GLOBAL: XWA 0x5AE038
// Last hyperspace FX phase that played one-shot sound/light/FF side effects, so
// each phase's intro effects fire only once across the per-player update sweep.
int g_hyperspaceFxPhaseLatch;
// GLOBAL: XWA 0x7CA184
uint32_t g_unusedWorldStateSerializedDword;
// GLOBAL: XWA 0x80B61C
uint16_t g_simStepScale;
// GLOBAL: XWA 0x600368
uint8_t g_flightRegionSessionGateMode;
// GLOBAL: XWA 0x91093C
uint8_t g_dormantFlightRegionSessionEarlyReturnFlag;
// GLOBAL: XWA 0x7D4B64
uint16_t g_unusedFlightSimStepScaleWordMirror;
// GLOBAL: XWA 0x6343E8
uint16_t g_curCraftModelIndex = 0;
// GLOBAL: XWA 0x76E5A8
int g_flightNetClockProbeTimestamp;
// GLOBAL: XWA 0x76E5B0
int g_flightNetPeerSilenceTicks[8];
// GLOBAL: XWA 0x76E5D4
int g_flightNetRecoveryUiBlinkTime;
// GLOBAL: XWA 0x76E5D8
int g_flightNetWorldStateAckReceivedFlag;
// GLOBAL: XWA 0x8C1604
int g_singleObjectUpdateOverrideIdx = -1;
// GLOBAL: XWA 0x7CAB50
FlightForceFeedbackSpeedSnapshot g_unusedForceFeedbackPrevSpeedSnapshot;
// GLOBAL: XWA 0x7CAB40
FlightForceFeedbackSpeedSnapshot g_forceFeedbackLocalSpeedSnapshot;
// GLOBAL: XWA 0x91094E
uint8_t g_unusedFlightAction140ToggleFlag;
// GLOBAL: XWA 0x771220
uint32_t g_worldChecksum[16];
// GLOBAL: XWA 0x770ED8
uint32_t peerChecksum[16];
// GLOBAL: XWA 0x76E620
int g_flightNetLocalResyncChecksums[128];
// GLOBAL: XWA 0x76EC60
int g_flightNetRemoteResyncChecksums[126];
// GLOBAL: XWA 0x76EE60
FlightNetWorldStateChunkPacket g_flightNetWorldStateChunkPackets[16];
// GLOBAL: XWA 0x76EA24
int g_flightNetRecoverySavedInputTimestamp;
// GLOBAL: XWA 0x76EA28
int g_flightNetWorldChecksumResetAccumMs;
// GLOBAL: XWA 0x76EA30
int g_flightNetRecoveryUiActive;
// GLOBAL: XWA 0x76EC38
int g_flightNetLastInputDeltaCodeByPlayer[8];
// GLOBAL: XWA 0x770E64
int g_flightNetRemoteResyncChecksumsReceivedFlag;
// GLOBAL: XWA 0x770E68
int g_flightNetSentWorldMessageCount;
// GLOBAL: XWA 0x770E6C
int g_flightNetReceivedWorldMessageCount;
// GLOBAL: XWA 0x770E78
FILE* g_flightNetServerLogFile;
// GLOBAL: XWA 0x770E80
int g_flightNetPendingAckCount;
// GLOBAL: XWA 0x770E84
int g_flightNetNextClientInputSendTimestamp;
// GLOBAL: XWA 0x770E88
int g_flightNetLastSentWorldMessageTimestamp;
// GLOBAL: XWA 0x770E8C
int g_unusedFlightNetMissionStartAckInitFlag;
// GLOBAL: XWA 0x910948
int g_serverTickTime;
// GLOBAL: XWA 0x7827E0
int g_flightNetClockAdjustAccumTicks;
// GLOBAL: XWA 0x7827F8
int g_flightNetHostAbortReceived;
// GLOBAL: XWA 0x7D4B88
int g_flightNetHostTimeoutElapsedMs;
// GLOBAL: XWA 0x8C28DC
int g_flightNetClockLeadAllowanceMs;
// GLOBAL: XWA 0x7D4B6A
uint16_t g_actionKey;
// GLOBAL: XWA 0x8053C0
uint16_t g_currentActionKey;
// GLOBAL: XWA 0x7CA3A4
int g_flightHudUpdateElapsedTicks;
// GLOBAL: XWA 0x8B94DC
uint16_t g_unusedFlightViewRenderHudWord;
// GLOBAL: XWA 0x7FBB68
uint16_t g_flightInitialTextureCacheFlushPending;
// GLOBAL: XWA 0x770ECC
uint8_t g_unusedLocalPlayerHitGlowMarksPending;
// GLOBAL: XWA 0x7D4B8C
int g_inputTimestamp;
// GLOBAL: XWA 0x91AB84
uint16_t g_joystickEnabled;

// GLOBAL: XWA 0x5AE1F0
const uint8_t g_subsystemMessageArgById[10] = {
	MSG_ENGINE,   MSG_FLIGHTCONTROL, MSG_LASER,          MSG_SHIELDS,        MSG_TARGCOMPUTER,
	MSG_LAUNCHER, MSG_BEAM,          MSG_COMMUNICATIONS, MSG_COUNTERMEASURE, MSG_HYPERDRIVE,
};

// GLOBAL: XWA 0x5B12A8
const uint16_t g_warheadTypeIds[11] = {
	0u,
	OBJ_WarheadSpaceBomb,
	OBJ_WarheadRocket,
	OBJ_WarheadMissile,
	OBJ_WarheadTorpedo,
	OBJ_WarheadAdvancedMissile,
	OBJ_WarheadAdvancedTorpedo,
	OBJ_WarheadMagPulse,
	OBJ_WarheadIonPulse,
	OBJ_WarheadMissile,
	OBJ_WarheadMissile,
};

// GLOBAL: XWA 0x5B12C0
// Q16 ammo-fraction scalers indexed by warhead type (FG.warhead), applied to a
// launcher's per-slot value via MATH2_fraction.
const uint16_t g_warheadAmmoCounts[12] = {
	0, 0x4000, 0x8000, 0xFFFF, 0xC000, 0xFFFF, 0xC000, 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFF, 0,
};

// GLOBAL: XWA 0x5B12F8
// Per-platform (OBJ_Platform1..5) component ids disabled when a beam weapon is mounted;
// 0xFF terminates / marks an empty slot. Beam type 1 disables the first 6, others all 12.
const uint8_t g_platformBeamDisabledComponentIds[60] = {
	22,   23,   21,   20,   19,   5,    15, 16, 17,   18,   24,   6,    3,    5,    27,
	9,    10,   0xFF, 1,    4,    26,   7,  8,  0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
	0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 5,  13, 15,   19,   20,   24,   11,   14,   6,
	17,   18,   23,   25,   26,   27,   28, 29, 0xFF, 21,   22,   23,   24,   30,   0xFF,
};

// GLOBAL: XWA 0x5AE1D8
const uint16_t g_subsystemIdToFlag[10] = {
	0x0040u, 0x0020u, 0x0010u, 0x0001u, 0x0004u, 0x0008u, 0x0100u, 0x0200u, 0x0002u, 0x0080u,
};

#ifndef XWA_MODERN
/* The modern build reads the throttle lever through XwaFlightControls. */
// GLOBAL: XWA 0x5B3378
const uint8_t g_throttleKeyTable[17] = {
	0x5cu, 0xdbu, 0xdcu, 0xddu, 0xdeu, 0x5bu, 0xdfu, 0xe0u, 0xe1u,
	0xe2u, 0xe3u, 0x5du, 0xe4u, 0xe5u, 0xe6u, 0xe7u, 0x08u,
};
#endif

// GLOBAL: XWA 0x91AB86
uint16_t g_keyMods;
// GLOBAL: XWA 0x8BF390
uint16_t g_flightKeyMods;
// GLOBAL: XWA 0x63CF6C
int g_controlMask;
// GLOBAL: XWA 0x63CF74
int g_injectedKeyCount;
// GLOBAL: XWA 0x9E9000
uint16_t g_injectedKeyStack[64];
// GLOBAL: XWA 0x80540F
uint8_t g_flightLocatePlayersEnabled;
// GLOBAL: XWA 0x910E20
uint16_t g_joystickDetectResultWord;
// GLOBAL: XWA 0x63CF70
int g_throttleSmoothed;
// GLOBAL: XWA 0x8D93D4
int16_t g_ctrlAxisX;
// GLOBAL: XWA 0x8D93DC
int16_t g_ctrlAxisY;
// GLOBAL: XWA 0x8D6BAE
int16_t g_ctrlAxisR;
// GLOBAL: XWA 0x8C1CC0
int16_t g_scaledInputPitch;
// GLOBAL: XWA 0x8C1CC2
int16_t g_scaledInputYaw;
// GLOBAL: XWA 0x8C1CC4
int16_t g_scaledInputRoll;
// GLOBAL: XWA 0x8C1640
// 16-bit per-frame tick delta. The binary only ever accesses it as a word; the
// adjacent 2 bytes at 0x8C1642 are unreferenced padding.
uint16_t g_elapsedTicks;
// GLOBAL: XWA 0x6002D4
int g_remotePlayerRenderSmoothingEnabled;
// GLOBAL: XWA 0x770F18
RemotePlayerRenderSample g_remotePlayerRenderSamples[8];
// GLOBAL: XWA 0x771098
RemotePlayerRenderSample g_remotePlayerSavedRenderPoses[8];
// GLOBAL: XWA 0x7CA360
FlightInputFrameRecord g_replayInputs[8];
// GLOBAL: XWA 0x7D4BE0
int g_inputFrameCount[XWA_INPUT_HISTORY_PLAYER_COUNT];
// GLOBAL: XWA 0x8C2900
InputFrame g_inputHistory[XWA_INPUT_HISTORY_PLAYER_COUNT][XWA_INPUT_HISTORY_FRAME_COUNT];
// GLOBAL: XWA 0x91ACB0
FlightInputFrameRecord g_currentInputFrame;
// GLOBAL: XWA 0x77121C
MemoryHandle g_worldStateDupHandle;
// GLOBAL: XWA 0x771260
MemoryHandle g_worldStateHandle;
// GLOBAL: XWA 0x91094C
MemoryHandle g_mapRoomIconsHandle;
// GLOBAL: XWA 0x910940
int g_unusedFlightResourceInitZero;
// GLOBAL: XWA 0x8C1CF0
uint8_t* g_mapRoomIconsBuffer;
// GLOBAL: XWA 0x8BF394
const char* g_mapRoomIconsResourcePath;
// GLOBAL: XWA 0x7D4F90
int g_unusedMapRoomIconCount;
// GLOBAL: XWA 0x91AE70
uint8_t* g_worldStateBuffer;
// GLOBAL: XWA 0x91AE6C
uint8_t* g_worldStateDupBuffer;
// GLOBAL: XWA 0x91AE74
int worldStateSize;
// GLOBAL: XWA 0x91AE78
int g_worldStateSize;

// GLOBAL: XWA 0x770E60
int g_lastFrameTime;
// GLOBAL: XWA 0x76EA20
int g_lastKeyframeTime;
// GLOBAL: XWA 0x770E70
int g_inputLogEnabled;
// GLOBAL: XWA 0x770E74
FILE* g_inputLogFile;

// FUNCTION: XWA 0x4F4480
int Flight_UpdateFighterWarnings(char resetState) {
	int result;
	int playerObjIdx;

	if (resetState) {
		g_fighterWarningLastScanTime = 0;
		g_fighterWarningTailCooldownUntil = 0;
		g_fighterWarningForwardCooldownUntil = 0;
		g_fighterWarningUnusedState = 0;
		g_fighterWarningPrevNearbyHostileCount = 0;
		g_fighterWarningPrevForwardThreatCount = 0;
		g_fighterWarningPrevTailAttackerCount = 0;
		return 0;
	}

#ifdef XWA_MODERN
	/* Voices are silent in predicted steps, so a warning found there would never be heard. */
	if (g_flightSimSideEffectsSuppressed) {
		return 0;
	}
#endif
	result = g_flightSideEffectsEnabled;
	if (!g_flightSideEffectsEnabled) {
		return result;
	}

	result = g_fighterWarningLastScanTime;
	if (g_fighterWarningLastScanTime <= g_gameTime && g_gameTime - g_fighterWarningLastScanTime < 118) {
		return result;
	}

	playerObjIdx = g_players[g_localPlayer].objectIndex;
	if (playerObjIdx == 0xffff) {
		return result;
	}

	if (g_fighterWarningLastScanTime < 236 && g_gameTime > 236) {
		uint32_t scanObjIdx;

		for (scanObjIdx = g_activeRegionObjectSlotStart; scanObjIdx < g_activeRegionCraftObjectSlotEnd;
			 ++scanObjIdx) {
			if ((g_objectTable[scanObjIdx].genusId == GENUS_Fighter ||
				 g_objectTable[scanObjIdx].genusId == GENUS_Transport ||
				 g_objectTable[scanObjIdx].genusId == GENUS_Freighter ||
				 g_objectTable[scanObjIdx].genusId == GENUS_Container ||
				 g_objectTable[scanObjIdx].genusId == GENUS_Starship ||
				 g_objectTable[scanObjIdx].genusId == GENUS_Platform) &&
				Object_IsHostileToTeam(scanObjIdx, (uint16_t)g_players[g_localPlayer].playerIff)) {
				fsfx_speakorderack(g_localPlayer, -1, 30, -1, 0xffffu, 0x8000u);
				break;
			}
		}
	}

	g_fighterWarningLastScanTime = g_gameTime;
	{
		int pendingWarningKind;
		uint32_t candidateObjIdx;
		int nearbyHostileCount;
		int tailAttackerCount;
		int forwardThreatCount;

		pendingWarningKind = -1;
		nearbyHostileCount = 0;
		forwardThreatCount = 0;
		tailAttackerCount = 0;
		candidateObjIdx = g_activeRegionObjectSlotStart;
		if (candidateObjIdx < g_activeRegionCraftObjectSlotEnd) {
			do {
				if (g_objectTable[candidateObjIdx].playerOwnerIdx != g_localPlayer &&
					g_objectTable[candidateObjIdx].objectType != OBJ_None &&
					g_objectTable[candidateObjIdx].mobj->state == 0) {
					if (g_missionFlightGroups[g_objectTable[candidateObjIdx].flightGroupIdx].fg.globalUnit ==
						g_missionFlightGroups[g_objectTable[playerObjIdx].flightGroupIdx].fg.globalUnit) {
						uint32_t turretScanObjIdx;

						for (turretScanObjIdx = g_activeRegionObjectSlotStart;
							 turretScanObjIdx < g_activeRegionCraftObjectSlotEnd; ++turretScanObjIdx) {
							ObjectRecord* turretObj;

							turretObj = &g_objectTable[turretScanObjIdx];
							if (turretObj->objectType != OBJ_None && turretObj->mobj->state == 0 &&
								turretObj->genusId == GENUS_Starship) {
								CraftData* turretCraft;

								turretCraft = turretObj->mobj->pCraft;
								if (turretCraft->workingSubsystems != 0 &&
									turretCraft->craftState == CRAFT_STATE_NORMAL &&
									g_missionFlightGroups[turretObj->flightGroupIdx].fg.status1 != 5) {
									int laserSlotIdx;
									WarheadInventoryEntry* weapon;

									weapon = turretCraft->warheadData;
									for (laserSlotIdx = 0; laserSlotIdx < turretCraft->laserSlotCount;
										 ++laserSlotIdx, ++weapon) {
										if (weapon->weaponType >= 4u &&
											(uint16_t)weapon->turretTargetObjIdx == candidateObjIdx &&
											turretCraft->componentHp[g_modelDefs[turretCraft->modelDefIndex]
																		 .weaponHardpoints[laserSlotIdx]
																		 .meshIdx] != 0) {
											fsfx_speakorderack(g_localPlayer, (int)candidateObjIdx, 4, -1,
															   0xffffu, 0xccccu);
										}
									}
								}
							}
						}
					} else if (g_objectTable[candidateObjIdx].genusId == GENUS_Fighter &&
							   Object_IsHostileToTeam(candidateObjIdx,
													  (uint16_t)g_players[g_localPlayer].playerIff)) {
						if (g_objectTable[candidateObjIdx].mobj != NULL &&
							g_objectTable[candidateObjIdx].mobj->pCraft != NULL &&
							g_objectTable[candidateObjIdx].mobj->pCraft->workingSubsystems != 0 &&
							g_objectTable[candidateObjIdx].mobj->pCraft->craftState == CRAFT_STATE_NORMAL) {
							int dx;
							int dy;
							int dz;
							unsigned int distance;

							dx = g_objectTable[candidateObjIdx].world_x - g_objectTable[playerObjIdx].world_x;
							dy = g_objectTable[candidateObjIdx].world_y - g_objectTable[playerObjIdx].world_y;
							dz = g_objectTable[candidateObjIdx].world_z - g_objectTable[playerObjIdx].world_z;
							distance = (unsigned int)collide_roughdistance3d(dx, dy, dz);
							if (distance < 0x18000u) {
								++nearbyHostileCount;
								if (distance > 0x200u && g_objectTable[playerObjIdx].mobj != NULL) {
									int dx256;
									int dy256;
									int dz256;
									int dotPlayerForward;
									int threshold;

									dx256 = dx >> 8;
									dy256 = dy >> 8;
									dz256 = dz >> 8;
									trig2_ctop(dx256, dy256, dz256);
									dotPlayerForward = dx256 * g_objectTable[playerObjIdx].mobj->cachedFwdX +
													   dy256 * g_objectTable[playerObjIdx].mobj->cachedFwdY +
													   dz256 * g_objectTable[playerObjIdx].mobj->cachedFwdZ;
									threshold = 27852 * trig2_polardistance;
									if (dotPlayerForward > threshold) {
										++forwardThreatCount;
										if (g_fighterWarningForwardCooldownUntil < g_gameTime &&
											pendingWarningKind != 1) {
											pendingWarningKind = 2;
											g_fighterWarningForwardCooldownUntil = g_gameTime + 14160;
										}
									} else if (dotPlayerForward < -threshold && distance < 0x10000u) {
										MobileObject* candidateMobj;
										CraftData* candidateCraft;
										int dotCandidateForward;

										candidateMobj = g_objectTable[candidateObjIdx].mobj;
										if (candidateMobj != NULL) {
											candidateCraft = candidateMobj->pCraft;
											if (candidateCraft != NULL &&
												candidateCraft->aiController.targetObjIdx ==
													(uint16_t)g_players[g_localPlayer].objectIndex) {
												dotCandidateForward = dx256 * candidateMobj->cachedFwdX +
																	  dy256 * candidateMobj->cachedFwdY +
																	  dz256 * candidateMobj->cachedFwdZ;
												if (-dotCandidateForward > threshold) {
													++tailAttackerCount;
													if (g_fighterWarningTailCooldownUntil < g_gameTime) {
														pendingWarningKind = 1;
														g_fighterWarningTailCooldownUntil = g_gameTime + 7080;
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
				++candidateObjIdx;
			} while (candidateObjIdx < g_activeRegionCraftObjectSlotEnd);
		}

		result = nearbyHostileCount;
		if ((result <= 0 || g_fighterWarningPrevNearbyHostileCount != 0) &&
			(pendingWarningKind != 1 || g_fighterWarningPrevTailAttackerCount >= tailAttackerCount)) {
			pendingWarningKind = -1;
		}

		g_fighterWarningPrevTailAttackerCount = tailAttackerCount;
		g_fighterWarningPrevNearbyHostileCount = result;
		g_fighterWarningPrevForwardThreatCount = forwardThreatCount;
		if (pendingWarningKind != -1) {
			DebugPrintfChannel(0x4000, "Triggering fighter warning %d.\n", pendingWarningKind);
			return fsfx_speakorderack(g_localPlayer, -1, 25, pendingWarningKind,
									  (unsigned int)g_players[g_localPlayer].objectIndex, 0xffffu);
		}
	}

	return result;
}

// FUNCTION: XWA 0x4F4A70
void Flight_UpdateDynamicMusicState(void) {
	int localPlayerIdx;
	int selectedState;
	uint32_t nearestHostileRangeScore;
	uint32_t nearestHeavyHostileRangeScore;
	int nearestHostileObjIdx;
	uint16_t sideStrength[4];
	uint32_t objIdx;
	int localPlayerIff;
	uint32_t engagementRangeThreshold;
	uint32_t warheadObjIdx;
	int playerObjIdx;
	int completedGoalCount;
	int failedGoalCount;
	CraftData* playerCraft;
	int flightGroupIdx;
	int goalIdx;

	if (!g_musicInitialized) {
		return;
	}
	if (!g_gameConfig.musicEnabled) {
		return;
	}

	localPlayerIdx = g_localPlayer;
	if (g_playerFlightTransientTimers[localPlayerIdx].dynamicMusicCooldown) {
		return;
	}

	g_playerFlightTransientTimers[localPlayerIdx].dynamicMusicCooldown = 59;
	if (g_provingGroundsModeActive) {
		YardPlayerChallengeState savedWorldState;

		savedWorldState = g_yardContext.playerChallengeStates[localPlayerIdx];
		if (g_inHangarReady) {
			selectedState = MUSIC_STATE_NO_ENEMIES_CALM;
		} else if (savedWorldState.finished) {
			selectedState = MUSIC_STATE_MISSION_SUCCESS;
		} else if (savedWorldState.remainingCheckpointCount < 30) {
			selectedState = MUSIC_STATE_1145;
		} else if (!savedWorldState.courseState) {
			selectedState = MUSIC_STATE_NO_ENEMIES_CALM;
		} else if (savedWorldState.courseState == 2) {
			selectedState = MUSIC_STATE_PANIC;
		} else if (savedWorldState.courseState == 5) {
			selectedState = MUSIC_STATE_PANIC;
		} else if (savedWorldState.ringCheckpointHit || savedWorldState.carriedObjectPickedUp) {
			selectedState = MUSIC_STATE_COMBAT_ACTIVE;
		} else {
			selectedState = MUSIC_STATE_COMBAT_STEADY;
		}
	} else if (g_playerFlightTransientTimers[localPlayerIdx].missionLossMusicTimer) {
		selectedState = g_missionHeader.body.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN
							? MUSIC_STATE_MISSION_LOSS_ALT
							: MUSIC_STATE_1155;
		if (g_currentMusicState != selectedState) {
			DebugPrintfChannel(256, "Music state set to %d, Mission Loss.\n", selectedState);
		}
	} else if (g_playerFlightTransientTimers[localPlayerIdx].missionSuccessMusicTimer) {
		selectedState = g_missionHeader.body.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN
							? MUSIC_STATE_MISSION_SUCCESS_ALT
							: MUSIC_STATE_MISSION_SUCCESS;
		if (g_currentMusicState != selectedState) {
			DebugPrintfChannel(256, "Music state set to %d, Mission Success.\n", selectedState);
		}
	} else {
		nearestHeavyHostileRangeScore = 0xffffffffu;
		nearestHostileRangeScore = 0xffffffffu;
		nearestHostileObjIdx = 0xffff;
		memset(sideStrength, 0, sizeof(sideStrength));

		for (objIdx = g_activeRegionObjectSlotStart; objIdx < g_activeRegionCraftObjectSlotEnd; ++objIdx) {
			MobileObject* mobj;
			CraftData* craft;
			int isHostile;
			ModelGenusId genusId;

			if (g_objectTable[objIdx].objectType == OBJ_None) {
				continue;
			}

			mobj = g_objectTable[objIdx].mobj;
			if (mobj == NULL) {
				continue;
			}

			craft = mobj->pCraft;
			if (craft == NULL || craft->craftState != CRAFT_STATE_NORMAL) {
				continue;
			}

			isHostile =
				Object_IsHostileToTeam((uint16_t)objIdx, (uint16_t)g_players[localPlayerIdx].playerIff) != 0;
			genusId = g_objectTable[objIdx].genusId;
			if (genusId == GENUS_Starship || genusId == GENUS_Platform) {
				sideStrength[isHostile] += 4;
			} else if (genusId == GENUS_Transport || genusId == GENUS_Container ||
					   genusId == GENUS_Freighter) {
				sideStrength[isHostile] += 2;
			} else {
				++sideStrength[isHostile];
			}

			if (!isHostile || !craft->workingSubsystems) {
				continue;
			}

			localPlayerIdx = g_localPlayer;
			if (g_players[localPlayerIdx].objectIndex == 0xffff) {
				continue;
			}

			pai_ObjectRefUpdateApproxRangeScore(objIdx, g_players[localPlayerIdx].objectIndex);
			if ((uint32_t)g_targetRangeScore < nearestHostileRangeScore) {
				nearestHostileRangeScore = (uint32_t)g_targetRangeScore;
				nearestHostileObjIdx = (int)objIdx;
			}

			if (genusId == GENUS_Starship || genusId == GENUS_Platform || genusId == GENUS_Container ||
				genusId == GENUS_Freighter) {
				nearestHeavyHostileRangeScore = (uint32_t)g_targetRangeScore;
			}
		}

		localPlayerIff = (uint16_t)g_players[localPlayerIdx].playerIff;
		if (nearestHostileObjIdx == 0xffff) {
			if (g_missionFlightRuntimeState.teamGoalStatus[localPlayerIff][TEAM_GOAL_PRIMARY] == 1) {
				selectedState = g_missionHeader.body.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN
									? MUSIC_STATE_NO_ENEMIES_CALM_ALT
									: MUSIC_STATE_NO_ENEMIES_CALM;
				if (g_currentMusicState != selectedState) {
					DebugPrintfChannel(256, "Music state set to %d, Mission Completed, no enemies.\n",
									   selectedState);
				}
			} else if (!g_musicCombatSeen) {
				selectedState = g_missionHeader.body.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN
									? MUSIC_STATE_NO_ENEMIES_INTRO_ALT
									: MUSIC_STATE_NO_ENEMIES_INTRO;
				if (g_currentMusicState != selectedState) {
					DebugPrintfChannel(256, "Music state set to %d, Intro, no enemies.\n", selectedState);
				}
			} else {
				selectedState = g_missionHeader.body.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN
									? MUSIC_STATE_NO_ENEMIES_CALM_ALT
									: MUSIC_STATE_NO_ENEMIES_CALM;
				if (g_currentMusicState != selectedState) {
					DebugPrintfChannel(256, "Music state set to %d, Waiting, no enemies.\n", selectedState);
				}
			}
		} else {
			engagementRangeThreshold = g_musicCombatSeen ? 0x100000u : 0x80000u;
			if (nearestHostileRangeScore > engagementRangeThreshold &&
				nearestHeavyHostileRangeScore > engagementRangeThreshold) {
				selectedState = g_missionHeader.body.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN
									? MUSIC_STATE_NO_ENEMIES_INTRO_ALT
									: MUSIC_STATE_NO_ENEMIES_INTRO;
				if (g_currentMusicState != selectedState) {
					DebugPrintfChannel(256, "Music state set to %d, Intro.\n", selectedState);
				}
			} else {
				g_musicCombatSeen = 1;
				for (warheadObjIdx = g_projectileObjectSlotStart; warheadObjIdx < g_projectileObjectSlotEnd;
					 ++warheadObjIdx) {
					MobileObject* mobj;

					mobj = g_objectTable[warheadObjIdx].mobj;
					if (mobj != NULL && mobj->pWarheadGuidance->homingTier != 0 &&
						mobj->pWarheadGuidance->targetObjIdx ==
							(uint16_t)g_players[localPlayerIdx].objectIndex) {
						break;
					}
				}

				if (warheadObjIdx != g_projectileObjectSlotEnd) {
					selectedState = g_missionHeader.body.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN
										? MUSIC_STATE_PANIC_ALT
										: MUSIC_STATE_PANIC;
					if (g_currentMusicState != selectedState) {
						DebugPrintfChannel(256, "Music state set to %d, Targeted by missile.\n",
										   selectedState);
					}
				} else if (nearestHostileRangeScore > 0x18000u && nearestHeavyHostileRangeScore > 0x18000u) {
					selectedState = MUSIC_STATE_CONFLICT;
					if (g_currentMusicState != selectedState) {
						DebugPrintfChannel(256, "Music state set to %d, Conflict.\n", selectedState);
					}
				} else {
					int numFlightGroups;

					numFlightGroups = (int16_t)g_missionHeader.numFlightGroups;
					completedGoalCount = 0;
					failedGoalCount = 0;
					flightGroupIdx = 0;
					if (numFlightGroups > 0) {
						localPlayerIff = (uint16_t)g_players[g_localPlayer].playerIff;
						do {
							XwaGoalFG* goal;
							uint8_t* enabledForTeam;
							int goalSlotsRemaining;

							goal = g_missionFlightGroups[flightGroupIdx].fg.fgGoals;
							enabledForTeam = &goal->payload.enabledForTeam[localPlayerIff];
							goalIdx = 0;
							goalSlotsRemaining = 8;
							do {
								if (*enabledForTeam != 0 && goal->payload.argument != 1) {
									uint8_t goalState;

									goalState = g_missionFgStats[flightGroupIdx]
													.goalState[8 * localPlayerIff + goalIdx];
									if (goalState == 1) {
										++completedGoalCount;
									} else if (goalState == 4) {
										++failedGoalCount;
									}
								}
								++goalIdx;
								enabledForTeam += sizeof(*goal);
								++goal;
								--goalSlotsRemaining;
							} while (goalSlotsRemaining);
							flightGroupIdx = (uint16_t)(flightGroupIdx + 1);
						} while ((uint16_t)flightGroupIdx < numFlightGroups);
					}
					(void)completedGoalCount;

					playerCraft = NULL;
					playerObjIdx = g_players[g_localPlayer].objectIndex;
					if (playerObjIdx != 0xffff) {
						MobileObject* playerMobj;

						playerMobj = g_objectTable[playerObjIdx].mobj;
						if (playerMobj != NULL) {
							playerCraft = playerMobj->pCraft;
						}
					}

					{
						int shieldFront;
						int shieldRear;
						int shieldTotal;

						shieldFront = playerCraft->shieldFront;
						shieldRear = playerCraft->shieldRear;
						shieldTotal = shieldFront + shieldRear;
						if (shieldTotal < 1000 &&
							(uint32_t)playerCraft->hullDamage <
								MATH2_longfraction((uint32_t)playerCraft->hullMax, 0x8000u)) {
							selectedState =
								g_missionHeader.body.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN
									? MUSIC_STATE_PANIC_ALT
									: MUSIC_STATE_PANIC;
							if (g_currentMusicState != selectedState) {
								DebugPrintfChannel(256, "Music state set to %d, Almost dead: panic!\n",
												   selectedState);
							}
						} else if (nearestHeavyHostileRangeScore < 0x8000u) {
							selectedState =
								g_missionHeader.body.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN
									? MUSIC_STATE_PANIC_ALT
									: MUSIC_STATE_PANIC;
							if (g_currentMusicState != selectedState) {
								DebugPrintfChannel(256, "Music state set to %d, Starship: panic!\n",
												   selectedState);
							}
						} else {
							if (failedGoalCount == 1 &&
								(localPlayerIff = (uint16_t)g_players[g_localPlayer].playerIff,
								 g_missionFlightRuntimeState
										 .teamGoalStatus[localPlayerIff][TEAM_GOAL_PRIMARY] != 2) &&
								g_missionFlightRuntimeState
										.teamGoalStatus[localPlayerIff][TEAM_GOAL_SECONDARY] != 1) {
								selectedState =
									g_missionHeader.body.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN
										? MUSIC_STATE_CLIMAX
										: MUSIC_STATE_1145;
								if (g_currentMusicState != selectedState) {
									DebugPrintfChannel(256, "Music state set to %d, Climax.\n",
													   selectedState);
								}
							} else if (sideStrength[0] >= sideStrength[1]) {
								selectedState =
									g_missionHeader.body.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN
										? MUSIC_STATE_COMBAT_ACTIVE_ALT
										: MUSIC_STATE_COMBAT_ACTIVE;
								if (g_currentMusicState != selectedState) {
									DebugPrintfChannel(256,
													   "Music state set to %d, outnumbering, confident.\n",
													   selectedState);
								}
							} else {
								uint16_t friendlyHostileRatioQ16;

								friendlyHostileRatioQ16 =
									(uint16_t)MATH2_divide(sideStrength[0], sideStrength[1]);
								if (friendlyHostileRatioQ16 >= 0xe000u) {
									selectedState =
										g_missionHeader.body.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN
											? MUSIC_STATE_COMBAT_ACTIVE_ALT
											: MUSIC_STATE_COMBAT_ACTIVE;
									if (g_currentMusicState != selectedState) {
										DebugPrintfChannel(
											256, "Music state set to %d, not good, but confident.\n",
											selectedState);
									}
								} else if (friendlyHostileRatioQ16 >= 0x8000u) {
									selectedState =
										g_missionHeader.body.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN
											? MUSIC_STATE_COMBAT_STEADY_ALT
											: MUSIC_STATE_COMBAT_STEADY;
									if (g_currentMusicState != selectedState) {
										DebugPrintfChannel(
											256, "Music state set to %d, outnumbered, challenged.\n",
											selectedState);
									}
								} else {
									selectedState =
										g_missionHeader.body.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN
											? MUSIC_STATE_PANIC_ALT
											: MUSIC_STATE_PANIC;
									if (g_currentMusicState != selectedState) {
										DebugPrintfChannel(
											256, "Music state set to %d, way outnumbered.  Aaaaa!\n",
											selectedState);
									}
								}
							}
						}
					}
				}
			}
		}
	}

	if (g_setMusicState) {
		selectedState = g_setMusicState;
	}

	g_selectedMusicState = selectedState;
	if (g_currentMusicState != selectedState) {
		Music_SetState(selectedState);
		if ((g_currentMusicState == MUSIC_STATE_NO_ENEMIES_INTRO ||
			 g_currentMusicState == MUSIC_STATE_NO_ENEMIES_INTRO_ALT) &&
			(g_selectedMusicState == MUSIC_STATE_CONFLICT || g_selectedMusicState == MUSIC_STATE_1115 ||
			 g_selectedMusicState == MUSIC_STATE_1120)) {
			if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN) {
				Music_TriggerSequence(2205, g_players[g_localPlayer].regionIndex, 2);
			} else {
				Music_TriggerSequence(2200, g_players[g_localPlayer].regionIndex, 2);
			}
		}
		g_currentMusicState = g_selectedMusicState;
	}

	Music_Update();
}

// FUNCTION: XWA 0x434520
void FlightInput_ResetRuntimeState(void) {
	uint16_t joystickActive;

	g_joystickEnabled = 0;
	g_keyMods = 0;
	joystickActive = Input_DetectActiveJoystick();
	g_controlMask = 0;
	g_injectedKeyCount = 0;
	g_joystickDetectResultWord = joystickActive;
	g_joystickEnabled = joystickActive != 0;
#ifdef XWA_MODERN
	XwaFlightControls_Reset();
#endif
	g_throttleSmoothed = -1;

	return;
}

// FUNCTION: XWA 0x50B680
int FlightInput_HasKeyReady(void) {
	if (g_flightConfDirectInput) {
		return DInput_HasKeyReady();
	}

	return g_keyReady;
}

// FUNCTION: XWA 0x4031C0
void FlightObject_AnimateCrewMeshRotations(int objectIndex, int resetToNeutral) {
	short sideMeshIdx;
	short forwardMeshIdx;
	CraftData* craft;
	uint8_t* rotation;
	uint8_t value;

	sideMeshIdx = -1;
	forwardMeshIdx = -1;

	if (g_flightPlayerCount > 1 || objectIndex == 0xffff) {
		return;
	}

#ifdef XWA_MODERN
	/* A GLB replacement can order its components freely, so it animates its own
	   crew articulations instead of using the stock mesh indices below. A
	   replacement without crew articulations animates nothing. */
	if (XwaArticulation_AnimateCrew((unsigned int)objectIndex, resetToNeutral)) {
		return;
	}
#endif
	switch (g_objectTable[objectIndex].objectType) {
		case OBJ_XWing:
			sideMeshIdx = 6;
			forwardMeshIdx = 9;
			break;

		case OBJ_AWing:
			forwardMeshIdx = 4;
			break;

		case OBJ_YWing:
			sideMeshIdx = 8;
			forwardMeshIdx = 13;
			break;

		case OBJ_BWing:
			break;

		case OBJ_CorellianTransport2:
			sideMeshIdx = 19;
			forwardMeshIdx = 17;
			break;

		case OBJ_FamilyTransport:
			sideMeshIdx = 13;
			forwardMeshIdx = 9;
			break;

		case OBJ_MilleniumFalcon2:
			sideMeshIdx = 21;
			forwardMeshIdx = 19;
			break;

		case OBJ_RebelPilot:
		case OBJ_ImperialPilot:
			forwardMeshIdx = 1;
			break;

		default:
			return;
	}

	craft = g_objectTable[objectIndex].mobj->pCraft;
	if (sideMeshIdx >= 0) {
		if (resetToNeutral) {
			craft->meshRotation[sideMeshIdx] = 0;
		} else {
			rotation = &craft->meshRotation[sideMeshIdx];
			value = *rotation;
			if ((value & 1u) != 0) {
				value += 2;
				*rotation = value;
				if (value == 33u || (uint16_t)GameRand() < 0x300u) {
					*rotation ^= 1u;
				}
			} else {
				value -= 2;
				*rotation = value;
				if (value == 0xe0u || (uint16_t)GameRand() < 0x300u) {
					*rotation ^= 1u;
				}
			}
		}
	}

	if (forwardMeshIdx >= 0) {
		if (resetToNeutral) {
			craft->meshRotation[forwardMeshIdx] = 0;
		} else {
			rotation = &craft->meshRotation[forwardMeshIdx];
			value = *rotation;
			if ((value & 1u) != 0) {
				value -= 2;
				*rotation = value;
				if (value == 0xf1u && (uint16_t)GameRand() > 0x300u) {
					*rotation = (uint8_t)(*rotation + 2u);
				}
				if (*rotation == 0xe1u || (uint16_t)GameRand() < 0x300u) {
					*rotation ^= 1u;
				}
			} else {
				value += 2;
				*rotation = value;
				if (value == 16u && (uint16_t)GameRand() > 0x300u) {
					*rotation = (uint8_t)(*rotation - 2u);
				}
				if (*rotation == 32u || (uint16_t)GameRand() < 0x300u) {
					*rotation ^= 1u;
				}
			}
		}
	}

	if (g_objectTable[objectIndex].objectType == OBJ_RebelPilot ||
		g_objectTable[objectIndex].objectType == OBJ_ImperialPilot) {
		int count;

		rotation = &craft->meshRotation[2];
		count = 4;
		do {
			if (resetToNeutral) {
				*rotation = 0;
			} else {
				value = *rotation;
				if ((value & 1u) != 0) {
					value -= 2;
					*rotation = value;
					if (value == 0xf1u && (uint16_t)GameRand() > 0x300u) {
						*rotation = (uint8_t)(*rotation + 2u);
					}
					if (*rotation == 0xe1u || (uint16_t)GameRand() < 0x300u) {
						*rotation ^= 1u;
					}
				} else {
					value += 2;
					*rotation = value;
					if (value == 16u && (uint16_t)GameRand() > 0x300u) {
						*rotation = (uint8_t)(*rotation - 2u);
					}
					if (*rotation == 32u || (uint16_t)GameRand() < 0x300u) {
						*rotation ^= 1u;
					}
				}
			}
			++rotation;
			--count;
		} while (count != 0);
	}
}

// FUNCTION: XWA 0x4016B0
void FlightObject_InitMeshAnimationDefaults(int objIdx) {
	ObjectRecord* obj;
	MobileObject* mobj;
	uint16_t objectType;
	CraftData* pCraft;

	mobj = g_objectTable[objIdx].mobj;
	obj = &g_objectTable[objIdx];
	if (mobj == NULL) {
		return;
	}

	objectType = obj->objectType;
	if (objectType == OBJ_None) {
		return;
	}

	pCraft = mobj->pCraft;
	g_curCraft = pCraft;

#ifdef XWA_MODERN
	/* A model listing S-foils or landing gear sets them from its articulations
	   instead. */
	if (XwaArticulation_InitLeavingHangar((unsigned int)objIdx)) {
		return;
	}
#endif
	switch (obj->objectType) {
		case OBJ_XWing:
		case OBJ_BWing:
		case OBJ_MissileBoat:
		case OBJ_AssaultGunboat:
		case OBJ_SkiprayBlastBoat:
		case OBJ_Shuttle: {
			int meshCount;
			int meshIdx;
			uint8_t openRotation;

			meshCount = ModelMesh_GetObjectTypeMeshCount(objectType);
			if ((uint16_t)meshCount > 0) {
				meshIdx = 0;
				meshCount &= 0xffff;
				openRotation = 64;
				do {
					MeshType meshType;

					meshType = ModelMesh_GetObjectTypeMeshType(objectType, meshIdx);
					if (meshType == MESH_Bridge && objectType == OBJ_BWing) {
						g_curCraft->meshRotation[meshIdx] = openRotation;
					}
					if (meshType == MESH_Launcher && objectType == OBJ_MissileBoat) {
						g_curCraft->meshRotation[meshIdx] = 32;
					}
					if (meshType == MESH_RotaryWing) {
						if (objectType == OBJ_XWing) {
							if (ModelMesh_GetCenterZ(OBJ_XWing, meshIdx) < 0) {
								g_curCraft->meshRotation[meshIdx] = 12;
							} else {
								g_curCraft->meshRotation[meshIdx] = 8;
							}
						} else if (objectType == OBJ_BWing) {
							g_curCraft->meshRotation[meshIdx] = openRotation;
						} else if (objectType == OBJ_Shuttle) {
							g_curCraft->meshRotation[meshIdx] = 96;
						} else if (objectType == OBJ_SkiprayBlastBoat) {
							g_curCraft->meshRotation[meshIdx] = openRotation;
						} else if (objectType == OBJ_MissileBoat) {
							g_curCraft->meshRotation[meshIdx] = 66;
						}
					}
					++meshIdx;
					--meshCount;
				} while (meshCount != 0);
			}

			g_curCraft->sFoilState = 2;
			break;
		}

		default:
			pCraft->sFoilState = 0;
			break;
	}
}

// FUNCTION: XWA 0x402D20
void FlightObject_UpdateDebrisAndTransientAnimations(void) {
	if (g_debrisEnabled && !g_provingGroundsModeActive &&
		g_playerFlightTransientTimers[g_localPlayer].debrisRecycleCooldown == 0) {
		int localPlayerObjIdx;

		localPlayerObjIdx = g_players[g_localPlayer].objectIndex;
		if (localPlayerObjIdx != 0xffff) {
			uint16_t debrisObjIdx;
			int debrisWorldX;
			int debrisWorldY;
			int debrisWorldZ;
			int playerWorldX;
			int playerWorldY;
			int playerWorldZ;
			unsigned int absDx;
			unsigned int absDy;
			unsigned int absDz;

			debrisObjIdx = g_localDebrisRecycleSlotCursor++;
			if (g_localDebrisRecycleSlotCursor == g_localDebrisSlotEnd) {
				g_localDebrisRecycleSlotCursor = (uint16_t)g_localTransientSlotStart;
			}

			debrisWorldX = g_objectTable[debrisObjIdx].world_x;
			debrisWorldY = g_objectTable[debrisObjIdx].world_y;
			debrisWorldZ = g_objectTable[debrisObjIdx].world_z;
			playerWorldX = g_objectTable[localPlayerObjIdx].world_x;
			playerWorldY = g_objectTable[localPlayerObjIdx].world_y;
			playerWorldZ = g_objectTable[localPlayerObjIdx].world_z;

			if ((!g_filmPlaybackMode || g_filmOverlayActive != 1) &&
				!g_players[g_localPlayer].viewState.externalCameraActive) {
				playerWorldX += (int)g_players[g_localPlayer].seatEyeWorldOffsetX;
				playerWorldY += (int)g_players[g_localPlayer].seatEyeWorldOffsetY;
				playerWorldZ += (int)g_players[g_localPlayer].seatEyeWorldOffsetZ;
			}

			debrisWorldX -= playerWorldX;
			if (debrisWorldX < 0) {
				debrisWorldX = -debrisWorldX;
			}
			debrisWorldY -= playerWorldY;
			if (debrisWorldY < 0) {
				debrisWorldY = -debrisWorldY;
			}
			debrisWorldZ -= playerWorldZ;
			if (debrisWorldZ < 0) {
				debrisWorldZ = -debrisWorldZ;
			}
			absDx = (unsigned int)debrisWorldX;
			absDy = (unsigned int)debrisWorldY;
			absDz = (unsigned int)debrisWorldZ;

			if (collide_roughdistance3du(absDx, absDy, absDz) > 0xc00u) {
				MobileObject* playerMobj;
				int sideX;
				int sideY;
				int sideZ;
				int upX;
				int upY;
				int upZ;
				int16_t sideRandom;
				int16_t upRandom;

				g_objectTable[debrisObjIdx].objectType =
					(uint16_t)(OBJ_DebrisTextureGroup4000 + (GameRand2() & 3u));
				g_objectTable[debrisObjIdx].mobj->instanceExtent =
					g_objectTypes[g_objectTable[debrisObjIdx].objectType].maxBoundsExtent;

				if (g_objectTable[localPlayerObjIdx].mobj->orientMatrixDirty) {
					FVIEW_calcrotatemove(g_objectTable[localPlayerObjIdx].pitch,
										 g_objectTable[localPlayerObjIdx].yaw,
										 &g_objectTable[localPlayerObjIdx]);
					FVIEW_calcrotateorient(g_objectTable[localPlayerObjIdx].roll,
										   g_objectTable[localPlayerObjIdx].angleD,
										   &g_objectTable[localPlayerObjIdx]);
				}

				sideRandom = (int16_t)((GameRand2() & 0x3ffu) - 0x200);
				sideX = Math_MulQ15(sideRandom, g_objectTable[localPlayerObjIdx].mobj->cachedSideX);
				sideY = Math_MulQ15(sideRandom, g_objectTable[localPlayerObjIdx].mobj->cachedSideY);
				sideZ = Math_MulQ15(sideRandom, g_objectTable[localPlayerObjIdx].mobj->cachedSideZ);

				upRandom = (int16_t)((GameRand2() & 0x3ffu) - 0x200);
				upX = Math_MulQ15(upRandom, g_objectTable[localPlayerObjIdx].mobj->cachedUpX);
				upY = Math_MulQ15(upRandom, g_objectTable[localPlayerObjIdx].mobj->cachedUpY);
				upZ = Math_MulQ15(upRandom, g_objectTable[localPlayerObjIdx].mobj->cachedUpZ);

				playerMobj = g_objectTable[localPlayerObjIdx].mobj;
				playerWorldY += (int16_t)(upY + sideY + (playerMobj->cachedFwdY >> 4));
				playerWorldZ += (int16_t)(upZ + sideZ + (playerMobj->cachedFwdZ >> 4));
				playerWorldX += (int16_t)(upX + sideX + (playerMobj->cachedFwdX >> 4));
				g_objectTable[debrisObjIdx].world_x = playerWorldX;
				g_objectTable[debrisObjIdx].world_y = playerWorldY;
				g_objectTable[debrisObjIdx].world_z = playerWorldZ;
				g_objectTable[debrisObjIdx].typeSpecificByte[0] = 1;
			}
		}

		g_playerFlightTransientTimers[g_localPlayer].debrisRecycleCooldown = 59;
	}

#ifdef XWA_MODERN
	/* The local explosions aren't part of the saved world. The steps that run again in multiplayer would end
	   them too early. */
	if (g_flightSimSideEffectsSuppressed) {
		return;
	}
	XwaEffectRecords_CountTransientLifetimes();
	if (XwaModernFlightTiming_AdvanceTransientAnimation((uint16_t)g_elapsedTicks)) {
#else
	{
#endif
		uint32_t transientObjIdx;

		transientObjIdx = g_localTransientSlotStart;
		if ((uint16_t)transientObjIdx < g_localTransientSlotEnd) {
			do {
				uint16_t animFrame;
				uint32_t currentObjIdx;

				currentObjIdx = (uint16_t)transientObjIdx;

				if (g_objectTable[currentObjIdx].mobj != NULL &&
					g_objectTable[currentObjIdx].objectType != OBJ_None) {
					ObjectTypeInfo* modelInfo;

					animFrame = g_objectTable[currentObjIdx].typeSpecificByte[0];
					g_flightObjectAnimFrameScratch = animFrame;
					modelInfo = &g_objectTypes[g_objectTable[currentObjIdx].objectType];
					if (g_flightObjectAnimFrameScratch != 0 && modelInfo->texLevels != NULL) {
						if (g_flightObjectAnimFrameScratch == 0xffffu) {
							animFrame = 0;
						}
						g_flightObjectAnimFrameScratch = (uint16_t)(animFrame + 1u);
						if (g_flightObjectAnimFrameScratch > modelInfo->frameCount) {
							if ((modelInfo->flags & OBJECT_TYPE_FLAG_ANIMATION_LOOPS) != 0) {
								g_flightObjectAnimFrameScratch = 1;
							}
#ifdef XWA_MODERN
							else if (g_objectTable[currentObjIdx].genusId == GENUS_Explosion &&
									 XwaEffectRecords_EndsByLifetime(currentObjIdx)) {
								/* its effect's lifetime ends it (XwaEffectRecords_CountTransientLifetimes) */
								g_flightObjectAnimFrameScratch = modelInfo->frameCount;
							}
#endif
							else {
								g_flightObjectAnimFrameScratch = 0;
								g_objectTable[currentObjIdx].objectType = OBJ_None;
								if (currentObjIdx >= g_activeRegionObjectSlotStart &&
									currentObjIdx < g_activeRegionCraftObjectSlotEnd &&
									g_objectTable[currentObjIdx].mobj->pCraft != NULL) {
									Craft_ClearEffectiveAiObjectLink(
										g_objectTable[currentObjIdx].mobj->pCraft);
								}
							}
						}
					}

					g_objectTable[currentObjIdx].typeSpecificByte[0] =
						(uint8_t)g_flightObjectAnimFrameScratch;
				}
				++transientObjIdx;
			} while ((uint16_t)transientObjIdx < g_localTransientSlotEnd);
		}
	}
}

// FUNCTION: XWA 0x401880
// Per-region per-step object special-behavior pass, run once per fixed step. Three
// timer-gated phases over the current region's object ranges:
//  1. Craft S-foil / folding-wing / launcher / bridge mesh rotation toward open/closed,
//     emitting the open/closed HUD message on completion (objectSpecialBehaviorUpdateTimer).
//  2. Loose crew/pilot tumble, damaged-craft escape-pod ejection, hull explosion fragments,
//     debris/animated-texture frame advance, rotary gun-turret idle-spin and target tracking,
//     and active chaff cloud effects (crewMeshRotationUpdateTimer).
//  3. Death Star superlaser warm-up / travel / hold sequencing and beam sweep damage
//     for this region.
void FlightObject_UpdateSpecialBehavior(void) {
	uint16_t objIdx;
	uint16_t objectType;
	uint32_t animObjIdx;

#ifdef XWA_MODERN
	/* S-foils and landing gear of articulated models, and the stock S-foils in
	   the high-rate mode, move on every sim step; phase 1 skips them. The crew
	   meshes' drawn angles follow phase 2's crew steps. */
	for (objIdx = g_activeRegionObjectSlotStart; objIdx < XwaCraftSlots_End(); ++objIdx) {
		XwaArticulation_StepSFoils(objIdx);
	}
	for (objIdx = g_activeRegionObjectSlotStart; objIdx < XwaCraftSlots_End(); ++objIdx) {
		XwaArticulation_StepCrewAngles(objIdx);
	}
#endif

	// ---- Phase 1: S-foil / folding mesh rotation ----
	if (g_flightGlobalCountdownTimers[11] == 0) {
		if (regionIdx == g_activeMissionRegionCount - 1) {
			g_flightGlobalCountdownTimers[11] = 14;
		}
		objIdx = g_activeRegionObjectSlotStart;
		if (objIdx < g_activeRegionCraftObjectSlotEnd) {
			do {
				if (g_objectTable[objIdx].mobj != NULL) {
					objectType = g_objectTable[objIdx].objectType;
					if (objectType != 0) {
						g_curCraft = g_objectTable[objIdx].mobj->pCraft;

#ifdef XWA_MODERN
						if (XwaArticulation_StepsSFoils(objIdx)) {
							/* Stepped above, every sim step. */
						} else
#endif
							switch (objectType) {
								case 1:
								case 4:
								case 12:
								case 16:
								case 17:
								case 50: {
									uint16_t meshCount =
										(uint16_t)ModelMesh_GetObjectTypeMeshCount(objectType);
									int16_t anyRotated = 0;
									uint16_t m;

									for (m = 0; m < meshCount; ++m) {
										MeshType meshType = ModelMesh_GetObjectTypeMeshType(objectType, m);

										// Falcon bridge fold (no completion accounting).
										if (meshType == MESH_Bridge && objectType == 4 &&
											(g_curCraft->sFoilState & 1)) {
											if (g_curCraft->sFoilState & 2) {
												if (g_curCraft->meshRotation[m] < 0x40) {
													g_curCraft->meshRotation[m] += 2;
												}
											} else if (g_curCraft->meshRotation[m] > 0) {
												g_curCraft->meshRotation[m] -= 2;
												if (g_curCraft->meshRotation[m] > 0x80) {
													g_curCraft->meshRotation[m] = 0;
												}
											}
										}
										// Launcher arms (type 12).
										if (meshType == MESH_Launcher && objectType == 12 &&
											(g_curCraft->sFoilState & 1)) {
											if (g_curCraft->sFoilState & 2) {
												if (g_curCraft->meshRotation[m] < 0x20) {
													++g_curCraft->meshRotation[m];
													anyRotated = 1;
												}
											} else if (g_curCraft->meshRotation[m] > 0) {
												--g_curCraft->meshRotation[m];
												anyRotated = 1;
											}
										}
										// Folding wings / rotary panels.
										if (meshType == MESH_RotaryWing && (g_curCraft->sFoilState & 1)) {
											if (g_curCraft->sFoilState & 2) {
												if (objectType == 1) {
													uint16_t maxRotation =
														ModelMesh_GetCenterZ(1, m) < 0 ? 12 : 8;
													if (g_curCraft->meshRotation[m] < maxRotation) {
														++g_curCraft->meshRotation[m];
														anyRotated = 1;
													}
												} else if (objectType == 4) {
													if (g_curCraft->meshRotation[m] < 0x40u) {
														g_curCraft->meshRotation[m] += 2;
														anyRotated = 1;
													}
												} else if (objectType == 50) {
													if (g_curCraft->meshRotation[m] < 0x60u) {
														g_curCraft->meshRotation[m] += 2;
														anyRotated = 1;
													}
												} else if (objectType == 17) {
													if (g_curCraft->meshRotation[m] < 0x40u) {
														g_curCraft->meshRotation[m] += 2;
														anyRotated = 1;
													}
												} else if (objectType == 12) {
													if (g_curCraft->meshRotation[m] < 0x42u) {
														g_curCraft->meshRotation[m] += 2;
														anyRotated = 1;
													}
												}
											} else {
												if (objectType == 1) {
													if (g_curCraft->meshRotation[m] > 0) {
														--g_curCraft->meshRotation[m];
														anyRotated = 1;
													}
												} else if (objectType == 4 || objectType == 50 ||
														   objectType == 17 || objectType == 12) {
													if (g_curCraft->meshRotation[m] > 0) {
														g_curCraft->meshRotation[m] -= 2;
														anyRotated = 1;
													}
												}
											}
										}
									}

									if (g_curCraft->sFoilState & 1) {
										if (g_curCraft->sFoilState & 2) {
											if (!anyRotated) {
												g_curCraft->sFoilState = 2;
												msg_emitInFlightMessage(MSG_SFOILS_CLOSED,
																		g_objectTable[objIdx].playerOwnerIdx);
											}
										} else if (!anyRotated) {
											g_curCraft->sFoilState = 0;
											msg_emitInFlightMessage(MSG_SFOILS_OPEN,
																	g_objectTable[objIdx].playerOwnerIdx);
										}
									}
									break;
								}
								default:
									g_curCraft->sFoilState = 0;
									break;
							}
					}
				}
				++objIdx;
			} while (objIdx < g_activeRegionCraftObjectSlotEnd);
		}
	}

	// ---- Phase 2: crew tumble, damage effects, turret aim, animated textures ----
	if (g_flightGlobalCountdownTimers[2] == 0) {
		if (regionIdx == g_activeMissionRegionCount - 1) {
			g_flightGlobalCountdownTimers[2] = 15;
		}
		for (objIdx = g_activeRegionObjectSlotStart; objIdx < g_regionStaticObjectSlotEnd; ++objIdx) {
			objectType = g_objectTable[objIdx].objectType;
			if (objectType >= 0x178 && objectType <= 0x195) {
				continue;
			}
			// Slowly tumble loose crew/pilot objects (object types 223..228).
			if (objectType >= 0xDF && objectType <= 0xE4) {
				g_objectTable[objIdx].roll +=
					(Q16Angle)((15 * ((objIdx - g_regionStaticObjectSlotEnd) >> 4)) >> 4);
				g_objectTable[objIdx].pitch +=
					(Q16Angle)((15 * ((objIdx - g_regionStaticObjectSlotEnd) >> 3)) >> 5);
				g_objectTable[objIdx].yaw +=
					(Q16Angle)((60 - 15 * ((objIdx - g_regionStaticObjectSlotEnd) >> 4)) >> 4);
			}

			if (g_objectTable[objIdx].mobj != NULL) {
				if (objectType != 0) {
					CraftData* craft = g_objectTable[objIdx].mobj->pCraft;

					switch (g_objectTable[objIdx].genusId) {
						case GENUS_Fighter:
						case GENUS_Transport:
						case GENUS_Utility:
						case GENUS_Freighter:
						case GENUS_Starship:
						case GENUS_Platform:
						case GENUS_Container:
						case GENUS_PilotDroid:
						case GENUS_WeaponEmplacement: {
							uint16_t meshCount = (uint16_t)ModelMesh_GetObjectTypeMeshCount(objectType);
							int doRotate;
							int planId;
							uint16_t m;

							g_curCraft = g_objectTable[objIdx].mobj->pCraft;
							planId = pai_GetEffectiveAIController(g_curCraft)->pendingPlanId;
							doRotate = 0;
							if (g_curCraft->workingSubsystems != 0 &&
								strcmp(g_planTable[planId].name, "nullpln") != 0 &&
								strcmp(g_planTable[planId].name, "stationaryldrpln") != 0 &&
								strcmp(g_planTable[planId].name, "stationaryflwpln") != 0 &&
								g_objectTable[objIdx].playerOwnerIdx == -1) {
								doRotate = 1;
							}

							// Damaged craft eject crew/escape pods over time.
							if (g_objectTable[objIdx].mobj->ejectionSpawnCount > 0) {
								if (g_curCraft->craftState == CRAFT_STATE_DYING &&
									objectType != OBJ_NoAsset_222 && !ModelMesh_HasFuselage(objectType) &&
									g_objectTable[objIdx].genusId != 0) {
									if (GameRand() < 0x800) {
										FlightObject_SpawnEscapePodOrPilot(objIdx);
										--g_objectTable[objIdx].mobj->ejectionSpawnCount;
									}
								} else if (g_curCraft->systemHitFlag && GameRand() < 0x800) {
									FlightObject_SpawnEscapePodOrPilot(objIdx);
									--g_objectTable[objIdx].mobj->ejectionSpawnCount;
								}
							}

							// Idle-spin or aim rotary gun turrets at their targets.
							if (doRotate) {
								int slot;

								for (slot = 0; slot < g_curCraft->laserSlotCount; ++slot) {
									if (g_curCraft->warheadData[slot].weaponType >= 4) {
										uint16_t meshIdx = g_modelDefs[g_curCraft->modelDefIndex]
															   .weaponHardpoints[slot]
															   .meshIdx;

										if (g_curCraft->componentHp[meshIdx] != 0 &&
											ModelMesh_GetObjectTypeMeshType(objectType, meshIdx) ==
												MESH_RotaryGunTurret) {
											if ((uint16_t)g_curCraft->warheadData[slot].turretTargetObjIdx !=
												0xFFFF) {
												OptRotationScale* rs =
													ModelMesh_GetRotScaleData(objectType, meshIdx);
												ObjectRecord* turretObject = &g_objectTable[objIdx];
												int side, fwd, up, dirProj, upProj;

												Mission_ResolveObjectOrMissionPointWorldLoc(
													(uint16_t)g_curCraft->warheadData[slot]
														.turretTargetObjIdx,
													0, 0, 0);
												worldlocx -= turretObject->world_x;
												worldlocy -= turretObject->world_y;
												worldlocz -= turretObject->world_z;
												if (turretObject->mobj->orientMatrixDirty) {
													FVIEW_calcrotatemove(turretObject->pitch,
																		 turretObject->yaw, turretObject);
													FVIEW_calcrotateorient(turretObject->roll,
																		   turretObject->angleD,
																		   turretObject);
												}
												side = Math_Dot3Q15(worldlocx, worldlocy, worldlocz,
																	turretObject->mobj->cachedSideX,
																	turretObject->mobj->cachedSideY,
																	turretObject->mobj->cachedSideZ);
												fwd = Math_Dot3Q15(worldlocx, worldlocy, worldlocz,
																   turretObject->mobj->cachedFwdX,
																   turretObject->mobj->cachedFwdY,
																   turretObject->mobj->cachedFwdZ);
												up = Math_Dot3Q15(worldlocx, worldlocy, worldlocz,
																  turretObject->mobj->cachedUpX,
																  turretObject->mobj->cachedUpY,
																  turretObject->mobj->cachedUpZ);
												worldlocx = side - (int)rs->pivot.x;
												worldlocy = -(fwd + (int)rs->pivot.y);
												worldlocz = up - (int)rs->pivot.z;
												dirProj = Math_Dot3Q15(
													worldlocx, worldlocy, worldlocz, (int)rs->rotationAxis.x,
													(int)rs->rotationAxis.y, (int)rs->rotationAxis.z);
												dirProj = Math_Dot3Q15(
													worldlocx, worldlocy, worldlocz, (int)rs->directionAxis.x,
													(int)rs->directionAxis.y, (int)rs->directionAxis.z);
												upProj = Math_Dot3Q15(worldlocx, worldlocy, worldlocz,
																	  (int)rs->upAxis.x, (int)rs->upAxis.y,
																	  (int)rs->upAxis.z);
												g_curCraft->meshRotation[meshIdx] =
													(uint8_t)((uint16_t)trig2_arctan(upProj, dirProj) >> 8);
											} else {
#ifdef XWA_MODERN
												if (XwaMissionSettings_NoTurretIdleSpin()) {
													continue;
												}
#endif
												if (g_curCraft->meshRotation[meshIdx] & 1) {
													g_curCraft->meshRotation[meshIdx] += 4;
												} else {
													g_curCraft->meshRotation[meshIdx] -= 4;
												}
												if (GameRand() < 0x600) {
													g_curCraft->meshRotation[meshIdx] ^= 1;
												}
											}
										}
									}
								}
							}

							// Per-mesh: animated textures, hull-damage effects, crew/gun mesh idle spin.
							for (m = 0; m < meshCount; ++m) {
								MeshType meshType = ModelMesh_GetObjectTypeMeshType(objectType, m);

								if (meshType == MESH_Fuselage) {
									// Animated-texture mesh: advance the frame stored in componentState[49],
									// temporarily reusing OBJ_AnimationTextureGroup2008's model info.
									// Modern port: XWA_CRAFT_ANIM_FRAME keeps the frame in its
									// own field, because a model with 50 or more meshes uses
									// componentState[49] for a mesh.
									ObjectTypeInfo* modelInfo;
									uint16_t frame;

									g_flightObjectAnimFrameScratch = XWA_CRAFT_ANIM_FRAME(craft);
									g_objectTable[objIdx].objectType = OBJ_AnimationTextureGroup2008;
									animObjIdx = objIdx;
									modelInfo = &g_objectTypes[g_objectTable[animObjIdx].objectType];
									if (g_flightObjectAnimFrameScratch != 0 && modelInfo->texLevels != NULL) {
										if (g_flightObjectAnimFrameScratch == -1) {
											g_flightObjectAnimFrameScratch = 0;
										}
										++g_flightObjectAnimFrameScratch;
										if (g_flightObjectAnimFrameScratch > modelInfo->frameCount) {
											if (modelInfo->flags & OBJECT_TYPE_FLAG_ANIMATION_LOOPS) {
												g_flightObjectAnimFrameScratch = 1;
											} else {
												g_flightObjectAnimFrameScratch = 0;
												g_objectTable[animObjIdx].objectType = OBJ_None;
												if (animObjIdx >= g_activeRegionObjectSlotStart &&
													animObjIdx < g_activeRegionCraftObjectSlotEnd &&
													g_objectTable[animObjIdx].mobj->pCraft != NULL) {
													Craft_ClearEffectiveAiObjectLink(
														g_objectTable[animObjIdx].mobj->pCraft);
												}
											}
										}
									}
									g_objectTable[objIdx].objectType = objectType;
									XWA_CRAFT_ANIM_FRAME(craft) = (uint8_t)g_flightObjectAnimFrameScratch;
								}

								// Cosmetic hull breakup effects on a dying craft.
								if (g_curCraft->craftState == CRAFT_STATE_DYING &&
									objectType != OBJ_NoAsset_222) {
									if (!ModelMesh_HasFuselage(objectType) &&
										g_objectTable[objIdx].genusId != 0) {
										if (g_objectTable[objIdx].mobj->pCraft->componentState[m] != 4 &&
											m % 3 == 0) {
											Craft_SpawnMainHullExplosionEffects(objIdx, 0);
										}
									} else {
										if (GameRand() < 0x1800) {
											Object_SpawnEffectFragment(objIdx);
										}
										if (g_objectTable[objIdx].mobj->ejectionSpawnCount > 0) {
											FlightObject_SpawnEscapePodOrPilot(objIdx);
											--g_objectTable[objIdx].mobj->ejectionSpawnCount;
										}
									}
								}

								// Gun/crew mesh idle spin.
								if (doRotate && (meshType == 11 || meshType == 23 || meshType == 12 ||
												 meshType == 24 || meshType == 13 || meshType == 25)) {
									if (g_curCraft->meshRotation[m] & 1) {
										g_curCraft->meshRotation[m] += 4;
									} else {
										g_curCraft->meshRotation[m] -= 4;
									}
									if (GameRand() < 0x200) {
										g_curCraft->meshRotation[m] ^= 1;
									}
								}
							}

							// Chaff cloud particles while chaff is active.
							if (g_curCraft->craftState == CRAFT_STATE_NORMAL && g_curCraft->cmTypeId == 1 &&
								g_curCraft->chaffActiveTimer != 0) {
#ifdef XWA_MODERN
								/* The craft's chaff state, before the classic code tests whether it was
								 * drawn. */
								XwaEffectRecords_DropChaff(objIdx);
#endif
								if (g_useHardware3D && g_objRenderState[objIdx].drawnThisFrame) {
									if (g_gameTime & 0xFFF) {
										Vec3f localOffset;
										Vec3f direction = { 0.0f, 1.0f, 0.0f };
										int minY = -ModelBounds_GetMinY(objectType);
										int sizeX = ModelBounds_GetSizeX(objectType);
										int sizeZ = ModelBounds_GetSizeZ(objectType);

										localOffset.x = Particle_RandSignedUnitFloat() * sizeX;
										localOffset.y = (float)(minY * 1.25f);
										localOffset.z = Particle_RandSignedUnitFloat() * sizeZ;
										Particle_AttachEffectToObject(10, objIdx, &localOffset, &direction);
									}
								} else {
									Object_SpawnLocalEffectFragment(objIdx);
									Object_SpawnLocalEffectFragment(objIdx);
									Object_SpawnLocalEffectFragment(objIdx);
								}
							}

#ifdef XWA_MODERN
							/* A model with crew.always_animate animates its crew on every
							   object, in every view. Pilots keep their own call below. */
							if ((g_objectTable[objIdx].playerOwnerIdx != -1 && g_flightPlayerCount == 1 &&
								 g_players[g_localPlayer].viewState.externalCameraActive) ||
								(objectType != OBJ_RebelPilot && objectType != OBJ_ImperialPilot &&
								 XwaArticulation_CrewAlwaysAnimates(objIdx))) {
#else
							if (g_objectTable[objIdx].playerOwnerIdx != -1 && g_flightPlayerCount == 1 &&
								g_players[g_localPlayer].viewState.externalCameraActive) {
#endif
								FlightObject_AnimateCrewMeshRotations(objIdx, 0);
							}
							if (objectType == OBJ_RebelPilot || objectType == OBJ_ImperialPilot) {
								FlightObject_AnimateCrewMeshRotations(objIdx, 0);
							}
							break;
						}
						case GENUS_Debris:
						case GENUS_Explosion:
							if (objectType == OBJ_NoAsset_222) {
								g_objectTable[objIdx].typeSpecificByte[1] = 1;
								if (GameRand() < 0x800) {
									Object_SpawnEffectFragment(objIdx);
								}
							} else {
								ObjectTypeInfo* modelInfo;
								uint16_t frame;

								frame = g_objectTable[objIdx].typeSpecificByte[0];
								g_flightObjectAnimFrameScratch = frame;
								animObjIdx = objIdx;
								modelInfo = &g_objectTypes[g_objectTable[animObjIdx].objectType];
								if (frame != 0 && modelInfo->texLevels != NULL) {
									if (frame == -1) {
										frame = 0;
									}
									g_flightObjectAnimFrameScratch = frame + 1;
									if (g_flightObjectAnimFrameScratch > modelInfo->frameCount) {
										if (modelInfo->flags & OBJECT_TYPE_FLAG_ANIMATION_LOOPS) {
											g_flightObjectAnimFrameScratch = 1;
										}
#ifdef XWA_MODERN
										else if (g_objectTable[objIdx].genusId == GENUS_Explosion &&
												 XwaEffectRecords_EndsByLifetime(objIdx)) {
											/* Its effect's lifetime ends it
											   (Object_UpdateLifetimeAndMovement). Until then the classic
											   renderer shows the last image. */
											g_flightObjectAnimFrameScratch = modelInfo->frameCount;
										}
#endif
										else {
											g_flightObjectAnimFrameScratch = 0;
											g_objectTable[animObjIdx].objectType = OBJ_None;
											if (animObjIdx >= g_activeRegionObjectSlotStart &&
												animObjIdx < g_activeRegionCraftObjectSlotEnd &&
												g_objectTable[animObjIdx].mobj->pCraft != NULL) {
												Craft_ClearEffectiveAiObjectLink(
													g_objectTable[animObjIdx].mobj->pCraft);
											}
										}
									}
								}
								g_objectTable[objIdx].typeSpecificByte[0] =
									(uint8_t)g_flightObjectAnimFrameScratch;
							}
							break;
						default:
							break;
					}
				}
			} else if (objectType != 0 && g_objectTypes[objectType].texLevels != NULL) {
				ObjectTypeInfo* modelInfo;
				uint16_t frame;

				frame = g_objectTable[objIdx].typeSpecificByte[0];
				g_flightObjectAnimFrameScratch = frame;
				animObjIdx = objIdx;
				modelInfo = &g_objectTypes[g_objectTable[animObjIdx].objectType];
				if (frame != 0 && modelInfo->texLevels != NULL) {
					if (frame == -1) {
						frame = 0;
					}
					g_flightObjectAnimFrameScratch = frame + 1;
					if (g_flightObjectAnimFrameScratch > modelInfo->frameCount) {
						if (modelInfo->flags & OBJECT_TYPE_FLAG_ANIMATION_LOOPS) {
							g_flightObjectAnimFrameScratch = 1;
						} else {
							g_flightObjectAnimFrameScratch = 0;
							g_objectTable[animObjIdx].objectType = OBJ_None;
							if (animObjIdx >= g_activeRegionObjectSlotStart &&
								animObjIdx < g_activeRegionCraftObjectSlotEnd &&
#ifdef XWA_MODERN
								g_objectTable[animObjIdx].mobj != NULL &&
#endif
								g_objectTable[animObjIdx].mobj->pCraft != NULL) {
								Craft_ClearEffectiveAiObjectLink(g_objectTable[animObjIdx].mobj->pCraft);
							}
						}
					}
				}
				g_objectTable[objIdx].typeSpecificByte[0] = (uint8_t)g_flightObjectAnimFrameScratch;
			}
		}
	}

	// ---- Phase 3: Death Star superlaser sequencing ----
#ifdef XWA_MODERN
	/* Going back to the confirmed world doesn't undo this state, so a predicted step must not
	   change it. */
	if (g_deathStarSuperlaserRegions[regionIdx].enabled && !g_flightSimSideEffectsSuppressed) {
#else
	if (g_deathStarSuperlaserRegions[regionIdx].enabled) {
#endif
		if (g_deathStarSuperlaserRegions[regionIdx].shotActive) {
			int elapsed = g_gameTime - g_deathStarSuperlaserRegions[regionIdx].shotStartGameTime;
			int warmupTicks = g_deathStarSuperlaserRegions[regionIdx].warmupTicks;

			if (elapsed >= warmupTicks) {
				if (!g_deathStarSuperlaserRegions[regionIdx].beamLightActive) {
					DeathStar_FireSuperlaser();
				}
				if (elapsed > g_deathStarSuperlaserRegions[regionIdx].warmupTicks +
								  g_deathStarSuperlaserRegions[regionIdx].holdTicks +
								  g_deathStarSuperlaserRegions[regionIdx].travelTicks) {
					g_deathStarSuperlaserRegions[regionIdx].shotActive = 0;
					g_deathStarSuperlaserRegions[regionIdx].beamLightActive = 0;
					collide_damagecraft(g_deathStarSuperlaserRegions[regionIdx].targetObjIdx, 0xFFFF,
										g_deathStarSuperlaserRegions[regionIdx].laserObjIdx, 0, 0);
					g_objectTable[g_deathStarSuperlaserRegions[regionIdx].laserObjIdx].objectType = OBJ_None;
				}

				if (elapsed - g_deathStarSuperlaserRegions[regionIdx].warmupTicks <
					g_deathStarSuperlaserRegions[regionIdx].holdTicks) {
					uint16_t frameCount = g_objectTypes[488].frameCount;

					if (g_deathStarSuperlaserRegions[regionIdx].beamSpriteRect->frame == frameCount - 1) {
						g_deathStarSuperlaserRegions[regionIdx].beamSpriteRect->frame = (uint8_t)frameCount;
					} else {
						g_deathStarSuperlaserRegions[regionIdx].beamSpriteRect->frame =
							(uint8_t)(frameCount - 1);
					}
				} else {
					// Travel: drive the laser object from beam start toward the target.
					float travelFraction =
						(float)(elapsed - g_deathStarSuperlaserRegions[regionIdx].warmupTicks -
								g_deathStarSuperlaserRegions[regionIdx].holdTicks) /
						(float)g_deathStarSuperlaserRegions[regionIdx].travelTicks;
					uint16_t targetObjIdx = (uint16_t)g_deathStarSuperlaserRegions[regionIdx].targetObjIdx;
					float deltaX = (float)g_objectTable[targetObjIdx].world_x -
								   (float)g_deathStarSuperlaserRegions[regionIdx].beamStartX;
					float deltaY = (float)g_objectTable[targetObjIdx].world_y -
								   (float)g_deathStarSuperlaserRegions[regionIdx].beamStartY;
					float deltaZ = (float)g_objectTable[targetObjIdx].world_z -
								   (float)g_deathStarSuperlaserRegions[regionIdx].beamStartZ;
					float distance;
					float inverseDistance;
					float directionX;
					float directionY;
					float directionZ;

					distance = (float)sqrt(deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ);
					g_deathStarSuperlaserRegions[regionIdx].remainingDistance = distance;
					inverseDistance = (float)(1.0 / distance);
					directionX = inverseDistance * deltaX;
					directionY = inverseDistance * deltaY;
					directionZ = inverseDistance * deltaZ;
					g_objectTable[g_deathStarSuperlaserRegions[regionIdx].laserObjIdx].world_x =
						(int)(directionX * travelFraction *
								  g_deathStarSuperlaserRegions[regionIdx].remainingDistance +
							  g_deathStarSuperlaserRegions[regionIdx].beamStartX);
					g_objectTable[g_deathStarSuperlaserRegions[regionIdx].laserObjIdx].world_y =
						(int)(directionY * g_deathStarSuperlaserRegions[regionIdx].remainingDistance *
								  travelFraction +
							  g_deathStarSuperlaserRegions[regionIdx].beamStartY);
					g_objectTable[g_deathStarSuperlaserRegions[regionIdx].laserObjIdx].world_z =
						(int)(directionZ * g_deathStarSuperlaserRegions[regionIdx].remainingDistance *
								  travelFraction +
							  g_deathStarSuperlaserRegions[regionIdx].beamStartZ);
					g_deathStarSuperlaserRegions[regionIdx].remainingDistance =
						(1.0f - travelFraction) * g_deathStarSuperlaserRegions[regionIdx].remainingDistance;
					g_deathStarSuperlaserRegions[regionIdx].beamSpriteRect->frame = 0;
				}

				// Sweep the beam segment against active craft for collateral damage.
				g_collisionSegmentStartWorldX =
					g_objectTable[g_deathStarSuperlaserRegions[regionIdx].laserObjIdx].world_x;
				g_collisionSegmentStartWorldY =
					g_objectTable[g_deathStarSuperlaserRegions[regionIdx].laserObjIdx].world_y;
				g_collisionSegmentStartWorldZ =
					g_objectTable[g_deathStarSuperlaserRegions[regionIdx].laserObjIdx].world_z;
				g_collisionProbeWorldX =
					g_objectTable[g_deathStarSuperlaserRegions[regionIdx].targetObjIdx].world_x;
				g_collisionProbeWorldY =
					g_objectTable[g_deathStarSuperlaserRegions[regionIdx].targetObjIdx].world_y;
				g_collisionProbeWorldZ =
					g_objectTable[g_deathStarSuperlaserRegions[regionIdx].targetObjIdx].world_z;
				for (objIdx = g_activeRegionObjectSlotStart; objIdx < g_activeRegionCraftObjectSlotEnd;
					 ++objIdx) {
					if (objIdx != g_deathStarSuperlaserRegions[regionIdx].targetObjIdx &&
						collide_CheckSweptModelCollision(g_deathStarSuperlaserRegions[regionIdx].laserObjIdx,
														 objIdx) > 0) {
						collide_damagecraft(objIdx, 0xFFFF,
											g_deathStarSuperlaserRegions[regionIdx].laserObjIdx, 0, 0);
					}
				}
			} else {
				// Warm-up: ramp the beam emitter sprite frame.
				float elapsedTime = (float)elapsed;
				float warmupTime = (float)warmupTicks;
				float warmupFraction = elapsedTime / warmupTime;
				uint16_t frameCount = g_objectTypes[488].frameCount - 2;

				if (warmupFraction < 0.5f) {
					g_deathStarSuperlaserRegions[regionIdx].beamSpriteRect->frame =
						(uint8_t)((warmupFraction + warmupFraction) * frameCount) + 1;
				} else {
					frameCount = g_objectTypes[488].frameCount;
					if (g_deathStarSuperlaserRegions[regionIdx].beamSpriteRect->frame == frameCount - 1) {
						g_deathStarSuperlaserRegions[regionIdx].beamSpriteRect->frame = (uint8_t)frameCount;
					} else {
						g_deathStarSuperlaserRegions[regionIdx].beamSpriteRect->frame =
							(uint8_t)(frameCount - 1);
					}
				}
			}
		} else if (g_deathStarSuperlaserRegions[regionIdx].alternateDelayPhase) {
			if (g_gameTime - g_deathStarSuperlaserRegions[regionIdx].shotStartGameTime >
				g_deathStarSuperlaserRegions[regionIdx].repeatShotDelayTicks) {
				DeathStar_SelectSuperlaserTarget(0xFFFF);
				g_deathStarSuperlaserRegions[regionIdx].shotActive = 1;
				g_deathStarSuperlaserRegions[regionIdx].shotStartGameTime = g_gameTime;
				g_deathStarSuperlaserRegions[regionIdx].beamLightActive = 0;
			}
		} else if (g_gameTime - g_deathStarSuperlaserRegions[regionIdx].shotStartGameTime >
				   g_deathStarSuperlaserRegions[regionIdx].firstShotDelayTicks) {
			DeathStar_SelectSuperlaserTarget(0xFFFF);
			g_deathStarSuperlaserRegions[regionIdx].shotActive = 1;
			g_deathStarSuperlaserRegions[regionIdx].shotStartGameTime = g_gameTime;
			g_deathStarSuperlaserRegions[regionIdx].alternateDelayPhase = 1;
			g_deathStarSuperlaserRegions[regionIdx].beamLightActive = 0;
		}
	}
}

// FUNCTION: XWA 0x50B6F0
int FlightInput_GetNextKey(void) {
	if (g_flightConfDirectInput) {
		return (int16_t)DInput_GetKey();
	}

	if (!g_keyReady) {
		return 0;
	}

	g_keyReady = 0;
	return g_lastKeyCode;
}

// FUNCTION: XWA 0x434570
uint16_t FlightInput_Read(int playerIdxOrSentinel) {
	uint16_t key;
	int axisX;
	int axisY;
#ifndef XWA_MODERN
	int throttleRaw;
#endif
	int axisR;
	int keyMods;
#ifdef XWA_MODERN
	int fromKeyboard;
#else
	int joystickButtons;
#endif

	if ((playerIdxOrSentinel == g_localPlayer || playerIdxOrSentinel == -2) && g_inHangarReady != 0 &&
		g_filmPlaybackMode == 0) {
		return 0;
	}

	if (playerIdxOrSentinel < 0) {
		axisX = 0;
		axisY = 0;
#ifndef XWA_MODERN
		throttleRaw = 0;
#endif
		axisR = 0;
		keyMods = 0;
#ifdef XWA_MODERN
		/* The keyboard bindings, the controllers and the mouse. They are read
		   before the input frame is packed, so films, replays and net lockstep
		   see the same input whatever device it came from. */
		XwaFlightControls_Sample(&axisX, &axisY, &axisR, &keyMods);
		fromKeyboard = 0;
#else
		if (g_joystickEnabled != 0) {
			joystickButtons = Joystick_PollRawAxesIfEnabled(&axisX, &axisY, &throttleRaw, &axisR, 0);
		}
#endif

		key = 0;
		if (g_injectedKeyCount != 0) {
			key = g_injectedKeyStack[g_injectedKeyCount - 1];
			--g_injectedKeyCount;
		}
#ifdef XWA_MODERN
		else if ((key = XwaFlightControls_ReadKey(&fromKeyboard)) != 0 && fromKeyboard) {
#else
		else if (FlightInput_HasKeyReady()) {
			key = (uint16_t)FlightInput_GetNextKey();
#endif
			if (g_consoleEnabled == 0 || g_players[g_localPlayer].hudEnabled == 0 ||
				g_players[g_localPlayer].viewState.externalCameraActive != 0 ||
				g_players[g_localPlayer].mfd.consolePageAvailable == 0 ||
				g_players[g_localPlayer].mfd.page[g_players[g_localPlayer].mfd.activeIndex] != 7) {
				key = Console_ApplyKeyMacro(key, g_localPlayer);
			}
		}

#ifdef XWA_MODERN
		/* A held controller look binding sends its key on every read, like the
		   original joystick hat. */
		if (key == 0) {
			key = XwaFlightControls_ReadLookKey();
		}
#else
		{
			int buttonBit;
			unsigned int buttonIdx;
			int keyModAlt2;
			int keyModAlt3;
			int hatMasks[4];
			int previousMask;
			unsigned int i;

			keyModAlt2 = 0;
			keyModAlt3 = 0;
			hatMasks[0] = 0;
			hatMasks[1] = 0;
			hatMasks[2] = 0;
			hatMasks[3] = 0;
			previousMask = g_controlMask;
			buttonBit = 1;

			for (buttonIdx = 0; buttonIdx < 20u; ++buttonIdx) {
				uint16_t buttonKey;

				buttonKey = g_gameConfig.joyButtons[buttonIdx];
				if (buttonKey != 0 && (buttonBit & joystickButtons) != 0) {
					switch (buttonKey) {
						case 156:
							keyModAlt2 = 1;
							break;
						case 157:
							keyModAlt3 = 1;
							break;
						case 180:
							hatMasks[0] = buttonBit;
							break;
						case 182:
							hatMasks[1] = buttonBit;
							break;
						case 184:
							hatMasks[2] = buttonBit;
							break;
						case 186:
							hatMasks[3] = buttonBit;
							break;
						default:
							break;
					}

					if ((previousMask & buttonBit) == 0) {
						if (key != 0) {
							joystickButtons &= ~buttonBit;
						} else {
							key = buttonKey;
						}
					}
				}

				buttonBit <<= 1;
			}

			g_controlMask = joystickButtons;
			for (i = 0; i < 4u; ++i) {
				if (hatMasks[i] != 0) {
					g_controlMask &= ~hatMasks[i];
				}
			}
			keyMods = keyModAlt2 + 2 * keyModAlt3;
		}

		if (key == 0) {
			int targetThrottle;

			targetThrottle = (int)(int8_t)throttleRaw + 128;
			if (g_throttleSmoothed == -1) {
				g_throttleSmoothed = targetThrottle;
			} else {
				int previousThrottle;
				int previousBucket;
				int throttleBucket;

				previousThrottle = g_throttleSmoothed;
				g_throttleSmoothed += (targetThrottle - g_throttleSmoothed) / 4;
				previousBucket = (previousThrottle + 8) / 16;
				throttleBucket = (g_throttleSmoothed + 8) / 16;
				if (previousBucket != throttleBucket) {
					if (throttleBucket < 0) {
						throttleBucket = 0;
					}
					if (throttleBucket > 16) {
						throttleBucket = 16;
					}
					key = g_throttleKeyTable[16 - throttleBucket];
				}
			}
		}
#endif

		g_ctrlAxisR = (int16_t)axisR;
		g_ctrlAxisX = (int16_t)axisX;
		g_actionKey = key;
		g_ctrlAxisY = (int16_t)axisY;
		g_keyMods = (uint16_t)keyMods;

#ifdef XWA_MODERN
		/* The roll actions force the roll axis, keypad 1 and 3 by default. */
		if (XwaFlightControls_RollHeld(XWA_INPUT_ROLL_LEFT)) {
			if (!XwaFlightControls_RollHeld(XWA_INPUT_ROLL_RIGHT)) {
				g_ctrlAxisR = -127;
			}
		}
		if (XwaFlightControls_RollHeld(XWA_INPUT_ROLL_RIGHT) &&
			!XwaFlightControls_RollHeld(XWA_INPUT_ROLL_LEFT)) {
			g_ctrlAxisR = 127;
		}
#else
		if (g_dinputKeyboardState[0x4f] != 0) {
			if (g_dinputKeyboardState[0x51] == 0) {
				g_ctrlAxisR = -127;
			}
		}
		if (g_dinputKeyboardState[0x51] != 0 && g_dinputKeyboardState[0x4f] == 0) {
			g_ctrlAxisR = 127;
		}
#endif

		return key;
	} else {
		FlightInputFrameRecord* replayInput;

		replayInput = &g_replayInputs[playerIdxOrSentinel];
		key = replayInput->key;
		g_ctrlAxisX = replayInput->axisX;
		g_ctrlAxisY = replayInput->axisY;
		g_ctrlAxisR = replayInput->axisR;
		g_actionKey = key;
		g_keyMods = (uint16_t)(replayInput->keyMods & 3u);
		return key;
	}
}

// FUNCTION: XWA 0x4F53A0
void Flight_FreeWorldStateBuffers(void) {
	Memory_FreeHandle("WORLDSTATEDATA", g_worldStateHandle);
	g_worldStateHandle = 0;
	g_worldStateBuffer = NULL;
	Memory_FreeHandle("DUPWORLDSTATEDATA", g_worldStateDupHandle);
	g_worldStateDupHandle = 0;
	g_worldStateDupBuffer = NULL;
}

// FUNCTION: XWA 0x4F52A0
void Flight_AllocWorldStateBuffers(void) {
	size_t bufferSize;
	size_t craftDataSize;
	unsigned int baseSize;

	baseSize =
		41u * g_regionObjectSlotEnd + 229u * g_regionMainObjectSlotsTotal +
		10u * (g_projectileObjectSlotsTotal + 402u * (uint32_t)(int16_t)g_missionHeader.numFlightGroups) +
		114u * g_mobileObjectCharDataCount;
	craftDataSize = 1017u * g_craftObjectSlotsTotal;
	bufferSize = baseSize + craftDataSize + 20778u;
	if (g_provingGroundsModeActive != 0) {
		bufferSize += 3964u;
	} else {
		bufferSize = craftDataSize + baseSize + 20778u;
	}
	GameRand_GetPrimarySeed();
	bufferSize += 3023u * (uint32_t)g_flightPlayerCount + 22086u;
#ifdef XWA_MODERN
	bufferSize += XwaWorldState_ExtensionCapacity();
#endif

	g_worldStateHandle = Memory_AllocHandle("WORLDSTATEDATA", bufferSize);
#ifdef XWA_MODERN
	g_xwaWorldStateBufferCapacity = bufferSize;
#endif
	if (g_worldStateHandle == 0) {
		FeDiskIo_FatalError(0);
	}
	g_worldStateBuffer = (uint8_t*)Memory_LockHandle(g_worldStateHandle);

	g_worldStateDupHandle = Memory_AllocHandle("DUPWORLDSTATEDATA", bufferSize);
	if (g_worldStateDupHandle == 0) {
		FeDiskIo_FatalError(0);
	}
	g_worldStateDupBuffer = (uint8_t*)Memory_LockHandle(g_worldStateDupHandle);
}

// FUNCTION: XWA 0x4F5280
uint8_t* Flight_GetDuplicateWorldStateBuffer(void) { return g_worldStateDupBuffer; }

// FUNCTION: XWA 0x4F5290
int Flight_GetSerializedWorldStateSize(void) { return worldStateSize; }

// FUNCTION: XWA 0x4F60E0
int Flight_ComputeWorldStateResyncSegmentSize(int size) { return size / 124; }

// FUNCTION: XWA 0x4F6100
int Flight_BuildWorldStateResyncSegmentChecksums(int* outChecksums, uint8_t* worldState, int worldStateSize) {
	int segmentSize;
	int segmentCount;

	segmentSize = worldStateSize / 124;
	if (segmentSize == 0) {
		segmentSize = worldStateSize;
	}

	segmentCount = 125;
	do {
		uint32_t checksum;
		int bytesInSegment;

		checksum = 0;
		if (segmentSize > 0) {
			bytesInSegment = segmentSize;
			do {
				if (worldStateSize != 0) {
					checksum = (uint32_t)(checksum + *worldState++);
#ifdef XWA_MODERN
					checksum = (checksum << 1) + (checksum >> 31);
#else
					checksum = _rotl(checksum, 1);
#endif
					--worldStateSize;
				}
				--bytesInSegment;
			} while (bytesInSegment != 0);
		}

		*outChecksums++ = (int)checksum;
		--segmentCount;
	} while (segmentCount != 0);

	return 125;
}

#pragma pack(push, 1)
typedef struct FlightWorldStatePresenceObjectRecord {
	uint8_t bytesBeforeMobj[0x23];
	uint32_t mobj;
} FlightWorldStatePresenceObjectRecord;

typedef struct FlightWorldStatePresenceMobileObject {
	uint8_t bytesBeforeWarheadGuidance[0xd9];
	uint32_t pWarheadGuidance;
	uint32_t pCraft;
	uint32_t pCharData;
} FlightWorldStatePresenceMobileObject;
#pragma pack(pop)

typedef char
	flight_world_state_presence_object_record_size[(sizeof(FlightWorldStatePresenceObjectRecord) == 39) ? 1
																										: -1];
typedef char flight_world_state_presence_mobile_object_size
	[(sizeof(FlightWorldStatePresenceMobileObject) == 229) ? 1 : -1];
typedef char xwa_flight_presence_object_mobj_offset
	[(offsetof(FlightWorldStatePresenceObjectRecord, mobj) == 0x23) ? 1 : -1];
typedef char xwa_flight_presence_mobile_warhead_offset
	[(offsetof(FlightWorldStatePresenceMobileObject, pWarheadGuidance) == 0xd9) ? 1 : -1];
typedef char xwa_flight_presence_mobile_craft_offset
	[(offsetof(FlightWorldStatePresenceMobileObject, pCraft) == 0xdd) ? 1 : -1];
typedef char xwa_flight_presence_mobile_char_data_offset
	[(offsetof(FlightWorldStatePresenceMobileObject, pCharData) == 0xe1) ? 1 : -1];

// FUNCTION: XWA 0x4F6170
int Flight_BuildWorldStateObjectPresenceMap(uint8_t* outMap, uint8_t* worldState) {
	uint8_t* outStart;
	uint32_t slot;
	int zeroRun;

	outStart = outMap;
	*(uint32_t*)outMap = g_regionObjectSlotEnd;
	outMap += sizeof(g_regionObjectSlotEnd);
	zeroRun = 0;

	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		int objectSignature;
		uint8_t presence;

		presence = 0;
		objectSignature = *(uint16_t*)worldState;
		worldState += sizeof(uint16_t);

		if (objectSignature != 0) {
			FlightWorldStatePresenceObjectRecord* objectRecord;

			objectRecord = (FlightWorldStatePresenceObjectRecord*)worldState;
			worldState += sizeof(FlightSerializedObjectRecord);
			presence = 0x01;

			if (objectRecord->mobj != 0) {
				FlightWorldStatePresenceMobileObject* mobileObject;

				mobileObject = (FlightWorldStatePresenceMobileObject*)worldState;
				worldState += sizeof(FlightSerializedMobileObject);
				presence = 0x03;

				if (mobileObject->pCraft != 0) {
					presence |= 0x04;
					worldState += sizeof(FlightSerializedCraftData);
				}

				if (mobileObject->pWarheadGuidance != 0) {
					presence |= 0x08;
					worldState += sizeof(FlightSerializedWarheadGuidanceState);
				}

				if (mobileObject->pCharData != 0) {
					presence |= 0x10;
					worldState += sizeof(FlightSerializedMobileObjectCharData);
				}
			}
		}

		if (!presence) {
			++zeroRun;
			if (zeroRun >= 126) {
				zeroRun |= 0x80;
				*outMap++ = (uint8_t)zeroRun;
				zeroRun = 0;
			}
		} else {
			if (zeroRun != 0) {
				zeroRun |= 0x80;
				*outMap++ = (uint8_t)zeroRun;
				zeroRun = 0;
			}
			*outMap++ = presence;
		}
	}

	if (zeroRun != 0) {
		zeroRun |= 0x80;
		*outMap++ = (uint8_t)zeroRun;
	}

	return (int)(outMap - outStart);
}

// FUNCTION: XWA 0x4F6240
int Flight_ApplyWorldStateObjectPresenceMap(const uint8_t* presenceMap) {
	uint8_t* cursor;
	uint8_t* end;
	int mapSlotLimit;
	int zeroRunRemaining;
	uint32_t slot;
	enum {
		FLIGHT_WORLDSTATE_HAS_OBJECT = 0x01,
		FLIGHT_WORLDSTATE_HAS_MOBILE = 0x02,
		FLIGHT_WORLDSTATE_HAS_CRAFT = 0x04,
		FLIGHT_WORLDSTATE_HAS_WARHEAD = 0x08,
		FLIGHT_WORLDSTATE_HAS_CHAR_DATA = 0x10,
		FLIGHT_WORLDSTATE_OBJECT_MOBJ_OFFSET = 0x23,
		FLIGHT_WORLDSTATE_MOBILE_WARHEAD_OFFSET = 0xd9,
		FLIGHT_WORLDSTATE_MOBILE_CRAFT_OFFSET = 0xdd,
		FLIGHT_WORLDSTATE_MOBILE_CHAR_DATA_OFFSET = 0xe1
	};

	cursor = g_worldStateDupBuffer;
	end = cursor + worldStateSize;
	mapSlotLimit = *(const int*)presenceMap;
	presenceMap += sizeof(mapSlotLimit);
	zeroRunRemaining = 0;

	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		uint8_t presence;
		int objectSignature;

		if (zeroRunRemaining != 0) {
			--zeroRunRemaining;
			presence = 0;
		} else {
			if ((int)slot >= mapSlotLimit) {
				break;
			}

			presence = *presenceMap++;
			if ((presence & 0x80u) != 0) {
				zeroRunRemaining = presence & 0x7f;
				presence = 0;
				--zeroRunRemaining;
			}
		}

		objectSignature = *(uint16_t*)cursor;
		cursor += sizeof(uint16_t);
		if (objectSignature != 0) {
			if ((presence & FLIGHT_WORLDSTATE_HAS_OBJECT) != 0) {
				uint8_t* objectRecord;

				objectRecord = cursor;
				cursor += sizeof(FlightSerializedObjectRecord);
				if (*(uint32_t*)&objectRecord[FLIGHT_WORLDSTATE_OBJECT_MOBJ_OFFSET] != 0) {
					if ((presence & FLIGHT_WORLDSTATE_HAS_MOBILE) != 0) {
						uint8_t* mobileObject;

						mobileObject = cursor;
						cursor += sizeof(FlightSerializedMobileObject);

						if (*(uint32_t*)&mobileObject[FLIGHT_WORLDSTATE_MOBILE_CRAFT_OFFSET] != 0) {
							if ((presence & FLIGHT_WORLDSTATE_HAS_CRAFT) != 0) {
								cursor += sizeof(FlightSerializedCraftData);
							} else {
								uint8_t* blockStart;

								blockStart = cursor;
								cursor += sizeof(FlightSerializedCraftData);
								memmove(blockStart, cursor, (size_t)(end - cursor));
								cursor = blockStart;
								end -= sizeof(FlightSerializedCraftData);
							}
						} else if ((presence & FLIGHT_WORLDSTATE_HAS_CRAFT) != 0) {
							uint8_t* blockStart;

							blockStart = cursor;
							cursor += sizeof(FlightSerializedCraftData);
							memmove(cursor, blockStart, (size_t)(end - blockStart));
							memset(blockStart, 0, (size_t)(cursor - blockStart));
							end += sizeof(FlightSerializedCraftData);
						}

						if (*(uint32_t*)&mobileObject[FLIGHT_WORLDSTATE_MOBILE_WARHEAD_OFFSET] != 0) {
							if ((presence & FLIGHT_WORLDSTATE_HAS_WARHEAD) != 0) {
								cursor += sizeof(FlightSerializedWarheadGuidanceState);
							} else {
								uint8_t* blockStart;

								blockStart = cursor;
								cursor += sizeof(FlightSerializedWarheadGuidanceState);
								memmove(blockStart, cursor, (size_t)(end - cursor));
								cursor = blockStart;
								end -= sizeof(FlightSerializedWarheadGuidanceState);
							}
						} else if ((presence & FLIGHT_WORLDSTATE_HAS_WARHEAD) != 0) {
							uint8_t* blockStart;

							blockStart = cursor;
							cursor += sizeof(FlightSerializedWarheadGuidanceState);
							memmove(cursor, blockStart, (size_t)(end - blockStart));
							memset(blockStart, 0, (size_t)(cursor - blockStart));
							end += sizeof(FlightSerializedWarheadGuidanceState);
						}

						if (*(uint32_t*)&mobileObject[FLIGHT_WORLDSTATE_MOBILE_CHAR_DATA_OFFSET] != 0) {
							if ((presence & FLIGHT_WORLDSTATE_HAS_CHAR_DATA) != 0) {
								cursor += sizeof(FlightSerializedMobileObjectCharData);
							} else {
								uint8_t* blockStart;

								blockStart = cursor;
								cursor += sizeof(FlightSerializedMobileObjectCharData);
								memmove(blockStart, cursor, (size_t)(end - cursor));
								cursor = blockStart;
								end -= sizeof(FlightSerializedMobileObjectCharData);
							}
						} else if ((presence & FLIGHT_WORLDSTATE_HAS_CHAR_DATA) != 0) {
							uint8_t* blockStart;

							blockStart = cursor;
							cursor += sizeof(FlightSerializedMobileObjectCharData);
							memmove(cursor, blockStart, (size_t)(end - blockStart));
							memset(blockStart, 0, (size_t)(cursor - blockStart));
							end += sizeof(FlightSerializedMobileObjectCharData);
						}
					} else {
						uint8_t* blockStart;

						blockStart = cursor;
						cursor += sizeof(FlightSerializedMobileObject);
						memmove(blockStart, cursor, (size_t)(end - cursor));
						end -= sizeof(FlightSerializedMobileObject);
						cursor = blockStart;
					}
				} else if ((presence & FLIGHT_WORLDSTATE_HAS_MOBILE) != 0) {
					uint8_t* blockStart;

					blockStart = cursor;
					cursor += sizeof(FlightSerializedMobileObject);
					memmove(cursor, blockStart, (size_t)(end - blockStart));
					memset(blockStart, 0, (size_t)(cursor - blockStart));
					end += sizeof(FlightSerializedMobileObject);
				}
			} else {
				uint8_t* blockStart;

				blockStart = cursor;
				cursor += sizeof(FlightSerializedObjectRecord);
				memmove(blockStart, cursor, (size_t)(end - cursor));
				end -= sizeof(FlightSerializedObjectRecord);
				cursor = blockStart;
			}
		} else if ((presence & FLIGHT_WORLDSTATE_HAS_OBJECT) != 0) {
			uint8_t* blockStart;

			blockStart = cursor;
			cursor += sizeof(FlightSerializedObjectRecord);
			memmove(cursor, blockStart, (size_t)(end - blockStart));
			memset(blockStart, 0, (size_t)(cursor - blockStart));
			end += sizeof(FlightSerializedObjectRecord);
		}
	}

	worldStateSize = (int)(end - g_worldStateDupBuffer);
	return (int)(intptr_t)g_worldStateDupBuffer;
}

// FUNCTION: XWA 0x4F53F0
int Flight_SaveWorldState(void) {
#ifndef XWA_MODERN
	uint8_t* cursor;
	uint8_t* tailCursor;
	uint32_t slot;
	uint16_t randSeed;

	cursor = g_worldStateBuffer;
	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		*(uint16_t*)cursor = (uint16_t)g_objectTable[slot].objectType;
		cursor += sizeof(uint16_t);

		if (g_objectTable[slot].objectType != OBJ_None) {
			uint16_t recordFlags;

			recordFlags = g_objectTypes[(uint16_t)g_objectTable[slot].objectType].recordFlags;
			if (g_objectTable[slot].mobj != NULL) {
				g_objectTable[slot].mobj =
					(MobileObject*)((uint8_t*)g_objectTable[slot].mobj - (uintptr_t)g_mobileObjectPoolBase);
				g_objectTable[slot].mobj = (MobileObject*)((uint8_t*)g_objectTable[slot].mobj + 1u);
			}

			memcpy(cursor, &g_objectTable[slot], sizeof(FlightSerializedObjectRecord));
			cursor += sizeof(FlightSerializedObjectRecord);

			if (g_objectTable[slot].mobj != NULL) {
				g_objectTable[slot].mobj = (MobileObject*)((uint8_t*)g_objectTable[slot].mobj - 1u);
				g_objectTable[slot].mobj =
					(MobileObject*)((uint8_t*)g_objectTable[slot].mobj + (uintptr_t)g_mobileObjectPoolBase);
			}

			if (g_objectTable[slot].mobj != NULL) {
				if (g_objectTable[slot].mobj->pCraft != NULL) {
					g_objectTable[slot].mobj->pCraft =
						(CraftData*)((uint8_t*)g_objectTable[slot].mobj->pCraft -
									 (uintptr_t)g_craftDataPoolBase);
					g_objectTable[slot].mobj->pCraft =
						(CraftData*)((uint8_t*)g_objectTable[slot].mobj->pCraft + 1u);
				}
				if (g_objectTable[slot].mobj->pWarheadGuidance != NULL) {
					g_objectTable[slot].mobj->pWarheadGuidance =
						(WarheadGuidanceState*)((uint8_t*)g_objectTable[slot].mobj->pWarheadGuidance -
												(uintptr_t)g_warheadGuidancePoolBase);
					g_objectTable[slot].mobj->pWarheadGuidance =
						(WarheadGuidanceState*)((uint8_t*)g_objectTable[slot].mobj->pWarheadGuidance + 1u);
				}
				if (g_objectTable[slot].mobj->pCharData != NULL) {
					g_objectTable[slot].mobj->pCharData =
						(MobileObjectCharData*)((uint8_t*)g_objectTable[slot].mobj->pCharData -
												(uintptr_t)g_mobileObjectCharDataPool);
					g_objectTable[slot].mobj->pCharData =
						(MobileObjectCharData*)((uint8_t*)g_objectTable[slot].mobj->pCharData + 1u);
				}

				memcpy(cursor, g_objectTable[slot].mobj, sizeof(FlightSerializedMobileObject));
				cursor += sizeof(FlightSerializedMobileObject);

				if (g_objectTable[slot].mobj->pCraft != NULL) {
					g_objectTable[slot].mobj->pCraft =
						(CraftData*)((uint8_t*)g_objectTable[slot].mobj->pCraft - 1u);
					g_objectTable[slot].mobj->pCraft =
						(CraftData*)((uint8_t*)g_objectTable[slot].mobj->pCraft +
									 (uintptr_t)g_craftDataPoolBase);
				}
				if (g_objectTable[slot].mobj->pWarheadGuidance != NULL) {
					g_objectTable[slot].mobj->pWarheadGuidance =
						(WarheadGuidanceState*)((uint8_t*)g_objectTable[slot].mobj->pWarheadGuidance - 1u);
					g_objectTable[slot].mobj->pWarheadGuidance =
						(WarheadGuidanceState*)((uint8_t*)g_objectTable[slot].mobj->pWarheadGuidance +
												(uintptr_t)g_warheadGuidancePoolBase);
				}
				if (g_objectTable[slot].mobj->pCharData != NULL) {
					g_objectTable[slot].mobj->pCharData =
						(MobileObjectCharData*)((uint8_t*)g_objectTable[slot].mobj->pCharData - 1u);
					g_objectTable[slot].mobj->pCharData =
						(MobileObjectCharData*)((uint8_t*)g_objectTable[slot].mobj->pCharData +
												(uintptr_t)g_mobileObjectCharDataPool);
				}

				if ((recordFlags & 4u) == 0 && g_objectTable[slot].mobj->pCraft != NULL) {
					if (g_objectTable[slot].mobj->pCraft->effectiveAiObjectLink != NULL) {
						g_objectTable[slot].mobj->pCraft->effectiveAiObjectLink =
							(ObjectRecord*)((uint8_t*)g_objectTable[slot]
												.mobj->pCraft->effectiveAiObjectLink -
											(uintptr_t)g_objectTable);
						g_objectTable[slot].mobj->pCraft->effectiveAiObjectLink =
							(ObjectRecord*)((uint8_t*)g_objectTable[slot]
												.mobj->pCraft->effectiveAiObjectLink +
											1u);
					}

					memcpy(cursor, g_objectTable[slot].mobj->pCraft, sizeof(FlightSerializedCraftData));
					cursor += sizeof(FlightSerializedCraftData);

					if (g_objectTable[slot].mobj->pCraft->effectiveAiObjectLink != NULL) {
						g_objectTable[slot].mobj->pCraft->effectiveAiObjectLink =
							(ObjectRecord*)((uint8_t*)g_objectTable[slot]
												.mobj->pCraft->effectiveAiObjectLink -
											1u);
						g_objectTable[slot].mobj->pCraft->effectiveAiObjectLink =
							(ObjectRecord*)((uint8_t*)g_objectTable[slot]
												.mobj->pCraft->effectiveAiObjectLink +
											(uintptr_t)g_objectTable);
					}
				}

				if (g_objectTable[slot].mobj->pWarheadGuidance != NULL) {
					memcpy(cursor, g_objectTable[slot].mobj->pWarheadGuidance,
						   sizeof(FlightSerializedWarheadGuidanceState));
					cursor += sizeof(FlightSerializedWarheadGuidanceState);
				}

				if (g_objectTable[slot].mobj->pCharData != NULL) {
					memcpy(cursor, g_objectTable[slot].mobj->pCharData,
						   sizeof(FlightSerializedMobileObjectCharData));
					cursor += sizeof(FlightSerializedMobileObjectCharData);
				}
			}
		}
	}

	memcpy(cursor, g_missionFgStats, 370u * (uint32_t)(int16_t)g_missionHeader.numFlightGroups);
	tailCursor = cursor + 370u * (uint32_t)(int16_t)g_missionHeader.numFlightGroups;

	memcpy(tailCursor, &g_missionFormatVersion, sizeof(FlightSerializedMissionStateBlock));
	tailCursor += sizeof(FlightSerializedMissionStateBlock);

	if (g_provingGroundsModeActive != 0) {
		memcpy(tailCursor, &g_yardContext, sizeof(g_yardContext));
		tailCursor += sizeof(g_yardContext);
	}

	memcpy(tailCursor, g_flightGlobalCountdownTimers, sizeof(g_flightGlobalCountdownTimers));
	tailCursor += sizeof(g_flightGlobalCountdownTimers);

	memcpy(tailCursor, &g_flightPlayerCount, sizeof(g_flightPlayerCount));
	tailCursor += sizeof(g_flightPlayerCount);
	memcpy(tailCursor, &g_craftObjectSlotsTotal, sizeof(g_craftObjectSlotsTotal));
	tailCursor += sizeof(g_craftObjectSlotsTotal);
	memcpy(tailCursor, &g_mobileObjectCharDataCount, sizeof(g_mobileObjectCharDataCount));
	tailCursor += sizeof(g_mobileObjectCharDataCount);
	memcpy(tailCursor, &g_projectileObjectSlotsTotal, sizeof(g_projectileObjectSlotsTotal));
	tailCursor += sizeof(g_projectileObjectSlotsTotal);
	memcpy(tailCursor, &g_debrisObjectSlotsTotal, sizeof(g_debrisObjectSlotsTotal));
	tailCursor += sizeof(g_debrisObjectSlotsTotal);
	memcpy(tailCursor, &g_explosionObjectSlotsTotal, sizeof(g_explosionObjectSlotsTotal));
	tailCursor += sizeof(g_explosionObjectSlotsTotal);
	memcpy(tailCursor, &g_localDebrisObjectSlotsTotal, sizeof(g_localDebrisObjectSlotsTotal));
	tailCursor += sizeof(g_localDebrisObjectSlotsTotal);
	memcpy(tailCursor, &g_regionMainObjectSlotsTotal, sizeof(g_regionMainObjectSlotsTotal));
	tailCursor += sizeof(g_regionMainObjectSlotsTotal);
	memcpy(tailCursor, &g_regionStaticObjectSlotsTotal, sizeof(g_regionStaticObjectSlotsTotal));
	tailCursor += sizeof(g_regionStaticObjectSlotsTotal);

	memcpy(tailCursor, g_planTable, sizeof(g_planTable));
	tailCursor += sizeof(g_planTable);
	memcpy(tailCursor, &g_planCount, sizeof(g_planCount));
	tailCursor += sizeof(g_planCount);
	memcpy(tailCursor, &g_unusedWorldStateSerializedDword, sizeof(g_unusedWorldStateSerializedDword));
	tailCursor += sizeof(g_unusedWorldStateSerializedDword);
	memcpy(tailCursor, g_builtinPlanIdByNameIndex, PAI_BUILTIN_PLAN_ID_CACHE_COUNT);
	tailCursor += PAI_BUILTIN_PLAN_ID_CACHE_COUNT;

	randSeed = GameRand_GetPrimarySeed();
	*(uint16_t*)tailCursor = randSeed;
	tailCursor += sizeof(randSeed);
	memcpy(tailCursor, g_players, 3023u * (uint32_t)g_flightPlayerCount);

	{
		int* serializedSize;

		serializedSize = &g_worldStateSize;
		*serializedSize = 3023 * g_flightPlayerCount - (intptr_t)g_worldStateBuffer;
		*serializedSize += (intptr_t)tailCursor;
		return *serializedSize;
	}
#else
	return XwaWorldState_Save();
#endif
}

// FUNCTION: XWA 0x4F5C10
int Flight_ChecksumWorldState(int expectedChecksum, int serverTicks) {
	uint8_t* cursor;
	uint8_t* segmentStart;
	int segmentThreshold;
	int segmentIndex;
	uint32_t sectionChecksum;
	uint32_t totalChecksum;
	uint32_t calculatedChecksum;
	uint32_t slot;
	uint32_t byteCount;
	uint16_t randSeed;
	int finalSegmentSize;

	segmentThreshold = g_worldStateSize >> 4;
	cursor = g_worldStateBuffer;
	totalChecksum = 0;
	segmentStart = g_worldStateBuffer;
	segmentIndex = 0;
	sectionChecksum = 0;

	DebugPrintfChannel(0x20000, "ChecksumServerWorld at serverticks %ld.\n", (long)g_serverTickTime);

	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		uint32_t objectType;

#ifndef XWA_MODERN
		objectType = *(uint16_t*)cursor;
#else
		{
			uint16_t serializedObjectType;

			memcpy(&serializedObjectType, cursor, sizeof(serializedObjectType));
			objectType = serializedObjectType;
		}
#endif
		cursor += sizeof(uint16_t);
		if (objectType != OBJ_None) {
			uint8_t* serializedObj;
			uint8_t* serializedMobj;
			uint32_t encodedMobj;
			uint16_t recordFlags;

			recordFlags = g_objectTypes[(uint16_t)g_objectTable[slot].objectType].recordFlags;
			serializedObj = cursor;
			byteCount = 35;
			do {
				sectionChecksum += *cursor++;
			} while (--byteCount != 0);
#ifndef XWA_MODERN
			encodedMobj = *(uint32_t*)&serializedObj[35];
#else
			encodedMobj = Aeron_ReadU32Le(&serializedObj[35]);
#endif
			cursor += 4;

			if (encodedMobj != 0) {
				uint32_t encodedGuidance;
				uint32_t encodedCraft;
				uint32_t encodedCharData;

				serializedMobj = cursor;
				byteCount = 191;
				do {
					sectionChecksum += *cursor++;
				} while (--byteCount != 0);
				cursor += 38;

				if ((recordFlags & 4u) == 0) {
#ifndef XWA_MODERN
					encodedCraft = *(uint32_t*)&serializedMobj[221];
#else
					encodedCraft = Aeron_ReadU32Le(&serializedMobj[221]);
#endif
					if (encodedCraft != 0) {
						byteCount = 985;
						do {
							sectionChecksum += *cursor++;
						} while (--byteCount != 0);
						cursor += 32;
					}
				}
#ifndef XWA_MODERN
				encodedGuidance = *(uint32_t*)&serializedMobj[217];
#else
				encodedGuidance = Aeron_ReadU32Le(&serializedMobj[217]);
#endif
				if (encodedGuidance != 0) {
					byteCount = 10;
					do {
						sectionChecksum += *cursor++;
					} while (--byteCount != 0);
				}
#ifndef XWA_MODERN
				encodedCharData = *(uint32_t*)&serializedMobj[225];
#else
				encodedCharData = Aeron_ReadU32Le(&serializedMobj[225]);
#endif
				if (encodedCharData != 0) {
					byteCount = 114;
					do {
						sectionChecksum += *cursor++;
					} while (--byteCount != 0);
				}
			}

			DebugPrintfChannel(0x20000, "Checksum %d summed object %d to %lx.\n", segmentIndex, (int)slot,
							   (unsigned long)sectionChecksum);
		}

		if ((int)(cursor - segmentStart) > segmentThreshold) {
			peerChecksum[segmentIndex] = (uint32_t)(cursor - segmentStart);
			g_worldChecksum[segmentIndex++] = sectionChecksum;
			totalChecksum += sectionChecksum;
			segmentStart = cursor;
			sectionChecksum = 0;
		}
	}

	byteCount = 370u * (uint32_t)(int16_t)g_missionHeader.numFlightGroups;
	if ((int)byteCount > 0) {
		do {
			sectionChecksum += *cursor++;
		} while (--byteCount != 0);
	}
	if ((int)(cursor - segmentStart) > segmentThreshold) {
		peerChecksum[segmentIndex] = (uint32_t)(cursor - segmentStart);
		DebugPrintfChannel(0x20000, "Checksum A %d summed to %lx.\n", segmentIndex,
						   (unsigned long)sectionChecksum);
		g_worldChecksum[segmentIndex++] = sectionChecksum;
		totalChecksum += sectionChecksum;
		segmentStart = cursor;
		sectionChecksum = 0;
	}

	byteCount = 0x2D32u;
	do {
		sectionChecksum += *cursor++;
	} while (--byteCount != 0);
	if ((int)(cursor - segmentStart) > segmentThreshold) {
		peerChecksum[segmentIndex] = (uint32_t)(cursor - segmentStart);
		DebugPrintfChannel(0x20000, "Checksum C %d summed to %lx.\n", segmentIndex,
						   (unsigned long)sectionChecksum);
		g_worldChecksum[segmentIndex++] = sectionChecksum;
		totalChecksum += sectionChecksum;
		segmentStart = cursor;
		sectionChecksum = 0;
	}

	if (g_provingGroundsModeActive != 0) {
		byteCount = sizeof(g_yardContext);
		do {
			sectionChecksum += *cursor++;
		} while (--byteCount != 0);
		if ((int)(cursor - segmentStart) > segmentThreshold) {
			peerChecksum[segmentIndex] = (uint32_t)(cursor - segmentStart);
			DebugPrintfChannel(0x20000, "Checksum Y %d summed to %lx.\n", segmentIndex,
							   (unsigned long)sectionChecksum);
			g_worldChecksum[segmentIndex++] = sectionChecksum;
			totalChecksum += sectionChecksum;
			segmentStart = cursor;
			sectionChecksum = 0;
		}
	}

	byteCount = 24;
	do {
		sectionChecksum += *cursor++;
	} while (--byteCount != 0);
	if ((int)(cursor - segmentStart) > segmentThreshold) {
		peerChecksum[segmentIndex] = (uint32_t)(cursor - segmentStart);
		DebugPrintfChannel(0x20000, "Checksum D %d summed to %lx.\n", segmentIndex,
						   (unsigned long)sectionChecksum);
		g_worldChecksum[segmentIndex++] = sectionChecksum;
		totalChecksum += sectionChecksum;
		segmentStart = cursor;
		sectionChecksum = 0;
	} else {
		DebugPrintfChannel(0x20000, "Checksum D %d didn't sum to %lx.\n", segmentIndex,
						   (unsigned long)sectionChecksum);
	}

	byteCount = 4;
	do {
		sectionChecksum += *cursor++;
	} while (--byteCount != 0);
	byteCount = 4;
	do {
		sectionChecksum += *cursor++;
	} while (--byteCount != 0);
	byteCount = 4;
	do {
		sectionChecksum += *cursor++;
	} while (--byteCount != 0);
	byteCount = 4;
	do {
		sectionChecksum += *cursor++;
	} while (--byteCount != 0);
	byteCount = 4;
	do {
		sectionChecksum += *cursor++;
	} while (--byteCount != 0);
	byteCount = 4;
	do {
		sectionChecksum += *cursor++;
	} while (--byteCount != 0);
	byteCount = 4;
	do {
		sectionChecksum += *cursor++;
	} while (--byteCount != 0);
	byteCount = 4;
	do {
		sectionChecksum += *cursor++;
	} while (--byteCount != 0);
	byteCount = 4;
	do {
		sectionChecksum += *cursor++;
	} while (--byteCount != 0);
	byteCount = 0x5500u;
	do {
		sectionChecksum += *cursor++;
	} while (--byteCount != 0);
	byteCount = 4;
	do {
		sectionChecksum += *cursor++;
	} while (--byteCount != 0);
	byteCount = 4;
	do {
		sectionChecksum += *cursor++;
	} while (--byteCount != 0);
	byteCount = 0x100u;
	do {
		sectionChecksum += *cursor++;
	} while (--byteCount != 0);
	if ((int)(cursor - segmentStart) > segmentThreshold) {
		peerChecksum[segmentIndex] = (uint32_t)(cursor - segmentStart);
		DebugPrintfChannel(0x20000, "Checksum E %d summed to %lx.\n", segmentIndex,
						   (unsigned long)sectionChecksum);
		g_worldChecksum[segmentIndex++] = sectionChecksum;
		totalChecksum += sectionChecksum;
		segmentStart = cursor;
		sectionChecksum = 0;
	}

	randSeed = GameRand_GetPrimarySeed();
	byteCount = 2;
	do {
		sectionChecksum += *cursor++;
	} while (--byteCount != 0);
	byteCount = 3023u * (uint32_t)g_flightPlayerCount;
	if ((int)byteCount > 0) {
		do {
			sectionChecksum += *cursor++;
		} while (--byteCount != 0);
	}
#ifdef XWA_MODERN
	/* The checksum also covers the world-state extension block, which follows
	   the players. */
	if (g_worldStateBuffer + g_worldStateSize > cursor) {
		byteCount = (uint32_t)(g_worldStateBuffer + g_worldStateSize - cursor);
		do {
			sectionChecksum += *cursor++;
		} while (--byteCount != 0);
	}
#endif

	DebugPrintfChannel(0x20000, "randomSeed set to %d.\n", randSeed);

	finalSegmentSize = (int)(cursor - segmentStart);
	if (finalSegmentSize > segmentThreshold) {
		peerChecksum[segmentIndex] = (uint32_t)finalSegmentSize;
		DebugPrintfChannel(0x20000, "Checksum F %d summed to %lx.\n", segmentIndex,
						   (unsigned long)sectionChecksum);
		g_worldChecksum[segmentIndex++] = sectionChecksum;
		calculatedChecksum = totalChecksum + sectionChecksum;
	} else {
		calculatedChecksum = totalChecksum;
	}

	if (segmentIndex < 16) {
		int clearIndex;
		uint32_t* peerChecksumClear;

		peerChecksumClear = &peerChecksum[segmentIndex];

		for (clearIndex = segmentIndex; clearIndex < 16; ++clearIndex) {
			g_worldChecksum[clearIndex] = 0;
		}
		for (clearIndex = 0; clearIndex < 16 - segmentIndex; ++clearIndex) {
			peerChecksumClear[clearIndex] = 0;
		}
	}

	DebugPrintfChannel(0x20000, "ChecksumServerWorld(%d,%lx) calculated %lx.\n", expectedChecksum,
					   (unsigned long)serverTicks, (unsigned long)calculatedChecksum);
	return (int)calculatedChecksum;
}

// FUNCTION: XWA 0x4F58A0
void Flight_RestoreWorldState(void) {
#ifndef XWA_MODERN
	uint8_t* cursor;
	uint32_t slot;
	uint32_t fgStatsSize;
	uint16_t randSeed;

	cursor = g_worldStateBuffer;
	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		g_objectTable[slot].objectType = *(uint16_t*)cursor;
		cursor += sizeof(uint16_t);
		if (g_objectTable[slot].objectType != OBJ_None) {
			uint8_t recordFlags;

			recordFlags = g_objectTypes[(uint16_t)g_objectTable[slot].objectType].recordFlags;
			memcpy(&g_objectTable[slot], cursor, sizeof(FlightSerializedObjectRecord));
			cursor += sizeof(FlightSerializedObjectRecord);

			if (g_objectTable[slot].mobj != NULL) {
				g_objectTable[slot].mobj = (MobileObject*)((uint8_t*)g_objectTable[slot].mobj - 1u);
				g_objectTable[slot].mobj =
					(MobileObject*)((uint8_t*)g_objectTable[slot].mobj + (uintptr_t)g_mobileObjectPoolBase);
			}
			if (g_objectTable[slot].mobj != NULL) {
				memcpy(g_objectTable[slot].mobj, cursor, sizeof(FlightSerializedMobileObject));
				cursor += sizeof(FlightSerializedMobileObject);

				if (g_objectTable[slot].mobj->pCraft != NULL) {
					g_objectTable[slot].mobj->pCraft =
						(CraftData*)((uint8_t*)g_objectTable[slot].mobj->pCraft - 1u);
					g_objectTable[slot].mobj->pCraft =
						(CraftData*)((uint8_t*)g_objectTable[slot].mobj->pCraft +
									 (uintptr_t)g_craftDataPoolBase);
				}
				if (g_objectTable[slot].mobj->pWarheadGuidance != NULL) {
					g_objectTable[slot].mobj->pWarheadGuidance =
						(WarheadGuidanceState*)((uint8_t*)g_objectTable[slot].mobj->pWarheadGuidance - 1u);
					g_objectTable[slot].mobj->pWarheadGuidance =
						(WarheadGuidanceState*)((uint8_t*)g_objectTable[slot].mobj->pWarheadGuidance +
												(uintptr_t)g_warheadGuidancePoolBase);
				}
				if (g_objectTable[slot].mobj->pCharData != NULL) {
					g_objectTable[slot].mobj->pCharData =
						(MobileObjectCharData*)((uint8_t*)g_objectTable[slot].mobj->pCharData - 1u);
					g_objectTable[slot].mobj->pCharData =
						(MobileObjectCharData*)((uint8_t*)g_objectTable[slot].mobj->pCharData +
												(uintptr_t)g_mobileObjectCharDataPool);
				}

				if ((recordFlags & 4u) == 0 && g_objectTable[slot].mobj->pCraft != NULL) {
					memcpy(g_objectTable[slot].mobj->pCraft, cursor, sizeof(FlightSerializedCraftData));
					cursor += sizeof(FlightSerializedCraftData);
					if (g_objectTable[slot].mobj->pCraft->effectiveAiObjectLink != NULL) {
						g_objectTable[slot].mobj->pCraft->effectiveAiObjectLink =
							(ObjectRecord*)((uint8_t*)g_objectTable[slot]
												.mobj->pCraft->effectiveAiObjectLink -
											1u);
						g_objectTable[slot].mobj->pCraft->effectiveAiObjectLink =
							(ObjectRecord*)((uint8_t*)g_objectTable[slot]
												.mobj->pCraft->effectiveAiObjectLink +
											(uintptr_t)g_objectTable);
					}
				}

				if (g_objectTable[slot].mobj->pWarheadGuidance != NULL) {
					memcpy(g_objectTable[slot].mobj->pWarheadGuidance, cursor,
						   sizeof(FlightSerializedWarheadGuidanceState));
					cursor += sizeof(FlightSerializedWarheadGuidanceState);
				}

				if (g_objectTable[slot].mobj->pCharData != NULL) {
					memcpy(g_objectTable[slot].mobj->pCharData, cursor,
						   sizeof(FlightSerializedMobileObjectCharData));
					cursor += sizeof(FlightSerializedMobileObjectCharData);
				}
			}
		} else if (g_objectTable[slot].objectSignature != 0) {
			Object_ClearSlotState((uint16_t)slot);
			g_objectTable[slot].objectSignature = 0;
		}
	}

	fgStatsSize = 370u * (uint32_t)(int16_t)g_missionHeader.numFlightGroups;
	memcpy(g_missionFgStats, cursor, fgStatsSize);
	cursor += fgStatsSize;

	memcpy(&g_missionFormatVersion, cursor, sizeof(FlightSerializedMissionStateBlock));
	cursor += sizeof(FlightSerializedMissionStateBlock);

	if (g_provingGroundsModeActive != 0) {
		memcpy(&g_yardContext, cursor, sizeof(g_yardContext));
		cursor += sizeof(g_yardContext);
	}

	memcpy(g_flightGlobalCountdownTimers, cursor, sizeof(g_flightGlobalCountdownTimers));
	cursor += sizeof(g_flightGlobalCountdownTimers);

	memcpy(&g_flightPlayerCount, cursor, sizeof(g_flightPlayerCount));
	cursor += sizeof(g_flightPlayerCount);
	memcpy(&g_craftObjectSlotsTotal, cursor, sizeof(g_craftObjectSlotsTotal));
	cursor += sizeof(g_craftObjectSlotsTotal);
	memcpy(&g_mobileObjectCharDataCount, cursor, sizeof(g_mobileObjectCharDataCount));
	cursor += sizeof(g_mobileObjectCharDataCount);
	memcpy(&g_projectileObjectSlotsTotal, cursor, sizeof(g_projectileObjectSlotsTotal));
	cursor += sizeof(g_projectileObjectSlotsTotal);
	memcpy(&g_debrisObjectSlotsTotal, cursor, sizeof(g_debrisObjectSlotsTotal));
	cursor += sizeof(g_debrisObjectSlotsTotal);
	memcpy(&g_explosionObjectSlotsTotal, cursor, sizeof(g_explosionObjectSlotsTotal));
	cursor += sizeof(g_explosionObjectSlotsTotal);
	memcpy(&g_localDebrisObjectSlotsTotal, cursor, sizeof(g_localDebrisObjectSlotsTotal));
	cursor += sizeof(g_localDebrisObjectSlotsTotal);
	memcpy(&g_regionMainObjectSlotsTotal, cursor, sizeof(g_regionMainObjectSlotsTotal));
	cursor += sizeof(g_regionMainObjectSlotsTotal);
	memcpy(&g_regionStaticObjectSlotsTotal, cursor, sizeof(g_regionStaticObjectSlotsTotal));
	cursor += sizeof(g_regionStaticObjectSlotsTotal);

	memcpy(g_planTable, cursor, sizeof(g_planTable));
	cursor += sizeof(g_planTable);
	memcpy(&g_planCount, cursor, sizeof(g_planCount));
	cursor += sizeof(g_planCount);
	memcpy(&g_unusedWorldStateSerializedDword, cursor, sizeof(g_unusedWorldStateSerializedDword));
	cursor += sizeof(g_unusedWorldStateSerializedDword);
	memcpy(g_builtinPlanIdByNameIndex, cursor, PAI_BUILTIN_PLAN_ID_CACHE_COUNT);
	cursor += PAI_BUILTIN_PLAN_ID_CACHE_COUNT;

	randSeed = *(uint16_t*)cursor;
	cursor += sizeof(randSeed);
	Math_SeedRandom(randSeed);
	memcpy(g_players, cursor, 3023u * (uint32_t)g_flightPlayerCount);
#else
	XwaWorldState_Restore();
#endif
}

#ifndef XWA_MODERN
// The original calls the two hyperspace speed functions here instead of inlining them. This function
// was probably in another source file.
#pragma inline_depth(0)
#endif
// FUNCTION: XWA 0x4034D0
// Advances one player's hyperspace/region-transition state machine: outbound
// departure (craft removal / save / wave handling), inter-region transfer
// (copy/position the craft and any carried object into the target region),
// inbound arrival (camera/control/AI restoration), plus the associated sound,
// HUD, music, force-feedback, and directional-light side effects.
void FlightObject_UpdatePlayerHyperspaceTransition(unsigned int playerIdx) {
	int playerObjIdx = g_players[playerIdx].objectIndex;
	CraftData* craft = g_objectTable[playerObjIdx].mobj->pCraft;
	uint8_t craftState = craft->craftState;
#ifdef XWA_MODERN
	/* A gunner shares the pilot's craft, and only the pilot's update changes it. */
	const int pilotIdx = XwaCoop_JumpPilot((int)playerIdx);
#endif

	// A craft that is no longer a normal/escape-pod kind aborts hyperspace.
	if (craftState != CRAFT_STATE_NORMAL) {
		if (craftState != CRAFT_STATE_ENTERING_HYPERSPACE) {
			g_players[playerIdx].hyperspacePhase = PLAYER_HYPERSPACE_PHASE_NONE;
			if (playerIdx == (unsigned int)g_localPlayer) {
				FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_TRANSFER, 0);
				FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_ARRIVAL, 0);
				FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_JUMP, 0);
			}
		}
	}
	g_players[playerIdx].hyperspaceRuntime.phaseElapsedTicks += (uint16_t)g_elapsedTicks;

	switch (g_players[playerIdx].hyperspacePhase) {
		case PLAYER_HYPERSPACE_OUTBOUND:
#ifdef XWA_MODERN
			/* The effects below are only for the local player. When another player jumps at
			   about the same time, they must not start again. */
			if (playerIdx == (unsigned int)g_localPlayer && g_hyperspaceFxPhaseLatch != 2) {
#else
			if (g_hyperspaceFxPhaseLatch != 2) {
#endif
				g_hyperspaceFxPhaseLatch = 2;
				if (playerIdx == (unsigned int)g_localPlayer) {
					int li;
#ifdef XWA_MODERN
					const int startSlot =
						XwaCraftSounds_HyperStart(playerIdx, g_players[playerIdx].iff == 1 ? 115 : 118);
					if (startSlot != -1)
						fsfx_PlaySound(startSlot, 0xFFFFu, g_localPlayer);
#else
					if (g_players[playerIdx].iff == 1)
						fsfx_PlaySound(115, 0xFFFFu, g_localPlayer);
					else
						fsfx_PlaySound(118, 0xFFFFu, g_localPlayer);
#endif
					ForceFeedback_PlayHyperspaceOutboundEffect();
#ifdef XWA_MODERN
					/* A step that runs again must not restart the music. */
					if (g_flightSfxSideEffectGate != 2)
#endif
						Music_TriggerSequence(2190, g_players[playerIdx].regionIndex, 3);
					// Snapshot the live lights as fade base, then fade to black.
					for (li = 0; li < g_dirLightCount; ++li) {
						g_directionalLights[li].fade.baseIntensity = g_directionalLights[li].intensity;
						g_directionalLights[li].fade.baseField1C = g_directionalLights[li].field_1C;
						g_directionalLights[li].fade.baseColorR = g_directionalLights[li].colorR;
						g_directionalLights[li].fade.baseColorG = g_directionalLights[li].colorG;
						g_directionalLights[li].fade.baseColorB = g_directionalLights[li].colorB;
						g_directionalLights[li].fade.targetIntensity = 0.0f;
						g_directionalLights[li].fade.targetField1C = 0.0f;
						g_directionalLights[li].fade.targetColorR = 0.0f;
						g_directionalLights[li].fade.targetColorG = 0.0f;
						g_directionalLights[li].fade.targetColorB = 0.0f;
					}
				}
			}
			if (g_players[playerIdx].hyperspaceRuntime.phaseElapsedTicks < 0x24Eu) {
#ifdef XWA_MODERN
				if (pilotIdx == -1)
#endif
					Flight_AccelerateHyperspaceSpeed(g_players[playerIdx].objectIndex, 1500);
				if (playerIdx == (unsigned int)g_localPlayer) {
					float blend = g_players[playerIdx].hyperspaceRuntime.phaseElapsedTicks * 0.0016949152f;
					FlightLight_BlendDirectionalLightTargets(blend);
				}
				return;
			}
			if (playerIdx == (unsigned int)g_localPlayer) {
				FlightLight_BlendDirectionalLightTargets(1.0f);
#ifdef XWA_MODERN
				{
					const int zoomSlot =
						XwaCraftSounds_HyperZoom(playerIdx, g_players[playerIdx].iff == 1 ? 116 : -1);
					if (zoomSlot != -1 && !Sound_CountPlayingInstances(g_sfxIds[zoomSlot]))
						fsfx_PlaySound(zoomSlot, 0xFFFFu, g_localPlayer);
				}
#else
				if (g_players[playerIdx].iff == 1 && !Sound_CountPlayingInstances(g_sfxIds[116]))
					fsfx_PlaySound(116, 0xFFFFu, g_localPlayer);
#endif
			}
			{
				int flightGroupIdx = g_objectTable[playerObjIdx].flightGroupIdx;
				if (g_players[playerIdx].hyperspaceRuntime.targetRegionOrMode == 4) {
					// targetRegionOrMode == 4: the craft departs the mission entirely.
					Mission_RecordCraftOutcome(playerObjIdx, flightGroupIdx, 0x11u);
					if (g_missionHeader.body.missionType != XWA_MISSION_TYPE_QUICK_START &&
						g_playerFlightGroupWaveMode == 1 &&
						g_missionFlightGroups[flightGroupIdx].fg.numberOfWaves != 99 &&
						(uint16_t)GetModelDefIndexFromType(g_objectTable[playerObjIdx].objectType) !=
							0xFFFF) {
						g_players[playerIdx].missionStats.missionScore +=
							g_modelDefs[GetModelDefIndexFromType(g_objectTable[playerObjIdx].objectType)]
								.craftPointValue;
					}
					if (g_players[playerIdx].objectIndex != 0xFFFF) {
						fsfx_UpdateBeamSystemLoop(0, playerIdx);
						fsfx_UpdateIncomingMissileWarning(0);
						fsfx_StopHyperZoomImp(playerIdx);
					}
					g_objectTable[playerObjIdx].objectType = OBJ_None;
					Player_SaveCraftSettings(playerIdx);
					Craft_ClearEffectiveAiObjectLink(craft);
					g_players[playerIdx].hyperspacePhase = PLAYER_HYPERSPACE_PHASE_NONE;
					if (playerIdx == (unsigned int)g_localPlayer) {
						FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_TRANSFER, 0);
						FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_ARRIVAL, 0);
						FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_JUMP, 0);
					}
#ifdef XWA_MODERN
					XwaCoop_ClearExtraCraft(flightGroupIdx);
#endif
					Mission_ProcessFlightGroupWaveCompletion(flightGroupIdx);

					if (g_missionHeader.body.missionType != XWA_MISSION_TYPE_SKIRMISH ||
						Player_BindToAvailableCraft(playerIdx, 0xFFFFu, 0, 0) != 0) {
						// Non-skirmish, or skirmish with no craft left.
						Player_EndFlightParticipation(playerIdx);
						Player_EmitRemotePlayerDepartedMessages(playerIdx);
					} else {
						// Rebound to a fresh craft in skirmish.
						if (playerIdx == (unsigned int)g_localPlayer)
							msg_emitLocalPlayerCraftMessage(MSG_PREVIOUS_HYPERSPACED);
					}
					if (playerIdx == (unsigned int)g_localPlayer) {
						FlightLight_ClearDirectionalLights();
						FlightLight_AddCurrentRegionBackdropLights();
					}
				} else {
					// Transition into the inter-region transfer phase.
					if (playerIdx == (unsigned int)g_localPlayer) {
						FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_TRANSFER, 1);
						FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_ARRIVAL, 0);
						FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_JUMP, 0);
					}
					g_players[playerIdx].hyperspacePhase = PLAYER_HYPERSPACE_REGION_TRANSFER;
					g_players[playerIdx].hyperspaceRuntime.phaseElapsedTicks = 0;
				}
#ifdef XWA_MODERN
				if (pilotIdx != -1) {
					return;
				}
#endif

				// Record the departed/transferring craft's region tail events.
				++g_missionFgStats[flightGroupIdx]
					  .tailEventCounts[g_objectTable[playerObjIdx].regionIdx + 10];
				if (g_missionFlightGroups[flightGroupIdx].fg.specialCargoCraft == craft->waveNumber)
					++g_missionFgStats[flightGroupIdx]
						  .tailEventCounts[g_objectTable[playerObjIdx].regionIdx + 15];
				if (craft->carriedObjectIndex != 0xFFFF) {
					CraftData* carriedCraft;
					int carriedFg = g_objectTable[craft->carriedObjectIndex].flightGroupIdx;
					++g_missionFgStats[carriedFg].tailEventCounts[g_objectTable[playerObjIdx].regionIdx + 10];
					carriedCraft = g_objectTable[craft->carriedObjectIndex].mobj->pCraft;
					if (carriedCraft) {
						int cfg;
						carriedCraft->craftState = CRAFT_STATE_NORMAL;
						cfg = g_objectTable[craft->carriedObjectIndex].flightGroupIdx;
						if (g_missionFlightGroups[cfg].fg.specialCargoCraft == carriedCraft->waveNumber)
							++g_missionFgStats[cfg]
								  .tailEventCounts[g_objectTable[playerObjIdx].regionIdx + 10];
					}
				}
			}
			return;

		case PLAYER_HYPERSPACE_INBOUND:
#ifdef XWA_MODERN
			if (playerIdx == (unsigned int)g_localPlayer && g_hyperspaceFxPhaseLatch != 3) {
#else
			if (g_hyperspaceFxPhaseLatch != 3) {
#endif
				g_hyperspaceFxPhaseLatch = 3;
				if (playerIdx == (unsigned int)g_localPlayer) {
					int li;
#ifdef XWA_MODERN
					/* A jump into a region whose rule asks for it plays the
					   abort sound instead of the arrival sound. */
					const XwaHyperspaceRegionRule* rule =
						XwaMissionSettings_HyperspaceRegion(g_players[playerIdx].regionIndex);
					const int interdicted = rule != NULL && rule->abortSound;
					const int endSlot =
						XwaCraftSounds_HyperEnd(playerIdx, interdicted, interdicted ? 119 : 117);
					if (endSlot != -1)
						fsfx_PlaySound(endSlot, 0xFFFFu, g_localPlayer);
#else
					fsfx_PlaySound(117, 0xFFFFu, g_localPlayer);
#endif
					ForceFeedback_PlayHyperspaceInboundEffect();
					FlightLight_ClearDirectionalLights();
					FlightLight_AddCurrentRegionBackdropLights();
					// Fade in from black to the new region's directional lights.
					for (li = 0; li < g_dirLightCount; ++li) {
						g_directionalLights[li].fade.targetIntensity = g_directionalLights[li].intensity;
						g_directionalLights[li].fade.targetField1C = g_directionalLights[li].field_1C;
						g_directionalLights[li].fade.targetColorR = g_directionalLights[li].colorR;
						g_directionalLights[li].fade.targetColorG = g_directionalLights[li].colorG;
						g_directionalLights[li].fade.targetColorB = g_directionalLights[li].colorB;
						g_directionalLights[li].fade.baseIntensity = 0.0f;
						g_directionalLights[li].fade.baseField1C = 0.0f;
						g_directionalLights[li].fade.baseColorR = 0.0f;
						g_directionalLights[li].fade.baseColorG = 0.0f;
						g_directionalLights[li].fade.baseColorB = 0.0f;
					}
					FlightLight_BlendDirectionalLightTargets(0.0f);
				}
			}
			if (g_players[playerIdx].hyperspaceRuntime.phaseElapsedTicks > 0xECu) {
				int objIdx;
				// Arrival complete: restore control and AI.
				g_players[playerIdx].hyperspacePhase = PLAYER_HYPERSPACE_PHASE_NONE;
				craft->craftState = CRAFT_STATE_NORMAL;
				objIdx = g_players[playerIdx].objectIndex;
				g_objectTable[objIdx].mobj->moveVectorDirty = 1;
				g_objectTable[objIdx].mobj->orientMatrixDirty = 1;
				if (playerIdx == (unsigned int)g_localPlayer) {
					FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_TRANSFER, 0);
					FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_ARRIVAL, 0);
					FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_JUMP, 0);
				}
				Flight_RecomputeCraftSpeedFromPowerSettings(objIdx);
				g_players[playerIdx].smoothedInputYaw = 0;
				g_players[playerIdx].smoothedInputPitch = 0;
				g_players[playerIdx].hyperspaceRuntime.hyperBuoyPromptCooldown = 25;
				if (playerIdx == (unsigned int)g_localPlayer) {
					FlightLight_BlendDirectionalLightTargets(1.0f);
					Hud_MarkFilmOverlayElementsVisible();
				}
				if (g_players[playerIdx].aiControlledFlag) {
					int slot;
					int aiRegion;
					uint8_t order;
					pai_setupcraftcontext(objIdx);
					g_curCraft = craft;
					aiRegion = g_paiContext.curOrderCoord.regionIdx;
					slot = 0;
					while (slot < 4 &&
						   g_paiContext.aiController->orderScratch.completionState[aiRegion][slot])
						++slot;
					if (slot == 4) {
						int completedSlot = 0;
						while (completedSlot < 4 && g_paiContext.aiController->orderScratch
															.completionState[aiRegion][completedSlot] != 1)
							++completedSlot;
						slot = 0;
					}
					order = g_missionFlightGroups[g_paiContext.curOrderCoord.flightGroupIdx]
								.fg.orders[slot + 4 * aiRegion]
								.order;
					g_paiContext.aiController->currentPlanId =
						g_builtinPlanIdByNameIndex[g_orderLeaderBuiltinPlanNameIndex[order]];
					g_paiContext.aiController->pendingPlanId = g_paiContext.aiController->currentPlanId;
					g_paiContext.aiController->currentOrderSlot = (char)slot;
					pai_ApplyPendingPlanTargetAndManeuver(objIdx);
				}
#ifdef XWA_MODERN
				DebugPrintf("Exit hypervector: %x headingxy, %x headingz.\n", g_objectTable[objIdx].yaw,
							g_objectTable[objIdx].pitch);
#else
				{
					char debugMessage[256];
					sprintf(debugMessage, "Exit hypervector: %x headingxy, %x headingz.\n",
							g_objectTable[objIdx].yaw, g_objectTable[objIdx].pitch);
					OutputDebugStringA(debugMessage);
				}
#endif
			} else {
#ifdef XWA_MODERN
				if (pilotIdx == -1)
#endif
					Flight_DecelerateHyperspaceSpeed(g_players[playerIdx].objectIndex, 1500);
				if (playerIdx == (unsigned int)g_localPlayer) {
					float blend = g_players[playerIdx].hyperspaceRuntime.phaseElapsedTicks * 0.0042372881f;
					FlightLight_BlendDirectionalLightTargets(blend);
				}
			}
			break;

		case PLAYER_HYPERSPACE_REGION_TRANSFER:
#ifdef XWA_MODERN
			if (playerIdx == (unsigned int)g_localPlayer && g_hyperspaceFxPhaseLatch != 4) {
#else
			if (g_hyperspaceFxPhaseLatch != 4) {
#endif
				g_hyperspaceFxPhaseLatch = 4;
				if (playerIdx == (unsigned int)g_localPlayer && g_players[g_localPlayer].iff == 1)
					Sound_StopOldestInstance(g_sfxIds[115]);
			}
#ifdef XWA_MODERN
			if (pilotIdx != -1) {
				if (g_players[playerIdx].hyperspaceRuntime.phaseElapsedTicks > 0x512u) {
					XwaCoop_MoveGunnerToPilot((int)playerIdx, pilotIdx);
				}
				break;
			}
#endif
			if (g_players[playerIdx].hyperspaceRuntime.phaseElapsedTicks > 0x512u) {
				unsigned int newSlot;
				unsigned int oldObjIdx = g_players[playerIdx].objectIndex;
				int targetRegion = g_players[playerIdx].hyperspaceRuntime.targetRegionOrMode;
				int fromRegion = g_objectTable[oldObjIdx].regionIdx;
				Mission_SetActiveRegionObjectRanges(targetRegion);

				newSlot = g_activeRegionObjectSlotStart;
				while (newSlot < g_activeRegionCraftObjectSlotEnd &&
					   g_objectTable[newSlot].objectType != OBJ_None)
					++newSlot;

				if (newSlot < g_activeRegionCraftObjectSlotEnd) {
					int x, y, z;
					int fgIdx2;
					int movementYaw;
					int movementPitch;
					Q16Angle objectYaw, objectPitch;
					ObjectRecord* po;
					ObjectTypeId arrivedType;
					Object_CopyStatePreservingStorage(newSlot, oldObjIdx);
					g_objectTable[newSlot].regionIdx = targetRegion;
					if (!g_players[playerIdx].hyperspaceRuntime.regionTransferArrivalCounted[targetRegion]) {
						int fgIdx = g_objectTable[oldObjIdx].flightGroupIdx;
						g_players[playerIdx].hyperspaceRuntime.regionTransferArrivalCounted[targetRegion] = 1;
						++g_missionFgStats[fgIdx].tailEventCounts[targetRegion];
					}

					// Resolve the arrival point coming from fromRegion.
					if (g_missionRegionHyperPoints.arrivalPointValid[targetRegion][fromRegion]) {
						x = g_missionRegionHyperPoints.arrivalPoint[targetRegion][fromRegion].x;
						y = g_missionRegionHyperPoints.arrivalPoint[targetRegion][fromRegion].y;
						z = g_missionRegionHyperPoints.arrivalPoint[targetRegion][fromRegion].z;
					} else {
						x = 0;
						y = 0;
						z = 0;
					}

					fgIdx2 = g_objectTable[oldObjIdx].flightGroupIdx;
					if (g_missionFlightGroups[fgIdx2].fg.orders[4 * targetRegion].waypoints[0].enabled) {
						Mission_ResolveObjectOrMissionPointWorldLoc(0x8004u, fgIdx2, targetRegion, 0);
						trig2_ctop(worldlocx - x, worldlocy - y, worldlocz - z);
						movementYaw = trig2_xyangle;
						movementPitch = targetPitch;
						objectYaw = movementYaw;
						objectPitch = movementPitch;
					} else {
						movementYaw = 0;
						movementPitch = 0x4000;
						objectYaw = 0;
						objectPitch = 0x4000;
					}
					if (!objectYaw) {
						movementYaw = 0;
						objectYaw = 0;
					}
					// Offset the craft behind the arrival point along the reversed heading.
					movementYaw += 0x8000;
					movementPitch = 0x8000 - movementPitch;
					trig2_xyangle = movementYaw;
					targetPitch = movementPitch;
					trig2_movexyz(0xFFFF, movementYaw, movementPitch);
					trig2_xmovedist += trig2_xmovedist >> 2;
					trig2_ymovedist += trig2_ymovedist >> 2;
					trig2_zmovedist += trig2_zmovedist >> 2;
					g_objectTable[newSlot].world_x = trig2_xmovedist + x;
					g_objectTable[newSlot].world_y = trig2_ymovedist + y;
					g_objectTable[newSlot].world_z = trig2_zmovedist + z;
					g_objectTable[newSlot].mobj->prevWorldX = g_objectTable[newSlot].world_x;
					g_objectTable[newSlot].mobj->prevWorldY = g_objectTable[newSlot].world_y;
					g_objectTable[newSlot].mobj->prevWorldZ = g_objectTable[newSlot].world_z;
					g_objectTable[newSlot].mobj->speed = 3600;
					g_objectTable[newSlot].yaw = objectYaw;
					g_objectTable[newSlot].pitch = objectPitch;
					g_objectTable[newSlot].roll = 0;
					g_objectTable[newSlot].angleD = 0;
					FVIEW_calcrotatemove(g_objectTable[newSlot].pitch, g_objectTable[newSlot].yaw,
										 &g_objectTable[newSlot]);
					FVIEW_calcrotateorient(g_objectTable[newSlot].roll, g_objectTable[newSlot].angleD,
										   &g_objectTable[newSlot]);
#ifdef XWA_MODERN
					XwaCoop_SpreadArrival((int)playerIdx, (int)newSlot);
#endif
					g_objectTable[oldObjIdx].objectType = OBJ_None;

					g_players[playerIdx].objectIndex = newSlot;
					g_players[playerIdx].regionIndex = targetRegion;
					g_players[playerIdx].viewState.cameraFocusObjIdx = newSlot;
					g_players[playerIdx].targetCycleStart = g_players[playerIdx].currentTargetObjectIdx;
					g_players[playerIdx].currentTargetObjectIdx = 0xffffu;
					if ((unsigned int)g_localPlayer == playerIdx) {
						g_players[g_localPlayer].hyperspacePhase = PLAYER_HYPERSPACE_PHASE_NONE;
						FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_TRANSFER, 0);
						FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_ARRIVAL, 1);
						g_cockpitLights[COCKPIT_LIGHT_HYPERSPACE_ARRIVAL].startTime = g_gameTime - 236;
						FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HYPERSPACE_JUMP, 0);
						FlightView_UpdatePlayerCamera(g_localPlayer);
						Flight_InitInboundHyperspaceStreaks();
					}

					// Move any carried object into the target region alongside it.
#ifdef XWA_MODERN
					/* The original uses the craft that was processed or drawn last, which isn't the
					   same on all computers. */
					g_curCraft = craft;
#endif
					if (g_curCraft->carriedObjectIndex != 0xFFFF) {
						unsigned int carrySlot = g_activeRegionObjectSlotStart;
						while (carrySlot < g_activeRegionCraftObjectSlotEnd &&
							   g_objectTable[carrySlot].objectType != OBJ_None)
							++carrySlot;
						if (carrySlot < g_activeRegionCraftObjectSlotEnd) {
							MobileObject* cmobj;
							unsigned int oldCarried;
							Object_CopyStatePreservingStorage(carrySlot, g_curCraft->carriedObjectIndex);
							g_objectTable[carrySlot].regionIdx = targetRegion;
							++g_missionFgStats[g_objectTable[carrySlot].flightGroupIdx]
								  .tailEventCounts[targetRegion];
							cmobj = g_objectTable[carrySlot].mobj;
							if (cmobj) {
								CraftData* ccraft = cmobj->pCraft;
								if (ccraft) {
									int cfg;
									ccraft->craftState = CRAFT_STATE_NORMAL;
									cfg = g_objectTable[carrySlot].flightGroupIdx;
									if (g_missionFlightGroups[cfg].fg.specialCargoCraft == ccraft->waveNumber)
										++g_missionFgStats[cfg].tailEventCounts[targetRegion + 5];
								}
							}
							oldCarried = g_curCraft->carriedObjectIndex;
							g_objectTable[newSlot].mobj->pCraft->carriedObjectIndex = carrySlot;
							g_objectTable[oldCarried].objectType = OBJ_None;
						}
					}

					g_players[playerIdx].hyperspacePhase = PLAYER_HYPERSPACE_INBOUND;
					g_players[playerIdx].hyperspaceRuntime.phaseElapsedTicks = 0;

					// X-/B-wing s-foils reopen on arrival.
					po = &g_objectTable[g_players[playerIdx].objectIndex];
					arrivedType = (ObjectTypeId)po->objectType;
#ifdef XWA_MODERN
					/* A model with S-foil or landing gear articulations decides
					   from those. Other craft keep the X-wing/B-wing test. */
					if (XwaArticulation_TriggerPasses(g_players[playerIdx].objectIndex,
													  XWA_ARTICULATION_HYPERSPACE_ARRIVAL,
													  arrivedType == OBJ_XWing || arrivedType == OBJ_BWing)) {
#else
					if (arrivedType == OBJ_XWing || arrivedType == OBJ_BWing) {
#endif
						po->mobj->pCraft->sFoilState ^= 2u;
						g_objectTable[g_players[playerIdx].objectIndex].mobj->pCraft->sFoilState |= 1u;
						if (playerIdx == (unsigned int)g_localPlayer) {
#ifdef XWA_MODERN
							fsfx_PlaySound(XwaCraftSounds_SFoil(playerIdx, 120), 0xFFFFu, playerIdx);
#else
							fsfx_PlaySound(120, 0xFFFFu, playerIdx);
#endif
							msg_emitInFlightMessage(MSG_SFOILS_OPENING, playerIdx);
							Mission_SetActiveRegionObjectRanges(fromRegion);
							return;
						}
					}
				} else {
					// No free slot in the target region: retry shortly.
					g_players[playerIdx].hyperspaceRuntime.phaseElapsedTicks = 236;
				}
				Mission_SetActiveRegionObjectRanges(fromRegion);
			}
			break;
	}
}
#ifndef XWA_MODERN
#pragma inline_depth()
#endif

// FUNCTION: XWA 0x42CF90
void Flight_SlewObjectSpeedTowardTarget(int objectIdx, int targetSpeed, int allowDecel, int fracQ16) {
	uint32_t speedDelta;

	speedDelta = targetSpeed - g_objectTable[objectIdx].mobj->speed;
	if (speedDelta == 0) {
		return;
	}

	if (speedDelta < 0x8000u) {
		uint32_t step;
		MobileObject* mobj;
		uint32_t scaledDelta;
		uint32_t wholeDelta;
		uint16_t fracDelta;
		uint16_t oldRemainder;

#ifdef XWA_MODERN
		const uint16_t accelRate = (uint16_t)XwaStatsProfiles_Value(
			(unsigned int)objectIdx, XWA_STATS_ACCELERATION, g_modelDefs[g_curCraftModelIndex].accelRate);

		step = (uint16_t)MATH2_fraction(accelRate, 0x4000u);
		if (step == 0) {
			step = 1;
		}
		step += (uint16_t)MATH2_fraction((uint16_t)(accelRate - step), (uint16_t)fracQ16);
#else
		step = (uint16_t)MATH2_fraction(g_modelDefs[g_curCraftModelIndex].accelRate, 0x4000u);
		if (step == 0) {
			step = 1;
		}
		step += (uint16_t)MATH2_fraction((uint16_t)(g_modelDefs[g_curCraftModelIndex].accelRate - step),
										 (uint16_t)fracQ16);
#endif
		mobj = g_objectTable[objectIdx].mobj;
		if (mobj->pCraft->slamActive != 0) {
			step *= 3;
		}
		if (speedDelta >= step) {
			speedDelta = step;
		}

		scaledDelta = (uint32_t)(uint16_t)g_elapsedTicks * speedDelta;
		wholeDelta = scaledDelta / 236u;
		fracDelta = (uint16_t)(((scaledDelta - wholeDelta * 236u) << 16) / 236u);

		oldRemainder = mobj->speedRemainder;
		mobj->speedRemainder = (uint16_t)(oldRemainder + fracDelta);
		if (g_objectTable[objectIdx].mobj->speedRemainder < oldRemainder) {
#ifdef XWA_MODERN
			g_objectTable[objectIdx].mobj->speed =
				(uint16_t)(g_objectTable[objectIdx].mobj->speed +
						   XwaStatsProfiles_Value((unsigned int)objectIdx, XWA_STATS_SPEED_INCREMENT, 1));
#else
			++g_objectTable[objectIdx].mobj->speed;
#endif
		}

		g_objectTable[objectIdx].mobj->speed = (uint16_t)(g_objectTable[objectIdx].mobj->speed + wholeDelta);
		if (g_objectTable[objectIdx].mobj->speed > 3600u) {
			g_objectTable[objectIdx].mobj->speed = 3600;
		}
	} else if (allowDecel == 1) {
		uint32_t step;
		uint32_t scaledDelta;
		uint32_t wholeDelta;
		uint16_t fracDelta;
		uint16_t oldRemainder;

#ifdef XWA_MODERN
		const uint16_t decelRate = (uint16_t)XwaStatsProfiles_Value(
			(unsigned int)objectIdx, XWA_STATS_DECELERATION, g_modelDefs[g_curCraftModelIndex].decelRate);

		step = (uint16_t)MATH2_fraction(decelRate, 0x4000u);
		if (step == 0) {
			step = 1;
		}
		step += (uint16_t)MATH2_fraction((uint16_t)(decelRate - step), (uint16_t)(0xffffu - fracQ16));
#else
		step = (uint16_t)MATH2_fraction(g_modelDefs[g_curCraftModelIndex].decelRate, 0x4000u);
		if (step == 0) {
			step = 1;
		}
		step += (uint16_t)MATH2_fraction((uint16_t)(g_modelDefs[g_curCraftModelIndex].decelRate - step),
										 (uint16_t)(0xffffu - fracQ16));
#endif

		speedDelta = -speedDelta;
		if (speedDelta >= step) {
			speedDelta = step;
		}

		scaledDelta = (uint32_t)(uint16_t)g_elapsedTicks * speedDelta;
		wholeDelta = scaledDelta / 236u;
		fracDelta = (uint16_t)(((scaledDelta - wholeDelta * 236u) << 16) / 236u);

		oldRemainder = g_objectTable[objectIdx].mobj->speedRemainder;
		g_objectTable[objectIdx].mobj->speedRemainder = (uint16_t)(oldRemainder - fracDelta);
		if (g_objectTable[objectIdx].mobj->speedRemainder > oldRemainder) {
#ifdef XWA_MODERN
			g_objectTable[objectIdx].mobj->speed =
				(uint16_t)(g_objectTable[objectIdx].mobj->speed -
						   XwaStatsProfiles_Value((unsigned int)objectIdx, XWA_STATS_SPEED_DECREMENT, 1));
#else
			--g_objectTable[objectIdx].mobj->speed;
#endif
		}

		g_objectTable[objectIdx].mobj->speed = (uint16_t)(g_objectTable[objectIdx].mobj->speed - wholeDelta);
		if (g_objectTable[objectIdx].mobj->speed > 0x8000u) {
			g_objectTable[objectIdx].mobj->speed = 0;
		}
	}
}

// The original also inlines this function in Flight_UpdateCraftSteeringAndSpeed.
// FUNCTION: XWA 0x42D220
extern __inline void Flight_AccelerateHyperspaceSpeed(int objectIdx, int acceleration) {
	uint32_t product;
	uint32_t wholeQuotient;
	uint16_t wholeDelta;
	uint16_t fracDelta;
	MobileObject* mobj;
	uint16_t oldRemainder;

	product = (uint32_t)(uint16_t)g_elapsedTicks * (uint32_t)acceleration;
	wholeQuotient = product / 236u;
	wholeDelta = (uint16_t)wholeQuotient;
	fracDelta = (uint16_t)(((product - wholeQuotient * 236u) << 16) / 236u);

	mobj = g_objectTable[objectIdx].mobj;
	oldRemainder = mobj->speedRemainder;
	mobj->speedRemainder = (uint16_t)(oldRemainder + fracDelta);
	if (g_objectTable[objectIdx].mobj->speedRemainder < oldRemainder) {
		++g_objectTable[objectIdx].mobj->speed;
	}

	g_objectTable[objectIdx].mobj->speed += wholeDelta;
	if (g_objectTable[objectIdx].mobj->speed > 3600u) {
		g_objectTable[objectIdx].mobj->speed = 3600;
	}
}

// The original also inlines this function in Flight_UpdateCraftSteeringAndSpeed,
// which uses it for normal deceleration too.
// FUNCTION: XWA 0x42D2E0
extern __inline void Flight_DecelerateHyperspaceSpeed(int objectIdx, int deceleration) {
	uint32_t wholeQuotient;
	uint16_t wholeDelta;
	uint16_t fracDelta;
	MobileObject* mobj;
	uint16_t oldRemainder;

	wholeQuotient = (uint32_t)(g_elapsedTicks * deceleration) / 236u;
	wholeDelta = (uint16_t)wholeQuotient;
	fracDelta = (uint16_t)(((g_elapsedTicks * deceleration - wholeQuotient * 236u) << 16) / 236u);

	mobj = g_objectTable[objectIdx].mobj;
	oldRemainder = mobj->speedRemainder;
	mobj->speedRemainder = (uint16_t)(oldRemainder - fracDelta);
	if (g_objectTable[objectIdx].mobj->speedRemainder > oldRemainder) {
		--g_objectTable[objectIdx].mobj->speed;
	}

	g_objectTable[objectIdx].mobj->speed -= wholeDelta;
	if (g_objectTable[objectIdx].mobj->speed > 0x8000u) {
		g_objectTable[objectIdx].mobj->speed = 0;
	}
}

// FUNCTION: XWA 0x42D4A0
void Flight_RecomputeCraftSpeedFromPowerSettings(int objectIdx) {
	MobileObject* mobj;

	mobj = g_objectTable[objectIdx].mobj;
	if (mobj == 0) {
		return;
	}

	{
		CraftData* craft;
		uint16_t commandedSpeed;
		uint16_t throttleSpeed;
		uint16_t recomputedSpeed;

		craft = mobj->pCraft;
		if (craft == 0) {
			return;
		}

		commandedSpeed = (uint16_t)craft->commandedSpeed;
		throttleSpeed = craft->throttleSpeed;
		if (commandedSpeed != 0 && throttleSpeed == 0xffffu) {
			recomputedSpeed = commandedSpeed;
		} else {
			uint16_t maxSpeed;
			uint16_t enginePowerMargin;

			enginePowerMargin = 6;
			enginePowerMargin = (uint16_t)(enginePowerMargin - craft->beamLevel);
			enginePowerMargin = (uint16_t)(enginePowerMargin - craft->shieldRedirect);
			enginePowerMargin = (uint16_t)(enginePowerMargin - craft->laserRedirect);
			maxSpeed = craft->aiFlight.maxSpeedCache;
			if (g_objectTable[objectIdx].objectType == OBJ_TIEBomber) {
				maxSpeed =
					(uint16_t)(maxSpeed + enginePowerMargin * (uint16_t)MATH2_fraction(maxSpeed, 0x1000u));
			} else if (g_objectTable[objectIdx].objectType == OBJ_TIEFighter && enginePowerMargin > 0) {
				maxSpeed =
					(uint16_t)(maxSpeed + enginePowerMargin * (uint16_t)MATH2_fraction(maxSpeed, 0x3000u));
			} else {
				maxSpeed =
					(uint16_t)(maxSpeed + enginePowerMargin * (uint16_t)MATH2_fraction(maxSpeed, 0x2000u));
			}

			recomputedSpeed = (uint16_t)MATH2_fraction(maxSpeed, throttleSpeed);
			if (craft->slamActive != 0) {
				recomputedSpeed = (uint16_t)(recomputedSpeed << 1);
			}
		}

		mobj->speed = recomputedSpeed;
	}
}

// FUNCTION: XWA 0x42BEA0
void Flight_UpdateCraftSteeringAndSpeed(void) {
	int savedSimStepScale;
	int savedElapsedTicks;
	uint16_t slot;
	int processedOverride;

	savedSimStepScale = g_simStepScale;
	savedElapsedTicks = g_elapsedTicks;
	slot = (uint16_t)g_activeRegionObjectSlotStart;
	processedOverride = 0;

	for (; slot < g_activeRegionCraftObjectSlotEnd; ++slot) {
		MobileObject* mobj;
		AiController* ai;
		uint16_t oldPitch;
		uint16_t oldYaw;
		uint16_t oldRoll;
		int playerOwnerIdx;
		int aiDriven;
		uint16_t throttleSpeed;
		uint16_t motionFrac;

		if (g_objectTable[slot].objectType == OBJ_None) {
			continue;
		}
		if (g_singleObjectUpdateOverrideIdx != -1) {
			if (processedOverride) {
				break;
			}
			processedOverride = 1;
			slot = (uint16_t)g_singleObjectUpdateOverrideIdx;
		}

		g_simStepScale = (uint16_t)savedSimStepScale;
		g_elapsedTicks = (uint16_t)savedElapsedTicks;

		mobj = g_objectTable[slot].mobj;
		if (mobj != NULL) {
			if (mobj->simStateTimestamp != 0) {
				g_elapsedTicks = (uint16_t)(g_gameTime + savedElapsedTicks - mobj->simStateTimestamp);
				if (g_elapsedTicks == 0) {
					continue;
				}
				g_simStepScale = (uint16_t)(236 / g_elapsedTicks);
				if (g_simStepScale == 0) {
					g_simStepScale = 1;
				}
			}
		}

		if (g_objectTable[slot].objectType == OBJ_None) {
			continue;
		}
		mobj = g_objectTable[slot].mobj;
		if (mobj->state != 0) {
			continue;
		}

		g_curCraft = mobj->pCraft;
		ai = pai_GetEffectiveAIController(g_curCraft);
		oldPitch = g_objectTable[slot].pitch;
		oldYaw = g_objectTable[slot].yaw;
		oldRoll = g_objectTable[slot].roll;
#ifdef XWA_MODERN
		/* Apply the AI turn after the old angles are saved, so that the
		   check below sees the change and marks the orientation and move
		   vector as dirty. */
		XwaAiTurns_Apply(slot, g_gameTime + (uint16_t)savedElapsedTicks);
#endif
		g_curCraftModelIndex = g_curCraft->modelDefIndex;
		playerOwnerIdx = g_objectTable[slot].playerOwnerIdx;
		aiDriven = playerOwnerIdx == -1 || g_players[playerOwnerIdx].aiControlledFlag;

		throttleSpeed = 0;
		if (playerOwnerIdx != -1) {
			if ((g_curCraft->workingSubsystems & 0x40u) != 0) {
				throttleSpeed = g_curCraft->throttleSpeed;
			}
		} else {
			if (g_curCraft->workingSubsystems != 0) {
				throttleSpeed =
					(uint16_t)MATH2_fraction(g_curCraft->throttleSpeed, g_curCraft->engineOutputScale);
			}
		}
		motionFrac = (uint16_t)MATH2_fraction(throttleSpeed, (uint16_t)g_curCraft->aiFlight.motionScale);

		/* The roll, pitch and yaw steps scale with aiFlight.motionScale, not
		   with the throttle. The turn rate must not depend on the throttle:
		   otherwise craft turn too slowly at low throttle and circle their
		   target, for example when boarding. */
		if (aiDriven && g_curCraft->workingSubsystems != 0 && g_curCraft->beamEffectAccum[1] == 0 &&
			g_curCraft->nextLinkObjectIdx == 0xffffu) {
			if ((uint8_t)g_curCraft->aiFlight.enterFlag >= 1u &&
				(uint8_t)g_curCraft->aiFlight.enterFlag <= 3u) {
				uint16_t rollDelta;
				uint16_t rollStep;

				rollDelta = (uint16_t)(ai->targetRoll - g_objectTable[slot].roll);
				if ((uint16_t)g_curCraft->aiFlight.rollAccel != 0xffffu) {
					uint16_t oldAccel;

					oldAccel = (uint16_t)g_curCraft->aiFlight.rollAccel;
					g_curCraft->aiFlight.rollAccel = (int16_t)(oldAccel + g_elapsedTicks * oldAccel / 236);
					if (oldAccel > (uint16_t)g_curCraft->aiFlight.rollAccel) {
						g_curCraft->aiFlight.rollAccel = (int16_t)0xffffu;
					}
					if ((uint16_t)g_curCraft->aiFlight.rollAccel == 0) {
						g_curCraft->aiFlight.rollAccel = (int16_t)0xffffu;
					}
				}
				rollStep = (uint16_t)(g_elapsedTicks * (uint16_t)g_curCraft->aiFlight.rollRate / 236);
				rollStep = (uint16_t)MATH2_fraction(rollStep, (uint16_t)g_curCraft->aiFlight.rollAccel);
				rollStep = (uint16_t)MATH2_fraction(rollStep, (uint16_t)g_curCraft->aiFlight.rollStep);
				rollStep = (uint16_t)MATH2_fraction(rollStep, (uint16_t)g_curCraft->aiFlight.motionScale);
				rollStep = (uint16_t)(rollStep << 1);
				if (g_curCraft->aiFlight.enterFlag != 3) {
					if (rollDelta < 0x8000u) {
						if (rollDelta <= rollStep) {
							g_objectTable[slot].roll = ai->targetRoll;
							g_curCraft->aiFlight.enterFlag = 4;
						} else {
							g_objectTable[slot].roll = (uint16_t)(g_objectTable[slot].roll + rollStep);
						}
					} else {
						rollDelta = (uint16_t)-rollDelta;
						if (rollDelta <= rollStep) {
							g_objectTable[slot].roll = ai->targetRoll;
							g_curCraft->aiFlight.enterFlag = 4;
						} else {
							g_objectTable[slot].roll = (uint16_t)(g_objectTable[slot].roll - rollStep);
						}
					}
				} else {
					if (ai->targetRoll < 0x8000u) {
						g_objectTable[slot].roll = (uint16_t)(g_objectTable[slot].roll + rollStep);
					} else {
						g_objectTable[slot].roll = (uint16_t)(g_objectTable[slot].roll - rollStep);
					}
				}
			}

			if ((uint8_t)g_curCraft->aiFlight.headingState > 0u) {
				uint16_t pitchDelta;
				uint16_t pitchStep;

				pitchDelta = (uint16_t)(ai->targetZAngle - g_objectTable[slot].pitch);
				if (pitchDelta >= 0x8000u) {
					pitchDelta = (uint16_t)-pitchDelta;
				}
				pitchStep = (uint16_t)(g_elapsedTicks * (uint16_t)g_curCraft->aiFlight.pitchRate / 236);
				pitchStep = (uint16_t)MATH2_fraction(pitchStep, (uint16_t)g_curCraft->aiFlight.pitchAccel);
				pitchStep = (uint16_t)MATH2_fraction(pitchStep, (uint16_t)g_curCraft->aiFlight.headingStep);
				pitchStep = (uint16_t)MATH2_fraction(pitchStep, (uint16_t)g_curCraft->aiFlight.motionScale);
				if (g_curCraft->aiFlight.headingState == 1) {
					if (pitchDelta > pitchStep) {
						g_objectTable[slot].pitch = (uint16_t)(g_objectTable[slot].pitch - pitchStep);
						if (g_objectTable[slot].pitch >= 0xe000u) {
							g_objectTable[slot].pitch = (uint16_t)-g_objectTable[slot].pitch;
							g_objectTable[slot].yaw = (uint16_t)(g_objectTable[slot].yaw + 0x8000u);
							g_objectTable[slot].roll = (uint16_t)(g_objectTable[slot].roll + 0x8000u);
							g_curCraft->aiFlight.headingForce = 0;
							g_curCraft->aiFlight.headingState = 2;
						}
					} else if (!g_curCraft->aiFlight.headingForce) {
						g_objectTable[slot].pitch = ai->targetZAngle;
						g_curCraft->aiFlight.headingState = 3;
					} else {
						g_objectTable[slot].pitch = (uint16_t)(g_objectTable[slot].pitch - pitchStep);
						if (g_objectTable[slot].pitch >= 0xe000u) {
							g_objectTable[slot].pitch = (uint16_t)-g_objectTable[slot].pitch;
							g_objectTable[slot].yaw = (uint16_t)(g_objectTable[slot].yaw + 0x8000u);
							g_objectTable[slot].roll = (uint16_t)(g_objectTable[slot].roll + 0x8000u);
							g_curCraft->aiFlight.headingForce = 0;
							g_curCraft->aiFlight.headingState = 2;
						}
					}
				} else {
					if (g_curCraft->aiFlight.headingState == 2) {
						if (pitchDelta <= pitchStep && !g_curCraft->aiFlight.headingForce) {
							g_objectTable[slot].pitch = ai->targetZAngle;
							g_curCraft->aiFlight.headingState = 3;
						} else {
							g_objectTable[slot].pitch = (uint16_t)(g_objectTable[slot].pitch + pitchStep);
							if (g_objectTable[slot].pitch >= 0x8000u) {
								g_objectTable[slot].pitch = (uint16_t)-g_objectTable[slot].pitch;
								g_objectTable[slot].yaw = (uint16_t)(g_objectTable[slot].yaw + 0x8000u);
								g_objectTable[slot].roll = (uint16_t)(g_objectTable[slot].roll + 0x8000u);
								g_curCraft->aiFlight.headingForce = 0;
								g_curCraft->aiFlight.headingState = 1;
							}
						}
					}
				}
			}

			if (g_curCraft->craftState != CRAFT_STATE_2) {
				uint8_t turnState;
				uint16_t targetDelta;

				turnState = g_curCraft->aiFlight.turnState;
				if (turnState >= 1) {
					uint16_t yawMagnitude;
					uint16_t turnStep;
					uint16_t oldYaw;

					targetDelta = (uint16_t)(ai->targetXYAngle - g_objectTable[slot].yaw);
					if (targetDelta != 0) {
						yawMagnitude = targetDelta;
						if (yawMagnitude >= 0x8000u) {
							yawMagnitude = (uint16_t)-yawMagnitude;
						}
						if ((uint16_t)g_curCraft->aiFlight.turnAccel != 0xffffu) {
							uint16_t oldAccel;

							oldAccel = (uint16_t)g_curCraft->aiFlight.turnAccel;
							g_curCraft->aiFlight.turnAccel =
								(int16_t)(oldAccel + g_elapsedTicks * oldAccel / 236);
							if (oldAccel > (uint16_t)g_curCraft->aiFlight.turnAccel) {
								g_curCraft->aiFlight.turnAccel = (int16_t)0xffffu;
							}
							if ((uint16_t)g_curCraft->aiFlight.turnAccel == 0) {
								g_curCraft->aiFlight.turnAccel = (int16_t)0xffffu;
							}
						}
						turnStep = (uint16_t)(g_elapsedTicks * (uint16_t)g_curCraft->aiFlight.turnRate / 236);
						turnStep =
							(uint16_t)MATH2_fraction(turnStep, (uint16_t)g_curCraft->aiFlight.turnAccel);
						turnStep =
							(uint16_t)MATH2_fraction(turnStep, (uint16_t)g_curCraft->aiFlight.turnStep);
						turnStep =
							(uint16_t)MATH2_fraction(turnStep, (uint16_t)g_curCraft->aiFlight.motionScale);
						oldYaw = g_objectTable[slot].yaw;
						if (yawMagnitude < turnStep) {
							turnStep = 0;
							g_objectTable[slot].yaw = ai->targetXYAngle;
							g_curCraft->aiFlight.turnState = 3;
						} else {
							if (targetDelta < 0x8000u) {
								g_objectTable[slot].yaw = (uint16_t)(turnStep + oldYaw);
							} else {
								g_objectTable[slot].yaw = (uint16_t)(oldYaw - turnStep);
							}
						}

						if ((g_objectTypes[(uint16_t)g_objectTable[slot].objectType].flags &
							 OBJECT_TYPE_FLAG_SPINS) != 0) {
							g_objectTable[slot].angleD =
								(uint16_t)(g_objectTable[slot].angleD +
										   (uint16_t)(g_objectTable[slot].yaw - oldYaw));
						}

						if (g_curCraft->aiFlight.enterFlag == 0 || g_curCraft->aiFlight.enterFlag == 4) {
							int16_t bank;

							bank = (int16_t)MATH2_fraction(turnStep,
														   g_modelDefs[g_curCraftModelIndex].autoBankFactor);
							if (targetDelta < 0x8000u) {
								g_objectTable[slot].roll = (uint16_t)(g_objectTable[slot].roll - bank);
								if ((g_objectTable[slot].genusId == GENUS_Starship ||
									 g_objectTable[slot].genusId == GENUS_Freighter) &&
									g_objectTable[slot].roll < 0xe000u &&
									g_objectTable[slot].roll > 0x8000u) {
									g_objectTable[slot].roll = 0xe000u;
								}
							} else {
								g_objectTable[slot].roll = (uint16_t)(g_objectTable[slot].roll + bank);
								if ((g_objectTable[slot].genusId == GENUS_Starship ||
									 g_objectTable[slot].genusId == GENUS_Freighter) &&
									g_objectTable[slot].roll > 0x2000u &&
									g_objectTable[slot].roll < 0x4000u) {
									g_objectTable[slot].roll = 0x2000u;
								}
							}
						}
					} else if (turnState == 2) {
						g_curCraft->aiFlight.turnState = 3;
					}
				}
			}
		}

		if (aiDriven) {
			if (g_curCraft->aiFlight.climbState == 1 && g_curCraft->workingSubsystems != 0 &&
				g_curCraft->beamEffectAccum[1] == 0 && g_objectTable[slot].world_z >= ai->aimPointZ) {
				g_curCraft->aiFlight.climbState = 0;
				g_objectTable[slot].pitch = 0x4000u;
			}
		}

		if (aiDriven) {
			if (g_curCraft->aiFlight.diveState == 1 && g_curCraft->workingSubsystems != 0 &&
				g_curCraft->beamEffectAccum[1] == 0) {
				Flight_UpdateDivePulloutPitchTarget(slot);
			}
		}

		switch (g_curCraft->craftState) {
			case CRAFT_STATE_NORMAL: {
				uint16_t targetSpeed;

				targetSpeed = (uint16_t)g_curCraft->commandedSpeed;
				if (targetSpeed == 0 || motionFrac != 0xffffu || g_objectTable[slot].playerOwnerIdx != -1) {
					uint16_t maxSpeed;
					int16_t enginePowerMargin;

					maxSpeed = (uint16_t)g_curCraft->aiFlight.maxSpeedCache;
					enginePowerMargin = (int16_t)(6 - g_curCraft->laserRedirect - g_curCraft->shieldRedirect -
												  g_curCraft->beamLevel);
#ifdef XWA_MODERN
					/* A mod's weapon profile can change the
					   speed step. A mod can also give the TIE Fighter its
					   larger step without spare engine power. */
					{
						int step;

						if (g_objectTable[slot].objectType == OBJ_TIEBomber) {
							step = 0x1000;
						} else if (g_objectTable[slot].objectType == OBJ_TIEFighter &&
								   (enginePowerMargin > 0 ||
									XwaMissionSettings_TieFighterEnergyStepAlwaysHigh())) {
							step = 0x3000;
						} else {
							step = 0x2000;
						}
						maxSpeed +=
							enginePowerMargin *
							MATH2_fraction(maxSpeed, (uint16_t)XwaWeaponStats_EnergySpeedStep(slot, step));
					}
#else
					if (g_objectTable[slot].objectType == OBJ_TIEBomber) {
						maxSpeed += enginePowerMargin * MATH2_fraction(maxSpeed, 0x1000u);
					} else if (g_objectTable[slot].objectType == OBJ_TIEFighter && enginePowerMargin > 0) {
						maxSpeed += enginePowerMargin * MATH2_fraction(maxSpeed, 0x3000u);
					} else {
						maxSpeed += enginePowerMargin * MATH2_fraction(maxSpeed, 0x2000u);
					}
#endif
					targetSpeed = (uint16_t)MATH2_fraction(maxSpeed, motionFrac);
					if (g_curCraft->slamActive != 0) {
						targetSpeed = (uint16_t)(targetSpeed << 1);
					}
				}

				if (g_players[g_localPlayer].objectIndex == slot) {
					g_forceFeedbackLocalSpeedSnapshot.targetSpeed = targetSpeed;
				}
				if (targetSpeed < g_objectTable[slot].mobj->speed) {
					uint32_t speedDelta;

					speedDelta = (uint32_t)(g_objectTable[slot].mobj->speed - targetSpeed);
					if (speedDelta < 200u) {
						Flight_SlewObjectSpeedTowardTarget(slot, targetSpeed, 1, motionFrac);
					} else {
						Flight_DecelerateHyperspaceSpeed(slot, speedDelta / 3u);
					}
				} else {
					Flight_SlewObjectSpeedTowardTarget(slot, targetSpeed, 1, motionFrac);
				}
				break;
			}

			case CRAFT_STATE_2:
				if (g_objectTable[slot].mobj->speed > 0u) {
					Flight_DecelerateHyperspaceSpeed(slot, 20);
				}
				break;

			case CRAFT_STATE_1:
			case CRAFT_STATE_DYING:
			case CRAFT_STATE_DESTROYED:
				if (g_objectTable[slot].mobj->speed > (uint16_t)g_curCraft->aiFlight.maxSpeedCache) {
					Flight_DecelerateHyperspaceSpeed(
						slot,
						(g_objectTable[slot].mobj->speed - (uint16_t)g_curCraft->aiFlight.maxSpeedCache) / 3);
				}
				/* Fall through: these modes clear the same AI motion state as mode 6. */

			case CRAFT_STATE_LEAVING_HYPERSPACE:
#ifdef XWA_MODERN
				/* An arrival at a set speed slows down to stop on its
				   point. */
				XwaCraftHyperspace_StepArrivalSpeed(slot);
#endif
				g_curCraft->aiFlight.climbState = 0;
				g_curCraft->aiFlight.diveState = 0;
				g_curCraft->aiFlight.enterFlag = 0;
				g_curCraft->aiFlight.headingState = 0;
				break;

			case CRAFT_STATE_ENTERING_HYPERSPACE:
				if (g_curCraft->workingSubsystems != 0) {
#ifdef XWA_MODERN
					/* A departure at a set speed has its own acceleration. */
					if (!XwaCraftHyperspace_StepDeparture(slot))
#endif
						Flight_AccelerateHyperspaceSpeed(slot, 1500);
				} else {
					if (g_objectTable[slot].mobj->speed > 0u) {
						Flight_DecelerateHyperspaceSpeed(slot, 20);
					}
					if (g_objectTable[slot].mobj->speed == 0) {
						g_curCraft->craftState = CRAFT_STATE_NORMAL;
					}
				}
				break;

			default:
				break;
		}

		if (oldPitch != g_objectTable[slot].pitch || oldYaw != g_objectTable[slot].yaw ||
			oldRoll != g_objectTable[slot].roll) {
			g_objectTable[slot].mobj->moveVectorDirty = 1;
			g_objectTable[slot].mobj->orientMatrixDirty = 1;
		}

		if (g_curCraft->carriedObjectIndex != 0xffffu) {
			uint16_t carriedIdx;

			carriedIdx = g_curCraft->carriedObjectIndex;
			if (g_objectTable[carriedIdx].mobj != NULL) {
				g_objectTable[carriedIdx].pitch = g_objectTable[slot].pitch;
				g_objectTable[carriedIdx].yaw = g_objectTable[slot].yaw;
				g_objectTable[carriedIdx].roll = g_objectTable[slot].roll;
				g_objectTable[carriedIdx].angleD = g_objectTable[slot].angleD;
				g_objectTable[carriedIdx].mobj->moveVectorDirty = 1;
				g_objectTable[carriedIdx].mobj->orientMatrixDirty = 1;
			}
		}

		if (g_curCraft->nextLinkObjectIdx == 0xffffu) {
			CraftData* craft;
			uint16_t linkedObjIdx;
			uint16_t sourceObjIdx;
			uint16_t previousSourceIdx;

			craft = g_curCraft;
			linkedObjIdx = craft->linkedPrevObjectIdx;
			sourceObjIdx = slot;
			previousSourceIdx = slot;
			while (linkedObjIdx != 0xffffu) {
				uint16_t yawDelta;
				uint16_t yawMagnitude;

				g_objectTable[linkedObjIdx].pitch = g_objectTable[sourceObjIdx].pitch;
				yawMagnitude = (uint16_t)(g_objectTable[sourceObjIdx].yaw - g_objectTable[linkedObjIdx].yaw);
				yawDelta = yawMagnitude;
				if (yawMagnitude != 0) {
					uint8_t allowFineSlew;

					allowFineSlew = 0;
					if (yawMagnitude >= 0x8000u) {
						yawMagnitude = (uint16_t)-yawMagnitude;
					}
					if (yawMagnitude > 0x800u) {
						if (yawDelta > 0x8000u) {
							g_objectTable[linkedObjIdx].yaw =
								(uint16_t)(g_objectTable[sourceObjIdx].yaw + 0x800u);
						} else {
							g_objectTable[linkedObjIdx].yaw =
								(uint16_t)(g_objectTable[sourceObjIdx].yaw - 0x800u);
						}
					} else if (sourceObjIdx == slot && craft->aiFlight.turnState != 2) {
						allowFineSlew = 1;
					} else if (g_objectTable[previousSourceIdx].yaw == g_objectTable[sourceObjIdx].yaw &&
							   previousSourceIdx != sourceObjIdx) {
						allowFineSlew = 1;
					}

					if (allowFineSlew) {
						uint16_t step;

						step = (uint16_t)(g_elapsedTicks * (uint16_t)craft->aiFlight.turnRate / 236);
						step = (uint16_t)MATH2_fraction(step, (uint16_t)craft->aiFlight.turnAccel);
						step = (uint16_t)MATH2_fraction(step, (uint16_t)craft->aiFlight.turnStep);
						if (yawMagnitude < step) {
							g_objectTable[linkedObjIdx].yaw = g_objectTable[sourceObjIdx].yaw;
						} else if (yawDelta < 0x8000u) {
							g_objectTable[linkedObjIdx].yaw += step;
						} else {
							g_objectTable[linkedObjIdx].yaw -= step;
						}
					}
				}

				g_objectTable[linkedObjIdx].roll = g_objectTable[sourceObjIdx].roll;
				g_objectTable[linkedObjIdx].angleD = g_objectTable[sourceObjIdx].angleD;
				g_objectTable[linkedObjIdx].mobj->moveVectorDirty = 1;
				g_objectTable[linkedObjIdx].mobj->orientMatrixDirty = 1;
				previousSourceIdx = sourceObjIdx;
				sourceObjIdx = linkedObjIdx;
				linkedObjIdx = g_objectTable[linkedObjIdx].mobj->pCraft->linkedPrevObjectIdx;
			}
		}
	}

	g_simStepScale = (uint16_t)savedSimStepScale;
	g_elapsedTicks = (uint16_t)savedElapsedTicks;
}

// FUNCTION: XWA 0x42D3A0
void Flight_UpdateDivePulloutPitchTarget(int objectIdx) {
	AiController* ai;
	ObjectRecord* obj;
	int deltaZToAim;
	int pulloutThreshold;

	ai = pai_GetEffectiveAIController(g_curCraft);
	obj = &g_objectTable[objectIdx];
	deltaZToAim = obj->world_z - ai->aimPointZ;
	if (deltaZToAim >= 0 && deltaZToAim > 256) {
		if (obj->mobj->moveVectorDirty) {
			FVIEW_calcrotatemove(obj->pitch, obj->yaw, obj);
		}

		if (obj->genusId == 0) {
			pulloutThreshold = -3 * (int)g_simStepScale * (int)obj->mobj->moveZ;
		} else {
			pulloutThreshold = -2 * (int)g_simStepScale * (int)obj->mobj->moveZ;
		}

		if (deltaZToAim <= pulloutThreshold) {
			uint16_t currentPitch;

			currentPitch = obj->pitch;
			if (currentPitch > 0x4000u) {
				ai->targetZAngle = (uint16_t)((((int)currentPitch - 0x4000) >> 1) + 0x4000);
				g_curCraft->aiFlight.headingState = 1;
			}
		}
	} else {
		obj->pitch = 0x4000;
		g_curCraft->aiFlight.headingState = 0;
		g_curCraft->aiFlight.diveState = 2;
	}
}

// FUNCTION: XWA 0x4F6510
void Flight_StepSimToTime(int targetTimestamp) {
	int currentGameTime;
	char result;

	g_unusedFlightStepResetFlag = 0;
	g_filmPlaybackTimestampOverrideApplied = 0;
	Math_SetFpuSinglePrecisionMode();

	currentGameTime = g_gameTime;
	while (1) {
		uint8_t pauseState;
		uint8_t recordingState;
		int playbackHeaderStep;
		int pauseStateBeforeStep;

		pauseState = g_pauseState;
		if (pauseState == 1) {
			break;
		}

		g_flightStepRanThisFrame = 1;
		if (pauseState == 2) {
			pauseState = 1;
			g_pauseState = 1;
		}

		recordingState = g_filmRecording;
		g_flightSideEffectsEnabled = 1;
		g_elapsedTicks = (uint16_t)(targetTimestamp - currentGameTime);
		if (g_elapsedTicks < 1) {
			if (g_filmPlaybackMode == 0 && recordingState == 0) {
#ifdef XWA_MODERN
				XwaModernFlightTiming_BeginAdvance((uint16_t)g_elapsedTicks);
#endif
				Flight_AdvanceOneStep((int)(uint16_t)g_elapsedTicks + currentGameTime);
				return;
			}
			g_elapsedTicks = 1;
		}

		if ((int)(uint16_t)g_elapsedTicks > dtMs) {
			g_elapsedTicks = (uint16_t)dtMs;
		}

		playbackHeaderStep = 0;
		pauseStateBeforeStep = g_pauseState;
		if (!g_flightSimSideEffectsSuppressed) {
			if (recordingState == 2) {
				Film_WriteBytesBuffered(&g_gameTime, sizeof(g_gameTime));
				Film_WriteBytesBuffered(&g_elapsedTicks, sizeof(g_elapsedTicks));
				Film_WriteBytesBuffered(&targetTimestamp, sizeof(targetTimestamp));
				Film_WriteBytesBuffered(&dtMs, sizeof(dtMs));
				pauseState = g_pauseState;
				currentGameTime = g_gameTime;
			} else if (g_filmPlaybackMode == 2) {
				Film_ReadBytes(&g_gameTime, sizeof(g_gameTime));
				Film_ReadBytes(&g_elapsedTicks, sizeof(g_elapsedTicks));
				Film_ReadBytes(&targetTimestamp, sizeof(targetTimestamp));
				Film_ReadBytes(&dtMs, sizeof(dtMs));
				g_filmStepInputTimestamp = targetTimestamp;
				if (g_elapsedTicks == 0) {
					g_filmPlaybackMode = 4;
					g_elapsedTicks = 1;
					g_flightMissionEndPending = 1;
					return;
				}
				pauseState = g_pauseState;
				currentGameTime = g_gameTime;
			} else if (g_filmPlaybackMode == 1) {
				playbackHeaderStep = 1;
			} else if (recordingState == 1) {
				g_filmStepInputTimestamp = targetTimestamp;
			}
		}

		g_simStepScale = (uint16_t)(236 / (int)(uint16_t)g_elapsedTicks);
		if (g_simStepScale == 0) {
			g_simStepScale = 1;
		}
#ifdef XWA_MODERN
		XwaModernFlightTiming_BeginAdvance((uint16_t)g_elapsedTicks);
#endif
		if (g_filmPlaybackMode == 0 || pauseState != 0 || playbackHeaderStep) {
			g_filmPlaybackStepCatchupTicks = 0;
		} else {
			g_filmPlaybackStepCatchupTicks += (int)Time_GetSimStepDelta();
#ifdef XWA_MODERN
			/* The original waits here until the real time of the recorded step
			   has passed. The port's clock only moves between host ticks, so
			   that loop would never end. Instead, the flight task waits for the
			   missing time before its next frame. The counter keeps the time
			   still owed (as a negative value), so that the next steps of this
			   frame add their own wait to it. */
			{
				const int waitTicks = (int)(uint16_t)g_elapsedTicks - g_filmPlaybackStepCatchupTicks;

				if (waitTicks > 0 && waitTicks < 0x1d8) {
					g_filmPlaybackStepCatchupTicks = -waitTicks;
					XwaFlightTask_DelayNextFrame(4000u * (uint32_t)waitTicks);
				} else {
					g_filmPlaybackStepCatchupTicks = 0;
				}
			}
			currentGameTime = g_gameTime;
#else
			if ((uint32_t)(uint16_t)g_elapsedTicks - (uint32_t)g_filmPlaybackStepCatchupTicks < 0x1d8u &&
				(uint32_t)g_filmPlaybackStepCatchupTicks < (uint16_t)g_elapsedTicks) {
				do {
					g_filmPlaybackStepCatchupTicks += (int)Time_GetSimStepDelta();
				} while ((uint32_t)g_filmPlaybackStepCatchupTicks < (uint16_t)g_elapsedTicks);
			}
			currentGameTime = g_gameTime;
			g_filmPlaybackStepCatchupTicks = 0;
#endif
		}

		Flight_AdvanceOneStep((int)(uint16_t)g_elapsedTicks + currentGameTime);
		if (g_filmPlaybackMode == 2) {
			Pause_ProcessInput();
		}

		result = (char)g_filmStepInputTimestamp;
		if (g_filmPlaybackMode != 0 && g_pauseState == 0 && pauseStateBeforeStep != 0) {
			targetTimestamp = g_filmStepInputTimestamp;
			g_inputTimestamp = g_filmStepInputTimestamp;
			g_filmPlaybackTimestampOverrideApplied = 1;
			g_filmPlaybackStepCatchupTicks = 0;
		}

		if (g_filmPlaybackMode == 3) {
			g_flightMissionEndPending = 1;
		} else if (playbackHeaderStep == 1) {
			targetTimestamp = g_filmStepInputTimestamp;
			g_inputTimestamp = g_filmStepInputTimestamp;
		}

		if (g_flightSimSideEffectsSuppressed || g_flightMissionEndPending != 1) {
#ifdef XWA_MODERN
			XwaModernAiCadence modernAi;
#endif

			Mission_UpdateFlightGroupArrivals();
			Flight_UpdateTimers();
#ifdef XWA_MODERN
			modernAi = XwaModernFlightTiming_BeginAiAdvance((uint16_t)g_elapsedTicks);
#endif
			{
				int simStepScale;

				simStepScale = (uint16_t)g_simStepScale;
				++g_fpsSampleRingIndex;
				g_fpsSampleHistory[g_fpsSampleRingIndex] = (float)simStepScale;
				if (g_fpsSampleRingIndex == 4) {
					g_fpsSampleRingIndex = 0;
				}
			}

			for (regionIdx = 0; (unsigned int)regionIdx < (unsigned int)g_activeMissionRegionCount;
				 ++regionIdx) {
				uint32_t objectIdx;

				g_flightSideEffectsEnabled = regionIdx == g_players[g_localPlayer].regionIndex;
				Mission_SetActiveRegionObjectRanges(regionIdx);
#ifdef XWA_MODERN
				XwaCraftSlots_BeginRegionStep();
				if (!XwaModernFlightTiming_IsHighRate()) {
					pai_UpdateAllCraftAI();
				} else if (modernAi.due) {
					XwaAiTurns_UpdateAllCraftAI(modernAi.elapsed_ticks);
				}
#else
				pai_UpdateAllCraftAI();
#endif
				Flight_UpdateFighterWarnings(0);
				fsfx_UpdateNearbyWeaponLoop();

				objectIdx = g_activeRegionObjectSlotStart;
				while (objectIdx < g_activeRegionCraftObjectSlotEnd) {
					if (g_objectTable[objectIdx].objectType != OBJ_None) {
						CraftData* craft;
						AiController* ai;

						craft = g_objectTable[objectIdx].mobj->pCraft;
						g_curCraft = craft;
						ai = &craft->aiController;
#ifdef XWA_MODERN
						if (modernAi.due) {
							uint16_t aiElapsedTicks;

							aiElapsedTicks = modernAi.elapsed_ticks;
							if (ai->thinkTimer != 0) {
								ai->thinkTimer -= aiElapsedTicks;
								craft = g_curCraft;
							}
							if (ai->maneuverTimer != 0) {
								ai->maneuverTimer -= aiElapsedTicks;
								if (ai->maneuverTimer < 0) {
									ai->maneuverTimer = 0;
								}
								craft = g_curCraft;
							}
							if (ai->aiPlanState != 0) {
								ai->aiPlanState -= aiElapsedTicks;
								if (ai->aiPlanState < 0) {
									ai->aiPlanState = 0;
								}
								craft = g_curCraft;
							}
						}
#else
						if (ai->thinkTimer != 0) {
							ai->thinkTimer -= (uint16_t)g_elapsedTicks;
							craft = g_curCraft;
						}
						if (ai->maneuverTimer != 0) {
							ai->maneuverTimer -= (uint16_t)g_elapsedTicks;
							if (ai->maneuverTimer < 0) {
								ai->maneuverTimer = 0;
							}
							craft = g_curCraft;
						}
						if (ai->aiPlanState != 0) {
							ai->aiPlanState -= (uint16_t)g_elapsedTicks;
							if (ai->aiPlanState < 0) {
								ai->aiPlanState = 0;
							}
							craft = g_curCraft;
						}
#endif
						if (craft->weaponFireInhibitTimer != 0) {
							uint16_t oldTimer;

							oldTimer = craft->weaponFireInhibitTimer;
							craft->weaponFireInhibitTimer = (uint16_t)(oldTimer - g_elapsedTicks);
							craft = g_curCraft;
							if (craft->weaponFireInhibitTimer > oldTimer) {
								craft->weaponFireInhibitTimer = 0;
								craft = g_curCraft;
							}
						}
						if (craft->cmFireCooldownTimer != 0) {
							craft->cmFireCooldownTimer =
								(uint16_t)(craft->cmFireCooldownTimer - g_elapsedTicks);
							craft = g_curCraft;
							if ((int16_t)craft->cmFireCooldownTimer < 0) {
								craft->cmFireCooldownTimer = 0;
								craft = g_curCraft;
							}
						}
						{
							unsigned int weaponIdx;

							for (weaponIdx = 0; weaponIdx < craft->laserSlotCount; ++weaponIdx) {
								if (craft->warheadData[weaponIdx].turretRetargetCooldownTimer > 0) {
									craft->warheadData[weaponIdx].turretRetargetCooldownTimer =
										(int16_t)(craft->warheadData[weaponIdx].turretRetargetCooldownTimer -
												  (uint16_t)g_elapsedTicks);
									craft = g_curCraft;
								}
								if (craft->warheadData[weaponIdx].turretRotBucket > 0) {
									craft->warheadData[weaponIdx].turretRotBucket =
										(int16_t)(craft->warheadData[weaponIdx].turretRotBucket -
												  (uint16_t)g_elapsedTicks);
									craft = g_curCraft;
								}
							}
						}
					}
					++objectIdx;
				}

				Flight_UpdateCraftSteeringAndSpeed();
				collide_collisions();
#ifdef XWA_MODERN
				/* Moves the articulated parts of the world: the
				   players' warheads bays, then the region's cargo clamps
				   and hangar doors. */
				XwaArticulation_StepWorld();
#endif
				if (!g_flightSimSideEffectsSuppressed && g_flightMissionEndPending == 1) {
					break;
				}
				Object_UpdateLifetimeAndMovement();
				laser_weaponsfire();
				FlightObject_UpdateSpecialBehavior();
				if (!g_flightSimSideEffectsSuppressed && g_flightMissionEndPending == 1) {
					break;
				}
			}

#ifdef XWA_MODERN
			XwaCraftSlots_EndStep();
#endif
			g_flightSideEffectsEnabled = 1;
			FlightObject_UpdateDebrisAndTransientAnimations();
#ifdef XWA_MODERN
			XwaCraftSounds_UpdateAmbient();
#endif
			if (g_useHardware3D) {
#ifdef XWA_MODERN
				/* The port simulates many more steps again in multiplayer than the original. The marks
				   aren't part of the saved world, so they would disappear too early. */
				if (!g_flightSimSideEffectsSuppressed &&
					XwaModernFlightTiming_AdvanceGlowMarkAnimation((uint16_t)g_elapsedTicks)) {
#endif
					GlowMark_UpdateActivePatches();
#ifdef XWA_MODERN
				}
#endif
			}
			Player_ValidateAllCurrentTargets();
			Player_UpdateParticipationState();
			if (g_flightSimSideEffectsSuppressed || g_flightMissionEndPending != 1) {
				Mission_UpdateLogic();
				if (!g_provingGroundsModeActive) {
					Mfd_UpdateCommandMenuTargets();
				}
				Mission_SetActiveRegionObjectRanges(g_players[g_localPlayer].regionIndex);
				Hud_UpdateFlightMessagePanes();
				Flight_UpdateDynamicMusicState();
				ForceFeedback_UpdateActiveEffects((uint16_t)g_elapsedTicks);
				fsfx_UpdateVoiceQueue();
				fsfx_UpdatePlayerEngineLoop();
				fsfx_UpdateFlightSfx();
				fsfx_UpdateMissileThreatWarning();
				result = (char)g_provingGroundsModeActive;
				if (g_provingGroundsModeActive) {
					result = (char)Yard_UpdateChallengeTick((uint16_t)g_elapsedTicks);
				}
				currentGameTime = (uint16_t)g_elapsedTicks + g_gameTime;
				g_gameTime = currentGameTime;
#ifdef XWA_MODERN
				/* pick the effects and lifetimes of the explosions made in this step, now that their records
				   are complete */
				XwaEffectRecords_PickEffects((uint16_t)g_elapsedTicks);
				XwaEffectRecords_AdvanceTicks((uint16_t)g_elapsedTicks);
				/* --state-hash-out: hashes the state at the end of each film step. */
				XwaFilmBenchmark_NoteSimStep();
#endif
				if (currentGameTime < targetTimestamp) {
					continue;
				}
			}
		}

		return;
	}

	Pause_ProcessInput();
	if (g_filmPlaybackMode != 0 && g_pauseState == 0) {
		g_filmPlaybackTimestampOverrideApplied = 1;
		targetTimestamp = g_filmStepInputTimestamp;
		g_inputTimestamp = g_filmStepInputTimestamp;
		g_filmPlaybackStepCatchupTicks = 0;
		(void)targetTimestamp;
	}
	Music_Update();
}

// FUNCTION: XWA 0x4F6B70
void Flight_AdvanceOneStep(int targetTimestamp) {
	uint32_t loopIdx;
	int inputCursor[8];
	int sideEffectsAllowed;
	int headerValue;
	int frameCount;
	InputFrame* frame;
	char buffer[1024];

	if (!g_flightSimSideEffectsSuppressed) {
		if (g_filmPlaybackMode == 0) {
			if (g_filmRecording == 1) {
				int savedCraftId;
#ifdef XWA_MODERN
				XwaFile* missionFile;
#else
				FILE* missionFile;
#endif

				{
					uint32_t frameDelta;

					frameDelta = Time_GetFrameDelta();
					g_filmRecording = 2;
					g_inputTimestamp = (int)frameDelta + g_inputTimestamp;
				}

				if (g_pilotData.missionDirectoryId == MISSION_DIRECTORY_TOUR) {
					headerValue = g_currentCdDisk;
					Film_WriteBytesBuffered(&headerValue, 2u);
				} else {
					headerValue = 2;
					Film_WriteBytesBuffered(&headerValue, 2u);
				}
#ifdef XWA_MODERN
				/* Version 6: the port's state block follows the header
				   (XwaFilmState_Write). Version 7: the object table's layout
				   comes before the world state (XwaFilmState_WriteLayout).
				   Version 8: the world state's records have the original's
				   byte layout; versions 6 and 7 wrote them in another order.
				   Version 9: the Death Star state has the original's layout. */
				headerValue = 9;
#else
				headerValue = 5;
#endif
				Film_WriteBytesBuffered(&headerValue, 2u);
				Film_WriteBytesBuffered(g_currentMissionFile, sizeof(g_currentMissionFile));

				{
					int filmCraftId;

					filmCraftId =
						Craft_FindCraftTypeForObjectType((unsigned short)g_cockpitObjectTypeForFilmHeader);
					savedCraftId = g_pilotData.networkPlayers[0].craftId;
					g_pilotData.networkPlayers[0].craftId = filmCraftId;
				}
				Film_WriteBytesBuffered(&g_pilotData, sizeof(g_pilotData));
				g_pilotData.networkPlayers[0].craftId = savedCraftId;
				Film_WriteBytesBuffered(&g_flightDifficulty, sizeof(g_flightDifficulty));
				Film_WriteBytesBuffered(&g_flightCollisionsEnabled, sizeof(g_flightCollisionsEnabled));

#ifdef XWA_MODERN
				missionFile = File_Open(AERON_VFS_ROOT_ASSET, g_currentMissionFile, "rb");
#else
				missionFile = fopen(g_currentMissionFile, "rb");
				if (missionFile == NULL) {
					strcpy(buffer, "D:\\");
					strcat(buffer, g_currentMissionFile);
					buffer[0] = File_GetCdDriveLetter();
					missionFile = fopen(buffer, "rb");
				}
#endif
				if (missionFile == NULL) {
					g_filmRecording = 0;
#ifdef XWA_MODERN
					File_Close(g_filmFile);
#else
					fclose((FILE*)g_filmFile);
#endif
					g_filmFile = NULL;
				} else {
					int allocatedWorldState;
					size_t bytesRead;

#ifdef XWA_MODERN
					File_Seek(missionFile, 0, SEEK_END);
					loopIdx = (uint32_t)File_Tell(missionFile);
					File_Seek(missionFile, 0, SEEK_SET);
#else
					fseek(missionFile, 0, SEEK_END);
					loopIdx = (uint32_t)ftell(missionFile);
					fseek(missionFile, 0, SEEK_SET);
#endif
					Film_WriteBytesBuffered(&loopIdx, sizeof(loopIdx));
					while (1) {
						bytesRead = File_ReadPartial(missionFile, buffer, sizeof(buffer));
						loopIdx = (uint32_t)Film_WriteBytesBuffered(buffer, bytesRead);
						if (bytesRead != sizeof(buffer)) {
							break;
						}
						if (loopIdx == 0) {
							g_filmRecording = 0;
#ifdef XWA_MODERN
							File_Close(g_filmFile);
#else
							fclose((FILE*)g_filmFile);
#endif
							g_filmFile = NULL;
							break;
						}
					}
#ifdef XWA_MODERN
					File_Close(missionFile);
#else
					fclose(missionFile);
#endif

					allocatedWorldState = 0;
					if (g_worldStateBuffer == NULL) {
						size_t bufferSize;
						unsigned int baseSize;

						allocatedWorldState = 1;
						baseSize = 41u * g_regionObjectSlotEnd + 229u * g_regionMainObjectSlotsTotal +
								   10u * (g_projectileObjectSlotsTotal +
										  402u * (uint32_t)(int16_t)g_missionHeader.numFlightGroups) +
								   114u * g_mobileObjectCharDataCount;
						bufferSize = baseSize + 1017u * g_craftObjectSlotsTotal + 20778u;
						if (g_provingGroundsModeActive != 0) {
							bufferSize += 3964u;
						}
						GameRand_GetPrimarySeed();
						bufferSize += 3023u * (uint32_t)g_flightPlayerCount + 22086u;
#ifdef XWA_MODERN
						bufferSize += XwaWorldState_ExtensionCapacity();
#endif

						g_worldStateHandle = Memory_AllocHandle("WORLDSTATEDATA", bufferSize);
#ifdef XWA_MODERN
						g_xwaWorldStateBufferCapacity = bufferSize;
#endif
						if (g_worldStateHandle == 0) {
							FeDiskIo_FatalError(0);
						}
						g_worldStateBuffer = (uint8_t*)Memory_LockHandle(g_worldStateHandle);
						g_worldStateDupHandle = Memory_AllocHandle("DUPWORLDSTATEDATA", bufferSize);
						if (g_worldStateDupHandle == 0) {
							FeDiskIo_FatalError(0);
						}
						g_worldStateDupBuffer = (uint8_t*)Memory_LockHandle(g_worldStateDupHandle);
					}

					Flight_SaveWorldState();
#ifdef XWA_MODERN
					XwaFilmState_WriteLayout();
#endif
					loopIdx = (uint32_t)g_worldStateSize;
					Film_WriteBytesBuffered(&loopIdx, sizeof(loopIdx));
					Film_WriteBytesBuffered(g_worldStateBuffer, loopIdx);
					if (allocatedWorldState) {
						Memory_FreeHandle("WORLDSTATEDATA", g_worldStateHandle);
						g_worldStateHandle = 0;
						g_worldStateBuffer = NULL;
						Memory_FreeHandle("DUPWORLDSTATEDATA", g_worldStateDupHandle);
						g_worldStateDupHandle = 0;
						g_worldStateDupBuffer = NULL;
					}

					if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_DEATH_STAR) {
						DeathStar_WriteFilmStateBlock();
					}
					Hangar_FilmWriteSceneObjectState();

					for (loopIdx = 0; (int)loopIdx < (int)g_activeMissionRegionCount; ++loopIdx) {
						if (g_deathStarSuperlaserRegions[loopIdx].enabled) {
#ifdef XWA_MODERN
							XwaDeathStar_WriteFilmSuperlaser(&g_deathStarSuperlaserRegions[loopIdx]);
#else
							Film_WriteBytesBuffered(&g_deathStarSuperlaserRegions[loopIdx],
													sizeof(g_deathStarSuperlaserRegions[loopIdx]));
#endif
						}
					}

					Film_WriteBytesBuffered(&g_modelTextureOverrideNextSlot,
											sizeof(g_modelTextureOverrideNextSlot));
					for (loopIdx = 0; (int)loopIdx < 32; ++loopIdx) {
						Film_WriteBytesBuffered(&g_modelTextureOverrideSlots[loopIdx].objectType,
												sizeof(g_modelTextureOverrideSlots[loopIdx].objectType));
					}

					Film_WriteBytesBuffered(&g_escapePodPilotFlightGroupIdx,
											sizeof(g_escapePodPilotFlightGroupIdx));
					if (g_escapePodPilotFlightGroupIdx != -1) {
						Film_WriteBytesBuffered(
							&g_missionFlightGroups[g_escapePodPilotFlightGroupIdx],
							sizeof(g_missionFlightGroups[g_escapePodPilotFlightGroupIdx]));
					}
					Film_WriteBytesBuffered(&g_debrisDensityLevel, sizeof(g_debrisDensityLevel));
					Film_WriteBytesBuffered(
						&g_missionFlightGroups[g_players[g_localPlayer].boundFlightGroupIdx].fg.status1,
						sizeof(
							g_missionFlightGroups[g_players[g_localPlayer].boundFlightGroupIdx].fg.status1));
					Film_WriteBytesBuffered(
						&g_missionFlightGroups[g_players[g_localPlayer].boundFlightGroupIdx].fg.status2,
						sizeof(
							g_missionFlightGroups[g_players[g_localPlayer].boundFlightGroupIdx].fg.status2));

					loopIdx = GameRand_GetSecondarySeed();
					Film_WriteBytesBuffered(&loopIdx, sizeof(loopIdx));
					Film_WriteBytesBuffered(g_playerFlightTransientTimers,
											sizeof(g_playerFlightTransientTimers));
					Film_WriteBytesBuffered(&g_selectedMusicState, sizeof(g_selectedMusicState));
					Film_WriteBytesBuffered(&g_currentMusicState, sizeof(g_currentMusicState));
					Film_WriteBytesBuffered(&g_musicCombatSeen, 1u);
					Film_WriteBytesBuffered(&g_setMusicState, sizeof(g_setMusicState));
					Film_WriteBytesBuffered(&g_seatEyeOffset[0], sizeof(g_seatEyeOffset[0]));
					Film_WriteBytesBuffered(&g_seatEyeOffset[1], sizeof(g_seatEyeOffset[1]));
					Film_WriteBytesBuffered(&g_seatEyeOffset[2], sizeof(g_seatEyeOffset[2]));
					Film_WriteBytesBuffered(&g_projOffsetY, sizeof(g_projOffsetY));
					Film_WriteBytesBuffered(&g_collisionSegmentStartWorldX,
											sizeof(g_collisionSegmentStartWorldX));
					Film_WriteBytesBuffered(&g_collisionSegmentStartWorldY,
											sizeof(g_collisionSegmentStartWorldY));
					Film_WriteBytesBuffered(&g_collisionSegmentStartWorldZ,
											sizeof(g_collisionSegmentStartWorldZ));
					Film_WriteBytesBuffered(&g_collisionProbeWorldX, sizeof(g_collisionProbeWorldX));
					Film_WriteBytesBuffered(&g_collisionProbeWorldY, sizeof(g_collisionProbeWorldY));
					Film_WriteBytesBuffered(&g_collisionProbeWorldZ, sizeof(g_collisionProbeWorldZ));
					Film_WriteBytesBuffered(&g_collisionSweepStartX, sizeof(g_collisionSweepStartX));
					Film_WriteBytesBuffered(&g_collisionSweepStartY, sizeof(g_collisionSweepStartY));
					Film_WriteBytesBuffered(&g_collisionSweepStartZ, sizeof(g_collisionSweepStartZ));
					Film_WriteBytesBuffered(&g_collisionSweepEndX, sizeof(g_collisionSweepEndX));
					Film_WriteBytesBuffered(&g_collisionSweepEndY, sizeof(g_collisionSweepEndY));
					Film_WriteBytesBuffered(&g_collisionSweepEndZ, sizeof(g_collisionSweepEndZ));
					Film_WriteBytesBuffered(&g_collisionHitOffsetX, sizeof(g_collisionHitOffsetX));
					Film_WriteBytesBuffered(&g_collisionHitOffsetY, sizeof(g_collisionHitOffsetY));
					Film_WriteBytesBuffered(&g_collisionHitOffsetZ, sizeof(g_collisionHitOffsetZ));
					Film_WriteBytesBuffered(&g_inHangarReady, sizeof(g_inHangarReady));
					Film_WriteBytesBuffered(&g_gameTime, sizeof(g_gameTime));
					Film_WriteBytesBuffered(&g_elapsedTicks, sizeof(g_elapsedTicks));
					Film_WriteBytesBuffered(&g_filmStepInputTimestamp, sizeof(g_filmStepInputTimestamp));
					Film_WriteBytesBuffered(&targetTimestamp, sizeof(targetTimestamp));
					Film_WriteBytesBuffered(&dtMs, sizeof(dtMs));
#ifdef XWA_MODERN
					XwaFilmState_Write();
					/* The film starts here. The cadences of the high-rate
					   timing and the fractions of turret aim aren't in the
					   film, so recording and playback both start them again
					   from 0 at this step. */
					XwaModernFlightTiming_RestartCadence((uint16_t)g_elapsedTicks);
					XwaHighRateMotion_Reset();
					XwaHangarMotion_RestartCadence();
#endif
				}
				Time_GetFrameDelta();
			}
		} else if (g_filmPlaybackMode == 1) {
			int allocatedWorldState;

			g_inputTimestamp = (int)Time_GetFrameDelta() + g_inputTimestamp;
			Film_SeekPastEmbeddedMissionData();

			allocatedWorldState = 0;
			if (g_worldStateBuffer == NULL) {
				size_t bufferSize;
				unsigned int baseSize;

				allocatedWorldState = 1;
				baseSize = 41u * g_regionObjectSlotEnd + 229u * g_regionMainObjectSlotsTotal +
						   10u * (g_projectileObjectSlotsTotal +
								  402u * (uint32_t)(int16_t)g_missionHeader.numFlightGroups) +
						   114u * g_mobileObjectCharDataCount;
				bufferSize = baseSize + 1017u * g_craftObjectSlotsTotal + 20778u;
				if (g_provingGroundsModeActive != 0) {
					bufferSize += 3964u;
				}
				GameRand_GetPrimarySeed();
				bufferSize += 3023u * (uint32_t)g_flightPlayerCount + 22086u;
#ifdef XWA_MODERN
				bufferSize += XwaWorldState_ExtensionCapacity();
#endif

				g_worldStateHandle = Memory_AllocHandle("WORLDSTATEDATA", bufferSize);
#ifdef XWA_MODERN
				g_xwaWorldStateBufferCapacity = bufferSize;
#endif
				if (g_worldStateHandle == 0) {
					FeDiskIo_FatalError(0);
				}
				g_worldStateBuffer = (uint8_t*)Memory_LockHandle(g_worldStateHandle);
				g_worldStateDupHandle = Memory_AllocHandle("DUPWORLDSTATEDATA", bufferSize);
				if (g_worldStateDupHandle == 0) {
					FeDiskIo_FatalError(0);
				}
				g_worldStateDupBuffer = (uint8_t*)Memory_LockHandle(g_worldStateDupHandle);
			}

#ifdef XWA_MODERN
			/* A world state saved with another layout of the object table
			   can't be restored into this one. The playback stops, and the
			   film reads nothing more. */
			if ((uint16_t)g_filmVersion == 6u || (uint16_t)g_filmVersion == 7u) {
				/* Versions 6 and 7 wrote the world state's records in an
				   order of their own, which can't be restored. */
				Aeron_LogError("xwa.film",
							   "film: version %d was recorded by an older OpenXWA with another world state "
							   "layout; record it again",
							   (int)g_filmVersion);
				g_filmPlaybackMode = 3;
			} else if ((uint16_t)g_filmVersion == 8u &&
					   g_missionHeader.body.missionType == XWA_MISSION_TYPE_DEATH_STAR) {
				Aeron_LogError("xwa.film",
							   "film: version 8 was recorded by an older OpenXWA with another layout of "
							   "the Death Star state; record it again");
				g_filmPlaybackMode = 3;
			} else if ((uint16_t)g_filmVersion >= 8u && !XwaFilmState_ReadLayout()) {
				g_filmPlaybackMode = 3;
			}
			if (g_filmPlaybackMode != 3) {
				Film_ReadBytes(&loopIdx, sizeof(loopIdx));
				if (loopIdx > g_xwaWorldStateBufferCapacity) {
					Aeron_LogError("xwa.film",
								   "film: its world state of %u bytes doesn't fit the buffer of %u bytes",
								   loopIdx, (unsigned)g_xwaWorldStateBufferCapacity);
					g_filmPlaybackMode = 3;
				}
			}
			if (g_filmPlaybackMode != 3) {
				Film_ReadBytes(g_worldStateBuffer, loopIdx);
				/* The restore reads the extension block up to this size. */
				g_worldStateSize = (int)loopIdx;
				/* A film from the original game can have larger craft records
				   (XWAU's hook_opt_limit). Convert them to stock records first. */
				if ((uint16_t)g_filmVersion <= 5u &&
					!XwaOriginalFilm_ConvertWorldState(g_worldStateBuffer, &g_worldStateSize)) {
					g_filmPlaybackMode = 3;
				} else {
					Flight_RestoreWorldState();
					/* The lights come from the backdrops of the player's
					   region, and the mission load set them for the region
					   the mission starts in. A film recorded after a jump
					   starts in another region, and the original kept the
					   lights of the first one. Set them as a jump does. */
					FlightLight_ClearDirectionalLights();
					FlightLight_AddCurrentRegionBackdropLights();
				}
			}
#else
			Film_ReadBytes(&loopIdx, sizeof(loopIdx));
			Film_ReadBytes(g_worldStateBuffer, loopIdx);
			Flight_RestoreWorldState();
#endif
			if (allocatedWorldState) {
				Memory_FreeHandle("WORLDSTATEDATA", g_worldStateHandle);
				g_worldStateHandle = 0;
				g_worldStateBuffer = NULL;
				Memory_FreeHandle("DUPWORLDSTATEDATA", g_worldStateDupHandle);
				g_worldStateDupHandle = 0;
				g_worldStateDupBuffer = NULL;
			}

			if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_DEATH_STAR) {
				DeathStar_ReadFilmStateBlock();
			}
			Hangar_FilmReadSceneObjectState();

			for (loopIdx = 0; (int)loopIdx < (int)g_activeMissionRegionCount; ++loopIdx) {
				if (g_deathStarSuperlaserRegions[loopIdx].enabled) {
#ifdef XWA_MODERN
					XwaDeathStar_ReadFilmSuperlaser(&g_deathStarSuperlaserRegions[loopIdx]);
#else
					Film_ReadBytes(&g_deathStarSuperlaserRegions[loopIdx],
								   sizeof(g_deathStarSuperlaserRegions[loopIdx]));
#endif
				}
			}

			if (g_filmVersion != 0) {
				Film_ReadBytes(&g_modelTextureOverrideNextSlot, sizeof(g_modelTextureOverrideNextSlot));
				for (loopIdx = 0; (int)loopIdx < 32; ++loopIdx) {
					Film_ReadBytes(&g_modelTextureOverrideSlots[loopIdx].objectType,
								   sizeof(g_modelTextureOverrideSlots[loopIdx].objectType));
					if (g_modelTextureOverrideSlots[loopIdx].objectType != 0) {
						ModelMesh_AssignDebrisTexSlot(
							(ObjectTypeId)g_modelTextureOverrideSlots[loopIdx].objectType, (uint16_t)loopIdx);
					}
				}
			}

			if ((uint16_t)g_filmVersion > 1u) {
				Film_ReadBytes(&g_escapePodPilotFlightGroupIdx, sizeof(g_escapePodPilotFlightGroupIdx));
				if (g_escapePodPilotFlightGroupIdx != -1) {
					Film_ReadBytes(&g_missionFlightGroups[g_escapePodPilotFlightGroupIdx],
								   sizeof(g_missionFlightGroups[g_escapePodPilotFlightGroupIdx]));
				}
			}
			if ((uint16_t)g_filmVersion > 2u) {
				Film_ReadBytes(&g_debrisDensityLevel, sizeof(g_debrisDensityLevel));
			}
			if ((uint16_t)g_filmVersion > 3u) {
				Film_ReadBytes(
					&g_missionFlightGroups[g_players[g_localPlayer].boundFlightGroupIdx].fg.status1,
					sizeof(g_missionFlightGroups[g_players[g_localPlayer].boundFlightGroupIdx].fg.status1));
				Film_ReadBytes(
					&g_missionFlightGroups[g_players[g_localPlayer].boundFlightGroupIdx].fg.status2,
					sizeof(g_missionFlightGroups[g_players[g_localPlayer].boundFlightGroupIdx].fg.status2));
			}

			Film_ReadBytes(&loopIdx, sizeof(loopIdx));
			GameRand_SetSecondarySeed((int16_t)loopIdx);
			Film_ReadBytes(g_playerFlightTransientTimers, sizeof(g_playerFlightTransientTimers));
			Film_ReadBytes(&g_selectedMusicState, sizeof(g_selectedMusicState));
			Film_ReadBytes(&g_currentMusicState, sizeof(g_currentMusicState));
			g_currentMusicState = MUSIC_STATE_NONE;
			Film_ReadBytes(&g_musicCombatSeen, 1u);
			Film_ReadBytes(&g_setMusicState, sizeof(g_setMusicState));
			Film_ReadBytes(&g_seatEyeOffset[0], sizeof(g_seatEyeOffset[0]));
			Film_ReadBytes(&g_seatEyeOffset[1], sizeof(g_seatEyeOffset[1]));
			Film_ReadBytes(&g_seatEyeOffset[2], sizeof(g_seatEyeOffset[2]));
			Film_ReadBytes(&g_projOffsetY, sizeof(g_projOffsetY));
			Film_ReadBytes(&g_collisionSegmentStartWorldX, sizeof(g_collisionSegmentStartWorldX));
			Film_ReadBytes(&g_collisionSegmentStartWorldY, sizeof(g_collisionSegmentStartWorldY));
			Film_ReadBytes(&g_collisionSegmentStartWorldZ, sizeof(g_collisionSegmentStartWorldZ));
			Film_ReadBytes(&g_collisionProbeWorldX, sizeof(g_collisionProbeWorldX));
			Film_ReadBytes(&g_collisionProbeWorldY, sizeof(g_collisionProbeWorldY));
			Film_ReadBytes(&g_collisionProbeWorldZ, sizeof(g_collisionProbeWorldZ));
			Film_ReadBytes(&g_collisionSweepStartX, sizeof(g_collisionSweepStartX));
			Film_ReadBytes(&g_collisionSweepStartY, sizeof(g_collisionSweepStartY));
			Film_ReadBytes(&g_collisionSweepStartZ, sizeof(g_collisionSweepStartZ));
			Film_ReadBytes(&g_collisionSweepEndX, sizeof(g_collisionSweepEndX));
			Film_ReadBytes(&g_collisionSweepEndY, sizeof(g_collisionSweepEndY));
			Film_ReadBytes(&g_collisionSweepEndZ, sizeof(g_collisionSweepEndZ));
			Film_ReadBytes(&g_collisionHitOffsetX, sizeof(g_collisionHitOffsetX));
			Film_ReadBytes(&g_collisionHitOffsetY, sizeof(g_collisionHitOffsetY));
			Film_ReadBytes(&g_collisionHitOffsetZ, sizeof(g_collisionHitOffsetZ));
			Film_ReadBytes(&g_inHangarReady, sizeof(g_inHangarReady));
			Film_ReadBytes(&g_gameTime, sizeof(g_gameTime));
			Film_ReadBytes(&g_elapsedTicks, sizeof(g_elapsedTicks));
			Film_ReadBytes(&g_filmStepInputTimestamp, sizeof(g_filmStepInputTimestamp));
			Film_ReadBytes(&targetTimestamp, sizeof(targetTimestamp));
			Film_ReadBytes(&dtMs, sizeof(dtMs));
#ifdef XWA_MODERN
			if ((uint16_t)g_filmVersion > 5u) {
				XwaFilmState_Read();
			} else {
				XwaModernFlightTiming_UseOriginalFilmTiming();
			}
#endif

			g_inputTimestamp = g_filmStepInputTimestamp;
			if (g_elapsedTicks == 0) {
				g_elapsedTicks = 1;
				g_flightMissionEndPending = 1;
				g_filmPlaybackMode = 4;
				return;
			}

			g_simStepScale = (uint16_t)(236 / (int)g_elapsedTicks);
			if (g_simStepScale == 0) {
				g_simStepScale = 1;
			}
			g_mfdLeftNeedsRedraw = 1;
			g_mfdRightNeedsRedraw = 1;
			g_filmPlaybackMode = 2;
#ifdef XWA_MODERN
			/* As at the start of the recording. */
			XwaModernFlightTiming_RestartCadence((uint16_t)g_elapsedTicks);
			XwaHighRateMotion_Reset();
			XwaHangarMotion_RestartCadence();
#endif
			Time_GetFrameDelta();
		}
	}

	if (g_flightPlayerCount == 1) {
		sideEffectsAllowed = 1;
	} else {
		sideEffectsAllowed = g_flightSimSideEffectsSuppressed;
	}
	for (loopIdx = 0; (int)loopIdx < 8; ++loopIdx) {
		inputCursor[loopIdx] = 0;
		if (g_flightSimSideEffectsSuppressed) {
			continue;
		}

		if (g_filmRecording == 2) {
			if (g_players[loopIdx].connectedFlag) {
				InputFrame* playerHistory;

				playerHistory = g_inputHistory[loopIdx];
				frameCount = g_inputFrameCount[loopIdx];
				Film_WriteBytesBuffered(&frameCount, sizeof(frameCount));
				Film_WriteBytesBuffered(playerHistory,
										(size_t)frameCount * sizeof(g_inputHistory[loopIdx][0]));
			}
		} else if (g_filmPlaybackMode == 2 && g_players[loopIdx].connectedFlag) {
			InputFrame* playerHistory;

			playerHistory = g_inputHistory[loopIdx];
			Film_ReadBytes(&frameCount, sizeof(frameCount));
			g_inputFrameCount[loopIdx] = frameCount;
			if (frameCount <= 8) {
				Film_ReadBytes(playerHistory, (size_t)frameCount * sizeof(g_inputHistory[loopIdx][0]));
			} else {
				g_flightMissionEndPending = 1;
				g_filmPlaybackMode = 4;
				return;
			}
		}
	}

	while (1) {
		int selectedPlayer;

		selectedPlayer = -1;
		for (loopIdx = 0; (int)loopIdx < 8; ++loopIdx) {
			if (g_players[loopIdx].connectedFlag && inputCursor[loopIdx] < g_inputFrameCount[loopIdx] &&
				(selectedPlayer == -1 ||
				 g_inputHistory[loopIdx][inputCursor[loopIdx]].timestamp <
					 g_inputHistory[selectedPlayer][inputCursor[selectedPlayer]].timestamp)) {
				selectedPlayer = loopIdx;
			}
		}

		if (selectedPlayer == -1) {
			return;
		}

		{
			uint16_t savedObjectSignature;
			uint16_t savedSpeed;
			uint16_t savedSpeedRemainder;
			uint16_t savedElapsedTicks;
			uint16_t savedSimStepScale;
			int lockstepTimestamp;
			int frameTimestamp;
			int savedGameTime;
			int savedHasCheckpointFlag;
			int savedObjectIndex;
			int savedSimStateTimestamp;
			int savedWorldX;
			int savedWorldY;
			int savedWorldZ;
			Q16Angle savedRoll;
			Q16Angle savedPitch;
			Q16Angle savedYaw;
			int savedLifetimeTimer;
			int16_t savedRollImpulseRate;

			frame = &g_inputHistory[selectedPlayer][inputCursor[selectedPlayer]];
			++inputCursor[selectedPlayer];
			Mission_SetActiveRegionObjectRanges(g_players[selectedPlayer].regionIndex);

			if ((!sideEffectsAllowed || g_flightPlayerCount == 1) &&
				frame->timestamp <= g_players[selectedPlayer].lockstepTimestamp && frame->applied == 0) {
				int frameIdx;
				int frameCount;

				frameCount = g_inputFrameCount[selectedPlayer];
				if (frameCount != 0 && frame >= g_inputHistory[selectedPlayer]) {
					--g_inputFrameCount[selectedPlayer];
					for (frameIdx = 0; frameIdx < g_inputFrameCount[selectedPlayer]; ++frameIdx) {
						if (&g_inputHistory[selectedPlayer][frameIdx] >= frame) {
							g_inputHistory[selectedPlayer][frameIdx] =
								g_inputHistory[selectedPlayer][frameIdx + 1];
						}
					}
				}
				--inputCursor[selectedPlayer];
				continue;
			}

			if (frame->timestamp > targetTimestamp || (!sideEffectsAllowed && frame->valid != 0) ||
				frame->timestamp <= g_players[selectedPlayer].lockstepTimestamp) {
				continue;
			}

			frameTimestamp = frame->timestamp;
			savedGameTime = g_gameTime;
			savedHasCheckpointFlag = g_players[selectedPlayer].hasCheckpointFlag;
			lockstepTimestamp = g_players[selectedPlayer].lockstepTimestamp;

			if (savedHasCheckpointFlag) {
				savedObjectIndex = g_players[selectedPlayer].objectIndex;
				if (savedObjectIndex != 0xffff) {
					ObjectRecord* obj;
					MobileObject* mobj;

					obj = &g_objectTable[savedObjectIndex];
					mobj = obj->mobj;
					savedSimStateTimestamp = mobj->simStateTimestamp;
					savedWorldX = obj->world_x;
					savedWorldY = obj->world_y;
					savedWorldZ = obj->world_z;
					savedRoll = obj->roll;
					savedPitch = obj->pitch;
					savedYaw = obj->yaw;
					savedObjectSignature = obj->objectSignature;
					savedLifetimeTimer = mobj->lifetimeTimer;
					savedRollImpulseRate = mobj->rollImpulseRate;
					savedSpeed = mobj->speed;
					savedSpeedRemainder = mobj->speedRemainder;
				}
			}

			if (frameTimestamp <= g_gameTime) {
				int playerObjectIndex;

				playerObjectIndex = g_players[selectedPlayer].objectIndex;
				if (playerObjectIndex != 0xffff &&
					g_players[selectedPlayer].regionIndex != g_hangarSceneRegionIdx) {
					ObjectRecord* playerObj;
					MobileObject* playerMobj;

					playerObj = &g_objectTable[playerObjectIndex];
					playerMobj = playerObj->mobj;
					if (playerMobj != NULL && playerMobj->pCraft != NULL) {
						if (playerObj->objectSignature == (uint16_t)g_players[selectedPlayer].savedFieldId &&
							g_players[selectedPlayer].regionSessionId ==
								g_players[selectedPlayer].savedRegion) {
							if (playerMobj->simStateTimestamp > lockstepTimestamp) {
								playerMobj->simStateTimestamp = lockstepTimestamp;
								g_objectTable[g_players[selectedPlayer].objectIndex].world_x =
									g_players[selectedPlayer].savedX;
								g_objectTable[g_players[selectedPlayer].objectIndex].world_y =
									g_players[selectedPlayer].savedY;
								g_objectTable[g_players[selectedPlayer].objectIndex].world_z =
									g_players[selectedPlayer].savedZ;
								g_objectTable[g_players[selectedPlayer].objectIndex].roll =
									(Q16Angle)g_players[selectedPlayer].savedRoll;
								g_objectTable[g_players[selectedPlayer].objectIndex].pitch =
									(Q16Angle)g_players[selectedPlayer].savedPitch;
								g_objectTable[g_players[selectedPlayer].objectIndex].yaw =
									(Q16Angle)g_players[selectedPlayer].savedYaw;
								g_objectTable[g_players[selectedPlayer].objectIndex].mobj->lifetimeTimer =
									g_players[selectedPlayer].savedLifetimeTimer;
								g_objectTable[g_players[selectedPlayer].objectIndex].mobj->rollImpulseRate =
									g_players[selectedPlayer].savedRollImpulseRate;
								g_objectTable[g_players[selectedPlayer].objectIndex].mobj->speed =
									(uint16_t)g_players[selectedPlayer].savedSpeed;
								g_objectTable[g_players[selectedPlayer].objectIndex].mobj->speedRemainder =
									(uint16_t)g_players[selectedPlayer].savedSpeedRemainder;
								g_objectTable[g_players[selectedPlayer].objectIndex].mobj->orientMatrixDirty =
									1;
								g_objectTable[g_players[selectedPlayer].objectIndex].mobj->moveVectorDirty =
									1;
							}
							if (g_gameTime > g_objectTable[g_players[selectedPlayer].objectIndex]
												 .mobj->simStateTimestamp) {
								g_gameTime = g_objectTable[g_players[selectedPlayer].objectIndex]
												 .mobj->simStateTimestamp;
							}
						} else if (!sideEffectsAllowed) {
#ifdef XWA_MODERN
							/* Not after the end of a shorter step, or the input of the next step is lost. */
							frame->timestamp = g_gameTime + (XwaModernFlightTiming_StepTicks() < 4
																 ? XwaModernFlightTiming_StepTicks()
																 : 4);
#else
							frame->timestamp = g_gameTime + 4;
#endif
							g_players[selectedPlayer].lockstepTimestamp = g_gameTime;
						} else {
							continue;
						}
					} else {
						continue;
					}
				}
			}

			savedElapsedTicks = g_elapsedTicks;
			savedSimStepScale = g_simStepScale;
			if (g_players[selectedPlayer].objectIndex != 0xffff &&
				g_players[selectedPlayer].regionIndex != g_hangarSceneRegionIdx) {
				int objectIndex;

				objectIndex = g_players[selectedPlayer].objectIndex;
				g_singleObjectUpdateOverrideIdx = objectIndex;
				if (g_objectTable[objectIndex].mobj != NULL) {
					ObjectRecord* obj;

					g_elapsedTicks = (uint16_t)(frame->timestamp - g_gameTime);
					if (g_elapsedTicks != 0) {
						g_simStepScale = (uint16_t)(236 / (int)g_elapsedTicks);
					} else {
						g_simStepScale = 236u;
					}
					if (g_simStepScale == 0) {
						g_simStepScale = 1;
					}
					Flight_UpdateCraftSteeringAndSpeed();
					Object_UpdateLifetimeAndMovement();
					g_objectTable[g_singleObjectUpdateOverrideIdx].mobj->simStateTimestamp = frame->timestamp;

					obj = &g_objectTable[g_singleObjectUpdateOverrideIdx];
					g_players[selectedPlayer].savedX = obj->world_x;
					g_players[selectedPlayer].savedY = obj->world_y;
					g_players[selectedPlayer].savedZ = obj->world_z;
					g_players[selectedPlayer].savedRoll = (int16_t)obj->roll;
					g_players[selectedPlayer].savedPitch = (int16_t)obj->pitch;
					g_players[selectedPlayer].savedYaw = (int16_t)obj->yaw;
					g_players[selectedPlayer].savedLifetimeTimer = obj->mobj->lifetimeTimer;
					g_players[selectedPlayer].savedRollImpulseRate = obj->mobj->rollImpulseRate;
					g_players[selectedPlayer].savedSpeed = (int16_t)obj->mobj->speed;
					g_players[selectedPlayer].savedSpeedRemainder = (int16_t)obj->mobj->speedRemainder;
					g_players[selectedPlayer].savedFieldId = (int16_t)obj->objectSignature;
					g_players[selectedPlayer].savedRegion = g_players[selectedPlayer].regionSessionId;
				}
				g_singleObjectUpdateOverrideIdx = -1;
			}

			g_elapsedTicks =
				(uint16_t)(frame->timestamp - (uint16_t)g_players[selectedPlayer].lockstepTimestamp);
#ifdef XWA_MODERN
			if (XwaModernFlightTiming_StepTicks() >= 4 && g_elapsedTicks < 4u) {
				g_elapsedTicks = 4;
			}
#else
			if (g_elapsedTicks < 4u) {
				g_elapsedTicks = 4;
			}
#endif
			g_simStepScale = g_elapsedTicks != 0 ? (uint16_t)(236 / (int)g_elapsedTicks) : 236u;
			if (g_simStepScale == 0) {
				g_simStepScale = 1;
			}
			g_players[selectedPlayer].lockstepTimestamp = frame->timestamp;
			g_replayInputs[selectedPlayer] = frame->input;
			if (sideEffectsAllowed && frame->timestamp <= savedGameTime) {
				g_replayInputs[selectedPlayer].key = KEY_NONE;
				g_replayInputs[selectedPlayer].keyMods = 0;
#ifdef XWA_MODERN
				/* A throttle position is a one-time command too. */
				g_replayInputs[selectedPlayer].throttle = 0;
#endif
			}
			if (g_flightPlayerCount > 1 && selectedPlayer == g_localPlayer) {
				g_flightSfxSideEffectGate = 2;
				if (frame->timestamp > g_lastLocalReplayInputTimestamp) {
					g_flightSfxSideEffectGate = 1;
					g_lastLocalReplayInputTimestamp = frame->timestamp;
				}
			}
			if (g_players[selectedPlayer].regionIndex != g_hangarSceneRegionIdx) {
				Flight_UpdateEntity((unsigned int)selectedPlayer);
				FlightView_ComputeSeatEyeOffset(selectedPlayer);
			}

			g_gameTime = savedGameTime;
			g_flightSfxSideEffectGate = 0;
			g_elapsedTicks = savedElapsedTicks;
			g_simStepScale = savedSimStepScale;

			if (savedHasCheckpointFlag && savedObjectIndex != 0xffff) {
				g_objectTable[savedObjectIndex].mobj->simStateTimestamp = savedSimStateTimestamp;
				g_objectTable[savedObjectIndex].world_x = savedWorldX;
				g_objectTable[savedObjectIndex].world_y = savedWorldY;
				g_objectTable[savedObjectIndex].world_z = savedWorldZ;
				g_objectTable[savedObjectIndex].roll = savedRoll;
				g_objectTable[savedObjectIndex].pitch = savedPitch;
				g_objectTable[savedObjectIndex].yaw = savedYaw;
				g_objectTable[savedObjectIndex].mobj->lifetimeTimer = savedLifetimeTimer;
				g_objectTable[savedObjectIndex].mobj->rollImpulseRate = savedRollImpulseRate;
				g_objectTable[savedObjectIndex].mobj->speed = savedSpeed;
				g_objectTable[savedObjectIndex].mobj->speedRemainder = savedSpeedRemainder;
				g_objectTable[savedObjectIndex].objectSignature = savedObjectSignature;
			}
		}
	}
}

// FUNCTION: XWA 0x50B5C0
int Flight_PumpWindowMessages(void) {
	/* Port replacement: Aeron owns SDL event pumping and focus/cursor platform state. */
	return 0;
}

// FUNCTION: XWA 0x5117F0
// Decide whether the flight loop should continue, return to the hangar, restart/debrief,
// or save a recorded film, based on film playback/record state, end-of-mission flags, and
// player connection counts. Updates g_flightExitRequest / g_flightMissionEndPending and
// returns the resulting g_flightMissionEndPending value.
int Flight_CheckMissionEndAndExitRequest(void) {
	int connectedOrPendingCount = 0;
	int activeConnectedCount;
	int missionEndPending;
	int p;

	g_activeFlightPlayerCount = connectedOrPendingCount;
	activeConnectedCount = 0;
	if (g_filmPlaybackMode == 4) {
		g_flightMissionEndPending = 1;
		missionEndPending = g_flightMissionEndPending;
		g_flightExitRequest = 1;
	} else if (g_filmPlaybackMode == 3) {
		g_flightMissionEndPending = 1;
		missionEndPending = g_flightMissionEndPending;
		g_flightExitRequest = 2;
	} else {
		for (p = 0; p < XWA_PLAYER_COUNT; ++p) {
			uint8_t state = g_players[p].connectedFlag;
			if (state == 1 || state == 2) {
				++connectedOrPendingCount;
			}
			if (state == 1) {
				++activeConnectedCount;
			}
		}
		g_activeFlightPlayerCount = connectedOrPendingCount;
		if (!activeConnectedCount) {
			g_flightMissionEndPending = 1;
		}
		if (!g_players[g_localPlayer].connectedFlag) {
			g_flightMissionEndPending = 1;
		}
		if (g_flightReturnToFrontendRequested || !g_flightMissionEndPending || g_flightPlayerCount != 1) {
			int result = g_flightMissionEndPending;

			return (uint8_t)result;
		}
		if (g_hangarBackdropObjectType == 179) {
			uint8_t goalStatus =
				g_missionFlightRuntimeState
					.teamGoalStatus[(uint16_t)g_players[g_localPlayer].playerIff][TEAM_GOAL_PRIMARY];
			int result = g_flightMissionEndPending;

			g_flightExitRequest = (goalStatus != 1) + 1;
			return (uint8_t)result;
		}
		if (g_inHangarReady) {
			g_flightMissionEndPending = 0;
			return (uint8_t)g_flightMissionEndPending;
		}

		if (g_missionHeader.body.missionType != XWA_MISSION_TYPE_QUICK_START &&
			g_missionHeader.body.missionType != XWA_MISSION_TYPE_SKIRMISH &&
			g_missionHeader.body.missionType != XWA_MISSION_TYPE_DEATH_STAR) {
			{
				unsigned missionDescriptionId = (unsigned)g_pilotData.missionDescriptionIds[4];
				int campaignMode = g_pilotData.campaignMode;

				if (campaignMode && missionDescriptionId >= 0x31u && missionDescriptionId <= 0x33u) {
					int result = g_flightMissionEndPending;

					g_flightExitRequest = 1;
					return (uint8_t)result;
				}
			}
			if (g_provingGroundsModeActive && g_pilotData.missionDirectoryId == 1 &&
				(unsigned)g_pilotData.missionDescriptionIds[1] >= 0x3Au &&
				(unsigned)g_pilotData.missionDescriptionIds[1] <= 0x41u) {
				int result = g_flightMissionEndPending;

				g_flightExitRequest = 1;
				return (uint8_t)result;
			}

			if (g_filmRecording) {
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
				XwaFlightDialogs_BeginFilmSave(XWA_FLIGHT_FILM_SAVE_MISSION_END);
				if (XwaFlightDialogs_IsFilmSavePending()) {
					return 0;
				}
#else
				FlightFilm_SaveTempRecordingWithPrompt();
				Music_ResumeIfInitialized();
				Time_GetFrameDelta();
#endif
			}
			if (g_filmPlaybackMode == 2) {
				g_flightMissionEndPending = 1;
				g_flightExitRequest = 2;
				return (uint8_t)g_flightMissionEndPending;
			}
			Hangar_EnterCraft(0xFFFFu);
			return (uint8_t)g_flightMissionEndPending;
		}

		if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_DEATH_STAR &&
			g_missionFlightRuntimeState
					.teamGoalStatus[(uint16_t)g_players[g_localPlayer].playerIff][TEAM_GOAL_PRIMARY] != 1) {
			g_flightExitRequest = 2;
		}
		missionEndPending = g_flightMissionEndPending;
	}
	return (uint8_t)missionEndPending;
}

// FUNCTION: XWA 0x4D4640
int sub_4D4640(void) {
	g_unusedFlightResumeResetSlot0 = -1;
	g_unusedFlightResumeResetSlot1 = -1;
	return -1;
}

// FUNCTION: XWA 0x5117C0
void Flight_UpdateActivePlayerCount(void) {
	int i;

	g_activeFlightPlayerCount = 0;
	for (i = 0; i < XWA_PLAYER_COUNT; ++i) {
		if (g_players[i].connectedFlag == 1 || g_players[i].connectedFlag == 2) {
			++g_activeFlightPlayerCount;
		}
	}
}

// FUNCTION: XWA 0x4F3D20
void Flight_UpdateTimers(void) {
	unsigned int timerIdx;
	unsigned int playerIdx;

	{
		uint16_t (*transientTimers)[sizeof(PlayerFlightTransientTimers) / sizeof(uint16_t)];

		transientTimers = (uint16_t (*)[sizeof(PlayerFlightTransientTimers) / sizeof(uint16_t)])
			g_playerFlightTransientTimers;

		for (timerIdx = 0; timerIdx < 12; ++timerIdx) {
			if (g_flightGlobalCountdownTimers[timerIdx]) {
				g_flightGlobalCountdownTimers[timerIdx] -= (uint16_t)g_elapsedTicks;
				if ((int16_t)g_flightGlobalCountdownTimers[timerIdx] < 0) {
					g_flightGlobalCountdownTimers[timerIdx] = 0;
				}
			}
		}

		if (!g_flightSimSideEffectsSuppressed) {
			for (timerIdx = 0; timerIdx < (int)(sizeof(PlayerFlightTransientTimers) / 2u); ++timerIdx) {
				for (playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
					if (g_players[playerIdx].connectedFlag) {
						if (transientTimers[playerIdx][timerIdx]) {
							transientTimers[playerIdx][timerIdx] -= (uint16_t)g_elapsedTicks;
							if ((int16_t)transientTimers[playerIdx][timerIdx] < 0) {
								transientTimers[playerIdx][timerIdx] = 0;
							}
						}
					}
				}
			}
		}

		for (playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
			if (g_players[playerIdx].pendingActionTimer) {
				g_players[playerIdx].pendingActionTimer -= (uint16_t)g_elapsedTicks;
				if (g_players[playerIdx].pendingActionTimer < 0) {
					g_players[playerIdx].pendingActionTimer = 0;
				}
			}
			if (g_players[playerIdx].beamFireCooldownTimer) {
				g_players[playerIdx].beamFireCooldownTimer -= (uint16_t)g_elapsedTicks;
				if (g_players[playerIdx].beamFireCooldownTimer < 0) {
					g_players[playerIdx].beamFireCooldownTimer = 0;
				}
			}
		}

		g_missionElapsedClock.subsecondTicks -= (uint16_t)g_elapsedTicks;
	}

	if (g_missionElapsedClock.subsecondTicks <= 0) {
		unsigned int localPlayerIdx;
		uint8_t missionType;
		int8_t countdownTick;
		int completedChallengeOrSkirmishGoal;
		int imposeTimeLimitMessage;

		g_missionElapsedClock.subsecondTicks += 236;

		if (++g_missionElapsedClock.time[2] >= 60u) {
			g_missionElapsedClock.time[2] = 0;
			if (++g_missionElapsedClock.time[1] >= 60u) {
				g_missionElapsedClock.time[1] = 0;
				++g_missionElapsedClock.time[0];
				if (g_missionElapsedClock.time[0] >= 24u) {
					g_missionElapsedClock.time[0] = 0;
				}
			}
		}

		localPlayerIdx = (unsigned int)g_localPlayer;
		missionType = g_missionHeader.body.missionType;

		if (g_missionCountdownClock.time[1] || g_missionCountdownClock.time[2]) {
			countdownTick = (int8_t)(g_missionCountdownClock.time[2] - 1u);
			g_missionCountdownClock.time[2] = (uint8_t)countdownTick;
			if (countdownTick == -1) {
				--g_missionCountdownClock.time[1];
				countdownTick = 59;
				g_missionCountdownClock.time[2] = 59;
				if ((int8_t)g_missionCountdownClock.time[1] == -1) {
					countdownTick = 0;
					g_missionCountdownClock.time[2] = 0;
					g_missionCountdownClock.time[1] = 0;
				}
			}

			if (g_missionTimeLimitActive && !g_missionCountdownClock.time[1] && !countdownTick &&
				!g_flightSimSideEffectsSuppressed) {
				for (playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
					if (g_players[playerIdx].connectedFlag) {
						g_players[playerIdx].connectedFlag = 2;
					}
				}

				g_flightMissionEndPending = 1;
				if (missionType != XWA_MISSION_TYPE_QUICK_START && missionType != XWA_MISSION_TYPE_SKIRMISH &&
					missionType != XWA_MISSION_TYPE_DEATH_STAR &&
					g_missionFlightRuntimeState.teamGoalStatus[(uint16_t)g_players[localPlayerIdx].playerIff]
															  [TEAM_GOAL_PRIMARY] != 1) {
					g_missionFlightRuntimeState
						.teamGoalStatus[(uint16_t)g_players[localPlayerIdx].playerIff][TEAM_GOAL_SECONDARY] =
						1;
				}
			}
		}

		if (g_missionTimeLimitActive) {
			if (g_missionCountdownClock.time[1] == 2 && g_missionCountdownClock.time[2] == 0) {
				fsfx_PlaySound(59, 0xffffu, localPlayerIdx);
				msg_emitInFlightMessage(MSG_TWO_MIN_WARNING, g_localPlayer);
				localPlayerIdx = (unsigned int)g_localPlayer;
			}

			if (g_missionCountdownClock.time[1] == 1 && g_missionCountdownClock.time[2] == 0) {
				fsfx_PlaySound(128, 0xffffu, localPlayerIdx);
				msg_emitInFlightMessage(MSG_ONE_MIN_WARNING, g_localPlayer);
				localPlayerIdx = (unsigned int)g_localPlayer;
			}

			if (g_missionCountdownClock.time[1] == 0) {
				if (g_missionCountdownClock.time[2] == 15) {
					int playerObjectIdx;
					int isFighterCraft;

					playerObjectIdx = g_players[localPlayerIdx].objectIndex;
					if (playerObjectIdx != 0xffff) {
						uint16_t objectType;

						objectType = g_objectTable[playerObjectIdx].objectType;
						isFighterCraft = objectType == OBJ_XWing || objectType == OBJ_YWing ||
										 objectType == OBJ_AWing || objectType == OBJ_Z95 ||
										 objectType == OBJ_BWing;
					} else {
						isFighterCraft = 0;
					}
					if (isFighterCraft) {
						fsfx_PlaySound(122, 0xffffu, localPlayerIdx);
					} else {
						fsfx_PlaySound(128, 0xffffu, localPlayerIdx);
						fsfx_PlaySound(128, 0xffffu, g_localPlayer);
					}
					localPlayerIdx = (unsigned int)g_localPlayer;
				}

				if (g_missionCountdownClock.time[1] == 0 && g_missionCountdownClock.time[2] == 2) {
					msg_emitInFlightMessage(MSG_TIME_OUT, (int)localPlayerIdx);
				}
			}
		}

		if (g_missionHeader.body.missionType != XWA_MISSION_TYPE_QUICK_START &&
			g_missionHeader.body.missionType != XWA_MISSION_TYPE_JUNKYARD &&
			g_missionHeader.body.missionType != XWA_MISSION_TYPE_SKIRMISH &&
			g_missionFlightRuntimeState.teamGoalStatus[0][TEAM_GOAL_PRIMARY] == 1 &&
			g_missionFlightRuntimeState.teamGoalStatus[0][TEAM_GOAL_SECONDARY] == 0 &&
			g_missionHeader.body.endMissionWhenComplete && !g_teamVictoryTimeLimitStarted) {
			if (g_missionCountdownClock.time[1] || g_missionCountdownClock.time[2] > 10u) {
				g_missionCountdownClock.time[1] = 0;
				g_missionCountdownClock.time[2] = 10;
			} else {
				g_flightMissionEndPending = 1;
			}
			g_missionTimeLimitActive = 1;
			g_teamVictoryTimeLimitStarted = 1;
		}

		completedChallengeOrSkirmishGoal = 0;
		if (g_provingGroundsModeActive) {
			int playerIdx;

			for (playerIdx = 0; playerIdx < g_flightPlayerCount; ++playerIdx) {
				if (g_yardContext.playerChallengeStates[playerIdx].finished) {
					completedChallengeOrSkirmishGoal = 1;
					break;
				}
			}
		} else if (g_pilotData.missionDirectoryId == MISSION_DIRECTORY_SKIRMISH) {
			int teamIdx;

			for (teamIdx = 0; teamIdx < 10; ++teamIdx) {
				if (g_missionFlightRuntimeState.teamGoalStatus[teamIdx][TEAM_GOAL_PRIMARY] == 1) {
					completedChallengeOrSkirmishGoal = 1;
					break;
				}
			}
		}

		imposeTimeLimitMessage = 0;
		if (g_flightPlayerCount > 1 && g_teamVictoryTimeLimitMinutes && !g_teamVictoryTimeLimitStarted &&
			(g_missionHeader.body.missionType == XWA_MISSION_TYPE_SKIRMISH || g_provingGroundsModeActive)) {
			if ((uint8_t)g_missionCountdownClock.time[1] > g_teamVictoryTimeLimitMinutes ||
				(g_missionCountdownClock.time[1] == 0 && g_missionCountdownClock.time[2] == 0)) {
				uint8_t presentTeams[10];
				int presentTeamCount;
				unsigned int presentTeamIdx;

				memset(presentTeams, 0, sizeof(presentTeams));
				for (playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
					if (g_players[playerIdx].connectedFlag == 1) {
						presentTeams[(uint16_t)g_players[playerIdx].playerIff] = 1;
					}
				}

				if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_QUICK_START) {
					uint32_t objectIdx;

					for (objectIdx = 0; objectIdx < g_objectTableSlotCount; ++objectIdx) {
						ObjectRecord* object;

						object = &g_objectTable[objectIdx];
						if (object->objectType != OBJ_None && object->mobj != NULL &&
							object->mobj->pCraft != NULL &&
							g_missionFlightGroups[object->flightGroupIdx].fg.playerNumber) {
							presentTeams[g_missionFlightGroups[object->flightGroupIdx].fg.team] = 1;
						}
					}
				}

				presentTeamCount = 0;
				for (playerIdx = 0; playerIdx < 10; ++playerIdx) {
					if (presentTeams[playerIdx]) {
						++presentTeamCount;
						presentTeamIdx = (unsigned int)playerIdx;
					}
				}

				if (presentTeamCount == 1 &&
					(g_missionHeader.body.missionType == XWA_MISSION_TYPE_QUICK_START ||
					 g_missionHeader.body.missionType == XWA_MISSION_TYPE_SKIRMISH) &&
					(g_missionFlightRuntimeState.teamGoalStatus[presentTeamIdx][TEAM_GOAL_PRIMARY] == 1 ||
					 g_missionFlightRuntimeState.teamGoalStatus[presentTeamIdx][TEAM_GOAL_PRIMARY] == 2 ||
					 g_missionFlightRuntimeState.teamGoalStatus[presentTeamIdx][TEAM_GOAL_SECONDARY] == 1)) {
					g_missionCountdownClock.time[2] = 0;
					g_missionCountdownClock.time[1] = g_teamVictoryTimeLimitMinutes;
					g_missionTimeLimitActive = g_teamVictoryTimeLimitMinutes;
					g_teamVictoryTimeLimitStarted = 1;
					imposeTimeLimitMessage = 1;
				}
			}

			if (completedChallengeOrSkirmishGoal) {
				g_missionCountdownClock.time[2] = 0;
				g_missionCountdownClock.time[1] = g_teamVictoryTimeLimitMinutes;
				g_missionTimeLimitActive = g_teamVictoryTimeLimitMinutes;
				g_teamVictoryTimeLimitStarted = 1;
				imposeTimeLimitMessage = 1;
			}
		}

		if (imposeTimeLimitMessage) {
			g_msgArgTable[0] = (uint8_t)g_missionTimeLimitActive;
			if (g_missionTimeLimitActive == 1) {
				msg_emitInFlightMessage(MSG_TIME_LIMIT_IMPOSED_1, g_localPlayer);
			} else {
				msg_emitInFlightMessage(MSG_TIME_LIMIT_IMPOSED_2, g_localPlayer);
			}
			fsfx_PlaySound(128, 0xffffu, g_localPlayer);
		}

		for (playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
			PlayerData* player;

			player = &g_players[playerIdx];
			if (player->connectedFlag && player->objectIndex != 0xffff) {
				CraftData* craft;
				uint16_t selectedSystemIdx;
				uint16_t selectedDisplaySlot;
				unsigned int systemIdx;

				selectedSystemIdx = 0xffffu;
				selectedDisplaySlot = 0xffffu;
				craft = g_objectTable[player->objectIndex].mobj->pCraft;
				if (craft->workingSubsystems) {
					uint8_t* systemDisplaySlots;

					systemDisplaySlots = craft->systemDisplaySlotBySystem;
					for (systemIdx = 0; systemIdx < 10; ++systemIdx) {
						if (craft->systemHealth[systemIdx] == 0 &&
							systemDisplaySlots[systemIdx] < selectedDisplaySlot) {
							selectedDisplaySlot = systemDisplaySlots[systemIdx];
							selectedSystemIdx = (uint16_t)systemIdx;
						}
					}

					for (systemIdx = 0; systemIdx < 10; ++systemIdx) {
						if (craft->systemHealth[systemIdx] == 0 && systemIdx == selectedSystemIdx) {
							if (!craft->systemTimer[systemIdx]) {
								craft->systemHealth[systemIdx] = 100;
								craft->workingSubsystems |= g_subsystemIdToFlag[systemIdx];
								g_msgArgTable[0] = g_subsystemMessageArgById[systemIdx];
								g_msgArgTable[1] = MSG_REPAIRED;
								msg_emitInFlightMessage(MSG_SYSTEMCOND, playerIdx);
								fsfx_PlaySound(125, 0xffffu, (unsigned int)playerIdx);
							} else {
								--craft->systemTimer[systemIdx];
							}
						}
					}
				}

				if (player->currentTargetObjectIdx != 0xffffu) {
					++player->targetSubState;
				}

				if (player->hyperspaceRuntime.hyperBuoyPromptCooldown) {
					--player->hyperspaceRuntime.hyperBuoyPromptCooldown;
				}

				if (craft->lastReleasedObjectIdx != 0xffffu && craft->releaseClearTimer) {
					--craft->releaseClearTimer;
					if (craft->releaseClearTimer == 0) {
						craft->lastReleasedObjectIdx = 0xffffu;
					}
				}
			}
		}

		{
			uint32_t objectIdx;

			for (objectIdx = 0; objectIdx < g_objectTableSlotCount; ++objectIdx) {
				if (g_objectTable[objectIdx].objectType != OBJ_None &&
					g_objectTable[objectIdx].mobj != NULL) {
					++g_objectTable[objectIdx].mobj->framesAlive;
				}
			}
		}

		Hud_AdvanceFlightMessagePaneTimers();
	}
}

// FUNCTION: XWA 0x434420
void FlightInput_ScaleAxesForFlight(void) {
	g_currentActionKey = g_actionKey;
	g_flightKeyMods = 0;
	g_scaledInputRoll = 0;
	g_scaledInputPitch = 0;
	g_scaledInputYaw = 0;

	if ((uint16_t)(g_joystickEnabled | 1u) == 0) {
		return;
	}

	g_scaledInputYaw = (int16_t)(g_ctrlAxisX * 120);
	g_scaledInputPitch = (int16_t)(g_ctrlAxisY * 50);
	g_scaledInputRoll = (int16_t)(g_ctrlAxisR * 120);
	g_flightKeyMods = g_keyMods;
}

// FUNCTION: XWA 0x4344A0
void FlightInput_ApplyDeadzone(void) {
	int16_t yaw;
	int16_t pitch;
	int16_t roll;

	yaw = g_scaledInputYaw;
	if ((uint16_t)g_scaledInputYaw >= 0x8000u) {
		yaw = (int16_t)-g_scaledInputYaw;
	}
	if (yaw <= 64) {
		g_scaledInputYaw = 0;
	}

	pitch = g_scaledInputPitch;
	if ((uint16_t)g_scaledInputPitch >= 0x8000u) {
		pitch = (int16_t)-g_scaledInputPitch;
	}
	if (pitch <= 24) {
		g_scaledInputPitch = 0;
	}

	roll = g_scaledInputRoll;
	if ((uint16_t)g_scaledInputRoll >= 0x8000u) {
		roll = (int16_t)-g_scaledInputRoll;
	}
	if (roll <= 64) {
		g_scaledInputRoll = 0;
	}
}
