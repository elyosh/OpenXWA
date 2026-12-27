#ifndef XWA_FRONTEND_FRONTEND_DIALOG_H
#define XWA_FRONTEND_FRONTEND_DIALOG_H

#ifdef __cplusplus
extern "C" {
#endif

extern int g_frontDialogSavedMouseX;
extern int g_frontDialogSavedMouseY;
extern int g_frontDialogEditMaxChars;
extern int g_frontDialogLabeledEditMaxChars;
extern char g_frontDialogCancelLabel[128];
extern char g_frontDialogOkayLabel[128];
extern char g_frontDialogText0[256];
extern char g_frontDialogText1[256];
extern char g_frontDialogText2OrEdit[256];
extern int g_dialogResult;

/* The port's versions of the functions that show a dialog return before the
   player answers. See xwa_runtime/frontend/modal_dialogs.h. */
int FrontendDialog_ShowConfirmDialog(const char* line1, const char* line2, const char* line3,
									 const char* okayLabel, const char* cancelLabel);
int FrontendDialog_ConfirmUpdateCallback(int frameState);
int FrontendDialog_CreatePilotNameCallback(int frameState);
int FrontendDialog_DeathStarTourOutcomeCallback(int frameState);
int FrontendDialog_HasNetworkDismissPacket(void);
int FrontendDialog_PromptForPilotName(char* outName);
int FrontendDialog_EditText(char* text, unsigned int maxChars, const char* promptText);
int FrontendDialog_EditTextCallback(int frameState);
int FrontendDialog_ShowNetworkAbortError(const char* line1, const char* line2, const char* line3,
										 const char* okayLabel, const char* cancelLabel);
int FrontendDialog_NetworkAbortErrorCallback(int frameState);
int FrontendDialog_EditLabeledText(const char* titleText, char* inOutText, int maxChars,
								   const char* promptText, const char* okayLabel, const char* cancelLabel);
int FrontendDialog_EditLabeledTextCallback(int frameState);
int FrontendDialog_ShowDeathStarTourOutcome(void);

#ifdef __cplusplus
}
#endif

#endif
