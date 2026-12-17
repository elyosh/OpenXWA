/*
 * Bakes the ship light: the light that a ship's lit surfaces, such as its
 * windows, cast on its hull, and how much of the sky each point of the hull
 * sees. The bake writes both into a lightmap of the model
 * (aeron/tools/gltf_cook/ship_light.h).
 *
 * The models that get the bake are the mod's flight models, except:
 * - the cockpits and the gunner seats, which have the cockpit light;
 * - the hangars and the tunnels of the interior light phase;
 * - the models of the Death Star's interior, whose names start with "ds".
 *   They are closed rooms and tubes, and parts of them. Inside a closed
 *   room no point sees the sky, so the sky occlusion would remove the
 *   room's ambient light.
 *
 * The materials with a tag give no light, because the game can hide them in
 * flight, as it hides an engine glow at low throttle. The illumination tag
 * is the one tag that doesn't hide its materials, so they do give light.
 *
 * The game hides the same parts in a craft's exterior model as in the craft
 * model, so <name>exterior.glb is baked with the default profile of
 * <name>.glb.
 *
 * Like the interior light, the bake writes into the models that the models
 * step made, and a model's step is reused when its key is the same. A
 * model that can't reuse the previous import's bake gets its light from a
 * light pack when there is one for its key (light_source.c), and is baked
 * otherwise. A model that doesn't get the bake loses the ship light that
 * came with reused models.
 *
 * A model that is too large for a lightmap gets no ship light. This isn't a
 * failure of the import.
 *
 * light_phase.c runs the bakes, two models at a time.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cook_model.h"
#include "gltf_json.h"
#include "import_internal.h"
#include "light_phase.h"
#include "model_conversion.h"
#include "ship_light.h"
#include "xwau_mat.h"

#define STEP_PREFIX "ship-light"

typedef struct ShipBake {
	/* When this is false, the model only loses its old ship light. */
	bool baked;
	/* This is set for an exterior model whose craft model is in the mod. */
	bool has_look;
	ShipLightLook look;
} ShipBake;

/* Returns whether a model with this name can get the bake. The interior
 * light phase's models are left out separately. */
static bool name_fits(const char* key) {
	return !ModelConversion_GetsEmissiveLight(key) && strncmp(key, "ds", 2) != 0;
}

/* Sets the look of an exterior model from its craft model. When the mod
 * doesn't have the craft model, the exterior is baked with all its parts. */
static void find_craft_look(const char* models_dir, const char* key, ShipBake* ship) {
	static const char ending[] = "exterior";
	const size_t length = strlen(key);
	const size_t ending_length = sizeof ending - 1;
	char path[IMPORT_PATH_CAP];
	if (length <= ending_length || strcmp(key + length - ending_length, ending) != 0 ||
		!PathFormat(path, sizeof path, "%s/%.*s.glb", models_dir, (int)(length - ending_length), key))
		return;
	if (!IsFile(path)) {
		ToolLog_Write(
			TOOL_LOG_DETAIL,
			"%s: the mod doesn't have its craft model, so its ship light is baked with all its parts", key);
		return;
	}
	size_t size = 0;
	char* json = GltfJson_Read(path, &size);
	ship->has_look = json && ship_light_profile_look(json, size, "Default", &ship->look);
	if (!ship->has_look)
		ToolLog_Write(TOOL_LOG_WARNING,
					  "%s: the craft model %s can't be read, so the ship light is baked with all the parts",
					  key, path);
	free(json);
}

/* Removes an old ship light from the model: one that came with the models
 * that the models step reused. */
static bool remove_light(LightPhase* phase, LightModel* m) {
	uint8_t* out = NULL;
	size_t out_size = 0;
	bool removed = false;
	char error[256];
	if (!aeron_gltf_cook_remove_ship_light(m->bytes, m->size, &out, &out_size, &removed, error,
										   sizeof error)) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: its old ship light can't be removed: %s", m->key, error);
		return false;
	}
	if (!removed) {
		free(out);
		return true;
	}
	ToolLog_Write(TOOL_LOG_DETAIL, "%s: removed the ship light of the previous import", m->key);
	return LightPhase_WriteModel(phase, m, out, out_size);
}

/* Removes the model's old ship light when its pack says that it gets no
 * light, as after a bake that gave none. */
static bool pack_no_light(LightPhase* phase, LightModel* m, void* user) {
	(void)user;
	return remove_light(phase, m);
}

/* Lists the tags of the model's materials, without the illumination tag.
 * Returns false when the model's JSON can't be read or memory runs out. */
static bool skipped_tags(const LightModel* m, char*** tags, size_t* count) {
	*tags = NULL;
	*count = 0;
	size_t size = 0;
	char* json = GltfJson_Read(m->path, &size);
	cJSON* document = json ? cJSON_ParseWithLength(json, size) : NULL;
	free(json);
	bool ok = document != NULL;
	const cJSON* material;
	cJSON_ArrayForEach(material, cJSON_GetObjectItemCaseSensitive(document, "materials")) {
		const cJSON* own = cJSON_GetObjectItemCaseSensitive(
			cJSON_GetObjectItemCaseSensitive(material, "extensions"), "AERON_flight_model");
		const cJSON* name;
		cJSON_ArrayForEach(name, cJSON_GetObjectItemCaseSensitive(own, "tags")) {
			if (!ok || !cJSON_IsString(name) || strcmp(name->valuestring, XWAU_ILLUMINATION_TAG) == 0)
				continue;
			bool listed = false;
			for (size_t i = 0; i < *count && !listed; ++i)
				listed = strcmp((*tags)[i], name->valuestring) == 0;
			if (listed)
				continue;
			ok = ArrayGrow((void**)tags, *count, sizeof **tags) &&
				 ((*tags)[*count] = StrDup(name->valuestring));
			*count += ok;
		}
	}
	cJSON_Delete(document);
	return ok;
}

/* Gives the model its ship light. It comes from the previous import, or else
 * from a light pack, or else from a bake. `look` has the parts to hide, and is
 * NULL for the model's own default profile. The materials with one of the
 * `skipped` tags give no light. */
static LightResult give_light(LightPhase* phase, LightModel* m, const ShipLightLook* look,
							  const ShipLightSkippedTags* skipped) {
	ImportContext* ctx = LightPhase_Context(phase);
	const char* effects_dir = LightPhase_EffectsDir(phase);
	uint64_t hash[2];
	if (!ship_light_input_hash(ctx->denoiser_hash, m->bytes, m->size, effects_dir, look, skipped, NULL,
							   hash)) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: the key of its ship light can't be computed", m->key);
		return LIGHT_FAILED;
	}
	const ImportHash inputs = { hash[0], hash[1] };
	ToolLog_Write(TOOL_LOG_DETAIL, "%s: ship light key %016llx%016llx", m->key, (unsigned long long)hash[1],
				  (unsigned long long)hash[0]);
	if (LightPhase_Reuse(phase, m, hash)) {
		ToolLog_Write(TOOL_LOG_DETAIL, "%s: ship light reused from the previous import", m->key);
		return LIGHT_REUSED;
	}
	static const LightPackUse pack_use = { .no_light = pack_no_light,
										   .no_light_text = "it gets no ship light" };
	if (LightPhase_UsePack(phase, m, hash, &pack_use))
		return LIGHT_DOWNLOADED;
	/* A cancel during the download leaves the model without a pack. It
	   must not start a bake, which can't be cancelled. */
	if (Import_ShouldStop(ctx))
		return LIGHT_DONE;
	/* Like the game, the bake needs a GPU. */
	AeronEmissiveLightGpu* gpu = LightPhase_Gpu(phase);
	if (!gpu) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: the GPU can't bake the ship light", m->key);
		return LIGHT_FAILED;
	}
	uint8_t *pack = NULL, *out = NULL;
	size_t pack_size = 0, out_size = 0;
	ShipLightReport report;
	ShipLightResult result;
	ShipLightModel* ship = ship_light_open(m->bytes, m->size, m->key, skipped, effects_dir, &result);
	if (ship)
		result = ship_light_bake(ship, m->key, look, hash, NULL, ctx->cores > 0 ? ctx->cores : 1, gpu, NULL,
								 &pack, &pack_size, &report);
	ship_light_close(ship);
	const char* above = ToolLog_HeldMessages() ? ", with the messages above" : "";
	bool ok = result != SHIP_LIGHT_FAILED;
	if (result == SHIP_LIGHT_BAKED) {
		char error[256];
		ok = ship_light_write(m->bytes, m->size, &(ShipLightPack) { pack, pack_size }, 1, &out, &out_size,
							  error, sizeof error);
		if (!ok)
			ToolLog_Write(TOOL_LOG_ERROR, "%s: its ship light can't be added: %s", m->key, error);
		ok = ok && LightPhase_WriteModel(phase, m, out, out_size);
	} else if (result == SHIP_LIGHT_NO_SURFACE || result == SHIP_LIGHT_TOO_LARGE) {
		ok = remove_light(phase, m);
	}
	free(pack);
	/* A step with no file records a model that gets no ship light. */
	const char* const files[] = { m->rel };
	if (ok)
		ImportReuse_Record(ctx, m->step, inputs, files, result == SHIP_LIGHT_BAKED ? 1 : 0, NULL);
	if (!ok)
		return LIGHT_FAILED;
	switch (result) {
		case SHIP_LIGHT_BAKED:
			ToolLog_Write(TOOL_LOG_INFO, "%s: ship light baked in %.1f s%s: %s", m->key, report.seconds,
						  above, report.summary);
			break;
		case SHIP_LIGHT_NO_SURFACE:
			ToolLog_Write(TOOL_LOG_DETAIL,
						  "%s: no surface of the model can get texels, so it gets no ship light%s", m->key,
						  above);
			break;
		case SHIP_LIGHT_KEPT:
			ToolLog_Write(TOOL_LOG_INFO, "%s: the model has the light of another bake, so it keeps it%s",
						  m->key, above);
			break;
		case SHIP_LIGHT_TOO_LARGE:
			ToolLog_Write(TOOL_LOG_INFO,
						  "%s: the model is too large for a lightmap, so it gets no ship light%s", m->key,
						  above);
			break;
		case SHIP_LIGHT_FAILED:
			break;
	}
	return LIGHT_BAKED;
}

static LightResult light_ship(LightPhase* phase, LightModel* m, void* user) {
	const ShipBake* ship = &((const ShipBake*)user)[m->index];
	if (!ship->baked)
		return remove_light(phase, m) ? LIGHT_DONE : LIGHT_FAILED;
	char** tags = NULL;
	size_t tag_count = 0;
	LightResult result = LIGHT_FAILED;
	if (skipped_tags(m, &tags, &tag_count)) {
		const ShipLightSkippedTags skipped = { (const char* const*)tags, (uint32_t)tag_count };
		result = give_light(phase, m, ship->has_look ? &ship->look : NULL, &skipped);
	} else {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: the tags of its materials can't be read", m->key);
	}
	FreeList(tags, tag_count);
	return result;
}

int ImportShipLight_Count(ImportContext* ctx, const ImportModel* models, size_t count, bool models_reused) {
	char step[IMPORT_PATH_CAP];
	int ships = 0;
	for (size_t i = 0; i < count; ++i) {
		const char* key = models[i].key;
		if (!name_fits(key) || ImportInteriorLight_NameIsHangar(key))
			continue;
		/* The previous import ran this phase on the reused models, so its
		   steps are probably all reused. */
		if (models_reused && PathFormat(step, sizeof step, STEP_PREFIX "/%s", key) &&
			ImportReuse_Has(ctx, step))
			return 0;
		++ships;
	}
	return ships;
}

void ImportShipLight_Run(ImportContext* ctx, bool models_reused) {
	const bool bake = ctx->options->bake_ship_light;
	/* Without the bake, only reused models can have a ship light to
	   remove. */
	if (!bake && !models_reused)
		return;
	char models_dir[IMPORT_PATH_CAP];
	if (!PathFormat(models_dir, sizeof models_dir, "%s/flight/models", ctx->options->mod)) {
		Import_Failed(ctx, "The ship light can't be baked: the mod's path is too long.");
		return;
	}
	char** interiors = NULL;
	size_t interior_count = 0;
	if (bake && !ImportInteriorLight_ListModels(ctx, "ship light", &interiors, &interior_count))
		return;
	size_t name_count = 0, count = 0;
	char** names = ListDir(models_dir, true, &name_count);
	char** keys = NULL;
	ShipBake* ships = calloc(name_count ? name_count : 1, sizeof *ships);
	bool ok = ships != NULL;
	for (size_t i = 0; ok && i < name_count; ++i) {
		char* name = names[i];
		const size_t length = strlen(name);
		char path[IMPORT_PATH_CAP];
		if (length <= 4 || strcmp(name + length - 4, ".glb") != 0 ||
			!PathFormat(path, sizeof path, "%s/%s", models_dir, name))
			continue;
		name[length - 4] = '\0';
		bool wanted = bake && name_fits(name) &&
					  !bsearch(&name, interiors, interior_count, sizeof *interiors, CompareStrings);
		/* A model that doesn't get the bake only matters when it has an old
		   ship light, which only reused models can have. */
		bool old_light = false;
		if (!wanted && models_reused) {
			size_t size = 0;
			char* json = GltfJson_Read(path, &size);
			old_light = json && ship_light_json_has_light(json, size);
			free(json);
		}
		if (wanted || old_light) {
			ok = ArrayGrow((void**)&keys, count, sizeof *keys) && (keys[count] = StrDup(name));
			if (ok) {
				/* The phase writes into the craft models, so they are read
				   before it starts. */
				ships[count].baked = wanted;
				if (wanted)
					find_craft_look(models_dir, name, &ships[count]);
				++count;
			}
		}
	}
	if (!ok) {
		Import_Failed(ctx, "The ship light can't be baked: the computer ran out of memory.");
	} else {
		/* Without the bake, the work is short and isn't a phase of its own. */
		const LightPhaseDesc desc = { .light = "ship light",
									  .title = "Ship light",
									  .step_prefix = STEP_PREFIX,
									  .bake = bake,
									  .models_reused = models_reused,
									  .light_model = light_ship,
									  .user = ships };
		LightPhase_Run(ctx, &desc, (const char* const*)keys, count);
	}
	free(ships);
	FreeList(keys, count);
	FreeList(names, name_count);
	FreeList(interiors, interior_count);
}
