#ifndef XWA_RUNTIME_MODELS_MISSION_SETTINGS_H
#define XWA_RUNTIME_MODELS_MISSION_SETTINGS_H

/* Mission settings and game rules for mods.
 *
 * Mission settings change things that the stock game hard-codes for some
 * missions. They come from the `settings` section of a mission file, with
 * defaults for every mission in the `mission_settings` section of the mod's
 * flight settings. A key of the mission file wins. When neither sets a key,
 * the game keeps the stock behaviour, which depends on the mission number:
 *   - red alert in mission 20;
 *   - message 143, shown when a fighter leaves by hyperspace, hidden in
 *     mission 49;
 *   - arrival messages of IFF 1 skipped in missions 49 to 52;
 *   - the player put in the turret at 0:00:08 in mission 1.
 *
 * Rules come from the `rules` section of the mod's flight settings and apply
 * to every mission. They are off by default, except player_weapon_jamming,
 * and weapon_iff_swap, whose default is the stock `turrets`.
 * classic_hide_destroyed_engine_glows only changes drawing. The other rules
 * and the mission settings change the simulation.
 *
 * Some rules replace a stock value or call:
 *   - ai_attack_uses_max_speed_cache compares top speeds with
 *     aiFlight.maxSpeedCache, which stats profiles change, in place of the
 *     speeds of the craft records;
 *   - gun_turret_hardpoints turns on the turret hardpoint rules
 *     (XwaTurretHardpoints_*);
 *   - weapon_rack_count_from_record counts laserSlotCount from every laser
 *     group and warhead launcher of the craft record. The stock game counts
 *     the laser groups, plus the turret racks of craft that fire from float
 *     hardpoints;
 *   - overlapping_fly_by_sounds lets fsfx_PlaySound start a fly-by or engine
 *     wash sound while it is already playing;
 *   - hangar_droid_parts_from_model replaces the motion of the two hangar
 *     droids in Hangar_UpdateHangarDroidTraffic. Each droid moves the
 *     hangar_droid parts of its model, whatever its slot
 *     (XwaArticulation_HangarDroidParts). */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Reads the rules and the defaults of flight/flight.yaml. Called once at
   startup. */
void XwaMissionSettings_Init(void);

/* Reads the settings of mission `missionPath` (for example
   "missions\1b1m5fg.tie"), replacing the previous mission's. Mission_Init
   calls it at each mission load, and the frontend when it loads a mission
   for its briefing. */
void XwaMissionSettings_LoadMission(const char* missionPath);

/* For films: copies the last target that each player picked with the
   targetCycle key (-1: none yet) to `lastTarget`, or back from it. The array
   has one value per player (XWA_PLAYER_COUNT). */
void XwaMissionSettings_SaveFlightState(int32_t* lastTarget);
void XwaMissionSettings_RestoreFlightState(const int32_t* lastTarget);

/* The rules of flight/flight.yaml. */
int XwaMissionSettings_ResetCombatMusicAtMissionLoad(void);
int XwaMissionSettings_HangarRedAlertAnyMothership(void);
int XwaMissionSettings_ClassicHideDestroyedEngineGlows(void);
/* Which shots switch to the weapon of the firing craft's side. Used by
   weapon_iff_swap and by a model's weapons.switch_by_iff. */
typedef enum XwaWeaponIffSwap {
	XWA_WEAPON_IFF_SWAP_TURRETS = -1, /* the stock rule: only turret racks switch */
	XWA_WEAPON_IFF_SWAP_NONE = 0,
	XWA_WEAPON_IFF_SWAP_ALL = 1,
} XwaWeaponIffSwap;

/* Reads `turrets`, `none` or `all` into `out`. Returns 0 for any other
   text, or NULL. */
int XwaMissionSettings_ParseWeaponIffSwap(const char* text, XwaWeaponIffSwap* out);
XwaWeaponIffSwap XwaMissionSettings_WeaponIffSwap(void);
int XwaMissionSettings_AiAttackUsesMaxSpeedCache(void);
int XwaMissionSettings_FireNeedsDechargeRate(void);
int XwaMissionSettings_NoStarshipFireFromDestroyedRacks(void);
int XwaMissionSettings_StarshipAmbientSounds(void);
int XwaMissionSettings_NoPlayerWarheadSlotCap(void);
int XwaMissionSettings_GunnerWeaponSelectInSeat(void);
int XwaMissionSettings_GunnerFiresSelectedGroup(void);
int XwaMissionSettings_GunnerWarheadsNeedCockpitHardpoint(void);
int XwaMissionSettings_NoFireFromDestroyedHardpoints(void);
int XwaMissionSettings_TieFighterEnergyStepAlwaysHigh(void);
int XwaMissionSettings_PlayerTurretRacksKeepCharge(void);
int XwaMissionSettings_RearmFollowsBothStatuses(void);
int XwaMissionSettings_WarheadCollisionBonusAnyTarget(void);
int XwaMissionSettings_TurbolaserHardpointTypes(void);
int XwaMissionSettings_GunTurretHardpoints(void);
/* 1 unless flight/flight.yaml sets player_weapon_jamming to false. */
int XwaMissionSettings_PlayerWeaponJamming(void);
int XwaMissionSettings_SuperStarDestroyerJamming(void);
int XwaMissionSettings_TwoLauncherFixes(void);
/* 1 when the SLAM key shows a message in a craft that has no SLAM. */
int XwaMissionSettings_SlamNotEquippedMessage(void);
int XwaMissionSettings_StarshipMissileDefenseAnyWarhead(void);
int XwaMissionSettings_WeaponRackCountFromRecord(void);
int XwaMissionSettings_OverlappingFlyBySounds(void);
int XwaMissionSettings_HangarDroidPartsFromModel(void);
/* The ejection rules. They change FlightObject_SpawnEscapePodOrPilot,
   except skirmish_ejections, which changes Skirmish_GenerateMission:
	 - no_pilot_ejections: no pilot ejects from a fighter;
	 - no_escape_pod_ejections: no escape pod ejects from a transport,
	   starship or platform;
	 - ejected_craft_team_9: pods and pilots are on team 9 instead of the
	   team of the craft they come from;
	 - ejected_craft_skip_setup: pods don't get their AI plan (plan 45), and
	   pilots keep the random speed and direction that every ejected craft
	   starts with, instead of a speed of 80 and a direction based on their
	   craft's;
	 - skirmish_ejections: the craft of a skirmish mission can eject. */
int XwaMissionSettings_NoPilotEjections(void);
int XwaMissionSettings_NoEscapePodEjections(void);
int XwaMissionSettings_EjectedCraftTeam9(void);
int XwaMissionSettings_EjectedCraftSkipSetup(void);
int XwaMissionSettings_SkirmishEjections(void);
/* A player who loses their craft takes the next craft of their flight group
   in any mission, not only in a skirmish (Player_UpdateParticipationState). */
int XwaMissionSettings_PlayerWavesAnyMission(void);
/* The craft-jumping key works in any mission, not only in a quick start or a
   skirmish (Flight_ProcessPlayerActions). */
int XwaMissionSettings_CraftJumpingAnyMission(void);
/* An AI warhead marks its target as attacked by the shooter's team when it
   hits, as any weapon does, and no longer when paifight_fightershootorder
   launches it. */
int XwaMissionSettings_AiWarheadsAttackOnHit(void);
/* A craft's turrets stop firing when one jamming beam is on it, instead of
   three. Each beam adds 0xFFFF to the craft's jamming value, and
   laser_firewarheadlauncher stops the turrets from 0xFFFF instead of
   0x28000. */
int XwaMissionSettings_OneJammingBeamStopsTurrets(void);
/* Mission_InitFlightGroupObjectSlot loads advanced missiles instead of
   missiles in the first launcher of a craft with two launcher types. The
   launcher still gets the missile count. */
int XwaMissionSettings_TwoLauncherAdvancedMissiles(void);
/* FlightObject_UpdateSpecialBehavior leaves a rotary gun turret without a
   target as it is: it doesn't turn it, and doesn't call GameRand for it. */
int XwaMissionSettings_NoTurretIdleSpin(void);
/* paifight_fightershootorder doesn't fire both warheads of a launcher at once for a
   damaged top-tier AI craft. Only Death Star missions still do. */
int XwaMissionSettings_NoTopAiDualWarheads(void);
/* paifight_gunnerselfdefenseorder doesn't aim turrets at the warheads locked
   on their own craft. */
int XwaMissionSettings_NoTurretWarheadSelfDefense(void);
/* paifight_FindNearestAttackerOfMatchingTarget doesn't look for the warheads
   locked on the craft that a gun turret's order protects. */
int XwaMissionSettings_NoTurretWarheadEscortDefense(void);
/* collide_ApplyProximityDamageFalloff does nothing: explosions don't damage
   or push the objects around them. */
int XwaMissionSettings_NoExplosionSplashDamage(void);
/* collide_collisions doesn't check the engine wash of players. */
int XwaMissionSettings_NoEngineWash(void);
/* An AI fighter charges its shields to 2 times its shield strength (100%)
   instead of 4 times (200%). */
int XwaMissionSettings_AiShieldsChargeToFull(void);
/* paifight_TargetHasAttackCapacity uses the limit for several candidates
   when the target is a player, also when the order matches only one
   object. */
int XwaMissionSettings_PlayerAttackerLimitByDifficulty(void);
/* A player's turn rates don't depend on the throttle. */
int XwaMissionSettings_NoThrottleTurnRate(void);
/* A player's turn rates don't depend on the laser and shield energy
   settings. */
int XwaMissionSettings_NoEnergyTurnRate(void);
/* paifight_fightershootorder doesn't set the laser convergence level of an
   attacking AI craft. */
int XwaMissionSettings_NoAiLaserConvergence(void);
/* Every craft starts with laser convergence level 0, and the player's
   convergence key says that convergence isn't available. */
int XwaMissionSettings_NoPlayerLaserConvergence(void);
/* The difficulty doesn't change the AI ranks of the flight groups when
   Mission_Init loads a mission. */
int XwaMissionSettings_NoDifficultyRankChanges(void);
/* An AI craft arriving from hyperspace without a set arrival speed uses
   XwaCraftHyperspace_AiArrivalStopsBeforePoint instead of the stock test. */
int XwaMissionSettings_AiArrivalStopsBeforePoint(void);

/* 1 or 0 when the mission sets the value, -1 for the stock rule. */
int XwaMissionSettings_RedAlert(void);
int XwaMissionSettings_HideHyperspaceExitMessages(void);
/* 1 when the mission hides the "entering area" messages. */
int XwaMissionSettings_HideFriendlyArrivalMessages(void);
/* Whether the arrival messages of a flight group of `iff` are skipped. */
int XwaMissionSettings_SkipArrivalMessages(int iff);
/* Whether the player is put in the turret at this mission time. */
int XwaMissionSettings_ForcePlayerInTurretAt(int hours, int minutes, int seconds);
int XwaMissionSettings_ForcePlayerInTurret(void);

int XwaMissionSettings_PlayerLasersDisabled(void);
int XwaMissionSettings_PlayerWarheadsDisabled(void);
int XwaMissionSettings_WarheadCollisionDamage(void);
int XwaMissionSettings_DamageThroughShieldsOnHard(void);
int XwaMissionSettings_ProximityTriggersCheckCraftOnly(void);
/* Whether AI craft use the hyperspace speeds of the flight settings and of
   their models. 1 unless the mission sets use_hyperspace_speeds to false. */
int XwaMissionSettings_UseHyperspaceSpeeds(void);

/* The number of regions that hyperspace_regions can list. */
#define XWA_HYPERSPACE_REGIONS 4
/* The longest look name, with its terminating 0. */
#define XWA_HYPERSPACE_LOOK_NAME_MAX 32

/* What happens when the player jumps to a region. */
typedef struct XwaHyperspaceRegionRule {
	char look[XWA_HYPERSPACE_LOOK_NAME_MAX]; /* "" for the normal look */
	int abortSound;                          /* the abort sound replaces the arrival sound */
} XwaHyperspaceRegionRule;

/* The rule of a jump to `region`, or NULL when the mission has none. */
const XwaHyperspaceRegionRule* XwaMissionSettings_HyperspaceRegion(int region);

/* The O key, outside the proving grounds: when the mission lists flight
   groups for it, targets a craft of them for player `playerIdx` and returns
   1. Returns 0 to keep the stock key. */
int XwaMissionSettings_TargetKey(int playerIdx);

/* The order of battle. ..._Listed is -1 without a list (the stock rule),
   else whether flight group `flightGroupIdx` is listed; ..._Name is its
   name, or NULL. ..._LineCount is the number of text lines that replace
   the order of battle, and ..._LinesTop their top, or -1. */
int XwaMissionSettings_OrderOfBattleListed(int flightGroupIdx);
const char* XwaMissionSettings_OrderOfBattleName(int flightGroupIdx);
int XwaMissionSettings_OrderOfBattleLineCount(void);
const char* XwaMissionSettings_OrderOfBattleLine(int index);
int XwaMissionSettings_OrderOfBattleLinesTop(void);

#ifdef __cplusplus
}
#endif

#endif
