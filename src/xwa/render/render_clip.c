#include "xwa/render/renderer_internal.h"

extern const float g_renderZeroFloat;
extern const float g_renderUnitFloat;

// GLOBAL: XWA 0x5A94F8
const float g_renderNegUnitFloat = -1.0f;

// FUNCTION: XWA 0x444030
void RenderClip_ClipPolyTop(int prevVert, int curVert, ProjVertex* vertBuf) {
	ProjVertex* prev;
	ProjVertex* cur;
	int attrCount;
	int attrIdx;
	int outIdx;

	prev = &vertBuf[prevVert];
	cur = &vertBuf[curVert];
	attrCount = prev->extraLayerUVCount;
	g_clipPrevSy = prev->sy;
	g_clipCurSy = cur->sy;
	if (g_clipPrevSy < g_renderZeroFloat) {
		if (g_clipCurSy < g_renderZeroFloat) {
			return;
		}

		g_clipOccurred = 1;
		outIdx = g_clipVertCursor++;
		g_clipPrevSx = prev->sx;
		g_clipCurSx = cur->sx;
		g_clipPrevTu = prev->tu;
		g_clipCurTu = cur->tu;
		g_clipPrevTv = prev->tv;
		g_clipCurTv = cur->tv;
		g_clipPrevW = prev->w;
		g_clipCurW = cur->w;
		g_clipPrevColor0 = prev->litColor[0];
		g_clipCurColor0 = cur->litColor[0];
		g_clipPrevColor1 = prev->litColor[1];
		g_clipCurColor1 = cur->litColor[1];
		g_clipPrevColor2 = prev->litColor[2];
		g_clipCurColor2 = cur->litColor[2];
		g_clipPrevColor3 = prev->litColor[3];
		g_clipCurColor3 = cur->litColor[3];
		g_clipDeltaSx = g_clipCurSx - g_clipPrevSx;
		g_clipDeltaSy = g_clipCurSy - g_clipPrevSy;
		g_clipDeltaColor0 = g_clipCurColor0 - g_clipPrevColor0;
		g_clipDeltaColor1 = g_clipCurColor1 - g_clipPrevColor1;
		g_clipDeltaColor2 = g_clipCurColor2 - g_clipPrevColor2;
		g_clipDeltaColor3 = g_clipCurColor3 - g_clipPrevColor3;
		g_clipDeltaTu = g_clipCurTu - g_clipPrevTu;
		g_clipDeltaTv = g_clipCurTv - g_clipPrevTv;
		g_clipScreenDenom = g_clipCurW - g_clipPrevW;
		g_clipPrevSy = -g_clipPrevSy;
		for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
			g_clipAttrPrev0[attrIdx] = prev->extraLayerUVs[attrIdx].u;
			g_clipAttrCur0[attrIdx] = cur->extraLayerUVs[attrIdx].u;
			g_clipAttrDelta0[attrIdx] = g_clipAttrCur0[attrIdx] - g_clipAttrPrev0[attrIdx];
			g_clipAttrPrev1[attrIdx] = prev->extraLayerUVs[attrIdx].v;
			g_clipAttrCur1[attrIdx] = cur->extraLayerUVs[attrIdx].v;
			g_clipAttrDelta1[attrIdx] = g_clipAttrCur1[attrIdx] - g_clipAttrPrev1[attrIdx];
		}
		if (g_clipPrevSy < g_clipCurSy) {
			g_clipPrevSy = g_clipPrevSy / g_clipDeltaSy;
			vertBuf[outIdx].sx = g_clipDeltaSx * g_clipPrevSy + g_clipPrevSx;
			vertBuf[outIdx].litColor[0] = g_clipDeltaColor0 * g_clipPrevSy + g_clipPrevColor0;
			vertBuf[outIdx].litColor[1] = g_clipDeltaColor1 * g_clipPrevSy + g_clipPrevColor1;
			vertBuf[outIdx].litColor[2] = g_clipDeltaColor2 * g_clipPrevSy + g_clipPrevColor2;
			vertBuf[outIdx].litColor[3] = g_clipDeltaColor3 * g_clipPrevSy + g_clipPrevColor3;
			vertBuf[outIdx].w = g_clipScreenDenom * g_clipPrevSy + g_clipPrevW;
			vertBuf[outIdx].extraLayerUVCount = prev->extraLayerUVCount;
			if ((g_clipScreenDenom > g_renderZeroFloat ? g_clipScreenDenom : -g_clipScreenDenom) >=
				0.00001f) {
				g_clipCurW = g_projScale / g_clipCurW;
				g_clipPrevW = g_projScale / g_clipPrevW;
				g_clipScreenDenom = g_clipCurW - g_clipPrevW;
				g_clipCurW = (g_projScale / vertBuf[outIdx].w - g_clipPrevW) / g_clipScreenDenom;
				vertBuf[outIdx].tu = g_clipDeltaTu * g_clipCurW + g_clipPrevTu;
				vertBuf[outIdx].tv = g_clipDeltaTv * g_clipCurW + g_clipPrevTv;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrDelta0[attrIdx] * g_clipCurW + g_clipAttrPrev0[attrIdx];
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrDelta1[attrIdx] * g_clipCurW + g_clipAttrPrev1[attrIdx];
				}
			} else {
				vertBuf[outIdx].tu = g_clipDeltaTu * g_clipPrevSy + g_clipPrevTu;
				vertBuf[outIdx].tv = g_clipDeltaTv * g_clipPrevSy + g_clipPrevTv;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrDelta0[attrIdx] * g_clipPrevSy + g_clipAttrPrev0[attrIdx];
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrDelta1[attrIdx] * g_clipPrevSy + g_clipAttrPrev1[attrIdx];
				}
			}
		} else {
			g_clipCurSy = g_clipCurSy / g_clipDeltaSy;
			vertBuf[outIdx].sx = g_clipCurSx - g_clipDeltaSx * g_clipCurSy;
			vertBuf[outIdx].litColor[0] = g_clipCurColor0 - g_clipDeltaColor0 * g_clipCurSy;
			vertBuf[outIdx].litColor[1] = g_clipCurColor1 - g_clipDeltaColor1 * g_clipCurSy;
			vertBuf[outIdx].litColor[2] = g_clipCurColor2 - g_clipDeltaColor2 * g_clipCurSy;
			vertBuf[outIdx].litColor[3] = g_clipCurColor3 - g_clipDeltaColor3 * g_clipCurSy;
			vertBuf[outIdx].w = g_clipCurW - g_clipScreenDenom * g_clipCurSy;
			vertBuf[outIdx].extraLayerUVCount = prev->extraLayerUVCount;
			if ((g_clipScreenDenom > g_renderZeroFloat ? g_clipScreenDenom : -g_clipScreenDenom) >=
				0.00001f) {
				g_clipPrevW = g_projScale / g_clipPrevW;
				g_clipCurW = g_projScale / g_clipCurW;
				g_clipScreenDenom = g_clipPrevW - g_clipCurW;
				g_clipPrevW = (g_projScale / vertBuf[outIdx].w - g_clipCurW) / g_clipScreenDenom;
				vertBuf[outIdx].tu = g_clipCurTu - g_clipDeltaTu * g_clipPrevW;
				vertBuf[outIdx].tv = g_clipCurTv - g_clipDeltaTv * g_clipPrevW;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrCur0[attrIdx] - g_clipAttrDelta0[attrIdx] * g_clipPrevW;
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrCur1[attrIdx] - g_clipAttrDelta1[attrIdx] * g_clipPrevW;
				}
			} else {
				vertBuf[outIdx].tu = g_clipCurTu - g_clipDeltaTu * g_clipCurSy;
				vertBuf[outIdx].tv = g_clipCurTv - g_clipDeltaTv * g_clipCurSy;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrCur0[attrIdx] - g_clipAttrDelta0[attrIdx] * g_clipCurSy;
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrCur1[attrIdx] - g_clipAttrDelta1[attrIdx] * g_clipCurSy;
				}
			}
		}
		vertBuf[outIdx].sy = 0.0f;
		g_clipIdxB[g_clipCountB] = outIdx;
		g_clipCountB++;
		g_clipIdxB[g_clipCountB] = curVert;
		g_clipCountB++;
	} else if (g_clipCurSy < g_renderZeroFloat) {
		g_clipOccurred = 1;
		outIdx = g_clipVertCursor++;
		g_clipPrevSx = prev->sx;
		g_clipCurSx = cur->sx;
		g_clipPrevColor0 = prev->litColor[0];
		g_clipCurColor0 = cur->litColor[0];
		g_clipPrevColor1 = prev->litColor[1];
		g_clipCurColor1 = cur->litColor[1];
		g_clipPrevColor2 = prev->litColor[2];
		g_clipCurColor2 = cur->litColor[2];
		g_clipPrevColor3 = prev->litColor[3];
		g_clipCurColor3 = cur->litColor[3];
		g_clipPrevTu = prev->tu;
		g_clipCurTu = cur->tu;
		g_clipPrevTv = prev->tv;
		g_clipCurTv = cur->tv;
		g_clipPrevW = prev->w;
		g_clipCurW = cur->w;
		g_clipDeltaSx = g_clipCurSx - g_clipPrevSx;
		g_clipDeltaSy = g_clipCurSy - g_clipPrevSy;
		g_clipDeltaColor0 = g_clipCurColor0 - g_clipPrevColor0;
		g_clipDeltaColor1 = g_clipCurColor1 - g_clipPrevColor1;
		g_clipDeltaColor2 = g_clipCurColor2 - g_clipPrevColor2;
		g_clipDeltaColor3 = g_clipCurColor3 - g_clipPrevColor3;
		g_clipDeltaTu = g_clipCurTu - g_clipPrevTu;
		g_clipDeltaTv = g_clipCurTv - g_clipPrevTv;
		g_clipScreenDenom = g_clipCurW - g_clipPrevW;
		g_clipCurSy = -g_clipCurSy;
		for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
			g_clipAttrPrev0[attrIdx] = prev->extraLayerUVs[attrIdx].u;
			g_clipAttrCur0[attrIdx] = cur->extraLayerUVs[attrIdx].u;
			g_clipAttrDelta0[attrIdx] = g_clipAttrCur0[attrIdx] - g_clipAttrPrev0[attrIdx];
			g_clipAttrPrev1[attrIdx] = prev->extraLayerUVs[attrIdx].v;
			g_clipAttrCur1[attrIdx] = cur->extraLayerUVs[attrIdx].v;
			g_clipAttrDelta1[attrIdx] = g_clipAttrCur1[attrIdx] - g_clipAttrPrev1[attrIdx];
		}
		if (g_clipPrevSy < g_clipCurSy) {
			g_clipPrevSy = g_clipPrevSy / g_clipDeltaSy;
			vertBuf[outIdx].sx = g_clipPrevSx - g_clipDeltaSx * g_clipPrevSy;
			vertBuf[outIdx].litColor[0] = g_clipPrevColor0 - g_clipDeltaColor0 * g_clipPrevSy;
			vertBuf[outIdx].litColor[1] = g_clipPrevColor1 - g_clipDeltaColor1 * g_clipPrevSy;
			vertBuf[outIdx].litColor[2] = g_clipPrevColor2 - g_clipDeltaColor2 * g_clipPrevSy;
			vertBuf[outIdx].litColor[3] = g_clipPrevColor3 - g_clipDeltaColor3 * g_clipPrevSy;
			vertBuf[outIdx].w = g_clipPrevW - g_clipScreenDenom * g_clipPrevSy;
			vertBuf[outIdx].extraLayerUVCount = prev->extraLayerUVCount;
			if ((g_clipScreenDenom > g_renderZeroFloat ? g_clipScreenDenom : -g_clipScreenDenom) >=
				0.00001f) {
				g_clipCurW = g_projScale / g_clipCurW;
				g_clipPrevW = g_projScale / g_clipPrevW;
				g_clipScreenDenom = g_clipCurW - g_clipPrevW;
				g_clipCurW = (g_projScale / vertBuf[outIdx].w - g_clipPrevW) / g_clipScreenDenom;
				vertBuf[outIdx].tu = g_clipDeltaTu * g_clipCurW + g_clipPrevTu;
				vertBuf[outIdx].tv = g_clipDeltaTv * g_clipCurW + g_clipPrevTv;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrDelta0[attrIdx] * g_clipCurW + g_clipAttrPrev0[attrIdx];
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrDelta1[attrIdx] * g_clipCurW + g_clipAttrPrev1[attrIdx];
				}
			} else {
				vertBuf[outIdx].tu = g_clipPrevTu - g_clipDeltaTu * g_clipPrevSy;
				vertBuf[outIdx].tv = g_clipPrevTv - g_clipDeltaTv * g_clipPrevSy;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrPrev0[attrIdx] - g_clipAttrDelta0[attrIdx] * g_clipPrevSy;
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrPrev1[attrIdx] - g_clipAttrDelta1[attrIdx] * g_clipPrevSy;
				}
			}
		} else {
			g_clipCurSy = g_clipCurSy / g_clipDeltaSy;
			vertBuf[outIdx].sx = g_clipDeltaSx * g_clipCurSy + g_clipCurSx;
			vertBuf[outIdx].litColor[0] = g_clipDeltaColor0 * g_clipCurSy + g_clipCurColor0;
			vertBuf[outIdx].litColor[1] = g_clipDeltaColor1 * g_clipCurSy + g_clipCurColor1;
			vertBuf[outIdx].litColor[2] = g_clipDeltaColor2 * g_clipCurSy + g_clipCurColor2;
			vertBuf[outIdx].litColor[3] = g_clipDeltaColor3 * g_clipCurSy + g_clipCurColor3;
			vertBuf[outIdx].w = g_clipScreenDenom * g_clipCurSy + g_clipCurW;
			vertBuf[outIdx].extraLayerUVCount = prev->extraLayerUVCount;
			if ((g_clipScreenDenom > g_renderZeroFloat ? g_clipScreenDenom : -g_clipScreenDenom) >=
				0.00001f) {
				g_clipPrevW = g_projScale / g_clipPrevW;
				g_clipCurW = g_projScale / g_clipCurW;
				g_clipScreenDenom = g_clipPrevW - g_clipCurW;
				g_clipPrevW = (g_projScale / vertBuf[outIdx].w - g_clipCurW) / g_clipScreenDenom;
				vertBuf[outIdx].tu = g_clipCurTu - g_clipDeltaTu * g_clipPrevW;
				vertBuf[outIdx].tv = g_clipCurTv - g_clipDeltaTv * g_clipPrevW;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrCur0[attrIdx] - g_clipAttrDelta0[attrIdx] * g_clipPrevW;
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrCur1[attrIdx] - g_clipAttrDelta1[attrIdx] * g_clipPrevW;
				}
			} else {
				vertBuf[outIdx].tu = g_clipDeltaTu * g_clipCurSy + g_clipCurTu;
				vertBuf[outIdx].tv = g_clipDeltaTv * g_clipCurSy + g_clipCurTv;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrDelta0[attrIdx] * g_clipCurSy + g_clipAttrCur0[attrIdx];
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrDelta1[attrIdx] * g_clipCurSy + g_clipAttrCur1[attrIdx];
				}
			}
		}
		vertBuf[outIdx].sy = 0.0f;
		g_clipIdxB[g_clipCountB] = outIdx;
		g_clipCountB++;
	} else {
		g_clipIdxB[g_clipCountB] = curVert;
		g_clipCountB++;
	}
}

// FUNCTION: XWA 0x444DF0
void RenderClip_ClipPolyBottom(int prevVert, int curVert, ProjVertex* vertBuf) {
	ProjVertex* prev;
	ProjVertex* cur;
	int attrCount;
	int attrIdx;
	int outIdx;
	float maxY;

	prev = &vertBuf[prevVert];
	cur = &vertBuf[curVert];
	attrCount = prev->extraLayerUVCount;
	g_clipPrevSy = prev->sy;
	g_clipCurSy = cur->sy;
	maxY = (float)g_flightVpMaxY;
	if (g_clipPrevSy > maxY) {
		if (g_clipCurSy > maxY) {
			return;
		}

		g_clipOccurred = 1;
		outIdx = g_clipVertCursor++;
		g_clipPrevSx = prev->sx;
		g_clipCurSx = cur->sx;
		g_clipPrevTu = prev->tu;
		g_clipCurTu = cur->tu;
		g_clipPrevTv = prev->tv;
		g_clipCurTv = cur->tv;
		g_clipPrevW = prev->w;
		g_clipCurW = cur->w;
		g_clipPrevColor0 = prev->litColor[0];
		g_clipCurColor0 = cur->litColor[0];
		g_clipPrevColor1 = prev->litColor[1];
		g_clipCurColor1 = cur->litColor[1];
		g_clipPrevColor2 = prev->litColor[2];
		g_clipCurColor2 = cur->litColor[2];
		g_clipPrevColor3 = prev->litColor[3];
		g_clipCurColor3 = cur->litColor[3];
		g_clipDeltaSx = g_clipCurSx - g_clipPrevSx;
		g_clipDeltaSy = g_clipCurSy - g_clipPrevSy;
		g_clipDeltaColor0 = g_clipCurColor0 - g_clipPrevColor0;
		g_clipDeltaColor1 = g_clipCurColor1 - g_clipPrevColor1;
		g_clipDeltaColor2 = g_clipCurColor2 - g_clipPrevColor2;
		g_clipDeltaColor3 = g_clipCurColor3 - g_clipPrevColor3;
		g_clipDeltaTu = g_clipCurTu - g_clipPrevTu;
		g_clipDeltaTv = g_clipCurTv - g_clipPrevTv;
		g_clipScreenDenom = g_clipCurW - g_clipPrevW;
		g_clipPrevSy = g_clipPrevSy - maxY;
		g_clipCurSy = maxY - g_clipCurSy;
		for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
			g_clipAttrPrev0[attrIdx] = prev->extraLayerUVs[attrIdx].u;
			g_clipAttrCur0[attrIdx] = cur->extraLayerUVs[attrIdx].u;
			g_clipAttrDelta0[attrIdx] = g_clipAttrCur0[attrIdx] - g_clipAttrPrev0[attrIdx];
			g_clipAttrPrev1[attrIdx] = prev->extraLayerUVs[attrIdx].v;
			g_clipAttrCur1[attrIdx] = cur->extraLayerUVs[attrIdx].v;
			g_clipAttrDelta1[attrIdx] = g_clipAttrCur1[attrIdx] - g_clipAttrPrev1[attrIdx];
		}
		if (g_clipPrevSy < g_clipCurSy) {
			g_clipPrevSy = g_clipPrevSy / g_clipDeltaSy;
			vertBuf[outIdx].sx = g_clipPrevSx - g_clipDeltaSx * g_clipPrevSy;
			vertBuf[outIdx].litColor[0] = g_clipPrevColor0 - g_clipDeltaColor0 * g_clipPrevSy;
			vertBuf[outIdx].litColor[1] = g_clipPrevColor1 - g_clipDeltaColor1 * g_clipPrevSy;
			vertBuf[outIdx].litColor[2] = g_clipPrevColor2 - g_clipDeltaColor2 * g_clipPrevSy;
			vertBuf[outIdx].litColor[3] = g_clipPrevColor3 - g_clipDeltaColor3 * g_clipPrevSy;
			vertBuf[outIdx].w = g_clipPrevW - g_clipScreenDenom * g_clipPrevSy;
			vertBuf[outIdx].extraLayerUVCount = prev->extraLayerUVCount;
			if ((g_clipScreenDenom > g_renderZeroFloat ? g_clipScreenDenom : -g_clipScreenDenom) >=
				0.00001f) {
				g_clipCurW = g_projScale / g_clipCurW;
				g_clipPrevW = g_projScale / g_clipPrevW;
				g_clipScreenDenom = g_clipCurW - g_clipPrevW;
				g_clipCurW = (g_projScale / vertBuf[outIdx].w - g_clipPrevW) / g_clipScreenDenom;
				vertBuf[outIdx].tu = g_clipDeltaTu * g_clipCurW + g_clipPrevTu;
				vertBuf[outIdx].tv = g_clipDeltaTv * g_clipCurW + g_clipPrevTv;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrDelta0[attrIdx] * g_clipCurW + g_clipAttrPrev0[attrIdx];
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrDelta1[attrIdx] * g_clipCurW + g_clipAttrPrev1[attrIdx];
				}
			} else {
				vertBuf[outIdx].tu = g_clipPrevTu - g_clipDeltaTu * g_clipPrevSy;
				vertBuf[outIdx].tv = g_clipPrevTv - g_clipDeltaTv * g_clipPrevSy;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrPrev0[attrIdx] - g_clipAttrDelta0[attrIdx] * g_clipPrevSy;
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrPrev1[attrIdx] - g_clipAttrDelta1[attrIdx] * g_clipPrevSy;
				}
			}
		} else {
			g_clipCurSy = g_clipCurSy / g_clipDeltaSy;
			vertBuf[outIdx].sx = g_clipDeltaSx * g_clipCurSy + g_clipCurSx;
			vertBuf[outIdx].litColor[0] = g_clipDeltaColor0 * g_clipCurSy + g_clipCurColor0;
			vertBuf[outIdx].litColor[1] = g_clipDeltaColor1 * g_clipCurSy + g_clipCurColor1;
			vertBuf[outIdx].litColor[2] = g_clipDeltaColor2 * g_clipCurSy + g_clipCurColor2;
			vertBuf[outIdx].litColor[3] = g_clipDeltaColor3 * g_clipCurSy + g_clipCurColor3;
			vertBuf[outIdx].w = g_clipScreenDenom * g_clipCurSy + g_clipCurW;
			vertBuf[outIdx].extraLayerUVCount = prev->extraLayerUVCount;
			if ((g_clipScreenDenom > g_renderZeroFloat ? g_clipScreenDenom : -g_clipScreenDenom) >=
				0.00001f) {
				g_clipPrevW = g_projScale / g_clipPrevW;
				g_clipCurW = g_projScale / g_clipCurW;
				g_clipScreenDenom = g_clipPrevW - g_clipCurW;
				g_clipPrevW = (g_projScale / vertBuf[outIdx].w - g_clipCurW) / g_clipScreenDenom;
				vertBuf[outIdx].tu = g_clipCurTu - g_clipDeltaTu * g_clipPrevW;
				vertBuf[outIdx].tv = g_clipCurTv - g_clipDeltaTv * g_clipPrevW;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrCur0[attrIdx] - g_clipAttrDelta0[attrIdx] * g_clipPrevW;
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrCur1[attrIdx] - g_clipAttrDelta1[attrIdx] * g_clipPrevW;
				}
			} else {
				vertBuf[outIdx].tu = g_clipDeltaTu * g_clipCurSy + g_clipCurTu;
				vertBuf[outIdx].tv = g_clipDeltaTv * g_clipCurSy + g_clipCurTv;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrDelta0[attrIdx] * g_clipCurSy + g_clipAttrCur0[attrIdx];
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrDelta1[attrIdx] * g_clipCurSy + g_clipAttrCur1[attrIdx];
				}
			}
		}
		vertBuf[outIdx].sy = (float)g_flightVpMaxY;
		g_clipIdxA[g_clipCountA] = outIdx;
		g_clipCountA++;
		g_clipIdxA[g_clipCountA] = curVert;
		g_clipCountA++;
	} else if (g_clipCurSy > maxY) {
		g_clipOccurred = 1;
		outIdx = g_clipVertCursor++;
		g_clipPrevSx = prev->sx;
		g_clipCurSx = cur->sx;
		g_clipPrevTu = prev->tu;
		g_clipCurTu = cur->tu;
		g_clipPrevTv = prev->tv;
		g_clipCurTv = cur->tv;
		g_clipPrevW = prev->w;
		g_clipCurW = cur->w;
		g_clipPrevColor0 = prev->litColor[0];
		g_clipCurColor0 = cur->litColor[0];
		g_clipPrevColor1 = prev->litColor[1];
		g_clipCurColor1 = cur->litColor[1];
		g_clipPrevColor2 = prev->litColor[2];
		g_clipCurColor2 = cur->litColor[2];
		g_clipPrevColor3 = prev->litColor[3];
		g_clipCurColor3 = cur->litColor[3];
		g_clipDeltaSx = g_clipCurSx - g_clipPrevSx;
		g_clipDeltaSy = g_clipCurSy - g_clipPrevSy;
		g_clipDeltaColor0 = g_clipCurColor0 - g_clipPrevColor0;
		g_clipDeltaColor1 = g_clipCurColor1 - g_clipPrevColor1;
		g_clipDeltaColor2 = g_clipCurColor2 - g_clipPrevColor2;
		g_clipDeltaColor3 = g_clipCurColor3 - g_clipPrevColor3;
		g_clipDeltaTu = g_clipCurTu - g_clipPrevTu;
		g_clipDeltaTv = g_clipCurTv - g_clipPrevTv;
		g_clipScreenDenom = g_clipCurW - g_clipPrevW;
		g_clipPrevSy = maxY - g_clipPrevSy;
		g_clipCurSy = g_clipCurSy - maxY;
		for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
			g_clipAttrPrev0[attrIdx] = prev->extraLayerUVs[attrIdx].u;
			g_clipAttrCur0[attrIdx] = cur->extraLayerUVs[attrIdx].u;
			g_clipAttrDelta0[attrIdx] = g_clipAttrCur0[attrIdx] - g_clipAttrPrev0[attrIdx];
			g_clipAttrPrev1[attrIdx] = prev->extraLayerUVs[attrIdx].v;
			g_clipAttrCur1[attrIdx] = cur->extraLayerUVs[attrIdx].v;
			g_clipAttrDelta1[attrIdx] = g_clipAttrCur1[attrIdx] - g_clipAttrPrev1[attrIdx];
		}
		if (g_clipPrevSy < g_clipCurSy) {
			g_clipPrevSy = g_clipPrevSy / g_clipDeltaSy;
			vertBuf[outIdx].sx = g_clipDeltaSx * g_clipPrevSy + g_clipPrevSx;
			vertBuf[outIdx].litColor[0] = g_clipDeltaColor0 * g_clipPrevSy + g_clipPrevColor0;
			vertBuf[outIdx].litColor[1] = g_clipDeltaColor1 * g_clipPrevSy + g_clipPrevColor1;
			vertBuf[outIdx].litColor[2] = g_clipDeltaColor2 * g_clipPrevSy + g_clipPrevColor2;
			vertBuf[outIdx].litColor[3] = g_clipDeltaColor3 * g_clipPrevSy + g_clipPrevColor3;
			vertBuf[outIdx].w = g_clipScreenDenom * g_clipPrevSy + g_clipPrevW;
			vertBuf[outIdx].extraLayerUVCount = prev->extraLayerUVCount;
			if ((g_clipScreenDenom > g_renderZeroFloat ? g_clipScreenDenom : -g_clipScreenDenom) >=
				0.00001f) {
				g_clipCurW = g_projScale / g_clipCurW;
				g_clipPrevW = g_projScale / g_clipPrevW;
				g_clipScreenDenom = g_clipCurW - g_clipPrevW;
				g_clipCurW = (g_projScale / vertBuf[outIdx].w - g_clipPrevW) / g_clipScreenDenom;
				vertBuf[outIdx].tu = g_clipDeltaTu * g_clipCurW + g_clipPrevTu;
				vertBuf[outIdx].tv = g_clipDeltaTv * g_clipCurW + g_clipPrevTv;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrDelta0[attrIdx] * g_clipCurW + g_clipAttrPrev0[attrIdx];
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrDelta1[attrIdx] * g_clipCurW + g_clipAttrPrev1[attrIdx];
				}
			} else {
				vertBuf[outIdx].tu = g_clipDeltaTu * g_clipPrevSy + g_clipPrevTu;
				vertBuf[outIdx].tv = g_clipDeltaTv * g_clipPrevSy + g_clipPrevTv;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrDelta0[attrIdx] * g_clipPrevSy + g_clipAttrPrev0[attrIdx];
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrDelta1[attrIdx] * g_clipPrevSy + g_clipAttrPrev1[attrIdx];
				}
			}
		} else {
			g_clipCurSy = g_clipCurSy / g_clipDeltaSy;
			vertBuf[outIdx].sx = g_clipCurSx - g_clipDeltaSx * g_clipCurSy;
			vertBuf[outIdx].litColor[0] = g_clipCurColor0 - g_clipDeltaColor0 * g_clipCurSy;
			vertBuf[outIdx].litColor[1] = g_clipCurColor1 - g_clipDeltaColor1 * g_clipCurSy;
			vertBuf[outIdx].litColor[2] = g_clipCurColor2 - g_clipDeltaColor2 * g_clipCurSy;
			vertBuf[outIdx].litColor[3] = g_clipCurColor3 - g_clipDeltaColor3 * g_clipCurSy;
			vertBuf[outIdx].w = g_clipCurW - g_clipScreenDenom * g_clipCurSy;
			vertBuf[outIdx].extraLayerUVCount = prev->extraLayerUVCount;
			if ((g_clipScreenDenom > g_renderZeroFloat ? g_clipScreenDenom : -g_clipScreenDenom) >=
				0.00001f) {
				g_clipPrevW = g_projScale / g_clipPrevW;
				g_clipCurW = g_projScale / g_clipCurW;
				g_clipScreenDenom = g_clipPrevW - g_clipCurW;
				g_clipPrevW = (g_projScale / vertBuf[outIdx].w - g_clipCurW) / g_clipScreenDenom;
				vertBuf[outIdx].tu = g_clipCurTu - g_clipDeltaTu * g_clipPrevW;
				vertBuf[outIdx].tv = g_clipCurTv - g_clipDeltaTv * g_clipPrevW;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrCur0[attrIdx] - g_clipAttrDelta0[attrIdx] * g_clipPrevW;
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrCur1[attrIdx] - g_clipAttrDelta1[attrIdx] * g_clipPrevW;
				}
			} else {
				vertBuf[outIdx].tu = g_clipCurTu - g_clipDeltaTu * g_clipCurSy;
				vertBuf[outIdx].tv = g_clipCurTv - g_clipDeltaTv * g_clipCurSy;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrCur0[attrIdx] - g_clipAttrDelta0[attrIdx] * g_clipCurSy;
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrCur1[attrIdx] - g_clipAttrDelta1[attrIdx] * g_clipCurSy;
				}
			}
		}
		vertBuf[outIdx].sy = (float)g_flightVpMaxY;
		g_clipIdxA[g_clipCountA] = outIdx;
		g_clipCountA++;
	} else {
		g_clipIdxA[g_clipCountA] = curVert;
		g_clipCountA++;
	}
}

// FUNCTION: XWA 0x445C00
void RenderClip_ClipPolyLeft(int prevVert, int curVert, ProjVertex* vertBuf) {
	ProjVertex* prev;
	ProjVertex* cur;
	int attrCount;
	int attrIdx;
	int outIdx;

	prev = &vertBuf[prevVert];
	cur = &vertBuf[curVert];
	attrCount = prev->extraLayerUVCount;
	g_clipPrevSx = prev->sx;
	g_clipCurSx = cur->sx;
	if (g_clipPrevSx < g_renderZeroFloat) {
		if (g_clipCurSx < g_renderZeroFloat) {
			return;
		}

		g_clipOccurred = 1;
		outIdx = g_clipVertCursor++;
		g_clipPrevSy = prev->sy;
		g_clipCurSy = cur->sy;
		g_clipPrevTu = prev->tu;
		g_clipCurTu = cur->tu;
		g_clipPrevTv = prev->tv;
		g_clipCurTv = cur->tv;
		g_clipPrevW = prev->w;
		g_clipCurW = cur->w;
		g_clipPrevColor0 = prev->litColor[0];
		g_clipCurColor0 = cur->litColor[0];
		g_clipPrevColor1 = prev->litColor[1];
		g_clipCurColor1 = cur->litColor[1];
		g_clipPrevColor2 = prev->litColor[2];
		g_clipCurColor2 = cur->litColor[2];
		g_clipPrevColor3 = prev->litColor[3];
		g_clipCurColor3 = cur->litColor[3];
		g_clipDeltaSx = g_clipCurSx - g_clipPrevSx;
		g_clipDeltaSy = g_clipCurSy - g_clipPrevSy;
		g_clipDeltaColor0 = g_clipCurColor0 - g_clipPrevColor0;
		g_clipDeltaColor1 = g_clipCurColor1 - g_clipPrevColor1;
		g_clipDeltaColor2 = g_clipCurColor2 - g_clipPrevColor2;
		g_clipDeltaColor3 = g_clipCurColor3 - g_clipPrevColor3;
		g_clipDeltaTu = g_clipCurTu - g_clipPrevTu;
		g_clipDeltaTv = g_clipCurTv - g_clipPrevTv;
		g_clipScreenDenom = g_clipCurW - g_clipPrevW;
		g_clipPrevSx = -g_clipPrevSx;
		for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
			g_clipAttrPrev0[attrIdx] = prev->extraLayerUVs[attrIdx].u;
			g_clipAttrCur0[attrIdx] = cur->extraLayerUVs[attrIdx].u;
			g_clipAttrDelta0[attrIdx] = g_clipAttrCur0[attrIdx] - g_clipAttrPrev0[attrIdx];
			g_clipAttrPrev1[attrIdx] = prev->extraLayerUVs[attrIdx].v;
			g_clipAttrCur1[attrIdx] = cur->extraLayerUVs[attrIdx].v;
			g_clipAttrDelta1[attrIdx] = g_clipAttrCur1[attrIdx] - g_clipAttrPrev1[attrIdx];
		}
		if (g_clipPrevSx < g_clipCurSx) {
			g_clipPrevSx = g_clipPrevSx / g_clipDeltaSx;
			vertBuf[outIdx].sy = g_clipDeltaSy * g_clipPrevSx + g_clipPrevSy;
			vertBuf[outIdx].litColor[0] = g_clipDeltaColor0 * g_clipPrevSx + g_clipPrevColor0;
			vertBuf[outIdx].litColor[1] = g_clipDeltaColor1 * g_clipPrevSx + g_clipPrevColor1;
			vertBuf[outIdx].litColor[2] = g_clipDeltaColor2 * g_clipPrevSx + g_clipPrevColor2;
			vertBuf[outIdx].litColor[3] = g_clipDeltaColor3 * g_clipPrevSx + g_clipPrevColor3;
			vertBuf[outIdx].w = g_clipScreenDenom * g_clipPrevSx + g_clipPrevW;
			vertBuf[outIdx].extraLayerUVCount = prev->extraLayerUVCount;
			if ((g_clipScreenDenom > g_renderZeroFloat ? g_clipScreenDenom : -g_clipScreenDenom) >=
				0.00001f) {
				g_clipCurW = g_projScale / g_clipCurW;
				g_clipPrevW = g_projScale / g_clipPrevW;
				g_clipScreenDenom = g_clipCurW - g_clipPrevW;
				g_clipCurW = (g_projScale / vertBuf[outIdx].w - g_clipPrevW) / g_clipScreenDenom;
				vertBuf[outIdx].tu = g_clipDeltaTu * g_clipCurW + g_clipPrevTu;
				vertBuf[outIdx].tv = g_clipDeltaTv * g_clipCurW + g_clipPrevTv;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrDelta0[attrIdx] * g_clipCurW + g_clipAttrPrev0[attrIdx];
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrDelta1[attrIdx] * g_clipCurW + g_clipAttrPrev1[attrIdx];
				}
			} else {
				vertBuf[outIdx].tu = g_clipDeltaTu * g_clipPrevSx + g_clipPrevTu;
				vertBuf[outIdx].tv = g_clipDeltaTv * g_clipPrevSx + g_clipPrevTv;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrDelta0[attrIdx] * g_clipPrevSx + g_clipAttrPrev0[attrIdx];
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrDelta1[attrIdx] * g_clipPrevSx + g_clipAttrPrev1[attrIdx];
				}
			}
		} else {
			g_clipCurSx = g_clipCurSx / g_clipDeltaSx;
			vertBuf[outIdx].sy = g_clipCurSy - g_clipDeltaSy * g_clipCurSx;
			vertBuf[outIdx].litColor[0] = g_clipCurColor0 - g_clipDeltaColor0 * g_clipCurSx;
			vertBuf[outIdx].litColor[1] = g_clipCurColor1 - g_clipDeltaColor1 * g_clipCurSx;
			vertBuf[outIdx].litColor[2] = g_clipCurColor2 - g_clipDeltaColor2 * g_clipCurSx;
			vertBuf[outIdx].litColor[3] = g_clipCurColor3 - g_clipDeltaColor3 * g_clipCurSx;
			vertBuf[outIdx].w = g_clipCurW - g_clipScreenDenom * g_clipCurSx;
			vertBuf[outIdx].extraLayerUVCount = prev->extraLayerUVCount;
			if ((g_clipScreenDenom > g_renderZeroFloat ? g_clipScreenDenom : -g_clipScreenDenom) >=
				0.00001f) {
				g_clipPrevW = g_projScale / g_clipPrevW;
				g_clipCurW = g_projScale / g_clipCurW;
				g_clipScreenDenom = g_clipPrevW - g_clipCurW;
				g_clipPrevW = (g_projScale / vertBuf[outIdx].w - g_clipCurW) / g_clipScreenDenom;
				vertBuf[outIdx].tu = g_clipCurTu - g_clipDeltaTu * g_clipPrevW;
				vertBuf[outIdx].tv = g_clipCurTv - g_clipDeltaTv * g_clipPrevW;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrCur0[attrIdx] - g_clipAttrDelta0[attrIdx] * g_clipPrevW;
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrCur1[attrIdx] - g_clipAttrDelta1[attrIdx] * g_clipPrevW;
				}
			} else {
				vertBuf[outIdx].tu = g_clipCurTu - g_clipDeltaTu * g_clipCurSx;
				vertBuf[outIdx].tv = g_clipCurTv - g_clipDeltaTv * g_clipCurSx;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrCur0[attrIdx] - g_clipAttrDelta0[attrIdx] * g_clipCurSx;
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrCur1[attrIdx] - g_clipAttrDelta1[attrIdx] * g_clipCurSx;
				}
			}
		}
		vertBuf[outIdx].sx = 0.0f;
		g_clipIdxB[g_clipCountB] = outIdx;
		g_clipCountB++;
		g_clipIdxB[g_clipCountB] = curVert;
		g_clipCountB++;
	} else if (g_clipCurSx < g_renderZeroFloat) {
		g_clipOccurred = 1;
		outIdx = g_clipVertCursor++;
		g_clipPrevSy = prev->sy;
		g_clipCurSy = cur->sy;
		g_clipPrevTu = prev->tu;
		g_clipCurTu = cur->tu;
		g_clipPrevTv = prev->tv;
		g_clipCurTv = cur->tv;
		g_clipPrevW = prev->w;
		g_clipCurW = cur->w;
		g_clipPrevColor0 = prev->litColor[0];
		g_clipCurColor0 = cur->litColor[0];
		g_clipPrevColor1 = prev->litColor[1];
		g_clipCurColor1 = cur->litColor[1];
		g_clipPrevColor2 = prev->litColor[2];
		g_clipCurColor2 = cur->litColor[2];
		g_clipPrevColor3 = prev->litColor[3];
		g_clipCurColor3 = cur->litColor[3];
		g_clipDeltaSx = g_clipCurSx - g_clipPrevSx;
		g_clipDeltaSy = g_clipCurSy - g_clipPrevSy;
		g_clipDeltaColor0 = g_clipCurColor0 - g_clipPrevColor0;
		g_clipDeltaColor1 = g_clipCurColor1 - g_clipPrevColor1;
		g_clipDeltaColor2 = g_clipCurColor2 - g_clipPrevColor2;
		g_clipDeltaColor3 = g_clipCurColor3 - g_clipPrevColor3;
		g_clipDeltaTu = g_clipCurTu - g_clipPrevTu;
		g_clipDeltaTv = g_clipCurTv - g_clipPrevTv;
		g_clipScreenDenom = g_clipCurW - g_clipPrevW;
		g_clipCurSx = -g_clipCurSx;
		for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
			g_clipAttrPrev0[attrIdx] = prev->extraLayerUVs[attrIdx].u;
			g_clipAttrCur0[attrIdx] = cur->extraLayerUVs[attrIdx].u;
			g_clipAttrDelta0[attrIdx] = g_clipAttrCur0[attrIdx] - g_clipAttrPrev0[attrIdx];
			g_clipAttrPrev1[attrIdx] = prev->extraLayerUVs[attrIdx].v;
			g_clipAttrCur1[attrIdx] = cur->extraLayerUVs[attrIdx].v;
			g_clipAttrDelta1[attrIdx] = g_clipAttrCur1[attrIdx] - g_clipAttrPrev1[attrIdx];
		}
		if (g_clipPrevSx < g_clipCurSx) {
			g_clipPrevSx = g_clipPrevSx / g_clipDeltaSx;
			vertBuf[outIdx].sy = g_clipPrevSy - g_clipDeltaSy * g_clipPrevSx;
			vertBuf[outIdx].litColor[0] = g_clipPrevColor0 - g_clipDeltaColor0 * g_clipPrevSx;
			vertBuf[outIdx].litColor[1] = g_clipPrevColor1 - g_clipDeltaColor1 * g_clipPrevSx;
			vertBuf[outIdx].litColor[2] = g_clipPrevColor2 - g_clipDeltaColor2 * g_clipPrevSx;
			vertBuf[outIdx].litColor[3] = g_clipPrevColor3 - g_clipDeltaColor3 * g_clipPrevSx;
			vertBuf[outIdx].w = g_clipPrevW - g_clipScreenDenom * g_clipPrevSx;
			vertBuf[outIdx].extraLayerUVCount = prev->extraLayerUVCount;
			if ((g_clipScreenDenom > g_renderZeroFloat ? g_clipScreenDenom : -g_clipScreenDenom) >=
				0.00001f) {
				g_clipCurW = g_projScale / g_clipCurW;
				g_clipPrevW = g_projScale / g_clipPrevW;
				g_clipScreenDenom = g_clipCurW - g_clipPrevW;
				g_clipCurW = (g_projScale / vertBuf[outIdx].w - g_clipPrevW) / g_clipScreenDenom;
				vertBuf[outIdx].tu = g_clipDeltaTu * g_clipCurW + g_clipPrevTu;
				vertBuf[outIdx].tv = g_clipDeltaTv * g_clipCurW + g_clipPrevTv;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrDelta0[attrIdx] * g_clipCurW + g_clipAttrPrev0[attrIdx];
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrDelta1[attrIdx] * g_clipCurW + g_clipAttrPrev1[attrIdx];
				}
			} else {
				vertBuf[outIdx].tu = g_clipPrevTu - g_clipDeltaTu * g_clipPrevSx;
				vertBuf[outIdx].tv = g_clipPrevTv - g_clipDeltaTv * g_clipPrevSx;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrPrev0[attrIdx] - g_clipAttrDelta0[attrIdx] * g_clipPrevSx;
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrPrev1[attrIdx] - g_clipAttrDelta1[attrIdx] * g_clipPrevSx;
				}
			}
		} else {
			g_clipCurSx = g_clipCurSx / g_clipDeltaSx;
			vertBuf[outIdx].sy = g_clipDeltaSy * g_clipCurSx + g_clipCurSy;
			vertBuf[outIdx].litColor[0] = g_clipDeltaColor0 * g_clipCurSx + g_clipCurColor0;
			vertBuf[outIdx].litColor[1] = g_clipDeltaColor1 * g_clipCurSx + g_clipCurColor1;
			vertBuf[outIdx].litColor[2] = g_clipDeltaColor2 * g_clipCurSx + g_clipCurColor2;
			vertBuf[outIdx].litColor[3] = g_clipDeltaColor3 * g_clipCurSx + g_clipCurColor3;
			vertBuf[outIdx].w = g_clipScreenDenom * g_clipCurSx + g_clipCurW;
			vertBuf[outIdx].extraLayerUVCount = prev->extraLayerUVCount;
			if ((g_clipScreenDenom > g_renderZeroFloat ? g_clipScreenDenom : -g_clipScreenDenom) >=
				0.00001f) {
				g_clipPrevW = g_projScale / g_clipPrevW;
				g_clipCurW = g_projScale / g_clipCurW;
				g_clipScreenDenom = g_clipPrevW - g_clipCurW;
				g_clipPrevW = (g_projScale / vertBuf[outIdx].w - g_clipCurW) / g_clipScreenDenom;
				vertBuf[outIdx].tu = g_clipCurTu - g_clipDeltaTu * g_clipPrevW;
				vertBuf[outIdx].tv = g_clipCurTv - g_clipDeltaTv * g_clipPrevW;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrCur0[attrIdx] - g_clipAttrDelta0[attrIdx] * g_clipPrevW;
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrCur1[attrIdx] - g_clipAttrDelta1[attrIdx] * g_clipPrevW;
				}
			} else {
				vertBuf[outIdx].tu = g_clipDeltaTu * g_clipCurSx + g_clipCurTu;
				vertBuf[outIdx].tv = g_clipDeltaTv * g_clipCurSx + g_clipCurTv;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrDelta0[attrIdx] * g_clipCurSx + g_clipAttrCur0[attrIdx];
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrDelta1[attrIdx] * g_clipCurSx + g_clipAttrCur1[attrIdx];
				}
			}
		}
		vertBuf[outIdx].sx = 0.0f;
		g_clipIdxB[g_clipCountB] = outIdx;
		g_clipCountB++;
	} else {
		g_clipIdxB[g_clipCountB] = curVert;
		g_clipCountB++;
	}
}

// FUNCTION: XWA 0x4469D0
void RenderClip_ClipPolyRight(int prevVert, int curVert, ProjVertex* vertBuf) {
	ProjVertex* prev;
	ProjVertex* cur;
	int attrCount;
	int attrIdx;
	int outIdx;
	float maxX;

	prev = &vertBuf[prevVert];
	cur = &vertBuf[curVert];
	attrCount = prev->extraLayerUVCount;
	g_clipPrevSx = prev->sx;
	g_clipCurSx = cur->sx;
	maxX = (float)g_flightVpMaxX;
	if (g_clipPrevSx > maxX) {
		if (g_clipCurSx > maxX) {
			return;
		}

		g_clipOccurred = 1;
		outIdx = g_clipVertCursor++;
		g_clipPrevSy = prev->sy;
		g_clipCurSy = cur->sy;
		g_clipPrevTu = prev->tu;
		g_clipCurTu = cur->tu;
		g_clipPrevTv = prev->tv;
		g_clipCurTv = cur->tv;
		g_clipPrevW = prev->w;
		g_clipCurW = cur->w;
		g_clipPrevColor0 = prev->litColor[0];
		g_clipCurColor0 = cur->litColor[0];
		g_clipPrevColor1 = prev->litColor[1];
		g_clipCurColor1 = cur->litColor[1];
		g_clipPrevColor2 = prev->litColor[2];
		g_clipCurColor2 = cur->litColor[2];
		g_clipPrevColor3 = prev->litColor[3];
		g_clipCurColor3 = cur->litColor[3];
		g_clipDeltaSx = g_clipCurSx - g_clipPrevSx;
		g_clipDeltaSy = g_clipCurSy - g_clipPrevSy;
		g_clipDeltaColor0 = g_clipCurColor0 - g_clipPrevColor0;
		g_clipDeltaColor1 = g_clipCurColor1 - g_clipPrevColor1;
		g_clipDeltaColor2 = g_clipCurColor2 - g_clipPrevColor2;
		g_clipDeltaColor3 = g_clipCurColor3 - g_clipPrevColor3;
		g_clipDeltaTu = g_clipCurTu - g_clipPrevTu;
		g_clipDeltaTv = g_clipCurTv - g_clipPrevTv;
		g_clipScreenDenom = g_clipCurW - g_clipPrevW;
		g_clipPrevSx = g_clipPrevSx - maxX;
		g_clipCurSx = maxX - g_clipCurSx;
		for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
			g_clipAttrPrev0[attrIdx] = prev->extraLayerUVs[attrIdx].u;
			g_clipAttrCur0[attrIdx] = cur->extraLayerUVs[attrIdx].u;
			g_clipAttrDelta0[attrIdx] = g_clipAttrCur0[attrIdx] - g_clipAttrPrev0[attrIdx];
			g_clipAttrPrev1[attrIdx] = prev->extraLayerUVs[attrIdx].v;
			g_clipAttrCur1[attrIdx] = cur->extraLayerUVs[attrIdx].v;
			g_clipAttrDelta1[attrIdx] = g_clipAttrCur1[attrIdx] - g_clipAttrPrev1[attrIdx];
		}
		if (g_clipPrevSx < g_clipCurSx) {
			g_clipPrevSx = g_clipPrevSx / g_clipDeltaSx;
			vertBuf[outIdx].sy = g_clipPrevSy - g_clipDeltaSy * g_clipPrevSx;
			vertBuf[outIdx].litColor[0] = g_clipPrevColor0 - g_clipDeltaColor0 * g_clipPrevSx;
			vertBuf[outIdx].litColor[1] = g_clipPrevColor1 - g_clipDeltaColor1 * g_clipPrevSx;
			vertBuf[outIdx].litColor[2] = g_clipPrevColor2 - g_clipDeltaColor2 * g_clipPrevSx;
			vertBuf[outIdx].litColor[3] = g_clipPrevColor3 - g_clipDeltaColor3 * g_clipPrevSx;
			vertBuf[outIdx].w = g_clipPrevW - g_clipScreenDenom * g_clipPrevSx;
			vertBuf[outIdx].extraLayerUVCount = prev->extraLayerUVCount;
			if ((g_clipScreenDenom > g_renderZeroFloat ? g_clipScreenDenom : -g_clipScreenDenom) >=
				0.00001f) {
				g_clipCurW = g_projScale / g_clipCurW;
				g_clipPrevW = g_projScale / g_clipPrevW;
				g_clipScreenDenom = g_clipCurW - g_clipPrevW;
				g_clipCurW = (g_projScale / vertBuf[outIdx].w - g_clipPrevW) / g_clipScreenDenom;
				vertBuf[outIdx].tu = g_clipDeltaTu * g_clipCurW + g_clipPrevTu;
				vertBuf[outIdx].tv = g_clipDeltaTv * g_clipCurW + g_clipPrevTv;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrDelta0[attrIdx] * g_clipCurW + g_clipAttrPrev0[attrIdx];
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrDelta1[attrIdx] * g_clipCurW + g_clipAttrPrev1[attrIdx];
				}
			} else {
				vertBuf[outIdx].tu = g_clipPrevTu - g_clipDeltaTu * g_clipPrevSx;
				vertBuf[outIdx].tv = g_clipPrevTv - g_clipDeltaTv * g_clipPrevSx;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrPrev0[attrIdx] - g_clipAttrDelta0[attrIdx] * g_clipPrevSx;
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrPrev1[attrIdx] - g_clipAttrDelta1[attrIdx] * g_clipPrevSx;
				}
			}
		} else {
			g_clipCurSx = g_clipCurSx / g_clipDeltaSx;
			vertBuf[outIdx].sy = g_clipDeltaSy * g_clipCurSx + g_clipCurSy;
			vertBuf[outIdx].litColor[0] = g_clipDeltaColor0 * g_clipCurSx + g_clipCurColor0;
			vertBuf[outIdx].litColor[1] = g_clipDeltaColor1 * g_clipCurSx + g_clipCurColor1;
			vertBuf[outIdx].litColor[2] = g_clipDeltaColor2 * g_clipCurSx + g_clipCurColor2;
			vertBuf[outIdx].litColor[3] = g_clipDeltaColor3 * g_clipCurSx + g_clipCurColor3;
			vertBuf[outIdx].w = g_clipScreenDenom * g_clipCurSx + g_clipCurW;
			vertBuf[outIdx].extraLayerUVCount = prev->extraLayerUVCount;
			if ((g_clipScreenDenom > g_renderZeroFloat ? g_clipScreenDenom : -g_clipScreenDenom) >=
				0.00001f) {
				g_clipPrevW = g_projScale / g_clipPrevW;
				g_clipCurW = g_projScale / g_clipCurW;
				g_clipScreenDenom = g_clipPrevW - g_clipCurW;
				g_clipPrevW = (g_projScale / vertBuf[outIdx].w - g_clipCurW) / g_clipScreenDenom;
				vertBuf[outIdx].tu = g_clipCurTu - g_clipDeltaTu * g_clipPrevW;
				vertBuf[outIdx].tv = g_clipCurTv - g_clipDeltaTv * g_clipPrevW;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrCur0[attrIdx] - g_clipAttrDelta0[attrIdx] * g_clipPrevW;
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrCur1[attrIdx] - g_clipAttrDelta1[attrIdx] * g_clipPrevW;
				}
			} else {
				vertBuf[outIdx].tu = g_clipDeltaTu * g_clipCurSx + g_clipCurTu;
				vertBuf[outIdx].tv = g_clipDeltaTv * g_clipCurSx + g_clipCurTv;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrDelta0[attrIdx] * g_clipCurSx + g_clipAttrCur0[attrIdx];
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrDelta1[attrIdx] * g_clipCurSx + g_clipAttrCur1[attrIdx];
				}
			}
		}
		vertBuf[outIdx].sx = (float)g_flightVpMaxX;
		g_clipIdxA[g_clipCountA] = outIdx;
		g_clipCountA++;
		g_clipIdxA[g_clipCountA] = curVert;
		g_clipCountA++;
	} else if (g_clipCurSx > maxX) {
		g_clipOccurred = 1;
		outIdx = g_clipVertCursor++;
		g_clipPrevSy = prev->sy;
		g_clipCurSy = cur->sy;
		g_clipPrevTu = prev->tu;
		g_clipCurTu = cur->tu;
		g_clipPrevTv = prev->tv;
		g_clipCurTv = cur->tv;
		g_clipPrevW = prev->w;
		g_clipCurW = cur->w;
		g_clipPrevColor0 = prev->litColor[0];
		g_clipCurColor0 = cur->litColor[0];
		g_clipPrevColor1 = prev->litColor[1];
		g_clipCurColor1 = cur->litColor[1];
		g_clipPrevColor2 = prev->litColor[2];
		g_clipCurColor2 = cur->litColor[2];
		g_clipPrevColor3 = prev->litColor[3];
		g_clipCurColor3 = cur->litColor[3];
		g_clipDeltaSx = g_clipCurSx - g_clipPrevSx;
		g_clipDeltaSy = g_clipCurSy - g_clipPrevSy;
		g_clipDeltaColor0 = g_clipCurColor0 - g_clipPrevColor0;
		g_clipDeltaColor1 = g_clipCurColor1 - g_clipPrevColor1;
		g_clipDeltaColor2 = g_clipCurColor2 - g_clipPrevColor2;
		g_clipDeltaColor3 = g_clipCurColor3 - g_clipPrevColor3;
		g_clipDeltaTu = g_clipCurTu - g_clipPrevTu;
		g_clipDeltaTv = g_clipCurTv - g_clipPrevTv;
		g_clipScreenDenom = g_clipCurW - g_clipPrevW;
		g_clipPrevSx = maxX - g_clipPrevSx;
		g_clipCurSx = g_clipCurSx - maxX;
		for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
			g_clipAttrPrev0[attrIdx] = prev->extraLayerUVs[attrIdx].u;
			g_clipAttrCur0[attrIdx] = cur->extraLayerUVs[attrIdx].u;
			g_clipAttrDelta0[attrIdx] = g_clipAttrCur0[attrIdx] - g_clipAttrPrev0[attrIdx];
			g_clipAttrPrev1[attrIdx] = prev->extraLayerUVs[attrIdx].v;
			g_clipAttrCur1[attrIdx] = cur->extraLayerUVs[attrIdx].v;
			g_clipAttrDelta1[attrIdx] = g_clipAttrCur1[attrIdx] - g_clipAttrPrev1[attrIdx];
		}
		if (g_clipPrevSx < g_clipCurSx) {
			g_clipPrevSx = g_clipPrevSx / g_clipDeltaSx;
			vertBuf[outIdx].sy = g_clipDeltaSy * g_clipPrevSx + g_clipPrevSy;
			vertBuf[outIdx].litColor[0] = g_clipDeltaColor0 * g_clipPrevSx + g_clipPrevColor0;
			vertBuf[outIdx].litColor[1] = g_clipDeltaColor1 * g_clipPrevSx + g_clipPrevColor1;
			vertBuf[outIdx].litColor[2] = g_clipDeltaColor2 * g_clipPrevSx + g_clipPrevColor2;
			vertBuf[outIdx].litColor[3] = g_clipDeltaColor3 * g_clipPrevSx + g_clipPrevColor3;
			vertBuf[outIdx].w = g_clipScreenDenom * g_clipPrevSx + g_clipPrevW;
			vertBuf[outIdx].extraLayerUVCount = prev->extraLayerUVCount;
			if ((g_clipScreenDenom > g_renderZeroFloat ? g_clipScreenDenom : -g_clipScreenDenom) >=
				0.00001f) {
				g_clipCurW = g_projScale / g_clipCurW;
				g_clipPrevW = g_projScale / g_clipPrevW;
				g_clipScreenDenom = g_clipCurW - g_clipPrevW;
				g_clipCurW = (g_projScale / vertBuf[outIdx].w - g_clipPrevW) / g_clipScreenDenom;
				vertBuf[outIdx].tu = g_clipDeltaTu * g_clipCurW + g_clipPrevTu;
				vertBuf[outIdx].tv = g_clipDeltaTv * g_clipCurW + g_clipPrevTv;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrDelta0[attrIdx] * g_clipCurW + g_clipAttrPrev0[attrIdx];
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrDelta1[attrIdx] * g_clipCurW + g_clipAttrPrev1[attrIdx];
				}
			} else {
				vertBuf[outIdx].tu = g_clipDeltaTu * g_clipPrevSx + g_clipPrevTu;
				vertBuf[outIdx].tv = g_clipDeltaTv * g_clipPrevSx + g_clipPrevTv;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrDelta0[attrIdx] * g_clipPrevSx + g_clipAttrPrev0[attrIdx];
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrDelta1[attrIdx] * g_clipPrevSx + g_clipAttrPrev1[attrIdx];
				}
			}
		} else {
			g_clipCurSx = g_clipCurSx / g_clipDeltaSx;
			vertBuf[outIdx].sy = g_clipCurSy - g_clipDeltaSy * g_clipCurSx;
			vertBuf[outIdx].litColor[0] = g_clipCurColor0 - g_clipDeltaColor0 * g_clipCurSx;
			vertBuf[outIdx].litColor[1] = g_clipCurColor1 - g_clipDeltaColor1 * g_clipCurSx;
			vertBuf[outIdx].litColor[2] = g_clipCurColor2 - g_clipDeltaColor2 * g_clipCurSx;
			vertBuf[outIdx].litColor[3] = g_clipCurColor3 - g_clipDeltaColor3 * g_clipCurSx;
			vertBuf[outIdx].w = g_clipCurW - g_clipScreenDenom * g_clipCurSx;
			vertBuf[outIdx].extraLayerUVCount = prev->extraLayerUVCount;
			if ((g_clipScreenDenom > g_renderZeroFloat ? g_clipScreenDenom : -g_clipScreenDenom) >=
				0.00001f) {
				g_clipPrevW = g_projScale / g_clipPrevW;
				g_clipCurW = g_projScale / g_clipCurW;
				g_clipScreenDenom = g_clipPrevW - g_clipCurW;
				g_clipPrevW = (g_projScale / vertBuf[outIdx].w - g_clipCurW) / g_clipScreenDenom;
				vertBuf[outIdx].tu = g_clipCurTu - g_clipDeltaTu * g_clipPrevW;
				vertBuf[outIdx].tv = g_clipCurTv - g_clipDeltaTv * g_clipPrevW;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrCur0[attrIdx] - g_clipAttrDelta0[attrIdx] * g_clipPrevW;
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrCur1[attrIdx] - g_clipAttrDelta1[attrIdx] * g_clipPrevW;
				}
			} else {
				vertBuf[outIdx].tu = g_clipCurTu - g_clipDeltaTu * g_clipCurSx;
				vertBuf[outIdx].tv = g_clipCurTv - g_clipDeltaTv * g_clipCurSx;
				for (attrIdx = 0; attrIdx < attrCount; attrIdx++) {
					vertBuf[outIdx].extraLayerUVs[attrIdx].u =
						g_clipAttrCur0[attrIdx] - g_clipAttrDelta0[attrIdx] * g_clipCurSx;
					vertBuf[outIdx].extraLayerUVs[attrIdx].v =
						g_clipAttrCur1[attrIdx] - g_clipAttrDelta1[attrIdx] * g_clipCurSx;
				}
			}
		}
		vertBuf[outIdx].sx = (float)g_flightVpMaxX;
		g_clipIdxA[g_clipCountA] = outIdx;
		g_clipCountA++;
	} else {
		g_clipIdxA[g_clipCountA] = curVert;
		g_clipCountA++;
	}
}

// FUNCTION: XWA 0x4477E0
void RenderClip_ClipPolyNear(int prevVert, int curVert, ProjVertex* vertBuf) {
	int extraLayerUVCount;
	int outIdx;
	int attrIdx;
	ProjVertex* prev;
	ProjVertex* cur;
	OptTexCoord* prevUv;
	OptTexCoord* curUv;
	OptTexCoord* outUv;
	double curTv;

	extraLayerUVCount = vertBuf[prevVert].extraLayerUVCount;
	prev = &vertBuf[prevVert];
	g_clipPrevW = prev->w;
	g_clipCurW = vertBuf[curVert].w;
	cur = &vertBuf[curVert];

	if (g_clipPrevW < g_renderZeroFloat) {
		if (g_clipCurW < g_renderZeroFloat) {
			return;
		}

		g_clipOccurred = 1;
		outIdx = g_clipVertCursor++;

		g_clipCurW = g_projScale / g_clipCurW;
		g_clipPrevSx = prev->sx;
		g_clipCurSx = cur->sx;
		g_clipPrevSy = prev->sy;
		g_clipCurSy = cur->sy;
		g_clipPrevTu = prev->tu;
		g_clipCurTu = cur->tu;
		g_clipPrevTv = prev->tv;
		curTv = cur->tv;

		g_clipCurSx = (g_clipCurSx - g_flightVpCenterXf) * g_clipCurW;
		g_clipCurSy = (g_clipCurSy - (g_projOffsetYf + g_flightVpCenterYf)) * g_clipCurW;
		g_clipCurSx = g_clipCurSx * g_invProjScale;
		g_clipCurSy = g_clipCurSy * g_invProjScale;
		g_clipCurTv = (float)curTv;
		g_clipDeltaSx = g_clipCurSx - g_clipPrevSx;
		g_clipDeltaSy = g_clipCurSy - g_clipPrevSy;
		g_clipNearDenom = g_clipCurW - g_clipPrevW - g_renderUnitFloat;

		g_clipPrevColor0 = prev->litColor[0];
		g_clipCurColor0 = cur->litColor[0];
		g_clipPrevColor1 = prev->litColor[1];
		g_clipCurColor1 = cur->litColor[1];
		g_clipPrevColor2 = prev->litColor[2];
		g_clipCurColor2 = cur->litColor[2];
		g_clipPrevColor3 = prev->litColor[3];
		g_clipCurColor3 = cur->litColor[3];

		g_clipDeltaColor0 = g_clipCurColor0 - g_clipPrevColor0;
		g_clipDeltaColor1 = g_clipCurColor1 - g_clipPrevColor1;
		g_clipDeltaColor2 = g_clipCurColor2 - g_clipPrevColor2;
		g_clipDeltaColor3 = g_clipCurColor3 - g_clipPrevColor3;
		g_clipDeltaTu = g_clipCurTu - g_clipPrevTu;
		g_clipPrevW = g_clipPrevW / g_clipNearDenom;
		g_clipDeltaTv = g_clipCurTv - g_clipPrevTv;

		vertBuf[outIdx].litColor[0] = g_clipPrevColor0 - g_clipPrevW * g_clipDeltaColor0;
		vertBuf[outIdx].litColor[1] = g_clipPrevColor1 - g_clipPrevW * g_clipDeltaColor1;
		vertBuf[outIdx].litColor[3] = g_clipPrevColor2 - g_clipPrevW * g_clipDeltaColor2;
		vertBuf[outIdx].litColor[2] = g_clipPrevColor3 - g_clipPrevW * g_clipDeltaColor3;
		vertBuf[outIdx].sx = g_clipPrevSx - g_clipPrevW * g_clipDeltaSx;
		vertBuf[outIdx].sy = g_clipPrevSy - g_clipPrevW * g_clipDeltaSy;
		vertBuf[outIdx].tu = g_clipPrevTu - g_clipDeltaTu * g_clipPrevW;
		vertBuf[outIdx].tv = g_clipPrevTv - g_clipDeltaTv * g_clipPrevW;
		vertBuf[outIdx].extraLayerUVCount = prev->extraLayerUVCount;

		prevUv = prev->extraLayerUVs;
		curUv = cur->extraLayerUVs;
		outUv = vertBuf[outIdx].extraLayerUVs;

		for (attrIdx = 0; attrIdx < extraLayerUVCount; ++attrIdx) {
			float delta0;

			g_clipAttrPrev0[attrIdx] = prevUv->u;
			g_clipAttrCur0[attrIdx] = curUv->u;
			delta0 = g_clipAttrCur0[attrIdx] - g_clipAttrPrev0[attrIdx];
			g_clipAttrPrev1[attrIdx] = prevUv->v;
			g_clipAttrCur1[attrIdx] = curUv->v;
			g_clipAttrDelta0[attrIdx] = delta0;
			g_clipAttrDelta1[attrIdx] = g_clipAttrCur1[attrIdx] - g_clipAttrPrev1[attrIdx];
			outUv->u = g_clipAttrPrev0[attrIdx] - g_clipPrevW * delta0;
			outUv->v = g_clipAttrPrev1[attrIdx] - g_clipPrevW * g_clipAttrDelta1[attrIdx];
			++prevUv;
			++curUv;
			++outUv;
		}

		g_clipPrevW = g_projScale;
		vertBuf[outIdx].w = g_clipPrevW;
		vertBuf[outIdx].sx = g_clipPrevW * vertBuf[outIdx].sx;
		vertBuf[outIdx].sy = g_clipPrevW * vertBuf[outIdx].sy;
		vertBuf[outIdx].sx = g_flightVpCenterXf + vertBuf[outIdx].sx;
		vertBuf[outIdx].sy = g_projOffsetYf + g_flightVpCenterYf + vertBuf[outIdx].sy;
		g_clipIdxA[g_clipCountA++] = outIdx;
		g_clipIdxA[g_clipCountA++] = curVert;
		return;
	}

	if (g_clipCurW < g_renderZeroFloat) {
		g_clipOccurred = 1;
		outIdx = g_clipVertCursor++;

		g_clipPrevW = g_projScale / g_clipPrevW;
		g_clipPrevSx = prev->sx;
		g_clipCurSx = cur->sx;
		g_clipPrevSy = prev->sy;
		g_clipCurSy = cur->sy;
		g_clipPrevTu = prev->tu;
		g_clipCurTu = cur->tu;
		g_clipPrevTv = prev->tv;
		curTv = cur->tv;

		g_clipPrevSx = (g_clipPrevSx - (float)g_flightVpCenterX) * g_clipPrevW;
		g_clipPrevSy = (g_clipPrevSy - ((float)g_flightVpCenterY + g_projOffsetYf)) * g_clipPrevW;
		g_clipPrevSx = g_clipPrevSx * g_invProjScale;
		g_clipPrevSy = g_clipPrevSy * g_invProjScale;
		g_clipCurTv = (float)curTv;
		g_clipDeltaSx = g_clipCurSx - g_clipPrevSx;
		g_clipDeltaSy = g_clipCurSy - g_clipPrevSy;
		g_clipNearDenom = g_clipCurW - g_clipPrevW - g_renderNegUnitFloat;

		g_clipPrevColor0 = prev->litColor[0];
		g_clipCurColor0 = cur->litColor[0];
		g_clipPrevColor1 = prev->litColor[1];
		g_clipCurColor1 = cur->litColor[1];
		g_clipPrevColor2 = prev->litColor[2];
		g_clipCurColor2 = cur->litColor[2];
		g_clipPrevColor3 = prev->litColor[3];
		g_clipCurColor3 = cur->litColor[3];

		g_clipDeltaColor0 = g_clipCurColor0 - g_clipPrevColor0;
		g_clipDeltaColor1 = g_clipCurColor1 - g_clipPrevColor1;
		g_clipDeltaColor2 = g_clipCurColor2 - g_clipPrevColor2;
		g_clipCurW = g_clipCurW / g_clipNearDenom;
		g_clipDeltaColor3 = g_clipCurColor3 - g_clipPrevColor3;
		g_clipDeltaTu = g_clipCurTu - g_clipPrevTu;
		g_clipDeltaTv = g_clipCurTv - g_clipPrevTv;

		vertBuf[outIdx].litColor[0] = g_clipCurColor0 - g_clipCurW * g_clipDeltaColor0;
		vertBuf[outIdx].litColor[1] = g_clipCurColor1 - g_clipCurW * g_clipDeltaColor1;
		vertBuf[outIdx].litColor[2] = g_clipCurColor2 - g_clipCurW * g_clipDeltaColor2;
		vertBuf[outIdx].litColor[3] = g_clipCurColor3 - g_clipCurW * g_clipDeltaColor3;
		vertBuf[outIdx].sx = g_clipCurSx - g_clipCurW * g_clipDeltaSx;
		vertBuf[outIdx].sy = g_clipCurSy - g_clipCurW * g_clipDeltaSy;
		vertBuf[outIdx].tu = g_clipCurTu - g_clipDeltaTu * g_clipCurW;
		vertBuf[outIdx].tv = g_clipCurTv - g_clipDeltaTv * g_clipCurW;
		vertBuf[outIdx].extraLayerUVCount = prev->extraLayerUVCount;

		prevUv = prev->extraLayerUVs;
		curUv = cur->extraLayerUVs;
		outUv = vertBuf[outIdx].extraLayerUVs;

		for (attrIdx = 0; attrIdx < extraLayerUVCount; ++attrIdx) {
			float delta0;

			g_clipAttrPrev0[attrIdx] = prevUv->u;
			g_clipAttrCur0[attrIdx] = curUv->u;
			delta0 = g_clipAttrCur0[attrIdx] - g_clipAttrPrev0[attrIdx];
			g_clipAttrPrev1[attrIdx] = prevUv->v;
			g_clipAttrCur1[attrIdx] = curUv->v;
			g_clipAttrDelta0[attrIdx] = delta0;
			g_clipAttrDelta1[attrIdx] = g_clipAttrCur1[attrIdx] - g_clipAttrPrev1[attrIdx];
			outUv->u = g_clipAttrCur0[attrIdx] - g_clipCurW * delta0;
			outUv->v = g_clipAttrCur1[attrIdx] - g_clipCurW * g_clipAttrDelta1[attrIdx];
			++prevUv;
			++curUv;
			++outUv;
		}

		g_clipCurW = g_projScale;
		vertBuf[outIdx].w = g_clipCurW;
		vertBuf[outIdx].sx = g_clipCurW * vertBuf[outIdx].sx;
		vertBuf[outIdx].sy = g_clipCurW * vertBuf[outIdx].sy;
		vertBuf[outIdx].sx = (float)g_flightVpCenterX + vertBuf[outIdx].sx;
		vertBuf[outIdx].sy = (float)(g_projOffsetY + g_flightVpCenterY) + vertBuf[outIdx].sy;
		g_clipIdxA[g_clipCountA++] = outIdx;
		return;
	}

	g_clipIdxA[g_clipCountA++] = curVert;
}
