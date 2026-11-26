/*
 * Volume explosions (volume_explosions.h; docs/explosion_volume_plan.md, section 8).
 *
 * Each explosion is followed by its slot: its start on the game's clock, estimated when it's first seen from its
 * frame counter (the game advances it about every 64 ms), and a seed from the slot, the start and the type, which
 * picks its volume and its orientation. A film replays the same slots and clock, so it gets the same volumes and
 * orientations each time. A slot holds a new explosion when its type changes, its frame counter goes back, or it
 * wasn't seen for a while.
 */
#include "xwa_remaster/volume_explosions.h"

#include "aeron/aeron.h"
#include "aeron/log.h"
#include "aeron/scene/volume_effect.h"
#include "aeron/vfs.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VX_LOG "xwa.remaster"
#define VX_MAX_ASSETS 16
#define VX_DIR "flight/explosions"
/* The game ticks (4 ms) between two steps of an explosion's frame counter, about. */
#define VX_TICKS_PER_FRAME 16
/* A slot not seen for this many game ticks (1 s) holds a new explosion. */
#define VX_STALE_TICKS 250
#define VX_MAX_CANDIDATES 1024

typedef struct VxAsset {
	AeronVolumeEffectAsset* asset;
	char                    name[64];
	float                   extent; /* AeronVolumeEffect_Extent */
	float                   frame_seconds;
	int                     frames;
} VxAsset;

/* An explosion followed by its slot. */
typedef struct VxSlot {
	uint16_t type;
	uint8_t  valid, counter;
	int32_t  start_ticks, seen_ticks;
	uint32_t seed;
} VxSlot;

typedef struct VxCandidate {
	uint16_t slot;
	float    pos[3], half_size, distance;
} VxCandidate;

static struct {
	int      tried;
	VxAsset  assets[VX_MAX_ASSETS];
	int      asset_count;
	VxSlot*  slots;
	uint32_t slot_cap;
	int32_t  now_ticks;
	/* the frame's explosions, then the ones drawn as volumes (the nearest), by slot */
	VxCandidate candidates[VX_MAX_CANDIDATES];
	int         candidate_count, volume_count, sprite_count;
	uint8_t*    replaced; /* per slot: 1 drawn as a volume or ended */
	uint32_t    replaced_cap;
} g;

/* ---- the assets ---- */

static int vx_glob(void* user, const AeronVfsEntry* entry) {
	(void)user;
	if (g.asset_count >= VX_MAX_ASSETS || entry->is_directory)
		return 1;
	const size_t n = strlen(entry->name);
	if (n <= 7 || n - 7 >= sizeof g.assets[0].name || strcmp(entry->name + n - 7, ".volume") != 0)
		return 1;
	VxAsset* v = &g.assets[g.asset_count];
	memcpy(v->name, entry->name, n - 7);
	v->name[n - 7] = '\0';
	char yaml[160], volume[160];
	snprintf(yaml, sizeof yaml, "%s/%s.yaml", VX_DIR, v->name);
	snprintf(volume, sizeof volume, "%s/%s.volume", VX_DIR, v->name);
	v->asset = AeronVolumeEffect_Load(Aeron_GetVfs(), AERON_VFS_ROOT_MOD, yaml, volume);
	if (!v->asset) {
		Aeron_LogWarn(VX_LOG, "volume explosions: %s can't be loaded; it's skipped", volume);
		return 1;
	}
	v->extent        = AeronVolumeEffect_Extent(v->asset);
	v->frame_seconds = AeronVolumeEffect_FrameSeconds(v->asset);
	v->frames        = AeronVolumeEffect_FrameCount(v->asset);
	if (!(v->extent > 0.0f) || !(v->frame_seconds > 0.0f) || v->frames < 1) {
		Aeron_LogWarn(VX_LOG, "volume explosions: %s has no smoke; it's skipped", volume);
		AeronVolumeEffect_Release(v->asset);
		return 1;
	}
	++g.asset_count;
	return 1;
}

int XwaVolumeExplosions_Load(void) {
	if (g.tried)
		return g.asset_count;
	g.tried = 1;
	AeronVfs* vfs = Aeron_GetVfs();
	if (vfs && AeronVfs_Exists(vfs, AERON_VFS_ROOT_MOD, VX_DIR))
		(void)AeronVfs_Glob(vfs, AERON_VFS_ROOT_MOD, VX_DIR, "*.volume", AERON_VFS_GLOB_FILES | AERON_VFS_GLOB_CASE_INSENSITIVE, vx_glob,
							NULL);
	if (g.asset_count)
		Aeron_LogInfo(VX_LOG, "volume explosions: %d volume(s) loaded from the mod's %s", g.asset_count, VX_DIR);
	else
		Aeron_LogInfo(VX_LOG, "volume explosions: the mod has no volumes in %s", VX_DIR);
	return g.asset_count;
}

int XwaVolumeExplosions_AssetCount(void) {
	return g.asset_count;
}

const char* XwaVolumeExplosions_AssetName(int index) {
	return index >= 0 && index < g.asset_count ? g.assets[index].name : "";
}

void XwaVolumeExplosions_Shutdown(void) {
	for (int i = 0; i < g.asset_count; ++i)
		AeronVolumeEffect_Release(g.assets[i].asset);
	free(g.slots);
	free(g.replaced);
	memset(&g, 0, sizeof g);
}

/* ---- the frame's explosions ---- */

void XwaVolumeExplosions_Reset(void) {
	if (g.slots)
		memset(g.slots, 0, sizeof g.slots[0] * g.slot_cap);
}

static int vx_grow(void** p, uint32_t* cap, uint32_t need, size_t size) {
	if (need <= *cap)
		return 1;
	uint32_t n = *cap ? *cap : 256;
	while (n < need)
		n *= 2;
	void* grown = realloc(*p, size * n);
	if (!grown)
		return 0;
	memset((uint8_t*)grown + size * *cap, 0, size * (n - *cap));
	*p = grown, *cap = n;
	return 1;
}

static uint32_t vx_hash(uint32_t x) {
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

void XwaVolumeExplosions_Begin(const XwaSnapshot* snap) {
	g.now_ticks       = snap ? snap->game_time_ticks : 0;
	g.candidate_count = 0;
	g.volume_count = g.sprite_count = 0;
	if (g.replaced)
		memset(g.replaced, 0, g.replaced_cap);
}

void XwaVolumeExplosions_Add(const XwaFlightObject* f, const float scene_pos[3], float half_size, float distance) {
	if (!g.asset_count || !f || f->type_specific_0 == 0 || g.candidate_count >= VX_MAX_CANDIDATES ||
		!vx_grow((void**)&g.slots, &g.slot_cap, (uint32_t)f->slot + 1, sizeof *g.slots))
		return;
	/* a new explosion in the slot, or the one seen before */
	VxSlot* sl = &g.slots[f->slot];
	if (!sl->valid || sl->type != f->object_type || f->type_specific_0 < sl->counter || g.now_ticks - sl->seen_ticks > VX_STALE_TICKS ||
		g.now_ticks < sl->seen_ticks) {
		sl->valid       = 1;
		sl->type        = f->object_type;
		sl->start_ticks = g.now_ticks - (int32_t)(f->type_specific_0 - 1) * VX_TICKS_PER_FRAME;
		sl->seed        = vx_hash((uint32_t)f->slot * 0x9e3779b9u ^ vx_hash((uint32_t)sl->start_ticks / VX_TICKS_PER_FRAME) ^
								  (uint32_t)f->object_type * 0x85ebca6bu);
	}
	sl->counter    = f->type_specific_0;
	sl->seen_ticks = g.now_ticks;
	VxCandidate* c = &g.candidates[g.candidate_count++];
	c->slot        = f->slot;
	memcpy(c->pos, scene_pos, sizeof c->pos);
	c->half_size = half_size;
	c->distance  = distance;
}

static int vx_nearest_first(const void* a, const void* b) {
	const float x = ((const VxCandidate*)a)->distance, y = ((const VxCandidate*)b)->distance;
	return (x > y) - (x < y);
}

void XwaVolumeExplosions_Select(void) {
	qsort(g.candidates, (size_t)g.candidate_count, sizeof g.candidates[0], vx_nearest_first);
	g.volume_count = g.candidate_count < AERON_SCENE_MAX_VOLUME_EFFECTS ? g.candidate_count : AERON_SCENE_MAX_VOLUME_EFFECTS;
	g.sprite_count = g.candidate_count - g.volume_count;
	for (int i = 0; i < g.volume_count; ++i)
		if (vx_grow((void**)&g.replaced, &g.replaced_cap, (uint32_t)g.candidates[i].slot + 1, 1))
			g.replaced[g.candidates[i].slot] = 1;
}

int XwaVolumeExplosions_Replaces(uint16_t slot) {
	return slot < g.replaced_cap && g.replaced[slot];
}

/* A uniformly random rotation (w, x, y, z) from a seed (Shoemake). */
static void vx_random_rotation(uint32_t seed, float q[4]) {
	const float u1 = (float)(vx_hash(seed) >> 8) / 16777216.0f;
	const float u2 = (float)(vx_hash(seed + 1u) >> 8) / 16777216.0f * 6.28318531f;
	const float u3 = (float)(vx_hash(seed + 2u) >> 8) / 16777216.0f * 6.28318531f;
	const float a = sqrtf(1.0f - u1), b = sqrtf(u1);
	q[0] = b * cosf(u3), q[1] = a * sinf(u2), q[2] = a * cosf(u2), q[3] = b * sinf(u3);
}

int XwaVolumeExplosions_Submit(AeronScene3D* scene, float size, const float to_sun[3], const float sun[3]) {
	if (!scene || !g.volume_count)
		return 0;
	/* The key light is the light the volumes are fitted under, so the sun lights the smoke as it was baked to, and
	 * the point lights relative to it; the look is calibrated in the game later (the plan's step 7). */
	const float fitted = sun ? fmaxf(fmaxf(sun[0], sun[1]), sun[2]) : 0.0f;
	const float none[3] = { 0.0f, 0.0f, 0.0f }, up[3] = { 0.0f, 1.0f, 0.0f };
	float       color[3] = { 0.0f, 0.0f, 0.0f };
	for (int c = 0; c < 3 && fitted > 0.0f; ++c)
		color[c] = sun[c] / fitted;
	AeronScene_SetVolumeEffectSun(scene, fitted > 0.0f ? to_sun : up, fitted > 0.0f ? color : none);
	AeronSceneVolumeEffectLighting lighting = { .fitted_illuminance = fitted > 0.0f ? fitted : 1.0f,
												.point_lights       = 1.0f,
												.ambient            = 1.0f,
												.shadow_steps       = 0,
												.shadowed_lights    = 4,
												.weak_light         = 0.01f };
	AeronScene_SetVolumeEffectLighting(scene, &lighting);
	int added = 0;
	for (int i = 0; i < g.volume_count; ++i) {
		const VxCandidate* c  = &g.candidates[i];
		const VxSlot*      sl = &g.slots[c->slot];
		const VxAsset*     v  = &g.assets[sl->seed % (uint32_t)g.asset_count];
		/* the volume at its baked rate from the explosion's start; once it's over, nothing */
		const float time = (float)(g.now_ticks - sl->start_ticks) * (float)XWA_SNAP_GAME_TICK_SECONDS / v->frame_seconds;
		if (!(time >= 0.0f) || time >= (float)v->frames)
			continue;
		AeronSceneVolumeEffectDesc d = { .asset            = v->asset,
										 .time             = time,
										 .scale            = 2.0f * c->half_size * size / v->extent,
										 .smoke_brightness = 1.0f,
										 .id               = sl->seed };
		memcpy(d.position, c->pos, sizeof d.position);
		vx_random_rotation(sl->seed, d.rotation);
		added += AeronScene_AddVolumeEffect(scene, &d);
	}
	return added;
}

void XwaVolumeExplosions_FrameCounts(int* volumes, int* sprites) {
	if (volumes)
		*volumes = g.volume_count;
	if (sprites)
		*sprites = g.sprite_count;
}
