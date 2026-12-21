#include "xwa_runtime/config/pilot_folder.h"

#include "aeron/aeron.h"
#include "aeron/log.h"
#include "aeron/vfs.h"
#include "xwa/frontend/mission_setup.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PILOT_FOLDER_SAVES "saves"
#define PILOT_FOLDER_LAST_PILOT "lastpilot.txt"

/* These are "" for the shared pilots. `s_folder` is saves/<campaign>. */
static char s_campaign[XWA_PILOT_FOLDER_CAMPAIGN_MAX + 1];
static char s_folder[sizeof PILOT_FOLDER_SAVES + 1 + XWA_PILOT_FOLDER_CAMPAIGN_MAX];
static char s_modName[256];
/* XwaPilotFolder_File returns this buffer. */
static char s_file[sizeof s_folder + 1 + 256];

typedef struct PilotFiles {
	char** names;
	int64_t* sizes;
	size_t count;
} PilotFiles;

static int pilot_files_add(void* userdata, const AeronVfsEntry* entry) {
	PilotFiles* files = (PilotFiles*)userdata;
	char** names = (char**)realloc(files->names, (files->count + 1) * sizeof *names);
	int64_t* sizes;
	char* name;

	if (!names) {
		return 0;
	}
	files->names = names;
	sizes = (int64_t*)realloc(files->sizes, (files->count + 1) * sizeof *sizes);
	if (!sizes) {
		return 0;
	}
	files->sizes = sizes;
	name = (char*)malloc(strlen(entry->name) + 1);
	if (!name) {
		return 0;
	}
	strcpy(name, entry->name);
	files->names[files->count] = name;
	files->sizes[files->count] = entry->size;
	++files->count;
	return 1;
}

static void pilot_files_free(PilotFiles* files) {
	for (size_t i = 0; i < files->count; ++i) {
		free(files->names[i]);
	}
	free(files->names);
	free(files->sizes);
	memset(files, 0, sizeof *files);
}

/* Lists the .plt files of `folder` in the user folder, in the order of the
 * game's file lists (FrontendFileList_InsertNodeSorted). */
static void pilot_files_list(const char* folder, PilotFiles* files) {
	memset(files, 0, sizeof *files);
	AeronVfs_Glob(Aeron_GetVfs(), AERON_VFS_ROOT_USER, folder, "*.plt",
				  AERON_VFS_GLOB_FILES | AERON_VFS_GLOB_CASE_INSENSITIVE, pilot_files_add, files);
	for (size_t i = 1; i < files->count; ++i) {
		char* name = files->names[i];
		const int64_t size = files->sizes[i];
		size_t j = i;

		for (; j > 0 && strcmp(name, files->names[j - 1]) < 0; --j) {
			files->names[j] = files->names[j - 1];
			files->sizes[j] = files->sizes[j - 1];
		}
		files->names[j] = name;
		files->sizes[j] = size;
	}
}

int XwaPilotFolder_ValidCampaign(const char* campaign) {
	size_t length;

	if (!campaign) {
		return 0;
	}
	length = strlen(campaign);
	if (length < 1 || length > XWA_PILOT_FOLDER_CAMPAIGN_MAX) {
		return 0;
	}
	for (size_t i = 0; i < length; ++i) {
		const char c = campaign[i];

		if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9') && c != '-') {
			return 0;
		}
	}
	return 1;
}

int XwaPilotFolder_Configure(const char* campaign, const char* modName) {
	s_campaign[0] = '\0';
	s_folder[0] = '\0';
	s_modName[0] = '\0';
	if (!campaign || !campaign[0]) {
		return 1;
	}
	if (!XwaPilotFolder_ValidCampaign(campaign)) {
		Aeron_LogError("xwa.pilot", "'%s' can't be used as a campaign name", campaign);
		return 0;
	}
	snprintf(s_folder, sizeof s_folder, PILOT_FOLDER_SAVES "/%s", campaign);
	if (!AeronVfs_CreateDirectory(Aeron_GetVfs(), AERON_VFS_ROOT_USER, s_folder)) {
		Aeron_LogError("xwa.pilot", "Failed to create the folder %s in the user folder", s_folder);
		s_folder[0] = '\0';
		return 0;
	}
	snprintf(s_campaign, sizeof s_campaign, "%s", campaign);
	snprintf(s_modName, sizeof s_modName, "%s", modName ? modName : "");
	return 1;
}

int XwaPilotFolder_IsOwn(void) { return s_campaign[0] != '\0'; }

const char* XwaPilotFolder_Folder(void) { return s_folder; }

const char* XwaPilotFolder_ModName(void) { return s_modName; }

const char* XwaPilotFolder_File(const char* name) {
	if (!s_campaign[0] || !name) {
		return name;
	}
	snprintf(s_file, sizeof s_file, "%s/%s", s_folder, name);
	return s_file;
}

/* Reads the pilot's name from the start of pilot file `fileName` of the
 * campaign's folder. Returns 0 when the file isn't a pilot file. */
static int pilot_folder_read_name(const char* fileName, int64_t fileSize, char* name, size_t size) {
	char stored[sizeof(((PilotData*)0)->name)];
	char path[sizeof s_file];
	AeronFile* file = NULL;
	size_t read = 0;
	int ok;

	if (fileSize < (int64_t)sizeof(PilotData)) {
		return 0;
	}
	snprintf(path, sizeof path, "%s/%s", s_folder, fileName);
	if (!AeronVfs_Open(Aeron_GetVfs(), AERON_VFS_ROOT_USER, path, AERON_VFS_READ, &file)) {
		return 0;
	}
	ok = AeronVfs_Read(file, stored, sizeof stored, &read) && read == sizeof stored;
	AeronVfs_Close(file);
	if (!ok || !stored[0] || !memchr(stored, '\0', sizeof stored)) {
		return 0;
	}
	snprintf(name, size, "%s", stored);
	return 1;
}

void XwaPilotFolder_ReadLastPilot(char* name, size_t size) {
	char path[sizeof s_file];
	char line[64];
	AeronFile* file = NULL;
	PilotFiles files;

	if (!name || !size) {
		return;
	}
	name[0] = '\0';
	if (!s_campaign[0]) {
		return;
	}
	snprintf(path, sizeof path, "%s/" PILOT_FOLDER_LAST_PILOT, s_folder);
	if (AeronVfs_Open(Aeron_GetVfs(), AERON_VFS_ROOT_USER, path, AERON_VFS_READ, &file)) {
		size_t read = 0;

		AeronVfs_Read(file, line, sizeof line - 1, &read);
		AeronVfs_Close(file);
		line[read] = '\0';
		line[strcspn(line, "\r\n")] = '\0';
		if (line[0]) {
			snprintf(name, size, "%s", line);
			return;
		}
	}
	pilot_files_list(s_folder, &files);
	for (size_t i = 0; i < files.count; ++i) {
		if (pilot_folder_read_name(files.names[i], files.sizes[i], name, size)) {
			Aeron_LogInfo("xwa.pilot", "%s has no " PILOT_FOLDER_LAST_PILOT ", so the pilot of %s is loaded",
						  s_folder, files.names[i]);
			break;
		}
	}
	pilot_files_free(&files);
}

void XwaPilotFolder_WriteLastPilot(const char* name) {
	char path[sizeof s_file];
	char line[64];
	int length;

	if (!s_campaign[0] || !name || !name[0]) {
		return;
	}
	snprintf(path, sizeof path, "%s/" PILOT_FOLDER_LAST_PILOT, s_folder);
	length = snprintf(line, sizeof line, "%s\n", name);
	if (length < 0 || (size_t)length >= sizeof line ||
		!AeronVfs_WriteAllAtomic(Aeron_GetVfs(), AERON_VFS_ROOT_USER, path, line, (size_t)length)) {
		Aeron_LogError("xwa.pilot", "Failed to write %s in the user folder", path);
	}
}

int XwaPilotFolder_HasPilots(void) {
	PilotFiles files;
	int found;

	if (!s_campaign[0]) {
		return 0;
	}
	pilot_files_list(s_folder, &files);
	found = files.count > 0;
	pilot_files_free(&files);
	return found;
}

int XwaPilotFolder_ListShared(char* names, size_t size) {
	PilotFiles files;
	size_t used = 0;
	int count;

	pilot_files_list(".", &files);
	if (names && size) {
		names[0] = '\0';
		for (size_t i = 0; i < files.count; ++i) {
			/* Keeps room for ", ..." after each name but the last. */
			const size_t reserve = i + 1 < files.count ? sizeof ", ..." : 1;
			const size_t length = strlen(files.names[i]) + (i ? 2 : 0);

			if (used + length + reserve > size) {
				snprintf(names + used, size - used, "%s", i ? ", ..." : "...");
				break;
			}
			used += (size_t)snprintf(names + used, size - used, "%s%s", i ? ", " : "", files.names[i]);
		}
	}
	count = (int)files.count;
	pilot_files_free(&files);
	return count;
}
