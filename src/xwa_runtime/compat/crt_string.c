#include "xwa_runtime/compat/crt_string.h"

#include <ctype.h>

char* XwaCrtString_ToUpper(char* text) {
	char* c;

	for (c = text; *c != '\0'; ++c) {
		*c = (char)toupper((unsigned char)*c);
	}
	return text;
}
