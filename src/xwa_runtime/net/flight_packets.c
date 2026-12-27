#include "xwa_runtime/net/flight_packets.h"

#include "aeron/log.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/player/player.h"
#include "xwa/net/flight_net.h"
#include "xwa/net/flight_sync.h"
#include "xwa/net/net_packets.h"
#include "xwa/net/net_session.h"
#include "xwa_runtime/net/flight_checksum.h"
#include "xwa_runtime/net/flight_inputs.h"
#include "xwa_runtime/net/flight_resync.h"

#include <limits.h>
#include <string.h>

enum {
	/* The largest packet of the original's flight. */
	PACKET_BYTES = 504,
	BATCH_HEADER_BYTES = 8,
	BATCH_INPUTS = 32,
	/* The shortest time between two input batches. */
	BATCH_TICKS = 4,
	WORLD_HEADER_BYTES = 12,
	WORLD_INPUT_BYTES = 1 + XWA_FLIGHT_INPUT_WIRE_SIZE,
	WORLD_PART_INPUTS = (PACKET_BYTES - WORLD_HEADER_BYTES) / WORLD_INPUT_BYTES,
	/* From the original: the host waits this many messages for a player's
	 * inputs, and removes a player after 30 seconds without a packet. */
	WORLD_LATE_MESSAGES = 5,
	SILENCE_TICKS = 7080,
	/* From the original: a client is ahead of the host by the time of a packet to the host and back, plus
	 * the margin. It measures that time every 472 ticks, and ignores a time of 472 ticks or more. */
	PROBE_MARGIN_TICKS = 20,
	PROBE_TICKS = 472,
	/* The first frames of a flight are slow, so the client uses the shortest
	 * of its first measurements. */
	START_PROBES = 3,
	/* Log the late inputs of a player at most once every 10 seconds. */
	LATE_LOG_TICKS = 2360
};

typedef char batch_fits_packet[BATCH_HEADER_BYTES + BATCH_INPUTS * XWA_FLIGHT_INPUT_WIRE_SIZE <= PACKET_BYTES
								   ? 1
								   : -1];

static struct {
	/* The world message that is arriving. */
	XwaFlightWorldMessage world;
	int next_part;
	/* Host: one bit per player that left. */
	unsigned int departed;
	/* Client: the inputs that wait for the next batch. */
	struct {
		int tick;
		FlightInputFrameRecord input;
	} batch[BATCH_INPUTS];
	int batch_count;
	int batch_time;
	/* Client: the time of the last probe, how many answers of the first ones came, and the shortest delay. */
	int probe_time;
	int start_probes;
	int start_lead;
	/* These avoid repeated log lines. `refused` has one bit for each player who still sends inputs after
	 * leaving. */
	unsigned int refused;
	int unknown_sender;
	int late_messages[XWA_INPUT_HISTORY_PLAYER_COUNT];
	int next_late_log[XWA_INPUT_HISTORY_PLAYER_COUNT];
} g_packets;

static uint32_t g_packet[PACKET_BYTES / sizeof(uint32_t)];

/* The input clock without its adjustments: the time since the flight started. */
static int XwaFlightPackets_RealTime(void) { return g_inputTimestamp + g_flightNetClockAdjustAccumTicks; }

static void XwaFlightPackets_SendClockProbe(void) {
	g_packets.probe_time = XwaFlightPackets_RealTime();
	g_flightNetClockProbeTimestamp = g_packets.probe_time;
	g_flightNetScratchPacket[0] = NET_PACKET_CLOCK_PROBE;
	g_flightNetScratchPacket[1] = (uint32_t)g_packets.probe_time;
	NetSession_SendPacket(NetSession_GetHostDplayId(), g_flightNetScratchPacket, 8);
}

void XwaFlightPackets_Begin(void) {
	memset(&g_packets, 0, sizeof(g_packets));
	XwaFlightInputs_Reset();
	g_packets.start_lead = PROBE_TICKS;
	if (!NetSession_GetLocalPlayerId())
		XwaFlightPackets_SendClockProbe();
}

static void XwaFlightPackets_HandleProbeReply(int sent) {
	const int lead = XwaFlightPackets_RealTime() - sent + PROBE_MARGIN_TICKS;
	int change;

	if (NetSession_GetLocalPlayerId() || sent != g_flightNetClockProbeTimestamp)
		return;
	if (g_packets.start_probes < START_PROBES) {
		if (lead < g_packets.start_lead)
			g_packets.start_lead = lead;
		if (++g_packets.start_probes < START_PROBES)
			XwaFlightPackets_SendClockProbe();
		else if (g_packets.start_lead < PROBE_TICKS)
			g_flightNetClockLeadAllowanceMs = g_packets.start_lead;
		if (g_packets.start_probes == START_PROBES)
			Aeron_LogInfo("xwa.network", "round trip to the host: %d ticks",
						  g_packets.start_lead - PROBE_MARGIN_TICKS);
		return;
	}
	if (lead >= PROBE_TICKS)
		return;
	change = (lead - g_flightNetClockLeadAllowanceMs) / 2;
	if (change == 0)
		g_flightNetClockLeadAllowanceMs = lead;
	else
		g_flightNetClockLeadAllowanceMs += change;
}

static void XwaFlightPackets_HandleBatch(int sender, int player, const uint32_t* packet, int size) {
	XwaStateCursor cursor = { (uint8_t*)packet, (size_t)size, BATCH_HEADER_BYTES, 1 };
	uint32_t count;

	if (!NetSession_GetLocalPlayerId() || player == g_localPlayer || size < BATCH_HEADER_BYTES)
		return;
	if (!g_players[player].connectedFlag || (g_packets.departed & (1u << player))) {
		if (!(g_packets.refused & (1u << player)))
			Aeron_LogInfo("xwa.network", "ignoring inputs from player %d, who already left the flight",
						  player);
		g_packets.refused |= 1u << player;
		g_flightNetScratchPacket[0] = NET_PACKET_PLAYER_ABORT;
		g_flightNetScratchPacket[1] = (uint32_t)player;
		NetSession_SendPacket(sender, g_flightNetScratchPacket, 8);
		return;
	}
	count = packet[1];
	if (count > BATCH_INPUTS || size != BATCH_HEADER_BYTES + (int)count * XWA_FLIGHT_INPUT_WIRE_SIZE) {
		Aeron_LogWarn("xwa.network", "input batch of player %d has a wrong size: %d", player, size);
		return;
	}
	if (g_flightNetPeerSilenceTicks[player] > 0)
		g_flightNetPeerSilenceTicks[player] = 0;
	for (uint32_t i = 0; i < count; ++i) {
		FlightInputFrameRecord input;
		int tick;

		if (!XwaFlightInputs_Get(&cursor, &tick, &input)) {
			Aeron_LogWarn("xwa.network", "input of player %d has a wrong tick: %d", player, tick);
			return;
		}
		if (!XwaFlightInputs_AddReal(player, tick, &input))
			Aeron_LogWarn("xwa.network", "no space for the input of player %d at tick %d", player, tick);
	}
}

/* Returns 1 when the message is complete. The packets of one sender arrive in
 * order. */
static int XwaFlightPackets_HandleWorldPart(int sender, const uint32_t* packet, int size) {
	XwaFlightWorldMessage* world = &g_packets.world;
	XwaStateCursor cursor = { (uint8_t*)packet, (size_t)size, 4, 1 };
	const int tick = XwaStateCursor_GetI32(&cursor);
	const int part = XwaStateCursor_GetU8(&cursor);
	const int last = XwaStateCursor_GetU8(&cursor);
	const unsigned int departed = XwaStateCursor_GetU8(&cursor);
	const int count = XwaStateCursor_GetU8(&cursor);

	if (sender != NetSession_GetHostDplayId() || !cursor.ok || tick <= g_serverTickTime)
		return 0;
	if (size != WORLD_HEADER_BYTES + count * WORLD_INPUT_BYTES || tick % XWA_FLIGHT_WORLD_TICKS != 0) {
		Aeron_LogWarn("xwa.network", "world message %d has a wrong size: %d", tick, size);
		return 0;
	}
	if (part == 0) {
		world->tick = tick;
		world->departed = departed;
		world->count = 0;
	} else if (part != g_packets.next_part || tick != world->tick) {
		Aeron_LogWarn("xwa.network", "world message %d: part %d is missing", tick, g_packets.next_part);
		return 0;
	}
	g_packets.next_part = part + 1;
	for (int i = 0; i < count; ++i) {
		XwaFlightWorldInput* input = &world->inputs[world->count];

		if (world->count == (int)(sizeof(world->inputs) / sizeof(world->inputs[0]))) {
			Aeron_LogWarn("xwa.network", "world message %d has more than %d inputs", tick, world->count);
			return 0;
		}
		input->player = XwaStateCursor_GetU8(&cursor);
		if (!XwaFlightInputs_Get(&cursor, &input->tick, &input->input) || input->tick > tick ||
			input->player >= XWA_INPUT_HISTORY_PLAYER_COUNT) {
			Aeron_LogWarn("xwa.network", "world message %d has a wrong input", tick);
			return 0;
		}
		++world->count;
	}
	return last;
}

static void XwaFlightPackets_HandlePlayerAbort(int sender, int player) {
	if (player < 0 || player >= XWA_INPUT_HISTORY_PLAYER_COUNT)
		return;
	/* The other computers remove the player with the host's next message. */
	if (NetSession_GetLocalPlayerId()) {
		if (!(g_packets.departed & (1u << player)))
			Aeron_LogInfo("xwa.network", "tick %d: player %d left the flight", g_serverTickTime, player);
		g_packets.departed |= 1u << player;
	}
	if (player != g_localPlayer)
		return;
	/* A player who leaves also receives their own packet, so check that the host sent it. */
	if (!NetSession_GetLocalPlayerId() && sender == NetSession_GetHostDplayId())
		Aeron_LogWarn("xwa.network", "tick %d: the host removed this player from the flight",
					  g_serverTickTime);
	g_playerAbortFlags[g_localPlayer] = 1;
	g_flightMissionEndPending = 1;
	g_players[g_localPlayer].connectedFlag = 0;
	FlightNet_MarkPilotNetworkPlayerLeft(g_localPlayer);
}

static int XwaFlightPackets_Handle(int sender, const uint32_t* packet, int size) {
	const int player = NetSession_FindPlayerSlotByDpid(sender);
	const int value = size >= 8 ? (int)packet[1] : 0;

	if (size < 4 || player >= XWA_INPUT_HISTORY_PLAYER_COUNT) {
		if (sender != g_packets.unknown_sender)
			Aeron_LogWarn("xwa.network",
						  "dropped packet %d (%d bytes) from player id %d, who isn't in this flight",
						  size >= 4 ? (int)packet[0] : 0, size, sender);
		g_packets.unknown_sender = sender;
		return 0;
	}
	switch (packet[0]) {
		case NET_PACKET_WORLD_MESSAGE:
			g_flightNetHostTimeoutElapsedMs = 0;
			return XwaFlightPackets_HandleWorldPart(sender, packet, size);
		case NET_PACKET_INPUT_BATCH:
			XwaFlightPackets_HandleBatch(sender, player, packet, size);
			break;
		case NET_PACKET_SERVER_CHECKSUM:
		case NET_PACKET_WORLD_CHECKSUM:
			XwaFlightChecksum_HandlePacket(player, packet, size);
			break;
		case NET_PACKET_RESYNC_CHECKSUMS:
		case NET_PACKET_RESYNC_CHUNK:
		case NET_PACKET_RESYNC_CHUNK_ACK:
		case NET_PACKET_RESYNC_APPLY:
			XwaFlightResync_HandlePacket(player, packet, size);
			break;
		case NET_PACKET_STILL_LOADING:
			if (sender == NetSession_GetHostDplayId())
				g_flightNetHostTimeoutElapsedMs = 0;
			else if (g_players[player].connectedFlag && g_flightNetPeerSilenceTicks[player] > 0)
				g_flightNetPeerSilenceTicks[player] = 0;
			break;
		case NET_PACKET_ACK:
			if (g_flightNetPendingAckCount != 0 && --g_flightNetPendingAckCount == 0)
				g_flightNetNextClientInputSendTimestamp = 0;
			break;
		case NET_PACKET_CLOCK_PROBE:
			if (size >= 8) {
				g_flightNetScratchPacket[0] = NET_PACKET_CLOCK_PROBE_REPLY;
				g_flightNetScratchPacket[1] = packet[1];
				NetSession_SendPacket(sender, g_flightNetScratchPacket, 8);
			}
			break;
		case NET_PACKET_CLOCK_PROBE_REPLY:
			if (size >= 8)
				XwaFlightPackets_HandleProbeReply(value);
			break;
		case NET_PACKET_RESYNC_NOTICE:
			if (size >= 8)
				g_flightNetResyncPlayerDplayId = value;
			break;
		case NET_PACKET_SESSION_ABORT:
			Aeron_LogInfo("xwa.network", "tick %d: player %d ended the flight for all players",
						  g_serverTickTime, player);
			g_flightMissionEndPending = 1;
			g_flightNetHostAbortReceived = 1;
			g_players[g_localPlayer].connectedFlag = 0;
			break;
		case NET_PACKET_PLAYER_ABORT:
			if (size >= 8)
				XwaFlightPackets_HandlePlayerAbort(sender, value);
			break;
		case NET_PACKET_PLAYER_DISCONNECTED:
			if (size >= 8 && value >= 0 && value < XWA_INPUT_HISTORY_PLAYER_COUNT) {
				Aeron_LogInfo("xwa.network", "tick %d: player %d is waiting for messages from the host",
							  g_serverTickTime, value);
				g_playerConnected[value] = 0;
			}
			break;
		default:
			break;
	}
	return 0;
}

const XwaFlightWorldMessage* XwaFlightPackets_Read(void) {
	const int* packet;
	int sender;
	int size;

	for (;;) {
		if (XwaFlightResync_NextMessage(&g_packets.world))
			return &g_packets.world;
		if (!g_players[g_localPlayer].connectedFlag ||
			(packet = NetSession_ReceiveGamePacket(&sender, &size)) == NULL)
			return NULL;
		if (XwaFlightPackets_Handle(sender, (const uint32_t*)packet, size)) {
			XwaFlightResync_KeepMessage(&g_packets.world);
			return &g_packets.world;
		}
	}
}

/* Returns 1 if the host doesn't have the player's inputs for the next world message. */
static int XwaFlightPackets_IsLate(int player) {
	const InputFrame* newest;

	if (!g_players[player].connectedFlag || (g_packets.departed & (1u << player)))
		return 0;
	newest = FlightSync_FindLastNonzeroInputFrame(player);
	return newest == NULL ||
		   newest->timestamp <= g_flightNetLastSentWorldMessageTimestamp + XWA_FLIGHT_WORLD_TICKS;
}

static void XwaFlightPackets_LogLatePlayers(void) {
	for (int player = 0; player < XWA_INPUT_HISTORY_PLAYER_COUNT; ++player) {
		if (g_packets.late_messages[player] == 0 ||
			g_flightNetLastSentWorldMessageTimestamp < g_packets.next_late_log[player])
			continue;
		Aeron_LogWarn("xwa.network", "tick %d: inputs of player %d arrived too late for %d world messages",
					  g_flightNetLastSentWorldMessageTimestamp, player, g_packets.late_messages[player]);
		g_packets.late_messages[player] = 0;
		g_packets.next_late_log[player] = g_flightNetLastSentWorldMessageTimestamp + LATE_LOG_TICKS;
	}
}

/* As in the original: every 8 ticks, once the inputs of all players for this
 * time have arrived. If they are late, the host waits for at most 5 messages. */
static int XwaFlightPackets_IsWorldMessageDue(void) {
	const int now = XwaFlightPackets_RealTime();
	int waited;

	if (g_flightNetPendingAckCount)
		return 0;
	if (g_flightNetNextClientInputSendTimestamp == 0)
		g_flightNetNextClientInputSendTimestamp = now + (g_flightNetClockLeadAllowanceMs >> 3);
	waited = now - g_flightNetNextClientInputSendTimestamp;
	if (waited < XWA_FLIGHT_WORLD_TICKS)
		return 0;
	if (waited <= WORLD_LATE_MESSAGES * XWA_FLIGHT_WORLD_TICKS) {
		for (int player = 0; player < XWA_INPUT_HISTORY_PLAYER_COUNT; ++player) {
			if (XwaFlightPackets_IsLate(player))
				return 0;
		}
	} else {
		for (int player = 0; player < XWA_INPUT_HISTORY_PLAYER_COUNT; ++player) {
			g_packets.late_messages[player] += XwaFlightPackets_IsLate(player);
		}
	}
	g_flightNetNextClientInputSendTimestamp += XWA_FLIGHT_WORLD_TICKS;
	return 1;
}

static void XwaFlightPackets_SendWorldPart(XwaStateCursor* cursor, int part, int last, int count) {
	const int size = (int)cursor->at;

	g_packet[0] = NET_PACKET_WORLD_MESSAGE;
	cursor->at = 4;
	XwaStateCursor_PutI32(cursor, g_flightNetLastSentWorldMessageTimestamp);
	XwaStateCursor_PutU8(cursor, (uint8_t)part);
	XwaStateCursor_PutU8(cursor, (uint8_t)last);
	XwaStateCursor_PutU8(cursor, (uint8_t)g_packets.departed);
	XwaStateCursor_PutU8(cursor, (uint8_t)count);
	NetSession_SendPacket(0, g_packet, size);
	cursor->at = WORLD_HEADER_BYTES;
}

static void XwaFlightPackets_RemovePlayer(int player, const char* reason) {
	Aeron_LogWarn("xwa.network", "tick %d: player %d removed: %s", g_serverTickTime, player, reason);
	FlightNet_BroadcastPlayerAbort(player);
	g_flightNetPeerSilenceTicks[player] = 0;
	g_packets.departed |= 1u << player;
}

/* Counts the time without a packet from each player. The original only looks at this time. The port also
 * removes a player at once when the connection reports that they left, for example when their game was
 * closed. */
static void XwaFlightPackets_CheckSilence(void) {
	for (int player = 0; player < XWA_INPUT_HISTORY_PLAYER_COUNT; ++player) {
		if (player == g_localPlayer || !g_players[player].connectedFlag ||
			(g_packets.departed & (1u << player)))
			continue;
		if (!g_netSession.players[player].activeFlag) {
			XwaFlightPackets_RemovePlayer(player, "they left the session");
			continue;
		}
		if (g_flightNetPeerSilenceTicks[player] == -1)
			continue;
		g_flightNetPeerSilenceTicks[player] += XWA_FLIGHT_WORLD_TICKS;
		if (g_flightNetPeerSilenceTicks[player] > SILENCE_TICKS)
			XwaFlightPackets_RemovePlayer(player, "no packet for 30 seconds");
	}
}

int XwaFlightPackets_SendWorldMessage(void) {
	XwaStateCursor cursor = { (uint8_t*)g_packet, sizeof(g_packet), WORLD_HEADER_BYTES, 1 };
	int tick;
	int part = 0;
	int count = 0;

	if (!NetSession_GetLocalPlayerId() || !g_players[g_localPlayer].connectedFlag ||
		!XwaFlightPackets_IsWorldMessageDue())
		return 0;
	tick = g_flightNetLastSentWorldMessageTimestamp + XWA_FLIGHT_WORLD_TICKS;
	g_flightNetLastSentWorldMessageTimestamp = tick;
	++g_flightNetSentWorldMessageCount;
	for (int player = 0; player < XWA_INPUT_HISTORY_PLAYER_COUNT; ++player) {
		if (!g_players[player].connectedFlag)
			continue;
		for (int i = 0; i < g_inputFrameCount[player]; ++i) {
			InputFrame* frame = &g_inputHistory[player][i];

			if (!frame->applied || frame->timestamp > tick)
				continue;
			if (count == WORLD_PART_INPUTS) {
				XwaFlightPackets_SendWorldPart(&cursor, part++, 0, count);
				count = 0;
			}
			XwaStateCursor_PutU8(&cursor, (uint8_t)player);
			XwaFlightInputs_Put(&cursor, frame->timestamp, &frame->input);
			frame->applied = 0;
			++count;
		}
	}
	XwaFlightPackets_SendWorldPart(&cursor, part, 1, count);
	XwaFlightPackets_CheckSilence();
	XwaFlightPackets_LogLatePlayers();
	return 1;
}

static void XwaFlightPackets_SendBatch(void) {
	XwaStateCursor cursor = { (uint8_t*)g_packet, sizeof(g_packet), BATCH_HEADER_BYTES, 1 };

	g_packet[0] = NET_PACKET_INPUT_BATCH;
	g_packet[1] = (uint32_t)g_packets.batch_count;
	for (int i = 0; i < g_packets.batch_count; ++i) {
		XwaFlightInputs_Put(&cursor, g_packets.batch[i].tick, &g_packets.batch[i].input);
	}
	NetSession_SendPacket(NetSession_GetHostDplayId(), g_packet, (int)cursor.at);
	g_packets.batch_count = 0;
	g_packets.batch_time = XwaFlightPackets_RealTime();
}

void XwaFlightPackets_QueueInput(int tick, const FlightInputFrameRecord* input) {
	if (NetSession_GetLocalPlayerId())
		return;
	g_packets.batch[g_packets.batch_count].tick = tick;
	g_packets.batch[g_packets.batch_count].input = *input;
	if (++g_packets.batch_count == BATCH_INPUTS)
		XwaFlightPackets_SendBatch();
}

void XwaFlightPackets_SendInputs(void) {
	const int now = XwaFlightPackets_RealTime();

	if (NetSession_GetLocalPlayerId())
		return;
	if (g_packets.batch_count && now - g_packets.batch_time >= BATCH_TICKS)
		XwaFlightPackets_SendBatch();
	if (now - g_packets.probe_time >= PROBE_TICKS)
		XwaFlightPackets_SendClockProbe();
}
