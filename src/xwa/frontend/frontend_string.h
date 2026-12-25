#ifndef XWA_FRONTEND_FRONTEND_STRING_H
#define XWA_FRONTEND_FRONTEND_STRING_H

#include "xwa/assets/ui_string.h"

#ifdef __cplusplus
extern "C" {
#endif

int FrontendString_LoadTable(char* fileName);
void FrontendString_UnloadTable(void);
const char* FrontendString_Get(UIString index);

#ifdef __cplusplus
}
#endif

#endif
