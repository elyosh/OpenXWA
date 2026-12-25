#include "xwa_runtime/runtime/flight_dialogs.h"

#include "xwa/audio/fsfx.h"
#include "xwa/audio/music.h"
#include "xwa/audio/sound.h"
#include "xwa/config/game_config.h"
#include "xwa/flight/film.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/flight_display.h"
#include "xwa/flight/hud/hud.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/net_session.h"
#include "xwa/flight/player/player.h"
#include "xwa/flight/user.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/render/renderer.h"
#include "xwa/util/time.h"
#include "xwa_runtime/runtime/flight_modal.h"

static GameConfig s_flightOptionsOldConfig;
static unsigned int s_flightOptionsPlayerIdx;
static int s_flightOptionsPending;

static GameConfig s_hangarOptionsOldConfig;
static int s_hangarOptionsPending;

static XwaFlightFilmSave s_filmSavePending;

int XwaFlightDialogs_RunFlightOptions(unsigned int playerIdx) {
	int exitToFrontend;

	if (!s_flightOptionsPending) {
		if (g_flightPlayerCount != 1) {
			return 0;
		}
		if (g_filmPlaybackMode || g_filmRecording) {
			g_actionKey = KEY_NONE;
			if (g_filmPlaybackMode != 2 && g_filmRecording) {
				msg_emitInFlightMessage(MSG_FILM_NO_OPTIONS, (int)playerIdx);
				fsfx_PlaySound(63, 0xffffu, playerIdx);
			}
			return 0;
		}

		g_inputTimestamp += Time_GetFrameDelta();
		Sound_StopAllInstances();
		s_flightOptionsOldConfig = g_gameConfig;
		s_flightOptionsPlayerIdx = playerIdx;
		s_flightOptionsPending = 1;
		g_actionKey = KEY_NONE;
	}

	exitToFrontend = FlightDisplay_RunRestrictedOptionsModal();
	if (XwaFlightModal_IsActive()) {
		g_actionKey = KEY_NONE;
		return 1;
	}

	s_flightOptionsPending = 0;
	Flight_ApplyConfigToRuntime(&s_flightOptionsOldConfig, &g_gameConfig);
	Time_GetFrameDelta();
	if (!exitToFrontend) {
		msg_emitInFlightMessage(MSG_MISSION_RESUMED, (int)s_flightOptionsPlayerIdx);
	}
	g_actionKey = KEY_NONE;
	sub_4D4640();

	if (exitToFrontend) {
		g_flightReturnToFrontendRequested = 1;
		Player_EndFlightParticipation((int)s_flightOptionsPlayerIdx);
		if (s_flightOptionsPlayerIdx != (unsigned int)g_localPlayer) {
			msg_addMessagePtr(0, NetSession_GetPlayerName((int)s_flightOptionsPlayerIdx));
			msg_emitInFlightMessage(MSG_PLAYER_QUIT, g_localPlayer);
		}
		if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_QUICK_START &&
			g_pilotData.numHumanPlayersLastMission == 1) {
			int playerIff = (uint16_t)g_players[s_flightOptionsPlayerIdx].playerIff;
			if (g_missionFlightRuntimeState.teamGoalStatus[playerIff][TEAM_GOAL_PRIMARY] != 1) {
				g_missionFlightRuntimeState.teamScores[TEAM_SCORE_BONUS_TENTHS][playerIff] -= 2000;
			}
		}
	} else if (!g_useHardware3D) {
		Hud_RedrawSoftwareHudFrame();
	}

	return 0;
}

int XwaFlightDialogs_ContinueFlightOptions(void) {
	if (!s_flightOptionsPending) {
		return 0;
	}

	(void)XwaFlightDialogs_RunFlightOptions(s_flightOptionsPlayerIdx);
	return 1;
}

int XwaFlightDialogs_IsFlightOptionsPending(void) { return s_flightOptionsPending; }

int XwaFlightDialogs_RunHangarOptions(void) {
	int exitToFrontend;

	if (!s_hangarOptionsPending) {
		g_inputTimestamp += Time_GetFrameDelta();
		Sound_StopAllInstances();
		Music_PauseIfInitialized();
		s_hangarOptionsOldConfig = g_gameConfig;
		s_hangarOptionsPending = 1;
	}

	exitToFrontend = FlightDisplay_RunRestrictedOptionsModal();
	if (XwaFlightModal_IsActive()) {
		return 1;
	}

	s_hangarOptionsPending = 0;
	Flight_ApplyConfigToRuntime(&s_hangarOptionsOldConfig, &g_gameConfig);
	Music_ResumeIfInitialized();
	Time_GetFrameDelta();
	sub_4D4640();
	if (exitToFrontend) {
		g_flightReturnToFrontendRequested = 1;
		g_flightExitRequest = 1;
		Player_EndFlightParticipation(g_localPlayer);
		if (g_missionHeader.body.missionType == XWA_MISSION_TYPE_QUICK_START &&
			g_pilotData.numHumanPlayersLastMission == 1) {
			int playerIff = (uint16_t)g_players[g_localPlayer].playerIff;
			if (g_missionFlightRuntimeState.teamGoalStatus[playerIff][TEAM_GOAL_PRIMARY] != 1) {
				g_missionFlightRuntimeState.teamScores[TEAM_SCORE_BONUS_TENTHS][playerIff] -= 2000;
			}
		}
	}
	if (!g_useHardware3D) {
		Hud_RedrawSoftwareHudFrame();
	}
	if (g_filmRecording == 2) {
		Film_WriteBytesBuffered(&g_flightCollisionsEnabled, 4);
		if (g_pilotData.missionDirectoryId != 3) {
			Film_WriteBytesBuffered(
				&g_missionFlightGroups[g_players[g_localPlayer].boundFlightGroupIdx].fg.status1, 1);
			Film_WriteBytesBuffered(
				&g_missionFlightGroups[g_players[g_localPlayer].boundFlightGroupIdx].fg.status1, 1);
		}
		Film_WriteBytesBuffered(&g_debrisDensityLevel, 4);
	}
	return 0;
}

int XwaFlightDialogs_ContinueHangarOptions(void) {
	if (!s_hangarOptionsPending) {
		return 0;
	}

	(void)XwaFlightDialogs_RunHangarOptions();
	return 1;
}

int XwaFlightDialogs_IsHangarOptionsPending(void) { return s_hangarOptionsPending; }

int XwaFlightDialogs_ContinueFilmSave(void) {
	if (s_filmSavePending == XWA_FLIGHT_FILM_SAVE_NONE) {
		return 0;
	}

	FlightFilm_SaveTempRecordingWithPrompt();
	if (XwaFlightModal_IsActive()) {
		return 1;
	}

	Music_ResumeIfInitialized();
	Time_GetFrameDelta();
	if (s_filmSavePending == XWA_FLIGHT_FILM_SAVE_STOP_KEY) {
		g_actionKey = KEY_NONE;
		sub_4D4640();
	}
	s_filmSavePending = XWA_FLIGHT_FILM_SAVE_NONE;
	return 1;
}

int XwaFlightDialogs_IsFilmSavePending(void) { return s_filmSavePending != XWA_FLIGHT_FILM_SAVE_NONE; }

void XwaFlightDialogs_BeginFilmSave(XwaFlightFilmSave save) {
	s_filmSavePending = save;
	(void)XwaFlightDialogs_ContinueFilmSave();
}
