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

int CDAudio_CloseDevice(void);
int CDAudio_SuspendPlayback(void);
int CDAudio_RequestResumePlayback(void);

#ifdef __cplusplus
}
#endif

#endif
