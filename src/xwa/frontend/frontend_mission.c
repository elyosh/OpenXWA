// FLAGS: XWA /O2 /G6

#include "xwa/frontend/frontend_mission.h"

#include "aeron/aeron.h"
#include "aeron/log.h"

#include "xwa/assets/file_io.h"
#include "xwa/assets/linez.h"
#include "xwa/assets/ship_list.h"
#include "xwa/assets/string_table.h"
#include "xwa/assets/ui_string.h"
#include "xwa/config/game_config.h"
#include "xwa/frontend/briefing_script.h"
#include "xwa/frontend/frontend_draw.h"
#include "xwa/frontend/frontend_mission_session.h"
#include "xwa/frontend/frontend_net.h"
#include "xwa/frontend/frontend_resources.h"
#include "xwa/frontend/frontend_string.h"
#include "xwa/frontend/mission_briefing.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/frontend/net_transport.h"
#include "xwa/frontend/skirmish.h"
#include "xwa/util/memory.h"
#ifdef XWA_MODERN
#include "xwa_runtime/models/craft_names.h"
#include "xwa_runtime/models/mission_backdrops.h"
#include "xwa_runtime/models/mission_file.h"
#include "xwa_runtime/models/mission_settings.h"
#include "xwa_runtime/models/model_swaps.h"
#include "xwa_runtime/models/object_profiles.h"
#include "xwa_runtime/models/skins.h"
#endif

#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum {
	FRONTEND_MISSION_FORMAT_V17 = 17,
	FRONTEND_MISSION_FORMAT_V18 = 18,
	FRONTEND_MISSION_HEADER_SIZE = 0x23EA,
	FRONTEND_MISSION_SKIRMISH_TEAM_NAME_BASE = STR_GAME_ONE,
	FRONTEND_MISSION_LOCALIZE_NAME_SIZE = 128,
	FRONTEND_MISSION_LOCALIZE_TEXT_SIZE = 4096,
	FRONTEND_MISSION_LOCALIZE_KEY_SIZE = 0x8000,
};

// FUNCTION: XWA 0x56BAB0
int FrontendMission_ConvertLegacyDelayValues(FrontendMission* mission) {
	unsigned int flightGroupIndex;
	int outerOrder;
	int innerOrder;
	unsigned int goalIndex;
	int teamIndex;
	int messageIndex;
	XwaFlightGroup* flightGroup;
	XwaOrder* order;

	flightGroup = mission->flightGroups;
	for (flightGroupIndex = 0; flightGroupIndex < (int16_t)mission->flightGroupCount; ++flightGroupIndex) {
		{
			for (outerOrder = 0; outerOrder < 4; ++outerOrder) {
				for (innerOrder = 0; innerOrder < 4; ++innerOrder) {
					order = &flightGroup->orders[outerOrder * 4 + innerOrder];
					switch (order->order) {
						case 1:
						case 0x0C:
						case 0x0D:
						case 0x0E:
						case 0x0F:
						case 0x11:
						case 0x12:
						case 0x13:
						case 0x14:
						case 0x16:
						case 0x17:
						case 0x18:
						case 0x19:
						case 0x1D:
						case 0x1F:
						case 0x20:
						case 0x21:
						case 0x22:
						case 0x23:
						case 0x24:
						case 0x2B:
						case 0x2C:
						case 0x2D:
						case 0x39:
						case 0x3A:
						case 0x3D:
							order->variable1 = Mission_ConvertLegacyDelayValue(order->variable1);
							break;
						case 0x2A:
							order->variable2 = Mission_ConvertLegacyDelayValue(order->variable2);
							break;
						case 0x10:
							order->variable1 = Mission_ConvertLegacyDelayValue(order->variable1);
							order->variable3 = Mission_ConvertLegacyDelayValue(order->variable3);
							break;
						default:
							break;
					}
				}
			}

			for (goalIndex = 0; goalIndex < 8; ++goalIndex) {
				flightGroup->fgGoals[goalIndex].payload.parameter =
					Mission_ConvertLegacyDelayValue(flightGroup->fgGoals[goalIndex].payload.parameter);
			}

			++flightGroup;
		}
	}

	for (teamIndex = 0; teamIndex < 10; ++teamIndex) {
		int globalGoalIndex;

		for (globalGoalIndex = 0; globalGoalIndex < 7; ++globalGoalIndex) {
			mission->globalGoals[teamIndex][globalGoalIndex].rawDelay =
				Mission_ConvertLegacyDelayValue(mission->globalGoals[teamIndex][globalGoalIndex].rawDelay);
		}

		for (goalIndex = 0; goalIndex < 3; ++goalIndex) {
			mission->teams[teamIndex].eomRawDelay[goalIndex] =
				Mission_ConvertLegacyDelayValue(mission->teams[teamIndex].eomRawDelay[goalIndex]);
		}
	}

	for (messageIndex = 0; messageIndex < 64; ++messageIndex) {
		mission->messages[messageIndex].rawDelay =
			Mission_ConvertLegacyDelayValue(mission->messages[messageIndex].rawDelay);
	}

	return 1;
}

// FUNCTION: XWA 0x566640
void FrontendMission_Reset(void) {
	char** briefingText;
	int i;

	g_briefingPlaybackActive = 1;
	g_unusedBriefingMissionResetWord = 0;
	g_briefingMapCenter.x = 0;
	g_briefingMapCenter.y = 0;
	g_briefingMapTargetCenter.x = 0;
	g_briefingMapTargetCenter.y = 0;
	g_briefingMapScale.x = 32;
	g_briefingMapScale.y = 32;
	g_briefingMapTargetScale.x = 32;
	g_briefingMapTargetScale.y = 32;
	g_briefingTeamIndex = 0;
	g_briefingLastNarratedTextBlockIdx = 0xFFFF;
	g_briefingTextPageNumber = 0;

	if (g_frontendMission != NULL) {
		memset(g_frontendMission, 0, sizeof(*g_frontendMission));
		g_frontendMission->flightGroupCount = 1;
		g_frontendMission->header.legacyAllWayShown = 0;
		g_frontendMission->header.legacyWinType = 1;
	}

	BriefingScript_InitDefaultScript();
	BriefingScript_ResetState();

	briefingText = g_frontendBriefingContent.mapLabelTexts;
	for (i = FRONTEND_BRIEFING_MAP_LABEL_COUNT; i != 0; --i) {
		if (*briefingText != NULL) {
			Mem_Free(*briefingText);
			*briefingText = NULL;
		}
		*briefingText = (char*)Mem_Alloc(FRONTEND_BRIEFING_MAP_LABEL_SIZE);
		++briefingText;
	}

	briefingText = g_frontendBriefingContent.textBlocks;
	for (i = FRONTEND_BRIEFING_TEXT_BLOCK_COUNT; i != 0; --i) {
		if (*briefingText != NULL) {
			Mem_Free(*briefingText);
			*briefingText = NULL;
		}
		*briefingText = (char*)Mem_Alloc(FRONTEND_BRIEFING_TEXT_BLOCK_SIZE);
		++briefingText;
	}

	memset(g_briefingTextSlotActive, 0, sizeof(g_briefingTextSlotActive));
	memset(g_briefingMapFgMarkers.active, 0, sizeof(g_briefingMapFgMarkers.active));
	memset(g_briefingMapLabels.active, 0, sizeof(g_briefingMapLabels.active));
	FrontendDraw_RectAssign(&g_briefingMapSourceRect, 0, 0, 510, 335);
}

// FUNCTION: XWA 0x566510
int FrontendMission_LoadForBriefing(void) {
	FrontendMission_Reset();
	FrontendMission_LoadCurrentMissionData();
#ifdef XWA_MODERN
	/* Read the briefing mission's object profile selections, skins and model
	   swaps, for the ship-info preview. The path is the one
	   FrontendMission_LoadCurrentMissionData opens. */
	if (g_missionList != NULL) {
		char missionPath[256];

		snprintf(missionPath, sizeof missionPath, "%s\\%s",
				 g_campaignDirNames[g_pilotData.missionDirectoryId],
				 g_missionList[g_selectedMissionListIndex].fileName);
		XwaObjectProfiles_LoadMission(missionPath,
									  g_frontendMission != NULL ? g_frontendMission->flightGroups : NULL,
									  sizeof g_frontendMission->flightGroups[0],
									  g_frontendMission != NULL ? g_frontendMission->flightGroupCount : 0);
		XwaSkins_LoadMission(missionPath);
		XwaModelSwaps_LoadMission(missionPath);
	}
#endif
	BriefingScript_ResetState();
	return 1;
}

// FUNCTION: XWA 0x56BEE0
int FrontendMission_Localize(FrontendMission* mission, FrontendBriefingContent* briefing, int teamIndex,
							 char* missionFileName) {
	char basename[FRONTEND_MISSION_LOCALIZE_NAME_SIZE];
	char key[FRONTEND_MISSION_LOCALIZE_KEY_SIZE];
	char saved[FRONTEND_MISSION_LOCALIZE_TEXT_SIZE];
	char segment[FRONTEND_MISSION_LOCALIZE_TEXT_SIZE];
	char* text;
	char* orderText;
	char useNamedKeys;
	char savedChar;
	int battleIndex;
	int missionIndex;
	int textIndex;
	int length;
	unsigned int cursor;
	unsigned int i;
	unsigned int j;

#ifdef XWA_MODERN
	if (mission != NULL) {
		XwaMissionFile_KeepFlightGroupNames(mission->flightGroups, sizeof mission->flightGroups[0],
											mission->flightGroupCount);
	}
#endif
	useNamedKeys = 0;
	if (!Linez_IsLoaded()) {
		return 0;
	}

	strcpy(basename, missionFileName);
	for (i = 0; i < strlen(basename); ++i) {
		if (basename[i] == '.') {
			basename[i] = '\0';
			break;
		}
	}

	sscanf(missionFileName, "%c%c%d%c%d", &key[0], &key[1], &battleIndex, &key[2], &missionIndex);
	if (key[1] != 'b' && key[1] != 'B') {
		useNamedKeys = 1;
	}

	if (mission != NULL) {
		text = mission->textTail.missionDescriptionText;
		if (text[0] != '\0') {
			strcpy(saved, text);
			for (cursor = 0; cursor < FRONTEND_MISSION_LOCALIZE_TEXT_SIZE; ++cursor) {
				if (saved[cursor] == '#' || saved[cursor] == '\0') {
					savedChar = saved[cursor];
					saved[cursor] = '\0';
					sprintf(key, "!%s_S00!", basename);
					strcat(key, saved);
					saved[cursor] = savedChar;
					strncpy(text, Linez_ResolveString(key), FRONTEND_MISSION_LOCALIZE_TEXT_SIZE);
					strcat(text, "#");
					break;
				}
			}
			if (cursor < FRONTEND_MISSION_LOCALIZE_TEXT_SIZE && saved[cursor] != '\0') {
				++cursor;
				textIndex = 1;
				while (1) {
					while (cursor < FRONTEND_MISSION_LOCALIZE_TEXT_SIZE && saved[cursor] == '$') {
						++cursor;
					}
					length = 0;
					while (cursor < FRONTEND_MISSION_LOCALIZE_TEXT_SIZE && saved[cursor] != '\0' &&
						   saved[cursor] != '$') {
						segment[length++] = saved[cursor++];
					}
					segment[length] = '\0';
					if (useNamedKeys) {
						sprintf(key, "!S_%s_%d!", basename, textIndex);
					} else {
						sprintf(key, "!S0%d0%d0%d!", (uint8_t)battleIndex, (uint8_t)missionIndex, textIndex);
					}
					strcat(key, segment);
					strcat(text, Linez_ResolveString(key));
					if (saved[cursor] == '\0' || cursor >= FRONTEND_MISSION_LOCALIZE_TEXT_SIZE) {
						break;
					}
					strcat(text, "$$");
					++textIndex;
				}
			}
		}

		text = mission->textTail.missionSuccessfulText;
		if (text[0] != '\0') {
			strcpy(saved, text);
			text[0] = '\0';
			cursor = 0;
			textIndex = 1;
			while (1) {
				while (cursor < FRONTEND_MISSION_LOCALIZE_TEXT_SIZE && saved[cursor] == '$') {
					++cursor;
				}
				length = 0;
				while (cursor < FRONTEND_MISSION_LOCALIZE_TEXT_SIZE && saved[cursor] != '\0' &&
					   saved[cursor] != '$') {
					segment[length++] = saved[cursor++];
				}
				segment[length] = '\0';
				if (useNamedKeys) {
					sprintf(key, "!W_%s_%d!", basename, textIndex);
				} else {
					sprintf(key, "!W0%d0%d0%d!", (uint8_t)battleIndex, (uint8_t)missionIndex, textIndex);
				}
				strcat(key, segment);
				strcat(text, Linez_ResolveString(key));
				if (saved[cursor] == '\0' || cursor >= FRONTEND_MISSION_LOCALIZE_TEXT_SIZE) {
					break;
				}
				strcat(text, "$$");
				++textIndex;
			}
		}

		text = mission->textTail.missionFailedText;
		if (text[0] != '\0') {
			memset(saved, 0, sizeof(saved));
			strcpy(saved, text);
			text[0] = '\0';
			for (i = 0; i < FRONTEND_MISSION_LOCALIZE_TEXT_SIZE; ++i) {
				if (saved[i] == '#') {
					saved[i] = '\0';
					break;
				}
			}
			cursor = 0;
			textIndex = 1;
			while (1) {
				while (cursor < FRONTEND_MISSION_LOCALIZE_TEXT_SIZE && saved[cursor] == '$') {
					++cursor;
				}
				length = 0;
				while (cursor < FRONTEND_MISSION_LOCALIZE_TEXT_SIZE && saved[cursor] != '\0' &&
					   saved[cursor] != '$') {
					segment[length++] = saved[cursor++];
				}
				segment[length] = '\0';
				if (useNamedKeys) {
					sprintf(key, "!L_%s_%d!", basename, textIndex);
				} else {
					sprintf(key, "!L0%d0%d0%d!", (uint8_t)battleIndex, (uint8_t)missionIndex, textIndex);
				}
				strcat(key, segment);
				strcat(text, Linez_ResolveString(key));
				if (saved[cursor] == '\0' || cursor >= FRONTEND_MISSION_LOCALIZE_TEXT_SIZE) {
					break;
				}
				strcat(text, "$$");
				++textIndex;
			}
			strcat(text, "#");
			++cursor;
			if (saved[cursor] != '\0') {
				while (cursor < FRONTEND_MISSION_LOCALIZE_TEXT_SIZE && saved[cursor] == '$') {
					++cursor;
				}
				sprintf(key, "!%s_L00!", basename);
				strcat(key, &saved[cursor]);
				strcat(text, Linez_ResolveString(key));
			}
		}

		for (i = 0; i < 64; ++i) {
			if (mission->messages[i].message[0] != '\0') {
				if (useNamedKeys) {
					sprintf(key, "!R_%s_%d!", basename, i + 1);
				} else {
					sprintf(key, "!R0%d0%d%2d!", (uint8_t)battleIndex, (uint8_t)missionIndex, i + 1);
				}
				if (key[6] == ' ') {
					key[6] = '0';
				}
				strcat(key, mission->messages[i].message);
				strncpy(mission->messages[i].message, Linez_ResolveString(key), 80);
				mission->messages[i].message[79] = '\0';
			}
		}

		for (i = 0; i < 10; ++i) {
			sprintf(key, "!%s_G%d!", basename, i + 1);
			strcat(key, mission->teams[i].name);
			strncpy(mission->teams[i].name, Linez_ResolveString(key), 16);
			mission->teams[i].name[15] = '\0';

			if (mission->teams[i].endOfMissionMessages[0][0] != '\0') {
				if (useNamedKeys) {
					sprintf(key, "!M_%s_%d!", basename, 1);
				} else {
					sprintf(key, "!M0%d0%d0%d!", (uint8_t)battleIndex, (uint8_t)missionIndex, 1);
				}
				strcat(key, mission->teams[i].endOfMissionMessages[0]);
				strncpy(mission->teams[i].endOfMissionMessages[0], Linez_ResolveString(key), 64);
				mission->teams[i].endOfMissionMessages[0][63] = '\0';
			}
			if (mission->teams[i].endOfMissionMessages[1][0] != '\0') {
				if (useNamedKeys) {
					sprintf(key, "!M_%s_%d!", basename, 2);
				} else {
					sprintf(key, "!M0%d0%d0%d!", (uint8_t)battleIndex, (uint8_t)missionIndex, 2);
				}
				strcat(key, mission->teams[i].endOfMissionMessages[1]);
				strncpy(mission->teams[i].endOfMissionMessages[1], Linez_ResolveString(key), 64);
				mission->teams[i].endOfMissionMessages[1][63] = '\0';
			}
			if (mission->teams[i].endOfMissionMessages[2][0] != '\0') {
				if (useNamedKeys) {
					sprintf(key, "!M_%s_%d!", basename, 3);
				} else {
					sprintf(key, "!M0%d0%d0%d!", (uint8_t)battleIndex, (uint8_t)missionIndex, 3);
				}
				strcat(key, mission->teams[i].endOfMissionMessages[2]);
				strncpy(mission->teams[i].endOfMissionMessages[2], Linez_ResolveString(key), 64);
				mission->teams[i].endOfMissionMessages[2][63] = '\0';
			}
			if (mission->teams[i].endOfMissionMessages[3][0] != '\0') {
				if (useNamedKeys) {
					sprintf(key, "!M_%s_%d!", basename, 4);
				} else {
					sprintf(key, "!M0%d0%d0%d!", (uint8_t)battleIndex, (uint8_t)missionIndex, 4);
				}
				strcat(key, mission->teams[i].endOfMissionMessages[3]);
				strncpy(mission->teams[i].endOfMissionMessages[3], Linez_ResolveString(key), 64);
				mission->teams[i].endOfMissionMessages[3][63] = '\0';
			}
			if (mission->teams[i].endOfMissionMessages[4][0] != '\0') {
				if (useNamedKeys) {
					sprintf(key, "!M_%s_%d!", basename, 5);
				} else {
					sprintf(key, "!M0%d0%d0%d!", (uint8_t)battleIndex, (uint8_t)missionIndex, 5);
				}
				strcat(key, mission->teams[i].endOfMissionMessages[4]);
				strncpy(mission->teams[i].endOfMissionMessages[4], Linez_ResolveString(key), 64);
				mission->teams[i].endOfMissionMessages[4][63] = '\0';
			}
			if (mission->teams[i].endOfMissionMessages[5][0] != '\0') {
				if (useNamedKeys) {
					sprintf(key, "!M_%s_%d!", basename, 6);
				} else {
					sprintf(key, "!M0%d0%d0%d!", (uint8_t)battleIndex, (uint8_t)missionIndex, 6);
				}
				strcat(key, mission->teams[i].endOfMissionMessages[5]);
				strncpy(mission->teams[i].endOfMissionMessages[5], Linez_ResolveString(key), 64);
				mission->teams[i].endOfMissionMessages[5][63] = '\0';
			}
		}

		for (i = 0; i < (unsigned int)mission->flightGroupCount; ++i) {
			text = mission->textTail.fgGoalStrings[i][0][0];
			for (j = 0; j < 24; ++j) {
				if (text[0] != '\0') {
					sprintf(key, "!%s_O%d_%d!", basename, i + 1, j + 1);
					strcat(key, text);
					strncpy(text, Linez_ResolveString(key), 64);
					text[63] = '\0';
				}
				text += 64;
			}
		}

		for (i = 0; i < 10; ++i) {
			text = mission->textTail.globalGoalStrings[i][0][0];
			for (j = 0; j < 84; ++j) {
				if (text[0] != '\0') {
					sprintf(key, "!%s_C%d_%d!", basename, i + 1, j + 1);
					strcat(key, text);
					strncpy(text, Linez_ResolveString(key), 64);
					text[63] = '\0';
				}
				text += 64;
			}
		}

		for (i = 0; i < 4; ++i) {
			if (mission->header.iffNames[i][0] != '\0') {
				sprintf(key, "!%s_N%d!", basename, i + 1);
				strcat(key, mission->header.iffNames[i]);
				strncpy(mission->header.iffNames[i], Linez_ResolveString(key), 20);
				mission->header.iffNames[i][19] = '\0';
			}
		}

		for (i = 0; i < 4; ++i) {
			if (mission->header.regions[i].name[0] != '\0') {
				sprintf(key, "!%s_I%d!", basename, i + 1);
				strcat(key, mission->header.regions[i].name);
				strncpy(mission->header.regions[i].name, Linez_ResolveString(key), 64);
				mission->header.regions[i].name[63] = '\0';
			}
		}

		for (i = 0; i < 32; ++i) {
			if (mission->header.globalGroups[i].name[0] != '\0') {
				sprintf(key, "!%s_S%d!", basename, i + 1);
				strcat(key, mission->header.globalGroups[i].name);
				strncpy(mission->header.globalGroups[i].name, Linez_ResolveString(key), 64);
				mission->header.globalGroups[i].name[63] = '\0';
			}
			if (mission->header.globalGroups[i].specialCargo[0] != '\0') {
				sprintf(key, "!%s_S%d!", basename, i + 1);
				strcat(key, mission->header.globalGroups[i].specialCargo);
				strncpy(mission->header.globalGroups[i].specialCargo, Linez_ResolveString(key), 20);
				mission->header.globalGroups[i].specialCargo[19] = '\0';
			}
		}

		for (i = 0; i < 40; ++i) {
			if (mission->header.globalUnits[i].name[0] != '\0') {
				sprintf(key, "!%s_S%d!", basename, i + 1);
				strcat(key, mission->header.globalUnits[i].name);
				strncpy(mission->header.globalUnits[i].name, Linez_ResolveString(key), 64);
				mission->header.globalUnits[i].name[63] = '\0';
			}
			if (mission->header.globalUnits[i].specialCargo[0] != '\0') {
				sprintf(key, "!%s_Q%d!", basename, i + 1);
				strcat(key, mission->header.globalUnits[i].specialCargo);
				strncpy(mission->header.globalUnits[i].specialCargo, Linez_ResolveString(key), 20);
				mission->header.globalUnits[i].specialCargo[19] = '\0';
			}
		}

		for (i = 0; i < 16; ++i) {
			if (mission->header.globalCargos[i].name[0] != '\0') {
				sprintf(key, "!%s_X%d!", basename, i + 1);
				strcat(key, mission->header.globalCargos[i].name);
				strncpy(mission->header.globalCargos[i].name, Linez_ResolveString(key), 64);
				mission->header.globalCargos[i].name[63] = '\0';
			}
		}

		for (i = 0; i < (unsigned int)mission->flightGroupCount; ++i) {
			for (j = 0; j < 16; ++j) {
				/* The original tests the text at 24 texts per flight group, but translates the one at 16. */
				text = (char*)mission->textTail.orderStrings + (i * 24 + j) * 64;
#ifdef XWA_MODERN
				/* From flight group 137 on, the tested text is after the end of the mission data. */
				if (text >= (char*)(mission + 1)) {
					break;
				}
#endif
				if (text[0] != '\0') {
					sprintf(key, "!%s_A%d_%d!", basename, i + 1, j + 1);
					orderText = mission->textTail.orderStrings[i][j];
					strcat(key, orderText);
					strncpy(orderText, Linez_ResolveString(key), 64);
					mission->textTail.orderStrings[i][j][63] = '\0';
				}
			}
		}

		for (i = 0; i < (unsigned int)mission->flightGroupCount; ++i) {
			if (mission->flightGroups[i].name[0] != '\0'
#ifdef XWA_MODERN
				/* Not the game data of a backdrop (XwaMissionBackdrops_IsBackdropFlightGroup). */
				&& !XwaMissionBackdrops_IsBackdropFlightGroup(&mission->flightGroups[i])
#endif
			) {
				sprintf(key, "!%s_F%d_1!", basename, i + 1);
				strcat(key, mission->flightGroups[i].name);
				strncpy(mission->flightGroups[i].name, Linez_ResolveString(key), 20);
				mission->flightGroups[i].name[19] = '\0';
			}
			if (mission->flightGroups[i].cargo[0] != '\0'
#ifdef XWA_MODERN
				&& !XwaMissionBackdrops_IsBackdropFlightGroup(&mission->flightGroups[i])
#endif
			) {
				sprintf(key, "!%s_F%d_3!", basename, i + 1);
				strcat(key, mission->flightGroups[i].cargo);
				strncpy(mission->flightGroups[i].cargo, Linez_ResolveString(key), 20);
				mission->flightGroups[i].cargo[19] = '\0';
			}
			if (mission->flightGroups[i].specialCargo[0] != '\0'
#ifdef XWA_MODERN
				&& !XwaMissionBackdrops_IsBackdropFlightGroup(&mission->flightGroups[i])
#endif
			) {
				sprintf(key, "!%s_F%d_4!", basename, i + 1);
				strcat(key, mission->flightGroups[i].specialCargo);
				strncpy(mission->flightGroups[i].specialCargo, Linez_ResolveString(key), 20);
				mission->flightGroups[i].specialCargo[19] = '\0';
			}
			if (mission->flightGroups[i].craftRole[0] != '\0') {
				sprintf(key, "!%s_F%d_5!", basename, i + 1);
				strcat(key, mission->flightGroups[i].craftRole);
				strncpy(mission->flightGroups[i].craftRole, Linez_ResolveString(key), 25);
				mission->flightGroups[i].craftRole[24] = '\0';
			}
			if (mission->flightGroups[i].pilotID[0] != '\0') {
				sprintf(key, "!%s_F%d_6!", basename, i + 1);
				strcat(key, mission->flightGroups[i].pilotID);
				strncpy(mission->flightGroups[i].pilotID, Linez_ResolveString(key), 20);
				mission->flightGroups[i].pilotID[19] = '\0';
			}
		}
	}

	if (briefing != NULL) {
		for (i = 0; i < 128; ++i) {
			if (briefing->textBlocks[i][0] != '\0') {
				if (useNamedKeys) {
					sprintf(key, "!B_%s_%d!", basename, i + 1);
				} else {
					sprintf(key, "!B0%d0%d%2d!", (uint8_t)battleIndex, (uint8_t)missionIndex, i + 1);
				}
				if (key[6] == ' ') {
					key[6] = '0';
				}
				strcat(key, briefing->textBlocks[i]);
				strncpy(briefing->textBlocks[i], Linez_ResolveString(key), 320);
				briefing->textBlocks[i][319] = '\0';
			}
		}

		for (i = 0; i < 128; ++i) {
			if (briefing->mapLabelTexts[i][0] != '\0') {
				sprintf(key, "!%s_T%d_%d!", basename, teamIndex + 1, i + 1);
				strcat(key, briefing->mapLabelTexts[i]);
				strncpy(briefing->mapLabelTexts[i], Linez_ResolveString(key), 40);
				briefing->mapLabelTexts[i][39] = '\0';
			}
		}
	}

	return 1;
}

// FUNCTION: XWA 0x5667F0
int FrontendMission_LoadCurrentMissionData(void) {
	XwaFile* stream;
	unsigned int missionListIndex;
	int missionDescriptionId;
	int flightGroupIndex;
	int messageIndex;
	int teamIndex;
	int globalGoalIndex;
	int briefingIndex;
	int briefingTeamIndex;
	char buffer[256];
	unsigned char headerBuffer[FRONTEND_MISSION_HEADER_SIZE];
	FrontendBriefingScript scriptBuffer;
	FrontendBriefingMapIconState regionIcons[FRONTEND_BRIEFING_MAP_ICON_COUNT];
	uint16_t formatVersion;
	int16_t count;
	int16_t indexedRecord;
	int16_t textLength;
	unsigned char teamBriefingPresent;

	MissionSetup_LoadMissionList((MissionDirectoryId)g_pilotData.missionDirectoryId);
	if (g_missionList != NULL) {
		missionListIndex = 0;
		g_selectedMissionListIndex = 0;
		if (g_missionCount != 0) {
			missionDescriptionId = g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId];
			do {
				if (g_missionList[missionListIndex].missionIdx == missionDescriptionId) {
					break;
				}

				g_selectedMissionListIndex = (int)++missionListIndex;
			} while (missionListIndex < (unsigned int)g_missionCount);
		}
	} else {
		missionListIndex = (unsigned int)g_selectedMissionListIndex;
	}

	sprintf(buffer, "%s\\%s", g_campaignDirNames[g_pilotData.missionDirectoryId],
			g_missionList[missionListIndex].fileName);
	stream = File_Open(AERON_VFS_ROOT_ASSET, buffer, "rb");
	if (stream == NULL) {
		return 0;
	}

	if (g_frontendMission != NULL) {
		memset(g_frontendMission, 0, sizeof(*g_frontendMission));
	}

	File_ReadWord(stream, &formatVersion);
	if (g_frontendMission != NULL) {
		g_frontendMission->formatVersion = formatVersion;
	}

	if (formatVersion != FRONTEND_MISSION_FORMAT_V18 && formatVersion != FRONTEND_MISSION_FORMAT_V17) {
		return File_Close(stream);
	}

	File_ReadWord(stream, &count);
	File_ReadWord(stream, &indexedRecord);
	if (g_frontendMission != NULL) {
		g_frontendMission->flightGroupCount = (uint16_t)count;
		g_frontendMission->messageCount = (uint16_t)indexedRecord;
		File_ReadCount(stream, headerBuffer, sizeof(headerBuffer));
		memcpy(&g_frontendMission->header, headerBuffer, sizeof(g_frontendMission->header));

		for (flightGroupIndex = 0; flightGroupIndex < count; ++flightGroupIndex) {
			File_ReadCount(stream, &g_frontendMission->flightGroups[flightGroupIndex],
						   sizeof(XwaFlightGroup));
		}

		for (messageIndex = 0; messageIndex < indexedRecord; ++messageIndex) {
			File_ReadWord(stream, &count);
			File_ReadCount(stream, &g_frontendMission->messages[count], sizeof(XwaMessage));
		}

		for (teamIndex = 0; teamIndex < 10; ++teamIndex) {
			File_ReadWord(stream, &count);
			for (globalGoalIndex = 0; globalGoalIndex < count; ++globalGoalIndex) {
				File_ReadCount(stream, &g_frontendMission->globalGoals[teamIndex][globalGoalIndex],
							   sizeof(XwaGlobalGoal));
			}
		}

		for (teamIndex = 0; teamIndex < 10; ++teamIndex) {
			File_ReadWord(stream, &count);
			if (count != 0) {
				File_ReadCount(stream, &g_frontendMission->teams[teamIndex], sizeof(XwaTeam));
			}
		}
	} else {
		File_ReadCount(stream, headerBuffer, sizeof(headerBuffer));
		for (flightGroupIndex = 0; flightGroupIndex < count; ++flightGroupIndex) {
			File_Seek(stream, sizeof(XwaFlightGroup), SEEK_CUR);
		}

		for (messageIndex = 0; messageIndex < indexedRecord; ++messageIndex) {
			File_ReadWord(stream, &count);
			File_Seek(stream, sizeof(XwaMessage), SEEK_CUR);
		}

		for (teamIndex = 0; teamIndex < 10; ++teamIndex) {
			File_ReadWord(stream, &count);
			for (globalGoalIndex = 0; globalGoalIndex < count; ++globalGoalIndex) {
				File_Seek(stream, sizeof(XwaGlobalGoal), SEEK_CUR);
			}
		}

		for (teamIndex = 0; teamIndex < 10; ++teamIndex) {
			File_ReadWord(stream, &count);
			if (count != 0) {
				File_Seek(stream, sizeof(XwaTeam), SEEK_CUR);
			}
		}
	}

	briefingTeamIndex = g_briefingTeamIndex;
	for (briefingIndex = 0; briefingIndex < 2; ++briefingIndex) {
		int selected;
		int textIndex;

		selected = 0;
		memset(&scriptBuffer, 0, sizeof(scriptBuffer));
		if (headerBuffer[offsetof(XwaMissionHeaderBody, secondaryVersion)] ==
			FRONTEND_BRIEFING_SECONDARY_VERSION_98) {
			File_ReadCount(stream, &scriptBuffer, FRONTEND_BRIEFING_SCRIPT_FORMAT_SIZE);
		} else {
			File_ReadCount(stream, &scriptBuffer, FRONTEND_BRIEFING_SCRIPT_OLD_SIZE);
		}

		for (textIndex = 0; textIndex < FRONTEND_BRIEFING_MAP_ICON_COUNT; ++textIndex) {
			File_ReadCount(stream, &regionIcons[textIndex], sizeof(regionIcons[textIndex]));
		}

		for (teamIndex = 0; teamIndex < 10; ++teamIndex) {
			File_ReadByte(stream, &teamBriefingPresent);
			if (teamIndex == g_pilotData.team && teamBriefingPresent != 0) {
				memcpy(&g_frontendBriefingContent.script, &scriptBuffer,
					   sizeof(g_frontendBriefingContent.script));
				g_briefingTeamIndex = briefingIndex;
				briefingTeamIndex = briefingIndex;
				selected = 1;
				memcpy(g_briefingMapCurrentRegionIcons, regionIcons, sizeof(g_briefingMapCurrentRegionIcons));
			}
		}

		for (textIndex = 0; textIndex < FRONTEND_BRIEFING_MAP_LABEL_COUNT; ++textIndex) {
			char* text;

			text = g_frontendBriefingContent.mapLabelTexts[textIndex];
			if (selected) {
				memset(text, 0, FRONTEND_BRIEFING_MAP_LABEL_SIZE);
			}
			File_ReadWord(stream, &textLength);
			if (textLength != 0) {
				if (selected) {
					File_ReadCount(stream, text, (size_t)textLength);
				} else {
					File_Seek(stream, textLength, SEEK_CUR);
				}
			}
			if (selected) {
				text[textLength] = 0;
			}
		}

		for (textIndex = 0; textIndex < FRONTEND_BRIEFING_TEXT_BLOCK_COUNT; ++textIndex) {
			char* text;

			text = g_frontendBriefingContent.textBlocks[textIndex];
			if (selected) {
				memset(text, 0, FRONTEND_BRIEFING_TEXT_BLOCK_SIZE);
			}
			File_ReadWord(stream, &textLength);
			if (textLength != 0) {
				if (selected) {
					File_ReadCount(stream, text, (size_t)textLength);
				} else {
					File_Seek(stream, textLength, SEEK_CUR);
				}
			}
			if (selected) {
				text[textLength] = 0;
			}
		}
	}

	if (g_frontendMission != NULL &&
		(int16_t)g_frontendMission->formatVersion < FRONTEND_MISSION_FORMAT_V18) {
		FrontendMission_ConvertLegacyDelayValues(g_frontendMission);
	}

	File_Close(stream);
	FrontendMission_Localize(g_frontendMission, &g_frontendBriefingContent, briefingTeamIndex,
							 g_missionList[g_selectedMissionListIndex].fileName);
	return 1;
}

// FUNCTION: XWA 0x566F10
int FrontendMission_LoadFile(char* fileName) {
	XwaFile* stream;
	int flightGroupIndex;
	int messageIndex;
	int teamIndex;
	int globalGoalIndex;
	uint16_t indexedRecord;

	stream = File_Open(AERON_VFS_ROOT_ASSET, fileName, "rb");
	if (stream == NULL) {
		Aeron_LogError("xwa.frontend", "Failed to open frontend mission '%s'", fileName);
		return 0;
	}

	memset(g_frontendMission, 0, sizeof(*g_frontendMission));
	File_ReadWord(stream, &g_frontendMission->formatVersion);
	if (g_frontendMission->formatVersion != FRONTEND_MISSION_FORMAT_V18 &&
		g_frontendMission->formatVersion != FRONTEND_MISSION_FORMAT_V17) {
		Aeron_LogError("xwa.frontend", "Unsupported frontend mission format %u in '%s'",
					   (unsigned int)g_frontendMission->formatVersion, fileName);
		File_Close(stream);
		return 0;
	}

	File_ReadWord(stream, &g_frontendMission->flightGroupCount);
	File_ReadWord(stream, &g_frontendMission->messageCount);
	File_ReadCount(stream, &g_frontendMission->header, FRONTEND_MISSION_HEADER_SIZE);

	if ((int16_t)g_frontendMission->flightGroupCount > 0) {
		for (flightGroupIndex = 0; flightGroupIndex < (int16_t)g_frontendMission->flightGroupCount;
			 ++flightGroupIndex) {
			File_ReadCount(stream, &g_frontendMission->flightGroups[flightGroupIndex],
						   sizeof(XwaFlightGroup));
		}
	}

	if ((int16_t)g_frontendMission->messageCount > 0) {
		for (messageIndex = 0; messageIndex < (int16_t)g_frontendMission->messageCount; ++messageIndex) {
			File_ReadWord(stream, &indexedRecord);
			File_ReadCount(stream, &g_frontendMission->messages[(int16_t)indexedRecord], sizeof(XwaMessage));
		}
	}

	for (teamIndex = 0; teamIndex < 10; ++teamIndex) {
		File_ReadWord(stream, &indexedRecord);
		if ((int16_t)indexedRecord > 0) {
			for (globalGoalIndex = 0; globalGoalIndex < (int16_t)indexedRecord; ++globalGoalIndex) {
				File_ReadCount(stream, &g_frontendMission->globalGoals[teamIndex][globalGoalIndex],
							   sizeof(XwaGlobalGoal));
			}
		}
	}

	for (teamIndex = 0; teamIndex < 10; ++teamIndex) {
		File_ReadWord(stream, &indexedRecord);
		if (indexedRecord != 0) {
			File_ReadCount(stream, &g_frontendMission->teams[teamIndex], sizeof(XwaTeam));
		}
	}

	if ((int16_t)g_frontendMission->formatVersion < FRONTEND_MISSION_FORMAT_V18) {
		FrontendMission_ConvertLegacyDelayValues(g_frontendMission);
	}

	File_Close(stream);
	FrontendMission_Localize(g_frontendMission, NULL, 0, g_missionList[g_selectedMissionListIndex].fileName);
	return 1;
}

#ifdef XWA_MODERN
/* Shows a fatal error when the pilot's current mission can't be found, and
   asks the game to quit. */
static void FrontendMission_ReportMissingMission(int missionDirectoryId, int listMissing) {
	char message[512];

	snprintf(message, sizeof(message),
			 "Cannot load the pilot's current mission.\n\n%s\\mission.lst %s.\n\n"
			 "The pilot file may come from the original game or from a mod with different missions. "
			 "Use this pilot with the mod it was created with, or create a new pilot.",
			 g_campaignDirNames[missionDirectoryId],
			 listMissing ? "is missing or empty" : "doesn't list the mission that the pilot file selects");
	Aeron_RequestFatalError("OpenXWA", message);
}
#endif

// FUNCTION: XWA 0x566D90
int FrontendMission_LoadCurrent(void) {
	unsigned int missionListIndex;
	MissionListEntry* missionList;
	int missionDirectoryId;

	MissionSetup_LoadMissionList((MissionDirectoryId)g_pilotData.missionDirectoryId);
	missionList = g_missionList;
	missionDirectoryId = g_pilotData.missionDirectoryId;
	if (missionList != NULL) {
		missionListIndex = 0;
		g_selectedMissionListIndex = 0;
		for (; missionListIndex < (unsigned int)g_missionCount; ++missionListIndex) {
			if (missionList[missionListIndex].missionIdx ==
				g_pilotData.missionDescriptionIds[missionDirectoryId]) {
				break;
			}

			g_selectedMissionListIndex = (int)(missionListIndex + 1);
		}
	} else {
#ifdef XWA_MODERN
		Aeron_LogError("xwa.frontend",
					   "Cannot load current frontend mission: mission list for directory %d is missing",
					   missionDirectoryId);
		/* The original game reads the missing list anyway and crashes. Show an
		   error and quit instead. */
		FrontendMission_ReportMissingMission(missionDirectoryId, 1);
		return 0;
#else
		missionListIndex = (unsigned int)g_selectedMissionListIndex;
#endif
	}

	if (missionDirectoryId == MISSION_DIRECTORY_SKIRMISH) {
		int teamIndex;
		int flightGroupIndex;
		int result;

		Skirmish_InitMissionDefaults();
		g_frontendMission->header.missionType = XWA_MISSION_TYPE_SKIRMISH;
		g_frontendMission->formatVersion = FRONTEND_MISSION_FORMAT_V18;
		g_frontendMission->header.secondaryVersion = 98;
		g_frontendMission->flightGroupCount = 16;

		for (teamIndex = 0; teamIndex < 8; ++teamIndex) {
			strcpy(g_frontendMission->teams[teamIndex].name,
				   FrontendString_Get((UIString)(FRONTEND_MISSION_SKIRMISH_TEAM_NAME_BASE + teamIndex)));
		}

		for (flightGroupIndex = 0; flightGroupIndex < 16; ++flightGroupIndex) {
			result = flightGroupIndex / (16 / g_gameConfig.numberOfTeams);
			g_frontendMission->flightGroups[flightGroupIndex].team = (uint8_t)result;
		}

		return result;
	}

#ifdef XWA_MODERN
	if (missionListIndex >= (unsigned int)g_missionCount) {
		Aeron_LogError("xwa.frontend",
					   "Cannot load current frontend mission: mission id %d not found in directory %d",
					   g_pilotData.missionDescriptionIds[missionDirectoryId], missionDirectoryId);
		/* This happens when the pilot file names a mission that the current
		   mission.lst doesn't have, for example a pilot from the original game
		   used with a mod that has other missions. The original game reads
		   past the end of the list. Callers still read the selected entry in
		   this frame, so point it at a real entry, then show an error and
		   quit. */
		g_selectedMissionListIndex = 0;
		FrontendMission_ReportMissingMission(missionDirectoryId, 0);
		return 0;
	}
#endif

	{
		char buffer[256];

		sprintf(buffer, "%s\\%s", g_campaignDirNames[missionDirectoryId],
				missionList[missionListIndex].fileName);
#ifdef XWA_MODERN
		/* The briefing room's order of battle reads the mission's settings and
		   craft names, and the frontend's previews show the models that the
		   mission swaps in. */
		XwaMissionSettings_LoadMission(buffer);
		XwaCraftNames_LoadMission(buffer);
		XwaModelSwaps_LoadMission(buffer);
#endif
		return FrontendMission_LoadFile(buffer);
	}
}

// FUNCTION: XWA 0x57E8D0
int FrontendMission_InitPlayerState(void) {
	int rosterIndex;

	if (g_frontendMissionSessionMode == FRONTEND_MISSION_SESSION_SINGLEPLAYER) {
		memset(&g_mpRoster[1], 0, sizeof(g_mpRoster) - sizeof(g_mpRoster[0]));
	} else {
		for (rosterIndex = 0; rosterIndex < 8; ++rosterIndex) {
			if (g_mpRoster[rosterIndex].playerId != 0) {
				NetPlayerInfo* player;

				player = Net_FindPlayer(g_mpRoster[rosterIndex].playerId);
				if (player == NULL) {
					memset(&g_mpRoster[rosterIndex], 0, sizeof(g_mpRoster[rosterIndex]));
				}
			}
		}
	}

	g_pilotData.missionScore = 0;
	memset(g_pilotData.killsFullOnPlayer, 0, sizeof(g_pilotData.killsFullOnPlayer));
	memset(g_pilotData.killsSharedOnPlayer, 0, sizeof(g_pilotData.killsSharedOnPlayer));
	memset(g_pilotData.killsFullOnFlightGroup, 0, sizeof(g_pilotData.killsFullOnFlightGroup));
	memset(g_pilotData.killsSharedOnFlightGroup, 0, sizeof(g_pilotData.killsSharedOnFlightGroup));
	memset(g_pilotData.killsFullFromPlayer, 0, sizeof(g_pilotData.killsFullFromPlayer));
	memset(g_pilotData.killsSharedFromPlayer, 0, sizeof(g_pilotData.killsSharedFromPlayer));
	memset(g_pilotData.killsFullFromFlightGroup, 0, sizeof(g_pilotData.killsFullFromFlightGroup));
	memset(g_pilotData.killsSharedFromFlightGroup, 0, sizeof(g_pilotData.killsSharedFromFlightGroup));
	memset(&g_pilotData.objectStats, 0, sizeof(g_pilotData.objectStats));
	memset(g_pilotData.teamsStatistics, 0, sizeof(g_pilotData.teamsStatistics));
	g_localPilotNetworkPlayerIndex = 0;

	for (rosterIndex = 0; rosterIndex < 8; ++rosterIndex) {
		int slotIndex;
		int playerId;

		playerId = g_mpRoster[rosterIndex].playerId;
		if (playerId == 0) {
			continue;
		}

		for (slotIndex = 0; slotIndex < 16; ++slotIndex) {
			if (g_combatSimSlots[slotIndex].ownerPlayerId == playerId ||
				g_combatSimSlots[slotIndex].gunnerPlayerId == playerId) {
				break;
			}
		}

		if (slotIndex < 16) {
			memcpy(g_pilotData.networkPlayers[rosterIndex].friendlyName, g_mpRoster[rosterIndex].name, 13);
			g_pilotData.networkPlayers[rosterIndex].friendlyName[12] = '\0';
			g_pilotData.networkPlayers[rosterIndex].m44 = 1;
			g_pilotData.networkPlayers[rosterIndex].craftId = g_combatSimSlots[slotIndex].craftType;
			g_pilotData.networkPlayers[rosterIndex].warheadType = g_combatSimSlots[slotIndex].warhead;
			g_pilotData.networkPlayers[rosterIndex].beamType = g_combatSimSlots[slotIndex].beam;
			g_pilotData.networkPlayers[rosterIndex].counterMeasuresType =
				g_combatSimSlots[slotIndex].countermeasures;
			g_pilotData.networkPlayers[rosterIndex].craftsCount = g_combatSimSlots[slotIndex].numberOfCraft;

			if (g_gameConfig.goalType && g_pilotData.missionDirectoryId == MISSION_DIRECTORY_SKIRMISH) {
				if (g_shipList[g_shipTypeToShipListIndex[g_combatSimSlots[slotIndex].craftType]].flyable) {
					g_pilotData.networkPlayers[rosterIndex].wavesCount = 99;
				} else {
					g_pilotData.networkPlayers[rosterIndex].wavesCount =
						g_combatSimSlots[slotIndex].numberOfWaves;
				}
			} else {
				g_pilotData.networkPlayers[rosterIndex].wavesCount =
					g_combatSimSlots[slotIndex].numberOfWaves;
			}

			g_pilotData.networkPlayers[rosterIndex].directPlayId = playerId;
			g_pilotData.networkPlayers[rosterIndex].rating = g_mpRoster[rosterIndex].rating;
			g_pilotData.networkPlayers[rosterIndex].totalScore = 0;
			g_pilotData.networkPlayers[rosterIndex].kills = 0;
			g_pilotData.networkPlayers[rosterIndex].killsShared = 0;
			g_pilotData.networkPlayers[rosterIndex].m38 = 0;
			g_pilotData.networkPlayers[rosterIndex].killsAssist = 0;
			g_pilotData.networkPlayers[rosterIndex].totalLosses = 0;
			g_pilotData.networkPlayers[rosterIndex].m60 = 0;
			g_pilotData.networkPlayers[rosterIndex].flightGroupId =
				(int16_t)g_combatSimSlots[slotIndex].fgIndex;
			g_pilotData.networkPlayers[rosterIndex].m20 = 0;
			if (g_combatSimSlots[slotIndex].gunnerPlayerId ==
				g_pilotData.networkPlayers[rosterIndex].directPlayId) {
				g_pilotData.networkPlayers[rosterIndex].m20 = 1;
			}
			if (g_mpRoster[rosterIndex].playerId == Net_GetLocalPlayerId()) {
				g_localPilotNetworkPlayerIndex = rosterIndex;
			}
		}
	}

	{
		int flightGroupIndex;
		int startRegion;

		g_pilotData.regionsCount = 0;
		for (flightGroupIndex = 0; flightGroupIndex < (int16_t)g_frontendMission->flightGroupCount;
			 ++flightGroupIndex) {
			startRegion =
				g_frontendMission->flightGroups[flightGroupIndex].missionPointRegions[XWA_FG_POINT_START_1];
			if (startRegion > g_pilotData.regionsCount) {
				g_pilotData.regionsCount = startRegion;
			}
		}
		g_pilotData.regionsCount += 2;
	}

	if (!g_frontendMission->header.missionType) {
		if (g_frontendMissionSessionMode == FRONTEND_MISSION_SESSION_SINGLEPLAYER) {
			g_pilotData.meleeMissionIndex = -1;
		} else {
			g_pilotData.meleeMissionIndex =
				g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId] - 58;
		}
	} else {
		g_pilotData.meleeMissionIndex = 0;
	}

	if (g_frontendMission->header.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN) {
		if ((unsigned int)g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId] < 7u) {
			g_pilotData.hangarType = 1;
		} else {
			g_pilotData.hangarType = 0;
		}
	} else {
		g_pilotData.hangarType = 0;
	}

	if (g_pilotData.campaignMode) {
		if (g_frontendMission->header.missionType == XWA_MISSION_TYPE_FAMILY_CAMPAIGN) {
			g_pilotData.currentFactionId = 3;
		} else {
			g_pilotData.currentFactionId = 0;
		}
	} else {
		g_pilotData.currentFactionId = 2;
	}

	if (g_frontendMissionSessionMode != FRONTEND_MISSION_SESSION_SINGLEPLAYER) {
		g_pilotData.factionStatistics[2].team = g_pilotData.team;
		g_pilotData.factionStatistics[2].missionDirectoryId = g_pilotData.missionDirectoryId;
		memcpy(g_pilotData.factionStatistics[2].missionDescriptionIds, g_pilotData.missionDescriptionIds,
			   sizeof(g_pilotData.factionStatistics[2].missionDescriptionIds));
		g_pilotData.factionStatistics[2].m0048 = g_pilotData.unk2;
		g_pilotData.factionStatistics[0].m0048 = 0;
		g_pilotData.factionStatistics[1].m0048 = 0;
		g_pilotData.factionStatistics[3].m0048 = 0;
		return NetSession_CompactReliablePeerSlotsForRoster();
	}

	if (g_frontendMission->header.missionType) {
		g_pilotData.factionStatistics[0].team = g_pilotData.team;
		g_pilotData.factionStatistics[0].missionDirectoryId = g_pilotData.missionDirectoryId;
		g_pilotData.factionStatistics[0].missionDescriptionIds[g_pilotData.missionDirectoryId] =
			g_pilotData.missionDescriptionIds[g_pilotData.missionDirectoryId];
		g_pilotData.factionStatistics[0].m0048 = 0;
		g_pilotData.factionStatistics[1].m0048 = 0;
		g_pilotData.factionStatistics[3].m0048 = 0;
	}

	return NetSession_CompactReliablePeerSlotsForRoster();
}
