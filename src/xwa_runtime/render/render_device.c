#include "xwa_runtime/render/render_device.h"

#include "xwa/render/renderer.h"

/* The device capabilities that the port reports. */
static Std3DDevice g_portStd3DDevice = {
	{
		1, 1, 1, 1, 1, 0, 1, 0, 1, 1, { 0 }, 0, 0, 0, 0, 0, 4096, 4096, 0x10000, 256, 6, { 0 },
	},
};

void XwaRenderDevice_Init(void) { g_pStd3DCurDevice = &g_portStd3DDevice; }
