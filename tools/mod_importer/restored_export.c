/*
 * This file adds the texture corrections of an imported mod to the set that we
 * publish (restored_set.h). It copies them from <mod>/restored_textures.bin, so
 * it doesn't need the GPU.
 *
 * The set keeps the corrections that it already has, so it can collect those of
 * several mods and versions. We can replace the files on the server
 * at any time, because an import finds each texture by its hash.
 *
 * The export writes the index last, and we must upload it last too. Otherwise
 * the index could list a texture that the files don't have yet.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cook_model.h"
#include "import_internal.h"
#include "restored_file.h"
#include "restored_set.h"
#include "texture_restore.h"
#include "tool_log.h"

typedef struct Export {
	uint8_t header[RESTORED_HEADER_SIZE];
	RestoredTable* mod;
	char folder[IMPORT_PATH_CAP];
	RestoredHash* hashes; /* lists all the textures of the set, for the index */
	size_t hash_count, hash_capacity;
	size_t added_textures;
	uint64_t added_bytes;
	char changed[RESTORED_SET_FILES * 9 + 1];
	bool index_changed;
} Export;

static bool add_hash(Export* e, RestoredHash hash) {
	if (e->hash_count == e->hash_capacity) {
		const size_t capacity = e->hash_capacity * 2 + 4096;
		RestoredHash* hashes = realloc(e->hashes, capacity * sizeof *hashes);
		if (!hashes)
			return false;
		e->hashes = hashes;
		e->hash_capacity = capacity;
	}
	e->hashes[e->hash_count++] = hash;
	return true;
}

static int compare_offsets(const void* a, const void* b) {
	const RestoredEntry* x = *(const RestoredEntry* const*)a;
	const RestoredEntry* y = *(const RestoredEntry* const*)b;
	return x->offset < y->offset ? -1 : x->offset > y->offset;
}

/* Lists in `out` the mod's textures that belong in file number `file` and
 * aren't in it yet. `table` lists the textures of this file, or is NULL when
 * the set doesn't have the file yet. Returns the number of textures. */
static size_t list_new(const Export* e, int file, const RestoredTable* table, const RestoredEntry** out) {
	size_t count = 0;
	for (size_t i = 0; i < e->mod->capacity; ++i) {
		const RestoredEntry* entry = &e->mod->slots[i];
		if (entry->used && RestoredSet_FileOf(entry->record.hash) == file &&
			!(table && RestoredTable_Find(table, entry->record.hash)))
			out[count++] = entry;
	}
	qsort(out, count, sizeof *out, compare_offsets);
	return count;
}

/* Returns whether a file in memory has no damage. */
static bool intact(const RestoredTable* table, size_t file_size) {
	bool ok = table->end == file_size;
	for (size_t i = 0; ok && i < table->capacity; ++i) {
		const RestoredEntry* entry = &table->slots[i];
		ok = !entry->used ||
			 RestoredFile_Check(table->bytes + entry->offset, entry->record.size) == entry->record.data_check;
	}
	return ok;
}

/* Adds the mod's textures to file number `file`, then lists all the textures of
 * the file for the index. `scratch` has room for all the mod's textures. */
static bool export_file(Export* e, int file, const RestoredEntry** scratch) {
	char name[16], path[IMPORT_PATH_CAP];
	RestoredSet_FileName(file, name);
	if (!PathFormat(path, sizeof path, "%s/%s", e->folder, name))
		return false;
	size_t old_size = 0;
	uint8_t* old = IsFile(path) ? (uint8_t*)ReadWholeFile(path, &old_size) : NULL;
	if (IsFile(path) && !old)
		return false;
	RestoredTable* table = old ? RestoredTable_LoadMemory(e->header, path, old, old_size) : NULL;
	if (old && !(table && intact(table, old_size))) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s is damaged. Delete it, and export every mod again.", path);
		RestoredTable_Free(table);
		return false;
	}

	const size_t count = list_new(e, file, table, scratch);
	uint64_t size = table ? table->end : RESTORED_HEADER_SIZE;
	for (size_t i = 0; i < count; ++i)
		size += RESTORED_RECORD_SIZE + (uint64_t)scratch[i]->record.size;
	uint8_t* bytes = count ? malloc((size_t)size) : NULL;
	bool ok = !count || bytes;
	if (bytes) {
		size_t at = table ? (size_t)table->end : RESTORED_HEADER_SIZE;
		memcpy(bytes, table ? table->bytes : e->header, at);
		for (size_t i = 0; ok && i < count; ++i) {
			const RestoredRecord* record = &scratch[i]->record;
			uint8_t* data = RestoredTable_Read(e->mod, scratch[i]);
			ok = data && add_hash(e, record->hash);
			if (ok) {
				RestoredFile_PackRecord(record, bytes + at);
				memcpy(bytes + at + RESTORED_RECORD_SIZE, data, record->size);
				at += RESTORED_RECORD_SIZE + (size_t)record->size;
			} else {
				ToolLog_Write(TOOL_LOG_ERROR, "%s is damaged or can't be read. Import the mod again.",
							  e->mod->path);
			}
			free(data);
		}
		ok = ok && aeron_gltf_cook_replace_file(path, bytes, (size_t)size);
		if (ok) {
			e->added_textures += count;
			e->added_bytes += size - (table ? table->end : 0);
			strcat(strcat(e->changed, " "), name);
		}
	}
	free(bytes);
	for (size_t i = 0; ok && table && i < table->capacity; ++i)
		if (table->slots[i].used)
			ok = add_hash(e, table->slots[i].record.hash);
	RestoredTable_Free(table);
	return ok;
}

/* Writes the index if it changed. It can change even when this export added
 * nothing, because an earlier export may have stopped before it wrote the
 * index. */
static bool write_index(Export* e) {
	char path[IMPORT_PATH_CAP];
	size_t size = 0, old_size = 0;
	uint8_t* index = RestoredSet_MakeIndex(e->header, e->hashes, e->hash_count, &size);
	if (!index || !PathFormat(path, sizeof path, "%s/" RESTORED_SET_INDEX, e->folder)) {
		free(index);
		return false;
	}
	char* old = IsFile(path) ? ReadWholeFile(path, &old_size) : NULL;
	e->index_changed = !old || old_size != size || memcmp(old, index, size) != 0;
	const bool ok = !e->index_changed || aeron_gltf_cook_replace_file(path, index, size);
	free(old);
	free(index);
	return ok;
}

static bool export_textures(Export* e, const char* mod, const char* folder) {
	char path[IMPORT_PATH_CAP], name[33];
	if (!PathFormat(path, sizeof path, "%s/" IMPORT_RESTORED_FILE, mod))
		return false;
	e->mod = RestoredTable_Load(e->header, path);
	if (!e->mod || !e->mod->count) {
		ToolLog_Write(
			TOOL_LOG_ERROR,
			"%s has no texture corrections that this version can read. Import the mod again with this "
			"version, and keep the texture restoration on.",
			mod);
		return false;
	}
	RestoredSet_FolderName(e->header, name);
	if (!PathFormat(e->folder, sizeof e->folder, "%s/%s", folder, name) || !MakeDirs(e->folder)) {
		ToolLog_Write(TOOL_LOG_ERROR, "The folder %s can't be created.", folder);
		return false;
	}
	const RestoredEntry** scratch = malloc(e->mod->count * sizeof *scratch);
	bool ok = scratch != NULL;
	for (int i = 0; ok && i < RESTORED_SET_FILES; ++i)
		ok = export_file(e, i, scratch);
	free(scratch);
	return ok && write_index(e);
}

bool XwaModImport_ExportTextures(const char* mod, const char* folder, const char* resources) {
	const XwaModImportOptions options = { .resources = resources };
	char path[IMPORT_PATH_CAP];
	size_t weights_size = 0;
	char* weights = Import_NetworkPath(&options, TEXTURE_RESTORE_WEIGHTS, path, sizeof path)
						? ReadWholeFile(path, &weights_size)
						: NULL;
	Export* e = calloc(1, sizeof *e);
	bool ok = weights && e;
	if (!ok)
		ToolLog_Write(TOOL_LOG_ERROR, "The network weights file %s can't be read.", TEXTURE_RESTORE_WEIGHTS);
	if (ok) {
		RestoredFile_Header(weights, weights_size, e->header);
		ok = export_textures(e, mod, folder);
		if (!ok)
			ToolLog_Write(TOOL_LOG_ERROR, "The export stopped before the end.");
	}
	if (ok && e->added_textures) {
		ToolLog_Write(TOOL_LOG_INFO, "Added corrections for %zu textures (%.1f MB) to %s, which now has %zu.",
					  e->added_textures, e->added_bytes / 1e6, e->folder, e->hash_count);
		ToolLog_Write(TOOL_LOG_INFO, "Upload these files:%s. Then upload " RESTORED_SET_INDEX ".",
					  e->changed);
	} else if (ok && e->index_changed) {
		ToolLog_Write(TOOL_LOG_INFO,
					  "%s already had all the texture corrections of this mod, but its " RESTORED_SET_INDEX
					  " was missing or old. Upload all the files of the folder.",
					  e->folder);
	} else if (ok) {
		ToolLog_Write(TOOL_LOG_INFO, "%s already has all the texture corrections of this mod.", e->folder);
	}
	if (e) {
		RestoredTable_Free(e->mod);
		free(e->hashes);
	}
	free(e);
	free(weights);
	return ok;
}
