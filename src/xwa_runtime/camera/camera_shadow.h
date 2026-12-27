#ifndef XWA_RUNTIME_CAMERA_SHADOW_H
#define XWA_RUNTIME_CAMERA_SHADOW_H

#include "xwa/flight/object/object.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* A double-precision copy (the shadow) of the camera basis. Every frame, the
   game builds the Q15 camera matrix from a chain of rotations that each
   truncate. The result is off in its last few bits, and the error changes with
   each pan step. The renderer rotates an object about its model origin and
   applies the view translation in a separate step, so this camera error moves
   each vertex by the error times its distance from the model origin. On huge
   models (the Azzameen platform, capital ships) whole surfaces jump by many
   pixels while the camera pans. The shadow builds the same rotation chain in
   double precision from the same angles, which gives a smooth camera matrix for
   rendering. The Q15 matrix doesn't change. Each shadow keeps a copy of the
   exact Q15 matrix that was published with it, and code uses the shadow only
   while that copy still matches g_camMat. Temporary viewport cameras save and
   restore the whole shadow state, and also the legacy float view matrix, which
   other code can write directly. */

/* The camera builders of flight_view.c call these with the angles that they
   use for the Q15 matrix. Begin starts the shadow with the orientation of the
   object, as the camera sees it. */
void XwaCameraShadow_Begin(int16_t rollQ16, int16_t pitchQ16, int16_t yawQ16, int angle25Q16,
						   ObjectRecord* objRecord);
/* Turns the shadow about its right axis by `pitchQ16`, then about the down
   axis that it had before that by `yawQ16`. */
void XwaCameraShadow_Turn(int16_t pitchQ16, int16_t yawQ16);
/* Publishes the shadow for the current g_camMat, and writes g_viewMtx from it. */
void XwaCameraShadow_Store(void);

/* Fix for wobbling geometry: while the double-precision camera shadow still
   matches g_camMat exactly, build the float matrix from the shadow instead
   of the truncated Q15 product. The camera's rounding error, which changes
   every frame, then can't move models that are far from their origin. The
   rows are in the same (R0, R2, R1) order as the integer matrix above. When
   another camera wrote g_camMat, the match fails and the floats computed
   from the integers above stay. */
void XwaCameraShadow_ComputeObjectViewMatrix(void);

/* The camera rows for rendering: the shadow if it belongs to the current
   camera, or the Q15 matrix. */
void XwaCameraShadow_CopyRows(float rows[9]);

void XwaCameraShadow_SaveForViewport(void);
void XwaCameraShadow_RestoreForViewport(void);

#ifdef __cplusplus
}
#endif

#endif
