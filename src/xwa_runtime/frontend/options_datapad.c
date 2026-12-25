#include "xwa_runtime/frontend/options_datapad.h"

#include "xwa/audio/cd_audio.h"
#include "xwa/config/game_config.h"
#include "xwa/frontend/concourse.h"
#include "xwa/frontend/cutscene.h"
#include "xwa/frontend/frontend_color.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_draw.h"
#include "xwa/frontend/frontend_input.h"
#include "xwa/frontend/frontend_string.h"
#include "xwa/frontend/frontend_text.h"
#include "xwa/movie/movie.h"

#include "xwa_runtime/config/modern_pilot_profiles_screen.h"
#include "xwa_runtime/frontend/modal_screen.h"
#include "xwa_runtime/runtime/port.h"

#include <stdio.h>
#include <string.h>

enum {
	VERSION_TEXT_X = 35,
	VERSION_TEXT_Y = 420,
	/* The datapad clips its text at x = 605. */
	VERSION_TEXT_MAX_WIDTH = 565,
};

/* The datapad asked the host for the OpenXWA Options window. */
static int s_optionsWindowRequested;
static int s_cutsceneRow;
static int s_cutsceneIndex;
static int s_escapeOptionsOpen;

void XwaOptionsDatapad_DrawVersionLine(void) {
	const char* modName = XwaPort_ModName();
	char text[384];
	size_t nameStart;
	size_t length;

	length =
		(size_t)snprintf(text, sizeof text, "OpenXWA " OPENXWA_VERSION "%s%s",
						 XwaPort_UpdateAvailable() ? " - update available" : "", modName[0] ? " - " : "");
	if (length >= sizeof text - sizeof "...") {
		length = sizeof text - sizeof "..." - 1;
	}
	nameStart = length;
	/* The text functions read the bytes 1 to 7 as color codes, so control
	   characters are left out. */
	for (; *modName && length < sizeof text - sizeof "..."; ++modName) {
		if ((unsigned char)*modName >= 0x20) {
			text[length++] = *modName;
		}
	}
	text[length] = '\0';
	while (length > nameStart && FrontendText_MeasureWidth(text, 10) > VERSION_TEXT_MAX_WIDTH) {
		--length;
		memcpy(text + length, "...", sizeof "...");
	}
	FrontendText_Draw(10, text, VERSION_TEXT_X, VERSION_TEXT_Y, g_colorPaleBlue);
}

void XwaOptionsDatapad_OpenOptionsWindow(void) {
	g_pendingMenuScreen = XWA_OPTIONS_WINDOW_SCREEN;
	s_optionsWindowRequested = 0;
}

void XwaOptionsDatapad_UpdateOptionsWindow(void) {
	const int rowCount = g_configRestrictedOptionsModalActive ? 7 : 10;
	const int y = 215 - ((25 * rowCount) >> 1);
	const char* text;
	unsigned int titleWidth;
	FrontendRect rect;

	if (!s_optionsWindowRequested) {
		s_optionsWindowRequested = 1;
		XwaPort_RequestOptionsWindow();
	} else if (!XwaPort_OptionsWindowOpen()) {
		s_optionsWindowRequested = 0;
		g_pendingMenuScreen = 0;
		g_menuCursorRow = 0;
		return;
	}
	FrontendDraw_RectAssign(&rect, 0, y, 639, y + 15);
	text = FrontendString_Get(STR_CONFIG_MAIN_MENU);
	FrontendText_DrawCentered(20, text, &rect, g_colorLightBlue);
	titleWidth = FrontendText_MeasureWidth(text, 20);
	FrontendDraw_Line(g_configMenuCenterX - (int)(titleWidth >> 1), y + 17,
					  g_configMenuCenterX - (int)(titleWidth >> 1) + (int)titleWidth, y + 17,
					  g_colorLightBlue);
}

/* Starts the next movie of the row. Returns 0 when there is none. */
static int PlayNextMovie(void) {
	static const char* const introMovies[] = { "logofinal", "tgintro", "intro_final" };

	if (s_cutsceneRow == 1) {
		while (!g_movieSkipRequested &&
			   s_cutsceneIndex < (int)(sizeof(introMovies) / sizeof(introMovies[0]))) {
			if (Movie_Play(introMovies[s_cutsceneIndex++], 0)) {
				return 1;
			}
		}
		return 0;
	}

	if (s_cutsceneIndex == 0) {
		s_cutsceneIndex = 1;
		return Movie_Play(g_cutsceneTable[s_cutsceneRow - 2].movieName, 0) != 0;
	}
	return 0;
}

int XwaOptionsDatapad_PlayCutscene(int row) {
	s_cutsceneRow = row;
	s_cutsceneIndex = 0;
	if (row == 1) {
		g_movieSkipRequested = 0;
	}
	return XwaOptionsDatapad_ContinueCutscene();
}

int XwaOptionsDatapad_ContinueCutscene(void) {
	if (s_cutsceneRow == 0) {
		return 0;
	}
	if (PlayNextMovie()) {
		return 1;
	}

	s_cutsceneRow = 0;
	FrontendDisplay_ResetScreenClipRect();
	Config_DrawBackgroundToScreens();
	CDAudio_RequestResumePlayback();
	return 0;
}

int XwaOptionsDatapad_UpdateEscape(void) {
	FrontendRect rect;
	XwaModalScreenStatus status;
	int pilotChanged;

	if (s_escapeOptionsOpen) {
		status = XwaModalScreen_GetStatus();
		if (status != XWA_MODAL_SCREEN_INACTIVE && status != XWA_MODAL_SCREEN_DONE) {
			return 0;
		}

		s_escapeOptionsOpen = 0;
		pilotChanged = XwaModernPilotProfilesScreen_TakeActiveChanged();
		if (g_configDatapadQuitConfirmed) {
			return 1;
		}
		if (pilotChanged) {
			FrontendScreen_SetCallbacks(Concourse_Update, Concourse_Exit);
		}
		return 0;
	}

	if (Keyboard_BufferContains(27)) {
		Keyboard_FlushCharBuffer();
		FrontendDraw_RectAssign(&rect, 0, 0, 639, 479);
		g_configDatapadQuitConfirmed = 0;
		s_escapeOptionsOpen = XwaModalScreen_Begin(Config_OptionsDatapadUpdate, &rect, NULL);
	}
	return 0;
}
