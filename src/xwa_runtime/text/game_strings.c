#include "xwa_runtime/text/game_strings.h"

#include "xwa/assets/file_io.h"
#include "xwa/assets/linez.h"
#include "xwa/assets/model_def.h"
#include "xwa/assets/string_table.h"
#include "xwa/util/memory.h"

#include <stddef.h>
#include <string.h>

#define STRING_DATA_TAG "STRINGDATA"

/* The messages that the port adds after the stock table, in the order of their
   ids, in English. The first byte is the pane type. */
static const char* const s_addedInFlightMessages[XWA_IN_FLIGHT_MESSAGE_COUNT - 538] = {
	"\003Landing Gears opening",
	"\003Landing Gears closing",
	"\003Landing Gears have reached [open] position",
	"\003Landing Gears have reached [closed] position",
	"\003Your craft is not equipped with [Landing Gears]",
	"\003[Landing Gears] are already opening or closing",
	"\003Close [Landing Gear] before engaging [S-Foils]",
	"\003[S-Foils] are already opening or closing",
	"\003Close [S-Foils] before engaging [Landing Gears]",
	"\003Cannons cannot fire with S-Foils closed or Landing Gears opened",
};

static char* s_buffer;
static int s_bufferSize;
static int s_bufferUsed;
static int s_loadFailed;

/* The craft record of one of the 221 species. The last three are the
   accelerator rings. */
static int GameStrings_GetModelDefIndexForSpeciesRecord(int index) {
	if (index <= 217) {
		return index;
	}

	return index == 220 ? 234 : index + 5;
}

static int GameStrings_ReadStringRecord(XwaFile* stream, char* buffer, size_t bufferSize) {
	size_t length;

	while (File_ReadLine(stream, buffer, bufferSize)) {
		if (buffer[0] == '/' && buffer[1] == '/') {
			continue;
		}

		length = strlen(buffer);
		while (length > 0 && (buffer[length - 1] == '\n' || buffer[length - 1] == '\r')) {
			buffer[--length] = '\0';
		}

		return 1;
	}

	return 0;
}

static char* GameStrings_CopyToStringData(const char* text) {
	size_t length = strlen(text) + 1;
	char* destination;

	if (s_bufferUsed + (int)length > s_bufferSize) {
		s_loadFailed = 1;
		return NULL;
	}

	destination = s_buffer + s_bufferUsed;
	memcpy(destination, text, length);
	s_bufferUsed += (int)length;
	return destination;
}

static char* GameStrings_ReadResolvedString(XwaFile* stream) {
	char line[1024];
	char* stored;

	if (!GameStrings_ReadStringRecord(stream, line, sizeof(line))) {
		s_loadFailed = 1;
		return NULL;
	}

	stored = GameStrings_CopyToStringData(line);
	if (stored == NULL) {
		return NULL;
	}

	return Linez_ResolveString(stored);
}

static __inline int GameStrings_StoreTable(XwaFile* stream, char** table, size_t count) {
	size_t i;

	for (i = 0; i < count; ++i) {
		table[i] = GameStrings_ReadResolvedString(stream);
		if (table[i] == NULL) {
			return 0;
		}
	}

	return 1;
}

static int GameStrings_StoreGoalConditionTable(XwaFile* stream, char** table) {
	int row;

	for (row = 0; row < XWA_GOAL_CONDITION_COUNT; ++row) {
		int variantCount = g_goalConditionTextVariantCount[row % 47];
		int column;

		for (column = 0; column < variantCount; ++column) {
			table[row * XWA_GOAL_CONDITION_TEXT_SLOTS + column] = GameStrings_ReadResolvedString(stream);
			if (table[row * XWA_GOAL_CONDITION_TEXT_SLOTS + column] == NULL) {
				return 0;
			}
		}
	}

	return 1;
}

static void GameStrings_DecodeInFlightMessage(char* text) {
	char* read = text;
	char* write = text;

	while (*read != '\0') {
		if (*read == '\\' && read[1] != '\0' && read[2] != '\0') {
			if (read[1] == '0') {
				*write++ = (char)(read[2] - '0');
			} else {
				*write++ = (char)(read[2] - 40);
			}

			read += 3;
		} else {
			*write++ = *read++;
		}
	}

	*write = '\0';
}

static int GameStrings_StoreInFlightMessages(XwaFile* stream) {
	size_t i;

	for (i = 0; i < 538; ++i) {
		char line[1024];
		char* resolved;
		char* stored;

		if (!GameStrings_ReadStringRecord(stream, line, sizeof(line))) {
			s_loadFailed = 1;
			return 0;
		}

		resolved = Linez_ResolveString(line);
		GameStrings_DecodeInFlightMessage(resolved);
		stored = GameStrings_CopyToStringData(resolved);
		if (stored == NULL) {
			return 0;
		}

		g_strInFlightMessages[i] = stored;
	}
	for (i = 538; i < XWA_IN_FLIGHT_MESSAGE_COUNT; ++i) {
		g_strInFlightMessages[i] = (char*)s_addedInFlightMessages[i - 538];
	}

	return 1;
}

static int GameStrings_StoreWarheadNames(XwaFile* stream) {
	int i;

	for (i = 0; i <= 15; ++i) {
		char* resolved = GameStrings_ReadResolvedString(stream);
		if (resolved == NULL) {
			return 0;
		}

		if (i == 13) {
			g_strWarheadUnknown = resolved;
		} else if (i == 14) {
			g_strWarheadSurvivors = resolved;
		} else {
			g_strWarheadNames[i] = resolved;
		}
	}

	return 1;
}

static int GameStrings_StoreWarheadNamesPlural(XwaFile* stream) {
	int i;

	for (i = 0; i <= 15; ++i) {
		char* resolved = GameStrings_ReadResolvedString(stream);
		if (resolved == NULL) {
			return 0;
		}

		if (i != 13 && i != 14) {
			g_strWarheadNamesPlural[i] = resolved;
		}
	}

	return 1;
}

static int GameStrings_StoreSpeciesLongNames(XwaFile* stream) {
	int i;

	for (i = 0; i <= 221; ++i) {
		char* resolved = GameStrings_ReadResolvedString(stream);
		if (resolved == NULL) {
			return 0;
		}

		if (i < 221) {
			switch (resolved[0]) {
				case 'm':
					g_craftGender[i] = 0;
					break;
				case 'f':
					g_craftGender[i] = 1;
					break;
				case 'n':
					g_craftGender[i] = 2;
					break;
				default:
					s_loadFailed = 1;
					return 0;
			}

			g_modelDefs[GameStrings_GetModelDefIndexForSpeciesRecord(i)].longName = resolved + 2;
		}
	}

	return 1;
}

static int GameStrings_StoreSpeciesPluralNames(XwaFile* stream) {
	int i;

	for (i = 0; i <= 221; ++i) {
		char* resolved = GameStrings_ReadResolvedString(stream);
		if (resolved == NULL) {
			return 0;
		}

		if (i < 221) {
			g_strSpeciesNamesPlural[GameStrings_GetModelDefIndexForSpeciesRecord(i)] = resolved;
		}
	}

	return 1;
}

static int GameStrings_StoreDefaultModelName(XwaFile* stream) {
	char* name;
	int i;

	name = GameStrings_ReadResolvedString(stream);
	if (name == NULL) {
		return 0;
	}

	for (i = 0; i < XWA_MODEL_DEF_COUNT; ++i) {
		g_modelDefs[i].shortName = name;
	}

	return 1;
}

static int GameStrings_StoreSpeciesNames(XwaFile* stream) {
	int i;

	for (i = 0; i <= 221; ++i) {
		char* resolved = GameStrings_ReadResolvedString(stream);
		if (resolved == NULL) {
			return 0;
		}

		if (i < 221) {
			g_modelDefs[GameStrings_GetModelDefIndexForSpeciesRecord(i)].shortName = resolved;
		}
	}

	return 1;
}

static int GameStrings_HasCraftGender(char gender) {
	int i;

	for (i = 0; i < 221; ++i) {
		if (g_craftGender[i] == gender) {
			return 1;
		}
	}

	return 0;
}

static int GameStrings_AllocStringData(XwaFile* stream) {
	int fileSize = File_GetSize(stream);

	if (fileSize > 0x7d00) {
		Memory_FreeHandle(STRING_DATA_TAG, g_stringDataHandle);
		g_stringDataHandle = Memory_AllocHandle(STRING_DATA_TAG, (size_t)fileSize + 10000);
		if (g_stringDataHandle == 0) {
			return 0;
		}
	}

	s_buffer = (char*)Memory_LockHandle(g_stringDataHandle);
	if (s_buffer == NULL) {
		return 0;
	}

	s_bufferSize = Memory_GetHandleSize(g_stringDataHandle);
	s_bufferUsed = 0;
	return 1;
}

int XwaGameStrings_Load(void) {
	XwaFile* stream;

	s_loadFailed = 0;
	memset(g_craftGender, 0, sizeof(g_craftGender));

	stream = File_Open(AERON_VFS_ROOT_ASSET, "strings.txt", "r");
	if (stream == NULL) {
		return 2;
	}

	if (!GameStrings_AllocStringData(stream)) {
		File_Close(stream);
		return 2;
	}

	File_Seek(stream, 0, SEEK_SET);

	if (!GameStrings_StoreTable(stream, g_strDamageSystemNames, 12) ||
		!GameStrings_StoreTable(stream, g_strFileErrorMessages, 5) ||
		!GameStrings_StoreTable(stream, g_strDiskIoMessages, 43)) {
		File_Close(stream);
		return 2;
	}

	g_strGoalEscape[0] = GameStrings_ReadResolvedString(stream);
	if (g_strGoalEscape[0] == NULL || !GameStrings_StoreGoalConditionTable(stream, g_strGoalCondMasculine) ||
		!GameStrings_StoreTable(stream, g_strPercentages, 15) ||
		!GameStrings_StoreTable(stream, g_strOperators, 3) ||
		!GameStrings_StoreTable(stream, g_strGoalTitles, 10) ||
		!GameStrings_StoreTable(stream, g_strConjunctions, 9) ||
		!GameStrings_StoreTable(stream, g_strSides, 4) ||
		!GameStrings_StoreTable(stream, g_strShipFamily, 8) ||
		!GameStrings_StoreTable(stream, g_strShipGenus, 17) ||
		!GameStrings_StoreTable(stream, g_strMapStrings, 17) || !GameStrings_StoreInFlightMessages(stream) ||
		!GameStrings_StoreTable(stream, g_strPanelStrings, PANEL_STRING_COUNT) ||
		!GameStrings_StoreTable(stream, g_strFilmCommands, 11) ||
		!GameStrings_StoreTable(stream, g_strFilmOptions, 15) ||
		!GameStrings_StoreTable(stream, g_strWaypointStrings, 15) ||
		!GameStrings_StoreTable(stream, g_strComponentStrings, 34) ||
		!GameStrings_StoreTable(stream, g_strOverlayStrings, 42) ||
		!GameStrings_StoreTable(stream, g_strThreatStrings, 5) ||
		!GameStrings_StoreTable(stream, g_strStatusStrings, 10) || !GameStrings_StoreWarheadNames(stream) ||
		!GameStrings_StoreTable(stream, g_strBuoyNames, 14) || !GameStrings_StoreSpeciesLongNames(stream) ||
		!GameStrings_StoreSpeciesPluralNames(stream) || !GameStrings_StoreDefaultModelName(stream) ||
		!GameStrings_StoreSpeciesNames(stream) || !GameStrings_StoreTable(stream, g_strWingmanCommands, 11) ||
		!GameStrings_StoreTable(stream, g_strFlightCmdMainMenu, 10) ||
		!GameStrings_StoreTable(stream, g_strFlightCmdSubMenu, 5) ||
		!GameStrings_StoreTable(stream, g_strFlightCmdMenuItems, 7) ||
		!GameStrings_StoreTable(stream, g_strFlightCmdSubMenuItems, 27) ||
		!GameStrings_StoreTable(stream, g_strMfdStrings, MFD_STRING_COUNT) ||
		!GameStrings_StoreTable(stream, g_strConsoleStrings, 2) ||
		!GameStrings_StoreTable(stream, g_strProvingGroundDescs, 64) ||
		!GameStrings_StoreTable(stream, g_strHangarMenuTitles, HANGAR_MENU_TITLE_COUNT) ||
		!GameStrings_StoreTable(stream, g_strHangarMenuItems, 50) ||
		!GameStrings_StoreTable(stream, g_strHangarMiscStrings, HANGAR_MISC_COUNT) ||
		!GameStrings_StoreWarheadNamesPlural(stream) ||
		!GameStrings_StoreTable(stream, g_strYardStrings, 19) ||
		!GameStrings_StoreTable(stream, g_strDiStrings, 12)) {
		File_Close(stream);
		return 2;
	}

	/* The original reads these tables only for the genders that the long names
	   use. A mod can set a craft's gender after the load, so both are read
	   whenever the file has them. A missing table is an error only when a craft
	   needs it; otherwise it stays empty. */
	{
		const int loadFailed = s_loadFailed;
		const int hasFeminine = GameStrings_StoreGoalConditionTable(stream, g_strGoalCondFeminine);
		const int hasNeutered =
			hasFeminine && GameStrings_StoreGoalConditionTable(stream, g_strGoalCondNeutered);

		if ((!hasFeminine && GameStrings_HasCraftGender(1)) ||
			(!hasNeutered && GameStrings_HasCraftGender(2))) {
			File_Close(stream);
			return 2;
		}
		if (!hasFeminine) {
			memset(g_strGoalCondFeminine, 0, sizeof(g_strGoalCondFeminine));
		}
		if (!hasNeutered) {
			memset(g_strGoalCondNeutered, 0, sizeof(g_strGoalCondNeutered));
			s_loadFailed = loadFailed;
		}
	}

	if (s_loadFailed) {
		File_Close(stream);
		return 2;
	}

	return File_Close(stream);
}
