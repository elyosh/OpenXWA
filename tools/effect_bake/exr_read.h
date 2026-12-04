/* EXR channel reading for the explosion volume tools, using tinyexr (aeron/third_party/tinyexr). */
#ifndef EXR_READ_H
#define EXR_READ_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Reads the channels named in `names` (such as "Albedo.R") from a scanline EXR as floats. On success, returns 1 and
 * sets *width, *height and out[i] to one malloc'd width x height array per name, row 0 at the top; the caller frees
 * them. On failure, including a missing channel, returns 0 and writes the reason to err. */
int exr_read_channels(const char* path, int count, const char* const* names, int* width, int* height, float** out,
					  char* err, size_t err_size);

/* Reads the channel names of a scanline EXR from its header. On success, returns their count and sets *names to a
 * malloc'd array of malloc'd strings, which the caller frees. On failure, returns -1 and writes the reason to err. */
int exr_channel_names(const char* path, char*** names, char* err, size_t err_size);

#ifdef __cplusplus
}
#endif

#endif
