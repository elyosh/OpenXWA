/*
 * Six-way explosions (sixway_explosions.h).
 */
#include "xwa_remaster/sixway_explosions.h"

#include "aeron/aeron.h"
#include "aeron/log.h"
#include "aeron/vfs.h"
#include "xwa_runtime/models/explosion_volumes.h"

#include <stdlib.h>
#include <string.h>

#define SX_LOG "xwa.remaster"
#define SX_MAX 8
/* The game ticks (4 ms) between two steps of an explosion's frame counter. */
#define SX_TICKS_PER_FRAME 16
/* Two sightings whose frame counters imply starts this far apart (3 steps) are two explosions. The main slots step
 * every 15 or 16 ticks, so over a lifetime the estimate drifts by less. */
#define SX_SAME_START_TICKS 48
/* A slot not seen for this many game ticks (1 s) holds a new explosion. */
#define SX_STALE_TICKS 250

typedef struct SxSlot {
	uint16_t type;
	uint8_t  valid, counter;
	int32_t  start_ticks, seen_ticks;
	uint32_t seen_frame;
} SxSlot;

static struct {
	int                     tried;
	/* per explosions.yaml entry: its flipbook (NULL: not six-way, or it can't be loaded) */
	AeronSixwayEffectAsset* asset[SX_MAX];
	int                     count;
	SxSlot*                 slots;
	uint32_t                slot_cap;
	int32_t                 now_ticks;
	uint32_t effect_tick;
	int                     region;
	uint32_t                frame;
} g;

int XwaSixwayExplosions_Load(void) {
	if (g.tried)
		return g.count;
	g.tried = 1;
	for (int i = 0; i < XwaExplosionVolumes_Count() && i < SX_MAX; ++i) {
		const XwaExplosionVolume* e = XwaExplosionVolumes_At(i);
		if (!e->sixway)
			continue;
		/* another group may use the same flipbook */
		for (int k = 0; k < i && !g.asset[i]; ++k)
			if (XwaExplosionVolumes_At(k)->sixway && !strcmp(XwaExplosionVolumes_At(k)->volume, e->volume))
				g.asset[i] = g.asset[k];
		if (g.asset[i])
			continue;
		char path[160];
		XwaExplosionVolumes_SixwayPath(e, path, sizeof path);
		g.asset[i] = AeronSixwayEffect_Load(Aeron_GetVfs(), AERON_VFS_ROOT_MOD, path);
		if (!g.asset[i])
			Aeron_LogWarn(SX_LOG, "six-way explosions: %s can't be loaded; group %d isn't drawn", path, e->group);
		else
			++g.count;
	}
	if (g.count)
		Aeron_LogInfo(SX_LOG, "six-way explosions: %d flipbook(s) loaded", g.count);
	return g.count;
}

void XwaSixwayExplosions_Shutdown(void) {
	for (int i = 0; i < SX_MAX; ++i) {
		if (!g.asset[i])
			continue;
		for (int k = i + 1; k < SX_MAX; ++k)
			if (g.asset[k] == g.asset[i])
				g.asset[k] = NULL;
		AeronSixwayEffect_Release(g.asset[i]);
	}
	free(g.slots);
	memset(&g, 0, sizeof g);
}

void XwaSixwayExplosions_Reset(void) {
	if (g.slots)
		memset(g.slots, 0, sizeof g.slots[0] * g.slot_cap);
}

void XwaSixwayExplosions_Begin(int32_t now_ticks, uint32_t effect_tick, int region) {
	/* another region, or the game's time going back (a film rewound): what was seen no longer holds */
	if (region != g.region || now_ticks < g.now_ticks)
		XwaSixwayExplosions_Reset();
	g.region = region;
	g.now_ticks = now_ticks;
	g.effect_tick = effect_tick;
	++g.frame;
}

static int sx_grow(uint32_t need) {
	if (need <= g.slot_cap)
		return 1;
	uint32_t n = g.slot_cap ? g.slot_cap : 256;
	while (n < need)
		n *= 2;
	SxSlot* grown = realloc(g.slots, sizeof *grown * n);
	if (!grown)
		return 0;
	memset(grown + g.slot_cap, 0, sizeof *grown * (n - g.slot_cap));
	g.slots = grown, g.slot_cap = n;
	return 1;
}

int XwaSixwayExplosions_For(const XwaFlightObject* f, XwaSixwayExplosion* out) {
	if (!g.count || !f || f->genus != XWA_SNAP_GENUS_EXPLOSION || f->type_specific_0 == 0)
		return 0;
	const int group = XwaSnapshotExport_ModelTextureGroup(f->object_type);
	int       entry = -1;
	for (int i = 0; i < XwaExplosionVolumes_Count() && i < SX_MAX && entry < 0; ++i)
		if (XwaExplosionVolumes_At(i)->group == group)
			entry = i;
	if (entry < 0 || !g.asset[entry] || !sx_grow((uint32_t)f->slot + 1))
		return 0;
	const XwaExplosionVolume*     e = XwaExplosionVolumes_At(entry);
	const AeronSixwayEffectAsset* a = g.asset[entry];
	int32_t age_ticks;
	if (f->explosion != NULL) {
		/* the game's record: when it started */
		age_ticks = (int32_t)(g.effect_tick - f->explosion->start_tick);
	} else {
		SxSlot* sl = &g.slots[f->slot];
		if (sl->seen_frame != g.frame || !sl->valid) {
			/* The same explosion implies the same start. Another one in the slot starts a whole lifetime
			 * later, and only the explosions on screen are seen, so a slot can hold a new one without being
			 * seen empty. */
			const int32_t start = g.now_ticks - (int32_t)(f->type_specific_0 - 1) * SX_TICKS_PER_FRAME;
			const int32_t drift = start > sl->start_ticks ? start - sl->start_ticks : sl->start_ticks - start;
			const int same = sl->valid && sl->type == f->object_type && f->type_specific_0 >= sl->counter &&
							 drift <= SX_SAME_START_TICKS && g.now_ticks - sl->seen_ticks <= SX_STALE_TICKS;
			if (!same) {
				memset(sl, 0, sizeof *sl);
				sl->valid = 1;
				sl->type = f->object_type;
				sl->start_ticks = start;
			}
			sl->counter = f->type_specific_0;
			sl->seen_ticks = g.now_ticks;
			sl->seen_frame = g.frame;
		}
		age_ticks = g.now_ticks - sl->start_ticks;
	}
	out->asset            = a;
	out->time = (float)((double)age_ticks * XWA_SNAP_GAME_TICK_SECONDS) * e->speed;
	out->picture_over_box = AeronSixwayEffect_BoxSize(a) > 0.0f ? AeronSixwayEffect_PictureSize(a) / AeronSixwayEffect_BoxSize(a) : 1.0f;
	float extent = (float)f->instance_extent;
	if (f->source_object_type == XWA_SNAP_TYPE_SSD && f->object_type == XWA_SNAP_TYPE_EXPLOSION_2006) {
		int w = 0, h = 0, max_bounds = 0;
		if (XwaSnapshotExport_ModelTexFrame(f->object_type, f->type_specific_0, &w, &h, &max_bounds))
			extent = 65535.0f * (float)max_bounds / 2048.0f;
	}
	out->half_width = 0.5f * e->scale * extent * out->picture_over_box;
	return 1;
}
