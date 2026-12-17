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
 * A bake leaves out the parts that an object profile hides. So a model gets
 * a light for its default profile, and one more for each other profile that
 * the game can show and that hides other parts:
 * - `Default_<n>`, which the game picks for markings n;
 * - `Skirmish`, which it picks in a skirmish;
 * - the profiles that the mod's missions pick for the model.
 * The game hides the same parts in a craft's exterior model as in the craft
 * model, so <name>exterior.glb is baked with the profiles of <name>.glb.
 *
 * Each light has its own step, key and light pack. The step of the default
 * profile is `ship-light/<model>`, and the one of another profile is
 * `ship-light/<model>@<profile>`. When several profiles hide the same parts,
 * the step has the first name of all the model's profiles in alphabetical
 * order, so the name doesn't depend on the missions.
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
#include "light_pack.h"
#include "light_phase.h"
#include "model_conversion.h"
#include "ship_light.h"
#include "xwau_mat.h"

#define STEP_PREFIX "ship-light"

typedef struct ShipBake {
	/* When this is false, the model only loses its old ship light. */
	bool baked;
	/* The model gets a light for each of these profiles. The default one
	   comes first. */
	ShipLightProfile* profiles;
	size_t profile_count;
} ShipBake;

/* Returns whether a model with this name can get the bake. The interior
 * light phase's models are left out separately. */
static bool name_fits(const char* key) {
	return !ModelConversion_GetsEmissiveLight(key) && strncmp(key, "ds", 2) != 0;
}

/* Returns whether the game can show the model `craft` with this profile. */
static bool profile_is_used(const ImportContext* ctx, const char* craft, const char* profile) {
	static const char by_markings[] = "default_";
	const size_t length = sizeof by_markings - 1;
	if (strcmp(profile, "skirmish") == 0)
		return true;
	if (strncmp(profile, by_markings, length) == 0 && profile[length] &&
		strspn(profile + length, "0123456789") == strlen(profile + length))
		return true;
	for (size_t i = 0; i < ctx->used_profiles.count; ++i)
		if (strcmp(ctx->used_profiles.items[i].model, craft) == 0 &&
			strcmp(ctx->used_profiles.items[i].profile, profile) == 0)
			return true;
	return false;
}

static bool same_look(const ShipLightProfile* a, const ShipLightProfile* b) {
	return memcmp(&a->look, &b->look, sizeof a->look) == 0;
}

/* Finds the profiles to bake for the model `key`. Returns false when the
 * model can't be read. */
static bool find_profiles(const ImportContext* ctx, const char* models_dir, const char* key, ShipBake* ship) {
	static const char ending[] = "exterior";
	const size_t ending_length = sizeof ending - 1;
	size_t length = strlen(key);
	char path[IMPORT_PATH_CAP], craft[IMPORT_KEY_CAP];
	size_t size = 0, craft_size = 0;
	char* craft_json = NULL;
	if (!PathFormat(path, sizeof path, "%s/%s.glb", models_dir, key))
		return false;
	char* json = GltfJson_Read(path, &size);
	if (length > ending_length && strcmp(key + length - ending_length, ending) == 0 &&
		PathFormat(path, sizeof path, "%s/%.*s.glb", models_dir, (int)(length - ending_length), key)) {
		if (!IsFile(path)) {
			ToolLog_Write(TOOL_LOG_DETAIL,
						  "%s: the mod doesn't have its craft model, so its ship light is baked with all its "
						  "parts",
						  key);
		} else if (!(craft_json = GltfJson_Read(path, &craft_size))) {
			ToolLog_Write(
				TOOL_LOG_WARNING,
				"%s: the craft model %s can't be read, so the ship light is baked with all the parts", key,
				path);
		} else {
			length -= ending_length;
		}
	}
	snprintf(craft, sizeof craft, "%.*s", (int)length, key);
	ShipLightProfile* all = NULL;
	size_t count = 0, kept = 1;
	const bool ok = json && ship_light_list_profiles(json, size, craft_json, craft_size, &all, &count);
	free(json);
	free(craft_json);
	if (!ok)
		return false;
	for (size_t i = 1; i < count; ++i) {
		bool seen = false, used = false;
		for (size_t k = 0; k < i && !seen; ++k)
			seen = same_look(&all[k], &all[i]);
		for (size_t k = i; k < count && !seen && !used; ++k)
			used = same_look(&all[k], &all[i]) && profile_is_used(ctx, craft, all[k].name);
		if (used)
			all[kept++] = all[i];
	}
	ship->profiles = all;
	ship->profile_count = kept;
	return true;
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

typedef enum LookSource {
	LOOK_MISSING, /* it has to be baked */
	LOOK_REUSED,
	LOOK_DOWNLOADED,
	LOOK_BAKED,
} LookSource;

/* Holds the light of one profile while the model gets its lights. */
typedef struct LookLight {
	const ShipLightLook* look;
	char name[IMPORT_PATH_CAP]; /* for the messages, such as "corvette2@freedom" */
	char step[IMPORT_PATH_CAP];
	uint64_t key[2];
	LookSource source;
	uint8_t* pack; /* NULL when the profile gets no light */
	size_t pack_size;
	ShipLightReport report; /* for LOOK_BAKED */
} LookLight;

/* Writes the components in `look` to `text`, such as "41, 42". */
static void hidden_text(const ShipLightLook* look, char* text, size_t size) {
	size_t length = 0;
	snprintf(text, size, "none");
	for (int c = 0; c < 256 && length < size; ++c)
		if (look->hidden[c / 32] & (1u << (c % 32)))
			length += (size_t)snprintf(text + length, size - length, "%s%d", length ? ", " : "", c);
}

/* Sets the name, the step and the key of each light. */
static bool start_looks(LightPhase* phase, const LightModel* m, const ShipBake* ship,
						const ShipLightSkippedTags* skipped, LookLight* looks) {
	const ImportContext* ctx = LightPhase_Context(phase);
	for (size_t i = 0; i < ship->profile_count; ++i) {
		LookLight* look = &looks[i];
		char hidden[1024];
		const char* at = i ? "@" : "";
		const char* profile = i ? ship->profiles[i].name : "";
		look->look = &ship->profiles[i].look;
		if (!PathFormat(look->name, sizeof look->name, "%s%s%s", m->key, at, profile) ||
			!PathFormat(look->step, sizeof look->step, "%s%s%s", m->step, at, profile) ||
			!ship_light_input_hash(ctx->denoiser_hash, m->bytes, m->size, LightPhase_EffectsDir(phase),
								   look->look, skipped, NULL, look->key)) {
			ToolLog_Write(TOOL_LOG_ERROR, "%s: the key of its ship light can't be computed", m->key);
			return false;
		}
		hidden_text(look->look, hidden, sizeof hidden);
		ToolLog_Write(TOOL_LOG_DETAIL, "%s: ship light key %016llx%016llx, hidden parts: %s", look->name,
					  (unsigned long long)look->key[1], (unsigned long long)look->key[0], hidden);
	}
	return true;
}

/* Gets a light from the previous import, or else from a light pack. */
static void find_light(LightPhase* phase, const LightModel* m, LookLight* look) {
	const LightPackResult previous =
		LightPhase_PreviousPack(phase, m, look->step, look->key, &look->pack, &look->pack_size);
	if (previous != LIGHT_PACK_MISSING) {
		look->source = LOOK_REUSED;
		return;
	}
	look->pack = ImportLightSource_Get(LightPhase_Context(phase), look->name, look->key, &look->pack_size);
	if (!look->pack)
		return;
	LightPack pack;
	char error[512];
	if (!light_pack_read(look->pack, look->pack_size, look->key, &pack, error, sizeof error)) {
		ToolLog_Write(TOOL_LOG_WARNING,
					  "%s: its downloaded light is refused, so it is baked on this computer: %s", look->name,
					  error);
	} else {
		look->source = LOOK_DOWNLOADED;
		if (!(pack.flags & LIGHT_PACK_NO_LIGHT))
			return;
	}
	free(look->pack);
	look->pack = NULL;
}

/* Returns whether the model gets no light at all: the game needs the light
 * of the default profile to use the others. */
static bool no_default_light(const LookLight* looks) {
	return looks[0].source != LOOK_MISSING && !looks[0].pack;
}

/* Bakes the lights that are missing. Returns false after an error. A bake
 * can't be cancelled, so this stops between two of them when the import is
 * cancelled. */
static bool bake_looks(LightPhase* phase, const LightModel* m, const ShipLightSkippedTags* skipped,
					   LookLight* looks, size_t count) {
	ImportContext* ctx = LightPhase_Context(phase);
	ShipLightModel* ship = NULL;
	bool ok = true;
	for (size_t i = 0; i < count && ok && !no_default_light(looks) && !Import_ShouldStop(ctx); ++i) {
		LookLight* look = &looks[i];
		if (look->source != LOOK_MISSING)
			continue;
		/* Like the game, the bake needs a GPU. */
		AeronEmissiveLightGpu* gpu = LightPhase_Gpu(phase);
		if (!gpu) {
			ToolLog_Write(TOOL_LOG_ERROR, "%s: the GPU can't bake the ship light", m->key);
			ok = false;
			break;
		}
		ShipLightResult result = SHIP_LIGHT_FAILED;
		if (!ship)
			ship = ship_light_open(m->bytes, m->size, m->key, skipped, LightPhase_EffectsDir(phase), &result);
		if (ship)
			result = ship_light_bake(ship, look->name, look->look, look->key, NULL,
									 ctx->cores > 0 ? ctx->cores : 1, gpu, NULL, &look->pack,
									 &look->pack_size, &look->report);
		look->source = LOOK_BAKED;
		switch (result) {
			case SHIP_LIGHT_BAKED:
				break;
			case SHIP_LIGHT_NO_SURFACE:
				ToolLog_Write(TOOL_LOG_DETAIL,
							  "%s: no surface of the model can get texels, so it gets no ship light",
							  look->name);
				break;
			case SHIP_LIGHT_KEPT:
				ToolLog_Write(TOOL_LOG_INFO, "%s: the model has the light of another bake, so it keeps it",
							  look->name);
				break;
			case SHIP_LIGHT_TOO_LARGE:
				ToolLog_Write(TOOL_LOG_INFO,
							  "%s: the model is too large for a lightmap, so it gets no ship light",
							  look->name);
				break;
			case SHIP_LIGHT_FAILED:
				ok = false;
				break;
		}
	}
	ship_light_close(ship);
	return ok;
}

/* Puts the lights into the model, unless it already has exactly these ones.
 * Returns false with the reason in `error` when the lights don't fit the
 * model. Sets *failed after another error, which it logs. */
static bool write_looks(LightPhase* phase, LightModel* m, const LookLight* looks, size_t count, bool* failed,
						char* error, size_t error_size) {
	*failed = false;
	if (no_default_light(looks)) {
		*failed = !remove_light(phase, m);
		return true;
	}
	ShipLightPack* packs = calloc(count, sizeof *packs);
	uint64_t (*keys)[2] = calloc(count, sizeof *keys);
	uint32_t pack_count = 0;
	bool reused = true, ok = true;
	for (size_t i = 0; packs && keys && i < count; ++i) {
		reused = reused && looks[i].source == LOOK_REUSED;
		if (!looks[i].pack)
			continue;
		packs[pack_count] = (ShipLightPack) { looks[i].pack, looks[i].pack_size };
		memcpy(keys[pack_count++], looks[i].key, sizeof *keys);
	}
	if (!packs || !keys) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: out of memory", m->key);
		*failed = true;
	} else if (!reused || !ship_light_matches(m->bytes, m->size, keys, pack_count)) {
		uint8_t* out = NULL;
		size_t out_size = 0;
		ok = ship_light_write(m->bytes, m->size, packs, pack_count, &out, &out_size, error, error_size);
		*failed = ok && !LightPhase_WriteModel(phase, m, out, out_size);
	}
	free(packs);
	free(keys);
	return ok;
}

/* Writes the model's line. */
static void log_looks(const LightModel* m, const LookLight* looks, size_t count) {
	const char* above = ToolLog_HeldMessages() ? ", with the messages above" : "";
	int lights = 0, by_source[LOOK_BAKED + 1] = { 0 };
	double seconds = 0.0, mib = 0.0;
	for (size_t i = 0; i < count; ++i) {
		const LookLight* look = &looks[i];
		++by_source[look->source];
		lights += look->pack != NULL;
		if (look->source == LOOK_BAKED)
			seconds += look->report.seconds;
		else if (look->source == LOOK_DOWNLOADED)
			mib += (double)look->pack_size / 1048576.0;
		if (count > 1 && look->source == LOOK_BAKED && look->pack)
			ToolLog_Write(TOOL_LOG_DETAIL, "%s: ship light baked in %.1f s: %s", look->name,
						  look->report.seconds, look->report.summary);
	}
	const ToolLogLevel level = by_source[LOOK_REUSED] == (int)count ? TOOL_LOG_DETAIL : TOOL_LOG_INFO;
	if (no_default_light(looks)) {
		/* bake_looks logs the reason of a bake that gives no light. */
		if (looks[0].source != LOOK_BAKED)
			ToolLog_Write(level, "%s: it gets no ship light (%s)", m->key,
						  looks[0].source == LOOK_REUSED ? "reused from the previous import" : "downloaded");
	} else if (count > 1) {
		char text[256];
		size_t length = 0;
		if (by_source[LOOK_REUSED])
			length += (size_t)snprintf(text, sizeof text, ", %d reused", by_source[LOOK_REUSED]);
		if (by_source[LOOK_DOWNLOADED])
			length += (size_t)snprintf(text + length, sizeof text - length, ", %d downloaded (%.1f MiB)",
									   by_source[LOOK_DOWNLOADED], mib);
		if (by_source[LOOK_BAKED])
			snprintf(text + length, sizeof text - length, ", %d baked in %.1f s", by_source[LOOK_BAKED],
					 seconds);
		ToolLog_Write(level, "%s: %d ship light%s: %s%s", m->key, lights, lights == 1 ? "" : "s", text + 2,
					  above);
	} else if (looks[0].source == LOOK_REUSED) {
		ToolLog_Write(level, "%s: ship light reused from the previous import", m->key);
	} else if (looks[0].source == LOOK_DOWNLOADED) {
		ToolLog_Write(level, "%s: ship light downloaded (%.1f MiB)", m->key, mib);
	} else {
		ToolLog_Write(level, "%s: ship light baked in %.1f s%s: %s", m->key, seconds, above,
					  looks[0].report.summary);
	}
}

/* Drops the lights that weren't baked by this import, so that bake_looks
 * bakes them. Returns whether there were any. */
static bool drop_found_lights(LookLight* looks, size_t count) {
	bool any = false;
	for (size_t i = 0; i < count; ++i) {
		if (looks[i].source == LOOK_BAKED)
			continue;
		free(looks[i].pack);
		looks[i].pack = NULL;
		looks[i].source = LOOK_MISSING;
		any = true;
	}
	return any;
}

/* Gives the model the light of each of its profiles. The materials with one
 * of the `skipped` tags give no light. */
static LightResult give_lights(LightPhase* phase, LightModel* m, const ShipBake* ship,
							   const ShipLightSkippedTags* skipped, LookLight* looks) {
	ImportContext* ctx = LightPhase_Context(phase);
	size_t count = ship->profile_count;
	char error[256];
	bool failed = false;
	if (!start_looks(phase, m, ship, skipped, looks))
		return LIGHT_FAILED;
	for (size_t i = 0; i < count && !no_default_light(looks); ++i)
		find_light(phase, m, &looks[i]);
	if (!bake_looks(phase, m, skipped, looks, count))
		return LIGHT_FAILED;
	if (Import_ShouldStop(ctx))
		return LIGHT_DONE;
	bool written = write_looks(phase, m, looks, count, &failed, error, sizeof error);
	if (!written && drop_found_lights(looks, count)) {
		ToolLog_Write(TOOL_LOG_WARNING,
					  "%s: its reused or downloaded ship light is refused, so it is baked on this computer: "
					  "%s",
					  m->key, error);
		if (!bake_looks(phase, m, skipped, looks, count))
			return LIGHT_FAILED;
		if (Import_ShouldStop(ctx))
			return LIGHT_DONE;
		written = write_looks(phase, m, looks, count, &failed, error, sizeof error);
	}
	if (!written) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: its ship light can't be added: %s", m->key, error);
		return LIGHT_FAILED;
	}
	if (failed)
		return LIGHT_FAILED;
	if (no_default_light(looks))
		count = 1;
	LookSource last = LOOK_REUSED;
	for (size_t i = 0; i < count; ++i) {
		/* A step with no file records a profile that gets no light. */
		const ImportHash inputs = { looks[i].key[0], looks[i].key[1] };
		const char* const files[] = { m->rel };
		ImportReuse_Record(ctx, looks[i].step, inputs, files, looks[i].pack ? 1 : 0, NULL);
		last = looks[i].source > last ? looks[i].source : last;
	}
	log_looks(m, looks, count);
	return last == LOOK_BAKED ? LIGHT_BAKED : last == LOOK_DOWNLOADED ? LIGHT_DOWNLOADED : LIGHT_REUSED;
}

static LightResult light_ship(LightPhase* phase, LightModel* m, void* user) {
	const ShipBake* ship = &((const ShipBake*)user)[m->index];
	if (!ship->baked)
		return remove_light(phase, m) ? LIGHT_DONE : LIGHT_FAILED;
	char** tags = NULL;
	size_t tag_count = 0;
	LightResult result = LIGHT_FAILED;
	LookLight* looks = calloc(ship->profile_count ? ship->profile_count : 1, sizeof *looks);
	if (!ship->profile_count || !looks || !skipped_tags(m, &tags, &tag_count)) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: its profiles or the tags of its materials can't be read", m->key);
	} else {
		const ShipLightSkippedTags skipped = { (const char* const*)tags, (uint32_t)tag_count };
		result = give_lights(phase, m, ship, &skipped, looks);
	}
	for (size_t i = 0; looks && i < ship->profile_count; ++i)
		free(looks[i].pack);
	free(looks);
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
				/* The profiles of an exterior model come from the craft
				   model, which the phase writes into. So they are read before
				   it starts. */
				ships[count].baked = wanted;
				if (wanted && !find_profiles(ctx, models_dir, name, &ships[count]))
					ships[count].profile_count = 0; /* light_ship reports it */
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
	for (size_t i = 0; ships && i < count; ++i)
		free(ships[i].profiles);
	free(ships);
	FreeList(keys, count);
	FreeList(names, name_count);
	FreeList(interiors, interior_count);
}
