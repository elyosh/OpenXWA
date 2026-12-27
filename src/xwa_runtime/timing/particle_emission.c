#include "xwa_runtime/timing/particle_emission.h"

#include "xwa/flight/flight.h"

#include <stdint.h>

static uint16_t s_pendingTicks[PARTICLE_EFFECT_POOL_COUNT];

void XwaParticleEmission_Reset(int effectIndex) { s_pendingTicks[effectIndex] = 0; }

int XwaParticleEmission_DuePeriods(const ParticleEffect* effect, int effectIndex) {
	uint16_t pendingBefore;
	uint32_t pendingTotal;
	int elapsedTicks;
	int firstBoundaryAge;
	int duePeriods;
	int batchPeriods;

	pendingBefore = s_pendingTicks[effectIndex];
	elapsedTicks = (int)(uint16_t)g_elapsedTicks;
	pendingTotal = (uint32_t)pendingBefore + (uint32_t)elapsedTicks;
	duePeriods = (int)(pendingTotal / XWA_PARTICLE_LEGACY_UPDATE_TICKS);
	s_pendingTicks[effectIndex] = (uint16_t)(pendingTotal % XWA_PARTICLE_LEGACY_UPDATE_TICKS);

	batchPeriods = 0;
	firstBoundaryAge =
		effect->ageTicks - elapsedTicks + (XWA_PARTICLE_LEGACY_UPDATE_TICKS - (int)pendingBefore);
	for (int period = 0; period < duePeriods; ++period) {
		int boundaryAge = firstBoundaryAge + period * XWA_PARTICLE_LEGACY_UPDATE_TICKS;
		if (effect->emitUntilTicks != -1 && boundaryAge >= effect->emitUntilTicks) {
			break;
		}
		++batchPeriods;
	}
	return batchPeriods;
}
