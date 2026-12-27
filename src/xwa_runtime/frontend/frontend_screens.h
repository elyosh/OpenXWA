#ifndef XWA_RUNTIME_FRONTEND_FRONTEND_SCREENS_H
#define XWA_RUNTIME_FRONTEND_FRONTEND_SCREENS_H

/* The frontend's screens and their layouts.
 *
 * Each screen is an update function on the screen stack (g_frontState.screenStates).
 * Each screen has a name, such as "concourse". A view inside a screen has a
 * dotted name, such as "family_room.rank". The mod's layout table sets the
 * layout of each screen to classic, wide or fill.
 *
 * A view that the table doesn't list uses its screen's layout, and a screen
 * that it doesn't list uses the default layout. A dialog that it doesn't list
 * uses the layout of the screen below it. Without the table, every screen is
 * classic. */

#include "xwa_runtime/snapshot/snapshot.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Called by XwaModalScreen_RunTopScreen before it runs the top screen. */
void XwaFrontendScreens_NoteRun(void);
/* Called by XwaModalScreen_RunTopScreen after the screen's update and before
 * the exit function of a screen that it leaves. The update can switch to the
 * next screen, and the exit frees the background, but what the update drew
 * keeps the layout of the screen that drew it. */
void XwaFrontendScreens_NoteDrawn(void);
/* The number of frontend frames run so far, across all screens. It is never
 * reset. */
unsigned XwaFrontendScreens_FrameCount(void);

/* The layout of the screen that runs this tick, for the view it shows now.
 * The loading screen isn't on the stack; its name is "loading". */
XwaFrontendLayout XwaFrontendScreens_Layout(void);

/* The layout of this tick's frame: the one NoteDrawn saved, or Layout() when
 * no screen ran. Called once per tick, when the snapshot is committed. */
XwaFrontendLayout XwaFrontendScreens_TakeFrameLayout(void);

/* The factor for text widths, so that text measured in 640x480 units
 * matches the text drawn with its normal shape: 0.75 on a wide 16:9 screen,
 * 1 elsewhere. */
float XwaFrontendScreens_TextWidthScale(void);

/* The text width scale in 1/256 units: 192 on a wide 16:9 screen, else 256.
 * On a wide screen a 640x480 unit is wider than it is tall, but text keeps
 * its shape. So the text functions measure and advance text by its width on
 * screen, and keep the fraction of a unit for the glyph records. Box sizes,
 * centring and wrapping then fit the drawn text. At 256 the results match the
 * original game. */
int XwaFrontendScreens_TextScale256(void);

void XwaFrontendScreens_Shutdown(void);

/* The layout named `text`, "classic", "wide" or "fill", as an
   XwaFrontendLayout. -1 for another text. */
int XwaFrontendScreens_ParseLayout(const char* text);

/* Return the number of screens, and the name of screen `index` as the
   `layouts` table writes it, such as "family_room.detail". */
int XwaFrontendScreens_Count(void);
const char* XwaFrontendScreens_Name(int index);

#ifdef __cplusplus
}
#endif

#endif
