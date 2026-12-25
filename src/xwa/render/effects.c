#include "xwa/render/effects.h"

#include "xwa/flight/fediskio.h"
#include "xwa/flight/flight.h"
#include "xwa/render/renderer_internal.h"
#include "xwa/util/time.h"
#include "xwa_runtime/compat/win32_api.h"
#include "xwa_runtime/runtime/wide_arithmetic.h"
#ifdef XWA_MODERN
#include "xwa_runtime/timing/modern_flight_timing.h"
#endif

/*
 * Transient visual-effects translation unit (original 0x4C6020-0x4CC8BC).
 *
 * Consolidates particles, object trails, render batches, and engine-glow
 * knockout marks. The render batches, object-trail emitters/points, and
 * engine-glow knockout marks share a dynamic "DATAPOOL" arena: each allocated
 * block is registered into g_renderBatchBlocks and freed en-masse by
 * RenderBatch_FreeDataPools.
 *
 * Particles use static pre-allocated record/effect pools (BSS arrays).
 */

enum {
	PARTICLE_POOL100_BLOCK_COUNT = 50,
	PARTICLE_POOL100_RECORDS_PER_BLOCK = 100,
	PARTICLE_POOL50_BLOCK_COUNT = 15,
	PARTICLE_POOL50_RECORDS_PER_BLOCK = 50,
	PARTICLE_POOL25_BLOCK_COUNT = 30,
	PARTICLE_POOL25_RECORDS_PER_BLOCK = 25,
	PARTICLE_EFFECT_POOL_COUNT = 36,
	PARTICLE_EFFECT_TEMPLATE_COUNT = 13,
	PARTICLE_LEGACY_UPDATE_TICKS = 8,
};

enum {
	RENDER_BATCH_BLOCK_CAPACITY = 3,
};

enum {
	OBJECT_TRAIL_POINT_BLOCK_CAPACITY = 5,
	OBJECT_TRAIL_EMITTER_BLOCK_CAPACITY = 5,
	OBJECT_TRAIL_RENDER_FLAGS_NEAREST = 0x8e12,
	OBJECT_TRAIL_RENDER_FLAGS_BILINEAR = 0x8f92,
};

enum {
	ENGINE_GLOW_KNOCKOUT_BLOCK_CAPACITY = 5,
};

/* Private DATAPOOL block-node: tracks one arena allocation for en-masse free. */
typedef struct RenderBatchPoolBlock {
	void* allocation;
	struct RenderBatchPoolBlock* next;
} RenderBatchPoolBlock;

/* ----- Particle pools and globals ----- */

// GLOBAL: XWA 0x97B860
static ParticleRecord g_particleRecordPool100[PARTICLE_POOL100_BLOCK_COUNT]
											 [PARTICLE_POOL100_RECORDS_PER_BLOCK];
// GLOBAL: XWA 0x96C0A0
static ParticleRecord g_particleRecordPool50[PARTICLE_POOL50_BLOCK_COUNT][PARTICLE_POOL50_RECORDS_PER_BLOCK];
// GLOBAL: XWA 0x973C40
static ParticleRecord g_particleRecordPool25[PARTICLE_POOL25_BLOCK_COUNT][PARTICLE_POOL25_RECORDS_PER_BLOCK];
#ifdef XWA_MODERN
typedef struct ParticleModernPoint {
	int32_t base[3];
	float offset[3];
	uint8_t valid;
} ParticleModernPoint;

typedef struct ParticleModernState {
	uint32_t snapshotId;
	ParticleModernPoint point;
	uint16_t pendingEmissionTicks;
} ParticleModernState;

#define PARTICLE_MODERN_POINT_REBASE 1024.0f

static ParticleModernState g_particleRecordModern100[PARTICLE_POOL100_BLOCK_COUNT]
													[PARTICLE_POOL100_RECORDS_PER_BLOCK];
static ParticleModernState g_particleRecordModern50[PARTICLE_POOL50_BLOCK_COUNT]
												   [PARTICLE_POOL50_RECORDS_PER_BLOCK];
static ParticleModernState g_particleRecordModern25[PARTICLE_POOL25_BLOCK_COUNT]
												   [PARTICLE_POOL25_RECORDS_PER_BLOCK];
#endif
// GLOBAL: XWA 0x9AECC0
static ParticleAuxBlockRef g_particleAuxBlockPool100[PARTICLE_POOL100_BLOCK_COUNT];
// GLOBAL: XWA 0x973BC0
static ParticleAuxBlockRef g_particleAuxBlockPool50[PARTICLE_POOL50_BLOCK_COUNT];
// GLOBAL: XWA 0x97B760
static ParticleAuxBlockRef g_particleAuxBlockPool25[PARTICLE_POOL25_BLOCK_COUNT];
// GLOBAL: XWA 0x74A290
static ParticleEffect g_particleEffectPool[PARTICLE_EFFECT_POOL_COUNT];
#ifdef XWA_MODERN
static ParticleModernState g_particleEffectModern[PARTICLE_EFFECT_POOL_COUNT];
static uint32_t g_particleSnapshotNextId;

static uint32_t Particle_NextSnapshotId(void) {
	if (++g_particleSnapshotNextId == 0) {
		++g_particleSnapshotNextId;
	}
	return g_particleSnapshotNextId;
}

static ParticleModernState* Particle_ModernRecordState(const ParticleRecord* particle) {
	const uintptr_t address = (uintptr_t)particle;
	const uintptr_t base100 = (uintptr_t)&g_particleRecordPool100[0][0];
	const uintptr_t base50 = (uintptr_t)&g_particleRecordPool50[0][0];
	const uintptr_t base25 = (uintptr_t)&g_particleRecordPool25[0][0];
	if (address >= base100 && address < base100 + sizeof g_particleRecordPool100) {
		const uintptr_t offset = address - base100;
		return offset % sizeof(ParticleRecord) == 0
				   ? &g_particleRecordModern100[0][0] + offset / sizeof(ParticleRecord)
				   : NULL;
	}
	if (address >= base50 && address < base50 + sizeof g_particleRecordPool50) {
		const uintptr_t offset = address - base50;
		return offset % sizeof(ParticleRecord) == 0
				   ? &g_particleRecordModern50[0][0] + offset / sizeof(ParticleRecord)
				   : NULL;
	}
	if (address >= base25 && address < base25 + sizeof g_particleRecordPool25) {
		const uintptr_t offset = address - base25;
		return offset % sizeof(ParticleRecord) == 0
				   ? &g_particleRecordModern25[0][0] + offset / sizeof(ParticleRecord)
				   : NULL;
	}
	return NULL;
}

static ParticleModernState* Particle_ModernEffectState(const ParticleEffect* effect) {
	const uintptr_t address = (uintptr_t)effect;
	const uintptr_t base = (uintptr_t)g_particleEffectPool;
	if (address < base || address >= base + sizeof g_particleEffectPool ||
		(address - base) % sizeof(ParticleEffect) != 0) {
		return NULL;
	}
	return &g_particleEffectModern[(address - base) / sizeof(ParticleEffect)];
}

static void Particle_ModernNormalizePoint(ParticleModernPoint* point) {
	for (int i = 0; i < 3; i++) {
		if (point->offset[i] > PARTICLE_MODERN_POINT_REBASE ||
			point->offset[i] < -PARTICLE_MODERN_POINT_REBASE) {
			const int64_t shift = (int64_t)point->offset[i];
			const int64_t base = (int64_t)point->base[i] + shift;
			if (base >= INT32_MIN && base <= INT32_MAX) {
				point->base[i] = (int32_t)base;
				point->offset[i] -= (float)shift;
			}
		}
	}
}

static void Particle_ModernSetPoint(ParticleModernPoint* point, const int32_t base[3],
									const float offset[3]) {
	for (int i = 0; i < 3; i++) {
		point->base[i] = base[i];
		point->offset[i] = offset[i];
	}
	point->valid = 1;
	Particle_ModernNormalizePoint(point);
}

static void Particle_ModernSetFloatPoint(ParticleModernPoint* point, float x, float y, float z) {
	const float values[3] = { x, y, z };
	for (int i = 0; i < 3; i++) {
		const double value = (double)values[i];
		if (value >= (double)INT32_MIN && value <= (double)INT32_MAX) {
			const int64_t whole = (int64_t)value;
			point->base[i] = (int32_t)whole;
			point->offset[i] = (float)(value - (double)whole);
		} else {
			point->base[i] = 0;
			point->offset[i] = values[i];
		}
	}
	point->valid = 1;
}

static void Particle_ModernAddPoint(ParticleModernPoint* point, const float delta[3]) {
	if (!point->valid)
		return;
	for (int i = 0; i < 3; i++)
		point->offset[i] += delta[i];
	Particle_ModernNormalizePoint(point);
}

static void Particle_ModernAdvanceRecord(ParticleRecord* particle, float scale) {
	ParticleModernState* state = Particle_ModernRecordState(particle);
	if (!state || !state->point.valid)
		return;
	const float delta[3] = { scale * particle->vel.x, scale * particle->vel.y, scale * particle->vel.z };
	Particle_ModernAddPoint(&state->point, delta);
}

static void Particle_ModernSetSpawnPoint(ParticleRecord* particle, const ParticleEffect* effect,
										 const float spawnOffset[3]) {
	ParticleModernState* particleState = Particle_ModernRecordState(particle);
	ParticleModernState* effectState = Particle_ModernEffectState(effect);
	if (!particleState)
		return;
	if (effectState && effectState->point.valid) {
		Particle_ModernSetPoint(&particleState->point, effectState->point.base, effectState->point.offset);
		Particle_ModernAddPoint(&particleState->point, spawnOffset);
	} else {
		Particle_ModernSetFloatPoint(&particleState->point, particle->world.x, particle->world.y,
									 particle->world.z);
	}
}
#endif
// GLOBAL: XWA 0x749B30
ParticleEffectTemplate g_particleEffectTemplates[PARTICLE_EFFECT_TEMPLATE_COUNT];
// GLOBAL: XWA 0x74A288
ParticleEffect* g_worldParticleEffects;
// GLOBAL: XWA 0x74A28C
float g_particleDeltaScale;
// GLOBAL: XWA 0x74C214
ParticleEffect* g_particleEffectFreeList;
// GLOBAL: XWA 0x74C218
int g_particleEffectActiveCount;
// GLOBAL: XWA 0x74C24C
int g_particleRecordAllocAttemptCount;
// GLOBAL: XWA 0x97B850
ParticleAuxBlockRef* g_particleAuxBlockFreeList100;
// GLOBAL: XWA 0x96C080
ParticleAuxBlockRef* g_particleAuxBlockFreeList50;
// GLOBAL: XWA 0x97B74C
ParticleAuxBlockRef* g_particleAuxBlockFreeList25;

/* ----- Render-batch DATAPOOL globals ----- */

// GLOBAL: XWA 0x74C210
RenderBatch* g_renderBatchFreeList;
// GLOBAL: XWA 0x74C240
int g_renderBatchPoolSize;
// GLOBAL: XWA 0x74C244
int g_renderBatchInUse;
// GLOBAL: XWA 0x74C248
RenderBatchPoolBlock* g_renderBatchBlocks;

/* ----- Engine-glow knockout-mark DATAPOOL globals ----- */

// GLOBAL: XWA 0x74C21C
EngineGlowKnockoutMark* g_engineGlowKnockoutFreeList;
// GLOBAL: XWA 0x74C224
int g_engineGlowKnockoutActiveCount;
// GLOBAL: XWA 0x74C220
int g_engineGlowKnockoutPoolCapacity;

/* ----- Object-trail DATAPOOL globals ----- */

// GLOBAL: XWA 0x74C228
ObjectTrailEmitter* g_objectTrailFreeEmitters;
// GLOBAL: XWA 0x74C234
ObjectTrailPoint* g_objectTrailFreePoints;
// GLOBAL: XWA 0x74C23C
int g_objectTrailActivePointCount;
// GLOBAL: XWA 0x74C230
int g_objectTrailActiveEmitterCount;
// GLOBAL: XWA 0x74C238
int g_objectTrailPointPoolCount;
// GLOBAL: XWA 0x74C22C
int g_objectTrailEmitterPoolCount;

// FUNCTION: XWA 0x4C74D0
extern __inline float Particle_RandUnitFloat(void) { return (uint16_t)GameRand2() * 0.00001525902f; }

// FUNCTION: XWA 0x4C74A0
extern __inline float Particle_RandSignedUnitFloat(void) {
	return ((uint16_t)GameRand2() * 0.00001525902f) * 2 - 1;
}

/* The original has no separate function for this: the same code is in all 13 Particle_InitEffectType
 * functions. */
static __inline void Particle_InitEffectColorRamp(ParticleEffect* effect) {
	if (!effect->def->randomizeColorEndpoints) {
		effect->colorStartA =
			effect->def->colorRandomA * Particle_RandSignedUnitFloat() + effect->def->colorStartA;
		effect->colorStartR =
			effect->def->colorRandomR * Particle_RandSignedUnitFloat() + effect->def->colorStartR;
		effect->colorStartG =
			effect->def->colorRandomG * Particle_RandSignedUnitFloat() + effect->def->colorStartG;
		effect->colorStartB =
			effect->def->colorRandomB * Particle_RandSignedUnitFloat() + effect->def->colorStartB;
		effect->colorDeltaA = (effect->def->colorEndA - effect->colorStartA) * effect->def->colorDeltaScale;
		effect->colorDeltaR = (effect->def->colorEndR - effect->colorStartR) * effect->def->colorDeltaScale;
		effect->colorDeltaG = (effect->def->colorEndG - effect->colorStartG) * effect->def->colorDeltaScale;
		effect->colorDeltaB = (effect->def->colorEndB - effect->colorStartB) * effect->def->colorDeltaScale;
	} else {
		float endA;
		float endR;
		float endG;
		float endB;

		endA = effect->def->colorRandomA * Particle_RandSignedUnitFloat() + effect->def->colorEndA;
		endR = effect->def->colorRandomR * Particle_RandSignedUnitFloat() + effect->def->colorEndR;
		endG = effect->def->colorRandomG * Particle_RandSignedUnitFloat() + effect->def->colorEndG;
		endB = effect->def->colorRandomB * Particle_RandSignedUnitFloat() + effect->def->colorEndB;

		effect->colorStartA = effect->def->colorStartA;
		effect->colorStartR = effect->def->colorStartR;
		effect->colorStartG = effect->def->colorStartG;
		effect->colorStartB = effect->def->colorStartB;
		effect->colorDeltaA = (endA - effect->colorStartA) * effect->def->colorDeltaScale;
		effect->colorDeltaR = (endR - effect->colorStartR) * effect->def->colorDeltaScale;
		effect->colorDeltaG = (endG - effect->colorStartG) * effect->def->colorDeltaScale;
		effect->colorDeltaB = (endB - effect->colorStartB) * effect->def->colorDeltaScale;
	}
}

// FUNCTION: XWA 0x4C6030
void Particle_InitEffectTemplates(void) {
	uint16_t textureObjectType;

	g_worldParticleEffects = NULL;
	Particle_ResetPools();

	g_particleEffectTemplates[3].velocityAttractionScale = 1.0f;
	g_particleEffectTemplates[3].velocityDamping = 0.012f;
	g_particleEffectTemplates[3].colorDeltaScale = 0.004237288f;
	g_particleEffectTemplates[3].speedBase = 30.0f;
	g_particleEffectTemplates[3].speedRandom = 15.0f;
	g_particleEffectTemplates[3].colorStartA = 1.0f;
	g_particleEffectTemplates[3].colorStartR = 1.0f;
	g_particleEffectTemplates[3].colorStartG = 1.0f;
	g_particleEffectTemplates[3].colorStartB = 1.0f;
	g_particleEffectTemplates[3].colorEndA = 0.5f;
	g_particleEffectTemplates[3].colorEndR = 1.0f;
	g_particleEffectTemplates[3].colorEndG = 1.0f;
	g_particleEffectTemplates[3].colorEndB = 1.0f;
	g_particleEffectTemplates[3].colorRandomA = 0.0f;
	g_particleEffectTemplates[3].colorRandomR = 0.0f;
	g_particleEffectTemplates[3].colorRandomG = 0.0f;
	g_particleEffectTemplates[3].colorRandomB = 0.0f;
	g_particleEffectTemplates[3].particleSizeBase = 0.95f;
	g_particleEffectTemplates[3].field00 = 1.0f;
	g_particleEffectTemplates[3].particleSizeGrowth = 0.0f;
	g_particleEffectTemplates[3].particleLifetimeTicks = 236;
	g_particleEffectTemplates[3].initialAgeRandomTicks = 39;
	g_particleEffectTemplates[3].particleSizeRandom = 0.3f;
	g_particleEffectTemplates[3].randomizeColorEndpoints = 0;
	g_particleEffectTemplates[3].textureObjectType = 233;
	FeDiskIo_SelectTextureFrame(233, 2, 256);
	g_particleEffectTemplates[3].billboardScale = (uint16_t)(int)(g_projScaleDiv512 * 512.0f);
	g_particleEffectTemplates[3].staticTexLevel = g_objectTypes[233].curTexLevel;
	g_particleEffectTemplates[3].field64TexLevel = g_objectTypes[233].curTexLevel;
	g_particleEffectTemplates[3].renderFlags = 36370;
	if (g_bilinearEnabled != 0) {
		g_particleEffectTemplates[3].renderFlags = 36754;
	}

	g_particleEffectTemplates[10].velocityAttractionScale = 1.0f;
	g_particleEffectTemplates[10].velocityDamping = 0.04f;
	g_particleEffectTemplates[10].colorDeltaScale = 0.012820513f;
	g_particleEffectTemplates[10].speedBase = 25.0f;
	g_particleEffectTemplates[10].speedRandom = 7.0f;
	g_particleEffectTemplates[10].colorStartA = 1.0f;
	g_particleEffectTemplates[10].colorStartR = 1.0f;
	g_particleEffectTemplates[10].colorStartG = 1.0f;
	g_particleEffectTemplates[10].colorStartB = 1.0f;
	g_particleEffectTemplates[10].particleSizeBase = 1.05f;
	g_particleEffectTemplates[10].colorEndA = 0.0f;
	g_particleEffectTemplates[10].colorEndR = 1.0f;
	g_particleEffectTemplates[10].colorEndG = 1.0f;
	g_particleEffectTemplates[10].colorEndB = 1.0f;
	g_particleEffectTemplates[10].colorRandomA = 0.0f;
	g_particleEffectTemplates[10].colorRandomR = 0.0f;
	g_particleEffectTemplates[10].colorRandomG = 0.0f;
	g_particleEffectTemplates[10].colorRandomB = 0.0f;
	g_particleEffectTemplates[10].field00 = 1.0f;
	g_particleEffectTemplates[10].particleSizeGrowth = 0.0038135592f;
	g_particleEffectTemplates[10].particleLifetimeTicks = 78;
	g_particleEffectTemplates[10].initialAgeRandomTicks = 0;
	g_particleEffectTemplates[10].particleSizeRandom = 0.0f;
	g_particleEffectTemplates[10].randomizeColorEndpoints = 0;
	g_particleEffectTemplates[10].textureObjectType = 275;
	FeDiskIo_SelectTextureFrame(275, 1, 256);
	g_particleEffectTemplates[10].billboardScale = (uint16_t)(int)(g_projScaleDiv512 * 1024.0f);
	g_particleEffectTemplates[10].staticTexLevel = g_objectTypes[275].curTexLevel;
	g_particleEffectTemplates[10].field64TexLevel = g_objectTypes[275].curTexLevel;
	g_particleEffectTemplates[10].renderFlags = 36370;
	if (g_bilinearEnabled != 0) {
		g_particleEffectTemplates[10].renderFlags = 36754;
	}

	g_particleEffectTemplates[11].velocityAttractionScale = 1.0f;
	g_particleEffectTemplates[11].velocityDamping = 0.04f;
	g_particleEffectTemplates[11].colorDeltaScale = 0.006369427f;
	g_particleEffectTemplates[11].speedBase = 40.0f;
	g_particleEffectTemplates[11].speedRandom = 5.0f;
	g_particleEffectTemplates[11].colorStartA = 0.75f;
	g_particleEffectTemplates[11].colorStartR = 0.75f;
	g_particleEffectTemplates[11].colorStartG = 0.75f;
	g_particleEffectTemplates[11].colorStartB = 0.75f;
	g_particleEffectTemplates[11].particleSizeBase = 0.2f;
	g_particleEffectTemplates[11].colorEndA = 0.2f;
	g_particleEffectTemplates[11].colorEndR = 0.2f;
	g_particleEffectTemplates[11].colorEndG = 0.2f;
	g_particleEffectTemplates[11].colorEndB = 0.2f;
	g_particleEffectTemplates[11].colorRandomA = 0.0f;
	g_particleEffectTemplates[11].colorRandomR = 0.25f;
	g_particleEffectTemplates[11].colorRandomG = 0.25f;
	g_particleEffectTemplates[11].colorRandomB = 0.25f;
	g_particleEffectTemplates[11].field00 = 1.0f;
	g_particleEffectTemplates[11].particleSizeRandom = 0.0f;
	g_particleEffectTemplates[11].particleLifetimeTicks = 157;
	g_particleEffectTemplates[11].initialAgeRandomTicks = 0;
	g_particleEffectTemplates[11].particleSizeGrowth = 0.0006355932f;
	g_particleEffectTemplates[11].randomizeColorEndpoints = 0;
	g_particleEffectTemplates[11].textureObjectType = 277;
	FeDiskIo_SelectTextureFrame(277, 1, 256);
	g_particleEffectTemplates[11].billboardScale = (uint16_t)(int)(g_projScaleDiv512 * 1664.0f);
	g_particleEffectTemplates[11].staticTexLevel = g_objectTypes[277].curTexLevel;
	g_particleEffectTemplates[11].field64TexLevel = g_objectTypes[277].curTexLevel;
	g_particleEffectTemplates[11].renderFlags = 36368;
	if (g_bilinearEnabled != 0) {
		g_particleEffectTemplates[11].renderFlags = 36752;
	}

	g_particleEffectTemplates[2].velocityAttractionScale = 1.0f;
	g_particleEffectTemplates[2].velocityDamping = 0.04f;
	g_particleEffectTemplates[2].colorDeltaScale = 0.0025445293f;
	g_particleEffectTemplates[2].speedBase = 0.5f;
	g_particleEffectTemplates[2].speedRandom = 0.03f;
	g_particleEffectTemplates[2].colorStartA = 1.0f;
	g_particleEffectTemplates[2].colorStartR = 0.8f;
	g_particleEffectTemplates[2].colorStartG = 0.8f;
	g_particleEffectTemplates[2].colorStartB = 0.8f;
	g_particleEffectTemplates[2].particleSizeBase = 0.001f;
	g_particleEffectTemplates[2].colorEndA = 0.0f;
	g_particleEffectTemplates[2].colorEndR = 0.0f;
	g_particleEffectTemplates[2].colorEndG = 0.0f;
	g_particleEffectTemplates[2].colorEndB = 0.0f;
	g_particleEffectTemplates[2].colorRandomA = 0.0f;
	g_particleEffectTemplates[2].colorRandomR = 0.2f;
	g_particleEffectTemplates[2].colorRandomG = 0.2f;
	g_particleEffectTemplates[2].colorRandomB = 0.2f;
	g_particleEffectTemplates[2].particleSizeRandom = 0.0f;
	g_particleEffectTemplates[2].field00 = 1.0f;
	g_particleEffectTemplates[2].particleLifetimeTicks = 393;
	g_particleEffectTemplates[2].particleSizeGrowth = 0.0000025423728f;
	g_particleEffectTemplates[2].initialAgeRandomTicks = 275;
	g_particleEffectTemplates[2].randomizeColorEndpoints = 0;
	g_particleEffectTemplates[2].textureObjectType = 277;
	FeDiskIo_SelectTextureFrame(277, 1, 256);
	g_particleEffectTemplates[2].billboardScale = (uint16_t)(int)(g_projScaleDiv512 * 1664.0f);
	g_particleEffectTemplates[2].staticTexLevel = g_objectTypes[277].curTexLevel;
	g_particleEffectTemplates[2].field64TexLevel = g_objectTypes[277].curTexLevel;
	g_particleEffectTemplates[2].renderFlags = 36368;
	if (g_bilinearEnabled != 0) {
		g_particleEffectTemplates[2].renderFlags = 36752;
	}

	g_particleEffectTemplates[0].velocityAttractionScale = 1.0f;
	g_particleEffectTemplates[0].velocityDamping = 0.005f;
	g_particleEffectTemplates[0].colorDeltaScale = 0.0014124294f;
	g_particleEffectTemplates[0].speedBase = 0.85f;
	g_particleEffectTemplates[0].speedRandom = 0.15f;
	g_particleEffectTemplates[0].colorStartA = 1.0f;
	g_particleEffectTemplates[0].colorStartR = 1.0f;
	g_particleEffectTemplates[0].colorStartG = 1.0f;
	g_particleEffectTemplates[0].colorStartB = 1.0f;
	g_particleEffectTemplates[0].particleSizeBase = 0.005f;
	g_particleEffectTemplates[0].colorEndA = 1.0f;
	g_particleEffectTemplates[0].colorEndR = 1.0f;
	g_particleEffectTemplates[0].colorEndG = 1.0f;
	g_particleEffectTemplates[0].colorEndB = 1.0f;
	g_particleEffectTemplates[0].colorRandomA = 0.0f;
	g_particleEffectTemplates[0].colorRandomR = 0.0f;
	g_particleEffectTemplates[0].colorRandomG = 0.0f;
	g_particleEffectTemplates[0].field00 = 1.0f;
	g_particleEffectTemplates[0].colorRandomB = 0.0f;
	g_particleEffectTemplates[0].particleLifetimeTicks = 708;
	g_particleEffectTemplates[0].initialAgeRandomTicks = 236;
	g_particleEffectTemplates[0].particleSizeGrowth = 0.0f;
	g_particleEffectTemplates[0].randomizeColorEndpoints = 0;
	g_particleEffectTemplates[0].textureObjectType = 547;
	FeDiskIo_SelectTextureFrame(547, 0, 256);
	g_particleEffectTemplates[0].billboardScale = (uint16_t)(int)(g_projScaleDiv512 * 512.0f);
	g_particleEffectTemplates[0].staticTexLevel = g_objectTypes[547].curTexLevel;
	g_particleEffectTemplates[0].field64TexLevel = g_objectTypes[547].curTexLevel;
	g_particleEffectTemplates[0].renderFlags = 36370;
	if (g_bilinearEnabled != 0) {
		g_particleEffectTemplates[0].renderFlags = 36754;
	}

	g_particleEffectTemplates[1].field00 = 1.0f;
	g_particleEffectTemplates[1].velocityAttractionScale = 1.0f;
	g_particleEffectTemplates[1].velocityDamping = 0.0f;
	g_particleEffectTemplates[1].particleLifetimeTicks = 157;
	g_particleEffectTemplates[1].initialAgeRandomTicks = 0;
	g_particleEffectTemplates[1].colorDeltaScale = 0.006369427f;
	g_particleEffectTemplates[1].speedBase = 30.0f;
	g_particleEffectTemplates[1].speedRandom = 20.0f;
	g_particleEffectTemplates[1].colorStartA = 0.8f;
	g_particleEffectTemplates[1].colorStartR = 0.9f;
	g_particleEffectTemplates[1].colorStartG = 0.6f;
	g_particleEffectTemplates[1].colorStartB = 0.2f;
	g_particleEffectTemplates[1].particleSizeBase = 0.085f;
	g_particleEffectTemplates[1].colorEndA = 0.0f;
	g_particleEffectTemplates[1].colorEndR = 0.2f;
	g_particleEffectTemplates[1].colorEndG = 0.2f;
	g_particleEffectTemplates[1].colorEndB = 0.2f;
	g_particleEffectTemplates[1].colorRandomA = 0.15f;
	g_particleEffectTemplates[1].colorRandomR = 0.1f;
	g_particleEffectTemplates[1].colorRandomG = 0.25f;
	g_particleEffectTemplates[1].colorRandomB = 0.15f;
	g_particleEffectTemplates[1].particleSizeGrowth = 0.0005084746f;
	g_particleEffectTemplates[1].particleSizeRandom = 0.0f;
	g_particleEffectTemplates[1].randomizeColorEndpoints = 0;
	g_particleEffectTemplates[1].billboardScale = (uint16_t)(int)(g_projScaleDiv512 * 512.0f);
	g_particleEffectTemplates[1].textureObjectType = 237;
	FeDiskIo_SelectTextureFrame(237, 1, 256);
	g_particleEffectTemplates[1].staticTexLevel = g_objectTypes[237].curTexLevel;
	g_particleEffectTemplates[1].field64TexLevel = g_objectTypes[237].curTexLevel;
	g_particleEffectTemplates[1].renderFlags = 36370;
	if (g_bilinearEnabled != 0) {
		g_particleEffectTemplates[1].renderFlags = 36754;
	}
	g_particleEffectTemplates[1].field70 = -0.1f;
	g_particleEffectTemplates[1].field74 = -0.2f;
	g_particleEffectTemplates[1].field78 = -0.3f;
	g_particleEffectTemplates[1].field7C = -0.02f;

	g_particleEffectTemplates[5].field00 = 1.0f;
	g_particleEffectTemplates[5].velocityAttractionScale = 1.0f;
	g_particleEffectTemplates[5].velocityDamping = 0.3f;
	g_particleEffectTemplates[5].colorDeltaScale = 0.0025445293f;
	g_particleEffectTemplates[5].speedBase = 80.0f;
	g_particleEffectTemplates[5].speedRandom = 40.0f;
	g_particleEffectTemplates[5].colorStartA = 1.0f;
	g_particleEffectTemplates[5].colorStartR = 1.0f;
	g_particleEffectTemplates[5].colorStartG = 1.0f;
	g_particleEffectTemplates[5].colorStartB = 1.0f;
	g_particleEffectTemplates[5].particleSizeBase = 1.4f;
	g_particleEffectTemplates[5].particleSizeRandom = 0.6f;
	g_particleEffectTemplates[5].colorEndA = 1.0f;
	g_particleEffectTemplates[5].colorEndR = 1.0f;
	g_particleEffectTemplates[5].colorEndG = 1.0f;
	g_particleEffectTemplates[5].colorEndB = 1.0f;
	g_particleEffectTemplates[5].colorRandomA = 0.0f;
	g_particleEffectTemplates[5].colorRandomR = 0.0f;
	g_particleEffectTemplates[5].colorRandomG = 0.0f;
	g_particleEffectTemplates[5].particleLifetimeTicks = 393;
	g_particleEffectTemplates[5].colorRandomB = 0.0f;
	g_particleEffectTemplates[5].particleSizeGrowth = 0.0f;
	g_particleEffectTemplates[5].initialAgeRandomTicks = 39;
	g_particleEffectTemplates[5].randomizeColorEndpoints = 0;
	g_particleEffectTemplates[5].billboardScale = (uint16_t)(int)(g_projScaleDiv512 * 512.0f);
	g_particleEffectTemplates[5].textureObjectType = 544;
	FeDiskIo_SelectTextureFrame(544, 1, 256);
	g_particleEffectTemplates[5].staticTexLevel = g_objectTypes[544].curTexLevel;
	g_particleEffectTemplates[5].field64TexLevel = g_objectTypes[544].curTexLevel;
	g_particleEffectTemplates[5].renderFlags = 36370;
	if (g_bilinearEnabled != 0) {
		g_particleEffectTemplates[5].renderFlags = 36754;
	}

	g_particleEffectTemplates[9].velocityAttractionScale = 1.0f;
	g_particleEffectTemplates[9].velocityDamping = 0.02f;
	g_particleEffectTemplates[9].colorDeltaScale = 0.012820513f;
	g_particleEffectTemplates[9].speedBase = 12.5f;
	g_particleEffectTemplates[9].speedRandom = 3.5f;
	g_particleEffectTemplates[9].colorStartA = 1.0f;
	g_particleEffectTemplates[9].colorStartR = 1.0f;
	g_particleEffectTemplates[9].colorStartG = 1.0f;
	g_particleEffectTemplates[9].colorStartB = 1.0f;
	g_particleEffectTemplates[9].particleSizeBase = 4.5f;
	g_particleEffectTemplates[9].colorEndA = 0.0f;
	g_particleEffectTemplates[9].colorEndR = 0.75f;
	g_particleEffectTemplates[9].colorEndG = 0.75f;
	g_particleEffectTemplates[9].colorEndB = 0.75f;
	g_particleEffectTemplates[9].colorRandomA = 0.0f;
	g_particleEffectTemplates[9].colorRandomR = 0.0f;
	g_particleEffectTemplates[9].colorRandomG = 0.0f;
	g_particleEffectTemplates[9].colorRandomB = 0.0f;
	g_particleEffectTemplates[9].particleSizeGrowth = -0.03177966f;
	g_particleEffectTemplates[9].field00 = 1.0f;
	g_particleEffectTemplates[9].particleSizeRandom = 0.0f;
	g_particleEffectTemplates[9].particleLifetimeTicks = 78;
	g_particleEffectTemplates[9].initialAgeRandomTicks = 15;
	g_particleEffectTemplates[9].randomizeColorEndpoints = 0;
	g_particleEffectTemplates[9].textureObjectType = 275;
	FeDiskIo_SelectTextureFrame(275, 1, 256);
	g_particleEffectTemplates[9].billboardScale = (uint16_t)(int)(g_projScaleDiv512 * 512.0f);
	g_particleEffectTemplates[9].staticTexLevel = g_objectTypes[275].curTexLevel;
	g_particleEffectTemplates[9].field64TexLevel = g_objectTypes[275].curTexLevel;
	g_particleEffectTemplates[9].renderFlags = 36370;
	if (g_bilinearEnabled != 0) {
		g_particleEffectTemplates[9].renderFlags = 36754;
	}

	g_particleEffectTemplates[4].velocityAttractionScale = 1.0f;
	g_particleEffectTemplates[4].velocityDamping = 0.0025f;
	g_particleEffectTemplates[4].colorDeltaScale = 0.0015898251f;
	g_particleEffectTemplates[4].speedBase = 40.0f;
	g_particleEffectTemplates[4].speedRandom = 20.0f;
	g_particleEffectTemplates[4].colorStartA = 1.0f;
	g_particleEffectTemplates[4].colorStartR = 1.0f;
	g_particleEffectTemplates[4].colorStartG = 0.7f;
	g_particleEffectTemplates[4].colorStartB = 0.0f;
	g_particleEffectTemplates[4].colorEndA = 0.8f;
	g_particleEffectTemplates[4].colorEndR = 0.0f;
	g_particleEffectTemplates[4].colorEndG = 0.0f;
	g_particleEffectTemplates[4].colorEndB = 0.0f;
	g_particleEffectTemplates[4].colorRandomA = 0.0f;
	g_particleEffectTemplates[4].colorRandomR = 0.0f;
	g_particleEffectTemplates[4].colorRandomG = 0.0f;
	g_particleEffectTemplates[4].colorRandomB = 0.0f;
	g_particleEffectTemplates[4].particleSizeBase = 0.075f;
	g_particleEffectTemplates[4].field00 = 1.0f;
	g_particleEffectTemplates[4].particleSizeGrowth = 0.0f;
	g_particleEffectTemplates[4].particleLifetimeTicks = 629;
	g_particleEffectTemplates[4].initialAgeRandomTicks = 157;
	g_particleEffectTemplates[4].particleSizeRandom = 0.0f;
	g_particleEffectTemplates[4].randomizeColorEndpoints = 0;
	g_particleEffectTemplates[4].textureObjectType = 267;
	FeDiskIo_SelectTextureFrame(267, 5, 256);
	g_particleEffectTemplates[4].billboardScale = (uint16_t)(int)(g_projScaleDiv512 * 2560.0f);
	g_particleEffectTemplates[4].staticTexLevel = g_objectTypes[267].curTexLevel;
	g_particleEffectTemplates[4].field64TexLevel = g_objectTypes[267].curTexLevel;
	g_particleEffectTemplates[4].renderFlags = 36370;
	if (g_bilinearEnabled != 0) {
		g_particleEffectTemplates[4].renderFlags = 36754;
	}

	g_particleEffectTemplates[7].velocityAttractionScale = 1.0f;
	g_particleEffectTemplates[7].velocityDamping = 0.02f;
	g_particleEffectTemplates[7].colorDeltaScale = 0.012820513f;
	g_particleEffectTemplates[7].speedBase = 12.5f;
	g_particleEffectTemplates[7].speedRandom = 3.5f;
	g_particleEffectTemplates[7].colorStartA = 1.0f;
	g_particleEffectTemplates[7].colorStartR = 1.0f;
	g_particleEffectTemplates[7].colorStartG = 0.7f;
	g_particleEffectTemplates[7].colorStartB = 0.2f;
	g_particleEffectTemplates[7].particleSizeBase = 0.25f;
	g_particleEffectTemplates[7].colorEndA = 0.1f;
	g_particleEffectTemplates[7].colorEndR = 0.5f;
	g_particleEffectTemplates[7].colorEndG = 0.0f;
	g_particleEffectTemplates[7].colorEndB = 0.0f;
	g_particleEffectTemplates[7].colorRandomA = 0.0f;
	g_particleEffectTemplates[7].colorRandomR = 0.0f;
	g_particleEffectTemplates[7].colorRandomG = 0.0f;
	g_particleEffectTemplates[7].colorRandomB = 0.0f;
	g_particleEffectTemplates[7].field00 = 1.0f;
	g_particleEffectTemplates[7].particleSizeGrowth = -0.0025423728f;
	g_particleEffectTemplates[7].particleLifetimeTicks = 78;
	g_particleEffectTemplates[7].initialAgeRandomTicks = 15;
	g_particleEffectTemplates[7].particleSizeRandom = 0.0f;
	g_particleEffectTemplates[7].randomizeColorEndpoints = 0;
	g_particleEffectTemplates[7].textureObjectType = 237;
	FeDiskIo_SelectTextureFrame(237, 1, 256);
	g_particleEffectTemplates[7].billboardScale = (uint16_t)(int)(g_projScaleDiv512 * 512.0f);
	g_particleEffectTemplates[7].staticTexLevel = g_objectTypes[237].curTexLevel;
	g_particleEffectTemplates[7].field64TexLevel = g_objectTypes[237].curTexLevel;
	g_particleEffectTemplates[7].renderFlags = 36370;
	if (g_bilinearEnabled != 0) {
		g_particleEffectTemplates[7].renderFlags = 36754;
	}

	g_particleEffectTemplates[12].velocityAttractionScale = 1.0f;
	g_particleEffectTemplates[12].velocityDamping = 0.1f;
	g_particleEffectTemplates[12].colorDeltaScale = 0.012820513f;
	g_particleEffectTemplates[12].speedBase = 20.0f;
	g_particleEffectTemplates[12].speedRandom = 5.0f;
	g_particleEffectTemplates[12].colorStartA = 1.0f;
	g_particleEffectTemplates[12].colorStartR = 0.2f;
	g_particleEffectTemplates[12].colorStartG = 0.8f;
	g_particleEffectTemplates[12].colorStartB = 1.0f;
	g_particleEffectTemplates[12].particleSizeBase = 0.05f;
	g_particleEffectTemplates[12].particleSizeRandom = 0.0f;
	g_particleEffectTemplates[12].colorEndA = 0.0f;
	g_particleEffectTemplates[12].colorEndR = 0.0f;
	g_particleEffectTemplates[12].colorEndG = 0.5f;
	g_particleEffectTemplates[12].colorEndB = 0.0f;
	g_particleEffectTemplates[12].colorRandomA = 0.2f;
	g_particleEffectTemplates[12].colorRandomR = 0.2f;
	g_particleEffectTemplates[12].colorRandomG = 0.0f;
	g_particleEffectTemplates[12].field00 = 1.0f;
	g_particleEffectTemplates[12].particleLifetimeTicks = 78;
	g_particleEffectTemplates[12].colorRandomB = 0.0f;
	g_particleEffectTemplates[12].particleSizeGrowth = 0.0f;
	g_particleEffectTemplates[12].initialAgeRandomTicks = 15;
	g_particleEffectTemplates[12].randomizeColorEndpoints = 0;
	g_particleEffectTemplates[12].textureObjectType = 277;
	g_particleEffectTemplates[12].billboardScale = (uint16_t)(int)(g_projScaleDiv512 * 1664.0f);
	FeDiskIo_SelectTextureFrame(277, 1, 256);
	g_particleEffectTemplates[12].staticTexLevel = g_objectTypes[277].curTexLevel;
	g_particleEffectTemplates[12].field64TexLevel = NULL;
	g_particleEffectTemplates[12].renderFlags = 36370;
	if (g_bilinearEnabled != 0) {
		g_particleEffectTemplates[12].renderFlags = 36754;
	}

	g_particleEffectTemplates[6].velocityAttractionScale = 1.0f;
	g_particleEffectTemplates[6].velocityDamping = 0.009f;
	g_particleEffectTemplates[6].colorDeltaScale = 0.004237288f;
	g_particleEffectTemplates[6].speedBase = 30.0f;
	g_particleEffectTemplates[6].speedRandom = 10.0f;
	g_particleEffectTemplates[6].colorStartA = 1.0f;
	g_particleEffectTemplates[6].colorStartR = 1.0f;
	g_particleEffectTemplates[6].colorStartG = 1.0f;
	g_particleEffectTemplates[6].colorStartB = 1.0f;
	g_particleEffectTemplates[6].colorEndA = 1.0f;
	g_particleEffectTemplates[6].colorEndR = 1.0f;
	g_particleEffectTemplates[6].colorEndG = 1.0f;
	g_particleEffectTemplates[6].colorEndB = 1.0f;
	g_particleEffectTemplates[6].colorRandomA = 0.0f;
	g_particleEffectTemplates[6].colorRandomR = 0.0f;
	g_particleEffectTemplates[6].colorRandomG = 0.0f;
	g_particleEffectTemplates[6].colorRandomB = 0.0f;
	g_particleEffectTemplates[6].field00 = 1.0f;
	g_particleEffectTemplates[6].particleSizeBase = 2.0f;
	g_particleEffectTemplates[6].particleLifetimeTicks = 236;
	g_particleEffectTemplates[6].initialAgeRandomTicks = 157;
	g_particleEffectTemplates[6].particleSizeGrowth = 0.0f;
	g_particleEffectTemplates[6].randomizeColorEndpoints = 0;
	g_particleEffectTemplates[6].particleSizeRandom = 1.0f;
	textureObjectType = (uint16_t)((GameRand2() & 3) + 233);
	g_particleEffectTemplates[6].textureObjectType = textureObjectType;
	FeDiskIo_SelectTextureFrame(textureObjectType, 1, 256);
	g_particleEffectTemplates[6].billboardScale = (uint16_t)(int)(g_projScaleDiv512 * 1024.0f);
	g_particleEffectTemplates[6].renderFlags = 3602;
	g_particleEffectTemplates[6].staticTexLevel = g_objectTypes[textureObjectType].curTexLevel;
	g_particleEffectTemplates[6].field64TexLevel = g_particleEffectTemplates[6].staticTexLevel;
	if (g_bilinearEnabled != 0) {
		g_particleEffectTemplates[6].renderFlags = 3986;
	}

	g_particleEffectTemplates[8].velocityAttractionScale = 1.0f;
	g_particleEffectTemplates[8].velocityDamping = 0.0025f;
	g_particleEffectTemplates[8].colorDeltaScale = 0.004237288f;
	g_particleEffectTemplates[8].speedBase = 10.0f;
	g_particleEffectTemplates[8].speedRandom = 4.0f;
	g_particleEffectTemplates[8].colorStartA = 0.8f;
	g_particleEffectTemplates[8].colorStartR = 0.9f;
	g_particleEffectTemplates[8].colorStartG = 0.0f;
	g_particleEffectTemplates[8].colorStartB = 0.9f;
	g_particleEffectTemplates[8].colorEndA = 0.2f;
	g_particleEffectTemplates[8].colorEndR = 0.0f;
	g_particleEffectTemplates[8].colorEndG = 0.0f;
	g_particleEffectTemplates[8].colorEndB = 0.0f;
	g_particleEffectTemplates[8].colorRandomA = 0.0f;
	g_particleEffectTemplates[8].colorRandomR = 0.0f;
	g_particleEffectTemplates[8].colorRandomG = 0.0f;
	g_particleEffectTemplates[8].colorRandomB = 0.0f;
	g_particleEffectTemplates[8].particleSizeBase = 0.2f;
	g_particleEffectTemplates[8].field00 = 1.0f;
	g_particleEffectTemplates[8].particleSizeGrowth = 0.000009533899f;
	g_particleEffectTemplates[8].particleLifetimeTicks = 236;
	g_particleEffectTemplates[8].initialAgeRandomTicks = 78;
	g_particleEffectTemplates[8].particleSizeRandom = 0.0f;
	g_particleEffectTemplates[8].randomizeColorEndpoints = 0;
	g_particleEffectTemplates[8].textureObjectType = 277;
	FeDiskIo_SelectTextureFrame(277, 1, 256);
	g_particleEffectTemplates[8].billboardScale = (uint16_t)(int)(g_projScaleDiv512 * 2664.0f);
	g_particleEffectTemplates[8].staticTexLevel = g_objectTypes[277].curTexLevel;
	g_particleEffectTemplates[8].field64TexLevel = g_objectTypes[277].curTexLevel;
	g_particleEffectTemplates[8].renderFlags = 36370;
	if (g_bilinearEnabled != 0) {
		g_particleEffectTemplates[8].renderFlags = 36754;
	}
}

// FUNCTION: XWA 0x4C8AB0
void Particle_InitEffectType0(ParticleEffect* effect) {
	ParticleEffectTemplate* def;
	unsigned int maxParticles;
	uint16_t textureObjectType;
	uint16_t frameCount;

	effect->def = &g_particleEffectTemplates[3];
	effect->auxBufferKind = 2;
	effect->effectType = 0;
	effect->particles = NULL;

	maxParticles = (unsigned int)(12 - (int)((double)Particle_RandSignedUnitFloat() * -5.0));
	if (maxParticles > 25u) {
		maxParticles = 25u;
	} else {
		maxParticles = (unsigned int)(12 - (int)((double)Particle_RandSignedUnitFloat() * -5.0));
	}
	effect->maxParticles = (int)maxParticles;
	effect->particleCount = 0;
	effect->parentParticle = NULL;
	effect->particleSpawnCallback = NULL;
	effect->particleFreeCallback = NULL;
	effect->yawBaseRad = 0.0f;
	effect->lifetimeTicks = 243;
	effect->emitUntilTicks = 15;
	effect->ageTicks = 0;
	effect->yawRandomRad = 6.2831845f;
	effect->spawnBatchCount = (float)(unsigned int)effect->maxParticles;
	effect->pitchBaseRad = 0.0f;
	effect->pitchRandomRad = 6.2831845f;
	effect->spawnRemainder = 0.0f;
	effect->accelX = 0.0f;
	effect->accelY = 0.0f;
	effect->accelZ = 0.0f;
	effect->useAttachedTransform = 1;
	textureObjectType = (uint16_t)(OBJ_DebrisTextureGroup4000 + (GameRand2() & 3u));
	def = effect->def;
	effect->textureObjectType = textureObjectType;
	frameCount = g_objectTypes[textureObjectType].frameCount;
	effect->textureFrameCount = frameCount;
	effect->textureAnimRate = (float)frameCount * 0.5f;

	Particle_InitEffectColorRamp(effect);

	effect->randomDiscEnabled = 0;
	effect->stretchedBillboard = 0;
	effect->next = NULL;
	effect->fieldD0 = 0;
	effect->fieldD4 = 0;
	effect->randomDiscRadius = 1.0f;
	effect->scale = 1.0f;
	effect->sourceVelocityScale = 1.0f;
}

// FUNCTION: XWA 0x4C9250
void Particle_InitEffectType1(ParticleEffect* effect) {
	unsigned int maxParticles;

	effect->def = &g_particleEffectTemplates[11];
	effect->auxBufferKind = 0;
	effect->effectType = 1;
	effect->particles = NULL;
	effect->particleCount = 0;
	effect->parentParticle = NULL;
	effect->particleSpawnCallback = NULL;
	effect->particleFreeCallback = NULL;
	effect->yawBaseRad = 0.0f;
	effect->lifetimeTicks = -1;
	effect->emitUntilTicks = -1;
	effect->ageTicks = 0;
	effect->yawRandomRad = 0.52359873f;
	effect->pitchBaseRad = 0.0f;
	effect->pitchRandomRad = 0.52359873f;
	effect->spawnBatchCount = 2.0f;
	effect->spawnRemainder = 0.0f;
	maxParticles = 2u * (unsigned int)effect->def->particleLifetimeTicks;
	if (maxParticles > 100u) {
		maxParticles = 100u;
	}
	effect->maxParticles = (int)maxParticles;
	effect->accelX = 0.0f;
	effect->accelY = 0.0f;
	effect->accelZ = 0.0f;
	effect->useAttachedTransform = 1;
	effect->textureFrameCount = 0;
	effect->textureAnimRate = 1.0f;

	Particle_InitEffectColorRamp(effect);

	effect->randomDiscEnabled = 0;
	effect->stretchedBillboard = 0;
	effect->next = NULL;
	effect->fieldD0 = 0;
	effect->fieldD4 = 0;
	effect->randomDiscRadius = 1.0f;
	effect->scale = 1.0f;
	effect->sourceVelocityScale = 1.0f;
}

// FUNCTION: XWA 0x4C9560
void Particle_InitEffectType2(ParticleEffect* effect) {
	unsigned int maxParticles;

	effect->def = &g_particleEffectTemplates[2];
	effect->auxBufferKind = 0;
	effect->effectType = 2;
	effect->particles = NULL;
	effect->particleCount = 0;
	effect->parentParticle = NULL;
	effect->particleSpawnCallback = NULL;
	effect->particleFreeCallback = NULL;
	effect->yawBaseRad = 0.0f;
	effect->lifetimeTicks = 472;
	effect->emitUntilTicks = 78;
	effect->ageTicks = 0;
	effect->yawRandomRad = 0.43633226f;
	effect->pitchBaseRad = 0.0f;
	effect->pitchRandomRad = 0.43633226f;
	effect->spawnBatchCount = 4.0f;
	effect->spawnRemainder = 0.0f;
	maxParticles = 4u * (unsigned int)effect->def->particleLifetimeTicks;
	if (maxParticles > 100u) {
		maxParticles = 100u;
	}
	effect->maxParticles = (int)maxParticles;
	effect->accelX = 0.0f;
	effect->accelY = 0.0f;
	effect->accelZ = 0.0125f;
	effect->useAttachedTransform = 0;
	effect->textureFrameCount = 0;
	effect->textureAnimRate = 1.0f;

	Particle_InitEffectColorRamp(effect);

	effect->randomDiscEnabled = 0;
	effect->stretchedBillboard = 0;
	effect->next = NULL;
	effect->fieldD0 = 0;
	effect->fieldD4 = 0;
	effect->randomDiscRadius = 1.0f;
	effect->scale = 1.0f;
	effect->sourceVelocityScale = 1.0f;
}

// FUNCTION: XWA 0x4C8E60
void Particle_InitEffectType3(ParticleEffect* effect) {
	ParticleEffectTemplate* def;
	unsigned int maxParticles;
	uint16_t frameCount;

	effect->def = &g_particleEffectTemplates[10];
	effect->auxBufferKind = 2;
	effect->effectType = 3;
	effect->particles = NULL;
	effect->particleCount = 0;
	effect->emitUntilTicks = -1;
	effect->ageTicks = 0;
	effect->yawBaseRad = (float)(Particle_RandSignedUnitFloat() * 90.0 * 0.017453291);
	effect->parentParticle = NULL;
	effect->particleSpawnCallback = NULL;
	effect->particleFreeCallback = NULL;
	effect->lifetimeTicks = -1;
	effect->yawRandomRad =
		(float)((Particle_RandSignedUnitFloat() * 30.0 * 0.017453291 - -45.0) * 0.017453291);
	effect->pitchBaseRad = (float)(Particle_RandSignedUnitFloat() * 90.0 * 0.017453291);
	effect->pitchRandomRad =
		(float)((Particle_RandSignedUnitFloat() * 30.0 * 0.017453291 - -45.0) * 0.017453291);

	def = effect->def;
	effect->spawnBatchCount = 2.0f;
	effect->spawnRemainder = 0.0f;
	effect->accelX = 0.0f;
	effect->accelY = 0.0f;
	effect->accelZ = 0.0f;
	effect->useAttachedTransform = 1;
	maxParticles = 2u * (unsigned int)def->particleLifetimeTicks;
	if (maxParticles > 25u) {
		maxParticles = 25u;
	}
	effect->maxParticles = (int)maxParticles;
	effect->textureObjectType = 275;
	frameCount = g_objectTypes[275].frameCount;
	effect->textureFrameCount = frameCount;
	effect->textureAnimRate = (float)frameCount;

	Particle_InitEffectColorRamp(effect);

	effect->randomDiscEnabled = 0;
	effect->stretchedBillboard = 0;
	effect->next = NULL;
	effect->fieldD0 = 0;
	effect->fieldD4 = 0;
	effect->randomDiscRadius = 1.0f;
	effect->scale = 1.0f;
	effect->sourceVelocityScale = 1.0f;
}

// FUNCTION: XWA 0x4C9870
void Particle_InitEffectType4(ParticleEffect* effect) {
	ParticleEffectTemplate* def;
	unsigned int maxParticles;
	uint16_t frameCount;

	effect->def = &g_particleEffectTemplates[0];
	effect->auxBufferKind = 0;
	effect->effectType = 4;
	effect->particles = NULL;
	effect->particleCount = 0;
	effect->parentParticle = NULL;
	effect->particleSpawnCallback = NULL;
	effect->particleFreeCallback = NULL;
	effect->lifetimeTicks = 747;
	effect->emitUntilTicks = 47;
	effect->ageTicks = 0;
	effect->yawBaseRad = 0.0f;

	effect->pitchBaseRad = 0.0f;
	effect->yawRandomRad = (float)((20.0 - Particle_RandUnitFloat() * -10.0) * 0.017453291);

	effect->spawnBatchCount = 15.0f;
	effect->pitchRandomRad = (float)((20.0 - Particle_RandUnitFloat() * -10.0) * 0.017453291);

	maxParticles = (unsigned int)(int)((double)effect->emitUntilTicks * 15.0);
	if (maxParticles > 100u) {
		maxParticles = 100u;
	}

	def = effect->def;
	effect->maxParticles = (int)maxParticles;
	effect->spawnRemainder = 0.0f;
	effect->accelX = 0.0f;
	effect->accelY = 0.0f;
	effect->accelZ = -20.0f;
	effect->useAttachedTransform = 0;
	effect->textureObjectType = def->textureObjectType;
	frameCount = g_objectTypes[effect->textureObjectType].frameCount;
	effect->textureFrameCount = frameCount;
	effect->textureAnimRate = (float)frameCount;

	Particle_InitEffectColorRamp(effect);

	effect->sourceVelocityScale = 0.0f;
	effect->next = NULL;
	effect->fieldD0 = 0;
	effect->fieldD4 = 0;
	effect->randomDiscEnabled = 0;
	effect->randomDiscRadius = 1.0f;
	effect->stretchedBillboard = 1;
	effect->scale = 1.0f;
}

// FUNCTION: XWA 0x4C9C00
void Particle_InitEffectType5(ParticleEffect* effect) {
	ParticleEffectTemplate* def;
	unsigned int maxParticles;
	int lifetimeTicks;

	effect->def = &g_particleEffectTemplates[1];
	effect->auxBufferKind = 0;
	effect->effectType = 5;
	effect->particles = NULL;
	effect->particleCount = 0;
	effect->parentParticle = NULL;
	effect->particleSpawnCallback = NULL;
	effect->particleFreeCallback = NULL;

	lifetimeTicks = (int)(236 * (70 - (int)(Particle_RandSignedUnitFloat() * -20.0))) / 30;
	effect->lifetimeTicks = lifetimeTicks;
	effect->yawBaseRad = 0.0f;
	effect->emitUntilTicks = lifetimeTicks - effect->def->particleLifetimeTicks;
	effect->ageTicks = 0;

	effect->pitchBaseRad = 0.0f;
	effect->yawRandomRad = (float)(0.17453291 - Particle_RandSignedUnitFloat() * -0.052359872);

	def = effect->def;
	effect->spawnBatchCount = 5.0f;
	effect->pitchRandomRad = (float)(0.17453291 - Particle_RandSignedUnitFloat() * -0.052359872);
	maxParticles = (unsigned int)(int)((double)def->particleLifetimeTicks * 5.0);
	if (maxParticles > 100u) {
		maxParticles = 100u;
	}
	effect->maxParticles = (int)maxParticles;
	effect->spawnRemainder = 0.0f;
	effect->accelX = 0.0f;
	effect->accelY = 0.0f;
	effect->accelZ = 0.0f;
	effect->useAttachedTransform = 1;
	effect->textureFrameCount = 0;
	effect->textureAnimRate = 1.0f;

	Particle_InitEffectColorRamp(effect);

	effect->randomDiscEnabled = 1;
	effect->randomDiscRadius = 25.0f;
	effect->stretchedBillboard = 0;
	effect->scale = 1.0f;
	effect->sourceVelocityScale = 1.0f;
	effect->next = NULL;
	effect->fieldD0 = 0;
	effect->fieldD4 = 0;
	effect->fieldD8 = effect->def->speedRandom * Particle_RandSignedUnitFloat() + effect->def->speedBase;
	effect->fieldDC = (float)(Particle_RandUnitFloat() * (double)effect->fieldD8 * 0.75);
}

// FUNCTION: XWA 0x4CA030
void Particle_InitEffectType6(ParticleEffect* effect) {
	float particleLimit;
	int emitUntilTicks;
	unsigned int maxParticles;
	uint16_t frameCount;

	effect->def = &g_particleEffectTemplates[5];
	effect->auxBufferKind = 0;
	effect->effectType = 6;
	effect->particles = NULL;
	effect->particleCount = 0;
	effect->parentParticle = NULL;
	effect->particleSpawnCallback = NULL;
	effect->particleFreeCallback = NULL;
	effect->lifetimeTicks = 432;

	{
		ParticleEffectTemplate* def = effect->def;

		effect->emitUntilTicks = 432 - def->particleLifetimeTicks;
		effect->ageTicks = 0;
	}
	effect->yawBaseRad = 0.0f;
	emitUntilTicks = effect->emitUntilTicks;
	particleLimit = (float)emitUntilTicks;
	effect->yawRandomRad = 6.2831845f;
	effect->pitchBaseRad = 0.0f;
	effect->pitchRandomRad = 6.2831845f;
	effect->spawnBatchCount = 10.0f;
	particleLimit *= 30.0f;
	particleLimit *= 0.0042372881f;
	particleLimit *= 10.0f;
	maxParticles = (unsigned int)(int)particleLimit;
	if (maxParticles > 100u) {
		maxParticles = 100u;
	}
	effect->maxParticles = (int)maxParticles;
	effect->spawnRemainder = 0.0f;
	effect->accelX = 0.0f;
	effect->accelY = 0.0f;
	effect->accelZ = 0.0f;
	effect->useAttachedTransform = 1;
	effect->textureObjectType = 544;
	frameCount = g_objectTypes[544].frameCount;
	effect->textureFrameCount = frameCount;
	effect->textureAnimRate = (float)frameCount;

	Particle_InitEffectColorRamp(effect);

	effect->randomDiscEnabled = 0;
	effect->stretchedBillboard = 0;
	effect->next = NULL;
	effect->fieldD0 = 0;
	effect->fieldD4 = 0;
	effect->sourceVelocityScale = 1.0f;
	effect->randomDiscRadius = 1.0f;
	effect->scale = 1.0f;
}

// FUNCTION: XWA 0x4CAA20
void Particle_InitEffectType7(ParticleEffect* effect) {
	ParticleEffectTemplate* def;
	int emitUntilTicks;
	unsigned int maxParticles;
	uint16_t frameCount;

	effect->def = &g_particleEffectTemplates[9];
	effect->auxBufferKind = 1;
	effect->effectType = 7;
	effect->particles = NULL;
	effect->particleCount = 0;
	effect->parentParticle = NULL;
	effect->particleSpawnCallback = NULL;
	effect->particleFreeCallback = NULL;
	effect->lifetimeTicks = 629;

	def = effect->def;
	effect->ageTicks = 0;
	effect->emitUntilTicks = 629 - def->particleLifetimeTicks;
	effect->yawBaseRad = 0.0f;
	emitUntilTicks = effect->emitUntilTicks;
	effect->yawRandomRad = 6.2831845f;
	effect->pitchBaseRad = 0.0f;
	effect->pitchRandomRad = 6.2831845f;
	effect->spawnBatchCount = 3.0f;
	maxParticles = (unsigned int)(int)((float)emitUntilTicks * 3.0f);
	if (maxParticles > 50u) {
		maxParticles = 50u;
	}
	effect->maxParticles = (int)maxParticles;
	effect->spawnRemainder = 0.0f;
	effect->accelX = 0.0f;
	effect->accelY = 0.0f;
	effect->accelZ = 0.0f;
	effect->useAttachedTransform = 1;
	effect->textureObjectType = 275;
	frameCount = g_objectTypes[275].frameCount;
	effect->textureFrameCount = frameCount;
	effect->textureAnimRate = (float)frameCount;

	Particle_InitEffectColorRamp(effect);

	effect->randomDiscEnabled = 0;
	effect->stretchedBillboard = 0;
	effect->next = NULL;
	effect->fieldD0 = 0;
	effect->fieldD4 = 0;
	effect->sourceVelocityScale = 0.75f;
	effect->randomDiscRadius = 1.0f;
	effect->scale = 1.0f;
}

// FUNCTION: XWA 0x4CAD60
void Particle_InitEffectType8(ParticleEffect* effect) {
	ParticleEffectTemplate* def;
	int lifetimeTicks;
	unsigned int maxParticles;
	uint16_t frameCount;

	effect->def = &g_particleEffectTemplates[4];
	effect->auxBufferKind = 2;
	effect->effectType = 8;
	effect->particles = NULL;
	maxParticles = (unsigned int)(int)Particle_RandUnitFloat();
	++maxParticles;
	if (maxParticles > 25u) {
		maxParticles = 25u;
	} else {
		maxParticles = (unsigned int)(int)Particle_RandUnitFloat();
		++maxParticles;
	}
	effect->maxParticles = (int)maxParticles;
	effect->particleCount = 0;
	effect->parentParticle = NULL;
	effect->particleSpawnCallback = NULL;
	effect->particleFreeCallback = NULL;
	effect->yawBaseRad = 0.0f;

	def = effect->def;
	lifetimeTicks = def->particleLifetimeTicks + 31;
	effect->emitUntilTicks = 31;
	effect->ageTicks = 0;
	effect->lifetimeTicks = lifetimeTicks;
	effect->spawnBatchCount = (float)maxParticles;
	effect->yawRandomRad = 6.2831845f;
	effect->pitchBaseRad = 0.0f;
	effect->pitchRandomRad = 6.2831845f;
	effect->spawnRemainder = 0.0f;
	effect->accelX = 0.0f;
	effect->accelY = 0.0f;
	effect->accelZ = 0.0f;
	effect->useAttachedTransform = 1;
	effect->textureObjectType = 275;
	frameCount = g_objectTypes[275].frameCount;
	effect->textureFrameCount = frameCount;
	effect->textureAnimRate = (float)frameCount;

	Particle_InitEffectColorRamp(effect);

	effect->randomDiscEnabled = 0;
	effect->stretchedBillboard = 0;
	effect->next = NULL;
	effect->fieldD0 = 0;
	effect->fieldD4 = 0;
	effect->randomDiscRadius = 1.0f;
	effect->scale = 1.0f;
	effect->sourceVelocityScale = 1.0f;
	effect->particleSpawnCallback = Particle_SpawnChildEffectOnRecord;
}

// FUNCTION: XWA 0x4CA380
void Particle_InitEffectType10(ParticleEffect* effect) {
	ParticleEffectTemplate* def;
	int lifetimeTicks;
	int emitUntilTicks;
	unsigned int maxParticles;

	effect->def = &g_particleEffectTemplates[12];
	effect->auxBufferKind = 0;
	effect->effectType = 10;
	effect->particles = NULL;
	effect->particleCount = 0;
	effect->parentParticle = NULL;
	effect->particleSpawnCallback = NULL;
	effect->particleFreeCallback = NULL;

	def = effect->def;
	lifetimeTicks = def->particleLifetimeTicks + 15;
	effect->lifetimeTicks = lifetimeTicks;
	effect->ageTicks = 0;
	effect->yawBaseRad = 0.0f;
	effect->emitUntilTicks = lifetimeTicks - def->particleLifetimeTicks;
	emitUntilTicks = effect->emitUntilTicks;
	effect->yawRandomRad = 6.2831845f;
	effect->pitchBaseRad = 0.0f;
	effect->pitchRandomRad = 6.2831845f;
	effect->spawnBatchCount = 20.0f;
	maxParticles = (unsigned int)(int)((double)emitUntilTicks * 20.0);
	if (maxParticles > 100u) {
		maxParticles = 100u;
	}
	effect->maxParticles = (int)maxParticles;
	effect->spawnRemainder = 0.0f;
	effect->accelX = 0.0f;
	effect->accelY = 0.0f;
	effect->accelZ = 0.0f;
	effect->useAttachedTransform = 1;
	effect->textureFrameCount = 0;
	effect->textureAnimRate = 1.0f;

	Particle_InitEffectColorRamp(effect);

	effect->sourceVelocityScale = 0.0f;
	effect->randomDiscEnabled = 0;
	effect->next = NULL;
	effect->fieldD0 = 0;
	effect->fieldD4 = 0;
	effect->randomDiscRadius = 1.0f;
	effect->stretchedBillboard = 1;
	effect->scale = 1.0f;
}

// FUNCTION: XWA 0x4CA6B0
void Particle_InitEffectType11(ParticleEffect* effect) {
	ParticleEffectTemplate* def;
	int maxParticles;
	uint16_t textureObjectType;
	uint16_t frameCount;

	effect->def = &g_particleEffectTemplates[6];
	effect->auxBufferKind = 2;
	effect->effectType = 11;
	effect->particles = NULL;
	maxParticles = (GameRand2() & 2) + 3;
	if (maxParticles > 25) {
		maxParticles = 25;
	} else {
		maxParticles = (GameRand2() & 2) + 3;
	}
	effect->maxParticles = maxParticles;
	effect->particleCount = 0;
	effect->parentParticle = NULL;
	effect->particleSpawnCallback = NULL;
	effect->particleFreeCallback = Particle_SpawnTransientObjectFromRecord;
	effect->yawRandomRad = 1.5707961f;
	effect->pitchRandomRad = 1.5707961f;
	effect->yawBaseRad = 0.0f;
	effect->lifetimeTicks = 243;
	effect->emitUntilTicks = 15;
	effect->ageTicks = 0;
	effect->pitchBaseRad = 0.0f;
	effect->spawnBatchCount = (float)((unsigned int)effect->maxParticles / 15u);
	effect->spawnRemainder = 0.0f;
	effect->accelX = 0.0f;
	effect->accelY = 0.0f;
	effect->accelZ = 0.0f;
	effect->useAttachedTransform = 1;
	textureObjectType = (uint16_t)((GameRand2() & 3u) + 233u);
	def = effect->def;
	effect->textureObjectType = textureObjectType;
	frameCount = g_objectTypes[textureObjectType].frameCount;
	effect->textureFrameCount = frameCount;
	effect->textureAnimRate = (float)frameCount * 0.5f;

	Particle_InitEffectColorRamp(effect);

	effect->randomDiscEnabled = 0;
	effect->stretchedBillboard = 0;
	effect->next = NULL;
	effect->fieldD0 = 0;
	effect->fieldD4 = 0;
	effect->randomDiscRadius = 1.0f;
	effect->scale = 1.0f;
	effect->sourceVelocityScale = 1.0f;
}

// FUNCTION: XWA 0x4CB0E0
void Particle_InitEffectType9(ParticleEffect* effect) {
	ParticleEffectTemplate* def;
	int emitUntilTicks;
	unsigned int maxParticles;

	effect->def = &g_particleEffectTemplates[7];
	effect->auxBufferKind = 1;
	effect->effectType = 9;
	effect->particles = NULL;
	effect->particleCount = 0;
	effect->parentParticle = NULL;
	effect->particleSpawnCallback = NULL;
	effect->particleFreeCallback = NULL;
	effect->lifetimeTicks = 472;

	def = effect->def;
	effect->ageTicks = 0;
	effect->yawBaseRad = 0.0f;
	effect->emitUntilTicks = 472 - def->particleLifetimeTicks;
	emitUntilTicks = effect->emitUntilTicks;
	effect->yawRandomRad = 6.2831845f;
	effect->pitchBaseRad = 0.0f;
	effect->pitchRandomRad = 6.2831845f;
	effect->spawnBatchCount = 5.0f;
	maxParticles = (unsigned int)(int)((double)emitUntilTicks * 5.0);
	if (maxParticles > 50u) {
		maxParticles = 50u;
	}
	effect->useAttachedTransform = 1;
	effect->maxParticles = (int)maxParticles;
	effect->spawnRemainder = 0.0f;
	effect->accelX = 0.0f;
	effect->accelY = 0.0f;
	effect->accelZ = 0.0f;
	effect->textureFrameCount = 0;
	effect->textureAnimRate = 1.0f;

	Particle_InitEffectColorRamp(effect);

	effect->randomDiscEnabled = 0;
	effect->stretchedBillboard = 0;
	effect->next = NULL;
	effect->fieldD0 = 0;
	effect->fieldD4 = 0;
	effect->sourceVelocityScale = 0.5f;
	effect->randomDiscRadius = 1.0f;
	effect->scale = 1.0f;
}

// FUNCTION: XWA 0x4CB410
void Particle_InitEffectType12(ParticleEffect* effect) {
	effect->def = &g_particleEffectTemplates[8];
	effect->auxBufferKind = 1;
	effect->effectType = 12;
	effect->particles = NULL;
	effect->particleCount = 0;
	effect->parentParticle = NULL;
	effect->particleSpawnCallback = NULL;
	effect->particleFreeCallback = NULL;
	effect->lifetimeTicks = -1;
	effect->emitUntilTicks = -1;
	effect->ageTicks = 0;
	effect->yawRandomRad = 6.2831845f;
	effect->pitchRandomRad = 6.2831845f;
	effect->yawBaseRad = 0.0f;
	effect->pitchBaseRad = 0.0f;
	effect->spawnBatchCount = 1.0f;
	effect->maxParticles = 50;
	effect->spawnRemainder = 0.0f;
	effect->accelX = 0.0f;
	effect->accelY = 0.0f;
	effect->accelZ = 0.0f;
	effect->useAttachedTransform = 1;
	effect->textureFrameCount = 0;
	effect->textureAnimRate = 1.0f;

	Particle_InitEffectColorRamp(effect);

	effect->randomDiscEnabled = 0;
	effect->stretchedBillboard = 0;
	effect->next = NULL;
	effect->fieldD0 = 0;
	effect->fieldD4 = 0;
	effect->sourceVelocityScale = 0.80000001f;
	effect->randomDiscRadius = 1.0f;
	effect->scale = 1.0f;
}

// FUNCTION: XWA 0x4C8140
void Particle_SpawnTransientObjectFromRecord(ParticleRecord* particle) {
	unsigned int objectIdx;
	int velX;
	int velY;
	int velZ;
	int maxVelocity;

	objectIdx = Object_AllocLocalTransientSlot();
	if (objectIdx == 0xffffu) {
		return;
	}

	g_objectTable[objectIdx].objectType = OBJ_SparkTextureGroup3000;
	velX = (int)particle->vel.x;
	g_objectTable[objectIdx].world_x = (int)particle->world.x;
	g_objectTable[objectIdx].world_y = (int)particle->world.y;
	g_objectTable[objectIdx].world_z = (int)particle->world.z;
	velY = (int)particle->vel.y;
	g_objectTable[objectIdx].genusId = GENUS_Explosion;
	g_objectTable[objectIdx].mobj->state = 5;
	g_objectTable[objectIdx].typeSpecificByte[0] = 1;
	velZ = (int)particle->vel.z;
	g_objectTable[objectIdx].mobj->framesAlive = 0;
	g_objectTable[objectIdx].mobj->lifetimeTimer = 0;
	g_objectTable[objectIdx].mobj->sourceObjIdx = -1;
	g_objectTable[objectIdx].mobj->instanceExtent =
		g_objectTypes[(uint16_t)g_objectTable[objectIdx].objectType].maxBoundsExtent >> 2;

	maxVelocity = (velX > velY ? velX : velY) > velZ ? (velX > velY ? velX : velY) : velZ;
	g_objectTable[objectIdx].mobj->speed = (uint16_t)((uint8_t)(236 * maxVelocity / g_elapsedTicks) << 8);

	trig2_ctop(velX, velY, velZ);
	g_objectTable[objectIdx].pitch = targetPitch;
	g_objectTable[objectIdx].yaw = trig2_xyangle;
	g_objectTable[objectIdx].roll = (Q16Angle)GameRand2();
	g_objectTable[objectIdx].angleD = 0;
	g_objectTable[objectIdx].mobj->orientMatrixDirty = 1;
	g_objectTable[objectIdx].mobj->moveVectorDirty = 1;
}

// FUNCTION: XWA 0x4C8300
void Particle_SpawnChildEffectOnRecord(ParticleRecord* particle, ParticleEffect* effect) {
	ParticleEffect* childEffect;

	(void)effect;
	childEffect = Particle_AllocEffect(9);
	if (childEffect) {
		ParticleEffect* oldChildEffects;

		oldChildEffects = particle->childEffects;
		childEffect->next = oldChildEffects;
		childEffect->ageTicks = 0;

		childEffect->localOffset.z = 0.0f;
		childEffect->localOffset.y = 0.0f;
		childEffect->localOffset.x = 0.0f;
		childEffect->velocity.z = 0.0f;
		childEffect->velocity.y = 0.0f;
		childEffect->velocity.x = 0.0f;

		childEffect->lastUpdateTime = g_gameTime;
		childEffect->objectIdx = (uint16_t)-1;
		childEffect->parentParticle = particle;
		GameRand2();
		particle->childEffects = childEffect;
	}
}

// FUNCTION: XWA 0x4C8070
ParticleEffect* Particle_AttachEffectToObject(int effectType, uint16_t objectIdx, const Vec3f* localOffset,
											  const Vec3f* direction) {
	ParticleEffect* effect;

	if (!g_particleEffectsEnabled && effectType != 10) {
		return NULL;
	}

	effect = Particle_AllocEffect(effectType);
	if (effect) {
		effect->objectIdx = objectIdx;
		effect->next = g_objRenderState[objectIdx].particleEffects;
		effect->ageTicks = 0;

		if (localOffset) {
			effect->localOffset = *localOffset;
		} else {
			effect->localOffset.z = 0.0f;
			effect->localOffset.y = 0.0f;
			effect->localOffset.x = 0.0f;
		}

		if (direction) {
			effect->pitchBaseRad = (float)-atan2(direction->x, direction->y);
			effect->yawBaseRad = (float)asin(direction->z);
		}

		effect->lastUpdateTime = g_gameTime;
		g_objRenderState[objectIdx].particleEffects = effect;
	}

	return effect;
}

// FUNCTION: XWA 0x4C8370
ParticleEffect* Particle_CreateWorldEffect(int effectType, const Vec3f* worldPos,
										   const Vec3f* worldVelocity) {
	ParticleEffect* effect;

	if (!g_particleEffectsEnabled && effectType != 10) {
		return NULL;
	}

	effect = Particle_AllocEffect(effectType);
	if (effect) {
		effect->objectIdx = (uint16_t)-1;
		effect->next = g_worldParticleEffects;
		effect->ageTicks = 0;
		effect->world = *worldPos;
		effect->localOffset = *worldPos;
		effect->velocity = *worldVelocity;
		effect->lastUpdateTime = g_gameTime;
		g_worldParticleEffects = effect;
#ifdef XWA_MODERN
		ParticleModernState* state = Particle_ModernEffectState(effect);
		if (state)
			Particle_ModernSetFloatPoint(&state->point, worldPos->x, worldPos->y, worldPos->z);
#endif
	}

	return effect;
}

// FUNCTION: XWA 0x4C74F0
void Particle_UpdateEffect(ParticleEffect* effect) {
	ParticleRecord* particle;
	ParticleRecord* prevParticle;
	ParticleEffectTemplate* def;
#ifdef XWA_MODERN
	int modernHighRate;
	int modernEmissionBatchPeriods;
#endif

	prevParticle = NULL;
	particle = effect->particles;
	def = effect->def;
	g_particleDeltaScale = (float)(uint16_t)g_elapsedTicks * 0.0042372881f;
#ifdef XWA_MODERN
	modernHighRate = XwaModernFlightTiming_IsHighRate();
	modernEmissionBatchPeriods = 1;
#endif

	while (particle) {
#ifdef XWA_MODERN
		int oldAgeTicks = (int)particle->ageTicks;
#endif
		particle->ageTicks = (int16_t)(particle->ageTicks + (uint16_t)g_elapsedTicks);
		if ((int)particle->ageTicks < def->particleLifetimeTicks) {
			float age;
			int ageTicks;

			ageTicks = (int)particle->ageTicks;
#ifdef XWA_MODERN
			Particle_ModernAdvanceRecord(particle, g_particleDeltaScale);
#endif
			particle->world.x += g_particleDeltaScale * particle->vel.x;
			particle->world.y += g_particleDeltaScale * particle->vel.y;
			particle->world.z += g_particleDeltaScale * particle->vel.z;
			particle->vel.x +=
				(effect->accelX * def->velocityAttractionScale - particle->vel.x * def->velocityDamping) *
				g_particleDeltaScale;
			particle->vel.y +=
				(effect->accelY * def->velocityAttractionScale - def->velocityDamping * particle->vel.y) *
				g_particleDeltaScale;
			particle->vel.z +=
				(effect->accelZ * def->velocityAttractionScale - def->velocityDamping * particle->vel.z) *
				g_particleDeltaScale;

			age = (float)ageTicks;
			particle->argbColor =
				(((uint16_t)(int)((effect->colorDeltaA * age + effect->colorStartA) * 255.0f) * 256u +
				  (uint16_t)(int)((effect->colorDeltaR * age + effect->colorStartR) * 255.0f)) *
					 256u +
				 (uint16_t)(int)((effect->colorDeltaG * age + effect->colorStartG) * 255.0f)) *
					256u +
				(uint16_t)(int)((effect->colorDeltaB * age + effect->colorStartB) * 255.0f);
			prevParticle = particle;

#ifdef XWA_MODERN
			if (modernHighRate) {
				float elapsed;
				float growthAge;

				/* The original update adds growth * newAge once per legacy
				   update (eight ticks). Here the quadratic formula of that sum
				   spreads the growth over the elapsed ticks, so the size grows
				   smoothly and has the same value every eight ticks. */
				elapsed = (float)(uint16_t)g_elapsedTicks;
				growthAge = elapsed *
							((float)(2 * oldAgeTicks) + elapsed + (float)PARTICLE_LEGACY_UPDATE_TICKS) *
							(1.0f / (2.0f * (float)PARTICLE_LEGACY_UPDATE_TICKS));
				particle->size += def->particleSizeGrowth * growthAge;
			} else
#endif
			{
				particle->size += def->particleSizeGrowth * age;
			}

			if (particle->childEffects) {
				ParticleEffect* prevChild;
				ParticleEffect* childEffect;

				prevChild = NULL;
				childEffect = particle->childEffects;
				while (childEffect) {
					int childAge;
					int childLifetime;
					ParticleEffect* nextChild;

					if ((uint16_t)g_elapsedTicks != 0) {
						childEffect->ageTicks += (uint16_t)g_elapsedTicks;
					}
					childAge = childEffect->ageTicks;
					childEffect->lastUpdateTime = g_gameTime;
					childLifetime = childEffect->lifetimeTicks;
					if (childAge < childLifetime ||
						(childLifetime == -1 && childEffect->freeParticles != NULL)) {
						Particle_UpdateEffect(childEffect);
						prevChild = childEffect;
						childEffect = childEffect->next;
					} else {
						nextChild = childEffect->next;
						if (childEffect == particle->childEffects) {
							particle->childEffects = nextChild;
						}
						if (prevChild) {
							prevChild->next = nextChild;
						}
						if ((childEffect->particleSpawnCallback || childEffect->particleFreeCallback) &&
							childEffect->particles) {
							ParticleRecord* childParticle;

							childParticle = childEffect->particles;
							while (childParticle) {
								ParticleEffect* grandChild;

								grandChild = childParticle->childEffects;
								while (grandChild) {
									ParticleEffect* nextGrandChild = grandChild->next;

									Particle_FreeEffectWithChildren(grandChild);
									grandChild = nextGrandChild;
								}

								if (childEffect->particleFreeCallback) {
									childEffect->particleFreeCallback(childParticle);
								}
								childParticle = childParticle->next;
							}
						}

						Particle_FreeEffect(childEffect);
						childEffect = nextChild;
					}
				}
			}

			particle = particle->next;
		} else {
			ParticleRecord* nextParticle;
			ParticleEffect* childEffect;

			if (effect->particleFreeCallback) {
				effect->particleFreeCallback(particle);
			}

			nextParticle = particle->next;
			if (prevParticle) {
				prevParticle->next = nextParticle;
			}
			if (particle == effect->particles) {
				effect->particles = nextParticle;
			}

			particle->next = effect->freeParticles;
			effect->freeParticles = particle;
			--effect->particleCount;

			childEffect = particle->childEffects;
			if (childEffect) {
				while (childEffect) {
					ParticleEffect* nextChild = childEffect->next;

					if ((childEffect->particleSpawnCallback || childEffect->particleFreeCallback) &&
						childEffect->particles) {
						ParticleRecord* childParticle;

						childParticle = childEffect->particles;
						do {
							if (childParticle->childEffects) {
								Particle_FreeEffectListWithChildren(childParticle->childEffects);
							}
							if (childEffect->particleFreeCallback) {
								childEffect->particleFreeCallback(childParticle);
							}
							childParticle = childParticle->next;
						} while (childParticle);
					}

					Particle_FreeEffect(childEffect);
					childEffect = nextChild;
				}
				particle->childEffects = NULL;
			}
			particle = nextParticle;
		}
	}

#ifdef XWA_MODERN
	if (modernHighRate) {
		ParticleModernState* modernState;
		uint16_t pendingBefore;
		uint32_t pendingTotal;
		int elapsedTicks;
		int firstBoundaryAge;
		int duePeriods;

		/* Particle templates give spawnBatchCount per legacy update (eight
		   ticks), not per tick. Keep a phase for each effect, so that the
		   particles still move on every high-rate frame, while emission and its
		   random numbers and callbacks happen once per original eight-tick
		   period. */
		modernState = Particle_ModernEffectState(effect);
		pendingBefore = modernState ? modernState->pendingEmissionTicks : 0;
		elapsedTicks = (int)(uint16_t)g_elapsedTicks;
		pendingTotal = (uint32_t)pendingBefore + (uint32_t)elapsedTicks;
		duePeriods = (int)(pendingTotal / PARTICLE_LEGACY_UPDATE_TICKS);
		if (modernState) {
			modernState->pendingEmissionTicks = (uint16_t)(pendingTotal % PARTICLE_LEGACY_UPDATE_TICKS);
		}

		modernEmissionBatchPeriods = 0;
		firstBoundaryAge =
			effect->ageTicks - elapsedTicks + (PARTICLE_LEGACY_UPDATE_TICKS - (int)pendingBefore);
		for (int period = 0; period < duePeriods; ++period) {
			int boundaryAge = firstBoundaryAge + period * PARTICLE_LEGACY_UPDATE_TICKS;
			if (effect->emitUntilTicks != -1 && boundaryAge >= effect->emitUntilTicks) {
				break;
			}
			++modernEmissionBatchPeriods;
		}
	}

	if ((!modernHighRate && (effect->ageTicks < effect->emitUntilTicks || effect->emitUntilTicks == -1)) ||
		(modernHighRate && modernEmissionBatchPeriods != 0)) {
#else
	if (effect->ageTicks < effect->emitUntilTicks || effect->emitUntilTicks == -1) {
#endif
		Matrix3x3 mat;
		Vec3f sourceVelocity;
		int spawnCount;
		float spawnStep;
#ifdef XWA_MODERN
		float spawnDeltaScale;
		uint16_t spawnElapsedTicks;

		spawnElapsedTicks = modernHighRate ? PARTICLE_LEGACY_UPDATE_TICKS : (uint16_t)g_elapsedTicks;
		spawnDeltaScale = (float)spawnElapsedTicks * 0.0042372881f;
#endif

		if (effect->useAttachedTransform) {
			if (effect->parentParticle) {
				ParticleRecord* parent;

				parent = effect->parentParticle;
#ifdef XWA_MODERN
				sourceVelocity.x = parent->vel.x * spawnDeltaScale * effect->sourceVelocityScale;
				sourceVelocity.y = parent->vel.y * spawnDeltaScale * effect->sourceVelocityScale;
				sourceVelocity.z = parent->vel.z * spawnDeltaScale * effect->sourceVelocityScale;
#else
				sourceVelocity.x = parent->vel.x * g_particleDeltaScale * effect->sourceVelocityScale;
				sourceVelocity.y = parent->vel.y * g_particleDeltaScale * effect->sourceVelocityScale;
				sourceVelocity.z = parent->vel.z * g_particleDeltaScale * effect->sourceVelocityScale;
#endif
				effect->world = parent->world;
#ifdef XWA_MODERN
				ParticleModernState* effectState = Particle_ModernEffectState(effect);
				ParticleModernState* parentState = Particle_ModernRecordState(parent);
				if (effectState) {
					if (parentState && parentState->point.valid)
						effectState->point = parentState->point;
					else
						Particle_ModernSetFloatPoint(&effectState->point, effect->world.x, effect->world.y,
													 effect->world.z);
				}
#endif
			} else if (effect->objectIdx == UINT16_MAX) {
				sourceVelocity.x = effect->velocity.x * effect->sourceVelocityScale;
				sourceVelocity.y = effect->velocity.y * effect->sourceVelocityScale;
				sourceVelocity.z = effect->velocity.z * effect->sourceVelocityScale;
				effect->world = effect->localOffset;
			} else {
				MobileObject** mobjRef;

				mobjRef = &g_objectTable[effect->objectIdx].mobj;

				mat.m[0] = (float)(*mobjRef)->cachedSideX * 0.000030518509f;
				mat.m[1] = (float)(*mobjRef)->cachedSideY * 0.000030518509f;
				mat.m[2] = (float)(*mobjRef)->cachedSideZ * 0.000030518509f;
				mat.m[3] = -((float)(*mobjRef)->cachedFwdX * 0.000030518509f);
				mat.m[4] = -((float)(*mobjRef)->cachedFwdY * 0.000030518509f);
				mat.m[5] = -((float)(*mobjRef)->cachedFwdZ * 0.000030518509f);
				mat.m[6] = (float)(*mobjRef)->cachedUpX * 0.000030518509f;
				mat.m[7] = (float)(*mobjRef)->cachedUpY * 0.000030518509f;
				mat.m[8] = (float)(*mobjRef)->cachedUpZ * 0.000030518509f;

				effect->world = effect->localOffset;
				Math3D_RotateVec3(&effect->world, &mat);
#ifdef XWA_MODERN
				ParticleModernState* effectState = Particle_ModernEffectState(effect);
				if (effectState) {
					const int32_t base[3] = { g_objectTable[effect->objectIdx].world_x,
											  g_objectTable[effect->objectIdx].world_y,
											  g_objectTable[effect->objectIdx].world_z };
					const float offset[3] = { effect->world.x, effect->world.y, effect->world.z };
					Particle_ModernSetPoint(&effectState->point, base, offset);
				}
#endif
				effect->world.x += (float)g_objectTable[effect->objectIdx].world_x;
				effect->world.y += (float)g_objectTable[effect->objectIdx].world_y;
				effect->world.z += (float)g_objectTable[effect->objectIdx].world_z;

				if (effect->sourceVelocityScale != 0.0f) {
					MobileObject* mobj;

					mobj = g_objectTable[effect->objectIdx].mobj;
					if (mobj->speed != 0) {
						int moveScale;
						float baseVelX;
						float baseVelY;
						float baseVelZ;
#ifdef XWA_MODERN
						moveScale = (int)spawnElapsedTicks * ((4660 * (int)mobj->speed + 128) >> 8) / 236;
#else
						moveScale =
							(int)(uint16_t)g_elapsedTicks * ((4660 * (int)mobj->speed + 128) >> 8) / 236;
#endif
						if (mobj->velocityOverrideActive) {
							baseVelX = (float)Math_MulQ15(moveScale, mobj->velocityOverrideDirX);
							baseVelY = (float)Math_MulQ15(
								moveScale, g_objectTable[effect->objectIdx].mobj->velocityOverrideDirY);
							baseVelZ = (float)Math_MulQ15(
								moveScale, g_objectTable[effect->objectIdx].mobj->velocityOverrideDirZ);
						} else {
							baseVelX = (float)Math_MulQ15(moveScale, mobj->moveX);
							baseVelY =
								(float)Math_MulQ15(moveScale, g_objectTable[effect->objectIdx].mobj->moveY);
							baseVelZ =
								(float)Math_MulQ15(moveScale, g_objectTable[effect->objectIdx].mobj->moveZ);
						}
						sourceVelocity.x = baseVelX * effect->sourceVelocityScale;
						sourceVelocity.y = baseVelY * effect->sourceVelocityScale;
						sourceVelocity.z = baseVelZ * effect->sourceVelocityScale;
					} else {
						sourceVelocity.z = 0.0f;
						sourceVelocity.y = 0.0f;
						sourceVelocity.x = 0.0f;
					}
				} else {
					sourceVelocity.z = 0.0f;
					sourceVelocity.y = 0.0f;
					sourceVelocity.x = 0.0f;
				}
			}
		} else {
			effect->world.z = 0.0f;
			effect->world.y = 0.0f;
			effect->world.x = 0.0f;
			sourceVelocity.z = 0.0f;
			sourceVelocity.y = 0.0f;
			sourceVelocity.x = 0.0f;
		}

#ifdef XWA_MODERN
		for (int emissionBatch = 0; emissionBatch < modernEmissionBatchPeriods; ++emissionBatch) {
#endif
			spawnCount = (int)effect->spawnBatchCount;
			spawnStep = 1.0f / effect->spawnBatchCount;
			while (spawnCount != 0) {
				ParticleRecord* newParticle;
				float speed;
				float yaw;
				float pitch;
				float cosYaw;
				float phase;
				int64_t phaseSpawnCount;

				if ((unsigned int)effect->particleCount >= (unsigned int)effect->maxParticles) {
					break;
				}

				newParticle = Particle_AllocRecord(effect);
				if (newParticle) {
					speed = def->speedRandom * Particle_RandSignedUnitFloat() + def->speedBase;
					yaw = effect->yawRandomRad * Particle_RandSignedUnitFloat() + effect->yawBaseRad;
					pitch = effect->pitchRandomRad * Particle_RandSignedUnitFloat() + effect->pitchBaseRad;
					cosYaw = (float)cos(yaw);
					newParticle->vel.x = (float)-(sin(pitch) * cosYaw);
					newParticle->vel.y = (float)(cos(pitch) * cosYaw);
					newParticle->vel.z = (float)sin(yaw);

					if (effect->objectIdx != UINT16_MAX && effect->useAttachedTransform) {
						Math3D_RotateVec3(&newParticle->vel, &mat);
					}

					newParticle->vel.x = speed * newParticle->vel.x + sourceVelocity.x;
					newParticle->vel.y = speed * newParticle->vel.y + sourceVelocity.y;
					newParticle->vel.z = speed * newParticle->vel.z + sourceVelocity.z;

					phaseSpawnCount = (unsigned int)spawnCount;
					phase = (float)phaseSpawnCount * spawnStep;
#ifdef XWA_MODERN
					float preciseSpawnOffset[3];
					preciseSpawnOffset[2] = newParticle->vel.z - phase * sourceVelocity.z;
#endif
					if (!effect->randomDiscEnabled) {
						newParticle->world.x =
							newParticle->vel.x + effect->world.x - phase * sourceVelocity.x;
						newParticle->world.y =
							effect->world.y + newParticle->vel.y - phase * sourceVelocity.y;
#ifdef XWA_MODERN
						preciseSpawnOffset[0] = newParticle->vel.x - phase * sourceVelocity.x;
						preciseSpawnOffset[1] = newParticle->vel.y - phase * sourceVelocity.y;
#endif
					} else {
						float angle;

						angle = Particle_RandSignedUnitFloat() * 6.2831845f;
						newParticle->world.x = (float)-sin(angle);
						newParticle->world.y = (float)cos(angle);
						newParticle->world.x *= effect->randomDiscRadius;
						newParticle->world.x = newParticle->vel.x + effect->world.x -
											   phase * sourceVelocity.x + newParticle->world.x;
						newParticle->world.y *= effect->randomDiscRadius;
						newParticle->world.y = effect->world.y + newParticle->vel.y -
											   phase * sourceVelocity.y + newParticle->world.y;
						newParticle->world.z *= effect->randomDiscRadius;
#ifdef XWA_MODERN
						preciseSpawnOffset[0] = newParticle->world.x - effect->world.x;
						preciseSpawnOffset[1] = newParticle->world.y - effect->world.y;
#endif
					}
					newParticle->world.z = effect->world.z + newParticle->vel.z - phase * sourceVelocity.z;
#ifdef XWA_MODERN
					if (effect->useAttachedTransform)
						Particle_ModernSetSpawnPoint(newParticle, effect, preciseSpawnOffset);
#endif

					newParticle->vel.x = newParticle->vel.x * 30.0f;
					newParticle->vel.y = newParticle->vel.y * 30.0f;
					newParticle->vel.z = newParticle->vel.z * 30.0f;
					if (def->initialAgeRandomTicks) {
						newParticle->ageTicks = (int16_t)((uint16_t)GameRand2() % def->initialAgeRandomTicks);
					} else {
						newParticle->ageTicks = 0;
					}
					newParticle->argbColor = (uint32_t)(uintptr_t)&effect->colorStartA;
					newParticle->size =
						def->particleSizeRandom * Particle_RandSignedUnitFloat() + def->particleSizeBase;

					if (effect->particleSpawnCallback) {
						effect->particleSpawnCallback(newParticle, effect);
					}
					--spawnCount;
				} else {
					OutputDebugStringA("badparticle\n");
					spawnCount = 0;
				}
			}

			effect->spawnRemainder += (float)(unsigned int)spawnCount;
#ifdef XWA_MODERN
		}
#endif
	}
}

// FUNCTION: XWA 0x4C8410
void Particle_UpdateWorldEffects(void) {
	ParticleEffect* effect;
	ParticleEffect* prevEffect;

	effect = g_worldParticleEffects;
	prevEffect = NULL;
	while (effect != NULL) {
		ParticleEffect* nextEffect;

		if ((uint16_t)g_elapsedTicks != 0) {
			effect->ageTicks += (uint16_t)g_elapsedTicks;
		}
		effect->lastUpdateTime = g_gameTime;
		if (effect->ageTicks < effect->lifetimeTicks || effect->lifetimeTicks == -1) {
			Particle_UpdateEffect(effect);
			if (effect->particles != NULL) {
				Particle_DrawEffectBillboards(effect);
			}
			prevEffect = effect;
			effect = effect->next;
			continue;
		}

		nextEffect = effect->next;
		if (effect == g_worldParticleEffects) {
			g_worldParticleEffects = nextEffect;
		}
		if (prevEffect != NULL) {
			prevEffect->next = nextEffect;
		}

		if (effect->particleSpawnCallback || effect->particleFreeCallback) {
			ParticleRecord* particle;

			for (particle = effect->particles; particle != NULL; particle = particle->next) {
				ParticleEffect* childEffect;

				childEffect = particle->childEffects;
				while (childEffect != NULL) {
					ParticleEffect* nextChild;

					nextChild = childEffect->next;
					Particle_FreeEffectWithChildren(childEffect);
					childEffect = nextChild;
				}

				if (effect->particleFreeCallback) {
					effect->particleFreeCallback(particle);
				}
			}
		}

		Particle_FreeEffect(effect);
		effect = nextEffect;
	}
}

// FUNCTION: XWA 0x4C7F30
void Particle_DrawEffectBillboards(ParticleEffect* effect) {
	ParticleRecord* particle;

	if (effect->particleSpawnCallback) {
		for (particle = effect->particles; particle != NULL; particle = particle->next) {
			ParticleEffect* childEffect;

			childEffect = particle->childEffects;
			if (childEffect != NULL && childEffect->particles != NULL) {
				if (!childEffect->stretchedBillboard) {
					RenderBillboard_DrawSpriteFacingCamera(childEffect, childEffect->def->renderFlags);
				} else {
					RenderBillboard_DrawStretched(childEffect, childEffect->def->renderFlags);
				}
			}
		}
	}

	if (effect->useAttachedTransform) {
		if (!effect->stretchedBillboard) {
			RenderBillboard_DrawSpriteFacingCamera(effect, effect->def->renderFlags);
		} else {
			RenderBillboard_DrawStretched(effect, effect->def->renderFlags);
		}
		return;
	}

	if (g_filmPlaybackMode && g_filmOverlayActive == 1) {
		if (effect->objectIdx == g_players[g_localPlayer].objectIndex) {
			return;
		}
		if (!effect->stretchedBillboard) {
			RenderBillboard_DrawOriented(effect, effect->def->renderFlags);
		} else {
			RenderBillboard_DrawOrientedStretched(effect, effect->def->renderFlags);
		}
		return;
	}

	if (effect->objectIdx != g_players[g_localPlayer].objectIndex ||
		!g_players[g_localPlayer].viewState.externalCameraActive) {
		if (!effect->stretchedBillboard) {
			RenderBillboard_DrawOriented(effect, effect->def->renderFlags);
		} else {
			RenderBillboard_DrawOrientedStretched(effect, effect->def->renderFlags);
		}
	}
}

// FUNCTION: XWA 0x4C8820
void Particle_DrawObjectEffectsForCrt(uint16_t objectIdx) {
	ParticleEffect* effect;

	for (effect = g_objRenderState[objectIdx].particleEffects; effect != NULL; effect = effect->next) {
		Particle_DrawEffectBillboards(effect);
	}
}

// FUNCTION: XWA 0x4C8850
void Particle_UpdateObjectEffectsForCrt(uint16_t objectIdx) {
	ParticleEffect* prevEffect;
	ParticleEffect* effect;

	prevEffect = NULL;
	effect = g_objRenderState[objectIdx].particleEffects;
	while (effect != NULL) {
		ParticleEffect* nextEffect;

		if ((uint16_t)g_elapsedTicks != 0) {
			effect->ageTicks += (uint16_t)g_elapsedTicks;
		}
		effect->lastUpdateTime = g_gameTime;
		if (effect->ageTicks < effect->lifetimeTicks || effect->lifetimeTicks == -1) {
			Particle_UpdateEffect(effect);
			Particle_DrawEffectBillboards(effect);
			prevEffect = effect;
			effect = effect->next;
			continue;
		}

		nextEffect = effect->next;
		if (effect == g_objRenderState[objectIdx].particleEffects) {
			g_objRenderState[objectIdx].particleEffects = nextEffect;
		}
		if (prevEffect != NULL) {
			prevEffect->next = nextEffect;
		}

		if (effect->particleSpawnCallback || effect->particleFreeCallback) {
			ParticleRecord* particle;

			for (particle = effect->particles; particle != NULL; particle = particle->next) {
				ParticleEffect* childEffect;

				childEffect = particle->childEffects;
				while (childEffect != NULL) {
					ParticleEffect* nextChild;

					nextChild = childEffect->next;
					Particle_FreeEffectWithChildren(childEffect);
					childEffect = nextChild;
				}

				if (effect->particleFreeCallback) {
					effect->particleFreeCallback(particle);
				}
			}
		}

		Particle_FreeEffect(effect);
		effect = nextEffect;
	}
}

// FUNCTION: XWA 0x4C8500
void Particle_FreeAllEffects(void) {
	ParticleEffect* effect;
	uint32_t objectIdx;

	effect = g_worldParticleEffects;
	if (effect) {
		do {
			ParticleEffect* nextEffect;

			nextEffect = effect->next;
			if (effect == g_worldParticleEffects) {
				g_worldParticleEffects = nextEffect;
			}

			if (effect->particleSpawnCallback || effect->particleFreeCallback) {
				ParticleRecord* particle;

				particle = effect->particles;
				if (particle) {
					do {
						ParticleEffect* childEffect;

						childEffect = particle->childEffects;
						if (childEffect) {
							do {
								ParticleEffect* nextChild;

								nextChild = childEffect->next;
								Particle_FreeEffectWithChildren(childEffect);
								childEffect = nextChild;
							} while (childEffect);
						}

						if (effect->particleFreeCallback) {
							effect->particleFreeCallback(particle);
						}
						particle = particle->next;
					} while (particle);
				}
			}

			Particle_FreeEffect(effect);
			effect = nextEffect;
		} while (effect);
	}

	objectIdx = g_activeRegionObjectSlotStart;
	while ((uint16_t)objectIdx < g_regionStaticObjectSlotEnd) {
		ParticleEffect* objectEffect;

		objectEffect = g_objRenderState[(uint16_t)objectIdx].particleEffects;
		if (objectEffect) {
			do {
				ParticleEffect* nextEffect;

				nextEffect = objectEffect->next;
				if ((uintptr_t)objectEffect->particleSpawnCallback |
					(uintptr_t)objectEffect->particleFreeCallback) {
					ParticleRecord* particle;

					particle = objectEffect->particles;
					if (particle) {
						do {
							if (particle->childEffects) {
								Particle_FreeEffectListWithChildren(particle->childEffects);
							}

							if (objectEffect->particleFreeCallback) {
								objectEffect->particleFreeCallback(particle);
							}
							particle = particle->next;
						} while (particle);
					}
				}

				Particle_FreeEffect(objectEffect);
				objectEffect = nextEffect;
			} while (objectEffect);
		}
		g_objRenderState[(uint16_t)objectIdx].particleEffects = NULL;
		++objectIdx;
	}
}

// FUNCTION: XWA 0x4C8630
void Particle_UpdateObjectEffects(void) {
	uint32_t objectIdx;

	for (objectIdx = g_activeRegionObjectSlotStart; objectIdx < g_regionStaticObjectSlotEnd; ++objectIdx) {
		ParticleEffect* effect;

		effect = g_objRenderState[objectIdx].particleEffects;
		if (g_objectTable[objectIdx].objectType != OBJ_None) {
			ParticleEffect* prevEffect;

			if (effect != NULL) {
				prevEffect = NULL;
				while (effect != NULL) {
					ParticleEffect* nextEffect;

					if ((uint16_t)g_elapsedTicks != 0) {
						effect->ageTicks += (uint16_t)g_elapsedTicks;
					}
					effect->lastUpdateTime = g_gameTime;
					if (effect->ageTicks < effect->lifetimeTicks || effect->lifetimeTicks == -1) {
						if (g_objRenderState[objectIdx].drawnThisFrame) {
							Particle_UpdateEffect(effect);
							Particle_DrawEffectBillboards(effect);
						}
						prevEffect = effect;
						effect = effect->next;
						continue;
					}

					nextEffect = effect->next;
					if (effect == g_objRenderState[objectIdx].particleEffects) {
						g_objRenderState[objectIdx].particleEffects = nextEffect;
					}
					if (prevEffect != NULL) {
						prevEffect->next = nextEffect;
					}

					if (effect->particleSpawnCallback || effect->particleFreeCallback) {
						ParticleRecord* particle;

						for (particle = effect->particles; particle != NULL; particle = particle->next) {
							ParticleEffect* childEffect;

							childEffect = particle->childEffects;
							while (childEffect != NULL) {
								ParticleEffect* nextChild;

								nextChild = childEffect->next;
								Particle_FreeEffectWithChildren(childEffect);
								childEffect = nextChild;
							}

							if (effect->particleFreeCallback) {
								effect->particleFreeCallback(particle);
							}
						}
					}

					Particle_FreeEffect(effect);
					effect = nextEffect;
				}
			}
		} else if (effect != NULL) {
			ParticleEffect* objectEffect;

			objectEffect = g_objRenderState[(uint16_t)objectIdx].particleEffects;
			while (objectEffect != NULL) {
				ParticleEffect* nextEffect;

				nextEffect = objectEffect->next;
				if (objectEffect->particleSpawnCallback || objectEffect->particleFreeCallback) {
					ParticleRecord* particle;

					for (particle = objectEffect->particles; particle != NULL; particle = particle->next) {
						if (particle->childEffects != NULL) {
							Particle_FreeEffectListWithChildren(particle->childEffects);
						}
						if (objectEffect->particleFreeCallback) {
							objectEffect->particleFreeCallback(particle);
						}
					}
				}
				Particle_FreeEffect(objectEffect);
				objectEffect = nextEffect;
			}
			g_objRenderState[(uint16_t)objectIdx].particleEffects = NULL;
		}
	}
}

// FUNCTION: XWA 0x4CC290
void Particle_ResetPools(void) {
	int idx;

	/* Rebuild the 100-record aux block free list, linking each block to the
	   next and pointing it at its slice of the record pool. The final block is
	   linked to NULL after the loop. */
	g_particleAuxBlockFreeList100 = g_particleAuxBlockPool100;
	for (idx = 0; idx < PARTICLE_POOL100_BLOCK_COUNT - 1; ++idx) {
		g_particleAuxBlockPool100[idx].next = &g_particleAuxBlockPool100[idx + 1];
		g_particleAuxBlockPool100[idx].records = g_particleRecordPool100[idx];
	}
	g_particleAuxBlockPool100[PARTICLE_POOL100_BLOCK_COUNT - 1].records =
		g_particleRecordPool100[PARTICLE_POOL100_BLOCK_COUNT - 1];
	g_particleAuxBlockPool100[PARTICLE_POOL100_BLOCK_COUNT - 1].next = NULL;

	g_particleAuxBlockFreeList50 = g_particleAuxBlockPool50;
	for (idx = 0; idx < PARTICLE_POOL50_BLOCK_COUNT - 1; ++idx) {
		g_particleAuxBlockPool50[idx].next = &g_particleAuxBlockPool50[idx + 1];
		g_particleAuxBlockPool50[idx].records = g_particleRecordPool50[idx];
	}
	g_particleAuxBlockPool50[PARTICLE_POOL50_BLOCK_COUNT - 1].next = NULL;
	g_particleAuxBlockPool50[PARTICLE_POOL50_BLOCK_COUNT - 1].records =
		g_particleRecordPool50[PARTICLE_POOL50_BLOCK_COUNT - 1];

	g_particleAuxBlockFreeList25 = g_particleAuxBlockPool25;
	for (idx = 0; idx < PARTICLE_POOL25_BLOCK_COUNT - 1; ++idx) {
		g_particleAuxBlockPool25[idx].next = &g_particleAuxBlockPool25[idx + 1];
		g_particleAuxBlockPool25[idx].records = g_particleRecordPool25[idx];
	}
	g_particleAuxBlockPool25[PARTICLE_POOL25_BLOCK_COUNT - 1].next = NULL;
	g_particleAuxBlockPool25[PARTICLE_POOL25_BLOCK_COUNT - 1].records =
		g_particleRecordPool25[PARTICLE_POOL25_BLOCK_COUNT - 1];

	g_particleEffectActiveCount = 0;
	for (idx = 0; idx < PARTICLE_EFFECT_POOL_COUNT - 1; ++idx) {
		g_particleEffectPool[idx].next = &g_particleEffectPool[idx + 1];
		g_particleEffectPool[idx].def = NULL;
		g_particleEffectPool[idx].particleBuffer = NULL;
		g_particleEffectPool[idx].auxBuffer = NULL;
	}
	g_particleEffectPool[PARTICLE_EFFECT_POOL_COUNT - 1].next = NULL;
	g_particleEffectPool[PARTICLE_EFFECT_POOL_COUNT - 1].def = NULL;
	g_particleEffectPool[PARTICLE_EFFECT_POOL_COUNT - 1].particleBuffer = NULL;
	g_particleEffectPool[PARTICLE_EFFECT_POOL_COUNT - 1].auxBuffer = NULL;
	g_particleEffectFreeList = g_particleEffectPool;
}

// FUNCTION: XWA 0x4CC3A0
ParticleEffect* Particle_AllocEffect(int effectType) {
	ParticleEffect* effect;
	ParticleRecord* records;
	ParticleAuxBlockRef* auxBuffer;
	int lastRecordIdx;

	effect = g_particleEffectFreeList;
	if (effect) {
#ifdef XWA_MODERN
		ParticleModernState* modernState = &g_particleEffectModern[effect - g_particleEffectPool];
		modernState->snapshotId = Particle_NextSnapshotId();
		modernState->point.valid = 0;
		modernState->pendingEmissionTicks = 0;
#endif
		g_particleEffectFreeList = effect->next;
		effect->next = NULL;
		++g_particleEffectActiveCount;

		switch (effectType) {
			case 0:
				Particle_InitEffectType0(effect);
				break;
			case 3:
				Particle_InitEffectType3(effect);
				break;
			case 1:
				Particle_InitEffectType1(effect);
				break;
			case 2:
				Particle_InitEffectType2(effect);
				break;
			case 4:
				Particle_InitEffectType4(effect);
				break;
			case 5:
				Particle_InitEffectType5(effect);
				break;
			case 6:
				Particle_InitEffectType6(effect);
				break;
			case 7:
				Particle_InitEffectType7(effect);
				break;
			case 8:
				Particle_InitEffectType8(effect);
				break;
			case 9:
				Particle_InitEffectType9(effect);
				break;
			case 10:
				Particle_InitEffectType10(effect);
				break;
			case 11:
				Particle_InitEffectType11(effect);
				break;
			case 12:
				Particle_InitEffectType12(effect);
				break;
			default:
				break;
		}

		records = NULL;
		switch (effect->auxBufferKind) {
			case 0:
				if (g_particleAuxBlockFreeList100) {
					records = g_particleAuxBlockFreeList100->records;
					effect->auxBuffer = g_particleAuxBlockFreeList100;
					g_particleAuxBlockFreeList100 = g_particleAuxBlockFreeList100->next;
				}
				break;
			case 1:
				if (g_particleAuxBlockFreeList50) {
					records = g_particleAuxBlockFreeList50->records;
					effect->auxBuffer = g_particleAuxBlockFreeList50;
					g_particleAuxBlockFreeList50 = g_particleAuxBlockFreeList50->next;
				}
				break;
			case 2:
				if (g_particleAuxBlockFreeList25) {
					records = g_particleAuxBlockFreeList25->records;
					effect->auxBuffer = g_particleAuxBlockFreeList25;
					g_particleAuxBlockFreeList25 = g_particleAuxBlockFreeList25->next;
				}
				break;
			default:
				OutputDebugStringA("BADBADMORE\n");
				break;
		}

		auxBuffer = effect->auxBuffer;
		effect->particleBuffer = records;
		if (auxBuffer) {
			effect->freeParticles = records;
			lastRecordIdx = 0;
			if (effect->maxParticles - 1 > 0) {
				int recordIdx;
				int remainingLinks;

				remainingLinks = effect->maxParticles - 1;
				recordIdx = 0;
				lastRecordIdx = remainingLinks;
				do {
					effect->freeParticles[recordIdx].childEffects = NULL;
					effect->freeParticles[recordIdx].next = &effect->freeParticles[recordIdx + 1];
					++recordIdx;
					--remainingLinks;
				} while (remainingLinks);
			}

			effect->freeParticles[lastRecordIdx].next = NULL;
			effect->freeParticles[lastRecordIdx].childEffects = NULL;
			effect->particles = NULL;

			return effect;
		}
	}

	return NULL;
}

// FUNCTION: XWA 0x4CC560
void Particle_FreeEffect(ParticleEffect* effect) {
	if (effect->auxBuffer) {
		switch (effect->auxBufferKind) {
			case 0:
				effect->auxBuffer->next = g_particleAuxBlockFreeList100;
				g_particleAuxBlockFreeList100 = effect->auxBuffer;
				break;

			case 1:
				effect->auxBuffer->next = g_particleAuxBlockFreeList50;
				g_particleAuxBlockFreeList50 = effect->auxBuffer;
				break;

			case 2:
				effect->auxBuffer->next = g_particleAuxBlockFreeList25;
				g_particleAuxBlockFreeList25 = effect->auxBuffer;
				break;

			default:
				OutputDebugStringA("BADBADBAD\n");
				break;
		}

		effect->particleBuffer = NULL;
		effect->auxBuffer = NULL;
	}

	effect->next = g_particleEffectFreeList;
	g_particleEffectFreeList = effect;
	--g_particleEffectActiveCount;
}

// FUNCTION: XWA 0x4C89F0
void Particle_FreeEffectWithChildren(ParticleEffect* effect) {
	ParticleRecord* particle;

	if (effect->particleSpawnCallback || effect->particleFreeCallback) {
		for (particle = effect->particles; particle; particle = particle->next) {
			ParticleEffect* childEffect = particle->childEffects;

			while (childEffect) {
				ParticleEffect* nextChild = childEffect->next;

				Particle_FreeEffectWithChildren(childEffect);
				childEffect = nextChild;
			}

			if (effect->particleFreeCallback) {
				effect->particleFreeCallback(particle);
			}
		}
	}

	Particle_FreeEffect(effect);
}

// FUNCTION: XWA 0x4C8A50
void Particle_FreeEffectListWithChildren(ParticleEffect* effectList) {
	ParticleEffect* effect = effectList;
	ParticleRecord* particle;

	while (effect) {
		ParticleEffect* nextEffect = effect->next;

		if (effect->particleSpawnCallback || effect->particleFreeCallback) {
			for (particle = effect->particles; particle; particle = particle->next) {
				if (particle->childEffects) {
					Particle_FreeEffectListWithChildren(particle->childEffects);
				}

				if (effect->particleFreeCallback) {
					effect->particleFreeCallback(particle);
				}
			}
		}

		Particle_FreeEffect(effect);
		effect = nextEffect;
	}
}

// FUNCTION: XWA 0x4C8960
void Particle_FreeObjectEffects(uint16_t objIdx) {
	ParticleEffect* effect;

	effect = g_objRenderState[objIdx].particleEffects;
	while (effect) {
		ParticleEffect* nextEffect;

		nextEffect = effect->next;
		if (effect->particleSpawnCallback || effect->particleFreeCallback) {
			ParticleRecord* particle;

			particle = effect->particles;
			while (particle) {
				if (particle->childEffects) {
					Particle_FreeEffectListWithChildren(particle->childEffects);
				}

				if (effect->particleFreeCallback) {
					effect->particleFreeCallback(particle);
				}

				particle = particle->next;
			}
		}

		Particle_FreeEffect(effect);
		effect = nextEffect;
	}

	g_objRenderState[objIdx].particleEffects = NULL;
}

// FUNCTION: XWA 0x4CB710
void Particle_AppendObjectEffectPointLights(uint16_t objectIdx) {
	int outLightCount;
	ParticleEffect* effect;

	outLightCount = g_objectPointLightCount;
	effect = g_objRenderState[objectIdx].particleEffects;
	while (effect) {
		PointLight* pointLight;

		if (outLightCount >= XWA_OBJECT_POINT_LIGHT_COUNT) {
			break;
		}

		if (effect->effectType != 1) {
			pointLight = &g_objectPointLights[outLightCount];
			pointLight->fixed.x = (int)effect->localOffset.x;
			pointLight->fixed.y = (int)effect->localOffset.y;
			pointLight->fixed.z = (int)effect->localOffset.z;
			pointLight->intensity = 125.0f;
			pointLight->colorR = 1.0f;
			pointLight->colorG = 1.0f;
			pointLight->colorB = 0.75f;
			++outLightCount;
		}

		effect = effect->next;
	}

	g_objectPointLightCount = outLightCount;
}

// FUNCTION: XWA 0x4CC5F0
ParticleRecord* Particle_AllocRecord(ParticleEffect* effect) {
	ParticleRecord* particle = NULL;

	++g_particleRecordAllocAttemptCount;
	if ((unsigned int)effect->particleCount < (unsigned int)effect->maxParticles) {
		ParticleRecord* freeParticle = effect->freeParticles;

		if (freeParticle) {
			ParticleRecord* nextFreeParticle;
			ParticleRecord* oldParticleHead;

			particle = freeParticle;
#ifdef XWA_MODERN
			ParticleModernState* modernState = Particle_ModernRecordState(particle);
			if (modernState) {
				modernState->snapshotId = Particle_NextSnapshotId();
				modernState->point.valid = 0;
			}
#endif
			nextFreeParticle = particle->next;
			effect->freeParticles = nextFreeParticle;
			oldParticleHead = effect->particles;
			effect->particles = particle;
			particle->next = oldParticleHead;
			effect->particleCount = effect->particleCount + 1;
			particle->childEffects = NULL;
		}
	}

	return particle;
}

#ifdef XWA_MODERN
uint32_t Particle_SnapshotEffectId(const ParticleEffect* effect) {
	const ParticleModernState* state = Particle_ModernEffectState(effect);
	return state ? state->snapshotId : 0;
}

uint32_t Particle_SnapshotRecordId(const ParticleRecord* particle) {
	const ParticleModernState* state = Particle_ModernRecordState(particle);
	return state ? state->snapshotId : 0;
}

static int Particle_SnapshotPoint(const ParticleModernState* state, int32_t base[3], float offset[3]) {
	if (!state || !state->point.valid)
		return 0;
	for (int i = 0; i < 3; i++) {
		base[i] = state->point.base[i];
		offset[i] = state->point.offset[i];
	}
	return 1;
}

int Particle_SnapshotEffectPoint(const ParticleEffect* effect, int32_t base[3], float offset[3]) {
	return Particle_SnapshotPoint(Particle_ModernEffectState(effect), base, offset);
}

int Particle_SnapshotRecordPoint(const ParticleRecord* particle, int32_t base[3], float offset[3]) {
	return Particle_SnapshotPoint(Particle_ModernRecordState(particle), base, offset);
}

void Particle_SetWorldEffectPreciseOrigin(ParticleEffect* effect, const int32_t world[3]) {
	ParticleModernState* state = Particle_ModernEffectState(effect);
	if (!state || !world)
		return;
	const float offset[3] = { 0.0f, 0.0f, 0.0f };
	Particle_ModernSetPoint(&state->point, world, offset);
}
#endif

// FUNCTION: XWA 0x4CC720
ObjectTrailPoint* ObjectTrail_AllocPoint(void) {
	RenderBatchPoolBlock* block;
	void* allocation;
	ObjectTrailPoint* point;
	ObjectTrailPoint** nextLink;

	point = g_objectTrailFreePoints;
	if (point == NULL) {
		int i;

		g_objectTrailFreePoints = (ObjectTrailPoint*)Memory_AllocTagged(
			RENDER_DATAPOOL_TAG, sizeof(ObjectTrailPoint) * OBJECT_TRAIL_POINT_BLOCK_CAPACITY);
		allocation = g_objectTrailFreePoints;
		block = (RenderBatchPoolBlock*)Memory_AllocTagged(RENDER_DATAPOOL_TAG, sizeof(RenderBatchPoolBlock));
		block->allocation = allocation;
		block->next = g_renderBatchBlocks;
		g_renderBatchBlocks = block;
		g_objectTrailPointPoolCount += OBJECT_TRAIL_POINT_BLOCK_CAPACITY;

		for (i = 0; i < OBJECT_TRAIL_POINT_BLOCK_CAPACITY; ++i) {
			g_objectTrailFreePoints[i].next = &g_objectTrailFreePoints[i + 1];
		}
		g_objectTrailFreePoints[OBJECT_TRAIL_POINT_BLOCK_CAPACITY - 1].next = NULL;
		point = g_objectTrailFreePoints;
	}

	nextLink = &g_objectTrailFreePoints->next;
	point = g_objectTrailFreePoints;
	g_objectTrailFreePoints = *nextLink;
	*nextLink = NULL;
	++g_objectTrailActivePointCount;
	return point;
}

// FUNCTION: XWA 0x4CC7C0
void ObjectTrail_FreePoint(ObjectTrailPoint* point) {
	point->next = g_objectTrailFreePoints;
	g_objectTrailFreePoints = point;
	--g_objectTrailActivePointCount;
}

// FUNCTION: XWA 0x4CC640
ObjectTrailEmitter* ObjectTrail_AllocEmitter(void) {
	RenderBatchPoolBlock* block;
	void* allocation;
	ObjectTrailEmitter* emitter;
	ObjectTrailEmitter** nextLink;

	emitter = g_objectTrailFreeEmitters;
	if (emitter == NULL) {
		int i;

		g_objectTrailFreeEmitters = (ObjectTrailEmitter*)Memory_AllocTagged(
			RENDER_DATAPOOL_TAG, sizeof(ObjectTrailEmitter) * OBJECT_TRAIL_EMITTER_BLOCK_CAPACITY);
		allocation = g_objectTrailFreeEmitters;
		block = (RenderBatchPoolBlock*)Memory_AllocTagged(RENDER_DATAPOOL_TAG, sizeof(RenderBatchPoolBlock));
		block->allocation = allocation;
		block->next = g_renderBatchBlocks;
		g_renderBatchBlocks = block;
		g_objectTrailEmitterPoolCount += OBJECT_TRAIL_EMITTER_BLOCK_CAPACITY;

		for (i = 0; i < OBJECT_TRAIL_EMITTER_BLOCK_CAPACITY; ++i) {
			g_objectTrailFreeEmitters[i].next = &g_objectTrailFreeEmitters[i + 1];
			g_objectTrailFreeEmitters[i].pointHead = NULL;
		}
		g_objectTrailFreeEmitters[OBJECT_TRAIL_EMITTER_BLOCK_CAPACITY - 1].next = NULL;
		emitter = g_objectTrailFreeEmitters;
	}

	nextLink = &g_objectTrailFreeEmitters->next;
	emitter = g_objectTrailFreeEmitters;
	g_objectTrailFreeEmitters = *nextLink;
	*nextLink = NULL;
	++g_objectTrailActiveEmitterCount;
	return emitter;
}

// FUNCTION: XWA 0x4CC6F0
ObjectTrailEmitter* ObjectTrail_FreeEmitter(ObjectTrailEmitter* emitter) {
	emitter->next = g_objectTrailFreeEmitters;
	g_objectTrailFreeEmitters = emitter;
	--g_objectTrailActiveEmitterCount;
	emitter->pointHead = NULL;
	return emitter;
}

// FUNCTION: XWA 0x4CBC60
void ObjectTrail_InitTorpedoEmitter(ObjectTrailEmitter* trail) {
	float texVRate;

	trail->animFrameCount = 0;
	trail->animRateScale = 1.0f;
	trail->lifetimeTicks = 125;
	trail->ageRate = 0.0080000004f;
	trail->alphaFadeStart = 0.2f;
	trail->alphaFadeRate = 1.25f;
	trail->startAlphaBias = -0.75f;
	trail->sourceModelExtent = (uint16_t)g_objectTypes[OBJ_WarheadTorpedo].maxBoundsExtent;
	trail->renderFlags = OBJECT_TRAIL_RENDER_FLAGS_NEAREST;
	if (g_bilinearEnabled) {
		trail->renderFlags = OBJECT_TRAIL_RENDER_FLAGS_BILINEAR;
	}

	trail->textureObjectType = (uint32_t)OBJ_TrailTextureGroup21000_Sprite000;
	trail->forwardOffset = -300;
	trail->argbColor = (unsigned int)-1;
	trail->ribbonWidth = 35.0f;
	FeDiskIo_SelectTextureFrame((uint16_t)trail->textureObjectType, 1u, 256);
	texVRate = 5.0f / (float)trail->lifetimeTicks;
	trail->curTexLevel = g_objectTypes[trail->textureObjectType].curTexLevel;
	trail->animTicksAccum = 0;
	trail->texVRate = texVRate;
}

// FUNCTION: XWA 0x4CBD10
void ObjectTrail_InitMagPulseEmitter(ObjectTrailEmitter* trail) {
	float texVRate;

	trail->animFrameCount = 0;
	trail->animRateScale = 1.0f;
	trail->lifetimeTicks = 125;
	trail->ageRate = 0.0080000004f;
	trail->alphaFadeStart = 0.2f;
	trail->alphaFadeRate = 1.25f;
	trail->startAlphaBias = -0.5f;
	trail->sourceModelExtent = (uint16_t)g_objectTypes[OBJ_WarheadTorpedo].maxBoundsExtent;
	trail->renderFlags = OBJECT_TRAIL_RENDER_FLAGS_NEAREST;
	if (g_bilinearEnabled) {
		trail->renderFlags = OBJECT_TRAIL_RENDER_FLAGS_BILINEAR;
	}

	trail->textureObjectType = (uint32_t)OBJ_TrailTextureGroup21005;
	trail->forwardOffset = -300;
	trail->argbColor = (unsigned int)-1;
	trail->ribbonWidth = 36.0f;
	FeDiskIo_SelectTextureFrame((uint16_t)trail->textureObjectType, 1u, 256);
	texVRate = 5.0f / (float)trail->lifetimeTicks;
	trail->curTexLevel = g_objectTypes[trail->textureObjectType].curTexLevel;
	trail->animTicksAccum = 0;
	trail->texVRate = texVRate;
}

// FUNCTION: XWA 0x4CBDC0
void ObjectTrail_InitIonPulseEmitter(ObjectTrailEmitter* trail) {
	float texVRate;

	trail->animFrameCount = 0;
	trail->animRateScale = 1.0f;
	trail->lifetimeTicks = 100;
	trail->ageRate = 0.0099999998f;
	trail->alphaFadeStart = 0.2f;
	trail->alphaFadeRate = 1.25f;
	trail->startAlphaBias = -0.5f;
	trail->sourceModelExtent = (uint16_t)g_objectTypes[OBJ_WarheadTorpedo].maxBoundsExtent;
	trail->renderFlags = OBJECT_TRAIL_RENDER_FLAGS_NEAREST;
	if (g_bilinearEnabled) {
		trail->renderFlags = OBJECT_TRAIL_RENDER_FLAGS_BILINEAR;
	}

	trail->textureObjectType = (uint32_t)OBJ_TrailTextureGroup21010;
	trail->forwardOffset = -300;
	trail->argbColor = (unsigned int)-1;
	trail->ribbonWidth = 35.0f;
	FeDiskIo_SelectTextureFrame((uint16_t)trail->textureObjectType, 1u, 256);
	texVRate = 5.0f / (float)trail->lifetimeTicks;
	trail->curTexLevel = g_objectTypes[trail->textureObjectType].curTexLevel;
	trail->animTicksAccum = 0;
	trail->texVRate = texVRate;
}

// FUNCTION: XWA 0x4CBE70
void ObjectTrail_InitMissileEmitter(ObjectTrailEmitter* trail) {
	float texVRate;

	trail->lifetimeTicks = 75;
	trail->ageRate = 0.013333334f;
	trail->alphaFadeStart = 0.2f;
	trail->alphaFadeRate = 1.25f;
	trail->startAlphaBias = 0.0f;
	trail->sourceModelExtent = (uint16_t)g_objectTypes[OBJ_WarheadMissile].maxBoundsExtent;
	trail->renderFlags = OBJECT_TRAIL_RENDER_FLAGS_NEAREST;
	if (g_bilinearEnabled) {
		trail->renderFlags = OBJECT_TRAIL_RENDER_FLAGS_BILINEAR;
	}

	trail->textureObjectType = (uint32_t)OBJ_TrailTextureGroup21020;
	trail->forwardOffset = -300;
	trail->argbColor = (unsigned int)-1;
	trail->ribbonWidth = 35.0f;
	FeDiskIo_SelectTextureFrame((uint16_t)trail->textureObjectType, 1u, 256);
	texVRate = 1.0f / (float)trail->lifetimeTicks;
	trail->curTexLevel = g_objectTypes[trail->textureObjectType].curTexLevel;
	trail->animFrameCount = 0;
	trail->animRateScale = 1.0f;
	trail->animTicksAccum = 0;
	trail->texVRate = texVRate;
}

// FUNCTION: XWA 0x4CBF20
void ObjectTrail_InitRocketEmitter(ObjectTrailEmitter* trail) {
	float texVRate;

	trail->lifetimeTicks = 175;
	trail->ageRate = 0.0057142857f;
	trail->alphaFadeStart = 0.2f;
	trail->alphaFadeRate = 1.25f;
	trail->startAlphaBias = 0.75f;
	trail->sourceModelExtent = (uint16_t)g_objectTypes[OBJ_WarheadMissile].maxBoundsExtent;
	trail->renderFlags = OBJECT_TRAIL_RENDER_FLAGS_NEAREST;
	if (g_bilinearEnabled) {
		trail->renderFlags = OBJECT_TRAIL_RENDER_FLAGS_BILINEAR;
	}

	trail->textureObjectType = (uint32_t)OBJ_TrailTextureGroup21020;
	trail->forwardOffset = -300;
	trail->argbColor = (unsigned int)-1;
	trail->ribbonWidth = 100.0f;
	FeDiskIo_SelectTextureFrame((uint16_t)trail->textureObjectType, 1u, 256);
	texVRate = 1.0f / (float)trail->lifetimeTicks;
	trail->curTexLevel = g_objectTypes[trail->textureObjectType].curTexLevel;
	trail->animFrameCount = 0;
	trail->animRateScale = 1.0f;
	trail->animTicksAccum = 0;
	trail->texVRate = texVRate;
}

// FUNCTION: XWA 0x4CBFD0
void ObjectTrail_InitAdvancedTorpedoEmitter(ObjectTrailEmitter* trail) {
	float texVRate;

	trail->lifetimeTicks = 125;
	trail->ageRate = 0.0080000004f;
	trail->alphaFadeStart = 0.2f;
	trail->alphaFadeRate = 1.25f;
	trail->startAlphaBias = 1.0f;
	trail->sourceModelExtent = (uint16_t)g_objectTypes[OBJ_WarheadAdvancedTorpedo].maxBoundsExtent;
	trail->renderFlags = OBJECT_TRAIL_RENDER_FLAGS_NEAREST;
	if (g_bilinearEnabled) {
		trail->renderFlags = OBJECT_TRAIL_RENDER_FLAGS_BILINEAR;
	}

	trail->textureObjectType = (uint32_t)OBJ_TrailTextureGroup21015;
	trail->forwardOffset = -300;
	trail->argbColor = (unsigned int)-1;
	trail->ribbonWidth = 35.0f;
	FeDiskIo_SelectTextureFrame((uint16_t)trail->textureObjectType, 1u, 256);
	texVRate = 1.0f / (float)trail->lifetimeTicks;
	trail->curTexLevel = g_objectTypes[trail->textureObjectType].curTexLevel;
	trail->animFrameCount = 0;
	trail->animRateScale = 1.0f;
	trail->animTicksAccum = 0;
	trail->texVRate = texVRate;
}

// FUNCTION: XWA 0x4CC080
void ObjectTrail_InitAdvancedMissileEmitter(ObjectTrailEmitter* trail) {
	float texVRate;

	trail->lifetimeTicks = 75;
	trail->ageRate = 0.013333334f;
	trail->alphaFadeStart = 0.2f;
	trail->alphaFadeRate = 1.25f;
	trail->startAlphaBias = 1.0f;
	trail->sourceModelExtent = (uint16_t)g_objectTypes[OBJ_WarheadAdvancedMissile].maxBoundsExtent;
	trail->renderFlags = OBJECT_TRAIL_RENDER_FLAGS_NEAREST;
	if (g_bilinearEnabled) {
		trail->renderFlags = OBJECT_TRAIL_RENDER_FLAGS_BILINEAR;
	}

	trail->textureObjectType = (uint32_t)OBJ_TrailTextureGroup21025;
	trail->forwardOffset = -300;
	trail->argbColor = (unsigned int)-1;
	trail->ribbonWidth = 35.0f;
	FeDiskIo_SelectTextureFrame((uint16_t)trail->textureObjectType, 1u, 256);
	texVRate = 1.0f / (float)trail->lifetimeTicks;
	trail->curTexLevel = g_objectTypes[trail->textureObjectType].curTexLevel;
	trail->animFrameCount = 0;
	trail->animRateScale = 1.0f;
	trail->animTicksAccum = 0;
	trail->texVRate = texVRate;
}

// FUNCTION: XWA 0x4CB8F0
ObjectTrailEmitter* ObjectTrail_CreateEmitter(uint16_t objectIdx, uint16_t objectType) {
	ObjectTrailEmitter* trail;

	trail = NULL;
	if (!g_useHardware3D || !g_trailsEnabled) {
		return NULL;
	}

	switch (objectType) {
		case OBJ_WarheadTorpedo:
			trail = ObjectTrail_AllocEmitter();
			trail->trailKind = 0;
			ObjectTrail_InitTorpedoEmitter(trail);
			break;

		case OBJ_WarheadMissile:
			trail = ObjectTrail_AllocEmitter();
			trail->trailKind = 1;
			ObjectTrail_InitMissileEmitter(trail);
			break;

		case OBJ_WarheadAdvancedTorpedo:
			trail = ObjectTrail_AllocEmitter();
			trail->trailKind = 3;
			ObjectTrail_InitAdvancedTorpedoEmitter(trail);
			break;

		case OBJ_WarheadAdvancedMissile:
			trail = ObjectTrail_AllocEmitter();
			trail->trailKind = 2;
			ObjectTrail_InitAdvancedMissileEmitter(trail);
			break;

		case OBJ_WarheadMagPulse:
			trail = ObjectTrail_AllocEmitter();
			trail->trailKind = 4;
			ObjectTrail_InitMagPulseEmitter(trail);
			break;

		case OBJ_WarheadIonPulse:
			trail = ObjectTrail_AllocEmitter();
			trail->trailKind = 5;
			ObjectTrail_InitIonPulseEmitter(trail);
			break;

		case OBJ_WarheadRocket:
			trail = ObjectTrail_AllocEmitter();
			trail->trailKind = 7;
			ObjectTrail_InitRocketEmitter(trail);
			break;

		default:
			break;
	}

	if (trail != NULL) {
		trail->objectIndex = objectIdx;
		trail->lastUpdateTime = g_gameTime;
		trail->pointCount = 0;
		trail->next = g_objRenderState[objectIdx].trailHead;
		g_objRenderState[objectIdx].trailHead = trail;
	}

	return trail;
}

// FUNCTION: XWA 0x4CBBF0
void ObjectTrail_FreeEmittersForObject(uint16_t objectIdx) {
	ObjectTrailEmitter* emitter;

	emitter = g_objRenderState[objectIdx].trailHead;
	while (emitter != NULL) {
		ObjectTrailEmitter* nextEmitter;
		ObjectTrailPoint* point;

		point = emitter->pointHead;
		nextEmitter = emitter->next;
		while (point != NULL) {
			ObjectTrailPoint* nextPoint;

			nextPoint = point->next;
			ObjectTrail_FreePoint(point);
			point = nextPoint;
		}

		emitter->pointCount = 0;
		emitter->pointHead = NULL;
		ObjectTrail_FreeEmitter(emitter);
		emitter = nextEmitter;
	}

	g_objRenderState[objectIdx].trailHead = NULL;
}

// FUNCTION: XWA 0x4CBA40
void ObjectTrail_Update(ObjectTrailEmitter* trail) {
	MobileObject* mobj;
	ObjectTrailPoint* point;
	ObjectTrailPoint* oldHead;
	float ageDelta;
	int offsetX;
	int offsetY;
	int offsetZ;

	mobj = g_objectTable[trail->objectIndex].mobj;
	point = ObjectTrail_AllocPoint();
	++trail->pointCount;

	offsetX = Math_MulQ15(mobj->moveX, trail->forwardOffset);
	offsetY = Math_MulQ15(mobj->moveY, trail->forwardOffset);
	offsetZ = Math_MulQ15(mobj->moveZ, trail->forwardOffset);

	point->world.x = (float)(offsetX + g_objectTable[trail->objectIndex].world_x);
	point->world.y = (float)(offsetY + g_objectTable[trail->objectIndex].world_y);
	point->world.z = (float)(offsetZ + g_objectTable[trail->objectIndex].world_z);
	point->spawnTime = g_gameTime;
	point->ageFade = 0.0f;

	oldHead = trail->pointHead;
	trail->pointHead = point;
	trail->animTicksAccum += (uint16_t)g_elapsedTicks;
	point->next = oldHead;
	point->texV = 0.0f;

	ageDelta = (float)(g_gameTime - trail->lastUpdateTime) * trail->ageRate;
	trail->lastUpdateTime = g_gameTime;

	point = oldHead;
	while (point != NULL) {
		int spawnTime;

		spawnTime = point->spawnTime;
		point->ageFade += ageDelta;
		point->texV = (float)(g_gameTime - spawnTime) * trail->texVRate;

		if (g_gameTime - spawnTime > trail->lifetimeTicks) {
			ObjectTrailPoint** tailLink;

			tailLink = &point->next;
			point = point->next;
			*tailLink = NULL;
			if (point == NULL) {
				return;
			}

			do {
				ObjectTrailPoint* next;

				next = point->next;
				++trail->pointCount;
				ObjectTrail_FreePoint(point);
				point = next;
			} while (point != NULL);
		} else {
			point = point->next;
		}
	}
}

// FUNCTION: XWA 0x4CB7B0
void ObjectTrail_RenderObjectTrails(void) {
	uint32_t objectIdx;

	objectIdx = g_activeRegionObjectSlotStart;
	if (objectIdx < g_regionStaticObjectSlotEnd) {
		do {
			ObjectTrailEmitter* trail;

			trail = g_objRenderState[objectIdx].trailHead;
			if (trail != NULL) {
				uint16_t objectType;

				objectType = g_objectTable[objectIdx].objectType;
				if (objectType != 0 && objectType >= OBJ_LaserRebel && objectType <= OBJ_NoAsset_307) {
					trail = g_objRenderState[objectIdx].trailHead;
					while (trail != NULL) {
						ObjectTrail_Update(trail);
						RenderBillboard_DrawObjectTrail(trail);
						trail = trail->next;
					}
				} else {
					// Inlined ObjectTrail_FreeEmittersForObject((uint16_t)objectIdx).
					unsigned int freeIdx;
					ObjectTrailEmitter* emitter;

					freeIdx = (uint16_t)objectIdx;
					emitter = g_objRenderState[freeIdx].trailHead;
					while (emitter != NULL) {
						ObjectTrailPoint* point;
						ObjectTrailEmitter* nextEmitter;

						point = emitter->pointHead;
						nextEmitter = emitter->next;
						while (point != NULL) {
							ObjectTrailPoint* nextPoint;

							nextPoint = point->next;
							ObjectTrail_FreePoint(point);
							point = nextPoint;
						}

						emitter->pointCount = 0;
						emitter->pointHead = NULL;
						ObjectTrail_FreeEmitter(emitter);
						emitter = nextEmitter;
					}

					g_objRenderState[freeIdx].trailHead = NULL;
				}
			}

			++objectIdx;
		} while (objectIdx < g_regionStaticObjectSlotEnd);
	}
}

// FUNCTION: XWA 0x4CB8C0
void ObjectTrail_DrawEmittersForObject(uint16_t objectIdx) {
	ObjectTrailEmitter* trail;

	trail = g_objRenderState[objectIdx].trailHead;
	while (trail != NULL) {
		RenderBillboard_DrawObjectTrail(trail);
		trail = trail->next;
	}
}

// FUNCTION: XWA 0x4CC7E0
RenderBatch* RenderBatch_Alloc(void) {
	RenderBatchPoolBlock* block;
	void* allocation;
	RenderBatch* batch;
	RenderBatch** nextLink;

	batch = g_renderBatchFreeList;
	if (batch == NULL) {
		int i;

		g_renderBatchFreeList = (RenderBatch*)Memory_AllocTagged(
			RENDER_DATAPOOL_TAG, sizeof(RenderBatch) * RENDER_BATCH_BLOCK_CAPACITY);
		allocation = g_renderBatchFreeList;
		block = (RenderBatchPoolBlock*)Memory_AllocTagged(RENDER_DATAPOOL_TAG, sizeof(RenderBatchPoolBlock));
		block->allocation = allocation;
		block->next = g_renderBatchBlocks;
		g_renderBatchBlocks = block;
		g_renderBatchPoolSize += RENDER_BATCH_BLOCK_CAPACITY;

		for (i = 0; i < RENDER_BATCH_BLOCK_CAPACITY; ++i) {
			g_renderBatchFreeList[i].next = &g_renderBatchFreeList[i + 1];
		}
		g_renderBatchFreeList[RENDER_BATCH_BLOCK_CAPACITY - 1].next = NULL;
		batch = g_renderBatchFreeList;
	}

	nextLink = &g_renderBatchFreeList->next;
	batch = g_renderBatchFreeList;
	g_renderBatchFreeList = *nextLink;
	*nextLink = NULL;
	++g_renderBatchInUse;
	batch->vertexCount = 0;
	batch->triCount = 0;
	return batch;
}

// FUNCTION: XWA 0x4CC8A0
void RenderBatch_Free(RenderBatch* batch) {
	batch->next = g_renderBatchFreeList;
	g_renderBatchFreeList = batch;
	--g_renderBatchInUse;
}

// FUNCTION: XWA 0x4CC130
void RenderBatch_FreeDataPools(void) {
	while (g_renderBatchBlocks != NULL) {
		RenderBatchPoolBlock* next;

		next = g_renderBatchBlocks->next;
		Memory_FreeTagged(RENDER_DATAPOOL_TAG, g_renderBatchBlocks->allocation);
		g_renderBatchBlocks->allocation = NULL;
		Memory_FreeTagged(RENDER_DATAPOOL_TAG, g_renderBatchBlocks);
		g_renderBatchBlocks = next;
	}

	g_engineGlowKnockoutFreeList = NULL;
	g_objectTrailFreeEmitters = NULL;
	g_objectTrailFreePoints = NULL;
	g_renderBatchFreeList = NULL;
}

// FUNCTION: XWA 0x4C6020
void RenderBatch_FreeDataPoolsThunk(void) { RenderBatch_FreeDataPools(); }

// FUNCTION: XWA 0x4CC1A0
EngineGlowKnockoutMark* EngineGlow_AllocKnockoutMark(void) {
	RenderBatchPoolBlock* block;
	void* allocation;
	EngineGlowKnockoutMark* mark;
	EngineGlowKnockoutMark** nextLink;

	mark = g_engineGlowKnockoutFreeList;
	if (mark == NULL) {
		int i;

		g_engineGlowKnockoutFreeList = (EngineGlowKnockoutMark*)Memory_AllocTagged(
			RENDER_DATAPOOL_TAG, sizeof(EngineGlowKnockoutMark) * ENGINE_GLOW_KNOCKOUT_BLOCK_CAPACITY);
		allocation = g_engineGlowKnockoutFreeList;
		block = (RenderBatchPoolBlock*)Memory_AllocTagged(RENDER_DATAPOOL_TAG, sizeof(RenderBatchPoolBlock));
		block->allocation = allocation;
		block->next = g_renderBatchBlocks;
		g_renderBatchBlocks = block;
		g_engineGlowKnockoutPoolCapacity += ENGINE_GLOW_KNOCKOUT_BLOCK_CAPACITY;

		for (i = 0; i < ENGINE_GLOW_KNOCKOUT_BLOCK_CAPACITY; ++i) {
			g_engineGlowKnockoutFreeList[i].next = &g_engineGlowKnockoutFreeList[i + 1];
		}
		g_engineGlowKnockoutFreeList[ENGINE_GLOW_KNOCKOUT_BLOCK_CAPACITY - 1].next = NULL;
		mark = g_engineGlowKnockoutFreeList;
	}

	nextLink = &g_engineGlowKnockoutFreeList->next;
	mark = g_engineGlowKnockoutFreeList;
	g_engineGlowKnockoutFreeList = *nextLink;
	mark->blastMark = NULL;
	*nextLink = NULL;
	++g_engineGlowKnockoutActiveCount;
	return mark;
}

// FUNCTION: XWA 0x4CC240
void EngineGlow_FreeKnockoutMark(EngineGlowKnockoutMark* mark) {
	mark->next = g_engineGlowKnockoutFreeList;
	g_engineGlowKnockoutFreeList = mark;
	--g_engineGlowKnockoutActiveCount;
}

// FUNCTION: XWA 0x4CC260
void EngineGlow_FreeKnockoutMarkList(EngineGlowKnockoutMark* markList) {
	EngineGlowKnockoutMark* mark;

	mark = markList;
	while (mark != NULL) {
		EngineGlowKnockoutMark* next;

		next = mark->next;
		mark->next = g_engineGlowKnockoutFreeList;
		g_engineGlowKnockoutFreeList = mark;
		--g_engineGlowKnockoutActiveCount;
		mark = next;
	}
}
