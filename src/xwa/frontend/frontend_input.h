#ifndef XWA_FRONTEND_FRONTEND_INPUT_H
#define XWA_FRONTEND_FRONTEND_INPUT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Per-frame mouse click latches, one byte per event, packed at 0x9F6884.
// Set when the matching button event fires, read by the FrontendMouse_Get*
// accessors, and cleared each frame.
typedef struct {
	unsigned char leftClick;
	unsigned char rightClick;
	unsigned char leftDblClick;
	unsigned char rightDblClick;
} MouseClickLatch;

extern int g_joystickDetectionCached;
extern int g_joystickDetectionProbeInProgress;
extern int g_joystickActive;
extern int g_joyDeviceIndex;
extern int g_joyCalibrated[2];
extern unsigned int g_joyDeviceId[2];

int FrontendMouse_SetInputGate(int gateId);
int FrontendMouse_ClearInputGate(void);
int FrontendMouse_GetLeftDown(void);
int FrontendMouse_GetRightDown(void);
int FrontendMouse_GetLeftClick(void);
int FrontendMouse_GetRightClick(void);
int FrontendMouse_GetLeftClickFor(int gateId);
int FrontendMouse_GetRightClickFor(int gateId);
int FrontendMouse_IsGateOwner(int gateId);
int FrontendMouse_IsGateOpen(void);
int FrontendMouse_ClearClicks(void);
int FrontendMouse_GetLeftDblClick(void);
int FrontendMouse_GetRightDblClick(void);
char Keyboard_PeekChar(void);
char Keyboard_DequeueChar(void);
int Keyboard_DiscardChar(void);
int Keyboard_FlushCharBuffer(void);
int Keyboard_BufferContains(char ch);
int Keyboard_IsKeyDown(unsigned char virtualKey);
int Joystick_InitDevices(void);
unsigned int Joystick_GetDeviceId(int joySlot);
void Joystick_UpdateState(int joySlot);
int Joystick_GetCount(void);
int Joystick_GetButtonCount(int joySlot);
int Joystick_HasPov(int joySlot);
int Joystick_GetPovDirection(int joySlot);
int Joystick_GetFirstPressedButton(int joySlot);
void Joystick_PollRawAxes(int deviceId, int* pAxisX, int* pAxisY, int* pAxisZ, int* pAxisR, int* pButtons);
int Input_DetectActiveJoystick(void);
int Joystick_PollRawAxesIfEnabled(int* pAxisX, int* pAxisY, int* pAxisZ, int* pAxisR, int unused);

#ifdef __cplusplus
}
#endif

#endif
