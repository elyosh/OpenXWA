/*
 * Volume explosions (volume_explosions.h): the volume layers of the explosion effects. Each layer gives its
 * volume, its place, its size, its frame and its rotation, and Select keeps the nearest ones that a view
 * sees.
 */
#include "xwa_remaster/volume_explosions.h"

#include "aeron/aeron.h"
#include "aeron/log.h"
#include "aeron/scene/volume_effect.h"
#include "aeron/scene/world.h"
#include "aeron/vfs.h"
#include "xwa_runtime/models/explosion_effects.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define VX_LOG "xwa.remaster"
#define VX_MAX_ASSETS 48
#define VX_MAX_CANDIDATES 1024

typedef struct VxAsset {
	AeronVolumeEffectAsset* asset;
	char                    name[64];
	float                   extent; /* AeronVolumeEffect_Extent */
	int                     frames;
} VxAsset;

/* A volume layer of the frame. */
typedef struct VxCandidate {
	uint32_t layer; /* its id */
	int      asset;
	float frame, rotation[4];
	float    pos[3], half_size, distance;
	int      visible; /* some view sees it */
} VxCandidate;

static struct {
	VxAsset  assets[VX_MAX_ASSETS];
	int      asset_count;
	int32_t  origin_world[3];
	float    camera_local[3];
	float    frustums[8][5][4];
	int      views;
	float    size;
	/* the ids of the volume layers that Select kept, so they're drawn as volumes */
	uint32_t* layers_drawn;
	int layers_drawn_count, layers_drawn_cap;
	/* the frame's layers; after Select, the ones drawn as volumes come first */
	VxCandidate candidates[VX_MAX_CANDIDATES];
	int candidate_count, volume_count, fallback_count;
	float       sun[3], fitted; /* the last key light and fitted illuminance, for a debug display */
} g;

/* ---- the assets ---- */

int XwaVolumeExplosions_LoadNamed(const char* name) {
	if (!name)
		return -1;
	const size_t n = strlen(name);
	for (int i = 0; i < g.asset_count; ++i)
		if (strcmp(g.assets[i].name, name) == 0)
			return i;
	if (g.asset_count >= VX_MAX_ASSETS || n == 0 || n >= sizeof g.assets[0].name)
		return -1;
	VxAsset* v = &g.assets[g.asset_count];
	memcpy(v->name, name, n + 1);
	char yaml[160], volume[160];
	snprintf(yaml, sizeof yaml, "%s/%s.yaml", XWA_EXPLOSION_EFFECTS_VOLUME_DIR, v->name);
	snprintf(volume, sizeof volume, "%s/%s.volume", XWA_EXPLOSION_EFFECTS_VOLUME_DIR, v->name);
	v->asset = AeronVolumeEffect_Load(Aeron_GetVfs(), AERON_VFS_ROOT_MOD, yaml, volume);
	if (!v->asset) {
		Aeron_LogWarn(VX_LOG, "volume explosions: %s can't be loaded; it's skipped", volume);
		return -1;
	}
	v->extent = AeronVolumeEffect_Extent(v->asset);
	v->frames = AeronVolumeEffect_FrameCount(v->asset);
	if (!(v->extent > 0.0f) || !(AeronVolumeEffect_FrameSeconds(v->asset) > 0.0f) || v->frames < 1) {
		Aeron_LogWarn(VX_LOG, "volume explosions: %s has no smoke; it's skipped", volume);
		AeronVolumeEffect_Release(v->asset);
		return -1;
	}
	return g.asset_count++;
}

static int vx_index(const char* name) {
	for (int i = 0; name && i < g.asset_count; ++i)
		if (strcmp(g.assets[i].name, name) == 0)
			return i;
	return -1;
}

const AeronVolumeEffectAsset* XwaVolumeExplosions_NamedAsset(const char* name) {
	const int i = vx_index(name);
	return i >= 0 ? g.assets[i].asset : NULL;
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
	free(g.layers_drawn);
	memset(&g, 0, sizeof g);
}

/* ---- the frame's layers ---- */

void XwaVolumeExplosions_Begin(const int32_t origin_world[3], const float camera_local[3],
							   const float (*frustums)[5][4], int views, float size) {
	g.views = views < 0 ? 0 : views > 8 ? 8 : views;
	if (frustums)
		memcpy(g.frustums, frustums, sizeof g.frustums[0] * (size_t)g.views);
	g.size = size > 0.0f ? size : 1.0f;
	memcpy(g.origin_world, origin_world, sizeof g.origin_world);
	memcpy(g.camera_local, camera_local, sizeof g.camera_local);
	XwaVolumeExplosions_Skip();
}

void XwaVolumeExplosions_Skip(void) {
	g.candidate_count = 0;
	g.volume_count = g.fallback_count = 0;
	g.layers_drawn_count = 0;
}

void XwaVolumeExplosions_AddLayer(uint32_t id, const char* name, const int32_t world[3], float half_size,
								  float frame, const float rotation[4]) {
	const int asset = vx_index(name);
	if (asset < 0 || id == 0 || !(half_size > 0.0f) || !(frame >= 0.0f) ||
		frame >= (float)g.assets[asset].frames || g.candidate_count >= VX_MAX_CANDIDATES)
		return;
	VxCandidate* c = &g.candidates[g.candidate_count++];
	memset(c, 0, sizeof *c);
	c->layer = id;
	c->asset = asset;
	c->frame = frame;
	c->half_size = half_size;
	memcpy(c->rotation, rotation, sizeof c->rotation);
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
	qsort(g.candidates, (size_t)g.candidate_count, sizeof g.candidates[0], vx_nearest_first);
	g.volume_count = 0;
	g.fallback_count = 0;
	for (int i = 0; i < g.candidate_count; ++i) {
		if (!g.candidates[i].visible)
			continue;
		if (g.volume_count >= AERON_SCENE_MAX_VOLUME_EFFECTS) {
			++g.fallback_count;
			continue;
		}
		/* the volumes are the first volume_count candidates: the sort put the seen ones first */
		++g.volume_count;
		if (g.layers_drawn_count >= g.layers_drawn_cap) {
			const int cap = g.layers_drawn_cap ? g.layers_drawn_cap * 2 : 64;
			uint32_t* grown = realloc(g.layers_drawn, sizeof *grown * (size_t)cap);
			if (grown)
				g.layers_drawn = grown, g.layers_drawn_cap = cap;
		}
		if (g.layers_drawn_count < g.layers_drawn_cap)
			g.layers_drawn[g.layers_drawn_count++] = g.candidates[i].layer;
	}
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
		AeronSceneVolumeEffectDesc d = { .asset = v->asset,
										 .time = c->frame,
										 .scale = 2.0f * c->half_size * size / v->extent,
										 .smoke_lighting = 1.0f,
										 .id = c->layer };
		memcpy(d.position, c->pos, sizeof d.position);
		memcpy(d.rotation, c->rotation, sizeof d.rotation);
		added += AeronScene_AddVolumeEffect(scene, &d);
	}
	return added;
}

void XwaVolumeExplosions_FrameCounts(int* volumes, int* fallbacks) {
	if (volumes)
		*volumes = g.volume_count;
	if (fallbacks)
		*fallbacks = g.fallback_count;
}

void XwaVolumeExplosions_Lighting(float sun[3], float* fitted) {
	if (sun)
		memcpy(sun, g.sun, sizeof g.sun);
	if (fitted)
		*fitted = g.fitted;
}
