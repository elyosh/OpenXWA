#include "xwa/assets/string_table.h"

#include "xwa/assets/file_io.h"
#include "xwa/assets/linez.h"
#include "xwa/assets/model_def.h"
#include "xwa/flight/fediskio.h"

#include <stdio.h>
#include <string.h>

#define STRING_DATA_TAG "STRINGDATA"

#ifndef XWA_MODERN
__declspec(dllimport) void __stdcall OutputDebugStringA(const char* outputString);
#endif

// GLOBAL: XWA 0x5B4AB0
const unsigned char g_goalConditionTextVariantCount[47] = {
	1, 14, 14, 14, 14, 14, 14, 14, 14, 1, 1, 1, 14, 1, 1, 1, 1, 1, 1, 14, 1,  1,  1,  1,
	1, 1,  1,  1,  1,  1,  1,  1,  1,  1, 1, 1, 1,  1, 1, 1, 1, 1, 1, 14, 14, 14, 14,
};

// GLOBAL: XWA 0x808112
MemoryHandle g_stringDataHandle = 0;

// GLOBAL: XWA 0x9E9680
char* g_strDamageSystemNames[12];
// GLOBAL: XWA 0x91B240
char* g_strFileErrorMessages[5];
// GLOBAL: XWA 0x91AFE0
char* g_strDiskIoMessages[43];
// GLOBAL: XWA 0x9CF628
char* g_strPressSpaceBar;
// GLOBAL: XWA 0x9CC920
char* g_strGoalCondMasculine[XWA_GOAL_CONDITION_TEXT_COUNT];
// GLOBAL: XWA 0x9C70A0
char* g_strGoalCondFeminine[XWA_GOAL_CONDITION_TEXT_COUNT];
// GLOBAL: XWA 0x9C9D00
char* g_strGoalCondNeutered[XWA_GOAL_CONDITION_TEXT_COUNT];
// GLOBAL: XWA 0x9CF540
char* g_strPercentages[15];
// GLOBAL: XWA 0x9C9CB0
char* g_strOperators[3];
// GLOBAL: XWA 0x9C9CC0
char* g_strGoalTitles[10];
// GLOBAL: XWA 0x9CF600
char* g_strConjunctions[9];
// GLOBAL: XWA 0x9CF720
char* g_strSides[4];
// GLOBAL: XWA 0x9CF580
char* g_strShipFamily[8];
// GLOBAL: XWA 0x9CF5A0
char* g_strShipGenus[17];
// GLOBAL: XWA 0x9AFE80
char* g_strMapStrings[17];
#ifdef XWA_MODERN
char* g_strInFlightMessages[XWA_IN_FLIGHT_MESSAGE_COUNT];
#else
// GLOBAL: XWA 0x9B6400
char* g_strInFlightMessages[538];
#endif
// GLOBAL: XWA 0x91B2A0
char* g_strPanelStrings[PANEL_STRING_COUNT];
// GLOBAL: XWA 0x91AF60
char* g_strFilmCommands[11];
// GLOBAL: XWA 0x91B120
char* g_strFilmOptions[15];
// GLOBAL: XWA 0x91B0A0
char* g_strWaypointStrings[15];
// GLOBAL: XWA 0x91B160
char* g_strComponentStrings[34];
// GLOBAL: XWA 0x91B320
char* g_strOverlayStrings[42];
// GLOBAL: XWA 0x91AF00
char* g_strThreatStrings[5];
// GLOBAL: XWA 0x91B200
char* g_strStatusStrings[10];
// GLOBAL: XWA 0x91B260
char* g_strWarheadNames[16];
// GLOBAL: XWA 0x91AF14
char* g_strWarheadUnknown;
// GLOBAL: XWA 0x9EA994
char* g_strWarheadSurvivors;
// GLOBAL: XWA 0x91AF20
char* g_strBuoyNames[14];
// GLOBAL: XWA 0x91B4C0
char* g_strSpeciesNamesPlural[XWA_SPECIES_NAME_PLURAL_COUNT];
// GLOBAL: XWA 0x91AFA0
char* g_strWingmanCommands[11];
// GLOBAL: XWA 0x9AF020
char* g_strFlightCmdMainMenu[10];
// GLOBAL: XWA 0x9AF160
char* g_strFlightCmdSubMenu[5];
// GLOBAL: XWA 0x9AF140
char* g_strFlightCmdMenuItems[7];
// GLOBAL: XWA 0x9AEFA0
char* g_strFlightCmdSubMenuItems[27];
// GLOBAL: XWA 0x9EA9A0
char* g_strMfdStrings[MFD_STRING_COUNT];
// GLOBAL: XWA 0x9EA408
char* g_strConsoleStrings[2];
// GLOBAL: XWA 0x9C6E60
char* g_strProvingGroundDescs[64];
// GLOBAL: XWA 0x9C6F80
char* g_strHangarMenuTitles[HANGAR_MENU_TITLE_COUNT];
// GLOBAL: XWA 0x9C6FC0
char* g_strHangarMenuItems[50];
// GLOBAL: XWA 0x9C6D60
char* g_strHangarMiscStrings[HANGAR_MISC_COUNT];
// GLOBAL: XWA 0x91B0E0
char* g_strWarheadNamesPlural[16];
// GLOBAL: XWA 0x9EA920
char* g_strYardStrings[19];
// GLOBAL: XWA 0x9E94E0
char* g_strDiStrings[12];
// GLOBAL: XWA 0x9CF640
unsigned char g_craftGender[XWA_CRAFT_GENDER_COUNT];

#ifndef XWA_MODERN
/* The port uses XwaGameStrings_Load instead. */
// FUNCTION: XWA 0x4E4F00
void StringTable_LoadGameStrings(void) {
	XwaFile* stream;
	char* dest;
	char* name;
	unsigned int length;
	int i;
	int j;
	int found;
	int textLength;
	char* read;
	char* write;
	char line[1024];

	File_OpenGlobalStream("strings.txt", "r", 1, 0);
	stream = g_stream;
	if (stream == NULL) {
		fclose((FILE*)stream);
		FeDiskIo_FatalError(2);
		return;
	}

	fseek((FILE*)stream, 0, SEEK_END);
	length = ftell((FILE*)stream);
	if (length > 32000) {
		Memory_FreeHandle(STRING_DATA_TAG, g_stringDataHandle);
		g_stringDataHandle = Memory_AllocHandle(STRING_DATA_TAG, length + 10000);
		if (g_stringDataHandle == 0) {
			FeDiskIo_FatalError(0);
		}
	}
	dest = (char*)Memory_LockHandle(g_stringDataHandle);
	fseek((FILE*)stream, 0, SEEK_SET);
	if (ftell((FILE*)stream) != 0) {
		fclose((FILE*)stream);
		File_OpenGlobalStream("strings.txt", "r", 1, 0);
		stream = g_stream;
		if (stream == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
	}

	for (i = 0; i <= 11; ++i) {
		length = -1;
		while (fgets(line, 1024, (FILE*)stream) != NULL) {
			line[1023] = '\0';
			if (line[0] != '/' || line[1] != '/') {
				length = strlen(line);
				if (line[length - 1] == '\n') {
					line[length - 1] = '\0';
					--length;
				}
				break;
			}
		}
		if (length == -1) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		memcpy(dest, line, length + 1);
		g_strDamageSystemNames[i] = Linez_ResolveString(dest);
		dest += length + 1;
	}

	for (i = 0; i <= 4;) {
		if (fgets(line, 1023, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strFileErrorMessages[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 42;) {
		if (fgets(line, 1023, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strDiskIoMessages[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i < 1;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strPressSpaceBar = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i < XWA_GOAL_CONDITION_COUNT; ++i) {
		for (j = 0; j < g_goalConditionTextVariantCount[i % 47];) {
			if (fgets(line, 1024, (FILE*)stream) == NULL) {
				fclose((FILE*)stream);
				FeDiskIo_FatalError(2);
				return;
			}
			line[1023] = '\0';
			if (line[0] != '/' || line[1] != '/') {
				length = strlen(line);
				if (line[length - 1] == '\n') {
					line[length - 1] = '\0';
					--length;
				}
				memcpy(dest, line, length + 1);
				g_strGoalCondMasculine[i * XWA_GOAL_CONDITION_TEXT_SLOTS + j] = Linez_ResolveString(dest);
				dest += length + 1;
				++j;
			}
		}
	}

	for (i = 0; i <= 14;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strPercentages[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 2;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strOperators[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 9;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strGoalTitles[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 8;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strConjunctions[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 3;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strSides[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 7;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strShipFamily[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 16;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strShipGenus[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 16;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strMapStrings[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 537;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
			}
			g_strInFlightMessages[i] = Linez_ResolveString(line);

			/* Replace each "\\xy" by one character. */
			read = g_strInFlightMessages[i];
			write = g_strInFlightMessages[i];
			textLength = strlen(g_strInFlightMessages[i]);
			for (j = 0; j < textLength;) {
				if (*read == '\\') {
					if (read[1] == '0') {
						*write++ = read[2] - '0';
						read += 3;
						j += 3;
					} else {
						*write++ = read[2] - 40;
						read += 3;
						j += 3;
					}
				} else {
					*write++ = *read++;
					++j;
				}
			}
			*write = '\0';

			length = strlen(g_strInFlightMessages[i]);
			memcpy(dest, g_strInFlightMessages[i], length + 1);
			g_strInFlightMessages[i] = dest;
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= PANEL_STRING_LAST_STRING;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strPanelStrings[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 10;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strFilmCommands[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 14;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strFilmOptions[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 14;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strWaypointStrings[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 33;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strComponentStrings[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 41;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strOverlayStrings[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 4;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strThreatStrings[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 9;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strStatusStrings[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 15;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			if (i == 13) {
				memcpy(dest, line, length + 1);
				g_strWarheadUnknown = Linez_ResolveString(dest);
				dest += length + 1;
				++i;
			} else if (i == 14) {
				memcpy(dest, line, length + 1);
				g_strWarheadSurvivors = Linez_ResolveString(dest);
				dest += length + 1;
				++i;
			} else {
				memcpy(dest, line, length + 1);
				g_strWarheadNames[i] = Linez_ResolveString(dest);
				dest += length + 1;
				++i;
			}
		}
	}

	for (i = 0; i <= 13;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strBuoyNames[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	/* The last three species are the accelerator rings. Their craft records are 223, 224 and 234. */
	for (i = 0; i <= 221;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			name = Linez_ResolveString(dest);
			if (i < 221) {
				if (i <= 217) {
					g_modelDefs[i].longName = name + 2;
				} else if (i == 218 || i == 219) {
					g_modelDefs[i + 5].longName = name + 2;
				} else {
					g_modelDefs[i + 14].longName = name + 2;
				}
				if (name[0] == 'm') {
					g_craftGender[i] = 0;
				} else if (name[0] == 'f') {
					g_craftGender[i] = 1;
				} else if (name[0] == 'n') {
					g_craftGender[i] = 2;
				} else {
					OutputDebugStringA(
						"ERROR:  Gender was not specified in strings.txt for a species longname!\n");
					FeDiskIo_FatalError(3);
				}
			}
			dest += length + 1;
			++i;
		}
	}

	/* Record 234 is past the end of g_strSpeciesNamesPlural and lands in g_soundDefs[0].name. */
	for (i = 0; i <= 221;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			if (i < 221) {
				name = Linez_ResolveString(dest);
				if (i <= 217) {
					g_strSpeciesNamesPlural[i] = name;
				} else if (i == 218 || i == 219) {
					g_strSpeciesNamesPlural[i + 5] = name;
				} else {
					g_strSpeciesNamesPlural[i + 14] = name;
				}
			}
			dest += length + 1;
			++i;
		}
	}

	i = 0;
	while (i == 0) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			name = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}
	for (i = 0; i < XWA_MODEL_DEF_COUNT; ++i) {
		g_modelDefs[i].shortName = name;
	}

	for (i = 0; i <= 221;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			name = Linez_ResolveString(dest);
			if (i < 221) {
				if (i <= 217) {
					g_modelDefs[i].shortName = name;
				} else if (i == 218 || i == 219) {
					g_modelDefs[i + 5].shortName = name;
				} else {
					g_modelDefs[i + 14].shortName = name;
				}
			}
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 10;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strWingmanCommands[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i < 10;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strFlightCmdMainMenu[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i < 5;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strFlightCmdSubMenu[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i < 7;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strFlightCmdMenuItems[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i < 27;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strFlightCmdSubMenuItems[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= MFD_STRING_LAST_STRING;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strMfdStrings[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 1;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strConsoleStrings[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i < 8; ++i) {
		for (j = 0; j < 8;) {
			if (fgets(line, 1024, (FILE*)stream) == NULL) {
				fclose((FILE*)stream);
				FeDiskIo_FatalError(2);
				return;
			}
			line[1023] = '\0';
			if (line[0] != '/' || line[1] != '/') {
				length = strlen(line);
				if (line[length - 1] == '\n') {
					line[length - 1] = '\0';
					--length;
				}
				memcpy(dest, line, length + 1);
				g_strProvingGroundDescs[i * 8 + j] = Linez_ResolveString(dest);
				dest += length + 1;
				++j;
			}
		}
	}

	for (i = 0; i <= 11;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strHangarMenuTitles[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i < 5; ++i) {
		for (j = 0; j < 10;) {
			if (fgets(line, 1024, (FILE*)stream) == NULL) {
				fclose((FILE*)stream);
				FeDiskIo_FatalError(2);
				return;
			}
			line[1023] = '\0';
			if (line[0] != '/' || line[1] != '/') {
				length = strlen(line);
				if (line[length - 1] == '\n') {
					line[length - 1] = '\0';
					--length;
				}
				memcpy(dest, line, length + 1);
				g_strHangarMenuItems[i * 10 + j] = Linez_ResolveString(dest);
				dest += length + 1;
				++j;
			}
		}
	}

	for (i = 0; i <= HANGAR_MISC_LAST_STRING;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strHangarMiscStrings[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 15;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			if (i == 13) {
				memcpy(dest, line, length + 1);
				Linez_ResolveString(dest);
				dest += length + 1;
				++i;
			} else if (i == 14) {
				memcpy(dest, line, length + 1);
				Linez_ResolveString(dest);
				dest += length + 1;
				++i;
			} else {
				memcpy(dest, line, length + 1);
				g_strWarheadNamesPlural[i] = Linez_ResolveString(dest);
				dest += length + 1;
				++i;
			}
		}
	}

	for (i = 0; i <= 18;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strYardStrings[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	for (i = 0; i <= 11;) {
		if (fgets(line, 1024, (FILE*)stream) == NULL) {
			fclose((FILE*)stream);
			FeDiskIo_FatalError(2);
			return;
		}
		line[1023] = '\0';
		if (line[0] != '/' || line[1] != '/') {
			length = strlen(line);
			if (line[length - 1] == '\n') {
				line[length - 1] = '\0';
				--length;
			}
			memcpy(dest, line, length + 1);
			g_strDiStrings[i] = Linez_ResolveString(dest);
			dest += length + 1;
			++i;
		}
	}

	found = 0;
	for (i = 0; i < 221; ++i) {
		if (g_craftGender[i] == 1) {
			found = 1;
			break;
		}
	}
	if (found) {
		for (i = 0; i < XWA_GOAL_CONDITION_COUNT; ++i) {
			for (j = 0; j < g_goalConditionTextVariantCount[i % 47];) {
				if (fgets(line, 1024, (FILE*)stream) == NULL) {
					fclose((FILE*)stream);
					FeDiskIo_FatalError(2);
					return;
				}
				line[1023] = '\0';
				if (line[0] != '/' || line[1] != '/') {
					length = strlen(line);
					if (line[length - 1] == '\n') {
						line[length - 1] = '\0';
						--length;
					}
					memcpy(dest, line, length + 1);
					g_strGoalCondFeminine[i * XWA_GOAL_CONDITION_TEXT_SLOTS + j] = Linez_ResolveString(dest);
					dest += length + 1;
					++j;
				}
			}
		}
	}

	found = 0;
	for (i = 0; i < 221; ++i) {
		if (g_craftGender[i] == 2) {
			found = 1;
			break;
		}
	}
	if (found) {
		for (i = 0; i < XWA_GOAL_CONDITION_COUNT; ++i) {
			for (j = 0; j < g_goalConditionTextVariantCount[i % 47];) {
				if (fgets(line, 1024, (FILE*)stream) == NULL) {
					fclose((FILE*)stream);
					FeDiskIo_FatalError(2);
					return;
				}
				line[1023] = '\0';
				if (line[0] != '/' || line[1] != '/') {
					length = strlen(line);
					if (line[length - 1] == '\n') {
						line[length - 1] = '\0';
						--length;
					}
					memcpy(dest, line, length + 1);
					g_strGoalCondNeutered[i * XWA_GOAL_CONDITION_TEXT_SLOTS + j] = Linez_ResolveString(dest);
					dest += length + 1;
					++j;
				}
			}
		}
	}

	fclose((FILE*)stream);
}
#endif
