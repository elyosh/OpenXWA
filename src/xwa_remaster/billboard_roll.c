/*
 * Steady sprite roll (billboard_roll.h).
 *
 * A sprite with roll r has its picture's down axis along (sin r, cos r) in the view (the corners' +h side, which the
 * default uvs make the picture's bottom), so its up in the view is (-sin r, -cos r, 0).
 */
#include "xwa_remaster/billboard_roll.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* Under this length on screen, the up direction points almost at the camera: the sprite takes the original roll. */
#define ROLL_MIN_PROJECTED 0.05f

void XwaBillboardRolls_Begin(XwaBillboardRolls* rolls) {
	++rolls->frame;
}

void XwaBillboardRolls_Reset(XwaBillboardRolls* rolls) {
	if (rolls->entries)
		memset(rolls->entries, 0, sizeof rolls->entries[0] * rolls->capacity * XWA_BILLBOARD_ROLL_VIEWS);
}

void XwaBillboardRolls_Free(XwaBillboardRolls* rolls) {
	free(rolls->entries);
	memset(rolls, 0, sizeof *rolls);
}

static int rolls_grow(XwaBillboardRolls* rolls, uint32_t slots) {
	if (slots <= rolls->capacity)
		return 1;
	uint32_t n = rolls->capacity ? rolls->capacity : 256;
	while (n < slots)
		n *= 2;
	XwaBillboardRollEntry* grown = realloc(rolls->entries, sizeof *grown * n * XWA_BILLBOARD_ROLL_VIEWS);
	if (!grown)
		return 0;
	memset(grown + (size_t)rolls->capacity * XWA_BILLBOARD_ROLL_VIEWS, 0,
		   sizeof *grown * (size_t)(n - rolls->capacity) * XWA_BILLBOARD_ROLL_VIEWS);
	rolls->entries = grown, rolls->capacity = n;
	return 1;
}

/* The roll that shows the world direction `up` as the picture's up, in the view with rows `rows`; 0 when `up` points
 * almost along the view axis. */
static int roll_of(const float up[3], const float rows[9], float* roll) {
	const float x = rows[0] * up[0] + rows[1] * up[1] + rows[2] * up[2];
	const float y = rows[3] * up[0] + rows[4] * up[1] + rows[5] * up[2];
	if (x * x + y * y < ROLL_MIN_PROJECTED * ROLL_MIN_PROJECTED)
		return 0;
	*roll = atan2f(-x, -y);
	return 1;
}

/* The picture's up in the world for roll `roll` in the view with rows `rows`. */
static void up_of(float roll, const float rows[9], float up[3]) {
	const float x = -sinf(roll), y = -cosf(roll);
	for (int j = 0; j < 3; ++j)
		up[j] = rows[0 * 3 + j] * x + rows[1 * 3 + j] * y;
}

float XwaBillboardRolls_Follow(XwaBillboardRolls* rolls, uint16_t slot, uint16_t signature, uint16_t type, int view,
							   const float world_to_view[9], float classic, const float* history_world_to_view,
							   float* prev_roll, int* has_prev) {
	if (has_prev)
		*has_prev = 0;
	if (view < 0 || view >= XWA_BILLBOARD_ROLL_VIEWS || !rolls_grow(rolls, (uint32_t)slot + 1))
		return classic;
	XwaBillboardRollEntry* e        = &rolls->entries[(size_t)slot * XWA_BILLBOARD_ROLL_VIEWS + (size_t)view];
	const uint32_t         identity = ((uint32_t)signature << 16 | type) + 1u;
	if (e->identity != identity) {
		memset(e, 0, sizeof *e);
		e->identity = identity;
		e->frame    = rolls->frame;
		up_of(classic, world_to_view, e->up);
	} else if (e->frame != rolls->frame) {
		/* moved on once per frame: the frame before's up, as the camera sees it now */
		const int     consecutive = e->frame + 1 == rolls->frame;
		const float   before[3]   = { e->up[0], e->up[1], e->up[2] };
		float         roll        = classic;
		(void)roll_of(before, world_to_view, &roll);
		up_of(roll, world_to_view, e->up);
		memcpy(e->prev_up, before, sizeof e->prev_up);
		e->has_prev = (uint8_t)consecutive;
		e->frame    = rolls->frame;
	}
	float roll = classic;
	(void)roll_of(e->up, world_to_view, &roll);
	if (history_world_to_view && prev_roll && e->has_prev && roll_of(e->prev_up, history_world_to_view, prev_roll) && has_prev)
		*has_prev = 1;
	return roll;
}
