#include "xwa_runtime/text/tech_specs.h"

#include "aeron/log.h"
#include "xwa/frontend/frontend_scratch.h"
#include "xwa_runtime/text/text_overrides.h"

#include <stdio.h>
#include <string.h>

int XwaTechSpecs_ReadLine(XwaFile* stream, int entryIndex, int fieldIndex) {
	static const char* const fieldIds[5] = { "NAME", "MANU", "SIDE", "DESC", "CREW" };
	char line[1024];

	if (!File_ReadLine(stream, line, sizeof(line))) {
		snprintf(line, sizeof(line), "!SPEC_%d_%s!", entryIndex + 1, fieldIds[fieldIndex]);
		if (XwaText_Find(line + 1) == NULL) {
			Aeron_LogError("xwa.assets",
						   "Short tech library spec text table 'specdesc.txt' at entry %d field %d",
						   entryIndex, fieldIndex);
			return 0;
		}
	}
	/* The original reads up to 1023 characters into its 256-byte buffer. */
	snprintf(g_frontendScratchBuffer, sizeof(g_frontendScratchBuffer), "%s", line);
	return 1;
}

static void XwaTechSpecs_AppendBounded(char* dest, size_t destSize, const char* source) {
	size_t length;

	if (destSize == 0) {
		return;
	}
	length = strlen(dest);
	if (length + 1 >= destSize) {
		return;
	}
	strncat(dest, source, destSize - length - 1);
}

void XwaTechSpecs_FormatCrewText(char* dest, size_t destSize, const char* source) {
	char word[128];
	size_t wordLen;
	size_t i;

	if (destSize == 0) {
		return;
	}

	dest[0] = '\0';
	memset(word, 0, sizeof(word));
	wordLen = 0;
	for (i = 0; source[i] != '\0'; ++i) {
		char c = source[i];

		if (c == ' ') {
			XwaTechSpecs_AppendBounded(dest, destSize, word);
			memset(word, 0, sizeof(word));
			word[0] = c;
			wordLen = 1;
		} else {
			if (c == ':') {
				if (wordLen + 3 < sizeof(word)) {
					memmove(&word[1], word, wordLen);
					word[0] = 4;
					word[wordLen + 1] = c;
					word[wordLen + 2] = 1;
					wordLen += 3;
				}
			} else if (wordLen + 1 < sizeof(word)) {
				word[wordLen] = c;
				++wordLen;
			}
		}
	}
	XwaTechSpecs_AppendBounded(dest, destSize, word);
}
