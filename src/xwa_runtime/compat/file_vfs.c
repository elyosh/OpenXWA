#include "xwa_runtime/compat/file_vfs.h"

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
