// FLAGS: XWA /O2 /G6

#include "xwa/frontend/frontend_dialog.h"
#ifdef XWA_MODERN
#include "xwa_runtime/frontend/concourse_layout.h"
#include "xwa_runtime/input/vr_keyboard.h"
#endif

#include "xwa/assets/ui_string.h"
#include "xwa/config/game_config.h"
#include "xwa/frontend/frontend_button.h"
#include "xwa/frontend/frontend_cursor.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_draw.h"
#include "xwa/frontend/frontend_image.h"
#include "xwa/frontend/frontend_input.h"
#include "xwa/frontend/frontend_screen.h"
#include "xwa/frontend/frontend_sound.h"
#include "xwa/frontend/frontend_string.h"
#include "xwa/frontend/frontend_text.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/net/net.h"
#include "xwa/net/net_packets.h"

#include <stdio.h>
#include <string.h>

// GLOBAL: XWA 0x7835D0
int g_frontDialogSavedMouseX;
// GLOBAL: XWA 0x7835D4
int g_frontDialogSavedMouseY;
// GLOBAL: XWA 0x7835D8
int g_frontDialogEditMaxChars;
// GLOBAL: XWA 0x7835E0
char g_frontDialogCancelLabel[128];
// GLOBAL: XWA 0x783660
int g_frontDialogPanelColor;
// GLOBAL: XWA 0x783448
int g_frontDialogLabeledEditMaxChars;
// GLOBAL: XWA 0x783450
char g_frontDialogOkayLabel[128];
// GLOBAL: XWA 0x7834D0
char g_frontDialogText2OrEdit[256];
// GLOBAL: XWA 0x783668
char g_frontDialogText0[256];
// GLOBAL: XWA 0x783768
char g_frontDialogText1[256];
// GLOBAL: XWA 0x9F4B44
int g_dialogResult;

// FUNCTION: XWA 0x5599D0
int FrontendDialog_HasNetworkDismissPacket(void) {
	if (Net_HasQueuedPacketTypeOrBacklog(NET_PACKET_PLAYER_ADMITTED)) {
		return 1;
	}
	if (Net_HasQueuedPacketTypeOrBacklog(NET_PACKET_HOST_CANCELLED)) {
		return 1;
	}
	if (Net_HasQueuedPacketTypeOrBacklog(NET_PACKET_PLAYER_LEFT)) {
		return 1;
	}
	if (Net_HasQueuedPacketTypeOrBacklog(NET_PACKET_RETURN_TO_SETUP)) {
		return 1;
	}
	if (Net_HasQueuedPacketTypeOrBacklog(NET_PACKET_PLAYER_KICKED)) {
		return 1;
	}
	if (Net_HasQueuedPacketTypeOrBacklog(NET_PACKET_SESSION_CANCELLED)) {
		return 1;
	}
	if (Net_HasQueuedPacketTypeOrBacklog(NET_PACKET_RETURN_TO_MISSION_SELECTION)) {
		return 1;
	}
	if (Net_HasQueuedPacketTypeOrBacklog(NET_PACKET_STATE_ENTER_BRIEFING)) {
		return 1;
	}
	return Net_HasQueuedPacketTypeOrBacklog(NET_PACKET_STATE_LEAVE_DEBRIEFING) != 0;
}

// FUNCTION: XWA 0x5595A0
int FrontendDialog_ConfirmUpdateCallback(int frameState) {
	FrontendRect out;
	int done;
	int pressed;

	done = 0;
	if (!frameState) {
		Keyboard_FlushCharBuffer();
		if (g_frontDialogOkayLabel[0] || !g_frontDialogCancelLabel[0]) {
			FrontendCursor_SetPos(90, 236);
		} else {
			FrontendCursor_SetPos(526, 236);
		}
		FrontendDisplay_LockOffscreenSurface();
		FrontImage_DrawSprite("dialogbox", 0, 0);
		FrontendDisplay_UnlockOffscreenSurface(1);
		FrontendText_ResetGlyphScratchBuffer(20);
	} else {

		if (FrontendDialog_HasNetworkDismissPacket()) {
			g_dialogResult = 0;
			done = 1;
		}

		FrontendDraw_RectAssign(&out, 102, 206, 538, 287);
		if (!g_frontDialogText0[0]) {
			if (!g_frontDialogText1[0]) {
				if (g_frontDialogText2OrEdit[0]) {
					out.top -= 20;
				}
			} else if (g_frontDialogText2OrEdit[0]) {
				out.top -= 10;
			}
		} else if (!g_frontDialogText1[0]) {
			if (!g_frontDialogText2OrEdit[0]) {
				out.top += 20;
			}
		} else if (!g_frontDialogText2OrEdit[0]) {
			out.top += 10;
		}
		out.bottom = out.top + 20;
		FrontendText_DrawCentered(15, g_frontDialogText0, &out, 0xffff);
		FrontendDraw_RectOffsetXY(&out, 0, 20);
		FrontendText_DrawCentered(15, g_frontDialogText1, &out, 0xffff);
		FrontendDraw_RectOffsetXY(&out, 0, 20);
		FrontendText_DrawCentered(15, g_frontDialogText2OrEdit, &out, 0xffff);

		if (!g_frontDialogOkayLabel[0] && !g_frontDialogCancelLabel[0]) {
			FrontImage_GetResourceRect("yesbutton", &out);
			FrontendDraw_RectOffsetXY(&out, 62, 236 - ((out.bottom - out.top + 1) >> 1));
			pressed = FrontendButton_DrawSpriteHitTest(
				&out, "yesbutton", "yesbutton", FrontendString_Get(STR_OKAY), 12, 0xffff, 20, "buttonsound");
			if (Keyboard_DequeueChar() == '\r') {
				pressed = 1;
			}
			if (pressed) {
				g_dialogResult = 1;
				done = 1;
			}
		} else if (!g_frontDialogOkayLabel[0]) {
			FrontImage_GetResourceRect("nobutton", &out);
			FrontendDraw_RectOffsetXY(&out, 528, 236 - ((out.bottom - out.top + 1) >> 1));
			pressed = FrontendButton_DrawSpriteHitTest(&out, "nobutton", "nobutton", g_frontDialogCancelLabel,
													   12, 0xffff, 21, "buttonsound");
			if (Keyboard_DequeueChar() == 27) {
				pressed = 1;
			}
			if (pressed) {
				g_dialogResult = 0;
				done = 1;
			}
		} else if (!g_frontDialogCancelLabel[0]) {
			FrontImage_GetResourceRect("yesbutton", &out);
			FrontendDraw_RectOffsetXY(&out, 62, 236 - ((out.bottom - out.top + 1) >> 1));
			pressed = FrontendButton_DrawSpriteHitTest(&out, "yesbutton", "yesbutton", g_frontDialogOkayLabel,
													   12, 0xffff, 20, "buttonsound");
			if (Keyboard_DequeueChar() == '\r') {
				pressed = 1;
			}
			if (pressed) {
				g_dialogResult = 1;
				done = 1;
			}
		} else {
			FrontImage_GetResourceRect("yesbutton", &out);
			FrontendDraw_RectOffsetXY(&out, 62, 236 - ((out.bottom - out.top + 1) >> 1));
			pressed = FrontendButton_DrawSpriteHitTest(&out, "yesbutton", "yesbutton", g_frontDialogOkayLabel,
													   12, 0xffff, 20, "buttonsound");
			if (Keyboard_PeekChar() == '\r') {
				Keyboard_DequeueChar();
				pressed = 1;
			}
			if (pressed) {
				g_dialogResult = 1;
				done = 1;
			}

			FrontImage_GetResourceRect("nobutton", &out);
			FrontendDraw_RectOffsetXY(&out, 528, 236 - ((out.bottom - out.top + 1) >> 1));
			pressed = FrontendButton_DrawSpriteHitTest(&out, "nobutton", "nobutton", g_frontDialogCancelLabel,
													   12, 0xffff, 21, "buttonsound");
			if (Keyboard_DequeueChar() == 27) {
				Keyboard_DiscardChar();
				pressed = 1;
			}
			if (pressed) {
				g_dialogResult = 0;
				done = 1;
			}
		}
	}
	if (done) {
		return 1;
	}
	if (frameState) {
		return 0;
	}
	return 0;
}

// FUNCTION: XWA 0x559B50
int FrontendDialog_CreatePilotNameCallback(int frameState) {
	FrontendRect rect;
	const char* string;
	char* buttonText;
	int accepted;

	if (!frameState) {
		FrontendCursor_SetPos(417, 291);
		Keyboard_FlushCharBuffer();
		FrontImage_RegisterResourceDefault("frontres\\concourse\\create.bmp", "backname");
		FrontendDisplay_LockOffscreenSurface();
		FrontImage_DrawSpriteOpaque("backname", 0, 0);
#ifdef XWA_MODERN
		/* The overlay is the band behind the name field. A mod that moves
		   the field can hide it with create_pilot.show_name_band. */
		if (XwaConcourseLayout_Bool("create_pilot.show_name_band", 1)) {
			FrontImage_DrawSpriteTranslucent("createoverlay", 0, 0);
		}
#else
		FrontImage_DrawSpriteTranslucent("createoverlay", 0, 0);
#endif
		FrontendDisplay_UnlockOffscreenSurface(1);
	}

	FrontendDraw_RectAssign(&rect, 245, 225, 445, 245);
	string = FrontendString_Get(STR_CREATE_A_NEW_PILOT);
	FrontendText_DrawCentered(15, string, &rect, 0xffff);

#ifdef XWA_MODERN
	/* Create_pilot.name_field in frontend/concourse/layout.yaml can move the
	   name field. It is written as [x, y, width, height]. */
	XwaConcourseLayout_AssignRect(&rect, "create_pilot.name_field", 250, 245, 440, 265);
#else
	FrontendDraw_RectAssign(&rect, 250, 245, 440, 265);
#endif
#ifdef XWA_MODERN
	/* The pilot's name is typed here: VR opens its keyboard. */
	XwaVrKeyboard_NoteTextField();
#endif
	accepted = FrontendText_DrawEditableField(&rect, g_frontDialogText0, 13, 0, 12, "\\*$");

	FrontendDraw_RectAssign(&rect, 250, 275, 440, 295);
	buttonText = (char*)FrontendString_Get(STR_CREATE_PILOT);
	accepted |= FrontendButton_HandleTextButton(&rect, buttonText, 15, 0xffff, 20, "buttonsound");

	if (Keyboard_PeekChar() == '\r') {
		Keyboard_DiscardChar();
		accepted = 1;
	} else if (Keyboard_PeekChar() == 27) {
		Keyboard_DiscardChar();
#ifdef XWA_MODERN
		g_frontDialogText0[0] = '\0';
		FrontImage_FreeResourceByName("backname");
		return 1;
#endif
	}

	if (!accepted || !g_frontDialogText0[0]) {
		return 0;
	}

	FrontImage_FreeResourceByName("backname");
	return 1;
}

#ifndef XWA_MODERN
/* The port's versions of the dialog functions are in
   xwa_runtime/frontend/modal_dialogs.c. */
// FUNCTION: XWA 0x5593C0
int FrontendDialog_ShowConfirmDialog(const char* line1, const char* line2, const char* line3,
									 const char* okayLabel, const char* cancelLabel) {
	int cursorWasVisible;
	int overlayTextWasEnabled;
	FrontendRect rc;

	FrontendText_PushGlyphGradientBg(FrontendDisplay_PackRGB(0x10, 0x10, 0x40));
	overlayTextWasEnabled = FrontendButton_IsOverlayTextEnabled();
	cursorWasVisible = FrontendCursor_IsVisible();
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

	FrontendScreen_RunModal(FrontendDialog_ConfirmUpdateCallback, &rc);
	FrontendCursor_SetPos(g_frontDialogSavedMouseX, g_frontDialogSavedMouseY);
	FrontendText_ResetGlyphScratch();
	if (!cursorWasVisible) {
		FrontendCursor_Hide();
	}
	if (overlayTextWasEnabled) {
		FrontendButton_EnableOverlayText();
	}
	FrontendText_PopGlyphGradientBg();
	return g_dialogResult;
}

// FUNCTION: XWA 0x559A90
int FrontendDialog_PromptForPilotName(char* outName) {
	FrontendRect rect;
	int overlayTextWasEnabled;

	FrontendText_PushGlyphGradientBg(FrontendDisplay_PackRGB(0x10, 0x10, 0x20));
	overlayTextWasEnabled = FrontendButton_IsOverlayTextEnabled();
	FrontendButton_DisableOverlayText();
	FrontendDraw_RectAssign(&rect, 0, 0, 640, 480);
	FrontendCursor_GetPos(&g_frontDialogSavedMouseX, &g_frontDialogSavedMouseY);
	memset(g_frontDialogText0, 0, sizeof(g_frontDialogText0));
	FrontendScreen_RunModal(FrontendDialog_CreatePilotNameCallback, &rect);
	FrontendText_ResetGlyphScratch();
	if (overlayTextWasEnabled) {
		FrontendButton_EnableOverlayText();
	}
	memcpy(outName, g_frontDialogText0, 12);
	outName[12] = '\0';
	FrontendText_PopGlyphGradientBg();
	return 1;
}

// FUNCTION: XWA 0x559CE0
int FrontendDialog_EditText(char* text, unsigned int maxChars, const char* promptText) {
	FrontendRect rect;
	int overlayTextWasEnabled;
	int savedGlyphGradientBg;

	savedGlyphGradientBg = FrontendText_GetGlyphGradientBg();
	FrontendText_SetGlyphGradientBg(FrontendDisplay_PackRGB(0x10, 0x10, 0x20));
	overlayTextWasEnabled = FrontendButton_IsOverlayTextEnabled();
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

	FrontendScreen_RunModal(FrontendDialog_EditTextCallback, &rect);
	FrontendText_ResetGlyphScratch();
	if (overlayTextWasEnabled) {
		FrontendButton_EnableOverlayText();
	}
	memcpy(text, g_frontDialogText0, maxChars);
	text[maxChars] = '\0';
	FrontendText_SetGlyphGradientBg(savedGlyphGradientBg);
	return 1;
}
#endif

// FUNCTION: XWA 0x559E10
int FrontendDialog_EditTextCallback(int frameState) {
	FrontendRect rect;
	int savedGlyphGradientBg;
	int accepted;

	if (!frameState) {
		g_frontDialogPanelColor = FrontendDisplay_PackRGB(0x20, 0x20, 0x40);
		Keyboard_FlushCharBuffer();
		g_activeTextFieldId = 0;
		FrontendDraw_RectAssign(&rect, 160, 200, 480, 275);
		FrontendDraw_FillRectTranslucent(&rect, 0, 0, (unsigned int)g_frontDialogPanelColor);
		FrontendDraw_FillRectTranslucent(&rect, 0, 0, (unsigned int)g_frontDialogPanelColor);
		FrontendDraw_FillRectTranslucent(&rect, 0, 0, (unsigned int)g_frontDialogPanelColor);
		FrontendDraw_FillRectTranslucent(&rect, 0, 0, (unsigned int)g_frontDialogPanelColor);
		FrontendFrame_DrawSpriteBorder(&rect);
		FrontendDraw_RectAssign(&rect, 160, 210, 480, 230);
		FrontendText_DrawCentered(15, g_frontDialogText1, &rect, g_colorLightBlue);
		FrontendDisplay_LockOffscreenSurface();
		FrontendDraw_RectAssign(&rect, 160, 200, 480, 275);
		FrontendDraw_FillRectTranslucent(&rect, 0, 0, (unsigned int)g_frontDialogPanelColor);
		FrontendDraw_FillRectTranslucent(&rect, 0, 0, (unsigned int)g_frontDialogPanelColor);
		FrontendDraw_FillRectTranslucent(&rect, 0, 0, (unsigned int)g_frontDialogPanelColor);
		FrontendDraw_FillRectTranslucent(&rect, 0, 0, (unsigned int)g_frontDialogPanelColor);
		FrontendFrame_DrawSpriteBorder(&rect);
		FrontendDraw_RectAssign(&rect, 160, 210, 480, 230);
		FrontendText_DrawCentered(15, g_frontDialogText1, &rect, g_colorLightBlue);
		FrontendDisplay_UnlockOffscreenSurface(1);
	}

	FrontendDraw_RectAssign(&rect, 170, 240, 470, 265);
	savedGlyphGradientBg = FrontendText_GetGlyphGradientBg();
	FrontendText_SetGlyphGradientBg(g_colorNearBlack);
	FrontendDraw_FillRectTranslucent(&rect, 0, 0, (unsigned int)g_colorSlateBlue);
#ifdef XWA_MODERN
	XwaVrKeyboard_NoteTextField();
#endif
	accepted =
		FrontendText_DrawEditableField(&rect, g_frontDialogText0, g_frontDialogEditMaxChars, 0, 12, NULL);
	FrontendText_SetGlyphGradientBg(savedGlyphGradientBg);
	if (Keyboard_PeekChar() == '\r' || Keyboard_PeekChar() == 27) {
		Keyboard_DiscardChar();
		accepted = 1;
	}

	return accepted != 0;
}

#ifndef XWA_MODERN
// FUNCTION: XWA 0x55A090
int FrontendDialog_ShowNetworkAbortError(const char* line1, const char* line2, const char* line3,
										 const char* okayLabel, const char* cancelLabel) {
	int overlayTextWasEnabled;
	FrontendRect rc;

	FrontendText_PushGlyphGradientBg(FrontendDisplay_PackRGB(0x10, 0x10, 0x40));
	overlayTextWasEnabled = FrontendButton_IsOverlayTextEnabled();
	FrontendButton_DisableOverlayText();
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

	FrontendScreen_RunModal(FrontendDialog_NetworkAbortErrorCallback, &rc);
	FrontendCursor_SetPos(g_frontDialogSavedMouseX, g_frontDialogSavedMouseY);
	FrontendText_ResetGlyphScratch();
	if (overlayTextWasEnabled) {
		FrontendButton_EnableOverlayText();
	}
	FrontendText_PopGlyphGradientBg();
	return g_dialogResult;
}
#endif

// FUNCTION: XWA 0x55A250
int FrontendDialog_NetworkAbortErrorCallback(int frameState) {
	FrontendRect out;
	int done;
	int pressed;

	done = 0;
	if (!frameState) {
		Keyboard_FlushCharBuffer();
		if (g_frontDialogOkayLabel[0] || !g_frontDialogCancelLabel[0]) {
			FrontendCursor_SetPos(90, 236);
		} else {
			FrontendCursor_SetPos(526, 236);
		}
		FrontendDisplay_LockOffscreenSurface();
		FrontImage_DrawSprite("dialogbox", 0, 0);
		FrontendDisplay_UnlockOffscreenSurface(1);
		FrontendText_ResetGlyphScratchBuffer(20);
	} else {
		FrontendDraw_RectAssign(&out, 116, 225, 568, 245);
		out.bottom = out.top + 20;
		FrontendText_DrawCentered(15, g_frontDialogText0, &out, 0xffff);
		FrontendDraw_RectOffsetXY(&out, 0, 20);
		FrontendText_DrawCentered(15, g_frontDialogText1, &out, 0xffff);
		FrontendDraw_RectOffsetXY(&out, 0, 20);
		FrontendText_DrawCentered(15, g_frontDialogText2OrEdit, &out, 0xffff);

		if (!g_frontDialogOkayLabel[0] && !g_frontDialogCancelLabel[0]) {
			FrontImage_GetResourceRect("yesbutton", &out);
			FrontendDraw_RectOffsetXY(&out, 62, 236 - ((out.bottom - out.top + 1) >> 1));
			pressed = FrontendButton_DrawSpriteHitTest(
				&out, "yesbutton", "yesbutton", FrontendString_Get(STR_OKAY), 12, 0xffff, 20, "buttonsound");
			if (Keyboard_DequeueChar() == '\r') {
				pressed = 1;
			}
			if (pressed) {
				g_dialogResult = 1;
				done = 1;
			}
		} else if (!g_frontDialogOkayLabel[0]) {
			FrontImage_GetResourceRect("nobutton", &out);
			FrontendDraw_RectOffsetXY(&out, 528, 236 - ((out.bottom - out.top + 1) >> 1));
			pressed = FrontendButton_DrawSpriteHitTest(&out, "nobutton", "nobutton", g_frontDialogCancelLabel,
													   12, 0xffff, 21, "buttonsound");
			if (Keyboard_DequeueChar() == 27) {
				pressed = 1;
			}
			if (pressed) {
				g_dialogResult = 0;
				done = 1;
			}
		} else if (!g_frontDialogCancelLabel[0]) {
			FrontImage_GetResourceRect("yesbutton", &out);
			FrontendDraw_RectOffsetXY(&out, 62, 236 - ((out.bottom - out.top + 1) >> 1));
			pressed = FrontendButton_DrawSpriteHitTest(&out, "yesbutton", "yesbutton", g_frontDialogOkayLabel,
													   12, 0xffff, 20, "buttonsound");
			if (Keyboard_DequeueChar() == '\r') {
				pressed = 1;
			}
			if (pressed) {
				g_dialogResult = 1;
				done = 1;
			}
		} else {
			FrontImage_GetResourceRect("yesbutton", &out);
			FrontendDraw_RectOffsetXY(&out, 62, 236 - ((out.bottom - out.top + 1) >> 1));
			pressed = FrontendButton_DrawSpriteHitTest(&out, "yesbutton", "yesbutton", g_frontDialogOkayLabel,
													   12, 0xffff, 20, "buttonsound");
			if (Keyboard_PeekChar() == '\r') {
				Keyboard_DequeueChar();
				pressed = 1;
			}
			if (pressed) {
				g_dialogResult = 1;
				done = 1;
			}

			FrontImage_GetResourceRect("nobutton", &out);
			FrontendDraw_RectOffsetXY(&out, 528, 236 - ((out.bottom - out.top + 1) >> 1));
			pressed = FrontendButton_DrawSpriteHitTest(&out, "nobutton", "nobutton", g_frontDialogCancelLabel,
													   12, 0xffff, 21, "buttonsound");
			if (Keyboard_DequeueChar() == 27) {
				Keyboard_DiscardChar();
				pressed = 1;
			}
			if (pressed) {
				g_dialogResult = 0;
				done = 1;
			}
		}
		if (done) {
			return 1;
		}
	}
	return 0;
}

// FUNCTION: XWA 0x55A810
int FrontendDialog_EditLabeledText(const char* titleText, char* inOutText, int maxChars,
								   const char* promptText, const char* okayLabel, const char* cancelLabel) {
#ifdef XWA_MODERN
	/* The port can't wait for the answer inside this call. It uses
	   XwaModalDialog_BeginLabeledText (modal_dialogs.h). */
	(void)titleText;
	(void)inOutText;
	(void)maxChars;
	(void)promptText;
	(void)okayLabel;
	(void)cancelLabel;
	return 0;
#else
	int cursorWasVisible;
	int overlayTextWasEnabled;
	int savedActiveTextFieldId;
	FrontendRect rc;

	FrontendText_PushGlyphGradientBg(FrontendDisplay_PackRGB(0x10, 0x10, 0x40));
	overlayTextWasEnabled = FrontendButton_IsOverlayTextEnabled();
	cursorWasVisible = FrontendCursor_IsVisible();
	savedActiveTextFieldId = g_activeTextFieldId;
	g_frontDialogLabeledEditMaxChars = maxChars;
	if (promptText && promptText[0]) {
		strcpy(g_frontDialogText1, promptText);
	} else {
		g_frontDialogText1[0] = '\0';
	}
	strcpy(g_frontDialogText2OrEdit, inOutText);
	FrontendButton_DisableOverlayText();
	FrontendCursor_Show();
	FrontendDraw_RectAssign(&rc, 0, 0, 640, 480);
	FrontendCursor_GetPos(&g_frontDialogSavedMouseX, &g_frontDialogSavedMouseY);
	if (titleText) {
		strcpy(g_frontDialogText0, titleText);
	} else {
		g_frontDialogText0[0] = '\0';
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

	FrontendScreen_RunModal(FrontendDialog_EditLabeledTextCallback, &rc);
	FrontendText_ResetGlyphScratch();
	if (!cursorWasVisible) {
		FrontendCursor_Hide();
	}
	if (overlayTextWasEnabled) {
		FrontendButton_EnableOverlayText();
	}
	g_activeTextFieldId = savedActiveTextFieldId;
	FrontendText_PopGlyphGradientBg();
	if (g_dialogResult) {
		strcpy(inOutText, g_frontDialogText2OrEdit);
	}
	return g_dialogResult;
#endif
}

// FUNCTION: XWA 0x55A9F0
int FrontendDialog_EditLabeledTextCallback(int frameState) {
	FrontendRect out;
	int done;
	int pressed;
	int accepted;

	done = 0;
	if (!frameState) {
		Keyboard_FlushCharBuffer();
		if (g_frontDialogOkayLabel[0] || !g_frontDialogCancelLabel[0]) {
			FrontendCursor_SetPos(90, 236);
		} else {
			FrontendCursor_SetPos(526, 236);
		}
		FrontendDisplay_LockOffscreenSurface();
		FrontImage_DrawSprite("dialogbox", 0, 0);
		FrontendDraw_RectAssign(&out, 102, 206, 538, 287);
		out.bottom = out.top + 20;
		FrontendDraw_RectOffsetXY(&out, 0, 30);
		out.left += 60;
		out.right -= 60;
		FrontendDraw_FillRectTranslucent(&out, 0, 0, (unsigned int)g_colorSlateBlue);
		FrontendDisplay_UnlockOffscreenSurface(1);
		FrontendText_ResetGlyphScratchBuffer(20);
		return 0;
	}

	if (FrontendDialog_HasNetworkDismissPacket()) {
		g_dialogResult = 0;
		done = 1;
	}

	FrontendDraw_RectAssign(&out, 102, 206, 538, 287);
	out.bottom = out.top + 20;
	FrontendText_DrawCentered(15, g_frontDialogText0, &out, 0xffff);
	FrontendDraw_RectOffsetXY(&out, 0, 30);
	out.left += 65;
	out.right -= 65;
	g_activeTextFieldId = 10;
#ifdef XWA_MODERN
	XwaVrKeyboard_NoteTextField();
#endif
	if (!g_frontDialogText1[0]) {
		accepted = FrontendText_DrawEditableField(&out, g_frontDialogText2OrEdit,
												  g_frontDialogLabeledEditMaxChars - 1, 10, 15, NULL);
	} else {
		accepted = FrontendText_DrawEditableField(
			&out, g_frontDialogText2OrEdit, g_frontDialogLabeledEditMaxChars - 1, 10, 15, g_frontDialogText1);
	}
	if (accepted) {
		g_dialogResult = 1;
		FrontendCursor_SetPos(g_frontDialogSavedMouseX, g_frontDialogSavedMouseY);
		done = 1;
	}

	if (!g_frontDialogOkayLabel[0] && !g_frontDialogCancelLabel[0]) {
		FrontImage_GetResourceRect("yesbutton", &out);
		FrontendDraw_RectOffsetXY(&out, 62, 236 - ((out.bottom - out.top + 1) >> 1));
		pressed = FrontendButton_DrawSpriteHitTest(
			&out, "yesbutton", "yesbutton", FrontendString_Get(STR_OKAY), 12, 0xffff, 20, "buttonsound");
		if (Keyboard_DequeueChar() == '\r') {
			pressed = 1;
		}
		if (pressed) {
			g_dialogResult = 1;
			FrontendCursor_SetPos(g_frontDialogSavedMouseX, g_frontDialogSavedMouseY);
			done = 1;
		}
	} else if (!g_frontDialogOkayLabel[0]) {
		FrontImage_GetResourceRect("nobutton", &out);
		FrontendDraw_RectOffsetXY(&out, 528, 236 - ((out.bottom - out.top + 1) >> 1));
		pressed = FrontendButton_DrawSpriteHitTest(&out, "nobutton", "nobutton", g_frontDialogCancelLabel, 12,
												   0xffff, 21, "buttonsound");
		if (Keyboard_DequeueChar() == 27) {
			pressed = 1;
		}
		if (pressed) {
			g_dialogResult = 0;
			done = 1;
		}
	} else if (!g_frontDialogCancelLabel[0]) {
		FrontImage_GetResourceRect("yesbutton", &out);
		FrontendDraw_RectOffsetXY(&out, 62, 236 - ((out.bottom - out.top + 1) >> 1));
		pressed = FrontendButton_DrawSpriteHitTest(&out, "yesbutton", "yesbutton", g_frontDialogOkayLabel, 12,
												   0xffff, 20, "buttonsound");
		if (Keyboard_DequeueChar() == '\r') {
			pressed = 1;
		}
		if (pressed) {
			g_dialogResult = 1;
			done = 1;
		}
	} else {
		FrontImage_GetResourceRect("yesbutton", &out);
		FrontendDraw_RectOffsetXY(&out, 62, 236 - ((out.bottom - out.top + 1) >> 1));
		pressed = FrontendButton_DrawSpriteHitTest(&out, "yesbutton", "yesbutton", g_frontDialogOkayLabel, 12,
												   0xffff, 20, "buttonsound");
		if (Keyboard_PeekChar() == '\r') {
			Keyboard_DequeueChar();
			pressed = 1;
		}
		if (pressed) {
			g_dialogResult = 1;
			done = 1;
		}

		FrontImage_GetResourceRect("nobutton", &out);
		FrontendDraw_RectOffsetXY(&out, 528, 236 - ((out.bottom - out.top + 1) >> 1));
		pressed = FrontendButton_DrawSpriteHitTest(&out, "nobutton", "nobutton", g_frontDialogCancelLabel, 12,
												   0xffff, 21, "buttonsound");
		if (Keyboard_DequeueChar() == 27) {
			Keyboard_DiscardChar();
			pressed = 1;
		}
		if (pressed) {
			g_dialogResult = 0;
			done = 1;
		}
	}
	return done != 0;
}

// FUNCTION: XWA 0x55AF90
int FrontendDialog_DeathStarTourOutcomeCallback(int frameState) {
	FrontendRect rect;
	int cursorX;
	int cursorY;
	int animFrame;
	int settingFrame;
	int completedCount;
	int completedMissionIdx;
	int done;
	int textLen;
	int textY;
	int textColor;
	int textClicked;
	int charIdx;
	char glyph[2];
	int textWidth;

	done = 0;
	if (!frameState) {
		Keyboard_FlushCharBuffer();
		FrontendCursor_SetPos(90, 236);
		FrontendDisplay_LockOffscreenSurface();
		FrontImage_DrawSpriteOpaque("deathback", 0, 0);
		FrontendDisplay_UnlockOffscreenSurface(1);
		FrontendText_ResetGlyphScratchBuffer(20);
	} else {
		FrontendCursor_GetPos(&cursorX, &cursorY);
		settingFrame = (frameState % 32) >> 2;
		if (settingFrame < 5) {
			FrontImage_SetSpriteFrame("lsettingleftu", settingFrame);
			FrontImage_SetSpriteFrame("lsettingrightu", settingFrame);
		} else {
			animFrame = 8 - settingFrame;
			FrontImage_SetSpriteFrame("lsettingleftu", animFrame);
			FrontImage_SetSpriteFrame("lsettingrightu", animFrame);
		}

		completedCount = g_selectedMissionListIndex - 48;
		FrontendDraw_RectAssign(&rect, 65, 80, 575, 100);
		FrontendText_DrawCentered(20, g_missionList[g_selectedMissionListIndex + 1].description, &rect,
								  g_colorRed);

		FrontendDraw_RectAssign(&rect, 65, 380, 575, 400);
		for (completedMissionIdx = 0; completedMissionIdx < completedCount; ++completedMissionIdx) {
			sprintf(g_frontDialogText0, "%s - %s", g_missionList[completedMissionIdx + 49].description,
					FrontendString_Get(STR_DS_COMPLETE));
			FrontendText_DrawCentered(15, g_frontDialogText0, &rect, g_colorGreen);
			FrontendDraw_RectOffsetXY(&rect, 0, 20);
		}

		strcpy(g_frontDialogText0, FrontendString_Get(STR_CONTINUE));
		textLen = (int)strlen(g_frontDialogText0);
		textY = 240 - ((20 * textLen) >> 1);
		FrontendDraw_RectAssign(&rect, 540, textY, 560, textY + 20 * textLen);
		textClicked = 0;
		if (FrontendDraw_PointInRect(&rect, cursorX, cursorY)) {
			if (FrontendMouse_GetLeftClick() || FrontendMouse_GetRightClick()) {
				FrontendSound_PlayUISound("flysound", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
				textColor = g_colorRed;
				textClicked = 1;
			} else {
				textColor = g_colorYellow;
			}
		} else {
			textColor = g_colorPaleBlue;
		}
		glyph[1] = '\0';
		for (charIdx = 0; charIdx < textLen; ++charIdx) {
			glyph[0] = g_frontDialogText0[charIdx];
			FrontendText_Draw(20, glyph, 540, textY, textColor);
			textY += 20;
		}

		FrontImage_GetResourceRect("lsettingrightu", &rect);
		FrontendDraw_RectOffsetXY(&rect, 570, 240 - ((rect.bottom - rect.top + 1) >> 1));
		textClicked |= FrontendButton_DrawSpriteHitTest(&rect, "lsettingrightu", "lsettingrightd", NULL, 10,
														g_colorLightBlue, 20, "settingsound");
		if (textClicked) {
			g_dialogResult = 1;
			done = 1;
		}

		strcpy(g_frontDialogText0, FrontendString_Get(STR_DIALOG_CONCOURSE));
		textLen = (int)strlen(g_frontDialogText0);
		textY = 240 - ((20 * textLen) >> 1);
		FrontendDraw_RectAssign(&rect, 80, textY, 100, textY + 20 * textLen);
		textClicked = 0;
		if (FrontendDraw_PointInRect(&rect, cursorX, cursorY)) {
			if (FrontendMouse_GetLeftClick() || FrontendMouse_GetRightClick()) {
				FrontendSound_PlayUISound("settingsound", 1, 0, 255, 12 * g_gameConfig.sfxDatapadVolume, 63);
				textColor = g_colorRed;
				textClicked = 1;
			} else {
				textColor = g_colorYellow;
			}
		} else {
			textColor = g_colorPaleBlue;
		}
		glyph[1] = '\0';
		for (charIdx = 0; charIdx < textLen; ++charIdx) {
			glyph[0] = g_frontDialogText0[charIdx];
			FrontendText_Draw(20, glyph, 80, textY, textColor);
			textY += 20;
		}

		FrontImage_GetResourceRect("lsettingleftu", &rect);
		FrontendDraw_RectOffsetXY(&rect, rect.left - rect.right + 69,
								  240 - ((rect.bottom - rect.top + 1) >> 1));
		textClicked |= FrontendButton_DrawSpriteHitTest(&rect, "lsettingleftu", "lsettingleftd", NULL, 10,
														g_colorLightBlue, 21, "settingsound");
		if (textClicked) {
			g_dialogResult = 0;
			done = 1;
		}

		textWidth = FrontendText_MeasureWidth(FrontendString_Get(STR_REFLY), 15);
		if (FrontendButton_DrawMenuButton(320 - (textWidth >> 1), 460, FrontendString_Get(STR_REFLY), 15,
										  g_colorPaleBlue, 22, 0, "settingsound")) {
			g_dialogResult = 2;
			done = 1;
		}
	}

	return done;
}

#ifndef XWA_MODERN
// FUNCTION: XWA 0x55AEB0
int FrontendDialog_ShowDeathStarTourOutcome(void) {
	FrontendRect screenRect;
	int overlayTextWasEnabled;
	int cursorWasVisible;

	FrontendText_PushGlyphGradientBg(FrontendDisplay_PackRGB(0x40, 0x40, 0x40));
	overlayTextWasEnabled = FrontendButton_IsOverlayTextEnabled();
	cursorWasVisible = FrontendCursor_IsVisible();
	FrontendButton_DisableOverlayText();
	FrontendCursor_Show();
	FrontendDraw_RectAssign(&screenRect, 0, 0, 640, 480);
	FrontendCursor_GetPos(&g_frontDialogSavedMouseX, &g_frontDialogSavedMouseY);

	sprintf(g_frontDialogText0, "frontres\\tour\\deathstar%d.bmp", g_selectedMissionListIndex - 48);
	FrontImage_RegisterResourceDefault(g_frontDialogText0, "deathback");
	FrontendScreen_RunModal(FrontendDialog_DeathStarTourOutcomeCallback, &screenRect);
	FrontImage_FreeResourceByName("deathback");
	FrontendText_ResetGlyphScratch();
	if (!cursorWasVisible) {
		FrontendCursor_Hide();
	}
	if (overlayTextWasEnabled) {
		FrontendButton_EnableOverlayText();
	}
	FrontendText_PopGlyphGradientBg();
	return g_dialogResult;
}
#endif
