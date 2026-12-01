#ifndef XWA_REMASTER_EFFECTS_H
#define XWA_REMASTER_EFFECTS_H

/* The warheads' trails, drawn from the snapshot as depth-tested PMA quads,
 * and the view conversion they use. The particles are the effects' own
 * (effect_layers.h). */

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

typedef struct XwaRemasterTrails XwaRemasterTrails;

XwaRemasterTrails* XwaRemasterTrails_Create(void);
void XwaRemasterTrails_Destroy(XwaRemasterTrails* trails);

/* Resolve assets and build all ribbon quads before any render pass opens. */
void XwaRemasterTrails_Prepare(XwaRemasterTrails* trails, AeronCommandBuffer* cmd,
							   const XwaSnapshot* snapshot, XwaRemasterAssets* assets,
							   const XwaRemasterEffectView* view);

/* Main flight submits every validated owner in the active region. CMD uses
 * the owner-specific form after its existing visibility/source gates. */
void XwaRemasterTrails_SubmitRegion(const XwaRemasterTrails* trails, AeronScene3D* scene, uint8_t region);
void XwaRemasterTrails_SubmitOwner(const XwaRemasterTrails* trails, AeronScene3D* scene, uint16_t owner_slot,
								   uint16_t owner_signature);

#ifdef __cplusplus
}
#endif

#endif /* XWA_REMASTER_EFFECTS_H */
