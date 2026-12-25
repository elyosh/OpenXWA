#ifndef XWA_RUNTIME_FRONTEND_OPTIONS_DATAPAD_H
#define XWA_RUNTIME_FRONTEND_OPTIONS_DATAPAD_H

/* The parts of the options datapad that only OpenXWA has. The datapad itself
 * is in xwa/config/game_config.c. */

#ifdef __cplusplus
extern "C" {
#endif

/* The value of g_pendingMenuScreen for the OpenXWA Options window. */
enum { XWA_OPTIONS_WINDOW_SCREEN = 24 };

/* Draws the version line of the main menu: "OpenXWA <version>", then
 * " - update available" when a newer OpenXWA can be installed, then
 * " - <mod name>" when OpenXWA runs a mod. A mod name that is too wide for the
 * datapad is cut and ends with "...". */
void XwaOptionsDatapad_DrawVersionLine(void);

/* Switches the datapad to the OpenXWA Options window. */
void XwaOptionsDatapad_OpenOptionsWindow(void);
/* Runs the datapad while that window is open. The host draws the window over
 * the datapad. The datapad redraws the current screen every frame inside its
 * clip rectangle, so it shows only the main menu title meanwhile. */
void XwaOptionsDatapad_UpdateOptionsWindow(void);

/* Plays the movies of a row of the cutscene viewer. Row 1 is the intro, and
 * row N + 2 is entry N of g_cutsceneTable. A movie plays over several ticks:
 * both functions return 1 while one plays, and 0 when none is left. The viewer
 * calls XwaOptionsDatapad_ContinueCutscene on each tick. */
int XwaOptionsDatapad_PlayCutscene(int row);
int XwaOptionsDatapad_ContinueCutscene(void);

/* The part of Frontend_HandleEscapeQuit @ 0x529330 that opens the datapad when
 * the player presses Escape. The datapad runs over several ticks, so the screen
 * calls this on each frame. Returns 1 when the player quits the game in the
 * datapad. When the player switched to another pilot instead, it goes to the
 * concourse. */
int XwaOptionsDatapad_UpdateEscape(void);

#ifdef __cplusplus
}
#endif

#endif
