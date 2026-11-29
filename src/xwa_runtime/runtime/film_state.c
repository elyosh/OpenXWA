#include "xwa_runtime/runtime/film_state.h"

#include "aeron/log.h"
#include "xwa/flight/death_star.h"
#include "xwa/flight/film.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/hangar.h"
#include "xwa/flight/object/object.h"
#include "xwa/flight/player/player.h"
#include "xwa/render/renderer.h"
#include "xwa/util/byte_order.h"
#include "xwa_runtime/models/craft_hyperspace.h"
#include "xwa_runtime/models/effect_records.h"
#include "xwa_runtime/models/hangar_scene.h"
#include "xwa_runtime/models/hangars.h"
#include "xwa_runtime/models/mission_settings.h"
#include "xwa_runtime/models/model_source.h"
#include "xwa_runtime/models/object_limits.h"
#include "xwa_runtime/models/shield_recharge.h"
#include "xwa_runtime/models/warhead_pools.h"
#include "xwa_runtime/timing/modern_flight_timing.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Modern port module; no original counterpart.

   The block, in little-endian order:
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
	   (the fraction of a unit carried to the next step, Object_StepQ15).
   A newer block version is skipped. */

enum {
	FILM_STATE_VERSION = 4,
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

typedef struct FilmStateCursor {
	uint8_t* data;
	size_t size;
	size_t at;
	int ok;
} FilmStateCursor;

static uint8_t* FilmState_Take(FilmStateCursor* cursor, size_t size) {
	uint8_t* data;

	if (!cursor->ok || cursor->size - cursor->at < size) {
		cursor->ok = 0;
		return NULL;
	}
	data = cursor->data + cursor->at;
	cursor->at += size;
	return data;
}

static void FilmState_PutU8(FilmStateCursor* cursor, uint8_t value) {
	uint8_t* data = FilmState_Take(cursor, 1);

	if (data != NULL) {
		*data = value;
	}
}

static void FilmState_PutU16(FilmStateCursor* cursor, uint16_t value) {
	uint8_t* data = FilmState_Take(cursor, 2);

	if (data != NULL) {
		ByteOrder_WriteU16Le(data, value);
	}
}

static void FilmState_PutI32(FilmStateCursor* cursor, int32_t value) {
	uint8_t* data = FilmState_Take(cursor, 4);

	if (data != NULL) {
		ByteOrder_WriteU32Le(data, (uint32_t)value);
	}
}

static void FilmState_PutF64(FilmStateCursor* cursor, double value) {
	uint8_t* data = FilmState_Take(cursor, 8);
	uint64_t bits;

	if (data != NULL) {
		memcpy(&bits, &value, sizeof bits);
		ByteOrder_WriteU32Le(data, (uint32_t)bits);
		ByteOrder_WriteU32Le(data + 4, (uint32_t)(bits >> 32));
	}
}

static void FilmState_PutBytes(FilmStateCursor* cursor, const void* bytes, size_t size) {
	uint8_t* data = FilmState_Take(cursor, size);

	if (data != NULL) {
		memcpy(data, bytes, size);
	}
}

static uint8_t FilmState_GetU8(FilmStateCursor* cursor) {
	const uint8_t* data = FilmState_Take(cursor, 1);

	return data != NULL ? *data : 0;
}

static uint16_t FilmState_GetU16(FilmStateCursor* cursor) {
	const uint8_t* data = FilmState_Take(cursor, 2);

	return data != NULL ? ByteOrder_ReadU16Le(data) : 0;
}

static int32_t FilmState_GetI32(FilmStateCursor* cursor) {
	const uint8_t* data = FilmState_Take(cursor, 4);

	return data != NULL ? ByteOrder_ReadI32Le(data) : 0;
}

static double FilmState_GetF64(FilmStateCursor* cursor) {
	const uint8_t* data = FilmState_Take(cursor, 8);
	uint64_t bits;
	double value = 0.0;

	if (data != NULL) {
		bits = (uint64_t)ByteOrder_ReadU32Le(data) | (uint64_t)ByteOrder_ReadU32Le(data + 4) << 32;
		memcpy(&value, &bits, sizeof value);
	}
	return value;
}

static void FilmState_GetBytes(FilmStateCursor* cursor, void* bytes, size_t size) {
	const uint8_t* data = FilmState_Take(cursor, size);

	if (data != NULL) {
		memcpy(bytes, data, size);
	} else {
		memset(bytes, 0, size);
	}
}

static void FilmState_PutF32(FilmStateCursor* cursor, float value) {
	uint32_t bits;

	memcpy(&bits, &value, sizeof bits);
	FilmState_PutI32(cursor, (int32_t)bits);
}

static float FilmState_GetF32(FilmStateCursor* cursor) {
	const uint32_t bits = (uint32_t)FilmState_GetI32(cursor);
	float value;

	memcpy(&value, &bits, sizeof value);
	return value;
}

/* ---- the effect records (effect_records.h) --------------------------- */

/* The record that a film saves for `slot`, or NULL: the explosions of the regions' slots, which the world
   state saves. The local transient slots aren't in it. */
static const XwaExplosionRecord* FilmState_SavedExplosion(uint32_t slot) {
	const XwaExplosionRecord* record;

	if (g_objectTable[slot].objectType == OBJ_None || g_objectTable[slot].genusId != GENUS_Explosion) {
		return NULL;
	}
	record = XwaEffectRecords_Explosion(slot);
	return record != NULL && (record->cause != XWA_EXPLOSION_CAUSE_NONE ||
							  record->source_slot != XWA_EFFECT_RECORD_NO_SLOT)
			   ? record
			   : NULL;
}

/* The dying record that a film saves for `slot`, or NULL. */
static const XwaDyingRecord* FilmState_SavedDying(uint32_t slot) {
	const ObjectRecord* object = &g_objectTable[slot];
	const XwaDyingRecord* record;

	if (object->objectType == OBJ_None || object->mobj == NULL || object->mobj->pCraft == NULL ||
		object->mobj->pCraft->craftState != CRAFT_STATE_DYING) {
		return NULL;
	}
	record = XwaEffectRecords_Dying(slot);
	return record != NULL && record->ticks != 0 ? record : NULL;
}

/* The size of the effect records' part of the block. */
static size_t FilmState_EffectsSize(void) {
	size_t size = 4 + 2 + 2;
	uint32_t slot;

	if (g_objectTable == NULL) {
		return size;
	}
	for (slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		if (FilmState_SavedExplosion(slot) != NULL) {
			size += FILM_STATE_EXPLOSION_RECORD_SIZE;
		}
		if (FilmState_SavedDying(slot) != NULL) {
			size += FILM_STATE_DYING_RECORD_SIZE;
		}
	}
	return size;
}

static void FilmState_PutExplosionRecord(FilmStateCursor* cursor, uint16_t slot,
										 const XwaExplosionRecord* record) {
	int i;

	FilmState_PutU16(cursor, slot);
	FilmState_PutI32(cursor, (int32_t)record->start_tick);
	FilmState_PutU8(cursor, record->cause);
	FilmState_PutU8(cursor, record->flags);
	FilmState_PutU8(cursor, record->index);
	FilmState_PutU8(cursor, record->count);
	FilmState_PutU16(cursor, record->source_slot);
	FilmState_PutU16(cursor, record->source_type);
	FilmState_PutU16(cursor, record->weapon_type);
	FilmState_PutU16(cursor, record->component);
	FilmState_PutI32(cursor, record->source_length);
	for (i = 0; i < 9; ++i) {
		FilmState_PutU16(cursor, (uint16_t)record->source_rows[i]);
	}
	for (i = 0; i < 3; ++i) {
		FilmState_PutF32(cursor, record->local_position[i]);
	}
	for (i = 0; i < 3; ++i) {
		FilmState_PutF32(cursor, record->normal[i]);
	}
	FilmState_PutI32(cursor, (int32_t)record->lifetime_ticks);
}

static void FilmState_GetExplosionRecord(FilmStateCursor* cursor, uint16_t version, uint16_t* slot,
										 XwaExplosionRecord* record) {
	int i;

	*slot = FilmState_GetU16(cursor);
	record->start_tick = (uint32_t)FilmState_GetI32(cursor);
	record->cause = FilmState_GetU8(cursor);
	record->flags = FilmState_GetU8(cursor);
	record->index = FilmState_GetU8(cursor);
	record->count = FilmState_GetU8(cursor);
	record->source_slot = FilmState_GetU16(cursor);
	record->source_type = FilmState_GetU16(cursor);
	record->weapon_type = FilmState_GetU16(cursor);
	record->component = FilmState_GetU16(cursor);
	record->source_length = FilmState_GetI32(cursor);
	for (i = 0; i < 9; ++i) {
		record->source_rows[i] = (int16_t)FilmState_GetU16(cursor);
	}
	for (i = 0; i < 3; ++i) {
		record->local_position[i] = FilmState_GetF32(cursor);
	}
	for (i = 0; i < 3; ++i) {
		record->normal[i] = FilmState_GetF32(cursor);
	}
	/* an older film's explosions end as in the original game */
	record->lifetime_ticks = version >= 4 ? (uint32_t)FilmState_GetI32(cursor) : 0;
}

/* Writes the effect records' part; `withRecords` 0 writes the counter with no records. */
static void FilmState_PutEffects(FilmStateCursor* cursor, int withRecords) {
	uint16_t count = 0;
	uint32_t slot;

	withRecords = withRecords && g_objectTable != NULL;
	FilmState_PutI32(cursor, (int32_t)XwaEffectRecords_Tick());
	for (slot = 0; withRecords && slot < g_regionObjectSlotEnd; ++slot) {
		count = (uint16_t)(count + (FilmState_SavedExplosion(slot) != NULL));
	}
	FilmState_PutU16(cursor, count);
	for (slot = 0; withRecords && slot < g_regionObjectSlotEnd; ++slot) {
		const XwaExplosionRecord* record = FilmState_SavedExplosion(slot);

		if (record != NULL) {
			FilmState_PutExplosionRecord(cursor, (uint16_t)slot, record);
		}
	}
	count = 0;
	for (slot = 0; withRecords && slot < g_regionObjectSlotEnd; ++slot) {
		count = (uint16_t)(count + (FilmState_SavedDying(slot) != NULL));
	}
	FilmState_PutU16(cursor, count);
	for (slot = 0; withRecords && slot < g_regionObjectSlotEnd; ++slot) {
		const XwaDyingRecord* record = FilmState_SavedDying(slot);

		if (record != NULL) {
			FilmState_PutU16(cursor, (uint16_t)slot);
			FilmState_PutI32(cursor, (int32_t)record->start_tick);
			FilmState_PutI32(cursor, record->ticks);
		}
	}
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

static void FilmState_GetEffects(FilmStateCursor* cursor, uint16_t version, FilmStateEffects* effects) {
	uint16_t i;

	effects->tick = (uint32_t)FilmState_GetI32(cursor);
	effects->explosionCount = FilmState_GetU16(cursor);
	effects->explosionSlots = calloc(effects->explosionCount + 1u, sizeof *effects->explosionSlots);
	effects->explosions = calloc(effects->explosionCount + 1u, sizeof *effects->explosions);
	if (effects->explosionSlots == NULL || effects->explosions == NULL) {
		cursor->ok = 0;
		return;
	}
	for (i = 0; i < effects->explosionCount && cursor->ok; ++i) {
		FilmState_GetExplosionRecord(cursor, version, &effects->explosionSlots[i], &effects->explosions[i]);
	}
	effects->dyingCount = FilmState_GetU16(cursor);
	effects->dyingSlots = calloc(effects->dyingCount + 1u, sizeof *effects->dyingSlots);
	effects->dying = calloc(effects->dyingCount + 1u, sizeof *effects->dying);
	if (effects->dyingSlots == NULL || effects->dying == NULL) {
		cursor->ok = 0;
		return;
	}
	for (i = 0; i < effects->dyingCount && cursor->ok; ++i) {
		effects->dyingSlots[i] = FilmState_GetU16(cursor);
		effects->dying[i].start_tick = (uint32_t)FilmState_GetI32(cursor);
		effects->dying[i].ticks = FilmState_GetI32(cursor);
	}
}

/* Replaces the records of every slot with the film's. A film from before version 3 has none. */
static void FilmState_RestoreEffects(const FilmStateEffects* effects, int hasEffects) {
	uint16_t i;

	XwaEffectRecords_ClearAll();
	if (!hasEffects) {
		/* the explosions alive have no record: they take the unrecorded rule */
		XwaEffectRecords_PickAllEffects();
		return;
	}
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
	/* films don't save the explosions' effects: pick them again from the restored records, and from the
	   explosions themselves for those without one */
	XwaEffectRecords_PickAllEffects();
}

/* ---- the movement that the world state doesn't save ------------------- */

/* The mobile object in `slot` when it has movement that the world state doesn't save: a fraction of a unit
   carried to its next step (Object_StepQ15), or an explosion that slows down
   (explosions.destroyed_objects.stop_ms). NULL otherwise. */
static const MobileObject* FilmState_SavedMovement(uint32_t slot) {
	const ObjectRecord* object = &g_objectTable[slot];
	const MobileObject* mobj = object->mobj;

	if (object->objectType == OBJ_None || mobj == NULL) {
		return NULL;
	}
	return mobj->explosionStopTicks != 0 || mobj->moveFractionX != 0 || mobj->moveFractionY != 0 ||
				   mobj->moveFractionZ != 0
			   ? mobj
			   : NULL;
}

static size_t FilmState_MovementSize(void) {
	size_t size = 2;
	uint32_t slot;

	for (slot = 0; g_objectTable != NULL && slot < g_regionObjectSlotEnd; ++slot) {
		if (FilmState_SavedMovement(slot) != NULL) {
			size += FILM_STATE_MOVEMENT_SIZE;
		}
	}
	return size;
}

/* Writes the movement's part; `withObjects` 0 writes none. */
static void FilmState_PutMovement(FilmStateCursor* cursor, int withObjects) {
	uint16_t count = 0;
	uint32_t slot;

	withObjects = withObjects && g_objectTable != NULL;
	for (slot = 0; withObjects && slot < g_regionObjectSlotEnd; ++slot) {
		count = (uint16_t)(count + (FilmState_SavedMovement(slot) != NULL));
	}
	FilmState_PutU16(cursor, count);
	for (slot = 0; withObjects && slot < g_regionObjectSlotEnd; ++slot) {
		const MobileObject* mobj = FilmState_SavedMovement(slot);

		if (mobj != NULL) {
			FilmState_PutU16(cursor, (uint16_t)slot);
			FilmState_PutU16(cursor, mobj->explosionStartSpeed);
			FilmState_PutU16(cursor, mobj->explosionStopTicks);
			FilmState_PutU16(cursor, mobj->explosionAgeTicks);
			FilmState_PutU16(cursor, mobj->moveFractionX);
			FilmState_PutU16(cursor, mobj->moveFractionY);
			FilmState_PutU16(cursor, mobj->moveFractionZ);
		}
	}
}

/* The movement read from a block, until it's restored: for each object, the values in the order they're
   written. */
typedef struct FilmStateMovement {
	uint16_t count;
	uint16_t (*objects)[FILM_STATE_MOVEMENT_VALUES];
} FilmStateMovement;

static void FilmState_GetMovement(FilmStateCursor* cursor, FilmStateMovement* movement) {
	uint16_t i;
	int k;

	movement->count = FilmState_GetU16(cursor);
	movement->objects = calloc(movement->count + 1u, sizeof *movement->objects);
	if (movement->objects == NULL) {
		cursor->ok = 0;
		return;
	}
	for (i = 0; i < movement->count && cursor->ok; ++i) {
		for (k = 0; k < FILM_STATE_MOVEMENT_VALUES; ++k) {
			movement->objects[i][k] = FilmState_GetU16(cursor);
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
			Object_ResetMoveFraction(mobj);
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
	const size_t size = 4 + FILM_STATE_MAX_SIZE + FilmState_EffectsSize() + FilmState_MovementSize();
	uint8_t* buffer = malloc(size);
	const int withRecords = buffer != NULL;
	FilmStateCursor cursor = { withRecords ? buffer : fallback, withRecords ? size : sizeof fallback, 4, 1 };
	int32_t shieldDelays[XWA_SHIELD_RECHARGE_FLIGHT_GROUPS];
	static int32_t warheadPools[XWA_WARHEAD_POOLS_FLIGHT_GROUPS][XWA_WARHEAD_POOLS_TYPES];
	int32_t lastTargets[XWA_PLAYER_COUNT];
	XwaHangarsFlightState hangars;
	XwaHangarSceneFlightState scene;
	DeathStarModernFlightState deathStar;
	static XwaCraftHyperspaceArrival arrivals[XWA_CRAFT_HYPERSPACE_ARRIVALS];
	uint8_t arrivalCount = 0;
	size_t length = strlen(s_modName);
	int i;
	int j;

	XwaShieldRecharge_SaveFlightState(shieldDelays);
	XwaWarheadPools_SaveFlightState(warheadPools);
	XwaMissionSettings_SaveFlightState(lastTargets);
	XwaHangars_SaveFlightState(&hangars);
	XwaHangarScene_SaveFlightState(&scene);
	DeathStar_ModernSaveFlightState(&deathStar);
	XwaCraftHyperspace_SaveFlightState(arrivals);

	FilmState_PutU16(&cursor, FILM_STATE_VERSION);
	FilmState_PutU16(&cursor, (uint16_t)XwaModernFlightTiming_StepTicks());
	FilmState_PutU8(&cursor, (uint8_t)(XwaModelSource_HasReplacements() != 0));
	FilmState_PutU8(&cursor, (uint8_t)length);
	FilmState_PutBytes(&cursor, s_modName, length);
	for (i = 0; i < XWA_SHIELD_RECHARGE_FLIGHT_GROUPS; ++i) {
		FilmState_PutI32(&cursor, shieldDelays[i]);
	}
	for (i = 0; i < XWA_WARHEAD_POOLS_FLIGHT_GROUPS; ++i) {
		for (j = 0; j < XWA_WARHEAD_POOLS_TYPES; ++j) {
			FilmState_PutI32(&cursor, warheadPools[i][j]);
		}
	}
	for (i = 0; i < XWA_PLAYER_COUNT; ++i) {
		FilmState_PutI32(&cursor, lastTargets[i]);
	}
	FilmState_PutU8(&cursor, hangars.resolved);
	FilmState_PutU8(&cursor, hangars.inHangar);
	FilmState_PutU8(&cursor, hangars.provingGround);
	FilmState_PutU8(&cursor, hangars.shipMarkings);
	FilmState_PutI32(&cursor, hangars.shipIff);
	FilmState_PutBytes(&cursor, hangars.shipKey, sizeof hangars.shipKey);
	FilmState_PutI32(&cursor, scene.launchRefOffset[0]);
	FilmState_PutI32(&cursor, scene.launchRefOffset[1]);
	FilmState_PutI32(&cursor, scene.reentryStartY);
	FilmState_PutU8(&cursor, scene.shuttleLoaded);
	for (i = 0; i < 3; ++i) {
		FilmState_PutI32(&cursor, deathStar.reactorRandomDrift[i]);
	}
	for (i = 0; i < 3; ++i) {
		FilmState_PutI32(&cursor, deathStar.reactorRandomDriftRemainder[i]);
	}
	FilmState_PutI32(&cursor, deathStar.reactorCylinderYawRemainder);
	FilmState_PutI32(&cursor, deathStar.reactorCoreDriftSpeedRemainder);
	FilmState_PutI32(&cursor, deathStar.reactorCorePitchRemainder);
	for (i = 0; i < 3; ++i) {
		FilmState_PutF64(&cursor, deathStar.reactorCoreDirectedDriftRemainder[i]);
	}
	FilmState_PutU16(&cursor, deathStar.shockwaveLightValue);
	for (i = 0; i < XWA_CRAFT_HYPERSPACE_ARRIVALS; ++i) {
		arrivalCount = (uint8_t)(arrivalCount + (arrivals[i].objIdx >= 0));
	}
	FilmState_PutU8(&cursor, arrivalCount);
	for (i = 0; i < XWA_CRAFT_HYPERSPACE_ARRIVALS; ++i) {
		if (arrivals[i].objIdx < 0) {
			continue;
		}
		FilmState_PutI32(&cursor, arrivals[i].objIdx);
		FilmState_PutI32(&cursor, arrivals[i].cruise);
		FilmState_PutI32(&cursor, arrivals[i].endSpeed);
		for (j = 0; j < 3; ++j) {
			FilmState_PutI32(&cursor, arrivals[i].aim[j]);
		}
		FilmState_PutU8(&cursor, (uint8_t)arrivals[i].finished);
	}
	if (!withRecords) {
		Aeron_LogWarn("xwa.film",
					  "film: no memory for the effect records; the film is recorded without them");
	}
	FilmState_PutEffects(&cursor, withRecords);
	FilmState_PutMovement(&cursor, withRecords);

	ByteOrder_WriteU32Le(cursor.data, (uint32_t)(cursor.at - 4));
	Film_WriteBytesBuffered(cursor.data, cursor.at);
	free(buffer);
}

void XwaFilmState_Read(void) {
	uint8_t* buffer;
	uint8_t sizeBytes[4];
	FilmStateCursor cursor = { NULL, 0, 0, 1 };
	FilmStateEffects effects;
	FilmStateMovement movement;
	int32_t shieldDelays[XWA_SHIELD_RECHARGE_FLIGHT_GROUPS];
	static int32_t warheadPools[XWA_WARHEAD_POOLS_FLIGHT_GROUPS][XWA_WARHEAD_POOLS_TYPES];
	int32_t lastTargets[XWA_PLAYER_COUNT];
	XwaHangarsFlightState hangars;
	XwaHangarSceneFlightState scene;
	DeathStarModernFlightState deathStar;
	static XwaCraftHyperspaceArrival arrivals[XWA_CRAFT_HYPERSPACE_ARRIVALS];
	char modName[FILM_STATE_MOD_NAME_MAX + 1];
	uint16_t version;
	uint32_t size;
	uint32_t left;
	int stepTicks;
	int replacements;
	size_t length;
	int i;
	int j;

	memset(&effects, 0, sizeof effects);
	memset(&movement, 0, sizeof movement);
	if (!Film_ReadBytes(sizeBytes, sizeof sizeBytes)) {
		return;
	}
	size = ByteOrder_ReadU32Le(sizeBytes);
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
	version = FilmState_GetU16(&cursor);
	/* Each version adds to the one before: version 1 has no hyperspace arrivals, versions 1 and 2 have no
	   effect records, and versions 1 to 3 no lifetimes or movement. */
	if (version < 1 || version > FILM_STATE_VERSION || !cursor.ok) {
		Aeron_LogWarn("xwa.film", "film: the port's state block has another version; it is ignored");
		free(buffer);
		return;
	}

	stepTicks = FilmState_GetU16(&cursor);
	replacements = FilmState_GetU8(&cursor);
	length = FilmState_GetU8(&cursor);
	FilmState_GetBytes(&cursor, modName, length);
	modName[length] = '\0';
	for (i = 0; i < XWA_SHIELD_RECHARGE_FLIGHT_GROUPS; ++i) {
		shieldDelays[i] = FilmState_GetI32(&cursor);
	}
	for (i = 0; i < XWA_WARHEAD_POOLS_FLIGHT_GROUPS; ++i) {
		for (j = 0; j < XWA_WARHEAD_POOLS_TYPES; ++j) {
			warheadPools[i][j] = FilmState_GetI32(&cursor);
		}
	}
	for (i = 0; i < XWA_PLAYER_COUNT; ++i) {
		lastTargets[i] = FilmState_GetI32(&cursor);
	}
	hangars.resolved = FilmState_GetU8(&cursor);
	hangars.inHangar = FilmState_GetU8(&cursor);
	hangars.provingGround = FilmState_GetU8(&cursor);
	hangars.shipMarkings = FilmState_GetU8(&cursor);
	hangars.shipIff = FilmState_GetI32(&cursor);
	FilmState_GetBytes(&cursor, hangars.shipKey, sizeof hangars.shipKey);
	scene.launchRefOffset[0] = FilmState_GetI32(&cursor);
	scene.launchRefOffset[1] = FilmState_GetI32(&cursor);
	scene.reentryStartY = FilmState_GetI32(&cursor);
	scene.shuttleLoaded = FilmState_GetU8(&cursor);
	for (i = 0; i < 3; ++i) {
		deathStar.reactorRandomDrift[i] = FilmState_GetI32(&cursor);
	}
	for (i = 0; i < 3; ++i) {
		deathStar.reactorRandomDriftRemainder[i] = FilmState_GetI32(&cursor);
	}
	deathStar.reactorCylinderYawRemainder = FilmState_GetI32(&cursor);
	deathStar.reactorCoreDriftSpeedRemainder = FilmState_GetI32(&cursor);
	deathStar.reactorCorePitchRemainder = FilmState_GetI32(&cursor);
	for (i = 0; i < 3; ++i) {
		deathStar.reactorCoreDirectedDriftRemainder[i] = FilmState_GetF64(&cursor);
	}
	deathStar.shockwaveLightValue = FilmState_GetU16(&cursor);
	for (i = 0; i < XWA_CRAFT_HYPERSPACE_ARRIVALS; ++i) {
		memset(&arrivals[i], 0, sizeof arrivals[i]);
		arrivals[i].objIdx = -1;
	}
	if (version >= 2) {
		const int count = FilmState_GetU8(&cursor);

		for (i = 0; i < count && i < XWA_CRAFT_HYPERSPACE_ARRIVALS; ++i) {
			arrivals[i].objIdx = FilmState_GetI32(&cursor);
			arrivals[i].cruise = FilmState_GetI32(&cursor);
			arrivals[i].endSpeed = FilmState_GetI32(&cursor);
			for (j = 0; j < 3; ++j) {
				arrivals[i].aim[j] = FilmState_GetI32(&cursor);
			}
			arrivals[i].finished = FilmState_GetU8(&cursor);
			if (arrivals[i].objIdx < 0 || arrivals[i].objIdx >= XWA_MAX_OBJECTS) {
				cursor.ok = 0;
			}
		}
	}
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
	XwaShieldRecharge_RestoreFlightState(shieldDelays);
	XwaWarheadPools_RestoreFlightState(warheadPools);
	XwaMissionSettings_RestoreFlightState(lastTargets);
	XwaHangars_RestoreFlightState(&hangars);
	XwaHangarScene_RestoreFlightState(&scene);
	DeathStar_ModernRestoreFlightState(&deathStar);
	XwaCraftHyperspace_RestoreFlightState(arrivals);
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
		ByteOrder_WriteU32Le(bytes + 4 * i, values[i]);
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
	XwaObjectLimits_UseFilmCounts(ByteOrder_ReadU32Le(bytes + 4), ByteOrder_ReadU32Le(bytes + 8),
								  ByteOrder_ReadU32Le(bytes + 12), ByteOrder_ReadU32Le(bytes + 16));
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
		if (ByteOrder_ReadU32Le(bytes + 4 * i) != values[i]) {
			Aeron_LogError(
				"xwa.film",
				"film: recorded with an object table of %u slots, and this one has %u, or its blocks "
				"differ; it can't play",
				ByteOrder_ReadU32Le(bytes), values[0]);
			return 0;
		}
	}
	return 1;
}
