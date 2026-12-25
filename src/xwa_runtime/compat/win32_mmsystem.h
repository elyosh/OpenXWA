#ifndef XWA_RUNTIME_COMPAT_WIN32_MMSYSTEM_H
#define XWA_RUNTIME_COMPAT_WIN32_MMSYSTEM_H

/* The Win32 timer functions. Only a few functions of the exe call timeGetTime
 * directly. The others call it through a stub of the linker, and their files
 * use the declaration in xwa/util/time.h. A file can't include both headers. */

typedef struct TIMECAPS {
	unsigned int wPeriodMin;
	unsigned int wPeriodMax;
} TIMECAPS;

#ifndef XWA_MODERN

#include <stdint.h>

typedef void(__stdcall* LPTIMECALLBACK)(unsigned int timerId, unsigned int msg, uintptr_t user, uintptr_t dw1,
										uintptr_t dw2);

__declspec(dllimport) unsigned int __stdcall timeBeginPeriod(unsigned int period);
__declspec(dllimport) unsigned int __stdcall timeEndPeriod(unsigned int period);
__declspec(dllimport) unsigned int __stdcall timeGetDevCaps(TIMECAPS* caps, unsigned int size);
__declspec(dllimport) uint32_t __stdcall timeGetTime(void);
__declspec(dllimport) unsigned int __stdcall timeKillEvent(unsigned int timerId);
__declspec(dllimport) unsigned int __stdcall timeSetEvent(unsigned int delay, unsigned int resolution,
														  LPTIMECALLBACK callback, uintptr_t user,
														  unsigned int eventFlags);

#endif

#endif /* XWA_RUNTIME_COMPAT_WIN32_MMSYSTEM_H */
