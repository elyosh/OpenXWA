#include "xwa_runtime/net/flight_resync.h"

#include "aeron/byte_order.h"
#include "aeron/collision/hash.h"
#include "aeron/log.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/player/player.h"
#include "xwa/net/flight_sync.h"
#include "xwa/net/net_packets.h"
#include "xwa/net/net_session.h"
#include "xwa_runtime/models/names.h"
#include "xwa_runtime/runtime/state_cursor.h"
#include "xwa_runtime/runtime/world_state.h"

#include <stddef.h>
#include <stdlib.h>
#include <string.h>

enum {
	/* The largest packet of the original's flight. */
	PACKET_BYTES = 504,
	CHECKSUMS_HEADER_BYTES = 12,
	PACKET_CHECKSUMS = (PACKET_BYTES - CHECKSUMS_HEADER_BYTES) / 4,
	CHUNK_HEADER_BYTES = 12,
	CHUNK_BYTES = PACKET_BYTES - CHUNK_HEADER_BYTES,
	APPLY_BYTES = 20 + 7 * 4 + XWA_FLIGHT_CHECKSUM_PARTS * 4,
	ACK_BYTES = 12,
	PIECE_HEADER_BYTES = 4,
	/* The size of a piece after the objects. */
	BLOCK_BYTES = 512,
	/* The most chunks on the way to the client. The original sends 16. More
	 * chunks need fewer round trips, but aeron's queue has 256 packets, also
	 * for the packets of the flight. */
	WINDOW_BYTES = 64 * CHUNK_BYTES,
	ACK_AFTER_BYTES = 16 * CHUNK_BYTES,
	FRAME_CHUNKS = 16,
	/* A repair stops when no data has arrived between this many comparisons. */
	IDLE_COMPARISONS = 2,
	/* These limit the log when the worlds stay different for a whole flight. */
	LOGGED_DIFFERENCES = 16,
	LOGGED_REPAIRS = 20
};

typedef struct ResyncBuffer {
	uint8_t* data;
	size_t size;
	size_t capacity;
} ResyncBuffer;

typedef struct ResyncPiece {
	size_t start;
	size_t size;
	uint32_t checksum;
} ResyncPiece;

typedef struct ResyncPieces {
	ResyncPiece* items;
	uint32_t count;
	uint32_t capacity;
} ResyncPieces;

typedef struct ResyncMessageHeader {
	int tick;
	unsigned int departed;
	int count;
} ResyncMessageHeader;

static struct {
	/* The last compared world, in g_worldStateDupBuffer. -1: none. During a
	 * repair, the client keeps the world that is repaired. */
	int tick;
	XwaFlightWorldImage image;
	uint32_t checksums[XWA_FLIGHT_CHECKSUM_PARTS];
	ResyncPieces pieces;
	/* Client: the checksums are sent, and the data is arriving. Host: the
	 * checksums are arriving, or the data is sent. */
	int active;
	/* The data of the different pieces, and how much of it arrived. */
	ResyncBuffer data;
	size_t arrived;
	size_t last_arrived;
	int idle;

	/* Client: the world messages after the copy, and the next one that must
	 * run again. */
	ResyncBuffer messages;
	size_t next_message;
	size_t acknowledged;
	int logged_repairs;

	/* Host */
	int player;
	int dplay_id;
	int data_tick;
	uint32_t* client_checksums;
	uint32_t client_pieces;
	uint32_t client_checksums_arrived;
	size_t sent;
	uint32_t apply[APPLY_BYTES / 4];
} g_resync;

static uint32_t g_packet[PACKET_BYTES / sizeof(uint32_t)];

static int XwaFlightResync_Reserve(ResyncBuffer* buffer, size_t size) {
	size_t capacity = buffer->capacity ? buffer->capacity : 64 * 1024;
	uint8_t* data;

	if (size <= buffer->capacity)
		return 1;
	while (capacity < size)
		capacity *= 2;
	data = realloc(buffer->data, capacity);
	if (data == NULL)
		return 0;
	buffer->data = data;
	buffer->capacity = capacity;
	return 1;
}

static int XwaFlightResync_Append(ResyncBuffer* buffer, const void* data, size_t size) {
	if (!XwaFlightResync_Reserve(buffer, buffer->size + size))
		return 0;
	memcpy(buffer->data + buffer->size, data, size);
	buffer->size += size;
	return 1;
}

static void XwaFlightResync_Stop(void) {
	g_resync.active = 0;
	g_resync.data.size = 0;
	g_resync.arrived = g_resync.last_arrived = g_resync.acknowledged = g_resync.sent = 0;
	g_resync.idle = 0;
	g_resync.client_checksums_arrived = 0;
}

void XwaFlightResync_End(void) {
	free(g_resync.pieces.items);
	free(g_resync.data.data);
	free(g_resync.messages.data);
	free(g_resync.client_checksums);
	memset(&g_resync, 0, sizeof(g_resync));
	g_resync.tick = -1;
}

void XwaFlightResync_Begin(void) { XwaFlightResync_End(); }

static uint32_t XwaFlightResync_Fold(uint64_t hash) { return (uint32_t)(hash ^ (hash >> 32)); }

static int XwaFlightResync_AddPiece(ResyncPieces* pieces, size_t start, size_t size, uint64_t hash) {
	if (pieces->count == pieces->capacity) {
		const uint32_t capacity = pieces->capacity ? pieces->capacity * 2 : 4096;
		ResyncPiece* items = realloc(pieces->items, capacity * sizeof(*items));

		if (items == NULL)
			return 0;
		pieces->items = items;
		pieces->capacity = capacity;
	}
	pieces->items[pieces->count].start = start;
	pieces->items[pieces->count].size = size;
	pieces->items[pieces->count].checksum = XwaFlightResync_Fold(hash);
	++pieces->count;
	return 1;
}

/* The drawing also calculates the vectors of a mobile object, so they aren't
 * in its checksum. The pointers are: they tell which records are used. */
static uint64_t XwaFlightResync_ObjectHash(const uint8_t* entry, const XwaWorldStateRecords* records) {
	const uint8_t* end = entry + records->size;
	const uint8_t* vectors;
	const uint8_t* pointers;

	if (records->mobile == NULL)
		return Aeron_Xxh64(entry, records->size, 0);
	vectors = records->mobile + offsetof(FlightSerializedMobileObject, moveVectorDirty);
	pointers = records->mobile + offsetof(FlightSerializedMobileObject, pWarheadGuidance);
	return Aeron_Xxh64(pointers, (size_t)(end - pointers), Aeron_Xxh64(entry, (size_t)(vectors - entry), 0));
}

/* Finds the pieces of the copy. */
static int XwaFlightResync_FindPieces(void) {
	const uint8_t* data = g_resync.image.data;
	ResyncPieces* pieces = &g_resync.pieces;
	size_t at = 0;

	pieces->count = 0;
	for (uint32_t slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		XwaWorldStateRecords records;

		if (at >= g_resync.image.sections.objectsEnd)
			return 0;
		XwaWorldState_FindRecords(data + at, &records);
		if (!XwaFlightResync_AddPiece(pieces, at, records.size,
									  XwaFlightResync_ObjectHash(data + at, &records)))
			return 0;
		at += records.size;
	}
	if (at != g_resync.image.sections.objectsEnd)
		return 0;
	while (at < g_resync.image.size) {
		const size_t left = g_resync.image.size - at;
		const size_t size = left < BLOCK_BYTES ? left : BLOCK_BYTES;

		if (!XwaFlightResync_AddPiece(pieces, at, size, Aeron_Xxh64(data + at, size, 0)))
			return 0;
		at += size;
	}
	return pieces->count <= UINT16_MAX;
}

/* Returns whether a running repair still makes progress. */
static int XwaFlightResync_IsProgressing(void) {
	const size_t arrived = g_resync.arrived + g_resync.client_checksums_arrived;

	if (arrived != g_resync.last_arrived) {
		g_resync.last_arrived = arrived;
		g_resync.idle = 0;
	} else if (++g_resync.idle >= IDLE_COMPARISONS) {
		Aeron_LogWarn("xwa.network", "world repair stopped: no packets since %zu bytes", g_resync.arrived);
		XwaFlightResync_Stop();
	}
	return g_resync.active;
}

void XwaFlightResync_WorldCompared(int tick, const XwaFlightWorldImage* image, const uint32_t* checksums) {
	const int host = NetSession_GetLocalPlayerId() != 0;

	if (g_resync.active && XwaFlightResync_IsProgressing()) {
		if (!host)
			return;
		/* The rest of the client's checksums would be for the old copy. */
		if (!g_resync.data.size)
			XwaFlightResync_Stop();
	}
	memcpy(g_worldStateDupBuffer, image->data, image->size);
	g_resync.tick = tick;
	g_resync.image = *image;
	g_resync.image.data = g_worldStateDupBuffer;
	memcpy(g_resync.checksums, checksums, sizeof(g_resync.checksums));
	/* Only the messages after this world are needed. The others are behind
	 * the next one that runs again. */
	g_resync.messages.size -= g_resync.next_message;
	if (g_resync.messages.size)
		memmove(g_resync.messages.data, g_resync.messages.data + g_resync.next_message,
				g_resync.messages.size);
	g_resync.next_message = 0;
}

void XwaFlightResync_Request(int tick) {
	uint32_t first = 0;

	if (g_resync.active || tick != g_resync.tick)
		return;
	if (!XwaFlightResync_FindPieces()) {
		Aeron_LogError("xwa.network", "world repair: the world of tick %d has an unexpected layout", tick);
		return;
	}
	Aeron_LogInfo("xwa.network", "world repair: asking the host for the world of tick %d", tick);
	XwaFlightResync_Stop();
	g_resync.active = 1;
	while (first < g_resync.pieces.count) {
		const uint32_t left = g_resync.pieces.count - first;
		const uint32_t count = left < PACKET_CHECKSUMS ? left : PACKET_CHECKSUMS;

		g_packet[0] = NET_PACKET_RESYNC_CHECKSUMS;
		g_packet[1] = (uint32_t)tick;
		g_packet[2] = first | (g_resync.pieces.count << 16);
		for (uint32_t i = 0; i < count; ++i) {
			g_packet[3 + i] = g_resync.pieces.items[first + i].checksum;
		}
		NetSession_SendPacket(NetSession_GetHostDplayId(), g_packet, CHECKSUMS_HEADER_BYTES + (int)count * 4);
		first += count;
	}
}

void XwaFlightResync_KeepMessage(const XwaFlightWorldMessage* message) {
	const ResyncMessageHeader header = { message->tick, message->departed, message->count };

	if (NetSession_GetLocalPlayerId() || g_resync.tick < 0)
		return;
	if (!XwaFlightResync_Append(&g_resync.messages, &header, sizeof(header)) ||
		!XwaFlightResync_Append(&g_resync.messages, message->inputs,
								(size_t)message->count * sizeof(message->inputs[0]))) {
		/* A repair needs all messages. */
		Aeron_LogError("xwa.network", "world repair: not enough memory for the world messages (%zu bytes)",
					   g_resync.messages.size);
		XwaFlightResync_Stop();
		g_resync.tick = -1;
		g_resync.messages.size = 0;
	}
	g_resync.next_message = g_resync.messages.size;
}

int XwaFlightResync_NextMessage(XwaFlightWorldMessage* message) {
	ResyncMessageHeader header;
	const uint8_t* data = g_resync.messages.data + g_resync.next_message;

	if (g_resync.next_message >= g_resync.messages.size)
		return 0;
	memcpy(&header, data, sizeof(header));
	message->tick = header.tick;
	message->departed = header.departed;
	message->count = header.count;
	memcpy(message->inputs, data + sizeof(header), (size_t)header.count * sizeof(message->inputs[0]));
	g_resync.next_message += sizeof(header) + (size_t)header.count * sizeof(message->inputs[0]);
	return 1;
}

/* Host: collects the pieces that are different. */
static int XwaFlightResync_CollectData(void) {
	uint32_t different = 0;

	if (!XwaFlightResync_FindPieces())
		return 0;
	g_resync.data.size = 0;
	for (uint32_t i = 0; i < g_resync.pieces.count; ++i) {
		const ResyncPiece* piece = &g_resync.pieces.items[i];
		uint8_t header[PIECE_HEADER_BYTES];

		if (i < g_resync.client_pieces && piece->checksum == g_resync.client_checksums[i])
			continue;
		Aeron_WriteU16Le(header, (uint16_t)i);
		Aeron_WriteU16Le(header + 2, (uint16_t)piece->size);
		if (!XwaFlightResync_Append(&g_resync.data, header, sizeof(header)) ||
			!XwaFlightResync_Append(&g_resync.data, g_resync.image.data + piece->start, piece->size))
			return 0;
		++different;
	}
	Aeron_LogInfo(
		"xwa.network",
		"world repair: player %d gets %u of %u pieces of tick %d, %zu bytes of a world of %zu bytes",
		g_resync.player, different, g_resync.pieces.count, g_resync.tick, g_resync.data.size,
		g_resync.image.size);
	return 1;
}

static uint32_t XwaFlightResync_DataChecksum(void) {
	return XwaFlightResync_Fold(Aeron_Xxh64(g_resync.data.data, g_resync.data.size, 0));
}

static void XwaFlightResync_PutApply(void) {
	XwaStateCursor cursor = { (uint8_t*)g_resync.apply, sizeof(g_resync.apply), 0, 1 };
	const XwaFlightWorldImage* image = &g_resync.image;

	XwaStateCursor_PutI32(&cursor, NET_PACKET_RESYNC_APPLY);
	XwaStateCursor_PutI32(&cursor, g_resync.tick);
	XwaStateCursor_PutI32(&cursor, (int32_t)g_resync.data.size);
	XwaStateCursor_PutI32(&cursor, (int32_t)XwaFlightResync_DataChecksum());
	XwaStateCursor_PutI32(&cursor, (int32_t)g_resync.pieces.count);
	XwaStateCursor_PutI32(&cursor, (int32_t)image->size);
	XwaStateCursor_PutI32(&cursor, (int32_t)image->sections.objectsEnd);
	XwaStateCursor_PutI32(&cursor, (int32_t)image->sections.missionEnd);
	XwaStateCursor_PutI32(&cursor, (int32_t)image->sections.playersEnd);
	XwaStateCursor_PutI32(&cursor, (int32_t)image->port.start);
	XwaStateCursor_PutI32(&cursor, (int32_t)image->port.explosionsStart);
	XwaStateCursor_PutI32(&cursor, (int32_t)image->port.explosionsEnd);
	for (int i = 0; i < XWA_FLIGHT_CHECKSUM_PARTS; ++i) {
		XwaStateCursor_PutI32(&cursor, (int32_t)g_resync.checksums[i]);
	}
}

/* Host */
static void XwaFlightResync_HandleChecksums(int player, const uint32_t* packet, int size) {
	const uint32_t first = packet[2] & 0xffffu;
	const uint32_t total = packet[2] >> 16;
	const uint32_t count = (uint32_t)(size - CHECKSUMS_HEADER_BYTES) / 4;

	/* One client at a time. Another one asks again after the next comparison. */
	if ((int)packet[1] != g_resync.tick || !g_players[player].connectedFlag || g_resync.data.size ||
		(g_resync.active && player != g_resync.player)) {
		if (first == 0)
			Aeron_LogInfo(
				"xwa.network",
				"world repair: ignored the request of player %d for tick %d (last compared tick: %d, "
				"repair of player %d %s)",
				player, (int)packet[1], g_resync.tick, g_resync.player,
				g_resync.active ? "is running" : "has ended");
		return;
	}
	if (first == 0) {
		uint32_t* checksums = realloc(g_resync.client_checksums, (total + 1) * sizeof(*checksums));

		if (checksums == NULL)
			return;
		XwaFlightResync_Stop();
		g_resync.client_checksums = checksums;
		g_resync.client_pieces = total;
		g_resync.player = player;
		g_resync.dplay_id = g_netSession.players[player].directPlayId;
		g_resync.active = 1;
	}
	if (!g_resync.active || first != g_resync.client_checksums_arrived || total != g_resync.client_pieces ||
		count > total - first)
		return;
	memcpy(&g_resync.client_checksums[first], &packet[3], count * sizeof(uint32_t));
	g_resync.client_checksums_arrived += count;
	if (g_resync.client_checksums_arrived != total)
		return;
	if (!XwaFlightResync_CollectData()) {
		Aeron_LogError("xwa.network", "world repair: the host's world of tick %d has an unexpected layout",
					   g_resync.tick);
		XwaFlightResync_Stop();
		return;
	}
	g_resync.data_tick = g_resync.tick;
	XwaFlightResync_PutApply();
}

void XwaFlightResync_Send(void) {
	if (!g_resync.active || !g_resync.data.size || !NetSession_GetLocalPlayerId())
		return;
	if (!g_players[g_resync.player].connectedFlag || !g_netSession.players[g_resync.player].activeFlag) {
		Aeron_LogInfo("xwa.network", "world repair stopped: player %d left", g_resync.player);
		XwaFlightResync_Stop();
		return;
	}
	for (int i = 0; i < FRAME_CHUNKS && g_resync.sent < g_resync.data.size &&
					g_resync.sent - g_resync.arrived < WINDOW_BYTES;
		 ++i) {
		const size_t left = g_resync.data.size - g_resync.sent;
		const size_t bytes = left < CHUNK_BYTES ? left : CHUNK_BYTES;

		g_packet[0] = NET_PACKET_RESYNC_CHUNK;
		g_packet[1] = (uint32_t)g_resync.data_tick;
		g_packet[2] = (uint32_t)g_resync.sent;
		memcpy(&g_packet[3], g_resync.data.data + g_resync.sent, bytes);
		NetSession_SendPacket(g_resync.dplay_id, g_packet, CHUNK_HEADER_BYTES + (int)bytes);
		g_resync.sent += bytes;
		if (g_resync.sent == g_resync.data.size)
			NetSession_SendPacket(g_resync.dplay_id, g_resync.apply, APPLY_BYTES);
	}
}

/* Host */
static void XwaFlightResync_HandleAck(int player, const uint32_t* packet) {
	if (!g_resync.active || player != g_resync.player || !g_resync.data.size ||
		(int)packet[1] != g_resync.data_tick || packet[2] > g_resync.sent || packet[2] < g_resync.arrived)
		return;
	g_resync.arrived = packet[2];
	if (g_resync.arrived == g_resync.data.size)
		XwaFlightResync_Stop();
}

static void XwaFlightResync_SendAck(void) {
	uint32_t packet[ACK_BYTES / 4] = { NET_PACKET_RESYNC_CHUNK_ACK, (uint32_t)g_resync.tick,
									   (uint32_t)g_resync.arrived };

	g_resync.acknowledged = g_resync.arrived;
	NetSession_SendPacket(NetSession_GetHostDplayId(), packet, ACK_BYTES);
}

static void XwaFlightResync_HandleChunk(const uint32_t* packet, int size) {
	/* The packets of the host arrive in order. */
	if (packet[2] != g_resync.arrived ||
		!XwaFlightResync_Append(&g_resync.data, &packet[3], (size_t)(size - CHUNK_HEADER_BYTES))) {
		Aeron_LogError("xwa.network", "world repair stopped: received data for offset %u, expected %zu",
					   packet[2], g_resync.arrived);
		XwaFlightResync_Stop();
		return;
	}
	g_resync.arrived = g_resync.data.size;
	if (g_resync.arrived - g_resync.acknowledged >= ACK_AFTER_BYTES)
		XwaFlightResync_SendAck();
}

/* Client: writes the host's world to `out`: the host's pieces that arrived,
 * and the others from the client's copy. */
static int XwaFlightResync_BuildImage(uint8_t* out, size_t capacity, uint32_t pieces, size_t size) {
	const uint8_t* next = g_resync.data.data;
	const uint8_t* end = next + g_resync.data.size;
	size_t at = 0;

	for (uint32_t i = 0; i < pieces; ++i) {
		const uint8_t* bytes;
		size_t count;

		if (end - next >= PIECE_HEADER_BYTES && Aeron_ReadU16Le(next) == i) {
			count = Aeron_ReadU16Le(next + 2);
			bytes = next + PIECE_HEADER_BYTES;
			if (count > (size_t)(end - bytes))
				return 0;
			next = bytes + count;
		} else if (i < g_resync.pieces.count) {
			count = g_resync.pieces.items[i].size;
			bytes = g_resync.image.data + g_resync.pieces.items[i].start;
		} else {
			return 0;
		}
		if (count > capacity - at)
			return 0;
		memcpy(out + at, bytes, count);
		at += count;
	}
	return next == end && at == size;
}

/* Logs the first difference between the two versions of a record. A version is
 * NULL if that computer doesn't have the record. */
static void XwaFlightResync_LogRecord(const char* name, const uint8_t* mine, const uint8_t* host,
									  size_t size) {
	size_t at = 0;

	if (mine == NULL && host == NULL)
		return;
	if (mine == NULL || host == NULL) {
		Aeron_LogWarn("xwa.network", "  %s: only %s has it", name,
					  mine != NULL ? "this computer" : "the host");
		return;
	}
	while (at < size && mine[at] == host[at])
		++at;
	if (at == size)
		return;
	/* Start at a whole 32-bit value, which is easier to read. */
	at &= ~(size_t)3;
	if (size - at < 4)
		at = size < 4 ? 0 : size - 4;
	Aeron_LogWarn("xwa.network", "  %s: byte %zu of %zu is %08x here, %08x on the host", name, at, size,
				  size < 4 ? mine[at] : Aeron_ReadU32Le(mine + at),
				  size < 4 ? host[at] : Aeron_ReadU32Le(host + at));
}

static const char* XwaFlightResync_TypeName(int type) {
	const char* name = XwaNames_Name(&g_xwaObjectTypeNames, type);

	return name != NULL ? name : type == OBJ_None ? "empty" : "?";
}

static void XwaFlightResync_LogObject(uint32_t slot, const uint8_t* mine, const uint8_t* host) {
	const int type = Aeron_ReadU16Le(mine);
	const int host_type = Aeron_ReadU16Le(host);
	XwaWorldStateRecords a;
	XwaWorldStateRecords b;

	XwaWorldState_FindRecords(mine, &a);
	XwaWorldState_FindRecords(host, &b);
	Aeron_LogWarn("xwa.network", " object %u: type %d (%s) here, type %d (%s) on the host", slot, type,
				  XwaFlightResync_TypeName(type), host_type, XwaFlightResync_TypeName(host_type));
	if (type != host_type)
		return;
	XwaFlightResync_LogRecord("object", a.object, b.object, offsetof(FlightSerializedObjectRecord, mobj));
	XwaFlightResync_LogRecord("mobile object", a.mobile, b.mobile,
							  offsetof(FlightSerializedMobileObject, moveVectorDirty));
	XwaFlightResync_LogRecord("craft", a.craft, b.craft, sizeof(FlightSerializedCraftData));
	XwaFlightResync_LogRecord("warhead", a.warhead, b.warhead, sizeof(FlightSerializedWarheadGuidanceState));
	XwaFlightResync_LogRecord("character", a.character, b.character,
							  sizeof(FlightSerializedMobileObjectCharData));
}

static void XwaFlightResync_LogDifferences(void) {
	const uint8_t* next = g_resync.data.data;
	const uint8_t* end = next + g_resync.data.size;
	const XwaWorldStateSections* sections = &g_resync.image.sections;
	int count = 0;

	if (g_resync.logged_repairs == LOGGED_REPAIRS)
		return;
	if (++g_resync.logged_repairs == LOGGED_REPAIRS)
		Aeron_LogWarn("xwa.network", " the differences of later repairs in this flight aren't logged");
	while (end - next >= PIECE_HEADER_BYTES) {
		const uint32_t index = Aeron_ReadU16Le(next);
		const size_t size = Aeron_ReadU16Le(next + 2);
		const uint8_t* host = next + PIECE_HEADER_BYTES;

		next = host + size;
		if (index >= g_resync.pieces.count || ++count > LOGGED_DIFFERENCES)
			continue;
		const ResyncPiece* piece = &g_resync.pieces.items[index];
		const uint8_t* mine = g_resync.image.data + piece->start;

		if (index < g_regionObjectSlotEnd) {
			XwaFlightResync_LogObject(index, mine, host);
		} else {
			const char* name = piece->start < sections->missionEnd   ? "mission"
							   : piece->start < sections->playersEnd ? "players"
																	 : "extensions";
			const size_t section = piece->start < sections->missionEnd   ? sections->objectsEnd
								   : piece->start < sections->playersEnd ? sections->missionEnd
																		 : sections->playersEnd;

			Aeron_LogWarn("xwa.network", " %s, from byte %zu", name, piece->start - section);
			XwaFlightResync_LogRecord(name, mine, host, size < piece->size ? size : piece->size);
		}
	}
	if (count > LOGGED_DIFFERENCES)
		Aeron_LogWarn("xwa.network", " and %d more differences", count - LOGGED_DIFFERENCES);
}

/* As in the original: the vectors of the objects are calculated again from
 * their angles. */
static int XwaFlightResync_MarkVectors(uint8_t* data, size_t objects_end) {
	size_t at = 0;

	for (uint32_t slot = 0; slot < g_regionObjectSlotEnd; ++slot) {
		XwaWorldStateRecords records;

		if (at >= objects_end)
			return 0;
		XwaWorldState_FindRecords(data + at, &records);
		if (records.mobile != NULL) {
			uint8_t* mobile = data + (records.mobile - data);

			mobile[offsetof(FlightSerializedMobileObject, moveVectorDirty)] = 1;
			mobile[offsetof(FlightSerializedMobileObject, orientMatrixDirty)] = 1;
		}
		at += records.size;
	}
	return at == objects_end;
}

/* Client: goes back to the host's world. The next world message then restores
 * it (XwaFlightFrame_BeginWorld). */
static int XwaFlightResync_Apply(const uint32_t* packet) {
	XwaStateCursor cursor = { (uint8_t*)packet, APPLY_BYTES, 8, 1 };
	const size_t data_size = (uint32_t)XwaStateCursor_GetI32(&cursor);
	const uint32_t data_checksum = (uint32_t)XwaStateCursor_GetI32(&cursor);
	const uint32_t pieces = (uint32_t)XwaStateCursor_GetI32(&cursor);
	XwaFlightWorldImage image;
	uint32_t checksums[XWA_FLIGHT_CHECKSUM_PARTS];
	uint8_t* data;
	int same;

	memset(&image, 0, sizeof(image));
	image.size = (uint32_t)XwaStateCursor_GetI32(&cursor);
	image.sections.objectsEnd = (uint32_t)XwaStateCursor_GetI32(&cursor);
	image.sections.missionEnd = (uint32_t)XwaStateCursor_GetI32(&cursor);
	image.sections.playersEnd = (uint32_t)XwaStateCursor_GetI32(&cursor);
	image.port.start = (uint32_t)XwaStateCursor_GetI32(&cursor);
	image.port.explosionsStart = (uint32_t)XwaStateCursor_GetI32(&cursor);
	image.port.explosionsEnd = (uint32_t)XwaStateCursor_GetI32(&cursor);
	image.port.end = image.size;
	if (data_size != g_resync.data.size || data_checksum != XwaFlightResync_DataChecksum() ||
		image.size > g_xwaWorldStateBufferCapacity || image.sections.objectsEnd > image.size)
		return 0;
	/* Zeros after a damaged image end the search for its records. */
	data = calloc(1, g_xwaWorldStateBufferCapacity + XWA_WORLD_STATE_RECORDS_MAXIMUM);
	if (data == NULL)
		return 0;
	image.data = data;
	same = XwaFlightResync_BuildImage(data, g_xwaWorldStateBufferCapacity, pieces, image.size) &&
		   XwaFlightResync_MarkVectors(data, image.sections.objectsEnd) &&
		   XwaFlightChecksum_Calculate(&image, checksums) &&
		   memcmp(checksums, (const uint8_t*)packet + cursor.at, sizeof(checksums)) == 0;
	if (same) {
		XwaFlightResync_LogDifferences();
		memcpy(g_worldStateBuffer, data, image.size);
		g_worldStateSize = worldStateSize = (int)image.size;
		memcpy(g_worldStateDupBuffer, data, image.size);
		g_resync.image = image;
		g_resync.image.data = g_worldStateDupBuffer;
		memcpy(g_resync.checksums, checksums, sizeof(checksums));
		g_serverTickTime = g_resync.tick;
		g_resync.next_message = 0;
	}
	free(data);
	return same;
}

static void XwaFlightResync_HandleApply(const uint32_t* packet) {
	const int tick = g_serverTickTime;

	XwaFlightResync_SendAck();
	if (XwaFlightResync_Apply(packet))
		Aeron_LogInfo("xwa.network",
					  "world repair: %zu bytes arrived, the steps from tick %d to %d run again",
					  g_resync.arrived, g_resync.tick, tick);
	else
		Aeron_LogError("xwa.network", "world repair: the data of tick %d doesn't give the host's world",
					   g_resync.tick);
	XwaFlightResync_Stop();
}

void XwaFlightResync_HandlePacket(int player, const uint32_t* packet, int size) {
	const int host = NetSession_GetLocalPlayerId() != 0;

	if (host) {
		if (packet[0] == NET_PACKET_RESYNC_CHECKSUMS && size > CHECKSUMS_HEADER_BYTES)
			XwaFlightResync_HandleChecksums(player, packet, size);
		else if (packet[0] == NET_PACKET_RESYNC_CHUNK_ACK && size == ACK_BYTES)
			XwaFlightResync_HandleAck(player, packet);
		return;
	}
	if (!g_resync.active || size < ACK_BYTES || (int)packet[1] != g_resync.tick ||
		g_netSession.players[player].directPlayId != NetSession_GetHostDplayId())
		return;
	if (packet[0] == NET_PACKET_RESYNC_CHUNK && size > CHUNK_HEADER_BYTES)
		XwaFlightResync_HandleChunk(packet, size);
	else if (packet[0] == NET_PACKET_RESYNC_APPLY && size == APPLY_BYTES)
		XwaFlightResync_HandleApply(packet);
}
