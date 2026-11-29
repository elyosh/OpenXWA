#ifndef XWA_REMASTER_SIXWAY_EXPLOSIONS_H
#define XWA_REMASTER_SIXWAY_EXPLOSIONS_H

/* Six-way explosions: the explosion groups that the mod's explosions.yaml gives a six-way flipbook
 * (explosion_volumes.h), drawn as lit sprites (aeron/scene/sixway_effect.h). They have no other pictures:
 * they're drawn this way in every view.
 *
 * An explosion starts at the tick of the game's record of it (XwaFlightObject.explosion, effect_records.h).
 * One without a record, such as one alive when a film from before the records starts, is followed by its slot
 * instead: when it's first seen, its start comes from its frame counter (the game advances a six-way
 * explosion's every 64 ms, in every slot), then it plays on the game's clock, so it plays smoothly. A slot
 * holds a new explosion when its type changes, its frame counter goes back or implies another start, or it
 * wasn't seen for a while. The moment it shows is the time since it started times its group's speed; the game
 * ends it when its flipbook ends (its lifetime comes from the flipbook's duration). */

#include <stdint.h>

#include "aeron/scene/sixway_effect.h"
#include "xwa_runtime/snapshot/snapshot.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Loads the mod's six-way flipbooks the first time it's called (it needs the render device); returns how many. */
int  XwaSixwayExplosions_Load(void);
void XwaSixwayExplosions_Shutdown(void);
/* Forgets the explosions seen so far: a new flight, or a jump in the game's time. */
void XwaSixwayExplosions_Reset(void);
/* Starts a frame at the game's time `now_ticks` and the records' tick `effect_tick`
 * (XwaSnapshot.effect_tick), with the camera in `region`. Call it before anything asks for an explosion of
 * the frame: the targeting computer too. */
void XwaSixwayExplosions_Begin(int32_t now_ticks, uint32_t effect_tick, int region);

typedef struct XwaSixwayExplosion {
	const AeronSixwayEffectAsset* asset;
	/* the moment shown, in seconds from its start, as the flipbook plays */
	float time;
	/* the picture's width over the largest smoke box, which `scale` in explosions.yaml sizes */
	float picture_over_box;
	/* half the picture's width in the game's units: `scale` times the extent the game gave the explosion, over the
	 * smoke box (a Super Star Destroyer's breakup explosions get the extent of their classic sprite's largest
	 * size) */
	float half_width;
} XwaSixwayExplosion;

/* The six-way flipbook explosion `f` draws, if its group has one: 0 if not. The first call of a frame for an
 * explosion follows its slot. */
int XwaSixwayExplosions_For(const XwaFlightObject* f, XwaSixwayExplosion* out);

#ifdef __cplusplus
}
#endif

#endif
