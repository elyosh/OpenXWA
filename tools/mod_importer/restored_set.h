#ifndef XWA_MOD_IMPORT_RESTORED_SET_H
#define XWA_MOD_IMPORT_RESTORED_SET_H

/*
 * We publish the corrections that turn 8-bit textures into restored ones, so
 * that an import doesn't have to run the network. We don't publish the textures,
 * because we don't have the right to. The import applies the corrections to the
 * mod's own textures. All the mods use one set of files, because they share
 * most of their textures.
 *
 * XwaModImportOptions.textures_url says where the sets are (download.c). A set
 * is a folder. Its name is a hash of the header of its files (restored_file.h),
 * so a new network, codec or format gets a new set. The folder has these files:
 * - 00.xwrt to 31.xwrt hold the corrections. The hash of a texture says which
 *   file has its corrections.
 * - index.xwri lists the hashes of all the textures. The import reads it first,
 *   so it doesn't download a file to look for a texture that isn't there.
 *
 *   index.xwri:  "XWRI", bytes 4 to 31 of the header of the other files, the
 *                number of textures, a check of the hashes, and the hashes in
 *                increasing order (16 bytes each)
 */

#include "restored_file.h"

#define RESTORED_SET_FILES 32
#define RESTORED_SET_INDEX "index.xwri"

void RestoredSet_FolderName(const uint8_t header[RESTORED_HEADER_SIZE], char out[33]);
int RestoredSet_FileOf(RestoredHash hash);
void RestoredSet_FileName(int file, char out[16]);
/* Makes the index of `count` textures. Sorts `hashes`. Returns the bytes,
 * which the caller frees, or NULL when out of memory. */
uint8_t* RestoredSet_MakeIndex(const uint8_t header[RESTORED_HEADER_SIZE], RestoredHash* hashes, size_t count,
							   size_t* size);

typedef struct RestoredSet RestoredSet;

/* Returns whether the import can download corrections: the option is on, and
 * there is an address. */
bool RestoredSet_Enabled(const ImportContext* ctx);
/* Doesn't download anything yet. Returns NULL when out of memory. */
RestoredSet* RestoredSet_Open(ImportContext* ctx, const uint8_t header[RESTORED_HEADER_SIZE]);
void RestoredSet_Close(RestoredSet* set);
/* Returns the table that has a texture, or NULL when the set doesn't have it.
 * Downloads the index and the texture's file when it needs them for the first
 * time. The table stays valid until RestoredSet_Close. Several threads can call
 * it at the same time. */
const RestoredTable* RestoredSet_Find(RestoredSet* set, RestoredHash hash);
/* Returns how much of the set is downloaded, from 0 to 1000, or -1 when the
 * import can't use the set. */
int RestoredSet_Progress(RestoredSet* set);
uint64_t RestoredSet_DownloadedBytes(RestoredSet* set);

#endif
