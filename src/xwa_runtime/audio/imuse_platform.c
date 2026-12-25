#include "xwa_runtime/audio/imuse_platform.h"

#include "aeron/sync.h"
#include "aeron/time.h"

#include <stddef.h>

void ImPlatformCsInit(ImCriticalSection* critSec) { critSec->mutex = Aeron_MutexCreate(); }

void ImPlatformCsEnter(ImCriticalSection* critSec) { Aeron_MutexLock((AeronMutex*)critSec->mutex); }

void ImPlatformCsLeave(ImCriticalSection* critSec) { Aeron_MutexUnlock((AeronMutex*)critSec->mutex); }

void ImPlatformCsDelete(ImCriticalSection* critSec) {
	Aeron_MutexDestroy((AeronMutex*)critSec->mutex);
	critSec->mutex = NULL;
}

int ImCloseHandle(void* handle) {
	(void)handle;
	return 1;
}

/* Resolves to uPeriod = 50 in ImWaveOutStart, hence uDelay = 20 ms. */
int ImTimeGetDevCaps(ImTimeCaps* caps, unsigned int size) {
	(void)size;
	caps->wPeriodMin = 1;
	caps->wPeriodMax = 100;
	return 0;
}

/* Aeron timers are already high resolution; no global timer period to adjust. */
unsigned int ImTimeBeginPeriod(unsigned int period) {
	(void)period;
	return 0;
}

unsigned int ImTimeEndPeriod(unsigned int period) {
	(void)period;
	return 0;
}

/* iMUSE installs a single timer, and ImTimerCallback ignores every argument, so
   the ids are passed as zero. */
static ImPlatformTimerFn g_imTimerCallback;

static void ImTimerTrampoline(void* user) {
	(void)user;
	if (g_imTimerCallback) {
		g_imTimerCallback(0, 0, 15, 0, 0);
	}
}

unsigned int ImTimeSetEvent(unsigned int delay, unsigned int resolution, ImPlatformTimerFn callback,
							uintptr_t user, unsigned int eventFlags) {
	(void)resolution;
	(void)user;
	(void)eventFlags;
	g_imTimerCallback = callback;
	return (unsigned int)Aeron_TimerCreate(delay, ImTimerTrampoline, NULL);
}

unsigned int ImTimeKillEvent(unsigned int timerId) {
	Aeron_TimerDestroy((AeronTimer)timerId);
	return 0;
}

unsigned int ImTimeGetTime(void) { return (unsigned int)(Aeron_NowUs() / 1000u); }
