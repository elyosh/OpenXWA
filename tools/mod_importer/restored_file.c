#include "restored_file.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL_iostream.h>

#include "aeron/byte_order.h"
#include "restored_codec.h"
#include "texture_restore.h"

#define XXH_INLINE_ALL
#include "xxhash.h"

/* Raise this number when the format of the files changes. We then have to
 * publish all the textures again. */
#define FILE_VERSION 2
#define FILE_MAGIC "XWRT"
#define FIRST_CAPACITY 1024

/* ---- Read and write the format ------------------------------------------ */

void RestoredFile_Header(const void* weights, size_t weights_size, uint8_t header[RESTORED_HEADER_SIZE]) {
	const XXH128_hash_t hash = XXH3_128bits(weights, weights_size);
	memcpy(header, FILE_MAGIC, 4);
	Aeron_WriteU32Le(header + 4, FILE_VERSION);
	Aeron_WriteU32Le(header + 8, TEXTURE_RESTORE_VERSION);
	/* ImportModels_Hash leaves the codec's version out, because a new codec
	   changes the colors too little to convert every model again. */
	Aeron_WriteU32Le(header + 12, RESTORED_CODEC_VERSION);
	Aeron_WriteU64Le(header + 16, hash.low64);
	Aeron_WriteU64Le(header + 24, hash.high64);
}

RestoredHash RestoredFile_Hash(uint32_t width, uint32_t height, const uint8_t* rgba) {
	/* Textures of different sizes can have the same texels, so the seed holds
	   the size. */
	const XXH128_hash_t hash =
		XXH3_128bits_withSeed(rgba, (size_t)width * height * 4, (uint64_t)width << 32 | height);
	return (RestoredHash) { hash.low64, hash.high64 };
}

uint32_t RestoredFile_Check(const void* bytes, size_t size) { return (uint32_t)XXH3_64bits(bytes, size); }

bool RestoredFile_SameHash(RestoredHash a, RestoredHash b) { return a.low == b.low && a.high == b.high; }

void RestoredFile_PackRecord(const RestoredRecord* record, uint8_t out[RESTORED_RECORD_SIZE]) {
	Aeron_WriteU64Le(out, record->hash.low);
	Aeron_WriteU64Le(out + 8, record->hash.high);
	Aeron_WriteU32Le(out + 16, record->width);
	Aeron_WriteU32Le(out + 20, record->height);
	Aeron_WriteU32Le(out + 24, record->size);
	Aeron_WriteU32Le(out + 28, record->data_check);
	Aeron_WriteU32Le(out + 32, record->color_check);
	Aeron_WriteU32Le(out + 36, RestoredFile_Check(out, 36));
}

/* Returns false when the record is damaged. */
static bool unpack_record(const uint8_t in[RESTORED_RECORD_SIZE], RestoredRecord* record) {
	*record = (RestoredRecord) {
		.hash = { Aeron_ReadU64Le(in), Aeron_ReadU64Le(in + 8) },
		.width = Aeron_ReadU32Le(in + 16),
		.height = Aeron_ReadU32Le(in + 20),
		.size = Aeron_ReadU32Le(in + 24),
		.data_check = Aeron_ReadU32Le(in + 28),
		.color_check = Aeron_ReadU32Le(in + 32),
	};
	return Aeron_ReadU32Le(in + 36) == RestoredFile_Check(in, 36);
}

/* Returns whether the file starts with the header `want`, and moves past it. */
static bool read_header(SDL_IOStream* io, const uint8_t want[RESTORED_HEADER_SIZE]) {
	uint8_t header[RESTORED_HEADER_SIZE];
	return SDL_ReadIO(io, header, sizeof header) == sizeof header && memcmp(header, want, sizeof header) == 0;
}

bool RestoredFile_Usable(const uint8_t header[RESTORED_HEADER_SIZE], const char* path) {
	SDL_IOStream* io = IsFile(path) ? SDL_IOFromFile(path, "rb") : NULL;
	const bool usable = io && read_header(io, header) && SDL_GetIOSize(io) > RESTORED_HEADER_SIZE;
	if (io)
		SDL_CloseIO(io);
	return usable;
}

/* ---- List the textures of a file ----------------------------------------- */

/* Returns the slot of `hash`, or the free slot where it would go. */
static RestoredEntry* slot(const RestoredTable* table, RestoredHash hash) {
	size_t i = (size_t)hash.low & (table->capacity - 1);
	while (table->slots[i].used && !RestoredFile_SameHash(table->slots[i].record.hash, hash))
		i = (i + 1) & (table->capacity - 1);
	return &table->slots[i];
}

RestoredTable* RestoredTable_Create(const char* path) {
	RestoredTable* table = calloc(1, sizeof *table);
	if (table && !(table->slots = calloc(FIRST_CAPACITY, sizeof *table->slots))) {
		free(table);
		return NULL;
	}
	if (table) {
		table->capacity = FIRST_CAPACITY;
		table->end = RESTORED_HEADER_SIZE;
		snprintf(table->path, sizeof table->path, "%s", path);
	}
	return table;
}

void RestoredTable_Free(RestoredTable* table) {
	if (!table)
		return;
	free(table->bytes);
	free(table->slots);
	free(table);
}

RestoredEntry* RestoredTable_Find(const RestoredTable* table, RestoredHash hash) {
	RestoredEntry* entry = slot(table, hash);
	return entry->used ? entry : NULL;
}

RestoredEntry* RestoredTable_Add(RestoredTable* table, RestoredHash hash) {
	/* The table grows to stay at most half full. */
	if ((table->count + 1) * 2 > table->capacity) {
		const size_t old_capacity = table->capacity;
		RestoredEntry* old = table->slots;
		RestoredEntry* slots = calloc(old_capacity * 2, sizeof *slots);
		if (!slots)
			return NULL;
		table->slots = slots;
		table->capacity = old_capacity * 2;
		for (size_t i = 0; i < old_capacity; ++i)
			if (old[i].used)
				*slot(table, old[i].record.hash) = old[i];
		free(old);
	}
	RestoredEntry* entry = slot(table, hash);
	*entry = (RestoredEntry) { .record.hash = hash, .used = true };
	++table->count;
	return entry;
}

/* Lists the textures of the open file `io`. Stops at the first damaged or
 * incomplete record, which a crashed import can leave. Returns NULL when it
 * can't use the file. */
static RestoredTable* load(const uint8_t header[RESTORED_HEADER_SIZE], const char* path, SDL_IOStream* io) {
	const Sint64 file_size = read_header(io, header) ? SDL_GetIOSize(io) : -1;
	RestoredTable* table = file_size >= 0 ? RestoredTable_Create(path) : NULL;
	uint8_t packed[RESTORED_RECORD_SIZE];
	RestoredRecord record;
	while (table && SDL_ReadIO(io, packed, sizeof packed) == sizeof packed &&
		   unpack_record(packed, &record)) {
		const uint64_t offset = table->end + RESTORED_RECORD_SIZE;
		if (record.size > (uint64_t)file_size - offset)
			break;
		RestoredEntry* entry = RestoredTable_Find(table, record.hash);
		if (!entry && !(entry = RestoredTable_Add(table, record.hash)))
			break;
		entry->record = record;
		entry->offset = offset;
		entry->ready = true;
		table->end = offset + record.size;
		if (SDL_SeekIO(io, (Sint64)table->end, SDL_IO_SEEK_SET) != (Sint64)table->end)
			break;
	}
	return table;
}

RestoredTable* RestoredTable_Load(const uint8_t header[RESTORED_HEADER_SIZE], const char* path) {
	SDL_IOStream* io = IsFile(path) ? SDL_IOFromFile(path, "rb") : NULL;
	if (!io)
		return NULL;
	RestoredTable* table = load(header, path, io);
	SDL_CloseIO(io);
	return table;
}

RestoredTable* RestoredTable_LoadMemory(const uint8_t header[RESTORED_HEADER_SIZE], const char* name,
										uint8_t* bytes, size_t size) {
	SDL_IOStream* io = size ? SDL_IOFromConstMem(bytes, size) : NULL;
	RestoredTable* table = io ? load(header, name, io) : NULL;
	if (io)
		SDL_CloseIO(io);
	if (table)
		table->bytes = bytes;
	else
		free(bytes);
	return table;
}

uint8_t* RestoredTable_Read(const RestoredTable* table, const RestoredEntry* entry) {
	const size_t size = entry->record.size;
	uint8_t* data = malloc(size ? size : 1);
	bool read = false;
	if (data && table->bytes) {
		memcpy(data, table->bytes + entry->offset, size);
		read = true;
	} else if (data) {
		SDL_IOStream* io = SDL_IOFromFile(table->path, "rb");
		read = io && SDL_SeekIO(io, (Sint64)entry->offset, SDL_IO_SEEK_SET) == (Sint64)entry->offset &&
			   SDL_ReadIO(io, data, size) == size;
		if (io)
			SDL_CloseIO(io);
	}
	if (!read || RestoredFile_Check(data, size) != entry->record.data_check) {
		free(data);
		return NULL;
	}
	return data;
}
