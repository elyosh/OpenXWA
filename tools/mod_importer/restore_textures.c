/*
 * This file runs the "Restoring 8-bit textures" phase, before the models are
 * converted. A neural network (aeron/tools/texture_restore) removes the banding,
 * dithering and color tints that the 256-color palettes cause in the models'
 * textures.
 *
 * The network is slow on some GPUs. So the phase only runs it once for a
 * texture that several models share, and not at all when it finds the result:
 * - in the file of an earlier import. A mod keeps its file for the next import
 *   (ImportTextures_Keep), and an import that stops leaves its file in the work
 *   folder;
 * - in the set that we publish for download (restored_set.h).
 * A result only depends on the decoded texture and on the network, so another
 * import can use it.
 *
 * The phase writes the results to restored_textures.bin in the work folder. This
 * file and the published ones only hold corrections to the 8-bit textures
 * (restored_file.h). Storing the results this way changes the colors slightly. The
 * models always get the colors from the file, even when the network just made
 * them, so they are the same with and without a download.
 *
 * During the models phase, ImportTextures_Restore decodes the results and
 * applies them to each 8-bit texture right after it is decoded. This way the
 * cooked models, the authoring files and the cockpit light bake all use the
 * restored colors. Alpha and lit texels still come from the palette indices.
 *
 * A few threads read the OPTs, decode their 8-bit textures, download the
 * published files and encode the network's results. Only one thread at a time
 * uses the GPU.
 */

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_iostream.h>

#include "aeron/sync.h"
#include "aeron/time.h"
#include "import_internal.h"
#include "opt.h"
#include "opt_gltf.h"
#include "restored_codec.h"
#include "restored_file.h"
#include "restored_set.h"
#include "texture_restore.h"

/* The phase uses at most this many threads, so it also downloads at most this
   many published files at once. */
#define RESTORE_THREADS 6
/* The models phase keeps the decoded colors of shared textures in up to this
   much memory. This is enough to decode each texture of XWAU and TFTC only
   once. */
#define SHARED_COLORS_MAX ((size_t)256 << 20)

/* ---- Give the results to the models phase ------------------------------- */

/* Keeps the decoded colors of a texture that more models need. The list goes
 * from the most recently used colors to the least recently used ones. */
typedef struct RestoredShared {
	struct RestoredShared *newer, *older;
	RestoredEntry* entry;
	uint8_t* rgba;
	size_t size;
} RestoredShared;

struct ImportRestored {
	RestoredTable* table;
	/* `lock` guards the shared colors and the entries' `uses` in the models
	   phase. */
	AeronMutex* lock;
	RestoredShared *newest, *oldest;
	size_t shared_size;
};

static void unlink_shared(ImportRestored* r, RestoredShared* s) {
	*(s->newer ? &s->newer->older : &r->newest) = s->older;
	*(s->older ? &s->older->newer : &r->oldest) = s->newer;
	s->newer = s->older = NULL;
}

static void link_newest(ImportRestored* r, RestoredShared* s) {
	s->older = r->newest;
	*(r->newest ? &r->newest->newer : &r->oldest) = s;
	r->newest = s;
}

static void free_shared(ImportRestored* r, RestoredShared* s) {
	unlink_shared(r, s);
	r->shared_size -= s->size;
	s->entry->shared = NULL;
	free(s->rgba);
	free(s);
}

void ImportTextures_Free(ImportRestored* restored) {
	if (!restored)
		return;
	while (restored->newest)
		free_shared(restored, restored->newest);
	if (restored->lock)
		Aeron_MutexDestroy(restored->lock);
	RestoredTable_Free(restored->table);
	free(restored);
}

/* Returns empty results for the file `path`, or NULL when out of memory. */
static ImportRestored* create_results(const char* path) {
	ImportRestored* r = calloc(1, sizeof *r);
	if (r && (!(r->table = RestoredTable_Create(path)) || !(r->lock = Aeron_MutexCreate()))) {
		ImportTextures_Free(r);
		return NULL;
	}
	return r;
}

/* Counts one use of a texture. When its colors are in memory, copies them to
 * `rgba` and returns true. */
static bool use_shared(ImportRestored* r, RestoredEntry* entry, uint8_t* rgba) {
	Aeron_MutexLock(r->lock);
	RestoredShared* s = entry->shared;
	if (entry->uses)
		--entry->uses;
	if (s) {
		memcpy(rgba, s->rgba, s->size);
		if (entry->uses) {
			unlink_shared(r, s);
			link_newest(r, s);
		} else {
			free_shared(r, s);
		}
	}
	Aeron_MutexUnlock(r->lock);
	return s != NULL;
}

/* Keeps the colors `rgba` in memory if more models need them. Takes ownership
 * of `rgba`. */
static void keep_shared(ImportRestored* r, RestoredEntry* entry, uint8_t* rgba, size_t size) {
	Aeron_MutexLock(r->lock);
	RestoredShared* s =
		entry->uses && !entry->shared && size <= SHARED_COLORS_MAX ? calloc(1, sizeof *s) : NULL;
	if (s) {
		while (r->shared_size + size > SHARED_COLORS_MAX)
			free_shared(r, r->oldest);
		s->entry = entry;
		s->rgba = rgba;
		s->size = size;
		r->shared_size += size;
		entry->shared = s;
		link_newest(r, s);
	}
	Aeron_MutexUnlock(r->lock);
	if (!s)
		free(rgba);
}

bool ImportTextures_Restore(void* context, const opt_texture_t* t, uint8_t* rgba) {
	ImportRestored* r = context;
	const uint32_t width = (uint32_t)t->width, height = (uint32_t)t->height;
	const size_t size = (size_t)width * height * 4;
	RestoredEntry* entry = RestoredTable_Find(r->table, RestoredFile_Hash(width, height, rgba));
	if (!entry || !entry->ready) {
		ToolLog_Write(TOOL_LOG_ERROR, "Texture %s isn't among the restored textures", t->name);
		return false;
	}
	if (use_shared(r, entry, rgba))
		return true;
	uint8_t* data = RestoredTable_Read(r->table, entry);
	uint8_t* restored = data ? malloc(size) : NULL;
	if (!restored || !aeron_restored_decode(rgba, restored, width, height, data, entry->record.size) ||
		RestoredFile_Check(restored, size) != entry->record.color_check) {
		ToolLog_Write(TOOL_LOG_ERROR, "The restored colors of texture %s can't be read from %s", t->name,
					  r->table->path);
		free(data);
		free(restored);
		return false;
	}
	free(data);
	memcpy(rgba, restored, size);
	keep_shared(r, entry, restored, size);
	return true;
}

/* ---- The files of earlier imports --------------------------------------- */

/* The files that earlier imports may have left. */
enum {
	FILE_KEPT,     /* in the mod that this import replaces in its own folder */
	FILE_PREVIOUS, /* in the mod that a staged import replaces */
	FILE_STOPPED,  /* in the work folder, when the last import stopped */
	FILE_COUNT
};

static void make_header(const ImportContext* ctx, uint8_t header[RESTORED_HEADER_SIZE]) {
	RestoredFile_Header(ctx->restore_weights, ctx->restore_weights_size, header);
}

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
	uint8_t header[RESTORED_HEADER_SIZE];
	make_header(ctx, header);
	return RestoredFile_Usable(header, path);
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

/* Says where a result came from. */
typedef enum ResultSource {
	RESULT_EARLIER,    /* copied from an earlier import */
	RESULT_DOWNLOADED, /* copied from the published set */
	RESULT_RESTORED,   /* made on the GPU */
	RESULT_SOURCES,
} ResultSource;

typedef struct Phase {
	ImportContext* ctx;
	ImportRestored* restored;
	const ImportModel** order; /* lists the models to restore, largest OPT first */
	size_t count;
	volatile int next;
	volatile int done_kb;
	int total_kb;
	/* Hold the results of earlier imports, or NULL. */
	RestoredTable* previous[FILE_COUNT];
	RestoredSet* set; /* gives the published results, or is NULL when the import doesn't use them */
	/* The first texture that has no result anywhere opens the GPU. gpu_lock
	   guards it and gpu_us, which counts the time on the GPU. */
	AeronTextureRestore* gpu;
	AeronMutex* gpu_lock;
	uint64_t gpu_us;
	/* `lock` guards the table, the file, the counts and the failure. */
	AeronMutex* lock;
	SDL_IOStream* file;
	bool file_broken;          /* a write failed, so nothing more is written */
	uint64_t textures, texels; /* count the models' 8-bit textures */
	uint64_t source_textures[RESULT_SOURCES], source_texels[RESULT_SOURCES];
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

/* Writes the record and the data of a texture to the file. */
static void write_result(Phase* p, const RestoredRecord* record, const uint8_t* data, ResultSource source) {
	uint8_t packed[RESTORED_RECORD_SIZE];
	RestoredFile_PackRecord(record, packed);
	Aeron_MutexLock(p->lock);
	const bool written = !p->file_broken && SDL_WriteIO(p->file, packed, sizeof packed) == sizeof packed &&
						 SDL_WriteIO(p->file, data, record->size) == record->size;
	p->file_broken = !written;
	if (written) {
		RestoredTable* table = p->restored->table;
		RestoredEntry* entry = RestoredTable_Find(table, record->hash);
		entry->record = *record;
		entry->offset = table->end + RESTORED_RECORD_SIZE;
		entry->ready = true;
		table->end = entry->offset + record->size;
		p->source_textures[source] += 1;
		p->source_texels[source] += (uint64_t)record->width * record->height;
	}
	Aeron_MutexUnlock(p->lock);
	if (!written)
		phase_fail(p, "%s can't be written", p->restored->table->path);
}

/* Copies the result of a texture from `table`, which can be NULL. Returns
 * false when the table doesn't have it, or when its data is damaged. */
static bool copy_result(Phase* p, const RestoredTable* table, RestoredHash hash, ResultSource source) {
	const RestoredEntry* entry = table ? RestoredTable_Find(table, hash) : NULL;
	if (!entry)
		return false;
	uint8_t* data = RestoredTable_Read(table, entry);
	if (data)
		write_result(p, &entry->record, data, source);
	else
		ToolLog_Write(TOOL_LOG_DETAIL, "The restored colors of a texture can't be read from %s", table->path);
	free(data);
	return data != NULL;
}

/* Copies the result of a texture from an earlier import, or else from the
 * published set. Returns false when neither has it. */
static bool find_result(Phase* p, RestoredHash hash) {
	for (int i = 0; i < FILE_COUNT; ++i)
		if (copy_result(p, p->previous[i], hash, RESULT_EARLIER))
			return true;
	return p->set && copy_result(p, RestoredSet_Find(p->set, hash), hash, RESULT_DOWNLOADED);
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

/* Restores a texture on the GPU, and writes the result to the file. `rgba` is
 * the decoded texture. */
static void restore_on_gpu(Phase* p, RestoredHash hash, uint32_t width, uint32_t height,
						   const uint8_t* rgba) {
	const size_t size = (size_t)width * height * 4;
	uint8_t* restored = malloc(size);
	if (!restored) {
		phase_fail(p, "the computer ran out of memory");
		return;
	}
	memcpy(restored, rgba, size);
	if (run_network(p, restored, width, height)) {
		size_t data_size = 0;
		uint8_t* data = aeron_restored_encode(rgba, restored, width, height, &data_size);
		if (data && data_size <= UINT32_MAX) {
			const RestoredRecord record = {
				.hash = hash,
				.width = width,
				.height = height,
				.size = (uint32_t)data_size,
				.data_check = RestoredFile_Check(data, data_size),
				.color_check = RestoredFile_Check(restored, size),
			};
			write_result(p, &record, data, RESULT_RESTORED);
		} else {
			phase_fail(p, "the computer ran out of memory");
		}
		free(data);
	}
	free(restored);
}

/* Finds or makes the result of the decoded texture `rgba`, and writes it to the
 * file. When another model already has this texture, only counts it. */
static void restore_texture(Phase* p, uint32_t width, uint32_t height, const uint8_t* rgba) {
	const RestoredHash hash = RestoredFile_Hash(width, height, rgba);
	RestoredTable* table = p->restored->table;
	Aeron_MutexLock(p->lock);
	p->textures++;
	p->texels += (uint64_t)width * height;
	RestoredEntry* entry = RestoredTable_Find(table, hash);
	const bool known = entry != NULL;
	if (!known)
		entry = RestoredTable_Add(table, hash);
	if (entry)
		entry->uses++;
	Aeron_MutexUnlock(p->lock);
	if (!entry)
		phase_fail(p, "the computer ran out of memory");
	else if (!known && !find_result(p, hash))
		restore_on_gpu(p, hash, width, height, rgba);
}

/* Returns the progress of the phase, from 0 to 1000. With the published set,
 * the downloads take almost all the time, and the first models start them all.
 * So the downloads count for most of the progress. */
static int phase_weight(Phase* p) {
	const int models = (int)((long long)Aeron_AtomicLoad(&p->done_kb) * 1000 / p->total_kb);
	const int files = p->set ? RestoredSet_Progress(p->set) : -1;
	return files < 0 ? models : (files * 9 + models) / 10;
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
		Import_Advance(p->ctx, 0, phase_weight(p));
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
		Aeron_AtomicAdd(&p->done_kb, (int)(model->size / 1024) + 1);
		Import_Advance(p->ctx, 1, phase_weight(p));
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

/* Logs how many textures came from each source. */
static void log_results(const Phase* p) {
	const uint64_t *textures = p->source_textures, *texels = p->source_texels;
	uint64_t copies = p->textures, copied_texels = p->texels;
	for (int i = 0; i < RESULT_SOURCES; ++i) {
		copies -= textures[i];
		copied_texels -= texels[i];
	}
	if (textures[RESULT_EARLIER])
		ToolLog_Write(
			TOOL_LOG_INFO,
			"Reused corrections for %llu 8-bit textures (%.0f million texels) from an earlier import.",
			(unsigned long long)textures[RESULT_EARLIER], texels[RESULT_EARLIER] / 1e6);
	if (textures[RESULT_DOWNLOADED])
		ToolLog_Write(TOOL_LOG_INFO,
					  "Downloaded corrections for %llu 8-bit textures (%.0f million texels, %.0f MB).",
					  (unsigned long long)textures[RESULT_DOWNLOADED], texels[RESULT_DOWNLOADED] / 1e6,
					  RestoredSet_DownloadedBytes(p->set) / 1e6);
	if (textures[RESULT_RESTORED])
		ToolLog_Write(
			TOOL_LOG_INFO, "Restored %llu 8-bit textures (%.0f million texels) on the GPU in %.1f s.",
			(unsigned long long)textures[RESULT_RESTORED], texels[RESULT_RESTORED] / 1e6, p->gpu_us / 1e6);
	if (copies)
		ToolLog_Write(TOOL_LOG_DETAIL, "%llu more 8-bit textures (%.0f million texels) are copies of these.",
					  (unsigned long long)copies, copied_texels / 1e6);
	ToolLog_Write(TOOL_LOG_DETAIL, IMPORT_RESTORED_FILE " takes %.0f MB.", p->restored->table->end / 1e6);
}

static bool create_file(Phase* p, const uint8_t header[RESTORED_HEADER_SIZE]) {
	p->file = SDL_IOFromFile(p->restored->table->path, "wb");
	return p->file && SDL_WriteIO(p->file, header, RESTORED_HEADER_SIZE) == RESTORED_HEADER_SIZE;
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
	p.restored = create_results(path);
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
		uint8_t header[RESTORED_HEADER_SIZE];
		make_header(ctx, header);
		find_files(ctx, paths);
		for (int i = 0; i < FILE_COUNT; ++i)
			p.previous[i] = paths[i][0] ? RestoredTable_Load(header, paths[i]) : NULL;
		p.set = RestoredSet_Enabled(ctx) ? RestoredSet_Open(ctx, header) : NULL;
		if (!create_file(&p, header)) {
			Import_Failed(ctx, "%s can't be created: %s.", path, SDL_GetError());
			ok = false;
		}
	}
	if (ok && p.count) {
		ToolLog_Write(TOOL_LOG_DETAIL, "Restoring the 8-bit textures of %zu models", p.count);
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
			log_results(&p);
		}
	}
	if (p.file)
		SDL_CloseIO(p.file);
	for (int i = 0; i < FILE_COUNT; ++i)
		RestoredTable_Free(p.previous[i]);
	RestoredSet_Close(p.set);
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
