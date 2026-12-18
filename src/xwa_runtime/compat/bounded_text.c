#include "xwa_runtime/compat/bounded_text.h"

#include <string.h>

void XwaBoundedText_Copy(char* out, size_t size, const char* text) {
	if (size == 0) {
		return;
	}
	out[0] = '\0';
	XwaBoundedText_Append(out, size, text);
}

void XwaBoundedText_Append(char* out, size_t size, const char* text) {
	size_t length;
	size_t room;
	size_t count;

	if (size == 0) {
		return;
	}
	length = strnlen(out, size - 1);
	room = size - 1 - length;
	count = strnlen(text, room);
	memcpy(out + length, text, count);
	out[length + count] = '\0';
}
