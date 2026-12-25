#ifndef XWA_RUNTIME_DEATH_STAR_STATE_H
#define XWA_RUNTIME_DEATH_STAR_STATE_H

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

#ifdef __cplusplus
}
#endif

#endif
