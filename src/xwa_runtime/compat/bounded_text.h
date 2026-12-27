#ifndef XWA_RUNTIME_COMPAT_BOUNDED_TEXT_H
#define XWA_RUNTIME_COMPAT_BOUNDED_TEXT_H

/* Text copies that stop at the end of the array they write to.
 *
 * The original copies text into some fixed-size arrays with strcpy and
 * strcat, whatever the text's length. Text that is too long overwrites the
 * globals after the array. The port calls these functions at those places
 * instead, and they cut the text. */

#ifdef XWA_MODERN
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Copies text to out, which holds size bytes, and cuts it to size - 1
   characters. */
void XwaBoundedText_Copy(char* out, size_t size, const char* text);

/* Adds text to the end of the text in out, which holds size bytes, and cuts
   the result to size - 1 characters. */
void XwaBoundedText_Append(char* out, size_t size, const char* text);

#ifdef __cplusplus
}
#endif
#else
#include <string.h>

#define XwaBoundedText_Copy(out, size, text) strcpy(out, text)
#define XwaBoundedText_Append(out, size, text) strcat(out, text)
#endif

#endif
