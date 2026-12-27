#ifndef XWA_RUNTIME_GAME_CONFIG_LOAD_H
#define XWA_RUNTIME_GAME_CONFIG_LOAD_H

/* Loads config.cfg, and sets the values of g_gameConfig that OpenXWA keeps
 * somewhere else or doesn't let the player change. */

#ifdef __cplusplus
extern "C" {
#endif

struct XwaModernInputOptions;

/* Calls Config_Load, then sets the values that don't come from config.cfg. */
void XwaGameConfig_Load(void);

/* Copies the rumble settings to g_gameConfig and to the force feedback code. */
void XwaGameConfig_ApplyInputOptions(const struct XwaModernInputOptions* options);

/* Saves `name` as the last pilot of a mod that has its own pilots. Returns the
 * name to write to config.cfg: `name`, or the last shared pilot for such a mod. */
const char* XwaGameConfig_SaveLastPilot(const char* name);

#ifdef __cplusplus
}
#endif

#endif
