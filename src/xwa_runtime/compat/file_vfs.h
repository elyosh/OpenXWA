#ifndef XWA_RUNTIME_COMPAT_FILE_VFS_H
#define XWA_RUNTIME_COMPAT_FILE_VFS_H

/* File operations that the original does with the C runtime. The modern build does them with the Aeron VFS.
 */

#include "xwa/assets/file_io.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Replaces rename. Returns 0, or -1 on an error. */
int File_Rename(AeronVfsRoot root, const char* oldFileName, const char* newFileName);
/* Replaces fwrite. Returns the number of bytes written. */
size_t File_WritePartial(XwaFile* stream, const void* buffer, size_t count);

#ifdef __cplusplus
}
#endif

#endif
