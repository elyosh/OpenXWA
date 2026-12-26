#ifndef XWA_RUNTIME_MODELS_EFFECT_RECORDS_H
#define XWA_RUNTIME_MODELS_EFFECT_RECORDS_H

/* Records that the game keeps about its explosions and particle effects, for the HD renderer:
 *   - for each explosion object, by slot: why the game made it, what blew up, and where on it;
 *   - the explosions that the game tried to make but couldn't, because no slot was free;
 *   - when each dying craft started dying, and how long it has to die;
 *   - when each craft started dropping chaff, while it does;
 *   - the events that have an effect but no explosion: a flare launched, a part breaking off, a craft
 *     scraping a surface, a hit seen from the cockpit.
 * The particle call sites of the classic code write their explosion's record or their event before they
 * test whether the classic view walk drew the object, so the records don't depend on the classic camera.
 * Times are in flight ticks (4 ms) from this module's own counter. It starts at 0 when a mission loads and
 * never goes back, unlike g_gameTime, which goes back to 0 when the player enters a hangar.
 *
 * Writing them calls no random generator. The game only reads one value back: the lifetime that an
 * explosion's effect gives it (XwaExplosionRecord.lifetime_ticks), which decides when the explosion ends. An
 * explosion without an effect ends as in the original game, so without effect files the simulation doesn't
 * change. The snapshot passes the records to the renderer. When a film starts recording, it saves the counter
 * and the records of the living explosions and dying craft (film_state.h), so a playback starts with the same
 * values. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define XWA_EFFECT_RECORD_NO_SLOT 0xffffu
#define XWA_EFFECT_RECORD_NO_MESH 0xffffu

/* Why the game made an explosion: one value for each kind of spawn site. */
typedef enum XwaEffectCause {
	XWA_EFFECT_CAUSE_NONE = 0, /* no record: the slot's explosion wasn't made by a site that writes one */
	XWA_EFFECT_CAUSE_CRAFT_DESTROYED,
	XWA_EFFECT_CAUSE_HULL_EXPLOSION,
	XWA_EFFECT_CAUSE_DYING_FRAGMENT,
	XWA_EFFECT_CAUSE_PART_FRAGMENT,
	XWA_EFFECT_CAUSE_BREAKUP_CLOUD,
	XWA_EFFECT_CAUSE_COMPONENT_DESTROYED,
	XWA_EFFECT_CAUSE_PART_DESTROYED,
	XWA_EFFECT_CAUSE_RUBBLE_DESTROYED,
	XWA_EFFECT_CAUSE_WARHEAD_HIT,
	XWA_EFFECT_CAUSE_WARHEAD_DETONATED,
	XWA_EFFECT_CAUSE_SHOT_DESTROYED,
	XWA_EFFECT_CAUSE_SHOT_HIT_SHOT,
	XWA_EFFECT_CAUSE_LASER_SPARK,
	XWA_EFFECT_CAUSE_MAG_PULSE_SPARK,
	XWA_EFFECT_CAUSE_STATIC_HIT,
	XWA_EFFECT_CAUSE_STATIC_DESTROYED,
	XWA_EFFECT_CAUSE_EMPLACEMENT_COLLISION,
	XWA_EFFECT_CAUSE_CHAFF,
	XWA_EFFECT_CAUSE_DEATH_STAR_NODE,
	XWA_EFFECT_CAUSE_DEATH_STAR_REACTOR_HIT,
	XWA_EFFECT_CAUSE_DEATH_STAR_REACTOR_BLAST,
	XWA_EFFECT_CAUSE_DEATH_STAR_SHOCKWAVE,
	/* Events without an explosion: they take no slot, have no object and change nothing in the game. */
	XWA_EFFECT_CAUSE_LAUNCHED,      /* a flare is launched; its source is the flare */
	XWA_EFFECT_CAUSE_PART_DETACHED, /* a part breaks off a craft; its source is the part */
	XWA_EFFECT_CAUSE_SCRAPE,        /* a craft scrapes a surface; its source is what it scrapes */
	XWA_EFFECT_CAUSE_COCKPIT_HIT,   /* a hit through the player's shields, seen from the cockpit */
	XWA_EFFECT_CAUSE_COUNT
} XwaEffectCause;

/* Returns the cause's name, as mod files write it ("craft_destroyed"). XWA_EFFECT_CAUSE_NONE is
 * "unrecorded". The chaff objects' cause is named "chaff", but the `chaff` rule is the state's
 * (XwaChaffRecord): no rule reads the cause. */
const char* XwaEffectCause_Name(int cause);
/* Returns whether the cause makes an explosion, rather than an event without one. */
int XwaEffectCause_HasExplosion(int cause);

/* What can be true of a cause's explosions, for the rules' keys that the effect editor shows. */
typedef enum XwaEffectCauseFact {
	XWA_EFFECT_CAUSE_HAS_WEAPON = 1u << 0, /* it can have a weapon, which the `weapon` entries match */
	XWA_EFFECT_CAUSE_ON_SHIELDS = 1u << 1, /* it can be a hit on shields, which the `shielded` part takes */
	XWA_EFFECT_CAUSE_DROPPED = 1u << 2,    /* the game can drop it, and `draw_dropped` says if it's drawn */
} XwaEffectCauseFact;

/* Returns, for the effect editor, when the cause happens and what its source is (what the `genus` and
   `type` entries match), such as "the craft". */
const char* XwaEffectCause_Help(int cause);
const char* XwaEffectCause_Source(int cause);
/* Returns the cause's XwaEffectCauseFact bits. */
unsigned XwaEffectCause_Facts(int cause);

/* XwaExplosionRecord.flags. */
enum {
	/* local_position is set. */
	XWA_EXPLOSION_RECORD_HAS_POINT = 1u << 0,
	/* normal is set. */
	XWA_EXPLOSION_RECORD_HAS_NORMAL = 1u << 1,
	/* A hit on a target that still had shields: the game halved the size. */
	XWA_EXPLOSION_RECORD_SHIELDED = 1u << 2,
	/* The hull explosion that the game forces at the end of a dying ship, at the centre of its first main
	   hull mesh. */
	XWA_EXPLOSION_RECORD_FINAL = 1u << 3,
	/* A hit on the model's bounding box instead of one of its faces: the point is on the box, off the hull,
	   there's no normal, and `component` is the mesh nearest the point. */
	XWA_EXPLOSION_RECORD_BOX_HIT = 1u << 4,
	/* The hit left a new mark on the hull. */
	XWA_EXPLOSION_RECORD_HULL_MARK = 1u << 5,
};

/* Why an explosion was made, and what blew up. Lengths and points are in game units. Points and normals are
 * in the source's model axes, the axes of its OPT: the game turns them into the world as side * x - forward *
 * y + up * z. */
typedef struct XwaExplosionRecord {
	uint32_t start_tick;  /* XwaEffectRecords_Tick when the explosion started */
	uint8_t cause;        /* XwaEffectCause */
	uint8_t flags;        /* XWA_EXPLOSION_RECORD_* */
	uint8_t index;        /* for the breakup cloud and the Death Star's reactor: which one, from 0 */
	uint8_t count;        /* of how many; 0 when there's no series */
	uint16_t source_slot; /* what blew up or was hit: for a hull explosion, the dying ship; for a hit, the
							 target. XWA_EFFECT_RECORD_NO_SLOT when there's none */
	uint16_t source_type; /* its object type when the explosion started, 0 when there's no source */
	uint16_t weapon_type; /* the projectile's type, for hits and detonations; 0 otherwise */
	uint16_t component;   /* the mesh, for component and hull explosions, broken-off parts and box hits;
							 XWA_EFFECT_RECORD_NO_MESH otherwise */
	/* The model that `component` is a mesh of: the source's type, or for a broken-off part, its craft's. 0
	   without a component. A part_detached event's rules match this type. */
	uint16_t model_type;
	int32_t source_length; /* the length of what blew up, before the genus rules divide it */
	/* The source's orientation when the explosion started, as XwaFlightObject.rows: side, forward and up
	   (Q15). A craft that becomes its explosion keeps its heading and pitch, but not its roll. */
	int16_t source_rows[9];
	float local_position[3]; /* where the explosion is on the source */
	float normal[3];         /* the surface's outward normal there, unit length */
	/* The effect that the rules picked when the explosion started (effects.h): its index, or
	   XWA_EFFECT_NONE (0xffff), and its variant. `unplaced` is 0 when the rule says that a
	   dropped explosion isn't drawn (`draw_dropped: false`). The pick only depends on the rest of the record,
	   so films don't save these fields: a playback picks them again. */
	uint16_t effect;
	uint16_t variant;
	uint8_t unplaced;
	/* the `scale` of the source's model settings, which multiplies the effect's lengths; 0 counts as 1 */
	float scale;
	/* How many ticks the explosion lasts from start_tick, from its effect
	   (XwaEffects_LifetimeTicks). 0: it ends after the last image of its image group, as in the
	   original game. It's set once, when the explosion starts, and films save it: a playback of an older film
	   keeps the original's ends. */
	uint32_t lifetime_ticks;
} XwaExplosionRecord;

/* An event that has an effect but no explosion object: an explosion that the game tried to make and couldn't,
 * because no slot was free, or an event without an explosion (XwaEffectCause_HasExplosion is 0 for its
 * cause). start_tick is when it happened. */
typedef struct XwaExplosionEvent {
	XwaExplosionRecord record;
	int32_t world_pos[3];
	uint8_t region;
} XwaExplosionEvent;

/* When a dying craft started dying, and how long the game gave it. Its time left is its lifetimeTimer.
 * `record` holds the effect that the `dying` rule picked (effects.h), with the craft as its source,
 * as it was when it started dying. Like an explosion's effect, it only depends on the rest, so films don't
 * save it: a playback picks it again. */
typedef struct XwaDyingRecord {
	uint32_t start_tick;
	int32_t ticks; /* 0 when the slot's craft isn't dying */
	XwaExplosionRecord record;
} XwaDyingRecord;

/* When a craft started dropping chaff. The `chaff` rule picked `record`'s effect then, with the craft as its
 * source. The state lasts while the game makes the chaff's particles: from the first step that the craft
 * drops chaff to the last one, or until it stops flying normally. */
typedef struct XwaChaffRecord {
	uint32_t start_tick;
	uint32_t seen_tick; /* the last step's tick that dropped chaff */
	uint8_t active;
	XwaExplosionRecord record;
} XwaChaffRecord;

/* At most this many events are kept between two snapshots; past it, the oldest are dropped. */
#define XWA_EFFECT_RECORDS_MAX_EVENTS 1024

/* ---- the game's side ----------------------------------------------- */

/* Clears every record and starts the counter at 0. Called when a mission loads. */
void XwaEffectRecords_LoadMission(void);
/* Advances the counter by a step's ticks, at the end of the step. A craft that didn't drop chaff in the step
   stops its chaff state. */
void XwaEffectRecords_AdvanceTicks(uint16_t elapsedTicks);
uint32_t XwaEffectRecords_Tick(void);

/* Picks the effect and the lifetime of each explosion whose record was started or changed since the last
   call, and starts the countdown of the lifetime: the object's lifetimeTimer. Call it at the end of each
   flight step, when the spawn sites have finished their records, with the ticks that the step took (they're
   counted as already gone). The snapshot also calls it, with 0, in case a step stopped early. Unplaced
   explosions get their effect when they're added. */
void XwaEffectRecords_PickEffects(uint16_t stepTicks);
/* Writes into `record` the effect that the rules give it. `explosion_id` is its slot, or the hash of its
   position for an explosion without a slot. A record with no cause, no source slot and no source type
   belongs to an empty slot, and gets no effect. */
void XwaEffectRecords_Pick(XwaExplosionRecord* record, uint32_t explosion_id);
/* Picks the effect of every slot's explosion, dying craft and craft dropping chaff again: after a film
   restores the records, or after the effect files are reloaded or rebuilt. Lifetimes don't change. */
void XwaEffectRecords_PickAllEffects(void);
/* The same for the explosions and dying craft in the `count` slots of `slots`, after a multiplayer flight
   restores their records. */
void XwaEffectRecords_PickRegionEffects(const uint16_t* slots, uint32_t count);
/* Returns whether the explosion in `slot` ends by its lifetime instead of after the last image of its
   image group. The frame advance calls it, so it picks the effect at once if the slot is still waiting for
   the end of the step. The countdown still starts at the end of the step. */
int XwaEffectRecords_EndsByLifetime(uint32_t slot);
/* Returns whether the countdown of the lifetime of the explosion in `slot` has started: it ends by its
   lifetime, and the step that made it is over. */
int XwaEffectRecords_LifetimeCounting(uint32_t slot);
/* Counts the lifetimes of the explosions in the local transient slots, and ends an explosion when its time is
   up. The game doesn't count the timers of these slots. Call it on every step. */
void XwaEffectRecords_CountTransientLifetimes(void);

/* Returns the record of the explosion in `slot`, or NULL when the slot is out of range. */
XwaExplosionRecord* XwaEffectRecords_Explosion(uint32_t slot);
/* Clears the record of `slot`. The slot allocators call it, so an explosion made by a site that writes no
   record has none. */
void XwaEffectRecords_ClearExplosion(uint32_t slot);
/* Clears `record`, a record of no slot, and sets its cause and start tick: for an unplaced explosion. */
void XwaEffectRecords_InitRecord(XwaExplosionRecord* record, int cause);
/* Starts the record of the explosion in `slot`: clears it and sets its cause and start tick. Returns it, or
   NULL when the slot is out of range. */
XwaExplosionRecord* XwaEffectRecords_StartExplosion(uint32_t slot, int cause);
/* Copies `source`, a record that a spawn site filled in before it had a slot, into the record of `slot`.
   Returns the slot's record, or NULL when the slot is out of range.
   Write a slot's record only through StartExplosion, SetExplosion or SetCause: they mark it so that
   XwaEffectRecords_PickEffects picks its effect. Its fields can then change until the end of the step. */
XwaExplosionRecord* XwaEffectRecords_SetExplosion(uint32_t slot, const XwaExplosionRecord* source);
/* Sets the cause of the record that collide_ConvertObjectToExplosion started for `slot`, keeping its source
   and start tick. Returns the record, or NULL when the slot is out of range. */
XwaExplosionRecord* XwaEffectRecords_SetCause(uint32_t slot, int cause);
/* Sets the record's source to the object in `sourceSlot`: its slot, type, length (its type's maxBoundsExtent)
   and orientation. */
void XwaEffectRecords_SetSource(XwaExplosionRecord* record, uint32_t sourceSlot);
/* Sets the record's point from a point in the world, in its source's model axes. Needs the source. */
void XwaEffectRecords_SetPointFromWorld(XwaExplosionRecord* record, int32_t worldX, int32_t worldY,
										int32_t worldZ);
/* Sets the record's point from the last collision test, which hit its source: the face's point and normal
   when it hit a face of the model, or the hit point and the mesh nearest it when it hit the model's box
   (XWA_EXPLOSION_RECORD_BOX_HIT). Needs the source. */
void XwaEffectRecords_SetPointFromHit(XwaExplosionRecord* record);
/* Adds the explosion that `record` describes to the events, at the world point, as an explosion without a
   slot. Returns the event's record, which can change until the end of the step. */
XwaExplosionRecord* XwaEffectRecords_AddUnplaced(const XwaExplosionRecord* record, int32_t worldX,
												 int32_t worldY, int32_t worldZ);
/* Adds the explosion as XwaEffectRecords_AddUnplaced does, but at the record's point on its source, or at
   the source's position when it has no point. The world point comes from the source's cached orientation,
   so the call changes nothing in the game. */
void XwaEffectRecords_AddUnplacedOnSource(const XwaExplosionRecord* record);

/* These track the projectile whose damage collide_damagecraft is applying, for the explosions of the
   components it destroys: Craft_DamageComponent only knows the shooter. Begin takes the damage's source
   slot. DamageWeapon returns the projectile's type, or 0 when the damage doesn't come from a projectile,
   until End. */
void XwaEffectRecords_BeginDamage(uint32_t damageSourceSlot);
void XwaEffectRecords_EndDamage(void);
uint16_t XwaEffectRecords_DamageWeapon(void);

/* Notes that collide_laserhitcraft recorded a hit on `targetSlot` in `record`: the record of its
   explosion's slot, or of its event when it had no object. */
void XwaEffectRecords_NoteHit(uint32_t targetSlot, XwaExplosionRecord* record);
/* Marks the hit that collide_laserhitcraft just recorded on `targetSlot` as having left a new hull mark:
   sets XWA_EXPLOSION_RECORD_HULL_MARK on its record, or on its event when it had no object. The record
   stays open until the end of the step. */
void XwaEffectRecords_SetHullMark(uint32_t targetSlot);

/* Starts the record of an event without an explosion (XwaEffectCause_HasExplosion is 0 for `cause`), with the
   object in `sourceSlot` as its source. The caller fills in the rest, then adds it with
   XwaEffectRecords_AddEvent. */
void XwaEffectRecords_InitEvent(XwaExplosionRecord* record, int cause, uint32_t sourceSlot);
/* Adds the event that `record` describes, at its source's position, and picks its effect. */
void XwaEffectRecords_AddEvent(const XwaExplosionRecord* record);

/* Notes that the craft in `slot` drops chaff in this step. The first step starts its chaff state and picks
   its effect. */
void XwaEffectRecords_DropChaff(uint32_t slot);
/* Returns the chaff record of `slot`, or NULL when the slot is out of range. */
XwaChaffRecord* XwaEffectRecords_Chaff(uint32_t slot);

/* Starts the dying state of the craft in `slot`, with `ticks` to live, and picks its dying effect. */
void XwaEffectRecords_StartDying(uint32_t slot, int32_t ticks);
/* Returns the dying record of `slot`, or NULL when the slot is out of range. */
XwaDyingRecord* XwaEffectRecords_Dying(uint32_t slot);

/* ---- the snapshot's side ------------------------------------------- */

/* These give the events since the last XwaEffectRecords_TakePending, oldest first. */
uint32_t XwaEffectRecords_EventCount(void);
const XwaExplosionEvent* XwaEffectRecords_EventAt(uint32_t index);
/* Forgets them, once the snapshot has them. Returns how many were dropped since the last call because the
   list was full. */
uint32_t XwaEffectRecords_TakePending(void);

/* ---- films --------------------------------------------------------- */

/* Sets the counter: a film's playback starts from the value that its recording had. */
void XwaEffectRecords_SetTick(uint32_t tick);
/* Clears the explosion, dying and chaff records of every slot, before a film's playback restores its own. */
void XwaEffectRecords_ClearAll(void);
/* Clears the explosion and dying records of the regions' slots, before a multiplayer flight restores its own.
   The local transient slots keep theirs: the world state doesn't save their objects. */
void XwaEffectRecords_ClearRegions(void);

/* Fills the record of the explosion of a projectile's hit on a static object.
   The hit may have destroyed the static, so `staticType` and `weaponType` are
   the object types of the static and the projectile before the hit. */
void XwaEffectRecords_SetStaticHit(XwaExplosionRecord* record, unsigned int staticObjIdx, uint16_t staticType,
								   uint16_t weaponType);
/* The cause of that explosion. Called after the hit, with the type and genus
   that the static had before it. */
int XwaEffectRecords_StaticHitCause(unsigned int staticObjIdx, uint16_t staticType, uint16_t genusId);

#ifdef __cplusplus
}
#endif

#endif
