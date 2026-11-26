#ifndef XWA_REMASTER_VOLUME_EXPLOSIONS_H
#define XWA_REMASTER_VOLUME_EXPLOSIONS_H

/* Volume explosions (docs/explosion_volume_plan.md, section 8): the game's explosions (object types 264 to 270, the
 * art groups 2000 to 2006) drawn as volumes instead of their sprites, a switch for benchmarks and comparisons.
 *
 * Only the drawing changes. The explosions' lifetimes, lights and lens flares stay the game's, so a film plays back
 * the same with sprites or volumes. Each explosion plays a volume at the rate it was baked at, from when the game
 * started it, and stops when the game ends it, even if the volume isn't finished (most of the mod's explosions last
 * 2 to 3.5 s, a volume about 4 s).
 *
 * The volumes are the mod's flight/explosions/NAME.volume and NAME.yaml. With several, each explosion picks one at
 * random; with one, every explosion uses it. Each explosion gets a random orientation, and the size of the sprite it
 * replaces. A scene draws at most AERON_SCENE_MAX_VOLUME_EFFECTS volumes: the nearest explosions get them, the others
 * keep their sprites. */

#include <stdint.h>

#include "aeron/scene/scene3d.h"
#include "xwa_runtime/snapshot/snapshot.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Loads the mod's volumes the first time it's called (it needs the render device); returns how many there are. */
int         XwaVolumeExplosions_Load(void);
int         XwaVolumeExplosions_AssetCount(void);
const char* XwaVolumeExplosions_AssetName(int index);
void        XwaVolumeExplosions_Shutdown(void);

/* Forgets the explosions seen so far: a new flight, or a jump in the game's time. */
void XwaVolumeExplosions_Reset(void);

/* The frame's explosions: Begin, then Add for each explosion that could be drawn (`scene_pos` its position in the
 * scene, `half_size` the half size of its sprite in scene units, `distance` from the camera), then Select. After
 * that, Replaces says which objects (by slot) are drawn as volumes, or not at all when their volume has ended. */
void XwaVolumeExplosions_Begin(const XwaSnapshot* snap);
void XwaVolumeExplosions_Add(const XwaFlightObject* object, const float scene_pos[3], float half_size, float distance);
void XwaVolumeExplosions_Select(void);
int  XwaVolumeExplosions_Replaces(uint16_t slot);

/* Adds the frame's volumes to the scene (after AeronScene_Begin), lit by the key light: `to_sun` toward it, `sun`
 * its illuminance per channel (NULL: no sun). `size` scales them. Returns how many were added. */
int XwaVolumeExplosions_Submit(AeronScene3D* scene, float size, const float to_sun[3], const float sun[3]);

/* The last frame's explosions drawn as volumes, and those that kept their sprites (over the limit). */
void XwaVolumeExplosions_FrameCounts(int* volumes, int* sprites);

#ifdef __cplusplus
}
#endif

#endif
