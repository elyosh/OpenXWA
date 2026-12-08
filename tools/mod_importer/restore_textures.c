/*
 * This file runs the "Restoring 8-bit textures" phase. Before the models
 * are converted, the texture restoration network
 * (aeron/tools/texture_restore) runs on the GPU on the models' 8-bit
 * textures. It removes the banding, dithering and color tints that the
 * 256-color palettes cause. A texture that several models share is restored
 * only once.
 *
 * The results go to a file in the work folder. For each texture, the file
 * stores the difference between the restored colors and the decoded colors,
 * as three planes (red, green, blue) compressed with zstd. During the models
 * phase, ImportTextures_Restore reads them back and applies them to each
 * 8-bit texture right after it is decoded. This way the cooked models, the
 * authoring files and the cockpit light bake all use the restored colors.
 * Alpha and lit texels still come from the palette indices.
 *
 * A few threads read the OPTs, decode their 8-bit textures and compress the
 * results. The GPU restores one texture at a time.
 */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_iostream.h>
#include <zstd.h>

#include "aeron/sync.h"
#include "aeron/time.h"
#include "import_internal.h"
#include "opt.h"
#include "opt_gltf.h"
#include "texture_restore.h"

#define XXH_INLINE_ALL
#include "xxhash.h"

/* zstd compresses the differences at this level. */
#define RESTORE_ZSTD_LEVEL 3
/* At most this many threads read the OPTs. The GPU restores one texture at
   a time, so a few threads are enough to keep it busy. */
#define RESTORE_THREADS 3
/* Marks the offset of a texture that is still being restored. */
#define PENDING UINT64_MAX

/* Each entry is a slot of an open-addressing hash table of textures. */
typedef struct Entry {
	XXH128_hash_t hash; /* covers the texture's size and decoded texels */
	uint64_t offset;    /* is where its difference starts in the file, or PENDING */
	uint32_t size;      /* is the size of its compressed difference */
	bool used;
} Entry;

struct ImportRestored {
	char path[IMPORT_PATH_CAP];
	Entry* slots;
	size_t capacity; /* is a power of 2, at least 1024 */
	size_t count;
};

/* Hashes a decoded texture. The seed holds its size. */
static XXH128_hash_t texture_hash(uint32_t width, uint32_t height, const uint8_t* rgba) {
	return XXH3_128bits_withSeed(rgba, (size_t)width * height * 4, (uint64_t)width << 32 | height);
}

/* Returns the entry of `hash`, or the free slot where it would go. */
static Entry* slot(const ImportRestored* r, XXH128_hash_t hash) {
	size_t i = (size_t)hash.low64 & (r->capacity - 1);
	while (r->slots[i].used && !XXH128_isEqual(r->slots[i].hash, hash))
		i = (i + 1) & (r->capacity - 1);
	return &r->slots[i];
}

/* Adds `hash` as a pending texture. The table grows to stay at most half full. */
static bool insert(ImportRestored* r, XXH128_hash_t hash) {
	if ((r->count + 1) * 2 > r->capacity) {
		const size_t capacity = r->capacity * 2;
		Entry* slots = calloc(capacity, sizeof *slots);
		if (!slots)
			return false;
		Entry* old = r->slots;
		const size_t old_capacity = r->capacity;
		r->slots = slots;
		r->capacity = capacity;
		for (size_t i = 0; i < old_capacity; ++i)
			if (old[i].used)
				*slot(r, old[i].hash) = old[i];
		free(old);
	}
	Entry* e = slot(r, hash);
	*e = (Entry) { .hash = hash, .offset = PENDING, .used = true };
	++r->count;
	return true;
}

void ImportTextures_Free(ImportRestored* restored) {
	if (!restored)
		return;
	if (restored->path[0] && IsFile(restored->path) && !SDL_RemovePath(restored->path))
		ToolLog_Write(TOOL_LOG_WARNING, "Can't delete %s", restored->path);
	free(restored->slots);
	free(restored);
}

bool ImportTextures_Restore(void* context, const opt_texture_t* t, uint8_t* rgba) {
	const ImportRestored* r = context;
	const uint32_t width = (uint32_t)t->width, height = (uint32_t)t->height;
	const size_t n = (size_t)width * height;
	const Entry* e = slot(r, texture_hash(width, height, rgba));
	if (!e->used || e->offset == PENDING) {
		ToolLog_Write(TOOL_LOG_ERROR, "Texture %s isn't among the restored textures", t->name);
		return false;
	}
	uint8_t* packed = malloc(e->size ? e->size : 1);
	uint8_t* planes = malloc(n * 3);
	SDL_IOStream* io = packed && planes ? SDL_IOFromFile(r->path, "rb") : NULL;
	bool ok = io && SDL_SeekIO(io, (Sint64)e->offset, SDL_IO_SEEK_SET) == (Sint64)e->offset &&
			  SDL_ReadIO(io, packed, e->size) == e->size;
	if (io)
		SDL_CloseIO(io);
	if (!ok)
		ToolLog_Write(TOOL_LOG_ERROR, "The restored colors of texture %s can't be read from %s", t->name,
					  r->path);
	if (ok && ZSTD_decompress(planes, n * 3, packed, e->size) != n * 3) {
		ToolLog_Write(TOOL_LOG_ERROR, "The restored colors of texture %s are damaged in %s", t->name,
					  r->path);
		ok = false;
	}
	for (size_t i = 0; ok && i < n; ++i) {
		rgba[i * 4 + 0] = (uint8_t)(rgba[i * 4 + 0] + planes[i]);
		rgba[i * 4 + 1] = (uint8_t)(rgba[i * 4 + 1] + planes[n + i]);
		rgba[i * 4 + 2] = (uint8_t)(rgba[i * 4 + 2] + planes[2 * n + i]);
	}
	free(packed);
	free(planes);
	return ok;
}

/* ---- The phase ---------------------------------------------------------- */

typedef struct Phase {
	ImportContext* ctx;
	ImportRestored* restored;
	const ImportModel** order; /* lists the models to restore, largest OPT first */
	size_t count;
	volatile int next;
	volatile int done_kb;
	int total_kb;
	AeronTextureRestore* gpu;
	AeronMutex* gpu_lock;
	uint64_t gpu_us; /* counts the time on the GPU; gpu_lock guards it */
	/* `lock` guards the table, the file, the counts and the failure. */
	AeronMutex* lock;
	SDL_IOStream* file;
	uint64_t file_size;
	uint64_t textures, texels;                /* count the models' 8-bit textures */
	uint64_t restored_count, restored_texels; /* count the textures that the GPU restored */
	volatile int failed;
	char error[512];
} Phase;

/* Records the first failure, which makes the workers stop. */
UTIL_PRINTF(2, 3) static void phase_fail(Phase* p, const char* format, ...) {
	Aeron_MutexLock(p->lock);
	if (!p->failed) {
		va_list args;
		va_start(args, format);
		vsnprintf(p->error, sizeof p->error, format, args);
		va_end(args);
	}
	Aeron_AtomicStore(&p->failed, 1);
	Aeron_MutexUnlock(p->lock);
}

static bool phase_stop(Phase* p) { return Aeron_AtomicLoad(&p->failed) || Import_ShouldStop(p->ctx); }

/* Restores the decoded texture `rgba` and writes the difference to the
 * file. Skips a texture that another model already has. */
static void restore_texture(Phase* p, uint32_t width, uint32_t height, const uint8_t* rgba) {
	const size_t n = (size_t)width * height;
	const XXH128_hash_t hash = texture_hash(width, height, rgba);
	Aeron_MutexLock(p->lock);
	p->textures++;
	p->texels += n;
	const bool known = slot(p->restored, hash)->used;
	const bool added = known || insert(p->restored, hash);
	Aeron_MutexUnlock(p->lock);
	if (!added)
		phase_fail(p, "the computer ran out of memory");
	if (known || !added)
		return;

	uint8_t* restored = malloc(n * 4);
	if (!restored) {
		phase_fail(p, "the computer ran out of memory");
		return;
	}
	memcpy(restored, rgba, n * 4);
	Aeron_MutexLock(p->gpu_lock);
	const uint64_t start = Aeron_NowUs();
	const bool ran = aeron_texture_restore_run(p->gpu, restored, width, height);
	p->gpu_us += Aeron_NowUs() - start;
	/* SDL keeps one error per thread, so this is the error of this run. */
	char error[256];
	snprintf(error, sizeof error, "%s", ran ? "" : SDL_GetError());
	Aeron_MutexUnlock(p->gpu_lock);
	if (!ran) {
		free(restored);
		phase_fail(p, "the GPU failed: %s", error);
		return;
	}

	uint8_t* planes = malloc(n * 3);
	for (size_t i = 0; planes && i < n; ++i) {
		planes[i] = (uint8_t)(restored[i * 4 + 0] - rgba[i * 4 + 0]);
		planes[n + i] = (uint8_t)(restored[i * 4 + 1] - rgba[i * 4 + 1]);
		planes[2 * n + i] = (uint8_t)(restored[i * 4 + 2] - rgba[i * 4 + 2]);
	}
	free(restored);
	const size_t bound = ZSTD_compressBound(n * 3);
	uint8_t* packed = planes ? malloc(bound) : NULL;
	const size_t size = packed ? ZSTD_compress(packed, bound, planes, n * 3, RESTORE_ZSTD_LEVEL) : 0;
	free(planes);
	if (!packed || ZSTD_isError(size) || size > UINT32_MAX) {
		free(packed);
		phase_fail(p, "the computer ran out of memory");
		return;
	}
	Aeron_MutexLock(p->lock);
	const bool written = SDL_WriteIO(p->file, packed, size) == size;
	if (written) {
		Entry* e = slot(p->restored, hash);
		e->offset = p->file_size;
		e->size = (uint32_t)size;
		p->file_size += size;
		p->restored_count++;
		p->restored_texels += n;
	}
	Aeron_MutexUnlock(p->lock);
	free(packed);
	if (!written)
		phase_fail(p, "%s can't be written", p->restored->path);
}

/* Restores the 8-bit textures of one model. Skips an OPT that doesn't
 * load: the models phase reports the error. */
static void restore_model(Phase* p, const ImportModel* model) {
	opt_error_t err;
	opt_file_t* opt = opt_load_file(model->opt, &err);
	if (!opt)
		return;
	const int shade = opt_palette_base_shade(opt);
	for (int32_t i = 0; i < opt->texture_count && !phase_stop(p); ++i) {
		const opt_texture_t* t = &opt->textures[i];
		if (t->bytes_per_texel != 1)
			continue;
		/* Decode the texture as the conversion does, so that
		   ImportTextures_Restore finds it by its hash. */
		uint8_t* rgba = OptGltf_DecodeTexture(t, shade);
		if (rgba)
			restore_texture(p, (uint32_t)t->width, (uint32_t)t->height, rgba);
		free(rgba);
	}
	opt_free(opt);
}

static int worker(void* user) {
	Phase* p = user;
	for (;;) {
		const int index = Aeron_AtomicAdd(&p->next, 1);
		if ((size_t)index >= p->count || phase_stop(p))
			break;
		const ImportModel* model = p->order[index];
		restore_model(p, model);
		const int kb = (int)(model->size / 1024) + 1;
		const int done = Aeron_AtomicAdd(&p->done_kb, kb) + kb;
		Import_Advance(p->ctx, 1, (int)((long long)done * 1000 / p->total_kb));
	}
	return 0;
}

/* Sorts the models largest OPT first, then by key. */
static int compare_sizes(const void* a, const void* b) {
	const ImportModel* ma = *(const ImportModel* const*)a;
	const ImportModel* mb = *(const ImportModel* const*)b;
	return ma->size != mb->size ? (ma->size < mb->size ? 1 : -1) : strcmp(ma->key, mb->key);
}

/* Returns whether the models phase converts the OPT of `model`. With an
 * authoring folder, the phase keeps the models that the user changed
 * there. */
static bool converted(const ImportModel* model, const ImportAuthoring* authoring) {
	char rel[IMPORT_PATH_CAP];
	return model->opt && (!authoring || !PathFormat(rel, sizeof rel, "models/%s", model->key) ||
						  ImportAuthoring_State(authoring, rel) != IMPORT_AUTHORING_EDITED);
}

bool ImportTextures_Run(ImportContext* ctx, const ImportModel* models, size_t count,
						const ImportAuthoring* authoring, ImportRestored** out) {
	*out = NULL;
	Phase p = { .ctx = ctx, .total_kb = 1 };
	p.restored = calloc(1, sizeof *p.restored);
	if (p.restored && (p.restored->slots = calloc(1024, sizeof *p.restored->slots)) != NULL)
		p.restored->capacity = 1024;
	p.order = calloc(count ? count : 1, sizeof *p.order);
	p.lock = Aeron_MutexCreate();
	p.gpu_lock = Aeron_MutexCreate();
	bool ok = p.restored && p.restored->slots && p.order && p.lock && p.gpu_lock;
	if (!ok)
		Import_Failed(ctx, "The computer ran out of memory.");
	if (ok && !PathFormat(p.restored->path, sizeof p.restored->path, "%s/restored_textures.bin", ctx->work)) {
		Import_Failed(ctx, "The path of the work folder %s is too long.", ctx->work);
		ok = false;
	}
	for (size_t i = 0; ok && i < count; ++i) {
		if (!converted(&models[i], authoring))
			continue;
		p.order[p.count++] = &models[i];
		p.total_kb += (int)(models[i].size / 1024) + 1;
	}
	if (ok && p.count) {
		qsort(p.order, p.count, sizeof *p.order, compare_sizes);
		Aeron_AtomicStore(&ctx->progress->total, (int)p.count);
		if (!(p.gpu = aeron_texture_restore_open(ctx->restore_weights, ctx->restore_weights_size, true))) {
			Import_Failed(ctx, "The GPU can't restore the 8-bit textures: %s.", SDL_GetError());
			ok = false;
		}
	}
	if (ok && p.count && !(p.file = SDL_IOFromFile(p.restored->path, "wb"))) {
		Import_Failed(ctx, "%s can't be created: %s.", p.restored->path, SDL_GetError());
		ok = false;
	}
	if (ok && p.count) {
		ToolLog_Write(TOOL_LOG_DETAIL, "Restoring the 8-bit textures of %zu models with %s values on the GPU",
					  p.count, aeron_texture_restore_half(p.gpu) ? "16-bit" : "32-bit");
		const uint64_t start = Aeron_NowUs();
		const int threads = ctx->cores < RESTORE_THREADS ? ctx->cores : RESTORE_THREADS;
		AeronThread* others[RESTORE_THREADS] = { 0 };
		for (int i = 1; i < threads && (size_t)i < p.count; ++i)
			others[i] = Aeron_ThreadCreate("texture restore", worker, &p);
		worker(&p);
		for (int i = 1; i < RESTORE_THREADS; ++i)
			if (others[i])
				Aeron_ThreadJoin(others[i]);
		if (!SDL_CloseIO(p.file) && !p.failed)
			phase_fail(&p, "%s can't be written", p.restored->path);
		p.file = NULL;
		if (p.failed) {
			Import_Failed(ctx, "The 8-bit textures couldn't be restored: %s.", p.error);
			ok = false;
		} else if (!Import_ShouldStop(ctx)) {
			char copies[160] = "";
			if (p.textures > p.restored_count)
				snprintf(copies, sizeof copies,
						 " %llu other textures (%.0f million texels) are copies of these, so they weren't "
						 "restored again.",
						 (unsigned long long)(p.textures - p.restored_count),
						 (p.texels - p.restored_texels) / 1e6);
			ToolLog_Write(
				TOOL_LOG_INFO,
				"Restored %llu 8-bit textures (%.0f million texels) in %.1f s, %.1f s of it on the GPU. "
				"The results take %.0f MB.%s",
				(unsigned long long)p.restored_count, p.restored_texels / 1e6,
				(double)(Aeron_NowUs() - start) / 1e6, p.gpu_us / 1e6, p.file_size / 1e6, copies);
		}
	}
	if (p.file)
		SDL_CloseIO(p.file);
	aeron_texture_restore_close(p.gpu);
	if (p.lock)
		Aeron_MutexDestroy(p.lock);
	if (p.gpu_lock)
		Aeron_MutexDestroy(p.gpu_lock);
	free(p.order);
	ok = ok && !Import_ShouldStop(ctx);
	if (ok)
		*out = p.restored;
	else
		ImportTextures_Free(p.restored);
	return ok;
}
