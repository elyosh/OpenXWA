#include <SDL3/SDL_error.h>
#include <SDL3/SDL_stdinc.h>

#include "aeron/sync.h"
#include "bc7_codec.h"
#include "bcn_gpu.h"
#include "import_internal.h"

/* Several threads can call this at the same time, so only the first failure
 * writes the error. */
static bool encode_blocks(void* context, const uint8_t* blocks, size_t count, uint8_t* out) {
	ImportGpuBc7* bc7 = context;
	if (aeron_bcn_gpu_encode_bc7(bc7->gpu, blocks, count, out))
		return true;
	if (Aeron_AtomicAdd(&bc7->failures, 1) == 0)
		SDL_strlcpy(bc7->error, SDL_GetError(), sizeof bc7->error);
	return false;
}

bool ImportGpuBc7_Begin(ImportContext* ctx, ImportGpuBc7* bc7, const char* textures) {
	*bc7 = (ImportGpuBc7) { .textures = textures };
	if (!(bc7->gpu = aeron_bcn_gpu_open(BCN_GPU_BC7))) {
		Import_Failed(ctx, "The GPU can't compress %s: %s.", textures, SDL_GetError());
		return false;
	}
	bc7_codec_set_block_encoder(encode_blocks, bc7, BCN_GPU_MIN_BLOCKS);
	return true;
}

bool ImportGpuBc7_HasFailed(ImportGpuBc7* bc7) { return Aeron_AtomicLoad(&bc7->failures) != 0; }

bool ImportGpuBc7_End(ImportContext* ctx, ImportGpuBc7* bc7) {
	if (!bc7->gpu)
		return true;
	bc7_codec_set_block_encoder(NULL, NULL, 0);
	aeron_bcn_gpu_close(bc7->gpu);
	bc7->gpu = NULL;
	if (!bc7->failures)
		return true;
	Import_Failed(ctx, "The GPU can't compress %s: %s.", bc7->textures, bc7->error);
	return false;
}
