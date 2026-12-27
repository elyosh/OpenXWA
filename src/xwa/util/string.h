#ifndef XWA_UTIL_STRING_H
#define XWA_UTIL_STRING_H

#ifndef _MSC_VER
#include "xwa_runtime/compat/crt_string.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

extern char g_emptyString[1];

int StrCmpI(const char* lhs, const char* rhs);

#ifdef __cplusplus
}
#endif

// Case-insensitive compare matching the CRT _strcmpi the retail binary calls at
// some recovered sites. _strcmpi is the MSVC CRT spelling (so the matching build
// reproduces the original `call __strcmpi`); strcasecmp is the POSIX equivalent
// used by the non-MSVC port build. The CRT function strupr has no POSIX
// equivalent, so the port has its own.
#ifdef _MSC_VER
#include <string.h>
#define Xwa_CrtStricmp _strcmpi
#define Xwa_CrtStrupr strupr
#else
#include <strings.h>
#define Xwa_CrtStricmp strcasecmp
#define Xwa_CrtStrupr XwaCrtString_ToUpper
#endif

#endif
