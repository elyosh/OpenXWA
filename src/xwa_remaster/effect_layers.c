/*
 * Draws the effects (effect_layers.h).
 *
 * Each effect being drawn is an LxEffect. It keeps its explosion's record, the explosion's last position and
 * velocity, its axes, and one LxCopy for each copy of each layer of its variant, with the copy's random
 * values. A copy that stays where it started, or is thrown, records where it started on the first frame it
 * shows. An effect whose copies stay on the source (`motion: source`) follows the source object by its slot.
 *
 * A dying craft whose `dying` rule gives it an effect gets an LxSequence. It starts the effect's own layers
 * on the craft, and the effects of its `while_dying` entries, as LxEffects without an explosion object: their
 * anchor is a point on the craft, which moves as the entry's `motion` says. The events without an explosion
 * (a flare launched, a part breaking off, a scrape) and the chaff state are anchored effects too, at their
 * point on their source, while it exists. A hit seen from the cockpit is anchored in the cockpit's space, and
 * its particles go to the cockpit's ring, which only the cockpit view draws.
 *
 * A copy of a particles layer has an LxEmitter, which writes the births of each frame into a ring of
 * particles (aeron/scene/particles.h): the game's ring, on the game's clock, or the preview's ring, on the
 * preview's. A particle whose emitter has a `trail` gets an LxCarrier, which moves it on the CPU with the
 * closed form of its motion and writes its trail's births. Both rings draw from the pool of flipbooks, which
 * holds the six-way flipbooks and the flat flipbooks that the effects use.
 *
 * A copy of a ribbon layer has an LxRibbon: the points it kept along the copy's path, on the effect's clock,
 * so it keeps the same points at any frame rate and stops with the game's clock. Each frame, its points that
 * are still alive and its head, where the copy is now, give the frame's ribbon (XwaEffectLayers_Ribbon).
 */
#include "xwa_remaster/effect_layers.h"

#include "aeron/aeron.h"
#include "aeron/asset/opt_model.h"
#include "aeron/config_file.h"
#include "aeron/image.h"
#include "aeron/log.h"
#include "aeron/scene/mesh.h"
#include "aeron/scene/ribbons.h"
#include "aeron/scene/sprite_atlas.h"
#include "aeron/scene/volume_effect.h"
#include "aeron/sync.h"
#include "aeron/time.h"
#include "aeron/vfs.h"
#include "bc7_codec.h"
#include "xwa_2d.h"
#include "xwa_remaster/assets.h"
#include "xwa_remaster/color.h"
#include "xwa_remaster/ship.h"
#include "xwa_remaster/volume_explosions.h"
#include "xwa_runtime/frontend/frontend_geometry.h"
#include "xwa_runtime/models/effects.h"
#include "xwa_runtime/runtime/port.h"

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
/* The particles each ring holds: the game's, the preview's and the cockpit's */
#define LX_GAME_RING_PARTICLES 65536u
#define LX_PREVIEW_RING_PARTICLES 16384u
#define LX_COCKPIT_RING_PARTICLES 4096u
/* The most births a ring takes in one frame, the most particles that carry a trail at once, and the most
   particles alive that an emitter keeps count of for its max_alive */
#define LX_MAX_FRAME_BIRTHS 8192u
#define LX_MAX_CARRIERS 4096
#define LX_MAX_ALIVE 65536
/* An emitter that starts being drawn late, or a frame that comes late, makes at most this much of the births
   it missed, in seconds */
#define LX_MAX_CATCH_UP_S 1.0f
/* A seek makes the preview's births and ribbon points in steps of this many seconds, as playing at 60 frames
   a second would. */
#define LX_SEEK_STEP_S (1.0f / 60.0f)
/* the most layers that can be muted in the preview */
#define LX_MAX_MUTED 256
/* the most layers of variants whose variant the preview is told to play */
#define LX_MAX_CHOSEN 16
/* An emitter whose particles are born narrower than this on screen, in pixels, emits fewer of them, in
   proportion, but no fewer than LX_MIN_RATE_SHARE of its rate: a far effect emits less (rule 2) */
#define LX_FULL_RATE_PX 2.0f
#define LX_MIN_RATE_SHARE 0.1f
/* The clear texels around each of the original game's pictures in its page, so that its mip levels don't take
   colour from outside it, and the step of its page's size, whole blocks at each kept level */
#define LX_ORIGINAL_PAD 8
#define LX_ORIGINAL_STEP 32
/* When a sprite's up, projected onto a view plane, is shorter than this, it points almost straight at the
   camera and can't give a reliable roll. */
#define LX_UP_MIN_PROJECTED 0.05f
/* A ribbon keeps a point every LX_RIBBON_STEP_S of its effect's clock, or less often when its points live so
   long that it would keep more than LX_RIBBON_MAX_KEPT of them. The frame's ribbons have at most
   LX_MAX_RIBBON_POINTS points in all. */
#define LX_RIBBON_STEP_S 0.008f
#define LX_RIBBON_MAX_KEPT (AERON_SCENE_RIBBON_MAX_POINTS - 4)
#define LX_MAX_RIBBON_POINTS 65536

struct LxRibbon;

struct LxEmitter;

typedef struct LxCopy {
	int layer_index; /* for XwaEffects_Layer */
	uint32_t copy_index;
	uint8_t kind, mirror, motion, linger, loop;
	/* In scene units. A six-way flipbook's or a volume's size is the largest box of its smoke. A flat
	   flipbook file's is the largest box of its visible pixels, and an image group's is the width of its
	   widest image. A flash's is its image's width, and a shockwave's is its width at the start and at the
	   end. */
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
	/* The sprite's up direction in the world. Its roll is measured from this direction. up_frame is the last
	   frame that updated it. */
	float up[3];
	uint8_t has_up;
	uint32_t up_frame;
	/* how the copy was drawn on the frame before, for motion blur */
	double previous_world[3];
	float previous_half_width, previous_half_height, previous_roll, previous_up[3];
	uint32_t previous_frame;
	/* A volume copy's fallback is drawn only where the volume isn't: fallback_for_copy is that copy's index,
	   -1 otherwise. A fallback without its own layer draws the volume's own flipbook, the volume layer's
	   `flat`. */
	int fallback_for_copy;
	uint8_t draws_volume_flipbook;
	/* a copy of a particles layer: its emitter's state */
	struct LxEmitter* emitter;
	/* a copy of a ribbon layer: its points */
	struct LxRibbon* ribbon;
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
	/* the game placed an explosion object for it, for the layers' `when` */
	uint8_t has_object;
	/* 1 for the preview, which plays the variants that the editor chose
	   (XwaEffectLayers_SetPreviewVariants) */
	uint8_t preview;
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
	/* An anchored effect has no explosion object: one that a dying craft's sequence started, an event's
	   without an explosion, or a state's. Its anchor moves as anchor_motion says, from its place on the
	   record's source: with the source's centre (`object`, anchor_offset away in the world), at the record's
	   point on it
	   (`source`), from where it started (`still`), or thrown from there. It counts as existing while the
	   source is there, until anchor_end_tick when it's nonzero. A chaff state's effect also ends when the
	   craft stops dropping chaff: chaff_seen_frame is the last frame whose snapshot had the state. A
	   cockpit's effect is in the cockpit's space (its world is the craft's model axes, around the craft's
	   origin) and draws only its particles, into the cockpit's ring. */
	uint8_t anchored, anchor_motion, chaff, cockpit;
	uint32_t chaff_seen_frame;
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

/* The debug window's preview (XwaEffectLayers_SpawnPreview). */
typedef struct LxPreview {
	uint8_t requested, showing, new_seed;
	/* it starts again on the next frame, with a new seed */
	uint8_t restart;
	/* on a craft's hull, whose model the flight view hadn't loaded yet when it started: it's at the craft's
	   centre, and starts again once the model is there */
	uint8_t hull_missing;
	float speed;
	XwaEffectPreview settings;
	char name[XWA_EFFECT_NAME_MAX]; /* to find the effect again after a reload */
	LxEffect effect;
	double world[3];
	int region;
	uint32_t seed;
	/* seconds since it started, on its own clock, and when the game would end its explosion (INFINITY when
	   the effect only loops) */
	float t, explosion_end_s;
	uint64_t last_us;
	/* its clock since the flight began, which its ring of particles keeps: it doesn't go back when the
	   preview starts again */
	double clock;
	/* A seek waiting for the next update (XwaEffectLayers_SeekPreview). It goes to seek_t, plus that frame's
	   step if the preview plays. */
	uint8_t seek;
	float seek_t;
	/* the nodes of its muted layers (XwaEffectLayers_SetPreviewMuted) */
	const struct AeronConfigNode* muted[LX_MAX_MUTED];
	int muted_count;
	/* the layers of variants whose variant it plays, by node, and those variants, from 0
	   (XwaEffectLayers_SetPreviewVariants) */
	const struct AeronConfigNode* chosen_layers[LX_MAX_CHOSEN];
	int chosen_variants[LX_MAX_CHOSEN];
	int chosen_count;
} LxPreview;

/* The state of an emitter: of a copy of a particles layer, or of a particle's trail (LxCarrier). Its times
   are in seconds from its time 0: the effect's start, or the carrier's birth. */
typedef struct LxEmitter {
	int emitter; /* for XwaEffects_Emitter */
	/* what its particles' random values come from, and how many it has made */
	uint32_t seed, born;
	/* its own values: its rates, its burst, when it stops emitting (INFINITY: when its effect ends), how many
	   of its particles can be alive at once, the length of its spread in scene units, and the turn of an even
	   burst */
	float rate_per_s, rate_per_m, end_s, spread_length;
	int burst, max_alive;
	float pattern[4], pattern_angle;
	uint8_t burst_done, has_last, stopped;
	/* the flipbook of its look that it shows, of its emitter's look_count */
	uint8_t look_choice;
	/* where it was on the frame before, when, and how fast it moved, in scene units per second */
	double last_world[3];
	float last_t, velocity[3];
	/* the part of a birth that the frame before didn't make */
	float owed;
	/* when its particles alive die, on their ring's clock: a heap, the soonest first */
	double* deaths;
	int alive, death_capacity;
} LxEmitter;

/* The points of a copy of a ribbon layer: a ring of where the copy was at each step of its effect's clock,
   the oldest first, with their times in seconds since the effect started. */
typedef struct LxRibbon {
	double (*world)[3];
	float* t;
	int first, count, capacity;
	/* how long a point lives, and the step between kept points, in seconds */
	float lifetime_s, step_s;
	/* where the copy was when it was last placed, and when: the ribbon's head */
	double head[3];
	float head_t;
	uint8_t has_head;
	/* it grows no more: its effect has ended, or its source for `motion: source` */
	uint8_t stopped;
} LxRibbon;

/* A particle that carries a trail: it moves with the closed form of its motion, from its birth. */
typedef struct LxCarrier {
	uint8_t ring;
	/* its birth on its ring's clock, where, its velocity, acceleration and drag, and its life */
	double born, start[3];
	float velocity[3], acceleration[3], drag, lifetime;
	/* the effect's axes when it was born, its lengths' scale, and the opacity of its trail's particles */
	float axes[4][3], scale, opacity;
	LxEmitter trail;
} LxCarrier;

enum { LX_RING_GAME = 0, LX_RING_PREVIEW, LX_RING_COCKPIT, LX_RING_COUNT };

/* A ring of particles: the game's effects', on the game's clock, the preview's, on its own, or the cockpit's,
   on the game's clock, in the cockpit's space. */
typedef struct LxRing {
	AeronParticleRing* ring;
	/* where its origin is in the game's world: the camera when a birth finds it empty. The cockpit's ring
	   keeps its origin at 0: its births are in the craft's model axes, around the craft's origin. */
	double origin[3];
	/* the cockpit's ring: the craft its space belongs to, and where the craft was on the frame before, in the
	   game's world, with its axes (right, forward and up) */
	uint16_t craft_slot;
	uint8_t has_craft_before;
	double craft_before[3];
	float craft_axes_before[3][3];
	/* its clock, now and on the frame before, in seconds */
	double now, prev;
	/* this frame's births, and the births left out since the flight began because the frame had too many */
	AeronParticleBirth* births;
	uint32_t birth_count, dropped;
	AeronSceneParticlesDesc desc;
	uint8_t has_desc;
	/* the main camera's up in the ring's axes, computed once for frame camera_up_frame */
	float camera_up[3];
	uint32_t camera_up_frame;
} LxRing;

/* The original game's pictures of an image group, encoded for the pool once for the run: a page for each,
   with its levels. */
typedef struct LxOriginal {
	int group;
	uint8_t missing; /* the game has no such group, or its pictures couldn't be encoded */
	AeronFlatPage* pages;
	AeronFlatFrame* frames;
	int count;
	volatile int failed; /* set by the threads that encode it when they run out of memory */
} LxOriginal;

/* A flat flipbook of the pool, in the order of XwaEffects_FlatAt. `source` is where its pictures come from
   now: the path of the atlas or of the flat flipbook file in the mod folder, without its extension,
   "original", or "" for none. A flat flipbook file is `yaml`, which the pool reads; an image group's
   pictures are `flat`. */
typedef struct LxFlat {
	char source[192];
	char yaml[208];
	AeronFlatFlipbook flat;
	AeronFlatPage* pages;
	AeronFlatFrame* frames;
	char (*paths)[208];
	uint8_t owns; /* pages and frames are its own, not an LxOriginal's */
	/* an image group's: each picture's width and height in the game's units, as the flight view sizes an
	   image group's images (classic_w and classic_h), and the widest one's width. A flat flipbook file's
	   pictures have the size the pool gives. */
	float* sizes;
	float widest;
} LxFlat;

static struct {
	int loaded;
	struct XwaRemasterAssets* assets; /* the frame's */
	/* the flipbooks, loaded into one pool, which owns them and which the six-way sprites and the particles
	   draw from: the six-way ones in the order of XwaEffects_SixwayAt, then the flat ones in the order of
	   XwaEffects_FlatAt, without a flipbook for one that can't be loaded */
	AeronFlipbookPool* pool;
	int flipbook_count;
	LxFlat* flats;
	int flat_count;
	LxOriginal* originals;
	int original_count;
	/* the rings of particles, and the look in them (-1: it draws nothing) and the flipbook of each choice of
	   each emitter's look: index emitter * XWA_EFFECT_LOOK_CHOICES + choice */
	LxRing rings[LX_RING_COUNT];
	int* emitter_look;
	int* emitter_flipbook;
	int emitter_count;
	/* For each look in the rings: how much wider its picture is than the largest box of what it shows. A
	   particle's size is that box, so its birth's sizes are multiplied by this (lx_birth). */
	float look_picture_per_box[AERON_PARTICLE_LOOKS_MAX];
	/* the particles that carry a trail, and those left out since the flight began because there were too many
	 */
	LxCarrier* carriers;
	int carrier_count, carriers_dropped;
	/* this frame: the births, and the emitters that emitted */
	uint32_t frame_births;
	int frame_emitters;
	LxEffect* effects;
	int effect_count;
	/* for each slot, 1 + the index of the effect of its explosion, or 0 */
	int* effect_of_slot;
	uint32_t slot_capacity;
	uint32_t next_id, frame;
	int region;
	uint32_t effect_tick;
	int has_tick;
	/* the main camera's position in the game's world and its up direction, this frame */
	double camera_world[3];
	float camera_up[3];
	const XwaSnapshot* snap; /* the frame's */
	LxSequence sequences[LX_MAX_SEQUENCES];
	int sequence_count;
	/* A snapshot can be drawn twice, as when a headset moves before the next game step: its unplaced
	   explosions are only taken once. */
	uint64_t unplaced_snapshot_tick;
	XwaEffectItem* items;
	int item_count;
	XwaEffectPointLight* lights;
	int light_count, light_capacity;
	XwaEffectFlare* flares;
	int flare_count, flare_capacity;
	XwaEffectVolumeLayer* volumes;
	int volume_count, volume_capacity;
	/* the frame's ribbons and their points, and the ribbons that the trail option hides */
	XwaEffectRibbon* ribbons;
	int ribbon_count, ribbon_capacity;
	XwaEffectRibbonPoint* ribbon_points;
	int ribbon_point_count, ribbon_point_capacity;
	int ribbons_hidden;
	int lingering, dropped;
	/* for `spread: hull`: for each model, the running total of its triangles' areas */
	struct {
		const AeronSceneMesh* mesh;
		uint64_t generation;
		float* area_totals;
		uint32_t triangles;
	} hulls[32];
	int hull_count, next_hull_slot;
	LxPreview preview;
	/* how far the preview's clock went on the last update, in seconds */
	float preview_step_s;
	/* The assets that the pool was loaded with, in list order (XwaEffects_KeepAssetOrder), and which of them
	   were in use then. A rebuild of the effects loads the pool again when either changes. */
	char (*loaded_sixways)[XWA_EFFECT_NAME_MAX];
	char (*loaded_volumes)[XWA_EFFECT_NAME_MAX];
	uint8_t *loaded_sixway_used, *loaded_volume_used;
	struct {
		int kind, group, used;
		char name[XWA_EFFECT_NAME_MAX];
	}* loaded_flats;
	int loaded_sixway_count, loaded_volume_count, loaded_flat_count;
	/* a rebuild of the effects waiting for the next frame (XwaEffectLayers_RequestRebuild) */
	uint8_t rebuild_requested;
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

/* Finds six-way flipbook `name` in the pool and returns its index, or -1. */
static int lx_flipbook_index(const char* name) {
	for (int i = 0; i < g.flipbook_count; ++i)
		if (strcmp(XwaEffects_SixwayAt(i), name) == 0)
			return i;
	return -1;
}

static const AeronSixwayFlipbook* lx_find_flipbook(const char* name) {
	return AeronFlipbookPool_Flipbook(g.pool, lx_flipbook_index(name));
}

static void lx_free_emitter(LxEmitter* emitter) {
	if (emitter)
		free(emitter->deaths);
}

static void lx_free_ribbon(LxRibbon* ribbon) {
	if (ribbon) {
		free(ribbon->world);
		free(ribbon->t);
		free(ribbon);
	}
}

/* Makes an empty ribbon whose points live `lifetime_s`. Returns NULL when there's no memory for it. */
static LxRibbon* lx_new_ribbon(float lifetime_s) {
	LxRibbon* r = calloc(1, sizeof *r);
	if (!r)
		return NULL;
	r->lifetime_s = fmaxf(lifetime_s, 1e-3f);
	r->step_s = fmaxf(LX_RIBBON_STEP_S, r->lifetime_s / (float)(LX_RIBBON_MAX_KEPT - 2));
	/* its points alive, and one more, where its tail is cut */
	r->capacity = (int)ceilf(r->lifetime_s / r->step_s) + 2;
	r->world = malloc(sizeof *r->world * (size_t)r->capacity);
	r->t = malloc(sizeof *r->t * (size_t)r->capacity);
	if (!r->world || !r->t) {
		lx_free_ribbon(r);
		return NULL;
	}
	return r;
}

static void lx_drop_carriers(int ring) {
	int kept = 0;
	for (int i = 0; i < g.carrier_count; ++i) {
		if (ring < 0 || g.carriers[i].ring == ring)
			lx_free_emitter(&g.carriers[i].trail);
		else
			g.carriers[kept++] = g.carriers[i];
	}
	g.carrier_count = kept;
}

static void lx_free_flat(LxFlat* flat) {
	if (flat->owns) {
		free(flat->pages);
		free(flat->frames);
	}
	free(flat->paths);
	free(flat->sizes);
	memset(flat, 0, sizeof *flat);
}

/* Releases the rings, then the pool and its flipbooks. The original game's encoded pictures are kept. */
static void lx_release_flipbooks(void) {
	lx_drop_carriers(-1);
	for (int r = 0; r < LX_RING_COUNT; ++r) {
		AeronParticleRing_Destroy(g.rings[r].ring);
		g.rings[r].ring = NULL;
		g.rings[r].has_desc = 0;
	}
	AeronFlipbookPool_Destroy(g.pool);
	g.pool = NULL;
	g.flipbook_count = 0;
	for (int i = 0; i < g.flat_count; ++i)
		lx_free_flat(&g.flats[i]);
	free(g.flats);
	g.flats = NULL;
	g.flat_count = 0;
	free(g.emitter_look);
	free(g.emitter_flipbook);
	g.emitter_look = g.emitter_flipbook = NULL;
	g.emitter_count = 0;
}

/* ---- flat flipbooks ---- */

/* Encodes the original game's picture `frame` as a page of its own: the picture with clear texels around it,
   BC7 in sRGB, with AERON_FLAT_PAGE_LEVELS levels. As the image system uploads it
   (aeron/scene/runtime_atlas.h), its colour is premultiplied by its opacity and its levels are averaged in
   linear light, so the flight view draws it the same. Returns 0 when it runs out of memory. */
static int lx_encode_original_page(const Xwa2dFrame* frame, AeronFlatPage* page, AeronFlatFrame* where) {
	const int w =
		((frame->width + 2 * LX_ORIGINAL_PAD + LX_ORIGINAL_STEP - 1) / LX_ORIGINAL_STEP) * LX_ORIGINAL_STEP;
	const int h =
		((frame->height + 2 * LX_ORIGINAL_PAD + LX_ORIGINAL_STEP - 1) / LX_ORIGINAL_STEP) * LX_ORIGINAL_STEP;
	uint8_t* pixels = calloc((size_t)w * (size_t)h, 4);
	int ok = pixels != NULL;
	for (int y = 0; ok && y < frame->height; ++y)
		memcpy(&pixels[(((size_t)(y + LX_ORIGINAL_PAD) * (size_t)w) + LX_ORIGINAL_PAD) * 4],
			   &frame->rgba[(size_t)y * (size_t)frame->width * 4], (size_t)frame->width * 4);
	if (ok)
		Aeron_ImagePremultiplyRgba8(pixels, (size_t)w * (size_t)h);
	memset(page, 0, sizeof *page);
	page->width = w, page->height = h;
	int lw = w, lh = h;
	for (int level = 0; ok && level < AERON_FLAT_PAGE_LEVELS; ++level) {
		const size_t bytes = bc7_codec_image_size(lw, lh);
		uint8_t* blocks = malloc(bytes);
		ok =
			blocks != NULL && bc7_codec_encode_image(blocks, bytes, pixels, lw, lh, BC7_QUALITY_MED) == bytes;
		page->level_data[level] = blocks;
		page->level_size[level] = (uint32_t)bytes;
		page->levels = level + 1;
		if (ok && level + 1 < AERON_FLAT_PAGE_LEVELS) {
			uint8_t* smaller = Aeron_ImageDownsampleSrgbRgba8(pixels, lw, lh, &lw, &lh);
			free(pixels);
			pixels = smaller;
			ok = pixels != NULL;
		}
	}
	free(pixels);
	*where = (AeronFlatFrame) { 0, LX_ORIGINAL_PAD, LX_ORIGINAL_PAD, frame->width, frame->height };
	return ok;
}

/* The pictures to encode, shared by the threads that encode them: each takes the next. */
typedef struct LxEncodeJob {
	LxOriginal* original;
	int index;
	const Xwa2dFrame* frame;
} LxEncodeJob;

typedef struct LxEncodeWork {
	LxEncodeJob* jobs;
	int count;
	volatile int next;
} LxEncodeWork;

/* Sorts the largest pictures first, so that no thread is left with a large one at the end. */
static int lx_larger_picture_first(const void* x, const void* y) {
	const LxEncodeJob *a = x, *b = y;
	const long area_a = (long)a->frame->width * a->frame->height,
			   area_b = (long)b->frame->width * b->frame->height;
	return area_a != area_b ? (area_a > area_b ? -1 : 1) : 0;
}

static int lx_encode_worker(void* user) {
	LxEncodeWork* work = user;
	for (int i = Aeron_AtomicAdd(&work->next, 1); i < work->count; i = Aeron_AtomicAdd(&work->next, 1)) {
		LxEncodeJob* job = &work->jobs[i];
		if (!lx_encode_original_page(job->frame, &job->original->pages[job->index],
									 &job->original->frames[job->index]))
			Aeron_AtomicStore(&job->original->failed, 1);
		job->original->frames[job->index].page = job->index;
	}
	/* the encoder keeps each thread's encoded blocks until this */
	bc7_codec_clear_cache();
	return 0;
}

/* Encodes the original game's pictures of image groups `groups` (`count` of them, none encoded yet) and keeps
   them for the run: the game's own pictures never change. The pictures are spread over the CPU's threads, a
   picture each at a time. */
static void lx_encode_originals(XwaRemasterAssets* assets, const int* groups, int count) {
	LxOriginal* grown =
		count > 0 ? realloc(g.originals, sizeof *grown * (size_t)(g.original_count + count)) : NULL;
	if (!grown)
		return;
	g.originals = grown;
	const int first = g.original_count;
	Xwa2dFrameSet* sets = calloc((size_t)count, sizeof *sets);
	int pictures = 0;
	for (int i = 0; i < count; ++i) {
		LxOriginal* original = &g.originals[g.original_count++];
		memset(original, 0, sizeof *original);
		original->group = groups[i];
		if (!sets || !XwaRemasterAssets_LoadOriginalGroup(assets, groups[i], &sets[i])) {
			original->missing = 1;
			continue;
		}
		original->pages = calloc((size_t)(sets[i].count > 0 ? sets[i].count : 1), sizeof *original->pages);
		original->frames = calloc((size_t)(sets[i].count > 0 ? sets[i].count : 1), sizeof *original->frames);
		original->count = sets[i].count;
		if (!original->pages || !original->frames)
			original->failed = 1;
		else
			pictures += sets[i].count;
	}
	LxEncodeWork work = { calloc((size_t)(pictures > 0 ? pictures : 1), sizeof(LxEncodeJob)), 0, 0 };
	for (int i = 0; work.jobs && i < count; ++i) {
		LxOriginal* original = &g.originals[first + i];
		for (int k = 0; !original->missing && !original->failed && k < original->count; ++k)
			work.jobs[work.count++] = (LxEncodeJob) { original, k, &sets[i].frames[k] };
	}
	if (work.count > 0) {
		qsort(work.jobs, (size_t)work.count, sizeof *work.jobs, lx_larger_picture_first);
		bc7_codec_init();
		const uint64_t start_us = Aeron_NowUs();
		AeronThread* threads[64];
		int started = 0;
		const int wanted = Aeron_CpuThreadCount() < work.count ? Aeron_CpuThreadCount() : work.count;
		for (int t = 1; t < wanted && started < (int)(sizeof threads / sizeof threads[0]); ++t)
			if ((threads[started] = Aeron_ThreadCreate("effect pictures", lx_encode_worker, &work)))
				++started;
		lx_encode_worker(&work);
		for (int t = 0; t < started; ++t)
			Aeron_ThreadJoin(threads[t]);
		Aeron_LogInfo(LX_LOG,
					  "effects: %d original pictures of %d image groups encoded in %.1f ms on %d threads",
					  work.count, count, (double)(Aeron_NowUs() - start_us) / 1000.0, started + 1);
	}
	for (int i = 0; i < count; ++i) {
		LxOriginal* original = &g.originals[first + i];
		if (!original->missing && Aeron_AtomicLoad(&original->failed)) {
			Aeron_LogWarn(LX_LOG, "effects: the original pictures of image group %d can't be encoded",
						  original->group);
			for (int p = 0; original->pages && p < original->count; ++p)
				for (int level = 0; level < AERON_FLAT_PAGE_LEVELS; ++level)
					free((void*)original->pages[p].level_data[level]);
			free(original->pages);
			free(original->frames);
			original->pages = NULL, original->frames = NULL, original->count = 0;
			original->missing = 1;
		}
		if (sets)
			Xwa2dFrameSet_Free(&sets[i]);
	}
	free(work.jobs);
	free(sets);
}

/* Returns the original game's pictures of image group `group`, encoding them the first time and keeping
   them for the run. Returns NULL when the game has no such group. */
static const LxOriginal* lx_original(XwaRemasterAssets* assets, int group) {
	for (int pass = 0; pass < 2; ++pass) {
		for (int i = 0; i < g.original_count; ++i)
			if (g.originals[i].group == group)
				return g.originals[i].missing ? NULL : &g.originals[i];
		if (pass == 0)
			lx_encode_originals(assets, &group, 1);
	}
	return NULL;
}

static void lx_free_originals(void) {
	for (int i = 0; i < g.original_count; ++i) {
		for (int p = 0; g.originals[i].pages && p < g.originals[i].count; ++p)
			for (int level = 0; level < AERON_FLAT_PAGE_LEVELS; ++level)
				free((void*)g.originals[i].pages[p].level_data[level]);
		free(g.originals[i].pages);
		free(g.originals[i].frames);
	}
	free(g.originals);
	g.originals = NULL;
	g.original_count = 0;
}

/* Returns whether image group `group` takes the original game's pictures, if the game has the group (see
   lx_group_source): when the mod has no atlas for it, and the group's geometry doesn't come from an atlas.
   `base` gets its atlas's path without its extension, and *has_atlas whether the mod has it. */
static int lx_group_wants_original(XwaRemasterAssets* assets, int group, char* base, size_t size,
								   int* has_atlas) {
	const char* art = XwaRemasterAssets_GroupArt(assets, group);
	char yaml[208];
	if (art[0])
		snprintf(base, size, "resdata/mission_art/%s/group_%d", art, group);
	else
		snprintf(base, size, "resdata/atlas/group_%d", group);
	snprintf(yaml, sizeof yaml, "%s.yaml", base);
	*has_atlas = AeronVfs_Exists(Aeron_GetVfs(), AERON_VFS_ROOT_MOD, yaml);
	const int atlas_only = XwaFrontendGeometry_FindGroup(group) != NULL;
	return !atlas_only && !*has_atlas;
}

/* Finds where image group `group`'s pictures come from now, as the flight view draws them (assets.c): its
   atlas in the mod folder, the mission's own art or the shared atlases, or the original game's pictures.
   `source` gets the atlas's path without its extension, "original", or "" when the group has no pictures.
   The mod's atlas comes first, and an atlas that sets the group's geometry is the only source. */
static void lx_group_source(XwaRemasterAssets* assets, int group, char* source, size_t size) {
	char base[160];
	int has_atlas = 0;
	if (lx_group_wants_original(assets, group, base, sizeof base, &has_atlas) && lx_original(assets, group))
		snprintf(source, size, "original");
	else
		snprintf(source, size, "%s", has_atlas ? base : "");
}

/* Encodes the original game's pictures of the image groups in use that need them and aren't encoded yet, on
   all the CPU's threads. */
static void lx_encode_flat_originals(XwaRemasterAssets* assets) {
	int* groups = calloc((size_t)(XwaEffects_FlatCount() > 0 ? XwaEffects_FlatCount() : 1), sizeof *groups);
	int count = 0;
	for (int i = 0; groups && i < XwaEffects_FlatCount(); ++i) {
		int group = 0, has_atlas = 0, known = 0;
		char base[160];
		if (XwaEffects_FlatAt(i, &group, NULL) != XWA_EFFECT_FLAT_GROUP || !XwaEffects_FlatUsed(i) ||
			!lx_group_wants_original(assets, group, base, sizeof base, &has_atlas))
			continue;
		for (int k = 0; k < g.original_count && !known; ++k)
			known = g.originals[k].group == group;
		for (int k = 0; k < count && !known; ++k)
			known = groups[k] == group;
		if (!known)
			groups[count++] = group;
	}
	lx_encode_originals(assets, groups, count);
	free(groups);
}

/* Finds the source of flat flipbook `index` without loading it (see lx_group_source). A flat flipbook
   file and a volume's own flipbook only have their file. */
static void lx_flat_source(XwaRemasterAssets* assets, int index, char* source, size_t size) {
	const char* name = "";
	int group = 0;
	const int kind = XwaEffects_FlatAt(index, &group, &name);
	if (kind == XWA_EFFECT_FLAT_GROUP)
		lx_group_source(assets, group, source, size);
	else if (kind == XWA_EFFECT_FLAT_VOLUME)
		snprintf(source, size, "%s/%s_flipbook", XWA_EFFECTS_VOLUME_DIR, name);
	else
		snprintf(source, size, "%s/%s", XWA_EFFECTS_FLIPBOOK_DIR, name);
}

/* Sets up flat flipbook `flat` from its source: a flat flipbook file, which the pool reads, or an image
   group's atlas and its KTX2 pages in the mod folder, or the original game's pictures, with each picture's
   size in the game's units. Returns 0, after a warning, when it can't be read. */
static int lx_make_flat(XwaRemasterAssets* assets, int index, LxFlat* flat) {
	const char* name = "";
	int group = 0;
	const int kind = XwaEffects_FlatAt(index, &group, &name);
	memset(flat, 0, sizeof *flat);
	lx_flat_source(assets, index, flat->source, sizeof flat->source);
	if (kind != XWA_EFFECT_FLAT_GROUP) {
		snprintf(flat->yaml, sizeof flat->yaml, "%s.yaml", flat->source);
		return 1;
	}
	char label[96];
	snprintf(label, sizeof label, "image group %d", group);
	flat->flat.name = "an image group";
	if (strcmp(flat->source, "original") == 0) {
		const LxOriginal* original = lx_original(assets, group);
		flat->sizes =
			original ? malloc(sizeof *flat->sizes * 2 * (size_t)(original->count > 0 ? original->count : 1))
					 : NULL;
		if (!flat->sizes)
			return 0;
		flat->flat = (AeronFlatFlipbook) { "an original image group", original->pages, original->count,
										   original->frames, original->count };
		/* the original pictures' own size is the game's */
		for (int f = 0; f < original->count; ++f) {
			flat->sizes[2 * f] = (float)original->frames[f].width;
			flat->sizes[2 * f + 1] = (float)original->frames[f].height;
			flat->widest = fmaxf(flat->widest, flat->sizes[2 * f]);
		}
		return 1;
	}
	if (!flat->source[0]) {
		Aeron_LogWarn(LX_LOG,
					  "effects: %s has no pictures, so the layers and particles that show it aren't drawn",
					  label);
		return 0;
	}
	char yaml[208];
	snprintf(yaml, sizeof yaml, "%s.yaml", flat->source);
	AeronSpriteAtlas atlas;
	if (!Aeron_SpriteAtlasLoadVfs(&atlas, Aeron_GetVfs(), AERON_VFS_ROOT_MOD, yaml)) {
		Aeron_LogWarn(LX_LOG,
					  "effects: %s can't be read, so the layers and particles that show %s aren't drawn",
					  yaml, label);
		return 0;
	}
	const int pages = atlas.page_count > 0 ? atlas.page_count : 1;
	const int frames = atlas.frame_count > 0 ? atlas.frame_count : 1;
	flat->owns = 1;
	flat->pages = calloc((size_t)pages, sizeof *flat->pages);
	flat->paths = calloc((size_t)pages, sizeof *flat->paths);
	flat->frames = calloc((size_t)frames, sizeof *flat->frames);
	flat->sizes = calloc((size_t)frames * 2, sizeof *flat->sizes);
	const int ok = flat->pages && flat->paths && flat->frames && flat->sizes && atlas.frame_count > 0;
	for (int p = 0; ok && p < pages; ++p) {
		if (p == 0)
			snprintf(flat->paths[p], sizeof flat->paths[p], "%s.ktx2", flat->source);
		else
			snprintf(flat->paths[p], sizeof flat->paths[p], "%s_p%d.ktx2", flat->source, p);
		flat->pages[p] = (AeronFlatPage) { .vfs = Aeron_GetVfs(),
										   .root = AERON_VFS_ROOT_MOD,
										   .ktx2_path = flat->paths[p] };
	}
	for (int f = 0; ok && f < atlas.frame_count; ++f) {
		const AeronSpriteRect* rect = &atlas.frames[f];
		flat->frames[f] = (AeronFlatFrame) { atlas.pages ? atlas.pages[f] : 0, (int)rect->x, (int)rect->y,
											 (int)rect->w, (int)rect->h };
		/* the game's size is the frame's `size`, in the game's units or the frontend's, else its size in the
		   page (assets.c) */
		const float* size = atlas.size && atlas.size[2 * f] > 0.0f ? &atlas.size[2 * f] : NULL;
		flat->sizes[2 * f] =
			size ? (atlas.game_units ? (float)lroundf(size[0]) : (float)XwaFrontendGeometry_UnitX(size[0]))
				 : (float)(int)(rect->w + 0.5f);
		flat->sizes[2 * f + 1] =
			size ? (atlas.game_units ? (float)lroundf(size[1]) : (float)XwaFrontendGeometry_UnitY(size[1]))
				 : (float)(int)(rect->h + 0.5f);
		flat->widest = fmaxf(flat->widest, flat->sizes[2 * f]);
	}
	flat->flat = (AeronFlatFlipbook) { flat->flat.name, flat->pages, pages, flat->frames, atlas.frame_count };
	Aeron_SpriteAtlasFree(&atlas);
	return ok;
}

/* Makes the pool's sources: the six-way flipbook files first, whose paths go in `paths`, then the flat
   flipbooks, which it sets up now: flat flipbook files and image groups' pictures. An asset that no effect
   uses gets an empty source, so the pool loads nothing for it. */
static AeronFlipbookPoolSource* lx_pool_sources(XwaRemasterAssets* assets, char (*paths)[192]) {
	const int sixways = XwaEffects_SixwayCount(), flats = XwaEffects_FlatCount();
	AeronFlipbookPoolSource* sources =
		calloc((size_t)(sixways + flats > 0 ? sixways + flats : 1), sizeof *sources);
	for (int i = 0; i < g.flat_count; ++i)
		lx_free_flat(&g.flats[i]);
	free(g.flats);
	g.flats = calloc((size_t)(flats > 0 ? flats : 1), sizeof *g.flats);
	g.flat_count = g.flats ? flats : 0;
	for (int i = 0; sources && paths && i < sixways; ++i) {
		if (!XwaEffects_SixwayUsed(i))
			continue;
		snprintf(paths[i], sizeof paths[i], "%s/%s.yaml", XWA_EFFECTS_FLIPBOOK_DIR, XwaEffects_SixwayAt(i));
		sources[i] = (AeronFlipbookPoolSource) { Aeron_GetVfs(), AERON_VFS_ROOT_MOD, paths[i], NULL };
	}
	lx_encode_flat_originals(assets);
	for (int i = 0; sources && i < g.flat_count; ++i) {
		if (!XwaEffects_FlatUsed(i) || !lx_make_flat(assets, i, &g.flats[i]))
			continue;
		if (g.flats[i].yaml[0])
			sources[sixways + i] =
				(AeronFlipbookPoolSource) { Aeron_GetVfs(), AERON_VFS_ROOT_MOD, g.flats[i].yaml, NULL };
		else
			sources[sixways + i].flat = &g.flats[i].flat;
	}
	return sources;
}

/* ---- the particles' looks and rings ---- */

/* Returns how much wider the pictures of flipbook `flipbook` of the pool are than the largest box of what
   they show: picture_m / box_m for a six-way flipbook, and the picture's width over box_px for a flat
   flipbook file. Returns 1 for an image group, whose size is its picture's width. */
static float lx_picture_per_box(int flipbook) {
	const AeronSixwayFlipbook* sixway = AeronFlipbookPool_Flipbook(g.pool, flipbook);
	if (sixway) {
		const float box = AeronSixwayFlipbook_BoxSize(sixway);
		return box > 0.0f ? AeronSixwayFlipbook_PictureSize(sixway) / box : 1.0f;
	}
	int w = 0, h = 0;
	const int box = AeronFlipbookPool_BoxSize(g.pool, flipbook);
	if (box > 0 && AeronFlipbookPool_PictureSize(g.pool, flipbook, 0, &w, &h))
		return (float)w / (float)box;
	return 1.0f;
}

/* Makes each emitter's look in the rings from its look in the file, and sets the rings' looks. Emitters with
   the same look share it. */
static void lx_make_looks(void) {
	free(g.emitter_look);
	free(g.emitter_flipbook);
	g.emitter_count = XwaEffects_EmitterCount();
	const size_t entries = (size_t)(g.emitter_count > 0 ? g.emitter_count : 1) * XWA_EFFECT_LOOK_CHOICES;
	g.emitter_look = malloc(sizeof *g.emitter_look * entries);
	g.emitter_flipbook = malloc(sizeof *g.emitter_flipbook * entries);
	static AeronParticleLook looks[AERON_PARTICLE_LOOKS_MAX];
	uint32_t count = 0;
	int left_out = 0;
	for (int entry = 0;
		 g.emitter_look && g.emitter_flipbook && entry < g.emitter_count * XWA_EFFECT_LOOK_CHOICES; ++entry) {
		const XwaEffectEmitter* emitter = XwaEffects_Emitter(entry / XWA_EFFECT_LOOK_CHOICES);
		const int choice = entry % XWA_EFFECT_LOOK_CHOICES;
		g.emitter_look[entry] = g.emitter_flipbook[entry] = -1;
		if (choice >= emitter->look_count)
			continue;
		int flipbook = -1;
		if (emitter->look_kind == XWA_EFFECT_LOOK_SIXWAY_FLIPBOOK) {
			flipbook = lx_flipbook_index(emitter->look_assets[choice]);
			if (!AeronFlipbookPool_Flipbook(g.pool, flipbook))
				flipbook = -1;
		} else if (emitter->look_kind == XWA_EFFECT_LOOK_FLAT_FLIPBOOK) {
			const int wanted_group = emitter->look_groups[choice];
			const int wanted = wanted_group > 0 ? XWA_EFFECT_FLAT_GROUP : XWA_EFFECT_FLAT_FILE;
			for (int k = 0; k < XwaEffects_FlatCount() && flipbook < 0; ++k) {
				const char* name = "";
				int group = 0;
				if (XwaEffects_FlatAt(k, &group, &name) == wanted && group == wanted_group &&
					(wanted == XWA_EFFECT_FLAT_GROUP || strcmp(name, emitter->look_assets[choice]) == 0))
					flipbook = g.flipbook_count + k;
			}
			if (!AeronFlipbookPool_IsFlat(g.pool, flipbook))
				flipbook = -1;
		}
		g.emitter_flipbook[entry] = flipbook;
		if (flipbook < 0)
			continue;
		AeronParticleLook look;
		memset(&look, 0, sizeof look);
		look.flipbook = flipbook;
		AeronSceneSixwaySpriteLook_Default(&look.look);
		look.look.mirror = emitter->mirror == XWA_EFFECT_MIRROR_YES;
		if (emitter->look_kind == XWA_EFFECT_LOOK_SIXWAY_FLIPBOOK) {
			look.flow = 1;
			look.smoke_lighting = emitter->smoke_lighting;
			if (emitter->look_loop) {
				look.loop.from = 0.001f * emitter->loop_from_ms;
				look.loop.to = emitter->loop_to_ms > 0.0f ? 0.001f * emitter->loop_to_ms
														  : AeronFlipbookPool_Duration(g.pool, flipbook);
			}
			memcpy(look.look.smoke_tint, emitter->smoke_tint, sizeof look.look.smoke_tint);
			memcpy(look.look.fire_tint, emitter->fire_tint, sizeof look.look.fire_tint);
			look.look.fire_ramp_count = emitter->fire_ramp_count;
			memcpy(look.look.fire_ramp_at, emitter->fire_ramp_at, sizeof emitter->fire_ramp_at);
			memcpy(look.look.fire_ramp_color, emitter->fire_ramp_color, sizeof emitter->fire_ramp_color);
		} else if (AeronFlipbookPool_Duration(g.pool, flipbook) > 0.0f) {
			/* a flat flipbook file, with times */
			look.flow = 1;
			if (emitter->look_loop) {
				look.loop.from = 0.001f * emitter->loop_from_ms;
				look.loop.to = emitter->loop_to_ms > 0.0f ? 0.001f * emitter->loop_to_ms
														  : AeronFlipbookPool_Duration(g.pool, flipbook);
			}
		} else {
			look.repeat = emitter->look_loop;
		}
		uint32_t index = 0;
		while (index < count && memcmp(&looks[index], &look, sizeof look) != 0)
			++index;
		if (index == count) {
			if (count == AERON_PARTICLE_LOOKS_MAX) {
				++left_out;
				continue;
			}
			/* looks that are the same show the same flipbook, so they share this */
			g.look_picture_per_box[count] = lx_picture_per_box(flipbook);
			looks[count++] = look;
		}
		g.emitter_look[entry] = (int)index;
	}
	if (left_out)
		Aeron_LogWarn(LX_LOG,
					  "effects: the emitters have more than %d looks; %d emitters' particles aren't drawn",
					  AERON_PARTICLE_LOOKS_MAX, left_out);
	for (int r = 0; r < LX_RING_COUNT; ++r)
		if (g.rings[r].ring && count > 0 && !AeronParticleRing_SetLooks(g.rings[r].ring, looks, count))
			Aeron_LogWarn(LX_LOG, "effects: the particles' looks can't be set");
}

/* Makes the rings of particles, when an emitter draws something. */
static void lx_make_rings(void) {
	if (g.rings[LX_RING_GAME].ring)
		return;
	int draws = 0;
	for (int i = 0; i < XwaEffects_EmitterCount() && !draws; ++i)
		draws = XwaEffects_Emitter(i)->look_kind != XWA_EFFECT_LOOK_NONE;
	if (!g.pool || !draws)
		return;
	static const uint32_t capacity[LX_RING_COUNT] = { LX_GAME_RING_PARTICLES, LX_PREVIEW_RING_PARTICLES,
													  LX_COCKPIT_RING_PARTICLES };
	for (int r = 0; r < LX_RING_COUNT; ++r) {
		g.rings[r].ring = AeronParticleRing_Create(g.pool, capacity[r]);
		g.rings[r].now = g.rings[r].prev = 0.0;
		if (!g.rings[r].births)
			g.rings[r].births = malloc(sizeof *g.rings[r].births * LX_MAX_FRAME_BIRTHS);
	}
}

/* Warns about each fire ramp on a six-way flipbook without its brightest fire (`fire_peak`), which
   flipbooks baked before `fire_peak` was added don't have. The ramp is then ignored. */
static void lx_warn_about_fire_ramps(void) {
	for (int e = 0; e < XwaEffects_Count(); ++e) {
		const XwaEffect* effect = XwaEffects_Effect(e);
		for (int v = 0; v < effect->variant_count; ++v) {
			const XwaEffectVariant* variant = XwaEffects_Variant(effect->first_variant + v);
			for (int k = variant->first_layer; k < variant->first_layer + variant->layer_count; ++k) {
				const XwaEffectLayer* layer = XwaEffects_Layer(k);
				if (layer->kind == XWA_EFFECT_LAYER_VOLUME && layer->fallback_layer >= 0)
					layer = XwaEffects_Layer(layer->fallback_layer);
				const AeronSixwayFlipbook* flipbook =
					layer->kind == XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK ? lx_find_flipbook(layer->asset) : NULL;
				if (flipbook && layer->fire_ramp_count > 0 &&
					!(AeronSixwayFlipbook_FirePeak(flipbook) > 0.0f))
					Aeron_LogWarn(LX_LOG,
								  "effects: effect %s: the flipbook %s doesn't have its brightest fire "
								  "(fire_peak), so fire_ramp is ignored. Bake it again with effect_bake "
								  "sixway-flipbook.",
								  effect->name, layer->asset);
			}
		}
	}
}

/* Keeps the lists of assets that the pool was just loaded with, and has the effects keep them first in every
   rebuild. */
static void lx_note_loaded_assets(void) {
	free(g.loaded_sixways);
	free(g.loaded_volumes);
	free(g.loaded_sixway_used);
	free(g.loaded_volume_used);
	free(g.loaded_flats);
	g.loaded_sixway_count = XwaEffects_SixwayCount();
	g.loaded_volume_count = XwaEffects_VolumeCount();
	g.loaded_flat_count = XwaEffects_FlatCount();
	g.loaded_sixways =
		calloc(g.loaded_sixway_count ? (size_t)g.loaded_sixway_count : 1, sizeof *g.loaded_sixways);
	g.loaded_volumes =
		calloc(g.loaded_volume_count ? (size_t)g.loaded_volume_count : 1, sizeof *g.loaded_volumes);
	g.loaded_sixway_used = calloc(g.loaded_sixway_count ? (size_t)g.loaded_sixway_count : 1, 1);
	g.loaded_volume_used = calloc(g.loaded_volume_count ? (size_t)g.loaded_volume_count : 1, 1);
	g.loaded_flats = calloc(g.loaded_flat_count ? (size_t)g.loaded_flat_count : 1, sizeof *g.loaded_flats);
	if (!g.loaded_sixways || !g.loaded_volumes || !g.loaded_sixway_used || !g.loaded_volume_used ||
		!g.loaded_flats) {
		g.loaded_sixway_count = g.loaded_volume_count = g.loaded_flat_count = -1;
		return;
	}
	for (int i = 0; i < g.loaded_sixway_count; ++i) {
		snprintf(g.loaded_sixways[i], sizeof g.loaded_sixways[i], "%s", XwaEffects_SixwayAt(i));
		g.loaded_sixway_used[i] = (uint8_t)XwaEffects_SixwayUsed(i);
	}
	for (int i = 0; i < g.loaded_volume_count; ++i) {
		snprintf(g.loaded_volumes[i], sizeof g.loaded_volumes[i], "%s", XwaEffects_VolumeAt(i));
		g.loaded_volume_used[i] = (uint8_t)XwaEffects_VolumeUsed(i);
	}
	for (int i = 0; i < g.loaded_flat_count; ++i) {
		const char* name = "";
		g.loaded_flats[i].kind = XwaEffects_FlatAt(i, &g.loaded_flats[i].group, &name);
		g.loaded_flats[i].used = XwaEffects_FlatUsed(i);
		snprintf(g.loaded_flats[i].name, sizeof g.loaded_flats[i].name, "%s", name ? name : "");
	}
	XwaEffects_KeepAssetOrder();
}

/* Returns whether the effects still list the assets that the pool was loaded with, in the same order, with
   the same ones in use. */
static int lx_assets_unchanged(void) {
	if (XwaEffects_SixwayCount() != g.loaded_sixway_count ||
		XwaEffects_VolumeCount() != g.loaded_volume_count || XwaEffects_FlatCount() != g.loaded_flat_count)
		return 0;
	for (int i = 0; i < g.loaded_sixway_count; ++i)
		if (strcmp(XwaEffects_SixwayAt(i), g.loaded_sixways[i]) != 0 ||
			XwaEffects_SixwayUsed(i) != g.loaded_sixway_used[i])
			return 0;
	for (int i = 0; i < g.loaded_volume_count; ++i)
		if (strcmp(XwaEffects_VolumeAt(i), g.loaded_volumes[i]) != 0 ||
			XwaEffects_VolumeUsed(i) != g.loaded_volume_used[i])
			return 0;
	for (int i = 0; i < g.loaded_flat_count; ++i) {
		int group = 0;
		const char* name = "";
		const int kind = XwaEffects_FlatAt(i, &group, &name);
		if (kind != g.loaded_flats[i].kind || group != g.loaded_flats[i].group ||
			XwaEffects_FlatUsed(i) != g.loaded_flats[i].used ||
			strcmp(name ? name : "", g.loaded_flats[i].name) != 0)
			return 0;
	}
	return 1;
}

int XwaEffectLayers_Load(XwaRemasterAssets* assets) {
	if (g.loaded)
		return XwaEffects_Count();
	g.loaded = 1;
	g.next_id = 1;
	g.region = -1;
	const int count = XwaEffects_SixwayCount(), flats = XwaEffects_FlatCount();
	char (*paths)[192] = calloc(count > 0 ? (size_t)count : 1, sizeof *paths);
	AeronFlipbookPoolSource* sources = lx_pool_sources(assets, paths);
	int sourced = 0;
	for (int i = 0; sources && i < count + flats; ++i)
		sourced += sources[i].yaml_path != NULL || sources[i].flat != NULL;
	g.pool = sourced > 0 && paths ? AeronFlipbookPool_Load(sources, count + flats) : NULL;
	g.flipbook_count = count;
	int loaded = 0, used = 0, flat_loaded = 0, flat_used = 0;
	for (int i = 0; i < count; ++i) {
		if (!XwaEffects_SixwayUsed(i))
			continue;
		++used;
		if (AeronFlipbookPool_Flipbook(g.pool, i))
			++loaded;
		else
			Aeron_LogWarn(LX_LOG, "effects: %s can't be loaded, so its layers aren't drawn",
						  paths ? paths[i] : XwaEffects_SixwayAt(i));
	}
	for (int i = 0; i < flats; ++i) {
		flat_used += XwaEffects_FlatUsed(i);
		flat_loaded += AeronFlipbookPool_IsFlat(g.pool, count + i);
	}
	free(paths);
	free(sources);
	lx_make_rings();
	lx_make_looks();
	lx_warn_about_fire_ramps();
	for (int i = 0; i < XwaEffects_VolumeCount(); ++i)
		if (XwaEffects_VolumeUsed(i))
			(void)XwaVolumeExplosions_LoadNamed(XwaEffects_VolumeAt(i));
	if (XwaEffects_Count())
		Aeron_LogInfo(
			LX_LOG,
			"effects: %d effects; loaded %d of %d six-way flipbooks and %d of %d flat flipbooks and image "
			"groups in use",
			XwaEffects_Count(), loaded, used, flat_loaded, flat_used);
	lx_note_loaded_assets();
	return XwaEffects_Count();
}

int XwaEffectLayers_DrawsFlipbooks(void) {
	for (int i = 0; i < g.flipbook_count; ++i)
		if (AeronFlipbookPool_Flipbook(g.pool, i))
			return 1;
	/* the flat sprites are drawn with them */
	for (int i = 0; i < g.flat_count; ++i)
		if (AeronFlipbookPool_IsFlat(g.pool, g.flipbook_count + i))
			return 1;
	return 0;
}

int XwaEffectLayers_DrawsParticles(void) { return g.rings[LX_RING_GAME].ring != NULL; }

const AeronFlipbookPool* XwaEffectLayers_Pool(void) { return g.pool; }

void XwaEffectLayers_PrepareMission(XwaRemasterAssets* assets) {
	if (!g.loaded || !g.pool || XwaEffects_FlatCount() == 0)
		return;
	/* the flat flipbooks whose pictures come from elsewhere now, such as a mission's own art; the original
	   pictures that a group takes now are encoded first, together */
	lx_encode_flat_originals(assets);
	int changed = 0;
	for (int i = 0; i < g.flat_count && !changed; ++i) {
		char source[192];
		if (!XwaEffects_FlatUsed(i))
			continue;
		lx_flat_source(assets, i, source, sizeof source);
		changed = strcmp(source, g.flats[i].source) != 0;
	}
	if (!changed)
		return;
	const int count = XwaEffects_SixwayCount(), flats = XwaEffects_FlatCount();
	char (*paths)[192] = calloc(count > 0 ? (size_t)count : 1, sizeof *paths);
	AeronFlipbookPoolSource* sources = lx_pool_sources(assets, paths);
	if (paths && sources && !AeronFlipbookPool_LoadFlat(g.pool, sources, count + flats))
		Aeron_LogWarn(
			LX_LOG, "effects: the flat flipbooks and image groups can't be loaded again, so their layers and "
					"particles aren't drawn");
	free(paths);
	free(sources);
	/* a flat flipbook that can't be loaded now draws nothing */
	lx_make_looks();
}

/* Frees an effect's copies, and their emitters. */
static void lx_free_copies(LxEffect* effect) {
	for (int k = 0; effect->copies && k < effect->copy_count; ++k) {
		if (effect->copies[k].emitter) {
			lx_free_emitter(effect->copies[k].emitter);
			free(effect->copies[k].emitter);
		}
		lx_free_ribbon(effect->copies[k].ribbon);
	}
	free(effect->copies);
	effect->copies = NULL;
	effect->copy_count = 0;
}

static void lx_drop_all_effects(void) {
	for (int i = 0; i < g.effect_count; ++i)
		lx_free_copies(&g.effects[i]);
	g.effect_count = 0;
	if (g.effect_of_slot)
		memset(g.effect_of_slot, 0, sizeof *g.effect_of_slot * g.slot_capacity);
}

void XwaEffectLayers_Shutdown(void) {
	lx_drop_all_effects();
	lx_free_copies(&g.preview.effect);
	lx_release_flipbooks();
	lx_free_originals();
	free(g.carriers);
	for (int r = 0; r < LX_RING_COUNT; ++r)
		free(g.rings[r].births);
	free(g.effects);
	free(g.effect_of_slot);
	free(g.items);
	free(g.lights);
	free(g.flares);
	free(g.volumes);
	free(g.ribbons);
	free(g.ribbon_points);
	for (int i = 0; i < g.hull_count; ++i)
		free(g.hulls[i].area_totals);
	free(g.loaded_sixways);
	free(g.loaded_volumes);
	free(g.loaded_sixway_used);
	free(g.loaded_volume_used);
	free(g.loaded_flats);
	memset(&g, 0, sizeof g);
}

void XwaEffectLayers_Reset(void) {
	lx_drop_all_effects();
	g.sequence_count = 0;
	g.has_tick = 0;
	/* the game's particles go with its effects */
	lx_drop_carriers(LX_RING_GAME);
	AeronParticleRing_Clear(g.rings[LX_RING_GAME].ring);
	g.rings[LX_RING_GAME].birth_count = 0;
	AeronParticleRing_Clear(g.rings[LX_RING_COCKPIT].ring);
	g.rings[LX_RING_COCKPIT].birth_count = 0;
	g.rings[LX_RING_COCKPIT].has_craft_before = 0;
}

int XwaEffectLayers_Draws(const XwaFlightObject* f) {
	return f && f->genus == XWA_SNAP_GENUS_EXPLOSION && f->object_type != XWA_SNAP_TYPE_LIGHTING_1000;
}

/* Gets how many pictures flat flipbook `flat` (in the order of XwaEffects_FlatAt) has, and the width that
   its size describes. For a flat flipbook file, that's its box_px, the largest side of the box of its
   visible pixels, in its pixels; or its pictures' width when the file has no box_px. For an image group,
   it's the width of its widest image, in the game's units. Returns 0 when the pool doesn't have it. */
static int lx_flat_size(int flat, int* images, float* box) {
	if (flat < 0 || flat >= g.flat_count || !AeronFlipbookPool_IsFlat(g.pool, g.flipbook_count + flat))
		return 0;
	if (g.flats[flat].yaml[0]) {
		int w = 0, h = 0;
		const int box_px = AeronFlipbookPool_BoxSize(g.pool, g.flipbook_count + flat);
		*images = AeronFlipbookPool_FrameCount(g.pool, g.flipbook_count + flat);
		*box = AeronFlipbookPool_PictureSize(g.pool, g.flipbook_count + flat, 0, &w, &h)
				   ? (float)(box_px > 0 ? box_px : w)
				   : 0.0f;
		return *images > 0 && *box > 0.0f;
	}
	if (!g.flats[flat].sizes || !(g.flats[flat].widest > 0.0f))
		return 0;
	*images = g.flats[flat].flat.frame_count, *box = g.flats[flat].widest;
	return *images > 0;
}

/* Returns how long flat flipbook `flat` (in the order of XwaEffects_FlatAt) plays at speed 1, in seconds:
   a flat flipbook file's duration. Returns 0 for an image group, which has no times, and when the pool
   doesn't have it. */
static float lx_flat_seconds(int flat) {
	return flat >= 0 && flat < g.flat_count ? AeronFlipbookPool_Duration(g.pool, g.flipbook_count + flat)
											: 0.0f;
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

/* Makes two unit axes perpendicular to `n` and to each other. */
static void lx_perpendicular_axes(const float n[3], float u[3], float v[3]) {
	const float helper[3] = { fabsf(n[0]) < 0.9f ? 1.0f : 0.0f, fabsf(n[0]) < 0.9f ? 0.0f : 1.0f, 0.0f };
	lx_cross(n, helper, u);
	lx_normalize(u);
	lx_cross(n, u, v);
}

/* Picks a direction evenly over the sphere, from two random fractions. */
static void lx_random_direction(float a, float b, float out[3]) {
	const float z = 1.0f - 2.0f * a, r = sqrtf(fmaxf(0.0f, 1.0f - z * z)), phi = 2.0f * LX_PI * b;
	out[0] = r * cosf(phi), out[1] = r * sinf(phi), out[2] = z;
}

/* Rotates `v` by quaternion `q` (w, x, y, z). */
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

/* Picks a rotation evenly among all rotations, from three random fractions (Shoemake's method). */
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

/* Returns a length from the file, in scene units. */
static float lx_random_length(const LxRandom* r, const XwaEffectLength* length, uint32_t key) {
	float metres = lx_random_value(r, &length->value, key, 1);
	if (length->of_source) {
		metres *= XwaEffects_SourceLength(length, &r->effect->record);
		if (length->min_m > 0.0f)
			metres = fmaxf(metres, length->min_m);
		if (length->max_m > 0.0f)
			metres = fminf(metres, length->max_m);
	}
	return metres * XwaEffects_Scale(&r->effect->record) * AERON_OPT_UNITS_PER_METER;
}

/* Converts world vector `v` to the model axes of a source whose axes are `axes` (right, forward and up):
   the OPT axes, where the world vector is right * x - forward * y + up * z. */
static void lx_world_to_model(const float axes[3][3], const float v[3], float out[3]) {
	out[0] = axes[0][0] * v[0] + axes[0][1] * v[1] + axes[0][2] * v[2];
	out[1] = -(axes[1][0] * v[0] + axes[1][1] * v[1] + axes[1][2] * v[2]);
	out[2] = axes[2][0] * v[0] + axes[2][1] * v[1] + axes[2][2] * v[2];
}

static void lx_model_to_world(const float axes[3][3], const float v[3], float out[3]) {
	for (int i = 0; i < 3; ++i)
		out[i] = axes[0][i] * v[0] - axes[1][i] * v[1] + axes[2][i] * v[2];
}

/* Converts `v` from the effect's axes (x right, y up, z forward, as in model files) to the world. */
static void lx_effect_to_world(const LxEffect* effect, const float v[3], float out[3]) {
	for (int i = 0; i < 3; ++i)
		out[i] = effect->axes[XWA_EFFECT_AXIS_RIGHT][i] * v[0] + effect->axes[XWA_EFFECT_AXIS_UP][i] * v[1] +
				 effect->axes[XWA_EFFECT_AXIS_FORWARD][i] * v[2];
}

/* ---- spread: hull ---- */

/* Returns the running total of the areas of `mesh`'s triangles, made the first time. Returns NULL when the
   mesh has no triangles on the CPU. */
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

/* Picks the triangle at fraction `a` of the total area, each as likely as its area. */
static uint32_t lx_pick_triangle(const float* totals, uint32_t triangles, float a) {
	const float at = a * totals[triangles - 1];
	uint32_t lo = 0, hi = triangles - 1;
	while (lo < hi) {
		const uint32_t mid = (lo + hi) / 2;
		if (totals[mid] < at)
			lo = mid + 1;
		else
			hi = mid;
	}
	return lo;
}

/* Gets the point of triangle `t` of `mesh` at fractions `b` and `c`, picked evenly over it, in the model's
 * OPT axes and game units, as a record's point. When `normal` isn't NULL, it also gets the surface's
 * normal there, from the vertices' normals. */
static void lx_triangle_point(const AeronSceneMesh* mesh, uint32_t t, float b, float c, float out[3],
							  float normal[3]) {
	const AeronSceneMeshCpuVertex* v0 = &mesh->cpu_vertices[mesh->cpu_indices[3 * t]];
	const AeronSceneMeshCpuVertex* v1 = &mesh->cpu_vertices[mesh->cpu_indices[3 * t + 1]];
	const AeronSceneMeshCpuVertex* v2 = &mesh->cpu_vertices[mesh->cpu_indices[3 * t + 2]];
	const float r = sqrtf(b), w0 = 1.0f - r, w1 = r * (1.0f - c), w2 = r * c;
	/* the mesh is in metres in the model's OPT axes */
	for (int i = 0; i < 3; ++i)
		out[i] = (w0 * v0->pos[i] + w1 * v1->pos[i] + w2 * v2->pos[i]) * AERON_OPT_UNITS_PER_METER;
	if (normal)
		for (int i = 0; i < 3; ++i)
			normal[i] = w0 * v0->normal[i] + w1 * v1->normal[i] + w2 * v2->normal[i];
}

/* Picks a point evenly over the surface of the model of what blew up, from three random fractions, as an
 * offset from the explosion in the world. The model is posed as it was when the explosion started, and
 * placed so that the point the explosion came from (the record's local position) is at the explosion.
 * Without such a point, the explosion is at the model's origin. Returns 0 when there's no source or its
 * model isn't loaded. */
static int lx_random_point_on_hull(const LxEffect* effect, float a, float b, float c, float out[3],
								   float normal[3]) {
	if (effect->record.source_slot == XWA_EFFECT_RECORD_NO_SLOT || effect->record.source_type == 0)
		return 0;
	/* a part that broke off is a mesh of its craft's model */
	const int part = effect->record.model_type != 0 &&
					 effect->record.model_type != effect->record.source_type &&
					 effect->record.component != XWA_EFFECT_RECORD_NO_MESH;
	const char* name =
		XwaSnapshotExport_ModelName(part ? effect->record.model_type : effect->record.source_type);
	const AeronSceneMesh* mesh = name ? XwaRemasterShip_MeshForName(name) : NULL;
	uint32_t triangles = 0;
	const float* totals = mesh ? lx_triangle_area_totals(mesh, &triangles) : NULL;
	if (!totals)
		return 0;
	/* a triangle, each as likely as its area, then a point evenly over it */
	uint32_t lo = 0;
	if (part) {
		/* only the part's triangles: their areas are the steps of the running total */
		float total = 0.0f;
		for (uint32_t t = 0; t < triangles; ++t)
			if ((uint32_t)mesh->cpu_vertices[mesh->cpu_indices[3 * t]].component == effect->record.component)
				total += totals[t] - (t > 0 ? totals[t - 1] : 0.0f);
		if (!(total > 0.0f))
			return 0;
		float at = a * total;
		uint32_t t = 0;
		for (; t < triangles; ++t) {
			if ((uint32_t)mesh->cpu_vertices[mesh->cpu_indices[3 * t]].component != effect->record.component)
				continue;
			lo = t;
			at -= totals[t] - (t > 0 ? totals[t - 1] : 0.0f);
			if (at <= 0.0f)
				break;
		}
	} else {
		lo = lx_pick_triangle(totals, triangles, a);
	}
	float p[3];
	lx_triangle_point(mesh, lo, b, c, p, normal);
	if (effect->record.flags & XWA_EXPLOSION_RECORD_HAS_POINT)
		for (int i = 0; i < 3; ++i)
			p[i] -= effect->record.local_position[i];
	/* OPT axes in the world: right * x - forward * y + up * z */
	for (int i = 0; i < 3; ++i)
		out[i] = effect->axes[XWA_EFFECT_AXIS_RIGHT][i] * p[0] -
				 effect->axes[XWA_EFFECT_AXIS_FORWARD][i] * p[1] + effect->axes[XWA_EFFECT_AXIS_UP][i] * p[2];
	return 1;
}

/* Picks a vertex of mesh `component` (the game's mesh index) of the model of object type `model_type`,
 * from `fraction` among the corners of the mesh's triangles, in the model's OPT axes and game units, as a
 * record's point. Returns 0 when the model isn't loaded or the mesh has no triangle. */
static int lx_mesh_vertex(uint16_t model_type, uint16_t component, float fraction, float out[3]) {
	const char* name = model_type ? XwaSnapshotExport_ModelName(model_type) : NULL;
	const AeronSceneMesh* mesh = name ? XwaRemasterShip_MeshForName(name) : NULL;
	if (!mesh || !mesh->cpu_vertices || !mesh->cpu_indices)
		return 0;
	uint32_t corners = 0;
	for (uint32_t i = 0; i < mesh->index_count; ++i)
		corners += (uint32_t)mesh->cpu_vertices[mesh->cpu_indices[i]].component == component;
	if (corners == 0)
		return 0;
	uint32_t pick = (uint32_t)(fraction * (float)corners);
	pick = pick < corners ? pick : corners - 1;
	for (uint32_t i = 0; i < mesh->index_count; ++i) {
		const AeronSceneMeshCpuVertex* v = &mesh->cpu_vertices[mesh->cpu_indices[i]];
		if ((uint32_t)v->component != component || pick-- != 0)
			continue;
		for (int k = 0; k < 3; ++k)
			out[k] = v->pos[k] * AERON_OPT_UNITS_PER_METER;
		return 1;
	}
	return 0;
}

/* Moves the record's point to a vertex of its mesh, picked by the hash, where the classic code starts the
 * particles at a random vertex: a hit on the model's box, whose point is off the hull; a broken-off part,
 * which has no point; and a ship's last hull explosion, at its mesh's centre. */
static void lx_place_on_mesh(XwaExplosionRecord* record, uint32_t explosion_id) {
	const uint8_t flags = record->flags;
	if (record->component == XWA_EFFECT_RECORD_NO_MESH || record->model_type == 0 ||
		!((flags & (XWA_EXPLOSION_RECORD_BOX_HIT | XWA_EXPLOSION_RECORD_FINAL)) ||
		  (record->cause == XWA_EFFECT_CAUSE_PART_DETACHED && !(flags & XWA_EXPLOSION_RECORD_HAS_POINT))))
		return;
	const float fraction =
		XwaEffectHash_Fraction(XwaEffectHash(explosion_id, record->start_tick, 0, 0, XWA_EFFECT_KEY_VERTEX));
	if (lx_mesh_vertex(record->model_type, record->component, fraction, record->local_position))
		record->flags |= XWA_EXPLOSION_RECORD_HAS_POINT;
}

/* ---- making the copies ---- */

/* Gets the offset from the explosion to copy `index` of `count` copies of `layer`, from its `offset` and
 * its spread. `pattern` and `pattern_angle` turn an even spread the same way for all the copies. */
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

/* Sets how a thrown copy starts moving, with `offset` its place relative to the explosion. */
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

/* Gets the two axes of a shockwave's plane: across an effect axis, or a random plane, turned by a random
   angle around its normal. */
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

/* Gets a volume's rotation: a random one, or one that turns the volume's up (+Y) to an effect axis, with a
   random turn around that axis. */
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

/* Returns an emitter's own value from `range`, drawn from its seed. */
static float lx_emitter_value(uint32_t seed, const XwaEffectRange* range, uint32_t key, int log_scale) {
	const float fraction = range->high > range->low
							   ? XwaEffectHash_Fraction(XwaEffectHash(seed, 0xffffffffu, 0xfffffffeu, 0, key))
							   : 0.0f;
	return XwaEffectRange_Value(range, fraction, log_scale);
}

/* Sets up the state of emitter `emitter`, whose random values come from `seed`, for an effect whose record is
   `record`: its own values, drawn once. It starts emitting at `start_s`. A trail (`trail_life_s` above 0)
   emits for its particle's life, or for its emit_ms when that's shorter; another emitter for its emit_ms, or
   until its effect ends. */
static void lx_init_emitter(LxEmitter* state, int emitter, uint32_t seed, float start_s, float trail_life_s,
							const XwaExplosionRecord* record) {
	const XwaEffectEmitter* e = XwaEffects_Emitter(emitter);
	memset(state, 0, sizeof *state);
	state->emitter = emitter;
	state->seed = seed;
	if (!e) {
		state->stopped = 1;
		return;
	}
	if (e->look_count > 1)
		state->look_choice = (uint8_t)(XwaEffectHash(seed, 0xffffffffu, 0xfffffffeu, 0, XWA_EFFECT_KEY_LOOK) %
									   (uint32_t)e->look_count);
	state->burst = (int)lx_emitter_value(seed, &e->burst, XWA_EFFECT_KEY_BURST, 0);
	state->rate_per_s = lx_emitter_value(seed, &e->rate_per_s, XWA_EFFECT_KEY_RATE_PER_S, 0);
	state->rate_per_m = lx_emitter_value(seed, &e->rate_per_m, XWA_EFFECT_KEY_RATE_PER_M, 0);
	const float emit_s = 0.001f * lx_emitter_value(seed, &e->emit_ms, XWA_EFFECT_KEY_EMIT, 0);
	const int timed = e->has_emit_ms && !e->emit_whole_life;
	if (trail_life_s > 0.0f)
		state->end_s = start_s + (timed ? fminf(emit_s, trail_life_s) : trail_life_s);
	else
		state->end_s = timed ? start_s + emit_s : INFINITY;
	const float max_alive = lx_emitter_value(seed, &e->max_alive, XWA_EFFECT_KEY_MAX_ALIVE, 0);
	state->max_alive = max_alive<1.0f ? 1 : max_alive>(float) LX_MAX_ALIVE ? LX_MAX_ALIVE : (int)max_alive;
	if (e->spread != XWA_EFFECT_SPREAD_NONE) {
		float metres = lx_emitter_value(seed, &e->spread_length.value, XWA_EFFECT_KEY_SPREAD_LENGTH, 1);
		if (e->spread_length.of_source) {
			metres *= XwaEffects_SourceLength(&e->spread_length, record);
			if (e->spread_length.min_m > 0.0f)
				metres = fmaxf(metres, e->spread_length.min_m);
			if (e->spread_length.max_m > 0.0f)
				metres = fminf(metres, e->spread_length.max_m);
		}
		state->spread_length = metres * XwaEffects_Scale(record) * AERON_OPT_UNITS_PER_METER;
	}
	float turn[3];
	for (uint32_t k = 0; k < 3; ++k)
		turn[k] = XwaEffectHash_Fraction(
			XwaEffectHash(seed, 0xffffffffu, 0xfffffffeu, 0, XWA_EFFECT_KEY_PATTERN + 100 * k));
	lx_random_rotation(turn[0], turn[1], turn[2], state->pattern);
	state->pattern_angle = 2.0f * LX_PI * turn[0];
}

/* Adds the copies of layer `layer_index` to the effect, with their random values. A fallback layer gets one
   copy, which takes its random values from the volume copy `fallback_for_copy`; other layers pass -1. */
static void lx_add_layer_copies(LxEffect* effect, int layer_index, int fallback_for_copy) {
	const XwaEffectLayer* layer = XwaEffects_Layer(layer_index);
	if (!layer)
		return;
	LxRandom r = { effect, layer_index, 0xffffffffu };
	int count =
		fallback_for_copy < 0 ? XwaEffects_CopyCount(&effect->record, effect->explosion_id, layer_index) : 1;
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
		XwaEffects_CopyTiming(&effect->record, effect->explosion_id, layer_index, r.copy_index, &timing);
		copy->size = timing.size_m * AERON_OPT_UNITS_PER_METER;
		copy->size_end = layer->kind == XWA_EFFECT_LAYER_SHOCKWAVE || layer->has_size_end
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
		if (layer->kind == XWA_EFFECT_LAYER_PARTICLES && XwaEffects_Emitter(layer->emitter) &&
			(copy->emitter = malloc(sizeof *copy->emitter)) != NULL)
			lx_init_emitter(copy->emitter, layer->emitter,
							XwaEffectHash(effect->explosion_id, effect->start_tick, (uint32_t)layer_index,
										  r.copy_index, XWA_EFFECT_KEY_EMITTER_SEED),
							copy->delay_s, 0.0f, &effect->record);
		if (layer->kind == XWA_EFFECT_LAYER_RIBBON)
			copy->ribbon = lx_new_ribbon(
				lx_random_value(&r, &layer->lifetime_ms, XWA_EFFECT_KEY_POINT_LIFETIME, 0) * 0.001f);
		++effect->copy_count;
	}
}

/* Returns when copy `copy` stops showing, in seconds since the explosion started, or INFINITY for a loop. */
static float lx_copy_end_time(const LxCopy* copy) {
	const XwaEffectLayer* layer = XwaEffects_Layer(copy->layer_index);
	switch (copy->kind) {
		case XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK: {
			const AeronSixwayFlipbook* flipbook = lx_find_flipbook(layer->asset);
			if (copy->loop)
				return INFINITY;
			const float length = flipbook ? AeronSixwayFlipbook_Duration(flipbook) : 0.0f;
			return copy->delay_s + fmaxf(length - copy->start_s, 0.0f) / copy->play_speed;
		}
		case XWA_EFFECT_LAYER_VOLUME: {
			const AeronVolumeEffectAsset* volume = XwaVolumeExplosions_NamedAsset(layer->asset);
			const float length =
				volume ? (float)AeronVolumeEffect_FrameCount(volume) * AeronVolumeEffect_FrameSeconds(volume)
					   : 0.0f;
			return copy->delay_s + fmaxf(length - copy->start_s, 0.0f) / copy->play_speed;
		}
		case XWA_EFFECT_LAYER_FLAT_FLIPBOOK: {
			if (g.flats && layer->flat >= 0 && layer->flat < g.flat_count && g.flats[layer->flat].yaml[0]) {
				/* a flat flipbook file ends as a six-way flipbook does */
				if (copy->loop)
					return INFINITY;
				return copy->delay_s +
					   fmaxf(lx_flat_seconds(layer->flat) - copy->start_s, 0.0f) / copy->play_speed;
			}
			if (copy->duration_s > 0.0f)
				return copy->delay_s + copy->duration_s;
			if (copy->loop)
				return INFINITY;
			if (!(copy->frames_per_s > 0.0f))
				return copy->delay_s;
			/* each image once, at frames_per_s; nothing when its flat flipbook isn't loaded */
			int images = 0;
			float box = 0.0f;
			if (!lx_flat_size(layer->flat, &images, &box))
				return copy->delay_s;
			return copy->delay_s + (float)images / (copy->frames_per_s * copy->play_speed);
		}
		case XWA_EFFECT_LAYER_PARTICLES:
			/* when it stops emitting: its particles live on in their ring */
			return copy->emitter ? copy->emitter->end_s : copy->delay_s;
		case XWA_EFFECT_LAYER_RIBBON:
			/* it grows for as long as its effect lasts (lx_ribbon_end) */
			return INFINITY;
		default:
			return copy->delay_s + copy->duration_s;
	}
}

/* Finds volume `name` in XwaEffects_VolumeAt and returns its index, or -1. */
static int lx_volume_index(const char* name) {
	for (int i = 0; i < XwaEffects_VolumeCount(); ++i)
		if (strcmp(XwaEffects_VolumeAt(i), name) == 0)
			return i;
	return -1;
}

/* Returns whether `layer` is muted in `effect`. Only the preview has muted layers, which the editor sets. */
static int lx_layer_muted(const LxEffect* effect, const XwaEffectLayer* layer) {
	if (effect != &g.preview.effect || !layer->node)
		return 0;
	for (int i = 0; i < g.preview.muted_count; ++i)
		if (g.preview.muted[i] == layer->node)
			return 1;
	return 0;
}

/* Adds the fallback of volume copy `volume_copy`, in its place: its layer's `fallback`, or the volume's
   own flipbook drawn as a flat sprite, at the volume's time. It keeps the volume copy's size, so
   lx_copy_image draws the flipbook's box_px as big as the volume's smoke. */
static void lx_add_fallback_copy(LxEffect* effect, int volume_copy) {
	const XwaEffectLayer* layer = XwaEffects_Layer(effect->copies[volume_copy].layer_index);
	const int first = effect->copy_count;
	if (layer->fallback_layer >= 0) {
		if (lx_layer_muted(effect, XwaEffects_Layer(layer->fallback_layer)))
			return;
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
	LxCopy* grown = lx_volume_index(layer->asset) >= 0
						? realloc(effect->copies, sizeof *grown * (size_t)(effect->copy_count + 1))
						: NULL;
	if (!grown)
		return;
	effect->copies = grown;
	LxCopy* fallback = &effect->copies[effect->copy_count++];
	*fallback = effect->copies[volume_copy];
	fallback->kind = XWA_EFFECT_LAYER_FLAT_FLIPBOOK;
	fallback->draws_volume_flipbook = 1;
	fallback->fallback_for_copy = volume_copy;
	fallback->mirror = 0;
	for (int ch = 0; ch < 3; ++ch)
		fallback->color[ch] = 1.0f;
}

/* Returns the variant that layer of variants `layer_index` plays in the preview: the one the editor chose
   (XwaEffectLayers_SetPreviewVariants), as an index for XwaEffects_Variant, or -1 for none. Its signature is
   XwaEffectVariantChoice's. */
static int lx_chosen_variant(int layer_index, void* user) {
	(void)user;
	const XwaEffectLayer* layer = XwaEffects_Layer(layer_index);
	if (!layer || !layer->node)
		return -1;
	for (int i = 0; i < g.preview.chosen_count; ++i)
		if (g.preview.chosen_layers[i] == layer->node && g.preview.chosen_variants[i] < layer->variant_count)
			return layer->first_variant + g.preview.chosen_variants[i];
	return -1;
}

/* Adds the copies of the layers from `first` to `first + count - 1` that the effect draws. A layer is drawn
   when its `when` holds, and a layer of variants adds the layers of the variant it picks, or in the preview,
   of the variant that the editor chose. Muted layers get no copies, and neither do the layers in a muted
   layer of variants. Muting doesn't change the other layers' random values, because they come from each
   layer's index and each copy's index within its layer. */
static void lx_add_layers(LxEffect* effect, int first, int count, int depth) {
	for (int k = first; k < first + count; ++k) {
		const XwaEffectLayer* layer = XwaEffects_Layer(k);
		if (!layer || lx_layer_muted(effect, layer) ||
			!XwaEffects_LayerWhen(k, &effect->record, effect->has_object))
			continue;
		if (layer->kind == XWA_EFFECT_LAYER_VARIANTS) {
			const int chosen = effect->preview ? lx_chosen_variant(k, NULL) : -1;
			const XwaEffectVariant* variant = XwaEffects_Variant(
				chosen >= 0 ? chosen : XwaEffects_LayerVariant(&effect->record, effect->explosion_id, k));
			if (variant && depth < 8)
				lx_add_layers(effect, variant->first_layer, variant->layer_count, depth + 1);
			continue;
		}
		lx_add_layer_copies(effect, k, -1);
	}
}

/* Makes the effect's copies: those of its variant's layers, then each volume copy's fallback. */
static void lx_add_copies(LxEffect* effect) {
	const XwaEffectVariant* variant = XwaEffects_EffectVariant(effect->effect_index, effect->variant);
	if (!variant)
		return;
	lx_add_layers(effect, variant->first_layer, variant->layer_count, 0);
	for (int k = 0; k < effect->copy_count; ++k)
		effect->copies[k].end_s = lx_copy_end_time(&effect->copies[k]);
	const int layer_copies = effect->copy_count;
	for (int k = 0; k < layer_copies && effect->copy_count < LX_MAX_EFFECT_COPIES; ++k)
		if (effect->copies[k].kind == XWA_EFFECT_LAYER_VOLUME)
			lx_add_fallback_copy(effect, k);
}

/* Sets the effect's axes, fixed when the explosion starts: the orientation of what blew up when it did
 * (the record's source rows), or else of the explosion object; and the normal of the surface, or else up. */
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

/* Sets up `effect` for an explosion: its record, its axes and its copies. `f` is the explosion object, or
   NULL for an explosion without one. `has_object` says whether the game placed an object for it, for the
   layers' `when`. `preview` is 1 for the preview, which plays the variants that the editor chose. */
static void lx_setup_effect(LxEffect* effect, const XwaExplosionRecord* record, uint16_t slot,
							uint32_t explosion_id, const double world[3], const XwaFlightObject* f,
							int has_object, int preview) {
	memset(effect, 0, sizeof *effect);
	effect->preview = (uint8_t)(preview != 0);
	effect->id = g.next_id++;
	if (g.next_id == 0)
		g.next_id = 1;
	effect->explosion_id = explosion_id;
	effect->start_tick = record->start_tick;
	effect->slot = slot;
	effect->effect_index = record->effect;
	effect->variant = record->variant;
	effect->record = *record;
	lx_place_on_mesh(&effect->record, explosion_id);
	effect->explosion_exists = f != NULL;
	effect->has_object = (uint8_t)(has_object != 0);
	memcpy(effect->explosion_world, world, sizeof effect->explosion_world);
	effect->seen_tick = g.effect_tick;
	lx_set_axes(effect, f);
	lx_add_copies(effect);
	for (int k = 0; k < effect->copy_count; ++k)
		if (effect->copies[k].motion == XWA_EFFECT_MOTION_SOURCE)
			effect->tracks_source = 1;
	const XwaEffectVariant* variant = XwaEffects_EffectVariant(effect->effect_index, effect->variant);
	const XwaEffectLayer* first = variant ? XwaEffects_Layer(variant->first_layer) : NULL;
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
	lx_setup_effect(effect, record, slot, explosion_id, position, f, f != NULL, 0);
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

/* Gets where the explosion is at the frame's tick. Once the game has ended it, it moves on at its last
 * velocity. */
static void lx_explosion_position(const LxEffect* effect, double out[3]) {
	const float elapsed_s =
		effect->explosion_exists
			? 0.0f
			: (float)((double)(g.effect_tick - effect->seen_tick) * XWA_SNAP_GAME_TICK_SECONDS);
	for (int i = 0; i < 3; ++i)
		out[i] = effect->explosion_world[i] + (double)(effect->velocity[i] * elapsed_s);
}

static XwaEffectItem* lx_new_item(void) {
	if (!g.items)
		g.items = malloc(sizeof *g.items * LX_MAX_ITEMS);
	if (!g.items || g.item_count >= LX_MAX_ITEMS) {
		++g.dropped;
		return NULL;
	}
	XwaEffectItem* item = &g.items[g.item_count++];
	memset(item, 0, sizeof *item);
	item->flat = -1;
	return item;
}

static void lx_to_scene(const XwaEffectLayersFrame* frame, const double world[3], float out[3]) {
	for (int i = 0; i < 3; ++i)
		out[i] = (float)(world[i] - (double)frame->origin_world[i]);
}

/* Returns whether a view sees a sphere at `scene_pos`. */
static int lx_visible(const XwaEffectLayersFrame* frame, const float scene_pos[3], float radius) {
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

/* Returns how many pixels wide something `width` wide at `scene_pos` is on the main view's screen. */
static float lx_pixels_wide(const XwaEffectLayersFrame* frame, const float scene_pos[3], float width) {
	const float d[3] = { scene_pos[0] - frame->camera_scene_pos[0], scene_pos[1] - frame->camera_scene_pos[1],
						 scene_pos[2] - frame->camera_scene_pos[2] };
	const float distance = sqrtf(lx_dot(d, d));
	return distance > 1.0f ? width * frame->focal_px / distance : 1e30f;
}

/* Gets where something thrown from `start` at `velocity`, slowed by `drag` and pulled by `acceleration`,
   is after `t` seconds. With drag k and acceleration a, the position is x0 + (a/k) t + (v0 - a/k)(1 -
   e^(-kt)) / k, and x0 + v0 t + a t^2 / 2 without drag. Unlike stepping the motion each frame, this gives
   the same path at any frame rate. */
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

/* Gets where the source is at the frame's tick, and its axes. Once gone, it moves on at its last velocity
   and keeps its last axes. Returns 0 when the source has never been seen. */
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

/* Gets where a point on the source is now: the record's point, moved by `extra` (in the source's model
   axes, game units). Returns 0 when the source has never been seen. */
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

/* Gets where copy `copy` is at `t` seconds since the explosion started, in the world, before its offset
   toward the camera. */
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

/* Returns copy `copy`'s opacity at `t`, faded in after its start and out before its end. */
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
static uint32_t lx_add_volume_layer(const XwaEffectLayersFrame* frame, const LxEffect* effect,
									const LxCopy* copy, int copy_index, float t, const double world[3]) {
	const XwaEffectLayer* layer = XwaEffects_Layer(copy->layer_index);
	const AeronVolumeEffectAsset* volume = XwaVolumeExplosions_NamedAsset(layer->asset);
	const float frame_s = volume ? AeronVolumeEffect_FrameSeconds(volume) : 0.0f;
	if (!volume || !(frame_s > 0.0f))
		return 0;
	if (g.volume_count >= g.volume_capacity) {
		const int capacity = g.volume_capacity ? g.volume_capacity * 2 : 64;
		XwaEffectVolumeLayer* grown = realloc(g.volumes, sizeof *grown * (size_t)capacity);
		if (!grown)
			return 0;
		g.volumes = grown, g.volume_capacity = capacity;
	}
	XwaEffectVolumeLayer* out = &g.volumes[g.volume_count++];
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

/* Returns the stretch of the flipbook that layer `layer` loops over, in seconds of the flipbook, which
   lasts `duration`. The layer shows a six-way flipbook or a flat flipbook file. Returns all zero when it
   doesn't loop. */
static AeronSixwayFlipbookLoop lx_loop(const XwaEffectLayer* layer, float duration) {
	AeronSixwayFlipbookLoop loop = { 0.0f, 0.0f, 0.0f };
	if (!layer->loop || !(duration > 0.0f))
		return loop;
	loop.from = 0.001f * layer->loop_from_ms;
	loop.to = layer->loop_to_ms > 0.0f ? 0.001f * layer->loop_to_ms : duration;
	loop.blend = 0.001f * layer->loop_blend_ms;
	return loop;
}

/* Returns whether copy `copy` keeps playing after its explosion has ended. A loop doesn't. The copies of
   an explosion that the game couldn't place all keep playing, since the game never made that explosion. */
static int lx_copy_outlives_explosion(const LxEffect* effect, const LxCopy* copy) {
	return (copy->linger || effect->unplaced) && isfinite(copy->end_s);
}

/* Gets where copy `copy` is at `t` seconds since the explosion started, in the world: moved toward the
   camera by its camera offset, but no closer than one unit in front of it. */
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

/* Finds what a flat flipbook, flash or shockwave copy shows at `since_start` seconds after the copy
   started, and its half width and height. It shows flat flipbook *flat (in the order of XwaEffects_FlatAt),
   its layer's `flat`, at *time in the flipbook's seconds, looping over *loop (all zero for none). An image
   group has no times: its picture i shows from i / *frames_per_s. A flat flipbook file plays as a six-way
   flipbook does, and a volume's own flipbook at the volume's time. Returns 0 when it has nothing to show,
   as for a flash without an image. */
static int lx_copy_image(LxCopy* copy, float since_start, int* flat, float* time,
						 AeronSixwayFlipbookLoop* loop, float* frames_per_s, float* half_width,
						 float* half_height) {
	const XwaEffectLayer* layer = XwaEffects_Layer(copy->layer_index);
	int images = 0;
	float box = 0.0f;
	*flat = layer->flat;
	if (!lx_flat_size(*flat, &images, &box))
		return 0;
	*loop = (AeronSixwayFlipbookLoop) { 0.0f, 0.0f, 0.0f };
	*frames_per_s = 1.0f;
	/* an image group's picture, for its size */
	int image = 0;
	const int file = g.flats[*flat].yaml[0] != '\0';
	if (file) {
		*time = since_start * copy->play_speed + copy->start_s;
		if (!copy->draws_volume_flipbook)
			*loop = lx_loop(layer, lx_flat_seconds(*flat));
	} else if (copy->kind == XWA_EFFECT_LAYER_FLAT_FLIPBOOK && copy->frames_per_s > 0.0f) {
		*frames_per_s = copy->frames_per_s;
		*time = since_start * copy->play_speed;
		image = (int)floorf(*time * *frames_per_s);
		if (copy->duration_s <= 0.0f && !copy->loop)
			copy->end_s = copy->delay_s + (float)images / (copy->frames_per_s * copy->play_speed);
		if (copy->loop) {
			*loop = (AeronSixwayFlipbookLoop) { 0.0f, (float)images / *frames_per_s, 0.0f };
			image %= images;
		} else if (image >= images) {
			return 0;
		}
	} else if (copy->kind == XWA_EFFECT_LAYER_FLAT_FLIPBOOK) {
		/* each image once over its duration */
		*time = 0.0f;
		if (copy->duration_s > 0.0f) {
			*time = since_start;
			*frames_per_s = (float)images / copy->duration_s;
			image = (int)floorf(since_start / copy->duration_s * (float)images);
		}
	} else {
		/* a flash or a shockwave shows one image: at one picture a second, it's at time `image` */
		image = layer->frame - 1;
	}
	image = image < 0 ? 0 : image >= images ? images - 1 : image;
	if (!file && copy->kind != XWA_EFFECT_LAYER_FLAT_FLIPBOOK)
		*time = (float)image;
	float w = box, h = box;
	if (file) {
		int pw = 0, ph = 0;
		if (AeronFlipbookPool_PictureSize(g.pool, g.flipbook_count + *flat, 0, &pw, &ph))
			w = (float)pw, h = (float)ph;
	} else {
		w = g.flats[*flat].sizes[2 * image], h = g.flats[*flat].sizes[2 * image + 1];
	}
	float width = copy->kind == XWA_EFFECT_LAYER_SHOCKWAVE
					  ? copy->size + (copy->size_end - copy->size) *
										 fminf(fmaxf(since_start / copy->duration_s, 0.0f), 1.0f)
					  : copy->size;
	/* with per_pixel, the size is a length per pixel of the picture */
	if (copy->kind == XWA_EFFECT_LAYER_FLAT_FLIPBOOK && !copy->draws_volume_flipbook && layer->size.per_pixel)
		width *= box;
	/* A flat flipbook's size is the width of its box: box_px for a file or a volume's own flipbook, and the
	   widest image for an image group. The picture keeps its width relative to the box, so a file's picture
	   is wider than its size, and an image group's narrower images draw narrower. */
	*half_width =
		0.5f * width * (copy->kind == XWA_EFFECT_LAYER_FLAT_FLIPBOOK && box > 0.0f ? w / box : 1.0f);
	*half_height = w > 0.0f ? *half_width * h / w : *half_width;
	return 1;
}

/* Updates a sprite's up direction for this frame, so the sprite keeps its roll in the world. The sprite faces
   the camera, so its up must lie in the view plane. On the first frame, the up is the main camera's up. On
   each later frame, the previous up is projected onto the main camera's view plane. A camera roll leaves the
   up unchanged, and a camera turn tilts it only as much as needed. The projection only gets too short after a
   camera cut. The up then starts again from the camera's up. */
static void lx_follow_up(const XwaEffectLayersFrame* frame, LxCopy* copy) {
	if (copy->has_up && copy->up_frame == g.frame)
		return;
	copy->up_frame = g.frame;
	if (copy->has_up) {
		const float along = lx_dot(copy->up, frame->camera_forward);
		float up[3];
		for (int i = 0; i < 3; ++i)
			up[i] = copy->up[i] - frame->camera_forward[i] * along;
		const float length = sqrtf(lx_dot(up, up));
		if (length >= LX_UP_MIN_PROJECTED) {
			for (int i = 0; i < 3; ++i)
				copy->up[i] = up[i] / length;
			return;
		}
	}
	memcpy(copy->up, frame->camera_up, sizeof copy->up);
	copy->has_up = 1;
}

/* Returns 1 and sets *roll to the screen roll that puts the picture's up along `up`, in the view with rows
   `rows` (x right, y down). Roll r puts the picture's up along (-sin r, -cos r) on screen. Returns 0 when
   `up` points almost straight along the view's axis. */
static int lx_roll_of_up(const float up[3], const float rows[9], float* roll) {
	const float x = rows[0] * up[0] + rows[1] * up[1] + rows[2] * up[2];
	const float y = rows[3] * up[0] + rows[4] * up[1] + rows[5] * up[2];
	if (x * x + y * y < LX_UP_MIN_PROJECTED * LX_UP_MIN_PROJECTED)
		return 0;
	*roll = atan2f(-x, -y);
	return 1;
}

float XwaEffectLayers_ItemRoll(const XwaEffectItem* item, const float world_to_view[9]) {
	float from = 0.0f;
	(void)lx_roll_of_up(item->up, world_to_view, &from);
	return from + item->roll;
}

float XwaEffectLayers_ItemPreviousRoll(const XwaEffectItem* item, const float world_to_view[9]) {
	float from = 0.0f;
	(void)lx_roll_of_up(item->previous_up, world_to_view, &from);
	return from + item->previous_roll;
}

/* Adds copy `copy`'s item to the frame, if it shows at `t`. For a volume copy, adds its volume layer and its
   fallback's item, marked with the layer's id; a fallback is skipped otherwise (`fallback_for_volume` 0). */
static void lx_add_copy_item(const XwaEffectLayersFrame* frame, LxEffect* effect, LxCopy* copy,
							 int copy_index, float t, uint32_t fallback_for_volume) {
	const XwaEffectLayer* layer = XwaEffects_Layer(copy->layer_index);
	/* a particles layer draws its particles (lx_update_emitter), and a ribbon its ribbon (lx_add_ribbon) */
	if (copy->kind == XWA_EFFECT_LAYER_PARTICLES || copy->kind == XWA_EFFECT_LAYER_RIBBON ||
		t < copy->delay_s || t >= copy->end_s ||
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
	/* Update the up even when the copy isn't drawn. Otherwise, if the camera turns a lot while the copy is
	   hidden, one large update could reset its up. */
	lx_follow_up(frame, copy);
	const float since_start = t - copy->delay_s;
	const float opacity = lx_copy_opacity(copy, t);
	if (!(opacity > 0.0f))
		return;
	float scene_pos[3];
	lx_to_scene(frame, world, scene_pos);
	float half_width = 0.5f * copy->size, half_height = half_width;
	const AeronSixwayFlipbook* flipbook = NULL;
	float time = 0.0f, frames_per_s = 1.0f;
	AeronSixwayFlipbookLoop loop = { 0.0f, 0.0f, 0.0f };
	int flat = -1;
	if (copy->kind == XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK) {
		flipbook = lx_find_flipbook(layer->asset);
		if (!flipbook || !(AeronSixwayFlipbook_BoxSize(flipbook) > 0.0f))
			return;
		time = since_start * copy->play_speed + copy->start_s;
		loop = lx_loop(layer, AeronSixwayFlipbook_Duration(flipbook));
		/* the picture is wider than the smoke's box */
		half_width = half_height = 0.5f * copy->size * AeronSixwayFlipbook_PictureSize(flipbook) /
								   AeronSixwayFlipbook_BoxSize(flipbook);
	} else if (!lx_copy_image(copy, since_start, &flat, &time, &loop, &frames_per_s, &half_width,
							  &half_height)) {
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
	XwaEffectItem* item = lx_new_item();
	if (!item)
		return;
	item->effect_id = effect->id;
	item->fallback_for_volume = fallback_for_volume;
	memcpy(item->world, world, sizeof item->world);
	memcpy(item->scene_pos, scene_pos, sizeof item->scene_pos);
	item->half_width = half_width;
	item->half_height = half_height;
	item->roll = copy->roll + copy->roll_rate * since_start;
	memcpy(item->up, copy->up, sizeof item->up);
	item->opacity = opacity;
	if (copy->previous_frame + 1 == g.frame) {
		lx_to_scene(frame, copy->previous_world, item->previous_scene_pos);
		item->previous_half_width = copy->previous_half_width;
		item->previous_half_height = copy->previous_half_height;
		item->previous_roll = copy->previous_roll;
		memcpy(item->previous_up, copy->previous_up, sizeof item->previous_up);
		item->has_previous = 1;
	}
	memcpy(copy->previous_world, world, sizeof copy->previous_world);
	copy->previous_half_width = half_width, copy->previous_half_height = half_height;
	copy->previous_roll = item->roll;
	memcpy(copy->previous_up, copy->up, sizeof copy->previous_up);
	copy->previous_frame = g.frame;
	item->time = time;
	item->loop = loop;
	if (flipbook) {
		item->kind = XWA_EFFECT_ITEM_SIXWAY_SPRITE;
		item->sixway = flipbook;
		item->smoke_lighting = copy->smoke_lighting;
		AeronSceneSixwaySpriteLook_Default(&item->look);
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
		copy->kind == XWA_EFFECT_LAYER_SHOCKWAVE ? XWA_EFFECT_ITEM_SHOCKWAVE : XWA_EFFECT_ITEM_FLAT_SPRITE;
	item->flat = g.flipbook_count + flat;
	item->frames_per_s = frames_per_s;
	item->mirror = copy->mirror;
	item->volume_flipbook = copy->draws_volume_flipbook;
	for (int ch = 0; ch < 3; ++ch)
		item->color[ch] = copy->color[ch] * opacity;
	memcpy(item->plane_u, copy->plane_u, sizeof item->plane_u);
	memcpy(item->plane_v, copy->plane_v, sizeof item->plane_v);
}

/* Adds a flash copy's lens flare to the frame, if it shows at `t`. The strength follows the layer's curve:
   the first point's strength before it, linear between points, none after the last. Without a curve, a short
   peak at the start. */
static void lx_add_copy_flare(const XwaEffectLayersFrame* frame, LxEffect* effect, LxCopy* copy, float t) {
	static const float default_ms[3] = { 0.0f, 50.0f, 250.0f }, default_strength[3] = { 0.0f, 0.2f, 0.0f };
	const XwaEffectLayer* layer = XwaEffects_Layer(copy->layer_index);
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
		XwaEffectFlare* grown = realloc(g.flares, sizeof *grown * (size_t)capacity);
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
	XwaEffectFlare* flare = &g.flares[g.flare_count++];
	memcpy(flare->world, world, sizeof flare->world);
	memcpy(flare->scene_pos, scene_pos, sizeof flare->scene_pos);
	flare->strength = strength;
}

/* ---- ribbons ---- */

/* Returns whether copy `copy`'s ribbon still grows: while its effect lasts, and while its source is there
   for `motion: source`. It doesn't outlive its explosion, as an emitter that emits for its effect's whole
   life doesn't. */
static int lx_ribbon_grows(const LxEffect* effect, const LxCopy* copy) {
	return effect->explosion_exists && !(copy->motion == XWA_EFFECT_MOTION_SOURCE && effect->source_gone);
}

/* Returns when the last point of copy `copy`'s ribbon dies, in seconds since its effect started, or
   INFINITY while it grows. */
static float lx_ribbon_end(const LxEffect* effect, const LxCopy* copy) {
	const LxRibbon* r = copy->ribbon;
	if (!r)
		return copy->delay_s;
	if (!r->stopped && lx_ribbon_grows(effect, copy))
		return INFINITY;
	/* one that never started has nothing to show */
	return r->has_head ? r->head_t + r->lifetime_s : copy->delay_s;
}

/* Keeps a point at `world`, made at `t`, as the ribbon's newest; when the ribbon is full, its oldest goes. */
static void lx_ribbon_keep(LxRibbon* r, const double world[3], float t) {
	if (r->count == r->capacity) {
		r->first = (r->first + 1) % r->capacity;
		--r->count;
	}
	const int at = (r->first + r->count) % r->capacity;
	memcpy(r->world[at], world, sizeof r->world[at]);
	r->t[at] = t;
	++r->count;
}

/* Places copy `copy`'s ribbon at `t` seconds since its effect started. While it grows, it keeps a point at
   each step of the effect's clock since it was last placed, on the line from where it was then to where it is
   now, as a moving emitter spreads its births (lx_emit), and its head moves to where the copy is now. Then it
   drops its points that have lived their life, but the newest of them, where its tail is cut. Its clock is
   the game's, so it stops when the game does, as when a film is frozen. */
static void lx_update_ribbon(LxEffect* effect, LxCopy* copy, float t) {
	LxRibbon* r = copy->ribbon;
	if (!r || t < copy->delay_s)
		return;
	if (!r->stopped && !lx_ribbon_grows(effect, copy))
		r->stopped = 1;
	if (!r->stopped) {
		double world[3];
		lx_copy_position(effect, copy, t, world);
		if (!r->has_head) {
			/* it starts where the copy is the first time it's placed */
			lx_ribbon_keep(r, world, t);
			r->has_head = 1;
		} else if (t > r->head_t) {
			/* the steps after the head's, but none that would already be dead */
			const double span = (double)(t - r->head_t);
			const double first = fmax(floor((double)r->head_t / r->step_s) + 1.0,
									  floor((double)(t - r->lifetime_s) / r->step_s));
			for (double k = first; k * r->step_s <= (double)t; k += 1.0) {
				const double at_t = k * r->step_s, f = (at_t - (double)r->head_t) / span;
				double at[3];
				for (int i = 0; i < 3; ++i)
					at[i] = r->head[i] + (world[i] - r->head[i]) * f;
				lx_ribbon_keep(r, at, (float)at_t);
			}
		}
		memcpy(r->head, world, sizeof r->head);
		r->head_t = t;
	}
	while (r->count >= 2 && t - r->t[(r->first + 1) % r->capacity] >= r->lifetime_s) {
		r->first = (r->first + 1) % r->capacity;
		--r->count;
	}
}

/* Grows the frame's lists of ribbons and of their points to hold `ribbons` and `points` more. */
static int lx_reserve_ribbons(int ribbons, int points) {
	if (g.ribbon_count + ribbons > g.ribbon_capacity) {
		const int capacity = g.ribbon_capacity ? g.ribbon_capacity * 2 : 64;
		XwaEffectRibbon* grown = realloc(g.ribbons, sizeof *grown * (size_t)capacity);
		if (!grown)
			return 0;
		g.ribbons = grown, g.ribbon_capacity = capacity;
	}
	if (g.ribbon_point_count + points > g.ribbon_point_capacity) {
		int capacity = g.ribbon_point_capacity ? g.ribbon_point_capacity : 1024;
		while (capacity < g.ribbon_point_count + points)
			capacity *= 2;
		XwaEffectRibbonPoint* grown = realloc(g.ribbon_points, sizeof *grown * (size_t)capacity);
		if (!grown)
			return 0;
		g.ribbon_points = grown, g.ribbon_point_capacity = capacity;
	}
	return 1;
}

/* Adds copy `copy`'s ribbon to the frame at `t` seconds since its effect started: its points still alive, the
   oldest first, its tail cut where a point's age reaches its life, then its head; each with its width, its
   place along the picture and its colour at its age. */
static void lx_add_ribbon(const XwaEffectLayersFrame* frame, const LxEffect* effect, const LxCopy* copy,
						  float t) {
	const LxRibbon* r = copy->ribbon;
	const XwaEffectLayer* layer = XwaEffects_Layer(copy->layer_index);
	int images = 0;
	float box = 0.0f;
	if (!r || !r->has_head || r->count < 1 || t < copy->delay_s || !layer ||
		!lx_flat_size(layer->flat, &images, &box))
		return;
	if (!frame->snap->trails_enabled) {
		++g.ribbons_hidden;
		return;
	}
	const float life = r->lifetime_s;
	const float newest_t = r->t[(r->first + r->count - 1) % r->capacity];
	const int with_head = r->head_t > newest_t + 1e-4f;
	const int n = r->count + with_head;
	if (n < 2 || t - fmaxf(newest_t, r->head_t) >= life)
		return;
	if (g.ribbon_point_count + n > LX_MAX_RIBBON_POINTS) {
		++g.dropped;
		return;
	}
	if (!lx_reserve_ribbons(1, n))
		return;
	XwaEffectRibbonPoint* out = &g.ribbon_points[g.ribbon_point_count];
	float ages[AERON_SCENE_RIBBON_MAX_POINTS];
	for (int i = 0; i < n; ++i) {
		const int at = (r->first + i) % r->capacity;
		memcpy(out[i].world, i < r->count ? r->world[at] : r->head, sizeof out[i].world);
		ages[i] = t - (i < r->count ? r->t[at] : r->head_t);
	}
	if (ages[0] > life && ages[0] > ages[1]) {
		/* the tail ends where a point's age reaches its life */
		const double f = (double)((ages[0] - life) / (ages[0] - ages[1]));
		for (int i = 0; i < 3; ++i)
			out[0].world[i] += (out[1].world[i] - out[0].world[i]) * f;
		ages[0] = life;
	}
	float low[3] = { INFINITY, INFINITY, INFINITY }, high[3] = { -INFINITY, -INFINITY, -INFINITY },
		  widest_half = 0.0f;
	for (int i = 0; i < n; ++i) {
		XwaEffectRibbonPoint* p = &out[i];
		lx_to_scene(frame, p->world, p->scene_pos);
		const float f = fminf(fmaxf(ages[i] / life, 0.0f), 1.0f);
		p->half_width = 0.5f * (copy->size + (copy->size_end - copy->size) * f);
		p->v = f * layer->repeat;
		float opacity = copy->opacity;
		if (copy->fade_in_s > 0.0f)
			opacity *= fminf(fmaxf(ages[i] / copy->fade_in_s, 0.0f), 1.0f);
		if (copy->fade_out_s > 0.0f)
			opacity *= fminf(fmaxf((life - ages[i]) / copy->fade_out_s, 0.0f), 1.0f);
		for (int ch = 0; ch < 3; ++ch)
			p->color[ch] = copy->color[ch] * opacity;
		p->color[3] = opacity;
		for (int a = 0; a < 3; ++a)
			low[a] = fminf(low[a], p->scene_pos[a]), high[a] = fmaxf(high[a], p->scene_pos[a]);
		widest_half = fmaxf(widest_half, p->half_width);
	}
	const float centre[3] = { 0.5f * (low[0] + high[0]), 0.5f * (low[1] + high[1]),
							  0.5f * (low[2] + high[2]) };
	const float half[3] = { 0.5f * (high[0] - low[0]), 0.5f * (high[1] - low[1]), 0.5f * (high[2] - low[2]) };
	if (!lx_visible(frame, centre, sqrtf(lx_dot(half, half)) + widest_half))
		return;
	const XwaEffectRibbonPoint* head = &out[n - 1];
	if (layer->min_screen_px > 0.0f &&
		lx_pixels_wide(frame, head->scene_pos, 2.0f * head->half_width) < layer->min_screen_px)
		return;
	XwaEffectRibbon* ribbon = &g.ribbons[g.ribbon_count++];
	ribbon->effect_id = effect->id;
	ribbon->source_slot = effect->source_gone ? XWA_EFFECT_RECORD_NO_SLOT : effect->record.source_slot;
	ribbon->flat = g.flipbook_count + layer->flat;
	ribbon->image = layer->frame - 1 < 0 ? 0 : layer->frame - 1 >= images ? images - 1 : layer->frame - 1;
	ribbon->first_point = g.ribbon_point_count;
	ribbon->point_count = n;
	g.ribbon_point_count += n;
}

/* Gets the light of the effect's first copy of kind `kind`, from its flipbook's or volume's light curve,
   at `t`. Returns 0 when that copy isn't showing or has no light curve. */
static int lx_layer_light(const LxEffect* effect, int kind, float t, XwaEffectPointLight* light) {
	const LxCopy* copy = NULL;
	for (int k = 0; k < effect->copy_count && !copy; ++k)
		if (effect->copies[k].kind == kind && effect->copies[k].fallback_for_copy < 0)
			copy = &effect->copies[k];
	if (!copy || t < copy->delay_s || t >= copy->end_s)
		return 0;
	const XwaEffectLayer* layer = XwaEffects_Layer(copy->layer_index);
	const float played_s = (t - copy->delay_s) * copy->play_speed + copy->start_s;
	float radius = 0.0f, scale = 0.0f;
	if (kind == XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK) {
		const AeronSixwayFlipbook* flipbook = lx_find_flipbook(layer->asset);
		const float box = flipbook ? AeronSixwayFlipbook_BoxSize(flipbook) : 0.0f;
		const AeronSixwayFlipbookLoop loop =
			lx_loop(layer, flipbook ? AeronSixwayFlipbook_Duration(flipbook) : 0.0f);
		if (!(box > 0.0f) || !AeronSixwayFlipbook_Light(flipbook, played_s, &loop, light->rgb, &radius))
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
	light->kind = XWA_EFFECT_POINT_LIGHT_FLIPBOOK;
	return 1;
}

/* Returns when the light of copy `copy`'s emitter goes out, in seconds since the effect started: when its
   last particle dies. Returns INFINITY while it may still emit without an end. */
static float lx_emitter_light_end(const LxCopy* copy, const XwaEffectEmitter* e) {
	const LxEmitter* s = copy->emitter;
	const float emit_end = s->stopped ? fminf(s->end_s, s->has_last ? s->last_t : copy->delay_s) : s->end_s;
	return emit_end + e->lifetime_ms.high * 0.001f;
}

/* Returns when the effect's last layer ends, in seconds since the effect started: for a particles layer,
   when its last particle dies, and for a ribbon, when its last point dies. Returns INFINITY when one has
   no end yet. */
static float lx_effect_end(const LxEffect* effect) {
	float end = 0.0f;
	for (int k = 0; k < effect->copy_count; ++k) {
		const LxCopy* copy = &effect->copies[k];
		const XwaEffectEmitter* e = copy->emitter ? XwaEffects_Emitter(copy->emitter->emitter) : NULL;
		if (e)
			end = fmaxf(end, lx_emitter_light_end(copy, e));
		else
			end = fmaxf(end, copy->ribbon ? lx_ribbon_end(effect, copy) : copy->end_s);
	}
	return end;
}

/* Gets the light of `definition` at `t`, in seconds since the effect started, for a light that started at
   `start` and ends at `end` (INFINITY when its end isn't known). With a curve, that's its colour and power
   then, plus the watts per metre of the effect's first layer's size. Without one, it's its colour and
   power, which with `fade` drop to 0 at the end. Sets the light's rgb in watts per channel and its radius.
   Returns 0 when it gives no light then. */
static int lx_defined_light(const LxEffect* effect, const XwaEffectLightDefinition* definition, float t,
							float start, float end, XwaEffectPointLight* light) {
	const float ms = (t - start) * 1000.0f;
	float rgb[3] = { 0.0f, 0.0f, 0.0f }, power_w = 0.0f;
	if (definition->curve_count > 0) {
		/* the points before and after `ms` */
		const int count = definition->curve_count;
		int after = count - 1;
		for (int p = 0; p < count; ++p)
			if (ms < definition->curve_ms[p]) {
				after = p;
				break;
			}
		const int before = after > 0 ? after - 1 : 0;
		const float span = definition->curve_ms[after] - definition->curve_ms[before];
		const float s =
			span > 0.0f ? fminf(fmaxf((ms - definition->curve_ms[before]) / span, 0.0f), 1.0f) : 1.0f;
		for (int ch = 0; ch < 3; ++ch)
			rgb[ch] = definition->curve_rgb[before][ch] +
					  (definition->curve_rgb[after][ch] - definition->curve_rgb[before][ch]) * s;
		/* no light outside the curve; within it, plus the watts per metre of the first layer's size */
		if (ms >= definition->curve_ms[0] && ms <= definition->curve_ms[count - 1]) {
			power_w = definition->curve_power_w[before] +
					  (definition->curve_power_w[after] - definition->curve_power_w[before]) * s;
			if (effect->copy_count > 0)
				power_w += definition->power_w_per_m * effect->copies[0].size / AERON_OPT_UNITS_PER_METER;
		}
	} else if (t < end) {
		memcpy(rgb, definition->color, sizeof rgb);
		power_w = definition->power_w;
		if (definition->fade && isfinite(end) && end > start)
			power_w *= (end - t) / (end - start);
	}
	for (int ch = 0; ch < 3; ++ch)
		light->rgb[ch] = rgb[ch] * power_w;
	light->radius = definition->radius_m * AERON_OPT_UNITS_PER_METER;
	return power_w > 0.0f;
}

/* Returns the light of the effect: its variant's own, or the effect's. Returns NULL when it has none. */
static const XwaEffectLight* lx_effect_light(const LxEffect* effect) {
	const XwaEffect* definition = XwaEffects_Effect(effect->effect_index);
	if (!definition)
		return NULL;
	const XwaEffectVariant* variant = XwaEffects_EffectVariant(effect->effect_index, effect->variant);
	const XwaEffectLight* light = variant && variant->has_light ? &variant->light : &definition->light;
	return light->from != XWA_EFFECT_LIGHT_NONE ? light : NULL;
}

/* Adds the effect's light at `t` to the frame, at the explosion's position, or at its point on the source
   when the first layer stays there. */
static void lx_add_effect_light(const XwaEffectLayersFrame* frame, LxEffect* effect, float t) {
	const XwaEffectLight* definition = lx_effect_light(effect);
	if (!definition)
		return;
	XwaEffectPointLight light;
	memset(&light, 0, sizeof light);
	light.effect_id = effect->id;
	int lit = 0;
	if (definition->from == XWA_EFFECT_LIGHT_FLIPBOOK) {
		lit = lx_layer_light(effect, XWA_EFFECT_LAYER_SIXWAY_FLIPBOOK, t, &light);
	} else if (definition->from == XWA_EFFECT_LIGHT_VOLUME) {
		lit = lx_layer_light(effect, XWA_EFFECT_LAYER_VOLUME, t, &light);
	} else {
		/* a light with a curve ends after its last point, and one without at the end of the effect's last
		 * layer */
		const XwaEffectLightDefinition* own = &definition->definition;
		lit = lx_defined_light(effect, own, t, 0.0f, own->curve_count > 0 ? INFINITY : lx_effect_end(effect),
							   &light);
		light.kind = XWA_EFFECT_POINT_LIGHT_WATTS;
	}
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
		XwaEffectPointLight* grown = realloc(g.lights, sizeof *grown * (size_t)capacity);
		if (!grown)
			return;
		g.lights = grown, g.light_capacity = capacity;
	}
	g.lights[g.light_count++] = light;
}

/* Adds the light of copy `copy`'s emitter at `t`, at the emitter, until its last particle dies. A cockpit's
   effect is in the cockpit's space, which its source's position and axes turn into the world. The light is
   added even when it gives no light then: without model lights, the flight renderer draws the original game's
   light in its place. */
static void lx_add_emitter_light(const XwaEffectLayersFrame* frame, LxEffect* effect, LxCopy* copy, float t) {
	const XwaEffectEmitter* e = copy->emitter ? XwaEffects_Emitter(copy->emitter->emitter) : NULL;
	if (!e || !e->has_light || t < copy->delay_s)
		return;
	const float end = lx_emitter_light_end(copy, e);
	if (!(t < end))
		return;
	XwaEffectPointLight light;
	memset(&light, 0, sizeof light);
	lx_defined_light(effect, &e->light, t, copy->delay_s, end, &light);
	light.kind = XWA_EFFECT_POINT_LIGHT_PARTICLES;
	light.effect_id = effect->id;
	light.source_slot = effect->record.source_slot;
	light.cockpit = effect->cockpit;
	double world[3];
	lx_copy_position(effect, copy, t, world);
	if (effect->cockpit) {
		/* from the cockpit's space, around the craft */
		double craft[3];
		float axes[3][3];
		if (!lx_source_now(effect, craft, axes))
			return;
		for (int i = 0; i < 3; ++i)
			light.world[i] = craft[i] + (double)axes[0][i] * world[0] + (double)axes[1][i] * world[1] +
							 (double)axes[2][i] * world[2];
	} else {
		memcpy(light.world, world, sizeof light.world);
	}
	lx_to_scene(frame, light.world, light.scene_pos);
	if (g.light_count >= g.light_capacity) {
		const int capacity = g.light_capacity ? g.light_capacity * 2 : 64;
		XwaEffectPointLight* grown = realloc(g.lights, sizeof *grown * (size_t)capacity);
		if (!grown)
			return;
		g.lights = grown, g.light_capacity = capacity;
	}
	g.lights[g.light_count++] = light;
}

/* Returns whether the effect has a copy that still shows at `t` or later, an emitter that hasn't made its
   burst yet, an emitter whose light is still on, or a ribbon with points alive. */
static int lx_effect_still_playing(const LxEffect* effect, float t) {
	for (int k = 0; k < effect->copy_count; ++k) {
		const LxCopy* copy = &effect->copies[k];
		const XwaEffectEmitter* e = copy->emitter ? XwaEffects_Emitter(copy->emitter->emitter) : NULL;
		if (e && e->has_light && t < lx_emitter_light_end(copy, e))
			return 1;
		if (copy->ribbon && t < lx_ribbon_end(effect, copy))
			return 1;
		if (t < copy->end_s && (effect->explosion_exists || lx_copy_outlives_explosion(effect, copy)))
			return 1;
		if (copy->emitter && !copy->emitter->burst_done && !copy->emitter->stopped &&
			copy->emitter->burst > 0)
			return 1;
	}
	return 0;
}

/* Returns `record` with the effect that the current files pick for it. Only the snapshot that was current
   at the last reload needs this: it holds the old files' picks. */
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
	if (record->effect == XWA_EFFECT_HIDDEN || !XwaEffects_Effect(record->effect) ||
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

/* Starts the effect of an event without an explosion (effect_records.h): anchored at its point on its source,
   while the source is there. A hit seen from the cockpit is anchored in the cockpit's space instead: its
   world is the craft's model axes, around the craft's origin, and its particles go to the cockpit's ring. */
static void lx_start_event(const XwaExplosionEvent* event) {
	const uint32_t id = XwaEffectHash_WorldPoint(event->world_pos);
	XwaExplosionRecord fresh;
	const XwaExplosionRecord* picked = lx_current_record(&event->record, id, &fresh);
	if (picked->effect == XWA_EFFECT_NONE || picked->effect == XWA_EFFECT_HIDDEN ||
		picked->source_slot == XWA_EFFECT_RECORD_NO_SLOT)
		return;
	XwaExplosionRecord record = *picked;
	const int cockpit = record.cause == XWA_EFFECT_CAUSE_COCKPIT_HIT;
	int32_t world[3] = { event->world_pos[0], event->world_pos[1], event->world_pos[2] };
	if (cockpit) {
		/* the model axes are the cockpit's world: right is x, forward y and up z */
		static const int16_t identity[9] = { 32767, 0, 0, 0, 32767, 0, 0, 0, 32767 };
		memcpy(record.source_rows, identity, sizeof identity);
		world[0] = (int32_t)lroundf(record.local_position[0]);
		world[1] = (int32_t)lroundf(-record.local_position[1]);
		world[2] = (int32_t)lroundf(record.local_position[2]);
		g.rings[LX_RING_COCKPIT].craft_slot = record.source_slot;
	}
	LxEffect* effect = lx_start_effect(&record, XWA_EFFECT_RECORD_NO_SLOT, id, world, NULL);
	if (!effect)
		return;
	effect->anchored = 1;
	effect->tracks_source = 1;
	effect->cockpit = (uint8_t)cockpit;
	effect->anchor_motion = cockpit ? XWA_EFFECT_MOTION_STILL : XWA_EFFECT_MOTION_SOURCE;
	for (int i = 0; i < 3; ++i)
		effect->anchor_start[i] = (double)world[i];
	if (cockpit)
		for (int k = 0; k < effect->copy_count; ++k)
			if (effect->copies[k].motion == XWA_EFFECT_MOTION_SOURCE)
				effect->copies[k].motion = XWA_EFFECT_MOTION_OBJECT;
	/* the effect's lifetime_ms ends it sooner than its source does */
	const uint32_t lifetime = XwaEffects_LifetimeTicks(&record, id);
	effect->anchor_end_tick = lifetime ? record.start_tick + lifetime : 0;
	effect->seen_frame = g.frame;
}

/* Starts the effects of the events since the last snapshot: the explosions that the game couldn't place,
   which have no object and play once, where they would have been, and the events without an explosion. */
static void lx_start_unplaced_effects(const XwaSnapshot* snap) {
	if (g.unplaced_snapshot_tick && snap->tick_index == g.unplaced_snapshot_tick)
		return;
	g.unplaced_snapshot_tick = snap->tick_index;
	for (uint32_t i = 0; i < snap->effect_event_count; ++i) {
		const XwaExplosionEvent* event = &snap->effect_events[i];
		if (!XwaEffectCause_HasExplosion(event->record.cause)) {
			lx_start_event(event);
			continue;
		}
		const uint32_t id = XwaEffectHash_WorldPoint(event->world_pos);
		XwaExplosionRecord fresh;
		const XwaExplosionRecord* record = lx_current_record(&event->record, id, &fresh);
		if (record->effect == XWA_EFFECT_NONE || record->effect == XWA_EFFECT_HIDDEN || !record->unplaced)
			continue;
		LxEffect* effect = lx_start_effect(record, XWA_EFFECT_RECORD_NO_SLOT, id, event->world_pos, NULL);
		if (effect) {
			effect->seen_frame = g.frame;
			effect->unplaced = 1;
			/* It plays as if its explosion had already ended: its emitters that emit while it's alive only
			   make their burst. */
			for (int k = 0; k < effect->copy_count; ++k) {
				LxCopy* copy = &effect->copies[k];
				if (copy->emitter && !isfinite(copy->emitter->end_s))
					copy->emitter->end_s = copy->end_s = copy->delay_s;
			}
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
		(!effect->anchor_end_tick || (int32_t)(g.effect_tick - effect->anchor_end_tick) < 0) &&
		(!effect->chaff || effect->chaff_seen_frame == g.frame);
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
	record.variant = XwaEffects_PickVariant(effect_index, id, record.start_tick);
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
	effect->anchored = 1;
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
	const uint32_t lifetime = XwaEffects_LifetimeTicks(&record, id);
	effect->anchor_end_tick = lifetime ? record.start_tick + lifetime : 0;
}

/* Returns when the effect number `target` (with a fraction) of a rate entry starts, in seconds after the
   craft started dying. The rate goes linearly from `a` per second at the killing hit to `b` at the end of
   the craft's `total` seconds, and the entry starts counting at `delay`. Returns -1 when that's after the
   craft's end. */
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
	const XwaEffect* effect = XwaEffects_Effect(seq->record.effect);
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
		const XwaEffectDyingEntry* entry = XwaEffects_DyingEntry(effect->first_dying_entry + i);
		if (!entry || !XwaEffects_Effect(entry->effect))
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
				const XwaEffectPick pick =
					XwaEffects_PickDying(f->dying->source_type, f->slot, f->dying_start_tick);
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

/* ---- the chaff state ---- */

/* Starts the effect of each craft of the camera's region that starts dropping chaff, anchored on the craft,
   and keeps the effects of those that still do. An effect whose craft has stopped ends: its emitters stop. */
static void lx_track_chaff(const XwaSnapshot* snap) {
	for (uint32_t n = 0; n < snap->flight_object_count; ++n) {
		const XwaFlightObject* f = &snap->flight_objects[n];
		if (!f->chaff || f->render_region != g.region)
			continue;
		LxEffect* effect = NULL;
		for (int i = 0; i < g.effect_count && !effect; ++i)
			if (g.effects[i].chaff && g.effects[i].record.source_slot == f->slot &&
				g.effects[i].start_tick == f->chaff_start_tick)
				effect = &g.effects[i];
		if (!effect) {
			XwaExplosionRecord record = *f->chaff;
			if (g.stale_snapshot) {
				const XwaEffectPick pick =
					XwaEffects_PickChaff(record.source_type, f->slot, f->chaff_start_tick);
				record.effect = pick.effect;
				record.variant = pick.variant;
				record.scale = pick.scale;
			}
			if (!XwaEffects_Effect(record.effect))
				continue;
			effect = lx_start_effect(&record, XWA_EFFECT_RECORD_NO_SLOT, f->slot, f->world_pos, NULL);
			if (!effect)
				continue;
			effect->anchored = 1;
			effect->tracks_source = 1;
			effect->chaff = 1;
			effect->anchor_motion = XWA_EFFECT_MOTION_SOURCE;
			for (int i = 0; i < 3; ++i)
				effect->anchor_start[i] = (double)f->world_pos[i];
			const uint32_t lifetime = XwaEffects_LifetimeTicks(&record, f->slot);
			effect->anchor_end_tick = lifetime ? record.start_tick + lifetime : 0;
		}
		effect->chaff_seen_frame = g.frame;
	}
}

/* ---- particles ---- */

/* Each particle's values, each drawn from a key of its own */
enum {
	LX_P_LIFETIME = 1,
	LX_P_AGE,
	LX_P_SPEED,
	LX_P_DISTANCE,
	LX_P_DRAG,
	LX_P_INHERIT,
	LX_P_DIRECTION, /* and the next two */
	LX_P_CONE = LX_P_DIRECTION + 3,
	LX_P_JITTER = LX_P_CONE + 3,
	LX_P_SPREAD = LX_P_JITTER + 3,
	LX_P_SIZE_START = LX_P_SPREAD + 3,
	LX_P_SIZE_END,
	LX_P_SIZE_POWER,
	LX_P_OPACITY_START,
	LX_P_OPACITY_END,
	LX_P_COLOR_START, /* one per channel */
	LX_P_COLOR_END = LX_P_COLOR_START + 3,
	LX_P_FIRE_START = LX_P_COLOR_END + 3,
	LX_P_FIRE_END,
	LX_P_ROLL,
	LX_P_ROLL_RATE,
	LX_P_STRETCH,
	LX_P_PLAY,
	LX_P_MIRROR,
	LX_P_TRAIL,
};

static float lx_particle_fraction(uint32_t seed, uint32_t birth, uint32_t key) {
	return XwaEffectHash_Fraction(XwaEffectHash(seed, birth, 0xfffffffdu, 0, key));
}

static float lx_particle_value(uint32_t seed, uint32_t birth, const XwaEffectRange* range, uint32_t key,
							   int log_scale) {
	return XwaEffectRange_Value(
		range, range->high > range->low ? lx_particle_fraction(seed, birth, key) : 0.0f, log_scale);
}

/* Sets `axes` to the cockpit space's axes in the world: the craft's model axes (right, forward, up),
 * normalized. */
static void lx_cockpit_axes(const XwaFlightObject* craft, float axes[3][3]) {
	for (int a = 0; a < 3; ++a) {
		for (int i = 0; i < 3; ++i)
			axes[a][i] = (float)craft->rows[3 * a + i] / 32768.0f;
		lx_normalize(axes[a]);
	}
}

/* Sets `up` to the main camera's up in ring `r`'s axes. The ring's births measure their roll from it, so
   their particles keep their roll in the world. The cockpit ring uses the craft's model axes, so its
   particles keep their roll relative to the cockpit. If the cockpit's craft is missing, `up` is zero and
   those particles turn with the camera. */
static void lx_ring_camera_up(int r, float up[3]) {
	LxRing* ring = &g.rings[r];
	if (ring->camera_up_frame != g.frame) {
		ring->camera_up_frame = g.frame;
		memcpy(ring->camera_up, g.camera_up, sizeof ring->camera_up);
		if (r == LX_RING_COCKPIT) {
			const XwaFlightObject* craft = XwaSnapshot_FlightObjectAtSlot(g.snap, ring->craft_slot);
			memset(ring->camera_up, 0, sizeof ring->camera_up);
			if (craft && craft->has_mobj) {
				float axes[3][3];
				lx_cockpit_axes(craft, axes);
				for (int a = 0; a < 3; ++a)
					ring->camera_up[a] = lx_dot(axes[a], g.camera_up);
			}
		}
	}
	memcpy(up, ring->camera_up, sizeof ring->camera_up);
}

/* An emitter as it emits this frame. */
typedef struct LxEmitFrame {
	uint8_t ring;
	const XwaEffectEmitter* e;
	LxEmitter* state;
	/* the effect's axes now, indexed by XwaEffectAxis, and its record, for the lengths of its trails */
	float axes[4][3];
	const XwaExplosionRecord* record;
	/* its ring's clock at the emitter's time 0 */
	double clock0;
	/* what multiplies its lengths, its particles' opacity and its rates */
	float scale, opacity, rate_share;
	/* its particles carry their trails; a trail's don't */
	uint8_t carries_trails;
} LxEmitFrame;

/* Drops from the heap of emitter `s` the deaths of the particles that are dead at `now`, and returns
   whether one more particle can be born. */
static int lx_deaths_room(LxEmitter* s, double now) {
	while (s->alive > 0 && s->deaths[0] <= now) {
		/* the last one goes to the top, then down to its place */
		const double last = s->deaths[--s->alive];
		int at = 0;
		for (;;) {
			int child = 2 * at + 1;
			if (child >= s->alive)
				break;
			if (child + 1 < s->alive && s->deaths[child + 1] < s->deaths[child])
				++child;
			if (s->deaths[child] >= last)
				break;
			s->deaths[at] = s->deaths[child];
			at = child;
		}
		if (s->alive > 0)
			s->deaths[at] = last;
	}
	return s->alive < s->max_alive;
}

static void lx_deaths_push(LxEmitter* s, double death) {
	if (s->alive == s->death_capacity) {
		const int capacity = s->death_capacity ? s->death_capacity * 2 : 64;
		double* grown = realloc(s->deaths, sizeof *grown * (size_t)capacity);
		if (!grown)
			return;
		s->deaths = grown, s->death_capacity = capacity;
	}
	int at = s->alive++;
	while (at > 0 && s->deaths[(at - 1) / 2] > death) {
		s->deaths[at] = s->deaths[(at - 1) / 2];
		at = (at - 1) / 2;
	}
	s->deaths[at] = death;
}

/* Converts `v` from the effect's axes (x right, y up, z forward) to the world, with `axes` the effect's. */
static void lx_axes_to_world(const float axes[4][3], const float v[3], float out[3]) {
	for (int i = 0; i < 3; ++i)
		out[i] = axes[XWA_EFFECT_AXIS_RIGHT][i] * v[0] + axes[XWA_EFFECT_AXIS_UP][i] * v[1] +
				 axes[XWA_EFFECT_AXIS_FORWARD][i] * v[2];
}

/* Gets the direction that particle `birth` leaves in, in the world, unit length. For particle `index` of
   the `count` of an even burst, their directions are as far apart as they can be over the cone. `index` is
   -1 otherwise. */
static void lx_particle_direction(const LxEmitFrame* f, uint32_t birth, int index, int count, float out[3]) {
	const XwaEffectEmitter* e = f->e;
	const uint32_t seed = f->state->seed;
	float direction[3] = { 0.0f, 0.0f, 0.0f };
	if (e->direction == XWA_EFFECT_EMIT_NORMAL)
		memcpy(direction, f->axes[XWA_EFFECT_AXIS_NORMAL], sizeof direction);
	else if (e->direction == XWA_EFFECT_EMIT_VECTOR)
		lx_axes_to_world(f->axes, e->direction_vector, direction);
	const int random = !(lx_normalize(direction) > 0.0f);
	if (index >= 0 && count > 1 && e->even && !e->cone_pair) {
		/* a spiral over equal areas of the cone, turned the same way for the whole burst */
		const float cone = random ? 180.0f : lx_particle_value(seed, 0, &e->cone_degrees, LX_P_CONE, 0);
		const float cos_max = cosf(fminf(cone, 180.0f) * LX_PI / 180.0f);
		const float z = 1.0f - (1.0f - cos_max) * ((float)index + 0.5f) / (float)count;
		const float ring = sqrtf(fmaxf(0.0f, 1.0f - z * z));
		const float around = (float)index * 2.39996323f + f->state->pattern_angle;
		if (random) {
			const float point[3] = { ring * cosf(around), ring * sinf(around), z };
			lx_rotate_vector(f->state->pattern, point, out);
		} else {
			float u[3], v[3];
			lx_perpendicular_axes(direction, u, v);
			for (int i = 0; i < 3; ++i)
				out[i] = direction[i] * z + (u[i] * cosf(around) + v[i] * sinf(around)) * ring;
		}
		lx_turn_in_cone(out, lx_particle_value(seed, birth, &e->jitter_degrees, LX_P_JITTER, 0),
						lx_particle_fraction(seed, birth, LX_P_JITTER + 1),
						lx_particle_fraction(seed, birth, LX_P_JITTER + 2));
		return;
	}
	if (random) {
		lx_random_direction(lx_particle_fraction(seed, birth, LX_P_DIRECTION),
							lx_particle_fraction(seed, birth, LX_P_DIRECTION + 1), out);
		return;
	}
	if (e->cone_pair) {
		/* up to the first angle up or down, and up to the second sideways, each evenly, as the classic code
		   turns its particles: up is the effect's, or its forward for a direction along up */
		const float a = (2.0f * lx_particle_fraction(seed, birth, LX_P_CONE + 1) - 1.0f) *
						e->cone_pair_degrees[0] * LX_PI / 180.0f;
		const float b = (2.0f * lx_particle_fraction(seed, birth, LX_P_CONE + 2) - 1.0f) *
						e->cone_pair_degrees[1] * LX_PI / 180.0f;
		const float* reference = fabsf(lx_dot(direction, f->axes[XWA_EFFECT_AXIS_UP])) < 0.99f
									 ? f->axes[XWA_EFFECT_AXIS_UP]
									 : f->axes[XWA_EFFECT_AXIS_FORWARD];
		float side[3], up[3];
		lx_cross(direction, reference, side);
		lx_normalize(side);
		lx_cross(side, direction, up);
		for (int i = 0; i < 3; ++i)
			out[i] = direction[i] * cosf(a) * cosf(b) + up[i] * sinf(a) * cosf(b) + side[i] * sinf(b);
		return;
	}
	memcpy(out, direction, sizeof direction);
	lx_turn_in_cone(out, lx_particle_value(seed, birth, &e->cone_degrees, LX_P_CONE, 0),
					lx_particle_fraction(seed, birth, LX_P_CONE + 1),
					lx_particle_fraction(seed, birth, LX_P_CONE + 2));
}

/* Starts the trail of a particle that was just born. */
static void lx_start_carrier(const LxEmitFrame* f, uint32_t birth, double born, const double start[3],
							 const float velocity[3], const float acceleration[3], float drag,
							 float lifetime) {
	if (g.carrier_count >= LX_MAX_CARRIERS) {
		++g.carriers_dropped;
		return;
	}
	if (!(g.carrier_count % 256)) {
		LxCarrier* grown = realloc(g.carriers, sizeof *grown * (size_t)(g.carrier_count + 256));
		if (!grown)
			return;
		g.carriers = grown;
	}
	LxCarrier* c = &g.carriers[g.carrier_count++];
	memset(c, 0, sizeof *c);
	c->ring = f->ring;
	c->born = born;
	memcpy(c->start, start, sizeof c->start);
	memcpy(c->velocity, velocity, sizeof c->velocity);
	memcpy(c->acceleration, acceleration, sizeof c->acceleration);
	c->drag = drag, c->lifetime = lifetime;
	memcpy(c->axes, f->axes, sizeof c->axes);
	c->scale = f->scale, c->opacity = f->opacity;
	lx_init_emitter(&c->trail, f->e->trail, XwaEffectHash(f->state->seed, birth, 0xfffffffcu, 0, LX_P_TRAIL),
					0.0f, lifetime, f->record);
	/* it starts where its particle is born */
	c->trail.has_last = 1;
	memcpy(c->trail.last_world, start, sizeof c->trail.last_world);
	memcpy(c->trail.velocity, velocity, sizeof c->trail.velocity);
}

/* Makes one particle of emitter `f`, at `t` seconds of its time, at `world`, while the emitter moves at
   `emitter_velocity`: particle `index` of the `count` of a burst, or -1. Its record goes to the frame's
   births of its ring, unless its emitter draws nothing; its trail, if it has one, starts with it. */
static void lx_birth(const LxEmitFrame* f, float t, const double world[3], const float emitter_velocity[3],
					 int index, int count) {
	LxEmitter* s = f->state;
	const XwaEffectEmitter* e = f->e;
	LxRing* ring = &g.rings[f->ring];
	const uint32_t birth = s->born++, seed = s->seed;
	const double clock = f->clock0 + (double)t;
	if (!lx_deaths_room(s, clock))
		return;
	const float lifetime =
		fmaxf(0.001f * lx_particle_value(seed, birth, &e->lifetime_ms, LX_P_LIFETIME, 1), 0.001f);
	const float age =
		fminf(0.001f * lx_particle_value(seed, birth, &e->birth_age_ms, LX_P_AGE, 0), 0.999f * lifetime);
	lx_deaths_push(s, clock - (double)age + (double)lifetime);
	++g.frame_births;
	float direction[3];
	lx_particle_direction(f, birth, index, count, direction);
	const float units = AERON_OPT_UNITS_PER_METER;
	const float speed = lx_particle_value(seed, birth, &e->speed_m_per_s, LX_P_SPEED, 1) * units;
	const float distance =
		lx_particle_value(seed, birth, &e->birth_distance_m, LX_P_DISTANCE, 1) * units * f->scale;
	const float drag = lx_particle_value(seed, birth, &e->drag_per_s, LX_P_DRAG, 0);
	const float inherit =
		fminf(fmaxf(lx_particle_value(seed, birth, &e->inherit_velocity, LX_P_INHERIT, 0), 0.0f), 1.0f);
	float velocity[3], acceleration[3], offset[3], point[3] = { 0.0f, 0.0f, 0.0f };
	lx_axes_to_world(f->axes, e->acceleration_m_per_s2, acceleration);
	lx_axes_to_world(f->axes, e->offset_m, offset);
	for (int i = 0; i < 3; ++i) {
		acceleration[i] *= units;
		offset[i] *= units * f->scale;
		velocity[i] = direction[i] * speed + inherit * emitter_velocity[i];
	}
	/* a point in its spread */
	if (e->spread == XWA_EFFECT_SPREAD_SPHERE) {
		float on_sphere[3];
		lx_random_direction(lx_particle_fraction(seed, birth, LX_P_SPREAD),
							lx_particle_fraction(seed, birth, LX_P_SPREAD + 1), on_sphere);
		const float radius = s->spread_length * cbrtf(lx_particle_fraction(seed, birth, LX_P_SPREAD + 2));
		for (int i = 0; i < 3; ++i)
			point[i] = on_sphere[i] * radius;
	} else if (e->spread == XWA_EFFECT_SPREAD_DISC) {
		float u[3], v[3];
		lx_perpendicular_axes(f->axes[e->spread_axis], u, v);
		const float angle = 2.0f * LX_PI * lx_particle_fraction(seed, birth, LX_P_SPREAD);
		const float radius = s->spread_length * sqrtf(lx_particle_fraction(seed, birth, LX_P_SPREAD + 1));
		for (int i = 0; i < 3; ++i)
			point[i] = (u[i] * cosf(angle) + v[i] * sinf(angle)) * radius;
	}
	double start[3];
	for (int i = 0; i < 3; ++i)
		start[i] = world[i] + (double)(offset[i] + point[i] + direction[i] * distance);
	/* born `age` ago, so that it's at the emitter now */
	if (age > 0.0f) {
		const double zero[3] = { 0.0, 0.0, 0.0 };
		double moved[3];
		lx_thrown_position(zero, velocity, drag, acceleration, age, moved);
		for (int i = 0; i < 3; ++i)
			start[i] -= moved[i];
	}
	const double born = clock - (double)age;
	if (f->carries_trails && e->trail >= 0)
		lx_start_carrier(f, birth, born, start, velocity, acceleration, drag, lifetime);
	const int look = s->emitter >= 0 && s->emitter < g.emitter_count
						 ? g.emitter_look[s->emitter * XWA_EFFECT_LOOK_CHOICES + s->look_choice]
						 : -1;
	if (look < 0 || !ring->ring || !ring->births)
		return;
	if (ring->birth_count >= LX_MAX_FRAME_BIRTHS) {
		++ring->dropped;
		return;
	}
	AeronParticleBirth* b = &ring->births[ring->birth_count++];
	memset(b, 0, sizeof *b);
	b->time = born;
	b->look = look;
	for (int i = 0; i < 3; ++i) {
		b->position[i] = (float)(start[i] - ring->origin[i]);
		b->velocity[i] = velocity[i];
		b->acceleration[i] = acceleration[i];
	}
	b->drag = drag;
	b->lifetime = lifetime;
	/* An emitter's sizes are the largest box of what its look shows, and a birth's are the picture's width.
	   The widths are half floats on the GPU. */
	const float size_start = lx_particle_value(seed, birth, &e->size_start_m, LX_P_SIZE_START, 1);
	const float size_end =
		e->size_same ? size_start : lx_particle_value(seed, birth, &e->size_end_m, LX_P_SIZE_END, 1);
	const float width_per_m = units * f->scale * g.look_picture_per_box[look];
	b->size_start = fminf(fmaxf(size_start * width_per_m, 1e-3f), 65000.0f);
	b->size_end = fminf(fmaxf(size_end * width_per_m, 1e-3f), 65000.0f);
	b->size_power = fmaxf(lx_particle_value(seed, birth, &e->size_power, LX_P_SIZE_POWER, 0), 1e-3f);
	const float opacity_start = lx_particle_value(seed, birth, &e->opacity_start, LX_P_OPACITY_START, 0);
	b->opacity_start = opacity_start * f->opacity;
	b->opacity_end =
		(e->opacity_same ? opacity_start
						 : lx_particle_value(seed, birth, &e->opacity_end, LX_P_OPACITY_END, 0)) *
		f->opacity;
	for (int c = 0; c < 3; ++c) {
		b->color_start[c] =
			lx_particle_value(seed, birth, &e->color_start[c], LX_P_COLOR_START + (uint32_t)c, 0);
		b->color_end[c] =
			e->color_same ? b->color_start[c]
						  : lx_particle_value(seed, birth, &e->color_end[c], LX_P_COLOR_END + (uint32_t)c, 0);
	}
	b->fire_start = lx_particle_value(seed, birth, &e->fire_start, LX_P_FIRE_START, 0);
	b->fire_end =
		e->fire_same ? b->fire_start : lx_particle_value(seed, birth, &e->fire_end, LX_P_FIRE_END, 0);
	b->roll = e->random_roll
				  ? 2.0f * LX_PI * lx_particle_fraction(seed, birth, LX_P_ROLL)
				  : lx_particle_value(seed, birth, &e->roll_degrees, LX_P_ROLL, 0) * LX_PI / 180.0f;
	b->roll_rate = lx_particle_value(seed, birth, &e->roll_rate_degrees, LX_P_ROLL_RATE, 0) * LX_PI / 180.0f;
	lx_ring_camera_up(f->ring, b->up);
	b->stretch = 0.001f * lx_particle_value(seed, birth, &e->stretch_ms, LX_P_STRETCH, 0);
	/* how its look plays: a share of it over its life, once with 1, or at a speed or a rate of its own. A
	   flipbook with times plays at a speed, an image group at a rate; a choice of a flat flipbook look that
	   doesn't fit `play` plays once over the particle's life (Effects_ReadEmitterKeys). */
	const int flipbook = g.emitter_flipbook[s->emitter * XWA_EFFECT_LOOK_CHOICES + s->look_choice];
	const float seconds = AeronFlipbookPool_Duration(g.pool, flipbook);
	const int fits =
		e->play == XWA_EFFECT_PLAY_LIFE || (e->play == XWA_EFFECT_PLAY_SPEED) == (seconds > 0.0f);
	if (!fits) {
		b->flipbook_speed =
			(seconds > 0.0f ? seconds : (float)AeronFlipbookPool_FrameCount(g.pool, flipbook)) / lifetime;
	} else if (e->play == XWA_EFFECT_PLAY_LIFE) {
		const float length = seconds > 0.0f ? seconds : (float)AeronFlipbookPool_FrameCount(g.pool, flipbook);
		b->flipbook_speed = length * lx_particle_value(seed, birth, &e->play_rate, LX_P_PLAY, 0) / lifetime;
	} else {
		b->flipbook_speed = lx_particle_value(seed, birth, &e->play_rate, LX_P_PLAY, 0);
	}
	b->mirror =
		e->mirror == XWA_EFFECT_MIRROR_RANDOM && lx_particle_fraction(seed, birth, LX_P_MIRROR) < 0.5f;
}

/* Makes the births of emitter `f`, which moved from `p0` at its time `t0` to `p1` at `t1`: its burst when it
   starts, at `start_s`, then those of its rates while it emits. They're spread along its path, each at its
   own time and place, so a trail has no gaps at any frame rate. */
static void lx_emit(const LxEmitFrame* f, float start_s, float t0, const double p0[3], float t1,
					const double p1[3]) {
	LxEmitter* s = f->state;
	const float span = t1 - t0;
	if (span > 1e-6f)
		for (int i = 0; i < 3; ++i)
			s->velocity[i] = (float)((p1[i] - p0[i]) / (double)span);
	const float* velocity = s->velocity;
	int emitted = 0;
	if (!s->burst_done && t1 >= start_s) {
		s->burst_done = 1;
		const float along = span > 1e-6f ? fminf(fmaxf((start_s - t0) / span, 0.0f), 1.0f) : 1.0f;
		double at[3];
		for (int i = 0; i < 3; ++i)
			at[i] = p0[i] + (p1[i] - p0[i]) * (double)along;
		const int burst = s->burst < (int)LX_MAX_FRAME_BIRTHS ? s->burst : (int)LX_MAX_FRAME_BIRTHS;
		for (int k = 0; k < burst; ++k)
			lx_birth(f, fmaxf(start_s, t0), at, velocity, k, burst);
		emitted = burst > 0;
	}
	const float a = fmaxf(t0, start_s), b = fminf(t1, s->end_s);
	if (b > a && span > 1e-6f) {
		double moved_m = 0.0;
		if (s->rate_per_m > 0.0f) {
			double d2 = 0.0;
			for (int i = 0; i < 3; ++i)
				d2 += (p1[i] - p0[i]) * (p1[i] - p0[i]);
			moved_m = sqrt(d2) * (double)((b - a) / span) / (double)AERON_OPT_UNITS_PER_METER;
		}
		const float due =
			s->owed + (s->rate_per_s * (b - a) + s->rate_per_m * (float)moved_m) * f->rate_share;
		const uint32_t n = due < (float)LX_MAX_FRAME_BIRTHS ? (uint32_t)due : LX_MAX_FRAME_BIRTHS;
		s->owed = due < (float)LX_MAX_FRAME_BIRTHS ? due - (float)n : 0.0f;
		for (uint32_t k = 0; k < n; ++k) {
			const float at_t = a + (b - a) * (float)(k + 1) / (float)n;
			const double along = (double)((at_t - t0) / span);
			double at[3];
			for (int i = 0; i < 3; ++i)
				at[i] = p0[i] + (p1[i] - p0[i]) * along;
			lx_birth(f, at_t, at, velocity, -1, 0);
		}
		emitted |= n > 0;
	}
	g.frame_emitters += emitted;
}

/* Returns the share of its rates that an emitter at `world` keeps: all of them while its particles are
   born at least LX_FULL_RATE_PX wide on screen, fewer below. */
static float lx_rate_share(const XwaEffectLayersFrame* frame, const XwaEffectEmitter* e,
						   const double world[3], float scale) {
	if (!frame || e->look_kind == XWA_EFFECT_LOOK_NONE)
		return 1.0f;
	float scene_pos[3];
	lx_to_scene(frame, world, scene_pos);
	const float width =
		0.5f * (e->size_start_m.low + e->size_start_m.high) * AERON_OPT_UNITS_PER_METER * scale;
	return fminf(fmaxf(lx_pixels_wide(frame, scene_pos, width) / LX_FULL_RATE_PX, LX_MIN_RATE_SHARE), 1.0f);
}

/* Gets the effect's axes for copy `copy`'s emitter now: those of when the effect started, turned as its
   source has turned since then for `motion: source`. */
static void lx_emitter_axes(const LxEffect* effect, const LxCopy* copy, float axes[4][3]) {
	memcpy(axes, effect->axes, sizeof effect->axes);
	double world[3];
	float now[3][3];
	if (copy->motion != XWA_EFFECT_MOTION_SOURCE || !lx_source_now(effect, world, now))
		return;
	const float start[3][3] = {
		{ effect->axes[XWA_EFFECT_AXIS_RIGHT][0], effect->axes[XWA_EFFECT_AXIS_RIGHT][1],
		  effect->axes[XWA_EFFECT_AXIS_RIGHT][2] },
		{ effect->axes[XWA_EFFECT_AXIS_FORWARD][0], effect->axes[XWA_EFFECT_AXIS_FORWARD][1],
		  effect->axes[XWA_EFFECT_AXIS_FORWARD][2] },
		{ effect->axes[XWA_EFFECT_AXIS_UP][0], effect->axes[XWA_EFFECT_AXIS_UP][1],
		  effect->axes[XWA_EFFECT_AXIS_UP][2] },
	};
	for (int a = 0; a < 4; ++a) {
		float model[3];
		lx_world_to_model(start, effect->axes[a], model);
		lx_model_to_world((const float (*)[3])now, model, axes[a]);
	}
}

/* Makes the births of copy `copy`'s emitter up to `t` seconds after its effect started, into ring `ring`,
   whose clock read `clock0` when the effect started. It stops for good when its explosion ends, unless it
   lingers, and with its source for `motion: source`. */
static void lx_update_emitter(const XwaEffectLayersFrame* frame, LxEffect* effect, LxCopy* copy, float t,
							  uint8_t ring, double clock0) {
	LxEmitter* s = copy->emitter;
	const XwaEffectEmitter* e = s ? XwaEffects_Emitter(s->emitter) : NULL;
	if (!e || s->stopped || t < copy->delay_s)
		return;
	if ((!effect->explosion_exists && !lx_copy_outlives_explosion(effect, copy)) ||
		(copy->motion == XWA_EFFECT_MOTION_SOURCE && effect->source_gone)) {
		/* it makes the births up to when it was last drawn, and no more */
		if (s->burst_done || !s->has_last) {
			s->stopped = 1;
			return;
		}
		s->end_s = fminf(s->end_s, s->last_t);
	}
	double world[3];
	lx_copy_position(effect, copy, t, world);
	if (!s->has_last || t - s->last_t > LX_MAX_CATCH_UP_S) {
		/* first drawn, or a long frame: it emits from where it is, for at most LX_MAX_CATCH_UP_S */
		s->last_t = s->has_last ? t - LX_MAX_CATCH_UP_S : fmaxf(copy->delay_s, t - LX_MAX_CATCH_UP_S);
		memcpy(s->last_world, world, sizeof s->last_world);
		memcpy(s->velocity, effect->velocity, sizeof s->velocity);
		s->has_last = 1;
	}
	if (t <= s->last_t && s->burst_done)
		return;
	LxEmitFrame f;
	memset(&f, 0, sizeof f);
	f.ring = ring;
	f.e = e;
	f.state = s;
	lx_emitter_axes(effect, copy, f.axes);
	f.record = &effect->record;
	f.clock0 = clock0;
	f.scale = XwaEffects_Scale(&effect->record);
	f.opacity = lx_copy_opacity(copy, t);
	/* the cockpit's particles are right in front of the eye */
	f.rate_share = effect->cockpit ? 1.0f : lx_rate_share(frame, e, world, f.scale);
	f.carries_trails = 1;
	lx_emit(&f, copy->delay_s, s->last_t, s->last_world, t, world);
	s->last_t = t;
	memcpy(s->last_world, world, sizeof s->last_world);
}

/* Moves the particles that carry a trail, with the closed form of their motion, and makes their trails'
   births. A carrier ends when its trail stops: at its particle's death, or at its trail's emit_ms. When
   `ring` is 0 or more, only that ring's carriers move, as a seek of the preview needs. */
static void lx_update_carriers(const XwaEffectLayersFrame* frame, int ring) {
	int kept = 0;
	for (int i = 0; i < g.carrier_count; ++i) {
		LxCarrier* c = &g.carriers[i];
		if (ring >= 0 && c->ring != ring) {
			g.carriers[kept++] = *c;
			continue;
		}
		const XwaEffectEmitter* e = XwaEffects_Emitter(c->trail.emitter);
		const float age = (float)(g.rings[c->ring].now - c->born);
		if (e && age > c->trail.last_t) {
			if (age - c->trail.last_t > LX_MAX_CATCH_UP_S) {
				c->trail.last_t = age - LX_MAX_CATCH_UP_S;
				lx_thrown_position(c->start, c->velocity, c->drag, c->acceleration, c->trail.last_t,
								   c->trail.last_world);
			}
			double world[3];
			lx_thrown_position(c->start, c->velocity, c->drag, c->acceleration, fminf(age, c->trail.end_s),
							   world);
			LxEmitFrame f;
			memset(&f, 0, sizeof f);
			f.ring = c->ring;
			f.e = e;
			f.state = &c->trail;
			memcpy(f.axes, c->axes, sizeof f.axes);
			f.clock0 = c->born;
			f.scale = c->scale;
			f.opacity = c->opacity;
			f.rate_share = lx_rate_share(frame, e, world, c->scale);
			lx_emit(&f, 0.0f, c->trail.last_t, c->trail.last_world, age, world);
			c->trail.last_t = age;
			memcpy(c->trail.last_world, world, sizeof world);
		}
		if (!e || age >= c->trail.end_s) {
			lx_free_emitter(&c->trail);
			continue;
		}
		g.carriers[kept++] = *c;
	}
	g.carrier_count = kept;
}

/* Starts ring `r`'s frame at `now` on its clock. An empty ring moves its origin to the camera, so that its
   particles' places, relative to it, stay precise. */
static void lx_ring_begin(int r, double now) {
	LxRing* ring = &g.rings[r];
	ring->prev = ring->now;
	ring->now = now;
	ring->birth_count = 0;
	ring->has_desc = 0;
	if (r != LX_RING_COCKPIT && ring->ring && AeronParticleRing_Count(ring->ring, now) == 0)
		memcpy(ring->origin, g.camera_world, sizeof ring->origin);
}

/* Adds to ring `r` the births made since this was last called. */
static void lx_ring_add_births(int r) {
	LxRing* ring = &g.rings[r];
	if (ring->ring && ring->birth_count > 0 &&
		!AeronParticleRing_Add(ring->ring, ring->births, ring->birth_count)) {
		static int told;
		if (!told++)
			Aeron_LogWarn(LX_LOG, "effects: the particles' ring refused a frame's births");
	}
	ring->birth_count = 0;
}

/* Adds ring `r`'s births of the frame, and sets up its draw while it has particles. */
static void lx_ring_end(int r, const XwaEffectLayersFrame* frame) {
	LxRing* ring = &g.rings[r];
	if (!ring->ring)
		return;
	lx_ring_add_births(r);
	if (AeronParticleRing_Count(ring->ring, ring->now) == 0)
		return;
	ring->desc = (AeronSceneParticlesDesc) { .ring = ring->ring, .time = ring->now, .prev_time = ring->prev };
	if (r == LX_RING_COCKPIT) {
		/* the cockpit's space: the craft's model axes, around its origin, where the craft is now */
		const XwaFlightObject* craft = XwaSnapshot_FlightObjectAtSlot(g.snap, ring->craft_slot);
		if (!craft || !craft->has_mobj) {
			ring->has_craft_before = 0;
			return;
		}
		double world[3];
		float axes[3][3];
		for (int i = 0; i < 3; ++i)
			world[i] = (double)craft->world_pos[i];
		lx_cockpit_axes(craft, axes);
		if (!ring->has_craft_before) {
			memcpy(ring->craft_before, world, sizeof world);
			memcpy(ring->craft_axes_before, axes, sizeof axes);
		}
		ring->desc.moves = 1;
		for (int i = 0; i < 3; ++i) {
			ring->desc.origin[i] = (float)(world[i] - (double)frame->origin_world[i]);
			ring->desc.prev_origin[i] = (float)(ring->craft_before[i] - (double)frame->origin_world[i]);
			for (int a = 0; a < 3; ++a) {
				ring->desc.axes[a][i] = axes[a][i];
				ring->desc.prev_axes[a][i] = ring->craft_axes_before[a][i];
			}
		}
		memcpy(ring->craft_before, world, sizeof world);
		memcpy(ring->craft_axes_before, axes, sizeof axes);
		ring->has_craft_before = 1;
		ring->has_desc = 1;
		return;
	}
	for (int i = 0; i < 3; ++i)
		ring->desc.origin[i] = (float)(ring->origin[i] - (double)frame->origin_world[i]);
	ring->has_desc = 1;
}

/* ---- the debug window's preview ---- */

/* Picks a point evenly over the surface of the model of object type `object_type`, from `seed`, in the
   model's OPT axes and game units, as a record's point, with the surface's normal there, unit length.
   Returns 0 while the flight view hasn't loaded the model. */
static int lx_hull_point(uint16_t object_type, uint32_t seed, float out[3], float normal[3]) {
	const char* name = XwaSnapshotExport_ModelName(object_type);
	const AeronSceneMesh* mesh = name ? XwaRemasterShip_MeshForName(name) : NULL;
	uint32_t triangles = 0;
	const float* totals = mesh ? lx_triangle_area_totals(mesh, &triangles) : NULL;
	if (!totals)
		return 0;
	float f[3];
	for (uint32_t i = 0; i < 3; ++i)
		f[i] = XwaEffectHash_Fraction(XwaEffectHash(seed, 0, 0xffffffffu, i, XWA_EFFECT_KEY_VERTEX));
	lx_triangle_point(mesh, lx_pick_triangle(totals, triangles, f[0]), f[1], f[2], out, normal);
	if (!(lx_normalize(normal) > 0.0f))
		normal[0] = 0.0f, normal[1] = 0.0f, normal[2] = 1.0f;
	return 1;
}

/* Gets the axes of an object of the snapshot (right, forward and up), from its rows. */
static void lx_object_axes(const XwaFlightObject* f, float axes[3][3]) {
	for (int a = 0; a < 3; ++a) {
		for (int i = 0; i < 3; ++i)
			axes[a][i] = (float)f->rows[3 * a + i] / 32768.0f;
		lx_normalize(axes[a]);
	}
}

/* Returns the length of the moving preview's path in game units, and gets its unit direction. */
static double lx_preview_path(const LxPreview* p, float direction[3]) {
	double d[3], length = 0.0;
	for (int i = 0; i < 3; ++i) {
		d[i] = p->settings.path_end[i] - p->settings.path_start[i];
		length += d[i] * d[i];
	}
	length = sqrt(length);
	for (int i = 0; i < 3; ++i)
		direction[i] = length > 0.0 ? (float)(d[i] / length) : (i == 1 ? 1.0f : 0.0f);
	return length;
}

/* Puts the moving preview where it is at its time: on its way, at its speed, and its source with it for
   `motion: source`. */
static void lx_preview_move(LxPreview* p) {
	LxEffect* effect = &p->effect;
	float direction[3];
	const double length = lx_preview_path(p, direction);
	const float speed = p->settings.speed_mps * AERON_OPT_UNITS_PER_METER;
	const double along = fmin((double)(p->t * speed), length);
	for (int i = 0; i < 3; ++i) {
		effect->explosion_world[i] = p->settings.path_start[i] + (double)direction[i] * along;
		effect->velocity[i] = direction[i] * speed;
	}
	if (!effect->tracks_source)
		return;
	effect->source_known = 1;
	effect->source_gone = 0;
	effect->source_seen_tick = g.effect_tick;
	memcpy(effect->source_world, effect->explosion_world, sizeof effect->source_world);
	memcpy(effect->source_velocity, effect->velocity, sizeof effect->source_velocity);
	memcpy(effect->source_axes[0], effect->axes[XWA_EFFECT_AXIS_RIGHT], sizeof effect->source_axes[0]);
	memcpy(effect->source_axes[1], effect->axes[XWA_EFFECT_AXIS_FORWARD], sizeof effect->source_axes[1]);
	memcpy(effect->source_axes[2], effect->axes[XWA_EFFECT_AXIS_UP], sizeof effect->source_axes[2]);
}

/* Returns when the last copy of the effect that doesn't loop ends, in seconds since the effect started, or
   INFINITY when every copy loops. */
static float lx_last_copy_end(const LxEffect* effect) {
	float end = -1.0f;
	for (int k = 0; k < effect->copy_count; ++k)
		if (isfinite(effect->copies[k].end_s))
			end = fmaxf(end, effect->copies[k].end_s);
	return end >= 0.0f ? end : INFINITY;
}

/* Starts the preview from its beginning, with the effect named p->name. It stops when there's no such effect
   anymore, or when the craft it's on isn't there. */
static void lx_preview_start(LxPreview* p) {
	p->restart = 0;
	lx_free_copies(&p->effect);
	memset(&p->effect, 0, sizeof p->effect);
	p->t = 0.0f;
	/* the particles of the run before go: the preview's ring keeps its clock, which never goes back */
	lx_drop_carriers(LX_RING_PREVIEW);
	AeronParticleRing_Clear(g.rings[LX_RING_PREVIEW].ring);
	g.rings[LX_RING_PREVIEW].birth_count = 0;
	const int index = XwaEffects_Find(p->name);
	const XwaEffect* definition = XwaEffects_Effect(index);
	if (!definition || definition->variant_count < 1) {
		p->showing = 0;
		return;
	}
	const int last = definition->variant_count - 1;
	const XwaEffectPreview* settings = &p->settings;
	XwaExplosionRecord record;
	memset(&record, 0, sizeof record);
	record.source_slot = XWA_EFFECT_RECORD_NO_SLOT;
	record.component = XWA_EFFECT_RECORD_NO_MESH;
	record.source_length = (int32_t)lroundf(settings->source_m * AERON_OPT_UNITS_PER_METER);
	record.effect = (uint16_t)index;
	record.variant = (uint16_t)(settings->variant < 0      ? 0
								: settings->variant > last ? last
														   : settings->variant);
	record.scale = 1.0f;
	p->hull_missing = 0;
	XwaFlightObject mover;
	const XwaFlightObject* f = NULL;
	if (settings->has_source) {
		/* on a craft: its source, read once, as a hit's record has it */
		const XwaFlightObject* craft =
			g.snap ? XwaSnapshot_FlightObjectAtSlot(g.snap, settings->source.source_slot) : NULL;
		if (!craft || !craft->has_mobj || craft->object_type != settings->source.source_type ||
			craft->render_region != g.region) {
			p->showing = 0;
			return;
		}
		record.source_slot = settings->source.source_slot;
		record.source_type = settings->source.source_type;
		record.source_length = settings->source.source_length;
		memcpy(record.source_rows, settings->source.source_rows, sizeof record.source_rows);
		record.scale = settings->source.scale;
		for (int i = 0; i < 3; ++i)
			p->world[i] = (double)craft->world_pos[i];
		float local[3], normal[3];
		if (settings->on_hull && lx_hull_point(craft->object_type, settings->hull_seed, local, normal)) {
			memcpy(record.local_position, local, sizeof local);
			memcpy(record.normal, normal, sizeof normal);
			record.flags |= XWA_EXPLOSION_RECORD_HAS_POINT | XWA_EXPLOSION_RECORD_HAS_NORMAL;
			float axes[3][3], moved[3];
			lx_object_axes(craft, axes);
			lx_model_to_world((const float (*)[3])axes, local, moved);
			for (int i = 0; i < 3; ++i)
				p->world[i] += (double)moved[i];
		} else {
			p->hull_missing = (uint8_t)(settings->on_hull != 0);
		}
	} else if (settings->moving) {
		/* a made-up object, which gives the effect its axes: it faces the way it moves */
		float forward[3], up[3], right[3];
		lx_preview_path(p, forward);
		memcpy(up, settings->path_up, sizeof up);
		const float along = lx_dot(up, forward);
		for (int i = 0; i < 3; ++i)
			up[i] -= forward[i] * along;
		if (!(lx_normalize(up) > 0.0f))
			lx_perpendicular_axes(forward, up, right);
		/* the game's axes: up is right x forward */
		lx_cross(forward, up, right);
		memset(&mover, 0, sizeof mover);
		mover.has_mobj = 1;
		for (int i = 0; i < 3; ++i) {
			mover.rows[i] = (int16_t)lroundf(right[i] * 32767.0f);
			mover.rows[3 + i] = (int16_t)lroundf(forward[i] * 32767.0f);
			mover.rows[6 + i] = (int16_t)lroundf(up[i] * 32767.0f);
		}
		f = &mover;
		memcpy(p->world, settings->path_start, sizeof p->world);
	}
	lx_setup_effect(&p->effect, &record, XWA_EFFECT_RECORD_NO_SLOT, p->seed, p->world, f, 1, 1);
	if (settings->has_source)
		lx_track_source(&p->effect);
	if (settings->moving)
		lx_preview_move(p);
	/* The game keeps the explosion for its lifetime. Without one, it keeps it until the last copy that
	   doesn't loop ends. That end must count the muted layers too, or muting the longest layer would make the
	   other layers stop sooner. An effect made outside the preview has no muted layers, so one is made to
	   find it. */
	const float lifetime_s =
		(float)((double)XwaEffects_LifetimeTicksChoosing(&record, p->seed, lx_chosen_variant, NULL) *
				XWA_SNAP_GAME_TICK_SECONDS);
	if (lifetime_s > 0.0f) {
		p->explosion_end_s = lifetime_s;
	} else if (p->muted_count > 0) {
		LxEffect all;
		lx_setup_effect(&all, &record, XWA_EFFECT_RECORD_NO_SLOT, p->seed, p->world, f, 1, 1);
		p->explosion_end_s = lx_last_copy_end(&all);
		lx_free_copies(&all);
	} else {
		p->explosion_end_s = lx_last_copy_end(&p->effect);
	}
	p->showing = 1;
}

/* Returns whether the game would still keep the preview's explosion. */
static int lx_preview_explosion_exists(const LxPreview* p) { return p->t < p->explosion_end_s; }

/* Moves the preview to `target` seconds on its clock. Going back starts the preview again from 0. Then the
   preview steps forward to `target`, by LX_SEEK_STEP_S at most. Most of what it shows depends only on its
   time. Only emitters and ribbons build up from frame to frame, so each step makes their births and points,
   and moves the particles that carry a trail. Particles move in closed form from their birth, so the ring
   only needs the births. Adding them step by step keeps them in birth order, as when playing, so the ring
   drops dead particles in the same way. */
static void lx_preview_seek(const XwaEffectLayersFrame* frame, LxPreview* p, float target) {
	target = fmaxf(target, 0.0f);
	if (target < p->t) {
		lx_preview_start(p);
		if (!p->showing)
			return;
	}
	LxEffect* effect = &p->effect;
	LxRing* ring = &g.rings[LX_RING_PREVIEW];
	/* the ring's clock when the preview started */
	const double clock0 = p->clock - (double)p->t;
	const float from = p->t;
	const int steps = (int)ceilf((target - from) / LX_SEEK_STEP_S);
	for (int i = 1; i <= steps; ++i) {
		p->t = i == steps ? target : from + (target - from) * (float)i / (float)steps;
		p->clock = clock0 + (double)p->t;
		ring->now = p->clock;
		effect->explosion_exists = (uint8_t)lx_preview_explosion_exists(p);
		if (p->settings.moving)
			lx_preview_move(p);
		for (int k = 0; k < effect->copy_count; ++k) {
			lx_update_emitter(frame, effect, &effect->copies[k], p->t, LX_RING_PREVIEW, clock0);
			lx_update_ribbon(effect, &effect->copies[k], p->t);
		}
		lx_update_carriers(frame, LX_RING_PREVIEW);
		lx_ring_add_births(LX_RING_PREVIEW);
	}
	/* no motion blur across the jump */
	ring->prev = ring->now;
}

/* Updates the preview for this frame. It places the preview in front of the main camera when it's spawned or
   the camera changes region, does a waiting seek, and starts the preview again when it has ended, if it
   plays. Then it adds what the preview shows to the frame. */
static void lx_update_preview(const XwaEffectLayersFrame* frame) {
	LxPreview* p = &g.preview;
	const uint64_t now_us = Aeron_NowUs();
	/* at most a tenth of a second per frame, so that a long frame doesn't skip ahead */
	const float elapsed_s = p->last_us ? fminf((float)((double)(now_us - p->last_us) * 1e-6), 0.1f) : 0.0f;
	p->last_us = now_us;
	const float step = elapsed_s * p->speed;
	/* a seek moves the clock itself */
	const int seeking = p->seek;
	p->seek = 0;
	if (!seeking)
		p->clock += (double)step;
	lx_ring_begin(LX_RING_PREVIEW, p->clock);
	if (p->restart && p->showing && !p->requested) {
		p->restart = 0;
		lx_preview_start(p);
	}
	if (p->showing && p->hull_missing) {
		/* the flight view has loaded the craft's model since */
		float local[3], normal[3];
		if (lx_hull_point(p->settings.source.source_type, p->settings.hull_seed, local, normal))
			lx_preview_start(p);
	}
	if (p->requested || (p->showing && p->region != g.region)) {
		/* where it was asked to be, or straight ahead of the camera, as after a change of region */
		const float distance = p->settings.distance_m * AERON_OPT_UNITS_PER_METER;
		for (int i = 0; i < 3; ++i)
			p->world[i] = p->requested && p->settings.has_world
							  ? p->settings.world[i]
							  : g.camera_world[i] + (double)(frame->camera_forward[i] * distance);
		p->requested = 0;
		p->region = g.region;
		lx_preview_start(p);
	}
	if (!p->showing)
		return;
	LxEffect* effect = &p->effect;
	if (seeking) {
		lx_preview_seek(frame, p, p->seek_t + step);
		if (!p->showing)
			return;
	} else {
		p->t += step;
		g.preview_step_s = step;
	}
	effect->explosion_exists = (uint8_t)lx_preview_explosion_exists(p);
	float direction[3];
	/* a moving preview also starts again at the end of its way */
	const int at_end =
		p->settings.moving &&
		(double)(p->t * p->settings.speed_mps * AERON_OPT_UNITS_PER_METER) > lx_preview_path(p, direction);
	/* a paused preview stays where it is, even after its end */
	if (p->speed > 0.0f && (at_end || (effect->copy_count > 0 && !lx_effect_still_playing(effect, p->t)))) {
		if (p->new_seed)
			++p->seed;
		lx_preview_start(p);
		if (!p->showing)
			return;
		effect->explosion_exists = (uint8_t)lx_preview_explosion_exists(p);
	}
	if (p->settings.moving)
		lx_preview_move(p);
	for (int k = 0; k < effect->copy_count; ++k) {
		lx_add_copy_item(frame, effect, &effect->copies[k], k, p->t, 0);
		lx_add_copy_flare(frame, effect, &effect->copies[k], p->t);
		lx_update_emitter(frame, effect, &effect->copies[k], p->t, LX_RING_PREVIEW, p->clock - (double)p->t);
		lx_add_emitter_light(frame, effect, &effect->copies[k], p->t);
		lx_update_ribbon(effect, &effect->copies[k], p->t);
		lx_add_ribbon(frame, effect, &effect->copies[k], p->t);
	}
	lx_add_effect_light(frame, effect, p->t);
}

void XwaEffectLayers_SpawnPreview(const XwaEffectPreview* preview) {
	const XwaEffect* effect = preview ? XwaEffects_Effect(preview->effect) : NULL;
	if (!effect)
		return;
	g.preview.settings = *preview;
	snprintf(g.preview.name, sizeof g.preview.name, "%s", effect->name);
	g.preview.new_seed = preview->new_seed != 0;
	g.preview.speed = fmaxf(preview->speed, 0.0f);
	g.preview.requested = 1;
	g.preview.seek = 0;
}

void XwaEffectLayers_StopPreview(void) {
	lx_free_copies(&g.preview.effect);
	memset(&g.preview.effect, 0, sizeof g.preview.effect);
	g.preview.requested = 0;
	g.preview.showing = 0;
	g.preview.seek = 0;
}

/* Makes the preview start again on its next update, then seek back to its current time, unless another seek
   is already waiting. */
static void lx_preview_restart_at_its_time(void) {
	if (!g.preview.showing)
		return;
	g.preview.restart = 1;
	if (!g.preview.seek) {
		g.preview.seek = 1;
		g.preview.seek_t = g.preview.t;
	}
}

void XwaEffectLayers_SeekPreview(float t) {
	g.preview.seek = 1;
	g.preview.seek_t = fmaxf(t, 0.0f);
}

void XwaEffectLayers_SetPreviewMuted(const struct AeronConfigNode* const* layers, int count) {
	LxPreview* p = &g.preview;
	count = !layers || count < 0 ? 0 : count > LX_MAX_MUTED ? LX_MAX_MUTED : count;
	if (count == p->muted_count &&
		(count == 0 || memcmp(p->muted, layers, sizeof *layers * (size_t)count) == 0))
		return;
	if (count > 0)
		memcpy(p->muted, layers, sizeof *layers * (size_t)count);
	p->muted_count = count;
	lx_preview_restart_at_its_time();
}

void XwaEffectLayers_SetPreviewVariants(const struct AeronConfigNode* const* layers, const int* variants,
										int count) {
	LxPreview* p = &g.preview;
	count = !layers || !variants || count < 0 ? 0 : count > LX_MAX_CHOSEN ? LX_MAX_CHOSEN : count;
	if (count == p->chosen_count &&
		(count == 0 || (memcmp(p->chosen_layers, layers, sizeof *layers * (size_t)count) == 0 &&
						memcmp(p->chosen_variants, variants, sizeof *variants * (size_t)count) == 0)))
		return;
	if (count > 0) {
		memcpy(p->chosen_layers, layers, sizeof *layers * (size_t)count);
		memcpy(p->chosen_variants, variants, sizeof *variants * (size_t)count);
	}
	p->chosen_count = count;
	lx_preview_restart_at_its_time();
}

void XwaEffectLayers_SetPreviewNewSeed(int new_seed) { g.preview.new_seed = new_seed != 0; }

void XwaEffectLayers_SetPreviewSpeed(float speed) { g.preview.speed = fmaxf(speed, 0.0f); }

int XwaEffectLayers_PreviewShowing(void) { return g.preview.showing || g.preview.requested; }

void XwaEffectLayers_SetPreviewSeed(uint32_t seed) {
	g.preview.seed = seed;
	/* on the next frame, which reads the snapshot that it shows */
	g.preview.restart = 1;
}

uint32_t XwaEffectLayers_PreviewSeed(void) { return g.preview.seed; }

float XwaEffectLayers_PreviewStep(void) { return g.preview_step_s; }

int XwaEffectLayers_PreviewState(XwaEffectPreviewState* out) {
	LxPreview* p = &g.preview;
	memset(out, 0, sizeof *out);
	if (!p->showing)
		return 0;
	out->t = p->t;
	out->explosion_end_s = p->explosion_end_s;
	out->seed = p->seed;
	memcpy(out->world, p->world, sizeof out->world);
	memcpy(out->axes, p->effect.axes, sizeof out->axes);
	return 1;
}

int XwaEffectLayers_PreviewCopies(XwaEffectPreviewCopy* out, int max) {
	LxPreview* p = &g.preview;
	int count = 0;
	for (int k = 0; p->showing && k < p->effect.copy_count && count < max; ++k) {
		LxCopy* copy = &p->effect.copies[k];
		XwaEffectPreviewCopy* c = &out[count++];
		memset(c, 0, sizeof *c);
		c->layer = copy->layer_index;
		c->kind = copy->kind;
		c->loop = copy->loop;
		c->linger = copy->linger;
		lx_copy_position(&p->effect, copy, p->t, c->world);
		c->size_m = copy->size / AERON_OPT_UNITS_PER_METER;
		c->size_end_m = copy->size_end / AERON_OPT_UNITS_PER_METER;
		c->delay_s = copy->delay_s;
		c->end_s = copy->end_s;
		c->fade_in_s = copy->fade_in_s;
		c->fade_out_s = copy->fade_out_s;
		if (copy->emitter) {
			const XwaEffectEmitter* e = XwaEffects_Emitter(copy->emitter->emitter);
			c->emit_end_s = copy->emitter->end_s;
			c->particle_life_s = e ? e->lifetime_ms.high * 1e-3f : 0.0f;
		}
		if (copy->ribbon)
			c->point_life_s = copy->ribbon->lifetime_s;
	}
	return count;
}

/* ---- the debug window's counts of particles ---- */

void XwaEffectLayers_ParticleCounts(XwaEffectParticleCounts* out) {
	memset(out, 0, sizeof *out);
	for (int r = 0; r < LX_RING_COUNT; ++r) {
		out->alive[r] = g.rings[r].ring ? (int)AeronParticleRing_Count(g.rings[r].ring, g.rings[r].now) : 0;
		out->births_dropped += (int)g.rings[r].dropped;
	}
	out->rings = g.rings[LX_RING_GAME].ring != NULL;
	out->births = (int)g.frame_births;
	out->emitters = g.frame_emitters;
	out->carriers = g.carrier_count;
	out->carriers_dropped = g.carriers_dropped;
}

int XwaEffectLayers_ParticleRingCount(void) {
	int count = 0;
	for (int r = 0; r < LX_RING_COCKPIT; ++r)
		count += g.rings[r].has_desc;
	return count;
}

const AeronSceneParticlesDesc* XwaEffectLayers_ParticleRing(int index) {
	for (int r = 0; r < LX_RING_COCKPIT; ++r)
		if (g.rings[r].has_desc && index-- == 0)
			return &g.rings[r].desc;
	return NULL;
}

int XwaEffectLayers_ParticleRingOrigin(int index, double world[3]) {
	for (int r = 0; r < LX_RING_COCKPIT; ++r)
		if (g.rings[r].has_desc && index-- == 0) {
			memcpy(world, g.rings[r].origin, sizeof g.rings[r].origin);
			return 1;
		}
	return 0;
}

const AeronSceneParticlesDesc* XwaEffectLayers_CockpitRing(void) {
	return g.rings[LX_RING_COCKPIT].has_desc ? &g.rings[LX_RING_COCKPIT].desc : NULL;
}

/* ---- reloading the effect files ---- */

#define LX_RELOAD_LINES 64

/* The log lines of a reload. They're collected so that the debug window can show the last problem, then put
   in the log. */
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

/* Drops everything made from the effects' old tables and loads their assets again: the flipbooks, the rings
   and the volumes. Then the explosions of the snapshot start again with their new effects, at their age. */
static void lx_reload_assets(const XwaEffectLayersFrame* frame) {
	const uint64_t start_us = Aeron_NowUs();
	XwaEffectLayers_Reset();
	lx_free_copies(&g.preview.effect);
	memset(&g.preview.effect, 0, sizeof g.preview.effect);
	lx_release_flipbooks();
	XwaVolumeExplosions_Shutdown();
	g.loaded = 0;
	(void)XwaEffectLayers_Load(frame->assets);
	g.stale_snapshot = 1;
	g.stale_tick = frame->snap->tick_index;
	g.unplaced_snapshot_tick = 0;
	/* The preview's trails use the old tables, so they go. The preview starts again with its new copies, at
	   its current time, so that an edit on every frame, such as a drag, doesn't keep sending it back to its
	   start. */
	lx_drop_carriers(LX_RING_PREVIEW);
	lx_preview_restart_at_its_time();
	Aeron_LogInfo(LX_LOG, "effects: the effects' assets were loaded again in %.0f ms",
				  (double)(Aeron_NowUs() - start_us) * 1e-3);
}

/* Handles a rebuild of the effects (XwaEffectLayers_RequestRebuild). While their assets stay the same, the
   pool, the rings and the volumes are kept: what was made from the old tables is dropped, and the
   explosions of the snapshot start again with their new effects, at their age. Otherwise the assets are
   loaded again. */
static void lx_rebuild(const XwaEffectLayersFrame* frame) {
	if (!g.loaded)
		return;
	if (!lx_assets_unchanged()) {
		lx_reload_assets(frame);
		return;
	}
	/* the copies read their layers from the tables, which have changed */
	XwaEffectLayers_Reset();
	lx_free_copies(&g.preview.effect);
	memset(&g.preview.effect, 0, sizeof g.preview.effect);
	g.stale_snapshot = 1;
	g.stale_tick = frame->snap->tick_index;
	g.unplaced_snapshot_tick = 0;
	/* the first emitter with a look makes the rings */
	lx_make_rings();
	lx_make_looks();
	lx_drop_carriers(LX_RING_PREVIEW);
	lx_preview_restart_at_its_time();
}

void XwaEffectLayers_RequestRebuild(void) { g.rebuild_requested = 1; }

/* Reads the effect files again, between two frames, and loads their flipbooks and volumes. When the mod's
   file can't be read, nothing changes. */
static void lx_reload(const XwaEffectLayersFrame* frame) {
	static LxReloadLog log;
	memset(&log, 0, sizeof log);
	AeronLogSink previous_sink = NULL;
	void* previous_user = NULL;
	Aeron_LogGetThreadSink(&previous_sink, &previous_user);
	Aeron_LogSetThreadSink(lx_collect_line, &log);
	char error[256] = "";
	const int read = XwaEffects_Reload(error, sizeof error);
	if (read) {
		/* the effects being drawn and the flipbooks refer to the old tables by index */
		lx_reload_assets(frame);
	}
	Aeron_LogSetThreadSink(previous_sink, previous_user);
	char category[64];
	for (int i = 0; i < log.count; ++i) {
		const char* text = lx_split_line(log.lines[i], category, sizeof category);
		Aeron_LogMessage(log.levels[i], category[0] ? category : LX_LOG, "%s", text);
	}
	if (!read) {
		Aeron_LogWarn(LX_LOG, "effects: %s Nothing was reloaded.", error);
		g.reload_problems = -1;
		snprintf(g.reload_message, sizeof g.reload_message, "%s", error);
		return;
	}
	g.reload_problems = log.problems;
	snprintf(g.reload_message, sizeof g.reload_message, "%s",
			 lx_split_line(log.last_problem, category, sizeof category));
}

int XwaEffectLayers_CanReload(void) { return !XwaPort_InNetworkSession(); }

void XwaEffectLayers_RequestReload(void) {
	if (XwaEffectLayers_CanReload())
		g.reload_requested = 1;
}

int XwaEffectLayers_ReloadPending(void) { return g.reload_requested; }

int XwaEffectLayers_ReloadProblems(const char** message) {
	if (message)
		*message = g.reload_message;
	return g.reload_problems;
}

void XwaEffectLayers_Update(const XwaEffectLayersFrame* frame) {
	for (int r = 0; r < LX_RING_COUNT; ++r)
		g.rings[r].has_desc = 0;
	g.frame_births = 0;
	g.preview_step_s = 0.0f;
	g.frame_emitters = 0;
	g.item_count = 0;
	g.light_count = 0;
	g.flare_count = 0;
	g.volume_count = 0;
	g.ribbon_count = 0;
	g.ribbon_point_count = 0;
	g.ribbons_hidden = 0;
	g.lingering = 0;
	if (!frame || !frame->snap)
		return;
	if (g.reload_requested) {
		g.reload_requested = 0;
		g.rebuild_requested = 0;
		lx_reload(frame);
	}
	if (g.rebuild_requested) {
		g.rebuild_requested = 0;
		lx_rebuild(frame);
	}
	if (g.stale_snapshot && frame->snap->tick_index != g.stale_tick)
		g.stale_snapshot = 0;
	if (XwaEffects_Count() == 0)
		return;
	const XwaSnapshot* snap = frame->snap;
	const int region = snap->flight_camera.region;
	if (region != g.region || (g.has_tick && snap->effect_tick < g.effect_tick))
		XwaEffectLayers_Reset();
	g.region = region;
	g.effect_tick = snap->effect_tick;
	g.has_tick = 1;
	g.assets = frame->assets;
	g.snap = snap;
	for (int i = 0; i < 3; ++i)
		g.camera_world[i] = (double)frame->origin_world[i] + (double)frame->camera_scene_pos[i];
	memcpy(g.camera_up, frame->camera_up, sizeof g.camera_up);
	++g.frame;
	lx_ring_begin(LX_RING_GAME, (double)g.effect_tick * XWA_SNAP_GAME_TICK_SECONDS);
	lx_ring_begin(LX_RING_COCKPIT, (double)g.effect_tick * XWA_SNAP_GAME_TICK_SECONDS);
	for (uint32_t i = 0; i < snap->flight_object_count; ++i) {
		const XwaFlightObject* f = &snap->flight_objects[i];
		if (f->render_region == region && f->slot_class != XWA_SNAP_SLOT_OTHER && XwaEffectLayers_Draws(f) &&
			f->explosion)
			lx_track_explosion(f);
	}
	lx_start_unplaced_effects(snap);
	lx_track_dying_craft(snap);
	lx_track_chaff(snap);
	/* the frame's items, and dropping the effects that have finished */
	int kept = 0;
	for (int n = 0; n < g.effect_count; ++n) {
		LxEffect* effect = &g.effects[n];
		const float t =
			(float)((double)(int32_t)(g.effect_tick - effect->start_tick) * XWA_SNAP_GAME_TICK_SECONDS);
		if (effect->anchored)
			lx_update_anchor(effect, t);
		else
			lx_track_source(effect);
		if (effect->explosion_exists && effect->seen_frame != g.frame)
			effect->explosion_exists = 0; /* the game has ended the explosion */
		if (!lx_effect_still_playing(effect, t)) {
			lx_free_copies(effect);
			continue;
		}
		if (!effect->explosion_exists)
			++g.lingering;
		const double clock0 = (double)effect->start_tick * XWA_SNAP_GAME_TICK_SECONDS;
		for (int k = 0; k < effect->copy_count; ++k) {
			/* a cockpit's effect draws only its particles, in the cockpit's ring */
			if (!effect->cockpit) {
				lx_add_copy_item(frame, effect, &effect->copies[k], k, t, 0);
				lx_add_copy_flare(frame, effect, &effect->copies[k], t);
			}
			lx_update_emitter(frame, effect, &effect->copies[k], t,
							  effect->cockpit ? LX_RING_COCKPIT : LX_RING_GAME, clock0);
			lx_add_emitter_light(frame, effect, &effect->copies[k], t);
			lx_update_ribbon(effect, &effect->copies[k], t);
			if (!effect->cockpit)
				lx_add_ribbon(frame, effect, &effect->copies[k], t);
		}
		if (!effect->cockpit)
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
	lx_update_carriers(frame, -1);
	for (int r = 0; r < LX_RING_COUNT; ++r)
		lx_ring_end(r, frame);
}

/* ---- the frame's results ---- */

int XwaEffectLayers_ItemCount(void) { return g.item_count; }

const XwaEffectItem* XwaEffectLayers_Item(int index) {
	return index >= 0 && index < g.item_count ? &g.items[index] : NULL;
}

int XwaEffectLayers_FlareCount(void) { return g.flare_count; }

const XwaEffectFlare* XwaEffectLayers_Flare(int index) {
	return index >= 0 && index < g.flare_count ? &g.flares[index] : NULL;
}

int XwaEffectLayers_LightCount(void) { return g.light_count; }

const XwaEffectPointLight* XwaEffectLayers_Light(int index) {
	return index >= 0 && index < g.light_count ? &g.lights[index] : NULL;
}

int XwaEffectLayers_VolumeCount(void) { return g.volume_count; }

const XwaEffectVolumeLayer* XwaEffectLayers_Volume(int index) {
	return index >= 0 && index < g.volume_count ? &g.volumes[index] : NULL;
}

int XwaEffectLayers_SequenceCount(void) { return g.sequence_count; }

int XwaEffectLayers_RibbonCount(void) { return g.ribbon_count; }

const XwaEffectRibbon* XwaEffectLayers_Ribbon(int index) {
	return index >= 0 && index < g.ribbon_count ? &g.ribbons[index] : NULL;
}

const XwaEffectRibbonPoint* XwaEffectLayers_RibbonPoints(void) { return g.ribbon_points; }

void XwaEffectLayers_RibbonCounts(int* ribbons, int* points, int* hidden) {
	if (ribbons)
		*ribbons = g.ribbon_count;
	if (points)
		*points = g.ribbon_point_count;
	if (hidden)
		*hidden = g.ribbons_hidden;
}

void XwaEffectLayers_Counts(int* effects, int* lingering, int* items, int* dropped) {
	if (effects)
		*effects = g.effect_count;
	if (lingering)
		*lingering = g.lingering;
	if (items)
		*items = g.item_count;
	if (dropped)
		*dropped = g.dropped;
}
