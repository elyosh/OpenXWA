#include "xwa_runtime/frontend/modal_dialogs.h"

#include "xwa/config/game_config.h"
#include "xwa/frontend/frontend_button.h"
#include "xwa/frontend/frontend_cursor.h"
#include "xwa/frontend/frontend_dialog.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_draw.h"
#include "xwa/frontend/frontend_image.h"
#include "xwa/frontend/frontend_sound.h"
#include "xwa/frontend/frontend_text.h"
#include "xwa/frontend/mission_setup.h"

#include "xwa_runtime/frontend/modal_screen.h"

#include <stdio.h>
#include <string.h>

static int s_pilotNameActive;
static int s_pilotNameResultReady;
static int s_pilotNameOverlayTextWasEnabled;
static int s_confirmActive;
static int s_confirmResultReady;
static int s_confirmCursorWasVisible;
static int s_confirmOverlayTextWasEnabled;
static XwaConfirmClick s_confirmClick;
static int s_editActive;
static int s_editSavedGlyphGradientBg;
static int s_editOverlayTextWasEnabled;
static char* s_editText;
static unsigned int s_editTextMaxChars;
static int s_deathStarActive;
static int s_deathStarCursorWasVisible;
static int s_deathStarOverlayTextWasEnabled;

static void FinishPilotName(void) { s_pilotNameResultReady = 1; }

static void FinishConfirm(void) {
	if (!s_confirmActive) {
		return;
	}

	FrontendCursor_SetPos(g_frontDialogSavedMouseX, g_frontDialogSavedMouseY);
	FrontendText_ResetGlyphScratch();
	if (!s_confirmCursorWasVisible) {
		FrontendCursor_Hide();
	}
	if (s_confirmOverlayTextWasEnabled) {
		FrontendButton_EnableOverlayText();
	}
	FrontendText_PopGlyphGradientBg();
	s_confirmActive = 0;
	s_confirmResultReady = 1;
}

int XwaModalDialog_BeginConfirm(const char* line1, const char* line2, const char* line3,
								const char* okayLabel, const char* cancelLabel) {
	FrontendRect rc;

	if (s_confirmActive) {
		return 0;
	}

	/* A new prompt drops a result that nobody took, which happens when a caller
	   stops repeating its blocking call before the dialog ends. */
	s_confirmResultReady = 0;
	g_dialogResult = 0;
	s_confirmClick = XWA_CONFIRM_CLICK_NONE;
	FrontendText_PushGlyphGradientBg(FrontendDisplay_PackRGB(0x10, 0x10, 0x40));
	s_confirmOverlayTextWasEnabled = FrontendButton_IsOverlayTextEnabled();
	s_confirmCursorWasVisible = FrontendCursor_IsVisible();
	FrontendButton_DisableOverlayText();
	FrontendCursor_Show();
	if (g_gameConfig.sfxDatapadEnabled) {
		FrontendSound_PlayUISound("warningsound", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
	}

	FrontendDraw_RectAssign(&rc, 0, 0, 640, 480);
	FrontendCursor_GetPos(&g_frontDialogSavedMouseX, &g_frontDialogSavedMouseY);
	if (line1) {
		strcpy(g_frontDialogText0, line1);
	} else {
		g_frontDialogText0[0] = '\0';
	}
	if (line2) {
		strcpy(g_frontDialogText1, line2);
	} else {
		g_frontDialogText1[0] = '\0';
	}
	if (line3) {
		strcpy(g_frontDialogText2OrEdit, line3);
	} else {
		g_frontDialogText2OrEdit[0] = '\0';
	}
	if (okayLabel) {
		strcpy(g_frontDialogOkayLabel, okayLabel);
	} else {
		g_frontDialogOkayLabel[0] = '\0';
	}
	if (cancelLabel) {
		strcpy(g_frontDialogCancelLabel, cancelLabel);
	} else {
		g_frontDialogCancelLabel[0] = '\0';
	}

	if (!XwaModalScreen_Begin(FrontendDialog_ConfirmUpdateCallback, &rc, FinishConfirm)) {
		if (!s_confirmCursorWasVisible) {
			FrontendCursor_Hide();
		}
		if (s_confirmOverlayTextWasEnabled) {
			FrontendButton_EnableOverlayText();
		}
		FrontendText_PopGlyphGradientBg();
		return 0;
	}

	s_confirmActive = 1;
	return 1;
}

int XwaModalDialog_TakeConfirmResult(int* result) {
	if (!s_confirmResultReady) {
		return 0;
	}

	s_confirmResultReady = 0;
	if (result) {
		*result = g_dialogResult;
	}
	return 1;
}

int XwaModalDialog_ConfirmClick(XwaConfirmClick id, int clicked, int* answered, const char* line1,
								const char* line2, const char* line3, const char* okayLabel,
								const char* cancelLabel) {
	int result;

	if (answered) {
		*answered = 0;
	}
	if (clicked) {
		if (XwaModalDialog_BeginConfirm(line1, line2, line3, okayLabel, cancelLabel)) {
			s_confirmClick = id;
		}
		return 0;
	}
	if (!XwaModalDialog_ConfirmClickPending(id) || !XwaModalDialog_TakeConfirmResult(&result)) {
		return 0;
	}

	s_confirmClick = XWA_CONFIRM_CLICK_NONE;
	if (answered) {
		*answered = 1;
	}
	return result;
}

int XwaModalDialog_ConfirmClickPending(XwaConfirmClick id) {
	return id != XWA_CONFIRM_CLICK_NONE && s_confirmClick == id;
}

int FrontendDialog_ShowConfirmDialog(const char* line1, const char* line2, const char* line3,
									 const char* okayLabel, const char* cancelLabel) {
	int result;

	if (XwaModalDialog_TakeConfirmResult(&result)) {
		return result;
	}
	XwaModalDialog_BeginConfirm(line1, line2, line3, okayLabel, cancelLabel);
	return 0;
}

int FrontendDialog_PromptForPilotName(char* outName) {
	FrontendRect rect;

	if (!s_pilotNameActive) {
		FrontendText_PushGlyphGradientBg(FrontendDisplay_PackRGB(0x10, 0x10, 0x20));
		s_pilotNameOverlayTextWasEnabled = FrontendButton_IsOverlayTextEnabled();
		FrontendButton_DisableOverlayText();
		FrontendDraw_RectAssign(&rect, 0, 0, 640, 480);
		FrontendCursor_GetPos(&g_frontDialogSavedMouseX, &g_frontDialogSavedMouseY);
		memset(g_frontDialogText0, 0, sizeof(g_frontDialogText0));
		s_pilotNameResultReady = 0;
		if (!XwaModalScreen_Begin(FrontendDialog_CreatePilotNameCallback, &rect, FinishPilotName)) {
			if (s_pilotNameOverlayTextWasEnabled) {
				FrontendButton_EnableOverlayText();
			}
			FrontendText_PopGlyphGradientBg();
			if (outName != NULL) {
				outName[0] = '\0';
			}
			return 0;
		}

		s_pilotNameActive = 1;
	}

	if (!s_pilotNameResultReady) {
		if (outName != NULL) {
			outName[0] = '\0';
		}
		return 0;
	}
	s_pilotNameResultReady = 0;

	FrontendText_ResetGlyphScratch();
	if (s_pilotNameOverlayTextWasEnabled) {
		FrontendButton_EnableOverlayText();
	}

	if (outName != NULL) {
		memcpy(outName, g_frontDialogText0, 12);
		outName[12] = '\0';
	}
	FrontendText_PopGlyphGradientBg();
	s_pilotNameActive = 0;
	return 1;
}

int FrontendDialog_EditText(char* text, unsigned int maxChars, const char* promptText) {
	XwaModalScreenStatus modalStatus;
	FrontendRect rect;

	if (s_editActive) {
		modalStatus = XwaModalScreen_GetStatus();
		if (modalStatus != XWA_MODAL_SCREEN_INACTIVE && modalStatus != XWA_MODAL_SCREEN_DONE) {
			return 0;
		}

		FrontendText_ResetGlyphScratch();
		if (s_editOverlayTextWasEnabled) {
			FrontendButton_EnableOverlayText();
		}
		memcpy(s_editText, g_frontDialogText0, s_editTextMaxChars);
		s_editText[s_editTextMaxChars] = '\0';
		FrontendText_SetGlyphGradientBg(s_editSavedGlyphGradientBg);
		s_editActive = 0;
		return 1;
	}

	s_editSavedGlyphGradientBg = FrontendText_GetGlyphGradientBg();
	FrontendText_SetGlyphGradientBg(FrontendDisplay_PackRGB(0x10, 0x10, 0x20));
	s_editOverlayTextWasEnabled = FrontendButton_IsOverlayTextEnabled();
	FrontendButton_DisableOverlayText();
	FrontendDraw_RectAssign(&rect, 0, 0, 640, 480);
	FrontendCursor_GetPos(&g_frontDialogSavedMouseX, &g_frontDialogSavedMouseY);
	memset(g_frontDialogText0, 0, sizeof(g_frontDialogText0));
	strcpy(g_frontDialogText0, text);
	g_frontDialogEditMaxChars = (int)maxChars;
	if (promptText) {
		strcpy(g_frontDialogText1, promptText);
	} else {
		memset(g_frontDialogText1, 0, sizeof(g_frontDialogText1));
	}

	s_editText = text;
	s_editTextMaxChars = maxChars;
	if (!XwaModalScreen_Begin(FrontendDialog_EditTextCallback, &rect, NULL)) {
		if (s_editOverlayTextWasEnabled) {
			FrontendButton_EnableOverlayText();
		}
		FrontendText_SetGlyphGradientBg(s_editSavedGlyphGradientBg);
		return 0;
	}

	s_editActive = 1;
	return 0;
}

int FrontendDialog_ShowDeathStarTourOutcome(void) {
	FrontendRect screenRect;
	XwaModalScreenStatus modalStatus;

	if (s_deathStarActive) {
		modalStatus = XwaModalScreen_GetStatus();
		if (modalStatus != XWA_MODAL_SCREEN_INACTIVE && modalStatus != XWA_MODAL_SCREEN_DONE) {
			return -1;
		}

		FrontImage_FreeResourceByName("deathback");
		FrontendText_ResetGlyphScratch();
		if (!s_deathStarCursorWasVisible) {
			FrontendCursor_Hide();
		}
		if (s_deathStarOverlayTextWasEnabled) {
			FrontendButton_EnableOverlayText();
		}
		FrontendText_PopGlyphGradientBg();
		s_deathStarActive = 0;
		return g_dialogResult;
	}

	FrontendText_PushGlyphGradientBg(FrontendDisplay_PackRGB(0x40, 0x40, 0x40));
	s_deathStarOverlayTextWasEnabled = FrontendButton_IsOverlayTextEnabled();
	s_deathStarCursorWasVisible = FrontendCursor_IsVisible();
	FrontendButton_DisableOverlayText();
	FrontendCursor_Show();
	FrontendDraw_RectAssign(&screenRect, 0, 0, 640, 480);
	FrontendCursor_GetPos(&g_frontDialogSavedMouseX, &g_frontDialogSavedMouseY);

	sprintf(g_frontDialogText0, "frontres\\tour\\deathstar%d.bmp", g_selectedMissionListIndex - 48);
	FrontImage_RegisterResourceDefault(g_frontDialogText0, "deathback");
	if (!XwaModalScreen_Begin(FrontendDialog_DeathStarTourOutcomeCallback, &screenRect, NULL)) {
		FrontImage_FreeResourceByName("deathback");
		FrontendText_ResetGlyphScratch();
		if (!s_deathStarCursorWasVisible) {
			FrontendCursor_Hide();
		}
		if (s_deathStarOverlayTextWasEnabled) {
			FrontendButton_EnableOverlayText();
		}
		FrontendText_PopGlyphGradientBg();
		return 0;
	}

	s_deathStarActive = 1;
	return -1;
}
