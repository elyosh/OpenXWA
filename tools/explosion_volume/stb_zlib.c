/*
 * stb's zlib, which tinyexr uses for ZIP-compressed EXR files (exr_read.cc): stbi_zlib_decode_buffer from stb_image
 * and stbi_zlib_compress from stb_image_write. Only stb_image's PNG reader is compiled, since it contains the zlib.
 * Tools that already link stb_image_write (volume_bake, through its libraries) define STB_ZLIB_NO_WRITE.
 */
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"

#ifndef STB_ZLIB_NO_WRITE
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"
#endif
