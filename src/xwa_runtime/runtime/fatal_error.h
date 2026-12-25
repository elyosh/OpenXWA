#ifndef XWA_RUNTIME_FATAL_ERROR_H
#define XWA_RUNTIME_FATAL_ERROR_H

/* The port's File_PrintFatalMessageAndExit (xwa/assets/file_io.h). The exe
 * prints the message and exits. The port shows it in a dialog and sets these
 * variables, and XwaPort_ShouldQuit then stops the game. */

#ifdef __cplusplus
extern "C" {
#endif

extern int g_fileFatalErrorPending;
extern int g_fileFatalExitCode;

/* Shows a fatal error when the pilot's current mission can't be found, and asks
 * the game to quit. `listMissing` is nonzero when the directory has no mission
 * list, and 0 when the list doesn't have the pilot's mission. */
void XwaFatalError_ReportMissingMission(int missionDirectoryId, int listMissing);

#ifdef __cplusplus
}
#endif

#endif
