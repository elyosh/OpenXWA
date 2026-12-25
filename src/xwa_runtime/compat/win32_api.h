#ifndef XWA_RUNTIME_COMPAT_WIN32_API_H
#define XWA_RUNTIME_COMPAT_WIN32_API_H

/* Win32 functions that the exe imports. Only the matching build calls them. */
#ifndef XWA_MODERN

#include <stdint.h>

typedef struct MEMORYSTATUS {
	uint32_t dwLength;
	uint32_t dwMemoryLoad;
	uint32_t dwTotalPhys;
	uint32_t dwAvailPhys;
	uint32_t dwTotalPageFile;
	uint32_t dwAvailPageFile;
	uint32_t dwTotalVirtual;
	uint32_t dwAvailVirtual;
} MEMORYSTATUS;

__declspec(dllimport) void __stdcall GlobalMemoryStatus(MEMORYSTATUS* status);

#endif

#endif /* XWA_RUNTIME_COMPAT_WIN32_API_H */
