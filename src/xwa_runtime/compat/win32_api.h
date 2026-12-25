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

__declspec(dllimport) void __stdcall GetLocalTime(SYSTEMTIME* systemTime);
__declspec(dllimport) void __stdcall GlobalMemoryStatus(MEMORYSTATUS* status);
__declspec(dllimport) int __stdcall MessageBoxA(void* hwnd, const char* text, const char* caption,
												unsigned int type);
__declspec(dllimport) void __stdcall OutputDebugStringA(const char* outputString);
__declspec(dllimport) int __stdcall SetCursorPos(int x, int y);
__declspec(dllimport) int __stdcall VirtualProtect(void* address, unsigned int size, unsigned int newProtect,
												   uint32_t* oldProtect);
__declspec(dllimport) int __cdecl wsprintfA(char* buffer, const char* format, ...);

#else

#define MessageBoxA XwaWin32_MessageBoxA
#define OutputDebugStringA XwaWin32_OutputDebugStringA
#define SetCursorPos XwaWin32_SetCursorPos
#define VirtualProtect XwaWin32_VirtualProtect
#define wsprintfA XwaWin32_wsprintfA

/* Writes the text to the log and returns 0. */
int XwaWin32_MessageBoxA(void* hwnd, const char* text, const char* caption, unsigned int type);
/* Writes the text to the log. */
void XwaWin32_OutputDebugStringA(const char* outputString);
/* Moves the mouse. x and y are on the 640x480 screen of the frontend. */
int XwaWin32_SetCursorPos(int x, int y);
/* Does nothing and returns 1. The exe makes its own code writable before it
 * changes the render mode, but the port never patches code. */
int XwaWin32_VirtualProtect(void* address, unsigned int size, unsigned int newProtect, uint32_t* oldProtect);
/* The buffer must hold at least 256 bytes. Longer text is cut. */
int XwaWin32_wsprintfA(char* buffer, const char* format, ...);

#endif

#endif /* XWA_RUNTIME_COMPAT_WIN32_API_H */
