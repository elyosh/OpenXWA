#ifndef XWA_REMASTER_LIT_EXPLOSIONS_H
#define XWA_REMASTER_LIT_EXPLOSIONS_H

/* Lit explosions are the volume and six-way flipbook layers of the effects: unlike flat flipbooks, the scene
 * lights their smoke. flight.c reads their settings from remaster/config.yaml and passes them in. */

#include "aeron/scene/scene3d.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct XwaLitExplosionParams {
	/* The scene exposure at which they look as their author made them, light included. Higher makes them
	 * brighter. */
	float authored_ev100;
	/* How bright lights make their smoke. At 1, the key light lights it as it was baked. */
	float smoke_lighting;
	/* Their light on ships, relative to their fire. */
	float light;
	/* Scales on the key light, the point lights and the environment light on their smoke. */
	float sun, point_lights, ambient;
} XwaLitExplosionParams;

/* Returns the brightness scale that makes them look as authored at the scene exposure authored_ev100. At a
 * scale of 1, aeron draws them as authored at a unit exposure. */
float XwaLitExplosions_Brightness(const XwaLitExplosionParams* params);

/* Lights the volumes and six-way sprites of `scene` with the key light. Call it after AeronScene_Begin.
 * `to_sun` points toward the light, and `sun` is its illuminance per channel, or NULL when there is no key
 * light. The key light takes the place of the light the explosions were baked under: it lights their smoke
 * as it was baked, and the point lights are relative to it. */
void XwaLitExplosions_SetKeyLight(AeronScene3D* scene, const float to_sun[3], const float sun[3],
								  const XwaLitExplosionParams* params);

/* Lights the six-way sprites of `scene` with a fixed light from the upper left of the view, without point
 * lights. The map and the targeting computer use it. `world_to_view` holds the view's rows. */
void XwaLitExplosions_SetFixedLight(AeronScene3D* scene, const float world_to_view[9],
									const XwaLitExplosionParams* params);

/* For the debug UI: the last key light given to XwaLitExplosions_SetKeyLight, and the illuminance at which
 * their smoke looks as baked. */
void XwaLitExplosions_Lighting(float sun[3], float* fitted);

#ifdef __cplusplus
}
#endif

#endif
