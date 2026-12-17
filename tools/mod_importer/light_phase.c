#include "light_phase.h"

#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_init.h>

#include "aeron/sync.h"
#include "baked_light.h"
#include "cook_model.h"

struct LightPhase {
	ImportContext* ctx;
	const LightPhaseDesc* desc;
	char models_dir[IMPORT_PATH_CAP];
	char effects_dir[IMPORT_PATH_CAP];
	const char* const* keys;
	int count;
	volatile int next; /* the next model to take */
	/* gpu_tried says that opening the GPU was tried. gpu_lock guards both
	   fields. */
	AeronMutex* gpu_lock;
	AeronEmissiveLightGpu* gpu;
	bool gpu_tried;
	/* Taken to write a model's held messages, so that they stay together. */
	AeronMutex* log_lock;
	volatile int failed;
	volatile int reused, downloaded, baked;
};

ImportContext* LightPhase_Context(const LightPhase* phase) { return phase->ctx; }

const char* LightPhase_ModelsDir(const LightPhase* phase) { return phase->models_dir; }

const char* LightPhase_EffectsDir(const LightPhase* phase) { return phase->effects_dir; }

AeronEmissiveLightGpu* LightPhase_Gpu(LightPhase* phase) {
	Aeron_MutexLock(phase->gpu_lock);
	if (!phase->gpu_tried) {
		phase->gpu_tried = true;
		phase->gpu =
			aeron_emissive_light_gpu_open(phase->ctx->denoiser_weights, phase->ctx->denoiser_weights_size);
	}
	AeronEmissiveLightGpu* gpu = phase->gpu;
	Aeron_MutexUnlock(phase->gpu_lock);
	return gpu;
}

bool LightPhase_WriteModel(LightPhase* phase, LightModel* model, uint8_t* bytes, size_t size) {
	if (!aeron_gltf_cook_replace_file(model->path, bytes, size)) {
		free(bytes);
		ToolLog_Write(TOOL_LOG_ERROR, "%s: %s can't be written", model->key, model->path);
		return false;
	}
	free(model->bytes);
	model->bytes = bytes;
	model->size = size;
	ImportReuse_FileChanged(phase->ctx, model->rel);
	return true;
}

static void warn_not_reused(const LightPhase* phase, const LightModel* model, const char* reason) {
	ToolLog_Write(TOOL_LOG_WARNING, "%s: the %s of the previous import can't be reused: %s", model->key,
				  phase->desc->light, reason);
}

LightPackResult LightPhase_PreviousPack(LightPhase* phase, const LightModel* model, const char* step,
										const uint64_t key[2], uint8_t** pack, size_t* pack_size) {
	const ImportHash inputs = { key[0], key[1] };
	char path[IMPORT_PATH_CAP], error[512] = "the file can't be read";
	bool has_files = false;
	char* old = NULL;
	size_t old_size = model->size;
	*pack = NULL;
	*pack_size = 0;
	if (phase->desc->models_reused) {
		if (!ImportReuse_KeepSame(phase->ctx, step, inputs, &has_files))
			return LIGHT_PACK_MISSING;
	} else {
		if (!ImportReuse_Find(phase->ctx, step, inputs, model->rel, path, sizeof path))
			return LIGHT_PACK_MISSING;
		has_files = path[0] != '\0';
	}
	if (!has_files)
		return LIGHT_PACK_EMPTY;
	/* A reused model still has the light in its own file. */
	const uint8_t* bytes = model->bytes;
	if (!phase->desc->models_reused)
		bytes = (const uint8_t*)(old = ReadWholeFile(path, &old_size));
	const bool ok = bytes && aeron_gltf_cook_baked_light_extract(bytes, old_size, key, pack, pack_size, error,
																 sizeof error);
	free(old);
	if (!ok)
		warn_not_reused(phase, model, error);
	return ok ? LIGHT_PACK_FOUND : LIGHT_PACK_MISSING;
}

bool LightPhase_Reuse(LightPhase* phase, LightModel* model, const uint64_t key[2]) {
	const ImportHash inputs = { key[0], key[1] };
	if (phase->desc->models_reused)
		return ImportReuse_KeepSame(phase->ctx, model->step, inputs, NULL);
	uint8_t *pack = NULL, *out = NULL;
	size_t pack_size = 0, out_size = 0;
	switch (LightPhase_PreviousPack(phase, model, model->step, key, &pack, &pack_size)) {
		case LIGHT_PACK_MISSING:
			return false;
		case LIGHT_PACK_EMPTY:
			ImportReuse_Record(phase->ctx, model->step, inputs, NULL, 0, NULL);
			return true;
		case LIGHT_PACK_FOUND:
			break;
	}
	bool has_light = false;
	char error[512];
	const bool ok = aeron_gltf_cook_baked_light_attach(model->bytes, model->size, pack, pack_size, key, &out,
													   &out_size, &has_light, error, sizeof error);
	free(pack);
	if (!ok || !has_light) {
		warn_not_reused(phase, model, ok ? "the model has none" : error);
		return false;
	}
	if (!LightPhase_WriteModel(phase, model, out, out_size))
		return false;
	const char* const files[] = { model->rel };
	ImportReuse_Record(phase->ctx, model->step, inputs, files, 1, NULL);
	return true;
}

bool LightPhase_UsePack(LightPhase* phase, LightModel* model, const uint64_t key[2],
						const LightPackUse* use) {
	ImportContext* ctx = phase->ctx;
	size_t pack_size = 0;
	uint8_t* pack = ImportLightSource_Get(ctx, model->key, key, &pack_size);
	if (!pack)
		return false;
	uint8_t *out = NULL, *adjusted = NULL;
	size_t out_size = 0, adjusted_size = 0;
	bool has_light = false;
	char error[512];
	bool ok = aeron_gltf_cook_baked_light_attach(model->bytes, model->size, pack, pack_size, key, &out,
												 &out_size, &has_light, error, sizeof error);
	free(pack);
	if (ok && has_light && use->adjust)
		ok = use->adjust(use->user, out, out_size, &adjusted, &adjusted_size, error, sizeof error);
	if (!ok) {
		free(out);
		ToolLog_Write(TOOL_LOG_WARNING,
					  "%s: its downloaded light is refused, so it is baked on this computer: %s", model->key,
					  error);
		return false;
	}
	if (adjusted) {
		free(out);
		out = adjusted;
		out_size = adjusted_size;
	}
	/* A pack can say that the model gets no light, as a bake can. The
	   model's step then records no files. */
	if (has_light) {
		if (!LightPhase_WriteModel(phase, model, out, out_size))
			return false;
	} else {
		free(out);
		if (use->no_light && !use->no_light(phase, model, use->user))
			return false;
	}
	const ImportHash inputs = { key[0], key[1] };
	const char* const files[] = { model->rel };
	ImportReuse_Record(ctx, model->step, inputs, has_light ? files : NULL, has_light ? 1 : 0, NULL);
	if (has_light)
		ToolLog_Write(TOOL_LOG_INFO, "%s: %s downloaded (%.1f MiB)", model->key, phase->desc->light,
					  pack_size / 1048576.0);
	else
		ToolLog_Write(TOOL_LOG_INFO, "%s: %s (downloaded)", model->key, use->no_light_text);
	return true;
}

static int light_worker(void* user) {
	LightPhase* phase = user;
	const LightPhaseDesc* desc = phase->desc;
	while (!Import_ShouldStop(phase->ctx)) {
		const int i = Aeron_AtomicAdd(&phase->next, 1);
		if (i >= phase->count)
			break;
		ToolLog_Hold();
		LightModel model = { .key = phase->keys[i], .index = i };
		LightResult result = LIGHT_FAILED;
		if (!PathFormat(model.path, sizeof model.path, "%s/%s.glb", phase->models_dir, model.key) ||
			!PathFormat(model.rel, sizeof model.rel, "flight/models/%s.glb", model.key) ||
			!PathFormat(model.step, sizeof model.step, "%s/%s", desc->step_prefix, model.key)) {
			ToolLog_Write(TOOL_LOG_ERROR, "%s: the path of its model is too long", model.key);
		} else if (desc->missing_ok && !IsFile(model.path)) {
			ToolLog_Write(TOOL_LOG_DETAIL, "%s: the mod has no such model, so it gets no %s", model.key,
						  desc->light);
			result = LIGHT_DONE;
		} else if (!(model.bytes = (uint8_t*)ReadWholeFile(model.path, &model.size))) {
			ToolLog_Write(TOOL_LOG_ERROR, "%s: %s can't be read", model.key, model.path);
		} else {
			result = desc->light_model(phase, &model, desc->user);
		}
		free(model.bytes);
		if (result == LIGHT_REUSED)
			Aeron_AtomicAdd(&phase->reused, 1);
		else if (result == LIGHT_DOWNLOADED)
			Aeron_AtomicAdd(&phase->downloaded, 1);
		else if (result == LIGHT_BAKED)
			Aeron_AtomicAdd(&phase->baked, 1);
		/* The lock also keeps the two workers from adding to the import's list
		   of failures at once. */
		Aeron_MutexLock(phase->log_lock);
		ToolLog_Release();
		if (result == LIGHT_FAILED) {
			Aeron_AtomicAdd(&phase->failed, 1);
			if (desc->bake)
				Import_Failed(phase->ctx,
							  "The %s of %s couldn't be baked. To import the mod without baked light, set "
							  "Global Illumination to Off.",
							  desc->light, model.key);
			else
				Import_Failed(phase->ctx, "The old %s of %s couldn't be removed.", desc->light, model.key);
		}
		Aeron_MutexUnlock(phase->log_lock);
		if (desc->bake)
			Import_Advance(phase->ctx, 1, -1);
	}
	return 0;
}

bool LightPhase_Run(ImportContext* ctx, const LightPhaseDesc* desc, const char* const* keys, size_t count) {
	LightPhase phase = { .ctx = ctx, .desc = desc, .keys = keys, .count = (int)count };
	if (!PathFormat(phase.models_dir, sizeof phase.models_dir, "%s/flight/models", ctx->options->mod) ||
		!PathFormat(phase.effects_dir, sizeof phase.effects_dir, "%s/flight/effects", ctx->options->mod)) {
		Import_Failed(ctx, "The %s can't be baked: the mod's path is too long.", desc->light);
		return false;
	}
	phase.log_lock = Aeron_MutexCreate();
	phase.gpu_lock = Aeron_MutexCreate();
	if (!phase.log_lock || !phase.gpu_lock) {
		if (phase.log_lock)
			Aeron_MutexDestroy(phase.log_lock);
		if (phase.gpu_lock)
			Aeron_MutexDestroy(phase.gpu_lock);
		Import_Failed(ctx, "The %s can't be baked: the computer ran out of memory.", desc->light);
		return false;
	}
	/* Either worker can open the GPU, and the GPU needs SDL's video
	   subsystem. macOS only starts it on the program's first thread, which
	   this one is in the command-line importer. So it starts here, and not
	   on the worker that opens the GPU. If it can't start, opening the GPU
	   reports it. */
	const bool started_video =
		desc->bake && count && !SDL_WasInit(SDL_INIT_VIDEO) && SDL_InitSubSystem(SDL_INIT_VIDEO);
	if (desc->bake)
		Aeron_AtomicStore(&ctx->progress->total, (int)count);
	/* One worker runs on this thread, and another on its own. */
	AeronThread* other =
		desc->bake && count > 1 ? Aeron_ThreadCreate(desc->light, light_worker, &phase) : NULL;
	light_worker(&phase);
	if (other)
		Aeron_ThreadJoin(other);
	aeron_emissive_light_gpu_close(phase.gpu);
	if (started_video)
		SDL_QuitSubSystem(SDL_INIT_VIDEO);
	if (desc->bake && count && !Import_ShouldStop(ctx))
		ToolLog_Write(TOOL_LOG_INFO, "%s: %d baked, %d downloaded, %d reused from the previous import",
					  desc->title, Aeron_AtomicLoad(&phase.baked), Aeron_AtomicLoad(&phase.downloaded),
					  Aeron_AtomicLoad(&phase.reused));
	Aeron_MutexDestroy(phase.log_lock);
	Aeron_MutexDestroy(phase.gpu_lock);
	return Aeron_AtomicLoad(&phase.failed) == 0;
}
