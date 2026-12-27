#ifndef XWA_RUNTIME_MODELS_OPT_NATIVE_H
#define XWA_RUNTIME_MODELS_OPT_NATIVE_H

/* Loads OPT models on 64-bit systems.
 *
 * An OPT file holds 32-bit addresses. The original turns them into pointers
 * in place, which only works with 32-bit pointers. The port keeps the file
 * data as it is, with its 32-bit addresses, and builds a node graph with real
 * pointers next to it. opt_model.c has the original code.
 *
 * OptimizedPolyObject is the first member of NativeOptimizedPolyObject, so
 * the original code can read a locked model handle as an OptimizedPolyObject,
 * and the port can read it as a NativeOptimizedPolyObject. */

#include "xwa/assets/opt_model.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct XwaOptSynthData;

typedef struct NativeOptNode {
	OptNode node;
	uint32_t serializedAddress;
	uint32_t param2Address;
} NativeOptNode;

typedef struct NativeOptimizedPolyObject {
	OptimizedPolyObject model;
	uint8_t* serializedData;
	int serializedSize;
	uint32_t serializedBase;
	uint32_t rootNodesAddress;
	NativeOptNode** nodes;
	int nodeCount;
	int nodeCapacity;
	struct XwaOptSynthData* synth; /* non-NULL only for GLB-sourced models */
} NativeOptimizedPolyObject;

/* OptModel_LoadFileToHandle */
uint16_t XwaOptNative_LoadFile(const char* fileName, int* outVersion);
/* OptModel_LoadHandle. Also loads GLB replacements and mission model swaps. */
uint16_t XwaOptNative_LoadHandle(const char* fileName);
/* OptModel_FreeHandle */
void XwaOptNative_FreeHandle(uint16_t modelHandle);

/* Takes ownership of `data` (the payload after the OPT header). */
int XwaOptNative_InitFromBytes(NativeOptimizedPolyObject* native, uint8_t* data, int size);
void XwaOptNative_Destroy(NativeOptimizedPolyObject* native);

/* Returns the palette of a texture node, or NULL. The address in the texture
 * data is relative to the model that owns the node, so this also works for an
 * override texture from another model. */
void* XwaOptNative_GetTexturePalette(const OptNode* textureNode);

/* The palette of the texture in g_curTextureDesc. The original reads the
 * 32-bit address in the texture data instead. */
extern void* g_curTexturePalette;

#ifdef __cplusplus
}
#endif

#endif
