#include "xwa_runtime/runtime/fatal_error.h"

#include "aeron/log.h"

#include "xwa/assets/file_io.h"

#include "xwa_runtime/text/text_overrides.h"

#include <stddef.h>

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
