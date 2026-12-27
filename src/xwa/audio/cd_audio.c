#include "xwa/audio/cd_audio.h"

#include "xwa/frontend/frontend_state.h"

// FUNCTION: XWA 0x55D5B0
int CDAudio_CloseDevice(void) {
	/* TODO: Reimplement CDAudio_CloseDevice @ 0x55D5B0. */
	return 0;
}

// FUNCTION: XWA 0x55D720
int CDAudio_EnableLoopCurrentTrack(void) {
	g_frontState.cdAudioLoopCurrentTrack = 1;
	return 1;
}

// FUNCTION: XWA 0x55D730
int CDAudio_SuspendPlayback(void) {
	/* TODO: Reimplement CDAudio_SuspendPlayback @ 0x55D730. */
	return 0;
}

// FUNCTION: XWA 0x55D7D0
int CDAudio_RequestResumePlayback(void) {
	/* TODO: Reimplement CDAudio_RequestResumePlayback @ 0x55D7D0. */
	return 1;
}
