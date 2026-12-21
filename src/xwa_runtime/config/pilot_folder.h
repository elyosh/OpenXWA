#ifndef XWA_RUNTIME_PILOT_FOLDER_H
#define XWA_RUNTIME_PILOT_FOLDER_H

/* This module decides where the pilot files are saved.
 *
 * The original game and most mods share their pilots: the .plt files and
 * xwahs.tbl are at the top of the user folder, and config.cfg names the last
 * pilot.
 *
 * A pilot's progress is stored by mission number, so a mod with its own
 * campaign needs its own pilots. The mod names the campaign with the
 * `campaign` key of its mod.yaml, and its pilot files are saved in
 * saves/<campaign>/ in the user folder:
 *   - the .plt files and __temp__.tmp;
 *   - xwahs.tbl, the Proving Ground high scores;
 *   - lastpilot.txt, one line with the name of the last pilot.
 *
 * These functions read and write files with Aeron's VFS, so they can be
 * called before XwaPort_Init. */

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { XWA_PILOT_FOLDER_CAMPAIGN_MAX = 32 };

/* Returns whether `campaign` is a valid campaign name: 1 to 32 characters,
 * each a lower-case letter, a digit or '-'. */
int XwaPilotFolder_ValidCampaign(const char* campaign);

/* Sets where the pilot files are saved. `campaign` is the mod's campaign
 * name, or "" for the shared pilots. `modName` is the mod's name, which the
 * Pilot Profiles screen shows. Creates saves/<campaign> in the user folder
 * when there is a campaign. Returns 0 when the name isn't valid or the folder
 * can't be created, and the pilots are then the shared ones. */
int XwaPilotFolder_Configure(const char* campaign, const char* modName);

/* Returns whether the pilots are in a campaign folder. */
int XwaPilotFolder_IsOwn(void);

/* Returns the campaign folder's path in the user folder, such as
 * "saves/tftc-reimagined", or "" for the shared pilots. */
const char* XwaPilotFolder_Folder(void);

/* Returns the name of the mod that the pilots belong to, or "" for the
 * shared pilots. */
const char* XwaPilotFolder_ModName(void);

/* Returns the path of pilot file `name` in the user folder: `name` itself
 * for the shared pilots, or saves/<campaign>/<name>. `name` can be a pattern,
 * such as "*.plt". The result is only valid until the next call. */
const char* XwaPilotFolder_File(const char* name);

/* Writes the name of the campaign's last pilot to `name`. The name comes
 * from lastpilot.txt. Without that file, it comes from the first valid .plt
 * file in the folder, in the order of the game's file lists. This loads a
 * pilot file that the player put in the folder. `name` is "" when the
 * folder has no pilot, and for the shared pilots. */
void XwaPilotFolder_ReadLastPilot(char* name, size_t size);

/* Writes `name` to the campaign's lastpilot.txt. Does nothing for the shared
 * pilots, or when `name` is empty. */
void XwaPilotFolder_WriteLastPilot(const char* name);

/* Returns whether the campaign folder has a .plt file. */
int XwaPilotFolder_HasPilots(void);

/* Writes the names of the .plt files at the top of the user folder to
 * `names`, sorted and separated by ", ". The names that don't fit are
 * replaced by "...". Returns how many files there are. */
int XwaPilotFolder_ListShared(char* names, size_t size);

#ifdef __cplusplus
}
#endif

#endif
