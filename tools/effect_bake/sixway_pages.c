/*
 * Textures of a six-way flipbook (sixway.h).
 *
 * Each frame's maps are cropped to its smoke and fire, with an empty border of GUTTER pixels, in steps of CROP_ALIGN
 * pixels, so the crop starts and ends on 4 x 4 blocks at each of its LEVELS mip levels. Each crop is compressed with
 * its own mip levels, so crops never bleed into each other, and its blocks are then copied into pages: texture arrays
 * with square layers. The page size is the power of two, from the picture width to PAGE_MAX, that uses the least GPU
 * memory, so a small flipbook doesn't leave most of a large page empty. The maps are:
 *   light: BC6H, the light of the six responses added up, RGB: the smoke's colour and brightness;
 *   shares: BC7, how much of that light each response gives, from +X, -X, +Y and -Y: its luminance over the
 *     luminance of their sum;
 *   shape: BC7, the share of +Z (-Z has the rest, so the six add up to 1), the opacity, and where the smoke starts and
 *     ends (toward the viewer, divided by half the picture width, -1 to 1 stored as 0 to 1), extended into pixels
 *     without smoke from their neighbours;
 *   fire: BC6H, in separate crops and pages, around the pixels whose fire is brighter than FIRE_VISIBLE times the
 *     explosion's brightest. Frames without such fire have no fire crop.
 * A pixel's light from a set of lights is then the light map times the six shares, each weighted by the light from its
 * side: three reads per frame for the smoke.
 * Each frame's flow to the next kept frame covers both frames' crops at a quarter of the size, in pages a quarter of
 * the size: BC5, the motion divided by FLOW_RANGE times the picture width, -1 to 1 stored as 0 to 1, without mip
 * levels.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bc5_codec.h"
#include "bc6h_codec.h"
#include "bc7_codec.h"
#include "ktx2_writer.h"
#include "sixway.h"
#include "tool_text.h"

/* Empty border around each crop, in pixels. */
#define GUTTER 8
/* Largest page size, in pixels. */
#define PAGE_MAX 1024
/* Most pages in one texture array, since Vulkan only guarantees 256 layers. */
#define PAGES_MAX 256
/* Pixels added around a frame's content when finding its cells: the crop gutter, which the filtering of the coarsest
 * mip level reads. */
#define CELL_GROW 8
/* GPUs store textures in tiles, so a page uses more memory than its pixels. On an Apple M4 Pro, a 128-pixel page with
 * 4 mip levels uses 1.5 times its size, because its small levels share a 16 KB block. The layout is up to the driver,
 * and tiles go up to 64 KB on other GPUs, so pages are sized for the worst case: each level is rounded up to
 * TILE_BYTES, and the levels smaller than that share one tile. On a 128-pixel test bake, pages sized without padding
 * would use twice the memory on such a GPU; sized for TILE_BYTES, they use a fifth more than the best size on a GPU
 * without padding. */
#define TILE_BYTES 65536.0

static const double LUMINANCE[3] = { 0.2126, 0.7152, 0.0722 };

static double luminance_of(const float* rgb) {
	return rgb[0] * LUMINANCE[0] + rgb[1] * LUMINANCE[1] + rgb[2] * LUMINANCE[2];
}

/* Halves a picture of `channels` channels by averaging each 2 x 2 pixels. */
static void halve(const float* in, int width, int height, int channels, float* out) {
	for (int y = 0; y < height / 2; ++y)
		for (int x = 0; x < width / 2; ++x)
			for (int c = 0; c < channels; ++c) {
				const float* a = in + ((size_t)(2 * y) * width + 2 * x) * channels + c;
				out[((size_t)y * (width / 2) + x) * channels + c] =
					0.25f * (a[0] + a[channels] + a[(size_t)width * channels] + a[(size_t)width * channels + channels]);
			}
}

/* Grows the box x0..x1, y0..y1 (inclusive) by GUTTER, rounds it out to multiples of CROP_ALIGN, and clamps it to the
 * picture. */
static void align_crop(int x0, int y0, int x1, int y1, int pixels, Crop* crop) {
	x0 = (x0 - GUTTER) / CROP_ALIGN * CROP_ALIGN, y0 = (y0 - GUTTER) / CROP_ALIGN * CROP_ALIGN;
	x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
	x1 = (x1 + GUTTER + CROP_ALIGN) / CROP_ALIGN * CROP_ALIGN, y1 = (y1 + GUTTER + CROP_ALIGN) / CROP_ALIGN * CROP_ALIGN;
	x1 = x1 > pixels ? pixels : x1, y1 = y1 > pixels ? pixels : y1;
	crop->x = x0, crop->y = y0, crop->width = x1 - x0, crop->height = y1 - y0;
}

/* ---- Frame crops ---- */

/* Finds the aligned bounding box of the pixels with smoke or fire. Returns 0 if there are none. */
static int crop_box(const float* maps, int pixels, Crop* crop) {
	double fire_peak = 0;
	for (size_t p = 0; p < (size_t)pixels * pixels; ++p)
		fire_peak = fmax(fire_peak, luminance_of(maps + p * MAP_CHANNELS + MAP_FIRE));
	int x0 = pixels, y0 = pixels, x1 = -1, y1 = -1;
	for (int y = 0; y < pixels; ++y)
		for (int x = 0; x < pixels; ++x) {
			const float* m    = maps + ((size_t)y * pixels + x) * MAP_CHANNELS;
			const double fire = luminance_of(m + MAP_FIRE);
			if (m[MAP_ALPHA] > 1.0f / 1024.0f || (fire_peak > 0 && fire > 1e-5 * fire_peak))
				x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1, y0 = y < y0 ? y : y0, y1 = y > y1 ? y : y1;
		}
	if (x1 < 0) {
		crop->x = crop->y = crop->width = crop->height = 0;
		return 0;
	}
	align_crop(x0, y0, x1, y1, pixels, crop);
	return 1;
}

/* Per-pixel inputs of a crop's textures. */
enum {
	CROP_RESPONSES = 0, /* luminance of the 6 responses */
	CROP_LIGHT_SUM = 6, /* sum of the 6 responses, RGB: the pixel's colour */
	CROP_ALPHA     = 12,
	CROP_START     = 13,
	CROP_END       = 14,
	CROP_CHANNELS  = 15
};

static float* crop_sources(const float* maps, int pixels, const Crop* crop) {
	const int width = crop->width, height = crop->height;
	float*    sources = malloc(sizeof(float) * (size_t)width * height * CROP_CHANNELS);
	for (int y = 0; y < height; ++y)
		for (int x = 0; x < width; ++x) {
			const float* m   = maps + ((size_t)(y + crop->y) * pixels + x + crop->x) * MAP_CHANNELS;
			float*       out = sources + ((size_t)y * width + x) * CROP_CHANNELS;
			out[CROP_LIGHT_SUM] = out[CROP_LIGHT_SUM + 1] = out[CROP_LIGHT_SUM + 2] = 0.0f;
			for (int d = 0; d < 6; ++d) {
				const float* rgb        = m + MAP_LIGHT + d * 3;
				out[CROP_RESPONSES + d] = (float)luminance_of(rgb);
				for (int c = 0; c < 3; ++c)
					out[CROP_LIGHT_SUM + c] += rgb[c];
			}
			out[CROP_ALPHA] = m[MAP_ALPHA], out[CROP_START] = m[MAP_DEPTH_START], out[CROP_END] = m[MAP_DEPTH_END];
		}
	return sources;
}

/* Extends the depth range into pixels without smoke: each pass gives every empty pixel the mean of its neighbours
 * that have a value, until every pixel has one. */
static void fill_depths(float* sources, int width, int height) {
	const size_t count = (size_t)width * height;
	uint8_t*     has   = malloc(count);
	uint8_t*     next  = malloc(count);
	int          left  = 0;
	for (size_t p = 0; p < count; ++p)
		left += !(has[p] = sources[p * CROP_CHANNELS + CROP_ALPHA] > 0.01f);
	for (int pass = 0; left && pass < width + height; ++pass) {
		memcpy(next, has, count);
		for (int y = 0; y < height; ++y)
			for (int x = 0; x < width; ++x) {
				const size_t p = (size_t)y * width + x;
				if (has[p])
					continue;
				double start = 0, end = 0;
				int    neighbours = 0;
				for (int dy = -1; dy <= 1; ++dy)
					for (int dx = -1; dx <= 1; ++dx) {
						const int xx = x + dx, yy = y + dy;
						if (xx < 0 || yy < 0 || xx >= width || yy >= height || !has[(size_t)yy * width + xx])
							continue;
						const float* neighbour = sources + ((size_t)yy * width + xx) * CROP_CHANNELS;
						start += neighbour[CROP_START], end += neighbour[CROP_END], ++neighbours;
					}
				if (neighbours) {
					sources[p * CROP_CHANNELS + CROP_START] = (float)(start / neighbours);
					sources[p * CROP_CHANNELS + CROP_END]   = (float)(end / neighbours);
					next[p]                                 = 1;
					--left;
				}
			}
		memcpy(has, next, count);
	}
	free(has);
	free(next);
}

static uint8_t to_byte(double value) {
	return (uint8_t)lrint(fmin(fmax(value, 0.0), 1.0) * 255);
}

/* Compresses one mip level of a crop's maps. `half` is half the picture width, in metres. */
static void compress_level(const float* sources, int width, int height, double half, Crop* crop, int level) {
	const size_t count     = (size_t)width * height;
	float*       light     = malloc(sizeof(float) * count * 3);
	uint8_t*     shares    = malloc(count * 4);
	uint8_t*     shape     = malloc(count * 4);
	for (size_t p = 0; p < count; ++p) {
		const float* s = sources + p * CROP_CHANNELS;
		double       share[6], sum = 0.0;
		for (int d = 0; d < 6; ++d)
			sum += share[d] = fmax(s[CROP_RESPONSES + d], 0.0);
		for (int d = 0; d < 6; ++d)
			share[d] = sum > 0.0 ? share[d] / sum : 1.0 / 6.0;
		for (int c = 0; c < 3; ++c)
			light[p * 3 + c] = fmaxf(s[CROP_LIGHT_SUM + c], 0.0f);
		for (int d = 0; d < 4; ++d)
			shares[p * 4 + d] = to_byte(share[d]);
		shape[p * 4 + 0] = to_byte(share[4]);
		shape[p * 4 + 1] = to_byte(s[CROP_ALPHA]);
		shape[p * 4 + 2] = to_byte(s[CROP_START] / half * 0.5 + 0.5);
		shape[p * 4 + 3] = to_byte(s[CROP_END] / half * 0.5 + 0.5);
	}
	/* every format here uses one byte per pixel */
	const size_t bytes = bc7_codec_image_size(width, height);
	for (int map = 0; map < MAPS; ++map)
		if (map != MAP_FIRE_PAGES) /* fire has separate crops */
			crop->blocks[map][level] = malloc(bytes);
	bc6h_codec_encode_image(crop->blocks[MAP_LIGHT_SUM][level], bytes, light, width, height, BC6H_QUALITY_MED);
	bc7_codec_encode_image(crop->blocks[MAP_SHARES][level], bytes, shares, width, height, BC7_QUALITY_MED);
	bc7_codec_encode_image(crop->blocks[MAP_SHAPE][level], bytes, shape, width, height, BC7_QUALITY_MED);
	free(light), free(shares), free(shape);
}

int sixway_crop_frame(const float* maps, int pixels, double half, Crop* crop) {
	if (!crop_box(maps, pixels, crop))
		return 0;
	int    width = crop->width, height = crop->height;
	float* sources = crop_sources(maps, pixels, crop);
	fill_depths(sources, width, height);
	for (int level = 0; level < LEVELS; ++level) {
		compress_level(sources, width, height, half, crop, level);
		if (level + 1 == LEVELS)
			break;
		float* halved = malloc(sizeof(float) * ((size_t)width * height / 4) * CROP_CHANNELS);
		halve(sources, width, height, CROP_CHANNELS, halved);
		free(sources);
		sources = halved, width /= 2, height /= 2;
	}
	free(sources);
	return 1;
}

float* sixway_crop_fire(const float* maps, int pixels, const Crop* crop, double* peak) {
	float* fire = malloc(sizeof(float) * (size_t)crop->width * crop->height * 3);
	for (int y = 0; y < crop->height; ++y)
		for (int x = 0; x < crop->width; ++x) {
			const float* m   = maps + ((size_t)(crop->y + y) * pixels + crop->x + x) * MAP_CHANNELS;
			float*       out = fire + ((size_t)y * crop->width + x) * 3;
			out[0] = m[MAP_FIRE], out[1] = m[MAP_FIRE + 1], out[2] = m[MAP_FIRE + 2];
			*peak  = fmax(*peak, 0.2126 * m[MAP_FIRE] + 0.7152 * m[MAP_FIRE + 1] + 0.0722 * m[MAP_FIRE + 2]);
		}
	return fire;
}

int sixway_crop_fire_pages(const float* fire, const Crop* crop, int pixels, double threshold, Crop* out) {
	int x0 = pixels, y0 = pixels, x1 = -1, y1 = -1;
	for (int y = 0; y < crop->height; ++y)
		for (int x = 0; x < crop->width; ++x)
			if (luminance_of(fire + ((size_t)y * crop->width + x) * 3) > threshold) {
				const int px = crop->x + x, py = crop->y + y;
				x0 = px < x0 ? px : x0, x1 = px > x1 ? px : x1, y0 = py < y0 ? py : y0, y1 = py > y1 ? py : y1;
			}
	memset(out, 0, sizeof *out);
	if (x1 < 0)
		return 0;
	align_crop(x0, y0, x1, y1, pixels, out);
	int    width = out->width, height = out->height;
	float* rgb   = calloc((size_t)width * height * 3, sizeof(float));
	for (int y = 0; y < height; ++y)
		for (int x = 0; x < width; ++x) {
			const int cx = out->x + x - crop->x, cy = out->y + y - crop->y;
			if (cx >= 0 && cy >= 0 && cx < crop->width && cy < crop->height)
				memcpy(rgb + ((size_t)y * width + x) * 3, fire + ((size_t)cy * crop->width + cx) * 3, sizeof(float) * 3);
		}
	for (int level = 0; level < LEVELS; ++level) {
		const size_t bytes        = bc7_codec_image_size(width, height);
		out->blocks[0][level] = malloc(bytes);
		bc6h_codec_encode_image(out->blocks[0][level], bytes, rgb, width, height, BC6H_QUALITY_MED);
		if (level + 1 == LEVELS)
			break;
		float* halved = malloc(sizeof(float) * (size_t)(width / 2) * (height / 2) * 3);
		halve(rgb, width, height, 3, halved);
		free(rgb);
		rgb = halved, width /= 2, height /= 2;
	}
	free(rgb);
	return 1;
}

void sixway_crop_flow(const float* flow, const Crop* a, const Crop* b, int pixels, Crop* out) {
	if (!a->width && !b->width)
		return;
	/* bounding box of both crops */
	int x0 = a->width ? a->x : b->x, y0 = a->width ? a->y : b->y;
	int x1 = a->width ? a->x + a->width : b->x + b->width, y1 = a->width ? a->y + a->height : b->y + b->height;
	if (a->width && b->width) {
		x0 = b->x < x0 ? b->x : x0, y0 = b->y < y0 ? b->y : y0;
		x1 = b->x + b->width > x1 ? b->x + b->width : x1, y1 = b->y + b->height > y1 ? b->y + b->height : y1;
	}
	out->x = x0 / FLOW_DIVISOR, out->y = y0 / FLOW_DIVISOR;
	out->width = (x1 - x0) / FLOW_DIVISOR, out->height = (y1 - y0) / FLOW_DIVISOR;
	const double range = FLOW_RANGE * pixels;
	uint8_t*     rgba  = malloc((size_t)out->width * out->height * 4);
	for (int y = 0; y < out->height; ++y)
		for (int x = 0; x < out->width; ++x) {
			double motion[2] = { 0, 0 };
			for (int dy = 0; dy < FLOW_DIVISOR; ++dy)
				for (int dx = 0; dx < FLOW_DIVISOR; ++dx) {
					const size_t q = ((size_t)((out->y + y) * FLOW_DIVISOR + dy) * pixels + (out->x + x) * FLOW_DIVISOR + dx) * 2;
					motion[0] += flow[q], motion[1] += flow[q + 1];
				}
			uint8_t* o = rgba + ((size_t)y * out->width + x) * 4;
			for (int e = 0; e < 2; ++e)
				o[e] = to_byte(motion[e] / (FLOW_DIVISOR * FLOW_DIVISOR) / range * 0.5 + 0.5);
			o[2] = 0, o[3] = 255;
		}
	const size_t bytes = bc5_codec_image_size(out->width, out->height);
	out->blocks[0][0]  = malloc(bytes);
	bc5_codec_encode_image_from_rgba(out->blocks[0][0], bytes, rgba, out->width, out->height);
	free(rgba);
}

void sixway_free_crop(Crop* crop) {
	for (int map = 0; map < MAPS; ++map)
		for (int level = 0; level < LEVELS; ++level)
			free(crop->blocks[map][level]), crop->blocks[map][level] = NULL;
}

/* ---- Cells drawn for each frame step ---- */

/* Marks a frame's content: pixels with smoke (opacity over 1/1024) or fire over `threshold`, grown by CELL_GROW
 * pixels. */
static uint8_t* frame_content(const SixwayFrame* frame, const Crop* crop, int pixels, double threshold) {
	const size_t count = (size_t)pixels * pixels;
	uint8_t*     has   = calloc(count, 1);
	uint8_t*     out   = calloc(count, 1);
	for (size_t p = 0; p < count; ++p)
		has[p] = frame->test[p * 2 + 1] > 1.0f / 1024.0f;
	if (frame->fire)
		for (int y = 0; y < crop->height; ++y)
			for (int x = 0; x < crop->width; ++x)
				if (luminance_of(frame->fire + ((size_t)y * crop->width + x) * 3) > threshold)
					has[(size_t)(crop->y + y) * pixels + crop->x + x] = 1;
	/* grow along x, then along y */
	uint8_t* along_x = calloc(count, 1);
	for (int y = 0; y < pixels; ++y)
		for (int x = 0; x < pixels; ++x)
			if (has[(size_t)y * pixels + x])
				for (int d = x - CELL_GROW < 0 ? 0 : x - CELL_GROW; d <= x + CELL_GROW && d < pixels; ++d)
					along_x[(size_t)y * pixels + d] = 1;
	for (int y = 0; y < pixels; ++y)
		for (int x = 0; x < pixels; ++x)
			if (along_x[(size_t)y * pixels + x])
				for (int d = y - CELL_GROW < 0 ? 0 : y - CELL_GROW; d <= y + CELL_GROW && d < pixels; ++d)
					out[(size_t)d * pixels + x] = 1;
	free(has), free(along_x);
	return out;
}

/* Marks the cells (CELL pixels square) where, for some s during the step, frame a (content `a`) moved forward along
 * `flow` by s, or frame b (content `b`, NULL for none) moved back by 1 - s, has content, as the shader samples them. */
static uint8_t* step_cell_grid(const uint8_t* a, const uint8_t* b, const float* flow, int pixels) {
	const int n     = pixels / CELL;
	uint8_t*  cells = calloc((size_t)n * n, 1);
	for (int y = 0; y < pixels; ++y)
		for (int x = 0; x < pixels; ++x) {
			uint8_t*    cell  = &cells[(size_t)(y / CELL) * n + x / CELL];
			const int   steps = flow && b ? 8 : 0;
			const float mx = flow ? flow[((size_t)y * pixels + x) * 2] : 0.0f, my = flow ? flow[((size_t)y * pixels + x) * 2 + 1] : 0.0f;
			for (int j = 0; j <= steps && !*cell; ++j) {
				const float s  = steps ? (float)j / steps : 0.0f;
				const int   ax = (int)lrintf(x - s * mx), ay = (int)lrintf(y - s * my);
				if (ax >= 0 && ay >= 0 && ax < pixels && ay < pixels && a[(size_t)ay * pixels + ax])
					*cell = 1;
				if (b && steps) {
					const int bx = (int)lrintf(x + (1 - s) * mx), by = (int)lrintf(y + (1 - s) * my);
					if (bx >= 0 && by >= 0 && bx < pixels && by < pixels && b[(size_t)by * pixels + bx])
						*cell = 1;
				}
			}
		}
	return cells;
}

/* Growable list of rectangles, 4 bytes each. */
typedef struct Rectangles {
	uint8_t* bytes;
	int      count, capacity;
} Rectangles;

static uint8_t* add_rectangle(Rectangles* list) {
	if (list->count == list->capacity) {
		list->capacity = list->capacity ? list->capacity * 2 : 1024;
		list->bytes    = realloc(list->bytes, (size_t)list->capacity * 4);
	}
	return list->bytes + (size_t)list->count++ * 4;
}

/* Merges marked cells into rectangles: runs along each row, where a run identical to one in the row above extends
 * that rectangle. Returns the number of rectangles added. */
static int merge_cells(const uint8_t* cells, int n, Rectangles* list) {
	int added = 0, open_first = list->count, open_end = list->count;
	for (int y = 0; y < n; ++y) {
		for (int x = 0; x < n;) {
			if (!cells[(size_t)y * n + x]) {
				++x;
				continue;
			}
			int end = x;
			while (end < n && cells[(size_t)y * n + end])
				++end;
			int extended = 0;
			for (int r = open_first; r < open_end && !extended; ++r) {
				uint8_t* rectangle = list->bytes + (size_t)r * 4;
				if (rectangle[0] == x && rectangle[2] == end && rectangle[3] == y)
					rectangle[3] = (uint8_t)(y + 1), extended = 1;
			}
			if (!extended) {
				uint8_t* rectangle = add_rectangle(list);
				rectangle[0] = (uint8_t)x, rectangle[1] = (uint8_t)y, rectangle[2] = (uint8_t)end, rectangle[3] = (uint8_t)(y + 1);
				++added;
			}
			x = end;
		}
		/* rectangles that can still grow: those that reach this row */
		int keep = list->count;
		for (int r = open_first; r < list->count; ++r)
			if (list->bytes[(size_t)r * 4 + 3] == y + 1) {
				keep = r;
				break;
			}
		open_first = keep, open_end = list->count;
	}
	return added;
}

uint8_t* sixway_step_cells(const SixwayFrame* frames, const Crop* crops, int count, int pixels, double fire_threshold, int* first,
						   int* rectangles, int* total) {
	Rectangles list    = { NULL, 0, 0 };
	uint8_t*   content = crops[0].width ? frame_content(&frames[0], &crops[0], pixels, fire_threshold) : NULL;
	for (int i = 0; i < count; ++i) {
		uint8_t* next = i + 1 < count && crops[i + 1].width ? frame_content(&frames[i + 1], &crops[i + 1], pixels, fire_threshold) : NULL;
		first[i]      = list.count;
		rectangles[i] = 0;
		if (content || next) {
			uint8_t* empty = content ? NULL : calloc((size_t)pixels * pixels, 1);
			uint8_t* cells = step_cell_grid(content ? content : empty, next, i + 1 < count ? frames[i].flow : NULL, pixels);
			rectangles[i]  = merge_cells(cells, pixels / CELL, &list);
			free(cells), free(empty);
		}
		free(content);
		content = next;
	}
	free(content);
	*total = list.count;
	return list.bytes;
}

/* ---- Pages ---- */

/* Shelf-packs rectangles (multiples of CROP_ALIGN) into pages of `size` pixels, tallest first. Writes each one's page
 * (-1 for empty rectangles) and position. Returns the number of pages. */
static int pack_rectangles(int count, const int* widths, const int* heights, int size, int* page, int* x, int* y) {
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

/* Returns the memory one page of a map uses with `levels` mip levels: one byte per pixel (BC5, BC6H and BC7), padded
 * to the worst-case tile size (TILE_BYTES). */
static double page_bytes(int size, int levels) {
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

/* Sizes of the map, fire and flow crops, for the packing. */
typedef struct CropSizes {
	int *width, *height, *fire_width, *fire_height, *flow_width, *flow_height;
	int *page, *x, *y; /* packing result */
} CropSizes;

/* Returns the page size that uses the least memory (page_bytes), among PAGE_MAX and the powers of two below it down
 * to the picture width (or that width, if larger), with at most PAGES_MAX pages per map. On a tie, picks the larger
 * size. Each map has at least one page. On a 128-pixel test bake, 512-pixel pages used less memory than the best size
 * in steps of CROP_ALIGN (896) with tiles of up to 16 KB, and 2% more with 64 KB tiles. */
static int best_page_size(const CropSizes* s, int count, int pixels) {
	const int top   = pixels > PAGE_MAX ? pixels : PAGE_MAX;
	int       best  = top;
	double    least = -1;
	for (int size = top; size >= pixels; size /= 2) {
		const int maps  = pack_rectangles(count, s->width, s->height, size, s->page, s->x, s->y);
		const int fire  = pack_rectangles(count, s->fire_width, s->fire_height, size, s->page, s->x, s->y);
		const int flows = pack_rectangles(count, s->flow_width, s->flow_height, size / FLOW_DIVISOR, s->page, s->x, s->y);
		if (size != top && (maps > PAGES_MAX || fire > PAGES_MAX || flows > PAGES_MAX))
			continue;
		const double bytes = (4.0 * (maps > 0 ? maps : 1) + (fire > 0 ? fire : 1)) * page_bytes(size, LEVELS) +
							 (flows > 0 ? flows : 1) * page_bytes(size / FLOW_DIVISOR, 1);
		if (least < 0 || bytes < least)
			least = bytes, best = size;
	}
	return best;
}

static int place(Crop* crops, int count, const int* widths, const int* heights, int size, const CropSizes* s) {
	const int pages = pack_rectangles(count, widths, heights, size, s->page, s->x, s->y);
	for (int i = 0; i < count; ++i)
		crops[i].page = s->page[i], crops[i].page_x = s->x[i], crops[i].page_y = s->y[i];
	return pages;
}

Pages sixway_place_pages(Crop* crops, Crop* fires, Crop* flows, int count, int pixels) {
	int*      sizes = malloc(sizeof(int) * (size_t)count * 9);
	CropSizes s     = { sizes,             sizes + count,     sizes + 2 * count, sizes + 3 * count, sizes + 4 * count,
						sizes + 5 * count, sizes + 6 * count, sizes + 7 * count, sizes + 8 * count };
	for (int i = 0; i < count; ++i) {
		s.width[i] = crops[i].width, s.height[i] = crops[i].height;
		s.fire_width[i] = fires[i].width, s.fire_height[i] = fires[i].height;
		s.flow_width[i] = flows[i].width, s.flow_height[i] = flows[i].height;
	}
	Pages pages;
	pages.size       = best_page_size(&s, count, pixels);
	pages.maps       = place(crops, count, s.width, s.height, pages.size, &s);
	pages.flows      = place(flows, count, s.flow_width, s.flow_height, pages.size / FLOW_DIVISOR, &s);
	const int fire   = place(fires, count, s.fire_width, s.fire_height, pages.size, &s);
	/* a texture array has at least one page */
	pages.fire = fire > 0 ? fire : 1;
	free(sizes);
	return pages;
}

double sixway_pages_padded_bytes(const Pages* pages) {
	return (3.0 * pages->maps + pages->fire) * page_bytes(pages->size, LEVELS) + pages->flows * page_bytes(pages->size / FLOW_DIVISOR, 1);
}

/* Empty block of each map and of the flows: no light and no fire, even shares, no opacity, depth start and end at the
 * centre, and no motion. */
static void empty_blocks(uint8_t empty[MAPS + 1][16]) {
	float   zero[48] = { 0 };
	uint8_t shares[64], shape[64], middle[64];
	for (int p = 0; p < 16; ++p) {
		shares[p * 4 + 0] = shares[p * 4 + 1] = shares[p * 4 + 2] = shares[p * 4 + 3] = to_byte(1.0 / 6.0);
		shape[p * 4 + 0] = to_byte(1.0 / 6.0), shape[p * 4 + 1] = 0, shape[p * 4 + 2] = shape[p * 4 + 3] = 128;
		middle[p * 4 + 0] = middle[p * 4 + 1] = 128, middle[p * 4 + 2] = 0, middle[p * 4 + 3] = 255;
	}
	bc6h_codec_encode_block(empty[MAP_LIGHT_SUM], zero, BC6H_QUALITY_MED);
	bc6h_codec_encode_block(empty[MAP_FIRE_PAGES], zero, BC6H_QUALITY_MED);
	bc7_codec_encode_block(empty[MAP_SHARES], shares, BC7_QUALITY_MED);
	bc7_codec_encode_block(empty[MAP_SHAPE], shape, BC7_QUALITY_MED);
	bc5_codec_encode_block_from_rgba(empty[MAPS], middle);
}

/* Builds one mip level of a map's pages: fills every page with the empty block, then copies in each crop's blocks.
 * Returns the malloc'd level data, `bytes` bytes long. */
static uint8_t* page_level(const Crop* crops, int count, int map_blocks, int pages, int side, int level, const uint8_t empty[16],
						   size_t* bytes) {
	const int    blocks_wide = side / 4;
	const size_t page_size   = (size_t)blocks_wide * blocks_wide * 16;
	uint8_t*     data        = malloc(page_size * (size_t)pages);
	for (size_t b = 0; b < (size_t)blocks_wide * blocks_wide * (size_t)pages; ++b)
		memcpy(data + b * 16, empty, 16);
	for (int i = 0; i < count; ++i) {
		const Crop* crop = &crops[i];
		if (!crop->width || crop->page < 0)
			continue;
		const int      crop_wide = (crop->width >> level) / 4, crop_tall = (crop->height >> level) / 4;
		const int      x = (crop->page_x >> level) / 4, y = (crop->page_y >> level) / 4;
		const uint8_t* source = crop->blocks[map_blocks][level];
		for (int row = 0; row < crop_tall; ++row)
			memcpy(data + page_size * (size_t)crop->page + ((size_t)(y + row) * blocks_wide + x) * 16, source + (size_t)row * crop_wide * 16,
				   (size_t)crop_wide * 16);
	}
	*bytes = page_size * (size_t)pages;
	return data;
}

int sixway_write_pages(const char* out_dir, const char* name, const Pages* pages, const Crop* crops, const Crop* fires,
					   const Crop* flows, int count, size_t* gpu_bytes, size_t* file_bytes) {
	static const char* const names[MAPS + 1] = { "light", "shares", "fire", "shape", "flow" };
	uint8_t                  empty[MAPS + 1][16];
	empty_blocks(empty);
	for (int map = 0; map <= MAPS; ++map) {
		const int   is_flow = map == MAPS, is_fire = map == MAP_FIRE_PAGES;
		const int   side = is_flow ? pages->size / FLOW_DIVISOR : pages->size, levels = is_flow ? 1 : LEVELS;
		const int   layers = is_flow ? pages->flows : is_fire ? pages->fire : pages->maps;
		const Crop* list   = is_flow ? flows : is_fire ? fires : crops;
		if (layers == 0)
			continue;
		Ktx2WriteLevel written[LEVELS];
		uint8_t*       data[LEVELS];
		for (int level = 0; level < levels; ++level) {
			size_t bytes   = 0;
			data[level]    = page_level(list, count, is_flow || is_fire ? 0 : map, layers, side >> level, level, empty[map], &bytes);
			written[level] = (Ktx2WriteLevel) { side >> level, side >> level, data[level], bytes };
			*gpu_bytes += bytes;
		}
		char path[1200];
		snprintf(path, sizeof path, "%s/%s_%s.ktx2", out_dir, name, names[map]);
		const int ok = map == MAP_LIGHT_SUM || map == MAP_FIRE_PAGES ? write_ktx2_bc6h_levels(path, 1, layers, written, levels, true)
					   : is_flow ? write_ktx2_bc5_levels(path, 1, layers, written, levels, true)
								 : write_ktx2_bc7_levels(path, 1, layers, written, levels, KTX2_TF_LINEAR, true, KTX2_ALPHA_INDEPENDENT);
		for (int level = 0; level < levels; ++level)
			free(data[level]);
		if (!ok) {
			fprintf(stderr, "%s: can't be written\n", path);
			return 0;
		}
		size_t size = 0;
		free(read_file(path, &size));
		*file_bytes += size;
	}
	return 1;
}
