#ifndef XWA_RUNTIME_COMPAT_VC5_CRT_H
#define XWA_RUNTIME_COMPAT_VC5_CRT_H

/* VC5, the compiler of the matching build, only has these C99 functions under
 * their Microsoft names. */
#if defined(_MSC_VER) && _MSC_VER <= 1100
#include <stdio.h>
#define snprintf _snprintf
#define vsnprintf _vsnprintf
#endif

#endif /* XWA_RUNTIME_COMPAT_VC5_CRT_H */
