/*
 * Textures of a six-way flipbook (sixway.h).
 *
 * Each frame's maps are cropped to its smoke and fire, with an empty border of GUTTER pixels, in steps of CROP_ALIGN
 * pixels, so the crop starts and ends on 4 x 4 blocks at each of its LEVELS mip levels. Each crop is compressed with
 * its own mip levels, so crops never bleed into each other, and its blocks are then copied into pages
 * (flipbook_bake.c). The maps are:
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
 * The flows are made and cropped as for every flipbook (flipbook_bake.c).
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

/* Pixels added around a frame's content when finding its cells: the crop gutter, which the filtering of the coarsest
 * mip level reads. */
#define CELL_GROW 8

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
	flipbook_align_crop(x0, y0, x1, y1, pixels, pixels, crop);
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
			shares[p * 4 + d] = byte_of_unit(share[d]);
		shape[p * 4 + 0] = byte_of_unit(share[4]);
		shape[p * 4 + 1] = byte_of_unit(s[CROP_ALPHA]);
		shape[p * 4 + 2] = byte_of_unit(s[CROP_START] / half * 0.5 + 0.5);
		shape[p * 4 + 3] = byte_of_unit(s[CROP_END] / half * 0.5 + 0.5);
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
	flipbook_align_crop(x0, y0, x1, y1, pixels, pixels, out);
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

Pages sixway_place_pages(Crop* crops, Crop* fires, Crop* flows, int count, int pixels) {
	/* the maps count as four arrays, as they always have in this bake; three would be exact, since the fire has
	 * pages of its own */
	CropPages kinds[3] = { { crops, 1, LEVELS, 4.0, 0 }, { fires, 1, LEVELS, 1.0, 0 }, { flows, FLOW_DIVISOR, 1, 1.0, 0 } };
	Pages     pages;
	pages.size  = flipbook_place_pages(kinds, 3, count, pixels);
	pages.maps  = kinds[0].pages;
	pages.flows = kinds[2].pages;
	/* a texture array has at least one page */
	pages.fire = kinds[1].pages > 0 ? kinds[1].pages : 1;
	return pages;
}

double sixway_pages_padded_bytes(const Pages* pages) {
	return (3.0 * pages->maps + pages->fire) * flipbook_page_bytes(pages->size, LEVELS) +
		   pages->flows * flipbook_page_bytes(pages->size / FLOW_DIVISOR, 1);
}

/* Empty block of each map and of the flows: no light and no fire, even shares, no opacity, depth start and end at the
 * centre, and no motion. */
static void empty_blocks(uint8_t empty[MAPS + 1][16]) {
	float   zero[48] = { 0 };
	uint8_t shares[64], shape[64], middle[64];
	for (int p = 0; p < 16; ++p) {
		shares[p * 4 + 0] = shares[p * 4 + 1] = shares[p * 4 + 2] = shares[p * 4 + 3] = byte_of_unit(1.0 / 6.0);
		shape[p * 4 + 0] = byte_of_unit(1.0 / 6.0), shape[p * 4 + 1] = 0, shape[p * 4 + 2] = shape[p * 4 + 3] = 128;
		middle[p * 4 + 0] = middle[p * 4 + 1] = 128, middle[p * 4 + 2] = 0, middle[p * 4 + 3] = 255;
	}
	bc6h_codec_encode_block(empty[MAP_LIGHT_SUM], zero, BC6H_QUALITY_MED);
	bc6h_codec_encode_block(empty[MAP_FIRE_PAGES], zero, BC6H_QUALITY_MED);
	bc7_codec_encode_block(empty[MAP_SHARES], shares, BC7_QUALITY_MED);
	bc7_codec_encode_block(empty[MAP_SHAPE], shape, BC7_QUALITY_MED);
	bc5_codec_encode_block_from_rgba(empty[MAPS], middle);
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
			data[level]    = flipbook_page_level(list, count, is_flow || is_fire ? 0 : map, layers, side >> level, level, empty[map], &bytes);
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
