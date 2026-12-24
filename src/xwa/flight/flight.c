#include "xwa/flight/flight.h"
#include "xwa/flight/fediskio.h"
#include "xwa/flight/flight_map.h"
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
#include "xwa/flight/ai/paiman.h"
#include "xwa/flight/ai/paiorder.h"
#include "xwa/flight/death_star.h"
#include "xwa/flight/film.h"
#include "xwa/flight/flight_display.h"
#include "xwa/flight/flight_light.h"
#include "xwa/flight/flight_net.h"
#include "xwa/flight/hud/hud.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/net_session.h"
#include "xwa/flight/object/collision.h"
#include "xwa/flight/object/damage.h"
#include "xwa/flight/object/laser.h"
#include "xwa/flight/player/player.h"
#include "xwa/flight/starfield.h"
#include "xwa/flight/yard.h"
#include "xwa/frontend/film_room.h"
#include "xwa/frontend/frontend_color.h"
#include "xwa/frontend/frontend_input.h"
#include "xwa/frontend/frontend_mission.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/input/dinput.h"
#include "xwa/input/forcefeedback.h"
#include "xwa/math/scalar.h"
#include "xwa/math/trig2.h"
#include "xwa/render/effects.h"
#include "xwa/render/renderer.h"
#include "xwa/render/renderer_internal.h"
#include "xwa/util/debug.h"
#include "xwa/util/memory.h"
#include "xwa/util/random.h"
#include "xwa/util/time.h"
#include "xwa_runtime/models/craft_hyperspace.h"
#include "xwa_runtime/models/model_roles.h"
#include "xwa_runtime/runtime/wide_arithmetic.h"
#ifdef XWA_MODERN
#include "xwa_runtime/input/flight_controls.h"
#include "xwa_runtime/models/articulation.h"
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
#include "xwa_runtime/runtime/film_benchmark.h"
#include "xwa_runtime/runtime/film_state.h"
#include "xwa_runtime/runtime/flight_pause_task.h"
#include "xwa_runtime/runtime/flight_task.h"
#include "xwa_runtime/runtime/original_film.h"
#include "xwa_runtime/runtime/port.h"
#include "xwa_runtime/timing/ai_lead.h"
#include "xwa_runtime/timing/modern_flight_timing.h"
#endif

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef XWA_MODERN
extern void(__stdcall* g_OutputDebugStringA)(const char* outputString);
#endif

#ifdef XWA_MODERN
typedef struct ModernTurretAngleRemainder {
	uint16_t objectIdx;
	uint16_t objectSignature;
	uint8_t initialized;
	double axisA;
	double axisB;
} ModernTurretAngleRemainder;

typedef struct ModernMapCameraStepRemainder {
	int numerator;
	int direction;
} ModernMapCameraStepRemainder;

static ModernTurretAngleRemainder g_modernTurretAngleRemainders[XWA_PLAYER_COUNT][2];
static ModernMapCameraStepRemainder g_modernMapCameraStepRemainders[XWA_PLAYER_COUNT];

void Flight_ModernResetHighRateIntegration(void) {
	memset(g_modernTurretAngleRemainders, 0, sizeof(g_modernTurretAngleRemainders));
	memset(g_modernMapCameraStepRemainders, 0, sizeof(g_modernMapCameraStepRemainders));
	Flight_ModernResetAiTurns();
	XwaAiLead_Reset();
}
#endif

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
FlightCraftModelIndex g_curCraftModelIndex;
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
uint32_t g_unusedForceFeedbackPrevSpeedSnapshotLo;
// GLOBAL: XWA 0x7CAB40
FlightForceFeedbackSpeedSnapshot g_forceFeedbackLocalSpeedSnapshot;
// GLOBAL: XWA 0x7CAB44
uint32_t g_forceFeedbackLocalSpeedSnapshotHigh;
// GLOBAL: XWA 0x91094E
uint8_t g_unusedFlightAction140ToggleFlag;
// GLOBAL: XWA 0x7CAB54
uint32_t g_unusedForceFeedbackPrevSpeedSnapshotHigh;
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
#ifdef XWA_MODERN
/* The size of g_worldStateBuffer, for reading a film's world state. */
static size_t g_worldStateBufferCapacity;
#endif

// GLOBAL: XWA 0x770E60
int g_lastFrameTime;
// GLOBAL: XWA 0x76EA20
int g_lastKeyframeTime;
// GLOBAL: XWA 0x770E70
int g_inputLogEnabled;
// GLOBAL: XWA 0x770E74
FILE* g_inputLogFile;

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

// FUNCTION: XWA 0x50A2B0
ObjectIndex FilmOverlay_FindNextSelectableObject(ObjectIndex currentObjIdx, int16_t step, int unusedPlayerIdx,
												 int excludedObjIdx) {
	ObjectRecord* objects;
	uint32_t endObjSlot;
	uint32_t startObjSlot;
	uint32_t remainingChecks;
	uint16_t candidate;

	(void)unusedPlayerIdx;

	if (g_provingGroundsModeActive) {
		return currentObjIdx;
	}

	endObjSlot = g_regionStaticObjectSlotEnd;
	startObjSlot = g_activeRegionObjectSlotStart;
	remainingChecks = endObjSlot;
	remainingChecks -= startObjSlot;
	candidate = (uint16_t)remainingChecks;
	remainingChecks += 0xffffu;
	if (candidate != 0) {
		objects = g_objectTable;
		candidate = (uint16_t)currentObjIdx;
		do {
			ObjectRecord* obj;
			MobileObject* mobj;
			uint16_t objectType;

			candidate = (uint16_t)(candidate + (uint16_t)step);
			if (candidate >= 0x8000u || candidate < startObjSlot) {
				candidate = (uint16_t)(endObjSlot - 1u);
			} else if (candidate >= endObjSlot) {
				candidate = (uint16_t)startObjSlot;
			}

			if (excludedObjIdx != candidate) {
				obj = &objects[candidate];
				objectType = objects[candidate].objectType;
				if (objectType != OBJ_None &&
					(g_objectTypes[objectType].flags & OBJECT_TYPE_FLAG_FILM_OVERLAY_SELECTABLE) != 0) {
					mobj = obj->mobj;
					if (mobj == NULL) {
						return (ObjectIndex)candidate;
					}

					if (obj->genusId != GENUS_Explosion) {
						CraftData* beamCraft;
						uint8_t hasActiveBeam;

						hasActiveBeam =
							(uint8_t)(candidate != 0xffffu && candidate < g_activeRegionCraftObjectSlotEnd &&
									  obj->playerOwnerIdx != -1 && (beamCraft = mobj->pCraft) != NULL &&
									  (beamCraft->workingSubsystems & 0x100u) != 0 &&
									  beamCraft->beamActive != 0 && beamCraft->beamTypeId == 3 &&
									  beamCraft->beamTimer != 0);
						if (!hasActiveBeam && g_missionFlightGroups[obj->flightGroupIdx].fg.status1 != 27) {
							if (mobj->state != 0) {
								return (ObjectIndex)candidate;
							}

							g_curCraft = mobj->pCraft;
							if (g_curCraft->craftState != CRAFT_STATE_DYING &&
								g_curCraft->craftState != CRAFT_STATE_DESTROYED &&
								g_curCraft->craftState != CRAFT_STATE_IN_HYPERSPACE) {
								return (ObjectIndex)candidate;
							}
						}
					}
				}

				endObjSlot = g_regionStaticObjectSlotEnd;
			}

			{
				uint16_t prevRemainingChecks;

				prevRemainingChecks = (uint16_t)remainingChecks;
				remainingChecks += 0xffffu;
				if (prevRemainingChecks == 0) {
					break;
				}
			}
		} while (1);
	}

	return (ObjectIndex)candidate;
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

#ifdef XWA_MODERN
/* The explosions of the local transient slots that their effect gives a lifetime (effect_records.h). The game
   doesn't count the timers of these slots, so this counts it on every step, and ends the explosion when it's
   up. */
static void FlightObject_CountTransientLifetimes(void) {
	uint32_t slot;

	for (slot = g_localTransientSlotStart; slot < g_localTransientSlotEnd; ++slot) {
		ObjectRecord* object = &g_objectTable[slot];

		if (object->mobj == NULL || object->objectType == OBJ_None || object->genusId != GENUS_Explosion ||
			object->mobj->lifetimeTimer == 0 || !XwaEffectRecords_LifetimeCounting(slot)) {
			continue;
		}
		if (object->mobj->lifetimeTimer > (uint16_t)g_elapsedTicks) {
			object->mobj->lifetimeTimer -= (uint16_t)g_elapsedTicks;
		} else {
			object->mobj->lifetimeTimer = 0;
			object->typeSpecificByte[0] = 0;
			object->objectType = OBJ_None;
		}
	}
}
#endif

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
	FlightObject_CountTransientLifetimes();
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
								/* its effect's lifetime ends it (FlightObject_CountTransientLifetimes) */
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
	uint32_t objIdx;
	int16_t objectType;
	int objectTypeIndex;

#ifdef XWA_MODERN
	/* S-foils and landing gear of articulated models, and the stock S-foils in
	   the high-rate mode, move on every sim step; phase 1 skips them. The crew
	   meshes' drawn angles follow phase 2's crew steps. */
	for (objIdx = g_activeRegionObjectSlotStart; (uint16_t)objIdx < g_activeRegionCraftObjectSlotEnd;
		 ++objIdx) {
		XwaArticulation_StepSFoils(objIdx);
	}
	for (objIdx = g_activeRegionObjectSlotStart; (uint16_t)objIdx < g_regionStaticObjectSlotEnd; ++objIdx) {
		XwaArticulation_StepCrewAngles(objIdx);
	}
#endif

	// ---- Phase 1: S-foil / folding mesh rotation ----
	if (g_flightGlobalCountdownTimers[11] == 0) {
		if (regionIdx == g_activeMissionRegionCount - 1) {
			g_flightGlobalCountdownTimers[11] = 14;
		}
		objIdx = g_activeRegionObjectSlotStart;
		if ((uint16_t)objIdx < g_activeRegionCraftObjectSlotEnd) {
			do {
				MobileObject* mobj = g_objectTable[(uint16_t)objIdx].mobj;

				if (mobj != NULL) {
					objectType = g_objectTable[(uint16_t)objIdx].objectType;
					if ((uint16_t)objectType != 0) {
						g_curCraft = mobj->pCraft;
						objectTypeIndex = (uint16_t)objectType;

#ifdef XWA_MODERN
						if (XwaArticulation_StepsSFoils(objIdx)) {
							/* Stepped above, every sim step. */
						} else
#endif
							switch ((uint16_t)objectType) {
								case 1:
								case 4:
								case 12:
								case 16:
								case 17:
								case 50: {
									uint16_t meshCount =
										(uint16_t)ModelMesh_GetObjectTypeMeshCount(objectTypeIndex);
									int16_t anyRotated = 0;
									int m;
									int remainingMeshes;

									if (meshCount > 0) {
										m = 0;
										remainingMeshes = meshCount;
										do {
											MeshType meshType =
												ModelMesh_GetObjectTypeMeshType(objectTypeIndex, m);

											// Falcon bridge fold (no completion accounting).
											if (meshType == MESH_Bridge && objectType == 4 &&
												(g_curCraft->sFoilState & 1)) {
												uint8_t mr = g_curCraft->meshRotation[m];
												if (g_curCraft->sFoilState & 2) {
													if (mr < 0x40) {
														g_curCraft->meshRotation[m] = (uint8_t)(mr + 2);
													}
												} else if (mr > 0) {
													g_curCraft->meshRotation[m] = (uint8_t)(mr - 2);
													if (g_curCraft->meshRotation[m] > 0x80) {
														g_curCraft->meshRotation[m] = 0;
													}
												}
											}
											// Launcher arms (type 12).
											if (meshType == MESH_Launcher && objectType == 12 &&
												(g_curCraft->sFoilState & 1)) {
												uint8_t mr = g_curCraft->meshRotation[m];
												if (g_curCraft->sFoilState & 2) {
													if (mr < 0x20) {
														g_curCraft->meshRotation[m] = (uint8_t)(mr + 1);
														anyRotated = 1;
													}
												} else if (mr > 0) {
													g_curCraft->meshRotation[m] = (uint8_t)(mr - 1);
													anyRotated = 1;
												}
											}
											// Folding wings / rotary panels.
											if (meshType == MESH_RotaryWing && (g_curCraft->sFoilState & 1)) {
												if (g_curCraft->sFoilState & 2) {
													if ((uint16_t)objectType == 1) {
														int maxRotation =
															ModelMesh_GetCenterZ(1, m) < 0 ? 12 : 8;
														if (g_curCraft->meshRotation[m] < maxRotation) {
															++g_curCraft->meshRotation[m];
															anyRotated = 1;
														}
													} else if ((uint16_t)objectType == 4) {
														if (g_curCraft->meshRotation[m] < 0x40u) {
															g_curCraft->meshRotation[m] += 2;
															anyRotated = 1;
														}
													} else if ((uint16_t)objectType == 50) {
														if (g_curCraft->meshRotation[m] < 0x60u) {
															g_curCraft->meshRotation[m] += 2;
															anyRotated = 1;
														}
													} else if ((uint16_t)objectType == 17) {
														if (g_curCraft->meshRotation[m] < 0x40u) {
															g_curCraft->meshRotation[m] += 2;
															anyRotated = 1;
														}
													} else if ((uint16_t)objectType == 12) {
														if (g_curCraft->meshRotation[m] < 0x42u) {
															g_curCraft->meshRotation[m] += 2;
															anyRotated = 1;
														}
													}
												} else {
													if ((uint16_t)objectType == 1) {
														if (g_curCraft->meshRotation[m] > 0) {
															--g_curCraft->meshRotation[m];
															anyRotated = 1;
														}
													} else if ((uint16_t)objectType == 4 ||
															   (uint16_t)objectType == 50 ||
															   (uint16_t)objectType == 17 ||
															   (uint16_t)objectType == 12) {
														if (g_curCraft->meshRotation[m] > 0) {
															g_curCraft->meshRotation[m] -= 2;
															anyRotated = 1;
														}
													}
												}
											}
											++m;
										} while (--remainingMeshes != 0);
									}

									if (g_curCraft->sFoilState & 1) {
										if (g_curCraft->sFoilState & 2) {
											if (!anyRotated) {
												g_curCraft->sFoilState = 2;
												msg_emitInFlightMessage(
													MSG_SFOILS_CLOSED,
													g_objectTable[(uint16_t)objIdx].playerOwnerIdx);
											}
										} else if (!anyRotated) {
											g_curCraft->sFoilState = 0;
											msg_emitInFlightMessage(
												MSG_SFOILS_OPEN,
												g_objectTable[(uint16_t)objIdx].playerOwnerIdx);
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
			} while ((uint16_t)objIdx < g_activeRegionCraftObjectSlotEnd);
		}
	}

	// ---- Phase 2: crew tumble, damage effects, turret aim, animated textures ----
	if (g_flightGlobalCountdownTimers[2] == 0) {
		if (regionIdx == g_activeMissionRegionCount - 1) {
			g_flightGlobalCountdownTimers[2] = 15;
		}
		for (objIdx = g_activeRegionObjectSlotStart; (uint16_t)objIdx < g_regionStaticObjectSlotEnd;
			 ++objIdx) {
			ModelGenusId genusId;
			AiController* ai;
			int doRotate;
			int meshCount;
			int m;
			int remainingMeshes;

			objectType = g_objectTable[(uint16_t)objIdx].objectType;
			if ((uint16_t)objectType >= 0x178u && (uint16_t)objectType <= 0x195u) {
				continue;
			}
			// Slowly tumble loose crew/pilot objects (object types 223..228).
			if ((uint16_t)objectType >= 0xDFu && (uint16_t)objectType <= 0xE4u) {
				g_objectTable[(uint16_t)objIdx].roll +=
					(Q16Angle)((15u * ((objIdx - g_regionStaticObjectSlotEnd) >> 4)) >> 4);
				g_objectTable[(uint16_t)objIdx].pitch +=
					(Q16Angle)((15u * ((objIdx - g_regionStaticObjectSlotEnd) >> 3)) >> 5);
				g_objectTable[(uint16_t)objIdx].yaw +=
					(Q16Angle)((60u - 15u * ((objIdx - g_regionStaticObjectSlotEnd) >> 4)) >> 4);
			}

			if (g_objectTable[(uint16_t)objIdx].mobj == NULL) {
				if (objectType != 0 && g_objectTypes[objectType].texLevels != NULL) {
					uint16_t frame;
					ObjectTypeInfo* modelInfo;

					frame = g_objectTable[(uint16_t)objIdx].typeSpecificByte[0];
					g_flightObjectAnimFrameScratch = frame;
					modelInfo = &g_objectTypes[g_objectTable[(uint16_t)objIdx].objectType];
					if (g_flightObjectAnimFrameScratch != 0 && modelInfo->texLevels != NULL) {
						if (g_flightObjectAnimFrameScratch == 0xffffu) {
							frame = 0;
						}
						g_flightObjectAnimFrameScratch = (uint16_t)(frame + 1u);
						if (g_flightObjectAnimFrameScratch > modelInfo->frameCount) {
							if ((modelInfo->flags & OBJECT_TYPE_FLAG_ANIMATION_LOOPS) != 0) {
								g_flightObjectAnimFrameScratch = 1;
							} else {
								g_flightObjectAnimFrameScratch = 0;
								g_objectTable[(uint16_t)objIdx].objectType = OBJ_None;
								if (objIdx >= g_activeRegionObjectSlotStart &&
									objIdx < g_activeRegionCraftObjectSlotEnd &&
									g_objectTable[(uint16_t)objIdx].mobj != NULL &&
									g_objectTable[(uint16_t)objIdx].mobj->pCraft != NULL) {
									Craft_ClearEffectiveAiObjectLink(
										g_objectTable[(uint16_t)objIdx].mobj->pCraft);
								}
							}
						}
					}
					g_objectTable[(uint16_t)objIdx].typeSpecificByte[0] =
						(uint8_t)g_flightObjectAnimFrameScratch;
				}
				continue;
			}
			if (objectType == 0) {
				continue;
			}
			genusId = g_objectTable[(uint16_t)objIdx].genusId;

			switch (genusId) {
				case GENUS_Fighter:
				case GENUS_Transport:
				case GENUS_Utility:
				case GENUS_Freighter:
				case GENUS_Starship:
				case GENUS_Platform:
				case GENUS_Container:
				case GENUS_PilotDroid:
				case GENUS_WeaponEmplacement:
					break;
				case GENUS_Debris:
				case GENUS_Explosion:
					if (objectType != OBJ_NoAsset_222) {
						uint16_t frame;
						ObjectTypeInfo* modelInfo;

						frame = g_objectTable[(uint16_t)objIdx].typeSpecificByte[0];
						g_flightObjectAnimFrameScratch = frame;
						modelInfo = &g_objectTypes[g_objectTable[(uint16_t)objIdx].objectType];
						if (g_flightObjectAnimFrameScratch != 0 && modelInfo->texLevels != NULL) {
							if (g_flightObjectAnimFrameScratch == 0xffffu) {
								frame = 0;
							}
							g_flightObjectAnimFrameScratch = (uint16_t)(frame + 1u);
							if (g_flightObjectAnimFrameScratch > modelInfo->frameCount) {
								if ((modelInfo->flags & OBJECT_TYPE_FLAG_ANIMATION_LOOPS) != 0) {
									g_flightObjectAnimFrameScratch = 1;
								}
#ifdef XWA_MODERN
								else if (genusId == GENUS_Explosion &&
										 XwaEffectRecords_EndsByLifetime((uint16_t)objIdx)) {
									/* Its effect's lifetime ends it (Object_UpdateLifetimeAndMovement). Until
									   then the classic renderer shows the last image. */
									g_flightObjectAnimFrameScratch = modelInfo->frameCount;
								}
#endif
								else {
									g_flightObjectAnimFrameScratch = 0;
									g_objectTable[(uint16_t)objIdx].objectType = OBJ_None;
									if (objIdx >= g_activeRegionObjectSlotStart &&
										objIdx < g_activeRegionCraftObjectSlotEnd &&
										g_objectTable[(uint16_t)objIdx].mobj != NULL &&
										g_objectTable[(uint16_t)objIdx].mobj->pCraft != NULL) {
										Craft_ClearEffectiveAiObjectLink(
											g_objectTable[(uint16_t)objIdx].mobj->pCraft);
									}
								}
							}
						}
						g_objectTable[(uint16_t)objIdx].typeSpecificByte[0] =
							(uint8_t)g_flightObjectAnimFrameScratch;
					} else {
						g_objectTable[(uint16_t)objIdx].typeSpecificByte[1] = 1;
						if ((uint16_t)GameRand() < 0x800u) {
							Object_SpawnEffectFragment((uint16_t)objIdx);
						}
					}
					continue;
				default:
					continue;
			}

			// --- craft genus block ---
			objectTypeIndex = (uint16_t)objectType;
			meshCount = ModelMesh_GetObjectTypeMeshCount(objectTypeIndex);
			g_curCraft = g_objectTable[(uint16_t)objIdx].mobj->pCraft;
			ai = pai_GetEffectiveAIController(g_curCraft);
			doRotate = 0;
			if (g_curCraft->workingSubsystems != 0) {
				const char* planName = g_planTable[ai->pendingPlanId].name;
				if (strcmp(planName, "nullpln") != 0 && strcmp(planName, "stationaryldrpln") != 0 &&
					strcmp(planName, "stationaryflwpln") != 0) {
					if (g_objectTable[(uint16_t)objIdx].playerOwnerIdx == -1) {
						doRotate = 1;
					}
				}
			}

			// Damaged craft eject crew/escape pods over time.
			if (g_objectTable[(uint16_t)objIdx].mobj->ejectionSpawnCount != 0) {
				if (g_curCraft->craftState != CRAFT_STATE_DYING || objectType == OBJ_NoAsset_222 ||
					ModelMesh_HasFuselage(objectTypeIndex) || g_objectTable[(uint16_t)objIdx].genusId == 0) {
					if (g_curCraft->systemHitFlag && (uint16_t)GameRand() < 0x800u) {
						FlightObject_SpawnEscapePodOrPilot((uint16_t)objIdx);
						--g_objectTable[(uint16_t)objIdx].mobj->ejectionSpawnCount;
					}
				} else if ((uint16_t)GameRand() < 0x800u) {
					FlightObject_SpawnEscapePodOrPilot((uint16_t)objIdx);
					--g_objectTable[(uint16_t)objIdx].mobj->ejectionSpawnCount;
				}
			}

			// Idle-spin or aim rotary gun turrets at their targets.
			if (doRotate && g_curCraft->laserSlotCount) {
				int slot;
				for (slot = 0; slot < g_curCraft->laserSlotCount; ++slot) {
					int meshIdx;

					if (g_curCraft->warheadData[slot].weaponType < 4u) {
						continue;
					}
					meshIdx = g_modelDefs[g_curCraft->modelDefIndex].weaponHardpoints[slot].meshIdx;
					if (!g_curCraft->componentHp[meshIdx] ||
						ModelMesh_GetObjectTypeMeshType(objectTypeIndex, meshIdx) != MESH_RotaryGunTurret) {
						continue;
					}
					if (g_curCraft->warheadData[slot].turretTargetObjIdx == -1) {
#ifdef XWA_MODERN
						if (XwaMissionSettings_NoTurretIdleSpin()) {
							continue;
						}
#endif
						uint8_t mr = g_curCraft->meshRotation[meshIdx];
						g_curCraft->meshRotation[meshIdx] = (mr & 1) ? (uint8_t)(mr + 4) : (uint8_t)(mr - 4);
						if ((uint16_t)GameRand() < 0x600u) {
							g_curCraft->meshRotation[meshIdx] ^= 1u;
						}
					} else {
						OptRotationScale* rs = ModelMesh_GetRotScaleData(objectTypeIndex, meshIdx);
						ObjectRecord* to = &g_objectTable[objIdx];
						MobileObject* tm;
						int side, fwd, up, rotationProj, dirProj, upProj;

						Mission_ResolveObjectOrMissionPointWorldLoc(
							(uint16_t)g_curCraft->warheadData[slot].turretTargetObjIdx, 0, 0, 0);
						worldlocx -= to->world_x;
						worldlocy -= to->world_y;
						worldlocz -= to->world_z;
						if (to->mobj->orientMatrixDirty) {
							FVIEW_calcrotatemove(to->pitch, to->yaw, to);
							FVIEW_calcrotateorient(to->roll, to->angleD, to);
						}
						tm = to->mobj;
						side = Math_Dot3Q15(worldlocx, worldlocy, worldlocz, tm->cachedSideX, tm->cachedSideY,
											tm->cachedSideZ);
						fwd = Math_Dot3Q15(worldlocx, worldlocy, worldlocz, tm->cachedFwdX, tm->cachedFwdY,
										   tm->cachedFwdZ);
						up = Math_Dot3Q15(worldlocx, worldlocy, worldlocz, tm->cachedUpX, tm->cachedUpY,
										  tm->cachedUpZ);
						worldlocx = side - (int)rs->pivot.x;
						worldlocy = -(fwd + (int)rs->pivot.y);
						worldlocz = up - (int)rs->pivot.z;
						rotationProj = Math_Dot3Q15(worldlocx, worldlocy, worldlocz, (int)rs->rotationAxis.x,
													(int)rs->rotationAxis.y, (int)rs->rotationAxis.z);
						dirProj = Math_Dot3Q15(worldlocx, worldlocy, worldlocz, (int)rs->directionAxis.x,
											   (int)rs->directionAxis.y, (int)rs->directionAxis.z);
						upProj = Math_Dot3Q15(worldlocx, worldlocy, worldlocz, (int)rs->upAxis.x,
											  (int)rs->upAxis.y, (int)rs->upAxis.z);
						(void)rotationProj;
						g_curCraft->meshRotation[meshIdx] = (uint8_t)(trig2_arctan(upProj, dirProj) >> 8);
					}
				}
			}

			// Per-mesh: animated textures, hull-damage effects, crew/gun mesh idle spin.
			remainingMeshes = meshCount;
			for (m = 0; remainingMeshes != 0; ++m, --remainingMeshes) {
				MeshType meshType = ModelMesh_GetObjectTypeMeshType(objectTypeIndex, m);

				if (meshType == 3) {
					// Animated-texture mesh: advance the frame stored in componentState[49],
					// temporarily reusing OBJ_AnimationTextureGroup2008's model info.
					// Modern port: XWA_CRAFT_ANIM_FRAME keeps the frame in its
					// own field, because a model with 50 or more meshes uses
					// componentState[49] for a mesh.
					ObjectTypeId savedType = g_objectTable[(uint16_t)objIdx].objectType;
					uint16_t frame = XWA_CRAFT_ANIM_FRAME(g_curCraft);

					g_flightObjectAnimFrameScratch = frame;
					g_objectTable[(uint16_t)objIdx].objectType = OBJ_AnimationTextureGroup2008;
					if (frame != 0 &&
						g_objectTypes[g_objectTable[(uint16_t)objIdx].objectType].texLevels != NULL) {
						ObjectTypeInfo* mi = &g_objectTypes[g_objectTable[(uint16_t)objIdx].objectType];
						g_flightObjectAnimFrameScratch = (uint16_t)(frame + 1u);
						if (g_flightObjectAnimFrameScratch > mi->frameCount) {
							if ((mi->flags & OBJECT_TYPE_FLAG_ANIMATION_LOOPS) != 0) {
								g_flightObjectAnimFrameScratch = 1;
							} else {
								g_flightObjectAnimFrameScratch = 0;
								g_objectTable[(uint16_t)objIdx].objectType = OBJ_None;
								if (objIdx >= g_activeRegionObjectSlotStart &&
									objIdx < g_activeRegionCraftObjectSlotEnd) {
									CraftData* c2 = g_objectTable[(uint16_t)objIdx].mobj->pCraft;
									if (c2 != NULL) {
										Craft_ClearEffectiveAiObjectLink(c2);
									}
								}
							}
						}
					}
					g_objectTable[(uint16_t)objIdx].objectType = savedType;
					XWA_CRAFT_ANIM_FRAME(g_curCraft) = (uint8_t)g_flightObjectAnimFrameScratch;
				}

				// Cosmetic hull breakup effects on a dying craft.
				if (g_curCraft->craftState == CRAFT_STATE_DYING) {
					if (objectType != OBJ_NoAsset_222) {
						if (ModelMesh_HasFuselage(objectTypeIndex) ||
							g_objectTable[(uint16_t)objIdx].genusId == 0) {
							if ((uint16_t)GameRand() < 0x1800u) {
								Object_SpawnEffectFragment((uint16_t)objIdx);
							}
							if (g_objectTable[(uint16_t)objIdx].mobj->ejectionSpawnCount) {
								FlightObject_SpawnEscapePodOrPilot((uint16_t)objIdx);
								--g_objectTable[(uint16_t)objIdx].mobj->ejectionSpawnCount;
							}
						} else if (g_objectTable[(uint16_t)objIdx].mobj->pCraft->componentState[m] != 4) {
							if (m % 3 == 0) {
								Craft_SpawnMainHullExplosionEffects((uint16_t)objIdx, 0);
							}
						}
					}
				}

				// Gun/crew mesh idle spin.
				if (doRotate) {
					if (meshType == 11 || meshType == 23 || meshType == 12 || meshType == 24 ||
						meshType == 13 || meshType == 25) {
						uint8_t mr = g_curCraft->meshRotation[m];
						g_curCraft->meshRotation[m] = (mr & 1) ? (uint8_t)(mr + 4) : (uint8_t)(mr - 4);
						if ((uint16_t)GameRand() < 0x200u) {
							g_curCraft->meshRotation[m] ^= 1u;
						}
					}
				}
			}

			// Chaff cloud particles while chaff is active.
			if (g_curCraft->craftState == CRAFT_STATE_NORMAL && g_curCraft->cmTypeId == 1 &&
				g_curCraft->chaffActiveTimer) {
#ifdef XWA_MODERN
				/* The craft's chaff state, before the classic code tests whether it was drawn. */
				XwaEffectRecords_DropChaff((uint16_t)objIdx);
#endif
				if (g_useHardware3D && g_objRenderState[(uint16_t)objIdx].drawnThisFrame) {
					if ((g_gameTime & 0xFFF) != 0) {
						Vec3f localOffset;
						Vec3f direction = { 0.0f, 1.0f, 0.0f };
						int minY = -ModelBounds_GetMinY(objectTypeIndex);
						int sizeX = ModelBounds_GetSizeX(objectTypeIndex);
						int sizeZ = ModelBounds_GetSizeZ(objectTypeIndex);

						localOffset.x = (float)(Particle_RandSignedUnitFloat() * (double)sizeX);
						localOffset.y = (float)((double)minY * 1.25);
						localOffset.z = (float)(Particle_RandSignedUnitFloat() * (double)sizeZ);
						Particle_AttachEffectToObject(10, (uint16_t)objIdx, &localOffset, &direction);
					}
				} else {
					Object_SpawnLocalEffectFragment((uint16_t)objIdx);
					Object_SpawnLocalEffectFragment((uint16_t)objIdx);
					Object_SpawnLocalEffectFragment((uint16_t)objIdx);
				}
			}

#ifdef XWA_MODERN
			/* A model with crew.always_animate animates its crew on every
			   object, in every view. Pilots keep their own call below. */
			if ((g_objectTable[(uint16_t)objIdx].playerOwnerIdx != -1 && g_flightPlayerCount == 1 &&
				 g_players[g_localPlayer].viewState.externalCameraActive) ||
				(objectType != OBJ_RebelPilot && objectType != OBJ_ImperialPilot &&
				 XwaArticulation_CrewAlwaysAnimates(objIdx))) {
#else
			if (g_objectTable[(uint16_t)objIdx].playerOwnerIdx != -1 && g_flightPlayerCount == 1 &&
				g_players[g_localPlayer].viewState.externalCameraActive) {
#endif
				FlightObject_AnimateCrewMeshRotations((uint16_t)objIdx, 0);
			}
			if (objectType == OBJ_RebelPilot || objectType == OBJ_ImperialPilot) {
				FlightObject_AnimateCrewMeshRotations((uint16_t)objIdx, 0);
			}
		}
	}

	// ---- Phase 3: Death Star superlaser sequencing ----
	if (g_deathStarSuperlaserRegions[regionIdx].enabled) {
		if (!g_deathStarSuperlaserRegions[regionIdx].shotActive) {
			int shotStartGameTime = g_deathStarSuperlaserRegions[regionIdx].shotStartGameTime;

			if (g_deathStarSuperlaserRegions[regionIdx].alternateDelayPhase) {
				if (g_gameTime - shotStartGameTime >
					g_deathStarSuperlaserRegions[regionIdx].repeatShotDelayTicks) {
					DeathStar_SelectSuperlaserTarget(0xFFFFu);
					g_deathStarSuperlaserRegions[regionIdx].shotActive = 1;
					g_deathStarSuperlaserRegions[regionIdx].shotStartGameTime = g_gameTime;
					g_deathStarSuperlaserRegions[regionIdx].beamLightActive = 0;
				}
			} else if (g_gameTime - shotStartGameTime >
					   g_deathStarSuperlaserRegions[regionIdx].firstShotDelayTicks) {
				DeathStar_SelectSuperlaserTarget(0xFFFFu);
				g_deathStarSuperlaserRegions[regionIdx].shotActive = 1;
				g_deathStarSuperlaserRegions[regionIdx].shotStartGameTime = g_gameTime;
				g_deathStarSuperlaserRegions[regionIdx].alternateDelayPhase = 1;
				g_deathStarSuperlaserRegions[regionIdx].beamLightActive = 0;
			}
			return;
		}

		{
			int elapsed = g_gameTime - g_deathStarSuperlaserRegions[regionIdx].shotStartGameTime;
			int warmupTicks = g_deathStarSuperlaserRegions[regionIdx].warmupTicks;

			if (elapsed < warmupTicks) {
				// Warm-up: ramp the beam emitter sprite frame.
				double t = (double)elapsed / (double)warmupTicks;
				uint16_t frameCount = g_objectTypes[488].frameCount;

				if (t >= 0.5) {
					WorldRectRecord* spr = g_deathStarSuperlaserRegions[regionIdx].beamSpriteRect;
					spr->frame =
						(spr->frame == frameCount - 1) ? (uint8_t)frameCount : (uint8_t)(frameCount - 1);
				} else {
					int span = (uint16_t)(frameCount - 2);
					g_deathStarSuperlaserRegions[regionIdx].beamSpriteRect->frame =
						(uint8_t)((int64_t)((t + t) * (double)span) + 1);
				}
				return;
			}

			if (!g_deathStarSuperlaserRegions[regionIdx].beamLightActive) {
				DeathStar_FireSuperlaser();
			}
			if (elapsed > g_deathStarSuperlaserRegions[regionIdx].warmupTicks +
							  g_deathStarSuperlaserRegions[regionIdx].travelTicks +
							  g_deathStarSuperlaserRegions[regionIdx].holdTicks) {
				g_deathStarSuperlaserRegions[regionIdx].shotActive = 0;
				g_deathStarSuperlaserRegions[regionIdx].beamLightActive = 0;
				collide_damagecraft(g_deathStarSuperlaserRegions[regionIdx].targetObjIdx, 0xFFFFu,
									g_deathStarSuperlaserRegions[regionIdx].laserObjIdx, 0, 0);
				g_objectTable[g_deathStarSuperlaserRegions[regionIdx].laserObjIdx].objectType = OBJ_None;
			}

			{
				int afterWarmup = elapsed - g_deathStarSuperlaserRegions[regionIdx].warmupTicks;
				if (afterWarmup >= g_deathStarSuperlaserRegions[regionIdx].holdTicks) {
					// Travel: drive the laser object from beam start toward the target.
					int travel = afterWarmup - g_deathStarSuperlaserRegions[regionIdx].holdTicks;
					double frac =
						(double)travel / (double)g_deathStarSuperlaserRegions[regionIdx].travelTicks;
					double dx =
						(double)g_objectTable[(uint16_t)g_deathStarSuperlaserRegions[regionIdx].targetObjIdx]
							.world_x -
						(double)g_deathStarSuperlaserRegions[regionIdx].beamStartX;
					float dy = (float)((double)g_objectTable[(uint16_t)g_deathStarSuperlaserRegions[regionIdx]
																 .targetObjIdx]
										   .world_y -
									   (double)g_deathStarSuperlaserRegions[regionIdx].beamStartY);
					float dz = (float)((double)g_objectTable[(uint16_t)g_deathStarSuperlaserRegions[regionIdx]
																 .targetObjIdx]
										   .world_z -
									   (double)g_deathStarSuperlaserRegions[regionIdx].beamStartZ);
					double dist = sqrt(dx * dx + (double)(dy * dy) + (double)(dz * dz));
					double inv = 1.0 / dist;

					g_deathStarSuperlaserRegions[regionIdx].remainingDistance = (float)dist;
					g_objectTable[g_deathStarSuperlaserRegions[regionIdx].laserObjIdx].world_x =
						(int)(int64_t)(inv * dx * frac *
										   g_deathStarSuperlaserRegions[regionIdx].remainingDistance +
									   (double)g_deathStarSuperlaserRegions[regionIdx].beamStartX);
					g_objectTable[g_deathStarSuperlaserRegions[regionIdx].laserObjIdx].world_y =
						(int)(int64_t)(inv * dy * g_deathStarSuperlaserRegions[regionIdx].remainingDistance *
										   frac +
									   (double)g_deathStarSuperlaserRegions[regionIdx].beamStartY);
					g_objectTable[g_deathStarSuperlaserRegions[regionIdx].laserObjIdx].world_z =
						(int)(int64_t)(inv * dz * g_deathStarSuperlaserRegions[regionIdx].remainingDistance *
										   frac +
									   (double)g_deathStarSuperlaserRegions[regionIdx].beamStartZ);
					g_deathStarSuperlaserRegions[regionIdx].remainingDistance =
						(float)((1.0 - frac) * g_deathStarSuperlaserRegions[regionIdx].remainingDistance);
					g_deathStarSuperlaserRegions[regionIdx].beamSpriteRect->frame = 0;
				} else {
					uint16_t frameCount = g_objectTypes[488].frameCount;
					WorldRectRecord* spr = g_deathStarSuperlaserRegions[regionIdx].beamSpriteRect;
					spr->frame =
						(spr->frame == frameCount - 1) ? (uint8_t)frameCount : (uint8_t)(frameCount - 1);
				}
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
			objIdx = g_activeRegionObjectSlotStart;
			if ((uint16_t)objIdx < g_activeRegionCraftObjectSlotEnd) {
				do {
					if ((uint16_t)objIdx != g_deathStarSuperlaserRegions[regionIdx].targetObjIdx &&
						collide_CheckSweptModelCollision(g_deathStarSuperlaserRegions[regionIdx].laserObjIdx,
														 objIdx) > 0) {
						collide_damagecraft((uint16_t)objIdx, 0xFFFFu,
											g_deathStarSuperlaserRegions[regionIdx].laserObjIdx, 0, 0);
					}
					++objIdx;
				} while ((uint16_t)objIdx < g_activeRegionCraftObjectSlotEnd);
			}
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
	volatile int joystickButtons;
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
#ifndef XWA_MODERN
		joystickButtons = 0;
#endif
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
			int filteredMask;
			unsigned int i;

			keyModAlt2 = 0;
			keyModAlt3 = 0;
			hatMasks[0] = 0;
			hatMasks[1] = 0;
			hatMasks[2] = 0;
			hatMasks[3] = 0;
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

					if ((g_controlMask & buttonBit) == 0) {
						if (key != 0) {
							joystickButtons &= ~buttonBit;
						} else {
							key = buttonKey;
						}
					}
				}

				buttonBit <<= 1;
			}

			filteredMask = joystickButtons;
			g_controlMask = joystickButtons;
			for (i = 0; i < 4u; ++i) {
				if (hatMasks[i] != 0) {
					filteredMask &= ~hatMasks[i];
				}
			}
			g_controlMask = filteredMask;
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

/* The world state's records, in the original's byte layout. The original
 * copies ObjectRecord, MobileObject and the mission globals with memcpy, so
 * these structs follow the field order of the original's memory (the IDB
 * types), not of the port's structs. Films recorded by the original game
 * use this layout. */
#pragma pack(push, 1)
typedef struct FlightSerializedObjectRecord {
	uint16_t objectSignature;
	uint16_t objectType;
	uint8_t genusId;
	uint8_t flightGroupIdx;
	uint8_t regionIdx;
	int32_t world_x;
	int32_t world_y;
	int32_t world_z;
	uint16_t yaw;
	uint16_t pitch;
	uint16_t roll;
	uint16_t angleD;
	uint16_t typeSpecificWord;
	uint8_t typeSpecificByte0;
	uint8_t typeSpecificByte1;
	int32_t playerOwnerIdx;
	uint32_t mobj;
} FlightSerializedObjectRecord;

typedef struct FlightSerializedMobileObject {
	uint8_t state;
	uint8_t motionFlags;
	int32_t instanceExtent;
	int32_t simStateTimestamp;
	int32_t prevWorldX;
	int32_t prevWorldY;
	int32_t prevWorldZ;
	uint8_t proximityList[101];
	int16_t rollImpulseRate;
	int16_t spinRate;
	uint16_t spinRateFrac;
	uint16_t spinDecelRate;
	int16_t spinAngleQ16;
	uint16_t speed;
	uint16_t speedRemainder;
	int32_t damageAmount;
	int32_t lifetimeTimer;
	uint16_t framesAlive;
	int16_t sourceObjIdx;
	uint16_t sourceObjectType;
	int8_t iff;
	uint8_t team;
	uint8_t nodeSwitchIndex;
	uint16_t ejectionSpawnCount;
	int32_t collisionObjIdx;
	uint8_t velocityOverrideActive;
	uint16_t velocityOverrideSpeed;
	uint16_t velocityOverrideElapsed;
	uint16_t velocityOverrideDuration;
	int16_t velocityOverrideDirX;
	int16_t velocityOverrideDirY;
	int16_t velocityOverrideDirZ;
	int16_t renderOffsetX;
	int16_t renderOffsetY;
	int16_t renderOffsetZ;
	float spinAxisX;
	float spinAxisY;
	float spinAxisZ;
	char moveVectorDirty;
	int16_t moveX;
	int16_t moveY;
	int16_t moveZ;
	uint8_t orientMatrixDirty;
	int16_t cachedFwdX;
	int16_t cachedFwdY;
	int16_t cachedFwdZ;
	int16_t cachedSideX;
	int16_t cachedSideY;
	int16_t cachedSideZ;
	int16_t cachedUpX;
	int16_t cachedUpY;
	int16_t cachedUpZ;
	uint32_t pWarheadGuidance;
	uint32_t pCraft;
	uint32_t pCharData;
} FlightSerializedMobileObject;

typedef struct FlightSerializedCraftData {
	uint8_t bytes[1017];
} FlightSerializedCraftData;

typedef struct FlightSerializedWarheadGuidanceState {
	uint8_t bytes[10];
} FlightSerializedWarheadGuidanceState;

typedef struct FlightSerializedMobileObjectCharData {
	uint8_t bytes[114];
} FlightSerializedMobileObjectCharData;

typedef struct FlightSerializedProximityList {
	uint8_t count;
	int32_t score[16];
	uint16_t objIdx[16];
	int32_t overflowScore;
} FlightSerializedProximityList;

/* The 0x2D32 bytes of globals from g_missionFormatVersion (XWA 0x8053E0) to
 * g_stringDataHandle (0x808112), in address order. The middle part is
 * g_missionFlightRuntimeState (0x80541E), whose port struct isn't packed. */
typedef struct FlightSerializedMissionStateBlock {
	int32_t missionFormatVersion;
	uint8_t flightMissionEndPending;
	uint8_t provingGroundsModeActive;
	uint8_t missionStateByte8053E6;
	uint8_t yardChallengeMode;
	uint16_t unusedMissionInitStateWord[6];
	MissionClock missionElapsedClock;
	MissionClock missionCountdownClock;
	uint16_t nextObjectSignature;
	uint32_t unusedMissionInitStateDword805406;
	uint8_t flightDifficulty;
	uint8_t flightCollisionsEnabled;
	uint8_t flightCraftJumpingEnabled;
	uint8_t missionRandomVariationEnabled;
	uint8_t unusedMissionOptionByte80540E;
	uint8_t flightLocatePlayersEnabled;
	uint8_t aiOpponentsEnabled;
	uint8_t playerFlightGroupWaveMode;
	uint8_t missionTimeLimitActive;
	uint8_t teamVictoryTimeLimitMinutes;
	uint8_t teamVictoryTimeLimitStarted;
	uint8_t craftImpactBounceEnabled;
	int32_t connectedPlayerCount;
	int32_t maxConnectedPlayerCountThisMission;
	int32_t teamScores[TEAM_SCORE_KIND_COUNT][10];
	uint16_t teamKillStats[TEAM_KILL_STAT_COUNT][10];
	uint16_t teamFgCounters[TEAM_FG_COUNTER_COUNT][10][192];
	uint8_t teamFgDesignationCode[10][192];
	uint8_t globalPrimaryGoalStatus;
	uint16_t globalGoalStatusUnused;
	uint8_t globalBonusGoalStatus;
	uint8_t teamGlobalGoalState[10][TEAM_GOAL_KIND_COUNT];
	uint8_t teamGoalStatus[10][TEAM_GOAL_KIND_COUNT];
	uint16_t globalGoalTriggerCounts[GOAL_TRIGGER_COUNTER_COUNT][10][3][4];
	int32_t teamMissionCompletionTimeSeconds[10];
	uint8_t teamHasCountableCraft[10];
	uint8_t teamActiveGoalSequence[10];
	uint8_t teamReinforcementCalled[10];
	uint8_t missionMessageTriggered[64];
	/* 63 entries: the port's array has 64, but the original's 64th entry is
	   g_missionGlobalUnitCraftCount[0]. */
	int32_t missionMessageDelayCountdown[63];
	int32_t missionGlobalUnitCraftCount[41];
	int32_t activeMissionRegionCount;
	MissionRegionHyperPointTables missionRegionHyperPoints;
} FlightSerializedMissionStateBlock;
#pragma pack(pop)

typedef char xwa_flight_serialized_object_record_size[(sizeof(FlightSerializedObjectRecord) == 39) ? 1 : -1];
typedef char xwa_flight_serialized_mobile_object_size[(sizeof(FlightSerializedMobileObject) == 229) ? 1 : -1];
typedef char xwa_flight_serialized_craft_data_size[(sizeof(FlightSerializedCraftData) == 1017) ? 1 : -1];
typedef char xwa_flight_serialized_warhead_guidance_state_size
	[(sizeof(FlightSerializedWarheadGuidanceState) == 10) ? 1 : -1];
typedef char xwa_flight_serialized_mobile_object_char_data_size
	[(sizeof(FlightSerializedMobileObjectCharData) == 114) ? 1 : -1];
typedef char
	xwa_flight_serialized_proximity_list_size[(sizeof(FlightSerializedProximityList) == 101) ? 1 : -1];
typedef char xwa_flight_serialized_mission_state_block_size
	[(sizeof(FlightSerializedMissionStateBlock) == 0x2D32) ? 1 : -1];

/* Offsets from the IDB types ObjectRecord, MobileObject,
   MobileObjectProximityList and MissionFlightRuntimeState, and from the
   addresses of the mission globals. */
#define XWA_FLIGHT_SERIALIZED_OFFSET(type, field, offset)                                                    \
	typedef char xwa_flight_serialized_offset_##type##_##field[(offsetof(type, field) == (offset)) ? 1 : -1]
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedObjectRecord, objectType, 0x02);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedObjectRecord, world_x, 0x07);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedObjectRecord, yaw, 0x13);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedObjectRecord, playerOwnerIdx, 0x1F);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedObjectRecord, mobj, 0x23);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, proximityList, 0x16);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, rollImpulseRate, 0x7B);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, speed, 0x85);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, damageAmount, 0x89);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, collisionObjIdx, 0x9C);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, velocityOverrideActive, 0xA0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, spinAxisX, 0xB3);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, moveX, 0xC0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, orientMatrixDirty, 0xC6);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, cachedUpZ, 0xD7);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, pWarheadGuidance, 0xD9);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, pCraft, 0xDD);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMobileObject, pCharData, 0xE1);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedProximityList, score, 0x01);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedProximityList, objIdx, 0x41);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedProximityList, overflowScore, 0x61);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, missionElapsedClock, 0x8053F4 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, nextObjectSignature, 0x805404 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, flightDifficulty, 0x80540A - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, craftImpactBounceEnabled,
							 0x805415 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, connectedPlayerCount, 0x805416 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, teamScores, 0x80541E - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, globalGoalStatusUnused,
							 0x80541E + 0x2621 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, globalGoalTriggerCounts,
							 0x80541E + 0x2660 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, teamReinforcementCalled,
							 0x80541E + 0x287C - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, missionMessageTriggered, 0x807CA4 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, missionMessageDelayCountdown,
							 0x807CE4 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, missionGlobalUnitCraftCount,
							 0x807DE0 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, activeMissionRegionCount,
							 0x807E84 - 0x8053E0);
XWA_FLIGHT_SERIALIZED_OFFSET(FlightSerializedMissionStateBlock, missionRegionHyperPoints,
							 0x807E88 - 0x8053E0);
#undef XWA_FLIGHT_SERIALIZED_OFFSET

#ifdef XWA_MODERN
static FlightSerializedMissionStateBlock g_flightSerializedMissionStateBlock;
static uint8_t g_flightSerializedYardContextBlock[sizeof(YardContext)];

/* The world state stores each pointer into a pool as a byte offset plus 1,
 * or 0 for NULL. The offsets use the original's record sizes, which are
 * smaller than the port's (ObjectRecord 39 bytes, MobileObject 229, CraftData
 * 1017, WarheadGuidanceState 10, MobileObjectCharData 114). So an offset is
 * the entry index times the original record size, not a port byte offset. */
enum {
	FLIGHT_ORIGINAL_OBJECT_RECORD_SIZE = 39,
	FLIGHT_ORIGINAL_MOBILE_OBJECT_SIZE = 229,
	FLIGHT_ORIGINAL_CRAFT_DATA_SIZE = 1017,
	FLIGHT_ORIGINAL_WARHEAD_GUIDANCE_SIZE = 10,
	FLIGHT_ORIGINAL_CHAR_DATA_SIZE = 114,
};

static uint32_t FlightWorldState_EncodeEntry(const void* ptr, const void* base, size_t entrySize,
											 uint32_t originalSize) {
	if (ptr == NULL) {
		return 0;
	}

	return (uint32_t)((size_t)((const uint8_t*)ptr - (const uint8_t*)base) / entrySize * originalSize + 1u);
}

/* Returns NULL and logs an error when the offset doesn't point to one of the
   pool's `count` entries. Only a damaged film, or one recorded with another
   layout, does that. */
static void* FlightWorldState_DecodeEntry(uint32_t encoded, void* base, size_t entrySize,
										  uint32_t originalSize, size_t count, const char* pool) {
	uint32_t index;

	if (encoded == 0) {
		return NULL;
	}
	index = (encoded - 1u) / originalSize;
	if ((encoded - 1u) % originalSize != 0 || index >= count) {
		Aeron_LogError("xwa.film",
					   "world state: offset %u doesn't point to an entry of the %s pool (%u "
					   "entries); using a null pointer",
					   encoded - 1u, pool, (unsigned)count);
		return NULL;
	}
	return (uint8_t*)base + (size_t)index * entrySize;
}

#define FLIGHT_ENCODE_ENTRY(ptr, base, originalSize)                                                         \
	FlightWorldState_EncodeEntry((ptr), (base), sizeof(*(base)), (originalSize))
#define FLIGHT_DECODE_ENTRY(encoded, base, originalSize, count, pool)                                        \
	FlightWorldState_DecodeEntry((encoded), (base), sizeof(*(base)), (originalSize), (count), (pool))

/* The number of entries in the mobile object pool, as Mission_Init allocates it. */
static size_t FlightWorldState_MobileObjectCount(void) {
	return (size_t)g_localDebrisObjectSlotsTotal + g_localEffectObjectSlotsTotal +
		   g_regionMainObjectSlotsTotal;
}

static void FlightWorldState_WriteBlock(uint8_t** cursor, const void* src, size_t size) {
	memcpy(*cursor, src, size);
	*cursor += size;
}

/* Where Flight_SerializeWorldState writes. It counts every byte but copies
   only those that fit in `capacity`, so `size` ends as the size of the whole
   state, even when the buffer is too small for it. */
typedef struct FlightWorldStateWriter {
	uint8_t* buffer;
	size_t capacity;
	size_t size;
} FlightWorldStateWriter;

static void FlightWorldState_Write(FlightWorldStateWriter* writer, const void* src, size_t size) {
	if (size != 0 && writer->size <= writer->capacity && size <= writer->capacity - writer->size) {
		memcpy(writer->buffer + writer->size, src, size);
	}
	writer->size += size;
}

static void FlightWorldState_SerializeObjectRecord(FlightSerializedObjectRecord* dst,
												   const ObjectRecord* src) {
	dst->objectSignature = src->objectSignature;
	dst->objectType = (uint16_t)src->objectType;
	dst->genusId = (uint8_t)src->genusId;
	dst->flightGroupIdx = src->flightGroupIdx;
	dst->regionIdx = src->regionIdx;
	dst->world_x = src->world_x;
	dst->world_y = src->world_y;
	dst->world_z = src->world_z;
	dst->yaw = src->yaw;
	dst->pitch = src->pitch;
	dst->roll = src->roll;
	dst->angleD = src->angleD;
	dst->typeSpecificWord = src->typeSpecificWord;
	dst->typeSpecificByte0 = src->typeSpecificByte[0];
	dst->typeSpecificByte1 = src->typeSpecificByte[1];
	dst->playerOwnerIdx = src->playerOwnerIdx;
	dst->mobj = FLIGHT_ENCODE_ENTRY(src->mobj, g_mobileObjectPoolBase, FLIGHT_ORIGINAL_MOBILE_OBJECT_SIZE);
}

static void FlightWorldState_SerializeProximityList(uint8_t dstBytes[101],
													const MobileObjectProximityList* src) {
	FlightSerializedProximityList* dst;

	dst = (FlightSerializedProximityList*)dstBytes;
	dst->count = src->count;
	memcpy(dst->score, src->score, sizeof(dst->score));
	memcpy(dst->objIdx, src->objIdx, sizeof(dst->objIdx));
	dst->overflowScore = src->overflowScore;
}

static void FlightWorldState_SerializeMobileObject(FlightSerializedMobileObject* dst,
												   const MobileObject* src) {
	dst->state = src->state;
	dst->motionFlags = src->motionFlags;
	dst->instanceExtent = src->instanceExtent;
	dst->simStateTimestamp = src->simStateTimestamp;
	dst->prevWorldX = src->prevWorldX;
	dst->prevWorldY = src->prevWorldY;
	dst->prevWorldZ = src->prevWorldZ;
	FlightWorldState_SerializeProximityList(dst->proximityList, &src->proximityList);
	dst->rollImpulseRate = src->rollImpulseRate;
	dst->spinRate = src->spinRate;
	dst->spinRateFrac = src->spinRateFrac;
	dst->spinDecelRate = src->spinDecelRate;
	dst->spinAngleQ16 = src->spinAngleQ16;
	dst->speed = src->speed;
	dst->speedRemainder = src->speedRemainder;
	dst->damageAmount = src->damageAmount;
	dst->lifetimeTimer = src->lifetimeTimer;
	dst->framesAlive = src->framesAlive;
	dst->sourceObjIdx = src->sourceObjIdx;
	dst->sourceObjectType = src->sourceObjectType;
	dst->iff = src->iff;
	dst->team = src->team;
	dst->nodeSwitchIndex = src->nodeSwitchIndex;
	dst->ejectionSpawnCount = src->ejectionSpawnCount;
	dst->collisionObjIdx = src->collisionObjIdx;
	dst->velocityOverrideActive = src->velocityOverrideActive;
	dst->velocityOverrideSpeed = src->velocityOverrideSpeed;
	dst->velocityOverrideElapsed = src->velocityOverrideElapsed;
	dst->velocityOverrideDuration = src->velocityOverrideDuration;
	dst->velocityOverrideDirX = src->velocityOverrideDirX;
	dst->velocityOverrideDirY = src->velocityOverrideDirY;
	dst->velocityOverrideDirZ = src->velocityOverrideDirZ;
	dst->renderOffsetX = src->renderOffsetX;
	dst->renderOffsetY = src->renderOffsetY;
	dst->renderOffsetZ = src->renderOffsetZ;
	dst->spinAxisX = src->spinAxisX;
	dst->spinAxisY = src->spinAxisY;
	dst->spinAxisZ = src->spinAxisZ;
	dst->moveVectorDirty = src->moveVectorDirty;
	dst->moveX = src->moveX;
	dst->moveY = src->moveY;
	dst->moveZ = src->moveZ;
	dst->orientMatrixDirty = src->orientMatrixDirty;
	dst->cachedFwdX = src->cachedFwdX;
	dst->cachedFwdY = src->cachedFwdY;
	dst->cachedFwdZ = src->cachedFwdZ;
	dst->cachedSideX = src->cachedSideX;
	dst->cachedSideY = src->cachedSideY;
	dst->cachedSideZ = src->cachedSideZ;
	dst->cachedUpX = src->cachedUpX;
	dst->cachedUpY = src->cachedUpY;
	dst->cachedUpZ = src->cachedUpZ;
	dst->pWarheadGuidance = FLIGHT_ENCODE_ENTRY(src->pWarheadGuidance, g_warheadGuidancePoolBase,
												FLIGHT_ORIGINAL_WARHEAD_GUIDANCE_SIZE);
	dst->pCraft = FLIGHT_ENCODE_ENTRY(src->pCraft, g_craftDataPoolBase, FLIGHT_ORIGINAL_CRAFT_DATA_SIZE);
	dst->pCharData =
		FLIGHT_ENCODE_ENTRY(src->pCharData, g_mobileObjectCharDataPool, FLIGHT_ORIGINAL_CHAR_DATA_SIZE);
}

/* The 1017-byte CraftData record keeps the original layout. The modern
 * CraftData grows its per-mesh, engine-emitter and rack arrays in place and
 * moves the componentState[49] byte to its own field, so each stock range is
 * copied to its original offset; the grown ranges travel in the world-state
 * extension block (FlightWorldState_WriteExtension). */
typedef struct FlightCraftWireRange {
	uint16_t wireOffset;
	uint16_t fieldOffset;
	uint16_t size;
} FlightCraftWireRange;

static const FlightCraftWireRange g_flightCraftWireRanges[] = {
	{ 0x000, 0, 0x22E },                                /* prefix */
	{ 0x22E, offsetof(CraftData, componentState), 49 }, /* 0x25F: anim frame */
	{ 0x260, offsetof(CraftData, meshRotation), XWA_STOCK_MESH_SLOT_COUNT },
	{ 0x292, offsetof(CraftData, componentHp), XWA_STOCK_MESH_SLOT_COUNT },
	{ 0x2C4, offsetof(CraftData, playerCommandAvoidTargetObjIdx), 0x2CF - 0x2C4 },
	{ 0x2CF, offsetof(CraftData, engineEmitterHealth), XWA_STOCK_ENGINE_EMITTER_COUNT },
	{ 0x2DF, offsetof(CraftData, warheadData), XWA_STOCK_WEAPON_SLOT_COUNT * sizeof(WarheadInventoryEntry) },
	{ 0x3BF, offsetof(CraftData, turretAim), 0x3F5 - 0x3BF },
};

typedef char xwa_flight_craft_wire_component_state[(offsetof(CraftData, componentState) == 0x22E) ? 1 : -1];
typedef char xwa_flight_craft_wire_between[(offsetof(CraftData, engineEmitterHealth) -
												offsetof(CraftData, playerCommandAvoidTargetObjIdx) ==
											0x2CF - 0x2C4)
											   ? 1
											   : -1];
typedef char
	xwa_flight_craft_wire_tail[(offsetof(CraftData, reserved3ED) + sizeof(((CraftData*)0)->reserved3ED) -
									offsetof(CraftData, turretAim) ==
								0x3F5 - 0x3BF)
								   ? 1
								   : -1];

enum {
	FLIGHT_SERIALIZED_CRAFT_ANIM_FRAME_OFFSET = 0x25F,
	FLIGHT_SERIALIZED_CRAFT_EFFECTIVE_LINK_OFFSET = 0x3F5
};

static void FlightWorldState_SerializeCraftData(FlightSerializedCraftData* dst, const CraftData* src) {
	uint32_t encodedLink;
	size_t range;

	memset(dst, 0, sizeof(*dst));
	for (range = 0; range < sizeof g_flightCraftWireRanges / sizeof g_flightCraftWireRanges[0]; ++range) {
		const FlightCraftWireRange* wire = &g_flightCraftWireRanges[range];
		memcpy(&dst->bytes[wire->wireOffset], (const uint8_t*)src + wire->fieldOffset, wire->size);
	}
	dst->bytes[FLIGHT_SERIALIZED_CRAFT_ANIM_FRAME_OFFSET] = XWA_CRAFT_ANIM_FRAME(src);
	encodedLink =
		FLIGHT_ENCODE_ENTRY(src->effectiveAiObjectLink, g_objectTable, FLIGHT_ORIGINAL_OBJECT_RECORD_SIZE);
	Aeron_WriteU32Le(&dst->bytes[FLIGHT_SERIALIZED_CRAFT_EFFECTIVE_LINK_OFFSET], encodedLink);
}

static void FlightWorldState_SerializeWarheadGuidance(FlightSerializedWarheadGuidanceState* dst,
													  const WarheadGuidanceState* src) {
	memcpy(&dst->bytes[0], &src->sourcePlayerIdx, 4);
	memcpy(&dst->bytes[4], &src->targetObjIdx, 4);
	memcpy(&dst->bytes[8], &src->minSpeed, 2);
}

static void FlightWorldState_BuildMissionStateBlock(FlightSerializedMissionStateBlock* block) {
	const MissionFlightRuntimeState* state = &g_missionFlightRuntimeState;

	memset(block, 0, sizeof(*block));
	block->missionFormatVersion = g_missionFormatVersion;
	block->flightMissionEndPending = g_flightMissionEndPending;
	block->provingGroundsModeActive = g_provingGroundsModeActive;
	block->missionStateByte8053E6 = g_missionStateByte8053E6;
	block->yardChallengeMode = g_yardChallengeMode;
	block->unusedMissionInitStateWord[0] = g_unusedMissionInitStateWord0;
	block->unusedMissionInitStateWord[1] = g_unusedMissionInitStateWord1;
	block->unusedMissionInitStateWord[2] = g_unusedMissionInitStateWord2;
	block->unusedMissionInitStateWord[3] = g_unusedMissionInitStateWord3;
	block->unusedMissionInitStateWord[4] = g_unusedMissionInitStateWord4;
	block->unusedMissionInitStateWord[5] = g_unusedMissionInitStateWord5;
	block->missionElapsedClock = g_missionElapsedClock;
	block->missionCountdownClock = g_missionCountdownClock;
	block->nextObjectSignature = g_nextObjectSignature;
	block->unusedMissionInitStateDword805406 = (uint32_t)g_unusedMissionInitStateDword805406;
	block->flightDifficulty = g_flightDifficulty;
	block->flightCollisionsEnabled = g_flightCollisionsEnabled;
	block->flightCraftJumpingEnabled = g_flightCraftJumpingEnabled;
	block->missionRandomVariationEnabled = g_missionRandomVariationEnabled;
	block->flightLocatePlayersEnabled = g_flightLocatePlayersEnabled;
	block->aiOpponentsEnabled = g_aiOpponentsEnabled;
	block->playerFlightGroupWaveMode = g_playerFlightGroupWaveMode;
	block->missionTimeLimitActive = g_missionTimeLimitActive;
	block->teamVictoryTimeLimitMinutes = g_teamVictoryTimeLimitMinutes;
	block->teamVictoryTimeLimitStarted = g_teamVictoryTimeLimitStarted;
	block->craftImpactBounceEnabled = g_craftImpactBounceEnabled;
	block->connectedPlayerCount = g_connectedPlayerCount;
	block->maxConnectedPlayerCountThisMission = g_maxConnectedPlayerCountThisMission;
	memcpy(block->teamScores, state->teamScores, sizeof(block->teamScores));
	memcpy(block->teamKillStats, state->teamKillStats, sizeof(block->teamKillStats));
	memcpy(block->teamFgCounters, state->teamFgCounters, sizeof(block->teamFgCounters));
	memcpy(block->teamFgDesignationCode, state->teamFgDesignationCode, sizeof(block->teamFgDesignationCode));
	block->globalPrimaryGoalStatus = state->globalPrimaryGoalStatus;
	block->globalGoalStatusUnused = state->globalGoalStatusUnused;
	block->globalBonusGoalStatus = state->globalBonusGoalStatus;
	memcpy(block->teamGlobalGoalState, state->teamGlobalGoalState, sizeof(block->teamGlobalGoalState));
	memcpy(block->teamGoalStatus, state->teamGoalStatus, sizeof(block->teamGoalStatus));
	memcpy(block->globalGoalTriggerCounts, state->globalGoalTriggerCounts,
		   sizeof(block->globalGoalTriggerCounts));
	memcpy(block->teamMissionCompletionTimeSeconds, state->teamMissionCompletionTimeSeconds,
		   sizeof(block->teamMissionCompletionTimeSeconds));
	memcpy(block->teamHasCountableCraft, state->teamHasCountableCraft, sizeof(block->teamHasCountableCraft));
	memcpy(block->teamActiveGoalSequence, state->teamActiveGoalSequence,
		   sizeof(block->teamActiveGoalSequence));
	memcpy(block->teamReinforcementCalled, state->teamReinforcementCalled,
		   sizeof(block->teamReinforcementCalled));
	memcpy(block->missionMessageTriggered, g_missionMessageTriggered, sizeof(block->missionMessageTriggered));
	memcpy(block->missionMessageDelayCountdown, g_missionMessageDelayCountdown,
		   sizeof(block->missionMessageDelayCountdown));
	memcpy(block->missionGlobalUnitCraftCount, g_missionGlobalUnitCraftCount,
		   sizeof(block->missionGlobalUnitCraftCount));
	block->activeMissionRegionCount = g_activeMissionRegionCount;
	memcpy(&block->missionRegionHyperPoints, &g_missionRegionHyperPoints, sizeof(g_missionRegionHyperPoints));
}

static void FlightWorldState_RestoreObjectRecord(ObjectRecord* dst, const FlightSerializedObjectRecord* src) {
	dst->objectSignature = src->objectSignature;
	dst->objectType = (ObjectTypeId)src->objectType;
	dst->genusId = src->genusId;
	dst->flightGroupIdx = src->flightGroupIdx;
	dst->regionIdx = src->regionIdx;
	dst->world_x = src->world_x;
	dst->world_y = src->world_y;
	dst->world_z = src->world_z;
	dst->yaw = src->yaw;
	dst->pitch = src->pitch;
	dst->roll = src->roll;
	dst->angleD = src->angleD;
	dst->typeSpecificWord = src->typeSpecificWord;
	dst->typeSpecificByte[0] = src->typeSpecificByte0;
	dst->typeSpecificByte[1] = src->typeSpecificByte1;
	dst->playerOwnerIdx = src->playerOwnerIdx;
	dst->mobj = (MobileObject*)FLIGHT_DECODE_ENTRY(src->mobj, g_mobileObjectPoolBase,
												   FLIGHT_ORIGINAL_MOBILE_OBJECT_SIZE,
												   FlightWorldState_MobileObjectCount(), "mobile object");
}

static void FlightWorldState_RestoreProximityList(MobileObjectProximityList* dst,
												  const uint8_t srcBytes[101]) {
	const FlightSerializedProximityList* src;

	src = (const FlightSerializedProximityList*)srcBytes;
	dst->count = src->count;
	memcpy(dst->score, src->score, sizeof(dst->score));
	memcpy(dst->objIdx, src->objIdx, sizeof(dst->objIdx));
	dst->overflowScore = src->overflowScore;
}

static void FlightWorldState_RestoreMobileObject(MobileObject* dst, const FlightSerializedMobileObject* src) {
	dst->state = src->state;
	dst->motionFlags = src->motionFlags;
	dst->instanceExtent = src->instanceExtent;
	dst->simStateTimestamp = src->simStateTimestamp;
	dst->prevWorldX = src->prevWorldX;
	dst->prevWorldY = src->prevWorldY;
	dst->prevWorldZ = src->prevWorldZ;
	FlightWorldState_RestoreProximityList(&dst->proximityList, src->proximityList);
	dst->rollImpulseRate = src->rollImpulseRate;
	dst->spinRate = src->spinRate;
	dst->spinRateFrac = src->spinRateFrac;
	dst->spinDecelRate = src->spinDecelRate;
	dst->spinAngleQ16 = src->spinAngleQ16;
	dst->speed = src->speed;
	dst->speedRemainder = src->speedRemainder;
	dst->damageAmount = src->damageAmount;
	dst->lifetimeTimer = src->lifetimeTimer;
	dst->framesAlive = src->framesAlive;
	dst->sourceObjIdx = src->sourceObjIdx;
	dst->sourceObjectType = src->sourceObjectType;
	dst->iff = src->iff;
	dst->team = src->team;
	dst->nodeSwitchIndex = src->nodeSwitchIndex;
	dst->ejectionSpawnCount = src->ejectionSpawnCount;
	dst->collisionObjIdx = src->collisionObjIdx;
	dst->velocityOverrideActive = src->velocityOverrideActive;
	dst->velocityOverrideSpeed = src->velocityOverrideSpeed;
	dst->velocityOverrideElapsed = src->velocityOverrideElapsed;
	dst->velocityOverrideDuration = src->velocityOverrideDuration;
	dst->velocityOverrideDirX = src->velocityOverrideDirX;
	dst->velocityOverrideDirY = src->velocityOverrideDirY;
	dst->velocityOverrideDirZ = src->velocityOverrideDirZ;
	dst->renderOffsetX = src->renderOffsetX;
	dst->renderOffsetY = src->renderOffsetY;
	dst->renderOffsetZ = src->renderOffsetZ;
	dst->spinAxisX = src->spinAxisX;
	dst->spinAxisY = src->spinAxisY;
	dst->spinAxisZ = src->spinAxisZ;
	dst->moveVectorDirty = src->moveVectorDirty;
	dst->moveX = src->moveX;
	dst->moveY = src->moveY;
	dst->moveZ = src->moveZ;
	dst->orientMatrixDirty = src->orientMatrixDirty;
	dst->cachedFwdX = src->cachedFwdX;
	dst->cachedFwdY = src->cachedFwdY;
	dst->cachedFwdZ = src->cachedFwdZ;
	dst->cachedSideX = src->cachedSideX;
	dst->cachedSideY = src->cachedSideY;
	dst->cachedSideZ = src->cachedSideZ;
	dst->cachedUpX = src->cachedUpX;
	dst->cachedUpY = src->cachedUpY;
	dst->cachedUpZ = src->cachedUpZ;
	dst->pWarheadGuidance = (WarheadGuidanceState*)FLIGHT_DECODE_ENTRY(
		src->pWarheadGuidance, g_warheadGuidancePoolBase, FLIGHT_ORIGINAL_WARHEAD_GUIDANCE_SIZE,
		(size_t)g_projectileObjectSlotsTotal + 1, "warhead guidance");
	dst->pCraft = (CraftData*)FLIGHT_DECODE_ENTRY(
		src->pCraft, g_craftDataPoolBase, FLIGHT_ORIGINAL_CRAFT_DATA_SIZE, g_craftObjectSlotsTotal, "craft");
	dst->pCharData = (MobileObjectCharData*)FLIGHT_DECODE_ENTRY(
		src->pCharData, g_mobileObjectCharDataPool, FLIGHT_ORIGINAL_CHAR_DATA_SIZE,
		g_mobileObjectCharDataCount, "character data");
}

static void FlightWorldState_RestoreCraftData(CraftData* dst, const FlightSerializedCraftData* src) {
	uint32_t encodedLink;
	size_t range;

	for (range = 0; range < sizeof g_flightCraftWireRanges / sizeof g_flightCraftWireRanges[0]; ++range) {
		const FlightCraftWireRange* wire = &g_flightCraftWireRanges[range];
		memcpy((uint8_t*)dst + wire->fieldOffset, &src->bytes[wire->wireOffset], wire->size);
	}
	XWA_CRAFT_ANIM_FRAME(dst) = src->bytes[FLIGHT_SERIALIZED_CRAFT_ANIM_FRAME_OFFSET];
	encodedLink = Aeron_ReadU32Le(&src->bytes[FLIGHT_SERIALIZED_CRAFT_EFFECTIVE_LINK_OFFSET]);
	dst->effectiveAiObjectLink = (ObjectRecord*)FLIGHT_DECODE_ENTRY(
		encodedLink, g_objectTable, FLIGHT_ORIGINAL_OBJECT_RECORD_SIZE, g_objectTableSlotCount, "object");
}

/* World-state extension block (modern port; no original counterpart). It
 * carries the CraftData fields that the original doesn't have, after the last
 * original item (g_players):
 *   u8 magic[4] 'XWEX', u8 version 2, u16 record count, then per record, for
 *   craft whose model is a GLB replacement: u16 object slot,
 *   componentState[49..254], meshRotation[50..254], componentHp[50..254],
 *   engineEmitterHealth[16..254], warheadData[16..119];
 *   then u16 articulation record count, then per record, for craft whose
 *   articulation state isn't 0 (its value at spawn): u16 object slot,
 *   articulationTicks[6], articulationMotion, articulationAngles[255].
 * Version 1 has no articulation records. Without such craft no block is
 * written, so the state matches the original's byte for byte. */
static const uint8_t g_flightWorldExtensionMagic[4] = { 'X', 'W', 'E', 'X' };
enum {
	FLIGHT_WORLD_EXTENSION_VERSION = 2,
	FLIGHT_WORLD_EXTENSION_HEADER_SIZE = 7,
	FLIGHT_WORLD_EXTENSION_RECORD_SIZE =
		2 + (XWA_CRAFT_MESH_SLOT_COUNT - 49) + 2 * (XWA_CRAFT_MESH_SLOT_COUNT - XWA_STOCK_MESH_SLOT_COUNT) +
		(XWA_CRAFT_ENGINE_EMITTER_COUNT - XWA_STOCK_ENGINE_EMITTER_COUNT) +
		(XWA_CRAFT_WEAPON_SLOT_COUNT - XWA_STOCK_WEAPON_SLOT_COUNT) * (int)sizeof(WarheadInventoryEntry),
	FLIGHT_WORLD_EXTENSION_ARTICULATION_RECORD_SIZE = 2 + (int)sizeof(((CraftData*)0)->articulationTicks) +
													  1 + (int)sizeof(((CraftData*)0)->articulationAngles),
};
typedef char xwa_flight_world_extension_record_size[(FLIGHT_WORLD_EXTENSION_RECORD_SIZE == 2313) ? 1 : -1];
typedef char xwa_flight_world_extension_articulation_record_size
	[(FLIGHT_WORLD_EXTENSION_ARTICULATION_RECORD_SIZE == 525) ? 1 : -1];

/* The largest extension block, for the world-state buffer. */
static size_t FlightWorldState_ExtensionCapacity(void) {
	const size_t extension =
		FLIGHT_WORLD_EXTENSION_HEADER_SIZE + 2 +
		(size_t)(FLIGHT_WORLD_EXTENSION_RECORD_SIZE + FLIGHT_WORLD_EXTENSION_ARTICULATION_RECORD_SIZE) *
			g_craftObjectSlotsTotal;
	/* A film from the original game is read into this buffer before its craft
	   records are converted, and those records can be larger (see
	   original_film.h). */
	const size_t originalFilm =
		(size_t)(XwaOriginalFilm_CraftRecordSize() - FLIGHT_ORIGINAL_CRAFT_DATA_SIZE) *
		g_craftObjectSlotsTotal;

	return extension > originalFilm ? extension : originalFilm;
}

typedef struct FlightWorldExtensionRange {
	uint16_t fieldOffset;
	uint16_t size;
} FlightWorldExtensionRange;

static const FlightWorldExtensionRange g_flightWorldExtensionRanges[] = {
	{ offsetof(CraftData, componentState) + 49, XWA_CRAFT_MESH_SLOT_COUNT - 49 },
	{ offsetof(CraftData, meshRotation) + XWA_STOCK_MESH_SLOT_COUNT,
	  XWA_CRAFT_MESH_SLOT_COUNT - XWA_STOCK_MESH_SLOT_COUNT },
	{ offsetof(CraftData, componentHp) + XWA_STOCK_MESH_SLOT_COUNT,
	  XWA_CRAFT_MESH_SLOT_COUNT - XWA_STOCK_MESH_SLOT_COUNT },
	{ offsetof(CraftData, engineEmitterHealth) + XWA_STOCK_ENGINE_EMITTER_COUNT,
	  XWA_CRAFT_ENGINE_EMITTER_COUNT - XWA_STOCK_ENGINE_EMITTER_COUNT },
	{ offsetof(CraftData, warheadData) + XWA_STOCK_WEAPON_SLOT_COUNT * sizeof(WarheadInventoryEntry),
	  (XWA_CRAFT_WEAPON_SLOT_COUNT - XWA_STOCK_WEAPON_SLOT_COUNT) * sizeof(WarheadInventoryEntry) },
};

/* Returns the craft in `slot` if the world state saves its CraftData, or
   NULL. */
static CraftData* FlightWorldState_SerializedCraft(uint32_t slot) {
	const ObjectRecord* obj = &g_objectTable[slot];

	if (obj->objectType == OBJ_None || obj->mobj == NULL || obj->mobj->pCraft == NULL ||
		(g_objectTypes[(uint16_t)obj->objectType].recordFlags & 4u) != 0) {
		return NULL;
	}
	return obj->mobj->pCraft;
}

static int FlightWorldState_HasArticulation(const CraftData* craft) {
	size_t i;

	if (craft->articulationMotion != 0) {
		return 1;
	}
	for (i = 0; i < sizeof craft->articulationTicks / sizeof craft->articulationTicks[0]; ++i) {
		if (craft->articulationTicks[i] != 0) {
			return 1;
		}
	}
	for (i = 0; i < sizeof craft->articulationAngles / sizeof craft->articulationAngles[0]; ++i) {
		if (craft->articulationAngles[i] != 0) {
			return 1;
		}
	}
	return 0;
}

/* One record of the extension block: the slot, then the craft's extension
   ranges. */
static void FlightWorldState_WriteExtensionRecord(FlightWorldStateWriter* writer, uint16_t objectSlot,
												  const CraftData* craft) {
	size_t range;

	FlightWorldState_Write(writer, &objectSlot, sizeof objectSlot);
	for (range = 0; range < sizeof g_flightWorldExtensionRanges / sizeof g_flightWorldExtensionRanges[0];
		 ++range) {
		FlightWorldState_Write(writer,
							   (const uint8_t*)craft + g_flightWorldExtensionRanges[range].fieldOffset,
							   g_flightWorldExtensionRanges[range].size);
	}
}

size_t FlightWorldState_ExtensionRecordSize(void) { return FLIGHT_WORLD_EXTENSION_RECORD_SIZE; }

void FlightWorldState_EncodeExtensionRecord(uint8_t* dst, uint16_t objectSlot, const CraftData* craft) {
	FlightWorldStateWriter writer;

	writer.buffer = dst;
	writer.capacity = FLIGHT_WORLD_EXTENSION_RECORD_SIZE;
	writer.size = 0;
	FlightWorldState_WriteExtensionRecord(&writer, objectSlot, craft);
}

size_t FlightWorldState_EncodeExtensionBlock(uint8_t* dst, const uint8_t* records, uint16_t count) {
	uint8_t* cursor = dst;
	const uint16_t articulationCount = 0;

	FlightWorldState_WriteBlock(&cursor, g_flightWorldExtensionMagic, sizeof g_flightWorldExtensionMagic);
	*cursor++ = FLIGHT_WORLD_EXTENSION_VERSION;
	FlightWorldState_WriteBlock(&cursor, &count, sizeof count);
	FlightWorldState_WriteBlock(&cursor, records, (size_t)count * FLIGHT_WORLD_EXTENSION_RECORD_SIZE);
	FlightWorldState_WriteBlock(&cursor, &articulationCount, sizeof articulationCount);
	return (size_t)(cursor - dst);
}

static void FlightWorldState_WriteExtension(FlightWorldStateWriter* writer) {
	uint32_t slot;
	uint16_t count = 0;
	uint16_t articulationCount = 0;
	const uint8_t version = FLIGHT_WORLD_EXTENSION_VERSION;

	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		const CraftData* craft = FlightWorldState_SerializedCraft(slot);

		if (craft == NULL) {
			continue;
		}
		if (XwaModelRole_IsReplacement((unsigned short)g_objectTable[slot].objectType)) {
			++count;
		}
		if (FlightWorldState_HasArticulation(craft)) {
			++articulationCount;
		}
	}
	if (count == 0 && articulationCount == 0) {
		return;
	}
	FlightWorldState_Write(writer, g_flightWorldExtensionMagic, sizeof g_flightWorldExtensionMagic);
	FlightWorldState_Write(writer, &version, sizeof version);
	FlightWorldState_Write(writer, &count, sizeof count);
	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		const CraftData* craft = FlightWorldState_SerializedCraft(slot);

		if (craft == NULL || !XwaModelRole_IsReplacement((unsigned short)g_objectTable[slot].objectType)) {
			continue;
		}
		FlightWorldState_WriteExtensionRecord(writer, (uint16_t)slot, craft);
	}
	FlightWorldState_Write(writer, &articulationCount, sizeof articulationCount);
	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		const CraftData* craft = FlightWorldState_SerializedCraft(slot);
		const uint16_t objectSlot = (uint16_t)slot;

		if (craft == NULL || !FlightWorldState_HasArticulation(craft)) {
			continue;
		}
		FlightWorldState_Write(writer, &objectSlot, sizeof objectSlot);
		FlightWorldState_Write(writer, craft->articulationTicks, sizeof craft->articulationTicks);
		FlightWorldState_Write(writer, &craft->articulationMotion, sizeof craft->articulationMotion);
		FlightWorldState_Write(writer, craft->articulationAngles, sizeof craft->articulationAngles);
	}
}

/* Resets the extension ranges of every saved craft to their spawn values, then
   applies the extension block at `cursor` if the world state contains one. */
static void FlightWorldState_RestoreExtension(const uint8_t* cursor) {
	const uint8_t* end = g_worldStateBuffer + g_worldStateSize;
	uint32_t slot;
	uint16_t count;
	uint16_t record;
	uint8_t version;

	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		CraftData* craft = FlightWorldState_SerializedCraft(slot);

		if (craft == NULL) {
			continue;
		}
		memset(&craft->componentState[49], 0, XWA_CRAFT_MESH_SLOT_COUNT - 49);
		memset(&craft->meshRotation[XWA_STOCK_MESH_SLOT_COUNT], 0,
			   XWA_CRAFT_MESH_SLOT_COUNT - XWA_STOCK_MESH_SLOT_COUNT);
		memset(&craft->componentHp[XWA_STOCK_MESH_SLOT_COUNT], 0xFF,
			   XWA_CRAFT_MESH_SLOT_COUNT - XWA_STOCK_MESH_SLOT_COUNT);
		memset(&craft->engineEmitterHealth[XWA_STOCK_ENGINE_EMITTER_COUNT], 0,
			   XWA_CRAFT_ENGINE_EMITTER_COUNT - XWA_STOCK_ENGINE_EMITTER_COUNT);
		memset(&craft->warheadData[XWA_STOCK_WEAPON_SLOT_COUNT], 0,
			   (XWA_CRAFT_WEAPON_SLOT_COUNT - XWA_STOCK_WEAPON_SLOT_COUNT) * sizeof(WarheadInventoryEntry));
		memset(craft->articulationTicks, 0, sizeof craft->articulationTicks);
		craft->articulationMotion = 0;
		memset(craft->articulationAngles, 0, sizeof craft->articulationAngles);
	}
	if (cursor < g_worldStateBuffer || end - cursor < FLIGHT_WORLD_EXTENSION_HEADER_SIZE ||
		memcmp(cursor, g_flightWorldExtensionMagic, sizeof g_flightWorldExtensionMagic) != 0 ||
		(cursor[4] != 1 && cursor[4] != FLIGHT_WORLD_EXTENSION_VERSION)) {
		return;
	}
	version = cursor[4];
	memcpy(&count, cursor + 5, sizeof count);
	cursor += FLIGHT_WORLD_EXTENSION_HEADER_SIZE;
	for (record = 0; record < count && end - cursor >= FLIGHT_WORLD_EXTENSION_RECORD_SIZE; ++record) {
		uint16_t objectSlot;
		CraftData* craft;
		size_t range;

		memcpy(&objectSlot, cursor, sizeof objectSlot);
		craft = objectSlot < g_regionObjectSlotEnd ? FlightWorldState_SerializedCraft(objectSlot) : NULL;
		cursor += sizeof objectSlot;
		for (range = 0; range < sizeof g_flightWorldExtensionRanges / sizeof g_flightWorldExtensionRanges[0];
			 ++range) {
			if (craft != NULL) {
				memcpy((uint8_t*)craft + g_flightWorldExtensionRanges[range].fieldOffset, cursor,
					   g_flightWorldExtensionRanges[range].size);
			}
			cursor += g_flightWorldExtensionRanges[range].size;
		}
	}
	if (version < 2 || end - cursor < (ptrdiff_t)sizeof count) {
		return;
	}
	memcpy(&count, cursor, sizeof count);
	cursor += sizeof count;
	for (record = 0; record < count && end - cursor >= FLIGHT_WORLD_EXTENSION_ARTICULATION_RECORD_SIZE;
		 ++record) {
		uint16_t objectSlot;
		CraftData* craft;

		memcpy(&objectSlot, cursor, sizeof objectSlot);
		craft = objectSlot < g_regionObjectSlotEnd ? FlightWorldState_SerializedCraft(objectSlot) : NULL;
		cursor += sizeof objectSlot;
		if (craft != NULL) {
			memcpy(craft->articulationTicks, cursor, sizeof craft->articulationTicks);
			craft->articulationMotion = cursor[sizeof craft->articulationTicks];
			memcpy(craft->articulationAngles, cursor + sizeof craft->articulationTicks + 1,
				   sizeof craft->articulationAngles);
		}
		cursor += FLIGHT_WORLD_EXTENSION_ARTICULATION_RECORD_SIZE - sizeof objectSlot;
	}
}

static void FlightWorldState_RestoreWarheadGuidance(WarheadGuidanceState* dst,
													const FlightSerializedWarheadGuidanceState* src) {
	memcpy(&dst->sourcePlayerIdx, &src->bytes[0], 4);
	memcpy(&dst->targetObjIdx, &src->bytes[4], 4);
	memcpy(&dst->minSpeed, &src->bytes[8], 2);
}

static void FlightWorldState_ApplyMissionStateBlock(const FlightSerializedMissionStateBlock* block) {
	MissionFlightRuntimeState* state = &g_missionFlightRuntimeState;

	g_missionFormatVersion = block->missionFormatVersion;
	g_flightMissionEndPending = block->flightMissionEndPending;
	g_provingGroundsModeActive = block->provingGroundsModeActive;
	g_missionStateByte8053E6 = block->missionStateByte8053E6;
	g_yardChallengeMode = block->yardChallengeMode;
	g_unusedMissionInitStateWord0 = block->unusedMissionInitStateWord[0];
	g_unusedMissionInitStateWord1 = block->unusedMissionInitStateWord[1];
	g_unusedMissionInitStateWord2 = block->unusedMissionInitStateWord[2];
	g_unusedMissionInitStateWord3 = block->unusedMissionInitStateWord[3];
	g_unusedMissionInitStateWord4 = block->unusedMissionInitStateWord[4];
	g_unusedMissionInitStateWord5 = block->unusedMissionInitStateWord[5];
	g_missionElapsedClock = block->missionElapsedClock;
	g_missionCountdownClock = block->missionCountdownClock;
	g_nextObjectSignature = block->nextObjectSignature;
	g_unusedMissionInitStateDword805406 = (int)block->unusedMissionInitStateDword805406;
	g_flightDifficulty = block->flightDifficulty;
	g_flightCollisionsEnabled = block->flightCollisionsEnabled;
	g_flightCraftJumpingEnabled = block->flightCraftJumpingEnabled;
	g_missionRandomVariationEnabled = block->missionRandomVariationEnabled;
	g_flightLocatePlayersEnabled = block->flightLocatePlayersEnabled;
	g_aiOpponentsEnabled = block->aiOpponentsEnabled;
	g_playerFlightGroupWaveMode = block->playerFlightGroupWaveMode;
	g_missionTimeLimitActive = block->missionTimeLimitActive;
	g_teamVictoryTimeLimitMinutes = block->teamVictoryTimeLimitMinutes;
	g_teamVictoryTimeLimitStarted = block->teamVictoryTimeLimitStarted;
	g_craftImpactBounceEnabled = block->craftImpactBounceEnabled;
	g_connectedPlayerCount = block->connectedPlayerCount;
	g_maxConnectedPlayerCountThisMission = block->maxConnectedPlayerCountThisMission;
	memcpy(state->teamScores, block->teamScores, sizeof(block->teamScores));
	memcpy(state->teamKillStats, block->teamKillStats, sizeof(block->teamKillStats));
	memcpy(state->teamFgCounters, block->teamFgCounters, sizeof(block->teamFgCounters));
	memcpy(state->teamFgDesignationCode, block->teamFgDesignationCode, sizeof(block->teamFgDesignationCode));
	state->globalPrimaryGoalStatus = block->globalPrimaryGoalStatus;
	state->globalGoalStatusUnused = block->globalGoalStatusUnused;
	state->globalBonusGoalStatus = block->globalBonusGoalStatus;
	memcpy(state->teamGlobalGoalState, block->teamGlobalGoalState, sizeof(block->teamGlobalGoalState));
	memcpy(state->teamGoalStatus, block->teamGoalStatus, sizeof(block->teamGoalStatus));
	memcpy(state->globalGoalTriggerCounts, block->globalGoalTriggerCounts,
		   sizeof(block->globalGoalTriggerCounts));
	memcpy(state->teamMissionCompletionTimeSeconds, block->teamMissionCompletionTimeSeconds,
		   sizeof(block->teamMissionCompletionTimeSeconds));
	memcpy(state->teamHasCountableCraft, block->teamHasCountableCraft, sizeof(block->teamHasCountableCraft));
	memcpy(state->teamActiveGoalSequence, block->teamActiveGoalSequence,
		   sizeof(block->teamActiveGoalSequence));
	memcpy(state->teamReinforcementCalled, block->teamReinforcementCalled,
		   sizeof(block->teamReinforcementCalled));
	memcpy(g_missionMessageTriggered, block->missionMessageTriggered, sizeof(block->missionMessageTriggered));
	memcpy(g_missionMessageDelayCountdown, block->missionMessageDelayCountdown,
		   sizeof(block->missionMessageDelayCountdown));
	memcpy(g_missionGlobalUnitCraftCount, block->missionGlobalUnitCraftCount,
		   sizeof(block->missionGlobalUnitCraftCount));
	g_activeMissionRegionCount = block->activeMissionRegionCount;
	memcpy(&g_missionRegionHyperPoints, &block->missionRegionHyperPoints, sizeof(g_missionRegionHyperPoints));
}
#endif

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
	bufferSize += FlightWorldState_ExtensionCapacity();
#endif

	g_worldStateHandle = Memory_AllocHandle("WORLDSTATEDATA", bufferSize);
#ifdef XWA_MODERN
	g_worldStateBufferCapacity = bufferSize;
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
				*outMap++ = (uint8_t)(zeroRun | 0x80);
				zeroRun = 0;
			}
		} else {
			if (zeroRun != 0) {
				*outMap++ = (uint8_t)(zeroRun | 0x80);
				zeroRun = 0;
			}
			*outMap++ = presence;
		}
	}

	if (zeroRun != 0) {
		*outMap++ = (uint8_t)(zeroRun | 0x80);
	}

	return (int)(outMap - outStart);
}

#ifndef XWA_MODERN
#pragma function(memcpy)
#define FLIGHT_WORLD_STATE_MOVE memcpy
#else
#define FLIGHT_WORLD_STATE_MOVE memmove
#endif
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
								FLIGHT_WORLD_STATE_MOVE(blockStart, cursor, (size_t)(end - cursor));
								cursor = blockStart;
								end -= sizeof(FlightSerializedCraftData);
							}
						} else if ((presence & FLIGHT_WORLDSTATE_HAS_CRAFT) != 0) {
							uint8_t* blockStart;

							blockStart = cursor;
							cursor += sizeof(FlightSerializedCraftData);
							FLIGHT_WORLD_STATE_MOVE(cursor, blockStart, (size_t)(end - blockStart));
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
								FLIGHT_WORLD_STATE_MOVE(blockStart, cursor, (size_t)(end - cursor));
								cursor = blockStart;
								end -= sizeof(FlightSerializedWarheadGuidanceState);
							}
						} else if ((presence & FLIGHT_WORLDSTATE_HAS_WARHEAD) != 0) {
							uint8_t* blockStart;

							blockStart = cursor;
							cursor += sizeof(FlightSerializedWarheadGuidanceState);
							FLIGHT_WORLD_STATE_MOVE(cursor, blockStart, (size_t)(end - blockStart));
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
								FLIGHT_WORLD_STATE_MOVE(blockStart, cursor, (size_t)(end - cursor));
								cursor = blockStart;
								end -= sizeof(FlightSerializedMobileObjectCharData);
							}
						} else if ((presence & FLIGHT_WORLDSTATE_HAS_CHAR_DATA) != 0) {
							uint8_t* blockStart;

							blockStart = cursor;
							cursor += sizeof(FlightSerializedMobileObjectCharData);
							FLIGHT_WORLD_STATE_MOVE(cursor, blockStart, (size_t)(end - blockStart));
							memset(blockStart, 0, (size_t)(cursor - blockStart));
							end += sizeof(FlightSerializedMobileObjectCharData);
						}
					} else {
						uint8_t* blockStart;

						blockStart = cursor;
						cursor += sizeof(FlightSerializedMobileObject);
						FLIGHT_WORLD_STATE_MOVE(blockStart, cursor, (size_t)(end - cursor));
						end -= sizeof(FlightSerializedMobileObject);
						cursor = blockStart;
					}
				} else if ((presence & FLIGHT_WORLDSTATE_HAS_MOBILE) != 0) {
					uint8_t* blockStart;

					blockStart = cursor;
					cursor += sizeof(FlightSerializedMobileObject);
					FLIGHT_WORLD_STATE_MOVE(cursor, blockStart, (size_t)(end - blockStart));
					memset(blockStart, 0, (size_t)(cursor - blockStart));
					end += sizeof(FlightSerializedMobileObject);
				}
			} else {
				uint8_t* blockStart;

				blockStart = cursor;
				cursor += sizeof(FlightSerializedObjectRecord);
				FLIGHT_WORLD_STATE_MOVE(blockStart, cursor, (size_t)(end - cursor));
				end -= sizeof(FlightSerializedObjectRecord);
				cursor = blockStart;
			}
		} else if ((presence & FLIGHT_WORLDSTATE_HAS_OBJECT) != 0) {
			uint8_t* blockStart;

			blockStart = cursor;
			cursor += sizeof(FlightSerializedObjectRecord);
			FLIGHT_WORLD_STATE_MOVE(cursor, blockStart, (size_t)(end - blockStart));
			memset(blockStart, 0, (size_t)(cursor - blockStart));
			end += sizeof(FlightSerializedObjectRecord);
		}
	}

	worldStateSize = (int)(end - g_worldStateDupBuffer);
	return (int)(intptr_t)g_worldStateDupBuffer;
}
#undef FLIGHT_WORLD_STATE_MOVE
#ifndef XWA_MODERN
#pragma intrinsic(memcpy)
#endif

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
					(MobileObject*)((uint8_t*)g_objectTable[slot].mobj - (uint32_t)g_mobileObjectPoolBase);
				g_objectTable[slot].mobj = (MobileObject*)((uint8_t*)g_objectTable[slot].mobj + 1u);
			}

			memcpy(cursor, &g_objectTable[slot], sizeof(FlightSerializedObjectRecord));
			cursor += sizeof(FlightSerializedObjectRecord);

			if (g_objectTable[slot].mobj != NULL) {
				g_objectTable[slot].mobj = (MobileObject*)((uint8_t*)g_objectTable[slot].mobj - 1u);
				g_objectTable[slot].mobj =
					(MobileObject*)((uint8_t*)g_objectTable[slot].mobj + (uint32_t)g_mobileObjectPoolBase);
			}

			if (g_objectTable[slot].mobj != NULL) {
				if (g_objectTable[slot].mobj->pCraft != NULL) {
					g_objectTable[slot].mobj->pCraft =
						(CraftData*)((uint8_t*)g_objectTable[slot].mobj->pCraft -
									 (uint32_t)g_craftDataPoolBase);
					g_objectTable[slot].mobj->pCraft =
						(CraftData*)((uint8_t*)g_objectTable[slot].mobj->pCraft + 1u);
				}
				if (g_objectTable[slot].mobj->pWarheadGuidance != NULL) {
					g_objectTable[slot].mobj->pWarheadGuidance =
						(WarheadGuidanceState*)((uint8_t*)g_objectTable[slot].mobj->pWarheadGuidance -
												(uint32_t)g_warheadGuidancePoolBase);
					g_objectTable[slot].mobj->pWarheadGuidance =
						(WarheadGuidanceState*)((uint8_t*)g_objectTable[slot].mobj->pWarheadGuidance + 1u);
				}
				if (g_objectTable[slot].mobj->pCharData != NULL) {
					g_objectTable[slot].mobj->pCharData =
						(MobileObjectCharData*)((uint8_t*)g_objectTable[slot].mobj->pCharData -
												(uint32_t)g_mobileObjectCharDataPool);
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
									 (uint32_t)g_craftDataPoolBase);
				}
				if (g_objectTable[slot].mobj->pWarheadGuidance != NULL) {
					g_objectTable[slot].mobj->pWarheadGuidance =
						(WarheadGuidanceState*)((uint8_t*)g_objectTable[slot].mobj->pWarheadGuidance - 1u);
					g_objectTable[slot].mobj->pWarheadGuidance =
						(WarheadGuidanceState*)((uint8_t*)g_objectTable[slot].mobj->pWarheadGuidance +
												(uint32_t)g_warheadGuidancePoolBase);
				}
				if (g_objectTable[slot].mobj->pCharData != NULL) {
					g_objectTable[slot].mobj->pCharData =
						(MobileObjectCharData*)((uint8_t*)g_objectTable[slot].mobj->pCharData - 1u);
					g_objectTable[slot].mobj->pCharData =
						(MobileObjectCharData*)((uint8_t*)g_objectTable[slot].mobj->pCharData +
												(uint32_t)g_mobileObjectCharDataPool);
				}

				if ((recordFlags & 4u) == 0 && g_objectTable[slot].mobj->pCraft != NULL) {
					if (g_objectTable[slot].mobj->pCraft->effectiveAiObjectLink != NULL) {
						g_objectTable[slot].mobj->pCraft->effectiveAiObjectLink =
							(ObjectRecord*)((uint8_t*)g_objectTable[slot]
												.mobj->pCraft->effectiveAiObjectLink -
											(uint32_t)g_objectTable);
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
											(uint32_t)g_objectTable);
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
		*serializedSize = 3023 * g_flightPlayerCount - (int)g_worldStateBuffer;
		*serializedSize += (int)tailCursor;
		return *serializedSize;
	}
#else
	size_t size;

	size = Flight_SerializeWorldState(g_worldStateBuffer, g_worldStateBufferCapacity, NULL);
	if (size > g_worldStateBufferCapacity) {
		Aeron_LogError("xwa.flight", "world state: %zu bytes don't fit in the %zu-byte buffer", size,
					   g_worldStateBufferCapacity);
		size = g_worldStateBufferCapacity;
	}
	g_worldStateSize = (int)size;
	worldStateSize = g_worldStateSize;
	return g_worldStateSize;
#endif
}

#ifdef XWA_MODERN
/* The modern body of Flight_SaveWorldState. */
size_t Flight_SerializeWorldState(uint8_t* buffer, size_t capacity, FlightWorldStateSections* sections) {
	FlightWorldStateWriter writer;
	uint32_t slot;
	uint16_t randSeed;

	writer.buffer = buffer;
	writer.capacity = capacity;
	writer.size = 0;
	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		const ObjectRecord* obj;
		uint16_t objectType;

		obj = &g_objectTable[slot];
		objectType = (uint16_t)obj->objectType;
		FlightWorldState_Write(&writer, &objectType, sizeof(objectType));

		if (objectType != OBJ_None) {
			FlightSerializedObjectRecord serializedObj;
			uint8_t recordFlags;
			const MobileObject* mobj;

			FlightWorldState_SerializeObjectRecord(&serializedObj, obj);
			FlightWorldState_Write(&writer, &serializedObj, sizeof(serializedObj));

			recordFlags = g_objectTypes[objectType].recordFlags;
			mobj = obj->mobj;
			if (mobj != NULL) {
				FlightSerializedMobileObject serializedMobj;

				FlightWorldState_SerializeMobileObject(&serializedMobj, mobj);
				FlightWorldState_Write(&writer, &serializedMobj, sizeof(serializedMobj));

				if ((recordFlags & 4u) == 0 && mobj->pCraft != NULL) {
					FlightSerializedCraftData serializedCraft;

					FlightWorldState_SerializeCraftData(&serializedCraft, mobj->pCraft);
					FlightWorldState_Write(&writer, &serializedCraft, sizeof(serializedCraft));
				}

				if (mobj->pWarheadGuidance != NULL) {
					FlightSerializedWarheadGuidanceState serializedGuidance;

					FlightWorldState_SerializeWarheadGuidance(&serializedGuidance, mobj->pWarheadGuidance);
					FlightWorldState_Write(&writer, &serializedGuidance, sizeof(serializedGuidance));
				}

				if (mobj->pCharData != NULL) {
					FlightWorldState_Write(&writer, mobj->pCharData,
										   sizeof(FlightSerializedMobileObjectCharData));
				}
			}
		}
	}

	if (sections != NULL) {
		sections->objectsEnd = writer.size;
	}

	FlightWorldState_Write(&writer, g_missionFgStats,
						   sizeof(g_missionFgStats[0]) * (uint32_t)(int16_t)g_missionHeader.numFlightGroups);

	FlightWorldState_BuildMissionStateBlock(&g_flightSerializedMissionStateBlock);
	FlightWorldState_Write(&writer, &g_flightSerializedMissionStateBlock,
						   sizeof(FlightSerializedMissionStateBlock));

	if (g_provingGroundsModeActive != 0) {
		memset(g_flightSerializedYardContextBlock, 0, sizeof(g_flightSerializedYardContextBlock));
		memcpy(g_flightSerializedYardContextBlock, &g_yardContext, sizeof(g_yardContext));
		FlightWorldState_Write(&writer, g_flightSerializedYardContextBlock,
							   sizeof(g_flightSerializedYardContextBlock));
	}

	FlightWorldState_Write(&writer, g_flightGlobalCountdownTimers, sizeof(g_flightGlobalCountdownTimers));

	FlightWorldState_Write(&writer, &g_flightPlayerCount, sizeof(g_flightPlayerCount));
	FlightWorldState_Write(&writer, &g_craftObjectSlotsTotal, sizeof(g_craftObjectSlotsTotal));
	FlightWorldState_Write(&writer, &g_mobileObjectCharDataCount, sizeof(g_mobileObjectCharDataCount));
	FlightWorldState_Write(&writer, &g_projectileObjectSlotsTotal, sizeof(g_projectileObjectSlotsTotal));
	FlightWorldState_Write(&writer, &g_debrisObjectSlotsTotal, sizeof(g_debrisObjectSlotsTotal));
	FlightWorldState_Write(&writer, &g_explosionObjectSlotsTotal, sizeof(g_explosionObjectSlotsTotal));
	FlightWorldState_Write(&writer, &g_localDebrisObjectSlotsTotal, sizeof(g_localDebrisObjectSlotsTotal));
	FlightWorldState_Write(&writer, &g_regionMainObjectSlotsTotal, sizeof(g_regionMainObjectSlotsTotal));
	FlightWorldState_Write(&writer, &g_regionStaticObjectSlotsTotal, sizeof(g_regionStaticObjectSlotsTotal));

	FlightWorldState_Write(&writer, g_planTable, sizeof(g_planTable));
	FlightWorldState_Write(&writer, &g_planCount, sizeof(g_planCount));
	FlightWorldState_Write(&writer, &g_unusedWorldStateSerializedDword,
						   sizeof(g_unusedWorldStateSerializedDword));
	FlightWorldState_Write(&writer, g_builtinPlanIdByNameIndex, PAI_BUILTIN_PLAN_ID_CACHE_COUNT);

	randSeed = GameRand_GetPrimarySeed();
	FlightWorldState_Write(&writer, &randSeed, sizeof(randSeed));
	if (sections != NULL) {
		sections->missionEnd = writer.size;
	}
	FlightWorldState_Write(&writer, g_players, sizeof(g_players[0]) * (uint32_t)g_flightPlayerCount);
	if (sections != NULL) {
		sections->playersEnd = writer.size;
	}
	FlightWorldState_WriteExtension(&writer);

	return writer.size;
}
#endif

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
					(MobileObject*)((uint8_t*)g_objectTable[slot].mobj + (uint32_t)g_mobileObjectPoolBase);
			}
			if (g_objectTable[slot].mobj != NULL) {
				memcpy(g_objectTable[slot].mobj, cursor, sizeof(FlightSerializedMobileObject));
				cursor += sizeof(FlightSerializedMobileObject);

				if (g_objectTable[slot].mobj->pCraft != NULL) {
					g_objectTable[slot].mobj->pCraft =
						(CraftData*)((uint8_t*)g_objectTable[slot].mobj->pCraft - 1u);
					g_objectTable[slot].mobj->pCraft =
						(CraftData*)((uint8_t*)g_objectTable[slot].mobj->pCraft +
									 (uint32_t)g_craftDataPoolBase);
				}
				if (g_objectTable[slot].mobj->pWarheadGuidance != NULL) {
					g_objectTable[slot].mobj->pWarheadGuidance =
						(WarheadGuidanceState*)((uint8_t*)g_objectTable[slot].mobj->pWarheadGuidance - 1u);
					g_objectTable[slot].mobj->pWarheadGuidance =
						(WarheadGuidanceState*)((uint8_t*)g_objectTable[slot].mobj->pWarheadGuidance +
												(uint32_t)g_warheadGuidancePoolBase);
				}
				if (g_objectTable[slot].mobj->pCharData != NULL) {
					g_objectTable[slot].mobj->pCharData =
						(MobileObjectCharData*)((uint8_t*)g_objectTable[slot].mobj->pCharData - 1u);
					g_objectTable[slot].mobj->pCharData =
						(MobileObjectCharData*)((uint8_t*)g_objectTable[slot].mobj->pCharData +
												(uint32_t)g_mobileObjectCharDataPool);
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
											(uint32_t)g_objectTable);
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
	uint8_t* cursor;
	uint32_t slot;
	uint32_t fgStatsSize;
	uint16_t randSeed;

	cursor = g_worldStateBuffer;
	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		ObjectRecord* obj;
		uint16_t objectType;

		obj = &g_objectTable[slot];
		memcpy(&objectType, cursor, sizeof(objectType));
		cursor += sizeof(objectType);
		obj->objectType = (ObjectTypeId)objectType;

		if (objectType != OBJ_None) {
			const FlightSerializedObjectRecord* serializedObj;
			uint8_t recordFlags;

			serializedObj = (const FlightSerializedObjectRecord*)cursor;
			cursor += sizeof(*serializedObj);
			recordFlags = g_objectTypes[objectType].recordFlags;
			FlightWorldState_RestoreObjectRecord(obj, serializedObj);

			if (obj->mobj != NULL) {
				const FlightSerializedMobileObject* serializedMobj;

				serializedMobj = (const FlightSerializedMobileObject*)cursor;
				cursor += sizeof(*serializedMobj);
				FlightWorldState_RestoreMobileObject(obj->mobj, serializedMobj);

				if ((recordFlags & 4u) == 0 && obj->mobj->pCraft != NULL) {
					const FlightSerializedCraftData* serializedCraft;

					serializedCraft = (const FlightSerializedCraftData*)cursor;
					cursor += sizeof(*serializedCraft);
					FlightWorldState_RestoreCraftData(obj->mobj->pCraft, serializedCraft);
				}

				if (obj->mobj->pWarheadGuidance != NULL) {
					const FlightSerializedWarheadGuidanceState* serializedGuidance;

					serializedGuidance = (const FlightSerializedWarheadGuidanceState*)cursor;
					cursor += sizeof(*serializedGuidance);
					FlightWorldState_RestoreWarheadGuidance(obj->mobj->pWarheadGuidance, serializedGuidance);
				}

				if (obj->mobj->pCharData != NULL) {
					memcpy(obj->mobj->pCharData, cursor, sizeof(FlightSerializedMobileObjectCharData));
					cursor += sizeof(FlightSerializedMobileObjectCharData);
				}
			}
		} else if (obj->objectSignature != 0) {
			Object_ClearSlotState((uint16_t)slot);
			obj->objectSignature = 0;
		}
	}

	fgStatsSize = 370u * (uint32_t)(int16_t)g_missionHeader.numFlightGroups;
	memcpy(g_missionFgStats, cursor, fgStatsSize);
	cursor += fgStatsSize;

	memcpy(&g_flightSerializedMissionStateBlock, cursor, sizeof(FlightSerializedMissionStateBlock));
	cursor += sizeof(FlightSerializedMissionStateBlock);
	FlightWorldState_ApplyMissionStateBlock(&g_flightSerializedMissionStateBlock);

	if (g_provingGroundsModeActive != 0) {
		memcpy(g_flightSerializedYardContextBlock, cursor, sizeof(g_flightSerializedYardContextBlock));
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

	memcpy(&randSeed, cursor, sizeof(randSeed));
	cursor += sizeof(randSeed);
	Math_SeedRandom(randSeed);
	memcpy(g_players, cursor, 3023u * (uint32_t)g_flightPlayerCount);
	cursor += 3023u * (uint32_t)g_flightPlayerCount;
	FlightWorldState_RestoreExtension(cursor);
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
			if (g_hyperspaceFxPhaseLatch != 2) {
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
			if (g_hyperspaceFxPhaseLatch != 3) {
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
					aiRegion = g_paiContext.curOrderCoord.fields.regionIdx;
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
					order = g_missionFlightGroups[g_paiContext.curOrderCoord.fields.flightGroupIdx]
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
					g_OutputDebugStringA(debugMessage);
				}
#endif
			} else {
				Flight_DecelerateHyperspaceSpeed(g_players[playerIdx].objectIndex, 1500);
				if (playerIdx == (unsigned int)g_localPlayer) {
					float blend = g_players[playerIdx].hyperspaceRuntime.phaseElapsedTicks * 0.0042372881f;
					FlightLight_BlendDirectionalLightTargets(blend);
				}
			}
			break;

		case PLAYER_HYPERSPACE_REGION_TRANSFER:
			if (g_hyperspaceFxPhaseLatch != 4) {
				g_hyperspaceFxPhaseLatch = 4;
				if (playerIdx == (unsigned int)g_localPlayer && g_players[g_localPlayer].iff == 1)
					Sound_StopOldestInstance(g_sfxIds[115]);
			}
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
		const uint16_t accelRate =
			(uint16_t)XwaStatsProfiles_Value((unsigned int)objectIdx, XWA_STATS_ACCELERATION,
											 g_modelDefs[(uint16_t)g_curCraftModelIndex.packed].accelRate);

		step = (uint16_t)MATH2_fraction(accelRate, 0x4000u);
		if (step == 0) {
			step = 1;
		}
		step += (uint16_t)MATH2_fraction((uint16_t)(accelRate - step), (uint16_t)fracQ16);
#else
		step =
			(uint16_t)MATH2_fraction(g_modelDefs[(uint16_t)g_curCraftModelIndex.packed].accelRate, 0x4000u);
		if (step == 0) {
			step = 1;
		}
		step += (uint16_t)MATH2_fraction(
			(uint16_t)(g_modelDefs[(uint16_t)g_curCraftModelIndex.packed].accelRate - step),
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
		const uint16_t decelRate =
			(uint16_t)XwaStatsProfiles_Value((unsigned int)objectIdx, XWA_STATS_DECELERATION,
											 g_modelDefs[(uint16_t)g_curCraftModelIndex.packed].decelRate);

		step = (uint16_t)MATH2_fraction(decelRate, 0x4000u);
		if (step == 0) {
			step = 1;
		}
		step += (uint16_t)MATH2_fraction((uint16_t)(decelRate - step), (uint16_t)(0xffffu - fracQ16));
#else
		step =
			(uint16_t)MATH2_fraction(g_modelDefs[(uint16_t)g_curCraftModelIndex.packed].decelRate, 0x4000u);
		if (step == 0) {
			step = 1;
		}
		step += (uint16_t)MATH2_fraction(
			(uint16_t)(g_modelDefs[(uint16_t)g_curCraftModelIndex.packed].decelRate - step),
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

#ifdef XWA_MODERN
/* Spreading AI turns in high-rate mode.
 *
 * In high-rate mode the AI runs every 8 ticks, with 8 ticks of elapsed time,
 * but craft move on every step. Some maneuvers, such as
 * paiman_followtargetmaneuver, turn the craft inside the AI step. So the
 * craft turned once every 8 ticks and kept moving in between. From a turret
 * on that craft, the world jumped one way at each AI step and slid back the
 * other way on the steps in between.
 *
 * To fix this, Flight_ModernUpdateAllCraftAI undoes each turn the AI makes.
 * Flight_ModernApplyAiTurn then applies it a little on each step after the
 * AI step, together with any part of the last turn not applied yet. The turn
 * is added to the current angles, so it combines with other code that turns
 * the craft between AI steps, such as the roll after a hit.
 *
 * The AI steps are not always 8 ticks apart in the craft's own time. A sim
 * step can last several ticks (a whole frame in unlocked mode), and the AI
 * runs at most once per step. The player's craft also moves one input frame
 * at a time, and its frame can end after the AI step. With steps of up to
 * L ticks, the gap between two AI steps is between 8 - (L - 1) and
 * 8 + (L - 1) ticks. So each turn is spread over 8 + (L - 1) ticks, where L
 * is the craft's longest recent step. The next turn then always arrives
 * before the craft stops turning, and the turn rate follows the real time
 * between AI steps. With 1-tick steps, a turn is spread over exactly 8
 * ticks.
 *
 * The AI itself runs the same way as before. It just sees the craft slightly
 * behind, by the part of the turn not applied yet. */

/* If an angle changes by more than this in one step, it was set, not
 * turned. A normal AI turn is a few hundred at most over 8 ticks. When a
 * pitch passes straight up or down, the AI flips the yaw and roll by 0x8000.
 * An AI change this large is applied at once. If other code makes a change
 * this large between AI steps, the rest of the AI turn is dropped. */
#define FLIGHT_AI_TURN_JUMP 0x2000

/* The AI turn of one object slot. The angles are in yaw, pitch, roll order.
 * This isn't stored in MobileObject: films save each object's mobile object
 * as an offset in the pool, so MobileObject must keep its size. */
typedef struct ModernAiTurn {
	int16_t turn[3];     /* the whole turn */
	int16_t applied[3];  /* the part of the turn already applied */
	int startTime;       /* the craft's game time at the AI step */
	int lastTime;        /* the craft's game time after its last step */
	uint16_t ticks;      /* the ticks to spread the turn over */
	uint16_t elapsed;    /* the ticks of the turn already applied */
	uint8_t active;      /* 0 when there is no turn */
	uint8_t stepMax;     /* the craft's longest step since the last AI step */
	uint8_t lastStepMax; /* its longest step between the two AI steps before */
	uint16_t objectType; /* with `signature`, shows when a new craft takes the slot */
	uint16_t signature;
	Q16Angle expected[3]; /* the angles after the last step */
} ModernAiTurn;

static ModernAiTurn* g_modernAiTurns;
static uint32_t g_modernAiTurnCount;

void Flight_ModernResetAiTurns(void) {
	if (g_modernAiTurns != NULL) {
		memset(g_modernAiTurns, 0, sizeof(*g_modernAiTurns) * g_modernAiTurnCount);
	}
}

/* Makes the turn table as large as the object table. Returns 0 if the table
 * can't be allocated. */
static int Flight_ModernReserveAiTurns(void) {
	ModernAiTurn* turns;

	if (g_modernAiTurnCount >= g_objectTableSlotCount) {
		return g_modernAiTurns != NULL;
	}
	turns = (ModernAiTurn*)realloc(g_modernAiTurns, sizeof(*turns) * g_objectTableSlotCount);
	if (turns == NULL) {
		return 0;
	}
	memset(turns + g_modernAiTurnCount, 0, sizeof(*turns) * (g_objectTableSlotCount - g_modernAiTurnCount));
	g_modernAiTurns = turns;
	g_modernAiTurnCount = g_objectTableSlotCount;
	return 1;
}

static Q16Angle* Flight_ModernAiTurnAngle(ObjectRecord* object, int axis) {
	return axis == 0 ? &object->yaw : axis == 1 ? &object->pitch : &object->roll;
}

/* Returns the turn record of craft `slot`, or NULL if the table is too
 * small. If a new craft has taken the slot, the record is cleared first. */
static ModernAiTurn* Flight_ModernAiTurnRecord(uint16_t slot) {
	ObjectRecord* object;
	ModernAiTurn* turn;

	if (slot >= g_modernAiTurnCount) {
		return NULL;
	}
	object = &g_objectTable[slot];
	turn = &g_modernAiTurns[slot];
	if (turn->objectType != object->objectType || turn->signature != object->objectSignature) {
		memset(turn, 0, sizeof(*turn));
		turn->objectType = object->objectType;
		turn->signature = object->objectSignature;
	}
	return turn;
}

/* Drops the turn if an angle changed by more than FLIGHT_AI_TURN_JUMP since
 * the last step, which means that other code set it. */
static void Flight_ModernCheckAiTurnJump(ObjectRecord* object, ModernAiTurn* turn) {
	int axis;

	for (axis = 0; axis < 3; ++axis) {
		if (abs((int16_t)(*Flight_ModernAiTurnAngle(object, axis) - turn->expected[axis])) >
			FLIGHT_AI_TURN_JUMP) {
			turn->active = 0;
			return;
		}
	}
}

/* Called when craft `slot` has moved to game time `time`. Records the length
 * of the step, and applies the part of the AI turn that is due at that time.
 * The part due depends only on the time, so it works however the craft is
 * stepped. */
static void Flight_ModernApplyAiTurn(uint16_t slot, int time) {
	ObjectRecord* object;
	ModernAiTurn* turn;
	int step;
	int elapsed;
	int axis;

	turn = Flight_ModernAiTurnRecord(slot);
	if (turn == NULL) {
		return;
	}
	object = &g_objectTable[slot];
	step = time - turn->lastTime;
	if (turn->lastTime != 0 && step > turn->stepMax && step <= UINT8_MAX) {
		turn->stepMax = (uint8_t)step;
	}
	turn->lastTime = time;
	if (!turn->active) {
		return;
	}
	Flight_ModernCheckAiTurnJump(object, turn);
	if (!turn->active) {
		return;
	}
	/* Never undo part of the turn, even if a step goes back in time. */
	elapsed = time - turn->startTime;
	if (elapsed < turn->elapsed) {
		elapsed = turn->elapsed;
	} else if (elapsed > turn->ticks) {
		elapsed = turn->ticks;
	}
	turn->elapsed = (uint16_t)elapsed;
	for (axis = 0; axis < 3; ++axis) {
		Q16Angle* angle;
		int16_t due;

		angle = Flight_ModernAiTurnAngle(object, axis);
		due = (int16_t)(turn->turn[axis] * elapsed / turn->ticks);
		*angle = (Q16Angle)(*angle + (int16_t)(due - turn->applied[axis]));
		turn->applied[axis] = due;
		turn->expected[axis] = *angle;
	}
	if (elapsed == turn->ticks) {
		turn->active = 0;
	}
}
#endif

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
		Flight_ModernApplyAiTurn(slot, g_gameTime + (uint16_t)savedElapsedTicks);
#endif
		g_curCraftModelIndex.words[0] = g_curCraft->modelDefIndex;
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

							bank = (int16_t)MATH2_fraction(
								turnStep, g_modelDefs[(uint16_t)g_curCraftModelIndex.packed].autoBankFactor);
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
					g_forceFeedbackLocalSpeedSnapshot.words[0] = targetSpeed;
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

#ifdef XWA_MODERN
/* Runs the AI for `elapsedTicks` ticks, and spreads the turns it makes over
 * the next steps. See "Spreading AI turns in high-rate mode" above. */
static void Flight_ModernUpdateAllCraftAI(uint16_t elapsedTicks) {
	uint16_t savedElapsedTicks;
	uint16_t savedSimStepScale;
	uint32_t slot;
	int spread;
	int axis;

	spread = Flight_ModernReserveAiTurns();
	if (spread) {
		for (slot = g_activeRegionObjectSlotStart; slot < g_activeRegionCraftObjectSlotEnd; ++slot) {
			ObjectRecord* object;
			ModernAiTurn* turn;

			object = &g_objectTable[slot];
			if (object->objectType == OBJ_None || object->mobj == NULL) {
				continue;
			}
			turn = Flight_ModernAiTurnRecord((uint16_t)slot);
			if (turn->active) {
				Flight_ModernCheckAiTurnJump(object, turn);
			}
			/* Keep the part of the last turn not applied yet. It is added to
			   the next turn. */
			for (axis = 0; axis < 3; ++axis) {
				turn->turn[axis] = turn->active ? (int16_t)(turn->turn[axis] - turn->applied[axis]) : 0;
				turn->applied[axis] = 0;
				turn->expected[axis] = *Flight_ModernAiTurnAngle(object, axis);
			}
		}
	}

	XwaAiLead_BeginAiStep(elapsedTicks);

	savedElapsedTicks = g_elapsedTicks;
	savedSimStepScale = g_simStepScale;
	g_elapsedTicks = elapsedTicks;
	g_simStepScale = elapsedTicks != 0 ? (uint16_t)(236u / elapsedTicks) : 236u;
	if (g_simStepScale == 0) {
		g_simStepScale = 1;
	}
	pai_UpdateAllCraftAI();
	g_elapsedTicks = savedElapsedTicks;
	g_simStepScale = savedSimStepScale;

	if (!spread) {
		return;
	}
	for (slot = g_activeRegionObjectSlotStart; slot < g_activeRegionCraftObjectSlotEnd; ++slot) {
		ObjectRecord* object;
		ModernAiTurn* turn;
		int16_t turned[3];
		int stepMax;
		int ticks;
		int any;

		object = &g_objectTable[slot];
		if (object->objectType == OBJ_None || object->mobj == NULL) {
			continue;
		}
		/* The AI step can remove a craft or put a new one in the slot, so
		   look up the record again. */
		turn = Flight_ModernAiTurnRecord((uint16_t)slot);
		stepMax = turn->stepMax > turn->lastStepMax ? turn->stepMax : turn->lastStepMax;
		turn->lastStepMax = turn->stepMax;
		turn->stepMax = 0;
		any = 0;
		for (axis = 0; axis < 3; ++axis) {
			turned[axis] = (int16_t)(*Flight_ModernAiTurnAngle(object, axis) - turn->expected[axis]);
			if (abs(turned[axis]) > FLIGHT_AI_TURN_JUMP) {
				break;
			}
			any |= turned[axis] != 0 || turn->turn[axis] != 0;
		}
		if (axis < 3 || !any) {
			/* No turn, or a jump that is applied at once. The AI's angles
			   stay as they are, and the rest of the last turn is dropped. */
			turn->active = 0;
			continue;
		}
		/* Put the craft back to its angles before the AI step.
		   Flight_UpdateCraftSteeringAndSpeed then turns it a little on each
		   step, starting with this one. */
		for (axis = 0; axis < 3; ++axis) {
			*Flight_ModernAiTurnAngle(object, axis) = turn->expected[axis];
			turn->turn[axis] = (int16_t)(turn->turn[axis] + turned[axis]);
		}
		ticks = elapsedTicks + (stepMax > 1 ? stepMax - 1 : 0);
		if (ticks > 2 * elapsedTicks) {
			ticks = 2 * elapsedTicks;
		}
		/* The player's craft is moved one input frame at a time, and has
		   already reached its simStateTimestamp, which can be later than
		   the AI step. Its turn starts from there. */
		turn->startTime = object->mobj->simStateTimestamp != 0 ? object->mobj->simStateTimestamp : g_gameTime;
		turn->ticks = (uint16_t)ticks;
		turn->elapsed = 0;
		turn->active = 1;
	}
}
#endif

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
				if (!XwaModernFlightTiming_IsHighRate()) {
					pai_UpdateAllCraftAI();
				} else if (modernAi.due) {
					Flight_ModernUpdateAllCraftAI(modernAi.elapsed_ticks);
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
				   local player's warheads bay, then the region's cargo clamps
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

			g_flightSideEffectsEnabled = 1;
			FlightObject_UpdateDebrisAndTransientAnimations();
#ifdef XWA_MODERN
			XwaCraftSounds_UpdateAmbient();
#endif
			if (g_useHardware3D) {
#ifdef XWA_MODERN
				if (XwaModernFlightTiming_AdvanceGlowMarkAnimation((uint16_t)g_elapsedTicks)) {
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

#ifdef XWA_MODERN
/* The original writes the superlaser state of each region to the film as its
   raw 114 bytes. The port's struct has 64-bit pointers and padding, so these
   functions write and read the original layout field by field. The two
   pointers are written as 0. On reading, the struct keeps the pointers that
   the mission load set: the film plays the same mission, and the addresses
   of the recording session mean nothing here. */
enum { FLIGHT_FILM_SUPERLASER_SIZE = 0x72 };

static void Flight_FilmWriteSuperlaserState(const DeathStarSuperlaserRegionState* laser) {
	uint8_t bytes[FLIGHT_FILM_SUPERLASER_SIZE];
	uint32_t remainingDistance;
	int i;

	memset(bytes, 0, sizeof(bytes));
	Aeron_WriteU16Le(&bytes[0x00], (uint16_t)laser->enabled);
	Aeron_WriteU16Le(&bytes[0x02], (uint16_t)laser->shotActive);
	Aeron_WriteU16Le(&bytes[0x04], (uint16_t)laser->alternateDelayPhase);
	Aeron_WriteU16Le(&bytes[0x06], (uint16_t)laser->beamLightActive);
	Aeron_WriteU32Le(&bytes[0x08], (uint32_t)laser->warmupTicks);
	Aeron_WriteU32Le(&bytes[0x0C], (uint32_t)laser->holdTicks);
	Aeron_WriteU32Le(&bytes[0x10], (uint32_t)laser->travelTicks);
	Aeron_WriteU32Le(&bytes[0x14], (uint32_t)laser->shotStartGameTime);
	Aeron_WriteU32Le(&bytes[0x18], (uint32_t)laser->targetObjIdx);
	Aeron_WriteU32Le(&bytes[0x1C], (uint32_t)laser->laserObjIdx);
	Aeron_WriteU32Le(&bytes[0x20], (uint32_t)laser->firstShotDelayTicks);
	Aeron_WriteU32Le(&bytes[0x24], (uint32_t)laser->repeatShotDelayTicks);
	Aeron_WriteU16Le(&bytes[0x30], (uint16_t)laser->gap30);
	Aeron_WriteU32Le(&bytes[0x32], (uint32_t)laser->emitterOffsetX);
	Aeron_WriteU32Le(&bytes[0x36], (uint32_t)laser->emitterOffsetY);
	Aeron_WriteU32Le(&bytes[0x3A], (uint32_t)laser->emitterOffsetZ);
	for (i = 0; i < 4; ++i) {
		Aeron_WriteU32Le(&bytes[0x3E + 4 * i], (uint32_t)laser->targetFlightGroupIds[i]);
	}
	Aeron_WriteU32Le(&bytes[0x4E], (uint32_t)laser->targetFlightGroupCount);
	Aeron_WriteU32Le(&bytes[0x52], (uint32_t)laser->nextTargetFlightGroupIndex);
	Aeron_WriteU32Le(&bytes[0x56], (uint32_t)laser->beamStartX);
	Aeron_WriteU32Le(&bytes[0x5A], (uint32_t)laser->beamStartY);
	Aeron_WriteU32Le(&bytes[0x5E], (uint32_t)laser->beamStartZ);
	Aeron_WriteU32Le(&bytes[0x62], (uint32_t)laser->pointLightX);
	Aeron_WriteU32Le(&bytes[0x66], (uint32_t)laser->pointLightY);
	Aeron_WriteU32Le(&bytes[0x6A], (uint32_t)laser->pointLightZ);
	memcpy(&remainingDistance, &laser->remainingDistance, sizeof(remainingDistance));
	Aeron_WriteU32Le(&bytes[0x6E], remainingDistance);
	Film_WriteBytesBuffered(bytes, sizeof(bytes));
}

static void Flight_FilmReadSuperlaserState(DeathStarSuperlaserRegionState* laser) {
	uint8_t bytes[FLIGHT_FILM_SUPERLASER_SIZE];
	uint32_t remainingDistance;
	int i;

	if (!Film_ReadBytes(bytes, sizeof(bytes))) {
		return;
	}
	laser->enabled = (int16_t)Aeron_ReadU16Le(&bytes[0x00]);
	laser->shotActive = (int16_t)Aeron_ReadU16Le(&bytes[0x02]);
	laser->alternateDelayPhase = (int16_t)Aeron_ReadU16Le(&bytes[0x04]);
	laser->beamLightActive = (int16_t)Aeron_ReadU16Le(&bytes[0x06]);
	laser->warmupTicks = Aeron_ReadI32Le(&bytes[0x08]);
	laser->holdTicks = Aeron_ReadI32Le(&bytes[0x0C]);
	laser->travelTicks = Aeron_ReadI32Le(&bytes[0x10]);
	laser->shotStartGameTime = Aeron_ReadI32Le(&bytes[0x14]);
	laser->targetObjIdx = Aeron_ReadI32Le(&bytes[0x18]);
	laser->laserObjIdx = Aeron_ReadI32Le(&bytes[0x1C]);
	laser->firstShotDelayTicks = Aeron_ReadI32Le(&bytes[0x20]);
	laser->repeatShotDelayTicks = Aeron_ReadI32Le(&bytes[0x24]);
	laser->gap30 = (int16_t)Aeron_ReadU16Le(&bytes[0x30]);
	laser->emitterOffsetX = Aeron_ReadI32Le(&bytes[0x32]);
	laser->emitterOffsetY = Aeron_ReadI32Le(&bytes[0x36]);
	laser->emitterOffsetZ = Aeron_ReadI32Le(&bytes[0x3A]);
	for (i = 0; i < 4; ++i) {
		laser->targetFlightGroupIds[i] = Aeron_ReadI32Le(&bytes[0x3E + 4 * i]);
	}
	laser->targetFlightGroupCount = Aeron_ReadI32Le(&bytes[0x4E]);
	laser->nextTargetFlightGroupIndex = Aeron_ReadI32Le(&bytes[0x52]);
	laser->beamStartX = Aeron_ReadI32Le(&bytes[0x56]);
	laser->beamStartY = Aeron_ReadI32Le(&bytes[0x5A]);
	laser->beamStartZ = Aeron_ReadI32Le(&bytes[0x5E]);
	laser->pointLightX = Aeron_ReadI32Le(&bytes[0x62]);
	laser->pointLightY = Aeron_ReadI32Le(&bytes[0x66]);
	laser->pointLightZ = Aeron_ReadI32Le(&bytes[0x6A]);
	remainingDistance = Aeron_ReadU32Le(&bytes[0x6E]);
	memcpy(&laser->remainingDistance, &remainingDistance, sizeof(laser->remainingDistance));
}
#endif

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
				   byte layout; versions 6 and 7 wrote them in another order. */
				headerValue = 8;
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
#ifdef XWA_MODERN
						bytesRead = File_ReadPartial(missionFile, buffer, sizeof(buffer));
#else
						bytesRead = fread(buffer, 1u, sizeof(buffer), missionFile);
#endif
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
						bufferSize += FlightWorldState_ExtensionCapacity();
#endif

						g_worldStateHandle = Memory_AllocHandle("WORLDSTATEDATA", bufferSize);
#ifdef XWA_MODERN
						g_worldStateBufferCapacity = bufferSize;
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
							Flight_FilmWriteSuperlaserState(&g_deathStarSuperlaserRegions[loopIdx]);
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
					Flight_ModernResetHighRateIntegration();
					Hangar_ModernRestartCadence();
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
				bufferSize += FlightWorldState_ExtensionCapacity();
#endif

				g_worldStateHandle = Memory_AllocHandle("WORLDSTATEDATA", bufferSize);
#ifdef XWA_MODERN
				g_worldStateBufferCapacity = bufferSize;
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
			} else if ((uint16_t)g_filmVersion >= 8u && !XwaFilmState_ReadLayout()) {
				g_filmPlaybackMode = 3;
			}
			if (g_filmPlaybackMode != 3) {
				Film_ReadBytes(&loopIdx, sizeof(loopIdx));
				if (loopIdx > g_worldStateBufferCapacity) {
					Aeron_LogError("xwa.film",
								   "film: its world state of %u bytes doesn't fit the buffer of %u bytes",
								   loopIdx, (unsigned)g_worldStateBufferCapacity);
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
					Flight_FilmReadSuperlaserState(&g_deathStarSuperlaserRegions[loopIdx]);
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
			Flight_ModernResetHighRateIntegration();
			Hangar_ModernRestartCadence();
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
							frame->timestamp = g_gameTime + 4;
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
			if (XwaModernFlightTiming_StepTicks() != 1 && g_elapsedTicks < 4u) {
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

#ifdef XWA_MODERN
/* The film name prompt runs over several ticks (FlightFilm_RunNamePrompt),
   so the code that saves a film waits for it to close. */
typedef enum FlightFilmSave {
	FLIGHT_FILM_SAVE_NONE = 0,
	FLIGHT_FILM_SAVE_STOP_KEY,
	FLIGHT_FILM_SAVE_MISSION_END,
} FlightFilmSave;

static FlightFilmSave g_flightFilmSavePending;

int Flight_ContinueFilmSave(void) {
	if (g_flightFilmSavePending == FLIGHT_FILM_SAVE_NONE) {
		return 0;
	}

	FlightFilm_SaveTempRecordingWithPrompt();
	if (FlightDisplay_IsFrontendModalActive()) {
		return 1;
	}

	Music_ResumeIfInitialized();
	Time_GetFrameDelta();
	if (g_flightFilmSavePending == FLIGHT_FILM_SAVE_STOP_KEY) {
		g_actionKey = KEY_NONE;
		sub_4D4640();
	}
	g_flightFilmSavePending = FLIGHT_FILM_SAVE_NONE;
	return 1;
}

int Flight_IsFilmSavePending(void) { return g_flightFilmSavePending != FLIGHT_FILM_SAVE_NONE; }

static void Flight_BeginFilmSave(FlightFilmSave save) {
	g_flightFilmSavePending = save;
	(void)Flight_ContinueFilmSave();
}
#endif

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
				Flight_BeginFilmSave(FLIGHT_FILM_SAVE_MISSION_END);
				if (Flight_IsFilmSavePending()) {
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
#ifdef XWA_MODERN
			Hangar_BeginEnterCraft(0xFFFFu);
#else
			Hangar_EnterCraft(0xFFFFu);
#endif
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

		if (++g_missionElapsedClock.seconds >= 60u) {
			g_missionElapsedClock.seconds = 0;
			if (++g_missionElapsedClock.minutes >= 60u) {
				g_missionElapsedClock.minutes = 0;
				++g_missionElapsedClock.hours;
				if (g_missionElapsedClock.hours >= 24u) {
					g_missionElapsedClock.hours = 0;
				}
			}
		}

		localPlayerIdx = (unsigned int)g_localPlayer;
		missionType = g_missionHeader.body.missionType;

		if (g_missionCountdownClock.minutes || g_missionCountdownClock.seconds) {
			countdownTick = (int8_t)(g_missionCountdownClock.seconds - 1u);
			g_missionCountdownClock.seconds = (uint8_t)countdownTick;
			if (countdownTick == -1) {
				--g_missionCountdownClock.minutes;
				countdownTick = 59;
				g_missionCountdownClock.seconds = 59;
				if ((int8_t)g_missionCountdownClock.minutes == -1) {
					countdownTick = 0;
					g_missionCountdownClock.seconds = 0;
					g_missionCountdownClock.minutes = 0;
				}
			}

			if (g_missionTimeLimitActive && !g_missionCountdownClock.minutes && !countdownTick &&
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
			if (g_missionCountdownClock.minutes == 2 && g_missionCountdownClock.seconds == 0) {
				fsfx_PlaySound(59, 0xffffu, localPlayerIdx);
				msg_emitInFlightMessage(MSG_TWO_MIN_WARNING, g_localPlayer);
				localPlayerIdx = (unsigned int)g_localPlayer;
			}

			if (g_missionCountdownClock.minutes == 1 && g_missionCountdownClock.seconds == 0) {
				fsfx_PlaySound(128, 0xffffu, localPlayerIdx);
				msg_emitInFlightMessage(MSG_ONE_MIN_WARNING, g_localPlayer);
				localPlayerIdx = (unsigned int)g_localPlayer;
			}

			if (g_missionCountdownClock.minutes == 0) {
				if (g_missionCountdownClock.seconds == 15) {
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

				if (g_missionCountdownClock.minutes == 0 && g_missionCountdownClock.seconds == 2) {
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
			if (g_missionCountdownClock.minutes || g_missionCountdownClock.seconds > 10u) {
				g_missionCountdownClock.minutes = 0;
				g_missionCountdownClock.seconds = 10;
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
			if ((uint8_t)g_missionCountdownClock.minutes > g_teamVictoryTimeLimitMinutes ||
				(g_missionCountdownClock.minutes == 0 && g_missionCountdownClock.seconds == 0)) {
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
					g_missionCountdownClock.seconds = 0;
					g_missionCountdownClock.minutes = g_teamVictoryTimeLimitMinutes;
					g_missionTimeLimitActive = g_teamVictoryTimeLimitMinutes;
					g_teamVictoryTimeLimitStarted = 1;
					imposeTimeLimitMessage = 1;
				}
			}

			if (completedChallengeOrSkirmishGoal) {
				g_missionCountdownClock.seconds = 0;
				g_missionCountdownClock.minutes = g_teamVictoryTimeLimitMinutes;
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

#ifdef XWA_MODERN
/* A throttle flick moves a third of the range, silently, or snaps to the
 * game's own presets, optionally showing their message. The input side picks
 * which key to send, so replays and multiplayer stay deterministic. */
static __inline void FlightAction_MoveThrottleThird(unsigned int playerIdx, CraftData* craft, int up) {
	uint16_t oldSpeed = craft->throttleSpeed;

	craft->throttleSpeed = (uint16_t)(craft->throttleSpeed + (up ? 21845 : -21845));
	if (up ? craft->throttleSpeed < oldSpeed : craft->throttleSpeed > oldSpeed) {
		craft->throttleSpeed = up ? 0xffffu : 0;
	}
	fsfx_PlaySound(68, 0xffffu, playerIdx);
}

static __inline void FlightAction_SnapThrottlePreset(unsigned int playerIdx, CraftData* craft, int up,
													 int showMessage) {
	static const uint16_t presets[] = { 0, 21845, 43690, 0xffffu };
	int i;

	if (up) {
		for (i = 0; i < 4 && craft->throttleSpeed >= presets[i]; ++i)
			;
		if (i < 4)
			craft->throttleSpeed = presets[i];
	} else {
		for (i = 3; i >= 0 && craft->throttleSpeed <= presets[i]; --i)
			;
		if (i >= 0)
			craft->throttleSpeed = presets[i];
	}
	fsfx_PlaySound(68, 0xffffu, playerIdx);
	if (!showMessage)
		return;
	switch (craft->throttleSpeed) {
		case 0:
			msg_emitInFlightMessage(MSG_ENGINE_NO, (int)playerIdx);
			break;
		case 21845:
			msg_emitInFlightMessage(MSG_ENGINE_13, (int)playerIdx);
			break;
		case 43690:
			msg_emitInFlightMessage(MSG_ENGINE_23, (int)playerIdx);
			break;
		default:
			msg_emitInFlightMessage(MSG_ENGINE_FULL, (int)playerIdx);
			break;
	}
}
#endif

/* A craft that uses its decoy beam (type 3) can't be targeted. */
#define PLAYER_CRAFT_IS_DECOYED(objIdx)                                                                      \
	((objIdx) != 0xffffu && (objIdx) < g_activeRegionCraftObjectSlotEnd &&                                   \
	 g_objectTable[objIdx].playerOwnerIdx != -1 && g_objectTable[objIdx].mobj->pCraft != NULL &&             \
	 (g_objectTable[objIdx].mobj->pCraft->workingSubsystems & 0x100) != 0 &&                                 \
	 g_objectTable[objIdx].mobj->pCraft->beamActive != 0 &&                                                  \
	 g_objectTable[objIdx].mobj->pCraft->beamTypeId == 3 &&                                                  \
	 g_objectTable[objIdx].mobj->pCraft->beamTimer != 0)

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
					FlightAction_MoveThrottleThird(playerIdx, craft, 1);
				break;
			case KEY_THROTTLE_STEP_DOWN:
				if (!g_players[playerIdx].hasCheckpointFlag)
					FlightAction_MoveThrottleThird(playerIdx, craft, 0);
				break;
			case KEY_THROTTLE_PRESET_UP:
				if (!g_players[playerIdx].hasCheckpointFlag)
					FlightAction_SnapThrottlePreset(playerIdx, craft, 1, 1);
				break;
			case KEY_THROTTLE_PRESET_DOWN:
				if (!g_players[playerIdx].hasCheckpointFlag)
					FlightAction_SnapThrottlePreset(playerIdx, craft, 0, 1);
				break;
			case KEY_THROTTLE_PRESET_SILENT_UP:
				if (!g_players[playerIdx].hasCheckpointFlag)
					FlightAction_SnapThrottlePreset(playerIdx, craft, 1, 0);
				break;
			case KEY_THROTTLE_PRESET_SILENT_DOWN:
				if (!g_players[playerIdx].hasCheckpointFlag)
					FlightAction_SnapThrottlePreset(playerIdx, craft, 0, 0);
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
#ifndef XWA_MODERN
			case KEY_ALT_F12:
				/* The original stops in the debugger here. */
				__asm {
					int 3
				}
				break;
#endif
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
#ifdef XWA_MODERN
								Hangar_BeginEnterCraft((uint16_t)g_players[playerIdx].pendingActionParam);
#else
								Hangar_EnterCraft((uint16_t)g_players[playerIdx].pendingActionParam);
#endif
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
				if (PLAYER_CRAFT_IS_DECOYED(candidate)) {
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
					if (PLAYER_CRAFT_IS_DECOYED(candidate)) {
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
					!PLAYER_CRAFT_IS_DECOYED(candidate) &&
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
						PLAYER_CRAFT_IS_DECOYED(candidate)) {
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
				!PLAYER_CRAFT_IS_DECOYED(target)) {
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
						g_filmFile = (AeronFile*)fopen("film\\tempfilm.tmp", "wb");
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
						Flight_BeginFilmSave(FLIGHT_FILM_SAVE_STOP_KEY);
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

#ifndef XWA_MODERN
int Console_HandleKey(uint16_t key, unsigned int playerIdx);
#endif

#ifdef XWA_MODERN
/* The options dialog stays open over several frames in the modern build. These
   functions open it, and finish its work once the player closes it. */
static GameConfig g_flightOptionsModalOldConfig;
static unsigned int g_flightOptionsModalPlayerIdx;
static int g_flightOptionsModalPending;

static int Flight_ModernOpenOptions(unsigned int playerIdx) {
	int exitToFrontend;

	if (!g_flightOptionsModalPending) {
		if (g_flightPlayerCount != 1) {
			return 0;
		}
		if (g_filmPlaybackMode || g_filmRecording) {
			g_actionKey = KEY_NONE;
			if (g_filmPlaybackMode != 2 && g_filmRecording) {
				msg_emitInFlightMessage(MSG_FILM_NO_OPTIONS, (int)playerIdx);
				fsfx_PlaySound(63, 0xffffu, playerIdx);
			}
			return 0;
		}

		g_inputTimestamp += Time_GetFrameDelta();
		Sound_StopAllInstances();
		g_flightOptionsModalOldConfig = g_gameConfig;
		g_flightOptionsModalPlayerIdx = playerIdx;
		g_flightOptionsModalPending = 1;
		g_actionKey = KEY_NONE;
	}

	exitToFrontend = FlightDisplay_RunRestrictedOptionsModal();
	if (FlightDisplay_IsFrontendModalActive()) {
		g_actionKey = KEY_NONE;
		return 1;
	}

	g_flightOptionsModalPending = 0;
	Flight_ApplyConfigToRuntime(&g_flightOptionsModalOldConfig, &g_gameConfig);
	Time_GetFrameDelta();
	if (!exitToFrontend) {
		msg_emitInFlightMessage(MSG_MISSION_RESUMED, (int)g_flightOptionsModalPlayerIdx);
	}
	g_actionKey = KEY_NONE;
	sub_4D4640();

	if (exitToFrontend) {
		g_flightReturnToFrontendRequested = 1;
		Player_EndFlightParticipation((int)g_flightOptionsModalPlayerIdx);
		if (g_flightOptionsModalPlayerIdx != (unsigned int)g_localPlayer) {
			msg_addMessagePtr(0, NetSession_GetPlayerName((int)g_flightOptionsModalPlayerIdx));
			msg_emitInFlightMessage(MSG_PLAYER_QUIT, g_localPlayer);
		}
		if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_QUICK_START &&
			g_pilotData.numHumanPlayersLastMission == 1) {
			int playerIff = (uint16_t)g_players[g_flightOptionsModalPlayerIdx].playerIff;
			if (g_missionFlightRuntimeState.teamGoalStatus[playerIff][TEAM_GOAL_PRIMARY] != 1) {
				g_missionFlightRuntimeState.teamScores[TEAM_SCORE_BONUS_TENTHS][playerIff] -= 2000;
			}
		}
	} else if (!g_useHardware3D) {
		Hud_RedrawSoftwareHudFrame();
	}

	return 0;
}

int Flight_ContinueOptionsModal(void) {
	if (!g_flightOptionsModalPending) {
		return 0;
	}

	(void)Flight_ModernOpenOptions(g_flightOptionsModalPlayerIdx);
	return 1;
}

static __inline int Flight_ModernScaleLegacyPerAdvanceValue(int value) {
	if (!XwaModernFlightTiming_IsHighRate()) {
		return value;
	}
	return value * (uint16_t)g_elapsedTicks / 8;
}

static __inline int Flight_ModernScaleMapCameraStep(int value, unsigned int playerIdx, int direction) {
	ModernMapCameraStepRemainder* state;
	int numerator;
	int scaled;

	if (!XwaModernFlightTiming_IsHighRate()) {
		g_modernMapCameraStepRemainders[playerIdx].numerator = 0;
		g_modernMapCameraStepRemainders[playerIdx].direction = 0;
		return value;
	}
	state = &g_modernMapCameraStepRemainders[playerIdx];
	if (state->direction != direction) {
		state->numerator = 0;
		state->direction = direction;
	}
	numerator = value * (uint16_t)g_elapsedTicks + state->numerator;
	scaled = numerator / 8;
	state->numerator = numerator % 8;
	return scaled;
}

static __inline void Flight_ModernResetMapCameraStep(unsigned int playerIdx) {
	g_modernMapCameraStepRemainders[playerIdx].numerator = 0;
	g_modernMapCameraStepRemainders[playerIdx].direction = 0;
}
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
		if (g_flightOptionsModalPending || FlightDisplay_IsFrontendModalActive()) {
			if (Flight_ModernOpenOptions(playerIdx)) {
				return;
			}
		} else
#endif
			switch (g_currentActionKey) {
				case KEY_ESCAPE:
#ifdef XWA_MODERN
					if (Flight_ModernOpenOptions(playerIdx)) {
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
#ifdef XWA_MODERN
#define FLIGHT_LOOK_HELD(dik, look) XwaFlightControls_LookHeld(look)
#else
#define FLIGHT_LOOK_HELD(dik, look) g_dinputKeyboardState[dik]
#endif
		if (!g_players[playerIdx].viewState.externalCameraActive &&
			g_players[playerIdx].hyperspacePhase == PLAYER_HYPERSPACE_PHASE_NONE &&
			g_players[playerIdx].cockpitVisible && !g_players[playerIdx].currentSeatIdx &&
			g_players[playerIdx].cockpitLookAvailable && g_flightPlayerCount == 1) {
			if (FLIGHT_LOOK_HELD(0x4b, XWA_INPUT_LOOK_LEFT) || g_currentActionKey == KEY_PAD_4) {
#ifdef XWA_MODERN
				g_players[playerIdx].lookYawOffset -= (int16_t)Flight_ModernScaleLegacyPerAdvanceValue(1200);
#else
				g_players[playerIdx].lookYawOffset -= 1200;
#endif
			}
			if (FLIGHT_LOOK_HELD(0x4d, XWA_INPUT_LOOK_RIGHT) || g_currentActionKey == KEY_PAD_6) {
#ifdef XWA_MODERN
				g_players[playerIdx].lookYawOffset += (int16_t)Flight_ModernScaleLegacyPerAdvanceValue(1200);
#else
				g_players[playerIdx].lookYawOffset += 1200;
#endif
			}
			if (FLIGHT_LOOK_HELD(0x48, XWA_INPUT_LOOK_UP) || g_currentActionKey == KEY_PAD_8) {
#ifdef XWA_MODERN
				g_players[playerIdx].lookPitchOffset +=
					(int16_t)Flight_ModernScaleLegacyPerAdvanceValue(1200);
#else
				g_players[playerIdx].lookPitchOffset += 1200;
#endif
			}
			if (FLIGHT_LOOK_HELD(0x50, XWA_INPUT_LOOK_DOWN) || g_currentActionKey == KEY_PAD_2) {
#ifdef XWA_MODERN
				g_players[playerIdx].lookPitchOffset -=
					(int16_t)Flight_ModernScaleLegacyPerAdvanceValue(1200);
#else
				g_players[playerIdx].lookPitchOffset -= 1200;
#endif
			}
			if (FLIGHT_LOOK_HELD(0x4c, XWA_INPUT_LOOK_CENTER) || g_currentActionKey == KEY_PAD_5) {
				g_players[playerIdx].lookYawOffset = 0;
				g_players[playerIdx].lookPitchOffset = 0;
			}
			if (g_padlockMouseLookEnabled && !g_filmRecording && !g_filmPlaybackMode) {
				DInput_PollMouseState();
				if (!g_padlockMouseLookIgnoreNextDelta && (g_dinputMouseState.lX || g_dinputMouseState.lY)) {
#ifdef XWA_MODERN
					int scale =
						(Xwa_Abs32(g_dinputMouseState.lX) > 85 || Xwa_Abs32(g_dinputMouseState.lY) > 85) ? 40
																										 : 15;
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
				if (Xwa_Abs32((int16_t)g_scaledInputYaw) < 128) {
					g_scaledInputYaw = 0;
				}
				if (Xwa_Abs32((int16_t)g_scaledInputPitch) < 48) {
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
								   Flight_ModernScaleMapCameraStep(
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
					Flight_ModernResetMapCameraStep(playerIdx);
#endif
				}
			} else {
				if (g_players[playerIdx].mapCameraState > 1u) {
#ifdef XWA_MODERN
					Flight_ModernResetMapCameraStep(playerIdx);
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
						Flight_ModernResetMapCameraStep(playerIdx);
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
#ifdef XWA_MODERN
						Flight_ModernResetMapCameraStep(playerIdx);
#endif
						int dist = collide_roughdistance3d(
							g_objectTable[g_players[playerIdx].viewState.aimTargetIdx].world_x -
								g_players[playerIdx].viewState.savedTargetX,
							g_objectTable[g_players[playerIdx].viewState.aimTargetIdx].world_y -
								g_players[playerIdx].viewState.savedTargetY,
							g_objectTable[g_players[playerIdx].viewState.aimTargetIdx].world_z -
								g_players[playerIdx].viewState.savedTargetZ);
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
									   Flight_ModernScaleMapCameraStep(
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
							Flight_ModernResetMapCameraStep(playerIdx);
#endif
						}
					}
				} else {
#ifdef XWA_MODERN
					g_players[playerIdx].viewState.cameraDistanceStep =
						(uint16_t)(g_players[playerIdx].viewState.cameraDistanceStep +
								   Flight_ModernScaleMapCameraStep(32, playerIdx, 1));
#else
					g_players[playerIdx].viewState.cameraDistanceStep =
						(uint16_t)(g_players[playerIdx].viewState.cameraDistanceStep + 32);
#endif
					if (g_players[playerIdx].viewState.cameraDistanceStep > 0x400u) {
						g_players[playerIdx].viewState.cameraDistanceStep = 0x400;
#ifdef XWA_MODERN
						Flight_ModernResetMapCameraStep(playerIdx);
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

		g_forceFeedbackLocalSpeedSnapshot.words[1] = (uint16_t)rollTarget;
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
			uint16_t smoothingStepScale = g_simStepScale;

			if (seatIdx >= 0 && !swappedControls && !g_players[playerIdx].viewState.externalCameraActive &&
				XwaModernFlightTiming_IsHighRate()) {
				/* The turret input is cleared after each aiming step, so keep the original response
				   of eight ticks. */
				smoothingStepScale = 236 / 8;
			}
#define FLIGHT_SMOOTHING_STEP_SCALE smoothingStepScale
#else
#define FLIGHT_SMOOTHING_STEP_SCALE g_simStepScale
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
					if (FLIGHT_SMOOTHING_STEP_SCALE > 4u) {
						step = (int16_t)(step / FLIGHT_SMOOTHING_STEP_SCALE);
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
					if (FLIGHT_SMOOTHING_STEP_SCALE > 4u) {
						step = (int16_t)(step / FLIGHT_SMOOTHING_STEP_SCALE);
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
					if (FLIGHT_SMOOTHING_STEP_SCALE > 4u) {
						step = (int16_t)(step / FLIGHT_SMOOTHING_STEP_SCALE);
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
				double accumA;
				double accumB;
				double integrationScale;
				ModernTurretAngleRemainder* angleRemainder;

				if (XwaModernFlightTiming_IsHighRate()) {
					integrationScale = (double)(uint16_t)g_elapsedTicks / 8.0;
					accumA = craft->turretAim.aimAccumA[seatIdx] +
							 ((double)g_players[playerIdx].smoothedInputPitch * 0.1 -
							  craft->turretAim.aimAccumA[seatIdx] * 0.25) *
								 integrationScale;
					accumB = craft->turretAim.aimAccumB[seatIdx] +
							 ((double)g_players[playerIdx].smoothedInputYaw * 0.1 -
							  craft->turretAim.aimAccumB[seatIdx] * 0.25) *
								 integrationScale;
				} else {
					integrationScale = 1.0;
					accumA = (double)g_players[playerIdx].smoothedInputPitch * 0.1 -
							 craft->turretAim.aimAccumA[seatIdx] * 0.25 + craft->turretAim.aimAccumA[seatIdx];
					accumB = (double)g_players[playerIdx].smoothedInputYaw * 0.1 -
							 craft->turretAim.aimAccumB[seatIdx] * 0.25 + craft->turretAim.aimAccumB[seatIdx];
				}
				angleRemainder = &g_modernTurretAngleRemainders[playerIdx][seatIdx];
				if (!angleRemainder->initialized ||
					angleRemainder->objectIdx != g_players[playerIdx].objectIndex ||
					angleRemainder->objectSignature !=
						g_objectTable[g_players[playerIdx].objectIndex].objectSignature) {
					angleRemainder->objectIdx = (uint16_t)g_players[playerIdx].objectIndex;
					angleRemainder->objectSignature =
						g_objectTable[g_players[playerIdx].objectIndex].objectSignature;
					angleRemainder->initialized = 1;
					angleRemainder->axisA = 0.0;
					angleRemainder->axisB = 0.0;
				}
				craft->turretAim.aimAccumA[seatIdx] = (float)accumA;
				{
					double angleStep = accumA * integrationScale;
					int angleDelta;
					if (XwaModernFlightTiming_IsHighRate()) {
						angleStep += angleRemainder->axisA;
					} else {
						angleRemainder->axisA = 0.0;
					}
					angleDelta = (int)angleStep;
					angleRemainder->axisA = angleStep - angleDelta;
					craft->turretAim.aimAngleA[seatIdx] =
						(Q16Angle)(craft->turretAim.aimAngleA[seatIdx] + angleDelta);
				}
				craft->turretAim.aimAccumB[seatIdx] = (float)accumB;
				{
					double angleStep = accumB * integrationScale;
					int angleDelta;
					if (XwaModernFlightTiming_IsHighRate()) {
						angleStep += angleRemainder->axisB;
					} else {
						angleRemainder->axisB = 0.0;
					}
					angleDelta = (int)angleStep;
					angleRemainder->axisB = angleStep - angleDelta;
					craft->turretAim.aimAngleB[seatIdx] =
						(Q16Angle)(craft->turretAim.aimAngleB[seatIdx] + angleDelta);
				}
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
#else
				limitA = g_modelDefs[(uint16_t)modelIndex].turretAimLimitA[seatIdx];
				limitB = g_modelDefs[(uint16_t)modelIndex].turretAimLimitB[seatIdx];
#endif
				if ((int16_t)craft->turretAim.aimAngleA[seatIdx] > limitA) {
					craft->turretAim.aimAngleA[seatIdx] = (uint16_t)limitA;
#ifdef XWA_MODERN
					angleRemainder->axisA = 0.0;
#endif
				}
				if ((int16_t)craft->turretAim.aimAngleA[seatIdx] < -limitA) {
					craft->turretAim.aimAngleA[seatIdx] = (uint16_t)-limitA;
#ifdef XWA_MODERN
					angleRemainder->axisA = 0.0;
#endif
				}
				if ((int16_t)craft->turretAim.aimAngleB[seatIdx] > limitB) {
					craft->turretAim.aimAngleB[seatIdx] = (uint16_t)limitB;
#ifdef XWA_MODERN
					angleRemainder->axisB = 0.0;
#endif
				}
				if ((int16_t)craft->turretAim.aimAngleB[seatIdx] < -limitB) {
					craft->turretAim.aimAngleB[seatIdx] = (uint16_t)-limitB;
#ifdef XWA_MODERN
					angleRemainder->axisB = 0.0;
#endif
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
