#include "xwa_runtime/compat/file_vfs.h"

#include <stdarg.h>
#include <stdio.h>

int File_Rename(AeronVfsRoot root, const char* oldFileName, const char* newFileName) {
	if (g_fileVfs == NULL || oldFileName == NULL || newFileName == NULL) {
		return -1;
	}

	return AeronVfs_Rename(g_fileVfs, root, oldFileName, newFileName) ? 0 : -1;
}

size_t File_WritePartial(XwaFile* stream, const void* buffer, size_t count) {
	size_t bytesWritten;

	bytesWritten = 0;
	AeronVfs_Write(stream, buffer, count, &bytesWritten);
	return bytesWritten;
}

int File_Printf(XwaFile* stream, const char* format, ...) {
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
