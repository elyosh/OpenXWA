#ifndef XWA_REMASTER_VOLUME_EXPLOSIONS_H
#define XWA_REMASTER_VOLUME_EXPLOSIONS_H

/* Volume explosions: the volume layers of the explosion effects (explosion_layers.h), drawn as explosion
 * volumes (aeron/scene/volume_effect.h). The volumes are flight/effects/volumes/NAME.volume and NAME.yaml.
 *
 * A scene draws at most AERON_SCENE_MAX_VOLUME_EFFECTS volumes. They go to the nearest layers that a view
 * sees. The others draw their fallback (explosion_layers.h). */

#include <stdint.h>

#include "aeron/scene/scene3d.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Loads volume `name` of the explosion effects. It needs the render device. Returns the volume's index, or -1
 * when it can't be loaded. XwaVolumeExplosions_NamedAsset returns the loaded volume, or NULL. */
int XwaVolumeExplosions_LoadNamed(const char* name);
const struct AeronVolumeEffectAsset* XwaVolumeExplosions_NamedAsset(const char* name);
int         XwaVolumeExplosions_AssetCount(void);
const char* XwaVolumeExplosions_AssetName(int index);
void        XwaVolumeExplosions_Shutdown(void);

/* The frame's volume layers:
 *   - Begin, with `origin_world` the scene's origin in the game's world, `camera_local` the camera in the
 *     scene, `frustums` the planes of the views, inward and normalised, and `size` the volumes' size scale;
 *   - AddLayer for each volume layer;
 *   - Select, which gives volumes to the nearest layers that a view sees;
 *   - then LayerDrawn says which layers are drawn as volumes.
 * Call Skip instead on a frame that draws no volumes. */
void XwaVolumeExplosions_Begin(const int32_t origin_world[3], const float camera_local[3],
							   const float (*frustums)[5][4], int views, float size);
/* Adds a volume layer:
 *   - `id` is nonzero and different for each layer of the frame;
 *   - `name` is a volume loaded by XwaVolumeExplosions_LoadNamed;
 *   - `half_size` is half the largest box of its smoke, in scene units;
 *   - `frame` is the volume's frame to show, with a fraction;
 *   - `rotation` turns the volume's axes into the world's, as w, x, y, z. */
void XwaVolumeExplosions_AddLayer(uint32_t id, const char* name, const int32_t world[3], float half_size,
								  float frame, const float rotation[4]);
void XwaVolumeExplosions_Select(void);
int XwaVolumeExplosions_LayerDrawn(uint32_t id);
void XwaVolumeExplosions_Skip(void);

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

/* The last frame's layers drawn as volumes, and those that some view sees but that drew their fallback
 * because there were too many. */
void XwaVolumeExplosions_FrameCounts(int* volumes, int* fallbacks);

#ifdef __cplusplus
}
#endif

#endif
