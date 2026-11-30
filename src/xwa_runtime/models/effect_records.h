#ifndef XWA_RUNTIME_MODELS_EFFECT_RECORDS_H
#define XWA_RUNTIME_MODELS_EFFECT_RECORDS_H

/* Records that the game keeps about its explosions and particle effects, for the HD renderer:
 *   - for each explosion object, by slot: why the game made it, what blew up, and where on it;
 *   - the explosions that the game tried to make but couldn't, because no slot was free;
 *   - when each dying craft started dying, and how long it has to die;
 *   - the particle effects that the game's call sites would make. They're recorded before the sites test
 *     whether the classic view walk drew the object, so they don't depend on the classic camera.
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
typedef enum XwaExplosionCause {
	XWA_EXPLOSION_CAUSE_NONE = 0, /* no record: the slot's explosion wasn't made by a site that writes one */
	XWA_EXPLOSION_CAUSE_CRAFT_DESTROYED,
	XWA_EXPLOSION_CAUSE_HULL_EXPLOSION,
	XWA_EXPLOSION_CAUSE_DYING_FRAGMENT,
	XWA_EXPLOSION_CAUSE_PART_FRAGMENT,
	XWA_EXPLOSION_CAUSE_BREAKUP_CLOUD,
	XWA_EXPLOSION_CAUSE_COMPONENT_DESTROYED,
	XWA_EXPLOSION_CAUSE_PART_DESTROYED,
	XWA_EXPLOSION_CAUSE_RUBBLE_DESTROYED,
	XWA_EXPLOSION_CAUSE_WARHEAD_HIT,
	XWA_EXPLOSION_CAUSE_WARHEAD_DETONATED,
	XWA_EXPLOSION_CAUSE_SHOT_DESTROYED,
	XWA_EXPLOSION_CAUSE_SHOT_HIT_SHOT,
	XWA_EXPLOSION_CAUSE_LASER_SPARK,
	XWA_EXPLOSION_CAUSE_MAG_PULSE_SPARK,
	XWA_EXPLOSION_CAUSE_STATIC_HIT,
	XWA_EXPLOSION_CAUSE_STATIC_DESTROYED,
	XWA_EXPLOSION_CAUSE_EMPLACEMENT_COLLISION,
	XWA_EXPLOSION_CAUSE_CHAFF,
	XWA_EXPLOSION_CAUSE_DEATH_STAR_NODE,
	XWA_EXPLOSION_CAUSE_DEATH_STAR_REACTOR_HIT,
	XWA_EXPLOSION_CAUSE_DEATH_STAR_REACTOR_BLAST,
	XWA_EXPLOSION_CAUSE_DEATH_STAR_SHOCKWAVE,
	XWA_EXPLOSION_CAUSE_COUNT
} XwaExplosionCause;

/* The cause's name, as mod files write it ("craft_destroyed"). XWA_EXPLOSION_CAUSE_NONE is "unrecorded". */
const char* XwaExplosionCause_Name(int cause);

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
};

/* Why an explosion was made, and what blew up. Lengths and points are in game units. Points and normals are
 * in the source's model axes, the axes of its OPT: the game turns them into the world as side * x - forward *
 * y + up * z. */
typedef struct XwaExplosionRecord {
	uint32_t start_tick;  /* XwaEffectRecords_Tick when the explosion started */
	uint8_t cause;        /* XwaExplosionCause */
	uint8_t flags;        /* XWA_EXPLOSION_RECORD_* */
	uint8_t index;        /* for the breakup cloud and the Death Star's reactor: which one, from 0 */
	uint8_t count;        /* of how many; 0 when there's no series */
	uint16_t source_slot; /* what blew up or was hit: for a hull explosion, the dying ship; for a hit, the
							 target. XWA_EFFECT_RECORD_NO_SLOT when there's none */
	uint16_t source_type; /* its object type when the explosion started, 0 when there's no source */
	uint16_t weapon_type; /* the projectile's type, for hits and detonations; 0 otherwise */
	uint16_t component; /* the mesh, for component and hull explosions; XWA_EFFECT_RECORD_NO_MESH otherwise */
	int32_t source_length; /* the length of what blew up, before the genus rules divide it */
	/* The source's orientation when the explosion started, as XwaFlightObject.rows: side, forward and up
	   (Q15). A craft that becomes its explosion keeps its heading and pitch, but not its roll. */
	int16_t source_rows[9];
	float local_position[3]; /* where the explosion is on the source */
	float normal[3];         /* the surface's outward normal there, unit length */
	/* The effect that the rules picked when the explosion started (explosion_effects.h): its index, or
	   XWA_EXPLOSION_EFFECT_NONE (0xffff), and its variant. `unplaced` is 0 when the rule says that a
	   dropped explosion isn't drawn (`draw_dropped: false`). The pick only depends on the rest of the record, so films don't save
	   these fields: a playback picks them again. */
	uint16_t effect;
	uint16_t variant;
	uint8_t unplaced;
	/* the `scale` of the source's model settings, which multiplies the effect's lengths; 0 counts as 1 */
	float scale;
	/* How many ticks the explosion lasts from start_tick, from its effect
	   (XwaExplosionEffects_LifetimeTicks). 0: it ends after the last image of its image group, as in the
	   original game. It's set once, when the explosion starts, and films save it: a playback of an older film
	   keeps the original's ends. */
	uint32_t lifetime_ticks;
} XwaExplosionRecord;

/* An explosion that the game tried to make and couldn't, because no slot was free. The record has no object,
 * so no group: start_tick is when the game tried. */
typedef struct XwaExplosionEvent {
	XwaExplosionRecord record;
	int32_t world_pos[3];
	uint8_t region;
} XwaExplosionEvent;

/* When a dying craft started dying, and how long the game gave it. Its time left is its lifetimeTimer.
 * `record` holds the effect that the `dying` rule picked (explosion_effects.h), with the craft as its source,
 * as it was when it started dying. Like an explosion's effect, it only depends on the rest, so films don't
 * save it: a playback picks it again. */
typedef struct XwaDyingRecord {
	uint32_t start_tick;
	int32_t ticks; /* 0 when the slot's craft isn't dying */
	XwaExplosionRecord record;
} XwaDyingRecord;

/* The call sites of the classic particle effects. A site makes one particle effect type, or picks one of
 * several types. */
typedef enum XwaParticleSite {
	XWA_PARTICLE_SITE_NONE = 0,
	XWA_PARTICLE_SITE_CHAFF,               /* a craft drops chaff: type 10 */
	XWA_PARTICLE_SITE_FLARE,               /* a flare is launched: type 12 */
	XWA_PARTICLE_SITE_COMPONENT_DESTROYED, /* types 11 and 8 */
	XWA_PARTICLE_SITE_PART_DETACHED,       /* a part breaks off: type 3 */
	XWA_PARTICLE_SITE_HULL_EXPLOSION,      /* a dying ship's hull explosion: type 8, 5 or 0 */
	XWA_PARTICLE_SITE_FIGHTER_DESTROYED,   /* type 6, in the world */
	XWA_PARTICLE_SITE_CRAFT_DYING,         /* type 1, or the sprites of group 2008 */
	XWA_PARTICLE_SITE_HULL_HIT,    /* a shot hits a hull (collide_laserhitcraft): 7, 0, 8, 11, 5 or 1 */
	XWA_PARTICLE_SITE_HIT_MARK,    /* a shot hits a craft and may leave a hull mark: 0 and 11 */
	XWA_PARTICLE_SITE_SCRAPE,      /* a craft scrapes a surface: type 5 */
	XWA_PARTICLE_SITE_COCKPIT_HIT, /* a hit through the player's shields, in the cockpit: 2 or 4 */
	XWA_PARTICLE_SITE_COUNT
} XwaParticleSite;

/* The site's name ("hull_hit"), or "none". */
const char* XwaParticleSite_Name(int site);

/* XwaParticleRequest.flags. */
enum {
	/* offset is set. Without it, the classic code picks the place at random: a vertex of `mesh`, a cockpit
	   hardpoint, or the owner's centre. */
	XWA_PARTICLE_REQUEST_HAS_OFFSET = 1u << 0,
	/* direction is set. */
	XWA_PARTICLE_REQUEST_HAS_DIRECTION = 1u << 1,
	/* A hit on a face of the model: offset and direction are the face's point and normal. */
	XWA_PARTICLE_REQUEST_FACE_HIT = 1u << 2,
	/* A hit on the model's bounding box: offset is the hit point, and there's no normal. */
	XWA_PARTICLE_REQUEST_BOX_HIT = 1u << 3,
	/* The target still had shields. */
	XWA_PARTICLE_REQUEST_SHIELDED = 1u << 4,
};

/* A particle effect that a call site would make. Offsets and directions are in the model axes of the owner,
 * as for XwaExplosionRecord, in game units. */
typedef struct XwaParticleRequest {
	uint32_t tick;
	uint8_t site;  /* XwaParticleSite */
	uint8_t flags; /* XWA_PARTICLE_REQUEST_* */
	uint8_t region;
	uint8_t reserved;
	uint16_t owner_slot; /* the object it's attached to, or XWA_EFFECT_RECORD_NO_SLOT in the world */
	uint16_t owner_signature;
	uint16_t owner_type;
	uint16_t
		model_type; /* the model that `mesh` belongs to: the owner's, or for a broken-off part, its craft's */
	uint16_t mesh;  /* XWA_EFFECT_RECORD_NO_MESH when there's none */
	uint16_t weapon_type; /* the projectile's type, for hits; 0 otherwise */
	int32_t world_pos[3]; /* the owner's position, or the effect's place in the world */
	float offset[3];
	float direction[3];
	float velocity[3]; /* an effect in the world: the velocity that the classic code gives it, the object's
						  move direction (Q15) times its speed */
	float spread[3];   /* half sizes, around offset, of the box in which the classic code picks the place */
} XwaParticleRequest;

/* At most this many unplaced explosions and particle requests are kept between two snapshots; past it, the
 * oldest are dropped. */
#define XWA_EFFECT_RECORDS_MAX_EVENTS 512
#define XWA_EFFECT_RECORDS_MAX_REQUESTS 512

/* ---- the game's side ----------------------------------------------- */

/* Clears every record and starts the counter at 0. Called when a mission loads. */
void XwaEffectRecords_LoadMission(void);
/* Advances the counter by a step's ticks. */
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
/* Picks the effect of every slot's explosion and dying craft again: after a film restores the records, or after
   the effect files are reloaded. Lifetimes don't change. */
void XwaEffectRecords_PickAllEffects(void);
/* Whether the explosion in `slot` ends by its lifetime instead of after the last image of its image group.
   The frame advance asks it, so it picks the effect at once if the slot is still waiting for the end of the
   step; the countdown still starts at the end of the step. */
int XwaEffectRecords_EndsByLifetime(uint32_t slot);
/* Whether the countdown of the lifetime of the explosion in `slot` has started: it ends by its lifetime, and
   the step that made it is over. */
int XwaEffectRecords_LifetimeCounting(uint32_t slot);

/* The record of the explosion in `slot`, or NULL when the slot is out of range. */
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
   when it hit a face of the model, or the hit point when it hit the model's box. Needs the source. */
void XwaEffectRecords_SetPointFromHit(XwaExplosionRecord* record);
/* Adds the explosion that `record` describes to the unplaced explosions, at the world point. */
void XwaEffectRecords_AddUnplaced(const XwaExplosionRecord* record, int32_t worldX, int32_t worldY,
								  int32_t worldZ);
/* The same, at the record's point on its source, or at the source's position without a point. The world point
   comes from the source's cached orientation, so the call changes nothing in the game. */
void XwaEffectRecords_AddUnplacedOnSource(const XwaExplosionRecord* record);

/* The projectile whose damage collide_damagecraft is applying, for the explosions of the components it
   destroys: Craft_DamageComponent only knows the shooter. Begin takes the damage's source slot; DamageWeapon
   returns its type when it's a projectile, 0 otherwise, until End. */
void XwaEffectRecords_BeginDamage(uint32_t damageSourceSlot);
void XwaEffectRecords_EndDamage(void);
uint16_t XwaEffectRecords_DamageWeapon(void);

/* The craft in `slot` starts dying, with `ticks` to live. Picks its dying effect. */
void XwaEffectRecords_StartDying(uint32_t slot, int32_t ticks);
/* The dying record of `slot`, or NULL when the slot is out of range. */
XwaDyingRecord* XwaEffectRecords_Dying(uint32_t slot);

/* Adds a request for `site`, attached to the object in `ownerSlot` (XWA_EFFECT_RECORD_NO_SLOT: in the world,
   at the world point that the caller sets). Sets the tick, the region, the owner's signature, type and
   position, and the model type; the caller sets the rest. Returns the request, or NULL when the owner is out
   of range. */
XwaParticleRequest* XwaEffectRecords_AddParticleRequest(int site, uint32_t ownerSlot);
/* Sets the request's place from the last collision test, which hit its owner, as
   XwaEffectRecords_SetPointFromHit does. */
void XwaEffectRecords_SetRequestFromHit(XwaParticleRequest* request);

/* ---- the snapshot's side ------------------------------------------- */

/* The unplaced explosions and the particle requests since the last XwaEffectRecords_TakePending, oldest
 * first. */
uint32_t XwaEffectRecords_UnplacedCount(void);
const XwaExplosionEvent* XwaEffectRecords_UnplacedAt(uint32_t index);
uint32_t XwaEffectRecords_RequestCount(void);
const XwaParticleRequest* XwaEffectRecords_RequestAt(uint32_t index);
/* Forgets them, once the snapshot has them. Returns how many were dropped since the last call because the
   lists were full. */
uint32_t XwaEffectRecords_TakePending(void);

/* ---- films --------------------------------------------------------- */

/* Sets the counter: a film's playback starts from the value that its recording had. */
void XwaEffectRecords_SetTick(uint32_t tick);
/* Clears the explosion and dying records of every slot, before a film's playback restores its own. */
void XwaEffectRecords_ClearAll(void);

#ifdef __cplusplus
}
#endif

#endif
