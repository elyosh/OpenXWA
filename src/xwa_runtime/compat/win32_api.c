#include "xwa_runtime/compat/win32_api.h"

#include "aeron/aeron.h"

#include "xwa/util/debug.h"

#include "xwa_runtime/runtime/presentation.h"

#include <stdarg.h>
#include <stdio.h>

int XwaWin32_MessageBoxA(void* hwnd, const char* text, const char* caption, unsigned int type) {
	(void)hwnd;
	(void)type;
	DebugPrintf("%s: %s", caption, text);
	return 0;
}

void XwaWin32_OutputDebugStringA(const char* outputString) { DebugPrintf("%s", outputString); }

int XwaWin32_SetCursorPos(int x, int y) {
	int presentationX;
	int presentationY;

	XwaPresentation_FromClassic(x, y, &presentationX, &presentationY);
	return Aeron_WarpMouseLogical(presentationX, presentationY);
}

int XwaWin32_ShowCursor(int show) {
	Aeron_SetHostCursorVisible(0);
	return show ? 0 : -1;
}

int XwaWin32_VirtualProtect(void* address, unsigned int size, unsigned int newProtect, uint32_t* oldProtect) {
	(void)address;
	(void)size;
	(void)newProtect;
	if (oldProtect) {
		*oldProtect = 0x40u; /* PAGE_EXECUTE_READWRITE */
	}
	return 1;
}

int XwaWin32_wsprintfA(char* buffer, const char* format, ...) {
	va_list args;
	int result;

	va_start(args, format);
	result = vsnprintf(buffer, 256, format, args);
	va_end(args);
	return result;
}
