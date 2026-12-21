#include "pilot_notice_ui.h"

#include "aeron/aeron.h"
#include "aeron/paths.h"
#include "aeron/xr.h"
#include "xwa_runtime/runtime/presentation.h"

#include <stdio.h>

typedef enum NoticeFrame {
	NOTICE_FRAME_PENDING,
	NOTICE_FRAME_CONTINUE,
	NOTICE_FRAME_QUIT,
} NoticeFrame;

typedef struct NoticeDialog {
	char title[320];
	char how[512];
	char files[640];
	/* This is set when the file manager didn't open. */
	int open_failed;
} NoticeDialog;

static NoticeFrame draw_dialog(NoticeDialog* dialog, AeronUiContext* ui) {
	const AeronUiWindowDesc window = { .width_ref = 920.0f, .centered = 1 };
	static const float weights[] = { 2.0f, 1.0f, 1.0f };
	NoticeFrame result = NOTICE_FRAME_PENDING;

	if (!AeronUi_BeginWindow(ui, dialog->title, &window)) {
		return result;
	}
	AeronUi_Help(ui, "This mod no longer uses the same pilots as the original game.");
	AeronUi_Spacer(ui, 8.0f);
	AeronUi_Help(ui, dialog->how);
	AeronUi_Spacer(ui, 8.0f);
	AeronUi_Help(ui, dialog->files);
	AeronUi_Spacer(ui, 8.0f);
	AeronUi_Help(ui, "Otherwise, press Continue and create a new pilot.");
	if (dialog->open_failed) {
		char text[1200];

		snprintf(text, sizeof text, "OpenXWA couldn't open the user folder: %s", Aeron_UserPath());
		AeronUi_Error(ui, text);
	}

	AeronUi_Spacer(ui, 16.0f);
	AeronUi_Separator(ui);
	AeronUi_Spacer(ui, 8.0f);
	AeronUi_BeginColumns(ui, 3, weights);
	if (AeronUi_Button(ui, "Open the User Folder")) {
		dialog->open_failed = !Aeron_OpenFolder(Aeron_UserPath());
	}
	AeronUi_NextColumn(ui);
	if (AeronUi_Button(ui, "Quit")) {
		result = NOTICE_FRAME_QUIT;
	}
	AeronUi_NextColumn(ui);
	if (AeronUi_Button(ui, "Continue")) {
		result = NOTICE_FRAME_CONTINUE;
	}
	AeronUi_EndColumns(ui);
	AeronUi_EndWindow(ui);
	return result;
}

XwaPilotNoticeUiResult XwaPilotNoticeUi_Run(XwaAppUi* ui, const XwaPilotNoticeUiDesc* desc, char* error,
											size_t capacity) {
	AeronUiContext* context = XwaAppUi_Context(ui);
	XwaPilotNoticeUiResult outcome = XWA_PILOT_NOTICE_UI_ERROR;
	NoticeDialog dialog = { 0 };

	snprintf(dialog.title, sizeof dialog.title, "%s Now Has Its Own Pilots", desc->mod_name);
	snprintf(dialog.how, sizeof dialog.how,
			 "To keep a pilot that you played this mod with, move its file from OpenXWA's user folder into "
			 "the folder %s inside it, then press Continue.",
			 desc->folder);
	snprintf(dialog.files, sizeof dialog.files, "Pilot files in the user folder: %s", desc->pilot_files);

	Aeron_SetHostCursorVisible(1);
	while (!Aeron_QuitRequested() && !Aeron_FatalErrorRequested()) {
		const int32_t delta_us = Aeron_BeginFrame();
		int screen_width = 0;
		int screen_height = 0;

		if (Aeron_QuitRequested() || Aeron_FatalErrorRequested()) {
			break;
		}
		/* In VR, the 2D frame takes the shape of the virtual screen, as in
		   the main loop. */
		if (Aeron_XrEnabled() && Aeron_GetPresentationPixelSize(&screen_width, &screen_height)) {
			XwaPresentation_SyncToWindow(screen_width, screen_height);
		}
		AeronUi_BeginFrame(context, &(AeronUiFrameDesc) {
										.input = Aeron_InputSnapshot(),
										.dt_seconds = (float)delta_us * 1e-6f,
									});
		const NoticeFrame frame = draw_dialog(&dialog, context);
		/* Escape does nothing here: it must not quit, and the player must
		   not miss the notice. */
		AeronUi_EndFrame(context);
		AeronUi_Submit(context);
		if (!Aeron_Present()) {
			snprintf(error, capacity, "OpenXWA couldn't draw the pilot notice.");
			break;
		}
		if (frame == NOTICE_FRAME_CONTINUE) {
			outcome = XWA_PILOT_NOTICE_UI_CONTINUE;
			break;
		}
		if (frame == NOTICE_FRAME_QUIT) {
			outcome = XWA_PILOT_NOTICE_UI_QUIT;
			break;
		}
		Aeron_WaitForNextFrame(16667);
	}
	if (Aeron_FatalErrorRequested()) {
		snprintf(error, capacity, "OpenXWA couldn't draw the pilot notice.");
		outcome = XWA_PILOT_NOTICE_UI_ERROR;
	} else if (Aeron_QuitRequested()) {
		outcome = XWA_PILOT_NOTICE_UI_QUIT;
	}
	return outcome;
}
