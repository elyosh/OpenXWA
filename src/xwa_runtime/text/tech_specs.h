#ifndef XWA_RUNTIME_TECH_SPECS_H
#define XWA_RUNTIME_TECH_SPECS_H

#include "xwa/assets/file_io.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The parts of TechLibrary_LoadSpecTextTable that differ in the port. */

/* Reads a line of specdesc.txt into g_frontendScratchBuffer. Returns 0 at the
   end of the file. The stock file ends at craft type 231, in entry 230. A craft
   type file of a mod can give texts to a later craft type, such as 232. The line
   is then the key of the mod's text for field `fieldIndex` of entry
   `entryIndex`. */
int XwaTechSpecs_ReadLine(XwaFile* stream, int entryIndex, int fieldIndex);
/* Copies the crew text `source` to `dest`, with the control characters that
   color the words before a colon. The text of a mod can be longer than the
   original's, so the result is cut to `destSize`. */
void XwaTechSpecs_FormatCrewText(char* dest, size_t destSize, const char* source);

#ifdef __cplusplus
}
#endif

#endif
