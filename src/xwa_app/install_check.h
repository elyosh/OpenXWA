#ifndef XWA_APP_INSTALL_CHECK_H
#define XWA_APP_INSTALL_CHECK_H

#include "aeron/vfs.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* What the check of a game folder found. */
typedef enum XwaInstallCheck {
	XWA_INSTALL_OK,
	/* The folder doesn't exist or can't be read. Its drive may not be
	   connected. Also a path that is too long. */
	XWA_INSTALL_NO_FOLDER,
	/* A file that the game needs is missing. */
	XWA_INSTALL_NOT_THE_GAME,
	/* A plain copy of the CDs: the files of its ALLIANCE folder aren't at
	   the top. */
	XWA_INSTALL_CD_COPY,
	/* The game, with XWAU, TFTC or hooks installed in it. */
	XWA_INSTALL_MODDED,
} XwaInstallCheck;

/* Sets the asset root to `candidate` and checks that it is a game folder.
 *
 * A game folder is an installed game: the contents of the CD's ALLIANCE
 * folder at the top, with the data folders of the CDs (FLIGHTMODELS,
 * MISSIONS, MOVIES, RESDATA, WAVE). The GOG and Steam versions have this
 * layout.
 *
 * A folder with XWAU, TFTC or hooks installed is refused: the game doesn't
 * work correctly on their files. The Mods tab imports them instead.
 *
 * On XWA_INSTALL_OK, `normalized` gets the folder. Otherwise `error` gets a
 * message for the player that makes sense on its own. */
XwaInstallCheck XwaInstall_CheckGameData(AeronVfs* vfs, const char* candidate, char* normalized,
										 size_t normalized_capacity, char* error, size_t error_size);

/* XwaInstall_CheckGameData, for a caller that only needs to know whether the
 * folder passed. */
int XwaInstall_ValidateGameData(AeronVfs* vfs, const char* candidate, char* normalized,
								size_t normalized_capacity, char* error, size_t error_size);

#ifdef __cplusplus
}
#endif

#endif
