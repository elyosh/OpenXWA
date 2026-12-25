#include "xwa_runtime/render/hud_target_marker.h"

#include "xwa/render/renderer.h"
#include "xwa/render/renderer_internal.h"

#define MARKER_SIZE 4
#define MARKER_EDGE_COUNT 4

typedef struct MarkerEdge {
	int left;
	int top;
	int right;
	int bottom;
} MarkerEdge;

static void XwaHudTargetMarker_FlushBatch(void) {
	if (g_d3dVertexCount == 0 && g_d3dIndexCount == 0) {
		return;
	}
	std3D_LockExecuteBuffer();
	std3D_AddVertices(g_flightVertexBuffer, g_d3dVertexCount);
	std3D_BeginInstructions();
	std3D_AddTriangles(g_triBuffer, (unsigned int)g_d3dIndexCount);
	std3D_ExecuteBuffer();
	g_d3dIndexCount = 0;
	g_d3dVertexCount = 0;
}

static void XwaHudTargetMarker_AddEdge(const MarkerEdge* edge, uint32_t color) {
	const int left = edge->left > 0 ? edge->left : 0;
	const int top = edge->top > 0 ? edge->top : 0;
	const int right = edge->right < g_flightVpWidth ? edge->right : g_flightVpWidth;
	const int bottom = edge->bottom < g_flightVpHeight ? edge->bottom : g_flightVpHeight;
	const int first = g_d3dVertexCount;
	D3DTLVERTEX* verts = &g_flightVertexBuffer[first];
	Std3DRenderTri* tris = &g_triBuffer[g_d3dIndexCount];

	if (left >= right || top >= bottom) {
		return;
	}

	for (int i = 0; i < 4; ++i) {
		verts[i].sx = g_flightVpOriginX + (float)(i == 1 || i == 2 ? right : left);
		verts[i].sy = g_flightVpOriginY + (float)(i >= 2 ? bottom : top);
		verts[i].sz = 1.0f;
		verts[i].rhw = 1.0f;
		verts[i].tu = 0.0f;
		verts[i].tv = 0.0f;
		verts[i].color = color;
		verts[i].specular = 0;
	}
	for (int i = 0; i < 2; ++i) {
		tris[i].v0 = first;
		tris[i].v1 = first + i + 1;
		tris[i].v2 = first + i + 2;
		tris[i].texture = NULL;
		tris[i].flags = 0x8000;
	}
	g_d3dVertexCount += 4;
	g_d3dIndexCount += 2;
}

void XwaHudTargetMarker_Draw(int x, int y, int colorIdx) {
	const int right = x + MARKER_SIZE;
	const int bottom = y + MARKER_SIZE;
	const MarkerEdge edges[MARKER_EDGE_COUNT] = {
		{ x, y, right, y + 1 },
		{ x, bottom - 1, right, bottom },
		{ x, y + 1, x + 1, bottom - 1 },
		{ right - 1, y + 1, right, bottom - 1 },
	};
	/* The palette components have 6 bits. */
	const RgbTriplet* rgb = &g_swPalette[colorIdx];
	const uint32_t color =
		0xFF000000u | ((uint32_t)rgb->r << 18) | ((uint32_t)rgb->g << 10) | ((uint32_t)rgb->b << 2);

	if (g_d3dVertexCount + 4 * MARKER_EDGE_COUNT > g_maxBatchVerts ||
		g_d3dIndexCount + 2 * MARKER_EDGE_COUNT > g_maxBatchTris) {
		XwaHudTargetMarker_FlushBatch();
	}
	for (int i = 0; i < MARKER_EDGE_COUNT; ++i) {
		XwaHudTargetMarker_AddEdge(&edges[i], color);
	}
	XwaHudTargetMarker_FlushBatch();
}
