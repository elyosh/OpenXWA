#include "setup_ui.h"

#include "aeron/aeron.h"
#include "aeron/scene/ui_file_picker.h"
#include "aeron/xr.h"
#include "install_check.h"
#include "mod_list.h"
#include "update.h"
#include "xwa_runtime/runtime/presentation.h"

#include <stdio.h>
#include <string.h>

#define XWAU_WEBSITE "https://www.xwaupgrade.com/"
#define TFTC_WEBSITE "https://sites.google.com/view/tie-fighter-total-conversion"

typedef enum SetupFrame {
	SETUP_FRAME_PENDING,
	SETUP_FRAME_CONTINUE,
	SETUP_FRAME_QUIT,
} SetupFrame;

typedef struct SetupDialog {
	/* No game folder is saved. */
	bool first_start;
	bool ask_update_check;
	AeronUiFilePicker* picker;
	/* The Game Folder field. */
	char path[XWA_INSTALL_PATH_CAPACITY];
	/* Why the folder of the field can't be used, or "". */
	char message[512];
	/* The folder of the field can't be opened: its drive may not be
	   connected. */
	bool no_folder;
	int update_check;
} SetupDialog;

/* The check of the game folder, for the picker: a folder that fails stays in
 * the picker with `error` below it. */
static int accept_folder(const char* path, void* user, char* error, size_t capacity) {
	char folder[XWA_INSTALL_PATH_CAPACITY];

	(void)user;
	return XwaInstall_ValidateGameData(Aeron_GetVfs(), path, folder, sizeof folder, error, capacity);
}

static void open_picker(SetupDialog* dialog) {
	const AeronUiFilePickerDesc desc = {
		.mode = AERON_UI_FILE_PICKER_SELECT_DIRECTORY,
		.title = "Choose the X-Wing Alliance Folder",
		.accept_label = "Use This Folder",
		.cancel_label = "Cancel",
		.initial_path = XwaModList_IsFolder(dialog->path) ? dialog->path : NULL,
		.accept_fn = accept_folder,
	};
	char error[256];

	if (!AeronUiFilePicker_Open(dialog->picker, &desc, error, sizeof error)) {
		Aeron_LogWarn("xwa.config", "the folder picker didn't open: %s", error);
		snprintf(dialog->message, sizeof dialog->message, "OpenXWA couldn't open the folder picker.");
		dialog->no_folder = false;
	}
}

/* Checks the folder of the field. Returns whether it can be used. */
static bool check_folder(SetupDialog* dialog, XwaSetupUiChoice* choice) {
	const XwaInstallCheck check =
		XwaInstall_CheckGameData(Aeron_GetVfs(), dialog->path, choice->game_data, sizeof choice->game_data,
								 dialog->message, sizeof dialog->message);

	dialog->no_folder = check == XWA_INSTALL_NO_FOLDER;
	if (check != XWA_INSTALL_OK) {
		return false;
	}
	dialog->message[0] = '\0';
	return true;
}

static SetupFrame draw_dialog(SetupDialog* dialog, AeronUiContext* ui, XwaSetupUiChoice* choice) {
	const AeronUiWindowDesc window = { .width_ref = 920.0f, .centered = 1 };
	SetupFrame result = SETUP_FRAME_PENDING;

	if (!AeronUi_BeginWindow(ui, dialog->first_start ? "Welcome to OpenXWA" : "Game Folder Can't Be Used",
							 &window)) {
		return result;
	}
	if (dialog->first_start) {
		AeronUi_Help(ui, "OpenXWA needs the original X-Wing Alliance, from GOG, Steam or the CDs. Choose "
						 "the folder where it is installed.");
		AeronUi_Spacer(ui, 8.0f);
	}
	if (AeronUi_InputTextWithAction(ui, "Game Folder", dialog->path, sizeof dialog->path,
									AERON_UI_INPUT_TEXT_READ_ONLY, "Browse...") &
		AERON_UI_INPUT_TEXT_ACTION_ACTIVATED) {
		open_picker(dialog);
	}
	if (dialog->message[0]) {
		AeronUi_Error(ui, dialog->message);
	}
	if (dialog->no_folder) {
		AeronUi_Help(ui, "If the folder is on a drive that isn't connected, connect it and press "
						 "Continue. Otherwise, choose the folder again.");
	}

	if (dialog->ask_update_check) {
		AeronUi_Spacer(ui, 8.0f);
		AeronUi_Header(ui, "Updates");
		AeronUi_Toggle(ui, "Check for Updates at Startup", &dialog->update_check);
		AeronUi_Help(ui, XWA_UPDATE_CHECK_PRIVACY);
	}

#if XWA_HAS_MOD_IMPORT
	if (dialog->first_start) {
		AeronUi_Spacer(ui, 8.0f);
		AeronUi_Header(ui, "Mods");
		AeronUi_Help(ui, "OpenXWA can play the X-Wing Alliance Upgrade (XWAU) and the TIE Fighter Total "
						 "Conversion (TFTC). Install a mod from its website, then import it in OpenXWA "
						 "Options, on the Mods tab.");
		AeronUi_BeginColumns(ui, 2, NULL);
		if (AeronUi_Button(ui, "XWAU Website")) {
			Aeron_OpenUrl(XWAU_WEBSITE);
		}
		AeronUi_NextColumn(ui);
		if (AeronUi_Button(ui, "TFTC Website")) {
			Aeron_OpenUrl(TFTC_WEBSITE);
		}
		AeronUi_EndColumns(ui);
	}
#endif

	/* Sets Quit and Continue apart from the rows above, which can be buttons
	   too. */
	AeronUi_Spacer(ui, 16.0f);
	AeronUi_Separator(ui);
	AeronUi_Spacer(ui, 8.0f);
	AeronUi_BeginColumns(ui, 2, NULL);
	if (AeronUi_Button(ui, "Quit")) {
		result = SETUP_FRAME_QUIT;
	}
	AeronUi_NextColumn(ui);
	if (AeronUi_ButtonEnabled(ui, "Continue", dialog->path[0] != '\0') && check_folder(dialog, choice)) {
		result = SETUP_FRAME_CONTINUE;
	}
	AeronUi_EndColumns(ui);
	AeronUi_EndWindow(ui);
	return result;
}

XwaSetupUiResult XwaSetupUi_Run(XwaAppUi* ui, const XwaSetupUiDesc* desc, XwaSetupUiChoice* choice,
								char* error, size_t capacity) {
	AeronUiContext* context = XwaAppUi_Context(ui);
	XwaSetupUiResult outcome = XWA_SETUP_UI_ERROR;
	SetupDialog dialog;

	memset(&dialog, 0, sizeof dialog);
	memset(choice, 0, sizeof *choice);
	dialog.first_start = !desc->saved_game_data || !desc->saved_game_data[0];
	dialog.ask_update_check = desc->ask_update_check;
	if (!dialog.first_start) {
		snprintf(dialog.path, sizeof dialog.path, "%s", desc->saved_game_data);
		/* Fills the reason. */
		check_folder(&dialog, choice);
	}
	dialog.picker = AeronUiFilePicker_Create();
	if (!dialog.picker) {
		snprintf(error, capacity, "OpenXWA couldn't open the folder picker.");
		return XWA_SETUP_UI_ERROR;
	}

	Aeron_SetHostCursorVisible(1);
	while (!Aeron_QuitRequested() && !Aeron_FatalErrorRequested()) {
		/* The Escape that closes the picker doesn't also quit. */
		const bool picker_was_open = AeronUiFilePicker_IsOpen(dialog.picker) != 0;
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
		const SetupFrame frame = draw_dialog(&dialog, context, choice);
		{
			char selected[XWA_INSTALL_PATH_CAPACITY];
			char picker_error[256] = { 0 };
			const AeronUiFilePickerResult picked = AeronUiFilePicker_Draw(
				dialog.picker, context, selected, sizeof selected, picker_error, sizeof picker_error);
			if (picked == AERON_UI_FILE_PICKER_SELECTED) {
				/* The picker's check accepted the folder. */
				snprintf(dialog.path, sizeof dialog.path, "%s", selected);
				dialog.message[0] = '\0';
				dialog.no_folder = false;
			} else if (picked == AERON_UI_FILE_PICKER_ERROR) {
				Aeron_LogWarn("xwa.config", "the folder picker failed: %s", picker_error);
				snprintf(dialog.message, sizeof dialog.message, "OpenXWA couldn't open the folder picker.");
				dialog.no_folder = false;
			}
		}
		const AeronUiOutput output = AeronUi_EndFrame(context);
		AeronUi_Submit(context);
		if (!Aeron_Present()) {
			snprintf(error, capacity, "OpenXWA couldn't draw the setup window.");
			break;
		}
		if (frame == SETUP_FRAME_CONTINUE) {
			outcome = XWA_SETUP_UI_CONTINUE;
			break;
		}
		if (frame == SETUP_FRAME_QUIT || (output.cancel_pressed && !picker_was_open)) {
			outcome = XWA_SETUP_UI_QUIT;
			break;
		}
		Aeron_WaitForNextFrame(16667);
	}
	if (Aeron_FatalErrorRequested()) {
		snprintf(error, capacity, "OpenXWA couldn't draw the setup window.");
		outcome = XWA_SETUP_UI_ERROR;
	} else if (Aeron_QuitRequested()) {
		outcome = XWA_SETUP_UI_QUIT;
	}
	AeronUiFilePicker_Destroy(dialog.picker);
	choice->update_check = dialog.update_check != 0;
	return outcome;
}
