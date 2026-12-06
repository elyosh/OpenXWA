#ifndef XWA_REMASTER_EFFECT_LAYERS_H
#define XWA_REMASTER_EFFECT_LAYERS_H

/* Draws the effects (xwa_runtime/models/effects.h) in the HD renderer. Each frame, this
 * module works out where each layer of each effect is, how big it is and what it shows, and gives the flight
 * renderer a list of items to draw, the effects' lights, their lens flares, their volume layers and their
 * rings of particles.
 *
 * An effect starts when its explosion first appears in a snapshot. Its layers' copies and their random values
 * are made then, once, from a hash of the explosion's slot and start tick, so a film always looks the same.
 * Its axes are fixed then too: the orientation of what blew up, and the normal of the surface that was hit.
 *
 * When the game ends the explosion, the copies that are still playing keep playing to their end (unless their
 * layer says `linger: false`), moving on at the explosion's last velocity. An explosion that the game
 * couldn't place in a slot plays the same way, from the start, at its position. Everything is dropped when
 * the camera changes region or the game's clock goes back, as when a film restarts.
 *
 * A copy with `motion: source` stays on what blew up or was hit, at its point on it, while that object is in
 * the snapshot. A dying craft that the `dying` rule gives an effect gets that effect's layers on it, and the
 * effects of its `while_dying` entries, which this module starts. They need no slot and change nothing in the
 * game.
 *
 * Each effect gets a nonzero id. Its six-way sprites share one light list (AeronSceneSixwaySpriteDesc.group)
 * and its own light doesn't light them (AeronSceneSixwaySpriteDesc.own_light).
 *
 * A particles layer's emitters write each particle once, when it's born, into a ring of particles
 * (aeron/scene/particles.h), which moves and draws them on the GPU: one ring for the game's effects, on the
 * game's clock, and one for the debug window's preview, on its clock. The births are worked out once per
 * frame for every view. An emitter keeps emitting while no view sees it; one far away emits less.
 *
 * A ribbon layer keeps a point every 8 ms of its effect's clock, where its copy was then, for as long as its
 * effect lasts, and while its source is there for `motion: source`. Its points live their life after that.
 * Each frame gives the flight renderer its points and their looks (XwaEffectLayers_Ribbon), drawn with
 * aeron/scene/ribbons.h. The game's trail option hides them. */

#include <stdint.h>

#include "aeron/scene/particles.h"
#include "aeron/scene/sprites.h"
#include "xwa_runtime/snapshot/snapshot.h"

#ifdef __cplusplus
extern "C" {
#endif

struct AeronConfigNode;
struct XwaRemasterAssets;

/* Loads the flipbooks and the volumes that the effects use, the first time it's called: the six-way
 * flipbooks, and the flat flipbooks of the emitters' looks into the same pool. An image group's pictures come
 * from where the flight view takes them (`assets`): a mod's atlas, a mission's own art, or the original
 * game's pictures, which are encoded to BC7 once for the run. Call it once the render device exists, on the
 * loading screen: nothing is loaded in flight. Returns the number of effects. */
int XwaEffectLayers_Load(struct XwaRemasterAssets* assets);
/* Reloads the flat flipbooks whose pictures now come from elsewhere, such as a mission's own art. Call it
 * on each mission's loading screen, once the mission's art is known. */
void XwaEffectLayers_PrepareMission(struct XwaRemasterAssets* assets);
void XwaEffectLayers_Shutdown(void);
/* These return whether the loaded effects draw six-way or flat sprites, and particles. The flight view
 * then makes their pipelines before the first frame that draws them (AeronScene_PrepareSprites,
 * AeronScene_PrepareParticles). */
int XwaEffectLayers_DrawsFlipbooks(void);
int XwaEffectLayers_DrawsParticles(void);
/* Returns the pool of flipbooks that the effects draw from: the six-way sprites' (XwaEffectItem.sixway),
 * the flat sprites' (XwaEffectItem.flat) and the particles'. Returns NULL when none is loaded. */
const AeronFlipbookPool* XwaEffectLayers_Pool(void);
/* Drops every effect being drawn: for a new flight, or when the game's clock jumps. */
void XwaEffectLayers_Reset(void);

/* Returns whether `f` is an explosion, which only its effect draws: nothing draws it when no rule gives it
 * an effect, or the rule says `none`. The superlaser's glow has the genus of an explosion but isn't one:
 * the flight renderer draws it as a sprite. When this changes, check the list in effect_types.h. */
int XwaEffectLayers_Draws(const XwaFlightObject* f);

typedef struct XwaEffectLayersFrame {
	const XwaSnapshot* snap;
	struct XwaRemasterAssets* assets;
	/* the scene's origin in the game's world, and the main camera in the scene */
	int32_t origin_world[3];
	float camera_scene_pos[3];
	/* the main camera's view direction and its up, unit length */
	float camera_forward[3];
	float camera_up[3];
	/* each view's planes, facing inward and normalised, to skip what no view sees; with 0 views, nothing is
	   skipped */
	const float (*frustums)[5][4];
	int views;
	/* the main view's focal length in pixels: something s wide at distance d is s * focal_px / d pixels wide
	 */
	float focal_px;
} XwaEffectLayersFrame;

/* Works out the frame's items, lights, lens flares and volume layers. Call it once per frame, before they're
 * read. */
void XwaEffectLayers_Update(const XwaEffectLayersFrame* frame);

typedef enum XwaEffectItemKind {
	XWA_EFFECT_ITEM_SIXWAY_SPRITE = 0,
	/* a flat picture facing the camera: a flat flipbook layer, a flash's image or a volume's own flipbook */
	XWA_EFFECT_ITEM_FLAT_SPRITE,
	/* a flat picture in a plane fixed in the world */
	XWA_EFFECT_ITEM_SHOCKWAVE,
} XwaEffectItemKind;

/* Something to draw this frame. Lengths are in game units, which are also the scene's units, and angles in
 * radians. */
typedef struct XwaEffectItem {
	uint8_t kind; /* XwaEffectItemKind */
	uint32_t effect_id;
	/* its centre in the game's world, and in the scene */
	double world[3];
	float scene_pos[3];
	/* the same on the frame before, for motion blur; has_previous is 0 on the item's first frame */
	float previous_scene_pos[3];
	uint8_t has_previous;
	/* Half its width and height, its roll, and its up direction in the world (unit length); the same for the
	   previous frame. The roll is measured from `up` as a view sees it, not from the screen's up, so the
	   sprite keeps its roll in the world. Call XwaEffectLayers_ItemRoll to get the roll on a view's screen.
	 */
	float half_width, half_height, roll, up[3];
	float previous_half_width, previous_half_height, previous_roll, previous_up[3];
	/* The moment its flipbook shows, in the flipbook's seconds, and the stretch that loops (all zero for
	   none). With a loop, `time` isn't wrapped: the renderer wraps it. A flat flipbook without times, such as
	   an image group, shows its picture i from i / frames_per_s. */
	float time;
	AeronSixwayFlipbookLoop loop;
	float frames_per_s;
	/* six-way: the flipbook, and how the sprite changes its look */
	const AeronSixwayFlipbook* sixway;
	float smoke_lighting;
	AeronSceneSixwaySpriteLook look;
	/* flat sprite and shockwave: the pool's flat flipbook (XwaEffectLayers_Pool), drawn with the six-way
	   sprites (AeronScene_AddFlatSprite); the linear colour, already multiplied by the opacity, and the
	   opacity */
	int flat;
	float color[3], opacity;
	/* shockwave: two unit axes of its plane; its corners are scene_pos ± half_width * (plane_u ± plane_v) */
	float plane_u[3], plane_v[3];
	/* flat sprite: drawn mirrored left to right */
	uint8_t mirror;
	/* 1 for a volume's own flipbook. Its `brightness` (AeronFlipbookPool_Brightness) is the radiance that
	   a texel of 1 stands for at the volume's authored look, so the flight view draws it as bright as the
	   volume. */
	uint8_t volume_flipbook;
	/* For the fallback of a volume layer: that layer's XwaEffectVolumeLayer.id; 0 otherwise. The flight
	   view draws it only where the layer gets no volume (XwaVolumeExplosions_LayerDrawn). The map and the
	   targeting computer always draw it, as they draw no volumes. */
	uint32_t fallback_for_volume;
} XwaEffectItem;

int XwaEffectLayers_ItemCount(void);
const XwaEffectItem* XwaEffectLayers_Item(int index);
/* Returns a sprite item's roll on the screen of a view. `world_to_view` holds the view's rows, which turn
   world axes into view axes (x right, y down, z away from the camera). XwaEffectLayers_ItemPreviousRoll
   returns the previous frame's roll, for the previous frame's rows. When the item's up points almost straight
   at the camera, the roll is measured from the view's up instead. */
float XwaEffectLayers_ItemRoll(const XwaEffectItem* item, const float world_to_view[9]);
float XwaEffectLayers_ItemPreviousRoll(const XwaEffectItem* item, const float world_to_view[9]);

/* A flash layer's lens flare this frame. A strength of 1 is as bright as a sun's flare. */
typedef struct XwaEffectFlare {
	double world[3];
	float scene_pos[3];
	float strength;
} XwaEffectFlare;

int XwaEffectLayers_FlareCount(void);
const XwaEffectFlare* XwaEffectLayers_Flare(int index);

typedef enum XwaEffectPointLightKind {
	/* rgb is the illuminance one scene unit away, from the flipbook's or the volume's light curve, already
	   scaled by the layer's size and the light's strength. The flight renderer still applies the volume
	   explosions' brightness and light settings. */
	XWA_EFFECT_POINT_LIGHT_FLIPBOOK = 0,
	/* rgb is in watts per channel, from the effect's own curve or a light of the `lights` section, already
	   scaled by its strength and its fade */
	XWA_EFFECT_POINT_LIGHT_WATTS,
	/* an emitter's light (XwaEffectEmitter.light): rgb is in watts per channel, with its fade, and may be 0.
	   Without model lights, the flight renderer draws the original game's light in its place. */
	XWA_EFFECT_POINT_LIGHT_PARTICLES,
} XwaEffectPointLightKind;

/* An effect's light, at the explosion's position. */
typedef struct XwaEffectPointLight {
	uint8_t kind;         /* XwaEffectPointLightKind */
	uint16_t source_slot; /* what the effect is on, XWA_EFFECT_RECORD_NO_SLOT for nothing */
	uint8_t cockpit;      /* in the cockpit, from a hit seen from the cockpit */
	uint32_t effect_id;
	double world[3];
	float scene_pos[3];
	float rgb[3];
	float radius; /* the light's own size, in scene units */
} XwaEffectPointLight;

int XwaEffectLayers_LightCount(void);
const XwaEffectPointLight* XwaEffectLayers_Light(int index);

/* A volume layer this frame. Each one asks the volume explosions for one of their volumes
 * (XwaVolumeExplosions_AddLayer). Its fallback is among the items, with fallback_for_volume set to `id`. */
typedef struct XwaEffectVolumeLayer {
	uint32_t id; /* nonzero, and different from the frame's other volume layers */
	const char* asset;
	double world[3];
	float scene_pos[3];
	float half_size;    /* half the largest box of its smoke, in scene units */
	float volume_frame; /* the volume's frame to show, with a fraction */
	float rotation[4];  /* from the volume's axes to the world's, as w, x, y, z */
} XwaEffectVolumeLayer;

int XwaEffectLayers_VolumeCount(void);
const XwaEffectVolumeLayer* XwaEffectLayers_Volume(int index);

/* A ribbon layer's strip this frame (aeron/scene/ribbons.h): its points, from the oldest to its head. */
typedef struct XwaEffectRibbonPoint {
	double world[3];
	/* in the scene (XwaEffectLayersFrame.origin_world) */
	float scene_pos[3];
	/* half its width, in scene units */
	float half_width;
	/* where it is along the picture: its age times the layer's `repeat`, divided by its life */
	float v;
	/* rgb the linear colour times the opacity, a the opacity */
	float color[4];
} XwaEffectRibbonPoint;

typedef struct XwaEffectRibbon {
	uint32_t effect_id;
	/* what the effect is on, while it's there; XWA_EFFECT_RECORD_NO_SLOT for nothing. The targeting computer
	   draws the ribbons of what it shows. */
	uint16_t source_slot;
	/* the pool's flat flipbook (XwaEffectLayers_Pool) and its picture, from 0 */
	int flat, image;
	/* its points in XwaEffectLayers_RibbonPoints, at least 2 */
	int first_point, point_count;
} XwaEffectRibbon;

int XwaEffectLayers_RibbonCount(void);
const XwaEffectRibbon* XwaEffectLayers_Ribbon(int index);
const XwaEffectRibbonPoint* XwaEffectLayers_RibbonPoints(void);

/* Gets counts for the debug window: the effects being drawn, those whose explosion has ended, the items of
 * the frame, and the copies left out since the flight began because a limit was reached. */
void XwaEffectLayers_Counts(int* effects, int* lingering, int* items, int* dropped);
/* Returns, for the debug window, how many dying craft have their dying effect drawn. */
int XwaEffectLayers_SequenceCount(void);
/* Gets counts for the debug window: the frame's ribbons and their points, and the ribbons that the trail
   option hides. */
void XwaEffectLayers_RibbonCounts(int* ribbons, int* points, int* hidden);

/* ---- the debug window's preview ---- */

/* An effect shown to preview it: in front of the camera, on a craft, or moving. The game never sees it: it
   takes no slot. */
typedef struct XwaEffectPreview {
	int effect;       /* for XwaEffects_Effect */
	int variant;      /* from 0 */
	float source_m;   /* the length of what blew up, in metres */
	float distance_m; /* from the camera, straight ahead */
	int new_seed;     /* a new random seed each time it starts again */
	float speed;      /* 1 plays it at normal speed, 0 freezes it */
	/* with has_world, it's at `world`, in the game's world units, instead of distance_m ahead of the camera
	 */
	int has_world;
	double world[3];
	/* With has_source, it's on a craft of the snapshot: `source` has what XwaEffectRecords_SetSource gives
	   for the craft (its slot, type, length and orientation) and its model's scale, and the craft's length
	   replaces source_m. The preview reads the craft once, each time it starts. It's at the craft's centre,
	   or with on_hull at a point picked evenly over the craft's hull from hull_seed, with the surface's
	   normal, as a hit has them. It stops when the craft isn't there. */
	int has_source;
	XwaExplosionRecord source;
	int on_hull;
	uint32_t hull_seed;
	/* With moving, what blew up moves from path_start to path_end, in the game's world units, at speed_mps
	   metres per second of the preview's clock, facing the way it moves, with path_up as its up. The preview
	   starts again when it reaches the end. */
	int moving;
	double path_start[3], path_end[3];
	float path_up[3];
	float speed_mps;
} XwaEffectPreview;

/* Shows `preview` from the next frame, in place of the current one. It runs on its own clock, so it plays
   while the game is paused. While it plays, it starts again when it ends, without the particles of the
   previous run. While it's paused, it stays where it is. */
void XwaEffectLayers_SpawnPreview(const XwaEffectPreview* preview);
void XwaEffectLayers_StopPreview(void);
void XwaEffectLayers_SetPreviewNewSeed(int new_seed);
void XwaEffectLayers_SetPreviewSpeed(float speed);
/* Sets the seed of the preview's random values, and starts the preview again on the next frame. */
void XwaEffectLayers_SetPreviewSeed(uint32_t seed);
uint32_t XwaEffectLayers_PreviewSeed(void);
/* Returns whether a preview is shown, or will be on the next frame. */
int XwaEffectLayers_PreviewShowing(void);
/* Returns how far the preview's clock went on the last frame, in seconds: the time that its items and
   particles moved since the frame before. Returns 0 while it's paused or not shown. */
float XwaEffectLayers_PreviewStep(void);

/* The preview as it is this frame, for the effect editor. */
typedef struct XwaEffectPreviewState {
	float t;               /* seconds since it started, on its own clock */
	float explosion_end_s; /* when the game would end its explosion; INFINITY when it only loops */
	uint32_t seed;
	double world[3];  /* where it started, in the game's world units */
	float axes[4][3]; /* its axes, indexed by XwaEffectAxis */
} XwaEffectPreviewState;
/* Returns 0 when no preview is shown. */
int XwaEffectLayers_PreviewState(XwaEffectPreviewState* out);

/* A copy of a layer of the preview, this frame. Times are in seconds since the preview started. */
typedef struct XwaEffectPreviewCopy {
	int layer;    /* for XwaEffects_Layer */
	uint8_t kind; /* XwaEffectLayerKind */
	uint8_t loop, linger;
	double world[3]; /* where it is, in the game's world units */
	float size_m, size_end_m;
	float delay_s,
		end_s; /* end_s is INFINITY while it loops, or emits or grows for its effect's whole life */
	float fade_in_s, fade_out_s;
	float emit_end_s,
		particle_life_s; /* a particles layer: when it stops emitting, its particles' longest life */
	float point_life_s;  /* a ribbon: how long its points live */
} XwaEffectPreviewCopy;
/* Writes up to `max` of the preview's copies to `out`. Returns how many. */
int XwaEffectLayers_PreviewCopies(XwaEffectPreviewCopy* out, int max);

/* Moves the preview to `t` seconds on its clock, from the next frame. It then shows almost exactly what
   playing up to `t` would show, because its particles and ribbon points are made again up to `t` in steps of
   1/60 s. A playing preview keeps playing from `t`. After the effects are rebuilt, the preview starts again
   and seeks back to its time in the same way. */
void XwaEffectLayers_SeekPreview(float t);
/* Sets the layers that the preview doesn't draw, by their node (XwaEffectLayer.node). A muted layer has no
   copies, and muting a layer of variants also mutes the layers of its variants. The other layers don't change
   and keep the same random values. When the list changes, the preview starts again and seeks back to its
   time. At most 256 layers can be muted. */
void XwaEffectLayers_SetPreviewMuted(const struct AeronConfigNode* const* layers, int count);
/* Sets the variants that the preview plays for some layers of variants, in place of the random pick: the
   layer with node `layers[i]` (XwaEffectLayer.node) plays its variant `variants[i]`, from 0. The other layers
   of variants pick theirs from the preview's seed, as in the game. When the list changes, the preview starts
   again and seeks back to its time. At most 16 layers. */
void XwaEffectLayers_SetPreviewVariants(const struct AeronConfigNode* const* layers, const int* variants,
										int count);

/* ---- particles ---- */

/* These give the rings of particles to draw this frame (AeronScene_AddParticles): the game's, then the
 * preview's, those that have particles. */
int XwaEffectLayers_ParticleRingCount(void);
const AeronSceneParticlesDesc* XwaEffectLayers_ParticleRing(int index);
/* Gets where ring `index` of XwaEffectLayers_ParticleRing has its origin in the game's world, for a view
 * in a space of its own, such as the targeting computer's. Returns 0 when there's no such ring. */
int XwaEffectLayers_ParticleRingOrigin(int index, double world[3]);
/* Returns the cockpit's ring, or NULL when it has no particles. It holds the hits seen from the cockpit,
 * in the cockpit's space, and only the cockpit view draws it. */
const AeronSceneParticlesDesc* XwaEffectLayers_CockpitRing(void);

/* For the debug window. */
typedef struct XwaEffectParticleCounts {
	int rings;    /* 1 when an emitter draws something, so the rings exist */
	int alive[3]; /* the particles that may be alive in the game's ring, the preview's and the cockpit's */
	int births, emitters; /* this frame: the particles born, and the emitters that made them */
	int carriers;         /* the particles that carry a trail */
	/* since the flight began: the births left out because a frame had too many, and the trails left out
	   because too many particles carried one */
	int births_dropped, carriers_dropped;
} XwaEffectParticleCounts;
void XwaEffectLayers_ParticleCounts(XwaEffectParticleCounts* out);

/* Returns whether the effect files can be reloaded now: not in a network session, as the effects set the
   explosions' lifetimes, which every player's game must agree on. */
int XwaEffectLayers_CanReload(void);
/* Reloads the effect files, flipbooks and volumes on the next frame, if XwaEffectLayers_CanReload. */
void XwaEffectLayers_RequestReload(void);
/* Drops what was made from the old tables on the next frame, before anything else. Call it after
   XwaEffects_Rebuild. While the effects' assets stay the same, the flipbooks, rings and volumes are kept;
   otherwise they're loaded again. The explosions of the snapshot then start again with their new effects,
   at their age. */
void XwaEffectLayers_RequestRebuild(void);
int XwaEffectLayers_ReloadPending(void);
/* Returns the number of problems of the last reload, or -1 when the mod's file couldn't be read and
   nothing changed. `message` gets the last problem, or "". */
int XwaEffectLayers_ReloadProblems(const char** message);

#ifdef __cplusplus
}
#endif

#endif
