/*
 * Draws the explosion effects (explosion_layers.h).
 *
 * Each effect being drawn is an LxEffect. It keeps its explosion's record, the explosion's last position and
 * velocity, its axes, and one LxCopy for each copy of each layer of its variant, with the copy's random
 * values. A copy that stays where it started, or is thrown, records where it started on the first frame it
 * shows. An effect whose copies stay on the source (`motion: source`) follows the source object by its slot.
 *
 * A dying craft whose `dying` rule gives it an effect gets an LxSequence. It starts the effect's own layers
 * on the craft, and the effects of its `while_dying` entries, as LxEffects without an explosion object: their
 * anchor is a point on the craft, which moves as the entry's `motion` says.
 */
#include "xwa_remaster/explosion_layers.h"

#include "aeron/aeron.h"
#include "aeron/asset/opt_model.h"
#include "aeron/config_file.h"
#include "aeron/log.h"
#include "aeron/scene/mesh.h"
#include "aeron/scene/volume_effect.h"
#include "aeron/time.h"
#include "aeron/vfs.h"
#include "xwa_remaster/assets.h"
#include "xwa_remaster/ship.h"
#include "xwa_remaster/volume_explosions.h"
#include "xwa_runtime/models/explosion_effects.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LX_LOG "xwa.remaster"
#define LX_MAX_EFFECT_COPIES 256
#define LX_MAX_EFFECTS 2048
#define LX_MAX_ITEMS 8192
#define LX_MAX_SEQUENCES 64
/* A sequence follows this many of its effect's while_dying entries, and starts at most this many effects a
 * frame, so that one first seen late in its death doesn't start them all in one frame. */
#define LX_SEQUENCE_ENTRIES 16
#define LX_SEQUENCE_STARTS_PER_FRAME 64
/* The second and later copies of a layer aren't drawn when they're narrower than this on screen, in pixels:
 * a far effect doesn't need its extra fireballs. */
#define LX_EXTRA_COPY_MIN_PX 3.0f
#define LX_PI 3.14159265358979323846f

typedef struct LxCopy {
	int layer_index; /* for XwaExplosionEffects_Layer */
	uint32_t copy_index;
	uint8_t kind, mirror, motion, linger, loop;
	/* In scene units. A six-way flipbook's or a volume's size is the largest box of its smoke; a sprite's is
	   the width of its group's widest image; a flash's is its image's width; a shockwave's is its width at
	   the start and at the end. */
	float size, size_end;
	/* from the explosion to the copy, in the world: the layer's offset plus the copy's place in the spread */
	float offset[3];
	/* `motion: source`: the same offset in the source's model axes, as the source was posed when the
	   explosion started */
	float source_offset[3];
	/* an offset toward the camera, on every frame, in scene units */
	float camera_offset;
	/* closer to the camera than this, in scene units, the copy stops growing on screen; 0 for no limit */
	float min_distance;
	/* in seconds since the explosion started */
	float delay_s, end_s;
	/* how fast the copy plays, where it starts in its flipbook, and how long it shows (0: until its end) */
	float play_speed, start_s, duration_s, frames_per_s, fade_in_s, fade_out_s;
	float opacity, roll, roll_rate;
	float smoke_tint[3], fire_tint[3], fire_brightness, smoke_lighting, color[3];
	float lens_flare_strength[XWA_EFFECT_CURVE_MAX];
	/* Thrown copies, in scene units: the starting direction (unit length) and speed, the share of the
	   explosion's velocity they keep, the drag per second and the acceleration. */
	float direction[3], throw_speed, inherit, drag, acceleration[3];
	/* Copies that don't follow the explosion: where they started and their velocity then, set on their first
	   frame. */
	uint8_t has_start;
	double start_world[3];
	float start_velocity[3];
	float plane_u[3], plane_v[3]; /* shockwave */
	float volume_rotation[4];
	/* how the copy was drawn on the frame before, for motion blur */
	double previous_world[3];
	float previous_half_width, previous_half_height, previous_roll;
	uint32_t previous_frame;
	/* A volume copy's fallback is drawn only where the volume isn't: fallback_for_copy is that copy's index,
	   -1 otherwise. A fallback without its own layer draws the volume's flat flipbook, image group
	   `image_group`. */
	int fallback_for_copy;
	uint8_t draws_volume_flipbook;
	int image_group;
} LxCopy;

typedef struct LxEffect {
	uint32_t id; /* nonzero */
	/* the explosion's slot, or the hash of its position when it has none: what its random values come from */
	uint32_t explosion_id;
	uint32_t start_tick;
	uint16_t slot; /* XWA_EFFECT_RECORD_NO_SLOT for an explosion the game couldn't place */
	uint16_t effect_index, variant;
	uint8_t explosion_exists;
	uint8_t unplaced;
	uint32_t seen_frame;
	XwaExplosionRecord record;
	/* the explosion's position and velocity (scene units per second) when it was last seen */
	double explosion_world[3];
	float velocity[3];
	uint32_t seen_tick;
	/* indexed by XwaEffectAxis */
	float axes[4][3];
	LxCopy* copies;
	int copy_count;
	/* What blew up or was hit, for `motion: source`, as it was last seen: its position, its axes (right,
	   forward and up) and its velocity in scene units per second. source_known is set once it has been seen,
	   and source_gone once it isn't there anymore: it's then taken to move on at its last velocity. */
	uint8_t tracks_source, source_known, source_gone;
	/* the light is on the source too: the variant's first layer has `motion: source` */
	uint8_t light_on_source;
	double source_world[3];
	float source_axes[3][3];
	float source_velocity[3];
	uint32_t source_seen_tick;
	/* An effect that a dying craft's sequence started has no explosion object. Its anchor moves as
	   anchor_motion says, from its place on the craft (the record's source): with the craft's centre
	   (`object`, anchor_offset away in the world), at the record's point on it (`source`), from where it
	   started (`still`), or thrown from there. It counts as existing while the craft dies, until
	   anchor_end_tick when it's nonzero. */
	uint8_t on_dying_craft, anchor_motion;
	float anchor_offset[3];
	double anchor_start[3];
	float anchor_velocity[3], anchor_drag, anchor_acceleration[3];
	uint32_t anchor_end_tick;
} LxEffect;

/* A dying craft whose dying effect is being drawn. */
typedef struct LxSequence {
	uint16_t slot;
	uint32_t start_tick; /* when the craft started dying */
	int32_t ticks;       /* the time that the game gave it */
	/* the dying record: its effect and variant, with the craft as its source */
	XwaExplosionRecord record;
	uint32_t seen_frame;
	/* the craft's position and velocity (scene units per second) when it was last seen */
	double craft_world[3];
	float craft_velocity[3];
	uint32_t seen_tick;
	uint8_t body_started;
	/* for each while_dying entry: whether its `count` has started, and the next effect of its rate */
	uint8_t counted[LX_SEQUENCE_ENTRIES];
	uint32_t next[LX_SEQUENCE_ENTRIES];
} LxSequence;

/* The debug window's preview (XwaExplosionLayers_SpawnPreview). */
typedef struct LxPreview {
	uint8_t requested, showing, new_seed;
	float speed;
	XwaExplosionPreview settings;
	char name[XWA_EFFECT_NAME_MAX]; /* to find the effect again after a reload */
	LxEffect effect;
	double world[3];
	int region;
	uint32_t seed;
	/* seconds since it started, on its own clock, and how long the game would keep its explosion (0 when the
	   effect sets no lifetime) */
	float t, lifetime_s;
	uint64_t last_us;
} LxPreview;

/* The debug window's test particles (XwaExplosionLayers_StartParticles). */
typedef struct LxParticles {
	uint8_t requested, emitting;
	XwaParticlePreview settings;
	char flipbook[XWA_EFFECT_NAME_MAX]; /* to find it again after a reload */
	/* their ring, from the flipbooks' pool */
	AeronParticleRing* ring;
	/* where they're born in the game's world, which is also the ring's origin, and the direction they leave in */
	double world[3];
	float up[3];
	int region;
	/* their clock, in seconds, now and on the previous frame */
	double time, prev_time;
	/* the part of a birth that this frame didn't make, for the next one */
	float owed;
	/* the births so far, which pick their random values */
	uint32_t born;
	uint64_t last_us;
	AeronSceneParticlesDesc desc;
	int has_desc;
} LxParticles;

static struct {
	int loaded;
	struct XwaRemasterAssets* assets; /* the frame's */
	/* in the order of XwaExplosionEffects_SixwayAt; NULL for one that can't be loaded */
	AeronSixwayEffectAsset** flipbooks;
	int flipbook_count;
	/* the pool of the loaded flipbooks, which holds their textures, and each one's index in it (-1: none) */
	AeronParticlePool* pool;
	int* pool_flipbooks;
	/* the volume_brightness of each volume's flat flipbook, in the order of XwaExplosionEffects_VolumeAt; 0
	   when it has none */
	float* volume_brightness;
	LxEffect* effects;
	int effect_count;
	/* for each slot, 1 + the index of the effect of its explosion, or 0 */
	int* effect_of_slot;
	uint32_t slot_capacity;
	uint32_t next_id, frame;
	int region;
	uint32_t effect_tick;
	int has_tick;
	/* the main camera in the game's world, this frame */
	double camera_world[3];
	const XwaSnapshot* snap; /* the frame's */
	LxSequence sequences[LX_MAX_SEQUENCES];
	int sequence_count;
	/* A snapshot can be drawn twice, as when a headset moves before the next game step: its unplaced
	   explosions are only taken once. */
	uint64_t unplaced_snapshot_tick;
	XwaExplosionItem* items;
	int item_count;
	XwaExplosionLight* lights;
	int light_count, light_capacity;
	XwaExplosionFlare* flares;
	int flare_count, flare_capacity;
	XwaExplosionVolumeLayer* volumes;
	int volume_count, volume_capacity;
	int lingering, dropped;
	/* for `spread: hull`: for each model, the running total of its triangles' areas */
	struct {
		const AeronSceneMesh* mesh;
		uint64_t generation;
		float* area_totals;
		uint32_t triangles;
	} hulls[32];
	int hull_count, next_hull_slot;
	/* how many images each image group has, and the width of its widest one */
	struct {
		int group, images;
		float widest;
		uint32_t generation;
	} groups[64];
	int group_count;
	LxPreview preview;
	LxParticles particles;
	/* A reload waiting for the next frame, and the last reload's problems: their count, or -1 when the mod's
	   file couldn't be read. */
	uint8_t reload_requested;
	int reload_problems;
	char reload_message[256];
	/* The snapshot that was current at the last reload holds effects picked from the old files. While it's
	   drawn, its records are picked again here. */
	uint8_t stale_snapshot;
	uint64_t stale_tick;
} g;

/* ---- loading ---- */

static int lx_flipbook_index(const char* name) {
	for (int i = 0; i < g.flipbook_count; ++i)
		if (strcmp(XwaExplosionEffects_SixwayAt(i), name) == 0)
			return i;
	return -1;
}

static const AeronSixwayEffectAsset* lx_find_flipbook(const char* name) {
	const int index = lx_flipbook_index(name);
	return index >= 0 ? g.flipbooks[index] : NULL;
}

/* Flipbook `name`'s index in the pool, or -1. */
static int lx_pool_flipbook(const char* name) {
	const int index = lx_flipbook_index(name);
	return index >= 0 && g.pool_flipbooks ? g.pool_flipbooks[index] : -1;
}

/* Makes the pool of the loaded flipbooks and releases their own textures. A flipbook that can't join the pool
   is released, as one that can't be loaded. */
static void lx_make_pool(void) {
	g.pool_flipbooks = malloc((g.flipbook_count > 0 ? (size_t)g.flipbook_count : 1) * sizeof *g.pool_flipbooks);
	const AeronSixwayEffectAsset** members =
		malloc((g.flipbook_count > 0 ? (size_t)g.flipbook_count : 1) * sizeof *members);
	int count = 0;
	for (int i = 0; g.pool_flipbooks && members && i < g.flipbook_count; ++i) {
		g.pool_flipbooks[i] = -1;
		if (!g.flipbooks[i])
			continue;
		if (count > 0 && !AeronParticlePool_Fits(g.flipbooks[i], members[0])) {
			Aeron_LogWarn(LX_LOG,
						  "explosion effects: the flipbook %s doesn't match the others' formats or mip levels, so "
						  "its layers aren't drawn. Bake it again with volume_bake sixway.",
						  XwaExplosionEffects_SixwayAt(i));
			AeronSixwayEffect_Release(g.flipbooks[i]);
			g.flipbooks[i] = NULL;
			continue;
		}
		g.pool_flipbooks[i] = count;
		members[count++] = g.flipbooks[i];
	}
	g.pool = count > 0 ? AeronParticlePool_Create(members, count) : NULL;
	free(members);
	/* the sprites can't be drawn without the pool */
	for (int i = 0; i < g.flipbook_count; ++i) {
		if (!g.flipbooks[i])
			continue;
		if (g.pool) {
			AeronSixwayEffect_ReleasePages(g.flipbooks[i]);
		} else {
			AeronSixwayEffect_Release(g.flipbooks[i]);
			g.flipbooks[i] = NULL;
		}
	}
	if (count > 0 && !g.pool)
		Aeron_LogWarn(LX_LOG, "explosion effects: the six-way flipbooks' pool can't be made, so six-way layers "
							  "aren't drawn");
}

/* Releases the test particles' ring, the pool and the flipbooks. */
static void lx_release_flipbooks(void) {
	AeronParticleRing_Destroy(g.particles.ring);
	g.particles.ring = NULL;
	AeronParticlePool_Destroy(g.pool);
	g.pool = NULL;
	for (int i = 0; i < g.flipbook_count; ++i)
		if (g.flipbooks[i])
			AeronSixwayEffect_Release(g.flipbooks[i]);
	free(g.flipbooks);
	free(g.pool_flipbooks);
	g.flipbooks = NULL;
	g.pool_flipbooks = NULL;
	g.flipbook_count = 0;
}

/* A fire ramp needs the flipbook's brightest fire, which flipbooks baked before `fire_peak` was added don't
   have. */
static void lx_warn_about_fire_ramps(void) {
	for (int e = 0; e < XwaExplosionEffects_Count(); ++e) {
		const XwaExplosionEffect* effect = XwaExplosionEffects_Effect(e);
		for (int v = 0; v < effect->variant_count; ++v) {
			const XwaEffectVariant* variant = XwaExplosionEffects_Variant(effect->first_variant + v);
			for (int k = variant->first_layer; k < variant->first_layer + variant->layer_count; ++k) {
				const XwaEffectLayer* layer = XwaExplosionEffects_Layer(k);
				if (layer->kind == XWA_EFFECT_LAYER_VOLUME && layer->fallback_layer >= 0)
					layer = XwaExplosionEffects_Layer(layer->fallback_layer);
				const AeronSixwayEffectAsset* flipbook =
					layer->kind == XWA_EFFECT_LAYER_SIXWAY ? lx_find_flipbook(layer->asset) : NULL;
				if (flipbook && layer->fire_ramp_count > 0 && !(AeronSixwayEffect_FirePeak(flipbook) > 0.0f))
					Aeron_LogWarn(
						LX_LOG,
						"explosion effects: effect %s: the flipbook %s doesn't have its brightest fire "
						"(fire_peak), so fire_ramp is ignored. Bake it again with volume_bake sixway.",
						effect->name, layer->asset);
			}
		}
	}
}

/* The volume_brightness of volume `name`'s flat flipbook, or 0 when the flipbook has none. */
static float lx_read_volume_brightness(const char* name) {
	char path[192];
	snprintf(path, sizeof path, "%s/%s_flipbook.yaml", XWA_EXPLOSION_EFFECTS_VOLUME_DIR, name);
	AeronConfigFile* file = NULL;
	AeronConfigError error;
	memset(&error, 0, sizeof error);
	if (!AeronConfigFile_LoadYamlEx(Aeron_GetVfs(), AERON_VFS_ROOT_MOD, path, &file, &error))
		return 0.0f;
	const float brightness = (float)AeronConfigNode_Float(
		AeronConfigNode_MapGet(AeronConfigFile_Root(file), "volume_brightness"), 0.0);
	AeronConfigFile_Destroy(file);
	return brightness > 0.0f ? brightness : 0.0f;
}

int XwaExplosionLayers_Load(void) {
	if (g.loaded)
		return XwaExplosionEffects_Count();
	g.loaded = 1;
	g.next_id = 1;
	g.region = -1;
	const int count = XwaExplosionEffects_SixwayCount();
	g.flipbooks = calloc(count > 0 ? (size_t)count : 1, sizeof *g.flipbooks);
	int loaded = 0;
	for (int i = 0; g.flipbooks && i < count; ++i) {
		char path[192];
		snprintf(path, sizeof path, "%s/%s_sixway.yaml", XWA_EXPLOSION_EFFECTS_FLIPBOOK_DIR,
				 XwaExplosionEffects_SixwayAt(i));
		g.flipbooks[i] = AeronSixwayEffect_Load(Aeron_GetVfs(), AERON_VFS_ROOT_MOD, path);
		if (g.flipbooks[i])
			++loaded;
		else
			Aeron_LogWarn(LX_LOG, "explosion effects: %s can't be loaded, so its layers aren't drawn", path);
	}
	g.flipbook_count = g.flipbooks ? count : 0;
	lx_make_pool();
	lx_warn_about_fire_ramps();
	g.volume_brightness = calloc((size_t)XwaExplosionEffects_VolumeCount() + 1, sizeof *g.volume_brightness);
	for (int i = 0; i < XwaExplosionEffects_VolumeCount(); ++i) {
		(void)XwaVolumeExplosions_LoadNamed(XwaExplosionEffects_VolumeAt(i));
		if (g.volume_brightness)
			g.volume_brightness[i] = lx_read_volume_brightness(XwaExplosionEffects_VolumeAt(i));
	}
	if (XwaExplosionEffects_Count())
		Aeron_LogInfo(LX_LOG, "explosion effects: %d effects, %d of %d six-way flipbooks loaded",
					  XwaExplosionEffects_Count(), loaded, count);
	return XwaExplosionEffects_Count();
}

static void lx_drop_all_effects(void) {
	for (int i = 0; i < g.effect_count; ++i)
		free(g.effects[i].copies);
	g.effect_count = 0;
	if (g.effect_of_slot)
		memset(g.effect_of_slot, 0, sizeof *g.effect_of_slot * g.slot_capacity);
}

void XwaExplosionLayers_Shutdown(void) {
	lx_drop_all_effects();
	free(g.preview.effect.copies);
	lx_release_flipbooks();
	free(g.volume_brightness);
	free(g.effects);
	free(g.effect_of_slot);
	free(g.items);
	free(g.lights);
	free(g.flares);
	free(g.volumes);
	for (int i = 0; i < g.hull_count; ++i)
		free(g.hulls[i].area_totals);
	memset(&g, 0, sizeof g);
}

void XwaExplosionLayers_Reset(void) {
	lx_drop_all_effects();
	g.sequence_count = 0;
	g.has_tick = 0;
}

int XwaExplosionLayers_Draws(const XwaFlightObject* f) {
	return f && f->genus == XWA_SNAP_GENUS_EXPLOSION && f->object_type != XWA_SNAP_TYPE_LIGHTING_1000;
}

/* How many images image group `group` has, and the width of its widest one (its images' own size, classic_w).
   0 when the group isn't loaded. */
static int lx_image_group_size(XwaRemasterAssets* assets, int group, int* images, float* widest) {
	const uint32_t generation = assets ? XwaRemasterAssets_Generation(assets) : 0;
	int k = 0;
	while (k < g.group_count && g.groups[k].group != group)
		++k;
	if (k < g.group_count && g.groups[k].generation == generation && g.groups[k].images > 0) {
		*images = g.groups[k].images, *widest = g.groups[k].widest;
		return 1;
	}
	int count = 0;
	float width = 0.0f;
	XwaAssetRef ref;
	while (assets && count < 1024 && XwaRemasterAssets_FlightAtlasFrame(assets, group, count, &ref)) {
		width = fmaxf(width, (float)(ref.classic_w > 0 ? ref.classic_w : ref.w));
		++count;
	}
	if (count == 0 || !(width > 0.0f))
		return 0;
	if (k == g.group_count && g.group_count < (int)(sizeof g.groups / sizeof g.groups[0]))
		++g.group_count;
	if (k < g.group_count) {
		g.groups[k].group = group, g.groups[k].images = count, g.groups[k].widest = width;
		g.groups[k].generation = generation;
	}
	*images = count, *widest = width;
	return 1;
}

/* ---- vectors ---- */

static float lx_dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

static float lx_normalize(float v[3]) {
	const float length = sqrtf(lx_dot(v, v));
	if (length > 0.0f)
		v[0] /= length, v[1] /= length, v[2] /= length;
	return length;
}

static void lx_cross(const float a[3], const float b[3], float out[3]) {
	const float r[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
	memcpy(out, r, sizeof r);
}

/* Two unit axes perpendicular to `n` and to each other. */
static void lx_perpendicular_axes(const float n[3], float u[3], float v[3]) {
	const float helper[3] = { fabsf(n[0]) < 0.9f ? 1.0f : 0.0f, fabsf(n[0]) < 0.9f ? 0.0f : 1.0f, 0.0f };
	lx_cross(n, helper, u);
	lx_normalize(u);
	lx_cross(n, u, v);
}

/* A direction picked evenly over the sphere, from two random fractions. */
static void lx_random_direction(float a, float b, float out[3]) {
	const float z = 1.0f - 2.0f * a, r = sqrtf(fmaxf(0.0f, 1.0f - z * z)), phi = 2.0f * LX_PI * b;
	out[0] = r * cosf(phi), out[1] = r * sinf(phi), out[2] = z;
}

/* `v` rotated by quaternion `q` (w, x, y, z). */
static void lx_rotate_vector(const float q[4], const float v[3], float out[3]) {
	const float u[3] = { q[1], q[2], q[3] };
	float t[3], c[3];
	lx_cross(u, v, t);
	for (int i = 0; i < 3; ++i)
		t[i] *= 2.0f;
	lx_cross(u, t, c);
	for (int i = 0; i < 3; ++i)
		out[i] = v[i] + q[0] * t[i] + c[i];
}

/* A rotation picked evenly among all rotations, from three random fractions (Shoemake's method). */
static void lx_random_rotation(float u1, float u2, float u3, float q[4]) {
	const float a = sqrtf(1.0f - u1), b = sqrtf(u1);
	q[0] = b * cosf(2.0f * LX_PI * u3);
	q[1] = a * sinf(2.0f * LX_PI * u2);
	q[2] = a * cosf(2.0f * LX_PI * u2);
	q[3] = b * sinf(2.0f * LX_PI * u3);
}

/* Turns `direction` by a random angle of up to `degrees`, evenly over that cone, from two random fractions.
 */
static void lx_turn_in_cone(float direction[3], float degrees, float a, float b) {
	if (!(degrees > 0.0f))
		return;
	const float cos_max = cosf(fminf(degrees, 180.0f) * LX_PI / 180.0f);
	const float cos_turn = 1.0f - a * (1.0f - cos_max),
				sin_turn = sqrtf(fmaxf(0.0f, 1.0f - cos_turn * cos_turn));
	const float around = 2.0f * LX_PI * b;
	float u[3], v[3];
	lx_perpendicular_axes(direction, u, v);
	for (int i = 0; i < 3; ++i)
		direction[i] = direction[i] * cos_turn + (u[i] * cosf(around) + v[i] * sinf(around)) * sin_turn;
	lx_normalize(direction);
}

/* ---- random values ---- */

/* What a copy's random values are made from. */
typedef struct LxRandom {
	const LxEffect* effect;
	int layer_index;
	uint32_t copy_index;
} LxRandom;

static float lx_random_fraction(const LxRandom* r, uint32_t key) {
	return XwaEffectHash_Fraction(XwaEffectHash(r->effect->explosion_id, r->effect->start_tick,
												(uint32_t)r->layer_index, r->copy_index, key));
}

static float lx_random_value(const LxRandom* r, const XwaEffectRange* range, uint32_t key, int log_scale) {
	return XwaEffectRange_Value(range, range->high > range->low ? lx_random_fraction(r, key) : 0.0f,
								log_scale);
}

/* A length from the file, in scene units. */
static float lx_random_length(const LxRandom* r, const XwaEffectLength* length, uint32_t key) {
	float metres = lx_random_value(r, &length->value, key, 1);
	if (length->of_source) {
		metres *= XwaExplosionEffects_SourceLength(length, &r->effect->record);
		if (length->min_m > 0.0f)
			metres = fmaxf(metres, length->min_m);
		if (length->max_m > 0.0f)
			metres = fminf(metres, length->max_m);
	}
	return metres * XwaExplosionEffects_Scale(&r->effect->record) * AERON_OPT_UNITS_PER_METER;
}

/* A vector in the world in the model axes of a source whose axes are `axes` (right, forward and up): the OPT
   axes, where the world vector is right * x - forward * y + up * z. */
static void lx_world_to_model(const float axes[3][3], const float v[3], float out[3]) {
	out[0] = axes[0][0] * v[0] + axes[0][1] * v[1] + axes[0][2] * v[2];
	out[1] = -(axes[1][0] * v[0] + axes[1][1] * v[1] + axes[1][2] * v[2]);
	out[2] = axes[2][0] * v[0] + axes[2][1] * v[1] + axes[2][2] * v[2];
}

static void lx_model_to_world(const float axes[3][3], const float v[3], float out[3]) {
	for (int i = 0; i < 3; ++i)
		out[i] = axes[0][i] * v[0] - axes[1][i] * v[1] + axes[2][i] * v[2];
}

/* A vector in the effect's axes (x right, y up, z forward, as in model files), in the world. */
static void lx_effect_to_world(const LxEffect* effect, const float v[3], float out[3]) {
	for (int i = 0; i < 3; ++i)
		out[i] = effect->axes[XWA_EFFECT_AXIS_RIGHT][i] * v[0] + effect->axes[XWA_EFFECT_AXIS_UP][i] * v[1] +
				 effect->axes[XWA_EFFECT_AXIS_FORWARD][i] * v[2];
}

/* ---- spread: hull ---- */

/* The running total of the areas of `mesh`'s triangles, made the first time. NULL when the mesh has no
   triangles on the CPU. */
static const float* lx_triangle_area_totals(const AeronSceneMesh* mesh, uint32_t* triangles) {
	const uint64_t generation = XwaRemasterShip_MeshGeneration();
	for (int i = 0; i < g.hull_count; ++i)
		if (g.hulls[i].mesh == mesh && g.hulls[i].generation == generation) {
			*triangles = g.hulls[i].triangles;
			return g.hulls[i].area_totals;
		}
	if (!mesh->cpu_vertices || !mesh->cpu_indices || mesh->index_count < 3)
		return NULL;
	const uint32_t count = mesh->index_count / 3;
	float* totals = malloc(sizeof *totals * count);
	if (!totals)
		return NULL;
	float total = 0.0f;
	for (uint32_t t = 0; t < count; ++t) {
		const float* a = mesh->cpu_vertices[mesh->cpu_indices[3 * t]].pos;
		const float* b = mesh->cpu_vertices[mesh->cpu_indices[3 * t + 1]].pos;
		const float* c = mesh->cpu_vertices[mesh->cpu_indices[3 * t + 2]].pos;
		const float ab[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] },
					ac[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
		float cross[3];
		lx_cross(ab, ac, cross);
		total += 0.5f * sqrtf(lx_dot(cross, cross));
		totals[t] = total;
	}
	if (!(total > 0.0f)) {
		free(totals);
		return NULL;
	}
	/* when the table is full, the oldest entries are replaced in turn */
	const int k = g.hull_count < (int)(sizeof g.hulls / sizeof g.hulls[0])
					  ? g.hull_count++
					  : g.next_hull_slot++ % g.hull_count;
	free(g.hulls[k].area_totals);
	g.hulls[k].mesh = mesh, g.hulls[k].generation = generation, g.hulls[k].area_totals = totals;
	g.hulls[k].triangles = count;
	*triangles = count;
	return totals;
}

/* A point picked evenly over the surface of the model of what blew up, from three random fractions, as an
 * offset from the explosion in the world. The model is posed as it was when the explosion started, and placed
 * so that the point the explosion came from (the record's local position) is at the explosion; without such a
 * point, the explosion is at the model's origin. Returns 0 when there's no source or its model isn't loaded.
 */
static int lx_random_point_on_hull(const LxEffect* effect, float a, float b, float c, float out[3],
								   float normal[3]) {
	if (effect->record.source_slot == XWA_EFFECT_RECORD_NO_SLOT || effect->record.source_type == 0)
		return 0;
	const char* name = XwaSnapshotExport_ModelName(effect->record.source_type);
	const AeronSceneMesh* mesh = name ? XwaRemasterShip_MeshForName(name) : NULL;
	uint32_t triangles = 0;
	const float* totals = mesh ? lx_triangle_area_totals(mesh, &triangles) : NULL;
	if (!totals)
		return 0;
	/* a triangle, each as likely as its area, then a point evenly over it */
	const float at = a * totals[triangles - 1];
	uint32_t lo = 0, hi = triangles - 1;
	while (lo < hi) {
		const uint32_t mid = (lo + hi) / 2;
		if (totals[mid] < at)
			lo = mid + 1;
		else
			hi = mid;
	}
	const float* p0 = mesh->cpu_vertices[mesh->cpu_indices[3 * lo]].pos;
	const float* p1 = mesh->cpu_vertices[mesh->cpu_indices[3 * lo + 1]].pos;
	const float* p2 = mesh->cpu_vertices[mesh->cpu_indices[3 * lo + 2]].pos;
	const float r = sqrtf(b), w0 = 1.0f - r, w1 = r * (1.0f - c), w2 = r * c;
	/* the mesh is in metres in the model's OPT axes; the record's point is in game units */
	float p[3];
	for (int i = 0; i < 3; ++i) {
		p[i] = (w0 * p0[i] + w1 * p1[i] + w2 * p2[i]) * AERON_OPT_UNITS_PER_METER;
		if (effect->record.flags & XWA_EXPLOSION_RECORD_HAS_POINT)
			p[i] -= effect->record.local_position[i];
	}
	if (normal) {
		/* the surface's normal there, in the model's OPT axes, from the vertices' normals */
		const float* n0 = mesh->cpu_vertices[mesh->cpu_indices[3 * lo]].normal;
		const float* n1 = mesh->cpu_vertices[mesh->cpu_indices[3 * lo + 1]].normal;
		const float* n2 = mesh->cpu_vertices[mesh->cpu_indices[3 * lo + 2]].normal;
		for (int i = 0; i < 3; ++i)
			normal[i] = w0 * n0[i] + w1 * n1[i] + w2 * n2[i];
	}
	/* OPT axes in the world: right * x - forward * y + up * z */
	for (int i = 0; i < 3; ++i)
		out[i] = effect->axes[XWA_EFFECT_AXIS_RIGHT][i] * p[0] -
				 effect->axes[XWA_EFFECT_AXIS_FORWARD][i] * p[1] + effect->axes[XWA_EFFECT_AXIS_UP][i] * p[2];
	return 1;
}

/* ---- making the copies ---- */

/* The offset from the explosion to copy `index` of `count` copies of `layer`, from its `offset` and its
 * spread. `pattern` and `pattern_angle` turn an even spread the same way for all the copies. */
static void lx_copy_offset(const LxEffect* effect, const XwaEffectLayer* layer, const LxRandom* r, int index,
						   int count, const float pattern[4], float pattern_angle, float out[3]) {
	memset(out, 0, 3 * sizeof(float));
	if (layer->offset_kind == XWA_EFFECT_OFFSET_ALONG_AXIS && layer->offset_axis != XWA_EFFECT_AXIS_CAMERA) {
		const float length = lx_random_length(r, &layer->offset, XWA_EFFECT_KEY_OFFSET);
		for (int i = 0; i < 3; ++i)
			out[i] = effect->axes[layer->offset_axis][i] * length;
	} else if (layer->offset_kind == XWA_EFFECT_OFFSET_VECTOR) {
		float metres[3];
		lx_effect_to_world(effect, layer->offset_vector_m, metres);
		for (int i = 0; i < 3; ++i)
			out[i] = metres[i] * AERON_OPT_UNITS_PER_METER;
	}
	float point[3] = { 0.0f, 0.0f, 0.0f };
	const float a = lx_random_fraction(r, XWA_EFFECT_KEY_SPREAD_A),
				b = lx_random_fraction(r, XWA_EFFECT_KEY_SPREAD_B);
	if (layer->spread == XWA_EFFECT_SPREAD_HULL) {
		if (lx_random_point_on_hull(effect, a, b, lx_random_fraction(r, XWA_EFFECT_KEY_SPREAD_C), point,
									NULL))
			for (int i = 0; i < 3; ++i)
				out[i] += point[i];
		return;
	}
	if (layer->spread == XWA_EFFECT_SPREAD_NONE)
		return;
	const float length = lx_random_length(r, &layer->spread_length, XWA_EFFECT_KEY_SPREAD_LENGTH);
	const float jitter_degrees = lx_random_value(r, &layer->jitter_degrees, XWA_EFFECT_KEY_JITTER, 0);
	const float* axis = effect->axes[layer->spread_axis];
	const int even = layer->spread_even && count > 1;
	float u[3], v[3], direction[3];
	lx_perpendicular_axes(axis, u, v);
	switch (layer->spread) {
		case XWA_EFFECT_SPREAD_SPHERE:
		case XWA_EFFECT_SPREAD_SHELL: {
			if (even) {
				/* points as far apart as they can be: a spiral over equal areas of the sphere */
				const float z = 1.0f - (2.0f * (float)index + 1.0f) / (float)count;
				const float ring = sqrtf(fmaxf(0.0f, 1.0f - z * z)), around = (float)index * 2.39996323f;
				const float on_sphere[3] = { ring * cosf(around), ring * sinf(around), z };
				lx_rotate_vector(pattern, on_sphere, direction);
			} else {
				lx_random_direction(a, b, direction);
			}
			lx_turn_in_cone(direction, jitter_degrees, lx_random_fraction(r, XWA_EFFECT_KEY_JITTER_ANGLE),
							lx_random_fraction(r, XWA_EFFECT_KEY_JITTER_ANGLE + 50));
			/* the cube root spreads the points evenly through the ball's volume */
			const float radius = layer->spread == XWA_EFFECT_SPREAD_SPHERE && !even
									 ? length * cbrtf(lx_random_fraction(r, XWA_EFFECT_KEY_SPREAD_C))
									 : length;
			for (int i = 0; i < 3; ++i)
				point[i] = direction[i] * radius;
			break;
		}
		case XWA_EFFECT_SPREAD_DISC:
		case XWA_EFFECT_SPREAD_RING: {
			float angle =
				even ? pattern_angle + 2.0f * LX_PI * (float)index / (float)count : 2.0f * LX_PI * a;
			angle += jitter_degrees * LX_PI / 180.0f *
					 (2.0f * lx_random_fraction(r, XWA_EFFECT_KEY_JITTER_ANGLE) - 1.0f);
			/* the square root spreads the points evenly over the disc's area */
			const float radius =
				layer->spread == XWA_EFFECT_SPREAD_DISC && !even ? length * sqrtf(b) : length;
			for (int i = 0; i < 3; ++i)
				point[i] = (u[i] * cosf(angle) + v[i] * sinf(angle)) * radius;
			break;
		}
		case XWA_EFFECT_SPREAD_LINE: {
			const float along = even ? -1.0f + 2.0f * (float)index / (float)(count - 1) : 2.0f * a - 1.0f;
			for (int i = 0; i < 3; ++i)
				point[i] = axis[i] * length * along;
			break;
		}
		default:
			break;
	}
	for (int i = 0; i < 3; ++i)
		out[i] += point[i];
}

/* How a thrown copy starts moving, with `offset` its place relative to the explosion. */
static void lx_copy_throw(const LxEffect* effect, const XwaEffectLayer* layer, const LxRandom* r,
						  const float offset[3], LxCopy* copy) {
	float direction[3] = { 0.0f, 0.0f, 0.0f };
	switch (layer->direction) {
		case XWA_EFFECT_DIRECTION_AXIS:
			memcpy(direction, effect->axes[layer->direction_axis], sizeof direction);
			break;
		case XWA_EFFECT_DIRECTION_VECTOR:
			lx_effect_to_world(effect, layer->direction_vector, direction);
			break;
		case XWA_EFFECT_DIRECTION_OUTWARD:
			memcpy(direction, offset, sizeof direction);
			break;
		default:
			break;
	}
	/* a random direction also stands in for `outward` from the explosion's own centre */
	if (!(lx_normalize(direction) > 0.0f))
		lx_random_direction(lx_random_fraction(r, XWA_EFFECT_KEY_DIRECTION_A),
							lx_random_fraction(r, XWA_EFFECT_KEY_DIRECTION_B), direction);
	lx_turn_in_cone(direction, lx_random_value(r, &layer->cone_degrees, XWA_EFFECT_KEY_CONE, 0),
					lx_random_fraction(r, XWA_EFFECT_KEY_CONE_ANGLE),
					lx_random_fraction(r, XWA_EFFECT_KEY_CONE_ANGLE + 50));
	memcpy(copy->direction, direction, sizeof direction);
	copy->throw_speed = lx_random_value(r, &layer->speed_m_per_s, XWA_EFFECT_KEY_SPEED_M_PER_S, 1) *
						AERON_OPT_UNITS_PER_METER;
	copy->inherit = lx_random_value(r, &layer->inherit, XWA_EFFECT_KEY_INHERIT, 0);
	copy->drag = lx_random_value(r, &layer->drag_per_s, XWA_EFFECT_KEY_DRAG, 0);
	float acceleration[3];
	lx_effect_to_world(effect, layer->acceleration_m_per_s2, acceleration);
	for (int i = 0; i < 3; ++i)
		copy->acceleration[i] = acceleration[i] * AERON_OPT_UNITS_PER_METER;
}

/* The two axes of a shockwave's plane: across an effect axis, or a random plane, turned by a random angle
   around its normal. */
static void lx_shockwave_plane(const LxEffect* effect, const XwaEffectLayer* layer, const LxRandom* r,
							   LxCopy* copy) {
	float normal[3], u[3], v[3];
	if (layer->plane_normal == XWA_EFFECT_AXIS_RANDOM)
		lx_random_direction(lx_random_fraction(r, XWA_EFFECT_KEY_PLANE),
							lx_random_fraction(r, XWA_EFFECT_KEY_PLANE + 50), normal);
	else
		memcpy(normal, effect->axes[layer->plane_normal], sizeof normal);
	lx_perpendicular_axes(normal, u, v);
	const float angle = 2.0f * LX_PI * lx_random_fraction(r, XWA_EFFECT_KEY_PLANE + 100);
	for (int i = 0; i < 3; ++i) {
		copy->plane_u[i] = u[i] * cosf(angle) + v[i] * sinf(angle);
		copy->plane_v[i] = -u[i] * sinf(angle) + v[i] * cosf(angle);
	}
}

/* A volume's rotation: a random one, or one that turns the volume's up (+Y) to an effect axis, with a random
   turn around that axis. */
static void lx_volume_rotation(const LxEffect* effect, const XwaEffectLayer* layer, const LxRandom* r,
							   float q[4]) {
	const float a = lx_random_fraction(r, XWA_EFFECT_KEY_ROTATION);
	if (layer->volume_up_axis == XWA_EFFECT_AXIS_RANDOM) {
		lx_random_rotation(a, lx_random_fraction(r, XWA_EFFECT_KEY_ROTATION + 50),
						   lx_random_fraction(r, XWA_EFFECT_KEY_ROTATION + 100), q);
		return;
	}
	/* the shortest rotation from +Y to the axis */
	const float* to = effect->axes[layer->volume_up_axis];
	const float from[3] = { 0.0f, 1.0f, 0.0f };
	float shortest[4], axis[3];
	lx_cross(from, to, axis);
	shortest[0] = 1.0f + lx_dot(from, to), shortest[1] = axis[0], shortest[2] = axis[1],
	shortest[3] = axis[2];
	if (shortest[0] < 1e-6f) /* the axis points down: turn half a turn around x */
		shortest[0] = 0.0f, shortest[1] = 1.0f, shortest[2] = 0.0f, shortest[3] = 0.0f;
	const float length = sqrtf(shortest[0] * shortest[0] + shortest[1] * shortest[1] +
							   shortest[2] * shortest[2] + shortest[3] * shortest[3]);
	for (int i = 0; i < 4; ++i)
		shortest[i] /= length;
	/* then the turn around the axis: twist * shortest */
	const float half = LX_PI * a;
	const float twist[4] = { cosf(half), to[0] * sinf(half), to[1] * sinf(half), to[2] * sinf(half) };
	q[0] = twist[0] * shortest[0] - twist[1] * shortest[1] - twist[2] * shortest[2] - twist[3] * shortest[3];
	q[1] = twist[0] * shortest[1] + twist[1] * shortest[0] + twist[2] * shortest[3] - twist[3] * shortest[2];
	q[2] = twist[0] * shortest[2] - twist[1] * shortest[3] + twist[2] * shortest[0] + twist[3] * shortest[1];
	q[3] = twist[0] * shortest[3] + twist[1] * shortest[2] - twist[2] * shortest[1] + twist[3] * shortest[0];
}

/* Adds the copies of layer `layer_index` to the effect, with their random values. A fallback layer gets one
   copy, which takes its random values from the volume copy `fallback_for_copy`; other layers pass -1. */
static void lx_add_layer_copies(LxEffect* effect, int layer_index, int fallback_for_copy) {
	const XwaEffectLayer* layer = XwaExplosionEffects_Layer(layer_index);
	if (!layer)
		return;
	LxRandom r = { effect, layer_index, 0xffffffffu };
	int count = fallback_for_copy < 0
					? XwaExplosionEffects_CopyCount(&effect->record, effect->explosion_id, layer_index)
					: 1;
	if (effect->copy_count + count > LX_MAX_EFFECT_COPIES) {
		g.dropped += effect->copy_count + count - LX_MAX_EFFECT_COPIES;
		count = LX_MAX_EFFECT_COPIES - effect->copy_count;
	}
	if (count <= 0)
		return;
	LxCopy* grown = realloc(effect->copies, sizeof *grown * (size_t)(effect->copy_count + count));
	if (!grown)
		return;
	effect->copies = grown;
	/* the turn of an even spread, the same for all of the layer's copies */
	float pattern[4];
	lx_random_rotation(lx_random_fraction(&r, XWA_EFFECT_KEY_PATTERN),
					   lx_random_fraction(&r, XWA_EFFECT_KEY_PATTERN + 200),
					   lx_random_fraction(&r, XWA_EFFECT_KEY_PATTERN + 300), pattern);
	const float pattern_angle = 2.0f * LX_PI * lx_random_fraction(&r, XWA_EFFECT_KEY_PATTERN + 400);
	for (int k = 0; k < count; ++k) {
		LxCopy* copy = &effect->copies[effect->copy_count];
		memset(copy, 0, sizeof *copy);
		r.copy_index = fallback_for_copy >= 0 ? (uint32_t)fallback_for_copy : (uint32_t)k;
		copy->layer_index = layer_index;
		copy->copy_index = (uint32_t)k;
		copy->fallback_for_copy = fallback_for_copy;
		copy->kind = layer->kind;
		copy->motion = layer->motion;
		copy->linger = layer->linger;
		copy->loop = layer->loop;
		/* the values that decide when it plays, as the game counted them for the explosion's lifetime */
		XwaEffectCopyTiming timing;
		XwaExplosionEffects_CopyTiming(&effect->record, effect->explosion_id, layer_index, r.copy_index,
									   &timing);
		copy->size = timing.size_m * AERON_OPT_UNITS_PER_METER;
		copy->size_end = layer->kind == XWA_EFFECT_LAYER_SHOCKWAVE
							 ? lx_random_length(&r, &layer->size_end, XWA_EFFECT_KEY_SIZE_END)
							 : copy->size;
		copy->delay_s = timing.delay_s;
		copy->play_speed = timing.play_speed;
		copy->start_s = timing.start_s;
		copy->duration_s = timing.duration_s;
		copy->frames_per_s = timing.frames_per_s;
		copy->fade_in_s = lx_random_value(&r, &layer->fade_in_ms, XWA_EFFECT_KEY_FADE_IN, 0) * 0.001f;
		copy->fade_out_s = lx_random_value(&r, &layer->fade_out_ms, XWA_EFFECT_KEY_FADE_OUT, 0) * 0.001f;
		copy->opacity = lx_random_value(&r, &layer->opacity, XWA_EFFECT_KEY_OPACITY, 0);
		copy->roll = layer->random_roll
						 ? 2.0f * LX_PI * lx_random_fraction(&r, XWA_EFFECT_KEY_ROLL)
						 : lx_random_value(&r, &layer->roll_degrees, XWA_EFFECT_KEY_ROLL, 0) * LX_PI / 180.0f;
		copy->roll_rate =
			lx_random_value(&r, &layer->roll_rate_degrees, XWA_EFFECT_KEY_ROLL_RATE, 0) * LX_PI / 180.0f;
		copy->mirror = layer->mirror == XWA_EFFECT_MIRROR_RANDOM
						   ? lx_random_fraction(&r, XWA_EFFECT_KEY_MIRROR) < 0.5f
						   : layer->mirror == XWA_EFFECT_MIRROR_YES;
		for (int ch = 0; ch < 3; ++ch) {
			copy->smoke_tint[ch] =
				lx_random_value(&r, &layer->smoke_tint[ch], XWA_EFFECT_KEY_SMOKE_TINT + (uint32_t)ch, 0);
			copy->fire_tint[ch] =
				lx_random_value(&r, &layer->fire_tint[ch], XWA_EFFECT_KEY_FIRE_TINT + (uint32_t)ch, 0);
			copy->color[ch] = lx_random_value(&r, &layer->color[ch], XWA_EFFECT_KEY_COLOR + (uint32_t)ch, 0);
		}
		copy->fire_brightness =
			lx_random_value(&r, &layer->fire_brightness, XWA_EFFECT_KEY_FIRE_BRIGHTNESS, 0);
		copy->smoke_lighting = lx_random_value(&r, &layer->smoke_lighting, XWA_EFFECT_KEY_SMOKE_LIGHTING, 0);
		for (int p = 0; p < layer->lens_flare_count; ++p)
			copy->lens_flare_strength[p] = lx_random_value(&r, &layer->lens_flare_strength[p],
														   XWA_EFFECT_KEY_LENS_FLARE + (uint32_t)p, 0);
		lx_copy_offset(effect, layer, &r, k, count, pattern, pattern_angle, copy->offset);
		if (layer->motion == XWA_EFFECT_MOTION_SOURCE) {
			/* the effect's axes are the source's when the explosion started */
			const float axes[3][3] = {
				{ effect->axes[XWA_EFFECT_AXIS_RIGHT][0], effect->axes[XWA_EFFECT_AXIS_RIGHT][1],
				  effect->axes[XWA_EFFECT_AXIS_RIGHT][2] },
				{ effect->axes[XWA_EFFECT_AXIS_FORWARD][0], effect->axes[XWA_EFFECT_AXIS_FORWARD][1],
				  effect->axes[XWA_EFFECT_AXIS_FORWARD][2] },
				{ effect->axes[XWA_EFFECT_AXIS_UP][0], effect->axes[XWA_EFFECT_AXIS_UP][1],
				  effect->axes[XWA_EFFECT_AXIS_UP][2] },
			};
			lx_world_to_model(axes, copy->offset, copy->source_offset);
		}
		if (layer->offset_kind == XWA_EFFECT_OFFSET_ALONG_AXIS &&
			layer->offset_axis == XWA_EFFECT_AXIS_CAMERA)
			copy->camera_offset = lx_random_length(&r, &layer->offset, XWA_EFFECT_KEY_OFFSET);
		copy->min_distance = lx_random_length(&r, &layer->min_distance, XWA_EFFECT_KEY_MIN_DISTANCE);
		if (layer->motion == XWA_EFFECT_MOTION_THROWN)
			lx_copy_throw(effect, layer, &r, copy->offset, copy);
		if (layer->kind == XWA_EFFECT_LAYER_SHOCKWAVE)
			lx_shockwave_plane(effect, layer, &r, copy);
		if (layer->kind == XWA_EFFECT_LAYER_VOLUME)
			lx_volume_rotation(effect, layer, &r, copy->volume_rotation);
		++effect->copy_count;
	}
}

/* When copy `copy` stops showing, in seconds since the explosion started; INFINITY for a loop. */
static float lx_copy_end_time(const LxCopy* copy) {
	const XwaEffectLayer* layer = XwaExplosionEffects_Layer(copy->layer_index);
	switch (copy->kind) {
		case XWA_EFFECT_LAYER_SIXWAY: {
			const AeronSixwayEffectAsset* flipbook = lx_find_flipbook(layer->asset);
			if (copy->loop)
				return INFINITY;
			const float length = flipbook ? AeronSixwayEffect_Duration(flipbook) : 0.0f;
			return copy->delay_s + fmaxf(length - copy->start_s, 0.0f) / copy->play_speed;
		}
		case XWA_EFFECT_LAYER_VOLUME: {
			const AeronVolumeEffectAsset* volume = XwaVolumeExplosions_NamedAsset(layer->asset);
			const float length =
				volume ? (float)AeronVolumeEffect_FrameCount(volume) * AeronVolumeEffect_FrameSeconds(volume)
					   : 0.0f;
			return copy->delay_s + fmaxf(length - copy->start_s, 0.0f) / copy->play_speed;
		}
		case XWA_EFFECT_LAYER_SPRITE: {
			if (copy->duration_s > 0.0f)
				return copy->delay_s + copy->duration_s;
			if (copy->loop)
				return INFINITY;
			if (!(copy->frames_per_s > 0.0f))
				return copy->delay_s;
			/* each image once, at frames_per_s. If the group isn't loaded yet, a minute, until
			   lx_add_copy_item knows its images. */
			int images = 0;
			float widest = 0.0f;
			if (!lx_image_group_size(g.assets, layer->image_group, &images, &widest))
				return copy->delay_s + 60.0f;
			return copy->delay_s + (float)images / (copy->frames_per_s * copy->play_speed);
		}
		default:
			return copy->delay_s + copy->duration_s;
	}
}

/* The index of volume `name` in XwaExplosionEffects_VolumeAt, or -1. */
static int lx_volume_index(const char* name) {
	for (int i = 0; i < XwaExplosionEffects_VolumeCount(); ++i)
		if (strcmp(XwaExplosionEffects_VolumeAt(i), name) == 0)
			return i;
	return -1;
}

/* Adds the fallback of volume copy `volume_copy`, in its place: its layer's `fallback`, or the volume's flat
   flipbook drawn as a sprite. */
static void lx_add_fallback_copy(LxEffect* effect, int volume_copy) {
	const XwaEffectLayer* layer = XwaExplosionEffects_Layer(effect->copies[volume_copy].layer_index);
	const int first = effect->copy_count;
	if (layer->fallback_layer >= 0) {
		lx_add_layer_copies(effect, layer->fallback_layer, volume_copy);
		if (effect->copy_count == first)
			return;
		LxCopy* fallback = &effect->copies[first];
		const LxCopy* volume = &effect->copies[volume_copy];
		memcpy(fallback->offset, volume->offset, sizeof fallback->offset);
		memcpy(fallback->source_offset, volume->source_offset, sizeof fallback->source_offset);
		fallback->camera_offset = volume->camera_offset;
		memcpy(fallback->direction, volume->direction, sizeof fallback->direction);
		memcpy(fallback->acceleration, volume->acceleration, sizeof fallback->acceleration);
		fallback->motion = volume->motion, fallback->throw_speed = volume->throw_speed;
		fallback->inherit = volume->inherit, fallback->drag = volume->drag;
		fallback->delay_s = volume->delay_s;
		fallback->end_s = lx_copy_end_time(fallback);
		return;
	}
	const int volume_index = lx_volume_index(layer->asset);
	LxCopy* grown =
		volume_index >= 0 ? realloc(effect->copies, sizeof *grown * (size_t)(effect->copy_count + 1)) : NULL;
	if (!grown)
		return;
	effect->copies = grown;
	LxCopy* fallback = &effect->copies[effect->copy_count++];
	*fallback = effect->copies[volume_copy];
	fallback->kind = XWA_EFFECT_LAYER_SPRITE;
	fallback->draws_volume_flipbook = 1;
	fallback->image_group = XwaRemasterAssets_EffectVolumeGroup(volume_index);
	fallback->fallback_for_copy = volume_copy;
	fallback->mirror = 0;
	for (int ch = 0; ch < 3; ++ch)
		fallback->color[ch] = 1.0f;
}

/* Makes the effect's copies: those of its variant's layers, then each volume copy's fallback. */
static void lx_add_copies(LxEffect* effect) {
	const XwaEffectVariant* variant =
		XwaExplosionEffects_EffectVariant(effect->effect_index, effect->variant);
	if (!variant)
		return;
	for (int k = variant->first_layer; k < variant->first_layer + variant->layer_count; ++k)
		lx_add_layer_copies(effect, k, -1);
	for (int k = 0; k < effect->copy_count; ++k)
		effect->copies[k].end_s = lx_copy_end_time(&effect->copies[k]);
	const int layer_copies = effect->copy_count;
	for (int k = 0; k < layer_copies && effect->copy_count < LX_MAX_EFFECT_COPIES; ++k)
		if (effect->copies[k].kind == XWA_EFFECT_LAYER_VOLUME)
			lx_add_fallback_copy(effect, k);
}

/* The effect's axes, fixed when the explosion starts: the orientation of what blew up when it did (the
 * record's source rows), or else of the explosion object; and the normal of the surface, or else up. */
static void lx_set_axes(LxEffect* effect, const XwaFlightObject* f) {
	/* rows of right, forward and up, in Q15, as XwaFlightObject.rows */
	float rows[9];
	const int has_source = effect->record.source_slot != XWA_EFFECT_RECORD_NO_SLOT;
	for (int i = 0; i < 9; ++i)
		rows[i] = has_source         ? (float)effect->record.source_rows[i] / 32768.0f
				  : f && f->has_mobj ? (float)f->rows[i] / 32768.0f
									 : (i == 0 || i == 4 || i == 8 ? 1.0f : 0.0f);
	for (int i = 0; i < 3; ++i) {
		effect->axes[XWA_EFFECT_AXIS_RIGHT][i] = rows[i];
		effect->axes[XWA_EFFECT_AXIS_FORWARD][i] = rows[3 + i];
		effect->axes[XWA_EFFECT_AXIS_UP][i] = rows[6 + i];
	}
	for (int a = 0; a < 3; ++a)
		if (!(lx_normalize(effect->axes[a]) > 0.0f))
			memset(effect->axes[a], 0, sizeof effect->axes[a]), effect->axes[a][a] = 1.0f;
	float* normal = effect->axes[XWA_EFFECT_AXIS_NORMAL];
	memcpy(normal, effect->axes[XWA_EFFECT_AXIS_UP], sizeof effect->axes[XWA_EFFECT_AXIS_UP]);
	if (effect->record.flags & XWA_EXPLOSION_RECORD_HAS_NORMAL) {
		/* the record's normal is in the source's OPT axes: right * x - forward * y + up * z */
		const float* n = effect->record.normal;
		float world[3];
		for (int i = 0; i < 3; ++i)
			world[i] = effect->axes[XWA_EFFECT_AXIS_RIGHT][i] * n[0] -
					   effect->axes[XWA_EFFECT_AXIS_FORWARD][i] * n[1] +
					   effect->axes[XWA_EFFECT_AXIS_UP][i] * n[2];
		if (lx_normalize(world) > 0.0f)
			memcpy(normal, world, sizeof world);
	}
}

/* Sets up `effect` for an explosion: its record, its axes and its copies. `f` is the explosion object, or NULL
   for an explosion without one. */
static void lx_setup_effect(LxEffect* effect, const XwaExplosionRecord* record, uint16_t slot,
							uint32_t explosion_id, const double world[3], const XwaFlightObject* f) {
	memset(effect, 0, sizeof *effect);
	effect->id = g.next_id++;
	if (g.next_id == 0)
		g.next_id = 1;
	effect->explosion_id = explosion_id;
	effect->start_tick = record->start_tick;
	effect->slot = slot;
	effect->effect_index = record->effect;
	effect->variant = record->variant;
	effect->record = *record;
	effect->explosion_exists = f != NULL;
	memcpy(effect->explosion_world, world, sizeof effect->explosion_world);
	effect->seen_tick = g.effect_tick;
	lx_set_axes(effect, f);
	lx_add_copies(effect);
	for (int k = 0; k < effect->copy_count; ++k)
		if (effect->copies[k].motion == XWA_EFFECT_MOTION_SOURCE)
			effect->tracks_source = 1;
	const XwaEffectVariant* variant =
		XwaExplosionEffects_EffectVariant(effect->effect_index, effect->variant);
	const XwaEffectLayer* first = variant ? XwaExplosionEffects_Layer(variant->first_layer) : NULL;
	effect->light_on_source = first && first->motion == XWA_EFFECT_MOTION_SOURCE;
}

/* Starts drawing the effect of an explosion. `f` is the explosion object, or NULL for an explosion that the
   game couldn't place. */
static LxEffect* lx_start_effect(const XwaExplosionRecord* record, uint16_t slot, uint32_t explosion_id,
								 const int32_t world[3], const XwaFlightObject* f) {
	if (g.effect_count >= LX_MAX_EFFECTS) {
		++g.dropped;
		return NULL;
	}
	if (!(g.effect_count % 64)) {
		LxEffect* grown = realloc(g.effects, sizeof *grown * (size_t)(g.effect_count + 64));
		if (!grown)
			return NULL;
		g.effects = grown;
	}
	LxEffect* effect = &g.effects[g.effect_count++];
	const double position[3] = { (double)world[0], (double)world[1], (double)world[2] };
	lx_setup_effect(effect, record, slot, explosion_id, position, f);
	return effect;
}

/* ---- each frame ---- */

static int lx_reserve_slots(uint32_t count) {
	if (count <= g.slot_capacity)
		return 1;
	uint32_t capacity = g.slot_capacity ? g.slot_capacity : 512;
	while (capacity < count)
		capacity *= 2;
	int* grown = realloc(g.effect_of_slot, sizeof *grown * capacity);
	if (!grown)
		return 0;
	memset(grown + g.slot_capacity, 0, sizeof *grown * (capacity - g.slot_capacity));
	g.effect_of_slot = grown, g.slot_capacity = capacity;
	return 1;
}

/* Where the explosion is at the frame's tick. Once the game has ended it, it moves on at its last velocity.
 */
static void lx_explosion_position(const LxEffect* effect, double out[3]) {
	const float elapsed_s =
		effect->explosion_exists
			? 0.0f
			: (float)((double)(g.effect_tick - effect->seen_tick) * XWA_SNAP_GAME_TICK_SECONDS);
	for (int i = 0; i < 3; ++i)
		out[i] = effect->explosion_world[i] + (double)(effect->velocity[i] * elapsed_s);
}

static XwaExplosionItem* lx_new_item(void) {
	if (!g.items)
		g.items = malloc(sizeof *g.items * LX_MAX_ITEMS);
	if (!g.items || g.item_count >= LX_MAX_ITEMS) {
		++g.dropped;
		return NULL;
	}
	XwaExplosionItem* item = &g.items[g.item_count++];
	memset(item, 0, sizeof *item);
	return item;
}

static void lx_to_scene(const XwaExplosionLayersFrame* frame, const double world[3], float out[3]) {
	for (int i = 0; i < 3; ++i)
		out[i] = (float)(world[i] - (double)frame->origin_world[i]);
}

/* Whether a view sees a sphere at `scene_pos`. */
static int lx_visible(const XwaExplosionLayersFrame* frame, const float scene_pos[3], float radius) {
	for (int v = 0; v < frame->views; ++v) {
		int inside = 1;
		for (int k = 0; k < 5 && inside; ++k) {
			const float* plane = frame->frustums[v][k];
			inside = plane[0] * scene_pos[0] + plane[1] * scene_pos[1] + plane[2] * scene_pos[2] + plane[3] >=
					 -radius;
		}
		if (inside)
			return 1;
	}
	return frame->views == 0;
}

/* How many pixels wide something `width` wide at `scene_pos` is on the main view's screen. */
static float lx_pixels_wide(const XwaExplosionLayersFrame* frame, const float scene_pos[3], float width) {
	const float d[3] = { scene_pos[0] - frame->camera_scene_pos[0], scene_pos[1] - frame->camera_scene_pos[1],
						 scene_pos[2] - frame->camera_scene_pos[2] };
	const float distance = sqrtf(lx_dot(d, d));
	return distance > 1.0f ? width * frame->focal_px / distance : 1e30f;
}

/* Where something thrown from `start` at `velocity`, slowed by `drag` and pulled by `acceleration`, is after
   `t` seconds. With drag k and acceleration a, the position is x0 + (a/k) t + (v0 - a/k)(1 - e^(-kt)) / k,
   and x0 + v0 t + a t^2 / 2 without drag. Unlike stepping the motion each frame, this gives the same path at
   any frame rate. */
static void lx_thrown_position(const double start[3], const float velocity[3], float drag,
							   const float acceleration[3], float t, double out[3]) {
	for (int i = 0; i < 3; ++i) {
		double moved;
		if (drag > 1e-6f) {
			const double k = drag, terminal = acceleration[i] / k;
			moved = terminal * t + (velocity[i] - terminal) * (1.0 - exp(-k * t)) / k;
		} else {
			moved = velocity[i] * t + 0.5 * acceleration[i] * t * t;
		}
		out[i] = start[i] + moved;
	}
}

/* ---- the source, for `motion: source` ---- */

/* Updates what the effect knows of its source from the frame's snapshot. The source is the object in the
   record's slot, while it has the record's type and isn't an explosion: a craft that blew up is gone. Once
   gone, it stays gone, so that a new object in the slot isn't taken for it. */
static void lx_track_source(LxEffect* effect) {
	if (!effect->tracks_source || effect->source_gone)
		return;
	const XwaFlightObject* source = effect->record.source_slot != XWA_EFFECT_RECORD_NO_SLOT
										? XwaSnapshot_FlightObjectAtSlot(g.snap, effect->record.source_slot)
										: NULL;
	if (!source || !source->has_mobj || source->object_type != effect->record.source_type ||
		source->genus == XWA_SNAP_GENUS_EXPLOSION || source->render_region != g.region) {
		effect->source_gone = 1;
		return;
	}
	const uint32_t ticks = g.effect_tick - effect->source_seen_tick;
	if (effect->source_known && ticks > 0) {
		const float elapsed_s = (float)((double)ticks * XWA_SNAP_GAME_TICK_SECONDS);
		for (int i = 0; i < 3; ++i)
			effect->source_velocity[i] =
				(float)(((double)source->world_pos[i] - effect->source_world[i]) / elapsed_s);
	}
	for (int i = 0; i < 3; ++i) {
		effect->source_world[i] = (double)source->world_pos[i];
		for (int a = 0; a < 3; ++a)
			effect->source_axes[a][i] = (float)source->rows[3 * a + i] / 32768.0f;
	}
	for (int a = 0; a < 3; ++a)
		if (!(lx_normalize(effect->source_axes[a]) > 0.0f))
			memset(effect->source_axes[a], 0, sizeof effect->source_axes[a]),
				effect->source_axes[a][a] = 1.0f;
	if (!effect->source_known && !(effect->record.flags & XWA_EXPLOSION_RECORD_HAS_POINT)) {
		/* Without a point, use the explosion's place on the source when the source is first seen. */
		float d[3];
		for (int i = 0; i < 3; ++i)
			d[i] = (float)(effect->explosion_world[i] - effect->source_world[i]);
		lx_world_to_model((const float (*)[3])effect->source_axes, d, effect->record.local_position);
		effect->record.flags |= XWA_EXPLOSION_RECORD_HAS_POINT;
	}
	effect->source_seen_tick = g.effect_tick;
	effect->source_known = 1;
}

/* Where the source is at the frame's tick, and its axes. Once gone, it moves on at its last velocity and
   keeps its last axes. Returns 0 when the source has never been seen. */
static int lx_source_now(const LxEffect* effect, double world[3], float axes[3][3]) {
	if (!effect->source_known)
		return 0;
	const float elapsed_s =
		effect->source_gone
			? (float)((double)(g.effect_tick - effect->source_seen_tick) * XWA_SNAP_GAME_TICK_SECONDS)
			: 0.0f;
	for (int i = 0; i < 3; ++i)
		world[i] = effect->source_world[i] + (double)(effect->source_velocity[i] * elapsed_s);
	memcpy(axes, effect->source_axes, sizeof effect->source_axes);
	return 1;
}

/* Where a point on the source is now: the record's point, moved by `extra` (in the source's model axes, game
   units). Returns 0 when the source has never been seen. */
static int lx_point_on_source(const LxEffect* effect, const float extra[3], double out[3]) {
	double source[3];
	float axes[3][3];
	if (!lx_source_now(effect, source, axes))
		return 0;
	float local[3] = { 0.0f, 0.0f, 0.0f }, moved[3];
	for (int i = 0; i < 3; ++i)
		local[i] = ((effect->record.flags & XWA_EXPLOSION_RECORD_HAS_POINT) ? effect->record.local_position[i]
																			: 0.0f) +
				   (extra ? extra[i] : 0.0f);
	lx_model_to_world(axes, local, moved);
	for (int i = 0; i < 3; ++i)
		out[i] = source[i] + (double)moved[i];
	return 1;
}

/* Where copy `copy` is at `t` seconds since the explosion started, in the world, before its offset toward the
   camera. */
static void lx_copy_position_in_world(LxEffect* effect, LxCopy* copy, float t, double out[3]) {
	if (copy->motion == XWA_EFFECT_MOTION_SOURCE && lx_point_on_source(effect, copy->source_offset, out))
		return;
	double explosion[3];
	lx_explosion_position(effect, explosion);
	if (copy->motion == XWA_EFFECT_MOTION_OBJECT || copy->motion == XWA_EFFECT_MOTION_SOURCE) {
		for (int i = 0; i < 3; ++i)
			out[i] = explosion[i] + (double)copy->offset[i];
		return;
	}
	const float since_start = fmaxf(t - copy->delay_s, 0.0f);
	if (!copy->has_start) {
		/* On its first frame the copy may already have started a little earlier: where the explosion was
		   then. */
		const float back_s = effect->explosion_exists ? since_start : 0.0f;
		for (int i = 0; i < 3; ++i) {
			copy->start_world[i] =
				explosion[i] - (double)(effect->velocity[i] * back_s) + (double)copy->offset[i];
			copy->start_velocity[i] =
				copy->motion == XWA_EFFECT_MOTION_THROWN
					? copy->direction[i] * copy->throw_speed + copy->inherit * effect->velocity[i]
					: 0.0f;
		}
		copy->has_start = 1;
	}
	if (copy->motion == XWA_EFFECT_MOTION_STILL) {
		memcpy(out, copy->start_world, sizeof copy->start_world);
		return;
	}
	lx_thrown_position(copy->start_world, copy->start_velocity, copy->drag, copy->acceleration, since_start,
					   out);
}

/* Copy `copy`'s opacity at `t`, faded in after its start and out before its end. */
static float lx_copy_opacity(const LxCopy* copy, float t) {
	float opacity = copy->opacity;
	if (copy->fade_in_s > 0.0f)
		opacity *= fminf(fmaxf((t - copy->delay_s) / copy->fade_in_s, 0.0f), 1.0f);
	if (copy->fade_out_s > 0.0f && isfinite(copy->end_s))
		opacity *= fminf(fmaxf((copy->end_s - t) / copy->fade_out_s, 0.0f), 1.0f);
	return opacity;
}

/* Adds a volume copy to the frame's volume layers. Returns the layer's id, or 0 when its volume isn't
   loaded. */
static uint32_t lx_add_volume_layer(const XwaExplosionLayersFrame* frame, const LxEffect* effect,
									const LxCopy* copy, int copy_index, float t, const double world[3]) {
	const XwaEffectLayer* layer = XwaExplosionEffects_Layer(copy->layer_index);
	const AeronVolumeEffectAsset* volume = XwaVolumeExplosions_NamedAsset(layer->asset);
	const float frame_s = volume ? AeronVolumeEffect_FrameSeconds(volume) : 0.0f;
	if (!volume || !(frame_s > 0.0f))
		return 0;
	if (g.volume_count >= g.volume_capacity) {
		const int capacity = g.volume_capacity ? g.volume_capacity * 2 : 64;
		XwaExplosionVolumeLayer* grown = realloc(g.volumes, sizeof *grown * (size_t)capacity);
		if (!grown)
			return 0;
		g.volumes = grown, g.volume_capacity = capacity;
	}
	XwaExplosionVolumeLayer* out = &g.volumes[g.volume_count++];
	memset(out, 0, sizeof *out);
	out->id = XwaEffectHash(effect->id, 0, (uint32_t)copy_index, 0, 0) | 1u;
	out->asset = layer->asset;
	memcpy(out->world, world, sizeof out->world);
	lx_to_scene(frame, world, out->scene_pos);
	out->half_size = 0.5f * copy->size;
	out->volume_frame = ((t - copy->delay_s) * copy->play_speed + copy->start_s) / frame_s;
	memcpy(out->rotation, copy->volume_rotation, sizeof out->rotation);
	return out->id;
}

/* The stretch of `flipbook` that six-way layer `layer` loops over, in seconds of the flipbook; all zero when
   it doesn't loop. */
static AeronSixwayEffectLoop lx_sixway_loop(const XwaEffectLayer* layer,
											const AeronSixwayEffectAsset* flipbook) {
	AeronSixwayEffectLoop loop = { 0.0f, 0.0f, 0.0f };
	if (!layer->loop || !flipbook)
		return loop;
	loop.from = 0.001f * layer->loop_from_ms;
	loop.to = layer->loop_to_ms > 0.0f ? 0.001f * layer->loop_to_ms : AeronSixwayEffect_Duration(flipbook);
	loop.blend = 0.001f * layer->loop_blend_ms;
	return loop;
}

/* Whether copy `copy` keeps playing after its explosion has ended. A loop doesn't. All the copies of an
   explosion that the game couldn't place play, as it never existed. */
static int lx_copy_outlives_explosion(const LxEffect* effect, const LxCopy* copy) {
	return (copy->linger || effect->unplaced) && isfinite(copy->end_s);
}

/* Where copy `copy` is at `t` seconds since the explosion started, in the world: moved toward the camera by
   its camera offset, but no closer than one unit in front of it. */
static void lx_copy_position(LxEffect* effect, LxCopy* copy, float t, double out[3]) {
	lx_copy_position_in_world(effect, copy, t, out);
	if (!(copy->camera_offset > 0.0f))
		return;
	const double d[3] = { g.camera_world[0] - out[0], g.camera_world[1] - out[1],
						  g.camera_world[2] - out[2] };
	const double distance = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
	const double moved = fmin((double)copy->camera_offset, distance - 1.0);
	if (!(moved > 0.0))
		return;
	for (int i = 0; i < 3; ++i)
		out[i] += d[i] / distance * moved;
}

/* The image of a sprite, flash or shockwave copy at `since_start` seconds after the copy started, and its
   half width and height. Returns 0 when it has nothing to show. */
static int lx_copy_image(const XwaExplosionLayersFrame* frame, LxCopy* copy, float since_start, int* group,
						 int* image, float* half_width, float* half_height) {
	const XwaEffectLayer* layer = XwaExplosionEffects_Layer(copy->layer_index);
	int images = 0;
	float widest = 0.0f;
	*group = copy->draws_volume_flipbook ? copy->image_group : layer->image_group;
	if (*group == 0 || !lx_image_group_size(frame->assets, *group, &images, &widest))
		return 0;
	if (copy->draws_volume_flipbook) {
		/* the flipbook's image for the volume's frame */
		const AeronVolumeEffectAsset* volume = XwaVolumeExplosions_NamedAsset(layer->asset);
		const float frame_s = volume ? AeronVolumeEffect_FrameSeconds(volume) : 0.0f;
		const int frames = volume ? AeronVolumeEffect_FrameCount(volume) : 0;
		if (!(frame_s > 0.0f) || frames < 1)
			return 0;
		*image = (int)floorf((since_start * copy->play_speed + copy->start_s) / frame_s * (float)images /
							 (float)frames);
	} else if (copy->kind == XWA_EFFECT_LAYER_SPRITE && copy->frames_per_s > 0.0f) {
		*image = (int)floorf(since_start * copy->play_speed * copy->frames_per_s);
		if (copy->duration_s <= 0.0f && !copy->loop)
			copy->end_s = copy->delay_s + (float)images / (copy->frames_per_s * copy->play_speed);
		if (copy->loop)
			*image %= images;
		else if (*image >= images)
			return 0;
	} else if (copy->kind == XWA_EFFECT_LAYER_SPRITE) {
		/* each image once over its duration */
		*image = copy->duration_s > 0.0f ? (int)floorf(since_start / copy->duration_s * (float)images) : 0;
	} else {
		*image = layer->frame - 1;
	}
	*image = *image < 0 ? 0 : *image >= images ? images - 1 : *image;
	XwaAssetRef ref;
	if (!XwaRemasterAssets_FlightAtlasFrame(frame->assets, *group, *image, &ref))
		return 0;
	const float w = (float)(ref.classic_w > 0 ? ref.classic_w : ref.w);
	const float h = (float)(ref.classic_h > 0 ? ref.classic_h : ref.h);
	float width = copy->kind == XWA_EFFECT_LAYER_SHOCKWAVE
					  ? copy->size + (copy->size_end - copy->size) *
										 fminf(fmaxf(since_start / copy->duration_s, 0.0f), 1.0f)
					  : copy->size;
	/* a size per pixel of the widest image */
	if (copy->kind == XWA_EFFECT_LAYER_SPRITE && !copy->draws_volume_flipbook && layer->size.per_pixel)
		width *= widest;
	/* A sprite's size is its widest image's; its other images keep their width relative to it. */
	*half_width = 0.5f * width * (copy->kind == XWA_EFFECT_LAYER_SPRITE && widest > 0.0f ? w / widest : 1.0f);
	*half_height = w > 0.0f ? *half_width * h / w : *half_width;
	return 1;
}

/* Adds copy `copy`'s item to the frame, if it shows at `t`. For a volume copy, adds its volume layer and its
   fallback's item, marked with the layer's id; a fallback is skipped otherwise (`fallback_for_volume` 0). */
static void lx_add_copy_item(const XwaExplosionLayersFrame* frame, LxEffect* effect, LxCopy* copy,
							 int copy_index, float t, uint32_t fallback_for_volume) {
	const XwaEffectLayer* layer = XwaExplosionEffects_Layer(copy->layer_index);
	if (t < copy->delay_s || t >= copy->end_s ||
		(!effect->explosion_exists && !lx_copy_outlives_explosion(effect, copy)) ||
		(copy->fallback_for_copy >= 0 && !fallback_for_volume))
		return;
	double world[3];
	lx_copy_position(effect, copy, t, world);
	if (copy->kind == XWA_EFFECT_LAYER_VOLUME) {
		const uint32_t id = lx_add_volume_layer(frame, effect, copy, copy_index, t, world);
		for (int k = 0; id && k < effect->copy_count; ++k)
			if (effect->copies[k].fallback_for_copy == copy_index)
				lx_add_copy_item(frame, effect, &effect->copies[k], k, t, id);
		return;
	}
	const float since_start = t - copy->delay_s;
	const float opacity = lx_copy_opacity(copy, t);
	if (!(opacity > 0.0f))
		return;
	float scene_pos[3];
	lx_to_scene(frame, world, scene_pos);
	float half_width = 0.5f * copy->size, half_height = half_width;
	const AeronSixwayEffectAsset* flipbook = NULL;
	float sixway_time = 0.0f;
	int group = 0, image = 0;
	if (copy->kind == XWA_EFFECT_LAYER_SIXWAY) {
		flipbook = lx_find_flipbook(layer->asset);
		if (!flipbook || !(AeronSixwayEffect_BoxSize(flipbook) > 0.0f))
			return;
		sixway_time = since_start * copy->play_speed + copy->start_s;
		/* the picture is wider than the smoke's box */
		half_width = half_height =
			0.5f * copy->size * AeronSixwayEffect_PictureSize(flipbook) / AeronSixwayEffect_BoxSize(flipbook);
	} else if (!lx_copy_image(frame, copy, since_start, &group, &image, &half_width, &half_height)) {
		return;
	}
	if (copy->min_distance > 0.0f) {
		/* closer than min_distance, drawn as big as it looks from there */
		const float d[3] = { scene_pos[0] - frame->camera_scene_pos[0],
							 scene_pos[1] - frame->camera_scene_pos[1],
							 scene_pos[2] - frame->camera_scene_pos[2] };
		const float distance = sqrtf(lx_dot(d, d));
		if (distance < copy->min_distance) {
			half_width *= distance / copy->min_distance;
			half_height *= distance / copy->min_distance;
		}
	}
	if (!lx_visible(frame, scene_pos, 1.42f * fmaxf(half_width, half_height)))
		return;
	const float pixels = lx_pixels_wide(frame, scene_pos, 2.0f * half_width);
	if (pixels < layer->min_screen_px || (copy->copy_index > 0 && pixels < LX_EXTRA_COPY_MIN_PX))
		return;
	XwaExplosionItem* item = lx_new_item();
	if (!item)
		return;
	item->effect_id = effect->id;
	item->fallback_for_volume = fallback_for_volume;
	memcpy(item->world, world, sizeof item->world);
	memcpy(item->scene_pos, scene_pos, sizeof item->scene_pos);
	item->half_width = half_width;
	item->half_height = half_height;
	item->roll = copy->roll + copy->roll_rate * since_start;
	item->opacity = opacity;
	if (copy->previous_frame + 1 == g.frame) {
		lx_to_scene(frame, copy->previous_world, item->previous_scene_pos);
		item->previous_half_width = copy->previous_half_width;
		item->previous_half_height = copy->previous_half_height;
		item->previous_roll = copy->previous_roll;
		item->has_previous = 1;
	}
	memcpy(copy->previous_world, world, sizeof copy->previous_world);
	copy->previous_half_width = half_width, copy->previous_half_height = half_height;
	copy->previous_roll = item->roll;
	copy->previous_frame = g.frame;
	if (flipbook) {
		item->kind = XWA_EXPLOSION_ITEM_SIXWAY;
		item->sixway = flipbook;
		item->sixway_flipbook = lx_pool_flipbook(layer->asset);
		item->sixway_time = sixway_time;
		item->sixway_loop = lx_sixway_loop(layer, flipbook);
		item->smoke_lighting = copy->smoke_lighting;
		AeronSceneSixwayEffectLook_Default(&item->look);
		for (int ch = 0; ch < 3; ++ch) {
			item->look.smoke_tint[ch] = copy->smoke_tint[ch];
			item->look.fire_tint[ch] = copy->fire_tint[ch];
		}
		item->look.fire_brightness = copy->fire_brightness;
		item->look.opacity = opacity;
		item->look.mirror = copy->mirror;
		item->look.fire_ramp_count = layer->fire_ramp_count;
		memcpy(item->look.fire_ramp_at, layer->fire_ramp_at, sizeof layer->fire_ramp_at);
		memcpy(item->look.fire_ramp_color, layer->fire_ramp_color, sizeof layer->fire_ramp_color);
		return;
	}
	item->kind =
		copy->kind == XWA_EFFECT_LAYER_SHOCKWAVE ? XWA_EXPLOSION_ITEM_SHOCKWAVE : XWA_EXPLOSION_ITEM_SPRITE;
	item->image_group = group;
	item->image = image;
	item->mirror = copy->mirror;
	const int volume_index = copy->draws_volume_flipbook ? -1 - copy->image_group : -1;
	if (volume_index >= 0 && volume_index < XwaExplosionEffects_VolumeCount() && g.volume_brightness)
		item->volume_brightness = g.volume_brightness[volume_index];
	for (int ch = 0; ch < 3; ++ch)
		item->color[ch] = copy->color[ch] * opacity;
	memcpy(item->plane_u, copy->plane_u, sizeof item->plane_u);
	memcpy(item->plane_v, copy->plane_v, sizeof item->plane_v);
}

/* Adds a flash copy's lens flare to the frame, if it shows at `t`. The strength follows the layer's curve:
   the first point's strength before it, linear between points, none after the last. Without a curve, a short
   peak at the start. */
static void lx_add_copy_flare(const XwaExplosionLayersFrame* frame, LxEffect* effect, LxCopy* copy, float t) {
	static const float default_ms[3] = { 0.0f, 50.0f, 250.0f }, default_strength[3] = { 0.0f, 0.2f, 0.0f };
	const XwaEffectLayer* layer = XwaExplosionEffects_Layer(copy->layer_index);
	if (copy->kind != XWA_EFFECT_LAYER_FLASH || layer->lens_flare_count < 0 || t < copy->delay_s ||
		copy->fallback_for_copy >= 0 ||
		(!effect->explosion_exists && !lx_copy_outlives_explosion(effect, copy)))
		return;
	const int points = layer->lens_flare_count > 0 ? layer->lens_flare_count : 3;
	const float* ms = layer->lens_flare_count > 0 ? layer->lens_flare_ms : default_ms;
	const float* strengths = layer->lens_flare_count > 0 ? copy->lens_flare_strength : default_strength;
	const float at_ms = (t - copy->delay_s) * 1000.0f;
	float strength = at_ms < ms[0] ? strengths[0] : 0.0f;
	for (int p = 0; p + 1 < points; ++p)
		if (at_ms >= ms[p] && at_ms <= ms[p + 1])
			strength = strengths[p] +
					   (strengths[p + 1] - strengths[p]) * (at_ms - ms[p]) / fmaxf(ms[p + 1] - ms[p], 1e-3f);
	if (!(strength > 0.0f))
		return;
	if (g.flare_count >= g.flare_capacity) {
		const int capacity = g.flare_capacity ? g.flare_capacity * 2 : 16;
		XwaExplosionFlare* grown = realloc(g.flares, sizeof *grown * (size_t)capacity);
		if (!grown)
			return;
		g.flares = grown, g.flare_capacity = capacity;
	}
	double world[3];
	float scene_pos[3];
	lx_copy_position(effect, copy, t, world);
	lx_to_scene(frame, world, scene_pos);
	if (layer->max_distance_m > 0.0f) {
		const float d[3] = { scene_pos[0] - frame->camera_scene_pos[0],
							 scene_pos[1] - frame->camera_scene_pos[1],
							 scene_pos[2] - frame->camera_scene_pos[2] };
		if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] >
			powf(layer->max_distance_m * AERON_OPT_UNITS_PER_METER, 2.0f))
			return;
	}
	XwaExplosionFlare* flare = &g.flares[g.flare_count++];
	memcpy(flare->world, world, sizeof flare->world);
	memcpy(flare->scene_pos, scene_pos, sizeof flare->scene_pos);
	flare->strength = strength;
}

/* The light of the effect's first copy of kind `kind`, from its flipbook's or volume's light curve, at `t`.
   Returns 0 when that copy isn't showing or has no light curve. */
static int lx_layer_light(const LxEffect* effect, int kind, float t, XwaExplosionLight* light) {
	const LxCopy* copy = NULL;
	for (int k = 0; k < effect->copy_count && !copy; ++k)
		if (effect->copies[k].kind == kind && effect->copies[k].fallback_for_copy < 0)
			copy = &effect->copies[k];
	if (!copy || t < copy->delay_s || t >= copy->end_s)
		return 0;
	const XwaEffectLayer* layer = XwaExplosionEffects_Layer(copy->layer_index);
	const float played_s = (t - copy->delay_s) * copy->play_speed + copy->start_s;
	float radius = 0.0f, scale = 0.0f;
	if (kind == XWA_EFFECT_LAYER_SIXWAY) {
		const AeronSixwayEffectAsset* flipbook = lx_find_flipbook(layer->asset);
		const float box = flipbook ? AeronSixwayEffect_BoxSize(flipbook) : 0.0f;
		const AeronSixwayEffectLoop loop = lx_sixway_loop(layer, flipbook);
		if (!(box > 0.0f) || !AeronSixwayEffect_Light(flipbook, played_s, &loop, light->rgb, &radius))
			return 0;
		scale = copy->size / box;
	} else {
		const AeronVolumeEffectAsset* volume = XwaVolumeExplosions_NamedAsset(layer->asset);
		const float extent = volume ? AeronVolumeEffect_Extent(volume) : 0.0f;
		const float frame_s = volume ? AeronVolumeEffect_FrameSeconds(volume) : 0.0f;
		if (!(extent > 0.0f) || !(frame_s > 0.0f) ||
			!AeronVolumeEffect_Light(volume, played_s / frame_s, light->rgb, &radius))
			return 0;
		scale = copy->size / extent;
	}
	/* `scale` is scene units per metre of the baked explosion; the light grows with the area */
	for (int ch = 0; ch < 3; ++ch)
		light->rgb[ch] *= scale * scale;
	light->radius = radius * scale;
	light->kind = XWA_EXPLOSION_LIGHT_FLIPBOOK;
	return 1;
}

/* The effect's own light curve at `t`. Returns 0 when it gives no light then. */
static int lx_curve_light(const LxEffect* effect, const XwaEffectLight* curve, float t,
						  XwaExplosionLight* light) {
	const float ms = t * 1000.0f;
	float rgb[3] = { 0.0f, 0.0f, 0.0f }, power_w = 0.0f;
	if (curve->curve_count > 0) {
		/* the points before and after `ms` */
		int after = curve->curve_count - 1;
		for (int p = 0; p < curve->curve_count; ++p)
			if (ms < curve->curve_ms[p]) {
				after = p;
				break;
			}
		const int before = after > 0 ? after - 1 : 0;
		const float span = curve->curve_ms[after] - curve->curve_ms[before];
		const float s = span > 0.0f ? fminf(fmaxf((ms - curve->curve_ms[before]) / span, 0.0f), 1.0f) : 1.0f;
		for (int ch = 0; ch < 3; ++ch)
			rgb[ch] = curve->curve_rgb[before][ch] +
					  (curve->curve_rgb[after][ch] - curve->curve_rgb[before][ch]) * s;
		/* no light outside the curve; within it, plus the watts per metre of the first layer's size */
		if (ms >= curve->curve_ms[0] && ms <= curve->curve_ms[curve->curve_count - 1]) {
			power_w = curve->curve_power_w[before] +
					  (curve->curve_power_w[after] - curve->curve_power_w[before]) * s;
			if (effect->copy_count > 0)
				power_w += curve->power_w_per_m * effect->copies[0].size / AERON_OPT_UNITS_PER_METER;
		}
	}
	if (!(power_w > 0.0f))
		return 0;
	for (int ch = 0; ch < 3; ++ch)
		light->rgb[ch] = rgb[ch] * power_w;
	light->radius = curve->radius_m * AERON_OPT_UNITS_PER_METER;
	light->kind = XWA_EXPLOSION_LIGHT_WATTS;
	return 1;
}

/* The light of the effect: its variant's own, or the effect's. NULL when it has none. */
static const XwaEffectLight* lx_effect_light(const LxEffect* effect) {
	const XwaExplosionEffect* definition = XwaExplosionEffects_Effect(effect->effect_index);
	if (!definition)
		return NULL;
	const XwaEffectVariant* variant =
		XwaExplosionEffects_EffectVariant(effect->effect_index, effect->variant);
	const XwaEffectLight* light = variant && variant->has_light ? &variant->light : &definition->light;
	return light->from != XWA_EFFECT_LIGHT_NONE ? light : NULL;
}

/* Adds the effect's light at `t` to the frame, at the explosion's position, or at its point on the source
   when the first layer stays there. */
static void lx_add_effect_light(const XwaExplosionLayersFrame* frame, LxEffect* effect, float t) {
	const XwaEffectLight* definition = lx_effect_light(effect);
	if (!definition)
		return;
	XwaExplosionLight light;
	memset(&light, 0, sizeof light);
	light.effect_id = effect->id;
	int lit = 0;
	if (definition->from == XWA_EFFECT_LIGHT_SIXWAY)
		lit = lx_layer_light(effect, XWA_EFFECT_LAYER_SIXWAY, t, &light);
	else if (definition->from == XWA_EFFECT_LIGHT_VOLUME)
		lit = lx_layer_light(effect, XWA_EFFECT_LAYER_VOLUME, t, &light);
	else
		lit = lx_curve_light(effect, definition, t, &light);
	if (!lit)
		return;
	const LxRandom r = { effect, 0xffff, 0 };
	const float strength = lx_random_value(&r, &definition->strength, XWA_EFFECT_KEY_LIGHT_STRENGTH, 0);
	for (int ch = 0; ch < 3; ++ch)
		light.rgb[ch] *= strength;
	if (!effect->light_on_source || !lx_point_on_source(effect, NULL, light.world))
		lx_explosion_position(effect, light.world);
	lx_to_scene(frame, light.world, light.scene_pos);
	if (g.light_count >= g.light_capacity) {
		const int capacity = g.light_capacity ? g.light_capacity * 2 : 64;
		XwaExplosionLight* grown = realloc(g.lights, sizeof *grown * (size_t)capacity);
		if (!grown)
			return;
		g.lights = grown, g.light_capacity = capacity;
	}
	g.lights[g.light_count++] = light;
}

/* Whether the effect has a copy that still shows at `t` or later. */
static int lx_effect_still_playing(const LxEffect* effect, float t) {
	for (int k = 0; k < effect->copy_count; ++k) {
		const LxCopy* copy = &effect->copies[k];
		if (t < copy->end_s && (effect->explosion_exists || lx_copy_outlives_explosion(effect, copy)))
			return 1;
	}
	return 0;
}

/* `record` with the effect that the current files pick for it. Only the snapshot that was current at the last
   reload needs this: it holds the old files' picks. */
static const XwaExplosionRecord* lx_current_record(const XwaExplosionRecord* record, uint32_t explosion_id,
												  XwaExplosionRecord* fresh) {
	if (!g.stale_snapshot)
		return record;
	*fresh = *record;
	XwaEffectRecords_Pick(fresh, explosion_id);
	return fresh;
}

/* Finds the effect of explosion `f`, starting it when it's new, and updates the explosion's position and
   velocity. */
static void lx_track_explosion(const XwaFlightObject* f) {
	XwaExplosionRecord fresh;
	const XwaExplosionRecord* record = lx_current_record(f->explosion, f->slot, &fresh);
	if (record->effect == XWA_EXPLOSION_EFFECT_HIDDEN || !XwaExplosionEffects_Effect(record->effect) ||
		!lx_reserve_slots(f->slot + 1u))
		return;
	const int index = g.effect_of_slot[f->slot] - 1;
	LxEffect* effect = index >= 0 && index < g.effect_count ? &g.effects[index] : NULL;
	if (effect && (effect->start_tick != record->start_tick || effect->effect_index != record->effect)) {
		/* the slot holds a new explosion, so the one before has ended */
		effect->explosion_exists = 0;
		effect = NULL;
	}
	if (!effect) {
		effect = lx_start_effect(record, f->slot, f->slot, f->world_pos, f);
		if (!effect)
			return;
		g.effect_of_slot[f->slot] = (int)(effect - g.effects) + 1;
	}
	const uint32_t ticks = g.effect_tick - effect->seen_tick;
	if (ticks > 0) {
		const float elapsed_s = (float)((double)ticks * XWA_SNAP_GAME_TICK_SECONDS);
		for (int i = 0; i < 3; ++i)
			effect->velocity[i] = (float)(((double)f->world_pos[i] - effect->explosion_world[i]) / elapsed_s);
	}
	for (int i = 0; i < 3; ++i)
		effect->explosion_world[i] = (double)f->world_pos[i];
	effect->seen_tick = g.effect_tick;
	effect->explosion_exists = 1;
	effect->seen_frame = g.frame;
}

/* Starts the effects of the explosions that the game couldn't place since the last snapshot. They have no
   object: they play once, where they would have been. */
static void lx_start_unplaced_effects(const XwaSnapshot* snap) {
	if (g.unplaced_snapshot_tick && snap->tick_index == g.unplaced_snapshot_tick)
		return;
	g.unplaced_snapshot_tick = snap->tick_index;
	for (uint32_t i = 0; i < snap->unplaced_explosion_count; ++i) {
		const XwaExplosionEvent* event = &snap->unplaced_explosions[i];
		const uint32_t id = XwaEffectHash_WorldPoint(event->world_pos);
		XwaExplosionRecord fresh;
		const XwaExplosionRecord* record = lx_current_record(&event->record, id, &fresh);
		if (record->effect == XWA_EXPLOSION_EFFECT_NONE || record->effect == XWA_EXPLOSION_EFFECT_HIDDEN ||
			!record->unplaced)
			continue;
		LxEffect* effect = lx_start_effect(record, XWA_EFFECT_RECORD_NO_SLOT, id, event->world_pos, NULL);
		if (effect) {
			effect->seen_frame = g.frame;
			effect->unplaced = 1;
		}
	}
}

/* ---- dying craft ---- */

/* Moves the anchor of an effect that a dying craft's sequence started, `t` seconds after it started, and
   decides whether it still exists: while the craft is there, and until its end. */
static void lx_update_anchor(LxEffect* effect, float t) {
	lx_track_source(effect);
	double world[3], craft[3];
	float axes[3][3];
	const int known = lx_source_now(effect, craft, axes);
	switch (effect->anchor_motion) {
		case XWA_EFFECT_MOTION_SOURCE:
			if (!lx_point_on_source(effect, NULL, world))
				memcpy(world, effect->anchor_start, sizeof world);
			break;
		case XWA_EFFECT_MOTION_OBJECT:
			for (int i = 0; i < 3; ++i)
				world[i] = known ? craft[i] + (double)effect->anchor_offset[i] : effect->anchor_start[i];
			break;
		case XWA_EFFECT_MOTION_THROWN:
			lx_thrown_position(effect->anchor_start, effect->anchor_velocity, effect->anchor_drag,
							   effect->anchor_acceleration, fmaxf(t, 0.0f), world);
			break;
		default:
			memcpy(world, effect->anchor_start, sizeof world);
			break;
	}
	const uint32_t ticks = g.effect_tick - effect->seen_tick;
	if (ticks > 0) {
		const float elapsed_s = (float)((double)ticks * XWA_SNAP_GAME_TICK_SECONDS);
		for (int i = 0; i < 3; ++i)
			effect->velocity[i] = (float)((world[i] - effect->explosion_world[i]) / elapsed_s);
	}
	memcpy(effect->explosion_world, world, sizeof world);
	effect->seen_tick = g.effect_tick;
	effect->explosion_exists =
		known && !effect->source_gone &&
		(!effect->anchor_end_tick || (int32_t)(g.effect_tick - effect->anchor_end_tick) < 0);
	if (effect->explosion_exists)
		effect->seen_frame = g.frame;
}

/* Starts an effect of a dying craft's sequence `seq`: effect `effect_index`, whose random values come from
   `id`, `t` seconds after the craft started dying. `place` says where on the craft it goes and how it moves
   (NULL: at its centre, moving with it); its place comes from `placement` and `layer`, as copy `copy` of
   `count` (`index` for an even spread). The craft `f` is posed as it is now. */
static void lx_start_on_craft(const LxSequence* seq, const XwaFlightObject* f, uint16_t effect_index,
							  uint32_t id, float t, const XwaEffectLayer* place, uint32_t placement,
							  uint32_t layer, uint32_t copy, int index, int count) {
	XwaExplosionRecord record = seq->record;
	record.start_tick = seq->start_tick + (uint32_t)lround((double)t / XWA_SNAP_GAME_TICK_SECONDS);
	memcpy(record.source_rows, f->rows, sizeof record.source_rows);
	record.effect = effect_index;
	record.variant = XwaExplosionEffects_PickVariant(effect_index, id, record.start_tick);
	record.flags = 0;
	/* the craft as it's posed now, to place the effect */
	LxEffect proxy;
	memset(&proxy, 0, sizeof proxy);
	proxy.explosion_id = placement;
	proxy.start_tick = seq->start_tick;
	proxy.record = record;
	lx_set_axes(&proxy, NULL);
	float offset[3] = { 0.0f, 0.0f, 0.0f }, normal[3] = { 0.0f, 0.0f, 0.0f };
	int has_normal = 0;
	LxCopy thrown;
	memset(&thrown, 0, sizeof thrown);
	if (place) {
		LxRandom r = { &proxy, (int)layer, 0xffffffffu };
		float pattern[4];
		lx_random_rotation(lx_random_fraction(&r, XWA_EFFECT_KEY_PATTERN),
						   lx_random_fraction(&r, XWA_EFFECT_KEY_PATTERN + 200),
						   lx_random_fraction(&r, XWA_EFFECT_KEY_PATTERN + 300), pattern);
		const float pattern_angle = 2.0f * LX_PI * lx_random_fraction(&r, XWA_EFFECT_KEY_PATTERN + 400);
		r.copy_index = copy;
		lx_copy_offset(&proxy, place, &r, index, count, pattern, pattern_angle, offset);
		if (place->spread == XWA_EFFECT_SPREAD_HULL) {
			/* the same point again, for its normal */
			float point[3];
			has_normal =
				lx_random_point_on_hull(&proxy, lx_random_fraction(&r, XWA_EFFECT_KEY_SPREAD_A),
										lx_random_fraction(&r, XWA_EFFECT_KEY_SPREAD_B),
										lx_random_fraction(&r, XWA_EFFECT_KEY_SPREAD_C), point, normal);
		}
		if (place->motion == XWA_EFFECT_MOTION_THROWN)
			lx_copy_throw(&proxy, place, &r, offset, &thrown);
	}
	/* its place on the craft, in the craft's model axes */
	const float axes[3][3] = {
		{ proxy.axes[XWA_EFFECT_AXIS_RIGHT][0], proxy.axes[XWA_EFFECT_AXIS_RIGHT][1],
		  proxy.axes[XWA_EFFECT_AXIS_RIGHT][2] },
		{ proxy.axes[XWA_EFFECT_AXIS_FORWARD][0], proxy.axes[XWA_EFFECT_AXIS_FORWARD][1],
		  proxy.axes[XWA_EFFECT_AXIS_FORWARD][2] },
		{ proxy.axes[XWA_EFFECT_AXIS_UP][0], proxy.axes[XWA_EFFECT_AXIS_UP][1],
		  proxy.axes[XWA_EFFECT_AXIS_UP][2] },
	};
	lx_world_to_model(axes, offset, record.local_position);
	record.flags = XWA_EXPLOSION_RECORD_HAS_POINT;
	if (has_normal && lx_normalize(normal) > 0.0f) {
		memcpy(record.normal, normal, sizeof normal);
		record.flags |= XWA_EXPLOSION_RECORD_HAS_NORMAL;
	}
	int32_t world[3];
	for (int i = 0; i < 3; ++i)
		world[i] = f->world_pos[i] + (int32_t)lroundf(offset[i]);
	LxEffect* effect = lx_start_effect(&record, XWA_EFFECT_RECORD_NO_SLOT, id, world, NULL);
	if (!effect)
		return;
	effect->on_dying_craft = 1;
	effect->tracks_source = 1;
	effect->anchor_motion = place ? place->motion : XWA_EFFECT_MOTION_OBJECT;
	memcpy(effect->anchor_offset, offset, sizeof offset);
	for (int i = 0; i < 3; ++i) {
		effect->anchor_start[i] = (double)world[i];
		effect->anchor_velocity[i] =
			thrown.direction[i] * thrown.throw_speed + thrown.inherit * seq->craft_velocity[i];
		effect->anchor_acceleration[i] = thrown.acceleration[i];
	}
	effect->anchor_drag = thrown.drag;
	/* the effect's lifetime_ms ends it as the game would end an explosion; without one, the craft's end does
	 */
	const uint32_t lifetime = XwaExplosionEffects_LifetimeTicks(&record, id);
	effect->anchor_end_tick = lifetime ? record.start_tick + lifetime : 0;
}

/* When the effect number `target` (with a fraction) of a rate entry starts, in seconds after the craft
   started dying: the rate goes linearly from `a` per second at the killing hit to `b` at the end of the
   craft's `total` seconds, and the entry starts counting at `delay`. -1 when that's after the craft's end. */
static float lx_rate_start(float a, float b, float total, float delay, float target) {
	/* the effects started by t: a (t - delay) + c2 (t^2 - delay^2), with c2 = (b - a) / (2 total) */
	const double c2 = total > 0.0f ? (double)(b - a) / (2.0 * total) : 0.0;
	const double c = (double)target + (double)a * delay + c2 * delay * delay;
	double t;
	if (fabs(c2) < 1e-9) {
		if (!(a > 0.0f))
			return -1.0f;
		t = c / a;
	} else {
		const double discriminant = (double)a * a + 4.0 * c2 * c;
		if (discriminant < 0.0)
			return -1.0f;
		t = (-(double)a + sqrt(discriminant)) / (2.0 * c2);
	}
	return t <= total ? (float)t : -1.0f;
}

/* Starts the effects of dying craft `f`'s sequence that are due: its dying effect's own layers at the killing
   hit, each while_dying entry's `count` at its delay, and its rate. The times, counts and places come from
   the hash of the craft's slot and the tick it started dying. */
static void lx_update_sequence(LxSequence* seq, const XwaFlightObject* f) {
	const uint32_t ticks = g.effect_tick - seq->seen_tick;
	if (ticks > 0) {
		const float elapsed_s = (float)((double)ticks * XWA_SNAP_GAME_TICK_SECONDS);
		for (int i = 0; i < 3; ++i)
			seq->craft_velocity[i] = (float)(((double)f->world_pos[i] - seq->craft_world[i]) / elapsed_s);
	}
	for (int i = 0; i < 3; ++i)
		seq->craft_world[i] = (double)f->world_pos[i];
	seq->seen_tick = g.effect_tick;
	seq->seen_frame = g.frame;
	const XwaExplosionEffect* effect = XwaExplosionEffects_Effect(seq->record.effect);
	if (!effect)
		return;
	const float now =
		(float)((double)(int32_t)(g.effect_tick - seq->start_tick) * XWA_SNAP_GAME_TICK_SECONDS);
	const float total = (float)((double)seq->ticks * XWA_SNAP_GAME_TICK_SECONDS);
	if (!seq->body_started) {
		seq->body_started = 1;
		/* with the slot as its id, its variant is the one that the game picked */
		if (effect->variant_count > 0)
			lx_start_on_craft(seq, f, seq->record.effect, seq->slot, 0.0f, NULL, 0, 0, 0, 0, 1);
	}
	int starts = 0;
	for (int i = 0; i < effect->dying_entry_count && i < LX_SEQUENCE_ENTRIES; ++i) {
		const XwaEffectDyingEntry* entry = XwaExplosionEffects_DyingEntry(effect->first_dying_entry + i);
		if (!entry || !XwaExplosionEffects_Effect(entry->effect))
			continue;
		const uint32_t layer = 0x10000u + (uint32_t)i;
		const uint32_t placement =
			XwaEffectHash(seq->slot, seq->start_tick, layer, 0xffffffffu, XWA_EFFECT_KEY_DYING_EFFECT);
		const float delay =
			XwaEffectRange_Value(&entry->delay_ms,
								 XwaEffectHash_Fraction(XwaEffectHash(seq->slot, seq->start_tick, layer, 0,
																	  XWA_EFFECT_KEY_DYING_DELAY)),
								 0) *
			0.001f;
		if (!seq->counted[i] && now >= delay) {
			seq->counted[i] = 1;
			const int low = (int)entry->count.low, high = (int)entry->count.high;
			int count = low;
			if (high > low)
				count += (int)(XwaEffectHash_Fraction(XwaEffectHash(seq->slot, seq->start_tick, layer, 0,
																	XWA_EFFECT_KEY_DYING_COUNT)) *
							   (float)(high - low + 1));
			if (count > high)
				count = high;
			for (int k = 0; k < count; ++k)
				lx_start_on_craft(seq, f, entry->effect,
								  XwaEffectHash(seq->slot, seq->start_tick, layer, (uint32_t)k,
												XWA_EFFECT_KEY_DYING_EFFECT),
								  delay, &entry->place, placement, layer, (uint32_t)k, k, count);
		}
		if (!(entry->rate_start > 0.0f) && !(entry->rate_end > 0.0f))
			continue;
		while (starts < LX_SEQUENCE_STARTS_PER_FRAME) {
			const uint32_t k = seq->next[i];
			/* the rate's effects are copies 0x40000000 and up, apart from the count's */
			const uint32_t copy = 0x40000000u + k;
			const float share = XwaEffectHash_Fraction(
				XwaEffectHash(seq->slot, seq->start_tick, layer, copy, XWA_EFFECT_KEY_DYING_TIME));
			const float at =
				lx_rate_start(entry->rate_start, entry->rate_end, total, delay, (float)k + share);
			if (at < 0.0f || at > now)
				break;
			lx_start_on_craft(
				seq, f, entry->effect,
				XwaEffectHash(seq->slot, seq->start_tick, layer, copy, XWA_EFFECT_KEY_DYING_EFFECT), at,
				&entry->place, placement, layer, copy, 0, 1);
			++seq->next[i];
			++starts;
		}
	}
}

/* Follows the dying craft of the camera's region whose dying rule gives them an effect: starts a sequence for
   each new one, and drops those that are no longer dying there. */
static void lx_track_dying_craft(const XwaSnapshot* snap) {
	for (uint32_t n = 0; n < snap->flight_object_count; ++n) {
		const XwaFlightObject* f = &snap->flight_objects[n];
		if (!f->dying || f->genus == XWA_SNAP_GENUS_EXPLOSION || f->render_region != g.region ||
			f->craft_state != XWA_SNAP_CRAFT_STATE_DYING || f->dying_ticks <= 0)
			continue;
		LxSequence* seq = NULL;
		for (int i = 0; i < g.sequence_count && !seq; ++i)
			if (g.sequences[i].slot == f->slot && g.sequences[i].start_tick == f->dying_start_tick)
				seq = &g.sequences[i];
		if (!seq) {
			if (g.sequence_count >= LX_MAX_SEQUENCES)
				continue;
			seq = &g.sequences[g.sequence_count++];
			memset(seq, 0, sizeof *seq);
			seq->slot = f->slot;
			seq->start_tick = f->dying_start_tick;
			seq->ticks = f->dying_ticks;
			seq->record = *f->dying;
			if (g.stale_snapshot) {
				const XwaExplosionPick pick =
					XwaExplosionEffects_PickDying(f->dying->source_type, f->slot, f->dying_start_tick);
				seq->record.effect = pick.effect;
				seq->record.variant = pick.variant;
				seq->record.scale = pick.scale;
			}
			for (int i = 0; i < 3; ++i)
				seq->craft_world[i] = (double)f->world_pos[i];
			seq->seen_tick = g.effect_tick;
		}
		lx_update_sequence(seq, f);
	}
	int kept = 0;
	for (int i = 0; i < g.sequence_count; ++i)
		if (g.sequences[i].seen_frame == g.frame)
			g.sequences[kept++] = g.sequences[i];
	g.sequence_count = kept;
}

/* ---- the debug window's preview ---- */

/* Starts the preview from its beginning, with the effect named p->name. It stops when there's no such effect
   anymore. */
static void lx_preview_start(LxPreview* p) {
	free(p->effect.copies);
	memset(&p->effect, 0, sizeof p->effect);
	p->t = 0.0f;
	const int index = XwaExplosionEffects_Find(p->name);
	const XwaExplosionEffect* definition = XwaExplosionEffects_Effect(index);
	if (!definition || definition->variant_count < 1) {
		p->showing = 0;
		return;
	}
	const int last = definition->variant_count - 1;
	XwaExplosionRecord record;
	memset(&record, 0, sizeof record);
	record.source_slot = XWA_EFFECT_RECORD_NO_SLOT;
	record.component = XWA_EFFECT_RECORD_NO_MESH;
	record.source_length = (int32_t)lroundf(p->settings.source_m * AERON_OPT_UNITS_PER_METER);
	record.effect = (uint16_t)index;
	record.variant = (uint16_t)(p->settings.variant < 0 ? 0 : p->settings.variant > last ? last : p->settings.variant);
	record.scale = 1.0f;
	lx_setup_effect(&p->effect, &record, XWA_EFFECT_RECORD_NO_SLOT, p->seed, p->world, NULL);
	p->lifetime_s =
		(float)((double)XwaExplosionEffects_LifetimeTicks(&record, p->seed) * XWA_SNAP_GAME_TICK_SECONDS);
	p->showing = 1;
}

/* Whether the game would still keep the preview's explosion: until its lifetime, or else until its last copy
   that doesn't loop ends, or for ever when it only loops. */
static int lx_preview_explosion_exists(const LxPreview* p) {
	if (p->lifetime_s > 0.0f)
		return p->t < p->lifetime_s;
	int finite = 0;
	for (int k = 0; k < p->effect.copy_count; ++k)
		if (isfinite(p->effect.copies[k].end_s)) {
			finite = 1;
			if (p->t < p->effect.copies[k].end_s)
				return 1;
		}
	return !finite;
}

/* Places the preview in front of the main camera when it's spawned or the camera changes region, starts it
   again when it has ended, and adds what it shows to the frame. */
static void lx_update_preview(const XwaExplosionLayersFrame* frame) {
	LxPreview* p = &g.preview;
	const uint64_t now_us = Aeron_NowUs();
	/* at most a tenth of a second per frame, so that a long frame doesn't skip ahead */
	const float elapsed_s = p->last_us ? fminf((float)((double)(now_us - p->last_us) * 1e-6), 0.1f) : 0.0f;
	p->last_us = now_us;
	if (p->requested || (p->showing && p->region != g.region)) {
		p->requested = 0;
		const float distance = p->settings.distance_m * AERON_OPT_UNITS_PER_METER;
		for (int i = 0; i < 3; ++i)
			p->world[i] = g.camera_world[i] + (double)(frame->camera_forward[i] * distance);
		p->region = g.region;
		lx_preview_start(p);
	}
	if (!p->showing)
		return;
	LxEffect* effect = &p->effect;
	p->t += elapsed_s * p->speed;
	effect->explosion_exists = (uint8_t)lx_preview_explosion_exists(p);
	if (effect->copy_count > 0 && !lx_effect_still_playing(effect, p->t)) {
		if (p->new_seed)
			++p->seed;
		lx_preview_start(p);
		if (!p->showing)
			return;
		effect->explosion_exists = (uint8_t)lx_preview_explosion_exists(p);
	}
	for (int k = 0; k < effect->copy_count; ++k) {
		lx_add_copy_item(frame, effect, &effect->copies[k], k, p->t, 0);
		lx_add_copy_flare(frame, effect, &effect->copies[k], p->t);
	}
	lx_add_effect_light(frame, effect, p->t);
}

void XwaExplosionLayers_SpawnPreview(const XwaExplosionPreview* preview) {
	const XwaExplosionEffect* effect = preview ? XwaExplosionEffects_Effect(preview->effect) : NULL;
	if (!effect)
		return;
	g.preview.settings = *preview;
	snprintf(g.preview.name, sizeof g.preview.name, "%s", effect->name);
	g.preview.new_seed = preview->new_seed != 0;
	g.preview.speed = fmaxf(preview->speed, 0.0f);
	g.preview.requested = 1;
}

void XwaExplosionLayers_StopPreview(void) {
	free(g.preview.effect.copies);
	memset(&g.preview.effect, 0, sizeof g.preview.effect);
	g.preview.requested = 0;
	g.preview.showing = 0;
}

void XwaExplosionLayers_SetPreviewNewSeed(int new_seed) { g.preview.new_seed = new_seed != 0; }

void XwaExplosionLayers_SetPreviewSpeed(float speed) { g.preview.speed = fmaxf(speed, 0.0f); }

int XwaExplosionLayers_PreviewShowing(void) { return g.preview.showing || g.preview.requested; }

/* ---- the debug window's test particles ---- */

/* The most births in one frame. */
#define LX_MAX_FRAME_BIRTHS 4096

/* Starts the test particles again with an empty ring, from flipbook p->flipbook. They stop when there's no such
   flipbook anymore. */
static void lx_particles_start(LxParticles* p) {
	AeronParticleRing_Destroy(p->ring);
	p->ring = NULL;
	p->emitting = 0;
	const int flipbook = lx_pool_flipbook(p->flipbook);
	if (!g.pool || flipbook < 0)
		return;
	const float alive = p->settings.rate_per_s * p->settings.lifetime_s;
	const float capacity = fminf(ceilf(alive * 1.25f) + 16.0f, (float)AERON_PARTICLE_RING_MAX);
	p->ring = AeronParticleRing_Create(g.pool, (uint32_t)capacity);
	AeronParticleLook look = { .flipbook = flipbook, .flow = 1, .smoke_lighting = 1.0f };
	AeronSceneSixwayEffectLook_Default(&look.look);
	p->emitting = p->ring != NULL && AeronParticleRing_SetLooks(p->ring, &look, 1);
	p->time = p->prev_time = 0.0;
	p->owed = 0.0f;
	p->born = 0;
}

/* Places the test particles' emitter in front of the main camera when they start or the camera changes region,
   and makes the frame's births. */
static void lx_update_particles(const XwaExplosionLayersFrame* frame) {
	LxParticles* p = &g.particles;
	p->has_desc = 0;
	const uint64_t now_us = Aeron_NowUs();
	/* on the preview's clock: at most a tenth of a second per frame, times its speed */
	const float elapsed_s =
		(p->last_us ? fminf((float)((double)(now_us - p->last_us) * 1e-6), 0.1f) : 0.0f) * g.preview.speed;
	p->last_us = now_us;
	if (p->requested || (p->emitting && p->region != g.region)) {
		p->requested = 0;
		const float distance = p->settings.distance_m * AERON_OPT_UNITS_PER_METER;
		for (int i = 0; i < 3; ++i) {
			p->world[i] = g.camera_world[i] + (double)(frame->camera_forward[i] * distance);
			p->up[i] = frame->camera_up[i];
		}
		p->region = g.region;
		lx_particles_start(p);
	}
	if (!p->emitting)
		return;
	p->prev_time = p->time;
	p->time += elapsed_s;
	const XwaParticlePreview* settings = &p->settings;
	const float due = p->owed + settings->rate_per_s * elapsed_s;
	const uint32_t count = due < (float)LX_MAX_FRAME_BIRTHS ? (uint32_t)due : LX_MAX_FRAME_BIRTHS;
	p->owed = due < (float)LX_MAX_FRAME_BIRTHS ? due - (float)count : 0.0f;
	static AeronParticleBirth births[LX_MAX_FRAME_BIRTHS];
	const float speed = settings->speed_m_per_s * AERON_OPT_UNITS_PER_METER;
	const float duration = AeronParticlePool_Duration(g.pool, lx_pool_flipbook(p->flipbook));
	for (uint32_t i = 0; i < count; ++i, ++p->born) {
		float random[4];
		for (uint32_t key = 0; key < 4; ++key)
			random[key] = XwaEffectHash_Fraction(XwaEffectHash(0, 0, 0, p->born, key));
		float direction[3] = { p->up[0], p->up[1], p->up[2] };
		lx_turn_in_cone(direction, settings->cone_degrees, random[0], random[1]);
		/* spread evenly over the time since the last frame */
		births[i] = (AeronParticleBirth) {
			.time = p->prev_time + (double)elapsed_s * (double)(i + 1) / (double)count,
			.velocity = { direction[0] * speed, direction[1] * speed, direction[2] * speed },
			.lifetime = settings->lifetime_s,
			.size_start = settings->size_start_m * AERON_OPT_UNITS_PER_METER,
			.size_end = settings->size_end_m * AERON_OPT_UNITS_PER_METER,
			.size_power = 1.0f,
			.opacity_start = 1.0f,
			.fire_start = 1.0f,
			.fire_end = 1.0f,
			.roll = 2.0f * LX_PI * random[2],
			.flipbook_speed = duration / settings->lifetime_s,
			.mirror = random[3] < 0.5f,
		};
	}
	(void)AeronParticleRing_Add(p->ring, births, count);
	p->desc = (AeronSceneParticlesDesc) {
		.ring = p->ring, .time = p->time, .prev_time = p->prev_time
	};
	lx_to_scene(frame, p->world, p->desc.origin);
	p->has_desc = 1;
}

void XwaExplosionLayers_StartParticles(const XwaParticlePreview* particles) {
	const char* name = particles ? XwaExplosionEffects_SixwayAt(particles->flipbook) : NULL;
	if (!name || !(particles->rate_per_s > 0.0f) || !(particles->lifetime_s > 0.0f) ||
		!(particles->size_start_m > 0.0f) || !(particles->size_end_m > 0.0f))
		return;
	g.particles.settings = *particles;
	snprintf(g.particles.flipbook, sizeof g.particles.flipbook, "%s", name);
	g.particles.requested = 1;
}

void XwaExplosionLayers_StopParticles(void) {
	AeronParticleRing_Destroy(g.particles.ring);
	g.particles.ring = NULL;
	g.particles.requested = 0;
	g.particles.emitting = 0;
	g.particles.has_desc = 0;
}

int XwaExplosionLayers_ParticleCount(void) {
	return g.particles.emitting ? (int)AeronParticleRing_Count(g.particles.ring, g.particles.time) : -1;
}

const AeronSceneParticlesDesc* XwaExplosionLayers_Particles(void) {
	return g.particles.has_desc ? &g.particles.desc : NULL;
}

const AeronParticlePool* XwaExplosionLayers_Pool(void) { return g.pool; }

/* ---- reloading the effect files ---- */

#define LX_RELOAD_LINES 64

/* The log lines of a reload. They're collected so that the debug window can show the last problem, then put in
   the log. */
typedef struct LxReloadLog {
	int count, problems;
	AeronLogLevel levels[LX_RELOAD_LINES];
	char lines[LX_RELOAD_LINES][256];
	char last_problem[256];
} LxReloadLog;

static void lx_collect_line(void* user, AeronLogLevel level, const char* message) {
	LxReloadLog* log = user;
	if (level >= AERON_LOG_WARN) {
		++log->problems;
		snprintf(log->last_problem, sizeof log->last_problem, "%s", message);
	}
	if (log->count < LX_RELOAD_LINES) {
		log->levels[log->count] = level;
		snprintf(log->lines[log->count++], sizeof log->lines[0], "%s", message);
	}
}

/* Splits a log line into its category and its text: "xwa.effects: text". Returns the text, and copies the
   category into `category`, "" when the line has none. */
static const char* lx_split_line(const char* line, char* category, size_t size) {
	const char* colon = strstr(line, ": ");
	category[0] = '\0';
	if (!colon || (size_t)(colon - line) >= size || memchr(line, ' ', (size_t)(colon - line)))
		return line;
	memcpy(category, line, (size_t)(colon - line));
	category[colon - line] = '\0';
	return colon + 2;
}

/* Reads the effect files again, between two frames, and loads their flipbooks and volumes. When the mod's file
   can't be read, nothing changes. */
static void lx_reload(const XwaExplosionLayersFrame* frame) {
	static LxReloadLog log;
	memset(&log, 0, sizeof log);
	AeronLogSink previous_sink = NULL;
	void* previous_user = NULL;
	Aeron_LogGetThreadSink(&previous_sink, &previous_user);
	Aeron_LogSetThreadSink(lx_collect_line, &log);
	char error[256] = "";
	const int read = XwaExplosionEffects_Reload(error, sizeof error);
	if (read) {
		/* the effects being drawn and the flipbooks refer to the old tables by index */
		XwaExplosionLayers_Reset();
		lx_release_flipbooks();
		free(g.volume_brightness);
		g.volume_brightness = NULL;
		g.group_count = 0;
		XwaVolumeExplosions_Shutdown();
		g.loaded = 0;
		(void)XwaExplosionLayers_Load();
		XwaRemasterAssets_ReloadEffectImages(frame->assets);
		g.stale_snapshot = 1;
		g.stale_tick = frame->snap->tick_index;
		g.unplaced_snapshot_tick = 0;
		if (g.preview.showing)
			lx_preview_start(&g.preview);
		/* the test particles draw from a flipbook that was just loaded again */
		if (g.particles.emitting)
			lx_particles_start(&g.particles);
	}
	Aeron_LogSetThreadSink(previous_sink, previous_user);
	char category[64];
	for (int i = 0; i < log.count; ++i) {
		const char* text = lx_split_line(log.lines[i], category, sizeof category);
		Aeron_LogMessage(log.levels[i], category[0] ? category : LX_LOG, "%s", text);
	}
	if (!read) {
		Aeron_LogWarn(LX_LOG, "explosion effects: %s Nothing was reloaded.", error);
		g.reload_problems = -1;
		snprintf(g.reload_message, sizeof g.reload_message, "%s", error);
		return;
	}
	g.reload_problems = log.problems;
	snprintf(g.reload_message, sizeof g.reload_message, "%s",
			 lx_split_line(log.last_problem, category, sizeof category));
}

void XwaExplosionLayers_RequestReload(void) { g.reload_requested = 1; }

int XwaExplosionLayers_ReloadPending(void) { return g.reload_requested; }

int XwaExplosionLayers_ReloadProblems(const char** message) {
	if (message)
		*message = g.reload_message;
	return g.reload_problems;
}

void XwaExplosionLayers_Update(const XwaExplosionLayersFrame* frame) {
	g.particles.has_desc = 0;
	g.item_count = 0;
	g.light_count = 0;
	g.flare_count = 0;
	g.volume_count = 0;
	g.lingering = 0;
	if (!frame || !frame->snap)
		return;
	if (g.reload_requested) {
		g.reload_requested = 0;
		lx_reload(frame);
	}
	if (g.stale_snapshot && frame->snap->tick_index != g.stale_tick)
		g.stale_snapshot = 0;
	if (XwaExplosionEffects_Count() == 0)
		return;
	const XwaSnapshot* snap = frame->snap;
	const int region = snap->flight_camera.region;
	if (region != g.region || (g.has_tick && snap->effect_tick < g.effect_tick))
		XwaExplosionLayers_Reset();
	g.region = region;
	g.effect_tick = snap->effect_tick;
	g.has_tick = 1;
	g.assets = frame->assets;
	g.snap = snap;
	for (int i = 0; i < 3; ++i)
		g.camera_world[i] = (double)frame->origin_world[i] + (double)frame->camera_scene_pos[i];
	++g.frame;
	for (uint32_t i = 0; i < snap->flight_object_count; ++i) {
		const XwaFlightObject* f = &snap->flight_objects[i];
		if (f->render_region == region && f->slot_class != XWA_SNAP_SLOT_OTHER &&
			XwaExplosionLayers_Draws(f) && f->explosion)
			lx_track_explosion(f);
	}
	lx_start_unplaced_effects(snap);
	lx_track_dying_craft(snap);
	/* the frame's items, and dropping the effects that have finished */
	int kept = 0;
	for (int n = 0; n < g.effect_count; ++n) {
		LxEffect* effect = &g.effects[n];
		const float t =
			(float)((double)(int32_t)(g.effect_tick - effect->start_tick) * XWA_SNAP_GAME_TICK_SECONDS);
		if (effect->on_dying_craft)
			lx_update_anchor(effect, t);
		else
			lx_track_source(effect);
		if (effect->explosion_exists && effect->seen_frame != g.frame)
			effect->explosion_exists = 0; /* the game has ended the explosion */
		if (!lx_effect_still_playing(effect, t)) {
			free(effect->copies);
			continue;
		}
		if (!effect->explosion_exists)
			++g.lingering;
		for (int k = 0; k < effect->copy_count; ++k) {
			lx_add_copy_item(frame, effect, &effect->copies[k], k, t, 0);
			lx_add_copy_flare(frame, effect, &effect->copies[k], t);
		}
		lx_add_effect_light(frame, effect, t);
		g.effects[kept++] = *effect;
	}
	g.effect_count = kept;
	if (g.effect_of_slot)
		memset(g.effect_of_slot, 0, sizeof *g.effect_of_slot * g.slot_capacity);
	for (int n = 0; n < g.effect_count; ++n)
		if (g.effects[n].explosion_exists && g.effects[n].slot < g.slot_capacity)
			g.effect_of_slot[g.effects[n].slot] = n + 1;
	lx_update_preview(frame);
	lx_update_particles(frame);
}

/* ---- the frame's results ---- */

int XwaExplosionLayers_ItemCount(void) { return g.item_count; }

const XwaExplosionItem* XwaExplosionLayers_Item(int index) {
	return index >= 0 && index < g.item_count ? &g.items[index] : NULL;
}

int XwaExplosionLayers_FlareCount(void) { return g.flare_count; }

const XwaExplosionFlare* XwaExplosionLayers_Flare(int index) {
	return index >= 0 && index < g.flare_count ? &g.flares[index] : NULL;
}

int XwaExplosionLayers_LightCount(void) { return g.light_count; }

const XwaExplosionLight* XwaExplosionLayers_Light(int index) {
	return index >= 0 && index < g.light_count ? &g.lights[index] : NULL;
}

int XwaExplosionLayers_VolumeCount(void) { return g.volume_count; }

const XwaExplosionVolumeLayer* XwaExplosionLayers_Volume(int index) {
	return index >= 0 && index < g.volume_count ? &g.volumes[index] : NULL;
}

int XwaExplosionLayers_SequenceCount(void) { return g.sequence_count; }

void XwaExplosionLayers_Counts(int* effects, int* lingering, int* items, int* dropped) {
	if (effects)
		*effects = g.effect_count;
	if (lingering)
		*lingering = g.lingering;
	if (items)
		*items = g.item_count;
	if (dropped)
		*dropped = g.dropped;
}
