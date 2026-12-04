/*
 * Sprite flipbooks: pictures of premultiplied colour and opacity, unlit, with a flow from each stored frame
 * to the next so the game can blend them at any speed. effect_bake sprite writes them from PNG files or an
 * EmberGen export, and effect_bake volume-flipbook from a volume's renders.
 *
 * A sprite flipbook is NAME.yaml, its colour pages NAME.ktx2 (BC7, sRGB, premultiplied, LEVELS mip levels)
 * and its flow pages NAME_flow.ktx2 (flipbook_bake.h). Each frame is cropped to what it shows. The pictures
 * are laid out on a canvas whose sides are rounded up to CROP_ALIGN, so that crops start and end on 4 x 4
 * blocks at every mip level; the canvas's extra pixels are transparent, and the YAML gives the pictures' own
 * size.
 *
 * The flows are optical flows (aeron/tools/imgbake/optical_flow.h) between the pictures as stored.
 */
#ifndef SPRITE_FLIPBOOK_H
#define SPRITE_FLIPBOOK_H

#include <stddef.h>

#include "flipbook_bake.h"

/* The flows are computed on the pictures scaled to this many pixels on their longer side, or on the pictures
 * themselves when they're smaller. */
#define FLOW_SIDE 256

/* Returns the canvas side for a picture side: rounded up to CROP_ALIGN. */
int sprite_canvas_side(int side);

/* What a sprite flipbook is made from. */
typedef struct SpriteBake {
	const char* out_dir;
	const char* base;    /* the files are OUT_DIR/BASE.yaml, BASE.ktx2 and BASE_flow.ktx2 */
	const char* comment; /* the YAML file's first line, after "# " */
	int width, height;   /* the pictures' size */
	int count;
	/* each picture, on its canvas: 4 floats per pixel, the linear colour premultiplied by the opacity,
	 * divided by `brightness` */
	float* const* pictures;
	const double* times; /* each picture's time from the first, in seconds, increasing */
	const int* numbers;  /* each picture's number in its source, for messages */
	double duration;     /* from the first picture to the end of the last, in seconds */
	double brightness;   /* the colour is stored divided by this; written when above 0 */
	double max_error;    /* above 0: keep only the pictures needed within this error, as --max-error */
} SpriteBake;

/* Bakes and writes the flipbook, and prints the FRAMES, FLOW and PAGES lines. Returns 0 after printing an
 * error. */
int sprite_flipbook_write(const SpriteBake* bake, StepTimes* steps);

/* Returns the brightness of HDR pictures: the largest 99.9th percentile, over the pictures, of the brightest
 * channel of their lit pixels. Their colour is stored divided by it. `pixels` is the number of pixels of each
 * canvas. */
double sprite_brightness_peak(float* const* pictures, int count, size_t pixels);

#endif
