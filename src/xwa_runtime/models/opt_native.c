#include "xwa_runtime/models/opt_native.h"

#include "aeron/byte_order.h"
#include "aeron/log.h"
#include "xwa/assets/file_io.h"
#include "xwa/assets/model_texture.h"
#include "xwa/render/renderer.h"
#include "xwa/render/std3d_device.h"
#include "xwa/util/debug.h"
#include "xwa/util/memory.h"
#include "xwa_runtime/collision/turret_lof.h"
#include "xwa_runtime/models/model_source.h"
#include "xwa_runtime/models/model_swaps.h"
#include "xwa_runtime/models/opt_synth.h"
#include "xwa_runtime/snapshot/snapshot.h"

#include <stdlib.h>
#include <string.h>

void* g_curTexturePalette;

typedef struct OptPatchVisitedList {
	uint32_t* items;
	int count;
	int capacity;
} OptPatchVisitedList;

static int XwaOptNative_BuildGraph(NativeOptimizedPolyObject* native);

static int XwaOptNative_AddressToOffset(const NativeOptimizedPolyObject* native, uint32_t address,
										uint32_t size, uint32_t* outOffset) {
	uint32_t offset;

	if (address == 0 || native == NULL || outOffset == NULL) {
		return 0;
	}
	if (address < native->serializedBase) {
		return 0;
	}

	offset = address - native->serializedBase;
	if (offset > (uint32_t)native->serializedSize || size > (uint32_t)native->serializedSize - offset) {
		return 0;
	}

	*outOffset = offset;
	return 1;
}

static void* XwaOptNative_AddressToPtr(const NativeOptimizedPolyObject* native, uint32_t address,
									   uint32_t size) {
	uint32_t offset;

	if (!XwaOptNative_AddressToOffset(native, address, size, &offset)) {
		return NULL;
	}

	return native->serializedData + offset;
}

void* XwaOptNative_GetTexturePalette(const OptNode* textureNode) {
	const NativeOptNode* nativeNode;
	const OptTextureData* textureData;

	nativeNode = (const NativeOptNode*)textureNode;
	textureData = (const OptTextureData*)textureNode->param2;
	if (textureData == NULL || textureData->paletteAddress == 0) {
		return NULL;
	}

	return (uint8_t*)textureNode->param2 + (int32_t)(textureData->paletteAddress - nativeNode->param2Address);
}

static uint32_t XwaOptNative_PtrToAddress(const NativeOptimizedPolyObject* native, const void* ptr) {
	const uint8_t* bytes;

	if (native == NULL || ptr == NULL) {
		return 0;
	}

	bytes = (const uint8_t*)ptr;
	if (bytes < native->serializedData || bytes > native->serializedData + native->serializedSize) {
		return 0;
	}

	return native->serializedBase + (uint32_t)(bytes - native->serializedData);
}

static NativeOptNode* XwaOptNative_FindNode(NativeOptimizedPolyObject* native, uint32_t address) {
	int i;

	for (i = 0; i < native->nodeCount; ++i) {
		if (native->nodes[i]->serializedAddress == address) {
			return native->nodes[i];
		}
	}

	return NULL;
}

/* A texture node of the serialized image holds this number for its D3D info
 * record: the index in g_d3dInfoPool plus one. A pointer doesn't fit there. */
static uint32_t XwaOptNative_D3DInfoToRef(const D3DInfoNode* d3dInfo) {
	return d3dInfo != NULL ? (uint32_t)(d3dInfo - g_d3dInfoPool) + 1 : 0;
}

static D3DInfoNode* XwaOptNative_D3DInfoFromRef(uint32_t ref) {
	return ref >= 1 && ref <= XWA_D3DINFO_POOL_COUNT ? &g_d3dInfoPool[ref - 1] : NULL;
}

static int XwaOptNative_AddNode(NativeOptimizedPolyObject* native, NativeOptNode* node) {
	NativeOptNode** grown;
	int newCapacity;

	if (native->nodeCount == native->nodeCapacity) {
		newCapacity = native->nodeCapacity == 0 ? 64 : native->nodeCapacity * 2;
		grown = (NativeOptNode**)realloc(native->nodes, (size_t)newCapacity * sizeof(*native->nodes));
		if (grown == NULL) {
			return 0;
		}

		native->nodes = grown;
		native->nodeCapacity = newCapacity;
	}

	native->nodes[native->nodeCount++] = node;
	return 1;
}

static void XwaOptNative_FreeGraph(NativeOptimizedPolyObject* native) {
	int i;

	if (native == NULL) {
		return;
	}

	if (native->nodes != NULL) {
		for (i = 0; i < native->nodeCount; ++i) {
			free(native->nodes[i]->node.pChildren);
			free(native->nodes[i]);
		}
		free(native->nodes);
	}

	free(native->model.rootNodes);
	native->model.rootNodes = NULL;
	native->nodes = NULL;
	native->nodeCount = 0;
	native->nodeCapacity = 0;
}

void XwaOptNative_Destroy(NativeOptimizedPolyObject* native) {
	if (native == NULL) {
		return;
	}

	XwaOptNative_FreeGraph(native);
	free(native->serializedData);
	native->serializedData = NULL;
	native->serializedSize = 0;
	OptSynth_Free(native->synth);
	native->synth = NULL;
}

/* Copies the serialized model and rebuilds its graph. A synthesized model's
 * side data moves to the copy: payload offsets are unchanged by the clone. */
static int XwaOptNative_Clone(NativeOptimizedPolyObject* dst, NativeOptimizedPolyObject* src) {
	uint8_t* serializedCopy;

	if (dst == NULL || src == NULL || src->serializedData == NULL || src->serializedSize <= 0) {
		return 0;
	}

	serializedCopy = (uint8_t*)malloc((size_t)src->serializedSize);
	if (serializedCopy == NULL) {
		return 0;
	}
	memcpy(serializedCopy, src->serializedData, (size_t)src->serializedSize);

	memset(dst, 0, sizeof(*dst));
	dst->serializedData = serializedCopy;
	dst->serializedSize = src->serializedSize;
	dst->serializedBase = src->serializedBase;
	dst->rootNodesAddress = src->rootNodesAddress;
	dst->model.selfMarker = &dst->model;
	dst->model.reserved = src->model.reserved;
	dst->model.rootNodeCount = src->model.rootNodeCount;

	if (!XwaOptNative_BuildGraph(dst)) {
		XwaOptNative_Destroy(dst);
		return 0;
	}

	dst->synth = src->synth;
	src->synth = NULL;
	return 1;
}

static NativeOptNode* XwaOptNative_ParseNode(NativeOptimizedPolyObject* native, uint32_t address) {
	uint8_t* raw;
	NativeOptNode* existing;
	NativeOptNode* node;
	uint32_t offset;
	uint32_t nameAddress;
	uint32_t childrenAddress;
	int32_t nodeType;
	int32_t childCount;
	int32_t param1;
	uint32_t param2Address;
	int i;

	if (!XwaOptNative_AddressToOffset(native, address, 24, &offset)) {
		Aeron_LogError("xwa.assets", "Invalid OPT node address 0x%08x", address);
		return NULL;
	}

	existing = XwaOptNative_FindNode(native, address);
	if (existing != NULL) {
		return existing;
	}

	raw = native->serializedData + offset;
	nameAddress = Aeron_ReadU32Le(raw + 0);
	nodeType = Aeron_ReadI32Le(raw + 4);
	childCount = Aeron_ReadI32Le(raw + 8);
	childrenAddress = Aeron_ReadU32Le(raw + 12);
	param1 = Aeron_ReadI32Le(raw + 16);
	param2Address = Aeron_ReadU32Le(raw + 20);

	if (childCount < 0) {
		Aeron_LogError("xwa.assets", "Invalid OPT node child count %d at 0x%08x", childCount, address);
		return NULL;
	}

	node = (NativeOptNode*)calloc(1, sizeof(*node));
	if (node == NULL) {
		return NULL;
	}

	node->serializedAddress = address;
	node->param2Address = param2Address;
	node->node.nodeType = (OptNodeType)nodeType;
	node->node.childCount = childCount;
	node->node.param1 = param1;
	node->node.pName = (char*)XwaOptNative_AddressToPtr(native, nameAddress, 1);

	if (param2Address != 0) {
		if (node->node.nodeType == OPT_TEXTURE_REF) {
			node->node.param2 = XwaOptNative_D3DInfoFromRef(param2Address);
		} else {
			node->node.param2 = XwaOptNative_AddressToPtr(native, param2Address, 1);
		}
	}

	if (!XwaOptNative_AddNode(native, node)) {
		free(node);
		return NULL;
	}

	if (node->node.nodeType == OPT_NODEREF && param1 != 0) {
		uint32_t unusedOffset;

		node->node.param1 = 0;
		if (XwaOptNative_AddressToOffset(native, (uint32_t)param1, 24, &unusedOffset)) {
			NativeOptNode* refNode = XwaOptNative_ParseNode(native, (uint32_t)param1);
			node->node.param1 = (intptr_t)(refNode ? &refNode->node : NULL);
		}
	}

	if (childCount > 0 && childrenAddress != 0) {
		uint8_t* children =
			(uint8_t*)XwaOptNative_AddressToPtr(native, childrenAddress, (uint32_t)childCount * 4);
		if (children == NULL) {
			Aeron_LogError("xwa.assets", "Invalid OPT children table 0x%08x", childrenAddress);
			return NULL;
		}

		node->node.pChildren = (OptNode**)calloc((size_t)childCount, sizeof(*node->node.pChildren));
		if (node->node.pChildren == NULL) {
			return NULL;
		}

		for (i = 0; i < childCount; ++i) {
			uint32_t childAddress = Aeron_ReadU32Le(children + i * 4);
			if (childAddress != 0) {
				NativeOptNode* child = XwaOptNative_ParseNode(native, childAddress);
				if (child == NULL) {
					return NULL;
				}
				node->node.pChildren[i] = &child->node;
			}
		}
	}

	return node;
}

static int XwaOptNative_BuildGraph(NativeOptimizedPolyObject* native) {
	uint8_t* rootTable;
	int i;

	XwaOptNative_FreeGraph(native);

	if (native->model.rootNodeCount < 0) {
		Aeron_LogError("xwa.assets", "Invalid OPT root node count %d", native->model.rootNodeCount);
		return 0;
	}

	if (native->model.rootNodeCount == 0) {
		return 1;
	}

	rootTable = (uint8_t*)XwaOptNative_AddressToPtr(native, native->rootNodesAddress,
													(uint32_t)native->model.rootNodeCount * 4);
	if (rootTable == NULL) {
		Aeron_LogError("xwa.assets", "Invalid OPT root node table 0x%08x", native->rootNodesAddress);
		return 0;
	}

	native->model.rootNodes =
		(OptNode**)calloc((size_t)native->model.rootNodeCount, sizeof(*native->model.rootNodes));
	if (native->model.rootNodes == NULL) {
		return 0;
	}

	for (i = 0; i < native->model.rootNodeCount; ++i) {
		uint32_t rootAddress = Aeron_ReadU32Le(rootTable + i * 4);
		if (rootAddress != 0) {
			NativeOptNode* root = XwaOptNative_ParseNode(native, rootAddress);
			if (root == NULL) {
				return 0;
			}
			native->model.rootNodes[i] = &root->node;
		}
	}

	return 1;
}

int XwaOptNative_InitFromBytes(NativeOptimizedPolyObject* native, uint8_t* data, int size) {
	uint32_t selfMarker;

	if (native == NULL || data == NULL || size < 14) {
		return 0;
	}

	memset(native, 0, sizeof(*native));
	native->serializedData = data;
	native->serializedSize = size;

	selfMarker = Aeron_ReadU32Le(data);
	native->serializedBase = selfMarker;
	native->model.selfMarker = &native->model;
	native->model.reserved = Aeron_ReadU16Le(data + 4);
	native->model.rootNodeCount = Aeron_ReadI32Le(data + 6);
	native->rootNodesAddress = Aeron_ReadU32Le(data + 10);

	return XwaOptNative_BuildGraph(native);
}

static int XwaOptNative_PatchVisitedContains(const OptPatchVisitedList* visited, uint32_t address) {
	int i;

	for (i = 0; i < visited->count; ++i) {
		if (visited->items[i] == address) {
			return 1;
		}
	}

	return 0;
}

static int XwaOptNative_PatchVisitedAdd(OptPatchVisitedList* visited, uint32_t address) {
	uint32_t* grown;
	int newCapacity;

	if (XwaOptNative_PatchVisitedContains(visited, address)) {
		return 0;
	}

	if (visited->count == visited->capacity) {
		newCapacity = visited->capacity == 0 ? 64 : visited->capacity * 2;
		grown = (uint32_t*)realloc(visited->items, (size_t)newCapacity * sizeof(*visited->items));
		if (grown == NULL) {
			return 0;
		}

		visited->items = grown;
		visited->capacity = newCapacity;
	}

	visited->items[visited->count++] = address;
	return 1;
}

static uint32_t XwaOptNative_AdjustSerializedAddress(uint32_t address, uint32_t thresholdAddress, int delta) {
	if (address != 0 && address >= thresholdAddress) {
		return (uint32_t)((int32_t)address + delta);
	}

	return address;
}

static void XwaOptNative_PatchAddressField(uint8_t* field, uint32_t thresholdAddress, int delta) {
	uint32_t address = Aeron_ReadU32Le(field);
	Aeron_WriteU32Le(field, XwaOptNative_AdjustSerializedAddress(address, thresholdAddress, delta));
}

static int XwaOptNative_PatchRawNodeRecursive(NativeOptimizedPolyObject* native, uint32_t nodeAddress,
											  uint32_t thresholdAddress, int delta,
											  OptPatchVisitedList* visited) {
	uint8_t* raw;
	uint32_t offset;
	int32_t nodeType;
	int32_t childCount;
	uint32_t childrenAddress;
	int i;

	if (nodeAddress == 0 || !XwaOptNative_PatchVisitedAdd(visited, nodeAddress)) {
		return 1;
	}

	if (!XwaOptNative_AddressToOffset(native, nodeAddress, 24, &offset)) {
		return 0;
	}

	raw = native->serializedData + offset;
	nodeType = Aeron_ReadI32Le(raw + 4);
	childCount = Aeron_ReadI32Le(raw + 8);
	childrenAddress = Aeron_ReadU32Le(raw + 12);

	XwaOptNative_PatchAddressField(raw + 0, thresholdAddress, delta);
	if (Aeron_ReadU32Le(raw + 20) != 0 && nodeType != OPT_TEXTURE_REF) {
		XwaOptNative_PatchAddressField(raw + 20, thresholdAddress, delta);
	}
	if (nodeType == OPT_NODEREF && Aeron_ReadU32Le(raw + 16) != 0) {
		XwaOptNative_PatchAddressField(raw + 16, thresholdAddress, delta);
	}
	if (nodeType == OPT_TEXTURE && Aeron_ReadU32Le(raw + 20) != 0) {
		uint8_t* texture = (uint8_t*)XwaOptNative_AddressToPtr(native, Aeron_ReadU32Le(raw + 20), 8);
		if (texture != NULL && Aeron_ReadI32Le(texture + 4) == 0) {
			XwaOptNative_PatchAddressField(texture, thresholdAddress, delta);
		}
	}

	if (childrenAddress != 0 && childCount > 0) {
		uint8_t* children;

		XwaOptNative_PatchAddressField(raw + 12, thresholdAddress, delta);
		childrenAddress = Aeron_ReadU32Le(raw + 12);
		children = (uint8_t*)XwaOptNative_AddressToPtr(native, childrenAddress, (uint32_t)childCount * 4);
		if (children == NULL) {
			return 0;
		}

		for (i = 0; i < childCount; ++i) {
			uint8_t* childField = children + i * 4;
			uint32_t childAddress;

			XwaOptNative_PatchAddressField(childField, thresholdAddress, delta);
			childAddress = Aeron_ReadU32Le(childField);
			if (childAddress != 0 &&
				!XwaOptNative_PatchRawNodeRecursive(native, childAddress, thresholdAddress, delta, visited)) {
				return 0;
			}
		}
	}

	return 1;
}

static int XwaOptNative_PatchSerializedPointers(NativeOptimizedPolyObject* native, uint32_t thresholdAddress,
												int delta) {
	OptPatchVisitedList visited;
	uint8_t* rootTable;
	int i;

	memset(&visited, 0, sizeof(visited));

	native->rootNodesAddress =
		XwaOptNative_AdjustSerializedAddress(native->rootNodesAddress, thresholdAddress, delta);
	Aeron_WriteU32Le(native->serializedData + 10, native->rootNodesAddress);

	rootTable = (uint8_t*)XwaOptNative_AddressToPtr(native, native->rootNodesAddress,
													(uint32_t)native->model.rootNodeCount * 4);
	if (rootTable == NULL) {
		return 0;
	}

	for (i = 0; i < native->model.rootNodeCount; ++i) {
		uint8_t* rootField = rootTable + i * 4;
		uint32_t rootAddress;

		XwaOptNative_PatchAddressField(rootField, thresholdAddress, delta);
		rootAddress = Aeron_ReadU32Le(rootField);
		if (rootAddress != 0 &&
			!XwaOptNative_PatchRawNodeRecursive(native, rootAddress, thresholdAddress, delta, &visited)) {
			free(visited.items);
			return 0;
		}
	}

	free(visited.items);
	return 1;
}

static void XwaOptNative_SetNodeParam1(NativeOptimizedPolyObject* native, OptNode* node, int32_t value) {
	NativeOptNode* nativeNode;
	uint8_t* raw;

	if (native == NULL || node == NULL) {
		return;
	}

	nativeNode = (NativeOptNode*)node;
	node->param1 = value;
	raw = (uint8_t*)XwaOptNative_AddressToPtr(native, nativeNode->serializedAddress, 24);
	if (raw != NULL) {
		Aeron_WriteU32Le(raw + 16, (uint32_t)value);
	}
}

static void XwaOptNative_WriteNodeTextureRef(NativeOptimizedPolyObject* native, OptNode* node, int param1,
											 D3DInfoNode* d3dInfo) {
	NativeOptNode* nativeNode;
	uint8_t* raw;
	uint32_t serializedTextureRef;

	if (native == NULL || node == NULL) {
		return;
	}

	nativeNode = (NativeOptNode*)node;
	serializedTextureRef = XwaOptNative_D3DInfoToRef(d3dInfo);
	node->nodeType = OPT_TEXTURE_REF;
	node->childCount = 0;
	node->pChildren = NULL;
	node->param1 = param1;
	node->param2 = d3dInfo;
	nativeNode->param2Address = serializedTextureRef;

	raw = (uint8_t*)XwaOptNative_AddressToPtr(native, nativeNode->serializedAddress, 24);
	if (raw != NULL) {
		Aeron_WriteU32Le(raw + 4, OPT_TEXTURE_REF);
		Aeron_WriteU32Le(raw + 8, 0);
		Aeron_WriteU32Le(raw + 12, 0);
		Aeron_WriteU32Le(raw + 16, (uint32_t)param1);
		Aeron_WriteU32Le(raw + 20, serializedTextureRef);
	}
}

static uint8_t* XwaOptNative_GetSerializedNodePayloadStart(NativeOptimizedPolyObject* native, OptNode* node) {
	NativeOptNode* nativeNode;
	uint8_t* raw;

	nativeNode = (NativeOptNode*)node;
	raw = (uint8_t*)XwaOptNative_AddressToPtr(native, nativeNode->serializedAddress, 24);
	if (raw == NULL) {
		return NULL;
	}

	raw += 24;
	if (node->pName != NULL) {
		raw += strlen(node->pName) + 1;
	}

	return raw;
}

/* Reads an OPT file into the LOADOPTBUF handle. */
uint16_t XwaOptNative_LoadFile(const char* fileName, int* outVersion) {
	XwaFile* stream;
	uint8_t header[4];
	int32_t firstDword;
	int version;
	int payloadSize;
	uint8_t* payload;
	uint16_t handle;
	NativeOptimizedPolyObject* native;

	if (outVersion != NULL) {
		*outVersion = 0;
	}

	stream = File_Open(AERON_VFS_ROOT_ASSET, fileName, "rb");
	if (stream == NULL) {
		Aeron_LogError("xwa.assets", "Failed to open OPT '%s'", fileName);
		return 0;
	}

	if (!File_ReadCount(stream, header, sizeof(header))) {
		Aeron_LogError("xwa.assets", "Failed to read OPT '%s' header", fileName);
		File_Close(stream);
		return 0;
	}

	firstDword = Aeron_ReadI32Le(header);
	if (firstDword > 0) {
		version = 0;
		payloadSize = firstDword;
	} else {
		version = -firstDword;
		if (!File_ReadCount(stream, header, sizeof(header))) {
			Aeron_LogError("xwa.assets", "Failed to read OPT '%s' size", fileName);
			File_Close(stream);
			return 0;
		}
		payloadSize = Aeron_ReadI32Le(header);
	}

	if (version < 2 || payloadSize <= 0) {
		File_Close(stream);
		Aeron_LogError("xwa.assets", "Unsupported OPT '%s' version %d size %d", fileName, version,
					   payloadSize);
		return 0;
	}

	payload = (uint8_t*)malloc((size_t)payloadSize);
	if (payload == NULL) {
		Aeron_LogError("xwa.assets", "Failed to allocate %d bytes for OPT '%s'", payloadSize, fileName);
		File_Close(stream);
		return 0;
	}

	if (!File_ReadCount(stream, payload, (size_t)payloadSize)) {
		Aeron_LogError("xwa.assets", "Failed to read OPT '%s' payload size %d", fileName, payloadSize);
		free(payload);
		File_Close(stream);
		return 0;
	}

	File_Close(stream);

	if (g_loadOptBufHandle != 0) {
		XwaOptNative_FreeHandle(g_loadOptBufHandle);
	}

	handle = Memory_AllocHandle(0, sizeof(NativeOptimizedPolyObject));
	if (handle == 0) {
		Aeron_LogError("xwa.assets", "Failed to allocate native OPT handle for '%s'", fileName);
		free(payload);
		return 0;
	}

	native = (NativeOptimizedPolyObject*)Memory_LockHandle(handle);
	if (native == NULL) {
		Aeron_LogError("xwa.assets", "Failed to lock native OPT handle %u for '%s'", (unsigned)handle,
					   fileName);
		Memory_FreeHandle(0, handle);
		free(payload);
		return 0;
	}

	if (!XwaOptNative_InitFromBytes(native, payload, payloadSize)) {
		Aeron_LogError("xwa.assets", "Failed to parse OPT '%s' payload size %d", fileName, payloadSize);
		if (native != NULL) {
			XwaOptNative_Destroy(native);
			Memory_UnlockHandle(handle);
		}
		Memory_FreeHandle(0, handle);
		return 0;
	}

	Memory_UnlockHandle(handle);
	if (outVersion != NULL) {
		*outVersion = version;
	}
	g_loadOptBufHandle = handle;
	g_loadOptBufSize = payloadSize;
	return handle;
}

static void XwaOptNative_DeleteBytes(OptimizedPolyObject* model, void* cutPoint, int cutSize) {
	NativeOptimizedPolyObject* native;
	uint8_t* cut;
	uint8_t* end;
	uint8_t* afterCut;
	uint32_t thresholdAddress;

	if (model == NULL) {
		DebugPrintf("bad parameters to DeleteBytesFromModel()");
		return;
	}
	if (cutSize < 0) {
		DebugPrintf("negative cutSize in DeleteBytesFromModel()");
		return;
	}

	native = (NativeOptimizedPolyObject*)model;
	cut = (uint8_t*)cutPoint;
	end = native->serializedData + native->serializedSize;
	if (cut < native->serializedData || cut >= end) {
		DebugPrintf("cutPoint outside of model in DeleteBytesFromModel()");
		return;
	}

	if (cutSize == 0) {
		return;
	}

	afterCut = cut + cutSize;
	if (afterCut - 1 >= end) {
		DebugPrintf("cut range exceeds model data in DeleteBytesFromModel()");
		return;
	}

	thresholdAddress = XwaOptNative_PtrToAddress(native, afterCut);
	memmove(cut, afterCut, (size_t)(end - afterCut));
	native->serializedSize -= cutSize;
	if (thresholdAddress != 0 && XwaOptNative_PatchSerializedPointers(native, thresholdAddress, -cutSize)) {
		XwaOptNative_BuildGraph(native);
	}
}

static void XwaOptNative_PrepareTextures(OptNode* node, OptimizedPolyObject* model) {
	NativeOptimizedPolyObject* native;
	uint32_t nodeAddress;
	int childIndex;

	if (node == NULL) {
		return;
	}

	native = (NativeOptimizedPolyObject*)model;
	nodeAddress = ((NativeOptNode*)node)->serializedAddress;

	if (node->nodeType == OPT_NODEREF) {
		XwaOptNative_SetNodeParam1(native, node, 0);
	} else if (node->nodeType == OPT_TEXTURE) {
		OptTextureData* textureData;
		int dataSize;
		uint16_t* palette;

		textureData = (OptTextureData*)node->param2;
		dataSize = textureData->height * textureData->width;
		/* The modern build keeps the OPT address fields as 32-bit addresses
		 * into the serialized image. Turn them into pointers through the native
		 * model. */
		palette = (uint16_t*)XwaOptNative_AddressToPtr(native, textureData->paletteAddress, 2);
		if (dataSize == textureData->textureSize) {
			dataSize = textureData->dataSize;
		}
		if ((uint8_t*)(textureData + 1) + dataSize == (uint8_t*)palette) {
			OptModel_PrepareTexturePalette(palette);
		}

		if (!g_keepFullResTextures && textureData->width > 8 && textureData->height > 8) {
			NativeOptNode* refreshedNode;
			int oldPixelBytes;

			oldPixelBytes = textureData->width * textureData->height;
			textureData->height = textureData->height >> 1;
			textureData->textureSize = (textureData->width >> 1) * textureData->height;
			textureData->dataSize -= oldPixelBytes;
			textureData->width = textureData->width >> 1;

			XwaOptNative_DeleteBytes(model, textureData + 1, oldPixelBytes);
			refreshedNode = XwaOptNative_FindNode(native, nodeAddress);
			if (refreshedNode == NULL) {
				return;
			}
			node = &refreshedNode->node;
			if (node->childCount != 0) {
				OptNode* child;
				void* alphaData;

				child = node->pChildren[0];
				alphaData = child->param2;
				XwaOptNative_SetNodeParam1(native, child, (int32_t)(child->param1 - oldPixelBytes));
				XwaOptNative_DeleteBytes(model, alphaData, oldPixelBytes);
				refreshedNode = XwaOptNative_FindNode(native, nodeAddress);
				if (refreshedNode == NULL) {
					return;
				}
				node = &refreshedNode->node;
			}
		}
	}

	for (childIndex = 0;; ++childIndex) {
		NativeOptNode* currentNativeNode;
		OptNode* child;

		currentNativeNode = XwaOptNative_FindNode(native, nodeAddress);
		if (currentNativeNode == NULL) {
			break;
		}
		node = &currentNativeNode->node;
		if (childIndex >= node->childCount) {
			break;
		}
		child = node->pChildren[childIndex];
		if (child == NULL) {
			continue;
		}
		XwaOptNative_PrepareTextures(child, model);
	}
}

static int XwaOptNative_ReplaceTextureNodesWithRefsRecursive(OptNode* node, OptimizedPolyObject* model,
															 D3DInfoNode** textures, int textureRefIndex) {
	NativeOptimizedPolyObject* native;
	uint32_t nodeAddress;
	int childIndex;
	int result;

	if (node == NULL) {
		return textureRefIndex;
	}

	native = (NativeOptimizedPolyObject*)model;
	nodeAddress = ((NativeOptNode*)node)->serializedAddress;

	if (node->nodeType == OPT_TEXTURE) {
		OptTextureData* textureData;
		uint16_t* palette;
		int textureSize;
		int dataSize;
		int bytesToDelete;
		uint8_t* deleteStart;

		textureData = (OptTextureData*)node->param2;
		textureSize = textureData->textureSize;
		dataSize = textureData->height * textureData->width;
		if (dataSize == textureSize) {
			bytesToDelete = textureData->dataSize + 24;
		} else {
			bytesToDelete = dataSize + 24;
		}
		if (dataSize == textureSize) {
			dataSize = textureData->dataSize;
		}

		palette = (uint16_t*)XwaOptNative_AddressToPtr(native, textureData->paletteAddress, 2);
		if ((uint8_t*)(textureData + 1) + dataSize == (uint8_t*)palette) {
			bytesToDelete += 0x2000;
		}
		if (node->childCount != 0) {
			bytesToDelete += (int)node->pChildren[0]->param1 + 24;
		}

		if (textures[textureRefIndex] == NULL) {
			return textureRefIndex + 1;
		}

		deleteStart = XwaOptNative_GetSerializedNodePayloadStart(native, node);
		XwaOptNative_WriteNodeTextureRef(native, node, 1, textures[textureRefIndex]);
		XwaOptNative_DeleteBytes(model, deleteStart, bytesToDelete);
		return textureRefIndex + 1;
	}

	result = textureRefIndex;
	for (childIndex = 0; childIndex < node->childCount; ++childIndex) {
		result = XwaOptNative_ReplaceTextureNodesWithRefsRecursive(node->pChildren[childIndex], model,
																   textures, result);
		node = &XwaOptNative_FindNode(native, nodeAddress)->node;
	}

	return result;
}

static void XwaOptNative_ResolveTextureRefsRecursive(OptNode* node, OptimizedPolyObject* model) {
	NativeOptimizedPolyObject* native;
	uint32_t nodeAddress;
	int childIndex;

	if (node == NULL) {
		return;
	}

	native = (NativeOptimizedPolyObject*)model;
	nodeAddress = ((NativeOptNode*)node)->serializedAddress;

	if (node->nodeType == OPT_NODEREF) {
		OptNode* resolvedNode;

		resolvedNode = OptModel_ResolveNodeRef(node, model);
		if (resolvedNode == NULL) {
			return;
		}
		if (resolvedNode->nodeType == OPT_TEXTURE_REF) {
			char* refName;
			int bytesToDelete;
			D3DInfoNode* d3dInfo;

			refName = (char*)node->param2;
			d3dInfo = (D3DInfoNode*)resolvedNode->param2;
			bytesToDelete = (int)strlen(refName) + 1;
			XwaOptNative_WriteNodeTextureRef(native, node, 0, d3dInfo);
			XwaOptNative_DeleteBytes(model, refName, bytesToDelete);
			return;
		}
	}

	for (childIndex = 0; childIndex < node->childCount; ++childIndex) {
		XwaOptNative_ResolveTextureRefsRecursive(node->pChildren[childIndex], model);
		node = &XwaOptNative_FindNode(native, nodeAddress)->node;
	}
}

static int XwaOptNative_UploadTextureNodesRecursive(NativeOptimizedPolyObject* native, OptNode* node,
													D3DInfoNode** textures, int textureCount) {
	int childIndex;

	if (node == NULL) {
		return textureCount;
	}

	if (node->nodeType == OPT_TEXTURE) {
		OptTextureData* textureData;
		void* alphaData;
		uint16_t* palette;
		uint16_t* brightPalette;

		textureData = (OptTextureData*)node->param2;
		palette = (uint16_t*)XwaOptNative_AddressToPtr(native, textureData->paletteAddress, 2);
		if (palette == NULL) {
			Aeron_LogError("xwa.assets", "Invalid OPT texture palette address 0x%08x",
						   textureData->paletteAddress);
			textures[textureCount] = NULL;
			return textureCount + 1;
		}
		brightPalette = palette + 2048;
		alphaData = node->childCount != 0 ? node->pChildren[0]->param2 : NULL;
		textures[textureCount] = D3DInfo_CreateFromOptTexture(
			node->pName, (int)node->param1, textureData, textureData + 1, alphaData, brightPalette, palette);
		return textureCount + 1;
	}

	for (childIndex = 0; childIndex < node->childCount; ++childIndex) {
		textureCount = XwaOptNative_UploadTextureNodesRecursive(native, node->pChildren[childIndex], textures,
																textureCount);
	}
	return textureCount;
}

static void XwaOptNative_BuildHardwareData(OptimizedPolyObject* model) {
	NativeOptimizedPolyObject* native;
	int textureIndex;
	int rootIndex;
	D3DInfoNode* textures[200];

	if (model == NULL) {
		return;
	}

	native = (NativeOptimizedPolyObject*)model;
	std3D_FreePalettes();
	textureIndex = 0;
	for (rootIndex = 0; rootIndex < model->rootNodeCount; ++rootIndex) {
		textureIndex = XwaOptNative_UploadTextureNodesRecursive(native, model->rootNodes[rootIndex], textures,
																textureIndex);
	}
	std3D_FreePalettes();
	textureIndex = 0;
	for (rootIndex = 0; rootIndex < model->rootNodeCount; ++rootIndex) {
		textureIndex = XwaOptNative_ReplaceTextureNodesWithRefsRecursive(model->rootNodes[rootIndex], model,
																		 textures, textureIndex);
	}
	for (rootIndex = 0; rootIndex < model->rootNodeCount; ++rootIndex) {
		XwaOptNative_ResolveTextureRefsRecursive(model->rootNodes[rootIndex], model);
	}
}

static void XwaOptNative_RetainD3DInfoRecursive(OptNode* node) {
	int childIndex;

	if (node == NULL) {
		return;
	}

	if (node->nodeType == OPT_TEXTURE_REF && node->param1 == 1 && node->param2 != NULL) {
		D3DInfoNode* d3dInfo = (D3DInfoNode*)node->param2;

		++d3dInfo->refCount;
	}

	for (childIndex = 0; childIndex < node->childCount; ++childIndex) {
		XwaOptNative_RetainD3DInfoRecursive(node->pChildren[childIndex]);
	}
}

static void XwaOptNative_RetainD3DInfoRefs(OptimizedPolyObject* model) {
	int rootIndex;

	if (model == NULL) {
		return;
	}

	for (rootIndex = 0; rootIndex < model->rootNodeCount; ++rootIndex) {
		XwaOptNative_RetainD3DInfoRecursive(model->rootNodes[rootIndex]);
	}
}

void XwaOptNative_FreeHandle(uint16_t modelHandle) {
	uint16_t handle;
	NativeOptimizedPolyObject* native;
	int rootIndex;

	handle = (uint16_t)(modelHandle & 0x7fff);
	if (handle == 0) {
		return;
	}

	native = (NativeOptimizedPolyObject*)Memory_LockHandle(handle);
	if (native != NULL) {
		for (rootIndex = 0; rootIndex < native->model.rootNodeCount; ++rootIndex) {
			OptNode* root;

			root = native->model.rootNodes[rootIndex];
			if (root != NULL) {
				int childIndex;

				if (root->nodeType == OPT_TEXTURE_REF) {
					if (root->param1 == 1) {
						D3DInfo_Release(root->param2);
					}
					root->param2 = NULL;
				}

				for (childIndex = 0; childIndex < root->childCount; ++childIndex) {
					OptModel_ReleaseD3DInfoRecursive(root->pChildren[childIndex]);
				}
			}
		}
		XwaOptNative_Destroy(native);
		Memory_UnlockHandle(handle);
	}

	if (g_loadOptBufHandle == handle) {
		g_loadOptBufHandle = 0;
		g_loadOptBufSize = 0;
	}

	XwaSnapshot_NoteOptFree((uint16_t)(handle | 0x8000u));
	XwaTurretLof_NoteModelFreed();
	Memory_FreeHandle(0, handle);
}

uint16_t XwaOptNative_LoadHandle(const char* fileName) {
	int version;
	uint16_t tempHandle;
	uint16_t modelHandle;
	NativeOptimizedPolyObject* tempNative;
	NativeOptimizedPolyObject* modelNative;
	int rootIndex;
	int meshCount;
	XwaModelSource source;
	int savedVertCapacity;
	int savedEdgeCapacity;
	int savedCurVertexCount;
	char swappedFileName[XWA_MODEL_SOURCE_KEY_MAX + 32];

	/* A mission can load another model in place of this one. Everything below,
	 * the model def included, then uses that model. */
	if (XwaModelSwaps_FileName(fileName, swappedFileName, sizeof swappedFileName)) {
		Aeron_LogInfo("xwa.assets", "OPT '%s': the mission loads '%s' instead", fileName, swappedFileName);
		fileName = swappedFileName;
	}
	/* For a GLB replacement, OptSynth builds the payload image that an OPT file
	 * would hold, so everything after the file read runs unchanged. */
	source = XwaModelSource_Resolve(fileName, NULL, 0);
	if (source == XWA_MODEL_SOURCE_SUPPRESSED) {
		Aeron_LogInfo("xwa.assets", "OPT '%s' suppressed: its base craft is a GLB replacement", fileName);
		return 0;
	}
	if (source == XWA_MODEL_SOURCE_GLB) {
		tempHandle = OptSynth_LoadToHandle(fileName, &version);
	} else {
		tempHandle = XwaOptNative_LoadFile(fileName, &version);
	}
	if (tempHandle == 0) {
		return 0;
	}

	tempNative = (NativeOptimizedPolyObject*)Memory_LockHandle(tempHandle);
	if (tempNative == NULL) {
		return 0;
	}

	/* The classic renderer never draws a synthesized model, so its scene
	 * buffers (which only grow) stay sized for the models it does draw. */
	savedVertCapacity = g_modelVertCapacity;
	savedEdgeCapacity = g_modelEdgeCapacity;
	savedCurVertexCount = g_curVertexCount;
	/* Only for the vertex and edge counts that sw3d_AllocSceneModelLists uses. The size it returns isn't
	 * right here, because the addresses of the file aren't pointers. */
	OptModel_ComputeProcessedModelSize(&tempNative->model, 2);
	if (source == XWA_MODEL_SOURCE_GLB) {
		g_modelVertCapacity = savedVertCapacity;
		g_modelEdgeCapacity = savedEdgeCapacity;
		g_curVertexCount = savedCurVertexCount;
	}
	sw3d_AllocSceneModelLists();

	for (rootIndex = 0; rootIndex < tempNative->model.rootNodeCount; ++rootIndex) {
		XwaOptNative_PrepareTextures(tempNative->model.rootNodes[rootIndex], &tempNative->model);
	}

	if (g_useHardware3D) {
		XwaOptNative_BuildHardwareData(&tempNative->model);
	}

	modelHandle = Memory_AllocHandle(0, sizeof(NativeOptimizedPolyObject));
	if (modelHandle == 0) {
		Memory_UnlockHandle(tempHandle);
		return 0;
	}

	modelNative = (NativeOptimizedPolyObject*)Memory_LockHandle(modelHandle);
	if (modelNative == NULL || !XwaOptNative_Clone(modelNative, tempNative)) {
		if (modelNative != NULL) {
			Memory_UnlockHandle(modelHandle);
		}
		Memory_FreeHandle(0, modelHandle);
		Memory_UnlockHandle(tempHandle);
		return 0;
	}

	XwaOptNative_RetainD3DInfoRefs(&modelNative->model);
	if (modelNative->synth != NULL && !OptSynth_RekeyStubs(modelNative)) {
		Aeron_LogError("xwa.assets", "Synthesized OPT '%s' lost its mesh layout during processing", fileName);
		Memory_UnlockHandle(modelHandle);
		XwaOptNative_FreeHandle(modelHandle);
		Memory_UnlockHandle(tempHandle);
		return 0;
	}

	meshCount = modelNative->model.rootNodeCount;
	if (meshCount > 0 && (modelNative->model.rootNodes[0]->nodeType == OPT_TEXTURE ||
						  modelNative->model.rootNodes[0]->nodeType == OPT_TEXTURE_REF)) {
		--meshCount;
	}
	Aeron_LogVerbose(
		"xwa.assets",
		"Loaded OPT '%s' handle=%u public=0x%04x version=%d roots=%d meshes=%d hardware=%d source=%s",
		fileName, (unsigned)modelHandle, (unsigned)(modelHandle | 0x8000), version,
		modelNative->model.rootNodeCount, meshCount, g_useHardware3D,
		source == XWA_MODEL_SOURCE_GLB ? "glb" : "opt");

	/* Record the loaded model for the snapshot. After the tick, the remaster
	 * loads the same set of models from these records, instead of from the draw
	 * calls. */
	XwaSnapshot_NoteOptLoad((uint16_t)(modelHandle | 0x8000), fileName, (uint8_t)source);

	Memory_UnlockHandle(tempHandle);
	Memory_UnlockHandle(modelHandle);

	return (uint16_t)(modelHandle | 0x8000);
}
