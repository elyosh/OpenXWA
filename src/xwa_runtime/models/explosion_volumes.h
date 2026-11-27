#ifndef XWA_RUNTIME_MODELS_EXPLOSION_VOLUMES_H
#define XWA_RUNTIME_MODELS_EXPLOSION_VOLUMES_H

/* The explosions a mod draws as volumes: flight/explosions/explosions.yaml.
 *
 *   groups:
 *     2000: {volume: explosion001, scale: 3.5}
 *     3000: {volume: explosion001, scale: 3.5}
 *
 * Each key is an art group: the explosions 2000 to 2006 (object types 264 to 270) or the hit sparks' 3000 (type 271).
 * A listed group is drawn as flight/explosions/<volume>.volume when volume explosions are on. Its sprites are the
 * volume's flipbook, flight/explosions/<volume>_flipbook.yaml and its pages (volume_bake flipbook writes it), instead
 * of resdata/atlas: with volumes off, on the map and in the targeting computer. Groups of the same volume share its
 * flipbook's pages. In flight, the volume's largest smoke box, and its sprite, are `scale` times the extent the game
 * gives the explosion when it creates it: for a craft's own explosion, its model's longest side (an eighth of it for
 * capital ships); for hull explosions, a sixteenth of it; for a warhead's blast or a laser's spark on a hull, a size
 * fixed per explosion type. The flipbook's frame count is the group's lifetime, part of the
 * simulation, so films and multiplayer need the same mod. A group that isn't listed keeps the mod's own sprites; a
 * mod without the file keeps all of them. A broken file, or a volume without its flipbook, stops the game. */

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define XWA_EXPLOSION_VOLUMES_FOLDER "flight/explosions"

typedef struct XwaExplosionVolume {
	int   group;
	char  volume[64]; /* the pack's name: <volume>.volume and <volume>.yaml in the folder */
	float scale;      /* its largest smoke box over the explosion's extent */
	/* The flipbook's `volume_brightness`: its colours times this are the volume's radiance at its authored look, so
	   in flight its sprites follow the volume explosions' brightness setting. 0 when the flipbook has none. */
	float flipbook_brightness;
} XwaExplosionVolume;

/* The mod's groups drawn as volumes, read the first time. */
int                       XwaExplosionVolumes_Count(void);
const XwaExplosionVolume* XwaExplosionVolumes_At(int index);
/* Group `group`'s entry, or NULL when it keeps the mod's sprites. */
const XwaExplosionVolume* XwaExplosionVolumes_Find(int group);
/* The path of `entry`'s flipbook in the mod folder, without its extension: `.yaml`, `.ktx2`, `_p<n>.ktx2`. */
void XwaExplosionVolumes_FlipbookBase(const XwaExplosionVolume* entry, char* path, size_t size);
/* Forgets the file, for another mod. */
void XwaExplosionVolumes_Shutdown(void);

#ifdef __cplusplus
}
#endif

#endif
