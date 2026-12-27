#include "xwa_runtime/net/network_session.h"
#include "aeron/aeron.h"
#include "xwa/config/game_config.h"
#include "xwa/config/pilot.h"
#include "xwa/frontend/frontend_state.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/net/frontend_net.h"
#include "xwa/net/net_packets.h"
#include "xwa/util/time.h"
#include "xwa_runtime/net/network_metadata.h"
#include "xwa_runtime/runtime/port.h"
#include <stdio.h>
#include <string.h>

enum {
	SESSION_IDLE,
	SESSION_CLOSE,
	SESSION_FACTORY,
	SESSION_PREPARE,
	SESSION_OPEN,
	SESSION_PLAYER,
	SESSION_GROUP,
	SESSION_ROSTER,
	SESSION_REGISTER,
	SESSION_HANDSHAKE,
	SESSION_ADMISSION,
	SESSION_ESTABLISHED,
	SESSION_FAILED
};

static const char* const s_phaseNames[] = { "idle",
											"closing the last session",
											"creating DirectPlay",
											"contacting the lobby",
											"opening the session",
											"creating the player",
											"creating the group",
											"reading the players",
											"registering with the lobby",
											"waiting for the host",
											"waiting to be admitted",
											"connected",
											"failed" };
static const char* const s_errorNames[] = { "none",
											"invalid request",
											"unauthorized",
											"not found",
											"conflict",
											"incompatible",
											"full",
											"not joinable",
											"closed",
											"body too large",
											"unsupported media type",
											"rate limited",
											"no capacity",
											"unavailable",
											"method not allowed",
											"connection failed",
											"network error",
											"timeout",
											"no memory",
											"no lobby configured",
											"busy" };

typedef char phase_names_match[sizeof(s_phaseNames) / sizeof(s_phaseNames[0]) == SESSION_FAILED + 1 ? 1 : -1];
typedef char error_names_match
	[sizeof(s_errorNames) / sizeof(s_errorNames[0]) == AERON_DPLAY_DIRECTORY_ERROR_BUSY + 1 ? 1 : -1];

static struct {
	int phase, host, opened, registered, closing, cancel_join, flight, lost;
	GUID instance;
	char info[16], player[16], name[32];
	uint64_t deadline, retry;
	AeronDplayDirectoryError error;
	XwaNetworkMetadata metadata;
	AeronDplayRoomMetadata published;
} g_session;

static char g_origin[AERON_DPLAY_DIRECTORY_URL_CAPACITY];

int XwaNetworkSession_CopyPlayerNames(const NetPlayerNameMessage* message, char* short_name,
									  size_t short_capacity, char* long_name, size_t long_capacity) {
	const char* short_end;
	const char* long_start;
	const char* long_end;
	size_t short_size, long_size, remaining;
	if (!message || !short_name || !long_name || !short_capacity || !long_capacity)
		return 0;
	short_end = memchr(message->names, 0, sizeof(message->names));
	if (!short_end)
		return 0;
	long_start = short_end + 1;
	remaining = sizeof(message->names) - (size_t)(long_start - message->names);
	long_end = memchr(long_start, 0, remaining);
	if (!long_end)
		return 0;
	short_size = (size_t)(short_end - message->names);
	long_size = (size_t)(long_end - long_start);
	if (short_size >= short_capacity)
		short_size = short_capacity - 1;
	if (long_size >= long_capacity)
		long_size = long_capacity - 1;
	memcpy(short_name, message->names, short_size);
	short_name[short_size] = 0;
	memcpy(long_name, long_start, long_size);
	long_name[long_size] = 0;
	return 1;
}

void XwaNetworkSession_GameVersion(char* out, size_t capacity) {
	snprintf(out, capacity, "%s", OPENXWA_VERSION);
}

AeronDplayDirectoryError XwaNetworkSession_Configure(void) {
	const char* origin = XwaPort_LobbyUrl();
	if (!*origin)
		return AERON_DPLAY_DIRECTORY_ERROR_NOT_CONFIGURED;
	if (!strcmp(origin, g_origin))
		return AERON_DPLAY_DIRECTORY_ERROR_NONE;
	if (strlen(origin) >= sizeof(g_origin))
		return AERON_DPLAY_DIRECTORY_ERROR_INVALID_REQUEST;
	AeronDplayDirectoryConfig config = { 0 };
	strcpy(config.lobby_url, origin);
	config.application_id = g_frontendNetXwaDirectPlayAppGuid;
	XwaNetworkSession_GameVersion(config.game_version, sizeof(config.game_version));
	AeronDplayDirectoryError error = AeronDplayDirectory_Configure(&config);
	if (!error)
		strcpy(g_origin, origin);
	return error;
}

void XwaNetworkSession_OnClose(void) {
	if (g_session.registered)
		AeronDplayDirectory_StopHosting();
	if (!g_session.host && g_session.phase != SESSION_IDLE) {
		if (g_session.opened)
			g_session.cancel_join = 1;
		else
			AeronDplayDirectory_CancelJoin();
	}
	g_session.registered = 0;
	g_session.flight = g_session.lost = 0;
	g_session.closing = 1;
	g_session.phase = SESSION_IDLE;
}

void XwaNetworkSession_Leave(void) { Net_ShutdownDirectPlaySession(); }

static const char* XwaNetworkSession_ErrorName(AeronDplayDirectoryError error) {
	return (unsigned)error < sizeof(s_errorNames) / sizeof(s_errorNames[0]) ? s_errorNames[error] : "unknown";
}

static int XwaNetworkSession_Fail(AeronDplayDirectoryError error) {
	Aeron_LogWarn("xwa.network", "session failed while %s (%s): %s", s_phaseNames[g_session.phase],
				  g_session.host ? "host" : "client", XwaNetworkSession_ErrorName(error));
	XwaNetworkSession_Leave();
	g_session.error = error;
	g_session.phase = SESSION_FAILED;
	return 0;
}

static int XwaNetworkSession_FailDirectPlay(HRESULT result) {
	Aeron_LogWarn("xwa.network", "DirectPlay error 0x%08x while %s", (unsigned)result,
				  s_phaseNames[g_session.phase]);
	return XwaNetworkSession_Fail(AERON_DPLAY_DIRECTORY_ERROR_CONNECTION_FAILED);
}

static int XwaNetworkSession_Start(const char* info, const char* player, const char* name, int host,
								   const GUID* room) {
	XwaNetworkSession_Leave();
	/* Preserve completion of a preceding close while preparing the next session. */
	int closing = g_session.closing, cancel_join = g_session.cancel_join;
	memset(&g_session, 0, sizeof(g_session));
	g_session.closing = closing;
	g_session.cancel_join = cancel_join;
	g_session.host = host;
	if (!info || !player || !name || (!host && !room))
		return XwaNetworkSession_Fail(AERON_DPLAY_DIRECTORY_ERROR_INVALID_REQUEST);
	if (strlen(info) >= sizeof(g_session.info) || strlen(player) >= sizeof(g_session.player) ||
		strlen(name) >= sizeof(g_session.name))
		return XwaNetworkSession_Fail(AERON_DPLAY_DIRECTORY_ERROR_INVALID_REQUEST);
	strcpy(g_session.info, info);
	strcpy(g_session.player, player);
	if (*name)
		strcpy(g_session.name, name);
	else
		snprintf(g_session.name, sizeof(g_session.name), "%s's Game.", player);
	if (room)
		g_session.instance = *room;
	g_session.phase = SESSION_CLOSE;
	Aeron_LogInfo("xwa.network", "%s a game with OpenXWA %s, mod '%s'", host ? "hosting" : "joining",
				  OPENXWA_VERSION, XwaPort_ModName());
	return XWA_NETWORK_PENDING;
}

int XwaNetworkSession_BeginHost(const char* info, const char* player, const char* name) {
	return XwaNetworkSession_Start(info, player, name, 1, NULL);
}

int XwaNetworkSession_BeginJoin(const char* info, const char* player, const GUID* room) {
	return XwaNetworkSession_Start(info, player, "", 0, room);
}

static int XwaNetworkSession_Factory(void) {
	const GUID* provider = Net_GetDirectPlayServiceProviderGuid(NET_TRANSPORT_TCPIP);
	HRESULT result;
	if (!provider)
		return 0;
	g_frontState.netRuntimeRecvHistoryCount = 0;
	g_frontState.netRuntimeBroadcastSeqCounter = g_frontState.netRuntimeGroupSeqCounter = 0;
	g_frontState.netRuntimeBroadcastPendingPayload.pendingFlush = 1;
	g_frontState.netRuntimeBroadcastPendingPayload.payload[0] = NET_PACKET_NOP;
	g_frontState.netRuntimeBroadcastPendingPayload.payloadLength = 1;
	g_frontState.netRuntimeGroupPendingPayload.pendingFlush = 1;
	g_frontState.netRuntimeGroupPendingPayload.payload[0] = NET_PACKET_NOP;
	g_frontState.netRuntimeGroupPendingPayload.payloadLength = 1;
	g_frontState.netSequenceCount = 0;
	g_frontState.netReliableRetryLongTimeoutMode = 0;
	g_frontState.netGroupDplayId = 0;
	g_frontState.netHostPlayerId = 0;
	g_frontState.netExportRecvQueuePtr = NULL;
	g_frontState.netExportRecvQueueHighWater = 0;
	for (int i = 0; i < 40; ++i) {
		NetReliablePeerSlot* peer = &g_frontState.netRuntimeReliablePeerSlots[i];
		peer->prevRecvSeqDefault = peer->prevRecvSeqChannelA = peer->prevRecvSeqChannelB = 127;
		peer->recvSeqDefault = peer->recvSeqChannelA = peer->recvSeqChannelB = 127;
		peer->sendSeq = 0;
		peer->directPlayId = 0;
		peer->lastPiggybackType = NET_PACKET_NOP;
		peer->piggybackLength = 1;
		peer->lastActivityMs = peer->lastKeepaliveMs = 0;
		peer->packetCount = peer->packetDropCount = peer->packetRetryCount = 0;
	}
	memset(g_frontState.netRuntimeRecvHistory, 0, sizeof(g_frontState.netRuntimeRecvHistory));
	memset(g_netPlayerConnectionStats, 0, sizeof(g_netPlayerConnectionStats));
	/* A new session owns fresh admission state; browsing never resets this roster. */
	memset(g_frontState.netPlayers, 0, sizeof(g_frontState.netPlayers));
	memset(&g_frontState.netRuntimeLocalPlayer, 0, sizeof(g_frontState.netRuntimeLocalPlayer));
	memset(g_mpRoster, 0, sizeof(g_mpRoster));
	g_missionSetupRosterAuthoritative = 0;
	g_frontState.netAppGuid = g_frontendNetXwaDirectPlayAppGuid;
	g_frontState.netIsHost = g_session.host;
	strcpy(g_frontState.netPlayers[0].playerName, g_session.info);
	strcpy(g_frontState.netPlayers[0].sessionName, g_session.player);
	strcpy(g_frontState.netSessionName, g_session.name);
	result = DirectPlayCreate(provider, &g_frontState.netTempDirectPlay, NULL);
	if (result)
		return 0;
	result = g_frontState.netTempDirectPlay->lpVtbl->QueryInterface(
		g_frontState.netTempDirectPlay, &IID_IDirectPlay4A, (void**)&g_frontState.netDirectPlay);
	g_frontState.netTempDirectPlay->lpVtbl->Release(g_frontState.netTempDirectPlay);
	g_frontState.netTempDirectPlay = NULL;
	return result == 0;
}

/* Waits for the host's first packet, which gives the state of the reliable
   queue for each player. Then acknowledges it and asks to join. */
static int XwaNetworkSession_Handshake(void) {
	int sender;
	unsigned int size;
	const size_t header = offsetof(NetRosterSyncPacket, peers);
	for (int count = 0; count < 32; ++count) {
		int* packet = Net_GetNextAppPacket(&sender, &size);
		if (!packet)
			break;
		if (size < header || packet[0] != NET_PACKET_SEQUENCE_STATUS) {
			Aeron_LogInfo("xwa.network", "ignored packet %d (%u bytes) before the first packet of the host",
						  size >= 4 ? packet[0] : 0, size);
			continue;
		}
		NetRosterSyncPacket sync = { 0 };
		memcpy(&sync, packet, size < sizeof(sync) ? size : sizeof(sync));
		if (sync.peerCount > 40 || size < header + sync.peerCount * sizeof(sync.peers[0])) {
			Aeron_LogWarn("xwa.network",
						  "the first packet of the host has a wrong size: %u bytes for %u players", size,
						  (unsigned)sync.peerCount);
			continue;
		}
		g_frontState.netHostPlayerId = sender;
		NetReliablePeerSlot saved = { 0 };
		for (unsigned i = 0; i < g_frontState.netSequenceCount; ++i)
			if (g_frontState.netRuntimeReliablePeerSlots[i].directPlayId == sender)
				saved = g_frontState.netRuntimeReliablePeerSlots[i];
		g_frontState.netSequenceCount = sync.peerCount;
		for (unsigned i = 0; i < sync.peerCount; ++i) {
			NetReliablePeerSlot* peer = &g_frontState.netRuntimeReliablePeerSlots[i];
			peer->directPlayId = sync.peers[i].directPlayId;
			peer->prevRecvSeqChannelA = sync.peers[i].prevRecvSeqChannelA;
			peer->prevRecvSeqChannelB = sync.peers[i].prevRecvSeqChannelB;
			peer->recvSeqChannelA = sync.peers[i].recvSeqChannelA;
			peer->recvSeqChannelB = sync.peers[i].recvSeqChannelB;
			peer->prevRecvSeqDefault = peer->recvSeqDefault = 127;
			peer->sendSeq = 0;
			peer->lastPiggybackType = NET_PACKET_NOP;
			peer->piggybackLength = 1;
			peer->lastActivityMs = peer->lastKeepaliveMs = GetTickCount();
			if (saved.directPlayId && peer->directPlayId == saved.directPlayId) {
				peer->prevRecvSeqDefault = saved.prevRecvSeqDefault;
				peer->recvSeqDefault = saved.recvSeqDefault;
				peer->sendSeq = saved.sendSeq;
				memcpy(&peer->lastPiggybackType, &saved.lastPiggybackType, saved.piggybackLength);
				peer->piggybackLength = saved.piggybackLength;
				peer->lastActivityMs = saved.lastActivityMs;
				peer->lastKeepaliveMs = saved.lastKeepaliveMs;
			}
		}
		int response[5] = { NET_PACKET_KEEPALIVE_ACK, (int)sync.hostTimestamp, 0, 0, 0 };
		Net_SendDirectPlayPacket(sender, response, sizeof(response), 0);
		int request[6] = { NET_PACKET_JOIN_REQUEST, FRONTEND_NET_VERSION, 0, 0, 0, 0 };
		memcpy(request + 2, g_gameConfig.password, sizeof(g_gameConfig.password));
		Net_SendPacketAndFlush(sender, request, sizeof(request));
		g_session.phase = SESSION_ADMISSION;
		return 1;
	}
	return XWA_NETWORK_PENDING;
}

static int XwaNetworkSession_Register(void) {
	if (!g_session.registered) {
		XwaNetworkMetadata_Build(&g_session.metadata, 0);
		AeronDplayDirectoryError error =
			AeronDplayDirectory_StartHosting(&g_session.instance, &g_session.metadata.room);
		if (error)
			return XwaNetworkSession_Fail(error);
		g_session.registered = 1;
		g_session.published = g_session.metadata.room;
	}
	AeronDplayDirectoryStatus status;
	AeronDplayDirectory_GetHostStatus(&status);
	if (status.state == AERON_DPLAY_DIRECTORY_FAILED)
		return XwaNetworkSession_Fail(status.error);
	if (status.state != AERON_DPLAY_DIRECTORY_SUCCEEDED)
		return XWA_NETWORK_PENDING;
	g_session.phase = SESSION_ESTABLISHED;
	Aeron_LogInfo("xwa.network", "game registered with the lobby, this computer has player id %d",
				  g_frontState.netRuntimeLocalPlayer.playerId);
	return 1;
}

int XwaNetworkSession_Tick(void) {
	HRESULT result;
	if (g_session.lost)
		return XwaNetworkSession_Fail(AERON_DPLAY_DIRECTORY_ERROR_CONNECTION_FAILED);
	switch (g_session.phase) {
		case SESSION_CLOSE: {
			if (g_session.closing || AeronDplay_IsActive())
				return XWA_NETWORK_PENDING;
			AeronDplayDirectoryError error = XwaNetworkSession_Configure();
			if (error == AERON_DPLAY_DIRECTORY_ERROR_BUSY)
				return XWA_NETWORK_PENDING;
			if (error)
				return XwaNetworkSession_Fail(error);
			g_session.phase = SESSION_FACTORY;
			break;
		}
		case SESSION_FACTORY:
			if (!XwaNetworkSession_Factory())
				return XwaNetworkSession_Fail(AERON_DPLAY_DIRECTORY_ERROR_CONNECTION_FAILED);
			if (!g_session.host) {
				AeronDplayDirectoryError error = AeronDplayDirectory_BeginJoin(&g_session.instance);
				if (error)
					return XwaNetworkSession_Fail(error);
				AeronDplayJoinStatus join;
				AeronDplayDirectory_GetJoinStatus(&join);
				g_session.deadline = join.deadline_us;
			}
			g_session.phase = g_session.host ? SESSION_OPEN : SESSION_PREPARE;
			break;
		case SESSION_PREPARE: {
			AeronDplayJoinStatus join;
			AeronDplayDirectory_GetJoinStatus(&join);
			if (join.preparation.state == AERON_DPLAY_DIRECTORY_FAILED ||
				join.preparation.state == AERON_DPLAY_DIRECTORY_CANCELLED)
				return XwaNetworkSession_Fail(join.preparation.error);
			if (join.preparation.state == AERON_DPLAY_DIRECTORY_SUCCEEDED)
				g_session.phase = SESSION_OPEN;
			break;
		}
		case SESSION_OPEN: {
			DPSESSIONDESC2 desc = { 0 };
			desc.dwSize = sizeof(desc);
			desc.guidApplication = g_frontendNetXwaDirectPlayAppGuid;
			desc.guidInstance = g_session.instance;
			desc.dwMaxPlayers = 16;
			desc.lpszSessionNameA = g_session.name;
			g_session.opened = 1;
			result = g_frontState.netDirectPlay->lpVtbl->Open(g_frontState.netDirectPlay, &desc,
															  g_session.host ? DPOPEN_CREATE : DPOPEN_JOIN);
			if (result == DPERR_PENDING || result == DPERR_BUSY)
				break;
			if (result)
				return XwaNetworkSession_FailDirectPlay(result);
			g_session.instance = g_frontState.netJoinedSessionGuid = desc.guidInstance;
			g_session.phase = SESSION_PLAYER;
			break;
		}
		case SESSION_PLAYER: {
			int player = Net_CreateDirectPlayPlayer(g_session.info, g_session.player);
			if (player == XWA_NETWORK_PENDING)
				break;
			if (!player)
				return XwaNetworkSession_Fail(AERON_DPLAY_DIRECTORY_ERROR_CONNECTION_FAILED);
			g_frontState.netPlayers[0].playerId = player;
			g_frontState.netRuntimeLocalPlayer = g_frontState.netPlayers[0];
			g_session.phase = g_session.host ? SESSION_GROUP : SESSION_ROSTER;
			break;
		}
		case SESSION_GROUP: {
			DPID group = 0;
			result = g_frontState.netDirectPlay->lpVtbl->CreateGroup(g_frontState.netDirectPlay, &group, NULL,
																	 NULL, 0, 0);
			if (result == DPERR_PENDING || result == DPERR_BUSY)
				break;
			if (result)
				return XwaNetworkSession_FailDirectPlay(result);
			g_frontState.netGroupDplayId = (int)group;
			g_frontState.netRuntimeReliablePeerSlots[0].directPlayId = g_frontState.netGroupDplayId;
			g_frontState.netSequenceCount = 1;
			g_session.phase = SESSION_ROSTER;
			break;
		}
		case SESSION_ROSTER:
			g_frontState.netPlayerCount = 1;
			Net_RefreshPlayerRoster();
			g_frontState.netRuntimeRecvQueueReadIndex = g_frontState.netRuntimeRecvQueueWriteIndex = 0;
			g_frontState.netRuntimeRecvQueueCount = 0;
			if (g_session.host) {
				g_frontState.netHostPlayerId = g_frontState.netRuntimeLocalPlayer.playerId;
				Net_SetPlayerReady(Net_GetLocalPlayerId());
				g_session.phase = SESSION_REGISTER;
			} else
				g_session.phase = SESSION_HANDSHAKE;
			break;
		case SESSION_REGISTER:
			Net_PumpIncomingPackets();
			return XwaNetworkSession_Register();
		case SESSION_HANDSHAKE:
			return XwaNetworkSession_Handshake();
		case SESSION_ADMISSION:
		case SESSION_ESTABLISHED:
			return 1;
		case SESSION_FAILED:
		case SESSION_IDLE:
			return 0;
	}
	return XWA_NETWORK_PENDING;
}

int XwaNetworkSession_Admission(int sender, int player) {
	if (g_session.phase != SESSION_ADMISSION || sender != g_frontState.netHostPlayerId ||
		player != g_frontState.netRuntimeLocalPlayer.playerId || g_session.lost ||
		Aeron_NowUs() >= g_session.deadline)
		return 0;
	AeronDplayDirectory_FinishJoin();
	g_session.deadline = 0;
	g_session.phase = SESSION_ESTABLISHED;
	Aeron_LogInfo("xwa.network", "admitted by the host (player id %d), this computer has player id %d",
				  sender, player);
	return 1;
}

void XwaNetworkSession_Reject(void) {
	XwaNetworkSession_Leave();
	AeronDplayDirectory_FinishJoin();
	g_session.cancel_join = 0;
}

void XwaNetworkSession_HostLost(void) {
	Aeron_LogWarn("xwa.network", "the host left the session%s", g_session.flight ? " during the flight" : "");
	if (g_session.phase != SESSION_ESTABLISHED || g_session.flight)
		g_session.lost = 1;
}

int XwaNetworkSession_IsLost(void) { return g_session.lost; }

int XwaNetworkSession_IsConnecting(void) {
	return g_session.phase > SESSION_IDLE && g_session.phase < SESSION_ADMISSION;
}

XwaNetworkSessionStatus XwaNetworkSession_GetStatus(void) {
	XwaNetworkSessionStatus status = { XWA_NETWORK_SESSION_IDLE, g_session.error };
	if (g_session.phase == SESSION_FAILED)
		status.state = XWA_NETWORK_SESSION_FAILED;
	else if (g_session.phase == SESSION_ESTABLISHED)
		status.state = XWA_NETWORK_SESSION_ESTABLISHED;
	else if (g_session.phase == SESSION_ADMISSION)
		status.state = XWA_NETWORK_SESSION_ADMISSION;
	else if (g_session.phase != SESSION_IDLE || g_session.closing)
		status.state = XWA_NETWORK_SESSION_PENDING;
	return status;
}

void XwaNetworkSession_Service(void) {
	if (g_session.closing && !AeronDplay_IsActive()) {
		if (g_session.cancel_join)
			AeronDplayDirectory_CancelJoin();
		g_session.cancel_join = g_session.closing = 0;
	}
	if (g_session.phase == SESSION_FAILED || g_session.phase == SESSION_IDLE || g_session.closing)
		return;
	if (g_session.lost && !g_session.flight) {
		XwaNetworkSession_Fail(AERON_DPLAY_DIRECTORY_ERROR_CONNECTION_FAILED);
		return;
	}
	if (g_session.deadline) {
		AeronDplayJoinStatus join;
		AeronDplayDirectory_GetJoinStatus(&join);
		if (Aeron_NowUs() >= g_session.deadline || join.preparation.state == AERON_DPLAY_DIRECTORY_FAILED) {
			XwaNetworkSession_Fail(join.preparation.error ? join.preparation.error
														  : AERON_DPLAY_DIRECTORY_ERROR_TIMEOUT);
			return;
		}
	}
	if (!g_session.host || !g_session.registered || g_session.phase != SESSION_ESTABLISHED ||
		g_session.flight)
		return;
	/* The host answers requests to join in the mission setup screen only. */
	int accepting = g_frontState.screenStates[g_frontState.screenStackTop].updateFn == MissionSetup_Update &&
					g_frontState.frameCounter > 0;
	XwaNetworkMetadata current;
	XwaNetworkMetadata_Build(&current, accepting);
	if (!current.room.players)
		return;
	if (memcmp(&current.room, &g_session.published, sizeof(current.room)) &&
		!AeronDplayDirectory_UpdateHost(&current.room))
		g_session.published = current.room;
	g_session.metadata = current;
	AeronDplayDirectoryStatus status;
	AeronDplayDirectory_GetHostStatus(&status);
	uint64_t now = Aeron_NowUs();
	if (status.state == AERON_DPLAY_DIRECTORY_FAILED && now >= g_session.retry) {
		Aeron_LogWarn("xwa.network", "the lobby registration failed (%s), registering again",
					  XwaNetworkSession_ErrorName(status.error));
		AeronDplayDirectory_StartHosting(&g_session.instance, &g_session.published);
		g_session.retry = now + 15000000;
	}
}

void XwaNetworkSession_BeginFlight(void) {
	if (g_session.phase != SESSION_ESTABLISHED)
		return;
	if (g_session.host && g_session.registered) {
		XwaNetworkMetadata current;
		XwaNetworkMetadata_Build(&current, 0);
		if (current.room.players)
			g_session.metadata = current;
		g_session.metadata.room.state = AERON_DPLAY_ROOM_FLIGHT;
		g_session.metadata.room.joinable = 0;
		if (!AeronDplayDirectory_UpdateHost(&g_session.metadata.room))
			g_session.published = g_session.metadata.room;
	}
	g_session.flight = 1;
}

void XwaNetworkSession_EndFlight(void) {
	if (!g_session.flight)
		return;
	g_session.flight = 0;
	Net_RefreshPlayerRoster();
	if (g_session.lost) {
		/* Tell the next screen, like Net_HandleFrontendRosterPacket does. */
		uint32_t packet = NET_PACKET_HOST_CANCELLED;

		g_session.lost = 0;
		Net_SendPacketAndFlush(g_frontState.netRuntimeLocalPlayer.playerId, &packet, 4);
	}
}

void XwaNetworkSession_Shutdown(void) {
	memset(&g_session, 0, sizeof(g_session));
	g_origin[0] = 0;
}
