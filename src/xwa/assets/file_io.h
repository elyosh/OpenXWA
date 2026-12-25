#ifndef XWA_ASSETS_FILE_IO_H
#define XWA_ASSETS_FILE_IO_H

#ifdef XWA_MODERN
#include "xwa_runtime/compat/file_vfs.h"
#else
#include <stdio.h>
#endif

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifdef XWA_MODERN
typedef AeronFile XwaFile;
#else
typedef FILE XwaFile;
#endif

#ifndef SEEK_SET
#define SEEK_SET 0
#endif

#ifndef SEEK_CUR
#define SEEK_CUR 1
#endif

#ifndef SEEK_END
#define SEEK_END 2
#endif

extern int16_t g_openFileCount;
extern char FileName[256];
extern XwaFile* g_stream;
extern int16_t g_fileReadAbortFlag;

#ifndef XWA_MODERN
/* The port has its own versions of these functions in
   xwa_runtime/compat/file_vfs.h. They need the root folder of the file. */
XwaFile* File_Open(const char* fileName, const char* mode);
#ifndef XWA_FILE_IO_IMPLEMENTATION
#define File_Open(root, fileName, mode) File_Open(fileName, mode)
#endif
#define File_ReadLine(stream, buffer, bufferSize) fgets(buffer, bufferSize, stream)
#define File_ReadPartial(stream, buffer, count) fread(buffer, 1, count, stream)
#define File_WritePartial(stream, buffer, count) fwrite(buffer, 1, count, stream)
#define File_ReadBlock(stream, buffer, count) fread(buffer, count, 1, stream)
#define File_WriteBlock(stream, buffer, count) fwrite(buffer, count, 1, stream)
#define File_CloseStream fclose
#define File_Printf fprintf
#define File_Eof feof
#define File_Remove(root, fileName) remove(fileName)
#define File_Rename(root, oldFileName, newFileName) rename(oldFileName, newFileName)
#endif
int File_Close(XwaFile* stream);
int File_Seek(XwaFile* stream, int offset, int16_t origin);
int File_Tell(XwaFile* stream);
int File_GetSize(XwaFile* stream);
void File_PrintFatalMessageAndExit(char* message, int exitCode);
char File_GetCdDriveLetter(void);
char File_GetInstallDriveLetter(void);
int File_CheckGameCdPresent(int diskNum);
void File_DetectGameAndCdPaths(const char* requiredCdFilePath);

int16_t File_ReadByte(XwaFile* stream, void* buffer);
int16_t File_ReadWord(XwaFile* stream, void* buffer);
int16_t File_ReadDword(XwaFile* stream, void* buffer);
int16_t File_ReadCount(XwaFile* stream, void* buffer, size_t count);

int16_t File_WriteByte(XwaFile* stream, unsigned char value);
int16_t File_WriteWord(XwaFile* stream, int value);
int16_t File_WriteDword(XwaFile* stream, int value);
int16_t File_WriteCount(XwaFile* stream, const void* buffer, size_t count);

#ifdef __cplusplus
}
#endif

#endif
