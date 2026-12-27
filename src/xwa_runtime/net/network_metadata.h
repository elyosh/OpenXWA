#ifndef XWA_RUNTIME_NET_NETWORK_METADATA_H
#define XWA_RUNTIME_NET_NETWORK_METADATA_H

/* The details of a hosted game that the lobby server shows to other players. */

#include "aeron/compat/dplay.h"
#include "aeron/compat/dplay_directory.h"

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct XwaNetworkMetadata {
	AeronDplayRoomMetadata room;
	DPID players[AERON_DPLAY_DIRECTORY_MAX_PLAYERS];
} XwaNetworkMetadata;

/* `accepting` is 1 while the host answers requests to join. */
void XwaNetworkMetadata_Build(XwaNetworkMetadata* out, int accepting);
/* Copies the name of a mod as the lobby server accepts it: without control characters, and cut at the end of
 * a character when it is too long. */
void XwaNetworkMetadata_ModName(char* out, size_t capacity, const char* name);
/* The game's texts use Windows-1252, the lobby server uses UTF-8. */
void XwaNetworkMetadata_ToUtf8(char* out, size_t capacity, const char* text, size_t size);
void XwaNetworkMetadata_FromUtf8(char* out, size_t capacity, const char* text);

#ifdef __cplusplus
}
#endif

#endif
