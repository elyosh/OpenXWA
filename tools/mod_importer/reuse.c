/*
 * Reuses the files of the previous import of a mod.
 *
 * The slow steps of the import (the models, each cockpit light bake, each
 * sky or overlay, and the flight art) record a hash of their inputs and the
 * files that they made in <mod>/import_hashes.json:
 *
 *   { "version": 1,
 *     "steps": { "<step>": { "hash": "<32 hex digits>",
 *                            "files": { "<path in the mod>": [size, time] },
 *                            "inputs": [["file" or "dir", "<path>"], ...] } } }
 *
 * `time` is the modification time in microseconds. `inputs` is only there
 * for steps that don't know their inputs in advance: it lists the
 * installation files and folders that the step looked up
 * (ImportReuse_TrackInputs).
 *
 * When an import replaces a mod, a step whose inputs have the same hash as
 * in the previous import doesn't run. It reuses the files that it made
 * there, as long as they haven't changed since. Each hash includes a version
 * number of the code that makes the files. Raise that number when the code
 * changes its output.
 *
 * A staged import replaces the mod in XwaModImportOptions.previous, and
 * copies the reused files from it. An import into the mod's own folder
 * first moves the old mod to <mod>/.import/previous, where it stays until
 * the import ends, and moves the reused files from there.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_filesystem.h>

#include "aeron/sync.h"
#include "import_internal.h"
#include "xwau_config.h"

#define XXH_INLINE_ALL
#include "xxhash.h"

#define LIST_NAME "import_hashes.json"
#define LIST_VERSION 1

struct ImportHasher {
	XXH3_state_t* state;
};

typedef struct Previous {
	char folder[IMPORT_PATH_CAP];
	const cJSON* steps;
	cJSON* root;
	bool move; /* move the files instead of copying them, as the folder is deleted at the end */
} Previous;

struct ImportReuse {
	AeronMutex* lock;
	Previous previous[2];
	int previous_count;
	cJSON* steps; /* this import's steps */
	/* While inputs are tracked: "<kind>:<path>" -> [kind, path]. */
	cJSON* tracked;
	bool untracked; /* the step looked up a file outside the installation */
	const char* source;
};

/* ---- Hashes ------------------------------------------------------------- */

ImportHasher* ImportHasher_Create(void) {
	ImportHasher* hasher = calloc(1, sizeof *hasher);
	if (hasher && (!(hasher->state = XXH3_createState()) || XXH3_128bits_reset(hasher->state) != XXH_OK)) {
		XXH3_freeState(hasher->state);
		free(hasher);
		hasher = NULL;
	}
	return hasher;
}

void ImportHasher_Add(ImportHasher* hasher, const void* bytes, size_t size) {
	XXH3_128bits_update(hasher->state, bytes, size);
}

void ImportHasher_AddText(ImportHasher* hasher, const char* text) {
	XXH3_128bits_update(hasher->state, text, strlen(text) + 1);
}

bool ImportHasher_AddFile(ImportHasher* hasher, const char* path) {
	FILE* f = fopen(path, "rb");
	long long size = -1;
	bool ok = !f || (fseek(f, 0, SEEK_END) == 0 && (size = ftell(f)) >= 0 && fseek(f, 0, SEEK_SET) == 0);
	ImportHasher_Add(hasher, &size, sizeof size);
	enum { CHUNK = 1 << 20 };
	char* buffer = f && ok ? malloc(CHUNK) : NULL;
	ok = ok && (!f || buffer);
	size_t n;
	while (buffer && (n = fread(buffer, 1, CHUNK, f)) > 0)
		ImportHasher_Add(hasher, buffer, n);
	free(buffer);
	if (f) {
		ok = ok && !ferror(f);
		fclose(f);
	}
	return ok;
}

ImportHash ImportHasher_Finish(ImportHasher* hasher) {
	const XXH128_hash_t digest = XXH3_128bits_digest(hasher->state);
	XXH3_freeState(hasher->state);
	free(hasher);
	return (ImportHash) { digest.low64, digest.high64 };
}

static void hash_text(ImportHash hash, char out[33]) {
	snprintf(out, 33, "%016llx%016llx", (unsigned long long)hash.high, (unsigned long long)hash.low);
}

/* ---- Tracked inputs ----------------------------------------------------- */

static void lookup_hook(void* user, const char* game, const char* rel, bool dir, bool found) {
	ImportReuse* r = user;
	(void)found;
	char key[IMPORT_PATH_CAP];
	Aeron_MutexLock(r->lock);
	if (strcmp(game, r->source) != 0)
		r->untracked = true;
	else if (PathFormat(key, sizeof key, "%s:%s", dir ? "dir" : "file", rel) &&
			 !cJSON_GetObjectItemCaseSensitive(r->tracked, key)) {
		cJSON* input = cJSON_CreateArray();
		cJSON_AddItemToArray(input, cJSON_CreateString(dir ? "dir" : "file"));
		cJSON_AddItemToArray(input, cJSON_CreateString(rel));
		cJSON_AddItemToObject(r->tracked, key, input);
	}
	Aeron_MutexUnlock(r->lock);
}

void ImportReuse_TrackInputs(ImportContext* ctx) {
	ImportReuse* r = ctx->reuse;
	if (!r)
		return;
	cJSON_Delete(r->tracked);
	r->tracked = cJSON_CreateObject();
	r->untracked = false;
	Xwau_SetLookupHook(lookup_hook, r);
}

cJSON* ImportReuse_StopTracking(ImportContext* ctx) {
	ImportReuse* r = ctx->reuse;
	if (!r)
		return NULL;
	Xwau_SetLookupHook(NULL, NULL);
	cJSON* inputs = cJSON_CreateArray();
	const cJSON* input;
	cJSON_ArrayForEach(input, r->tracked) cJSON_AddItemToArray(inputs, cJSON_Duplicate(input, true));
	cJSON_Delete(r->tracked);
	r->tracked = NULL;
	if (r->untracked) {
		cJSON_Delete(inputs);
		return NULL;
	}
	return inputs;
}

/* Hashes the current state of `inputs`: whether each one exists, the
 * contents of each file, and the names and file contents of each folder.
 * Subfolders aren't hashed, as the steps don't read them. */
static bool hash_inputs(const ImportContext* ctx, const cJSON* inputs, ImportHasher* hasher) {
	const cJSON* input;
	bool ok = cJSON_IsArray(inputs);
	cJSON_ArrayForEach(input, inputs) {
		const char* kind = cJSON_GetStringValue(cJSON_GetArrayItem(input, 0));
		const char* rel = cJSON_GetStringValue(cJSON_GetArrayItem(input, 1));
		if (!ok || !kind || !rel)
			return false;
		const bool dir = strcmp(kind, "dir") == 0;
		char path[IMPORT_PATH_CAP];
		const uint8_t found = dir ? Xwau_FindDir(ctx->options->source, rel, path, sizeof path)
								  : Xwau_FindFile(ctx->options->source, rel, path, sizeof path);
		ImportHasher_AddText(hasher, kind);
		ImportHasher_AddText(hasher, rel);
		ImportHasher_Add(hasher, &found, 1);
		if (!found)
			continue;
		if (!dir) {
			ok = ImportHasher_AddFile(hasher, path);
			continue;
		}
		size_t count = 0;
		char** names = ListDir(path, true, &count);
		for (size_t i = 0; ok && i < count; ++i) {
			char child[IMPORT_PATH_CAP];
			/* Skip the files that the OS adds, such as .DS_Store: they change
			   when the folder is opened in a file browser. */
			if (ImportAuthoring_Ignored(names[i]))
				continue;
			ImportHasher_AddText(hasher, names[i]);
			ok = PathFormat(child, sizeof child, "%s/%s", path, names[i]) &&
				 (!IsFile(child) || ImportHasher_AddFile(hasher, child));
		}
		FreeList(names, count);
	}
	return ok;
}

/* Combines `base` with the hash of the current state of `inputs`. */
static bool tracked_hash(const ImportContext* ctx, ImportHash base, const cJSON* inputs, ImportHash* out) {
	ImportHasher* hasher = ImportHasher_Create();
	if (!hasher)
		return false;
	ImportHasher_Add(hasher, &base, sizeof base);
	const bool ok = hash_inputs(ctx, inputs, hasher);
	const ImportHash hash = ImportHasher_Finish(hasher);
	if (ok)
		*out = hash;
	return ok;
}

/* ---- The lists ---------------------------------------------------------- */

cJSON* ImportReuse_ReadList(const char* folder, const cJSON** steps) {
	char path[IMPORT_PATH_CAP];
	size_t size = 0;
	char* text = PathFormat(path, sizeof path, "%s/" LIST_NAME, folder) ? ReadWholeFile(path, &size) : NULL;
	cJSON* root = text ? cJSON_Parse(text) : NULL;
	free(text);
	const cJSON* version = cJSON_GetObjectItemCaseSensitive(root, "version");
	*steps = cJSON_GetObjectItemCaseSensitive(root, "steps");
	if (!cJSON_IsNumber(version) || version->valueint != LIST_VERSION || !cJSON_IsObject(*steps)) {
		cJSON_Delete(root);
		*steps = NULL;
		return NULL;
	}
	return root;
}

static void add_previous(ImportReuse* r, const char* folder, bool move) {
	const cJSON* steps = NULL;
	cJSON* root = ImportReuse_ReadList(folder, &steps);
	if (!root)
		return;
	Previous* p = &r->previous[r->previous_count++];
	snprintf(p->folder, sizeof p->folder, "%s", folder);
	p->root = root;
	p->steps = steps;
	p->move = move;
}

bool ImportReuse_Open(ImportContext* ctx, const char* kept) {
	ImportReuse* r = calloc(1, sizeof *r);
	if (!r || !(r->lock = Aeron_MutexCreate()) || !(r->steps = cJSON_CreateObject())) {
		if (r && r->lock)
			Aeron_MutexDestroy(r->lock);
		free(r);
		return false;
	}
	r->source = ctx->options->source;
	/* Check the mod kept in the import's own folder first: it is newer than
	   the mod that a staged import replaces. */
	if (kept)
		add_previous(r, kept, true);
	if (ctx->options->previous && ctx->options->previous[0])
		add_previous(r, ctx->options->previous, false);
	ctx->reuse = r;
	return true;
}

void ImportReuse_Close(ImportContext* ctx) {
	ImportReuse* r = ctx->reuse;
	if (!r)
		return;
	if (r->tracked)
		Xwau_SetLookupHook(NULL, NULL);
	for (int i = 0; i < r->previous_count; ++i)
		cJSON_Delete(r->previous[i].root);
	cJSON_Delete(r->steps);
	cJSON_Delete(r->tracked);
	Aeron_MutexDestroy(r->lock);
	free(r);
	ctx->reuse = NULL;
}

bool ImportReuse_Has(ImportContext* ctx, const char* step) {
	const ImportReuse* r = ctx->reuse;
	for (int i = 0; r && i < r->previous_count; ++i)
		if (cJSON_GetObjectItemCaseSensitive(r->previous[i].steps, step))
			return true;
	return false;
}

/* Returns [size, time] for file `path`, or NULL if it isn't a file. */
static cJSON* file_record(const char* path) {
	SDL_PathInfo info;
	if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE)
		return NULL;
	cJSON* record = cJSON_CreateArray();
	cJSON_AddItemToArray(record, cJSON_CreateNumber((double)info.size));
	/* In microseconds, which a double holds exactly. */
	cJSON_AddItemToArray(record, cJSON_CreateNumber((double)(info.modify_time / 1000)));
	return record;
}

bool ImportReuse_FileUnchanged(const char* path, const cJSON* record) {
	cJSON* now = file_record(path);
	const bool same = now && cJSON_Compare(now, record, true);
	cJSON_Delete(now);
	return same;
}

/* Adds `step` to this import's list, with its hash, files and inputs. Takes
 * ownership of `files` and `inputs`. */
static void set_step(ImportReuse* r, const char* step, ImportHash hash, cJSON* files, cJSON* inputs) {
	char text[33];
	hash_text(hash, text);
	cJSON* entry = cJSON_CreateObject();
	cJSON_AddStringToObject(entry, "hash", text);
	cJSON_AddItemToObject(entry, "files", files);
	if (inputs)
		cJSON_AddItemToObject(entry, "inputs", inputs);
	Aeron_MutexLock(r->lock);
	cJSON_DeleteItemFromObjectCaseSensitive(r->steps, step);
	cJSON_AddItemToObject(r->steps, step, entry);
	Aeron_MutexUnlock(r->lock);
}

/* Copies or moves the files of `entry` from the previous import into the
 * mod, and returns their new [size, time] records. */
static cJSON* place_files(const ImportContext* ctx, const Previous* p, const cJSON* entry) {
	cJSON* placed = cJSON_CreateObject();
	const cJSON* file;
	cJSON_ArrayForEach(file, cJSON_GetObjectItemCaseSensitive(entry, "files")) {
		char from[IMPORT_PATH_CAP], to[IMPORT_PATH_CAP];
		bool ok = PathFormat(from, sizeof from, "%s/%s", p->folder, file->string) &&
				  PathFormat(to, sizeof to, "%s/%s", ctx->options->mod, file->string);
		char* slash = ok ? strrchr(to, '/') : NULL;
		if (slash) {
			*slash = '\0';
			ok = MakeDirs(to);
			*slash = '/';
		}
		remove(to);
		cJSON* record =
			ok && (p->move ? Import_Rename(from, to) : Import_CopyFile(from, to)) ? file_record(to) : NULL;
		if (!record) {
			cJSON_Delete(placed);
			return NULL;
		}
		cJSON_AddItemToObject(placed, file->string, record);
	}
	return placed;
}

/* Finds the previous import that made `step` from inputs with hash `hash`
 * and whose files haven't changed since. Sets *entry to the step's record,
 * and *want to its hash, which `tracked` makes different from `hash` (see
 * ImportReuse_Take). Returns NULL when there is none. */
static const Previous* find_step(ImportContext* ctx, const char* step, ImportHash hash, bool tracked,
								 const cJSON** entry, ImportHash* want) {
	const ImportReuse* r = ctx->reuse;
	for (int i = 0; r && i < r->previous_count; ++i) {
		const Previous* p = &r->previous[i];
		*entry = cJSON_GetObjectItemCaseSensitive(p->steps, step);
		const cJSON* inputs = cJSON_GetObjectItemCaseSensitive(*entry, "inputs");
		const char* recorded = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(*entry, "hash"));
		const cJSON* files = cJSON_GetObjectItemCaseSensitive(*entry, "files");
		char text[33];
		*want = hash;
		if (!recorded || !cJSON_IsObject(files) || (tracked && !tracked_hash(ctx, hash, inputs, want)))
			continue;
		hash_text(*want, text);
		if (strcmp(text, recorded) != 0) {
			ToolLog_Write(TOOL_LOG_DETAIL,
						  "%s: its inputs changed since the previous import, so it runs again", step);
			continue;
		}
		bool unchanged = true;
		const cJSON* file;
		cJSON_ArrayForEach(file, files) {
			char path[IMPORT_PATH_CAP];
			unchanged = unchanged && PathFormat(path, sizeof path, "%s/%s", p->folder, file->string) &&
						ImportReuse_FileUnchanged(path, file);
		}
		if (unchanged)
			return p;
		ToolLog_Write(TOOL_LOG_DETAIL, "%s: its files changed since the previous import, so it runs again",
					  step);
	}
	return NULL;
}

bool ImportReuse_Take(ImportContext* ctx, const char* step, ImportHash hash, bool tracked) {
	const cJSON* entry;
	ImportHash want;
	const Previous* p = find_step(ctx, step, hash, tracked, &entry, &want);
	if (!p)
		return false;
	cJSON* placed = place_files(ctx, p, entry);
	if (!placed) {
		ToolLog_Write(TOOL_LOG_DETAIL,
					  "%s: the files of the previous import can't be copied, so it runs again", step);
		return false;
	}
	const cJSON* inputs = cJSON_GetObjectItemCaseSensitive(entry, "inputs");
	set_step(ctx->reuse, step, want, placed, tracked ? cJSON_Duplicate(inputs, true) : NULL);
	return true;
}

bool ImportReuse_Find(ImportContext* ctx, const char* step, ImportHash hash, const char* file, char* path,
					  size_t cap) {
	const cJSON* entry;
	ImportHash want;
	const Previous* p = find_step(ctx, step, hash, false, &entry, &want);
	path[0] = '\0';
	return p && (!cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(entry, "files"), file) ||
				 PathFormat(path, cap, "%s/%s", p->folder, file));
}

void ImportReuse_Record(ImportContext* ctx, const char* step, ImportHash hash, const char* const* files,
						size_t count, cJSON* inputs) {
	ImportReuse* r = ctx->reuse;
	cJSON* records = cJSON_CreateObject();
	bool ok = r && records && (!inputs || tracked_hash(ctx, hash, inputs, &hash));
	for (size_t i = 0; ok && i < count; ++i) {
		char path[IMPORT_PATH_CAP];
		cJSON* record =
			PathFormat(path, sizeof path, "%s/%s", ctx->options->mod, files[i]) ? file_record(path) : NULL;
		ok = record != NULL;
		if (ok)
			cJSON_AddItemToObject(records, files[i], record);
	}
	if (!ok) {
		cJSON_Delete(records);
		cJSON_Delete(inputs);
		return;
	}
	set_step(r, step, hash, records, inputs);
}

bool ImportReuse_KeepSame(ImportContext* ctx, const char* step, ImportHash hash, bool* has_files) {
	ImportReuse* r = ctx->reuse;
	char text[33];
	hash_text(hash, text);
	for (int i = 0; r && i < r->previous_count; ++i) {
		const cJSON* entry = cJSON_GetObjectItemCaseSensitive(r->previous[i].steps, step);
		const char* recorded = cJSON_GetStringValue(cJSON_GetObjectItemCaseSensitive(entry, "hash"));
		if (!recorded)
			continue;
		if (strcmp(text, recorded) != 0) {
			ToolLog_Write(TOOL_LOG_DETAIL,
						  "%s: its inputs changed since the previous import, so it runs again", step);
			continue;
		}
		cJSON* files = cJSON_CreateObject();
		bool ok = files != NULL;
		const cJSON* file;
		cJSON_ArrayForEach(file, cJSON_GetObjectItemCaseSensitive(entry, "files")) {
			char path[IMPORT_PATH_CAP];
			cJSON* record = ok && PathFormat(path, sizeof path, "%s/%s", ctx->options->mod, file->string)
								? file_record(path)
								: NULL;
			ok = record != NULL;
			if (ok)
				cJSON_AddItemToObject(files, file->string, record);
		}
		if (!ok) {
			cJSON_Delete(files);
			return false;
		}
		if (has_files)
			*has_files = cJSON_GetArraySize(files) > 0;
		set_step(r, step, hash, files, NULL);
		return true;
	}
	return false;
}

void ImportReuse_FileChanged(ImportContext* ctx, const char* file) {
	ImportReuse* r = ctx->reuse;
	char path[IMPORT_PATH_CAP];
	if (!r || !PathFormat(path, sizeof path, "%s/%s", ctx->options->mod, file))
		return;
	Aeron_MutexLock(r->lock);
	cJSON* entry = r->steps->child;
	while (entry) {
		cJSON* next = entry->next;
		cJSON* files = cJSON_GetObjectItemCaseSensitive(entry, "files");
		if (cJSON_GetObjectItemCaseSensitive(files, file)) {
			cJSON* record = file_record(path);
			/* Without the file, the step can't be reused. */
			if (!record || !cJSON_ReplaceItemInObjectCaseSensitive(files, file, record)) {
				cJSON_Delete(record);
				cJSON_DeleteItemFromObjectCaseSensitive(r->steps, entry->string);
			}
		}
		entry = next;
	}
	Aeron_MutexUnlock(r->lock);
}

bool ImportReuse_Save(ImportContext* ctx) {
	ImportReuse* r = ctx->reuse;
	char path[IMPORT_PATH_CAP];
	if (!r || !PathFormat(path, sizeof path, "%s/" LIST_NAME, ctx->options->mod))
		return false;
	cJSON* root = cJSON_CreateObject();
	cJSON_AddNumberToObject(root, "version", LIST_VERSION);
	cJSON_AddItemReferenceToObject(root, "steps", r->steps);
	char* text = cJSON_Print(root);
	cJSON_Delete(root);
	const bool ok = text && WriteWholeFile(path, text, strlen(text));
	free(text);
	return ok;
}

/* ---- The files that a step makes ---------------------------------------- */

/* Adds the files under `path` to `files`, keyed by their path in the mod
 * (`rel` is the path of `path`). Skips the import's own files: .import and
 * import.log. */
static void list_files(cJSON* files, const char* path, const char* rel) {
	size_t count = 0;
	char** names = ListDir(path, false, &count);
	for (size_t i = 0; i < count; ++i) {
		char child[IMPORT_PATH_CAP], child_rel[IMPORT_PATH_CAP];
		if (ImportAuthoring_Ignored(names[i]) ||
			(!rel[0] && (strcmp(names[i], ".import") == 0 || strcmp(names[i], "import.log") == 0)) ||
			!PathFormat(child, sizeof child, "%s/%s", path, names[i]) ||
			!PathFormat(child_rel, sizeof child_rel, "%s%s%s", rel, rel[0] ? "/" : "", names[i]))
			continue;
		cJSON* record = file_record(child);
		if (record)
			cJSON_AddItemToObject(files, child_rel, record);
		else if (IsDir(child))
			list_files(files, child, child_rel);
	}
	FreeList(names, count);
}

cJSON* ImportReuse_ListMod(ImportContext* ctx) {
	cJSON* files = cJSON_CreateObject();
	if (files)
		list_files(files, ctx->options->mod, "");
	return files;
}

bool ImportReuse_NewFiles(ImportContext* ctx, const cJSON* before, char*** names, size_t* count) {
	*names = NULL;
	*count = 0;
	cJSON* after = ImportReuse_ListMod(ctx);
	bool ok = after != NULL;
	const cJSON* file;
	cJSON_ArrayForEach(file, after) {
		const cJSON* old = cJSON_GetObjectItemCaseSensitive(before, file->string);
		if (!ok || (old && cJSON_Compare(old, file, true)))
			continue;
		/* The step changed a file that an earlier step made. Reusing the
		   step would put back the previous import's version of that file
		   over the earlier step's new one. */
		if (old) {
			ToolLog_Write(TOOL_LOG_DETAIL, "%s changed during the step, so the step can't be reused",
						  file->string);
			ok = false;
			continue;
		}
		ok = ArrayGrow((void**)names, *count, sizeof **names) && ((*names)[*count] = StrDup(file->string));
		*count += ok;
	}
	cJSON_Delete(after);
	if (!ok) {
		FreeList(*names, *count);
		*names = NULL;
		*count = 0;
	}
	return ok;
}
