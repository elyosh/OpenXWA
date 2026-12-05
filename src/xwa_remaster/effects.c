#include "xwa_remaster/effects.h"

#include <math.h>
#include <string.h>

void XwaRemasterEffectView_Main(XwaRemasterEffectView* out, const XwaRemasterFlightView* view,
								const float world_to_eye[9]) {
	memset(out, 0, sizeof *out);
	memcpy(out->origin_world, view->origin_world, sizeof out->origin_world);
	memcpy(out->world_to_eye, world_to_eye, sizeof out->world_to_eye);
	/* Inverse of the orthonormal world-to-eye rows. */
	for (int r = 0; r < 3; r++)
		for (int c = 0; c < 3; c++)
			out->eye_to_scene[r * 3 + c] = world_to_eye[c * 3 + r];
	memcpy(out->scene_origin, view->camera.pos, sizeof out->scene_origin);
	/* The eye is at the camera, which is away from the origin in a view
	 * built at another camera's origin, such as the previous frame's. */
	for (int r = 0; r < 3; r++)
		out->origin_eye[r] =
			-(world_to_eye[r * 3] * view->camera.pos[0] + world_to_eye[r * 3 + 1] * view->camera.pos[1] +
			  world_to_eye[r * 3 + 2] * view->camera.pos[2]);
	out->focal_x_px = 0.5f * (float)view->viewport.width / tanf(view->camera.h_half_rad);
	out->focal_y_px = 0.5f * (float)view->viewport.height / tanf(view->camera.v_half_rad);
	/* The effects' classic sizes come from the classic projection. */
	out->classic_pixel_scale = view->projection_pixel_scale;
	out->near_z = view->camera.near_z;
}

void XwaRemasterEffectView_EyeLocal(XwaRemasterEffectView* out, const int32_t origin_world[3],
									const float origin_eye[3], const float world_to_eye[9],
									const AeronSceneCamera* camera, float classic_pixel_scale) {
	memset(out, 0, sizeof *out);
	memcpy(out->origin_world, origin_world, sizeof out->origin_world);
	if (origin_eye)
		memcpy(out->origin_eye, origin_eye, sizeof out->origin_eye);
	memcpy(out->world_to_eye, world_to_eye, sizeof out->world_to_eye);
	out->eye_to_scene[0] = out->eye_to_scene[4] = out->eye_to_scene[8] = 1.0f;
	const int width = camera->viewport.width > 0 ? camera->viewport.width : 1;
	const int height = camera->viewport.height > 0 ? camera->viewport.height : 1;
	out->focal_x_px = 0.5f * (float)width / tanf(camera->h_half_rad);
	out->focal_y_px = 0.5f * (float)height / tanf(camera->v_half_rad);
	out->classic_pixel_scale = classic_pixel_scale;
	out->near_z = camera->near_z;
}
