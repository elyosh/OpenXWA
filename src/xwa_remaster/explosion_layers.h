#ifndef XWA_REMASTER_EXPLOSION_LAYERS_H
#define XWA_REMASTER_EXPLOSION_LAYERS_H

/* Draws the explosion effects (xwa_runtime/models/explosion_effects.h) in the HD renderer. Each frame, this
 * module works out where each layer of each effect is, how big it is and what it shows, and gives the flight
 * renderer a list of items to draw, the effects' lights, their lens flares and their volume layers.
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
 * Each effect gets a nonzero id. Its six-way sprites share one light list (AeronSceneSixwayEffectDesc.group)
 * and its own light doesn't light them (AeronSceneSixwayEffectDesc.own_light). */

#include <stdint.h>

#include "aeron/scene/particles.h"
#include "aeron/scene/sixway_effect.h"
#include "xwa_runtime/snapshot/snapshot.h"

#ifdef __cplusplus
extern "C" {
#endif

struct XwaRemasterAssets;

/* Loads the six-way flipbooks and the volumes that the effects use, the first time it's called. Call it once
 * the render device exists, ideally on the loading screen. Returns the number of effects. */
int XwaExplosionLayers_Load(void);
void XwaExplosionLayers_Shutdown(void);
/* Drops every effect being drawn: for a new flight, or when the game's clock jumps. */
void XwaExplosionLayers_Reset(void);

/* Whether `f` is an explosion, which only its effect draws: nothing draws it when no rule gives it an effect,
 * or the rule says `none`. The superlaser's glow has the genus of an explosion but isn't one: the flight
 * renderer draws it as a sprite. */
int XwaExplosionLayers_Draws(const XwaFlightObject* f);

typedef struct XwaExplosionLayersFrame {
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
} XwaExplosionLayersFrame;

/* Works out the frame's items, lights, lens flares and volume layers. Call it once per frame, before they're
 * read. */
void XwaExplosionLayers_Update(const XwaExplosionLayersFrame* frame);

typedef enum XwaExplosionItemKind {
	XWA_EXPLOSION_ITEM_SIXWAY = 0,
	XWA_EXPLOSION_ITEM_SPRITE, /* a flat image facing the camera: a sprite layer, or a flash's image */
	XWA_EXPLOSION_ITEM_SHOCKWAVE,
} XwaExplosionItemKind;

/* Something to draw this frame. Lengths are in game units, which are also the scene's units, and angles in
 * radians. */
typedef struct XwaExplosionItem {
	uint8_t kind; /* XwaExplosionItemKind */
	uint32_t effect_id;
	/* its centre in the game's world, and in the scene */
	double world[3];
	float scene_pos[3];
	/* the same on the frame before, for motion blur; has_previous is 0 on the item's first frame */
	float previous_scene_pos[3];
	uint8_t has_previous;
	/* half its width and height, and its roll on screen; the same on the frame before */
	float half_width, half_height, roll;
	float previous_half_width, previous_half_height, previous_roll;
	/* six-way: the flipbook, the moment it shows in seconds, the stretch that loops, and how the sprite
	   changes its look. With a loop, sixway_time isn't wrapped: the renderer wraps it. */
	const AeronSixwayEffectAsset* sixway;
	/* the flipbook's index in the flipbooks' pool (XwaExplosionLayers_Pool) */
	int sixway_flipbook;
	float sixway_time;
	AeronSixwayEffectLoop sixway_loop;
	float smoke_lighting;
	AeronSceneSixwayEffectLook look;
	/* sprite and shockwave: the image group and the image in it (from 0); the linear colour, already
	   multiplied by the opacity, and the opacity */
	int image_group, image;
	float color[3], opacity;
	/* shockwave: two unit axes of its plane; its corners are scene_pos ± half_width * (plane_u ± plane_v) */
	float plane_u[3], plane_v[3];
	/* sprite: drawn mirrored left to right */
	uint8_t mirror;
	/* A volume's flat flipbook: its `volume_brightness`, the radiance that a texel of 1 stands for at the
	   volume's authored look, so the flight view draws it as bright as the volume. 0 for other items. */
	float volume_brightness;
	/* For the fallback of a volume layer: that layer's XwaExplosionVolumeLayer.id; 0 otherwise. The flight
	   view draws it only where the layer gets no volume (XwaVolumeExplosions_LayerDrawn). The map and the
	   targeting computer always draw it, as they draw no volumes. */
	uint32_t fallback_for_volume;
} XwaExplosionItem;

int XwaExplosionLayers_ItemCount(void);
const XwaExplosionItem* XwaExplosionLayers_Item(int index);

/* A flash layer's lens flare this frame. A strength of 1 is as bright as a sun's flare. */
typedef struct XwaExplosionFlare {
	double world[3];
	float scene_pos[3];
	float strength;
} XwaExplosionFlare;

int XwaExplosionLayers_FlareCount(void);
const XwaExplosionFlare* XwaExplosionLayers_Flare(int index);

typedef enum XwaExplosionLightKind {
	/* rgb is the illuminance one scene unit away, from the flipbook's or the volume's light curve, already
	   scaled by the layer's size and the light's strength. The flight renderer still applies the volume
	   explosions' brightness and light settings. */
	XWA_EXPLOSION_LIGHT_FLIPBOOK = 0,
	/* rgb is in watts per channel, from the effect's light curve, already scaled by its strength */
	XWA_EXPLOSION_LIGHT_WATTS,
} XwaExplosionLightKind;

/* An effect's light, at the explosion's position. */
typedef struct XwaExplosionLight {
	uint8_t kind; /* XwaExplosionLightKind */
	uint32_t effect_id;
	double world[3];
	float scene_pos[3];
	float rgb[3];
	float radius; /* the light's own size, in scene units */
} XwaExplosionLight;

int XwaExplosionLayers_LightCount(void);
const XwaExplosionLight* XwaExplosionLayers_Light(int index);

/* A volume layer this frame. Each one asks the volume explosions for one of their volumes
 * (XwaVolumeExplosions_AddLayer). Its fallback is among the items, with fallback_for_volume set to `id`. */
typedef struct XwaExplosionVolumeLayer {
	uint32_t id; /* nonzero, and different from the frame's other volume layers */
	const char* asset;
	double world[3];
	float scene_pos[3];
	float half_size;    /* half the largest box of its smoke, in scene units */
	float volume_frame; /* the volume's frame to show, with a fraction */
	float rotation[4];  /* from the volume's axes to the world's, as w, x, y, z */
} XwaExplosionVolumeLayer;

int XwaExplosionLayers_VolumeCount(void);
const XwaExplosionVolumeLayer* XwaExplosionLayers_Volume(int index);

/* For the debug window: the effects being drawn, those whose explosion has ended, the items of the frame, and
 * the copies left out since the flight began because a limit was reached. */
void XwaExplosionLayers_Counts(int* effects, int* lingering, int* items, int* dropped);
/* For the debug window: the dying craft whose dying effect is being drawn. */
int XwaExplosionLayers_SequenceCount(void);

/* ---- the debug window's preview ---- */

/* An effect shown in front of the camera to preview it. The game never sees it: it takes no slot. */
typedef struct XwaExplosionPreview {
	int effect;       /* for XwaExplosionEffects_Effect */
	int variant;      /* from 0 */
	float source_m;   /* the length of what blew up, in metres */
	float distance_m; /* from the camera, straight ahead */
	int new_seed;     /* a new random seed each time it starts again */
	float speed;      /* 1 plays it at normal speed, 0 freezes it */
} XwaExplosionPreview;

/* Shows `preview` in front of the main camera from the next frame, in place of the current one. It runs on its
   own clock, so it plays while the game is paused, and it starts again when it ends. */
void XwaExplosionLayers_SpawnPreview(const XwaExplosionPreview* preview);
void XwaExplosionLayers_StopPreview(void);
void XwaExplosionLayers_SetPreviewNewSeed(int new_seed);
void XwaExplosionLayers_SetPreviewSpeed(float speed);
/* Whether a preview is shown, or will be on the next frame. */
int XwaExplosionLayers_PreviewShowing(void);

/* ---- the debug window's test particles ---- */

/* Particles (aeron/scene/particles.h) of one six-way flipbook, until the effects have particle layers. They're
   born at a point in front of the main camera and leave toward the camera's up, on the preview's clock
   (XwaExplosionLayers_SetPreviewSpeed). Each one plays its flipbook once over its life and fades out. */
typedef struct XwaParticlePreview {
	int flipbook;         /* for XwaExplosionEffects_SixwayAt */
	float rate_per_s;     /* births per second */
	float lifetime_s;     /* how long each one lives */
	float speed_m_per_s;  /* its speed at birth */
	float cone_degrees;   /* the half angle of the cone around the camera's up that they leave in */
	float size_start_m;   /* its width at birth and at its death */
	float size_end_m;
	float distance_m;     /* from the camera, straight ahead */
} XwaParticlePreview;

/* Emits `particles` from the next frame, in place of the ones before. */
void XwaExplosionLayers_StartParticles(const XwaParticlePreview* particles);
void XwaExplosionLayers_StopParticles(void);
/* How many test particles may be alive, or -1 when none are emitted. */
int XwaExplosionLayers_ParticleCount(void);
/* The test particles' ring for this frame's scene (AeronScene_AddParticles), or NULL. */
const AeronSceneParticlesDesc* XwaExplosionLayers_Particles(void);

/* The pool of the loaded six-way flipbooks, which six-way sprites (AeronSceneSixwayEffectDesc.pool) and
   particles draw from, or NULL. */
const AeronParticlePool* XwaExplosionLayers_Pool(void);

/* Reloads the effect files, flipbooks and volumes on the next frame. */
void XwaExplosionLayers_RequestReload(void);
int XwaExplosionLayers_ReloadPending(void);
/* The last reload's problems: their count, or -1 when the mod's file couldn't be read and nothing changed.
   `message` gets the last problem, or "". */
int XwaExplosionLayers_ReloadProblems(const char** message);

#ifdef __cplusplus
}
#endif

#endif
