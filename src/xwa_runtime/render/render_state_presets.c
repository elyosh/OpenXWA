#include "xwa_runtime/render/render_state_presets.h"

#include "xwa/render/renderer.h"

void XwaRenderStatePresets_Init(void) {
	int filterFlags = g_bilinearEnabled ? 0x180 : 0;

	g_d3dRenderStatePreset0_unused = g_d3dRenderStateDefaultFlags[0] + filterFlags;
	g_d3dRenderStateUntexturedFace = g_d3dRenderStateDefaultFlags[1] + filterFlags;
	g_d3dRenderStateDeferredAlphaMesh = g_d3dRenderStateDefaultFlags[2] + filterFlags;
	g_d3dRenderStateTexturedMesh = g_d3dRenderStateDefaultFlags[3] + filterFlags;
	g_d3dRenderStateMeshPass2 = g_d3dRenderStateDefaultFlags[4] + filterFlags;
	g_d3dRenderStateMultiTextureMesh = g_d3dRenderStateDefaultFlags[5] + filterFlags;
	g_d3dRenderStateGlowQuad = g_d3dRenderStateDefaultFlags[6] + filterFlags;
	g_d3dRenderStatePreset7_unused = g_d3dRenderStateDefaultFlags[7];
}
