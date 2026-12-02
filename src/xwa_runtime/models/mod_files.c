#include "xwa_runtime/models/mod_files.h"

#include "aeron/aeron.h"
#include "aeron/log.h"
#include "xwa/assets/file_io.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Modern port module; no original counterpart. */

/* Stops the game with `message`. A game that is already stopping only logs
   it, so that one broken file that several modules read shows one
   message. */
static void ModFiles_Fatal(char* message) {
	if (File_HasFatalError()) {
		Aeron_LogError("xwa.models", "%s", message);
		return;
	}
	File_PrintFatalMessageAndExit(message, 1);
}

void XwaModFiles_Fatal(const char* path, int line, const char* message) {
	char text[1024];
	if (line > 0)
		snprintf(text, sizeof text, "The mod's file %s can't be used. Line %d: %s.", path, line, message);
	else
		snprintf(text, sizeof text, "The mod's file %s can't be used: %s.", path, message);
	ModFiles_Fatal(text);
}

/* Loads the mod file `path` into `*out`. If it can't be used, writes the reason into `message` and returns
   XWA_MOD_FILE_FAILED, without stopping the game. */
/* Reads the mod file `path` into `*bytes` (NULL for an empty file) and parses them. Returns 0 with the error
   in `error`, its code AERON_CONFIG_ERROR_NOT_FOUND when the mod has no such file. */
static int ModFiles_ReadAndParse(const char* path, AeronConfigFile** out, uint8_t** bytes, size_t* size,
								 AeronConfigError* error) {
	AeronVfs* vfs = Aeron_GetVfs();
	AeronFileInfo info;

	*bytes = NULL;
	*size = 0;
	if (!AeronVfs_ReadAll(vfs, AERON_VFS_ROOT_MOD, path, 0, bytes, size)) {
		*bytes = NULL;
		*size = 0;
		memset(&info, 0, sizeof info);
		if (!AeronVfs_Stat(vfs, AERON_VFS_ROOT_MOD, path, &info) || !info.exists) {
			error->code = AERON_CONFIG_ERROR_NOT_FOUND;
			return 0;
		}
		/* AeronVfs_ReadAll refuses an empty file */
		if (info.size != 0 || info.is_directory) {
			error->code = AERON_CONFIG_ERROR_IO;
			return 0;
		}
	}
	return AeronConfigFile_LoadYamlMemory(AERON_VFS_ROOT_MOD, path, *bytes ? (const void*)*bytes : "", *size,
										  out, error);
}

static XwaModFileResult ModFiles_Open(const char* path, int allowEmpty, AeronConfigFile** out, char* message,
									  size_t messageSize, uint8_t** bytes, size_t* size) {
	AeronConfigError error;
	AeronConfigNodeType type;
	int loaded;

	*out = NULL;
	memset(&error, 0, sizeof error);
	if (bytes) {
		loaded = ModFiles_ReadAndParse(path, out, bytes, size, &error);
	} else {
		loaded = AeronConfigFile_LoadYamlEx(Aeron_GetVfs(), AERON_VFS_ROOT_MOD, path, out, &error);
	}
	if (!loaded) {
		*out = NULL;
		if (bytes) {
			free(*bytes);
			*bytes = NULL;
			*size = 0;
		}
		if (error.code == AERON_CONFIG_ERROR_NOT_FOUND) {
			return XWA_MOD_FILE_MISSING;
		}
		if (!error.message[0]) {
			snprintf(message, messageSize, "The mod's file %s can't be read.", path);
		} else if (error.line > 0) {
			snprintf(message, messageSize, "The mod's file %s can't be read. Line %d: %s.", path, error.line,
					 error.message);
		} else {
			snprintf(message, messageSize, "The mod's file %s can't be read: %s.", path, error.message);
		}
		return XWA_MOD_FILE_FAILED;
	}
	type = AeronConfigNode_Type(AeronConfigFile_Root(*out));
	if (type != AERON_CONFIG_MAP && !(allowEmpty && type == AERON_CONFIG_NULL)) {
		AeronConfigFile_Destroy(*out);
		*out = NULL;
		if (bytes) {
			free(*bytes);
			*bytes = NULL;
			*size = 0;
		}
		snprintf(message, messageSize, "The mod's file %s can't be used, because it isn't a map of settings.",
				 path);
		return XWA_MOD_FILE_FAILED;
	}
	return XWA_MOD_FILE_LOADED;
}

XwaModFileResult XwaModFiles_Load(const char* path, int allowEmpty, AeronConfigFile** out) {
	char message[1024];
	const XwaModFileResult result = ModFiles_Open(path, allowEmpty, out, message, sizeof message, NULL, NULL);

	if (result == XWA_MOD_FILE_FAILED) {
		ModFiles_Fatal(message);
	}
	return result;
}

XwaModFileResult XwaModFiles_LoadWithBytes(const char* path, int allowEmpty, AeronConfigFile** out,
										   uint8_t** bytes, size_t* size) {
	char message[1024];
	const XwaModFileResult result =
		ModFiles_Open(path, allowEmpty, out, message, sizeof message, bytes, size);

	if (result == XWA_MOD_FILE_FAILED) {
		ModFiles_Fatal(message);
	}
	return result;
}

int XwaModFiles_Check(const char* path, int allowEmpty, char* message, size_t messageSize) {
	AeronConfigFile* file = NULL;
	const XwaModFileResult result = ModFiles_Open(path, allowEmpty, &file, message, messageSize, NULL, NULL);

	AeronConfigFile_Destroy(file);
	return result != XWA_MOD_FILE_FAILED;
}
