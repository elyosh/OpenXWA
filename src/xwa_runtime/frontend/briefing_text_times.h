#ifndef XWA_RUNTIME_FRONTEND_BRIEFING_TEXT_TIMES_H
#define XWA_RUNTIME_FRONTEND_BRIEFING_TEXT_TIMES_H

/* The briefings of the original salvage yard missions show each text for only
 * 1 to 8 frames, so nobody can read them. */

#include "xwa/frontend/briefing_script.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Gives a player time to read each text under the map that the script shows for
   less than a second, and moves the later events by the same time. */
void XwaBriefingTextTimes_Extend(FrontendBriefingContent* briefing);

#ifdef __cplusplus
}
#endif

#endif
