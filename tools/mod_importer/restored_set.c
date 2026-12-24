/* This file downloads the texture corrections that we publish. restored_set.h
 * describes their files, and restored_export.c writes them. */

#include "restored_set.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "aeron/byte_order.h"
#include "aeron/sync.h"
#include "tool_log.h"

#define XXH_INLINE_ALL
#include "xxhash.h"

#define INDEX_MAGIC "XWRI"
#define INDEX_HEADER_SIZE (RESTORED_HEADER_SIZE + 8)
#define INDEX_HASH_SIZE 16
/* With XWAU and TFTC, a file is about 6 MB and the index is 0.2 MB. */
#define MAX_FILE_SIZE ((size_t)256 << 20)

/* ---- Read and write the index -------------------------------------------- */

void RestoredSet_FolderName(const uint8_t header[RESTORED_HEADER_SIZE], char out[33]) {
	const XXH128_hash_t hash = XXH3_128bits(header, RESTORED_HEADER_SIZE);
	snprintf(out, 33, "%016llx%016llx", (unsigned long long)hash.high64, (unsigned long long)hash.low64);
}

int RestoredSet_FileOf(RestoredHash hash) { return (int)(hash.high >> 59); }

void RestoredSet_FileName(int file, char out[16]) { snprintf(out, 16, "%02d.xwrt", file); }

static int compare_hashes(const void* a, const void* b) {
	const RestoredHash *x = a, *y = b;
	if (x->high != y->high)
		return x->high < y->high ? -1 : 1;
	return x->low == y->low ? 0 : x->low < y->low ? -1 : 1;
}

static void index_header(const uint8_t header[RESTORED_HEADER_SIZE], uint8_t out[RESTORED_HEADER_SIZE]) {
	memcpy(out, header, RESTORED_HEADER_SIZE);
	memcpy(out, INDEX_MAGIC, 4);
}

uint8_t* RestoredSet_MakeIndex(const uint8_t header[RESTORED_HEADER_SIZE], RestoredHash* hashes, size_t count,
							   size_t* size) {
	*size = INDEX_HEADER_SIZE + count * INDEX_HASH_SIZE;
	uint8_t* bytes = malloc(*size);
	if (!bytes)
		return NULL;
	qsort(hashes, count, sizeof *hashes, compare_hashes);
	uint8_t* at = bytes + INDEX_HEADER_SIZE;
	for (size_t i = 0; i < count; ++i, at += INDEX_HASH_SIZE) {
		Aeron_WriteU64Le(at, hashes[i].low);
		Aeron_WriteU64Le(at + 8, hashes[i].high);
	}
	index_header(header, bytes);
	Aeron_WriteU32Le(bytes + RESTORED_HEADER_SIZE, (uint32_t)count);
	Aeron_WriteU32Le(bytes + RESTORED_HEADER_SIZE + 4,
					 RestoredFile_Check(bytes + INDEX_HEADER_SIZE, count * INDEX_HASH_SIZE));
	return bytes;
}

/* Reads an index. Returns its hashes, which the caller frees, or NULL when it
 * is damaged or when out of memory. */
static RestoredHash* read_index(const uint8_t header[RESTORED_HEADER_SIZE], const uint8_t* bytes, size_t size,
								size_t* count) {
	uint8_t want[RESTORED_HEADER_SIZE];
	index_header(header, want);
	if (size < INDEX_HEADER_SIZE || memcmp(bytes, want, sizeof want) != 0)
		return NULL;
	const uint8_t* at = bytes + INDEX_HEADER_SIZE;
	*count = Aeron_ReadU32Le(bytes + RESTORED_HEADER_SIZE);
	if ((size - INDEX_HEADER_SIZE) / INDEX_HASH_SIZE != *count ||
		(size - INDEX_HEADER_SIZE) % INDEX_HASH_SIZE ||
		Aeron_ReadU32Le(bytes + RESTORED_HEADER_SIZE + 4) != RestoredFile_Check(at, size - INDEX_HEADER_SIZE))
		return NULL;
	RestoredHash* hashes = malloc((*count + 1) * sizeof *hashes);
	for (size_t i = 0; hashes && i < *count; ++i, at += INDEX_HASH_SIZE)
		hashes[i] = (RestoredHash) { Aeron_ReadU64Le(at), Aeron_ReadU64Le(at + 8) };
	return hashes;
}

/* ---- Download the files -------------------------------------------------- */

/* Holds one file of the set. A thread keeps `lock` while it downloads the file,
 * so that the other threads wait for it and don't download it again. */
typedef struct SetFile {
	AeronMutex* lock;
	bool tried;
	RestoredTable* table; /* stays NULL when the download fails */
} SetFile;

struct RestoredSet {
	ImportContext* ctx;
	ImportDownloads downloads;
	uint8_t header[RESTORED_HEADER_SIZE];
	char folder[33];
	/* `lock` guards the index and `bytes`. A thread keeps it while it downloads
	   the index. */
	AeronMutex* lock;
	bool index_tried;
	RestoredHash* index; /* is sorted, or NULL when the server doesn't have the set */
	size_t index_count;
	uint64_t bytes;
	SetFile files[RESTORED_SET_FILES];
	volatile int files_tried;
};

bool RestoredSet_Enabled(const ImportContext* ctx) {
	const XwaModImportOptions* options = ctx->options;
	return options->download_textures && options->textures_url && options->textures_url[0];
}

RestoredSet* RestoredSet_Open(ImportContext* ctx, const uint8_t header[RESTORED_HEADER_SIZE]) {
	RestoredSet* set = calloc(1, sizeof *set);
	if (!set)
		return NULL;
	set->ctx = ctx;
	set->downloads = (ImportDownloads) {
		.what = "The corrections for the 8-bit textures",
		.without = "The GPU will restore the 8-bit textures for the rest of the import.",
	};
	memcpy(set->header, header, sizeof set->header);
	RestoredSet_FolderName(header, set->folder);
	bool ok = (set->lock = Aeron_MutexCreate()) != NULL;
	for (int i = 0; i < RESTORED_SET_FILES; ++i)
		ok = (set->files[i].lock = Aeron_MutexCreate()) != NULL && ok;
	if (!ok) {
		RestoredSet_Close(set);
		return NULL;
	}
	return set;
}

void RestoredSet_Close(RestoredSet* set) {
	if (!set)
		return;
	for (int i = 0; i < RESTORED_SET_FILES; ++i) {
		RestoredTable_Free(set->files[i].table);
		if (set->files[i].lock)
			Aeron_MutexDestroy(set->files[i].lock);
	}
	if (set->lock)
		Aeron_MutexDestroy(set->lock);
	free(set->index);
	free(set);
}

static uint8_t* get_file(RestoredSet* set, const char* name, size_t* size) {
	char file[64], text[96];
	snprintf(file, sizeof file, "%s/%s", set->folder, name);
	snprintf(text, sizeof text, "the file %s of the texture corrections", name);
	return ImportDownload_Get(set->ctx, &set->downloads, set->ctx->options->textures_url, file, MAX_FILE_SIZE,
							  text, size);
}

static void load_index(RestoredSet* set) {
	size_t size = 0;
	uint8_t* bytes = get_file(set, RESTORED_SET_INDEX, &size);
	if (bytes) {
		set->index = read_index(set->header, bytes, size, &set->index_count);
		set->bytes += size;
		if (set->index)
			ToolLog_Write(TOOL_LOG_DETAIL, "Corrections for %zu 8-bit textures can be downloaded from %s",
						  set->index_count, set->ctx->options->textures_url);
		else
			ToolLog_Write(
				TOOL_LOG_WARNING,
				"The list of texture corrections at %s is damaged, so the GPU will restore the textures.",
				set->ctx->options->textures_url);
	} else if (!Aeron_AtomicLoad(&set->downloads.stopped) && !Import_ShouldStop(set->ctx)) {
		ToolLog_Write(TOOL_LOG_INFO,
					  "%s has no texture corrections for this version of OpenXWA, so the GPU will restore "
					  "the textures.",
					  set->ctx->options->textures_url);
	}
	free(bytes);
}

/* Returns whether the index lists a texture. Downloads the index the first
 * time. */
static bool in_index(RestoredSet* set, RestoredHash hash) {
	Aeron_MutexLock(set->lock);
	if (!set->index_tried)
		load_index(set);
	set->index_tried = true;
	Aeron_MutexUnlock(set->lock);
	/* The index doesn't change anymore, so reading it needs no lock. */
	return set->index && bsearch(&hash, set->index, set->index_count, sizeof hash, compare_hashes);
}

const RestoredTable* RestoredSet_Find(RestoredSet* set, RestoredHash hash) {
	if (!in_index(set, hash))
		return NULL;
	SetFile* file = &set->files[RestoredSet_FileOf(hash)];
	Aeron_MutexLock(file->lock);
	if (!file->tried) {
		char name[16];
		size_t size = 0;
		RestoredSet_FileName(RestoredSet_FileOf(hash), name);
		uint8_t* bytes = get_file(set, name, &size);
		if (bytes)
			file->table = RestoredTable_LoadMemory(set->header, name, bytes, size);
		file->tried = true;
		Aeron_AtomicAdd(&set->files_tried, 1);
		Aeron_MutexLock(set->lock);
		set->bytes += size;
		Aeron_MutexUnlock(set->lock);
	}
	Aeron_MutexUnlock(file->lock);
	return file->table && RestoredTable_Find(file->table, hash) ? file->table : NULL;
}

int RestoredSet_Progress(RestoredSet* set) {
	Aeron_MutexLock(set->lock);
	const bool used = set->index != NULL;
	Aeron_MutexUnlock(set->lock);
	if (!used || Aeron_AtomicLoad(&set->downloads.stopped))
		return -1;
	return Aeron_AtomicLoad(&set->files_tried) * 1000 / RESTORED_SET_FILES;
}

uint64_t RestoredSet_DownloadedBytes(RestoredSet* set) {
	Aeron_MutexLock(set->lock);
	const uint64_t bytes = set->bytes;
	Aeron_MutexUnlock(set->lock);
	return bytes;
}
