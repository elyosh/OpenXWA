#include "xwa/flight/hud/hud.h"
#include "xwa/flight/fediskio.h"
#include "xwa/flight/hangar.h"

#include "xwa/assets/file_io.h"
#include "xwa/assets/flight_model.h"
#include "xwa/assets/model_def.h"
#include "xwa/assets/model_mesh.h"
#include "xwa/assets/model_texture.h"
#include "xwa/assets/object_type_info.h"
#include "xwa/assets/sprite_resource.h"
#include "xwa/assets/string_table.h"
#include "xwa/audio/fsfx.h"
#include "xwa/console/console.h"
#include "xwa/flight/ai/pai.h"
#include "xwa/flight/ai/pai_plan.h"
#include "xwa/flight/ai/paifight.h"
#include "xwa/flight/ai/paiman.h"
#include "xwa/flight/ai/paiorder.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/flight_display.h"
#include "xwa/flight/flight_light.h"
#include "xwa/flight/flight_net.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/net_session.h"
#include "xwa/flight/object/collision.h"
#include "xwa/flight/object/damage.h"
#include "xwa/flight/player/player.h"
#include "xwa/flight/yard.h"
#include "xwa/frontend/frontend_color.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_mission.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/math/scalar.h"
#include "xwa/math/trig2.h"
#ifdef XWA_MODERN
#include "xwa_runtime/camera/exterior_hud.h"
#include "xwa_runtime/compat/bounded_text.h"
#include "xwa_runtime/models/component_strength.h"
#include "xwa_runtime/models/mission_settings.h"
#include "xwa_runtime/models/object_limits.h"
#include "xwa_runtime/models/stats_profiles.h"
#include "xwa_runtime/models/warhead_lock.h"
#include "xwa_runtime/models/weapon_stats.h"
#include "xwa_runtime/render/hud_target_marker.h"
#include "xwa_runtime/runtime/flight_task.h"
#include "xwa_runtime/snapshot/snapshot_hud.h"
#endif
#include "xwa/render/effects.h"
#include "xwa/render/renderer_internal.h"
#include "xwa/util/debug.h"
#include "xwa/util/string.h"
#include "xwa/util/time.h"
#include "xwa_runtime/compat/win32_api.h"
#include "xwa_runtime/models/gunner_seats.h"
#include "xwa_runtime/runtime/wide_arithmetic.h"
#include "xwa_runtime/timing/host_clock.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef XWA_MODERN
/* 0x9CF624 in the exe, the slot before g_strPressSpaceBar. We do not know yet
   which table the original reads here. */
extern char* g_goalAiLevelString_BiasedBase[];
#endif

#ifdef XWA_MODERN
#define HUD_PANE_PUSH(id_, x_, y_, w_, h_) XwaSnapshotHud_PushPane((id_), (x_), (y_), (w_), (h_))
#define HUD_RELATIVE_PANE_PUSH(id_, x_, y_, w_, h_)                                                          \
	XwaSnapshotHud_PushRelativePane((id_), (x_), (y_), (w_), (h_))
#define HUD_PANE_POP() XwaSnapshotHud_PopPane()
static int32_t g_hudCrtCameraDistance;
#else
#define HUD_PANE_PUSH(id_, x_, y_, w_, h_) ((void)0)
#define HUD_RELATIVE_PANE_PUSH(id_, x_, y_, w_, h_) ((void)0)
#define HUD_PANE_POP() ((void)0)
#endif

#ifdef XWA_MODERN
/* The port cuts the target name and status texts at the end of their arrays.
   See HUD_TARGET_TEXT_SIZE. */
#define HUD_TARGET_TEXT_COPY(out_, text_) XwaBoundedText_Copy((out_), sizeof(out_), (text_))
#define HUD_TARGET_TEXT_APPEND(out_, text_) XwaBoundedText_Append((out_), sizeof(out_), (text_))
#else
#define HUD_TARGET_TEXT_COPY(out_, text_) strcpy((out_), (text_))
#define HUD_TARGET_TEXT_APPEND(out_, text_) strcat((out_), (text_))
#endif

#ifdef XWA_MODERN
/* With the enhanced camera, the exterior view of the player's craft can show
   the full HUD. The HUD then treats it like the cockpit view, and the
   reticle follows the craft's nose, as when the player looks around. */
#define HUD_EXTERIOR_HIDES_HUD() XwaExteriorHud_HidesHud(g_localPlayer)
#define HUD_VISIBLE() XwaExteriorHud_HudVisible(g_localPlayer)
#define HUD_RETICLE_PROJECTED()                                                                              \
	(g_players[g_localPlayer].lookYawOffset || g_players[g_localPlayer].lookPitchOffset ||                   \
	 XwaExteriorHud_Shown(g_localPlayer))
#else
#define HUD_EXTERIOR_HIDES_HUD() g_players[g_localPlayer].viewState.externalCameraActive
#define HUD_VISIBLE() g_players[g_localPlayer].hudEnabled
#define HUD_RETICLE_PROJECTED()                                                                              \
	(g_players[g_localPlayer].lookYawOffset || g_players[g_localPlayer].lookPitchOffset)
#endif

// GLOBAL: XWA 0x5A99B4
const float g_hudCameraQ15ToFloatScale = 0.000030518499f;

// GLOBAL: XWA 0x9B6340
HudInFlightMessageRecord g_systemMessagePane;
// GLOBAL: XWA 0x9B63A0
HudInFlightMessageRecord g_flightGroupMessagePane;
// GLOBAL: XWA 0x7C9DC0
HudInFlightMessageRecord g_readyMessagePaneQueue[11];
// GLOBAL: XWA 0x6003B8
uint16_t g_messageLogWriteIndex = 0xffff;
// GLOBAL: XWA 0x782828
uint16_t g_messageLogTotalCount;
// GLOBAL: XWA 0x78282C
uint16_t g_messageLogWrapped;
// GLOBAL: XWA 0x8C1CDC
int g_messageLogFileWriteRequested;
// GLOBAL: XWA 0x6003BC
int g_flightMessagePaneLayoutInitSentinel = -1;
// GLOBAL: XWA 0x6937BC
int g_flightMessagePanesForceExpire;
// GLOBAL: XWA 0x7FFA3C
int g_unusedFlightMessagePaneLayoutScalar0;
// GLOBAL: XWA 0x7CA344
int g_unusedFlightMessagePaneLayoutScalar1;
// GLOBAL: XWA 0x7CA16C
int g_unusedFlightMessagePaneLayoutScalar2;
// GLOBAL: XWA 0x7FFD68
int g_unusedFlightMessagePaneLayoutScalar3;
// GLOBAL: XWA 0x7D4BCC
int g_unusedFlightMessagePaneLayoutScalar4;
// GLOBAL: XWA 0x7D4BC8
int g_unusedFlightMessagePaneLayoutScalar5;
// GLOBAL: XWA 0x8C1CD0
int g_unusedFlightMessagePaneLayoutScalar6;
// GLOBAL: XWA 0x7FFD64
int g_unusedFlightMessagePaneLayoutScalar7;
// GLOBAL: XWA 0x8053C4
int g_unusedFlightMessagePaneLayoutScalar8;
// GLOBAL: XWA 0x7CA6C0
int g_unusedFlightMessagePaneLayout505;
// GLOBAL: XWA 0x8BF38C
int g_unusedFlightMessagePaneLayout150;
// GLOBAL: XWA 0x808126
uint16_t g_unusedReadyMessagePaneInitialState = 0;
// GLOBAL: XWA 0x808134
int g_targetDescriptionMessageId;
// GLOBAL: XWA 0x9B6320
HudInFlightMessageRecord* g_messageLogRecords;
// GLOBAL: XWA 0x8C163C
MemoryHandle g_messageLogHandle;
// GLOBAL: XWA 0x80AD28
uint8_t g_readyMessageQueueCount;
// GLOBAL: XWA 0x808124
uint16_t g_pendingHudMessageVoiceSfxId;
// GLOBAL: XWA 0x91AC9C
uint16_t g_msgSenderIff;
// GLOBAL: XWA 0x5B6860
const uint8_t g_messageTextPrefixColorCodes[24] = {
	0x42, 0x4a, 0x46, 0x4e, 0x52, 0x45, 0x42, 0x52, 0x4a, 0x00, 0x00, 0x00,
	0x00, 0x00, 0x00, 0x00, 0x4a, 0x52, 0x46, 0x4e, 0x4a, 0x4e, 0x00, 0x00,
};
// GLOBAL: XWA 0x5B6878
const uint8_t g_messageSenderIffColorCodes[8] = {
	0x52, 0x4a, 0x46, 0x4e, 0x4a, 0x56, 0x00, 0x00,
};
#ifdef XWA_MODERN
const char g_messageLogLineFormat[] = "%s\t%d:%d:%d\n";
const char g_messageLogFileNameFormat[] = "msglog%d.txt";
#else
// GLOBAL: XWA 0x5B6898
const char g_messageLogLineFormat[] = "%s\t%ld:%ld:%ld\n";
// GLOBAL: XWA 0x5B68AC
const char g_messageLogFileNameFormat[] = "msglog%ld.txt";
#endif
// GLOBAL: XWA 0x80DB80
PlayerFlightTransientTimers g_playerFlightTransientTimers[8];
// GLOBAL: XWA 0x910788
uint16_t g_msgArgTable[4];
// GLOBAL: XWA 0x910E10
const char* g_msgPtrs[4];
// GLOBAL: XWA 0x68C8A0
uint8_t g_sceneBypassCockpitMask;
// GLOBAL: XWA 0x68C8A4
uint8_t g_savedHudCmdPanelEnabled;
// GLOBAL: XWA 0x78284C
int g_flightSwRotSpriteCoeffCacheValid;
// GLOBAL: XWA 0x8C1500
char outName[256];
// GLOBAL: XWA 0x5B6880
const uint8_t g_targetDescDesignationUsesRelationText[24] = {
	0, 0, 1, 1, 1, 1, 1, 1, 0, 0, 0, 1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 1, 0, 0,
};
// GLOBAL: XWA 0x7CA34C
int g_flightSystemMessagesEnabled;
// GLOBAL: XWA 0x8D9744
uint16_t g_replayViewMode;
// GLOBAL: XWA 0x9AEE60
char g_mfdCommandSecondaryTargetLabels[10][30];
// GLOBAL: XWA 0x9AF060
char g_mfdCommandPrimaryTargetLabels[7][30];
// GLOBAL: XWA 0x749ACC
int g_mfdCommandNodeSwitchColorChar;
// GLOBAL: XWA 0x5A97BC
const int g_mfdCommandSubMenuItemCount[6] = { 0, 8, 2, 8, 2, 5 };
// GLOBAL: XWA 0x5A97D4
const int g_mfdCommandSubMenuFirstItemIndex[6] = { 0, 8, 12, 20, 22, 27 };
// GLOBAL: XWA 0x5A9998
const float g_hudQuadBaseSize = 256.0f;
// GLOBAL: XWA 0x5A99BC
const float g_hudFpsAverageScale = 0.25f;
// GLOBAL: XWA 0x5A9AC4
const float g_hudPingIndicatorY = 225.0f;
// GLOBAL: XWA 0x5A9AC8
const float g_hudNetworkIndicatorX = 5.0f;
// GLOBAL: XWA 0x5A9ACC
const float g_hudLagIndicatorY = 230.0f;
// GLOBAL: XWA 0x5B5334
// Elements 0-11 default to enabled, matching the original's static data segment at
// 0x5B5334 (12 x {enabled=1}). The initial HUD state (e.g. the CMD/3D-CRT inset gated
// on element 0) relies on this; runtime setters only re-assert it on reload/refresh.
HudElementEnabled g_hudElementEnabled[12] = {
	{ 1, { 0, 0, 0 } }, { 1, { 0, 0, 0 } }, { 1, { 0, 0, 0 } }, { 1, { 0, 0, 0 } },
	{ 1, { 0, 0, 0 } }, { 1, { 0, 0, 0 } }, { 1, { 0, 0, 0 } }, { 1, { 0, 0, 0 } },
	{ 1, { 0, 0, 0 } }, { 1, { 0, 0, 0 } }, { 1, { 0, 0, 0 } }, { 1, { 0, 0, 0 } },
};
// GLOBAL: XWA 0x68C0E8
HudDrawTarget g_defaultHudDrawTarget;
// GLOBAL: XWA 0x5B5314
HudDrawTarget* g_drawTarget = &g_defaultHudDrawTarget;
// GLOBAL: XWA 0x68C878
uint16_t* g_curImageBlendLut;
// GLOBAL: XWA 0x68C87C
uint16_t* g_curImagePalette;
// GLOBAL: XWA 0x68C880
uint8_t* g_curImageRLE;
// GLOBAL: XWA 0x68C884
static uint16_t g_curImageWidth;
// GLOBAL: XWA 0x68C888
static uint16_t g_curImageHeight;
// GLOBAL: XWA 0x68C88C
int g_curImageRunRemaining;
// GLOBAL: XWA 0x68C890
struct Sprite* g_curImage;
// GLOBAL: XWA 0x68C93C
uint8_t g_hudUseAlphaSpriteAtlas10100;
// GLOBAL: XWA 0x5A9698
static const int g_cockpitMaskRleBufferSize = 8000;
// GLOBAL: XWA 0x5A969C
int g_hudAlphaSpriteGroupOffset = 100;
// GLOBAL: XWA 0x5A9608
uint16_t g_shieldSilhouetteSpriteIdByObjectType[72] = {
#include "xwa/flight/hud/shield_silhouettes.inc"
};
// GLOBAL: XWA 0x68C550
int32_t g_reticleLaserHardpointCount;
// GLOBAL: XWA 0x68BD68
int g_reticleLaserHardpointIndices[XWA_CRAFT_WEAPON_SLOT_COUNT];
// GLOBAL: XWA 0x68C554
int g_reticleWarheadHardpointCount;
// GLOBAL: XWA 0x68BCE0
int g_reticleWarheadHardpointIndices[XWA_CRAFT_WEAPON_SLOT_COUNT];
// GLOBAL: XWA 0x68C140
HudPoint g_reticleLaserAimPoints[XWA_CRAFT_WEAPON_SLOT_COUNT];
// GLOBAL: XWA 0x68C558
int g_reticleCenterX;
// GLOBAL: XWA 0x68C55C
int g_reticleCenterY;
// GLOBAL: XWA 0x68C894
uint8_t g_reticleDirty;
// GLOBAL: XWA 0x68C528
int g_reticleDrawX;
// GLOBAL: XWA 0x68C52C
int g_reticleDrawY;
// GLOBAL: XWA 0x68C924
uint8_t g_hudLaserChargeDisplayDrawn;
// GLOBAL: XWA 0x68C944
uint32_t g_hudLaserBankCount;
// GLOBAL: XWA 0x68C948
uint32_t g_hudIonBankCount;
// GLOBAL: XWA 0x5A96E4
int g_reticleAimPointDistanceBias = 40;
// GLOBAL: XWA 0x68BFE8
FlightTexQuad g_hudLaserChargeQuads[XWA_CRAFT_WEAPON_SLOT_COUNT];
// GLOBAL: XWA 0x68C420
FlightTexQuad g_hudIonChargeQuads[XWA_CRAFT_WEAPON_SLOT_COUNT];
// GLOBAL: XWA 0x5A96A0
int g_hudEnergyBankLaserSelector = 0;
// GLOBAL: XWA 0x5A96A4
int g_hudEnergyBankIonSelector = 1;
// GLOBAL: XWA 0x5B5304
static uint16_t g_hudEnergyChargeTripleSegmentStepX = 7;
// GLOBAL: XWA 0x5B5308
static uint16_t g_hudEnergyChargeTripleInitialBackstepX = 17;
// GLOBAL: XWA 0x5B530C
static uint16_t g_hudEnergyChargeNonTripleSegmentStepX = 10;
// GLOBAL: XWA 0x5B5310
static uint16_t g_hudEnergyChargeNonTripleInitialBackstepX = 24;
// GLOBAL: XWA 0x5A96A8
int g_hudEnergyBarHighChargeSpriteOffset = 0;
// GLOBAL: XWA 0x5A96AC
int g_hudEnergyBarLowChargeSpriteOffset = 100;
// GLOBAL: XWA 0x5A96B0
int g_hudEnergyBarTripleBankSpriteOffset = 600;
// GLOBAL: XWA 0x5A96C0
uint32_t g_hudEnergyBarMaxSegments = 6;
// GLOBAL: XWA 0x5A96C4
const int16_t g_hudBeamChargeUnitsPerSegment = 1000;
// GLOBAL: XWA 0x5A96C8
const int16_t g_hudBeamChargeColorBandUnits = 333;
// GLOBAL: XWA 0x5A96CC
const int16_t g_hudBeamChargeSegmentCount = 9;
// GLOBAL: XWA 0x5A96BC
int g_hudWeaponModeWarhead = 1;
// GLOBAL: XWA 0x5A9750
const uint32_t g_hudSubsystemLaserLabelSurfaceWidth = 10;
// GLOBAL: XWA 0x5A9754
const uint32_t g_hudSubsystemLaserLabelSurfaceHeight = 10;
// GLOBAL: XWA 0x5A9758
const uint32_t g_hudSubsystemShieldLabelSurfaceWidth = 10;
// GLOBAL: XWA 0x5A975C
const uint32_t g_hudSubsystemShieldLabelSurfaceHeight = 10;
// GLOBAL: XWA 0x5A9760
const uint32_t g_hudSubsystemEngineLabelSurfaceWidth = 10;
// GLOBAL: XWA 0x5A9764
const uint32_t g_hudSubsystemEngineLabelSurfaceHeight = 10;
// GLOBAL: XWA 0x5A9768
const uint32_t g_hudSubsystemBeamLabelSurfaceWidth = 10;
// GLOBAL: XWA 0x5A976C
const uint32_t g_hudSubsystemBeamLabelSurfaceHeight = 10;
// GLOBAL: XWA 0x68C928
uint8_t g_hudShieldPercentLabelsInitialized;
// GLOBAL: XWA 0x68C958
static uint16_t g_hudShieldFrontPercentCached;
// GLOBAL: XWA 0x68C95C
static uint16_t g_hudShieldRearPercentCached;
// GLOBAL: XWA 0x8D6BA0
uint8_t g_lastShieldDamageSide;
// GLOBAL: XWA 0x5B52C0
const uint32_t g_hudShieldBarArgbBySegmentCount[11] = {
	0xff000000u, 0xff700000u, 0xffc00d0du, 0xffff1111u, 0xff888900u, 0xffc9b400u,
	0xffffe603u, 0xff007c00u, 0xff00b80au, 0xff00f40du, 0xffffffffu,
};
// GLOBAL: XWA 0x5B52F0
const uint32_t argbColor[4] = {
	0xffff0000u,
	0xffffff00u,
	0xff00ff00u,
	0xffffffffu,
};
// GLOBAL: XWA 0x68C930
uint8_t g_systemMessagePaneVisible;
// GLOBAL: XWA 0x68C934
uint8_t g_flightGroupMessagePaneVisible;
// GLOBAL: XWA 0x68C938
uint8_t g_readyMessagePaneVisible;
// GLOBAL: XWA 0x68C92C
uint8_t g_incomingMissileWarningFlashActive;
// GLOBAL: XWA 0x68C960
int g_panelLastLaserThreatVoiceTime;
// GLOBAL: XWA 0x68C964
int g_panelLastBeamThreatVoiceTime;
// GLOBAL: XWA 0x68C968
int g_incomingMissileWarningFlashFrame;
// GLOBAL: XWA 0x5A96D4
const HudThreatIndicatorSlot g_hudThreatIndicatorSlotLaser = HUD_THREAT_INDICATOR_LASER;
// GLOBAL: XWA 0x5A96D8
const HudThreatIndicatorSlot g_hudThreatIndicatorSlotTurret = HUD_THREAT_INDICATOR_TURRET;
// GLOBAL: XWA 0x5A96DC
const HudThreatIndicatorSlot g_hudThreatIndicatorSlotBeam = HUD_THREAT_INDICATOR_BEAM;
// GLOBAL: XWA 0x5A96E0
const HudThreatIndicatorSlot g_hudThreatIndicatorSlotWarhead = HUD_THREAT_INDICATOR_WARHEAD;
// GLOBAL: XWA 0x68C568
void* g_hudSystemMessagePaneSurface;
// GLOBAL: XWA 0x68C56C
void* g_hudFlightGroupMessagePaneSurface;
// GLOBAL: XWA 0x68C570
void* g_hudReadyMessagePaneSurface;
// GLOBAL: XWA 0x5A96E8
const int g_hudSystemMessagePaneSurfaceWidth = 470;
// GLOBAL: XWA 0x5A96EC
const int g_hudSystemMessagePaneSurfaceHeight = 11;
// GLOBAL: XWA 0x5A96F0
const int g_hudFlightGroupMessagePaneSurfaceWidth = 380;
// GLOBAL: XWA 0x5A96F4
const int g_hudFlightGroupMessagePaneSurfaceHeight = 11;
// GLOBAL: XWA 0x5A96F8
const int g_hudReadyMessagePaneSurfaceWidth = 420;
// GLOBAL: XWA 0x5A96FC
const int g_hudReadyMessagePaneSurfaceHeight = 47;
// GLOBAL: XWA 0x68C5C4
static int16_t g_hudSystemMessagePaneX;
// GLOBAL: XWA 0x68C5C8
static int16_t g_hudSystemMessagePaneY;
// GLOBAL: XWA 0x68C5CC
static int16_t g_hudFlightGroupMessagePaneX;
// GLOBAL: XWA 0x68C5D0
static int16_t g_hudFlightGroupMessagePaneY;
// GLOBAL: XWA 0x68C5D4
static int16_t g_hudReadyMessagePaneX;
// GLOBAL: XWA 0x68C5D8
static int16_t g_hudReadyMessagePaneY;
// GLOBAL: XWA 0x5B5318
uint32_t g_hudColors[7] = {
	0xffffffffu, 0xffffffffu, 0xff6464ffu, 0xfff06b00u, 0xff2b41ffu, 0xff641400u, 0xff10bc00u,
};
// GLOBAL: XWA 0x5A9778
const int16_t g_hudTargetArrowQ15Scale = 32760;
// GLOBAL: XWA 0x5A99A0
const double g_hudPadlockYawScreenScale = 0.05405405405405406;
// GLOBAL: XWA 0x5A99A8
const double g_hudPadlockPitchScreenScale = -0.05405405405405406;
// GLOBAL: XWA 0x68C520
int g_hudCenterX;
// GLOBAL: XWA 0x68C524
int g_hudCenterY;
// GLOBAL: XWA 0x68C5BC
static uint16_t g_hudTargetInsetWidth;
// GLOBAL: XWA 0x68C5C0
static uint16_t g_hudTargetInsetHeight;
// GLOBAL: XWA 0x68C7AC
static uint16_t g_hudCmdFrameY;
// GLOBAL: XWA 0x68C6BC
static uint16_t g_hudRadarScopeOffsetX;
// GLOBAL: XWA 0x68C6C0
static uint16_t g_hudRadarScopeOffsetY;
// GLOBAL: XWA 0x68C704
static uint16_t g_hudRadarFrameLeftOffsetX;
// GLOBAL: XWA 0x68C708
static uint16_t g_hudRadarFrameRightOffsetX;
// GLOBAL: XWA 0x68C70C
static uint16_t g_hudRadarFrameOffsetY;
// GLOBAL: XWA 0x68C6C4
static uint16_t g_hudLaserThreatSlot0OffsetX;
// GLOBAL: XWA 0x68C6C8
static uint16_t g_hudLaserThreatSlot0OffsetY;
// GLOBAL: XWA 0x68C6CC
static uint16_t g_hudWarheadThreatSlot0OffsetX;
// GLOBAL: XWA 0x68C6D0
static uint16_t g_hudWarheadThreatSlot0OffsetY;
// GLOBAL: XWA 0x68C6D4
static uint16_t g_hudLaserThreatSlot1OffsetX;
// GLOBAL: XWA 0x68C6D8
static uint16_t g_hudLaserThreatSlot1OffsetY;
// GLOBAL: XWA 0x68C6DC
static uint16_t g_hudWarheadThreatSlot1OffsetX;
// GLOBAL: XWA 0x68C6E0
static uint16_t g_hudWarheadThreatSlot1OffsetY;
// GLOBAL: XWA 0x68C6E4
static uint16_t g_hudLaserThreatSlot2OffsetX;
// GLOBAL: XWA 0x68C6E8
static uint16_t g_hudLaserThreatSlot2OffsetY;
// GLOBAL: XWA 0x68C6EC
static uint16_t g_hudWarheadThreatSlot2OffsetX;
// GLOBAL: XWA 0x68C6F0
static uint16_t g_hudWarheadThreatSlot2OffsetY;
// GLOBAL: XWA 0x68C6F4
static uint16_t g_hudLaserThreatSlot3OffsetX;
// GLOBAL: XWA 0x68C6F8
static uint16_t g_hudLaserThreatSlot3OffsetY;
// GLOBAL: XWA 0x68C6FC
static uint16_t g_hudWarheadThreatSlot3OffsetX;
// GLOBAL: XWA 0x68C700
static uint16_t g_hudWarheadThreatSlot3OffsetY;
// GLOBAL: XWA 0x5A9700
const uint32_t g_hudReticleWarheadCountSurfaceWidth = 40;
// GLOBAL: XWA 0x5A9704
const uint32_t g_hudReticleWarheadCountSurfaceHeight = 11;
// GLOBAL: XWA 0x5A9708
const uint32_t g_hudWarheadCountTextSurfaceWidth = 75;
// GLOBAL: XWA 0x5A970C
const uint32_t g_hudWarheadCountTextSurfaceHeight = 11;
// GLOBAL: XWA 0x68C6B0
static uint16_t g_hudWarheadCountLeftReticleOffsetX;
// GLOBAL: XWA 0x68C6B4
static uint16_t g_hudWarheadCountRightReticleOffsetX;
// GLOBAL: XWA 0x68C6B8
static uint16_t g_hudWarheadCountReticleOffsetY;
// GLOBAL: XWA 0x5A9710
const uint32_t g_hudShieldPercentTextSurfaceWidth = 30;
// GLOBAL: XWA 0x5A9714
const uint32_t g_hudShieldPercentTextSurfaceHeight = 11;
// GLOBAL: XWA 0x68C6A0
static uint16_t g_hudFrontShieldPercentTextX;
// GLOBAL: XWA 0x68C6A4
static uint16_t g_hudFrontShieldPercentTextY;
// GLOBAL: XWA 0x68C6A8
static uint16_t g_hudRearShieldPercentTextX;
// GLOBAL: XWA 0x68C6AC
static uint16_t g_hudRearShieldPercentTextY;
// GLOBAL: XWA 0x68C5E8
static uint16_t g_hudSubsystemLabelLaserX;
// GLOBAL: XWA 0x68C5EC
static uint16_t g_hudSubsystemLabelLaserY;
// GLOBAL: XWA 0x68C5F0
static uint16_t g_hudSubsystemLabelShieldX;
// GLOBAL: XWA 0x68C5F4
static uint16_t g_hudSubsystemLabelShieldY;
// GLOBAL: XWA 0x68C5F8
static uint16_t g_hudSubsystemLabelEngineY;
// GLOBAL: XWA 0x68C5FC
static uint16_t g_hudSubsystemLabelEngineX;
// GLOBAL: XWA 0x68C600
static uint16_t g_hudSubsystemLabelBeamX;
// GLOBAL: XWA 0x68C604
static uint16_t g_hudSubsystemLabelBeamY;
// GLOBAL: XWA 0x5A9718
const uint32_t g_hudSpeedTextSurfaceWidth = 75;
// GLOBAL: XWA 0x5A971C
const uint32_t g_hudSpeedTextSurfaceHeight = 11;
// GLOBAL: XWA 0x5A9720
const uint32_t g_hudThrottleTextSurfaceWidth = 75;
// GLOBAL: XWA 0x5A9724
const uint32_t g_hudThrottleTextSurfaceHeight = 11;
// GLOBAL: XWA 0x5A9728
const uint32_t g_hudCraftNameTextSurfaceWidth = 100;
// GLOBAL: XWA 0x5A972C
const uint32_t g_hudCraftNameTextSurfaceHeight = 10;
// GLOBAL: XWA 0x5A9730
const uint32_t g_hudMissionClockTextSurfaceWidth = 80;
// GLOBAL: XWA 0x5A9734
const uint32_t g_hudMissionClockTextSurfaceHeight = 11;
// GLOBAL: XWA 0x5A9738
const uint32_t g_hudCountermeasureCountTextSurfaceWidth = 25;
// GLOBAL: XWA 0x5A973C
const uint32_t g_hudCountermeasureCountTextSurfaceHeight = 11;
// GLOBAL: XWA 0x5A9748
const uint32_t g_hudProvingGroundStatusTextSurfaceWidth = 130;
// GLOBAL: XWA 0x5A974C
const uint32_t g_hudProvingGroundStatusTextSurfaceHeight = 11;
// GLOBAL: XWA 0x68C608
static uint16_t g_hudSpeedTextY;
// GLOBAL: XWA 0x68C60C
static uint16_t g_hudSpeedTextX;
// GLOBAL: XWA 0x68C610
static uint16_t g_hudCraftNameTextY;
// GLOBAL: XWA 0x68C614
static uint16_t g_hudCraftNameTextX;
// GLOBAL: XWA 0x68C618
static uint16_t g_hudThrottleTextY;
// GLOBAL: XWA 0x68C61C
static uint16_t g_hudThrottleTextX;
// GLOBAL: XWA 0x68C620
static uint16_t g_hudMissionClockTextY;
// GLOBAL: XWA 0x68C624
static uint16_t g_hudMissionClockTextX;
// GLOBAL: XWA 0x68C628
static uint16_t g_hudWarheadCountTextY;
// GLOBAL: XWA 0x68C62C
static uint16_t g_hudWarheadCountTextX;
// GLOBAL: XWA 0x68C630
static uint16_t g_hudDualWarheadCountTextX;
// GLOBAL: XWA 0x68C634
static uint16_t g_hudCountermeasureCountTextY;
// GLOBAL: XWA 0x68C638
static uint16_t g_hudCountermeasureCountTextX;
// GLOBAL: XWA 0x68C63C
static uint16_t g_hudProvingGroundStatusTextX;
// GLOBAL: XWA 0x68C640
static uint16_t g_hudProvingGroundStatusTextY;
// GLOBAL: XWA 0x68C5DC
static int16_t g_hudCmdPanelOriginX;
// GLOBAL: XWA 0x68C5E0
static int16_t g_hudCmdPanelOriginY;
// GLOBAL: XWA 0x68C64C
static uint16_t g_hudCmdTargetNameTextY;
// GLOBAL: XWA 0x68C650
static uint16_t g_hudCmdOrderLineY;
// GLOBAL: XWA 0x68C654
static uint16_t g_hudCmdShieldLabelX;
// GLOBAL: XWA 0x68C658
static uint16_t g_hudCmdShieldLabelY;
// GLOBAL: XWA 0x68C65C
static uint16_t g_hudCmdShieldPercentX;
// GLOBAL: XWA 0x68C660
static uint16_t g_hudCmdShieldPercentY;
// GLOBAL: XWA 0x68C664
static uint16_t g_hudCmdHullLabelX;
// GLOBAL: XWA 0x68C668
static uint16_t g_hudCmdHullLabelY;
// GLOBAL: XWA 0x68C66C
static uint16_t g_hudCmdHullPercentX;
// GLOBAL: XWA 0x68C670
static uint16_t g_hudCmdHullPercentY;
// GLOBAL: XWA 0x68C674
static uint16_t g_hudCmdSystemLabelX;
// GLOBAL: XWA 0x68C678
static uint16_t g_hudCmdSystemLabelY;
// GLOBAL: XWA 0x68C67C
static uint16_t g_hudCmdSystemPercentX;
// GLOBAL: XWA 0x68C680
static uint16_t g_hudCmdSystemPercentY;
// GLOBAL: XWA 0x68C684
static uint16_t g_hudCmdDistanceLabelX;
// GLOBAL: XWA 0x68C688
static uint16_t g_hudCmdDistanceLabelY;
// GLOBAL: XWA 0x68C68C
static uint16_t g_hudCmdDistanceValueX;
// GLOBAL: XWA 0x68C690
static uint16_t g_hudCmdDistanceValueY;
// GLOBAL: XWA 0x68C694
static uint16_t g_hudCmdTargetStatusX;
// GLOBAL: XWA 0x68C698
static uint16_t g_hudCmdTargetStatusY;
// GLOBAL: XWA 0x68C69C
static uint16_t g_hudCmdComponentLineY;
// GLOBAL: XWA 0x68C8BC
uint16_t g_hudCmdPanelWidth = 0;
// GLOBAL: XWA 0x68C8C0
uint16_t g_hudCmdPanelHeight = 0;
// GLOBAL: XWA 0x68C914
void* g_hudCmdTexPixels;
// GLOBAL: XWA 0x68BD48
char g_hudTargetNameText[HUD_TARGET_TEXT_SIZE];
// GLOBAL: XWA 0x68C1C0
char g_hudTargetStatusText[HUD_TARGET_TEXT_SIZE];
// GLOBAL: XWA 0x68C844
uint16_t g_hudTargetShieldDisplayPct = 0;
// GLOBAL: XWA 0x68C848
uint16_t g_hudTargetSystemDisplayPct = 0;
// GLOBAL: XWA 0x68C84C
uint16_t g_hudTargetHullDisplayPct = 0;
// GLOBAL: XWA 0x68C850
uint16_t g_hudTargetDistanceWhole = 0;
// GLOBAL: XWA 0x68C854
uint16_t g_hudTargetDistanceFrac = 0;
// GLOBAL: XWA 0x5A96B4
const int g_hudOffscreenTargetTextMargin = 5;
// GLOBAL: XWA 0x5B12D8
const uint8_t g_meshTypeComponentMaxHp[32] = {
	0xff, 0xff, 0xff, 0xff, 0x18, 0x04, 0xff, 0xff, 0x60, 0x10, 0x20, 0x30, 0x30, 0x30, 0x70, 0xff,
	0xff, 0xff, 0xff, 0xff, 0xff, 0x18, 0x20, 0x30, 0x30, 0x30, 0x10, 0xff, 0x07, 0x0e, 0x20, 0x20,
};
// GLOBAL: XWA 0x5A99C0
const float g_hudComponentPercentScale = 0.0099999998f;
// GLOBAL: XWA 0x5A99C4
const float g_hudComponentPercentRoundingBias = -0.5f;
// GLOBAL: XWA 0x5A9770
const unsigned int g_hudFilmRecordingIndicatorSurfaceWidth = 50;
// GLOBAL: XWA 0x5A9774
const unsigned int g_hudFilmRecordingIndicatorSurfaceHeight = 11;
// GLOBAL: XWA 0x68C5B8
void* g_hudFilmRecordingIndicatorSurface;
// GLOBAL: XWA 0x68C644
static uint16_t g_hudFilmRecTextX;
// GLOBAL: XWA 0x68C648
static uint16_t g_hudFilmRecTextY;
// GLOBAL: XWA 0x5A9740
const int g_hudMfdSurfaceWidth = 200;
// GLOBAL: XWA 0x5A9744
const int g_hudMfdSurfaceHeight = 11;
// GLOBAL: XWA 0x68C5E4
static uint16_t g_hudMfdSurfaceY;
// GLOBAL: XWA 0x68C918
uint16_t g_hudMfdTextInsetX = 0;
// GLOBAL: XWA 0x68C7A4
static uint16_t g_hudMfdFrameSideOffsetX;
// GLOBAL: XWA 0x68C7A8
static uint16_t g_hudMfdFrameY;
// GLOBAL: XWA 0x68C7B0
static uint16_t g_hudLaserChargeSingleY;
// GLOBAL: XWA 0x68C7B4
static uint16_t g_hudLaserChargePairLeftOffsetX;
// GLOBAL: XWA 0x68C7B8
static uint16_t g_hudLaserChargePairRightOffsetX;
// GLOBAL: XWA 0x68C7BC
static uint16_t g_hudLaserChargePairY;
// GLOBAL: XWA 0x68C7C0
static uint16_t g_hudLaserChargeTripleLeftOffsetX;
// GLOBAL: XWA 0x68C7C4
static uint16_t g_hudLaserChargeTripleRightOuterOffsetX;
// GLOBAL: XWA 0x68C7C8
static uint16_t g_hudLaserChargeTripleRightInnerOffsetX;
// GLOBAL: XWA 0x68C7CC
static uint16_t g_hudLaserChargeTripleY;
// GLOBAL: XWA 0x68C7D0
static uint16_t g_hudLaserChargeQuadLeftOffsetX;
// GLOBAL: XWA 0x68C7D4
static uint16_t g_hudLaserChargeQuadRightOffsetX;
// GLOBAL: XWA 0x68C7D8
static uint16_t g_hudLaserChargeQuadUpperY;
// GLOBAL: XWA 0x68C7DC
static uint16_t g_hudLaserChargeQuadLowerY;
// GLOBAL: XWA 0x68C7E0
static uint16_t g_hudLaserChargeFiveLeftOffsetX;
// GLOBAL: XWA 0x68C7E4
int g_hudLaserChargeFiveReserved0;
// GLOBAL: XWA 0x68C7E8
static uint16_t g_hudLaserChargeFiveRightOffsetX;
// GLOBAL: XWA 0x68C7EC
static uint16_t g_hudLaserChargeFiveUpperY;
// GLOBAL: XWA 0x68C7F0
static uint16_t g_hudLaserChargeFiveLowerY;
// GLOBAL: XWA 0x68C7F4
int g_hudLaserChargeFiveSixReserved0;
// GLOBAL: XWA 0x68C7F8
int g_hudLaserChargeFiveSixReserved1;
// GLOBAL: XWA 0x68C7FC
static uint16_t g_hudLaserChargeSixLeftOffsetX;
// GLOBAL: XWA 0x68C800
static uint16_t g_hudLaserChargeSixRightOuterOffsetX;
// GLOBAL: XWA 0x68C804
static uint16_t g_hudLaserChargeSixRightInnerOffsetX;
// GLOBAL: XWA 0x68C808
static uint16_t g_hudLaserChargeSixUpperY;
// GLOBAL: XWA 0x68C80C
static uint16_t g_hudLaserChargeSixLowerY;
// GLOBAL: XWA 0x68C810
static uint16_t g_hudIonChargeYOffsetFromLaser;
// GLOBAL: XWA 0x68C814
static uint16_t g_hudIonChargeSingleY;
// GLOBAL: XWA 0x68C818
static uint16_t g_hudIonChargePairLeftOffsetX;
// GLOBAL: XWA 0x68C81C
static uint16_t g_hudIonChargePairRightOffsetX;
// GLOBAL: XWA 0x68C820
static uint16_t g_hudIonChargePairY;
// GLOBAL: XWA 0x68C824
static uint16_t g_hudIonChargeTripleLeftOffsetX;
// GLOBAL: XWA 0x68C828
static uint16_t g_hudIonChargeTripleRightInnerOffsetX;
// GLOBAL: XWA 0x68C82C
static uint16_t g_hudIonChargeTripleRightOuterOffsetX;
// GLOBAL: XWA 0x68C830
static uint16_t g_hudIonChargeTripleY;
// GLOBAL: XWA 0x68C834
static uint16_t g_hudIonChargeQuadLeftOffsetX;
// GLOBAL: XWA 0x68C838
static uint16_t g_hudIonChargeQuadRightOffsetX;
// GLOBAL: XWA 0x68C83C
static uint16_t g_hudIonChargeQuadUpperY;
// GLOBAL: XWA 0x68C840
static uint16_t g_hudIonChargeQuadLowerY;
// GLOBAL: XWA 0x68C76C
static uint16_t g_hudBeamGaugeRightOffsetX;
// GLOBAL: XWA 0x68C770
static uint16_t g_hudBeamGaugeBottomOffsetY;
// GLOBAL: XWA 0x68C774
static uint16_t g_hudBeamIconRightOffsetX;
// GLOBAL: XWA 0x68C778
static uint16_t g_hudBeamIconBottomOffsetY;
// GLOBAL: XWA 0x68C77C
static uint16_t g_hudBeamChargeRightOffsetX;
// GLOBAL: XWA 0x68C780
static uint16_t g_hudBeamChargeBottomOffsetY;
// GLOBAL: XWA 0x68C784
static uint16_t g_hudBeamChargeSegmentOffsetY0;
// GLOBAL: XWA 0x68C788
static uint16_t g_hudBeamChargeSegmentOffsetY1;
// GLOBAL: XWA 0x68C78C
static uint16_t g_hudBeamChargeSegmentOffsetY2;
// GLOBAL: XWA 0x68C790
static uint16_t g_hudBeamChargeSegmentOffsetY3;
// GLOBAL: XWA 0x68C794
static uint16_t g_hudBeamChargeSegmentOffsetY4;
// GLOBAL: XWA 0x68C798
static uint16_t g_hudBeamChargeSegmentOffsetY5;
// GLOBAL: XWA 0x68C79C
static uint16_t g_hudBeamChargeSegmentOffsetY6;
// GLOBAL: XWA 0x68C7A0
static uint16_t g_hudBeamChargeSegmentOffsetY7;
// GLOBAL: XWA 0x68C73C
static uint16_t g_hudShieldGaugeSideOffsetX;
// GLOBAL: XWA 0x68C740
static uint16_t g_hudShieldGaugeBottomOffsetY;
// GLOBAL: XWA 0x68C748
static uint16_t g_hudShieldLayoutInitOnlyY;
// GLOBAL: XWA 0x5A9990
const double g_hudPowerBeamReserveStep = 3.33;
// GLOBAL: XWA 0x68C754
static uint16_t g_hudShieldHullIconSideOffsetX;
// GLOBAL: XWA 0x68C750
static uint16_t g_hudShieldHullIconBottomOffsetY;
// GLOBAL: XWA 0x68C758
static uint16_t g_hudShieldBarSideOffsetX;
// GLOBAL: XWA 0x68C75C
static uint16_t g_hudShieldFrontUpperBarY;
// GLOBAL: XWA 0x68C760
static uint16_t g_hudShieldFrontLowerBarY;
// GLOBAL: XWA 0x68C764
static uint16_t g_hudShieldRearUpperBarY;
// GLOBAL: XWA 0x68C768
static uint16_t g_hudShieldRearLowerBarY;
// GLOBAL: XWA 0x68C710
static uint16_t g_hudPowerLaserPipX;
// GLOBAL: XWA 0x68C714
static uint16_t g_hudPowerLaserPipTopY;
// GLOBAL: XWA 0x68C718
static uint16_t g_hudPowerShieldPipX;
// GLOBAL: XWA 0x68C71C
static uint16_t g_hudPowerShieldPipTopY;
// GLOBAL: XWA 0x68C720
static uint16_t g_hudPowerBeamPipRightOffsetX;
// GLOBAL: XWA 0x68C724
static uint16_t g_hudPowerBeamPipTopY;
// GLOBAL: XWA 0x68C728
static uint16_t g_hudPowerReservePipRightOffsetX;
// GLOBAL: XWA 0x68C72C
static uint16_t g_hudPowerBeamReserveTopY;
// GLOBAL: XWA 0x68C730
static uint16_t g_hudPowerUnallocatedPipTopY;
// GLOBAL: XWA 0x68C734
static uint16_t g_hudPowerPipSpacingY;
// GLOBAL: XWA 0x68C738
static uint16_t g_hudPowerReservePipSpacingY;
// GLOBAL: XWA 0x68C8B4
uint16_t g_hudMfdPaneWidth;
// GLOBAL: XWA 0x68C8B8
uint16_t g_hudMfdPaneHeight;
// GLOBAL: XWA 0x68C8A8
static uint16_t g_mfdCommandMenuNumberX;
// GLOBAL: XWA 0x68C8AC
static uint16_t g_mfdCommandMenuTextX;
// GLOBAL: XWA 0x68C8B0
static uint16_t g_mfdCommandMenuLineExtraSpacingY;
// GLOBAL: XWA 0x68C90C
void* g_hudMfdLeftTexPixels;
// GLOBAL: XWA 0x68C910
void* g_hudMfdRightTexPixels;
// GLOBAL: XWA 0x68C5A0
void* g_hudMfdTitleTexPixels;
// GLOBAL: XWA 0x68C578
void* hudTex4;
// GLOBAL: XWA 0x68C57C
void* hudTex5;
// GLOBAL: XWA 0x68C580
void* hudTex6;
// GLOBAL: XWA 0x68C584
void* hudTex7;
// GLOBAL: XWA 0x68C588
void* hudTex8;
// GLOBAL: XWA 0x68C58C
void* hudTex9;
// GLOBAL: XWA 0x68C590
void* hudTex10;
// GLOBAL: XWA 0x68C594
void* hudTex11;
// GLOBAL: XWA 0x68C598
void* hudTex12;
// GLOBAL: XWA 0x68C59C
void* hudTex13;
// GLOBAL: XWA 0x68C5A4
void* hudTex15;
// GLOBAL: XWA 0x68C5A8
void* hudTex16;
// GLOBAL: XWA 0x68C5AC
void* hudTex17;
// GLOBAL: XWA 0x68C5B0
void* hudTex18;
// GLOBAL: XWA 0x68C5B4
void* hudTex19;
// GLOBAL: XWA 0x68C574
void* g_hudFpsCountPixels;
// GLOBAL: XWA 0x7712B0
int g_flightFpsOverlayMode;
// GLOBAL: XWA 0x6003E8
uint8_t g_filmOverlayMfdVisible = 1;
// GLOBAL: XWA 0x6003EC
uint8_t g_mfdLeftNeedsRedraw;
// GLOBAL: XWA 0x6003F0
uint8_t g_mfdRightNeedsRedraw;
// GLOBAL: XWA 0x692868
uint16_t g_panelBoxSpanScratch[1600];
// GLOBAL: XWA 0x5B4AE0
uint8_t g_mfdGoalsRedrawNeeded = 1;
// GLOBAL: XWA 0x686B40
uint8_t g_mfdGoalsCachedSecondaryStatus;
// GLOBAL: XWA 0x686B44
int g_mfdGoalsCurrentTotalLines;
// GLOBAL: XWA 0x686B48
int g_mfdGoalsCachedVisibleGoalCount;
// GLOBAL: XWA 0x686B4C
int g_mfdGoalsCachedMissionScore;
// GLOBAL: XWA 0x686B50
int g_mfdGoalsCachedLineCounts[8];
// GLOBAL: XWA 0x686B70
uint8_t g_mfdGoalsCachedPrimaryStatus;
// GLOBAL: XWA 0x686B74
int g_mfdGoalsCachedBonusScore;
// GLOBAL: XWA 0x686B78
int g_mfdGoalsLeftScrollTop;
// GLOBAL: XWA 0x686B7C
int g_mfdGoalsRightScrollTop;
// GLOBAL: XWA 0x686B80
int g_mfdGoalsLeftTotalLines;
// GLOBAL: XWA 0x686B84
int g_mfdGoalsRightTotalLines;
// GLOBAL: XWA 0x686B88
int g_mfdGoalsCurrentScrollTop;
// GLOBAL: XWA 0x686B8C
uint8_t g_mfdGoalsBothSidesShowingPage;
// GLOBAL: XWA 0x7CA200
int g_mfdGoalsLineCounts[8];
// GLOBAL: XWA 0x749B28
uint8_t g_unusedMfdMapLegendRightRedrawFlag;
typedef struct MfdFriendlyCraftPageState {
	uint16_t topRowIndex;
	uint16_t pad02;
	uint16_t cachedRowCount;
	uint16_t pad06;
	int currentTextTopY;
	uint16_t leftTopRowIndex;
	uint16_t pad0E;
	uint16_t rightTopRowIndex;
	uint16_t pad12;
	uint16_t leftTextTopY;
	uint16_t pad16;
	uint16_t rightTextTopY;
	uint16_t pad1A;
	uint8_t mirrorRedrawPending;
	uint8_t pad1D[3];
} MfdFriendlyCraftPageState;
// GLOBAL: XWA 0x749AE8
MfdFriendlyCraftPageState g_mfdFriendlyCraftPageState;
// GLOBAL: XWA 0x5BA320
const char g_mfdCraftListStatusLetters[11] = "CJNRFCJNRF";
// GLOBAL: XWA 0x5BA32C
int16_t g_mfdFriendlyCraftSelectedRowCache = -1;
// GLOBAL: XWA 0x68C8C8
static int16_t g_mfdFriendlyCraftShieldHullHeaderX;
// GLOBAL: XWA 0x68C8C4
static uint16_t g_mfdFriendlyCraftLayoutInitOnlyX;
// GLOBAL: XWA 0x68C8CC
static uint16_t g_mfdFriendlyCraftNameColumnWidth;
// GLOBAL: XWA 0x68C8D0
static uint16_t g_mfdFriendlyCraftTargetColumnWidth;
typedef MfdFriendlyCraftPageState MfdFlightGroupsPageState;
// GLOBAL: XWA 0x749B08
MfdFlightGroupsPageState g_mfdFlightGroupsPageState;
// GLOBAL: XWA 0x5BA330
int16_t g_mfdFlightGroupsSelectedRowCache = -1;
// GLOBAL: XWA 0x68C8D4
static uint16_t g_mfdFlightGroupsNameColumnWidth;
// GLOBAL: XWA 0x68C8D8
static int16_t g_mfdFlightGroupsShieldHullHeaderX;
// GLOBAL: XWA 0x68C8DC
static int16_t g_mfdFlightGroupsShieldHullValueX;
// GLOBAL: XWA 0x68C8E0
static uint16_t g_mfdFlightGroupsTargetColumnX;
// GLOBAL: XWA 0x68C8E4
static uint16_t g_mfdFlightGroupsTargetColumnWidth;
// GLOBAL: XWA 0x68C8E8
static int16_t g_mfdFlightGroupsStatusColumnX;
// GLOBAL: XWA 0x68C8EC
static uint16_t g_mfdFlightGroupsStatusColumnWidth;
// GLOBAL: XWA 0x5B4A48
const uint16_t g_mfdGoalsDisplayStateBySectionType[4][3] = {
	{ 2, 1, 1 },
	{ 4, 0, 0 },
	{ 1, 0, 1 },
	{ 0, 4, 0 },
};
// GLOBAL: XWA 0x5B4A60
const uint16_t g_mfdGoalsCountAltStateBySectionType[4][3] = {
	{ 2, 1, 1 },
	{ 4, 0, 0 },
	{ 4, 0, 1 },
	{ 0, 4, 0 },
};
// GLOBAL: XWA 0x5B4A78
const uint16_t g_mfdGoalsConditionMaskBySectionType[4][3] = {
	{ 2, 1, 1 },
	{ 6, 0, 0 },
	{ 1, 0, 1 },
	{ 0, 6, 0 },
};
// GLOBAL: XWA 0x5B4A90
const uint8_t g_goalTitleColorByIndex[8] = {
	0x4a, 0x4e, 0x52, 0x46, 0, 0, 0, 0,
};
// GLOBAL: XWA 0x68C91C
int g_mfdMessageLogLeftScrollOffset;
// GLOBAL: XWA 0x68C920
int g_mfdMessageLogRightScrollOffset;
// GLOBAL: XWA 0x6937C0
int g_mfdMessageLogLastDrawTotalCount;
// GLOBAL: XWA 0x6937C4
uint8_t g_mfdMessageLogSharedPageLeftDrawn;
// GLOBAL: XWA 0x6937C8
int g_mfdMessageLogLeftWrappedLineCount;
// GLOBAL: XWA 0x6937CC
int g_mfdMessageLogRightWrappedLineCount;
// GLOBAL: XWA 0x9B6324
uint16_t g_messageLogDrawTotalCount;
// GLOBAL: XWA 0x749ADC
int g_mfdRaceScoreboardLastWidth;
// GLOBAL: XWA 0x749AE0
int g_mfdRaceScoreboardLastPlayerCount;
// GLOBAL: XWA 0x749AE4
int g_mfdRaceScoreboardFirstVisibleRow;
// GLOBAL: XWA 0x749AD0
int g_mfdMissionScoreboardLastWidth;
// GLOBAL: XWA 0x749AD4
int g_mfdMissionScoreboardLastPlayerCount;
// GLOBAL: XWA 0x749AD8
int g_mfdMissionScoreboardFirstVisibleRow;
// GLOBAL: XWA 0x68C898
uint8_t* g_cockpitMaskBitmap;
// GLOBAL: XWA 0x68C89C
uint8_t* g_cockpitMaskRle;
// GLOBAL: XWA 0x68BD20
static HudCockpitMaskSprite g_hudCockpitMaskSprites[6];
// GLOBAL: XWA 0x5B6720
uint8_t g_radarEllipseClampTable[74];
// GLOBAL: XWA 0x68C8F0
int g_radarEllipseClampRadius;
#ifdef XWA_MODERN
/* The mod's radar_blips count sets how many of them each scope uses. */
// GLOBAL: XWA 0x68BDA8
RadarBlip g_radarForeBlipBufferA[HUD_RADAR_MAX_BLIPS];
// GLOBAL: XWA 0x68BEC8
RadarBlip g_radarForeBlipBufferB[HUD_RADAR_MAX_BLIPS];
// GLOBAL: XWA 0x68C1E0
RadarBlip g_radarAftBlipBufferA[HUD_RADAR_MAX_BLIPS];
// GLOBAL: XWA 0x68C300
RadarBlip g_radarAftBlipBufferB[HUD_RADAR_MAX_BLIPS];
#else
// GLOBAL: XWA 0x68BDA8
RadarBlip g_radarForeBlipBufferA[48];
// GLOBAL: XWA 0x68BEC8
RadarBlip g_radarForeBlipBufferB[48];
// GLOBAL: XWA 0x68C1E0
RadarBlip g_radarAftBlipBufferA[48];
// GLOBAL: XWA 0x68C300
RadarBlip g_radarAftBlipBufferB[48];
#endif
// GLOBAL: XWA 0x68C858
static uint16_t g_radarForeBlipCount;
// GLOBAL: XWA 0x68C85C
static uint16_t g_radarAftBlipCount;
// GLOBAL: XWA 0x68C860
uint16_t g_radarForePrevBlipCount = 0;
// GLOBAL: XWA 0x68C864
uint16_t g_radarAftPrevBlipCount = 0;
// GLOBAL: XWA 0x68C868
RadarBlip* g_radarForeEraseBlips;
// GLOBAL: XWA 0x68C86C
RadarBlip* g_radarAftEraseBlips;
// GLOBAL: XWA 0x68C870
RadarBlip* g_radarForeDrawBlips;
// GLOBAL: XWA 0x68C874
RadarBlip* g_radarAftDrawBlips;
// GLOBAL: XWA 0x68C560
int g_hudRadarCenterOffsetX;
// GLOBAL: XWA 0x68C564
int g_hudRadarCenterY;
// GLOBAL: XWA 0x68C950
uint8_t g_radarBlipBufferParity;
// GLOBAL: XWA 0x68C954
uint8_t g_radarTargetMarkerBackgroundSaved;
// GLOBAL: XWA 0x68C8F4
int16_t radarx;
// GLOBAL: XWA 0x68C8F8
int16_t radary;
// GLOBAL: XWA 0x68C8FC
uint16_t g_radarTargetMarkerDrawX = 0;
// GLOBAL: XWA 0x68C900
uint16_t g_radarTargetMarkerDrawY = 0;
// GLOBAL: XWA 0x68C904
int16_t g_radarTargetMarkerRestoreX = 0;
// GLOBAL: XWA 0x68C908
int16_t g_radarTargetMarkerRestoreY = 0;

// ---- file-local data/type declarations hoisted for address-order layout ----

// GLOBAL: XWA 0x5A9780
// Top-level command-menu item -> menu row.
static const unsigned int g_mfdCommandMainMenuRowByItem[9] = { 0, 1, 2, 3, 4, 5, 6, 7, 8 };
// GLOBAL: XWA 0x5A97A4
// Object-row command item -> command submenu row.
static const unsigned int g_mfdCommandSubMenuRowByItem[6] = { 0, 10, 20, 30, 40, 50 };

// HUD message id / voice-variant tables for the attack command, indexed by the
// command-menu item. XWA 0x5A97F0 and 0x5A9800.
// GLOBAL: XWA 0x5A97F0
static const uint16_t g_mfdAttackRadioMsgId[8] = { 162, 164, 165, 166, 167, 160, 161, 157 };
// GLOBAL: XWA 0x5A9800
static const uint16_t g_mfdAttackRadioMsgArg[8] = { 6, 6, 6, 6, 11, 4, 5, 3 };

// GLOBAL: XWA 0x5B4B10
const uint16_t g_goalStatusConditionRowBlock[6] = {
	0, 2, 0, 0, 1, 3,
};

// GLOBAL: XWA 0x5B4AE8
const uint16_t g_goalAmountTextVariantByOp[20] = {
	0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0, 1, 2, 3, 4, 5, 10, 11, 12, 13,
};

enum {
	GOALS_TARGET_FLIGHT_GROUP = 1,
	GOALS_TARGET_SPECIES = 2,
	GOALS_TARGET_GENUS = 3,
	GOALS_TARGET_FAMILY = 4,
	GOALS_TARGET_IFF = 5,
	GOALS_TARGET_CRAFT_WHEN = 7,
	GOALS_TARGET_GLOBAL_GROUP = 8,
	GOALS_TARGET_AI_LEVEL = 9,
	GOALS_TARGET_STATUS = 10,
	GOALS_AMOUNT_SPECIAL_CARGO = 6,
	GOALS_AMOUNT_INSPECT_SPECIAL_CARGO = 7,
	GOALS_AMOUNT_ALL_BUT_ONE = 5,
	GOALS_AMOUNT_ALL_EXCEPT_PLAYER = 8
};

// ---- forward declarations for functions used before their definition ----
static int16_t goals_ExtraLineIfWouldWrap(const char* text);
static const char* goals_GetObjectTypeDisplayName(uint16_t objectType, int plural);
void Hud_DrawRadarBlips(void);
static __inline void Hud_ClearTextBox(void* surface, int width, int height);

// FUNCTION: XWA 0x448BE0
void Hud_DrawBoxOverlayHW(int x, int y, int width, int height, int colorIdx, int depth) {
	uint32_t color;
	float depthZ;
	int right;
	int bottom;
	int cornerWidth;
	int cornerHeight;
	int start;
	int end;
	int i;

	if (depth == 1 && width == 4 && height == 4) {
#ifdef XWA_MODERN
		XwaHudTargetMarker_Draw(x, y, colorIdx);
#else
		uint8_t savedBgColor;
		uint16_t left;
		uint16_t top;

		FlightSurface_Lock();
		savedBgColor = g_flightTextBgColor;
		g_flightTextBgColor = (uint8_t)colorIdx;
		left = (uint16_t)(g_flightVpX + x);
		top = (uint16_t)(g_flightVpY + y);
		FlightText_SetClipRect(g_flightVpX, g_flightVpY, g_flightVpX + g_flightVpWidth,
							   g_flightVpY + g_flightVpHeight);
		g_flightFillRectClippedFn(left, top, left + 4, top + 4, 1);
		g_flightTextBgColor = savedBgColor;
		FlightSurface_Unlock();
#endif
		return;
	}

	if ((g_players[g_localPlayer].mfd.enabled[0] || HUD_EXTERIOR_HIDES_HUD() ||
		 (g_filmPlaybackMode && g_filmOverlayActive == 1)) &&
		!g_inHangarReady && colorIdx == 59 && x + width / 2 > 0 && x + width / 2 < (int16_t)g_screenWidth &&
		y + height / 2 > 0 && y + height / 2 < (int16_t)g_screenHeight) {
		Hud_DrawTargetBoxReadout(x, y, width, height);
	}

	if (g_d3dVertexCount + 32 > g_maxBatchVerts || g_d3dIndexCount + 16 > g_maxBatchTris) {
		std3D_LockExecuteBuffer();
		std3D_AddVertices(g_flightVertexBuffer, g_d3dVertexCount);
		std3D_BeginInstructions();
		std3D_AddTriangles(g_triBuffer, (unsigned int)g_d3dIndexCount);
		std3D_ExecuteBuffer();
		g_d3dIndexCount = 0;
		g_d3dVertexCount = 0;
	}

	color = 0xFF000000 | ((g_swPalette[colorIdx].r << 2) << 16) | ((g_swPalette[colorIdx].g << 2) << 8) |
			(g_swPalette[colorIdx].b << 2);
	right = x + width;
	bottom = y + height;
	cornerWidth = width >> 3;
	cornerHeight = height >> 3;
	if (cornerWidth < 3) {
		cornerWidth = 3;
	}
	if (cornerHeight < 3) {
		cornerHeight = 3;
	}
	if (cornerWidth > width) {
		cornerWidth = width;
	}
	if (cornerHeight > height) {
		cornerHeight = height;
	}

	depthZ = g_depthProjScale / (g_depthProjScale - g_renderNegUnitFloat);
	if (depthZ < g_renderMinD3DDepth) {
		depthZ = g_renderMinD3DDepth;
	}
	if (g_std3DZCmpMode == 2) {
		depthZ = g_renderUnitFloat - depthZ;
	}

	if (y >= 0 && y < g_flightVpHeight) {
		start = x;
		end = x + cornerWidth;
		if (start < 0) {
			start = 0;
		}
		if (end >= g_flightVpWidth) {
			end = g_flightVpWidth - 1;
		}
		if (start < end) {
			g_flightVertexBuffer[g_d3dVertexCount].sx = g_flightVpOriginX + (float)start;
			g_flightVertexBuffer[g_d3dVertexCount].sy = g_flightVpOriginY + (float)y;
			g_flightVertexBuffer[g_d3dVertexCount + 1].sx = g_flightVpOriginX + (float)end;
			g_flightVertexBuffer[g_d3dVertexCount + 1].sy = g_flightVpOriginY + (float)y;
			g_flightVertexBuffer[g_d3dVertexCount + 2].sx = g_flightVpOriginX + (float)end;
			g_flightVertexBuffer[g_d3dVertexCount + 2].sy = g_flightVpOriginY + (float)(y + 1);
			g_flightVertexBuffer[g_d3dVertexCount + 3].sx = g_flightVpOriginX + (float)start;
			g_flightVertexBuffer[g_d3dVertexCount + 3].sy = g_flightVpOriginY + (float)(y + 1);
			for (i = 0; i < 4; ++i) {
				g_flightVertexBuffer[i + g_d3dVertexCount].sz = depthZ;
				g_flightVertexBuffer[i + g_d3dVertexCount].rhw = depthZ;
				g_flightVertexBuffer[i + g_d3dVertexCount].tu = 0.0f;
				g_flightVertexBuffer[i + g_d3dVertexCount].tv = 0.0f;
				g_flightVertexBuffer[i + g_d3dVertexCount].color = color;
				g_flightVertexBuffer[i + g_d3dVertexCount].specular = 0;
			}
			g_triBuffer[g_d3dIndexCount].v0 = g_d3dVertexCount;
			g_triBuffer[g_d3dIndexCount].v1 = g_d3dVertexCount + 1;
			g_triBuffer[g_d3dIndexCount].v2 = g_d3dVertexCount + 2;
			g_triBuffer[g_d3dIndexCount].texture = NULL;
			g_triBuffer[g_d3dIndexCount].flags = 0x8000;
			++g_d3dIndexCount;
			g_triBuffer[g_d3dIndexCount].v0 = g_d3dVertexCount;
			g_triBuffer[g_d3dIndexCount].v1 = g_d3dVertexCount + 2;
			g_triBuffer[g_d3dIndexCount].v2 = g_d3dVertexCount + 3;
			g_triBuffer[g_d3dIndexCount].texture = NULL;
			g_triBuffer[g_d3dIndexCount].flags = 0x8000;
			++g_d3dIndexCount;
			g_d3dVertexCount += 4;
		}
		start = right - cornerWidth;
		end = right;
		if (start < 0) {
			start = 0;
		}
		if (end >= g_flightVpWidth) {
			end = g_flightVpWidth - 1;
		}
		if (start < end) {
			g_flightVertexBuffer[g_d3dVertexCount].sx = g_flightVpOriginX + (float)start;
			g_flightVertexBuffer[g_d3dVertexCount].sy = g_flightVpOriginY + (float)y;
			g_flightVertexBuffer[g_d3dVertexCount + 1].sx = g_flightVpOriginX + (float)end;
			g_flightVertexBuffer[g_d3dVertexCount + 1].sy = g_flightVpOriginY + (float)y;
			g_flightVertexBuffer[g_d3dVertexCount + 2].sx = g_flightVpOriginX + (float)end;
			g_flightVertexBuffer[g_d3dVertexCount + 2].sy = g_flightVpOriginY + (float)(y + 1);
			g_flightVertexBuffer[g_d3dVertexCount + 3].sx = g_flightVpOriginX + (float)start;
			g_flightVertexBuffer[g_d3dVertexCount + 3].sy = g_flightVpOriginY + (float)(y + 1);
			for (i = 0; i < 4; ++i) {
				g_flightVertexBuffer[i + g_d3dVertexCount].sz = depthZ;
				g_flightVertexBuffer[i + g_d3dVertexCount].rhw = depthZ;
				g_flightVertexBuffer[i + g_d3dVertexCount].tu = 0.0f;
				g_flightVertexBuffer[i + g_d3dVertexCount].tv = 0.0f;
				g_flightVertexBuffer[i + g_d3dVertexCount].color = color;
				g_flightVertexBuffer[i + g_d3dVertexCount].specular = 0;
			}
			g_triBuffer[g_d3dIndexCount].v0 = g_d3dVertexCount;
			g_triBuffer[g_d3dIndexCount].v1 = g_d3dVertexCount + 1;
			g_triBuffer[g_d3dIndexCount].v2 = g_d3dVertexCount + 2;
			g_triBuffer[g_d3dIndexCount].texture = NULL;
			g_triBuffer[g_d3dIndexCount].flags = 0x8000;
			++g_d3dIndexCount;
			g_triBuffer[g_d3dIndexCount].v0 = g_d3dVertexCount;
			g_triBuffer[g_d3dIndexCount].v1 = g_d3dVertexCount + 2;
			g_triBuffer[g_d3dIndexCount].v2 = g_d3dVertexCount + 3;
			g_triBuffer[g_d3dIndexCount].texture = NULL;
			g_triBuffer[g_d3dIndexCount].flags = 0x8000;
			++g_d3dIndexCount;
			g_d3dVertexCount += 4;
		}
	}

	if (bottom >= 0 && bottom < g_flightVpHeight) {
		start = x;
		end = x + cornerWidth;
		if (start < 0) {
			start = 0;
		}
		if (end >= g_flightVpWidth) {
			end = g_flightVpWidth - 1;
		}
		if (start < end) {
			g_flightVertexBuffer[g_d3dVertexCount].sx = g_flightVpOriginX + (float)start;
			g_flightVertexBuffer[g_d3dVertexCount].sy = g_flightVpOriginY + (float)bottom;
			g_flightVertexBuffer[g_d3dVertexCount + 1].sx = g_flightVpOriginX + (float)end;
			g_flightVertexBuffer[g_d3dVertexCount + 1].sy = g_flightVpOriginY + (float)bottom;
			g_flightVertexBuffer[g_d3dVertexCount + 2].sx = g_flightVpOriginX + (float)end;
			g_flightVertexBuffer[g_d3dVertexCount + 2].sy = g_flightVpOriginY + (float)(bottom + 1);
			g_flightVertexBuffer[g_d3dVertexCount + 3].sx = g_flightVpOriginX + (float)start;
			g_flightVertexBuffer[g_d3dVertexCount + 3].sy = g_flightVpOriginY + (float)(bottom + 1);
			for (i = 0; i < 4; ++i) {
				g_flightVertexBuffer[i + g_d3dVertexCount].sz = depthZ;
				g_flightVertexBuffer[i + g_d3dVertexCount].rhw = depthZ;
				g_flightVertexBuffer[i + g_d3dVertexCount].tu = 0.0f;
				g_flightVertexBuffer[i + g_d3dVertexCount].tv = 0.0f;
				g_flightVertexBuffer[i + g_d3dVertexCount].color = color;
				g_flightVertexBuffer[i + g_d3dVertexCount].specular = 0;
			}
			g_triBuffer[g_d3dIndexCount].v0 = g_d3dVertexCount;
			g_triBuffer[g_d3dIndexCount].v1 = g_d3dVertexCount + 1;
			g_triBuffer[g_d3dIndexCount].v2 = g_d3dVertexCount + 2;
			g_triBuffer[g_d3dIndexCount].texture = NULL;
			g_triBuffer[g_d3dIndexCount].flags = 0x8000;
			++g_d3dIndexCount;
			g_triBuffer[g_d3dIndexCount].v0 = g_d3dVertexCount;
			g_triBuffer[g_d3dIndexCount].v1 = g_d3dVertexCount + 2;
			g_triBuffer[g_d3dIndexCount].v2 = g_d3dVertexCount + 3;
			g_triBuffer[g_d3dIndexCount].texture = NULL;
			g_triBuffer[g_d3dIndexCount].flags = 0x8000;
			++g_d3dIndexCount;
			g_d3dVertexCount += 4;
		}
		start = right - cornerWidth;
		end = right + 1;
		if (start < 0) {
			start = 0;
		}
		if (end >= g_flightVpWidth) {
			end = g_flightVpWidth - 1;
		}
		if (start < end) {
			g_flightVertexBuffer[g_d3dVertexCount].sx = g_flightVpOriginX + (float)start;
			g_flightVertexBuffer[g_d3dVertexCount].sy = g_flightVpOriginY + (float)bottom;
			g_flightVertexBuffer[g_d3dVertexCount + 1].sx = g_flightVpOriginX + (float)end;
			g_flightVertexBuffer[g_d3dVertexCount + 1].sy = g_flightVpOriginY + (float)bottom;
			g_flightVertexBuffer[g_d3dVertexCount + 2].sx = g_flightVpOriginX + (float)end;
			g_flightVertexBuffer[g_d3dVertexCount + 2].sy = g_flightVpOriginY + (float)(bottom + 1);
			g_flightVertexBuffer[g_d3dVertexCount + 3].sx = g_flightVpOriginX + (float)start;
			g_flightVertexBuffer[g_d3dVertexCount + 3].sy = g_flightVpOriginY + (float)(bottom + 1);
			for (i = 0; i < 4; ++i) {
				g_flightVertexBuffer[i + g_d3dVertexCount].sz = depthZ;
				g_flightVertexBuffer[i + g_d3dVertexCount].rhw = depthZ;
				g_flightVertexBuffer[i + g_d3dVertexCount].tu = 0.0f;
				g_flightVertexBuffer[i + g_d3dVertexCount].tv = 0.0f;
				g_flightVertexBuffer[i + g_d3dVertexCount].color = color;
				g_flightVertexBuffer[i + g_d3dVertexCount].specular = 0;
			}
			g_triBuffer[g_d3dIndexCount].v0 = g_d3dVertexCount;
			g_triBuffer[g_d3dIndexCount].v1 = g_d3dVertexCount + 1;
			g_triBuffer[g_d3dIndexCount].v2 = g_d3dVertexCount + 2;
			g_triBuffer[g_d3dIndexCount].texture = NULL;
			g_triBuffer[g_d3dIndexCount].flags = 0x8000;
			++g_d3dIndexCount;
			g_triBuffer[g_d3dIndexCount].v0 = g_d3dVertexCount;
			g_triBuffer[g_d3dIndexCount].v1 = g_d3dVertexCount + 2;
			g_triBuffer[g_d3dIndexCount].v2 = g_d3dVertexCount + 3;
			g_triBuffer[g_d3dIndexCount].texture = NULL;
			g_triBuffer[g_d3dIndexCount].flags = 0x8000;
			++g_d3dIndexCount;
			g_d3dVertexCount += 4;
		}
	}

	if (x >= 0 && x < g_flightVpWidth) {
		start = y;
		end = y + cornerHeight;
		if (start < 0) {
			start = 0;
		}
		if (end >= g_flightVpHeight) {
			end = g_flightVpHeight - 1;
		}
		if (start < end) {
			g_flightVertexBuffer[g_d3dVertexCount].sx = g_flightVpOriginX + (float)x;
			g_flightVertexBuffer[g_d3dVertexCount].sy = g_flightVpOriginY + (float)start;
			g_flightVertexBuffer[g_d3dVertexCount + 1].sx = g_flightVpOriginX + (float)x;
			g_flightVertexBuffer[g_d3dVertexCount + 1].sy = g_flightVpOriginY + (float)end;
			g_flightVertexBuffer[g_d3dVertexCount + 2].sx = g_flightVpOriginX + (float)(x + 1);
			g_flightVertexBuffer[g_d3dVertexCount + 2].sy = g_flightVpOriginY + (float)end;
			g_flightVertexBuffer[g_d3dVertexCount + 3].sx = g_flightVpOriginX + (float)(x + 1);
			g_flightVertexBuffer[g_d3dVertexCount + 3].sy = g_flightVpOriginY + (float)start;
			for (i = 0; i < 4; ++i) {
				g_flightVertexBuffer[i + g_d3dVertexCount].sz = depthZ;
				g_flightVertexBuffer[i + g_d3dVertexCount].rhw = depthZ;
				g_flightVertexBuffer[i + g_d3dVertexCount].tu = 0.0f;
				g_flightVertexBuffer[i + g_d3dVertexCount].tv = 0.0f;
				g_flightVertexBuffer[i + g_d3dVertexCount].color = color;
				g_flightVertexBuffer[i + g_d3dVertexCount].specular = 0;
			}
			g_triBuffer[g_d3dIndexCount].v0 = g_d3dVertexCount;
			g_triBuffer[g_d3dIndexCount].v1 = g_d3dVertexCount + 1;
			g_triBuffer[g_d3dIndexCount].v2 = g_d3dVertexCount + 2;
			g_triBuffer[g_d3dIndexCount].texture = NULL;
			g_triBuffer[g_d3dIndexCount].flags = 0x8000;
			++g_d3dIndexCount;
			g_triBuffer[g_d3dIndexCount].v0 = g_d3dVertexCount;
			g_triBuffer[g_d3dIndexCount].v1 = g_d3dVertexCount + 2;
			g_triBuffer[g_d3dIndexCount].v2 = g_d3dVertexCount + 3;
			g_triBuffer[g_d3dIndexCount].texture = NULL;
			g_triBuffer[g_d3dIndexCount].flags = 0x8000;
			++g_d3dIndexCount;
			g_d3dVertexCount += 4;
		}
		start = bottom - cornerHeight;
		end = bottom;
		if (start < 0) {
			start = 0;
		}
		if (end >= g_flightVpHeight) {
			end = g_flightVpHeight - 1;
		}
		if (start < end) {
			g_flightVertexBuffer[g_d3dVertexCount].sx = g_flightVpOriginX + (float)x;
			g_flightVertexBuffer[g_d3dVertexCount].sy = g_flightVpOriginY + (float)start;
			g_flightVertexBuffer[g_d3dVertexCount + 1].sx = g_flightVpOriginX + (float)x;
			g_flightVertexBuffer[g_d3dVertexCount + 1].sy = g_flightVpOriginY + (float)end;
			g_flightVertexBuffer[g_d3dVertexCount + 2].sx = g_flightVpOriginX + (float)(x + 1);
			g_flightVertexBuffer[g_d3dVertexCount + 2].sy = g_flightVpOriginY + (float)end;
			g_flightVertexBuffer[g_d3dVertexCount + 3].sx = g_flightVpOriginX + (float)(x + 1);
			g_flightVertexBuffer[g_d3dVertexCount + 3].sy = g_flightVpOriginY + (float)start;
			for (i = 0; i < 4; ++i) {
				g_flightVertexBuffer[i + g_d3dVertexCount].sz = depthZ;
				g_flightVertexBuffer[i + g_d3dVertexCount].rhw = depthZ;
				g_flightVertexBuffer[i + g_d3dVertexCount].tu = 0.0f;
				g_flightVertexBuffer[i + g_d3dVertexCount].tv = 0.0f;
				g_flightVertexBuffer[i + g_d3dVertexCount].color = color;
				g_flightVertexBuffer[i + g_d3dVertexCount].specular = 0;
			}
			g_triBuffer[g_d3dIndexCount].v0 = g_d3dVertexCount;
			g_triBuffer[g_d3dIndexCount].v1 = g_d3dVertexCount + 1;
			g_triBuffer[g_d3dIndexCount].v2 = g_d3dVertexCount + 2;
			g_triBuffer[g_d3dIndexCount].texture = NULL;
			g_triBuffer[g_d3dIndexCount].flags = 0x8000;
			++g_d3dIndexCount;
			g_triBuffer[g_d3dIndexCount].v0 = g_d3dVertexCount;
			g_triBuffer[g_d3dIndexCount].v1 = g_d3dVertexCount + 2;
			g_triBuffer[g_d3dIndexCount].v2 = g_d3dVertexCount + 3;
			g_triBuffer[g_d3dIndexCount].texture = NULL;
			g_triBuffer[g_d3dIndexCount].flags = 0x8000;
			++g_d3dIndexCount;
			g_d3dVertexCount += 4;
		}
	}

	if (right >= 0 && right < g_flightVpWidth) {
		start = y;
		end = y + cornerHeight;
		if (start < 0) {
			start = 0;
		}
		if (end >= g_flightVpHeight) {
			end = g_flightVpHeight - 1;
		}
		if (start < end) {
			g_flightVertexBuffer[g_d3dVertexCount].sx = g_flightVpOriginX + (float)right;
			g_flightVertexBuffer[g_d3dVertexCount].sy = g_flightVpOriginY + (float)start;
			g_flightVertexBuffer[g_d3dVertexCount + 1].sx = g_flightVpOriginX + (float)right;
			g_flightVertexBuffer[g_d3dVertexCount + 1].sy = g_flightVpOriginY + (float)end;
			g_flightVertexBuffer[g_d3dVertexCount + 2].sx = g_flightVpOriginX + (float)(right + 1);
			g_flightVertexBuffer[g_d3dVertexCount + 2].sy = g_flightVpOriginY + (float)end;
			g_flightVertexBuffer[g_d3dVertexCount + 3].sx = g_flightVpOriginX + (float)(right + 1);
			g_flightVertexBuffer[g_d3dVertexCount + 3].sy = g_flightVpOriginY + (float)start;
			for (i = 0; i < 4; ++i) {
				g_flightVertexBuffer[i + g_d3dVertexCount].sz = depthZ;
				g_flightVertexBuffer[i + g_d3dVertexCount].rhw = depthZ;
				g_flightVertexBuffer[i + g_d3dVertexCount].tu = 0.0f;
				g_flightVertexBuffer[i + g_d3dVertexCount].tv = 0.0f;
				g_flightVertexBuffer[i + g_d3dVertexCount].color = color;
				g_flightVertexBuffer[i + g_d3dVertexCount].specular = 0;
			}
			g_triBuffer[g_d3dIndexCount].v0 = g_d3dVertexCount;
			g_triBuffer[g_d3dIndexCount].v1 = g_d3dVertexCount + 1;
			g_triBuffer[g_d3dIndexCount].v2 = g_d3dVertexCount + 2;
			g_triBuffer[g_d3dIndexCount].texture = NULL;
			g_triBuffer[g_d3dIndexCount].flags = 0x8000;
			++g_d3dIndexCount;
			g_triBuffer[g_d3dIndexCount].v0 = g_d3dVertexCount;
			g_triBuffer[g_d3dIndexCount].v1 = g_d3dVertexCount + 2;
			g_triBuffer[g_d3dIndexCount].v2 = g_d3dVertexCount + 3;
			g_triBuffer[g_d3dIndexCount].texture = NULL;
			g_triBuffer[g_d3dIndexCount].flags = 0x8000;
			++g_d3dIndexCount;
			g_d3dVertexCount += 4;
		}
		start = bottom - cornerHeight;
		end = bottom;
		if (start < 0) {
			start = 0;
		}
		if (end >= g_flightVpHeight) {
			end = g_flightVpHeight - 1;
		}
		if (start < end) {
			g_flightVertexBuffer[g_d3dVertexCount].sx = g_flightVpOriginX + (float)right;
			g_flightVertexBuffer[g_d3dVertexCount].sy = g_flightVpOriginY + (float)start;
			g_flightVertexBuffer[g_d3dVertexCount + 1].sx = g_flightVpOriginX + (float)right;
			g_flightVertexBuffer[g_d3dVertexCount + 1].sy = g_flightVpOriginY + (float)end;
			g_flightVertexBuffer[g_d3dVertexCount + 2].sx = g_flightVpOriginX + (float)(right + 1);
			g_flightVertexBuffer[g_d3dVertexCount + 2].sy = g_flightVpOriginY + (float)end;
			g_flightVertexBuffer[g_d3dVertexCount + 3].sx = g_flightVpOriginX + (float)(right + 1);
			g_flightVertexBuffer[g_d3dVertexCount + 3].sy = g_flightVpOriginY + (float)start;
			for (i = 0; i < 4; ++i) {
				g_flightVertexBuffer[i + g_d3dVertexCount].sz = depthZ;
				g_flightVertexBuffer[i + g_d3dVertexCount].rhw = depthZ;
				g_flightVertexBuffer[i + g_d3dVertexCount].tu = 0.0f;
				g_flightVertexBuffer[i + g_d3dVertexCount].tv = 0.0f;
				g_flightVertexBuffer[i + g_d3dVertexCount].color = color;
				g_flightVertexBuffer[i + g_d3dVertexCount].specular = 0;
			}
			g_triBuffer[g_d3dIndexCount].v0 = g_d3dVertexCount;
			g_triBuffer[g_d3dIndexCount].v1 = g_d3dVertexCount + 1;
			g_triBuffer[g_d3dIndexCount].v2 = g_d3dVertexCount + 2;
			g_triBuffer[g_d3dIndexCount].texture = NULL;
			g_triBuffer[g_d3dIndexCount].flags = 0x8000;
			++g_d3dIndexCount;
			g_triBuffer[g_d3dIndexCount].v0 = g_d3dVertexCount;
			g_triBuffer[g_d3dIndexCount].v1 = g_d3dVertexCount + 2;
			g_triBuffer[g_d3dIndexCount].v2 = g_d3dVertexCount + 3;
			g_triBuffer[g_d3dIndexCount].texture = NULL;
			g_triBuffer[g_d3dIndexCount].flags = 0x8000;
			++g_d3dIndexCount;
			g_d3dVertexCount += 4;
		}
	}
}

// FUNCTION: XWA 0x4531F0
void Mfd_DrawMissionGoalsPage(int mfdSide, void* mfdSurface) {
	uint16_t playerIff;
	uint16_t paneWidth;
	int16_t paneHeight;
	int16_t lineStep;
	int visibleLineCount;
	int16_t lastVisibleLine;
	uint16_t cursorY;
	int lineIndex;
	char buffer[80];
	int16_t sectionIdx;
	uint16_t goalKind;
	int16_t pairIdx;
	int16_t triggerIdx;
	int16_t goalIdx;
	int16_t fgIdx;
	int16_t cachedLineIdx;

	paneHeight = g_hudMfdPaneHeight;
	paneWidth = g_hudMfdPaneWidth;
	visibleLineCount = 0;

	FlightText_SetFontTier(0);
	lineStep = (uint8_t)g_flightFontLineHeight + 2;
	if (mfdSide == 2 && g_mfdGoalsBothSidesShowingPage) {
		g_mfdGoalsRedrawNeeded = 1;
	}
	if (mfdSide == 1) {
		g_mfdGoalsCurrentTotalLines = g_mfdGoalsLeftTotalLines;
	} else {
		g_mfdGoalsCurrentTotalLines = g_mfdGoalsRightTotalLines;
	}
	if (mfdSide == 1) {
		g_mfdGoalsCurrentScrollTop = g_mfdGoalsLeftScrollTop;
	} else {
		g_mfdGoalsCurrentScrollTop = g_mfdGoalsRightScrollTop;
	}

	playerIff = (uint16_t)g_players[g_localPlayer].playerIff;
	for (sectionIdx = 0; sectionIdx < 4; ++sectionIdx) {
		g_mfdGoalsLineCounts[sectionIdx] = 0;
		if (sectionIdx == 1 && !g_inHangarReady &&
			(g_missionFlightRuntimeState.teamGoalStatus[playerIff][TEAM_GOAL_SECONDARY] == 1 ||
			 g_missionFlightRuntimeState.teamGoalStatus[playerIff][TEAM_GOAL_PRIMARY] == 2)) {
			continue;
		}

		for (goalKind = 0; goalKind <= 2u; ++goalKind) {
			uint16_t globalState;
			uint16_t displayState;

			globalState = g_missionFlightRuntimeState.teamGlobalGoalState[playerIff][goalKind];
			if (globalState != 0 &&
				(globalState == g_mfdGoalsDisplayStateBySectionType[sectionIdx][goalKind] ||
				 globalState == g_mfdGoalsCountAltStateBySectionType[sectionIdx][goalKind])) {
				for (pairIdx = 0; pairIdx < 2; ++pairIdx) {
					int teamOrVariable;

					teamOrVariable = playerIff;
					for (triggerIdx = 0; triggerIdx < 2; ++triggerIdx) {
						uint16_t condition;
						const XwaTrigger* trigger;
						uint8_t result;

						/* For the second trigger of a pair, trigger[1] is the end of the pair. */
						trigger = &g_missionGlobalGoals[playerIff][goalKind]
									   .triggerPairs[pairIdx]
									   .triggers[triggerIdx];
						condition = trigger->condition;
						if (condition == 39 || condition == 10 || condition == 0) {
							continue;
						}
						if (trigger[1].condition == 39 && trigger[1].variableType == TRIGVAR_TEAM) {
							teamOrVariable = trigger[1].variable;
						}
						result = Mission_EvaluateCondition(trigger, 0, teamOrVariable);
						if ((result & g_mfdGoalsConditionMaskBySectionType[sectionIdx][goalKind]) != 0 &&
							(result != 4 || g_missionGlobalGoals[playerIff][goalKind].activeSequence == 0 ||
							 g_missionGlobalGoals[playerIff][goalKind].activeSequence ==
								 g_missionFlightRuntimeState.teamActiveGoalSequence[playerIff])) {
							++g_mfdGoalsLineCounts[sectionIdx];
							if (goalKind == 2) {
								++g_mfdGoalsLineCounts[sectionIdx];
							}
						}
					}
				}
			}

			displayState = g_mfdGoalsDisplayStateBySectionType[sectionIdx][goalKind];
			for (goalIdx = 0; goalIdx < 8; ++goalIdx) {
				for (fgIdx = 0; fgIdx < (int16_t)g_missionHeader.numFlightGroups; ++fgIdx) {
					if (g_missionFlightGroups[fgIdx].fg.fgGoals[goalIdx].payload.enabledForTeam[playerIff] ==
							0 ||
						!g_missionFgStats[fgIdx].arrivalEnabled ||
						g_missionFlightGroups[fgIdx].fg.fgGoals[goalIdx].payload.argument != goalKind ||
						g_missionFgStats[fgIdx].goalState[8u * playerIff + goalIdx] != displayState) {
						continue;
					}

					if (g_missionFlightGroups[fgIdx].fg.fgGoals[goalIdx].payload.activeSequence >= 7u) {
						if (displayState == 2 || displayState == 1) {
							++g_mfdGoalsLineCounts[sectionIdx];
						}
					} else {
						if (goalKind == 2) {
							if (sectionIdx == 0 &&
								250 * g_missionFlightGroups[fgIdx].fg.fgGoals[goalIdx].payload.points < 0) {
								g_mfdGoalsLineCounts[0] += 2;
							} else if (sectionIdx == 2 && 250 * g_missionFlightGroups[fgIdx]
																	  .fg.fgGoals[goalIdx]
																	  .payload.points >=
															  0) {
								g_mfdGoalsLineCounts[2] += 2;
							}
						} else if (displayState == 2 || displayState == 1 ||
								   g_missionFlightGroups[fgIdx].fg.fgGoals[goalIdx].payload.activeSequence ==
									   0 ||
								   g_missionFlightGroups[fgIdx].fg.fgGoals[goalIdx].payload.activeSequence ==
									   g_missionFlightRuntimeState.teamActiveGoalSequence[playerIff]) {
							++g_mfdGoalsLineCounts[sectionIdx];
						}
					}
				}
			}

			if (g_mfdGoalsLineCounts[sectionIdx] != 0) {
				++g_mfdGoalsLineCounts[sectionIdx];
			}
			visibleLineCount += g_mfdGoalsLineCounts[sectionIdx];
		}
	}
	if ((mfdSide == 1 && g_mfdLeftNeedsRedraw) || (mfdSide == 2 && g_mfdRightNeedsRedraw)) {
		if (mfdSide == 1) {
			g_mfdGoalsLeftScrollTop = 0;
			g_mfdGoalsCurrentScrollTop = 0;
			g_mfdGoalsRedrawNeeded = 1;
			g_mfdGoalsCachedVisibleGoalCount = 0;
			g_mfdGoalsCurrentTotalLines = 0;
			g_mfdGoalsCachedPrimaryStatus = -1;
			g_mfdGoalsCachedSecondaryStatus = -1;
			g_mfdGoalsCachedMissionScore = 0;
			g_mfdGoalsCachedBonusScore = 0;
			g_mfdLeftNeedsRedraw = 0;
		}
		if (mfdSide == 2) {
			g_mfdGoalsRightScrollTop = 0;
			g_mfdGoalsCurrentScrollTop = 0;
			g_mfdGoalsRedrawNeeded = 1;
			g_mfdGoalsCachedVisibleGoalCount = 0;
			g_mfdGoalsCurrentTotalLines = 0;
			g_mfdGoalsCachedPrimaryStatus = -1;
			g_mfdGoalsCachedSecondaryStatus = -1;
			g_mfdGoalsCachedMissionScore = 0;
			g_mfdGoalsCachedBonusScore = 0;
			g_mfdRightNeedsRedraw = 0;
		}
	} else {
		if (mfdSide == g_players[g_localPlayer].mfd.activeIndex) {
			switch (g_currentActionKey) {
				case 0x00a6:
					if (g_mfdGoalsCurrentScrollTop > 0) {
						if (mfdSide == 1) {
							g_mfdGoalsCurrentScrollTop = --g_mfdGoalsLeftScrollTop;
						} else if (mfdSide == 2) {
							g_mfdGoalsCurrentScrollTop = --g_mfdGoalsRightScrollTop;
						}
						g_mfdGoalsRedrawNeeded = 1;
					}
					break;

				case 0x00a7:
					if (g_mfdGoalsCurrentScrollTop <= g_mfdGoalsCurrentTotalLines - paneHeight / lineStep) {
						if (mfdSide == 1) {
							++g_mfdGoalsLeftScrollTop;
							++g_mfdGoalsCurrentScrollTop;
						} else if (mfdSide == 2) {
							++g_mfdGoalsRightScrollTop;
							++g_mfdGoalsCurrentScrollTop;
						}
						g_mfdGoalsRedrawNeeded = 1;
					}
					break;
			}
		}

		if (visibleLineCount != g_mfdGoalsCachedVisibleGoalCount) {
			g_mfdGoalsCachedVisibleGoalCount = visibleLineCount;
			g_mfdGoalsRedrawNeeded = 1;
		}
		for (cachedLineIdx = 0; cachedLineIdx < 8; ++cachedLineIdx) {
			if (g_mfdGoalsCachedLineCounts[cachedLineIdx] != g_mfdGoalsLineCounts[cachedLineIdx]) {
				g_mfdGoalsRedrawNeeded = 1;
				break;
			}
		}
		if (g_mfdGoalsCachedPrimaryStatus !=
				g_missionFlightRuntimeState
					.teamGoalStatus[(uint16_t)g_players[g_localPlayer].playerIff][TEAM_GOAL_PRIMARY] ||
			g_mfdGoalsCachedSecondaryStatus !=
				g_missionFlightRuntimeState
					.teamGoalStatus[(uint16_t)g_players[g_localPlayer].playerIff][TEAM_GOAL_SECONDARY]) {
			g_mfdGoalsRedrawNeeded = 1;
		}
		if (g_mfdGoalsCachedMissionScore != g_players[g_localPlayer].missionStats.missionScore ||
			g_mfdGoalsCachedBonusScore !=
				(g_players[g_localPlayer].missionStats.missionBonusScoreTenths +
				 g_missionFlightRuntimeState
					 .teamScores[TEAM_SCORE_BONUS_TENTHS][(uint16_t)g_players[g_localPlayer].playerIff]) /
					10) {
			g_mfdGoalsRedrawNeeded = 1;
		}
	}

	if ((int16_t)g_playerFlightTransientTimers[g_localPlayer].field_0E <= 0) {
		g_playerFlightTransientTimers[g_localPlayer].field_0E = 472;
		g_mfdGoalsRedrawNeeded = 1;
	}

	lastVisibleLine = paneHeight / lineStep + g_mfdGoalsCurrentScrollTop - 2;

	if (g_mfdGoalsRedrawNeeded || g_useHardware3D) {
		if (g_useHardware3D) {
			if (mfdSide == 1) {
				FlightText_SetRenderOffset((int16_t)g_hudMfdTextInsetX,
										   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
			} else {
				FlightText_SetRenderOffset((int16_t)(g_screenWidth - g_hudMfdPaneWidth - g_hudMfdTextInsetX),
										   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
			}
		} else {
			FlightSw_SetRenderTarget(mfdSurface, (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
									 g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
		}
		FlightText_SetClipRect(0, 0, paneWidth, paneHeight);
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}
		lineIndex = 0;
		FlightText_SetWordWrap(1);
		FlightText_SetClearLineBackground(1u);
		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		{
			int16_t statusTitleIdx;
			int color;
			int bonusScoreTenths;

			FlightText_SetScratch(g_strGoalTitles[4]);
			statusTitleIdx = 4;

			switch (g_missionFlightRuntimeState
						.teamGoalStatus[(uint16_t)g_players[g_localPlayer].playerIff][TEAM_GOAL_PRIMARY]) {
				case 0:
					switch (g_missionFlightRuntimeState.teamGoalStatus[(uint16_t)g_players[g_localPlayer]
																		   .playerIff][TEAM_GOAL_SECONDARY]) {
						case 0:
						case 2:
							color = 0x4eu;
							statusTitleIdx = 7;
							break;
						case 1:
							color = 0x4au;
							statusTitleIdx = 6;
							break;
					}
					break;

				case 1:
					switch (g_missionFlightRuntimeState.teamGoalStatus[(uint16_t)g_players[g_localPlayer]
																		   .playerIff][TEAM_GOAL_SECONDARY]) {
						case 0:
						case 2:
							color = 0x52u;
							statusTitleIdx = 5;
							break;
						case 1:
							color = 0x46u;
							statusTitleIdx = 8;
							break;
					}
					break;

				case 2:
					color = 0x4au;
					statusTitleIdx = 6;
					break;
			}

			FlightText_AppendScratchChar(' ');
			FlightText_AppendScratchString(g_strGoalTitles[statusTitleIdx]);
			FlightText_SetCursor(0, 0);
			FlightText_SetColor(color);
			FlightText_DrawStringCentered(g_flightTextScratchBuffer);

			bonusScoreTenths =
				g_players[g_localPlayer].missionStats.missionBonusScoreTenths +
				g_missionFlightRuntimeState
					.teamScores[TEAM_SCORE_BONUS_TENTHS][(uint16_t)g_players[g_localPlayer].playerIff];
			g_mfdGoalsCachedMissionScore = g_players[g_localPlayer].missionStats.missionScore;
			g_mfdGoalsCachedBonusScore = bonusScoreTenths / 10;
			sprintf(buffer, "%s: %ld   %s %ld", g_strOverlayStrings[11], (long)g_mfdGoalsCachedMissionScore,
					g_strOverlayStrings[22], (long)g_mfdGoalsCachedBonusScore);
			FlightText_SetCursor(0, lineStep);
			FlightText_SetColor(color);
			FlightText_DrawStringCentered(buffer);
			cursorY = 2 * lineStep;
		}

		for (sectionIdx = 0; sectionIdx < 4; ++sectionIdx) {
			uint8_t titlePending;

			if (sectionIdx == 1 && !g_inHangarReady &&
				(g_missionFlightRuntimeState.teamGoalStatus[playerIff][TEAM_GOAL_SECONDARY] == 1 ||
				 g_missionFlightRuntimeState.teamGoalStatus[playerIff][TEAM_GOAL_PRIMARY] == 2)) {
				continue;
			}

			FlightText_SetColor(g_goalTitleColorByIndex[sectionIdx]);
			titlePending = 1;
			for (goalKind = 0; goalKind <= 2u; ++goalKind) {
				uint16_t globalState;
				uint16_t displayState;

				if (g_mfdGoalsLineCounts[sectionIdx] == 0) {
					continue;
				}

				globalState = g_missionFlightRuntimeState.teamGlobalGoalState[playerIff][goalKind];
				if (globalState != 0 &&
					(globalState == g_mfdGoalsDisplayStateBySectionType[sectionIdx][goalKind] ||
					 globalState == g_mfdGoalsCountAltStateBySectionType[sectionIdx][goalKind])) {
					int16_t triggerOrdinal;
					uint8_t bonusPrefixWidth;

					triggerOrdinal = 0;
					bonusPrefixWidth = 0;
					for (pairIdx = 0; pairIdx < 2; ++pairIdx) {
						uint16_t teamOrVariable;

						teamOrVariable = playerIff;
						for (triggerIdx = 0; triggerIdx < 2; ++triggerIdx, ++triggerOrdinal) {
							uint16_t condition;
							uint16_t targetType;
							uint16_t targetId;
							uint16_t amountOp;
							const XwaTrigger* trigger;
							uint8_t result;
							int16_t extraHeight;

							trigger = &g_missionGlobalGoals[playerIff][goalKind]
										   .triggerPairs[pairIdx]
										   .triggers[triggerIdx];
							condition = trigger->condition;
							targetType = trigger->variableType;
							targetId = trigger->variable;
							amountOp = trigger->amount;
							if (condition == 39 || condition == 10 || condition == 0) {
								continue;
							}
							if (trigger[1].condition == 39 && trigger[1].variableType == TRIGVAR_TEAM) {
								teamOrVariable = trigger[1].variable;
							}
							result = Mission_EvaluateCondition(trigger, 0, teamOrVariable);
							if ((result & g_mfdGoalsConditionMaskBySectionType[sectionIdx][goalKind]) == 0 ||
								(result == 4 &&
								 g_missionGlobalGoals[playerIff][goalKind].activeSequence != 0 &&
								 g_missionGlobalGoals[playerIff][goalKind].activeSequence !=
									 g_missionFlightRuntimeState.teamActiveGoalSequence[playerIff])) {
								continue;
							}

							if (goalKind == 2 && bonusPrefixWidth == 0) {
								int points;

								points = 250 * g_missionGlobalGoals[playerIff][2].rawPoints;
								if ((sectionIdx == 0 && points >= 0) || (sectionIdx == 2 && points < 0)) {
									goto draw_flight_group_goals;
								}
								if (titlePending) {
									if (lineIndex >= g_mfdGoalsCurrentScrollTop &&
										lineIndex < lastVisibleLine) {
										FlightText_SetCursor(0, cursorY);
										FlightText_DrawStringCentered(g_strGoalTitles[sectionIdx]);
										cursorY += lineStep;
									}
									titlePending = 0;
									++lineIndex;
								}
								FlightText_SetCursor(0, cursorY);
								sprintf(buffer, "(%s %ld) ", g_strOverlayStrings[points < 0 ? 23 : 22],
										(long)(points / 10));
								FlightText_SetColor(points < 0 ? 0x4a : 0x52);
								FlightText_DrawString(buffer);
								FlightText_SetColor(g_goalTitleColorByIndex[sectionIdx]);
								bonusPrefixWidth = FlightText_MeasureStringWidth(buffer);
							}

							if (titlePending) {
								if (lineIndex >= g_mfdGoalsCurrentScrollTop && lineIndex < lastVisibleLine) {
									FlightText_SetCursor(0, cursorY);
									FlightText_DrawStringCentered(g_strGoalTitles[sectionIdx]);
									cursorY += lineStep;
								}
								titlePending = 0;
								++lineIndex;
							}
							extraHeight = 0;
							if (lineIndex >= g_mfdGoalsCurrentScrollTop && lineIndex <= lastVisibleLine) {
								const char* overrideText;
								uint16_t goalStatus;
								int16_t savedX;
								int percentComplete;

								overrideText = NULL;
								if (g_globalGoalOverrideStringHandles
										[playerIff][goalKind][triggerOrdinal]
										[g_mfdGoalsDisplayStateBySectionType[sectionIdx][goalKind] & 3] !=
									0) {
									overrideText = (const char*)Memory_LockHandle(
										g_globalGoalOverrideStringHandles
											[playerIff][goalKind][triggerOrdinal]
											[g_mfdGoalsDisplayStateBySectionType[sectionIdx][goalKind] & 3]);
								}
								FlightText_SetCursor(0, cursorY);
								goalStatus = (sectionIdx == 2 && goalKind == 1)
												 ? 5u
												 : g_mfdGoalsDisplayStateBySectionType[sectionIdx][goalKind];
								if (goalKind == 2) {
									g_flightCursorX += bonusPrefixWidth;
								}
								if (overrideText != NULL) {
									savedX = g_flightCursorX;
									FlightText_DrawString(overrideText);
									if (g_missionFlightRuntimeState
												.globalGoalTriggerCounts[GOAL_TRIGGER_COUNTER_TOTAL]
																		[playerIff][goalKind]
																		[triggerOrdinal] <= 1 ||
										condition == 6 || condition == 7 || condition == 30 ||
										condition == 31 || condition == 32 || condition == 33) {
										g_flightDrawCharFn('\n');
										g_flightCursorX = savedX;
										if (g_flightCursorX + FlightText_MeasureStringWidth(overrideText) >
											g_flightClipRight - g_hudMfdTextInsetX) {
											extraHeight = g_flightFontLineHeight + 1;
										} else {
											extraHeight = 0;
										}
										cursorY += g_flightFontLineHeight + extraHeight + 2;
									} else {
										sprintf(
											buffer, " (%ld%%)",
											(long)(100 *
												   g_missionFlightRuntimeState
													   .globalGoalTriggerCounts[GOAL_TRIGGER_COUNTER_CURRENT]
																			   [playerIff][goalKind]
																			   [triggerOrdinal] /
												   g_missionFlightRuntimeState
													   .globalGoalTriggerCounts[GOAL_TRIGGER_COUNTER_TOTAL]
																			   [playerIff][goalKind]
																			   [triggerOrdinal]));
										if (sectionIdx == 0 || sectionIdx == 3) {
											FlightText_SetColor(0x4au);
										} else if (sectionIdx == 2 || sectionIdx == 1) {
											FlightText_SetColor(0x52u);
										} else {
											FlightText_SetColor(0x43u);
										}
										FlightText_SetScratch(overrideText);
										FlightText_AppendScratchString(buffer);
										FlightText_DrawString(buffer);
										FlightText_SetColor(g_goalTitleColorByIndex[sectionIdx]);
										g_flightDrawCharFn('\n');
										g_flightCursorX = savedX;
										if (g_flightTextScratchBuffer != NULL &&
											g_flightCursorX +
													FlightText_MeasureStringWidth(g_flightTextScratchBuffer) >
												g_flightClipRight - g_hudMfdTextInsetX) {
											extraHeight = g_flightFontLineHeight + 1;
										} else {
											extraHeight = 0;
										}
										cursorY += g_flightFontLineHeight + extraHeight + 2;
									}
								} else {
									if (g_missionFlightRuntimeState
												.globalGoalTriggerCounts[GOAL_TRIGGER_COUNTER_TOTAL]
																		[playerIff][goalKind]
																		[triggerOrdinal] <= 1 ||
										condition == 6 || condition == 7 || condition == 30 ||
										condition == 31 || condition == 32 || condition == 33) {
										percentComplete = -1;
									} else {
										percentComplete =
											100 *
											g_missionFlightRuntimeState
												.globalGoalTriggerCounts[GOAL_TRIGGER_COUNTER_CURRENT]
																		[playerIff][goalKind]
																		[triggerOrdinal] /
											g_missionFlightRuntimeState
												.globalGoalTriggerCounts[GOAL_TRIGGER_COUNTER_TOTAL]
																		[playerIff][goalKind][triggerOrdinal];
									}
									extraHeight =
										goals_outputgoal(targetId, condition, targetType, goalStatus,
														 amountOp, 0, NULL, percentComplete, sectionIdx);
									cursorY += extraHeight;
									if ((uint16_t)extraHeight <= lineStep) {
										extraHeight = 0;
									}
								}
								if (overrideText != NULL) {
									Memory_UnlockHandle(
										g_globalGoalOverrideStringHandles
											[playerIff][goalKind][triggerOrdinal]
											[g_mfdGoalsDisplayStateBySectionType[sectionIdx][goalKind] & 3u]);
								}
							}
							if ((uint16_t)extraHeight > 2 * lineStep) {
								lineIndex += (uint16_t)extraHeight / lineStep;
							} else if (extraHeight != 0) {
								lineIndex += 2;
							} else {
								++lineIndex;
							}
						}
					}
				}

			draw_flight_group_goals:
				displayState = g_mfdGoalsDisplayStateBySectionType[sectionIdx][goalKind];
				for (goalIdx = 0; goalIdx < 8; ++goalIdx) {
					for (fgIdx = 0; fgIdx < (int16_t)g_missionHeader.numFlightGroups; ++fgIdx) {
						uint16_t condition;
						uint16_t parameter;
						uint16_t amount;
						uint8_t activeSequence;
						int points;
						int16_t extraHeight;

						if (g_missionFlightGroups[fgIdx]
									.fg.fgGoals[goalIdx]
									.payload.enabledForTeam[playerIff] == 0 ||
							!g_missionFgStats[fgIdx].arrivalEnabled ||
							g_missionFlightGroups[fgIdx].fg.fgGoals[goalIdx].payload.argument != goalKind ||
							g_missionFgStats[fgIdx].goalState[8u * playerIff + goalIdx] != displayState) {
							continue;
						}
						condition = g_missionFlightGroups[fgIdx].fg.fgGoals[goalIdx].payload.condition;
						if (condition == 10 || condition == 0) {
							continue;
						}

						activeSequence =
							g_missionFlightGroups[fgIdx].fg.fgGoals[goalIdx].payload.activeSequence;
						if (activeSequence >= 7u && displayState != 2 && displayState != 1) {
							continue;
						}
						if (goalKind == 2) {
							points = 250 * g_missionFlightGroups[fgIdx].fg.fgGoals[goalIdx].payload.points;
							if ((sectionIdx == 0 && points >= 0) || (sectionIdx == 2 && points < 0)) {
								continue;
							}
						}
						if (displayState != 2 && displayState != 1 && activeSequence != 0 &&
							activeSequence != g_missionFlightRuntimeState.teamActiveGoalSequence[playerIff]) {
							continue;
						}

						if (titlePending) {
							if (lineIndex >= g_mfdGoalsCurrentScrollTop && lineIndex < lastVisibleLine) {
								FlightText_SetCursor(0, cursorY);
								FlightText_DrawStringCentered(g_strGoalTitles[sectionIdx]);
								cursorY += lineStep;
							}
							titlePending = 0;
							++lineIndex;
						}
						amount = g_missionFlightGroups[fgIdx].fg.fgGoals[goalIdx].payload.amount;
						parameter = g_missionFlightGroups[fgIdx].fg.fgGoals[goalIdx].payload.parameter;
						extraHeight = 0;
						if (lineIndex >= g_mfdGoalsCurrentScrollTop && lineIndex <= lastVisibleLine) {
							const char* overrideText;
							uint16_t goalStatus;
							int16_t savedX;

							overrideText = NULL;
							if (g_missionFgOverrideStringHandles
									[fgIdx][goalIdx]
									[g_mfdGoalsDisplayStateBySectionType[sectionIdx][goalKind] & 3] != 0) {
								overrideText = (const char*)Memory_LockHandle(
									g_missionFgOverrideStringHandles
										[fgIdx][goalIdx]
										[g_mfdGoalsDisplayStateBySectionType[sectionIdx][goalKind] & 3]);
							}
							FlightText_SetCursor(0, cursorY);
							goalStatus = (sectionIdx == 2 && goalKind == 1)
											 ? 5
											 : g_mfdGoalsDisplayStateBySectionType[sectionIdx][goalKind];
							if (goalKind == 2) {
								points =
									250 * g_missionFlightGroups[fgIdx].fg.fgGoals[goalIdx].payload.points;
								sprintf(buffer, "(%s %ld) ", g_strOverlayStrings[points < 0 ? 23 : 22],
										(long)(points / 10));
								FlightText_SetColor(points < 0 ? 0x4a : 0x52);
								FlightText_DrawString(buffer);
								FlightText_SetColor(g_goalTitleColorByIndex[sectionIdx]);
							}
							if (overrideText != NULL) {
								savedX = g_flightCursorX;
								FlightText_DrawString(overrideText);
								g_flightDrawCharFn('\n');
								g_flightCursorX = savedX;
								if (g_flightCursorX + FlightText_MeasureStringWidth(overrideText) >
									g_flightClipRight - g_hudMfdTextInsetX) {
									extraHeight = g_flightFontLineHeight + 1;
								} else {
									extraHeight = 0;
								}
								cursorY += g_flightFontLineHeight + extraHeight + 2;
							} else {
								extraHeight = goals_outputgoal((uint16_t)fgIdx, condition, 1, goalStatus,
															   amount, parameter, NULL, -1, sectionIdx);
								cursorY += extraHeight;
								if ((uint16_t)extraHeight <= lineStep) {
									extraHeight = 0;
								}
							}
							if (overrideText != NULL) {
								Memory_UnlockHandle(
									g_missionFgOverrideStringHandles
										[fgIdx][goalIdx]
										[g_mfdGoalsDisplayStateBySectionType[sectionIdx][goalKind] & 3]);
							}
						}
						if ((uint16_t)extraHeight > 2 * lineStep) {
							lineIndex += (uint16_t)extraHeight / lineStep;
						} else if (extraHeight != 0) {
							lineIndex += 2;
						} else {
							++lineIndex;
						}
					}
				}
			}
		}

		if (mfdSide == 1) {
			g_mfdGoalsLeftTotalLines = lineIndex;
		} else {
			g_mfdGoalsRightTotalLines = lineIndex;
		}
		playerIff = (uint16_t)g_players[g_localPlayer].playerIff;
		memcpy(g_mfdGoalsCachedLineCounts, g_mfdGoalsLineCounts, sizeof(g_mfdGoalsCachedLineCounts));
		g_mfdGoalsCachedPrimaryStatus =
			g_missionFlightRuntimeState.teamGoalStatus[playerIff][TEAM_GOAL_PRIMARY];
		g_mfdGoalsCachedSecondaryStatus =
			g_missionFlightRuntimeState.teamGoalStatus[playerIff][TEAM_GOAL_SECONDARY];
	}

	if (mfdSide == 1 && g_players[g_localPlayer].mfd.page[1] == g_players[g_localPlayer].mfd.page[2]) {
		g_mfdGoalsBothSidesShowingPage = 1;
	}
	if (mfdSide == 2 && g_mfdGoalsBothSidesShowingPage) {
		g_mfdGoalsBothSidesShowingPage = 0;
	}
	g_mfdGoalsRedrawNeeded = 0;
	FlightText_SetWordWrap(0);
	FlightText_SetClearLineBackground(0);
	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
		if (mfdSide == 1) {
			Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0, 5u,
								  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
								  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
								  (uint16_t)(g_hudMfdPaneWidth * g_flight16bppBytesPerPixel));
		} else {
			Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0,
								  (uint16_t)(g_screenWidth - g_hudMfdPaneWidth),
								  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
								  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
								  (uint16_t)(g_hudMfdPaneWidth * g_flight16bppBytesPerPixel));
		}
	}
}

// FUNCTION: XWA 0x4547B0
int16_t goals_outputgoal(uint16_t targetId, uint16_t condition, uint16_t targetType, uint16_t goalStatus,
						 uint16_t amountOp, uint16_t timeLimit5SecUnits, const char* conditionTextOverride,
						 int percentComplete, int goalTitleIndex) {
	int16_t lineHeight;
	int16_t consumedHeight;
	int amountTextVariant;
	const char* text;
	char timeText[32];
	char percentText[80];

	goalStatus = (uint16_t)(47 * g_goalStatusConditionRowBlock[goalStatus]);
	amountTextVariant = g_goalAmountTextVariantByOp[amountOp];
	lineHeight = (int16_t)((uint16_t)g_flightFontLineHeight + 2u);
	consumedHeight = lineHeight;

	if (targetType == GOALS_TARGET_FLIGHT_GROUP) {
		if (amountOp == GOALS_AMOUNT_SPECIAL_CARGO) {
			uint16_t objectType;

			objectType =
				g_objectTypeTables.craftTypeToObjectType[g_missionFlightGroups[targetId].fg.craftType];
			text = goals_GetObjectTypeDisplayName(objectType, 0);
			(void)goals_ExtraLineIfWouldWrap(text);
			FlightText_DrawString(text);
			g_flightDrawCharFn(' ');
			FlightText_DrawString(g_missionFlightGroups[targetId].fg.name);
			g_flightDrawCharFn(' ');
			if (g_missionFgStats[targetId].specialCargoOutcome[8]) {
				g_flightDrawCharFn(g_missionFlightGroups[targetId].fg.specialCargoCraft + '1');
			} else {
				g_flightDrawCharFn('?');
			}
			FlightText_DrawString(": ");
			if (conditionTextOverride != NULL) {
				consumedHeight = (int16_t)(lineHeight + goals_ExtraLineIfWouldWrap(conditionTextOverride));
				FlightText_DrawString(conditionTextOverride);
			} else {
				consumedHeight =
					(int16_t)(lineHeight +
							  goals_DrawConditionText(g_missionFlightGroups[targetId].fg.craftType, condition,
													  amountTextVariant, (int16_t)goalStatus));
			}
		} else if (amountOp == GOALS_AMOUNT_INSPECT_SPECIAL_CARGO) {
			uint16_t objectType;

			objectType =
				g_objectTypeTables.craftTypeToObjectType[g_missionFlightGroups[targetId].fg.craftType];
			text = goals_GetObjectTypeDisplayName(objectType, 0);
			(void)goals_ExtraLineIfWouldWrap(text);
			FlightText_DrawString(text);
			g_flightDrawCharFn(' ');
			FlightText_DrawString(g_missionFlightGroups[targetId].fg.name);
			g_flightDrawCharFn(' ');
			if (g_missionFgStats[targetId].specialCargoOutcome[8]) {
				g_flightDrawCharFn(g_missionFlightGroups[targetId].fg.specialCargoCraft + '1');
			} else {
				g_flightDrawCharFn('?');
			}
			FlightText_DrawString(": ");
			if (conditionTextOverride != NULL) {
				consumedHeight = (int16_t)(lineHeight + goals_ExtraLineIfWouldWrap(conditionTextOverride));
				FlightText_DrawString(conditionTextOverride);
			} else {
				consumedHeight =
					(int16_t)(lineHeight +
							  goals_DrawConditionText(g_missionFlightGroups[targetId].fg.craftType, condition,
													  amountTextVariant, (int16_t)goalStatus));
			}
		} else if (g_missionFgStats[targetId].outcomeCount[0] > 1u) {
			uint16_t objectType;
			int16_t usePlural;

			usePlural =
				(amountOp == GOALS_AMOUNT_ALL_BUT_ONE || amountOp == GOALS_AMOUNT_ALL_EXCEPT_PLAYER) ? 10 : 0;
			objectType =
				g_objectTypeTables.craftTypeToObjectType[g_missionFlightGroups[targetId].fg.craftType];
			text = goals_GetObjectTypeDisplayName(objectType, usePlural);
			(void)goals_ExtraLineIfWouldWrap(text);
			FlightText_DrawString(text);
			g_flightDrawCharFn(' ');
			FlightText_DrawString(g_missionFlightGroups[targetId].fg.name);
			FlightText_DrawString(": ");
			if (conditionTextOverride != NULL) {
				consumedHeight = (int16_t)(lineHeight + goals_ExtraLineIfWouldWrap(conditionTextOverride));
				FlightText_DrawString(conditionTextOverride);
			} else {
				consumedHeight =
					(int16_t)(lineHeight +
							  goals_DrawConditionText(g_missionFlightGroups[targetId].fg.craftType, condition,
													  amountTextVariant, (int16_t)goalStatus));
			}
		} else {
			int16_t extraHeight;
			uint16_t objectType;

			objectType =
				g_objectTypeTables.craftTypeToObjectType[g_missionFlightGroups[targetId].fg.craftType];
			text = goals_GetObjectTypeDisplayName(objectType, 0);
			extraHeight = goals_ExtraLineIfWouldWrap(text);
			FlightText_DrawString(text);
			consumedHeight = (int16_t)(consumedHeight + extraHeight);
			g_flightDrawCharFn(' ');
			FlightText_DrawString(g_missionFlightGroups[targetId].fg.name);
			FlightText_DrawString(": ");
			if (conditionTextOverride != NULL) {
				extraHeight = goals_ExtraLineIfWouldWrap(conditionTextOverride);
				consumedHeight = (int16_t)(consumedHeight + extraHeight);
				FlightText_DrawString(conditionTextOverride);
			} else {
				consumedHeight = (int16_t)(consumedHeight + goals_DrawConditionText(
																g_missionFlightGroups[targetId].fg.craftType,
																condition, 9u, (int16_t)goalStatus));
			}
		}

		if (timeLimit5SecUnits != 0) {
			uint16_t timeSeconds;
			int minutes;
			int seconds;

			timeSeconds = (uint16_t)(5u * timeLimit5SecUnits);
			minutes = timeSeconds / 60;
			seconds = timeSeconds - minutes * 60;
			if ((uint16_t)seconds < 10u) {
				sprintf(timeText, " (%s %ld:0%ld)", g_strConjunctions[7], (long)(uint16_t)minutes,
						(long)(uint16_t)seconds);
			} else {
				sprintf(timeText, " (%s %ld:%ld)", g_strConjunctions[7], (long)(uint16_t)minutes,
						(long)(uint16_t)seconds);
			}
			consumedHeight = (int16_t)(consumedHeight + goals_ExtraLineIfWouldWrap(timeText));
			FlightText_DrawString(timeText);
		}
	} else if (targetType == GOALS_TARGET_GLOBAL_GROUP) {
		if (conditionTextOverride != NULL) {
			int16_t extraHeight;
			uint16_t objectType;

			objectType =
				g_objectTypeTables.craftTypeToObjectType[g_missionFlightGroups[targetId].fg.craftType];
			text = goals_GetObjectTypeDisplayName(objectType, 0);
			extraHeight = goals_ExtraLineIfWouldWrap(text);
			FlightText_DrawString(text);
			consumedHeight = (int16_t)(lineHeight + extraHeight);
			extraHeight = goals_ExtraLineIfWouldWrap(g_missionFlightGroups[targetId].fg.name);
			consumedHeight = (int16_t)(consumedHeight + extraHeight);
			FlightText_DrawString(g_missionFlightGroups[targetId].fg.name);
			FlightText_DrawString(": ");
			extraHeight = goals_ExtraLineIfWouldWrap(conditionTextOverride);
			consumedHeight = (int16_t)(consumedHeight + extraHeight);
			FlightText_DrawString(conditionTextOverride);
		} else {
			FlightText_DrawString(g_missionHeader.body.globalGroups[targetId].name);
			FlightText_DrawString(": ");
			consumedHeight = (int16_t)(lineHeight + goals_DrawConditionText(
														g_missionFlightGroups[targetId].fg.craftType,
														condition, amountTextVariant, (int16_t)goalStatus));
		}
	} else {
		switch (targetType) {
			case GOALS_TARGET_SPECIES: {
				int16_t extraHeight;
				uint16_t objectType;

				objectType = g_objectTypeTables.craftTypeToObjectType[(uint16_t)(targetId + 1u)];
				text = goals_GetObjectTypeDisplayName(objectType, 1);
				extraHeight = goals_ExtraLineIfWouldWrap(text);
				FlightText_DrawString(text);
				consumedHeight = (int16_t)(lineHeight + extraHeight);
				FlightText_DrawString(": ");
				break;
			}

			case GOALS_TARGET_GENUS:
				FlightText_DrawString(g_strShipGenus[g_genusConvert[targetId]]);
				FlightText_DrawString(": ");
				break;

			case GOALS_TARGET_FAMILY:
				FlightText_DrawString(g_strShipFamily[(uint8_t)g_familyConvert[targetId]]);
				FlightText_DrawString(": ");
				break;

			case GOALS_TARGET_IFF:
				if (targetId >= 2u) {
					uint16_t nameOffset;

					nameOffset = (uint16_t)(g_missionHeader.body.iffNames[targetId - 2u][0] == '1');
					FlightText_DrawString(&g_missionHeader.body.iffNames[targetId - 2u][nameOffset]);
					FlightText_DrawString(g_strSides[2]);
				} else {
					FlightText_DrawString(g_strSides[targetId]);
				}
				FlightText_DrawString(": ");
				break;

			case GOALS_TARGET_CRAFT_WHEN:
			case GOALS_TARGET_STATUS:
				consumedHeight =
					(int16_t)(lineHeight + goals_DrawConditionText((uint16_t)(targetId + 1u), 0,
																   amountTextVariant, (int16_t)goalStatus));
				break;

			case GOALS_TARGET_AI_LEVEL:
#ifdef XWA_MODERN
				text = targetId == 1u ? g_strPressSpaceBar : NULL;
				consumedHeight = (int16_t)(consumedHeight + goals_ExtraLineIfWouldWrap(text));
				FlightText_DrawString(text);
#else
				consumedHeight = (int16_t)(consumedHeight + goals_ExtraLineIfWouldWrap(
																g_goalAiLevelString_BiasedBase[targetId]));
				FlightText_DrawString(g_goalAiLevelString_BiasedBase[targetId]);
#endif
				break;

			default:
				break;
		}

		consumedHeight =
			(int16_t)(consumedHeight + goals_DrawConditionText((uint16_t)(targetId + 1u), condition,
															   amountTextVariant, (int16_t)goalStatus));
	}

	if (percentComplete >= 0) {
		sprintf(percentText, " (%ld%%)", (long)percentComplete);
		if (goalTitleIndex == 0 || goalTitleIndex == 3) {
			FlightText_SetColor(0x4au);
		} else if (goalTitleIndex == 2 || goalTitleIndex == 1) {
			FlightText_SetColor(0x52u);
		} else {
			FlightText_SetColor(0x43u);
		}
		consumedHeight += goals_ExtraLineIfWouldWrap(percentText);
		FlightText_DrawString(percentText);
		FlightText_SetColor(g_goalTitleColorByIndex[goalTitleIndex]);
	}

	g_flightDrawCharFn('\n');
	return consumedHeight;
}

/* Inlined in the exe too: it compares the address of the local text buffers of
   goals_outputgoal with NULL, which only happens when a function is inlined. */
static __inline int16_t goals_ExtraLineIfWouldWrap(const char* text) {
	uint16_t width;
	uint16_t inset;
	int textEnd;
	int clipRight;

	if (text == NULL) {
		return 0;
	}

	width = FlightText_MeasureStringWidth(text);
	textEnd = g_flightCursorX + width;
	inset = g_hudMfdTextInsetX;
	clipRight = g_flightClipRight - inset;
	if (textEnd > clipRight) {
		return (int16_t)((uint16_t)g_flightFontLineHeight + 1u);
	}
	return 0;
}

/* Inlined in the exe too: goals_outputgoal contains this code six times, and
   reads the same unset variable when the object type has no name. */
static __inline const char* goals_GetObjectTypeDisplayName(uint16_t objectType, int plural) {
	ModelDefIndex modelIdx;
	const char* name;

#ifdef XWA_MODERN
	name = NULL;
#endif
	modelIdx = GetModelDefIndexFromType(objectType);
	if (modelIdx != (ModelDefIndex)0xffff) {
		if (plural) {
			name = g_strSpeciesNamesPlural[modelIdx];
		} else {
			name = g_modelDefs[modelIdx].shortName;
		}
	} else if (objectType >= OBJ_CommSat1 && objectType <= OBJ_NavBuoy2) {
		name = g_strBuoyNames[objectType - OBJ_CommSat1];
	}
	return name;
}

// FUNCTION: XWA 0x455330
int16_t goals_DrawConditionText(uint16_t craftType, uint16_t condition, uint16_t amountTextVariant,
								int16_t conditionRowBase) {
	int16_t result;
	const char* text = NULL;
	int16_t modelIndex;

	if (g_goalConditionTextVariantCount[condition] == 1) {
		amountTextVariant = 0;
	}

	condition = (uint16_t)(condition + conditionRowBase);
	craftType = g_objectTypeTables.craftTypeToObjectType[craftType];
	modelIndex = GetModelDefIndexFromType((ObjectTypeId)craftType);
	if (modelIndex != -1) {
		switch (g_craftGender[(uint16_t)modelIndex]) {
			case 0:
				text = g_strGoalCondMasculine[(size_t)condition * XWA_GOAL_CONDITION_TEXT_SLOTS +
											  amountTextVariant];
				break;
			case 1:
				text = g_strGoalCondFeminine[(size_t)condition * XWA_GOAL_CONDITION_TEXT_SLOTS +
											 amountTextVariant];
				break;
			case 2:
				text = g_strGoalCondNeutered[(size_t)condition * XWA_GOAL_CONDITION_TEXT_SLOTS +
											 amountTextVariant];
				break;
		}

		if (text != NULL) {
			result = goals_ExtraLineIfWouldWrap(text);
			FlightText_DrawString(text);
			return result;
		}

		return 0;
	}

	if (craftType >= OBJ_CommSat1 && craftType <= OBJ_NavBuoy2) {
		text = g_strGoalCondMasculine[(size_t)condition * XWA_GOAL_CONDITION_TEXT_SLOTS + amountTextVariant];
		if (text != NULL) {
			result = goals_ExtraLineIfWouldWrap(text);
			FlightText_DrawString(text);
			return result;
		}
	}

	return 0;
}

// FUNCTION: XWA 0x462BE0
void Hud_InitHUD(void) {
	int statusColumnWidth;
	int mfdGap;
	uint8_t goalsUnimportant;
	uint8_t missionType;
	unsigned int i;

	missionType = g_missionHeader.body.missionType;
	goalsUnimportant = g_missionHeader.body.goalsUnimportant;

	for (i = 0; i < XWA_PLAYER_COUNT; ++i) {
		g_players[i].hudEnabled = 1;
		g_players[i].savedHudEnabled = 1;
		g_players[i].mfd.enabled[1] = 1;
		g_players[i].mfd.enabled[2] = 1;
		g_players[i].mfd.savedSideEnabled[0] = 1;
		g_players[i].mfd.savedSideEnabled[1] = 1;
		g_players[i].mfd.activeIndex = 1;
		g_players[i].mfd.savedActiveIndex = 1;
		g_players[i].mfdCommandMenuItemCount[0] = 9;
		g_players[i].mfdCommandMenuItemCount[1] = 4;
		g_players[i].mfdCommandMenuItemCount[2] = 4;
		g_players[i].mfdCommandMenuItemCount[3] = 4;
		g_players[i].mfdCommandMenuItemCount[4] = 4;
		g_players[i].mfdCommandMenuItemCount[5] = 4;
		g_players[i].mfdCommandMenuItemCount[6] = 4;
		g_players[i].mfdCommandMenuItemCount[7] = 4;
		g_players[i].mfdCommandMenuItemCount[8] = 2;
		g_players[i].cockpitVisible = 1;

		if (missionType == XWA_MISSION_TYPE_SKIRMISH) {
			g_players[i].mfd.page[1] = 4;
			if (goalsUnimportant) {
				g_players[i].mfd.page[2] = 0;
				g_players[i].mfd.savedPage[1] = 4;
				g_players[i].mfd.savedPage[2] = 0;
			} else {
				g_players[i].mfd.page[2] = 1;
				g_players[i].mfd.savedPage[1] = 4;
				g_players[i].mfd.savedPage[2] = 1;
			}
		} else if (goalsUnimportant) {
			g_players[i].mfd.page[1] = 4;
			g_players[i].mfd.page[2] = 5;
			g_players[i].mfd.savedPage[1] = 4;
			g_players[i].mfd.savedPage[2] = 5;
		} else {
			g_players[i].mfd.page[1] = 2;
			g_players[i].mfd.page[2] = 1;
			g_players[i].mfd.savedPage[1] = 2;
			g_players[i].mfd.savedPage[2] = 1;
			g_players[i].savedHudEnabled = 1;
		}
	}
	g_hudCenterX = g_screenWidth >> 1;
	g_savedHudCmdPanelEnabled = 1;
	g_hudCenterY = g_screenHeight >> 1;

	{
		float scaled45;
		float centerXf;

		g_hudColors[0] = (uint32_t)FrontendColor_GetIndexed(g_gameConfig.hudColor[g_flightPlayerCount > 1]);
		g_hudColors[1] = g_hudColors[g_gameConfig.hudColor[g_flightPlayerCount > 1] + 2];

		g_radarEllipseClampRadius = (int)(g_flightHudScaleFactor * 42.0f);
		g_hudRadarCenterOffsetX = (int)(g_flightHudScaleFactor * 61.0f);
		scaled45 = g_flightHudScaleFactor * 45.0f;
		g_hudRadarCenterY = (int)scaled45;
		g_hudMfdPaneWidth = (uint16_t)(int)(g_flightHudScaleFactor * 177.0f);
		g_hudMfdPaneHeight = (uint16_t)(int)(g_flightHudScaleFactor * 120.0f);
		g_hudCmdPanelWidth = (int)(g_flightHudScaleFactor * 240.0f);
		g_hudCmdPanelHeight = (int)(g_flightHudScaleFactor * 125.0f);
		g_hudTargetInsetWidth = (int)(g_flightHudScaleFactor * 140.0f);
		g_hudTargetInsetHeight = (int)(g_flightHudScaleFactor * 114.0f);
		g_hudSystemMessagePaneY = (int16_t)(int)((double)g_screenHeight * 0.1333333333333333);
		g_hudSystemMessagePaneX =
			(int16_t)((g_screenWidth - (uint16_t)g_hudSystemMessagePaneSurfaceWidth) >> 1);
		g_hudFlightGroupMessagePaneY = (int16_t)(int)((double)g_screenHeight * 0.6666666666666666);
		g_hudFlightGroupMessagePaneX =
			(int16_t)((g_screenWidth - (uint16_t)g_hudFlightGroupMessagePaneSurfaceWidth) >> 1);
		g_hudReadyMessagePaneY = (int16_t)(int)((double)g_screenHeight * 0.07299270072992702);
		g_hudReadyMessagePaneX =
			(int16_t)((g_screenWidth - (uint16_t)g_hudReadyMessagePaneSurfaceWidth) >> 1);
		g_hudCmdPanelOriginX = (uint16_t)((g_screenWidth - g_hudCmdPanelWidth) >> 1);
		g_hudCmdPanelOriginY = (uint16_t)(g_screenHeight - g_hudCmdPanelHeight);
		g_hudSpeedTextY = (int)(g_flightHudScaleFactor + g_flightHudScaleFactor);
		centerXf = (float)g_hudCenterX;
		g_hudSpeedTextX = (int)(centerXf - g_flightHudScaleFactor * 160.0f);
		g_hudCraftNameTextY = g_hudSpeedTextY;
		g_hudCraftNameTextX = (int)(g_flightHudScaleFactor * 100.0f + centerXf);
		g_hudThrottleTextY = (int)(g_flightHudScaleFactor * 11.0f);
		g_hudThrottleTextX = g_hudSpeedTextX;
		g_hudMissionClockTextY = g_hudThrottleTextY;
		g_hudMissionClockTextX = g_hudCraftNameTextX;
		g_hudWarheadCountTextY = g_hudThrottleTextY;
		g_hudWarheadCountTextX = (int)(centerXf - g_flightHudScaleFactor * 25.0f);
		g_hudDualWarheadCountTextX = (int)(centerXf - g_flightHudScaleFactor * 35.0f);
		g_hudCountermeasureCountTextY = g_hudThrottleTextY;
		g_hudCountermeasureCountTextX = (int)(centerXf + scaled45);
		g_hudProvingGroundStatusTextX = g_hudDualWarheadCountTextX;
		g_hudProvingGroundStatusTextY = g_hudThrottleTextY;
		g_hudFilmRecTextX = (int)(centerXf - g_flightHudScaleFactor * 200.0f);
		g_hudFilmRecTextY = g_hudThrottleTextY;
		g_hudCmdTargetNameTextY = (int)((double)g_hudCmdPanelHeight * 0.115473441108545);
		g_hudCmdOrderLineY =
			(int)g_flightFontLineHeight + g_hudCmdTargetNameTextY - (int)(g_flightHudScaleFactor * -2.0f);
		g_hudCmdShieldLabelX = (int16_t)g_hudCmdPanelWidth / 20;
		g_hudCmdShieldLabelY = (int)((double)g_hudCmdPanelHeight * 0.4694835680751174);
		g_hudCmdShieldPercentX = (int16_t)g_hudCmdPanelWidth / 15;
		g_hudCmdShieldPercentY = (int)g_flightFontLineHeight + g_hudCmdShieldLabelY;
		g_hudCmdHullLabelX = g_hudCmdPanelWidth >> 4;
		g_hudCmdHullLabelY = (int)((double)g_hudCmdPanelHeight * 0.6944444444444444);
		g_hudCmdHullPercentX = (int)((double)g_hudCmdPanelWidth * 0.07501875468867217);
		g_hudCmdHullPercentY = (int)g_flightFontLineHeight + g_hudCmdHullLabelY;
		g_hudCmdSystemLabelX = g_hudCmdPanelWidth - (int)(g_flightHudScaleFactor * 36.0f);
		g_hudCmdSystemLabelY = g_hudCmdShieldLabelY;
		g_hudCmdSystemPercentX = g_hudCmdSystemLabelX + FlightText_MeasureStringWidth(" ");
		g_hudCmdSystemPercentY = (int)g_flightFontLineHeight + g_hudCmdSystemLabelY;
		g_hudCmdDistanceLabelX = g_hudCmdPanelWidth - (int)(g_flightHudScaleFactor * 10.0f) -
								 FlightText_MeasureStringWidth(g_strPanelStrings[PANEL_STRING_DIST]);
		g_hudCmdDistanceLabelY = (int)((double)g_hudCmdPanelHeight * 0.6944444444444444);
		g_hudCmdDistanceValueX = g_hudCmdPanelWidth - (int)(g_flightHudScaleFactor * 32.0f);
		g_hudCmdDistanceValueY = (int)g_flightFontLineHeight + g_hudCmdDistanceLabelY;
		g_hudCmdTargetStatusX = g_hudCmdPanelWidth >> 4;
		g_hudCmdTargetStatusY = g_hudCmdPanelHeight - (g_flightFontLineHeight >> 1) - g_flightFontLineHeight;
		g_hudCmdComponentLineY = g_hudCmdTargetStatusY;
		g_hudMfdSurfaceY = (uint16_t)(g_screenHeight - g_hudMfdPaneHeight - g_flightFontLineHeight -
									  (int)(g_flightHudScaleFactor * 5.0f));
		g_hudMfdTextInsetX = (int)(g_flightHudScaleFactor * 3.0f);
		g_hudFrontShieldPercentTextX = (int)(g_flightHudScaleFactor * 7.0f);
		g_hudFrontShieldPercentTextY = (int)(g_flightHudScaleFactor * 91.0f);
		g_hudRearShieldPercentTextX = g_hudFrontShieldPercentTextX;
		g_hudRearShieldPercentTextY = (int)(g_flightHudScaleFactor * 179.0f);
		g_hudSubsystemLabelLaserX = (int)(g_flightHudScaleFactor * 9.0f);
		g_hudSubsystemLabelLaserY = (int)(g_flightHudScaleFactor * 6.0f);
		g_hudSubsystemLabelShieldX = g_hudSubsystemLabelLaserX;
		g_hudSubsystemLabelShieldY = (int)(g_flightHudScaleFactor * 80.0f);
		g_hudSubsystemLabelEngineY = g_hudSubsystemLabelLaserY;
		g_hudSubsystemLabelEngineX = g_screenWidth - (int)(g_flightHudScaleFactor * 14.0f);
		g_hudSubsystemLabelBeamX = g_hudSubsystemLabelEngineX;
		g_hudSubsystemLabelBeamY = g_hudSubsystemLabelShieldY;
		g_hudWarheadCountLeftReticleOffsetX = (int)(g_flightHudScaleFactor * 20.0f);
		g_hudWarheadCountRightReticleOffsetX = (int)(g_flightHudScaleFactor * 15.0f);
		g_hudWarheadCountReticleOffsetY = (int)(g_flightHudScaleFactor * 30.0f);
		g_hudRadarScopeOffsetX = (int)(g_flightHudScaleFactor * 55.0f);
		g_hudRadarScopeOffsetY = (int)(g_flightHudScaleFactor * 47.0f);
		g_hudLaserThreatSlot0OffsetX = (int)(g_flightHudScaleFactor * 18.0f);
		g_hudLaserThreatSlot0OffsetY = (int)(g_flightHudScaleFactor * 28.0f);
		g_hudWarheadThreatSlot0OffsetX = (int)(g_flightHudScaleFactor * 19.0f);
		g_hudWarheadThreatSlot0OffsetY = (int)(g_flightHudScaleFactor * 34.0f);
		g_hudLaserThreatSlot1OffsetX = (int)(g_flightHudScaleFactor * 8.0f);
		g_hudLaserThreatSlot1OffsetY = (int)(g_flightHudScaleFactor * 33.0f);
		g_hudLaserThreatSlot2OffsetY = g_hudLaserThreatSlot1OffsetY;
		g_hudWarheadThreatSlot1OffsetX = g_hudSubsystemLabelLaserY;
		g_hudLaserThreatSlot3OffsetX = g_hudWarheadThreatSlot0OffsetX;
		g_hudWarheadThreatSlot3OffsetX = g_hudWarheadThreatSlot0OffsetX;
		g_hudWarheadThreatSlot1OffsetY = (int)(g_flightHudScaleFactor * 32.0f);
		g_hudLaserThreatSlot2OffsetX = g_hudSubsystemLabelLaserX;
		g_hudWarheadThreatSlot2OffsetX = g_hudFrontShieldPercentTextX;
		g_hudWarheadThreatSlot2OffsetY = g_hudWarheadThreatSlot1OffsetY;
		g_hudLaserThreatSlot3OffsetY = g_hudLaserThreatSlot0OffsetY;
		g_hudWarheadThreatSlot3OffsetY = g_hudWarheadThreatSlot0OffsetY;
		g_hudRadarFrameLeftOffsetX = (int)(g_flightHudScaleFactor * 114.0f);
		g_hudRadarFrameRightOffsetX = g_hudRadarFrameLeftOffsetX;
		if (g_flightHudScaleFactor > 1.0) {
			g_hudRadarFrameRightOffsetX = (int)(g_flightHudScaleFactor * 113.0f);
		}
		g_hudRadarFrameOffsetY = (int)(g_flightHudScaleFactor * 16.0f);
		g_hudPowerLaserPipX = (int)(0.5f - g_flightHudScaleFactor * -3.0f);
		g_hudPowerLaserPipTopY = (int)(0.5f - g_flightHudScaleFactor * -38.0f);
		g_hudPowerShieldPipX = g_hudPowerLaserPipX;
		g_hudPowerShieldPipTopY = (int)(0.5f - g_flightHudScaleFactor * -83.0f);
		g_hudPowerBeamPipRightOffsetX = g_hudPowerLaserPipX;
		g_hudPowerBeamPipTopY = g_hudPowerShieldPipTopY;
		g_hudPowerReservePipRightOffsetX = g_hudPowerLaserPipX;
		g_hudPowerBeamReserveTopY = (int)(0.5f - g_flightHudScaleFactor * -42.0f);
		g_hudPowerUnallocatedPipTopY = (int)(0.5f - g_flightHudScaleFactor * -41.0f);
		g_hudPowerPipSpacingY = (int)(0.5f - g_flightHudScaleFactor * -10.0f);
		g_hudPowerReservePipSpacingY = (int)(0.5f - g_flightHudScaleFactor * -5.0f);
		g_hudShieldGaugeSideOffsetX = (int)(g_flightHudScaleFactor * 38.0f);
		g_hudShieldGaugeBottomOffsetY = (int)(g_flightHudScaleFactor * 142.0f);
		g_hudShieldHullIconSideOffsetX = (int)(g_flightHudScaleFactor * 43.0f);
		g_hudShieldBarSideOffsetX = (int)(g_flightHudScaleFactor * 44.0f);
		g_hudShieldLayoutInitOnlyY = (int)(g_flightHudScaleFactor * 132.0f);
		g_hudShieldHullIconBottomOffsetY = (int)(g_flightHudScaleFactor * 140.0f);
		g_hudShieldFrontUpperBarY = (int)(g_flightHudScaleFactor * 125.0f);
		g_hudShieldFrontLowerBarY = (int)(g_flightHudScaleFactor * 127.0f);
		g_hudShieldRearUpperBarY = (int)(g_flightHudScaleFactor * 157.0f);
		g_hudShieldRearLowerBarY = (int)(g_flightHudScaleFactor * 155.0f);
		g_hudBeamGaugeRightOffsetX = g_hudShieldGaugeSideOffsetX;
		g_hudBeamGaugeBottomOffsetY = g_hudShieldGaugeBottomOffsetY;
		g_hudBeamChargeRightOffsetX = g_hudShieldHullIconSideOffsetX;
		g_hudBeamChargeBottomOffsetY = (int)(g_flightHudScaleFactor * 163.0f);
		g_hudBeamIconRightOffsetX = g_hudShieldHullIconSideOffsetX;
		g_hudBeamIconBottomOffsetY = (int)(g_flightHudScaleFactor * 141.0f);
		g_hudBeamChargeSegmentOffsetY0 = (int)(g_flightHudScaleFactor * 3.0f);
		g_hudBeamChargeSegmentOffsetY1 = (int)(g_flightHudScaleFactor * 4.0f);
		g_hudBeamChargeSegmentOffsetY2 = (int)(g_flightHudScaleFactor + g_flightHudScaleFactor);
		g_hudBeamChargeSegmentOffsetY3 = g_hudBeamChargeSegmentOffsetY0;
		g_hudBeamChargeSegmentOffsetY4 = (int)(g_flightHudScaleFactor * 5.0f);
		g_hudBeamChargeSegmentOffsetY5 = g_hudBeamChargeSegmentOffsetY4;
		g_hudBeamChargeSegmentOffsetY6 = (int)(g_flightHudScaleFactor * 6.0f);
		g_hudBeamChargeSegmentOffsetY7 = (int)(g_flightHudScaleFactor * 7.0f);
		g_hudMfdFrameSideOffsetX = (int)(g_flightHudScaleFactor * 100.0f);
		g_hudMfdFrameY = (int)(g_flightHudScaleFactor * 74.0f);
		g_hudCmdFrameY = (int)(g_flightHudScaleFactor * 62.0f);
		g_hudLaserChargeSingleY = (int)(g_flightHudScaleFactor * 126.0f);
		g_hudLaserChargePairLeftOffsetX = (int)(g_flightHudScaleFactor * 36.0f);
		g_hudLaserChargePairRightOffsetX = g_hudShieldGaugeSideOffsetX;
		g_hudLaserChargePairY = g_hudLaserChargeSingleY;
		g_hudLaserChargeTripleLeftOffsetX = (int)(g_flightHudScaleFactor * 49.0f);
		g_hudLaserChargeTripleRightOuterOffsetX = (int)(g_flightHudScaleFactor * 50.0f);
		g_hudLaserChargeTripleRightInnerOffsetX = (int)g_flightHudScaleFactor;
		g_hudLaserChargeTripleY = g_hudLaserChargeSingleY;
		g_hudLaserChargeQuadLeftOffsetX = g_hudLaserChargePairLeftOffsetX;
		g_hudLaserChargeQuadRightOffsetX = g_hudShieldGaugeSideOffsetX;
		g_hudIonChargeTripleLeftOffsetX = g_hudLaserChargeTripleLeftOffsetX;
		g_hudIonChargePairLeftOffsetX = g_hudLaserChargePairLeftOffsetX;
		g_hudIonChargeTripleRightInnerOffsetX = (int)g_flightHudScaleFactor;
		g_hudIonChargeQuadLeftOffsetX = g_hudLaserChargePairLeftOffsetX;
		g_hudLaserChargeQuadUpperY = (int)(g_flightHudScaleFactor * 133.0f);
		g_hudLaserChargeQuadLowerY = g_hudLaserChargeSingleY;
		g_hudIonChargeYOffsetFromLaser = g_hudBeamChargeSegmentOffsetY7;
		g_hudIonChargeSingleY = g_hudLaserChargeQuadUpperY;
		g_hudIonChargePairRightOffsetX = g_hudShieldGaugeSideOffsetX;
		g_hudIonChargePairY = g_hudLaserChargeQuadUpperY;
		g_hudIonChargeTripleRightOuterOffsetX = g_hudLaserChargeTripleRightOuterOffsetX;
		g_hudIonChargeTripleY = g_hudLaserChargeQuadUpperY;
		g_hudIonChargeQuadRightOffsetX = g_hudShieldGaugeSideOffsetX;
		g_hudIonChargeQuadUpperY = g_hudShieldHullIconBottomOffsetY;
		g_hudIonChargeQuadLowerY = g_hudLaserChargeQuadUpperY;
		g_hudEnergyChargeTripleSegmentStepX = g_hudBeamChargeSegmentOffsetY7;
		g_hudEnergyChargeTripleInitialBackstepX = (int)(g_flightHudScaleFactor * 17.0f);
		g_hudEnergyChargeNonTripleSegmentStepX = (int)(g_flightHudScaleFactor * 10.0f);
		g_hudEnergyChargeNonTripleInitialBackstepX = (int)(g_flightHudScaleFactor * 24.0f);
		g_mfdCommandMenuNumberX = (int)(g_flightHudScaleFactor * 30.0f);
		g_mfdCommandMenuTextX = (int)(g_flightHudScaleFactor * 60.0f);
		g_mfdCommandMenuLineExtraSpacingY = g_hudBeamChargeSegmentOffsetY2;
	}

	if (g_useHardware3D) {
		g_hudUseAlphaSpriteAtlas10100 = 0;
	} else {
		if (g_hudUseAlphaSpriteAtlas10100) {
			SpriteResource_LoadGroup(10100);
		} else {
			SpriteResource_LoadGroup(10000);
		}

		g_flightLockBackBufferForHudDraw = 1;
		FlightSurface_Lock();
		FlightText_SetClipRect(0, 0, (uint16_t)g_screenWidth, (uint16_t)g_screenHeight);
		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		g_flightFillClipRectFn();
		if (g_hudUseAlphaSpriteAtlas10100) {
			g_curImageBlendLut = (uint16_t*)Memory_CallocTagged("HUDOPTABLE", 1u, 0x100000u);
			if (g_curImageBlendLut != NULL) {
				uint16_t* blendLut;
				int color;
				int alpha;

				if (Display_IsPixelFormat555()) {
					blendLut = g_curImageBlendLut;
					for (color = 0; color < 0x10000; ++color) {
						for (alpha = 0; alpha <= 224; alpha += 32) {
							*blendLut++ = (uint16_t)((((alpha * (color & 0x001f)) & 0x001f00) |
													  ((alpha * (color & 0x03e0)) & 0x03e000) |
													  ((alpha * (color & 0x7c00)) & 0x7c0000)) >>
													 8);
						}
					}
				} else {
					blendLut = g_curImageBlendLut;
					for (color = 0; color < 0x10000; ++color) {
						for (alpha = 0; alpha <= 224; alpha += 32) {
							*blendLut++ = (uint16_t)((((alpha * (color & 0x001f)) & 0x001f00) |
													  ((alpha * (color & 0x07e0)) & 0x07e000) |
													  ((alpha * (color & 0xf800)) & 0xf80000)) >>
													 8);
						}
					}
				}
			}
		}
		g_drawTarget->flags = 0;
		g_drawTarget->pixels = g_surfacePixels;
		g_drawTarget->width = g_screenWidth;
		g_drawTarget->width2 = g_screenWidth;
		g_drawTarget->maxX = g_screenWidth - 1;
		g_drawTarget->height = g_screenHeight;
		g_drawTarget->height2 = g_screenHeight;
		g_drawTarget->maxY = g_screenHeight - 1;
		g_drawTarget->bpp = 16;
		g_drawTarget->bytesPerPixel = 2;
		g_drawTarget->pitch = g_surfacePitch;
		g_drawTarget->flipY = 1;
		g_drawTarget->field78 = 0;
		g_drawTarget->field82 = 1;
		g_drawTarget->clipY0 = 0;
		g_drawTarget->clipX0 = 0;
		g_drawTarget->clipY1 = g_screenHeight;
		g_drawTarget->clipX1 = g_screenWidth;
		g_drawTarget->viewY0 = 0;
		g_drawTarget->viewX0 = 0;
		g_drawTarget->viewY1 = g_screenHeight - 1;
		g_drawTarget->viewX1 = g_screenWidth - 1;
		FlightSurface_Unlock();
		g_flightLockBackBufferForHudDraw = 0;

		if (!g_useHardware3D) {
			const CraftData* craft;

			craft = Hud_GetCraftPointer();
			if (craft == NULL) {
				OutputDebugStringA("NULL craft pointer in InitHUDMask()\n");
			} else {
				g_cockpitMaskBitmap =
					(uint8_t*)Memory_CallocTagged("HUDPMASKBUF", 1u, g_screenHeight * g_screenWidth);
				g_cockpitMaskRle =
					(uint8_t*)Memory_CallocTagged("HUDPMASKDATA", 1u, g_cockpitMaskRleBufferSize);
				g_hudCockpitMaskSprites[0].spriteId = 20200;
				g_hudCockpitMaskSprites[0].x = 0;
				g_hudCockpitMaskSprites[0].y = 0;
				g_hudCockpitMaskSprites[1].spriteId = (craft->systemFlags & 0x100u) != 0 ? 20300 : 20100;
				g_hudCockpitMaskSprites[1].x = 531;
				g_hudCockpitMaskSprites[1].y = 0;
				g_hudCockpitMaskSprites[2].spriteId = 20400;
				g_hudCockpitMaskSprites[2].x = 94;
				g_hudCockpitMaskSprites[2].y = 0;
				g_hudCockpitMaskSprites[3].spriteId = 20700;
				g_hudCockpitMaskSprites[3].x = 194;
				g_hudCockpitMaskSprites[3].y = 359;
				g_hudCockpitMaskSprites[4].spriteId = 20500;
				g_hudCockpitMaskSprites[4].x = 0;
				g_hudCockpitMaskSprites[4].y = 335;
				g_hudCockpitMaskSprites[5].spriteId = 20600;
				g_hudCockpitMaskSprites[5].x = 441;
				g_hudCockpitMaskSprites[5].y = 335;

				for (i = 0; i < 6; ++i) {
					uint8_t* maskCursor;
					uint8_t* rowData;
					unsigned int row;

					maskCursor = g_cockpitMaskBitmap;
					Hud_SetupResourceData(10000, g_hudCockpitMaskSprites[i].spriteId);
					rowData = SpriteResource_GetRowData(g_curImage);
					maskCursor += g_hudCockpitMaskSprites[i].y * (int)g_screenWidth;

					for (row = 0; row < g_curImage->height; ++row) {
						unsigned int x;
						uint8_t runCount;

						x = g_hudCockpitMaskSprites[i].x;
						runCount = *rowData++;
						maskCursor += x;
						while (runCount-- != 0) {
							uint8_t control;
							uint16_t runLength;

							control = *rowData;
							runLength = (uint16_t)(control & 0x7fu);
							++rowData;
							if ((control & 0x80u) != 0) {
								if (runLength + x > g_screenWidth) {
									runLength = (uint8_t)(g_screenWidth - x);
								}
								maskCursor += (uint8_t)runLength;
								x += runLength;
							} else {
								if (runLength + x > g_screenWidth) {
									runLength = (uint8_t)(g_screenWidth - x);
								}
								memset(maskCursor, 1, runLength);
								maskCursor += (uint8_t)runLength;
								x += runLength;
								rowData += (uint8_t)runLength;
							}
						}

						if (x < g_screenWidth) {
							maskCursor += g_screenWidth - x;
							x += g_screenWidth - x;
						}
						maskCursor += g_screenWidth - x;
					}
				}
				Hud_CompressMask();
			}
		}

		g_hudSystemMessagePaneSurface = Memory_AllocTagged(
			"HUDTEX1", (uint16_t)g_hudSystemMessagePaneSurfaceWidth *
						   (uint16_t)g_hudSystemMessagePaneSurfaceHeight * g_flight16bppBytesPerPixel);
		g_hudFlightGroupMessagePaneSurface = Memory_AllocTagged(
			"HUDTEX2", (uint16_t)g_hudFlightGroupMessagePaneSurfaceWidth *
						   (uint16_t)g_hudFlightGroupMessagePaneSurfaceHeight * g_flight16bppBytesPerPixel);
		g_hudReadyMessagePaneSurface = Memory_AllocTagged(
			"HUDTEX3", (uint16_t)g_hudReadyMessagePaneSurfaceWidth *
						   (uint16_t)g_hudReadyMessagePaneSurfaceHeight * g_flight16bppBytesPerPixel);
		hudTex4 = Memory_AllocTagged("HUDTEX4", (uint16_t)g_hudReticleWarheadCountSurfaceWidth *
													(uint16_t)g_hudReticleWarheadCountSurfaceHeight *
													g_flight16bppBytesPerPixel);
		hudTex5 = Memory_AllocTagged("HUDTEX5", (uint16_t)g_hudReticleWarheadCountSurfaceWidth *
													(uint16_t)g_hudReticleWarheadCountSurfaceHeight *
													g_flight16bppBytesPerPixel);
		hudTex6 = Memory_AllocTagged("HUDTEX6", (uint16_t)g_hudWarheadCountTextSurfaceWidth *
													(uint16_t)g_hudWarheadCountTextSurfaceHeight *
													g_flight16bppBytesPerPixel);
		hudTex7 = Memory_AllocTagged("HUDTEX7", (uint16_t)g_hudShieldPercentTextSurfaceWidth *
													(uint16_t)g_hudShieldPercentTextSurfaceHeight *
													g_flight16bppBytesPerPixel);
		hudTex8 = Memory_AllocTagged("HUDTEX8", (uint16_t)g_hudShieldPercentTextSurfaceWidth *
													(uint16_t)g_hudShieldPercentTextSurfaceHeight *
													g_flight16bppBytesPerPixel);
		hudTex9 = Memory_AllocTagged("HUDTEX9", (uint16_t)g_hudSpeedTextSurfaceWidth *
													(uint16_t)g_hudSpeedTextSurfaceHeight *
													g_flight16bppBytesPerPixel);
		hudTex10 = Memory_AllocTagged("HUDTEX10", (uint16_t)g_hudThrottleTextSurfaceWidth *
													  (uint16_t)g_hudThrottleTextSurfaceHeight *
													  g_flight16bppBytesPerPixel);
		hudTex11 = Memory_AllocTagged("HUDTEX11", (uint16_t)g_hudCraftNameTextSurfaceWidth *
													  (uint16_t)g_hudCraftNameTextSurfaceHeight *
													  g_flight16bppBytesPerPixel);
		hudTex12 = Memory_AllocTagged("HUDTEX12", (uint16_t)g_hudMissionClockTextSurfaceWidth *
													  (uint16_t)g_hudMissionClockTextSurfaceHeight *
													  g_flight16bppBytesPerPixel);
		hudTex13 = Memory_AllocTagged("HUDTEX13", (uint16_t)g_hudCountermeasureCountTextSurfaceWidth *
													  (uint16_t)g_hudCountermeasureCountTextSurfaceHeight *
													  g_flight16bppBytesPerPixel);
		g_hudMfdTitleTexPixels =
			Memory_AllocTagged("HUDTEX14", (uint16_t)g_hudMfdSurfaceWidth * (uint16_t)g_hudMfdSurfaceHeight *
											   g_flight16bppBytesPerPixel);
		hudTex15 = Memory_AllocTagged("HUDTEX15", (uint16_t)g_hudProvingGroundStatusTextSurfaceWidth *
													  (uint16_t)g_hudProvingGroundStatusTextSurfaceHeight *
													  g_flight16bppBytesPerPixel);
		hudTex16 = Memory_AllocTagged("HUDTEX16", (uint16_t)g_hudSubsystemLaserLabelSurfaceWidth *
													  (uint16_t)g_hudSubsystemLaserLabelSurfaceHeight *
													  g_flight16bppBytesPerPixel);
		hudTex17 = Memory_AllocTagged("HUDTEX17", (uint16_t)g_hudSubsystemShieldLabelSurfaceWidth *
													  (uint16_t)g_hudSubsystemShieldLabelSurfaceHeight *
													  g_flight16bppBytesPerPixel);
		hudTex18 = Memory_AllocTagged("HUDTEX18", (uint16_t)g_hudSubsystemEngineLabelSurfaceWidth *
													  (uint16_t)g_hudSubsystemEngineLabelSurfaceHeight *
													  g_flight16bppBytesPerPixel);
		hudTex19 = Memory_AllocTagged("HUDTEX19", (uint16_t)g_hudSubsystemBeamLabelSurfaceWidth *
													  (uint16_t)g_hudSubsystemBeamLabelSurfaceHeight *
													  g_flight16bppBytesPerPixel);
		g_hudFilmRecordingIndicatorSurface =
			Memory_AllocTagged("HUDTEXFILM", (uint16_t)g_hudFilmRecordingIndicatorSurfaceWidth *
												 (uint16_t)g_hudFilmRecordingIndicatorSurfaceHeight *
												 g_flight16bppBytesPerPixel);

		Hud_ClearTextBox(g_hudMfdTitleTexPixels, g_hudMfdSurfaceWidth, g_hudMfdSurfaceHeight);
		Hud_ClearTextBox(g_hudSystemMessagePaneSurface, g_hudSystemMessagePaneSurfaceWidth,
						 g_hudSystemMessagePaneSurfaceHeight);
		Hud_ClearTextBox(g_hudFlightGroupMessagePaneSurface, g_hudFlightGroupMessagePaneSurfaceWidth,
						 g_hudFlightGroupMessagePaneSurfaceHeight);
		Hud_ClearTextBox(g_hudReadyMessagePaneSurface, g_hudReadyMessagePaneSurfaceWidth,
						 g_hudReadyMessagePaneSurfaceHeight);

		g_hudCmdTexPixels = Memory_AllocTagged("HUDCMDTEX", g_hudCmdPanelWidth * g_hudCmdPanelHeight *
																g_flight16bppBytesPerPixel);
		Hud_ClearTextBox(g_hudCmdTexPixels, g_hudCmdPanelWidth, g_hudCmdPanelHeight);
		g_hudMfdLeftTexPixels = Memory_AllocTagged("HUDMFDTEX1", g_hudMfdPaneWidth * g_hudMfdPaneHeight *
																	 g_flight16bppBytesPerPixel);
		g_hudMfdRightTexPixels = Memory_AllocTagged("HUDMFDTEX2", g_hudMfdPaneWidth * g_hudMfdPaneHeight *
																	  g_flight16bppBytesPerPixel);
		Hud_ClearTextBox(g_hudMfdLeftTexPixels, g_hudMfdPaneWidth, g_hudMfdPaneHeight);
		Hud_ClearTextBox(g_hudMfdRightTexPixels, g_hudMfdPaneWidth, g_hudMfdPaneHeight);

		Hud_UpdateHUDMask(4, 1);
		Hud_UpdateHUDMask(5, 1);
		g_hudElementEnabled[4].enabled = 1;
		g_hudElementEnabled[5].enabled = 1;
		g_hudElementEnabled[6].enabled = 1;
		g_hudElementEnabled[7].enabled = 1;
		g_hudElementEnabled[8].enabled = 1;
		g_hudElementEnabled[9].enabled = 1;
		if (g_filmPlaybackMode && !g_useHardware3D) {
			g_hudElementEnabled[10].enabled = 1;
			g_hudElementEnabled[11].enabled = 1;
		}
		{
			int fpsCountBytes;

			fpsCountBytes = g_flight16bppBytesPerPixel * 5;
			fpsCountBytes *= 9;
			fpsCountBytes *= 5;
			fpsCountBytes *= 5;
			g_hudFpsCountPixels = Memory_AllocTagged("HUDFPSCOUNT", (size_t)(fpsCountBytes * 2));
		}
	}

	FlightText_SetFontTier(0);

	g_mfdFriendlyCraftShieldHullHeaderX = (uint16_t)g_hudMfdPaneWidth >> 1;
	g_mfdFriendlyCraftShieldHullHeaderX -=
		FlightText_MeasureStringWidth(g_strPanelStrings[PANEL_STRING_HUD_S]) >> 1;
	g_mfdFriendlyCraftShieldHullHeaderX -= FlightText_MeasureStringWidth("/") >> 1;
	g_mfdFriendlyCraftShieldHullHeaderX -=
		FlightText_MeasureStringWidth(g_strPanelStrings[PANEL_STRING_HUD_H]) >> 1;
	g_mfdFriendlyCraftShieldHullHeaderX += (int)(g_flightHudScaleFactor * -8.0f);

	g_mfdFriendlyCraftNameColumnWidth = (uint16_t)g_hudMfdPaneWidth >> 1;
	g_mfdFriendlyCraftNameColumnWidth -= FlightText_MeasureStringWidth("200/100") >> 1;
	g_mfdFriendlyCraftNameColumnWidth += (int)(g_flightHudScaleFactor * -8.0f);
	g_mfdFriendlyCraftLayoutInitOnlyX =
		g_mfdFriendlyCraftNameColumnWidth - (int)(g_flightHudScaleFactor + g_flightHudScaleFactor);
	g_mfdFriendlyCraftTargetColumnWidth =
		g_hudMfdPaneWidth - g_mfdFriendlyCraftNameColumnWidth - FlightText_MeasureStringWidth("200/100");
	g_mfdFriendlyCraftTargetColumnWidth += (int)(g_flightHudScaleFactor * -2.0f);

	g_mfdFlightGroupsNameColumnWidth = (int)(g_flightHudScaleFactor * 46.0f);
	g_mfdFlightGroupsShieldHullHeaderX = (int)(g_flightHudScaleFactor * 65.0f);
	g_mfdFlightGroupsShieldHullHeaderX -=
		FlightText_MeasureStringWidth(g_strPanelStrings[PANEL_STRING_HUD_S]) >> 1;
	g_mfdFlightGroupsShieldHullHeaderX -= FlightText_MeasureStringWidth("/") >> 1;
	g_mfdFlightGroupsShieldHullHeaderX -=
		FlightText_MeasureStringWidth(g_strPanelStrings[PANEL_STRING_HUD_H]) >> 1;
	g_mfdFlightGroupsShieldHullValueX = -(FlightText_MeasureStringWidth("200/100") >> 1);
	g_mfdFlightGroupsShieldHullValueX -= (int)(g_flightHudScaleFactor * -65.0f);
	mfdGap = (int)(g_flightHudScaleFactor * -2.0f);
	g_mfdFlightGroupsTargetColumnX =
		g_mfdFlightGroupsShieldHullValueX - mfdGap + FlightText_MeasureStringWidth("200/100");
	g_mfdFlightGroupsTargetColumnWidth = (int)(g_flightHudScaleFactor * 51.0f);
	g_mfdFlightGroupsStatusColumnX =
		g_mfdFlightGroupsTargetColumnX + g_mfdFlightGroupsTargetColumnWidth - mfdGap;
	statusColumnWidth = (int)(g_flightHudScaleFactor * 39.0f);
	g_mfdMessageLogLeftScrollOffset = 0;
	g_mfdMessageLogRightScrollOffset = 0;
	g_mfdFlightGroupsStatusColumnWidth = statusColumnWidth;
}

// FUNCTION: XWA 0x464A20
void Hud_FreeHUDResources(void) {
	if (g_curImageBlendLut != NULL) {
		Memory_FreeTagged("HUDOPTABLE", g_curImageBlendLut);
		g_curImageBlendLut = NULL;
	}
	if (g_hudSystemMessagePaneSurface != NULL) {
		Memory_FreeTagged("HUDTEX1", g_hudSystemMessagePaneSurface);
		g_hudSystemMessagePaneSurface = NULL;
	}
	if (g_hudFlightGroupMessagePaneSurface != NULL) {
		Memory_FreeTagged("HUDTEX2", g_hudFlightGroupMessagePaneSurface);
		g_hudFlightGroupMessagePaneSurface = NULL;
	}
	if (g_hudReadyMessagePaneSurface != NULL) {
		Memory_FreeTagged("HUDTEX3", g_hudReadyMessagePaneSurface);
		g_hudReadyMessagePaneSurface = NULL;
	}
	if (hudTex4 != NULL) {
		Memory_FreeTagged("HUDTEX4", hudTex4);
		hudTex4 = NULL;
	}
	if (hudTex5 != NULL) {
		Memory_FreeTagged("HUDTEX5", hudTex5);
		hudTex5 = NULL;
	}
	if (hudTex6 != NULL) {
		Memory_FreeTagged("HUDTEX6", hudTex6);
		hudTex6 = NULL;
	}
	if (hudTex7 != NULL) {
		Memory_FreeTagged("HUDTEX7", hudTex7);
		hudTex7 = NULL;
	}
	if (hudTex8 != NULL) {
		Memory_FreeTagged("HUDTEX8", hudTex8);
		hudTex8 = NULL;
	}
	if (hudTex9 != NULL) {
		Memory_FreeTagged("HUDTEX9", hudTex9);
		hudTex9 = NULL;
	}
	if (hudTex10 != NULL) {
		Memory_FreeTagged("HUDTEX10", hudTex10);
		hudTex10 = NULL;
	}
	if (hudTex11 != NULL) {
		Memory_FreeTagged("HUDTEX11", hudTex11);
		hudTex11 = NULL;
	}
	if (hudTex12 != NULL) {
		Memory_FreeTagged("HUDTEX12", hudTex12);
		hudTex12 = NULL;
	}
	if (hudTex13 != NULL) {
		Memory_FreeTagged("HUDTEX13", hudTex13);
		hudTex13 = NULL;
	}
	if (g_hudMfdTitleTexPixels != NULL) {
		Memory_FreeTagged("HUDTEX14", g_hudMfdTitleTexPixels);
		g_hudMfdTitleTexPixels = NULL;
	}
	if (hudTex15 != NULL) {
		Memory_FreeTagged("HUDTEX15", hudTex15);
		hudTex15 = NULL;
	}
	if (hudTex16 != NULL) {
		Memory_FreeTagged("HUDTEX16", hudTex16);
		hudTex16 = NULL;
	}
	if (hudTex17 != NULL) {
		Memory_FreeTagged("HUDTEX17", hudTex17);
		hudTex17 = NULL;
	}
	if (hudTex18 != NULL) {
		Memory_FreeTagged("HUDTEX18", hudTex18);
		hudTex18 = NULL;
	}
	if (hudTex19 != NULL) {
		Memory_FreeTagged("HUDTEX19", hudTex19);
		hudTex19 = NULL;
	}
	if (g_hudFilmRecordingIndicatorSurface != NULL) {
		Memory_FreeTagged("HUDTEXFILM", g_hudFilmRecordingIndicatorSurface);
		g_hudFilmRecordingIndicatorSurface = NULL;
	}
	if (g_hudCmdTexPixels != NULL) {
		Memory_FreeTagged("HUDCMDTEX", g_hudCmdTexPixels);
		g_hudCmdTexPixels = NULL;
	}
	if (g_hudMfdLeftTexPixels != NULL) {
		Memory_FreeTagged("HUDMFDTEX1", g_hudMfdLeftTexPixels);
		g_hudMfdLeftTexPixels = NULL;
	}
	if (g_hudMfdRightTexPixels != NULL) {
		Memory_FreeTagged("HUDMFDTEX2", g_hudMfdRightTexPixels);
		g_hudMfdRightTexPixels = NULL;
	}
	if (g_hudFpsCountPixels != NULL) {
		Memory_FreeTagged("HUDFPSCOUNT", g_hudFpsCountPixels);
		g_hudFpsCountPixels = NULL;
	}
	if (g_cockpitMaskBitmap != NULL) {
		Memory_FreeTagged("HUDPMASKBUF", g_cockpitMaskBitmap);
		g_cockpitMaskBitmap = NULL;
	}
	if (g_cockpitMaskRle != NULL) {
		Memory_FreeTagged("HUDPMASKDATA", g_cockpitMaskRle);
		g_cockpitMaskRle = NULL;
	}
}

// FUNCTION: XWA 0x464D40
void Hud_SetDrawTargetSurface(void) {
	g_drawTarget->pixels = g_surfacePixels;
	g_drawTarget->pitch = g_surfacePitch;
}

// FUNCTION: XWA 0x464D60
void Hud_ClearFlightSurface(void) {
	uint8_t savedLockBackBufferForHudDraw;

	savedLockBackBufferForHudDraw = (uint8_t)g_flightLockBackBufferForHudDraw;
	g_flightLockBackBufferForHudDraw = 1;
	FlightSurface_Lock();
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetClipRect(0, 0, (uint16_t)g_screenWidth, (uint16_t)g_screenHeight);
	g_flightFillClipRectFn();
	FlightSurface_Unlock();
	g_flightLockBackBufferForHudDraw = savedLockBackBufferForHudDraw;
}

// FUNCTION: XWA 0x464DC0
void Hud_UpdateHUDMask(int hudMaskIndex, int enabled) {
	uint8_t* maskCursor;
	uint8_t* rowData;
	uint16_t spriteId;
	unsigned int row;

	maskCursor = g_cockpitMaskBitmap;
	if (!g_useHardware3D) {
		if (maskCursor == NULL) {
			OutputDebugStringA("Null pMaskBuffer in UpdateHUDMask()!\n");
			return;
		}

		spriteId = g_hudCockpitMaskSprites[hudMaskIndex].spriteId;
		if (g_hudUseAlphaSpriteAtlas10100) {
			g_curImage = SpriteResource_ResolveSprite(10000 + g_hudAlphaSpriteGroupOffset, spriteId);
		} else {
			g_curImage = SpriteResource_ResolveSprite(10000, spriteId);
		}

		if (g_curImage == NULL) {
			OutputDebugStringA("Null pointer to image in SetupResourceData()\n");
		} else {
			uint8_t* payload;

			g_curImageWidth = g_curImage->width;
			g_curImageHeight = g_curImage->height;
			g_curImageRLE = SpriteResource_GetRowData(g_curImage);
			payload = g_curImage->pixels;
			g_curImagePalette = (uint16_t*)payload;
			g_curImagePalette = (uint16_t*)(payload + ((SpritePayload*)payload)->palette16Offset);
		}

		if (g_curImage != NULL) {
			rowData = SpriteResource_GetRowData(g_curImage);
			{
				int screenWidth;
				int rowOffset;

				screenWidth = (int)g_screenWidth;
				rowOffset = g_hudCockpitMaskSprites[hudMaskIndex].y;
				rowOffset *= screenWidth;
				maskCursor += rowOffset;
			}

			for (row = 0; row < g_curImage->height; ++row) {
				int x;
				uint8_t runCount;

				x = g_hudCockpitMaskSprites[hudMaskIndex].x;
				runCount = *rowData++;
				maskCursor += x;
				while (runCount-- != 0) {
					uint8_t control;
					uint16_t runLength;

					control = *rowData;
					runLength = (uint16_t)(control & 0x7fu);
					++rowData;
					if ((control & 0x80u) != 0) {
						if ((unsigned int)((int)runLength + x) > g_screenWidth) {
							runLength = (uint8_t)(g_screenWidth - x);
						}
						maskCursor += (uint8_t)runLength;
						x += runLength;
					} else {
						if ((unsigned int)((int)runLength + x) > g_screenWidth) {
							runLength = (uint8_t)(g_screenWidth - x);
						}
						if (enabled) {
							memset(maskCursor, 1, runLength);
						} else {
							memset(maskCursor, 0, runLength);
						}
						maskCursor += (uint8_t)runLength;
						x += runLength;
						rowData += (uint8_t)runLength;
					}
				}

				if ((unsigned int)x < g_screenWidth) {
					maskCursor += g_screenWidth - x;
				}
			}

			Hud_CompressMask();
		}
	}
}

// FUNCTION: XWA 0x464FF0
void Hud_CompressMask(void) {
	uint8_t* src;
	uint8_t* dst;
	int compressedSize;
	unsigned int width;
	unsigned int x;
	unsigned int y;
	uint8_t value;
	uint8_t runCount;
	uint8_t len;

	src = g_cockpitMaskBitmap;
	dst = g_cockpitMaskRle;
	compressedSize = 0;
	runCount = 0;

	if (g_useHardware3D) {
		return;
	}

	if (src == NULL) {
		OutputDebugStringA("NULL pMask in CompressMask()!\n");
		return;
	}
	if (dst == NULL) {
		OutputDebugStringA("NULL pMaskData in CompressMask()!\n");
		return;
	}

#ifdef XWA_MODERN
	memset(dst, 0, sizeof(uint32_t));
#else
	*(uint32_t*)dst = 0;
#endif

	y = 0;
	if ((unsigned int)g_screenHeight > 0u) {
		do {
			width = (unsigned int)g_screenWidth;
			x = 0;
			if (width > 0u) {
				do {
					len = 0;
					if (*src == 0) {
						while (*src == 0) {
							if (x >= width) {
								break;
							}
							if ((int)len + 1 > 255) {
								break;
							}
							++len;
							++src;
							++x;
						}
					} else {
						if (*src == 1) {
							while (*src == 1) {
								if (x >= width) {
									break;
								}
								if ((int)len + 1 > 255) {
									break;
								}
								++len;
								++src;
								++x;
							}
						}
					}
					++runCount;
				} while (x < width);
			}

			*dst++ = runCount;
			++compressedSize;

			width = (unsigned int)g_screenWidth;
			src = &g_cockpitMaskBitmap[width * y];
			for (x = 0; x < (unsigned int)g_screenWidth; ++x) {
				if (runCount != 0) {
					while (runCount != 0) {
						if (x >= (unsigned int)g_screenWidth) {
							break;
						}

						len = 0;
						if (*src == 0) {
							value = 0;
							while (*src == 0) {
								if (x >= (unsigned int)g_screenWidth) {
									break;
								}
								if ((int)len + 1 > 255) {
									break;
								}
								++len;
								++src;
								++x;
							}
						} else {
							value = 1;
							if (*src == 1) {
								while (*src == 1) {
									if (x >= (unsigned int)g_screenWidth) {
										break;
									}
									if ((int)len + 1 > 255) {
										break;
									}
									++len;
									++src;
									++x;
								}
							}
						}

						*dst++ = value;
						compressedSize += 2;
						*dst++ = len;
						--runCount;
					}
				}

				*dst++ = 0xff;
				++compressedSize;
			}
			++y;
		} while (y < (unsigned int)g_screenHeight);
	}
	(void)compressedSize;
}

// FUNCTION: XWA 0x4651F0
void Hud_RedrawSoftwareHudFrame(void) {
	uint8_t savedLockBackBufferForHudDraw;

	if (g_useHardware3D) {
		return;
	}

	savedLockBackBufferForHudDraw = (uint8_t)g_flightLockBackBufferForHudDraw;
	g_flightLockBackBufferForHudDraw = 1;
	FlightSurface_Lock();
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetClipRect(0, 0, (uint16_t)g_screenWidth, (uint16_t)g_screenHeight);
	g_flightFillClipRectFn();
	FlightSurface_Unlock();
	g_flightLockBackBufferForHudDraw = savedLockBackBufferForHudDraw;

	if (g_players[g_localPlayer].hudEnabled || g_filmPlaybackMode) {
		RenderScene_Initialize(1);
		g_hudElementEnabled[4].enabled = 1;
		g_hudElementEnabled[5].enabled = 1;
		g_hudElementEnabled[6].enabled = 1;
		g_hudElementEnabled[7].enabled = 1;
		g_hudElementEnabled[8].enabled = 1;
		g_hudElementEnabled[9].enabled = 1;
		if (g_filmPlaybackMode && !g_useHardware3D) {
			g_hudElementEnabled[10].enabled = 1;
			g_hudElementEnabled[11].enabled = 1;
		}
		Hud_RenderHud();
		FlightDisplay_BlitRenderSurface();
	} else {
		g_sceneBypassCockpitMask = 1;
		RenderScene_Initialize(1);
		g_sceneBypassCockpitMask = 0;
		FlightDisplay_BlitRenderSurface();
	}
}

// FUNCTION: XWA 0x4652F0
void Hud_SetupReticle(void) {
	CraftData* craft;
	int hardpointSlot;
	int reticleSlot;
	int projOffsetY;

	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in SetupReticle()!\n");
		return;
	}

	projOffsetY = g_projOffsetY;

	memset(g_reticleLaserAimPoints, 0, sizeof(g_reticleLaserAimPoints));
	memset(g_reticleLaserHardpointIndices, 0xff, sizeof(g_reticleLaserHardpointIndices));
	g_hudLaserChargeDisplayDrawn = 0;
	memset(g_reticleWarheadHardpointIndices, 0xff, sizeof(g_reticleWarheadHardpointIndices));

	{
		int laserCount;

		laserCount = 0;
		g_reticleCenterX = g_flightVpCenterX;
		g_reticleCenterY = g_flightVpCenterY + projOffsetY;
		g_reticleLaserHardpointCount = 0;
		g_reticleWarheadHardpointCount = 0;

		if (craft->laserSlotCount > 0) {
			int* laserIndexOut;
			int* warheadIndexOut;
			const uint8_t* weaponTypePtr;

			laserIndexOut = g_reticleLaserHardpointIndices;
			warheadIndexOut = g_reticleWarheadHardpointIndices;
			weaponTypePtr = &craft->warheadData[0].weaponType;
			hardpointSlot = 0;
			do {
				uint8_t weaponType;

				weaponType = *weaponTypePtr;
				if (weaponType == 1 || weaponType == 2) {
					++laserCount;
					*laserIndexOut = hardpointSlot;
					g_reticleLaserHardpointCount = laserCount;
					++laserIndexOut;
				} else if (weaponType == 4) {
					*warheadIndexOut = hardpointSlot;
					++g_reticleWarheadHardpointCount;
					++warheadIndexOut;
				}
				++hardpointSlot;
				weaponTypePtr += sizeof(WarheadInventoryEntry);
			} while (hardpointSlot < craft->laserSlotCount);
		}

		for (reticleSlot = 0; reticleSlot < laserCount; ++reticleSlot) {
			int worldZ;
			int screenX;
			int screenY;
			int centerX;
			int centerY;

			if (g_reticleLaserHardpointIndices[reticleSlot] == -1) {
				continue;
			}

			pai_RotateLocalVectorToWorldScratch(
				&g_objectTable[g_players[g_localPlayer].objectIndex],
				g_modelDefs[craft->modelDefIndex].weaponHardpoints[reticleSlot].x,
				g_modelDefs[craft->modelDefIndex].weaponHardpoints[reticleSlot].z,
				-g_modelDefs[craft->modelDefIndex].weaponHardpoints[reticleSlot].y);

			g_camRelWorldX = g_objectTable[g_players[g_localPlayer].objectIndex].world_x + g_rotatedX;
			g_camRelWorldY = g_objectTable[g_players[g_localPlayer].objectIndex].world_y + g_rotatedY;
			worldZ = g_objectTable[g_players[g_localPlayer].objectIndex].world_z + g_rotatedZ;

			g_camRelWorldX -= g_players[g_localPlayer].viewState.savedTargetX;
			g_camRelWorldY -= g_players[g_localPlayer].viewState.savedTargetY;
			g_camRelWorldZ = worldZ - g_players[g_localPlayer].viewState.savedTargetZ;

			viewX = TRANSFM2_CamMatDotRow0(g_camRelWorldX, g_camRelWorldY, g_camRelWorldZ);
			viewY = TRANSFM2_CamMatDotRow1(g_camRelWorldX, g_camRelWorldY, g_camRelWorldZ);
			viewZ = 1;

			screenX = TRANSFM2_ProjectScreenX(viewX, viewZ);
			screenY = TRANSFM2_ProjectScreenY(viewY, viewZ);
			{
				float deltaX;
				float deltaY;

				centerX = g_reticleCenterX;
				centerY = g_reticleCenterY;
				deltaX = (float)(screenX - centerX);
				deltaY = (float)(screenY - centerY);
				g_reticleLaserAimPoints[reticleSlot].x =
					centerX +
					(int)(g_reticleAimPointDistanceBias *
						  (deltaX / sqrt(deltaX * deltaX + deltaY * deltaY) * g_flightHudScaleFactor));
				g_reticleLaserAimPoints[reticleSlot].y =
					centerY +
					(int)(g_reticleAimPointDistanceBias *
						  (deltaY / sqrt(deltaX * deltaX + deltaY * deltaY) * g_flightHudScaleFactor));
			}
		}
	}

	if (g_useHardware3D) {
		Hud_SetupLaserChargePositions3D();
	}
	g_reticleDirty = 0;
}

// FUNCTION: XWA 0x465660
void Hud_SetupCraftEntryHudMasks(void) {
	uint8_t savedLockBackBufferForHudDraw;

	if (g_hangarAutoCam) {
		Hud_UpdateHUDMask(0, 0);
		Hud_UpdateHUDMask(1, 0);
		Hud_UpdateHUDMask(2, 0);
		Hud_UpdateHUDMask(3, 0);
		if (!g_filmPlaybackMode) {
			Hud_UpdateHUDMask(4, 0);
			Hud_UpdateHUDMask(5, 0);
		} else {
			Hud_UpdateHUDMask(4, (char)g_filmOverlayMfdVisible);
			Hud_UpdateHUDMask(5, (char)g_filmOverlayMfdVisible);
		}
	} else {
		Hud_UpdateHUDMask(0, 0);
		Hud_UpdateHUDMask(1, 0);
		Hud_UpdateHUDMask(2, 0);
		Hud_UpdateHUDMask(3, 1);
		Hud_UpdateHUDMask(4, 1);
		Hud_UpdateHUDMask(5, 1);
	}

	if (g_useHardware3D) {
		return;
	}

	savedLockBackBufferForHudDraw = (uint8_t)g_flightLockBackBufferForHudDraw;
	g_flightLockBackBufferForHudDraw = 1;
	FlightSurface_Lock();
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetClipRect(0, 0, (uint16_t)g_screenWidth, (uint16_t)g_screenHeight);
	g_flightFillClipRectFn();
	FlightSurface_Unlock();
	g_flightLockBackBufferForHudDraw = savedLockBackBufferForHudDraw;

	if (g_players[g_localPlayer].hudEnabled || g_filmPlaybackMode) {
		RenderScene_Initialize(1);
		g_hudElementEnabled[4].enabled = 1;
		g_hudElementEnabled[5].enabled = 1;
		g_hudElementEnabled[6].enabled = 1;
		g_hudElementEnabled[7].enabled = 1;
		g_hudElementEnabled[8].enabled = 1;
		g_hudElementEnabled[9].enabled = 1;
		if (g_filmPlaybackMode && !g_useHardware3D) {
			g_hudElementEnabled[10].enabled = 1;
			g_hudElementEnabled[11].enabled = 1;
		}
		Hud_RenderHud();
		FlightDisplay_BlitRenderSurface();
	} else {
		g_sceneBypassCockpitMask = 1;
		RenderScene_Initialize(1);
		g_sceneBypassCockpitMask = 0;
		FlightDisplay_BlitRenderSurface();
	}
}

// FUNCTION: XWA 0x465810
void Hud_RestorePlayerHudState(int playerIdx) {
	g_mfdLeftNeedsRedraw = 1;
	g_mfdRightNeedsRedraw = 1;

	g_players[playerIdx].hudEnabled = g_players[playerIdx].savedHudEnabled;
	g_players[playerIdx].mfd.enabled[1] = g_players[playerIdx].mfd.savedSideEnabled[0];
	g_players[playerIdx].mfd.enabled[2] = g_players[playerIdx].mfd.savedSideEnabled[1];
	g_players[playerIdx].mfd.activeIndex = g_players[playerIdx].mfd.savedActiveIndex;
	g_players[playerIdx].mfd.page[1] = g_players[playerIdx].mfd.savedPage[1];
	g_players[playerIdx].mfd.page[2] = g_players[playerIdx].mfd.savedPage[2];

	if (playerIdx == g_localPlayer) {
		g_hudElementEnabled[0].enabled = g_savedHudCmdPanelEnabled;

		if (!g_useHardware3D) {
			if (g_players[g_localPlayer].hudEnabled) {
				if (g_players[g_localPlayer].mfd.enabled[0]) {
					Hud_UpdateHUDMask(3, 0);
					Hud_UpdateHUDMask(0, 0);
					Hud_UpdateHUDMask(1, 0);
					Hud_UpdateHUDMask(2, 0);
					if (g_filmPlaybackMode) {
						if (g_filmOverlayMfdVisible) {
							Hud_UpdateHUDMask(4, 1);
							Hud_UpdateHUDMask(5, 1);
						} else {
							Hud_UpdateHUDMask(4, 0);
							Hud_UpdateHUDMask(5, 0);
						}
					} else {
						Hud_UpdateHUDMask(4, 0);
						Hud_UpdateHUDMask(5, 0);
					}
				} else {
					Hud_UpdateHUDMask(0, (char)g_hudElementEnabled[1].enabled);
					Hud_UpdateHUDMask(1, (char)g_hudElementEnabled[2].enabled);
					Hud_UpdateHUDMask(2, (char)g_hudElementEnabled[3].enabled);
					Hud_UpdateHUDMask(3, (char)g_hudElementEnabled[0].enabled);
					Hud_UpdateHUDMask(4, g_players[g_localPlayer].mfd.enabled[1] || g_filmOverlayMfdVisible);
					Hud_UpdateHUDMask(5, g_players[g_localPlayer].mfd.enabled[2] || g_filmOverlayMfdVisible);
				}
			} else {
				Hud_UpdateHUDMask(0, 0);
				Hud_UpdateHUDMask(1, 0);
				Hud_UpdateHUDMask(2, 0);
				Hud_UpdateHUDMask(3, 0);
				if (g_filmPlaybackMode) {
					if (g_filmOverlayMfdVisible) {
						Hud_UpdateHUDMask(4, 1);
						Hud_UpdateHUDMask(5, 1);
					} else {
						Hud_UpdateHUDMask(4, 0);
						Hud_UpdateHUDMask(5, 0);
					}
				} else {
					Hud_UpdateHUDMask(4, 0);
					Hud_UpdateHUDMask(5, 0);
				}
			}
		}
	}

	if (!g_useHardware3D && playerIdx == g_localPlayer) {
		// Inlined copy of Hud_RedrawSoftwareHudFrame (minus its hardware-3D
		// guard, folded into the condition above), as in the original binary.
		char savedLockBackBufferForHudDraw;

		savedLockBackBufferForHudDraw = (char)g_flightLockBackBufferForHudDraw;
		g_flightLockBackBufferForHudDraw = 1;
		FlightSurface_Lock();
		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		FlightText_SetClipRect(0, 0, (uint16_t)g_screenWidth, (uint16_t)g_screenHeight);
		g_flightFillClipRectFn();
		FlightSurface_Unlock();
		g_flightLockBackBufferForHudDraw = savedLockBackBufferForHudDraw;

		if (g_players[g_localPlayer].hudEnabled || g_filmPlaybackMode) {
			RenderScene_Initialize(1);
			g_hudElementEnabled[4].enabled = 1;
			g_hudElementEnabled[5].enabled = 1;
			g_hudElementEnabled[6].enabled = 1;
			g_hudElementEnabled[7].enabled = 1;
			g_hudElementEnabled[8].enabled = 1;
			g_hudElementEnabled[9].enabled = 1;
			if (g_filmPlaybackMode && !g_useHardware3D) {
				g_hudElementEnabled[10].enabled = 1;
				g_hudElementEnabled[11].enabled = 1;
			}
			Hud_RenderHud();
			FlightDisplay_BlitRenderSurface();
		} else {
			g_sceneBypassCockpitMask = 1;
			RenderScene_Initialize(1);
			g_sceneBypassCockpitMask = 0;
			FlightDisplay_BlitRenderSurface();
		}
	}
}

// FUNCTION: XWA 0x465B30
void Hud_RenderHud(void) {
	uint8_t filmPlaybackMode;
	int16_t paneType;

	filmPlaybackMode = g_filmPlaybackMode;

	if (filmPlaybackMode) {
		if (g_useHardware3D) {
			Hud_DrawFilmMfdFrames3D();
			if (g_filmOverlayActive) {
				if (g_systemMessagePaneVisible) {
					Hud_DrawSystemTextPane(g_systemMessagePane.text, g_systemMessagePane.paneType);
				}
				if (g_flightGroupMessagePaneVisible) {
					Hud_DrawFlightGroupTextPane(g_flightGroupMessagePane.text,
												g_flightGroupMessagePane.paneType);
				}
				if (g_readyMessagePaneVisible) {
					Hud_DrawReadyMessageTextPane(g_readyMessagePaneQueue[0].text,
												 g_readyMessagePaneQueue[0].paneType);
				}
			}
		} else {
			g_flightLockBackBufferForHudDraw = 1;
			FlightSurface_Lock();
			g_drawTarget->pixels = g_surfacePixels;
			g_drawTarget->pitch = g_surfacePitch;
			Hud_DrawFilmMfdFrames2D();
			FlightSurface_Unlock();
			g_flightLockBackBufferForHudDraw = 0;
		}

		if (g_filmOverlayActive == 1) {
			return;
		}
		filmPlaybackMode = g_filmPlaybackMode;
	}

	if (HUD_VISIBLE()) {
		if (g_inHangarReady) {
			if (g_useHardware3D) {
				Hud_DrawCMD3D();
				Hud_DrawMfdFrames3D();
				if (g_systemMessagePaneVisible) {
					Hud_DrawSystemTextPane(g_systemMessagePane.text, g_systemMessagePane.paneType);
				}
				if (g_flightGroupMessagePaneVisible) {
					Hud_DrawFlightGroupTextPane(g_flightGroupMessagePane.text,
												g_flightGroupMessagePane.paneType);
				}
				if (g_readyMessagePaneVisible) {
					Hud_DrawReadyMessageTextPane(g_readyMessagePaneQueue[0].text,
												 g_readyMessagePaneQueue[0].paneType);
				}
			} else {
				g_flightLockBackBufferForHudDraw = 1;
				FlightSurface_Lock();
				g_drawTarget->pixels = g_surfacePixels;
				g_drawTarget->pitch = g_surfacePitch;
				Hud_DrawCMD2D();
				Hud_DrawMfdFrames2D();
				FlightSurface_Unlock();
				g_flightLockBackBufferForHudDraw = 0;
			}
			return;
		}

		if (g_players[g_localPlayer].mapCameraState) {
			if (g_useHardware3D) {
				Hud_DrawCMD3D();
				Hud_DrawMfdFrames3D();
				if (g_systemMessagePaneVisible) {
					Hud_DrawSystemTextPane(g_systemMessagePane.text, g_systemMessagePane.paneType);
				}
				if (g_flightGroupMessagePaneVisible) {
					Hud_DrawFlightGroupTextPane(g_flightGroupMessagePane.text,
												g_flightGroupMessagePane.paneType);
				}
				if (g_readyMessagePaneVisible) {
					Hud_DrawReadyMessageTextPane(g_readyMessagePaneQueue[0].text,
												 g_readyMessagePaneQueue[0].paneType);
				}
			} else {
				g_flightLockBackBufferForHudDraw = 1;
				FlightSurface_Lock();
				g_drawTarget->pixels = g_surfacePixels;
				g_drawTarget->pitch = g_surfacePitch;
				Hud_DrawCMD2D();
				Hud_DrawMfdFrames2D();
				FlightSurface_Unlock();
				g_flightLockBackBufferForHudDraw = 0;
			}
			return;
		}

		if (g_players[g_localPlayer].mfd.enabled[0]) {
			if (!g_players[g_localPlayer].regionSessionId && !g_flightMissionEndPending) {
				if (g_players[g_localPlayer].hyperspacePhase) {
					return;
				}
				if (!g_useHardware3D) {
					return;
				}

				Hud_DrawReticle3D();
				Hud_UpdateThreatIndicators();
				if (g_players[g_localPlayer].hyperspacePhase) {
					return;
				}
				if (!g_filmPlaybackMode || g_filmOverlayActive != 1) {
					Hud_DrawTargetArrow3D();
				}
				if (g_systemMessagePaneVisible) {
					paneType = g_systemMessagePane.paneType;
					DebugPrintfChannel(0x20, "SYSTEM TEXT: %s\n", g_systemMessagePane.text);
					HUD_PANE_PUSH(XWA_HUD_PANE_MESSAGE_SYSTEM, g_hudSystemMessagePaneX,
								  g_hudSystemMessagePaneY, g_hudSystemMessagePaneSurfaceWidth,
								  g_hudSystemMessagePaneSurfaceHeight);
					FlightText_SetRenderOffset(g_hudSystemMessagePaneX, g_hudSystemMessagePaneY);
					Hud_DrawHudMessageTextPane(
						g_hudSystemMessagePaneSurface, (uint16_t)g_hudSystemMessagePaneSurfaceWidth,
						g_hudSystemMessagePaneSurfaceHeight, g_systemMessagePane.text, paneType);
					FlightText_SetRenderOffset(0, 0);
					HUD_PANE_POP();
				}
				if (g_flightGroupMessagePaneVisible) {
					Hud_DrawFlightGroupTextPane(g_flightGroupMessagePane.text,
												g_flightGroupMessagePane.paneType);
				}
				if (g_readyMessagePaneVisible) {
					Hud_DrawReadyMessageTextPane(g_readyMessagePaneQueue[0].text,
												 g_readyMessagePaneQueue[0].paneType);
				}
				return;
			}
			fsfx_UpdateTargetingTone(0);
			return;
		}

		if (!g_flightMissionEndPending) {
			if (filmPlaybackMode && g_filmOverlayActive == 1) {
				return;
			}

			if (HUD_EXTERIOR_HIDES_HUD() && !g_players[g_localPlayer].regionSessionId) {
				if (g_players[g_localPlayer].hyperspacePhase) {
					return;
				}
				if (g_useHardware3D) {
					Hud_DrawTargetArrow3D();
				}
				Hud_DetermineLockStatus();
				return;
			}

			if (!g_useHardware3D) {
				g_flightLockBackBufferForHudDraw = 1;
				FlightSurface_Lock();
				g_drawTarget->pixels = g_surfacePixels;
				g_drawTarget->pitch = g_surfacePitch;
				if (g_hudElementEnabled[6].enabled) {
					if (g_hudElementEnabled[3].enabled) {
						Hud_SetupResourceData(10000, 0x0a8c);
						Hud_DrawImageToDIB(g_hudCenterX - ((uint16_t)g_curImageWidth >> 1) - 114, 0);
						Hud_SetupResourceData(10000, 0x0af0);
						Hud_DrawImageToDIB(g_hudCenterX - ((uint16_t)g_curImageWidth >> 1) + 114, 0);
					} else {
						Hud_SetupResourceData(10000, 0x4fb0);
						Hud_DrawImageToDIB(g_hudCockpitMaskSprites[2].x, g_hudCockpitMaskSprites[2].y);
					}
				}
				g_hudElementEnabled[6].enabled = 0;
				Hud_DrawRadars2D();
				if (g_players[g_localPlayer].hyperspacePhase == PLAYER_HYPERSPACE_PHASE_NONE) {
					Hud_DrawRadarBlips();
				}
				Hud_DrawPowerSettings2D();
				Hud_DrawShieldStrength2D();
				Hud_DrawBeamStrength2D();
				Hud_DrawCMD2D();
				Hud_DrawMfdFrames2D();
				Hud_DrawHudTargetInsetIfEnabled(g_localPlayer);
				FlightSurface_Unlock();
				g_flightLockBackBufferForHudDraw = 0;
				return;
			}

			Hud_DrawRadarFrames3D();
			Hud_DrawRadars3D();
			if (g_players[g_localPlayer].hyperspacePhase == PLAYER_HYPERSPACE_PHASE_NONE) {
				Hud_DrawRadarBlips();
			}
			Hud_DrawPowerSettings3D();
#ifdef XWA_MODERN
			if (!XwaMissionSettings_PlayerLasersDisabled()) {
				Hud_DrawLaserCharge3D();
			}
#else
			Hud_DrawLaserCharge3D();
#endif
			Hud_DrawShieldStrength3D();
			Hud_DrawBeamStrength3D();
			Hud_DrawReticle3D();
			Hud_UpdateThreatIndicators();
			if (g_players[g_localPlayer].hyperspacePhase == PLAYER_HYPERSPACE_PHASE_NONE) {
				Hud_DrawTargetArrow3D();
			}
			Hud_DrawCMD3D();
			Hud_DrawMfdFrames3D();
			if (g_players[g_localPlayer].hyperspacePhase == PLAYER_HYPERSPACE_PHASE_NONE) {
				if (g_systemMessagePaneVisible) {
					paneType = g_systemMessagePane.paneType;
					DebugPrintfChannel(0x20, "SYSTEM TEXT: %s\n", g_systemMessagePane.text);
					HUD_PANE_PUSH(XWA_HUD_PANE_MESSAGE_SYSTEM, g_hudSystemMessagePaneX,
								  g_hudSystemMessagePaneY, g_hudSystemMessagePaneSurfaceWidth,
								  g_hudSystemMessagePaneSurfaceHeight);
					FlightText_SetRenderOffset(g_hudSystemMessagePaneX, g_hudSystemMessagePaneY);
					Hud_DrawHudMessageTextPane(
						g_hudSystemMessagePaneSurface, (uint16_t)g_hudSystemMessagePaneSurfaceWidth,
						g_hudSystemMessagePaneSurfaceHeight, g_systemMessagePane.text, paneType);
					FlightText_SetRenderOffset(0, 0);
					HUD_PANE_POP();
				}
				if (g_flightGroupMessagePaneVisible) {
					Hud_DrawFlightGroupTextPane(g_flightGroupMessagePane.text,
												g_flightGroupMessagePane.paneType);
				}
				if (g_readyMessagePaneVisible) {
					Hud_DrawReadyMessageTextPane(g_readyMessagePaneQueue[0].text,
												 g_readyMessagePaneQueue[0].paneType);
				}
			}
			return;
		}
		fsfx_UpdateTargetingTone(0);
		return;
	}

	if (g_useHardware3D) {
		if ((!filmPlaybackMode || g_filmOverlayActive != 1) && HUD_EXTERIOR_HIDES_HUD()) {
			Hud_DrawTargetArrow3D();
		}
		if (g_systemMessagePaneVisible) {
			paneType = g_systemMessagePane.paneType;
			DebugPrintfChannel(0x20, "SYSTEM TEXT: %s\n", g_systemMessagePane.text);
			HUD_PANE_PUSH(XWA_HUD_PANE_MESSAGE_SYSTEM, g_hudSystemMessagePaneX, g_hudSystemMessagePaneY,
						  g_hudSystemMessagePaneSurfaceWidth, g_hudSystemMessagePaneSurfaceHeight);
			FlightText_SetRenderOffset(g_hudSystemMessagePaneX, g_hudSystemMessagePaneY);
			Hud_DrawHudMessageTextPane(
				g_hudSystemMessagePaneSurface, (uint16_t)g_hudSystemMessagePaneSurfaceWidth,
				g_hudSystemMessagePaneSurfaceHeight, g_systemMessagePane.text, paneType);
			FlightText_SetRenderOffset(0, 0);
			HUD_PANE_POP();
		}
		if (g_flightGroupMessagePaneVisible) {
			Hud_DrawFlightGroupTextPane(g_flightGroupMessagePane.text, g_flightGroupMessagePane.paneType);
		}
		if (g_readyMessagePaneVisible) {
			Hud_DrawReadyMessageTextPane(g_readyMessagePaneQueue[0].text,
										 g_readyMessagePaneQueue[0].paneType);
		}
	}
	Hud_DetermineLockStatus();
}

// FUNCTION: XWA 0x4661F0
void Hud_SetHudEnabled(int playerIdx, char hudEnabled) {
	g_players[playerIdx].hudEnabled = (uint8_t)hudEnabled;
	if (!g_useHardware3D) {
		Hud_SyncSoftwareHudMasks(playerIdx, hudEnabled);
	}
	return;
}

// FUNCTION: XWA 0x466220
void Hud_ToggleMfdOverlay(int playerIdx) {
	uint8_t savedLockBackBufferForHudDraw;

	if (!g_players[playerIdx].hudEnabled) {
		return;
	}

	g_players[playerIdx].mfd.enabled[0] = (uint8_t)(g_players[playerIdx].mfd.enabled[0] == 0);
	if (playerIdx != g_localPlayer || g_useHardware3D) {
		return;
	}

	if (g_players[g_localPlayer].mfd.enabled[0]) {
		Hud_UpdateHUDMask(3, 0);
		Hud_UpdateHUDMask(0, 0);
		Hud_UpdateHUDMask(1, 0);
		Hud_UpdateHUDMask(2, 0);
		if (!g_filmPlaybackMode) {
			Hud_UpdateHUDMask(4, 0);
			Hud_UpdateHUDMask(5, 0);
		} else {
			Hud_UpdateHUDMask(4, (char)g_filmOverlayMfdVisible);
			Hud_UpdateHUDMask(5, (char)g_filmOverlayMfdVisible);
		}
	} else {
		if (!g_filmPlaybackMode) {
			Hud_UpdateHUDMask(3, (char)g_hudElementEnabled[0].enabled);
			Hud_UpdateHUDMask(0, (char)g_hudElementEnabled[1].enabled);
			Hud_UpdateHUDMask(1, (char)g_hudElementEnabled[2].enabled);
			Hud_UpdateHUDMask(2, (char)g_hudElementEnabled[3].enabled);
		} else if (!g_filmOverlayActive) {
			Hud_UpdateHUDMask(3, (char)g_hudElementEnabled[0].enabled);
			Hud_UpdateHUDMask(0, (char)g_hudElementEnabled[1].enabled);
			Hud_UpdateHUDMask(1, (char)g_hudElementEnabled[2].enabled);
			Hud_UpdateHUDMask(2, (char)g_hudElementEnabled[3].enabled);
		}

		if (!g_filmPlaybackMode) {
			Hud_UpdateHUDMask(4, (char)g_players[g_localPlayer].mfd.enabled[1]);
			Hud_UpdateHUDMask(5, (char)g_players[g_localPlayer].mfd.enabled[2]);
		} else if (!g_filmOverlayActive) {
			Hud_UpdateHUDMask(4, g_filmOverlayMfdVisible || g_players[g_localPlayer].mfd.enabled[1]);
			Hud_UpdateHUDMask(5, g_filmOverlayMfdVisible || g_players[g_localPlayer].mfd.enabled[2]);
		}
	}

	if (g_useHardware3D) {
		return;
	}

	savedLockBackBufferForHudDraw = (uint8_t)g_flightLockBackBufferForHudDraw;
	g_flightLockBackBufferForHudDraw = 1;
	FlightSurface_Lock();
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetClipRect(0, 0, (uint16_t)g_screenWidth, (uint16_t)g_screenHeight);
	g_flightFillClipRectFn();
	FlightSurface_Unlock();
	g_flightLockBackBufferForHudDraw = savedLockBackBufferForHudDraw;

	if (g_players[g_localPlayer].hudEnabled || g_filmPlaybackMode) {
		RenderScene_Initialize(1);
		g_hudElementEnabled[4].enabled = 1;
		g_hudElementEnabled[5].enabled = 1;
		g_hudElementEnabled[6].enabled = 1;
		g_hudElementEnabled[7].enabled = 1;
		g_hudElementEnabled[8].enabled = 1;
		g_hudElementEnabled[9].enabled = 1;
		if (g_filmPlaybackMode && !g_useHardware3D) {
			g_hudElementEnabled[10].enabled = 1;
			g_hudElementEnabled[11].enabled = 1;
		}
		Hud_RenderHud();
		FlightDisplay_BlitRenderSurface();
	} else {
		g_sceneBypassCockpitMask = 1;
		RenderScene_Initialize(1);
		g_sceneBypassCockpitMask = 0;
		FlightDisplay_BlitRenderSurface();
	}
}

// FUNCTION: XWA 0x466530
void Hud_SetFilmOverlayMfdVisible(char visible) {
	uint8_t savedLockBackBufferForHudDraw;

	g_filmOverlayMfdVisible = (uint8_t)visible;
	if (!g_useHardware3D) {
		if (visible) {
			Hud_UpdateHUDMask(4, 1);
			Hud_UpdateHUDMask(5, 1);
		} else {
			if (g_filmOverlayActive || !g_players[g_localPlayer].hudEnabled ||
				g_players[g_localPlayer].mfd.enabled[0] == 1) {
				Hud_UpdateHUDMask(4, 0);
				Hud_UpdateHUDMask(5, 0);
			} else {
				if (!g_players[g_localPlayer].mfd.enabled[1]) {
					Hud_UpdateHUDMask(4, 0);
				}
				if (!g_players[g_localPlayer].mfd.enabled[2]) {
					Hud_UpdateHUDMask(5, 0);
				}
			}
		}

		if (!g_useHardware3D) {
			savedLockBackBufferForHudDraw = (uint8_t)g_flightLockBackBufferForHudDraw;
			g_flightLockBackBufferForHudDraw = 1;
			FlightSurface_Lock();
			FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
			FlightText_SetClipRect(0, 0, (uint16_t)g_screenWidth, (uint16_t)g_screenHeight);
			g_flightFillClipRectFn();
			FlightSurface_Unlock();
			g_flightLockBackBufferForHudDraw = savedLockBackBufferForHudDraw;

			if (g_players[g_localPlayer].hudEnabled || g_filmPlaybackMode) {
				RenderScene_Initialize(1);
				g_hudElementEnabled[4].enabled = 1;
				g_hudElementEnabled[5].enabled = 1;
				g_hudElementEnabled[6].enabled = 1;
				g_hudElementEnabled[7].enabled = 1;
				g_hudElementEnabled[8].enabled = 1;
				g_hudElementEnabled[9].enabled = 1;
				if (g_filmPlaybackMode && !g_useHardware3D) {
					g_hudElementEnabled[10].enabled = 1;
					g_hudElementEnabled[11].enabled = 1;
				}
				Hud_RenderHud();
			} else {
				g_sceneBypassCockpitMask = 1;
				RenderScene_Initialize(1);
				g_sceneBypassCockpitMask = 0;
			}
			FlightDisplay_BlitRenderSurface();
		}
	}

	if (!g_useHardware3D) {
		g_hudElementEnabled[10].enabled = 1;
		g_hudElementEnabled[11].enabled = 1;
	}

	g_mfdLeftNeedsRedraw = 1;
	g_mfdRightNeedsRedraw = 1;
}

// FUNCTION: XWA 0x4666F0
void Hud_MarkFilmOverlayElementsVisible(void) {
	if (!g_useHardware3D) {
		g_hudElementEnabled[10].enabled = 1;
		g_hudElementEnabled[11].enabled = 1;
	}
}

// FUNCTION: XWA 0x466710
void Hud_SyncLocalSoftwareHudMasks(char hudEnabled) {
	if (!g_useHardware3D) {
		Hud_SyncSoftwareHudMasks(g_localPlayer, hudEnabled);
		if (!g_useHardware3D) {
			g_hudElementEnabled[10].enabled = 1;
			g_hudElementEnabled[11].enabled = 1;
		}
	}
}

// FUNCTION: XWA 0x466750
void Hud_SyncSoftwareHudMasks(int playerIdx, char hudEnabled) {
	uint8_t savedLockBackBufferForHudDraw;

	if (g_useHardware3D || playerIdx != g_localPlayer) {
		return;
	}

	if (hudEnabled) {
		if (g_inHangarReady) {
			Hud_UpdateHUDMask(3, 1);
			if (!g_filmPlaybackMode) {
				Hud_UpdateHUDMask(4, 1);
				Hud_UpdateHUDMask(5, 1);
			} else {
				Hud_UpdateHUDMask(4, !g_hangarAutoCam || g_filmOverlayMfdVisible);
				Hud_UpdateHUDMask(5, !g_hangarAutoCam || g_filmOverlayMfdVisible);
			}
			if (g_useHardware3D) {
				return;
			}

			savedLockBackBufferForHudDraw = (uint8_t)g_flightLockBackBufferForHudDraw;
			g_flightLockBackBufferForHudDraw = 1;
			FlightSurface_Lock();
			FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
			FlightText_SetClipRect(0, 0, (uint16_t)g_screenWidth, (uint16_t)g_screenHeight);
			g_flightFillClipRectFn();
			FlightSurface_Unlock();
			g_flightLockBackBufferForHudDraw = savedLockBackBufferForHudDraw;

			if (g_players[g_localPlayer].hudEnabled || g_filmPlaybackMode) {
				RenderScene_Initialize(1);
				g_hudElementEnabled[4].enabled = 1;
				g_hudElementEnabled[5].enabled = 1;
				g_hudElementEnabled[6].enabled = 1;
				g_hudElementEnabled[7].enabled = 1;
				g_hudElementEnabled[8].enabled = 1;
				g_hudElementEnabled[9].enabled = 1;
				if (g_filmPlaybackMode && !g_useHardware3D) {
					g_hudElementEnabled[10].enabled = 1;
					g_hudElementEnabled[11].enabled = 1;
				}
				Hud_RenderHud();
				FlightDisplay_BlitRenderSurface();
			} else {
				g_sceneBypassCockpitMask = 1;
				RenderScene_Initialize(1);
				g_sceneBypassCockpitMask = 0;
				FlightDisplay_BlitRenderSurface();
			}
			return;
		}

		if (g_players[g_localPlayer].mapCameraState) {
			Hud_UpdateHUDMask(3, (char)g_hudElementEnabled[0].enabled);
			if (!g_filmPlaybackMode) {
				Hud_UpdateHUDMask(4, (char)g_players[g_localPlayer].mfd.enabled[1]);
				Hud_UpdateHUDMask(5, (char)g_players[g_localPlayer].mfd.enabled[2]);
			} else {
				Hud_UpdateHUDMask(4, (char)g_filmOverlayMfdVisible);
				Hud_UpdateHUDMask(5, (char)g_filmOverlayMfdVisible);
			}
		}
		if (g_players[g_localPlayer].mfd.enabled[0]) {
			Hud_UpdateHUDMask(3, 0);
			Hud_UpdateHUDMask(0, 0);
			Hud_UpdateHUDMask(1, 0);
			Hud_UpdateHUDMask(2, 0);
			if (g_filmPlaybackMode) {
				Hud_UpdateHUDMask(4, (char)g_filmOverlayMfdVisible);
				Hud_UpdateHUDMask(5, (char)g_filmOverlayMfdVisible);
			} else {
				Hud_UpdateHUDMask(4, 0);
				Hud_UpdateHUDMask(5, 0);
			}
		} else if (g_players[g_localPlayer].hudEnabled) {
			if (!g_filmPlaybackMode) {
				Hud_UpdateHUDMask(3, (char)g_hudElementEnabled[0].enabled);
				Hud_UpdateHUDMask(0, (char)g_hudElementEnabled[1].enabled);
				Hud_UpdateHUDMask(1, (char)g_hudElementEnabled[2].enabled);
				Hud_UpdateHUDMask(2, (char)g_hudElementEnabled[3].enabled);
			} else if (!g_filmOverlayActive) {
				Hud_UpdateHUDMask(3, (char)g_hudElementEnabled[0].enabled);
				Hud_UpdateHUDMask(0, (char)g_hudElementEnabled[1].enabled);
				Hud_UpdateHUDMask(1, (char)g_hudElementEnabled[2].enabled);
				Hud_UpdateHUDMask(2, (char)g_hudElementEnabled[3].enabled);
			}

			if (!g_filmPlaybackMode) {
				Hud_UpdateHUDMask(4, (char)g_players[g_localPlayer].mfd.enabled[1]);
				Hud_UpdateHUDMask(5, (char)g_players[g_localPlayer].mfd.enabled[2]);
			} else if (!g_filmOverlayActive) {
				Hud_UpdateHUDMask(4, g_players[g_localPlayer].mfd.enabled[1] || g_filmOverlayMfdVisible);
				if (g_players[g_localPlayer].mfd.enabled[2] || g_filmOverlayMfdVisible) {
					Hud_UpdateHUDMask(5, 1);
				} else {
					Hud_UpdateHUDMask(5, 0);
				}
			}
		} else {
			Hud_UpdateHUDMask(3, 0);
			Hud_UpdateHUDMask(0, 0);
			Hud_UpdateHUDMask(1, 0);
			Hud_UpdateHUDMask(2, 0);
			if (g_filmPlaybackMode && g_filmOverlayMfdVisible) {
				Hud_UpdateHUDMask(4, 1);
				Hud_UpdateHUDMask(5, 1);
			} else {
				Hud_UpdateHUDMask(4, 0);
				Hud_UpdateHUDMask(5, 0);
			}
		}
	} else {
		Hud_UpdateHUDMask(3, 0);
		Hud_UpdateHUDMask(0, 0);
		Hud_UpdateHUDMask(1, 0);
		Hud_UpdateHUDMask(2, 0);
		if (g_filmPlaybackMode && g_filmOverlayMfdVisible) {
			Hud_UpdateHUDMask(4, 1);
			Hud_UpdateHUDMask(5, 1);
		} else {
			Hud_UpdateHUDMask(4, 0);
			Hud_UpdateHUDMask(5, 0);
		}
	}

	if (g_useHardware3D) {
		return;
	}

	savedLockBackBufferForHudDraw = (uint8_t)g_flightLockBackBufferForHudDraw;
	g_flightLockBackBufferForHudDraw = 1;
	FlightSurface_Lock();
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetClipRect(0, 0, (uint16_t)g_screenWidth, (uint16_t)g_screenHeight);
	g_flightFillClipRectFn();
	FlightSurface_Unlock();
	g_flightLockBackBufferForHudDraw = savedLockBackBufferForHudDraw;

	if (g_players[g_localPlayer].hudEnabled || g_filmPlaybackMode) {
		RenderScene_Initialize(1);
		g_hudElementEnabled[4].enabled = 1;
		g_hudElementEnabled[5].enabled = 1;
		g_hudElementEnabled[6].enabled = 1;
		g_hudElementEnabled[7].enabled = 1;
		g_hudElementEnabled[8].enabled = 1;
		g_hudElementEnabled[9].enabled = 1;
		if (g_filmPlaybackMode && !g_useHardware3D) {
			g_hudElementEnabled[10].enabled = 1;
			g_hudElementEnabled[11].enabled = 1;
		}
		Hud_RenderHud();
		FlightDisplay_BlitRenderSurface();
	} else {
		g_sceneBypassCockpitMask = 1;
		RenderScene_Initialize(1);
		g_sceneBypassCockpitMask = 0;
		FlightDisplay_BlitRenderSurface();
	}
}

// FUNCTION: XWA 0x466CA0
void Hud_EnableHudDrawElements(void) {
	g_hudElementEnabled[4].enabled = 1;
	g_hudElementEnabled[5].enabled = 1;
	g_hudElementEnabled[6].enabled = 1;
	g_hudElementEnabled[7].enabled = 1;
	g_hudElementEnabled[8].enabled = 1;
	g_hudElementEnabled[9].enabled = 1;

	if (g_filmPlaybackMode && !g_useHardware3D) {
		g_hudElementEnabled[10].enabled = 1;
		g_hudElementEnabled[11].enabled = 1;
	}
}

// FUNCTION: XWA 0x466CE0
void Hud_DrawRadars2D(void) {
	enum {
		HUD_RADAR_FORE_SCOPE_SPRITE = 0x1194u,
		HUD_RADAR_FORE_MASK_OK_SPRITE = 0x4e20u,
		HUD_RADAR_FORE_MASK_DOWN_SPRITE = 0x4ee8u,
		HUD_RADAR_AFT_SCOPE_OK_SPRITE = 0x0190u,
		HUD_RADAR_AFT_SCOPE_DOWN_SPRITE = 0x11f8u,
		HUD_RADAR_AFT_MASK_OK_SPRITE = 0x4e84u,
		HUD_RADAR_AFT_MASK_DOWN_SPRITE = 0x4f4cu,
		HUD_RADAR_FORE_SYSTEM_DOWN = 0x0001u,
		HUD_RADAR_AFT_SYSTEM_DOWN = 0x0100u,
		HUD_RADAR_FORE_ACTIVE = 0x0080u
	};
	CraftData* craft;

	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL Craft pointer in DrawRadars2D()!\n");
		return;
	}

	if (g_hudElementEnabled[1].enabled) {
		if (g_hudElementEnabled[4].enabled) {
			if (craft->activeHudFeatureMask & HUD_RADAR_FORE_ACTIVE) {
				Hud_SetupResourceData(10000, HUD_RADAR_FORE_SCOPE_SPRITE);
				Hud_DrawImageToDIB(0, 0);
			} else {
				Hud_SetupResourceData(10000, HUD_RADAR_FORE_SCOPE_SPRITE);
				Hud_DrawImageToDIB(0, 0);
			}
		}
	} else if (g_hudElementEnabled[4].enabled) {
		if ((craft->systemFlags & HUD_RADAR_FORE_SYSTEM_DOWN) != 0) {
			Hud_SetupResourceData(10000, HUD_RADAR_FORE_MASK_DOWN_SPRITE);
			Hud_DrawImageToDIB(g_hudCockpitMaskSprites[0].x, g_hudCockpitMaskSprites[0].y);
		} else {
			Hud_SetupResourceData(10000, HUD_RADAR_FORE_MASK_OK_SPRITE);
			Hud_DrawImageToDIB(g_hudCockpitMaskSprites[0].x, g_hudCockpitMaskSprites[0].y);
		}
	}

	if (g_hudElementEnabled[2].enabled) {
		if (g_hudElementEnabled[5].enabled) {
			if (craft->activeHudFeatureMask & HUD_RADAR_AFT_SYSTEM_DOWN) {
				if (craft->systemFlags & HUD_RADAR_AFT_SYSTEM_DOWN) {
					Hud_SetupResourceData(10000, HUD_RADAR_AFT_SCOPE_DOWN_SPRITE);
				} else {
					Hud_SetupResourceData(10000, HUD_RADAR_AFT_SCOPE_OK_SPRITE);
				}
				Hud_DrawImageToDIB(g_screenWidth - g_curImageWidth, 0);
			} else {
				if (craft->systemFlags & HUD_RADAR_AFT_SYSTEM_DOWN) {
					Hud_SetupResourceData(10000, HUD_RADAR_AFT_SCOPE_DOWN_SPRITE);
				} else {
					Hud_SetupResourceData(10000, HUD_RADAR_AFT_SCOPE_OK_SPRITE);
				}
				Hud_DrawImageToDIB(g_screenWidth - g_curImageWidth, 0);
			}
		}
	} else if (g_hudElementEnabled[5].enabled) {
		if ((craft->systemFlags & HUD_RADAR_AFT_SYSTEM_DOWN) != 0) {
			Hud_SetupResourceData(10000, HUD_RADAR_AFT_MASK_DOWN_SPRITE);
			Hud_DrawImageToDIB(g_hudCockpitMaskSprites[1].x, g_hudCockpitMaskSprites[1].y);
		} else {
			Hud_SetupResourceData(10000, HUD_RADAR_AFT_MASK_OK_SPRITE);
			Hud_DrawImageToDIB(g_hudCockpitMaskSprites[1].x, g_hudCockpitMaskSprites[1].y);
		}
	}

	if (g_hudElementEnabled[4].enabled) {
		g_hudElementEnabled[4].enabled = 0;
	}
	if (g_hudElementEnabled[5].enabled) {
		g_hudElementEnabled[5].enabled = 0;
	}
}

// FUNCTION: XWA 0x467110
void Hud_DrawPowerSettings2D(void) {
	enum {
		HUD_POWER_2D_LASER_REBEL_PIP_SPRITE = 0x28a0,
		HUD_POWER_2D_LASER_IMPERIAL_PIP_SPRITE = 0x28d2,
		HUD_POWER_2D_SHIELD_PIP_SPRITE = 0x2904,
		HUD_POWER_2D_BEAM_PIP_SPRITE = 0x2968,
		HUD_POWER_2D_BLANK_SPRITE = 0x5140,
		HUD_POWER_2D_RESERVE_SPRITE = 0x0514,
		HUD_POWER_2D_BEAM_RESERVE_SPRITE = 0x0578
	};
	CraftData* craft;
	uint8_t hasBeamSystem;
	int16_t drawX;
	int16_t drawY;
	uint16_t count;
	unsigned int i;

	hasBeamSystem = 0;
	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in DrawPowerSettings2D()!\n");
		return;
	}

	if (g_hudElementEnabled[1].enabled && g_hudElementEnabled[9].enabled) {
		if (craft->activeHudFeatureMask & 0x200) {
			count = craft->laserRedirect;
			if (craft->laserProjectileTypeId[0] == OBJ_LaserRebel) {
				Hud_SetupResourceData(10000, HUD_POWER_2D_LASER_REBEL_PIP_SPRITE);
			} else {
				Hud_SetupResourceData(10000, HUD_POWER_2D_LASER_IMPERIAL_PIP_SPRITE);
			}
			drawX = 3 - (g_curImageWidth >> 1);
			drawY = 38 - (g_curImageHeight >> 1);
			if (count != 0) {
				for (i = 0; i < count; ++i) {
					Hud_DrawImageToDIB(drawX, drawY);
					drawY -= 10;
				}
			} else {
				Hud_SetupResourceData(10000, HUD_POWER_2D_BLANK_SPRITE);
				Hud_DrawImageToDIB(2, 3);
			}
		}

		if ((craft->systemFlags & 1) && (craft->activeHudFeatureMask & 0x800)) {
			count = craft->shieldRedirect;
			Hud_SetupResourceData(10000, HUD_POWER_2D_SHIELD_PIP_SPRITE);
			drawX = 3 - (g_curImageWidth >> 1);
			drawY = 83 - (g_curImageHeight >> 1);
			if (count != 0) {
				for (i = 0; i < count; ++i) {
					Hud_DrawImageToDIB(drawX, drawY);
					drawY -= 10;
				}
			} else {
				Hud_SetupResourceData(10000, HUD_POWER_2D_BLANK_SPRITE);
				Hud_DrawImageToDIB(2, 48);
			}
		}
	}

	if (g_hudElementEnabled[2].enabled && g_hudElementEnabled[9].enabled) {
		if (craft->systemFlags & 0x100) {
			hasBeamSystem = 1;
			if (craft->activeHudFeatureMask & 0x1000) {
				count = craft->beamLevel;
				Hud_SetupResourceData(10000, HUD_POWER_2D_BEAM_PIP_SPRITE);
				drawX = g_screenWidth - (g_curImageWidth >> 1) - 3;
				drawY = 83 - (g_curImageHeight >> 1);
				if (count != 0) {
					for (i = 0; i < count; ++i) {
						Hud_DrawImageToDIB(drawX, drawY);
						drawY -= 10;
					}
				} else {
					Hud_SetupResourceData(10000, HUD_POWER_2D_BLANK_SPRITE);
					Hud_DrawImageToDIB(636, 49);
				}
			}
		}

		if (craft->activeHudFeatureMask & 0x400) {
			Hud_SetupResourceData(10000, HUD_POWER_2D_BLANK_SPRITE);
			Hud_DrawImageToDIB(636, 3);
			if (hasBeamSystem) {
				count = 8 - craft->laserRedirect;
				if (craft->systemFlags & 1) {
					count += 2 - craft->shieldRedirect;
				}
				if (craft->systemFlags & 0x100) {
					count += 2 - craft->beamLevel;
				}
				Hud_SetupResourceData(10000, HUD_POWER_2D_BEAM_RESERVE_SPRITE);
				drawX = g_screenWidth - (g_curImageWidth >> 1) - 3;
				if (count != 0) {
					for (i = 0; i < count; ++i) {
						drawY = (int16_t)((42 - (g_curImageWidth >> 1)) - i * g_hudPowerBeamReserveStep);
						Hud_DrawImageToDIB(drawX, drawY);
					}
				}
			} else {
				count = 8 - craft->shieldRedirect - craft->laserRedirect;
				Hud_SetupResourceData(10000, HUD_POWER_2D_RESERVE_SPRITE);
				drawX = g_screenWidth - (g_curImageWidth >> 1) - 3;
				drawY = 41 - (g_curImageHeight >> 1);
				if (count != 0) {
					for (i = 0; i < count; ++i) {
						Hud_DrawImageToDIB(drawX, drawY);
						drawY -= 5;
					}
				}
			}
		}
	}
	if (g_hudElementEnabled[9].enabled) {
		g_hudElementEnabled[9].enabled = 0;
	}
}

// FUNCTION: XWA 0x467980
void Hud_DrawShieldStrength2D(void) {
	CraftData* craft;
	int halfMaxShield;
	int shield;
	uint16_t lowerSegments;
	uint16_t upperSegments;
	uint16_t damageLevel;
	uint16_t hullColorIndex;
	uint16_t spriteId;
	int hullGroup;

	hullGroup = 0;
	if (!g_hudElementEnabled[1].enabled) {
		return;
	}

	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft pointer in DrawShieldStrength2D()!\n");
		return;
	}

	if (craft->installedHudFeatureMask & 0x20) {
		Hud_SetupResourceData(10000, 0x10cc);
		Hud_DrawImageToDIB(0, 92);

		halfMaxShield = Craft_GetObjectMaxShield(g_players[g_localPlayer].objectIndex) / 2;
		craft = g_objectTable[g_players[g_localPlayer].objectIndex].mobj->pCraft;
		if (craft->activeHudFeatureMask & 0x20) {
			shield = craft->shieldFront;
			if (shield < 0) {
				shield = 0;
			}
			if (!(craft->workingSubsystems & 1)) {
				shield = 0;
			}
			if (shield >= halfMaxShield) {
				lowerSegments = 9;
				upperSegments =
					MATH2_longfraction(9, MATH2_percentage(shield - halfMaxShield, halfMaxShield));
			} else {
				lowerSegments = MATH2_longfraction(9, MATH2_percentage(shield, halfMaxShield));
				upperSegments = 0;
			}
			if (g_playerFlightTransientTimers[g_localPlayer].field_02 && !g_lastShieldDamageSide) {
				if (upperSegments == 0) {
					lowerSegments = 10;
				} else {
					upperSegments = 10;
				}
			}

			if (g_playerFlightTransientTimers[g_localPlayer].field_04) {
				hullColorIndex = 3;
			} else {
				craft = g_objectTable[g_players[g_localPlayer].objectIndex].mobj->pCraft;
				if (craft->hullMax / 3u == 0) {
					hullColorIndex = 2;
				} else {
					damageLevel = craft->hullDamage / (craft->hullMax / 3u);
					if (damageLevel > 2) {
						damageLevel = 2;
					}
					hullColorIndex = 2 - damageLevel;
				}
			}
			switch (hullColorIndex) {
				case 0:
					hullGroup = 25020;
					break;
				case 1:
					hullGroup = 25030;
					break;
				case 2:
					hullGroup = 25010;
					break;
				case 3:
					hullGroup = 25000;
					break;
			}
			spriteId = Hud_GetPlayerShieldSilhouetteSpriteId();
			if (spriteId != 0) {
				Hud_SetupResourceData(hullGroup, spriteId);
				Hud_DrawImageToDIB(28, 124);
			}

			if (lowerSegments != 0) {
				Hud_SetupResourceData(10000, lowerSegments + 16000);
				Hud_DrawImageToDIB(23, 115);
			}
			if (upperSegments != 0) {
				Hud_SetupResourceData(10000, upperSegments + 16100);
				Hud_DrawImageToDIB(21, 110);
			}

			craft = g_objectTable[g_players[g_localPlayer].objectIndex].mobj->pCraft;
			shield = craft->shieldRear;
			if (shield < 0) {
				shield = 0;
			}
			if (!(craft->workingSubsystems & 1)) {
				shield = 0;
			}
			if (shield >= halfMaxShield) {
				lowerSegments = 9;
				upperSegments =
					MATH2_longfraction(9, MATH2_percentage(shield - halfMaxShield, halfMaxShield));
			} else {
				lowerSegments = MATH2_longfraction(9, MATH2_percentage(shield, halfMaxShield));
				upperSegments = 0;
			}
			if (g_playerFlightTransientTimers[g_localPlayer].field_02 && !g_lastShieldDamageSide) {
				if (upperSegments == 0) {
					lowerSegments = 10;
				} else {
					upperSegments = 10;
				}
			}

			if (lowerSegments != 0) {
				Hud_SetupResourceData(10000, lowerSegments + 16200);
				Hud_DrawImageToDIB(23, 139);
			}
			if (upperSegments != 0) {
				Hud_SetupResourceData(10000, upperSegments + 16300);
				Hud_DrawImageToDIB(21, 141);
			}
		}
	} else {
		Hud_SetupResourceData(10000, 0x10cc);
		Hud_DrawImageToDIB(0, 92);

		if (g_playerFlightTransientTimers[g_localPlayer].field_04) {
			hullColorIndex = 3;
		} else {
			craft = g_objectTable[g_players[g_localPlayer].objectIndex].mobj->pCraft;
			if (craft->hullMax / 3u == 0) {
				hullColorIndex = 2;
			} else {
				damageLevel = craft->hullDamage / (craft->hullMax / 3u);
				if (damageLevel > 2) {
					damageLevel = 2;
				}
				hullColorIndex = 2 - damageLevel;
			}
		}
		switch (hullColorIndex) {
			case 0:
				hullGroup = 25020;
				break;
			case 1:
				hullGroup = 25030;
				break;
			case 2:
				hullGroup = 25010;
				break;
			case 3:
				hullGroup = 25000;
				break;
		}
		spriteId = Hud_GetPlayerShieldSilhouetteSpriteId();
		if (spriteId != 0) {
			Hud_SetupResourceData(hullGroup, spriteId);
			Hud_DrawImageToDIB(28, 124);
		}
	}
}

// FUNCTION: XWA 0x468480
void Hud_DrawBeamStrength2D(void) {
	enum {
		HUD_BEAM_FEATURE_MASK = 0x10,
		HUD_BEAM_SUBSYSTEM_MASK = 0x100,
		HUD_BEAM_GAUGE_SPRITE = 0x1130u,
		HUD_BEAM_ICON_ACTIVE_SPRITE = 13900u,
		HUD_BEAM_ICON_INACTIVE_SPRITE = 14000u,
		HUD_BEAM_FIRST_CHARGE_SPRITE = 15000
	};
	CraftData* craft;
	int16_t beamPresent;
	int16_t totalBeamPresent;
	uint8_t beamIsActive;
	int16_t segmentIndex;
	uint16_t spriteId;
	int16_t level;
	int16_t drawX;
	int16_t drawY;

	if (!g_hudElementEnabled[2].enabled) {
		return;
	}

	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft pointer in DrawBeamStrength2D()!\n");
		return;
	}

	if (craft->installedHudFeatureMask & HUD_BEAM_FEATURE_MASK) {
		craft = g_objectTable[g_players[g_localPlayer].objectIndex].mobj->pCraft;
		if (craft->activeHudFeatureMask & HUD_BEAM_FEATURE_MASK) {
			beamPresent = craft->beamPresent;
			if (beamPresent < 0) {
				beamPresent = 0;
			}
			if (!(craft->workingSubsystems & HUD_BEAM_SUBSYSTEM_MASK)) {
				beamPresent = 0;
			}
			totalBeamPresent = beamPresent;

			beamIsActive = craft->beamActive != 0;
			if (!(craft->workingSubsystems & HUD_BEAM_SUBSYSTEM_MASK)) {
				beamIsActive = 0;
			}

			Hud_SetupResourceData(10000, HUD_BEAM_GAUGE_SPRITE);
			drawX = g_screenWidth - 75;
			drawY = 142 - (g_curImageHeight >> 1);
			Hud_DrawImageToDIB(drawX, drawY);

			Hud_SetupResourceData(10000,
								  beamIsActive ? HUD_BEAM_ICON_ACTIVE_SPRITE : HUD_BEAM_ICON_INACTIVE_SPRITE);
			drawX = g_screenWidth - 70;
			drawY = 107;
			Hud_DrawImageToDIB(drawX, drawY);

			if (beamPresent > 0) {
				for (segmentIndex = 0; segmentIndex < g_hudBeamChargeSegmentCount; ++segmentIndex) {
					level = totalBeamPresent;
					spriteId = HUD_BEAM_FIRST_CHARGE_SPRITE + segmentIndex * 10;
					if (beamPresent > g_hudBeamChargeUnitsPerSegment * (segmentIndex + 1)) {
						spriteId = HUD_BEAM_FIRST_CHARGE_SPRITE + segmentIndex * 10 + 3;
					} else {
						level = totalBeamPresent - g_hudBeamChargeUnitsPerSegment * segmentIndex;
						if (level > g_hudBeamChargeUnitsPerSegment) {
							level = g_hudBeamChargeUnitsPerSegment;
						}
						level /= g_hudBeamChargeColorBandUnits;
						switch (level) {
							case 1:
								spriteId = HUD_BEAM_FIRST_CHARGE_SPRITE + segmentIndex * 10 + 1;
								break;
							case 2:
								spriteId = HUD_BEAM_FIRST_CHARGE_SPRITE + segmentIndex * 10 + 2;
								break;
							case 3:
								spriteId = HUD_BEAM_FIRST_CHARGE_SPRITE + segmentIndex * 10 + 3;
								break;
						}
					}

					if (level > 0) {
						Hud_SetupResourceData(10000, spriteId);
						drawX = g_screenWidth - (g_curImageWidth >> 1) - 43;
						switch (segmentIndex) {
							case 0:
								drawY = 159;
								break;
							case 1:
								drawY = 156;
								break;
							case 2:
								drawY = 152;
								break;
							case 3:
								drawY = 148;
								break;
							case 4:
								drawY = 143;
								break;
							case 5:
								drawY = 137;
								break;
							case 6:
								drawY = 130;
								break;
							case 7:
								drawY = 122;
								break;
							case 8:
								drawY = 112;
								break;
						}
						Hud_DrawImageToDIB(drawX, drawY);
					}
				}
			}
		} else {
			Hud_SetupResourceData(10000, HUD_BEAM_GAUGE_SPRITE);
			drawX = g_screenWidth - 75;
			drawY = 142 - (g_curImageHeight >> 1);
			Hud_DrawImageToDIB(drawX, drawY);
		}
	}
}

// FUNCTION: XWA 0x468AA0
void Hud_DrawCMD2D(void) {
	enum { HUD_CMD_MASK_SPRITE = 0x50dcu, HUD_CMD_PANEL_SPRITE = 0x044cu };

	CraftData* craft;

	if (g_hudElementEnabled[0].enabled || g_inHangarReady) {
		if (!g_players[g_localPlayer].mapCameraState) {
			craft = Hud_GetCraftPointer();
			if (craft == NULL) {
				OutputDebugStringA("NULL craft data pointer in DrawCMD2D()!\n");
				return;
			}
			if (craft->activeHudFeatureMask & 1) {
				Hud_SetupResourceData(10000, HUD_CMD_PANEL_SPRITE);
				Hud_DrawImageToDIB(g_hudCenterX - (g_curImageWidth >> 1), g_screenHeight - g_curImageHeight);
			} else {
				Hud_SetupResourceData(10000, HUD_CMD_PANEL_SPRITE);
				Hud_DrawImageToDIB(g_hudCenterX - (g_curImageWidth >> 1), g_screenHeight - g_curImageHeight);
			}
		} else {
			Hud_SetupResourceData(10000, HUD_CMD_PANEL_SPRITE);
			Hud_DrawImageToDIB(g_hudCenterX - (g_curImageWidth >> 1), g_screenHeight - g_curImageHeight);
		}
	} else {
		Hud_SetupResourceData(10000, HUD_CMD_MASK_SPRITE);
		Hud_DrawImageToDIB(g_hudCockpitMaskSprites[3].x, g_hudCockpitMaskSprites[3].y);
	}
}

// FUNCTION: XWA 0x468E10
void Hud_DrawMfdFrames2D(void) {
	enum {
		HUD_MFD_LEFT_ACTIVE_SPRITE = 0x2710u,
		HUD_MFD_LEFT_INACTIVE_SPRITE = 0x2774u,
		HUD_MFD_LEFT_MASK_SPRITE = 0x5014u,
		HUD_MFD_RIGHT_ACTIVE_SPRITE = 0x27d8u,
		HUD_MFD_RIGHT_INACTIVE_SPRITE = 0x283cu,
		HUD_MFD_RIGHT_MASK_SPRITE = 0x5078u
	};

	if (g_filmPlaybackMode) {
		return;
	}

	FlightSw_SetRenderTarget(NULL, 320, 200, 0);

	if ((g_players[g_localPlayer].mfd.enabled[1] && g_hudElementEnabled[7].enabled) ||
		(g_inHangarReady && g_hudElementEnabled[7].enabled)) {
		if (g_players[g_localPlayer].mfd.activeIndex == 1) {
			Hud_SetupResourceData(10000, HUD_MFD_LEFT_ACTIVE_SPRITE);
			Hud_DrawImageToDIB(0, g_screenHeight - g_curImageHeight);
		} else {
			Hud_SetupResourceData(10000, HUD_MFD_LEFT_INACTIVE_SPRITE);
			Hud_DrawImageToDIB(0, g_screenHeight - g_curImageHeight);
		}
	} else if (g_hudElementEnabled[7].enabled) {
		Hud_SetupResourceData(10000, HUD_MFD_LEFT_MASK_SPRITE);
		Hud_DrawImageToDIB(g_hudCockpitMaskSprites[4].x, g_hudCockpitMaskSprites[4].y);
	}

	if ((g_players[g_localPlayer].mfd.enabled[2] && g_hudElementEnabled[8].enabled) ||
		(g_inHangarReady && g_hudElementEnabled[8].enabled)) {
		if (g_players[g_localPlayer].mfd.activeIndex == 2) {
			Hud_SetupResourceData(10000, HUD_MFD_RIGHT_ACTIVE_SPRITE);
			Hud_DrawImageToDIB(g_screenWidth - g_curImageWidth, g_screenHeight - g_curImageHeight);
		} else {
			Hud_SetupResourceData(10000, HUD_MFD_RIGHT_INACTIVE_SPRITE);
			Hud_DrawImageToDIB(g_screenWidth - g_curImageWidth, g_screenHeight - g_curImageHeight);
		}
	} else if (g_hudElementEnabled[8].enabled) {
		Hud_SetupResourceData(10000, HUD_MFD_RIGHT_MASK_SPRITE);
		Hud_DrawImageToDIB(g_hudCockpitMaskSprites[5].x, g_hudCockpitMaskSprites[5].y);
	}

	if (g_hudElementEnabled[7].enabled) {
		g_hudElementEnabled[7].enabled = 0;
	}
	if (g_hudElementEnabled[8].enabled) {
		g_hudElementEnabled[8].enabled = 0;
	}
}

// FUNCTION: XWA 0x4691D0
void Hud_DrawFilmMfdFrames2D(void) {
	enum {
		HUD_FILM_MFD_LEFT_FRAME_SPRITE = 0x2774u,
		HUD_FILM_MFD_LEFT_MASK_SPRITE = 0x5014u,
		HUD_FILM_MFD_RIGHT_FRAME_SPRITE = 0x283cu,
		HUD_FILM_MFD_RIGHT_MASK_SPRITE = 0x5078u
	};

	if (!g_filmPlaybackMode) {
		return;
	}

	FlightSw_SetRenderTarget(NULL, 320, 200, 0);

	if ((g_filmOverlayMfdVisible && g_hudElementEnabled[7].enabled) ||
		(g_players[g_localPlayer].mfd.enabled[1] && g_hudElementEnabled[7].enabled)) {
		if (!g_inHangarReady) {
			if (!g_players[g_localPlayer].hudEnabled && !g_filmOverlayMfdVisible) {
				return;
			}
			if (!g_filmOverlayMfdVisible && g_players[g_localPlayer].mfd.enabled[1] && g_filmOverlayActive) {
				return;
			}
			if (!g_filmOverlayMfdVisible && g_players[g_localPlayer].mfd.enabled[0]) {
				return;
			}
		} else {
			if (g_hangarAutoCam && !g_filmOverlayMfdVisible) {
				return;
			}
		}
		Hud_SetupResourceData(10000, HUD_FILM_MFD_LEFT_FRAME_SPRITE);
		Hud_DrawImageToDIB(0, g_screenHeight - g_curImageHeight);
	} else if (g_hudElementEnabled[7].enabled) {
		Hud_SetupResourceData(10000, HUD_FILM_MFD_LEFT_MASK_SPRITE);
		Hud_DrawImageToDIB(g_hudCockpitMaskSprites[4].x, g_hudCockpitMaskSprites[4].y);
	}

	if ((g_filmOverlayMfdVisible && g_hudElementEnabled[8].enabled) ||
		(g_players[g_localPlayer].mfd.enabled[2] && g_hudElementEnabled[8].enabled)) {
		if (!g_inHangarReady) {
			if (!g_filmOverlayMfdVisible && g_players[g_localPlayer].mfd.enabled[2] && g_filmOverlayActive) {
				return;
			}
			if (!g_filmOverlayMfdVisible && g_players[g_localPlayer].mfd.enabled[0]) {
				return;
			}
			if (!g_players[g_localPlayer].hudEnabled && !g_filmOverlayMfdVisible) {
				return;
			}
		}

		Hud_SetupResourceData(10000, HUD_FILM_MFD_RIGHT_FRAME_SPRITE);
		Hud_DrawImageToDIB(g_screenWidth - g_curImageWidth, g_screenHeight - g_curImageHeight);
	} else if (g_hudElementEnabled[8].enabled) {
		Hud_SetupResourceData(10000, HUD_FILM_MFD_RIGHT_MASK_SPRITE);
		Hud_DrawImageToDIB(g_hudCockpitMaskSprites[5].x, g_hudCockpitMaskSprites[5].y);
	}

	if (g_hudElementEnabled[7].enabled) {
		g_hudElementEnabled[7].enabled = 0;
	}
	if (g_hudElementEnabled[8].enabled) {
		g_hudElementEnabled[8].enabled = 0;
	}
}

// FUNCTION: XWA 0x4696F0
void Hud_DrawRadarFrames3D(void) {
	enum {
		HUD_RADAR_FRAME_OBJECT_TYPE = OBJ_HudTextureGroup12000,
		HUD_RADAR_FRAME_BASE_SIZE = 256,
		HUD_RADAR_FRAME_LEFT_FRAME = 27,
		HUD_RADAR_FRAME_RIGHT_FRAME = 28,
		HUD_RADAR_FRAME_BOTTOM_LEFT_FRAME = 49,
		HUD_RADAR_FRAME_BOTTOM_RIGHT_FRAME = 50
	};

	FlightTexQuad quad;

	quad.screenX = 0;
	quad.screenY = 0;
	quad.depthZ = 1;
	quad.rotationAngle = 0;
	quad.screenSize = HUD_RADAR_FRAME_BASE_SIZE;

	if (g_hudElementEnabled[3].enabled) {
		quad.screenSize = (uint16_t)(int)(g_flightHudScaleFactor * 256.0f);

		quad.screenX = g_hudCenterX - (uint16_t)g_hudRadarFrameLeftOffsetX;
		quad.screenY = g_screenHeight - (uint16_t)g_hudRadarFrameOffsetY;
		FeDiskIo_SelectTextureFrame(HUD_RADAR_FRAME_OBJECT_TYPE, HUD_RADAR_FRAME_LEFT_FRAME,
									HUD_RADAR_FRAME_BASE_SIZE);
		RenderQuad_DrawModelTexture(HUD_RADAR_FRAME_OBJECT_TYPE, &quad, g_hudColors[0]);

		quad.screenX = g_hudCenterX + (uint16_t)g_hudRadarFrameRightOffsetX;
		quad.screenY = g_screenHeight - (uint16_t)g_hudRadarFrameOffsetY;
		FeDiskIo_SelectTextureFrame(HUD_RADAR_FRAME_OBJECT_TYPE, HUD_RADAR_FRAME_RIGHT_FRAME,
									HUD_RADAR_FRAME_BASE_SIZE);
		RenderQuad_DrawModelTexture(HUD_RADAR_FRAME_OBJECT_TYPE, &quad, g_hudColors[0]);

		if (!g_provingGroundsModeActive) {
			quad.screenX = g_hudCenterX - 48;
			quad.screenY = g_screenHeight - 16;
			FeDiskIo_SelectTextureFrame(HUD_RADAR_FRAME_OBJECT_TYPE, HUD_RADAR_FRAME_BOTTOM_LEFT_FRAME,
										HUD_RADAR_FRAME_BASE_SIZE);
			RenderQuad_DrawModelTexture(HUD_RADAR_FRAME_OBJECT_TYPE, &quad, -1);

			quad.screenX = g_hudCenterX + 30;
			quad.screenY = g_screenHeight - 16;
			FeDiskIo_SelectTextureFrame(HUD_RADAR_FRAME_OBJECT_TYPE, HUD_RADAR_FRAME_BOTTOM_RIGHT_FRAME,
										HUD_RADAR_FRAME_BASE_SIZE);
			RenderQuad_DrawModelTexture(HUD_RADAR_FRAME_OBJECT_TYPE, &quad, -1);
		}
	}
}

// FUNCTION: XWA 0x469890
void Hud_DrawRadars3D(void) {
	enum {
		HUD_RADAR_SCOPE_OBJECT_TYPE = OBJ_HudTextureGroup12000,
		HUD_RADAR_SCOPE_BASE_SIZE = 256,
		HUD_RADAR_SCOPE_FRONT_FRAME = 45,
		HUD_RADAR_SCOPE_REAR_FRAME = 46,
		HUD_RADAR_SCOPE_DEAD_FRAME = 4
	};

	FlightTexQuad quad;
	int baseSize;
	CraftData* craft;

	baseSize = HUD_RADAR_SCOPE_BASE_SIZE;

	quad.screenX = 0;
	quad.screenY = 0;
	quad.depthZ = 1;
	quad.rotationAngle = 0;
	quad.screenSize = (uint16_t)baseSize;

	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in DrawRadars3D()!\n");
		return;
	}

	quad.screenSize = (uint16_t)(int)((double)quad.screenSize * (double)g_flightHudScaleFactor);

	if (g_hudElementEnabled[1].enabled) {
		quad.screenX = (uint16_t)g_hudRadarScopeOffsetX;
		quad.screenY = g_screenHeight - (uint16_t)g_hudRadarScopeOffsetY;
		if ((craft->activeHudFeatureMask & 0x80u) != 0) {
			FeDiskIo_SelectTextureFrame(HUD_RADAR_SCOPE_OBJECT_TYPE, HUD_RADAR_SCOPE_FRONT_FRAME, baseSize);
			RenderQuad_DrawModelTexture(HUD_RADAR_SCOPE_OBJECT_TYPE, &quad, g_hudColors[0]);
		} else {
			FeDiskIo_SelectTextureFrame(HUD_RADAR_SCOPE_OBJECT_TYPE, HUD_RADAR_SCOPE_FRONT_FRAME, baseSize);
			RenderQuad_DrawModelTexture(HUD_RADAR_SCOPE_OBJECT_TYPE, &quad, g_hudColors[0]);
		}
	}

	if (g_hudElementEnabled[2].enabled) {
		quad.screenX = g_screenWidth - (uint16_t)g_hudRadarScopeOffsetX;
		quad.screenY = g_screenHeight - (uint16_t)g_hudRadarScopeOffsetY;

		if ((craft->activeHudFeatureMask & 0x100u) != 0) {
			if ((craft->systemFlags & 0x100u) != 0) {
				FeDiskIo_SelectTextureFrame(HUD_RADAR_SCOPE_OBJECT_TYPE, HUD_RADAR_SCOPE_REAR_FRAME,
											baseSize);
			} else {
				FeDiskIo_SelectTextureFrame(HUD_RADAR_SCOPE_OBJECT_TYPE, HUD_RADAR_SCOPE_DEAD_FRAME,
											baseSize);
			}
			RenderQuad_DrawModelTexture(HUD_RADAR_SCOPE_OBJECT_TYPE, &quad, g_hudColors[0]);
			return;
		}

		if ((craft->systemFlags & 0x100u) != 0) {
			FeDiskIo_SelectTextureFrame(HUD_RADAR_SCOPE_OBJECT_TYPE, HUD_RADAR_SCOPE_REAR_FRAME, baseSize);
		} else {
			FeDiskIo_SelectTextureFrame(HUD_RADAR_SCOPE_OBJECT_TYPE, HUD_RADAR_SCOPE_DEAD_FRAME, baseSize);
		}

		RenderQuad_DrawModelTexture(HUD_RADAR_SCOPE_OBJECT_TYPE, &quad, g_hudColors[0]);
	}
}

// FUNCTION: XWA 0x469A80
void Hud_DrawPowerSettings3D(void) {
	enum {
		HUD_POWER_OBJECT_TYPE = OBJ_HudTextureGroup12000,
		HUD_POWER_BASE_SIZE = 256,
		HUD_POWER_PIP_FRAME = 0x0c,
		HUD_POWER_RESERVE_FRAME = 0x0d,
		HUD_POWER_BEAM_RESERVE_FRAME = 0x0e
	};
	const int HUD_POWER_LASER_GREEN_COLOR = (int)0xff00fc0fu;
	const int HUD_POWER_LASER_RED_COLOR = (int)0xffff3a06u;
	const int HUD_POWER_SHIELD_COLOR = (int)0xffffff00u;
	const int HUD_POWER_BEAM_COLOR = (int)0xffc600d7u;
	FlightTexQuad quad;
	CraftData* craft;
	int screenHeight;
	int screenWidth;
	uint8_t hasBeamSystem;
	unsigned int reserveIdx;

	quad.screenX = 0;
	quad.screenY = 0;
	quad.depthZ = 1;
	quad.rotationAngle = 0;
	quad.screenSize = HUD_POWER_BASE_SIZE;
	hasBeamSystem = 0;

	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in DrawPowerSettings3D()!\n");
		return;
	}

	quad.screenSize = (uint16_t)(int)((double)quad.screenSize * (double)g_flightHudScaleFactor);
	if (g_hudElementEnabled[1].enabled) {
		if ((craft->activeHudFeatureMask & 0x200u) != 0) {
			uint16_t laserPipCount;
			int color;

			laserPipCount = craft->laserRedirect;
			quad.screenX = (uint16_t)g_hudPowerLaserPipX;
			quad.screenY = g_screenHeight - (uint16_t)g_hudPowerLaserPipTopY;
			color = craft->laserProjectileTypeId[0] != OBJ_LaserRebel ? HUD_POWER_LASER_GREEN_COLOR
																	  : HUD_POWER_LASER_RED_COLOR;
			while (laserPipCount > 0) {
				FeDiskIo_SelectTextureFrame(HUD_POWER_OBJECT_TYPE, HUD_POWER_PIP_FRAME, HUD_POWER_BASE_SIZE);
				RenderQuad_DrawModelTexture(HUD_POWER_OBJECT_TYPE, &quad, color);
				--laserPipCount;
				quad.screenY += (uint16_t)g_hudPowerPipSpacingY;
			}
		}
		screenHeight = g_screenHeight;

		if ((craft->systemFlags & 0x1u) != 0 && (craft->activeHudFeatureMask & 0x800u) != 0) {
			uint16_t shieldPipCount;

			shieldPipCount = craft->shieldRedirect;
			quad.screenX = (uint16_t)g_hudPowerShieldPipX;
			quad.screenY = screenHeight - (uint16_t)g_hudPowerShieldPipTopY;
			while (shieldPipCount > 0) {
				FeDiskIo_SelectTextureFrame(HUD_POWER_OBJECT_TYPE, HUD_POWER_PIP_FRAME, HUD_POWER_BASE_SIZE);
				RenderQuad_DrawModelTexture(HUD_POWER_OBJECT_TYPE, &quad, HUD_POWER_SHIELD_COLOR);
				--shieldPipCount;
				quad.screenY += (uint16_t)g_hudPowerPipSpacingY;
			}
		}
	}
	screenHeight = g_screenHeight;

	if (!g_hudElementEnabled[2].enabled) {
		return;
	}

	if ((craft->systemFlags & 0x100u) != 0) {
		hasBeamSystem = 1;
		if ((craft->activeHudFeatureMask & 0x1000u) != 0) {
			uint16_t beamPipCount;
			int beamPipRightOffset;

			screenWidth = g_screenWidth;
			beamPipRightOffset = (uint16_t)g_hudPowerBeamPipRightOffsetX;
			beamPipCount = craft->beamLevel;
			quad.screenX = screenWidth;
			quad.screenX -= beamPipRightOffset;
			quad.screenY = screenHeight - (uint16_t)g_hudPowerBeamPipTopY;
			while (beamPipCount > 0) {
				FeDiskIo_SelectTextureFrame(HUD_POWER_OBJECT_TYPE, HUD_POWER_PIP_FRAME, HUD_POWER_BASE_SIZE);
				RenderQuad_DrawModelTexture(HUD_POWER_OBJECT_TYPE, &quad, HUD_POWER_BEAM_COLOR);
				--beamPipCount;
				quad.screenY += (uint16_t)g_hudPowerPipSpacingY;
			}
		}
	}
	screenHeight = g_screenHeight;

	screenWidth = g_screenWidth;
	if ((craft->activeHudFeatureMask & 0x400u) == 0) {
		return;
	}

	if (hasBeamSystem) {
		uint16_t reserveCount;

		reserveCount = (uint16_t)(8u - craft->laserRedirect);
		if ((craft->systemFlags & 0x1u) != 0) {
			reserveCount = (uint16_t)(reserveCount + 2u - craft->shieldRedirect);
		}
		if ((craft->systemFlags & 0x100u) != 0) {
			reserveCount = (uint16_t)(reserveCount + 2u - craft->beamLevel);
		}

		quad.screenX = screenWidth - (uint16_t)g_hudPowerReservePipRightOffsetX;
		for (reserveIdx = 0; reserveIdx < reserveCount; ++reserveIdx) {
			double reserveY;

			reserveY = (double)(g_screenHeight - (uint16_t)g_hudPowerBeamReserveTopY);
			reserveY += (double)reserveIdx * g_hudPowerBeamReserveStep;
			quad.screenY = (int)reserveY;
			FeDiskIo_SelectTextureFrame(HUD_POWER_OBJECT_TYPE, HUD_POWER_BEAM_RESERVE_FRAME,
										HUD_POWER_BASE_SIZE);
			RenderQuad_DrawModelTexture(HUD_POWER_OBJECT_TYPE, &quad, -1);
		}
	} else {
		uint16_t reserveCount;
		unsigned int drawCount;

		reserveCount = (uint16_t)(8u - craft->shieldRedirect - craft->laserRedirect);
		quad.screenX = screenWidth - (uint16_t)g_hudPowerReservePipRightOffsetX;
		quad.screenY = screenHeight - (uint16_t)g_hudPowerUnallocatedPipTopY;
		drawCount = reserveCount;
		while (drawCount > 0) {
			FeDiskIo_SelectTextureFrame(HUD_POWER_OBJECT_TYPE, HUD_POWER_RESERVE_FRAME, HUD_POWER_BASE_SIZE);
			RenderQuad_DrawModelTexture(HUD_POWER_OBJECT_TYPE, &quad, -1);
			--drawCount;
			quad.screenY += (uint16_t)g_hudPowerReservePipSpacingY;
		}
	}
}

// FUNCTION: XWA 0x469EA0
void Hud_SetupLaserChargePositions3D(void) {
	CraftData* craft;
	int order[10];
	unsigned int laserCount;
	unsigned int ionCount;
	int ionYOffset;
	int i;
	uint16_t slot;
	int pass;
	int scan;
	int tmp;

	laserCount = 0;
	ionYOffset = 0;
	ionCount = 0;
	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in SetupLaserChargePositions3D()!\n");
		return;
	}

	for (i = 0; i < 10; ++i) {
		order[i] = i;
	}

	for (i = 0; i < XWA_CRAFT_WEAPON_SLOT_COUNT; ++i) {
		memset(&g_hudLaserChargeQuads[i], 0, sizeof(g_hudLaserChargeQuads[i]));
		g_hudLaserChargeQuads[i].depthZ = 1;
		g_hudLaserChargeQuads[i].screenSize = 256;
	}
	for (i = 0; i < XWA_CRAFT_WEAPON_SLOT_COUNT; ++i) {
		memset(&g_hudIonChargeQuads[i], 0, sizeof(g_hudIonChargeQuads[i]));
		g_hudIonChargeQuads[i].depthZ = 1;
		g_hudIonChargeQuads[i].screenSize = 256;
	}

	for (slot = 0; slot < (uint16_t)g_reticleLaserHardpointCount; ++slot) {
		if (craft->warheadData[slot].weaponType == 1) {
			++laserCount;
		} else if (craft->warheadData[slot].weaponType == 2) {
			++ionCount;
		}
	}

	if (laserCount > 6 || ionCount > 4) {
		OutputDebugStringA("Craft has more than MAX hardpoints in SetupLaserChargePositions3D()!\n");
		return;
	}

	if (laserCount != 0) {
		if (laserCount == 1) {
			g_hudLaserChargeQuads[1].screenX = g_hudCenterX;
			g_hudLaserChargeQuads[1].screenY = g_hudLaserChargeSingleY;
			ionYOffset = 0;
		} else if (laserCount == 2) {
			int leftX = g_hudCenterX - g_hudLaserChargePairLeftOffsetX;
			int rightX = g_hudCenterX + g_hudLaserChargePairRightOffsetX;
			int y = g_hudLaserChargePairY;

			if (g_reticleLaserAimPoints[0].x < g_reticleLaserAimPoints[1].x) {
				g_hudLaserChargeQuads[1].screenX = leftX;
				g_hudLaserChargeQuads[1].screenY = y;
				g_hudLaserChargeQuads[2].screenX = rightX;
				g_hudLaserChargeQuads[2].screenY = y;
			} else {
				g_hudLaserChargeQuads[1].screenX = rightX;
				g_hudLaserChargeQuads[1].screenY = y;
				g_hudLaserChargeQuads[2].screenX = leftX;
				g_hudLaserChargeQuads[2].screenY = y;
			}
			ionYOffset = 0;
		} else if (laserCount == 3) {
			int leftX = g_hudCenterX - g_hudLaserChargeTripleLeftOffsetX;
			int rightInnerX = g_hudCenterX + g_hudLaserChargeTripleRightInnerOffsetX;
			int rightOuterX = g_hudCenterX + g_hudLaserChargeTripleRightOuterOffsetX;
			int y = g_hudLaserChargeTripleY;

			for (pass = 2; pass >= 0; --pass) {
				for (scan = 0; scan < pass; ++scan) {
					if (g_reticleLaserAimPoints[order[scan]].x > g_reticleLaserAimPoints[order[scan + 1]].x) {
						tmp = order[scan];
						order[scan] = order[scan + 1];
						order[scan + 1] = tmp;
					}
				}
			}
			g_hudLaserChargeQuads[order[0] + 1].screenX = leftX;
			g_hudLaserChargeQuads[order[0] + 1].screenY = y;
			g_hudLaserChargeQuads[order[1] + 1].screenX = rightInnerX;
			g_hudLaserChargeQuads[order[1] + 1].screenY = y;
			g_hudLaserChargeQuads[order[2] + 1].screenX = rightOuterX;
			g_hudLaserChargeQuads[order[2] + 1].screenY = y;
			ionYOffset = 0;
		} else if (laserCount == 4) {
			int leftX = g_hudCenterX - g_hudLaserChargeQuadLeftOffsetX;
			int rightX = g_hudCenterX + g_hudLaserChargeQuadRightOffsetX;
			int upperY = g_hudLaserChargeQuadUpperY;
			int lowerY = g_hudLaserChargeQuadLowerY;

			for (pass = 3; pass >= 0; --pass) {
				for (scan = 0; scan < pass; ++scan) {
					if (g_reticleLaserAimPoints[order[scan]].y > g_reticleLaserAimPoints[order[scan + 1]].y) {
						tmp = order[scan];
						order[scan] = order[scan + 1];
						order[scan + 1] = tmp;
					}
				}
			}
			scan = 0;
			for (pass = 0; pass < 2; ++pass) {
				if (g_reticleLaserAimPoints[order[scan]].x > g_reticleLaserAimPoints[order[scan + 1]].x) {
					tmp = order[scan];
					order[scan] = order[scan + 1];
					order[scan + 1] = tmp;
				}
				scan = 2;
			}
			g_hudLaserChargeQuads[order[0] + 1].screenX = leftX;
			g_hudLaserChargeQuads[order[0] + 1].screenY = upperY;
			g_hudLaserChargeQuads[order[1] + 1].screenX = rightX;
			g_hudLaserChargeQuads[order[1] + 1].screenY = upperY;
			g_hudLaserChargeQuads[order[2] + 1].screenX = leftX;
			g_hudLaserChargeQuads[order[2] + 1].screenY = lowerY;
			g_hudLaserChargeQuads[order[3] + 1].screenX = rightX;
			g_hudLaserChargeQuads[order[3] + 1].screenY = lowerY;
			ionYOffset = g_hudIonChargeYOffsetFromLaser;
		} else if (laserCount == 5) {
			int leftX = g_hudCenterX - g_hudLaserChargeFiveLeftOffsetX;
			int rightX = g_hudCenterX + g_hudLaserChargeFiveRightOffsetX;
			int upperY = g_hudLaserChargeFiveUpperY;
			int lowerY = g_hudLaserChargeFiveLowerY;

			for (pass = 4; pass >= 0; --pass) {
				for (scan = 0; scan < pass; ++scan) {
					if (g_reticleLaserAimPoints[order[scan]].y > g_reticleLaserAimPoints[order[scan + 1]].y) {
						tmp = order[scan];
						order[scan] = order[scan + 1];
						order[scan + 1] = tmp;
					}
				}
			}
			scan = 0;
			for (pass = 0; pass < 2; ++pass) {
				if (g_reticleLaserAimPoints[order[scan]].x > g_reticleLaserAimPoints[order[scan + 1]].x) {
					tmp = order[scan];
					order[scan] = order[scan + 1];
					order[scan + 1] = tmp;
				}
				scan = 2;
			}
			g_hudLaserChargeQuads[order[0] + 1].screenX = leftX;
			g_hudLaserChargeQuads[order[0] + 1].screenY = upperY;
			g_hudLaserChargeQuads[order[1] + 1].screenX = rightX;
			g_hudLaserChargeQuads[order[1] + 1].screenY = upperY;
			g_hudLaserChargeQuads[order[2] + 1].screenX = leftX;
			g_hudLaserChargeQuads[order[2] + 1].screenY = lowerY;
			g_hudLaserChargeQuads[order[3] + 1].screenX = rightX;
			g_hudLaserChargeQuads[order[3] + 1].screenY = lowerY;
			g_hudLaserChargeQuads[order[4] + 1].screenX = rightX;
			g_hudLaserChargeQuads[order[4] + 1].screenY = lowerY;
			ionYOffset = g_hudIonChargeYOffsetFromLaser;
		} else {
			int leftX = g_hudCenterX - g_hudLaserChargeSixLeftOffsetX;
			int rightInnerX = g_hudCenterX + g_hudLaserChargeSixRightInnerOffsetX;
			int rightOuterX = g_hudCenterX + g_hudLaserChargeSixRightOuterOffsetX;
			int lowerY = g_hudLaserChargeSixLowerY;
			int upperY = g_hudLaserChargeSixUpperY;

			for (pass = laserCount - 1; pass >= 0; --pass) {
				for (scan = 0; scan < pass; ++scan) {
					if (g_reticleLaserAimPoints[order[scan]].y > g_reticleLaserAimPoints[order[scan + 1]].y) {
						tmp = order[scan];
						order[scan] = order[scan + 1];
						order[scan + 1] = tmp;
					}
				}
			}
			scan = 0;
			for (pass = 0; pass < 3; ++pass) {
				if (g_reticleLaserAimPoints[order[scan]].x > g_reticleLaserAimPoints[order[scan + 1]].x) {
					tmp = order[scan];
					order[scan] = order[scan + 1];
					order[scan + 1] = tmp;
				}
				scan = 3;
			}
			g_hudLaserChargeQuads[order[0] + 1].screenX = leftX;
			g_hudLaserChargeQuads[order[0] + 1].screenY = upperY;
			g_hudLaserChargeQuads[order[1] + 1].screenX = rightInnerX;
			g_hudLaserChargeQuads[order[1] + 1].screenY = upperY;
			g_hudLaserChargeQuads[order[2] + 1].screenX = rightOuterX;
			g_hudLaserChargeQuads[order[2] + 1].screenY = upperY;
			g_hudLaserChargeQuads[order[3] + 1].screenX = leftX;
			g_hudLaserChargeQuads[order[3] + 1].screenY = lowerY;
			g_hudLaserChargeQuads[order[4] + 1].screenX = rightInnerX;
			g_hudLaserChargeQuads[order[4] + 1].screenY = lowerY;
			g_hudLaserChargeQuads[order[5] + 1].screenX = rightOuterX;
			g_hudLaserChargeQuads[order[5] + 1].screenY = lowerY;
			ionYOffset = g_hudIonChargeYOffsetFromLaser;
		}
	}

	if (ionCount == 0) {
		return;
	}

	if (ionCount == 1) {
		g_hudIonChargeQuads[1].screenX = g_hudCenterX;
		g_hudIonChargeQuads[1].screenY = g_hudIonChargeSingleY + ionYOffset;
	} else if (ionCount == 2) {
		int leftX = g_hudCenterX - g_hudIonChargePairLeftOffsetX;
		int rightX = g_hudCenterX + g_hudIonChargePairRightOffsetX;
		int y = g_hudIonChargePairY + ionYOffset;

		if (g_reticleLaserAimPoints[(uint16_t)g_reticleLaserHardpointCount - 2].x <
			g_reticleLaserAimPoints[(uint16_t)g_reticleLaserHardpointCount - 1].x) {
			g_hudIonChargeQuads[1].screenX = leftX;
			g_hudIonChargeQuads[1].screenY = y;
			g_hudIonChargeQuads[2].screenX = rightX;
			g_hudIonChargeQuads[2].screenY = y;
		} else {
			g_hudIonChargeQuads[1].screenX = rightX;
			g_hudIonChargeQuads[1].screenY = y;
			g_hudIonChargeQuads[2].screenX = leftX;
			g_hudIonChargeQuads[2].screenY = y;
		}
	} else if (ionCount == 3) {
		int leftX = g_hudCenterX - g_hudIonChargeTripleLeftOffsetX;
		int rightInnerX = g_hudCenterX + g_hudIonChargeTripleRightInnerOffsetX;
		int rightOuterX = g_hudCenterX + g_hudIonChargeTripleRightOuterOffsetX;
		int y = g_hudIonChargeTripleY + ionYOffset;

		for (scan = laserCount; scan < (uint16_t)g_reticleLaserHardpointCount - 1; ++scan) {
			for (pass = scan + 1; pass < (uint16_t)g_reticleLaserHardpointCount; ++pass) {
				if (g_reticleLaserAimPoints[order[pass]].x < g_reticleLaserAimPoints[order[scan]].x) {
					tmp = order[pass];
					order[pass] = order[scan];
					order[scan] = tmp;
				}
			}
		}
		g_hudIonChargeQuads[order[laserCount] - laserCount + 1].screenX = leftX;
		g_hudIonChargeQuads[order[laserCount] - laserCount + 1].screenY = y;
		g_hudIonChargeQuads[order[laserCount + 1] - laserCount + 1].screenX = rightInnerX;
		g_hudIonChargeQuads[order[laserCount + 1] - laserCount + 1].screenY = y;
		g_hudIonChargeQuads[order[laserCount + 2] - laserCount + 1].screenX = rightOuterX;
		g_hudIonChargeQuads[order[laserCount + 2] - laserCount + 1].screenY = y;
	} else {
		int leftX = g_hudCenterX - g_hudIonChargeQuadLeftOffsetX;
		int rightX = g_hudCenterX + g_hudIonChargeQuadRightOffsetX;
		int upperY = g_hudIonChargeQuadUpperY + ionYOffset;
		int lowerY = g_hudIonChargeQuadLowerY + ionYOffset;
		int end = (uint16_t)g_reticleLaserHardpointCount - 1;
		int total = (uint16_t)g_reticleLaserHardpointCount;
		int start = total - ionCount;
		for (pass = end; pass >= start; --pass) {
			for (scan = start; scan < pass; ++scan) {
				if (g_reticleLaserAimPoints[order[scan]].y > g_reticleLaserAimPoints[order[scan + 1]].y) {
					tmp = order[scan];
					order[scan] = order[scan + 1];
					order[scan + 1] = tmp;
				}
			}
		}
		scan = start;
		for (pass = 0; pass < 2; ++pass) {
			if (g_reticleLaserAimPoints[order[scan]].x > g_reticleLaserAimPoints[order[scan + 1]].x) {
				tmp = order[scan];
				order[scan] = order[scan + 1];
				order[scan + 1] = tmp;
			}
			scan += 2;
		}
		/*
		 * The original four-ion path indexes the scratch order array as
		 * order[total - 3]..order[total], then subtracts ionCount for the
		 * destination slot. Keep that stack-indexing quirk instead of using
		 * the cleaner laserCount-relative mapping used by the three-ion case.
		 */
		g_hudIonChargeQuads[order[total - 3] - ionCount].screenX = leftX;
		g_hudIonChargeQuads[order[total - 3] - ionCount].screenY = upperY;
		g_hudIonChargeQuads[order[total - 2] - ionCount].screenX = rightX;
		g_hudIonChargeQuads[order[total - 2] - ionCount].screenY = upperY;
		g_hudIonChargeQuads[order[total - 1] - ionCount].screenX = leftX;
		g_hudIonChargeQuads[order[total - 1] - ionCount].screenY = lowerY;
		g_hudIonChargeQuads[order[total] - ionCount].screenX = rightX;
		g_hudIonChargeQuads[order[total] - ionCount].screenY = lowerY;
	}
}

// FUNCTION: XWA 0x46A7F0
void Hud_DrawLaserCharge3D(void) {
	enum {
		HUD_LASER_CHARGE_OBJECT_TYPE = OBJ_HudTextureGroup12000,
		HUD_LASER_CHARGE_BASE_SIZE = 256,
		HUD_LASER_CHARGE_DUAL_FRAME_BASE = 2300,
		HUD_LASER_CHARGE_TRIPLE_FRAME_BASE = 2500,
		HUD_LASER_CHARGE_FRAME_DIVISOR = 100
	};
	FlightTexQuad quad;
	CraftData* craft;
	unsigned int laserCount;
	unsigned int ionCount;
	int weaponSlot;
	int i;

	laserCount = 0;
	quad.screenX = 0;
	quad.screenY = 0;
	quad.depthZ = 1;
	quad.rotationAngle = 0;
	quad.screenSize = HUD_LASER_CHARGE_BASE_SIZE;
	ionCount = 0;

	if (!g_hudElementEnabled[0].enabled) {
		return;
	}

	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in DrawLaserCharge3D()!\n");
		return;
	}

	/* Scale the texture quad to the active flight HUD resolution. */
	quad.screenSize = (uint16_t)(int)((double)quad.screenSize * (double)g_flightHudScaleFactor);

	for (weaponSlot = 0; (uint16_t)weaponSlot < g_reticleLaserHardpointCount; ++weaponSlot) {
		uint8_t weaponType;

		weaponType = craft->warheadData[(uint16_t)weaponSlot].weaponType;
		if (weaponType == 1) {
			++laserCount;
		} else if (weaponType == 2) {
			++ionCount;
		}
	}

	if ((craft->installedHudFeatureMask & 2u) == 0 || (craft->installedHudFeatureMask & 4u) == 0) {
		return;
	}

	if (laserCount != 0) {
		int frameBase;

		if (laserCount == 3 || laserCount == 6) {
			frameBase = HUD_LASER_CHARGE_TRIPLE_FRAME_BASE;
		} else {
			frameBase = HUD_LASER_CHARGE_DUAL_FRAME_BASE;
		}

		for (i = 1; (unsigned int)i <= laserCount; ++i) {
			quad.screenX = g_hudLaserChargeQuads[i].screenX;
			quad.screenY = g_hudLaserChargeQuads[i].screenY;
			FeDiskIo_SelectTextureFrame(HUD_LASER_CHARGE_OBJECT_TYPE,
										frameBase / HUD_LASER_CHARGE_FRAME_DIVISOR,
										HUD_LASER_CHARGE_BASE_SIZE);
			RenderQuad_DrawModelTexture(HUD_LASER_CHARGE_OBJECT_TYPE, &quad, g_hudColors[0]);
		}

		Hud_DrawEnergyBar3D(g_hudEnergyBankLaserSelector, laserCount);
	}

	if (ionCount != 0) {
		int frameBase;

		if (ionCount == 3) {
			frameBase = HUD_LASER_CHARGE_TRIPLE_FRAME_BASE;
		} else {
			frameBase = HUD_LASER_CHARGE_DUAL_FRAME_BASE;
		}

		for (i = 1; (unsigned int)i <= ionCount; ++i) {
			quad.screenX = g_hudIonChargeQuads[i].screenX;
			quad.screenY = g_hudIonChargeQuads[i].screenY;
			FeDiskIo_SelectTextureFrame(HUD_LASER_CHARGE_OBJECT_TYPE,
										frameBase / HUD_LASER_CHARGE_FRAME_DIVISOR,
										HUD_LASER_CHARGE_BASE_SIZE);
			RenderQuad_DrawModelTexture(HUD_LASER_CHARGE_OBJECT_TYPE, &quad, g_hudColors[0]);
		}

		Hud_DrawEnergyBar3D(g_hudEnergyBankIonSelector, ionCount);
	}
}

// FUNCTION: XWA 0x46AA20
void Hud_DrawEnergyBar3D(int isIonBank, int bankWeaponCount) {
	enum {
		HUD_ENERGY_BAR_OBJECT_TYPE = OBJ_HudTextureGroup12000,
		HUD_ENERGY_BAR_BASE_SIZE = 256,
		HUD_ENERGY_BAR_FRAME_DEFAULT = 0x18,
		HUD_ENERGY_BAR_FRAME_TRIPLE = 0x1a,
		HUD_ENERGY_BAR_OVERCHARGE_BASE = 64,
		HUD_ENERGY_BAR_SEGMENT_CHARGE = 10
	};
	FlightTexQuad quad;
	FlightTexQuad chargeQuads[XWA_CRAFT_WEAPON_SLOT_COUNT];
	CraftData* craft;
	int8_t* chargePtr;
	int* anchorY;
	uint16_t startWeapon;
	uint16_t endWeapon;
	int weaponCount;
	int chargeSegmentStepX;
	int firstSegmentBackstepX;
	int primaryColor;
	int secondaryColor;
	int i;

	quad.screenX = 0;
	quad.screenY = 0;
	quad.depthZ = 1;
	quad.rotationAngle = 0;
	quad.screenSize = HUD_ENERGY_BAR_BASE_SIZE;

	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in DrawEnergyBar3D()!\n");
		return;
	}

	quad.screenSize = (uint16_t)(int)((double)quad.screenSize * (double)g_flightHudScaleFactor);
	{
		FlightTexQuad* initQuad;

		initQuad = chargeQuads;
		i = XWA_CRAFT_WEAPON_SLOT_COUNT;
		do {
			memset(initQuad, 0, sizeof(*initQuad));
			initQuad->screenSize = HUD_ENERGY_BAR_BASE_SIZE;
			initQuad->depthZ = 1;
			++initQuad;
			--i;
		} while (i != 0);
	}

	if (isIonBank == g_hudEnergyBankLaserSelector) {
		memcpy(chargeQuads, g_hudLaserChargeQuads, sizeof(chargeQuads));
		endWeapon = (uint16_t)bankWeaponCount;
		startWeapon = 0;
		if (craft->laserProjectileTypeId[0] == OBJ_LaserRebel) {
			primaryColor = (int)0xffff0000u;
			secondaryColor = (int)0xff9b1e00u;
		} else {
			primaryColor = (int)0xff00fc0fu;
			secondaryColor = (int)0xff008c00u;
		}
	} else {
		memcpy(chargeQuads, g_hudIonChargeQuads, sizeof(chargeQuads));
		startWeapon = (uint16_t)(g_reticleLaserHardpointCount - bankWeaponCount);
		endWeapon = (uint16_t)g_reticleLaserHardpointCount;
		primaryColor = (int)0xff00b4ffu;
		secondaryColor = (int)0xff006992u;
	}

	if (bankWeaponCount == 3) {
		chargeSegmentStepX = (uint16_t)g_hudEnergyChargeTripleSegmentStepX;
		firstSegmentBackstepX = (uint16_t)g_hudEnergyChargeTripleInitialBackstepX;
	} else {
		chargeSegmentStepX = (uint16_t)g_hudEnergyChargeNonTripleSegmentStepX;
		firstSegmentBackstepX = (uint16_t)g_hudEnergyChargeNonTripleInitialBackstepX;
	}

	if (startWeapon >= endWeapon) {
		return;
	}

	anchorY = &chargeQuads[1].screenY;
	chargePtr = &craft->warheadData[startWeapon].laserCharge;
	weaponCount = endWeapon - startWeapon;
	do {
		uint32_t emptySegments;
		int16_t charge;
#ifdef XWA_MODERN
		/* The bar changes colour at the high-power charge, which a mod's weapon
		   profile can change. */
		const int highPowerCharge =
			XwaWeaponStats_Value(g_players[g_localPlayer].objectIndex,
								 craft->warheadData[endWeapon - weaponCount].projectileTypeId,
								 XWA_WEAPON_STAT_HIGH_POWER_CHARGE, HUD_ENERGY_BAR_OVERCHARGE_BASE);
#define HUD_ENERGY_BAR_HIGH_CHARGE highPowerCharge
#else
#define HUD_ENERGY_BAR_HIGH_CHARGE HUD_ENERGY_BAR_OVERCHARGE_BASE
#endif

		emptySegments = 0;
		charge = (int8_t)*chargePtr;
		if ((craft->activeHudFeatureMask & 2u) != 0 && (craft->activeHudFeatureMask & 4u) != 0 &&
			charge > 0 && (craft->workingSubsystems & 0x10u) != 0) {
			uint16_t displayCharge;
			int color;
			uint32_t filledSegments;
			uint32_t segment;

			++charge;
			displayCharge = (uint16_t)charge;
			if (charge <= HUD_ENERGY_BAR_HIGH_CHARGE) {
				color = secondaryColor;
			} else {
				color = primaryColor;
				displayCharge = (uint16_t)(charge - HUD_ENERGY_BAR_HIGH_CHARGE);
			}

			filledSegments = displayCharge / HUD_ENERGY_BAR_SEGMENT_CHARGE;
			if (filledSegments == 0 &&
				(charge < HUD_ENERGY_BAR_SEGMENT_CHARGE || charge > HUD_ENERGY_BAR_HIGH_CHARGE)) {
				filledSegments = 1;
			}
			if (filledSegments > g_hudEnergyBarMaxSegments) {
				filledSegments = g_hudEnergyBarMaxSegments;
			}
			if (charge > HUD_ENERGY_BAR_HIGH_CHARGE) {
				emptySegments = g_hudEnergyBarMaxSegments - filledSegments;
			}

			for (segment = 1; segment <= filledSegments; ++segment) {
				if (segment == 1) {
					quad.screenX = anchorY[-1] - firstSegmentBackstepX;
					quad.screenY = *anchorY;
				} else {
					quad.screenX += chargeSegmentStepX;
				}
				if (bankWeaponCount == 3) {
					FeDiskIo_SelectTextureFrame(HUD_ENERGY_BAR_OBJECT_TYPE, HUD_ENERGY_BAR_FRAME_TRIPLE,
												HUD_ENERGY_BAR_BASE_SIZE);
				} else {
					FeDiskIo_SelectTextureFrame(HUD_ENERGY_BAR_OBJECT_TYPE, HUD_ENERGY_BAR_FRAME_DEFAULT,
												HUD_ENERGY_BAR_BASE_SIZE);
				}
				RenderQuad_DrawModelTexture(HUD_ENERGY_BAR_OBJECT_TYPE, &quad, color);
			}

			if (emptySegments != 0) {
				for (segment = emptySegments; segment >= 1; --segment) {
					quad.screenX += chargeSegmentStepX;
					if (bankWeaponCount == 3) {
						FeDiskIo_SelectTextureFrame(HUD_ENERGY_BAR_OBJECT_TYPE, HUD_ENERGY_BAR_FRAME_TRIPLE,
													HUD_ENERGY_BAR_BASE_SIZE);
					} else {
						FeDiskIo_SelectTextureFrame(HUD_ENERGY_BAR_OBJECT_TYPE, HUD_ENERGY_BAR_FRAME_DEFAULT,
													HUD_ENERGY_BAR_BASE_SIZE);
					}
					RenderQuad_DrawModelTexture(HUD_ENERGY_BAR_OBJECT_TYPE, &quad, secondaryColor);
				}
			}
		}
#undef HUD_ENERGY_BAR_HIGH_CHARGE
		chargePtr += sizeof(*craft->warheadData);
		anchorY += sizeof(*chargeQuads) / sizeof(*anchorY);
		--weaponCount;
	} while (weaponCount != 0);
}

// FUNCTION: XWA 0x46AD90
extern __inline uint16_t Hud_GetPlayerShieldSilhouetteSpriteId(void) {
	int objectIndex;
	uint16_t objectType;

	objectIndex = g_players[g_localPlayer].objectIndex;
	if (objectIndex == 0xffff) {
		return 0;
	}

	objectType = g_objectTable[objectIndex].objectType;
	if (objectType == OBJ_None || (uint16_t)objectType > OBJ_ContainerBrick) {
		return 0;
	}

	if (g_shieldSilhouetteSpriteIdByObjectType[(uint16_t)objectType] != 0) {
		return g_shieldSilhouetteSpriteIdByObjectType[(uint16_t)objectType];
	}
	return 0;
}

// FUNCTION: XWA 0x46ADE0
void Hud_DrawShieldStrength3D(void) {
	FlightTexQuad quad;
	uint16_t lowerSegments;
	CraftData* craft;

	quad.screenX = 0;
	quad.screenY = 0;
	quad.depthZ = 1;
	quad.rotationAngle = 0;
	quad.screenSize = 256;

	if (!g_hudElementEnabled[1].enabled) {
		return;
	}

	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in DrawShieldStrength3D()!\n");
		return;
	}

	quad.screenSize = (int)(double)((double)quad.screenSize * g_flightHudScaleFactor);

	if ((craft->systemFlags & 1u) != 0) {
		int halfMaxShield;
		uint16_t upperSegments;
		int shieldValue;

		quad.screenX = (uint16_t)g_hudShieldGaugeSideOffsetX;
		quad.screenY = g_screenHeight - (uint16_t)g_hudShieldGaugeBottomOffsetY;
		FeDiskIo_SelectTextureFrame(OBJ_HudTextureGroup12000, 0x2bu, 256);
		RenderQuad_DrawModelTexture(OBJ_HudTextureGroup12000, &quad, (int)g_hudColors[0]);

		halfMaxShield = Craft_GetObjectMaxShield((uint16_t)g_players[g_localPlayer].objectIndex) / 2;
		craft = g_objectTable[g_players[g_localPlayer].objectIndex].mobj->pCraft;
		if ((craft->activeHudFeatureMask & 0x20u) == 0) {
			return;
		}

		shieldValue = craft->shieldFront;
		if (shieldValue < 0) {
			shieldValue = 0;
		}
		if ((craft->workingSubsystems & 1u) == 0) {
			shieldValue = 0;
		}
		if (shieldValue >= halfMaxShield) {
			lowerSegments = 9;
			upperSegments = (uint16_t)MATH2_longfraction(
				9u,
				(uint16_t)MATH2_percentage((uint32_t)(shieldValue - halfMaxShield), (uint32_t)halfMaxShield));
		} else {
			lowerSegments = (uint16_t)MATH2_longfraction(
				9u, (uint16_t)MATH2_percentage((uint32_t)shieldValue, (uint32_t)halfMaxShield));
			upperSegments = 0;
		}

		if (g_playerFlightTransientTimers[g_localPlayer].field_02 && !g_lastShieldDamageSide) {
			if (upperSegments == 0) {
				lowerSegments = 10;
			} else {
				upperSegments = 10;
			}
		}

		{
			uint16_t colorIndex;
			uint16_t spriteId;

			if (g_playerFlightTransientTimers[g_localPlayer].field_04) {
				colorIndex = 3;
			} else {
				CraftData* hullCraft;

				hullCraft = g_objectTable[g_players[g_localPlayer].objectIndex].mobj->pCraft;
				if ((uint32_t)(hullCraft->hullMax / 3u) == 0) {
					colorIndex = 2;
				} else {
					uint32_t damageLevel;

					damageLevel = (uint32_t)hullCraft->hullDamage / (uint32_t)(hullCraft->hullMax / 3u);
					if ((uint16_t)damageLevel > 2u) {
						damageLevel = 2;
					}
					colorIndex = (uint16_t)(2u - (uint16_t)damageLevel);
				}
			}

			spriteId = Hud_GetPlayerShieldSilhouetteSpriteId();
			if (spriteId != 0) {
				quad.screenX = (uint16_t)g_hudShieldHullIconSideOffsetX;
				quad.screenY = g_screenHeight - (uint16_t)g_hudShieldHullIconBottomOffsetY;
				FeDiskIo_SelectTextureFrame(OBJ_HullIconTextureGroup26000, (uint16_t)((int)spriteId / 100),
											256);
				RenderQuad_DrawModelTexture(OBJ_HullIconTextureGroup26000, &quad, (int)argbColor[colorIndex]);
			}
		}

		if (upperSegments != 0) {
			int argbColor;

			quad.screenX = (uint16_t)g_hudShieldBarSideOffsetX;
			quad.screenY = g_screenHeight - (uint16_t)g_hudShieldFrontUpperBarY;
			argbColor = (int)g_hudShieldBarArgbBySegmentCount[upperSegments];
			FeDiskIo_SelectTextureFrame(OBJ_HudTextureGroup12000, 0x29u, 256);
			RenderQuad_DrawModelTexture(OBJ_HudTextureGroup12000, &quad, argbColor);
		}
		if (lowerSegments != 0) {
			int argbColor;

			quad.screenX = (uint16_t)g_hudShieldBarSideOffsetX;
			quad.screenY = g_screenHeight - (uint16_t)g_hudShieldFrontLowerBarY;
			argbColor = (int)g_hudShieldBarArgbBySegmentCount[lowerSegments];
			FeDiskIo_SelectTextureFrame(OBJ_HudTextureGroup12000, 0x27u, 256);
			RenderQuad_DrawModelTexture(OBJ_HudTextureGroup12000, &quad, argbColor);
		}

		craft = g_objectTable[g_players[g_localPlayer].objectIndex].mobj->pCraft;
		shieldValue = craft->shieldRear;
		if (shieldValue < 0) {
			shieldValue = 0;
		}
		if ((craft->workingSubsystems & 1u) == 0) {
			shieldValue = 0;
		}
		if (shieldValue >= halfMaxShield) {
			lowerSegments = 9;
			upperSegments = (uint16_t)MATH2_longfraction(
				9u,
				(uint16_t)MATH2_percentage((uint32_t)(shieldValue - halfMaxShield), (uint32_t)halfMaxShield));
		} else {
			lowerSegments = (uint16_t)MATH2_longfraction(
				9u, (uint16_t)MATH2_percentage((uint32_t)shieldValue, (uint32_t)halfMaxShield));
			upperSegments = 0;
		}

		if (g_playerFlightTransientTimers[g_localPlayer].field_02 && !g_lastShieldDamageSide) {
			if (upperSegments == 0) {
				lowerSegments = 10;
			} else {
				upperSegments = 10;
			}
		}

		if (upperSegments != 0) {
			int argbColor;

			quad.screenX = (uint16_t)g_hudShieldBarSideOffsetX;
			quad.screenY = g_screenHeight - (uint16_t)g_hudShieldRearUpperBarY;
			argbColor = (int)g_hudShieldBarArgbBySegmentCount[upperSegments];
			FeDiskIo_SelectTextureFrame(OBJ_HudTextureGroup12000, 0x2au, 256);
			RenderQuad_DrawModelTexture(OBJ_HudTextureGroup12000, &quad, argbColor);
		}
		if (lowerSegments != 0) {
			int argbColor;

			quad.screenX = (uint16_t)g_hudShieldBarSideOffsetX;
			quad.screenY = g_screenHeight - (uint16_t)g_hudShieldRearLowerBarY;
			argbColor = (int)g_hudShieldBarArgbBySegmentCount[lowerSegments];
			FeDiskIo_SelectTextureFrame(OBJ_HudTextureGroup12000, 0x28u, 256);
			RenderQuad_DrawModelTexture(OBJ_HudTextureGroup12000, &quad, argbColor);
		}
	} else {
		uint16_t colorIndex;
		uint16_t spriteId;

		quad.screenX = (uint16_t)g_hudShieldGaugeSideOffsetX;
		quad.screenY = g_screenHeight - (uint16_t)g_hudShieldGaugeBottomOffsetY;
		FeDiskIo_SelectTextureFrame(OBJ_HudTextureGroup12000, 0x2bu, 256);
		RenderQuad_DrawModelTexture(OBJ_HudTextureGroup12000, &quad, (int)g_hudColors[0]);

		if (g_playerFlightTransientTimers[g_localPlayer].field_04) {
			colorIndex = 3;
		} else {
			CraftData* hullCraft;

			hullCraft = g_objectTable[g_players[g_localPlayer].objectIndex].mobj->pCraft;
			if ((uint32_t)(hullCraft->hullMax / 3u) == 0) {
				colorIndex = 2;
			} else {
				uint32_t damageLevel;

				damageLevel = (uint32_t)hullCraft->hullDamage / (uint32_t)(hullCraft->hullMax / 3u);
				if ((uint16_t)damageLevel > 2u) {
					damageLevel = 2;
				}
				colorIndex = (uint16_t)(2u - (uint16_t)damageLevel);
			}
		}

		spriteId = Hud_GetPlayerShieldSilhouetteSpriteId();
		if (spriteId != 0) {
			quad.screenX = (uint16_t)g_hudShieldHullIconSideOffsetX;
			quad.screenY = g_screenHeight - (uint16_t)g_hudShieldHullIconBottomOffsetY;
			FeDiskIo_SelectTextureFrame(OBJ_HullIconTextureGroup26000, (uint16_t)((int)spriteId / 100), 256);
			RenderQuad_DrawModelTexture(OBJ_HullIconTextureGroup26000, &quad, (int)argbColor[colorIndex]);
		}
	}
}

// FUNCTION: XWA 0x46B4F0
void Hud_DrawBeamStrength3D(void) {
	enum {
		HUD_BEAM_OBJECT_TYPE = OBJ_HudTextureGroup12000,
		HUD_BEAM_BASE_SIZE = 256,
		HUD_BEAM_GAUGE_FRAME = 0x2c,
		HUD_BEAM_ICON_FRAME = 0x1d,
		HUD_BEAM_FIRST_CHARGE_FRAME = 0x1e,
		HUD_BEAM_FEATURE_MASK = 0x10,
		HUD_BEAM_SUBSYSTEM_MASK = 0x100
	};
	const int HUD_BEAM_ICON_INACTIVE_COLOR = (int)0xff730000u;
	const int HUD_BEAM_ICON_ACTIVE_COLOR = (int)0xffff0000u;
	const int HUD_BEAM_CHARGE_LOW_COLOR = (int)0xff2e13c3u;
	const int HUD_BEAM_CHARGE_MEDIUM_COLOR = (int)0xff557fd7u;
	const int HUD_BEAM_CHARGE_HIGH_COLOR = (int)0xff6fb1dbu;
	FlightTexQuad quad;
	CraftData* craft;
	int objectIndex;
	int16_t beamPresent;
	int8_t beamIsActive;
	int color;
	uint16_t frame;
	int16_t segmentIndex;

	quad.screenX = 0;
	quad.screenY = 0;
	quad.depthZ = 1;
	quad.rotationAngle = 0;
	quad.screenSize = HUD_BEAM_BASE_SIZE;

	if (!g_hudElementEnabled[2].enabled) {
		return;
	}

	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in DrawBeamStrength3D()!\n");
		return;
	}

	if ((craft->installedHudFeatureMask & HUD_BEAM_FEATURE_MASK) == 0) {
		return;
	}

	objectIndex = g_players[g_localPlayer].objectIndex;
	craft = g_objectTable[objectIndex].mobj->pCraft;
	if ((craft->activeHudFeatureMask & HUD_BEAM_FEATURE_MASK) != 0) {

		beamPresent = (int16_t)craft->beamPresent;
		if (beamPresent < 0) {
			beamPresent = 0;
		}
		if ((craft->workingSubsystems & HUD_BEAM_SUBSYSTEM_MASK) == 0) {
			beamPresent = 0;
		}

		beamIsActive = craft->beamActive != 0;
		if ((craft->workingSubsystems & HUD_BEAM_SUBSYSTEM_MASK) == 0) {
			beamIsActive = 0;
		}

		quad.screenX = g_screenWidth - (uint16_t)g_hudBeamGaugeRightOffsetX;
		quad.screenY = g_screenHeight - (uint16_t)g_hudBeamGaugeBottomOffsetY;
		FeDiskIo_SelectTextureFrame(HUD_BEAM_OBJECT_TYPE, HUD_BEAM_GAUGE_FRAME, HUD_BEAM_BASE_SIZE);
		RenderQuad_DrawModelTexture(HUD_BEAM_OBJECT_TYPE, &quad, g_hudColors[0]);

		quad.screenX = g_screenWidth - (uint16_t)g_hudBeamIconRightOffsetX;
		quad.screenY = g_screenHeight - (uint16_t)g_hudBeamIconBottomOffsetY;
		FeDiskIo_SelectTextureFrame(HUD_BEAM_OBJECT_TYPE, HUD_BEAM_ICON_FRAME, HUD_BEAM_BASE_SIZE);
		color = beamIsActive ? (int)HUD_BEAM_ICON_ACTIVE_COLOR : (int)HUD_BEAM_ICON_INACTIVE_COLOR;
		RenderQuad_DrawModelTexture(HUD_BEAM_OBJECT_TYPE, &quad, color);

		quad.screenX = g_screenWidth - (uint16_t)g_hudBeamChargeRightOffsetX;
		quad.screenY = g_screenHeight - (uint16_t)g_hudBeamChargeBottomOffsetY;
		frame = HUD_BEAM_FIRST_CHARGE_FRAME;
		if (beamPresent <= 0) {
			return;
		}

		for (segmentIndex = 0; segmentIndex < g_hudBeamChargeSegmentCount; ++segmentIndex) {
			if ((int16_t)beamPresent > g_hudBeamChargeUnitsPerSegment * (segmentIndex + 1)) {
				color = (int)HUD_BEAM_CHARGE_HIGH_COLOR;
			} else {
				beamPresent -= (int16_t)(g_hudBeamChargeUnitsPerSegment * segmentIndex);
				if (beamPresent > g_hudBeamChargeUnitsPerSegment) {
					beamPresent = g_hudBeamChargeUnitsPerSegment;
				}
				beamPresent /= g_hudBeamChargeColorBandUnits;
				switch (beamPresent) {
					case 1:
						color = (int)HUD_BEAM_CHARGE_LOW_COLOR;
						break;
					case 2:
						color = (int)HUD_BEAM_CHARGE_MEDIUM_COLOR;
						break;
					case 3:
						color = (int)HUD_BEAM_CHARGE_HIGH_COLOR;
						break;
					default:
						break;
				}
			}

			if (beamPresent > 0) {
				FeDiskIo_SelectTextureFrame(HUD_BEAM_OBJECT_TYPE, frame, HUD_BEAM_BASE_SIZE);
				RenderQuad_DrawModelTexture(HUD_BEAM_OBJECT_TYPE, &quad, color);
			}

			++frame;
			switch (segmentIndex) {
				case 0:
					quad.screenY += (uint16_t)g_hudBeamChargeSegmentOffsetY0;
					break;
				case 1:
					quad.screenY += (uint16_t)g_hudBeamChargeSegmentOffsetY1;
					break;
				case 2:
					quad.screenY += (uint16_t)g_hudBeamChargeSegmentOffsetY2;
					break;
				case 3:
					quad.screenY += (uint16_t)g_hudBeamChargeSegmentOffsetY3;
					break;
				case 4:
					quad.screenY += (uint16_t)g_hudBeamChargeSegmentOffsetY4;
					break;
				case 5:
					quad.screenY += (uint16_t)g_hudBeamChargeSegmentOffsetY5;
					break;
				case 6:
					quad.screenY += (uint16_t)g_hudBeamChargeSegmentOffsetY6;
					break;
				case 7:
					quad.screenY += (uint16_t)g_hudBeamChargeSegmentOffsetY7;
					break;
				default:
					break;
			}
		}
		return;
	}

	quad.screenX = g_screenWidth - (uint16_t)g_hudBeamGaugeRightOffsetX;
	quad.screenY = g_screenHeight - (uint16_t)g_hudBeamGaugeBottomOffsetY;
	FeDiskIo_SelectTextureFrame(HUD_BEAM_OBJECT_TYPE, HUD_BEAM_GAUGE_FRAME, HUD_BEAM_BASE_SIZE);
	RenderQuad_DrawModelTexture(HUD_BEAM_OBJECT_TYPE, &quad, g_hudColors[0]);
}

// FUNCTION: XWA 0x46B8A0
void Hud_DrawMfdFrames3D(void) {
	enum {
		HUD_MFD_FRAME_OBJECT_TYPE = OBJ_HudTextureGroup12000,
		HUD_MFD_FRAME_BASE_SIZE = 256,
		HUD_MFD_FRAME_BACK_FRAME = 1,
		HUD_MFD_FRAME_FRONT_FRAME = 2
	};
	FlightTexQuad quad;

	quad.screenX = 0;
	quad.screenY = 0;
	quad.depthZ = 1;
	quad.rotationAngle = 0;
	quad.screenSize = HUD_MFD_FRAME_BASE_SIZE;

	if (g_filmPlaybackMode) {
		return;
	}

	{
		float scaledSize = g_flightHudScaleFactor;
		scaledSize *= g_hudQuadBaseSize;
		quad.screenSize = (uint16_t)(int)scaledSize;
	}

	if (g_players[g_localPlayer].mfd.enabled[1] || g_inHangarReady) {
		quad.screenX = (uint16_t)g_hudMfdFrameSideOffsetX;
		quad.screenY = (uint16_t)g_hudMfdFrameY;
		FeDiskIo_SelectTextureFrame(HUD_MFD_FRAME_OBJECT_TYPE, HUD_MFD_FRAME_BACK_FRAME,
									HUD_MFD_FRAME_BASE_SIZE);
		quad.screenSize <<= 1;
		RenderQuad_DrawModelTexture(HUD_MFD_FRAME_OBJECT_TYPE, &quad, g_hudColors[0]);
		quad.screenSize >>= 1;

		if (g_players[g_localPlayer].mfd.activeIndex == 1) {
			FeDiskIo_SelectTextureFrame(HUD_MFD_FRAME_OBJECT_TYPE, HUD_MFD_FRAME_FRONT_FRAME,
										HUD_MFD_FRAME_BASE_SIZE);
			RenderQuad_DrawModelTexture(HUD_MFD_FRAME_OBJECT_TYPE, &quad, g_hudColors[1]);
		} else {
			FeDiskIo_SelectTextureFrame(HUD_MFD_FRAME_OBJECT_TYPE, HUD_MFD_FRAME_FRONT_FRAME,
										HUD_MFD_FRAME_BASE_SIZE);
			RenderQuad_DrawModelTexture(HUD_MFD_FRAME_OBJECT_TYPE, &quad, g_hudColors[0]);
		}
	}

	if (g_players[g_localPlayer].mfd.enabled[2] || g_inHangarReady) {
		quad.screenX = g_screenWidth - (uint16_t)g_hudMfdFrameSideOffsetX;
		quad.screenY = (uint16_t)g_hudMfdFrameY;
		g_currentQuadTexCoords = g_mfdFrameQuadTexCoords;
		FeDiskIo_SelectTextureFrame(HUD_MFD_FRAME_OBJECT_TYPE, HUD_MFD_FRAME_BACK_FRAME,
									HUD_MFD_FRAME_BASE_SIZE);
		quad.screenSize <<= 1;
		RenderQuad_DrawModelTexture(HUD_MFD_FRAME_OBJECT_TYPE, &quad, g_hudColors[0]);
		quad.screenSize >>= 1;

		if (g_players[g_localPlayer].mfd.activeIndex == 2) {
			FeDiskIo_SelectTextureFrame(HUD_MFD_FRAME_OBJECT_TYPE, HUD_MFD_FRAME_FRONT_FRAME,
										HUD_MFD_FRAME_BASE_SIZE);
			RenderQuad_DrawModelTexture(HUD_MFD_FRAME_OBJECT_TYPE, &quad, g_hudColors[1]);
		} else {
			FeDiskIo_SelectTextureFrame(HUD_MFD_FRAME_OBJECT_TYPE, HUD_MFD_FRAME_FRONT_FRAME,
										HUD_MFD_FRAME_BASE_SIZE);
			RenderQuad_DrawModelTexture(HUD_MFD_FRAME_OBJECT_TYPE, &quad, g_hudColors[0]);
		}
		g_currentQuadTexCoords = g_defaultQuadTexCoords;
	}
}

// FUNCTION: XWA 0x46BAB0
void Hud_DrawFilmMfdFrames3D(void) {
	enum {
		HUD_MFD_FRAME_OBJECT_TYPE = OBJ_HudTextureGroup12000,
		HUD_MFD_FRAME_BASE_SIZE = 256,
		HUD_MFD_FRAME_BACK_FRAME = 1,
		HUD_MFD_FRAME_FRONT_FRAME = 2
	};
	FlightTexQuad quad;
	int localPlayer;
	uint8_t leftMfdEnabled;
	uint8_t rightMfdEnabled;

	quad.screenX = 0;
	quad.screenY = 0;
	quad.depthZ = 1;
	quad.rotationAngle = 0;
	quad.screenSize = HUD_MFD_FRAME_BASE_SIZE;

	if (!g_filmPlaybackMode) {
		g_currentQuadTexCoords = g_defaultQuadTexCoords;
		return;
	}

	{
		float scaledSize = g_flightHudScaleFactor;
		scaledSize *= g_hudQuadBaseSize;
		quad.screenSize = (uint16_t)(int)scaledSize;
	}
	localPlayer = g_localPlayer;
	leftMfdEnabled = g_players[localPlayer].mfd.enabled[1];
	if (leftMfdEnabled || g_filmOverlayMfdVisible) {
		if (!g_players[localPlayer].mapCameraState) {
			if (!HUD_VISIBLE() && !g_filmOverlayMfdVisible) {
				return;
			}
			if (!g_filmOverlayMfdVisible && leftMfdEnabled && g_filmOverlayActive) {
				return;
			}
			if (!g_filmOverlayMfdVisible && g_players[localPlayer].mfd.enabled[0]) {
				return;
			}
		}

		quad.screenX = (uint16_t)g_hudMfdFrameSideOffsetX;
		quad.screenY = (uint16_t)g_hudMfdFrameY;
		FeDiskIo_SelectTextureFrame(HUD_MFD_FRAME_OBJECT_TYPE, HUD_MFD_FRAME_BACK_FRAME,
									HUD_MFD_FRAME_BASE_SIZE);
		quad.screenSize <<= 1;
		RenderQuad_DrawModelTexture(HUD_MFD_FRAME_OBJECT_TYPE, &quad, g_hudColors[0]);
		quad.screenSize >>= 1;
		FeDiskIo_SelectTextureFrame(HUD_MFD_FRAME_OBJECT_TYPE, HUD_MFD_FRAME_FRONT_FRAME,
									HUD_MFD_FRAME_BASE_SIZE);
		RenderQuad_DrawModelTexture(HUD_MFD_FRAME_OBJECT_TYPE, &quad, g_hudColors[0]);
	}

	localPlayer = g_localPlayer;
	rightMfdEnabled = g_players[localPlayer].mfd.enabled[2];
	if (rightMfdEnabled || g_filmOverlayMfdVisible) {
		if (g_filmOverlayMfdVisible || rightMfdEnabled) {
			if (!g_players[localPlayer].mapCameraState) {
				if (!HUD_VISIBLE() && !g_filmOverlayMfdVisible) {
					return;
				}
				if (!g_filmOverlayMfdVisible && g_players[localPlayer].mfd.enabled[1] &&
					g_filmOverlayActive) {
					return;
				}
				if (!g_filmOverlayMfdVisible && g_players[localPlayer].mfd.enabled[0]) {
					return;
				}
			}

			quad.screenX = g_screenWidth - (uint16_t)g_hudMfdFrameSideOffsetX;
			quad.screenY = (uint16_t)g_hudMfdFrameY;
			g_currentQuadTexCoords = g_mfdFrameQuadTexCoords;
			FeDiskIo_SelectTextureFrame(HUD_MFD_FRAME_OBJECT_TYPE, HUD_MFD_FRAME_BACK_FRAME,
										HUD_MFD_FRAME_BASE_SIZE);
			quad.screenSize <<= 1;
			RenderQuad_DrawModelTexture(HUD_MFD_FRAME_OBJECT_TYPE, &quad, g_hudColors[0]);
			quad.screenSize >>= 1;
			FeDiskIo_SelectTextureFrame(HUD_MFD_FRAME_OBJECT_TYPE, HUD_MFD_FRAME_FRONT_FRAME,
										HUD_MFD_FRAME_BASE_SIZE);
			RenderQuad_DrawModelTexture(HUD_MFD_FRAME_OBJECT_TYPE, &quad, g_hudColors[0]);
		}
	}
	g_currentQuadTexCoords = g_defaultQuadTexCoords;
}

// FUNCTION: XWA 0x46BD00
void Hud_DrawReticle3D(void) {
	enum {
		HUD_RETICLE_OBJECT_TYPE = OBJ_HudTextureGroup12000,
		HUD_RETICLE_BASE_SIZE = 256,
		HUD_RETICLE_LASER_FRAME = 5,
		HUD_RETICLE_HIT_FRAME = 6,
		HUD_RETICLE_WARHEAD_FRAME = 7,
		HUD_RETICLE_WARHEAD_LOCK_FRAME = 8,
		HUD_RETICLE_LASER_READY_FRAME = 9,
		HUD_RETICLE_LASER_PIP_FRAME = 10
	};

	FlightTexQuad quad;
	CraftData* craft;
	uint16_t objectType;
	ModelDefIndex missileBoatModelIndex;
	ModelDefIndex modelIndex;
	uint16_t lockFrame;
	uint8_t inRange;
	uint16_t lockRange;
	unsigned int lockRangeDivisor;

	g_reticleDrawX = g_reticleCenterX;
	g_reticleDrawY = g_reticleCenterY;

	quad.screenX = 0;
	quad.screenY = 0;
	quad.depthZ = 1;
	quad.rotationAngle = 0;
	quad.screenSize = HUD_RETICLE_BASE_SIZE;
	lockFrame = HUD_RETICLE_LASER_FRAME;
	inRange = 0;

	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in DrawReticle3D()!\n");
		return;
	}

	objectType = g_objectTable[g_players[g_localPlayer].objectIndex].objectType;
	if (objectType == OBJ_None) {
		return;
	}

	modelIndex = GetModelDefIndexFromType(objectType);
	if (modelIndex == (ModelDefIndex)0xffff) {
		return;
	}

	missileBoatModelIndex = GetModelDefIndexFromType(OBJ_MissileBoat);
	if (missileBoatModelIndex == (ModelDefIndex)0xffff) {
		return;
	}

	quad.screenSize = (uint16_t)(int)((double)quad.screenSize * (double)g_flightHudScaleFactor);
	lockRange = modelIndex == missileBoatModelIndex ? 354 : 708;
#ifdef XWA_MODERN
	lockRange = (uint16_t)XwaWarheadLock_Value(g_players[g_localPlayer].objectIndex, XWA_WARHEAD_LOCK_TICKS,
											   lockRange);
#endif
	lockRangeDivisor = lockRange / 200;

	if (abs(g_players[g_localPlayer].lookYawOffset / 182) >= 45 ||
		abs(g_players[g_localPlayer].lookPitchOffset / 182) >= 45) {
		return;
	}

	if (HUD_RETICLE_PROJECTED()) {
		int worldZ;

		pai_RotateLocalVectorToWorldScratch(&g_objectTable[g_players[g_localPlayer].objectIndex], 0, 0,
											1000000);
		g_camRelWorldX = g_objectTable[g_players[g_localPlayer].objectIndex].world_x + g_rotatedX;
		g_camRelWorldY = g_objectTable[g_players[g_localPlayer].objectIndex].world_y + g_rotatedY;
		worldZ = g_objectTable[g_players[g_localPlayer].objectIndex].world_z + g_rotatedZ;
		g_camRelWorldX -= g_players[g_localPlayer].viewState.savedTargetX;
		g_camRelWorldY -= g_players[g_localPlayer].viewState.savedTargetY;
		g_camRelWorldZ = worldZ - g_players[g_localPlayer].viewState.savedTargetZ;
		viewX = TRANSFM2_CamMatDotRow0(g_camRelWorldX, g_camRelWorldY, g_camRelWorldZ);
		viewY = TRANSFM2_CamMatDotRow1(g_camRelWorldX, g_camRelWorldY, g_camRelWorldZ);
		viewZ = TRANSFM2_CamMatDotRow2(g_camRelWorldX, g_camRelWorldY, g_camRelWorldZ);
		g_reticleDrawX = TRANSFM2_ProjectScreenX(viewX, viewZ);
		g_reticleDrawY = TRANSFM2_ProjectScreenY(viewY, viewZ);
	}

	if (g_players[g_localPlayer].selectedWeaponMode == 0) {
		int laserSlot;

		laserSlot = 0;
		while (laserSlot < g_reticleLaserHardpointCount) {
			if (g_reticleLaserHardpointIndices[laserSlot] != -1) {
				int16_t laserReadyState;
				int linkGroup;

				laserReadyState = 10;
				linkGroup = laserSlot > g_modelDefs[craft->modelDefIndex].laserGroupLastSlot[0];
				if ((int8_t)craft->warheadData[laserSlot].laserCharge <= 0) {
					laserReadyState = 10;
				} else if ((g_players[g_localPlayer].selectedWeaponMode == 0 &&
							g_players[g_localPlayer].selectedWarhead == linkGroup) ||
						   craft->laserLinkMode[linkGroup] == 4) {
					switch (craft->laserLinkMode[linkGroup]) {
						case 1:
							laserReadyState =
								(int16_t)((craft->laserLinkNextSlot[linkGroup] != laserSlot) + 9);
							break;
						case 2:
							if (craft->laserLinkNextSlot[linkGroup] == laserSlot) {
								laserReadyState = 9;
							} else if (g_reticleLaserHardpointCount >= 4 &&
									   craft->laserLinkNextSlot[linkGroup] + 2 == laserSlot) {
								laserReadyState = 9;
							} else {
								laserReadyState = 10;
							}
							break;
						case 3:
						case 4:
							laserReadyState = 9;
							break;
						case 0:
							laserReadyState = 10;
							break;
						default:
							break;
					}
				}

				if (HUD_RETICLE_PROJECTED()) {
					int aimX;
					int drawX;

					aimX = g_reticleLaserAimPoints[laserSlot].x;
					drawX = g_reticleDrawX;
					quad.screenX = aimX + drawX - g_reticleCenterX;
					quad.screenY = g_screenHeight + g_reticleCenterY - g_reticleDrawY -
								   g_reticleLaserAimPoints[laserSlot].y;
				} else {
					quad.screenX = g_reticleLaserAimPoints[laserSlot].x;
					quad.screenY = g_screenHeight - g_reticleLaserAimPoints[laserSlot].y;
				}

				if (g_players[g_localPlayer].currentSeatIdx == 0) {
#ifdef XWA_MODERN
					XwaSnapshotHud_NoteReticleReady(laserSlot, laserReadyState == 9);
#endif
					FeDiskIo_SelectTextureFrame(HUD_RETICLE_OBJECT_TYPE, HUD_RETICLE_LASER_PIP_FRAME,
												HUD_RETICLE_BASE_SIZE);
					RenderQuad_DrawModelTexture(HUD_RETICLE_OBJECT_TYPE, &quad, g_hudColors[0]);
					if (laserReadyState == 9) {
						FeDiskIo_SelectTextureFrame(HUD_RETICLE_OBJECT_TYPE, HUD_RETICLE_LASER_READY_FRAME,
													HUD_RETICLE_BASE_SIZE);
						RenderQuad_DrawModelTexture(HUD_RETICLE_OBJECT_TYPE, &quad, -1);
					}
				}

				if (((craft->workingSubsystems & 4u) != 0 && laserReadyState != 10) ||
					((craft->workingSubsystems & 4u) != 0 && g_reticleWarheadHardpointCount &&
					 !g_players[g_localPlayer].turretAutoFireState) ||
					g_players[g_localPlayer].currentSeatIdx) {
					if (g_players[g_localPlayer].currentTargetObjectIdx != 0xffffu) {
						if (g_players[g_localPlayer].currentSeatIdx && g_reticleWarheadHardpointCount) {
							if ((uint16_t)collide_targetinrange(
									(uint16_t)g_players[g_localPlayer].objectIndex,
									(uint16_t)g_players[g_localPlayer].currentTargetObjectIdx,
									(uint16_t)g_reticleWarheadHardpointIndices[0]) != 0) {
								lockFrame = HUD_RETICLE_HIT_FRAME;
								inRange = 1;
							}
						} else {
							if ((uint16_t)collide_targetinrange(
									(uint16_t)g_players[g_localPlayer].objectIndex,
									(uint16_t)g_players[g_localPlayer].currentTargetObjectIdx,
									laserSlot) != 0) {
								lockFrame = HUD_RETICLE_HIT_FRAME;
								inRange = 1;
							}
							if (!inRange && g_reticleWarheadHardpointCount &&
								!g_players[g_localPlayer].turretAutoFireState) {
								unsigned int warheadSlot;

								warheadSlot = 0;
								while (warheadSlot < (unsigned int)g_reticleWarheadHardpointCount) {
									if ((uint16_t)collide_targetinrange(
											(uint16_t)g_players[g_localPlayer].objectIndex,
											(uint16_t)g_players[g_localPlayer].currentTargetObjectIdx,
											(uint16_t)g_reticleWarheadHardpointIndices[warheadSlot]) != 0) {
										lockFrame = HUD_RETICLE_HIT_FRAME;
										inRange = 1;
										break;
									}
									++warheadSlot;
								}
							}
						}
					}
				}
			}
			++laserSlot;
		}

		if (inRange) {
			fsfx_UpdateTargetingTone(1);
		} else {
			fsfx_UpdateTargetingTone(0);
		}
	}

	quad.screenX = g_reticleCenterX;
	quad.screenY = g_screenHeight - g_reticleCenterY;
	if (HUD_RETICLE_PROJECTED()) {
		quad.screenX = g_reticleDrawX;
		quad.screenY = g_screenHeight - g_reticleDrawY;
	}
#ifdef XWA_MODERN
	XwaSnapshotHud_NoteReticleInRange(inRange);
#endif

	if (g_players[g_localPlayer].selectedWeaponMode == 0) {
		FeDiskIo_SelectTextureFrame(HUD_RETICLE_OBJECT_TYPE, HUD_RETICLE_LASER_FRAME, HUD_RETICLE_BASE_SIZE);
		RenderQuad_DrawModelTexture(HUD_RETICLE_OBJECT_TYPE, &quad, g_hudColors[0]);
		if (inRange) {
			FeDiskIo_SelectTextureFrame(HUD_RETICLE_OBJECT_TYPE, lockFrame, HUD_RETICLE_BASE_SIZE);
			RenderQuad_DrawModelTexture(HUD_RETICLE_OBJECT_TYPE, &quad, -1);
		}
		return;
	}

	if (g_players[g_localPlayer].selectedWeaponMode != 1) {
		return;
	}

	FeDiskIo_SelectTextureFrame(HUD_RETICLE_OBJECT_TYPE, HUD_RETICLE_WARHEAD_FRAME, HUD_RETICLE_BASE_SIZE);
	RenderQuad_DrawModelTexture(HUD_RETICLE_OBJECT_TYPE, &quad, g_hudColors[0]);
	if (g_players[g_localPlayer].currentTargetObjectIdx != 0xffffu) {
		if (g_players[g_localPlayer].missileLockState == 2) {
			int16_t lockTimer;
			int lockStep;
			unsigned int color;

			lockTimer = (int16_t)craft->warheadLockTicks;
			lockStep = lockTimer / (int16_t)lockRangeDivisor;
			if (lockTimer <= lockStep) {
				color = -3604736;
			} else {
				if (lockTimer != lockRange) {
					int colorStep;

					colorStep = lockStep;
					color = -++colorStep;
					color *= 256;
				} else {
					color = -65536;
				}
			}
			FeDiskIo_SelectTextureFrame(HUD_RETICLE_OBJECT_TYPE, HUD_RETICLE_WARHEAD_LOCK_FRAME,
										HUD_RETICLE_BASE_SIZE);
			RenderQuad_DrawModelTexture(HUD_RETICLE_OBJECT_TYPE, &quad, color);
			fsfx_UpdateTargetingTone(2);
			return;
		}
		if (g_players[g_localPlayer].missileLockState == 3) {
			FeDiskIo_SelectTextureFrame(HUD_RETICLE_OBJECT_TYPE, HUD_RETICLE_WARHEAD_LOCK_FRAME,
										HUD_RETICLE_BASE_SIZE);
			RenderQuad_DrawModelTexture(HUD_RETICLE_OBJECT_TYPE, &quad, -65536);
			fsfx_UpdateTargetingTone(3);
			return;
		}
	}
	fsfx_UpdateTargetingTone(0);
}

// FUNCTION: XWA 0x46C570
void Hud_DrawTargetArrow3D(void) {
	enum {
		HUD_TARGET_ARROW_BASE_SIZE = 256,
		HUD_TARGET_ARROW_EDGE_PADDING = 6,
		HUD_TARGET_ARROW_CLIP_SIZE = 0x32,
		HUD_TARGET_ARROW_TEXT_VISIBLE = 0x4e,
		HUD_TARGET_ARROW_TEXT_BEHIND = 0x4d,
		HUD_TARGET_ARROW_COLOR_VISIBLE = -1645056,
		HUD_TARGET_ARROW_COLOR_BEHIND = -3618816
	};

	FlightTexQuad quad;
	CraftData* craft;
	int nameX;
	int nameY;
	int distanceX;
	int distanceY;
	uint16_t targetObjIdx;
	uint8_t behindCamera;

	nameX = 0;
	nameY = 0;
	distanceX = 0;
	distanceY = 0;
	quad.screenX = 0;
	quad.screenY = 0;
	quad.depthZ = 1;
	quad.rotationAngle = 0;
	quad.screenSize = HUD_TARGET_ARROW_BASE_SIZE;
	behindCamera = 0;

	if (g_inHangarReady) {
		return;
	}

	if (g_players[g_localPlayer].objectIndex == 0xffff ||
		g_objectTable[g_players[g_localPlayer].objectIndex].mobj == NULL ||
		g_objectTable[g_players[g_localPlayer].objectIndex].mobj->pCraft == NULL) {
		OutputDebugStringA("GetCraftPointer() returned NULL in HUD.c\n");
		craft = NULL;
	} else {
		craft = g_objectTable[g_players[g_localPlayer].objectIndex].mobj->pCraft;
	}

	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in DrawTargetArrow3D()!\n");
		return;
	}

	quad.screenSize = (uint16_t)(int)((double)quad.screenSize * (double)g_flightHudScaleFactor);
	FlightText_SetFontTier(0);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetShadowEnabled(0);

	if ((craft->workingSubsystems & 4u) == 0) {
		return;
	}

	targetObjIdx = (uint16_t)g_players[g_localPlayer].currentTargetObjectIdx;
	if (targetObjIdx == 0xffffu) {
		return;
	}

	FlightView_ComputeObjectViewPosition(targetObjIdx);
	TRANSFM2_ProjectScreenX(viewX, viewZ);
	TRANSFM2_ProjectScreenY(viewY, viewZ);

	if (g_players[g_localPlayer].padlockActive) {
		int padlockX;
		int padlockY;
		int angle;

		if (g_players[g_localPlayer].lookYawOffset || g_players[g_localPlayer].lookPitchOffset) {
			padlockX = g_reticleCenterX -
					   (int)((double)g_players[g_localPlayer].lookYawOffset * g_hudPadlockYawScreenScale);
			padlockY = g_reticleCenterY -
					   (int)((double)g_players[g_localPlayer].lookPitchOffset * g_hudPadlockPitchScreenScale);
		} else {
			padlockX = g_reticleCenterX;
			padlockY = g_reticleCenterY;
		}

		if (padlockX >= 0 && padlockX <= (int)g_screenWidth && padlockY >= 0 &&
			padlockY <= (int)g_screenHeight) {
			return;
		}

		angle = trig2_arctan(abs(g_hudCenterX - padlockX), abs(g_hudCenterY - padlockY)) & 0xffff;
		quad.screenX = padlockX;
		if (padlockY < 0 || padlockY > (int)g_screenHeight) {
			quad.screenY = padlockY;
		} else {
			quad.screenY = g_screenHeight - padlockY;
		}

		if (padlockX < 0) {
			quad.screenX = HUD_TARGET_ARROW_EDGE_PADDING;
			if (quad.screenY < g_hudCenterY) {
				quad.rotationAngle = (int16_t)-angle;
			} else {
				quad.rotationAngle = (int16_t)(angle + g_hudTargetArrowQ15Scale);
			}
		}
		if (quad.screenX > (int)g_screenWidth) {
			quad.screenX = g_screenWidth - HUD_TARGET_ARROW_EDGE_PADDING;
			if (quad.screenY < g_hudCenterY) {
				quad.rotationAngle = (int16_t)angle;
			} else {
				quad.rotationAngle = (int16_t)(g_hudTargetArrowQ15Scale - angle);
			}
		}
		if (quad.screenY < 0) {
			quad.screenY = g_screenHeight - HUD_TARGET_ARROW_EDGE_PADDING;
			if (quad.screenX < g_reticleCenterX) {
				quad.rotationAngle = (int16_t)(angle + 32760);
			} else {
				quad.rotationAngle = (int16_t)(g_hudTargetArrowQ15Scale - angle);
			}
		}
		if (quad.screenY > (int)g_screenHeight - HUD_TARGET_ARROW_EDGE_PADDING) {
			quad.screenY = HUD_TARGET_ARROW_EDGE_PADDING;
			if (quad.screenX < g_hudCenterX) {
				angle = (uint16_t)(-(int16_t)angle);
			}
			quad.rotationAngle = (int16_t)angle;
		}

		FeDiskIo_SelectTextureFrame(OBJ_HudTextureGroup13000_Sprite000, 1u, HUD_TARGET_ARROW_BASE_SIZE);
		RenderQuad_DrawModelTexture(OBJ_HudTextureGroup13000_Sprite000, &quad,
									HUD_TARGET_ARROW_COLOR_VISIBLE);
		{
			FlightText_SetRenderOffset((int16_t)quad.screenX,
									   (int16_t)(g_screenHeight - (int16_t)quad.screenY));
			FlightText_SetClipRect(0, 0, HUD_TARGET_ARROW_CLIP_SIZE, HUD_TARGET_ARROW_CLIP_SIZE);

			if (quad.screenX == HUD_TARGET_ARROW_EDGE_PADDING) {
				nameX = 12;
				distanceX = 9;
				nameY = -g_flightFontLineHeight;
				distanceY = 0;
			} else if (quad.screenX == (int)g_screenWidth - HUD_TARGET_ARROW_EDGE_PADDING) {
				nameX = -(int)FlightText_MeasureStringWidth(g_hudTargetNameText) - 15;
				distanceX = -35;
				nameY = -g_flightFontLineHeight;
				distanceY = 0;
			} else if (quad.screenY == HUD_TARGET_ARROW_EDGE_PADDING) {
				nameX = -(int)(FlightText_MeasureStringWidth(g_hudTargetNameText) >> 1);
				nameY = -15 - g_flightFontLineHeight;
				distanceX = -12;
				distanceY = -15;
			} else if (quad.screenY == (int)g_screenHeight - HUD_TARGET_ARROW_EDGE_PADDING) {
				nameX = -(int)(FlightText_MeasureStringWidth(g_hudTargetNameText) >> 1);
				nameY = g_flightFontLineHeight + 5;
				distanceX = -12;
				distanceY = 7;
			}
			if (quad.screenY <= 10) {
				nameY += quad.screenY - 10;
				distanceY += quad.screenY - 10;
			}
			if (quad.screenX <= -nameX) {
				nameX = -quad.screenX;
			}
			if (quad.screenX - nameX >= (int)g_screenWidth &&
				(quad.screenY == HUD_TARGET_ARROW_EDGE_PADDING ||
				 quad.screenY == (int)g_screenHeight - HUD_TARGET_ARROW_EDGE_PADDING) &&
				quad.screenX != HUD_TARGET_ARROW_EDGE_PADDING &&
				quad.screenX != (int)g_screenWidth - HUD_TARGET_ARROW_EDGE_PADDING) {
				nameX = g_screenWidth + 2 * nameX - quad.screenX;
			}

			FlightText_SetCursor(nameX, nameY);
			FlightText_DrawString(g_hudTargetNameText);
			FlightText_SetCursor(distanceX, distanceY);
			FlightText_SetFontTier(0);
			FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
			FlightText_SetColor(HUD_TARGET_ARROW_TEXT_VISIBLE);
			FlightText_DrawDecimalNumber(g_hudTargetDistanceWhole, 2u, 1u);
			FlightText_SetCursor(distanceX + 10, distanceY);
			g_flightDrawCharFn('.');
			FlightText_SetCursor(distanceX + 13, distanceY);
			FlightText_DrawDecimalNumber(g_hudTargetDistanceFrac, 2u, 2u);
			FlightText_SetRenderOffset(0, 0);
		}
		return;
	}

	if (viewZ < 0) {
		behindCamera = 1;
		viewZ = -viewZ;
	}

	{
		int projectedX;
		int projectedY;

		projectedX = TRANSFM2_ProjectScreenX(viewX, viewZ);
		projectedY = TRANSFM2_ProjectScreenY(viewY, viewZ);

		if (projectedX >= 0 && projectedX <= (int)g_screenWidth && projectedY >= 0 &&
			projectedY <= (int)g_screenHeight) {
			if (!behindCamera) {
				return;
			}

			quad.screenX = projectedX;
			projectedY = HUD_TARGET_ARROW_EDGE_PADDING;
			if (quad.screenY >= g_reticleCenterY) {
				projectedY = g_screenHeight - HUD_TARGET_ARROW_EDGE_PADDING;
			}
			quad.screenY = projectedY;
			if (projectedY == HUD_TARGET_ARROW_EDGE_PADDING) {
				quad.rotationAngle = g_hudTargetArrowQ15Scale;
			}
			{
				FlightText_SetRenderOffset((int16_t)quad.screenX,
										   (int16_t)(g_screenHeight - (int16_t)quad.screenY));
				FlightText_SetClipRect(0, 0, HUD_TARGET_ARROW_CLIP_SIZE, HUD_TARGET_ARROW_CLIP_SIZE);

				if (quad.screenX == HUD_TARGET_ARROW_EDGE_PADDING) {
					nameX = 12;
					distanceX = 9;
					nameY = -g_flightFontLineHeight;
					distanceY = 0;
				} else if (quad.screenX == (int)g_screenWidth - HUD_TARGET_ARROW_EDGE_PADDING) {
					nameX = -(int)FlightText_MeasureStringWidth(g_hudTargetNameText) - 15;
					distanceX = -35;
					nameY = -g_flightFontLineHeight;
					distanceY = 0;
				} else if (quad.screenY == HUD_TARGET_ARROW_EDGE_PADDING) {
					nameX = -(int)(FlightText_MeasureStringWidth(g_hudTargetNameText) >> 1);
					nameY = -15 - g_flightFontLineHeight;
					distanceX = -12;
					distanceY = -15;
				} else if (quad.screenY == (int)g_screenHeight - HUD_TARGET_ARROW_EDGE_PADDING) {
					nameX = -(int)(FlightText_MeasureStringWidth(g_hudTargetNameText) >> 1);
					nameY = g_flightFontLineHeight + 5;
					distanceX = -12;
					distanceY = 7;
				}
				if (quad.screenY >= (int)g_screenHeight - 10) {
					nameY += quad.screenY - g_screenHeight + 10;
					distanceY += quad.screenY - g_screenHeight + 10;
				}
				if (quad.screenY <= 10) {
					nameY += quad.screenY - 10;
					distanceY += quad.screenY - 10;
				}
				if (quad.screenX <= -nameX) {
					nameX = -quad.screenX;
				}
				if (quad.screenX - nameX >= (int)g_screenWidth &&
					(quad.screenY == HUD_TARGET_ARROW_EDGE_PADDING ||
					 quad.screenY == (int)g_screenHeight - HUD_TARGET_ARROW_EDGE_PADDING) &&
					quad.screenX != HUD_TARGET_ARROW_EDGE_PADDING &&
					quad.screenX != (int)g_screenWidth - HUD_TARGET_ARROW_EDGE_PADDING) {
					nameX = g_screenWidth + 2 * nameX - quad.screenX;
				}

				FlightText_SetCursor(nameX, nameY);
				FlightText_DrawString(g_hudTargetNameText);
				FlightText_SetCursor(distanceX, distanceY);
				FlightText_SetFontTier(0);
				FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
				FlightText_SetColor(HUD_TARGET_ARROW_TEXT_BEHIND);
				FlightText_DrawDecimalNumber(g_hudTargetDistanceWhole, 2u, 1u);
				FlightText_SetCursor(distanceX + 10, distanceY);
				g_flightDrawCharFn('.');
				FlightText_SetCursor(distanceX + 13, distanceY);
				FlightText_DrawDecimalNumber(g_hudTargetDistanceFrac, 2u, 2u);
				FlightText_SetRenderOffset(0, 0);
			}
			FeDiskIo_SelectTextureFrame(OBJ_HudTextureGroup13000_Sprite000, 1u, HUD_TARGET_ARROW_BASE_SIZE);
			RenderQuad_DrawModelTexture(OBJ_HudTextureGroup13000_Sprite000, &quad,
										HUD_TARGET_ARROW_COLOR_BEHIND);
			return;
		}

		{
			int angle;
			int edgeX;
			int edgeY;

			angle = trig2_arctan(abs(g_hudCenterX - projectedX), abs(g_hudCenterY - projectedY)) & 0xffff;
			edgeY = projectedY;
			edgeX = projectedX;
			quad.screenX = edgeX;
			if (edgeY < 0 || edgeY > (int)g_screenHeight) {
				quad.screenY = edgeY;
			} else {
				edgeY = g_screenHeight - edgeY;
				quad.screenY = edgeY;
			}

			if (projectedX < 0) {
				edgeX = HUD_TARGET_ARROW_EDGE_PADDING;
				quad.screenX = HUD_TARGET_ARROW_EDGE_PADDING;
				if (edgeY < g_hudCenterY) {
					quad.rotationAngle = (int16_t)(g_hudTargetArrowQ15Scale - angle);
				} else {
					quad.rotationAngle = (int16_t)angle;
				}
			}
			if (edgeX > (int)g_screenWidth) {
				edgeX = g_screenWidth - HUD_TARGET_ARROW_EDGE_PADDING;
				quad.screenX = g_screenWidth - HUD_TARGET_ARROW_EDGE_PADDING;
				if (edgeY < g_hudCenterY) {
					quad.rotationAngle = (int16_t)(angle + g_hudTargetArrowQ15Scale);
				} else {
					quad.rotationAngle = (int16_t)-angle;
				}
			}
			if (edgeY < 0) {
				edgeY = g_screenHeight - HUD_TARGET_ARROW_EDGE_PADDING;
				quad.screenY = g_screenHeight - HUD_TARGET_ARROW_EDGE_PADDING;
				if (edgeX < g_reticleCenterX) {
					quad.rotationAngle = (int16_t)angle;
				} else {
					quad.rotationAngle = (int16_t)-angle;
				}
			}
			if (edgeY > (int)g_screenHeight) {
				edgeY = HUD_TARGET_ARROW_EDGE_PADDING;
				quad.screenY = HUD_TARGET_ARROW_EDGE_PADDING;
				if (edgeX < g_hudCenterX) {
					quad.rotationAngle = (int16_t)(g_hudTargetArrowQ15Scale - angle);
				} else {
					quad.rotationAngle = (int16_t)(g_hudTargetArrowQ15Scale + angle);
				}
				edgeX = quad.screenX;
			}
			if (edgeX <= HUD_TARGET_ARROW_EDGE_PADDING &&
				edgeY >= (int)g_screenHeight - HUD_TARGET_ARROW_EDGE_PADDING) {
				edgeY = g_screenHeight - HUD_TARGET_ARROW_EDGE_PADDING;
				edgeX = HUD_TARGET_ARROW_EDGE_PADDING;
				quad.screenY = g_screenHeight - HUD_TARGET_ARROW_EDGE_PADDING;
				quad.screenX = HUD_TARGET_ARROW_EDGE_PADDING;
				quad.rotationAngle = (int16_t)angle;
			}
			if (edgeX >= (int)g_screenWidth - HUD_TARGET_ARROW_EDGE_PADDING &&
				edgeY >= (int)g_screenHeight - HUD_TARGET_ARROW_EDGE_PADDING) {
				edgeX = g_screenWidth - HUD_TARGET_ARROW_EDGE_PADDING;
				edgeY = g_screenHeight - HUD_TARGET_ARROW_EDGE_PADDING;
				quad.screenX = g_screenWidth - HUD_TARGET_ARROW_EDGE_PADDING;
				quad.screenY = g_screenHeight - HUD_TARGET_ARROW_EDGE_PADDING;
				quad.rotationAngle = (int16_t)-angle;
			}
			if (edgeX <= HUD_TARGET_ARROW_EDGE_PADDING && edgeY <= HUD_TARGET_ARROW_EDGE_PADDING) {
				edgeY = HUD_TARGET_ARROW_EDGE_PADDING;
				quad.screenX = HUD_TARGET_ARROW_EDGE_PADDING;
				quad.rotationAngle = (int16_t)(g_hudTargetArrowQ15Scale - angle);
				edgeX = HUD_TARGET_ARROW_EDGE_PADDING;
				quad.screenY = HUD_TARGET_ARROW_EDGE_PADDING;
			}
			if (edgeX >= (int)g_screenWidth - HUD_TARGET_ARROW_EDGE_PADDING &&
				edgeY <= HUD_TARGET_ARROW_EDGE_PADDING) {
				quad.screenX = g_screenWidth - HUD_TARGET_ARROW_EDGE_PADDING;
				quad.screenY = HUD_TARGET_ARROW_EDGE_PADDING;
				quad.rotationAngle = (int16_t)(g_hudTargetArrowQ15Scale + angle);
			}

			FeDiskIo_SelectTextureFrame(OBJ_HudTextureGroup13000_Sprite000, 1u, HUD_TARGET_ARROW_BASE_SIZE);
			RenderQuad_DrawModelTexture(OBJ_HudTextureGroup13000_Sprite000, &quad,
										behindCamera ? HUD_TARGET_ARROW_COLOR_BEHIND
													 : HUD_TARGET_ARROW_COLOR_VISIBLE);
			{
				FlightText_SetRenderOffset((int16_t)quad.screenX,
										   (int16_t)(g_screenHeight - (int16_t)quad.screenY));
				FlightText_SetClipRect(0, 0, HUD_TARGET_ARROW_CLIP_SIZE, HUD_TARGET_ARROW_CLIP_SIZE);

				if (quad.screenX == HUD_TARGET_ARROW_EDGE_PADDING) {
					nameX = 12;
					distanceX = 9;
					nameY = -g_flightFontLineHeight;
					distanceY = 0;
				} else if (quad.screenX == (int)g_screenWidth - HUD_TARGET_ARROW_EDGE_PADDING) {
					nameX = -(int)FlightText_MeasureStringWidth(g_hudTargetNameText) - 15;
					distanceX = -35;
					nameY = -g_flightFontLineHeight;
					distanceY = 0;
				} else if (quad.screenY == HUD_TARGET_ARROW_EDGE_PADDING) {
					nameX = -(int)(FlightText_MeasureStringWidth(g_hudTargetNameText) >> 1);
					nameY = -15 - g_flightFontLineHeight;
					distanceX = -12;
					distanceY = -15;
				} else if (quad.screenY == (int)g_screenHeight - HUD_TARGET_ARROW_EDGE_PADDING) {
					nameX = -(int)(FlightText_MeasureStringWidth(g_hudTargetNameText) >> 1);
					nameY = g_flightFontLineHeight + 5;
					distanceX = -12;
					distanceY = 7;
				}
				if (quad.screenY >= (int)g_screenHeight - 10) {
					nameY += quad.screenY - g_screenHeight + 10;
					distanceY += quad.screenY - g_screenHeight + 10;
				}
				if (quad.screenY <= 10) {
					nameY += quad.screenY - 10;
					distanceY += quad.screenY - 10;
				}
				if (quad.screenX <= -nameX) {
					nameX = -quad.screenX;
				}
				if (quad.screenX - nameX >= (int)g_screenWidth &&
					(quad.screenY == HUD_TARGET_ARROW_EDGE_PADDING ||
					 quad.screenY == (int)g_screenHeight - HUD_TARGET_ARROW_EDGE_PADDING) &&
					quad.screenX != HUD_TARGET_ARROW_EDGE_PADDING &&
					quad.screenX != (int)g_screenWidth - HUD_TARGET_ARROW_EDGE_PADDING) {
					nameX = g_screenWidth + 2 * nameX - quad.screenX;
				}

				FlightText_SetCursor(nameX, nameY);
				FlightText_DrawString(g_hudTargetNameText);
				FlightText_SetCursor(distanceX, distanceY);
				FlightText_SetFontTier(0);
				FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
				FlightText_SetColor(behindCamera ? HUD_TARGET_ARROW_TEXT_BEHIND
												 : HUD_TARGET_ARROW_TEXT_VISIBLE);
				FlightText_DrawDecimalNumber(g_hudTargetDistanceWhole, 2u, 1u);
				FlightText_SetCursor(distanceX + 10, distanceY);
				g_flightDrawCharFn('.');
				FlightText_SetCursor(distanceX + 13, distanceY);
				FlightText_DrawDecimalNumber(g_hudTargetDistanceFrac, 2u, 2u);
				FlightText_SetRenderOffset(0, 0);
			}
		}
	}
}

// FUNCTION: XWA 0x46D1D0
void Hud_DrawTargetBoxReadout(int boxX, int boxY, int boxWidth, int boxHeight) {
	int targetNameY;
	int bottomY;
	int upperReadoutY;
	int lowerReadoutY;
	int centerX;
	uint16_t textWidth;

	if (g_players[g_localPlayer].currentTargetObjectIdx == 0xffffu) {
		return;
	}

	FlightText_SetClipRect(0, 0, (uint16_t)g_screenWidth, (uint16_t)g_screenHeight);
	FlightText_SetFontTier(0);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetColor(0x43u);
	FlightText_SetShadowEnabled(0);

	targetNameY = boxY - (uint8_t)g_flightFontLineHeight;
	textWidth = FlightText_MeasureStringWidth(g_hudTargetNameText);
	centerX = boxX + boxWidth / 2;
	FlightText_SetCursor(centerX - (textWidth >> 1), targetNameY);
	FlightText_DrawString(g_hudTargetNameText);

	FlightText_SetColor(0x47u);
	textWidth = FlightText_MeasureStringWidth("100");
	bottomY = boxY + boxHeight;
	FlightText_SetCursor(boxX - textWidth, bottomY - (uint8_t)g_flightFontLineHeight + 2);
	FlightText_DrawDecimalNumber(g_hudTargetHullDisplayPct, 3u, 1u);

	upperReadoutY = boxY - 2;
	FlightText_SetCursor(boxX + boxWidth + 3, upperReadoutY);
	FlightText_DrawDecimalNumber(g_hudTargetSystemDisplayPct, 3u, 1u);

	textWidth = FlightText_MeasureStringWidth("200");
	FlightText_SetCursor(boxX - textWidth, upperReadoutY);
	FlightText_DrawDecimalNumber(g_hudTargetShieldDisplayPct, 3u, 1u);

	lowerReadoutY = bottomY - (uint8_t)g_flightFontLineHeight + 2;
	FlightText_SetCursor(boxX + boxWidth, lowerReadoutY);
	FlightText_DrawDecimalNumber(g_hudTargetDistanceWhole, 2u, 1u);
	FlightText_SetCursor(boxX + boxWidth + 10, lowerReadoutY);
	g_flightDrawCharFn('.');
	FlightText_SetCursor(boxX + boxWidth + 13, lowerReadoutY);
	FlightText_DrawDecimalNumber(g_hudTargetDistanceFrac, 2u, 2u);

	textWidth = FlightText_MeasureStringWidth(g_hudTargetStatusText);
	FlightText_SetCursor(centerX - (textWidth >> 1), bottomY);
	FlightText_DrawString(g_hudTargetStatusText);
	FlightText_SetRenderOffset(0, 0);
}

// FUNCTION: XWA 0x46D3F0
void Hud_DetermineLockStatus(void) {
	CraftData* craft;
	int16_t laserReadyState = 10;
	uint8_t targetToneActive = 0;

	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in DetermineLockStatus()!\n");
		return;
	}

	if (g_players[g_localPlayer].currentTargetObjectIdx == 0xffffu) {
		fsfx_UpdateTargetingTone(0);
		return;
	}

	if (g_players[g_localPlayer].selectedWeaponMode == 0) {
		int laserSlot;

		laserSlot = 0;
		if (g_reticleLaserHardpointCount > 0) {
			do {
				if (g_reticleLaserHardpointIndices[laserSlot] != -1) {
					int linkGroup;

					laserReadyState = 10;
					linkGroup = laserSlot > g_modelDefs[craft->modelDefIndex].laserGroupLastSlot[0];
					if ((int8_t)craft->warheadData[laserSlot].laserCharge > 0) {
						if (g_players[g_localPlayer].selectedWarhead == linkGroup) {
							switch (craft->laserLinkMode[linkGroup]) {
								case 1:
									laserReadyState =
										(int16_t)((craft->laserLinkNextSlot[linkGroup] != laserSlot) + 9);
									break;
								case 2:
									if (craft->laserLinkNextSlot[linkGroup] == laserSlot) {
										laserReadyState = 9;
										break;
									}
									if (g_reticleLaserHardpointCount < 4 ||
										craft->laserLinkNextSlot[linkGroup] + 2 != laserSlot) {
										laserReadyState = 10;
										break;
									}
									/* Fall through. */
								case 3:
								case 4:
									laserReadyState = 9;
									break;
								case 0:
									laserReadyState = 10;
									break;
								default:
									break;
							}
						}
					} else {
						laserReadyState = 10;
					}
				}
			} while (++laserSlot < g_reticleLaserHardpointCount);
		}

		if ((craft->workingSubsystems & 4u) != 0 && laserReadyState != 10) {
			if (collide_targetinrange(g_players[g_localPlayer].objectIndex,
									  g_players[g_localPlayer].currentTargetObjectIdx, laserSlot) != 0) {
				targetToneActive = 1;
			}
		}

		if (targetToneActive) {
			fsfx_UpdateTargetingTone(1);
			return;
		}
	} else if (g_players[g_localPlayer].selectedWeaponMode == 1) {
		if (g_players[g_localPlayer].missileLockState == 2) {
			fsfx_UpdateTargetingTone(2);
			return;
		}
		if (g_players[g_localPlayer].missileLockState == 3) {
			fsfx_UpdateTargetingTone(3);
			return;
		}
	} else {
		return;
	}

	fsfx_UpdateTargetingTone(0);
}

/* The exe has this function and the next one only inside Hud_UpdateHUD. Their
   names come from the error texts "NULL craft data pointer in
   UpdateRadarLeftLabels()!" and "...UpdateRadarRightLabels()!". */
static __inline void Hud_UpdateRadarLeftLabels(void) {
	CraftData* craft;

	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in UpdateRadarLeftLabels()!\n");
		return;
	}
	HUD_PANE_PUSH(XWA_HUD_PANE_LEFT_SUBSYSTEM, 0, 0, (int)(40.0f * g_flightHudScaleFactor),
				  (int)(200.0f * g_flightHudScaleFactor));

	FlightText_SetColor(0x42u);
	FlightText_SetFontTier(0);
	if ((craft->systemFlags & 0x10u) != 0) {
		FlightText_SetCursor(0, 0);
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(g_hudSubsystemLabelLaserX, g_hudSubsystemLabelLaserY);
		} else {
			FlightSw_SetRenderTarget(hudTex16, (uint16_t)g_hudSubsystemLaserLabelSurfaceWidth,
									 (uint16_t)g_hudSubsystemLaserLabelSurfaceHeight,
									 (uint16_t)g_hudSubsystemLaserLabelSurfaceWidth *
										 g_flight16bppBytesPerPixel);
		}
		FlightText_SetClipRect(0, 0, g_hudSubsystemLaserLabelSurfaceWidth,
							   g_hudSubsystemLaserLabelSurfaceHeight);
		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}
		FlightText_DrawString(g_strPanelStrings[PANEL_STRING_HUD_L]);
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(0, 0);
		} else {
			FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
			{
				uint32_t w = g_hudSubsystemLaserLabelSurfaceWidth;
				Blit16ToFlightSurface(hudTex16, g_flightColorEscapeBypassChar, 0, 0,
									  g_hudSubsystemLabelLaserX, g_hudSubsystemLabelLaserY, w,
									  g_hudSubsystemLaserLabelSurfaceHeight, w * g_flight16bppBytesPerPixel);
			}
		}
	}
	if ((craft->systemFlags & 0x1u) != 0) {
		FlightText_SetCursor(0, 0);
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(g_hudSubsystemLabelShieldX, g_hudSubsystemLabelShieldY);
		} else {
			FlightSw_SetRenderTarget(hudTex17, (uint16_t)g_hudSubsystemShieldLabelSurfaceWidth,
									 (uint16_t)g_hudSubsystemShieldLabelSurfaceHeight,
									 (uint16_t)g_hudSubsystemShieldLabelSurfaceWidth *
										 g_flight16bppBytesPerPixel);
		}
		FlightText_SetClipRect(0, 0, g_hudSubsystemShieldLabelSurfaceWidth,
							   g_hudSubsystemShieldLabelSurfaceHeight);
		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}
		FlightText_DrawString(g_strPanelStrings[PANEL_STRING_HUD_S]);
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(0, 0);
		} else {
			FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
			{
				uint32_t w = g_hudSubsystemShieldLabelSurfaceWidth;
				Blit16ToFlightSurface(hudTex17, g_flightColorEscapeBypassChar, 0, 0,
									  g_hudSubsystemLabelShieldX, g_hudSubsystemLabelShieldY, w,
									  g_hudSubsystemShieldLabelSurfaceHeight, w * g_flight16bppBytesPerPixel);
			}
		}
	}
	HUD_PANE_POP();
}

static __inline void Hud_UpdateRadarRightLabels(void) {
	CraftData* craft;

	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in UpdateRadarRightLabels()!\n");
		return;
	}
	HUD_PANE_PUSH(XWA_HUD_PANE_RIGHT_SUBSYSTEM, g_screenWidth - (int)(40.0f * g_flightHudScaleFactor), 0,
				  (int)(40.0f * g_flightHudScaleFactor), (int)(200.0f * g_flightHudScaleFactor));

	FlightText_SetColor(0x42u);
	FlightText_SetFontTier(0);
	if ((craft->systemFlags & 0x40u) != 0) {
		FlightText_SetCursor(0, 0);
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(g_hudSubsystemLabelEngineX, g_hudSubsystemLabelEngineY);
		} else {
			FlightSw_SetRenderTarget(hudTex18, (uint16_t)g_hudSubsystemEngineLabelSurfaceWidth,
									 (uint16_t)g_hudSubsystemEngineLabelSurfaceHeight,
									 (uint16_t)g_hudSubsystemEngineLabelSurfaceWidth *
										 g_flight16bppBytesPerPixel);
		}
		FlightText_SetClipRect(0, 0, g_hudSubsystemEngineLabelSurfaceWidth,
							   g_hudSubsystemEngineLabelSurfaceHeight);
		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}
		FlightText_DrawString(g_strPanelStrings[PANEL_STRING_HUD_E]);
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(0, 0);
		} else {
			FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
			{
				uint32_t w = g_hudSubsystemEngineLabelSurfaceWidth;
				Blit16ToFlightSurface(hudTex18, g_flightColorEscapeBypassChar, 0, 0,
									  g_hudSubsystemLabelEngineX, g_hudSubsystemLabelEngineY, w,
									  g_hudSubsystemEngineLabelSurfaceHeight, w * g_flight16bppBytesPerPixel);
			}
		}
	}
	if ((craft->systemFlags & 0x100u) != 0) {
		FlightText_SetCursor(0, 0);
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(g_hudSubsystemLabelBeamX, g_hudSubsystemLabelBeamY);
		} else {
			FlightSw_SetRenderTarget(hudTex19, (uint16_t)g_hudSubsystemBeamLabelSurfaceWidth,
									 (uint16_t)g_hudSubsystemBeamLabelSurfaceHeight,
									 (uint16_t)g_hudSubsystemBeamLabelSurfaceWidth *
										 g_flight16bppBytesPerPixel);
		}
		FlightText_SetClipRect(0, 0, g_hudSubsystemBeamLabelSurfaceWidth,
							   g_hudSubsystemBeamLabelSurfaceHeight);
		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}
		FlightText_DrawString(g_strPanelStrings[PANEL_STRING_HUD_B]);
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(0, 0);
		} else {
			FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
			{
				uint32_t w = g_hudSubsystemBeamLabelSurfaceWidth;
				Blit16ToFlightSurface(hudTex19, g_flightColorEscapeBypassChar, 0, 0, g_hudSubsystemLabelBeamX,
									  g_hudSubsystemLabelBeamY, w, g_hudSubsystemBeamLabelSurfaceHeight,
									  w * g_flight16bppBytesPerPixel);
			}
		}
	}
	HUD_PANE_POP();
}

// FUNCTION: XWA 0x46D610
int Hud_UpdateHUD(void) {
	int result;

	Hud_UpdateTargetInfoCache();
	if (!g_useHardware3D) {
		FlightSurface_Lock();
		g_drawTarget->pixels = g_surfacePixels;
		g_drawTarget->pitch = g_surfacePitch;
	}

	if (HUD_VISIBLE()) {
		FlightText_SetWordWrap(0);
		FlightText_SetClearLineBackground(0);
		FlightText_SetShadowEnabled(0);

		if (!g_inHangarReady && (g_players[g_localPlayer].regionSessionId || g_flightMissionEndPending)) {
			goto draw_overlays;
		}

		if (!g_players[g_localPlayer].mapCameraState && (!g_filmPlaybackMode || g_filmOverlayActive != 1)) {
			if ((HUD_EXTERIOR_HIDES_HUD() || (g_filmPlaybackMode && g_filmOverlayActive == 1)) &&
				g_hudElementEnabled[3].enabled) {
				Hud_UpdateHUDText();
			}

			if (!HUD_EXTERIOR_HIDES_HUD()) {
				if (!g_players[g_localPlayer].mfd.enabled[0]) {
					if (g_hudElementEnabled[3].enabled) {
						Hud_UpdateHUDText();
					}
					if (g_hudElementEnabled[1].enabled) {
						Hud_UpdateRadarLeftLabels();
						Hud_UpdateShieldPercentLabels();
					}
					if (g_hudElementEnabled[2].enabled) {
						Hud_UpdateRadarRightLabels();
					}
					Hud_UpdateWarheadCnt();
					if (g_useHardware3D && !g_flightConfPowerVr) {
						Hud_DrawHudTargetInsetIfEnabled(g_localPlayer);
					}
					if (!g_hudElementEnabled[0].enabled) {
						goto update_mfd;
					}
					goto update_cmd;
				}

				Hud_UpdateWarheadCnt();
				Hud_UpdateHUDText();
				goto draw_overlays;
			} else {
				if (((g_players[g_localPlayer].mfd.enabled[1] == 1 &&
					  g_players[g_localPlayer].mfd.page[1] == 6) ||
					 (g_players[g_localPlayer].mfd.enabled[2] == 1 &&
					  g_players[g_localPlayer].mfd.page[2] == 6)) &&
					g_players[g_localPlayer].mfd.menuRow == 30) {
					if (g_players[g_localPlayer].mfd.page[1] == 6) {
						Mfd_DrawCommandMenuPage(1, g_hudMfdLeftTexPixels);
					} else {
						Mfd_DrawCommandMenuPage(2, g_hudMfdRightTexPixels);
					}
				}
				goto draw_overlays;
			}
		}

		Hud_UpdateTargetInfoCache();
		Hud_DrawHudTargetInsetIfEnabled(g_localPlayer);
		if ((g_filmPlaybackMode && g_filmOverlayActive == 1) || !g_hudElementEnabled[0].enabled) {
			goto update_mfd;
		}
	update_cmd:
		Hud_UpdateCMDText();
	update_mfd:
		Hud_UpdateMfdPages();

	draw_overlays:
		if (!g_useHardware3D) {
			if (!HUD_EXTERIOR_HIDES_HUD() && !g_inHangarReady && !g_players[g_localPlayer].mapCameraState) {
				Hud_DrawReticle2D();
				Hud_UpdateThreatIndicators();
				if (!g_players[g_localPlayer].mfd.enabled[0] && g_hudElementEnabled[0].enabled) {
					Hud_DrawLaserCharge2D();
				}
			}
			if (g_players[g_localPlayer].hyperspacePhase == PLAYER_HYPERSPACE_PHASE_NONE &&
				!g_players[g_localPlayer].mapCameraState &&
				(!g_filmPlaybackMode || g_filmOverlayActive != 1)) {
				goto draw_offscreen;
			}
		}
		goto finish;
	}

	if (!g_useHardware3D && (!g_filmPlaybackMode || g_filmOverlayActive != 1) && HUD_EXTERIOR_HIDES_HUD()) {
	draw_offscreen:
		Hud_DrawOffscreenTargetIndicator2D();
	}

finish:
	Hud_DrawNetworkStatusIndicators();
	Hud_DrawFilmRecordingIndicator();
	if (g_filmPlaybackMode && g_filmOverlayMfdVisible) {
		Hud_DrawFilmOverlayMfdTitles();
		Mfd_DrawFilmLeftStatusPage();
		Mfd_DrawFilmRightOptionsPage();
	}

	result = g_useHardware3D;
	if (!g_useHardware3D) {
		return FlightSurface_Unlock();
	}
	return result;
}

// FUNCTION: XWA 0x46DE50
extern __inline CraftData* Hud_GetCraftPointer(void) {
	int objectIndex;
	MobileObject* mobj;

	objectIndex = g_players[g_localPlayer].objectIndex;
	if (objectIndex != 0xffff) {
		mobj = g_objectTable[objectIndex].mobj;
		if (mobj && mobj->pCraft) {
			return mobj->pCraft;
		}
	}

	OutputDebugStringA("GetCraftPointer() returned NULL in HUD.c\n");
	return NULL;
}

// FUNCTION: XWA 0x46DEA0
void Hud_DrawLaserCharge2D(void) {
	enum { HUD_LASER_CHARGE_SPRITE = 2300, HUD_LASER_CHARGE_TRIPLE_SPRITE = 2500 };
	CraftData* craft;
	int order[10];
	uint16_t hardpointCount;
	uint16_t slot;
	int ionOffsetY;
	int leftX;
	int centerX;
	int rightX;
	int upperY;
	int lowerY;
	int firstIon;
	int swap;
	int16_t drawX;
	int16_t drawY;
	int i;
	int j;

	ionOffsetY = 0;
	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in DrawLaserCharge3D()!\n");
		return;
	}

	for (i = 0; i < 10; ++i) {
		order[i] = i;
	}

	if ((craft->installedHudFeatureMask & 2) && (craft->installedHudFeatureMask & 4)) {
		if (!g_hudLaserChargeDisplayDrawn) {
			g_hudLaserBankCount = 0;
			g_hudIonBankCount = 0;
			for (i = 0; i < XWA_CRAFT_WEAPON_SLOT_COUNT; ++i) {
				memset(&g_hudLaserChargeQuads[i], 0, sizeof(g_hudLaserChargeQuads[i]));
				g_hudLaserChargeQuads[i].screenX = 0;
				g_hudLaserChargeQuads[i].screenY = 0;
				g_hudLaserChargeQuads[i].depthZ = 1;
				g_hudLaserChargeQuads[i].rotationAngle = 0;
				g_hudLaserChargeQuads[i].screenSize = 256;
			}
			for (i = 0; i < XWA_CRAFT_WEAPON_SLOT_COUNT; ++i) {
				memset(&g_hudIonChargeQuads[i], 0, sizeof(g_hudIonChargeQuads[i]));
				g_hudIonChargeQuads[i].screenX = 0;
				g_hudIonChargeQuads[i].screenY = 0;
				g_hudIonChargeQuads[i].depthZ = 1;
				g_hudIonChargeQuads[i].rotationAngle = 0;
				g_hudIonChargeQuads[i].screenSize = 256;
			}

			hardpointCount = g_reticleLaserHardpointCount;
			for (slot = 0; slot < hardpointCount; ++slot) {
				if (craft->warheadData[slot].weaponType == 1) {
					++g_hudLaserBankCount;
				} else if (craft->warheadData[slot].weaponType == 2) {
					++g_hudIonBankCount;
				}
			}
			if (g_hudLaserBankCount > 6 || g_hudIonBankCount > 4) {
				OutputDebugStringA("Craft has more than MAX laser hardpoints in DrawLaserCharge2D()!\n");
				return;
			}

			if (g_hudLaserBankCount != 0) {
				if (g_hudLaserBankCount == 1) {
					centerX = g_hudCenterX;
					Hud_SetupResourceData(10000, HUD_LASER_CHARGE_SPRITE);
					g_hudLaserChargeQuads[1].screenX = centerX;
					g_hudLaserChargeQuads[1].screenY = g_screenHeight - 126;
					drawX = centerX - (g_curImageWidth >> 1);
					drawY = g_screenHeight - 126 - (g_curImageHeight >> 1);
					Hud_DrawImageToDIB(drawX, drawY);
					Hud_DrawEnergyBar2D(g_hudEnergyBankLaserSelector, g_hudLaserBankCount);
					ionOffsetY = 0;
				} else if (g_hudLaserBankCount == 2) {
					leftX = g_hudCenterX - 36;
					rightX = g_hudCenterX + 38;
					upperY = g_screenHeight - 126;
					if (g_reticleLaserAimPoints[0].x < g_reticleLaserAimPoints[1].x) {
						Hud_SetupResourceData(10000, HUD_LASER_CHARGE_SPRITE);
						g_hudLaserChargeQuads[1].screenX = leftX;
						g_hudLaserChargeQuads[1].screenY = upperY;
						drawX = leftX - (g_curImageWidth >> 1);
						drawY = upperY - (g_curImageHeight >> 1);
						Hud_DrawImageToDIB(drawX, drawY);
						Hud_SetupResourceData(10000, HUD_LASER_CHARGE_SPRITE);
						g_hudLaserChargeQuads[2].screenX = rightX;
						g_hudLaserChargeQuads[2].screenY = upperY;
						drawX = rightX - (g_curImageWidth >> 1);
						drawY = upperY - (g_curImageHeight >> 1);
						Hud_DrawImageToDIB(drawX, drawY);
					} else {
						Hud_SetupResourceData(10000, HUD_LASER_CHARGE_SPRITE);
						g_hudLaserChargeQuads[1].screenX = rightX;
						g_hudLaserChargeQuads[1].screenY = upperY;
						Hud_DrawImageToDIB(rightX, upperY);
						Hud_SetupResourceData(10000, HUD_LASER_CHARGE_SPRITE);
						g_hudLaserChargeQuads[2].screenX = leftX;
						g_hudLaserChargeQuads[2].screenY = upperY;
						Hud_DrawImageToDIB(leftX, upperY);
					}
					Hud_DrawEnergyBar2D(g_hudEnergyBankLaserSelector, g_hudLaserBankCount);
					ionOffsetY = 0;
				} else if (g_hudLaserBankCount == 3) {
					leftX = g_hudCenterX - 49;
					centerX = g_hudCenterX + 1;
					rightX = g_hudCenterX + 50;
					upperY = g_screenHeight - 126;
					for (i = 2; i >= 0; --i) {
						for (j = 0; j < i; ++j) {
							if (g_reticleLaserAimPoints[order[j]].x >
								g_reticleLaserAimPoints[order[j + 1]].x) {
								swap = order[j];
								order[j] = order[j + 1];
								order[j + 1] = swap;
							}
						}
					}
					Hud_SetupResourceData(10000, HUD_LASER_CHARGE_TRIPLE_SPRITE);
					g_hudLaserChargeQuads[order[0] + 1].screenX = leftX;
					g_hudLaserChargeQuads[order[0] + 1].screenY = upperY;
					drawX = leftX - (g_curImageWidth >> 1);
					drawY = upperY - (g_curImageHeight >> 1);
					Hud_DrawImageToDIB(drawX, drawY);
					Hud_SetupResourceData(10000, HUD_LASER_CHARGE_TRIPLE_SPRITE);
					g_hudLaserChargeQuads[order[1] + 1].screenX = centerX;
					g_hudLaserChargeQuads[order[1] + 1].screenY = upperY;
					drawX = centerX - (g_curImageWidth >> 1);
					drawY = upperY - (g_curImageHeight >> 1);
					Hud_DrawImageToDIB(drawX, drawY);
					Hud_SetupResourceData(10000, HUD_LASER_CHARGE_TRIPLE_SPRITE);
					g_hudLaserChargeQuads[order[2] + 1].screenX = rightX;
					g_hudLaserChargeQuads[order[2] + 1].screenY = upperY;
					drawX = rightX - (g_curImageWidth >> 1);
					drawY = upperY - (g_curImageHeight >> 1);
					Hud_DrawImageToDIB(drawX, drawY);
					Hud_DrawEnergyBar2D(g_hudEnergyBankLaserSelector, g_hudLaserBankCount);
					ionOffsetY = 0;
				} else if (g_hudLaserBankCount == 4) {
					leftX = g_hudCenterX - 36;
					rightX = g_hudCenterX + 38;
					upperY = g_screenHeight - 133;
					lowerY = g_screenHeight - 126;
					for (i = 3; i >= 0; --i) {
						for (j = 0; j < i; ++j) {
							if (g_reticleLaserAimPoints[order[j]].y >
								g_reticleLaserAimPoints[order[j + 1]].y) {
								swap = order[j];
								order[j] = order[j + 1];
								order[j + 1] = swap;
							}
						}
					}
					j = 0;
					for (i = 0; i < 2; ++i) {
						if (g_reticleLaserAimPoints[order[j]].x > g_reticleLaserAimPoints[order[j + 1]].x) {
							swap = order[j];
							order[j] = order[j + 1];
							order[j + 1] = swap;
						}
						j = 2;
					}
					Hud_SetupResourceData(10000, HUD_LASER_CHARGE_SPRITE);
					g_hudLaserChargeQuads[order[0] + 1].screenX = leftX;
					g_hudLaserChargeQuads[order[0] + 1].screenY = upperY;
					drawX = leftX - (g_curImageWidth >> 1);
					drawY = upperY - (g_curImageHeight >> 1);
					Hud_DrawImageToDIB(drawX, drawY);
					Hud_SetupResourceData(10000, HUD_LASER_CHARGE_SPRITE);
					g_hudLaserChargeQuads[order[1] + 1].screenX = rightX;
					g_hudLaserChargeQuads[order[1] + 1].screenY = upperY;
					drawX = rightX - (g_curImageWidth >> 1);
					drawY = upperY - (g_curImageHeight >> 1);
					Hud_DrawImageToDIB(drawX, drawY);
					Hud_SetupResourceData(10000, HUD_LASER_CHARGE_SPRITE);
					g_hudLaserChargeQuads[order[2] + 1].screenX = leftX;
					g_hudLaserChargeQuads[order[2] + 1].screenY = lowerY;
					drawX = leftX - (g_curImageWidth >> 1);
					drawY = lowerY - (g_curImageHeight >> 1);
					Hud_DrawImageToDIB(drawX, drawY);
					Hud_SetupResourceData(10000, HUD_LASER_CHARGE_SPRITE);
					g_hudLaserChargeQuads[order[3] + 1].screenX = rightX;
					g_hudLaserChargeQuads[order[3] + 1].screenY = lowerY;
					drawX = rightX - (g_curImageWidth >> 1);
					drawY = lowerY - (g_curImageHeight >> 1);
					Hud_DrawImageToDIB(drawX, drawY);
					Hud_DrawEnergyBar2D(g_hudEnergyBankLaserSelector, g_hudLaserBankCount);
					ionOffsetY = 7;
				} else {
					return;
				}
			}

			if (g_hudIonBankCount != 0) {
				if (g_hudIonBankCount == 1) {
					centerX = g_hudCenterX;
					upperY = ionOffsetY + g_screenHeight - 133;
					Hud_SetupResourceData(10000, HUD_LASER_CHARGE_SPRITE);
					g_hudIonChargeQuads[1].screenX = centerX;
					g_hudIonChargeQuads[1].screenY = upperY;
					drawX = centerX - (g_curImageWidth >> 1);
					drawY = upperY - (g_curImageHeight >> 1);
					Hud_DrawImageToDIB(drawX, drawY);
					Hud_DrawEnergyBar2D(g_hudEnergyBankIonSelector, g_hudIonBankCount);
				} else if (g_hudIonBankCount == 2) {
					leftX = g_hudCenterX - 36;
					rightX = g_hudCenterX + 38;
					upperY = ionOffsetY + g_screenHeight - 133;
					if (g_reticleLaserAimPoints[hardpointCount - 2].x <
						g_reticleLaserAimPoints[hardpointCount - 1].x) {
						Hud_SetupResourceData(10000, HUD_LASER_CHARGE_SPRITE);
						g_hudIonChargeQuads[1].screenX = leftX;
						g_hudIonChargeQuads[1].screenY = upperY;
						drawX = leftX - (g_curImageWidth >> 1);
						drawY = upperY - (g_curImageHeight >> 1);
						Hud_DrawImageToDIB(drawX, drawY);
						Hud_SetupResourceData(10000, HUD_LASER_CHARGE_SPRITE);
						g_hudIonChargeQuads[2].screenX = rightX;
						g_hudIonChargeQuads[2].screenY = upperY;
						drawX = rightX - (g_curImageWidth >> 1);
						drawY = upperY - (g_curImageHeight >> 1);
						Hud_DrawImageToDIB(drawX, drawY);
					} else {
						Hud_SetupResourceData(10000, HUD_LASER_CHARGE_SPRITE);
						g_hudIonChargeQuads[1].screenX = rightX;
						g_hudIonChargeQuads[1].screenY = upperY;
						drawX = rightX - (g_curImageWidth >> 1);
						drawY = upperY - (g_curImageHeight >> 1);
						Hud_DrawImageToDIB(drawX, drawY);
						Hud_SetupResourceData(10000, HUD_LASER_CHARGE_SPRITE);
						g_hudIonChargeQuads[2].screenX = leftX;
						g_hudIonChargeQuads[2].screenY = upperY;
						drawX = leftX - (g_curImageWidth >> 1);
						drawY = upperY - (g_curImageHeight >> 1);
						Hud_DrawImageToDIB(drawX, drawY);
					}
					Hud_DrawEnergyBar2D(g_hudEnergyBankIonSelector, g_hudIonBankCount);
				} else if (g_hudIonBankCount == 3) {
					leftX = g_hudCenterX - 49;
					centerX = g_hudCenterX + 1;
					rightX = g_hudCenterX + 50;
					upperY = ionOffsetY + g_screenHeight - 133;
					for (i = g_hudLaserBankCount; i < hardpointCount - 1; ++i) {
						for (j = i + 1; j < hardpointCount; ++j) {
							if (g_reticleLaserAimPoints[order[j]].x < g_reticleLaserAimPoints[order[i]].x) {
								swap = order[j];
								order[j] = order[i];
								order[i] = swap;
							}
						}
					}
					Hud_SetupResourceData(10000, HUD_LASER_CHARGE_TRIPLE_SPRITE);
					g_hudIonChargeQuads[order[g_hudLaserBankCount] - g_hudLaserBankCount + 1].screenX = leftX;
					g_hudIonChargeQuads[order[g_hudLaserBankCount] - g_hudLaserBankCount + 1].screenY =
						upperY;
					drawX = leftX - g_curImageWidth;
					drawY = upperY - g_curImageHeight;
					Hud_DrawImageToDIB(drawX, drawY);
					Hud_SetupResourceData(10000, HUD_LASER_CHARGE_TRIPLE_SPRITE);
					g_hudIonChargeQuads[order[g_hudLaserBankCount + 1] - g_hudLaserBankCount + 1].screenX =
						centerX;
					g_hudIonChargeQuads[order[g_hudLaserBankCount + 1] - g_hudLaserBankCount + 1].screenY =
						upperY;
					drawX = centerX - g_curImageWidth;
					drawY = upperY - g_curImageHeight;
					Hud_DrawImageToDIB(drawX, drawY);
					Hud_SetupResourceData(10000, HUD_LASER_CHARGE_TRIPLE_SPRITE);
					g_hudIonChargeQuads[order[g_hudLaserBankCount + 2] - g_hudLaserBankCount + 1].screenX =
						rightX;
					g_hudIonChargeQuads[order[g_hudLaserBankCount + 2] - g_hudLaserBankCount + 1].screenY =
						upperY;
					drawX = rightX - g_curImageWidth;
					drawY = upperY - g_curImageHeight;
					Hud_DrawImageToDIB(drawX, drawY);
					Hud_DrawEnergyBar2D(g_hudEnergyBankIonSelector, g_hudIonBankCount);
				} else {
					leftX = g_hudCenterX - 36;
					rightX = g_hudCenterX + 38;
					upperY = ionOffsetY + g_screenHeight - 140;
					lowerY = ionOffsetY + g_screenHeight - 133;
					firstIon = hardpointCount - g_hudIonBankCount;
					for (i = hardpointCount - 1; i >= firstIon; --i) {
						for (j = firstIon; j < i; ++j) {
							if (g_reticleLaserAimPoints[order[j]].y >
								g_reticleLaserAimPoints[order[j + 1]].y) {
								swap = order[j];
								order[j] = order[j + 1];
								order[j + 1] = swap;
							}
						}
					}
					j = firstIon;
					for (i = 0; i < 2; ++i) {
						if (g_reticleLaserAimPoints[order[j]].x > g_reticleLaserAimPoints[order[j + 1]].x) {
							swap = order[j];
							order[j] = order[j + 1];
							order[j + 1] = swap;
						}
						j += 2;
					}
					/* The original reads the order one entry too far for a craft with four ion cannons. */
					Hud_SetupResourceData(10000, HUD_LASER_CHARGE_SPRITE);
					g_hudIonChargeQuads[order[hardpointCount - 3] - g_hudIonBankCount].screenX = leftX;
					g_hudIonChargeQuads[order[hardpointCount - 3] - g_hudIonBankCount].screenY = upperY;
					drawX = leftX - (g_curImageWidth >> 1);
					drawY = upperY - (g_curImageHeight >> 1);
					Hud_DrawImageToDIB(drawX, drawY);
					Hud_SetupResourceData(10000, HUD_LASER_CHARGE_SPRITE);
					g_hudIonChargeQuads[order[hardpointCount - 2] - g_hudIonBankCount].screenX = rightX;
					g_hudIonChargeQuads[order[hardpointCount - 2] - g_hudIonBankCount].screenY = upperY;
					drawX = rightX - (g_curImageWidth >> 1);
					drawY = upperY - (g_curImageHeight >> 1);
					Hud_DrawImageToDIB(drawX, drawY);
					Hud_SetupResourceData(10000, HUD_LASER_CHARGE_SPRITE);
					g_hudIonChargeQuads[order[hardpointCount - 1] - g_hudIonBankCount].screenX = leftX;
					g_hudIonChargeQuads[order[hardpointCount - 1] - g_hudIonBankCount].screenY = lowerY;
					drawX = leftX - (g_curImageWidth >> 1);
					drawY = lowerY - (g_curImageHeight >> 1);
					Hud_DrawImageToDIB(drawX, drawY);
					Hud_SetupResourceData(10000, HUD_LASER_CHARGE_SPRITE);
					g_hudIonChargeQuads[order[hardpointCount] - g_hudIonBankCount].screenX = rightX;
					g_hudIonChargeQuads[order[hardpointCount] - g_hudIonBankCount].screenY = lowerY;
					drawX = rightX - (g_curImageWidth >> 1);
					drawY = lowerY - (g_curImageHeight >> 1);
					Hud_DrawImageToDIB(drawX, drawY);
					Hud_DrawEnergyBar2D(g_hudEnergyBankIonSelector, g_hudIonBankCount);
				}
			}
			g_hudLaserChargeDisplayDrawn = 1;
		} else {
			if (g_hudLaserBankCount != 0) {
				Hud_SetupResourceData(10000, g_hudLaserBankCount == 3 ? HUD_LASER_CHARGE_TRIPLE_SPRITE
																	  : HUD_LASER_CHARGE_SPRITE);
				for (i = 1; i <= g_hudLaserBankCount; ++i) {
					Hud_DrawImageToDIB(g_hudLaserChargeQuads[i].screenX - (g_curImageWidth >> 1),
									   g_hudLaserChargeQuads[i].screenY - (g_curImageHeight >> 1));
				}
				Hud_DrawEnergyBar2D(g_hudEnergyBankLaserSelector, g_hudLaserBankCount);
			}
			if (g_hudIonBankCount != 0) {
				Hud_SetupResourceData(10000, g_hudIonBankCount == 3 ? HUD_LASER_CHARGE_TRIPLE_SPRITE
																	: HUD_LASER_CHARGE_SPRITE);
				for (i = 1; i <= g_hudIonBankCount; ++i) {
					Hud_DrawImageToDIB(g_hudIonChargeQuads[i].screenX - (g_curImageWidth >> 1),
									   g_hudIonChargeQuads[i].screenY - (g_curImageHeight >> 1));
				}
				Hud_DrawEnergyBar2D(g_hudEnergyBankIonSelector, g_hudIonBankCount);
			}
		}
	}
}

// FUNCTION: XWA 0x4700A0
void Hud_DrawEnergyBar2D(int isIonBank, int bankWeaponCount) {
	enum {
		HUD_ENERGY_BAR_REBEL_LASER_SPRITE = 12700,
		HUD_ENERGY_BAR_IMPERIAL_LASER_SPRITE = 12500,
		HUD_ENERGY_BAR_ION_SPRITE = 12900
	};
	FlightTexQuad chargeQuads[XWA_CRAFT_WEAPON_SLOT_COUNT];
	CraftData* craft;
	uint16_t startWeapon;
	uint16_t endWeapon;
	uint16_t weaponSlot;
	uint16_t hardpointCount;
	uint16_t displayCharge;
	int16_t charge;
	int16_t drawX;
	int16_t drawY;
	int spriteBase;
	int chargeSpriteOffset;
	int segmentStepX;
	int firstSegmentBackstepX;
	int bankSlot;
	uint32_t filledSegments;
	uint32_t emptySegments;
	uint32_t segment;
	int i;

	drawX = 0;
	drawY = 0;
	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in DrawEnergyBar2D()!\n");
		return;
	}

	for (i = 0; i < XWA_CRAFT_WEAPON_SLOT_COUNT; ++i) {
		memset(&chargeQuads[i], 0, sizeof(chargeQuads[i]));
		chargeQuads[i].screenX = 0;
		chargeQuads[i].screenY = 0;
		chargeQuads[i].depthZ = 1;
		chargeQuads[i].rotationAngle = 0;
		chargeQuads[i].screenSize = 256;
	}

	hardpointCount = craft->laserSlotCount;
	if (isIonBank == g_hudEnergyBankLaserSelector) {
		memcpy(chargeQuads, g_hudLaserChargeQuads, sizeof(chargeQuads));
		startWeapon = 0;
		endWeapon = bankWeaponCount;
		spriteBase = craft->laserProjectileTypeId[0] == OBJ_LaserRebel ? HUD_ENERGY_BAR_REBEL_LASER_SPRITE
																	   : HUD_ENERGY_BAR_IMPERIAL_LASER_SPRITE;
	} else {
		memcpy(chargeQuads, g_hudIonChargeQuads, sizeof(chargeQuads));
		startWeapon = hardpointCount - bankWeaponCount;
		endWeapon = hardpointCount;
		spriteBase = HUD_ENERGY_BAR_ION_SPRITE;
	}

	if (bankWeaponCount == 3) {
		segmentStepX = 7;
		firstSegmentBackstepX = 17;
	} else {
		segmentStepX = 10;
		firstSegmentBackstepX = 24;
	}

	bankSlot = 1;
	for (weaponSlot = startWeapon; weaponSlot < endWeapon; ++weaponSlot) {
		emptySegments = 0;
		charge = craft->warheadData[weaponSlot].laserCharge;
		if ((craft->activeHudFeatureMask & 2) && (craft->activeHudFeatureMask & 4) && charge > 0 &&
			(craft->workingSubsystems & 0x10)) {
			++charge;
			displayCharge = charge;
			if (charge <= 64) {
				chargeSpriteOffset = g_hudEnergyBarLowChargeSpriteOffset;
			} else {
				chargeSpriteOffset = g_hudEnergyBarHighChargeSpriteOffset;
				displayCharge = charge - 64;
			}

			filledSegments = displayCharge / 10;
			if (filledSegments == 0 && (charge < 10 || charge > 64)) {
				filledSegments = 1;
			}
			if (filledSegments > g_hudEnergyBarMaxSegments) {
				filledSegments = g_hudEnergyBarMaxSegments;
			}
			if (charge > 64) {
				emptySegments = g_hudEnergyBarMaxSegments - filledSegments;
			}

			for (segment = 1; segment <= filledSegments; ++segment) {
				if (bankWeaponCount == 3) {
					Hud_SetupResourceData(10000, spriteBase + chargeSpriteOffset +
													 g_hudEnergyBarTripleBankSpriteOffset);
				} else {
					Hud_SetupResourceData(10000, spriteBase + chargeSpriteOffset);
				}
				if (segment == 1) {
					drawX = chargeQuads[bankSlot].screenX - (g_curImageWidth >> 1) - firstSegmentBackstepX;
					drawY = chargeQuads[bankSlot].screenY - (g_curImageHeight >> 1);
				} else {
					drawX += segmentStepX;
				}
				Hud_DrawImageToDIB(drawX, drawY);
			}

			for (segment = emptySegments; segment >= 1; --segment) {
				drawX += segmentStepX;
				if (bankWeaponCount == 3) {
					Hud_SetupResourceData(10000, spriteBase + g_hudEnergyBarLowChargeSpriteOffset +
													 g_hudEnergyBarTripleBankSpriteOffset);
				} else {
					Hud_SetupResourceData(10000, spriteBase + g_hudEnergyBarLowChargeSpriteOffset);
				}
				Hud_DrawImageToDIB(drawX, drawY);
			}
		}
		++bankSlot;
	}
}

// FUNCTION: XWA 0x470860
void Hud_DrawReticle2D(void) {
	enum {
		HUD_RETICLE_LASER_FRAME = 5,
		HUD_RETICLE_HIT_FRAME = 6,
		HUD_RETICLE_WARHEAD_SPRITE = 700,
		HUD_RETICLE_LOCKING_SPRITE = 13700,
		HUD_RETICLE_LOCKED_SPRITE = 13800
	};
	CraftData* craft;
	uint16_t objectType;
	uint16_t reticleFrame;
	uint8_t inRange;
	int16_t laserReadyState;
	int drawX;
	int drawY;
	int laserSlot;
	int linkGroup;

	g_reticleDrawX = g_reticleCenterX;
	g_reticleDrawY = g_reticleCenterY;
	reticleFrame = HUD_RETICLE_LASER_FRAME;
	inRange = 0;

	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in DrawReticle2D()!\n");
		return;
	}

	objectType = g_objectTable[g_players[g_localPlayer].objectIndex].objectType;
	if (objectType == OBJ_None) {
		return;
	}
	if (GetModelDefIndexFromType(objectType) == (ModelDefIndex)0xffff) {
		return;
	}
	if (GetModelDefIndexFromType(OBJ_MissileBoat) == (ModelDefIndex)0xffff) {
		return;
	}

	if (abs(g_players[g_localPlayer].lookYawOffset / 182) >= 45 ||
		abs(g_players[g_localPlayer].lookPitchOffset / 182) >= 45) {
		return;
	}

	if (g_players[g_localPlayer].lookYawOffset || g_players[g_localPlayer].lookPitchOffset) {
		int worldZ;

		pai_RotateLocalVectorToWorldScratch(&g_objectTable[g_players[g_localPlayer].objectIndex], 0, 0,
											1000000);
		g_camRelWorldX = g_objectTable[g_players[g_localPlayer].objectIndex].world_x + g_rotatedX;
		g_camRelWorldY = g_objectTable[g_players[g_localPlayer].objectIndex].world_y + g_rotatedY;
		worldZ = g_objectTable[g_players[g_localPlayer].objectIndex].world_z + g_rotatedZ;
		g_camRelWorldX -= g_players[g_localPlayer].viewState.savedTargetX;
		g_camRelWorldY -= g_players[g_localPlayer].viewState.savedTargetY;
		g_camRelWorldZ = worldZ - g_players[g_localPlayer].viewState.savedTargetZ;
		viewX = TRANSFM2_CamMatDotRow0(g_camRelWorldX, g_camRelWorldY, g_camRelWorldZ);
		viewY = TRANSFM2_CamMatDotRow1(g_camRelWorldX, g_camRelWorldY, g_camRelWorldZ);
		viewZ = TRANSFM2_CamMatDotRow2(g_camRelWorldX, g_camRelWorldY, g_camRelWorldZ);
		g_reticleDrawX = TRANSFM2_ProjectScreenX(viewX, viewZ);
		g_reticleDrawY = TRANSFM2_ProjectScreenY(viewY, viewZ);
	}

	if (g_players[g_localPlayer].selectedWeaponMode == 0) {
		for (laserSlot = 0; laserSlot < g_reticleLaserHardpointCount; ++laserSlot) {
			if (g_reticleLaserHardpointIndices[laserSlot] != -1) {
				laserReadyState = 10;
				linkGroup = laserSlot > g_modelDefs[craft->modelDefIndex].laserGroupLastSlot[0];
				if (craft->warheadData[laserSlot].laserCharge <= 0) {
					laserReadyState = 10;
				} else if (g_players[g_localPlayer].selectedWeaponMode == 0 &&
						   g_players[g_localPlayer].selectedWarhead == linkGroup) {
					switch (craft->laserLinkMode[linkGroup]) {
						case 1:
							laserReadyState = (craft->laserLinkNextSlot[linkGroup] != laserSlot) + 9;
							break;
						case 2:
							if (craft->laserLinkNextSlot[linkGroup] == laserSlot) {
								laserReadyState = 9;
							} else if (g_reticleLaserHardpointCount >= 4 &&
									   craft->laserLinkNextSlot[linkGroup] + 2 == laserSlot) {
								laserReadyState = 9;
							} else {
								laserReadyState = 10;
							}
							break;
						case 3:
						case 4:
							laserReadyState = 9;
							break;
						case 0:
							laserReadyState = 10;
							break;
					}
				}

				Hud_SetupResourceData(10000, laserReadyState * 100);
				drawX = (int16_t)(g_reticleDrawX + g_reticleLaserAimPoints[laserSlot].x -
								  (g_curImageWidth >> 1) - g_reticleCenterX);
				drawY = (int16_t)(g_reticleDrawY + g_reticleLaserAimPoints[laserSlot].y -
								  (g_curImageHeight >> 1) - g_reticleCenterY);
				if (g_players[g_localPlayer].currentSeatIdx == 0) {
					Hud_DrawImageToDIB(drawX, drawY);
				}

				if ((craft->workingSubsystems & 4) && laserReadyState != 10 &&
					g_players[g_localPlayer].currentTargetObjectIdx != 0xffff &&
					collide_targetinrange(g_players[g_localPlayer].objectIndex,
										  g_players[g_localPlayer].currentTargetObjectIdx, laserSlot)) {
					reticleFrame = HUD_RETICLE_HIT_FRAME;
					inRange = 1;
				}
			}
		}

		if (inRange) {
			fsfx_UpdateTargetingTone(1);
		} else {
			fsfx_UpdateTargetingTone(0);
		}
	}

	Hud_SetupResourceData(10000, reticleFrame * 100);
	drawX = (int16_t)(g_reticleCenterX - (g_curImageWidth >> 1));
	drawY = (int16_t)(g_reticleCenterY - (g_curImageHeight >> 1));
	if (g_players[g_localPlayer].lookYawOffset || g_players[g_localPlayer].lookPitchOffset) {
		drawX += g_reticleDrawX - g_reticleCenterX;
		drawY += g_reticleDrawY - g_reticleCenterY;
	}

	if (g_players[g_localPlayer].selectedWeaponMode == 0) {
		Hud_DrawImageToDIB(drawX, drawY);
	} else if (g_players[g_localPlayer].selectedWeaponMode == 1) {
		Hud_SetupResourceData(10000, HUD_RETICLE_WARHEAD_SPRITE);
		Hud_DrawImageToDIB(drawX, drawY);
		if (g_players[g_localPlayer].currentTargetObjectIdx != 0xffff) {
			if (g_players[g_localPlayer].missileLockState == 2) {
				Hud_SetupResourceData(10000, HUD_RETICLE_LOCKING_SPRITE);
				drawX = (int16_t)(g_reticleCenterX - (g_curImageWidth >> 1));
				drawY = (int16_t)(g_reticleCenterY - (g_curImageHeight >> 1));
				if (g_players[g_localPlayer].lookYawOffset || g_players[g_localPlayer].lookPitchOffset) {
					drawX += g_reticleDrawX - g_reticleCenterX;
					drawY += g_reticleDrawY - g_reticleCenterY;
				}
				Hud_DrawImageToDIB(drawX, drawY);
				fsfx_UpdateTargetingTone(2);
			} else if (g_players[g_localPlayer].missileLockState == 3) {
				Hud_SetupResourceData(10000, HUD_RETICLE_LOCKED_SPRITE);
				drawX = (int16_t)(g_reticleCenterX - (g_curImageWidth >> 1));
				drawY = (int16_t)(g_reticleCenterY - (g_curImageHeight >> 1));
				if (g_players[g_localPlayer].lookYawOffset || g_players[g_localPlayer].lookPitchOffset) {
					drawX += g_reticleDrawX - g_reticleCenterX;
					drawY += g_reticleDrawY - g_reticleCenterY;
				}
				Hud_DrawImageToDIB(drawX, drawY);
				fsfx_UpdateTargetingTone(3);
			} else {
				fsfx_UpdateTargetingTone(0);
			}
		} else {
			fsfx_UpdateTargetingTone(0);
		}
	}
}

// FUNCTION: XWA 0x471A30
void Hud_DrawOffscreenTargetIndicator2D(void) {
	CraftData* craft;
	int markerX = 0;
	int markerY = 0;
	uint8_t drawText = 0;
	int spriteId = 0;
	uint8_t targetBehind = 0;
	int nameX = 0;
	int nameY = 0;
	int distanceX = 0;
	int distanceY = 0;
	int distanceWidth;
	int screenX;
	int screenY;
	int halfWidth;

	if (g_inHangarReady) {
		return;
	}
	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		return;
	}

	FlightSw_SetRenderTarget(NULL, 0, 0, 0);
	FlightText_SetClipRect(0, 0, g_screenWidth, g_screenHeight);
	FlightText_SetFontTier(0);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetShadowEnabled(0);
	if ((craft->workingSubsystems & 4) == 0) {
		return;
	}
	if (g_players[g_localPlayer].currentTargetObjectIdx == 0xffff) {
		return;
	}

	FlightView_ComputeObjectViewPosition(g_players[g_localPlayer].currentTargetObjectIdx);
	TRANSFM2_ProjectScreenX(viewX, viewZ);
	TRANSFM2_ProjectScreenY(viewY, viewZ);
	if (g_hudTargetDistanceWhole < 10) {
		distanceWidth = FlightText_MeasureStringWidth("0.00") + 2;
	} else {
		distanceWidth = FlightText_MeasureStringWidth("00.00") + 2;
	}

	if (g_players[g_localPlayer].padlockActive) {
		if (g_players[g_localPlayer].lookYawOffset == 0 && g_players[g_localPlayer].lookPitchOffset == 0) {
			screenX = g_reticleCenterX;
			screenY = g_reticleCenterY;
		} else {
			screenX =
				g_reticleCenterX - (int)(g_players[g_localPlayer].lookYawOffset * g_hudPadlockYawScreenScale);
			screenY = g_reticleCenterY -
					  (int)(g_players[g_localPlayer].lookPitchOffset * g_hudPadlockPitchScreenScale);
		}
		if (screenX < 0 || screenX > (int)g_screenWidth || screenY < 0 || screenY > (int)g_screenHeight) {
			drawText = 1;
			markerX = screenX;
			markerY = screenY;
			if (screenY < 0) {
				markerY = 0;
				spriteId = 16600;
			} else if (screenY > (int16_t)g_screenHeight) {
				markerY = g_screenHeight - 16;
				spriteId = 16500;
			}
			if (screenX < 0) {
				markerX = 0;
				spriteId = 16800;
			} else if (screenX > (int16_t)g_screenWidth) {
				markerX = g_screenWidth - 16;
				spriteId = 16700;
			}
			if (markerX + 16 > (int16_t)g_screenWidth) {
				markerX = g_screenWidth - 16;
			}
			if (markerY + 16 > (int16_t)g_screenHeight) {
				markerY = g_screenHeight - 16;
			}
			if (markerX == 0 && markerY == 0) {
				spriteId = 17200;
			}
			if (markerX == (int16_t)g_screenWidth - 16 && markerY == 0) {
				spriteId = 17100;
			}
			if (markerX == 0 && markerY == (int16_t)g_screenHeight - 16) {
				spriteId = 17000;
			}
			if (markerX == (int16_t)g_screenWidth - 16 && markerY == (int16_t)g_screenHeight - 16) {
				spriteId = 16900;
			}
			Hud_SetupResourceData(10000, spriteId);
			Hud_DrawImageToDIB(markerX, markerY);
		}
	} else {
		if (viewZ < 0) {
			targetBehind = 1;
			viewZ = -viewZ;
		}
		screenX = TRANSFM2_ProjectScreenX(viewX, viewZ);
		screenY = TRANSFM2_ProjectScreenY(viewY, viewZ);
		if (screenX >= 0 && screenX <= (int)g_screenWidth && screenY >= 0 && screenY <= (int)g_screenHeight) {
			if (targetBehind) {
				markerX = screenX;
				markerY = g_reticleCenterY > 0 ? g_screenHeight : 0;
				Hud_SetupResourceData(10000, markerY != 0 ? 16600 : 16500);
				Hud_DrawImageToDIB(markerX, markerY);
			}
		} else {
			drawText = 1;
			markerX = screenX;
			markerY = screenY;
			if (screenY < 0) {
				markerY = 0;
				spriteId = 16500;
			} else if (screenY > (int16_t)g_screenHeight) {
				markerY = g_screenHeight - 16;
				spriteId = 16600;
			}
			if (screenX < 0) {
				markerX = 0;
				spriteId = 16700;
			} else if (screenX > (int16_t)g_screenWidth) {
				markerX = g_screenWidth - 16;
				spriteId = 16800;
			}
			if (markerX + 16 > (int16_t)g_screenWidth) {
				markerX = g_screenWidth - 16;
			}
			if (markerY + 16 > (int16_t)g_screenHeight) {
				markerY = g_screenHeight - 16;
			}
			if (markerX == 0 && markerY == 0) {
				spriteId = 16900;
			}
			if (markerX == (int16_t)g_screenWidth - 16 && markerY == 0) {
				spriteId = 17000;
			}
			if (markerX == 0 && markerY == (int16_t)g_screenHeight - 16) {
				spriteId = 17100;
			}
			if (markerX == (int16_t)g_screenWidth - 16 && markerY == (int16_t)g_screenHeight - 16) {
				spriteId = 17200;
			}
			Hud_SetupResourceData(10000, spriteId);
			Hud_DrawImageToDIB(markerX, markerY);
		}
	}

	if (!drawText) {
		return;
	}

	if (markerX == 0 || markerX == g_screenWidth - 16) {
		if (markerX == 0) {
			nameX = g_curImage->width + g_hudOffscreenTargetTextMargin;
		} else {
			nameX =
				markerX - g_hudOffscreenTargetTextMargin - FlightText_MeasureStringWidth(g_hudTargetNameText);
		}
		nameY = markerY;
		distanceX = nameX + (FlightText_MeasureStringWidth(g_hudTargetNameText) >> 1) - distanceWidth / 2;
		distanceY = markerY + g_hudOffscreenTargetTextMargin + g_flightFontLineHeight;
	} else if (markerY == (int16_t)g_screenHeight - 16) {
		halfWidth = g_curImage->width >> 1;
		nameX = markerX - (FlightText_MeasureStringWidth(g_hudTargetNameText) >> 1) + halfWidth;
		nameY = markerY - g_flightFontLineHeight * 2 - g_hudOffscreenTargetTextMargin;
		distanceX = markerX - distanceWidth / 2 + halfWidth;
		distanceY = nameY + g_hudOffscreenTargetTextMargin + g_flightFontLineHeight - 2;
	} else if (markerY == 0) {
		halfWidth = g_curImage->width >> 1;
		nameX = markerX - (FlightText_MeasureStringWidth(g_hudTargetNameText) >> 1) + halfWidth;
		nameY = g_curImage->height + g_hudOffscreenTargetTextMargin;
		distanceX = markerX - distanceWidth / 2 + halfWidth;
		distanceY = nameY + g_hudOffscreenTargetTextMargin + g_flightFontLineHeight;
	}

	if (nameX < 0) {
		distanceX -= nameX;
		nameX = 0;
	}
	if (nameX + FlightText_MeasureStringWidth(g_hudTargetNameText) > (int16_t)g_screenWidth) {
		distanceX += g_screenWidth - nameX - FlightText_MeasureStringWidth(g_hudTargetNameText);
		nameX = g_screenWidth - FlightText_MeasureStringWidth(g_hudTargetNameText);
	}
	if (distanceY + g_flightFontLineHeight > (int16_t)g_screenHeight) {
		nameY += g_screenHeight - distanceY - g_flightFontLineHeight;
		distanceY = g_screenHeight - g_flightFontLineHeight;
	}

	FlightText_SetCursor(nameX, nameY);
	FlightText_DrawString(g_hudTargetNameText);
	FlightText_SetCursor(distanceX, distanceY);
	FlightText_SetFontTier(0);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	if (targetBehind) {
		FlightText_SetColor(0x4d);
	} else {
		FlightText_SetColor(0x4e);
	}
	if (g_hudTargetDistanceWhole < 10) {
		FlightText_DrawDecimalNumber(g_hudTargetDistanceWhole, 1, 1);
		distanceX += g_flightFontHalfHeight;
	} else {
		FlightText_DrawDecimalNumber(g_hudTargetDistanceWhole, 2, 2);
		distanceX += g_flightFontHalfHeight * 2;
	}
	FlightText_SetCursor(distanceX + 2, distanceY);
	g_flightDrawCharFn('.');
	FlightText_SetCursor(distanceX + g_flightFontHalfHeight, distanceY);
	FlightText_DrawDecimalNumber(g_hudTargetDistanceFrac, 2, 2);
}

// FUNCTION: XWA 0x472DC0
void Hud_DrawFilmRecordingIndicator(void) {
#ifndef XWA_MODERN
	SYSTEMTIME localTime;
	char blinkVisible = 0;

	GetLocalTime(&localTime);
	if (localTime.wMilliseconds > 500u) {
		blinkVisible = 1;
	}
	if (!g_filmRecording || !blinkVisible) {
		return;
	}
#else
	if (!g_filmRecording || XwaTime_GetElapsedTicks() % 1000u <= 500u) {
		return;
	}
#endif
	HUD_PANE_PUSH(XWA_HUD_PANE_FILM_RECORDING, g_hudFilmRecTextX, g_hudFilmRecTextY,
				  g_hudFilmRecordingIndicatorSurfaceWidth, g_hudFilmRecordingIndicatorSurfaceHeight);

	if (g_useHardware3D) {
		FlightText_SetRenderOffset((int16_t)g_hudFilmRecTextX, (int16_t)g_hudFilmRecTextY);
	} else {
		FlightSw_SetRenderTarget(
			g_hudFilmRecordingIndicatorSurface, (uint16_t)g_hudFilmRecordingIndicatorSurfaceWidth,
			(uint16_t)g_hudFilmRecordingIndicatorSurfaceHeight,
			(uint16_t)g_hudFilmRecordingIndicatorSurfaceWidth * g_flight16bppBytesPerPixel);
	}

	FlightText_SetClipRect(0, 0, (uint16_t)g_hudFilmRecordingIndicatorSurfaceWidth,
						   (uint16_t)g_hudFilmRecordingIndicatorSurfaceHeight);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	if (!g_useHardware3D) {
		g_flightFillClipRectFn();
	}
	FlightText_SetColor(0x4Au);
	FlightText_SetFontTier(0);
	FlightText_SetCursor(0, 0);
	if (g_filmRecording) {
		FlightText_DrawString(g_strPanelStrings[PANEL_STRING_HUD_FILM_REC]);
	}

	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
		{
			unsigned int surfaceWidth = g_hudFilmRecordingIndicatorSurfaceWidth;

			Blit16ToFlightSurface(g_hudFilmRecordingIndicatorSurface, g_flightColorEscapeBypassChar, 0, 0,
								  (uint16_t)g_hudFilmRecTextX, (uint16_t)g_hudFilmRecTextY,
								  (uint16_t)surfaceWidth, (uint16_t)g_hudFilmRecordingIndicatorSurfaceHeight,
								  surfaceWidth * g_flight16bppBytesPerPixel);
		}
	}
	HUD_PANE_POP();
}

// FUNCTION: XWA 0x472F30
void Hud_AppendObjectDisplayName(uint16_t objectOrWaypointIdx, char formatFlags) {
	uint16_t objectIdx;
	uint16_t objectType;
	int16_t craftNumber;

	g_flightTextScratchBuffer[0] = '\0';

	if (objectOrWaypointIdx >= 0x8000u) {
		if ((formatFlags & 1) != 0) {
			FlightText_AppendScratchChar(0xfe);
			FlightText_AppendScratchChar('C');
			FlightText_AppendScratchString(g_strWaypointStrings[(uint16_t)(objectOrWaypointIdx + 0x8000u)]);
		}
		return;
	}

	objectIdx = objectOrWaypointIdx;
	objectType = g_objectTable[objectIdx].objectType;
	if (g_objectTable[objectIdx].mobj != NULL) {
		if (objectType != OBJ_None) {
			char iff;

			FlightText_AppendScratchChar(0xfe);
			iff = g_objectTable[objectIdx].mobj->iff;
			if (iff == 0) {
				FlightText_AppendScratchChar('Q');
			} else if (iff == 1 || iff == 4) {
				FlightText_AppendScratchChar('I');
			} else if (iff == 2) {
				FlightText_AppendScratchChar('E');
			} else if (iff == 5) {
				FlightText_AppendScratchChar('U');
			} else {
				FlightText_AppendScratchChar('M');
			}
		} else {
			FlightText_SetScratch(g_strComponentStrings[32]);
			return;
		}

		if (g_objectTable[objectIdx].mobj->pCraft != NULL) {
			CraftData* craft;

			craft = g_objectTable[objectIdx].mobj->pCraft;
			if ((formatFlags & 1) != 0) {
				ModelDefIndex modelIndex;

				modelIndex = GetModelDefIndexFromType(objectType);
				if (modelIndex != 0xffffu) {
					modelIndex = GetModelDefIndexFromType(objectType);
					FlightText_AppendScratchString(g_modelDefs[modelIndex].shortName);
				} else {
					FlightText_SetScratch(g_strComponentStrings[32]);
				}
			}

			if ((formatFlags & 4) != 0) {
				FlightText_AppendScratchChar(':');
			} else if ((formatFlags & 3) == 3) {
				FlightText_AppendScratchChar(':');
				FlightText_AppendScratchChar(' ');
			}

			if ((formatFlags & 2) != 0) {
				uint16_t flightGroupIdx;
				char numberSeparator;

				{
					char iff;

					FlightText_AppendScratchChar(0xfe);
					iff = g_objectTable[objectIdx].mobj->iff;
					if (iff == 0) {
						FlightText_AppendScratchChar('R');
					} else if (iff == 1 || iff == 4) {
						FlightText_AppendScratchChar('J');
					} else if (iff == 2) {
						FlightText_AppendScratchChar('F');
					} else if (iff == 5) {
						FlightText_AppendScratchChar('V');
					} else {
						FlightText_AppendScratchChar('N');
					}
				}
				flightGroupIdx = g_objectTable[objectIdx].flightGroupIdx;
				if ((int8_t)craft->iffVisibility[(uint16_t)g_players[g_localPlayer].playerIff] >= 0) {
					int numberingFlightGroupIdx;

					FlightText_AppendScratchString(g_missionFlightGroups[flightGroupIdx].fg.name);
					numberingFlightGroupIdx = flightGroupIdx;
					if (g_missionFlightGroups[numberingFlightGroupIdx].fg.disableWaveNumbering == 1 ||
						(g_missionFlightGroups[numberingFlightGroupIdx].fg.globalUnit == 0 &&
						 g_missionFlightGroups[numberingFlightGroupIdx].fg.numberOfCraft == 1 &&
						 g_missionFlightGroups[numberingFlightGroupIdx].fg.numberOfWaves == 0)) {
						craftNumber = 0;
					} else {
						craftNumber = (uint16_t)craft->craftIndexInGroup;
					}
					numberSeparator = ' ';
				} else {
					uint16_t displayFlightGroup;

					FlightText_AppendScratchString(g_strPanelStrings[PANEL_STRING_NAME]);
					displayFlightGroup = (uint16_t)(flightGroupIdx + 1u);
					if (displayFlightGroup >= 10) {
						int tens;
						int ones;

						tens = displayFlightGroup / 10;
						ones = displayFlightGroup % 10;
						FlightText_AppendScratchChar((char)('0' + tens));
						FlightText_AppendScratchChar((char)('0' + ones));
					} else {
						FlightText_AppendScratchChar((char)('0' + displayFlightGroup));
					}
					numberSeparator = '-';
					craftNumber = (uint16_t)craft->waveNumber;
					++craftNumber;
				}

				if ((uint16_t)craftNumber != 0) {
					FlightText_AppendScratchChar(numberSeparator);
					if ((uint16_t)craftNumber >= 1000u) {
						craftNumber = 999;
					}

					if ((uint16_t)craftNumber >= 100u) {
						int hundreds;
						int remainder;
						int firstDigit;
						int secondDigit;

						hundreds = (uint16_t)craftNumber / 100;
						remainder = (uint16_t)craftNumber % 100;
						firstDigit = (uint16_t)remainder / 10;
						secondDigit = (uint16_t)remainder % 10;
						FlightText_AppendScratchChar((char)('0' + hundreds));
						FlightText_AppendScratchChar((char)('0' + firstDigit));
						FlightText_AppendScratchChar((char)('0' + secondDigit));
					} else if ((uint16_t)craftNumber >= 10u) {
						int tens;
						int ones;

						tens = (uint16_t)craftNumber / 10;
						ones = (uint16_t)craftNumber % 10;
						FlightText_AppendScratchChar((char)('0' + tens));
						FlightText_AppendScratchChar((char)('0' + ones));
					} else {
						FlightText_AppendScratchChar((char)('0' + craftNumber));
					}
				}
			}
			return;
		}

		if ((formatFlags & 1) != 0) {
			if (objectType >= OBJ_WarheadTorpedo && objectType <= OBJ_WarheadFlare) {
				FlightText_AppendScratchString(g_strWarheadNames[objectType - OBJ_WarheadTorpedo]);
			} else if (objectType >= OBJ_CommSat1 && objectType <= OBJ_NavBuoy2) {
				FlightText_AppendScratchString(g_strBuoyNames[objectType - OBJ_CommSat1]);
			}
		}
		return;
	}

	if (objectType != OBJ_None) {
		char flightGroupIff;

		FlightText_AppendScratchChar(0xfe);
		flightGroupIff = (char)g_missionFlightGroups[g_objectTable[objectIdx].flightGroupIdx].fg.iff;
		if (flightGroupIff == 0) {
			FlightText_AppendScratchChar('Q');
		} else if (flightGroupIff == 1 || flightGroupIff == 4) {
			FlightText_AppendScratchChar('I');
		} else if (flightGroupIff == 2) {
			FlightText_AppendScratchChar('E');
		} else if (flightGroupIff == 5) {
			FlightText_AppendScratchChar('V');
		} else {
			FlightText_AppendScratchChar('M');
		}
		if ((formatFlags & 1) != 0 && objectType >= OBJ_CommSat1 && objectType <= OBJ_Mine3) {
			FlightText_AppendScratchString(g_strBuoyNames[objectType - OBJ_CommSat1]);
		}
		if ((formatFlags & 4) != 0) {
			FlightText_AppendScratchChar(':');
		} else if ((formatFlags & 3) == 3) {
			FlightText_AppendScratchChar(':');
			FlightText_AppendScratchChar(' ');
		}
		if ((formatFlags & 2) != 0) {
			FlightText_AppendScratchChar(0xfe);
			if (flightGroupIff == 0) {
				FlightText_AppendScratchChar('R');
			} else if (flightGroupIff == 1 || flightGroupIff == 4) {
				FlightText_AppendScratchChar('J');
			} else if (flightGroupIff == 2) {
				FlightText_AppendScratchChar('F');
			} else if (flightGroupIff == 5) {
				FlightText_AppendScratchChar('V');
			} else {
				FlightText_AppendScratchChar('N');
			}
			FlightText_AppendScratchString(
				g_missionFlightGroups[g_objectTable[objectIdx].flightGroupIdx].fg.name);
		}
	} else {
		FlightText_SetScratch(g_strComponentStrings[32]);
	}
}

// FUNCTION: XWA 0x4734A0
int Hud_MissionFG_GetCraftNumberIfShown(int flightGroupIdx, const CraftData* craft) {
	XwaFlightGroup* flightGroup;

	flightGroup = &g_missionFlightGroups[flightGroupIdx].fg;
	if (g_missionFlightGroups[flightGroupIdx].fg.disableWaveNumbering == 1 ||
		(!flightGroup->globalUnit && flightGroup->numberOfCraft == 1 && !flightGroup->numberOfWaves)) {
		return 0;
	}

	return craft->craftIndexInGroup;
}

// FUNCTION: XWA 0x4734F0
void Hud_SetHudViewState(int hudViewState, int playerIdx) {
	g_players[playerIdx].viewState.hudStateLive = (uint8_t)hudViewState;
	g_players[playerIdx].viewState.hudStateMirror = (uint8_t)hudViewState;

	if (playerIdx == g_localPlayer) {
		if (g_players[g_localPlayer].mapCameraState) {
			g_projOffsetY = 0;
		} else {
			if (g_players[g_localPlayer].objectIndex == 0xffff || hudViewState == 18) {
				g_projOffsetY = 0;
			} else {
				g_projOffsetY = g_modelDefs[g_objectTable[g_players[g_localPlayer].objectIndex]
												.mobj->pCraft->modelDefIndex]
									.gunsightOffsetY;
			}
		}
		g_projOffsetYf = (float)g_projOffsetY;
	}
}

// FUNCTION: XWA 0x473590
void Hud_UpdateTargetInfoCache(void) {
	uint32_t shieldTotal;
	uint32_t shieldNumerator;
	unsigned int targetObjIdx;
	int nameFlags;

	memset(g_hudTargetNameText, 0, sizeof(g_hudTargetNameText));
	memset(g_hudTargetStatusText, 0, sizeof(g_hudTargetStatusText));
	targetObjIdx = 0;
	shieldNumerator = 0;
	shieldTotal = 0;
	g_hudTargetShieldDisplayPct = 0;
	g_hudTargetSystemDisplayPct = 0;
	g_hudTargetHullDisplayPct = 0;
	g_hudTargetDistanceWhole = 0;
	g_hudTargetDistanceFrac = 0;
	targetObjIdx = (uint16_t)g_players[g_localPlayer].currentTargetObjectIdx;

	if (targetObjIdx == 0xffffu) {
		return;
	}

	nameFlags = 3;
	if ((g_missionHeader.body.missionType == XWA_MISSION_TYPE_QUICK_START ||
		 g_missionHeader.body.missionType == XWA_MISSION_TYPE_SKIRMISH) &&
		g_flightPlayerCount > 1) {
		MobileObject* targetMobj;

		targetMobj = g_objectTable[targetObjIdx].mobj;
		if (targetMobj != NULL && targetMobj->pCraft != NULL && !g_flightLocatePlayersEnabled) {
			int playerIff;

			playerIff = (uint16_t)g_players[g_localPlayer].playerIff;
			if ((int8_t)targetMobj->pCraft->iffVisibility[playerIff] < 1 &&
				Object_IsHostileToTeam(targetObjIdx, playerIff) == 1 &&
				g_missionFlightGroups[g_objectTable[targetObjIdx].flightGroupIdx].fg.playerNumber) {
				nameFlags = 1;
			}
		}
	}

	Hud_AppendObjectDisplayName(targetObjIdx, nameFlags);

	if (g_objectTable[targetObjIdx].playerOwnerIdx != -1) {
		CraftData* targetCraft;
		int playerIff;

		targetCraft = g_objectTable[targetObjIdx].mobj->pCraft;
		if (g_flightLocatePlayersEnabled ||
			(playerIff = (uint16_t)g_players[g_localPlayer].playerIff,
			 (int8_t)targetCraft->iffVisibility[playerIff] > 0) ||
			!Object_IsHostileToTeam(targetObjIdx, playerIff)) {
			FlightText_AppendScratchString(" (");
			FlightText_AppendScratchString(
				NetSession_GetPlayerName(g_objectTable[targetObjIdx].playerOwnerIdx));
			FlightText_AppendScratchChar(')');
		}
	}
	HUD_TARGET_TEXT_COPY(g_hudTargetNameText, g_flightTextScratchBuffer);

	if (g_objectTable[targetObjIdx].genusId != 0) {
		const char* statusText;

		statusText = g_strComponentStrings[32];
		if (g_objectTable[targetObjIdx].mobj != NULL) {
			MobileObject* targetMobj;
			CraftData* targetCraft;

			targetMobj = g_objectTable[targetObjIdx].mobj;
			targetCraft = targetMobj->pCraft;
			if (targetObjIdx >= g_activeRegionObjectSlotStart &&
				targetObjIdx < g_activeRegionCraftObjectSlotEnd && targetCraft != NULL &&
				targetMobj->state == 0) {
				if ((int8_t)targetCraft->iffVisibility[(uint16_t)g_players[g_localPlayer].playerIff] <= 0 ||
					targetCraft->craftState == CRAFT_STATE_DYING ||
					targetCraft->craftState == CRAFT_STATE_DESTROYED) {
					statusText = g_strWarheadUnknown;
				} else {
					if (targetCraft->cargoIndex != 0xffu) {
						statusText = g_missionHeader.body.globalCargos[targetCraft->cargoIndex].name;
					} else {
						statusText = targetCraft->specialCargoName;
					}
					if (targetCraft->carriedObjectIndex == 0xffffu) {
						if (statusText[0] == '\0') {
							statusText = g_strPanelStrings[PANEL_STRING_NO_CARGO];
						}
					} else {
						CraftData* carriedCraft;
						ModelDefIndex modelIndex;

						if (statusText[0] != '\0') {
							HUD_TARGET_TEXT_COPY(g_hudTargetStatusText, statusText);
							HUD_TARGET_TEXT_APPEND(g_hudTargetStatusText, ", ");
						}

						if (g_objectTable[targetCraft->carriedObjectIndex].objectType == OBJ_None ||
							(modelIndex = GetModelDefIndexFromType(
								 g_objectTable[targetCraft->carriedObjectIndex].objectType)) == 0xffffu) {
							HUD_TARGET_TEXT_APPEND(g_hudTargetStatusText, g_strWarheadUnknown);
						} else {
							HUD_TARGET_TEXT_APPEND(g_hudTargetStatusText, g_modelDefs[modelIndex].shortName);
						}
						statusText = NULL;
						HUD_TARGET_TEXT_APPEND(g_hudTargetStatusText, " : ");
						carriedCraft = g_objectTable[targetCraft->carriedObjectIndex].mobj->pCraft;
						if (carriedCraft->cargoIndex != 0xffu) {
							HUD_TARGET_TEXT_APPEND(
								g_hudTargetStatusText,
								g_missionHeader.body.globalCargos[carriedCraft->cargoIndex].name);
						} else if (carriedCraft->specialCargoName[0] != '\0') {
							HUD_TARGET_TEXT_APPEND(g_hudTargetStatusText, carriedCraft->specialCargoName);
						} else {
							HUD_TARGET_TEXT_APPEND(g_hudTargetStatusText,
												   g_strPanelStrings[PANEL_STRING_NO_CARGO]);
						}
					}
				}
			}
		}

		if (statusText != NULL) {
			HUD_TARGET_TEXT_COPY(g_hudTargetStatusText, statusText);
		}
	} else {
		memset(g_hudTargetStatusText, 0, sizeof(g_hudTargetStatusText));
	}

	{
		MobileObject* targetMobj;
		CraftData* targetCraft;
		uint32_t shieldDenominator;
		uint32_t shieldPct;

		targetMobj = g_objectTable[targetObjIdx].mobj;
		if (targetMobj != NULL) {
			targetCraft = targetMobj->pCraft;
			if (targetCraft == NULL || targetCraft->craftState == CRAFT_STATE_DYING ||
				targetCraft->craftState == CRAFT_STATE_DESTROYED) {
				shieldDenominator = 0;
			} else {
				shieldTotal = targetCraft->shieldRear + targetCraft->shieldFront;
				shieldNumerator = shieldTotal >> 1;
#ifdef XWA_MODERN
				shieldDenominator =
					(uint32_t)(2 * XwaStatsProfiles_Value(
									   targetObjIdx, XWA_STATS_SHIELDS,
									   g_modelDefs[targetCraft->modelDefIndex].shieldStrength));
#else
				shieldDenominator = (uint32_t)(2 * g_modelDefs[targetCraft->modelDefIndex].shieldStrength);
#endif
			}
			if (shieldDenominator != 0) {
				shieldPct = 2u * ((uint16_t)MATH2_percentage(shieldNumerator, shieldDenominator) / 0x28fu);
				if (shieldTotal != 0 && shieldPct == 0) {
					shieldPct = 1;
				}
			} else {
				shieldPct = 0;
			}
		} else {
			shieldPct = 0;
		}
		g_hudTargetShieldDisplayPct = shieldPct;
	}

	{
		MobileObject* targetMobj;
		CraftData* targetCraft;
		uint32_t systemPct;

		targetMobj = g_objectTable[targetObjIdx].mobj;
		if (targetMobj != NULL) {
			targetCraft = targetMobj->pCraft;
			if (targetCraft == NULL || targetCraft->craftState == CRAFT_STATE_DYING ||
				targetCraft->craftState == CRAFT_STATE_DESTROYED) {
				systemPct = g_objectTable[targetObjIdx].typeSpecificWord != 0 ? 100 : 0;
			} else {
				if (targetCraft->workingSubsystems == 0) {
					systemPct = 0;
				} else {
					uint16_t subsystemDamage;
					uint16_t systemStrength;

					subsystemDamage = targetCraft->subsystemDamage;
#ifdef XWA_MODERN
					systemStrength = (uint16_t)XwaStatsProfiles_Value(
						targetObjIdx, XWA_STATS_SYSTEM_STRENGTH,
						g_modelDefs[targetCraft->modelDefIndex].systemStrength);
#else
					systemStrength = g_modelDefs[targetCraft->modelDefIndex].systemStrength;
#endif
					if (subsystemDamage >= systemStrength) {
						systemPct = 0;
					} else {
						systemPct = (uint16_t)MATH2_divide((uint16_t)(systemStrength - subsystemDamage),
														   systemStrength) /
									0x28fu;
					}
					if (systemPct > 25 && targetCraft->weaponFireInhibitTimer != 0) {
						systemPct = 25;
					}
				}
			}
		} else {
			systemPct = g_objectTable[targetObjIdx].typeSpecificWord != 0 ? 100 : 0;
		}
		g_hudTargetSystemDisplayPct = systemPct;
	}

	{
		MobileObject* targetMobj;
		CraftData* targetCraft;
		uint32_t hullPct;

		targetMobj = g_objectTable[targetObjIdx].mobj;
		if (targetMobj != NULL) {
			targetCraft = targetMobj->pCraft;
			if (targetObjIdx >= g_activeRegionObjectSlotStart &&
				targetObjIdx < g_activeRegionCraftObjectSlotEnd && targetCraft != NULL) {
				if (targetCraft->craftState == CRAFT_STATE_DYING ||
					targetCraft->craftState == CRAFT_STATE_DESTROYED) {
					hullPct = 0;
				} else if ((uint32_t)targetCraft->hullDamage > (uint32_t)targetCraft->hullMax) {
					hullPct = 1;
				} else {
					hullPct =
						(uint16_t)MATH2_percentage((uint32_t)(targetCraft->hullMax - targetCraft->hullDamage),
												   (uint32_t)targetCraft->hullMax) /
						0x28fu;
					if (hullPct == 0) {
						hullPct = 1;
					}
				}
			} else {
				hullPct = 100;
			}
		} else {
			hullPct = 100;
		}
		g_hudTargetHullDisplayPct = hullPct;
	}

	if (g_players[g_localPlayer].mapCameraState ||
		g_objectTable[(uint16_t)g_players[g_localPlayer].currentTargetObjectIdx].genusId != GENUS_Starship) {
		Player_ComputePolarToObjectRef(g_localPlayer,
									   (uint16_t)g_players[g_localPlayer].currentTargetObjectIdx);
	} else {
		Object_DirectionAndDistanceToMeshCenter((uint16_t)g_players[g_localPlayer].objectIndex,
												(uint16_t)g_players[g_localPlayer].currentTargetObjectIdx,
												(uint16_t)g_players[g_localPlayer].selectedTargetComponent);
	}

	{
		int displayDistance;
		unsigned int distanceWhole;

		displayDistance = trig2_polardistance * 161;
		trig2_polardistance = displayDistance;
		displayDistance >>= 16;
		if ((uint16_t)displayDistance >= 10000u) {
			displayDistance = 9999;
		}
		distanceWhole = (uint16_t)displayDistance / 100;
		g_hudTargetDistanceWhole = (uint16_t)distanceWhole;
		distanceWhole = g_hudTargetDistanceWhole;
		g_hudTargetDistanceFrac = (uint16_t)(displayDistance - distanceWhole * 100);
	}
}

// FUNCTION: XWA 0x473D00
void Hud_UpdateHUDText(void) {
	CraftData* craft;
	uint16_t speed;
	uint16_t throttlePercent;
	uint16_t labelWidth;
	uint16_t nowSeconds;
	uint16_t warheadLauncherCount;
	uint16_t objectType;
	uint16_t modelIndex;
	uint16_t launcherSlotCount;
	uint16_t cursorX;
	uint16_t cmAmmoCount;
	int useElapsedClock;
	int minutes;
	int seconds;

	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL craft data pointer in UpdateHUDText()!\n");
		return;
	}

	speed = MATH2_fraction(g_objectTable[g_players[g_localPlayer].objectIndex].mobj->speed, 0x71c7);
	HUD_PANE_PUSH(XWA_HUD_PANE_TOP_SPEED, g_hudSpeedTextX, g_hudSpeedTextY, g_hudSpeedTextSurfaceWidth,
				  g_hudSpeedTextSurfaceHeight);
	if (g_useHardware3D) {
		FlightText_SetRenderOffset(g_hudSpeedTextX, g_hudSpeedTextY);
	} else {
		FlightSw_SetRenderTarget(hudTex9, (uint16_t)g_hudSpeedTextSurfaceWidth,
								 (uint16_t)g_hudSpeedTextSurfaceHeight,
								 (uint16_t)g_hudSpeedTextSurfaceWidth * g_flight16bppBytesPerPixel);
	}
	FlightText_SetClipRect(0, 0, g_hudSpeedTextSurfaceWidth, g_hudSpeedTextSurfaceHeight);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	if (!g_useHardware3D) {
		g_flightFillClipRectFn();
	}
	FlightText_SetColor(0x43);
	FlightText_SetFontTier(0);
	FlightText_SetCursor(0, 0);
	FlightText_DrawString(g_strOverlayStrings[1]);
	labelWidth = FlightText_MeasureStringWidth(g_strOverlayStrings[3]);
	FlightText_SetCursor(labelWidth + FlightText_MeasureStringWidth(" "), 0);
	if (g_players[g_localPlayer].hyperspacePhase == PLAYER_HYPERSPACE_REGION_TRANSFER) {
		FlightText_DrawDecimalNumber(999, 3, 1);
		FlightText_DrawString("+");
	} else {
		FlightText_DrawDecimalNumber(speed, 3, 1);
	}
	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		FlightSw_SetRenderTarget(NULL, 320, 200, 0);
		Blit16ToFlightSurface(hudTex9, g_flightColorEscapeBypassChar, 0, 0, g_hudCenterX - 160, 2,
							  g_hudSpeedTextSurfaceWidth, g_hudSpeedTextSurfaceHeight,
							  g_hudSpeedTextSurfaceWidth * g_flight16bppBytesPerPixel);
	}
	HUD_PANE_POP();

	if (craft->activeHudFeatureMask & 0x40) {
		throttlePercent = craft->throttleSpeed / 655;
		if (craft->slamActive) {
			throttlePercent <<= 1;
		}
		HUD_PANE_PUSH(XWA_HUD_PANE_TOP_THROTTLE, g_hudThrottleTextX, g_hudThrottleTextY,
					  g_hudThrottleTextSurfaceWidth, g_hudThrottleTextSurfaceHeight);
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(g_hudThrottleTextX, g_hudThrottleTextY);
		} else {
			FlightSw_SetRenderTarget(hudTex10, (uint16_t)g_hudThrottleTextSurfaceWidth,
									 (uint16_t)g_hudThrottleTextSurfaceHeight,
									 (uint16_t)g_hudThrottleTextSurfaceWidth * g_flight16bppBytesPerPixel);
		}
		FlightText_SetClipRect(0, 0, g_hudThrottleTextSurfaceWidth, g_hudThrottleTextSurfaceHeight);
		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}
		FlightText_SetColor(0x43);
		FlightText_SetFontTier(0);
		FlightText_SetCursor(0, 0);
		labelWidth = FlightText_MeasureStringWidth(g_strOverlayStrings[3]);
		FlightText_DrawString(g_strOverlayStrings[3]);
		FlightText_SetCursor(labelWidth + FlightText_MeasureStringWidth(" "), 0);
		FlightText_DrawDecimalNumber(throttlePercent, 3, 1);
		g_flightDrawCharFn('%');
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(0, 0);
		} else {
			FlightSw_SetRenderTarget(NULL, 320, 200, 0);
			Blit16ToFlightSurface(hudTex10, g_flightColorEscapeBypassChar, 0, 0, g_hudCenterX - 160, 11,
								  g_hudThrottleTextSurfaceWidth, g_hudThrottleTextSurfaceHeight,
								  g_hudThrottleTextSurfaceWidth * g_flight16bppBytesPerPixel);
		}
		HUD_PANE_POP();
	}

	Hud_AppendObjectDisplayName(g_players[g_localPlayer].objectIndex, 3);
	HUD_PANE_PUSH(XWA_HUD_PANE_TOP_CRAFT_NAME, g_hudCraftNameTextX, g_hudCraftNameTextY,
				  g_hudCraftNameTextSurfaceWidth, g_hudCraftNameTextSurfaceHeight);
	if (g_useHardware3D) {
		FlightText_SetRenderOffset(g_hudCraftNameTextX, g_hudCraftNameTextY);
	} else {
		FlightSw_SetRenderTarget(hudTex11, (uint16_t)g_hudCraftNameTextSurfaceWidth,
								 (uint16_t)g_hudCraftNameTextSurfaceHeight,
								 (uint16_t)g_hudCraftNameTextSurfaceWidth * g_flight16bppBytesPerPixel);
	}
	FlightText_SetClipRect(0, 0, g_hudCraftNameTextSurfaceWidth, g_hudCraftNameTextSurfaceHeight);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	if (!g_useHardware3D) {
		g_flightFillClipRectFn();
	}
	FlightText_SetColor(0x43);
	FlightText_SetFontTier(0);
	FlightText_SetCursor(0, 0);
	FlightText_DrawString(g_flightTextScratchBuffer);
	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		FlightSw_SetRenderTarget(NULL, 320, 200, 0);
		Blit16ToFlightSurface(hudTex11, g_flightColorEscapeBypassChar, 0, 0, g_hudCenterX + 100, 2,
							  g_hudCraftNameTextSurfaceWidth, g_hudCraftNameTextSurfaceHeight,
							  g_hudCraftNameTextSurfaceWidth * g_flight16bppBytesPerPixel);
	}
	HUD_PANE_POP();

	HUD_PANE_PUSH(XWA_HUD_PANE_TOP_CLOCK, g_hudMissionClockTextX, g_hudMissionClockTextY,
				  g_hudMissionClockTextSurfaceWidth, g_hudMissionClockTextSurfaceHeight);
	if (g_useHardware3D) {
		FlightText_SetRenderOffset(g_hudMissionClockTextX, g_hudMissionClockTextY);
	} else {
		FlightSw_SetRenderTarget(hudTex12, (uint16_t)g_hudMissionClockTextSurfaceWidth,
								 (uint16_t)g_hudMissionClockTextSurfaceHeight,
								 (uint16_t)g_hudMissionClockTextSurfaceWidth * g_flight16bppBytesPerPixel);
	}
	FlightText_SetClipRect(0, 0, g_hudMissionClockTextSurfaceWidth, g_hudMissionClockTextSurfaceHeight);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	if (!g_useHardware3D) {
		g_flightFillClipRectFn();
	}
	FlightText_SetColor(0x43);
	FlightText_SetFontTier(0);
	FlightText_SetCursor(0, 0);
	FlightText_DrawString(g_strOverlayStrings[4]);
	labelWidth = FlightText_MeasureStringWidth(g_strOverlayStrings[4]);
	FlightText_SetCursor(labelWidth + FlightText_MeasureStringWidth(" "), 0);
	useElapsedClock = 0;
	if (g_provingGroundsModeActive && !g_yardContext.playerChallengeStates[g_localPlayer].finished) {
		useElapsedClock = 1;
	}
	if (!g_missionTimeLimitActive || useElapsedClock) {
		FlightText_DrawDecimalNumber(g_missionElapsedClock.minutes, 2, 1);
	} else {
		FlightText_DrawDecimalNumber(g_missionCountdownClock.minutes, 2, 2);
	}
	g_flightDrawCharFn(':');
	if (!g_missionTimeLimitActive || useElapsedClock) {
		FlightText_DrawDecimalNumber(g_missionElapsedClock.seconds, 2, 2);
	} else {
		FlightText_DrawDecimalNumber(g_missionCountdownClock.seconds, 2, 2);
	}
	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		FlightSw_SetRenderTarget(NULL, 320, 200, 0);
		Blit16ToFlightSurface(hudTex12, g_flightColorEscapeBypassChar, 0, 0, g_hudMissionClockTextX,
							  g_hudMissionClockTextY, g_hudMissionClockTextSurfaceWidth,
							  g_hudMissionClockTextSurfaceHeight,
							  g_hudMissionClockTextSurfaceWidth * g_flight16bppBytesPerPixel);
	}
	HUD_PANE_POP();

	if (g_provingGroundsModeActive) {
		HUD_PANE_PUSH(XWA_HUD_PANE_TOP_PROVING_STATUS, g_hudProvingGroundStatusTextX,
					  g_hudProvingGroundStatusTextY, g_hudProvingGroundStatusTextSurfaceWidth,
					  g_hudProvingGroundStatusTextSurfaceHeight);
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(g_hudProvingGroundStatusTextX, g_hudProvingGroundStatusTextY);
		} else {
			FlightSw_SetRenderTarget(hudTex15, (uint16_t)g_hudProvingGroundStatusTextSurfaceWidth,
									 (uint16_t)g_hudProvingGroundStatusTextSurfaceHeight,
									 (uint16_t)g_hudProvingGroundStatusTextSurfaceWidth *
										 g_flight16bppBytesPerPixel);
		}
		FlightText_SetClipRect(0, 0, g_hudProvingGroundStatusTextSurfaceWidth,
							   g_hudProvingGroundStatusTextSurfaceHeight);
		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}
		FlightText_SetFontTier(0);
		FlightText_SetCursor(0, 0);
		nowSeconds = Mission_GameTimeToSeconds(g_missionElapsedClock.hours, g_missionElapsedClock.minutes,
											   g_missionElapsedClock.seconds);
		if (g_yardContext.playerChallengeStates[g_localPlayer].penaltyUntilSeconds > nowSeconds) {
			FlightText_SetColor(0x43);
			FlightText_DrawString(g_strHangarMiscStrings[HANGAR_MISC_YARD_HUD_PENALTY]);
			FlightText_DrawString(":  ");
			FlightText_DrawDecimalNumber(
				g_yardContext.playerChallengeStates[g_localPlayer].penaltyUntilSeconds - nowSeconds, 4, 1);
		} else if (g_yardContext.playerChallengeStates[g_localPlayer].finished) {
			FlightText_SetColor(0x4b);
			minutes = g_yardContext.playerChallengeStates[g_localPlayer].finishTimeSeconds / 60;
			seconds = g_yardContext.playerChallengeStates[g_localPlayer].finishTimeSeconds % 60;
			FlightText_DrawString(g_strHangarMiscStrings[HANGAR_MISC_COMPLETED]);
			FlightText_DrawDecimalNumber(minutes, 2, 1);
			g_flightDrawCharFn(':');
			FlightText_DrawDecimalNumber(seconds, 2, 2);
		} else if (g_yardChallengeMode < 6) {
			FlightText_SetColor(0x4a);
			FlightText_DrawString(g_strHangarMiscStrings[HANGAR_MISC_YARD_HUD_RINGS]);
			FlightText_DrawDecimalNumber(
				g_yardContext.playerChallengeStates[g_localPlayer].remainingCheckpointCount, 3, 1);
			FlightText_DrawString(g_strHangarMiscStrings[HANGAR_MISC_YARD_HUD_LAPS]);
			FlightText_DrawDecimalNumber(g_yardContext.playerChallengeStates[g_localPlayer].lapsRemaining, 3,
										 1);
		} else if (g_yardContext.playerChallengeStates[g_localPlayer].carriedObjectPickedUp) {
			FlightText_SetColor(0x4b);
			FlightText_DrawString(g_strHangarMiscStrings[HANGAR_MISC_YARD_HUD_GOT_R2]);
		}
		FlightText_SetColor(0x43);
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(0, 0);
		} else {
			FlightSw_SetRenderTarget(NULL, 320, 200, 0);
			Blit16ToFlightSurface(hudTex15, g_flightColorEscapeBypassChar, 0, 0, 275, 11,
								  g_hudProvingGroundStatusTextSurfaceWidth,
								  g_hudProvingGroundStatusTextSurfaceHeight,
								  g_hudProvingGroundStatusTextSurfaceWidth * g_flight16bppBytesPerPixel);
		}
		HUD_PANE_POP();
	}

	if (!g_provingGroundsModeActive) {
		warheadLauncherCount = craft->warheadLauncherCount;
		objectType = g_objectTable[g_players[g_localPlayer].objectIndex].objectType;
		if (objectType != OBJ_None) {
			modelIndex = GetModelDefIndexFromType(objectType);
			if (modelIndex != 0xffff) {
				launcherSlotCount = g_modelDefs[modelIndex].warheadLauncherSlotCount[0] +
									g_modelDefs[modelIndex].warheadLauncherSlotCount[1];
				if (warheadLauncherCount == 0 || launcherSlotCount == 0) {
					HUD_PANE_PUSH(XWA_HUD_PANE_TOP_WEAPONS, g_hudWarheadCountTextX, g_hudWarheadCountTextY,
								  g_hudWarheadCountTextSurfaceWidth, g_hudWarheadCountTextSurfaceHeight);
					if (g_useHardware3D) {
						FlightText_SetRenderOffset(g_hudWarheadCountTextX, g_hudWarheadCountTextY);
					} else {
						FlightSw_SetRenderTarget(hudTex6, (uint16_t)g_hudWarheadCountTextSurfaceWidth,
												 (uint16_t)g_hudWarheadCountTextSurfaceHeight,
												 (uint16_t)g_hudWarheadCountTextSurfaceWidth *
													 g_flight16bppBytesPerPixel);
					}
					FlightText_SetClipRect(0, 0, g_hudWarheadCountTextSurfaceWidth,
										   g_hudWarheadCountTextSurfaceHeight);
					FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
					if (!g_useHardware3D) {
						g_flightFillClipRectFn();
					}
					FlightText_SetColor(0x43);
					FlightText_SetFontTier(0);
					FlightText_SetCursor(0, 0);
					FlightText_DrawDecimalNumber(0, 2, 1);
					if (g_useHardware3D) {
						FlightText_SetRenderOffset(0, 0);
					} else {
						FlightSw_SetRenderTarget(NULL, 320, 200, 0);
						Blit16ToFlightSurface(hudTex6, g_flightColorEscapeBypassChar, 0, 0, g_hudCenterX - 25,
											  11, g_hudWarheadCountTextSurfaceWidth,
											  g_hudWarheadCountTextSurfaceHeight,
											  g_hudWarheadCountTextSurfaceWidth * g_flight16bppBytesPerPixel);
					}
					HUD_PANE_POP();
				} else if (warheadLauncherCount == 1) {
					HUD_PANE_PUSH(XWA_HUD_PANE_TOP_WEAPONS, g_hudWarheadCountTextX, g_hudWarheadCountTextY,
								  g_hudWarheadCountTextSurfaceWidth, g_hudWarheadCountTextSurfaceHeight);
					if (g_useHardware3D) {
						FlightText_SetRenderOffset(g_hudWarheadCountTextX, g_hudWarheadCountTextY);
					} else {
						FlightSw_SetRenderTarget(hudTex6, (uint16_t)g_hudWarheadCountTextSurfaceWidth,
												 (uint16_t)g_hudWarheadCountTextSurfaceHeight,
												 (uint16_t)g_hudWarheadCountTextSurfaceWidth *
													 g_flight16bppBytesPerPixel);
					}
					FlightText_SetClipRect(0, 0, g_hudWarheadCountTextSurfaceWidth,
										   g_hudWarheadCountTextSurfaceHeight);
					FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
					if (!g_useHardware3D) {
						g_flightFillClipRectFn();
					}
					FlightText_SetColor(0x43);
					FlightText_SetFontTier(0);
					g_flightTextShadowEnabled = 0;
					FlightText_SetCursor(0, 0);
					FlightText_DrawDecimalNumber(
						craft->warheadData[g_modelDefs[modelIndex].warheadLauncherFirstSlot[0]].count, 2, 1);
					FlightText_SetCursor(FlightText_MeasureStringWidth("00 "), 0);
					FlightText_DrawString(":");
					FlightText_SetCursor(FlightText_MeasureStringWidth("00 : "), 0);
					FlightText_DrawDecimalNumber(
						craft->warheadData[g_modelDefs[modelIndex].warheadLauncherLastSlot[0]].count, 2, 1);
					if (g_useHardware3D) {
						FlightText_SetRenderOffset(0, 0);
					} else {
						FlightSw_SetRenderTarget(NULL, 320, 200, 0);
						Blit16ToFlightSurface(hudTex6, g_flightColorEscapeBypassChar, 0, 0, g_hudCenterX - 25,
											  11, g_hudWarheadCountTextSurfaceWidth,
											  g_hudWarheadCountTextSurfaceHeight,
											  g_hudWarheadCountTextSurfaceWidth * g_flight16bppBytesPerPixel);
					}
					HUD_PANE_POP();
				} else if (warheadLauncherCount == 2) {
					HUD_PANE_PUSH(XWA_HUD_PANE_TOP_WEAPONS, g_hudDualWarheadCountTextX,
								  g_hudWarheadCountTextY, g_hudWarheadCountTextSurfaceWidth,
								  g_hudWarheadCountTextSurfaceHeight);
					if (g_useHardware3D) {
						FlightText_SetRenderOffset(g_hudDualWarheadCountTextX, g_hudWarheadCountTextY);
					} else {
						FlightSw_SetRenderTarget(hudTex6, (uint16_t)g_hudWarheadCountTextSurfaceWidth,
												 (uint16_t)g_hudWarheadCountTextSurfaceHeight,
												 (uint16_t)g_hudWarheadCountTextSurfaceWidth *
													 g_flight16bppBytesPerPixel);
					}
					FlightText_SetClipRect(0, 0, g_hudWarheadCountTextSurfaceWidth,
										   g_hudWarheadCountTextSurfaceHeight);
					FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
					if (!g_useHardware3D) {
						g_flightFillClipRectFn();
					}
					FlightText_SetColor(0x43);
					FlightText_SetFontTier(0);
					FlightText_SetCursor(0, 0);
					FlightText_DrawDecimalNumber(
						craft->warheadData[g_modelDefs[modelIndex].warheadLauncherFirstSlot[0]].count, 2, 1);
					cursorX = FlightText_MeasureStringWidth("00");
					FlightText_SetCursor(cursorX, 0);
					FlightText_DrawString(":");
					cursorX += FlightText_MeasureStringWidth(":");
					FlightText_SetCursor(cursorX, 0);
					FlightText_DrawDecimalNumber(
						craft->warheadData[g_modelDefs[modelIndex].warheadLauncherLastSlot[0]].count, 2, 1);
					cursorX += FlightText_MeasureStringWidth("00") + FlightText_MeasureStringWidth("-");
					FlightText_SetCursor(cursorX, 0);
					FlightText_DrawDecimalNumber(
						craft->warheadData[g_modelDefs[modelIndex].warheadLauncherFirstSlot[1]].count, 2, 1);
					cursorX += FlightText_MeasureStringWidth("00");
					FlightText_SetCursor(cursorX, 0);
					FlightText_DrawString(":");
					cursorX += FlightText_MeasureStringWidth(":");
					FlightText_SetCursor(cursorX, 0);
					FlightText_DrawDecimalNumber(
						craft->warheadData[g_modelDefs[modelIndex].warheadLauncherLastSlot[1]].count, 2, 1);
					if (g_useHardware3D) {
						FlightText_SetRenderOffset(0, 0);
					} else {
						FlightSw_SetRenderTarget(NULL, 320, 200, 0);
						Blit16ToFlightSurface(hudTex6, g_flightColorEscapeBypassChar, 0, 0, g_hudCenterX - 32,
											  11, g_hudWarheadCountTextSurfaceWidth,
											  g_hudWarheadCountTextSurfaceHeight,
											  g_hudWarheadCountTextSurfaceWidth * g_flight16bppBytesPerPixel);
					}
					HUD_PANE_POP();
				}
			}
		}

		cmAmmoCount = craft->cmAmmoCount;
		HUD_PANE_PUSH(XWA_HUD_PANE_TOP_COUNTERMEASURE, g_hudCountermeasureCountTextX,
					  g_hudCountermeasureCountTextY, g_hudCountermeasureCountTextSurfaceWidth,
					  g_hudCountermeasureCountTextSurfaceHeight);
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(g_hudCountermeasureCountTextX, g_hudCountermeasureCountTextY);
		} else {
			FlightSw_SetRenderTarget(hudTex13, (uint16_t)g_hudCountermeasureCountTextSurfaceWidth,
									 (uint16_t)g_hudCountermeasureCountTextSurfaceHeight,
									 (uint16_t)g_hudCountermeasureCountTextSurfaceWidth *
										 g_flight16bppBytesPerPixel);
		}
		FlightText_SetClipRect(0, 0, g_hudCountermeasureCountTextSurfaceWidth,
							   g_hudCountermeasureCountTextSurfaceHeight);
		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}
		FlightText_SetColor(0x43);
		FlightText_SetFontTier(0);
		FlightText_SetCursor(0, 0);
		FlightText_DrawDecimalNumber(cmAmmoCount, 2, 1);
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(0, 0);
		} else {
			FlightSw_SetRenderTarget(NULL, 320, 200, 0);
			Blit16ToFlightSurface(hudTex13, g_flightColorEscapeBypassChar, 0, 0, g_hudCenterX + 47, 11,
								  g_hudCountermeasureCountTextSurfaceWidth,
								  g_hudCountermeasureCountTextSurfaceHeight,
								  g_hudCountermeasureCountTextSurfaceWidth * g_flight16bppBytesPerPixel);
		}
		HUD_PANE_POP();

		if (!g_provingGroundsModeActive && !g_useHardware3D) {
			Hud_SetupResourceData(10000, 4900);
			Hud_DrawImageToDIB(g_hudCenterX - 62, 10);
			Hud_SetupResourceData(10000, 5000);
			Hud_DrawImageToDIB(g_hudCenterX + 20, 10);
		}
	}
}

// FUNCTION: XWA 0x475A20
void Hud_DrawRadarBlips(void) {
	CraftData* playerCraft;
	uint32_t objIdx;

#ifdef XWA_MODERN
	XwaSnapshotHud_BeginRadar(g_radarEllipseClampRadius);
#endif
	playerCraft = Hud_GetCraftPointer();
	if (playerCraft == NULL) {
		OutputDebugStringA("NULL craft data pointer in DrawRadarBlips()!\n");
		return;
	}

	if ((g_objectTable[g_players[g_localPlayer].objectIndex].mobj->pCraft->activeHudFeatureMask & 0x80u) ==
			0 ||
		(g_objectTable[g_players[g_localPlayer].objectIndex].mobj->pCraft->activeHudFeatureMask & 0x100u) ==
			0) {
		return;
	}

	g_radarForePrevBlipCount = g_radarForeBlipCount;
	g_radarAftPrevBlipCount = g_radarAftBlipCount;
	g_radarTargetMarkerRestoreX = g_radarTargetMarkerDrawX;
	g_radarAftBlipCount = 0;
	g_radarForeBlipCount = 0;
	g_radarTargetMarkerRestoreY = g_radarTargetMarkerDrawY;
	if (g_radarBlipBufferParity) {
		g_radarForeEraseBlips = g_radarForeBlipBufferB;
		g_radarForeDrawBlips = g_radarForeBlipBufferA;
		g_radarAftEraseBlips = g_radarAftBlipBufferB;
		g_radarAftDrawBlips = g_radarAftBlipBufferA;
	} else {
		g_radarForeEraseBlips = g_radarForeBlipBufferA;
		g_radarForeDrawBlips = g_radarForeBlipBufferB;
		g_radarAftEraseBlips = g_radarAftBlipBufferA;
		g_radarAftDrawBlips = g_radarAftBlipBufferB;
	}

	for (objIdx = g_activeRegionObjectSlotStart; objIdx < g_activeRegionCraftObjectSlotEnd; ++objIdx) {
		CraftData* craft;
		uint8_t craftState;

		if (objIdx == (uint32_t)g_players[g_localPlayer].objectIndex ||
			(g_objectTypes[g_objectTable[objIdx].objectType].flags &
			 OBJECT_TYPE_FLAG_FILM_OVERLAY_SELECTABLE) == 0) {
			continue;
		}

		craft = g_objectTable[objIdx].mobj->pCraft;
		if (objIdx == (uint16_t)g_players[g_localPlayer].currentTargetObjectIdx) {
			Hud_AddBlipToRadar((uint16_t)objIdx);
			continue;
		}
		if (Object_HasActiveDecoyBeam((uint16_t)objIdx)) {
			continue;
		}
		craftState = craft->craftState;
		if (craftState == CRAFT_STATE_DYING || craftState == CRAFT_STATE_DESTROYED) {
			continue;
		}

		Hud_AddBlipToRadar((uint16_t)objIdx);
	}

	for (objIdx = g_projectileObjectSlotStart; objIdx < g_projectileObjectSlotEnd; ++objIdx) {
		if ((g_objectTypes[(uint16_t)g_objectTable[objIdx].objectType].flags &
			 OBJECT_TYPE_FLAG_FILM_OVERLAY_SELECTABLE) != 0) {
			Hud_AddBlipToRadar((uint16_t)objIdx);
		}
	}

	for (objIdx = g_objScanStart; objIdx < g_regionStaticObjectSlotEnd; ++objIdx) {
		if ((g_objectTypes[(uint16_t)g_objectTable[objIdx].objectType].flags &
			 OBJECT_TYPE_FLAG_FILM_OVERLAY_SELECTABLE) != 0) {
			Hud_AddBlipToRadar((uint16_t)objIdx);
		}
	}

	if (g_provingGroundsModeActive) {
		for (objIdx = g_salvageJunkObjectSlotStart; objIdx < g_debrisObjectSlotStart; ++objIdx) {
			if ((g_objectTypes[(uint16_t)g_objectTable[objIdx].objectType].flags &
				 OBJECT_TYPE_FLAG_FILM_OVERLAY_SELECTABLE) != 0) {
				Hud_AddBlipToRadar((uint16_t)objIdx);
			}
		}
	}

	if (g_radarTargetMarkerBackgroundSaved && !g_useHardware3D) {
		g_flightRestoreRadarTargetMarkerFn();
	}
	if (g_radarForePrevBlipCount && !g_useHardware3D) {
		g_flightDrawPointArrayMaskedFn(&g_radarForeEraseBlips->x, g_radarForePrevBlipCount);
	}
	if (g_radarForeBlipCount) {
		g_flightDrawPointArrayFn(&g_radarForeDrawBlips->x, g_radarForeBlipCount);
	}
	if (g_radarAftPrevBlipCount && !g_useHardware3D) {
		g_flightDrawPointArrayMaskedFn(&g_radarAftEraseBlips->x, g_radarAftPrevBlipCount);
	}
	if (g_radarAftBlipCount) {
		g_flightDrawPointArrayFn(&g_radarAftDrawBlips->x, g_radarAftBlipCount);
	}

	if (g_players[g_localPlayer].currentTargetObjectIdx != 0xffffu) {
		g_flightDrawRadarTargetMarkerFn();
		g_radarTargetMarkerBackgroundSaved = 1;
	} else {
		g_radarTargetMarkerBackgroundSaved = 0;
	}
	g_radarBlipBufferParity ^= 1u;
}

// FUNCTION: XWA 0x475DB0
void Hud_AddBlipToRadar(uint16_t targetObjIdx) {
	int playerObjIdx;
	int relWorldX;
	int relWorldY;
	int relWorldZ;
	int radarRelX;
	int radarRelY;
	int depth;
	int color;
	char foreRadar;

	playerObjIdx = g_players[g_localPlayer].objectIndex;
	color = 0;
	{
		ObjectRecord* relativeObj = &g_objectTable[targetObjIdx];

		relWorldX = relativeObj->world_x - g_objectTable[playerObjIdx].world_x;
		relWorldY = relativeObj->world_y - g_objectTable[playerObjIdx].world_y;
		relWorldZ = relativeObj->world_z - g_objectTable[playerObjIdx].world_z;
	}
	if (g_objectTable[playerObjIdx].mobj->orientMatrixDirty) {
		FVIEW_calcrotatemove(g_objectTable[playerObjIdx].pitch, g_objectTable[playerObjIdx].yaw,
							 &g_objectTable[playerObjIdx]);
		FVIEW_calcrotateorient(g_objectTable[playerObjIdx].roll, g_objectTable[playerObjIdx].angleD,
							   &g_objectTable[playerObjIdx]);
	}

	if (g_players[g_localPlayer].currentSeatIdx) {
		depth = Math_MulQ15(relWorldX, g_players[g_localPlayer].turretCamMat[0]) +
				Math_MulQ15(relWorldY, g_players[g_localPlayer].turretCamMat[1]) +
				Math_MulQ15(relWorldZ, g_players[g_localPlayer].turretCamMat[2]);
		radarRelX = Math_MulQ15(relWorldX, g_players[g_localPlayer].turretCamMat[3]) +
					Math_MulQ15(relWorldY, g_players[g_localPlayer].turretCamMat[4]) +
					Math_MulQ15(relWorldZ, g_players[g_localPlayer].turretCamMat[5]);
		radarRelY = Math_MulQ15(relWorldX, g_players[g_localPlayer].turretCamMat[6]) +
					Math_MulQ15(relWorldY, g_players[g_localPlayer].turretCamMat[7]) +
					Math_MulQ15(relWorldZ, g_players[g_localPlayer].turretCamMat[8]);
	} else {
		depth = Math_MulQ15(relWorldX, g_objectTable[playerObjIdx].mobj->cachedFwdX) +
				Math_MulQ15(relWorldY, g_objectTable[playerObjIdx].mobj->cachedFwdY) +
				Math_MulQ15(relWorldZ, g_objectTable[playerObjIdx].mobj->cachedFwdZ);
		radarRelX = Math_MulQ15(relWorldX, g_objectTable[playerObjIdx].mobj->cachedSideX) +
					Math_MulQ15(relWorldY, g_objectTable[playerObjIdx].mobj->cachedSideY) +
					Math_MulQ15(relWorldZ, g_objectTable[playerObjIdx].mobj->cachedSideZ);
		radarRelY = -(Math_MulQ15(relWorldX, g_objectTable[playerObjIdx].mobj->cachedUpX) +
					  Math_MulQ15(relWorldY, g_objectTable[playerObjIdx].mobj->cachedUpY) +
					  Math_MulQ15(relWorldZ, g_objectTable[playerObjIdx].mobj->cachedUpZ));
	}

	if (depth < 0) {
		depth = -depth;
		foreRadar = 0;
	} else {
		foreRadar = 1;
	}

	if (g_objectTable[targetObjIdx].mobj == NULL) {
		color = 47;
	} else {
		if (g_objectTable[targetObjIdx].mobj->state == 1) {
			if (((g_missionElapsedClock.subsecondTicks / 4) & 1) != 0) {
				color = 59;
			} else {
				color = 55;
			}
		} else {
			switch ((uint8_t)g_objectTable[targetObjIdx].mobj->iff) {
				case 0:
					color = 63;
					break;
				case 1:
				case 4:
					color = 55;
					break;
				case 2:
					color = 51;
					break;
				case 3:
					color = 59;
					break;
				case 5:
					color = 211;
					break;
				default:
					break;
			}
		}
	}

	pai_ObjectRefUpdateApproxRangeScore(g_players[g_localPlayer].objectIndex, targetObjIdx);
	if ((unsigned int)g_targetRangeScore > 0x1dd36u) {
		if ((uint16_t)color == 47u) {
			color = 45;
		} else if ((uint16_t)color == 211u) {
			color = 213;
		} else {
			color += 0xfffe;
		}
	} else if ((unsigned int)g_targetRangeScore > 0xee9bu) {
		if ((uint16_t)color == 47u) {
			color = 46;
		} else if ((uint16_t)color == 211u) {
			color = 212;
		} else {
			color += 0xffff;
		}
	}

	MATH2_getradarcoord(radarRelX, radarRelY, depth);
	if (foreRadar && g_hudElementEnabled[1].enabled) {
		uint16_t blipX;

#ifdef XWA_MODERN
		uint16_t blipIdx = g_radarForeBlipCount;
		if (blipIdx + 1u < XwaObjectLimits_RadarBlips()) {
			XwaSnapshotHud_NoteRadarBlip(targetObjIdx, g_objectTable[targetObjIdx].objectSignature, 0,
										 targetObjIdx ==
											 (uint16_t)g_players[g_localPlayer].currentTargetObjectIdx,
										 radarx, radary, (uint16_t)color);
		}
		if (targetObjIdx == (uint16_t)g_players[g_localPlayer].currentTargetObjectIdx) {
			XwaSnapshotHud_NoteRadarTargetMarker(0, radarx, radary);
		}
#endif
		blipX = (uint16_t)(g_hudRadarCenterOffsetX + radarx);
		radary = (int16_t)(radary + g_hudRadarCenterY);
		radarx = (int16_t)(radarx + g_hudRadarCenterOffsetX);
		if (radary < 0) {
			radary = 0;
		}
		g_radarForeDrawBlips[g_radarForeBlipCount].x = blipX;
		g_radarForeDrawBlips[g_radarForeBlipCount].y = (uint16_t)radary;
		g_radarForeDrawBlips[g_radarForeBlipCount].color = (uint16_t)color;
		g_radarForeBlipCount += 1;
#ifdef XWA_MODERN
		if (g_radarForeBlipCount == XwaObjectLimits_RadarBlips()) {
			g_radarForeBlipCount = (uint16_t)(XwaObjectLimits_RadarBlips() - 1u);
		}
#else
		if (g_radarForeBlipCount == 48u) {
			g_radarForeBlipCount = 47;
		}
#endif
	} else if (!foreRadar && g_hudElementEnabled[2].enabled) {
#ifdef XWA_MODERN
		uint16_t blipIdx = g_radarAftBlipCount;
		if (blipIdx + 1u < XwaObjectLimits_RadarBlips()) {
			XwaSnapshotHud_NoteRadarBlip(targetObjIdx, g_objectTable[targetObjIdx].objectSignature, 1,
										 targetObjIdx ==
											 (uint16_t)g_players[g_localPlayer].currentTargetObjectIdx,
										 radarx, radary, (uint16_t)color);
		}
		if (targetObjIdx == (uint16_t)g_players[g_localPlayer].currentTargetObjectIdx) {
			XwaSnapshotHud_NoteRadarTargetMarker(1, radarx, radary);
		}
#endif
		radarx = (int16_t)(radarx + g_screenWidth - g_hudRadarCenterOffsetX);
		radary = (int16_t)(radary + g_hudRadarCenterY);
		if (radary < 0) {
			radary = 0;
		}
		g_radarAftDrawBlips[g_radarAftBlipCount].x = (uint16_t)radarx;
		g_radarAftDrawBlips[g_radarAftBlipCount].y = (uint16_t)radary;
		g_radarAftDrawBlips[g_radarAftBlipCount].color = (uint16_t)color;
		g_radarAftBlipCount += 1;
#ifdef XWA_MODERN
		if (g_radarAftBlipCount == XwaObjectLimits_RadarBlips()) {
			g_radarAftBlipCount = (uint16_t)(XwaObjectLimits_RadarBlips() - 1u);
		}
#else
		if (g_radarAftBlipCount == 48u) {
			g_radarAftBlipCount = 47;
		}
#endif
	}

	if ((uint16_t)g_players[g_localPlayer].currentTargetObjectIdx == targetObjIdx) {
		if ((foreRadar && !g_hudElementEnabled[1].enabled) ||
			(!foreRadar && !g_hudElementEnabled[2].enabled)) {
			int invalidCoord = 0xffff;

			g_radarTargetMarkerDrawX = (int16_t)invalidCoord;
			g_radarTargetMarkerDrawY = (int16_t)invalidCoord;
			return;
		}
		g_radarTargetMarkerDrawX = radarx;
		g_radarTargetMarkerDrawY = radary;
	}
}

// FUNCTION: XWA 0x476490
void Hud_UpdateShieldPercentLabels(void) {
	MobileObject** playerMobileObject;
	CraftData* craft;
	int halfMaxShield;
	int shieldFront;
	int shieldRear;
	uint16_t frontPercent;
	uint16_t rearPercent;

	playerMobileObject = &g_objectTable[g_players[g_localPlayer].objectIndex].mobj;
	if (((*playerMobileObject)->pCraft->systemFlags & 1u) == 0) {
		return;
	}

	if (!g_hudShieldPercentLabelsInitialized) {
		g_hudShieldFrontPercentCached = 0xffffu;
		g_hudShieldRearPercentCached = 0xffffu;
		g_hudShieldPercentLabelsInitialized = 1;
	}

	if (((*playerMobileObject)->pCraft->activeHudFeatureMask & 0x20u) == 0) {
		return;
	}
	HUD_PANE_PUSH(XWA_HUD_PANE_LEFT_SUBSYSTEM, 0, 0, (int)(40.0f * g_flightHudScaleFactor),
				  (int)(200.0f * g_flightHudScaleFactor));

	FlightText_SetClipRect(0, 0,
						   (uint16_t)(int)((double)(uint16_t)g_hudShieldPercentTextSurfaceWidth *
										   (double)g_flightHudScaleFactor),
						   (uint16_t)(int)((double)(uint16_t)g_hudShieldPercentTextSurfaceHeight *
										   (double)g_flightHudScaleFactor));
	FlightText_SetFontTier(0);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetColor(0x43u);
	FlightText_SetShadowEnabled(1u);
	FlightText_SetShadowColor(0x40u);

	halfMaxShield = Craft_GetObjectMaxShield((uint16_t)g_players[g_localPlayer].objectIndex) / 2;

	craft = g_objectTable[g_players[g_localPlayer].objectIndex].mobj->pCraft;
	shieldFront = craft->shieldFront;
	if (shieldFront < 0) {
		shieldFront = 0;
	}
	if ((craft->workingSubsystems & 1u) == 0) {
		shieldFront = 0;
	}

	if (shieldFront >= halfMaxShield) {
		frontPercent =
			(uint16_t)MATH2_percentage((uint32_t)(shieldFront - halfMaxShield), (uint32_t)halfMaxShield);
		frontPercent /= 655;
		frontPercent += 100;
	} else {
		frontPercent = (uint16_t)MATH2_percentage((uint32_t)shieldFront, (uint32_t)halfMaxShield);
		(void)MATH2_longfraction(9u, (uint16_t)frontPercent);
		frontPercent = (uint16_t)frontPercent / 655;
	}

	if (frontPercent != g_hudShieldFrontPercentCached || g_useHardware3D) {
		if (g_useHardware3D) {
			FlightText_SetRenderOffset((int16_t)g_hudFrontShieldPercentTextX,
									   (int16_t)g_hudFrontShieldPercentTextY);
		} else {
			FlightSw_SetRenderTarget(hudTex7, (uint16_t)g_hudShieldPercentTextSurfaceWidth,
									 (uint16_t)g_hudShieldPercentTextSurfaceHeight,
									 (uint16_t)g_hudShieldPercentTextSurfaceWidth *
										 g_flight16bppBytesPerPixel);
		}
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}
		FlightText_SetCursor(0, 0);
		FlightText_FormatScratchInt(frontPercent);
		FlightText_AppendScratchChar('%');
		FlightText_DrawStringRightAligned(g_flightTextScratchBuffer);
		g_hudShieldFrontPercentCached = frontPercent;
	}

	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		uint32_t width;

		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
		width = g_hudShieldPercentTextSurfaceWidth;
		Blit16ToFlightSurface(hudTex7, g_flightColorEscapeBypassChar, 0, 0,
							  (uint16_t)g_hudFrontShieldPercentTextX, (uint16_t)g_hudFrontShieldPercentTextY,
							  (uint16_t)width, (uint16_t)g_hudShieldPercentTextSurfaceHeight,
							  width * g_flight16bppBytesPerPixel);
	}

	craft = g_objectTable[g_players[g_localPlayer].objectIndex].mobj->pCraft;
	shieldRear = craft->shieldRear;
	if (shieldRear < 0) {
		shieldRear = 0;
	}
	if ((craft->workingSubsystems & 1u) == 0) {
		shieldRear = 0;
	}

	if (shieldRear >= halfMaxShield) {
		rearPercent =
			(uint16_t)MATH2_percentage((uint32_t)(shieldRear - halfMaxShield), (uint32_t)halfMaxShield);
		rearPercent /= 655;
		rearPercent += 100;
	} else {
		rearPercent = (uint16_t)MATH2_percentage((uint32_t)shieldRear, (uint32_t)halfMaxShield);
		(void)MATH2_longfraction(9u, (uint16_t)rearPercent);
		rearPercent = (uint16_t)rearPercent / 655;
	}

	if (rearPercent != g_hudShieldRearPercentCached || g_useHardware3D) {
		if (g_useHardware3D) {
			FlightText_SetRenderOffset((int16_t)g_hudRearShieldPercentTextX,
									   (int16_t)g_hudRearShieldPercentTextY);
		} else {
			FlightSw_SetRenderTarget(hudTex8, (uint16_t)g_hudShieldPercentTextSurfaceWidth,
									 (uint16_t)g_hudShieldPercentTextSurfaceHeight,
									 (uint16_t)g_hudShieldPercentTextSurfaceWidth *
										 g_flight16bppBytesPerPixel);
		}
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}
		FlightText_SetCursor(0, 0);
		FlightText_FormatScratchInt(rearPercent);
		FlightText_AppendScratchChar('%');
		FlightText_DrawStringRightAligned(g_flightTextScratchBuffer);
		g_hudShieldRearPercentCached = rearPercent;
	}

	FlightText_SetShadowEnabled(0);
	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		uint32_t width;

		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
		width = g_hudShieldPercentTextSurfaceWidth;
		Blit16ToFlightSurface(hudTex8, g_flightColorEscapeBypassChar, 0, 0,
							  (uint16_t)g_hudRearShieldPercentTextX, (uint16_t)g_hudRearShieldPercentTextY,
							  (uint16_t)width, (uint16_t)g_hudShieldPercentTextSurfaceHeight,
							  width * g_flight16bppBytesPerPixel);
	}
	HUD_PANE_POP();
}

// FUNCTION: XWA 0x476940
void Hud_UpdateWarheadCnt(void) {
	CraftData* craft;
	uint16_t objectType;
	int16_t modelIndex;

	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL Craft Data Pointer in UpdateWarheadCnt()!\n");
		return;
	}

	if ((craft->activeHudFeatureMask & 8u) == 0) {
		return;
	}

	if (!craft->warheadLauncherCount) {
		return;
	}

	objectType = g_objectTable[g_players[g_localPlayer].objectIndex].objectType;
	if (!objectType) {
		return;
	}

	modelIndex = GetModelDefIndexFromType(objectType);
	if (modelIndex == -1) {
		return;
	}

	if (g_players[g_localPlayer].selectedWeaponMode != g_hudWeaponModeWarhead) {
		return;
	}

	if ((uint16_t)(g_modelDefs[(uint16_t)modelIndex].warheadLauncherSlotCount[1] +
				   g_modelDefs[(uint16_t)modelIndex].warheadLauncherSlotCount[0]) == 0) {
		return;
	}

	if (!g_players[g_localPlayer].selectedWarhead) {
		Hud_OutputWarheadCount(g_modelDefs[(uint16_t)modelIndex].warheadLauncherFirstSlot[0], 0, 0);
		Hud_OutputWarheadCount(g_modelDefs[(uint16_t)modelIndex].warheadLauncherLastSlot[0], 1, 0);
	} else {
		Hud_OutputWarheadCount(g_modelDefs[(uint16_t)modelIndex].warheadLauncherFirstSlot[1], 2, 1);
		Hud_OutputWarheadCount(g_modelDefs[(uint16_t)modelIndex].warheadLauncherLastSlot[1], 3, 1);
	}
}

// FUNCTION: XWA 0x476AA0
void Hud_OutputWarheadCount(uint16_t warheadSlotIdx, int16_t displaySlot, int16_t warheadBank) {
	int16_t padlockYaw;
	int16_t padlockPitch;
	uint16_t objectType;
	int16_t modelIndex;
	int16_t missileBoatModelIndex;
	uint16_t leftDstX;
	uint16_t rightDstX;
	uint16_t dstY;
	CraftData* craft;
	uint16_t count;
	int16_t highlightTier;
	uint8_t warheadFlags;

	craft = Hud_GetCraftPointer();
	if (craft == NULL) {
		OutputDebugStringA("NULL Craft data pointer in OutputWarheadCount()!\n");
		return;
	}

	padlockYaw = g_players[g_localPlayer].lookYawOffset;
	if (abs(padlockYaw / 182) >= 10) {
		return;
	}

	padlockPitch = g_players[g_localPlayer].lookPitchOffset;
	if (abs(padlockPitch / 182) >= 10) {
		return;
	}

	if (padlockYaw || padlockPitch) {
		int worldZ;

		pai_RotateLocalVectorToWorldScratch(&g_objectTable[g_players[g_localPlayer].objectIndex], 0, 0,
											1000000);
		g_camRelWorldX = g_objectTable[g_players[g_localPlayer].objectIndex].world_x + g_rotatedX;
		g_camRelWorldY = g_objectTable[g_players[g_localPlayer].objectIndex].world_y + g_rotatedY;
		worldZ = g_objectTable[g_players[g_localPlayer].objectIndex].world_z + g_rotatedZ;
		g_camRelWorldX -= g_players[g_localPlayer].viewState.savedTargetX;
		g_camRelWorldY -= g_players[g_localPlayer].viewState.savedTargetY;
		g_camRelWorldZ = worldZ - g_players[g_localPlayer].viewState.savedTargetZ;
		viewX = TRANSFM2_CamMatDotRow0(g_camRelWorldX, g_camRelWorldY, g_camRelWorldZ);
		viewY = TRANSFM2_CamMatDotRow1(g_camRelWorldX, g_camRelWorldY, g_camRelWorldZ);
		viewZ = TRANSFM2_CamMatDotRow2(g_camRelWorldX, g_camRelWorldY, g_camRelWorldZ);
		g_reticleDrawX = TRANSFM2_ProjectScreenX(viewX, viewZ);
		g_reticleDrawY = TRANSFM2_ProjectScreenY(viewY, viewZ);
	}

	objectType = g_objectTable[g_players[g_localPlayer].objectIndex].objectType;
	if (!objectType) {
		return;
	}

	modelIndex = GetModelDefIndexFromType(objectType);
	if (modelIndex == -1) {
		return;
	}

	missileBoatModelIndex = GetModelDefIndexFromType(OBJ_MissileBoat);
	if (missileBoatModelIndex == -1) {
		return;
	}

	leftDstX = (uint16_t)(g_reticleDrawX - g_hudWarheadCountLeftReticleOffsetX);
	rightDstX = (uint16_t)(g_hudWarheadCountRightReticleOffsetX + g_reticleDrawX);
	dstY = (uint16_t)(g_reticleDrawY + g_hudWarheadCountReticleOffsetY);
	if (displaySlot == 0 || displaySlot == 2) {
		if (g_useHardware3D) {
			FlightText_SetRenderOffset((int16_t)(g_reticleDrawX - g_hudWarheadCountLeftReticleOffsetX),
									   (int16_t)(g_reticleDrawY + g_hudWarheadCountReticleOffsetY));
		} else {
			FlightSw_SetRenderTarget(hudTex4, (uint16_t)g_hudReticleWarheadCountSurfaceWidth,
									 (uint16_t)g_hudReticleWarheadCountSurfaceHeight,
									 (uint16_t)g_hudReticleWarheadCountSurfaceWidth *
										 g_flight16bppBytesPerPixel);
		}
	} else if (g_useHardware3D) {
		FlightText_SetRenderOffset((int16_t)(g_hudWarheadCountRightReticleOffsetX + g_reticleDrawX),
								   (int16_t)(g_reticleDrawY + g_hudWarheadCountReticleOffsetY));
	} else {
		FlightSw_SetRenderTarget(hudTex5, (uint16_t)g_hudReticleWarheadCountSurfaceWidth,
								 (uint16_t)g_hudReticleWarheadCountSurfaceHeight,
								 (uint16_t)g_hudReticleWarheadCountSurfaceWidth * g_flight16bppBytesPerPixel);
	}

	craft = g_objectTable[g_players[g_localPlayer].objectIndex].mobj->pCraft;
	count = craft->warheadData[warheadSlotIdx].count;
	if (!count) {
		return;
	}
	HUD_RELATIVE_PANE_PUSH(XWA_HUD_PANE_RETICLE_COUNTS, g_reticleDrawX, g_reticleDrawY,
						   g_hudReticleWarheadCountSurfaceWidth, g_hudReticleWarheadCountSurfaceHeight);

	if (g_players[g_localPlayer].selectedWeaponMode != 1) {
		highlightTier = 1;
	} else if (g_players[g_localPlayer].selectedWarhead != warheadBank) {
		highlightTier = 1;
	} else {
		warheadFlags = craft->warheadLauncherFlags[g_players[g_localPlayer].selectedWarhead];
		if ((warheadFlags & 0x7fu) == 3) {
			highlightTier = 2;
		} else {
			highlightTier = (int16_t)(2 + (((warheadFlags >> 7) == (displaySlot & 1)) ? 0 : -1));
		}
	}

	FlightText_SetClipRect(0, 0, (uint16_t)g_hudReticleWarheadCountSurfaceWidth,
						   (uint16_t)g_hudReticleWarheadCountSurfaceHeight);
	FlightText_SetCursor(0, 0);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	if (!g_useHardware3D) {
		g_flightFillClipRectFn();
	}
	if (highlightTier == 2) {
		FlightText_SetColor(0x52u);
	} else {
		FlightText_SetColor(0x4Au);
	}
	g_flightTextShadowEnabled = 0;
	FlightText_SetFontTier(0);
	if (modelIndex != missileBoatModelIndex) {
		FlightText_DrawDecimalNumber(count, 1u, 1u);
	} else {
		FlightText_DrawDecimalNumber(count, 2u, 1u);
	}

	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
		if (displaySlot == 0 || displaySlot == 2) {
			uint16_t surfaceWidth;
			uint16_t sourcePitch;

			surfaceWidth = (uint16_t)g_hudReticleWarheadCountSurfaceWidth;
			sourcePitch = (uint16_t)(surfaceWidth * g_flight16bppBytesPerPixel);
			Blit16ToFlightSurface(hudTex4, g_flightColorEscapeBypassChar, 0, 0, leftDstX, dstY, surfaceWidth,
								  (uint16_t)g_hudReticleWarheadCountSurfaceHeight, sourcePitch);
		} else {
			uint16_t surfaceWidth;
			uint16_t sourcePitch;

			surfaceWidth = (uint16_t)g_hudReticleWarheadCountSurfaceWidth;
			sourcePitch = (uint16_t)(surfaceWidth * g_flight16bppBytesPerPixel);
			Blit16ToFlightSurface(hudTex5, g_flightColorEscapeBypassChar, 0, 0, rightDstX, dstY, surfaceWidth,
								  (uint16_t)g_hudReticleWarheadCountSurfaceHeight, sourcePitch);
		}
	}
	HUD_PANE_POP();
}

// FUNCTION: XWA 0x476FB0
void Hud_UpdateThreatIndicators(void) {
	uint16_t laserThreatState;
	uint16_t turretThreatState;
	uint16_t beamThreatState;
	int localPlayerObjIdx;
	uint32_t objectIdx;
	int cannonIdx;
	int laserSlotIdx;

	if (g_players[g_localPlayer].hyperspacePhase != PLAYER_HYPERSPACE_PHASE_NONE) {
		return;
	}

	localPlayerObjIdx = g_players[g_localPlayer].objectIndex;
	laserThreatState = 0;
	turretThreatState = 0;
	beamThreatState = 0;
	for (objectIdx = g_activeRegionObjectSlotStart; objectIdx < g_activeRegionCraftObjectSlotEnd;
		 ++objectIdx) {
		MobileObject* mobj;
		CraftData* craft;

		if (g_objectTable[objectIdx].objectType == OBJ_None) {
			continue;
		}

		mobj = g_objectTable[objectIdx].mobj;
		if (mobj->state != 0) {
			continue;
		}

		craft = mobj->pCraft;
		if (craft->workingSubsystems == 0 || craft->craftState != CRAFT_STATE_NORMAL) {
			continue;
		}

		if (g_objectTable[objectIdx].playerOwnerIdx == -1) {
			AiController* ai;

			ai = pai_GetEffectiveAIController(craft);
			if (ai->targetObjIdx == localPlayerObjIdx && (ai->maneuverMode == 12 || ai->maneuverMode == 23)) {
				for (cannonIdx = 0; cannonIdx < craft->cannonClassCount; ++cannonIdx) {
					if ((craft->laserProjectileTypeId[cannonIdx] == OBJ_LaserImperial ||
						 craft->laserProjectileTypeId[cannonIdx] == OBJ_LaserRebel) &&
						craft->laserLinkMode[cannonIdx] != 0) {
						laserThreatState = 1;
					}
				}

				if (craft->beamActive != 0 && craft->beamPresent != 0) {
					uint8_t beamTypeId;

					beamTypeId = craft->beamTypeId;
					if (beamTypeId > 0u) {
						if (beamTypeId < 3u) {
							beamThreatState = beamTypeId;
						}
					}
				}
			}
		} else {
			int playerOwnerIdx;
			CraftData* localCraft;

			localCraft = g_objectTable[localPlayerObjIdx].mobj->pCraft;
			if (localCraft->lastAttackerObjIdx == objectIdx) {
				int currentSeconds;

				currentSeconds =
					Mission_GameTimeToSeconds(g_missionElapsedClock.hours, g_missionElapsedClock.minutes,
											  g_missionElapsedClock.seconds);
				if ((uint16_t)currentSeconds - localCraft->lastHitTimestamp < 5) {
					laserThreatState = 1;
				}
			}

			playerOwnerIdx = g_objectTable[objectIdx].playerOwnerIdx;
			if ((uint16_t)g_players[playerOwnerIdx].currentTargetObjectIdx == localPlayerObjIdx &&
				g_players[playerOwnerIdx].selectedWeaponMode == 0) {
				pai_ObjectRefUpdateApproxRangeScore(objectIdx, (unsigned int)localPlayerObjIdx);
				if ((unsigned int)g_targetRangeScore < 0x10000u &&
					Targeting_ScoreCandidate(localPlayerObjIdx, 0, playerOwnerIdx, 0xffffu)) {
					laserThreatState = 1;
				}
			}

			if ((uint16_t)g_players[playerOwnerIdx].currentTargetObjectIdx == localPlayerObjIdx) {
				if (craft->beamActive != 0 && craft->beamPresent != 0) {
					uint8_t beamTypeId;

					beamTypeId = craft->beamTypeId;
					if (beamTypeId > 0u) {
						if (beamTypeId < 3u) {
							beamThreatState = beamTypeId;
						}
					}
				}
			}
		}

		if (g_missionFlightGroups[g_objectTable[objectIdx].flightGroupIdx].fg.status1 == 5) {
			continue;
		}

		{
			char alreadyCheckedLaserVoice;

			alreadyCheckedLaserVoice = 0;
			if (g_objectTable[objectIdx].genusId == GENUS_Fighter) {
				alreadyCheckedLaserVoice = 1;
			}
			for (laserSlotIdx = 0; laserSlotIdx < craft->laserSlotCount; ++laserSlotIdx) {
				uint8_t meshIdx;

				if (craft->warheadData[laserSlotIdx].weaponType < 4u) {
					continue;
				}

				if (!alreadyCheckedLaserVoice) {
					if ((unsigned int)(g_gameTime - g_panelLastLaserThreatVoiceTime) > 0xec0u &&
						Object_IsHostileToTeam((uint16_t)objectIdx,
											   (uint16_t)g_players[g_localPlayer].playerIff)) {
						pai_ObjectRefDirectionToObjectRef(objectIdx,
														  (unsigned int)g_players[g_localPlayer].objectIndex);
						if ((int)trig2_polardistance < 40960) {
							g_panelLastLaserThreatVoiceTime = g_gameTime;
							fsfx_speakorderack(g_localPlayer, -1, 25, 6,
											   (unsigned int)g_players[g_localPlayer].objectIndex, 0x6000u);
						}
					}
					alreadyCheckedLaserVoice = 1;
				}

				if ((uint16_t)craft->warheadData[laserSlotIdx].turretTargetObjIdx == localPlayerObjIdx) {
					meshIdx = g_modelDefs[craft->modelDefIndex].weaponHardpoints[laserSlotIdx].meshIdx;
					if (craft->componentHp[meshIdx] != 0) {
						turretThreatState = 1;
					}
				}
			}
		}

		if (craft->beamTypeId == 1 && (unsigned int)(g_gameTime - g_panelLastBeamThreatVoiceTime) > 0xec0u &&
			Object_IsHostileToTeam((uint16_t)objectIdx, (uint16_t)g_players[g_localPlayer].playerIff)) {
			pai_ObjectRefDirectionToObjectRef(objectIdx, (unsigned int)g_players[g_localPlayer].objectIndex);
			if ((int)trig2_polardistance < 0x8000) {
				g_panelLastBeamThreatVoiceTime = g_gameTime;
				fsfx_speakorderack(g_localPlayer, -1, 25, 5,
								   (unsigned int)g_players[g_localPlayer].objectIndex, 0xc000u);
			}
		}

		if (craft->beamActive != 0 && craft->beamPresent != 0 &&
			(uint16_t)craft->beamTargetObjIdx == localPlayerObjIdx) {
			uint8_t beamTypeId;

			beamTypeId = craft->beamTypeId;
			if (beamTypeId > 0u) {
				if (beamTypeId < 3u) {
					beamThreatState = beamTypeId;
				}
			}
		}
	}

	if (g_useHardware3D) {
		Hud_DrawThreatIndicator3D(g_hudThreatIndicatorSlotLaser, laserThreatState);
		Hud_DrawThreatIndicator3D(g_hudThreatIndicatorSlotTurret, turretThreatState);
		Hud_DrawThreatIndicator3D(g_hudThreatIndicatorSlotBeam, (uint16_t)beamThreatState);
	} else {
		Hud_DrawThreatIndicator2D(g_hudThreatIndicatorSlotLaser, laserThreatState);
		Hud_DrawThreatIndicator2D(g_hudThreatIndicatorSlotTurret, turretThreatState);
		Hud_DrawThreatIndicator2D(g_hudThreatIndicatorSlotBeam, (uint16_t)beamThreatState);
	}

	FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_BEAM_WARNING, (uint16_t)beamThreatState);
	if (g_incomingMissileWarningFlashActive) {
		if (g_useHardware3D) {
			Hud_DrawThreatIndicator3D(g_hudThreatIndicatorSlotWarhead, 2);
		} else {
			Hud_DrawThreatIndicator2D(g_hudThreatIndicatorSlotWarhead, 2);
		}

		++g_incomingMissileWarningFlashFrame;
		if (g_incomingMissileWarningFlashFrame == 4) {
			g_incomingMissileWarningFlashFrame = 0;
			g_incomingMissileWarningFlashActive = 0;
		}
	} else if (g_useHardware3D) {
		Hud_DrawThreatIndicator3D(g_hudThreatIndicatorSlotWarhead, g_incomingMissileWarningState);
	} else {
		Hud_DrawThreatIndicator2D(g_hudThreatIndicatorSlotWarhead, g_incomingMissileWarningState);
	}

	FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_WARHEAD_LOCK, g_incomingMissileWarningState);
	{
		CraftData* localCraft;
		uint32_t hullDamageBucket;
		uint32_t hullDivisor;
		uint32_t shieldTotal;

		localCraft = g_objectTable[g_players[g_localPlayer].objectIndex].mobj->pCraft;
		shieldTotal = localCraft->shieldFront + localCraft->shieldRear;
		hullDivisor = localCraft->hullMax / 3u;
		if (hullDivisor == 0) {
			hullDamageBucket = 2;
		} else {
			hullDamageBucket = localCraft->hullDamage / hullDivisor;
		}

		if (shieldTotal < 0x64u && hullDamageBucket == 2) {
			FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HULL_CRITICAL, 1);
		} else {
			FlightLight_SetCockpitLightEnabled(COCKPIT_LIGHT_HULL_CRITICAL, 0);
		}
	}
}

// FUNCTION: XWA 0x477600
void Hud_DrawThreatIndicator2D(HudThreatIndicatorSlot indicatorSlot, int state) {
	uint8_t laserMode;
	int frameOffset;
	int16_t drawX;
	int16_t drawY;

	laserMode = 0;
	if (g_players[g_localPlayer].selectedWeaponMode == 0) {
		laserMode = 1;
	}

	if (abs(g_players[g_localPlayer].lookYawOffset / 182) < 45 &&
		abs(g_players[g_localPlayer].lookPitchOffset / 182) < 45) {
		if (indicatorSlot == g_hudThreatIndicatorSlotLaser) {
			if (state != 0) {
				frameOffset = 100;
			} else {
				frameOffset = 0;
			}
			if (laserMode) {
				Hud_SetupResourceData(10000, frameOffset + 10700);
				drawX = g_reticleCenterX - (g_curImageWidth >> 1) - 18;
				drawY = g_reticleCenterY - (g_curImageHeight >> 1) - 28;
			} else {
				Hud_SetupResourceData(10000, frameOffset + 11600);
				drawX = g_reticleCenterX - (g_curImageWidth >> 1) - 19;
				drawY = g_reticleCenterY - (g_curImageHeight >> 1) - 34;
			}
			drawX += g_reticleDrawX - g_reticleCenterX;
			drawY += g_reticleDrawY - g_reticleCenterY;
			Hud_DrawImageToDIB(drawX, drawY);
		}
		if (indicatorSlot == g_hudThreatIndicatorSlotTurret) {
			if (state != 0) {
				frameOffset = 100;
			} else {
				frameOffset = 0;
			}
			if (laserMode) {
				Hud_SetupResourceData(10000, frameOffset + 10900);
				drawX = g_reticleCenterX - (g_curImageWidth >> 1) - 8;
				drawY = g_reticleCenterY - (g_curImageHeight >> 1) - 33;
			} else {
				Hud_SetupResourceData(10000, frameOffset + 11800);
				drawX = g_reticleCenterX - (g_curImageWidth >> 1) - 6;
				drawY = g_reticleCenterY - (g_curImageHeight >> 1) - 32;
			}
			drawX += g_reticleDrawX - g_reticleCenterX;
			drawY += g_reticleDrawY - g_reticleCenterY;
			Hud_DrawImageToDIB(drawX, drawY);
		}
		if (indicatorSlot == g_hudThreatIndicatorSlotBeam) {
			if (state != 0) {
				frameOffset = 100;
			} else {
				frameOffset = 0;
			}
			if (laserMode) {
				Hud_SetupResourceData(10000, frameOffset + 11100);
				drawX = g_reticleCenterX - (g_curImageWidth >> 1) + 9;
				drawY = g_reticleCenterY - (g_curImageHeight >> 1) - 33;
			} else {
				Hud_SetupResourceData(10000, frameOffset + 12000);
				drawX = g_reticleCenterX - (g_curImageWidth >> 1) + 7;
				drawY = g_reticleCenterY - (g_curImageHeight >> 1) - 32;
			}
			drawX += g_reticleDrawX - g_reticleCenterX;
			drawY += g_reticleDrawY - g_reticleCenterY;
			Hud_DrawImageToDIB(drawX, drawY);
		}
		if (indicatorSlot == g_hudThreatIndicatorSlotWarhead) {
			if (state == 0) {
				frameOffset = 0;
			} else if (state == 1) {
				frameOffset = 100;
			} else {
				frameOffset = 200;
			}
			if (laserMode) {
				Hud_SetupResourceData(10000, frameOffset + 11300);
				drawX = g_reticleCenterX - (g_curImageWidth >> 1) + 19;
				drawY = g_reticleCenterY - (g_curImageHeight >> 1) - 28;
			} else {
				Hud_SetupResourceData(10000, frameOffset + 12200);
				drawX = g_reticleCenterX - (g_curImageWidth >> 1) + 19;
				drawY = g_reticleCenterY - (g_curImageHeight >> 1) - 34;
			}
			drawX += g_reticleDrawX - g_reticleCenterX;
			drawY += g_reticleDrawY - g_reticleCenterY;
			Hud_DrawImageToDIB(drawX, drawY);
		}
	}
}

// FUNCTION: XWA 0x477E50
void Hud_DrawThreatIndicator3D(HudThreatIndicatorSlot indicatorSlot, int state) {
	enum {
		HUD_THREAT_LASER_MODE_LASER_FRAME = 15,
		HUD_THREAT_LASER_MODE_TURRET_FRAME = 16,
		HUD_THREAT_LASER_MODE_BEAM_FRAME = 17,
		HUD_THREAT_LASER_MODE_WARHEAD_FRAME = 18,
		HUD_THREAT_WARHEAD_MODE_LASER_FRAME = 19,
		HUD_THREAT_WARHEAD_MODE_TURRET_FRAME = 20,
		HUD_THREAT_WARHEAD_MODE_BEAM_FRAME = 21,
		HUD_THREAT_WARHEAD_MODE_WARHEAD_FRAME = 22
	};

	const int alertColor = (int)0xff10bc00u;
	const int warheadWarnColor = (int)0xfffcd400u;
	const int warheadLockColor = (int)0xffff0000u;
	FlightTexQuad quad;
	int localPlayer;
	uint8_t laserMode;
	int color;

#ifdef XWA_MODERN
	XwaSnapshotHud_NoteThreat((int)indicatorSlot, state);
#endif

	quad.depthZ = 1;
	quad.screenX = 0;
	quad.screenY = 0;
	quad.rotationAngle = 0;
	laserMode = 0;
	{
		float scaledSize = g_flightHudScaleFactor;

		scaledSize *= g_hudQuadBaseSize;
		quad.screenSize = (uint16_t)(int)scaledSize;
	}

	localPlayer = g_localPlayer;
	if (g_players[localPlayer].selectedWeaponMode == 0) {
		laserMode = 1;
	}
	if (abs(g_players[localPlayer].lookYawOffset / 182) >= 45 ||
		abs(g_players[localPlayer].lookPitchOffset / 182) >= 45) {
		return;
	}

	if (indicatorSlot == g_hudThreatIndicatorSlotLaser) {
		if (state == 0) {
			color = (int)g_hudColors[0];
		} else {
			color = alertColor;
		}
		if (laserMode) {
			quad.screenX = g_reticleDrawX - (uint16_t)g_hudLaserThreatSlot0OffsetX;
			quad.screenY = g_screenHeight + (uint16_t)g_hudLaserThreatSlot0OffsetY - g_reticleDrawY;
			FeDiskIo_SelectTextureFrame(OBJ_HudTextureGroup12000, HUD_THREAT_LASER_MODE_LASER_FRAME, 256);
		} else {
			quad.screenX = g_reticleDrawX - (uint16_t)g_hudWarheadThreatSlot0OffsetX;
			quad.screenY = g_screenHeight + (uint16_t)g_hudWarheadThreatSlot0OffsetY - g_reticleDrawY;
			FeDiskIo_SelectTextureFrame(OBJ_HudTextureGroup12000, HUD_THREAT_WARHEAD_MODE_LASER_FRAME, 256);
		}
		RenderQuad_DrawModelTexture(OBJ_HudTextureGroup12000, &quad, color);
	}

	if (indicatorSlot == g_hudThreatIndicatorSlotTurret) {
		if (state == 0) {
			color = (int)g_hudColors[0];
		} else {
			color = alertColor;
		}
		if (laserMode) {
			quad.screenX = g_reticleDrawX - (uint16_t)g_hudLaserThreatSlot1OffsetX;
			quad.screenY = g_screenHeight + (uint16_t)g_hudLaserThreatSlot1OffsetY - g_reticleDrawY;
			FeDiskIo_SelectTextureFrame(OBJ_HudTextureGroup12000, HUD_THREAT_LASER_MODE_TURRET_FRAME, 256);
		} else {
			quad.screenX = g_reticleDrawX - (uint16_t)g_hudWarheadThreatSlot1OffsetX;
			quad.screenY = g_screenHeight + (uint16_t)g_hudWarheadThreatSlot1OffsetY - g_reticleDrawY;
			FeDiskIo_SelectTextureFrame(OBJ_HudTextureGroup12000, HUD_THREAT_WARHEAD_MODE_TURRET_FRAME, 256);
		}
		RenderQuad_DrawModelTexture(OBJ_HudTextureGroup12000, &quad, color);
	}

	if (indicatorSlot == g_hudThreatIndicatorSlotBeam) {
		if (state == 0) {
			color = (int)g_hudColors[0];
		} else {
			color = alertColor;
		}
		if (laserMode) {
			int reticleY = g_reticleDrawY;

			quad.screenX = g_reticleDrawX + (uint16_t)g_hudLaserThreatSlot2OffsetX;
			quad.screenY = g_screenHeight + (uint16_t)g_hudLaserThreatSlot2OffsetY - reticleY;
			FeDiskIo_SelectTextureFrame(OBJ_HudTextureGroup12000, HUD_THREAT_LASER_MODE_BEAM_FRAME, 256);
		} else {
			quad.screenX = (uint16_t)g_hudWarheadThreatSlot2OffsetX;
			quad.screenX += g_reticleDrawX;
			quad.screenY = g_screenHeight + (uint16_t)g_hudWarheadThreatSlot2OffsetY - g_reticleDrawY;
			FeDiskIo_SelectTextureFrame(OBJ_HudTextureGroup12000, HUD_THREAT_WARHEAD_MODE_BEAM_FRAME, 256);
		}
		RenderQuad_DrawModelTexture(OBJ_HudTextureGroup12000, &quad, color);
	}

	if (indicatorSlot == g_hudThreatIndicatorSlotWarhead) {
		if (state == 0) {
			color = (int)g_hudColors[0];
		} else if (state == 1) {
			color = warheadWarnColor;
		} else {
			color = warheadLockColor;
		}

		if (laserMode) {
			quad.screenX = (uint16_t)g_hudLaserThreatSlot3OffsetX;
			quad.screenX += g_reticleDrawX;
			quad.screenY = g_screenHeight + (uint16_t)g_hudLaserThreatSlot3OffsetY - g_reticleDrawY;
			FeDiskIo_SelectTextureFrame(OBJ_HudTextureGroup12000, HUD_THREAT_LASER_MODE_WARHEAD_FRAME, 256);
		} else {
			quad.screenX = g_reticleDrawX + (uint16_t)g_hudWarheadThreatSlot3OffsetX;
			quad.screenY = g_screenHeight + (uint16_t)g_hudWarheadThreatSlot3OffsetY - g_reticleDrawY;
			FeDiskIo_SelectTextureFrame(OBJ_HudTextureGroup12000, HUD_THREAT_WARHEAD_MODE_WARHEAD_FRAME, 256);
		}
		RenderQuad_DrawModelTexture(OBJ_HudTextureGroup12000, &quad, color);
	}
}

// FUNCTION: XWA 0x478200
void Hud_DrawCMD3D(void) {
	enum {
		HUD_CMD_FRAME_OBJECT_TYPE = OBJ_HudTextureGroup12000,
		HUD_CMD_FRAME_TEXTURE_FRAME = 11,
		HUD_CMD_FRAME_BASE_SIZE = 256,
		HUD_CMD_FRAME_D3D_FLAGS = 0x9612
	};

	FlightTexQuad quad;
	CraftData* craft;
	ObjectTypeInfo* objectTypeInfo;
	TexLevel* texLevel;

	craft = NULL;
	quad.screenX = 0;
	quad.screenY = 0;
	quad.depthZ = 0x10000000;
	quad.rotationAngle = 0;
	quad.screenSize = HUD_CMD_FRAME_BASE_SIZE;

	if (!g_hudElementEnabled[0].enabled && !g_inHangarReady) {
		return;
	}

	if (!g_players[g_localPlayer].mapCameraState) {
		craft = Hud_GetCraftPointer();
		if (craft == NULL) {
			OutputDebugStringA("NULL craft data pointer in DrawCMD3D()!\n");
			return;
		}
	}

	quad.screenSize = (uint16_t)(int)((double)quad.screenSize * (double)g_flightHudScaleFactor);
	if (g_players[g_localPlayer].mapCameraState) {
		FeDiskIo_SelectTextureFrame(HUD_CMD_FRAME_OBJECT_TYPE, HUD_CMD_FRAME_TEXTURE_FRAME,
									HUD_CMD_FRAME_BASE_SIZE);
	} else {
		if ((craft->activeHudFeatureMask & 1u) != 0) {
			FeDiskIo_SelectTextureFrame(HUD_CMD_FRAME_OBJECT_TYPE, HUD_CMD_FRAME_TEXTURE_FRAME,
										HUD_CMD_FRAME_BASE_SIZE);
		} else {
			FeDiskIo_SelectTextureFrame(HUD_CMD_FRAME_OBJECT_TYPE, HUD_CMD_FRAME_TEXTURE_FRAME,
										HUD_CMD_FRAME_BASE_SIZE);
		}
	}

	objectTypeInfo = &g_objectTypes[HUD_CMD_FRAME_OBJECT_TYPE];
	texLevel = objectTypeInfo->curTexLevel;
	if ((objectTypeInfo->assetFlags & (OBJECT_TYPE_ASSET_TEXTURE_DRAW | OBJECT_TYPE_ASSET_TEXTURE_READY)) ==
			0 ||
		texLevel == NULL) {
		return;
	}

	quad.screenX = (uint16_t)g_hudCenterX;
	quad.screenY = (uint16_t)g_hudCmdFrameY;
	texLevel->argbColor = g_hudColors[0];
	if ((uint8_t)g_flightConfPowerVr) {
		quad.depthZ = 1;
	}

	RenderQuad_DrawRotatedSprite(&quad, texLevel, HUD_CMD_FRAME_D3D_FLAGS);
}

// FUNCTION: XWA 0x478360
void Hud_DrawHudTargetInsetIfEnabled(int playerIdx) {
	uint16_t insetHeight;
	uint16_t insetWidth;
	uint16_t insetY;
	uint16_t insetX;

	insetX = g_hudCenterX;
	insetY = g_screenHeight;
	insetWidth = g_hudTargetInsetWidth;
	insetHeight = g_hudTargetInsetHeight;
	insetX -= insetWidth >> 1;
	insetY -= insetHeight;

	if (!HUD_VISIBLE() || !g_hudElementEnabled[0].enabled || playerIdx != g_localPlayer ||
		(!g_inHangarReady && (g_players[g_localPlayer].regionSessionId || g_flightMissionEndPending)) ||
		g_players[g_localPlayer].hyperspacePhase != PLAYER_HYPERSPACE_PHASE_NONE) {
		return;
	}

	if (g_players[playerIdx].mapCameraState) {
		if (g_players[playerIdx].currentTargetObjectIdx == 0xffffu) {
			return;
		}
		Hud_Update3DCrt((uint16_t)insetX, (uint16_t)insetY, insetWidth, (uint16_t)insetHeight, 1);
		return;
	}

#ifdef XWA_MODERN
	/* The exterior HUD uses the cockpit's HUD view state, so the CMD shows the
	   target there too. */
	if ((XwaExteriorHud_HudViewState(playerIdx) == 19 || XwaExteriorHud_HudViewState(playerIdx) == 0) &&
#else
	if ((g_players[playerIdx].viewState.hudStateLive == 19 ||
		 g_players[playerIdx].viewState.hudStateLive == 0) &&
#endif
		(!g_players[playerIdx].mfd.enabled[0] || g_inHangarReady) &&
		(g_players[playerIdx].currentTargetObjectIdx != 0xffffu || g_inHangarReady)) {
		CraftData* craft;

		craft = g_objectTable[g_players[playerIdx].objectIndex].mobj->pCraft;
		if ((craft->activeHudFeatureMask & 1u) != 0) {
			Hud_Update3DCrt((uint16_t)insetX, (uint16_t)insetY, insetWidth, (uint16_t)insetHeight, 1);
			return;
		}
	}
}

// FUNCTION: XWA 0x478490
void Hud_Update3DCrt(uint16_t x, uint16_t y, uint16_t width, uint16_t height, int unused) {
	uint16_t targetObjIdx;
	int savedProjOffsetY;
	int savedTargetX;
	int savedTargetY;
	int savedTargetZ;
	int relX;
	int relY;
	int relZ;
	int componentRelX;
	int componentRelY;
	int componentRelZ;
#ifdef XWA_MODERN
	XwaHudCrt capturedCrt;
#endif

	componentRelX = 0;
	componentRelY = 0;
	componentRelZ = 0;
#ifdef XWA_MODERN
	memset(&capturedCrt, 0, sizeof capturedCrt);
#endif
	if (g_inHangarReady) {
		targetObjIdx = g_players[g_localPlayer].objectIndex;
	} else {
		targetObjIdx = g_players[g_localPlayer].currentTargetObjectIdx;
	}

	if (g_objectTable[targetObjIdx].objectType != 0) {
		unsigned int baseOffset;

		savedProjOffsetY = g_projOffsetY;
		savedTargetX = g_players[g_localPlayer].viewState.savedTargetX;
		savedTargetY = g_players[g_localPlayer].viewState.savedTargetY;
		savedTargetZ = g_players[g_localPlayer].viewState.savedTargetZ;
		g_projOffsetY = 0;
		g_projOffsetYf = 0.0f;

		baseOffset = (unsigned int)g_flightComputePixelOffsetFn(x, y);
		PushFlightViewport(width, height, unused, baseOffset);
#ifdef XWA_MODERN
		g_hudCrtCameraDistance = 0;
#endif
		Hud_PointCamera(targetObjIdx, 1, g_localPlayer);

#ifdef XWA_MODERN
		capturedCrt.visible = 1;
		capturedCrt.self_view = (uint8_t)(g_inHangarReady != 0);
		capturedCrt.map_view = (uint8_t)(g_players[g_localPlayer].mapCameraState != 0);
		capturedCrt.target_slot = targetObjIdx;
		capturedCrt.target_signature = g_objectTable[targetObjIdx].objectSignature;
		capturedCrt.target_hostile =
			(uint8_t)(Object_IsHostileToTeam(targetObjIdx, g_players[g_localPlayer].playerIff) != 0);
		capturedCrt.selected_component = (uint16_t)g_players[g_localPlayer].selectedTargetComponent;
		capturedCrt.projectile_exclude_slots[0] = 0xffffu;
		capturedCrt.projectile_exclude_slots[1] = 0xffffu;
		if (!g_replayViewMode) {
			if (!HUD_EXTERIOR_HIDES_HUD()) {
				capturedCrt.projectile_exclude_slots[0] =
					(uint16_t)g_players[g_localPlayer].viewState.cameraFocusObjIdx;
			}
			if (g_filmPlaybackMode && g_filmOverlayActive == 1 &&
				!g_filmOverlayViewState.externalCameraActive) {
				capturedCrt.projectile_exclude_slots[1] = (uint16_t)g_filmOverlayViewState.cameraFocusObjIdx;
			}
		}
		capturedCrt.classic_viewport_w = width;
		capturedCrt.classic_viewport_h = height;
		capturedCrt.proj_aspect_y_q16 = g_projAspectY;
		/* The remaster draws the CMD with its own projection, not
		   g_projScaleInt. See XWA_FLIGHT_SCREEN_CMD_PROJ_SCALE. */
		capturedCrt.proj_scale = XWA_FLIGHT_SCREEN_CMD_PROJ_SCALE;
		capturedCrt.camera_distance = g_hudCrtCameraDistance;
		capturedCrt.camera_back_step[0] = worldlocx - g_players[g_localPlayer].viewState.savedTargetX;
		capturedCrt.camera_back_step[1] = worldlocy - g_players[g_localPlayer].viewState.savedTargetY;
		capturedCrt.camera_back_step[2] = worldlocz - g_players[g_localPlayer].viewState.savedTargetZ;
		capturedCrt.camera_rows_q15[0] = g_camMatR0_X;
		capturedCrt.camera_rows_q15[1] = g_camMatR0_Y;
		capturedCrt.camera_rows_q15[2] = g_camMatR0_Z;
		capturedCrt.camera_rows_q15[3] = g_camMatR1_X;
		capturedCrt.camera_rows_q15[4] = g_camMatR1_Y;
		capturedCrt.camera_rows_q15[5] = g_camMatR1_Z;
		capturedCrt.camera_rows_q15[6] = g_camMatR2_X;
		capturedCrt.camera_rows_q15[7] = g_camMatR2_Y;
		capturedCrt.camera_rows_q15[8] = g_camMatR2_Z;
#endif

		g_unusedFlightRenderColorByte = 48;
		g_sceneBypassCockpitMask = 1;
		RenderScene_Initialize(1);
		g_sceneBillboardQueueCount = 0;

		relX = worldlocx - g_players[g_localPlayer].viewState.savedTargetX;
		relY = worldlocy - g_players[g_localPlayer].viewState.savedTargetY;
		relZ = worldlocz - g_players[g_localPlayer].viewState.savedTargetZ;
		g_sceneBypassCockpitMask = 0;
		g_camRelWorldX = relX;
		g_camRelWorldY = relY;
		g_camRelWorldZ = relZ;

		if (g_players[g_localPlayer].hyperspaceRuntime.targetBoxEnabled &&
			targetObjIdx >= g_activeRegionObjectSlotStart &&
			targetObjIdx < g_activeRegionCraftObjectSlotEnd) {
			ObjectRecord* obj;
			uint16_t componentIdx;

			obj = &g_objectTable[targetObjIdx];
			componentIdx = (uint16_t)g_players[g_localPlayer].selectedTargetComponent;
#ifdef XWA_MODERN
			capturedCrt.component_focus[0] = ModelMesh_GetComponentFocusX(obj->objectType, componentIdx);
			capturedCrt.component_focus[1] = ModelMesh_GetComponentFocusY(obj->objectType, componentIdx);
			capturedCrt.component_focus[2] = ModelMesh_GetComponentFocusZ(obj->objectType, componentIdx);
#endif
			g_rotatedX = ModelMesh_GetComponentFocusX(obj->objectType, componentIdx);
			g_rotatedY = ModelMesh_GetComponentFocusZ(obj->objectType, componentIdx);
			g_rotatedZ = -ModelMesh_GetComponentFocusY(obj->objectType, componentIdx);
			pai_RotateLocalVectorToWorldScratch(obj, g_rotatedX, g_rotatedY, g_rotatedZ);
			componentRelX = worldlocx + g_rotatedX - g_players[g_localPlayer].viewState.savedTargetX;
			componentRelY = worldlocy + g_rotatedY - g_players[g_localPlayer].viewState.savedTargetY;
			componentRelZ = worldlocz + g_rotatedZ - g_players[g_localPlayer].viewState.savedTargetZ;
			relX = g_camRelWorldX;
			relY = g_camRelWorldY;
			relZ = g_camRelWorldZ;
		}

		viewX = TRANSFM2_CamMatDotRow0(relX, relY, relZ);
		viewY = TRANSFM2_CamMatDotRow1(g_camRelWorldX, g_camRelWorldY, g_camRelWorldZ);
		viewZ = TRANSFM2_CamMatDotRow2(g_camRelWorldX, g_camRelWorldY, g_camRelWorldZ);

		{
			ObjectRecord* targetObj;
			MobileObject* targetMobj;

			targetObj = &g_objectTable[targetObjIdx];
			targetMobj = targetObj->mobj;
			if (targetMobj != NULL) {
				switch (targetObj->genusId) {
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
					case GENUS_Rubble:
						g_curCraft = targetMobj->pCraft;
						FVIEW_SetObjectTransform(targetObj->roll, targetObj->pitch, targetObj->yaw,
												 targetObj->angleD, targetObj);
						FlightLight_SetupTargetInsetObjectLighting(targetObjIdx);
						Damage_QueueCraftBillboards(targetObjIdx);
						RenderScene_DrawObjectModel(targetObj);
						break;

					case GENUS_PlayerProjectile:
					case GENUS_NpcProjectile:
						g_curCraft = NULL;
						FVIEW_SetObjectTransform(targetObj->roll, targetObj->pitch, targetObj->yaw,
												 targetObj->angleD, targetObj);
						RenderBillboard_DrawRollAlignedObjectModel(targetObjIdx);
						break;

					case GENUS_SalvageJunk:
						g_curCraft = NULL;
						FVIEW_SetObjectTransform(targetObj->roll, targetObj->pitch, targetObj->yaw,
												 targetObj->angleD, targetObj);
						FlightLight_SetupTargetInsetObjectLighting(targetObjIdx);
						Damage_QueueCraftBillboards(targetObjIdx);
						RenderScene_DrawObjectModel(targetObj);
						break;

					default:
						break;
				}

				if (g_curCraft != NULL) {
					uint16_t carriedObjIdx;

					carriedObjIdx = g_curCraft->carriedObjectIndex;
					if (carriedObjIdx != 0xffffu && carriedObjIdx != g_players[g_localPlayer].objectIndex) {
						MobileObject* carriedMobj;

						if (g_objectTable[carriedObjIdx].objectType != 0) {
							carriedMobj = g_objectTable[carriedObjIdx].mobj;
							if (carriedMobj != NULL) {
								g_curCraft = carriedMobj->pCraft;
								if (g_curCraft != NULL) {
									FVIEW_SetObjectTransform(
										g_objectTable[carriedObjIdx].roll, g_objectTable[carriedObjIdx].pitch,
										g_objectTable[carriedObjIdx].yaw, g_objectTable[carriedObjIdx].angleD,
										&g_objectTable[carriedObjIdx]);
									FlightLight_SetupTargetInsetObjectLighting(carriedObjIdx);
									Damage_QueueCraftBillboards(carriedObjIdx);
									RenderScene_DrawObjectModel(&g_objectTable[carriedObjIdx]);
								}
							}
						}
					}
				}
			} else {
				switch (targetObj->genusId) {
					case GENUS_Mine:
					case GENUS_Asteroid:
					case GENUS_Debris:
					case GENUS_DeathStarTunnelSegment:
						FVIEW_SetObjectTransform(targetObj->roll, targetObj->pitch, targetObj->yaw,
												 targetObj->angleD, NULL);
						RenderNonCraftSceneObject(targetObjIdx);
						break;

					default:
						break;
				}
			}
		}

		{
			uint16_t warheadObjIdx;
			uint32_t objIdx;

			for (warheadObjIdx = (uint16_t)g_projectileObjectSlotStart, objIdx = warheadObjIdx;
				 warheadObjIdx < g_regionMainObjectSlotEnd; objIdx = ++warheadObjIdx) {
				ObjectRecord* obj;
				int maxBoundsExtent;
				int16_t genusId;
				if ((objIdx == (uint32_t)g_players[g_localPlayer].viewState.cameraFocusObjIdx &&
					 !HUD_EXTERIOR_HIDES_HUD() && !g_replayViewMode) ||
					(g_filmPlaybackMode && g_filmOverlayActive == 1 &&
					 objIdx == (uint32_t)g_filmOverlayViewState.cameraFocusObjIdx &&
					 !g_filmOverlayViewState.externalCameraActive && !g_replayViewMode) ||
					(g_filmPlaybackMode && g_filmOverlayActive == 1 &&
					 objIdx == (uint32_t)g_filmOverlayViewState.cameraFocusObjIdx &&
					 !g_filmOverlayViewState.externalCameraActive && !g_replayViewMode)) {
					continue;
				}

				obj = &g_objectTable[objIdx];
				if (obj->objectType == 0) {
					continue;
				}

				maxBoundsExtent = g_objectTypes[obj->objectType].maxBoundsExtent;
				g_curModelMaxExtent = maxBoundsExtent;
				genusId = obj->genusId;
				if (genusId >= GENUS_PlayerProjectile) {
					if (genusId > GENUS_NpcProjectile) {
						if (genusId != GENUS_Explosion) {
							continue;
						}
						if (!FlightView_IsObjectSphereVisible((int)objIdx, maxBoundsExtent)) {
							continue;
						}
						FVIEW_SetObjectTransform(g_objectTable[objIdx].roll, g_objectTable[objIdx].pitch,
												 g_objectTable[objIdx].yaw, g_objectTable[objIdx].angleD,
												 &g_objectTable[objIdx]);
						SceneBillboard_QueueObjectTextured(warheadObjIdx);
						if (!g_useHardware3D) {
							continue;
						}
						if (g_objRenderState[objIdx].particleEffects != NULL) {
							Particle_DrawObjectEffectsForCrt(warheadObjIdx);
						}
						if (g_objRenderState[objIdx].trailHead == NULL) {
							continue;
						}
					} else {
						if (g_players[g_localPlayer].mapCameraState) {
							if (obj->mobj->sourceObjIdx == (int16_t)targetObjIdx &&
								FlightView_IsObjectSphereVisible((int)objIdx, maxBoundsExtent)) {
								FVIEW_SetObjectTransform(
									g_objectTable[objIdx].roll, g_objectTable[objIdx].pitch,
									g_objectTable[objIdx].yaw, g_objectTable[objIdx].angleD,
									&g_objectTable[objIdx]);
								RenderBillboard_DrawRollAlignedObjectModel(warheadObjIdx);
							}
							continue;
						}

						if (obj->mobj->sourceObjIdx != (int16_t)targetObjIdx &&
							(uint16_t)obj->mobj->sourceObjIdx != g_players[g_localPlayer].objectIndex) {
							continue;
						}
						if (!FlightView_IsObjectSphereVisible((int)objIdx, maxBoundsExtent)) {
							continue;
						}
						FVIEW_SetObjectTransform(g_objectTable[objIdx].roll, g_objectTable[objIdx].pitch,
												 g_objectTable[objIdx].yaw, g_objectTable[objIdx].angleD,
												 &g_objectTable[objIdx]);
						RenderBillboard_DrawRollAlignedObjectModel(warheadObjIdx);
						if (!g_useHardware3D) {
							continue;
						}
						if (g_objRenderState[objIdx].particleEffects != NULL) {
							Particle_DrawObjectEffectsForCrt(warheadObjIdx);
						}
						if (g_objRenderState[objIdx].trailHead == NULL) {
							continue;
						}
					}
					ObjectTrail_DrawEmittersForObject(warheadObjIdx);
				}
			}

			for (objIdx = (uint16_t)g_localTransientSlotStart; objIdx < g_localTransientSlotEnd; ++objIdx) {
				if (g_objectTable[objIdx].objectType != 0 &&
					g_objectTable[objIdx].genusId == GENUS_Explosion) {
					g_curModelMaxExtent = g_objectTypes[g_objectTable[objIdx].objectType].maxBoundsExtent;
					if (FlightView_IsObjectSphereVisible((int)objIdx, g_curModelMaxExtent)) {
						FVIEW_SetObjectTransform(g_objectTable[objIdx].roll, g_objectTable[objIdx].pitch,
												 g_objectTable[objIdx].yaw, g_objectTable[objIdx].angleD,
												 &g_objectTable[objIdx]);
						SceneBillboard_QueueObjectTextured((uint16_t)objIdx);
					}
				}
			}
		}

		if (g_useHardware3D) {
			unsigned int effectObjIdx;

			effectObjIdx = targetObjIdx;
			if (!g_objRenderState[effectObjIdx].drawnThisFrame) {
				GlowMark_QueueCraftDamageSurfaceEffects((uint16_t)effectObjIdx);
				if (g_objRenderState[effectObjIdx].pendingGlowMarks != NULL) {
					GlowMark_ProcessPendingRequests((uint16_t)effectObjIdx);
				}
				if (g_objRenderState[effectObjIdx].particleEffects != NULL) {
					Particle_UpdateObjectEffectsForCrt((uint16_t)effectObjIdx);
				}
				if (g_objRenderState[effectObjIdx].trailHead != NULL) {
					ObjectTrail_DrawEmittersForObject((uint16_t)effectObjIdx);
				}
				EngineGlow_RenderForObject(effectObjIdx);
				g_objRenderState[effectObjIdx].drawnThisFrame = 1;
			} else {
				if (g_objRenderState[effectObjIdx].particleEffects != NULL) {
					Particle_DrawObjectEffectsForCrt((uint16_t)effectObjIdx);
				}
				if (g_objRenderState[effectObjIdx].trailHead != NULL) {
					ObjectTrail_DrawEmittersForObject((uint16_t)effectObjIdx);
				}
				EngineGlow_RenderForObject(effectObjIdx);
			}
		}

		RenderScene_DrawVisibleFaces();
		if (g_sceneBillboardQueueCount != 0) {
			g_flightSwRotSpriteCoeffCacheValid = 0;
			SceneBillboard_RenderQueuedTextured(0);
			g_flightSwRotSpriteCoeffCacheValid = 0;
		}

		if (g_players[g_localPlayer].hyperspaceRuntime.targetBoxEnabled &&
			targetObjIdx >= g_activeRegionObjectSlotStart &&
			targetObjIdx < g_activeRegionCraftObjectSlotEnd && g_objectTable[targetObjIdx].genusId != 0) {
			int componentMarkerX;
			int componentMarkerY;

			viewX = TRANSFM2_CamMatDotRow0(componentRelX, componentRelY, componentRelZ);
			viewY = TRANSFM2_CamMatDotRow1(componentRelX, componentRelY, componentRelZ);
			viewZ = TRANSFM2_CamMatDotRow2(componentRelX, componentRelY, componentRelZ);
			componentMarkerX = TRANSFM2_ProjectScreenX(viewX, viewZ);
			componentMarkerY = TRANSFM2_ProjectScreenY(viewY, viewZ);
			Hud_DrawBoxInXTrans(componentMarkerX - 2, componentMarkerY - 2, 4, 4, 63, 1);
#ifdef XWA_MODERN
			capturedCrt.component_marker_visible = 1;
#endif
		}

#ifdef XWA_MODERN
		XwaSnapshotHud_NoteCrt(&capturedCrt);
#endif

		g_unusedFlightRenderColorByte = g_flightColorEscapeBypassChar;
		PopFlightViewport();
		g_projOffsetYf = (float)savedProjOffsetY;
		g_players[g_localPlayer].viewState.savedTargetX = savedTargetX;
		g_players[g_localPlayer].viewState.savedTargetY = savedTargetY;
		g_players[g_localPlayer].viewState.savedTargetZ = savedTargetZ;
		g_projOffsetY = savedProjOffsetY;
	}
}

// FUNCTION: XWA 0x478F00
int Hud_PointCamera(uint16_t targetObjIdx, int16_t fitDistanceFlag, int playerIdx) {
	uint16_t resolvedTargetIdx;
	int relX;
	int relY;
	int relZ;
	int scaledRelX;
	int scaledRelY;
	int scaledRelZ;
	int useTargetOrientation;
	int normRelX;
	int normRelY;
	int normRelZ;
	uint16_t distanceDivisor;
	int zero;

	zero = 0;
	useTargetOrientation = zero;
	distanceDivisor = (uint16_t)zero;
	resolvedTargetIdx = targetObjIdx;
	Mission_ResolveObjectOrMissionPointWorldLoc(resolvedTargetIdx, zero, zero, zero);

	if (g_players[playerIdx].mapCameraState) {
		relY = worldlocy - g_players[playerIdx].viewState.savedTargetY;
		relX = worldlocx - g_players[playerIdx].viewState.savedTargetX;
		relZ = worldlocz - g_players[playerIdx].viewState.savedTargetZ;
	} else if (g_inHangarReady) {
		relX = 0x20000;
		relZ = -0x20000;
		relY = 0x20000;
	} else {
		ObjectRecord* playerObj;

		playerObj = &g_objectTable[g_players[playerIdx].objectIndex];
		relX = worldlocx - playerObj->world_x;
		relY = worldlocy - playerObj->world_y;
		relZ = worldlocz - playerObj->world_z;
	}

	scaledRelY = relY << 1;
	scaledRelX = relX << 1;
	scaledRelZ = relZ << 1;
	{
		int absRelX;
		int absRelY;
		int absRelZ;
		uint16_t absRelX16;
		uint16_t absRelY16;
		uint16_t absRelZ16;

		absRelY = scaledRelY >> 16;
		absRelX = scaledRelX >> 16;
		absRelZ = scaledRelZ >> 16;
		if (((uint16_t)absRelX & 0x8000u) != 0) {
			absRelX = -absRelX;
		}
		if (((uint16_t)absRelY & 0x8000u) != 0) {
			absRelY = -absRelY;
		}
		if (((uint16_t)absRelZ & 0x8000u) != 0) {
			absRelZ = -absRelZ;
		}

		absRelX16 = (uint16_t)absRelX;
		absRelY16 = (uint16_t)absRelY;
		absRelZ16 = (uint16_t)absRelZ;
		do {
			do {
				absRelY16 >>= 1;
				absRelZ16 >>= 1;
				absRelX16 >>= 1;
				scaledRelX >>= 1;
				scaledRelY >>= 1;
				scaledRelZ >>= 1;
			} while (absRelX16 != 0);
		} while (absRelY16 != 0 || absRelZ16 != 0);
	}

	normRelX = scaledRelX >> 1;
	normRelY = scaledRelY >> 1;
	normRelZ = scaledRelZ >> 1;
	if (g_objectTable[resolvedTargetIdx].mobj != NULL) {
		int playerObjIdx;

		playerObjIdx = g_players[playerIdx].objectIndex;
		if (playerObjIdx != 0xffff) {
			MobileObject* playerMobj;

			playerMobj = g_objectTable[playerObjIdx].mobj;
			if (playerMobj != NULL) {
				CraftData* playerCraft;

				playerCraft = playerMobj->pCraft;
				g_curCraft = playerCraft;
				if (playerCraft != NULL && playerCraft->aiFlight.orderActionFlag) {
					AiController* ai;

					ai = pai_GetEffectiveAIController(playerCraft);
					if (ai != NULL && ai->targetObjIdx == targetObjIdx) {
						useTargetOrientation = 1;
					}
				}
			}
		}

		g_curCraft = g_objectTable[resolvedTargetIdx].mobj->pCraft;
		if (g_curCraft != NULL) {
			int localPlayerObjIdx;

			localPlayerObjIdx = g_players[g_localPlayer].objectIndex;
			if ((int)g_curCraft->carrierObjIdx == localPlayerObjIdx) {
				useTargetOrientation = 1;
			}
		}

		if ((uint16_t)useTargetOrientation != 0) {
			int q15One;
			ObjectRecord* targetObj;

			targetObj = &g_objectTable[resolvedTargetIdx];
			g_camMatR1_X = -targetObj->mobj->cachedFwdX;
			g_viewMtx10 = (float)g_camMatR1_X * g_hudCameraQ15ToFloatScale;
			g_camMatR1_Y = -targetObj->mobj->cachedFwdY;
			g_viewMtx11 = (float)g_camMatR1_Y * g_hudCameraQ15ToFloatScale;
			g_camMatR1_Z = -targetObj->mobj->cachedFwdZ;
			g_viewMtx12 = (float)g_camMatR1_Z * g_hudCameraQ15ToFloatScale;
			g_fviewFwdX_Q15 = targetObj->mobj->cachedFwdX;
			g_fviewFwdY_Q15 = targetObj->mobj->cachedFwdY;
			g_fviewFwdZ_Q15 = targetObj->mobj->cachedFwdZ;

			g_camMatR0_X = -targetObj->mobj->cachedSideX;
			g_viewMtx00 = (float)g_camMatR0_X * g_hudCameraQ15ToFloatScale;
			g_camMatR0_Y = -targetObj->mobj->cachedSideY;
			g_viewMtx01 = (float)g_camMatR0_Y * g_hudCameraQ15ToFloatScale;
			g_camMatR0_Z = -targetObj->mobj->cachedSideZ;
			g_viewMtx02 = (float)g_camMatR0_Z * g_hudCameraQ15ToFloatScale;

			g_fviewUpX_Q15 = targetObj->mobj->cachedUpX;
			g_fviewUpY_Q15 = targetObj->mobj->cachedUpY;
			g_fviewUpZ_Q15 = targetObj->mobj->cachedUpZ;
			g_camMatR2_X = -targetObj->mobj->cachedUpX;
			g_viewMtx20 = (float)g_camMatR2_X * g_hudCameraQ15ToFloatScale;
			g_camMatR2_Y = -targetObj->mobj->cachedUpY;
			g_viewMtx21 = (float)g_camMatR2_Y * g_hudCameraQ15ToFloatScale;
			g_camMatR2_Z = -targetObj->mobj->cachedUpZ;
			g_viewMtx22 = (float)g_camMatR2_Z * g_hudCameraQ15ToFloatScale;

			q15One = 0x7fff;
			g_curMatR2_X = -g_fviewFwdX_Q15;
			g_curMatR2_Y = -g_fviewFwdY_Q15;
			g_curMatR2_Z = -g_fviewFwdZ_Q15;
			g_curMatR0_X = g_fviewSideX_Q15;
			g_curMatR0_Y = g_fviewSideY_Q15;
			g_curMatR0_Z = g_fviewSideZ_Q15;
			g_curMatR1_X = g_fviewUpX_Q15;
			g_curMatR1_Y = g_fviewUpY_Q15;
			g_curMatR1_Z = g_fviewUpZ_Q15;

			g_objViewMat_R0_Y = 0;
			g_objViewMatF_R0_Y = 0.0f;
			g_objViewMat_R0_Z = 0;
			g_objViewMatF_R0_Z = 0.0f;
			g_objViewMat_R1_X = 0;
			g_objViewMatF_R1_X = 0.0f;
			g_objViewMat_R1_Z = 0;
			g_objViewMatF_R1_Z = 0.0f;
			g_objViewMat_R2_X = 0;
			g_objViewMatF_R2_X = 0.0f;
			g_objViewMat_R2_Y = 0;
			g_objViewMatF_R2_Y = 0.0f;
			g_objViewMat_R0_X = q15One;
			g_objViewMatF_R0_X = 1.0f;
			g_objViewMat_R1_Y = q15One;
			g_objViewMatF_R1_Y = 1.0f;
			g_objViewMat_R2_Z = -32767;
			g_objViewMatF_R2_Z = -1.0f;
		}
	}

	if ((uint16_t)useTargetOrientation == 0) {
		int localX;
		int localY;
		int localZ;

		if (g_players[playerIdx].mapCameraState) {
			FVIEW_BuildCameraOrient(g_players[playerIdx].viewState.viewRoll,
									(int16_t)g_players[playerIdx].viewState.viewPitch,
									(int16_t)g_players[playerIdx].viewState.viewYaw, 0, 0, 0, NULL, -1);

			localX = Math_Dot3Q15Wrapped((int16_t)normRelX, (int16_t)normRelY, (int16_t)normRelZ,
										 g_camMatR0_X, g_camMatR0_Y, g_camMatR0_Z);
			localZ = Math_Dot3Q15Wrapped((int16_t)normRelX, (int16_t)normRelY, (int16_t)normRelZ,
										 g_camMatR2_X, g_camMatR2_Y, g_camMatR2_Z);
			localY = Math_Dot3Q15Wrapped((int16_t)normRelX, (int16_t)normRelY, (int16_t)normRelZ,
										 g_camMatR1_X, g_camMatR1_Y, g_camMatR1_Z);

			trig2_ctop(localX, localZ, localY);
			FVIEW_BuildCameraOrient(g_players[playerIdx].viewState.viewRoll,
									(int16_t)g_players[playerIdx].viewState.viewPitch,
									(int16_t)g_players[playerIdx].viewState.viewYaw, 0,
									(int16_t)(0x4000 - targetPitch), (int16_t)trig2_xyangle, NULL, -1);
		} else {
			ObjectRecord* playerObj;
			MobileObject* playerMobj;

			playerObj = &g_objectTable[g_players[playerIdx].objectIndex];
			if (playerObj->mobj->orientMatrixDirty) {
				FVIEW_calcrotatemove(playerObj->pitch, playerObj->yaw, playerObj);
				playerObj = &g_objectTable[g_players[playerIdx].objectIndex];
				FVIEW_calcrotateorient(playerObj->roll, playerObj->angleD, playerObj);
			}

			playerObj = &g_objectTable[g_players[playerIdx].objectIndex];
			playerMobj = playerObj->mobj;
			localX = Math_Dot3Q15Wrapped((int16_t)normRelX, (int16_t)normRelY, (int16_t)normRelZ,
										 playerMobj->cachedSideX, playerMobj->cachedSideY,
										 playerMobj->cachedSideZ);
			localZ =
				Math_Dot3Q15Wrapped((int16_t)normRelX, (int16_t)normRelY, (int16_t)normRelZ,
									playerMobj->cachedFwdX, playerMobj->cachedFwdY, playerMobj->cachedFwdZ);
			localY = Math_Dot3Q15Wrapped((int16_t)normRelX, (int16_t)normRelY, (int16_t)normRelZ,
										 playerMobj->cachedUpX, playerMobj->cachedUpY, playerMobj->cachedUpZ);

			trig2_ctop(localX, localZ, localY);
			playerObj = &g_objectTable[g_players[playerIdx].objectIndex];
			FVIEW_BuildCameraOrient(playerObj->roll, (int16_t)playerObj->pitch, (int16_t)playerObj->yaw, 0,
									(int16_t)(0x4000 - targetPitch), (int16_t)trig2_xyangle, NULL, -1);
		}
	}

	{
		int maxBoundsExtent;
		uint32_t fitDistance;
		uint16_t fitDistanceShift;
		uint16_t cameraDistance;

		if (g_objectTable[resolvedTargetIdx].mobj != NULL) {
			if (g_objectTable[resolvedTargetIdx].mobj->pCraft != NULL) {
				ModelDefIndex modelIndex;

				modelIndex = GetModelDefIndexFromType(g_objectTable[resolvedTargetIdx].objectType);
				if (modelIndex != 0xffffu) {
					int16_t sizeX;
					int16_t sizeY;
					int16_t sizeZ;
					int largestA;
					int largestB;

					sizeX = (int16_t)g_modelDefs[modelIndex].boundSizeX;
					sizeY = (int16_t)g_modelDefs[modelIndex].boundSizeY;
					sizeZ = (int16_t)g_modelDefs[modelIndex].boundSizeZ;
					if (sizeX <= sizeY && sizeX <= sizeZ) {
						largestA = sizeY;
						largestB = sizeZ;
					} else if (sizeY <= sizeX && sizeY <= sizeZ) {
						largestA = sizeX;
						largestB = sizeZ;
					} else {
						largestA = sizeX;
						largestB = sizeY;
					}
					maxBoundsExtent = (int)((uint32_t)(largestA + largestB) >> 1)
									  << (uint8_t)g_modelDefs[modelIndex].boundSizeShift;
				} else {
					maxBoundsExtent =
						g_objectTypes[(uint16_t)g_objectTable[resolvedTargetIdx].objectType].maxBoundsExtent;
				}
			} else {
				maxBoundsExtent =
					g_objectTypes[(uint16_t)g_objectTable[resolvedTargetIdx].objectType].maxBoundsExtent;
			}
		} else {
			maxBoundsExtent =
				g_objectTypes[(uint16_t)g_objectTable[resolvedTargetIdx].objectType].maxBoundsExtent;
		}
		distanceDivisor = 102;
		if (!fitDistanceFlag) {
			distanceDivisor = 0;
		}
		fitDistance = ((uint32_t)maxBoundsExtent << 9) / (unsigned int)distanceDivisor;
		fitDistanceShift = 0;
		while (fitDistance > 0x3fffu) {
			fitDistance >>= 1;
			++fitDistanceShift;
		}

		cameraDistance = (uint16_t)(fitDistance + ((uint16_t)fitDistance >> 2));
#ifdef XWA_MODERN
		/* Keep the exact camera distance for the snapshot. The Q15 products
		 * below truncate, so the length of the saved target vector changes as
		 * the camera rotates. */
		g_hudCrtCameraDistance = (int32_t)((uint32_t)cameraDistance << (uint8_t)fitDistanceShift);
#endif
		g_players[playerIdx].viewState.savedTargetX = Math_MulQ15(cameraDistance, g_camMatR2_X);
		g_players[playerIdx].viewState.savedTargetY = Math_MulQ15(cameraDistance, g_camMatR2_Y);
		g_players[playerIdx].viewState.savedTargetZ = Math_MulQ15(cameraDistance, g_camMatR2_Z);
		if ((uint16_t)fitDistanceShift != 0) {
			g_players[playerIdx].viewState.savedTargetX <<= fitDistanceShift;
			g_players[playerIdx].viewState.savedTargetY <<= fitDistanceShift;
			g_players[playerIdx].viewState.savedTargetZ <<= fitDistanceShift;
		}

		g_players[playerIdx].viewState.savedTargetX = worldlocx - g_players[playerIdx].viewState.savedTargetX;
		g_players[playerIdx].viewState.savedTargetY = worldlocy - g_players[playerIdx].viewState.savedTargetY;
		{
			int result;

			result = worldlocz - g_players[playerIdx].viewState.savedTargetZ;
			g_players[playerIdx].viewState.savedTargetZ = result;
			return result;
		}
	}
}

// FUNCTION: XWA 0x479950
extern __inline void Hud_SetupResourceData(int group, uint16_t index) {
	uint8_t* palette;

	if (g_hudUseAlphaSpriteAtlas10100) {
		g_curImage = SpriteResource_ResolveSprite(group + g_hudAlphaSpriteGroupOffset, index);
	} else {
		g_curImage = SpriteResource_ResolveSprite(group, index);
	}

	if (g_curImage == NULL) {
		OutputDebugStringA("Null pointer to image in SetupResourceData()\n");
	} else {

		g_curImageWidth = g_curImage->width;
		g_curImageHeight = g_curImage->height;
		g_curImageRLE = SpriteResource_GetRowData(g_curImage);
		palette = g_curImage->pixels;
		g_curImagePalette = (uint16_t*)palette;
		g_curImagePalette = (uint16_t*)(palette + ((SpritePayload*)palette)->palette16Offset);
	}
}

// FUNCTION: XWA 0x4799D0
extern __inline uint8_t* Hud_DrawTarget_GetPixelPtr(int x, int y) {
	if (g_drawTarget->flipY == 1) {
		return (uint8_t*)g_drawTarget->pixels + x * g_drawTarget->bytesPerPixel + y * g_drawTarget->pitch;
	}

	return (uint8_t*)g_drawTarget->pixels + x * g_drawTarget->bytesPerPixel +
		   (g_drawTarget->maxY - y) * g_drawTarget->pitch;
}

// FUNCTION: XWA 0x479A20
extern __inline void Hud_DrawImageToDIB(int16_t x, int16_t y) {
	if (g_curImage == NULL) {
		OutputDebugStringA("Null image pointer in DrawImageToDIB()!\n");
	} else {

		if (y < g_drawTarget->clipY1 && y + (int16_t)g_curImage->height >= g_drawTarget->clipY0 &&
			x < g_drawTarget->clipX1 && x + (int16_t)g_curImage->width >= g_drawTarget->clipX0) {
			switch (g_curImage->type) {
				case 7:
					Hud_BlitSpriteType7(x, y);
					break;
				case 23:
					Hud_BlitSpriteType23(x, y);
					break;
			}
		}
	}
}

// FUNCTION: XWA 0x479CF0
extern __inline void Hud_BlitSpriteType7(int16_t x, int16_t y) {
	uint8_t* row;
	int drawY;
	int endY;
	int visibleRows;
	int left;

	row = g_curImageRLE;
	drawY = y;
	endY = drawY + (uint16_t)g_curImageHeight;
	if (endY >= g_drawTarget->clipY1) {
		endY = g_drawTarget->clipY1;
	}
	visibleRows = endY - drawY;
	left = x;
	if (drawY < g_drawTarget->clipY0) {
		int skipRows;

		skipRows = g_drawTarget->clipY0 - drawY;
		drawY = g_drawTarget->clipY0;
		visibleRows -= skipRows;
		while (skipRows--) {
			uint8_t runCount;

			runCount = *row++;
			while (runCount--) {
				int control;

				control = *row++;
				if ((control & 0x80) == 0) {
					row += control;
				}
			}
		}
	}

	while (visibleRows--) {
		uint8_t runCount;
		int drawX;

		drawX = left;
		runCount = *row++;
		while (runCount--) {
			int control;
			int runLen;
			int runEndX;
			uint8_t* src;

			control = *row++;
			runLen = control & 0x7f;
			runEndX = drawX + runLen;
			src = row;
			if ((control & 0x80) == 0) {
				uint8_t* nextRun;

				nextRun = row + runLen;
				if (runEndX >= g_drawTarget->clipX0 && drawX < g_drawTarget->clipX1) {
					uint8_t* dst;

					if (drawX < g_drawTarget->clipX0) {
						src += g_drawTarget->clipX0 - drawX;
						runLen -= g_drawTarget->clipX0 - drawX;
						drawX = g_drawTarget->clipX0;
					}
					if (runEndX >= g_drawTarget->clipX1) {
						runLen -= runEndX - g_drawTarget->clipX1;
					}
					dst = Hud_DrawTarget_GetPixelPtr(drawX, drawY);
					/* The original has more loops here for other color depths, which it never uses. */
					while (runLen-- > 0) {
						*(uint16_t*)dst = g_curImagePalette[*src++];
						dst += 2;
					}
				}
				row = nextRun;
			}
			drawX = runEndX;
		}
		++drawY;
	}
}

// FUNCTION: XWA 0x479F40
extern __inline void Hud_BlitSpriteType23(int16_t x, int16_t y) {
	uint8_t* row;
	int drawY;
	int endY;
	int visibleRows;
	int left;

	row = g_curImageRLE;
	drawY = y;
	endY = drawY + (uint16_t)g_curImageHeight;
	if (endY >= g_drawTarget->clipY1) {
		endY = g_drawTarget->clipY1;
	}
	visibleRows = endY - drawY;
	left = x;
	if (drawY < g_drawTarget->clipY0) {
		int skipRows;

		skipRows = g_drawTarget->clipY0 - drawY;
		drawY = g_drawTarget->clipY0;
		visibleRows -= skipRows;
		while (skipRows--) {
			uint8_t runCount;

			runCount = *row++;
			while (runCount--) {
				int control;
				int runLen;
				int mode;

				control = *row++;
				runLen = control & 0x3f;
				mode = control & 0xc0;
				if (mode == 0) {
					row += runLen;
				} else if (mode == 0x80) {
					row += 2 * runLen;
				}
			}
		}
	}

	while (visibleRows--) {
		uint8_t runCount;
		int drawX;

		drawX = left;
		runCount = *row++;
		while (runCount--) {
			int control;
			int runLen;
			int mode;
			int runEndX;
			uint8_t* src;

			control = *row++;
			runLen = control & 0x3f;
			mode = control & 0xc0;
			src = row;
			runEndX = drawX + runLen;
			if (mode != 0xc0) {
				uint8_t* nextRun;

				nextRun = row + runLen;
				if (mode == 0x80) {
					nextRun += runLen;
				}
				if (runEndX >= g_drawTarget->clipX0 && drawX < g_drawTarget->clipX1) {
					uint8_t* dst;

					if (drawX < g_drawTarget->clipX0) {
						src += g_drawTarget->clipX0 - drawX;
						if (mode == 0x80) {
							src += g_drawTarget->clipX0 - drawX;
						}
						runLen -= g_drawTarget->clipX0 - drawX;
						drawX = g_drawTarget->clipX0;
					}
					if (runEndX >= g_drawTarget->clipX1) {
						runLen -= runEndX - g_drawTarget->clipX1;
					}
					dst = Hud_DrawTarget_GetPixelPtr(drawX, drawY);
					g_curImageRunRemaining = runLen;
					if (runLen != 0) {
						if (mode == 0) {
							/* The original has more loops here and below for other color depths, which it
							   never uses. */
							while (runLen-- > 0) {
								*(uint16_t*)dst = g_curImagePalette[*src++];
								dst += 2;
							}
						} else {
							/* Each pixel is an alpha byte and a palette index. */
							do {
								uint16_t* pixel;
								int alpha;

								pixel = (uint16_t*)dst;
								alpha = src[0];
								if (alpha == 0xff) {
									*pixel = g_curImagePalette[src[1]];
								} else if (alpha >= 0x20) {
									alpha >>= 5;
									*pixel =
										(uint16_t)(g_curImageBlendLut[8 * g_curImagePalette[src[1]] + alpha] +
												   g_curImageBlendLut[8 * *pixel + 8 - alpha]);
								}
								src += 2;
								dst += 2;
								--g_curImageRunRemaining;
							} while (g_curImageRunRemaining != 0);
						}
					}
				}
				row = nextRun;
			}
			drawX = runEndX;
		}
		++drawY;
	}
}

// FUNCTION: XWA 0x47A280
void Hud_DrawFpsOverlay(void) {
	float fpsAverage;
	char buffer[96];

	FlightText_SetFontTier(0);
	HUD_PANE_PUSH(XWA_HUD_PANE_FPS, 0, 0, g_screenWidth, g_screenHeight);
	if (g_useHardware3D) {
		FlightText_SetRenderOffset(g_hudCenterX - 23, g_screenHeight - (g_flightFontLineHeight >> 2) -
														  g_flightFontLineHeight - 6);
	} else {
		FlightSw_SetRenderTarget(g_hudFpsCountPixels, 50, 15u, 50 * g_flight16bppBytesPerPixel);
	}

	FlightText_SetClipRect(0, 0, 50u, 15u);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	if (g_useHardware3D) {
		if (g_flightRenderStatTexCreateFailed) {
			FlightText_SetColor(0x4Eu);
		} else if (g_flightRenderStatTexCacheOverflow) {
			FlightText_SetColor(0x4Au);
		} else {
			FlightText_SetColor(0x43u);
		}
	} else {
		FlightText_SetColor(0x43u);
	}
	g_flightTextShadowEnabled = 1;
	FlightText_SetShadowColor(0x40u);
	fpsAverage =
		(g_fpsSampleHistory[1] + g_fpsSampleHistory[2] + g_fpsSampleHistory[3] + g_fpsSampleHistory[4]) *
		g_hudFpsAverageScale;
	FlightText_SetCursor(0, 0);

	if (g_useHardware3D) {
		switch (g_flightFpsOverlayMode) {
			case 1:
				sprintf(buffer, "%3.1f  FPS", (double)fpsAverage);
				break;
			case 2:
				sprintf(buffer, "%3.1f %ld %ld %ld %ld", (double)fpsAverage,
						(long)g_flightRenderStatVertCount, (long)g_flightRenderStatTriCount,
						(long)g_flightRenderStatTexSwitches, (long)g_flightRenderStatStateChanges);
				break;
			case 3:
				sprintf(buffer, "%3.1f %ld %ld", (double)fpsAverage, (long)g_flightRenderStatBytesPurged,
						(long)g_flightRenderStatTexMemUsedBytes);
				break;
			default:
				break;
		}
	} else {
		g_flightFillClipRectFn();
		sprintf(buffer, "%3.1f  FPS", (double)fpsAverage);
	}

	FlightText_SetCursor(0, 3);
	FlightText_DrawStringCentered(buffer);
	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
		FlightSurface_Lock();
		Blit16ToFlightSurface(g_hudFpsCountPixels, g_flightColorEscapeBypassChar, 0, 0,
							  (uint16_t)(g_hudCenterX - 23), (uint16_t)(g_screenHeight - 12), 50u, 15u,
							  (uint16_t)(50 * g_flight16bppBytesPerPixel));
		FlightSurface_Unlock();
	}
	HUD_PANE_POP();
}

// FUNCTION: XWA 0x47A4D0
void Hud_BlitSoftwareHudTextPanes(void) {
	if (g_useHardware3D) {
		return;
	}

	FlightSurface_Lock();
	Blit16ToFlightSurface(g_hudSystemMessagePaneSurface, g_flightColorEscapeBypassChar, 0, 0,
						  (uint16_t)g_hudSystemMessagePaneX, (uint16_t)g_hudSystemMessagePaneY,
						  (uint16_t)g_hudSystemMessagePaneSurfaceWidth,
						  (uint16_t)g_hudSystemMessagePaneSurfaceHeight,
						  (uint16_t)(g_flight16bppBytesPerPixel * g_hudSystemMessagePaneSurfaceWidth));
	Blit16ToFlightSurface(g_hudFlightGroupMessagePaneSurface, g_flightColorEscapeBypassChar, 0, 0,
						  (uint16_t)g_hudFlightGroupMessagePaneX, (uint16_t)g_hudFlightGroupMessagePaneY,
						  (uint16_t)g_hudFlightGroupMessagePaneSurfaceWidth,
						  (uint16_t)g_hudFlightGroupMessagePaneSurfaceHeight,
						  (uint16_t)(g_flight16bppBytesPerPixel * g_hudFlightGroupMessagePaneSurfaceWidth));
	Blit16ToFlightSurface(g_hudReadyMessagePaneSurface, g_flightColorEscapeBypassChar, 0, 0,
						  (uint16_t)g_hudReadyMessagePaneX, (uint16_t)g_hudReadyMessagePaneY,
						  (uint16_t)g_hudReadyMessagePaneSurfaceWidth,
						  (uint16_t)g_hudReadyMessagePaneSurfaceHeight,
						  (uint16_t)(g_flight16bppBytesPerPixel * g_hudReadyMessagePaneSurfaceWidth));
	FlightSurface_Unlock();
}

// FUNCTION: XWA 0x47A5B0
void Hud_DrawSystemTextPane(char* text, int16_t resourceTextId) {
#ifdef XWA_MODERN
	/* Pause draws its prompt after the regular HUD frame has completed. */
	int paneUpdate = XwaSnapshotHud_BeginPaneUpdate(XWA_HUD_PANE_MESSAGE_SYSTEM);
#endif
	DebugPrintfChannel(0x20, "SYSTEM TEXT: %s\n", text);
	HUD_PANE_PUSH(XWA_HUD_PANE_MESSAGE_SYSTEM, g_hudSystemMessagePaneX, g_hudSystemMessagePaneY,
				  g_hudSystemMessagePaneSurfaceWidth, g_hudSystemMessagePaneSurfaceHeight);
	FlightText_SetRenderOffset(g_hudSystemMessagePaneX, g_hudSystemMessagePaneY);
	Hud_DrawHudMessageTextPane(g_hudSystemMessagePaneSurface, (uint16_t)g_hudSystemMessagePaneSurfaceWidth,
							   g_hudSystemMessagePaneSurfaceHeight, text, resourceTextId);
	FlightText_SetRenderOffset(0, 0);
	HUD_PANE_POP();
#ifdef XWA_MODERN
	if (paneUpdate) {
		XwaSnapshotHud_EndClassicFrame();
	}
#endif
}

// FUNCTION: XWA 0x47A610
void Hud_DrawFlightGroupTextPane(char* text, int16_t resourceTextId) {
	DebugPrintfChannel(0x20, "FGROUP TEXT: %s\n", text);
	HUD_PANE_PUSH(XWA_HUD_PANE_MESSAGE_FLIGHT_GROUP, g_hudFlightGroupMessagePaneX,
				  g_hudFlightGroupMessagePaneY, g_hudFlightGroupMessagePaneSurfaceWidth,
				  g_hudFlightGroupMessagePaneSurfaceHeight);
	FlightText_SetRenderOffset(g_hudFlightGroupMessagePaneX, g_hudFlightGroupMessagePaneY);
	Hud_DrawHudMessageTextPane(g_hudFlightGroupMessagePaneSurface,
							   (uint16_t)g_hudFlightGroupMessagePaneSurfaceWidth,
							   g_hudFlightGroupMessagePaneSurfaceHeight, text, resourceTextId);
	FlightText_SetRenderOffset(0, 0);
	HUD_PANE_POP();
}

// FUNCTION: XWA 0x47A670
void Hud_DrawReadyMessageTextPane(char* text, int16_t resourceTextId) {
	DebugPrintfChannel(0x20, "READYM TEXT: %s\n", text);
	HUD_PANE_PUSH(XWA_HUD_PANE_MESSAGE_READY, g_hudReadyMessagePaneX, g_hudReadyMessagePaneY,
				  g_hudReadyMessagePaneSurfaceWidth, g_hudReadyMessagePaneSurfaceHeight);
	FlightText_SetRenderOffset(g_hudReadyMessagePaneX, g_hudReadyMessagePaneY);
	Hud_DrawHudMessageTextPane(g_hudReadyMessagePaneSurface, (uint16_t)g_hudReadyMessagePaneSurfaceWidth,
							   g_hudReadyMessagePaneSurfaceHeight, text, resourceTextId);
	FlightText_SetRenderOffset(0, 0);
	HUD_PANE_POP();
}

/* hudClearTextBox() in the original, where it is inlined into every caller. */
static __inline void Hud_ClearTextBox(void* surface, int width, int height) {
	if (g_useHardware3D) {
		return;
	}
	if (surface == NULL) {
		OutputDebugStringA("Textbuffer not initialized in hudClearTextBox()!\n");
		return;
	}

	FlightSw_SetRenderTarget(surface, (uint16_t)width, (uint16_t)height,
							 (uint16_t)width * g_flight16bppBytesPerPixel);
	FlightText_SetClipRect(0, 0, width, height);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	g_flightFillClipRectFn();
	FlightSw_SetRenderTarget(NULL, 320, 200, 0);
}

// FUNCTION: XWA 0x47A6D0
void Hud_ClearSystemTextPane(void) {
	int useHardware3D = g_useHardware3D;
	int height = g_hudSystemMessagePaneSurfaceHeight;
	int width = g_hudSystemMessagePaneSurfaceWidth;

	if (useHardware3D) {
		return;
	}

	if (g_hudSystemMessagePaneSurface == NULL) {
		OutputDebugStringA("Textbuffer not initialized in hudClearTextBox()!\n");
		return;
	}

	FlightSw_SetRenderTarget(g_hudSystemMessagePaneSurface, (uint16_t)g_hudSystemMessagePaneSurfaceWidth,
							 (uint16_t)g_hudSystemMessagePaneSurfaceHeight,
							 (uint16_t)g_hudSystemMessagePaneSurfaceWidth * g_flight16bppBytesPerPixel);
	FlightText_SetClipRect(0, 0, (uint16_t)width, (uint16_t)height);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	g_flightFillClipRectFn();
	FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
}

// FUNCTION: XWA 0x47A770
void Hud_ClearFlightGroupTextPane(void) {
	int useHardware3D = g_useHardware3D;
	int height = g_hudFlightGroupMessagePaneSurfaceHeight;
	int width = g_hudFlightGroupMessagePaneSurfaceWidth;

	if (useHardware3D) {
		return;
	}

	if (g_hudFlightGroupMessagePaneSurface == NULL) {
		OutputDebugStringA("Textbuffer not initialized in hudClearTextBox()!\n");
		return;
	}

	FlightSw_SetRenderTarget(g_hudFlightGroupMessagePaneSurface,
							 (uint16_t)g_hudFlightGroupMessagePaneSurfaceWidth,
							 (uint16_t)g_hudFlightGroupMessagePaneSurfaceHeight,
							 (uint16_t)g_hudFlightGroupMessagePaneSurfaceWidth * g_flight16bppBytesPerPixel);
	FlightText_SetClipRect(0, 0, (uint16_t)width, (uint16_t)height);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	g_flightFillClipRectFn();
	FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
}

// FUNCTION: XWA 0x47A810
void Hud_ClearReadyMessageTextPane(void) {
	int useHardware3D = g_useHardware3D;
	int height = g_hudReadyMessagePaneSurfaceHeight;
	int width = g_hudReadyMessagePaneSurfaceWidth;

	if (useHardware3D) {
		return;
	}

	if (g_hudReadyMessagePaneSurface == NULL) {
		OutputDebugStringA("Textbuffer not initialized in hudClearTextBox()!\n");
		return;
	}

	FlightSw_SetRenderTarget(g_hudReadyMessagePaneSurface, (uint16_t)g_hudReadyMessagePaneSurfaceWidth,
							 (uint16_t)g_hudReadyMessagePaneSurfaceHeight,
							 (uint16_t)g_hudReadyMessagePaneSurfaceWidth * g_flight16bppBytesPerPixel);
	FlightText_SetClipRect(0, 0, (uint16_t)width, (uint16_t)height);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	g_flightFillClipRectFn();
	FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
}

// FUNCTION: XWA 0x47A8B0
void Hud_DrawHudMessageTextPane(void* textSurface, uint16_t width, uint16_t height, char* text,
								int16_t resourceTextId) {
	uint16_t textWidth;
	char* cursor;
	uint8_t prefix;
	uint16_t visibleChars;
	char lastChar;

	if (!g_useHardware3D) {
		FlightSw_SetRenderTarget(textSurface, width, (uint16_t)height, width * g_flight16bppBytesPerPixel);
	}

	FlightText_SetClipRect(0, 0, width, (uint16_t)height);
	FlightText_SetFontTier(1);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetShadowEnabled(1u);
	FlightText_SetShadowColor(0x40u);
	if (!g_useHardware3D) {
		g_flightFillClipRectFn();
	}

	textWidth = Hud_MeasureFlightMessagePaneText(resourceTextId);
	FlightText_SetCursor((int16_t)((width >> 1) - (textWidth >> 1)), 0);

	cursor = text;
	prefix = (uint8_t)*cursor;
	if (prefix < 9u) {
		FlightText_SetColor(g_messageTextPrefixColorCodes[prefix]);
		++cursor;
		if (prefix == 2u || prefix == 1u) {
			FlightText_SetColor(g_messageSenderIffColorCodes[g_readyMessagePaneQueue[0].senderIff]);
		}
	} else {
		FlightText_SetColor(0x42u);
	}

	visibleChars = 0;
	lastChar = 0;
	while (*cursor != '\0') {
		uint8_t ch;

		if (visibleChars >= 70u) {
			break;
		}

		ch = (uint8_t)*cursor;
		if (ch == '[') {
			if (g_flightTextColorIndex == 0xd4u) {
				g_flightTextColorIndex = 0xd3u;
			} else {
				++g_flightTextColorIndex;
			}
			++cursor;
		} else if (ch == ']') {
			if (g_flightTextColorIndex == 0xd3u) {
				g_flightTextColorIndex = 0xd4u;
			} else {
				--g_flightTextColorIndex;
			}
			++cursor;
		} else if (ch == 0xfeu) {
			cursor += 2;
		} else {
			g_flightDrawCharFn(ch);
			lastChar = *cursor;
			++cursor;
			++visibleChars;
		}
	}

	if (prefix == 3u || prefix == 4u || prefix == 7u) {
		Hud_EndHudMessageLine(g_systemMessagePane.paneType, lastChar);
	} else if (prefix == 8u) {
		Hud_EndHudMessageLine(g_flightGroupMessagePane.paneType, lastChar);
	} else {
		Hud_EndHudMessageLine(g_readyMessagePaneQueue[0].paneType, lastChar);
	}

	if (!g_useHardware3D) {
		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
	}
}

// FUNCTION: XWA 0x47AAA0
void Hud_DrawCmdTargetComponentLine(void) {
	uint32_t currentTargetObjectIdx;
	uint16_t meshType;
	uint8_t showPercent;
	uint8_t componentPercent;
	uint16_t targetObjIdx;
	MobileObject* mobj;
	CraftData* targetCraft;

	currentTargetObjectIdx = (uint16_t)g_players[g_localPlayer].currentTargetObjectIdx;
	meshType = MESH_Default;
	showPercent = 0;
	componentPercent = 0;

	if ((uint16_t)currentTargetObjectIdx < g_activeRegionObjectSlotStart ||
		currentTargetObjectIdx >= g_activeRegionCraftObjectSlotEnd || currentTargetObjectIdx == 0xffffu) {
		return;
	}

	targetObjIdx = currentTargetObjectIdx;
	if (g_objectTable[targetObjIdx].genusId == GENUS_Fighter) {
		return;
	}

	mobj = g_objectTable[targetObjIdx].mobj;
	if (mobj == NULL) {
		return;
	}

	targetCraft = mobj->pCraft;
	if (targetCraft != NULL && mobj->state == 0 &&
		g_objectTable[currentTargetObjectIdx].objectType != OBJ_None) {
		meshType = (uint16_t)ModelMesh_GetObjectTypeMeshType(
			g_objectTable[currentTargetObjectIdx].objectType,
			(uint16_t)g_players[g_localPlayer].selectedTargetComponent);

		if ((g_objectTable[(uint16_t)g_players[g_localPlayer].currentTargetObjectIdx].objectType ==
				 OBJ_CorellianTransport2 ||
			 g_objectTable[(uint16_t)g_players[g_localPlayer].currentTargetObjectIdx].objectType ==
				 OBJ_MilleniumFalcon2) &&
			meshType == MESH_Bridge) {
			meshType = MESH_Hatch;
		}

		if (meshType != MESH_MainHull && meshType != MESH_Fuselage && meshType != MESH_MiscHull &&
			meshType != MESH_Wing &&
			ModelMesh_IsObjectTypeMeshDamageable(
				g_objectTable[targetObjIdx].objectType,
				(uint16_t)g_players[g_localPlayer].selectedTargetComponent)) {
			showPercent = 1;
			if (meshType == MESH_Engine) {
				uint16_t objectType;
				ModelDefIndex modelIndex;

				objectType = g_objectTable[targetObjIdx].objectType;
				if (objectType != OBJ_None) {
					modelIndex = (ModelDefIndex)GetModelDefIndexFromType(objectType);
					if (modelIndex != (ModelDefIndex)0xffff) {
						uint8_t engineEmitterIdx;
						uint32_t glowIndex;

						glowIndex = 0;
						engineEmitterIdx = 0xffu;
						for (; glowIndex < g_modelDefs[modelIndex].engineGlowCount; ++glowIndex) {
							if (g_modelDefs[modelIndex].engineGlowMeshIdx[glowIndex] ==
								(uint16_t)g_players[g_localPlayer].selectedTargetComponent) {
								engineEmitterIdx = (uint8_t)glowIndex;
								break;
							}
						}

						if (engineEmitterIdx == 0xffu) {
							showPercent = 0;
						} else {
							componentPercent = targetCraft->engineEmitterHealth[engineEmitterIdx];
							if (componentPercent != 0xffu) {
								componentPercent =
									(uint8_t)(int)((float)componentPercent /
													   ((float)g_modelDefs[modelIndex].componentMaxHp *
														g_hudComponentPercentScale) -
												   g_hudComponentPercentRoundingBias);
							} else {
								showPercent = 0;
							}
						}
					} else {
						showPercent = 0;
					}
				} else {
					showPercent = 0;
				}
			} else {
#ifdef XWA_MODERN
				/* A strength of 0 counts as 1, so the percent below doesn't
				   divide by zero. */
				int strength = XwaComponentStrength_Value(g_objectTable[targetObjIdx].objectType, meshType,
														  g_meshTypeComponentMaxHp[meshType]);

				if (strength <= 0) {
					strength = 1;
				}
				componentPercent =
					(uint8_t)(int)((float)targetCraft->componentHp[(uint16_t)g_players[g_localPlayer]
																	   .selectedTargetComponent] /
								   ((float)strength * g_hudComponentPercentScale));
#else
				componentPercent =
					(uint8_t)(int)((float)targetCraft->componentHp[(uint16_t)g_players[g_localPlayer]
																	   .selectedTargetComponent] /
								   ((float)g_meshTypeComponentMaxHp[meshType] * g_hudComponentPercentScale));
#endif
			}
		}

		if (meshType > 0x21u) {
			meshType = 0x20u;
		}
	}

#ifdef XWA_MODERN
	XwaSnapshotHud_NoteTargetComponentLine(meshType, showPercent, componentPercent);
#endif
	if (g_useHardware3D) {
		FlightText_SetRenderOffset((int16_t)g_hudCmdPanelOriginX, (int16_t)g_hudCmdPanelOriginY);
	} else {
		FlightSw_SetRenderTarget(g_hudCmdTexPixels, (uint16_t)g_hudCmdPanelWidth,
								 (uint16_t)g_hudCmdPanelHeight,
								 (uint16_t)g_hudCmdPanelWidth * g_flight16bppBytesPerPixel);
	}

	FlightText_SetClipRect(0, 0, (uint16_t)g_hudCmdPanelWidth, (uint16_t)g_hudCmdPanelHeight);
	FlightText_SetFontTier(0);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetColor(0x52u);

	if (showPercent) {
		FlightText_SetCursor((uint16_t)g_hudCmdPanelWidth - (uint16_t)(int)(g_flightHudScaleFactor * 10.0f) -
								 FlightText_MeasureStringWidth("100% ") -
								 FlightText_MeasureStringWidth(g_strComponentStrings[meshType]),
							 (uint16_t)g_hudCmdComponentLineY);
		FlightText_SetScratch(g_strComponentStrings[meshType]);
		FlightText_AppendScratchString(" ");
		FlightText_AppendScratchDecimalNumber(componentPercent, 3u, 1u);
		FlightText_AppendScratchString("% ");
		FlightText_DrawString(g_flightTextScratchBuffer);
	} else {
		FlightText_SetCursor((uint16_t)g_hudCmdPanelWidth - (uint16_t)(int)(g_flightHudScaleFactor * 10.0f) -
								 FlightText_MeasureStringWidth(g_strComponentStrings[meshType]),
							 (uint16_t)g_hudCmdComponentLineY);
		FlightText_DrawString(g_strComponentStrings[meshType]);
	}

	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
	}
}

// FUNCTION: XWA 0x47AF30
void Hud_UpdateCMDText(void) {
	uint8_t drawCmdText;

	if (g_players[g_localPlayer].hyperspacePhase != PLAYER_HYPERSPACE_PHASE_NONE) {
		return;
	}

	if (!g_players[g_localPlayer].mapCameraState) {
		CraftData* playerCraft;

		playerCraft = Hud_GetCraftPointer();
		if (playerCraft == NULL) {
			OutputDebugStringA("NULL craft data pointer in UpdateCMDText()!\n");
			return;
		}
		drawCmdText = (uint8_t)(playerCraft->activeHudFeatureMask & 1u);
	} else {
		drawCmdText = 1;
	}

	if (!drawCmdText) {
		return;
	}
	HUD_PANE_PUSH(XWA_HUD_PANE_CMD, g_hudCmdPanelOriginX, g_hudCmdPanelOriginY, g_hudCmdPanelWidth,
				  g_hudCmdPanelHeight);

	Hud_ClearTextBox(g_hudCmdTexPixels, g_hudCmdPanelWidth, g_hudCmdPanelHeight);

	{
		unsigned int targetObjIdx;

		targetObjIdx = (uint16_t)g_players[g_localPlayer].currentTargetObjectIdx;
		if (targetObjIdx != 0xffffu) {
			uint8_t showTargetDamage;
			MobileObject* targetMobj;

			showTargetDamage = 1;
			targetMobj = g_objectTable[targetObjIdx].mobj;
			if (targetMobj != NULL) {
				CraftData* targetCraft;

				targetCraft = targetMobj->pCraft;
				if (targetCraft != NULL &&
					(int8_t)targetCraft->iffVisibility[(uint16_t)g_players[g_localPlayer].playerIff] < 0) {
					showTargetDamage = 0;
				}
			}
#ifdef XWA_MODERN
			XwaSnapshotHud_NoteCmdTarget(showTargetDamage);
#endif

			if (g_useHardware3D) {
				FlightText_SetRenderOffset((uint16_t)g_hudCmdPanelOriginX, (uint16_t)g_hudCmdPanelOriginY);
			} else {
				FlightSw_SetRenderTarget(g_hudCmdTexPixels, (uint16_t)g_hudCmdPanelWidth,
										 (uint16_t)g_hudCmdPanelHeight,
										 (uint16_t)g_hudCmdPanelWidth * g_flight16bppBytesPerPixel);
			}
			FlightText_SetClipRect(0, 0, (uint16_t)g_hudCmdPanelWidth, (uint16_t)g_hudCmdPanelHeight);
			FlightText_SetFontTier(1);
			FlightText_SetColor(0x43u);
			FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
			{
				uint16_t nameX;

				nameX = (uint16_t)(((uint16_t)g_hudCmdPanelWidth -
									FlightText_MeasureStringWidth(g_hudTargetNameText)) /
								   2);
				FlightText_SetCursor(nameX, (uint16_t)g_hudCmdTargetNameTextY);
			}
			FlightText_DrawString(g_hudTargetNameText);
			if (g_useHardware3D) {
				FlightText_SetRenderOffset(0, 0);
			} else {
				FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
			}

			if (g_useHardware3D) {
				FlightText_SetRenderOffset((uint16_t)g_hudCmdPanelOriginX, (uint16_t)g_hudCmdPanelOriginY);
			} else {
				FlightSw_SetRenderTarget(g_hudCmdTexPixels, (uint16_t)g_hudCmdPanelWidth,
										 (uint16_t)g_hudCmdPanelHeight,
										 (uint16_t)g_hudCmdPanelWidth * g_flight16bppBytesPerPixel);
			}
			FlightText_SetClipRect(0, 0, (uint16_t)g_hudCmdPanelWidth, (uint16_t)g_hudCmdPanelHeight);
			FlightText_SetCursor((uint16_t)g_hudCmdDistanceLabelX, (uint16_t)g_hudCmdDistanceLabelY);
			FlightText_SetFontTier(0);
			FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
			FlightText_SetColor(0x46u);
			FlightText_DrawString(g_strPanelStrings[PANEL_STRING_DIST]);
			FlightText_SetCursor((uint16_t)g_hudCmdDistanceValueX, (uint16_t)g_hudCmdDistanceValueY);
			FlightText_DrawDecimalNumber(g_hudTargetDistanceWhole, 2u, 1u);
			{
				int displayDistanceWhole;

				if ((uint16_t)g_hudTargetDistanceWhole < 10u) {
					displayDistanceWhole = (uint16_t)g_hudTargetDistanceWhole + 10;
				} else {
					displayDistanceWhole = (uint16_t)g_hudTargetDistanceWhole;
				}
				FlightText_FormatScratchInt(displayDistanceWhole);
				FlightText_SetCursor((uint16_t)g_hudCmdDistanceValueX +
										 FlightText_MeasureStringWidth(g_flightTextScratchBuffer),
									 (uint16_t)g_hudCmdDistanceValueY);
				g_flightDrawCharFn('.');
				FlightText_SetCursor(FlightText_MeasureStringWidth(g_flightTextScratchBuffer) +
										 FlightText_MeasureStringWidth(".") +
										 (uint16_t)g_hudCmdDistanceValueX,
									 (uint16_t)g_hudCmdDistanceValueY);
			}
			FlightText_DrawDecimalNumber(g_hudTargetDistanceFrac, 2u, 2u);
			if (g_useHardware3D) {
				FlightText_SetRenderOffset(0, 0);
			} else {
				FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
			}

			if (showTargetDamage) {
				if (g_useHardware3D) {
					FlightText_SetRenderOffset((uint16_t)g_hudCmdPanelOriginX,
											   (uint16_t)g_hudCmdPanelOriginY);
				} else {
					FlightSw_SetRenderTarget(g_hudCmdTexPixels, (uint16_t)g_hudCmdPanelWidth,
											 (uint16_t)g_hudCmdPanelHeight,
											 (uint16_t)g_hudCmdPanelWidth * g_flight16bppBytesPerPixel);
				}
				FlightText_SetClipRect(0, 0, (uint16_t)g_hudCmdPanelWidth, (uint16_t)g_hudCmdPanelHeight);
				FlightText_SetFontTier(0);
				FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
				FlightText_SetColor(0x46u);
				FlightText_SetCursor((uint16_t)g_hudCmdShieldLabelX, (uint16_t)g_hudCmdShieldLabelY);
				FlightText_DrawString(g_strPanelStrings[PANEL_STRING_SHD]);
				FlightText_SetCursor((uint16_t)g_hudCmdShieldPercentX, (uint16_t)g_hudCmdShieldPercentY);
				FlightText_DrawDecimalNumber(g_hudTargetShieldDisplayPct, 3u, 1u);
				if (g_useHardware3D) {
					FlightText_SetRenderOffset(0, 0);
				} else {
					FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
				}

				if (g_useHardware3D) {
					FlightText_SetRenderOffset((uint16_t)g_hudCmdPanelOriginX,
											   (uint16_t)g_hudCmdPanelOriginY);
				} else {
					FlightSw_SetRenderTarget(g_hudCmdTexPixels, (uint16_t)g_hudCmdPanelWidth,
											 (uint16_t)g_hudCmdPanelHeight,
											 (uint16_t)g_hudCmdPanelWidth * g_flight16bppBytesPerPixel);
				}
				FlightText_SetClipRect(0, 0, (uint16_t)g_hudCmdPanelWidth, (uint16_t)g_hudCmdPanelHeight);
				FlightText_SetFontTier(0);
				FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
				FlightText_SetColor(0x46u);
				FlightText_SetCursor((uint16_t)g_hudCmdHullLabelX, (uint16_t)g_hudCmdHullLabelY);
				FlightText_DrawString(g_strPanelStrings[PANEL_STRING_HULL]);
				FlightText_SetCursor((uint16_t)g_hudCmdHullPercentX, (uint16_t)g_hudCmdHullPercentY);
				FlightText_DrawDecimalNumber(g_hudTargetHullDisplayPct, 3u, 1u);
				if (g_useHardware3D) {
					FlightText_SetRenderOffset(0, 0);
				} else {
					FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
				}

				Hud_DrawCmdSystemPercent();
				Hud_DrawCmdTargetOrderLine();
				Hud_DrawCmdTargetStatusText();
				Hud_DrawCmdTargetComponentLine();
			}

			if (!g_useHardware3D) {
				unsigned int blitWidth;

				blitWidth = g_hudCmdPanelWidth;
				Blit16ToFlightSurface(g_hudCmdTexPixels, g_flightColorEscapeBypassChar, 0, 0,
									  (uint16_t)g_hudCmdPanelOriginX, (uint16_t)g_hudCmdPanelOriginY,
									  (uint16_t)blitWidth, (uint16_t)g_hudCmdPanelHeight,
									  g_flight16bppBytesPerPixel * blitWidth);
			}
		}
	}
	HUD_PANE_POP();
}

// FUNCTION: XWA 0x47B640
void Hud_DrawCmdTargetOrderLine(void) {
	CraftData* craft;
	AiController* ai;
	int currentTargetObjectIdx;
	unsigned int fromRef;
	int displayPlanId;
	uint16_t timerMinutes;
	uint16_t timerSeconds;
	uint16_t rangeWhole;
	uint16_t rangeFrac;
	char useDistanceSuffix;
	char useTimerSuffix;
	char drawTimerSuffix;
	const char* orderText;
	unsigned int targetObjIdx;
	MemoryHandle orderStringHandle;
	unsigned int rawDistance;

	currentTargetObjectIdx = (uint16_t)g_players[g_localPlayer].currentTargetObjectIdx;
	useTimerSuffix = 0;
	useDistanceSuffix = 1;
	rangeWhole = 0;
	rangeFrac = 0;
	timerMinutes = 0;
	timerSeconds = 0;
	fromRef = currentTargetObjectIdx;

	if (currentTargetObjectIdx >= g_activeRegionCraftObjectSlotEnd || currentTargetObjectIdx == 0xffffu) {
		return;
	}

	if (g_objectTable[currentTargetObjectIdx].mobj == NULL) {
		return;
	}

	craft = g_objectTable[currentTargetObjectIdx].mobj->pCraft;
	if (craft == NULL) {
		return;
	}

	ai = pai_GetEffectiveAIController(craft);
	if ((g_missionHeader.body.missionType == XWA_MISSION_TYPE_QUICK_START ||
		 g_missionHeader.body.missionType == XWA_MISSION_TYPE_SKIRMISH) &&
		g_flightPlayerCount > 1) {
		if (g_objectTable[(uint16_t)g_players[g_localPlayer].currentTargetObjectIdx].mobj != NULL) {
			if (!g_flightLocatePlayersEnabled) {
				int playerIff;

				playerIff = (uint16_t)g_players[g_localPlayer].playerIff;
				if ((int8_t)craft->iffVisibility[playerIff] < 1 &&
					Object_IsHostileToTeam(g_players[g_localPlayer].currentTargetObjectIdx, playerIff) == 1) {
					return;
				}
			}
		}
	}

	displayPlanId = ai->pendingPlanId;
	if (craft->workingSubsystems == 0) {
		displayPlanId = pai_findplanbyname("disabledpln");
	} else if (g_objectTable[currentTargetObjectIdx].mobj->speed == 0) {
		if (strcmp(g_planTable[ai->pendingPlanId].name, "flyhomepln") == 0 ||
			strcmp(g_planTable[ai->pendingPlanId].name, "followhomepln") == 0 ||
			strcmp(g_planTable[ai->pendingPlanId].name, "flyhomeevadepln") == 0 ||
			strcmp(g_planTable[ai->pendingPlanId].name, "followhomeevadepln") == 0 ||
			strcmp(g_planTable[ai->pendingPlanId].name, "enterhangarpln") == 0 ||
			strcmp(g_planTable[ai->pendingPlanId].name, "exithangarpln") == 0 ||
			strcmp(g_planTable[ai->pendingPlanId].name, "intohyperspacepln") == 0 ||
			strcmp(g_planTable[ai->pendingPlanId].name, "outofhyperspacepln") == 0 ||
			strcmp(g_planTable[ai->pendingPlanId].name, "starshipintohyperpln") == 0 ||
			strcmp(g_planTable[ai->pendingPlanId].name, "starshipfollowhomepln") == 0) {
			displayPlanId = pai_findplanbyname("waitpln");
		}
	}

	if (g_useHardware3D) {
		FlightText_SetRenderOffset((int16_t)g_hudCmdPanelOriginX, (int16_t)g_hudCmdPanelOriginY);
	} else {
		FlightSw_SetRenderTarget(g_hudCmdTexPixels, (uint16_t)g_hudCmdPanelWidth,
								 (uint16_t)g_hudCmdPanelHeight,
								 (uint16_t)g_hudCmdPanelWidth * g_flight16bppBytesPerPixel);
	}
	FlightText_SetClipRect(0, 0, (uint16_t)g_hudCmdPanelWidth, (uint16_t)g_hudCmdPanelHeight);
	FlightText_SetFontTier(0);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetColor(0x4Eu);

	if (g_objectTable[currentTargetObjectIdx].playerOwnerIdx != -1) {
		pai_ObjectRefDirectionToObjectRef(fromRef, ai->targetObjIdx);
	} else {
		trig2_ctop(ai->aimPointX - g_objectTable[currentTargetObjectIdx].world_x,
				   ai->aimPointY - g_objectTable[currentTargetObjectIdx].world_y,
				   ai->aimPointZ - g_objectTable[currentTargetObjectIdx].world_z);
	}
	rawDistance = (unsigned int)trig2_polardistance;

	if (g_objectTable[currentTargetObjectIdx].mobj->speed == 0) {
		useTimerSuffix = 1;
		if (strcmp(g_planTable[ai->pendingPlanId].name, "board2pln") == 0 ||
			strcmp(g_planTable[ai->pendingPlanId].name, "waitpln") == 0) {
			int seconds;

			seconds = ai->maneuverTimer / 236;
			timerMinutes = (uint16_t)((uint16_t)seconds / 60);
			timerSeconds = (uint16_t)(seconds - timerMinutes * 60);
		} else if (strcmp(g_planTable[ai->pendingPlanId].name, "stationaryldrpln") == 0 ||
				   strcmp(g_planTable[ai->pendingPlanId].name, "stationaryflwpln") == 0) {
			useTimerSuffix = 0;
			useDistanceSuffix = 0;
		} else if ((uint16_t)trig2_polardistance == 0) {
			timerMinutes = 0;
			timerSeconds = 0;
		}
	} else {
		uint16_t displayDistance;

		trig2_polardistance = (int)(rawDistance * 161u);
		displayDistance = (uint16_t)(((int)(161 * rawDistance)) >> 16);
		if (displayDistance >= 10000u) {
			displayDistance = 9999u;
		}
		rangeWhole = (uint16_t)(displayDistance / 100);
		rangeFrac = (uint16_t)(displayDistance - rangeWhole * 100);
	}

	orderStringHandle = g_missionOrderStringHandles[g_objectTable[currentTargetObjectIdx].flightGroupIdx]
												   [g_objectTable[currentTargetObjectIdx].regionIdx]
												   [((uint8_t)ai->currentOrderSlot)];
	if (orderStringHandle != 0) {
		orderText = (const char*)Memory_LockHandle(orderStringHandle);
		Memory_UnlockHandle(orderStringHandle);
	} else {
		orderText = g_strInFlightMessages[g_planReportMessageIdByPlanId[displayPlanId]];
	}

	if (g_objectTable[currentTargetObjectIdx].playerOwnerIdx != -1) {
		targetObjIdx =
			(uint16_t)g_players[g_objectTable[currentTargetObjectIdx].playerOwnerIdx].currentTargetObjectIdx;
	} else {
		targetObjIdx = ai->targetObjIdx;
	}
	if (craft->workingSubsystems == 0) {
		targetObjIdx = 0xffffu;
	}
	if (strcmp(g_planTable[displayPlanId].name, "waitpln") == 0) {
		targetObjIdx = 0xffffu;
	}

	if (craft->carrierObjIdx != 0xffffu && g_objectTable[craft->carrierObjIdx].mobj->pCraft != NULL &&
		g_objectTable[craft->carrierObjIdx].mobj->pCraft->carriedObjectIndex == fromRef &&
		g_objectTable[craft->carrierObjIdx].objectType != OBJ_None) {
		orderText = g_strPanelStrings[PANEL_STRING_CARRIED_BY];
		targetObjIdx = craft->carrierObjIdx;
		useDistanceSuffix = 0;
		drawTimerSuffix = 0;
	} else {
		drawTimerSuffix = useTimerSuffix;
	}

	if (targetObjIdx == 0xffffu || targetObjIdx == 255u || targetObjIdx >= 0x8000u) {
		if (!drawTimerSuffix && !useDistanceSuffix) {
			FlightText_SetCursor(((uint16_t)g_hudCmdPanelWidth >> 1) -
									 (FlightText_MeasureStringWidth(orderText) >> 1),
								 (uint16_t)g_hudCmdOrderLineY);
		} else {
			FlightText_SetCursor(((uint16_t)g_hudCmdPanelWidth >> 1) -
									 (FlightText_MeasureStringWidth(orderText) >> 1) -
									 (FlightText_MeasureStringWidth(" - 0:00") >> 1),
								 (uint16_t)g_hudCmdOrderLineY);
		}
	} else {
		Hud_AppendObjectDisplayName((uint16_t)targetObjIdx, 3);
		if (drawTimerSuffix || useDistanceSuffix) {
			FlightText_SetCursor(((uint16_t)g_hudCmdPanelWidth >> 1) -
									 (FlightText_MeasureStringWidth(orderText) >> 1) -
									 (FlightText_MeasureStringWidth(" ") >> 1) -
									 (FlightText_MeasureStringWidth(g_flightTextScratchBuffer) >> 1) -
									 (FlightText_MeasureStringWidth(" - 0:00") >> 1),
								 (uint16_t)g_hudCmdOrderLineY);
		} else {
			FlightText_SetCursor(((uint16_t)g_hudCmdPanelWidth >> 1) -
									 (FlightText_MeasureStringWidth(orderText) >> 1) -
									 (FlightText_MeasureStringWidth(" ") >> 1) -
									 (FlightText_MeasureStringWidth(g_flightTextScratchBuffer) >> 1),
								 (uint16_t)g_hudCmdOrderLineY);
		}
	}

	FlightText_DrawString(orderText);
	if (targetObjIdx != 0xffffu && targetObjIdx != 255u && targetObjIdx < 0x8000u) {
		FlightText_DrawString(" ");
		FlightText_DrawString(g_flightTextScratchBuffer);
	}

	FlightText_SetColor(0x4Eu);
	if (drawTimerSuffix) {
		FlightText_DrawString(" -");
		FlightText_DrawDecimalNumber(timerMinutes, 2u, 1u);
		g_flightDrawCharFn(':');
		FlightText_DrawDecimalNumber(timerSeconds, 2u, 2u);
	} else if (useDistanceSuffix) {
		FlightText_DrawString(" -");
		FlightText_DrawDecimalNumber(rangeWhole, 2u, 1u);
		g_flightDrawCharFn('.');
		FlightText_DrawDecimalNumber(rangeFrac, 2u, 2u);
	}

	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
	}
}

// FUNCTION: XWA 0x47C000
void Hud_DrawCmdSystemPercent(void) {
	unsigned int x;
	unsigned int y;

	if (g_useHardware3D) {
		FlightText_SetRenderOffset((int16_t)g_hudCmdPanelOriginX, (int16_t)g_hudCmdPanelOriginY);
	} else {
		FlightSw_SetRenderTarget(g_hudCmdTexPixels, (uint16_t)g_hudCmdPanelWidth,
								 (uint16_t)g_hudCmdPanelHeight,
								 (uint16_t)g_hudCmdPanelWidth * g_flight16bppBytesPerPixel);
	}

	FlightText_SetClipRect(0, 0, (uint16_t)g_hudCmdPanelWidth, (uint16_t)g_hudCmdPanelHeight);
	FlightText_SetFontTier(0);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetColor(0x46u);
	y = (uint16_t)g_hudCmdSystemLabelY;
	x = (uint16_t)g_hudCmdSystemLabelX;
	FlightText_SetCursor(x, y);
	FlightText_DrawString(g_strPanelStrings[PANEL_STRING_SYS]);
	y = (uint16_t)g_hudCmdSystemPercentY;
	x = (uint16_t)g_hudCmdSystemPercentX;
	FlightText_SetCursor(x, y);
	FlightText_DrawDecimalNumber(g_hudTargetSystemDisplayPct, 3u, 1u);

	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
	}
}

// FUNCTION: XWA 0x47C130
void Hud_DrawCmdTargetStatusText(void) {
	if (g_hudTargetStatusText) {
		if (g_useHardware3D) {
			FlightText_SetRenderOffset((int16_t)g_hudCmdPanelOriginX, (int16_t)g_hudCmdPanelOriginY);
		} else {
			FlightSw_SetRenderTarget(g_hudCmdTexPixels, (uint16_t)g_hudCmdPanelWidth,
									 (uint16_t)g_hudCmdPanelHeight,
									 (uint16_t)g_hudCmdPanelWidth * g_flight16bppBytesPerPixel);
		}

		FlightText_SetClipRect(0, 0, (uint16_t)g_hudCmdPanelWidth, (uint16_t)g_hudCmdPanelHeight);
		FlightText_SetFontTier(0);
		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		FlightText_SetColor(0x46u);
		FlightText_SetCursor((uint16_t)g_hudCmdTargetStatusX, (uint16_t)g_hudCmdTargetStatusY);
		FlightText_DrawString(g_hudTargetStatusText);

		if (g_useHardware3D) {
			FlightText_SetRenderOffset(0, 0);
		} else {
			FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
		}
	}
}

// FUNCTION: XWA 0x47C230
void Hud_UpdateMfdPages(void) {
	unsigned int side;

	if (g_filmPlaybackMode && g_filmOverlayActive) {
		return;
	}

	for (side = 1; side < 3; ++side) {
		void* mfdSurface;
		unsigned int page;
		int16_t titleX;

		if ((side == 1 && !g_players[g_localPlayer].mfd.enabled[1]) ||
			(side == 2 && !g_players[g_localPlayer].mfd.enabled[2])) {
			continue;
		}
		if (g_filmPlaybackMode &&
			((side == 1 && g_players[g_localPlayer].mfd.enabled[1] == 1 && g_filmOverlayMfdVisible) ||
			 (side == 2 && g_players[g_localPlayer].mfd.enabled[2] == 1 && g_filmOverlayMfdVisible))) {
			continue;
		}

		mfdSurface = side == 1 ? g_hudMfdLeftTexPixels : g_hudMfdRightTexPixels;
		page = g_players[g_localPlayer].mfd.page[side];
		FlightText_SetClipRect(0, 0, g_hudMfdSurfaceWidth, g_hudMfdSurfaceHeight);
		FlightText_SetFontTier(0);
		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		FlightText_SetColor(0x43u);
		if (side == 1) {
			titleX = g_hudMfdTextInsetX;
		} else {
			titleX = g_screenWidth - g_hudMfdSurfaceWidth - g_hudMfdTextInsetX;
		}
		HUD_PANE_PUSH(side == 1 ? XWA_HUD_PANE_MFD_LEFT_TITLE : XWA_HUD_PANE_MFD_RIGHT_TITLE,
					  side == 1 ? 0 : g_screenWidth - g_hudMfdSurfaceWidth, g_hudMfdSurfaceY,
					  g_hudMfdSurfaceWidth, g_hudMfdSurfaceHeight);

		if (g_useHardware3D) {
			FlightText_SetRenderOffset((int16_t)titleX, (int16_t)g_hudMfdSurfaceY);
		} else {
			FlightSw_SetRenderTarget(g_hudMfdTitleTexPixels, (uint16_t)g_hudMfdSurfaceWidth,
									 (uint16_t)g_hudMfdSurfaceHeight,
									 (uint16_t)g_hudMfdSurfaceWidth * g_flight16bppBytesPerPixel);
			g_flightFillClipRectFn();
		}

		FlightText_SetCursor(0, 0);
		if (side == 1) {
			FlightText_DrawString(g_strMfdStrings[page]);
		} else {
			FlightText_DrawStringRightAligned(g_strMfdStrings[page]);
		}

		if (g_useHardware3D) {
			FlightText_SetRenderOffset(0, 0);
		} else {
			int surfaceWidth;

			FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
			surfaceWidth = g_hudMfdSurfaceWidth;
			Blit16ToFlightSurface(g_hudMfdTitleTexPixels, g_flightColorEscapeBypassChar, 0, 0,
								  (uint16_t)titleX, g_hudMfdSurfaceY, surfaceWidth, g_hudMfdSurfaceHeight,
								  surfaceWidth * g_flight16bppBytesPerPixel);
		}
		HUD_PANE_POP();

		HUD_PANE_PUSH(side == 1 ? XWA_HUD_PANE_MFD_LEFT_BODY : XWA_HUD_PANE_MFD_RIGHT_BODY,
					  side == 1 ? 0 : g_screenWidth - g_hudMfdPaneWidth, g_screenHeight - g_hudMfdPaneHeight,
					  g_hudMfdPaneWidth, g_hudMfdPaneHeight);

		switch (g_players[g_localPlayer].mfd.page[side]) {
			case 0:
				if (g_provingGroundsModeActive) {
					Mfd_DrawRaceScoreboardPage((int)side, mfdSurface);
				} else {
					Mfd_DrawMissionScoreboardPage((int)side, mfdSurface);
				}
				break;

			case 1:
				if (g_provingGroundsModeActive) {
					Hangar_PopulateProvingGroundMenu((int)side - 1);
					Hangar_DrawMenuColumn((int)side - 1, (int)side);
				} else {
					Mfd_DrawMissionGoalsPage((int)side, mfdSurface);
				}
				break;

			case 2:
				Mfd_DrawMessageLogPage((int)side, mfdSurface);
				break;

			case 3:
				Damage_DisplayMfdPage((int)side, mfdSurface);
				break;

			case 4:
				Mfd_DrawFlightGroupsPage((int)side, mfdSurface);
				break;

			case 5:
				Mfd_DrawFriendlyCraftPage((int)side, mfdSurface);
				break;

			case 6:
				Mfd_DrawCommandMenuPage((int)side, mfdSurface);
				break;

			case 7:
				Mfd_DrawConsolePage((int)side, mfdSurface);
				break;

			case 8:
				Mfd_DrawMapLegendPage((int)side, mfdSurface);
				break;

			default:
				break;
		}
		HUD_PANE_POP();
	}
}

// FUNCTION: XWA 0x47C520
void Hud_DrawHangarFilmMfdOverlay(void) {
	unsigned int side;

	if (!g_filmPlaybackMode || !g_filmOverlayMfdVisible) {
		return;
	}

	FlightText_SetClipRect(0, 0, g_hudMfdSurfaceWidth, g_hudMfdSurfaceHeight);
	FlightText_SetFontTier(0);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetColor(0x43u);

	for (side = 1; side < 3; ++side) {
		int16_t titleX;

		if ((side == 1 && !g_filmOverlayMfdVisible) || (side == 2 && !g_filmOverlayMfdVisible)) {
			continue;
		}

		if (side == 1) {
			titleX = (int16_t)g_hudMfdTextInsetX;
		} else {
			titleX = (int16_t)(g_screenWidth - g_hudMfdSurfaceWidth - g_hudMfdTextInsetX);
		}
		HUD_PANE_PUSH(side == 1 ? XWA_HUD_PANE_MFD_LEFT_TITLE : XWA_HUD_PANE_MFD_RIGHT_TITLE,
					  side == 1 ? 0 : g_screenWidth - g_hudMfdSurfaceWidth, g_hudMfdSurfaceY,
					  g_hudMfdSurfaceWidth, g_hudMfdSurfaceHeight);

		if (g_useHardware3D) {
			FlightText_SetRenderOffset(titleX, (int16_t)g_hudMfdSurfaceY);
		} else {
			FlightSw_SetRenderTarget(g_hudMfdTitleTexPixels, g_hudMfdSurfaceWidth, g_hudMfdSurfaceHeight,
									 g_hudMfdSurfaceWidth * g_flight16bppBytesPerPixel);
			g_flightFillClipRectFn();
		}

		FlightText_SetCursor(0, 0);
		if (side == 1) {
			FlightText_DrawString(g_strMfdStrings[MFD_STRING_FILM_COMMANDS]);
		} else {
			FlightText_DrawStringRightAligned(g_strMfdStrings[MFD_STRING_FILM_OPTIONS]);
		}

		if (g_useHardware3D) {
			FlightText_SetRenderOffset(0, 0);
		} else {
			FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
			Blit16ToFlightSurface(g_hudMfdTitleTexPixels, g_flightColorEscapeBypassChar, 0, 0,
								  (uint16_t)titleX, g_hudMfdSurfaceY, g_hudMfdSurfaceWidth,
								  g_hudMfdSurfaceHeight, g_flight16bppBytesPerPixel * g_hudMfdSurfaceWidth);
		}
		HUD_PANE_POP();
	}

	Mfd_DrawFilmLeftStatusPage();
	Mfd_DrawFilmRightOptionsPage();
}

// FUNCTION: XWA 0x47C6C0
void Hud_DrawFilmOverlayMfdTitles(void) {
	unsigned int side;

	FlightText_SetClipRect(0, 0, g_hudMfdSurfaceWidth, g_hudMfdSurfaceHeight);
	FlightText_SetFontTier(0);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetColor(0x43u);

	for (side = 1; side < 3; ++side) {
		int surfaceWidth;
		int16_t titleX;

		if ((side == 1 && !g_filmOverlayMfdVisible) || (side == 2 && !g_filmOverlayMfdVisible)) {
			continue;
		}

		surfaceWidth = g_hudMfdSurfaceWidth;
		if (side == 1) {
			titleX = g_hudMfdTextInsetX;
		} else {
			titleX = g_screenWidth - surfaceWidth - g_hudMfdTextInsetX;
		}
		HUD_PANE_PUSH(side == 1 ? XWA_HUD_PANE_MFD_LEFT_TITLE : XWA_HUD_PANE_MFD_RIGHT_TITLE,
					  side == 1 ? 0 : g_screenWidth - g_hudMfdSurfaceWidth, g_hudMfdSurfaceY,
					  g_hudMfdSurfaceWidth, g_hudMfdSurfaceHeight);

		if (g_useHardware3D) {
			FlightText_SetRenderOffset((int16_t)titleX, (int16_t)g_hudMfdSurfaceY);
		} else {
			FlightSw_SetRenderTarget(g_hudMfdTitleTexPixels, (uint16_t)surfaceWidth,
									 (uint16_t)g_hudMfdSurfaceHeight,
									 (uint16_t)surfaceWidth * g_flight16bppBytesPerPixel);
			g_flightFillClipRectFn();
		}

		FlightText_SetCursor(0, 0);
		if (side == 1) {
			FlightText_DrawString(g_strMfdStrings[MFD_STRING_FILM_COMMANDS]);
		} else {
			FlightText_DrawStringRightAligned(g_strMfdStrings[MFD_STRING_FILM_OPTIONS]);
		}

		if (g_useHardware3D) {
			FlightText_SetRenderOffset(0, 0);
		} else {
			FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
			surfaceWidth = g_hudMfdSurfaceWidth;
			Blit16ToFlightSurface(g_hudMfdTitleTexPixels, g_flightColorEscapeBypassChar, 0, 0,
								  (uint16_t)titleX, g_hudMfdSurfaceY, surfaceWidth, g_hudMfdSurfaceHeight,
								  surfaceWidth * g_flight16bppBytesPerPixel);
		}
		HUD_PANE_POP();
	}
}

// FUNCTION: XWA 0x47C840
void Hud_CycleActiveMfdPage(uint16_t playerIdx, int direction) {
	unsigned int playerIndex;
	uint8_t activeMfdIndex;
	int step;

	playerIndex = playerIdx;
	activeMfdIndex = g_players[playerIndex].mfd.activeIndex;

	if (activeMfdIndex == 1) {
		g_mfdLeftNeedsRedraw = 1;
		Hud_ClearTextBox(g_hudMfdLeftTexPixels, g_hudMfdPaneWidth, g_hudMfdPaneHeight);
	}
	if (g_players[playerIndex].mfd.activeIndex == 2) {
		g_mfdRightNeedsRedraw = 1;
		Hud_ClearTextBox(g_hudMfdRightTexPixels, g_hudMfdPaneWidth, g_hudMfdPaneHeight);
	}

	step = 1;
	if (direction == 1) {
		while (step < 8 &&
			   !Hud_IsMfdPageAvailable(
				   playerIdx,
				   (char)(g_players[playerIndex].mfd.page[g_players[playerIndex].mfd.activeIndex] + step))) {
			int activeIndex;

			activeIndex = g_players[playerIndex].mfd.activeIndex;
			if ((int)g_players[playerIndex].mfd.page[activeIndex] + step > 8) {
				if (!g_players[playerIdx].mapCameraState) {
					g_players[playerIdx].mfd.savedPage[activeIndex] = 0;
				}
				g_players[playerIdx].mfd.page[activeIndex] = 0;
				step = -1;
			}
			++step;
			if (step >= 8) {
				return;
			}
		}

		{
			int activeIndex;
			int page;

			activeIndex = g_players[playerIndex].mfd.activeIndex;
			page = g_players[playerIndex].mfd.page[activeIndex] + step;
			if (!g_players[playerIdx].mapCameraState) {
				g_players[playerIdx].mfd.savedPage[activeIndex] = (char)page;
			}
			g_players[playerIdx].mfd.page[activeIndex] = (uint8_t)page;
		}
		return;
	}

	while (step < 8 &&
		   !Hud_IsMfdPageAvailable(
			   playerIdx,
			   (char)(g_players[playerIndex].mfd.page[g_players[playerIndex].mfd.activeIndex] - step))) {
		int activeIndex;

		activeIndex = g_players[playerIndex].mfd.activeIndex;
		if ((uint8_t)(g_players[playerIndex].mfd.page[activeIndex] - step) > 8u) {
			if (!g_players[playerIdx].mapCameraState) {
				g_players[playerIdx].mfd.savedPage[activeIndex] = 8;
			}
			g_players[playerIdx].mfd.page[activeIndex] = 8;
			step = -1;
		}
		++step;
		if (step >= 8) {
			return;
		}
	}

	{
		int activeIndex;
		int page;

		activeIndex = g_players[playerIndex].mfd.activeIndex;
		page = g_players[playerIndex].mfd.page[activeIndex] - step;
		if (!g_players[playerIdx].mapCameraState) {
			g_players[playerIdx].mfd.savedPage[activeIndex] = (char)page;
		}
		g_players[playerIdx].mfd.page[activeIndex] = (uint8_t)page;
	}
}

// FUNCTION: XWA 0x47CB00
char Hud_IsMfdPageAvailable(uint16_t playerIdx, uint8_t page) {
	uint8_t result;

	switch (page) {
		case 0:
			if (g_missionHeader.body.goalsUnimportant ||
				g_missionHeader.body.missionType == XWA_MISSION_TYPE_QUICK_START ||
				g_missionHeader.body.missionType == XWA_MISSION_TYPE_SKIRMISH || g_provingGroundsModeActive) {
				result = 1;
			} else {
				result = 0;
			}
			break;

		case 1:
		case 2:
		case 3:
		case 4:
		case 5:
			result = 1;
			break;

		case 6:
			if (g_provingGroundsModeActive) {
				result = 0;
			} else {
				result = 1;
			}
			break;

		case 7:
			if (g_players[playerIdx].mfd.consolePageAvailable) {
				result = 1;
			} else {
				result = 0;
			}
			break;

		case 8:
			if (g_players[playerIdx].mapCameraState) {
				result = 1;
			} else {
				result = 0;
			}
			break;

		default:
			result = 0;
			break;
	}
	return result;
}

// FUNCTION: XWA 0x47CBB0
int Hud_ForceHudRefresh(int playerIdx, int mode) {
	int result;

	g_players[playerIdx].mfd.activeIndex = (uint8_t)mode;
	if (!g_players[playerIdx].mapCameraState && !g_inHangarReady) {
		g_players[playerIdx].mfd.savedActiveIndex = mode;
	}

	result = g_useHardware3D;
	if (!g_useHardware3D && playerIdx == g_localPlayer) {
		uint8_t savedLockBackBufferForHudDraw;

		g_hudElementEnabled[7].enabled = 1;
		g_hudElementEnabled[8].enabled = 1;
		savedLockBackBufferForHudDraw = (uint8_t)g_flightLockBackBufferForHudDraw;
		g_flightLockBackBufferForHudDraw = 1;
		FlightSurface_Lock();
		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		FlightText_SetClipRect(0, 0, (uint16_t)g_screenWidth, (uint16_t)g_screenHeight);
		g_flightFillClipRectFn();
		FlightSurface_Unlock();
		g_flightLockBackBufferForHudDraw = savedLockBackBufferForHudDraw;

		if (g_players[g_localPlayer].hudEnabled || g_filmPlaybackMode) {
			RenderScene_Initialize(1);
			g_hudElementEnabled[4].enabled = 1;
			g_hudElementEnabled[5].enabled = 1;
			g_hudElementEnabled[6].enabled = 1;
			g_hudElementEnabled[7].enabled = 1;
			g_hudElementEnabled[8].enabled = 1;
			g_hudElementEnabled[9].enabled = 1;
			if (g_filmPlaybackMode && !g_useHardware3D) {
				g_hudElementEnabled[10].enabled = 1;
				g_hudElementEnabled[11].enabled = 1;
			}
			Hud_RenderHud();
			return FlightDisplay_BlitRenderSurface();
		}

		g_sceneBypassCockpitMask = 1;
		RenderScene_Initialize(1);
		g_sceneBypassCockpitMask = 0;
		return FlightDisplay_BlitRenderSurface();
	}

	return result;
}

// FUNCTION: XWA 0x47CD00
void Hud_SetMfdPage(int playerIdx, int mfdIndex, uint8_t page) {
	if (!g_players[playerIdx].mapCameraState) {
		g_players[playerIdx].mfd.savedPage[mfdIndex] = (char)page;
	}
	g_players[playerIdx].mfd.page[mfdIndex] = page;
}

// FUNCTION: XWA 0x47CD30
void Hud_ToggleMfdSide(int playerIdx, int mfdIndex) {
	uint8_t enabled;

	do {
		if (mfdIndex == 1) {
			enabled = g_players[playerIdx].mfd.enabled[1] == 0;
			g_players[playerIdx].mfd.enabled[1] = (uint8_t)enabled;

			if (enabled == 1) {
				if (!g_players[playerIdx].mapCameraState) {
					g_players[playerIdx].mfd.savedSideEnabled[0] = 1;
				}
				g_players[playerIdx].mfd.activeIndex = 1;
				g_mfdLeftNeedsRedraw = 1;
				if (!g_players[playerIdx].mapCameraState && !g_inHangarReady) {
					g_players[playerIdx].mfd.savedActiveIndex = 1;
				}
				if (!g_useHardware3D) {
					if (playerIdx == g_localPlayer) {
						g_hudElementEnabled[7].enabled = 1;
						g_hudElementEnabled[8].enabled = 1;
						Hud_ClearFlightSurface();
						if (g_players[g_localPlayer].hudEnabled || g_filmPlaybackMode) {
							RenderScene_Initialize(1);
							g_hudElementEnabled[4].enabled = 1;
							g_hudElementEnabled[5].enabled = 1;
							g_hudElementEnabled[6].enabled = 1;
							g_hudElementEnabled[7].enabled = 1;
							g_hudElementEnabled[8].enabled = 1;
							g_hudElementEnabled[9].enabled = 1;
							if (g_filmPlaybackMode && !g_useHardware3D) {
								g_hudElementEnabled[10].enabled = 1;
								g_hudElementEnabled[11].enabled = 1;
							}
							Hud_RenderHud();
						} else {
							g_sceneBypassCockpitMask = 1;
							RenderScene_Initialize(1);
							g_sceneBypassCockpitMask = 0;
						}
						FlightDisplay_BlitRenderSurface();
					}
					if (!g_useHardware3D) {
						if (playerIdx == g_localPlayer) {
							if (!g_filmPlaybackMode) {
								Hud_UpdateHUDMask(4, 1);
							} else if (!g_filmOverlayActive) {
								Hud_UpdateHUDMask(4, 1);
							}
						}
						break;
					}
				}
				return;
			}

			if (!g_players[playerIdx].mapCameraState) {
				g_players[playerIdx].mfd.savedSideEnabled[0] = 0;
			}
			if (g_players[playerIdx].mfd.enabled[2] == 1) {
				g_players[playerIdx].mfd.activeIndex = 2;
				if (!g_players[playerIdx].mapCameraState && !g_inHangarReady) {
					g_players[playerIdx].mfd.savedActiveIndex = 2;
				}
				if (g_useHardware3D) {
					return;
				}
				if (playerIdx == g_localPlayer) {
					g_hudElementEnabled[7].enabled = 1;
					g_hudElementEnabled[8].enabled = 1;
					Hud_ClearFlightSurface();
					if (!g_players[g_localPlayer].hudEnabled && !g_filmPlaybackMode) {
						g_sceneBypassCockpitMask = 1;
						RenderScene_Initialize(1);
						g_sceneBypassCockpitMask = 0;
					} else {
						RenderScene_Initialize(1);
						g_hudElementEnabled[4].enabled = 1;
						g_hudElementEnabled[5].enabled = 1;
						g_hudElementEnabled[6].enabled = 1;
						g_hudElementEnabled[7].enabled = 1;
						g_hudElementEnabled[8].enabled = 1;
						g_hudElementEnabled[9].enabled = 1;
						if (g_filmPlaybackMode && !g_useHardware3D) {
							g_hudElementEnabled[10].enabled = 1;
							g_hudElementEnabled[11].enabled = 1;
						}
						Hud_RenderHud();
					}
					FlightDisplay_BlitRenderSurface();
				}
			} else {
				g_players[playerIdx].mfd.activeIndex = 0;
				if (!g_players[playerIdx].mapCameraState && !g_inHangarReady) {
					g_players[playerIdx].mfd.savedActiveIndex = 0;
				}
				if (g_useHardware3D) {
					return;
				}
				if (playerIdx == g_localPlayer) {
					g_hudElementEnabled[7].enabled = 1;
					g_hudElementEnabled[8].enabled = 1;
					Hud_ClearFlightSurface();
					if (!g_players[g_localPlayer].hudEnabled && !g_filmPlaybackMode) {
						g_sceneBypassCockpitMask = 1;
						RenderScene_Initialize(1);
						g_sceneBypassCockpitMask = 0;
					} else {
						RenderScene_Initialize(1);
						Hud_EnableHudDrawElements();
						Hud_RenderHud();
					}
					FlightDisplay_BlitRenderSurface();
				}
			}
			if (g_useHardware3D) {
				return;
			}
			if (playerIdx == g_localPlayer) {
				if (!g_filmPlaybackMode) {
					Hud_UpdateHUDMask(4, 0);
				} else if (!g_filmOverlayMfdVisible) {
					Hud_UpdateHUDMask(4, 0);
				}
			}
			break;
			return;
		}

		enabled = g_players[playerIdx].mfd.enabled[2] == 0;
		g_players[playerIdx].mfd.enabled[2] = (uint8_t)enabled;

		if (enabled == 1) {
			if (!g_players[playerIdx].mapCameraState) {
				g_players[playerIdx].mfd.savedSideEnabled[1] = 1;
			}
			g_mfdRightNeedsRedraw = 1;
			g_players[playerIdx].mfd.activeIndex = 2;
			if (!g_players[playerIdx].mapCameraState && !g_inHangarReady) {
				g_players[playerIdx].mfd.savedActiveIndex = 2;
			}
			if (!g_useHardware3D) {
				if (playerIdx == g_localPlayer) {
					g_hudElementEnabled[7].enabled = 1;
					g_hudElementEnabled[8].enabled = 1;
					Hud_ClearFlightSurface();
					if (g_players[g_localPlayer].hudEnabled || g_filmPlaybackMode) {
						RenderScene_Initialize(1);
						Hud_EnableHudDrawElements();
						Hud_RenderHud();
					} else {
						g_sceneBypassCockpitMask = 1;
						RenderScene_Initialize(1);
						g_sceneBypassCockpitMask = 0;
					}
					FlightDisplay_BlitRenderSurface();
				}
				if (!g_useHardware3D) {
					if (playerIdx == g_localPlayer) {
						if (!g_filmPlaybackMode) {
							Hud_UpdateHUDMask(5, 1);
						} else if (!g_filmOverlayActive) {
							Hud_UpdateHUDMask(5, 1);
						}
					}
					break;
				}
			}
			return;
		}

		if (!g_players[playerIdx].mapCameraState) {
			g_players[playerIdx].mfd.savedSideEnabled[1] = 0;
		}
		if (g_players[playerIdx].mfd.enabled[1] == 1) {
			g_players[playerIdx].mfd.activeIndex = 1;
			if (!g_players[playerIdx].mapCameraState && !g_inHangarReady) {
				g_players[playerIdx].mfd.savedActiveIndex = 1;
			}
			if (g_useHardware3D) {
				return;
			}
			if (playerIdx == g_localPlayer) {
				g_hudElementEnabled[7].enabled = 1;
				g_hudElementEnabled[8].enabled = 1;
				Hud_ClearFlightSurface();
				if (g_players[g_localPlayer].hudEnabled || g_filmPlaybackMode) {
					RenderScene_Initialize(1);
					Hud_EnableHudDrawElements();
					Hud_RenderHud();
					FlightDisplay_BlitRenderSurface();
				} else {
					g_sceneBypassCockpitMask = 1;
					RenderScene_Initialize(1);
					g_sceneBypassCockpitMask = 0;
					FlightDisplay_BlitRenderSurface();
				}
			}
		} else {
			g_players[playerIdx].mfd.activeIndex = 0;
			if (!g_players[playerIdx].mapCameraState && !g_inHangarReady) {
				g_players[playerIdx].mfd.savedActiveIndex = 0;
			}
			if (g_useHardware3D) {
				return;
			}
			if (playerIdx == g_localPlayer) {
				g_hudElementEnabled[7].enabled = 1;
				g_hudElementEnabled[8].enabled = 1;
				Hud_RedrawSoftwareHudFrame();
			}
		}
		if (g_useHardware3D) {
			return;
		}
		if (playerIdx == g_localPlayer) {
			if (!g_filmPlaybackMode) {
				Hud_UpdateHUDMask(5, 0);
			} else if (!g_filmOverlayMfdVisible) {
				Hud_UpdateHUDMask(5, 0);
			}
		}
		break;
	} while (0);

	if (!g_useHardware3D && playerIdx == g_localPlayer) {
		g_hudElementEnabled[7].enabled = 1;
		g_hudElementEnabled[8].enabled = 1;
		Hud_ClearFlightSurface();
		if (g_players[g_localPlayer].hudEnabled || g_filmPlaybackMode) {
			RenderScene_Initialize(1);
			Hud_EnableHudDrawElements();
			Hud_RenderHud();
			FlightDisplay_BlitRenderSurface();
		} else {
			g_sceneBypassCockpitMask = 1;
			RenderScene_Initialize(1);
			g_sceneBypassCockpitMask = 0;
			FlightDisplay_BlitRenderSurface();
		}
	}
}

// FUNCTION: XWA 0x47D320
void Hud_EnterPlayerMapView(int playerIdx) {
	uint8_t savedLockBackBufferForHudDraw;

	g_players[playerIdx].hudEnabled = 1;

	if (!g_useHardware3D && playerIdx == g_localPlayer) {
		if (g_hudElementEnabled[1].enabled) {
			Hud_UpdateHUDMask(0, 0);
		}
		if (g_hudElementEnabled[2].enabled) {
			Hud_UpdateHUDMask(1, 0);
		}
		if (g_hudElementEnabled[3].enabled) {
			Hud_UpdateHUDMask(2, 0);
		}
		if (!g_hudElementEnabled[0].enabled) {
			g_hudElementEnabled[0].enabled = 1;
			Hud_UpdateHUDMask(3, 1);
		}

		savedLockBackBufferForHudDraw = (uint8_t)g_flightLockBackBufferForHudDraw;
		g_flightLockBackBufferForHudDraw = 1;
		FlightSurface_Lock();
		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		FlightText_SetClipRect(0, 0, (uint16_t)g_screenWidth, (uint16_t)g_screenHeight);
		g_flightFillClipRectFn();
		FlightSurface_Unlock();
		g_flightLockBackBufferForHudDraw = savedLockBackBufferForHudDraw;
	}

	g_players[playerIdx].mapCameraState = 0xffu;
	if (!g_players[playerIdx].mfd.enabled[1]) {
		Hud_ToggleMfdSide(playerIdx, 1);
	}
	if (!g_players[playerIdx].mfd.enabled[2]) {
		Hud_ToggleMfdSide(playerIdx, 2);
	}

	if (!g_players[playerIdx].mapCameraState) {
		g_players[playerIdx].mfd.savedPage[1] = 8;
	}
	g_players[playerIdx].mfd.page[1] = 8;
	if (!g_players[playerIdx].mapCameraState) {
		g_players[playerIdx].mfd.savedPage[2] = 2;
	}
	g_players[playerIdx].mfd.page[2] = 2;

	g_players[playerIdx].mfd.activeIndex = 1;
	if (!g_players[playerIdx].mapCameraState && !g_inHangarReady) {
		g_players[playerIdx].mfd.savedActiveIndex = 1;
	}

	if (!g_useHardware3D && playerIdx == g_localPlayer) {
		g_hudElementEnabled[7].enabled = 1;
		g_hudElementEnabled[8].enabled = 1;

		savedLockBackBufferForHudDraw = (uint8_t)g_flightLockBackBufferForHudDraw;
		g_flightLockBackBufferForHudDraw = 1;
		FlightSurface_Lock();
		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		FlightText_SetClipRect(0, 0, (uint16_t)g_screenWidth, (uint16_t)g_screenHeight);
		g_flightFillClipRectFn();
		FlightSurface_Unlock();
		g_flightLockBackBufferForHudDraw = savedLockBackBufferForHudDraw;

		if (g_players[g_localPlayer].hudEnabled || g_filmPlaybackMode) {
			RenderScene_Initialize(1);
			g_hudElementEnabled[4].enabled = 1;
			g_hudElementEnabled[5].enabled = 1;
			g_hudElementEnabled[6].enabled = 1;
			g_hudElementEnabled[7].enabled = 1;
			g_hudElementEnabled[8].enabled = 1;
			g_hudElementEnabled[9].enabled = 1;
			if (g_filmPlaybackMode && !g_useHardware3D) {
				g_hudElementEnabled[10].enabled = 1;
				g_hudElementEnabled[11].enabled = 1;
			}
			Hud_RenderHud();
		} else {
			g_sceneBypassCockpitMask = 1;
			RenderScene_Initialize(1);
			g_sceneBypassCockpitMask = 0;
		}
		FlightDisplay_BlitRenderSurface();
	}

	g_mfdLeftNeedsRedraw = 1;
	g_mfdRightNeedsRedraw = 1;

	if (playerIdx == g_localPlayer && !g_useHardware3D) {
		savedLockBackBufferForHudDraw = (uint8_t)g_flightLockBackBufferForHudDraw;
		g_flightLockBackBufferForHudDraw = 1;
		FlightSurface_Lock();
		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		FlightText_SetClipRect(0, 0, (uint16_t)g_screenWidth, (uint16_t)g_screenHeight);
		g_flightFillClipRectFn();
		FlightSurface_Unlock();
		g_flightLockBackBufferForHudDraw = savedLockBackBufferForHudDraw;

		if (!g_players[g_localPlayer].hudEnabled && !g_filmPlaybackMode) {
			g_sceneBypassCockpitMask = 1;
			RenderScene_Initialize(1);
			g_sceneBypassCockpitMask = 0;
			FlightDisplay_BlitRenderSurface();
			return;
		}

		RenderScene_Initialize(1);
		g_hudElementEnabled[4].enabled = 1;
		g_hudElementEnabled[5].enabled = 1;
		g_hudElementEnabled[6].enabled = 1;
		g_hudElementEnabled[7].enabled = 1;
		g_hudElementEnabled[8].enabled = 1;
		g_hudElementEnabled[9].enabled = 1;
		if (g_filmPlaybackMode && !g_useHardware3D) {
			g_hudElementEnabled[10].enabled = 1;
			g_hudElementEnabled[11].enabled = 1;
		}
		Hud_RenderHud();
		FlightDisplay_BlitRenderSurface();
	}
}

// FUNCTION: XWA 0x47D6A0
void Hud_ResetHudRuntimeState(void) {
	int playerIdx;

#ifdef XWA_MODERN
	XwaSnapshotHud_Reset();
#endif

	g_hudElementEnabled[0].enabled = 1;
	g_hudElementEnabled[1].enabled = 1;
	g_hudElementEnabled[2].enabled = 1;
	g_hudElementEnabled[3].enabled = 1;
	playerIdx = g_localPlayer;
	g_reticleLaserHardpointCount = 0;
	g_hudLaserChargeDisplayDrawn = 0;
	g_hudShieldPercentLabelsInitialized = 0;
	g_systemMessagePaneVisible = 0;
	g_flightGroupMessagePaneVisible = 0;
	g_readyMessagePaneVisible = 0;
	g_players[playerIdx].padlockActive = 0;
}

#ifndef XWA_MODERN
#pragma optimize("y", off)
#endif
// FUNCTION: XWA 0x48F350
void sw3d_BlitOccludedSpan(const uint16_t* srcRaster, int startX, int endX, int scanY, float depth) {
	SceneSpan* span;
	int drawX;

	srcRaster = (const uint16_t*)((const uint8_t*)srcRaster - g_flight16bppBytesPerPixel * startX);
	drawX = startX;
	g_sw3dScanlineByteOffset =
		g_flight16bppBytesPerPixel * g_flightVpX + g_surfacePitch * (scanY + g_flightVpY);

	span = ((SceneSpan**)g_scanlineSpanHeads)[scanY];
	while (span != NULL) {
		int spanEnd;

		spanEnd = span->endX;
		if (spanEnd <= drawX) {
			span = span->next;
			continue;
		}
		if (span->startX > drawX) {
			break;
		}

		if (depth <= span->pFace->minVertW) {
			drawX = spanEnd;
			startX = drawX;
			if (spanEnd >= endX) {
				return;
			}
		} else if (depth < span->pFace->maxVertW) {
			float spanDepth;

			spanDepth = (float)scanY * span->pFace->gradients[7] + span->pFace->gradients[8];
			spanDepth = (float)startX * span->pFace->gradients[6] + spanDepth;
			if (depth <= spanDepth) {
				if (span->pFace->gradients[6] >= 0.0f) {
					drawX = spanEnd;
					startX = drawX;
					if (spanEnd >= endX) {
						return;
					}
				} else {
					int limitX;
					int deltaX;
					float limitDepth;

					limitX = spanEnd;
					if (limitX >= endX) {
						limitX = endX;
					}
					deltaX = limitX - drawX;
					limitDepth = (float)deltaX * span->pFace->gradients[6] + spanDepth;
					if (depth <= limitDepth) {
						if (spanEnd >= endX) {
							return;
						}
						drawX = spanEnd;
						startX = drawX;
					} else {
						drawX += (int)((float)deltaX - (depth - limitDepth) / -span->pFace->gradients[6]);
						startX = drawX;
						if (drawX >= endX) {
							return;
						}
					}
				}
			} else if (span->pFace->gradients[6] > 0.0f) {
				int limitX;
				int deltaX;
				float limitDepth;

				limitX = spanEnd;
				if (limitX > endX) {
					limitX = endX;
				}
				deltaX = limitX - drawX;
				limitDepth = (float)deltaX * span->pFace->gradients[6] + spanDepth;
				if (depth < limitDepth) {
					endX = drawX + (int)((float)deltaX - (depth - limitDepth) / -span->pFace->gradients[6]);
					if (drawX >= endX) {
						return;
					}
				}
			}
		}

		span = span->next;
	}

	while (span != NULL) {
		int spanStart;

		spanStart = span->startX;
		if (spanStart >= endX) {
			break;
		}

		if (depth <= span->pFace->minVertW) {
			int copyCount;

			copyCount = spanStart - drawX;
			if (copyCount > 0) {
				const uint8_t* src;
				uint8_t* dst;

				src = (const uint8_t*)srcRaster + g_flight16bppBytesPerPixel * drawX;
				dst = (uint8_t*)g_surfacePixels + g_sw3dScanlineByteOffset + startX + startX;
				do {
					dst[0] = src[0];
					dst[1] = src[1];
					src += 2;
					dst += 2;
				} while (--copyCount != 0);
			}

			drawX = span->endX;
			startX = drawX;
			if (drawX >= endX) {
				return;
			}
		} else if (depth < span->pFace->maxVertW) {
			float spanDepth;

			spanDepth = (float)scanY * span->pFace->gradients[7] + span->pFace->gradients[8];
			spanDepth = (float)spanStart * span->pFace->gradients[6] + spanDepth;
			if (depth <= spanDepth) {
				int copyCount;

				copyCount = spanStart - drawX;
				if (copyCount > 0) {
					const uint8_t* src;
					uint8_t* dst;

					src = (const uint8_t*)srcRaster + g_flight16bppBytesPerPixel * drawX;
					dst = (uint8_t*)g_surfacePixels + g_sw3dScanlineByteOffset + startX + startX;
					do {
						dst[0] = src[0];
						dst[1] = src[1];
						src += 2;
						dst += 2;
					} while (--copyCount != 0);
				}

				drawX = span->endX;
				if (span->pFace->gradients[6] >= 0.0f) {
					startX = drawX;
					if (drawX >= endX) {
						return;
					}
				} else if (drawX >= endX) {
					float limitDepth;
					int skip;

					limitDepth = (float)(endX - spanStart) * span->pFace->gradients[6] + spanDepth;
					if (depth <= limitDepth) {
						return;
					}
					skip = (int)((depth - limitDepth) / -span->pFace->gradients[6]);
					drawX = endX - skip;
					startX = drawX;
					if (drawX >= endX) {
						return;
					}
				} else {
					float limitDepth;

					limitDepth = (float)(drawX - spanStart) * span->pFace->gradients[6] + spanDepth;
					if (depth > limitDepth) {
						drawX -= (int)((depth - limitDepth) / -span->pFace->gradients[6]);
					}
					startX = drawX;
				}
			} else if (span->pFace->gradients[6] > 0.0f) {
				int spanEnd;

				spanEnd = span->endX;
				if (spanEnd >= endX) {
					float limitDepth;

					limitDepth = (float)(endX - spanStart) * span->pFace->gradients[6] + spanDepth;
					if (depth < limitDepth) {
						int copyCount;

						copyCount = spanStart +
									(int)((float)(endX - spanStart) -
										  (depth - limitDepth) / -span->pFace->gradients[6]) -
									drawX;
						if (copyCount > 0) {
							const uint8_t* src;
							uint8_t* dst;

							src = (const uint8_t*)srcRaster + g_flight16bppBytesPerPixel * drawX;
							dst = (uint8_t*)g_surfacePixels + g_sw3dScanlineByteOffset + startX + startX;
							do {
								dst[0] = src[0];
								dst[1] = src[1];
								src += 2;
								dst += 2;
							} while (--copyCount != 0);
						}
						return;
					}
				} else {
					float limitDepth;

					limitDepth = (float)(spanEnd - spanStart) * span->pFace->gradients[6] + spanDepth;
					if (depth < limitDepth) {
						int copyCount;

						copyCount =
							spanEnd - (int)((depth - limitDepth) / -span->pFace->gradients[6]) - drawX;
						if (copyCount > 0) {
							const uint8_t* src;
							uint8_t* dst;

							src = (const uint8_t*)srcRaster + g_flight16bppBytesPerPixel * drawX;
							dst = (uint8_t*)g_surfacePixels + g_sw3dScanlineByteOffset + startX + startX;
							do {
								dst[0] = src[0];
								dst[1] = src[1];
								src += 2;
								dst += 2;
							} while (--copyCount != 0);
						}
						drawX = span->endX;
						startX = drawX;
					}
				}
			}
		}

		span = span->next;
	}

	{
		int copyCount;

		copyCount = endX - drawX;
		if (copyCount > 0) {
			const uint8_t* src;
			uint8_t* dst;

			src = (const uint8_t*)srcRaster + g_flight16bppBytesPerPixel * drawX;
			dst = (uint8_t*)g_surfacePixels + g_sw3dScanlineByteOffset + startX + startX;
			do {
				dst[0] = src[0];
				dst[1] = src[1];
				src += 2;
				dst += 2;
			} while (--copyCount != 0);
		}
	}
}
#ifndef XWA_MODERN
#pragma optimize("y", on)
#endif

// FUNCTION: XWA 0x48F850
void Hud_DrawBoxInXTrans(int x, int y, int width, int height, int colorIdx, int depth) {
	uint16_t* span;
	int right;
	int bottom;
	int cornerWidth;
	int cornerHeight;
	float spanDepth;
	uint16_t spanColor;
	int i;

	bottom = y + height;
	if (bottom <= 0) {
		return;
	}

	right = x + width;
	if (right <= 0) {
		return;
	}

	if (x >= g_flightVpWidth) {
		return;
	}

	if (y >= g_flightVpHeight || height <= 0 || width <= 0) {
		return;
	}

	if (g_useHardware3D) {
		Hud_DrawBoxOverlayHW(x, y, width, height, colorIdx, depth);
		return;
	}

	cornerWidth = width >> 3;
	cornerHeight = height >> 3;
	if (cornerWidth < 3) {
		cornerWidth = 3;
	}
	if (cornerHeight < 3) {
		cornerHeight = 3;
	}
	if (cornerWidth > width) {
		cornerWidth = width;
	}
	if (cornerHeight > height) {
		cornerHeight = height;
	}

	span = g_panelBoxSpanScratch;
	if (x > 0) {
		span = &g_panelBoxSpanScratch[x];
	}
	spanColor = g_flightTextPalette[colorIdx];
	{
		uint16_t* spanCursor;

		spanCursor = span;
		i = cornerWidth;
		while (i > 0) {
			*spanCursor++ = spanColor;
			--i;
		}
	}

	if (depth < 1) {
		depth = 1;
	}
	spanDepth = (float)((double)(uint32_t)g_projScaleInt / (double)depth);

	if (!g_flightSurfaceAlreadyLocked) {
		FlightSurface_Lock();
	}

	if (y >= 0) {
		int spanStart;
		int spanEnd;

		spanEnd = x + cornerWidth;
		spanStart = x;
		if (spanEnd > 0 && x < g_flightVpWidth) {
			if (spanStart < 0) {
				spanStart = 0;
			}
			if (spanEnd > g_flightVpWidth) {
				spanEnd = g_flightVpWidth;
			}
			sw3d_BlitOccludedSpan(span, spanStart, spanEnd, y, spanDepth);
		}

		spanEnd = x + width;
		spanStart = spanEnd - cornerWidth;
		if (spanEnd > 0 && spanStart < g_flightVpWidth) {
			if (spanStart < 0) {
				spanStart = 0;
			}
			if (spanEnd > g_flightVpWidth) {
				spanEnd = g_flightVpWidth;
			}
			sw3d_BlitOccludedSpan(span, spanStart, spanEnd, y, spanDepth);
		}
	}

	if (bottom <= g_flightVpHeight) {
		int spanStart;
		int spanEnd;

		spanEnd = x + cornerWidth;
		spanStart = x;
		if (spanEnd > 0 && x < g_flightVpWidth) {
			if (spanStart < 0) {
				spanStart = 0;
			}
			if (spanEnd > g_flightVpWidth) {
				spanEnd = g_flightVpWidth;
			}
			sw3d_BlitOccludedSpan(span, spanStart, spanEnd, bottom - 1, spanDepth);
		}

		spanEnd = x + width;
		spanStart = spanEnd - cornerWidth;
		if (spanEnd > 0 && spanStart < g_flightVpWidth) {
			if (spanStart < 0) {
				spanStart = 0;
			}
			if (spanEnd > g_flightVpWidth) {
				spanEnd = g_flightVpWidth;
			}
			sw3d_BlitOccludedSpan(span, spanStart, spanEnd, bottom - 1, spanDepth);
		}
	}

	if (cornerHeight > 1) {
		int scanY;
		int remaining;

		scanY = y + 1;
		remaining = cornerHeight - 1;
		do {
			if (scanY >= 0 && scanY < g_flightVpHeight) {
				if (x >= 0) {
					sw3d_BlitOccludedSpan(span, x, x + 1, scanY, spanDepth);
				}
				if (right <= g_flightVpWidth) {
					sw3d_BlitOccludedSpan(span, right - 1, right, scanY, spanDepth);
				}
			}
			++scanY;
			--remaining;
		} while (remaining != 0);
	}

	{
		int rowOffset;
		int lastRow;
		int scanY;

		rowOffset = height - cornerHeight;
		lastRow = height - 1;
		if (rowOffset < lastRow) {
			scanY = rowOffset + y;
			do {
				if (rowOffset >= cornerHeight && scanY >= 0 && scanY < g_flightVpHeight) {
					if (x >= 0) {
						sw3d_BlitOccludedSpan(span, x, x + 1, scanY, spanDepth);
					}
					if (right <= g_flightVpWidth) {
						sw3d_BlitOccludedSpan(span, right - 1, right, scanY, spanDepth);
					}
				}
				++rowOffset;
				++scanY;
			} while (rowOffset < lastRow);
		}
	}

	if ((g_players[g_localPlayer].mfd.enabled[0] || HUD_EXTERIOR_HIDES_HUD() ||
		 (g_filmPlaybackMode && g_filmOverlayActive == 1)) &&
		!g_inHangarReady && colorIdx == 59) {
		int centerX;
		int centerY;

		centerX = x + width / 2;
		if (centerX > 0 && centerX < (int16_t)g_screenWidth) {
			centerY = y + height / 2;
			if (centerY > 0 && centerY < (int16_t)g_screenHeight) {
				Hud_DrawTargetBoxReadout(x, y, width, height);
			}
		}
	}

	if (!g_flightSurfaceAlreadyLocked) {
		FlightSurface_Unlock();
	}
}

// FUNCTION: XWA 0x497AF0
void Hud_ResetFlightMessagePanes(int forceExpireActiveMessages) {
	if (g_flightMessagePaneLayoutInitSentinel == -1) {
		if (g_flightResolutionMode >= FLIGHT_RES_640x480 && g_flightResolutionMode <= FLIGHT_RES_1600x1200) {
			g_unusedFlightMessagePaneLayoutScalar0 = 6;
			g_flightMessagePaneLayoutInitSentinel = 85;
			g_unusedFlightMessagePaneLayout505 = 505;
			g_unusedFlightMessagePaneLayoutScalar1 = 53;
			g_unusedFlightMessagePaneLayoutScalar2 = 85;
			g_unusedFlightMessagePaneLayoutScalar3 = 64;
			g_unusedFlightMessagePaneLayoutScalar4 = 555;
			g_unusedFlightMessagePaneLayoutScalar5 = 75;
			g_unusedFlightMessagePaneLayout150 = 150;
			g_unusedFlightMessagePaneLayoutScalar6 = 89;
			g_unusedFlightMessagePaneLayoutScalar7 = 530;
			g_unusedFlightMessagePaneLayoutScalar8 = 100;
		}
	} else if (forceExpireActiveMessages) {
		++g_flightMessagePanesForceExpire;
	}

	FlightSurface_Lock();
	FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
	FlightText_SetWordWrap(0);
	FlightText_SetClearLineBackground(0);
	FlightText_SetFontTier(1);
	Hud_DrawNetworkStatusIndicators();
	FlightText_SetColor(0x43u);
	g_messageLogFileWriteRequested = 0;
	g_readyMessageQueueCount = 0;
	g_messageLogTotalCount = 0;
	g_messageLogWriteIndex = 0xffff;
	g_unusedReadyMessagePaneInitialState = g_readyMessagePaneQueue[0].stateOrMessageId;
	g_readyMessagePaneQueue[0].stateOrMessageId = 0xffff;
	g_systemMessagePane.stateOrMessageId = 0xffff;
	g_flightGroupMessagePane.stateOrMessageId = 0xffff;
	g_targetDescriptionMessageId = MSG_TARGET_RELS;
	Hud_ClearReadyMessageTextPane();
	Hud_ClearSystemTextPane();
	Hud_ClearFlightGroupTextPane();
	FlightSurface_Unlock();
}

// FUNCTION: XWA 0x497C50
void msg_writeMessageLogFile(void) {
#ifdef XWA_MODERN
	int logIndex;
	XwaFile* stream;
	char fileName[16];

	if (g_messageLogWriteIndex == 0xffffu) {
		return;
	}

	logIndex = 0;
	for (;;) {
		snprintf(fileName, sizeof(fileName), "msglog%d.txt", logIndex);
		stream = File_Open(AERON_VFS_ROOT_USER, fileName, "r");
		if (stream == NULL) {
			break;
		}

		if (logIndex == 99) {
			File_Close(stream);
			break;
		}

		File_Close(stream);
		++logIndex;
		if (logIndex >= 100) {
			stream = NULL;
			break;
		}
	}

	stream = File_Open(AERON_VFS_ROOT_USER, fileName, "a");
	if (stream != NULL) {
		uint16_t messageIndex;

		for (messageIndex = 0; messageIndex < g_messageLogWriteIndex; ++messageIndex) {
			HudInFlightMessageRecord* record;
			const char* text;
			int prefix;
			char line[128];
			int lineLength;

			record = &g_messageLogRecords[messageIndex];
			text = record->text;
			prefix = (int)(signed char)record->text[0];
			if (prefix < 9) {
				text = &record->text[1];
				if (prefix == 1 && text[0] >= '0' && text[0] <= '3') {
					text = &record->text[2];
				}
			}

			lineLength = snprintf(line, sizeof(line), "%s\t%d:%d:%d\n", text, record->clockHour,
								  record->clockMinute, record->clockTick);
			if (lineLength > 0) {
				if ((size_t)lineLength >= sizeof(line)) {
					lineLength = (int)sizeof(line) - 1;
				}
				File_WriteCount(stream, line, (size_t)lineLength);
			}
		}

		File_Close(stream);
	}
#else
	int logIndex;
	int messageIndex;
	FILE* stream;
	char fileName[16];
	int prefix;
	char* text;
	HudInFlightMessageRecord* record;

	if (g_messageLogWriteIndex == 0xffffu) {
		return;
	}

	for (logIndex = 0; logIndex < 100; ++logIndex) {
		sprintf(fileName, g_messageLogFileNameFormat, logIndex);
		stream = fopen(fileName, "r");
		if (stream == NULL || logIndex == 99) {
			if (stream != NULL) {
				fclose(stream);
			}
			stream = fopen(fileName, "a");
			break;
		}
	}

	if (stream != NULL) {
		for (messageIndex = 0; messageIndex < g_messageLogWriteIndex; ++messageIndex) {
			record = &g_messageLogRecords[messageIndex];
			text = record->text;
			prefix = (int)(signed char)record->text[0];
			if (prefix < 9) {
				++text;
				if (prefix == 1 && text[0] >= '0' && text[0] <= '3') {
					++text;
				}
			}

			fprintf(stream, g_messageLogLineFormat, text, record->clockHour, record->clockMinute,
					record->clockTick);
		}

		fclose(stream);
	}
#endif
}

#ifdef XWA_MODERN
typedef char hud_modern_message_count[(MSG_MODERN_END == XWA_IN_FLIGHT_MESSAGE_COUNT) ? 1 : -1];
#endif

// FUNCTION: XWA 0x497D40
void msg_emitInFlightMessage(int messageId, int playerIdx) {
	HudInFlightMessageRecord record;
	const char* src;
	uint16_t argIndex;
	uint16_t textIndex;
	uint8_t paneType;
	int16_t paneTypeSigned;

	if (g_flightSimSideEffectsSuppressed) {
		return;
	}
	if (playerIdx != g_localPlayer) {
		return;
	}

	record.stateOrMessageId = (uint16_t)messageId;
	if (g_missionTimeLimitActive) {
		record.clockWord = g_missionCountdownClock.subsecondTicks;
		record.clockTick = g_missionCountdownClock.seconds;
		record.clockMinute = g_missionCountdownClock.minutes;
		record.clockHour = g_missionCountdownClock.hours;
	} else {
		record.clockWord = (uint16_t)g_missionElapsedClock.subsecondTicks;
		record.clockTick = g_missionElapsedClock.seconds;
		record.clockMinute = g_missionElapsedClock.minutes;
		record.clockHour = g_missionElapsedClock.hours;
	}
	record.ageTicks = 0;
	record.showCount = 0;
	record.senderIff = g_msgSenderIff;
	record.voiceSfxId = g_pendingHudMessageVoiceSfxId;
	src = g_strInFlightMessages[messageId];
	argIndex = 0;
	textIndex = 0;
	while (*src != '\0' && textIndex < 70u) {
		if (*src == '*') {
			uint16_t arg;
			const char* argText;

			++src;
			arg = g_msgArgTable[argIndex++];
			if (arg >= 0x8000u) {
				argText = g_msgPtrs[arg & 0x7fffu];
			} else {
				argText = g_strInFlightMessages[arg];
			}

			while (*argText != '\0' && textIndex < 70u) {
				record.text[textIndex++] = *argText++;
			}
		} else if (*src == '&') {
			uint16_t width;
			uint16_t value;
			int16_t started;

			++src;
			width = (uint8_t)*src;
			++src;
			value = g_msgArgTable[argIndex++];
			started = 0;
			while (width > 0u) {
				uint16_t divisor;
				uint16_t digit;
				int16_t outChar;

				if (textIndex >= 70u) {
					break;
				}

				divisor = g_flightTextDecimalDivisors[width];
				digit = (uint16_t)(value / divisor);
				value = (uint16_t)(value - divisor * digit);
				if (started || width <= 1u || digit != 0) {
					started = 1;
					if (digit > 9u) {
						digit = 9;
					}
					outChar = (int16_t)(digit + '0');
				} else {
					outChar = ' ';
				}

				if (outChar != ' ') {
					record.text[textIndex++] = (char)outChar;
				}
				--width;
			}
		} else {
			record.text[textIndex++] = *src++;
		}
	}
	if (textIndex < 70u) {
		record.text[textIndex] = '\0';
	} else {
		record.text[69] = '\0';
	}

	src = g_strInFlightMessages[messageId];
	while (*src == '{' || *src == '}') {
		++src;
	}
	if ((uint8_t)*src < 9u) {
		paneType = (uint8_t)*src;
	} else {
		paneType = 6;
	}
	record.paneType = paneType;
	paneTypeSigned = (int16_t)paneType;

	if (!g_replayViewMode && (paneTypeSigned == 2 || paneTypeSigned == 1)) {
		++g_messageLogTotalCount;
		if (++g_messageLogWriteIndex == 300u) {
			if (g_messageLogFileWriteRequested) {
				msg_writeMessageLogFile();
			}
			g_messageLogWriteIndex = 0;
			g_messageLogWrapped = 1;
		}

		g_messageLogRecords = (HudInFlightMessageRecord*)Memory_LockHandle(g_messageLogHandle);
		Memory_UnlockHandle(g_messageLogHandle);
		memcpy(&g_messageLogRecords[g_messageLogWriteIndex], &record, sizeof(record));
	}

	if (paneTypeSigned != 3 && paneTypeSigned != 4 && paneTypeSigned != 7) {
		if (paneTypeSigned == 8) {
			memcpy(&g_flightGroupMessagePane, &record, sizeof(g_flightGroupMessagePane));
			Hud_ShowFlightMessagePane(8, 0);
			return;
		}

		if (g_readyMessagePaneQueue[0].stateOrMessageId != 0xffffu) {
			switch (g_readyMessagePaneQueue[0].paneType) {
				case 1:
					if (paneTypeSigned == 2 || paneTypeSigned == 1) {
						int oldCount;

						oldCount = g_readyMessageQueueCount++;
						memcpy(&g_readyMessagePaneQueue[oldCount + 1], &record, sizeof(record));
						if (g_readyMessageQueueCount >= 10u) {
							--g_readyMessageQueueCount;
						}
						paneTypeSigned = 0;
						break;
					}
					if (g_readyMessagePaneQueue[0].showCount < 2u &&
						g_readyMessagePaneQueue[0].ageTicks == 0) {
						uint8_t queueCount;
						uint16_t dstIndex;

						queueCount = g_readyMessageQueueCount;
						dstIndex = (uint16_t)queueCount + 1u;
						while (dstIndex > 0u) {
							memcpy(&g_readyMessagePaneQueue[dstIndex], &g_readyMessagePaneQueue[dstIndex - 1],
								   sizeof(g_readyMessagePaneQueue[0]));
							--dstIndex;
						}
						++queueCount;
						g_readyMessageQueueCount = queueCount;
						if (queueCount >= 10u) {
							g_readyMessageQueueCount = (uint8_t)(queueCount - 1u);
						}
					}
					break;
				case 2:
				case 5:
					if (paneTypeSigned == 2 || paneTypeSigned == 1) {
						int oldCount;

						oldCount = g_readyMessageQueueCount++;
						memcpy(&g_readyMessagePaneQueue[oldCount + 1], &record, sizeof(record));
						if (g_readyMessageQueueCount >= 10u) {
							--g_readyMessageQueueCount;
						}
						paneTypeSigned = 0;
						break;
					}
					if (g_readyMessagePaneQueue[0].showCount < 2u &&
						g_readyMessagePaneQueue[0].ageTicks == 0) {
						uint8_t queueCount;
						uint16_t dstIndex;

						queueCount = g_readyMessageQueueCount;
						dstIndex = (uint16_t)queueCount + 1u;
						while (dstIndex > 0u) {
							memcpy(&g_readyMessagePaneQueue[dstIndex], &g_readyMessagePaneQueue[dstIndex - 1],
								   sizeof(g_readyMessagePaneQueue[0]));
							--dstIndex;
						}
						++queueCount;
						g_readyMessageQueueCount = queueCount;
						if (queueCount >= 10u) {
							g_readyMessageQueueCount = (uint8_t)(queueCount - 1u);
						}
					}
					break;
				case 4:
					if (paneTypeSigned == 2 || paneTypeSigned == 1) {
						int oldCount;

						oldCount = g_readyMessageQueueCount++;
						memcpy(&g_readyMessagePaneQueue[oldCount + 1], &record, sizeof(record));
						if (g_readyMessageQueueCount >= 10u) {
							--g_readyMessageQueueCount;
						}
						paneTypeSigned = 0;
						break;
					}
					break;
				case 3:
				case 6:
				case 7:
				case 8:
					break;
				default:
					paneTypeSigned = 0;
					break;
			}
		}

		if (paneTypeSigned != 0) {
			memcpy(g_readyMessagePaneQueue, &record, sizeof(g_readyMessagePaneQueue[0]));
			Hud_ShowFlightMessagePane(paneTypeSigned, 1);
		}
		g_pendingHudMessageVoiceSfxId = 0;
		return;
	}

	if ((g_flightSystemMessagesEnabled || messageId == MSG_SYSTEMSGS_DISABLED) &&
		(g_systemMessagePane.stateOrMessageId == 0xffffu || g_systemMessagePane.paneType != 4u ||
		 paneTypeSigned == 7)) {
		memcpy(&g_systemMessagePane, &record, sizeof(g_systemMessagePane));
		Hud_ShowFlightMessagePane(paneTypeSigned, 0);
	}
}

// FUNCTION: XWA 0x4982C0
void Hud_ShowFlightMessagePane(int16_t paneType, char playVoice) {
	if (g_readyMessagePaneQueue[0].stateOrMessageId == 0xffffu && paneType != 3 && paneType != 8 &&
		paneType != 4 && paneType != 7) {
		return;
	}

	if (playVoice && g_readyMessagePaneQueue[0].voiceSfxId != 0 &&
		g_readyMessagePaneQueue[0].showCount == 0 && g_gameConfig.voiceSpecialEnabled) {
		fsfx_QueueVoiceSfx(g_readyMessagePaneQueue[0].voiceSfxId, 0, 0, 0, 0xffff, 0xffff);
	}

	if (paneType == 3 || paneType == 4 || paneType == 7) {
		g_systemMessagePane.stateOrMessageId = 1;
		Hud_SetFlightMessagePaneTimer(paneType);
		Hud_DrawSystemTextPane(g_systemMessagePane.text, paneType);
		g_systemMessagePaneVisible = 1;
	} else if (paneType == 8) {
		g_flightGroupMessagePane.stateOrMessageId = 1;
		Hud_SetFlightMessagePaneTimer(8);
		Hud_DrawFlightGroupTextPane(g_flightGroupMessagePane.text, 8);
		g_flightGroupMessagePaneVisible = 1;
	} else {
		if (g_readyMessagePaneQueue[0].stateOrMessageId == 468) {
			fsfx_PlaySound(126, 0xffffu, (unsigned int)g_localPlayer);
		}
		++g_readyMessagePaneQueue[0].showCount;
		Hud_SetFlightMessagePaneTimer(paneType);
		Hud_DrawReadyMessageTextPane(g_readyMessagePaneQueue[0].text, paneType);
		g_readyMessagePaneVisible = 1;
	}
}

// FUNCTION: XWA 0x498400
void Hud_EndHudMessageLine(int unused, char lastChar) {
	(void)unused;

	if (lastChar != '?' && lastChar != '!' && lastChar != ':' && lastChar != ' ' && lastChar != '.') {
		g_flightDrawCharFn('.');
	}

	FlightText_SetClearLineBackground(1);
	g_flightDrawCharFn('\n');
	FlightText_SetClearLineBackground(0);
	FlightText_SetFontTier(2);
}

// FUNCTION: XWA 0x498450
void Hud_SetFlightMessagePaneTimer(int16_t paneType) {
	if (paneType == 3 || paneType == 7) {
		g_playerFlightTransientTimers[g_localPlayer].systemMessagePaneTimer = 472;
		return;
	}

	if (paneType == 8) {
		g_playerFlightTransientTimers[g_localPlayer].flightGroupMessagePaneTimer = 1888;
		return;
	}

	if (paneType == 4) {
		g_playerFlightTransientTimers[g_localPlayer].systemMessagePaneTimer = 1888;
		return;
	}

	if (paneType == 2) {
		if (g_readyMessageQueueCount != 0) {
			g_playerFlightTransientTimers[g_localPlayer].readyMessagePaneTimer = 354;
		} else {
			g_playerFlightTransientTimers[g_localPlayer].readyMessagePaneTimer = 1180;
		}
		return;
	}

	if (paneType == 1) {
		if (g_readyMessageQueueCount != 0) {
			g_playerFlightTransientTimers[g_localPlayer].readyMessagePaneTimer = 590;
		} else {
			g_playerFlightTransientTimers[g_localPlayer].readyMessagePaneTimer = 944;
		}
		return;
	}

	g_playerFlightTransientTimers[g_localPlayer].readyMessagePaneTimer = 1652;
}

// FUNCTION: XWA 0x498530
void Hud_UpdateFlightMessagePanes(void) {
	int localPlayerIdx;

	localPlayerIdx = g_localPlayer;
	if ((g_playerFlightTransientTimers[localPlayerIdx].readyMessagePaneTimer == 0 &&
		 g_readyMessagePaneQueue[0].stateOrMessageId != 0xffff) ||
		g_flightMessagePanesForceExpire != 0) {
		uint8_t queuedCount;

		queuedCount = g_readyMessageQueueCount;
		if (queuedCount != 0) {
			uint16_t paneType;
			int moveCount;
			int queueIdx;

			moveCount = queuedCount;
			for (queueIdx = 0; queueIdx < moveCount; ++queueIdx) {
				memcpy(&g_readyMessagePaneQueue[queueIdx], &g_readyMessagePaneQueue[queueIdx + 1],
					   sizeof(g_readyMessagePaneQueue[0]));
			}
			paneType = g_readyMessagePaneQueue[0].paneType;
			g_readyMessageQueueCount = (uint8_t)(queuedCount - 1u);
			Hud_ShowFlightMessagePane((int16_t)paneType, 1);
		} else {
			g_readyMessagePaneVisible = 0;
			Hud_ClearReadyMessageTextPane();
			g_readyMessagePaneQueue[0].stateOrMessageId = 0xffff;
		}
		localPlayerIdx = g_localPlayer;
	}

	if ((g_playerFlightTransientTimers[localPlayerIdx].systemMessagePaneTimer == 0 &&
		 g_systemMessagePane.stateOrMessageId != 0xffff) ||
		g_flightMessagePanesForceExpire != 0) {
		g_systemMessagePaneVisible = 0;
		Hud_ClearSystemTextPane();
		localPlayerIdx = g_localPlayer;
		g_systemMessagePane.stateOrMessageId = 0xffff;
	}

	if ((g_playerFlightTransientTimers[localPlayerIdx].flightGroupMessagePaneTimer == 0 &&
		 g_flightGroupMessagePane.stateOrMessageId != 0xffff) ||
		g_flightMessagePanesForceExpire != 0) {
		g_flightGroupMessagePaneVisible = 0;
		Hud_ClearFlightGroupTextPane();
		localPlayerIdx = g_localPlayer;
		g_flightGroupMessagePane.stateOrMessageId = 0xffff;
	}

	if (g_playerFlightTransientTimers[localPlayerIdx].targetDescriptionRefreshTimer == 0) {
		int16_t currentTargetObjectIdx;

		currentTargetObjectIdx = g_players[localPlayerIdx].currentTargetObjectIdx;
		if (currentTargetObjectIdx != (int16_t)0xffff &&
			g_targetDescriptionMessageId !=
				msg_BuildTargetDescription(currentTargetObjectIdx, localPlayerIdx, 0, 0)) {
			if (msg_BuildTargetDescription(g_players[g_localPlayer].currentTargetObjectIdx, g_localPlayer, 0,
										   1)) {
				uint8_t hudStateLive;

#ifdef XWA_MODERN
				hudStateLive = (uint8_t)XwaExteriorHud_HudViewState(g_localPlayer);
#else
				hudStateLive = g_players[g_localPlayer].viewState.hudStateLive;
#endif
				if (hudStateLive == 19 || hudStateLive == 0 || hudStateLive == 20) {
					g_targetDescriptionMessageId = msg_BuildTargetDescription(
						g_players[g_localPlayer].currentTargetObjectIdx, g_localPlayer, 1, 0);
					g_playerFlightTransientTimers[g_localPlayer].targetDescriptionRefreshTimer = 1180;
				}
			}
		}
	}

	for (localPlayerIdx = 0; localPlayerIdx < XWA_PLAYER_COUNT; ++localPlayerIdx) {
		if (g_players[localPlayerIdx].connectedFlag != 0 &&
			g_players[localPlayerIdx].pendingActionTimer == 0) {
			g_players[localPlayerIdx].pendingActionId = 0;
		}
	}

	if (g_flightMessagePanesForceExpire != 0) {
		g_flightMessagePanesForceExpire = 0;
	}
}

// FUNCTION: XWA 0x498740
void Hud_ClearReadyMessageQueue(void) {
	g_readyMessageQueueCount = 0;
	g_readyMessagePaneQueue[0].stateOrMessageId = 0xffff;
	g_playerFlightTransientTimers[g_localPlayer].systemMessagePaneTimer = 0;
}

// FUNCTION: XWA 0x498770
void Hud_AdvanceFlightMessagePaneTimers(void) {
	if (g_readyMessagePaneQueue[0].stateOrMessageId != 0xffff) {
		++g_readyMessagePaneQueue[0].ageTicks;
	}
	if (g_systemMessagePane.stateOrMessageId != 0xffff) {
		++g_systemMessagePane.ageTicks;
	}
	if (g_flightGroupMessagePane.stateOrMessageId != 0xffff) {
		++g_flightGroupMessagePane.ageTicks;
	}
}

// FUNCTION: XWA 0x4987B0
void Hud_DrawNetworkStatusIndicators(void) {
	int cursorLineHeight;
	int cursorYInt;
	float cursorY;

	if (g_flightPlayerCount <= 1 || (g_pingIndicator == 0 && g_lagIndicator == 0)) {
		return;
	}
	HUD_PANE_PUSH(XWA_HUD_PANE_NETWORK, 0, 0, g_screenWidth, g_screenHeight);

	FlightText_SetRenderOffset(0, 0);
	FlightText_SetShadowEnabled(1u);
	FlightText_SetFontTier(0);
	FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
	FlightText_SetClipRect(0, 0, (uint16_t)g_screenWidth, (uint16_t)g_screenHeight);
	cursorY = g_flightHudScaleFactor;
	cursorY *= g_hudPingIndicatorY;
	cursorYInt = (int)cursorY;
	cursorY = g_flightHudScaleFactor;
	cursorY *= g_hudNetworkIndicatorX;
	FlightText_SetCursor((int16_t)(int)cursorY, (int16_t)cursorYInt);

	if (g_pingIndicator != 0) {
		switch (g_pingIndicator) {
			case 1:
				FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
				FlightText_SetColor(0x4Eu);
				break;
			case 2:
				FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
				FlightText_SetColor(0x4Bu);
				break;
			case 3:
				FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
				FlightText_SetColor(0x4Au);
				break;
		}
		FlightText_SetShadowColor(g_flightColorEscapeBypassChar);
		FlightText_DrawString(g_strPanelStrings[PANEL_STRING_WARP_STRING]);
	}

	cursorLineHeight = (uint8_t)g_flightFontLineHeight;
	cursorY = g_flightHudScaleFactor;
	cursorY = cursorY * g_hudLagIndicatorY + cursorLineHeight;
	cursorYInt = (int)cursorY;
	cursorY = g_flightHudScaleFactor;
	cursorY *= g_hudNetworkIndicatorX;
	FlightText_SetCursor((int16_t)(int)cursorY, (int16_t)cursorYInt);
	if (g_lagIndicator != 0) {
		switch (g_lagIndicator) {
			case 1:
				FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
				FlightText_SetColor(0x4Eu);
				break;
			case 2:
				FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
				FlightText_SetColor(0x4Bu);
				break;
			case 3:
				FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
				FlightText_SetColor(0x4Au);
				break;
		}
		FlightText_SetShadowColor(g_flightColorEscapeBypassChar);
		FlightText_DrawString(g_strPanelStrings[PANEL_STRING_LATENCY_STRING]);
	}
	HUD_PANE_POP();
}

// FUNCTION: XWA 0x498980
uint16_t Hud_GetSystemMessagePaneState(void) { return g_systemMessagePane.stateOrMessageId; }

// FUNCTION: XWA 0x498990
void msg_reportfgcreation(uint16_t flightGroupIdx, uint16_t speciesIdx) {
	XwaFlightGroup* fg;
	int activeObjIdx;
	uint16_t clicks;
	ObjectTypeId objectType;
	uint16_t iff;
	unsigned int numberOfCraft;
	unsigned int missionDescriptionId;

	missionDescriptionId = g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId];
#ifdef XWA_MODERN
	/* A mission can choose for each IFF whether its arrival messages are
	   skipped. Without a choice, the stock rule skips the arrivals of IFF 1 in
	   missions 49 to 52. */
	if (XwaMissionSettings_SkipArrivalMessages(g_missionFlightGroups[flightGroupIdx].fg.iff) > 0) {
		return;
	}
	if (XwaMissionSettings_SkipArrivalMessages(g_missionFlightGroups[flightGroupIdx].fg.iff) < 0 &&
		missionDescriptionId >= 49 && missionDescriptionId <= 52) {
		if (g_missionFlightGroups[flightGroupIdx].fg.iff == 1) {
			return;
		}
	}
#else
	if (missionDescriptionId >= 49 && missionDescriptionId <= 52) {
		if (g_missionFlightGroups[flightGroupIdx].fg.iff == 1) {
			return;
		}
	}
#endif

	fg = &g_missionFlightGroups[flightGroupIdx].fg;
	if (g_missionFlightGroups[flightGroupIdx].fg.arrivalMethod == 0) {
		Mission_ResolveObjectOrMissionPointWorldLoc(0x8000u, flightGroupIdx, 0, 0);
	} else {
		activeObjIdx = g_activeRegionObjectSlotStart;
		while ((uint16_t)activeObjIdx < g_activeRegionCraftObjectSlotEnd) {
			ObjectRecord* object;

			object = &g_objectTable[(uint16_t)activeObjIdx];
			if (object->objectType != OBJ_None) {
				MobileObject* mobj;
				CraftData* craft;
				uint16_t objectFlightGroupIdx;

				mobj = object->mobj;
				objectFlightGroupIdx = object->flightGroupIdx;
				craft = mobj->pCraft;
				if (objectFlightGroupIdx == flightGroupIdx && craft->leader_obj_idx == -1) {
					Mission_ResolveObjectOrMissionPointWorldLoc((uint16_t)activeObjIdx, 0, 0, 0);
					break;
				}
			}
			++activeObjIdx;
		}
	}

	if (!g_players[g_localPlayer].mapCameraState) {
		ObjectRecord* playerObj;

		playerObj = &g_objectTable[g_players[g_localPlayer].objectIndex];
		trig2_ctop(worldlocx - playerObj->world_x, worldlocy - playerObj->world_y,
				   worldlocz - playerObj->world_z);
	} else {
		trig2_ctop(worldlocx - g_players[g_localPlayer].viewState.savedTargetX,
				   worldlocy - g_players[g_localPlayer].viewState.savedTargetY,
				   worldlocz - g_players[g_localPlayer].viewState.savedTargetZ);
	}

	trig2_polardistance *= 161;
	clicks = (uint16_t)((((trig2_polardistance >> 16) & 0xffff) + 50) / 100);
	if (clicks == 0) {
		clicks = 1;
	}

	numberOfCraft = fg->numberOfCraft;
	objectType = g_objectTypeTables.craftTypeToObjectType[fg->craftType];
	g_msgArgTable[0] = numberOfCraft;
	iff = fg->iff;
	g_msgSenderIff = iff;
	if ((g_objectTypes[objectType].flags & 4u) != 0) {
		int playerIdx;

		g_msgArgTable[2] = clicks;
		playerIdx = g_localPlayer;
		g_msgArgTable[0] = 0x8000u;
		g_msgArgTable[1] = 0x8001u;
		g_msgPtrs[1] = g_missionFlightGroups[flightGroupIdx].fg.name;
		g_msgPtrs[0] = g_modelDefs[speciesIdx].longName;
		msg_emitInFlightMessage(MSG_BUOY_ACTIVATED, playerIdx);
		return;
	}

	{
		int playerIdx;

		playerIdx = g_localPlayer;
		if (iff != (uint16_t)g_players[playerIdx].iff) {
			if (numberOfCraft == 1) {
				g_msgPtrs[1] = g_modelDefs[speciesIdx].longName;
			} else {
				g_msgPtrs[1] = g_strSpeciesNamesPlural[speciesIdx];
			}
			g_msgArgTable[1] = 0x8001u;
			g_msgArgTable[2] = clicks;
			msg_emitInFlightMessage(MSG_SENSOR_OBJ, playerIdx);
			return;
		}

		if (numberOfCraft == 1) {
			g_msgArgTable[0] = 0x8000u;
			g_msgArgTable[1] = 0x8001u;
			g_msgArgTable[2] = clicks;
			g_msgPtrs[0] = g_modelDefs[speciesIdx].longName;
			g_msgPtrs[1] = g_missionFlightGroups[flightGroupIdx].fg.name;
#ifdef XWA_MODERN
			/* A mission can hide the "entering area" messages. */
			if (XwaMissionSettings_HideFriendlyArrivalMessages()) {
				return;
			}
#endif
			msg_emitInFlightMessage(MSG_ENTERING_OBJ, playerIdx);
			return;
		}

		g_msgArgTable[1] = 0x8001u;
		g_msgArgTable[2] = 0x8002u;
		g_msgArgTable[3] = clicks;
		g_msgPtrs[1] = g_modelDefs[speciesIdx].longName;
		g_msgPtrs[2] = g_missionFlightGroups[flightGroupIdx].fg.name;
#ifdef XWA_MODERN
		if (XwaMissionSettings_HideFriendlyArrivalMessages()) {
			return;
		}
#endif
		msg_emitInFlightMessage(MSG_ENTERING_OBJS, playerIdx);
	}
}

// FUNCTION: XWA 0x498CE0
int msg_addMessagePtr(uint16_t slot, const char* text) {
	g_msgPtrs[slot] = text;
	g_msgArgTable[slot] = (uint16_t)(slot + 0x8000);
	return slot;
}

// FUNCTION: XWA 0x498D10
void msg_emitCraftMessage(uint16_t objIdx, CraftData* craft, int16_t msgTemplateId) {
	uint16_t flightGroupIdx;
	unsigned int modelIndex;
	int16_t craftNumber;

#ifdef XWA_MODERN
	/* A mission can choose whether message 143 is hidden. Without a choice,
	   the stock rule hides it only in mission 49. */
	if ((XwaMissionSettings_HideHyperspaceExitMessages() >= 0
			 ? !XwaMissionSettings_HideHyperspaceExitMessages()
			 : g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId] != 49) ||
		msgTemplateId != 143 || g_objectTable[objIdx].genusId != 0) {
#else
	if (g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId] != 49 || msgTemplateId != 143 ||
		g_objectTable[objIdx].genusId != 0) {
#endif
		if (g_objectTable[objIdx].regionIdx == g_players[g_localPlayer].regionIndex) {
			flightGroupIdx = g_objectTable[objIdx].flightGroupIdx;
			g_msgSenderIff = (uint8_t)g_objectTable[objIdx].mobj->iff;
			modelIndex = craft->modelDefIndex;
			g_msgArgTable[0] = 0x8000u;
			g_msgPtrs[0] = g_modelDefs[modelIndex].shortName;
			if ((int8_t)craft->iffVisibility[(uint16_t)g_players[g_localPlayer].playerIff] >= 0) {
				g_msgPtrs[1] = g_missionFlightGroups[flightGroupIdx].fg.name;
			} else {
				g_msgPtrs[1] = g_strInFlightMessages[535];
			}
			g_msgArgTable[1] = 0x8001u;

			craftNumber = (int16_t)Hud_MissionFG_GetCraftNumberIfShown(flightGroupIdx, craft);
			if (craftNumber != 0) {
				int playerIdx;

				playerIdx = g_localPlayer;
				g_msgArgTable[2] = (uint16_t)craftNumber;
				g_msgArgTable[3] = (uint16_t)msgTemplateId;
				msg_emitInFlightMessage(MSG_FRAME_MANY, playerIdx);
			} else {
				int playerIdx;

				playerIdx = g_localPlayer;
				g_msgArgTable[2] = (uint16_t)msgTemplateId;
				msg_emitInFlightMessage(MSG_FRAME_SINGLE, playerIdx);
			}
		}
	}
}

// FUNCTION: XWA 0x498E70
int msg_radioMessage(uint16_t objIdx, CraftData* craft, int16_t hudMessageId, uint16_t voiceVariant,
					 int16_t broadcast) {
	uint16_t flightGroupIdx;
	uint16_t craftNumber;

	flightGroupIdx = g_objectTable[objIdx].flightGroupIdx;
	g_msgSenderIff = g_missionFlightGroups[flightGroupIdx].fg.iff;
	if (g_msgSenderIff == (uint16_t)g_players[g_localPlayer].iff &&
		g_missionFlightGroups[flightGroupIdx].fg.team == (uint16_t)g_players[g_localPlayer].playerIff) {
		if (broadcast) {
			g_msgPtrs[0] = g_missionFlightGroups[flightGroupIdx].fg.name;
			g_msgArgTable[0] = 0x8000u;
			g_msgArgTable[1] = (uint16_t)hudMessageId;
			msg_emitInFlightMessage(MSG_ACK_WINGMAN, g_localPlayer);
		} else {
			const char* modelName;

			modelName = g_modelDefs[craft->modelDefIndex].shortName;
			g_msgArgTable[0] = 0x8000u;
			g_msgPtrs[1] = g_missionFlightGroups[flightGroupIdx].fg.name;
			g_msgArgTable[1] = 0x8001u;
			g_msgPtrs[0] = modelName;
			craftNumber = (int16_t)Hud_MissionFG_GetCraftNumberIfShown(flightGroupIdx, craft);
			if (craftNumber != 0) {
				g_msgArgTable[2] = craftNumber;
				g_msgArgTable[3] = (uint16_t)hudMessageId;
				msg_emitInFlightMessage(MSG_ACK_MANY, g_localPlayer);
			} else {
				g_msgArgTable[2] = hudMessageId;
				msg_emitInFlightMessage(MSG_ACK_SINGLE, g_localPlayer);
			}
		}

		if (objIdx == g_players[g_localPlayer].objectIndex) {
			return fsfx_speakorderack(g_localPlayer, -2, 1, voiceVariant, 0xfffffffeu, 0xffffu);
		}
		return fsfx_speakorderack(g_localPlayer, objIdx, 1, voiceVariant, objIdx, 0xffffu);
	}

	return flightGroupIdx;
}

// FUNCTION: XWA 0x499000
void msg_reportmessage(uint16_t objIdx, CraftData* craft, int16_t msgTemplateId) {
	uint16_t flightGroupIdx;
	int16_t craftNumber;
	const char* modelName;

	if (g_objectTable[objIdx].regionIdx == g_players[g_localPlayer].regionIndex) {
		flightGroupIdx = g_objectTable[objIdx].flightGroupIdx;
		g_msgSenderIff = g_missionFlightGroups[flightGroupIdx].fg.iff;
		modelName = g_modelDefs[craft->modelDefIndex].shortName;
		g_msgArgTable[0] = 0x8000u;
		g_msgPtrs[1] = g_missionFlightGroups[flightGroupIdx].fg.name;
		g_msgArgTable[1] = 0x8001u;
		g_msgPtrs[0] = modelName;

		craftNumber = (uint16_t)Hud_MissionFG_GetCraftNumberIfShown(flightGroupIdx, craft);
		if (craftNumber != 0) {
			g_msgArgTable[2] = craftNumber;
			g_msgArgTable[3] = (uint16_t)msgTemplateId;
			msg_emitInFlightMessage(MSG_REPORT_IN_MANY, g_localPlayer);
			return;
		}

		g_msgArgTable[2] = (uint16_t)msgTemplateId;
		msg_emitInFlightMessage(MSG_REPORT_IN_SINGLE, g_localPlayer);
	}
}

// FUNCTION: XWA 0x499100
int msg_BuildTargetDescription(ObjectIndex targetObjIdx, int playerIdx, int emitHudMessage,
							   int returnActionableOnly) {
	unsigned int targetIdx;
	CraftData* craft;
	unsigned int flightGroupIdx;
	unsigned int boundFlightGroupIdx;
	int team;
	int designation;
	int inspectFlag;
	int destroyFlag;
	int disableFlag;
	int captureFlag;
	int boardedFlag;
	int specialCargoRelevant;
	int actionable;
	uint32_t goalIdx;

	actionable = 0;
	g_msgArgTable[3] = MSG_TARGET_RELS;
	if (targetObjIdx == (ObjectIndex)-1) {
		return 0;
	}

	targetIdx = (uint16_t)targetObjIdx;
	if (g_objectTable[targetIdx].genusId == GENUS_SalvageJunk ||
		g_objectTable[targetIdx].genusId == GENUS_LargeScenery ||
		(targetIdx >= g_projectileObjectSlotStart && targetIdx < g_projectileObjectSlotEnd)) {
		return 0;
	}

	if (targetIdx >= g_activeRegionObjectSlotStart && targetIdx < g_activeRegionCraftObjectSlotEnd) {
		craft = g_objectTable[targetIdx].mobj->pCraft;
	} else {
		craft = NULL;
	}

	flightGroupIdx = g_objectTable[targetIdx].flightGroupIdx;
	if ((unsigned int)flightGroupIdx > (unsigned int)(int16_t)g_missionHeader.numFlightGroups) {
		return 0;
	}

	boundFlightGroupIdx = g_players[playerIdx].boundFlightGroupIdx;
	if (g_objectTable[targetIdx].mobj == NULL) {
		team = g_missionFlightGroups[flightGroupIdx].fg.team;
	} else {
		team = g_objectTable[targetIdx].mobj->team;
	}
	designation = g_missionFlightRuntimeState
					  .teamFgDesignationCode[(uint16_t)g_players[playerIdx].playerIff][flightGroupIdx];

	if (designation == 0) {
		if (craft == NULL) {
			if (g_objectTable[targetIdx].genusId == GENUS_Mine) {
				designation = 17;
			} else if (g_objectTable[targetIdx].objectType >= OBJ_CommSat1 &&
					   g_objectTable[targetIdx].objectType <= OBJ_CommSat3) {
				designation = 18;
			} else if (g_objectTable[targetIdx].objectType >= OBJ_Probe &&
					   g_objectTable[targetIdx].objectType <= OBJ_ProbeCapsule) {
				designation = 19;
			} else if (g_objectTable[targetIdx].objectType >= OBJ_NavBuoy1 &&
					   g_objectTable[targetIdx].objectType <= OBJ_NavBuoy2) {
				designation = 20;
			}
		} else {
			if (boundFlightGroupIdx == flightGroupIdx) {
				designation = (targetIdx - g_players[playerIdx].altViewObjectIdx) ? 14 : 22;
			} else if ((uint16_t)g_players[playerIdx].playerIff == team) {
				designation = 13;
			} else {
				designation = (g_objectTable[targetIdx].genusId == GENUS_Container) + 15;
			}
		}
	}

	msg_formatObjectName(targetObjIdx, 0, g_flightTextScratchBuffer);
	g_msgPtrs[0] = g_flightTextScratchBuffer;
	g_msgArgTable[0] = 0x8000u;
	g_msgArgTable[1] = MSG_TARGET_RELS;
	if (designation != 0) {
		if (g_targetDescDesignationUsesRelationText[designation] != 0) {
			if ((uint16_t)g_players[playerIdx].playerIff == team) {
				g_msgArgTable[1] = MSG_257_REL_OUR;
			} else if (Object_IsHostileToTeam(targetObjIdx, (uint16_t)g_players[playerIdx].playerIff) == 1) {
				++g_msgArgTable[1];
			} else if (Object_IsFriendlyToTeam(targetObjIdx, (uint16_t)g_players[playerIdx].playerIff) == 1) {
				g_msgArgTable[1] = (uint16_t)(g_msgArgTable[1] + 2u);
			} else {
				g_msgArgTable[1] = (uint16_t)(g_msgArgTable[1] + 4u);
			}
		}
		g_msgArgTable[2] = (uint16_t)(designation + MSG_TARGET_DESC_BLANK);
	} else {
		g_msgArgTable[2] = MSG_TARGET_RELS;
	}

	inspectFlag = 0;
	captureFlag = disableFlag = destroyFlag = 0;
	boardedFlag = 0;
	specialCargoRelevant = 0;

	for (goalIdx = 0; goalIdx < 8; ++goalIdx) {
		if (g_missionFlightGroups[flightGroupIdx]
					.fg.fgGoals[goalIdx]
					.payload.enabledForTeam[(uint16_t)g_players[playerIdx].playerIff] != 0 &&
			g_missionFlightGroups[flightGroupIdx].fg.fgGoals[goalIdx].payload.argument == 0 &&
			g_missionFgStats[flightGroupIdx]
					.goalState[8 * (uint16_t)g_players[playerIdx].playerIff + goalIdx] == 4) {
			int condition;

			if (g_missionFlightGroups[flightGroupIdx].fg.fgGoals[goalIdx].payload.amount == 6) {
				if (g_missionFgStats[flightGroupIdx].specialCargoOutcome[8] == 0) {
					inspectFlag = 1;
				}
				specialCargoRelevant = 1;
			}

			condition = g_missionFlightGroups[flightGroupIdx].fg.fgGoals[goalIdx].payload.condition;
			if (condition == 2) {
				destroyFlag = 1;
			} else if (condition != 3) {
				if (condition == 8) {
					disableFlag = 1;
				} else if (condition == 5) {
					inspectFlag = 1;
				} else if (condition == 4 || condition == 44) {
					captureFlag = 1;
				} else if (condition == 6) {
					boardedFlag = 1;
				}
			}
		}
	}

	{
		uint32_t pairIdx;
		uint32_t triggerIdx;

		for (pairIdx = 0; pairIdx < 2; ++pairIdx) {
			for (triggerIdx = 0; triggerIdx < 2; ++triggerIdx) {
				XwaTrigger* trigger;
				int condition;

				trigger = &g_missionGlobalGoals[(uint16_t)g_players[playerIdx].playerIff][0]
							   .triggerPairs[pairIdx]
							   .triggers[triggerIdx];
				condition = trigger->condition;
				if (condition != 10 && (uint16_t)Mission_FlightGroupMatchesTriggerVariable(
										   flightGroupIdx, (MissionTriggerVariableType)trigger->variableType,
										   trigger->variable) != 0) {
					if (condition == 2) {
						destroyFlag = 1;
					} else if (condition != 3) {
						if (condition == 8) {
							disableFlag = 1;
						} else if (condition == 5) {
							inspectFlag = 1;
						} else if (condition == 4 || condition == 44) {
							captureFlag = 1;
						} else if (condition == 6) {
							boardedFlag = 1;
						}
					}
				}
			}
		}
	}

	if (targetIdx >= g_activeRegionObjectSlotStart && targetIdx < g_activeRegionCraftObjectSlotEnd) {
		if (inspectFlag != 0 && (int8_t)craft->iffVisibility[(uint16_t)g_players[playerIdx].playerIff] > 0) {
			inspectFlag = 0;
		}

		if (captureFlag != 0 || boardedFlag != 0) {
			if (g_objectTable[targetIdx].mobj->speed != 0) {
				disableFlag = 1;
			}
			if (specialCargoRelevant != 0 &&
				g_missionFlightGroups[flightGroupIdx].fg.specialCargoCraft != craft->waveNumber) {
				captureFlag = 0;
				boardedFlag = 0;
			}
			if (g_objectTable[targetIdx].mobj->team == (uint16_t)g_players[playerIdx].playerIff) {
				captureFlag = 0;
				boardedFlag = 0;
			}
		}

		if (disableFlag != 0 && specialCargoRelevant != 0 &&
			g_missionFlightGroups[flightGroupIdx].fg.specialCargoCraft != craft->waveNumber) {
			disableFlag = 0;
		}
		if (destroyFlag != 0 && specialCargoRelevant != 0 &&
			g_missionFlightGroups[flightGroupIdx].fg.specialCargoCraft != craft->waveNumber) {
			destroyFlag = 0;
		}
	}

	if (inspectFlag != 0) {
		g_msgArgTable[3] = MSG_TARGET_INSPECT;
		actionable = 1;
	} else if (disableFlag != 0) {
		if (captureFlag != 0) {
			g_msgArgTable[3] = MSG_TARGET_CAPTURE;
		} else if (boardedFlag != 0) {
			g_msgArgTable[3] = MSG_TARGET_BOARDED;
		} else {
			g_msgArgTable[3] = MSG_TARGET_DISABLE;
		}
		if (pai_OrderSlotMatchingObjectHasOrderClass(g_players[playerIdx].objectIndex, 19, targetIdx) == 1) {
			++g_msgArgTable[3];
			actionable = 1;
		}
	} else if (captureFlag != 0) {
		g_msgArgTable[3] = MSG_TARGET_CAPTURE;
		if (pai_OrderSlotMatchingObjectHasOrderClass(g_players[playerIdx].objectIndex, 31, targetIdx) == 1) {
			actionable = 1;
		}
	} else if (boardedFlag != 0) {
		g_msgArgTable[3] = MSG_TARGET_BOARDED;
		if (pai_OrderSlotMatchingObjectHasOrderClass(g_players[playerIdx].objectIndex, 31, targetIdx) == 1) {
			actionable = 1;
		}
	} else if (destroyFlag != 0) {
		g_msgArgTable[3] = MSG_TARGET_DESTROY;
		if (pai_OrderSlotMatchingObjectHasOrderClass(g_players[playerIdx].objectIndex, 69, targetIdx) == 1 ||
			pai_OrderSlotMatchingObjectHasOrderClass(g_players[playerIdx].objectIndex, 116, targetIdx) == 1) {
			++g_msgArgTable[3];
			actionable = 1;
		}
	}

	if (emitHudMessage != 0 && playerIdx == g_localPlayer) {
		msg_emitInFlightMessage(MSG_TARGET_DESC_BLANK, playerIdx);
		g_playerFlightTransientTimers[g_localPlayer].targetDescriptionRefreshTimer = 1180;
		g_targetDescriptionMessageId = g_msgArgTable[3];
	}

	if (returnActionableOnly != 0) {
		return actionable;
	}
	return g_msgArgTable[3];
}

// FUNCTION: XWA 0x4997B0
void msg_formatObjectName(uint16_t objIdx, uint16_t nameMode, char* outName) {
	MobileObject* mobj;
	uint16_t objectType;
	char* outCursor;
	const char* text;
	char ch;

	*outName = 0;
	mobj = g_objectTable[objIdx].mobj;
	objectType = g_objectTable[objIdx].objectType;

	if (mobj != NULL) {
		if (mobj->state == 0) {
			CraftData* craft;
			uint16_t flightGroupIdx;

			craft = mobj->pCraft;
			flightGroupIdx = g_objectTable[objIdx].flightGroupIdx;
			if (nameMode == 1) {
				outCursor = outName;
				text = g_modelDefs[craft->modelDefIndex].longName;
				ch = *text;
				while (ch) {
					*outCursor = ch;
					++outCursor;
					++text;
					ch = *text;
				}
				*outCursor = 0;
			} else if (nameMode == 0) {
				outCursor = outName;
				text = g_modelDefs[craft->modelDefIndex].shortName;
				ch = *text;
				while (ch) {
					*outCursor = ch;
					++outCursor;
					++text;
					ch = *text;
				}
				*outCursor = 0;
			}

			if ((int8_t)craft->iffVisibility[(uint16_t)g_players[g_localPlayer].playerIff] >= 0) {
				uint16_t craftNumber;

				if (g_missionFlightGroups[flightGroupIdx].fg.name[0] != 0) {
					outCursor = outName;
					while (*outCursor) {
						++outCursor;
					}
					*outCursor++ = ' ';
					*outCursor = 0;

					outCursor = outName;
					ch = *outCursor;
					while (ch) {
						++outCursor;
						ch = *outCursor;
					}
					text = g_missionFlightGroups[flightGroupIdx].fg.name;
					ch = *text;
					while (ch) {
						*outCursor = ch;
						++outCursor;
						++text;
						ch = *text;
					}
					*outCursor = 0;
				}
				craftNumber = (uint16_t)Hud_MissionFG_GetCraftNumberIfShown(flightGroupIdx, craft);
				if (craftNumber != 0) {
					outCursor = outName;
					while (*outCursor) {
						++outCursor;
					}
					*outCursor++ = ' ';
					*outCursor = 0;
					if (craftNumber >= 10) {
						int tensDigit;
						int onesDigit;

						tensDigit = craftNumber / 10;
						onesDigit = craftNumber % 10;
						outCursor = outName;
						while (*outCursor) {
							++outCursor;
						}
						*outCursor++ = (char)('0' + tensDigit);
						*outCursor = 0;
						outCursor = outName;
						while (*outCursor) {
							++outCursor;
						}
						*outCursor++ = (char)('0' + onesDigit);
						*outCursor = 0;
					} else {
						outCursor = outName;
						while (*outCursor) {
							++outCursor;
						}
						*outCursor++ = (char)('0' + craftNumber);
						*outCursor = 0;
					}
				}
			}
			return;
		}

		if (objectType >= OBJ_WarheadTorpedo && objectType <= OBJ_WarheadFlare) {
			text = g_strWarheadNames[objectType - OBJ_WarheadTorpedo];
			ch = *text;
			while (ch) {
				*outName = ch;
				++outName;
				++text;
				ch = *text;
			}
			*outName = 0;
			return;
		}
		if (objectType >= OBJ_CommSat1 && objectType <= OBJ_NavBuoy2) {
			text = g_strBuoyNames[objectType - OBJ_CommSat1];
			ch = *text;
			while (ch) {
				*outName = ch;
				++outName;
				++text;
				ch = *text;
			}
			*outName = 0;
			return;
		}
		return;
	}

	if ((nameMode == 1 || nameMode == 0) && objectType - OBJ_CommSat1 < 13) {
		text = g_strBuoyNames[objectType - OBJ_CommSat1];
		outCursor = outName;
		ch = *text;
		while (ch) {
			*outCursor = ch;
			++outCursor;
			++text;
			ch = *text;
		}
		*outCursor = 0;
		if (g_missionFlightGroups[g_objectTable[objIdx].flightGroupIdx].fg.name[0] != 0) {
			outCursor = outName;
			while (*outCursor) {
				++outCursor;
			}
			*outCursor++ = ' ';
			*outCursor = 0;
			outCursor = outName;
			text = g_missionFlightGroups[g_objectTable[objIdx].flightGroupIdx].fg.name;
			ch = *outCursor;
			while (ch) {
				++outCursor;
				ch = *outCursor;
			}
			ch = *text;
			while (ch) {
				*outCursor = ch;
				++outCursor;
				++text;
				ch = *text;
			}
			*outCursor = 0;
		}
		return;
	}

	text = g_missionFlightGroups[g_objectTable[objIdx].flightGroupIdx].fg.name;
	ch = *text;
	while (ch) {
		*outName = ch;
		++outName;
		++text;
		ch = *text;
	}
	*outName = 0;
}

// FUNCTION: XWA 0x499B00
void msg_emitLocalPlayerCraftMessage(uint16_t messageId) {
	int objectIdx;

	objectIdx = g_players[g_localPlayer].objectIndex;
	g_msgSenderIff = (uint8_t)g_objectTable[objectIdx].mobj->iff;
	g_msgPtrs[0] = g_modelDefs[g_objectTable[objectIdx].mobj->pCraft->modelDefIndex].shortName;
	g_msgArgTable[0] = 0x8000u;
	g_msgPtrs[1] = g_missionFlightGroups[g_objectTable[objectIdx].flightGroupIdx].fg.name;
	g_msgArgTable[1] = 0x8001u;
	g_msgArgTable[2] = Hud_MissionFG_GetCraftNumberIfShown(g_objectTable[objectIdx].flightGroupIdx,
														   g_objectTable[objectIdx].mobj->pCraft);

	msg_emitInFlightMessage(messageId, g_localPlayer);
}

// FUNCTION: XWA 0x499BC0
uint16_t Hud_MeasureFlightMessagePaneText(int16_t paneType) {
	const char* text;
	char str[80];
	uint16_t sourceCount;
	uint16_t outCount;
	char ch;

	if (paneType == 3 || paneType == 4 || paneType == 7) {
		text = g_systemMessagePane.text;
	} else if (paneType == 8) {
		text = g_flightGroupMessagePane.text;
	} else {
		text = g_readyMessagePaneQueue[0].text;
	}

	if ((uint8_t)*text < 9u) {
		++text;
	}

	sourceCount = 0;
	outCount = 0;
	ch = *text;
	while (ch != '\0' && sourceCount < 0x46u) {
		if (ch == '[' || ch == ']') {
			if ((uint8_t)ch == 0xfeu) {
				text += 2;
			}
		} else {
			str[outCount++] = ch;
		}
		++text;
		++sourceCount;
		ch = *text;
	}
	str[outCount] = '\0';
	return FlightText_MeasureStringWidth(str);
}

// FUNCTION: XWA 0x499C50
void Mfd_DrawMessageLogPage(int mfdSide, void* mfdSurface) {
	enum {
		MFD_MESSAGE_LOG_SCROLL_UP_KEY = 0x00a6,
		MFD_MESSAGE_LOG_SCROLL_DOWN_KEY = 0x00a7,
		MFD_MESSAGE_LOG_MAX_RECORDS = 300
	};

	uint16_t paneWidth;
	int16_t paneHeight;
	uint16_t drawCount;
	int16_t lineStep;
	int scrollOffset;
	int wrappedLineCount;
	int row;
	int cursorY;
	int recordRow;
	int16_t stopRow;
	int totalWrappedLines;
	int16_t totalRows;
	char measureText[80];

	paneHeight = (uint16_t)g_hudMfdPaneHeight;
	paneWidth = (uint16_t)g_hudMfdPaneWidth;
	if (g_useHardware3D) {
		if (mfdSide == 1) {
			FlightText_SetRenderOffset(0, (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
		} else {
			FlightText_SetRenderOffset((int16_t)(g_screenWidth - g_hudMfdPaneWidth),
									   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
		}
	} else {
		FlightSw_SetRenderTarget(mfdSurface, (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
								 (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
	}

	FlightText_SetClipRect(0, 0, paneWidth, paneHeight);
	FlightText_SetWordWrap(1u);
	FlightText_SetFontTier(0);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	lineStep = (uint8_t)g_flightFontLineHeight + 2;
	FlightText_SetColor(0x43u);

	drawCount = g_messageLogTotalCount;
	g_messageLogDrawTotalCount = drawCount;
	if (g_missionHeader.body.missionType != XWA_MISSION_TYPE_SKIRMISH &&
		g_missionHeader.body.missionType != XWA_MISSION_TYPE_QUICK_START &&
		g_missionHeader.body.missionType != 0 && drawCount != 0 &&
		g_readyMessagePaneQueue[0].stateOrMessageId != 0xffffu) {
		uint8_t readyClockTick;
		uint8_t readyClockMinute;
		uint8_t readyClockHour;
		const HudInFlightMessageRecord* record;

		readyClockTick = g_readyMessagePaneQueue[0].clockTick;
		readyClockMinute = g_readyMessagePaneQueue[0].clockMinute;
		readyClockHour = g_readyMessagePaneQueue[0].clockHour;
		do {
#ifdef XWA_MODERN
			/* The log keeps the latest 300 records in a ring: record n is in
			   slot n % 300. The game reads slot n, which is past the buffer
			   after 380 records. Older records have been overwritten, so the
			   walk stops 300 records back. */
			if (g_messageLogTotalCount > MFD_MESSAGE_LOG_MAX_RECORDS &&
				drawCount <= g_messageLogTotalCount - MFD_MESSAGE_LOG_MAX_RECORDS) {
				break;
			}
			record = &g_messageLogRecords[(drawCount - 1) % MFD_MESSAGE_LOG_MAX_RECORDS];
#else
			record = &g_messageLogRecords[drawCount - 1];
#endif
			if (g_missionTimeLimitActive) {
				if (record->clockHour > readyClockHour ||
					(record->clockHour == readyClockHour &&
					 (record->clockMinute > readyClockMinute ||
					  (record->clockMinute == readyClockMinute && record->clockTick >= readyClockTick)))) {
					break;
				}
			} else {
				if (record->clockHour < readyClockHour ||
					(record->clockHour == readyClockHour &&
					 (record->clockMinute < readyClockMinute ||
					  (record->clockMinute == readyClockMinute && record->clockTick <= readyClockTick)))) {
					break;
				}
			}
			g_messageLogDrawTotalCount = --drawCount;
		} while (drawCount != 0);
	}
	if (drawCount == 0) {
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}
		FlightText_SetCursor(0, 0);
		FlightText_DrawStringCentered(g_strMfdStrings[MFD_STRING_NO_RADIO_MSG]);
		FlightText_SetWordWrap(0);
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(0, 0);
			return;
		}
	} else {
		if (mfdSide == 1) {
			scrollOffset = g_mfdMessageLogLeftScrollOffset;
			wrappedLineCount = g_mfdMessageLogLeftWrappedLineCount;
		} else {
			scrollOffset = g_mfdMessageLogRightScrollOffset;
			wrappedLineCount = g_mfdMessageLogRightWrappedLineCount;
		}

		g_messageLogRecords = (HudInFlightMessageRecord*)Memory_LockHandle(g_messageLogHandle);
		Memory_UnlockHandle(g_messageLogHandle);
		cursorY = 0;
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}

		if (mfdSide == g_players[g_localPlayer].mfd.activeIndex) {
			switch (g_currentActionKey) {
				case MFD_MESSAGE_LOG_SCROLL_UP_KEY:
					if (scrollOffset > 0) {
						if (mfdSide == 1) {
							scrollOffset = --g_mfdMessageLogLeftScrollOffset;
						} else if (mfdSide == 2) {
							g_mfdMessageLogRightScrollOffset--;
							scrollOffset = g_mfdMessageLogRightScrollOffset;
						}
					}
					break;

				case MFD_MESSAGE_LOG_SCROLL_DOWN_KEY:
					if (g_messageLogWrapped) {
						totalRows = MFD_MESSAGE_LOG_MAX_RECORDS;
					} else {
						totalRows = g_messageLogWriteIndex;
					}
					if (scrollOffset <= wrappedLineCount + totalRows - (int16_t)paneHeight / lineStep) {
						if (mfdSide == 1) {
							scrollOffset = ++g_mfdMessageLogLeftScrollOffset;
						} else if (mfdSide == 2) {
							g_mfdMessageLogRightScrollOffset++;
							scrollOffset = g_mfdMessageLogRightScrollOffset;
						}
					}
					break;

				default:
					break;
			}
		}

		totalWrappedLines = 0;
		stopRow = (int16_t)(scrollOffset + (int16_t)paneHeight / lineStep);
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}

		recordRow = 0;
		for (row = 0; row < stopRow; ++row, ++recordRow) {
			if (recordRow >= scrollOffset && row < MFD_MESSAGE_LOG_MAX_RECORDS) {
				int recordIndex;
				int messageIndex;
				int rowY;
				const char* text;
				uint8_t prefix;
				uint8_t lastChar;
				uint16_t timeWidth;
				char wrappedLine;
				char wrappedLines;

				rowY = (int16_t)cursorY;
				FlightText_SetCursor(0, (uint16_t)rowY);
				if (g_messageLogDrawTotalCount <= MFD_MESSAGE_LOG_MAX_RECORDS) {
					recordIndex = (int)g_messageLogDrawTotalCount - recordRow - 1;
				} else {
					recordIndex = (int)(uint16_t)g_messageLogWriteIndex - recordRow - 1;
					if (recordIndex < 0) {
						recordIndex += MFD_MESSAGE_LOG_MAX_RECORDS;
					}
				}
				if (recordIndex >= 0) {
					FlightText_SetColor(0x42u);
					FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
					messageIndex = recordIndex;
					if (g_messageLogRecords[messageIndex].clockHour != 0) {
						FlightText_DrawDecimalNumber(g_messageLogRecords[messageIndex].clockHour, 2u, 1u);
						g_flightDrawCharFn(':');
						FlightText_DrawDecimalNumber(g_messageLogRecords[messageIndex].clockMinute, 2u, 2u);
					} else {
						FlightText_DrawDecimalNumber(g_messageLogRecords[messageIndex].clockMinute, 2u, 1u);
					}
					g_flightDrawCharFn(':');
					FlightText_DrawDecimalNumber(g_messageLogRecords[messageIndex].clockTick, 2u, 2u);
					timeWidth = g_messageLogRecords[messageIndex].clockHour != 0
									? FlightText_MeasureStringWidth("00:00:00 ")
									: FlightText_MeasureStringWidth("00:00 ");
					FlightText_SetCursor((int16_t)timeWidth, (int16_t)rowY);

					text = g_messageLogRecords[messageIndex].text;
					prefix = (uint8_t)*text;
					if (prefix < 9u) {
						FlightText_SetColor(g_messageTextPrefixColorCodes[prefix]);
						++text;
						if (prefix == 2u || prefix == 1u) {
							FlightText_SetColor(
								g_messageSenderIffColorCodes[g_messageLogRecords[messageIndex].senderIff]);
						}
					} else {
						FlightText_SetColor(0x42u);
					}

					measureText[0] = g_emptyString[0];
					memset(&measureText[1], 0, sizeof(g_messageLogRecords[0].text) - 1);
					wrappedLine = 0;
					wrappedLines = 0;
					lastChar = 0;
					while (*text != '\0') {
						uint8_t ch;

						ch = (uint8_t)*text;
						if (ch == '[') {
							if (g_flightTextColorIndex == 0xd4u) {
								g_flightTextColorIndex = 0xd3u;
							} else {
								++g_flightTextColorIndex;
							}
						} else if (ch == ']') {
							if (g_flightTextColorIndex == 0xd4u) {
								g_flightTextColorIndex = 0xd5u;
							} else {
								--g_flightTextColorIndex;
							}
						} else if (ch == ' ') {
							const char* nextChar;
							int length;

							nextChar = text + 1;
							length = 0;
							if (*nextChar != ' ') {
								while (*nextChar != '\0') {
									if (*nextChar == '[' || *nextChar == ']') {
										++nextChar;
									}
									if (*nextChar == '\0') {
										break;
									}
									measureText[length++] = *nextChar;
									++nextChar;
									if (*nextChar == ' ') {
										break;
									}
								}
							}
							measureText[length] = ' ';
							measureText[length + 1] = '\0';
							if (g_flightCursorX + FlightText_MeasureStringWidth(measureText) >=
								g_flightClipRight - (uint16_t)g_hudMfdTextInsetX) {
								g_flightDrawCharFn('\n');
								wrappedLine = 1;
								++wrappedLines;
							} else {
								g_flightDrawCharFn(*text);
								lastChar = (uint8_t)*text;
							}
						} else {
							if (wrappedLine) {
								g_flightCursorX += FlightText_MeasureStringWidth("00:00 ");
							}
							g_flightDrawCharFn(*text);
							lastChar = (uint8_t)*text;
							wrappedLine = 0;
						}
						++text;
					}

					if (lastChar != '?' && lastChar != '!' && lastChar != ':' && lastChar != '.') {
						g_flightDrawCharFn('.');
					}
					if (wrappedLines != 0) {
						totalWrappedLines += wrappedLines;
						cursorY += lineStep * wrappedLines;
					}
					cursorY += lineStep;
				}
			}
		}

		if (mfdSide == 1) {
			g_mfdMessageLogLeftWrappedLineCount = totalWrappedLines;
		} else {
			g_mfdMessageLogRightWrappedLineCount = totalWrappedLines;
		}
		if (mfdSide == 1 && g_players[g_localPlayer].mfd.page[1] == g_players[g_localPlayer].mfd.page[2]) {
			g_mfdMessageLogSharedPageLeftDrawn = 1;
		}
		if (mfdSide == 2 && g_mfdMessageLogSharedPageLeftDrawn) {
			g_mfdMessageLogSharedPageLeftDrawn = 0;
		}
		g_mfdMessageLogLastDrawTotalCount = g_messageLogDrawTotalCount;
		FlightText_SetWordWrap(0);

		if (g_useHardware3D) {
			FlightText_SetRenderOffset(0, 0);
			return;
		}
	}

	FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
	if (mfdSide == 1) {
		Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0, 5u,
							  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight), (uint16_t)g_hudMfdPaneWidth,
							  (uint16_t)g_hudMfdPaneHeight,
							  (uint16_t)(g_flight16bppBytesPerPixel * g_hudMfdPaneWidth));
	} else {
		Blit16ToFlightSurface(
			mfdSurface, g_flightColorEscapeBypassChar, 0, 0, (uint16_t)(g_screenWidth - g_hudMfdPaneWidth),
			(uint16_t)(g_screenHeight - g_hudMfdPaneHeight), (uint16_t)g_hudMfdPaneWidth,
			(uint16_t)g_hudMfdPaneHeight, (uint16_t)(g_flight16bppBytesPerPixel * g_hudMfdPaneWidth));
	}
}

// FUNCTION: XWA 0x4BEE80
void Mfd_DrawMissionScoreboardPage(int mfdSide, void* mfdSurface) {
	int16_t maxNameWidth;
	uint16_t paneWidth;
	uint16_t paneHeight;
	int16_t lineStep;
	int16_t scoreColumnX;
	uint16_t spaceWidth;
	int rowCount;
	int bodyY;
	int lastVisibleExclusive;
	int order[10];
	int playerFgCountByTeam[10];
	int ownedFgCountByTeam[10];
	int teamMarkers[10];
	int entryCount;
	int activePlayerCount;
	int playerIdx;
	int16_t row;
	uint16_t rowY;
	int16_t sharedKillCount;
	char text[80];

	entryCount = 0;
	maxNameWidth = (int16_t)entryCount;

	if (g_useHardware3D) {
		if (mfdSide == 1) {
			FlightText_SetRenderOffset((int16_t)g_hudMfdTextInsetX,
									   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
		} else {
			int16_t rightX;

			rightX = (int16_t)(g_screenWidth - g_hudMfdTextInsetX);
			rightX = (int16_t)(rightX - g_hudMfdPaneWidth);
			FlightText_SetRenderOffset(rightX, (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
		}
	} else {
		FlightSw_SetRenderTarget(mfdSurface, (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
								 (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
	}

	FlightText_SetFontTier(0);
	if (mfdSide == 1 && g_mfdLeftNeedsRedraw != 0) {
		g_mfdLeftNeedsRedraw = 0;
	}
	if (mfdSide == 2 && g_mfdRightNeedsRedraw != 0) {
		g_mfdRightNeedsRedraw = 0;
	}

	for (playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
		if (g_players[playerIdx].connectedFlag != 0) {
			int16_t nameWidth;

			FlightText_SetScratch(NetSession_GetPlayerName(playerIdx));
			nameWidth = (int16_t)FlightText_MeasureStringWidth(g_flightTextScratchBuffer);
			if (maxNameWidth < nameWidth) {
				maxNameWidth = nameWidth;
			}
		}
	}

	{
		int16_t headerNameWidth;

		headerNameWidth = (int16_t)FlightText_MeasureStringWidth(g_strOverlayStrings[9]);
		if (maxNameWidth < headerNameWidth) {
			maxNameWidth = headerNameWidth;
		}
	}

	FlightText_SetScratch(g_strOverlayStrings[11]);
	FlightText_AppendScratchString("          ");
	FlightText_AppendScratchString(g_strOverlayStrings[12]);
	spaceWidth = FlightText_MeasureStringWidth("  ");
	scoreColumnX = maxNameWidth + spaceWidth;
	paneWidth = (uint16_t)(maxNameWidth + FlightText_MeasureStringWidth(g_flightTextScratchBuffer));
	activePlayerCount = g_activeFlightPlayerCount;

	if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_QUICK_START ||
		g_missionHeader.body.missionType == XWA_MISSION_TYPE_SKIRMISH) {
		int fgIdx;

		memset(teamMarkers, 0, sizeof(teamMarkers));
		memset(ownedFgCountByTeam, 0, sizeof(ownedFgCountByTeam));
		memset(playerFgCountByTeam, 0, sizeof(playerFgCountByTeam));

		for (fgIdx = 0; fgIdx < (int16_t)g_missionHeader.numFlightGroups; ++fgIdx) {
			if (g_missionFlightGroups[fgIdx].fg.playerNumber != 0 && g_missionFgStats[fgIdx].hasArrived) {
				int team;

				team = g_missionFlightGroups[fgIdx].fg.team;
				++playerFgCountByTeam[team];
			}
			if (g_missionFlightGroups[fgIdx].playerOwnerIdx != -1 && g_missionFgStats[fgIdx].hasArrived) {
				int team;

				team = g_missionFlightGroups[fgIdx].fg.team;
				++ownedFgCountByTeam[team];
			}
		}

		for (row = 0; row < 10; ++row) {
			if (playerFgCountByTeam[row] != 0) {
				order[entryCount++] = row;
			}
		}
#ifdef XWA_MODERN
		if (entryCount > 0)
#endif
			for (row = (int16_t)entryCount; row < 10; ++row) {
				order[row] = order[entryCount - 1];
			}
	} else {
		entryCount = activePlayerCount;
	}

	if (entryCount == 0) {
		entryCount = 1;
	}

	rowCount = entryCount + 1;
	lineStep = (uint8_t)g_flightFontLineHeight + 1;
	paneHeight = (uint16_t)(lineStep * rowCount + 2);

	if (paneWidth != (uint16_t)g_mfdMissionScoreboardLastWidth ||
		activePlayerCount != (int16_t)g_mfdMissionScoreboardLastPlayerCount) {
		uint16_t clearWidth;
		uint16_t clearHeight;

		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		clearWidth = paneWidth;
		clearHeight = paneHeight;
		if ((uint16_t)g_mfdMissionScoreboardLastPlayerCount != 0) {
			clearHeight = (uint16_t)(((uint8_t)g_flightFontLineHeight + 1) *
										 ((int16_t)g_mfdMissionScoreboardLastPlayerCount + 1) +
									 2);
		}
		if ((uint16_t)g_mfdMissionScoreboardLastWidth != 0) {
			clearWidth = (uint16_t)g_mfdMissionScoreboardLastWidth;
		}
		FlightText_SetClipRect(0, 0, clearWidth, clearHeight);
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}

		lineStep = (uint8_t)g_flightFontLineHeight + 1;
		paneHeight = (uint16_t)(lineStep * rowCount + 2);
	}

	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetColor(0x46u);
	FlightText_SetClipRect(0, 0, paneWidth, paneHeight);
	if (!g_useHardware3D) {
		g_flightFillClipRectFn();
	}

	FlightText_SetCursor(0, 0);
	if ((g_missionHeader.body.missionType == XWA_MISSION_TYPE_QUICK_START ||
		 g_missionHeader.body.missionType == XWA_MISSION_TYPE_SKIRMISH) &&
		playerFgCountByTeam[(uint16_t)g_players[g_localPlayer].playerIff] > 1) {
		FlightText_DrawString(g_strOverlayStrings[10]);
	} else {
		FlightText_DrawString(g_strOverlayStrings[9]);
	}

	FlightText_SetScratch(g_strOverlayStrings[11]);
	FlightText_AppendScratchString("     ");
	FlightText_AppendScratchString(g_strOverlayStrings[12]);
	FlightText_DrawStringRightAligned(g_flightTextScratchBuffer);

	*(uint16_t*)&g_mfdMissionScoreboardLastWidth = paneWidth;
	*(uint16_t*)&g_mfdMissionScoreboardLastPlayerCount = (uint16_t)g_activeFlightPlayerCount;
	*(uint16_t*)&g_mfdMissionScoreboardFirstVisibleRow = 0;

	bodyY = lineStep + 3;
	FlightText_SetClipRect(0, (int16_t)bodyY, paneWidth, paneHeight);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetColor(0x4Eu);
	lastVisibleExclusive = paneHeight / (uint16_t)lineStep + g_mfdMissionScoreboardFirstVisibleRow - 1;

	rowY = bodyY;
	if (g_missionHeader.body.missionType != XWA_MISSION_TYPE_QUICK_START &&
		g_missionHeader.body.missionType != XWA_MISSION_TYPE_SKIRMISH) {
		int16_t connectedCount;

		connectedCount = 0;
		for (playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
			if (g_players[playerIdx].connectedFlag == 1 || g_players[playerIdx].connectedFlag == 2) {
				order[connectedCount++] = playerIdx;
			}
		}
#ifdef XWA_MODERN
		if (connectedCount > 0 && connectedCount < XWA_PLAYER_COUNT)
#endif
			for (row = connectedCount; row < XWA_PLAYER_COUNT; ++row) {
				order[row] = order[connectedCount - 1];
			}

		if (connectedCount > 1) {
			int16_t swapped;

			do {
				swapped = 0;
				for (row = 0; row < connectedCount - 1; ++row) {
					int player;
					int nextPlayer;

					player = order[row];
					nextPlayer = order[row + 1];
					if (player < XWA_PLAYER_COUNT && g_players[nextPlayer].missionStats.missionScore >
														 g_players[player].missionStats.missionScore) {
						order[row] = nextPlayer;
						order[row + 1] = player;
						swapped = 1;
						break;
					}
				}
			} while (swapped);
		}

		{
			int rowBottomY;

			rowBottomY = bodyY + lineStep;
			for (row = 0; row < connectedCount; ++row) {
				int player;

				player = order[row];
				if (row >= (int16_t)g_mfdMissionScoreboardFirstVisibleRow && row < lastVisibleExclusive &&
					player < XWA_PLAYER_COUNT) {
					int16_t totalFullKills;
					int16_t fgIdx;
					int16_t digits;
					int16_t xOffset;

					FlightText_SetScratch(NetSession_GetPlayerName(player));
					FlightText_SetClipRect(0, rowY, paneWidth, (uint16_t)rowBottomY);
					if (!g_useHardware3D) {
						g_flightFillClipRectFn();
					}

					if (g_localPlayer == player) {
						FlightText_SetColor(0x4Eu);
					} else {
						FlightText_SetColor(0x43u);
					}
					FlightText_SetCursor(0, rowY);
					FlightText_DrawString(g_flightTextScratchBuffer);
					g_flightDrawCharFn('\n');

					digits =
						(int16_t)FlightText_FormatScratchInt(g_players[player].missionStats.missionScore);
					if (digits < 6) {
						xOffset = (int16_t)(spaceWidth * (6 - digits));
					} else {
						xOffset = 0;
					}
					FlightText_SetCursor((int16_t)(scoreColumnX + xOffset), rowY);
					strcpy(text, g_flightTextScratchBuffer);
					strcat(text, "    ");

					totalFullKills = 0;
					sharedKillCount = 0;
					for (fgIdx = 0; fgIdx < (int16_t)g_missionHeader.numFlightGroups; ++fgIdx) {
						totalFullKills =
							(int16_t)(totalFullKills +
									  g_players[player].perMissionKills.killsFullOnFlightGroup[fgIdx]);
						sharedKillCount =
							(int16_t)(sharedKillCount +
									  g_players[player].perMissionKills.killsSharedOnFlightGroup[fgIdx]);
					}

					FlightText_FormatScratchInt(totalFullKills);
					strcat(text, g_flightTextScratchBuffer);
					strcat(text, "(");
					FlightText_FormatScratchInt(sharedKillCount);
					strcat(text, g_flightTextScratchBuffer);
					strcat(text, ")");
					FlightText_SetCursor(0, rowY);
					FlightText_DrawStringRightAligned(text);

					rowY += lineStep;
					rowBottomY += lineStep;
				}
			}
		}

		if (connectedCount == 1) {
			{
				struct SinglePlayerKillScratch {
					uint16_t killsByFlightGroup[192];
					uint16_t killBreakdown[3][192];
				} scratch;

				memset(scratch.killsByFlightGroup, 0, sizeof(scratch.killsByFlightGroup));
				memset(scratch.killsByFlightGroup, 0, sizeof(scratch.killsByFlightGroup));
				memset(scratch.killBreakdown, 0, sizeof(scratch.killBreakdown));
				memset(scratch.killBreakdown, 0, sizeof(scratch.killBreakdown));
				memset(scratch.killBreakdown, 0, sizeof(scratch.killBreakdown));
			}
		}
	} else {
		if (entryCount > 1) {
			int16_t swapped;

			do {
				swapped = 0;
				for (row = 0; row < entryCount - 1; ++row) {
					int team;
					int nextTeam;

					team = order[row];
					nextTeam = order[row + 1];
					if (team < 10 &&
						g_missionFlightRuntimeState.teamScores[TEAM_SCORE_BONUS_TENTHS][nextTeam] +
								g_missionFlightRuntimeState.teamScores[TEAM_SCORE_MISSION][nextTeam] >
							g_missionFlightRuntimeState.teamScores[TEAM_SCORE_BONUS_TENTHS][team] +
								g_missionFlightRuntimeState.teamScores[TEAM_SCORE_MISSION][team]) {
						order[row] = nextTeam;
						order[row + 1] = team;
						swapped = 1;
						break;
					}
				}
			} while (swapped);
		}

		for (row = 0; row < entryCount; ++row) {
			int team;

			team = order[row];
			if (row >= (int16_t)g_mfdMissionScoreboardFirstVisibleRow && row < lastVisibleExclusive &&
				team < 10) {
				int marker;

				if (playerFgCountByTeam[team] == 1 && ownedFgCountByTeam[team] == 1) {
					int fgIdx;

					for (fgIdx = 0; fgIdx < (int16_t)g_missionHeader.numFlightGroups; ++fgIdx) {
						if (g_missionFlightGroups[fgIdx].playerOwnerIdx != -1 &&
							g_missionFlightGroups[fgIdx].fg.team == team) {
							FlightText_SetScratch(
								NetSession_GetPlayerName(g_missionFlightGroups[fgIdx].playerOwnerIdx));
							break;
						}
					}
					if (fgIdx == (int16_t)g_missionHeader.numFlightGroups) {
						FlightText_SetScratch(g_missionTeams[team].name);
					}
				} else {
					FlightText_SetScratch(g_missionTeams[team].name);
				}

				marker = teamMarkers[team];
				if (marker != 0 && (marker <= 3 || team == (uint16_t)g_players[g_localPlayer].playerIff)) {
					FlightText_AppendScratchChar(' ');
					FlightText_AppendScratchChar('(');
					FlightText_AppendScratchChar((char)('0' + teamMarkers[team]));
					FlightText_AppendScratchChar(')');
				}

				FlightText_SetClipRect(0, rowY, paneWidth, (uint16_t)(rowY + lineStep));
				if (!g_useHardware3D) {
					g_flightFillClipRectFn();
				}

				if (team == (uint16_t)g_players[g_localPlayer].playerIff) {
					FlightText_SetColor(0x4Eu);
				} else if (marker == 1) {
					FlightText_SetColor(0x52u);
				} else {
					FlightText_SetColor(0x43u);
				}

				FlightText_SetCursor(0, rowY);
				FlightText_DrawString(g_flightTextScratchBuffer);
				g_flightDrawCharFn('\n');

				sharedKillCount = g_missionFlightRuntimeState.teamKillStats[TEAM_KILL_STAT_SHARED][team];
				FlightText_FormatScratchInt(
					g_missionFlightRuntimeState.teamScores[TEAM_SCORE_BONUS_TENTHS][team] +
					g_missionFlightRuntimeState.teamScores[TEAM_SCORE_MISSION][team]);
				strcpy(text, g_flightTextScratchBuffer);
				strcat(text, "    ");
				FlightText_FormatScratchInt(
					(int16_t)g_missionFlightRuntimeState.teamKillStats[TEAM_KILL_STAT_FULL][team]);
				strcat(text, g_flightTextScratchBuffer);
				strcat(text, "(");
				FlightText_FormatScratchInt(sharedKillCount);
				strcat(text, g_flightTextScratchBuffer);
				strcat(text, ")");
				FlightText_SetCursor(0, rowY);
				FlightText_DrawStringRightAligned(text);

				rowY += lineStep;
			}
		}
	}

	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		uint16_t blitWidth;

		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
		blitWidth = (uint16_t)g_hudMfdPaneWidth;
		if (mfdSide == 1) {
			Blit16ToFlightSurface(g_hudMfdLeftTexPixels, g_flightColorEscapeBypassChar, 0, 0, 30u,
								  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight + 15), blitWidth,
								  (uint16_t)g_hudMfdPaneHeight,
								  (uint16_t)(blitWidth * g_flight16bppBytesPerPixel));
		} else {
			Blit16ToFlightSurface(g_hudMfdRightTexPixels, g_flightColorEscapeBypassChar, 0, 0,
								  (uint16_t)(g_screenWidth - g_hudMfdPaneWidth + 25),
								  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight + 15), blitWidth,
								  (uint16_t)g_hudMfdPaneHeight,
								  (uint16_t)(blitWidth * g_flight16bppBytesPerPixel));
		}
	}
}

// FUNCTION: XWA 0x4BFB80
void Mfd_DrawRaceScoreboardPage(int mfdSide, void* mfdSurface) {
	int side;
	int16_t playerSlot;
	uint16_t paneWidth;
	int16_t paneHeight;
	int lineStep;
	int16_t rowCount;
	uint16_t doubleSpaceWidth;
	int16_t scoreColumnX;
	int bodyY;
	int playerOrder[10];
	int16_t connectedCount;
	int16_t playerIdx;
	int16_t row;
	int rowY;
	uint16_t rowBottomY;
	char text[80];

#ifdef XWA_MODERN
	text[0] = '\0';
#endif

	if (g_useHardware3D) {
		side = mfdSide;
		if (side == 1) {
			FlightText_SetRenderOffset((int16_t)g_hudMfdTextInsetX,
									   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
		} else {
			int16_t rightX;

			rightX = (int16_t)(g_screenWidth - g_hudMfdTextInsetX);
			rightX = (int16_t)(rightX - g_hudMfdPaneWidth);
			FlightText_SetRenderOffset(rightX, (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
		}
	} else {
		FlightSw_SetRenderTarget(mfdSurface, (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
								 (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
		side = mfdSide;
	}

	FlightText_SetFontTier(0);

	if (side == 1 && g_mfdLeftNeedsRedraw != 0) {
		g_mfdLeftNeedsRedraw = 0;
	}
	if (side == 2 && g_mfdRightNeedsRedraw != 0) {
		g_mfdRightNeedsRedraw = 0;
	}

	playerSlot = 0;
	paneWidth = 0;
	for (; playerSlot < g_flightPlayerCount; ++playerSlot) {
		if (g_players[playerSlot].connectedFlag != 0) {
			int16_t nameWidth;

			FlightText_SetScratch(NetSession_GetPlayerName(playerSlot));
			nameWidth = (int16_t)FlightText_MeasureStringWidth(g_flightTextScratchBuffer);
			if ((int16_t)paneWidth < nameWidth) {
				paneWidth = (uint16_t)nameWidth;
			}
		}
	}

	{
		int16_t headerNameWidth;

		headerNameWidth = (int16_t)FlightText_MeasureStringWidth(g_strOverlayStrings[9]);
		if ((int16_t)paneWidth < headerNameWidth) {
			paneWidth = (uint16_t)headerNameWidth;
		}
	}

	FlightText_SetScratch(g_strHangarMiscStrings[HANGAR_MISC_RINGS_AND_LAPS_LEFT]);
	doubleSpaceWidth = (uint16_t)FlightText_MeasureStringWidth("  ");
	scoreColumnX = (int16_t)(paneWidth + doubleSpaceWidth);
	paneWidth = (uint16_t)(paneWidth + FlightText_MeasureStringWidth(g_flightTextScratchBuffer));
	lineStep = (uint8_t)g_flightFontLineHeight + 1;
	rowCount = g_activeFlightPlayerCount + 1;
	paneHeight = (uint16_t)(lineStep * rowCount + 2);

	if ((uint16_t)g_mfdRaceScoreboardLastWidth != paneWidth ||
		(int16_t)g_mfdRaceScoreboardLastPlayerCount != g_activeFlightPlayerCount) {
		uint16_t clearWidth;
		uint16_t clearHeight;

		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		clearWidth = paneWidth;
		clearHeight = paneHeight;
		if ((uint16_t)g_mfdRaceScoreboardLastPlayerCount != 0) {
			clearHeight = (uint16_t)(((uint8_t)g_flightFontLineHeight + 1) *
										 ((int16_t)g_mfdRaceScoreboardLastPlayerCount + 1) +
									 2);
		}
		if ((uint16_t)g_mfdRaceScoreboardLastWidth != 0) {
			clearWidth = (uint16_t)g_mfdRaceScoreboardLastWidth;
		}
		FlightText_SetClipRect(0, 0, clearWidth, clearHeight);
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}

		lineStep = (uint8_t)g_flightFontLineHeight + 1;
		paneHeight = (uint16_t)(lineStep * rowCount + 2);
	}

	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetColor(0x46u);
	FlightText_SetClipRect(0, 0, paneWidth, paneHeight);
	if (!g_useHardware3D) {
		g_flightFillClipRectFn();
	}

	FlightText_SetCursor(0, 0);
	FlightText_DrawString(g_strOverlayStrings[9]);
	FlightText_SetScratch(g_strHangarMiscStrings[HANGAR_MISC_RINGS_AND_LAPS_LEFT]);
	FlightText_DrawStringRightAligned(g_flightTextScratchBuffer);

	*(uint16_t*)&g_mfdRaceScoreboardLastWidth = paneWidth;
	*(uint16_t*)&g_mfdRaceScoreboardLastPlayerCount = (uint16_t)g_activeFlightPlayerCount;
	*(uint16_t*)&g_mfdRaceScoreboardFirstVisibleRow = 0;
	bodyY = lineStep + 3;
	FlightText_SetClipRect(0, (int16_t)bodyY, paneWidth, paneHeight);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetColor(0x4Eu);
	{
		int lastVisibleExclusive;

		lastVisibleExclusive = paneHeight / (uint16_t)lineStep + g_mfdRaceScoreboardFirstVisibleRow - 1;

		connectedCount = 0;
#ifdef XWA_MODERN
		for (playerIdx = 0; playerIdx < g_flightPlayerCount && playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
#else
		for (playerIdx = 0; playerIdx < g_flightPlayerCount; ++playerIdx) {
#endif
			uint8_t connectedFlag;

			connectedFlag = g_players[playerIdx].connectedFlag;
			if (connectedFlag == 1 || connectedFlag == 2) {
				playerOrder[connectedCount++] = playerIdx;
			}
		}

#ifdef XWA_MODERN
		if (connectedCount > 0) {
			for (playerIdx = connectedCount; playerIdx < g_flightPlayerCount && playerIdx < XWA_PLAYER_COUNT;
				 ++playerIdx) {
				playerOrder[playerIdx] = playerOrder[playerIdx - 1];
			}
		}
#else
		for (playerIdx = connectedCount; playerIdx < g_flightPlayerCount; ++playerIdx) {
			playerOrder[playerIdx] = playerOrder[connectedCount - 1];
		}
#endif

		if (connectedCount > 1) {
			int16_t swapped;

			do {
				swapped = 0;
				for (playerIdx = 0; playerIdx < connectedCount - 1; ++playerIdx) {
					int currentPlayer;
					int nextPlayer;
					int16_t swappedPlayer;

					currentPlayer = playerOrder[playerIdx];
					nextPlayer = playerOrder[playerIdx + 1];
					if (currentPlayer < g_flightPlayerCount &&
						g_yardContext.playerChallengeStates[nextPlayer].score >
							g_yardContext.playerChallengeStates[currentPlayer].score) {
						swappedPlayer = (int16_t)playerOrder[playerIdx];
						playerOrder[playerIdx] = playerOrder[playerIdx + 1];
						playerOrder[playerIdx + 1] = swappedPlayer;
						swapped = 1;
						break;
					}
				}
			} while (swapped);
		}

		rowY = bodyY;
		rowBottomY = (uint16_t)(bodyY + lineStep);
		for (row = 0; row < connectedCount; ++row) {
			if (row >= (int16_t)g_mfdRaceScoreboardFirstVisibleRow && row < lastVisibleExclusive) {
				int player;

				player = playerOrder[row];
				if (player < g_flightPlayerCount) {
					FlightText_SetScratch(NetSession_GetPlayerName(player));
					FlightText_SetClipRect(0, (int16_t)rowY, paneWidth, (uint16_t)rowBottomY);
					if (!g_useHardware3D) {
						g_flightFillClipRectFn();
					}

					if (player == g_localPlayer) {
						FlightText_SetColor(0x4Eu);
					} else {
						FlightText_SetColor(0x43u);
					}
					FlightText_SetCursor(0, rowY);
					FlightText_DrawString(g_flightTextScratchBuffer);
					g_flightDrawCharFn('\n');

					if (g_yardChallengeMode >= 6u) {
						if (g_yardContext.playerChallengeStates[player].carriedObjectPickedUp) {
							FlightText_SetColor(0x4Au);
							FlightText_SetCursor(0, rowY);
							FlightText_DrawStringRightAligned(text);
							FlightText_DrawStringRightAligned(
								g_strHangarMiscStrings[HANGAR_MISC_YARD_HUD_GOT_R2]);
						}
					} else {
						if (g_yardContext.playerChallengeStates[player].finished) {
							uint16_t minutes;
							uint16_t seconds;

							minutes =
								(uint16_t)(g_yardContext.playerChallengeStates[player].finishTimeSeconds /
										   60);
							seconds =
								(uint16_t)(g_yardContext.playerChallengeStates[player].finishTimeSeconds %
										   60);
							FlightText_FormatScratchInt(minutes);
							strcpy(text, g_flightTextScratchBuffer);
							strcat(text, ":");
							if (seconds < 10u) {
								strcat(text, "0");
							}
							FlightText_FormatScratchInt(seconds);
						} else {
							int16_t digits;
							int16_t xOffset;

							digits = (int16_t)FlightText_FormatScratchInt(
								g_yardContext.playerChallengeStates[player].remainingCheckpointCount);
							if (digits < 6) {
								xOffset = (int16_t)(doubleSpaceWidth * (6 - digits));
							} else {
								xOffset = 0;
							}
							FlightText_SetCursor(scoreColumnX + xOffset, rowY);
							strcpy(text, g_flightTextScratchBuffer);
							strcat(text, "          ");
							FlightText_FormatScratchInt(
								(int16_t)g_yardContext.playerChallengeStates[player].lapsRemaining);
						}

						strcat(text, g_flightTextScratchBuffer);
						FlightText_SetCursor(0, rowY);
						FlightText_DrawStringRightAligned(text);
					}

					rowY += lineStep;
					rowBottomY = (uint16_t)(rowBottomY + lineStep);
				}
			}
		}
	}

	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
		if (mfdSide == 1) {
			Blit16ToFlightSurface(g_hudMfdLeftTexPixels, g_flightColorEscapeBypassChar, 0, 0, 30u,
								  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight + 15),
								  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
								  (uint16_t)(g_hudMfdPaneWidth * g_flight16bppBytesPerPixel));
		} else {
			Blit16ToFlightSurface(g_hudMfdRightTexPixels, g_flightColorEscapeBypassChar, 0, 0,
								  (uint16_t)(g_screenWidth - g_hudMfdPaneWidth + 25),
								  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight + 15),
								  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
								  (uint16_t)(g_hudMfdPaneWidth * g_flight16bppBytesPerPixel));
		}
	}
}

// FUNCTION: XWA 0x4C0360
void Mfd_DrawFriendlyCraftPage(int mfdSide, void* mfdSurface) {
	enum {
		MFD_FRIENDLY_CRAFT_SCROLL_UP_KEY = 0x00a6,
		MFD_FRIENDLY_CRAFT_SCROLL_DOWN_KEY = 0x00a7,
		MFD_FRIENDLY_CRAFT_MAX_ROWS = 192
	};
	uint16_t playerIff;
	uint32_t rows[MFD_FRIENDLY_CRAFT_MAX_ROWS];
	uint16_t rowCount;
	int rowTotal;
	uint16_t lineStep;
	int16_t bodyBottomY;
	uint16_t paneWidth;
	int16_t needsRedraw;
	int visibleRows;
	uint16_t lastVisibleRow;
	int shieldPct;
	int i;
	int j;
	int rowIndex;

	needsRedraw = 0;
	rowCount = 0;
	shieldPct = 0;

	if (g_useHardware3D) {
		if (mfdSide == 1) {
			FlightText_SetRenderOffset((int16_t)g_hudMfdTextInsetX,
									   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
		} else {
			FlightText_SetRenderOffset((int16_t)(g_screenWidth - g_hudMfdTextInsetX - g_hudMfdPaneWidth),
									   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
		}
	} else {
		FlightSw_SetRenderTarget(mfdSurface, (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
								 (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
	}
	FlightText_SetClipRect(0, 0, (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight);
	FlightText_SetCursor(0, 0);
	FlightText_SetFontTier(0);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetClearLineBackground(1);

	playerIff = (uint16_t)g_players[g_localPlayer].playerIff;

	if (mfdSide == 2 && g_mfdFriendlyCraftPageState.mirrorRedrawPending != 0) {
		needsRedraw = 1;
	}
	if (mfdSide == 1) {
		g_mfdFriendlyCraftPageState.currentTextTopY = (uint16_t)g_mfdFriendlyCraftPageState.leftTextTopY;
	} else {
		g_mfdFriendlyCraftPageState.currentTextTopY = (uint16_t)g_mfdFriendlyCraftPageState.rightTextTopY;
	}
	if (mfdSide == 1) {
		g_mfdFriendlyCraftPageState.topRowIndex = (uint16_t)g_mfdFriendlyCraftPageState.leftTopRowIndex;
	} else {
		g_mfdFriendlyCraftPageState.topRowIndex = (uint16_t)g_mfdFriendlyCraftPageState.rightTopRowIndex;
	}

	if (g_players[g_localPlayer].objectIndex != 0xffff) {
		ObjectRecord* playerObj;
		MobileObject* playerMobj;
		CraftData* playerCraft;

		playerObj = &g_objectTable[g_players[g_localPlayer].objectIndex];
		playerMobj = playerObj->mobj;
		if (playerMobj != NULL) {
			playerCraft = playerMobj->pCraft;
			if (playerCraft == NULL) {
				OutputDebugStringA("NULL craft data pointer in DisplayFriendlyCraft()!\n");
				return;
			}
			if (g_players[g_localPlayer].hyperspacePhase != PLAYER_HYPERSPACE_PHASE_NONE) {
				if (!g_useHardware3D) {
					g_flightFillClipRectFn();
				}
				FlightText_SetCursor(0,
									 ((uint16_t)g_hudMfdPaneHeight >> 1) - (uint8_t)g_flightFontLineHeight);
				FlightText_SetColor(0x43u);
				FlightText_DrawStringCentered(g_strMfdStrings[MFD_STRING_NOT_AVAILABLE]);
				if (g_useHardware3D) {
					FlightText_SetRenderOffset(0, 0);
				} else {
					FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
					if (mfdSide == 1) {
						Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0, 5u,
											  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
											  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
											  (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
					} else {
						Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0,
											  (uint16_t)(g_screenWidth - g_hudMfdPaneWidth),
											  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
											  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
											  (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
					}
				}
				return;
			}
			if (playerCraft->systemHealth[4] == 0) {
				g_msgArgTable[0] = 103;
				g_msgArgTable[1] = MSG_DAMAGED;
				msg_emitInFlightMessage(MSG_SYSTEMCOND, g_localPlayer);
				if (g_useHardware3D) {
					if (mfdSide == 1) {
						FlightText_SetRenderOffset((int16_t)g_hudMfdTextInsetX,
												   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
					} else {
						FlightText_SetRenderOffset(
							(int16_t)(g_screenWidth - g_hudMfdTextInsetX - g_hudMfdPaneWidth),
							(int16_t)(g_screenHeight - g_hudMfdPaneHeight));
					}
				} else {
					FlightSw_SetRenderTarget(mfdSurface, (uint16_t)g_hudMfdPaneWidth,
											 (uint16_t)g_hudMfdPaneHeight,
											 (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
				}
				FlightText_SetClipRect(0, 0, (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight);
				FlightText_SetFontTier(0);
				FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
				FlightText_SetShadowEnabled(0);
				if (!g_useHardware3D) {
					g_flightFillClipRectFn();
				}
				FlightText_SetCursor(0,
									 ((uint16_t)g_hudMfdPaneHeight >> 1) - (uint8_t)g_flightFontLineHeight);
				FlightText_SetColor(0x4au);
				FlightText_DrawStringCentered(g_strMfdStrings[MFD_STRING_TARGETING_DAMAGED]);
				if (g_useHardware3D) {
					FlightText_SetRenderOffset(0, 0);
				} else {
					FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
					if (mfdSide == 1) {
						Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0, 5u,
											  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
											  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
											  (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
					} else {
						Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0,
											  (uint16_t)(g_screenWidth - g_hudMfdPaneWidth),
											  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
											  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
											  (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
					}
				}
				return;
			}
		} else {
			OutputDebugStringA("NULL mobileobjectptr in DisplayFriendlyCraft()!\n");
			return;
		}
	}

	{
		ObjectRecord* objects;
		uint32_t objIdx;
		uint32_t tableIdx;

		objects = g_objectTable;
		objIdx = g_activeRegionObjectSlotStart;
		if (objIdx < g_activeRegionCraftObjectSlotEnd) {
			tableIdx = objIdx;
			do {
				MobileObject* mobj;
				CraftData* craft;

				if (objects[tableIdx].objectType != OBJ_None) {
					mobj = objects[tableIdx].mobj;
					if (mobj != NULL && mobj->pCraft != NULL && mobj->state == 0 &&
						g_missionFlightGroups[objects[tableIdx].flightGroupIdx].fg.name[0] != '\0' &&
						objIdx != (uint32_t)g_players[g_localPlayer].objectIndex &&
						Object_IsFriendlyToTeam((uint16_t)objIdx, playerIff)) {
						objects = g_objectTable;
						if (objects[tableIdx].genusId != GENUS_SatelliteBuoy &&
							objects[tableIdx].objectType != OBJ_RebelPilot &&
							objects[tableIdx].objectType != OBJ_ImperialPilot &&
							objects[tableIdx].objectType != OBJ_CivilianPilot) {
							craft = objects[tableIdx].mobj->pCraft;
							if (craft->craftState != CRAFT_STATE_DYING &&
								craft->craftState != CRAFT_STATE_DESTROYED) {
#ifdef XWA_MODERN
								/* The list holds 192 craft, and a region can have
								 * more. The page stops at 192. */
								if (rowCount >= MFD_FRIENDLY_CRAFT_MAX_ROWS) {
									break;
								}
#endif
								rows[rowCount++] = ((uint32_t)objects[tableIdx].mobj->team << 24) | objIdx;
							}
						}
					}
				}

				++objIdx;
				++tableIdx;
			} while (objIdx < g_activeRegionCraftObjectSlotEnd);
		}
	}
	rowTotal = rowCount;

	i = 0;
	do {
		j = i + 1;
		if (j < rowTotal) {
			do {
				uint32_t rowI;
				uint32_t rowJ;
				rowI = rows[i];
				rowJ = rows[j];
				if ((rowJ & 0xff000000u) < (rowI & 0xff000000u)) {
					rows[i] = rowJ;
					rows[j] = rowI & 0xffffu;
				}
				++j;
			} while (j < rowTotal);
			j = i + 1;
		}
		i = j;
	} while (j < rowTotal);

	if (rowCount == 0) {
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}
		FlightText_SetCursor(0, ((uint16_t)g_hudMfdPaneHeight >> 1) - (uint8_t)g_flightFontLineHeight);
		FlightText_SetColor(0x43u);
		FlightText_DrawStringCentered(g_strMfdStrings[MFD_STRING_NO_FRIENDLY_FGS]);
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(0, 0);
		} else {
			FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
			if (mfdSide == 1) {
				Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0, 5u,
									  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
									  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
									  (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
			} else {
				Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0,
									  (uint16_t)(g_screenWidth - g_hudMfdPaneWidth),
									  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
									  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
									  (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
			}
		}
		return;
	}

	lineStep = (uint8_t)g_flightFontLineHeight - (int)(g_flightHudScaleFactor * -2.0f);
	paneWidth = (uint16_t)g_hudMfdPaneWidth;
	bodyBottomY = (int16_t)g_hudMfdPaneHeight;
	if (g_useHardware3D) {
		bodyBottomY -= lineStep;
	}

	if ((mfdSide == 1 && g_mfdLeftNeedsRedraw != 0) || (mfdSide == 2 && g_mfdRightNeedsRedraw != 0)) {
		if (mfdSide == 1) {
			g_mfdFriendlyCraftPageState.leftTopRowIndex = 0;
			g_mfdLeftNeedsRedraw = 0;
		}
		if (mfdSide == 2) {
			g_mfdFriendlyCraftPageState.rightTopRowIndex = 0;
			g_mfdRightNeedsRedraw = 0;
		}
		g_mfdFriendlyCraftPageState.topRowIndex = 0;
		needsRedraw = 1;
		if (!g_useHardware3D) {
			FlightText_SetClipRect(0, 0, paneWidth, bodyBottomY);
			g_flightFillClipRectFn();
		}
	} else if ((uint16_t)g_players[g_localPlayer].regionIndex !=
			   (uint16_t)g_mfdFriendlyCraftSelectedRowCache) {
		if (mfdSide == 1) {
			g_mfdFriendlyCraftPageState.leftTopRowIndex = 0;
		}
		if (mfdSide == 2) {
			g_mfdFriendlyCraftPageState.rightTopRowIndex = 0;
		}
		g_mfdFriendlyCraftPageState.topRowIndex = 0;
		needsRedraw = 1;
		g_mfdFriendlyCraftSelectedRowCache = (int16_t)g_players[g_localPlayer].regionIndex;
	}

	FlightText_SetColor(0x43u);
	FlightText_SetClipRect(0, 0, paneWidth, bodyBottomY);
	FlightText_SetCursor(0, 0);
	FlightText_DrawString(g_strOverlayStrings[13]);
	FlightText_SetCursor(g_mfdFriendlyCraftShieldHullHeaderX, 0);
	FlightText_SetScratch(g_strPanelStrings[PANEL_STRING_HUD_S]);
	FlightText_AppendScratchString("/");
	FlightText_AppendScratchString(g_strPanelStrings[PANEL_STRING_HUD_H]);
	FlightText_DrawString(g_flightTextScratchBuffer);
	FlightText_DrawStringRightAligned(g_strOverlayStrings[14]);
	FlightText_SetClipRect(0, lineStep, paneWidth, bodyBottomY);

	if (g_mfdFriendlyCraftPageState.cachedRowCount != rowCount) {
		if (g_mfdFriendlyCraftPageState.topRowIndex != 0) {
			if (rowCount < g_mfdFriendlyCraftPageState.cachedRowCount) {
				if (mfdSide == 1) {
					g_mfdFriendlyCraftPageState.leftTopRowIndex +=
						rowCount - g_mfdFriendlyCraftPageState.cachedRowCount;
					g_mfdFriendlyCraftPageState.topRowIndex = g_mfdFriendlyCraftPageState.leftTopRowIndex;
				} else if (mfdSide == 2) {
					g_mfdFriendlyCraftPageState.rightTopRowIndex +=
						rowCount - g_mfdFriendlyCraftPageState.cachedRowCount;
					g_mfdFriendlyCraftPageState.topRowIndex = g_mfdFriendlyCraftPageState.rightTopRowIndex;
				}
			} else if (rowCount > g_mfdFriendlyCraftPageState.cachedRowCount) {
				if (mfdSide == 1) {
					g_mfdFriendlyCraftPageState.leftTopRowIndex +=
						rowCount - g_mfdFriendlyCraftPageState.cachedRowCount;
					g_mfdFriendlyCraftPageState.topRowIndex = g_mfdFriendlyCraftPageState.leftTopRowIndex;
				}
				if (mfdSide == 2) {
					g_mfdFriendlyCraftPageState.rightTopRowIndex +=
						rowCount - g_mfdFriendlyCraftPageState.cachedRowCount;
					g_mfdFriendlyCraftPageState.topRowIndex = g_mfdFriendlyCraftPageState.rightTopRowIndex;
				}
			}
		}
		if (!g_useHardware3D) {
			FlightText_SetClipRect(0, lineStep, paneWidth, bodyBottomY);
			g_flightFillClipRectFn();
		}
		g_mfdFriendlyCraftPageState.cachedRowCount = rowCount;
		needsRedraw = 1;
	}

	if (mfdSide == g_players[g_localPlayer].mfd.activeIndex) {
		switch (g_currentActionKey) {
			case MFD_FRIENDLY_CRAFT_SCROLL_DOWN_KEY:
				if (rowCount > 1) {
					if (mfdSide == 1) {
						if (g_mfdFriendlyCraftPageState.topRowIndex <
							rowTotal - (bodyBottomY - lineStep) / lineStep) {
							++g_mfdFriendlyCraftPageState.leftTopRowIndex;
							g_mfdFriendlyCraftPageState.topRowIndex =
								g_mfdFriendlyCraftPageState.leftTopRowIndex;
						}
					} else if (mfdSide == 2) {
						if (g_mfdFriendlyCraftPageState.topRowIndex <
							rowTotal - (bodyBottomY - lineStep) / lineStep) {
							++g_mfdFriendlyCraftPageState.rightTopRowIndex;
							g_mfdFriendlyCraftPageState.topRowIndex =
								g_mfdFriendlyCraftPageState.rightTopRowIndex;
						}
					}
				}
				needsRedraw = 1;
				break;

			case MFD_FRIENDLY_CRAFT_SCROLL_UP_KEY:
				if (g_mfdFriendlyCraftPageState.topRowIndex != 0) {
					if (mfdSide == 1) {
						--g_mfdFriendlyCraftPageState.leftTopRowIndex;
						g_mfdFriendlyCraftPageState.topRowIndex = g_mfdFriendlyCraftPageState.leftTopRowIndex;
					} else if (mfdSide == 2) {
						--g_mfdFriendlyCraftPageState.rightTopRowIndex;
						g_mfdFriendlyCraftPageState.topRowIndex =
							g_mfdFriendlyCraftPageState.rightTopRowIndex;
					}
				}
				needsRedraw = 1;
				break;
		}
	}

	if ((int16_t)g_playerFlightTransientTimers[g_localPlayer].field_0C <= 0) {
		g_playerFlightTransientTimers[g_localPlayer].field_0C = 472;
		needsRedraw = 1;
	}

	visibleRows = (bodyBottomY - lineStep) / lineStep;
	lastVisibleRow = g_mfdFriendlyCraftPageState.topRowIndex + visibleRows;
	if ((uint16_t)lastVisibleRow > (uint16_t)rowCount) {
		if ((uint16_t)g_mfdFriendlyCraftPageState.topRowIndex != 0) {
			--g_mfdFriendlyCraftPageState.topRowIndex;
		}
		lastVisibleRow = g_mfdFriendlyCraftPageState.topRowIndex + visibleRows;
	}

	if (needsRedraw || g_useHardware3D) {
		uint16_t y;

		y = lineStep;
		FlightText_SetClipRect(0, lineStep, paneWidth, bodyBottomY);
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}

		for (rowIndex = 0; rowIndex < rowTotal; ++rowIndex) {
			uint16_t objectIdx;
			int objectTableIdx;
			const char* rowColorPtr;
			MobileObject* mobj;
			CraftData* craft;
			int16_t shColumnX;
			unsigned int hullPct;
			int playerOwnerIdx;

			FlightText_SetColor(0x43u);
			if (rowIndex < (uint16_t)g_mfdFriendlyCraftPageState.topRowIndex ||
				rowIndex > (uint16_t)lastVisibleRow) {
				continue;
			}

			objectIdx = (uint16_t)rows[rowIndex];
			rowColorPtr = &g_mfdCraftListStatusLetters[rows[rowIndex] >> 24];
			hullPct = 0;

			FlightText_SetColor((uint8_t)*rowColorPtr);
			Mfd_BuildScratchCraftListName(objectIdx, g_localPlayer, 1);
			FlightText_SetCursor(0, y);
			FlightText_TruncateStringToWidth(NULL, (unsigned int)g_mfdFriendlyCraftNameColumnWidth);
			FlightText_DrawString(g_flightTextScratchBuffer);

			shColumnX = g_mfdFriendlyCraftNameColumnWidth;
			objectTableIdx = objectIdx;
			mobj = g_objectTable[objectTableIdx].mobj;
			if (mobj != NULL) {
				craft = mobj->pCraft;
#ifdef XWA_MODERN
				if (craft == NULL) {
					y += lineStep;
					continue;
				}
#endif
				if (craft != NULL && craft->craftState != CRAFT_STATE_DYING &&
					craft->craftState != CRAFT_STATE_DESTROYED) {
					int avgShield;
					int maxShield;

					avgShield = (craft->shieldRear + craft->shieldFront) / 2;
					maxShield = Craft_GetObjectMaxShield(objectIdx);
					if (avgShield != 0 && maxShield != 0) {
						shieldPct =
							(uint16_t)MATH2_percentage((uint32_t)avgShield, (uint32_t)maxShield) / 655 * 2;
					} else {
						shieldPct = 0;
					}
					if (shieldPct <= 20) {
						FlightText_SetColor(0x4au);
					} else if (shieldPct <= 50) {
						FlightText_SetColor(0x4eu);
					} else {
						FlightText_SetColor(0x46u);
					}
					if ((int8_t)craft->iffVisibility[(uint16_t)g_players[g_localPlayer].playerIff] >= 0) {
						FlightText_SetCursor(shColumnX, y);
						FlightText_DrawDecimalNumber((uint16_t)shieldPct, 3u, 1u);
						FlightText_SetColor((uint8_t)*rowColorPtr);
						shColumnX = FlightText_MeasureStringWidth("200") + g_mfdFriendlyCraftNameColumnWidth;
						FlightText_SetCursor(shColumnX, y);
					} else {
						FlightText_SetColor(0x46u);
						FlightText_SetCursor(shColumnX, y);
						FlightText_DrawString("???");
						FlightText_SetColor((uint8_t)*rowColorPtr);
						shColumnX = FlightText_MeasureStringWidth("200") + g_mfdFriendlyCraftNameColumnWidth;
						FlightText_SetCursor(shColumnX, y);
					}
					g_flightDrawCharFn('/');
				}

				if (craft->craftState != CRAFT_STATE_DYING && craft->craftState != CRAFT_STATE_DESTROYED) {
					if ((uint32_t)craft->hullDamage > (uint32_t)craft->hullMax) {
						hullPct = 1;
					} else {
						hullPct = (uint16_t)MATH2_percentage((uint32_t)(craft->hullMax - craft->hullDamage),
															 (uint32_t)craft->hullMax) /
								  655;
						if (hullPct == 0) {
							hullPct = 100;
						}
					}
				}

				if ((int8_t)craft->iffVisibility[(uint16_t)g_players[g_localPlayer].playerIff] >= 0) {
					if (hullPct != 0) {
						FlightText_FormatScratchInt((int)hullPct);
						FlightText_SetCursor(shColumnX + FlightText_MeasureStringWidth("/"), y);
						if (hullPct <= 20u) {
							FlightText_SetColor(0x4au);
							FlightText_DrawString(g_flightTextScratchBuffer);
						} else if (shieldPct <= 50) {
							FlightText_SetColor(0x4eu);
							FlightText_DrawString(g_flightTextScratchBuffer);
						} else {
							FlightText_SetColor(0x46u);
							FlightText_DrawString(g_flightTextScratchBuffer);
						}
					}
				} else {
					FlightText_SetCursor(shColumnX + FlightText_MeasureStringWidth("/"), y);
					FlightText_SetColor(0x46u);
					FlightText_DrawString("???");
				}

				FlightText_SetColor((uint8_t)*rowColorPtr);
				playerOwnerIdx = g_objectTable[objectTableIdx].playerOwnerIdx;
				if (playerOwnerIdx != -1) {
					if ((int8_t)craft->iffVisibility[(uint16_t)g_players[g_localPlayer].playerIff] >= 0) {
						uint16_t targetObjIdx;

						targetObjIdx = (uint16_t)g_players[playerOwnerIdx].currentTargetObjectIdx;
						if (targetObjIdx != 0xffffu && targetObjIdx >= g_activeRegionObjectSlotStart &&
							targetObjIdx < g_activeRegionCraftObjectSlotEnd &&
							g_objectTable[targetObjIdx].mobj != NULL) {
							Hud_AppendObjectDisplayName(targetObjIdx, 7);
						} else {
							FlightText_SetScratch(g_strComponentStrings[32]);
						}
					} else {
						FlightText_SetScratch("?????");
					}
				} else if ((int8_t)craft->iffVisibility[(uint16_t)g_players[g_localPlayer].playerIff] >= 0) {
					AiController* ai;
					uint16_t targetObjIdx;

					ai = pai_GetEffectiveAIController(craft);
					targetObjIdx = ai->targetObjIdx;
					if (targetObjIdx != 255u && targetObjIdx != 0xffffu && targetObjIdx < 0x8000u) {
						Hud_AppendObjectDisplayName(targetObjIdx, 7);
					} else {
						FlightText_SetScratch(g_strComponentStrings[32]);
					}
				} else {
					FlightText_SetScratch("?????");
				}

				FlightText_TruncateStringToWidth(NULL, (unsigned int)g_mfdFriendlyCraftTargetColumnWidth);
				FlightText_DrawStringRightAligned(g_flightTextScratchBuffer);
			}
			y += lineStep;
		}

		if (mfdSide == 1) {
			g_mfdFriendlyCraftPageState.leftTextTopY = (uint16_t)y;
		} else {
			g_mfdFriendlyCraftPageState.rightTextTopY = (uint16_t)y;
		}
	}

	if (mfdSide == 1 && g_players[g_localPlayer].mfd.page[1] == g_players[g_localPlayer].mfd.page[2]) {
		g_mfdFriendlyCraftPageState.mirrorRedrawPending = 1;
	}
	FlightText_SetClearLineBackground(0);
	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
		if (mfdSide == 1) {
			Blit16ToFlightSurface(
				mfdSurface, g_flightColorEscapeBypassChar, 0, 0, (uint16_t)g_hudMfdTextInsetX,
				(uint16_t)(g_screenHeight - g_hudMfdPaneHeight), (uint16_t)g_hudMfdPaneWidth,
				(uint16_t)g_hudMfdPaneHeight, (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
		} else {
			Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0,
								  (uint16_t)(g_screenWidth - g_hudMfdPaneWidth),
								  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
								  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
								  (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
		}
	}
}

// FUNCTION: XWA 0x4C1400
void Mfd_DrawFlightGroupsPage(int mfdSide, void* mfdSurface) {
	enum {
		MFD_FLIGHT_GROUPS_SCROLL_UP_KEY = 0x00a6,
		MFD_FLIGHT_GROUPS_SCROLL_DOWN_KEY = 0x00a7,
		MFD_FLIGHT_GROUPS_MAX_ROWS = 192
	};
	CraftData* craft;
	uint16_t playerIff;
	uint32_t rows[MFD_FLIGHT_GROUPS_MAX_ROWS];
	uint16_t rowCount;
	int rowTotal;
	uint16_t lineStep;
	int16_t bodyBottomY;
	uint16_t paneWidth;
	int16_t needsRedraw;
	int visibleRows;
	uint16_t lastVisibleRow;
	int shieldPct;

	needsRedraw = 0;
	craft = NULL;
	shieldPct = 0;

	if (g_useHardware3D) {
		if (mfdSide == 1) {
			FlightText_SetRenderOffset((int16_t)g_hudMfdTextInsetX,
									   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
		} else {
			FlightText_SetRenderOffset((int16_t)(g_screenWidth - g_hudMfdTextInsetX - g_hudMfdPaneWidth),
									   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
		}
	} else {
		FlightSw_SetRenderTarget(mfdSurface, (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
								 (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
	}
	FlightText_SetClipRect(0, 0, (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight);
	FlightText_SetCursor(0, 0);
	FlightText_SetFontTier(0);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetClearLineBackground(1);
	playerIff = (uint16_t)g_players[g_localPlayer].playerIff;

	if (mfdSide == 2 && g_mfdFlightGroupsPageState.mirrorRedrawPending != 0) {
		needsRedraw = 1;
	}
	if (mfdSide != 1) {
		g_mfdFlightGroupsPageState.currentTextTopY = (uint16_t)g_mfdFlightGroupsPageState.rightTextTopY;
	} else {
		g_mfdFlightGroupsPageState.currentTextTopY = (uint16_t)g_mfdFlightGroupsPageState.leftTextTopY;
	}
	if (mfdSide != 1) {
		g_mfdFlightGroupsPageState.topRowIndex = (uint16_t)g_mfdFlightGroupsPageState.rightTopRowIndex;
	} else {
		g_mfdFlightGroupsPageState.topRowIndex = (uint16_t)g_mfdFlightGroupsPageState.leftTopRowIndex;
	}

	if (g_players[g_localPlayer].objectIndex != 0xffff) {
		MobileObject* playerMobj;

		playerMobj = g_objectTable[g_players[g_localPlayer].objectIndex].mobj;
		if (playerMobj == NULL) {
			return;
		}
		craft = playerMobj->pCraft;
		if (craft == NULL) {
			OutputDebugStringA("NULL craft data pointer in DisplayFlightGroups()!\n");
			return;
		}
		if (g_players[g_localPlayer].hyperspacePhase != PLAYER_HYPERSPACE_PHASE_NONE) {
			if (!g_useHardware3D) {
				g_flightFillClipRectFn();
			}
			FlightText_SetCursor(0, ((uint16_t)g_hudMfdPaneHeight >> 1) - (uint8_t)g_flightFontLineHeight);
			FlightText_SetColor(0x43u);
			FlightText_DrawStringCentered(g_strMfdStrings[MFD_STRING_NOT_AVAILABLE]);
			if (g_useHardware3D) {
				FlightText_SetRenderOffset(0, 0);
			} else {
				FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
				if (mfdSide == 1) {
					Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0, 5u,
										  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
										  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
										  (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
				} else {
					Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0,
										  (uint16_t)(g_screenWidth - g_hudMfdPaneWidth),
										  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
										  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
										  (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
				}
			}
			return;
		}
		if (craft->systemHealth[4] == 0) {
			g_msgArgTable[0] = 103;
			g_msgArgTable[1] = MSG_DAMAGED;
			msg_emitInFlightMessage(MSG_SYSTEMCOND, g_localPlayer);
			if (g_useHardware3D) {
				if (mfdSide == 1) {
					FlightText_SetRenderOffset((int16_t)g_hudMfdTextInsetX,
											   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
				} else {
					FlightText_SetRenderOffset(
						(int16_t)(g_screenWidth - g_hudMfdTextInsetX - g_hudMfdPaneWidth),
						(int16_t)(g_screenHeight - g_hudMfdPaneHeight));
				}
			} else {
				FlightSw_SetRenderTarget(mfdSurface, (uint16_t)g_hudMfdPaneWidth,
										 (uint16_t)g_hudMfdPaneHeight,
										 (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
			}
			FlightText_SetClipRect(0, 0, (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight);
			FlightText_SetFontTier(0);
			FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
			FlightText_SetShadowEnabled(0);
			if (!g_useHardware3D) {
				g_flightFillClipRectFn();
			}
			FlightText_SetCursor(0, ((uint16_t)g_hudMfdPaneHeight >> 1) - (uint8_t)g_flightFontLineHeight);
			FlightText_SetColor(0x4au);
			FlightText_DrawStringCentered(g_strMfdStrings[MFD_STRING_TARGETING_DAMAGED]);
			if (g_useHardware3D) {
				FlightText_SetRenderOffset(0, 0);
			} else {
				FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
				if (mfdSide == 1) {
					Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0, 5u,
										  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
										  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
										  (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
				} else {
					Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0,
										  (uint16_t)(g_screenWidth - g_hudMfdPaneWidth),
										  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
										  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
										  (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
				}
			}
			return;
		}
	}

	rowCount = 0;
	{
		uint32_t objIdx;
		uint32_t tableIdx;

		for (objIdx = g_activeRegionObjectSlotStart, tableIdx = objIdx;
			 objIdx < g_activeRegionCraftObjectSlotEnd; ++objIdx, ++tableIdx) {
			MobileObject* mobj;
			CraftData* rowCraft;
			uint16_t objectTeam;

			if (g_objectTable[tableIdx].objectType == OBJ_None) {
				continue;
			}
			mobj = g_objectTable[tableIdx].mobj;
			if (mobj == NULL || mobj->pCraft == NULL || mobj->state != 0) {
				continue;
			}
			if (g_missionFlightGroups[g_objectTable[tableIdx].flightGroupIdx].fg.name[0] == '\0') {
				continue;
			}
			objectTeam = mobj->team;
			if (objectTeam == playerIff) {
				continue;
			}
			if (Team_IsHostileToTeam(objectTeam, playerIff) != 1) {
				continue;
			}
			if (g_objectTable[tableIdx].genusId == GENUS_SatelliteBuoy ||
				g_objectTable[tableIdx].objectType == OBJ_RebelPilot ||
				g_objectTable[tableIdx].objectType == OBJ_ImperialPilot ||
				g_objectTable[tableIdx].objectType == OBJ_CivilianPilot) {
				continue;
			}
			rowCraft = g_objectTable[tableIdx].mobj->pCraft;
			if (rowCraft->craftState == CRAFT_STATE_DYING || rowCraft->craftState == CRAFT_STATE_DESTROYED) {
				continue;
			}
#ifdef XWA_MODERN
			/* The list holds 192 craft, and a region can have more. The page
			 * stops at 192. */
			if (rowCount >= MFD_FLIGHT_GROUPS_MAX_ROWS) {
				break;
			}
#endif
			rows[rowCount++] = ((uint32_t)g_objectTable[tableIdx].mobj->team << 24) | objIdx;
		}
	}

	rowTotal = rowCount;
	{
		int i;
		int j;

		i = 0;
		do {
			j = i + 1;
			if (j < rowTotal) {
				do {
					uint32_t rowI;
					uint32_t rowJ;
					rowI = rows[i];
					rowJ = rows[j];
					if ((rowJ & 0xff000000u) < (rowI & 0xff000000u)) {
						rows[i] = rowJ;
						rows[j] = rowI & 0xffffu;
					}
					++j;
				} while (j < rowTotal);
				j = i + 1;
			}
			i = j;
		} while (j < rowTotal);
	}

	if (rowCount == 0) {
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}
		FlightText_SetCursor(0, ((uint16_t)g_hudMfdPaneHeight >> 1) - (uint8_t)g_flightFontLineHeight);
		FlightText_SetColor(0x43u);
		FlightText_DrawStringCentered(g_strMfdStrings[MFD_STRING_NO_ENEMY_FGS]);
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(0, 0);
		} else {
			FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
			if (mfdSide == 1) {
				Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0, 5u,
									  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
									  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
									  (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
			} else {
				Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0,
									  (uint16_t)(g_screenWidth - g_hudMfdPaneWidth),
									  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
									  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
									  (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
			}
		}
		return;
	}

	lineStep = (uint8_t)g_flightFontLineHeight - (int)(g_flightHudScaleFactor * -2.0f);
	paneWidth = (uint16_t)g_hudMfdPaneWidth;
	bodyBottomY = (int16_t)g_hudMfdPaneHeight;
	if (g_useHardware3D) {
		bodyBottomY -= lineStep;
	}

	if ((mfdSide == 1 && g_mfdLeftNeedsRedraw != 0) || (mfdSide == 2 && g_mfdRightNeedsRedraw != 0)) {
		if (mfdSide == 1) {
			g_mfdFlightGroupsPageState.leftTopRowIndex = 0;
			g_mfdLeftNeedsRedraw = 0;
		}
		if (mfdSide == 2) {
			g_mfdFlightGroupsPageState.rightTopRowIndex = 0;
			g_mfdRightNeedsRedraw = 0;
		}
		g_mfdFlightGroupsPageState.topRowIndex = 0;
		needsRedraw = 1;
		if (!g_useHardware3D) {
			FlightText_SetClipRect(0, 0, paneWidth, bodyBottomY);
			g_flightFillClipRectFn();
		}
	} else if ((uint16_t)g_players[g_localPlayer].regionIndex !=
			   (uint16_t)g_mfdFlightGroupsSelectedRowCache) {
		if (mfdSide == 1) {
			g_mfdFlightGroupsPageState.leftTopRowIndex = 0;
		}
		if (mfdSide == 2) {
			g_mfdFlightGroupsPageState.rightTopRowIndex = 0;
		}
		g_mfdFlightGroupsPageState.topRowIndex = 0;
		needsRedraw = 1;
		g_mfdFlightGroupsSelectedRowCache = (int16_t)g_players[g_localPlayer].regionIndex;
	}

	FlightText_SetColor(0x43u);
	FlightText_SetClipRect(0, 0, paneWidth, bodyBottomY);
	FlightText_SetCursor(0, 0);
	FlightText_DrawString(g_strOverlayStrings[13]);
	FlightText_SetCursor(g_mfdFlightGroupsShieldHullHeaderX, 0);
	FlightText_SetScratch(g_strPanelStrings[PANEL_STRING_HUD_S]);
	FlightText_AppendScratchString("/");
	FlightText_AppendScratchString(g_strPanelStrings[PANEL_STRING_HUD_H]);
	FlightText_DrawString(g_flightTextScratchBuffer);
	FlightText_SetCursor(g_mfdFlightGroupsTargetColumnX, 0);
	FlightText_DrawString(g_strOverlayStrings[14]);
	FlightText_SetCursor(g_mfdFlightGroupsStatusColumnX, 0);
	FlightText_DrawString(g_strOverlayStrings[15]);
	FlightText_SetClipRect(0, lineStep, paneWidth, bodyBottomY);

	if (g_mfdFlightGroupsPageState.cachedRowCount != rowCount) {
		if (g_mfdFlightGroupsPageState.topRowIndex != 0) {
			if (rowCount < g_mfdFlightGroupsPageState.cachedRowCount) {
				if (mfdSide == 1) {
					g_mfdFlightGroupsPageState.leftTopRowIndex +=
						rowCount - g_mfdFlightGroupsPageState.cachedRowCount;
					g_mfdFlightGroupsPageState.topRowIndex = g_mfdFlightGroupsPageState.leftTopRowIndex;
				} else if (mfdSide == 2) {
					g_mfdFlightGroupsPageState.rightTopRowIndex +=
						rowCount - g_mfdFlightGroupsPageState.cachedRowCount;
					g_mfdFlightGroupsPageState.topRowIndex = g_mfdFlightGroupsPageState.leftTopRowIndex;
				}
			} else if (rowCount > g_mfdFlightGroupsPageState.cachedRowCount) {
				if (mfdSide == 1) {
					g_mfdFlightGroupsPageState.leftTopRowIndex +=
						rowCount - g_mfdFlightGroupsPageState.cachedRowCount;
					g_mfdFlightGroupsPageState.topRowIndex = g_mfdFlightGroupsPageState.leftTopRowIndex;
				}
				if (mfdSide == 2) {
					g_mfdFlightGroupsPageState.rightTopRowIndex +=
						rowCount - g_mfdFlightGroupsPageState.cachedRowCount;
					g_mfdFlightGroupsPageState.topRowIndex = g_mfdFlightGroupsPageState.leftTopRowIndex;
				}
			}
		}
		if (!g_useHardware3D) {
			FlightText_SetClipRect(0, lineStep, paneWidth, bodyBottomY);
			g_flightFillClipRectFn();
		}
		g_mfdFlightGroupsPageState.cachedRowCount = rowCount;
		needsRedraw = 1;
	}

	if (mfdSide == g_players[g_localPlayer].mfd.activeIndex) {
		switch (g_currentActionKey) {
			case MFD_FLIGHT_GROUPS_SCROLL_DOWN_KEY:
				if (rowCount > 1) {
					if (mfdSide == 1) {
						if (g_mfdFlightGroupsPageState.topRowIndex <
							rowTotal - (bodyBottomY - lineStep) / lineStep) {
							++g_mfdFlightGroupsPageState.leftTopRowIndex;
							g_mfdFlightGroupsPageState.topRowIndex =
								g_mfdFlightGroupsPageState.leftTopRowIndex;
						}
					} else if (mfdSide == 2) {
						if (g_mfdFlightGroupsPageState.topRowIndex <
							rowTotal - (bodyBottomY - lineStep) / lineStep) {
							++g_mfdFlightGroupsPageState.rightTopRowIndex;
							g_mfdFlightGroupsPageState.topRowIndex =
								g_mfdFlightGroupsPageState.rightTopRowIndex;
						}
					}
				}
				needsRedraw = 1;
				break;

			case MFD_FLIGHT_GROUPS_SCROLL_UP_KEY:
				if (g_mfdFlightGroupsPageState.topRowIndex != 0) {
					if (mfdSide == 1) {
						--g_mfdFlightGroupsPageState.leftTopRowIndex;
						g_mfdFlightGroupsPageState.topRowIndex = g_mfdFlightGroupsPageState.leftTopRowIndex;
					} else if (mfdSide == 2) {
						--g_mfdFlightGroupsPageState.rightTopRowIndex;
						g_mfdFlightGroupsPageState.topRowIndex = g_mfdFlightGroupsPageState.rightTopRowIndex;
					}
				}
				needsRedraw = 1;
				break;
		}
	}

	if ((int16_t)g_playerFlightTransientTimers[g_localPlayer].field_0C <= 0) {
		g_playerFlightTransientTimers[g_localPlayer].field_0C = 472;
		needsRedraw = 1;
	}

	visibleRows = (bodyBottomY - lineStep) / lineStep;
	lastVisibleRow = g_mfdFlightGroupsPageState.topRowIndex + visibleRows;
	if (lastVisibleRow > rowCount) {
		if (g_mfdFlightGroupsPageState.topRowIndex != 0) {
			--g_mfdFlightGroupsPageState.topRowIndex;
		}
		lastVisibleRow = g_mfdFlightGroupsPageState.topRowIndex + visibleRows;
	}

	if (needsRedraw || g_useHardware3D) {
		uint16_t y;

		y = lineStep;
		FlightText_SetClipRect(0, lineStep, paneWidth, bodyBottomY);
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}

		{
			int rowIndex;

			for (rowIndex = 0; rowIndex < rowTotal; ++rowIndex) {
				uint16_t objectIdx;
				const char* rowColor;
				MobileObject* mobj;
				int hullPct;
				int playerOwnerIdx;

				FlightText_SetColor(0x43u);
				if (rowIndex < (uint16_t)g_mfdFlightGroupsPageState.topRowIndex ||
					rowIndex > (uint16_t)lastVisibleRow) {
					continue;
				}

				objectIdx = (uint16_t)rows[rowIndex];
				rowColor = &g_mfdCraftListStatusLetters[rows[rowIndex] >> 24];

				FlightText_SetColor((uint8_t)*rowColor);
				Mfd_BuildScratchCraftListName(objectIdx, g_localPlayer, 1);
				FlightText_SetCursor(0, y);
				FlightText_TruncateStringToWidth(NULL, (unsigned int)g_mfdFlightGroupsNameColumnWidth);
				FlightText_DrawString(g_flightTextScratchBuffer);

				mobj = g_objectTable[objectIdx].mobj;
				hullPct = 0;

				if (mobj != NULL) {
					craft = mobj->pCraft;
#ifdef XWA_MODERN
					if (craft == NULL) {
						y += lineStep;
						continue;
					}
#endif

					FlightText_SetCursor(g_mfdFlightGroupsShieldHullValueX, y);
					if (craft != NULL && craft->craftState != CRAFT_STATE_DYING &&
						craft->craftState != CRAFT_STATE_DESTROYED) {
						int avgShield;
						int maxShield;

						avgShield = (craft->shieldRear + craft->shieldFront) / 2;
						maxShield = Craft_GetObjectMaxShield(objectIdx);
						if (avgShield != 0 && maxShield != 0) {
							shieldPct = (uint16_t)MATH2_percentage((uint32_t)avgShield, (uint32_t)maxShield) /
										655 * 2;
						} else {
							shieldPct = 0;
						}
						if (shieldPct <= 20) {
							FlightText_SetColor(0x4au);
						} else if (shieldPct <= 50) {
							FlightText_SetColor(0x4eu);
						} else {
							FlightText_SetColor(0x46u);
						}
						if ((int8_t)craft->iffVisibility[(uint16_t)g_players[g_localPlayer].playerIff] >= 0) {
							FlightText_DrawDecimalNumber((uint16_t)shieldPct, 3u, 1u);
						} else {
							FlightText_SetColor(0x46u);
							FlightText_DrawString("???");
						}
					}

					FlightText_SetColor((uint8_t)*rowColor);
					g_flightDrawCharFn('/');
					FlightText_SetCursor(
						g_mfdFlightGroupsShieldHullValueX + FlightText_MeasureStringWidth("200/"), y);
					if (craft->craftState != CRAFT_STATE_DYING &&
						craft->craftState != CRAFT_STATE_DESTROYED) {
						if ((uint32_t)craft->hullDamage > (uint32_t)craft->hullMax) {
							hullPct = 1;
						} else {
							hullPct =
								(uint16_t)MATH2_percentage((uint32_t)(craft->hullMax - craft->hullDamage),
														   (uint32_t)craft->hullMax) /
								655;
							if (hullPct == 0) {
								hullPct = 100;
							}
						}
					}

					if ((int8_t)craft->iffVisibility[(uint16_t)g_players[g_localPlayer].playerIff] >= 0) {
						if (hullPct != 0) {
							FlightText_FormatScratchInt(hullPct);
							if (hullPct <= 20) {
								FlightText_SetColor(0x4au);
								FlightText_DrawString(g_flightTextScratchBuffer);
							} else if (shieldPct <= 50) {
								FlightText_SetColor(0x4eu);
								FlightText_DrawString(g_flightTextScratchBuffer);
							} else {
								FlightText_SetColor(0x46u);
								FlightText_DrawString(g_flightTextScratchBuffer);
							}
						}
					} else {
						FlightText_SetColor(0x46u);
						FlightText_DrawString("???");
					}

					FlightText_SetColor((uint8_t)*rowColor);
					FlightText_SetCursor(g_mfdFlightGroupsTargetColumnX, y);
					playerOwnerIdx = g_objectTable[objectIdx].playerOwnerIdx;
					if (playerOwnerIdx != -1) {
						if ((int8_t)craft->iffVisibility[(uint16_t)g_players[g_localPlayer].playerIff] >= 0) {
							uint16_t targetObjIdx;

							targetObjIdx = (uint16_t)g_players[playerOwnerIdx].currentTargetObjectIdx;
							if (targetObjIdx != 0xffffu && targetObjIdx >= g_activeRegionObjectSlotStart &&
								targetObjIdx < g_activeRegionCraftObjectSlotEnd &&
								g_objectTable[targetObjIdx].mobj != NULL) {
								Hud_AppendObjectDisplayName(targetObjIdx, 7);
							} else {
								FlightText_SetScratch(g_strComponentStrings[32]);
							}
						} else {
							FlightText_SetScratch("?????");
						}
					} else if ((int8_t)craft->iffVisibility[(uint16_t)g_players[g_localPlayer].playerIff] >=
							   0) {
						AiController* ai;
						uint16_t targetObjIdx;

						ai = pai_GetEffectiveAIController(craft);
						targetObjIdx = ai->targetObjIdx;
						if (targetObjIdx != 255u && targetObjIdx != 0xffffu && targetObjIdx < 0x8000u) {
							Hud_AppendObjectDisplayName(targetObjIdx, 7);
						} else {
							FlightText_SetScratch(g_strComponentStrings[32]);
						}
					} else {
						FlightText_SetScratch("?????");
					}
					FlightText_TruncateStringToWidth(NULL, (unsigned int)g_mfdFlightGroupsTargetColumnWidth);
					FlightText_DrawString(g_flightTextScratchBuffer);
				}

				FlightText_SetCursor(g_mfdFlightGroupsStatusColumnX, y);
				{
					int inspectUnknown;
					int destroy;
					int disable;
					int inspect;
					int board;
					int capture;
					int specialGoal;
					unsigned int flightGroupIdx;
					int statusStringIdx;
					CraftData* statusCraft;
					const PlayerData* statusPlayer;

					statusStringIdx = 0;
					statusCraft = craft;
					statusPlayer = &g_players[g_localPlayer];
					if (objectIdx < (uint16_t)g_projectileObjectSlotStart ||
						objectIdx >= (uint16_t)g_projectileObjectSlotEnd) {
						if (objectIdx < (uint16_t)g_activeRegionObjectSlotStart ||
							objectIdx >= (uint16_t)g_activeRegionCraftObjectSlotEnd) {
							statusCraft = NULL;
						} else {
							statusCraft = g_objectTable[objectIdx].mobj->pCraft;
						}

						flightGroupIdx = g_objectTable[objectIdx].flightGroupIdx;
						if (flightGroupIdx <= (uint16_t)(int16_t)g_missionHeader.numFlightGroups) {
							inspectUnknown = 0;
							destroy = 0;
							disable = 0;
							inspect = 0;
							board = 0;
							capture = 0;
							specialGoal = 0;

							{
								uint16_t goalIdx;

								for (goalIdx = 0; goalIdx < 8u; ++goalIdx) {
									const XwaFlightGroupGoalPayload* goal;

									goal = &g_missionFlightGroups[flightGroupIdx].fg.fgGoals[goalIdx].payload;
									if (goal->enabledForTeam[(uint16_t)statusPlayer->playerIff] != 0 &&
										goal->argument == 0 &&
										g_missionFgStats[flightGroupIdx]
												.goalState[8u * (uint16_t)statusPlayer->playerIff +
														   goalIdx] == 4) {
										if (goal->amount == 6) {
											if (g_missionFgStats[flightGroupIdx].specialCargoOutcome[8] ==
												0) {
												inspectUnknown = 1;
											}
											specialGoal = 1;
										}

										if (goal->condition == 2) {
											destroy = 1;
										} else if (goal->condition == 3) {
											disable = 1;
										} else if (goal->condition == 8) {
											inspect = 1;
										} else if (goal->condition == 5) {
											inspectUnknown = 1;
										} else if (goal->condition == 4) {
											board = 1;
										} else if (goal->condition == 6) {
											capture = 1;
										}
									}
								}
							}

							{
								uint16_t pairIdx;

								for (pairIdx = 0; pairIdx < 2u; ++pairIdx) {
									uint16_t triggerIdx;

									for (triggerIdx = 0; triggerIdx < 2u; ++triggerIdx) {
										const XwaTrigger* trigger;

										trigger = &g_missionGlobalGoals[(uint16_t)statusPlayer->playerIff][0]
													   .triggerPairs[pairIdx]
													   .triggers[triggerIdx];
										if (trigger->condition != 10 &&
											Mission_FlightGroupMatchesTriggerVariable(
												flightGroupIdx,
												(MissionTriggerVariableType)trigger->variableType,
												trigger->variable)) {
											if (trigger->condition == 2) {
												destroy = 1;
											} else if (trigger->condition == 3) {
												disable = 1;
											} else if (trigger->condition == 8) {
												inspect = 1;
											} else if (trigger->condition == 5) {
												inspectUnknown = 1;
											} else if (trigger->condition == 4) {
												board = 1;
											} else if (trigger->condition == 6) {
												capture = 1;
											}
										}
									}
								}
							}

							if (objectIdx >= (uint16_t)g_activeRegionObjectSlotStart &&
								objectIdx < (uint16_t)g_activeRegionCraftObjectSlotEnd) {
								int activeInspect;

								if (inspectUnknown &&
									(int8_t)statusCraft->iffVisibility[(uint16_t)statusPlayer->playerIff] >
										0) {
									inspectUnknown = 0;
								}

								if (board || capture) {
									activeInspect = 1;
									if (g_objectTable[objectIdx].mobj->speed == 0) {
										activeInspect = inspect;
									}
									if (specialGoal &&
										g_missionFlightGroups[flightGroupIdx].fg.specialCargoCraft !=
											statusCraft->waveNumber) {
										board = 0;
										capture = 0;
									}
								} else {
									activeInspect = inspect;
								}

								if (activeInspect && specialGoal &&
									g_missionFlightGroups[flightGroupIdx].fg.specialCargoCraft !=
										statusCraft->waveNumber) {
									activeInspect = 0;
								}
								if (destroy && specialGoal &&
									g_missionFlightGroups[flightGroupIdx].fg.specialCargoCraft !=
										statusCraft->waveNumber) {
									destroy = 0;
								}
								inspect = activeInspect;
							}

							if (inspectUnknown) {
								statusStringIdx = 16;
							} else if (inspect) {
								if (board) {
									statusStringIdx = 20;
								} else {
									statusStringIdx = capture ? 21 : 18;
								}
							} else if (board) {
								statusStringIdx = 20;
							} else if (capture) {
								statusStringIdx = 21;
							} else if (destroy) {
								statusStringIdx = 17;
							} else if (disable) {
								statusStringIdx = 19;
							}
						}
					}

					if ((int8_t)craft->iffVisibility[(uint16_t)g_players[g_localPlayer].playerIff] >= 0) {
						if (statusStringIdx != 0) {
							FlightText_SetScratch(g_strOverlayStrings[statusStringIdx]);
							FlightText_TruncateStringToWidth(
								NULL, (unsigned int)g_mfdFlightGroupsStatusColumnWidth);
							FlightText_DrawString(g_flightTextScratchBuffer);
						} else {
							FlightText_DrawString(g_strComponentStrings[32]);
						}
					} else {
						FlightText_DrawString("??????");
					}
				}

				y += lineStep;
			}
		}

		if (mfdSide == 1) {
			g_mfdFlightGroupsPageState.leftTextTopY = (uint16_t)y;
		} else {
			g_mfdFlightGroupsPageState.rightTextTopY = (uint16_t)y;
		}
	}

	if (mfdSide == 1 && g_players[g_localPlayer].mfd.page[1] == g_players[g_localPlayer].mfd.page[2]) {
		g_mfdFlightGroupsPageState.mirrorRedrawPending = 1;
	}
	FlightText_SetClearLineBackground(0);
	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
		if (mfdSide == 1) {
			Blit16ToFlightSurface(
				mfdSurface, g_flightColorEscapeBypassChar, 0, 0, (uint16_t)g_hudMfdTextInsetX,
				(uint16_t)(g_screenHeight - g_hudMfdPaneHeight), (uint16_t)g_hudMfdPaneWidth,
				(uint16_t)g_hudMfdPaneHeight, (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
		} else {
			Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0,
								  (uint16_t)(g_screenWidth - g_hudMfdPaneWidth),
								  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
								  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
								  (uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
		}
	}
}

// FUNCTION: XWA 0x4C28C0
void Mfd_BuildScratchCraftListName(uint16_t objectIdx, int viewerPlayerIdx, char includeIffColor) {
	int objectIndex;
	MobileObject* mobj;
	uint16_t craftNumber;
	CraftData* craft;
	uint16_t flightGroupIdx;
	uint16_t groupNumber;
	int8_t iff;
	char numberSeparator;

	g_flightTextScratchBuffer[0] = '\0';

	objectIndex = objectIdx;
	mobj = g_objectTable[objectIndex].mobj;
	if (mobj != NULL && mobj->state == 0) {

		craft = mobj->pCraft;
		flightGroupIdx = g_objectTable[objectIndex].flightGroupIdx;
		if (includeIffColor) {
			FlightText_AppendScratchChar((char)0xfe);
			iff = g_objectTable[objectIndex].mobj->iff;
			if (iff == 0) {
				FlightText_AppendScratchChar('R');
			} else if (iff == 1 || iff == 4) {
				FlightText_AppendScratchChar('J');
			} else if (iff == 2) {
				FlightText_AppendScratchChar('F');
			} else if (iff == 5) {
				FlightText_AppendScratchChar('V');
			} else {
				FlightText_AppendScratchChar('N');
			}
		}

		if ((int8_t)craft->iffVisibility[(uint16_t)g_players[viewerPlayerIdx].playerIff] >= 0) {
			FlightText_AppendScratchString(g_missionFlightGroups[flightGroupIdx].fg.name);
			craftNumber = (uint16_t)Hud_MissionFG_GetCraftNumberIfShown(flightGroupIdx, craft);
			numberSeparator = ' ';
		} else {
			FlightText_AppendScratchString(g_strPanelStrings[PANEL_STRING_NAME_G]);
			groupNumber = (uint16_t)(flightGroupIdx + 1);
			if (groupNumber >= 10) {
				int tensDigit;
				int onesDigit;

				tensDigit = groupNumber / 10;
				onesDigit = groupNumber % 10;
				FlightText_AppendScratchChar((char)('0' + tensDigit));
				FlightText_AppendScratchChar((char)('0' + onesDigit));
			} else {
				FlightText_AppendScratchChar((char)('0' + groupNumber));
			}
			numberSeparator = '-';
			craftNumber = (uint16_t)(craft->waveNumber + 1);
		}

		if (craftNumber != 0) {
			FlightText_AppendScratchChar(numberSeparator);
			if (craftNumber >= 10) {
				int tensDigit;
				int onesDigit;

				tensDigit = craftNumber / 10;
				onesDigit = craftNumber % 10;
				FlightText_AppendScratchChar((char)('0' + tensDigit));
				FlightText_AppendScratchChar((char)('0' + onesDigit));
			} else {
				FlightText_AppendScratchChar((char)('0' + craftNumber));
			}
		}
	}
}

// FUNCTION: XWA 0x4C2A90
void Mfd_DrawMapLegendPage(int mfdSide, void* mfdSurface) {
	uint16_t paneWidth;
	uint16_t paneHeight;
	int shouldRedraw;
	int lineStep;
	int y;
	int row;

	shouldRedraw = 0;
	paneWidth = (uint16_t)g_hudMfdPaneWidth;
	paneHeight = (uint16_t)g_hudMfdPaneHeight;

	if (g_useHardware3D) {
		if (mfdSide == 1) {
			FlightText_SetRenderOffset((int16_t)g_hudMfdTextInsetX,
									   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
		} else {
			FlightText_SetRenderOffset((int16_t)(g_screenWidth - g_hudMfdTextInsetX - g_hudMfdPaneWidth),
									   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
		}
	} else {
		FlightSw_SetRenderTarget(mfdSurface, paneWidth, paneHeight, paneWidth * g_flight16bppBytesPerPixel);
	}

	FlightText_SetFontTier(0);
	lineStep = (uint8_t)g_flightFontLineHeight + 2;
	FlightText_SetColor(0x43u);
	FlightText_SetFontTier(0);
	FlightText_SetClipRect(0, 0, paneWidth, paneHeight);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetClearLineBackground(1u);

	if (mfdSide == 2 && g_unusedMfdMapLegendRightRedrawFlag != 0) {
		shouldRedraw = 1;
	}
	if ((mfdSide == 1 && g_mfdLeftNeedsRedraw != 0) || (mfdSide == 2 && g_mfdRightNeedsRedraw != 0)) {
		if (mfdSide == 1) {
			g_mfdLeftNeedsRedraw = 0;
			shouldRedraw = 1;
			if (!g_useHardware3D) {
				g_flightFillClipRectFn();
			}
		}
		if (mfdSide == 2) {
			g_mfdRightNeedsRedraw = 0;
			shouldRedraw = 1;
			if (!g_useHardware3D) {
				g_flightFillClipRectFn();
			}
		}
	}

	if (shouldRedraw || g_useHardware3D) {
		FlightText_SetWordWrap(0);
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}

		y = 10;
		for (row = 0; row < 7; ++row) {
			uint16_t rightColumnX;

			FlightText_SetCursor(0, (int16_t)y);
			FlightText_SetScratch(g_strMapStrings[row]);
			FlightText_DrawString(g_strMapStrings[row]);
			rightColumnX = (uint16_t)(FlightText_MeasureStringWidth(g_strMapStrings[6]) + 5u);
			FlightText_SetCursor((int16_t)rightColumnX, (int16_t)y);
			FlightText_DrawString(g_strMapStrings[row + 7]);
			y += lineStep;
		}
	}

	g_unusedMfdMapLegendRightRedrawFlag = 0;
	FlightText_SetClearLineBackground(0);
	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		uint16_t srcPitchBytes;
		uint16_t dstY;

		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
		srcPitchBytes = (uint16_t)(g_flight16bppBytesPerPixel * g_hudMfdPaneWidth);
		dstY = (uint16_t)(g_screenHeight - g_hudMfdPaneHeight);
		if (mfdSide == 1) {
			Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0, 5u, dstY, paneWidth,
								  paneHeight, srcPitchBytes);
		} else {
			Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0,
								  (uint16_t)(g_screenWidth - g_hudMfdPaneWidth), dstY, paneWidth, paneHeight,
								  srcPitchBytes);
		}
	}
}

// FUNCTION: XWA 0x4C2D70
void Mfd_DrawFilmLeftStatusPage(void) {
	char useElapsedTime;
	int16_t inset;
	uint16_t paneWidth;
	uint16_t paneHeight;
	int16_t lineStep;
	int16_t cursorY;
	uint16_t labelWidth;
	int rowY;
	char** commandText;

	useElapsedTime = 0;
	inset = (int16_t)(int)(g_flightHudScaleFactor * 10.0f);
	paneWidth = (uint16_t)g_hudMfdPaneWidth;
	paneHeight = (uint16_t)g_hudMfdPaneHeight;
	HUD_PANE_PUSH(XWA_HUD_PANE_MFD_LEFT_BODY, 0, g_screenHeight - g_hudMfdPaneHeight, paneWidth, paneHeight);

	if (g_useHardware3D) {
		FlightText_SetRenderOffset((int16_t)g_hudMfdTextInsetX,
								   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
	} else {
		FlightSw_SetRenderTarget(g_hudMfdLeftTexPixels, paneWidth, paneHeight,
								 paneWidth * g_flight16bppBytesPerPixel);
	}

	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetFontTier(0);
	FlightText_SetColor(0x43u);
	FlightText_SetWordWrap(0);
	FlightText_SetShadowEnabled(0);
	lineStep = (uint8_t)g_flightFontLineHeight - (uint16_t)(int)(g_flightHudScaleFactor * -3.0f);

	if (!g_useHardware3D) {
		FlightText_SetClipRect(0, 0, paneWidth, paneHeight);
		g_flightFillClipRectFn();
	}

	FlightText_SetClipRect(inset, inset, paneWidth, paneHeight);
	cursorY = (int16_t)(int)(g_flightHudScaleFactor * 10.0f);
	FlightText_SetCursor(inset, cursorY);
	FlightText_DrawString(g_strPanelStrings[PANEL_STRING_HUD_FILM_MISSION_TIME]);
	labelWidth = FlightText_MeasureStringWidth(g_strPanelStrings[PANEL_STRING_HUD_FILM_MISSION_TIME]);
	FlightText_SetCursor((int16_t)(inset + labelWidth), cursorY);

	if (g_provingGroundsModeActive && !g_yardContext.playerChallengeStates[g_localPlayer].finished) {
		useElapsedTime = 1;
	}
	if (!g_missionTimeLimitActive || useElapsedTime) {
		FlightText_DrawDecimalNumber(g_missionElapsedClock.minutes, 2u, 1u);
	} else {
		FlightText_DrawDecimalNumber(g_missionCountdownClock.minutes, 2u, 2u);
	}
	g_flightDrawCharFn(':');
	if (!g_missionTimeLimitActive || useElapsedTime) {
		FlightText_DrawDecimalNumber(g_missionElapsedClock.seconds, 2u, 2u);
	} else {
		FlightText_DrawDecimalNumber(g_missionCountdownClock.seconds, 2u, 2u);
	}

	if (g_pauseState == 3) {
		uint16_t timeWidth;

		timeWidth = FlightText_MeasureStringWidth(" 00:00 ");
		FlightText_SetCursor((int16_t)(inset + labelWidth + timeWidth), cursorY);
		FlightText_SetColor(0x4Au);
		FlightText_DrawString(g_strPanelStrings[PANEL_STRING_HUD_FILM_FF]);
	}

	rowY = (int)(g_flightHudScaleFactor * 30.0f);
	commandText = g_strFilmCommands;
	do {
		uint16_t keyWidth;

		FlightText_SetCursor(inset, (int16_t)rowY);
		FlightText_SetColor(0x4Au);
		FlightText_DrawString(commandText[0]);
		FlightText_SetColor(0x43u);
		keyWidth = FlightText_MeasureStringWidth("X");
		FlightText_SetCursor((int16_t)(inset - (int)(g_flightHudScaleFactor * -30.0f) + keyWidth),
							 (int16_t)rowY);
		FlightText_DrawString(commandText[1]);
		commandText += 2;
		rowY = (int16_t)(rowY + lineStep);
	} while (commandText < &g_strFilmCommands[10]);

	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
		Blit16ToFlightSurface(g_hudMfdLeftTexPixels, g_flightColorEscapeBypassChar, 0, 0, 5u,
							  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight), (uint16_t)g_hudMfdPaneWidth,
							  (uint16_t)g_hudMfdPaneHeight, g_flight16bppBytesPerPixel * g_hudMfdPaneWidth);
	}
	HUD_PANE_POP();
}

// FUNCTION: XWA 0x4C30D0
void Mfd_DrawFilmRightOptionsPage(void) {
	char redraw;
	int16_t inset;
	uint16_t paneWidth;
	uint16_t paneHeight;
	int lineStep;
	uint16_t cursorY;
	int rowY;
	int optionIndex;

	redraw = 0;
	inset = (int16_t)(g_flightHudScaleFactor * 10.0f);
	paneWidth = (uint16_t)g_hudMfdPaneWidth;
	paneHeight = (uint16_t)g_hudMfdPaneHeight;
	HUD_PANE_PUSH(XWA_HUD_PANE_MFD_RIGHT_BODY, g_screenWidth - g_hudMfdPaneWidth,
				  g_screenHeight - g_hudMfdPaneHeight, paneWidth, paneHeight);

	if (g_useHardware3D) {
		FlightText_SetRenderOffset((int16_t)(g_screenWidth - g_hudMfdTextInsetX - g_hudMfdPaneWidth),
								   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
	} else {
		FlightSw_SetRenderTarget(g_hudMfdRightTexPixels, (uint16_t)g_hudMfdPaneWidth,
								 (uint16_t)g_hudMfdPaneHeight,
								 g_hudMfdPaneWidth * g_flight16bppBytesPerPixel);
	}

	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetFontTier(0);
	FlightText_SetColor(0x43u);
	FlightText_SetWordWrap(0);
	FlightText_SetShadowEnabled(0);
	lineStep = (uint16_t)g_flightFontLineHeight - (int)(g_flightHudScaleFactor * -3.0f);

	if (g_hudElementEnabled[11].enabled) {
		g_hudElementEnabled[11].enabled = 0;
		redraw = 1;
	}

	if (redraw || g_useHardware3D) {
		if (!g_useHardware3D) {
			FlightText_SetClipRect(0, 0, paneWidth, paneHeight);
			g_flightFillClipRectFn();
		}

		FlightText_SetClipRect(inset, inset, paneWidth, paneHeight);

		if (!g_inHangarReady && !g_players[g_localPlayer].mapCameraState &&
			g_players[g_localPlayer].hyperspacePhase == PLAYER_HYPERSPACE_PHASE_NONE) {
			if (g_filmOverlayActive == 1) {
				cursorY = (uint16_t)(int)(g_flightHudScaleFactor * 10.0f);

				if (g_filmOverlayViewState.cameraFocusObjIdx != 0xffff) {
					FlightText_SetCursor(inset, cursorY);
					FlightText_DrawString(g_strPanelStrings[PANEL_STRING_HUD_FILM_FOLLOWING]);
					Hud_AppendObjectDisplayName((uint16_t)g_filmOverlayViewState.cameraFocusObjIdx, 3);
					FlightText_DrawString(g_flightTextScratchBuffer);
					cursorY += (uint8_t)g_flightFontLineHeight;
				}

				if (g_filmOverlayViewState.aimTargetIdx != 0xffff) {
					FlightText_SetColor(0x43u);
					FlightText_SetCursor(inset, cursorY);
					FlightText_DrawString(g_strPanelStrings[PANEL_STRING_HUD_FILM_TRACKING]);
					Hud_AppendObjectDisplayName((uint16_t)g_filmOverlayViewState.aimTargetIdx, 3);
					FlightText_DrawString(g_flightTextScratchBuffer);
				}
			}

			rowY = (int)(g_flightHudScaleFactor * 40.0f);
			optionIndex = 0;
			do {
				FlightText_SetCursor(inset, (uint16_t)rowY);
				FlightText_SetColor(0x4Au);
				if (optionIndex == 0) {
					if (!g_players[g_localPlayer].mapCameraState &&
						g_players[g_localPlayer].hyperspacePhase == PLAYER_HYPERSPACE_PHASE_NONE &&
						!g_inHangarReady) {
						FlightText_DrawString(g_strFilmOptions[0]);
					}
				} else {
					if ((g_missionHeader.body.missionType == XWA_MISSION_TYPE_DEATH_STAR ||
						 g_provingGroundsModeActive) &&
						g_filmOverlayViewState.cameraFocusObjIdx != 0xffff && optionIndex > 1 &&
						optionIndex < 8) {
						FlightText_SetColor(0x41u);
					}
					FlightText_DrawString(g_strFilmOptions[optionIndex]);
				}

				FlightText_SetColor(0x43u);
				FlightText_SetCursor(inset - (int)(g_flightHudScaleFactor * -15.0f) +
										 FlightText_MeasureStringWidth("X"),
									 (uint16_t)rowY);

				++optionIndex;
				if (optionIndex == 1) {
					if (!g_players[g_localPlayer].mapCameraState &&
						g_players[g_localPlayer].hyperspacePhase == PLAYER_HYPERSPACE_PHASE_NONE &&
						!g_inHangarReady) {
						FlightText_DrawString(g_strFilmOptions[1]);
					}
				} else {
					if ((g_missionHeader.body.missionType == XWA_MISSION_TYPE_DEATH_STAR ||
						 g_provingGroundsModeActive) &&
						g_filmOverlayViewState.cameraFocusObjIdx != 0xffff && optionIndex > 1 &&
						optionIndex < 8) {
						FlightText_SetColor(0x41u);
					}
					FlightText_DrawString(g_strFilmOptions[optionIndex]);
				}

				if (!g_filmOverlayActive ||
					(g_filmOverlayViewState.cameraFocusObjIdx == 0xffff && optionIndex == 3)) {
					break;
				}

				rowY += lineStep;
				++optionIndex;
			} while (optionIndex < 14);

			if (g_useHardware3D) {
				FlightText_SetRenderOffset(0, 0);
				HUD_PANE_POP();
				return;
			}
		} else {
			FlightText_SetCursor(0, ((uint16_t)g_hudMfdPaneHeight >> 1) - (uint8_t)g_flightFontLineHeight);
			FlightText_DrawStringCentered(g_strMfdStrings[MFD_STRING_NOT_AVAILABLE]);
			HUD_PANE_POP();
			return;
		}
	}

	{
		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
		{
			uint16_t srcPitchBytes;

			srcPitchBytes = g_hudMfdPaneWidth;
			srcPitchBytes *= g_flight16bppBytesPerPixel;
			Blit16ToFlightSurface(g_hudMfdRightTexPixels, g_flightColorEscapeBypassChar, 0, 0,
								  (uint16_t)(g_screenWidth - g_hudMfdPaneWidth),
								  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
								  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight, srcPitchBytes);
		}
	}
	HUD_PANE_POP();
}

// FUNCTION: XWA 0x4C3550
void Mfd_DrawCommandMenuPage(int mfdSide, void* mfdSurface) {
	int altViewObjectIdx;
	int menuRow;
	int menuItemBase;
	int headerLineY;
	int numberValue;
	char isMainMenu;
	unsigned int itemCount;
	int targetSlot;
	int cursorY;
	char* primaryLabel;
	unsigned int drawIndex;

	menuItemBase = 0;
	isMainMenu = 0;
	headerLineY = 0;
	numberValue = 0;

	if (g_players[g_localPlayer].mapCameraState) {
		altViewObjectIdx = g_players[g_localPlayer].altViewObjectIdx;
	} else {
		altViewObjectIdx = g_players[g_localPlayer].objectIndex;
	}

	if (g_useHardware3D) {
		if (mfdSide == 1) {
			FlightText_SetRenderOffset((int16_t)g_hudMfdTextInsetX,
									   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
		} else {
			FlightText_SetRenderOffset((int16_t)(g_screenWidth - g_hudMfdTextInsetX - g_hudMfdPaneWidth),
									   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
		}
	} else {
		FlightSw_SetRenderTarget(mfdSurface, (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
								 (uint16_t)(g_hudMfdPaneWidth * g_flight16bppBytesPerPixel));
	}

	if (g_players[g_localPlayer].hyperspacePhase != PLAYER_HYPERSPACE_PHASE_NONE) {
		if (!g_useHardware3D) {
			g_flightFillClipRectFn();
		}
		FlightText_SetClipRect(0, 0, (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight);
		FlightText_SetFontTier(0);
		FlightText_SetColor(0x43u);
		FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
		cursorY = (uint16_t)g_hudMfdPaneHeight;
		cursorY >>= 1;
		cursorY -= g_flightFontLineHeight;
		FlightText_SetCursor(0, (int16_t)cursorY);
		FlightText_DrawStringCentered(g_strMfdStrings[MFD_STRING_NOT_AVAILABLE]);
		if (g_useHardware3D) {
			FlightText_SetRenderOffset(0, 0);
		} else {
			FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
			if (mfdSide == 1) {
				Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0, 5u,
									  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
									  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
									  (uint16_t)(g_flight16bppBytesPerPixel * g_hudMfdPaneWidth));
			} else {
				Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0,
									  (uint16_t)(g_screenWidth - g_hudMfdPaneWidth),
									  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
									  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
									  (uint16_t)(g_flight16bppBytesPerPixel * g_hudMfdPaneWidth));
			}
		}
		return;
	}

	menuRow = g_players[g_localPlayer].mfd.menuRow;
	if (menuRow == 0) {
		isMainMenu = 1;
		numberValue = 1;
		itemCount = g_players[g_localPlayer].mfdCommandMenuItemCount[0];
	} else {
		if (menuRow <= 8) {
			itemCount = (unsigned int)g_players[g_localPlayer].mfdCommandMenuItemCount[menuRow] + 1u;
		} else {
			itemCount = (unsigned int)g_mfdCommandSubMenuItemCount[menuRow / 10] + 1u;
		}
	}

	for (primaryLabel = &g_mfdCommandPrimaryTargetLabels[1][0], targetSlot = 1;
		 primaryLabel <= &g_mfdCommandPrimaryTargetLabels[6][0]; primaryLabel += 30, ++targetSlot) {
		if (g_players[g_localPlayer].mfd.commandMenu.primaryTargetObjIdx[targetSlot] != 0xffff) {
			Mfd_BuildScratchCraftListName(
				(uint16_t)g_players[g_localPlayer].mfd.commandMenu.primaryTargetObjIdx[targetSlot],
				g_localPlayer, 0);
			strcpy(primaryLabel, g_flightTextScratchBuffer);
		}
	}

	FlightText_SetClipRect(0, 0, (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight);
	FlightText_SetCursor(0, 0);
	FlightText_SetFontTier(0);
	FlightText_SetColor(0x43u);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	if (!g_useHardware3D) {
		g_flightFillClipRectFn();
	}

	if (menuRow <= 8) {
		const char* title;

		if (menuRow == 0) {
			title = g_strFlightCmdMainMenu[0];
		} else {
			if (menuRow <= 6) {
				title = g_mfdCommandPrimaryTargetLabels[menuRow];
			} else {
				title = g_strFlightCmdMainMenu[menuRow];
			}
		}

		FlightText_DrawStringCentered(title);
		if (menuRow != 0 && menuRow <= 6) {
			unsigned int objectIdx;

			objectIdx = (unsigned int)g_players[g_localPlayer].mfd.commandMenu.primaryTargetObjIdx[menuRow];
			if ((int)objectIdx == altViewObjectIdx) {
				headerLineY = g_flightFontLineHeight;
				FlightText_SetCursor(0, (int16_t)g_flightFontLineHeight);
				FlightText_DrawStringCentered(g_strMfdStrings[MFD_STRING_PLAYER_LABEL]);
			} else {
				headerLineY = g_flightFontLineHeight;
				Mfd_DrawCommandObjectOrderLine(objectIdx, 0, (int16_t)g_flightFontLineHeight);
			}
		}
	} else {
		if (g_players[g_localPlayer].mfd.menuRow <= 40) {
			if (g_players[g_localPlayer].mfd.commandMenu.selectedTargetSlot == 7) {
				FlightText_SetScratch(g_strFlightCmdMainMenu[7]);
				FlightText_AppendScratchString(" : ");
				FlightText_AppendScratchString(g_strFlightCmdSubMenu[(menuRow / 10) - 1]);
				FlightText_DrawStringCentered(g_flightTextScratchBuffer);
			} else {
				FlightText_SetScratch(
					g_mfdCommandPrimaryTargetLabels[g_players[g_localPlayer]
														.mfd.commandMenu.selectedTargetSlot]);
				FlightText_AppendScratchString(" : ");
				FlightText_AppendScratchString(g_strFlightCmdSubMenu[(menuRow / 10) - 1]);
				FlightText_DrawStringCentered(g_flightTextScratchBuffer);
				headerLineY = g_flightFontLineHeight;
				Mfd_DrawCommandObjectOrderLine(
					(unsigned int)g_players[g_localPlayer]
						.mfd.commandMenu
						.primaryTargetObjIdx[g_players[g_localPlayer].mfd.commandMenu.selectedTargetSlot],
					0, (int16_t)g_flightFontLineHeight);
			}
		} else {
			FlightText_SetScratch(g_mfdCommandSecondaryTargetLabels[g_players[g_localPlayer]
																		.mfd.commandMenu.selectedTargetSlot]);
			FlightText_DrawStringCentered(g_flightTextScratchBuffer);
			headerLineY = g_flightFontLineHeight;
			Mfd_DrawCommandObjectOrderLine(
				(unsigned int)g_players[g_localPlayer]
					.mfd.commandMenu
					.secondaryTargetObjIdx[g_players[g_localPlayer].mfd.commandMenu.selectedTargetSlot],
				0, (int16_t)g_flightFontLineHeight);
		}
	}

	if (isMainMenu) {
		menuItemBase = 1;
	}

	if (menuRow == 8) {
		unsigned int targetSlot;

		menuItemBase = g_players[g_localPlayer].mfdCommandMenuItemCount[8] - 1;
		for (targetSlot = 0; targetSlot < g_players[g_localPlayer].mfd.commandMenu.secondaryTargetCount;
			 ++targetSlot) {
			Hud_AppendObjectDisplayName(
				(uint16_t)g_players[g_localPlayer].mfd.commandMenu.secondaryTargetObjIdx[targetSlot], 3);
			strcpy(g_mfdCommandSecondaryTargetLabels[targetSlot], g_flightTextScratchBuffer);
		}
	}

	if (menuRow > 10) {
		menuItemBase = g_mfdCommandSubMenuFirstItemIndex[(menuRow - 10) / 10];
	}

	cursorY = headerLineY + 2 * g_flightFontLineHeight;
	primaryLabel = &g_mfdCommandPrimaryTargetLabels[menuItemBase][0];
	for (drawIndex = 0; drawIndex < itemCount; ++drawIndex) {
		if (drawIndex == g_players[g_localPlayer].mfd.menuItem) {
			FlightText_SetColor(0x46u);
		} else if (menuRow == 0) {
			if (drawIndex < 6u) {
				if (g_players[g_localPlayer].mfd.commandMenu.targetSlotValid[drawIndex + 1u] == 1) {
					FlightText_SetColor(g_mfdCommandNodeSwitchColorChar);
				} else {
					FlightText_SetColor(0x41u);
				}
			} else {
				if (drawIndex == 6u && g_players[g_localPlayer].mfd.commandMenu.commandableTargetCount < 2u) {
					FlightText_SetColor(0x41u);
				} else {
					FlightText_SetColor(g_mfdCommandNodeSwitchColorChar);
				}
				if (drawIndex == 7u) {
					FlightText_SetColor(0x41u);
				}
				if (drawIndex == 8u) {
					if (g_players[g_localPlayer].mfd.reinforcementCommandAvailable) {
						FlightText_SetColor(g_mfdCommandNodeSwitchColorChar);
					} else {
						FlightText_SetColor(0x41u);
					}
				}
			}
		} else if (menuRow < 7 &&
				   g_players[g_localPlayer].mfd.commandMenu.primaryTargetObjIdx[menuRow] ==
					   altViewObjectIdx &&
				   numberValue != 0 &&
				   !Mfd_IsCommandMenuItemAvailable((uint16_t)g_localPlayer, (uint16_t)menuRow,
												   (int16_t)(menuItemBase + 1))) {
			FlightText_SetColor(0x41u);
		} else {
			FlightText_SetColor(g_mfdCommandNodeSwitchColorChar);
		}

		{
			int numberX;

			numberX = g_mfdCommandMenuNumberX;
			FlightText_SetCursor((int16_t)numberX, (int16_t)cursorY);
			FlightText_DrawDecimalNumber((uint16_t)numberValue++, 1u, 1u);
			numberX += FlightText_MeasureStringWidth("0 ");
			FlightText_SetCursor((int16_t)numberX, (int16_t)cursorY);
			FlightText_DrawString("--");
			FlightText_SetCursor((int16_t)g_mfdCommandMenuTextX, (int16_t)cursorY);
		}

		if (numberValue == 1) {
			FlightText_DrawString(g_strMfdStrings[MFD_STRING_BACK_TO_MAIN]);
		} else if (isMainMenu) {
			const char* text;
			int drawnMenuItem;

			if (primaryLabel <= &g_mfdCommandPrimaryTargetLabels[6][0]) {
				text = primaryLabel;
			} else {
				text = g_strFlightCmdMainMenu[menuItemBase];
			}
			++menuItemBase;
			primaryLabel += 30;
			FlightText_DrawString(text);
			drawnMenuItem = menuItemBase - 1;
			if (drawnMenuItem <= 6 &&
				g_players[g_localPlayer].mfd.commandMenu.primaryTargetObjIdx[drawnMenuItem] ==
					altViewObjectIdx) {
				FlightText_DrawString(g_strMfdStrings[MFD_STRING_PLAYER_LABEL]);
			}
		} else if (menuRow <= 0 || menuRow > 7) {
			const char* text;

			if (menuRow == 8) {
				if (drawIndex != 0) {
					text = g_mfdCommandSecondaryTargetLabels[drawIndex - 1u];
				} else {
					text = g_strFlightCmdMenuItems[0];
				}
				FlightText_DrawString(text);
			} else {
				text = g_strFlightCmdSubMenuItems[menuItemBase];
				++menuItemBase;
				primaryLabel += 30;
				FlightText_DrawString(text);
			}
		} else {
			const char* text;

			if (menuRow < 7 &&
				g_players[g_localPlayer].mfd.commandMenu.primaryTargetObjIdx[menuRow] == altViewObjectIdx) {
				text = g_strFlightCmdMenuItems[menuItemBase + 1];
			} else {
				text = g_strFlightCmdSubMenu[menuItemBase];
			}
			++menuItemBase;
			primaryLabel += 30;
			FlightText_DrawString(text);
		}

		cursorY += g_flightFontLineHeight + g_mfdCommandMenuLineExtraSpacingY;
	}

	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
	} else {
		FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
		if (mfdSide == 1) {
			Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0, 5u,
								  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
								  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
								  (uint16_t)(g_flight16bppBytesPerPixel * g_hudMfdPaneWidth));
		} else {
			Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0,
								  (uint16_t)(g_screenWidth - g_hudMfdPaneWidth),
								  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight),
								  (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
								  (uint16_t)(g_flight16bppBytesPerPixel * g_hudMfdPaneWidth));
		}
	}
}

// FUNCTION: XWA 0x4C3EF0
char Mfd_IsCommandMenuItemAvailable(uint16_t playerIdx, uint16_t menuRow, int16_t menuItem) {
	int viewedObjectIdx;
	uint16_t invalidObjectIdx;

	invalidObjectIdx = 0xffffu;

	viewedObjectIdx = g_players[playerIdx].mapCameraState ? g_players[playerIdx].altViewObjectIdx
														  : g_players[playerIdx].objectIndex;

	if (viewedObjectIdx == invalidObjectIdx) {
		return 0;
	}

	if (menuRow == 0) {
		++menuItem;
		switch ((uint16_t)menuItem) {
			case 1:
			case 2:
			case 3:
			case 4:
			case 5:
			case 6:
				if (g_players[playerIdx].mfd.commandMenu.targetSlotValid[(uint16_t)menuItem] != 0) {
					return 1;
				}
				return 0;
			case 7:
				if (g_players[playerIdx].mfd.commandMenu.commandableTargetCount != 0) {
					return 1;
				}
				return 0;
			case 8:
				return 0;
			case 9:
				if (g_players[playerIdx].mfd.reinforcementCommandAvailable != 0) {
					return 1;
				}
				return 0;
			default:
				return 1;
		}
	}

	if (menuRow >= 6u ||
		g_players[playerIdx].mfd.commandMenu.primaryTargetObjIdx[menuRow] != viewedObjectIdx) {
		return 1;
	}

	{
		ObjectRecord* object;
		CraftData* craft;
		int16_t modelIndex;
		uint16_t objectType;

		object = &g_objectTable[viewedObjectIdx];
		craft = NULL;
		if (object->mobj != NULL) {
			craft = object->mobj->pCraft;
		}

		if (craft == NULL) {
			OutputDebugStringA("NULL Craft data pointer in CheckPlayerMenuItem()!\n");
			return 0;
		}

		objectType = object->objectType;
		if (objectType == OBJ_None) {
			return 0;
		}

		modelIndex = GetModelDefIndexFromType(objectType);
		if ((uint16_t)modelIndex == invalidObjectIdx) {
			return 0;
		}

		switch ((uint16_t)menuItem) {
			case 1:
			case 2:
				if (g_players[playerIdx].currentTargetObjectIdx != invalidObjectIdx &&
					craft->carriedObjectIndex == invalidObjectIdx) {
					return 1;
				}
				return 0;
			case 3:
				if (craft->carriedObjectIndex != invalidObjectIdx) {
					return 1;
				}
				return 0;
			case 4:
#ifdef XWA_MODERN
				/* A mod can give any craft gunner seats. */
				if (XwaGunnerSeats_Count(objectType) >= 0) {
					if (XwaGunnerSeats_Count(objectType) == 0) {
						return 0;
					}
					break;
				}
#endif
				if (g_modelDefs[(uint16_t)modelIndex].turretObjectType[0] == 0) {
					return 0;
				}
				if (g_modelDefs[(uint16_t)modelIndex].turretObjectType[1] == 0) {
					return 0;
				}
				break;
			case 5:
#ifdef XWA_MODERN
				if (XwaGunnerSeats_Count(objectType) >= 0) {
					if (XwaGunnerSeats_Count(objectType) == 0) {
						return 0;
					}
					break;
				}
#endif
				if (g_modelDefs[(uint16_t)modelIndex].turretObjectType[0] == 0 ||
					g_modelDefs[(uint16_t)modelIndex].turretObjectType[1] == 0) {
					return 0;
				}
				break;
			case 6:
				return craft != NULL;
			default:
				break;
		}

		return 1;
	}
}

// FUNCTION: XWA 0x4C40B0
void Mfd_InitCommandMenuRuntimeState(void) {
	int localObjectIdx;
	uint8_t nodeSwitchIndex;
	unsigned playerIdx;
	int16_t numFlightGroups;
	char (*label)[30];
	char** menuText;

	memset(g_mfdCommandPrimaryTargetLabels, 0, sizeof(g_mfdCommandPrimaryTargetLabels));
	memset(g_mfdCommandSecondaryTargetLabels, 0, sizeof(g_mfdCommandSecondaryTargetLabels));

	label = &g_mfdCommandPrimaryTargetLabels[1];
	for (menuText = &g_strFlightCmdMainMenu[1]; menuText <= &g_strFlightCmdMainMenu[6]; ++menuText) {
		strcpy(*label, *menuText);
		++label;
	}

	localObjectIdx = g_players[g_localPlayer].objectIndex;
	nodeSwitchIndex = g_objectTable[localObjectIdx].mobj->nodeSwitchIndex;
	if (nodeSwitchIndex == 0) {
		g_mfdCommandNodeSwitchColorChar = 'J';
	} else if (nodeSwitchIndex == 1) {
		g_mfdCommandNodeSwitchColorChar = 'M';
	} else if (nodeSwitchIndex == 2) {
		g_mfdCommandNodeSwitchColorChar = 'F';
	} else if (nodeSwitchIndex == 3) {
		g_mfdCommandNodeSwitchColorChar = 'R';
	} else {
		g_mfdCommandNodeSwitchColorChar = 'J';
	}

	for (playerIdx = 0; playerIdx < g_activeFlightPlayerCount; ++playerIdx) {
		int16_t fgIdx;

		for (fgIdx = 0; fgIdx < (int16_t)g_missionHeader.numFlightGroups; ++fgIdx) {
			XwaFlightGroup* flightGroup;

			flightGroup = &g_missionFlightGroups[fgIdx].fg;
			if ((flightGroup->arrival[0].triggers[0].condition == 20 &&
				 flightGroup->arrival[0].triggers[0].variable == g_players[playerIdx].playerIff) ||
				(flightGroup->arrival[0].triggers[1].condition == 20 &&
				 flightGroup->arrival[0].triggers[1].variable == g_players[playerIdx].playerIff)) {
				g_players[playerIdx].mfd.reinforcementCommandAvailable = 1;
			}
			if ((flightGroup->arrival[1].triggers[0].condition == 20 &&
				 flightGroup->arrival[1].triggers[0].variable == g_players[playerIdx].playerIff) ||
				(flightGroup->arrival[1].triggers[1].condition == 20 &&
				 flightGroup->arrival[1].triggers[1].variable == g_players[playerIdx].playerIff)) {
				g_players[playerIdx].mfd.reinforcementCommandAvailable = 1;
			}
		}
	}
}

// FUNCTION: XWA 0x4C4200
void Mfd_UpdateCommandMenuTargets(void) {
	unsigned int playerIdx;

	for (playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
		PlayerData* player;
		MfdCommandMenuState* commandMenu;
		int viewedObjectIdx;
		uint32_t objIdx;

		player = &g_players[playerIdx];
		commandMenu = &player->mfd.commandMenu;

		for (objIdx = 0; objIdx < 7; ++objIdx) {
			commandMenu->primaryTargetObjIdx[objIdx] = 0xffff;
		}
		memset(commandMenu->primaryTargetSignature, 0, sizeof(commandMenu->primaryTargetSignature));
		memset(commandMenu->targetSlotValid, 0, sizeof(commandMenu->targetSlotValid));
		commandMenu->commandableTargetCount = 0;
		commandMenu->secondaryTargetCount = 0;
		memset(&player->mfdCommandMenuItemCount[1], 4, 6);

		if (player->connectedFlag != 1) {
			continue;
		}

		Mission_SetActiveRegionObjectRanges(player->regionIndex);
		viewedObjectIdx = player->mapCameraState ? player->altViewObjectIdx : player->objectIndex;
		if (viewedObjectIdx == 0xffff) {
			continue;
		}

		for (objIdx = g_activeRegionObjectSlotStart; objIdx < g_activeRegionCraftObjectSlotEnd; ++objIdx) {
			uint8_t objGlobalUnit;
			CraftData* craft;
			unsigned int targetSlot;

			if (g_objectTable[objIdx].objectType == OBJ_None) {
				continue;
			}

			objGlobalUnit = g_missionFlightGroups[g_objectTable[objIdx].flightGroupIdx].fg.globalUnit;
			if (objGlobalUnit == 0) {
				continue;
			}

			if (g_objectTable[objIdx].playerOwnerIdx != -1 && (int)objIdx != viewedObjectIdx) {
				continue;
			}

			if (objGlobalUnit != g_missionFlightGroups[player->boundFlightGroupIdx].fg.globalUnit ||
				g_missionFlightGroups[player->boundFlightGroupIdx].fg.globalUnit <= 0u) {
				continue;
			}

			Player_CanRadioCommandCraft((uint16_t)objIdx, playerIdx);

			if (g_missionFlightGroups[g_objectTable[objIdx].flightGroupIdx].fg.numberOfWaves != 0 ||
				(craft = g_objectTable[objIdx].mobj->pCraft, targetSlot = craft->craftIndexInGroup,
				 targetSlot > 6)) {
				craft = g_objectTable[objIdx].mobj->pCraft;
				targetSlot = craft->craftIndexInGroup;
				if (targetSlot >
					g_missionGlobalUnitCraftCount[g_missionFlightGroups[player->boundFlightGroupIdx]
													  .fg.globalUnit]) {
					continue;
				}
			}

			if (targetSlot == 0) {
				targetSlot = 1;
			}

			if (craft->craftState != CRAFT_STATE_NORMAL) {
				continue;
			}

			if (g_missionFlightGroups[g_objectTable[viewedObjectIdx].flightGroupIdx].fg.numberOfWaves != 0) {
				XwaFlightGroup* playerFg;

				playerFg = &g_missionFlightGroups[player->boundFlightGroupIdx].fg;
				if (g_missionGlobalUnitCraftCount[g_missionFlightGroups[player->boundFlightGroupIdx]
													  .fg.globalUnit] /
						(unsigned int)playerFg->numberOfCraft >
					1u) {
					targetSlot +=
						playerFg->numberOfCraft -
						g_missionGlobalUnitCraftCount[g_missionFlightGroups[player->boundFlightGroupIdx]
														  .fg.globalUnit];
				}
			}

#ifdef XWA_MODERN
			/* The slot comes out negative for a craft of an older wave, or above
			   6 for a craft numbered past the menu's slots. The game then reads
			   and writes outside the slot arrays: on 32-bit x86 a negative slot
			   wraps to the entries just before them. Such a craft gets no
			   slot. */
			if (targetSlot > 6) {
				continue;
			}
#endif

			if ((unsigned int)commandMenu->targetSlotValid[targetSlot] != 0xffffu) {
				while (g_players[playerIdx].mfd.commandMenu.primaryTargetObjIdx[targetSlot] != 0xffff) {
					if (targetSlot >= 6) {
						break;
					}
					++targetSlot;
				}
			}

			if (g_players[playerIdx].mfd.commandMenu.primaryTargetObjIdx[targetSlot] == 0xffff) {
				commandMenu->targetSlotValid[targetSlot] = 1;
				g_players[playerIdx].mfd.commandMenu.primaryTargetObjIdx[targetSlot] = (int)objIdx;
				commandMenu->primaryTargetSignature[targetSlot] = g_objectTable[objIdx].objectSignature;
				if ((int)objIdx == viewedObjectIdx) {
					player->mfdCommandMenuItemCount[targetSlot] = 6;
				}

				++commandMenu->commandableTargetCount;
				if (commandMenu->commandableTargetCount == 6) {
					break;
				}
			}
		}

		g_players[playerIdx].mfdCommandMenuItemCount[8] =
			g_players[playerIdx].mfd.commandMenu.secondaryTargetCount;

		if (player->mfd.menuRow == 0) {
			int nextSlot;

			nextSlot = (uint8_t)g_players[playerIdx].mfd.menuItem;
			if (nextSlot + 1 <= 6 && !g_players[playerIdx].mfd.commandMenu.targetSlotValid[nextSlot + 1]) {
				do {
					g_players[playerIdx].mfd.menuItem = (uint8_t)(g_players[playerIdx].mfd.menuItem + 1u);
					nextSlot = (uint8_t)g_players[playerIdx].mfd.menuItem;
				} while (nextSlot + 1 <= 6 &&
						 !g_players[playerIdx].mfd.commandMenu.targetSlotValid[nextSlot + 1]);
			}

			if ((unsigned int)(uint8_t)g_players[playerIdx].mfd.menuItem + 1u == 7u &&
				g_players[playerIdx].mfd.commandMenu.commandableTargetCount < 2u) {
				uint8_t menuItem;

				menuItem = g_players[playerIdx].mfd.menuItem;
				menuItem = (uint8_t)(menuItem + 2u);
				g_players[playerIdx].mfd.menuItem = menuItem;
				if (!g_players[playerIdx].mfd.reinforcementCommandAvailable) {
					g_players[playerIdx].mfd.menuItem = 0;
				}
			}
		} else if (g_players[playerIdx].mfd.menuRow <= 7u || g_players[playerIdx].mfd.menuRow >= 10u) {
			if (g_players[playerIdx].mfd.menuRow <= 7u) {
				if (!g_players[playerIdx].mfd.commandMenu.targetSlotValid[g_players[playerIdx].mfd.menuRow]) {
					g_players[playerIdx].mfd.menuRow = 0;
					g_players[playerIdx].mfd.menuItem = 0;
					g_players[playerIdx].mfd.commandMenu.selectedTargetSlot = 0;
				}

				if (g_players[playerIdx]
						.mfd.commandMenu.primaryTargetObjIdx[g_players[playerIdx].mfd.menuRow] ==
					viewedObjectIdx) {
					uint8_t menuItem;

					menuItem = g_players[playerIdx].mfd.menuItem;
					if (menuItem != 0 &&
						!Mfd_IsCommandMenuItemAvailable((uint16_t)playerIdx, g_players[playerIdx].mfd.menuRow,
														menuItem)) {
						unsigned int scanCount;

						menuItem = (uint8_t)(g_players[playerIdx].mfd.menuItem + 1u);
						g_players[playerIdx].mfd.menuItem = menuItem;
						scanCount = 0;
						if (!Mfd_IsCommandMenuItemAvailable((uint16_t)playerIdx,
															g_players[playerIdx].mfd.menuRow, menuItem)) {
							for (;;) {
								if (scanCount >= 6u) {
									break;
								}
								menuItem = (uint8_t)(g_players[playerIdx].mfd.menuItem + 1u);
								++scanCount;
								g_players[playerIdx].mfd.menuItem = menuItem;
								if (Mfd_IsCommandMenuItemAvailable(
										(uint16_t)playerIdx, g_players[playerIdx].mfd.menuRow, menuItem)) {
									break;
								}
							}
						}
					}
				}
			} else if (g_players[playerIdx].mfd.menuRow <= 40u &&
					   !g_players[playerIdx]
							.mfd.commandMenu
							.targetSlotValid[g_players[playerIdx].mfd.commandMenu.selectedTargetSlot]) {
				g_players[playerIdx].mfd.menuRow = 0;
				g_players[playerIdx].mfd.menuItem = 0;
				g_players[playerIdx].mfd.commandMenu.selectedTargetSlot = 0;
			}
		}

		if ((player->mfd.menuRow == 7 || commandMenu->selectedTargetSlot == 7) &&
			commandMenu->commandableTargetCount == 0) {
			player->mfd.menuRow = 0;
			player->mfd.menuItem = 0;
			commandMenu->selectedTargetSlot = 0;
		}
	}

	{
		int activeRegionIdx;

		activeRegionIdx = regionIdx;
		Mission_SetActiveRegionObjectRanges(activeRegionIdx);
	}
}

// FUNCTION: XWA 0x4C4690
void Mfd_DrawConsolePage(int mfdSide, void* mfdSurface) {
	if (g_useHardware3D) {
		if (mfdSide == 1) {
			FlightText_SetRenderOffset((int16_t)g_hudMfdTextInsetX,
									   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
		} else {
			FlightText_SetRenderOffset((int16_t)(g_screenWidth - g_hudMfdTextInsetX - g_hudMfdPaneWidth),
									   (int16_t)(g_screenHeight - g_hudMfdPaneHeight));
		}
	} else {
		FlightSw_SetRenderTarget(mfdSurface, (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight,
								 g_flight16bppBytesPerPixel * (uint16_t)g_hudMfdPaneWidth);
	}

	FlightText_SetClipRect(0, 0, (uint16_t)g_hudMfdPaneWidth, (uint16_t)g_hudMfdPaneHeight);
	FlightText_SetCursor(0, 0);
	FlightText_SetFontTier(0);
	FlightText_SetBackgroundColor(g_flightColorEscapeBypassChar);
	FlightText_SetColor(0x4au);
	if (!g_useHardware3D) {
		g_flightFillClipRectFn();
	}
	FlightConsole_DrawHistory();
	FlightConsole_DrawPrompt(g_localPlayer);

	if (g_useHardware3D) {
		FlightText_SetRenderOffset(0, 0);
		return;
	}

	FlightSw_SetRenderTarget(NULL, 320, 200u, 0);
	if (mfdSide == 1) {
		Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0, 5u,
							  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight), (uint16_t)g_hudMfdPaneWidth,
							  (uint16_t)g_hudMfdPaneHeight,
							  (uint16_t)((uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel));
	} else {
		Blit16ToFlightSurface(mfdSurface, g_flightColorEscapeBypassChar, 0, 0,
							  (uint16_t)(g_screenWidth - g_hudMfdPaneWidth),
							  (uint16_t)(g_screenHeight - g_hudMfdPaneHeight), (uint16_t)g_hudMfdPaneWidth,
							  (uint16_t)g_hudMfdPaneHeight,
							  (uint16_t)((uint16_t)g_hudMfdPaneWidth * g_flight16bppBytesPerPixel));
	}
}

// FUNCTION: XWA 0x4C4850
// Handles confirming the current MFD command-menu item for one player: enters a
// submenu, picks a target row, returns from object rows, or dispatches the
// chosen command through Mfd_ExecuteCommandMenuSelection.
void Mfd_SelectCommandMenuItem(int playerIdx) {
	int altViewObjectIdx = g_players[playerIdx].mapCameraState ? g_players[playerIdx].altViewObjectIdx
															   : g_players[playerIdx].objectIndex;
	uint8_t menuRow;
	if (altViewObjectIdx == 0xFFFF || g_players[playerIdx].connectedFlag != 1)
		return;

	menuRow = g_players[playerIdx].mfd.menuRow;
	if (!menuRow) {
		// Top-level menu: open a submenu, or execute item 9 (reinforcements).
		if (g_players[playerIdx].mfd.menuItem <= 8) {
			g_players[playerIdx].mfd.menuRow =
				(uint8_t)g_mfdCommandMainMenuRowByItem[g_players[playerIdx].mfd.menuItem];
			g_players[playerIdx].mfd.menuItem = 0;
			return;
		}
	} else if (menuRow <= 8) {
		if (menuRow == 8) {
			// "All craft" row: select the wingman slot and open the resupply menu.
			uint8_t menuItem = g_players[playerIdx].mfd.menuItem;
			if (menuItem) {
				g_players[playerIdx].mfd.commandMenu.selectedTargetSlot = menuItem - 1;
				g_players[playerIdx].mfd.menuRow = 50;
				g_players[playerIdx].mfd.menuItem = 0;
				return;
			}
		} else if (g_players[playerIdx].mfd.menuItem) {
			// Object target row (1..7): select the target, open its command submenu,
			// or execute immediately when the row points at the player's own craft.
			g_players[playerIdx].mfd.commandMenu.selectedTargetSlot = menuRow;
			if (g_players[playerIdx].mfd.menuRow >= 7 ||
				g_players[playerIdx].mfd.commandMenu.primaryTargetObjIdx[g_players[playerIdx].mfd.menuRow] !=
					altViewObjectIdx) {
				g_players[playerIdx].mfd.menuRow =
					(uint8_t)g_mfdCommandSubMenuRowByItem[g_players[playerIdx].mfd.menuItem];
				g_players[playerIdx].mfd.menuItem = 0;
				return;
			}
		} else {
			g_players[playerIdx].mfd.menuRow = 0;
			g_players[playerIdx].mfd.menuItem = 0;
			g_players[playerIdx].mfd.commandMenu.selectedTargetSlot = 0;
			return;
		}
	} else {
		// In a command submenu: execute the chosen action (item index - 1).
		uint8_t menuItem = g_players[playerIdx].mfd.menuItem;
		if (!menuItem) {
			g_players[playerIdx].mfd.menuRow = 0;
			g_players[playerIdx].mfd.menuItem = 0;
			g_players[playerIdx].mfd.commandMenu.selectedTargetSlot = 0;
			return;
		}
		g_players[playerIdx].mfd.menuItem = menuItem - 1;
	}

	Mfd_ExecuteCommandMenuSelection(playerIdx);
}

// FUNCTION: XWA 0x4C4970
// Executes the selected MFD command-menu action for one player: reinforcement
// and system-condition reports, player self-commands (dock/board, pickup,
// release, auto-gunner, eject), and the wingmate commands attack, evade,
// cover-me, form-up, report-in, and resupply/protect.
void Mfd_ExecuteCommandMenuSelection(int playerIdx) {
	uint8_t mapCameraState = g_players[playerIdx].mapCameraState;
	int targetObjIdx = 0xFFFF;
	CraftData* pCraft = NULL;
	CraftData* playerCraft = NULL;
	CraftData* wingmanCraft = NULL;
	uint8_t attackApplied = 0;
	unsigned int menuRow = g_players[playerIdx].mfd.menuRow;
	int menuItem = g_players[playerIdx].mfd.menuItem;
	uint16_t menuTargetSig = 0;
	int srcObjIdx = mapCameraState ? g_players[playerIdx].altViewObjectIdx : g_players[playerIdx].objectIndex;
	int slotIdx;
	int i;
	uint8_t selSlot;
	uint16_t targetSig;
	uint16_t curTarget;
	uint8_t formationSlots[7];

	if (srcObjIdx != 0xFFFF) {
		MobileObject* mobj = g_objectTable[srcObjIdx].mobj;
		if (mobj) {
			pCraft = mobj->pCraft;
			playerCraft = pCraft;
		} else {
			pCraft = NULL;
		}
	}

	// Reinforcement request / system-condition report (menu row 0, item 9).
	if (g_players[playerIdx].mfd.menuRow == 0 && menuItem == 9) {
		if (mapCameraState || (pCraft && (pCraft->workingSubsystems & 0x200) != 0)) {
			if (!g_missionFlightRuntimeState
					 .teamReinforcementCalled[(uint16_t)g_players[playerIdx].playerIff]) {
				if (g_players[playerIdx].iff == g_players[g_localPlayer].iff)
					msg_emitInFlightMessage(MSG_REINFORCE_CONFIRM, playerIdx);
				g_players[playerIdx].pendingActionId = 3;
				g_players[playerIdx].pendingActionTimer = 1888;
			}
		} else {
			g_msgArgTable[0] = 108;
			g_msgArgTable[1] = 94;
			msg_emitInFlightMessage(MSG_SYSTEMCOND, playerIdx);
		}
	}

	// Wingmate command rows resolve a primary target from the command menu.
	if (menuRow >= 0xA && menuRow <= 0x28) {
		selSlot = g_players[playerIdx].mfd.commandMenu.selectedTargetSlot;
		targetObjIdx = g_players[playerIdx].mfd.commandMenu.primaryTargetObjIdx[selSlot];
		menuTargetSig = g_players[playerIdx].mfd.commandMenu.primaryTargetSignature[selSlot];
	}

	switch (menuRow) {
		case 1:
		case 2:
		case 3:
		case 4:
		case 5:
		case 6:
			// Player self-commands.
			switch (menuItem) {
				case 1:
					Player_HandleDockBoardCommand(playerIdx);
					break;
				case 2:
					Player_HandlePickupCommand(playerIdx);
					break;
				case 3:
					Player_ReleaseCarriedObject(playerIdx);
					break;
				case 4:
					Player_AutoGunnerToggle(playerIdx);
					break;
				case 5:
					Player_AutoGunnerToggle(playerIdx);
					break;
				case 6:
					Player_HandleCraftDestruction(playerIdx);
					break;
				default:
					break;
			}
			break;

		case 0xA: {
			// Attack commands. First pass handles target-following actions.
			if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
				for (slotIdx = 0; slotIdx < 7; ++slotIdx) {
					selSlot = g_players[playerIdx].mfd.commandMenu.selectedTargetSlot;
					if (selSlot != 7 && selSlot != slotIdx)
						continue;
					targetObjIdx = g_players[playerIdx].mfd.commandMenu.primaryTargetObjIdx[slotIdx];
					if (targetObjIdx == 0xFFFF)
						continue;
					targetSig = g_players[playerIdx].mfd.commandMenu.primaryTargetSignature[slotIdx];
					curTarget = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;
					switch (menuItem) {
						case 0:
						case 3:
							if (targetObjIdx == curTarget)
								break;
							if (Object_IsFriendlyToTeam(g_players[playerIdx].currentTargetObjectIdx,
														(uint16_t)g_players[playerIdx].playerIff))
								break;
							if (g_objectTable[targetObjIdx].playerOwnerIdx == -1 &&
								g_objectTable[targetObjIdx].objectType &&
								g_objectTable[targetObjIdx].objectSignature == targetSig) {
								AiController* ctrl;

								wingmanCraft = g_objectTable[targetObjIdx].mobj->pCraft;
								ctrl = pai_GetEffectiveAIController(wingmanCraft);
								if (!wingmanCraft->followPlayerMode) {
									wingmanCraft->savedPendingPlan = ctrl->pendingPlanId;
									wingmanCraft->savedCurrentPlan = ctrl->currentPlanId;
								}
								wingmanCraft->followPlayerMode = 2;
								wingmanCraft->followPlayerIdx = (uint8_t)playerIdx;
								wingmanCraft = g_objectTable[targetObjIdx].mobj->pCraft;
								wingmanCraft->followTimer = (uint16_t)(menuRow + menuItem);
								wingmanCraft->playerCommandCraftTypeFilter = 0;
								wingmanCraft->playerCommandTeamFilter = 0;
								pai_GetEffectiveAIController(wingmanCraft)->candidateTargetIdx =
									g_players[playerIdx].currentTargetObjectIdx;
								attackApplied = 1;
							}
							break;
						case 1:
							if (targetObjIdx == curTarget ||
								g_players[playerIdx].selectedTargetComponent == -1)
								break;
							if (Object_IsFriendlyToTeam(g_players[playerIdx].currentTargetObjectIdx,
														(uint16_t)g_players[playerIdx].playerIff))
								break;
							if (g_objectTable[targetObjIdx].objectType &&
								g_objectTable[targetObjIdx].objectSignature == targetSig) {
								AiController* ctrl;

								wingmanCraft = g_objectTable[targetObjIdx].mobj->pCraft;
								ctrl = pai_GetEffectiveAIController(wingmanCraft);
								if (!wingmanCraft->followPlayerMode) {
									wingmanCraft->savedPendingPlan = ctrl->pendingPlanId;
									wingmanCraft->savedCurrentPlan = ctrl->currentPlanId;
								}
								wingmanCraft->followPlayerMode = 2;
								wingmanCraft->followPlayerIdx = (uint8_t)playerIdx;
								wingmanCraft = g_objectTable[targetObjIdx].mobj->pCraft;
								wingmanCraft->followTimer = (uint16_t)(menuRow + 1);
								pai_GetEffectiveAIController(wingmanCraft)->candidateTargetIdx =
									g_players[playerIdx].currentTargetObjectIdx;
								wingmanCraft->playerCommandCraftTypeFilter =
									(uint16_t)(ModelMesh_GetObjectTypeMeshType(
												   g_objectTable[curTarget].objectType,
												   (uint16_t)g_players[playerIdx].selectedTargetComponent) +
											   1);
								wingmanCraft->playerCommandTeamFilter = (uint8_t)-1;
								attackApplied = 1;
							}
							break;
						case 2:
						case 4:
							if (targetObjIdx == curTarget)
								break;
							if (Object_IsFriendlyToTeam(g_players[playerIdx].currentTargetObjectIdx,
														(uint16_t)g_players[playerIdx].playerIff))
								break;
							if (g_objectTable[targetObjIdx].objectType &&
								g_objectTable[targetObjIdx].objectSignature == targetSig) {
								AiController* ctrl;
								uint16_t targetType;
								uint16_t ti;
								ObjectRecord* tgt;

								wingmanCraft = g_objectTable[targetObjIdx].mobj->pCraft;
								ctrl = pai_GetEffectiveAIController(wingmanCraft);
								if (!wingmanCraft->followPlayerMode) {
									wingmanCraft->savedPendingPlan = ctrl->pendingPlanId;
									wingmanCraft->savedCurrentPlan = ctrl->currentPlanId;
								}
								wingmanCraft->followPlayerMode = 2;
								wingmanCraft->followPlayerIdx = (uint8_t)playerIdx;
								wingmanCraft = g_objectTable[targetObjIdx].mobj->pCraft;
								wingmanCraft->followTimer = (uint16_t)(menuRow + menuItem);
								// Find the craft-type index for the target's object type.
								// The original scans a fixed 0x22D limit that over-reads
								// past the 404-entry table; a valid target always matches
								// within the table.
								targetType = g_objectTable[curTarget].objectType;
								for (ti = 0; ti < 0x22Du; ++ti) {
									if (g_objectTypeTables.craftTypeToObjectType[ti] == targetType)
										break;
								}
								wingmanCraft->playerCommandCraftTypeFilter = ti;
								tgt = &g_objectTable[curTarget];
								if (tgt->mobj)
									wingmanCraft->playerCommandTeamFilter = tgt->mobj->team;
								else
									wingmanCraft->playerCommandTeamFilter =
										g_missionFlightGroups[tgt->flightGroupIdx].fg.team;
								pai_GetEffectiveAIController(wingmanCraft)->candidateTargetIdx = (uint16_t)-1;
								attackApplied = 1;
							}
							break;
						default:
							break;
					}
				}
			}
			// Second pass handles attack-by-type / regroup actions (items 5..7).
			for (slotIdx = 0; slotIdx < 7; ++slotIdx) {
				selSlot = g_players[playerIdx].mfd.commandMenu.selectedTargetSlot;
				if (selSlot != 7 && selSlot != slotIdx)
					continue;
				targetObjIdx = g_players[playerIdx].mfd.commandMenu.primaryTargetObjIdx[slotIdx];
				if (targetObjIdx != 0xFFFF && menuItem >= 5 && menuItem <= 7) {
					if (g_objectTable[targetObjIdx].objectType &&
						g_objectTable[targetObjIdx].objectSignature ==
							g_players[playerIdx].mfd.commandMenu.primaryTargetSignature[slotIdx]) {
						AiController* ctrl;

						wingmanCraft = g_objectTable[targetObjIdx].mobj->pCraft;
						ctrl = pai_GetEffectiveAIController(wingmanCraft);
						if (!wingmanCraft->followPlayerMode) {
							wingmanCraft->savedPendingPlan = ctrl->pendingPlanId;
							wingmanCraft->savedCurrentPlan = ctrl->currentPlanId;
						}
						wingmanCraft->followPlayerMode = 2;
						wingmanCraft->followPlayerIdx = (uint8_t)playerIdx;
						attackApplied = 1;
						wingmanCraft = g_objectTable[targetObjIdx].mobj->pCraft;
						wingmanCraft->followTimer = (uint16_t)(menuRow + menuItem);
					}
				}
			}
			if (attackApplied) {
				if (g_players[playerIdx].mfd.commandMenu.selectedTargetSlot <= 6)
					msg_radioMessage((uint16_t)targetObjIdx, wingmanCraft,
									 (int16_t)g_mfdAttackRadioMsgId[menuItem],
									 g_mfdAttackRadioMsgArg[menuItem], 0);
				else
					msg_radioMessage((uint16_t)srcObjIdx, wingmanCraft,
									 (int16_t)g_mfdAttackRadioMsgId[menuItem],
									 g_mfdAttackRadioMsgArg[menuItem], 1);
			}
			break;
		}

		case 0x14: {
			// Evade / cover-me.
			CraftData* targetCraft = g_objectTable[targetObjIdx].mobj->pCraft;
			if (menuItem) {
				if (menuItem == 1) {
					Player_HandleEvadeCommand(playerIdx, targetObjIdx);
					if (g_players[playerIdx].mfd.commandMenu.selectedTargetSlot <= 6)
						msg_radioMessage((uint16_t)targetObjIdx, targetCraft, 159, 1, 0);
					else
						msg_radioMessage((uint16_t)srcObjIdx, targetCraft, 159, 1, 1);
				}
			} else if (targetObjIdx <= 6) {
				Player_HandleCoverMeCommand(playerIdx, targetObjIdx);
			} else {
				Player_HandleCoverMeCommand(playerIdx, 0xFFFF);
			}
			break;
		}

		case 0x1E: {
			// Form-up / formation adjustments.
			uint8_t formationApplied = 0;
			if (srcObjIdx != 0xFFFF) {
				// The original leaves this slot table uninitialized; every slot read
				// below is written first for a valid wingman.
				uint8_t nextSlot = 1;
				for (i = 0; i < 7; ++i) {
					int objIdx = g_players[playerIdx].mfd.commandMenu.primaryTargetObjIdx[i];
					if (objIdx != 0xFFFF && objIdx != srcObjIdx)
						formationSlots[i] = nextSlot++;
				}
				selSlot = g_players[playerIdx].mfd.commandMenu.selectedTargetSlot;
				if (selSlot == 7) {
					for (i = 0; i < 7; ++i) {
						targetObjIdx = g_players[playerIdx].mfd.commandMenu.primaryTargetObjIdx[i];
						if (targetObjIdx != 0xFFFF && g_objectTable[targetObjIdx].objectType &&
							g_objectTable[targetObjIdx].objectSignature ==
								g_players[playerIdx].mfd.commandMenu.primaryTargetSignature[i]) {
							AiController* ctrl;

							wingmanCraft = g_objectTable[targetObjIdx].mobj->pCraft;
							ctrl = pai_GetEffectiveAIController(wingmanCraft);
							if (!wingmanCraft->followPlayerMode) {
								wingmanCraft->savedPendingPlan = ctrl->pendingPlanId;
								wingmanCraft->savedCurrentPlan = ctrl->currentPlanId;
							}
							wingmanCraft->followPlayerMode = 2;
							wingmanCraft->followPlayerIdx = (uint8_t)playerIdx;
							formationApplied = 1;
							wingmanCraft = g_objectTable[targetObjIdx].mobj->pCraft;
							wingmanCraft->followFormationSlot = formationSlots[i];
							wingmanCraft->followTimer = (uint16_t)(menuRow + menuItem);
						}
					}
				} else if (selSlot < 7) {
					if (g_objectTable[targetObjIdx].objectType &&
						g_objectTable[targetObjIdx].objectSignature == menuTargetSig) {
						AiController* ctrl;

						wingmanCraft = g_objectTable[targetObjIdx].mobj->pCraft;
						ctrl = pai_GetEffectiveAIController(wingmanCraft);
						if (!wingmanCraft->followPlayerMode) {
							wingmanCraft->savedPendingPlan = ctrl->pendingPlanId;
							wingmanCraft->savedCurrentPlan = ctrl->currentPlanId;
						}
						wingmanCraft->followPlayerMode = 2;
						wingmanCraft->followPlayerIdx = (uint8_t)playerIdx;
						formationApplied = 1;
						wingmanCraft = g_objectTable[targetObjIdx].mobj->pCraft;
						wingmanCraft->followFormationSlot = formationSlots[selSlot];
						wingmanCraft->followTimer = (uint16_t)(menuRow + menuItem);
					}
				}
			}
			if (formationApplied) {
				switch (menuItem) {
					case 0:
						if (g_players[playerIdx].mfd.commandMenu.selectedTargetSlot <= 6)
							msg_radioMessage((uint16_t)targetObjIdx, wingmanCraft, 168, 16, 0);
						else
							msg_radioMessage((uint16_t)srcObjIdx, wingmanCraft, 168, 16, 1);
						g_players[playerIdx].mfd.menuItem = 0;
						break;
					case 1:
						playerCraft->aiFlight.formationType = 3;
						if (g_players[playerIdx].mfd.commandMenu.selectedTargetSlot <= 6)
							msg_radioMessage((uint16_t)targetObjIdx, wingmanCraft, 169, 16, 0);
						else
							msg_radioMessage((uint16_t)srcObjIdx, wingmanCraft, 169, 16, 1);
						g_players[playerIdx].mfd.menuItem = 0;
						break;
					case 2:
						playerCraft->aiFlight.formationType = 8;
						if (g_players[playerIdx].mfd.commandMenu.selectedTargetSlot <= 6)
							msg_radioMessage((uint16_t)targetObjIdx, wingmanCraft, 170, 16, 0);
						else
							msg_radioMessage((uint16_t)srcObjIdx, wingmanCraft, 170, 16, 1);
						g_players[playerIdx].mfd.menuItem = 0;
						break;
					case 3:
						playerCraft->aiFlight.formationType = 0;
						if (g_players[playerIdx].mfd.commandMenu.selectedTargetSlot <= 6)
							msg_radioMessage((uint16_t)targetObjIdx, wingmanCraft, 171, 16, 0);
						else
							msg_radioMessage((uint16_t)srcObjIdx, wingmanCraft, 171, 16, 1);
						g_players[playerIdx].mfd.menuItem = 0;
						break;
					case 4:
						playerCraft->aiFlight.formationType = 1;
						if (g_players[playerIdx].mfd.commandMenu.selectedTargetSlot <= 6)
							msg_radioMessage((uint16_t)targetObjIdx, wingmanCraft, 172, 16, 0);
						else
							msg_radioMessage((uint16_t)srcObjIdx, wingmanCraft, 172, 16, 1);
						g_players[playerIdx].mfd.menuItem = 0;
						break;
					case 5:
						playerCraft->aiFlight.formationType = 30;
						if (g_players[playerIdx].mfd.commandMenu.selectedTargetSlot <= 6)
							msg_radioMessage((uint16_t)targetObjIdx, wingmanCraft, 173, 16, 0);
						else
							msg_radioMessage((uint16_t)srcObjIdx, wingmanCraft, 173, 16, 1);
						g_players[playerIdx].mfd.menuItem = 0;
						break;
					case 6:
						if (playerCraft->aiFlight.separation)
							--playerCraft->aiFlight.separation;
						if (g_players[playerIdx].mfd.commandMenu.selectedTargetSlot <= 6)
							msg_radioMessage((uint16_t)targetObjIdx, wingmanCraft, 174, 17, 0);
						else
							msg_radioMessage((uint16_t)srcObjIdx, wingmanCraft, 174, 17, 1);
						g_players[playerIdx].mfd.menuItem = 0;
						break;
					case 7:
						if ((uint8_t)playerCraft->aiFlight.separation < 0xA)
							++playerCraft->aiFlight.separation;
						if (g_players[playerIdx].mfd.commandMenu.selectedTargetSlot <= 6)
							msg_radioMessage((uint16_t)targetObjIdx, wingmanCraft, 175, 18, 0);
						else
							msg_radioMessage((uint16_t)srcObjIdx, wingmanCraft, 175, 18, 1);
						g_players[playerIdx].mfd.menuItem = 0;
						break;
					default:
						g_players[playerIdx].mfd.menuItem = 0;
						break;
				}
			}
			break;
		}

		case 0x28:
			// Report in.
			if (!menuItem)
				Player_HandleReportInCommand(playerIdx, targetObjIdx);
			break;

		case 0x32: {
			// Resupply / protect.
			int selSlot;
			int secObjIdx;
			int16_t secSig;

			if (menuItem ||
				(selSlot = g_players[playerIdx].mfd.commandMenu.selectedTargetSlot,
				 secObjIdx = g_players[playerIdx].mfd.commandMenu.secondaryTargetObjIdx[selSlot],
				 secObjIdx == 0xFFFF) ||
				(secSig = g_players[playerIdx].mfd.commandMenu.secondaryTargetSignature[selSlot],
				 g_objectTable[secObjIdx].objectType == OBJ_None) ||
				g_objectTable[secObjIdx].objectSignature != (uint16_t)secSig) {
				if (g_players[playerIdx].currentTargetObjectIdx != 0xffffu) {
					// Protect / cover-from commands directed at the current target.
					uint16_t curTarget = (uint16_t)g_players[playerIdx].currentTargetObjectIdx;
					if (curTarget >= g_activeRegionObjectSlotStart &&
						curTarget < g_activeRegionCraftObjectSlotEnd &&
						!g_objectTable[curTarget].mobj->pCraft->workingSubsystems) {
						int selSlot2 = g_players[playerIdx].mfd.commandMenu.selectedTargetSlot;
						int cmdObj = g_players[playerIdx].mfd.commandMenu.secondaryTargetObjIdx[selSlot2];
						if (cmdObj != 0xFFFF) {
							int16_t cmdSig =
								g_players[playerIdx].mfd.commandMenu.secondaryTargetSignature[selSlot2];
							if (g_objectTable[cmdObj].objectType &&
								g_objectTable[cmdObj].objectSignature == (uint16_t)cmdSig) {
								AiController* ctrl;

								wingmanCraft = g_objectTable[cmdObj].mobj->pCraft;
								ctrl = pai_GetEffectiveAIController(wingmanCraft);
								if (!wingmanCraft->followPlayerMode) {
									wingmanCraft->savedPendingPlan = ctrl->pendingPlanId;
									wingmanCraft->savedCurrentPlan = ctrl->currentPlanId;
								}
								wingmanCraft->followPlayerMode = 2;
								wingmanCraft->followPlayerIdx = (uint8_t)playerIdx;
								if (menuItem >= 1 && menuItem <= 4) {
									wingmanCraft = g_objectTable[cmdObj].mobj->pCraft;
									wingmanCraft->followTimer = (uint16_t)(menuItem + 50);
									pai_GetEffectiveAIController(wingmanCraft)->candidateTargetIdx =
										g_players[playerIdx].currentTargetObjectIdx;
								}
								switch (menuItem) {
									case 1:
										msg_radioMessage((uint16_t)cmdObj, wingmanCraft, 176, 1, 0);
										break;
									case 2:
										msg_radioMessage((uint16_t)cmdObj, wingmanCraft, 177, 1, 0);
										break;
									case 3:
										msg_radioMessage((uint16_t)cmdObj, wingmanCraft, 178, 1, 0);
										break;
									case 4:
										msg_radioMessage((uint16_t)cmdObj, wingmanCraft, 179, 1, 0);
										break;
									default:
										break;
								}
							}
						}
					}
				}
			} else {
				// Resupply the valid secondary target.
				AiController* ctrl;

				wingmanCraft = g_objectTable[secObjIdx].mobj->pCraft;
				ctrl = pai_GetEffectiveAIController(wingmanCraft);
				if (!wingmanCraft->followPlayerMode) {
					wingmanCraft->savedPendingPlan = ctrl->pendingPlanId;
					wingmanCraft->savedCurrentPlan = ctrl->currentPlanId;
				}
				wingmanCraft->followPlayerMode = 2;
				wingmanCraft->followPlayerIdx = (uint8_t)playerIdx;
				Player_HandleResupplyCommand(playerIdx, secObjIdx);
			}
			break;
		}

		default:
			break;
	}

	if (menuRow != 30) {
		g_players[playerIdx].mfd.menuRow = 0;
		g_players[playerIdx].mfd.menuItem = 0;
		g_players[playerIdx].mfd.commandMenu.selectedTargetSlot = 0;
	}
}

// FUNCTION: XWA 0x4C58E0
void Mfd_DrawCommandObjectOrderLine(unsigned int objectIdx, int unused, int16_t y) {
	CraftData* craft;
	AiController* ai;
	int displayPlanId;
	uint16_t timerMinutes;
	uint16_t timerSeconds;
	uint16_t rangeWhole;
	uint16_t rangeFrac;
	char useTimerSuffix;
	const char* orderText;
	uint16_t targetObjIdx;
	MemoryHandle orderStringHandle;

	(void)unused;

	useTimerSuffix = 0;
	rangeWhole = 0;
	rangeFrac = 0;
	timerMinutes = 0;
	timerSeconds = 0;

	craft = g_objectTable[objectIdx].mobj->pCraft;
	ai = pai_GetEffectiveAIController(craft);

	if ((g_missionHeader.body.missionType == XWA_MISSION_TYPE_QUICK_START ||
		 g_missionHeader.body.missionType == XWA_MISSION_TYPE_SKIRMISH) &&
		g_flightPlayerCount > 1) {
		uint16_t currentTargetObjectIdx;

		currentTargetObjectIdx = (uint16_t)g_players[g_localPlayer].currentTargetObjectIdx;
		if (currentTargetObjectIdx == 0xffffu) {
			return;
		}
		if (g_objectTable[currentTargetObjectIdx].mobj != NULL && craft != NULL &&
			!g_flightLocatePlayersEnabled) {
			int playerIff;

			playerIff = 0;
			playerIff = (uint16_t)g_players[g_localPlayer].playerIff;
			if ((int8_t)craft->iffVisibility[playerIff] < 1 &&
				Object_IsHostileToTeam(currentTargetObjectIdx, playerIff) == 1) {
				return;
			}
		}
	}

	displayPlanId = ai->pendingPlanId;
	if (craft->workingSubsystems == 0) {
		displayPlanId = pai_findplanbyname("disabledpln");
	} else {
		if (g_objectTable[objectIdx].mobj->speed == 0) {
			if (strcmp(g_planTable[ai->pendingPlanId].name, "flyhomepln") == 0 ||
				strcmp(g_planTable[ai->pendingPlanId].name, "followhomepln") == 0 ||
				strcmp(g_planTable[ai->pendingPlanId].name, "flyhomeevadepln") == 0 ||
				strcmp(g_planTable[ai->pendingPlanId].name, "followhomeevadepln") == 0 ||
				strcmp(g_planTable[ai->pendingPlanId].name, "enterhangarpln") == 0 ||
				strcmp(g_planTable[ai->pendingPlanId].name, "exithangarpln") == 0 ||
				strcmp(g_planTable[ai->pendingPlanId].name, "intohyperspacepln") == 0 ||
				strcmp(g_planTable[ai->pendingPlanId].name, "outofhyperspacepln") == 0 ||
				strcmp(g_planTable[ai->pendingPlanId].name, "starshipintohyperpln") == 0 ||
				strcmp(g_planTable[ai->pendingPlanId].name, "starshipfollowhomepln") == 0) {
				displayPlanId = pai_findplanbyname("waitpln");
			}
		}
	}

	if (g_objectTable[objectIdx].playerOwnerIdx != -1) {
		pai_ObjectRefDirectionToObjectRef(objectIdx, ai->targetObjIdx);
	} else {
		trig2_ctop(ai->aimPointX - g_objectTable[objectIdx].world_x,
				   ai->aimPointY - g_objectTable[objectIdx].world_y,
				   ai->aimPointZ - g_objectTable[objectIdx].world_z);
	}

	{
		unsigned int rawDistance;

		rawDistance = (unsigned int)trig2_polardistance;
		if (g_objectTable[objectIdx].mobj->speed == 0) {
			useTimerSuffix = 1;
			if (strcmp(g_planTable[ai->pendingPlanId].name, "board2pln") == 0 ||
				strcmp(g_planTable[ai->pendingPlanId].name, "waitpln") == 0) {
				int seconds;

				seconds = ai->maneuverTimer / 236;
				timerMinutes = (uint16_t)((uint16_t)seconds / 60);
				timerSeconds = (uint16_t)(seconds - timerMinutes * 60);
			} else if ((uint16_t)rawDistance == 0) {
				timerMinutes = 0;
				timerSeconds = 0;
			}
		} else {
			uint16_t displayDistance;

			trig2_polardistance = (int)(rawDistance * 161u);
			displayDistance = (uint16_t)(((int)(rawDistance * 161u)) >> 16);
			if (displayDistance >= 10000u) {
				displayDistance = 9999u;
			}
			rangeWhole = (uint16_t)(displayDistance / 100);
			rangeFrac = (uint16_t)(displayDistance - rangeWhole * 100);
		}
	}

	orderStringHandle =
		g_missionOrderStringHandles[g_objectTable[objectIdx].flightGroupIdx]
								   [g_objectTable[objectIdx].regionIdx][((uint8_t)ai->currentOrderSlot)];
	if (orderStringHandle != 0) {
		orderText = (const char*)Memory_LockHandle(orderStringHandle);
		Memory_UnlockHandle(orderStringHandle);
	} else {
		orderText = g_strInFlightMessages[g_planReportMessageIdByPlanId[displayPlanId]];
	}

	if (g_objectTable[objectIdx].playerOwnerIdx != -1) {
		targetObjIdx = (uint16_t)g_players[g_objectTable[objectIdx].playerOwnerIdx].currentTargetObjectIdx;
	} else {
		targetObjIdx = ai->targetObjIdx;
	}
	if (craft->workingSubsystems == 0) {
		targetObjIdx = 0xffffu;
	}
	if (strcmp(g_planTable[displayPlanId].name, "waitpln") == 0) {
		targetObjIdx = 0xffffu;
	}

	if (targetObjIdx == 0xffffu || targetObjIdx == 255u || targetObjIdx >= 0x8000u) {
		FlightText_SetCursor(
			(int16_t)((((uint16_t)g_hudMfdPaneWidth >> 1) - (FlightText_MeasureStringWidth(orderText) >> 1)) -
					  (FlightText_MeasureStringWidth(" - 0:00") >> 1)),
			y);
	} else {
		Hud_AppendObjectDisplayName(targetObjIdx, 3);
		FlightText_SetCursor((int16_t)((((((uint16_t)g_hudMfdPaneWidth >> 1) -
										  (FlightText_MeasureStringWidth(orderText) >> 1)) -
										 (FlightText_MeasureStringWidth(" ") >> 1)) -
										(FlightText_MeasureStringWidth(g_flightTextScratchBuffer) >> 1)) -
									   (FlightText_MeasureStringWidth(" - 0:00") >> 1)),
							 y);
	}

	FlightText_SetColor(0x43u);
	FlightText_DrawString(orderText);
	if (targetObjIdx != 0xffffu && targetObjIdx != 255u && targetObjIdx < 0x8000u) {
		FlightText_DrawString(" ");
		FlightText_DrawString(g_flightTextScratchBuffer);
	}
	FlightText_SetColor(0x43u);
	FlightText_DrawString(" -");
	if (useTimerSuffix) {
		FlightText_DrawDecimalNumber(timerMinutes, 2u, 1u);
		g_flightDrawCharFn(':');
		FlightText_DrawDecimalNumber(timerSeconds, 2u, 2u);
	} else {
		FlightText_DrawDecimalNumber(rangeWhole, 2u, 1u);
		g_flightDrawCharFn('.');
		FlightText_DrawDecimalNumber(rangeFrac, 2u, 2u);
	}
}
