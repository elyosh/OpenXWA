#include "xwa_runtime/net/flight_checksum.h"

#include "aeron/collision/hash.h"
#include "aeron/log.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/object/object.h"
#include "xwa/flight/player/player.h"
#include "xwa/flight/yard.h"
#include "xwa/net/net_packets.h"
#include "xwa/net/net_session.h"
#include "xwa_runtime/net/flight_packets.h"
#include "xwa_runtime/net/flight_resync.h"

#include <stddef.h>
#include <stdio.h>
#include <string.h>

typedef enum WorldPart {
	PART_OBJECTS,
	PART_MOBILE_OBJECTS,
	PART_CRAFT,
	PART_WARHEADS,
	PART_CHARACTERS,
	PART_FLIGHT_GROUPS,
	PART_MISSION,
	PART_PROVING_GROUNDS,
	PART_TIMERS_AND_PLANS,
	PART_RANDOM_SEED,
	PART_PLAYERS,
	PART_CRAFT_EXTENSION,
	PART_PORT_STATE,
	PART_COUNT
} WorldPart;

static const char* const s_partNames[PART_COUNT] = { "objects",     "mobile objects",  "craft",
													 "warheads",    "characters",      "flight groups",
													 "mission",     "proving grounds", "timers and AI plans",
													 "random seed", "players",         "craft extension",
													 "port state" };

typedef char checksum_parts_match[(int)PART_COUNT == (int)XWA_FLIGHT_CHECKSUM_PARTS ? 1 : -1];

enum {
	PACKET_SIZE = 8 + 4 * PART_COUNT,
	/* The original leaves out the same bytes. In the object, the pointer to its
	 * mobile object. In the mobile object, the vectors that the drawing also
	 * calculates, and the pointers. In the craft, the name of its cargo and a
	 * pointer. */
	OBJECT_BYTES = offsetof(FlightSerializedObjectRecord, mobj),
	MOBILE_OBJECT_BYTES = offsetof(FlightSerializedMobileObject, moveVectorDirty),
	CRAFT_BYTES = 985
};

typedef char
	checksum_ticks_fit_world_messages[XWA_FLIGHT_CHECKSUM_TICKS % XWA_FLIGHT_WORLD_TICKS == 0 ? 1 : -1];

static struct {
	/* The checksums of the last compared world of this computer. */
	int tick;
	uint32_t parts[PART_COUNT];
	/* One bit per different part, for each player: the log only gets changes. */
	unsigned int different_parts[XWA_INPUT_HISTORY_PLAYER_COUNT];
	int compared;
	int different;
} g_checksum;

static void XwaFlightChecksum_Add(uint64_t* hash, const uint8_t* data, size_t size) {
	*hash = Aeron_Xxh64(data, size, *hash);
}

/* Returns the end of the objects. */
static size_t XwaFlightChecksum_AddObjects(uint64_t* hashes, const uint8_t* image, size_t end) {
	size_t at = 0;

	for (uint32_t slot = 0; slot < g_regionObjectSlotEnd && at < end; ++slot) {
		XwaWorldStateRecords records;

		XwaWorldState_FindRecords(image + at, &records);
		XwaFlightChecksum_Add(&hashes[PART_OBJECTS], image + at, 2);
		if (records.object != NULL)
			XwaFlightChecksum_Add(&hashes[PART_OBJECTS], records.object, OBJECT_BYTES);
		if (records.mobile != NULL)
			XwaFlightChecksum_Add(&hashes[PART_MOBILE_OBJECTS], records.mobile, MOBILE_OBJECT_BYTES);
		if (records.craft != NULL)
			XwaFlightChecksum_Add(&hashes[PART_CRAFT], records.craft, CRAFT_BYTES);
		if (records.warhead != NULL)
			XwaFlightChecksum_Add(&hashes[PART_WARHEADS], records.warhead,
								  sizeof(FlightSerializedWarheadGuidanceState));
		if (records.character != NULL)
			XwaFlightChecksum_Add(&hashes[PART_CHARACTERS], records.character,
								  sizeof(FlightSerializedMobileObjectCharData));
		at += records.size;
	}
	return at;
}

/* Adds the next `size` bytes to a part and moves past them. */
static void XwaFlightChecksum_AddNext(uint64_t* hash, const uint8_t* image, size_t* at, size_t size) {
	XwaFlightChecksum_Add(hash, image + *at, size);
	*at += size;
}

int XwaFlightChecksum_Calculate(const XwaFlightWorldImage* world, uint32_t* parts) {
	const uint8_t* image = world->data;
	const XwaWorldStateSections* sections = &world->sections;
	const XwaFlightCheckpointLayout* port = &world->port;
	uint64_t hashes[PART_COUNT] = { 0 };
	size_t at;

	if (sections->missionEnd < sections->objectsEnd || sections->playersEnd < sections->missionEnd ||
		port->start < sections->playersEnd || port->explosionsStart < port->start ||
		port->explosionsEnd < port->explosionsStart || port->end < port->explosionsEnd ||
		port->end != world->size)
		return 0;
	at = XwaFlightChecksum_AddObjects(hashes, image, sections->objectsEnd);
	if (at != sections->objectsEnd)
		return 0;
	XwaFlightChecksum_AddNext(&hashes[PART_FLIGHT_GROUPS], image, &at,
							  sizeof(g_missionFgStats[0]) * (size_t)g_missionHeader.numFlightGroups);
	XwaFlightChecksum_AddNext(&hashes[PART_MISSION], image, &at, sizeof(FlightSerializedMissionStateBlock));
	if (g_provingGroundsModeActive)
		XwaFlightChecksum_AddNext(&hashes[PART_PROVING_GROUNDS], image, &at, sizeof(g_yardContext));
	if (at + 2 > sections->missionEnd)
		return 0;
	XwaFlightChecksum_AddNext(&hashes[PART_TIMERS_AND_PLANS], image, &at, sections->missionEnd - 2 - at);
	XwaFlightChecksum_AddNext(&hashes[PART_RANDOM_SEED], image, &at, 2);
	XwaFlightChecksum_AddNext(&hashes[PART_PLAYERS], image, &at, sections->playersEnd - at);
	XwaFlightChecksum_AddNext(&hashes[PART_CRAFT_EXTENSION], image, &at, port->start - at);
	/* The records of the explosions have copies of the vectors that the mobile
	 * objects' checksum leaves out. */
	XwaFlightChecksum_AddNext(&hashes[PART_PORT_STATE], image, &at, port->explosionsStart - at);
	at = port->explosionsEnd;
	XwaFlightChecksum_AddNext(&hashes[PART_PORT_STATE], image, &at, port->end - at);
	for (int i = 0; i < PART_COUNT; ++i) {
		parts[i] = (uint32_t)(hashes[i] ^ (hashes[i] >> 32));
	}
	return 1;
}

void XwaFlightChecksum_Begin(void) {
	memset(&g_checksum, 0, sizeof(g_checksum));
	g_checksum.tick = -1;
}

void XwaFlightChecksum_WorldSaved(void) {
	const XwaFlightWorldImage image = { g_worldStateBuffer, (size_t)g_worldStateSize, g_xwaWorldStateSections,
										*XwaFlightCheckpoint_Layout() };
	uint32_t packet[PACKET_SIZE / 4];

	if (g_serverTickTime % XWA_FLIGHT_CHECKSUM_TICKS != 0)
		return;
	if (!XwaFlightChecksum_Calculate(&image, g_checksum.parts)) {
		Aeron_LogError("xwa.network", "world image: unexpected layout at tick %d, no checksums",
					   g_serverTickTime);
		g_checksum.tick = -1;
		return;
	}
	g_checksum.tick = g_serverTickTime;
	XwaFlightResync_WorldCompared(g_checksum.tick, &image, g_checksum.parts);
	packet[1] = (uint32_t)g_serverTickTime;
	memcpy(&packet[2], g_checksum.parts, sizeof(g_checksum.parts));
	if (NetSession_GetLocalPlayerId()) {
		packet[0] = NET_PACKET_SERVER_CHECKSUM;
		NetSession_BroadcastPacketToPlayers(packet, PACKET_SIZE);
	} else {
		packet[0] = NET_PACKET_WORLD_CHECKSUM;
		NetSession_SendPacket(NetSession_GetHostDplayId(), packet, PACKET_SIZE);
	}
}

static void XwaFlightChecksum_LogDifference(int player, unsigned int different) {
	char names[256];
	size_t length = 0;

	if (different == 0) {
		Aeron_LogInfo("xwa.network", "tick %d: the world is the same as the one of player %d again",
					  g_checksum.tick, player);
		return;
	}
	for (int i = 0; i < PART_COUNT; ++i) {
		if (different & (1u << i))
			length += (size_t)snprintf(names + length, sizeof(names) - length, "%s%s", length ? ", " : "",
									   s_partNames[i]);
	}
	Aeron_LogWarn("xwa.network", "tick %d: the world is different from the one of player %d: %s",
				  g_checksum.tick, player, names);
}

void XwaFlightChecksum_HandlePacket(int player, const uint32_t* packet, int size) {
	const uint32_t expected =
		NetSession_GetLocalPlayerId() ? NET_PACKET_WORLD_CHECKSUM : NET_PACKET_SERVER_CHECKSUM;
	unsigned int different = 0;

	/* The host also receives its own packet. */
	if (packet[0] != expected || size != PACKET_SIZE || (int)packet[1] != g_checksum.tick)
		return;
	for (int i = 0; i < PART_COUNT; ++i) {
		if (packet[2 + i] != g_checksum.parts[i])
			different |= 1u << i;
	}
	++g_checksum.compared;
	g_checksum.different += different != 0;
	if (different != g_checksum.different_parts[player])
		XwaFlightChecksum_LogDifference(player, different);
	g_checksum.different_parts[player] = different;
	if (different && !NetSession_GetLocalPlayerId())
		XwaFlightResync_Request(g_checksum.tick);
}

void XwaFlightChecksum_Counts(int* compared, int* different) {
	*compared = g_checksum.compared;
	*different = g_checksum.different;
}
