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

#ifdef __cplusplus
}
#endif

#endif
