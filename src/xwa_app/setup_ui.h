#ifndef XWA_APP_SETUP_UI_H
#define XWA_APP_SETUP_UI_H

/* The setup dialog: the window that asks for the game folder before the game
 * starts. It shows at the first start, and when the saved game folder can't
 * be used any more. At the first start it also asks whether to check for
 * updates, and tells the player about the XWAU and TFTC mods. */

#include "install_paths.h"
#include "ui.h"

#include <stdbool.h>
#include <stddef.h>

typedef enum XwaSetupUiResult {
	XWA_SETUP_UI_ERROR,
	/* The player chose a game folder that passed the check. */
	XWA_SETUP_UI_CONTINUE,
	XWA_SETUP_UI_QUIT,
} XwaSetupUiResult;

typedef struct XwaSetupUiDesc {
	/* The saved game folder, which failed the check, or "" at the first
	   start. */
	const char* saved_game_data;
	/* Ask whether to check for updates at startup. */
	bool ask_update_check;
} XwaSetupUiDesc;

typedef struct XwaSetupUiChoice {
	char game_data[XWA_INSTALL_PATH_CAPACITY];
	/* The player's answer, when `ask_update_check` was set. */
	bool update_check;
} XwaSetupUiChoice;

/* Shows the dialog in the game window until the player presses Continue or
 * quits. The asset root is then the chosen folder. `error` is only set for
 * XWA_SETUP_UI_ERROR. */
XwaSetupUiResult XwaSetupUi_Run(XwaAppUi* ui, const XwaSetupUiDesc* desc, XwaSetupUiChoice* choice,
								char* error, size_t capacity);

#endif
