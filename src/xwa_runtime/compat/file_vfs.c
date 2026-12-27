#include "xwa_runtime/compat/file_vfs.h"

#include "xwa/assets/file_io.h"

#include "xwa_runtime/runtime/game_files.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

AeronVfs* g_fileVfs;
AeronVfsRoot g_lastOpenedFileRoot;

static AeronVfsOpenMode File_OpenMode(const char* mode) {
	if (mode == NULL || mode[0] == '\0') {
		return AERON_VFS_READ;
	}

	if (mode[0] == 'w') {
		return strchr(mode, '+') != NULL ? AERON_VFS_WRITE_READ : AERON_VFS_WRITE;
	}

	if (mode[0] == 'a') {
		return AERON_VFS_APPEND;
	}

	if (strchr(mode, '+') != NULL) {
		return AERON_VFS_READ_WRITE;
	}

	return AERON_VFS_READ;
}

AeronVfsRoot File_RootForMode(const char* mode) {
	if (mode != NULL && (mode[0] == 'w' || mode[0] == 'a')) {
		return AERON_VFS_ROOT_USER;
	}
	return AERON_VFS_ROOT_ASSET;
}

AeronFile* File_Open(AeronVfsRoot root, const char* fileName, const char* mode) {
	AeronFile* file;
	AeronVfsOpenMode openMode;
	char modPath[XWA_GAME_FILES_PATH_SIZE];

	if (g_fileVfs == NULL || fileName == NULL || mode == NULL) {
		return NULL;
	}

	openMode = File_OpenMode(mode);
	file = NULL;
	/* A mod can replace or remove some game files: the mission files and
	   lists, the voices and sound banks, the music, the cutscene table and
	   the medal files. Only files opened for reading are replaced or removed. */
	if (root == AERON_VFS_ROOT_ASSET && openMode == AERON_VFS_READ) {
		switch (XwaGameFiles_Find(g_fileVfs, fileName, modPath, sizeof modPath)) {
			case XWA_GAME_FILE_MOD:
				root = AERON_VFS_ROOT_MOD;
				fileName = modPath;
				break;
			case XWA_GAME_FILE_REMOVED:
				return NULL;
			case XWA_GAME_FILE_ORIGINAL:
				break;
		}
	}
	g_lastOpenedFileRoot = root;
	strncpy(FileName, fileName, sizeof(FileName) - 1);
	FileName[sizeof(FileName) - 1] = '\0';

	if (AeronVfs_Open(g_fileVfs, root, fileName, openMode, &file)) {
		++g_openFileCount;
		return file;
	}

	return NULL;
}

char* File_ReadLine(AeronFile* stream, char* buffer, int bufferSize) {
	if (bufferSize <= 0 || !AeronVfs_ReadLine(stream, buffer, (size_t)bufferSize)) {
		return NULL;
	}
	return buffer;
}

size_t File_ReadPartial(AeronFile* stream, void* buffer, size_t count) {
	size_t bytesRead;

	bytesRead = 0;
	AeronVfs_Read(stream, buffer, count, &bytesRead);
	return bytesRead;
}

int File_Eof(AeronFile* stream) { return AeronVfs_Eof(stream); }

int File_Remove(AeronVfsRoot root, const char* fileName) {
	if (g_fileVfs == NULL || fileName == NULL) {
		return -1;
	}

	return AeronVfs_Remove(g_fileVfs, root, fileName) ? 0 : -1;
}

int File_Rename(AeronVfsRoot root, const char* oldFileName, const char* newFileName) {
	if (g_fileVfs == NULL || oldFileName == NULL || newFileName == NULL) {
		return -1;
	}

	return AeronVfs_Rename(g_fileVfs, root, oldFileName, newFileName) ? 0 : -1;
}

size_t File_WritePartial(AeronFile* stream, const void* buffer, size_t count) {
	size_t bytesWritten;

	bytesWritten = 0;
	AeronVfs_Write(stream, buffer, count, &bytesWritten);
	return bytesWritten;
}

size_t File_ReadBlock(AeronFile* stream, void* buffer, size_t count) {
	return count != 0 && File_ReadPartial(stream, buffer, count) == count;
}

size_t File_WriteBlock(AeronFile* stream, const void* buffer, size_t count) {
	return count != 0 && File_WritePartial(stream, buffer, count) == count;
}

int File_CloseStream(AeronFile* stream) { return File_Close(stream); }

int File_Printf(AeronFile* stream, const char* format, ...) {
	char text[512];
	int length;
	va_list args;

	va_start(args, format);
	length = vsnprintf(text, sizeof(text), format, args);
	va_end(args);
	if (length < 0) {
		return length;
	}
	if ((size_t)length >= sizeof(text)) {
		length = (int)sizeof(text) - 1;
	}

	return File_WriteCount(stream, text, (size_t)length) ? length : -1;
}

static int File_SplitWildcard(const char* wildcard, char* directory, size_t directorySize,
							  const char** pattern) {
	const char* lastSlash;
	const char* cursor;
	size_t directoryLength;

	if (wildcard == NULL || directory == NULL || directorySize == 0 || pattern == NULL) {
		return 0;
	}

	lastSlash = NULL;
	for (cursor = wildcard; *cursor != '\0'; ++cursor) {
		if (*cursor == '/' || *cursor == '\\') {
			lastSlash = cursor;
		}
	}

	if (lastSlash == NULL) {
		if (directorySize < 2) {
			return 0;
		}

		directory[0] = '.';
		directory[1] = '\0';
		*pattern = wildcard;
		return 1;
	}

	directoryLength = (size_t)(lastSlash - wildcard);
	if (directoryLength == 0) {
		directoryLength = 1;
	}

	if (directoryLength + 1 > directorySize) {
		return 0;
	}

	memcpy(directory, wildcard, directoryLength);
	directory[directoryLength] = '\0';
	*pattern = lastSlash + 1;
	return **pattern != '\0';
}

int File_Glob(AeronVfsRoot root, const char* wildcard, uint32_t flags, AeronVfsGlobCallback callback,
			  void* userdata) {
	char directory[512];
	const char* pattern;

	if (g_fileVfs == NULL || callback == NULL ||
		!File_SplitWildcard(wildcard, directory, sizeof(directory), &pattern)) {
		return 0;
	}

	return AeronVfs_Glob(g_fileVfs, root, directory, pattern, flags, callback, userdata);
}
