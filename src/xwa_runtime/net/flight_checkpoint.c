#include "xwa_runtime/net/flight_checkpoint.h"

#include "aeron/byte_order.h"
#include "aeron/log.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/player/player.h"
#include "xwa_runtime/runtime/film_state.h"
#include "xwa_runtime/runtime/object_list.h"
#include "xwa_runtime/runtime/state_cursor.h"
#include "xwa_runtime/timing/high_rate_motion.h"
#include "xwa_runtime/timing/modern_flight_timing.h"

#include <string.h>

static const uint8_t s_magic[4] = { 'X', 'W', 'C', 'P' };
static XwaObjectSlotList s_objects;
static XwaFlightCheckpointLayout s_layout;

int XwaFlightCheckpoint_IsUsed(void) { return g_flightPlayerCount > 1; }

size_t XwaFlightCheckpoint_Maximum(void) {
	return sizeof s_magic + XwaFilmState_SharedMaximum() + XWA_MODERN_FLIGHT_TIMING_STATE_SIZE +
		   XwaHighRateMotion_StateMaximum() + 4;
}

size_t XwaFlightCheckpoint_Append(uint8_t* image, size_t worldSize, size_t capacity) {
	XwaStateCursor cursor = { image, capacity, worldSize, 1 };
	XwaFilmStateExplosions explosions;

	memset(&s_layout, 0, sizeof s_layout);
	XwaObjectSlotList_Fill(&s_objects);
	XwaStateCursor_PutBytes(&cursor, s_magic, sizeof s_magic);
	explosions = XwaFilmState_PutShared(&cursor, &s_objects);
	XwaModernFlightTiming_PutState(&cursor);
	XwaHighRateMotion_PutState(&cursor, &s_objects);
	XwaStateCursor_PutI32(&cursor, (int32_t)worldSize);
	if (!cursor.ok) {
		Aeron_LogError("xwa.network", "world image: the port's state doesn't fit in the %zu-byte buffer",
					   capacity);
		return worldSize;
	}
	s_layout.start = worldSize;
	s_layout.explosionsStart = explosions.start;
	s_layout.explosionsEnd = explosions.end;
	s_layout.end = cursor.at;
	return cursor.at;
}

const XwaFlightCheckpointLayout* XwaFlightCheckpoint_Layout(void) { return &s_layout; }

void XwaFlightCheckpoint_Restore(uint8_t* image, size_t size) {
	const size_t worldSize = size >= 4 ? Aeron_ReadU32Le(image + size - 4) : 0;
	XwaStateCursor cursor = { image, size, worldSize, 1 };
	uint8_t magic[4];

	XwaStateCursor_GetBytes(&cursor, magic, sizeof magic);
	if (size < 4 || worldSize > size || memcmp(magic, s_magic, sizeof magic) != 0) {
		Aeron_LogError("xwa.network", "world image: the port's state isn't in this image of %zu bytes", size);
		return;
	}
	XwaObjectSlotList_Fill(&s_objects);
	XwaFilmState_RestoreShared(&cursor, &s_objects);
	XwaModernFlightTiming_RestoreState(&cursor);
	XwaHighRateMotion_RestoreState(&cursor);
	if (!cursor.ok) {
		Aeron_LogError("xwa.network", "world image: the port's state is damaged");
	}
}
