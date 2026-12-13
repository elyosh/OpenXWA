/*
 * Bakes the interior light of the hangars: the light that the lit surfaces
 * of a hangar model cast in its bay, which the bake writes into the model's
 * probes and into a lightmap of its surfaces
 * (aeron/tools/gltf_cook/interior_light.h). The hangar models are the
 * `hangar_model` values of flight/hangars.yaml, and the stock hangar.
 * resources/remaster/interior_light.yaml gives the light strength, and the
 * settings of the hangars whose bay the search gets wrong.
 *
 * The models that the settings file lists under `tunnels` get the same bake,
 * such as the segments of the Death Star tunnel
 * (docs/death_star_tunnel_light_plan.md). A tunnel needs no bay search. The
 * code below calls every model a hangar, tunnels included.
 *
 * The bake writes into the models that the models step made. When that step
 * reuses the previous import's models, the hangars still have the previous
 * import's bake. The input hash leaves out what the bake wrote, so a hangar
 * keeps that bake when its inputs haven't changed, and is baked again when
 * they have. A hangar that doesn't get a bake loses its old one.
 *
 * A hangar that can't reuse the previous import's bake gets its light from a
 * light pack when there is one for its input hash (light_source.c), and is
 * baked otherwise.
 *
 * The light strength isn't in the input hash. A reused bake or a pack's
 * light only gets the import's strength as its probes' intensity.
 *
 * Like the cockpit light, two hangars bake at a time on one GPU, and each
 * worker holds back its messages until its hangar is done. The first bake
 * opens the GPU.
 */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_init.h>

#include "aeron/sync.h"
#include "aeron/time.h"
#include "baked_light.h"
#include "cook_model.h"
#include "flight_data.h"
#include "import_internal.h"
#include "interior.h"
#include "interior_light.h"
#include "interior_settings.h"
#include "yaml_json.h"

/* The stock hangar, which flight/hangars.yaml doesn't name. */
#define STOCK_HANGAR "hangar"

typedef struct HangarQueue {
	ImportContext* ctx;
	const char* models_dir;
	const char* effects_dir;
	const char* opts_dir;      /* the installation's FlightModels folder, or "" */
	const char* settings_path; /* for the messages */
	const InteriorSettings* settings;
	char** keys;
	int count;
	volatile int next; /* the next hangar to take */
	/* Bake the hangars. Otherwise only remove the bakes that came with
	   reused models. */
	bool bake;
	/* The models step reused the previous import's models. */
	bool models_reused;
	/* The GPU of the bakes. The first bake opens it, so that an import
	   whose hangars all get a light pack opens none. gpu_tried says that it
	   was tried. gpu_lock guards both fields. */
	AeronMutex* gpu_lock;
	AeronEmissiveLightGpu* gpu;
	bool gpu_tried;
	/* Taken to write a hangar's held messages, so that they stay together. */
	AeronMutex* log_lock;
	volatile int reused, downloaded, baked;
} HangarQueue;

/* Returns the GPU of the bakes, and opens it at the first call. Returns
 * NULL when it can't be opened. The tool log then has the reason. */
static AeronEmissiveLightGpu* bake_gpu(HangarQueue* queue) {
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

/* Holds one model to light: a hangar or a tunnel. */
typedef struct Hangar {
	const char* key;
	char path[IMPORT_PATH_CAP]; /* the GLB */
	char rel[IMPORT_PATH_CAP];  /* the GLB's path in the mod */
	char step[IMPORT_PATH_CAP]; /* the step's name in import_hashes.json */
	uint8_t* bytes;
	size_t size;
} Hangar;

/* Adds `key` to `keys` unless it is there. */
static bool add_key(char*** keys, size_t* count, const char* key) {
	for (size_t i = 0; i < *count; ++i)
		if (strcmp((*keys)[i], key) == 0)
			return true;
	const bool ok = ArrayGrow((void**)keys, *count, sizeof **keys) && ((*keys)[*count] = StrDup(key));
	*count += ok;
	return ok;
}

/* Adds to `keys` the value of each `hangar_model` key in `node`, at any
 * depth. */
static bool add_hangar_models(const cJSON* node, char*** keys, size_t* count) {
	const cJSON* child;
	cJSON_ArrayForEach(child, node) {
		if (child->string && strcmp(child->string, "hangar_model") == 0 && cJSON_IsString(child)) {
			if (!add_key(keys, count, child->valuestring))
				return false;
		} else if ((cJSON_IsObject(child) || cJSON_IsArray(child)) &&
				   !add_hangar_models(child, keys, count)) {
			return false;
		}
	}
	return true;
}

/* Adds to `keys` the tunnel models of `settings` that the mod has in
 * `models_dir`. */
static bool add_tunnels(const InteriorSettings* settings, const char* models_dir, char*** keys,
						size_t* count) {
	const uint32_t tunnels = interior_settings_tunnel_count(settings);
	for (uint32_t i = 0; i < tunnels; ++i) {
		/* The models' files have lower-case names. */
		char key[IMPORT_KEY_CAP], path[IMPORT_PATH_CAP];
		const char* name = interior_settings_tunnel_name(settings, i);
		size_t length = 0;
		for (; name[length] && length + 1 < sizeof key; ++length)
			key[length] = (char)tolower((unsigned char)name[length]);
		key[length] = '\0';
		if (name[length] || !PathFormat(path, sizeof path, "%s/%s.glb", models_dir, key) || !IsFile(path))
			continue;
		if (!add_key(keys, count, key))
			return false;
	}
	return true;
}

/* Lists the hangar models and the tunnel models that the mod has, sorted.
 * `settings` names the tunnels, and can be NULL. Reports a failure. */
static bool list_hangars(ImportContext* ctx, const InteriorSettings* settings, const char* models_dir,
						 char*** keys, size_t* count) {
	char path[IMPORT_PATH_CAP], error[512];
	*keys = NULL;
	*count = 0;
	if (!PathFormat(path, sizeof path, "%s/flight/hangars.yaml", ctx->options->mod)) {
		Import_Failed(ctx, "The interior light can't be baked: the mod's path is too long.");
		return false;
	}
	cJSON* root = IsFile(path) ? YamlJson_Load(path, error, sizeof error) : NULL;
	if (IsFile(path) && !root) {
		Import_Failed(ctx, "The interior light can't be baked: %s", error);
		return false;
	}
	const bool ok = add_key(keys, count, STOCK_HANGAR) && add_hangar_models(root, keys, count) &&
					add_tunnels(settings, models_dir, keys, count);
	cJSON_Delete(root);
	if (!ok) {
		FreeList(*keys, *count);
		*keys = NULL;
		*count = 0;
		Import_Failed(ctx, "The interior light can't be baked: the computer ran out of memory.");
		return false;
	}
	qsort(*keys, *count, sizeof **keys, CompareStrings);
	return true;
}

/* Writes `bytes` as the hangar's model, and updates the records of the
 * steps that made it. */
static bool write_model(ImportContext* ctx, Hangar* h, uint8_t* bytes, size_t size) {
	if (!aeron_gltf_cook_replace_file(h->path, bytes, size)) {
		free(bytes);
		ToolLog_Write(TOOL_LOG_ERROR, "%s: %s can't be written", h->key, h->path);
		return false;
	}
	free(h->bytes);
	h->bytes = bytes;
	h->size = size;
	ImportReuse_FileChanged(ctx, h->rel);
	return true;
}

/* Removes an old bake from the hangar's model: one that came with the
 * models that the models step reused. */
static bool remove_bake(ImportContext* ctx, Hangar* h) {
	uint8_t* out = NULL;
	size_t out_size = 0;
	bool removed = false;
	char error[256];
	if (!aeron_gltf_cook_remove_interior_light(h->bytes, h->size, &out, &out_size, &removed, error,
											   sizeof error)) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: its old interior light can't be removed: %s", h->key, error);
		return false;
	}
	if (!removed) {
		free(out);
		return true;
	}
	ToolLog_Write(TOOL_LOG_DETAIL, "%s: removed the interior light of the previous import", h->key);
	return write_model(ctx, h, out, out_size);
}

/* Gives the probes of a reused bake the light strength `strength`. Sets
 * *changed when it wasn't theirs. */
static bool set_strength(ImportContext* ctx, Hangar* h, float strength, bool* changed) {
	uint8_t* out = NULL;
	size_t out_size = 0;
	char error[256];
	*changed = false;
	if (aeron_gltf_cook_probe_source(h->bytes, h->size) != AERON_COOKED_PROBES_INTERIOR_LIGHT)
		return true;
	if (!aeron_gltf_cook_set_probe_intensity(h->bytes, h->size, strength, &out, &out_size, error,
											 sizeof error)) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: the light strength can't be changed: %s", h->key, error);
		return false;
	}
	*changed = out != NULL;
	return !out || write_model(ctx, h, out, out_size);
}

/* Gives the hangar the light of the pack for the bake `key`, if there is
 * such a pack, with the light strength `strength`. Returns false when
 * there is none, or when it can't be used: the hangar is then baked. */
static bool use_pack(HangarQueue* queue, Hangar* h, const uint64_t key[2], float strength) {
	ImportContext* ctx = queue->ctx;
	size_t pack_size = 0;
	uint8_t* pack = ImportLightSource_Get(ctx, h->key, key, &pack_size);
	if (!pack)
		return false;
	uint8_t *out = NULL, *scaled = NULL;
	size_t out_size = 0, scaled_size = 0;
	bool has_light = false;
	char error[512];
	bool ok = aeron_gltf_cook_baked_light_attach(h->bytes, h->size, pack, pack_size, key, &out, &out_size,
												 &has_light, error, sizeof error);
	free(pack);
	/* The pack's probes have the light strength of the import that the
	   pack was made from. */
	if (ok && has_light)
		ok = aeron_gltf_cook_set_probe_intensity(out, out_size, strength, &scaled, &scaled_size, error,
												 sizeof error);
	if (!ok) {
		free(out);
		ToolLog_Write(TOOL_LOG_WARNING,
					  "%s: its downloaded light is refused, so it is baked on this computer: %s", h->key,
					  error);
		return false;
	}
	if (scaled) {
		free(out);
		out = scaled;
		out_size = scaled_size;
	}
	/* Like a bake that found no light, a pack that says so removes an old
	   bake, and its step records no files. */
	if (!(has_light ? write_model(ctx, h, out, out_size) : remove_bake(ctx, h)))
		return false;
	const ImportHash inputs = { key[0], key[1] };
	const char* const files[] = { h->rel };
	ImportReuse_Record(ctx, h->step, inputs, has_light ? files : NULL, has_light ? 1 : 0, NULL);
	if (has_light)
		ToolLog_Write(TOOL_LOG_INFO, "%s: interior light downloaded (%.1f MiB)", h->key,
					  pack_size / 1048576.0);
	else
		ToolLog_Write(TOOL_LOG_INFO, "%s: it gets no interior light (downloaded)", h->key);
	return true;
}

/* Returns the hash of the geometry of the hangar's OPT file in the
 * installation. The settings file tells models with the same name apart by
 * this hash (interior_settings.h). Returns 0 when the installation has no
 * OPT file for the hangar, which is then a model of the authoring folder,
 * or when the file can't be read.
 *
 * With an authoring folder, the model can be an edited copy of the
 * conversion. It still gets the entry of the OPT file, which is only right
 * while the edit keeps the shape of the bay. */
static uint64_t opt_geometry(const HangarQueue* queue, const char* key) {
	char name[IMPORT_PATH_CAP], path[IMPORT_PATH_CAP];
	if (!queue->opts_dir[0] || !PathFormat(name, sizeof name, "%s.opt", key) ||
		!Import_FindNoCase(queue->opts_dir, name, false, path, sizeof path))
		return 0;
	opt_error_t error;
	opt_file_t* opt = opt_load_file(path, &error);
	if (!opt) {
		ToolLog_Write(TOOL_LOG_WARNING,
					  "%s: its OPT file can't be read (%s), so no entry of %s applies to it", key, error.msg,
					  queue->settings_path);
		return 0;
	}
	const uint64_t hash = opt_geometry_hash(opt);
	opt_free(opt);
	return hash;
}

/* Writes the advice to give a hangar's box in the settings file. A model
 * without an OPT file (`geometry` 0) can't have an entry there. */
static void box_advice(const HangarQueue* queue, uint64_t geometry, char* text, size_t cap) {
	if (geometry)
		snprintf(text, cap, "give its box in %s (geometry \"%016llx\")", queue->settings_path,
				 (unsigned long long)geometry);
	else
		snprintf(text, cap, "its box can't be given in %s, because the installation has no OPT file for it",
				 queue->settings_path);
}

/* Logs why the bay that the search found may be wrong. */
static void warn_problems(const HangarQueue* queue, const char* key, const Interior* interior,
						  uint64_t geometry) {
	const uint32_t problems = interior_problems(interior);
	if (!problems)
		return;
	char reasons[512] = "";
	size_t used = 0;
	if (problems & INTERIOR_FILL_LIMIT)
		used += (size_t)snprintf(reasons + used, sizeof reasons - used,
								 "the fill stopped at its limit of %u voxels, and may have leaked out of "
								 "the bay",
								 INTERIOR_MAX_VOXELS);
	if ((problems & INTERIOR_SPARSE) && used < sizeof reasons)
		snprintf(reasons + used, sizeof reasons - used,
				 "%sthe voxels fill only %.0f%% of the bay's box, so the fill may have leaked out of the bay",
				 used ? "; " : "", 100.0 * interior->filled);
	char advice[IMPORT_PATH_CAP + 96];
	box_advice(queue, geometry, advice, sizeof advice);
	ToolLog_Write(TOOL_LOG_WARNING,
				  "%s: the bay search may have gone wrong: %s. Check the hangar's light in the game. If its "
				  "bay is wrong, %s",
				  key, reasons, advice);
}

/* Gives hangar or tunnel `h` its interior light: from the previous import,
 * else from a light pack, else from a bake. Logs a line about it. The
 * calling thread holds back its messages. Returns false after an error,
 * which the caller reports. A hangar that has no bay or no lit surface isn't
 * an error. */
static bool bake_hangar(HangarQueue* queue, Hangar* h) {
	ImportContext* ctx = queue->ctx;
	const uint64_t start = Aeron_NowUs();
	if (!queue->bake)
		return remove_bake(ctx, h);
	InteriorEntry entry;
	const uint64_t geometry = opt_geometry(queue, h->key);
	if (!interior_entry_glb(h->bytes, h->size, queue->settings, h->key, geometry, &entry)) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: the model doesn't load, so its interior light can't be baked",
					  h->key);
		return false;
	}
	const char* without_entry =
		entry.tunnel ? "the tunnels' settings" : "the default settings and the bay search";
	if (!geometry && entry.name_entries > 0)
		ToolLog_Write(TOOL_LOG_WARNING,
					  "%s: the installation has no OPT file for this model, so the %s that %s has for its "
					  "name can't apply to it. It gets %s",
					  h->key, entry.name_entries == 1 ? "entry" : "entries", queue->settings_path,
					  without_entry);
	else if (!entry.matched && entry.name_entries > 0)
		ToolLog_Write(
			TOOL_LOG_WARNING,
			"%s: %s has %u %s for this model's name, but none for its geometry \"%016llx\". It gets %s",
			h->key, queue->settings_path, entry.name_entries, entry.name_entries == 1 ? "entry" : "entries",
			(unsigned long long)geometry, without_entry);
	uint64_t hash[2];
	const bool hashed = interior_light_input_hash(ctx->denoiser_hash, h->bytes, h->size, queue->effects_dir,
												  &entry, NULL, hash);
	const ImportHash inputs = { hash[0], hash[1] };
	if (hashed)
		ToolLog_Write(TOOL_LOG_DETAIL, "%s: interior light key %016llx%016llx", h->key,
					  (unsigned long long)hash[1], (unsigned long long)hash[0]);
	const char* const files[] = { h->rel };
	if (!entry.bake) {
		/* The step records no files, so that the next import's estimate
		   knows that it has nothing to bake. */
		if (!remove_bake(ctx, h))
			return false;
		if (hashed)
			ImportReuse_Record(ctx, h->step, inputs, NULL, 0, NULL);
		ToolLog_Write(TOOL_LOG_INFO, "%s: its settings entry turns off the interior light", h->key);
		return true;
	}
	/* With reused models, the model already has the previous import's
	   bake. Otherwise the step puts it back. */
	const bool reused = hashed && (queue->models_reused ? ImportReuse_KeepSame(ctx, h->step, inputs)
														: ImportReuse_Take(ctx, h->step, inputs, false));
	if (reused) {
		bool changed = false;
		if (!queue->models_reused) {
			ImportReuse_FileChanged(ctx, h->rel);
			free(h->bytes);
			h->bytes = (uint8_t*)ReadWholeFile(h->path, &h->size);
			if (!h->bytes) {
				ToolLog_Write(TOOL_LOG_ERROR, "%s: %s can't be read", h->key, h->path);
				return false;
			}
		}
		if (!set_strength(ctx, h, entry.light_strength, &changed))
			return false;
		if (changed)
			ToolLog_Write(
				TOOL_LOG_INFO,
				"%s: interior light reused from the previous import, with the new light strength %g", h->key,
				entry.light_strength);
		else
			ToolLog_Write(TOOL_LOG_INFO, "%s: interior light reused from the previous import", h->key);
		Aeron_AtomicAdd(&queue->reused, 1);
		return true;
	}
	if (hashed && use_pack(queue, h, hash, entry.light_strength)) {
		Aeron_AtomicAdd(&queue->downloaded, 1);
		return true;
	}
	/* A cancel during the download leaves the hangar without a pack. It
	   must not start a bake, which can't be cancelled. */
	if (Import_ShouldStop(ctx))
		return true;

	Interior interior;
	const InteriorResult found = interior_find_glb(h->bytes, h->size, queue->settings, h->key, geometry,
												   ctx->cores, &interior, &entry);
	InteriorLightResult result = INTERIOR_LIGHT_FAILED;
	uint8_t* out = NULL;
	size_t out_size = 0;
	InteriorLightReport report;
	switch (found) {
		case INTERIOR_FAILED:
			break;
		case INTERIOR_NOT_BAKED:
			result = INTERIOR_LIGHT_DARK;
			break;
		case INTERIOR_NO_START:
			ToolLog_Write(TOOL_LOG_WARNING,
						  "%s: the model has no inside_hangar hardpoint, so it gets no interior light",
						  h->key);
			result = INTERIOR_LIGHT_DARK;
			break;
		case INTERIOR_OUTSIDE: {
			char advice[IMPORT_PATH_CAP + 96];
			box_advice(queue, geometry, advice, sizeof advice);
			ToolLog_Write(TOOL_LOG_WARNING,
						  "%s: the search found no bay above the floor point, so the hangar gets no interior "
						  "light. If it has a bay, %s",
						  h->key, advice);
			result = INTERIOR_LIGHT_DARK;
			break;
		}
		case INTERIOR_FOUND: {
			warn_problems(queue, h->key, &interior, geometry);
			/* Like the game, the bake needs a GPU. */
			AeronEmissiveLightGpu* gpu = bake_gpu(queue);
			if (!gpu) {
				ToolLog_Write(TOOL_LOG_ERROR, "%s: the GPU can't bake the interior light", h->key);
				break;
			}
			result = interior_light_bake_glb(h->bytes, h->size, h->key, &interior, &entry, NULL,
											 queue->effects_dir, ctx->cores, gpu, NULL, false, &out,
											 &out_size, &report);
			break;
		}
	}
	interior_free(&interior);
	const char* above = ToolLog_HeldMessages() ? ", with the messages above" : "";
	/* An old bake would no longer match the model's inputs. */
	bool ok = result == INTERIOR_LIGHT_BAKED ? write_model(ctx, h, out, out_size) : remove_bake(ctx, h);
	if (result == INTERIOR_LIGHT_FAILED)
		ok = false;
	if (ok && hashed)
		ImportReuse_Record(ctx, h->step, inputs, files, result == INTERIOR_LIGHT_BAKED ? 1 : 0, NULL);
	switch (result) {
		case INTERIOR_LIGHT_BAKED:
			if (ok)
				ToolLog_Write(TOOL_LOG_INFO, "%s: interior light baked in %.1f s%s: %s", h->key,
							  (double)(Aeron_NowUs() - start) / 1e6, above, report.summary);
			break;
		case INTERIOR_LIGHT_KEPT:
			ToolLog_Write(TOOL_LOG_INFO,
						  "%s: the model already has probes from another bake, so it keeps them%s", h->key,
						  above);
			break;
		case INTERIOR_LIGHT_DARK:
			if (found == INTERIOR_FOUND)
				ToolLog_Write(TOOL_LOG_INFO,
							  "%s: no lit surface lights the %s, so it gets no interior light%s", h->key,
							  entry.tunnel ? "tunnel" : "bay", above);
			break;
		case INTERIOR_LIGHT_FAILED:
			break;
	}
	if (ok)
		Aeron_AtomicAdd(&queue->baked, 1);
	return ok;
}

static int bake_worker(void* user) {
	HangarQueue* queue = user;
	while (!Import_ShouldStop(queue->ctx)) {
		const int i = Aeron_AtomicAdd(&queue->next, 1);
		if (i >= queue->count)
			break;
		ToolLog_Hold();
		Hangar h = { .key = queue->keys[i] };
		bool ok = false;
		if (!PathFormat(h.path, sizeof h.path, "%s/%s.glb", queue->models_dir, h.key) ||
			!PathFormat(h.rel, sizeof h.rel, "flight/models/%s.glb", h.key) ||
			!PathFormat(h.step, sizeof h.step, "interior-light/%s", h.key)) {
			ToolLog_Write(TOOL_LOG_ERROR, "%s: the path of its model is too long", h.key);
		} else if (!IsFile(h.path)) {
			ToolLog_Write(TOOL_LOG_DETAIL, "%s: the mod has no such model, so it gets no interior light",
						  h.key);
			ok = true;
		} else if (!(h.bytes = (uint8_t*)ReadWholeFile(h.path, &h.size))) {
			ToolLog_Write(TOOL_LOG_ERROR, "%s: %s can't be read", h.key, h.path);
		} else {
			ok = bake_hangar(queue, &h);
		}
		free(h.bytes);
		/* The lock also keeps the two workers from adding to the import's list
		   of failures at once. */
		Aeron_MutexLock(queue->log_lock);
		ToolLog_Release();
		if (!ok && queue->bake)
			Import_Failed(queue->ctx,
						  "The interior light of %s couldn't be baked. To import the mod without baked "
						  "light, set Global Illumination to Off.",
						  h.key);
		else if (!ok)
			Import_Failed(queue->ctx, "The old interior light of %s couldn't be removed.", h.key);
		Aeron_MutexUnlock(queue->log_lock);
		if (queue->bake)
			Import_Advance(queue->ctx, 1, -1);
	}
	return 0;
}

int ImportInteriorLight_TunnelCount(ImportContext* ctx, const ImportModel* models, size_t count,
									bool models_reused) {
	char path[IMPORT_PATH_CAP], step[IMPORT_PATH_CAP], error[512];
	if (!PathFormat(path, sizeof path, "%s/remaster/interior_light.yaml", ctx->options->resources))
		return 0;
	InteriorSettings* settings = interior_settings_load(path, error, sizeof error);
	int tunnels = 0;
	for (size_t i = 0; settings && i < count; ++i) {
		InteriorEntry entry;
		interior_settings_entry(settings, models[i].key, 0, &entry);
		if (entry.tunnel)
			tunnels += !(models_reused && PathFormat(step, sizeof step, "interior-light/%s", models[i].key) &&
						 ImportReuse_Has(ctx, step));
	}
	interior_settings_free(settings);
	return tunnels;
}

void ImportInteriorLight_Run(ImportContext* ctx, bool models_reused) {
	const XwaModImportOptions* options = ctx->options;
	const bool bake = options->bake_interior_light;
	/* Without the bake, only reused models can have a bake to remove. */
	if (!bake && !models_reused)
		return;
	char models_dir[IMPORT_PATH_CAP], effects_dir[IMPORT_PATH_CAP], settings_path[IMPORT_PATH_CAP];
	char opts_dir[IMPORT_PATH_CAP];
	/* Without the folder, no hangar has an OPT file. */
	if (!Import_FindNoCase(options->source, "FlightModels", true, opts_dir, sizeof opts_dir))
		opts_dir[0] = '\0';
	if (!PathFormat(models_dir, sizeof models_dir, "%s/flight/models", options->mod) ||
		!PathFormat(effects_dir, sizeof effects_dir, "%s/flight/effects", options->mod) ||
		!PathFormat(settings_path, sizeof settings_path, "%s/remaster/interior_light.yaml",
					options->resources)) {
		Import_Failed(ctx, "The interior light can't be baked: the mod's path is too long.");
		return;
	}
	/* With the bake off, the settings still give the tunnels' names, because
	 * the tunnels' old bakes must be removed too. */
	char error[512];
	InteriorSettings* settings = interior_settings_load(settings_path, error, sizeof error);
	if (!settings && bake) {
		Import_Failed(ctx, "The interior light can't be baked: %s", error);
		return;
	}
	if (!settings)
		ToolLog_Write(TOOL_LOG_WARNING,
					  "%s. The tunnels that the previous import baked keep their interior light", error);
	char** keys = NULL;
	size_t count = 0;
	AeronMutex *log_lock = NULL, *gpu_lock = NULL;
	if (!list_hangars(ctx, settings, models_dir, &keys, &count))
		goto done;
	if (!(log_lock = Aeron_MutexCreate()) || !(gpu_lock = Aeron_MutexCreate())) {
		Import_Failed(ctx, "The interior light can't be baked: the computer ran out of memory.");
		goto done;
	}
	/* Either worker can open the GPU, and the GPU needs SDL's video
	   subsystem. macOS only starts it on the program's first thread, which
	   this one is in the command-line importer. So it starts here, and not
	   on the worker that opens the GPU. If it can't start, opening the GPU
	   reports it. */
	const bool started_video = bake && !SDL_WasInit(SDL_INIT_VIDEO) && SDL_InitSubSystem(SDL_INIT_VIDEO);
	/* Without the bake, the work is short and isn't a phase of its own. */
	if (bake)
		Aeron_AtomicStore(&ctx->progress->total, (int)count);
	HangarQueue queue = { .ctx = ctx,
						  .models_dir = models_dir,
						  .effects_dir = effects_dir,
						  .opts_dir = opts_dir,
						  .settings_path = settings_path,
						  .settings = settings,
						  .keys = keys,
						  .count = (int)count,
						  .bake = bake,
						  .models_reused = models_reused,
						  .gpu_lock = gpu_lock,
						  .log_lock = log_lock };
	/* One worker runs on this thread, and another on its own. */
	AeronThread* other = bake && count > 1 ? Aeron_ThreadCreate("interior light", bake_worker, &queue) : NULL;
	bake_worker(&queue);
	if (other)
		Aeron_ThreadJoin(other);
	aeron_emissive_light_gpu_close(queue.gpu);
	if (started_video)
		SDL_QuitSubSystem(SDL_INIT_VIDEO);
	if (bake && !Import_ShouldStop(ctx))
		ToolLog_Write(TOOL_LOG_INFO,
					  "Interior light: %d baked, %d downloaded, %d reused from the previous import",
					  Aeron_AtomicLoad(&queue.baked), Aeron_AtomicLoad(&queue.downloaded),
					  Aeron_AtomicLoad(&queue.reused));
done:
	if (gpu_lock)
		Aeron_MutexDestroy(gpu_lock);
	if (log_lock)
		Aeron_MutexDestroy(log_lock);
	FreeList(keys, count);
	interior_settings_free(settings);
}
