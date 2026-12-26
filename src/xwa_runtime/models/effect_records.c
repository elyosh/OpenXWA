#include "xwa_runtime/models/effect_records.h"

#include "xwa_runtime/models/effects.h"

#include "xwa/assets/model_mesh.h"
#include "xwa/assets/object_type_info.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/object/collision.h"
#include "xwa/flight/object/object.h"
#include "xwa/flight/player/player.h"
#include "xwa/render/renderer.h"
#include "xwa_runtime/net/flight_frame.h"
#include "xwa_runtime/runtime/wide_arithmetic.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

/* Each cause's name, as mod files write it. For the effect editor, also when the cause happens, what its
   source is (modding/reference/effect_causes.md), and its XwaEffectCauseFact bits. */
static const struct {
	const char* name;
	const char* help;
	const char* source;
	unsigned facts;
} s_causes[XWA_EFFECT_CAUSE_COUNT] = {
	{ "unrecorded",
	  "An explosion from a film of an older OpenXWA. Its object type entries match the explosion's own type.",
	  "the explosion", 0 },
	{ "craft_destroyed",
	  "A craft blows up: a fighter, a transport, a starship, a station, a utility craft, a buoy, a pilot or "
	  "an emplacement.",
	  "the craft", 0 },
	{ "hull_explosion",
	  "A dying capital ship, or another ship without a fuselage, explodes at a point of its hull, many times "
	  "while it dies.",
	  "the ship", XWA_EFFECT_CAUSE_DROPPED },
	{ "dying_fragment", "A dying fighter, or a ship with a fuselage, throws off small burning fragments.",
	  "the craft", 0 },
	{ "part_fragment", "A part that broke off a craft throws off small burning fragments.", "the part", 0 },
	{ "breakup_cloud",
	  "A dying capital ship's explosions along its length, a few seconds before it blows up.", "the ship",
	  0 },
	{ "component_destroyed", "A component of a craft is destroyed, such as a turret or a generator.",
	  "the craft", XWA_EFFECT_CAUSE_HAS_WEAPON | XWA_EFFECT_CAUSE_DROPPED },
	{ "part_destroyed", "A part that broke off a craft blows up when its time runs out.", "the part", 0 },
	{ "rubble_destroyed", "Rubble blows up.", "the rubble", 0 },
	{ "warhead_hit", "A warhead hits a craft.", "the craft",
	  XWA_EFFECT_CAUSE_HAS_WEAPON | XWA_EFFECT_CAUSE_ON_SHIELDS | XWA_EFFECT_CAUSE_DROPPED },
	{ "warhead_detonated", "A warhead detonates on its own: its time ran out, or it lost its target.",
	  "the warhead", XWA_EFFECT_CAUSE_HAS_WEAPON },
	{ "shot_destroyed", "A shot that isn't a laser runs out.", "the shot", XWA_EFFECT_CAUSE_HAS_WEAPON },
	{ "shot_hit_shot", "A shot hits another shot, such as a warhead shot down.", "the shot",
	  XWA_EFFECT_CAUSE_HAS_WEAPON },
	{ "laser_spark", "A laser hits a craft.", "the craft",
	  XWA_EFFECT_CAUSE_HAS_WEAPON | XWA_EFFECT_CAUSE_ON_SHIELDS | XWA_EFFECT_CAUSE_DROPPED },
	{ "mag_pulse_spark", "A mag pulse hits a craft, with the hit effects option off.", "the craft",
	  XWA_EFFECT_CAUSE_HAS_WEAPON | XWA_EFFECT_CAUSE_ON_SHIELDS | XWA_EFFECT_CAUSE_DROPPED },
	{ "static_hit", "A shot hits a mine, an asteroid or a Death Star segment without destroying it.",
	  "the object", XWA_EFFECT_CAUSE_HAS_WEAPON | XWA_EFFECT_CAUSE_DROPPED },
	{ "static_destroyed", "A shot destroys a mine or an asteroid.", "the object",
	  XWA_EFFECT_CAUSE_HAS_WEAPON | XWA_EFFECT_CAUSE_DROPPED },
	{ "emplacement_collision", "An emplacement hits a craft.", "the emplacement", 0 },
	{ "chaff", "A craft drops chaff that the game doesn't draw as particles.", "the craft", 0 },
	{ "death_star_node", "A Death Star power node or power source is destroyed.", "the node",
	  XWA_EFFECT_CAUSE_HAS_WEAPON | XWA_EFFECT_CAUSE_DROPPED },
	{ "death_star_reactor_hit", "A shot hits the Death Star's reactor.", "the reactor",
	  XWA_EFFECT_CAUSE_HAS_WEAPON },
	{ "death_star_reactor_blast", "The Death Star's reactor blows up: 36 explosions over about 10 seconds.",
	  "the reactor", 0 },
	{ "death_star_shockwave", "The 5 rings of the reactor's shockwave.", "the reactor", 0 },
	{ "launched",
	  "A flare or a warhead is launched. Its effect lasts while the flare or the warhead is there.",
	  "the flare or the warhead", XWA_EFFECT_CAUSE_HAS_WEAPON },
	{ "part_detached",
	  "A part breaks off a craft. The genus and object type entries match the craft that lost it.",
	  "the part", 0 },
	{ "scrape", "A craft scrapes a surface fast enough.", "what it scrapes", 0 },
	{ "cockpit_hit", "A hit gets through the player's shields, seen from the cockpit.", "the player's craft",
	  0 },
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
static XwaChaffRecord s_chaff[XWA_MAX_OBJECTS];
/* The slots whose chaff state is active. */
static uint16_t s_chaffSlots[XWA_MAX_OBJECTS];
static uint32_t s_chaffCount;
static uint16_t s_damageWeapon;

/* The pending lists are rings: `start` is the oldest entry. */
static XwaExplosionEvent s_events[XWA_EFFECT_RECORDS_MAX_EVENTS];
static uint32_t s_eventStart;
static uint32_t s_eventCount;
static uint32_t s_dropped;
/* The hit that collide_laserhitcraft recorded last, for XwaEffectRecords_SetHullMark: its target, its tick,
   and its record, a slot's or an event's. */
static uint16_t s_lastHitTarget = XWA_EFFECT_RECORD_NO_SLOT;
static uint32_t s_lastHitTick;
static XwaExplosionRecord* s_lastHitRecord;

const char* XwaEffectCause_Name(int cause) {
	return cause > 0 && cause < XWA_EFFECT_CAUSE_COUNT ? s_causes[cause].name : s_causes[0].name;
}

const char* XwaEffectCause_Help(int cause) {
	return cause > 0 && cause < XWA_EFFECT_CAUSE_COUNT ? s_causes[cause].help : s_causes[0].help;
}

const char* XwaEffectCause_Source(int cause) {
	return cause > 0 && cause < XWA_EFFECT_CAUSE_COUNT ? s_causes[cause].source : s_causes[0].source;
}

unsigned XwaEffectCause_Facts(int cause) {
	return cause > 0 && cause < XWA_EFFECT_CAUSE_COUNT ? s_causes[cause].facts : s_causes[0].facts;
}

int XwaEffectCause_HasExplosion(int cause) { return cause < XWA_EFFECT_CAUSE_LAUNCHED; }

static void EffectRecords_Clear(XwaExplosionRecord* record);

static void EffectRecords_ClearPending(void) {
	s_eventStart = 0;
	s_eventCount = 0;
	s_dropped = 0;
	/* a hit's event that the list held is gone */
	if (s_lastHitRecord != NULL && s_lastHitRecord >= &s_events[0].record &&
		s_lastHitRecord <= &s_events[XWA_EFFECT_RECORDS_MAX_EVENTS - 1].record) {
		s_lastHitRecord = NULL;
	}
}

void XwaEffectRecords_ClearAll(void) {
	uint32_t slot;

	memset(s_dying, 0, sizeof s_dying);
	memset(s_chaff, 0, sizeof s_chaff);
	s_chaffCount = 0;
	s_lastHitRecord = NULL;
	memset(s_pickPending, 0, sizeof s_pickPending);
	s_pickCount = 0;
	for (slot = 0; slot < XWA_MAX_OBJECTS; ++slot) {
		EffectRecords_Clear(&s_explosions[slot]);
	}
}

void XwaEffectRecords_ClearRegions(void) {
	uint32_t kept = 0;
	uint32_t slot;
	uint32_t i;

	for (i = 0; i < s_pickCount; ++i) {
		if (s_pickSlots[i] < g_regionObjectSlotEnd) {
			s_pickPending[s_pickSlots[i]] = PICK_NONE;
		} else {
			s_pickSlots[kept++] = s_pickSlots[i];
		}
	}
	s_pickCount = kept;
	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		if (s_dying[slot].ticks != 0) {
			memset(&s_dying[slot], 0, sizeof s_dying[slot]);
		}
		EffectRecords_Clear(&s_explosions[slot]);
	}
}

void XwaEffectRecords_LoadMission(void) {
	s_tick = 0;
	s_damageWeapon = 0;
	XwaEffectRecords_ClearAll();
	EffectRecords_ClearPending();
}

void XwaEffectRecords_AdvanceTicks(uint16_t elapsedTicks) {
	uint32_t kept = 0;
	uint32_t i;

	if (XwaFlightFrame_InPredictedStep()) {
		s_tick += elapsedTicks;
		return;
	}
	/* the chaff states that this step didn't continue have ended */
	for (i = 0; i < s_chaffCount; ++i) {
		XwaChaffRecord* chaff = &s_chaff[s_chaffSlots[i]];

		if (chaff->seen_tick == s_tick) {
			s_chaffSlots[kept++] = s_chaffSlots[i];
		} else {
			chaff->active = 0;
		}
	}
	s_chaffCount = kept;
	s_tick += elapsedTicks;
}

uint32_t XwaEffectRecords_Tick(void) { return s_tick; }

void XwaEffectRecords_SetTick(uint32_t tick) { s_tick = tick; }

/* Returns the region of the object in `slot`, as the snapshot gives it: a local transient slot is in the
   local player's region. Past the regions' slots, it's the region being simulated. */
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

static void EffectRecords_SetComponent(XwaExplosionRecord* record, uint16_t component, uint16_t modelType) {
	record->component = component;
	record->model_type = component == XWA_EFFECT_RECORD_NO_MESH ? 0 : modelType;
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

void XwaEffectRecords_Pick(XwaExplosionRecord* record, uint32_t explosion_id) {
	XwaEffectPick pick = { XWA_EFFECT_NONE, 0, 1, XWA_EFFECT_RULE_NONE, 1.0f };

	if (record->cause != XWA_EFFECT_CAUSE_NONE || record->source_slot != XWA_EFFECT_RECORD_NO_SLOT ||
		record->source_type != 0) {
		pick = XwaEffects_Pick(record, explosion_id);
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
	XwaEffectPick pick;

	EffectRecords_Clear(&dying->record);
	if (dying->ticks == 0 || g_objectTable == NULL || slot >= g_objectTableSlotCount ||
		g_objectTable[slot].objectType == OBJ_None) {
		return;
	}
	dying->record.start_tick = dying->start_tick;
	XwaEffectRecords_SetSource(&dying->record, slot);
	pick = XwaEffects_PickDying(dying->record.source_type, slot, dying->start_tick);
	dying->record.effect = pick.effect;
	dying->record.variant = pick.variant;
	dying->record.scale = pick.scale;
}

/* Picks the effect of the explosion that starts in `slot`, and its lifetime. */
static void EffectRecords_PickStart(uint32_t slot) {
	XwaExplosionRecord* record = &s_explosions[slot];

	XwaEffectRecords_Pick(record, slot);
	record->lifetime_ticks = XwaEffects_LifetimeTicks(record, slot);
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

void XwaEffectRecords_CountTransientLifetimes(void) {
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

/* Fills the record of the explosion in `slot` when it has none, as when a film from before the records starts
   with explosions playing. The explosion is its own source: its type, its extent as the length, and its
   orientation. Its start comes from its image counter, which the game advances every 16 ticks. The
   superlaser's glow has the genus of an explosion but isn't one. */
static void EffectRecords_FillUnrecorded(uint32_t slot) {
	const ObjectRecord* object;
	const MobileObject* mobj;
	XwaExplosionRecord* record = &s_explosions[slot];
	uint32_t steps;

	if (g_objectTable == NULL || slot >= g_objectTableSlotCount || record->cause != XWA_EFFECT_CAUSE_NONE ||
		record->source_slot != XWA_EFFECT_RECORD_NO_SLOT || record->source_type != 0) {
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
		XwaEffectRecords_Pick(&s_explosions[slot], slot);
		if (s_dying[slot].ticks != 0) {
			EffectRecords_PickDying(slot);
		}
	}
	/* the craft that drop chaff, from the tick they started */
	for (slot = 0; slot < s_chaffCount; ++slot) {
		XwaChaffRecord* chaff = &s_chaff[s_chaffSlots[slot]];
		XwaEffectPick pick;

		if (!chaff->active) {
			continue;
		}
		pick = XwaEffects_PickChaff(chaff->record.source_type, s_chaffSlots[slot], chaff->start_tick);
		chaff->record.effect = pick.effect;
		chaff->record.variant = pick.variant;
		chaff->record.scale = pick.scale;
	}
}

void XwaEffectRecords_PickRegionEffects(const uint16_t* slots, uint32_t count) {
	uint32_t i;

	for (i = 0; i < count; ++i) {
		const uint32_t slot = slots[i];

		XwaEffectRecords_Pick(&s_explosions[slot], slot);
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
		EffectRecords_SetComponent(record, (uint16_t)(source->typeSpecificByte[0] >> 1),
								   mobj->sourceObjectType);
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

/* Converts the world point (x, y, z) to the model axes of the object in `slot`, with its cached
   orientation. Returns 0 when the slot has no mobile object. */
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
		/* a box hit: the mesh nearest the point, as the classic code finds it for the hit's particles */
		const ObjectRecord* source = &g_objectTable[record->source_slot];
		const MobileObject* mobj = source->mobj;
		const int worldX = g_collisionSegmentStartWorldX + g_collisionHitOffsetX;
		const int worldY = g_collisionSegmentStartWorldY + g_collisionHitOffsetY;
		const int worldZ = g_collisionSegmentStartWorldZ + g_collisionHitOffsetZ;

		XwaEffectRecords_SetPointFromWorld(record, worldX, worldY, worldZ);
		record->flags |= XWA_EXPLOSION_RECORD_BOX_HIT;
		if (mobj != NULL) {
			const int relX = worldX - source->world_x;
			const int relY = worldY - source->world_y;
			const int relZ = worldZ - source->world_z;
			const int side =
				Math_Dot3Q15(mobj->cachedSideX, mobj->cachedSideY, mobj->cachedSideZ, relX, relY, relZ);
			const int fwd =
				Math_Dot3Q15(mobj->cachedFwdX, mobj->cachedFwdY, mobj->cachedFwdZ, relX, relY, relZ);
			const int up = Math_Dot3Q15(mobj->cachedUpX, mobj->cachedUpY, mobj->cachedUpZ, relX, relY, relZ);

			EffectRecords_SetComponent(
				record, (uint16_t)ModelMesh_FindNearestByBounds((uint16_t)source->objectType, side, -fwd, up),
				(uint16_t)source->objectType);
		}
	}
}

/* Adds `record` to the events, at the world point, and picks its effect. Returns the event's record, or NULL
   in a predicted step: the confirmed step adds the event. */
static XwaExplosionRecord* EffectRecords_AddEventAt(const XwaExplosionRecord* record, int32_t worldX,
													int32_t worldY, int32_t worldZ) {
	XwaExplosionEvent* event;

	if (record == NULL || XwaFlightFrame_InPredictedStep()) {
		return NULL;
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
	XwaEffectRecords_Pick(&event->record, XwaEffectHash_WorldPoint(event->world_pos));
	event->region = record->source_slot != XWA_EFFECT_RECORD_NO_SLOT
						? EffectRecords_SlotRegion(record->source_slot)
						: (uint8_t)regionIdx;
	return &event->record;
}

XwaExplosionRecord* XwaEffectRecords_AddUnplaced(const XwaExplosionRecord* record, int32_t worldX,
												 int32_t worldY, int32_t worldZ) {
	return EffectRecords_AddEventAt(record, worldX, worldY, worldZ);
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

void XwaEffectRecords_NoteHit(uint32_t targetSlot, XwaExplosionRecord* record) {
	s_lastHitTarget = (uint16_t)targetSlot;
	s_lastHitTick = s_tick;
	s_lastHitRecord = record;
}

void XwaEffectRecords_SetHullMark(uint32_t targetSlot) {
	if (s_lastHitRecord != NULL && s_lastHitTarget == targetSlot && s_lastHitTick == s_tick &&
		s_lastHitRecord->source_slot == targetSlot) {
		s_lastHitRecord->flags |= XWA_EXPLOSION_RECORD_HULL_MARK;
	}
}

void XwaEffectRecords_InitEvent(XwaExplosionRecord* record, int cause, uint32_t sourceSlot) {
	XwaEffectRecords_InitRecord(record, cause);
	XwaEffectRecords_SetSource(record, sourceSlot);
}

void XwaEffectRecords_AddEvent(const XwaExplosionRecord* record) {
	if (record == NULL || record->source_slot >= g_objectTableSlotCount) {
		return;
	}
	if (record->cause == XWA_EFFECT_CAUSE_COCKPIT_HIT) {
		/* its point is in the cockpit's space, not on the craft's model */
		const ObjectRecord* source = &g_objectTable[record->source_slot];

		(void)EffectRecords_AddEventAt(record, source->world_x, source->world_y, source->world_z);
		return;
	}
	XwaEffectRecords_AddUnplacedOnSource(record);
}

void XwaEffectRecords_DropChaff(uint32_t slot) {
	XwaChaffRecord* chaff = XwaEffectRecords_Chaff(slot);

	/* The chaff states aren't part of the saved world, so only the confirmed steps change them. */
	if (chaff == NULL || slot >= g_objectTableSlotCount || XwaFlightFrame_InPredictedStep()) {
		return;
	}
	if (!chaff->active) {
		XwaEffectPick pick;

		chaff->active = 1;
		chaff->start_tick = s_tick;
		s_chaffSlots[s_chaffCount++] = (uint16_t)slot;
		EffectRecords_Clear(&chaff->record);
		chaff->record.start_tick = s_tick;
		XwaEffectRecords_SetSource(&chaff->record, slot);
		pick = XwaEffects_PickChaff(chaff->record.source_type, slot, s_tick);
		chaff->record.effect = pick.effect;
		chaff->record.variant = pick.variant;
		chaff->record.scale = pick.scale;
	}
	chaff->seen_tick = s_tick;
}

XwaChaffRecord* XwaEffectRecords_Chaff(uint32_t slot) {
	return slot < XWA_MAX_OBJECTS ? &s_chaff[slot] : NULL;
}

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

uint32_t XwaEffectRecords_EventCount(void) { return s_eventCount; }

const XwaExplosionEvent* XwaEffectRecords_EventAt(uint32_t index) {
	return index < s_eventCount ? &s_events[(s_eventStart + index) % XWA_EFFECT_RECORDS_MAX_EVENTS] : NULL;
}

uint32_t XwaEffectRecords_TakePending(void) {
	const uint32_t dropped = s_dropped;

	EffectRecords_ClearPending();
	return dropped;
}

void XwaEffectRecords_SetStaticHit(XwaExplosionRecord* record, unsigned int staticObjIdx, uint16_t staticType,
								   uint16_t weaponType) {
	if (record == NULL) {
		return;
	}
	XwaEffectRecords_SetSource(record, staticObjIdx);
	record->source_type = staticType;
	record->source_length = g_objectTypes[staticType].maxBoundsExtent;
	record->weapon_type = weaponType;
	XwaEffectRecords_SetPointFromWorld(record, g_collisionSegmentStartWorldX + g_collisionHitOffsetX,
									   g_collisionSegmentStartWorldY + g_collisionHitOffsetY,
									   g_collisionSegmentStartWorldZ + g_collisionHitOffsetZ);
}

int XwaEffectRecords_StaticHitCause(unsigned int staticObjIdx, uint16_t staticType, uint16_t genusId) {
	const int destroyed = staticType != OBJ_None && g_objectTable[staticObjIdx].objectType == OBJ_None;

	if (genusId == GENUS_DeathStarTunnelSegment) {
		return destroyed ? XWA_EFFECT_CAUSE_DEATH_STAR_NODE : XWA_EFFECT_CAUSE_STATIC_HIT;
	}
	return destroyed ? XWA_EFFECT_CAUSE_STATIC_DESTROYED : XWA_EFFECT_CAUSE_STATIC_HIT;
}
