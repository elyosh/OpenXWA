#include "xwa_runtime/net/network_metadata.h"
#include "xwa/config/game_config.h"
#include "xwa/config/pilot.h"
#include "xwa/frontend/frontend_state.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/net/frontend_net.h"
#include "xwa/net/net.h"
#include "xwa_runtime/net/mod_checksum.h"
#include "xwa_runtime/runtime/port.h"
#include <string.h>

static const uint16_t g_windows1252[32] = { 0x20ac, 0,      0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021,
											0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0,      0x017d, 0,
											0,      0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
											0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0,      0x017e, 0x0178 };

void XwaNetworkMetadata_ToUtf8(char* out, size_t capacity, const char* text, size_t size) {
	size_t written = 0;
	if (!capacity)
		return;
	for (size_t i = 0; i < size && text[i]; ++i) {
		unsigned cp = (uint8_t)text[i];
		if (cp >= 128 && cp < 160)
			cp = g_windows1252[cp - 128];
		if (cp < 32 || cp == 127)
			cp = '?';
		unsigned bytes = cp < 128 ? 1 : cp < 2048 ? 2 : 3;
		if (written + bytes >= capacity)
			break;
		if (bytes == 3) {
			out[written++] = (char)(0xe0 | (cp >> 12));
			out[written++] = (char)(0x80 | ((cp >> 6) & 63));
		} else if (bytes == 2)
			out[written++] = (char)(0xc0 | (cp >> 6));
		out[written++] = (char)(bytes == 1 ? cp : 0x80 | (cp & 63));
	}
	out[written] = 0;
}

void XwaNetworkMetadata_FromUtf8(char* out, size_t capacity, const char* text) {
	size_t written = 0;
	const uint8_t* source = (const uint8_t*)text;
	if (!capacity)
		return;
	while (*source && written + 1 < capacity) {
		unsigned lead = *source++, cp = lead, extra = 0, minimum = 0;
		if (lead >= 0xc2 && lead <= 0xdf) {
			cp &= 31;
			extra = 1;
			minimum = 128;
		} else if (lead >= 0xe0 && lead <= 0xef) {
			cp &= 15;
			extra = 2;
			minimum = 2048;
		} else if (lead >= 0xf0 && lead <= 0xf4) {
			cp &= 7;
			extra = 3;
			minimum = 65536;
		} else if (lead >= 128)
			cp = 0;
		for (unsigned i = 0; i < extra; ++i) {
			if ((*source & 0xc0) != 0x80) {
				cp = 0;
				break;
			}
			cp = (cp << 6) | (*source++ & 63);
		}
		unsigned byte = '?';
		if (cp >= minimum && cp <= 0x10ffff && !(cp >= 0xd800 && cp <= 0xdfff)) {
			if ((cp >= 32 && cp < 127) || (cp >= 160 && cp <= 255))
				byte = cp;
			else
				for (unsigned i = 0; i < 32; ++i)
					if (cp && cp == g_windows1252[i]) {
						byte = 128 + i;
						break;
					}
		}
		out[written++] = (char)byte;
	}
	out[written] = 0;
}

static void XwaNetworkMetadata_Add(XwaNetworkMetadata* out, const NetPlayerInfo* player) {
	unsigned index = out->room.players;
	if (!player || !player->playerId || player->readyFlag != 1 || index == 8)
		return;
	for (unsigned i = 0; i < index; ++i)
		if (out->players[i] == (DPID)player->playerId)
			return;
	out->players[index] = (DPID)player->playerId;
	XwaNetworkMetadata_ToUtf8(out->room.roster[index].name, sizeof(out->room.roster[index].name),
							  player->sessionName, sizeof(player->sessionName));
	if (!out->room.roster[index].name[0])
		strcpy(out->room.roster[index].name, "No name");
	unsigned rating = (uint8_t)player->playerName[0];
	out->room.roster[index].rating = rating ? (uint8_t)(rating - 1) : 0;
	++out->room.players;
}

/* The lobby server accepts no control characters, and at most 63 bytes. */
static void XwaNetworkMetadata_ModName(char* out, size_t capacity, const char* name) {
	size_t written = 0;
	while (*name) {
		const uint8_t* source = (const uint8_t*)name;
		size_t bytes = source[0] < 0xc0 ? 1 : source[0] < 0xe0 ? 2 : source[0] < 0xf0 ? 3 : 4;
		const int control = source[0] < 32 || source[0] == 127 ||
							(source[0] == 0xc2 && source[1] >= 0x80 && source[1] < 0xa0);
		if (!control && written + bytes >= capacity)
			break;
		while (bytes-- && *name) {
			if (!control)
				out[written++] = *name;
			++name;
		}
	}
	out[written] = 0;
}

void XwaNetworkMetadata_Build(XwaNetworkMetadata* out, int accepting) {
	memset(out, 0, sizeof(*out));
	out->room.max_players = 8;
	out->room.password_required = g_gameConfig.requirePassword != 0;
	XwaNetworkMetadata_ToUtf8(out->room.name, sizeof(out->room.name), g_frontState.netSessionName,
							  sizeof(g_frontState.netSessionName));
	if (!out->room.name[0])
		strcpy(out->room.name, "Internet game.");
	out->room.mod.present = 1;
	XwaNetworkMetadata_ModName(out->room.mod.name, sizeof(out->room.mod.name), XwaPort_ModName());
	strcpy(out->room.mod.checksum, XwaModChecksum_Running());
	int directory = g_pilotData.missionDirectoryId;
	if ((unsigned)directory < 6 && g_pilotData.missionDescriptionIds[directory] >= 0) {
		out->room.mission.present = 1;
		out->room.mission.directory = (uint8_t)directory;
		out->room.mission.id = g_pilotData.missionDescriptionIds[directory];
		if (directory == MISSION_DIRECTORY_SKIRMISH)
			XwaNetworkMetadata_ToUtf8(out->room.mission.name, sizeof(out->room.mission.name),
									  g_combatSimSkirmishFileName, sizeof(g_combatSimSkirmishFileName));
	}
	if (g_missionSetupRosterAuthoritative) {
		for (unsigned i = 0; i < 8; ++i)
			XwaNetworkMetadata_Add(out, Net_FindPlayer(g_mpRoster[i].playerId));
	} else {
		int count;
		NetPlayerInfo* players = Net_GetPlayerRoster(&count);
		for (int i = 0; i < count && i < 32; ++i)
			XwaNetworkMetadata_Add(out, &players[i]);
	}
	out->room.joinable = accepting && !g_missionSetupRosterAuthoritative && out->room.players < 8;
}
