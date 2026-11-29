#ifndef XWA_REMASTER_VOLUME_EXPLOSIONS_H
#define XWA_REMASTER_VOLUME_EXPLOSIONS_H

/* Volume explosions: the game's explosions drawn as volumes instead of their sprites. With the mod's explosions.yaml,
 * the groups it lists; without it, as a switch for benchmarks and comparisons, the object types 264 to 270 (the art
 * groups 2000 to 2006), and optionally the sparks of laser hits on hulls, type 271. The caller picks the types
 * (flight.c).
 *
 * Only the drawing changes. The explosions' lifetimes, lights and lens flares stay the game's, so a film plays back
 * the same with sprites or volumes. (With explosions.yaml, the lifetimes come from the volumes' flipbooks, which are
 * as long as the volumes.) Each explosion plays a volume at the rate it was baked at, from when the game started it,
 * and stops when the game ends it, even if the volume isn't finished (most of XWAU's explosions last 2 to 3.5 s, a
 * volume about 4 s). With `full_length`, the volume plays on to its end after the game ends the
 * explosion: it lingers where the explosion was last seen, without moving, with the volume's light (or none with the
 * game's lights) and without the game's lens flare.
 *
 * The volumes are the mod's flight/explosions/NAME.volume and NAME.yaml. With the mod's explosions.yaml
 * (explosion_volumes.h), each group it lists draws its volume, and the other groups keep their sprites. Without it,
 * each explosion picks one of the volumes at random. Each explosion gets a random orientation, and the size of the
 * sprite it replaces. A scene draws at most AERON_SCENE_MAX_VOLUME_EFFECTS volumes: the nearest explosions get them,
 * the others keep their sprites. */

#include <stdint.h>

#include "aeron/scene/scene3d.h"
#include "xwa_runtime/snapshot/snapshot.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Loads the mod's volumes the first time it's called (it needs the render device); returns how many there are. */
int         XwaVolumeExplosions_Load(void);
/* Loads volume `name` of the explosion effects, from flight/effects/volumes/<name>.volume and <name>.yaml.
 * It needs the render device. Returns the volume's index, or -1 when it can't be loaded.
 * XwaVolumeExplosions_NamedAsset returns the loaded volume, or NULL. */
int XwaVolumeExplosions_LoadNamed(const char* name);
const struct AeronVolumeEffectAsset* XwaVolumeExplosions_NamedAsset(const char* name);
int         XwaVolumeExplosions_AssetCount(void);
const char* XwaVolumeExplosions_AssetName(int index);
void        XwaVolumeExplosions_Shutdown(void);

/* Forgets the explosions seen so far: a new flight, or a jump in the game's time. */
void XwaVolumeExplosions_Reset(void);

/* The frame's explosions: Begin (`origin_world` the scene's origin in the game's world, `camera_local` the camera in
 * the scene, `frustums` the views' planes, inward and normalised, `size` the volumes' size scale), then Add for each
 * explosion in the camera's region (`half_size` the half size of its sprite in scene units), then Select, which
 * gives volumes to the nearest explosions some view sees. After that, Replaces says which objects (by slot) are drawn
 * as volumes, or not at all when their volume has ended, and Lights which give their volume's light (every one
 * added, seen or not). Skip instead of all that on a frame that draws no explosions: the lingering ones are
 * forgotten. */
void XwaVolumeExplosions_Begin(const XwaSnapshot* snap, const int32_t origin_world[3], const float camera_local[3], int full_length,
							   const float (*frustums)[5][4], int views, float size);
void XwaVolumeExplosions_Add(const XwaFlightObject* object, float half_size);
/* Adds a volume layer of an explosion effect (explosion_layers.h). Call it between Begin and Select.
 *   - `id` is nonzero and different for each layer of the frame;
 *   - `name` is a volume loaded by XwaVolumeExplosions_LoadNamed;
 *   - `half_size` is half the largest box of its smoke, in scene units;
 *   - `frame` is the volume's frame to show, with a fraction;
 *   - `rotation` turns the volume's axes into the world's, as w, x, y, z.
 * Like the other explosions, Select only keeps it if it's among the nearest ones that a view sees. After
 * Select, XwaVolumeExplosions_LayerDrawn tells whether it was kept. If it wasn't, the effect draws the
 * layer's fallback instead. */
void XwaVolumeExplosions_AddLayer(uint32_t id, const char* name, const int32_t world[3], float half_size,
								  float frame, const float rotation[4]);
int XwaVolumeExplosions_LayerDrawn(uint32_t id);
void XwaVolumeExplosions_Select(void);
void XwaVolumeExplosions_Skip(void);
int  XwaVolumeExplosions_Replaces(uint16_t slot);
int  XwaVolumeExplosions_Lights(uint16_t slot);

/* How the volumes are lit and how bright they're drawn: scales on the light on the smoke (the key light, the point
 * lights, the environment's light; 1: as fitted), how brightly lights brighten the smoke (`smoke_lighting`: 1 lights
 * it with the key light as it was baked), and how bright the explosions are drawn against the scene (`brightness`). */
typedef struct XwaVolumeExplosionLight {
	float sun, point_lights, ambient, smoke_lighting, brightness;
} XwaVolumeExplosionLight;

/* Lights the volumes and the six-way explosions (aeron/scene/sixway_effect.h) of the frame (after
 * AeronScene_Begin) by the key light: `to_sun` toward it, `sun` its illuminance per channel (NULL: no sun), with
 * `light`'s scales. The fitted illuminance and the last key light are kept for a debug display
 * (XwaVolumeExplosions_Lighting). */
void XwaVolumeExplosions_SetLighting(AeronScene3D* scene, const float to_sun[3], const float sun[3],
									 const XwaVolumeExplosionLight* light);

/* Adds the frame's volumes to the scene (after XwaVolumeExplosions_SetLighting). `size` scales them. Returns how
 * many were added. */
int XwaVolumeExplosions_Submit(AeronScene3D* scene, float size);

/* The last frame's key light illuminance per channel, and the illuminance taken as the volumes' fitted light. */
void XwaVolumeExplosions_Lighting(float sun[3], float* fitted);

/* The light of the frame's explosions (after Select), seen or not, live or lingering: its position in the scene,
 * its colour (the illuminance one scene unit away at brightness 1; AeronVolumeEffect_Light), its size in scene units
 * (`size` as for Submit). LightAt returns 0 for one that gives no light now (its volume ended, or its pack has no
 * light curve). */
int XwaVolumeExplosions_LightCount(void);
int XwaVolumeExplosions_LightAt(int index, float size, float pos[3], float rgb[3], float* radius);

/* The last frame's explosions drawn as volumes, those of them that the game had already ended (full_length), and
 * those some view sees that kept their sprites (over the limit). */
void XwaVolumeExplosions_FrameCounts(int* volumes, int* lingering, int* sprites);

#ifdef __cplusplus
}
#endif

#endif
