/*
 * Reading channels of an EXR file (tinyexr, aeron/third_party/tinyexr), for the explosion volume tools.
 */
#ifndef EXR_READ_H
#define EXR_READ_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Reads the channels named in `names` (such as "Albedo.R") from a scanline EXR, as floats. On success returns 1 and
 * sets *width, *height and out[i], one malloc'd width x height array per name, row 0 at the top; the caller frees
 * them. On failure returns 0 and writes the reason to err. A missing channel is a failure. */
int exr_read_channels(const char* path, int count, const char* const* names, int* width, int* height, float** out,
					  char* err, size_t err_size);

#ifdef __cplusplus
}
#endif

#endif
