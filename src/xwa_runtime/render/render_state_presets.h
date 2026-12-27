#ifndef XWA_RUNTIME_RENDER_RENDER_STATE_PRESETS_H
#define XWA_RUNTIME_RENDER_RENDER_STATE_PRESETS_H

/* Sets the g_d3dRenderState* values that Renderer_InitD3DDevice sets in the
   original game. The port needs them without a Direct3D device. */
void XwaRenderStatePresets_Init(void);

#endif
