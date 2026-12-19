#ifndef XWA_APP_UPDATES_PAGE_H
#define XWA_APP_UPDATES_PAGE_H

/* The Updates tab of the OpenXWA Options window, and the notices that tell
 * the player about an update outside the window (update.h). */

#include "aeron/scene/ui.h"

void XwaUpdatesPage_Draw(AeronUiContext* ui, const AeronInputSnapshot* input);
/* Draws the tab's modals, after the window's content. */
void XwaUpdatesPage_DrawModals(AeronUiContext* ui);
/* Call each frame, whether the window is open or not. It shows the question
 * about the check at startup, and the notice of a new build. */
void XwaUpdatesPage_Frame(void);

#endif
