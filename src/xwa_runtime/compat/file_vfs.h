#ifndef XWA_RUNTIME_COMPAT_FILE_VFS_H
#define XWA_RUNTIME_COMPAT_FILE_VFS_H

/* The port's versions of the C file functions that the exe calls. They work on
 * the Aeron VFS, so functions with a file name also need its root folder.
 * xwa/assets/file_io.h includes this header. In the matching build it maps the
 * same names to the C functions. */

#include "aeron/vfs.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

extern AeronVfs* g_fileVfs;
/* The root folder of the file in FileName. */
extern AeronVfsRoot g_lastOpenedFileRoot;

/* The root folder for the fopen mode `mode`: the user's folder for "w" and "a",
 * or the game's files. */
AeronVfsRoot File_RootForMode(const char* mode);
/* Opens a file of the game, or the file of the mod that replaces it. Also sets
 * FileName and g_lastOpenedFileRoot. */
AeronFile* File_Open(AeronVfsRoot root, const char* fileName, const char* mode);
/* fgets. Changes "\r\n" to "\n". */
char* File_ReadLine(AeronFile* stream, char* buffer, int bufferSize);
/* fread. Returns the number of bytes read. */
size_t File_ReadPartial(AeronFile* stream, void* buffer, size_t count);
/* fwrite. Returns the number of bytes written. */
size_t File_WritePartial(AeronFile* stream, const void* buffer, size_t count);
/* fread and fwrite with one element. They return 1, or 0 when `count` is 0 or
 * not all bytes were read or written. */
size_t File_ReadBlock(AeronFile* stream, void* buffer, size_t count);
size_t File_WriteBlock(AeronFile* stream, const void* buffer, size_t count);
/* fclose. In the port this is the same as File_Close. */
int File_CloseStream(AeronFile* stream);
/* fprintf. Text after the first 511 bytes is cut. */
int File_Printf(AeronFile* stream, const char* format, ...);
/* feof. */
int File_Eof(AeronFile* stream);
/* remove. Returns 0, or -1 on an error. A missing file is not an error. */
int File_Remove(AeronVfsRoot root, const char* fileName);
/* rename. Returns 0, or -1 on an error. */
int File_Rename(AeronVfsRoot root, const char* oldFileName, const char* newFileName);
/* Calls `callback` for each file that matches `wildcard`, such as "film\\*.flm". */
int File_Glob(AeronVfsRoot root, const char* wildcard, uint32_t flags, AeronVfsGlobCallback callback,
			  void* userdata);

#ifdef __cplusplus
}
#endif

#endif
