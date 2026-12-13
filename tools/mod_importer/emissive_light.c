/*
 * Bakes the emissive light of the cockpits and gunner seats: the light that
 * their lit surfaces (lit panels, blinking lights and screens) cast on them.
 * The bake runs on the cooked models whose root has the `emissiveLight` key,
 * which opt2gltf writes for these models.
 *
 * A model first takes its light from the previous import, if the bake's key
 * is the same there. Otherwise it takes it from a light pack with that key
 * (light_source.c). Only a model with neither is baked.
 *
 * Each bake uses every core, and two models bake at a time: while one uses
 * the GPU, the other runs the steps that need only the CPU. Like the game,
 * the bake needs a GPU, and the import stops without one. Each worker holds
 * back its messages until its model is done, then writes them just before
 * that model's line.
 */

#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_init.h>

#include "aeron/sync.h"
#include "baked_light.h"
#include "cook_model.h"
#include "emissive_light.h"
#include "gltf_json.h"
#include "import_internal.h"

/* Sets the hints from the craft model of cockpit `key`: <name>.glb for
 * <name>cockpit. The craft model holds the pilot eye and the parts that a
 * profile can hide. Gunner seats get no hints. */
static void craft_hints(const char* models_dir, const char* key, AeronEmissiveLightHints* hints) {
	static const char ending[] = "cockpit";
	const size_t length = strlen(key);
	const size_t ending_length = sizeof ending - 1;
	char path[IMPORT_PATH_CAP];
	if (length <= ending_length || strcmp(key + length - ending_length, ending) != 0 ||
		!PathFormat(path, sizeof path, "%s/%.*s.glb", models_dir, (int)(length - ending_length), key) ||
		!IsFile(path))
		return;
	size_t size = 0;
	char* bytes = ReadWholeFile(path, &size);
	if (!bytes || !aeron_emissive_light_craft_hints((const uint8_t*)bytes, size, hints)) {
		memset(hints, 0, sizeof *hints);
		ToolLog_Write(TOOL_LOG_WARNING, "%s: the craft model %s doesn't load, so the bake has no eye", key,
					  path);
	}
	free(bytes);
}

typedef struct BakeQueue {
	ImportContext* ctx;
	const char* models_dir;
	const char* effects_dir;
	const char** keys;
	int count;
	volatile int next; /* the next model to take */
	/* The first model that needs a bake opens the GPU, so an import whose
	   light all comes from the previous import or from packs opens none.
	   gpu_lock guards both fields. */
	AeronMutex* gpu_lock;
	AeronEmissiveLightGpu* gpu;
	bool gpu_tried;
	/* Taken to write a model's held messages, so that they stay together. */
	AeronMutex* log_lock;
	volatile int failed; /* counts the models whose light couldn't be baked */
	volatile int reused, downloaded, baked;
} BakeQueue;

/* Returns the GPU of the bakes, and opens it at the first call. Returns
 * NULL when it can't be opened. The tool log then has the reason. */
static AeronEmissiveLightGpu* bake_gpu(BakeQueue* queue) {
	Aeron_MutexLock(queue->gpu_lock);
	if (!queue->gpu_tried) {
		queue->gpu_tried = true;
		queue->gpu =
			aeron_emissive_light_gpu_open(queue->ctx->denoiser_weights, queue->ctx->denoiser_weights_size);
	}
	AeronEmissiveLightGpu* gpu = queue->gpu;
	Aeron_MutexUnlock(queue->gpu_lock);
	return gpu;
}

/* Writes the light of the pack for the bake `key` into the model `bytes`,
 * if there is such a pack. Returns false when there is none, or when it is
 * refused: the model is then baked. */
static bool use_pack(BakeQueue* queue, const char* model, const char* path, const char* step, const char* rel,
					 const char* bytes, size_t size, const uint64_t key[2]) {
	ImportContext* ctx = queue->ctx;
	size_t pack_size = 0;
	uint8_t* pack = ImportLightSource_Get(ctx, model, key, &pack_size);
	if (!pack)
		return false;
	uint8_t* out = NULL;
	size_t out_size = 0;
	bool has_light = false;
	char error[512];
	bool ok = aeron_gltf_cook_baked_light_attach((const uint8_t*)bytes, size, pack, pack_size, key, &out,
												 &out_size, &has_light, error, sizeof error);
	free(pack);
	if (!ok)
		ToolLog_Write(TOOL_LOG_WARNING,
					  "%s: its downloaded light is refused, so it is baked on this computer: %s", model,
					  error);
	/* Like a bake that found no light, a pack that says so leaves the
	   cooked file as it is, and its step records no files. */
	ok = ok && (!has_light || aeron_gltf_cook_replace_file(path, out, out_size));
	free(out);
	if (!ok)
		return false;
	const ImportHash inputs = { key[0], key[1] };
	const char* const files[] = { rel };
	ImportReuse_Record(ctx, step, inputs, has_light ? files : NULL, has_light ? 1 : 0, NULL);
	if (has_light)
		ToolLog_Write(TOOL_LOG_INFO, "%s: emissive light downloaded (%.1f MiB)", model,
					  pack_size / 1048576.0);
	else
		ToolLog_Write(TOOL_LOG_INFO, "%s: no surface gets light, so it has no emissive light (downloaded)",
					  model);
	return true;
}

/* Gives model `key` its light: from the previous import, else from a light
 * pack, else from a bake into its GLB. Logs a line about it. The calling
 * thread holds back its messages. Returns false if the light couldn't be
 * baked. The caller reports that. */
static bool bake(BakeQueue* queue, const char* key) {
	ImportContext* ctx = queue->ctx;
	const char* models_dir = queue->models_dir;
	char path[IMPORT_PATH_CAP];
	if (!PathFormat(path, sizeof path, "%s/%s.glb", models_dir, key)) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: the path of its model is too long", key);
		return false;
	}
	AeronEmissiveLightHints hints;
	memset(&hints, 0, sizeof hints);
	craft_hints(models_dir, key, &hints);
	size_t size = 0;
	char* bytes = ReadWholeFile(path, &size);
	if (!bytes) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: %s can't be read", key, path);
		return false;
	}
	char step[IMPORT_PATH_CAP], rel[IMPORT_PATH_CAP];
	uint64_t hash[2];
	const bool hashed = PathFormat(step, sizeof step, "light/%s", key) &&
						PathFormat(rel, sizeof rel, "flight/models/%s.glb", key) &&
						aeron_emissive_light_input_hash(ctx->denoiser_hash, (const uint8_t*)bytes, size,
														queue->effects_dir, &hints, NULL, false, hash);
	const ImportHash inputs = { hash[0], hash[1] };
	if (hashed)
		ToolLog_Write(TOOL_LOG_DETAIL, "%s: emissive light key %016llx%016llx", key,
					  (unsigned long long)hash[1], (unsigned long long)hash[0]);
	if (hashed && ImportReuse_Take(ctx, step, inputs, false)) {
		free(bytes);
		Aeron_AtomicAdd(&queue->reused, 1);
		ToolLog_Write(TOOL_LOG_INFO, "%s: emissive light reused from the previous import", key);
		return true;
	}
	if (hashed && use_pack(queue, key, path, step, rel, bytes, size, hash)) {
		free(bytes);
		Aeron_AtomicAdd(&queue->downloaded, 1);
		return true;
	}
	/* A cancel during the download leaves the model without a pack. It
	   must not start a bake, which can't be cancelled. */
	if (Import_ShouldStop(ctx)) {
		free(bytes);
		return true;
	}
	/* Like the game, the bake needs a GPU. */
	AeronEmissiveLightGpu* gpu = bake_gpu(queue);
	if (!gpu) {
		free(bytes);
		ToolLog_Write(TOOL_LOG_ERROR, "%s: the GPU can't bake the cockpit light", key);
		return false;
	}
	uint8_t* out = NULL;
	size_t out_size = 0;
	AeronEmissiveLightReport report;
	AeronEmissiveLightResult result =
		aeron_gltf_cook_emissive_light((const uint8_t*)bytes, size, queue->effects_dir, &hints, NULL,
									   ctx->cores > 0 ? ctx->cores : 1, gpu, false, &out, &out_size, &report);
	free(bytes);
	/* The model was just cooked, so it has no old block to remove when no
	 * surface gets light. */
	if (result == AERON_EMISSIVE_LIGHT_BAKED && !aeron_gltf_cook_replace_file(path, out, out_size))
		result = AERON_EMISSIVE_LIGHT_FAILED;
	free(out);
	/* A model that gets no light keeps its cooked file, so its step
	   records no files. */
	const char* const files[] = { rel };
	if (hashed && result == AERON_EMISSIVE_LIGHT_BAKED)
		ImportReuse_Record(ctx, step, inputs, files, 1, NULL);
	else if (hashed && result == AERON_EMISSIVE_LIGHT_EMPTY)
		ImportReuse_Record(ctx, step, inputs, NULL, 0, NULL);
	if (result == AERON_EMISSIVE_LIGHT_BAKED && report.missing_frames)
		ToolLog_Write(TOOL_LOG_WARNING,
					  "%s: %u flipbook frames aren't in their effect library, so the bake used their "
					  "material's static emission for them",
					  key, report.missing_frames);
	const char* above = ToolLog_HeldMessages() ? ", with the messages above" : "";
	switch (result) {
		case AERON_EMISSIVE_LIGHT_BAKED:
			ToolLog_Write(TOOL_LOG_INFO,
						  "%s: emissive light baked in %.1f s%s%s: %u emitter%s, lightmap %u x %u, texels of "
						  "%.2f cm, block %.1f MiB",
						  key, report.seconds, report.surface_share < 0.0 ? " without an eye" : "", above,
						  report.emitters, report.emitters == 1 ? "" : "s", report.width, report.height,
						  100.0 * report.texel, report.block_size / 1048576.0);
			break;
		case AERON_EMISSIVE_LIGHT_EMPTY:
			ToolLog_Write(TOOL_LOG_INFO, "%s: no surface gets light, so it has no emissive light%s", key,
						  above);
			break;
		case AERON_EMISSIVE_LIGHT_NOT_WANTED:
			break;
		case AERON_EMISSIVE_LIGHT_FAILED:
			break;
	}
	if (result != AERON_EMISSIVE_LIGHT_FAILED)
		Aeron_AtomicAdd(&queue->baked, 1);
	return result != AERON_EMISSIVE_LIGHT_FAILED;
}

static int bake_worker(void* user) {
	BakeQueue* queue = user;
	while (!Import_ShouldStop(queue->ctx)) {
		const int i = Aeron_AtomicAdd(&queue->next, 1);
		if (i >= queue->count)
			break;
		ToolLog_Hold();
		const bool baked = bake(queue, queue->keys[i]);
		/* The lock also keeps the two workers from adding to the import's list
		   of failures at once. */
		Aeron_MutexLock(queue->log_lock);
		ToolLog_Release();
		if (!baked) {
			Aeron_AtomicAdd(&queue->failed, 1);
			Import_Failed(queue->ctx,
						  "The emissive light of %s couldn't be baked. To import the mod without baked "
						  "light, set Global Illumination to Off.",
						  queue->keys[i]);
		}
		Aeron_MutexUnlock(queue->log_lock);
		Import_Advance(queue->ctx, 1, -1);
	}
	return 0;
}

bool ImportEmissiveLight_Run(ImportContext* ctx, const ImportModel* models, size_t count) {
	char models_dir[IMPORT_PATH_CAP], effects_dir[IMPORT_PATH_CAP];
	const char** keys = calloc(count ? count : 1, sizeof *keys);
	AeronMutex* log_lock = Aeron_MutexCreate();
	AeronMutex* gpu_lock = Aeron_MutexCreate();
	if (!keys || !log_lock || !gpu_lock ||
		!PathFormat(models_dir, sizeof models_dir, "%s/flight/models", ctx->options->mod) ||
		!PathFormat(effects_dir, sizeof effects_dir, "%s/flight/effects", ctx->options->mod)) {
		free(keys);
		if (log_lock)
			Aeron_MutexDestroy(log_lock);
		if (gpu_lock)
			Aeron_MutexDestroy(gpu_lock);
		Import_Failed(ctx,
					  "The emissive light can't be baked: out of memory, or the mod's path is too long.");
		return false;
	}
	size_t wanted = 0;
	for (size_t i = 0; i < count; ++i) {
		if (!models[i].cooked || !models[i].glb)
			continue;
		size_t size = 0;
		char* json = GltfJson_Read(models[i].glb, &size);
		if (json && aeron_emissive_light_wanted(json))
			keys[wanted++] = models[i].key;
		free(json);
	}
	/* Either worker can open the GPU, and the GPU needs SDL's video
	   subsystem. macOS only starts it on the program's first thread, which
	   this one is in the command-line importer. So it starts here, and not
	   on the worker that opens the GPU. If it can't start, opening the GPU
	   reports it. */
	const bool started_video = wanted && !SDL_WasInit(SDL_INIT_VIDEO) && SDL_InitSubSystem(SDL_INIT_VIDEO);
	Aeron_AtomicStore(&ctx->progress->total, (int)wanted);
	BakeQueue queue = { .ctx = ctx,
						.models_dir = models_dir,
						.effects_dir = effects_dir,
						.keys = keys,
						.count = (int)wanted,
						.gpu_lock = gpu_lock,
						.log_lock = log_lock };
	/* One worker runs on this thread, and another on its own. */
	AeronThread* other = wanted > 1 ? Aeron_ThreadCreate("emissive light", bake_worker, &queue) : NULL;
	bake_worker(&queue);
	if (other)
		Aeron_ThreadJoin(other);
	aeron_emissive_light_gpu_close(queue.gpu);
	if (started_video)
		SDL_QuitSubSystem(SDL_INIT_VIDEO);
	if (wanted && !Import_ShouldStop(ctx))
		ToolLog_Write(TOOL_LOG_INFO,
					  "Cockpit light: %d baked, %d downloaded, %d reused from the previous import",
					  Aeron_AtomicLoad(&queue.baked), Aeron_AtomicLoad(&queue.downloaded),
					  Aeron_AtomicLoad(&queue.reused));
	Aeron_MutexDestroy(log_lock);
	Aeron_MutexDestroy(gpu_lock);
	free(keys);
	return Aeron_AtomicLoad(&queue.failed) == 0;
}
