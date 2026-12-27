#ifndef XWA_RUNTIME_COMPAT_CRT_STRING_H
#define XWA_RUNTIME_COMPAT_CRT_STRING_H

#ifdef __cplusplus
extern "C" {
#endif

/* strupr: changes `text` to upper case in place and returns it. */
char* XwaCrtString_ToUpper(char* text);

#ifdef __cplusplus
}
#endif

#endif
