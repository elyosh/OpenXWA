#ifndef XWA_FRONTEND_FRONTEND_STATE_H
#define XWA_FRONTEND_FRONTEND_STATE_H

#include "aeron/compat/ddraw.h"
#include "aeron/compat/dsound.h"
#include "aeron/compat/mmsystem.h"
#include "xwa/audio/cd_audio.h"
#include "xwa/frontend/frontend_cursor.h"
#include "xwa/frontend/frontend_display.h"
#include "xwa/frontend/frontend_draw.h"
#include "xwa/frontend/frontend_image.h"
#include "xwa/frontend/frontend_input.h"
#include "xwa/frontend/frontend_rect.h"
#include "xwa/frontend/frontend_screen.h"
#include "xwa/frontend/frontend_sound.h"
#include "xwa/frontend/frontend_text.h"
#include "xwa/frontend/net_transport.h"
#include "xwa/net/net_types.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* All frontend state is in this one struct. FrontendDisplay_Init @ 0x53ED60 clears it
   with a single memset of 0xC6860 bytes. The original build packs structs to 1 byte. */
typedef struct FrontendGlobalState {
	unsigned char rleRowBuffer[FRONT_IMAGE_RLE_ROW_BUFFER_SIZE];
	ResourceEntry* resourceTable;
	int resourceCount;
	void* frontendDisplayLifecycleScratch;
	int mouseX;
	int mouseY;
	int cursorPrevDrawX;
	int cursorPrevDrawY;
	unsigned char cursorVisible;
	FrontendCursorBitmap cursorDefaultMask;
	unsigned char cursorDefaultSaveBuf[200];
	unsigned char* cursorMaskPixels;
	unsigned char* cursorSaveBuf;
	int cursorWidth;
	int cursorHeight;
	int cursorPrevDrawWidth;
	int cursorPrevDrawHeight;
	char cursorSpriteName[64];
	char cursorLabelText[256];
	unsigned char mouseLeftDown;
	unsigned char mouseRightDown;
	MouseClickLatch mouseClickLatch;
	int mouseInputGate;
	/* Joystick state for WinMM slots 0 and 1: set up by Joystick_InitDevices, updated by
	   Joystick_UpdateState. */
	unsigned int joyDeviceIds[2];
	unsigned char joystickInitFlags[2];
	unsigned char joystickPresent[2];
	unsigned char joystickHasPov[2];
	unsigned char joystickButtonCount[2];
	unsigned char joystickButtonHeld[64];
	unsigned char joystickButtonReleased[64];
	unsigned char joystickPovDirection[2];
	unsigned char joystickPreferredId;
	int joystickAxisX[2];
	int joystickAxisY[2];
	unsigned int joystickXMin[2];
	unsigned int joystickXMax[2];
	unsigned int joystickYMin[2];
	unsigned int joystickYMax[2];
	unsigned int joystickXCenter[2];
	unsigned int joystickYCenter[2];
	int joystickXNegativeScale[2];
	int joystickXPositiveScale[2];
	int joystickYNegativeScale[2];
	int joystickYPositiveScale[2];
	unsigned char keyState[256];
	unsigned char keyDownState[256];
	unsigned char charRingBuffer[1024];
	int charWriteIdx;
	int charReadIdx;
	uint8_t escapeCloseEnabled;
	DDSURFACEDESC backBufferDesc;
	uint8_t backBufferLocked;
	uint8_t presentFrameReady;
	int surfaceClearColor;
	int drawSurfacePitch;
	int backBufferPitch;
	int offscreenSurfacePitch;
	int frontSurfacePitch;
	int displayBpp;
	unsigned char pixelFormat555;
	unsigned char offscreenRestoreEnabled;
	unsigned char secondaryDirectDrawActive;
	unsigned char dirtyRectBlitEnabled;
	int presentBlitX;
	int presentBlitY;
	void* hWnd;
	unsigned int frontendDisplayWndProcMode;
	IDirectDraw* directDrawSecondary;
	IDirectDraw* directDrawPrimary;
	IDirectDraw* directDraw;
	IDirectDrawSurface* offscreenSurface;
	IDirectDrawSurface* primarySurface;
	IDirectDrawSurface* backBufferSurface;
	IDirectDrawSurface* frontSurface;
	IDirectDrawSurface* unusedFrontendSurfaceAlias;
	int appActive;
	int frontendDisplayReactivated;
	uint8_t unknownDisplayState_F6A[64];
	int clipMinX;
	int clipMaxX;
	int clipMinY;
	int clipMaxY;
	unsigned char* offscreenBackupBuffer;
	int restoreOffscreenOverlayAfterActivate;
	DisplayDriverEntry displayDriverTable[8];
	unsigned int displayDriverCount;
	XwaGuid displayDriverGuidStorage[8];
	unsigned int selectedDisplayDriver;
	FrontendRect dirtyRects[FRONTEND_DRAW_MAX_DIRTY_RECTS];
	int dirtyRectCount;
	int dirtyRectOverflow;
	IDirectDrawPalette* ddPalette;
	FrontendPaletteEntry displayPalette[256];
	uint8_t paletteNeedsSet;
	int textColorCodes[6];
	void* frontendDirectSound;
	IDirectSoundBuffer* frontendPrimarySoundBuffer;
	FrontendSoundBufferRecord* frontendSoundBuffers;
	FrontendSoundVoice* frontendSoundVoices;
	int frontendSoundBufferCount;
	int frontendActiveVoiceCount;
	int frontendSoundPlaySerial;
	MCIDEVICEID cdAudioMciDeviceId;
	int cdAudioCurrentTrack;
	int cdAudioTrackCount;
	int cdAudioPlaybackComplete;
	uint32_t cdAudioTrackEndTick;
	int cdAudioLoopCurrentTrack;
	int cdAudioSuspendRemainingMs;
	int cdAudioSuspendElapsedMs;
	uint32_t cdAudioResumeDueTick;
	CDAudioSuspendState cdAudioSuspendState;
	int cdAudioSavedAuxVolume;
	CDAudioTrackCache cdAudioTrackCache;
	BitmapFont fontSlots[10];
	BitmapFont* fontBySize[256];
	int glyphScratchTtl;
	int glyphScratchReload;
	uint16_t glyphScratchBuffer[65536];
	int (*modeInitFn)(void);
	FrontendScreenUpdateFn pendingScreenUpdateFn;
	FrontendRect pendingScreenRect;
	int screenStackTop;
	int screenCallbacksDirty;
	FrontendScreenState screenStates[FRONTEND_SCREEN_MAX_STACK];
	int glyphGradientBg;
	int savedGlyphGradientBg;
	int glyphGradientFgCached;
	int glyphGradientLut[32];
	int frameIntervalMs;
	int frameCounter;
	struct XwaDirectPlay4* netTempDirectPlay;
	void* netDirectPlay;
	struct XwaDirectPlay4* netUnusedComInterface;
	void* netDirectPlayAddressFactory;
	uint8_t unknownNetState_2B375[4];
	XwaGuid netAppGuid;
	XwaGuid netJoinedSessionGuid;
	int netHostPlayerId;
	int netGroupDplayId;
	int netIsHost;
	int netPlayerCount;
	int netReadyPlayerLeftThisFrame;
	char netSessionName[32];
	NetPlayerInfo netPlayers[32];
	NetPlayerInfo netRuntimeLocalPlayer;
	uint32_t netRuntimeBroadcastSeqCounter;
	NetPendingPayload netRuntimeBroadcastPendingPayload;
	uint32_t netRuntimeGroupSeqCounter;
	NetPendingPayload netRuntimeGroupPendingPayload;
	uint8_t unknownNetState_2BD0D[8]; /* the last 4 bytes are frontendPostResetMarker in XvT */
	int32_t netReliableRetryLongTimeoutMode;
	NetQueuedPacket netRuntimeRecvQueue[1024];
	int32_t netRuntimeRecvQueueWriteIndex;
	int32_t netRuntimeRecvQueueReadIndex;
	int32_t netRuntimeRecvQueueCount;
	NetQueuedPacket netRuntimeRecvHistory[128];
	int netRuntimeRecvHistoryCount;
	NetQueuedPacket netRuntimeRecvScratchPacket;
	NetReliablePeerSlot netRuntimeReliablePeerSlots[41]; /* only the first 40 are used */
	uint32_t netSequenceCount;
	NetQueuedPacket* netExportRecvQueuePtr;
	int netExportRecvQueueHighWater;
	char netModemDeviceNames[1024];
	uint8_t netModemDeviceCount;
	uint8_t netSelectedModemDeviceIndex;
	unsigned short networkPort;
	uint8_t netSerialPortSettings[5];
	int* uiStringOffsets;
	char* uiStringData;
	int uiStringCount;
	int uiStringCapacity;
	unsigned char installDriveLetter;
	unsigned char cdDriveLetter;
	char installPath[256];
	char startupParentPath[256];
	uint8_t unknownState_C6858[8];
} FrontendGlobalState;

#ifndef XWA_MODERN
typedef char xwa_frontend_global_state_size[(sizeof(FrontendGlobalState) == 0xC6860) ? 1 : -1];
#endif

extern FrontendGlobalState g_frontState;

#ifdef __cplusplus
}
#endif

#endif
