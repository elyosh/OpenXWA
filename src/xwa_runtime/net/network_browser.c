#include "xwa_runtime/net/network_browser.h"

#include "aeron/aeron.h"
#include "aeron/compat/dplay_directory.h"
#include "xwa/config/game_config.h"
#include "xwa/config/pilot.h"
#include "xwa/frontend/briefing_script.h"
#include "xwa/frontend/frontend_scrollbar.h"
#include "xwa/frontend/frontend_sound.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/util/time.h"
#include "xwa_runtime/net/network_metadata.h"
#include "xwa_runtime/net/network_packets.h"
#include "xwa_runtime/net/network_session.h"
#include "xwa_runtime/net/network_task.h"

#include <stdlib.h>
#include <string.h>

enum { BROWSER_REFRESH_US = 10000000 };

static struct {
	AeronDplayDirectorySnapshot snapshot;
	int pending, error_shown;
	uint64_t refresh_at;
	/* The mission whose text is loaded. */
	AeronDplayDirectoryMission shown_mission;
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

/* The game's own code only knows FRONTEND_NET_VERSION. It gets this value for a game that this version of
 * OpenXWA can join, and 0 for the others. */
static unsigned int XwaNetworkBrowser_Version(const AeronDplayDirectoryRoom* room) {
	char version[AERON_DPLAY_DIRECTORY_VERSION_CAPACITY];

	XwaNetworkSession_GameVersion(version, sizeof(version));
	return room->protocol == AERON_DPLAY_DIRECTORY_PROTOCOL && !strcmp(room->game_version, version)
			   ? FRONTEND_NET_VERSION
			   : 0;
}

const char* XwaNetworkBrowser_GameVersion(const NetSessionGuid* session) {
	const AeronDplayDirectoryRoom* room = XwaNetworkBrowser_Find(session);

	return room != NULL && room->protocol == AERON_DPLAY_DIRECTORY_PROTOCOL ? room->game_version : "???";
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
		all[i].version = XwaNetworkBrowser_Version(room);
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
	if (g_missionList != NULL && !memcmp(mission, &g_browser.shown_mission, sizeof(*mission))) {
		return;
	}
	g_browser.shown_mission = *mission;
	g_frontendFirstVisibleLine = 0;
	if (!mission->present || !XwaNetworkPackets_CheckDirectory(mission->directory)) {
		g_selectedMissionListIndex = (unsigned int)g_missionCount;
		memset(g_briefingText, 0, 0x1000);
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

int XwaNetworkBrowser_ShowGame(const NetSessionGuid* session) {
	const AeronDplayDirectoryRoom* room = XwaNetworkBrowser_Find(session);
	const AeronDplayRoomMetadata* game;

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
	XwaNetworkBrowser_LoadMission(&game->mission);
	return 1;
}
