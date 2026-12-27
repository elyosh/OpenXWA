#ifndef XWA_RUNTIME_PARTICLE_EMISSION_H
#define XWA_RUNTIME_PARTICLE_EMISSION_H

#include "xwa/render/effects.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The number of simulation ticks in one update of the original game. */
#define XWA_PARTICLE_LEGACY_UPDATE_TICKS 8

/* Emission of particles at high frame rates. The templates give
   spawnBatchCount per update of the original game (eight ticks), not per tick.
   Each effect keeps the ticks since its last emission, so that the particles
   still move on every frame, while the emission and its random numbers happen
   once per original period. `effectIndex` is the index of the effect in the
   effect pool. */
void XwaParticleEmission_Reset(int effectIndex);
/* Adds g_elapsedTicks to the ticks of the effect, and returns how many times it
   must emit now. */
int XwaParticleEmission_DuePeriods(const ParticleEffect* effect, int effectIndex);

#ifdef __cplusplus
}
#endif

#endif
