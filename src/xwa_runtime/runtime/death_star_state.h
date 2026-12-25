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

/* The segment sets and their segments in the port's films. The original
   writes the tables as they are in memory, with their addresses. The port
   writes numbers for the update functions instead, and leaves out the rule
   tables and the scripted objects. */
void XwaDeathStar_WriteFilmSegments(void);
void XwaDeathStar_ReadFilmSegments(void);

#ifdef __cplusplus
}
#endif

#endif
