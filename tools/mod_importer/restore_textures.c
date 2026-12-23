/*
 * This file runs the "Restoring 8-bit textures" phase. Before the models
 * are converted, the texture restoration network
 * (aeron/tools/texture_restore) runs on the GPU on the models' 8-bit
 * textures. It removes the banding, dithering and color tints that the
 * 256-color palettes cause. A texture that several models share is restored
 * only once.
 *
 * The results go to restored_textures.bin in the work folder. For each
 * texture, the file stores the difference between the restored colors and
 * the decoded colors, as three planes (red, green, blue) compressed with
 * zstd. During the models phase, ImportTextures_Restore reads them back and
 * applies them to each 8-bit texture right after it is decoded. This way the
 * cooked models, the authoring files and the cockpit light bake all use the
 * restored colors. Alpha and lit texels still come from the palette indices.
 *
 * The network is slow on some GPUs, so the mod keeps the file for the next
 * import (ImportTextures_Keep). The restored colors only depend on the
 * decoded texture and on the network. An import that converts the models
 * again, such as after a new version of the cook, copies the results that it
 * needs from the previous import's file. Only the textures that the file
 * doesn't have run on the GPU. An import that stops leaves its file in the
 * work folder, and the next import uses it too.
 *
 * The file starts with a header, and has one record after another. All
 * values are little-endian:
 *
 *   header, 32 bytes:   "XWRT", FILE_VERSION, TEXTURE_RESTORE_VERSION, 0,
 *                       the hash of the network's weights (16 bytes)
 *   record, 32 bytes:   the hash of the decoded texture (16 bytes), its
 *                       width and height, the size of the data, and a check
 *                       of these 28 bytes
 *   the record's data:  one zstd frame with a checksum
 *
 * A file whose header differs from this import's is ignored. The file has no
 * table of its records, so the records of an import that stopped or crashed
 * can still be read, up to the first incomplete one.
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
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_iostream.h>
#include <zstd.h>

#include "aeron/byte_order.h"
#include "aeron/sync.h"
#include "aeron/time.h"
#include "import_internal.h"
#include "opt.h"
#include "opt_gltf.h"
#include "texture_restore.h"

#define XXH_INLINE_ALL
#include "xxhash.h"

/* zstd compresses the differences at this level. They are mostly noise, so
   level 1 makes them smaller than levels 2 to 12 do, and is the fastest. */
#define RESTORE_ZSTD_LEVEL 1
/* Raise this number when the format of the file changes. */
#define FILE_VERSION 1
#define FILE_MAGIC "XWRT"
#define HEADER_SIZE 32
#define RECORD_SIZE 32
/* At most this many threads read the OPTs. The GPU restores one texture at
   a time, so a few threads are enough to keep it busy. */
#define RESTORE_THREADS 3
/* Marks the offset of a texture that is still being restored. */
#define PENDING UINT64_MAX

/* Each entry is a slot of an open-addressing hash table of textures. */
typedef struct Entry {
	XXH128_hash_t hash; /* covers the texture's size and decoded texels */
	uint64_t offset;    /* is where its data starts in the file, or PENDING */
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
	free(restored->slots);
	free(restored);
}

/* Returns an empty table for the file `path`, or NULL when out of memory. */
static ImportRestored* create_table(const char* path) {
	ImportRestored* r = calloc(1, sizeof *r);
	if (r && !(r->slots = calloc(1024, sizeof *r->slots))) {
		free(r);
		r = NULL;
	}
	if (r) {
		r->capacity = 1024;
		snprintf(r->path, sizeof r->path, "%s", path);
	}
	return r;
}

/* ---- The file ----------------------------------------------------------- */

/* Makes the header of this import's file. */
static void make_header(const ImportContext* ctx, uint8_t header[HEADER_SIZE]) {
	const XXH128_hash_t weights = XXH3_128bits(ctx->restore_weights, ctx->restore_weights_size);
	memcpy(header, FILE_MAGIC, 4);
	Aeron_WriteU32Le(header + 4, FILE_VERSION);
	Aeron_WriteU32Le(header + 8, TEXTURE_RESTORE_VERSION);
	Aeron_WriteU32Le(header + 12, 0);
	Aeron_WriteU64Le(header + 16, weights.low64);
	Aeron_WriteU64Le(header + 24, weights.high64);
}

/* Returns the check of a record's header, which covers its first 28 bytes. */
static uint32_t record_check(const uint8_t record[RECORD_SIZE]) {
	return (uint32_t)XXH3_64bits(record, RECORD_SIZE - 4);
}

/* Opens a file of results for reading, after its header. Returns NULL when
 * there is no such file, or when another network or version made it. */
static SDL_IOStream* open_file(const ImportContext* ctx, const char* path) {
	uint8_t want[HEADER_SIZE], header[HEADER_SIZE];
	SDL_IOStream* io = IsFile(path) ? SDL_IOFromFile(path, "rb") : NULL;
	if (!io)
		return NULL;
	make_header(ctx, want);
	if (SDL_ReadIO(io, header, sizeof header) == sizeof header && memcmp(header, want, sizeof want) == 0)
		return io;
	SDL_CloseIO(io);
	return NULL;
}

/* Reads the list of the results in the file `path`. Stops at the first
 * record that is damaged or incomplete, which an import that crashed can
 * leave. Returns NULL when the file can't be used. */
static ImportRestored* load_file(const ImportContext* ctx, const char* path) {
	SDL_IOStream* io = open_file(ctx, path);
	const Sint64 file_size = io ? SDL_GetIOSize(io) : -1;
	ImportRestored* r = file_size >= 0 ? create_table(path) : NULL;
	uint64_t offset = HEADER_SIZE;
	uint8_t record[RECORD_SIZE];
	while (r && SDL_ReadIO(io, record, sizeof record) == sizeof record &&
		   Aeron_ReadU32Le(record + 28) == record_check(record)) {
		const XXH128_hash_t hash = { Aeron_ReadU64Le(record), Aeron_ReadU64Le(record + 8) };
		const uint32_t size = Aeron_ReadU32Le(record + 24);
		offset += RECORD_SIZE;
		if (size > (uint64_t)file_size - offset || (!slot(r, hash)->used && !insert(r, hash)))
			break;
		Entry* e = slot(r, hash);
		e->offset = offset;
		e->size = size;
		offset += size;
		if (SDL_SeekIO(io, (Sint64)offset, SDL_IO_SEEK_SET) != (Sint64)offset)
			break;
	}
	if (io)
		SDL_CloseIO(io);
	return r;
}

/* Reads the result `e` of a texture of `n` texels. `packed` gets its
 * compressed data, of e->size bytes, and `planes` its differences, of n * 3
 * bytes. Returns NULL, or the end of a message that says what is wrong with
 * the result. */
static const char* read_result(const ImportRestored* r, const Entry* e, size_t n, uint8_t* packed,
							   uint8_t* planes) {
	SDL_IOStream* io = SDL_IOFromFile(r->path, "rb");
	const bool read = io && SDL_SeekIO(io, (Sint64)e->offset, SDL_IO_SEEK_SET) == (Sint64)e->offset &&
					  SDL_ReadIO(io, packed, e->size) == e->size;
	if (io)
		SDL_CloseIO(io);
	if (!read)
		return "can't be read from";
	/* This also verifies the checksum of the frame. */
	return ZSTD_decompress(planes, n * 3, packed, e->size) == n * 3 ? NULL : "are damaged in";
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
	const char* problem = NULL;
	const bool ok = packed && planes && !(problem = read_result(r, e, n, packed, planes));
	if (problem)
		ToolLog_Write(TOOL_LOG_ERROR, "The restored colors of texture %s %s %s", t->name, problem, r->path);
	for (size_t i = 0; ok && i < n; ++i) {
		rgba[i * 4 + 0] = (uint8_t)(rgba[i * 4 + 0] + planes[i]);
		rgba[i * 4 + 1] = (uint8_t)(rgba[i * 4 + 1] + planes[n + i]);
		rgba[i * 4 + 2] = (uint8_t)(rgba[i * 4 + 2] + planes[2 * n + i]);
	}
	free(packed);
	free(planes);
	return ok;
}

/* ---- The files of earlier imports --------------------------------------- */

/* The files that earlier imports may have left. */
enum {
	FILE_KEPT,     /* in the mod that this import replaces in its own folder */
	FILE_PREVIOUS, /* in the mod that a staged import replaces */
	FILE_STOPPED,  /* in the work folder, when the last import stopped */
	FILE_COUNT
};

/* Sets `paths` to where these files would be. A path is "" when this import
 * can't have that file. */
static void find_files(const ImportContext* ctx, char paths[FILE_COUNT][IMPORT_PATH_CAP]) {
	const char* previous = ctx->options->previous;
	paths[FILE_PREVIOUS][0] = '\0';
	PathFormat(paths[FILE_KEPT], IMPORT_PATH_CAP, "%s/previous/" IMPORT_RESTORED_FILE, ctx->work);
	if (previous && previous[0])
		PathFormat(paths[FILE_PREVIOUS], IMPORT_PATH_CAP, "%s/" IMPORT_RESTORED_FILE, previous);
	PathFormat(paths[FILE_STOPPED], IMPORT_PATH_CAP, "%s/" IMPORT_RESTORED_STOPPED_FILE, ctx->work);
}

/* Returns whether the file `path` has results that this import can use. */
static bool usable(const ImportContext* ctx, const char* path) {
	SDL_IOStream* io = open_file(ctx, path);
	const bool found = io && SDL_GetIOSize(io) > HEADER_SIZE;
	if (io)
		SDL_CloseIO(io);
	return found;
}

static uint64_t file_size_of(const char* path) {
	SDL_PathInfo info;
	return SDL_GetPathInfo(path, &info) ? info.size : 0;
}

void ImportTextures_FindStopped(ImportContext* ctx) {
	char made[IMPORT_PATH_CAP], stopped[IMPORT_PATH_CAP];
	if (!PathFormat(made, sizeof made, "%s/" IMPORT_RESTORED_FILE, ctx->work) ||
		!PathFormat(stopped, sizeof stopped, "%s/" IMPORT_RESTORED_STOPPED_FILE, ctx->work) || !IsFile(made))
		return;
	/* When two imports in a row stopped, keep the larger file. Each import
	   goes through the models in the same order, and copies the results that
	   it finds, so the larger file has the results of the smaller one. */
	const bool better =
		usable(ctx, made) && (!usable(ctx, stopped) || file_size_of(made) > file_size_of(stopped));
	if (better)
		remove(stopped);
	if (better ? !Import_Rename(made, stopped) : remove(made) != 0)
		ToolLog_Write(TOOL_LOG_WARNING, "Can't move or delete %s", made);
}

bool ImportTextures_HasPrevious(const ImportContext* ctx) {
	char paths[FILE_COUNT][IMPORT_PATH_CAP];
	bool found = false;
	find_files(ctx, paths);
	for (int i = 0; i < FILE_COUNT; ++i)
		found = found || (paths[i][0] && usable(ctx, paths[i]));
	return found;
}

void ImportTextures_Keep(ImportContext* ctx) {
	char made[IMPORT_PATH_CAP], to[IMPORT_PATH_CAP], paths[FILE_COUNT][IMPORT_PATH_CAP];
	if (!PathFormat(made, sizeof made, "%s/" IMPORT_RESTORED_FILE, ctx->work) ||
		!PathFormat(to, sizeof to, "%s/" IMPORT_RESTORED_FILE, ctx->options->mod))
		return;
	bool kept = true;
	if (IsFile(made)) {
		kept = Import_Rename(made, to);
	} else {
		/* This import converted no model. The file of the import that made
		   the models has their textures. */
		find_files(ctx, paths);
		int i = 0;
		while (i < FILE_COUNT && !(paths[i][0] && usable(ctx, paths[i])))
			++i;
		if (i < FILE_COUNT)
			kept = i == FILE_PREVIOUS ? Import_CopyFile(paths[i], to) : Import_Rename(paths[i], to);
	}
	if (!kept)
		ToolLog_Write(TOOL_LOG_WARNING,
					  "Can't write %s. The next import may have to restore the 8-bit textures again.", to);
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
	/* Hold the results of earlier imports, or NULL. */
	ImportRestored* previous[FILE_COUNT];
	/* The first texture that has no earlier result opens the GPU. gpu_lock
	   guards it and gpu_us, which counts the time on the GPU. */
	AeronTextureRestore* gpu;
	AeronMutex* gpu_lock;
	uint64_t gpu_us;
	/* `lock` guards the table, the file, the counts and the failure. */
	AeronMutex* lock;
	SDL_IOStream* file;
	uint64_t file_size;
	bool file_broken;                         /* a write failed, so nothing more is written */
	uint64_t textures, texels;                /* count the models' 8-bit textures */
	uint64_t restored_count, restored_texels; /* count the textures that the GPU restored */
	uint64_t reused_count, reused_texels;     /* count the textures that an earlier import restored */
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

/* Writes the result of a texture to the file: its data `packed`, of `size`
 * bytes. `reused` says that it comes from an earlier import. */
static void write_result(Phase* p, XXH128_hash_t hash, uint32_t width, uint32_t height, const uint8_t* packed,
						 uint32_t size, bool reused) {
	const uint64_t texels = (uint64_t)width * height;
	uint8_t record[RECORD_SIZE];
	Aeron_WriteU64Le(record, hash.low64);
	Aeron_WriteU64Le(record + 8, hash.high64);
	Aeron_WriteU32Le(record + 16, width);
	Aeron_WriteU32Le(record + 20, height);
	Aeron_WriteU32Le(record + 24, size);
	Aeron_WriteU32Le(record + 28, record_check(record));
	Aeron_MutexLock(p->lock);
	const bool written = !p->file_broken && SDL_WriteIO(p->file, record, sizeof record) == sizeof record &&
						 SDL_WriteIO(p->file, packed, size) == size;
	p->file_broken = !written;
	if (written) {
		Entry* e = slot(p->restored, hash);
		e->offset = p->file_size + RECORD_SIZE;
		e->size = size;
		p->file_size += RECORD_SIZE + (uint64_t)size;
		*(reused ? &p->reused_count : &p->restored_count) += 1;
		*(reused ? &p->reused_texels : &p->restored_texels) += texels;
	}
	Aeron_MutexUnlock(p->lock);
	if (!written)
		phase_fail(p, "%s can't be written", p->restored->path);
}

/* Copies the result of a texture from the file of an earlier import. Returns
 * false when no file has it, or when it is damaged there. */
static bool copy_result(Phase* p, XXH128_hash_t hash, uint32_t width, uint32_t height) {
	const size_t n = (size_t)width * height;
	bool copied = false;
	for (int i = 0; i < FILE_COUNT && !copied; ++i) {
		const ImportRestored* r = p->previous[i];
		const Entry* e = r ? slot(r, hash) : NULL;
		if (!e || !e->used)
			continue;
		uint8_t* packed = malloc(e->size ? e->size : 1);
		uint8_t* planes = malloc(n * 3);
		if (packed && planes) {
			const char* problem = read_result(r, e, n, packed, planes);
			if (problem)
				ToolLog_Write(TOOL_LOG_DETAIL, "The restored colors of a texture %s %s", problem, r->path);
			copied = !problem;
		}
		free(planes);
		if (copied)
			write_result(p, hash, width, height, packed, e->size, true);
		free(packed);
	}
	return copied;
}

/* Runs the network on the colors of `rgba`. Opens the GPU the first time. */
static bool run_network(Phase* p, uint8_t* rgba, uint32_t width, uint32_t height) {
	const ImportContext* ctx = p->ctx;
	char error[256] = "";
	Aeron_MutexLock(p->gpu_lock);
	/* Another thread may have failed while this one waited. */
	bool ok = !phase_stop(p);
	if (ok && !p->gpu) {
		p->gpu = aeron_texture_restore_open(ctx->restore_weights, ctx->restore_weights_size, true);
		if (p->gpu)
			ToolLog_Write(TOOL_LOG_DETAIL, "The GPU restores the textures with %s values",
						  aeron_texture_restore_half(p->gpu) ? "16-bit" : "32-bit");
		ok = p->gpu != NULL;
	}
	if (ok) {
		const uint64_t start = Aeron_NowUs();
		ok = aeron_texture_restore_run(p->gpu, rgba, width, height);
		p->gpu_us += Aeron_NowUs() - start;
	}
	/* SDL keeps one error per thread, so this is the error of this run. */
	if (!ok && !phase_stop(p)) {
		snprintf(error, sizeof error, "%s", SDL_GetError());
		phase_fail(p, "the GPU failed: %s", error);
	}
	Aeron_MutexUnlock(p->gpu_lock);
	return ok;
}

/* Compresses `size` bytes into one zstd frame with a checksum. Returns the
 * frame, which the caller frees, or NULL when out of memory. */
static uint8_t* compress(const uint8_t* bytes, size_t size, uint32_t* packed_size) {
	const size_t bound = ZSTD_compressBound(size);
	uint8_t* packed = malloc(bound);
	ZSTD_CCtx* zstd = packed ? ZSTD_createCCtx() : NULL;
	size_t written = 0;
	const bool ok =
		zstd && !ZSTD_isError(ZSTD_CCtx_setParameter(zstd, ZSTD_c_compressionLevel, RESTORE_ZSTD_LEVEL)) &&
		!ZSTD_isError(ZSTD_CCtx_setParameter(zstd, ZSTD_c_checksumFlag, 1)) &&
		!ZSTD_isError(written = ZSTD_compress2(zstd, packed, bound, bytes, size)) && written <= UINT32_MAX;
	ZSTD_freeCCtx(zstd);
	if (!ok) {
		free(packed);
		return NULL;
	}
	*packed_size = (uint32_t)written;
	return packed;
}

/* Writes the result of the decoded texture `rgba` to the file: from an
 * earlier import, or else from the GPU. Skips a texture that another model
 * already has. */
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
	if (known || !added || copy_result(p, hash, width, height))
		return;

	uint8_t* restored = malloc(n * 4);
	if (!restored) {
		phase_fail(p, "the computer ran out of memory");
		return;
	}
	memcpy(restored, rgba, n * 4);
	if (!run_network(p, restored, width, height)) {
		free(restored);
		return;
	}
	uint8_t* planes = malloc(n * 3);
	for (size_t i = 0; planes && i < n; ++i) {
		planes[i] = (uint8_t)(restored[i * 4 + 0] - rgba[i * 4 + 0]);
		planes[n + i] = (uint8_t)(restored[i * 4 + 1] - rgba[i * 4 + 1]);
		planes[2 * n + i] = (uint8_t)(restored[i * 4 + 2] - rgba[i * 4 + 2]);
	}
	free(restored);
	uint32_t size = 0;
	uint8_t* packed = planes ? compress(planes, n * 3, &size) : NULL;
	free(planes);
	if (packed)
		write_result(p, hash, width, height, packed, size, false);
	else
		phase_fail(p, "the computer ran out of memory");
	free(packed);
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

/* Logs what the phase did, in `seconds`. */
static void log_results(const Phase* p, double seconds) {
	if (p->restored_count)
		ToolLog_Write(
			TOOL_LOG_INFO,
			"Restored %llu 8-bit textures (%.0f million texels) in %.1f s, %.1f s of it on the GPU.",
			(unsigned long long)p->restored_count, p->restored_texels / 1e6, seconds, p->gpu_us / 1e6);
	if (p->reused_count)
		ToolLog_Write(TOOL_LOG_INFO,
					  "Reused %llu restored 8-bit textures (%.0f million texels) from an earlier import.",
					  (unsigned long long)p->reused_count, p->reused_texels / 1e6);
	const uint64_t copies = p->textures - p->restored_count - p->reused_count;
	if (copies)
		ToolLog_Write(TOOL_LOG_DETAIL, "%llu more 8-bit textures (%.0f million texels) are copies of these.",
					  (unsigned long long)copies, (p->texels - p->restored_texels - p->reused_texels) / 1e6);
	ToolLog_Write(TOOL_LOG_DETAIL, "The restored 8-bit textures take %.0f MB.", p->file_size / 1e6);
}

/* Creates the file of this import's results, with its header. */
static bool create_file(Phase* p) {
	uint8_t header[HEADER_SIZE];
	make_header(p->ctx, header);
	p->file = SDL_IOFromFile(p->restored->path, "wb");
	p->file_size = HEADER_SIZE;
	return p->file && SDL_WriteIO(p->file, header, sizeof header) == sizeof header;
}

bool ImportTextures_Run(ImportContext* ctx, const ImportModel* models, size_t count,
						const ImportAuthoring* authoring, ImportRestored** out) {
	*out = NULL;
	Phase p = { .ctx = ctx, .total_kb = 1 };
	char path[IMPORT_PATH_CAP], paths[FILE_COUNT][IMPORT_PATH_CAP];
	if (!PathFormat(path, sizeof path, "%s/" IMPORT_RESTORED_FILE, ctx->work)) {
		Import_Failed(ctx, "The path of the work folder %s is too long.", ctx->work);
		return false;
	}
	p.restored = create_table(path);
	p.order = calloc(count ? count : 1, sizeof *p.order);
	p.lock = Aeron_MutexCreate();
	p.gpu_lock = Aeron_MutexCreate();
	bool ok = p.restored && p.order && p.lock && p.gpu_lock;
	if (!ok)
		Import_Failed(ctx, "The computer ran out of memory.");
	for (size_t i = 0; ok && i < count; ++i) {
		if (!converted(&models[i], authoring))
			continue;
		p.order[p.count++] = &models[i];
		p.total_kb += (int)(models[i].size / 1024) + 1;
	}
	if (ok && p.count) {
		qsort(p.order, p.count, sizeof *p.order, compare_sizes);
		Aeron_AtomicStore(&ctx->progress->total, (int)p.count);
		find_files(ctx, paths);
		for (int i = 0; i < FILE_COUNT; ++i)
			p.previous[i] = paths[i][0] ? load_file(ctx, paths[i]) : NULL;
		if (!create_file(&p)) {
			Import_Failed(ctx, "%s can't be created: %s.", path, SDL_GetError());
			ok = false;
		}
	}
	if (ok && p.count) {
		ToolLog_Write(TOOL_LOG_DETAIL, "Restoring the 8-bit textures of %zu models", p.count);
		const uint64_t start = Aeron_NowUs();
		/* Any thread can open the GPU, which needs SDL's video subsystem.
		   macOS only starts it on the program's first thread, which this one
		   is in the command-line importer, so it starts here. If it can't
		   start, opening the GPU reports it. */
		const bool started_video = !SDL_WasInit(SDL_INIT_VIDEO) && SDL_InitSubSystem(SDL_INIT_VIDEO);
		const int threads = ctx->cores < RESTORE_THREADS ? ctx->cores : RESTORE_THREADS;
		AeronThread* others[RESTORE_THREADS] = { 0 };
		for (int i = 1; i < threads && (size_t)i < p.count; ++i)
			others[i] = Aeron_ThreadCreate("texture restore", worker, &p);
		worker(&p);
		for (int i = 1; i < RESTORE_THREADS; ++i)
			if (others[i])
				Aeron_ThreadJoin(others[i]);
		aeron_texture_restore_close(p.gpu);
		if (started_video)
			SDL_QuitSubSystem(SDL_INIT_VIDEO);
		if (!SDL_CloseIO(p.file) && !p.failed)
			phase_fail(&p, "%s can't be written", path);
		p.file = NULL;
		if (p.failed) {
			Import_Failed(ctx, "The 8-bit textures couldn't be restored: %s.", p.error);
			ok = false;
		} else if (!Import_ShouldStop(ctx)) {
			log_results(&p, (double)(Aeron_NowUs() - start) / 1e6);
		}
	}
	if (p.file)
		SDL_CloseIO(p.file);
	for (int i = 0; i < FILE_COUNT; ++i)
		ImportTextures_Free(p.previous[i]);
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
