/*
 * Volume explosions (volume_explosions.h).
 *
 * Each explosion is followed by its slot: its start on the game's clock, estimated when it's first seen from its
 * frame counter (the game advances it about every 64 ms), and a seed from the slot, the start and the type, which
 * picks its volume and its orientation. A film replays the same slots and clock, so it gets the same volumes and
 * orientations each time. A slot holds a new explosion when its type changes, its frame counter goes back, or it
 * wasn't seen for a while.
 *
 * A mod's explosions.yaml (explosion_volumes.h) gives each group listed its volume; the other groups keep their sprites.
 * Without it, every explosion picks one of the mod's volumes from its seed.
 *
 * With full_length, an explosion the game ends before its volume does (it was seen on the frame before and isn't
 * now, or its slot holds a new one) moves to a list of lingering explosions, which play on where it was last seen,
 * without moving, until their volume ends. Moving them on at the speed measured over their last frames made some
 * slide away as the camera approached. Another region of the camera, or the game's time going back, forgets them.
 */
#include "xwa_remaster/volume_explosions.h"

#include "aeron/aeron.h"
#include "aeron/log.h"
#include "aeron/scene/volume_effect.h"
#include "aeron/scene/world.h"
#include "aeron/vfs.h"
#include "xwa_runtime/models/explosion_volumes.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VX_LOG "xwa.remaster"
#define VX_MAX_ASSETS 48
#define VX_DIR "flight/explosions"
/* the volumes that the explosion effects use (explosion_layers.h) */
#define VX_EFFECTS_DIR "flight/effects/volumes"
/* The game ticks (4 ms) between two steps of an explosion's frame counter, about. */
#define VX_TICKS_PER_FRAME 16
/* A slot not seen for this many game ticks (1 s) holds a new explosion. */
#define VX_STALE_TICKS 250
#define VX_MAX_CANDIDATES 1024

typedef struct VxAsset {
	AeronVolumeEffectAsset* asset;
	char                    name[64];
	int named; /* loaded from VX_EFFECTS_DIR for an effect, so the classic explosions never pick it */
	float                   extent; /* AeronVolumeEffect_Extent */
	float                   frame_seconds;
	int                     frames;
} VxAsset;

/* An explosion followed by its slot: what makes it the same explosion from frame to frame, and where it was. */
typedef struct VxSlot {
	uint16_t type;
	uint8_t  valid, counter, asset;
	int32_t  start_ticks, seen_ticks;
	uint32_t seed, seen_frame;
	int32_t  world[3]; /* its position when last seen, in the game's world */
	float    half_size;
} VxSlot;

/* An explosion the game has ended while its volume (full_length) still plays, where it was last seen. */
typedef struct VxLinger {
	uint32_t seed;
	int32_t  start_ticks, world[3];
	float    half_size;
	int      asset;
} VxLinger;

/* An explosion to draw this frame: a live one by its slot, a lingering one (slot -1), or a volume layer of an
 * explosion effect (layer nonzero, slot -1). A volume layer gives its own frame and rotation. */
typedef struct VxCandidate {
	int32_t  slot;
	uint32_t layer;
	float frame, rotation[4];
	uint32_t seed;
	int32_t  start_ticks;
	int      asset;
	float    pos[3], half_size, distance;
	int      visible; /* some view sees it */
} VxCandidate;

#define VX_MAX_LINGER 256

static struct {
	int      tried;
	VxAsset  assets[VX_MAX_ASSETS];
	int      asset_count;
	/* with explosions.yaml: each entry's asset (-1: it can't be loaded) */
	int      entry_asset[VX_MAX_ASSETS];
	VxSlot*  slots;
	uint32_t slot_cap;
	int32_t  now_ticks;
	uint32_t frame;      /* counts the frames that draw explosions */
	int      region;     /* the camera's region; another one forgets everything */
	int      full_length;
	int32_t  origin_world[3];
	float    camera_local[3];
	float    frustums[8][5][4];
	int      views;
	float    size;
	VxLinger lingering[VX_MAX_LINGER];
	int      linger_count;
	/* the ids of the volume layers that Select kept, so they're drawn as volumes */
	uint32_t* layers_drawn;
	int layers_drawn_count, layers_drawn_cap;
	/* the frame's explosions, then the ones drawn as volumes (the nearest), by slot */
	VxCandidate candidates[VX_MAX_CANDIDATES];
	int         candidate_count, volume_count, lingering_count, sprite_count;
	uint8_t*    replaced; /* per slot: 1 drawn as a volume or ended, 2 also giving its volume's light */
	uint32_t    replaced_cap;
	float       sun[3], fitted; /* the last key light and fitted illuminance, for a debug display */
} g;

/* ---- the assets ---- */

/* Loads the mod's volume `name` from folder `dir`. Returns its index, or -1. */
static int vx_load_from(const char* dir, int named, const char* name, size_t n) {
	for (int i = 0; i < g.asset_count; ++i)
		if (g.assets[i].named == named && strlen(g.assets[i].name) == n &&
			strncmp(g.assets[i].name, name, n) == 0)
			return i;
	if (g.asset_count >= VX_MAX_ASSETS || n == 0 || n >= sizeof g.assets[0].name)
		return -1;
	VxAsset* v = &g.assets[g.asset_count];
	memcpy(v->name, name, n);
	v->name[n] = '\0';
	char yaml[160], volume[160];
	snprintf(yaml, sizeof yaml, "%s/%s.yaml", dir, v->name);
	snprintf(volume, sizeof volume, "%s/%s.volume", dir, v->name);
	v->named = named;
	v->asset = AeronVolumeEffect_Load(Aeron_GetVfs(), AERON_VFS_ROOT_MOD, yaml, volume);
	if (!v->asset) {
		Aeron_LogWarn(VX_LOG, "volume explosions: %s can't be loaded; it's skipped", volume);
		return -1;
	}
	v->extent        = AeronVolumeEffect_Extent(v->asset);
	v->frame_seconds = AeronVolumeEffect_FrameSeconds(v->asset);
	v->frames        = AeronVolumeEffect_FrameCount(v->asset);
	if (!(v->extent > 0.0f) || !(v->frame_seconds > 0.0f) || v->frames < 1) {
		Aeron_LogWarn(VX_LOG, "volume explosions: %s has no smoke; it's skipped", volume);
		AeronVolumeEffect_Release(v->asset);
		return -1;
	}
	return g.asset_count++;
}

static int vx_load(const char* name, size_t n) { return vx_load_from(VX_DIR, 0, name, n); }

int XwaVolumeExplosions_LoadNamed(const char* name) {
	return name ? vx_load_from(VX_EFFECTS_DIR, 1, name, strlen(name)) : -1;
}

const AeronVolumeEffectAsset* XwaVolumeExplosions_NamedAsset(const char* name) {
	for (int i = 0; name && i < g.asset_count; ++i)
		if (g.assets[i].named && strcmp(g.assets[i].name, name) == 0)
			return g.assets[i].asset;
	return NULL;
}

static int vx_named_index(const char* name) {
	for (int i = 0; name && i < g.asset_count; ++i)
		if (g.assets[i].named && strcmp(g.assets[i].name, name) == 0)
			return i;
	return -1;
}

static int vx_glob(void* user, const AeronVfsEntry* entry) {
	(void)user;
	const size_t n = strlen(entry->name);
	if (!entry->is_directory && n > 7 && strcmp(entry->name + n - 7, ".volume") == 0)
		(void)vx_load(entry->name, n - 7);
	return 1;
}

/* How many volumes the classic explosions can draw: those of explosions.yaml, or those in the mod's VX_DIR.
 */
static int vx_classic_count(void) {
	int n = 0;
	for (int i = 0; i < g.asset_count; ++i)
		n += !g.assets[i].named;
	return n;
}

int XwaVolumeExplosions_Load(void) {
	if (g.tried)
		return g.asset_count;
	g.tried = 1;
	AeronVfs* vfs = Aeron_GetVfs();
	if (XwaExplosionVolumes_Count() > 0) {
		/* the volumes explosions.yaml names */
		for (int i = 0; i < XwaExplosionVolumes_Count() && i < VX_MAX_ASSETS; ++i) {
			const XwaExplosionVolume* e = XwaExplosionVolumes_At(i);
			/* a six-way flipbook's group isn't a volume */
			g.entry_asset[i]            = e->sixway ? -1 : vx_load(e->volume, strlen(e->volume));
		}
	} else if (vfs && AeronVfs_Exists(vfs, AERON_VFS_ROOT_MOD, VX_DIR)) {
		(void)AeronVfs_Glob(vfs, AERON_VFS_ROOT_MOD, VX_DIR, "*.volume", AERON_VFS_GLOB_FILES | AERON_VFS_GLOB_CASE_INSENSITIVE, vx_glob,
							NULL);
	}
	if (vx_classic_count())
		Aeron_LogInfo(VX_LOG, "volume explosions: %d volume(s) loaded from the mod's %s", vx_classic_count(),
					  VX_DIR);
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
	free(g.layers_drawn);
	memset(&g, 0, sizeof g);
}

/* ---- the frame's explosions ---- */

void XwaVolumeExplosions_Reset(void) {
	if (g.slots)
		memset(g.slots, 0, sizeof g.slots[0] * g.slot_cap);
	g.linger_count = 0;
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

/* The volume an explosion of art group `group` draws, from its seed: its group's in explosions.yaml (-1: the group
 * keeps its sprites), else any of the mod's. */
static int vx_asset_for(int group, uint32_t seed) {
	if (XwaExplosionVolumes_Count() == 0) {
		/* pick one of the classic volumes; the effects' volumes are skipped */
		const int n = vx_classic_count();
		int pick = n ? (int)(seed % (uint32_t)n) : -1;
		for (int i = 0; pick >= 0 && i < g.asset_count; ++i)
			if (!g.assets[i].named && pick-- == 0)
				return i;
		return -1;
	}
	for (int i = 0; i < XwaExplosionVolumes_Count() && i < VX_MAX_ASSETS; ++i)
		if (XwaExplosionVolumes_At(i)->group == group)
			return g.entry_asset[i];
	return -1;
}

/* The volume's time, in its frames, at game tick `now` for an explosion that started at `start`. */
static float vx_time(const VxAsset* v, int32_t start, int32_t now) {
	return (float)(now - start) * (float)XWA_SNAP_GAME_TICK_SECONDS / v->frame_seconds;
}

/* An explosion the game ended, kept while its volume plays (full_length). */
static void vx_linger(const VxSlot* sl) {
	const VxAsset* v = &g.assets[sl->asset];
	if (!g.full_length || g.linger_count >= VX_MAX_LINGER || vx_time(v, sl->start_ticks, g.now_ticks) >= (float)v->frames)
		return;
	VxLinger* l    = &g.lingering[g.linger_count++];
	l->seed        = sl->seed;
	l->start_ticks = sl->start_ticks;
	memcpy(l->world, sl->world, sizeof l->world);
	l->half_size = sl->half_size;
	l->asset     = sl->asset;
}

void XwaVolumeExplosions_Begin(const XwaSnapshot* snap, const int32_t origin_world[3], const float camera_local[3], int full_length,
							   const float (*frustums)[5][4], int views, float size) {
	g.views = views < 0 ? 0 : views > 8 ? 8 : views;
	if (frustums)
		memcpy(g.frustums, frustums, sizeof g.frustums[0] * (size_t)g.views);
	g.size = size > 0.0f ? size : 1.0f;
	const int32_t now = snap ? snap->game_time_ticks : 0;
	const int     region = snap ? snap->flight_camera.region : -1;
	/* another region, or the game's time going back (a film rewound): what was seen no longer holds */
	if (region != g.region || now < g.now_ticks)
		XwaVolumeExplosions_Reset();
	if (!full_length)
		g.linger_count = 0;
	g.region      = region;
	g.full_length = full_length;
	g.now_ticks   = now;
	++g.frame;
	memcpy(g.origin_world, origin_world, sizeof g.origin_world);
	memcpy(g.camera_local, camera_local, sizeof g.camera_local);
	g.candidate_count = 0;
	g.volume_count = g.lingering_count = g.sprite_count = 0;
	g.layers_drawn_count = 0;
	if (g.replaced)
		memset(g.replaced, 0, g.replaced_cap);
}

void XwaVolumeExplosions_Skip(void) {
	g.layers_drawn_count = 0;
	XwaVolumeExplosions_Reset();
	g.candidate_count = 0;
	g.volume_count = g.lingering_count = g.sprite_count = 0;
	if (g.replaced)
		memset(g.replaced, 0, g.replaced_cap);
}

/* A candidate at world position `world`, with its distance to the camera and whether some view sees it. */
static void vx_candidate(int32_t slot, uint32_t seed, int32_t start, int asset, const int32_t world[3], float half_size) {
	if (g.candidate_count >= VX_MAX_CANDIDATES)
		return;
	VxCandidate* c    = &g.candidates[g.candidate_count++];
	memset(c, 0, sizeof *c);
	c->slot           = slot;
	c->seed           = seed;
	c->start_ticks    = start;
	c->asset          = asset;
	c->half_size   = half_size;
	AeronWorld_LocalI32(g.origin_world, world, c->pos);
	float d2 = 0.0f;
	for (int t = 0; t < 3; ++t)
		d2 += (c->pos[t] - g.camera_local[t]) * (c->pos[t] - g.camera_local[t]);
	c->distance = sqrtf(d2);
	/* seen by some view: a sphere around its largest smoke box, sized as Submit sizes it */
	const float radius = c->half_size * g.size * 1.7320508f;
	c->visible = g.views == 0;
	for (int v = 0; v < g.views && !c->visible; ++v) {
		int inside = 1;
		for (int p = 0; p < 5 && inside; ++p) {
			const float* pl = g.frustums[v][p];
			inside = pl[0] * c->pos[0] + pl[1] * c->pos[1] + pl[2] * c->pos[2] + pl[3] >= -radius;
		}
		c->visible = inside;
	}
}

void XwaVolumeExplosions_Add(const XwaFlightObject* f, float half_size) {
	if (!g.asset_count || !f || f->type_specific_0 == 0 || !(half_size > 0.0f) ||
		!vx_grow((void**)&g.slots, &g.slot_cap, (uint32_t)f->slot + 1, sizeof *g.slots))
		return;
	VxSlot*   sl   = &g.slots[f->slot];
	const int same = sl->valid && sl->type == f->object_type && f->type_specific_0 >= sl->counter &&
					 g.now_ticks - sl->seen_ticks <= VX_STALE_TICKS;
	if (!same) {
		/* a new explosion in the slot; the one before may still be playing */
		if (sl->valid && sl->seen_frame + 1 == g.frame)
			vx_linger(sl);
		memset(sl, 0, sizeof *sl);
		sl->valid       = 1;
		sl->type        = f->object_type;
		sl->start_ticks = g.now_ticks - (int32_t)(f->type_specific_0 - 1) * VX_TICKS_PER_FRAME;
		sl->seed        = vx_hash((uint32_t)f->slot * 0x9e3779b9u ^ vx_hash((uint32_t)sl->start_ticks / VX_TICKS_PER_FRAME) ^
								  (uint32_t)f->object_type * 0x85ebca6bu);
		const int asset = vx_asset_for(XwaSnapshotExport_ModelTextureGroup(f->object_type), sl->seed);
		if (asset < 0) {
			sl->valid = 0; /* it keeps its sprite */
			return;
		}
		sl->asset = (uint8_t)asset;
	}
	sl->counter    = f->type_specific_0;
	sl->seen_ticks = g.now_ticks;
	sl->seen_frame = g.frame;
	memcpy(sl->world, f->world_pos, sizeof sl->world);
	sl->half_size = half_size;
	vx_candidate(f->slot, sl->seed, sl->start_ticks, sl->asset, f->world_pos, half_size);
}

void XwaVolumeExplosions_AddLayer(uint32_t id, const char* name, const int32_t world[3], float half_size,
								  float frame, const float rotation[4]) {
	const int asset = vx_named_index(name);
	if (asset < 0 || id == 0 || !(half_size > 0.0f) || !(frame >= 0.0f) ||
		frame >= (float)g.assets[asset].frames)
		return;
	const int before = g.candidate_count;
	vx_candidate(-1, id, 0, asset, world, half_size);
	if (g.candidate_count == before)
		return;
	VxCandidate* c = &g.candidates[before];
	c->layer = id;
	c->frame = frame;
	memcpy(c->rotation, rotation, sizeof c->rotation);
}

int XwaVolumeExplosions_LayerDrawn(uint32_t id) {
	for (int i = 0; i < g.layers_drawn_count; ++i)
		if (g.layers_drawn[i] == id)
			return 1;
	return 0;
}

/* The ones some view sees first, the nearest first. */
static int vx_nearest_first(const void* a, const void* b) {
	const VxCandidate *p = a, *q = b;
	if (p->visible != q->visible)
		return q->visible - p->visible;
	return (p->distance > q->distance) - (p->distance < q->distance);
}

void XwaVolumeExplosions_Select(void) {
	/* The explosions seen on the frame before and not on this one: the game has ended them. Their volumes linger
	 * (full_length). */
	for (uint32_t i = 0; i < g.slot_cap; ++i) {
		VxSlot* sl = &g.slots[i];
		if (sl->valid && sl->seen_frame + 1 == g.frame)
			vx_linger(sl);
		if (sl->valid && sl->seen_frame != g.frame)
			sl->valid = 0;
	}
	/* the lingering volumes still playing */
	int kept = 0;
	for (int i = 0; i < g.linger_count; ++i) {
		const VxLinger* l = &g.lingering[i];
		if (vx_time(&g.assets[l->asset], l->start_ticks, g.now_ticks) >= (float)g.assets[l->asset].frames)
			continue;
		g.lingering[kept++] = *l;
		vx_candidate(-1, l->seed, l->start_ticks, l->asset, l->world, l->half_size);
	}
	g.linger_count = kept;
	qsort(g.candidates, (size_t)g.candidate_count, sizeof g.candidates[0], vx_nearest_first);
	g.volume_count = 0;
	g.sprite_count = 0;
	for (int i = 0; i < g.candidate_count; ++i) {
		const VxCandidate* c = &g.candidates[i];
		if (c->slot >= 0 && vx_grow((void**)&g.replaced, &g.replaced_cap, (uint32_t)c->slot + 1, 1))
			g.replaced[c->slot] = 2; /* its light comes from its volume, drawn or not */
		if (!c->visible)
			continue;
		if (g.volume_count >= AERON_SCENE_MAX_VOLUME_EFFECTS) {
			g.sprite_count += c->slot >= 0; /* a lingering one over the limit isn't drawn */
			continue;
		}
		/* the volumes are the first volume_count candidates: the sort put the seen ones first */
		++g.volume_count;
		if (c->layer) {
			if (g.layers_drawn_count >= g.layers_drawn_cap) {
				const int cap = g.layers_drawn_cap ? g.layers_drawn_cap * 2 : 64;
				uint32_t* grown = realloc(g.layers_drawn, sizeof *grown * (size_t)cap);
				if (grown)
					g.layers_drawn = grown, g.layers_drawn_cap = cap;
			}
			if (g.layers_drawn_count < g.layers_drawn_cap)
				g.layers_drawn[g.layers_drawn_count++] = c->layer;
		} else if (c->slot < 0) {
			++g.lingering_count;
		} else {
			g.replaced[c->slot] = 3;
		}
	}
}

int XwaVolumeExplosions_Replaces(uint16_t slot) {
	return slot < g.replaced_cap && g.replaced[slot] == 3;
}

int XwaVolumeExplosions_Lights(uint16_t slot) {
	return slot < g.replaced_cap && g.replaced[slot] >= 2;
}

/* A uniformly random rotation (w, x, y, z) from a seed (Shoemake). */
static void vx_random_rotation(uint32_t seed, float q[4]) {
	const float u1 = (float)(vx_hash(seed) >> 8) / 16777216.0f;
	const float u2 = (float)(vx_hash(seed + 1u) >> 8) / 16777216.0f * 6.28318531f;
	const float u3 = (float)(vx_hash(seed + 2u) >> 8) / 16777216.0f * 6.28318531f;
	const float a = sqrtf(1.0f - u1), b = sqrtf(u1);
	q[0] = b * cosf(u3), q[1] = a * sinf(u2), q[2] = a * cosf(u2), q[3] = b * sinf(u3);
}

void XwaVolumeExplosions_SetLighting(AeronScene3D* scene, const float to_sun[3], const float sun[3],
									 const XwaVolumeExplosionLight* light) {
	if (!scene)
		return;
	/* The sun's brightness is used as the light that the volumes were fitted under. So the sun lights the
	 * smoke as it was baked, and the point lights are relative to the sun. */
	const float fitted = sun ? fmaxf(fmaxf(sun[0], sun[1]), sun[2]) : 0.0f;
	const float none[3] = { 0.0f, 0.0f, 0.0f }, up[3] = { 0.0f, 1.0f, 0.0f };
	float       color[3] = { 0.0f, 0.0f, 0.0f };
	for (int c = 0; c < 3; ++c) {
		g.sun[c] = sun ? sun[c] : 0.0f;
		color[c] = fitted > 0.0f ? sun[c] / fitted * (light ? light->sun : 1.0f) : 0.0f;
	}
	/* smoke_lighting 2 lights the smoke twice as brightly: the fitted light is half the key light */
	const float smoke = light && light->smoke_lighting > 0.0f ? light->smoke_lighting : 1.0f;
	g.fitted = (fitted > 0.0f ? fitted : 1.0f) / smoke;
	for (int c = 0; c < 3; ++c)
		color[c] *= smoke;
	AeronScene_SetVolumeEffectSun(scene, fitted > 0.0f ? to_sun : up, fitted > 0.0f ? color : none);
	AeronScene_SetVolumeEffectBrightness(scene, light && light->brightness > 0.0f ? light->brightness : 1.0f);
	AeronSceneVolumeEffectLighting lighting = { .fitted_illuminance = g.fitted,
												.point_lights       = light ? light->point_lights : 1.0f,
												.ambient            = light ? light->ambient : 1.0f,
												.shadow_steps       = 0,
												.shadowed_lights    = 4,
												.weak_light         = 0.01f };
	AeronScene_SetVolumeEffectLighting(scene, &lighting);
}

int XwaVolumeExplosions_Submit(AeronScene3D* scene, float size) {
	if (!scene || !g.volume_count)
		return 0;
	int added = 0;
	for (int i = 0; i < g.volume_count; ++i) {
		const VxCandidate* c = &g.candidates[i];
		const VxAsset*     v = &g.assets[c->asset];
		/* the volume plays at its baked rate from the explosion's start, and a volume layer gives its own
		 * frame; once it's over, nothing is drawn */
		const float time = c->layer ? c->frame : vx_time(v, c->start_ticks, g.now_ticks);
		if (!(time >= 0.0f) || time >= (float)v->frames)
			continue;
		AeronSceneVolumeEffectDesc d = { .asset            = v->asset,
										 .time             = time,
										 .scale            = 2.0f * c->half_size * size / v->extent,
										 .smoke_lighting = 1.0f,
										 .id               = c->seed };
		memcpy(d.position, c->pos, sizeof d.position);
		if (c->layer)
			memcpy(d.rotation, c->rotation, sizeof d.rotation);
		else
			vx_random_rotation(c->seed, d.rotation);
		added += AeronScene_AddVolumeEffect(scene, &d);
	}
	return added;
}

void XwaVolumeExplosions_FrameCounts(int* volumes, int* lingering, int* sprites) {
	if (volumes)
		*volumes = g.volume_count;
	if (lingering)
		*lingering = g.lingering_count;
	if (sprites)
		*sprites = g.sprite_count;
}

void XwaVolumeExplosions_Lighting(float sun[3], float* fitted) {
	if (sun)
		memcpy(sun, g.sun, sizeof g.sun);
	if (fitted)
		*fitted = g.fitted;
}

int XwaVolumeExplosions_LightCount(void) {
	return g.candidate_count;
}

int XwaVolumeExplosions_LightAt(int index, float size, float pos[3], float rgb[3], float* radius) {
	if (index < 0 || index >= g.candidate_count)
		return 0;
	const VxCandidate* c    = &g.candidates[index];
	const VxAsset*     v    = &g.assets[c->asset];
	const float        time = vx_time(v, c->start_ticks, g.now_ticks);
	float              r    = 0.0f;
	if (c->layer)
		return 0; /* the effect has its own light (explosion_layers.h) */
	if (!(time >= 0.0f) || time >= (float)v->frames || !AeronVolumeEffect_Light(v->asset, time, rgb, &r))
		return 0;
	/* the volume's scale, as Submit gives it: its light grows with its area */
	const float scale = 2.0f * c->half_size * size / v->extent;
	for (int ch = 0; ch < 3; ++ch)
		rgb[ch] *= scale * scale;
	memcpy(pos, c->pos, 3 * sizeof(float));
	if (radius)
		*radius = r * scale;
	return 1;
}
