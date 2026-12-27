#include "xwa_runtime/net/network_packets.h"

#include "aeron/aeron.h"
#include "aeron/byte_order.h"
#include "xwa/assets/ship_list.h"
#include "xwa/config/pilot.h"
#include "xwa/frontend/frontend_mission.h"
#include "xwa/frontend/frontend_resources.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/net/frontend_net.h"
#include "xwa/net/net.h"
#include "xwa/net/net_packets.h"
#include "xwa_runtime/net/network_session.h"

#include <stddef.h>
#include <string.h>

/* The data of the state packets, as MissionSetup_BroadcastStatePacket writes
 * it. All sizes and offsets below don't count the packet type. */
enum {
	STATE_NAME_SIZE = 32,
	STATE_DIRECTORY = 32,
	STATE_ROSTER = 37,
	STATE_ROSTER_ENTRY_SIZE = 12,
	STATE_CRAFT_SELECTION = 137,
	STATE_TEAM_COUNT = 141,
	STATE_SLOTS = 164,
	/* The slots, then craftJumping and aiOpponents. */
	STATE_SIZE = STATE_SLOTS + 16 * sizeof(CombatSimSlot) + 2,
	SKIRMISH_NAMES_SIZE = 16 * 20,
	SKIRMISH_SIZE = SKIRMISH_NAMES_SIZE + 64,
	CHAT_CHUNK_SIZE = 400,
	CHAT_LOG_SIZE = 1024,
	SLOT_NAME_SIZE = 20
};

/* The packets that the frontend sends, and their smallest size. All others are
 * dropped, for example those that are left from a flight. */
static const struct {
	uint8_t type;
	uint16_t size;
} s_packetSizes[] = {
	{ NET_PACKET_FRONTEND_GAME_STARTED, 4 },
	{ NET_PACKET_STATE, STATE_SIZE },
	{ NET_PACKET_JOIN_REQUEST, 20 },
	{ NET_PACKET_TEAM_GOAL_TYPE, 8 },
	{ NET_PACKET_GAME_FULL, 0 },
	{ NET_PACKET_PLAYER_ADMITTED, 4 },
	{ NET_PACKET_HOST_CANCELLED, 0 },
	{ NET_PACKET_PLAYER_LEFT, 0 },
	{ NET_PACKET_SLOT_NAME, 4 + SLOT_NAME_SIZE },
	{ NET_PACKET_STATE_LEAVE_DEBRIEFING, STATE_SIZE },
	{ NET_PACKET_STATE_ENTER_BRIEFING, STATE_SIZE },
	{ NET_PACKET_DRAGGED_PLAYER, 4 },
	{ NET_PACKET_SLOT, 4 + sizeof(CombatSimSlot) },
	{ NET_PACKET_CHAT, 1 },
	{ NET_PACKET_SKIRMISH_METADATA, SKIRMISH_SIZE },
	{ NET_PACKET_STATE_CLEAR_READY, STATE_SIZE },
	{ NET_PACKET_READY_QUERY, 4 },
	{ NET_PACKET_PLAYER_READY, 0 },
	{ NET_PACKET_PLAYER_UNREADY, 0 },
	{ NET_PACKET_RETURN_TO_SETUP, 0 },
	{ NET_PACKET_GAME_OPTIONS, 23 },
	{ NET_PACKET_PLAYER_KICKED, 0 },
	{ NET_PACKET_SESSION_CANCELLED, 0 },
	{ NET_PACKET_VERSION_MISMATCH, 0 },
	{ NET_PACKET_PASSWORD_REQUIRED, 0 },
	{ NET_PACKET_ROSTER_LOCKED, 0 },
	{ NET_PACKET_LAUNCH_COUNTDOWN, 4 },
	{ NET_PACKET_RETURN_TO_MISSION_SELECTION, 0 },
	{ NET_PACKET_CHAT_SYNC_REQUEST, 0 },
	{ NET_PACKET_CHAT_SYNC_CHUNK, 4 },
	{ NET_PACKET_LOBBY_SELECTION, offsetof(MissionSetupLobbySelectionPayload, players) },
	{ NET_PACKET_LAUNCH_MISSION, 0 },
	{ NET_PACKET_READY_ROSTER, 8 },
};

/* The game logs these packets because they show who joined or left and why a
 * game started or ended. */
static const struct {
	uint8_t type;
	const char* text;
} s_loggedPackets[] = {
	{ NET_PACKET_FRONTEND_GAME_STARTED, "game already started" },
	{ NET_PACKET_JOIN_REQUEST, "join request" },
	{ NET_PACKET_GAME_FULL, "game full" },
	{ NET_PACKET_PLAYER_ADMITTED, "player admitted" },
	{ NET_PACKET_HOST_CANCELLED, "host left" },
	{ NET_PACKET_PLAYER_LEFT, "player left" },
	{ NET_PACKET_STATE_LEAVE_DEBRIEFING, "debriefing ended" },
	{ NET_PACKET_STATE_ENTER_BRIEFING, "briefing started" },
	{ NET_PACKET_RETURN_TO_SETUP, "return to the mission setup" },
	{ NET_PACKET_PLAYER_KICKED, "player removed by the host" },
	{ NET_PACKET_SESSION_CANCELLED, "game cancelled by the host" },
	{ NET_PACKET_VERSION_MISMATCH, "different version" },
	{ NET_PACKET_PASSWORD_REQUIRED, "wrong password" },
	{ NET_PACKET_ROSTER_LOCKED, "host not accepting players" },
	{ NET_PACKET_RETURN_TO_MISSION_SELECTION, "return to the mission selection" },
	{ NET_PACKET_LAUNCH_MISSION, "mission launch" },
};

static void XwaNetworkPackets_LogEvent(int sender, int type, const uint8_t* data, unsigned int size) {
	for (size_t i = 0; i < sizeof(s_loggedPackets) / sizeof(s_loggedPackets[0]); ++i) {
		if (s_loggedPackets[i].type != type) {
			continue;
		}
		if (type == NET_PACKET_PLAYER_ADMITTED && size >= 4) {
			Aeron_LogInfo("xwa.network", "received from player id %d: player id %u admitted", sender,
						  Aeron_ReadU32Le(data));
		} else {
			Aeron_LogInfo("xwa.network", "received from player id %d: %s", sender, s_loggedPackets[i].text);
		}
		return;
	}
}

void XwaNetworkPackets_LogLoss(XwaNetworkLoss loss, int player_id) {
	static const char* const texts[] = { "missing packet, requesting it again",
										 "lost packet, continuing without it", "receive queue full" };
	static struct {
		uint64_t next;
		unsigned int hidden;
	} s_log[sizeof(texts) / sizeof(texts[0])];
	const uint64_t now = Aeron_NowUs();

	if (now < s_log[loss].next) {
		++s_log[loss].hidden;
		return;
	}
	Aeron_LogWarn("xwa.network", "%s (player id %d, %u similar lines skipped)", texts[loss], player_id,
				  s_log[loss].hidden);
	s_log[loss].next = now + 1000000;
	s_log[loss].hidden = 0;
}

int XwaNetworkPackets_CheckWire(const NetSessionWirePacket* wire, uint32_t size) {
	const uint8_t* bytes = (const uint8_t*)wire;
	unsigned int type;
	/* The header, and the number of the channel in a packet that is sent again. */
	unsigned int start;
	unsigned int data_size;

	if (size < sizeof(wire->header) || size > sizeof(*wire)) {
		return 0;
	}
	type = wire->header & 0x7f;
	start = (wire->header & 0x8080) == 0x80 ? 3 : 2;
	if (type >= NET_PACKET_RESYNC_CHECKSUMS && type < NET_PACKET_PROBE_REQUEST) {
		return size >= start;
	}
	/* The other types have their size, and end with the previous packet or
	   NET_PACKET_NOP. */
	if (size < start + 3) {
		return 0;
	}
	data_size = Aeron_ReadU16Le(bytes + start);
	if (start + 2 + data_size + 1 > size) {
		return 0;
	}
	switch (type) {
		case NET_PACKET_KEEPALIVE_ACK:
		case NET_PACKET_KEEPALIVE:
			return start == 2 && data_size >= 16;
		case NET_PACKET_WORLD_NACK:
		case NET_PACKET_NACK:
			return start == 2 && data_size >= 8;
		default:
			return 1;
	}
}

static int XwaNetworkPackets_CheckSlot(const uint8_t* data, int directory) {
	const int flight_group_count =
		(int)(sizeof(g_frontendMission->flightGroups) / sizeof(g_frontendMission->flightGroups[0]));
	CombatSimSlot slot;
	int ship;

	memcpy(&slot, data, sizeof(slot));
	if (slot.fgIndex >= flight_group_count || slot.craftType >= SHIP_TYPE_TO_SHIP_LIST_CAPACITY) {
		return 0;
	}
	/* -1 is a slot without a flight group. */
	if (slot.fgIndex < 0 &&
		(slot.ownerPlayerId != 0 || (directory == MISSION_DIRECTORY_SKIRMISH && slot.craftType != 0))) {
		return 0;
	}
	ship = g_shipTypeToShipListIndex[slot.craftType];
	return ship >= 0;
}

static void XwaNetworkPackets_FixRating(uint8_t* rating) {
	if (Aeron_ReadU32Le(rating) > XWA_NETWORK_MAX_RATING) {
		Aeron_WriteU32Le(rating, 0);
	}
}

/* 16 slots are shared between the teams, so 9 or more teams would get numbers
 * above 9. The game offers 2, 4 and 8 teams, and 3 ways to choose the craft. */
static int XwaNetworkPackets_CheckOptions(int team_count, int craft_selection) {
	return team_count >= 1 && team_count <= 8 && craft_selection <= 2;
}

int XwaNetworkPackets_CheckDirectory(int directory) {
	return directory == MISSION_DIRECTORY_SKIRMISH || directory == MISSION_DIRECTORY_MELEE ||
		   directory == MISSION_DIRECTORY_TOUR;
}

static int XwaNetworkPackets_CheckState(uint8_t* data) {
	const int directory = data[STATE_DIRECTORY];

	if (!XwaNetworkPackets_CheckDirectory(directory) ||
		!XwaNetworkPackets_CheckOptions(data[STATE_TEAM_COUNT], data[STATE_CRAFT_SELECTION])) {
		return 0;
	}
	for (int i = 0; i < 16; ++i) {
		if (!XwaNetworkPackets_CheckSlot(data + STATE_SLOTS + i * (int)sizeof(CombatSimSlot), directory)) {
			return 0;
		}
	}
	data[STATE_NAME_SIZE - 1] = 0;
	for (int i = 0; i < 8; ++i) {
		XwaNetworkPackets_FixRating(data + STATE_ROSTER + i * STATE_ROSTER_ENTRY_SIZE + 4);
	}
	return 1;
}

static int XwaNetworkPackets_CheckData(int sender, int type, uint8_t* data, unsigned int size) {
	const uint32_t first = size >= 4 ? Aeron_ReadU32Le(data) : 0;

	switch (type) {
		case NET_PACKET_STATE:
		case NET_PACKET_STATE_LEAVE_DEBRIEFING:
		case NET_PACKET_STATE_ENTER_BRIEFING:
		case NET_PACKET_STATE_CLEAR_READY:
			/* In the original, the clients also send their copy when they enter
			   the debriefing, and the host uses it even if it is old. */
			return sender == Net_GetHostPlayerId() && XwaNetworkPackets_CheckState(data);
		case NET_PACKET_READY_ROSTER: {
			const uint32_t count = Aeron_ReadU32Le(data + 4);

			if (count > 8 || size < 8 + count * STATE_ROSTER_ENTRY_SIZE) {
				return 0;
			}
			for (uint32_t i = 0; i < count; ++i) {
				XwaNetworkPackets_FixRating(data + 8 + i * STATE_ROSTER_ENTRY_SIZE + 4);
			}
			return 1;
		}
		case NET_PACKET_LOBBY_SELECTION: {
			const uint32_t count =
				Aeron_ReadU32Le(data + offsetof(MissionSetupLobbySelectionPayload, readyOrRosterCount));

			return count <= 8 && size >= offsetof(MissionSetupLobbySelectionPayload, players) +
											 count * sizeof(MissionSetupLobbyPlayerRecord);
		}
		case NET_PACKET_PLAYER_ADMITTED:
			return sender == Net_GetHostPlayerId() &&
				   (XwaNetworkSession_GetStatus().state != XWA_NETWORK_SESSION_ADMISSION ||
					XwaNetworkSession_Admission(sender, (int)first));
		case NET_PACKET_GAME_OPTIONS:
			return XwaNetworkPackets_CheckOptions(data[8], data[4]);
		case NET_PACKET_SLOT:
			return first < 16 && XwaNetworkPackets_CheckSlot(data + 4, g_pilotData.missionDirectoryId);
		case NET_PACKET_SLOT_NAME:
			data[4 + SLOT_NAME_SIZE - 1] = 0;
			return first < 16;
		case NET_PACKET_SKIRMISH_METADATA:
			for (int i = SLOT_NAME_SIZE; i <= SKIRMISH_NAMES_SIZE; i += SLOT_NAME_SIZE) {
				data[i - 1] = 0;
			}
			data[SKIRMISH_SIZE - 1] = 0;
			return 1;
		case NET_PACKET_TEAM_GOAL_TYPE:
			return first < 10;
		case NET_PACKET_CHAT_SYNC_CHUNK: {
			const unsigned int length = size - 4;
			const unsigned int used = first ? (unsigned int)g_frontendChatLogUsedBytes : 0;

			/* The last byte ends the text. */
			return g_frontendChatLogBuffer != NULL && first <= 2 &&
				   first * CHAT_CHUNK_SIZE + length < CHAT_LOG_SIZE && used + length < CHAT_LOG_SIZE;
		}
		default:
			return 1;
	}
}

int XwaNetworkPackets_CheckFrontend(int sender, void* packet, unsigned int size) {
	int type;

	if (size < 4) {
		return 0;
	}
	type = (int)Aeron_ReadU32Le(packet);
	size -= 4;
	for (size_t i = 0; i < sizeof(s_packetSizes) / sizeof(s_packetSizes[0]); ++i) {
		if (s_packetSizes[i].type != type) {
			continue;
		}
		if (size >= s_packetSizes[i].size &&
			XwaNetworkPackets_CheckData(sender, type, (uint8_t*)packet + 4, size)) {
			XwaNetworkPackets_LogEvent(sender, type, (const uint8_t*)packet + 4, size);
			return 1;
		}
		Aeron_LogWarn("xwa.network", "dropped packet %d from player id %d (%u bytes)", type, sender, size);
		return 0;
	}
	return 0;
}

int XwaNetworkPackets_HasMission(void) {
	const int directory = g_pilotData.missionDirectoryId;

	/* The host sends all data of a skirmish. */
	if (directory == MISSION_DIRECTORY_SKIRMISH) {
		return 1;
	}
	MissionSetup_LoadMissionList((MissionDirectoryId)directory);
	for (int i = 0; g_missionList != NULL && i < g_missionCount; ++i) {
		if (g_missionList[i].missionIdx == g_pilotData.missionDescriptionIds[directory]) {
			return 1;
		}
	}
	return 0;
}
