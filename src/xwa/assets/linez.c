#include "xwa/assets/linez.h"

#include "xwa/assets/file_io.h"
#include "xwa/util/memory.h"
#ifdef XWA_MODERN
#include "xwa_runtime/text/text_overrides.h"
#endif

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

#define LINEZ_ENCRYPTED_MAGIC 0x454e4352u

// GLOBAL: XWA 0x7829C0
char* g_linezTextBuffer = NULL;
// GLOBAL: XWA 0x7829BC
char** g_linezDict = NULL;
// GLOBAL: XWA 0x7829C4
int g_linezDictCount = 0;

#ifdef XWA_MODERN
static void Linez_UppercaseInPlace(char* text) {
	while (*text != '\0') {
		*text = (char)toupper((unsigned char)*text);
		++text;
	}
}
#endif

// FUNCTION: XWA 0x52AA20
int Linez_LoadDict(char* fileName) {
	XwaFile* stream;
	uint32_t magic;
	int fileSize;
	int i;
	int entryIndex;
	char* cursor;
	char* lineEnd;
	char* tab;

	g_linezDictCount = 0;

#ifdef XWA_MODERN
	stream = File_Open(AERON_VFS_ROOT_ASSET, fileName, "rb");
#else
	stream = fopen(fileName, "rb");
#endif
	if (stream == NULL) {
		return 1;
	}

#ifdef XWA_MODERN
	magic = 0;
	File_ReadPartial(stream, &magic, sizeof(magic));
	fileSize = File_GetSize(stream);
	File_Seek(stream, 0, SEEK_SET);

	/* The original has no zero after the text of the file, and doesn't check
	   the size. */
	g_linezTextBuffer = (char*)Mem_Alloc((size_t)fileSize + 1);
	if (g_linezTextBuffer == NULL) {
		File_Close(stream);
		return 0;
	}
	fileSize = (int)File_ReadPartial(stream, g_linezTextBuffer, (size_t)fileSize);
	g_linezTextBuffer[fileSize] = '\0';
#else
	File_ReadBlock(stream, &magic, sizeof(magic));
	fseek(stream, 0, SEEK_END);
	fileSize = ftell(stream);
	fseek(stream, 0, SEEK_SET);
	g_linezTextBuffer = (char*)Mem_Alloc(fileSize);
	File_ReadBlock(stream, g_linezTextBuffer, fileSize);
#endif
	File_CloseStream(stream);

	if (magic == LINEZ_ENCRYPTED_MAGIC) {
		fileSize -= 4;
		for (i = 0; i < fileSize; ++i) {
			g_linezTextBuffer[i] = (char)(g_linezTextBuffer[i + 4] ^ 0xdd);
		}
#ifdef XWA_MODERN
		g_linezTextBuffer[fileSize] = '\0';
#endif
	}

	cursor = g_linezTextBuffer;
	do {
		while (cursor < g_linezTextBuffer + fileSize && *cursor != '\r' && *cursor != '\n') {
			++cursor;
		}
		while (cursor < g_linezTextBuffer + fileSize && (*cursor == '\r' || *cursor == '\n')) {
			++cursor;
		}
		++g_linezDictCount;
	} while (cursor < g_linezTextBuffer + fileSize - 1);

	g_linezDict = (char**)Mem_Alloc(sizeof(char*) * g_linezDictCount);
#ifdef XWA_MODERN
	if (g_linezDict == NULL) {
		g_linezDictCount = 0;
		return 0;
	}
#endif

	entryIndex = 0;
	cursor = g_linezTextBuffer;
	do {
		lineEnd = cursor;
		while (lineEnd < g_linezTextBuffer + fileSize && *lineEnd != '\r' && *lineEnd != '\n') {
			++lineEnd;
		}
		while (lineEnd < g_linezTextBuffer + fileSize && (*lineEnd == '\r' || *lineEnd == '\n')) {
			*lineEnd = '\0';
			++lineEnd;
		}

		tab = strchr(cursor, '\t');
		if (tab != NULL) {
			*tab = '\0';
		}
#ifdef XWA_MODERN
		Linez_UppercaseInPlace(cursor);
#else
		strupr(cursor);
#endif
		g_linezDict[entryIndex++] = cursor;
		cursor = lineEnd;
	} while (cursor < g_linezTextBuffer + fileSize - 1);

	qsort(g_linezDict, g_linezDictCount, sizeof(char*), Linez_CompareCachedEntries);
	return 1;
}

// FUNCTION: XWA 0x52ABD0
int Linez_CompareCachedEntries(const void* left, const void* right) {
	const char* const* leftEntry = (const char* const*)left;
	const char* const* rightEntry = (const char* const*)right;

	return strcmp(*leftEntry, *rightEntry);
}

// FUNCTION: XWA 0x52AC10
void Linez_FreeDict(void) {
	if (g_linezTextBuffer != NULL) {
		Mem_Free(g_linezTextBuffer);
		g_linezTextBuffer = NULL;
	}

	if (g_linezDict != NULL) {
		Mem_Free(g_linezDict);
		g_linezDict = NULL;
	}

	g_linezDictCount = 0;
}

// FUNCTION: XWA 0x52AC40
char* Linez_ResolveString(char* key) {
	char* defaultText;
	char lookup[256];
	char* lookupPtr = lookup;
	char* closingBang;
	char** found;

	if (key == NULL) {
		return key;
	}

	if (key[0] == '\0' || key[0] != '!') {
		return key;
	}

	defaultText = strchr(key + 1, '!');
	++defaultText;
#ifdef XWA_MODERN
	{
		/* A mod's text replaces the text of xwa.tab, and is used even when
		   there is no xwa.tab. */
		char* modText = XwaText_Find(key + 1);

		if (modText != NULL) {
			return modText;
		}
	}
#endif
	if (g_linezTextBuffer == NULL) {
		return defaultText;
	}

	strncpy(lookup, key + 1, 254);
#ifdef XWA_MODERN
	lookup[254] = '\0';
#endif
	closingBang = strchr(lookup, '!');
	if (closingBang != NULL) {
		*closingBang = '\0';
	}

#ifdef XWA_MODERN
	Linez_UppercaseInPlace(lookup);
#else
	strupr(lookup);
#endif

	found = (char**)bsearch(&lookupPtr, g_linezDict, (size_t)g_linezDictCount, sizeof(char*),
							Linez_CompareCachedEntries);
	if (found == NULL) {
		return defaultText;
	}

	return *found + strlen(*found) + 1;
}

// FUNCTION: XWA 0x52AD20
int Linez_IsLoaded(void) { return g_linezTextBuffer != NULL; }
