#ifndef XWA_RUNTIME_FRONTEND_SPRITE_GROUPS_H
#define XWA_RUNTIME_FRONTEND_SPRITE_GROUPS_H

/* Loads sprite groups from the DAT files, or from an atlas of the mod folder.
 *
 * These are the modern versions of functions in sprite_resource.c, which has the original code. They return
 * the same values. The original reads the files with Win32 functions and locks the memory of each group. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* SpriteResource_LoadCatalog */
int XwaSpriteGroups_LoadCatalog(const char* listFile);
/* SpriteResource_FreeGroups */
void XwaSpriteGroups_FreeAll(void);
/* SpriteResource_LoadGroup */
int16_t XwaSpriteGroups_Load(int16_t groupId);
/* SpriteResource_UnloadGroup */
int16_t XwaSpriteGroups_Unload(int16_t groupId);

#ifdef __cplusplus
}
#endif

#endif
