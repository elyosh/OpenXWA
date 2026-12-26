#include "xwa_runtime/runtime/film_state.h"

#include "aeron/byte_order.h"
#include "aeron/log.h"
#include "xwa/flight/film.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/hangar.h"
#include "xwa/flight/object/object.h"
#include "xwa/flight/player/player.h"
#include "xwa/render/renderer.h"
#include "xwa_runtime/models/craft_hyperspace.h"
#include "xwa_runtime/models/effect_records.h"
#include "xwa_runtime/models/hangar_scene.h"
#include "xwa_runtime/models/hangars.h"
#include "xwa_runtime/models/mission_settings.h"
#include "xwa_runtime/models/model_source.h"
#include "xwa_runtime/models/object_limits.h"
#include "xwa_runtime/models/shield_recharge.h"
#include "xwa_runtime/models/warhead_pools.h"
#include "xwa_runtime/runtime/death_star_state.h"
#include "xwa_runtime/runtime/object_list.h"
#include "xwa_runtime/runtime/state_cursor.h"
#include "xwa_runtime/timing/modern_flight_timing.h"
#include "xwa_runtime/timing/object_movement.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* The block, in little-endian order:
	 u32 size of what follows, u16 block version 1,
	 u16 timing step, u8 model replacements, u8 mod name length, the name,
	 i32 shield recharge delays[256], i32 warhead pools[192][10],
	 i32 last targets[8],
	 hangars: u8 resolved, in hangar, proving ground, ship markings,
	   i32 ship IFF, char ship key[64],
	 hangar scene: i32 launch reference offset[2], i32 re-entry start Y,
	   u8 shuttle loaded,
	 Death Star reactor: i32 random drift[3], drift remainders[3], cylinder
	   yaw remainder, core drift speed remainder, core pitch remainder,
	   f64 core directed drift remainders[3], u16 shockwave light value,
	 since version 2: u8 hyperspace arrival count, then for each arrival
	   i32 object, cruise speed, end speed, aim point[3], u8 finished,
	 since version 3, the records of effect_records.h: u32 tick counter,
	   u16 count of explosion records, then for each one u16 slot, u32 start
	   tick, u8 cause, flags, index, count, u16 source slot, source type,
	   weapon type, component, i32 source length, i16 source rows[9], f32 local
	   position[3], normal[3]; u16 count of dying records, then for each one
	   u16 slot, u32 start tick, i32 ticks,
	 since version 4: each explosion record ends with u32 lifetime ticks, and
	   after the dying records comes the movement that the world state
	   doesn't save: u16 count of objects, then for each one u16 slot,
	   explosion start speed, stop ticks, age ticks (an explosion that slows
	   down, explosions.destroyed_objects.stop_ms), move fraction x, y, z
	   (the fraction of a unit carried to the next step, XwaObjectMovement_AddForwardMove).
   A newer block version is skipped. */

enum {
	FILM_STATE_VERSION = 4,
	/* The part that multiplayer flights save (XwaFilmState_PutShared) also has the model type of each
	   explosion record, after its lifetime. */
	FILM_STATE_SHARED_VERSION = 5,
	FILM_STATE_MOD_NAME_MAX = 255,
	FILM_STATE_MAX_SIZE = 2 + 2 + 1 + 1 + FILM_STATE_MOD_NAME_MAX + 4 * XWA_SHIELD_RECHARGE_FLIGHT_GROUPS +
						  4 * XWA_WARHEAD_POOLS_FLIGHT_GROUPS * XWA_WARHEAD_POOLS_TYPES +
						  4 * XWA_PLAYER_COUNT + 4 + 4 + 64 + 4 * 2 + 4 + 1 + 4 * 9 + 8 * 3 + 2 + 1 +
						  XWA_CRAFT_HYPERSPACE_ARRIVALS * (4 * 6 + 1),
	FILM_STATE_EXPLOSION_RECORD_SIZE = 2 + 4 + 4 + 2 * 4 + 4 + 2 * 9 + 4 * 6 + 4,
	FILM_STATE_DYING_RECORD_SIZE = 2 + 4 + 4,
	/* The effect records: at most one of each kind per slot. */
	FILM_STATE_EFFECTS_MAX_SIZE =
		4 + 2 + 2 + XWA_MAX_OBJECTS * (FILM_STATE_EXPLOSION_RECORD_SIZE + FILM_STATE_DYING_RECORD_SIZE),
	FILM_STATE_MOVEMENT_VALUES = 7,
	FILM_STATE_MOVEMENT_SIZE = 2 * FILM_STATE_MOVEMENT_VALUES,
	/* The movement: at most one entry per slot. */
	FILM_STATE_MOVEMENT_MAX_SIZE = 2 + XWA_MAX_OBJECTS * FILM_STATE_MOVEMENT_SIZE,
};

static char s_modName[FILM_STATE_MOD_NAME_MAX + 1];

/* ---- the effect records (effect_records.h) --------------------------- */

/* The record that a film saves for the object in `slot`, or NULL: the explosions of the regions' slots, which
   the world state saves. The local transient slots aren't in it. */
static const XwaExplosionRecord* FilmState_SavedExplosion(uint32_t slot) {
	const XwaExplosionRecord* record;

	if (g_objectTable[slot].genusId != GENUS_Explosion) {
		return NULL;
	}
	record = XwaEffectRecords_Explosion(slot);
	return record != NULL && (record->cause != XWA_EFFECT_CAUSE_NONE ||
							  record->source_slot != XWA_EFFECT_RECORD_NO_SLOT)
			   ? record
			   : NULL;
}

/* The dying record that a film saves for the object in `slot`, or NULL. */
static const XwaDyingRecord* FilmState_SavedDying(uint32_t slot) {
	const ObjectRecord* object = &g_objectTable[slot];
	const XwaDyingRecord* record;

	if (object->mobj == NULL || object->mobj->pCraft == NULL ||
		object->mobj->pCraft->craftState != CRAFT_STATE_DYING) {
		return NULL;
	}
	record = XwaEffectRecords_Dying(slot);
	return record != NULL && record->ticks != 0 ? record : NULL;
}

/* The size of the effect records' part of the block. */
static size_t FilmState_EffectsSize(const XwaObjectSlotList* objects) {
	size_t size = 4 + 2 + 2;
	uint32_t i;

	for (i = 0; i < objects->count; ++i) {
		if (FilmState_SavedExplosion(objects->slots[i]) != NULL) {
			size += FILM_STATE_EXPLOSION_RECORD_SIZE;
		}
		if (FilmState_SavedDying(objects->slots[i]) != NULL) {
			size += FILM_STATE_DYING_RECORD_SIZE;
		}
	}
	return size;
}

static void FilmState_PutExplosionRecord(XwaStateCursor* cursor, uint16_t version, uint16_t slot,
										 const XwaExplosionRecord* record) {
	int i;

	XwaStateCursor_PutU16(cursor, slot);
	XwaStateCursor_PutI32(cursor, (int32_t)record->start_tick);
	XwaStateCursor_PutU8(cursor, record->cause);
	XwaStateCursor_PutU8(cursor, record->flags);
	XwaStateCursor_PutU8(cursor, record->index);
	XwaStateCursor_PutU8(cursor, record->count);
	XwaStateCursor_PutU16(cursor, record->source_slot);
	XwaStateCursor_PutU16(cursor, record->source_type);
	XwaStateCursor_PutU16(cursor, record->weapon_type);
	XwaStateCursor_PutU16(cursor, record->component);
	XwaStateCursor_PutI32(cursor, record->source_length);
	for (i = 0; i < 9; ++i) {
		XwaStateCursor_PutU16(cursor, (uint16_t)record->source_rows[i]);
	}
	for (i = 0; i < 3; ++i) {
		XwaStateCursor_PutF32(cursor, record->local_position[i]);
	}
	for (i = 0; i < 3; ++i) {
		XwaStateCursor_PutF32(cursor, record->normal[i]);
	}
	XwaStateCursor_PutI32(cursor, (int32_t)record->lifetime_ticks);
	if (version >= FILM_STATE_SHARED_VERSION) {
		XwaStateCursor_PutU16(cursor, record->model_type);
	}
}

static void FilmState_GetExplosionRecord(XwaStateCursor* cursor, uint16_t version, uint16_t* slot,
										 XwaExplosionRecord* record) {
	int i;

	*slot = XwaStateCursor_GetU16(cursor);
	record->start_tick = (uint32_t)XwaStateCursor_GetI32(cursor);
	record->cause = XwaStateCursor_GetU8(cursor);
	record->flags = XwaStateCursor_GetU8(cursor);
	record->index = XwaStateCursor_GetU8(cursor);
	record->count = XwaStateCursor_GetU8(cursor);
	record->source_slot = XwaStateCursor_GetU16(cursor);
	record->source_type = XwaStateCursor_GetU16(cursor);
	record->weapon_type = XwaStateCursor_GetU16(cursor);
	record->component = XwaStateCursor_GetU16(cursor);
	record->source_length = XwaStateCursor_GetI32(cursor);
	for (i = 0; i < 9; ++i) {
		record->source_rows[i] = (int16_t)XwaStateCursor_GetU16(cursor);
	}
	for (i = 0; i < 3; ++i) {
		record->local_position[i] = XwaStateCursor_GetF32(cursor);
	}
	for (i = 0; i < 3; ++i) {
		record->normal[i] = XwaStateCursor_GetF32(cursor);
	}
	/* an older film's explosions end as in the original game */
	record->lifetime_ticks = version >= 4 ? (uint32_t)XwaStateCursor_GetI32(cursor) : 0;
	record->model_type = version >= FILM_STATE_SHARED_VERSION ? XwaStateCursor_GetU16(cursor) : 0;
}

/* Writes the number of entries of a list at `countBytes`, once they're written. */
static void FilmState_PutCount(uint8_t* countBytes, uint16_t count) {
	if (countBytes != NULL) {
		Aeron_WriteU16Le(countBytes, count);
	}
}

/* Writes the effect records' part. */
static XwaFilmStateExplosions FilmState_PutEffects(XwaStateCursor* cursor, uint16_t version,
												   const XwaObjectSlotList* objects) {
	XwaFilmStateExplosions explosions;
	uint8_t* countBytes;
	uint16_t count = 0;
	uint32_t i;

	XwaStateCursor_PutI32(cursor, (int32_t)XwaEffectRecords_Tick());
	countBytes = XwaStateCursor_Take(cursor, sizeof count);
	explosions.start = cursor->at;
	for (i = 0; i < objects->count; ++i) {
		const XwaExplosionRecord* record = FilmState_SavedExplosion(objects->slots[i]);

		if (record != NULL) {
			FilmState_PutExplosionRecord(cursor, version, objects->slots[i], record);
			++count;
		}
	}
	explosions.end = cursor->at;
	FilmState_PutCount(countBytes, count);
	count = 0;
	countBytes = XwaStateCursor_Take(cursor, sizeof count);
	for (i = 0; i < objects->count; ++i) {
		const XwaDyingRecord* record = FilmState_SavedDying(objects->slots[i]);

		if (record != NULL) {
			XwaStateCursor_PutU16(cursor, objects->slots[i]);
			XwaStateCursor_PutI32(cursor, (int32_t)record->start_tick);
			XwaStateCursor_PutI32(cursor, record->ticks);
			++count;
		}
	}
	FilmState_PutCount(countBytes, count);
	return explosions;
}

/* The effect records read from a block, until they're restored. */
typedef struct FilmStateEffects {
	uint32_t tick;
	uint16_t explosionCount;
	uint16_t* explosionSlots;
	XwaExplosionRecord* explosions;
	uint16_t dyingCount;
	uint16_t* dyingSlots;
	XwaDyingRecord* dying;
} FilmStateEffects;

static void FilmState_FreeEffects(FilmStateEffects* effects) {
	free(effects->explosionSlots);
	free(effects->explosions);
	free(effects->dyingSlots);
	free(effects->dying);
	memset(effects, 0, sizeof *effects);
}

static void FilmState_GetEffects(XwaStateCursor* cursor, uint16_t version, FilmStateEffects* effects) {
	uint16_t i;

	effects->tick = (uint32_t)XwaStateCursor_GetI32(cursor);
	effects->explosionCount = XwaStateCursor_GetU16(cursor);
	effects->explosionSlots = calloc(effects->explosionCount + 1u, sizeof *effects->explosionSlots);
	effects->explosions = calloc(effects->explosionCount + 1u, sizeof *effects->explosions);
	if (effects->explosionSlots == NULL || effects->explosions == NULL) {
		cursor->ok = 0;
		return;
	}
	for (i = 0; i < effects->explosionCount && cursor->ok; ++i) {
		FilmState_GetExplosionRecord(cursor, version, &effects->explosionSlots[i], &effects->explosions[i]);
	}
	effects->dyingCount = XwaStateCursor_GetU16(cursor);
	effects->dyingSlots = calloc(effects->dyingCount + 1u, sizeof *effects->dyingSlots);
	effects->dying = calloc(effects->dyingCount + 1u, sizeof *effects->dying);
	if (effects->dyingSlots == NULL || effects->dying == NULL) {
		cursor->ok = 0;
		return;
	}
	for (i = 0; i < effects->dyingCount && cursor->ok; ++i) {
		effects->dyingSlots[i] = XwaStateCursor_GetU16(cursor);
		effects->dying[i].start_tick = (uint32_t)XwaStateCursor_GetI32(cursor);
		effects->dying[i].ticks = XwaStateCursor_GetI32(cursor);
	}
}

/* Sets the counter and the records that a block holds. The other slots' records must be clear. */
static void FilmState_SetEffects(const FilmStateEffects* effects) {
	uint16_t i;

	XwaEffectRecords_SetTick(effects->tick);
	for (i = 0; i < effects->explosionCount; ++i) {
		XwaExplosionRecord* record = XwaEffectRecords_Explosion(effects->explosionSlots[i]);

		if (record != NULL && effects->explosionSlots[i] < g_regionObjectSlotEnd) {
			*record = effects->explosions[i];
		}
	}
	for (i = 0; i < effects->dyingCount; ++i) {
		XwaDyingRecord* record = XwaEffectRecords_Dying(effects->dyingSlots[i]);

		if (record != NULL && effects->dyingSlots[i] < g_regionObjectSlotEnd) {
			*record = effects->dying[i];
		}
	}
}

/* Replaces the records of every slot with the film's. A film from before version 3 has none. */
static void FilmState_RestoreEffects(const FilmStateEffects* effects, int hasEffects) {
	XwaEffectRecords_ClearAll();
	if (hasEffects) {
		FilmState_SetEffects(effects);
	}
	/* films don't save the explosions' effects: pick them again from the restored records, and from the
	   explosions themselves for those without one */
	XwaEffectRecords_PickAllEffects();
}

/* ---- the movement that the world state doesn't save ------------------- */

/* The mobile object in `slot` when it has movement that the world state doesn't save: a fraction of a unit
   carried to its next step (XwaObjectMovement_AddForwardMove), or an explosion that slows down
   (explosions.destroyed_objects.stop_ms). NULL otherwise. */
static const MobileObject* FilmState_SavedMovement(uint32_t slot) {
	const MobileObject* mobj = g_objectTable[slot].mobj;

	if (mobj == NULL) {
		return NULL;
	}
	return mobj->explosionStopTicks != 0 || mobj->moveFractionX != 0 || mobj->moveFractionY != 0 ||
				   mobj->moveFractionZ != 0
			   ? mobj
			   : NULL;
}

static size_t FilmState_MovementSize(const XwaObjectSlotList* objects) {
	size_t size = 2;
	uint32_t i;

	for (i = 0; i < objects->count; ++i) {
		if (FilmState_SavedMovement(objects->slots[i]) != NULL) {
			size += FILM_STATE_MOVEMENT_SIZE;
		}
	}
	return size;
}

/* Writes the movement's part. */
static void FilmState_PutMovement(XwaStateCursor* target, const XwaObjectSlotList* objects) {
	/* a local copy, which the compiler keeps in registers */
	XwaStateCursor cursor = *target;
	uint8_t* countBytes = XwaStateCursor_Take(&cursor, sizeof(uint16_t));
	uint16_t count = 0;
	uint32_t i;

	for (i = 0; i < objects->count; ++i) {
		const MobileObject* mobj = FilmState_SavedMovement(objects->slots[i]);

		if (mobj != NULL) {
			XwaStateCursor_PutU16(&cursor, objects->slots[i]);
			XwaStateCursor_PutU16(&cursor, mobj->explosionStartSpeed);
			XwaStateCursor_PutU16(&cursor, mobj->explosionStopTicks);
			XwaStateCursor_PutU16(&cursor, mobj->explosionAgeTicks);
			XwaStateCursor_PutU16(&cursor, mobj->moveFractionX);
			XwaStateCursor_PutU16(&cursor, mobj->moveFractionY);
			XwaStateCursor_PutU16(&cursor, mobj->moveFractionZ);
			++count;
		}
	}
	FilmState_PutCount(countBytes, count);
	*target = cursor;
}

/* The movement read from a block, until it's restored: for each object, the values in the order they're
   written. */
typedef struct FilmStateMovement {
	uint16_t count;
	uint16_t (*objects)[FILM_STATE_MOVEMENT_VALUES];
} FilmStateMovement;

static void FilmState_GetMovement(XwaStateCursor* cursor, FilmStateMovement* movement) {
	uint16_t i;
	int k;

	movement->count = XwaStateCursor_GetU16(cursor);
	movement->objects = calloc(movement->count + 1u, sizeof *movement->objects);
	if (movement->objects == NULL) {
		cursor->ok = 0;
		return;
	}
	for (i = 0; i < movement->count && cursor->ok; ++i) {
		for (k = 0; k < FILM_STATE_MOVEMENT_VALUES; ++k) {
			movement->objects[i][k] = XwaStateCursor_GetU16(cursor);
		}
	}
}

/* Sets the movement of every object of the regions to the film's: 0 for the objects that the film doesn't
   list. */
static void FilmState_RestoreMovement(const FilmStateMovement* movement) {
	uint32_t slot;
	uint16_t i;

	if (g_objectTable == NULL) {
		return;
	}
	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		MobileObject* mobj = g_objectTable[slot].mobj;

		if (mobj != NULL) {
			mobj->explosionStartSpeed = 0;
			mobj->explosionStopTicks = 0;
			mobj->explosionAgeTicks = 0;
			XwaObjectMovement_ResetFraction(mobj);
		}
	}
	for (i = 0; i < movement->count; ++i) {
		const uint16_t* saved = movement->objects[i];
		MobileObject* mobj = saved[0] < g_regionObjectSlotEnd ? g_objectTable[saved[0]].mobj : NULL;

		if (mobj != NULL) {
			mobj->explosionStartSpeed = saved[1];
			mobj->explosionStopTicks = saved[2];
			mobj->explosionAgeTicks = saved[3];
			mobj->moveFractionX = saved[4];
			mobj->moveFractionY = saved[5];
			mobj->moveFractionZ = saved[6];
		}
	}
}

/* ---- the port's rules ------------------------------------------------- */

/* The state of the port's rules, read from a block, until it's restored. */
typedef struct FilmStateRules {
	int32_t shieldDelays[XWA_SHIELD_RECHARGE_FLIGHT_GROUPS];
	int32_t warheadPools[XWA_WARHEAD_POOLS_FLIGHT_GROUPS][XWA_WARHEAD_POOLS_TYPES];
	int32_t lastTargets[XWA_PLAYER_COUNT];
	XwaCraftHyperspaceArrival arrivals[XWA_CRAFT_HYPERSPACE_ARRIVALS];
} FilmStateRules;

static FilmStateRules s_rules;

/* Writes the shield recharge delays, the warhead pools and the last targets. */
static void FilmState_PutDelaysPoolsAndTargets(XwaStateCursor* cursor) {
	int i;
	int j;

	XwaShieldRecharge_SaveFlightState(s_rules.shieldDelays);
	XwaWarheadPools_SaveFlightState(s_rules.warheadPools);
	XwaMissionSettings_SaveFlightState(s_rules.lastTargets);
	for (i = 0; i < XWA_SHIELD_RECHARGE_FLIGHT_GROUPS; ++i) {
		XwaStateCursor_PutI32(cursor, s_rules.shieldDelays[i]);
	}
	for (i = 0; i < XWA_WARHEAD_POOLS_FLIGHT_GROUPS; ++i) {
		for (j = 0; j < XWA_WARHEAD_POOLS_TYPES; ++j) {
			XwaStateCursor_PutI32(cursor, s_rules.warheadPools[i][j]);
		}
	}
	for (i = 0; i < XWA_PLAYER_COUNT; ++i) {
		XwaStateCursor_PutI32(cursor, s_rules.lastTargets[i]);
	}
}

static void FilmState_GetDelaysPoolsAndTargets(XwaStateCursor* cursor) {
	int i;
	int j;

	for (i = 0; i < XWA_SHIELD_RECHARGE_FLIGHT_GROUPS; ++i) {
		s_rules.shieldDelays[i] = XwaStateCursor_GetI32(cursor);
	}
	for (i = 0; i < XWA_WARHEAD_POOLS_FLIGHT_GROUPS; ++i) {
		for (j = 0; j < XWA_WARHEAD_POOLS_TYPES; ++j) {
			s_rules.warheadPools[i][j] = XwaStateCursor_GetI32(cursor);
		}
	}
	for (i = 0; i < XWA_PLAYER_COUNT; ++i) {
		s_rules.lastTargets[i] = XwaStateCursor_GetI32(cursor);
	}
}

static void FilmState_PutArrivals(XwaStateCursor* cursor) {
	const XwaCraftHyperspaceArrival* arrivals = s_rules.arrivals;
	uint8_t arrivalCount = 0;
	int i;
	int j;

	XwaCraftHyperspace_SaveFlightState(s_rules.arrivals);
	for (i = 0; i < XWA_CRAFT_HYPERSPACE_ARRIVALS; ++i) {
		arrivalCount = (uint8_t)(arrivalCount + (arrivals[i].objIdx >= 0));
	}
	XwaStateCursor_PutU8(cursor, arrivalCount);
	for (i = 0; i < XWA_CRAFT_HYPERSPACE_ARRIVALS; ++i) {
		if (arrivals[i].objIdx < 0) {
			continue;
		}
		XwaStateCursor_PutI32(cursor, arrivals[i].objIdx);
		XwaStateCursor_PutI32(cursor, arrivals[i].cruise);
		XwaStateCursor_PutI32(cursor, arrivals[i].endSpeed);
		for (j = 0; j < 3; ++j) {
			XwaStateCursor_PutI32(cursor, arrivals[i].aim[j]);
		}
		XwaStateCursor_PutU8(cursor, (uint8_t)arrivals[i].finished);
	}
}

/* Reads the hyperspace arrivals; `hasArrivals` 0 reads none. */
static void FilmState_GetArrivals(XwaStateCursor* cursor, int hasArrivals) {
	XwaCraftHyperspaceArrival* arrivals = s_rules.arrivals;
	int count;
	int i;
	int j;

	for (i = 0; i < XWA_CRAFT_HYPERSPACE_ARRIVALS; ++i) {
		memset(&arrivals[i], 0, sizeof arrivals[i]);
		arrivals[i].objIdx = -1;
	}
	count = hasArrivals ? XwaStateCursor_GetU8(cursor) : 0;
	for (i = 0; i < count && i < XWA_CRAFT_HYPERSPACE_ARRIVALS; ++i) {
		arrivals[i].objIdx = XwaStateCursor_GetI32(cursor);
		arrivals[i].cruise = XwaStateCursor_GetI32(cursor);
		arrivals[i].endSpeed = XwaStateCursor_GetI32(cursor);
		for (j = 0; j < 3; ++j) {
			arrivals[i].aim[j] = XwaStateCursor_GetI32(cursor);
		}
		arrivals[i].finished = XwaStateCursor_GetU8(cursor);
		if (arrivals[i].objIdx < 0 || arrivals[i].objIdx >= XWA_MAX_OBJECTS) {
			cursor->ok = 0;
		}
	}
}

static void FilmState_RestoreRules(void) {
	XwaShieldRecharge_RestoreFlightState(s_rules.shieldDelays);
	XwaWarheadPools_RestoreFlightState(s_rules.warheadPools);
	XwaMissionSettings_RestoreFlightState(s_rules.lastTargets);
	XwaCraftHyperspace_RestoreFlightState(s_rules.arrivals);
}

/* ---- the part of the block that multiplayer flights save too ---------- */

size_t XwaFilmState_SharedMaximum(void) {
	return sizeof s_rules + 1 + 4 + 2 + 2 +
		   g_regionObjectSlotEnd *
			   (size_t)(FILM_STATE_EXPLOSION_RECORD_SIZE + 2 + FILM_STATE_DYING_RECORD_SIZE) +
		   2 + g_regionObjectSlotEnd * (size_t)FILM_STATE_MOVEMENT_SIZE;
}

XwaFilmStateExplosions XwaFilmState_PutShared(XwaStateCursor* cursor, const XwaObjectSlotList* objects) {
	XwaFilmStateExplosions explosions;

	FilmState_PutDelaysPoolsAndTargets(cursor);
	FilmState_PutArrivals(cursor);
	explosions = FilmState_PutEffects(cursor, FILM_STATE_SHARED_VERSION, objects);
	FilmState_PutMovement(cursor, objects);
	return explosions;
}

void XwaFilmState_RestoreShared(XwaStateCursor* cursor, const XwaObjectSlotList* objects) {
	FilmStateEffects effects;
	FilmStateMovement movement;

	memset(&effects, 0, sizeof effects);
	memset(&movement, 0, sizeof movement);
	FilmState_GetDelaysPoolsAndTargets(cursor);
	FilmState_GetArrivals(cursor, 1);
	FilmState_GetEffects(cursor, FILM_STATE_SHARED_VERSION, &effects);
	FilmState_GetMovement(cursor, &movement);
	if (cursor->ok) {
		FilmState_RestoreRules();
		/* the records of the local player's own explosions stay */
		XwaEffectRecords_ClearRegions();
		FilmState_SetEffects(&effects);
		XwaEffectRecords_PickRegionEffects(objects->slots, objects->count);
		FilmState_RestoreMovement(&movement);
	}
	FilmState_FreeEffects(&effects);
	free(movement.objects);
}

void XwaFilmState_Configure(const char* modFolder) {
	const char* name = modFolder;
	const char* p;
	size_t length;

	for (p = modFolder; *p != '\0'; ++p) {
		if ((*p == '/' || *p == '\\') && p[1] != '\0') {
			name = p + 1;
		}
	}
	length = strcspn(name, "/\\");
	if (length > FILM_STATE_MOD_NAME_MAX) {
		length = FILM_STATE_MOD_NAME_MAX;
	}
	memcpy(s_modName, name, length);
	s_modName[length] = '\0';
}

void XwaFilmState_Write(void) {
	/* Without the memory for the effect records and the movement, the block has the counter and no records
	   or movement. */
	static uint8_t fallback[4 + FILM_STATE_MAX_SIZE + 4 + 2 + 2 + 2];
	static XwaObjectSlotList objects;
	uint8_t* buffer;
	size_t size;
	XwaStateCursor cursor = { fallback, sizeof fallback, 4, 1 };
	XwaHangarsFlightState hangars;
	XwaHangarSceneFlightState scene;
	XwaDeathStarReactorState deathStar;
	size_t length = strlen(s_modName);
	int i;

	XwaObjectSlotList_Fill(&objects);
	size = 4 + FILM_STATE_MAX_SIZE + FilmState_EffectsSize(&objects) + FilmState_MovementSize(&objects);
	buffer = malloc(size);
	if (buffer != NULL) {
		cursor.data = buffer;
		cursor.size = size;
	} else {
		Aeron_LogWarn("xwa.film",
					  "film: no memory for the effect records; the film is recorded without them");
		objects.count = 0;
	}
	XwaHangars_SaveFlightState(&hangars);
	XwaHangarScene_SaveFlightState(&scene);
	deathStar = g_xwaDeathStarReactor;

	XwaStateCursor_PutU16(&cursor, FILM_STATE_VERSION);
	XwaStateCursor_PutU16(&cursor, (uint16_t)XwaModernFlightTiming_StepTicks());
	XwaStateCursor_PutU8(&cursor, (uint8_t)(XwaModelSource_HasReplacements() != 0));
	XwaStateCursor_PutU8(&cursor, (uint8_t)length);
	XwaStateCursor_PutBytes(&cursor, s_modName, length);
	FilmState_PutDelaysPoolsAndTargets(&cursor);
	XwaStateCursor_PutU8(&cursor, hangars.resolved);
	XwaStateCursor_PutU8(&cursor, hangars.inHangar);
	XwaStateCursor_PutU8(&cursor, hangars.provingGround);
	XwaStateCursor_PutU8(&cursor, hangars.shipMarkings);
	XwaStateCursor_PutI32(&cursor, hangars.shipIff);
	XwaStateCursor_PutBytes(&cursor, hangars.shipKey, sizeof hangars.shipKey);
	XwaStateCursor_PutI32(&cursor, scene.launchRefOffset[0]);
	XwaStateCursor_PutI32(&cursor, scene.launchRefOffset[1]);
	XwaStateCursor_PutI32(&cursor, scene.reentryStartY);
	XwaStateCursor_PutU8(&cursor, scene.shuttleLoaded);
	for (i = 0; i < 3; ++i) {
		XwaStateCursor_PutI32(&cursor, deathStar.reactorRandomDrift[i]);
	}
	for (i = 0; i < 3; ++i) {
		XwaStateCursor_PutI32(&cursor, deathStar.reactorRandomDriftRemainder[i]);
	}
	XwaStateCursor_PutI32(&cursor, deathStar.reactorCylinderYawRemainder);
	XwaStateCursor_PutI32(&cursor, deathStar.reactorCoreDriftSpeedRemainder);
	XwaStateCursor_PutI32(&cursor, deathStar.reactorCorePitchRemainder);
	for (i = 0; i < 3; ++i) {
		XwaStateCursor_PutF64(&cursor, deathStar.reactorCoreDirectedDriftRemainder[i]);
	}
	XwaStateCursor_PutU16(&cursor, deathStar.shockwaveLightValue);
	FilmState_PutArrivals(&cursor);
	FilmState_PutEffects(&cursor, FILM_STATE_VERSION, &objects);
	FilmState_PutMovement(&cursor, &objects);

	Aeron_WriteU32Le(cursor.data, (uint32_t)(cursor.at - 4));
	Film_WriteBytesBuffered(cursor.data, cursor.at);
	free(buffer);
}

void XwaFilmState_Read(void) {
	uint8_t* buffer;
	uint8_t sizeBytes[4];
	XwaStateCursor cursor = { NULL, 0, 0, 1 };
	FilmStateEffects effects;
	FilmStateMovement movement;
	XwaHangarsFlightState hangars;
	XwaHangarSceneFlightState scene;
	XwaDeathStarReactorState deathStar;
	char modName[FILM_STATE_MOD_NAME_MAX + 1];
	uint16_t version;
	uint32_t size;
	uint32_t left;
	int stepTicks;
	int replacements;
	size_t length;
	int i;

	memset(&effects, 0, sizeof effects);
	memset(&movement, 0, sizeof movement);
	if (!Film_ReadBytes(sizeBytes, sizeof sizeBytes)) {
		return;
	}
	size = Aeron_ReadU32Le(sizeBytes);
	cursor.size = size < FILM_STATE_MAX_SIZE + FILM_STATE_EFFECTS_MAX_SIZE + FILM_STATE_MOVEMENT_MAX_SIZE
					  ? size
					  : FILM_STATE_MAX_SIZE + FILM_STATE_EFFECTS_MAX_SIZE + FILM_STATE_MOVEMENT_MAX_SIZE;
	buffer = malloc(cursor.size + 1);
	cursor.data = buffer;
	if (buffer == NULL) {
		Aeron_LogWarn("xwa.film", "film: no memory for the port's state block; it is ignored");
		cursor.size = 0;
		cursor.ok = 0;
	} else if (!Film_ReadBytes(buffer, (int)cursor.size)) {
		free(buffer);
		return;
	}
	/* The rest of a larger block, from a newer version, is skipped. */
	for (left = size - (uint32_t)cursor.size; left > 0;) {
		uint8_t skip[256];
		const uint32_t chunk = left < sizeof skip ? left : (uint32_t)sizeof skip;

		if (!Film_ReadBytes(skip, (int)chunk)) {
			free(buffer);
			return;
		}
		left -= chunk;
	}
	if (buffer == NULL) {
		return;
	}
	version = XwaStateCursor_GetU16(&cursor);
	/* Each version adds to the one before: version 1 has no hyperspace arrivals, versions 1 and 2 have no
	   effect records, and versions 1 to 3 no lifetimes or movement. */
	if (version < 1 || version > FILM_STATE_VERSION || !cursor.ok) {
		Aeron_LogWarn("xwa.film", "film: the port's state block has another version; it is ignored");
		free(buffer);
		return;
	}

	stepTicks = XwaStateCursor_GetU16(&cursor);
	replacements = XwaStateCursor_GetU8(&cursor);
	length = XwaStateCursor_GetU8(&cursor);
	XwaStateCursor_GetBytes(&cursor, modName, length);
	modName[length] = '\0';
	FilmState_GetDelaysPoolsAndTargets(&cursor);
	hangars.resolved = XwaStateCursor_GetU8(&cursor);
	hangars.inHangar = XwaStateCursor_GetU8(&cursor);
	hangars.provingGround = XwaStateCursor_GetU8(&cursor);
	hangars.shipMarkings = XwaStateCursor_GetU8(&cursor);
	hangars.shipIff = XwaStateCursor_GetI32(&cursor);
	XwaStateCursor_GetBytes(&cursor, hangars.shipKey, sizeof hangars.shipKey);
	scene.launchRefOffset[0] = XwaStateCursor_GetI32(&cursor);
	scene.launchRefOffset[1] = XwaStateCursor_GetI32(&cursor);
	scene.reentryStartY = XwaStateCursor_GetI32(&cursor);
	scene.shuttleLoaded = XwaStateCursor_GetU8(&cursor);
	for (i = 0; i < 3; ++i) {
		deathStar.reactorRandomDrift[i] = XwaStateCursor_GetI32(&cursor);
	}
	for (i = 0; i < 3; ++i) {
		deathStar.reactorRandomDriftRemainder[i] = XwaStateCursor_GetI32(&cursor);
	}
	deathStar.reactorCylinderYawRemainder = XwaStateCursor_GetI32(&cursor);
	deathStar.reactorCoreDriftSpeedRemainder = XwaStateCursor_GetI32(&cursor);
	deathStar.reactorCorePitchRemainder = XwaStateCursor_GetI32(&cursor);
	for (i = 0; i < 3; ++i) {
		deathStar.reactorCoreDirectedDriftRemainder[i] = XwaStateCursor_GetF64(&cursor);
	}
	deathStar.shockwaveLightValue = XwaStateCursor_GetU16(&cursor);
	FilmState_GetArrivals(&cursor, version >= 2);
	if (version >= 3) {
		FilmState_GetEffects(&cursor, version, &effects);
	}
	if (version >= 4) {
		FilmState_GetMovement(&cursor, &movement);
	}
	free(buffer);
	if (!cursor.ok) {
		Aeron_LogWarn("xwa.film", "film: the port's state block is too short; it is ignored");
		FilmState_FreeEffects(&effects);
		free(movement.objects);
		return;
	}

	if (strcmp(modName, s_modName) != 0) {
		Aeron_LogWarn("xwa.film",
					  "film: recorded with the mod '%s', played with '%s'; it can play differently", modName,
					  s_modName);
	}
	if (replacements != (XwaModelSource_HasReplacements() != 0)) {
		Aeron_LogWarn("xwa.film", "film: recorded with the model replacements %s; it can play differently",
					  replacements ? "on" : "off");
	}
	XwaModernFlightTiming_UseFilmStepTicks(stepTicks);
	FilmState_RestoreRules();
	XwaHangars_RestoreFlightState(&hangars);
	XwaHangarScene_RestoreFlightState(&scene);
	g_xwaDeathStarReactor = deathStar;
	FilmState_RestoreEffects(&effects, version >= 3);
	FilmState_FreeEffects(&effects);
	if (version >= 4) {
		FilmState_RestoreMovement(&movement);
	}
	free(movement.objects);
}

/* The table's layout: its slots, and the slots of its craft, projectile,
   player projectile and explosion blocks. */
enum { FILM_LAYOUT_VALUES = 5 };

static void FilmState_Layout(uint32_t values[FILM_LAYOUT_VALUES]) {
	values[0] = g_objectTableSlotCount;
	values[1] = g_craftObjectSlotsTotal;
	values[2] = g_projectileObjectSlotsTotal;
	values[3] = g_playerProjectileSlotsTotal;
	values[4] = g_explosionObjectSlotsTotal;
}

void XwaFilmState_WriteLayout(void) {
	uint8_t bytes[4 * FILM_LAYOUT_VALUES];
	uint32_t values[FILM_LAYOUT_VALUES];
	int i;

	FilmState_Layout(values);
	for (i = 0; i < FILM_LAYOUT_VALUES; ++i) {
		Aeron_WriteU32Le(bytes + 4 * i, values[i]);
	}
	Film_WriteBytesBuffered(bytes, sizeof bytes);
}

void XwaFilmState_UseLayoutCounts(void) {
	uint8_t bytes[4 * FILM_LAYOUT_VALUES];

	Film_SeekPastEmbeddedMissionData();
	if (!Film_ReadBytes(bytes, sizeof bytes)) {
		return;
	}
	/* After the slot count: the craft, projectile, player projectile and
	   explosion slot totals. */
	XwaObjectLimits_UseFilmCounts(Aeron_ReadU32Le(bytes + 4), Aeron_ReadU32Le(bytes + 8),
								  Aeron_ReadU32Le(bytes + 12), Aeron_ReadU32Le(bytes + 16));
}

int XwaFilmState_ReadLayout(void) {
	uint8_t bytes[4 * FILM_LAYOUT_VALUES];
	uint32_t values[FILM_LAYOUT_VALUES];
	int i;

	FilmState_Layout(values);
	if (!Film_ReadBytes(bytes, sizeof bytes)) {
		return 0;
	}
	for (i = 0; i < FILM_LAYOUT_VALUES; ++i) {
		if (Aeron_ReadU32Le(bytes + 4 * i) != values[i]) {
			Aeron_LogError(
				"xwa.film",
				"film: recorded with an object table of %u slots, and this one has %u, or its blocks "
				"differ; it can't play",
				Aeron_ReadU32Le(bytes), values[0]);
			return 0;
		}
	}
	return 1;
}
