#ifndef XWA_RUNTIME_STATE_CURSOR_H
#define XWA_RUNTIME_STATE_CURSOR_H

#include "aeron/byte_order.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Writes or reads the port's state in a block of memory, in little-endian order, for films (film_state.h)
   and for multiplayer flights (flight_checkpoint.h). A value that goes past `size` clears `ok`: nothing is
   written, and 0 is read. */
typedef struct XwaStateCursor {
	uint8_t* data;
	size_t size;
	size_t at;
	int ok;
} XwaStateCursor;

/* These functions are inline because a multiplayer flight writes and reads tens of thousands of values
   several times per second. */

/* Returns the next `size` bytes and moves past them, or NULL if the block is too short. */
static inline uint8_t* XwaStateCursor_Take(XwaStateCursor* cursor, size_t size) {
	uint8_t* data;

	if (!cursor->ok || cursor->size - cursor->at < size) {
		cursor->ok = 0;
		return NULL;
	}
	data = cursor->data + cursor->at;
	cursor->at += size;
	return data;
}

static inline void XwaStateCursor_PutU8(XwaStateCursor* cursor, uint8_t value) {
	uint8_t* data = XwaStateCursor_Take(cursor, 1);

	if (data != NULL) {
		*data = value;
	}
}

static inline void XwaStateCursor_PutU16(XwaStateCursor* cursor, uint16_t value) {
	uint8_t* data = XwaStateCursor_Take(cursor, 2);

	if (data != NULL) {
		Aeron_WriteU16Le(data, value);
	}
}

static inline void XwaStateCursor_PutI32(XwaStateCursor* cursor, int32_t value) {
	uint8_t* data = XwaStateCursor_Take(cursor, 4);

	if (data != NULL) {
		Aeron_WriteU32Le(data, (uint32_t)value);
	}
}

static inline void XwaStateCursor_PutF64(XwaStateCursor* cursor, double value) {
	uint8_t* data = XwaStateCursor_Take(cursor, 8);
	uint64_t bits;

	if (data != NULL) {
		memcpy(&bits, &value, sizeof bits);
		Aeron_WriteU32Le(data, (uint32_t)bits);
		Aeron_WriteU32Le(data + 4, (uint32_t)(bits >> 32));
	}
}

static inline void XwaStateCursor_PutBytes(XwaStateCursor* cursor, const void* bytes, size_t size) {
	uint8_t* data = XwaStateCursor_Take(cursor, size);

	if (data != NULL) {
		memcpy(data, bytes, size);
	}
}

static inline uint8_t XwaStateCursor_GetU8(XwaStateCursor* cursor) {
	const uint8_t* data = XwaStateCursor_Take(cursor, 1);

	return data != NULL ? *data : 0;
}

static inline uint16_t XwaStateCursor_GetU16(XwaStateCursor* cursor) {
	const uint8_t* data = XwaStateCursor_Take(cursor, 2);

	return data != NULL ? Aeron_ReadU16Le(data) : 0;
}

static inline int32_t XwaStateCursor_GetI32(XwaStateCursor* cursor) {
	const uint8_t* data = XwaStateCursor_Take(cursor, 4);

	return data != NULL ? Aeron_ReadI32Le(data) : 0;
}

static inline double XwaStateCursor_GetF64(XwaStateCursor* cursor) {
	const uint8_t* data = XwaStateCursor_Take(cursor, 8);
	uint64_t bits;
	double value = 0.0;

	if (data != NULL) {
		bits = (uint64_t)Aeron_ReadU32Le(data) | (uint64_t)Aeron_ReadU32Le(data + 4) << 32;
		memcpy(&value, &bits, sizeof value);
	}
	return value;
}

static inline void XwaStateCursor_GetBytes(XwaStateCursor* cursor, void* bytes, size_t size) {
	const uint8_t* data = XwaStateCursor_Take(cursor, size);

	if (data != NULL) {
		memcpy(bytes, data, size);
	} else {
		memset(bytes, 0, size);
	}
}

static inline void XwaStateCursor_PutF32(XwaStateCursor* cursor, float value) {
	uint32_t bits;

	memcpy(&bits, &value, sizeof bits);
	XwaStateCursor_PutI32(cursor, (int32_t)bits);
}

static inline float XwaStateCursor_GetF32(XwaStateCursor* cursor) {
	const uint32_t bits = (uint32_t)XwaStateCursor_GetI32(cursor);
	float value;

	memcpy(&value, &bits, sizeof value);
	return value;
}

#endif
