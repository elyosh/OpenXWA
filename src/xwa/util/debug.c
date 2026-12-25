#include "xwa/util/debug.h"

#ifdef XWA_MODERN
// FUNCTION: XWA 0x50A490
int DebugPrintf(const char* format, ...) {
	(void)format;
	return 0;
}
#else
/* A bare `ret`: std3D callers read whatever the call leaves in eax. */
// FUNCTION: XWA 0x50A490
int DebugPrintf() {}
#endif

// GLOBAL: XWA 0x8D5758
int (*DebugPrintfChannel)(int channelFlags, const char* format, ...);
