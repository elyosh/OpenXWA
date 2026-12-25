#ifndef XWA_AUDIO_CD_AUDIO_H
#define XWA_AUDIO_CD_AUDIO_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct CDAudioTrackCache {
	unsigned int currentAuxVolume;
	unsigned int trackEndMsfByTrack[40];
} CDAudioTrackCache;

typedef enum CDAudioSuspendState {
	CDAudio_NotSuspended = 0,
	CDAudio_Suspended = 1,
	CDAudio_ResumePending = 2,
} CDAudioSuspendState;

#ifndef XWA_MODERN
/* 0x55D4C0. Not written yet. The port doesn't play CD audio. */
int CDAudio_PlayTrackFromTime(unsigned int trackNumber, unsigned int startMinute, unsigned int startSecond);
#endif
int CDAudio_CloseDevice(void);
int CDAudio_EnableLoopCurrentTrack(void);
int CDAudio_SuspendPlayback(void);
int CDAudio_RequestResumePlayback(void);

#ifdef __cplusplus
}
#endif

#endif
