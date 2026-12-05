#ifndef XWA_REMASTER_EFFECTS_H
#define XWA_REMASTER_EFFECTS_H

/* The conversion from the game's world to a view's eye space and scene, for
 * what the flight view and the targeting computer build on the CPU for a
 * camera, such as the speed effect's streaks. The effects themselves are
 * effect_layers.h's. */

#include "aeron/render.h"
#include "aeron/scene/scene3d.h"
#include "xwa_remaster/assets.h"
#include "xwa_remaster/flight.h"
#include "xwa_runtime/snapshot/snapshot.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct XwaRemasterEffectView {
	int32_t origin_world[3];
	float origin_eye[3];
	float world_to_eye[9];
	/* scene = scene_origin + eye_to_scene * eye. Main flight maps back
	 * into render-local space; CMD uses identity because its scene is
	 * eye-local. */
	float scene_origin[3];
	float eye_to_scene[9];
	float focal_x_px;
	float focal_y_px;
	float classic_pixel_scale;
	float near_z;
	/* The views of the scene that draw the effects built for this camera,
	 * one bit each. 0 is every view. */
	uint32_t view_mask;
} XwaRemasterEffectView;

void XwaRemasterEffectView_Main(XwaRemasterEffectView* out, const XwaRemasterFlightView* view,
								const float world_to_eye[9]);
void XwaRemasterEffectView_EyeLocal(XwaRemasterEffectView* out, const int32_t origin_world[3],
									const float origin_eye[3], const float world_to_eye[9],
									const AeronSceneCamera* camera, float classic_pixel_scale);

#ifdef __cplusplus
}
#endif

#endif /* XWA_REMASTER_EFFECTS_H */
