#include "xwa_runtime/runtime/fatal_error.h"

#include "aeron/aeron.h"
#include "aeron/log.h"
#include "xwa/assets/file_io.h"
#include "xwa/frontend/mission_setup.h"

#include "xwa_runtime/text/text_overrides.h"

#include <stddef.h>
#include <stdio.h>

int g_fileFatalErrorPending;
int g_fileFatalExitCode;

void File_PrintFatalMessageAndExit(char* message, int exitCode) {
	char utf8[1024];

	XwaText_ToUtf8(message != NULL ? message : "", utf8, sizeof utf8);
	Aeron_LogInfo("xwa.file", "%s", utf8);
	Aeron_FatalError("OpenXWA", utf8);
	g_fileFatalExitCode = exitCode;
	g_fileFatalErrorPending = 1;
}

void XwaFatalError_ReportMissingMission(int missionDirectoryId, int listMissing) {
	char message[512];

	if (listMissing) {
		Aeron_LogError("xwa.frontend",
					   "Cannot load current frontend mission: mission list for directory %d is missing",
					   missionDirectoryId);
	} else {
		Aeron_LogError("xwa.frontend",
					   "Cannot load current frontend mission: mission id %d not found in directory %d",
					   g_pilotData.missionDescriptionIds[missionDirectoryId], missionDirectoryId);
	}
	snprintf(message, sizeof(message),
			 "Cannot load the pilot's current mission.\n\n%s\\mission.lst %s.\n\n"
			 "The pilot file may come from the original game or from a mod with different missions. "
			 "Use this pilot with the mod it was created with, or create a new pilot.",
			 g_campaignDirNames[missionDirectoryId],
			 listMissing ? "is missing or empty" : "doesn't list the mission that the pilot file selects");
	Aeron_RequestFatalError("OpenXWA", message);
}
