#ifndef XWA_APP_PILOT_NOTICE_UI_H
#define XWA_APP_PILOT_NOTICE_UI_H

/* This dialog tells the player that a mod now has its own pilots.
 *
 * A mod with its own campaign saves its pilots in its own folder
 * (xwa_runtime/config/pilot_folder.h). A player who used the mod before it
 * had the `campaign` key still has their pilot among the shared pilots, at
 * the top of the user folder. The notice says so before the game starts, and
 * has a button that opens the user folder, so the player can move the pilot's
 * file into the mod's folder.
 *
 * The game shows it when the mod's mod.yaml has `pilots_were_shared`, the
 * mod's pilot folder has no pilot, and there is at least one shared pilot. */

#include "ui.h"

#include <stddef.h>

typedef enum XwaPilotNoticeUiResult {
	XWA_PILOT_NOTICE_UI_ERROR,
	XWA_PILOT_NOTICE_UI_CONTINUE,
	XWA_PILOT_NOTICE_UI_QUIT,
} XwaPilotNoticeUiResult;

typedef struct XwaPilotNoticeUiDesc {
	const char* mod_name;
	/* `folder` is the mod's pilot folder in the user folder, such as
	   "saves/tftc-reimagined". */
	const char* folder;
	/* `pilot_files` lists the shared pilot files, separated by ", ". */
	const char* pilot_files;
} XwaPilotNoticeUiDesc;

/* Shows the notice in the game window until the player presses Continue or
 * quits. `error` is only set for XWA_PILOT_NOTICE_UI_ERROR. */
XwaPilotNoticeUiResult XwaPilotNoticeUi_Run(XwaAppUi* ui, const XwaPilotNoticeUiDesc* desc, char* error,
											size_t capacity);

#endif
