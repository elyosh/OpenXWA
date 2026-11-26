/*
 * stb's zlib, which tinyexr uses for ZIP-compressed EXR files (exr_read.cc): stbi_zlib_decode_buffer from stb_image
 * and stbi_zlib_compress from stb_image_write. Only the PNG reader is compiled, as it carries the zlib.
 */
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#include "stb_image.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"
