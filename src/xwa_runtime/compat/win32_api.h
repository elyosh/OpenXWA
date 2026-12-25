#ifndef XWA_RUNTIME_COMPAT_WIN32_API_H
#define XWA_RUNTIME_COMPAT_WIN32_API_H

/* Win32 functions that the exe imports. The matching build calls the real
 * imports, like the exe. The port has its own versions in win32_api.c. They have
 * other names, so that they can't clash with the real functions when the port is
 * built for Windows.
 * The timer functions are in win32_mmsystem.h. frontend_text.c and
 * sprite_resource.c declare the GDI and file functions that only they call. */

#include <stdint.h>

#ifndef XWA_MODERN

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

typedef struct MSG {
	void* hwnd;
	uint32_t message;
	uint32_t wParam;
	int32_t lParam;
	uint32_t time;
	int32_t x;
	int32_t y;
} MSG;

typedef struct SYSTEMTIME {
	uint16_t wYear;
	uint16_t wMonth;
	uint16_t wDayOfWeek;
	uint16_t wDay;
	uint16_t wHour;
	uint16_t wMinute;
	uint16_t wSecond;
	uint16_t wMilliseconds;
} SYSTEMTIME;

typedef struct WIN32_FIND_DATAA {
	uint32_t dwFileAttributes;
	uint32_t ftCreationTime[2];
	uint32_t ftLastAccessTime[2];
	uint32_t ftLastWriteTime[2];
	uint32_t nFileSizeHigh;
	uint32_t nFileSizeLow;
	uint32_t dwReserved0;
	uint32_t dwReserved1;
	char cFileName[260];
	char cAlternateFileName[14];
} WIN32_FIND_DATAA;

#define DRIVE_CDROM 5
#define HKEY_LOCAL_MACHINE ((void*)0x80000002)
#define INVALID_HANDLE_VALUE ((void*)-1)
#define KEY_READ 0x20019
#define PM_REMOVE 1
#define WM_ACTIVATE 0x06
#define WM_KILLFOCUS 0x08
#define WM_ACTIVATEAPP 0x1C
#define WM_CANCELMODE 0x1F
#define WM_MOUSEACTIVATE 0x21
#define WM_NCACTIVATE 0x86

__declspec(dllimport) int __stdcall DispatchMessageA(const MSG* message);
__declspec(dllimport) int __stdcall FindClose(void* findHandle);
__declspec(dllimport) void* __stdcall FindFirstFileA(const char* fileName, WIN32_FIND_DATAA* findData);
__declspec(dllimport) int __stdcall FindNextFileA(void* findHandle, WIN32_FIND_DATAA* findData);
__declspec(dllimport) unsigned int __stdcall GetDriveTypeA(const char* rootPath);
__declspec(dllimport) void* __stdcall GetForegroundWindow(void);
__declspec(dllimport) int __stdcall GetKeyboardState(unsigned char* keyState);
__declspec(dllimport) unsigned int __stdcall GetLogicalDriveStringsA(unsigned int size, char* buffer);
__declspec(dllimport) void __stdcall GetLocalTime(SYSTEMTIME* systemTime);
__declspec(dllimport) int __stdcall GetMessageA(MSG* message, void* hwnd, unsigned int filterMin,
												unsigned int filterMax);
__declspec(dllimport) void __stdcall GlobalMemoryStatus(MEMORYSTATUS* status);
__declspec(dllimport) int __stdcall MessageBoxA(void* hwnd, const char* text, const char* caption,
												unsigned int type);
__declspec(dllimport) void __stdcall OutputDebugStringA(const char* outputString);
__declspec(dllimport) int __stdcall PeekMessageA(MSG* message, void* hwnd, unsigned int filterMin,
												 unsigned int filterMax, unsigned int removeMessage);
__declspec(dllimport) int __stdcall RegCloseKey(void* key);
__declspec(dllimport) int __stdcall RegOpenKeyExA(void* key, const char* subKey, unsigned int options,
												  unsigned int access, void** outKey);
__declspec(dllimport) int __stdcall RegQueryValueExA(void* key, const char* valueName, void* reserved,
													 unsigned int* type, char* data, unsigned int* dataSize);
__declspec(dllimport) int __stdcall SetCursorPos(int x, int y);
__declspec(dllimport) int __stdcall SetForegroundWindow(void* hwnd);
__declspec(dllimport) int __stdcall ShowCursor(int show);
__declspec(dllimport) int __stdcall TranslateMessage(const MSG* message);
__declspec(dllimport) int __stdcall VirtualProtect(void* address, unsigned int size, unsigned int newProtect,
												   uint32_t* oldProtect);
__declspec(dllimport) int __cdecl wsprintfA(char* buffer, const char* format, ...);

#else

#define MessageBoxA XwaWin32_MessageBoxA
#define OutputDebugStringA XwaWin32_OutputDebugStringA
#define SetCursorPos XwaWin32_SetCursorPos
#define ShowCursor XwaWin32_ShowCursor
#define VirtualProtect XwaWin32_VirtualProtect
#define wsprintfA XwaWin32_wsprintfA

/* Writes the text to the log and returns 0. */
int XwaWin32_MessageBoxA(void* hwnd, const char* text, const char* caption, unsigned int type);
/* Writes the text to the log. */
void XwaWin32_OutputDebugStringA(const char* outputString);
/* Moves the mouse. x and y are on the 640x480 screen of the frontend. */
int XwaWin32_SetCursorPos(int x, int y);
/* Always hides the system cursor, because the port draws its own. Returns -1 for hide and 0 for show, like
 * Windows after the first call. */
int XwaWin32_ShowCursor(int show);
/* Does nothing and returns 1. The exe makes its own code writable before it
 * changes the render mode, but the port never patches code. */
int XwaWin32_VirtualProtect(void* address, unsigned int size, unsigned int newProtect, uint32_t* oldProtect);
/* The buffer must hold at least 256 bytes. Longer text is cut. */
int XwaWin32_wsprintfA(char* buffer, const char* format, ...);

#endif

#endif /* XWA_RUNTIME_COMPAT_WIN32_API_H */
