#include "xwa_runtime/net/network_browser.h"

#include "aeron/aeron.h"
#include "aeron/compat/dplay_directory.h"
#include "xwa/assets/ui_string.h"
#include "xwa/config/game_config.h"
#include "xwa/config/pilot.h"
#include "xwa/frontend/briefing_script.h"
#include "xwa/frontend/frontend_button.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_draw.h"
#include "xwa/frontend/frontend_scrollbar.h"
#include "xwa/frontend/frontend_sound.h"
#include "xwa/frontend/frontend_string.h"
#include "xwa/frontend/frontend_text.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/util/time.h"
#include "xwa_runtime/frontend/modal_dialogs.h"
#include "xwa_runtime/net/mod_checksum.h"
#include "xwa_runtime/net/network_metadata.h"
#include "xwa_runtime/net/network_packets.h"
#include "xwa_runtime/net/network_session.h"
#include "xwa_runtime/net/network_task.h"
#include "xwa_runtime/runtime/port.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
	BROWSER_REFRESH_US = 10000000,
	BRIEFING_TEXT_SIZE = 0x1000,
	/* The columns of the list. It ends at x = 530, before the scroll bar. */
	PLAYERS_NEEDED_X = 250,
	MOD_X = 356,
	COLUMN_SPACE = 5,
	/* A name with the code of its checksum. */
	MOD_LABEL_SIZE = AERON_DPLAY_DIRECTORY_MOD_NAME_CAPACITY + 8,
};

/* Whether the player can join a game with this version of OpenXWA and the mod in use. */
typedef enum GameMatch { GAME_MATCHES, GAME_OTHER_VERSION, GAME_OTHER_MOD } GameMatch;

static struct {
	AeronDplayDirectorySnapshot snapshot;
	int pending, error_shown;
	uint64_t refresh_at;
	/* The mission whose text is loaded. */
	AeronDplayDirectoryMission shown_mission;
	/* The mods on this computer. They are listed when the player first selects a game with another mod,
	 * because their files must be read. */
	XwaPortMod* mods;
	size_t mod_count;
	int mods_listed;
	/* The mod of the selected game, for "Switch Mod". NULL without the button. */
	const XwaPortMod* switch_to;
} g_browser;

static void XwaNetworkBrowser_Failed(AeronDplayDirectoryError error) {
	g_browser.pending = 0;
	/* Once, and not again on every refresh. */
	if (!g_browser.error_shown) {
		g_browser.error_shown = 1;
		XwaNetworkTask_ShowError(error);
	}
}

void XwaNetworkBrowser_Refresh(void) {
	AeronDplayDirectoryError error;

	g_browser.refresh_at = Aeron_NowUs() + BROWSER_REFRESH_US;
	error = XwaNetworkSession_Configure();
	if (!error) {
		error = AeronDplayDirectory_Refresh();
	}
	if (error && error != AERON_DPLAY_DIRECTORY_ERROR_BUSY) {
		XwaNetworkBrowser_Failed(error);
		return;
	}
	g_browser.pending = 1;
}

int XwaNetworkBrowser_Update(int opened) {
	if (opened) {
		g_browser.error_shown = 0;
		memset(&g_browser.shown_mission, 0, sizeof(g_browser.shown_mission));
		free(g_browser.mods);
		g_browser.mods = NULL;
		g_browser.mod_count = 0;
		g_browser.mods_listed = 0;
		g_browser.switch_to = NULL;
		XwaNetworkBrowser_Refresh();
	}
	if (g_browser.pending) {
		AeronDplayDirectory_GetSnapshot(&g_browser.snapshot);
		if (g_browser.snapshot.refresh.state == AERON_DPLAY_DIRECTORY_SUCCEEDED) {
			g_browser.pending = 0;
			g_browser.error_shown = 0;
			return 1;
		}
		if (g_browser.snapshot.refresh.state == AERON_DPLAY_DIRECTORY_FAILED) {
			XwaNetworkBrowser_Failed(g_browser.snapshot.refresh.error);
		}
	}
	if (Aeron_NowUs() >= g_browser.refresh_at) {
		XwaNetworkBrowser_Refresh();
	}
	return 0;
}

static const AeronDplayDirectoryRoom* XwaNetworkBrowser_Find(const NetSessionGuid* session) {
	for (unsigned i = 0; i < g_browser.snapshot.room_count; ++i) {
		if (!memcmp(&g_browser.snapshot.rooms[i].room_id, session, sizeof(*session))) {
			return &g_browser.snapshot.rooms[i];
		}
	}
	return NULL;
}

static GameMatch XwaNetworkBrowser_Match(const AeronDplayDirectoryRoom* room) {
	char version[AERON_DPLAY_DIRECTORY_VERSION_CAPACITY];

	XwaNetworkSession_GameVersion(version, sizeof(version));
	if (room->protocol != AERON_DPLAY_DIRECTORY_PROTOCOL || strcmp(room->game_version, version) != 0) {
		return GAME_OTHER_VERSION;
	}
	return !strcmp(room->metadata.mod.checksum, XwaModChecksum_Running()) ? GAME_MATCHES : GAME_OTHER_MOD;
}

/* Copies `text` to `out`, followed by `end`. A text that is wider than `width` is cut and gets "...". */
static void XwaNetworkBrowser_Fit(char* out, size_t capacity, int font, int width, const char* text,
								  const char* end) {
	int length = (int)strlen(text);

	snprintf(out, capacity, "%s%s", text, end);
	while (length > 0 && FrontendText_MeasureWidth(out, font) > width) {
		--length;
		snprintf(out, capacity, "%.*s...%s", length, text, end);
	}
}

void XwaNetworkBrowser_DrawTitles(const FrontendRect* rect) {
	FrontendRect column = *rect;

	FrontendText_DrawAlignedInRect(12, FrontendString_Get(STR_JOIN_GAME_NAME), &column, 0, 1,
								   g_colorLightBlue);
	column.left = PLAYERS_NEEDED_X;
	FrontendText_DrawAlignedInRect(12, FrontendString_Get(STR_JOIN_PLAYERS_NEEDED), &column, 0, 1,
								   g_colorLightBlue);
	column.left = MOD_X;
	FrontendText_DrawAlignedInRect(12, "Mod", &column, 0, 1, g_colorLightBlue);
}

void XwaNetworkBrowser_DrawGame(const FrontendNetSessionEntry* game, const FrontendRect* rect, int color) {
	const AeronDplayDirectoryRoom* room = XwaNetworkBrowser_Find(&game->sessionGuid);
	FrontendRect column = *rect;
	char text[128];
	char name[AERON_DPLAY_DIRECTORY_MOD_NAME_CAPACITY];
	char end[AERON_DPLAY_DIRECTORY_VERSION_CAPACITY + 8] = "";

	if (room == NULL) {
		return;
	}
	if (XwaNetworkBrowser_Match(room) == GAME_OTHER_VERSION) {
		snprintf(end, sizeof(end), " v. %s",
				 room->protocol == AERON_DPLAY_DIRECTORY_PROTOCOL ? room->game_version : "???");
	}
	XwaNetworkBrowser_Fit(text, sizeof(text), 12, PLAYERS_NEEDED_X - COLUMN_SPACE - column.left,
						  game->gameName, end);
	FrontendText_DrawAlignedInRect(12, text, &column, 0, 1, color);

	column.left = PLAYERS_NEEDED_X;
	snprintf(text, sizeof(text), "%u", game->playersNeeded);
	FrontendText_DrawAlignedInRect(12, text, &column, 0, 1, color);

	/* The smaller font shows more of the name. */
	column.left = MOD_X;
	XwaNetworkMetadata_FromUtf8(name, sizeof(name), room->metadata.mod.name);
	if (!room->metadata.mod.present) {
		strcpy(text, "???");
	} else if (name[0] == '\0') {
		strcpy(text, "Original game");
	} else {
		XwaModChecksum_Label(end, sizeof(end), "", room->metadata.mod.checksum);
		XwaNetworkBrowser_Fit(text, sizeof(text), 10, column.right - column.left, name, end);
	}
	FrontendText_DrawAlignedInRect(10, text, &column, 0, 1, color);
}

static int XwaNetworkBrowser_Compare(const void* lhs, const void* rhs) {
	return FrontendNet_CompareSessionListEntries(lhs, rhs);
}

int XwaNetworkBrowser_ReadList(FrontendNetSessionEntry* list, int capacity, int* selected) {
	static FrontendNetSessionEntry all[AERON_DPLAY_DIRECTORY_MAX_ROOMS];
	NetSessionGuid selected_guid = { 0 };
	const int had_selection = *selected >= 0;
	int count = (int)g_browser.snapshot.room_count;
	int has_new_game = 0;

	if (had_selection) {
		selected_guid = list[*selected].sessionGuid;
	}
	memset(all, 0, sizeof(all));
	for (int i = 0; i < count; ++i) {
		const AeronDplayDirectoryRoom* room = &g_browser.snapshot.rooms[i];
		const AeronDplayRoomMetadata* game = &room->metadata;
		int known = 0;

		XwaNetworkMetadata_FromUtf8(all[i].gameName, sizeof(all[i].gameName), game->name);
		memcpy(&all[i].sessionGuid, &room->room_id, sizeof(all[i].sessionGuid));
		all[i].playersNeeded =
			game->joinable && game->players < game->max_players ? game->max_players - game->players : 0;
		all[i].lastQueryTick = GetTickCount();
		/* The game's own code only knows FRONTEND_NET_VERSION. It shows the other games in gray, without the
		 * "Join" button. */
		all[i].version = XwaNetworkBrowser_Match(room) == GAME_MATCHES ? FRONTEND_NET_VERSION : 0;
		all[i].passwordRequired = game->password_required;
		all[i].queryState = !game->joinable && game->players < game->max_players;
		for (int j = 0; j < capacity && !known; ++j) {
			known = !memcmp(&list[j].sessionGuid, &all[i].sessionGuid, sizeof(all[i].sessionGuid));
		}
		has_new_game |= !known;
	}
	qsort(all, (size_t)count, sizeof(all[0]), XwaNetworkBrowser_Compare);
	if (count > capacity) {
		count = capacity;
	}
	memcpy(list, all, sizeof(all[0]) * (size_t)capacity);
	*selected = -1;
	for (int i = 0; i < count && had_selection; ++i) {
		if (!memcmp(&list[i].sessionGuid, &selected_guid, sizeof(selected_guid))) {
			*selected = i;
			break;
		}
	}
	if (has_new_game && g_gameConfig.sfxDatapadEnabled) {
		FrontendSound_PlayUISound("newpsound", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
	}
	return count;
}

static void XwaNetworkBrowser_LoadMission(const AeronDplayDirectoryMission* mission) {
	/* The screen clears the text when the player clicks on a game. */
	if (g_missionList != NULL && g_briefingText[0] != '\0' &&
		!memcmp(mission, &g_browser.shown_mission, sizeof(*mission))) {
		return;
	}
	g_browser.shown_mission = *mission;
	g_frontendFirstVisibleLine = 0;
	if (!mission->present || !XwaNetworkPackets_CheckDirectory(mission->directory)) {
		g_selectedMissionListIndex = (unsigned int)g_missionCount;
		memset(g_briefingText, 0, BRIEFING_TEXT_SIZE);
		return;
	}
	g_pilotData.missionDirectoryId = mission->directory;
	g_pilotData.missionDescriptionIds[mission->directory] = mission->id;
	XwaNetworkMetadata_FromUtf8(g_combatSimSkirmishFileName, sizeof(g_combatSimSkirmishFileName),
								mission->name);
	/* As FrontendNet_JoinGameScreen does when the host sends its state. */
	MissionSetup_LoadMissionList((MissionDirectoryId)mission->directory);
	MissionSetup_LoadMissionDescText(g_briefingText);
	if (g_missionList != NULL) {
		for (g_selectedMissionListIndex = 0; g_selectedMissionListIndex < (unsigned int)g_missionCount;
			 ++g_selectedMissionListIndex) {
			if (g_missionList[g_selectedMissionListIndex].missionIdx == mission->id) {
				break;
			}
		}
	}
}

/* The name of a mod with the start of its checksum, in the game's character set. `name` is empty for the
 * original game. */
static void XwaNetworkBrowser_ModLabel(char* out, size_t capacity, const char* name, const char* checksum) {
	char accepted[AERON_DPLAY_DIRECTORY_MOD_NAME_CAPACITY];
	char text[AERON_DPLAY_DIRECTORY_MOD_NAME_CAPACITY];

	XwaNetworkMetadata_ModName(accepted, sizeof(accepted), name);
	XwaNetworkMetadata_FromUtf8(text, sizeof(text), accepted);
	if (text[0] == '\0') {
		snprintf(out, capacity, "the original game");
	} else {
		XwaModChecksum_Label(out, capacity, text, checksum);
	}
}

/* Writes why the player can't join a game with another mod, and what to do. */
static void XwaNetworkBrowser_DescribeMod(const AeronDplayDirectoryMod* mod, char* out, size_t capacity) {
	const XwaPortMod* same = NULL;
	const XwaPortMod* same_name = NULL;
	char needed[MOD_LABEL_SIZE], used[MOD_LABEL_SIZE], installed[MOD_LABEL_SIZE], name[MOD_LABEL_SIZE];
	size_t length;

	if (!mod->present) {
		snprintf(out, capacity, "The mod of this game isn't known.");
		return;
	}
	if (!g_browser.mods_listed) {
		g_browser.mods = XwaPort_ListMods(&g_browser.mod_count);
		g_browser.mods_listed = 1;
	}
	for (size_t i = 0; i < g_browser.mod_count; ++i) {
		XwaNetworkMetadata_ModName(name, AERON_DPLAY_DIRECTORY_MOD_NAME_CAPACITY, g_browser.mods[i].name);
		if (!strcmp(name, mod->name) && same_name == NULL) {
			same_name = &g_browser.mods[i];
		}
		if (!strcmp(g_browser.mods[i].checksum, mod->checksum) && same == NULL) {
			same = &g_browser.mods[i];
		}
	}
	if (mod->name[0] == '\0') {
		snprintf(out, capacity, "This game is played without a mod.");
	} else {
		XwaNetworkBrowser_ModLabel(needed, sizeof(needed), mod->name, mod->checksum);
		snprintf(out, capacity, "This game uses %s.", needed);
	}
	length = strlen(out);
	if (same != NULL) {
		XwaNetworkBrowser_ModLabel(installed, sizeof(installed), same->name, same->checksum);
		if (mod->name[0] != '\0' && strcmp(installed, needed) != 0) {
			length += (size_t)snprintf(out + length, capacity - length, " On this computer, its name is %s.",
									   installed);
		}
		XwaNetworkBrowser_ModLabel(used, sizeof(used), XwaPort_ModName(), XwaModChecksum_Running());
		length += (size_t)snprintf(out + length, capacity - length, " You are using %s.", used);
		if (XwaPort_CanSwitchMod()) {
			g_browser.switch_to = same;
		} else {
			snprintf(out + length, capacity - length,
					 " OpenXWA was started with --mod, so you can't choose another mod here.");
		}
	} else if (mod->name[0] == '\0') {
		snprintf(out + length, capacity - length,
				 " The host's AI plans (PAIPLAN.PLO) are different from yours.");
	} else if (same_name != NULL) {
		XwaModChecksum_Label(name, sizeof(name), "", same_name->checksum);
		snprintf(
			out + length, capacity - length,
			" Your mod has the same name, but it isn't the same version%s. Ask the host which version they "
			"installed.",
			name);
	} else {
		snprintf(out + length, capacity - length, " You don't have this mod.");
	}
}

/* Shows `text` in place of the mission's description. The title and the description would come from the
 * player's own files, which can have another mission. */
static void XwaNetworkBrowser_ShowText(const AeronDplayDirectoryMission* mission, const char* text) {
	memset(&g_browser.shown_mission, 0, sizeof(g_browser.shown_mission));
	g_selectedMissionListIndex = (unsigned int)g_missionCount;
	if (mission->present && XwaNetworkPackets_CheckDirectory(mission->directory)) {
		g_pilotData.missionDirectoryId = mission->directory;
		/* Only skirmish missions have a name here. */
		XwaNetworkMetadata_FromUtf8(g_combatSimSkirmishFileName, sizeof(g_combatSimSkirmishFileName),
									mission->name);
	}
	if (strcmp(g_briefingText, text) != 0) {
		g_frontendFirstVisibleLine = 0;
		snprintf(g_briefingText, BRIEFING_TEXT_SIZE, "%s", text);
	}
}

int XwaNetworkBrowser_ShowGame(const NetSessionGuid* session) {
	const AeronDplayDirectoryRoom* room = XwaNetworkBrowser_Find(session);
	const AeronDplayRoomMetadata* game;
	char version[AERON_DPLAY_DIRECTORY_VERSION_CAPACITY];
	char text[512];

	g_browser.switch_to = NULL;
	if (room == NULL) {
		return 0;
	}
	game = &room->metadata;
	memset(g_mpRoster, 0, sizeof(g_mpRoster));
	for (int player = 0; player < game->players && player < 8; ++player) {
		const int rating = game->roster[player].rating;

		XwaNetworkMetadata_FromUtf8(g_mpRoster[player].name, sizeof(g_mpRoster[player].name),
									game->roster[player].name);
		/* The panel shows the entries that have a player ID. */
		g_mpRoster[player].playerId = player + 1;
		g_mpRoster[player].pilotRating = rating > XWA_NETWORK_MAX_RATING ? XWA_NETWORK_MAX_RATING : rating;
	}
	switch (XwaNetworkBrowser_Match(room)) {
		case GAME_MATCHES:
			XwaNetworkBrowser_LoadMission(&game->mission);
			break;
		case GAME_OTHER_VERSION:
			XwaNetworkSession_GameVersion(version, sizeof(version));
			snprintf(text, sizeof(text), "This game needs version %s of OpenXWA. You have version %s.",
					 room->game_version, version);
			XwaNetworkBrowser_ShowText(&game->mission, text);
			break;
		case GAME_OTHER_MOD:
			XwaNetworkBrowser_DescribeMod(&game->mod, text, sizeof(text));
			XwaNetworkBrowser_ShowText(&game->mission, text);
			break;
	}
	return 1;
}

void XwaNetworkBrowser_DrawSwitchButton(void) {
	const XwaPortMod* mod = g_browser.switch_to;
	char name[MOD_LABEL_SIZE + 1];
	FrontendRect rect;
	int clicked;

	if (mod == NULL) {
		return;
	}
	FrontendDraw_RectAssign(&rect, 88, 388, 198, 405);
	FrontendDraw_Rect(&rect, 0, 0, g_colorNavy, 1);
	FrontendDraw_RectOutline(&rect, 0, 0, g_colorLightBlue);
	clicked = FrontendButton_HandleTextButton(&rect, "Switch Mod", 12, g_colorPaleBlue, 20, "buttonsound");
	XwaNetworkBrowser_ModLabel(name, sizeof(name) - 1, mod->name, mod->checksum);
	strcat(name, "?");
	if (XwaModalDialog_ConfirmClick(XWA_CONFIRM_CLICK_SWITCH_MOD, clicked, NULL,
									"Restart OpenXWA now to play with", name, NULL,
									FrontendString_Get(STR_OKAY), FrontendString_Get(STR_CANCEL))) {
		XwaPort_RequestMod(mod->path);
	}
}
