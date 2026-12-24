#ifndef XWA_MOD_IMPORT_RESTORED_FILE_H
#define XWA_MOD_IMPORT_RESTORED_FILE_H

/*
 * These files hold the corrections that turn 8-bit textures into restored ones
 * (restored_codec.h). They don't hold the textures. Each import keeps a file in
 * the mod folder (restore_textures.c). The files that we publish for download
 * have the same format (restored_set.h).
 *
 * A file has a header, then one record after another. All values are
 * little-endian:
 *
 *   header, 32 bytes:   "XWRT", the version of this format,
 *                       TEXTURE_RESTORE_VERSION, RESTORED_CODEC_VERSION, and
 *                       the hash of the network's weights (16 bytes)
 *   record, 40 bytes:   the hash of the decoded texture (16 bytes), its width
 *                       and height, the size of the data, a check of the data,
 *                       a check of the restored texture, and a check of these
 *                       36 bytes
 *   the record's data:  the corrections, made by restored_codec.h
 *
 * The import ignores a file with another header, because another network or
 * version made it. The file has no list of its records. This way, when an
 * import crashes, the next one can still read all its complete records.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "import_internal.h"

#define RESTORED_HEADER_SIZE 32
#define RESTORED_RECORD_SIZE 40

/* Identifies a decoded texture by its size and its RGBA texels. */
typedef struct RestoredHash {
	uint64_t low, high;
} RestoredHash;

typedef struct RestoredRecord {
	RestoredHash hash;
	uint32_t width, height;
	uint32_t size;
	uint32_t data_check;
	uint32_t color_check; /* checks the RGBA texels that the data decodes to */
} RestoredRecord;

typedef struct RestoredEntry {
	RestoredRecord record;
	uint64_t offset; /* the data starts here in the file */
	bool used;
	bool ready; /* the file has the data */
	/* Only restore_textures.c uses these two. `uses` counts how many times the
	   models that still have to be converted use the texture. `shared` points
	   to its decoded colors while they are in memory. */
	uint32_t uses;
	struct RestoredShared* shared;
} RestoredEntry;

/* Lists the textures of a file, which is on disk or in memory. */
typedef struct RestoredTable {
	char path[IMPORT_PATH_CAP]; /* only names the file in messages when it is in memory */
	uint8_t* bytes;             /* holds the file when it is in memory, or is NULL */
	uint64_t end;               /* the last complete record ends here */
	RestoredEntry* slots;
	size_t capacity; /* must be a power of 2 */
	size_t count;
} RestoredTable;

/* Writes the header that this version of the program uses for the network with
 * these weights. */
void RestoredFile_Header(const void* weights, size_t weights_size, uint8_t header[RESTORED_HEADER_SIZE]);

/* Returns whether the file `path` starts with `header` and has more data after
 * it. */
bool RestoredFile_Usable(const uint8_t header[RESTORED_HEADER_SIZE], const char* path);

RestoredHash RestoredFile_Hash(uint32_t width, uint32_t height, const uint8_t* rgba);
uint32_t RestoredFile_Check(const void* bytes, size_t size);
bool RestoredFile_SameHash(RestoredHash a, RestoredHash b);

/* Writes a record in the format of the file. */
void RestoredFile_PackRecord(const RestoredRecord* record, uint8_t out[RESTORED_RECORD_SIZE]);

/* Returns an empty table for the file `path`, or NULL when out of memory. */
RestoredTable* RestoredTable_Create(const char* path);
/* Reads the list of the textures of the file `path`. Returns NULL when there
 * is no such file, when its header isn't `header`, or when out of memory. */
RestoredTable* RestoredTable_Load(const uint8_t header[RESTORED_HEADER_SIZE], const char* path);
/* Does the same for a file in memory, which the messages call `name`. Takes
 * ownership of `bytes`, and frees it when it returns NULL. */
RestoredTable* RestoredTable_LoadMemory(const uint8_t header[RESTORED_HEADER_SIZE], const char* name,
										uint8_t* bytes, size_t size);
void RestoredTable_Free(RestoredTable* table);

/* Returns the entry of a texture, or NULL when the table doesn't have it. */
RestoredEntry* RestoredTable_Find(const RestoredTable* table, RestoredHash hash);
/* Adds a texture that the table doesn't have yet. Its entry isn't `ready`. This
 * can move the other entries, so don't keep pointers to them. Returns NULL when
 * out of memory. */
RestoredEntry* RestoredTable_Add(RestoredTable* table, RestoredHash hash);

/* Reads and checks the data of a ready entry. Returns the data, which the caller
 * frees. Returns NULL when it can't read the data, when the data is damaged, or
 * when out of memory. Several threads can call it at the same time. */
uint8_t* RestoredTable_Read(const RestoredTable* table, const RestoredEntry* entry);

#endif
