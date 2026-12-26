#ifndef XWA_FRONTEND_COMBAT_SIM_MENU_H
#define XWA_FRONTEND_COMBAT_SIM_MENU_H

#ifdef __cplusplus
extern "C" {
#endif

extern int g_openZoneUrlOnExit;

int CombatSimMenu_Update(int frameCounter);
int MultiplayerSetup_Update(int frameCounter);
int MultiplayerSetup_DrawBaseScreen(void);
int MultiplayerSetup_AnimateRightBar(void);
int MultiplayerSetup_Exit(int frameCounter);
int CombatSimMenu_Exit(int frameCounter);

#ifdef __cplusplus
}
#endif

#endif
