#include "xwa_runtime/net/flight_network.h"

#include "aeron/aeron.h"
#include "xwa/net/net_packets.h"
#include "xwa/net/net_session.h"
#include "xwa_runtime/net/network_session.h"

#include <string.h>

enum { FLIGHT_PLAYERS = 8, READY_INTERVAL_US = 1000000 };

static struct {
	/* One bit per player. Host: the players that are ready. Client: the entries
	 * of the player list that arrived. */
	unsigned int players;
	/* Client: the size of the player list, or 0 before the host sent it. */
	int count;
	uint64_t next_ready;
} g_start;

static void XwaFlightNetwork_SendReady(void) {
	g_netSessionScratchPacket[0] = NET_PACKET_STARTUP_READY;
	NetSession_SendPacket(NetSession_GetHostDplayId(), g_netSessionScratchPacket, 4);
	g_netSessionScratchPacket[0] = NET_PACKET_NOP;
	NetSession_SendPacket(NetSession_GetHostDplayId(), g_netSessionScratchPacket, 4);
	g_start.next_ready = Aeron_NowUs() + READY_INTERVAL_US;
}

int XwaFlightNetwork_BeginSession(int in_progress) {
	memset(&g_start, 0, sizeof(g_start));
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

		if (packet[0] == NET_PACKET_STARTUP_READY && player < FLIGHT_PLAYERS)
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
				return 0;
			case NET_PACKET_RETURN_TO_SETUP:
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
	if (XwaNetworkSession_IsLost())
		return 0;
	/* While the host is in the briefing, its frontend drops this packet
	 * (Net_DequeueIncomingPacket). The original sends it only once. */
	if (!g_start.count && Aeron_NowUs() >= g_start.next_ready)
		XwaFlightNetwork_SendReady();
	return XWA_NETWORK_PENDING;
}

int XwaFlightNetwork_Session(void) {
	return NetSession_GetLocalPlayerId() ? XwaFlightNetwork_HostSession() : XwaFlightNetwork_ClientSession();
}
