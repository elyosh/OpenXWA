// FLAGS: XWA /O2 /G6

#include "xwa/frontend/frontend_string.h"

#include "aeron/log.h"

#include "xwa/assets/file_io.h"
#include "xwa/assets/linez.h"
#include "xwa/frontend/frontend_state.h"
#include "xwa/util/memory.h"

#include <stdio.h>
#include <string.h>

// FUNCTION: XWA 0x55C8A0
int FrontendString_LoadTable(char* fileName) {
	XwaFile* stream;
	size_t stringDataSize;
	int fileSize;
	int* offsets;
	char* writePtr;
	char line[1024];
	char resolvedLine[1024];

	stringDataSize = 0;
	stream = File_Open(AERON_VFS_ROOT_ASSET, fileName, "r");
	if (stream != NULL) {
		FrontendString_UnloadTable();
		if (g_frontState.uiStringOffsets != NULL) {
			Mem_Free(g_frontState.uiStringOffsets);
			g_frontState.uiStringOffsets = NULL;
		}

		g_frontState.uiStringOffsets = (int*)Mem_Alloc(0x100u);
		if (g_frontState.uiStringOffsets == NULL) {
#ifdef XWA_MODERN
			Aeron_LogError("xwa.assets", "Failed to allocate frontend string offsets for '%s'", fileName);
#endif
			return File_Close(stream);
		}

		g_frontState.uiStringCapacity = 64;
		fileSize = File_GetSize(stream);
		if (g_frontState.uiStringData != NULL) {
			Mem_Free(g_frontState.uiStringData);
			g_frontState.uiStringData = NULL;
		}

		g_frontState.uiStringData = (char*)Mem_Alloc((size_t)(4 * fileSize));
		if (g_frontState.uiStringData == NULL) {
#ifdef XWA_MODERN
			Aeron_LogError("xwa.assets", "Failed to allocate frontend string table '%s' (%d bytes)", fileName,
						   4 * fileSize);
#endif
			FrontendString_UnloadTable();
			return File_Close(stream);
		}

		offsets = g_frontState.uiStringOffsets;
		writePtr = g_frontState.uiStringData;
#ifdef XWA_MODERN
		while (File_ReadLine(stream, line, sizeof(line))) {
#else
		while (fgets(line, sizeof(line), stream) != NULL) {
#endif
			int length;

			line[sizeof(line) - 1] = '\0';
			if (line[0] == '/' && line[1] == '/') {
				continue;
			}

			strcpy(resolvedLine, Linez_ResolveString(line));
			length = (int)strlen(resolvedLine);
#ifdef XWA_MODERN
			/* The text of a mod can be empty. */
			if (length > 0 && resolvedLine[length - 1] == '\n') {
#else
			if (resolvedLine[length - 1] == '\n') {
#endif
				resolvedLine[length - 1] = '\0';
				--length;
			}

			offsets[g_frontState.uiStringCount] = (int)(writePtr - g_frontState.uiStringData);
			memcpy(writePtr, resolvedLine, (size_t)length + 1);
			writePtr += length + 1;
			stringDataSize += length + 1;
			++g_frontState.uiStringCount;

			if (g_frontState.uiStringCount == g_frontState.uiStringCapacity) {
				int* resizedOffsets;

				resizedOffsets = (int*)Mem_Realloc(g_frontState.uiStringOffsets,
												   (size_t)(4 * g_frontState.uiStringCapacity + 0x100));
				if (resizedOffsets == NULL) {
#ifdef XWA_MODERN
					Aeron_LogError("xwa.assets", "Failed to grow frontend string offsets for '%s'", fileName);
#endif
					break;
				}

				g_frontState.uiStringOffsets = resizedOffsets;
				offsets = resizedOffsets;
				g_frontState.uiStringCapacity += 64;
			}
		}

		{
			void* resizedData;

			resizedData = Mem_Realloc(g_frontState.uiStringData, stringDataSize);
			if (resizedData != NULL) {
				g_frontState.uiStringData = (char*)resizedData;
			} else {
#ifdef XWA_MODERN
				Aeron_LogError("xwa.assets", "Failed to trim frontend string table '%s' to %zu bytes",
							   fileName, stringDataSize);
#endif
				Mem_Free(g_frontState.uiStringData);
				Mem_Free(g_frontState.uiStringOffsets);
				g_frontState.uiStringCount = 0;
				g_frontState.uiStringData = NULL;
				g_frontState.uiStringOffsets = NULL;
			}
		}

		return File_Close(stream);
	}

#ifdef XWA_MODERN
	Aeron_LogError("xwa.assets", "Failed to open frontend string table '%s'", fileName);
#endif
	return 0;
}

// FUNCTION: XWA 0x55CB00
void FrontendString_UnloadTable(void) {
	if (g_frontState.uiStringOffsets != NULL) {
		Mem_Free(g_frontState.uiStringOffsets);
		g_frontState.uiStringOffsets = NULL;
	}

	if (g_frontState.uiStringData != NULL) {
		Mem_Free(g_frontState.uiStringData);
		g_frontState.uiStringData = NULL;
	}

	g_frontState.uiStringCount = 0;
	g_frontState.uiStringCapacity = 0;
}

// FUNCTION: XWA 0x55CB50
const char* FrontendString_Get(UIString index) {
	if (index >= (unsigned int)g_frontState.uiStringCount) {
		return "No text.";
	}

	return g_frontState.uiStringData + g_frontState.uiStringOffsets[index];
}
