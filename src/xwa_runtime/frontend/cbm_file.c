#include "xwa_runtime/frontend/cbm_file.h"

#include <stdint.h>
#include <string.h>

/* The port only builds for little-endian CPUs, so the fields need no swap. */
typedef struct CbmDescriptor {
	int32_t frameCount;
	int32_t currentFrame;
	FrontendRect bounds;
	int32_t atlasBaseIndex;
	int32_t atlasGroupId;
	uint32_t image;
} CbmDescriptor;

typedef struct CbmImage {
	int32_t width;
	int32_t height;
	int32_t isCompressed;
	int32_t pixelCount;
	int32_t boundsLeft;
	int32_t boundsTop;
	int32_t boundsRight;
	int32_t boundsBottom;
	uint32_t pixels;
	int32_t colorLUT[256];
	uint8_t palette[1024];
} CbmImage;

_Static_assert(sizeof(CbmDescriptor) == 36, "size of the descriptor in a .cbm file");
_Static_assert(sizeof(CbmImage) == 2084, "size of an image header in a .cbm file");

int XwaCbmFile_ReadDescriptor(XwaFile* stream, ResourceDescriptor* desc) {
	CbmDescriptor file;

	if (!File_ReadCount(stream, &file, sizeof file)) {
		return 0;
	}

	desc->frameCount = file.frameCount;
	desc->currentFrame = file.currentFrame;
	desc->bounds = file.bounds;
	desc->atlasBaseIndex = file.atlasBaseIndex;
	desc->atlasGroupId = file.atlasGroupId;
	desc->image = NULL;
	return 1;
}

int XwaCbmFile_ReadImage(XwaFile* stream, ImageResource* image) {
	CbmImage file;

	if (!File_ReadCount(stream, &file, sizeof file)) {
		return 0;
	}

	image->width = file.width;
	image->height = file.height;
	image->isCompressed = file.isCompressed;
	image->pixelCount = file.pixelCount;
	image->boundsLeft = file.boundsLeft;
	image->boundsTop = file.boundsTop;
	image->boundsRight = file.boundsRight;
	image->boundsBottom = file.boundsBottom;
	image->pixels = NULL;
	memcpy(image->colorLUT, file.colorLUT, sizeof image->colorLUT);
	memcpy(image->palette, file.palette, sizeof image->palette);
	return 1;
}

int XwaCbmFile_WriteDescriptor(XwaFile* stream, const ResourceDescriptor* desc) {
	CbmDescriptor file;

	file.frameCount = desc->frameCount;
	file.currentFrame = desc->currentFrame;
	file.bounds = desc->bounds;
	file.atlasBaseIndex = desc->atlasBaseIndex;
	file.atlasGroupId = desc->atlasGroupId;
	file.image = 0;
	return File_WriteCount(stream, &file, sizeof file);
}

int XwaCbmFile_WriteImage(XwaFile* stream, const ImageResource* image) {
	CbmImage file;

	file.width = image->width;
	file.height = image->height;
	file.isCompressed = image->isCompressed;
	file.pixelCount = image->pixelCount;
	file.boundsLeft = image->boundsLeft;
	file.boundsTop = image->boundsTop;
	file.boundsRight = image->boundsRight;
	file.boundsBottom = image->boundsBottom;
	file.pixels = 0;
	memcpy(file.colorLUT, image->colorLUT, sizeof file.colorLUT);
	memcpy(file.palette, image->palette, sizeof file.palette);
	return File_WriteCount(stream, &file, sizeof file);
}
