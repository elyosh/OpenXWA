#ifndef XWA_RUNTIME_PORT_H
#define XWA_RUNTIME_PORT_H

#include "xwa_runtime/net/mod_checksum.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int XwaPort_Init(void);
void XwaPort_SetCommandLine(const char* commandLine);
void XwaPort_Tick(int32_t delta_us);
/* Select whether the compatibility renderer should produce a classic flight
 * frame. The port still runs the recovered render path for its view, audio, and
 * snapshot side effects; the DirectDraw/Direct3D shims discard only GPU work. */
void XwaPort_SetClassicFlightRenderingEnabled(int enabled);
/* Forces the last complete classic frame into a presentation whose normal
 * classic output was suppressed earlier in the host frame. */
void XwaPort_SubmitRetainedClassicFrame(void);
/* Marks the recovered per-frame flight render (see
 * AeronDx5_SetClassicFlightFrameActive). */
void XwaPort_SetClassicFlightFrameActive(int active);
/* Whether the current classic flight frame will never be shown (see
 * AeronDx5_IsClassicFlightFrameDiscarded). */
int XwaPort_IsClassicFlightFrameDiscarded(void);
uint64_t XwaPort_GetClassicFlightFrameSerial(void);
/* Host-paused frame: the game tick is skipped (sim + snapshots
 * freeze); a required classic layer is re-submitted so CLASSIC/SPLIT
 * composition stays live under the shell's pause (Cmd+P). */
void XwaPort_PausedFrame(void);
/* Queues the original Scroll Lock flight action for keyboards without that key.
 * Returns nonzero when an active flight accepted the request. */
int XwaPort_QueueMouseLookToggle(void);
/* Latched release of the flight mouse capture (Ctrl+Alt+M), so the pointer
 * returns to the OS while flight keeps running. Cleared by the hotkey, by a
 * click inside the window, or when the session leaves flight. */
void XwaPort_ToggleMouseCapture(void);
int XwaPort_IsMouseCaptureSuspended(void);

/* The OpenXWA Options window, drawn by the host. Recovered code talks to it
 * only through these functions. */
/* Asks the host to open the window at the end of this host frame. */
void XwaPort_RequestOptionsWindow(void);
int XwaPort_ConsumeOptionsWindowRequest(void);
/* Asks the host to commit and close the window, such as when the datapad
 * closes under it. */
void XwaPort_RequestOptionsWindowClose(void);
int XwaPort_ConsumeOptionsWindowCloseRequest(void);
void XwaPort_SetOptionsWindowOpen(int open);
int XwaPort_OptionsWindowOpen(void);
/* Whether the game pauses because the window is open: always, except in a
 * network session. The host then runs XwaPort_PausedFrame instead of
 * XwaPort_Tick, as for its own pause, and pauses the audio. */
int XwaPort_OptionsWindowPausesGame(void);
/* The debug overlay's pause, such as the effect editor's, which pauses the game like the options window:
 * except in a network session, the host runs XwaPort_PausedFrame instead of XwaPort_Tick and pauses the
 * audio. It changes nothing in the game, so clearing it gives the game back as it was. */
void XwaPort_SetDebugPause(int pause);
int XwaPort_DebugPausesGame(void);
/* While the debug pause holds a flight, publishes the game's state in a new snapshot, as a flight frame does
 * after the game's frame, but without running the game's frame: so that the view shows a change made to the
 * game while it's paused, such as the effect editor's test craft. No trigger, AI or collision sees the
 * change. Returns 0 when the game isn't paused by it or the last snapshot isn't a flight frame's. */
int XwaPort_CapturePausedFlight(void);
/* The host tells the datapad whether a newer OpenXWA can be installed. The
 * datapad says so beside the version. */
void XwaPort_SetUpdateAvailable(int available);
int XwaPort_UpdateAvailable(void);
/* The host tells the datapad the name of the mod in use, or "" without a
 * mod. The datapad shows it after the version. It can be called before
 * XwaPort_Init. */
void XwaPort_SetModName(const char* name);
const char* XwaPort_ModName(void);
/* A mod on this computer that can be played, or the original game. */
typedef struct XwaPortMod {
	char name[256];  /* empty for the original game */
	char path[1024]; /* its folder, empty for the original game */
	char checksum[XWA_MOD_CHECKSUM_SIZE];
} XwaPortMod;
/* The host gives the function that lists them for the join screen of
 * multiplayer games. It returns an array that the caller frees, or NULL.
 * `canSwitch` is 0 when the player can't choose another mod, because the
 * launch options set it. */
typedef XwaPortMod* (*XwaPortModListFunction)(size_t* count);
void XwaPort_SetModList(XwaPortModListFunction list, int canSwitch);
XwaPortMod* XwaPort_ListMods(size_t* count);
int XwaPort_CanSwitchMod(void);
/* Asks the host to restart OpenXWA with the mod in folder `path`, or with the
 * original game when it is empty. */
void XwaPort_RequestMod(const char* path);
int XwaPort_ConsumeModRequest(char* path, size_t capacity);
/* The host sets the address of the lobby server, which lists the multiplayer
 * games. It can be called before XwaPort_Init. */
void XwaPort_SetLobbyUrl(const char* url);
const char* XwaPort_LobbyUrl(void);
/* Whether the game is in a network session, where the other players don't
 * wait. */
int XwaPort_InNetworkSession(void);
/* Whether a flight runs, such as a mission. Quitting ends it. */
int XwaPort_InFlight(void);
/* Whether a pilot is loaded. */
int XwaPort_HasPilot(void);
/* While set, the cockpit view can't be turned with the look keys, the hat,
 * the mouse look or the padlock, and the enhanced camera doesn't sway the
 * cockpit view. A headset sets it: the player's head turns the view. */
void XwaPort_SetCockpitLookSuppressed(int suppressed);
int XwaPort_CockpitLookSuppressed(void);
/* While the window captures a key for a binding, the host shortcuts are
 * not run. */
void XwaPort_SetShortcutsCaptured(int captured);
int XwaPort_ShortcutsCaptured(void);
/* Nonzero once the window has held input focus at least once since
 * XwaPort_Init. The frontend/movie focus pause is gated on this so a launch
 * where the OS never handed focus back does not begin as a silent freeze. */
int XwaPort_EverHadFocus(void);
void XwaPort_Shutdown(void);
int XwaPort_ShouldQuit(void);
int XwaPort_GetExitCode(void);
uint64_t XwaPort_NextWakeDelayUs(void);

#ifdef __cplusplus
}
#endif

#endif
