/*
 * The emissive light of the cockpits and gunner seats: the light that their
 * lit surfaces (lit panels, blinking lights and screens) cast on them. It is
 * baked into the cooked models whose root has the `emissiveLight` key, which
 * opt2gltf writes for these models.
 *
 * Each model is baked on every core. With a GPU, two models are baked at a
 * time: while one bakes its light on the GPU, the other does the steps that
 * only use the CPU. Each worker holds its messages until its model is done,
 * then writes them just before the line of its model.
 */

#include <stdlib.h>
#include <string.h>

#include "aeron/sync.h"
#include "cook_model.h"
#include "emissive_light.h"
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
	AeronEmissiveLightGpu* gpu;
	/* Taken to write a model's held messages, so that they stay together. */
	AeronMutex* log_lock;
} BakeQueue;

/* Bakes the light of model `key` into its GLB, and logs a line about it.
 * The calling thread holds its messages. */
static void bake(const BakeQueue* queue, const char* key) {
	ImportContext* ctx = queue->ctx;
	const char* models_dir = queue->models_dir;
	char path[IMPORT_PATH_CAP];
	if (!PathFormat(path, sizeof path, "%s/%s.glb", models_dir, key)) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: the path of its model is too long", key);
		return;
	}
	AeronEmissiveLightHints hints;
	memset(&hints, 0, sizeof hints);
	craft_hints(models_dir, key, &hints);
	size_t size = 0;
	char* bytes = ReadWholeFile(path, &size);
	if (!bytes) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: %s can't be read", key, path);
		return;
	}
	char step[IMPORT_PATH_CAP], rel[IMPORT_PATH_CAP];
	uint64_t hash[2];
	const bool hashed = PathFormat(step, sizeof step, "light/%s", key) &&
						PathFormat(rel, sizeof rel, "flight/models/%s.glb", key) &&
						aeron_emissive_light_input_hash((const uint8_t*)bytes, size, queue->effects_dir,
														&hints, false, hash);
	const ImportHash inputs = { hash[0], hash[1] };
	if (hashed && ImportReuse_Take(ctx, step, inputs, false)) {
		free(bytes);
		ToolLog_Write(TOOL_LOG_INFO, "%s: emissive light reused from the previous import", key);
		return;
	}
	uint8_t* out = NULL;
	size_t out_size = 0;
	AeronEmissiveLightReport report;
	AeronEmissiveLightResult result = aeron_gltf_cook_emissive_light(
		(const uint8_t*)bytes, size, queue->effects_dir, &hints, ctx->cores > 0 ? ctx->cores : 1, queue->gpu,
		false, &out, &out_size, &report);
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
			ToolLog_Write(TOOL_LOG_WARNING, "%s: the emissive light couldn't be baked, so it has none%s", key,
						  above);
			break;
	}
}

static int bake_worker(void* user) {
	BakeQueue* queue = user;
	while (!Import_ShouldStop(queue->ctx)) {
		const int i = Aeron_AtomicAdd(&queue->next, 1);
		if (i >= queue->count)
			break;
		ToolLog_Hold();
		bake(queue, queue->keys[i]);
		Aeron_MutexLock(queue->log_lock);
		ToolLog_Release();
		Aeron_MutexUnlock(queue->log_lock);
		Import_Advance(queue->ctx, 1, -1);
	}
	return 0;
}

void ImportEmissiveLight_Run(ImportContext* ctx, const ImportModel* models, size_t count) {
	char models_dir[IMPORT_PATH_CAP], effects_dir[IMPORT_PATH_CAP];
	const char** keys = calloc(count ? count : 1, sizeof *keys);
	AeronMutex* log_lock = Aeron_MutexCreate();
	if (!keys || !log_lock ||
		!PathFormat(models_dir, sizeof models_dir, "%s/flight/models", ctx->options->mod) ||
		!PathFormat(effects_dir, sizeof effects_dir, "%s/flight/effects", ctx->options->mod)) {
		free(keys);
		if (log_lock)
			Aeron_MutexDestroy(log_lock);
		Import_Failed(ctx,
					  "The emissive light can't be baked: out of memory, or the mod's path is too long.");
		return;
	}
	size_t wanted = 0;
	for (size_t i = 0; i < count; ++i) {
		if (!models[i].cooked || !models[i].gltf)
			continue;
		size_t size = 0;
		char* json = ReadWholeFile(models[i].gltf, &size);
		if (json && aeron_emissive_light_wanted(json))
			keys[wanted++] = models[i].key;
		free(json);
	}
	/* Without a GPU, the models get no emissive light, as its warning says. */
	AeronEmissiveLightGpu* gpu = wanted ? aeron_emissive_light_gpu_open() : NULL;
	if (!gpu)
		wanted = 0;
	Aeron_AtomicStore(&ctx->progress->total, (int)wanted);
	BakeQueue queue = { .ctx = ctx,
						.models_dir = models_dir,
						.effects_dir = effects_dir,
						.keys = keys,
						.count = (int)wanted,
						.gpu = gpu,
						.log_lock = log_lock };
	/* One worker runs on this thread, and another on its own. */
	AeronThread* other = wanted > 1 ? Aeron_ThreadCreate("emissive light", bake_worker, &queue) : NULL;
	bake_worker(&queue);
	if (other)
		Aeron_ThreadJoin(other);
	aeron_emissive_light_gpu_close(queue.gpu);
	Aeron_MutexDestroy(log_lock);
	free(keys);
}
