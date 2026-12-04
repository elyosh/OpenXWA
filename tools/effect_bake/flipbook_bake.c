/*
 * The parts of a flipbook bake that don't depend on its maps (flipbook_bake.h).
 *
 * A frame's flow to the next kept frame is stored at a quarter of the size, over both frames' crops, in BC5
 * pages without mip levels. Each texel holds the motion divided by the flows' range, -1 to 1 stored as 0
 * to 1.
 *
 * Crops are packed into pages, texture arrays with square layers. The page size is the power of two, from the
 * picture's longer side to PAGE_MAX, that uses the least GPU memory, so a small flipbook doesn't leave most
 * of a large page empty.
 */
#include "flipbook_bake.h"

#include <stdlib.h>
#include <string.h>

#include "bc5_codec.h"
#include "tool_threads.h"

/* Largest page size, in pixels. */
#define PAGE_MAX 1024
/* Most pages in one texture array, since Vulkan only guarantees 256 layers. */
#define PAGES_MAX 256
/* GPUs store textures in tiles, so a page uses more memory than its pixels. On an Apple M4 Pro, a 128-pixel
 * page with 4 mip levels uses 1.5 times its size, because its small levels share a 16 KB block. The layout is
 * up to the driver, and tiles go up to 64 KB on other GPUs, so pages are sized for the worst case: each level
 * is rounded up to TILE_BYTES, and the levels smaller than that share one tile. On a 128-pixel test bake,
 * pages sized without padding would use twice the memory on such a GPU; sized for TILE_BYTES, they use a
 * fifth more than the best size on a GPU without padding. */
#define TILE_BYTES 65536.0

/* ---- Rebuilding frames, and the frames to keep ---- */

void flipbook_warp(const float* picture, const float* flow, double s, int width, int height, float* out) {
	for (int y = 0; y < height; ++y)
		for (int x = 0; x < width; ++x) {
			const size_t p = (size_t)y * width + x;
			const double sx = x + s * flow[p * 2], sy = y + s * flow[p * 2 + 1];
			const int x0 = (int)floor(sx), y0 = (int)floor(sy);
			const double fx = sx - x0, fy = sy - y0;
			double sums[2] = { 0, 0 };
			for (int j = 0; j < 4; ++j) {
				const int xx = x0 + (j & 1), yy = y0 + (j >> 1);
				const double weight = ((j & 1) ? fx : 1 - fx) * ((j >> 1) ? fy : 1 - fy);
				if (xx < 0 || yy < 0 || xx >= width || yy >= height)
					continue;
				sums[0] += weight * picture[((size_t)yy * width + xx) * 2];
				sums[1] += weight * picture[((size_t)yy * width + xx) * 2 + 1];
			}
			out[p * 2] = (float)sums[0], out[p * 2 + 1] = (float)sums[1];
		}
}

double flipbook_rebuild_error(const FlipbookFrame* a, const FlipbookFrame* b, const FlipbookFrame* c,
							  const float* flow, int width, int height, float* scratch) {
	const size_t count = (size_t)width * height;
	float *from_a = scratch, *from_c = scratch + count * 2;
	const double span = c->time - a->time, s = (b->time - a->time) / span;
	flipbook_warp(a->test, flow, -s, width, height, from_a);
	flipbook_warp(c->test, flow, 1 - s, width, height, from_c);
	double sum = 0;
	size_t compared = 0;
	for (size_t p = 0; p < count; ++p) {
		const double luminance = from_a[p * 2] * (1 - s) + from_c[p * 2] * s;
		const double alpha = from_a[p * 2 + 1] * (1 - s) + from_c[p * 2 + 1] * s;
		const double real_luminance = b->test[p * 2], real_alpha = b->test[p * 2 + 1];
		if (alpha < 0.01 && real_alpha < 0.01)
			continue;
		sum += fabs(luminance / (1 + luminance) - real_luminance / (1 + real_luminance)) +
			   fabs(alpha - real_alpha);
		++compared;
	}
	return compared ? sum / compared : 0;
}

/* Returns the largest motion of a flow, in pixels along x or y. */
static double largest_motion(const float* flow, size_t count) {
	double motion = 0;
	for (size_t p = 0; p < count * 2; ++p)
		motion = fmax(motion, fabs(flow[p]));
	return motion;
}

/* One frame's row of gaps (flipbook_gap_errors). */
typedef struct GapRows {
	const FlipbookFrame* frames;
	int count, width, height;
	double range;
	FlipbookGapFlow flow;
	void* context;
	double* errors;
} GapRows;

static void gap_row(void* context, int from, int thread) {
	(void)thread;
	const GapRows* job = context;
	const size_t pixels = (size_t)job->width * job->height;
	double* row = job->errors + (size_t)from * MAX_SPAN;
	float* gap = malloc(sizeof(float) * pixels * 2);
	float* scratch = malloc(sizeof(float) * pixels * 4);
	row[0] = 0; /* the next frame: nothing in between */
	for (int to = from + 2; to < job->count && to - from <= MAX_SPAN; ++to) {
		job->flow(job->context, from, to, gap);
		if (largest_motion(gap, pixels) > 0.9 * job->range)
			break;
		double worst = 0;
		for (int between = from + 1; between < to; ++between)
			worst =
				fmax(worst, flipbook_rebuild_error(&job->frames[from], &job->frames[between],
												   &job->frames[to], gap, job->width, job->height, scratch));
		row[to - from - 1] = worst;
	}
	free(gap), free(scratch);
}

double* flipbook_gap_errors(const FlipbookFrame* frames, int count, FlipbookGapFlow flow, void* context,
							int width, int height, double range) {
	double* errors = malloc(sizeof(double) * MAX_SPAN * (size_t)(count > 0 ? count : 1));
	for (size_t e = 0; e < (size_t)MAX_SPAN * (size_t)(count > 0 ? count : 1); ++e)
		errors[e] = INFINITY;
	GapRows job = { frames, count, width, height, range, flow, context, errors };
	parallel_for(count - 1, gap_row, &job);
	return errors;
}

int flipbook_pick_frames(const double* errors, const int* numbers, int count, double max_error, uint8_t* keep,
						 int print) {
	memset(keep, 0, (size_t)count);
	keep[0] = 1;
	int kept = 1, from = 0;
	while (from < count - 1) {
		int next = from + 1;
		double next_error = 0;
		for (int to = from + 2; to < count && to - from <= MAX_SPAN; ++to) {
			const double error = errors[(size_t)from * MAX_SPAN + (size_t)(to - from - 1)];
			if (error > max_error)
				break;
			next = to, next_error = error;
		}
		if (print)
			printf("KEEP frame %d, then %d (%d skipped, largest error %.4f)\n", numbers[from], numbers[next],
				   next - from - 1, next_error);
		keep[next] = 1, ++kept, from = next;
	}
	return kept;
}

/* ---- Crops ---- */

void flipbook_align_crop(int x0, int y0, int x1, int y1, int width, int height, Crop* crop) {
	x0 = (x0 - GUTTER) / CROP_ALIGN * CROP_ALIGN, y0 = (y0 - GUTTER) / CROP_ALIGN * CROP_ALIGN;
	x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
	x1 = (x1 + GUTTER + CROP_ALIGN) / CROP_ALIGN * CROP_ALIGN,
	y1 = (y1 + GUTTER + CROP_ALIGN) / CROP_ALIGN * CROP_ALIGN;
	x1 = x1 > width ? width : x1, y1 = y1 > height ? height : y1;
	crop->x = x0, crop->y = y0, crop->width = x1 - x0, crop->height = y1 - y0;
}

void flipbook_crop_flow(const float* flow, const Crop* a, const Crop* b, int width, double range, Crop* out) {
	if (!a->width && !b->width)
		return;
	/* bounding box of both crops */
	int x0 = a->width ? a->x : b->x, y0 = a->width ? a->y : b->y;
	int x1 = a->width ? a->x + a->width : b->x + b->width,
		y1 = a->width ? a->y + a->height : b->y + b->height;
	if (a->width && b->width) {
		x0 = b->x < x0 ? b->x : x0, y0 = b->y < y0 ? b->y : y0;
		x1 = b->x + b->width > x1 ? b->x + b->width : x1, y1 = b->y + b->height > y1 ? b->y + b->height : y1;
	}
	out->x = x0 / FLOW_DIVISOR, out->y = y0 / FLOW_DIVISOR;
	out->width = (x1 - x0) / FLOW_DIVISOR, out->height = (y1 - y0) / FLOW_DIVISOR;
	uint8_t* rgba = malloc((size_t)out->width * out->height * 4);
	for (int y = 0; y < out->height; ++y)
		for (int x = 0; x < out->width; ++x) {
			double motion[2] = { 0, 0 };
			for (int dy = 0; dy < FLOW_DIVISOR; ++dy)
				for (int dx = 0; dx < FLOW_DIVISOR; ++dx) {
					const size_t q = ((size_t)((out->y + y) * FLOW_DIVISOR + dy) * width +
									  (out->x + x) * FLOW_DIVISOR + dx) *
									 2;
					motion[0] += flow[q], motion[1] += flow[q + 1];
				}
			uint8_t* o = rgba + ((size_t)y * out->width + x) * 4;
			for (int e = 0; e < 2; ++e)
				o[e] = byte_of_unit(motion[e] / (FLOW_DIVISOR * FLOW_DIVISOR) / range * 0.5 + 0.5);
			o[2] = 0, o[3] = 255;
		}
	const size_t bytes = bc5_codec_image_size(out->width, out->height);
	out->blocks[0][0] = malloc(bytes);
	bc5_codec_encode_image_from_rgba(out->blocks[0][0], bytes, rgba, out->width, out->height);
	free(rgba);
}

void flipbook_free_crop(Crop* crop) {
	for (int map = 0; map < CROP_MAPS; ++map)
		for (int level = 0; level < LEVELS; ++level)
			free(crop->blocks[map][level]), crop->blocks[map][level] = NULL;
}

/* ---- Pages ---- */

/* Shelf-packs rectangles (multiples of CROP_ALIGN) into pages of `size` pixels, tallest first. Writes each
 * one's page (-1 for empty rectangles) and position. Returns the number of pages. */
static int pack_rectangles(int count, const int* widths, const int* heights, int size, int* page, int* x,
						   int* y) {
	int* order = malloc(sizeof(int) * (size_t)(count > 0 ? count : 1));
	for (int i = 0; i < count; ++i)
		order[i] = i;
	for (int i = 1; i < count; ++i)
		for (int j = i; j > 0 && heights[order[j]] > heights[order[j - 1]]; --j) {
			const int swap = order[j];
			order[j] = order[j - 1], order[j - 1] = swap;
		}
	int pages = 0, shelf_x = 0, shelf_y = 0, shelf_height = 0;
	for (int k = 0; k < count; ++k) {
		const int i = order[k];
		if (widths[i] == 0) {
			page[i] = -1, x[i] = y[i] = 0;
			continue;
		}
		if (!pages)
			pages = 1;
		if (shelf_x + widths[i] > size)
			shelf_x = 0, shelf_y += shelf_height, shelf_height = 0;
		if (shelf_y + heights[i] > size)
			++pages, shelf_x = shelf_y = shelf_height = 0;
		page[i] = pages - 1, x[i] = shelf_x, y[i] = shelf_y;
		shelf_x += widths[i];
		shelf_height = heights[i] > shelf_height ? heights[i] : shelf_height;
	}
	free(order);
	return pages;
}

double flipbook_page_bytes(int size, int levels) {
	double tiles = 0, small = 0;
	for (int level = 0; level < levels; ++level) {
		const double bytes = (double)(size >> level) * (size >> level);
		if (bytes >= TILE_BYTES)
			tiles += ceil(bytes / TILE_BYTES);
		else
			small += bytes;
	}
	return (tiles + ceil(small / TILE_BYTES)) * TILE_BYTES;
}

/* The crops' sizes of each kind, and room for a packing's result. */
typedef struct Packing {
	int *widths, *heights; /* kind k's crops start at k * count */
	int *page, *x, *y;
} Packing;

/* Packs kind k's crops into pages of the flipbook's page size `size`. Returns the number of pages. */
static int pack_kind(const Packing* s, const CropPages* kind, int k, int count, int size) {
	return pack_rectangles(count, s->widths + (size_t)k * count, s->heights + (size_t)k * count,
						   size / kind->divisor, s->page, s->x, s->y);
}

/* Returns the page size that uses the least memory (flipbook_page_bytes). On a 128-pixel test bake, 512-pixel
 * pages used less memory than the best size in steps of CROP_ALIGN (896) with tiles of up to 16 KB, and 2%
 * more with 64 KB tiles. */
static int best_page_size(const Packing* s, const CropPages* kinds, int kind_count, int count, int side) {
	const int top = side > PAGE_MAX ? side : PAGE_MAX;
	int best = top;
	double least = -1;
	for (int size = top; size >= side; size /= 2) {
		int too_many = 0;
		double bytes = 0;
		for (int k = 0; k < kind_count; ++k) {
			const int pages = pack_kind(s, &kinds[k], k, count, size);
			too_many |= pages > PAGES_MAX;
			bytes += kinds[k].arrays * (pages > 0 ? pages : 1) *
					 flipbook_page_bytes(size / kinds[k].divisor, kinds[k].levels);
		}
		if (size != top && too_many)
			continue;
		if (least < 0 || bytes < least)
			least = bytes, best = size;
	}
	return best;
}

int flipbook_place_pages(CropPages* kinds, int kind_count, int count, int side) {
	int* sizes = malloc(sizeof(int) * (size_t)count * (2 * (size_t)kind_count + 3));
	Packing s = { sizes, sizes + (size_t)kind_count * count, sizes + 2 * (size_t)kind_count * count,
				  sizes + (2 * (size_t)kind_count + 1) * count,
				  sizes + (2 * (size_t)kind_count + 2) * count };
	for (int k = 0; k < kind_count; ++k)
		for (int i = 0; i < count; ++i)
			s.widths[(size_t)k * count + i] = kinds[k].crops[i].width,
										 s.heights[(size_t)k * count + i] = kinds[k].crops[i].height;
	const int size = best_page_size(&s, kinds, kind_count, count, side);
	for (int k = 0; k < kind_count; ++k) {
		kinds[k].pages = pack_kind(&s, &kinds[k], k, count, size);
		for (int i = 0; i < count; ++i) {
			Crop* crop = &kinds[k].crops[i];
			crop->page = s.page[i], crop->page_x = s.x[i], crop->page_y = s.y[i];
		}
	}
	free(sizes);
	return size;
}

uint8_t* flipbook_page_level(const Crop* crops, int count, int map, int pages, int side, int level,
							 const uint8_t empty[16], size_t* bytes) {
	const int blocks_wide = side / 4;
	const size_t page_size = (size_t)blocks_wide * blocks_wide * 16;
	uint8_t* data = malloc(page_size * (size_t)pages);
	for (size_t b = 0; b < (size_t)blocks_wide * blocks_wide * (size_t)pages; ++b)
		memcpy(data + b * 16, empty, 16);
	for (int i = 0; i < count; ++i) {
		const Crop* crop = &crops[i];
		if (!crop->width || crop->page < 0)
			continue;
		const int crop_wide = (crop->width >> level) / 4, crop_tall = (crop->height >> level) / 4;
		const int x = (crop->page_x >> level) / 4, y = (crop->page_y >> level) / 4;
		const uint8_t* source = crop->blocks[map][level];
		for (int row = 0; row < crop_tall; ++row)
			memcpy(data + page_size * (size_t)crop->page + ((size_t)(y + row) * blocks_wide + x) * 16,
				   source + (size_t)row * crop_wide * 16, (size_t)crop_wide * 16);
	}
	*bytes = page_size * (size_t)pages;
	return data;
}

/* ---- Report ---- */

void flipbook_step_end(StepTimes* steps, const char* name) {
	const double now = now_s();
	if (steps->count < 12)
		steps->name[steps->count] = name, steps->seconds[steps->count++] = now - steps->mark;
	steps->mark = now;
}

void flipbook_print_done(const StepTimes* steps, double start) {
	printf("DONE in %.1f s:", now_s() - start);
	for (int s = 0; s < steps->count; ++s)
		printf("%s %s %.1f s", s ? "," : "", steps->name[s], steps->seconds[s]);
	printf("\n");
}

/* ---- YAML ---- */

void flipbook_write_crop(FILE* yaml, const char* prefix, const Crop* crop) {
	fprintf(yaml, ", %spage: %d, %srect: [%d, %d, %d, %d], %sat: [%d, %d]", prefix,
			crop->width ? crop->page : -1, prefix, crop->page_x, crop->page_y, crop->width, crop->height,
			prefix, crop->x, crop->y);
}
