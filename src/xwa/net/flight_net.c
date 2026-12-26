#include "xwa/net/flight_net.h"

#include "xwa/assets/string_table.h"
#include "xwa/config/game_config.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/flight_display.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/player/player.h"
#include "xwa/frontend/frontend_input.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/net/flight_sync.h"
#include "xwa/net/net_packets.h"
#include "xwa/net/net_reliable.h"
#include "xwa/net/net_session.h"
#include "xwa/util/debug.h"
#include "xwa/util/time.h"
#ifdef XWA_MODERN
#include "xwa_runtime/input/flight_controls.h"
#endif

#include <stddef.h>
#include <stdio.h>
#include <string.h>

// GLOBAL: XWA 0x770E7C
int g_flightNetResyncPlayerDplayId;
// GLOBAL: XWA 0x80DA20
int g_playerAbortFlags[8];
// GLOBAL: XWA 0x76EA38
uint32_t g_flightNetScratchPacket[128];
// GLOBAL: XWA 0x76E820
uint32_t g_flightNetInputDeltaBatchPacket[128];
// GLOBAL: XWA 0x76EA2C
int g_flightNetInputDeltaBatchLen;
// GLOBAL: XWA 0x76E5D0
int g_flightNetLastInputBatchSendTime;
// GLOBAL: XWA 0x76EC58
int g_flightNetInputBatchIntervalTicks;
// GLOBAL: XWA 0x5FF3E4
const int g_flightNetSmallSessionPlayerThreshold = 3;
// GLOBAL: XWA 0x910680
int g_playerConnected[8];
// GLOBAL: XWA 0x80AD40
char g_playerTauntText[8][280];

#pragma pack(push, 1)
typedef struct FlightNetOptionsWire {
	uint32_t flightResolutionMode;
	uint32_t pilotRating;
	int32_t cockpitLookAvailable;
	int32_t cockpitToggleAvailable;
	uint32_t throttlePreset0;
	uint32_t laserPreset0;
	uint32_t shieldPreset0;
	uint32_t beamPreset0;
	uint32_t throttlePreset1;
	uint32_t laserPreset1;
	uint32_t shieldPreset1;
	uint32_t beamPreset1;
	uint32_t yawRollSwap;
} FlightNetOptionsWire;

typedef struct FlightNetOptionsPacket {
	uint32_t packetType;
	FlightNetOptionsWire options;
} FlightNetOptionsPacket;

typedef struct FlightNetRosterOptionsPacket {
	uint32_t packetType;
	uint32_t newNet;
	FlightNetOptionsWire options[8];
} FlightNetRosterOptionsPacket;

typedef struct FlightNetTauntPacket {
	uint32_t packetType;
	uint32_t playerIdx;
	char taunts[280];
} FlightNetTauntPacket;

typedef struct FlightNetWorldStateChunkRecord {
	int32_t worldOffset;
	int32_t dataSize;
} FlightNetWorldStateChunkRecord;
#pragma pack(pop)

typedef char flight_net_options_wire_size[(sizeof(FlightNetOptionsWire) == 52) ? 1 : -1];
typedef char flight_net_options_packet_size[(sizeof(FlightNetOptionsPacket) == 56) ? 1 : -1];
typedef char flight_net_roster_options_packet_size[(sizeof(FlightNetRosterOptionsPacket) == 424) ? 1 : -1];
typedef char flight_net_taunt_packet_size[(sizeof(FlightNetTauntPacket) == 288) ? 1 : -1];
typedef char flight_net_world_state_chunk_record_size[(sizeof(FlightNetWorldStateChunkRecord) == 8) ? 1 : -1];

// FUNCTION: XWA 0x4EB010
extern __inline char* FlightNet_GetStatusPlayerName(void) {
	int playerSlot;
	int statusDpid;

	statusDpid = g_flightNetResyncPlayerDplayId;
	if (statusDpid == 0) {
		statusDpid = NetSession_GetHostDplayId();
		g_flightNetResyncPlayerDplayId = statusDpid;
	}

	playerSlot = NetSession_FindPlayerSlotByDpid(statusDpid);
	if (g_playerAbortFlags[playerSlot]) {
		g_flightNetResyncPlayerDplayId = NetSession_GetHostDplayId();
		playerSlot = NetSession_FindPlayerSlotByDpid(NetSession_GetHostDplayId());
	}

	if (!g_players[playerSlot].connectedFlag) {
		g_flightNetResyncPlayerDplayId = NetSession_GetHostDplayId();
		playerSlot = NetSession_FindPlayerSlotByDpid(NetSession_GetHostDplayId());
	}

	return NetSession_GetPlayerName(playerSlot);
}

// FUNCTION: XWA 0x4EB090
int FlightNet_SyncPlayerOptionsAndTaunts(void) {
	int senderDpid;
	int outAux;
	int stillLoadingAltText;
	uint32_t lastStillLoadingUiTime;
	int hostDpid;
	int playerIdx;
	uint32_t nowMs;
	char* playerName;
	char line1[256];

	stillLoadingAltText = 1;
	lastStillLoadingUiTime = 0;
	hostDpid = NetSession_GetHostDplayId();

	if (g_activeFlightPlayerCount > 1) {
		int receivedTauntCount;
		const int* packet;

		if (NetSession_GetLocalPlayerId() != 0) {
			int receivedOptionsCount;
			uint32_t lastPacketTime;

			for (playerIdx = 0; playerIdx < g_activeFlightPlayerCount; ++playerIdx) {
				g_players[playerIdx].network.flightResolutionMode = 0;
				g_players[playerIdx].pilotRating = 0;
				g_players[playerIdx].throttlePreset[0] = 0x5555;
				g_players[playerIdx].laserPreset[0] = 0;
				g_players[playerIdx].shieldPreset[0] = 0;
				g_players[playerIdx].beamPreset[0] = 0;
				g_players[playerIdx].throttlePreset[1] = -1;
				g_players[playerIdx].laserPreset[1] = 2;
				g_players[playerIdx].shieldPreset[1] = 2;
				g_players[playerIdx].beamPreset[1] = 2;
				g_players[playerIdx].yawRollSwap = 0;
				if (playerIdx != g_localPlayer) {
					g_players[playerIdx].cockpitLookAvailable = 0;
					g_players[playerIdx].cockpitToggleAvailable = 0;
				}
			}
			NetSession_CountActivePlayers();
			g_players[g_localPlayer].network.flightResolutionMode = (uint16_t)g_flightResolutionMode;
			g_players[g_localPlayer].pilotRating = (uint16_t)g_pilotData.pilotRating;
			g_players[g_localPlayer].throttlePreset[0] =
				(int16_t)(0xffffu * g_gameConfig.presetThrottle[0] / 100u);
			g_players[g_localPlayer].laserPreset[0] = g_gameConfig.presetLaser[0];
			g_players[g_localPlayer].shieldPreset[0] = g_gameConfig.presetShield[0];
			g_players[g_localPlayer].beamPreset[0] = g_gameConfig.presetBeam[0];
			g_players[g_localPlayer].throttlePreset[1] =
				(int16_t)(0xffffu * g_gameConfig.presetThrottle[1] / 100u);
			g_players[g_localPlayer].laserPreset[1] = g_gameConfig.presetLaser[1];
			g_players[g_localPlayer].shieldPreset[1] = g_gameConfig.presetShield[1];
			g_players[g_localPlayer].beamPreset[1] = g_gameConfig.presetBeam[1];
#ifdef XWA_MODERN
			/* The index is the player count here, not a player. With eight players
			   the original writes past the end of the table. */
			if (playerIdx < XWA_PLAYER_COUNT)
#endif
				g_players[playerIdx].yawRollSwap = 1;

			FlightAlert_SaveBoxBackground();
			FlightAlert_DrawBox(1, g_strDiskIoMessages[32], NULL, 0x30u);

			receivedOptionsCount = 0;
			lastPacketTime = timeGetTime();
			while (receivedOptionsCount < NetSession_CountActivePlayers() - 1) {
				packet = NetSession_WaitForGamePacket(&senderDpid, &outAux, 60);
				nowMs = timeGetTime();
				if (packet != NULL) {
					lastPacketTime = nowMs;
					if (packet[0] == NET_PACKET_STILL_LOADING) {
						nowMs = timeGetTime();
						if ((int32_t)(nowMs - lastStillLoadingUiTime) > 200) {
							lastStillLoadingUiTime = nowMs;
							playerName =
								NetSession_GetPlayerName(NetSession_FindPlayerSlotByDpid(senderDpid));
							if (playerName == NULL) {
								strcpy(line1, g_strDiskIoMessages[33]);
							} else {
								strcpy(line1, playerName);
								stillLoadingAltText = !stillLoadingAltText;
								strcat(line1, stillLoadingAltText ? g_strDiskIoMessages[34]
																  : g_strDiskIoMessages[35]);
							}
							FlightAlert_DrawBox(3, line1, NULL, 0x30u);
						}
					}
					if (packet[0] == NET_PACKET_PLAYER_OPTIONS) {
						const FlightNetOptionsWire* options;

						options = &((const FlightNetOptionsPacket*)packet)->options;
						playerIdx = NetSession_FindPlayerSlotByDpid(senderDpid);
						g_players[playerIdx].network.flightResolutionMode =
							(uint16_t)options->flightResolutionMode;
						g_players[playerIdx].pilotRating = (uint16_t)options->pilotRating;
						g_players[playerIdx].cockpitLookAvailable = (uint8_t)options->cockpitLookAvailable;
						g_players[playerIdx].cockpitToggleAvailable = (char)options->cockpitToggleAvailable;
						g_players[playerIdx].throttlePreset[0] = (int16_t)options->throttlePreset0;
						g_players[playerIdx].laserPreset[0] = (uint8_t)options->laserPreset0;
						g_players[playerIdx].shieldPreset[0] = (uint8_t)options->shieldPreset0;
						g_players[playerIdx].beamPreset[0] = (uint8_t)options->beamPreset0;
						g_players[playerIdx].throttlePreset[1] = (int16_t)options->throttlePreset1;
						g_players[playerIdx].laserPreset[1] = (uint8_t)options->laserPreset1;
						g_players[playerIdx].shieldPreset[1] = (uint8_t)options->shieldPreset1;
						g_players[playerIdx].beamPreset[1] = (uint8_t)options->beamPreset1;
						g_players[playerIdx].yawRollSwap = (uint8_t)options->yawRollSwap;
						++receivedOptionsCount;
					}
				} else if (nowMs - lastPacketTime > 60000u) {
					return 0;
				}
			}

			FlightAlert_RestoreBoxBackground();

			{
				FlightNetRosterOptionsPacket* roster;

				roster = (FlightNetRosterOptionsPacket*)g_flightNetScratchPacket;
				roster->packetType = NET_PACKET_PLAYER_OPTIONS_ROSTER;
				roster->newNet = (uint32_t)g_flightConfNewNet;
				for (playerIdx = 0; playerIdx < g_activeFlightPlayerCount; ++playerIdx) {
					roster->options[playerIdx].flightResolutionMode =
						g_players[playerIdx].network.flightResolutionMode;
					roster->options[playerIdx].pilotRating = g_players[playerIdx].pilotRating;
					roster->options[playerIdx].cockpitLookAvailable =
						(int8_t)g_players[playerIdx].cockpitLookAvailable;
					roster->options[playerIdx].cockpitToggleAvailable =
						(int8_t)g_players[playerIdx].cockpitToggleAvailable;
					roster->options[playerIdx].throttlePreset0 =
						(uint16_t)g_players[playerIdx].throttlePreset[0];
					roster->options[playerIdx].laserPreset0 = g_players[playerIdx].laserPreset[0];
					roster->options[playerIdx].shieldPreset0 = g_players[playerIdx].shieldPreset[0];
					roster->options[playerIdx].beamPreset0 = g_players[playerIdx].beamPreset[0];
					roster->options[playerIdx].throttlePreset1 =
						(uint16_t)g_players[playerIdx].throttlePreset[1];
					roster->options[playerIdx].laserPreset1 = g_players[playerIdx].laserPreset[1];
					roster->options[playerIdx].shieldPreset1 = g_players[playerIdx].shieldPreset[1];
					roster->options[playerIdx].beamPreset1 = g_players[playerIdx].beamPreset[1];
					roster->options[playerIdx].yawRollSwap = g_players[playerIdx].yawRollSwap;
				}
			}
			NetSession_BroadcastPacketToPlayers(g_flightNetScratchPacket, 52 * g_activeFlightPlayerCount + 8);

			do {
				packet = NetSession_WaitForGamePacket(&senderDpid, &outAux, 60);
				if (packet == NULL) {
					return 0;
				}
			} while (packet[0] != NET_PACKET_PLAYER_OPTIONS_ROSTER);
		} else {
			FlightNetOptionsPacket* request;

			request = (FlightNetOptionsPacket*)g_flightNetScratchPacket;
			request->packetType = NET_PACKET_PLAYER_OPTIONS;
			request->options.flightResolutionMode = (uint32_t)g_flightResolutionMode;
			request->options.pilotRating = (uint32_t)g_pilotData.pilotRating;
			request->options.cockpitLookAvailable = (int8_t)g_players[g_localPlayer].cockpitLookAvailable;
			request->options.cockpitToggleAvailable = (int8_t)g_players[g_localPlayer].cockpitToggleAvailable;
			request->options.throttlePreset0 = 0xffffu * g_gameConfig.presetThrottle[0] / 100u;
			request->options.laserPreset0 = g_gameConfig.presetLaser[0];
			request->options.shieldPreset0 = g_gameConfig.presetShield[0];
			request->options.beamPreset0 = g_gameConfig.presetBeam[0];
			request->options.throttlePreset1 = 0xffffu * g_gameConfig.presetThrottle[1] / 100u;
			request->options.laserPreset1 = g_gameConfig.presetLaser[1];
			request->options.shieldPreset1 = g_gameConfig.presetShield[1];
			request->options.beamPreset1 = g_gameConfig.presetBeam[1];
			request->options.yawRollSwap = 0;
			NetSession_SendPacket(hostDpid, g_flightNetScratchPacket, sizeof(FlightNetOptionsPacket));

			FlightAlert_SaveBoxBackground();
			FlightAlert_DrawBox(1, g_strDiskIoMessages[32], NULL, 0x30u);
			do {
				packet = NetSession_WaitForGamePacket(&senderDpid, &outAux, 60);
				if (packet == NULL) {
					return 0;
				}
				if (packet[0] == NET_PACKET_STILL_LOADING) {
					nowMs = timeGetTime();
					if ((int32_t)(nowMs - lastStillLoadingUiTime) > 200) {
						lastStillLoadingUiTime = nowMs;
						playerName = NetSession_GetPlayerName(NetSession_FindPlayerSlotByDpid(senderDpid));
						if (playerName == NULL) {
							strcpy(line1, g_strDiskIoMessages[33]);
						} else {
							strcpy(line1, playerName);
							stillLoadingAltText = !stillLoadingAltText;
							strcat(line1,
								   stillLoadingAltText ? g_strDiskIoMessages[34] : g_strDiskIoMessages[35]);
						}
						FlightAlert_DrawBox(3, line1, NULL, 0x30u);
					}
				}
			} while (packet[0] != NET_PACKET_PLAYER_OPTIONS_ROSTER);

			{
				const FlightNetRosterOptionsPacket* roster;

				roster = (const FlightNetRosterOptionsPacket*)packet;
				g_flightConfNewNet = (int)roster->newNet;
				for (playerIdx = 0; playerIdx < g_activeFlightPlayerCount; ++playerIdx) {
					g_players[playerIdx].network.flightResolutionMode =
						(uint16_t)roster->options[playerIdx].flightResolutionMode;
					g_players[playerIdx].pilotRating = (uint16_t)roster->options[playerIdx].pilotRating;
					g_players[playerIdx].cockpitLookAvailable =
						(uint8_t)roster->options[playerIdx].cockpitLookAvailable;
					g_players[playerIdx].cockpitToggleAvailable =
						(char)roster->options[playerIdx].cockpitToggleAvailable;
					g_players[playerIdx].throttlePreset[0] =
						(int16_t)roster->options[playerIdx].throttlePreset0;
					g_players[playerIdx].laserPreset[0] = (uint8_t)roster->options[playerIdx].laserPreset0;
					g_players[playerIdx].shieldPreset[0] = (uint8_t)roster->options[playerIdx].shieldPreset0;
					g_players[playerIdx].beamPreset[0] = (uint8_t)roster->options[playerIdx].beamPreset0;
					g_players[playerIdx].throttlePreset[1] =
						(int16_t)roster->options[playerIdx].throttlePreset1;
					g_players[playerIdx].laserPreset[1] = (uint8_t)roster->options[playerIdx].laserPreset1;
					g_players[playerIdx].shieldPreset[1] = (uint8_t)roster->options[playerIdx].shieldPreset1;
					g_players[playerIdx].beamPreset[1] = (uint8_t)roster->options[playerIdx].beamPreset1;
					g_players[playerIdx].yawRollSwap = (uint8_t)roster->options[playerIdx].yawRollSwap;
				}
			}
		}

		for (playerIdx = 0; playerIdx < g_activeFlightPlayerCount; ++playerIdx) {
			g_players[playerIdx].cockpitVisible = g_players[playerIdx].cockpitLookAvailable != 0;
		}

		g_flightNetScratchPacket[0] = NET_PACKET_PLAYER_TAUNTS;
		g_flightNetScratchPacket[1] = (uint32_t)g_localPlayer;
		memcpy(&g_flightNetScratchPacket[2], g_gameConfig.taunt1, sizeof(g_playerTauntText[0]));
		NetSession_SendPacket(0, g_flightNetScratchPacket, sizeof(FlightNetTauntPacket));

		receivedTauntCount = 0;
		NetSession_CountActivePlayers();
		while (receivedTauntCount < NetSession_CountActivePlayers()) {
			packet = NetSession_WaitForGamePacket(&senderDpid, &outAux, 30);
			if (packet == NULL) {
				break;
			}
			if (packet[0] == NET_PACKET_STILL_LOADING) {
				nowMs = timeGetTime();
				if ((int32_t)(nowMs - lastStillLoadingUiTime) > 200) {
					lastStillLoadingUiTime = nowMs;
					playerName = NetSession_GetPlayerName(NetSession_FindPlayerSlotByDpid(senderDpid));
					if (playerName == NULL) {
						strcpy(line1, g_strDiskIoMessages[33]);
					} else {
						strcpy(line1, playerName);
						stillLoadingAltText = !stillLoadingAltText;
						strcat(line1,
							   stillLoadingAltText ? g_strDiskIoMessages[34] : g_strDiskIoMessages[35]);
					}
					FlightAlert_DrawBox(3, line1, NULL, 0x30u);
				}
			} else if (packet[0] == NET_PACKET_PLAYER_TAUNTS) {
				memcpy(g_playerTauntText[packet[1]], &packet[2], sizeof(g_playerTauntText[0]));
				++receivedTauntCount;
			}
		}
		FlightAlert_RestoreBoxBackground();
	} else {
		g_players[0].network.flightResolutionMode = (uint16_t)g_flightResolutionMode;
		g_players[0].pilotRating = (uint16_t)g_pilotData.pilotRating;
		g_players[0].throttlePreset[0] = (int16_t)(0xffffu * g_gameConfig.presetThrottle[0] / 100u);
		g_players[0].laserPreset[0] = g_gameConfig.presetLaser[0];
		g_players[0].shieldPreset[0] = g_gameConfig.presetShield[0];
		g_players[0].beamPreset[0] = g_gameConfig.presetBeam[0];
		g_players[0].throttlePreset[1] = (int16_t)(0xffffu * g_gameConfig.presetThrottle[1] / 100u);
		g_players[0].laserPreset[1] = g_gameConfig.presetLaser[1];
		g_players[0].shieldPreset[1] = g_gameConfig.presetShield[1];
		g_players[0].beamPreset[1] = g_gameConfig.presetBeam[1];
		g_players[0].yawRollSwap = 0;
		memcpy(g_playerTauntText, g_gameConfig.taunt1, sizeof(g_playerTauntText[0]));
	}

	return 1;
}

// FUNCTION: XWA 0x4EBDD0
int FlightNet_BroadcastStillLoadingPulse(void) {
	g_flightNetScratchPacket[0] = NET_PACKET_STILL_LOADING;
	return NetSession_SendPacket(0, g_flightNetScratchPacket, 4);
}

// FUNCTION: XWA 0x4EBE10
int FlightNet_SendStillLoadingPulse(void) {
	g_flightNetScratchPacket[0] = NET_PACKET_STILL_LOADING;
	return NetSession_SendPacket(NetSession_GetHostDplayId(), g_flightNetScratchPacket, 4);
}

// FUNCTION: XWA 0x4EBDF0
extern __inline int FlightNet_BroadcastLocalPlayerLeft(void) {
	g_flightNetScratchPacket[0] = NET_PACKET_SESSION_ABORT;
	return NetSession_BroadcastPacketToPlayers(g_flightNetScratchPacket, 4);
}

// FUNCTION: XWA 0x4EBE30
extern __inline int FlightNet_BroadcastPlayerDisconnected(int playerIdx) {
	int result;

	g_flightNetScratchPacket[0] = NET_PACKET_PLAYER_DISCONNECTED;
	g_flightNetScratchPacket[1] = (uint32_t)playerIdx;
	result = NetSession_BroadcastPacketToPlayers(g_flightNetScratchPacket, 8);
	g_playerConnected[playerIdx] = 0;
	return result;
}

// FUNCTION: XWA 0x4EBE70
extern __inline int FlightNet_BroadcastPlayerAbort(int playerIdx) {
	g_flightNetScratchPacket[0] = NET_PACKET_PLAYER_ABORT;
	g_flightNetScratchPacket[1] = (uint32_t)playerIdx;
	return NetSession_BroadcastPacketToPlayers(g_flightNetScratchPacket, 8);
}

// FUNCTION: XWA 0x4EDB80
int FlightNet_SendWorldChecksumToLocalPlayer(const int* worldChecksum, const int* peerChecksum,
											 int checksumDwordCount) {
	g_flightNetScratchPacket[0] = NET_PACKET_WORLD_CHECKSUM;
	g_flightNetScratchPacket[1] = (uint32_t)g_serverTickTime;
	memcpy(&g_flightNetScratchPacket[2], worldChecksum, (size_t)checksumDwordCount * sizeof(int));
	memcpy(&g_flightNetScratchPacket[2 + checksumDwordCount], peerChecksum,
		   (size_t)checksumDwordCount * sizeof(int));
	return NetSession_SendPacket(NetSession_GetHostDplayId(), g_flightNetScratchPacket,
								 8 * checksumDwordCount + 8);
}

// FUNCTION: XWA 0x4EDC00
int FlightNet_BroadcastWorldChecksum(const int* worldChecksum, const int* peerChecksum,
									 int checksumDwordCount) {
	g_flightNetScratchPacket[0] = NET_PACKET_SERVER_CHECKSUM;
	g_flightNetScratchPacket[1] = (uint32_t)g_serverTickTime;
	memcpy(&g_flightNetScratchPacket[2], worldChecksum, (size_t)checksumDwordCount * sizeof(int));
	memcpy(&g_flightNetScratchPacket[2 + checksumDwordCount], peerChecksum,
		   (size_t)checksumDwordCount * sizeof(int));
	return NetSession_BroadcastPacketToPlayers(g_flightNetScratchPacket, 8 * checksumDwordCount + 8);
}

// FUNCTION: XWA 0x4EBEA0
extern __inline void FlightNet_MarkPilotNetworkPlayerLeft(int playerIdx) {
	int i;

	for (i = 0; i < 8; ++i) {
		if (g_pilotData.networkPlayers[i].directPlayId == g_players[playerIdx].network.directPlayId) {
			goto found;
		}
	}
	i = 0;

found:
	g_pilotData.networkPlayers[i].m60 = 1;
}

// FUNCTION: XWA 0x4EBA20
int FlightNet_WaitForMissionStart(void) {
	int stillLoadingAltText;
	int activePlayerCount;
	int senderDpid;
	int recvAux;
	uint32_t lastStillLoadingUiTime;
	char line1[256];

	stillLoadingAltText = 1;
	memset(g_flightNetLastInputDeltaCodeByPlayer, 0, sizeof(g_flightNetLastInputDeltaCodeByPlayer));
	memset(g_flightNetPeerSilenceTicks, 0, sizeof(g_flightNetPeerSilenceTicks));
	lastStillLoadingUiTime = 0;
	g_lastFrameTime = 0;
	g_lastKeyframeTime = 0;
	g_flightNetResyncPlayerDplayId = 0;
	g_flightNetLastInputBatchSendTime = 0;
	g_flightNetInputDeltaBatchLen = 5;
	g_flightNetInputDeltaBatchPacket[0] = NET_PACKET_INPUT_BATCH;
	g_flightNetInputDeltaBatchPacket[1] = 0;
	g_flightNetInputBatchIntervalTicks = 23;
	g_flightNetRecoveryUiActive = 0;
	g_flightNetPendingAckCount = 0;
	g_flightNetClockAdjustAccumTicks = 0;
	g_flightNetHostTimeoutElapsedMs = 0;

	if (g_activeFlightPlayerCount == 1) {
		g_serverTickTime = 0;
		g_flightNetClockLeadAllowanceMs = 30;
		g_gameTime = 0;
		g_inputTimestamp = 30;
		Time_GetFrameDelta();
		return 1;
	}

	activePlayerCount = NetSession_CountActivePlayers();
	{
		int hostDpid;

		hostDpid = NetSession_GetHostDplayId();
		g_flightNetScratchPacket[0] = NET_PACKET_MISSION_LOADING_READY;
		NetSession_SendPacket(hostDpid, g_flightNetScratchPacket, 4);
	}

	if (NetSession_GetLocalPlayerId() != 0) {
		int readyPacketCount;

		readyPacketCount = 0;
		if (activePlayerCount > 0) {
			while (1) {
				int* readyPacket;

				readyPacket = NetSession_WaitForGamePacket(&senderDpid, &recvAux, 60);
				if (!readyPacket) {
					return 0;
				}
				if (readyPacket[0] == NET_PACKET_MISSION_LOADING_READY) {
					++readyPacketCount;
					if (readyPacketCount >= activePlayerCount) {
						break;
					}
				}
			}
		}

		g_flightNetScratchPacket[0] = NET_PACKET_FLIGHT_MISSION_START;
		NetSession_BroadcastPacketToPlayers(g_flightNetScratchPacket, 4);
	}

	FlightAlert_SaveBoxBackground();
	FlightAlert_DrawBox(1, g_strDiskIoMessages[32], NULL, 0x30u);
	while (1) {
		int* packet;

		packet = NetSession_WaitForGamePacket(&senderDpid, &recvAux, 60);
		if (!packet) {
			return 0;
		}

		if (packet[0] == NET_PACKET_STILL_LOADING) {
			uint32_t nowMs;

			nowMs = timeGetTime();
			if ((int)(nowMs - lastStillLoadingUiTime) > 200) {
				char* senderName;

				lastStillLoadingUiTime = nowMs;
				senderName = NetSession_GetPlayerName(NetSession_FindPlayerSlotByDpid(senderDpid));
				if (!senderName) {
					strcpy(line1, g_strDiskIoMessages[33]);
				} else {
					strcpy(line1, senderName);
					stillLoadingAltText = !stillLoadingAltText;
					strcat(line1, stillLoadingAltText ? g_strDiskIoMessages[34] : g_strDiskIoMessages[35]);
				}
				FlightAlert_DrawBox(3, line1, NULL, 0x30u);
			}
		}

		if (packet[0] == NET_PACKET_FLIGHT_MISSION_START) {
			FlightAlert_RestoreBoxBackground();
			{
				int hostDpid;

				hostDpid = NetSession_GetHostDplayId();
				g_flightNetScratchPacket[0] = NET_PACKET_ACK;
				NetSession_SendPacket(hostDpid, g_flightNetScratchPacket, 4);
			}
			Time_GetFrameDelta();
			g_serverTickTime = 0;
			g_gameTime = 0;
			g_inputTimestamp = 0;
			g_flightNetClockLeadAllowanceMs = g_asyncFlag != 0 ? 130 : 30;
			switch (g_gameConfig.serverUpdateRate) {
				case 4:
					dtMs = 59;
					break;
				case 6:
					dtMs = 39;
					break;
				case 8:
					dtMs = 29;
					break;
				default:
					dtMs = 29;
					break;
			}

			if (NetSession_GetLocalPlayerId() != 0) {
				int inputLead;

				g_flightNetPendingAckCount = (activePlayerCount != 1) + 1;
				g_flightNetNextClientInputSendTimestamp = 0;
				g_flightNetLastSentWorldMessageTimestamp = 0;
				g_unusedFlightNetMissionStartAckInitFlag = 1;
				while (g_flightNetPendingAckCount != 0 && (unsigned int)g_inputTimestamp < 100u) {
					FlightNet_ProcessIncomingPackets();
					g_inputTimestamp += (int)Time_GetFrameDelta();
				}
				g_flightNetPendingAckCount = 0;
				inputLead = g_inputTimestamp + (int)Time_GetFrameDelta();
				g_inputTimestamp = inputLead;
				g_flightNetClockLeadAllowanceMs = inputLead;
				if (inputLead < 35) {
					int adjustment;

					adjustment = 35 - inputLead;
					g_flightNetClockLeadAllowanceMs = 35;
					g_inputTimestamp += adjustment;
					g_flightNetClockAdjustAccumTicks -= adjustment;
				}
			}
			return 1;
		}
	}
}

// FUNCTION: XWA 0x4EBEE0
void FlightNet_ProcessIncomingPackets(void) {
	FlightInputFrameRecord input;
	int senderDpid;
	int outAux;
	int currentTimestamp;
	int startTimestamp;
	int receiveElapsed;
	int remoteInputElapsed;
	int serverSendElapsed;
	int worldFrameElapsed;
	int worldMessageCount;
	int blinkToggle;
	char line1[80];

	if (!g_players[g_localPlayer].connectedFlag) {
		return;
	}

	worldMessageCount = 0;
	serverSendElapsed = 0;
	remoteInputElapsed = 0;
	receiveElapsed = 0;
	worldFrameElapsed = 0;
#ifdef XWA_MODERN
	/* The original reads this without setting it first when the recovery box is
	   already on screen. */
	blinkToggle = 0;
#endif

	if (g_flightPlayerCount == 1) {
		do {
		} while (NetSession_ReceiveGamePacket(&senderDpid, &outAux) != NULL);
		return;
	}

	if (g_flightNetRecoveryUiActive) {
		startTimestamp = g_flightNetRecoverySavedInputTimestamp - 826;
		currentTimestamp = g_flightNetRecoveryUiBlinkTime + 1;
		currentTimestamp += (int)Time_GetFrameDelta();
	} else {
		currentTimestamp = g_inputTimestamp;
		currentTimestamp += (int)Time_GetFrameDelta();
		startTimestamp = currentTimestamp;
	}

	for (;;) {
		int* packet;
		int frameDelta;

		if (currentTimestamp - startTimestamp > 826) {
			if (g_flightNetRecoveryUiActive) {
				if (FlightInput_HasKeyReady() && FlightInput_GetNextKey() == 27) {
					g_flightNetRecoveryUiActive = 0;
					FlightAlert_RestoreBoxBackground();
					g_inputTimestamp = g_flightNetRecoverySavedInputTimestamp;
					g_serverTickTime = g_gameTime;
					g_flightMissionEndPending = 1;
					g_players[g_localPlayer].connectedFlag = 0;
					FlightNet_BroadcastPlayerAbort(g_localPlayer);
					if (NetSession_GetLocalPlayerId() == 0) {
						FlightNet_MarkPilotNetworkPlayerLeft(g_localPlayer);
					} else {
						FlightNet_BroadcastLocalPlayerLeft();
					}
					return;
				}
				if (currentTimestamp - g_flightNetRecoveryUiBlinkTime > 118) {
					g_flightNetRecoveryUiBlinkTime = currentTimestamp;
					blinkToggle = !blinkToggle;
					if (blinkToggle) {
						FlightAlert_DrawBox(3, g_strDiskIoMessages[30], NULL, 0x34u);
					} else {
						FlightAlert_DrawBox(3, g_strDiskIoMessages[26], NULL, 0x34u);
					}
				}
			} else {
				char* playerName;

				blinkToggle = 1;
				FlightAlert_SaveBoxBackground();
				strcpy(line1, g_strDiskIoMessages[24]);
				playerName = FlightNet_GetStatusPlayerName();
				if (playerName != NULL) {
					strcat(line1, playerName);
				}
				FlightAlert_DrawBox(1, line1, NULL, 0x34u);
				g_flightNetRecoveryUiActive = 1;
				g_flightNetRecoveryUiBlinkTime = currentTimestamp;
				g_flightNetRecoverySavedInputTimestamp = currentTimestamp;
				if (NetSession_GetLocalPlayerId() == 0) {
					NetReliable_CompactLocalReceiveQueue();
					FlightNet_BroadcastPlayerDisconnected(g_localPlayer);
				}
			}
		}

		currentTimestamp += (int)Time_GetFrameDelta();
		packet = NetSession_ReceiveGamePacket(&senderDpid, &outAux);
		frameDelta = (int)Time_GetFrameDelta();
		receiveElapsed += frameDelta;
		currentTimestamp += frameDelta;

		if (packet == NULL) {
			int adjustedTimestamp;
			int elapsedSinceSend;
			int playerIdx;

			if (NetSession_GetLocalPlayerId() == 0) {
				break;
			}

			/* The host sends the next world message when it is due, then looks for
			   packets again. */
			currentTimestamp += (int)Time_GetFrameDelta();
			if (g_flightNetPendingAckCount || g_flightNetRecoveryUiActive) {
				goto no_world_message;
			}
			adjustedTimestamp = g_inputTimestamp + g_flightNetClockAdjustAccumTicks;
			if (g_flightNetNextClientInputSendTimestamp == 0) {
				g_flightNetNextClientInputSendTimestamp =
					adjustedTimestamp + (g_flightNetClockLeadAllowanceMs >> 3);
			}
			elapsedSinceSend = adjustedTimestamp - g_flightNetNextClientInputSendTimestamp;
			if (elapsedSinceSend < dtMs) {
				goto no_world_message;
			}
			if (elapsedSinceSend > 5 * dtMs) {
				g_flightNetNextClientInputSendTimestamp += dtMs;
			} else {
				int oldestInputTimestamp;

				oldestInputTimestamp = 0x7fffffff;
				for (playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
					if (g_players[playerIdx].connectedFlag) {
						InputFrame* lastFrame;

						lastFrame = FlightSync_FindLastNonzeroInputFrame(playerIdx);
						if (lastFrame == NULL) {
							oldestInputTimestamp = 0;
							break;
						}
						if (lastFrame->timestamp < oldestInputTimestamp) {
							oldestInputTimestamp = lastFrame->timestamp;
						}
					}
				}
				if (g_flightNetLastSentWorldMessageTimestamp + dtMs >= oldestInputTimestamp) {
					goto no_world_message;
				}
				g_flightNetNextClientInputSendTimestamp += dtMs;
			}

			++g_flightNetSentWorldMessageCount;
			if (g_flightPlayerCount > 1) {
				int packetTick;
				int packetLen;
				uint8_t* dest;

				packetTick = g_flightNetLastSentWorldMessageTimestamp + dtMs;
				g_flightNetLastSentWorldMessageTimestamp = packetTick;
				g_flightNetWorldChecksumResetAccumMs += packetTick - g_serverTickTime;
				g_flightNetScratchPacket[0] = NET_PACKET_WORLD_MESSAGE;
				g_flightNetScratchPacket[1] = (uint32_t)packetTick;
				if (g_flightNetWorldChecksumResetAccumMs > 472) {
					g_flightNetWorldChecksumResetAccumMs = 0;
					g_flightNetScratchPacket[1] = (uint32_t)packetTick | 0x80000000u;
					memset(g_flightNetWorldChecksumPeerStatus, 0, sizeof(g_flightNetWorldChecksumPeerStatus));
				}

				((uint8_t*)g_flightNetScratchPacket)[8] = 0;
				dest = (uint8_t*)g_flightNetScratchPacket + 9;
				packetLen = 9;
				for (playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
					uint8_t* frameCount;
					InputFrame* frame;
					int frameIdx;

					if (!g_players[playerIdx].connectedFlag) {
						continue;
					}
					++((uint8_t*)g_flightNetScratchPacket)[8];
					frameCount = dest;
					*dest++ = 0;
					++packetLen;
					frame = g_inputHistory[playerIdx];
					for (frameIdx = 0; frameIdx < g_inputFrameCount[playerIdx]; ++frameIdx, ++frame) {
						int code;

						if (!frame->applied || frame->timestamp > packetTick) {
							continue;
						}
						if (dest + 9 - (uint8_t*)g_flightNetScratchPacket > 504 - g_activeFlightPlayerCount) {
							break;
						}
						++*frameCount;

						code = packetTick - frame->timestamp;
						if (code >= 0x10000) {
							code = 127;
						} else if (code >= 368) {
							code = 126;
						} else if (code >= 125) {
							code = 125;
						}
						if (frame->input.key != 0) {
							code |= 0x80;
						}
						*dest++ = (uint8_t)code;
						++packetLen;
						if ((code & 0x7f) == 127) {
							memcpy(dest, &frame->timestamp, sizeof(frame->timestamp));
							dest += 4;
							packetLen += 4;
						} else if ((code & 0x7f) == 126) {
							uint16_t shortDelta;

							shortDelta = (uint16_t)(packetTick - frame->timestamp);
							memcpy(dest, &shortDelta, sizeof(shortDelta));
							dest += 2;
							packetLen += 2;
						} else if ((code & 0x7f) == 125) {
							*dest++ = (uint8_t)(packetTick - frame->timestamp - 125);
							++packetLen;
						}
						if ((code & 0x80) != 0) {
							*dest++ = (uint8_t)frame->input.key;
							++packetLen;
						}

						dest[0] = (uint8_t)frame->input.axisX;
						dest[1] = (uint8_t)frame->input.axisY;
						dest[2] = (uint8_t)frame->input.axisR;
						dest[0] &= 0xfe;
						dest[1] &= 0xfe;
						dest[2] &= 0xfe;
						dest[0] |= frame->input.keyMods & 1;
						dest[1] |= ((int8_t)frame->input.keyMods >> 1) & 1;
						dest[2] |= frame->input.key > 0xff;
						dest += 3;
						packetLen += 3;
						frame->applied = 0;
					}
				}

				NetSession_SendPacket(0, g_flightNetScratchPacket, packetLen);
				if (g_inputLogEnabled == 1) {
					if (g_flightNetServerLogFile == NULL) {
						g_flightNetServerLogFile = fopen("serverlog.txt", "w");
					}
					if (g_flightNetServerLogFile != NULL) {
						const uint8_t* logCursor;

						fprintf(g_flightNetServerLogFile, "%8x\n", g_flightNetScratchPacket[1]);
						logCursor = (const uint8_t*)g_flightNetScratchPacket + 9;
						for (playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
							int loggedCount;
							int logIdx;

							if (!g_players[playerIdx].connectedFlag) {
								continue;
							}
							/* The original logs full input records here, but the packet
							   holds packed ones. */
							loggedCount = *logCursor++;
							fprintf(g_flightNetServerLogFile, " %2x\n", loggedCount);
							for (logIdx = 0; logIdx < loggedCount; ++logIdx) {
								const FlightInputFrameRecord* record;

								record = (const FlightInputFrameRecord*)(logCursor + 4);
								fprintf(g_flightNetServerLogFile, "  %8x %4x %2x %2x %2x\n",
										*(const int*)logCursor, record->key, (uint8_t)record->axisX,
										(uint8_t)record->axisY, record->keyMods);
								logCursor = (const uint8_t*)(record + 1);
							}
						}
						fflush(g_flightNetServerLogFile);
					}
				}
			}

			frameDelta = (int)Time_GetFrameDelta();
			serverSendElapsed += frameDelta;
			currentTimestamp += frameDelta;
			continue;

		no_world_message:
			frameDelta = (int)Time_GetFrameDelta();
			serverSendElapsed += frameDelta;
			currentTimestamp += frameDelta;
			break;
		}

		switch (packet[0]) {
			case NET_PACKET_RESYNC_NOTICE:
				g_flightNetResyncPlayerDplayId = packet[1];
				DebugPrintfChannel(
					0x20000, "ProcessIncomingNetworkPackets Received resync notification for playerid %d.\n",
					g_flightNetResyncPlayerDplayId);
				continue;
			case NET_PACKET_STILL_LOADING:
				if (senderDpid == NetSession_GetHostDplayId()) {
					g_flightNetHostTimeoutElapsedMs = 0;
				} else {
					int playerIdx;

					playerIdx = NetSession_FindPlayerSlotByDpid(senderDpid);
					if (g_players[playerIdx].connectedFlag && g_flightNetPeerSilenceTicks[playerIdx] > 0) {
						g_flightNetPeerSilenceTicks[playerIdx] = 0;
					}
				}
				continue;
			case NET_PACKET_CLOCK_LEAD:
				g_flightNetClockLeadAllowanceMs = packet[1];
				continue;
			case NET_PACKET_ACK:
				if (g_flightNetPendingAckCount != 0) {
					--g_flightNetPendingAckCount;
					if (g_flightNetPendingAckCount == 0) {
						g_flightNetNextClientInputSendTimestamp = 0;
						if (g_flightNetRecoveryUiActive) {
							g_flightNetRecoveryUiActive = 0;
							FlightAlert_RestoreBoxBackground();
							g_inputTimestamp = g_flightNetRecoverySavedInputTimestamp;
						}
						return;
					}
				}
				continue;
			case NET_PACKET_CLOCK_PROBE: {
				int sample;

				g_flightNetScratchPacket[0] = NET_PACKET_CLOCK_PROBE_REPLY;
				g_flightNetScratchPacket[1] = (uint32_t)packet[1];
				NetSession_SendPacket(senderDpid, g_flightNetScratchPacket, 8);
				sample = packet[2];
				if (!g_asyncFlag || g_activeFlightPlayerCount < g_flightNetSmallSessionPlayerThreshold) {
					sample >>= 1;
				}
				if (sample > g_flightNetClockLeadAllowanceMs) {
					int adjustment;

					adjustment = (sample - g_flightNetClockLeadAllowanceMs) >> 1;
					if (adjustment == 0) {
						adjustment = 1;
					}
					g_flightNetClockLeadAllowanceMs += adjustment;
				} else if (sample < g_flightNetClockLeadAllowanceMs) {
					int adjustment;

					adjustment = (g_flightNetClockLeadAllowanceMs - sample) >> 1;
					if (adjustment == 0) {
						adjustment = 1;
					}
					g_flightNetClockLeadAllowanceMs -= adjustment;
				}
				if (g_asyncFlag && g_flightNetClockLeadAllowanceMs < 130) {
					g_flightNetClockLeadAllowanceMs = 130;
				}
				continue;
			}
			case NET_PACKET_CLOCK_PROBE_REPLY:
				if (NetSession_GetLocalPlayerId() == 0 && g_flightNetClockProbeTimestamp == packet[1]) {
					int sample;

					sample = g_inputTimestamp + g_flightNetClockAdjustAccumTicks + (20 - packet[1]);
					if (sample < 472) {
						if (sample > g_flightNetClockLeadAllowanceMs) {
							int adjustment;

							adjustment = (sample - g_flightNetClockLeadAllowanceMs) >> 1;
							if (adjustment == 0) {
								adjustment = 1;
							}
							g_flightNetClockLeadAllowanceMs += adjustment;
						} else if (sample < g_flightNetClockLeadAllowanceMs) {
							int adjustment;

							adjustment = (g_flightNetClockLeadAllowanceMs - sample) >> 1;
							if (adjustment == 0) {
								adjustment = 1;
							}
							g_flightNetClockLeadAllowanceMs -= adjustment;
						}
					}
				}
				continue;
			case NET_PACKET_REMOTE_INPUT: {
				int playerIdx;

				currentTimestamp += (int)Time_GetFrameDelta();
				playerIdx = NetSession_FindPlayerSlotByDpid(senderDpid);
				if (g_players[playerIdx].connectedFlag) {
					const uint8_t* cursor;
					uint8_t code;
					int timestamp;
					InputFrame* inserted;

					if (g_flightNetPeerSilenceTicks[playerIdx] > 0) {
						g_flightNetPeerSilenceTicks[playerIdx] = 0;
					}
					FlightSync_DiscardPredictedInputFrames(playerIdx);
					cursor = (const uint8_t*)&packet[1];
					memset(&input, 0, sizeof(input));
					code = *cursor;
					if ((code & 0x7f) == 0x7f) {
						memcpy(&timestamp, cursor + 1, sizeof(timestamp));
						if ((code & 0x80) != 0) {
							input.key = cursor[5];
							cursor += 6;
						} else {
							cursor += 5;
						}
					} else {
						int lastCode;

						lastCode = g_flightNetLastInputDeltaCodeByPlayer[playerIdx];
						timestamp = code & 0x7f;
						if ((lastCode & 0x7f) > timestamp) {
							lastCode += 128;
						}
						timestamp |= lastCode & ~0x7f;
						if ((code & 0x80) != 0) {
							input.key = cursor[1];
							cursor += 2;
						} else {
							cursor += 1;
						}
					}
					g_flightNetLastInputDeltaCodeByPlayer[playerIdx] = timestamp;
					input.axisX = (int8_t)(cursor[0] & 0xfe);
					input.axisY = (int8_t)(cursor[1] & 0xfe);
					input.axisR = (int8_t)(cursor[2] & 0xfe);
					input.keyMods = (uint8_t)(cursor[1] & 1);
					input.keyMods <<= 1;
					input.keyMods |= (uint8_t)(cursor[0] & 1);
					input.key += (uint16_t)((cursor[2] & 1) << 8);
					inserted = FlightSync_InsertInputFrame(playerIdx, timestamp, &input);
					if (inserted != NULL) {
						inserted->applied = NetSession_GetLocalPlayerId() != 0;
						inserted->valid = 1;
					}
				} else {
					g_flightNetScratchPacket[0] = NET_PACKET_PLAYER_ABORT;
					g_flightNetScratchPacket[1] = (uint32_t)playerIdx;
					NetSession_SendPacket(senderDpid, g_flightNetScratchPacket, 8);
				}
				frameDelta = (int)Time_GetFrameDelta();
				remoteInputElapsed += frameDelta;
				currentTimestamp += frameDelta;
				continue;
			}
			case NET_PACKET_INPUT_BATCH: {
				int playerIdx;

				playerIdx = NetSession_FindPlayerSlotByDpid(senderDpid);
				if (g_players[playerIdx].connectedFlag) {
					const uint8_t* cursor;
					int frameCount;

					if (g_flightNetPeerSilenceTicks[playerIdx] > 0) {
						g_flightNetPeerSilenceTicks[playerIdx] = 0;
					}
					FlightSync_DiscardPredictedInputFrames(playerIdx);
					cursor = (const uint8_t*)&packet[1];
					for (frameCount = *cursor++; frameCount > 0; --frameCount) {
						uint8_t code;
						int timestamp;
						InputFrame* inserted;

						memset(&input, 0, sizeof(input));
						code = *cursor;
						if ((code & 0x7f) == 0x7f) {
							memcpy(&timestamp, cursor + 1, sizeof(timestamp));
							if ((code & 0x80) != 0) {
								input.key = cursor[5];
								cursor += 6;
							} else {
								cursor += 5;
							}
						} else {
							int lastCode;

							lastCode = g_flightNetLastInputDeltaCodeByPlayer[playerIdx];
							timestamp = code & 0x7f;
							if ((lastCode & 0x7f) > timestamp) {
								lastCode += 128;
							}
							timestamp |= lastCode & ~0x7f;
							if ((code & 0x80) != 0) {
								input.key = cursor[1];
								cursor += 2;
							} else {
								cursor += 1;
							}
						}
						g_flightNetLastInputDeltaCodeByPlayer[playerIdx] = timestamp;
						input.axisX = (int8_t)(cursor[0] & 0xfe);
						input.axisY = (int8_t)(cursor[1] & 0xfe);
						input.axisR = (int8_t)(cursor[2] & 0xfe);
						input.keyMods = (uint8_t)(cursor[1] & 1);
						input.keyMods <<= 1;
						input.keyMods |= (uint8_t)(cursor[0] & 1);
						input.key += (uint16_t)((cursor[2] & 1) << 8);
						cursor += 3;
						inserted = FlightSync_InsertInputFrame(playerIdx, timestamp, &input);
						if (inserted != NULL) {
							inserted->applied = NetSession_GetLocalPlayerId() != 0;
							inserted->valid = 1;
						}
					}
				} else {
					g_flightNetScratchPacket[0] = NET_PACKET_PLAYER_ABORT;
					g_flightNetScratchPacket[1] = (uint32_t)playerIdx;
					NetSession_SendPacket(senderDpid, g_flightNetScratchPacket, 8);
				}
				continue;
			}
			case NET_PACKET_WORLD_MESSAGE:
				currentTimestamp += (int)Time_GetFrameDelta();
				g_flightNetHostTimeoutElapsedMs = 0;
				++g_flightNetReceivedWorldMessageCount;
				FlightSync_ApplyWorldMessagePacket((uint8_t*)packet);
				if (NetSession_GetLocalPlayerId() != 0) {
					int playerIdx;

					for (playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
						if (playerIdx != g_localPlayer && g_players[playerIdx].connectedFlag &&
							g_flightNetPeerSilenceTicks[playerIdx] != -1) {
							g_flightNetPeerSilenceTicks[playerIdx] += dtMs;
							if (g_flightNetPeerSilenceTicks[playerIdx] > 7080) {
								FlightNet_BroadcastPlayerAbort(playerIdx);
								g_flightNetPeerSilenceTicks[playerIdx] = 0;
							}
						}
					}
				}
				if (g_flightMissionEndPending == 1) {
					if (g_flightNetRecoveryUiActive) {
						g_flightNetRecoveryUiActive = 0;
						FlightAlert_RestoreBoxBackground();
						g_inputTimestamp = g_flightNetRecoverySavedInputTimestamp;
					}
					return;
				}
				frameDelta = (int)Time_GetFrameDelta();
				worldFrameElapsed += frameDelta;
				currentTimestamp += frameDelta;
				++worldMessageCount;
				continue;
			case NET_PACKET_WORLD_CHECKSUM:
				if (g_players[NetSession_FindPlayerSlotByDpid(senderDpid)].connectedFlag) {
					FlightSync_HandleWorldChecksumPacket(senderDpid, packet);
				}
				continue;
			case NET_PACKET_SERVER_CHECKSUM:
				FlightSync_HandleServerChecksumPacket((const uint32_t*)packet);
				g_flightNetClockProbeTimestamp = g_inputTimestamp + g_flightNetClockAdjustAccumTicks;
				g_flightNetScratchPacket[0] = NET_PACKET_CLOCK_PROBE;
				g_flightNetScratchPacket[1] = (uint32_t)(g_inputTimestamp + g_flightNetClockAdjustAccumTicks);
				g_flightNetScratchPacket[2] = (uint32_t)g_flightNetClockLeadAllowanceMs;
				NetSession_SendPacket(NetSession_GetHostDplayId(), g_flightNetScratchPacket, 12);
				continue;
			case NET_PACKET_RESYNC_REQUEST:
			case NET_PACKET_RESYNC_APPLY:
			case NET_PACKET_RESYNC_CHUNK: {
				FlightInputFrameRecord resyncInput;
				int resyncSenderDpid;
				int resyncPacketSize;
				int countdown;
				int stateReceived;
				int* reply;
				char line[80];

				if (packet[1] != (int)g_flightNetWorldChecksumEpoch) {
					continue;
				}
				countdown = 0;
				if (packet[0] != NET_PACKET_RESYNC_REQUEST) {
					goto resync_done;
				}

				g_inputTimestamp += (int)Time_GetFrameDelta();
				FlightAlert_SaveBoxBackground();
				FlightAlert_DrawBox(1, g_strDiskIoMessages[22], NULL, 0x30u);
				Flight_ApplyWorldStateObjectPresenceMap((const uint8_t*)&packet[2]);
				g_flightNetScratchPacket[0] = NET_PACKET_RESYNC_CHECKSUMS;
				resyncPacketSize =
					4 * Flight_BuildWorldStateResyncSegmentChecksums((int*)&g_flightNetScratchPacket[1],
																	 Flight_GetDuplicateWorldStateBuffer(),
																	 Flight_GetSerializedWorldStateSize());
				NetSession_SendPacket(NetSession_GetHostDplayId(), g_flightNetScratchPacket,
									  resyncPacketSize + 4);

				while (!FlightInput_HasKeyReady() || FlightInput_GetNextKey() != 27) {
					stateReceived = 0;
					do {
						int savedInputTimestamp;
						int remaining;

						savedInputTimestamp = g_inputTimestamp;
						g_inputTimestamp += (int)Time_GetFrameDelta();
						g_flightNetHostTimeoutElapsedMs += g_inputTimestamp - savedInputTimestamp;
						g_inputTimestamp = savedInputTimestamp;
						if (g_flightNetHostTimeoutElapsedMs > 7080) {
							FlightAlert_RestoreBoxBackground();
							goto resync_done;
						}

						remaining = (7080 - g_flightNetHostTimeoutElapsedMs) / 118;
						if (remaining != countdown) {
							countdown = remaining;
							if (remaining >= 50) {
								if ((remaining & 1) != 0) {
									FlightAlert_DrawBox(3, g_strDiskIoMessages[30], NULL, 0x30u);
								} else {
									FlightAlert_DrawBox(3, g_strDiskIoMessages[26], NULL, 0x30u);
								}
							} else {
								sprintf(line, g_strDiskIoMessages[31], remaining / 2, 5 * (remaining & 1));
								FlightAlert_DrawBox(3, line, NULL, 0x30u);
							}
						}

						reply = NetSession_ReceiveGamePacket(&resyncSenderDpid, &resyncPacketSize);
						if (reply == NULL) {
							continue;
						}

						switch (reply[0]) {
							case NET_PACKET_RESYNC_NOTICE:
								g_flightNetResyncPlayerDplayId = reply[1];
								DebugPrintfChannel(
									0x20000,
									"HandleWorldPacket Received resync notification for playerid %d.\n",
									g_flightNetResyncPlayerDplayId);
								break;
							case NET_PACKET_STILL_LOADING:
								if (resyncSenderDpid == NetSession_GetHostDplayId()) {
									g_flightNetHostTimeoutElapsedMs = 0;
								} else {
									int playerIdx;

									playerIdx = NetSession_FindPlayerSlotByDpid(resyncSenderDpid);
									if (g_players[playerIdx].connectedFlag &&
										g_flightNetPeerSilenceTicks[playerIdx] > 0) {
										g_flightNetPeerSilenceTicks[playerIdx] = 0;
									}
								}
								break;
							case NET_PACKET_REMOTE_INPUT: {
								int playerIdx;

								playerIdx = NetSession_FindPlayerSlotByDpid(resyncSenderDpid);
								if (g_players[playerIdx].connectedFlag) {
									const uint8_t* cursor;
									uint8_t code;
									int timestamp;
									InputFrame* inserted;

									if (g_flightNetPeerSilenceTicks[playerIdx] > 0) {
										g_flightNetPeerSilenceTicks[playerIdx] = 0;
									}
									FlightSync_DiscardPredictedInputFrames(playerIdx);
									cursor = (const uint8_t*)&reply[1];
									memset(&resyncInput, 0, sizeof(resyncInput));
									code = *cursor;
									if ((code & 0x7f) == 0x7f) {
										memcpy(&timestamp, cursor + 1, sizeof(timestamp));
										if ((code & 0x80) != 0) {
											resyncInput.key = cursor[5];
											cursor += 6;
										} else {
											cursor += 5;
										}
									} else {
										int lastCode;

										lastCode = g_flightNetLastInputDeltaCodeByPlayer[playerIdx];
										timestamp = code & 0x7f;
										if ((lastCode & 0x7f) > timestamp) {
											lastCode += 128;
										}
										timestamp |= lastCode & ~0x7f;
										if ((code & 0x80) != 0) {
											resyncInput.key = cursor[1];
											cursor += 2;
										} else {
											cursor += 1;
										}
									}
									g_flightNetLastInputDeltaCodeByPlayer[playerIdx] = timestamp;
									resyncInput.axisX = (int8_t)(cursor[0] & 0xfe);
									resyncInput.axisY = (int8_t)(cursor[1] & 0xfe);
									resyncInput.axisR = (int8_t)(cursor[2] & 0xfe);
									resyncInput.keyMods = (uint8_t)(cursor[1] & 1);
									resyncInput.keyMods <<= 1;
									resyncInput.keyMods |= (uint8_t)(cursor[0] & 1);
									resyncInput.key += (uint16_t)((cursor[2] & 1) << 8);
									inserted =
										FlightSync_InsertInputFrame(playerIdx, timestamp, &resyncInput);
									if (inserted != NULL) {
										inserted->applied = NetSession_GetLocalPlayerId() != 0;
										inserted->valid = 1;
									}
								} else {
									g_flightNetScratchPacket[0] = NET_PACKET_PLAYER_ABORT;
									g_flightNetScratchPacket[1] = (uint32_t)playerIdx;
									NetSession_SendPacket(resyncSenderDpid, g_flightNetScratchPacket, 8);
								}
								break;
							}
							case NET_PACKET_INPUT_BATCH: {
								int playerIdx;

								playerIdx = NetSession_FindPlayerSlotByDpid(resyncSenderDpid);
								if (g_players[playerIdx].connectedFlag) {
									const uint8_t* cursor;
									int frameCount;

									if (g_flightNetPeerSilenceTicks[playerIdx] > 0) {
										g_flightNetPeerSilenceTicks[playerIdx] = 0;
									}
									FlightSync_DiscardPredictedInputFrames(playerIdx);
									cursor = (const uint8_t*)&reply[1];
									memset(&resyncInput, 0, sizeof(resyncInput));
									for (frameCount = *cursor++; frameCount > 0; --frameCount) {
										uint8_t code;
										int timestamp;
										InputFrame* inserted;

#ifdef XWA_MODERN
										/* The original clears the record only once and steps over two of
										   the three axis bytes. It reads every frame of a batch after
										   the first one wrong. */
										memset(&resyncInput, 0, sizeof(resyncInput));
#endif
										code = *cursor;
										if ((code & 0x7f) == 0x7f) {
											memcpy(&timestamp, cursor + 1, sizeof(timestamp));
											if ((code & 0x80) != 0) {
												resyncInput.key = cursor[5];
												cursor += 6;
											} else {
												cursor += 5;
											}
										} else {
											int lastCode;

											lastCode = g_flightNetLastInputDeltaCodeByPlayer[playerIdx];
											timestamp = code & 0x7f;
											if ((lastCode & 0x7f) > timestamp) {
												lastCode += 128;
											}
											timestamp |= lastCode & ~0x7f;
											if ((code & 0x80) != 0) {
												resyncInput.key = cursor[1];
												cursor += 2;
											} else {
												cursor += 1;
											}
										}
										g_flightNetLastInputDeltaCodeByPlayer[playerIdx] = timestamp;
										resyncInput.axisX = (int8_t)(cursor[0] & 0xfe);
										resyncInput.axisY = (int8_t)(cursor[1] & 0xfe);
										resyncInput.axisR = (int8_t)(cursor[2] & 0xfe);
										resyncInput.keyMods = (uint8_t)(cursor[1] & 1);
										resyncInput.keyMods <<= 1;
										resyncInput.keyMods |= (uint8_t)(cursor[0] & 1);
										resyncInput.key += (uint16_t)((cursor[2] & 1) << 8);
#ifdef XWA_MODERN
										cursor += 3;
#else
										cursor += 2;
#endif
										inserted =
											FlightSync_InsertInputFrame(playerIdx, timestamp, &resyncInput);
										if (inserted != NULL) {
											inserted->applied = NetSession_GetLocalPlayerId() != 0;
											inserted->valid = 1;
										}
									}
								} else {
									g_flightNetScratchPacket[0] = NET_PACKET_PLAYER_ABORT;
									g_flightNetScratchPacket[1] = (uint32_t)playerIdx;
									NetSession_SendPacket(resyncSenderDpid, g_flightNetScratchPacket, 8);
								}
								break;
							}
							case NET_PACKET_WORLD_MESSAGE:
								savedInputTimestamp = g_inputTimestamp;
								FlightSync_ApplyWorldMessagePacket((uint8_t*)reply);
								Time_GetFrameDelta();
								g_inputTimestamp = savedInputTimestamp;
								if (g_flightMissionEndPending) {
									goto resync_done;
								}
								break;
							case NET_PACKET_SESSION_ABORT:
								g_flightMissionEndPending = 1;
								g_flightNetHostAbortReceived = 1;
								g_players[g_localPlayer].connectedFlag = 0;
								goto resync_done;
							case NET_PACKET_RESYNC_REQUEST:
								FlightNet_BroadcastPlayerAbort(g_localPlayer);
								g_playerAbortFlags[g_localPlayer] = 1;
								g_flightMissionEndPending = 1;
								g_players[g_localPlayer].connectedFlag = 0;
								FlightNet_MarkPilotNetworkPlayerLeft(g_localPlayer);
								goto resync_done;
							case NET_PACKET_RESYNC_APPLY:
							case NET_PACKET_RESYNC_CHUNK:
								if (reply[1] == (int)g_flightNetWorldChecksumEpoch) {
									stateReceived = 1;
								}
								break;
							case NET_PACKET_PLAYER_ABORT: {
								int playerIdx;

								playerIdx = reply[1];
								if (playerIdx >= 0 && playerIdx < XWA_PLAYER_COUNT) {
									g_playerAbortFlags[playerIdx] = 1;
								}
								if (playerIdx == g_localPlayer) {
									g_playerAbortFlags[g_localPlayer] = 1;
									g_flightMissionEndPending = 1;
									g_players[g_localPlayer].connectedFlag = 0;
									FlightNet_MarkPilotNetworkPlayerLeft(g_localPlayer);
									goto resync_done;
								}
								break;
							}
							default:
								break;
						}
					} while (!stateReceived);

					if (reply[0] == NET_PACKET_RESYNC_APPLY) {
						if (g_playerAbortFlags[g_localPlayer]) {
							g_playerAbortFlags[g_localPlayer] = 1;
							g_flightMissionEndPending = 1;
							g_players[g_localPlayer].connectedFlag = 0;
							FlightNet_MarkPilotNetworkPlayerLeft(g_localPlayer);
						} else {
							Time_GetFrameDelta();
							FlightSync_ReplayResyncMessages((unsigned int)reply[2], reply[1]);
							g_flightNetScratchPacket[0] = NET_PACKET_ACK;
							NetSession_SendPacket(NetSession_GetHostDplayId(), g_flightNetScratchPacket, 4);
							g_inputTimestamp = reply[3];
							g_inputTimestamp = g_serverTickTime + g_flightNetClockLeadAllowanceMs;
							FlightAlert_RestoreBoxBackground();
						}
						goto resync_done;
					}

					{
						int chunkIndex;

						chunkIndex = reply[2];
						while (reply[3] != -1) {
							FlightSync_CopyWorldStateResyncChunk(&reply[5], reply[3], (uint32_t)reply[4]);
							reply = (int*)((uint8_t*)reply + 8 + reply[4]);
						}
						g_flightNetScratchPacket[0] = NET_PACKET_RESYNC_CHUNK_ACK;
						g_flightNetScratchPacket[1] = (uint32_t)chunkIndex;
					}
					NetSession_SendPacket(NetSession_GetHostDplayId(), g_flightNetScratchPacket, 8);
				}

				FlightNet_BroadcastPlayerAbort(g_localPlayer);
				g_playerAbortFlags[g_localPlayer] = 1;
				g_flightMissionEndPending = 1;
				g_players[g_localPlayer].connectedFlag = 0;
				FlightNet_MarkPilotNetworkPlayerLeft(g_localPlayer);

			resync_done:
				if (g_flightNetHostTimeoutElapsedMs > 7080 || !g_players[g_localPlayer].connectedFlag) {
					if (g_flightNetRecoveryUiActive) {
						g_flightNetRecoveryUiActive = 0;
						FlightAlert_RestoreBoxBackground();
						g_inputTimestamp = g_flightNetRecoverySavedInputTimestamp;
					}
					return;
				}
				continue;
			}
			case NET_PACKET_SESSION_ABORT:
				g_flightMissionEndPending = 1;
				g_flightNetHostAbortReceived = 1;
				g_players[g_localPlayer].connectedFlag = 0;
				if (g_flightNetRecoveryUiActive) {
					g_flightNetRecoveryUiActive = 0;
					FlightAlert_RestoreBoxBackground();
					g_inputTimestamp = g_flightNetRecoverySavedInputTimestamp;
				}
				return;
			case NET_PACKET_RESYNC_CHUNK_ACK:
				g_flightNetWorldStateAckReceivedFlag = 1;
				if ((unsigned int)packet[1] < 16u) {
					g_flightNetWorldStateChunkAcked[packet[1]] = 1;
				}
				continue;
			case NET_PACKET_RESYNC_CHECKSUMS:
				g_flightNetRemoteResyncChecksumsReceivedFlag = 1;
				memcpy(g_flightNetRemoteResyncChecksums, &packet[1],
					   sizeof(g_flightNetRemoteResyncChecksums));
				continue;
			case NET_PACKET_PLAYER_ABORT: {
				int playerIdx;

				playerIdx = packet[1];
				if (playerIdx >= 0 && playerIdx < XWA_PLAYER_COUNT) {
					g_playerAbortFlags[playerIdx] = 1;
				}
				if (playerIdx != g_localPlayer) {
					continue;
				}
				g_playerAbortFlags[g_localPlayer] = 1;
				g_flightMissionEndPending = 1;
				g_players[g_localPlayer].connectedFlag = 0;
				FlightNet_MarkPilotNetworkPlayerLeft(g_localPlayer);
				if (g_flightNetRecoveryUiActive) {
					g_flightNetRecoveryUiActive = 0;
					FlightAlert_RestoreBoxBackground();
					g_inputTimestamp = g_flightNetRecoverySavedInputTimestamp;
				}
				return;
			}
			case NET_PACKET_PLAYER_DISCONNECTED:
				if (packet[1] >= 0 && packet[1] < XWA_PLAYER_COUNT) {
					g_playerConnected[packet[1]] = 0;
				}
				continue;
			default:
				continue;
		}
	}

	if (g_flightNetRecoveryUiActive) {
		g_flightNetRecoveryUiActive = 0;
		FlightAlert_RestoreBoxBackground();
		g_inputTimestamp = g_flightNetRecoverySavedInputTimestamp;
		currentTimestamp = g_inputTimestamp;
	}
	currentTimestamp += (int)Time_GetFrameDelta();
	g_inputTimestamp = currentTimestamp;
	currentTimestamp -= startTimestamp;
	sprintf(line1, "RcvMsg:%-2d In2Svr:%-2d SvrSnd:%-2d SvrFrm:%-2d NumFrm:%-2d AllPIN:%-2d Misc:%-2d\n",
			receiveElapsed, remoteInputElapsed, serverSendElapsed, worldFrameElapsed, worldMessageCount,
			currentTimestamp,
			currentTimestamp - receiveElapsed - remoteInputElapsed - serverSendElapsed - worldFrameElapsed);
}

// FUNCTION: XWA 0x4EDC70
int FlightNet_SendWorldStateResyncApplyRequest(int directPlayId, int worldStateSize) {
	int retryCount;
	int stillLoadingElapsed;

	g_flightNetScratchPacket[1] = g_flightNetWorldChecksumEpoch;
	g_flightNetScratchPacket[0] = NET_PACKET_RESYNC_APPLY;
	g_flightNetScratchPacket[2] = (uint32_t)worldStateSize;
	g_flightNetScratchPacket[3] = (uint32_t)g_inputTimestamp;
	NetSession_SendPacket(directPlayId, g_flightNetScratchPacket, 16);
	Time_GetFrameDelta();

	retryCount = 10;
	stillLoadingElapsed = 0;
	do {
		int savedInputTimestamp;

		savedInputTimestamp = g_inputTimestamp;
		g_flightNetPendingAckCount = 1;
		while (g_flightNetPendingAckCount != 0 &&
			   (unsigned int)(g_inputTimestamp - savedInputTimestamp) < 236u) {
			if (FlightInput_HasKeyReady()) {
				uint16_t key;

				key = (uint16_t)FlightInput_GetNextKey();
				if (key == 27) {
					retryCount = 1;
					g_inputTimestamp = 236 + g_inputTimestamp;
					break;
				}
			}
			FlightNet_ProcessIncomingPackets();
			g_inputTimestamp = Time_GetFrameDelta() + g_inputTimestamp;
			if (g_flightNetWorldStateAckReceivedFlag) {
				g_flightNetWorldStateAckReceivedFlag = 0;
				g_inputTimestamp = savedInputTimestamp;
			}
		}

		stillLoadingElapsed += g_inputTimestamp - savedInputTimestamp;
		if (stillLoadingElapsed >= 236) {
			stillLoadingElapsed = 0;
			g_flightNetScratchPacket[0] = NET_PACKET_STILL_LOADING;
			NetSession_BroadcastPacketToPlayers(g_flightNetScratchPacket, 4);
		}
		if (!g_flightNetPendingAckCount) {
			break;
		}
		--retryCount;
	} while (retryCount != 0);

	if (g_flightNetPendingAckCount == 1) {
		int playerSlot;

		playerSlot = NetSession_FindPlayerSlotByDpid(directPlayId);
		g_flightNetScratchPacket[0] = NET_PACKET_PLAYER_ABORT;
		g_flightNetScratchPacket[1] = (uint32_t)playerSlot;
		NetSession_BroadcastPacketToPlayers(g_flightNetScratchPacket, 8);
		g_inputTimestamp = Time_GetFrameDelta() + g_inputTimestamp;
		g_flightNetPendingAckCount = 0;
		g_inputTimestamp = g_serverTickTime + g_flightNetClockLeadAllowanceMs;
	} else {
		g_inputTimestamp = Time_GetFrameDelta() + g_inputTimestamp;
		g_inputTimestamp = g_serverTickTime + g_flightNetClockLeadAllowanceMs;
	}

	g_flightNetScratchPacket[0] = NET_PACKET_RESYNC_NOTICE;
	g_flightNetScratchPacket[1] = 0;
	return NetSession_BroadcastPacketToPlayers(g_flightNetScratchPacket, 8);
}

// FUNCTION: XWA 0x4EDE30
int FlightNet_SendWorldStateResyncToPlayer(int directPlayId, uint8_t* worldState, int worldStateSize) {
	int segmentSize;
	int stillLoadingElapsed;
	int retryCount;
	char line1[256];
	int chunkSlot;
	int segmentIndex;
	int worldOffset;
	int alertToggle;
	unsigned int packetFreeBytes;
	int segmentCount;
	uint32_t* packetHeader;
	FlightNetWorldStateChunkRecord* record;
	int result;

	result = 1;
	alertToggle = 0;
	g_inputTimestamp = Time_GetFrameDelta() + g_inputTimestamp;
	stillLoadingElapsed = 0;
	FlightAlert_SaveBoxBackground();

	strcpy(line1, g_strDiskIoMessages[23]);
	{
		char* playerName;

		playerName = NetSession_GetPlayerName(NetSession_FindPlayerSlotByDpid(directPlayId));
		if (playerName != NULL) {
			strcat(line1, playerName);
		}
	}
	FlightAlert_DrawBox(1, line1, 0, 0x30u);

	g_flightNetScratchPacket[0] = NET_PACKET_RESYNC_NOTICE;
	g_flightNetScratchPacket[1] = (uint32_t)directPlayId;
	NetSession_BroadcastPacketToPlayers(g_flightNetScratchPacket, 8);

	g_flightNetScratchPacket[0] = NET_PACKET_RESYNC_REQUEST;
	g_flightNetScratchPacket[1] = g_flightNetWorldChecksumEpoch;
	NetSession_SendPacket(
		directPlayId, g_flightNetScratchPacket,
		Flight_BuildWorldStateObjectPresenceMap((uint8_t*)&g_flightNetScratchPacket[2], worldState) + 8);

	g_flightNetPendingAckCount = 1;
	retryCount = 10;
	do {
		int elapsedThisPass;

		g_flightNetRemoteResyncChecksumsReceivedFlag = 0;
		elapsedThisPass = 0;
		while (!g_flightNetRemoteResyncChecksumsReceivedFlag && elapsedThisPass < 236) {
			int savedInputTimestamp;
			int delta;

			if (FlightInput_HasKeyReady() && (uint16_t)FlightInput_GetNextKey() == 27) {
				elapsedThisPass = 236;
				retryCount = 1;
				break;
			}

			savedInputTimestamp = g_inputTimestamp;
			FlightNet_ProcessIncomingPackets();
			g_inputTimestamp = Time_GetFrameDelta() + g_inputTimestamp;
			delta = g_inputTimestamp;
			delta -= savedInputTimestamp;
			g_inputTimestamp = savedInputTimestamp;
			elapsedThisPass += delta;
		}

		stillLoadingElapsed += elapsedThisPass;
		if (stillLoadingElapsed >= 236) {
			stillLoadingElapsed = 0;
			g_flightNetScratchPacket[0] = NET_PACKET_STILL_LOADING;
			NetSession_SendPacket(directPlayId, g_flightNetScratchPacket, 4);
			NetSession_BroadcastPacketToPlayers(g_flightNetScratchPacket, 4);
			alertToggle = !alertToggle;
			if (alertToggle) {
				FlightAlert_DrawBox(3, g_strDiskIoMessages[29], NULL, 0x30u);
			} else {
				FlightAlert_DrawBox(3, g_strDiskIoMessages[26], NULL, 0x30u);
			}
		}
		if (!g_flightNetRemoteResyncChecksumsReceivedFlag) {
			--retryCount;
			if (retryCount == 0) {
				break;
			}
		}
	} while (!g_flightNetRemoteResyncChecksumsReceivedFlag);

	if (!g_flightNetRemoteResyncChecksumsReceivedFlag) {
		int abortSlot;

		abortSlot = NetSession_FindPlayerSlotByDpid(directPlayId);
		g_flightNetScratchPacket[0] = NET_PACKET_PLAYER_ABORT;
		g_flightNetScratchPacket[1] = (uint32_t)abortSlot;
		NetSession_BroadcastPacketToPlayers(g_flightNetScratchPacket, 8);
		FlightAlert_RestoreBoxBackground();
		Time_GetFrameDelta();
		g_flightNetPendingAckCount = 0;
		return 0;
	}

	segmentCount = Flight_BuildWorldStateResyncSegmentChecksums(g_flightNetLocalResyncChecksums, worldState,
																worldStateSize);
	memset(g_flightNetWorldStateChunkAcked, 0, sizeof(g_flightNetWorldStateChunkAcked));
	chunkSlot = 0;
	worldOffset = 0;
	segmentSize = Flight_ComputeWorldStateResyncSegmentSize(worldStateSize);
	packetHeader = (uint32_t*)&g_flightNetWorldStateChunkPackets[0];
	*packetHeader++ = NET_PACKET_RESYNC_CHUNK;
	*packetHeader++ = g_flightNetWorldChecksumEpoch;
	*packetHeader++ = (uint32_t)0;
	record = (FlightNetWorldStateChunkRecord*)packetHeader;
	packetFreeBytes = 492;

	segmentIndex = 0;
	for (; segmentIndex < segmentCount; ++segmentIndex) {
		if (g_flightNetLocalResyncChecksums[segmentIndex] == g_flightNetRemoteResyncChecksums[segmentIndex]) {
			worldOffset += segmentSize;
			continue;
		}

		{
			int remainingSegmentBytes;

			remainingSegmentBytes = segmentSize;
			if (segmentSize + worldOffset > worldStateSize) {
				remainingSegmentBytes = worldStateSize - worldOffset;
				if (remainingSegmentBytes < 0) {
					remainingSegmentBytes = 0;
				}
			}

			while (remainingSegmentBytes != 0) {
				int recordBytes;
				int dataBytes;

				recordBytes = remainingSegmentBytes + 8;
				if (recordBytes > (int)packetFreeBytes) {
					recordBytes = packetFreeBytes;
				}
				dataBytes = recordBytes - 8;
				record->worldOffset = worldOffset;
				record->dataSize = dataBytes;
				memcpy(record + 1, &worldState[worldOffset], (size_t)dataBytes);
				remainingSegmentBytes -= record->dataSize;
				worldOffset += record->dataSize;
				packetFreeBytes -= recordBytes;
				record = (FlightNetWorldStateChunkRecord*)((uint8_t*)record + recordBytes);

				if (packetFreeBytes < 32u) {
					record->worldOffset = -1;
					NetSession_SendPacket(directPlayId,
										  (uint32_t*)&g_flightNetWorldStateChunkPackets[chunkSlot],
										  508 - packetFreeBytes);
					++chunkSlot;
					if (chunkSlot == 16) {
						if (!FlightNet_WaitForWorldStateChunkAcks(directPlayId, chunkSlot)) {
							FlightAlert_RestoreBoxBackground();
							Time_GetFrameDelta();
							g_flightNetPendingAckCount = 0;
							return 0;
						}
						g_flightNetScratchPacket[0] = NET_PACKET_STILL_LOADING;
						NetSession_BroadcastPacketToPlayers(g_flightNetScratchPacket, 4);
						if ((alertToggle = !alertToggle) != 0) {
							FlightAlert_DrawBox(3, g_strDiskIoMessages[29], NULL, 0x30u);
						} else {
							FlightAlert_DrawBox(3, g_strDiskIoMessages[26], NULL, 0x30u);
						}
						chunkSlot = 0;
						memset(g_flightNetWorldStateChunkAcked, 0, sizeof(g_flightNetWorldStateChunkAcked));
					}

					g_flightNetWorldStateChunkPackets[chunkSlot].packetType = NET_PACKET_RESYNC_CHUNK;
					g_flightNetWorldStateChunkPackets[chunkSlot].baseChecksum = g_flightNetWorldChecksumEpoch;
					g_flightNetWorldStateChunkPackets[chunkSlot].chunkIndex = (uint32_t)chunkSlot;
					record =
						(FlightNetWorldStateChunkRecord*)g_flightNetWorldStateChunkPackets[chunkSlot].payload;
					packetFreeBytes = 492;
				}
			}
		}
	}

	if (packetFreeBytes < 496u) {
		record->worldOffset = -1;
		NetSession_SendPacket(directPlayId, (uint32_t*)&g_flightNetWorldStateChunkPackets[chunkSlot],
							  508 - packetFreeBytes);
		++chunkSlot;
		if (!FlightNet_WaitForWorldStateChunkAcks(directPlayId, chunkSlot)) {
			result = 0;
		}
	}

	FlightAlert_RestoreBoxBackground();
	Time_GetFrameDelta();
	g_flightNetPendingAckCount = 0;
	return result;
}

// FUNCTION: XWA 0x4EE330
int FlightNet_WaitForWorldStateChunkAcks(int directPlayId, int chunkCount) {
	int alertToggle;
	int stillLoadingElapsed;
	int lastAckCount;
	int retryCountdown;

	alertToggle = 0;
	stillLoadingElapsed = 0;
	lastAckCount = 0;
	retryCountdown = 20;

	do {
		int elapsedThisPass;
		int ackCount;

		elapsedThisPass = 0;
		while (elapsedThisPass < 236) {
			int savedInputTimestamp;

			if (FlightInput_HasKeyReady() && (uint16_t)FlightInput_GetNextKey() == 27) {
				ackCount = lastAckCount;
				elapsedThisPass = 236;
				retryCountdown = 1;
				break;
			}

			savedInputTimestamp = g_inputTimestamp;
			FlightNet_ProcessIncomingPackets();
			g_inputTimestamp += (int)Time_GetFrameDelta();
			elapsedThisPass += g_inputTimestamp - savedInputTimestamp;
			g_inputTimestamp = savedInputTimestamp;

			for (ackCount = 0; ackCount < chunkCount; ++ackCount) {
				if (!g_flightNetWorldStateChunkAcked[ackCount]) {
					break;
				}
			}
			if (ackCount == chunkCount) {
				break;
			}
		}

		if (ackCount == chunkCount) {
			break;
		}

		stillLoadingElapsed += elapsedThisPass;
		if (stillLoadingElapsed >= 236) {
			stillLoadingElapsed = 0;
			g_flightNetScratchPacket[0] = NET_PACKET_STILL_LOADING;
			NetSession_BroadcastPacketToPlayers(g_flightNetScratchPacket, 4);
			alertToggle = !alertToggle;
			if (alertToggle) {
				FlightAlert_DrawBox(3, g_strDiskIoMessages[29], NULL, 0x30u);
			} else {
				FlightAlert_DrawBox(3, g_strDiskIoMessages[28], NULL, 0x30u);
			}
		}

		if (ackCount == lastAckCount) {
			--retryCountdown;
		} else {
			retryCountdown = 20;
		}
		lastAckCount = ackCount;
	} while (retryCountdown != 0);

	if (retryCountdown == 0) {
		int playerSlot;

		playerSlot = NetSession_FindPlayerSlotByDpid(directPlayId);
		g_flightNetScratchPacket[0] = NET_PACKET_PLAYER_ABORT;
		g_flightNetScratchPacket[1] = (uint32_t)playerSlot;
		NetSession_BroadcastPacketToPlayers(g_flightNetScratchPacket, 8);
		return 0;
	}
	return 1;
}

// FUNCTION: XWA 0x4ED7F0
int FlightNet_SampleAndSendInput(void) {
	int playerIdx;
	int packetLen;
	int deltaCode;
	int framePayloadLen;
	int validFrame;
	char axisRByte;
	FILE* logFile;
	uint8_t* packetBytes;
	uint8_t* batchBytes;
	InputFrame* inserted;

	FlightInput_Read(-2);

#ifdef XWA_MODERN
	/* A record without a throttle command is all zeros there. */
	memset(&g_currentInputFrame, 0, sizeof(g_currentInputFrame));
#endif
	g_currentInputFrame.key = g_actionKey;
	g_currentInputFrame.axisX = (int8_t)((uint8_t)g_ctrlAxisX & 0xfeu);
	g_currentInputFrame.axisY = (int8_t)((uint8_t)g_ctrlAxisY & 0xfeu);
	g_currentInputFrame.axisR = (int8_t)((uint8_t)g_ctrlAxisR & 0xfeu);
	g_currentInputFrame.keyMods = (uint8_t)g_keyMods & 3u;
#ifdef XWA_MODERN
	/* The throttle is sampled once per recorded frame. The packet below
	   doesn't carry it. */
	XwaFlightControls_SampleThrottle(&g_currentInputFrame);
#endif
	validFrame = 1;
	g_flightNetScratchPacket[0] = (uint32_t)validFrame;
	g_inputTimestamp += (int)Time_GetFrameDelta();
	deltaCode = g_inputTimestamp - g_lastFrameTime;
	if (deltaCode >= 127 || deltaCode < 0 || g_lastFrameTime == 0) {
		deltaCode = 127;
	} else {
		deltaCode = g_inputTimestamp & 0x7f;
	}
	if (g_lastFrameTime - g_lastKeyframeTime > 236) {
		deltaCode = 127;
	}

	packetBytes = (uint8_t*)g_flightNetScratchPacket;
	if (deltaCode == 127) {
		g_lastKeyframeTime = g_inputTimestamp;
		packetBytes[4] = (uint8_t)deltaCode;
		memcpy(packetBytes + 5, &g_inputTimestamp, sizeof(g_inputTimestamp));
		packetLen = 9;
	} else {
		packetBytes[4] = (uint8_t)deltaCode;
		packetLen = 5;
	}

	if (g_currentInputFrame.key != 0) {
		packetBytes[4] = (uint8_t)(deltaCode | 0x80);
		packetBytes[packetLen] = (uint8_t)g_currentInputFrame.key;
		++packetLen;
	}
	g_lastFrameTime = g_inputTimestamp;

	packetBytes[packetLen] = (uint8_t)g_currentInputFrame.axisX;
	packetBytes[packetLen + 1] = (uint8_t)g_currentInputFrame.axisY;
	packetBytes[packetLen + 2] = (uint8_t)g_currentInputFrame.axisR;
	if ((g_currentInputFrame.keyMods & 1u) != 0) {
		packetBytes[packetLen] |= 1u;
	}
	if ((g_currentInputFrame.keyMods & 2u) != 0) {
		packetBytes[packetLen + 1] |= 1u;
	}
	axisRByte = packetBytes[packetLen + 2];
	axisRByte = (uint8_t)(axisRByte | (uint8_t)(g_currentInputFrame.key > 0xffu));
	packetLen += 3;
	packetBytes[packetLen - 1] = axisRByte;

	if (g_flightPlayerCount > validFrame) {
		if (g_inputLogEnabled == validFrame) {
			logFile = g_inputLogFile;
			if (logFile != NULL ||
				(logFile = fopen("inputlog.txt", "w"), g_inputLogFile = logFile, logFile != NULL)) {
				fprintf(logFile, "%8x %4x %2x %2x %2x\n", g_flightNetScratchPacket[1],
						g_currentInputFrame.key, (uint8_t)g_currentInputFrame.axisX,
						(uint8_t)g_currentInputFrame.axisY, g_currentInputFrame.keyMods);
				fflush(g_inputLogFile);
			}
		}
		if (!g_asyncFlag) {
			for (playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
				if (g_players[playerIdx].connectedFlag &&
					(g_playerConnected[playerIdx] != 0 || playerIdx == g_localPlayer)) {
					NetSession_SendPacket(g_players[playerIdx].network.directPlayId, g_flightNetScratchPacket,
										  packetLen);
				}
			}
		} else {
			batchBytes = (uint8_t*)g_flightNetInputDeltaBatchPacket;
			++batchBytes[4];
			g_flightNetInputDeltaBatchPacket[0] = NET_PACKET_INPUT_BATCH;
			framePayloadLen = packetLen - 4;
			memcpy(batchBytes + g_flightNetInputDeltaBatchLen, packetBytes + 4, (size_t)framePayloadLen);
			packetLen += g_flightNetInputDeltaBatchLen - 4;
			g_flightNetInputDeltaBatchLen = packetLen;
			if ((uint32_t)(g_inputTimestamp - g_flightNetLastInputBatchSendTime) >
				(uint32_t)g_flightNetInputBatchIntervalTicks) {
				g_flightNetLastInputBatchSendTime = g_inputTimestamp;
				NetSession_SendPacket(NetSession_GetHostDplayId(), g_flightNetInputDeltaBatchPacket,
									  packetLen);
				if (g_activeFlightPlayerCount < g_flightNetSmallSessionPlayerThreshold) {
					for (playerIdx = 0; playerIdx < XWA_PLAYER_COUNT; ++playerIdx) {
						int destPlayerId;

						if (g_players[playerIdx].connectedFlag && playerIdx != g_localPlayer) {
							destPlayerId = g_players[playerIdx].network.directPlayId;
							if (destPlayerId != NetSession_GetHostDplayId() &&
								g_playerConnected[playerIdx] != 0) {
								NetSession_SendPacket(destPlayerId, g_flightNetInputDeltaBatchPacket,
													  g_flightNetInputDeltaBatchLen);
							}
						}
					}
				}
				g_flightNetInputDeltaBatchLen = 5;
				g_flightNetInputDeltaBatchPacket[0] = NET_PACKET_INPUT_BATCH;
				batchBytes[4] = 0;
			}
		}
	}

	inserted = FlightSync_InsertInputFrame(g_localPlayer, g_inputTimestamp, &g_currentInputFrame);
	if (inserted != NULL) {
		inserted->applied = 0;
		inserted->valid = validFrame;
	}

	return Flight_PumpWindowMessages();
}
