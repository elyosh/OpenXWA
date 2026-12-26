#ifndef XWA_RUNTIME_COMPAT_WIN32_API_H
#define XWA_RUNTIME_COMPAT_WIN32_API_H

/* Win32 functions that the exe imports. The matching build calls the real
 * imports, like the exe. The port has its own versions in win32_api.c. They have
 * other names, so that they can't clash with the real functions when the port is
 * built for Windows.
 * The timer functions are in win32_mmsystem.h. sprite_resource.c declares the
 * file functions that only it calls. */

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

typedef struct PROCESS_INFORMATION {
	void* hProcess;
	void* hThread;
	uint32_t dwProcessId;
	uint32_t dwThreadId;
} PROCESS_INFORMATION;

typedef struct RECT {
	int32_t left;
	int32_t top;
	int32_t right;
	int32_t bottom;
} RECT;

typedef struct SIZE {
	int32_t cx;
	int32_t cy;
} SIZE;

typedef struct STARTUPINFOA {
	uint32_t cb;
	char* lpReserved;
	char* lpDesktop;
	char* lpTitle;
	uint32_t dwX;
	uint32_t dwY;
	uint32_t dwXSize;
	uint32_t dwYSize;
	uint32_t dwXCountChars;
	uint32_t dwYCountChars;
	uint32_t dwFillAttribute;
	uint32_t dwFlags;
	uint16_t wShowWindow;
	uint16_t cbReserved2;
	uint8_t* lpReserved2;
	void* hStdInput;
	void* hStdOutput;
	void* hStdError;
} STARTUPINFOA;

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

#define BLACK_BRUSH 4
#define DRIVE_CDROM 5
#define DT_BOTTOM 0x08
#define DT_CENTER 0x01
#define DT_SINGLELINE 0x20
#define DT_VCENTER 0x04
#define HKEY_CURRENT_USER ((void*)0x80000001)
#define HKEY_LOCAL_MACHINE ((void*)0x80000002)
#define INVALID_HANDLE_VALUE ((void*)-1)
#define CLSCTX_INPROC_SERVER 1
#define GHND 0x42
#define KEY_ALL_ACCESS 0xF003F
#define KEY_READ 0x20019
#define MM_TEXT 1
#define OPAQUE 2
#define PM_REMOVE 1
#define REG_BINARY 3
#define SM_CXSCREEN 0
#define SM_CYSCREEN 1
#define VK_ESCAPE 0x1B
#define WM_ACTIVATE 0x06
#define WM_KILLFOCUS 0x08
#define WM_ACTIVATEAPP 0x1C
#define WM_CANCELMODE 0x1F
#define WM_MOUSEACTIVATE 0x21
#define WM_NCACTIVATE 0x86

__declspec(dllimport) int32_t __stdcall CoCreateInstance(const void* classId, void* outer,
														 unsigned int context, const void* interfaceId,
														 void** object);
__declspec(dllimport) void* __stdcall GlobalAlloc(unsigned int flags, unsigned int size);
__declspec(dllimport) void* __stdcall GlobalFree(void* memory);
__declspec(dllimport) void* __stdcall GlobalHandle(const void* pointer);
__declspec(dllimport) void* __stdcall GlobalLock(void* memory);
__declspec(dllimport) void* __stdcall GlobalReAlloc(void* memory, unsigned int size, unsigned int flags);
__declspec(dllimport) int __stdcall GlobalUnlock(void* memory);
__declspec(dllimport) void* __stdcall CreateDCA(const char* driver, const char* device, const char* port,
												const void* initData);
__declspec(dllimport) void* __stdcall CreateFontA(int height, int width, int escapement, int orientation,
												  int weight, unsigned int italic, unsigned int underline,
												  unsigned int strikeOut, unsigned int charSet,
												  unsigned int outputPrecision, unsigned int clipPrecision,
												  unsigned int quality, unsigned int pitchAndFamily,
												  const char* faceName);
__declspec(dllimport) int __stdcall CreateProcessA(const char* applicationName, char* commandLine,
												   void* processAttributes, void* threadAttributes,
												   int inheritHandles, unsigned int creationFlags,
												   void* environment, const char* currentDirectory,
												   STARTUPINFOA* startupInfo,
												   PROCESS_INFORMATION* processInformation);
__declspec(dllimport) int __stdcall DeleteDC(void* hdc);
__declspec(dllimport) int __stdcall DeleteObject(void* object);
__declspec(dllimport) int __stdcall DispatchMessageA(const MSG* message);
__declspec(dllimport) int __stdcall DrawTextA(void* hdc, const char* text, int count, RECT* rect,
											  unsigned int format);
__declspec(dllimport) void __stdcall ExitProcess(unsigned int exitCode);
__declspec(dllimport) int __stdcall ExtTextOutA(void* hdc, int x, int y, unsigned int options,
												const RECT* rect, const char* text, unsigned int count,
												const int* dx);
__declspec(dllimport) int __stdcall FindClose(void* findHandle);
__declspec(dllimport) void* __stdcall FindFirstFileA(const char* fileName, WIN32_FIND_DATAA* findData);
__declspec(dllimport) int __stdcall FindNextFileA(void* findHandle, WIN32_FIND_DATAA* findData);
__declspec(dllimport) short __stdcall GetAsyncKeyState(int virtualKey);
__declspec(dllimport) void* __stdcall GetCurrentProcess(void);
__declspec(dllimport) void* __stdcall GetDC(void* hwnd);
__declspec(dllimport) unsigned int __stdcall GetDriveTypeA(const char* rootPath);
__declspec(dllimport) void* __stdcall GetForegroundWindow(void);
__declspec(dllimport) int __stdcall GetKeyboardState(unsigned char* keyState);
__declspec(dllimport) unsigned int __stdcall GetLogicalDriveStringsA(unsigned int size, char* buffer);
__declspec(dllimport) void __stdcall GetLocalTime(SYSTEMTIME* systemTime);
__declspec(dllimport) int __stdcall GetMessageA(MSG* message, void* hwnd, unsigned int filterMin,
												unsigned int filterMax);
__declspec(dllimport) void* __stdcall GetStockObject(int object);
__declspec(dllimport) int __stdcall GetSystemMetrics(int index);
__declspec(dllimport) int __stdcall GetTextExtentPoint32A(void* hdc, const char* text, int count, SIZE* size);
__declspec(dllimport) void __stdcall GlobalMemoryStatus(MEMORYSTATUS* status);
__declspec(dllimport) int __stdcall MessageBoxA(void* hwnd, const char* text, const char* caption,
												unsigned int type);
__declspec(dllimport) void __stdcall OutputDebugStringA(const char* outputString);
__declspec(dllimport) int __stdcall PeekMessageA(MSG* message, void* hwnd, unsigned int filterMin,
												 unsigned int filterMax, unsigned int removeMessage);
__declspec(dllimport) int __stdcall Rectangle(void* hdc, int left, int top, int right, int bottom);
__declspec(dllimport) int __stdcall RegCloseKey(void* key);
__declspec(dllimport) int __stdcall RegOpenKeyExA(void* key, const char* subKey, unsigned int options,
												  unsigned int access, void** outKey);
__declspec(dllimport) int __stdcall RegQueryValueExA(void* key, const char* valueName, void* reserved,
													 unsigned int* type, void* data, unsigned int* dataSize);
__declspec(dllimport) int __stdcall RegSetValueExA(void* key, const char* valueName, unsigned int reserved,
												   unsigned int type, const void* data,
												   unsigned int dataSize);
__declspec(dllimport) int __stdcall ReleaseDC(void* hwnd, void* hdc);
__declspec(dllimport) void* __stdcall SelectObject(void* hdc, void* object);
__declspec(dllimport) int __stdcall SetBkColor(void* hdc, unsigned int color);
__declspec(dllimport) int __stdcall SetBkMode(void* hdc, int mode);
__declspec(dllimport) int __stdcall SetCursorPos(int x, int y);
__declspec(dllimport) int __stdcall SetForegroundWindow(void* hwnd);
__declspec(dllimport) int __stdcall SetMapMode(void* hdc, int mode);
__declspec(dllimport) int __stdcall SetRect(RECT* rect, int left, int top, int right, int bottom);
__declspec(dllimport) int __stdcall SetTextCharacterExtra(void* hdc, int extra);
__declspec(dllimport) int __stdcall SetTextColor(void* hdc, unsigned int color);
__declspec(dllimport) int __stdcall SetWindowTextA(void* hwnd, const char* text);
__declspec(dllimport) int __stdcall ShowCursor(int show);
__declspec(dllimport) int __stdcall TerminateProcess(void* process, unsigned int exitCode);
__declspec(dllimport) int __stdcall TranslateMessage(const MSG* message);
__declspec(dllimport) int __stdcall VirtualProtect(void* address, unsigned int size, unsigned int newProtect,
												   uint32_t* oldProtect);
__declspec(dllimport) int __stdcall lstrlenA(const char* string);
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
