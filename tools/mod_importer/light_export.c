/*
 * This file exports the light packs of a mod that an import made, to
 * publish them (light_pack.h). An import that finds a pack with the key of
 * a light bake adds the pack's light to the model and doesn't bake it.
 *
 * The export runs no import and no bake. <mod>/import_hashes.json has the
 * key of each light bake, as the hash of its step, and the model file that
 * the bake wrote. The steps are `light/<model>` for the emissive light of
 * the cockpits, `interior-light/<model>` for the interior light of the
 * hangars and the tunnels, and `ship-light/<model>` for the ship light. A
 * ship can also have lights for other object profiles and skins, with the
 * steps `ship-light/<model>@<profile>` and
 * `ship-light/<model>@<profile>+<skin>`. The export takes the light out of
 * that file and writes it as <folder>/<key>.aelp. A step with no file is a
 * bake that found no light, and its pack only says that.
 *
 * It also writes the mod's list file, with one line per pack: its key, its
 * bake, its model (with the end of the step's name) and its size in
 * bytes. The importer never reads that file. It tells the person who
 * publishes the packs which file is which model, and which files each mod
 * needs.
 *
 * The list's name is the mod folder's name, then the version numbers that
 * the keys contain:
 *   <mod folder>-models-<conversion>.<cook>.<effect library>.<XWAU
 *   library>-light-<emissive bake>.<light block>.<interior bake>.<ship
 *   bake>.txt
 * A build that changes one of them computes other keys, and so writes
 * another list beside the old one.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_filesystem.h>

#include "aeron/asset/flight_emissive_light.h"
#include "baked_light.h"
#include "cook_model.h"
#include "effect_library.h"
#include "emissive_light.h"
#include "import_internal.h"
#include "interior_light.h"
#include "light_pack.h"
#include "model_conversion.h"
#include "ship_light.h"
#include "tool_log.h"
#include "xwau_library.h"

/* The light bakes: the start of their steps' names, and their name in the
 * list file and the messages. */
typedef struct Bake {
	const char* step_prefix;
	const char* name;
} Bake;

static const Bake kBakes[] = {
	{ "light/", "emissive" },
	{ "interior-light/", "interior" },
	{ "ship-light/", "ship" },
};

typedef struct ListLine {
	const char* model;
	const char* bake;
	char key[33];
	uint64_t size;
} ListLine;

/* Reads a step's hash as a key. The hash is 32 hex digits, with the high
 * half first. */
static bool read_key(const char* text, uint64_t key[2]) {
	if (strlen(text) != 32 || strspn(text, "0123456789abcdef") != 32)
		return false;
	char high[17] = { 0 };
	memcpy(high, text, 16);
	key[1] = strtoull(high, NULL, 16);
	key[0] = strtoull(text + 16, NULL, 16);
	return true;
}

/* Makes the pack of one step of `bake`. Returns false with the reason in
 * `error`. */
static bool make_pack(const Bake* bake, const char* mod, const cJSON* step, const uint64_t key[2],
					  uint8_t** pack, size_t* pack_size, char* error, size_t error_size) {
	const cJSON* files = cJSON_GetObjectItemCaseSensitive(step, "files");
	const cJSON* file = files ? files->child : NULL;
	*pack = NULL;
	*pack_size = 0;
	if (!file) {
		if (!light_pack_write(key, LIGHT_PACK_NO_LIGHT, NULL, 0, pack, pack_size)) {
			snprintf(error, error_size, "the computer ran out of memory");
			return false;
		}
		return true;
	}
	char path[IMPORT_PATH_CAP];
	if (file->next || !PathFormat(path, sizeof path, "%s/%s", mod, file->string)) {
		snprintf(error, error_size, "its step doesn't name one model file");
		return false;
	}
	/* The key is only right for the file that the bake wrote. */
	if (!ImportReuse_FileUnchanged(path, file)) {
		snprintf(error, error_size, "%s changed since the import, or is missing. Import the mod again",
				 file->string);
		return false;
	}
	size_t size = 0;
	char* bytes = ReadWholeFile(path, &size);
	if (!bytes) {
		snprintf(error, error_size, "%s can't be read", file->string);
		return false;
	}
	bool ok = aeron_gltf_cook_baked_light_extract((const uint8_t*)bytes, size, key, pack, pack_size, error,
												  error_size);
	free(bytes);
	/* The step has a file, so the bake wrote its light into it. A pack
	 * without light would make other machines skip the bake. */
	LightPack read;
	ok = ok && light_pack_read(*pack, *pack_size, key, &read, error, error_size);
	if (ok && (read.flags & LIGHT_PACK_NO_LIGHT)) {
		snprintf(error, error_size, "%s has no %s light", file->string, bake->name);
		ok = false;
	}
	if (!ok) {
		free(*pack);
		*pack = NULL;
		*pack_size = 0;
	}
	return ok;
}

static int compare_lines(const void* a, const void* b) {
	const ListLine* x = a;
	const ListLine* y = b;
	const int order = strcmp(x->model, y->model);
	return order ? order : strcmp(x->bake, y->bake);
}

/* Writes the list file of the mod in folder `mod`. */
static bool write_list(const char* mod, const char* folder, ListLine* lines, size_t count) {
	/* Find the mod folder's name in `mod`, which may end with slashes. */
	size_t end = strlen(mod);
	while (end > 0 && (mod[end - 1] == '/' || mod[end - 1] == '\\'))
		--end;
	size_t start = end;
	while (start > 0 && mod[start - 1] != '/' && mod[start - 1] != '\\')
		--start;
	/* Name the list after the version numbers that the keys contain. The
	   first four are in a model's source hash (hash_shared_inputs in
	   models.c), and the last four are in the three bakes' keys. If you add
	   a version number to a key, add it here too. */
	char path[IMPORT_PATH_CAP];
	if (end == start ||
		!PathFormat(path, sizeof path, "%s/%.*s-models-%u.%u.%u.%u-light-%u.%u.%u.%u.txt", folder,
					(int)(end - start), mod + start, (unsigned)MODEL_CONVERSION_VERSION,
					(unsigned)GLTF_COOK_VERSION, (unsigned)EFFECT_LIBRARY_BAKE_VERSION,
					(unsigned)XWAU_LIBRARY_VERSION, (unsigned)EMISSIVE_LIGHT_BAKE_VERSION,
					(unsigned)AERON_FLIGHT_EMISSIVE_LIGHT_VERSION, (unsigned)INTERIOR_LIGHT_BAKE_VERSION,
					(unsigned)SHIP_LIGHT_BAKE_VERSION))
		return false;
	qsort(lines, count, sizeof *lines, compare_lines);
	size_t cap = 1;
	for (size_t i = 0; i < count; ++i)
		cap += strlen(lines[i].model) + 80;
	char* text = malloc(cap);
	if (!text)
		return false;
	size_t length = 0;
	for (size_t i = 0; i < count; ++i)
		length += (size_t)snprintf(text + length, cap - length, "%s %s %s %llu\n", lines[i].key,
								   lines[i].bake, lines[i].model, (unsigned long long)lines[i].size);
	const bool ok = aeron_gltf_cook_replace_file(path, (const uint8_t*)text, length);
	free(text);
	if (ok)
		ToolLog_Write(TOOL_LOG_INFO, "The list of the mod's %zu packs is in %s", count, path);
	return ok;
}

bool XwaModImport_ExportLight(const char* mod, const char* folder, const char* const* only,
							  size_t only_count) {
	const cJSON* steps = NULL;
	cJSON* root = ImportReuse_ReadList(mod, &steps);
	if (!root) {
		ToolLog_Write(TOOL_LOG_ERROR,
					  "%s has no import_hashes.json that this version reads. Import the mod first.", mod);
		return false;
	}
	ListLine* lines = calloc((size_t)cJSON_GetArraySize(steps) + 1, sizeof *lines);
	if (!lines || !MakeDirs(folder)) {
		ToolLog_Write(TOOL_LOG_ERROR, "The folder %s can't be created.", folder);
		free(lines);
		cJSON_Delete(root);
		return false;
	}
	size_t count = 0, written = 0, refused = 0;
	uint64_t written_bytes = 0;
	const cJSON* step;
	cJSON_ArrayForEach(step, steps) {
		const Bake* bake = NULL;
		for (size_t i = 0; i < sizeof kBakes / sizeof *kBakes && !bake; ++i)
			if (strncmp(step->string, kBakes[i].step_prefix, strlen(kBakes[i].step_prefix)) == 0)
				bake = &kBakes[i];
		if (!bake)
			continue;
		const char* model = step->string + strlen(bake->step_prefix);
		/* Asking for a model also gives the light of its other profiles. */
		const size_t length = strcspn(model, "@");
		bool wanted = only_count == 0;
		for (size_t i = 0; i < only_count && !wanted; ++i)
			wanted = strlen(only[i]) == length && strncmp(only[i], model, length) == 0;
		if (!wanted)
			continue;
		const cJSON* hash = cJSON_GetObjectItemCaseSensitive(step, "hash");
		uint64_t key[2];
		char path[IMPORT_PATH_CAP], error[512];
		if (!cJSON_IsString(hash) || !read_key(hash->valuestring, key) ||
			!PathFormat(path, sizeof path, "%s/%s" LIGHT_PACK_EXTENSION, folder, hash->valuestring)) {
			ToolLog_Write(TOOL_LOG_ERROR, "%s: its step has no valid hash", model);
			++refused;
			continue;
		}
		ListLine* line = &lines[count];
		line->model = model;
		line->bake = bake->name;
		snprintf(line->key, sizeof line->key, "%s", hash->valuestring);
		SDL_PathInfo info;
		if (SDL_GetPathInfo(path, &info) && info.type == SDL_PATHTYPE_FILE) {
			/* A published pack never changes, so the one that is there
			 * stays. */
			line->size = info.size;
			++count;
			continue;
		}
		uint8_t* pack = NULL;
		size_t pack_size = 0;
		if (!make_pack(bake, mod, step, key, &pack, &pack_size, error, sizeof error)) {
			ToolLog_Write(TOOL_LOG_ERROR, "%s: no %s light pack was written: %s.", model, bake->name, error);
			++refused;
			continue;
		}
		if (!aeron_gltf_cook_replace_file(path, pack, pack_size)) {
			free(pack);
			++refused;
			continue;
		}
		free(pack);
		ToolLog_Write(TOOL_LOG_DETAIL, "%s: %s light, %s" LIGHT_PACK_EXTENSION ", %.1f MiB", model,
					  bake->name, line->key, pack_size / 1048576.0);
		line->size = pack_size;
		written_bytes += pack_size;
		++written;
		++count;
	}
	ToolLog_Write(TOOL_LOG_INFO, "Wrote %zu light packs (%.1f MiB) to %s. %zu were already there.", written,
				  written_bytes / 1048576.0, folder, count - written);
	bool ok = refused == 0;
	/* The list names every pack of the mod, so a partial export writes
	 * none. */
	if (!ok)
		ToolLog_Write(TOOL_LOG_ERROR, "%zu pack%s couldn't be written, so the mod's list wasn't written.",
					  refused, refused == 1 ? "" : "s");
	else if (only_count)
		ToolLog_Write(TOOL_LOG_INFO, "The mod's list isn't written for an export of some models only.");
	else if (!write_list(mod, folder, lines, count))
		ok = false;
	free(lines);
	cJSON_Delete(root);
	return ok;
}
