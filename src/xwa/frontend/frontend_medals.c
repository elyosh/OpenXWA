// FLAGS: XWA /O2 /G6

#include "xwa/frontend/frontend_medals.h"

#include "xwa/assets/file_io.h"
#include "xwa/frontend/frontend_scratch.h"

#include <stdlib.h>
#ifndef XWA_MODERN
#include <stdio.h>
#endif

// GLOBAL: XWA 0x9F4AC0
int g_medalValues[FRONTEND_MEDAL_VALUE_COUNT];
// GLOBAL: XWA 0x9F4B1C
int g_medalCount;

// FUNCTION: XWA 0x564280
int FrontendMedals_LoadTable(void) {
	XwaFile* stream;
	char* line;
	int count;

	stream = File_Open(AERON_VFS_ROOT_ASSET, "frontres\\medals\\medals.txt", "r");
	g_medalCount = 0;
	if (stream == NULL) {
		return 0;
	}

	for (count = 0; count < FRONTEND_MEDAL_VALUE_COUNT; ++count) {
		line = File_ReadLine(stream, g_frontendScratchBuffer, 128);
		if (line == NULL) {
			break;
		}
		g_medalValues[count] = atoi(g_frontendScratchBuffer);
	}

	g_medalCount = count;
	return File_Close(stream);
}
