#include "xwa/flight/death_star.h"

#include "xwa/assets/model_bounds.h"
#include "xwa/assets/model_def.h"
#include "xwa/assets/model_mesh.h"
#include "xwa/assets/object_type_info.h"
#include "xwa/audio/fsfx.h"
#include "xwa/audio/sound.h"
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
#include "xwa/flight/object/collision_opt.h"
#include "xwa/flight/object/laser.h"
#include "xwa/flight/player/player.h"
#include "xwa/flight/user.h"
#include "xwa/input/dinput.h"
#include "xwa/input/forcefeedback.h"
#include "xwa/math/trig2.h"
#include "xwa/render/renderer.h"
#include "xwa/util/debug.h"
#include "xwa/util/memory.h"
#include "xwa/util/random.h"
#include "xwa/util/time.h"
#include "xwa_runtime/compat/win32_api.h"
#include "xwa_runtime/models/model_roles.h"
#ifdef XWA_MODERN
#include "xwa_runtime/models/effect_records.h"
#include "xwa_runtime/models/skins.h"
#include "xwa_runtime/models/weapon_stats.h"
#include "xwa_runtime/net/coop_missions.h"
#include "xwa_runtime/runtime/death_star_state.h"
#include "xwa_runtime/timing/host_clock.h"
#include "xwa_runtime/timing/modern_flight_timing.h"
#endif

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// GLOBAL: XWA 0x631CE8
DeathStarObjectPointTable g_deathStarObjectPointTables[53];
// GLOBAL: XWA 0x631B98
DeathStarFollowChainSlot g_deathStarFollowChainSlots[10];
// GLOBAL: XWA 0x631880
DeathStarPathHistory g_deathStarPathHistory;
// GLOBAL: XWA 0x631B60
int g_deathStarFollowRefreshPending;
// GLOBAL: XWA 0x631C60
int g_deathStarFollowLeaderExtentX4;
// GLOBAL: XWA 0x634318
static uint16_t g_deathStarFollowLeaderObjectType;
// GLOBAL: XWA 0x6343A0
int g_deathStarFollowChainLastValidateTime;
// GLOBAL: XWA 0x9E967C
int g_deathStarTunnelFilmStateReserved0;
// GLOBAL: XWA 0x631CA8
int g_deathStarTunnelTimer;
// GLOBAL: XWA 0x634370
int g_deathStarPlayerObjIdx;
// GLOBAL: XWA 0x63439C
uint16_t g_deathStarLastGeneratedRandomSegmentType;
// GLOBAL: XWA 0x631B6C
uint16_t g_deathStarCurrentSegmentIdx = 0;
// GLOBAL: XWA 0x6343B0
int g_deathStarSegmentSetIdx;
// GLOBAL: XWA 0x631B7C
uint16_t g_deathStarEntranceProximityArmed;
// GLOBAL: XWA 0x63437C
int g_deathStarEntranceTransitionState;
// GLOBAL: XWA 0x6343B8
int g_deathStarEntranceTransitionTimer;
// GLOBAL: XWA 0x631CB4
static uint8_t g_deathStarReactorCoreRoomFgIdx;
// GLOBAL: XWA 0x631B80
static uint8_t g_deathStarTankPipeBlueFgIdx;
// GLOBAL: XWA 0x6343AC
static uint8_t g_deathStarDefaultScriptedObjectFgIdx;
// GLOBAL: XWA 0x6343C0
static uint8_t g_deathStarGeneratedObjectFgIdx;
// GLOBAL: XWA 0x631B74
static uint8_t g_deathStarTripodGunFgIdx;
// GLOBAL: XWA 0x6343B4
static uint8_t g_deathStarFocusChamberFgIdx;
// GLOBAL: XWA 0x63436C
static uint8_t g_deathStarTankLightsFgIdx;
// GLOBAL: XWA 0x63430C
static uint8_t g_deathStarBentTubeGrayFgIdx;
// GLOBAL: XWA 0x634364
static uint8_t g_deathStarBentTubeRedFgIdx;
// GLOBAL: XWA 0x634378
static uint8_t g_deathStarTankPipeRedFgIdx;
// GLOBAL: XWA 0x631B5C
static uint8_t g_deathStarFocusLensFgIdx;
// GLOBAL: XWA 0x6343C4
static uint8_t g_deathStarBentTubeBlueFgIdx;
// GLOBAL: XWA 0x631B84
uint8_t g_deathStarSegmentChildInitialHitCount;
// GLOBAL: XWA 0x634338
uint8_t g_deathStarRandomChildObjectLimit;
// GLOBAL: XWA 0x631B68
static uint8_t g_deathStarActiveSegmentPlaceholderFgIdx;
// GLOBAL: XWA 0x631CC0
uint16_t g_deathStarActiveSegmentCount;
// GLOBAL: XWA 0x634320
uint16_t g_deathStarActiveSegmentIdx[10];
// GLOBAL: XWA 0x631C70
int g_deathStarActiveSegmentObjIdx[10];
// GLOBAL: XWA 0x631B78
uint16_t g_deathStarLaserChamberSegmentIdx;
// GLOBAL: XWA 0x634314
int g_deathStarLaserChamberSegmentSetIdx;
// GLOBAL: XWA 0x631CC4
int g_deathStarLaserFireTimer;
// GLOBAL: XWA 0x634398
int g_deathStarLaserCooldownTimer;
// GLOBAL: XWA 0x631CD4
int g_deathStarLaserChamberX;
// GLOBAL: XWA 0x631CD0
int g_deathStarLaserChamberY;
// GLOBAL: XWA 0x631CCC
int g_deathStarLaserChamberZ;
// GLOBAL: XWA 0x634384
int g_deathStarLaserChamberDirX;
// GLOBAL: XWA 0x634380
int g_deathStarLaserChamberDirY;
// GLOBAL: XWA 0x634388
int g_deathStarLaserChamberDirZ;
// GLOBAL: XWA 0x634394
int g_deathStarLaserEffectSlotCount;
// GLOBAL: XWA 0x9E9640
DeathStarLaserEffectSlot g_deathStarLaserEffectSlots[10];
// GLOBAL: XWA 0x6343A4
int g_deathStarLaserPowerSourceObjIdx;
// GLOBAL: XWA 0x634348
int g_deathStarPowerSourceLinkedFocusLensObjIdx;
// GLOBAL: XWA 0x5B1670
uint16_t g_deathStarLaserGlowExtent = 1024;
// GLOBAL: XWA 0x631B70
int g_deathStarFollowLeaderObjIdx;
// GLOBAL: XWA 0x634390
int g_deathStarFollowBaseDesiredSpacing;
// GLOBAL: XWA 0x63187C
int g_deathStarAccelChamberLightTimer;
// GLOBAL: XWA 0x631B64
int g_deathStarAccelChamberContainerSpawnInterval;
// GLOBAL: XWA 0x631C68
int g_deathStarAccelChamberLastContainerSpawnTime;
// GLOBAL: XWA 0x634308
uint8_t g_deathStarAccelChamberContainersCleared;
// GLOBAL: XWA 0x6343BC
Q16Angle g_deathStarAccelChamberPitchOffset;
// GLOBAL: XWA 0x6343A8
int g_deathStarContainerCollisionLightTimer;
// GLOBAL: XWA 0x631C98
int g_deathStarFocusChamberObjIdx;
// GLOBAL: XWA 0x634310
uint16_t g_deathStarFocusChamberSegmentIdx = 0;
// GLOBAL: XWA 0x631C64
int g_deathStarTripodGunObjIdx;
// GLOBAL: XWA 0x634304
int g_deathStarTripodGunsActivated;
// GLOBAL: XWA 0x631CBC
int g_deathStarReactorCoreRoomObjIdx;
// GLOBAL: XWA 0x631B58
static uint8_t g_deathStarReactorCoreFgIdx;
// GLOBAL: XWA 0x631B88
float g_deathStarReactorCoreDriftDirZ;
// GLOBAL: XWA 0x631B8C
float g_deathStarReactorCoreDriftDirX;
// GLOBAL: XWA 0x631B90
float g_deathStarReactorCoreDriftDirY;
// GLOBAL: XWA 0x631C9C
int g_deathStarReactorExplosionOriginZ;
// GLOBAL: XWA 0x631CA0
int g_deathStarReactorExplosionOriginY;
// GLOBAL: XWA 0x631CA4
int g_deathStarReactorExplosionOriginX;
// GLOBAL: XWA 0x631CAC
float g_deathStarReactorShockwaveDistance;
// GLOBAL: XWA 0x631CB0
int g_deathStarReactorShockwaveSpeed;
// GLOBAL: XWA 0x631CB8
uint16_t g_deathStarReactorCoreRoomSegmentIdx = 0;
// GLOBAL: XWA 0x631CC8
int g_deathStarReactorCoreObjIdx;
// GLOBAL: XWA 0x634368
int g_deathStarReactorCylinderObjIdx;
// GLOBAL: XWA 0x631CDC
int g_deathStarReactorDestructionTimer;
// GLOBAL: XWA 0x631CE0
int g_deathStarReactorReservedFilmState;
// GLOBAL: XWA 0x631CE4
int g_deathStarReactorCylinderAnimTimer;
// GLOBAL: XWA 0x634300
int g_deathStarReactorExplosionSpawnCount;
// GLOBAL: XWA 0x634334
uint16_t g_deathStarReactorCoreDriftSpeed;
// GLOBAL: XWA 0x634350
int g_deathStarReactorShockwaveObjIdx[5];
// GLOBAL: XWA 0x634374
int g_deathStarReactorAssaultCraftObjIdx;
// GLOBAL: XWA 0x63438C
static uint8_t g_deathStarReactorAssaultFgIdx;
// GLOBAL: XWA 0x634340
int g_deathStarLoopSfxVolume[2];
// GLOBAL: XWA 0x631878
uint8_t g_deathStarLoopSfxActive[2];

enum {
	DEATH_STAR_SEGMENT_POINT_KIND_SPAWN = 23,
	DEATH_STAR_SEGMENT_POINT_KIND_ATTACH = 24,
	DEATH_STAR_SEGMENT_FLAG_REDIRECT_CHILDREN = 0x200
};

// GLOBAL: XWA 0x5B1668
int g_deathStarLoopSfxSlotByChannel[2] = { 165, 164 };

// GLOBAL: XWA 0x5A93B8
const float g_deathStarRicochetDamageDifficultyScale = 0.40000001f;
// GLOBAL: XWA 0x5A93BC
const float g_deathStarRicochetDamageDifficultyBias = -0.30000001f;

// GLOBAL: XWA 0x5A93E0
const float g_deathStarTripodGunActivationDistanceScale = 0.22220001f;

// GLOBAL: XWA 0x5B2668
const float g_deathStarSegmentDepthProjScale[28] = {
	2048.0f, 512.0f, 138.0f, 2048.0f, 138.0f, 138.0f, 138.0f, 138.0f, 138.0f, 138.0f,
	138.0f,  138.0f, 138.0f, 138.0f,  138.0f, 138.0f, 138.0f, 138.0f, 138.0f, 138.0f,
	138.0f,  138.0f, 138.0f, 138.0f,  138.0f, 138.0f, 138.0f, 138.0f,
};

typedef struct DeathStarScriptedObjectDef {
	uint16_t scriptId;
	uint16_t objectType;
	uint32_t modelOriginPointKind;
	Q16Angle yaw;
	Q16Angle pitch;
	uint16_t modelOriginPointIdx;
	int16_t segmentIdx;
	uint16_t segmentPointIdx;
	uint16_t allocationMode;
	uint16_t segmentSetIdx;
	uint16_t spawnedObjIdx;
	uint16_t segmentPointKind;
	uint8_t reserved1A[6];
} DeathStarScriptedObjectDef;

typedef char death_star_scripted_object_def_size[(sizeof(DeathStarScriptedObjectDef) == 0x20) ? 1 : -1];

void DeathStar_UpdateEntranceSegment(int16_t activeSegmentSlotIdx, int16_t currentSegmentSlotIdx);
void DeathStar_ClearAccelChamberContainersAtSegment(int16_t currentSegmentIdx, int16_t triggerSegmentIdx);
void DeathStar_UpdateAccelChamberSegment(int16_t activeSegmentSlotIdx, int16_t currentSegmentSlotIdx);
void DeathStar_EnableFollowOverrideAtSegment(int16_t currentSegmentIdx, int16_t triggerSegmentIdx);
void DeathStar_UpdateContainerCollisions(int16_t activeSegmentSlotIdx, int16_t currentSegmentSlotIdx);
void DeathStar_ActivateTripodGunsNearFocusChamber(int16_t currentSegmentIdx, int16_t triggerSegmentIdx);
void DeathStar_UpdateReactorCylinderAndFollowMode(int16_t currentSegmentIdx, int16_t triggerSegmentIdx);
void DeathStar_UpdateLaserChamberFiring(int16_t currentSegmentIdx, int16_t triggerSegmentIdx);
void DeathStar_UpdateTunnelExitSegment(int16_t currentSegmentIdx, int16_t triggerSegmentIdx);
void DeathStar_PullObjectTowardAccelChamber(int chamberObjIdx, ObjectRecord* targetObj);
void DeathStar_SteerObjectAnglesToward(Q16Angle targetYaw, Q16Angle targetPitch, ObjectRecord* object,
									   int distance, int rangeScale);
void DeathStar_UpdateContainerCollision(int16_t activeSegmentSlotIdx, int containerObjIdx);
void DeathStar_UpdateLaserEffectSegments(int extendBeam);
void DeathStar_ProjectPlayerOntoLaserChamberAxis(int* outX, int* outY, int* outZ);

// GLOBAL: XWA 0x5B1678
static DeathStarSegmentRule g_deathStarSegmentSet0Rules[] = {
	{ 0, 352, 0x0047u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, DeathStar_UpdateEntranceSegment },
	{ 1, 366, 0x0003u, 0x0800u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ 2, 369, 0x0003u, 0x0000u, 0xf800u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ 3, 373, 0x0103u, 0xf800u, 0x0800u, 0, 0, 0, 7, 0, 0, 0, 0, NULL },
	{ 4, 356, 0x0103u, 0x0500u, 0xf900u, 0, 0, 0, 9, 0, 0, 0, 0, NULL },
	{ 5, 357, 0x0183u, 0x0000u, 0x0000u, 0, 4, 1, 7, 0, 0, 0, 0, NULL },
	{ 6, 370, 0x0183u, 0xe000u, 0x0000u, 0, 4, 2, 7, 0, 0, 0, 0, NULL },
	{ -3, 369, 0x0400u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 1, 3, NULL },
	{ 0, 0, 0x0000u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
};

// GLOBAL: XWA 0x5B1798
static DeathStarSegmentRule g_deathStarSegmentSet1Rules[] = {
	{ 0, 369, 0x0200u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, -6, 0, 0, NULL },
	{ 1, 369, 0x0200u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, -5, 0, 0, NULL },
	{ 2, 369, 0x0600u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, -4, 0, -4, NULL },
	{ 3, 369, 0x0200u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, -3, 0, 0,
	  DeathStar_ClearAccelChamberContainersAtSegment },
	{ 4, 369, 0x0300u, 0x0000u, 0x0000u, 0, 0, 0, 9, 0, -2, 0, 0, NULL },
	{ 5, 369, 0x0300u, 0x0000u, 0x0000u, 0, 0, 0, 7, 0, -1, 0, 0, NULL },
	{ 6, 349, 0x0001u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, DeathStar_UpdateAccelChamberSegment },
	{ 7, 354, 0x0003u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, DeathStar_EnableFollowOverrideAtSegment },
	{ 8, 349, 0x008bu, 0x0000u, 0x0000u, 1, 7, 1, 0, 0, 0, 0, 0, DeathStar_UpdateContainerCollisions },
	{ 9, 369, 0x018au, 0x0000u, 0x0000u, 0, 8, 0, 7, 0, 0, 0, 0, DeathStar_EnableFollowOverrideAtSegment },
	{ 10, 369, 0x0000u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0,
	  DeathStar_ClearAccelChamberContainersAtSegment },
	{ -9, 369, 0x0030u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ -8, 369, 0x0030u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ -7, 355, 0x0131u, 0x0000u, 0x0000u, 0, 0, 0, 9, 0, 0, 0, 0, NULL },
	{ -6, 362, 0x0403u, 0x2000u, 0x0000u, 0, 0, 0, 0, 0, 0, 3, 1, NULL },
	{ -5, 363, 0x0003u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ -4, 359, 0x0483u, 0xd000u, 0x0000u, 0, -7, 2, 0, 0, 0, 2, 1, NULL },
	{ -3, 360, 0x0003u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ -2, 363, 0x0081u, 0x0000u, 0x0000u, 0, -5, 1, 0, 0, 0, 0, 0, NULL },
	{ -1, 360, 0x0081u, 0x0000u, 0x0000u, 0, -3, 1, 0, 0, 0, 0, 0, NULL },
	{ 0, 0, 0x0000u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
};

// GLOBAL: XWA 0x5B1A38
static DeathStarSegmentRule g_deathStarSegmentSet2Rules[] = {
	{ 0, 369, 0x0600u, 0x0000u, 0x0000u, 0, 0, 0, 0, 1, -7, 1, -7, NULL },
	{ 1, 369, 0x0200u, 0x0000u, 0x0000u, 0, 0, 0, 0, 1, -4, 0, 0, NULL },
	{ 2, 369, 0x0200u, 0x0000u, 0x0000u, 0, 0, 0, 0, 1, -3, 0, 0, NULL },
	{ 3, 369, 0x0300u, 0x0000u, 0x0000u, 0, 0, 0, 7, 1, -1, 0, 0, NULL },
	{ -4, 369, 0x0100u, 0x0000u, 0x0000u, 0, 0, 0, 7, 0, 0, 0, 0, NULL },
	{ -3, 369, 0x0010u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ -2, 361, 0x0011u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ -1, 350, 0x0003u, 0x0000u, 0xc800u, 0, 0, 0, 0, 0, 0, 0, 0, DeathStar_UpdateLaserChamberFiring },
	{ 0, 0, 0x0000u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
};

// GLOBAL: XWA 0x5B1B58
static DeathStarSegmentRule g_deathStarSegmentSet3Rules[] = {
	{ 0, 369, 0x0600u, 0x0000u, 0x0000u, 0, 0, 0, 0, 1, -7, 1, -7, NULL },
	{ 1, 369, 0x0200u, 0x0000u, 0x0000u, 0, 0, 0, 0, 1, -6, 0, 0, NULL },
	{ 2, 369, 0x0200u, 0x0000u, 0x0000u, 0, 0, 0, 0, 1, -5, 0, 0, NULL },
	{ 3, 369, 0x0300u, 0x0000u, 0x0000u, 0, 0, 0, 7, 1, -2, 0, 0, NULL },
	{ -15, 369, 0x0010u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ -14, 369, 0x0010u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ -13, 369, 0x0010u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, DeathStar_EnableFollowOverrideAtSegment },
	{ -12, 351, 0x0011u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0,
	  DeathStar_ActivateTripodGunsNearFocusChamber },
	{ -11, 369, 0x0002u, 0x4000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, DeathStar_EnableFollowOverrideAtSegment },
	{ -10, 369, 0x0020u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ -6, 369, 0x0100u, 0x0000u, 0x0000u, 0, 0, 0, 7, 0, 0, 0, 0, NULL },
	{ -5, 369, 0x0110u, 0x0000u, 0x0000u, 0, 0, 0, 7, 0, 0, 0, 0, NULL },
	{ -4, 364, 0x0103u, 0x0000u, 0x0000u, 0, 0, 0, 7, 0, 0, 0, 0, NULL },
	{ -3, 366, 0x0031u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ -2, 356, 0x049bu, 0x0800u, 0x0000u, 2, -3, 1, 0, 0, 0, 4, 3, NULL },
	{ -1, 369, 0x0089u, 0x0000u, 0x0000u, 0, -2, 0, 0, 0, 0, 0, 0, NULL },
	{ 0, 0, 0x0000u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
};

// GLOBAL: XWA 0x5B1D78
static DeathStarSegmentRule g_deathStarSegmentSet4Rules[] = {
	{ 0, 369, 0x0200u, 0x0000u, 0x0000u, 0, 0, 0, 0, 3, -5, 0, 0, NULL },
	{ 1, 369, 0x0200u, 0x0000u, 0x0000u, 0, 0, 0, 0, 3, -4, 0, 0, NULL },
	{ 2, 369, 0x0600u, 0x0000u, 0x0000u, 0, 0, 0, 0, 3, -3, 3, -3, NULL },
	{ 3, 369, 0x0300u, 0x0000u, 0x0000u, 0, 0, 0, 9, 3, -2, 0, 0, NULL },
	{ 4, 359, 0x0581u, 0x0000u, 0x0000u, 0, 3, 1, 7, 0, 0, 5, 3, NULL },
	{ 5, 360, 0x0003u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ 6, 360, 0x0001u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ 7, 369, 0x0300u, 0x0000u, 0x0000u, 0, 0, 0, 9, 3, -1, 0, 0, NULL },
	{ -3, 369, 0x0010u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ -2, 369, 0x0010u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ -1, 353, 0x0011u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0,
	  DeathStar_UpdateReactorCylinderAndFollowMode },
	{ 0, 0, 0x0000u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
};

// GLOBAL: XWA 0x5B1EF8
static DeathStarSegmentRule g_deathStarSegmentSet5Rules[] = {
	{ 0, 369, 0x0200u, 0x0000u, 0x0000u, 0, 0, 0, 0, 4, 7, 0, 0, NULL },
	{ 1, 369, 0x0200u, 0x0000u, 0x0000u, 0, 0, 0, 0, 4, 6, 0, 0, NULL },
	{ 2, 369, 0x0600u, 0x0000u, 0x0000u, 0, 0, 0, 0, 4, 3, 4, 3, NULL },
	{ 3, 369, 0x0200u, 0x0000u, 0x0000u, 0, 0, 0, 0, 4, 4, 0, 0, NULL },
	{ 4, 369, 0x0200u, 0x0000u, 0x0000u, 0, 0, 0, 0, 4, 5, 0, 0, NULL },
	{ -6, 369, 0x0100u, 0x0000u, 0x0000u, 0, 0, 0, 9, 0, 0, 0, 0, NULL },
	{ -5, 369, 0x0100u, 0x0000u, 0x0000u, 0, 0, 0, 9, 0, 0, 0, 0, NULL },
	{ -4, 361, 0x0503u, 0x0000u, 0x0000u, 0, 0, 0, 7, 0, 0, 6, 2, NULL },
	{ -3, 362, 0x0001u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ -2, 363, 0x0003u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ -1, 363, 0x0001u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ 0, 0, 0x0000u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
};

// GLOBAL: XWA 0x5B2078
static DeathStarSegmentRule g_deathStarSegmentSet6Rules[] = {
	{ 0, 369, 0x0200u, 0x0000u, 0x0000u, 0, 0, 0, 0, 5, -6, 0, 0, NULL },
	{ 1, 369, 0x0200u, 0x0000u, 0x0000u, 0, 0, 0, 0, 5, -5, 0, 0, NULL },
	{ 2, 369, 0x0200u, 0x0000u, 0x0000u, 0, 0, 0, 0, 5, -4, 0, 0, NULL },
	{ 3, 369, 0x0700u, 0x0000u, 0x0000u, 0, 0, 0, 7, 5, -3, 5, -3, NULL },
	{ 4, 369, 0x0300u, 0x0000u, 0x0000u, 0, 0, 0, 9, 5, -2, 0, 0, NULL },
	{ 5, 369, 0x0300u, 0x0000u, 0x0000u, 0, 0, 0, 9, 5, -1, 0, 0, NULL },
	{ -5, 369, 0x0100u, 0x0000u, 0x0000u, 0, 0, 0, 9, 0, 0, 0, 0, NULL },
	{ -4, 369, 0x0100u, 0x0000u, 0x0000u, 0, 0, 0, 9, 0, 0, 0, 0, NULL },
	{ -3, 364, 0x0503u, 0x0000u, 0x0000u, 0, 0, 0, 7, 0, 0, 7, 2, NULL },
	{ -2, 369, 0x0001u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ -1, 366, 0x0001u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ 0, 0, 0x0000u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
};

// GLOBAL: XWA 0x5B21F8
static DeathStarSegmentRule g_deathStarSegmentSet7Rules[] = {
	{ 0, 369, 0x0200u, 0x0000u, 0x0000u, 0, 0, 0, 0, 6, -5, 0, 0, NULL },
	{ 1, 369, 0x0200u, 0x0000u, 0x0000u, 0, 0, 0, 0, 6, -4, 0, 0, NULL },
	{ 2, 369, 0x0600u, 0x0000u, 0x0000u, 0, 0, 0, 0, 6, -3, 6, -3, NULL },
	{ 3, 369, 0x0300u, 0x0000u, 0x0000u, 0, 0, 0, 7, 6, -2, 0, 0, NULL },
	{ 4, 369, 0x0300u, 0x0000u, 0x0000u, 0, 0, 0, 7, 6, -1, 0, 0, NULL },
	{ -8, 369, 0x0010u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ -7, 369, 0x0010u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
	{ -6, 356, 0x008bu, 0x0000u, 0x0000u, 1, -7, 1, 0, 0, 0, 0, 0, NULL },
	{ -5, 357, 0x0083u, 0xf800u, 0x0000u, 0, -6, 2, 0, 0, 0, 0, 0, NULL },
	{ -4, 373, 0x0081u, 0xfa00u, 0x0600u, 1, -6, 0, 0, 0, 0, 0, 0, NULL },
	{ -3, 369, 0x0081u, 0x0800u, 0xf800u, 1, -4, 0, 0, 0, 0, 0, 0, NULL },
	{ -2, 366, 0x0081u, 0x0000u, 0x0800u, 1, -3, 0, 0, 0, 0, 0, 0, NULL },
	{ -1, 352, 0x0081u, 0xf800u, 0x0000u, 1, -2, 0, 0, 0, 0, 0, 0, DeathStar_UpdateTunnelExitSegment },
	{ 0, 0, 0x0000u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0, 0, NULL },
};

// GLOBAL: XWA 0x5B23B8
static DeathStarScriptedObjectDef g_deathStarScriptedObjectDefs[] = {
	{ 0, OBJ_DSReactorCoreRoom, 24u, 0x0000u, 0x0000u, 0, -1, 1, 1, 4, 0, 24u, { 0 } },
	{ 1, OBJ_DSReactorCore, 24u, 0x4000u, 0x0000u, 0, 0, 1, 1, 8, 0, 24u, { 0 } },
	{ 2, OBJ_DSReactorCylinder, 24u, 0x0000u, 0x0000u, 0, 0, 2, 1, 8, 0, 24u, { 0 } },
	{ 3, OBJ_DSTankwlights, 24u, 0x0000u, 0x0000u, 0, -1, 2, 0, 7, 0, 24u, { 0 } },
	{ 4, OBJ_DSBentTubeGray, 24u, 0x0000u, 0x0000u, 0, 0, 2, 0, 0, 0, 24u, { 0 } },
	{ 5, OBJ_DSBentTubeRed, 24u, 0x0000u, 0x0000u, 0, 4, 3, 0, 0, 0, 24u, { 0 } },
	{ 6, OBJ_DSTankwPipeRed01, 24u, 0x0000u, 0x0000u, 0, 6, 2, 0, 1, 0, 24u, { 0 } },
	{ 7, OBJ_DSTankwPipeBlue01, 24u, 0x0000u, 0x0000u, 0, -7, 3, 0, 1, 0, 24u, { 0 } },
	{ 8, OBJ_DSBentTubeBlue01, 24u, 0x0000u, 0x0000u, 0, 0, 2, 0, 0, 0, 24u, { 0 } },
	{ 9, OBJ_DSBigTubeExit, 24u, 0x0000u, 0x0000u, 0, -12, 0, 0, 3, 0, 24u, { 0 } },
	{ 10, OBJ_DSTripodGun, 24u, 0x0000u, 0x0000u, 0, -12, 2, 1, 3, 0, 24u, { 0 } },
	{ 11, OBJ_DS3rdRoom, 0u, 0x0000u, 0x0000u, 0, -12, 0, 1, 3, 0, 0u, { 0 } },
	{ 12, OBJ_DSBigTubeEntrance, 24u, 0x0000u, 0x0000u, 0, -11, 0, 0, 3, 0, 24u, { 0 } },
	{ 13, OBJ_DSFocusLens, 24u, 0x0000u, 0x0000u, 0, -1, 1, 1, 2, 0, 24u, { 0 } },
	{ 14, OBJ_DSFocusLens, 24u, 0x0000u, 0x0000u, 0, -1, 2, 1, 2, 0, 24u, { 0 } },
	{ 14, OBJ_DSFocusLens, 24u, 0x0000u, 0x0000u, 0, -1, 3, 1, 2, 0, 24u, { 0 } },
	{ 0, OBJ_None, 0u, 0x0000u, 0x0000u, 0, 0, 0, 0, 0, 0, 0u, { 0 } },
};

/* The ninth entry holds the scripted object table. */
// GLOBAL: XWA 0x5B25D8
DeathStarSegmentSet g_deathStarSegmentSets[9] = {
	{ NULL, 20, 0x0000u, 0x0000u, 0, g_deathStarSegmentSet0Rules },
	{ NULL, 25, 0x0000u, 0x0000u, 0, g_deathStarSegmentSet1Rules },
	{ NULL, 15, 0x0000u, 0x0000u, 360, g_deathStarSegmentSet2Rules },
	{ NULL, 30, 0x0000u, 0x0000u, 363, g_deathStarSegmentSet3Rules },
	{ NULL, 15, 0x0000u, 0x0000u, 0, g_deathStarSegmentSet4Rules },
	{ NULL, 17, 0x0000u, 0x0000u, 360, g_deathStarSegmentSet5Rules },
	{ NULL, 17, 0x0000u, 0x0000u, 363, g_deathStarSegmentSet6Rules },
	{ NULL, 17, 0x0000u, 0x0000u, 0, g_deathStarSegmentSet7Rules },
	{ NULL, 0, 0x0000u, 0x0000u, 0, (DeathStarSegmentRule*)g_deathStarScriptedObjectDefs },
};

// FUNCTION: XWA 0x423730
void DeathStar_Init(void) {
	uint8_t flightGroupIdx;
	float ricochetDamageScale;
	int meshIdx;
	int objectType;
	uint32_t objIdx;

#ifdef XWA_MODERN
	Math_SeedRandom((uint16_t)XwaTime_RandomSeedClock());
#else
	Math_SeedRandom((uint16_t)timeGetTime());
#endif

	g_deathStarPlayerObjIdx = g_players[g_localPlayer].objectIndex;
	g_deathStarReactorCoreObjIdx = 0xffff;
	g_deathStarReactorCylinderObjIdx = 0xffff;
	g_deathStarRandomChildObjectLimit = (uint8_t)(2 * ((uint8_t)g_flightDifficulty + 2));
	g_deathStarLastGeneratedRandomSegmentType = OBJ_None;
	g_deathStarSegmentChildInitialHitCount = (uint8_t)(3 * (uint8_t)g_flightDifficulty + 1);
	g_deathStarLoopSfxVolume[0] = 0;
	g_deathStarLoopSfxVolume[1] = 0;
	ricochetDamageScale = (float)g_flightDifficulty;
	g_collideRicochetDamageScale = ricochetDamageScale * g_deathStarRicochetDamageDifficultyScale -
								   g_deathStarRicochetDamageDifficultyBias;
	flightGroupIdx = (uint8_t)g_missionHeader.numFlightGroups;
	--flightGroupIdx;
	g_deathStarReactorCoreRoomFgIdx = flightGroupIdx;
	--flightGroupIdx;
	g_deathStarActiveSegmentPlaceholderFgIdx = flightGroupIdx;
	--flightGroupIdx;
	g_deathStarDefaultScriptedObjectFgIdx = flightGroupIdx;
	--flightGroupIdx;
	g_deathStarGeneratedObjectFgIdx = flightGroupIdx;
	--flightGroupIdx;
	g_deathStarReactorCoreFgIdx = flightGroupIdx;
	--flightGroupIdx;
	g_deathStarTripodGunFgIdx = flightGroupIdx;
	--flightGroupIdx;
	g_deathStarFocusChamberFgIdx = flightGroupIdx;
	--flightGroupIdx;
	g_deathStarTankLightsFgIdx = flightGroupIdx;
	--flightGroupIdx;
	g_deathStarBentTubeGrayFgIdx = flightGroupIdx;
	--flightGroupIdx;
	g_deathStarBentTubeRedFgIdx = flightGroupIdx;
	--flightGroupIdx;
	g_deathStarTankPipeRedFgIdx = flightGroupIdx;
	--flightGroupIdx;
	g_deathStarFocusLensFgIdx = flightGroupIdx;
	--flightGroupIdx;
	g_deathStarTankPipeBlueFgIdx = flightGroupIdx;
	--flightGroupIdx;
	g_deathStarBentTubeBlueFgIdx = flightGroupIdx;
	g_deathStarTunnelTimer = 0;
	g_deathStarReactorAssaultFgIdx = 1;
	memset(g_deathStarLoopSfxActive, 0, sizeof(g_deathStarLoopSfxActive));

	for (objIdx = 0; objIdx < g_objectTableSlotCount; ++objIdx) {
		ObjectRecord* object;

		object = &g_objectTable[objIdx];
		if (object->objectType != OBJ_None) {
			flightGroupIdx = object->flightGroupIdx;
			if (flightGroupIdx == g_deathStarReactorCoreRoomFgIdx ||
				flightGroupIdx == g_deathStarActiveSegmentPlaceholderFgIdx ||
				flightGroupIdx == g_deathStarDefaultScriptedObjectFgIdx ||
				flightGroupIdx == g_deathStarGeneratedObjectFgIdx ||
				flightGroupIdx == g_deathStarReactorCoreFgIdx ||
				flightGroupIdx == g_deathStarTripodGunFgIdx ||
				flightGroupIdx == g_deathStarFocusChamberFgIdx ||
				flightGroupIdx == g_deathStarTankLightsFgIdx ||
				flightGroupIdx == g_deathStarBentTubeGrayFgIdx ||
				flightGroupIdx == g_deathStarBentTubeRedFgIdx ||
				flightGroupIdx == g_deathStarTankPipeRedFgIdx ||
				flightGroupIdx == g_deathStarFocusLensFgIdx ||
				flightGroupIdx == g_deathStarTankPipeBlueFgIdx ||
				flightGroupIdx == g_deathStarBentTubeBlueFgIdx) {
				object->objectType = OBJ_None;
			}
			if (object->flightGroupIdx == g_deathStarReactorAssaultFgIdx) {
				g_deathStarReactorAssaultCraftObjIdx = (int)objIdx;
			}
		}
	}

	meshIdx = 0;
	g_collideSweepAllowUnownedTargets = 1;
	memset(g_deathStarObjectPointTables, 0, sizeof(g_deathStarObjectPointTables));

	{
		int objectTypeCount;

		objectType = OBJ_DSReactorCore;
		objectTypeCount = OBJ_ChuteMouth - OBJ_DSReactorCore;
		do {
			DeathStarObjectPointTable* pointTable;
			uint16_t meshCount;

			pointTable = &g_deathStarObjectPointTables[objectType - OBJ_DSReactorCore];
			meshCount = (uint16_t)ModelMesh_GetCount(objectType);
			pointTable->attachPointCount = 0;
			pointTable->spawnPointCount = 0;
			if (meshCount > 0u) {
				int meshCountRemaining;

				meshCountRemaining = meshCount;
				do {
					uint16_t hardpointCount;

					hardpointCount = (uint16_t)ModelMesh_CountHardpoints(objectType, meshIdx);
					if (hardpointCount != 0 && hardpointCount > 0u) {
						int hardpointCountRemaining;
						int hardpointIdx;

						OptHardpointType outType;
						int outX;
						int outY;
						int outZ;

						hardpointIdx = 0;
						hardpointCountRemaining = hardpointCount;
						do {
							ModelMesh_GetHardpoint(objectType, meshIdx, hardpointIdx, &outType, &outX, &outY,
												   &outZ);
							switch (outType) {
								case OPT_HARDPOINT_AccStart:
									if (pointTable->spawnPointCount < 10u) {
										pointTable->spawnPoints[pointTable->spawnPointCount].side = outX;
										pointTable->spawnPoints[pointTable->spawnPointCount].forward = outY;
										pointTable->spawnPoints[pointTable->spawnPointCount].up = outZ;
										++pointTable->spawnPointCount;
									}
									break;
								case OPT_HARDPOINT_AccEnd:
									if (pointTable->attachPointCount < 5u) {
										pointTable->attachPoints[pointTable->attachPointCount].side = outX;
										pointTable->attachPoints[pointTable->attachPointCount].forward = outY;
										pointTable->attachPoints[pointTable->attachPointCount].up = outZ;
										++pointTable->attachPointCount;
									}
									break;
								default:
									break;
							}
							++hardpointIdx;
						} while (--hardpointCountRemaining != 0);
					}
					++meshIdx;
				} while (--meshCountRemaining != 0);
				meshIdx = 0;
			}
			++objectType;
		} while (--objectTypeCount != 0);
	}

	DeathStar_BuildSegmentSets();
	DeathStar_SpawnScriptedObjects();
	g_deathStarSegmentSetIdx = meshIdx;
	DeathStar_LoadActiveSegments();
	g_objectTable[g_deathStarPlayerObjIdx].mobj->collisionObjIdx = g_deathStarActiveSegmentObjIdx[0];
	g_deathStarCurrentSegmentIdx = (uint16_t)meshIdx;
	{
		uint16_t depthScaleIdx;

		depthScaleIdx = g_deathStarSegmentSets[g_deathStarSegmentSetIdx].segments[0].objectType;
		depthScaleIdx = (uint16_t)(depthScaleIdx - OBJ_DSReactorCoreRoom);
		RenderScene_SetDepthProjectionScale(g_deathStarSegmentDepthProjScale[depthScaleIdx]);
	}
	DeathStar_InitFollowOverrideState();
	DeathStar_PositionPlayerAndFollowersAtStart();
	DeathStar_InitAccelChamberState();
	DeathStar_InitZeroGStormtrooperWaypoints();
	DeathStar_InitReactorAssaultState();
	DeathStar_InitLaserChamber();
}

// FUNCTION: XWA 0x423B30
void DeathStar_Shutdown(void) {
	DeathStarSegmentSet* segmentSet;
	int segmentSetCount;

	segmentSet = g_deathStarSegmentSets;
	segmentSetCount = 8;
	do {
		if (segmentSet->segments != NULL) {
			Memory_FreeTagged("DSSEGMENT", segmentSet->segments);
			segmentSet->segments = NULL;
		}
		++segmentSet;
	} while (--segmentSetCount != 0);

	g_objectTable[g_deathStarReactorCoreRoomObjIdx].typeSpecificWord = 0;
	DeathStar_UpdateLoopingObjectSfxVolume(0, (unsigned int)g_deathStarReactorCoreRoomObjIdx, 0);
	DeathStar_UpdateLoopingObjectSfxVolume(1, (unsigned int)g_deathStarReactorCoreRoomObjIdx, 1);

	g_collideSweepAllowUnownedTargets = 0;
	g_collideRicochetDamageScale = 1.0f;
	RenderScene_ResetDepthProjectionScale();
}

// FUNCTION: XWA 0x423BC0
// Per-tick Death Star tunnel update. Tracks the player's current tunnel segment from
// collisions (focus chamber / reactor-core room override it), switches segment sets and
// the active-segment window when the segment changes (rebuilding child objects and
// resetting proximity), records a periodic player path-history sample, validates the
// follow-chain slots, runs each active segment's per-tick callback, and advances the
// reactor destruction sequence.
void DeathStarTunnel_Update(void) {
	uint16_t newSegmentIdx;
	uint16_t playerSegmentIdx;
	int collisionObjIdx;
	int activeSlotIdx;
	int searchSlot;

	g_deathStarTunnelTimer += (uint16_t)g_elapsedTicks;
	newSegmentIdx = g_deathStarCurrentSegmentIdx;
	playerSegmentIdx = newSegmentIdx;
	collisionObjIdx = g_objectTable[g_deathStarPlayerObjIdx].mobj->collisionObjIdx;
	if (collisionObjIdx == g_deathStarFocusChamberObjIdx) {
		playerSegmentIdx = g_deathStarFocusChamberSegmentIdx;
		newSegmentIdx = playerSegmentIdx;
	}
	if (collisionObjIdx == g_deathStarReactorCoreRoomObjIdx ||
		collisionObjIdx == g_deathStarReactorCoreObjIdx) {
		playerSegmentIdx = g_deathStarReactorCoreRoomSegmentIdx;
		newSegmentIdx = playerSegmentIdx;
	}

	searchSlot = 0;
	activeSlotIdx = 0;
	for (searchSlot = 0; (uint16_t)searchSlot < (uint16_t)g_deathStarActiveSegmentCount; ++searchSlot) {
		if (g_deathStarActiveSegmentObjIdx[(uint16_t)searchSlot] == collisionObjIdx) {
			activeSlotIdx = searchSlot;
			playerSegmentIdx = g_deathStarActiveSegmentIdx[(uint16_t)searchSlot];
			newSegmentIdx = playerSegmentIdx;
			break;
		}
	}
	if ((uint16_t)searchSlot == (uint16_t)g_deathStarActiveSegmentCount) {
		int j;
		for (j = 0; (uint16_t)j < (uint16_t)g_deathStarActiveSegmentCount; ++j) {
			if (newSegmentIdx == g_deathStarActiveSegmentIdx[j]) {
				activeSlotIdx = j;
				break;
			}
		}
	}

	if (newSegmentIdx != g_deathStarCurrentSegmentIdx) {
		unsigned int segmentSet = g_deathStarSegmentSetIdx;
		int16_t centerSegmentIdx = (int16_t)newSegmentIdx;
		uint16_t oldSegmentSet;
		uint16_t oldCount;
		uint16_t newActiveCount;
		DeathStarSegmentDef* segDef;
		unsigned int slot;
		uint16_t oldActiveSegmentIdx[10];

		g_deathStarCurrentSegmentIdx = newSegmentIdx;
		if ((uint16_t)g_deathStarActiveSegmentCount) {
			uint16_t activePos;
			for (activePos = 0; activePos < (uint16_t)g_deathStarActiveSegmentCount; ++activePos) {
				DeathStarSegmentDef* segments = g_deathStarSegmentSets[segmentSet].segments;
				int segIdx = g_deathStarActiveSegmentIdx[activePos];
				uint32_t flags = segments[segIdx].flags;
				DeathStarChildObjectRef* childObjects = segments[segIdx].childObjects;
				int k;
				if (flags & 0x200) {
					uint16_t redirectedSegmentIdx = childObjects->angleByteOffsets;
					childObjects = g_deathStarSegmentSets[childObjects->objectType]
									   .segments[redirectedSegmentIdx]
									   .childObjects;
				}
				for (k = 0; k < 10; ++k) {
					uint16_t objectIdx = childObjects[k].objectIdx;
#ifdef XWA_MODERN
					if (childObjects[k].objectType && objectIdx != 0xFFFF) {
						ObjectRecord* obj = &g_objectTable[objectIdx];
#else
					ObjectRecord* obj = &g_objectTable[objectIdx];
					if (childObjects[k].objectType && objectIdx != 0xFFFF) {
#endif
						if (obj->objectType != childObjects[k].objectType ||
							obj->objectSignature != childObjects[k].objectSignature) {
							childObjects[k].objectType = 0;
							segmentSet = g_deathStarSegmentSetIdx;
						}
					}
				}
			}
			newSegmentIdx = playerSegmentIdx;
		}

		oldSegmentSet = (uint16_t)segmentSet;
		segDef = &g_deathStarSegmentSets[segmentSet].segments[(int16_t)newSegmentIdx];
		if (segDef->flags & 0x400) {
			segmentSet = segDef->nextSegmentSet;
			g_deathStarSegmentSetIdx = segmentSet;
			centerSegmentIdx = segDef->nextSegmentIdx;
		}

		oldCount = (uint16_t)g_deathStarActiveSegmentCount;
		newActiveCount = g_deathStarSegmentSets[segmentSet].segments[centerSegmentIdx].activeSegmentCount;
		if (newActiveCount != (uint16_t)g_deathStarActiveSegmentCount)
			DeathStar_ResizeActiveSegmentSlots(newActiveCount);
		memcpy(oldActiveSegmentIdx, g_deathStarActiveSegmentIdx, sizeof(oldActiveSegmentIdx));
		DeathStar_UpdateActiveSegmentWindow(centerSegmentIdx);
		DeathStar_RebuildSegmentChildObjects(oldActiveSegmentIdx, oldSegmentSet, oldCount);
		if (oldSegmentSet != g_deathStarSegmentSetIdx)
			g_deathStarCurrentSegmentIdx = (uint16_t)centerSegmentIdx;

		for (slot = g_activeRegionObjectSlotStart; (uint16_t)slot < g_activeRegionCraftObjectSlotEnd;
			 ++slot) {
			if (g_objectTable[(uint16_t)slot].objectType)
				collide_ResetObjectProximityForSlot((uint16_t)slot);
		}

		RenderScene_SetDepthProjectionScale(g_deathStarSegmentDepthProjScale[(
			uint16_t)(g_deathStarSegmentSets[g_deathStarSegmentSetIdx].segments[centerSegmentIdx].objectType -
					  OBJ_DSReactorCoreRoom)]);
		if (g_deathStarSegmentSetIdx == 1 && centerSegmentIdx == g_deathStarSegmentSets[1].count - 8 &&
			g_deathStarLaserPowerSourceObjIdx == 0xFFFF)
			DeathStar_SpawnLaserPowerSourceObject();

		{
			int slotPos;
			for (slotPos = 0; (uint16_t)slotPos < (uint16_t)g_deathStarActiveSegmentCount; ++slotPos) {
				if (g_deathStarActiveSegmentIdx[(uint16_t)slotPos] == playerSegmentIdx) {
					activeSlotIdx = slotPos;
					break;
				}
			}
		}
	}

	{
		int prevIdx = g_deathStarPathHistory.sampleWriteIdx - 1;
		ObjectRecord* leader;
		unsigned int dist;
		if (prevIdx < 0)
			prevIdx += 0x1E;
		leader = &g_objectTable[g_deathStarFollowLeaderObjIdx];
		dist = collide_roughdistance3d(leader->world_x - g_deathStarPathHistory.samples[prevIdx].worldX,
									   leader->world_y - g_deathStarPathHistory.samples[prevIdx].worldY,
									   leader->world_z - g_deathStarPathHistory.samples[prevIdx].worldZ);
		if (dist >= 0x1F4) {
			int dt = g_deathStarTunnelTimer - g_deathStarPathHistory.sampleLastTime;
			if ((unsigned int)dt > 0x32) {
				DeathStarPathSample* s =
					&g_deathStarPathHistory.samples[g_deathStarPathHistory.sampleWriteIdx];
				s->worldX = leader->world_x;
				s->worldY = leader->world_y;
				s->worldZ = leader->world_z;
				s->yaw = leader->yaw;
				s->pitch = leader->pitch;
				s->roll = leader->roll;
				s->tacticalIndex = leader->mobj->speed;
				s->elapsedTicksSincePrev = dt;
				g_deathStarPathHistory.sampleLastTime = g_deathStarTunnelTimer;
				++g_deathStarPathHistory.sampleWriteIdx;
				if (g_deathStarPathHistory.sampleWriteIdx == 30)
					g_deathStarPathHistory.sampleWriteIdx = 0;
			}
		}
	}

	if ((unsigned int)(g_deathStarTunnelTimer - g_deathStarFollowChainLastValidateTime) > 0x3E8) {
		int i;
		g_deathStarFollowChainLastValidateTime = g_deathStarTunnelTimer;
		for (i = 0; i < 10; ++i) {
			if (g_deathStarFollowChainSlots[i].objectIdx != 0xFFFF) {
				if (g_objectTable[g_deathStarFollowChainSlots[i].objectIdx].objectType == OBJ_None ||
					g_objectTable[g_deathStarFollowChainSlots[i].objectIdx].objectSignature !=
						g_deathStarFollowChainSlots[i].objectSignature)
					DeathStar_RemoveFollowChainSlot(i);
			}
		}
	}

	{
		int i;
		for (i = 0; (uint16_t)i < (uint16_t)g_deathStarActiveSegmentCount; ++i) {
			int segmentSetIdx = g_deathStarSegmentSetIdx;
			int segmentIdx = g_deathStarActiveSegmentIdx[(uint16_t)i];
			DeathStarSegmentUpdateFn updateFn =
				g_deathStarSegmentSets[segmentSetIdx].segments[segmentIdx].updateFn;
			if (updateFn)
				updateFn((int16_t)i, (int16_t)activeSlotIdx);
		}
	}

	if (g_deathStarReactorDestructionTimer)
		DeathStarTunnel_UpdateReactorDestructionSequence((int16_t)activeSlotIdx);
}
// FUNCTION: XWA 0x4240D0
int DeathStar_HandlePowerNodeHit(unsigned int sourceObjIdx, unsigned int powerNodeObjIdx,
								 unsigned int hitComponentId) {
	int result;

	(void)hitComponentId;

	if (g_objectTable[powerNodeObjIdx].flightGroupIdx == g_deathStarGeneratedObjectFgIdx) {
		result = OBJ_SparkTextureGroup3000;
		if (g_objectTable[sourceObjIdx].genusId == GENUS_PlayerProjectile ||
			g_objectTable[sourceObjIdx].genusId == GENUS_NpcProjectile) {
#ifdef XWA_MODERN
			int warheadClass = laser_GetProjectileWarheadClass(g_objectTable[sourceObjIdx].objectType);

			if (warheadClass < 0) {
				return result;
			}
			if (warheadClass == 0) {
#else
			if (g_projectileWarheadClassByType[(uint16_t)g_objectTable[sourceObjIdx].objectType -
											   OBJ_LaserRebel] == 0) {
#endif
				--g_objectTable[powerNodeObjIdx].typeSpecificWord;
			} else if (g_objectTable[powerNodeObjIdx].typeSpecificWord > 50u) {
				g_objectTable[powerNodeObjIdx].typeSpecificWord =
					(uint16_t)(g_objectTable[powerNodeObjIdx].typeSpecificWord - 50u);
			} else {
				g_objectTable[powerNodeObjIdx].typeSpecificWord = 0;
			}

			if (g_objectTable[powerNodeObjIdx].typeSpecificWord <= 0u) {
				g_objectTable[powerNodeObjIdx].objectType = OBJ_None;
				result = (uint16_t)GameRand() % 5 + OBJ_ExplosionTextureGroup2000;
				g_missionFlightRuntimeState.teamScores[TEAM_SCORE_BONUS_TENTHS][0] += 10;
			}
		}
		return result;
	}

	result = 0;
	if (g_objectTable[powerNodeObjIdx].objectType != OBJ_DSLaserPowerSource) {
		ObjectRecord* sourceObject = &g_objectTable[sourceObjIdx];
		uint16_t sourceObjectType = sourceObject->objectType;
		if (sourceObjectType == OBJ_DSLaserInternal) {
			return sourceObject->typeSpecificWord == 1 ? OBJ_ExplosionTextureGroup2002 : 0;
		}
		if (sourceObjectType == OBJ_LaserIon || sourceObjectType == OBJ_LaserIonTurbo) {
			return OBJ_SparkTextureGroup3001;
		}
		return OBJ_SparkTextureGroup3000;
	}

	if (g_objectTable[sourceObjIdx].genusId == GENUS_PlayerProjectile ||
		g_objectTable[sourceObjIdx].genusId == GENUS_NpcProjectile) {
#ifdef XWA_MODERN
		int warheadClass = laser_GetProjectileWarheadClass(g_objectTable[sourceObjIdx].objectType);

		if (warheadClass < 0) {
			return result;
		}
		if (warheadClass == 0) {
#else
		if (g_projectileWarheadClassByType[(uint16_t)g_objectTable[sourceObjIdx].objectType -
										   OBJ_LaserRebel] == 0) {
#endif
			--g_objectTable[powerNodeObjIdx].typeSpecificWord;
		} else {
			g_objectTable[powerNodeObjIdx].typeSpecificWord = 0;
		}

		if (g_objectTable[powerNodeObjIdx].typeSpecificWord <= 0u &&
			g_deathStarPowerSourceLinkedFocusLensObjIdx != 0xffff) {
			CraftData* linkedCraft = g_objectTable[g_deathStarPowerSourceLinkedFocusLensObjIdx].mobj->pCraft;
			linkedCraft->hullDamage += ((unsigned int)linkedCraft->hullMax >> 1) + 1u;
			g_deathStarPowerSourceLinkedFocusLensObjIdx = 0xffff;
			g_objectTable[powerNodeObjIdx].objectType = OBJ_None;
			result = (uint16_t)GameRand() % 5 + OBJ_ExplosionTextureGroup2000;
			if (g_useHardware3D) {
				g_objectTable[sourceObjIdx].mobj->instanceExtent *= 8;
				return result;
			}
			g_objectTable[sourceObjIdx].mobj->instanceExtent *= 4;
		}
	}
	return result;
}

// FUNCTION: XWA 0x4242E0
// Handle a projectile hit on a Death Star reactor object (reactor core, cylinder, or
// focus lens). Warhead hits damage the reactor core's two components and, once both are
// down, start the reactor destruction timer and clear the tripod gun / focus chamber.
// The focus lens deflects internal laser shots once half-damaged; projectile-genus hits
// are converted into an impact effect in place.
void DeathStar_HandleReactorHit(unsigned int projectileObjIdx, unsigned int reactorObjIdx,
								unsigned int hitComponentId) {
	uint16_t objectType = g_objectTable[projectileObjIdx].objectType;
	int result;

	result = 271;
	if (objectType == OBJ_LaserIon || objectType == OBJ_LaserIonTurbo)
		result = 272;

	switch (g_objectTable[reactorObjIdx].objectType) {
		case OBJ_DSReactorCore: {
			int effect;
			switch (objectType) {
				case OBJ_WarheadTorpedo:
				case OBJ_WarheadMissile:
				case OBJ_WarheadAdvancedTorpedo:
				case OBJ_WarheadAdvancedMissile:
				case OBJ_WarheadSpaceBomb:
				case OBJ_WarheadRocket: {
					CraftData* savedCurCraft;
					CraftData* reactorCraft;

					effect = 266;
					g_missionFlightGroups[g_deathStarReactorCoreFgIdx].fg.status2 = 0;
					g_missionFlightGroups[g_deathStarReactorCoreFgIdx].fg.status1 = 0;
					savedCurCraft = g_curCraft;
					reactorCraft = g_objectTable[reactorObjIdx].mobj->pCraft;
					g_curCraft = reactorCraft;
#ifdef XWA_MODERN
					/* A GLB replacement names the regenerator and reactor with
					 * roles; map a hit on either to its stock component so the
					 * cases below apply. */
					if (XwaModelRole_IsReplacement(OBJ_DSReactorCore)) {
						if (hitComponentId == (unsigned int)XWA_MODEL_ROLE(
												  OBJ_DSReactorCore, XWA_ROLE_DSREACTORCORE_REGENERATOR, 1)) {
							hitComponentId = 1;
						} else if (hitComponentId ==
								   (unsigned int)XWA_MODEL_ROLE(OBJ_DSReactorCore,
																XWA_ROLE_DSREACTORCORE_REACTOR, 2)) {
							hitComponentId = 2;
						} else {
							hitComponentId = 0;
						}
					}
#endif
					switch ((uint16_t)hitComponentId) {
						case 1:
							Craft_DamageComponent(g_deathStarReactorCoreObjIdx,
												  XWA_MODEL_ROLE(OBJ_DSReactorCore,
																 XWA_ROLE_DSREACTORCORE_REGENERATOR,
																 hitComponentId) +
													  1,
												  0x100u, g_objectTable[projectileObjIdx].mobj->sourceObjIdx);
							if (!reactorCraft->componentHp[XWA_MODEL_ROLE(
									OBJ_DSReactorCore, XWA_ROLE_DSREACTORCORE_REGENERATOR, 1)]) {
								collide_damagecraft(g_deathStarReactorCoreObjIdx, 0xFFFFu, 0xFFFFFFFDu, 0x20u,
													0);
								fsfx_PlaySound(169, g_deathStarReactorCoreObjIdx, g_localPlayer);
							}
							effect = 270;
							break;
						case 2:
							if (!reactorCraft->componentHp[XWA_MODEL_ROLE(
									OBJ_DSReactorCore, XWA_ROLE_DSREACTORCORE_REGENERATOR, 1)]) {
								Craft_DamageComponent(
									g_deathStarReactorCoreObjIdx,
									XWA_MODEL_ROLE(OBJ_DSReactorCore, XWA_ROLE_DSREACTORCORE_REACTOR,
												   hitComponentId) +
										1,
									0x100u, g_objectTable[projectileObjIdx].mobj->sourceObjIdx);
							}
							break;
					}
					g_curCraft = savedCurCraft;
					g_missionFlightGroups[g_deathStarReactorCoreFgIdx].fg.status2 = 20;
					g_missionFlightGroups[g_deathStarReactorCoreFgIdx].fg.status1 = 20;
					if (!reactorCraft->componentHp[XWA_MODEL_ROLE(OBJ_DSReactorCore,
																  XWA_ROLE_DSREACTORCORE_REACTOR, 2)]) {
						CraftData* coreCraft;
						unsigned int destructionTime;
						fsfx_PlaySound(170, g_deathStarReactorCoreObjIdx, g_localPlayer);
						coreCraft = g_objectTable[g_deathStarReactorCoreObjIdx].mobj->pCraft;
						coreCraft->hullDamage = coreCraft->hullMax - 1;
						g_objectTable[g_deathStarReactorCoreObjIdx].mobj->lifetimeTimer = 236000;
						destructionTime = (uint16_t)g_elapsedTicks;
						g_deathStarReactorDestructionTimer = destructionTime;
						if (!destructionTime)
							g_deathStarReactorDestructionTimer = 1;
						DeathStar_SpawnReactorDebrisGirders();
						if (g_deathStarTripodGunObjIdx != 0xFFFF)
							g_objectTable[g_deathStarTripodGunObjIdx].objectType = OBJ_None;
						if (g_deathStarFocusChamberObjIdx != 0xFFFF)
							g_objectTable[g_deathStarFocusChamberObjIdx].objectType = OBJ_None;
					}
					break;
				}
				default:
					effect = (objectType == OBJ_LaserIon || objectType == OBJ_LaserIonTurbo) ? 272 : 271;
					break;
			}
			result = effect;
			break;
		}
		case OBJ_DSReactorCylinder:
			if (g_deathStarReactorCoreObjIdx)
				result = g_objectTable[g_deathStarReactorCoreObjIdx].mobj->pCraft->componentHp[XWA_MODEL_ROLE(
							 OBJ_DSReactorCore, XWA_ROLE_DSREACTORCORE_REGENERATOR, 1)] != 0
							 ? 0x110
							 : 0;
			break;
		case OBJ_DSFocusLens:
			if (objectType == OBJ_DSLaserInternal) {
				result = 0;
				{
					CraftData* lensCraft = g_objectTable[reactorObjIdx].mobj->pCraft;
					if ((unsigned int)lensCraft->hullDamage >= ((unsigned int)lensCraft->hullMax >> 1)) {
						int r;
						Q16Angle pitch;
						r = GameRand() & 0x83FF;
						if (r & 0x8000)
							g_objectTable[projectileObjIdx].yaw += r & 0x7FFF;
						else
							g_objectTable[projectileObjIdx].yaw -= r & 0x7FFF;
						r = GameRand() & 0x83FF;
						if (r & 0x8000)
							g_objectTable[projectileObjIdx].pitch += r & 0x7FFF;
						else
							g_objectTable[projectileObjIdx].pitch -= r & 0x7FFF;
						pitch = g_objectTable[projectileObjIdx].pitch;
						if (pitch >= 0x8000u) {
							g_objectTable[projectileObjIdx].pitch = -pitch;
							g_objectTable[projectileObjIdx].yaw += 0x8000;
						}
						g_objectTable[projectileObjIdx].mobj->orientMatrixDirty = 1;
						g_objectTable[projectileObjIdx].mobj->moveVectorDirty = 1;
						g_objectTable[projectileObjIdx].typeSpecificWord = 1;
					}
				}
			} else {
				result = 271;
				{
					CraftData* lensCraft = g_objectTable[reactorObjIdx].mobj->pCraft;
					unsigned int hullDamage = lensCraft->hullDamage;
					if (hullDamage <= ((unsigned int)lensCraft->hullMax >> 1)) {
						MobileObject* pm = g_objectTable[projectileObjIdx].mobj;
						unsigned int dmg =
							pm ? (unsigned int)pm->damageAmount
							   : g_objectTypes[(uint16_t)g_objectTable[projectileObjIdx].objectType]
									 .maxBoundsExtent;
						lensCraft->hullDamage = hullDamage + dmg;
						if ((unsigned int)g_objectTable[reactorObjIdx].mobj->pCraft->hullDamage >
							((unsigned int)g_objectTable[reactorObjIdx].mobj->pCraft->hullMax >> 1))
							g_objectTable[reactorObjIdx].mobj->nodeSwitchIndex = 1;
					}
				}
			}
			break;
		default:
			if (objectType == OBJ_DSLaserInternal)
				result = (g_objectTable[projectileObjIdx].typeSpecificWord != 1) ? 0 : 266;
			break;
	}

	if ((uint16_t)result) {
		ModelGenusId genusId = g_objectTable[projectileObjIdx].genusId;
		if (genusId == GENUS_PlayerProjectile || genusId == GENUS_NpcProjectile) {
			collide_ConvertObjectToExplosion(projectileObjIdx, (ObjectTypeId)result, 1);
			g_objectTable[projectileObjIdx].world_x = g_collisionSegmentStartWorldX + g_collisionHitOffsetX;
			g_objectTable[projectileObjIdx].world_y = g_collisionSegmentStartWorldY + g_collisionHitOffsetY;
			g_objectTable[projectileObjIdx].world_z = g_collisionSegmentStartWorldZ + g_collisionHitOffsetZ;
			g_objectTable[projectileObjIdx].mobj->speed = 0;
			g_objectTable[projectileObjIdx].mobj->speedRemainder = 0;
#ifdef XWA_MODERN
			{
				const XwaExplosionRecord* converted = XwaEffectRecords_Explosion(projectileObjIdx);
				/* Turning the projectile into an explosion recorded the projectile as the source. Keep its
				   type as the weapon: the source is the reactor. */
				const uint16_t weaponType = converted != NULL ? converted->source_type : 0;
				XwaExplosionRecord* record = XwaEffectRecords_StartExplosion(
					projectileObjIdx, XWA_EFFECT_CAUSE_DEATH_STAR_REACTOR_HIT);

				if (record != NULL) {
					XwaEffectRecords_SetSource(record, reactorObjIdx);
					record->weapon_type = weaponType;
					XwaEffectRecords_SetPointFromWorld(record, g_objectTable[projectileObjIdx].world_x,
													   g_objectTable[projectileObjIdx].world_y,
													   g_objectTable[projectileObjIdx].world_z);
				}
			}
#endif
		}
	}
}

// FUNCTION: XWA 0x424820
void DeathStar_UpdateFollowOverrideCraft(int objectIdx) {
	int followSlotIdx;

	for (followSlotIdx = 0; followSlotIdx < 10; ++followSlotIdx) {
		if (g_deathStarFollowChainSlots[followSlotIdx].objectIdx == objectIdx &&
			g_deathStarFollowChainSlots[followSlotIdx].objectSignature ==
				g_objectTable[objectIdx].objectSignature) {
			break;
		}
	}

	if (followSlotIdx < 10) {
		DeathStarFollowChainSlot* slot = &g_deathStarFollowChainSlots[followSlotIdx];
		double spacingRatio;
		int elapsed;
		int accumTime;
		int sampleIdx;
		int sampleIdxA;
		int sampleIdxB;
		int refreshTimer;

		{
			double desiredSpacing = (double)slot->desiredSpacing;

			spacingRatio = (double)slot->pathDistance / desiredSpacing;
		}
		if (spacingRatio > 8.0) {
			spacingRatio = 8.0;
		}

		elapsed = (int)(uint16_t)g_elapsedTicks;
		slot->pathDistance += elapsed - (int)((double)elapsed * spacingRatio);
		if (slot->pathDistance < 0) {
			slot->pathDistance = 0;
		}
		if ((uint16_t)g_elapsedTicks > 200u) {
			slot->pathDistance += elapsed;
		}

		accumTime = g_deathStarTunnelTimer - g_deathStarPathHistory.sampleLastTime;
		sampleIdx = g_deathStarPathHistory.sampleWriteIdx - 1;
		if (sampleIdx < 0) {
			sampleIdx += 30;
		}

		sampleIdxA = sampleIdx;
		sampleIdxB = sampleIdx;
		if (sampleIdx != g_deathStarPathHistory.sampleWriteIdx) {
			do {
				sampleIdxA = sampleIdxB - 1;
				if (sampleIdxA < 0) {
					sampleIdxA += 30;
				}
				accumTime += g_deathStarPathHistory.samples[sampleIdxB].elapsedTicksSincePrev;
				if (accumTime > slot->pathDistance) {
					break;
				}
				sampleIdxB = sampleIdxA;
			} while (sampleIdxA != g_deathStarPathHistory.sampleWriteIdx);
		}

		{
			unsigned int ticksIntoSample = (unsigned int)(accumTime - slot->pathDistance);

			DeathStar_InterpolateFollowCraftOnPath(objectIdx, sampleIdxA, sampleIdxB, ticksIntoSample, slot);
		}
		DeathStar_ApplyFollowSeparationOffset(objectIdx, followSlotIdx);

		if (g_paiContext.aiController->targetObjIdx != 0xffff) {
			g_paiContext.aiController->aiPlanState -= (uint16_t)g_elapsedTicks;
			if (g_paiContext.aiController->aiPlanState <= 0) {
				g_paiContext.aiController->targetComponent = 0xffff;
				g_paiContext.aiController->aimPointX =
					g_objectTable[g_paiContext.aiController->targetObjIdx].world_x;
				g_paiContext.aiController->aimPointY =
					g_objectTable[g_paiContext.aiController->targetObjIdx].world_y;
				g_paiContext.aiController->aimPointZ =
					g_objectTable[g_paiContext.aiController->targetObjIdx].world_z;
				g_paiContext.aiController->hasLiveTarget = 0;
				paifight_fightershootorder();
				g_paiContext.aiController->aiPlanState =
					20 * g_deathStarPathHistory.samples[sampleIdxA].tacticalIndex;
			}
		}

		refreshTimer = slot->refreshTimer;
		if (refreshTimer != 0) {
			refreshTimer -= (uint16_t)g_elapsedTicks;
			slot->refreshTimer = refreshTimer;
			if (refreshTimer <= 0) {
				slot->refreshTimer = 0;
				paiman_RefreshDeathStarPlayerFollow(slot->objectIdx, g_localPlayer);
				g_objectTable[slot->objectIdx].mobj->speed = 80;

				if (followSlotIdx < 9) {
					int refreshSlotIdx;

#ifdef XWA_MODERN
					memmove(slot, &g_deathStarFollowChainSlots[followSlotIdx + 1],
							(size_t)(9 - followSlotIdx) * sizeof(*slot));
#else
					memcpy(slot, &g_deathStarFollowChainSlots[followSlotIdx + 1],
						   (size_t)(9 - followSlotIdx) * sizeof(*slot));
#endif
					refreshSlotIdx = followSlotIdx;
					while (refreshSlotIdx < 9) {
						if (g_deathStarFollowChainSlots[refreshSlotIdx].objectIdx != 0xFFFF &&
							g_objectTable[g_deathStarFollowChainSlots[refreshSlotIdx].objectIdx].objectType !=
								OBJ_None) {
							DeathStar_UpdateFollowChainSlot(refreshSlotIdx);
						}
						++refreshSlotIdx;
					}
				}

				g_deathStarFollowChainSlots[9].objectIdx = 0xffff;
			}
		}
	}

	if (followSlotIdx == 10) {
		const DeathStarPathSample* targetSample;
		ObjectRecord* object;
		int deltaX;
		int deltaY;
		int deltaZ;

		object = &g_objectTable[objectIdx];
		targetSample = &g_deathStarPathHistory.samples[g_deathStarPathHistory.sampleWriteIdx];
		deltaX = targetSample->worldX - object->world_x;
		deltaY = targetSample->worldY - object->world_y;
		deltaZ = targetSample->worldZ - object->world_z;

		if (collide_roughdistance3d(deltaX, deltaY, deltaZ) < 800) {
			object->mobj->pCraft->craftState = CRAFT_STATE_NORMAL;
			DeathStar_AddFollowChainSlot(objectIdx);
			return;
		}

		trig2_ctop(deltaX, deltaY, deltaZ);
		object->yaw = trig2_xyangle;
		object->pitch = targetPitch;
		object->mobj->orientMatrixDirty = 1;
		object->mobj->moveVectorDirty = 1;
		object->mobj->speed =
			3 *
			g_modelDefs[(uint16_t)g_objectTypes[g_deathStarFollowLeaderObjectType].modelDefIndex].maxSpeed;
		object->mobj->pCraft->craftState = CRAFT_STATE_DEATH_STAR_GUIDED;
	}
}

// FUNCTION: XWA 0x424C50
void DeathStar_WriteFilmStateBlock(void) {
	int i;

	Film_WriteBytesBuffered(&g_deathStarTunnelFilmStateReserved0,
							sizeof(g_deathStarTunnelFilmStateReserved0));
	Film_WriteBytesBuffered(&g_deathStarTunnelTimer, sizeof(g_deathStarTunnelTimer));
	Film_WriteBytesBuffered(&g_deathStarCurrentSegmentIdx, sizeof(g_deathStarCurrentSegmentIdx));
	Film_WriteBytesBuffered(&g_deathStarSegmentSetIdx, sizeof(g_deathStarSegmentSetIdx));
	Film_WriteBytesBuffered(g_deathStarActiveSegmentObjIdx, sizeof(g_deathStarActiveSegmentObjIdx));
	Film_WriteBytesBuffered(g_deathStarActiveSegmentIdx, sizeof(g_deathStarActiveSegmentIdx));
	Film_WriteBytesBuffered(&g_deathStarActiveSegmentCount, sizeof(g_deathStarActiveSegmentCount));
	Film_WriteBytesBuffered(g_deathStarObjectPointTables, sizeof(g_deathStarObjectPointTables));
	Film_WriteBytesBuffered(&g_deathStarPlayerObjIdx, sizeof(g_deathStarPlayerObjIdx));
	Film_WriteBytesBuffered(&g_deathStarReactorAssaultCraftObjIdx,
							sizeof(g_deathStarReactorAssaultCraftObjIdx));
	Film_WriteBytesBuffered(g_deathStarLoopSfxSlotByChannel, sizeof(g_deathStarLoopSfxSlotByChannel));
	Film_WriteBytesBuffered(g_deathStarLoopSfxActive, sizeof(g_deathStarLoopSfxActive));
	Film_WriteBytesBuffered(g_deathStarLoopSfxVolume, sizeof(g_deathStarLoopSfxVolume));
	Film_WriteBytesBuffered(&g_deathStarReactorCoreRoomFgIdx, sizeof(g_deathStarReactorCoreRoomFgIdx));
	Film_WriteBytesBuffered(&g_deathStarActiveSegmentPlaceholderFgIdx,
							sizeof(g_deathStarActiveSegmentPlaceholderFgIdx));
	Film_WriteBytesBuffered(&g_deathStarDefaultScriptedObjectFgIdx,
							sizeof(g_deathStarDefaultScriptedObjectFgIdx));
	Film_WriteBytesBuffered(&g_deathStarGeneratedObjectFgIdx, sizeof(g_deathStarGeneratedObjectFgIdx));
	Film_WriteBytesBuffered(&g_deathStarReactorCoreFgIdx, sizeof(g_deathStarReactorCoreFgIdx));
	Film_WriteBytesBuffered(&g_deathStarTripodGunFgIdx, sizeof(g_deathStarTripodGunFgIdx));
	Film_WriteBytesBuffered(&g_deathStarFocusChamberFgIdx, sizeof(g_deathStarFocusChamberFgIdx));
	Film_WriteBytesBuffered(&g_deathStarTankLightsFgIdx, sizeof(g_deathStarTankLightsFgIdx));
	Film_WriteBytesBuffered(&g_deathStarBentTubeGrayFgIdx, sizeof(g_deathStarBentTubeGrayFgIdx));
	Film_WriteBytesBuffered(&g_deathStarBentTubeRedFgIdx, sizeof(g_deathStarBentTubeRedFgIdx));
	Film_WriteBytesBuffered(&g_deathStarTankPipeRedFgIdx, sizeof(g_deathStarTankPipeRedFgIdx));
	Film_WriteBytesBuffered(&g_deathStarFocusLensFgIdx, sizeof(g_deathStarFocusLensFgIdx));
	Film_WriteBytesBuffered(&g_deathStarTankPipeBlueFgIdx, sizeof(g_deathStarTankPipeBlueFgIdx));
	Film_WriteBytesBuffered(&g_deathStarBentTubeBlueFgIdx, sizeof(g_deathStarBentTubeBlueFgIdx));
	Film_WriteBytesBuffered(&g_deathStarReactorAssaultFgIdx, sizeof(g_deathStarReactorAssaultFgIdx));
	Film_WriteBytesBuffered(&g_deathStarRandomChildObjectLimit, sizeof(g_deathStarRandomChildObjectLimit));
	Film_WriteBytesBuffered(&g_deathStarSegmentChildInitialHitCount,
							sizeof(g_deathStarSegmentChildInitialHitCount));
	Film_WriteBytesBuffered(&g_deathStarPathHistory, sizeof(g_deathStarPathHistory));
	Film_WriteBytesBuffered(&g_deathStarFollowLeaderExtentX4, sizeof(g_deathStarFollowLeaderExtentX4));
	Film_WriteBytesBuffered(g_deathStarFollowChainSlots, sizeof(g_deathStarFollowChainSlots));
	Film_WriteBytesBuffered(&g_deathStarFollowRefreshPending, sizeof(g_deathStarFollowRefreshPending));
	Film_WriteBytesBuffered(&g_deathStarFollowChainLastValidateTime,
							sizeof(g_deathStarFollowChainLastValidateTime));
	Film_WriteBytesBuffered(&g_deathStarFollowLeaderObjIdx, sizeof(g_deathStarFollowLeaderObjIdx));
	Film_WriteBytesBuffered(&g_deathStarFollowLeaderObjectType, sizeof(g_deathStarFollowLeaderObjectType));
	Film_WriteBytesBuffered(&g_deathStarLastGeneratedRandomSegmentType,
							sizeof(g_deathStarLastGeneratedRandomSegmentType));
	Film_WriteBytesBuffered(&g_deathStarFollowBaseDesiredSpacing,
							sizeof(g_deathStarFollowBaseDesiredSpacing));
	Film_WriteBytesBuffered(&g_deathStarEntranceTransitionState, sizeof(g_deathStarEntranceTransitionState));
	Film_WriteBytesBuffered(&g_deathStarEntranceProximityArmed, sizeof(g_deathStarEntranceProximityArmed));
	Film_WriteBytesBuffered(&g_deathStarEntranceTransitionTimer, sizeof(g_deathStarEntranceTransitionTimer));
	Film_WriteBytesBuffered(&g_deathStarAccelChamberLightTimer, sizeof(g_deathStarAccelChamberLightTimer));
	Film_WriteBytesBuffered(&g_deathStarContainerCollisionLightTimer,
							sizeof(g_deathStarContainerCollisionLightTimer));
	Film_WriteBytesBuffered(&g_deathStarAccelChamberLastContainerSpawnTime,
							sizeof(g_deathStarAccelChamberLastContainerSpawnTime));
	Film_WriteBytesBuffered(&g_deathStarAccelChamberPitchOffset, sizeof(g_deathStarAccelChamberPitchOffset));
	Film_WriteBytesBuffered(&g_deathStarAccelChamberContainersCleared,
							sizeof(g_deathStarAccelChamberContainersCleared));
	Film_WriteBytesBuffered(&g_deathStarAccelChamberContainerSpawnInterval,
							sizeof(g_deathStarAccelChamberContainerSpawnInterval));
	Film_WriteBytesBuffered(&g_deathStarFocusChamberObjIdx, sizeof(g_deathStarFocusChamberObjIdx));
	Film_WriteBytesBuffered(&g_deathStarFocusChamberSegmentIdx, sizeof(g_deathStarFocusChamberSegmentIdx));
	Film_WriteBytesBuffered(&g_deathStarTripodGunObjIdx, sizeof(g_deathStarTripodGunObjIdx));
	Film_WriteBytesBuffered(&g_deathStarTripodGunsActivated, sizeof(g_deathStarTripodGunsActivated));
	Film_WriteBytesBuffered(&g_deathStarReactorCoreRoomObjIdx, sizeof(g_deathStarReactorCoreRoomObjIdx));
	Film_WriteBytesBuffered(&g_deathStarReactorCoreObjIdx, sizeof(g_deathStarReactorCoreObjIdx));
	Film_WriteBytesBuffered(&g_deathStarReactorCylinderObjIdx, sizeof(g_deathStarReactorCylinderObjIdx));
	Film_WriteBytesBuffered(g_deathStarReactorShockwaveObjIdx, sizeof(g_deathStarReactorShockwaveObjIdx));
	Film_WriteBytesBuffered(&g_deathStarReactorCylinderAnimTimer,
							sizeof(g_deathStarReactorCylinderAnimTimer));
	Film_WriteBytesBuffered(&g_deathStarReactorReservedFilmState,
							sizeof(g_deathStarReactorReservedFilmState));
	Film_WriteBytesBuffered(&g_deathStarReactorCoreDriftSpeed, sizeof(g_deathStarReactorCoreDriftSpeed));
	Film_WriteBytesBuffered(&g_deathStarReactorCoreRoomSegmentIdx,
							sizeof(g_deathStarReactorCoreRoomSegmentIdx));
	Film_WriteBytesBuffered(&g_deathStarReactorDestructionTimer, sizeof(g_deathStarReactorDestructionTimer));
	Film_WriteBytesBuffered(&g_deathStarReactorCoreDriftDirX, sizeof(g_deathStarReactorCoreDriftDirX));
	Film_WriteBytesBuffered(&g_deathStarReactorCoreDriftDirY, sizeof(g_deathStarReactorCoreDriftDirY));
	Film_WriteBytesBuffered(&g_deathStarReactorCoreDriftDirZ, sizeof(g_deathStarReactorCoreDriftDirZ));
	Film_WriteBytesBuffered(&g_deathStarReactorExplosionOriginX, sizeof(g_deathStarReactorExplosionOriginX));
	Film_WriteBytesBuffered(&g_deathStarReactorExplosionOriginY, sizeof(g_deathStarReactorExplosionOriginY));
	Film_WriteBytesBuffered(&g_deathStarReactorExplosionOriginZ, sizeof(g_deathStarReactorExplosionOriginZ));
	Film_WriteBytesBuffered(&g_deathStarReactorShockwaveSpeed, sizeof(g_deathStarReactorShockwaveSpeed));
	Film_WriteBytesBuffered(&g_deathStarReactorShockwaveDistance,
							sizeof(g_deathStarReactorShockwaveDistance));
	Film_WriteBytesBuffered(&g_deathStarReactorExplosionSpawnCount,
							sizeof(g_deathStarReactorExplosionSpawnCount));
	Film_WriteBytesBuffered(&g_deathStarTunnelBillboardScale, sizeof(g_deathStarTunnelBillboardScale));
	Film_WriteBytesBuffered(&g_deathStarLaserCooldownTimer, sizeof(g_deathStarLaserCooldownTimer));
	Film_WriteBytesBuffered(&g_deathStarLaserFireTimer, sizeof(g_deathStarLaserFireTimer));
	Film_WriteBytesBuffered(g_deathStarLaserEffectSlots, sizeof(g_deathStarLaserEffectSlots));
	Film_WriteBytesBuffered(&g_deathStarLaserEffectSlotCount, sizeof(g_deathStarLaserEffectSlotCount));
	Film_WriteBytesBuffered(&g_deathStarLaserChamberX, sizeof(g_deathStarLaserChamberX));
	Film_WriteBytesBuffered(&g_deathStarLaserChamberY, sizeof(g_deathStarLaserChamberY));
	Film_WriteBytesBuffered(&g_deathStarLaserChamberZ, sizeof(g_deathStarLaserChamberZ));
	Film_WriteBytesBuffered(&g_deathStarLaserChamberDirX, sizeof(g_deathStarLaserChamberDirX));
	Film_WriteBytesBuffered(&g_deathStarLaserChamberDirY, sizeof(g_deathStarLaserChamberDirY));
	Film_WriteBytesBuffered(&g_deathStarLaserChamberDirZ, sizeof(g_deathStarLaserChamberDirZ));
	Film_WriteBytesBuffered(&g_deathStarLaserPowerSourceObjIdx, sizeof(g_deathStarLaserPowerSourceObjIdx));
	Film_WriteBytesBuffered(&g_deathStarPowerSourceLinkedFocusLensObjIdx,
							sizeof(g_deathStarPowerSourceLinkedFocusLensObjIdx));
	Film_WriteBytesBuffered(&g_deathStarLaserGlowExtent, sizeof(g_deathStarLaserGlowExtent));
	Film_WriteBytesBuffered(&g_deathStarLaserChamberSegmentSetIdx,
							sizeof(g_deathStarLaserChamberSegmentSetIdx));
	Film_WriteBytesBuffered(&g_deathStarLaserChamberSegmentIdx, sizeof(g_deathStarLaserChamberSegmentIdx));
#ifdef XWA_MODERN
	XwaDeathStar_WriteFilmTables();
	Film_WriteBytesBuffered(g_deathStarScriptedObjectDefs, sizeof(g_deathStarScriptedObjectDefs));
#else
	Film_WriteBytesBuffered(g_deathStarSegmentSets, sizeof(g_deathStarSegmentSets));
	for (i = 0; i < 8; ++i) {
		if (g_deathStarSegmentSets[i].count != 0) {
			Film_WriteBytesBuffered(g_deathStarSegmentSets[i].segments,
									sizeof(DeathStarSegmentDef) * g_deathStarSegmentSets[i].count);
		}
	}
	Film_WriteBytesBuffered(g_deathStarSegmentSet0Rules, sizeof(g_deathStarSegmentSet0Rules));
	Film_WriteBytesBuffered(g_deathStarSegmentSet1Rules, sizeof(g_deathStarSegmentSet1Rules));
	Film_WriteBytesBuffered(g_deathStarSegmentSet2Rules, sizeof(g_deathStarSegmentSet2Rules));
	Film_WriteBytesBuffered(g_deathStarSegmentSet3Rules, sizeof(g_deathStarSegmentSet3Rules));
	Film_WriteBytesBuffered(g_deathStarSegmentSet4Rules, sizeof(g_deathStarSegmentSet4Rules));
	Film_WriteBytesBuffered(g_deathStarSegmentSet5Rules, sizeof(g_deathStarSegmentSet5Rules));
	Film_WriteBytesBuffered(g_deathStarSegmentSet6Rules, sizeof(g_deathStarSegmentSet6Rules));
	Film_WriteBytesBuffered(g_deathStarSegmentSet7Rules, sizeof(g_deathStarSegmentSet7Rules));
	Film_WriteBytesBuffered(g_deathStarScriptedObjectDefs, sizeof(g_deathStarScriptedObjectDefs));
#endif

	Film_WriteBytesBuffered(
		&g_missionFlightGroups[g_deathStarBentTubeGrayFgIdx].fg.missionPoints[XWA_FG_POINT_START_1],
		sizeof(XwaWaypoint));
	Film_WriteBytesBuffered(
		&g_missionFlightGroups[g_deathStarBentTubeBlueFgIdx].fg.missionPoints[XWA_FG_POINT_START_1],
		sizeof(XwaWaypoint));
	for (i = 0; i < (int16_t)g_missionHeader.numFlightGroups; ++i) {
		if (g_objectTypeTables.craftTypeToObjectType[g_missionFlightGroups[i].fg.craftType] ==
			OBJ_ZeroGStormtrooper) {
			Film_WriteBytesBuffered(&g_missionFlightGroups[i].fg.orders[0].waypoints[0], sizeof(XwaWaypoint));
			Film_WriteBytesBuffered(&g_missionFlightGroups[i].fg.orders[0].waypoints[1], sizeof(XwaWaypoint));
		}
	}
	Film_WriteBytesBuffered(&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.orders[3].waypoints[0],
							sizeof(XwaWaypoint));
	Film_WriteBytesBuffered(&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.orders[1].waypoints[0],
							sizeof(XwaWaypoint));
	Film_WriteBytesBuffered(&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.orders[1].waypoints[1],
							sizeof(XwaWaypoint));
	Film_WriteBytesBuffered(&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.orders[1].waypoints[2],
							sizeof(XwaWaypoint));
	Film_WriteBytesBuffered(&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.orders[1].waypoints[3],
							sizeof(XwaWaypoint));
	Film_WriteBytesBuffered(&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.orders[1].waypoints[4],
							sizeof(XwaWaypoint));
	Film_WriteBytesBuffered(&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.orders[1].waypoints[5],
							sizeof(XwaWaypoint));
	Film_WriteBytesBuffered(&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.orders[1].waypoints[6],
							sizeof(XwaWaypoint));
	Film_WriteBytesBuffered(&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.orders[1].waypoints[7],
							sizeof(XwaWaypoint));
	Film_WriteBytesBuffered(
		&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.missionPoints[XWA_FG_POINT_HYPER],
		sizeof(XwaWaypoint));

}

// FUNCTION: XWA 0x425490
void DeathStar_ReadFilmStateBlock(void) {
	int i;
#ifndef XWA_MODERN
	int ruleIdx;
	int16_t segmentIdx;
	DeathStarSegmentRule* rule;
	DeathStarSegmentRule* savedRules[8];
	DeathStarSegmentDef* savedSegments[8];
	DeathStarSegmentUpdateFn savedUpdateFns[8][50];
#endif

	Film_ReadBytes(&g_deathStarTunnelFilmStateReserved0, sizeof(g_deathStarTunnelFilmStateReserved0));
	Film_ReadBytes(&g_deathStarTunnelTimer, sizeof(g_deathStarTunnelTimer));
	Film_ReadBytes(&g_deathStarCurrentSegmentIdx, sizeof(g_deathStarCurrentSegmentIdx));
	Film_ReadBytes(&g_deathStarSegmentSetIdx, sizeof(g_deathStarSegmentSetIdx));
	Film_ReadBytes(g_deathStarActiveSegmentObjIdx, sizeof(g_deathStarActiveSegmentObjIdx));
	Film_ReadBytes(g_deathStarActiveSegmentIdx, sizeof(g_deathStarActiveSegmentIdx));
	Film_ReadBytes(&g_deathStarActiveSegmentCount, sizeof(g_deathStarActiveSegmentCount));
	Film_ReadBytes(g_deathStarObjectPointTables, sizeof(g_deathStarObjectPointTables));
	Film_ReadBytes(&g_deathStarPlayerObjIdx, sizeof(g_deathStarPlayerObjIdx));
	Film_ReadBytes(&g_deathStarReactorAssaultCraftObjIdx, sizeof(g_deathStarReactorAssaultCraftObjIdx));
	Film_ReadBytes(g_deathStarLoopSfxSlotByChannel, sizeof(g_deathStarLoopSfxSlotByChannel));
	Film_ReadBytes(g_deathStarLoopSfxActive, sizeof(g_deathStarLoopSfxActive));
	Film_ReadBytes(g_deathStarLoopSfxVolume, sizeof(g_deathStarLoopSfxVolume));
	Film_ReadBytes(&g_deathStarReactorCoreRoomFgIdx, sizeof(g_deathStarReactorCoreRoomFgIdx));
	Film_ReadBytes(&g_deathStarActiveSegmentPlaceholderFgIdx,
				   sizeof(g_deathStarActiveSegmentPlaceholderFgIdx));
	Film_ReadBytes(&g_deathStarDefaultScriptedObjectFgIdx, sizeof(g_deathStarDefaultScriptedObjectFgIdx));
	Film_ReadBytes(&g_deathStarGeneratedObjectFgIdx, sizeof(g_deathStarGeneratedObjectFgIdx));
	Film_ReadBytes(&g_deathStarReactorCoreFgIdx, sizeof(g_deathStarReactorCoreFgIdx));
	Film_ReadBytes(&g_deathStarTripodGunFgIdx, sizeof(g_deathStarTripodGunFgIdx));
	Film_ReadBytes(&g_deathStarFocusChamberFgIdx, sizeof(g_deathStarFocusChamberFgIdx));
	Film_ReadBytes(&g_deathStarTankLightsFgIdx, sizeof(g_deathStarTankLightsFgIdx));
	Film_ReadBytes(&g_deathStarBentTubeGrayFgIdx, sizeof(g_deathStarBentTubeGrayFgIdx));
	Film_ReadBytes(&g_deathStarBentTubeRedFgIdx, sizeof(g_deathStarBentTubeRedFgIdx));
	Film_ReadBytes(&g_deathStarTankPipeRedFgIdx, sizeof(g_deathStarTankPipeRedFgIdx));
	Film_ReadBytes(&g_deathStarFocusLensFgIdx, sizeof(g_deathStarFocusLensFgIdx));
	Film_ReadBytes(&g_deathStarTankPipeBlueFgIdx, sizeof(g_deathStarTankPipeBlueFgIdx));
	Film_ReadBytes(&g_deathStarBentTubeBlueFgIdx, sizeof(g_deathStarBentTubeBlueFgIdx));
	Film_ReadBytes(&g_deathStarReactorAssaultFgIdx, sizeof(g_deathStarReactorAssaultFgIdx));
	Film_ReadBytes(&g_deathStarRandomChildObjectLimit, sizeof(g_deathStarRandomChildObjectLimit));
	Film_ReadBytes(&g_deathStarSegmentChildInitialHitCount, sizeof(g_deathStarSegmentChildInitialHitCount));
	Film_ReadBytes(&g_deathStarPathHistory, sizeof(g_deathStarPathHistory));
	Film_ReadBytes(&g_deathStarFollowLeaderExtentX4, sizeof(g_deathStarFollowLeaderExtentX4));
	Film_ReadBytes(g_deathStarFollowChainSlots, sizeof(g_deathStarFollowChainSlots));
	Film_ReadBytes(&g_deathStarFollowRefreshPending, sizeof(g_deathStarFollowRefreshPending));
	Film_ReadBytes(&g_deathStarFollowChainLastValidateTime, sizeof(g_deathStarFollowChainLastValidateTime));
	Film_ReadBytes(&g_deathStarFollowLeaderObjIdx, sizeof(g_deathStarFollowLeaderObjIdx));
	Film_ReadBytes(&g_deathStarFollowLeaderObjectType, sizeof(g_deathStarFollowLeaderObjectType));
	Film_ReadBytes(&g_deathStarLastGeneratedRandomSegmentType,
				   sizeof(g_deathStarLastGeneratedRandomSegmentType));
	Film_ReadBytes(&g_deathStarFollowBaseDesiredSpacing, sizeof(g_deathStarFollowBaseDesiredSpacing));
	Film_ReadBytes(&g_deathStarEntranceTransitionState, sizeof(g_deathStarEntranceTransitionState));
	Film_ReadBytes(&g_deathStarEntranceProximityArmed, sizeof(g_deathStarEntranceProximityArmed));
	Film_ReadBytes(&g_deathStarEntranceTransitionTimer, sizeof(g_deathStarEntranceTransitionTimer));
	Film_ReadBytes(&g_deathStarAccelChamberLightTimer, sizeof(g_deathStarAccelChamberLightTimer));
	Film_ReadBytes(&g_deathStarContainerCollisionLightTimer, sizeof(g_deathStarContainerCollisionLightTimer));
	Film_ReadBytes(&g_deathStarAccelChamberLastContainerSpawnTime,
				   sizeof(g_deathStarAccelChamberLastContainerSpawnTime));
	Film_ReadBytes(&g_deathStarAccelChamberPitchOffset, sizeof(g_deathStarAccelChamberPitchOffset));
	Film_ReadBytes(&g_deathStarAccelChamberContainersCleared,
				   sizeof(g_deathStarAccelChamberContainersCleared));
	Film_ReadBytes(&g_deathStarAccelChamberContainerSpawnInterval,
				   sizeof(g_deathStarAccelChamberContainerSpawnInterval));
	Film_ReadBytes(&g_deathStarFocusChamberObjIdx, sizeof(g_deathStarFocusChamberObjIdx));
	Film_ReadBytes(&g_deathStarFocusChamberSegmentIdx, sizeof(g_deathStarFocusChamberSegmentIdx));
	Film_ReadBytes(&g_deathStarTripodGunObjIdx, sizeof(g_deathStarTripodGunObjIdx));
	Film_ReadBytes(&g_deathStarTripodGunsActivated, sizeof(g_deathStarTripodGunsActivated));
	Film_ReadBytes(&g_deathStarReactorCoreRoomObjIdx, sizeof(g_deathStarReactorCoreRoomObjIdx));
	Film_ReadBytes(&g_deathStarReactorCoreObjIdx, sizeof(g_deathStarReactorCoreObjIdx));
	Film_ReadBytes(&g_deathStarReactorCylinderObjIdx, sizeof(g_deathStarReactorCylinderObjIdx));
	Film_ReadBytes(g_deathStarReactorShockwaveObjIdx, sizeof(g_deathStarReactorShockwaveObjIdx));
	Film_ReadBytes(&g_deathStarReactorCylinderAnimTimer, sizeof(g_deathStarReactorCylinderAnimTimer));
	Film_ReadBytes(&g_deathStarReactorReservedFilmState, sizeof(g_deathStarReactorReservedFilmState));
	Film_ReadBytes(&g_deathStarReactorCoreDriftSpeed, sizeof(g_deathStarReactorCoreDriftSpeed));
	Film_ReadBytes(&g_deathStarReactorCoreRoomSegmentIdx, sizeof(g_deathStarReactorCoreRoomSegmentIdx));
	Film_ReadBytes(&g_deathStarReactorDestructionTimer, sizeof(g_deathStarReactorDestructionTimer));
	Film_ReadBytes(&g_deathStarReactorCoreDriftDirX, sizeof(g_deathStarReactorCoreDriftDirX));
	Film_ReadBytes(&g_deathStarReactorCoreDriftDirY, sizeof(g_deathStarReactorCoreDriftDirY));
	Film_ReadBytes(&g_deathStarReactorCoreDriftDirZ, sizeof(g_deathStarReactorCoreDriftDirZ));
	Film_ReadBytes(&g_deathStarReactorExplosionOriginX, sizeof(g_deathStarReactorExplosionOriginX));
	Film_ReadBytes(&g_deathStarReactorExplosionOriginY, sizeof(g_deathStarReactorExplosionOriginY));
	Film_ReadBytes(&g_deathStarReactorExplosionOriginZ, sizeof(g_deathStarReactorExplosionOriginZ));
	Film_ReadBytes(&g_deathStarReactorShockwaveSpeed, sizeof(g_deathStarReactorShockwaveSpeed));
	Film_ReadBytes(&g_deathStarReactorShockwaveDistance, sizeof(g_deathStarReactorShockwaveDistance));
	Film_ReadBytes(&g_deathStarReactorExplosionSpawnCount, sizeof(g_deathStarReactorExplosionSpawnCount));
	Film_ReadBytes(&g_deathStarTunnelBillboardScale, sizeof(g_deathStarTunnelBillboardScale));
	Film_ReadBytes(&g_deathStarLaserCooldownTimer, sizeof(g_deathStarLaserCooldownTimer));
	Film_ReadBytes(&g_deathStarLaserFireTimer, sizeof(g_deathStarLaserFireTimer));
	Film_ReadBytes(g_deathStarLaserEffectSlots, sizeof(g_deathStarLaserEffectSlots));
	Film_ReadBytes(&g_deathStarLaserEffectSlotCount, sizeof(g_deathStarLaserEffectSlotCount));
	Film_ReadBytes(&g_deathStarLaserChamberX, sizeof(g_deathStarLaserChamberX));
	Film_ReadBytes(&g_deathStarLaserChamberY, sizeof(g_deathStarLaserChamberY));
	Film_ReadBytes(&g_deathStarLaserChamberZ, sizeof(g_deathStarLaserChamberZ));
	Film_ReadBytes(&g_deathStarLaserChamberDirX, sizeof(g_deathStarLaserChamberDirX));
	Film_ReadBytes(&g_deathStarLaserChamberDirY, sizeof(g_deathStarLaserChamberDirY));
	Film_ReadBytes(&g_deathStarLaserChamberDirZ, sizeof(g_deathStarLaserChamberDirZ));
	Film_ReadBytes(&g_deathStarLaserPowerSourceObjIdx, sizeof(g_deathStarLaserPowerSourceObjIdx));
	Film_ReadBytes(&g_deathStarPowerSourceLinkedFocusLensObjIdx,
				   sizeof(g_deathStarPowerSourceLinkedFocusLensObjIdx));
	Film_ReadBytes(&g_deathStarLaserGlowExtent, sizeof(g_deathStarLaserGlowExtent));
	Film_ReadBytes(&g_deathStarLaserChamberSegmentSetIdx, sizeof(g_deathStarLaserChamberSegmentSetIdx));
	Film_ReadBytes(&g_deathStarLaserChamberSegmentIdx, sizeof(g_deathStarLaserChamberSegmentIdx));
#ifdef XWA_MODERN
	XwaDeathStar_ReadFilmTables();
	Film_ReadBytes(g_deathStarScriptedObjectDefs, sizeof(g_deathStarScriptedObjectDefs));
#else
	/* The film holds the addresses of the recording session. The tables keep
	   their own ones. */
	for (i = 0; i < 8; ++i) {
		savedSegments[i] = g_deathStarSegmentSets[i].segments;
		savedRules[i] = g_deathStarSegmentSets[i].rules;
	}
	Film_ReadBytes(g_deathStarSegmentSets, sizeof(g_deathStarSegmentSets));
	for (i = 0; i < 8; ++i) {
		g_deathStarSegmentSets[i].segments = savedSegments[i];
		g_deathStarSegmentSets[i].rules = savedRules[i];
		if (g_deathStarSegmentSets[i].count != 0) {
			Film_ReadBytes(g_deathStarSegmentSets[i].segments,
						   sizeof(DeathStarSegmentDef) * g_deathStarSegmentSets[i].count);
		}
	}
	for (i = 0; i < 8; ++i) {
		rule = g_deathStarSegmentSets[i].rules;
		for (ruleIdx = 0; ruleIdx < 50; ++ruleIdx, ++rule) {
			if (rule->objectType == OBJ_None) {
				break;
			}
			savedUpdateFns[i][ruleIdx] = rule->updateFn;
		}
	}
	Film_ReadBytes(g_deathStarSegmentSet0Rules, sizeof(g_deathStarSegmentSet0Rules));
	Film_ReadBytes(g_deathStarSegmentSet1Rules, sizeof(g_deathStarSegmentSet1Rules));
	Film_ReadBytes(g_deathStarSegmentSet2Rules, sizeof(g_deathStarSegmentSet2Rules));
	Film_ReadBytes(g_deathStarSegmentSet3Rules, sizeof(g_deathStarSegmentSet3Rules));
	Film_ReadBytes(g_deathStarSegmentSet4Rules, sizeof(g_deathStarSegmentSet4Rules));
	Film_ReadBytes(g_deathStarSegmentSet5Rules, sizeof(g_deathStarSegmentSet5Rules));
	Film_ReadBytes(g_deathStarSegmentSet6Rules, sizeof(g_deathStarSegmentSet6Rules));
	Film_ReadBytes(g_deathStarSegmentSet7Rules, sizeof(g_deathStarSegmentSet7Rules));
	Film_ReadBytes(g_deathStarScriptedObjectDefs, sizeof(g_deathStarScriptedObjectDefs));
	for (i = 0; i < 8; ++i) {
		rule = g_deathStarSegmentSets[i].rules;
		for (ruleIdx = 0; ruleIdx < 50; ++ruleIdx, ++rule) {
			if (rule->objectType == OBJ_None) {
				break;
			}
			if (savedUpdateFns[i][ruleIdx] != NULL) {
				segmentIdx = rule->segmentIdx;
				if (segmentIdx < 0) {
					segmentIdx += g_deathStarSegmentSets[i].count;
				}
				g_deathStarSegmentSets[i].segments[segmentIdx].updateFn = savedUpdateFns[i][ruleIdx];
				rule->updateFn = savedUpdateFns[i][ruleIdx];
			}
		}
	}
#endif

	if ((uint16_t)g_filmVersion > 1u) {
		Film_ReadBytes(
			&g_missionFlightGroups[g_deathStarBentTubeGrayFgIdx].fg.missionPoints[XWA_FG_POINT_START_1],
			sizeof(XwaWaypoint));
		Film_ReadBytes(
			&g_missionFlightGroups[g_deathStarBentTubeBlueFgIdx].fg.missionPoints[XWA_FG_POINT_START_1],
			sizeof(XwaWaypoint));
		for (i = 0; i < (int16_t)g_missionHeader.numFlightGroups; ++i) {
			if (g_objectTypeTables.craftTypeToObjectType[g_missionFlightGroups[i].fg.craftType] ==
				OBJ_ZeroGStormtrooper) {
				Film_ReadBytes(&g_missionFlightGroups[i].fg.orders[0].waypoints[0], sizeof(XwaWaypoint));
				Film_ReadBytes(&g_missionFlightGroups[i].fg.orders[0].waypoints[1], sizeof(XwaWaypoint));
			}
		}
		Film_ReadBytes(&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.orders[3].waypoints[0],
					   sizeof(XwaWaypoint));
		Film_ReadBytes(&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.orders[1].waypoints[0],
					   sizeof(XwaWaypoint));
		Film_ReadBytes(&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.orders[1].waypoints[1],
					   sizeof(XwaWaypoint));
		Film_ReadBytes(&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.orders[1].waypoints[2],
					   sizeof(XwaWaypoint));
		Film_ReadBytes(&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.orders[1].waypoints[3],
					   sizeof(XwaWaypoint));
		Film_ReadBytes(&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.orders[1].waypoints[4],
					   sizeof(XwaWaypoint));
		Film_ReadBytes(&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.orders[1].waypoints[5],
					   sizeof(XwaWaypoint));
		Film_ReadBytes(&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.orders[1].waypoints[6],
					   sizeof(XwaWaypoint));
		Film_ReadBytes(&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.orders[1].waypoints[7],
					   sizeof(XwaWaypoint));
		Film_ReadBytes(
			&g_missionFlightGroups[g_deathStarReactorAssaultFgIdx].fg.missionPoints[XWA_FG_POINT_HYPER],
			sizeof(XwaWaypoint));
	}

}

// FUNCTION: XWA 0x425DA0
void DeathStar_InitFollowOverrideState(void) {
	int sampleIdx;
	int sampleWorldY;
	uint16_t slotIdx;
	uint32_t objectIdx;

	memset(&g_deathStarPathHistory, 0, sizeof(g_deathStarPathHistory));

	g_deathStarPathHistory.sampleLastTime = g_deathStarTunnelTimer;
	g_deathStarFollowChainLastValidateTime = g_deathStarTunnelTimer;
	g_deathStarPathHistory.sampleWriteIdx = 0;
	g_deathStarFollowLeaderObjIdx = g_deathStarPlayerObjIdx;
	sampleWorldY = 0;
	g_deathStarFollowLeaderObjectType = g_objectTable[g_deathStarPlayerObjIdx].objectType;
	g_deathStarFollowLeaderExtentX4 = 4 * g_objectTypes[g_deathStarFollowLeaderObjectType].maxBoundsExtent;
	g_deathStarFollowBaseDesiredSpacing = 30 * (int)g_flightDifficulty + 110;

	for (sampleIdx = 29; sampleIdx >= 0; --sampleIdx) {
		DeathStarPathSample* sample;

		sampleWorldY -= 500;
		sample = &g_deathStarPathHistory.samples[sampleIdx];
		sample->elapsedTicksSincePrev = 50;
		sample->worldX = 0;
		sample->worldY = sampleWorldY;
		sample->worldZ = 0;
	}

	for (slotIdx = 0; slotIdx < 10; ++slotIdx) {
		g_deathStarFollowChainSlots[slotIdx].objectIdx = 0xffff;
	}

	objectIdx = g_activeRegionObjectSlotStart;
	g_deathStarFollowRefreshPending = 0;
	while (objectIdx < g_activeRegionCraftObjectSlotEnd) {
		if (g_objectTable[objectIdx].objectType != OBJ_None &&
			objectIdx != (unsigned int)g_deathStarFollowLeaderObjIdx &&
			(g_objectTable[objectIdx].genusId == GENUS_Fighter ||
			 g_objectTable[objectIdx].genusId == GENUS_Transport)) {
			paiman_BeginPlayerFollowOverride(objectIdx, g_localPlayer);
		}
		++objectIdx;
	}

	g_deathStarFollowRefreshPending = 1;
}

// FUNCTION: XWA 0x425ED0
void DeathStar_SpawnScriptedObjects(void) {
	DeathStarScriptedObjectDef* def;
	const uint16_t mobileAllocationMode = 1;

	def = g_deathStarScriptedObjectDefs;
	if (def->objectType == OBJ_None) {
		return;
	}

	do {
		unsigned int objIdx;
		ObjectRecord* obj;
		DeathStarSegmentDef* segment;
		DeathStarSegmentDef relativeSegment;
		DeathStarSegmentDef modelOriginSegment;
		int byteIdx;
		int offsetX;
		int offsetY;
		int offsetZ;
		int16_t segmentIdx;
		uint16_t segmentSetIdx;

		if (def->allocationMode == mobileAllocationMode) {
			objIdx = Object_AllocSlotForGenus(g_objectTypes[def->objectType].genusId);
		} else {
			objIdx = Object_FindFreeMissionSlot();
		}
		if (objIdx == 0xffffu) {
			++def;
			continue;
		}

		def->spawnedObjIdx = (uint16_t)objIdx;
#ifdef XWA_MODERN
		/* The game changes the markings of some scripted objects during play
		   (the reactor and its cylinder), so the skins of every markings value
		   are loaded. */
		XwaSkins_UseAllMarkings(def->objectType);
#endif
		obj = &g_objectTable[objIdx];
		obj->flightGroupIdx = g_deathStarDefaultScriptedObjectFgIdx;
		obj->regionIdx = 0;
		obj->roll = 0;
		obj->angleD = 0;
		obj->typeSpecificWord = 0;
		for (byteIdx = 0; byteIdx < 2; ++byteIdx) {
			obj->typeSpecificByte[byteIdx] = 0;
		}
		obj->playerOwnerIdx = -1;
		if (def->allocationMode == mobileAllocationMode) {
			DeathStar_InitMobileObjectForType(def->objectType, objIdx);
		} else {
			obj->mobj = NULL;
		}

		{
			uint16_t objectType;

			objectType = def->objectType;
			obj->objectType = objectType;
			obj->genusId = g_objectTypes[objectType].genusId;
		}
		obj->yaw = def->yaw;
		obj->pitch = def->pitch;

		segmentSetIdx = def->segmentSetIdx;
		segmentIdx = def->segmentIdx;
		if (segmentSetIdx == 8) {
			const ObjectRecord* sourceObj;

			sourceObj = &g_objectTable[(int16_t)g_deathStarScriptedObjectDefs[segmentIdx].spawnedObjIdx];
			relativeSegment.objectType = sourceObj->objectType;
			relativeSegment.yaw = sourceObj->yaw;
			relativeSegment.pitch = sourceObj->pitch;
			relativeSegment.worldX = sourceObj->world_x;
			relativeSegment.worldY = sourceObj->world_y;
			relativeSegment.worldZ = sourceObj->world_z;
			segment = &relativeSegment;
		} else {
			if (segmentIdx < 0) {
				segmentIdx = (int16_t)(segmentIdx + g_deathStarSegmentSets[segmentSetIdx].count);
			}
			segment = &g_deathStarSegmentSets[def->segmentSetIdx].segments[segmentIdx];
		}

		DeathStar_ComputeSegmentPointOffset(segment, def->segmentPointIdx, (int)def->segmentPointKind,
											&offsetX, &offsetY, &offsetZ);
		obj->world_x = segment->worldX + offsetX;
		obj->world_y = segment->worldY + offsetY;
		obj->world_z = segment->worldZ + offsetZ;
		obj->yaw = (Q16Angle)(obj->yaw + segment->yaw);
		obj->pitch = (Q16Angle)(obj->pitch + segment->pitch);

		if (def->objectType >= OBJ_DSReactorCore && def->objectType < OBJ_ChuteMouth) {
			modelOriginSegment.objectType = def->objectType;
			modelOriginSegment.pitch = obj->pitch;
			modelOriginSegment.yaw = obj->yaw;
			DeathStar_ComputeSegmentPointOffset(&modelOriginSegment, def->modelOriginPointIdx,
												(int)def->modelOriginPointKind, &offsetX, &offsetY, &offsetZ);
			obj->world_x -= offsetX;
			obj->world_y -= offsetY;
			obj->world_z -= offsetZ;
		}

		switch (def->objectType) {
			case OBJ_DS3rdRoom:
				obj->flightGroupIdx = g_deathStarFocusChamberFgIdx;
				g_deathStarFocusChamberObjIdx = (int16_t)def->spawnedObjIdx;
				g_deathStarFocusChamberSegmentIdx = (uint16_t)def->segmentIdx;
				if (def->segmentIdx < 0) {
					g_deathStarFocusChamberSegmentIdx =
						(uint16_t)(g_deathStarFocusChamberSegmentIdx +
								   g_deathStarSegmentSets[def->segmentSetIdx].count);
				}
				break;

			case OBJ_DSTripodGun: {
				const int spawnedObjIdx = (int16_t)def->spawnedObjIdx;

				g_currentFlightGroupIdx = g_deathStarTripodGunFgIdx;
				g_spawnGenusId = g_objectTypes[OBJ_DSTripodGun].genusId;
				g_deathStarTripodGunObjIdx = spawnedObjIdx;
				g_spawnStatus1 = g_missionFlightGroups[g_deathStarTripodGunFgIdx].fg.status1;
				g_spawnStatus2 = g_missionFlightGroups[g_deathStarTripodGunFgIdx].fg.status2;
				Mission_InitFlightGroupObjectSlot(OBJ_DSTripodGun, (ObjectIndex)spawnedObjIdx);
				pai_setupcraftcontext(spawnedObjIdx);
				pai_ApplyPendingPlanTargetAndManeuver((unsigned int)spawnedObjIdx);
				g_objectTable[spawnedObjIdx].mobj->ejectionSpawnCount = 0;
				break;
			}

			case OBJ_DSTankwlights:
				obj->flightGroupIdx = g_deathStarTankLightsFgIdx;
				break;

			case OBJ_DSBentTubeGray: {
				g_missionFlightGroups[g_deathStarBentTubeGrayFgIdx].fg.missionPoints[XWA_FG_POINT_START_1].x =
					(int16_t)(obj->world_x >> 8);
				g_missionFlightGroups[g_deathStarBentTubeGrayFgIdx].fg.missionPoints[XWA_FG_POINT_START_1].y =
					(int16_t)((-obj->world_y) >> 8);
				g_missionFlightGroups[g_deathStarBentTubeGrayFgIdx].fg.missionPoints[XWA_FG_POINT_START_1].z =
					(int16_t)(obj->world_x >> 8);
				obj->objectType = OBJ_None;
				break;
			}

			case OBJ_DSBentTubeRed:
				obj->flightGroupIdx = g_deathStarBentTubeRedFgIdx;
				break;

			case OBJ_DSTankwPipeRed01:
				obj->flightGroupIdx = g_deathStarTankPipeRedFgIdx;
				break;

			case OBJ_DSTankwPipeBlue01:
				obj->flightGroupIdx = g_deathStarTankPipeBlueFgIdx;
				break;

			case OBJ_DSBentTubeBlue01: {
				g_missionFlightGroups[g_deathStarBentTubeBlueFgIdx].fg.missionPoints[XWA_FG_POINT_START_1].x =
					(int16_t)(obj->world_x >> 8);
				g_missionFlightGroups[g_deathStarBentTubeBlueFgIdx].fg.missionPoints[XWA_FG_POINT_START_1].y =
					(int16_t)((-obj->world_y) >> 8);
				g_missionFlightGroups[g_deathStarBentTubeBlueFgIdx].fg.missionPoints[XWA_FG_POINT_START_1].z =
					(int16_t)(obj->world_x >> 8);
				obj->objectType = OBJ_None;
				break;
			}

			case OBJ_DSReactorCoreRoom:
				g_deathStarReactorCoreRoomObjIdx = (int16_t)def->spawnedObjIdx;
				obj->flightGroupIdx = g_deathStarReactorCoreRoomFgIdx;
				break;

			case OBJ_DSReactorCore: {
				const int spawnedObjIdx = (int16_t)def->spawnedObjIdx;

				g_currentFlightGroupIdx = g_deathStarReactorCoreFgIdx;
				g_spawnGenusId = g_objectTypes[OBJ_DSReactorCore].genusId;
				g_deathStarReactorCoreObjIdx = spawnedObjIdx;
				g_spawnStatus1 = g_missionFlightGroups[g_deathStarReactorCoreFgIdx].fg.status1;
				g_spawnStatus2 = g_missionFlightGroups[g_deathStarReactorCoreFgIdx].fg.status2;
				Mission_InitFlightGroupObjectSlot(OBJ_DSReactorCore, (ObjectIndex)spawnedObjIdx);
				pai_setupcraftcontext(spawnedObjIdx);
				pai_ApplyPendingPlanTargetAndManeuver((unsigned int)spawnedObjIdx);
				g_objectTable[spawnedObjIdx].mobj->ejectionSpawnCount = 0;
				break;
			}

			case OBJ_DSReactorCylinder:
				if (g_useHardware3D) {
					g_deathStarReactorCylinderObjIdx = (int16_t)def->spawnedObjIdx;
					g_objectTable[(int16_t)def->spawnedObjIdx].mobj->nodeSwitchIndex = 0;
				} else {
					g_objectTable[(int16_t)def->spawnedObjIdx].objectType = OBJ_None;
				}
				break;

			case OBJ_DSFocusLens:
				obj->mobj->pCraft->shieldFront = 0;
				obj->mobj->pCraft->shieldRear = 0;
				obj->flightGroupIdx = g_deathStarFocusLensFgIdx;
				obj->objectSignature = 0xffffu;
				if (def->scriptId == 14) {
					g_deathStarPowerSourceLinkedFocusLensObjIdx = (int16_t)def->spawnedObjIdx;
				}
				break;

			default:
				break;
		}
		++def;
	} while (def->objectType != OBJ_None);
}

// FUNCTION: XWA 0x4263F0
int DeathStar_BuildSegmentSets(void) {
	int ordered;
	int segmentSetIdx;
	DeathStarSegmentSet* segmentSet;

	segmentSet = g_deathStarSegmentSets;
	for (segmentSetIdx = 8; segmentSetIdx != 0; --segmentSetIdx, ++segmentSet) {
		uint16_t segmentCount;

		segmentSet->segments = NULL;
		segmentCount = segmentSet->count;
		if (segmentCount != 0) {
			segmentSet->segments = (DeathStarSegmentDef*)Memory_AllocTagged(
				"DSSEGMENT", sizeof(DeathStarSegmentDef) * segmentCount);
		}
	}

	do {
		for (segmentSetIdx = 0; (uint16_t)segmentSetIdx < 8u; ++segmentSetIdx) {
			int randomSign;
			uint16_t segmentIdx;

			if (g_deathStarSegmentSets[segmentSetIdx].segments == NULL) {
				continue;
			}

			for (segmentIdx = 0; segmentIdx < g_deathStarSegmentSets[segmentSetIdx].count; ++segmentIdx) {
				DeathStarSegmentDef* segment;
				const DeathStarSegmentRule* rule;

				{
					int yawDelta;
					int pitchDelta;

					segment = &g_deathStarSegmentSets[segmentSetIdx].segments[segmentIdx];
					if (g_deathStarSegmentSets[segmentSetIdx].fixedSegmentObjectType == OBJ_None) {
						do {
							segment->objectType = (uint16_t)(365 + (uint16_t)GameRand() % 11);
						} while (segment->objectType == g_deathStarLastGeneratedRandomSegmentType);
					} else {
						segment->objectType =
							(uint16_t)g_deathStarSegmentSets[segmentSetIdx].fixedSegmentObjectType;
					}

					segment->flags = 0;
					randomSign = GameRand();
					yawDelta = (GameRand() & 0xffff) % 1024 + 1024;
					if (((randomSign >> 8) & 1) != 0) {
						yawDelta = -yawDelta;
					}
					randomSign = GameRand();
					pitchDelta = (GameRand() & 0xffff) % 1024 + 1024;
					if (((randomSign >> 8) & 1) != 0) {
						pitchDelta = -pitchDelta;
					}
					segment->yaw = (Q16Angle)(g_deathStarSegmentSets[segmentSetIdx].baseYaw + yawDelta);
					segment->pitch = (Q16Angle)(g_deathStarSegmentSets[segmentSetIdx].basePitch + pitchDelta);
					segment->activeSegmentCount = 5;
					segment->worldX = 0;
					segment->worldY = (int)segmentIdx - 1;
					segment->worldZ = 1;
					rule = g_deathStarSegmentSets[segmentSetIdx].rules;
					segment->updateFn = NULL;
				}

				if (rule != NULL && rule->objectType != OBJ_None) {
					for (; rule->objectType != OBJ_None; ++rule) {
						int16_t ruleSegmentIdx;

						ruleSegmentIdx = rule->segmentIdx;
						if (ruleSegmentIdx < 0) {
							ruleSegmentIdx =
								(int16_t)(ruleSegmentIdx + g_deathStarSegmentSets[segmentSetIdx].count);
						}
						if ((int)segmentIdx < ruleSegmentIdx) {
							break;
						}
						if ((int)segmentIdx <= ruleSegmentIdx) {
							goto found_rule;
						}
					}
				}
				rule = NULL;

			found_rule:
				if (rule != NULL) {
					segment = &g_deathStarSegmentSets[segmentSetIdx].segments[segmentIdx];
					if ((rule->flags & DEATH_STAR_SEGMENT_FLAG_REDIRECT_CHILDREN) != 0) {
						DeathStar_ResolveSegmentRedirect(rule, segment);
					}
					segment->flags = rule->flags;
					if ((rule->flags & 0x1u) != 0) {
						segment->objectType = rule->objectType;
					}
					if ((rule->flags & 0x2u) != 0) {
						segment->yaw = rule->yaw;
						segment->pitch = rule->pitch;
					}
					if ((rule->flags & 0x80u) != 0) {
						segment->worldX = rule->attachPointIdx;
						segment->worldY = rule->parentSegmentIdx;
						if (segment->worldY < 0) {
							segment->worldY += g_deathStarSegmentSets[segmentSetIdx].count;
						}
						segment->worldZ = rule->parentPointKind;
					}
					if ((rule->flags & 0x100u) != 0) {
						segment->activeSegmentCount = rule->activeSegmentCount;
					}
					if ((rule->flags & 0x400u) != 0) {
						segment->nextSegmentSet = rule->nextSegmentSet;
						segment->nextSegmentIdx = rule->nextSegmentIdx;
						if (segment->nextSegmentIdx < 0) {
							segment->nextSegmentIdx =
								(int16_t)(segment->nextSegmentIdx +
										  g_deathStarSegmentSets[segment->nextSegmentSet].count);
						}
					}
					segment->updateFn = rule->updateFn;
				}

				if ((g_deathStarSegmentSets[segmentSetIdx].segments[segmentIdx].flags &
					 DEATH_STAR_SEGMENT_FLAG_REDIRECT_CHILDREN) == 0) {
					DeathStarSegmentDef* segment;
					const DeathStarSegmentDef* relativeTo;
					int parentX;
					int parentY;
					int parentZ;
					int attachX;
					int attachY;
					int attachZ;

					segment = &g_deathStarSegmentSets[segmentSetIdx].segments[segmentIdx];
					relativeTo = NULL;
					if ((segment->flags & 0x46u) != 0x46u) {
						relativeTo = &g_deathStarSegmentSets[segmentSetIdx].segments[segment->worldY];
					}

					if ((segment->flags & 0x6u) == 0x6u) {
						segment->pitch = (Q16Angle)(segment->pitch + 0x4000u);
					} else {
						DeathStar_ApplySegmentOrientationFlags(segment, relativeTo);
					}

					if ((segment->flags & 0x46u) == 0x46u) {
						parentX = 0;
						parentY = 0;
						parentZ = 0;
					} else {
						DeathStar_ComputeSegmentPointOffset(relativeTo, (uint16_t)segment->worldZ,
															DEATH_STAR_SEGMENT_POINT_KIND_ATTACH, &parentX,
															&parentY, &parentZ);
						parentX += relativeTo->worldX;
						parentY += relativeTo->worldY;
						parentZ += relativeTo->worldZ;
					}

					DeathStar_ComputeSegmentPointOffset(segment, (uint16_t)segment->worldX,
														DEATH_STAR_SEGMENT_POINT_KIND_ATTACH, &attachX,
														&attachY, &attachZ);
					segment->worldX = parentX - attachX;
					segment->worldY = parentY - attachY;
					segment->worldZ = parentZ - attachZ;
					DeathStar_PopulateRandomSegmentChildren((int16_t)segmentSetIdx, segment);
				}

				g_deathStarLastGeneratedRandomSegmentType =
					g_deathStarSegmentSets[segmentSetIdx].segments[segmentIdx].objectType;
			}
		}

		ordered = DeathStar_AreSegmentSetStartDistancesOrdered();
	} while (!ordered);

	return ordered;
}

// FUNCTION: XWA 0x426800
int DeathStar_AreSegmentSetStartDistancesOrdered(void) {
	DeathStarSegmentDef* segment1;
	DeathStarSegmentDef* segment3;
	DeathStarSegmentDef* segment4;
	int distance1;
	int distance3;
	int distance4;

	segment1 = &g_deathStarSegmentSets[1].segments[g_deathStarSegmentSets[1].count - 5];
	distance1 = collide_roughdistance3d(segment1->worldX, segment1->worldY, segment1->worldZ);

	segment3 = &g_deathStarSegmentSets[3].segments[g_deathStarSegmentSets[3].count - 12];
	distance3 = collide_roughdistance3d(segment3->worldX, segment3->worldY, segment3->worldZ);

	segment4 = &g_deathStarSegmentSets[4].segments[g_deathStarSegmentSets[4].count - 1];
	distance4 = collide_roughdistance3d(segment4->worldX, segment4->worldY, segment4->worldZ);

	return distance1 < distance3 && distance3 < distance4;
}

// FUNCTION: XWA 0x4268C0
void DeathStar_InitMobileObjectForType(uint16_t objectType, unsigned int objIdx) {
	MobileObject* mobj;
	int objectTypeIndex;
	uint16_t modelIndex;
	CraftData* craft;

	mobj = g_objectTable[objIdx].mobj;
	objectTypeIndex = (uint16_t)objectType;

	mobj->state = g_objectTypes[objectTypeIndex].familyId;
	mobj->motionFlags = 0;
	mobj->instanceExtent = g_objectTypes[objectTypeIndex].maxBoundsExtent;
	mobj->simStateTimestamp = 0;
	mobj->prevWorldX = g_objectTable[objIdx].world_x;
	mobj->prevWorldY = g_objectTable[objIdx].world_y;
	mobj->prevWorldZ = g_objectTable[objIdx].world_z;
	mobj->rollImpulseRate = 0;
	mobj->spinRate = 0;
	mobj->spinRateFrac = 0;
	mobj->spinDecelRate = 0;
	mobj->spinAngleQ16 = 0;
	mobj->speed = 0;
	mobj->speedRemainder = 0;
	mobj->damageAmount = g_objectTypes[objectTypeIndex].maxBoundsExtent;
	mobj->iff = 2;
	mobj->team = 2;
	mobj->lifetimeTimer = 0;
	mobj->framesAlive = 0;
	mobj->sourceObjIdx = -1;
	mobj->sourceObjectType = 0;
	mobj->nodeSwitchIndex = 0;
	mobj->ejectionSpawnCount = 0;
	mobj->collisionObjIdx = 0xffff;
	mobj->velocityOverrideActive = 0;
	mobj->moveVectorDirty = 1;
	mobj->orientMatrixDirty = 1;

	modelIndex = g_objectTypes[objectTypeIndex].modelDefIndex;
	if (modelIndex != 0xffffu) {
		craft = mobj->pCraft;
		memset(craft, 0, sizeof(*craft));
		craft->modelDefIndex = (uint16_t)modelIndex;
		craft->leader_obj_idx = -1;
		craft->workingSubsystems = 0x03ffu;
		craft->aiFlight.maxSpeedCache = g_modelDefs[(uint16_t)modelIndex].maxSpeed;
		craft->hullMax = g_modelDefs[(uint16_t)modelIndex].hullStrength;
		craft->systemDamageHullThreshold = g_modelDefs[(uint16_t)modelIndex].systemDamageHullThreshold;
		craft->shieldFront = 2 * g_modelDefs[(uint16_t)modelIndex].shieldStrength;
		memset(craft->componentHp, 0xff, sizeof(craft->componentHp));
		craft->aiController.pendingPlanId = 0;
		craft->aiController.currentPlanId = 0;
		craft->engineOutputScale = 0xffffu;
		craft->craftState = CRAFT_STATE_NORMAL;
		craft->carrierObjIdx = 0xffffu;
		craft->carriedObjectIndex = 0xffffu;
		craft->aiController.targetComponent = 0xffffu;
		craft->lastReleasedObjectIdx = 0xffffu;
		craft->linkedPrevObjectIdx = 0xffffu;
		craft->nextLinkObjectIdx = 0xffffu;
		craft->aiFlight.impactObjIdx = 0xffffu;
		craft->aiController.escortTargetFG = -1;
		collide_ResetObjectProximityForSlot((uint16_t)objIdx);
	}
}

// FUNCTION: XWA 0x426A90
DeathStarSegmentDef* DeathStar_ResolveSegmentRedirect(const DeathStarSegmentRule* rule,
													  DeathStarSegmentDef* outDef) {
	const DeathStarSegmentRule* currentRule;
	DeathStarSegmentDef* resolvedSegment;
	uint16_t resolvedSegmentSet;
	int16_t resolvedSegmentIdx;
	int resolved;

	currentRule = rule;
	resolved = 0;
	do {
		resolvedSegmentIdx = currentRule->redirectSegmentIdx;
		resolvedSegmentSet = currentRule->redirectSegmentSet;
		if (resolvedSegmentIdx < 0) {
			resolvedSegmentIdx =
				(int16_t)(resolvedSegmentIdx + g_deathStarSegmentSets[(int16_t)resolvedSegmentSet].count);
		}

		resolvedSegment = &g_deathStarSegmentSets[(int16_t)resolvedSegmentSet].segments[resolvedSegmentIdx];
		if ((resolvedSegment->flags & 0x200u) != 0) {
			currentRule = g_deathStarSegmentSets[resolvedSegmentSet].rules;
			if (currentRule != 0) {
				if (currentRule->objectType != 0) {
					int resolvedSegmentNumber;

					resolvedSegmentNumber = (uint16_t)resolvedSegmentIdx;
					for (;;) {
						int16_t candidateSegmentIdx;

						candidateSegmentIdx = currentRule->segmentIdx;
						if (candidateSegmentIdx < 0) {
							candidateSegmentIdx = (int16_t)(candidateSegmentIdx +
															g_deathStarSegmentSets[resolvedSegmentSet].count);
						}
						if (resolvedSegmentNumber < candidateSegmentIdx) {
							currentRule = 0;
							break;
						}
						if (resolvedSegmentNumber <= candidateSegmentIdx) {
							break;
						}
						++currentRule;
						if (currentRule->objectType == 0) {
							currentRule = 0;
							break;
						}
					}
				} else {
					currentRule = 0;
				}
			}
		} else {
			resolved = 1;
		}
	} while ((int16_t)resolved == 0);

	*outDef = *resolvedSegment;
	outDef->flags = rule->flags;
	outDef->childObjects[0].objectType = (uint16_t)resolvedSegmentSet;
	outDef->childObjects[0].angleByteOffsets = (uint16_t)resolvedSegmentIdx;
	return outDef;
}

// FUNCTION: XWA 0x426B80
void DeathStar_ApplySegmentOrientationFlags(DeathStarSegmentDef* segment,
											const DeathStarSegmentDef* relativeTo) {
	uint32_t flags;
	Q16Angle yaw;
	Q16Angle pitch;

	flags = segment->flags;
	yaw = relativeTo->yaw;
	pitch = relativeTo->pitch;
	if ((flags & 0x8u) != 0) {
		yaw = (Q16Angle)(yaw + 0x8000u);
		pitch = (Q16Angle)(0x8000u - pitch);
	}

	segment->yaw = (Q16Angle)(segment->yaw + yaw);
	segment->pitch = (Q16Angle)(segment->pitch + pitch);

	if ((flags & 0x10u) != 0) {
		pitch = (Q16Angle)(relativeTo->pitch - 0x4000u);
		if (pitch < 0x1000u || pitch > 0xf000u) {
			pitch = 0;
		} else if (pitch < 0x8000u) {
			pitch = (Q16Angle)(pitch - 0x1000u);
		} else {
			pitch = (Q16Angle)(pitch + 0x1000u);
		}
		segment->pitch = (Q16Angle)(pitch + 0x4000u);
	}

	if ((flags & 0x20u) != 0) {
		if (yaw < 0x0800u || yaw > 0xf800u) {
			yaw = 0;
		} else if (yaw < 0x8000u) {
			yaw = (Q16Angle)(yaw - 0x0800u);
		} else {
			yaw = (Q16Angle)(yaw + 0x0800u);
		}
		segment->yaw = yaw;
	}
}

// FUNCTION: XWA 0x426C30
void DeathStar_ComputeSegmentPointOffset(const DeathStarSegmentDef* segmentDef, uint16_t pointIdx,
										 int pointKind, int* outX, int* outY, int* outZ) {
	const DeathStarObjectPointTable* pointTable;
	const DeathStarSegmentLocalPoint* point;
	ObjectRecord objRecord;

	pointTable = &g_deathStarObjectPointTables[segmentDef->objectType - OBJ_DSReactorCore];
	point = 0;
	switch (pointKind) {
		case DEATH_STAR_SEGMENT_POINT_KIND_SPAWN:
			if (pointIdx < pointTable->spawnPointCount) {
				point = &pointTable->spawnPoints[pointIdx];
			}
			break;

		case DEATH_STAR_SEGMENT_POINT_KIND_ATTACH:
			if (pointIdx < pointTable->attachPointCount) {
				point = &pointTable->attachPoints[pointIdx];
			}
			break;
	}

	if (point == 0) {
		*outZ = 0;
		*outY = 0;
		*outX = 0;
		return;
	}

	objRecord.yaw = segmentDef->yaw;
	objRecord.pitch = segmentDef->pitch;
	objRecord.roll = 0;
	objRecord.angleD = 0;
	objRecord.mobj = 0;

	pai_RotateLocalVectorToWorldScratchMaybeStatic(&objRecord, point->side, point->up, point->forward);
	*outX = g_rotatedX;
	*outY = g_rotatedY;
	*outZ = g_rotatedZ;
}

// FUNCTION: XWA 0x426D20
void DeathStar_PopulateRandomSegmentChildren(int16_t segmentSetIdx, DeathStarSegmentDef* segment) {
	const DeathStarObjectPointTable* pointTable;
	uint16_t childSlotLimit;

	memset(segment->childObjects, 0, sizeof(segment->childObjects));

	switch (segment->objectType) {
		case OBJ_DSReactorCore:
		case OBJ_DSReactorCoreRoom:
		case OBJ_DS3rdRoom:
			return;

		case OBJ_DSAngleTube:
			if (segmentSetIdx == 7) {
				return;
			}
			break;

		default:
			break;
	}

	pointTable = &g_deathStarObjectPointTables[segment->objectType - OBJ_DSReactorCore];
	childSlotLimit = pointTable->spawnPointCount;
	childSlotLimit = childSlotLimit >= g_deathStarRandomChildObjectLimit ? g_deathStarRandomChildObjectLimit
																		 : childSlotLimit;
	while (childSlotLimit-- != 0) {
		uint16_t emptySlotOrdinal;
		uint16_t childSlot;

		emptySlotOrdinal = (uint16_t)((int)(uint16_t)GameRand() % (int)((uint16_t)childSlotLimit + 1u));
		childSlot = 0;
		while (childSlot < 10) {
			if (!segment->childObjects[childSlot].objectType) {
				if (!emptySlotOrdinal) {
					segment->childObjects[childSlot].objectType =
						(uint16_t)(OBJ_DSTankwlights + ((int)(uint16_t)GameRand() % 21));
					segment->childObjects[childSlot].objectIdx = 0xffffu;
					if (pointTable->spawnPoints[childSlot].up > 0) {
						segment->childObjects[childSlot].angleByteOffsets = 0x0080u;
					}
					break;
				}
				--emptySlotOrdinal;
			}
			++childSlot;
		}
	}
}

// FUNCTION: XWA 0x426E50
void DeathStar_LoadActiveSegments(void) {
	uint16_t segmentSlotIdx;

	g_deathStarActiveSegmentCount = 0;
	DeathStar_ResizeActiveSegmentSlots(5);

	segmentSlotIdx = 0;
	if (g_deathStarActiveSegmentCount > segmentSlotIdx) {
		do {
			DeathStarSegmentDef* segment;
			DeathStarChildObjectRef* childObjects;
			int objectIdx;
			uint16_t childIdx;

			segment = &g_deathStarSegmentSets[g_deathStarSegmentSetIdx].segments[segmentSlotIdx];
			objectIdx = g_deathStarActiveSegmentObjIdx[segmentSlotIdx];
			g_objectTable[objectIdx].objectType = (ObjectTypeId)segment->objectType;
			g_objectTable[objectIdx].world_x = segment->worldX;
			g_objectTable[objectIdx].world_y = segment->worldY;
			g_objectTable[objectIdx].world_z = segment->worldZ;
			g_objectTable[objectIdx].yaw = segment->yaw;
			g_objectTable[objectIdx].pitch = segment->pitch;

			childObjects = segment->childObjects;
			if ((segment->flags & DEATH_STAR_SEGMENT_FLAG_REDIRECT_CHILDREN) != 0) {
				uint16_t redirectedSegmentSetIdx;
				uint16_t redirectedSegmentIdx;

				redirectedSegmentSetIdx = childObjects->objectType;
				redirectedSegmentIdx = childObjects->angleByteOffsets;
				childObjects = g_deathStarSegmentSets[redirectedSegmentSetIdx]
								   .segments[redirectedSegmentIdx]
								   .childObjects;
			}

			for (childIdx = 0; childIdx < 10u; ++childIdx) {
				if (childObjects->objectType != OBJ_None) {
					DeathStar_SpawnSegmentChildObject(childObjects, childIdx, segment);
				}
			}

			g_deathStarActiveSegmentIdx[segmentSlotIdx] = segmentSlotIdx;
			++segmentSlotIdx;
		} while (segmentSlotIdx < g_deathStarActiveSegmentCount);
	}

	{
		uint16_t activeCount;
		uint16_t slotIdx;

		activeCount = g_deathStarActiveSegmentCount;
		for (slotIdx = activeCount - 2; slotIdx != 0; --slotIdx) {
			DeathStar_PreloadSegmentObjectTextures(&g_objectTable[g_deathStarActiveSegmentObjIdx[slotIdx]], 0,
												   4);
		}
	}
}

// FUNCTION: XWA 0x426FB0
void DeathStar_ResizeActiveSegmentSlots(uint16_t activeSegmentCount) {
	if (activeSegmentCount < (uint16_t)g_deathStarActiveSegmentCount) {
		uint16_t slotIdx;

		slotIdx = activeSegmentCount;
		do {
			g_objectTable[g_deathStarActiveSegmentObjIdx[slotIdx]].objectType = OBJ_None;
			++slotIdx;
		} while (slotIdx < (uint16_t)g_deathStarActiveSegmentCount);
	}

	if (activeSegmentCount > (uint16_t)g_deathStarActiveSegmentCount) {
		uint16_t slotIdx;

		slotIdx = (uint16_t)g_deathStarActiveSegmentCount;
		while (slotIdx < activeSegmentCount) {
			uint16_t objectIdx;
			int byteIdx;

			objectIdx = Object_FindFreeMissionSlot();
			g_deathStarActiveSegmentObjIdx[slotIdx] = objectIdx;
			g_objectTable[objectIdx].objectType = OBJ_DSTriRoomEntrance;
			g_objectTable[objectIdx].flightGroupIdx = g_deathStarActiveSegmentPlaceholderFgIdx;
			g_objectTable[objectIdx].genusId = GENUS_DeathStarTunnelSegment;
			g_objectTable[objectIdx].regionIdx = 0;
			g_objectTable[objectIdx].roll = 0;
			g_objectTable[objectIdx].angleD = 0;
			g_objectTable[objectIdx].typeSpecificWord = 0;
			for (byteIdx = 0; byteIdx < 2; ++byteIdx) {
				g_objectTable[objectIdx].typeSpecificByte[byteIdx] = 0;
			}
			g_objectTable[objectIdx].playerOwnerIdx = -1;
			g_objectTable[objectIdx].mobj = 0;
			++slotIdx;
		}
	}

	g_deathStarActiveSegmentCount = activeSegmentCount;
}

// FUNCTION: XWA 0x4270D0
void DeathStar_UpdateActiveSegmentWindow(int16_t centerSegmentIdx) {
	int16_t startSegmentIdx;
	uint16_t slotIdx;

	startSegmentIdx = centerSegmentIdx - (g_deathStarActiveSegmentCount >> 1);
	if (g_deathStarSegmentSetIdx == 1 && centerSegmentIdx == g_deathStarSegmentSets[1].count - 7) {
		startSegmentIdx = centerSegmentIdx - 2;
	}
	if (startSegmentIdx < 0) {
		startSegmentIdx = 0;
	}
	if (startSegmentIdx >
		g_deathStarSegmentSets[g_deathStarSegmentSetIdx].count - g_deathStarActiveSegmentCount) {
		startSegmentIdx =
			g_deathStarSegmentSets[g_deathStarSegmentSetIdx].count - g_deathStarActiveSegmentCount;
	}

	for (slotIdx = 0; slotIdx < g_deathStarActiveSegmentCount; ++slotIdx) {
		const DeathStarSegmentDef* segment;
		int objectIdx;

		segment = &g_deathStarSegmentSets[g_deathStarSegmentSetIdx].segments[startSegmentIdx + slotIdx];
		objectIdx = g_deathStarActiveSegmentObjIdx[slotIdx];

		g_objectTable[objectIdx].objectType = (ObjectTypeId)segment->objectType;
		g_objectTable[objectIdx].world_x = segment->worldX;
		g_objectTable[objectIdx].world_y = segment->worldY;
		g_objectTable[objectIdx].world_z = segment->worldZ;
		g_objectTable[objectIdx].yaw = segment->yaw;
		g_objectTable[objectIdx].pitch = segment->pitch;
		g_deathStarActiveSegmentIdx[slotIdx] = startSegmentIdx + slotIdx;
	}
}

// FUNCTION: XWA 0x4271F0
void DeathStar_RebuildSegmentChildObjects(uint16_t* oldActiveSegmentIdx, uint16_t oldSegmentSetIdx,
										  uint16_t oldActiveSegmentCount) {
	uint16_t activeSlotIdx;

	if (oldActiveSegmentCount > 0) {
		int oldSetIdx;
		uint16_t* oldSegmentIdx;
		int oldSlotsRemaining;

		oldSetIdx = oldSegmentSetIdx;
		oldSegmentIdx = oldActiveSegmentIdx;
		oldSlotsRemaining = oldActiveSegmentCount;
		do {
			uint16_t stillActive;

			stillActive = 0;
			if (oldSetIdx == g_deathStarSegmentSetIdx) {
				uint16_t activeSegmentCount;
				uint16_t scanIdx;

				activeSegmentCount = (uint16_t)g_deathStarActiveSegmentCount;
				for (scanIdx = 0; scanIdx < activeSegmentCount; ++scanIdx) {
					if (*oldSegmentIdx == g_deathStarActiveSegmentIdx[scanIdx]) {
						stillActive = 1;
						break;
					}
				}
			}

			if (!stillActive) {
				DeathStarSegmentDef* segment;
				DeathStarChildObjectRef* childObjects;
				uint16_t childIdx;

				segment = &g_deathStarSegmentSets[oldSetIdx].segments[*oldSegmentIdx];
				childObjects = segment->childObjects;
				if ((segment->flags & DEATH_STAR_SEGMENT_FLAG_REDIRECT_CHILDREN) != 0) {
					uint16_t redirectedSegmentSetIdx;
					uint16_t redirectedSegmentIdx;

					redirectedSegmentSetIdx = childObjects[0].objectType;
					redirectedSegmentIdx = childObjects[0].angleByteOffsets;
					childObjects = g_deathStarSegmentSets[redirectedSegmentSetIdx]
									   .segments[redirectedSegmentIdx]
									   .childObjects;
				}

				for (childIdx = 0; childIdx < 10u; ++childIdx) {
					DeathStarChildObjectRef* child;

					child = &childObjects[childIdx];
					if (child->objectType != OBJ_None && child->objectIdx != 0xffffu) {
						g_objectTable[child->objectIdx].objectType = OBJ_None;
						child->objectIdx = 0xffffu;
					}
				}
			}
			++oldSegmentIdx;
			--oldSlotsRemaining;
		} while (oldSlotsRemaining != 0);
	}

	for (activeSlotIdx = 0; activeSlotIdx < (uint16_t)g_deathStarActiveSegmentCount; ++activeSlotIdx) {
		uint16_t alreadyActive;

		alreadyActive = 0;
		if (oldSegmentSetIdx == g_deathStarSegmentSetIdx) {
			uint16_t scanIdx;

			for (scanIdx = 0; scanIdx < oldActiveSegmentCount; ++scanIdx) {
				if (g_deathStarActiveSegmentIdx[activeSlotIdx] == oldActiveSegmentIdx[scanIdx]) {
					alreadyActive = 1;
					break;
				}
			}
		}

		if (!alreadyActive) {
			DeathStarSegmentDef* segment;
			DeathStarChildObjectRef* childObjects;
			int segmentSetIdx;
			uint16_t childIdx;

			segmentSetIdx = g_deathStarSegmentSetIdx;
			segment =
				&g_deathStarSegmentSets[segmentSetIdx].segments[g_deathStarActiveSegmentIdx[activeSlotIdx]];
			childObjects = segment->childObjects;
			if ((segment->flags & DEATH_STAR_SEGMENT_FLAG_REDIRECT_CHILDREN) != 0) {
				uint16_t redirectedSegmentSetIdx;
				uint16_t redirectedSegmentIdx;

				redirectedSegmentSetIdx = childObjects[0].objectType;
				redirectedSegmentIdx = childObjects[0].angleByteOffsets;
				childObjects = g_deathStarSegmentSets[redirectedSegmentSetIdx]
								   .segments[redirectedSegmentIdx]
								   .childObjects;
			}

			for (childIdx = 0; childIdx < 10u; ++childIdx) {
				if (childObjects[childIdx].objectType != OBJ_None) {
					DeathStar_SpawnSegmentChildObject(childObjects, childIdx, segment);
				}
			}
		}
	}
}

// FUNCTION: XWA 0x427410
void DeathStar_SpawnSegmentChildObject(DeathStarChildObjectRef* childList, uint16_t childIdx,
									   DeathStarSegmentDef* parentSegment) {
	DeathStarChildObjectRef* child;
	int objectIdx;

	objectIdx = Object_FindFreeMissionSlot();
	child = &childList[childIdx];
	child->objectIdx = objectIdx;
	if (objectIdx != 0xffffu) {
		ObjectRecord* object;
		int byteIdx;
		int offsetX;
		int offsetY;
		int offsetZ;

		object = &g_objectTable[objectIdx];
		object->flightGroupIdx = g_deathStarGeneratedObjectFgIdx;
		object->regionIdx = 0;
		object->roll = 0;
		object->angleD = 0;
		object->typeSpecificWord = g_deathStarSegmentChildInitialHitCount;
		for (byteIdx = 0; byteIdx < 2; ++byteIdx) {
			object->typeSpecificByte[byteIdx] = 0;
		}
		object->playerOwnerIdx = -1;
		object->mobj = 0;

		object->objectSignature = g_nextObjectSignature;
		++g_nextObjectSignature;
		if (g_nextObjectSignature == 0) {
			g_nextObjectSignature = 2;
		}
		child->objectSignature = object->objectSignature;

		object->objectType = (ObjectTypeId)child->objectType;
		object->genusId = (ModelGenusId)g_objectTypes[(uint16_t)object->objectType].genusId;
		object->yaw = parentSegment->yaw;
		object->pitch = parentSegment->pitch;
		object->yaw = (Q16Angle)(object->yaw + (child->angleByteOffsets & 0xff00u));
		object->pitch = (Q16Angle)(object->pitch + ((child->angleByteOffsets & 0x00ffu) << 8));

		DeathStar_ComputeSegmentPointOffset(parentSegment, childIdx, DEATH_STAR_SEGMENT_POINT_KIND_SPAWN,
											&offsetX, &offsetY, &offsetZ);
		object->world_x = parentSegment->worldX + offsetX;
		object->world_y = parentSegment->worldY + offsetY;
		object->world_z = parentSegment->worldZ + offsetZ;

		if ((uint16_t)object->objectType >= OBJ_DSReactorCore &&
			(uint16_t)object->objectType < OBJ_ChuteMouth) {
			DeathStarSegmentDef childSegment;

			childSegment.objectType = (uint16_t)object->objectType;
			childSegment.yaw = object->yaw;
			childSegment.pitch = object->pitch;
			DeathStar_ComputeSegmentPointOffset(&childSegment, 0, DEATH_STAR_SEGMENT_POINT_KIND_SPAWN,
												&offsetX, &offsetY, &offsetZ);
			object->world_x -= offsetX;
			object->world_y -= offsetY;
			object->world_z -= offsetZ;
		}
	}
}

// FUNCTION: XWA 0x4275B0
void DeathStar_UpdateFollowChainSlot(int followSlotIdx) {
	DeathStarFollowChainSlot* slot;
	ObjectRecord* object;
	CraftData* craft;
	int targetObjIdx;
	int leaderObjIdx;

	slot = &g_deathStarFollowChainSlots[followSlotIdx];
	leaderObjIdx = g_deathStarFollowLeaderObjIdx;
	object = &g_objectTable[slot->objectIdx];
	craft = object->mobj->pCraft;

	if (followSlotIdx != 0) {
		targetObjIdx = g_deathStarFollowChainSlots[followSlotIdx - 1].objectIdx;
	} else {
		targetObjIdx = leaderObjIdx;
	}

	slot->desiredSpacing = g_deathStarFollowBaseDesiredSpacing;
	slot->desiredSpacing =
		g_deathStarFollowBaseDesiredSpacing -
		(int)((float)(g_objectTypes[object->objectType].maxBoundsExtent +
					  g_objectTypes[g_objectTable[targetObjIdx].objectType].maxBoundsExtent) *
			  -0.04f);
	if (targetObjIdx != leaderObjIdx) {
		slot->desiredSpacing += g_deathStarFollowChainSlots[followSlotIdx - 1].desiredSpacing;
	}

	if (object->mobj->team != g_objectTable[targetObjIdx].mobj->team) {
		craft->aiController.targetObjIdx = (uint16_t)targetObjIdx;
		craft->aiController.aiPlanState = 2000;
		slot->desiredSpacing += 50;
	} else {
		craft->aiController.targetObjIdx = 0xffffu;
	}
}

// FUNCTION: XWA 0x4276C0
void DeathStar_RefreshFollowOverrideCandidates(void) {
	ObjectRecord* objectTable;
	unsigned int objectIdx;
	int followSlotIdx;

	if (g_deathStarFollowRefreshPending == 0) {
		return;
	}

	objectTable = g_objectTable;
	for (followSlotIdx = 0; followSlotIdx < 10; ++followSlotIdx) {
		DeathStarFollowChainSlot* slot = &g_deathStarFollowChainSlots[followSlotIdx];

		if (slot->objectIdx != 0xffff && objectTable[slot->objectIdx].objectType != OBJ_None) {
			slot->refreshTimer = slot->pathDistance;
		}
	}

	objectIdx = g_activeRegionObjectSlotStart;
	if (objectIdx < g_activeRegionCraftObjectSlotEnd) {
		do {
			ObjectRecord* object;

			object = &objectTable[objectIdx];
			if (object->objectType != OBJ_None && objectIdx != (unsigned int)g_deathStarFollowLeaderObjIdx &&
				(object->genusId == GENUS_Fighter || object->genusId == GENUS_Transport)) {
				int followSlotIdx;

				for (followSlotIdx = 0; followSlotIdx < 10; ++followSlotIdx) {
					if (objectIdx == (unsigned int)g_deathStarFollowChainSlots[followSlotIdx].objectIdx) {
						break;
					}
				}

				if (followSlotIdx == 10) {
					paiman_RefreshDeathStarPlayerFollow((int)objectIdx, g_localPlayer);
					objectTable = g_objectTable;
				}
			}
			++objectIdx;
		} while (objectIdx < g_activeRegionCraftObjectSlotEnd);
	}

	g_deathStarFollowRefreshPending = 0;
}

// FUNCTION: XWA 0x427790
void DeathStar_RemoveFollowChainSlot(int followSlotIdx) {
	DeathStarFollowChainSlot* slot;

	slot = &g_deathStarFollowChainSlots[followSlotIdx];
	g_objectTable[slot->objectIdx].mobj->speed = 80;

	if (followSlotIdx < 9) {
		int refreshSlotIdx;

#ifdef XWA_MODERN
		memmove(slot, slot + 1, (size_t)(9 - followSlotIdx) * sizeof(*slot));
#else
		memcpy(slot, &g_deathStarFollowChainSlots[followSlotIdx + 1],
			   (size_t)(9 - followSlotIdx) * sizeof(*slot));
#endif
		refreshSlotIdx = followSlotIdx;
		while (refreshSlotIdx < 9) {
			if (g_deathStarFollowChainSlots[refreshSlotIdx].objectIdx != 0xffff &&
				g_objectTable[g_deathStarFollowChainSlots[refreshSlotIdx].objectIdx].objectType != OBJ_None) {
				DeathStar_UpdateFollowChainSlot(refreshSlotIdx);
			}
			++refreshSlotIdx;
		}
	}

	g_deathStarFollowChainSlots[9].objectIdx = 0xffff;
}

// FUNCTION: XWA 0x427840
char DeathStar_InterpolateFollowCraftOnPath(int objectIdx, int sampleIdxA, int sampleIdxB,
											unsigned int ticksIntoSample, DeathStarFollowChainSlot* slot) {
	ObjectRecord* object;
	MobileObject* mobj;
	const DeathStarPathSample* sampleA;
	const DeathStarPathSample* sampleB;
	double fraction;

	object = &g_objectTable[objectIdx];
	sampleA = &g_deathStarPathHistory.samples[sampleIdxA];
	sampleB = &g_deathStarPathHistory.samples[sampleIdxB];

	object->world_x = sampleA->worldX;
	object->world_y = sampleA->worldY;
	object->world_z = sampleA->worldZ;
	object->yaw = sampleA->yaw;
	object->pitch = sampleA->pitch;
	object->roll = sampleA->roll;

	fraction = (double)ticksIntoSample / (double)(unsigned int)sampleB->elapsedTicksSincePrev;

	object->world_x += (int)((double)(sampleB->worldX - sampleA->worldX) * fraction);
	object->world_y += (int)((double)(sampleB->worldY - sampleA->worldY) * fraction);
	object->world_z += (int)((double)(sampleB->worldZ - sampleA->worldZ) * fraction);

	mobj = object->mobj;
	mobj->speed = 0;

	slot->reserved06 = (uint16_t)(int)((double)-(sampleA->tacticalIndex - sampleB->tacticalIndex) * fraction);
	{
		int16_t angleDelta = (int16_t)(sampleB->yaw - sampleA->yaw);
		double signedAngleDelta;

		if (angleDelta < 0) {
			signedAngleDelta = -(double)-angleDelta;
		} else {
			signedAngleDelta = (double)angleDelta;
		}
		object->yaw = (Q16Angle)(object->yaw + (int)(signedAngleDelta * fraction));
	}
	{
		int16_t angleDelta = (int16_t)(sampleB->pitch - sampleA->pitch);
		double signedAngleDelta;

		if (angleDelta < 0) {
			signedAngleDelta = -(double)-angleDelta;
		} else {
			signedAngleDelta = (double)angleDelta;
		}
		object->pitch = (Q16Angle)(object->pitch + (int)(signedAngleDelta * fraction));
	}
	{
		int16_t angleDelta = (int16_t)(sampleB->roll - sampleA->roll);
		double signedAngleDelta;

		if (angleDelta < 0) {
			signedAngleDelta = -(double)-angleDelta;
		} else {
			signedAngleDelta = (double)angleDelta;
		}
		object->roll = (Q16Angle)(object->roll + (int)(signedAngleDelta * fraction));
	}

	object->mobj->orientMatrixDirty = 1;
	object->mobj->moveVectorDirty = 1;
	return 1;
}

// FUNCTION: XWA 0x427A10
void DeathStar_AddFollowChainSlot(int objectIdx) {
	int followSlotIdx;
	int pathDistance;
	int sampleIdx;
	DeathStarFollowChainSlot* slot;

	followSlotIdx = 0;
	slot = g_deathStarFollowChainSlots;
	for (; (intptr_t)slot < (intptr_t)&g_deathStarFollowChainSlots[10]; ++followSlotIdx) {
		if (slot->objectIdx == 0xffff) {
			slot->objectIdx = objectIdx;
			slot->objectSignature = g_objectTable[objectIdx].objectSignature;
			pathDistance = g_deathStarTunnelTimer - g_deathStarPathHistory.sampleLastTime;

			for (sampleIdx = 0; sampleIdx < 30; ++sampleIdx) {
				if (sampleIdx != g_deathStarPathHistory.sampleWriteIdx) {
					pathDistance += g_deathStarPathHistory.samples[sampleIdx].elapsedTicksSincePrev;
				}
			}

			slot->pathDistance = pathDistance;
			DeathStar_UpdateFollowChainSlot(followSlotIdx);
			slot->refreshTimer = 0;
			return;
		}
		++slot;
	}
}

// FUNCTION: XWA 0x427A90
void DeathStar_PositionPlayerAndFollowersAtStart(void) {
	ObjectRecord* playerObj;
	unsigned int objectIdx;
	int followerYOffset;

	g_deathStarEntranceProximityArmed = 0;

	playerObj = &g_objectTable[g_deathStarPlayerObjIdx];

	playerObj->mobj->pCraft->throttleSpeed = 0xffffu;
	playerObj->mobj->speed =
		(uint16_t)((double)(uint16_t)playerObj->mobj->pCraft->aiFlight.maxSpeedCache * 3.3);

	g_deathStarEntranceTransitionState = 0;
	g_deathStarEntranceTransitionTimer = 1;

	playerObj->yaw = 0;
	playerObj->world_y -= 35000;
	playerObj->pitch = 0x4000u;
	playerObj->roll = 0x1000u;
	playerObj->mobj->pCraft->craftState = CRAFT_STATE_DEATH_STAR_GUIDED;

	followerYOffset = 0;
	objectIdx = g_activeRegionObjectSlotStart;
	if (objectIdx < g_activeRegionCraftObjectSlotEnd) {
		do {
			if (g_objectTable[objectIdx].objectType != OBJ_None &&
				objectIdx != (unsigned int)g_deathStarFollowLeaderObjIdx &&
				(g_objectTable[objectIdx].genusId == GENUS_Fighter ||
				 g_objectTable[objectIdx].genusId == GENUS_Transport)) {
				followerYOffset += 3000;
				g_objectTable[objectIdx].world_x = g_objectTable[g_deathStarPlayerObjIdx].world_x;
				g_objectTable[objectIdx].world_y =
					g_objectTable[g_deathStarPlayerObjIdx].world_y - followerYOffset;
				g_objectTable[objectIdx].world_z = g_objectTable[g_deathStarPlayerObjIdx].world_z;
				g_objectTable[objectIdx].yaw = 0;
				g_objectTable[objectIdx].pitch = 0x4000u;
				g_objectTable[objectIdx].roll = 0x1000u;
			}
			++objectIdx;
		} while (objectIdx < g_activeRegionCraftObjectSlotEnd);
	}
}

// FUNCTION: XWA 0x427C10
void DeathStar_InitAccelChamberState(void) {
	int meshIdx;
	int accEndCount;
	int spawnIntervalReduction;
	int secondEndY;
	int secondEndZ;
	int thirdEndY;
	int thirdEndZ;

	meshIdx = 0;
	g_deathStarContainerCollisionLightTimer = 0;
	g_deathStarAccelChamberLightTimer = 0;
	g_deathStarAccelChamberLastContainerSpawnTime = 0;
	g_deathStarAccelChamberContainersCleared = 1;
	secondEndY = secondEndZ = thirdEndY = thirdEndZ = 0;
	spawnIntervalReduction = 5 * (int)g_flightDifficulty;
	g_deathStarAccelChamberContainerSpawnInterval = 1200 - 40 * spawnIntervalReduction;
	accEndCount = 0;
	g_deathStarAccelChamberPitchOffset = 0;
	{
		uint16_t meshCount;

		meshCount = (uint16_t)ModelMesh_GetCount(OBJ_DSAccelChamber);
		if (meshCount > 0u) {
			int meshCountRemaining;

			meshCountRemaining = meshCount;
			do {
				uint16_t hardpointCount;

				hardpointCount = (uint16_t)ModelMesh_CountHardpoints(OBJ_DSAccelChamber, meshIdx);
				if (hardpointCount != 0 && hardpointCount > 0u) {
					int hardpointCountRemaining;
					int hardpointIdx;
					OptHardpointType hardpointType;
					int hardpointX;
					int hardpointY;
					int hardpointZ;

					hardpointIdx = 0;
					hardpointCountRemaining = hardpointCount;
					do {
						ModelMesh_GetHardpoint(OBJ_DSAccelChamber, meshIdx, hardpointIdx, &hardpointType,
											   &hardpointX, &hardpointY, &hardpointZ);
						if (hardpointType == OPT_HARDPOINT_AccEnd) {
							if (accEndCount == 2) {
								secondEndY = hardpointY;
								secondEndZ = hardpointZ;
							}
							if (accEndCount == 3) {
								thirdEndY = hardpointY;
								thirdEndZ = hardpointZ;
							}
							++accEndCount;
						}
						++hardpointIdx;
					} while (--hardpointCountRemaining != 0);
				}
				++meshIdx;
			} while (--meshCountRemaining != 0);
		}
	}

	if (accEndCount != 0) {
		g_deathStarAccelChamberPitchOffset -= trig2_arctan(thirdEndZ - secondEndZ, thirdEndY - secondEndY);
	}
}

// FUNCTION: XWA 0x427D40
void DeathStar_InitZeroGStormtrooperWaypoints(void) {
	enum {
		DEATH_STAR_ZERO_G_SEGMENT_SET = 3,
		DEATH_STAR_ZERO_G_ORDER_SLOT = 0,
	};

	DeathStarSegmentDef* segment;
	uint16_t segmentIdx;
	uint16_t flightGroupIdx;
	int offsetX;
	int offsetY;
	int offsetZ;
	XwaWaypoint* waypoint;

	segment = NULL;
	for (segmentIdx = 0; segmentIdx < g_deathStarSegmentSets[DEATH_STAR_ZERO_G_SEGMENT_SET].count;
		 ++segmentIdx) {
		segment = &g_deathStarSegmentSets[DEATH_STAR_ZERO_G_SEGMENT_SET].segments[segmentIdx];
		if (segment->objectType == OBJ_DS3rdRoom) {
			break;
		}
	}

	if (segment == NULL) {
		return;
	}

	for (flightGroupIdx = 0; flightGroupIdx < (int16_t)g_missionHeader.numFlightGroups; ++flightGroupIdx) {
		if (g_objectTypeTables.craftTypeToObjectType[g_missionFlightGroups[flightGroupIdx].fg.craftType] ==
			OBJ_ZeroGStormtrooper) {
			DeathStar_ComputeSegmentPointOffset(segment, 0, DEATH_STAR_SEGMENT_POINT_KIND_SPAWN, &offsetX,
												&offsetY, &offsetZ);
			waypoint =
				&g_missionFlightGroups[flightGroupIdx].fg.orders[DEATH_STAR_ZERO_G_ORDER_SLOT].waypoints[0];
			waypoint->x = (int16_t)((segment->worldX + offsetX) >> 8);
			waypoint->y = (int16_t)(-(segment->worldY + offsetY) >> 8);
			waypoint->z = (int16_t)((segment->worldZ + offsetZ) >> 8);

			DeathStar_ComputeSegmentPointOffset(segment, 1, DEATH_STAR_SEGMENT_POINT_KIND_SPAWN, &offsetX,
												&offsetY, &offsetZ);
			waypoint =
				&g_missionFlightGroups[flightGroupIdx].fg.orders[DEATH_STAR_ZERO_G_ORDER_SLOT].waypoints[1];
			waypoint->x = (int16_t)((segment->worldX + offsetX) >> 8);
			waypoint->y = (int16_t)(-(segment->worldY + offsetY) >> 8);
			waypoint->z = (int16_t)((segment->worldZ + offsetZ) >> 8);
		}
	}

	segment->objectType = OBJ_DSAccelTube;
	segment->worldZ = 0;
	segment->worldY = 0;
	segment->worldX = 0;
	g_objectTypes[OBJ_DSTripodGun].flags &= (uint16_t)~0x0003u;
	g_deathStarTripodGunsActivated = 0;
}

// FUNCTION: XWA 0x427EB0
void DeathStar_InitReactorAssaultState(void) {
	enum {
		DEATH_STAR_REACTOR_SEGMENT_SET = 4,
		DEATH_STAR_REACTOR_STATUS_DESTROYED = 20,
		DEATH_STAR_REACTOR_SHOCKWAVE_SPEED = 3600,
	};

	int coreObjIdx;
	DeathStarSegmentDef segmentDef;
	int offsetX;
	int offsetY;
	int offsetZ;
	DeathStarSegmentDef* coreRoomSegment;
	CraftData* craft;

	g_deathStarReactorShockwaveObjIdx[0] = 0xffff;
	g_deathStarReactorShockwaveObjIdx[1] = 0xffff;
	g_deathStarReactorShockwaveObjIdx[2] = 0xffff;
	g_deathStarReactorCoreRoomSegmentIdx =
		(uint16_t)(g_deathStarSegmentSets[DEATH_STAR_REACTOR_SEGMENT_SET].count - 1u);
	coreObjIdx = g_deathStarReactorCoreObjIdx;
	g_deathStarReactorShockwaveObjIdx[3] = 0xffff;
	g_deathStarReactorShockwaveObjIdx[4] = 0xffff;
	g_deathStarReactorCylinderAnimTimer = 0;
	g_deathStarReactorReservedFilmState = 0;
	g_deathStarReactorDestructionTimer = 0;
	g_deathStarReactorCoreDriftSpeed = 0;
	g_deathStarReactorCoreDriftDirZ = 0.0f;
	g_deathStarReactorCoreDriftDirY = 0.0f;
	g_deathStarReactorCoreDriftDirX = 0.0f;
#ifdef XWA_MODERN
	memset(&g_xwaDeathStarReactor, 0, sizeof(g_xwaDeathStarReactor));
#endif

	if (coreObjIdx != 0xffffu) {
		ObjectRecord* coreObj;

		coreObj = &g_objectTable[coreObjIdx];
		segmentDef.objectType = coreObj->objectType;
		segmentDef.yaw = coreObj->yaw;
		segmentDef.pitch = coreObj->pitch;
		DeathStar_ComputeSegmentPointOffset(&segmentDef, 1u, DEATH_STAR_SEGMENT_POINT_KIND_ATTACH, &offsetX,
											&offsetY, &offsetZ);

		coreObjIdx = g_deathStarReactorCoreObjIdx;
		coreObj = &g_objectTable[coreObjIdx];
		g_deathStarReactorExplosionOriginX = coreObj->world_x + offsetX;
		g_deathStarReactorExplosionOriginY = coreObj->world_y + offsetY;
		g_deathStarReactorExplosionOriginZ = coreObj->world_z + offsetZ;
		g_deathStarReactorShockwaveSpeed = DEATH_STAR_REACTOR_SHOCKWAVE_SPEED;
		g_deathStarReactorExplosionSpawnCount = 0;
		g_deathStarTunnelBillboardScale = 20.0f;
		g_deathStarReactorShockwaveDistance =
			(float)g_objectTypes[(uint16_t)coreObj->objectType].maxBoundsExtent;
		g_missionFlightGroups[g_deathStarReactorCoreFgIdx].fg.status2 = DEATH_STAR_REACTOR_STATUS_DESTROYED;
		g_missionFlightGroups[g_deathStarReactorCoreFgIdx].fg.status1 = DEATH_STAR_REACTOR_STATUS_DESTROYED;
	}

	DeathStar_SetOrderWaypointFromSegmentPoint(coreObjIdx, 0, DEATH_STAR_SEGMENT_POINT_KIND_SPAWN,
											   g_deathStarReactorAssaultFgIdx, 3, 0);
	DeathStar_SetOrderWaypointFromSegmentPoint(g_deathStarReactorCoreObjIdx, 0,
											   DEATH_STAR_SEGMENT_POINT_KIND_SPAWN,
											   g_deathStarReactorAssaultFgIdx, 1, 0);
	DeathStar_SetOrderWaypointFromSegmentPoint(g_deathStarReactorCoreObjIdx, 1u,
											   DEATH_STAR_SEGMENT_POINT_KIND_SPAWN,
											   g_deathStarReactorAssaultFgIdx, 1, 1);
	DeathStar_SetOrderWaypointFromSegmentPoint(g_deathStarReactorCoreObjIdx, 2u,
											   DEATH_STAR_SEGMENT_POINT_KIND_SPAWN,
											   g_deathStarReactorAssaultFgIdx, 1, 2);
	DeathStar_SetOrderWaypointFromSegmentPoint(g_deathStarReactorCoreObjIdx, 3u,
											   DEATH_STAR_SEGMENT_POINT_KIND_SPAWN,
											   g_deathStarReactorAssaultFgIdx, 1, 3);
	DeathStar_SetOrderWaypointFromSegmentPoint(g_deathStarReactorCoreRoomObjIdx, 0,
											   DEATH_STAR_SEGMENT_POINT_KIND_SPAWN,
											   g_deathStarReactorAssaultFgIdx, 1, 4);
	DeathStar_SetOrderWaypointFromSegmentPoint(g_deathStarReactorCoreRoomObjIdx, 1u,
											   DEATH_STAR_SEGMENT_POINT_KIND_SPAWN,
											   g_deathStarReactorAssaultFgIdx, 1, 5);
	DeathStar_SetOrderWaypointFromSegmentPoint(g_deathStarReactorCoreRoomObjIdx, 0,
											   DEATH_STAR_SEGMENT_POINT_KIND_ATTACH,
											   g_deathStarReactorAssaultFgIdx, 1, 6);

	coreRoomSegment = &g_deathStarSegmentSets[DEATH_STAR_REACTOR_SEGMENT_SET]
						   .segments[g_deathStarSegmentSets[DEATH_STAR_REACTOR_SEGMENT_SET].count - 1u];
	{
		uint8_t assaultFgIdx;
		int offsetX;
		int offsetY;
		int offsetZ;

		assaultFgIdx = g_deathStarReactorAssaultFgIdx;
		DeathStar_ComputeSegmentPointOffset(coreRoomSegment, 0, DEATH_STAR_SEGMENT_POINT_KIND_ATTACH,
											&offsetX, &offsetY, &offsetZ);
		g_missionFlightGroups[assaultFgIdx].fg.orders[1].waypoints[7].x =
			(int16_t)((coreRoomSegment->worldX + offsetX) >> 8);
		g_missionFlightGroups[assaultFgIdx].fg.orders[1].waypoints[7].y =
			(int16_t)(-(coreRoomSegment->worldY + offsetY) >> 8);
		g_missionFlightGroups[assaultFgIdx].fg.orders[1].waypoints[7].z =
			(int16_t)((coreRoomSegment->worldZ + offsetZ) >> 8);
	}

	{
		uint8_t assaultFgIdx;
		int offsetX;
		int offsetY;
		int offsetZ;

		assaultFgIdx = g_deathStarReactorAssaultFgIdx;
		DeathStar_ComputeSegmentPointOffset(coreRoomSegment, 0, DEATH_STAR_SEGMENT_POINT_KIND_ATTACH,
											&offsetX, &offsetY, &offsetZ);
		g_missionFlightGroups[assaultFgIdx].fg.missionPoints[XWA_FG_POINT_HYPER].x =
			(int16_t)((coreRoomSegment->worldX + offsetX) >> 8);
		g_missionFlightGroups[assaultFgIdx].fg.missionPoints[XWA_FG_POINT_HYPER].y =
			(int16_t)(-(coreRoomSegment->worldY + offsetY) >> 8);
		g_missionFlightGroups[assaultFgIdx].fg.missionPoints[XWA_FG_POINT_HYPER].z =
			(int16_t)((coreRoomSegment->worldZ + offsetZ) >> 8);
	}

	craft = g_objectTable[g_deathStarReactorAssaultCraftObjIdx].mobj->pCraft;
	craft->warheadData[g_modelDefs[craft->modelDefIndex].warheadLauncherFirstSlot[0]].count = 1;
	craft->warheadData[g_modelDefs[craft->modelDefIndex].warheadLauncherLastSlot[0]].count = 1;
}

// FUNCTION: XWA 0x428270
void DeathStar_InitLaserChamber(void) {
	DeathStarSegmentDef* chamberSegment;
	int segmentSetIdx;
	DeathStarSegmentSet* segmentSet;
	int localFwd;

	chamberSegment = NULL;
	g_deathStarLaserCooldownTimer = 1180;
	g_deathStarLaserFireTimer = 0;
	g_deathStarLaserChamberX = 0;
	g_deathStarLaserChamberY = 0;
	g_deathStarLaserChamberZ = 0;
	g_deathStarLaserChamberDirX = 0;
	g_deathStarLaserChamberDirY = 0;
	g_deathStarLaserChamberDirZ = 0;
	g_deathStarLaserEffectSlotCount = 0;
	g_deathStarLaserPowerSourceObjIdx = 0xffff;
	memset(g_deathStarLaserEffectSlots, 0, sizeof(g_deathStarLaserEffectSlots));

	for (segmentSetIdx = 0, segmentSet = g_deathStarSegmentSets; segmentSetIdx < 8;
		 ++segmentSet, ++segmentSetIdx) {
		uint16_t segmentCount;

		segmentCount = segmentSet->count;
		if (segmentCount != 0) {
			int segmentIdx;
			DeathStarSegmentDef* segmentBase;
			DeathStarSegmentDef* segment;

			segmentIdx = 0;
			segmentBase = segmentSet->segments;
			segment = segmentBase;
			while (segmentIdx < (int)segmentCount) {
				if (segment->objectType == OBJ_DSFocusChamber) {
					g_deathStarLaserChamberSegmentSetIdx = segmentSetIdx;
					g_deathStarLaserChamberSegmentIdx = (uint16_t)segmentIdx;
					chamberSegment = &segmentBase[segmentIdx];
					break;
				}

				++segmentIdx;
				++segment;
			}
		}

		if (chamberSegment) {
			break;
		}
	}

	if (!chamberSegment) {
		DebugPrintfChannel(0x200000, "Unable to locate laser chamber.\n");
		return;
	}

	g_deathStarLaserChamberX = chamberSegment->worldX;
	g_deathStarLaserChamberY = chamberSegment->worldY;
	g_deathStarLaserChamberZ = chamberSegment->worldZ;
	DebugPrintfChannel(0x200000, "Found laser chamber at %ld,%ld,%ld.\n", (long)chamberSegment->worldX,
					   (long)chamberSegment->worldY, (long)chamberSegment->worldZ);

	localFwd = ModelBounds_GetSizeY(OBJ_DSFocusChamber) >> 1;
	pai_RotateVectorByExplicitAnglesScratch(0, 0, -localFwd, chamberSegment->yaw, chamberSegment->pitch, 0,
											0);
	{
		int rotatedX;
		int rotatedY;
		int rotatedZ;
		int chamberX;
		int chamberY;
		int chamberZ;

		rotatedX = g_rotatedX;
		rotatedY = g_rotatedY;
		rotatedZ = g_rotatedZ;
		chamberZ = g_deathStarLaserChamberZ;
		chamberY = g_deathStarLaserChamberY;
		chamberX = g_deathStarLaserChamberX;
		chamberX += rotatedX;
		chamberY += rotatedY;
		chamberZ += rotatedZ;
		g_deathStarLaserChamberX = chamberX;
		g_deathStarLaserChamberY = chamberY;
		g_deathStarLaserChamberZ = chamberZ;
	}

	localFwd = -ModelBounds_GetSizeY(OBJ_DSLaserInternal);
	pai_RotateVectorByExplicitAnglesScratch(0, 0, localFwd, chamberSegment->yaw, chamberSegment->pitch, 0, 0);
	g_deathStarLaserChamberDirX = g_rotatedX >> 1;
	g_deathStarLaserChamberDirY = g_rotatedY >> 1;
	g_deathStarLaserChamberDirZ = g_rotatedZ >> 1;
}

// FUNCTION: XWA 0x428440
void DeathStar_UpdateEntranceSegment(int16_t activeSegmentSlotIdx, int16_t currentSegmentSlotIdx) {
	ObjectRecord* playerObj;

	if (activeSegmentSlotIdx != currentSegmentSlotIdx) {
		return;
	}

	if (currentSegmentSlotIdx > 0) {
		g_deathStarEntranceProximityArmed = 1;
	}

	if (g_deathStarEntranceProximityArmed) {
		ObjectRecord* activeSegmentObj;
		int distanceToEntrance;

		playerObj = &g_objectTable[g_deathStarPlayerObjIdx];
		activeSegmentObj = &g_objectTable[g_deathStarActiveSegmentObjIdx[currentSegmentSlotIdx]];
		distanceToEntrance = collide_roughdistance3d(playerObj->world_x - activeSegmentObj->world_x,
													 playerObj->world_y - activeSegmentObj->world_y,
													 playerObj->world_z - activeSegmentObj->world_z);
		if (distanceToEntrance < 27250) {
			g_flightMissionEndPending = 1;
		}
	}

	{
		ObjectRecord* transitionPlayerObj;
		int transitionPlayerObjIdx;

		transitionPlayerObjIdx = g_deathStarPlayerObjIdx;
		transitionPlayerObj = &g_objectTable[transitionPlayerObjIdx];
		switch (g_deathStarEntranceTransitionState) {
			case 0: {
				int maxBoundsExtent;

				g_deathStarEntranceTransitionState = 1;
				Player_StepExtView(g_localPlayer);
				g_deathStarEntranceTransitionTimer = 800;

				maxBoundsExtent =
					g_objectTypes[g_objectTable[g_deathStarPlayerObjIdx].objectType].maxBoundsExtent;
				g_players[g_localPlayer].viewState.cameraDistance = maxBoundsExtent / 3 + 2 * maxBoundsExtent;
				g_players[g_localPlayer].viewState.hudAimX = -4097;
				g_players[g_localPlayer].viewState.hudAimY = 30720;
				FlightView_UpdatePlayerCamera(g_localPlayer);
				break;
			}

			case 1: {
				int localPlayerIdx;
				int maxBoundsExtent;

				g_deathStarEntranceTransitionTimer =
					g_deathStarEntranceTransitionTimer - (int)(uint16_t)g_elapsedTicks;
				if (g_deathStarEntranceTransitionTimer < 0) {
					g_deathStarEntranceTransitionTimer = 0;
					transitionPlayerObj->mobj->pCraft->craftState = CRAFT_STATE_NORMAL;
					Player_StepExtView(g_localPlayer);
					Hud_SetHudViewState(19, g_localPlayer);
					g_deathStarEntranceTransitionState = 2;
					break;
				}

				localPlayerIdx = g_localPlayer;
				maxBoundsExtent =
					g_objectTypes[g_objectTable[transitionPlayerObjIdx].objectType].maxBoundsExtent;
				g_players[localPlayerIdx].viewState.cameraDistance =
					maxBoundsExtent / 3 + 2 * g_deathStarEntranceTransitionTimer * maxBoundsExtent / 800;
				if (g_deathStarEntranceTransitionTimer < 500) {
					g_players[localPlayerIdx].viewState.hudAimX =
						(int16_t)(-1 - (g_deathStarEntranceTransitionTimer << 12) / 500);
					g_players[localPlayerIdx].viewState.hudAimY =
						(int16_t)(30720 * g_deathStarEntranceTransitionTimer / 500);
				}
				FlightView_UpdatePlayerCamera(localPlayerIdx);
				break;
			}
		}
	}
}

// FUNCTION: XWA 0x428680
void DeathStar_UpdateAccelChamberSegment(int16_t activeSegmentSlotIdx, int16_t currentSegmentSlotIdx) {
	int chamberObjIdx;
	ObjectRecord* chamberObj;
	unsigned int objectIdx;

	(void)currentSegmentSlotIdx;

	if ((unsigned int)(g_deathStarTunnelTimer - g_deathStarAccelChamberLastContainerSpawnTime) >
		(unsigned int)g_deathStarAccelChamberContainerSpawnInterval) {
		objectIdx = Object_AllocSlotForGenus(g_objectTypes[OBJ_DSContainer].genusId);
		if (objectIdx != 0xffffu) {
			ObjectRecord* object;
			MobileObject* mobj;
			int byteIdx;

			chamberObjIdx = g_deathStarActiveSegmentObjIdx[activeSegmentSlotIdx];
			g_deathStarAccelChamberContainersCleared = 0;

			object = &g_objectTable[objectIdx];
			object->objectSignature = g_nextObjectSignature++;
			if (g_nextObjectSignature == 0) {
				g_nextObjectSignature = 2;
			}

			object->flightGroupIdx = g_deathStarGeneratedObjectFgIdx;
			object->objectType = OBJ_DSContainer;
			object->genusId = g_objectTypes[OBJ_DSContainer].genusId;
			object->roll = 0;
			object->regionIdx = 0;
			object->typeSpecificWord = 0;
			for (byteIdx = 0; byteIdx < 2; ++byteIdx) {
				object->typeSpecificByte[byteIdx] = 0;
			}
			object->playerOwnerIdx = -1;

			DeathStar_ComputeSegmentPointOffset(
				&g_deathStarSegmentSets[g_deathStarSegmentSetIdx]
					 .segments[g_deathStarActiveSegmentIdx[activeSegmentSlotIdx]],
				2u, DEATH_STAR_SEGMENT_POINT_KIND_ATTACH, &object->world_x, &object->world_y,
				&object->world_z);

			object->world_x += g_objectTable[chamberObjIdx].world_x;
			object->world_y += g_objectTable[chamberObjIdx].world_y;
			object->world_z += g_objectTable[chamberObjIdx].world_z;

			DeathStar_InitMobileObjectForType(OBJ_DSContainer, objectIdx);

			object->mobj->sourceObjIdx = (uint16_t)chamberObjIdx;
			object->mobj->sourceObjectType = OBJ_DSAccelChamber;
			object->yaw = g_objectTable[chamberObjIdx].yaw;
			mobj = object->mobj;
			object->pitch =
				(Q16Angle)(g_objectTable[chamberObjIdx].pitch + g_deathStarAccelChamberPitchOffset);
			mobj->speed = 50;
			object->mobj->speedRemainder = 0;
			object->mobj->pCraft->craftState = CRAFT_STATE_DEATH_STAR_GUIDED;
		}

		g_deathStarAccelChamberLastContainerSpawnTime = g_deathStarTunnelTimer;
	}

	chamberObjIdx = g_deathStarActiveSegmentObjIdx[activeSegmentSlotIdx];
	chamberObj = &g_objectTable[chamberObjIdx];

	chamberObj->typeSpecificWord = 0;
	DeathStar_PullObjectTowardAccelChamber(chamberObjIdx, &g_objectTable[g_deathStarPlayerObjIdx]);

	for (objectIdx = g_activeRegionObjectSlotStart; objectIdx < g_activeRegionCraftObjectSlotEnd;
		 ++objectIdx) {
		ObjectRecord* object;

		object = &g_objectTable[objectIdx];
		if (object->objectType == OBJ_DSContainer) {
			DeathStar_PullObjectTowardAccelChamber(chamberObjIdx, object);
		}
	}

	DeathStar_UpdateLoopingObjectSfxVolume(0, (unsigned int)chamberObjIdx, 0);

	if (chamberObj->typeSpecificWord != 0) {
		FlightLight_AppendScenePointLightForObject(chamberObj);
	}

	if (g_deathStarAccelChamberLightTimer != 0) {
		g_deathStarAccelChamberLightTimer -= (int)(uint16_t)g_elapsedTicks;
		if (g_deathStarAccelChamberLightTimer < 0) {
			g_deathStarAccelChamberLightTimer = 0;
		}

		g_objectTable[chamberObjIdx].typeSpecificWord = (uint16_t)(g_deathStarAccelChamberLightTimer << 6);
		FlightLight_AppendScenePointLightForObject(&g_objectTable[chamberObjIdx]);
	}
}

// FUNCTION: XWA 0x428920
void DeathStar_UpdateLoopingObjectSfxVolume(int channelIdx, unsigned int sourceObjIdx, int useDirectVolume) {
	int volume;
	unsigned int priority;
	unsigned int computedVolume;
	uint16_t sourceScale;

	if (useDirectVolume) {
		uint16_t directVolume;

		directVolume = g_objectTable[sourceObjIdx].typeSpecificWord;
		if (directVolume > 127) {
			volume = 127;
		} else {
			volume = directVolume;
		}
	} else {
		computedVolume = fsfx_ComputeSourceVolume(
			sourceObjIdx, (unsigned int)g_deathStarLoopSfxSlotByChannel[channelIdx], &priority);
		sourceScale = g_objectTable[sourceObjIdx].typeSpecificWord;
		volume = 127;
		if (computedVolume * (sourceScale >> 7) <= 127u) {
			volume = (int)(computedVolume * (sourceScale >> 7));
		}
	}

	if (g_deathStarLoopSfxVolume[channelIdx] == volume) {
		return;
	}

	{
		uint8_t isActive = g_deathStarLoopSfxActive[channelIdx];

		if (volume == 0) {
			if (isActive == 1) {
				Sound_StopOldestInstance(g_sfxIds[g_deathStarLoopSfxSlotByChannel[channelIdx]]);
				g_deathStarLoopSfxActive[channelIdx] = 0;
				g_deathStarLoopSfxVolume[channelIdx] = 0;
			}
			return;
		}

		if (isActive == 0) {
			if (Sound_QueueEffect(g_sfxIds[g_deathStarLoopSfxSlotByChannel[channelIdx]], 1, 1, 125, volume,
								  64, -1, sourceObjIdx) != -1) {
				g_deathStarLoopSfxActive[channelIdx] = 1;
				g_deathStarLoopSfxVolume[channelIdx] = volume;
				return;
			}
		} else {
			Sound_SetLatestInstanceVolume(g_sfxIds[g_deathStarLoopSfxSlotByChannel[channelIdx]], volume);
		}
		g_deathStarLoopSfxVolume[channelIdx] = volume;
	}
}

// FUNCTION: XWA 0x428A50
void DeathStar_PullObjectTowardAccelChamber(int chamberObjIdx, ObjectRecord* targetObj) {
	ObjectRecord* chamberObj;
	MobileObject* targetMobj;
	CraftData* targetCraft;
	unsigned int distance;
	int pullSpeed;
	int targetWorldY;
	double deltaX;
	int targetWorldZ;
	double deltaY;
	double deltaZ;
	double exactDistance;
	double pullDistance;
	uint16_t lightIntensity;

	chamberObj = &g_objectTable[chamberObjIdx];
	distance = collide_roughdistance3d(chamberObj->world_x - targetObj->world_x,
									   chamberObj->world_y - targetObj->world_y,
									   chamberObj->world_z - targetObj->world_z);
	if (distance >= 15000u) {
		return;
	}

	targetMobj = targetObj->mobj;
	targetCraft = targetMobj->pCraft;
	if (targetCraft->craftState == CRAFT_STATE_DEATH_STAR_PULLED) {
		return;
	}

#ifdef XWA_MODERN
	if (distance < 700u && XwaDeathStar_TakeChamberAngles(targetObj, chamberObj)) {
#else
	if (targetObj->yaw == chamberObj->yaw && targetObj->pitch == chamberObj->pitch && distance < 700u) {
#endif
		targetMobj->speed = 3000;
		targetObj->mobj->pCraft->craftState = CRAFT_STATE_DEATH_STAR_PULLED;
		g_deathStarAccelChamberLightTimer = 250;
		fsfx_PlaySound(161, chamberObjIdx, (unsigned int)g_localPlayer);
		return;
	}

	pullSpeed = 1500000u / (((distance >> 4) * (distance >> 4)) + 1);
	if (pullSpeed >= 20) {
		pullSpeed = 20;
	}

	targetWorldY = targetObj->world_y;
	deltaX = (double)(chamberObj->world_x - targetObj->world_x);
	targetWorldZ = targetObj->world_z;
	deltaY = (double)(chamberObj->world_y - targetWorldY);
	deltaZ = (double)(chamberObj->world_z - targetWorldZ);
	exactDistance = sqrt(deltaX * deltaX + deltaZ * deltaZ + deltaY * deltaY);
	pullDistance = (double)((int)(uint16_t)g_elapsedTicks * pullSpeed);

	if (pullDistance > exactDistance) {
		targetObj->world_x = chamberObj->world_x;
		targetObj->world_y = chamberObj->world_y;
		targetObj->world_z = chamberObj->world_z;
	} else {
		double pullFraction;

		pullFraction = pullDistance / exactDistance;
		targetObj->world_x = targetObj->world_x + (int)(pullFraction * deltaX);
		targetObj->world_y = targetWorldY + (int)(pullFraction * deltaY);
		targetObj->world_z = targetWorldZ + (int)(pullFraction * deltaZ);
	}

	lightIntensity = (uint16_t)((30720000u - (distance << 11)) / 15000u + 256u);
	if (lightIntensity > chamberObj->typeSpecificWord) {
		chamberObj->typeSpecificWord = (uint16_t)(lightIntensity | 1u);
	}

	if (distance < 3000u) {
		DeathStar_SteerObjectAnglesToward(chamberObj->yaw, chamberObj->pitch, targetObj, (int)distance, 700);
	}
}

// FUNCTION: XWA 0x428C40
void DeathStar_SteerObjectAnglesToward(Q16Angle targetYaw, Q16Angle targetPitch, ObjectRecord* object,
									   int distance, int rangeScale) {
	unsigned int scaledStep;
	int16_t pitchNegative;
	int16_t yawNegative;
	Q16Angle step;
	Q16Angle currentYaw;
	Q16Angle yawDelta;
	Q16Angle currentPitch;
	Q16Angle pitchDelta;

	scaledStep = 40u * (unsigned int)g_elapsedTicks * distance / (unsigned int)(rangeScale + 1);
	pitchNegative = 0;
	yawNegative = 0;
	step = 0x7fffu;
	if (scaledStep <= 0x7fffu) {
		step = (Q16Angle)scaledStep;
	}
	if (step < 0x200u) {
		step = 0x200u;
	}

	currentYaw = object->yaw;
	yawDelta = (Q16Angle)(targetYaw - currentYaw);
	if (yawDelta > 0x8000u) {
		yawNegative = 1;
		yawDelta = (Q16Angle)-yawDelta;
	}
	if (yawDelta > step) {
		yawDelta = step;
	}
	if (yawNegative) {
		object->yaw = (Q16Angle)(currentYaw - yawDelta);
	} else {
		object->yaw = (Q16Angle)(currentYaw + yawDelta);
	}

	currentPitch = object->pitch;
	pitchDelta = (Q16Angle)(targetPitch - currentPitch);
	if (pitchDelta > 0x8000u) {
		pitchNegative = 1;
		pitchDelta = (Q16Angle)-pitchDelta;
	}
	if (pitchDelta > step) {
		pitchDelta = step;
	}
	if (pitchNegative) {
		object->pitch = (Q16Angle)(currentPitch - pitchDelta);
	} else {
		object->pitch = (Q16Angle)(currentPitch + pitchDelta);
	}

	object->mobj->orientMatrixDirty = 1;
	object->mobj->moveVectorDirty = 1;
}

// FUNCTION: XWA 0x428D10
void DeathStar_UpdateContainerCollisions(int16_t activeSegmentSlotIdx, int16_t currentSegmentSlotIdx) {
	(void)currentSegmentSlotIdx;

	DeathStar_UpdateContainerCollision(activeSegmentSlotIdx, g_deathStarPlayerObjIdx);

	{
		ModelGenusId containerGenus;
		uint32_t objectIdx;

		containerGenus = g_objectTypes[OBJ_DSContainer].genusId;
		for (objectIdx = g_objectSlotRangeByGenus[containerGenus].next;
			 objectIdx < g_objectSlotRangeByGenus[containerGenus].end; ++objectIdx) {
			if (g_objectTable[objectIdx].objectType == OBJ_DSContainer) {
				DeathStar_UpdateContainerCollision(activeSegmentSlotIdx, objectIdx);
			}
		}
	}

	if (g_deathStarContainerCollisionLightTimer != 0) {
		ObjectRecord* activeSegmentObj;

		g_deathStarContainerCollisionLightTimer -= (int)(uint16_t)g_elapsedTicks;
		if (g_deathStarContainerCollisionLightTimer < 0) {
			g_deathStarContainerCollisionLightTimer = 0;
		}

		activeSegmentObj = &g_objectTable[g_deathStarActiveSegmentObjIdx[(int16_t)activeSegmentSlotIdx]];
		activeSegmentObj->typeSpecificWord = (uint16_t)(g_deathStarContainerCollisionLightTimer << 5);
		FlightLight_AppendScenePointLightForObject(activeSegmentObj);
	}
}

// FUNCTION: XWA 0x428DD0
void DeathStar_UpdateContainerCollision(int16_t activeSegmentSlotIdx, int containerObjIdx) {
	int segmentObjIdx;
	ObjectRecord* segmentObj;
	ObjectRecord* containerObj;
	unsigned int distanceToSegment;
	int outX;
	int outY;
	int outZ;

	segmentObjIdx = g_deathStarActiveSegmentObjIdx[activeSegmentSlotIdx];
	segmentObj = &g_objectTable[segmentObjIdx];
	containerObj = &g_objectTable[containerObjIdx];
	distanceToSegment = collide_roughdistance3d(segmentObj->world_x - containerObj->world_x,
												segmentObj->world_y - containerObj->world_y,
												segmentObj->world_z - containerObj->world_z);

	if (containerObj->mobj->pCraft->craftState == CRAFT_STATE_DEATH_STAR_PULLED &&
		distanceToSegment < 5000u && containerObj->mobj->speed > 60u) {
		uint16_t previousSpeed;

		previousSpeed = containerObj->mobj->speed;
		containerObj->mobj->speed = (uint16_t)(3000u * distanceToSegment / 5000u);
		if (containerObj->mobj->speed < 60u || previousSpeed <= containerObj->mobj->speed) {
			containerObj->mobj->speed = 60;
			if (containerObj->objectType == OBJ_DSContainer) {
				containerObj->mobj->pCraft->craftState = CRAFT_STATE_DEATH_STAR_GUIDED;
			} else {
				containerObj->mobj->pCraft->craftState = CRAFT_STATE_NORMAL;
				if (containerObjIdx == g_deathStarPlayerObjIdx) {
					DeathStar_RefreshFollowOverrideCandidates();
				}
			}
		}

		if (distanceToSegment < 15000u) {
			segmentObj->typeSpecificWord =
				(uint16_t)(((30720000u - (distanceToSegment << 11)) / 15000u + 256u) | 1u);
			FlightLight_AppendScenePointLightForObject(segmentObj);
			g_deathStarContainerCollisionLightTimer = 250;
		}
		fsfx_PlaySound(162, segmentObjIdx, (unsigned int)g_localPlayer);
		return;
	}

	if (containerObj->objectType != OBJ_DSContainer) {
		return;
	}

	DeathStar_ComputeSegmentPointOffset(&g_deathStarSegmentSets[g_deathStarSegmentSetIdx]
											 .segments[g_deathStarActiveSegmentIdx[activeSegmentSlotIdx]],
										3u, DEATH_STAR_SEGMENT_POINT_KIND_ATTACH, &outX, &outY, &outZ);
	{
		unsigned int distanceToExitPoint;

		distanceToExitPoint = collide_roughdistance3d(segmentObj->world_x + outX - containerObj->world_x,
													  segmentObj->world_y + outY - containerObj->world_y,
													  segmentObj->world_z + outZ - containerObj->world_z);
		if (distanceToExitPoint < 1000u) {
			DeathStar_SteerObjectAnglesToward(
				segmentObj->yaw + 0x8000u, 0x8000u - segmentObj->pitch - g_deathStarAccelChamberPitchOffset,
				containerObj, (int)distanceToExitPoint, 1000);
		}
	}

	DeathStar_ComputeSegmentPointOffset(&g_deathStarSegmentSets[g_deathStarSegmentSetIdx]
											 .segments[g_deathStarActiveSegmentIdx[activeSegmentSlotIdx]],
										2u, DEATH_STAR_SEGMENT_POINT_KIND_ATTACH, &outX, &outY, &outZ);
	if ((unsigned int)collide_roughdistance3d(segmentObj->world_x + outX - containerObj->world_x,
											  segmentObj->world_y + outY - containerObj->world_y,
											  segmentObj->world_z + outZ - containerObj->world_z) < 800u) {
		containerObj->objectType = OBJ_None;
	}
}

// FUNCTION: XWA 0x429070
void DeathStar_ClearAccelChamberContainersAtSegment(int16_t currentSegmentIdx, int16_t triggerSegmentIdx) {
	ModelGenusId containerGenus;
	uint16_t objectIdx;
	unsigned int activeSegmentObjIdx;

	if (currentSegmentIdx != triggerSegmentIdx || g_deathStarAccelChamberContainersCleared) {
		return;
	}

	if (g_objectTable[g_deathStarPlayerObjIdx].mobj->pCraft->craftState == CRAFT_STATE_DEATH_STAR_PULLED) {
		g_objectTable[g_deathStarPlayerObjIdx].mobj->pCraft->craftState = CRAFT_STATE_NORMAL;
	}

	containerGenus = g_objectTypes[OBJ_DSContainer].genusId;
	for (objectIdx = (uint16_t)g_objectSlotRangeByGenus[containerGenus].next;
		 objectIdx < g_objectSlotRangeByGenus[containerGenus].end; ++objectIdx) {
		if (g_objectTable[objectIdx].objectType == OBJ_DSContainer) {
			g_objectTable[objectIdx].objectType = OBJ_None;
		}
	}

	activeSegmentObjIdx = (unsigned int)g_deathStarActiveSegmentObjIdx[currentSegmentIdx];
	g_objectTable[activeSegmentObjIdx].typeSpecificWord = 0;
	DeathStar_UpdateLoopingObjectSfxVolume(0, activeSegmentObjIdx, 0);
	g_deathStarAccelChamberContainersCleared = 1;
}

// FUNCTION: XWA 0x429150
void DeathStar_EnableFollowOverrideAtSegment(int16_t currentSegmentIdx, int16_t triggerSegmentIdx) {
	unsigned int objectIdx;

	if (currentSegmentIdx == triggerSegmentIdx && g_deathStarFollowRefreshPending != 1) {
		for (objectIdx = g_activeRegionObjectSlotStart; objectIdx < g_activeRegionCraftObjectSlotEnd;
			 ++objectIdx) {
			ObjectRecord* object;

			object = &g_objectTable[objectIdx];
			if (object->objectType != OBJ_None && (int)objectIdx != g_deathStarFollowLeaderObjIdx &&
				(object->genusId == GENUS_Fighter || object->genusId == GENUS_Transport)) {
				paiman_BeginPlayerFollowOverride((int)objectIdx, g_localPlayer);
			}
		}

		g_deathStarFollowRefreshPending = 1;
	}
}

// FUNCTION: XWA 0x4291D0
void DeathStar_ActivateTripodGunsNearFocusChamber(int16_t currentSegmentIdx, int16_t triggerSegmentIdx) {
	ObjectRecord* playerObj;
	ObjectRecord* focusChamberObj;
	int distanceToFocusChamber;
	int activationDistance;

	(void)currentSegmentIdx;
	(void)triggerSegmentIdx;

	playerObj = &g_objectTable[g_deathStarPlayerObjIdx];
	if (playerObj->mobj->collisionObjIdx != g_deathStarFocusChamberObjIdx) {
		return;
	}
	if (g_deathStarTripodGunsActivated) {
		return;
	}

	focusChamberObj = &g_objectTable[g_deathStarFocusChamberObjIdx];
	distanceToFocusChamber = collide_roughdistance3d(playerObj->world_x - focusChamberObj->world_x,
													 playerObj->world_y - focusChamberObj->world_y,
													 playerObj->world_z - focusChamberObj->world_z);

	activationDistance = (int)((float)g_objectTypes[OBJ_DS3rdRoom].maxBoundsExtent *
							   g_deathStarTripodGunActivationDistanceScale);
	if (distanceToFocusChamber < activationDistance) {
		DeathStar_RefreshFollowOverrideCandidates();
		g_objectTypes[OBJ_DSTripodGun].flags |= 0x0003u;
		g_deathStarTripodGunsActivated = 1;
	}
}

// FUNCTION: XWA 0x429260
void DeathStar_UpdateReactorCylinderAndFollowMode(int16_t currentSegmentIdx, int16_t triggerSegmentIdx) {
	ObjectRecord* objectTable;

	if (g_deathStarReactorCylinderObjIdx != 0xffff) {
		ObjectRecord* cylinderObjectTable;
		int animTimer;

		cylinderObjectTable = g_objectTable;
		if (OBJ_DSReactorCylinder == (cylinderObjectTable + g_deathStarReactorCylinderObjIdx)->objectType) {
#ifdef XWA_MODERN
			if (XwaModernFlightTiming_IsLegacyCadenceDue()) {
#endif
				g_objectTable[g_deathStarReactorCylinderObjIdx].typeSpecificWord =
					(uint16_t)(((uint16_t)GameRand() & 0xffu) + 0x2000u);
#ifdef XWA_MODERN
			}
#endif
			FlightLight_AppendScenePointLightForObject(&g_objectTable[g_deathStarReactorCylinderObjIdx]);

			g_objectTable[g_deathStarReactorCylinderObjIdx].yaw =
				(Q16Angle)(g_objectTable[g_deathStarReactorCylinderObjIdx].yaw +
#ifdef XWA_MODERN
						   (int16_t)(XwaModernFlightTiming_IsHighRate()
										 ? XwaDeathStar_ScaleWithRemainder(
											   1000, (uint16_t)g_elapsedTicks, 236,
											   &g_xwaDeathStarReactor.reactorCylinderYawRemainder)
										 : 1000 * (uint16_t)g_elapsedTicks / 236));
#else
						   (int16_t)(1000 * (uint16_t)g_elapsedTicks / 236));
#endif
			g_objectTable[g_deathStarReactorCylinderObjIdx].mobj->moveVectorDirty = 1;
			g_objectTable[g_deathStarReactorCylinderObjIdx].mobj->orientMatrixDirty = 1;

			animTimer = g_deathStarReactorCylinderAnimTimer - (int)(uint16_t)g_elapsedTicks;
			g_deathStarReactorCylinderAnimTimer = animTimer;
			if (animTimer < 0) {
				g_deathStarReactorCylinderAnimTimer = (uint16_t)GameRand() % 7 + 20;
				++g_objectTable[g_deathStarReactorCylinderObjIdx].mobj->nodeSwitchIndex;

				if (g_objectTable[g_deathStarReactorCylinderObjIdx].mobj->nodeSwitchIndex >= 8u) {
					g_objectTable[g_deathStarReactorCylinderObjIdx].mobj->nodeSwitchIndex = 0;
				}
			}
		}
	}

	objectTable = g_objectTable;
	if (currentSegmentIdx != triggerSegmentIdx) {
		return;
	}

	if (objectTable[g_deathStarPlayerObjIdx].mobj->collisionObjIdx == g_deathStarReactorCoreRoomObjIdx ||
		objectTable[g_deathStarPlayerObjIdx].mobj->collisionObjIdx == g_deathStarReactorCoreObjIdx) {
		DeathStar_RefreshFollowOverrideCandidates();
		return;
	}

	if (g_deathStarFollowRefreshPending != 1) {
		unsigned int objectIdx;

		for (objectIdx = g_activeRegionObjectSlotStart; objectIdx < g_activeRegionCraftObjectSlotEnd;
			 ++objectIdx) {
			ObjectRecord* object;

			object = &objectTable[objectIdx];
			if (object->objectType != OBJ_None && objectIdx != (unsigned int)g_deathStarFollowLeaderObjIdx &&
				(object->genusId == GENUS_Fighter || object->genusId == GENUS_Transport)) {
				paiman_BeginPlayerFollowOverride(objectIdx, g_localPlayer);
				objectTable = g_objectTable;
			}
		}

		g_deathStarFollowRefreshPending = 1;
	}
}

// FUNCTION: XWA 0x429480
// Advance the timed Death Star reactor-core destruction sequence. Below 0x96 ticks it
// only shakes/drifts the core. Otherwise it spawns up to 36 staged explosion objects,
// then drives the expanding shockwave-ring objects along the reactor->player axis with
// proximity damage / point light / looping SFX, shaking and drifting the core. When the
// shockwave passes the player it sets g_flightMissionEndPending; past 0x9F6 ticks it
// destroys the reactor core/cylinder objects and clears the reactor flight-group status.
void DeathStarTunnel_UpdateReactorDestructionSequence(int16_t activeSegmentSlotIdx) {
	unsigned int timer = (uint16_t)g_elapsedTicks + g_deathStarReactorDestructionTimer;
	g_deathStarReactorDestructionTimer = timer;

	if (timer > 0x96) {
		unsigned int spawnCount = g_deathStarReactorExplosionSpawnCount;

		if (spawnCount < 0x24) {
			float dirZ = 0.0f, dirDist = 0.0f, dirY = 0.0f, dirX = 0.0f;
			unsigned int target = (36 * timer - 5400) / 0x960;

			while (1) {
				unsigned int limit = target;
				ObjectTypeId explosionType;
				unsigned int extent;
				int ext270;
				unsigned int newIdx;

				if (target >= 0x24)
					limit = 36;
				if (spawnCount >= limit)
					break;

				if (spawnCount < 0x1E || (spawnCount & 3) != 0) {
					uint16_t r = (uint16_t)GameRand();
					explosionType = (ObjectTypeId)(r % 5 + 264);
					extent = spawnCount / 3 *
							 ((unsigned int)g_objectTypes[(uint16_t)explosionType].maxBoundsExtent >> 2);
					ext270 = g_objectTypes[270].maxBoundsExtent;
				} else {
					ext270 = g_objectTypes[270].maxBoundsExtent;
					explosionType = (ObjectTypeId)270;
					extent = (unsigned int)g_objectTypes[270].maxBoundsExtent * spawnCount;
				}
				if (spawnCount == 35) {
					explosionType = (ObjectTypeId)270;
					extent = 70 * ext270;
				}

				newIdx = DeathStarTunnel_SpawnExplosionEffectObject(explosionType, extent);
				if (newIdx == 0xFFFF)
					break;

				if (dirDist == 0.0f) {
					ObjectRecord* player = &g_objectTable[g_deathStarPlayerObjIdx];
					float dx = (float)(player->world_x - g_deathStarReactorExplosionOriginX);
					float dy = (float)(player->world_y - g_deathStarReactorExplosionOriginY);
					float dz = (float)(player->world_z - g_deathStarReactorExplosionOriginZ);
					dirDist = sqrt(dx * dx + dy * dy + dz * dz);
					dirX = dx / dirDist;
					dirY = dy / dirDist;
					dirZ = dz / dirDist;
				}

				g_objectTable[newIdx].world_x = (int)(int64_t)(dirX * g_deathStarReactorShockwaveDistance) +
												(uint16_t)GameRand() % 8000 +
												g_deathStarReactorExplosionOriginX - 4000;
				g_objectTable[newIdx].world_y = (int)(int64_t)(dirY * g_deathStarReactorShockwaveDistance) +
												(uint16_t)GameRand() % 8000 +
												g_deathStarReactorExplosionOriginY - 4000;
				g_objectTable[newIdx].world_z = (int)(int64_t)(dirZ * g_deathStarReactorShockwaveDistance) +
												(uint16_t)GameRand() % 8000 +
												g_deathStarReactorExplosionOriginZ - 4000;
#ifdef XWA_MODERN
				{
					XwaExplosionRecord* record =
						XwaEffectRecords_StartExplosion(newIdx, XWA_EFFECT_CAUSE_DEATH_STAR_REACTOR_BLAST);

					if (record != NULL) {
						record->index = (uint8_t)spawnCount;
						record->count = 36;
					}
				}
#endif
				++g_deathStarReactorExplosionSpawnCount;
				++spawnCount;
			}

			if (g_deathStarReactorExplosionSpawnCount == 36) {
				unsigned int i;
				unsigned int frame = 0;
				for (i = 0; i < 5; ++i) {
					unsigned int newIdx = DeathStarTunnel_SpawnExplosionEffectObject(
						OBJ_DeathStarIITextureGroup17002, g_objectTypes[321].maxBoundsExtent);
					g_deathStarReactorShockwaveObjIdx[i] = newIdx;
#ifdef XWA_MODERN
					if (newIdx != 0xFFFF) {
						XwaExplosionRecord* record =
							XwaEffectRecords_StartExplosion(newIdx, XWA_EFFECT_CAUSE_DEATH_STAR_SHOCKWAVE);

						if (record != NULL) {
							record->index = (uint8_t)i;
							record->count = 5;
						}
					}
#endif
					if (newIdx != 0xFFFF) {
						g_objectTable[newIdx].typeSpecificByte[0] =
							(uint8_t)(frame %
									  g_objectTypes[(uint16_t)g_objectTable[newIdx].objectType].frameCount);
						g_objectTable[g_deathStarReactorShockwaveObjIdx[i]].typeSpecificWord = 1000;
					}
					frame += 2;
				}
				g_deathStarReactorShockwaveDistance = g_deathStarReactorShockwaveDistance * 0.5f;
			}
		} else {
			ObjectRecord* player;
			float dx, dy, dz, dist, dirX, dirY, dirZ;

			g_deathStarReactorShockwaveDistance += (float)(((unsigned int)(uint16_t)g_elapsedTicks *
															(unsigned int)g_deathStarReactorShockwaveSpeed) /
														   0xECu);
			player = &g_objectTable[g_deathStarPlayerObjIdx];
			dx = (float)(player->world_x - g_deathStarReactorExplosionOriginX);
			dy = (float)(player->world_y - g_deathStarReactorExplosionOriginY);
			dz = (float)(player->world_z - g_deathStarReactorExplosionOriginZ);
			dist = sqrt(dx * dx + dy * dy + dz * dz);
			dirX = dx / dist;
			dirY = dy / dist;
			dirZ = dz / dist;

			if (g_deathStarReactorShockwaveDistance > dist + 10000.0f) {
				g_flightMissionEndPending = 1;
			} else {
				float ringDist = g_deathStarReactorShockwaveDistance;
				unsigned int i;

				for (i = 0; i < 5; ++i) {
					if (g_deathStarReactorShockwaveObjIdx[i] != 0xFFFF) {
						g_objectTable[g_deathStarReactorShockwaveObjIdx[i]].world_x =
							g_deathStarReactorExplosionOriginX + (int)(int64_t)(ringDist * dirX);
						g_objectTable[g_deathStarReactorShockwaveObjIdx[i]].world_y =
							g_deathStarReactorExplosionOriginY + (int)(int64_t)(ringDist * dirY);
						g_objectTable[g_deathStarReactorShockwaveObjIdx[i]].world_z =
							g_deathStarReactorExplosionOriginZ + (int)(int64_t)(ringDist * dirZ);
						ringDist -= 3000.0f;
						collide_ApplyProximityDamageFalloff(g_deathStarReactorShockwaveObjIdx[i],
															2500 * (uint16_t)g_elapsedTicks / 236, 0x4E20u,
															g_deathStarReactorShockwaveObjIdx[i]);
					}
				}

				if (g_deathStarReactorShockwaveObjIdx[0] != 0xFFFF) {
					float diff;
					float intensity;
#ifndef XWA_MODERN
					uint16_t lightValue;

					lightValue = (uint16_t)GameRand();
					g_objectTable[g_deathStarReactorShockwaveObjIdx[0]].typeSpecificWord =
						(uint16_t)((lightValue & 0x7FF) + 3072);
#else
					if (XwaModernFlightTiming_IsHighRate()) {
						if (XwaModernFlightTiming_IsLegacyCadenceDue()) {
							g_xwaDeathStarReactor.shockwaveLightValue = (uint16_t)GameRand();
						}
						g_objectTable[g_deathStarReactorShockwaveObjIdx[0]].typeSpecificWord =
							(uint16_t)((g_xwaDeathStarReactor.shockwaveLightValue & 0x7FF) + 3072);
					} else {
						uint16_t lightValue;

						lightValue = (uint16_t)GameRand();
						g_objectTable[g_deathStarReactorShockwaveObjIdx[0]].typeSpecificWord =
							(uint16_t)((lightValue & 0x7FF) + 3072);
					}
#endif
					FlightLight_AppendScenePointLightForObject(
						&g_objectTable[g_deathStarReactorShockwaveObjIdx[0]]);
					if (dist > g_deathStarReactorShockwaveDistance)
						diff = dist - g_deathStarReactorShockwaveDistance;
					else
						diff = g_deathStarReactorShockwaveDistance - dist;
					intensity = 100000.0f - diff;
					if (0.0f > intensity)
						intensity = 0.0f;
					intensity *= 300.0f;
					intensity *= 0.0000099999997f;
					g_objectTable[g_deathStarReactorShockwaveObjIdx[0]].typeSpecificWord =
						(uint16_t)(int64_t)intensity;
					DeathStar_UpdateLoopingObjectSfxVolume(1, g_deathStarReactorShockwaveObjIdx[0], 1);
				}
			}
		}
	}

	if ((unsigned int)g_deathStarReactorDestructionTimer > 0x9F6) {
		if (g_deathStarReactorCoreObjIdx != 0xFFFF) {
			int fgIdx = g_deathStarReactorCoreFgIdx;
			g_missionFlightGroups[fgIdx].fg.status2 = 0;
			g_missionFlightGroups[fgIdx].fg.status1 = 0;
			collide_damagecraft(g_deathStarReactorCoreObjIdx, 0xFFFFu, 0xFFFFFFFDu, 0x2710u, 0);
			g_objectTable[g_deathStarReactorCoreObjIdx].objectType = OBJ_None;
			if ((uint16_t)g_players[g_localPlayer].currentTargetObjectIdx == g_deathStarReactorCoreObjIdx)
				g_players[g_localPlayer].currentTargetObjectIdx = 0xffffu;
			g_deathStarReactorCoreObjIdx = 0xFFFF;
			if (g_deathStarReactorCylinderObjIdx != 0xFFFF) {
				g_objectTable[g_deathStarReactorCylinderObjIdx].objectType = OBJ_None;
				g_deathStarReactorCylinderObjIdx = 0xFFFF;
			}
			g_dirLightCount = 0;
		}
		return;
	}

	{
		ObjectRecord* core;
		int ticks;
		int driftX, driftY, driftZ;

#ifdef XWA_MODERN
		if (XwaModernFlightTiming_IsHighRate()) {
			if (XwaModernFlightTiming_IsLegacyCadenceDue()) {
				g_xwaDeathStarReactor.reactorRandomDrift[0] = (uint16_t)GameRand() % 1500 - 750;
				g_xwaDeathStarReactor.reactorRandomDrift[1] = (uint16_t)GameRand() % 1500 - 750;
				g_xwaDeathStarReactor.reactorRandomDrift[2] = (uint16_t)GameRand() % 1500 - 750;
			}
			ticks = (uint16_t)g_elapsedTicks;
			driftX = XwaDeathStar_ScaleWithRemainder(g_xwaDeathStarReactor.reactorRandomDrift[0], ticks, 236,
													 &g_xwaDeathStarReactor.reactorRandomDriftRemainder[0]);
			driftY = XwaDeathStar_ScaleWithRemainder(g_xwaDeathStarReactor.reactorRandomDrift[1], ticks, 236,
													 &g_xwaDeathStarReactor.reactorRandomDriftRemainder[1]);
			driftZ = XwaDeathStar_ScaleWithRemainder(g_xwaDeathStarReactor.reactorRandomDrift[2], ticks, 236,
													 &g_xwaDeathStarReactor.reactorRandomDriftRemainder[2]);
		} else {
#endif
			driftX = ((uint16_t)GameRand() % 1500 - 750) * (uint16_t)g_elapsedTicks / 236;
			{
				int randomY = (uint16_t)GameRand() % 1500 - 750;
				uint16_t currentTicks = (uint16_t)g_elapsedTicks;
				ticks = currentTicks;
				driftY = randomY * currentTicks / 236;
			}
			driftZ = ((uint16_t)GameRand() % 1500 - 750) * ticks / 236;
#ifdef XWA_MODERN
		}
#endif
		core = &g_objectTable[g_deathStarReactorCoreObjIdx];

		if ((unsigned int)g_deathStarReactorDestructionTimer > 0x834) {
			float driftDist;
			if (g_deathStarReactorCoreDriftDirZ + g_deathStarReactorCoreDriftDirY +
					g_deathStarReactorCoreDriftDirX ==
				0.0f) {
				pai_RotateLocalVectorToWorldScratchMaybeStatic(
					&g_objectTable[g_deathStarActiveSegmentObjIdx[activeSegmentSlotIdx]], 0, -32767, 0);
				g_deathStarReactorCoreDriftDirX = (float)g_rotatedX * 0.000030518509f;
				g_deathStarReactorCoreDriftDirY = (float)g_rotatedY * 0.000030518509f;
				g_deathStarReactorCoreDriftDirZ = (float)g_rotatedZ * 0.000030518509f;
			}
			ticks = (uint16_t)g_elapsedTicks;
#ifdef XWA_MODERN
			if (XwaModernFlightTiming_IsHighRate()) {
				g_deathStarReactorCoreDriftSpeed += (int16_t)XwaDeathStar_ScaleWithRemainder(
					3000, (uint16_t)g_elapsedTicks, 236,
					&g_xwaDeathStarReactor.reactorCoreDriftSpeedRemainder);
				driftDist = (float)(uint16_t)g_elapsedTicks * g_deathStarReactorCoreDriftSpeed / 236.0f;
				{
					double move;

					move = driftDist * g_deathStarReactorCoreDriftDirX +
						   g_xwaDeathStarReactor.reactorCoreDirectedDriftRemainder[0];
					driftX = (int)move;
					g_xwaDeathStarReactor.reactorCoreDirectedDriftRemainder[0] = move - driftX;
					move = driftDist * g_deathStarReactorCoreDriftDirY +
						   g_xwaDeathStarReactor.reactorCoreDirectedDriftRemainder[1];
					driftY = (int)move;
					g_xwaDeathStarReactor.reactorCoreDirectedDriftRemainder[1] = move - driftY;
					move = driftDist * g_deathStarReactorCoreDriftDirZ +
						   g_xwaDeathStarReactor.reactorCoreDirectedDriftRemainder[2];
					driftZ = (int)move;
					g_xwaDeathStarReactor.reactorCoreDirectedDriftRemainder[2] = move - driftZ;
				}
			} else {
				g_deathStarReactorCoreDriftSpeed += (int16_t)(3000 * (uint16_t)g_elapsedTicks / 236);
				driftDist = (float)((uint16_t)g_elapsedTicks * g_deathStarReactorCoreDriftSpeed / 236);
				driftX = (int)(int64_t)(driftDist * g_deathStarReactorCoreDriftDirX);
				driftY = (int)(int64_t)(driftDist * g_deathStarReactorCoreDriftDirY);
				driftZ = (int)(int64_t)(driftDist * g_deathStarReactorCoreDriftDirZ);
			}
#else
			g_deathStarReactorCoreDriftSpeed += (int16_t)(3000 * (uint16_t)g_elapsedTicks / 236);
			driftDist = (float)((uint16_t)g_elapsedTicks * g_deathStarReactorCoreDriftSpeed / 236);
			driftX = (int)(int64_t)(driftDist * g_deathStarReactorCoreDriftDirX);
			driftY = (int)(int64_t)(driftDist * g_deathStarReactorCoreDriftDirY);
			driftZ = (int)(int64_t)(driftDist * g_deathStarReactorCoreDriftDirZ);
#endif
		}

		if ((unsigned int)g_deathStarReactorDestructionTimer > 0x76C) {
			MobileObject* mobj;

#ifdef XWA_MODERN
			if (XwaModernFlightTiming_IsHighRate()) {
				core->pitch += (Q16Angle)XwaDeathStar_ScaleWithRemainder(
					-640, ticks, 236, &g_xwaDeathStarReactor.reactorCorePitchRemainder);
			} else {
				core->pitch += -640 * ticks / 236;
			}
#else
			core->pitch += -640 * ticks / 236;
#endif
			mobj = core->mobj;
			if (mobj) {
				mobj->orientMatrixDirty = 1;
				core->mobj->moveVectorDirty = 1;
			}
		}

		core->world_x += driftX;
		core->world_y += driftY;
		core->world_z += driftZ;
	}
}

// FUNCTION: XWA 0x429D80
// Allocate a transient explosion/effect object (genus 13), initialize its mobile
// state, play a random explosion SFX + impact force-feedback, and apply radius damage
// scaled from instanceExtent. Returns the new object index, or 0xFFFF if none free.
unsigned int DeathStarTunnel_SpawnExplosionEffectObject(ObjectTypeId explosionObjectType,
														unsigned int instanceExtent) {
	unsigned int objIdx = Object_AllocSlotForGenus(0xDu);
	ObjectRecord* obj;

	if (objIdx == 0xFFFF)
		return 0xFFFF;

	DeathStar_InitMobileObjectForType(explosionObjectType, objIdx);
	obj = &g_objectTable[objIdx];

	obj->objectType = explosionObjectType;
	obj->genusId = 13;
	obj->mobj->state = 5;
	obj->typeSpecificByte[0] = 1;
	obj->mobj->framesAlive = 0;
	obj->mobj->lifetimeTimer = 0;
	obj->mobj->sourceObjIdx = -1;
	obj->mobj->speed = 0;
	obj->mobj->speedRemainder = 0;
	obj->mobj->moveVectorDirty = 1;
	obj->mobj->orientMatrixDirty = 1;
	obj->mobj->instanceExtent = instanceExtent;
	obj->mobj->rollImpulseRate = 0;
	obj->pitch = 0;
	obj->yaw = 0;
	obj->roll = 0;
	obj->angleD = 0;

	fsfx_PlaySound((uint16_t)GameRand() % 3 + 166, objIdx, g_localPlayer);
	ForceFeedback_PlayProximityEffectForObject(1, objIdx);
	collide_ApplyDefaultProximityDamage(objIdx, instanceExtent >> 6, 0xFFFF);
	return objIdx;
}

// FUNCTION: XWA 0x429E90
void DeathStar_UpdateLaserChamberFiring(int16_t currentSegmentIdx, int16_t triggerSegmentIdx) {
	int previousFireTimer;
	int slotIdx;

	(void)currentSegmentIdx;
	(void)triggerSegmentIdx;

	if (g_deathStarLaserCooldownTimer > 0) {
		g_deathStarLaserCooldownTimer -= (int)(uint16_t)g_elapsedTicks;
		DeathStar_UpdateLaserEffectSegments(0);
		return;
	}

	previousFireTimer = g_deathStarLaserFireTimer;
	g_deathStarLaserFireTimer += (int)(uint16_t)g_elapsedTicks;

	if (g_deathStarLaserFireTimer < 944) {
		if (previousFireTimer == 0) {
			int worldX;
			int worldY;
			int worldZ;

			for (slotIdx = 0; slotIdx < g_deathStarLaserEffectSlotCount; ++slotIdx) {
				ObjectRecord* object;

				object = &g_objectTable[g_deathStarLaserEffectSlots[slotIdx].objectIdx];
				if (object->objectType != OBJ_None &&
					object->objectSignature == g_deathStarLaserEffectSlots[slotIdx].objectSignature) {
					object->objectType = OBJ_None;
				}
			}

			g_deathStarLaserEffectSlotCount = 0;
			DeathStar_ProjectPlayerOntoLaserChamberAxis(&worldX, &worldY, &worldZ);
			fsfx_PlaySfxAtWorldPosition(58u, 0.5f, worldX, worldY, worldZ, g_localPlayer);
		}

		DeathStar_UpdateLaserEffectSegments(0);
		return;
	}

	if (g_deathStarLaserFireTimer < 1416) {
		DeathStar_UpdateLaserEffectSegments(1);

		for (slotIdx = 0; slotIdx < g_deathStarLaserEffectSlotCount; ++slotIdx) {
			FlightLight_AppendScenePointLightForObject(
				&g_objectTable[g_deathStarLaserEffectSlots[slotIdx].objectIdx]);
		}
		return;
	}

	if (g_deathStarLaserFireTimer < 2124) {
		DeathStar_UpdateLaserEffectSegments(0);
		return;
	}

	DeathStar_UpdateLaserEffectSegments(0);
	g_deathStarLaserFireTimer = 0;
	g_deathStarLaserCooldownTimer = 4248;
}

// FUNCTION: XWA 0x42A010
void DeathStar_UpdateLaserEffectSegments(int extendBeam) {
	int slotIdx;
	char spawnedSegments;

	spawnedSegments = 0;
	for (slotIdx = 0; slotIdx < g_deathStarLaserEffectSlotCount; ++slotIdx) {
		ObjectRecord* object;

		object = &g_objectTable[g_deathStarLaserEffectSlots[slotIdx].objectIdx];
		if (object->objectType == OBJ_None ||
			object->objectSignature != g_deathStarLaserEffectSlots[slotIdx].objectSignature) {
			memmove(&g_deathStarLaserEffectSlots[slotIdx], &g_deathStarLaserEffectSlots[slotIdx + 1],
					(size_t)(g_deathStarLaserEffectSlotCount - slotIdx - 1) *
						sizeof(g_deathStarLaserEffectSlots[0]));
			--g_deathStarLaserEffectSlotCount;
			--slotIdx;
		}
	}

	if ((uint8_t)extendBeam && g_deathStarLaserEffectSlotCount != 0) {
		unsigned int segmentLength;
		unsigned int beamDistance;

		segmentLength = collide_roughdistance3d(g_deathStarLaserChamberDirX, g_deathStarLaserChamberDirY,
												g_deathStarLaserChamberDirZ);
		beamDistance = collide_roughdistance3d(
			g_objectTable[g_deathStarLaserEffectSlots[g_deathStarLaserEffectSlotCount - 1].objectIdx]
					.world_x -
				g_deathStarLaserChamberX,
			g_objectTable[g_deathStarLaserEffectSlots[g_deathStarLaserEffectSlotCount - 1].objectIdx]
					.world_y -
				g_deathStarLaserChamberY,
			g_objectTable[g_deathStarLaserEffectSlots[g_deathStarLaserEffectSlotCount - 1].objectIdx]
					.world_z -
				g_deathStarLaserChamberZ);
		if (beamDistance >= segmentLength) {
			DeathStar_SpawnLaserGlowSegment();
			DeathStar_SpawnLaserInternalSegment();
			spawnedSegments = 1;
		}
	} else if ((uint8_t)extendBeam) {
		DeathStar_SpawnLaserGlowSegment();
		DeathStar_SpawnLaserInternalSegment();
		spawnedSegments = 1;
	}

	for (slotIdx = 0; slotIdx < g_deathStarLaserEffectSlotCount; ++slotIdx) {
		if (g_objectTable[g_deathStarLaserEffectSlots[slotIdx].objectIdx].objectType ==
			OBJ_LightingEffectTextureGroup1000) {
			g_objectTable[g_deathStarLaserEffectSlots[slotIdx].objectIdx].typeSpecificByte[0] = 1;
		}
	}

	if (g_players[g_localPlayer].objectIndex != 0xffff) {
		int playerObjIdx;
		int playerWorldX;
		int playerWorldY;
		int playerWorldZ;
		int projectedX;
		int projectedY;

		playerObjIdx = g_players[g_localPlayer].objectIndex;
		playerWorldX = g_objectTable[playerObjIdx].world_x;
		playerWorldY = g_objectTable[playerObjIdx].world_y;
		playerWorldZ = g_objectTable[playerObjIdx].world_z;

		DeathStar_ProjectPlayerOntoLaserChamberAxis(&projectedX, &projectedY, &extendBeam);
		if (g_deathStarLaserFireTimer > 944 && g_deathStarLaserFireTimer < 1416) {
			int distanceFromBeam;

			distanceFromBeam = collide_roughdistance3d(playerWorldX - projectedX, playerWorldY - projectedY,
													   playerWorldZ - extendBeam);
			if (distanceFromBeam < 2048) {
				collide_damagecraft(playerObjIdx, 0xffffu, 0xfffffffdu,
									(unsigned int)((2048 - distanceFromBeam) / 16), 0);
			}
		}

		if (spawnedSegments) {
			fsfx_PlaySfxAtWorldPosition(171u, 1.0f, projectedX, projectedY, extendBeam, g_localPlayer);
		}
	}
}

// FUNCTION: XWA 0x42A270
uint16_t DeathStar_SpawnLaserGlowSegment(void) {
	DeathStarSegmentDef* chamberSegment;
	unsigned int objectIdx;
	ObjectRecord* object;
	MobileObject* mobj;
	int slotIdx;
	DeathStarLaserEffectSlot* previousSlot;
	uint16_t objectSignature;
	int fireTimer;

	chamberSegment = &g_deathStarSegmentSets[g_deathStarLaserChamberSegmentSetIdx]
						  .segments[(int16_t)g_deathStarLaserChamberSegmentIdx];
	slotIdx = 0;

	if (g_deathStarLaserEffectSlotCount == 10) {
		g_objectTable[g_deathStarLaserEffectSlots[0].objectIdx].objectType = OBJ_None;
		memmove(g_deathStarLaserEffectSlots, &g_deathStarLaserEffectSlots[1],
				9 * sizeof(g_deathStarLaserEffectSlots[0]));
		--g_deathStarLaserEffectSlotCount;
	}

	objectIdx = (uint16_t)Object_AllocSlotForGenus(GENUS_NpcProjectile);
	if (objectIdx == 0xffffu) {
		fireTimer = g_deathStarLaserFireTimer;
		objectIdx = g_elapsedTicks;
		g_deathStarLaserFireTimer = fireTimer - (int)objectIdx;
		return (uint16_t)objectIdx;
	}

	{
		uint16_t nextObjectSignature;

		nextObjectSignature = g_nextObjectSignature;
		object = &g_objectTable[objectIdx];
		object->objectSignature = nextObjectSignature;
		++g_nextObjectSignature;
	}
	if (g_nextObjectSignature == 0) {
		g_nextObjectSignature = 2;
	}

	object->objectType = OBJ_LightingEffectTextureGroup1000;
	object->genusId = GENUS_Explosion;
	object->typeSpecificByte[0] = 1;

	if (g_deathStarLaserEffectSlotCount > slotIdx) {
		previousSlot = &g_deathStarLaserEffectSlots[g_deathStarLaserEffectSlotCount - 1];
		if (g_objectTable[previousSlot->objectIdx].objectType == OBJ_DSLaserInternal) {
			object->world_x = g_objectTable[previousSlot->objectIdx].world_x + g_deathStarLaserChamberDirX;
			object->world_y = g_objectTable[previousSlot->objectIdx].world_y + g_deathStarLaserChamberDirY;
			object->world_z = g_objectTable[previousSlot->objectIdx].world_z + g_deathStarLaserChamberDirZ;
		} else {
			object->world_x = g_objectTable[previousSlot->objectIdx].world_x;
			object->world_y = g_objectTable[previousSlot->objectIdx].world_y;
			object->world_z = g_objectTable[previousSlot->objectIdx].world_z;
		}
	} else {
		object->world_x = g_deathStarLaserChamberX;
		object->world_y = g_deathStarLaserChamberY;
		object->world_z = g_deathStarLaserChamberZ;
	}

	object->yaw = chamberSegment->yaw;
	object->pitch = chamberSegment->pitch;

	object->mobj->prevWorldX = object->world_x;
	mobj = object->mobj;
	mobj->prevWorldY = object->world_y;
	mobj->prevWorldZ = object->world_z;
	mobj->instanceExtent = g_deathStarLaserGlowExtent;
	mobj->lifetimeTimer = 255;
	mobj->framesAlive = (uint16_t)slotIdx;
	mobj->speedRemainder = (uint16_t)slotIdx;
	mobj->speed = 6000;
	mobj->moveVectorDirty = 1;
	mobj->orientMatrixDirty = 1;

	slotIdx = g_deathStarLaserEffectSlotCount;
	g_deathStarLaserEffectSlots[slotIdx].objectIdx = objectIdx;
	objectSignature = g_objectTable[objectIdx].objectSignature;
	g_deathStarLaserEffectSlots[slotIdx].objectSignature = objectSignature;
	g_deathStarLaserEffectSlotCount = slotIdx + 1;

	return objectSignature;
}

// FUNCTION: XWA 0x42A4B0
uint16_t DeathStar_SpawnLaserInternalSegment(void) {
	DeathStarSegmentDef* chamberSegment;
	unsigned int objectIdx;
	ObjectRecord* object;
	MobileObject* mobj;
	int slotIdx;
	ObjectTypeId laserObjectType;
	DeathStarLaserEffectSlot* previousSlot;
	uint16_t objectSignature;
	int fireTimer;

	chamberSegment = &g_deathStarSegmentSets[g_deathStarLaserChamberSegmentSetIdx]
						  .segments[(int16_t)g_deathStarLaserChamberSegmentIdx];
	slotIdx = 0;

	if (g_deathStarLaserEffectSlotCount == 10) {
		g_objectTable[g_deathStarLaserEffectSlots[0].objectIdx].objectType = OBJ_None;
		memmove(g_deathStarLaserEffectSlots, &g_deathStarLaserEffectSlots[1],
				9 * sizeof(g_deathStarLaserEffectSlots[0]));
		--g_deathStarLaserEffectSlotCount;
	}

	objectIdx = Object_AllocSlotForGenus(GENUS_NpcProjectile);
	if (objectIdx == 0xffffu) {
		fireTimer = g_deathStarLaserFireTimer;
		objectIdx = g_elapsedTicks;
		g_deathStarLaserFireTimer = fireTimer - (int)objectIdx;
		return (uint16_t)objectIdx;
	}

	object = &g_objectTable[objectIdx];
	object->objectSignature = g_nextObjectSignature++;
	if (g_nextObjectSignature == 0) {
		g_nextObjectSignature = 2;
	}

	laserObjectType = OBJ_DSLaserInternal;
	object->genusId = GENUS_NpcProjectile;
	object->objectType = laserObjectType;

	if (g_deathStarLaserEffectSlotCount > slotIdx) {
		previousSlot = &g_deathStarLaserEffectSlots[g_deathStarLaserEffectSlotCount - 1];
		if (g_objectTable[previousSlot->objectIdx].objectType == laserObjectType) {
			object->world_x = g_objectTable[previousSlot->objectIdx].world_x + g_deathStarLaserChamberDirX;
			object->world_y = g_objectTable[previousSlot->objectIdx].world_y + g_deathStarLaserChamberDirY;
			object->world_z = g_objectTable[previousSlot->objectIdx].world_z + g_deathStarLaserChamberDirZ;
		} else {
			object->world_x = g_objectTable[previousSlot->objectIdx].world_x;
			object->world_y = g_objectTable[previousSlot->objectIdx].world_y;
			object->world_z = g_objectTable[previousSlot->objectIdx].world_z;
		}
	} else {
		object->world_x = g_deathStarLaserChamberX;
		object->world_y = g_deathStarLaserChamberY;
		object->world_z = g_deathStarLaserChamberZ;
	}

	object->yaw = chamberSegment->yaw;
	object->pitch = chamberSegment->pitch;
	object->typeSpecificWord = (uint16_t)slotIdx;

	mobj = object->mobj;
	mobj->prevWorldX = object->world_x;
	mobj->prevWorldY = object->world_y;
	mobj->prevWorldZ = object->world_z;
	mobj->state = 1;
	mobj->damageAmount = 1000000;
	mobj->framesAlive = (uint16_t)slotIdx;
	mobj->lifetimeTimer = 255;
	mobj->speed = 6000;
	mobj->speedRemainder = (uint16_t)slotIdx;
	mobj->moveVectorDirty = 1;
	mobj->orientMatrixDirty = 1;

	slotIdx = g_deathStarLaserEffectSlotCount;
	g_deathStarLaserEffectSlots[slotIdx].objectIdx = objectIdx;
	objectSignature = object->objectSignature;
	g_deathStarLaserEffectSlotCount = slotIdx + 1;
	g_deathStarLaserEffectSlots[slotIdx].objectSignature = objectSignature;

	return objectSignature;
}

// FUNCTION: XWA 0x42A6F0
void DeathStar_ProjectPlayerOntoLaserChamberAxis(int* outX, int* outY, int* outZ) {
	int playerObjIdx;
	int laserLengthScale;
	int laserLengthScaleSq;
	int dirX;
	int dirY;
	int dirZ;
	int playerDeltaX;
	int playerDeltaY;
	int playerDeltaZ;
	int dot;

	playerObjIdx = g_players[g_localPlayer].objectIndex;
	if (playerObjIdx == 0xffff) {
		return;
	}

	laserLengthScale = ModelBounds_GetSizeY(OBJ_DSLaserInternal) >> 7;
	laserLengthScaleSq = laserLengthScale * laserLengthScale;

	dirX = g_deathStarLaserChamberDirX >> 6;
	dirY = g_deathStarLaserChamberDirY >> 6;
	dirZ = g_deathStarLaserChamberDirZ >> 6;

	playerDeltaX = (g_objectTable[playerObjIdx].world_x - g_deathStarLaserChamberX) >> 6;
	playerDeltaY = (g_objectTable[playerObjIdx].world_y - g_deathStarLaserChamberY) >> 6;
	playerDeltaZ = (g_objectTable[playerObjIdx].world_z - g_deathStarLaserChamberZ) >> 6;
	dot = dirX * playerDeltaX + dirZ * playerDeltaZ + dirY * playerDeltaY;

	*outX = g_deathStarLaserChamberX + ((dirX * dot / laserLengthScaleSq) << 6);
	*outY = g_deathStarLaserChamberY + ((dirY * dot / laserLengthScaleSq) << 6);
	*outZ = g_deathStarLaserChamberZ + ((dirZ * dot / laserLengthScaleSq) << 6);
}

// FUNCTION: XWA 0x42A7E0
void DeathStar_SpawnLaserPowerSourceObject(void) {
	int slot;

	slot = Object_FindFreeMissionSlot();
	g_deathStarLaserPowerSourceObjIdx = slot;
	if (slot != 0xffffu) {
		ObjectRecord* object;
		DeathStarSegmentDef* segment;
		int byteIdx;

		object = &g_objectTable[slot];
		object->flightGroupIdx = g_deathStarTankPipeBlueFgIdx;
		object->regionIdx = 0;
		object->roll = 0;
		object->angleD = 0;
		object->typeSpecificWord = 4;
		for (byteIdx = 0; byteIdx < 2; ++byteIdx) {
			object->typeSpecificByte[byteIdx] = 0;
		}
		object->playerOwnerIdx = -1;
		object->mobj = 0;
		object->objectType = OBJ_DSLaserPowerSource;
		object->genusId = (ModelGenusId)g_objectTypes[OBJ_DSLaserPowerSource].genusId;

#ifdef XWA_MODERN
		if (g_deathStarSegmentSets[2].segments == NULL || g_deathStarSegmentSets[2].count == 0) {
			segment = NULL;
		} else {
			segment = &g_deathStarSegmentSets[2].segments[g_deathStarSegmentSets[2].count - 1];
		}
#else
		segment = &g_deathStarSegmentSets[2].segments[g_deathStarSegmentSets[2].count - 1];
#endif
		if (segment != NULL) {
			int offsetX;
			int offsetY;
			int offsetZ;

			DeathStar_ComputeSegmentPointOffset(segment, 4u, DEATH_STAR_SEGMENT_POINT_KIND_ATTACH, &offsetX,
												&offsetY, &offsetZ);
			object->world_x = segment->worldX + offsetX;
			object->world_y = segment->worldY + offsetY;
			object->world_z = segment->worldZ + offsetZ;
			object->yaw = segment->yaw;
			object->pitch = segment->pitch;
		} else {
			object->objectType = OBJ_None;
			g_deathStarLaserPowerSourceObjIdx = 0;
		}
	}
}

// FUNCTION: XWA 0x42A8D0
void DeathStar_UpdateTunnelExitSegment(int16_t currentSegmentIdx, int16_t triggerSegmentIdx) {
	if (currentSegmentIdx == triggerSegmentIdx) {
		ObjectRecord* playerObj;
		ObjectRecord* segmentObj;

		playerObj = &g_objectTable[g_deathStarPlayerObjIdx];
		segmentObj = &g_objectTable[g_deathStarActiveSegmentObjIdx[triggerSegmentIdx]];
		if (collide_roughdistance3d(playerObj->world_x - segmentObj->world_x,
									playerObj->world_y - segmentObj->world_y,
									playerObj->world_z - segmentObj->world_z) < 0x6a72) {
			g_flightMissionEndPending = 1;
		}
	}
}

// FUNCTION: XWA 0x42A940
void DeathStar_SetOrderWaypointFromSegmentPoint(int objectIdx, uint16_t segmentPointIdx, int pointKind,
												uint8_t flightGroupIdx, int orderSlot, int waypointSlot) {
	ObjectRecord* object;
	DeathStarSegmentDef segmentDef;
	int offsetX;
	int offsetY;
	int offsetZ;
	XwaWaypoint* waypoint;

	object = &g_objectTable[objectIdx];
	segmentDef.objectType = object->objectType;
	segmentDef.yaw = object->yaw;
	segmentDef.pitch = object->pitch;
	segmentDef.worldX = object->world_x;
	segmentDef.worldY = object->world_y;
	segmentDef.worldZ = object->world_z;

	DeathStar_ComputeSegmentPointOffset(&segmentDef, segmentPointIdx, pointKind, &offsetX, &offsetY,
										&offsetZ);

	waypoint = &g_missionFlightGroups[flightGroupIdx].fg.orders[orderSlot].waypoints[waypointSlot];
	waypoint->x = (int16_t)((segmentDef.worldX + offsetX) >> 8);
	waypoint->y = (int16_t)(-(segmentDef.worldY + offsetY) >> 8);
	waypoint->z = (int16_t)((segmentDef.worldZ + offsetZ) >> 8);
}

// FUNCTION: XWA 0x42AA30
int DeathStar_SpawnReactorDebrisGirders(void) {
	DeathStarSegmentDef* segment;
	int distance;
	int savedDistance;
	int offsetX;
	int offsetY;
	int offsetZ;
	int result;

	segment = &g_deathStarSegmentSets[3].segments[g_deathStarSegmentSets[3].count - 2];
	DeathStar_ComputeSegmentPointOffset(segment, 4u, DEATH_STAR_SEGMENT_POINT_KIND_ATTACH, &offsetX, &offsetY,
										&offsetZ);

	distance = 0;
	savedDistance = distance;
	do {
		result = Object_FindFreeMissionSlot();
		if (result != 0xffff) {
			int objectIdx;
			int clearIdx;
			int randomYaw;
			int randomPitch;
			int worldZ;
			int* worldX;
			int* worldY;
			Q16Angle* yaw;
			Q16Angle* pitch;

			objectIdx = result;
			g_objectTable[objectIdx].objectType = OBJ_DSGirder;
			g_objectTable[objectIdx].genusId =
				(ModelGenusId)g_objectTypes[(uint16_t)g_objectTable[result].objectType].genusId;
			g_objectTable[objectIdx].world_x = segment->worldX + offsetX;
			g_objectTable[objectIdx].world_y = segment->worldY + offsetY;
			g_objectTable[objectIdx].world_z = segment->worldZ + offsetZ;
			g_objectTable[objectIdx].yaw = (Q16Angle)(segment->yaw - 2048);
			g_objectTable[objectIdx].pitch = segment->pitch;
			g_objectTable[objectIdx].flightGroupIdx = g_deathStarGeneratedObjectFgIdx;
			g_objectTable[objectIdx].regionIdx = 0;
			g_objectTable[objectIdx].roll = 0;
			g_objectTable[objectIdx].angleD = 0;
			for (clearIdx = 0; clearIdx < 2; ++clearIdx) {
				g_objectTable[objectIdx].typeSpecificByte[clearIdx] = 0;
			}
			g_objectTable[objectIdx].playerOwnerIdx = -1;
			g_objectTable[objectIdx].mobj = 0;

			worldZ = g_objectTable[objectIdx].world_z;
			worldZ += distance - 900;
			g_objectTable[objectIdx].world_z = worldZ;
			worldX = &g_objectTable[objectIdx].world_x;
			*worldX += 300 - ((uint16_t)GameRand() % 150);
			worldY = &g_objectTable[objectIdx].world_y;
			*worldY += 300 - ((uint16_t)GameRand() % 150);
			yaw = &g_objectTable[objectIdx].yaw;
			randomYaw = abs((int)(uint16_t)GameRand());
			randomYaw &= 0x3fff;
			randomYaw = abs(randomYaw);
			*yaw = (Q16Angle)(*yaw + 0x8000 - randomYaw);
			pitch = &g_objectTable[objectIdx].pitch;
			randomPitch = abs((int)(uint16_t)GameRand());
			randomPitch &= 0x3fff;
			randomPitch = abs(randomPitch);
			*pitch = (Q16Angle)(*pitch + 0x8000 - randomPitch);
			distance = savedDistance;
			g_objectTable[objectIdx].typeSpecificWord = 100;
			result = randomPitch;
		}
		distance += 300;
		savedDistance = distance;
	} while (distance < 2100);

	return result;
}

// FUNCTION: XWA 0x42AC60
void DeathStar_ApplyFollowSeparationOffset(int objectIdx, int followSlotIdx) {
	int previousObjIdx;
	MobileObject* mobj;
	int distance;
	int separation;

	if (followSlotIdx == 0) {
		previousObjIdx = g_deathStarFollowLeaderObjIdx;
	} else {
		previousObjIdx = g_deathStarFollowChainSlots[followSlotIdx - 1].objectIdx;
	}

	if (previousObjIdx == 0xffff) {
		return;
	}

	mobj = g_objectTable[objectIdx].mobj;
	distance =
		collide_roughdistance3d(g_objectTable[objectIdx].world_x - g_objectTable[previousObjIdx].world_x,
								g_objectTable[objectIdx].world_y - g_objectTable[previousObjIdx].world_y,
								g_objectTable[objectIdx].world_z - g_objectTable[previousObjIdx].world_z);
	if (distance >= 1000) {
		return;
	}

	separation = 1000 - distance;
	switch (followSlotIdx & 3) {
		case 0:
			g_objectTable[objectIdx].world_x += separation * mobj->cachedUpX / 0x7fff / 3;
			g_objectTable[objectIdx].world_y += separation * mobj->cachedUpY / 0x7fff / 3;
			g_objectTable[objectIdx].world_z += separation * mobj->cachedUpZ / 0x7fff / 3;
			return;

		case 1:
			g_objectTable[objectIdx].world_x += separation * mobj->cachedSideX / 0x7fff / 2;
			g_objectTable[objectIdx].world_y += separation * mobj->cachedSideY / 0x7fff / 2;
			g_objectTable[objectIdx].world_z += separation * mobj->cachedSideZ / 0x7fff / 2;
			break;

		case 2:
			g_objectTable[objectIdx].world_x += -separation * mobj->cachedUpX / 0x7fff / 3;
			g_objectTable[objectIdx].world_y += -separation * mobj->cachedUpY / 0x7fff / 3;
			g_objectTable[objectIdx].world_z += -separation * mobj->cachedUpZ / 0x7fff / 3;
			return;

		case 3:
			g_objectTable[objectIdx].world_x += -separation * mobj->cachedSideX / 0x7fff / 2;
			g_objectTable[objectIdx].world_y += -separation * mobj->cachedSideY / 0x7fff / 2;
			g_objectTable[objectIdx].world_z += -separation * mobj->cachedSideZ / 0x7fff / 2;
			break;
	}
}

// FUNCTION: XWA 0x493AD0
void DeathStar_SelectSuperlaserTarget(int preferredTargetObjIdx) {
	uint32_t scanObjIdx;
	int bestExtent;

	bestExtent = -1;
	if (g_deathStarSuperlaserRegions[regionIdx].shotActive) {
		return;
	}

	if (preferredTargetObjIdx == 0xffff) {
		if (g_deathStarSuperlaserRegions[regionIdx].targetFlightGroupCount != 0 &&
			g_deathStarSuperlaserRegions[regionIdx].nextTargetFlightGroupIndex <
				g_deathStarSuperlaserRegions[regionIdx].targetFlightGroupCount) {
			scanObjIdx = 1;
			do {
				uint32_t targetScanObjIdx;
				const int targetFgIdx = g_deathStarSuperlaserRegions[regionIdx]
											.targetFlightGroupIds[g_deathStarSuperlaserRegions[regionIdx]
																	  .nextTargetFlightGroupIndex];

				for (targetScanObjIdx = g_activeRegionObjectSlotStart;
					 targetScanObjIdx < g_activeRegionCraftObjectSlotEnd; ++targetScanObjIdx) {
					if (g_objectTable[targetScanObjIdx].flightGroupIdx == targetFgIdx) {
						break;
					}
				}

				if (targetScanObjIdx != g_activeRegionCraftObjectSlotEnd) {
					preferredTargetObjIdx = (int)targetScanObjIdx;
					scanObjIdx = 0;
				}
				++g_deathStarSuperlaserRegions[regionIdx].nextTargetFlightGroupIndex;
			} while (scanObjIdx != 0 && g_deathStarSuperlaserRegions[regionIdx].nextTargetFlightGroupIndex <
											g_deathStarSuperlaserRegions[regionIdx].targetFlightGroupCount);
		}

		if (preferredTargetObjIdx == 0xffff) {
			for (scanObjIdx = g_activeRegionObjectSlotStart; scanObjIdx < g_activeRegionCraftObjectSlotEnd;
				 ++scanObjIdx) {
				int maxBoundsExtent;
				int worldX;
				int* worldY;
				int* worldZ;
				int emitterOffsetX;
				int emitterOffsetY;
				int emitterOffsetZ;
				float invDistance;
				float extent;
				float deltaY;
				float deltaZ;
				float deltaX;

				if (g_objectTable[scanObjIdx].objectType == OBJ_None) {
					continue;
				}
				if (g_missionFlightGroups[g_objectTable[scanObjIdx].flightGroupIdx].fg.iff == 1) {
					continue;
				}

				switch (g_objectTable[scanObjIdx].genusId) {
					case GENUS_Fighter:
					case GENUS_Transport:
					case GENUS_Utility:
					case GENUS_Freighter:
					case GENUS_Starship:
					case GENUS_Platform:
					case GENUS_SatelliteBuoy:
					case GENUS_LargeScenery:
					case GENUS_Container:
					case GENUS_PilotDroid:
					case GENUS_WeaponEmplacement:
						break;
					default:
						continue;
				}

				maxBoundsExtent =
					(int)g_objectTypes[(uint16_t)g_objectTable[scanObjIdx].objectType].maxBoundsExtent;
				if (maxBoundsExtent <= bestExtent) {
					continue;
				}

				worldX = g_objectTable[scanObjIdx].world_x;
				worldY = &g_objectTable[scanObjIdx].world_y;
				worldZ = &g_objectTable[scanObjIdx].world_z;
				emitterOffsetX = g_deathStarSuperlaserRegions[regionIdx].emitterOffsetX;
				emitterOffsetY = g_deathStarSuperlaserRegions[regionIdx].emitterOffsetY;
				emitterOffsetZ = g_deathStarSuperlaserRegions[regionIdx].emitterOffsetZ;
				deltaX = (float)((double)worldX - (double)emitterOffsetX);
				deltaY = (float)((double)*worldY - (double)emitterOffsetY);
				deltaZ = (float)((double)*worldZ - (double)emitterOffsetZ);
				extent = (float)maxBoundsExtent;
				invDistance = (float)(1.0 / sqrt(deltaX * deltaX + deltaY * deltaY + deltaZ * deltaZ));

				g_collisionProbeWorldX = worldX - (int)(invDistance * deltaX * extent);
				g_collisionProbeWorldY = *worldY - (int)(invDistance * deltaY * extent);
				g_collisionProbeWorldZ = *worldZ - (int)(invDistance * deltaZ * extent);
				g_collisionSegmentStartWorldX = emitterOffsetX;
				g_collisionSegmentStartWorldY = emitterOffsetY;
				g_collisionSegmentStartWorldZ = emitterOffsetZ;

				if (collide_CheckSweptModelCollision(scanObjIdx, scanObjIdx) == 0) {
					preferredTargetObjIdx = (int)scanObjIdx;
					bestExtent =
						(int)g_objectTypes[(uint16_t)g_objectTable[scanObjIdx].objectType].maxBoundsExtent;
				}
			}
		}
	}

	if (preferredTargetObjIdx != 0xffff) {
		const int shotStartGameTime = g_gameTime;
		g_deathStarSuperlaserRegions[regionIdx].targetObjIdx = preferredTargetObjIdx;
		g_deathStarSuperlaserRegions[regionIdx].shotStartGameTime = shotStartGameTime;
		g_deathStarSuperlaserRegions[regionIdx].shotActive = 1;
	}
}

// FUNCTION: XWA 0x493E00
void DeathStar_FireSuperlaser(void) {
	enum { DEATH_STAR_LASER_PROJECTILE_IDX = OBJ_LaserImperialDS - OBJ_LaserRebel };

	PlayerData* player;
	int targetObjIdx;
	int savedTargetX;
	int savedTargetY;
	int savedTargetZ;
	float deltaX;
	float deltaY;
	float invDistance;
	float deltaZ;
	int moveX;
	int moveY;
	int moveZ;
	unsigned int laserObjIdx;
	WarheadGuidanceState* guidance;
	char debugMessage[32];

	targetObjIdx = g_deathStarSuperlaserRegions[regionIdx].targetObjIdx;
	sprintf(debugMessage, "ds %d  %d \n", targetObjIdx, g_objectTable[targetObjIdx].flightGroupIdx);
	OutputDebugStringA(debugMessage);
	if (targetObjIdx == 0xffff) {
		return;
	}

	player = &g_players[g_localPlayer];
	savedTargetX = player->viewState.savedTargetX;
	savedTargetY = player->viewState.savedTargetY;
	savedTargetZ = player->viewState.savedTargetZ;
#ifdef XWA_MODERN
	XwaCoop_SuperlaserOrigin(regionIdx, &savedTargetX, &savedTargetY, &savedTargetZ);
#endif

	g_deathStarSuperlaserRegions[regionIdx].beamStartX =
		savedTargetX + g_deathStarSuperlaserRegions[regionIdx].emitterOffsetX;
	g_deathStarSuperlaserRegions[regionIdx].beamStartY =
		savedTargetY + g_deathStarSuperlaserRegions[regionIdx].emitterOffsetY;
	g_deathStarSuperlaserRegions[regionIdx].beamStartZ =
		savedTargetZ + g_deathStarSuperlaserRegions[regionIdx].emitterOffsetZ;

	deltaX = (float)((double)g_objectTable[targetObjIdx].world_x -
					 (double)(savedTargetX + g_deathStarSuperlaserRegions[regionIdx].emitterOffsetX));
	deltaY = (float)((double)g_objectTable[targetObjIdx].world_y -
					 (double)(savedTargetY + g_deathStarSuperlaserRegions[regionIdx].emitterOffsetY));
	deltaZ = (float)((double)g_objectTable[targetObjIdx].world_z -
					 (double)(savedTargetZ + g_deathStarSuperlaserRegions[regionIdx].emitterOffsetZ));
	g_deathStarSuperlaserRegions[regionIdx].remainingDistance = (float)sqrt(
		(double)deltaX * (double)deltaX + (double)deltaY * (double)deltaY + (double)deltaZ * (double)deltaZ);
	invDistance = (float)(1.0 / (double)g_deathStarSuperlaserRegions[regionIdx].remainingDistance);
	deltaX *= invDistance;
	deltaY *= invDistance;
	deltaZ *= invDistance;

	g_deathStarSuperlaserRegions[regionIdx].pointLightX =
		(int)((g_deathStarSuperlaserRegions[regionIdx].remainingDistance -
			   (float)g_objectTypes[(uint16_t)g_objectTable[targetObjIdx].objectType].maxBoundsExtent) *
				  deltaX +
			  (float)g_deathStarSuperlaserRegions[regionIdx].beamStartX);
	g_deathStarSuperlaserRegions[regionIdx].pointLightY =
		(int)((g_deathStarSuperlaserRegions[regionIdx].remainingDistance -
			   (float)g_objectTypes[(uint16_t)g_objectTable[targetObjIdx].objectType].maxBoundsExtent) *
				  deltaY +
			  (float)g_deathStarSuperlaserRegions[regionIdx].beamStartY);
	g_deathStarSuperlaserRegions[regionIdx].pointLightZ =
		(int)((g_deathStarSuperlaserRegions[regionIdx].remainingDistance -
			   (float)g_objectTypes[(uint16_t)g_objectTable[targetObjIdx].objectType].maxBoundsExtent) *
				  deltaZ +
			  (float)g_deathStarSuperlaserRegions[regionIdx].beamStartZ);

	laserObjIdx = Object_AllocSlotForGenus(GENUS_NpcProjectile);
	if (laserObjIdx == 0xffffu) {
		laserObjIdx = g_playerProjectileSlotsTotal + g_sharedPlayerProjectileSlotsPerRegion +
					  g_projectileObjectSlotStart;
		while (laserObjIdx < g_projectileObjectSlotEnd) {
#ifdef XWA_MODERN
			if (laser_GetProjectileWarheadClass(g_objectTable[laserObjIdx].objectType) == 0 &&
#else
			if (g_projectileWarheadClassByType[(uint16_t)g_objectTable[laserObjIdx].objectType -
											   OBJ_LaserRebel] == 0 &&
#endif
				g_objectTable[laserObjIdx].mobj->team == 1) {
				break;
			}
			++laserObjIdx;
		}
	}
	if (laserObjIdx == g_projectileObjectSlotEnd) {
		return;
	}

	g_deathStarSuperlaserRegions[regionIdx].beamLightActive = 1;
	g_deathStarSuperlaserRegions[regionIdx].laserObjIdx = (int)laserObjIdx;
	g_objectTable[laserObjIdx].mobj->state = 1;
	g_objectTable[laserObjIdx].genusId = GENUS_NpcProjectile;
	g_objectTable[laserObjIdx].objectType = OBJ_LaserImperialDS;
	g_objectTable[laserObjIdx].regionIdx = (uint8_t)regionIdx;
	g_objectTable[laserObjIdx].mobj->framesAlive = 1;
	g_objectTable[laserObjIdx].mobj->sourceObjIdx = -1;
	g_objectTable[laserObjIdx].mobj->sourceObjectType = OBJ_DeathStarFireTextureGroup6250_Sprite000;
	g_objectTable[laserObjIdx].mobj->iff = 1;
#ifdef XWA_MODERN
	g_objectTable[laserObjIdx].world_x = g_deathStarSuperlaserRegions[regionIdx].beamStartX;
	g_objectTable[laserObjIdx].world_y = g_deathStarSuperlaserRegions[regionIdx].beamStartY;
	g_objectTable[laserObjIdx].world_z = g_deathStarSuperlaserRegions[regionIdx].beamStartZ;
#else
	g_objectTable[laserObjIdx].world_x = g_players[g_localPlayer].viewState.savedTargetX +
										 g_deathStarSuperlaserRegions[regionIdx].emitterOffsetX;
	g_objectTable[laserObjIdx].world_y = g_players[g_localPlayer].viewState.savedTargetY +
										 g_deathStarSuperlaserRegions[regionIdx].emitterOffsetY;
	g_objectTable[laserObjIdx].world_z = g_players[g_localPlayer].viewState.savedTargetZ +
										 g_deathStarSuperlaserRegions[regionIdx].emitterOffsetZ;
#endif
	moveX = (int)(deltaX * 32767.0f);
	moveY = (int)(deltaY * 32767.0f);
	moveZ = (int)(deltaZ * 32767.0f);
	g_objectTable[laserObjIdx].mobj->moveX = (int16_t)moveX;
	g_objectTable[laserObjIdx].mobj->moveY = (int16_t)moveY;
	g_objectTable[laserObjIdx].mobj->moveZ = (int16_t)moveZ;

	trig2_ctop((int16_t)moveX, (int16_t)moveY, (int16_t)moveZ);
	g_objectTable[laserObjIdx].yaw = trig2_xyangle;
	g_objectTable[laserObjIdx].pitch = targetPitch;
	g_objectTable[laserObjIdx].roll = 0;
	g_objectTable[laserObjIdx].angleD = 0;
	g_objectTable[laserObjIdx].mobj->moveVectorDirty = 0;
	g_objectTable[laserObjIdx].mobj->orientMatrixDirty = 1;
#ifdef XWA_MODERN
	g_objectTable[laserObjIdx].mobj->speed = (uint16_t)XwaWeaponStats_TypeValue(
		OBJ_DeathStarFireTextureGroup6250_Sprite000, OBJ_LaserImperialDS, XWA_WEAPON_STAT_SPEED,
		g_projectileSpeedByType[DEATH_STAR_LASER_PROJECTILE_IDX]);
	g_objectTable[laserObjIdx].mobj->damageAmount = XwaWeaponStats_TypeValue(
		OBJ_DeathStarFireTextureGroup6250_Sprite000, OBJ_LaserImperialDS, XWA_WEAPON_STAT_POWER,
		g_projectileDamageByType[DEATH_STAR_LASER_PROJECTILE_IDX]);
#else
	g_objectTable[laserObjIdx].mobj->speed = g_projectileSpeedByType[DEATH_STAR_LASER_PROJECTILE_IDX];
	g_objectTable[laserObjIdx].mobj->damageAmount = g_projectileDamageByType[DEATH_STAR_LASER_PROJECTILE_IDX];
#endif
#ifndef XWA_MODERN
	moveX = 236 * *(const int*)&g_projectileLifetimeSecondsByType[DEATH_STAR_LASER_PROJECTILE_IDX];
#else
	moveX = 236 * g_projectileLifetimeSecondsByType[DEATH_STAR_LASER_PROJECTILE_IDX];
#endif
	moveY = g_projectileLifetimeFracQ16ByType[DEATH_STAR_LASER_PROJECTILE_IDX];
	moveX += MATH2_fraction((uint16_t)moveY, 0x00ecu);
	g_objectTable[laserObjIdx].mobj->lifetimeTimer = (uint16_t)moveX;
	guidance = g_objectTable[laserObjIdx].mobj->pWarheadGuidance;
	guidance->homingTier = 0;
	guidance->targetObjIdx = 0xffffu;
	guidance->targetSignature = 0;
	guidance->targetComponentIdx = 0xffffu;
#ifdef XWA_MODERN
	guidance->minSpeed = (uint16_t)XwaWeaponStats_TypeValue(
		OBJ_DeathStarFireTextureGroup6250_Sprite000, OBJ_LaserImperialDS, XWA_WEAPON_STAT_SPEED,
		g_projectileSpeedByType[DEATH_STAR_LASER_PROJECTILE_IDX]);
#else
	guidance->minSpeed = g_projectileSpeedByType[DEATH_STAR_LASER_PROJECTILE_IDX];
#endif
	guidance->sourcePlayerIdx = -1;
}
