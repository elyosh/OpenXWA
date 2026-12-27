#ifndef XWA_RUNTIME_AUDIO_IMUSE_PLATFORM_H
#define XWA_RUNTIME_AUDIO_IMUSE_PLATFORM_H

/* Threads, locks and timers for the recovered iMUSE code. The original calls
 * Win32 for these; the modern build uses Aeron. The game thread and the iMUSE
 * timer thread share a few globals: the modern build must use the IM_ATOMIC_*
 * macros for every access to them. The original has plain reads and writes. */

#include "xwa/audio/imuse/imuse.h"
#include "xwa_runtime/compat/win32_mmsystem.h"

#ifdef XWA_MODERN
#include "aeron/sync.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*ImPlatformTimerFn)(unsigned int timerId, unsigned int msg, uintptr_t user, uintptr_t dw1,
								  uintptr_t dw2);

/* Used for the wave, nav and mcmp critical sections. Enter and Leave do nothing
 * on a section that was not initialized. */
void ImPlatformCsInit(ImCriticalSection* critSec);
void ImPlatformCsEnter(ImCriticalSection* critSec);
void ImPlatformCsLeave(ImCriticalSection* critSec);
void ImPlatformCsDelete(ImCriticalSection* critSec);

int ImCloseHandle(void* handle);
int ImTimeGetDevCaps(TIMECAPS* caps, unsigned int size);
unsigned int ImTimeBeginPeriod(unsigned int period);
unsigned int ImTimeEndPeriod(unsigned int period);
unsigned int ImTimeSetEvent(unsigned int delay, unsigned int resolution, ImPlatformTimerFn callback,
							uintptr_t user, unsigned int eventFlags);
unsigned int ImTimeKillEvent(unsigned int timerId);
unsigned int ImTimeGetTime(void);

/* The recovered code calls these by their Win32 names. */
#define InitializeCriticalSection ImPlatformCsInit
#define EnterCriticalSection ImPlatformCsEnter
#define LeaveCriticalSection ImPlatformCsLeave
#define DeleteCriticalSection ImPlatformCsDelete
#define CloseHandle ImCloseHandle
#define timeBeginPeriod ImTimeBeginPeriod
#define timeEndPeriod ImTimeEndPeriod
#define timeGetDevCaps ImTimeGetDevCaps
#define timeGetTime ImTimeGetTime
#define timeKillEvent ImTimeKillEvent
#define timeSetEvent ImTimeSetEvent

#define IM_ATOMIC_LOAD(v) Aeron_AtomicLoad((int*)&(v))
#define IM_ATOMIC_STORE(v, x) Aeron_AtomicStore((int*)&(v), (int)(x))
#define IM_ATOMIC_INC(v) ((void)Aeron_AtomicAdd((int*)&(v), 1))
#define IM_ATOMIC_DEC(v) ((void)Aeron_AtomicAdd((int*)&(v), -1))

#ifdef __cplusplus
}
#endif
#else
__declspec(dllimport) void __stdcall InitializeCriticalSection(ImCriticalSection* critSec);
__declspec(dllimport) void __stdcall EnterCriticalSection(ImCriticalSection* critSec);
__declspec(dllimport) void __stdcall LeaveCriticalSection(ImCriticalSection* critSec);
__declspec(dllimport) void __stdcall DeleteCriticalSection(ImCriticalSection* critSec);
__declspec(dllimport) int __stdcall CloseHandle(void* handle);

#define IM_ATOMIC_LOAD(v) (v)
#define IM_ATOMIC_STORE(v, x) ((void)((v) = (x)))
#define IM_ATOMIC_INC(v) ((void)++(v))
#define IM_ATOMIC_DEC(v) ((void)--(v))
#endif

#endif
