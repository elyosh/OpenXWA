#include "xwa_runtime/models/effect_records.h"

#include "xwa_runtime/models/explosion_effects.h"

#include "xwa/assets/model_mesh.h"
#include "xwa/assets/object_type_info.h"
#include "xwa/flight/object/collision.h"
#include "xwa/flight/object/object.h"
#include "xwa/flight/player/player.h"
#include "xwa/render/renderer.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

/* Modern port module; no original counterpart. */

static const char* const s_causeNames[XWA_EXPLOSION_CAUSE_COUNT] = {
	"unrecorded",
	"craft_destroyed",
	"hull_explosion",
	"dying_fragment",
	"part_fragment",
	"breakup_cloud",
	"component_destroyed",
	"part_destroyed",
	"rubble_destroyed",
	"warhead_hit",
	"warhead_detonated",
	"shot_destroyed",
	"shot_hit_shot",
	"laser_spark",
	"mag_pulse_spark",
	"static_hit",
	"static_destroyed",
	"emplacement_collision",
	"chaff",
	"death_star_node",
	"death_star_reactor_hit",
	"death_star_reactor_blast",
	"death_star_shockwave",
};

static const char* const s_siteNames[XWA_PARTICLE_SITE_COUNT] = {
	"none",
	"chaff",
	"flare",
	"component_destroyed",
	"part_detached",
	"hull_explosion",
	"fighter_destroyed",
	"craft_dying",
	"hull_hit",
	"hit_mark",
	"scrape",
	"cockpit_hit",
};

static uint32_t s_tick;
static XwaExplosionRecord s_explosions[XWA_MAX_OBJECTS];
/* The slots whose explosion record was started or changed since the last XwaEffectRecords_PickEffects.
   s_pickPending is PICK_NEEDED until the effect is picked, then PICKED until the end of the step starts the
   countdown of the lifetime. */
enum { PICK_NONE = 0, PICK_NEEDED, PICKED };
static uint16_t s_pickSlots[XWA_MAX_OBJECTS];
static uint8_t s_pickPending[XWA_MAX_OBJECTS];
static uint32_t s_pickCount;
static XwaDyingRecord s_dying[XWA_MAX_OBJECTS];
static uint16_t s_damageWeapon;

/* The pending lists are rings: `start` is the oldest entry. */
static XwaExplosionEvent s_events[XWA_EFFECT_RECORDS_MAX_EVENTS];
static uint32_t s_eventStart;
static uint32_t s_eventCount;
static XwaParticleRequest s_requests[XWA_EFFECT_RECORDS_MAX_REQUESTS];
static uint32_t s_requestStart;
static uint32_t s_requestCount;
static uint32_t s_dropped;

const char* XwaExplosionCause_Name(int cause) {
	return cause > 0 && cause < XWA_EXPLOSION_CAUSE_COUNT ? s_causeNames[cause] : s_causeNames[0];
}

const char* XwaParticleSite_Name(int site) {
	return site > 0 && site < XWA_PARTICLE_SITE_COUNT ? s_siteNames[site] : s_siteNames[0];
}

static void EffectRecords_Clear(XwaExplosionRecord* record);

static void EffectRecords_ClearPending(void) {
	s_eventStart = 0;
	s_eventCount = 0;
	s_requestStart = 0;
	s_requestCount = 0;
	s_dropped = 0;
}

void XwaEffectRecords_ClearAll(void) {
	uint32_t slot;

	memset(s_dying, 0, sizeof s_dying);
	memset(s_pickPending, 0, sizeof s_pickPending);
	s_pickCount = 0;
	for (slot = 0; slot < XWA_MAX_OBJECTS; ++slot) {
		EffectRecords_Clear(&s_explosions[slot]);
	}
}

void XwaEffectRecords_LoadMission(void) {
	s_tick = 0;
	s_damageWeapon = 0;
	XwaEffectRecords_ClearAll();
	EffectRecords_ClearPending();
}

void XwaEffectRecords_AdvanceTicks(uint16_t elapsedTicks) { s_tick += elapsedTicks; }

uint32_t XwaEffectRecords_Tick(void) { return s_tick; }

void XwaEffectRecords_SetTick(uint32_t tick) { s_tick = tick; }

/* The region of the object in `slot`, as the snapshot gives it: a local transient slot is in the local
   player's region. Past the regions' slots, it's the region being simulated. */
static uint8_t EffectRecords_SlotRegion(uint32_t slot) {
	if (slot >= g_localTransientSlotStart && slot < g_localTransientSlotEnd) {
		return (uint8_t)g_players[g_localPlayer].regionIndex;
	}
	if (g_objectSlotsPerRegion != 0 && slot < g_regionObjectSlotEnd) {
		return (uint8_t)(slot / g_objectSlotsPerRegion);
	}
	return (uint8_t)regionIdx;
}

XwaExplosionRecord* XwaEffectRecords_Explosion(uint32_t slot) {
	return slot < XWA_MAX_OBJECTS ? &s_explosions[slot] : NULL;
}

static void EffectRecords_Clear(XwaExplosionRecord* record) {
	memset(record, 0, sizeof *record);
	record->source_slot = XWA_EFFECT_RECORD_NO_SLOT;
	record->component = XWA_EFFECT_RECORD_NO_MESH;
	record->effect = 0xffffu;
}

void XwaEffectRecords_ClearExplosion(uint32_t slot) {
	XwaExplosionRecord* record = XwaEffectRecords_Explosion(slot);

	if (record != NULL) {
		EffectRecords_Clear(record);
	}
}

void XwaEffectRecords_InitRecord(XwaExplosionRecord* record, int cause) {
	EffectRecords_Clear(record);
	record->cause = (uint8_t)cause;
	record->start_tick = s_tick;
}

/* Marks the explosion in `slot` to get its effect at the next XwaEffectRecords_PickEffects, when its spawn
   site has finished writing its record. */
static void EffectRecords_PickLater(uint32_t slot) {
	if (slot >= XWA_MAX_OBJECTS) {
		return;
	}
	if (s_pickPending[slot] == PICK_NONE) {
		s_pickSlots[s_pickCount++] = (uint16_t)slot;
	}
	/* a record changed after an early pick is picked again */
	s_pickPending[slot] = PICK_NEEDED;
}

/* Writes into `record` the effect that the rules give it. `explosion_id` is its slot, or the hash of its
   position for an explosion without a slot. A record with no cause, no source slot and no source type
   belongs to an empty slot, and gets no effect. */
static void EffectRecords_Pick(XwaExplosionRecord* record, uint32_t explosion_id) {
	XwaExplosionPick pick = { XWA_EXPLOSION_EFFECT_NONE, 0, 1, XWA_EXPLOSION_RULE_NONE, 1.0f };

	if (record->cause != XWA_EXPLOSION_CAUSE_NONE || record->source_slot != XWA_EFFECT_RECORD_NO_SLOT ||
		record->source_type != 0) {
		pick = XwaExplosionEffects_Pick(record, explosion_id);
	}
	record->effect = pick.effect;
	record->variant = pick.variant;
	record->unplaced = pick.unplaced;
	record->scale = pick.scale;
}

/* Picks the effect of the craft that is dying in `slot`, and writes it into its dying record, with the craft
   as the source. */
static void EffectRecords_PickDying(uint32_t slot) {
	XwaDyingRecord* dying = &s_dying[slot];
	XwaExplosionPick pick;

	EffectRecords_Clear(&dying->record);
	if (dying->ticks == 0 || g_objectTable == NULL || slot >= g_objectTableSlotCount ||
		g_objectTable[slot].objectType == OBJ_None) {
		return;
	}
	dying->record.start_tick = dying->start_tick;
	XwaEffectRecords_SetSource(&dying->record, slot);
	pick = XwaExplosionEffects_PickDying(dying->record.source_type, slot, dying->start_tick);
	dying->record.effect = pick.effect;
	dying->record.variant = pick.variant;
	dying->record.scale = pick.scale;
}

/* Picks the effect of the explosion that starts in `slot`, and its lifetime. */
static void EffectRecords_PickStart(uint32_t slot) {
	XwaExplosionRecord* record = &s_explosions[slot];

	EffectRecords_Pick(record, slot);
	record->lifetime_ticks = XwaExplosionEffects_LifetimeTicks(record, slot);
}

/* Starts the countdown of the lifetime of the explosion in `slot`, at the end of a step of `stepTicks`. */
static void EffectRecords_StartCountdown(uint32_t slot, uint16_t stepTicks) {
	const XwaExplosionRecord* record = &s_explosions[slot];
	MobileObject* mobj;
	uint32_t gone;
	uint32_t left;

	if (record->lifetime_ticks == 0 || g_objectTable == NULL || slot >= g_objectTableSlotCount) {
		return;
	}
	mobj = g_objectTable[slot].mobj;
	if (g_objectTable[slot].objectType == OBJ_None || g_objectTable[slot].genusId != GENUS_Explosion ||
		mobj == NULL) {
		return;
	}
	/* The ticks since the explosion started, this step's included: the step that made it didn't count them.
	   The timer must not be 0, which means no lifetime. */
	gone = s_tick + stepTicks - record->start_tick;
	left = record->lifetime_ticks > gone ? record->lifetime_ticks - gone : 1;
	if (slot >= g_localTransientSlotStart && slot < g_localTransientSlotEnd) {
		/* the game doesn't count the timers of these slots, so this one is only the lifetime's
		   (FlightObject_UpdateDebrisAndTransientAnimations counts it) */
		mobj->lifetimeTimer = left;
	} else if (mobj->lifetimeTimer == 0 || mobj->lifetimeTimer > left) {
		/* a fragment that has a shorter timer of its own keeps it */
		mobj->lifetimeTimer = left;
	}
}

void XwaEffectRecords_PickEffects(uint16_t stepTicks) {
	uint32_t i;

	for (i = 0; i < s_pickCount; ++i) {
		const uint16_t slot = s_pickSlots[i];

		if (s_pickPending[slot] == PICK_NEEDED) {
			EffectRecords_PickStart(slot);
		}
		s_pickPending[slot] = PICK_NONE;
		EffectRecords_StartCountdown(slot, stepTicks);
	}
	s_pickCount = 0;
}

int XwaEffectRecords_EndsByLifetime(uint32_t slot) {
	if (slot >= XWA_MAX_OBJECTS) {
		return 0;
	}
	if (s_pickPending[slot] == PICK_NEEDED) {
		EffectRecords_PickStart(slot);
		s_pickPending[slot] = PICKED;
	}
	return s_explosions[slot].lifetime_ticks != 0;
}

int XwaEffectRecords_LifetimeCounting(uint32_t slot) {
	return slot < XWA_MAX_OBJECTS && s_pickPending[slot] == PICK_NONE &&
		   s_explosions[slot].lifetime_ticks != 0;
}

/* Fills the record of the explosion in `slot` when it has none, as when a film from before the records starts
   with explosions playing. The explosion is its own source: its type, its extent as the length, and its
   orientation. Its start comes from its image counter, which the game advances every 16 ticks. The
   superlaser's glow has the genus of an explosion but isn't one. */
static void EffectRecords_FillUnrecorded(uint32_t slot) {
	const ObjectRecord* object;
	const MobileObject* mobj;
	XwaExplosionRecord* record = &s_explosions[slot];
	uint32_t steps;

	if (g_objectTable == NULL || slot >= g_objectTableSlotCount ||
		record->cause != XWA_EXPLOSION_CAUSE_NONE || record->source_slot != XWA_EFFECT_RECORD_NO_SLOT ||
		record->source_type != 0) {
		return;
	}
	object = &g_objectTable[slot];
	mobj = object->mobj;
	if (object->objectType == OBJ_None || object->genusId != GENUS_Explosion ||
		object->objectType == OBJ_LightingEffectTextureGroup1000 || mobj == NULL) {
		return;
	}
	EffectRecords_Clear(record);
	record->source_type = object->objectType;
	record->source_length = mobj->instanceExtent;
	steps = object->typeSpecificByte[0] > 1 ? object->typeSpecificByte[0] - 1u : 0u;
	/* The start can be before tick 0. That's fine: the ticks since the start are a difference, which wraps
	   around. */
	record->start_tick = s_tick - 16u * steps;
	record->source_rows[0] = mobj->cachedSideX;
	record->source_rows[1] = mobj->cachedSideY;
	record->source_rows[2] = mobj->cachedSideZ;
	record->source_rows[3] = mobj->cachedFwdX;
	record->source_rows[4] = mobj->cachedFwdY;
	record->source_rows[5] = mobj->cachedFwdZ;
	record->source_rows[6] = mobj->cachedUpX;
	record->source_rows[7] = mobj->cachedUpY;
	record->source_rows[8] = mobj->cachedUpZ;
}

void XwaEffectRecords_PickAllEffects(void) {
	uint32_t slot;

	memset(s_pickPending, 0, sizeof s_pickPending);
	s_pickCount = 0;
	for (slot = 0; slot < XWA_MAX_OBJECTS; ++slot) {
		EffectRecords_FillUnrecorded(slot);
		EffectRecords_Pick(&s_explosions[slot], slot);
		if (s_dying[slot].ticks != 0) {
			EffectRecords_PickDying(slot);
		}
	}
}

XwaExplosionRecord* XwaEffectRecords_StartExplosion(uint32_t slot, int cause) {
	XwaExplosionRecord* record = XwaEffectRecords_Explosion(slot);

	if (record != NULL) {
		XwaEffectRecords_InitRecord(record, cause);
		EffectRecords_PickLater(slot);
	}
	return record;
}

XwaExplosionRecord* XwaEffectRecords_SetExplosion(uint32_t slot, const XwaExplosionRecord* source) {
	XwaExplosionRecord* record = XwaEffectRecords_Explosion(slot);

	if (record != NULL && source != NULL) {
		*record = *source;
		EffectRecords_PickLater(slot);
	}
	return record;
}

XwaExplosionRecord* XwaEffectRecords_SetCause(uint32_t slot, int cause) {
	XwaExplosionRecord* record = XwaEffectRecords_Explosion(slot);

	if (record != NULL) {
		record->cause = (uint8_t)cause;
		EffectRecords_PickLater(slot);
	}
	return record;
}

void XwaEffectRecords_SetSource(XwaExplosionRecord* record, uint32_t sourceSlot) {
	const ObjectRecord* source;
	const MobileObject* mobj;

	if (record == NULL || sourceSlot >= g_objectTableSlotCount) {
		return;
	}
	source = &g_objectTable[sourceSlot];
	record->source_slot = (uint16_t)sourceSlot;
	record->source_type = source->objectType;
	record->source_length = g_objectTypes[(uint16_t)source->objectType].maxBoundsExtent;
	mobj = source->mobj;
	if (source->objectType == OBJ_NoAsset_222 && mobj != NULL) {
		/* A broken-off part draws a mesh of its craft (typeSpecificByte[0] is twice the mesh), and its own
		   type has no length. */
		record->component = (uint16_t)(source->typeSpecificByte[0] >> 1);
		record->source_length = ModelMesh_GetComponentMaxExtent(mobj->sourceObjectType, record->component);
	}
	if (mobj != NULL) {
		record->source_rows[0] = mobj->cachedSideX;
		record->source_rows[1] = mobj->cachedSideY;
		record->source_rows[2] = mobj->cachedSideZ;
		record->source_rows[3] = mobj->cachedFwdX;
		record->source_rows[4] = mobj->cachedFwdY;
		record->source_rows[5] = mobj->cachedFwdZ;
		record->source_rows[6] = mobj->cachedUpX;
		record->source_rows[7] = mobj->cachedUpY;
		record->source_rows[8] = mobj->cachedUpZ;
	}
}

/* The world point (x, y, z) in the model axes of the object in `slot`, from its cached orientation. Returns 0
   when the slot has no mobile object. */
static int EffectRecords_WorldToModel(uint32_t slot, int32_t x, int32_t y, int32_t z, float out[3]) {
	const ObjectRecord* object;
	const MobileObject* mobj;
	const double q15 = 1.0 / 32767.0;
	double dx;
	double dy;
	double dz;

	if (slot >= g_objectTableSlotCount) {
		return 0;
	}
	object = &g_objectTable[slot];
	mobj = object->mobj;
	if (mobj == NULL) {
		return 0;
	}
	dx = (double)x - (double)object->world_x;
	dy = (double)y - (double)object->world_y;
	dz = (double)z - (double)object->world_z;
	out[0] = (float)((mobj->cachedSideX * dx + mobj->cachedSideY * dy + mobj->cachedSideZ * dz) * q15);
	out[1] = (float)(-(mobj->cachedFwdX * dx + mobj->cachedFwdY * dy + mobj->cachedFwdZ * dz) * q15);
	out[2] = (float)((mobj->cachedUpX * dx + mobj->cachedUpY * dy + mobj->cachedUpZ * dz) * q15);
	return 1;
}

/* Copies `v` to `out` at unit length. Returns 0 for a zero vector. */
static int EffectRecords_Normalize(const Vec3f* v, float out[3]) {
	const double length = sqrt((double)v->x * v->x + (double)v->y * v->y + (double)v->z * v->z);

	if (!(length > 0.0)) {
		return 0;
	}
	out[0] = (float)(v->x / length);
	out[1] = (float)(v->y / length);
	out[2] = (float)(v->z / length);
	return 1;
}

void XwaEffectRecords_SetPointFromWorld(XwaExplosionRecord* record, int32_t worldX, int32_t worldY,
										int32_t worldZ) {
	if (record != NULL && record->source_slot != XWA_EFFECT_RECORD_NO_SLOT &&
		EffectRecords_WorldToModel(record->source_slot, worldX, worldY, worldZ, record->local_position)) {
		record->flags |= XWA_EXPLOSION_RECORD_HAS_POINT;
	}
}

void XwaEffectRecords_SetPointFromHit(XwaExplosionRecord* record) {
	if (record == NULL || record->source_slot == XWA_EFFECT_RECORD_NO_SLOT) {
		return;
	}
	if (!g_glowMarkWorldSegmentMode) {
		record->local_position[0] = g_glowMarkPlaneScratch.center.x;
		record->local_position[1] = g_glowMarkPlaneScratch.center.y;
		record->local_position[2] = g_glowMarkPlaneScratch.center.z;
		record->flags |= XWA_EXPLOSION_RECORD_HAS_POINT;
		if (EffectRecords_Normalize(g_glowMarkScratchNormalVec, record->normal)) {
			record->flags |= XWA_EXPLOSION_RECORD_HAS_NORMAL;
		}
	} else {
		XwaEffectRecords_SetPointFromWorld(record, g_collisionSegmentStartWorldX + g_collisionHitOffsetX,
										   g_collisionSegmentStartWorldY + g_collisionHitOffsetY,
										   g_collisionSegmentStartWorldZ + g_collisionHitOffsetZ);
	}
}

void XwaEffectRecords_AddUnplaced(const XwaExplosionRecord* record, int32_t worldX, int32_t worldY,
								  int32_t worldZ) {
	XwaExplosionEvent* event;

	if (record == NULL) {
		return;
	}
	if (s_eventCount == XWA_EFFECT_RECORDS_MAX_EVENTS) {
		s_eventStart = (s_eventStart + 1) % XWA_EFFECT_RECORDS_MAX_EVENTS;
		--s_eventCount;
		++s_dropped;
	}
	event = &s_events[(s_eventStart + s_eventCount) % XWA_EFFECT_RECORDS_MAX_EVENTS];
	++s_eventCount;
	event->record = *record;
	event->world_pos[0] = worldX;
	event->world_pos[1] = worldY;
	event->world_pos[2] = worldZ;
	/* the record is complete here, so the effect can be picked at once */
	EffectRecords_Pick(&event->record, XwaEffectHash_WorldPoint(event->world_pos));
	event->region = record->source_slot != XWA_EFFECT_RECORD_NO_SLOT
						? EffectRecords_SlotRegion(record->source_slot)
						: (uint8_t)regionIdx;
}

void XwaEffectRecords_AddUnplacedOnSource(const XwaExplosionRecord* record) {
	const ObjectRecord* source;
	const MobileObject* mobj;
	const double q15 = 1.0 / 32767.0;
	double world[3];
	int axis;

	if (record == NULL || record->source_slot >= g_objectTableSlotCount) {
		return;
	}
	source = &g_objectTable[record->source_slot];
	mobj = source->mobj;
	world[0] = source->world_x;
	world[1] = source->world_y;
	world[2] = source->world_z;
	if (mobj != NULL && (record->flags & XWA_EXPLOSION_RECORD_HAS_POINT) != 0) {
		const double x = record->local_position[0];
		const double y = record->local_position[1];
		const double z = record->local_position[2];
		const int16_t side[3] = { mobj->cachedSideX, mobj->cachedSideY, mobj->cachedSideZ };
		const int16_t fwd[3] = { mobj->cachedFwdX, mobj->cachedFwdY, mobj->cachedFwdZ };
		const int16_t up[3] = { mobj->cachedUpX, mobj->cachedUpY, mobj->cachedUpZ };

		for (axis = 0; axis < 3; ++axis) {
			world[axis] += (side[axis] * x - fwd[axis] * y + up[axis] * z) * q15;
		}
	}
	XwaEffectRecords_AddUnplaced(record, (int32_t)floor(world[0] + 0.5), (int32_t)floor(world[1] + 0.5),
								 (int32_t)floor(world[2] + 0.5));
}

void XwaEffectRecords_BeginDamage(uint32_t damageSourceSlot) {
	s_damageWeapon = 0;
	if (damageSourceSlot < g_objectTableSlotCount) {
		const ObjectRecord* source = &g_objectTable[damageSourceSlot];

		if (source->genusId == GENUS_PlayerProjectile || source->genusId == GENUS_NpcProjectile) {
			s_damageWeapon = source->objectType;
		}
	}
}

void XwaEffectRecords_EndDamage(void) { s_damageWeapon = 0; }

uint16_t XwaEffectRecords_DamageWeapon(void) { return s_damageWeapon; }

void XwaEffectRecords_StartDying(uint32_t slot, int32_t ticks) {
	XwaDyingRecord* record = XwaEffectRecords_Dying(slot);

	if (record != NULL) {
		record->start_tick = s_tick;
		record->ticks = ticks;
		EffectRecords_PickDying(slot);
	}
}

XwaDyingRecord* XwaEffectRecords_Dying(uint32_t slot) {
	return slot < XWA_MAX_OBJECTS ? &s_dying[slot] : NULL;
}

XwaParticleRequest* XwaEffectRecords_AddParticleRequest(int site, uint32_t ownerSlot) {
	XwaParticleRequest* request;

	if (ownerSlot != XWA_EFFECT_RECORD_NO_SLOT && ownerSlot >= g_objectTableSlotCount) {
		return NULL;
	}
	if (s_requestCount == XWA_EFFECT_RECORDS_MAX_REQUESTS) {
		s_requestStart = (s_requestStart + 1) % XWA_EFFECT_RECORDS_MAX_REQUESTS;
		--s_requestCount;
		++s_dropped;
	}
	request = &s_requests[(s_requestStart + s_requestCount) % XWA_EFFECT_RECORDS_MAX_REQUESTS];
	++s_requestCount;
	memset(request, 0, sizeof *request);
	request->tick = s_tick;
	request->site = (uint8_t)site;
	request->owner_slot = (uint16_t)ownerSlot;
	request->mesh = XWA_EFFECT_RECORD_NO_MESH;
	if (ownerSlot == XWA_EFFECT_RECORD_NO_SLOT) {
		request->region = (uint8_t)regionIdx;
	} else {
		const ObjectRecord* owner = &g_objectTable[ownerSlot];

		request->region = EffectRecords_SlotRegion(ownerSlot);
		request->owner_signature = owner->objectSignature;
		request->owner_type = owner->objectType;
		request->model_type = owner->objectType;
		request->world_pos[0] = owner->world_x;
		request->world_pos[1] = owner->world_y;
		request->world_pos[2] = owner->world_z;
	}
	return request;
}

void XwaEffectRecords_SetRequestFromHit(XwaParticleRequest* request) {
	if (request == NULL || request->owner_slot == XWA_EFFECT_RECORD_NO_SLOT) {
		return;
	}
	if (!g_glowMarkWorldSegmentMode) {
		request->offset[0] = g_glowMarkPlaneScratch.center.x;
		request->offset[1] = g_glowMarkPlaneScratch.center.y;
		request->offset[2] = g_glowMarkPlaneScratch.center.z;
		request->flags |= XWA_PARTICLE_REQUEST_HAS_OFFSET | XWA_PARTICLE_REQUEST_FACE_HIT;
		if (EffectRecords_Normalize(g_glowMarkScratchNormalVec, request->direction)) {
			request->flags |= XWA_PARTICLE_REQUEST_HAS_DIRECTION;
		}
	} else if (EffectRecords_WorldToModel(
				   request->owner_slot, g_collisionSegmentStartWorldX + g_collisionHitOffsetX,
				   g_collisionSegmentStartWorldY + g_collisionHitOffsetY,
				   g_collisionSegmentStartWorldZ + g_collisionHitOffsetZ, request->offset)) {
		request->flags |= XWA_PARTICLE_REQUEST_HAS_OFFSET | XWA_PARTICLE_REQUEST_BOX_HIT;
	}
}

uint32_t XwaEffectRecords_UnplacedCount(void) { return s_eventCount; }

const XwaExplosionEvent* XwaEffectRecords_UnplacedAt(uint32_t index) {
	return index < s_eventCount ? &s_events[(s_eventStart + index) % XWA_EFFECT_RECORDS_MAX_EVENTS] : NULL;
}

uint32_t XwaEffectRecords_RequestCount(void) { return s_requestCount; }

const XwaParticleRequest* XwaEffectRecords_RequestAt(uint32_t index) {
	return index < s_requestCount ? &s_requests[(s_requestStart + index) % XWA_EFFECT_RECORDS_MAX_REQUESTS]
								  : NULL;
}

uint32_t XwaEffectRecords_TakePending(void) {
	const uint32_t dropped = s_dropped;

	EffectRecords_ClearPending();
	return dropped;
}
