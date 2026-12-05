#ifndef XWA_REMASTER_BILLBOARD_ROLL_H
#define XWA_REMASTER_BILLBOARD_ROLL_H

/* The roll of the sprites that face the camera (explosions, sparks, debris, wreck flames), kept steady from frame to
 * frame.
 *
 * The original game picks a sprite's roll each frame from the object's orientation as the camera sees it: of the
 * object's right and forward axes, the one that lies flatter in the screen, its angle on screen taken as a line. When
 * the camera turns, the axis it picks can change, and the angle wraps at vertical, so the sprite jumps by up to 90 or
 * 180 degrees. Here that rule only gives a sprite's roll the first time it's seen. After that, the sprite keeps its
 * "up" direction in the world: each frame it's projected onto the screen, so the sprite turns with the camera, as an
 * object would, and never jumps.
 *
 * A table follows the sprites by object slot and view. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define XWA_BILLBOARD_ROLL_VIEWS 8

typedef struct XwaBillboardRollEntry {
	uint32_t identity; /* the object's signature and type; 0: empty */
	uint32_t frame;    /* the table's frame it was last followed on */
	float    up[3];    /* the picture's up in the world, on that frame */
	float    prev_up[3];
	uint8_t  has_prev; /* prev_up holds the frame before's */
} XwaBillboardRollEntry;

typedef struct XwaBillboardRolls {
	XwaBillboardRollEntry* entries;
	uint32_t               capacity; /* in slots */
	uint32_t               frame;
} XwaBillboardRolls;

/* A new frame: each sprite's roll moves on once in it. */
void XwaBillboardRolls_Begin(XwaBillboardRolls* rolls);
/* Forgets every sprite: a new flight, or a jump in the game's time. */
void XwaBillboardRolls_Reset(XwaBillboardRolls* rolls);
void XwaBillboardRolls_Free(XwaBillboardRolls* rolls);

/* The roll of the sprite of object `slot` (`signature`, `type`: a new object in the slot starts again) facing view
 * `view`, whose rows `world_to_view` turn the world into the view (x right, y down, z away from the camera).
 * `classic` is the original rule's roll, used the first time. With `history_world_to_view`, *prev_roll gets the roll
 * it had on the frame before, seen with those rows, and the function sets *has_prev when there is one. Calls for the
 * same sprite in the same frame give the same roll. */
float XwaBillboardRolls_Follow(XwaBillboardRolls* rolls, uint16_t slot, uint16_t signature, uint16_t type, int view,
							   const float world_to_view[9], float classic, const float* history_world_to_view,
							   float* prev_roll, int* has_prev);

#ifdef __cplusplus
}
#endif

#endif
