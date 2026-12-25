#include "xwa/assets/opt_model.h"

#include "xwa/assets/file_io.h"
#include "xwa/assets/model_texture.h"
#include "xwa/config/game_config.h"
#include "xwa/flight/fediskio.h"
#include "xwa/flight/net_session.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/render/renderer.h"
#include "xwa/render/std3d_device.h"
#include "xwa/util/debug.h"
#include "xwa/util/memory.h"
#include "xwa/util/string.h"
#ifdef XWA_MODERN
#include "xwa_runtime/models/opt_native.h"
#endif

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef XWA_MODERN
__declspec(dllimport) void __stdcall OutputDebugStringA(const char* outputString);
#endif

// GLOBAL: XWA 0x7CA6E0
uint16_t g_loadedModels[XWA_LOADED_MODEL_COUNT];
// GLOBAL: XWA 0x91AC9E
uint16_t g_cockpitModel;
// GLOBAL: XWA 0x91AB74
uint16_t g_exteriorModel;

// GLOBAL: XWA 0x9B6D06
int g_modelVertCapacity;
// GLOBAL: XWA 0x9B6D0A
int g_modelEdgeCapacity;

/* Set in the handle of a loaded model. */
// GLOBAL: XWA 0x5A9DF8
const int g_optModelHandleFlag = 0x8000;
// GLOBAL: XWA 0x5A9DFC
const int g_optModelHandleMask = 0x7fff;
// GLOBAL: XWA 0x5A9E00
const float g_optModelBrightnessConfigScale = 0.125f;
// GLOBAL: XWA 0x5A9E04
const float g_optModelBrightnessRangeScale = 1.75f;
// GLOBAL: XWA 0x5A9E08
const float g_optModelBrightnessOffset = -1.0f;

// GLOBAL: XWA 0x74C26C
uint16_t g_loadOptBufHandle;
// GLOBAL: XWA 0x74C270
int g_loadOptBufSize;

// FUNCTION: XWA 0x484AC0
void OptModel_AdjustOptimizedNodePointers(OptNode* node, intptr_t base) {
	int childIndex;

	if (node == NULL) {
		DebugPrintf("NULL nodePtr in PtrAdjustOptimizedNode()");
	}

	if (node->pName != NULL) {
		node->pName += base;
	}
	if (node->param2 != NULL && node->nodeType != OPT_TEXTURE_REF) {
		node->param2 = (char*)node->param2 + base;
	}
	if (node->nodeType == OPT_NODEREF && node->param1 != 0) {
		node->param1 += base;
	}
	if (node->nodeType == OPT_TEXTURE) {
		OptTextureData* textureData = (OptTextureData*)node->param2;

		if (textureData->paletteType == 0) {
			textureData->paletteAddress += (uint32_t)base;
		}
	}
	if (node->pChildren != NULL) {
		node->pChildren = (OptNode**)((char*)node->pChildren + base);
		for (childIndex = 0; childIndex < node->childCount; ++childIndex) {
			if (node->pChildren[childIndex] != NULL) {
				node->pChildren[childIndex] = (OptNode*)((char*)node->pChildren[childIndex] + base);
				OptModel_AdjustOptimizedNodePointers(node->pChildren[childIndex], base);
			}
		}
	}
}

// FUNCTION: XWA 0x4849C0
void OptModel_AdjustOptimizedPolyObjectPointers(OptimizedPolyObject* model) {
	intptr_t base;
	int rootIndex;

	if (model->selfMarker == model) {
		return;
	}

	base = (char*)model - (char*)model->selfMarker;
	model->selfMarker = (char*)model->selfMarker + base;
	if (model->selfMarker != model) {
		DebugPrintf("bad logic in PtrAdjustOptimizedPolyObject()");
	}
	if (model->rootNodes != NULL) {
		model->rootNodes = (OptNode**)((char*)model->rootNodes + base);
		for (rootIndex = 0; rootIndex < model->rootNodeCount; ++rootIndex) {
			if (model->rootNodes[rootIndex] != NULL) {
				model->rootNodes[rootIndex] = (OptNode*)((char*)model->rootNodes[rootIndex] + base);
				OptModel_AdjustOptimizedNodePointers(model->rootNodes[rootIndex], base);
			}
		}
	}
}

// FUNCTION: XWA 0x484CF0
unsigned int OptModel_GetSerializedNodeSize(OptNode* node, intptr_t* parentState, int texturePageCount) {
	unsigned int size;
	void* param2;
	int childIndex;
	intptr_t localParentState[71];

	if (node == NULL) {
		return 0;
	}

	size = 24;
	if (node->pName != NULL) {
		size = (unsigned int)strlen(node->pName) + 25;
	}

	param2 = node->param2;
	if (param2 != NULL) {
		switch (node->nodeType) {
			case OPT_HARDPOINT:
				size += 16;
				break;
			case OPT_FACEGROUP:
				size += (unsigned int)(4 * (int)node->param1);
				break;
			case OPT_NODEREF:
				size += (unsigned int)strlen((const char*)param2) + 1;
				break;
			case OPT_TYPE_2:
			case OPT_ROTSCALE:
				size += 48;
				break;
			case OPT_TYPE_5:
				size += 36;
				break;
			case OPT_TYPE_4:
			case OPT_TYPE_6:
			case OPT_TYPE_19:
				size += 12;
				break;
			case OPT_MESHVERTS:
				g_curVertexCount = (int)node->param1;
				size += (unsigned int)(12 * g_curVertexCount);
				if ((int)node->param1 > g_modelVertCapacity) {
					g_modelVertCapacity = (int)node->param1;
				}
				break;
			case OPT_TYPE_9:
				g_curMeshFlags = (intptr_t)param2;
				size += (unsigned int)(56 * (int)node->param1);
				break;
			case OPT_VERTNORMALS:
				g_curVertNormals = (intptr_t)param2;
				parentState[33] = (intptr_t)param2;
				size += (unsigned int)(12 * (int)node->param1);
				break;
			case OPT_TEXCOORDS:
				size += (unsigned int)(8 * (int)node->param1);
				break;
			case OPT_FACEDATA:
			case OPT_FACEDATA_15:
			case OPT_FACEDATA_16:
			case OPT_FACEDATA_17: {
				int edgeCount = *(int*)param2;
				if (edgeCount > g_modelEdgeCapacity) {
					g_modelEdgeCapacity = edgeCount;
				}
				size += (unsigned int)(100 * (int)node->param1 + 4);
				if (parentState[33] == 0) {
					size += (unsigned int)(12 * g_curVertexCount);
				}
				break;
			}
			case OPT_TEXTURE: {
				OptTextureData* textureData = (OptTextureData*)param2;
				int dataSize = textureData->width * textureData->height;

				size += sizeof(OptTextureData);
				if (dataSize == textureData->textureSize) {
					size += textureData->dataSize;
				} else {
					size += dataSize;
				}
				if (textureData->paletteType != 0) {
					size += texturePageCount << 12;
				} else {
					if (dataSize == textureData->textureSize) {
						dataSize = textureData->dataSize;
					}
					if ((uint8_t*)(textureData + 1) + dataSize ==
						(uint8_t*)(uintptr_t)textureData->paletteAddress) {
						size += texturePageCount << 12;
					}
				}
				break;
			}
			case OPT_TEXALPHA:
				size += (unsigned int)node->param1;
				break;
			case OPT_MESHDESC:
			case OPT_ENGINEGLOW:
				size += 72;
				break;
			case OPT_NULL:
			case OPT_GROUP:
			case OPT_TYPE_10:
			case 12:
			case 14:
			case OPT_NODESWITCH:
			case OPT_TEXTURE_REF:
				break;
			default:
				DebugPrintf("Bad nodetype (with fieldPtr) in IVGetNodeSize(): ", node->nodeType);
				break;
		}
	} else {
		switch (node->nodeType) {
			case OPT_NULL:
			case OPT_GROUP:
			case OPT_TYPE_10:
			case 12:
			case 14:
			case OPT_NODESWITCH:
				break;
			default:
				DebugPrintf("Bad nodetype (no fieldPtr) in IVGetNodeSize(): ", node->nodeType);
				break;
		}
	}

	if (node->childCount != 0) {
		memcpy(localParentState, parentState, sizeof(localParentState));
		g_modelNodeWalkUnusedScratch0 = 0;
		g_modelNodeWalkUnusedScratch1 = 0;
		g_curVertNormals = 0;
		g_modelNodeWalkUnusedScratch2 = 0;
		g_curMeshFlags = 0;
		size += (unsigned int)(4 * node->childCount);
		for (childIndex = 0; childIndex < node->childCount; ++childIndex) {
			size += OptModel_GetSerializedNodeSize(node->pChildren[childIndex], localParentState,
												   texturePageCount);
		}
	}

	return size;
}

// FUNCTION: XWA 0x484C60
int OptModel_ComputeProcessedModelSize(OptimizedPolyObject* model, int texturePageCount) {
	intptr_t parentState[71];
	int rootIndex;
	int size;

	memset(parentState, 0, sizeof(parentState));
	g_modelNodeWalkUnusedScratch0 = 0;
	g_modelNodeWalkUnusedScratch1 = 0;
	g_curVertNormals = 0;
	g_modelNodeWalkUnusedScratch2 = 0;
	g_curMeshFlags = 0;
	g_curVertexCount = 0;

	size = 4 * model->rootNodeCount + 14;
	for (rootIndex = 0; rootIndex < model->rootNodeCount; ++rootIndex) {
		size +=
			(int)OptModel_GetSerializedNodeSize(model->rootNodes[rootIndex], parentState, texturePageCount);
	}

	return size;
}

// FUNCTION: XWA 0x484B70
void OptModel_AdjustNodePointersRecursive(OptNode* node, intptr_t base, const void* threshold,
										  intptr_t delta) {
	char* address;
	int childIndex;

	if (node == NULL) {
		DebugPrintf("NULL nodePtr in PtrAdjustNode()");
	}

	if (node->pName != NULL) {
		node->pName += base;
		if ((void*)node->pName >= threshold) {
			node->pName += delta;
		}
	}
	if (node->param2 != NULL && node->nodeType != OPT_TEXTURE_REF) {
		address = (char*)node->param2 + base;
		if (address >= (const char*)threshold) {
			address += delta;
		}
		node->param2 = address;
	}
	if (node->nodeType == OPT_NODEREF && node->param1 != 0) {
		address = (char*)node->param1 + base;
		if (address >= (const char*)threshold) {
			address += delta;
		}
		node->param1 = (intptr_t)address;
	}
	if (node->nodeType == OPT_TEXTURE) {
		OptTextureData* textureData = (OptTextureData*)node->param2;

		if (textureData->paletteType == 0) {
			address = (char*)(uintptr_t)textureData->paletteAddress + base;
			if (address >= (const char*)threshold) {
				address += delta;
			}
			textureData->paletteAddress = (uint32_t)(uintptr_t)address;
		}
	}
	if (node->pChildren != NULL) {
		address = (char*)node->pChildren + base;
		if (address >= (const char*)threshold) {
			address += delta;
		}
		node->pChildren = (OptNode**)address;
		for (childIndex = 0; childIndex < node->childCount; ++childIndex) {
			if (node->pChildren[childIndex] != NULL) {
				node->pChildren[childIndex] = (OptNode*)((char*)node->pChildren[childIndex] + base);
				if ((void*)node->pChildren[childIndex] >= threshold) {
					node->pChildren[childIndex] = (OptNode*)((char*)node->pChildren[childIndex] + delta);
				}
				OptModel_AdjustNodePointersRecursive(node->pChildren[childIndex], base, threshold, delta);
			}
		}
	}
}

// FUNCTION: XWA 0x484A30
void OptModel_AdjustOptimizedPolyObjectPatchPointers(OptimizedPolyObject* model, const void* threshold,
													 int delta) {
	intptr_t base;
	char* address;
	int rootIndex;

	base = (char*)model - (char*)model->selfMarker;
	model->selfMarker = (char*)model->selfMarker + base;
	if (model->selfMarker != model) {
		DebugPrintf("bad logic in PtrAdjustOptimizedPolyObjectPatch()");
	}
	if (model->rootNodes != NULL) {
		address = (char*)model->rootNodes + base;
		if (address >= (const char*)threshold) {
			address += delta;
		}
		model->rootNodes = (OptNode**)address;
		for (rootIndex = 0; rootIndex < model->rootNodeCount; ++rootIndex) {
			if (model->rootNodes[rootIndex] != NULL) {
				model->rootNodes[rootIndex] = (OptNode*)((char*)model->rootNodes[rootIndex] + base);
				if ((void*)model->rootNodes[rootIndex] >= threshold) {
					model->rootNodes[rootIndex] = (OptNode*)((char*)model->rootNodes[rootIndex] + delta);
				}
				OptModel_AdjustNodePointersRecursive(model->rootNodes[rootIndex], base, threshold, delta);
			}
		}
	}
}

// FUNCTION: XWA 0x4CCB00
uint16_t OptModel_LoadFileToHandle(const char* fileName, int* outVersion) {
#ifdef XWA_MODERN
	return XwaOptNative_LoadFile(fileName, outVersion);
#else
	FILE* stream;
	int version;
	int size;
	uint16_t handle;
	OptimizedPolyObject* model;

	*outVersion = 0;
	File_OpenGlobalStream(fileName, "rb", 0, 0);
	stream = (FILE*)g_stream;
	if (stream == NULL) {
		return 0;
	}

	fread(&version, 1, 4, stream);
	if (version > 0) {
		size = version;
		version = 0;
	} else {
		version = -version;
		fread(&size, 1, 4, stream);
	}
	/* The original goes on with the closed file. */
	if (version < 2) {
		fclose(stream);
	}

	if (g_loadOptBufSize < size && g_loadOptBufHandle != 0) {
		Memory_FreeHandle("LOADOPTBUF", g_loadOptBufHandle);
		g_loadOptBufHandle = 0;
		g_loadOptBufSize = 0;
	}
	if (g_loadOptBufHandle == 0) {
		g_loadOptBufHandle = Memory_AllocHandle("LOADOPTBUF", size);
		if (g_loadOptBufHandle == 0) {
			FeDiskIo_FatalError(0);
		}
		g_loadOptBufSize = size;
	}

	handle = g_loadOptBufHandle;
	model = (OptimizedPolyObject*)Memory_LockHandle(g_loadOptBufHandle);
	fread(model, 1, size, stream);
	fclose(stream);
	OptModel_AdjustOptimizedPolyObjectPointers(model);
	*outVersion = version;
	Memory_UnlockHandle(handle);
	return handle;
#endif
}

// FUNCTION: XWA 0x4850F0
void OptModel_DeleteBytes(OptimizedPolyObject* model, int modelSize, void* cutPoint, int cutSize) {
	uint8_t* cutEnd;

	if (model == NULL || modelSize < 1) {
		DebugPrintf("bad parameters to DeleteBytesFromModel()");
	}
	if (cutSize < 0) {
		DebugPrintf("negative cutSize in DeleteBytesFromModel()");
	}
	if ((uint8_t*)cutPoint < (uint8_t*)model || (uint8_t*)cutPoint >= (uint8_t*)model + modelSize) {
		DebugPrintf("cutPoint outside of model in DeleteBytesFromModel()");
	}
	if (cutSize != 0) {
		cutEnd = (uint8_t*)cutPoint + cutSize;
		if (cutEnd - 1 >= (uint8_t*)model + modelSize) {
			DebugPrintf("cut range exceeds model data in DeleteBytesFromModel()");
		}
		memmove(cutPoint, cutEnd, modelSize - ((uint8_t*)cutPoint - (uint8_t*)model) - cutSize);
		OptModel_AdjustOptimizedPolyObjectPatchPointers(model, cutEnd, -cutSize);
	}
}

// FUNCTION: XWA 0x4CCE50
void OptModel_ScaleTexturePaletteBrightness16Bpp(float brightnessScale, const uint16_t* srcPalette,
												 uint16_t* dstPalette, int entryCount, int isRgb555) {
	int i;

	if (entryCount <= 0) {
		return;
	}

	for (i = 0; i < entryCount; ++i) {
		uint16_t src;
		int blue5;
		int green6;
		int red5;

		src = srcPalette[i];
		blue5 = src & 0x1f;
		src >>= 5;
		green6 = src & 0x3f;
		red5 = (src >> 6) & 0x1f;

		if (red5 != 0 || green6 != 0 || blue5 != 0) {
			float red;
			float green;
			float blue;
			float maxComponent;
			float scaledMax;
			float scale;
			float scaledRed;
			float scaledGreen;
			float scaledBlue;
			int outRed;
			int outGreen;
			int outBlue;
			int packed;

			blue = (float)blue5 * 0.032258064f;
			red = (float)red5 * 0.032258064f;
			green = (float)green6 * 0.015873017f;
			maxComponent = red;
			if (green > maxComponent) {
				maxComponent = green;
			}
			if (blue > maxComponent) {
				maxComponent = blue;
			}

			scaledMax = maxComponent * brightnessScale;
			if (scaledMax > 1.0f) {
				scaledMax = 1.0f;
			}
			scale = scaledMax / maxComponent;

			scaledRed = scale * red;
			scaledGreen = scale * green;
			scaledBlue = scale * blue;

			if (isRgb555) {
				outRed = (int)(scaledRed * 31.0f - -0.5f);
				if (outRed > 31) {
					outRed = 31;
				}
				outGreen = (int)(scaledGreen * 31.0f - -0.5f);
				if (outGreen > 31) {
					outGreen = 31;
				}
				outBlue = (int)(scaledBlue * 31.0f - -0.5f);
				if (outBlue > 31) {
					outBlue = 31;
				}
				packed = (outRed << 10) | (outGreen << 5) | outBlue;
			} else {
				outRed = (int)(scaledRed * 31.0f - -0.5f);
				if (outRed > 31) {
					outRed = 31;
				}
				outGreen = (int)(scaledGreen * 63.0f - -0.5f);
				if (outGreen > 63) {
					outGreen = 63;
				}
				outBlue = (int)(scaledBlue * 31.0f - -0.5f);
				if (outBlue > 31) {
					outBlue = 31;
				}
				packed = (outRed << 11) | (outGreen << 5) | outBlue;
			}

			dstPalette[i] = packed;
		}
	}
}

// FUNCTION: XWA 0x4CCD40
void OptModel_PrepareTexturePalette(uint16_t* palette) {
	uint16_t* brightPalette;
	float brightnessScale;
	int isRgb555;

	if (!g_useHardware3D) {
		RgbTriplet softwarePalette[4096];
		int i;

		for (i = 0; i < 4096; ++i) {
			unsigned int color;

			color = palette[i];
			softwarePalette[i].b = (uint8_t)((color & 0x1f) << 1);
			color >>= 5;
			softwarePalette[i].g = (uint8_t)(color & 0x3f);
			softwarePalette[i].r = (uint8_t)(((color >> 6) & 0x1f) << 1);
		}

		FlightPalette_Build16BppRange(softwarePalette, palette, 0, 4096);
		return;
	}

	brightPalette = palette + 2048;
	ModelTexture_FilterHardwarePalette(palette);
	brightnessScale =
		(float)g_gameConfig.brightness[NetSession_GetPlayerCount() > 1] * g_optModelBrightnessConfigScale;
	brightnessScale = brightnessScale * g_optModelBrightnessRangeScale - g_optModelBrightnessOffset;

	if (brightPalette[256] != 0) {
		isRgb555 = Display_IsPixelFormat555();
		OptModel_ScaleTexturePaletteBrightness16Bpp(1.0f, palette, palette, 256, isRgb555);
	}

	isRgb555 = Display_IsPixelFormat555();
	OptModel_ScaleTexturePaletteBrightness16Bpp(brightnessScale, brightPalette, brightPalette, 256, isRgb555);
}

// FUNCTION: XWA 0x4CCC40
int OptModel_PrepareTextures(OptNode* node, OptimizedPolyObject* model, int modelSize) {
	if (node == NULL) {
		return modelSize;
	}

	if (node->nodeType != OPT_NODEREF) {
		if (node->nodeType == OPT_TEXTURE) {
			OptTextureData* textureData;
			int dataSize;
			uint16_t* palette;
			uint8_t* texels;

			textureData = (OptTextureData*)node->param2;
			dataSize = textureData->width;
			palette = (uint16_t*)(uintptr_t)textureData->paletteAddress;
			texels = (uint8_t*)(textureData + 1);
			if (dataSize * textureData->height == textureData->textureSize) {
				dataSize = textureData->dataSize;
			} else {
				dataSize *= textureData->height;
			}
			if ((uint8_t*)palette == texels + dataSize) {
				OptModel_PrepareTexturePalette(palette);
			}

			if (!g_keepFullResTextures && textureData->width > 8 && textureData->height > 8) {
				int oldPixelBytes;
				int width;
				int height;

				width = textureData->width;
				height = textureData->height;
				oldPixelBytes = width * height;
				height >>= 1;
				width >>= 1;
				textureData->height = height;
				textureData->dataSize -= oldPixelBytes;
				textureData->textureSize = height * width;
				textureData->width = width;

				OptModel_DeleteBytes(model, modelSize, texels, oldPixelBytes);
				modelSize -= oldPixelBytes;
				if (node->childCount != 0) {
					void* alphaData;

					alphaData = node->pChildren[0]->param2;
					node->pChildren[0]->param1 -= oldPixelBytes;
					OptModel_DeleteBytes(model, modelSize, alphaData, oldPixelBytes);
					modelSize -= oldPixelBytes;
				}
			}
		}
	} else {
		node->param1 = 0;
	}

	{
		int childIndex;

		for (childIndex = 0; childIndex < node->childCount; ++childIndex) {
			modelSize = OptModel_PrepareTextures(*(node->pChildren + childIndex), model, modelSize);
		}
	}

	return modelSize;
}

// FUNCTION: XWA 0x4CD1A0
int OptModel_ReplaceTextureNodesWithRefsRecursive(OptNode* node, OptimizedPolyObject* model,
												  D3DInfoNode** textures, int textureRefIndex,
												  int* modelSize) {
	int childIndex;

	if (node == NULL) {
		return textureRefIndex;
	}

	if (node->nodeType == OPT_TEXTURE) {
		OptTextureData* textureData;
		int dataSize;
		int cutSize;
		uint8_t* cutPoint;

		textureData = (OptTextureData*)node->param2;
		dataSize = textureData->width * textureData->height;
		if (dataSize == textureData->textureSize) {
			cutSize = textureData->dataSize + sizeof(OptTextureData);
		} else {
			cutSize = dataSize + sizeof(OptTextureData);
		}
		if (dataSize == textureData->textureSize) {
			dataSize = textureData->dataSize;
		}
		if ((uint8_t*)(textureData + 1) + dataSize == (uint8_t*)(uintptr_t)textureData->paletteAddress) {
			cutSize += 0x2000;
		}
		if (node->childCount != 0) {
			cutSize += (int)node->pChildren[0]->param1 + sizeof(OptNode);
		}

		cutPoint = (uint8_t*)(node + 1);
		if (node->pName != NULL) {
			cutPoint += strlen(node->pName) + 1;
		}
		node->nodeType = OPT_TEXTURE_REF;
		node->childCount = 0;
		node->pChildren = NULL;
		node->param1 = 1;
		node->param2 = textures[textureRefIndex];
		OptModel_DeleteBytes(model, *modelSize, cutPoint, cutSize);
		*modelSize -= cutSize;
		return textureRefIndex + 1;
	}

	for (childIndex = 0; childIndex < node->childCount; ++childIndex) {
		textureRefIndex = OptModel_ReplaceTextureNodesWithRefsRecursive(node->pChildren[childIndex], model,
																		textures, textureRefIndex, modelSize);
	}
	return textureRefIndex;
}

// FUNCTION: XWA 0x4CD2A0
void OptModel_ResolveTextureRefsRecursive(OptNode* node, OptimizedPolyObject* model, int* modelSize) {
	int childIndex;

	if (node == NULL) {
		return;
	}

	if (node->nodeType == OPT_NODEREF) {
		OptNode* resolvedNode;

		resolvedNode = OptModel_ResolveNodeRef(node, model);
		if (resolvedNode == NULL) {
			return;
		}
		if (resolvedNode->nodeType == OPT_TEXTURE_REF) {
			char* refName;
			void* d3dInfo;
			int cutSize;

			refName = (char*)node->param2;
			d3dInfo = resolvedNode->param2;
			cutSize = strlen(refName) + 1;
			node->nodeType = OPT_TEXTURE_REF;
			node->childCount = 0;
			node->pChildren = NULL;
			node->param1 = 0;
			node->param2 = d3dInfo;
			OptModel_DeleteBytes(model, *modelSize, refName, cutSize);
			*modelSize -= cutSize;
			return;
		}
	}

	for (childIndex = 0; childIndex < node->childCount; ++childIndex) {
		OptModel_ResolveTextureRefsRecursive(node->pChildren[childIndex], model, modelSize);
	}
}

// FUNCTION: XWA 0x441750
void D3DInfo_InitPool(void) {
	unsigned int i;

	for (i = 0; i < XWA_D3DINFO_POOL_COUNT - 1; ++i) {
		memset(&g_d3dInfoPool[i], 0, sizeof(g_d3dInfoPool[i]));
		g_d3dInfoPool[i].next = &g_d3dInfoPool[i + 1];
		g_d3dInfoPool[i].prev = NULL;
	}
	memset(&g_d3dInfoPool[i], 0, sizeof(g_d3dInfoPool[i]));
	g_d3dInfoPool[i].next = NULL;
	g_d3dInfoPool[i].prev = NULL;
	g_d3dInfoListHead = NULL;
	g_d3dInfoActiveCount = 0;
	g_d3dInfoFreeListHead = g_d3dInfoPool;
}

// FUNCTION: XWA 0x441860
void D3DInfo_ReleaseAll(void) {
	if (g_d3dInfoActiveCount != 0) {
		while (g_d3dInfoListHead != NULL) {
			g_d3dInfoListHead->refCount = 1;
			D3DInfo_Release(g_d3dInfoListHead);
		}
	}
}

/* An inline function of the original. D3DInfo_CreateFromOptTexture contains its code twice. */
static __inline D3DInfoNode* D3DInfo_AllocOrReuse(int textureId) {
	D3DInfoNode* node;

	if (textureId != 0) {
		for (node = g_d3dInfoListHead; node != NULL; node = node->next) {
			if (node->textureId == textureId) {
				++node->refCount;
				return node;
			}
		}
	}

	node = g_d3dInfoFreeListHead;
	if (node == NULL) {
#ifdef XWA_MODERN
		DebugPrintf("%s", "Not enough D3DTextures\n");
#else
		OutputDebugStringA("Not enough D3DTextures\n");
#endif
		++g_d3dInfoListHead->refCount;
		return g_d3dInfoListHead;
	}

	g_d3dInfoFreeListHead = node->next;
	if (g_d3dInfoListHead != NULL) {
		g_d3dInfoListHead->prev = node;
	}
	node->next = g_d3dInfoListHead;
	node->prev = NULL;
	g_d3dInfoListHead = node;
	++g_d3dInfoActiveCount;
	node->textureId = textureId;
	node->refCount = 1;
	return node;
}

/* Scratch buffer holding the extracted lightmap plane for the whole mip chain
 * (256x256 base + mips = 87360 texels). Reused per texture; consumed inside
 * D3DInfo_CreateFromOptTexture before the next call. */
// GLOBAL: XWA 0x64D1B0
uint8_t g_d3dLightmapScratchPixels[87360];

// FUNCTION: XWA 0x4418A0
D3DInfoNode* D3DInfo_CreateFromOptTexture(char* textureName, int textureId, OptTextureData* textureData,
										  void* pixelData, void* alphaData, uint16_t* brightPalette,
										  uint16_t* palette) {
	OptTextureData* sourceTexture;
	int width;
	int height;
	D3DInfoNode* d3dInfo;
	int mipLevelCount;
	int minDimension;
	int mipLevel;
	int lightmapRemapIndex;
	int lightmapEnabled;
	Std3DTextureFormatMode fmt;
	Std3DVBuffer baseVBuffers[6];
	Std3DVBuffer lightmapVBuffers[6];
	Std3DVBuffer* apSrcRasters[6];
	Std3DTextureSurface* apLightmapSurfaces[6];
	void* apPalettes[6];
	Std3DTextureSurface* apOutSurfaces[6];
	Std3DVBuffer* apSrcVBuffers[6];
	void* apAlphaMasks[6];

	sourceTexture = textureData;
	width = sourceTexture->width;
	height = sourceTexture->height;
	if (width != 0 && height != 0) {

		d3dInfo = D3DInfo_AllocOrReuse(textureId);
		if (d3dInfo->mipLevelCount != 0) {
			return d3dInfo;
		}

		mipLevelCount = 1;
		if (sourceTexture->width * sourceTexture->height == sourceTexture->textureSize) {
			minDimension = sourceTexture->width;
			if (sourceTexture->width >= sourceTexture->height) {
				minDimension = sourceTexture->height;
			}
			if (minDimension >= 256) {
				mipLevelCount = 6;
			} else if (minDimension >= 128) {
				mipLevelCount = 5;
			} else if (minDimension >= 64) {
				mipLevelCount = 4;
			} else if (minDimension >= 32) {
				mipLevelCount = 3;
			} else {
				mipLevelCount = (minDimension >= 16) + 1;
			}
		}
		lightmapEnabled = brightPalette[256];
		lightmapRemapIndex = palette[256];
		if (lightmapRemapIndex < 0) {
			DebugPrintf("NEGATIVE REMAP INDEX");
		}

		{
			int lightmapCount;
			int lightmapStopped;

			/* Two parallel arrays of six source rasters: the base texel data and, for
			 * self-illuminated textures, the extracted lightmap plane. std3D_CreateMipSurface
			 * consumes them level-by-level and fills the surface handle arrays. */
			memset(baseVBuffers, 0, sizeof(baseVBuffers));
			memset(lightmapVBuffers, 0, sizeof(lightmapVBuffers));
			memset(apSrcRasters, 0, sizeof(apSrcRasters));
			memset(apSrcVBuffers, 0, sizeof(apSrcVBuffers));
			memset(apOutSurfaces, 0, sizeof(apOutSurfaces));
			memset(apLightmapSurfaces, 0, sizeof(apLightmapSurfaces));
			memset(apPalettes, 0, sizeof(apPalettes));
			memset(apAlphaMasks, 0, sizeof(apAlphaMasks));
			for (mipLevel = 0; mipLevel < 6; ++mipLevel) {
				apSrcRasters[mipLevel] = &baseVBuffers[mipLevel];
				apSrcVBuffers[mipLevel] = &lightmapVBuffers[mipLevel];
			}

			{
				int offset = 0;

				lightmapCount = 0;
				lightmapStopped = 0;
				for (mipLevel = 0; mipLevel < mipLevelCount; ++mipLevel) {
					baseVBuffers[mipLevel].pixels = (uint8_t*)pixelData + offset;
					baseVBuffers[mipLevel].storageType = 0;
					baseVBuffers[mipLevel].raster.width = (uint32_t)width;
					baseVBuffers[mipLevel].raster.height = (uint32_t)height;
					baseVBuffers[mipLevel].raster.rowPitch = (uint32_t)width;
					baseVBuffers[mipLevel].raster.sourceType = 0; /* 8-bit indexed source */
					baseVBuffers[mipLevel].raster.bitsPerPixel = 8;
					if (alphaData != NULL) {
						apPalettes[mipLevel] = (uint8_t*)alphaData + offset;
					}

					/* Extract this mip's lightmap plane while the chain is still consecutive.
					 * brightPalette[256] gates lightmap generation; palette[] flags lit texels
					 * and palette[256] remaps index 0 so the glow survives color-key. */
					if (lightmapEnabled != 0 && textureName != NULL && textureName[0] != '_' &&
						!lightmapStopped) {
						const uint8_t* srcPixel = (const uint8_t*)pixelData + offset;
						uint8_t* lightmapPixel = &g_d3dLightmapScratchPixels[offset];
						int hasLightmap = 0;
						int remainingPixels = width * height;

						while (remainingPixels != 0) {
							uint8_t index = *srcPixel++;

							if (palette[index] != 0) {
								hasLightmap = 1;
								if (index == 0) {
									index = (uint8_t)lightmapRemapIndex;
								}
								*lightmapPixel = index;
							} else {
								*lightmapPixel = 0;
							}
							++lightmapPixel;
							--remainingPixels;
						}
						if (!hasLightmap) {
							lightmapStopped = 1;
						} else {
							lightmapVBuffers[mipLevel].pixels = &g_d3dLightmapScratchPixels[offset];
							lightmapVBuffers[mipLevel].storageType = 0;
							lightmapVBuffers[mipLevel].raster.width = (uint32_t)width;
							lightmapVBuffers[mipLevel].raster.height = (uint32_t)height;
							lightmapVBuffers[mipLevel].raster.rowPitch = (uint32_t)width;
							lightmapVBuffers[mipLevel].raster.sourceType = 0;
							lightmapVBuffers[mipLevel].raster.bitsPerPixel = 8;
							if (lightmapCount != mipLevel) {
								DebugPrintf("**WARNING: non-consecutive lightmaps in CreateD3DfromTexture()");
							}
							++lightmapCount;
						}
					}

					offset += width * height;
					width >>= 1;
					height >>= 1;
				}
			}

			/* Select the base destination texel format and prime its converter from the
			 * bright palette: RGBA4444 when a separate alpha plane exists, PAL8 when the
			 * device keeps palettized textures, otherwise straight RGB565. */
			if (alphaData != NULL) {
				fmt = STD3D_TEXFMT_RGBA4444;
				std3D_ConvertTexTo4444(brightPalette, NULL, 256);
			} else if (g_usePalettizedTextures) {
				fmt = STD3D_TEXFMT_PAL8;
				std3D_CreatePaletteForTexture(brightPalette);
			} else {
				fmt = STD3D_TEXFMT_RGB565;
				std3D_CopyPaletteToScratch16(brightPalette, 256);
			}
			std3D_CreateMipSurface(apOutSurfaces, apSrcRasters, fmt, apPalettes, mipLevelCount,
								   g_hwMipmapFilter);

			/* Lightmap surfaces are RGBA1555. palette[0] is temporarily forced to the
			 * color-escape-bypass glow color (saved into the remap slot and restored). */
			if (lightmapVBuffers[0].pixels != NULL && lightmapCount != 0) {
				int8_t hasAlphaTexture = g_pStd3DCurDevice->caps.bAlphaTexture;

				palette[lightmapRemapIndex] = palette[0];
				if (hasAlphaTexture) {
					uint16_t glow = g_flightTextPalette[g_flightColorEscapeBypassChar];
					palette[0] = glow;
					std3D_ConvertTexTo1555(palette, glow, 256);
					palette[0] = palette[lightmapRemapIndex];
				} else {
					palette[0] = g_flightTextPalette[g_flightColorEscapeBypassChar];
					std3D_CopyPaletteToScratch16(palette, 256);
					palette[0] = palette[lightmapRemapIndex];
				}
				palette[lightmapRemapIndex] = 0;
				std3D_CreateMipSurface(apLightmapSurfaces, apSrcVBuffers, STD3D_TEXFMT_RGBA1555, apAlphaMasks,
									   lightmapCount, g_hwMipmapFilter);
			}

			d3dInfo->mipLevelCount = mipLevelCount;
			for (mipLevel = 0; mipLevel < mipLevelCount; ++mipLevel) {
				d3dInfo->baseMipSurfaces[mipLevel] = apOutSurfaces[mipLevel];
				d3dInfo->lightmapMipSurfaces[mipLevel] = apLightmapSurfaces[mipLevel];
			}
			d3dInfo->hasAlphaData = (uint8_t)(uintptr_t)alphaData;
			d3dInfo->textureData = *textureData;
			return d3dInfo;
		}
	}

	return D3DInfo_AllocOrReuse(textureId);
}

// FUNCTION: XWA 0x4CD100
int OptModel_UploadTextureNodesRecursive(OptNode* node, D3DInfoNode** textures, int textureCount,
										 int maxTextures) {
	int childIndex;

	if (node == NULL) {
		return textureCount;
	}

	if (node->nodeType == OPT_TEXTURE) {
		OptTextureData* textureData;
		char* textureName;
		int textureId;
		void* pixelData;
		uint16_t* palette;
		uint16_t* brightPalette;
		void* alphaData;

		textureData = (OptTextureData*)node->param2;
		textureId = (int)node->param1;
		textureName = node->pName;
		pixelData = textureData + 1;
		palette = (uint16_t*)(uintptr_t)textureData->paletteAddress;
		brightPalette = palette + 2048;
		alphaData = NULL;
		if (node->childCount != 0) {
			alphaData = node->pChildren[0]->param2;
		}
		textures[textureCount] = D3DInfo_CreateFromOptTexture(textureName, textureId, textureData, pixelData,
															  alphaData, brightPalette, palette);
		return textureCount + 1;
	}

	for (childIndex = 0; childIndex < node->childCount; ++childIndex) {
		textureCount = OptModel_UploadTextureNodesRecursive(node->pChildren[childIndex], textures,
															textureCount, maxTextures);
	}
	return textureCount;
}

// FUNCTION: XWA 0x4CD030
int OptModel_BuildHardwareData(OptimizedPolyObject* model, int modelSize) {
	int textureIndex;
	int rootIndex;
	D3DInfoNode* textures[200];

	if (model == NULL) {
		return modelSize;
	}

	std3D_FreePalettes();
	textureIndex = 0;
	for (rootIndex = 0; rootIndex < model->rootNodeCount; ++rootIndex) {
		textureIndex =
			OptModel_UploadTextureNodesRecursive(model->rootNodes[rootIndex], textures, textureIndex, 200);
	}
	std3D_FreePalettes();
	textureIndex = 0;
	for (rootIndex = 0; rootIndex < model->rootNodeCount; ++rootIndex) {
		textureIndex = OptModel_ReplaceTextureNodesWithRefsRecursive(model->rootNodes[rootIndex], model,
																	 textures, textureIndex, &modelSize);
	}
	for (rootIndex = 0; rootIndex < model->rootNodeCount; ++rootIndex) {
		OptModel_ResolveTextureRefsRecursive(model->rootNodes[rootIndex], model, &modelSize);
	}
	return modelSize;
}

// FUNCTION: XWA 0x485090
extern __inline OptNode* OptModel_FindNodeByName(OptNode* node, const char* name) {
	OptNode* result;
	int childIndex;

	if (node == NULL) {
		return NULL;
	}

	if (node->pName != NULL && Xwa_CrtStricmp(node->pName, name) == 0) {
		return node;
	}

	for (childIndex = 0; childIndex < node->childCount; ++childIndex) {
		result = OptModel_FindNodeByName(node->pChildren[childIndex], name);
		if (result != NULL) {
			return result;
		}
	}

	return NULL;
}

// FUNCTION: XWA 0x484FE0
OptNode* OptModel_ResolveNodeRef(OptNode* refNode, OptimizedPolyObject* model) {
	OptNode* resolvedNode;
	int rootIndex;

	while (refNode != NULL && refNode->nodeType == OPT_NODEREF) {
		resolvedNode = (OptNode*)refNode->param1;
		if (resolvedNode == NULL) {
			const char* refName = (const char*)refNode->param2;

			for (rootIndex = 0; rootIndex < model->rootNodeCount; ++rootIndex) {
				resolvedNode = OptModel_FindNodeByName(model->rootNodes[rootIndex], refName);
				if (resolvedNode != NULL) {
					break;
				}
			}
			refNode->param1 = (intptr_t)resolvedNode;
		}
		refNode = resolvedNode;
	}

	return refNode;
}

// FUNCTION: XWA 0x4417B0
void D3DInfo_Release(D3DInfoNode* d3dInfo) {
	int mipLevel;
	D3DInfoNode* next;
	D3DInfoNode* prev;

	if (d3dInfo->refCount <= 0) {
		DebugPrintf("bad D3DINFO in RleaseD3DINFO()");
	}
	--d3dInfo->refCount;
	if (d3dInfo->refCount != 0) {
		return;
	}

	for (mipLevel = 0; mipLevel < d3dInfo->mipLevelCount; ++mipLevel) {
		if (d3dInfo->baseMipSurfaces[mipLevel] != NULL) {
			std3D_DeleteTextureSurface(d3dInfo->baseMipSurfaces[mipLevel]);
			d3dInfo->baseMipSurfaces[mipLevel] = NULL;
		}
		if (d3dInfo->lightmapMipSurfaces[mipLevel] != NULL) {
			std3D_DeleteTextureSurface(d3dInfo->lightmapMipSurfaces[mipLevel]);
			d3dInfo->lightmapMipSurfaces[mipLevel] = NULL;
		}
	}
	next = d3dInfo->next;
	prev = d3dInfo->prev;
	if (prev != NULL) {
		prev->next = next;
	} else {
		g_d3dInfoListHead = next;
	}
	if (next != NULL) {
		next->prev = prev;
	}
	--g_d3dInfoActiveCount;
	memset(d3dInfo, 0, sizeof(*d3dInfo));
	d3dInfo->prev = NULL;
	d3dInfo->next = g_d3dInfoFreeListHead;
	g_d3dInfoFreeListHead = d3dInfo;
}

// FUNCTION: XWA 0x4CD340
extern __inline void OptModel_ReleaseD3DInfoRecursive(OptNode* node) {
	int childIndex;

	if (node == NULL) {
		return;
	}

	if (node->nodeType == OPT_TEXTURE_REF) {
		if (node->param1 == 1) {
			D3DInfo_Release(node->param2);
		}
		node->param2 = NULL;
	}

	for (childIndex = 0; childIndex < node->childCount; ++childIndex) {
		OptModel_ReleaseD3DInfoRecursive(node->pChildren[childIndex]);
	}
}

// FUNCTION: XWA 0x4CCA60
void OptModel_FreeHandle(uint16_t modelHandle) {
#ifdef XWA_MODERN
	XwaOptNative_FreeHandle(modelHandle);
#else
	OptimizedPolyObject* model;
	int rootIndex;

	model = (OptimizedPolyObject*)Memory_LockHandle(modelHandle);
	OptModel_AdjustOptimizedPolyObjectPointers(model);
	for (rootIndex = 0; rootIndex < model->rootNodeCount; ++rootIndex) {
		OptModel_ReleaseD3DInfoRecursive(model->rootNodes[rootIndex]);
	}
	Memory_UnlockHandle(modelHandle);
	Memory_FreeHandle("MODELFILEBUF", (MemoryHandle)(modelHandle & g_optModelHandleMask));
#endif
}

// FUNCTION: XWA 0x4CC940
uint16_t OptModel_LoadHandle(const char* fileName) {
#ifdef XWA_MODERN
	return XwaOptNative_LoadHandle(fileName);
#else
	int version;
	uint16_t loadHandle;
	uint16_t handleToFree;
	uint16_t modelHandle;
	OptimizedPolyObject* loadedModel;
	OptimizedPolyObject* model;
	int modelSize;
	int rootIndex;

	loadHandle = OptModel_LoadFileToHandle(fileName, &version);
	if (loadHandle == 0) {
		return 0;
	}

	Memory_GetHandleSize(loadHandle);
	loadedModel = (OptimizedPolyObject*)Memory_LockHandle(loadHandle);
	OptModel_AdjustOptimizedPolyObjectPointers(loadedModel);
	modelSize = OptModel_ComputeProcessedModelSize(loadedModel, 2);
	sw3d_AllocSceneModelLists();
	/* The original leaves handleToFree uninitialized for any other version. The files of the game are all
	 * version 5. */
	switch (version) {
		case 2:
			break;
		case 3:
			break;
		case 4:
			break;
		case 5:
			handleToFree = loadHandle;
			break;
	}

	for (rootIndex = 0; rootIndex < loadedModel->rootNodeCount; ++rootIndex) {
		modelSize = OptModel_PrepareTextures(loadedModel->rootNodes[rootIndex], loadedModel, modelSize);
	}
	if (g_useHardware3D) {
		modelSize = OptModel_BuildHardwareData(loadedModel, modelSize);
	}

	modelHandle = Memory_AllocHandle("MODELFILEBUF", modelSize);
	model = (OptimizedPolyObject*)Memory_LockHandle(modelHandle);
	memcpy(model, loadedModel, modelSize);
	OptModel_AdjustOptimizedPolyObjectPointers(model);
	Memory_UnlockHandle(handleToFree);
	if (handleToFree != loadHandle) {
		Memory_FreeHandle("MODELFILEBUF", handleToFree);
	}
	Memory_UnlockHandle(modelHandle);
	return (uint16_t)(modelHandle | g_optModelHandleFlag);
#endif
}
