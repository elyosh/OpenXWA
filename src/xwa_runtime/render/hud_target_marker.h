#ifndef XWA_RUNTIME_RENDER_HUD_TARGET_MARKER_H
#define XWA_RUNTIME_RENDER_HUD_TARGET_MARKER_H

/* The small square that marks the targeted component in the target display.
 *
 * The original game locks the flight surface and draws the square with the
 * CPU. In the port, that would copy the picture back from the GPU in every
 * frame that shows the marker. So the port draws the same square with the
 * GPU. */

#ifdef __cplusplus
extern "C" {
#endif

/* Draws the outline of a 4x4 square, one pixel thick. `x` and `y` are the top
   left corner in the flight viewport, and `colorIdx` is an index in the
   flight palette. Parts outside the viewport are cut off. */
void XwaHudTargetMarker_Draw(int x, int y, int colorIdx);

#ifdef __cplusplus
}
#endif

#endif
