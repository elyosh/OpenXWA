#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_filesystem.h>

#include "aeron/asset/flight_emissive_light.h"
#include "aeron/sync.h"
#include "aeron/time.h"
#include "bc7_codec.h"
#include "cook_model.h"
#include "effect_library.h"
#include "emissive_light.h"
#include "import_internal.h"
#include "ktx2_writer.h"
#include "model_conversion.h"
#include "opt_gltf_write.h"
#include "texture_restore.h"
#include "xwau_library.h"
#include "xwau_used_models.h"

static int compare_keys(const void* a, const void* b) {
	return strcmp(((const ImportModel*)a)->key, ((const ImportModel*)b)->key);
}

static bool wanted(const XwaModImportOptions* options, const char* key) {
	if (!options->only_count)
		return true;
	for (size_t i = 0; i < options->only_count; ++i)
		if (strcmp(options->only[i], key) == 0)
			return true;
	return false;
}

static bool listed(const ImportModel* models, size_t count, const char* key) {
	for (size_t i = 0; i < count; ++i)
		if (strcmp(models[i].key, key) == 0)
			return true;
	return false;
}

/* Adds the OPTs of the installation's FlightModels folder. */
static bool list_opts(ImportContext* ctx, ImportModel** models, size_t* count) {
	char dir[IMPORT_PATH_CAP];
	if (!Import_FindNoCase(ctx->options->source, "FlightModels", true, dir, sizeof dir)) {
		Import_Failed(ctx, "The installation has no FlightModels folder: %s", ctx->options->source);
		return false;
	}
	/* Only the models that the mod loads are converted. A request for some
	   models converts those. */
	XwauLines used = { 0 };
	bool filter = !ctx->options->only_count;
	if (filter) {
		XwauGameTables* tables = XwauGameTables_Load(ctx->options->source);
		if (!tables) {
			Report(dir, "the mod's tables can't be read, so every model is imported");
			filter = false;
		} else {
			const bool found = XwauUsedModels_Find(ctx->options->source, tables, &used);
			XwauGameTables_Free(tables);
			if (!found) {
				XwauLines_Free(&used);
				Import_Failed(ctx, "The computer ran out of memory.");
				return false;
			}
		}
	}
	size_t names_count = 0;
	char** names = ListDir(dir, true, &names_count);
	bool ok = true;
	size_t unused = 0;
	for (size_t i = 0; ok && i < names_count; ++i) {
		char path[IMPORT_PATH_CAP], key[IMPORT_KEY_CAP];
		SDL_PathInfo info;
		if (!EndsWithNoCase(names[i], ".opt") || !PathFormat(path, sizeof path, "%s/%s", dir, names[i]) ||
			!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE)
			continue;
		/* No object type can load an OPT without a name before .opt. */
		const size_t base_length = strlen(names[i]) - 4;
		if (base_length == 0)
			continue;
		if (base_length >= sizeof key) {
			ReportFatal(path, "has a name longer than the %d characters that a model key can hold",
						IMPORT_KEY_CAP - 1);
			continue;
		}
		LowerCopy(key, sizeof key, names[i]);
		key[base_length] = '\0';
		if (!wanted(ctx->options, key))
			continue;
		if (filter && !XwauUsedModels_Has(&used, key)) {
			++unused;
			continue;
		}
		if (listed(*models, *count, key)) {
			ToolLog_Write(TOOL_LOG_WARNING, "%s: another OPT has the same name in another case; skipped",
						  path);
			continue;
		}
		ImportModel* model = ARRAY_PUSH(*models, *count);
		ok = model && (model->opt = StrDup(path)) != NULL;
		if (ok) {
			snprintf(model->key, sizeof model->key, "%s", key);
			snprintf(model->base, sizeof model->base, "%.*s", (int)base_length, names[i]);
			model->size = (long long)info.size;
		}
	}
	FreeList(names, names_count);
	XwauLines_Free(&used);
	if (unused)
		ReportDetail(NULL, "%zu models aren't imported, because the mod never loads them", unused);
	if (!ok)
		Import_Failed(ctx, "The computer ran out of memory.");
	return ok;
}

/* Adds the models of the authoring folder that the installation doesn't
 * have: models/<key>/<key>.gltf. */
static bool list_authored(ImportContext* ctx, ImportModel** models, size_t* count) {
	char dir[IMPORT_PATH_CAP];
	if (!PathFormat(dir, sizeof dir, "%s/models", ctx->options->authoring))
		return false;
	size_t names_count = 0;
	char** names = ListDir(dir, true, &names_count);
	bool ok = true;
	for (size_t i = 0; ok && i < names_count; ++i) {
		char gltf[IMPORT_PATH_CAP];
		if (names[i][0] == '.' || !wanted(ctx->options, names[i]) || listed(*models, *count, names[i]) ||
			!PathFormat(gltf, sizeof gltf, "%s/%s/%s.gltf", dir, names[i], names[i]) || !IsFile(gltf))
			continue;
		if (strlen(names[i]) >= IMPORT_KEY_CAP) {
			ReportFatal(gltf, "has a name longer than the %d characters that a model key can hold",
						IMPORT_KEY_CAP - 1);
			continue;
		}
		ImportModel* model = ARRAY_PUSH(*models, *count);
		ok = model != NULL;
		if (ok) {
			snprintf(model->key, sizeof model->key, "%s", names[i]);
			snprintf(model->base, sizeof model->base, "%s", names[i]);
		}
	}
	FreeList(names, names_count);
	if (!ok)
		Import_Failed(ctx, "The computer ran out of memory.");
	return ok;
}

bool ImportModels_List(ImportContext* ctx, ImportModel** models, size_t* count) {
	*models = NULL;
	*count = 0;
	if (!list_opts(ctx, models, count) || (ctx->options->authoring && !list_authored(ctx, models, count)))
		return false;
	if (!*count) {
		Import_Failed(ctx,
					  ctx->options->only_count ? "None of the models asked for are in %s"
											   : "The installation's FlightModels folder has no models: %s",
					  ctx->options->source);
		return false;
	}
	qsort(*models, *count, sizeof **models, compare_keys);
	return true;
}

void ImportModels_Free(ImportModel* models, size_t count) {
	for (size_t i = 0; i < count; ++i) {
		free(models[i].opt);
		free(models[i].glb);
		free(models[i].failed);
		cJSON_Delete(models[i].files);
	}
	free(models);
}

/* ---- Reusing the models of the previous import -------------------------- */

bool ImportModels_Hash(ImportContext* ctx, const ImportModel* models, size_t count, ImportHash* out) {
	const XwaModImportOptions* options = ctx->options;
	if (options->authoring)
		return false;
	ImportHasher* hasher = ImportHasher_Create();
	if (!hasher)
		return false;
	const bool light = options->bake_cockpit_light;
	const uint32_t numbers[] = { MODEL_CONVERSION_VERSION,
								 GLTF_COOK_VERSION,
								 options->restore_textures,
								 options->restore_textures ? TEXTURE_RESTORE_VERSION : 0,
								 light,
								 light ? EMISSIVE_LIGHT_BAKE_VERSION : 0,
								 light ? AERON_FLIGHT_EMISSIVE_LIGHT_VERSION : 0,
								 light ? EFFECT_LIBRARY_BAKE_VERSION : 0,
								 light ? XWAU_LIBRARY_VERSION : 0,
								 (uint32_t)options->zstd_level };
	ImportHasher_Add(hasher, numbers, sizeof numbers);
	/* Add the weights of the networks that the models use, with their
	   sizes. The import doesn't read the weights of an option that is off.
	   The interior light also reads the denoiser's weights, but only the
	   cockpit light puts them in the models. */
	const uint64_t sizes[2] = { ctx->restore_weights_size, light ? ctx->denoiser_weights_size : 0 };
	ImportHasher_Add(hasher, sizes, sizeof sizes);
	if (ctx->restore_weights)
		ImportHasher_Add(hasher, ctx->restore_weights, ctx->restore_weights_size);
	if (light && ctx->denoiser_weights)
		ImportHasher_Add(hasher, ctx->denoiser_weights, ctx->denoiser_weights_size);
	bool ok = Import_HashVersion(options->source, hasher);
	for (size_t i = 0; ok && i < count; ++i) {
		SDL_PathInfo info;
		ok = models[i].opt && SDL_GetPathInfo(models[i].opt, &info);
		if (!ok)
			break;
		const int64_t file[2] = { (int64_t)info.size, (int64_t)info.modify_time };
		ImportHasher_AddText(hasher, models[i].key);
		ImportHasher_AddText(hasher, models[i].base);
		ImportHasher_Add(hasher, file, sizeof file);
	}
	const ImportHash hash = ImportHasher_Finish(hasher);
	if (ok)
		*out = hash;
	return ok;
}

bool ImportModels_Reuse(ImportContext* ctx, ImportModel* models, size_t count, ImportHash hash) {
	if (!ImportReuse_Take(ctx, MODELS_STEP, hash, false))
		return false;
	for (size_t i = 0; i < count; ++i) {
		ImportModel* model = &models[i];
		char path[IMPORT_PATH_CAP], step[IMPORT_PATH_CAP];
		if (!PathFormat(path, sizeof path, "%s/flight/models/%s.glb", ctx->options->mod, model->key) ||
			!IsFile(path)) {
			Import_Failed(ctx, "The model %s isn't among the models of the previous import.", model->key);
			return true;
		}
		if (!(model->glb = StrDup(path))) {
			Import_Failed(ctx, "The computer ran out of memory.");
			return true;
		}
		model->cooked = true;
		if (PathFormat(step, sizeof step, "light/%s", model->key))
			ImportReuse_Keep(ctx, step);
	}
	ToolLog_Write(TOOL_LOG_INFO, "Models: %zu reused from the previous import", count);
	return true;
}

/* ---- The workers -------------------------------------------------------- */

typedef struct Pool {
	ImportContext* ctx;
	ImportModel** order; /* the models, largest OPT first */
	size_t count;
	volatile int next;
	volatile int done_kb;
	int total_kb;
	ModelConversion conversion;
	AeronGltfCookOptions cook;
	const ImportAuthoring* authoring;
	char glb_dir[IMPORT_PATH_CAP];
	/* shared_inputs is the hash of the inputs that all the models share
	   (hash_shared_inputs). It is only set when has_shared_inputs is. */
	ImportHash shared_inputs;
	bool has_shared_inputs;
} Pool;

static void fail(ImportContext* ctx, ImportModel* model, const char* reason) {
	ToolLog_Write(TOOL_LOG_ERROR, "The model %s couldn't be imported: %s.", model->key, reason);
	model->failed = StrDup(reason);
	Aeron_AtomicAdd(&ctx->progress->failures, 1);
}

/* Converts the OPT into folder `dir`, as <dir>/<key>.gltf with its files. */
static bool convert(Pool* pool, ImportModel* model, const char* dir) {
	char from[IMPORT_PATH_CAP], to[IMPORT_PATH_CAP];
	if (!RemoveTree(dir) || !MakeDirs(dir)) {
		fail(pool->ctx, model, "its work folder can't be created");
		return false;
	}
	if (!ModelConversion_Convert(&pool->conversion, model->opt, model->base, dir)) {
		fail(pool->ctx, model, "the conversion failed");
		return false;
	}
	if (!PathFormat(from, sizeof from, "%s/%s.gltf", dir, model->base) ||
		!PathFormat(to, sizeof to, "%s/%s.gltf", dir, model->key) ||
		(strcmp(from, to) != 0 && !Import_Rename(from, to))) {
		fail(pool->ctx, model, "its .gltf file can't be renamed");
		return false;
	}
	return true;
}

/* The probes bake of an authoring model, where the Blender add-on writes
 * it. */
static bool probes_folder(const char* model_dir, char* out, size_t cap) {
	char path[IMPORT_PATH_CAP];
	if (!PathFormat(out, cap, "%s/bake/probes", model_dir))
		return false;
	static const char* const files[] = { "bake.json", "probes.ktx2", "grid.ktx2" };
	for (size_t i = 0; i < sizeof files / sizeof files[0]; ++i)
		if (!PathFormat(path, sizeof path, "%s/%s", out, files[i]) || !IsFile(path))
			return false;
	return true;
}

/* Converts the model into the authoring folder, unless the user changed it
 * there. Sets the .gltf to cook and its probes. */
static bool place_authoring(Pool* pool, ImportModel* model, char* gltf, char* probes) {
	char rel[IMPORT_PATH_CAP], dir[IMPORT_PATH_CAP], staging[IMPORT_PATH_CAP];
	if (!PathFormat(rel, sizeof rel, "models/%s", model->key) ||
		!PathFormat(dir, sizeof dir, "%s/%s", pool->authoring->folder, rel) ||
		!PathFormat(gltf, IMPORT_PATH_CAP, "%s/%s.gltf", dir, model->key) ||
		!PathFormat(staging, sizeof staging, "%s/models/.staging.%s", pool->authoring->folder, model->key)) {
		fail(pool->ctx, model, "its path is too long");
		return false;
	}
	model->state = model->opt ? ImportAuthoring_State(pool->authoring, rel) : IMPORT_AUTHORING_AUTHORED;
	if (model->state == IMPORT_AUTHORING_EDITED)
		ToolLog_Write(TOOL_LOG_DETAIL, "%s: edited since its import, kept", rel);
	else if (model->state == IMPORT_AUTHORING_AUTHORED)
		ToolLog_Write(TOOL_LOG_DETAIL, "%s: not made by the importer, kept", rel);
	else {
		if (!convert(pool, model, staging)) {
			RemoveTree(staging);
			return false;
		}
		if (!(model->files = ImportAuthoring_Place(pool->authoring, staging, rel))) {
			RemoveTree(staging);
			fail(pool->ctx, model, "it can't be placed in the authoring folder");
			return false;
		}
	}
	if (!probes_folder(dir, probes, IMPORT_PATH_CAP))
		probes[0] = '\0';
	return true;
}

/* AeronGltfCookUriImageSource over a converted document. */
static bool document_image(void* context, const char* uri, AeronGltfCookImageView* out) {
	OptGltfImageView view;
	if (!OptGltf_ImageViewByUri((const OptGltfDocument*)context, uri, &view))
		return false;
	out->rgba = view.rgba;
	out->width = (int)view.width;
	out->height = (int)view.height;
	return true;
}

/* Hashes the inputs that all the models of the import share: the
 * installation's name and version files, and the version numbers of the
 * code that makes the models and the effect libraries. Returns false when
 * the installation has no version file. The models then get no source hash.
 *
 * The texture restoration is left out on purpose. A model's baked light
 * then has the same key with the restoration on and off, so both kinds of
 * import use the same light pack.
 *
 * Raise GLTF_COOK_VERSION when you change what this function or
 * hash_model_source hashes. Otherwise the models that an import reuses from
 * the previous import keep their old source hash, and their light keeps a
 * key that a first import doesn't compute. */
static bool hash_shared_inputs(ImportContext* ctx, ImportHash* out) {
	ImportHasher* hasher = ImportHasher_Create();
	if (!hasher)
		return false;
	const uint32_t numbers[] = { MODEL_CONVERSION_VERSION, GLTF_COOK_VERSION, EFFECT_LIBRARY_BAKE_VERSION,
								 XWAU_LIBRARY_VERSION };
	ImportHasher_Add(hasher, numbers, sizeof numbers);
	const bool ok = Import_HashVersion(ctx->options->source, hasher);
	const ImportHash hash = ImportHasher_Finish(hasher);
	if (ok)
		*out = hash;
	return ok;
}

/* Computes the model's source hash, which the light bakes' keys use
 * (cooked_glb.h). It hashes the shared inputs, the model's name and its OPT
 * file. It doesn't read the other files that the conversion uses, such as
 * the model's materials and skins. The key assumes that two installations
 * with the same version files have the same materials and skins. */
static bool hash_model_source(const Pool* pool, const ImportModel* model, uint64_t hash[2]) {
	ImportHasher* hasher = pool->has_shared_inputs ? ImportHasher_Create() : NULL;
	if (!hasher)
		return false;
	ImportHasher_Add(hasher, &pool->shared_inputs, sizeof pool->shared_inputs);
	ImportHasher_AddText(hasher, model->key);
	ImportHasher_AddText(hasher, model->base);
	const bool ok = ImportHasher_AddFile(hasher, model->opt);
	const ImportHash h = ImportHasher_Finish(hasher);
	hash[0] = h.low;
	hash[1] = h.high;
	return ok;
}

/* Converts the model in memory and cooks it into `glb`. */
static bool import_in_memory(Pool* pool, ImportModel* model, const char* glb) {
	ModelConversionModel* built = NULL;
	if (!ModelConversion_Build(&pool->conversion, model->opt, model->base, &built)) {
		fail(pool->ctx, model, "the conversion failed");
		return false;
	}
	const OptGltfDocument* document = ModelConversion_Document(built);
	const cgltf_data* data = OptGltf_Data((OptGltfDocument*)document);
	size_t json_size = 0;
	char* json = OptGltf_Json(document, &json_size);
	bool cooked = false;
	uint64_t source[2];
	const bool has_source = hash_model_source(pool, model, source);
	if (has_source)
		ToolLog_Write(TOOL_LOG_DETAIL, "%s: source hash %016llx%016llx", model->key,
					  (unsigned long long)source[1], (unsigned long long)source[0]);
	if (!json)
		fail(pool->ctx, model, "the computer ran out of memory");
	else {
		const AeronGltfCookInput input = {
			.json = json,
			.json_size = json_size,
			.label = model->opt,
			.bin = data->buffers_count ? data->buffers[0].data : NULL,
			.bin_size = data->buffers_count ? data->buffers[0].size : 0,
			.images = document_image,
			.images_context = (void*)document,
			.source_hash = has_source ? source : NULL,
		};
		if (!(cooked = aeron_gltf_cook_model_input(&input, glb, &pool->cook, NULL)))
			fail(pool->ctx, model, "it can't be prepared for the game");
	}
	free(json);
	ModelConversion_FreeModel(built);
	return cooked;
}

static void import_model(Pool* pool, ImportModel* model) {
	ImportContext* ctx = pool->ctx;
	const uint64_t start = Aeron_NowUs();
	char gltf[IMPORT_PATH_CAP], glb[IMPORT_PATH_CAP], probes[IMPORT_PATH_CAP] = "";
	if (!PathFormat(glb, sizeof glb, "%s/%s.glb", pool->glb_dir, model->key)) {
		fail(ctx, model, "its path is too long");
		return;
	}
	if (pool->authoring) {
		if (!place_authoring(pool, model, gltf, probes))
			return;
		if (!(model->cooked = aeron_gltf_cook_model(gltf, glb, &pool->cook, probes[0] ? probes : NULL)))
			fail(ctx, model, "it can't be prepared for the game");
	} else
		model->cooked = import_in_memory(pool, model, glb);
	if (model->cooked && !(model->glb = StrDup(glb))) {
		fail(ctx, model, "the computer ran out of memory");
		model->cooked = false;
	}
	model->seconds = (double)(Aeron_NowUs() - start) / 1e6;
	if (model->cooked)
		ToolLog_Write(TOOL_LOG_DETAIL, "%s: done in %.1f s", model->key, model->seconds);
}

static int worker(void* user) {
	Pool* pool = user;
	for (;;) {
		const int index = Aeron_AtomicAdd(&pool->next, 1);
		if ((size_t)index >= pool->count || Import_ShouldStop(pool->ctx))
			break;
		ImportModel* model = pool->order[index];
		import_model(pool, model);
		const int kb = (int)(model->size / 1024) + 1;
		const int done = Aeron_AtomicAdd(&pool->done_kb, kb) + kb;
		Import_Advance(pool->ctx, 1, (int)((long long)done * 1000 / pool->total_kb));
	}
	return 0;
}

/* Largest OPT first, then by key. */
static int compare_sizes(const void* a, const void* b) {
	const ImportModel* ma = *(ImportModel* const*)a;
	const ImportModel* mb = *(ImportModel* const*)b;
	return ma->size != mb->size ? (ma->size < mb->size ? 1 : -1) : strcmp(ma->key, mb->key);
}

bool ImportModels_Run(ImportContext* ctx, ImportModel* models, size_t count,
					  const ImportAuthoring* authoring) {
	Pool* pool = calloc(1, sizeof *pool);
	if (!pool || !(pool->order = malloc(count * sizeof *pool->order))) {
		free(pool);
		Import_Failed(ctx, "The computer ran out of memory.");
		return false;
	}
	pool->ctx = ctx;
	pool->count = count;
	pool->authoring = authoring;
	pool->total_kb = 1;
	for (size_t i = 0; i < count; ++i) {
		pool->order[i] = &models[i];
		pool->total_kb += (int)(models[i].size / 1024) + 1;
	}
	qsort(pool->order, count, sizeof *pool->order, compare_sizes);

	bool ok = PathFormat(pool->glb_dir, sizeof pool->glb_dir, "%s/flight/models", ctx->options->mod) &&
			  MakeDirs(pool->glb_dir);
	if (!ok)
		Import_Failed(ctx, "The folder %s can't be created.", pool->glb_dir);
	SetReportProgram("opt2gltf");
	if (ok && !ModelConversion_InitXwau(&pool->conversion, ctx->options->source)) {
		Import_Failed(ctx, "The installation's materials, missions and tables can't be read.");
		ok = false;
	}
	pool->conversion.names = &ctx->names;
	pool->has_shared_inputs = ok && hash_shared_inputs(ctx, &pool->shared_inputs);
	if (ctx->restored)
		pool->conversion.restore = (OptGltfRestore) { ImportTextures_Restore, ctx->restored };

	if (ok) {
		aeron_gltf_cook_default_options(&pool->cook);
		if (ctx->options->zstd_level > 0)
			pool->cook.zstd_level = ctx->options->zstd_level;
		/* Set here once, so the cooks running at once don't set it. */
		const int zstd_level = ktx2_zstd_level();
		ktx2_set_zstd_level(pool->cook.zstd_level);

		int workers = ctx->options->jobs > 0 ? ctx->options->jobs : ctx->cores / 2;
		if (workers < 1)
			workers = 1;
		if ((size_t)workers > count)
			workers = (int)count;
		bc7_codec_set_max_threads((unsigned)(ctx->cores / workers > 1 ? ctx->cores / workers : 1));
		ToolLog_Write(TOOL_LOG_DETAIL, "Converting %zu models on %d threads", count, workers);

		AeronThread** threads = calloc((size_t)workers, sizeof *threads);
		int started = 0;
		for (; threads && started < workers; ++started)
			if (!(threads[started] = Aeron_ThreadCreate("model import", worker, pool)))
				break;
		if (!started) {
			Import_Failed(ctx, "The model conversion can't be started.");
			ok = false;
		}
		for (int i = 0; i < started; ++i)
			Aeron_ThreadJoin(threads[i]);
		free(threads);
		bc7_codec_set_max_threads(0);
		ktx2_set_zstd_level(zstd_level);
	}
	ModelConversion_Free(&pool->conversion);
	free(pool->order);
	free(pool);
	return ok;
}
