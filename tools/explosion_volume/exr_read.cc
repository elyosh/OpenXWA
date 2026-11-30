/*
 * EXR channel reading (exr_read.h), and the tinyexr implementation (v1.0.13).
 *
 * tinyexr decodes PIZ, RLE and ZIPS/ZIP itself, using stb's zlib for ZIP (stb_zlib.c), so it needs no other library.
 * Its own threads are off because the tools already read several files at once.
 */
#define TINYEXR_USE_MINIZ 0
#define TINYEXR_USE_STB_ZLIB 1
#define TINYEXR_USE_THREAD 0
#define TINYEXR_USE_OPENMP 0
#define TINYEXR_IMPLEMENTATION
#include "tinyexr.h"

#include "exr_read.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

extern "C" int exr_read_channels(const char* path, int count, const char* const* names, int* width, int* height, float** out,
								 char* err, size_t err_size) {
	EXRVersion  version;
	EXRHeader   header;
	EXRImage    image;
	const char* message = nullptr;
	for (int i = 0; i < count; ++i)
		out[i] = nullptr;
	if (ParseEXRVersionFromFile(&version, path) != TINYEXR_SUCCESS) {
		snprintf(err, err_size, "%s: not an EXR file", path);
		return 0;
	}
	if (version.multipart || version.non_image || version.tiled) {
		snprintf(err, err_size, "%s: only single-part scanline EXR files are supported", path);
		return 0;
	}
	InitEXRHeader(&header);
	if (ParseEXRHeaderFromFile(&header, &version, path, &message) != TINYEXR_SUCCESS) {
		snprintf(err, err_size, "%s: %s", path, message ? message : "header not read");
		FreeEXRErrorMessage(message);
		return 0;
	}
	for (int c = 0; c < header.num_channels; ++c)
		header.requested_pixel_types[c] = TINYEXR_PIXELTYPE_FLOAT;
	InitEXRImage(&image);
	if (LoadEXRImageFromFile(&image, &header, path, &message) != TINYEXR_SUCCESS) {
		snprintf(err, err_size, "%s: %s", path, message ? message : "image not read");
		FreeEXRErrorMessage(message);
		FreeEXRHeader(&header);
		return 0;
	}
	int ok = 1;
	const size_t pixels = (size_t)image.width * image.height;
	for (int i = 0; i < count && ok; ++i) {
		int found = -1;
		for (int c = 0; c < header.num_channels; ++c)
			if (!strcmp(header.channels[c].name, names[i]))
				found = c;
		if (found < 0) {
			snprintf(err, err_size, "%s: no channel \"%s\"", path, names[i]);
			ok = 0;
		} else if (!(out[i] = (float*)malloc(pixels * sizeof(float)))) {
			snprintf(err, err_size, "%s: out of memory", path);
			ok = 0;
		} else {
			memcpy(out[i], image.images[found], pixels * sizeof(float));
		}
	}
	*width  = image.width;
	*height = image.height;
	FreeEXRImage(&image);
	FreeEXRHeader(&header);
	if (!ok)
		for (int i = 0; i < count; ++i) {
			free(out[i]);
			out[i] = nullptr;
		}
	return ok;
}

extern "C" int exr_channel_names(const char* path, char*** names, char* err, size_t err_size) {
	EXRVersion  version;
	EXRHeader   header;
	const char* message = nullptr;
	*names = nullptr;
	if (ParseEXRVersionFromFile(&version, path) != TINYEXR_SUCCESS) {
		snprintf(err, err_size, "%s: not an EXR file", path);
		return -1;
	}
	if (version.multipart || version.non_image || version.tiled) {
		snprintf(err, err_size, "%s: only single-part scanline EXR files are supported", path);
		return -1;
	}
	InitEXRHeader(&header);
	if (ParseEXRHeaderFromFile(&header, &version, path, &message) != TINYEXR_SUCCESS) {
		snprintf(err, err_size, "%s: %s", path, message ? message : "header not read");
		FreeEXRErrorMessage(message);
		return -1;
	}
	const int count = header.num_channels;
	*names          = (char**)malloc(sizeof(char*) * (size_t)(count > 0 ? count : 1));
	for (int c = 0; c < count; ++c)
		(*names)[c] = strdup(header.channels[c].name);
	FreeEXRHeader(&header);
	return count;
}
