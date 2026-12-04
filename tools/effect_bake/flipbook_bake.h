/*
 * The parts of a flipbook bake that don't depend on its maps, shared by the bakes of effect_bake: rebuilding
 * a frame from its neighbours along a flow, choosing the frames to keep, cropping, the flows' crops, packing
 * the crops into pages, and the crops' keys in the flipbook's YAML file.
 *
 * Pictures are width × height pixels, row by row from the top. A flow holds, for each pixel, the motion in
 * pixels (x right, y down) from a frame to a later one.
 */
#ifndef FLIPBOOK_BAKE_H
#define FLIPBOOK_BAKE_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* Largest motion between two stored frames, as a share of the picture's width. Flows are stored over this
 * range. */
#define FLOW_RANGE 0.25
/* Flows are a quarter of the maps' size. */
#define FLOW_DIVISOR 4
/* Mip levels of the maps' pages. Flows have one. */
#define LEVELS 4
/* Crops start and end on multiples of this, so every mip level starts and ends on 4 x 4 blocks. */
#define CROP_ALIGN 32
/* Empty border around each crop, in pixels. */
#define GUTTER 8
/* Most maps a crop holds. */
#define CROP_MAPS 4

/* Returns a value from 0 to 1 as a byte, from 0 to 255. */
static inline uint8_t byte_of_unit(double value) { return (uint8_t)lrint(fmin(fmax(value, 0.0), 1.0) * 255); }

/* ---- Rebuilding frames, and the frames to keep ---- */

/* A frame as the shared code sees it: its time in seconds, and `test`, its luminance and opacity (width ×
 * height × 2), which the rebuild error compares. */
typedef struct FlipbookFrame {
	double time;
	const float* test;
} FlipbookFrame;

/* Writes to `flow` the motion from frame `from` to the later frame `to`, for each pixel. It's called from
 * several threads at once. */
typedef void (*FlipbookGapFlow)(void* context, int from, int to, float* flow);

/* Warps a picture of 2 channels: samples it bilinearly at p + s flow(p) for each pixel p, with 0 outside. */
void flipbook_warp(const float* picture, const float* flow, double s, int width, int height, float* out);

/* Returns the error of rebuilding frame b from its neighbours a and c along `flow`, the motion from a to c: a
 * moved forward and c moved back to b's time, then blended. The error is the mean difference of the
 * tone-mapped luminance and of the opacity, over the pixels where either picture has something. `scratch`
 * holds width × height × 4 floats. */
double flipbook_rebuild_error(const FlipbookFrame* a, const FlipbookFrame* b, const FlipbookFrame* c,
							  const float* flow, int width, int height, float* scratch);

/* Longest gap, in frames, between two kept frames. */
#define MAX_SPAN 12

/* --max-error's default: every left-out frame is rebuilt within this error. 0 keeps every frame. */
#define DEFAULT_MAX_ERROR 0.03

/* Measures, on all threads, the gaps that --max-error may leave: for each frame `from` and each later frame
 * `to` up to MAX_SPAN frames on, the largest error of rebuilding a frame between them along the gap's flow.
 * A gap whose motion goes past 0.9 times `range`, the flows' range in pixels, gets INFINITY, and so do the
 * longer gaps from the same frame. Returns the malloc'd errors, MAX_SPAN per frame: the gap from `from` to
 * `to` is at index from × MAX_SPAN + (to - from - 1). */
double* flipbook_gap_errors(const FlipbookFrame* frames, int count, FlipbookGapFlow flow, void* context,
							int width, int height, double range);

/* Picks the frames to keep for --max-error from the gaps' errors, and marks them in keep[]. Keeps the first
 * frame, then repeatedly the farthest next frame such that the gap's error is within max_error. Returns the
 * number kept. With `print`, prints each kept frame with its number in `numbers`. */
int flipbook_pick_frames(const double* errors, const int* numbers, int count, double max_error, uint8_t* keep,
						 int print);

/* ---- Crops ---- */

/* A crop of a frame's picture, its compressed levels, and its place in the pages. */
typedef struct Crop {
	int x, y, width, height;            /* in picture pixels */
	int page, page_x, page_y;           /* position in the pages; page -1 if not placed */
	uint8_t* blocks[CROP_MAPS][LEVELS]; /* compressed levels of each map */
} Crop;

/* Grows the box x0..x1, y0..y1 (inclusive) by GUTTER, rounds it out to multiples of CROP_ALIGN, and clamps it
 * to the width × height picture. */
void flipbook_align_crop(int x0, int y0, int x1, int y1, int width, int height, Crop* crop);

/* Crops and compresses the flow from a frame to the next, over both frames' crops, at a quarter of the size:
 * BC5, the motion divided by `range`, the flows' range in pixels, -1 to 1 stored as 0 to 1. `width` is the
 * flow's width. */
void flipbook_crop_flow(const float* flow, const Crop* a, const Crop* b, int width, double range, Crop* out);

void flipbook_free_crop(Crop* crop);

/* ---- Pages ---- */

/* A kind of crop with pages of its own, such as a flipbook's maps, its fire or its flows. */
typedef struct CropPages {
	Crop* crops;   /* one crop per frame; an empty one has no width */
	int divisor;   /* its pages are the flipbook's page size divided by this: 1, or FLOW_DIVISOR */
	int levels;    /* mip levels */
	double arrays; /* how many texture arrays its pages fill, to weigh their memory */
	int pages;     /* the number of pages, set by flipbook_place_pages */
} CropPages;

/* Picks the page size that uses the least GPU memory, among 1024 and the powers of two below it down to
 * `side`, the picture's longer side (or `side` itself, if larger), with at most 256 pages of each kind. On a
 * tie, picks the larger size. Then places each kind's `count` crops in its pages. Returns the page size. */
int flipbook_place_pages(CropPages* kinds, int kind_count, int count, int side);

/* Returns the GPU memory one page of `size` pixels with `levels` mip levels uses: one byte per pixel (BC5,
 * BC6H and BC7), padded to the worst-case tile size. */
double flipbook_page_bytes(int size, int levels);

/* Builds one mip level of a map's pages: fills every page with the empty block, then copies in each crop's
 * blocks of map `map`. Returns the malloc'd level data, `bytes` bytes long. */
uint8_t* flipbook_page_level(const Crop* crops, int count, int map, int pages, int side, int level,
							 const uint8_t empty[16], size_t* bytes);

/* ---- Report ---- */

/* Time taken by each step, for the DONE line. */
typedef struct StepTimes {
	int count;
	const char* name[12];
	double seconds[12], mark;
} StepTimes;

/* Ends the step `name`, which started at the last mark. */
void flipbook_step_end(StepTimes* steps, const char* name);

/* Prints the DONE line: the time since `start`, and each step's time. */
void flipbook_print_done(const StepTimes* steps, double start);

/* ---- YAML ---- */

/* Writes a crop's keys in a frame's entry: ", page: P, rect: [x, y, width, height], at: [x, y]", with
 * `prefix`, such as "flow_", before each key's name. The page of an empty crop is -1. */
void flipbook_write_crop(FILE* yaml, const char* prefix, const Crop* crop);

#endif
