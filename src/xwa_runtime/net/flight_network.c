#include "xwa_runtime/net/flight_network.h"

#include "aeron/aeron.h"
#include "aeron/log.h"
#include "xwa/assets/string_table.h"
#include "xwa/config/game_config.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/flight_display.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/player/player.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/net/flight_net.h"
#include "xwa/net/flight_sync.h"
#include "xwa/net/net_packets.h"
#include "xwa/net/net_session.h"
#include "xwa/util/time.h"
#include "xwa_runtime/net/flight_data.h"
#include "xwa_runtime/net/flight_frame.h"
#include "xwa_runtime/net/flight_packets.h"
#include "xwa_runtime/net/network_session.h"
#include "xwa_runtime/timing/modern_flight_timing.h"

#include <stdio.h>
#include <string.h>

enum {
	FLIGHT_PLAYERS = 8,
	READY_INTERVAL_US = 1000000,
	/* The time limits without a packet, and the shortest time between two
	 * changes of the "still loading" text, from the original. */
	PACKET_TIMEOUT_US = 60000000,
	TAUNTS_TIMEOUT_US = 30000000,
	LOADING_TEXT_INTERVAL_US = 200000,
	/* The lead of the clocks over the confirmed time, in ticks of 4 ms. A
	 * client's lead only counts until it has measured the delay to the host.
	 * The clients' inputs reach the host 20 ticks before their time. The host's
	 * lead is a little shorter, so that the host rarely predicts them. */
	CLIENT_START_LEAD = 30,
	HOST_LEAD = 16
};

static struct {
	/* One bit per player. Host: the players that are ready. Client: the entries
	 * of the player list that arrived. */
	unsigned int players;
	/* Client: the size of the player list, or 0 before the host sent it. */
	int count;
	uint64_t next_ready;
} g_start;

typedef enum FlightSyncPhase {
	FLIGHT_SYNC_IDLE,
	FLIGHT_SYNC_OPTIONS,      /* host: waits for the options of the clients */
	FLIGHT_SYNC_OPTIONS_LIST, /* client: waits for everybody's options from the host */
	FLIGHT_SYNC_TAUNTS,
	FLIGHT_SYNC_READY, /* host: waits until all players have loaded the mission */
	FLIGHT_SYNC_START, /* waits for the host's start packet */
	FLIGHT_SYNC_ACKS   /* host: waits for the answers, at most 100 ticks */
} FlightSyncPhase;

static const char* const s_phaseWaitsFor[] = { "nothing",
											   "the options of all players",
											   "the host's list of options",
											   "the taunts of all players",
											   "all players to load the mission",
											   "the host's start packet",
											   "replies to the start packet" };

typedef char
	phase_texts_match[sizeof(s_phaseWaitsFor) / sizeof(s_phaseWaitsFor[0]) == FLIGHT_SYNC_ACKS + 1 ? 1 : -1];

/* What arrived. A player can be ahead of the others and send the packets of
 * the next phase, so each packet counts in any phase. One bit per player. */
static struct {
	FlightSyncPhase phase;
	unsigned int options;
	unsigned int taunts;
	unsigned int ready;
	int options_list;
	int start;
	int box_shown;
	int loading_text;
	uint64_t next_loading_text;
	uint64_t deadline;
} g_sync;

static void XwaFlightNetwork_SendReady(void) {
	g_netSessionScratchPacket[0] = NET_PACKET_STARTUP_READY;
	NetSession_SendPacket(NetSession_GetHostDplayId(), g_netSessionScratchPacket, 4);
	g_netSessionScratchPacket[0] = NET_PACKET_NOP;
	NetSession_SendPacket(NetSession_GetHostDplayId(), g_netSessionScratchPacket, 4);
	g_start.next_ready = Aeron_NowUs() + READY_INTERVAL_US;
}

int XwaFlightNetwork_BeginSession(int in_progress) {
	memset(&g_start, 0, sizeof(g_start));
	memset(&g_sync, 0, sizeof(g_sync));
	/* NetSession_InitGameSession has just sent the first one. */
	g_start.next_ready = Aeron_NowUs() + READY_INTERVAL_US;
	return in_progress && !NetSession_GetLocalPlayerId() ? 1 : XWA_NETWORK_PENDING;
}

static int XwaFlightNetwork_HostSession(void) {
	int* packet;
	int sender;
	int size;

	while ((packet = NetSession_ReceiveGamePacket(&sender, &size)) != NULL) {
		const int player = NetSession_FindPlayerSlotByDpid(sender);

		if (packet[0] != NET_PACKET_STARTUP_READY || player >= FLIGHT_PLAYERS)
			continue;
		if (!(g_start.players & (1u << player)))
			Aeron_LogInfo("xwa.network", "flight start: player %d (player id %d) is ready", player, sender);
		g_start.players |= 1u << player;
	}
	for (int i = 0; i < g_netSession.playerCount; ++i) {
		if (g_netSession.players[i].activeFlag && !(g_start.players & (1u << i)))
			return XWA_NETWORK_PENDING;
	}
	if (g_netSession.playerCount > 1) {
		/* This doesn't wait: the host receives its own copy at once. */
		NetSession_BroadcastPlayerRoster(0);
		g_netSessionScratchPacket[0] = NET_PACKET_NOP;
		NetSession_SendPacket(0, g_netSessionScratchPacket, 4);
	}
	return 1;
}

static int XwaFlightNetwork_ClientSession(void) {
	int* packet;
	int sender;
	int size;

	while ((packet = NetSession_ReceiveGamePacket(&sender, &size)) != NULL) {
		switch (packet[0]) {
			case NET_PACKET_HOST_CANCELLED:
			case NET_PACKET_SESSION_CANCELLED:
			case NET_PACKET_PLAYER_KICKED:
				Aeron_LogInfo("xwa.network", "flight start: the host %s",
							  packet[0] == NET_PACKET_PLAYER_KICKED ? "removed this player"
																	: "cancelled the game");
				return 0;
			case NET_PACKET_RETURN_TO_SETUP:
				Aeron_LogInfo("xwa.network", "flight start: the host returned to the mission setup");
				return XWA_FLIGHT_NETWORK_SETUP;
			case NET_PACKET_ROSTER_COUNT:
				if (size >= 8 && packet[1] > 0 && packet[1] <= FLIGHT_PLAYERS)
					g_start.count = g_netSession.playerCount = packet[1];
				break;
			case NET_PACKET_ROSTER_ENTRY:
				if (size >= 8 + (int)sizeof(SessionPlayerInfo) && packet[1] >= 0 &&
					packet[1] < g_start.count) {
					SessionPlayerInfo* player = &g_netSession.players[packet[1]];

					memcpy(player, &packet[2], sizeof(*player));
					player->sessionName[sizeof(player->sessionName) - 1] = '\0';
					player->playerName[sizeof(player->playerName) - 1] = '\0';
					g_start.players |= 1u << packet[1];
					if (g_start.players == (1u << g_start.count) - 1)
						return 1;
				}
				break;
			default:
				break;
		}
	}
	if (XwaNetworkSession_IsLost()) {
		Aeron_LogWarn("xwa.network", "flight start: the connection to the host is lost");
		return 0;
	}
	/* While the host is in the briefing, its frontend drops this packet
	 * (Net_DequeueIncomingPacket). The original sends it only once. */
	if (!g_start.count && Aeron_NowUs() >= g_start.next_ready)
		XwaFlightNetwork_SendReady();
	return XWA_NETWORK_PENDING;
}

int XwaFlightNetwork_Session(void) {
	return NetSession_GetLocalPlayerId() ? XwaFlightNetwork_HostSession() : XwaFlightNetwork_ClientSession();
}

/* Returns 1 when `players` has the bit of every player that is still here. */
static int XwaFlightNetwork_AllPlayers(unsigned int players) {
	for (int i = 0; i < g_netSession.playerCount; ++i) {
		if (g_netSession.players[i].activeFlag && !(players & (1u << i)))
			return 0;
	}
	return 1;
}

static void XwaFlightNetwork_LogStartFailure(void) {
	const unsigned int arrived = g_sync.phase == FLIGHT_SYNC_OPTIONS  ? g_sync.options
								 : g_sync.phase == FLIGHT_SYNC_TAUNTS ? g_sync.taunts
								 : g_sync.phase == FLIGHT_SYNC_READY  ? g_sync.ready
																	  : ~0u;

	Aeron_LogWarn("xwa.network", "flight start: %s while waiting for %s",
				  XwaNetworkSession_IsLost() ? "the connection to the host is lost" : "no packets received",
				  s_phaseWaitsFor[g_sync.phase]);
	for (int i = 0; i < g_netSession.playerCount; ++i) {
		if (g_netSession.players[i].activeFlag && !(arrived & (1u << i)))
			Aeron_LogWarn("xwa.network", "flight start: player %d (player id %d) is missing", i,
						  g_netSession.players[i].directPlayId);
	}
}

static void XwaFlightNetwork_LogPlayers(void) {
	Aeron_LogInfo("xwa.network", "flight start: %d players, this computer is player %d (%s)",
				  g_netSession.playerCount, g_localPlayer, NetSession_GetLocalPlayerId() ? "host" : "client");
	for (int i = 0; i < g_netSession.playerCount; ++i) {
		Aeron_LogInfo("xwa.network", "flight start: player %d has player id %d%s%s", i,
					  g_netSession.players[i].directPlayId,
					  g_netSession.players[i].directPlayId == NetSession_GetHostDplayId() ? ", host" : "",
					  g_netSession.players[i].activeFlag ? "" : ", already left");
	}
}

static void XwaFlightNetwork_ShowBox(void) {
	FlightAlert_SaveBoxBackground();
	FlightAlert_DrawBox(1, g_strDiskIoMessages[32], NULL, 0x30u);
	g_sync.box_shown = 1;
}

static void XwaFlightNetwork_HideBox(void) {
	if (g_sync.box_shown)
		FlightAlert_RestoreBoxBackground();
	g_sync.box_shown = 0;
}

static void XwaFlightNetwork_ShowLoadingPlayer(int player) {
	const uint64_t now = Aeron_NowUs();
	const char* name = NetSession_GetPlayerName(player);
	char text[256];

	if (!g_sync.box_shown || now < g_sync.next_loading_text)
		return;
	g_sync.next_loading_text = now + LOADING_TEXT_INTERVAL_US;
	if (name == NULL) {
		snprintf(text, sizeof(text), "%s", g_strDiskIoMessages[33]);
	} else {
		g_sync.loading_text = !g_sync.loading_text;
		snprintf(text, sizeof(text), "%s%s", name, g_strDiskIoMessages[g_sync.loading_text ? 35 : 34]);
	}
	FlightAlert_DrawBox(3, text, NULL, 0x30u);
}

static int XwaFlightNetwork_EndSync(int result) {
	XwaFlightNetwork_HideBox();
	g_sync.phase = FLIGHT_SYNC_IDLE;
	return result;
}

static void XwaFlightNetwork_WriteLocalOptions(FlightNetOptionsWire* options) {
	const PlayerData* player = &g_players[g_localPlayer];

	options->flightResolutionMode = (uint32_t)g_flightResolutionMode;
	options->pilotRating = (uint32_t)g_pilotData.pilotRating;
	options->cockpitLookAvailable = (int8_t)player->cockpitLookAvailable;
	options->cockpitToggleAvailable = (int8_t)player->cockpitToggleAvailable;
	options->throttlePreset0 = 0xffffu * g_gameConfig.presetThrottle[0] / 100u;
	options->laserPreset0 = g_gameConfig.presetLaser[0];
	options->shieldPreset0 = g_gameConfig.presetShield[0];
	options->beamPreset0 = g_gameConfig.presetBeam[0];
	options->throttlePreset1 = 0xffffu * g_gameConfig.presetThrottle[1] / 100u;
	options->laserPreset1 = g_gameConfig.presetLaser[1];
	options->shieldPreset1 = g_gameConfig.presetShield[1];
	options->beamPreset1 = g_gameConfig.presetBeam[1];
	options->yawRollSwap = 0;
}

static void XwaFlightNetwork_WriteOptions(int index, FlightNetOptionsWire* options) {
	const PlayerData* player = &g_players[index];

	options->flightResolutionMode = player->network.flightResolutionMode;
	options->pilotRating = player->pilotRating;
	options->cockpitLookAvailable = (int8_t)player->cockpitLookAvailable;
	options->cockpitToggleAvailable = (int8_t)player->cockpitToggleAvailable;
	options->throttlePreset0 = (uint16_t)player->throttlePreset[0];
	options->laserPreset0 = player->laserPreset[0];
	options->shieldPreset0 = player->shieldPreset[0];
	options->beamPreset0 = player->beamPreset[0];
	options->throttlePreset1 = (uint16_t)player->throttlePreset[1];
	options->laserPreset1 = player->laserPreset[1];
	options->shieldPreset1 = player->shieldPreset[1];
	options->beamPreset1 = player->beamPreset[1];
	options->yawRollSwap = player->yawRollSwap;
}

static void XwaFlightNetwork_ReadOptions(int index, const FlightNetOptionsWire* options) {
	PlayerData* player = &g_players[index];

	player->network.flightResolutionMode = (uint16_t)options->flightResolutionMode;
	player->pilotRating = (uint16_t)options->pilotRating;
	player->cockpitLookAvailable = (uint8_t)options->cockpitLookAvailable;
	player->cockpitToggleAvailable = (char)options->cockpitToggleAvailable;
	player->throttlePreset[0] = (int16_t)options->throttlePreset0;
	player->laserPreset[0] = (uint8_t)options->laserPreset0;
	player->shieldPreset[0] = (uint8_t)options->shieldPreset0;
	player->beamPreset[0] = (uint8_t)options->beamPreset0;
	player->throttlePreset[1] = (int16_t)options->throttlePreset1;
	player->laserPreset[1] = (uint8_t)options->laserPreset1;
	player->shieldPreset[1] = (uint8_t)options->shieldPreset1;
	player->beamPreset[1] = (uint8_t)options->beamPreset1;
	player->yawRollSwap = (uint8_t)options->yawRollSwap;
}

/* The size of the host's options packet without the port's step length, which
 * comes after it as a u32. */
static int XwaFlightNetwork_OptionsListSize(void) {
	return 8 + g_activeFlightPlayerCount * (int)sizeof(FlightNetOptionsWire);
}

static void XwaFlightNetwork_HandlePacket(const int* packet, int sender, int size) {
	const int player = NetSession_FindPlayerSlotByDpid(sender);
	const int host = NetSession_GetLocalPlayerId() != 0;

	if (size < 4 || player >= FLIGHT_PLAYERS)
		return;
	switch (packet[0]) {
		case NET_PACKET_STILL_LOADING:
			XwaFlightNetwork_ShowLoadingPlayer(player);
			break;
		case NET_PACKET_PLAYER_OPTIONS:
			if (host && size >= (int)sizeof(FlightNetOptionsPacket)) {
				XwaFlightNetwork_ReadOptions(player, &((const FlightNetOptionsPacket*)packet)->options);
				g_sync.options |= 1u << player;
			}
			break;
		case NET_PACKET_DATA_CHECKSUMS:
			if (!host)
				XwaFlightData_HandlePacket((const uint32_t*)packet, size);
			break;
		case NET_PACKET_PLAYER_OPTIONS_ROSTER: {
			const FlightNetRosterOptionsPacket* list = (const FlightNetRosterOptionsPacket*)packet;

			if (!host && size >= XwaFlightNetwork_OptionsListSize() + 4 &&
				XwaModernFlightTiming_SetNetworkStepTicks(packet[XwaFlightNetwork_OptionsListSize() / 4])) {
				g_flightConfNewNet = (int)list->newNet;
				for (int i = 0; i < g_activeFlightPlayerCount; ++i) {
					XwaFlightNetwork_ReadOptions(i, &list->options[i]);
				}
				g_sync.options_list = 1;
			} else if (!host) {
				Aeron_LogError("xwa.network",
							   "flight start: invalid options list from the host (%d bytes, expected %d)",
							   size, XwaFlightNetwork_OptionsListSize() + 4);
			}
			break;
		}
		case NET_PACKET_PLAYER_TAUNTS: {
			const FlightNetTauntPacket* taunts = (const FlightNetTauntPacket*)packet;

			if (size >= (int)sizeof(*taunts) && taunts->playerIdx < FLIGHT_PLAYERS) {
				memcpy(g_playerTauntText[taunts->playerIdx], taunts->taunts, sizeof(g_playerTauntText[0]));
				g_playerTauntText[taunts->playerIdx][sizeof(g_playerTauntText[0]) - 1] = '\0';
				g_sync.taunts |= 1u << taunts->playerIdx;
			}
			break;
		}
		case NET_PACKET_MISSION_LOADING_READY:
			g_sync.ready |= 1u << player;
			break;
		case NET_PACKET_FLIGHT_MISSION_START:
			g_sync.start = 1;
			break;
		default:
			break;
	}
}

/* Reads the packets that arrived. Stops at the start packet: the flight reads
 * those after it. Returns 0 if the connection is lost, or if no packet came
 * for `timeout_us`. */
static int XwaFlightNetwork_ReadPackets(uint64_t timeout_us) {
	const int* packet;
	int sender;
	int size;

	while (!g_sync.start && (packet = NetSession_ReceiveGamePacket(&sender, &size)) != NULL) {
		XwaFlightNetwork_HandlePacket(packet, sender, size);
		g_sync.deadline = Aeron_NowUs() + timeout_us;
	}
	return !XwaNetworkSession_IsLost() && Aeron_NowUs() < g_sync.deadline;
}

static void XwaFlightNetwork_BeginOptions(void) {
	XwaFlightNetwork_LogPlayers();
	if (NetSession_GetLocalPlayerId()) {
		FlightNetOptionsWire options;

		/* A player whose options don't arrive keeps these. */
		for (int i = 0; i < g_activeFlightPlayerCount; ++i) {
			PlayerData* player = &g_players[i];

			player->network.flightResolutionMode = 0;
			player->pilotRating = 0;
			player->throttlePreset[0] = 0x5555;
			player->laserPreset[0] = 0;
			player->shieldPreset[0] = 0;
			player->beamPreset[0] = 0;
			player->throttlePreset[1] = -1;
			player->laserPreset[1] = 2;
			player->shieldPreset[1] = 2;
			player->beamPreset[1] = 2;
			player->yawRollSwap = 0;
			if (i != g_localPlayer) {
				player->cockpitLookAvailable = 0;
				player->cockpitToggleAvailable = 0;
			}
		}
		XwaFlightNetwork_WriteLocalOptions(&options);
		XwaFlightNetwork_ReadOptions(g_localPlayer, &options);
		g_sync.options |= 1u << g_localPlayer;
		g_sync.phase = FLIGHT_SYNC_OPTIONS;
	} else {
		FlightNetOptionsPacket* request = (FlightNetOptionsPacket*)g_flightNetScratchPacket;

		request->packetType = NET_PACKET_PLAYER_OPTIONS;
		XwaFlightNetwork_WriteLocalOptions(&request->options);
		NetSession_SendPacket(NetSession_GetHostDplayId(), g_flightNetScratchPacket, sizeof(*request));
		g_sync.phase = FLIGHT_SYNC_OPTIONS_LIST;
	}
	g_sync.deadline = Aeron_NowUs() + PACKET_TIMEOUT_US;
}

static void XwaFlightNetwork_SendOptionsList(void) {
	FlightNetRosterOptionsPacket* list = (FlightNetRosterOptionsPacket*)g_flightNetScratchPacket;

	list->packetType = NET_PACKET_PLAYER_OPTIONS_ROSTER;
	list->newNet = (uint32_t)g_flightConfNewNet;
	for (int i = 0; i < g_activeFlightPlayerCount; ++i) {
		XwaFlightNetwork_WriteOptions(i, &list->options[i]);
	}
	XwaModernFlightTiming_SetNetworkStepTicks(XwaModernFlightTiming_HostStepTicks());
	g_flightNetScratchPacket[XwaFlightNetwork_OptionsListSize() / 4] =
		(uint32_t)XwaModernFlightTiming_HostStepTicks();
	NetSession_BroadcastPacketToPlayers(g_flightNetScratchPacket, XwaFlightNetwork_OptionsListSize() + 4);
}

static void XwaFlightNetwork_SendTaunts(void) {
	FlightNetTauntPacket* taunts = (FlightNetTauntPacket*)g_flightNetScratchPacket;

	for (int i = 0; i < g_activeFlightPlayerCount; ++i) {
		g_players[i].cockpitVisible = g_players[i].cockpitLookAvailable != 0;
	}
	taunts->packetType = NET_PACKET_PLAYER_TAUNTS;
	taunts->playerIdx = (uint32_t)g_localPlayer;
	memcpy(taunts->taunts, g_gameConfig.taunt1, sizeof(taunts->taunts));
	memcpy(g_playerTauntText[g_localPlayer], taunts->taunts, sizeof(g_playerTauntText[0]));
	g_sync.taunts |= 1u << g_localPlayer;
	NetSession_SendPacket(0, g_flightNetScratchPacket, sizeof(*taunts));
	g_sync.phase = FLIGHT_SYNC_TAUNTS;
	g_sync.deadline = Aeron_NowUs() + TAUNTS_TIMEOUT_US;
}

int XwaFlightNetwork_Options(void) {
	if (g_sync.phase == FLIGHT_SYNC_IDLE)
		XwaFlightNetwork_BeginOptions();
	if (!XwaFlightNetwork_ReadPackets(g_sync.phase == FLIGHT_SYNC_TAUNTS ? TAUNTS_TIMEOUT_US
																		 : PACKET_TIMEOUT_US)) {
		/* As in the original, the flight starts without the missing taunts. */
		const int start = g_sync.phase == FLIGHT_SYNC_TAUNTS && !XwaNetworkSession_IsLost();

		XwaFlightNetwork_LogStartFailure();
		return XwaFlightNetwork_EndSync(start);
	}
	if (g_sync.phase == FLIGHT_SYNC_OPTIONS && XwaFlightNetwork_AllPlayers(g_sync.options)) {
		XwaFlightData_Send();
		XwaFlightNetwork_SendOptionsList();
		XwaFlightNetwork_SendTaunts();
	} else if (g_sync.phase == FLIGHT_SYNC_OPTIONS_LIST && g_sync.options_list) {
		/* The checksums came before the list. */
		if (XwaFlightData_IsDifferent())
			return XwaFlightNetwork_EndSync(0);
		XwaFlightNetwork_SendTaunts();
	}
	if (g_sync.phase == FLIGHT_SYNC_TAUNTS && XwaFlightNetwork_AllPlayers(g_sync.taunts))
		return XwaFlightNetwork_EndSync(1);
	return XWA_NETWORK_PENDING;
}

int XwaFlightNetwork_BeginStart(void) {
	g_flightNetScratchPacket[0] = NET_PACKET_MISSION_LOADING_READY;
	NetSession_SendPacket(NetSession_GetHostDplayId(), g_flightNetScratchPacket, 4);
	if (NetSession_GetLocalPlayerId()) {
		g_sync.ready |= 1u << g_localPlayer;
		g_sync.phase = FLIGHT_SYNC_READY;
	} else {
		g_sync.phase = FLIGHT_SYNC_START;
	}
	XwaFlightNetwork_ShowBox();
	g_sync.deadline = Aeron_NowUs() + PACKET_TIMEOUT_US;
	return XWA_NETWORK_PENDING;
}

/* Starts the clock when the start packet arrives. */
static void XwaFlightNetwork_StartClock(void) {
	XwaFlightNetwork_HideBox();
	Aeron_LogInfo("xwa.network", "flight started, %d ticks per step", XwaModernFlightTiming_StepTicks());
	g_flightNetScratchPacket[0] = NET_PACKET_ACK;
	NetSession_SendPacket(NetSession_GetHostDplayId(), g_flightNetScratchPacket, 4);
	Time_GetFrameDelta();
	g_serverTickTime = 0;
	g_gameTime = 0;
	g_inputTimestamp = 0;
	g_flightNetClockLeadAllowanceMs = CLIENT_START_LEAD;
	g_flightNetClockAdjustAccumTicks = 0;
	/* The original takes this from g_gameConfig.serverUpdateRate. */
	dtMs = XWA_FLIGHT_WORLD_TICKS;
	XwaFlightFrame_Begin();
}

/* The original's host uses the time that the first answer needed as its lead,
 * and changes it when the clients measure theirs. The port's lead is fixed. */
static void XwaFlightNetwork_SetHostLead(void) {
	g_flightNetPendingAckCount = 0;
	g_inputTimestamp += (int)Time_GetFrameDelta();
	g_flightNetClockAdjustAccumTicks += g_inputTimestamp - HOST_LEAD;
	g_inputTimestamp = HOST_LEAD;
	g_flightNetClockLeadAllowanceMs = HOST_LEAD;
}

/* Also forgets what arrived, for the next flight. */
static int XwaFlightNetwork_EndStart(int result) {
	XwaFlightNetwork_HideBox();
	memset(&g_sync, 0, sizeof(g_sync));
	return result;
}

int XwaFlightNetwork_Start(void) {
	if (g_sync.phase == FLIGHT_SYNC_ACKS) {
		/* The world messages only start after this phase. */
		XwaFlightPackets_Read();
		g_inputTimestamp += (int)Time_GetFrameDelta();
		if (g_flightNetPendingAckCount != 0 && (unsigned int)g_inputTimestamp < 100u)
			return XWA_NETWORK_PENDING;
		XwaFlightNetwork_SetHostLead();
		return XwaFlightNetwork_EndStart(1);
	}
	if (!XwaFlightNetwork_ReadPackets(PACKET_TIMEOUT_US)) {
		XwaFlightNetwork_LogStartFailure();
		return XwaFlightNetwork_EndStart(0);
	}
	if (g_sync.phase == FLIGHT_SYNC_READY && XwaFlightNetwork_AllPlayers(g_sync.ready)) {
		g_flightNetScratchPacket[0] = NET_PACKET_FLIGHT_MISSION_START;
		/* The host gets its own copy, so it starts with the others. */
		NetSession_BroadcastPacketToPlayers(g_flightNetScratchPacket, 4);
		g_sync.phase = FLIGHT_SYNC_START;
	}
	if (g_sync.phase != FLIGHT_SYNC_START || !g_sync.start)
		return XWA_NETWORK_PENDING;
	XwaFlightNetwork_StartClock();
	if (!NetSession_GetLocalPlayerId())
		return XwaFlightNetwork_EndStart(1);
	g_flightNetPendingAckCount = NetSession_CountActivePlayers() != 1 ? 2 : 1;
	g_flightNetNextClientInputSendTimestamp = 0;
	g_flightNetLastSentWorldMessageTimestamp = 0;
	g_unusedFlightNetMissionStartAckInitFlag = 1;
	g_sync.phase = FLIGHT_SYNC_ACKS;
	return XWA_NETWORK_PENDING;
}
