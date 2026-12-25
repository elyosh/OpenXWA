#ifndef XWA_RUNTIME_DEATH_STAR_STATE_H
#define XWA_RUNTIME_DEATH_STAR_STATE_H

#include "xwa/flight/death_star.h"
#include "xwa/flight/object/object.h"
#include "xwa/render/renderer.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The reactor values that the high-rate timing keeps between steps, also
   saved in films: the random drift and shockwave light drawn at the last
   legacy cadence, and the fractions that the drift and turns carry over. */
typedef struct XwaDeathStarReactorState {
	int32_t reactorRandomDrift[3];
	int32_t reactorRandomDriftRemainder[3];
	int32_t reactorCylinderYawRemainder;
	int32_t reactorCoreDriftSpeedRemainder;
	int32_t reactorCorePitchRemainder;
	double reactorCoreDirectedDriftRemainder[3];
	uint16_t shockwaveLightValue;
} XwaDeathStarReactorState;

extern XwaDeathStarReactorState g_xwaDeathStarReactor;

/* value * elapsedTicks / divisor. The rest of the division is kept in
 *remainder and added to the next call. */
int XwaDeathStar_ScaleWithRemainder(int value, int elapsedTicks, int divisor, int* remainder);

/* The segment sets, their segments and their rules in films. The original
   writes them as they are in memory, with 32-bit addresses. The port writes
   the same layout with zeros for the addresses. It doesn't use the addresses
   of the film when it reads: it keeps its own tables, and sets the update
   functions of the segments from the rules. */
void XwaDeathStar_WriteFilmTables(void);
void XwaDeathStar_ReadFilmTables(void);

/* The superlaser state of a region in films, in the original's layout. */
void XwaDeathStar_WriteFilmSuperlaser(const DeathStarSuperlaserRegionState* laser);
void XwaDeathStar_ReadFilmSuperlaser(DeathStarSuperlaserRegionState* laser);

/* The original launches an object from the accelerator chamber only when its yaw
   and pitch are exactly the chamber's. DeathStar_PullObjectTowardAccelChamber
   makes them equal at its end, but pitch or yaw input turns the player's craft
   a little before the next frame's test. A stick that isn't exactly at rest
   then keeps the craft stuck in the chamber. So when both angles are close to
   the chamber's, this gives the object the chamber's angles and returns 1. */
int XwaDeathStar_TakeChamberAngles(ObjectRecord* targetObj, const ObjectRecord* chamberObj);

#ifdef __cplusplus
}
#endif

#endif
