#include "xwa/util/win32.h"

#include "xwa_runtime/compat/win32_api.h"

#include <string.h>

// FUNCTION: XWA 0x50DCA0
int Win32_CreateProcessFromCommandLine(char* commandLine) {
#ifdef XWA_MODERN
	(void)commandLine;
	return 0;
#else
	STARTUPINFOA startupInfo;
	PROCESS_INFORMATION processInformation;

	memset(&startupInfo, 0, sizeof(startupInfo));
	startupInfo.cb = sizeof(startupInfo);
	startupInfo.lpReserved = NULL;
	startupInfo.lpReserved2 = NULL;
	startupInfo.cbReserved2 = 0;
	startupInfo.lpDesktop = NULL;
	startupInfo.dwFlags = 0;
	return CreateProcessA(NULL, commandLine, NULL, NULL, 0, 0, NULL, NULL, &startupInfo, &processInformation);
#endif
}
