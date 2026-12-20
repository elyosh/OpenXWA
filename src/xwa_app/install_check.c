#include "install_check.h"

#include "aeron/log.h"

#include <stdio.h>
#include <string.h>

static XwaInstallCheck install_check_fail(XwaInstallCheck result, char* error, size_t error_size,
										  const char* message) {
	if (error && error_size) {
		snprintf(error, error_size, "%s", message);
	}
	return result;
}

static int install_check_required_files(AeronVfs* vfs, const char** missing) {
	/* The installed layout: the contents of the CD's ALLIANCE folder at the
	   top, as the original installer put them. RESDATA.TXT comes from that
	   folder. The movie and sound files are only on CD 1 and CD 2, so a copy
	   of one disc doesn't pass. */
	static const char* required[] = {
		"RESDATA.TXT",         "FLIGHTMODELS/SPACECRAFT0.LST", "MISSIONS/MISSION.LST",
		"MOVIES/PROLOGUE.SNM", "MOVIES/BATTLE1.SNM",           "WAVE/FRONTEND/B1M1/N010101.WAV",
	};
	size_t i;

	for (i = 0; i < sizeof required / sizeof required[0]; ++i) {
		if (!AeronVfs_Exists(vfs, AERON_VFS_ROOT_ASSET, required[i])) {
			*missing = required[i];
			return 0;
		}
	}
	return 1;
}

XwaInstallCheck XwaInstall_CheckGameData(AeronVfs* vfs, const char* candidate, char* normalized,
										 size_t normalized_capacity, char* error, size_t error_size) {
	const char* missing = NULL;
	AeronFileInfo info;

	if (!vfs || !candidate || !candidate[0] || !normalized) {
		return install_check_fail(XWA_INSTALL_NO_FOLDER, error, error_size,
								  "OpenXWA can't open this folder.");
	}
	if (strlen(candidate) >= normalized_capacity) {
		return install_check_fail(XWA_INSTALL_NO_FOLDER, error, error_size,
								  "This folder's path is too long.");
	}
	if (!AeronVfs_SetRoot(vfs, AERON_VFS_ROOT_ASSET, candidate) ||
		!AeronVfs_SetRootOptions(vfs, AERON_VFS_ROOT_ASSET, AERON_VFS_ROOT_OPTION_CASE_INSENSITIVE_LOOKUP) ||
		!AeronVfs_Stat(vfs, AERON_VFS_ROOT_ASSET, ".", &info) || !info.is_directory) {
		return install_check_fail(XWA_INSTALL_NO_FOLDER, error, error_size,
								  "OpenXWA can't open this folder.");
	}
	if (!install_check_required_files(vfs, &missing)) {
		/* The message doesn't name the file: the check looks for a few files
		   out of the thousands that the game needs. */
		Aeron_LogInfo("xwa.config", "%s isn't a game folder: it has no %s", candidate, missing);
		/* A plain copy of the CDs keeps the installed files in ALLIANCE. */
		if (AeronVfs_Exists(vfs, AERON_VFS_ROOT_ASSET, "ALLIANCE/RESDATA.TXT")) {
			return install_check_fail(
				XWA_INSTALL_CD_COPY, error, error_size,
				"This is a copy of the CDs. Copy the contents of its ALLIANCE folder into it.");
		}
		return install_check_fail(XWA_INSTALL_NOT_THE_GAME, error, error_size,
								  "This isn't a valid X-Wing Alliance folder.");
	}
	/* What the mod importer takes for an XWAU installation, so a folder is
	   either the game folder or something to import. */
	if (AeronVfs_Exists(vfs, AERON_VFS_ROOT_ASSET, "Hooks.ini") ||
		AeronVfs_Exists(vfs, AERON_VFS_ROOT_ASSET, "XWAUVersion.txt")) {
		return install_check_fail(
			XWA_INSTALL_MODDED, error, error_size,
			"XWAU or TFTC is installed in this folder. Choose a folder with the unmodified game, then "
			"import the mod in OpenXWA Options, on the Mods tab.");
	}
	if (normalized != candidate) {
		snprintf(normalized, normalized_capacity, "%s", candidate);
	}
	return XWA_INSTALL_OK;
}

int XwaInstall_ValidateGameData(AeronVfs* vfs, const char* candidate, char* normalized,
								size_t normalized_capacity, char* error, size_t error_size) {
	return XwaInstall_CheckGameData(vfs, candidate, normalized, normalized_capacity, error, error_size) ==
		   XWA_INSTALL_OK;
}
