#ifndef XWA_RUNTIME_NET_MOD_CHECKSUM_H
#define XWA_RUNTIME_NET_MOD_CHECKSUM_H

/* The checksum of a mod's flight settings: every value of its YAML files that
 * changes what happens in a flight, such as the speed of a craft or the damage
 * of a weapon. The players of a multiplayer game must have the same one, or
 * their flights would become different.
 *
 * Values that only change what a player sees or hears aren't part of it.
 * Missions and models aren't either: they are compared when a flight has
 * loaded them.
 *
 * Two copies of a mod have the same checksum when the values are the same, even
 * if the files have other comments, or other names for the object types. The
 * importer takes these names from the ship list, whose language can differ. */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 16 hexadecimal digits and the end of the text. */
enum { XWA_MOD_CHECKSUM_SIZE = 17 };

/* The checksum of the mod in use, or of the original game. The first call reads
 * some hundred files, the next ones return the same text. */
const char* XwaModChecksum_Running(void);

/* Calculates the checksum of the mod in folder `path`, or of the original game
 * when it is empty. It reads some hundred files, so keep the result. `out` has
 * XWA_MOD_CHECKSUM_SIZE bytes. Returns 0 when it can't be calculated. */
int XwaModChecksum_Folder(const char* path, char* out);

/* The checksum of the values in the running mod's settings file for a mission
 * (xwa_runtime/models/mission_file.h), or 0 when it has none. */
uint64_t XwaModChecksum_MissionSettings(const char* missionPath);

/* Writes the name of a mod for the player, with the first 4 characters of its
 * checksum, such as "TFTC Reimagined 1.4.0 (3F2A)". They tell two versions of
 * a mod with the same name apart. */
void XwaModChecksum_Label(char* out, size_t capacity, const char* name, const char* checksum);

#ifdef __cplusplus
}
#endif

#endif
