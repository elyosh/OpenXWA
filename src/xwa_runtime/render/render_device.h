#ifndef XWA_RUNTIME_RENDER_RENDER_DEVICE_H
#define XWA_RUNTIME_RENDER_RENDER_DEVICE_H

/* Sets g_pStd3DCurDevice, which std3D_CreateDevice sets in the original game.
   The port has no Direct3D device, but the recovered code reads the device's
   capabilities. Call it before any other rendering code. */
void XwaRenderDevice_Init(void);

#endif
