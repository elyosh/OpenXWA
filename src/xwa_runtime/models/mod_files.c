#include "xwa_runtime/models/mod_files.h"

#include "aeron/aeron.h"
#include "aeron/log.h"
#include "xwa/assets/file_io.h"

#include <stdio.h>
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
static XwaModFileResult ModFiles_Open(const char* path, int allowEmpty, AeronConfigFile** out, char* message,
									  size_t messageSize) {
	AeronConfigError error;
	AeronConfigNodeType type;

	*out = NULL;
	memset(&error, 0, sizeof error);
	if (!AeronConfigFile_LoadYamlEx(Aeron_GetVfs(), AERON_VFS_ROOT_MOD, path, out, &error)) {
		*out = NULL;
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
		snprintf(message, messageSize, "The mod's file %s can't be used, because it isn't a map of settings.",
				 path);
		return XWA_MOD_FILE_FAILED;
	}
	return XWA_MOD_FILE_LOADED;
}

XwaModFileResult XwaModFiles_Load(const char* path, int allowEmpty, AeronConfigFile** out) {
	char message[1024];
	const XwaModFileResult result = ModFiles_Open(path, allowEmpty, out, message, sizeof message);

	if (result == XWA_MOD_FILE_FAILED) {
		ModFiles_Fatal(message);
	}
	return result;
}

int XwaModFiles_Check(const char* path, int allowEmpty, char* message, size_t messageSize) {
	AeronConfigFile* file = NULL;
	const XwaModFileResult result = ModFiles_Open(path, allowEmpty, &file, message, messageSize);

	AeronConfigFile_Destroy(file);
	return result != XWA_MOD_FILE_FAILED;
}
