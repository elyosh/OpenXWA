#ifndef XWA_CONFIG_PILOT_H
#define XWA_CONFIG_PILOT_H

#include <stdint.h>

#ifdef XWA_MODERN
#include "xwa_runtime/config/pilot_folder.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* Gives the path of pilot file `name` in the user folder. A mod with its own
   campaign keeps its pilot files in its own folder (pilot_folder.h). */
#ifdef XWA_MODERN
#define PILOT_FILE(name) XwaPilotFolder_File(name)
#else
#define PILOT_FILE(name) (name)
#endif

int Pilot_CreateNew(const char* pilotName);
int Pilot_LoadFile(const char* fileName);
int Pilot_FindAndLoadByName(const char* pilotName);
int Pilot_ParseCommandLine(const char* cmdLine);
int Pilot_Save(int toTempFile);

#ifdef __cplusplus
}
#endif

#endif
