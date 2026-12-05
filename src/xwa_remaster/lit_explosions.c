#include "xwa_remaster/lit_explosions.h"

#include "aeron/scene/present.h"
#include "aeron/scene/volume_effect.h"

#include <math.h>
#include <string.h>

static struct {
	float sun[3], fitted; /* the last key light and fitted illuminance, for the debug UI */
} g;

float XwaLitExplosions_Brightness(const XwaLitExplosionParams* params) {
	return exp2f(params->authored_ev100 - AERON_SCENE_UNIT_EXPOSURE_EV100);
}

/* Returns the illuminance at which their smoke looks as baked. `point_lights` replaces params->point_lights,
 * because the fixed light has no point lights. */
static float lx_set_lighting(AeronScene3D* scene, const float to_sun[3], const float sun[3],
							 const XwaLitExplosionParams* params, float point_lights) {
	const float key = sun ? fmaxf(fmaxf(sun[0], sun[1]), sun[2]) : 0.0f;
	const float none[3] = { 0.0f, 0.0f, 0.0f }, up[3] = { 0.0f, 1.0f, 0.0f };
	/* smoke_lighting 2 makes the smoke twice as bright by halving the fitted light */
	const float fitted = (key > 0.0f ? key : 1.0f) / params->smoke_lighting;
	float color[3] = { 0.0f, 0.0f, 0.0f };
	for (int c = 0; c < 3 && key > 0.0f; c++) {
		color[c] = sun[c] / key * params->sun * params->smoke_lighting;
	}
	AeronScene_SetVolumeEffectSun(scene, key > 0.0f ? to_sun : up, key > 0.0f ? color : none);
	AeronScene_SetVolumeEffectBrightness(scene, XwaLitExplosions_Brightness(params));
	const AeronSceneVolumeEffectLighting lighting = { .fitted_illuminance = fitted,
													  .point_lights = point_lights,
													  .ambient = params->ambient,
													  .shadow_steps = 0,
													  .shadowed_lights = 4,
													  .weak_light = 0.01f };
	AeronScene_SetVolumeEffectLighting(scene, &lighting);
	return fitted;
}

void XwaLitExplosions_SetKeyLight(AeronScene3D* scene, const float to_sun[3], const float sun[3],
								  const XwaLitExplosionParams* params) {
	for (int c = 0; c < 3; c++) {
		g.sun[c] = sun ? sun[c] : 0.0f;
	}
	g.fitted = lx_set_lighting(scene, to_sun, sun, params, params->point_lights);
}

void XwaLitExplosions_SetFixedLight(AeronScene3D* scene, const float world_to_view[9],
									const XwaLitExplosionParams* params) {
	/* from the view's upper left, a little in front (x right, y down, z away from the camera) */
	const float dir_view[3] = { -0.5f, -0.6f, -0.62f };
	float to_sun[3] = { 0.0f, 0.0f, 0.0f };
	float norm = 0.0f;
	for (int j = 0; j < 3; j++) {
		to_sun[j] = world_to_view[0 * 3 + j] * dir_view[0] + world_to_view[1 * 3 + j] * dir_view[1] +
					world_to_view[2 * 3 + j] * dir_view[2];
		norm += to_sun[j] * to_sun[j];
	}
	norm = sqrtf(norm);
	for (int j = 0; j < 3 && norm > 0.0f; j++) {
		to_sun[j] /= norm;
	}
	const float sun[3] = { 1.0f, 1.0f, 1.0f };
	(void)lx_set_lighting(scene, to_sun, sun, params, 0.0f);
}

void XwaLitExplosions_Lighting(float sun[3], float* fitted) {
	if (sun)
		memcpy(sun, g.sun, sizeof g.sun);
	if (fitted)
		*fitted = g.fitted;
}
