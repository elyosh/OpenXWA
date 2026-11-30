/*
 * volume_bake pack [--threads N] [--look LOOK_JSON] [--cutoff C] (--export EXPORT_DIR | --playback-fps N) GRIDS_DIR
 *                  TABLES_DIR OUT_DIR NAME FRAMES
 *
 * An explosion volume's pack, from the 208^3 grids (volume_bake grids) and volume_fit's tables and axes.json:
 * OUT_DIR/NAME.volume and OUT_DIR/NAME.yaml. The pack's layout is aeron's (aeron/include/aeron/scene/volume_pack.h),
 * which reads it.
 *
 * The smoke thinner than the cutoff (an optical depth per metre, the fit's k times the density) is dropped before
 * anything else is made from the grids. The baker stores each frame's density over its densest voxel, so without a
 * fixed cutoff a fading explosion keeps smoke too thin to see, and the march crosses the large box it fills. At
 * 0.0045, the late frames look nearly the same and are much cheaper to march (from 3 s on, a quarter to three quarters
 * of the work).
 *
 * Per frame:
 *   - the coarser levels (104, 52, 26 and 13 voxels): the density and the flames the mean of 2 x 2 x 2 voxels; the
 *     temperature, on the tables' log scale, the mean over the voxels with smoke, each counted equally. The first
 *     coarser level's temperature is sharpened (the mean plus half its difference from a blur over one voxel that
 *     leaves out the voxels no smoke reaches), since the finest level reads its temperature from there;
 *   - per level, the occupied bricks (10^3 voxels, stored as 12^3 texels with a border of one voxel) in Morton order:
 *     the density in BC4 at the finest level, the density and the temperature in BC5 at the others, the flames in BC4
 *     for the bricks with flames; each brick's densest point and smoke box, and how far a ray can jump past each
 *     empty brick;
 *   - the glow: the flames blurred over the fit's three distances, weighted by the fit's colours, at 52^3 in BC7 (8
 *     bits per colour over the frame's brightest, the alpha unused);
 *   - the fit's tables;
 *   - the light the explosion casts on its surroundings (frame_cast_light).
 * Each frame's tables are one zstd chunk, its glow another, and each of its levels another, so a renderer reads,
 * unpacks and uploads only the levels it draws.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>
#define ZSTD_STATIC_LINKING_ONLY /* ZSTD_c_literalCompressionMode */
#include <zstd.h>

#include "aeron/scene/volume_pack.h"
#include "bc7_codec.h"
#include "grid_math.h"
#include "numpy_files.h"
#include "tool_text.h"
#include "tool_threads.h"
#include "volume_bake.h"
#include "volume_tables.h"

#define BRICK 10
#define SLOT 12        /* a brick's texels: its voxels and a border of one */
#define LEVELS 5       /* 208, 104, 52, 26 and 13 voxels */
#define GLOW_FACTOR 4  /* the glow: the mean of 4^3 voxels, 52^3 for 208^3 */
#define BLOCKS_PER_SLOT PACK_BLOCKS_PER_SLOT

_Static_assert(FIRE_ENTRIES == PACK_FIRE, "the fire tables' size");
_Static_assert(ALBEDO_ENTRIES == PACK_ALBEDO, "the albedo table's size");
_Static_assert(LIGHT_MIX_ENTRIES == PACK_MIX, "the light mix's size");

static uint8_t to_byte(double x) {
	x = x < 0 ? 0 : x > 1 ? 1 : x;
	return (uint8_t)(x * 255.0 + 0.5);
}

/* The temperature on the tables' log scale, from 0 to 1. */
static double temperature_share(const TableAxes* axes, double temperature) {
	const double c = log2(1.0 + fmax(temperature, 0.0) / axes->temperature_offset) / log2(1.0 + axes->temperature_top / axes->temperature_offset);
	return c < 0 ? 0 : c > 1 ? 1 : c;
}

/* ---- BC4 ---- */

/* One BC4 block from 16 values (rows of 4), in both modes (8 levels between the endpoints, or 6 levels and exact 0 and
 * 255), the one with the smaller error kept. The study's encoder, so the sizes match its. */
static void bc4_block(const uint8_t values[16], uint8_t out[8]) {
	int low = 255, high = 0, inner_low = 255, inner_high = 0;
	for (int i = 0; i < 16; ++i) {
		low  = values[i] < low ? values[i] : low;
		high = values[i] > high ? values[i] : high;
		if (values[i] > 0 && values[i] < 255) {
			inner_low  = values[i] < inner_low ? values[i] : inner_low;
			inner_high = values[i] > inner_high ? values[i] : inner_high;
		}
	}
	uint8_t best[16] = { 0 }, indices[16];
	long    best_error = -1;
	int     best_first = 0, best_second = 0;
	for (int mode = 0; mode < 2; ++mode) {
		float palette[8];
		int   first, second;
		if (mode == 0) {
			if (high <= low)
				continue;
			first = high, second = low;
			palette[0] = (float)first, palette[1] = (float)second;
			for (int i = 2; i < 8; ++i)
				palette[i] = ((8 - i) * first + (i - 1) * second) / 7.0f;
		} else {
			first      = inner_low <= inner_high ? inner_low : 0;
			second     = inner_low <= inner_high ? inner_high : 0;
			palette[0] = (float)first, palette[1] = (float)second;
			for (int i = 2; i < 6; ++i)
				palette[i] = ((6 - i) * first + (i - 1) * second) / 5.0f;
			palette[6] = 0.0f, palette[7] = 255.0f;
		}
		long error = 0;
		for (int i = 0; i < 16; ++i) {
			float closest = 1e9f;
			for (int k = 0; k < 8; ++k) {
				const float distance = fabsf(palette[k] - values[i]);
				if (distance < closest)
					closest = distance, indices[i] = (uint8_t)k;
			}
			error += (long)(closest * closest + 0.5f);
		}
		if (best_error < 0 || error < best_error)
			best_error = error, best_first = first, best_second = second, memcpy(best, indices, 16);
	}
	uint64_t bits = 0;
	for (int i = 0; i < 16; ++i)
		bits |= (uint64_t)best[i] << (3 * i);
	out[0] = (uint8_t)best_first, out[1] = (uint8_t)best_second;
	for (int i = 0; i < 6; ++i)
		out[2 + i] = (uint8_t)(bits >> (8 * i));
}

/* Which of a BC4 block's 16 values decode to more than 0, as a GPU decodes them: a value between the endpoints is 0
 * only when its weighted sum of them is. */
static void bc4_nonzero(const uint8_t block[8], uint8_t nonzero[16]) {
	const int first = block[0], second = block[1];
	uint64_t  bits  = 0;
	for (int k = 0; k < 6; ++k)
		bits |= (uint64_t)block[2 + k] << (8 * k);
	for (int i = 0; i < 16; ++i) {
		const int k = (int)(bits >> (3 * i) & 7);
		int       value;
		if (k < 2)
			value = k == 0 ? first : second;
		else if (first > second)
			value = (8 - k) * first + (k - 1) * second;
		else
			value = k == 6 ? 0 : k == 7 ? 255 : (6 - k) * first + (k - 1) * second;
		nonzero[i] = value > 0;
	}
}

/* ---- The light the explosion casts ----
 *
 * The light that leaves the volume toward a direction is what an orthographic view from there sees, summed over its
 * pixels: the fire along each ray, each point dimmed by the smoke between it and the camera. The light is that sum
 * over the 18 views of EmberGen's exports, each weighted by its share of the sphere. So fire buried in dense smoke
 * counts for little, as it does for a ship nearby.
 *
 * The rays sample the grids as volume_fit's march draws the fire: trilinearly, in steps of one voxel. On
 * explosion001, the sum is within 0.2% of the fit's own views summed the same way, and within 3% of EmberGen's
 * Emissive + Scattering views. Summing the voxels instead, without rays, was 14% too bright at frame 20 and 60% too
 * bright by frame 40: the fire per extinction and the glow multiply fields that are read separately, and for thin
 * flames the product of the voxels' values is larger than the product of their trilinear readings. */

typedef struct CastLight {
	int              n, pixels;
	const TableAxes* axes;
	const float *    density, *temperature, *flames, *glow[GLOW_BLURS];
	const float*     fire;
	double           k, voxel, reach, origin[3], centre[3];
	int              low[3], high[3]; /* the voxels a reading of the density reaches, inclusive */
	double           direction[OCTAHEDRAL_VIEWS][3], right[OCTAHEDRAL_VIEWS][3], up[OCTAHEDRAL_VIEWS][3];
	double (*rows)[3]; /* per view and row of pixels: the row's fire, RGB */
} CastLight;

/* The span of a ray inside the box the density reaches: t along the view, in metres from the grid's centre plane.
 * Returns 0 if it misses. */
static int ray_span(const CastLight* light, const double start[3], const double step[3], double* t_first, double* t_last) {
	double first = -light->reach, last = light->reach;
	for (int a = 0; a < 3 && first <= last; ++a) {
		if (fabs(step[a]) < 1e-12) {
			if (start[a] < light->low[a] || start[a] > light->high[a])
				first = 1, last = 0;
			continue;
		}
		double t0 = (light->low[a] - start[a]) / step[a], t1 = (light->high[a] - start[a]) / step[a];
		if (t0 > t1) {
			const double swap = t0;
			t0 = t1, t1 = swap;
		}
		first = fmax(first, t0), last = fmin(last, t1);
	}
	*t_first = first, *t_last = last;
	return first <= last;
}

/* What one sample adds to its ray's fire, RGB. */
static void sample_fire(const CastLight* light, const Trilinear* sample, double per_metre, double per_extinction, double sum[3]) {
	const int    n           = light->n;
	const double temperature = temperature_share(light->axes, trilinear_read(sample, light->temperature, n)) * (TABLE_TEMPERATURES - 1);
	const double flames      = flames_coordinate(light->axes, trilinear_read(sample, light->flames, n));
	int          cell[4];
	double       weight[4], glow[GLOW_BLURS];
	bilinear_cells(temperature, flames, TABLE_TEMPERATURES, TABLE_FLAMES, cell, weight);
	for (int b = 0; b < GLOW_BLURS; ++b)
		glow[b] = per_extinction * trilinear_read(sample, light->glow[b], n);
	for (int ch = 0; ch < 3; ++ch) {
		double fire = 0;
		for (int q = 0; q < 4; ++q)
			fire += weight[q] * (per_metre * light->fire[cell[q] * 3 + ch] +
								 per_extinction * light->fire[(TABLE_TEMPERATURES * TABLE_FLAMES + cell[q]) * 3 + ch]);
		for (int b = 0; b < GLOW_BLURS; ++b)
			fire += glow[b] * light->fire[(2 * TABLE_TEMPERATURES * TABLE_FLAMES + b) * 3 + ch];
		sum[ch] += fire;
	}
}

/* One row of one view's pixels, a ray per pixel (a voxel wide), from the camera's side through the grid. */
static void cast_light_row(void* context, int item, int thread) {
	(void)thread;
	CastLight*    light = context;
	const int     view = item / light->pixels, r = item % light->pixels, n = light->n;
	const double* direction = light->direction[view];
	const double  step = light->voxel, per_voxel = 1.0 / light->voxel, k = light->k;
	const double  v = -((r + 0.5) / light->pixels - 0.5) * 2 * light->reach;
	double        sum[3] = { 0, 0, 0 };
	for (int c = 0; c < light->pixels; ++c) {
		const double u = ((c + 0.5) / light->pixels - 0.5) * 2 * light->reach;
		double       start[3], along[3];
		for (int a = 0; a < 3; ++a)
			start[a] = (light->centre[a] + u * light->right[view][a] + v * light->up[view][a] - light->origin[a]) * per_voxel,
			along[a] = direction[a] * per_voxel;
		double t_first, t_last;
		if (!ray_span(light, start, along, &t_first, &t_last))
			continue;
		/* the steps start a random fraction of a step in, as in the fit's march */
		double jitter[3];
		hash3((uint32_t)view + 7919u, (uint32_t)c, (uint32_t)r, jitter);
		int s = (int)ceil((light->reach - t_last) / step - jitter[0]);
		s     = s < 0 ? 0 : s;
		double depth = 0;
		for (;; ++s) {
			const double t = light->reach - (s + jitter[0]) * step;
			if (t < t_first || depth > 20) /* past the box, or the rest is dimmed by over e^20 */
				break;
			Trilinear sample;
			trilinear_at(&sample, n, start[0] + t * along[0], start[1] + t * along[1], start[2] + t * along[2]);
			if (!sample.inside)
				continue;
			const double density = trilinear_read(&sample, light->density, n), extinction = density * k;
			depth += extinction * step;
			if (!(density > 1e-4))
				continue;
			const double through = exp(-(depth - 0.5 * extinction * step));
			sample_fire(light, &sample, through * step, extinction * through * step, sum);
		}
	}
	for (int ch = 0; ch < 3; ++ch)
		light->rows[item][ch] = sum[ch];
}

/* The light of one frame: the 18 views' fire, each summed over its pixels (times their area) and weighted by its share
 * of the sphere. grids: the density, the temperature and the flames; blurs: the flames blurred over the fit's three
 * distances. Returns 0 if the views' grid is wrong. */
static int frame_cast_light(float* const grids[3], float* const blurs[GLOW_BLURS], int n, const float origin[3], double voxel, double k,
							const float* fire, const TableAxes* axes, double out[3]) {
	CastLight* light = calloc(1, sizeof *light);
	double     weight[OCTAHEDRAL_VIEWS];
	out[0] = out[1] = out[2] = 0;
	if (!octahedral_views(light->direction, light->right, light->up)) {
		free(light);
		return 0;
	}
	direction_weights((const double(*)[3])light->direction, OCTAHEDRAL_VIEWS, weight);
	int low[3] = { n, n, n }, high[3] = { -1, -1, -1 };
	for (size_t e = 0, count = (size_t)n * n * n; e < count; ++e)
		if (grids[0][e] > 0) {
			const int at[3] = { (int)(e / ((size_t)n * n)), (int)(e / n % n), (int)(e % n) };
			for (int a = 0; a < 3; ++a)
				low[a] = at[a] < low[a] ? at[a] : low[a], high[a] = at[a] > high[a] ? at[a] : high[a];
		}
	if (high[0] < 0) {
		free(light);
		return 1;
	}
	light->n = n, light->axes = axes, light->density = grids[0], light->temperature = grids[1], light->flames = grids[2];
	light->fire = fire, light->k = k, light->voxel = voxel;
	for (int b = 0; b < GLOW_BLURS; ++b)
		light->glow[b] = blurs[b];
	for (int a = 0; a < 3; ++a) {
		/* a trilinear reading reaches one voxel past the last with smoke; and a voxel more of margin */
		light->low[a] = low[a] > 1 ? low[a] - 2 : 0, light->high[a] = high[a] < n - 2 ? high[a] + 2 : n - 1;
		light->origin[a] = origin[a], light->centre[a] = origin[a] + 0.5 * (n - 1) * voxel;
	}
	light->reach  = 0.5 * (n - 1) * voxel * sqrt(3.0) + voxel;
	light->pixels = (int)ceil(2 * light->reach / voxel);
	light->rows   = calloc((size_t)OCTAHEDRAL_VIEWS * light->pixels, sizeof *light->rows);
	parallel_for(OCTAHEDRAL_VIEWS * light->pixels, cast_light_row, light);
	const double area = (2 * light->reach / light->pixels) * (2 * light->reach / light->pixels);
	for (int v = 0; v < OCTAHEDRAL_VIEWS; ++v)
		for (int r = 0; r < light->pixels; ++r)
			for (int ch = 0; ch < 3; ++ch)
				out[ch] += weight[v] * area * light->rows[(size_t)v * light->pixels + r][ch];
	free(light->rows);
	free(light);
	return 1;
}

/* ---- Bricks ---- */

/* A growable byte buffer. */
typedef struct Buffer {
	uint8_t* bytes;
	size_t   size, capacity;
} Buffer;

static void buffer_add(Buffer* buffer, const void* data, size_t size) {
	if (buffer->size + size > buffer->capacity) {
		buffer->capacity = (buffer->size + size) * 2 + 4096;
		buffer->bytes    = realloc(buffer->bytes, buffer->capacity);
	}
	memcpy(buffer->bytes + buffer->size, data, size);
	buffer->size += size;
}

static uint32_t morton3(uint32_t x, uint32_t y, uint32_t z) {
	uint32_t code = 0;
	for (int b = 0; b < 10; ++b)
		code |= ((x >> b) & 1u) << (3 * b) | ((y >> b) & 1u) << (3 * b + 1) | ((z >> b) & 1u) << (3 * b + 2);
	return code;
}

static int compare_keys(const void* a, const void* b) {
	const uint64_t x = *(const uint64_t*)a, y = *(const uint64_t*)b;
	return (x > y) - (x < y);
}

/* One level of a frame in 8 bits: the density, the temperature (on the tables' log scale) and the flames. */
typedef struct Level {
	int      n;
	uint8_t *density, *temperature, *flames;
} Level;

/* The Chebyshev distance in bricks from each empty brick to the nearest occupied one (0 for the occupied, 255 past
 * 254). */
static void brick_distances(const uint8_t* occupied, int bricks, uint8_t* distance) {
	const size_t count = (size_t)bricks * bricks * bricks;
	for (size_t i = 0; i < count; ++i)
		distance[i] = occupied[i] ? 0 : 255;
	for (int ring = 1; ring < 255; ++ring) {
		int changed = 0;
		for (int x = 0; x < bricks; ++x)
			for (int y = 0; y < bricks; ++y)
				for (int z = 0; z < bricks; ++z) {
					const size_t i = ((size_t)x * bricks + y) * bricks + z;
					if (distance[i] != 255)
						continue;
					for (int a = -1; a <= 1 && distance[i] == 255; ++a)
						for (int b = -1; b <= 1 && distance[i] == 255; ++b)
							for (int c = -1; c <= 1 && distance[i] == 255; ++c) {
								const int X = x + a, Y = y + b, Z = z + c;
								if (X >= 0 && Y >= 0 && Z >= 0 && X < bricks && Y < bricks && Z < bricks &&
									distance[((size_t)X * bricks + Y) * bricks + Z] == ring - 1) {
									distance[i] = (uint8_t)ring;
									changed     = 1;
								}
							}
				}
		if (!changed)
			break;
	}
}

/* Per brick: the box of its voxels with smoke (the smallest x, y, z, then the largest; -1 for none). */
static int (*smoke_boxes(const uint8_t* density, int n, int bricks))[6] {
	const size_t count = (size_t)bricks * bricks * bricks;
	int(*box)[6]       = malloc(sizeof *box * count);
	for (size_t i = 0; i < count; ++i)
		box[i][0] = box[i][1] = box[i][2] = n, box[i][3] = box[i][4] = box[i][5] = -1;
	for (int x = 0; x < n; ++x)
		for (int y = 0; y < n; ++y)
			for (int z = 0; z < n; ++z) {
				if (!density[((size_t)x * n + y) * n + z])
					continue;
				int*      b      = box[((size_t)(x / BRICK) * bricks + y / BRICK) * bricks + z / BRICK];
				const int at[3] = { x, y, z };
				for (int a = 0; a < 3; ++a)
					b[a] = at[a] < b[a] ? at[a] : b[a], b[3 + a] = at[a] > b[3 + a] ? at[a] : b[3 + a];
			}
	return box;
}

/* The Chebyshev distance from brick (bx, by, bz) to the nearest box with smoke, in voxels: in rings of bricks around
 * it, the ring of the first box found and the next can hold the nearest; past them, every box is farther. */
static double nearest_smoke(int (*box)[6], int bricks, int bx, int by, int bz) {
	const int at[3] = { bx, by, bz };
	double    best  = INFINITY;
	int       found = -1;
	for (int ring = 1; ring < bricks && (found < 0 || ring <= found + 1); ++ring)
		for (int X = bx - ring; X <= bx + ring; ++X)
			for (int Y = by - ring; Y <= by + ring; ++Y)
				for (int Z = bz - ring; Z <= bz + ring; ++Z) {
					if (X < 0 || Y < 0 || Z < 0 || X >= bricks || Y >= bricks || Z >= bricks ||
						(abs(X - bx) < ring && abs(Y - by) < ring && abs(Z - bz) < ring))
						continue;
					const int* s = box[((size_t)X * bricks + Y) * bricks + Z];
					if (s[3] < 0)
						continue;
					/* the Chebyshev distance from this brick to the box's voxel centres */
					double gap = 0;
					for (int a = 0; a < 3; ++a) {
						const double low = at[a] * BRICK, high = low + BRICK;
						gap = fmax(gap, fmax(low - (s[3 + a] + 0.5), (s[a] + 0.5) - high));
					}
					best  = fmin(best, gap);
					found = found < 0 ? ring : found;
				}
	return best;
}

/* What the index stores for each empty brick: 1 + how many voxels a ray can go past the brick's far side before a
 * sample could read smoke (255 past 254); 0 for the occupied bricks. A sample reads the voxels whose centres are less
 * than a voxel away along each axis (trilinear filtering), so the ray must stay a voxel away from every voxel with
 * smoke, and the march adds a tenth of a voxel to each jump. The voxels with smoke are taken as the box around those
 * of each brick, which can only shorten the distance. The jump is never shorter than the one `distance`
 * (brick_distances) gives: past those bricks it guarantees empty. */
static void empty_jumps(const uint8_t* density, int n, int bricks, const uint8_t* occupied, const uint8_t* distance, uint8_t* out) {
	int(*box)[6] = smoke_boxes(density, n, bricks);
	for (int bx = 0; bx < bricks; ++bx)
		for (int by = 0; by < bricks; ++by)
			for (int bz = 0; bz < bricks; ++bz) {
				const size_t i = ((size_t)bx * bricks + by) * bricks + bz;
				if (occupied[i]) {
					out[i] = 0;
					continue;
				}
				const double best   = nearest_smoke(box, bricks, bx, by, bz);
				const double voxels = isinf(best) ? 254 : floor(best - 1.1);
				const int    before = distance[i] >= 255 ? 254 : BRICK * (distance[i] - 1);
				int          jump   = voxels > before ? (int)voxels : before;
				jump                = jump > 254 ? 254 : jump < 0 ? 0 : jump;
				out[i]              = (uint8_t)(jump + 1);
			}
	free(box);
}

/* A brick's 12^3 texels of one 8-bit channel, its border included and clamped to the level, in the texture's order
 * (u = numpy z fastest, then v = y, then the slices w = x). */
static void brick_texels(const uint8_t* grid, int n, int bx, int by, int bz, uint8_t out[SLOT * SLOT * SLOT]) {
	for (int w = 0; w < SLOT; ++w)
		for (int v = 0; v < SLOT; ++v)
			for (int u = 0; u < SLOT; ++u) {
				int X = bx * BRICK - 1 + w, Y = by * BRICK - 1 + v, Z = bz * BRICK - 1 + u;
				X = X < 0 ? 0 : X >= n ? n - 1 : X;
				Y = Y < 0 ? 0 : Y >= n ? n - 1 : Y;
				Z = Z < 0 ? 0 : Z >= n ? n - 1 : Z;
				out[(w * SLOT + v) * SLOT + u] = grid[((size_t)X * n + Y) * n + Z];
			}
}

/* A slot's BC4 blocks (BLOCKS_PER_SLOT x 8 bytes): per slice, 3 x 3 blocks, the rows of blocks along v. */
static void slot_bc4(const uint8_t texels[SLOT * SLOT * SLOT], uint8_t* out) {
	for (int w = 0; w < SLOT; ++w)
		for (int by = 0; by < 3; ++by)
			for (int bx = 0; bx < 3; ++bx) {
				uint8_t values[16];
				for (int y = 0; y < 4; ++y)
					for (int x = 0; x < 4; ++x)
						values[y * 4 + x] = texels[(w * SLOT + by * 4 + y) * SLOT + bx * 4 + x];
				bc4_block(values, out + ((w * 3 + by) * 3 + bx) * 8);
			}
}

/* A brick's smoke box (the index's): the points of the brick from which a sample can read smoke, from its slot's
 * density blocks as the GPU decodes them (BLOCKS_PER_SLOT blocks, `stride` bytes apart, the density's BC4 block
 * first). A sample reads the texels whose centres are less than a voxel away along each axis. Per texture axis u, v,
 * w: the box's start in bits 0-3 and its end in bits 4-7, in voxels from the brick's first face; start 10 and end 0
 * when no texel has smoke. */
static void slot_smoke_box(const uint8_t* blocks, int stride, uint8_t box[3]) {
	int low[3] = { SLOT, SLOT, SLOT }, high[3] = { -1, -1, -1 }; /* the texels with smoke, per axis */
	for (int w = 0; w < SLOT; ++w)
		for (int by = 0; by < 3; ++by)
			for (int bx = 0; bx < 3; ++bx) {
				uint8_t nonzero[16];
				bc4_nonzero(blocks + (size_t)((w * 3 + by) * 3 + bx) * stride, nonzero);
				for (int y = 0; y < 4; ++y)
					for (int x = 0; x < 4; ++x) {
						if (!nonzero[y * 4 + x])
							continue;
						const int at[3] = { bx * 4 + x, by * 4 + y, w };
						for (int a = 0; a < 3; ++a)
							low[a] = at[a] < low[a] ? at[a] : low[a], high[a] = at[a] > high[a] ? at[a] : high[a];
					}
			}
	for (int a = 0; a < 3; ++a) {
		/* texel s is the brick's voxel s - 1, its centre s - 0.5 voxels from the first face: the points less than a voxel
		 * from it are between s - 1.5 and s + 0.5, in whole voxels s - 2 to s + 1 */
		int start = high[a] < 0 ? BRICK : low[a] - 2, end = high[a] < 0 ? 0 : high[a] + 1;
		start     = start < 0 ? 0 : start > BRICK ? BRICK : start;
		end       = end < 0 ? 0 : end > BRICK ? BRICK : end;
		box[a]    = (uint8_t)(start | end << 4);
	}
}

/* Little-endian 16 bits. */
static void put16(uint8_t* at, unsigned value) {
	at[0] = (uint8_t)(value & 255u), at[1] = (uint8_t)(value >> 8 & 255u);
}

/* A level's occupied bricks, compressed on the worker threads. */
typedef struct LevelBricks {
	const Level* level;
	int          index, bricks, count, flame_count;
	const int*   order;    /* the occupied bricks in Morton order (brick index x bricks^2 + y bricks + z) */
	const int*   flame_of; /* per occupied brick, its index among those with flames, -1 */
	uint8_t*     records;  /* 8 bytes per occupied brick: x, y, z, the densest point, flames, the smoke box (u, v, w) */
	uint8_t*     blocks;   /* the density's (and the temperature's) blocks */
	uint8_t*     flame_blocks;
} LevelBricks;

static void compress_brick(void* context, int i, int thread) {
	(void)thread;
	const LevelBricks* job   = context;
	const Level*       level = job->level;
	const int          b = job->order[i], bricks = job->bricks;
	const int          bx = b / (bricks * bricks), by = b / bricks % bricks, bz = b % bricks;
	uint8_t            density[SLOT * SLOT * SLOT], temperature[SLOT * SLOT * SLOT], flames[SLOT * SLOT * SLOT];
	brick_texels(level->density, level->n, bx, by, bz, density);
	uint8_t densest = 0;
	for (int e = 0; e < SLOT * SLOT * SLOT; ++e)
		densest = density[e] > densest ? density[e] : densest;
	uint8_t* record = job->records + (size_t)i * 8;
	record[0] = (uint8_t)bx, record[1] = (uint8_t)by, record[2] = (uint8_t)bz, record[3] = densest;
	record[4] = job->flame_of[i] >= 0;
	if (job->index == 0) {
		slot_bc4(density, job->blocks + (size_t)i * BLOCKS_PER_SLOT * 8);
		slot_smoke_box(job->blocks + (size_t)i * BLOCKS_PER_SLOT * 8, 8, record + 5);
	} else {
		/* BC5: per block, the density's BC4 block then the temperature's */
		brick_texels(level->temperature, level->n, bx, by, bz, temperature);
		uint8_t density_blocks[BLOCKS_PER_SLOT * 8], temperature_blocks[BLOCKS_PER_SLOT * 8];
		slot_bc4(density, density_blocks);
		slot_bc4(temperature, temperature_blocks);
		uint8_t* out = job->blocks + (size_t)i * BLOCKS_PER_SLOT * 16;
		for (int k = 0; k < BLOCKS_PER_SLOT; ++k)
			memcpy(out + k * 16, density_blocks + k * 8, 8), memcpy(out + k * 16 + 8, temperature_blocks + k * 8, 8);
		slot_smoke_box(out, 16, record + 5);
	}
	if (job->flame_of[i] >= 0) {
		brick_texels(level->flames, level->n, bx, by, bz, flames);
		slot_bc4(flames, job->flame_blocks + (size_t)job->flame_of[i] * BLOCKS_PER_SLOT * 8);
	}
}

/* `count` bricks' blocks (BLOCKS_PER_SLOT x block_bytes each, one after another) laid out as the pack stores them:
 * brick i at column i % PACK_ATLAS_SLOTS and row i / PACK_ATLAS_SLOTS, slice by slice. out holds
 * pack_slots_bytes(rows, block_bytes) bytes, zeroed. */
static void lay_out_slots(const uint8_t* blocks, uint32_t count, uint32_t rows, int block_bytes, uint8_t* out) {
	const size_t blocks_per_row = PACK_ATLAS_SLOTS * 3, rows_per_slice = (size_t)rows * 3;
	for (uint32_t i = 0; i < count; ++i) {
		const size_t   column = i % PACK_ATLAS_SLOTS, row = i / PACK_ATLAS_SLOTS;
		const uint8_t* brick  = blocks + (size_t)i * BLOCKS_PER_SLOT * block_bytes;
		for (int w = 0; w < SLOT; ++w)
			for (int r = 0; r < 3; ++r)
				memcpy(out + (((size_t)w * rows_per_slice + row * 3 + r) * blocks_per_row + column * 3) * block_bytes,
					   brick + ((size_t)(w * 3 + r) * 3) * block_bytes, (size_t)3 * block_bytes);
	}
}

/* The occupied bricks (any 8-bit density in a brick's 12^3 texels) and those with flames (any 8-bit flames there). */
static void occupied_bricks(const Level* level, int bricks, uint8_t* occupied, uint8_t* with_flames) {
	const int n = level->n;
	for (int x = 0; x < n; ++x)
		for (int y = 0; y < n; ++y)
			for (int z = 0; z < n; ++z) {
				const size_t i = ((size_t)x * n + y) * n + z;
				if (!level->density[i] && !level->flames[i])
					continue;
				for (int a = -1; a <= 1; ++a)
					for (int b = -1; b <= 1; ++b)
						for (int c = -1; c <= 1; ++c) {
							const int X = x + a, Y = y + b, Z = z + c;
							if (X < -1 || Y < -1 || Z < -1)
								continue;
							/* the bricks whose border holds this voxel */
							const int BX = (X < 0 ? 0 : X) / BRICK, BY = (Y < 0 ? 0 : Y) / BRICK, BZ = (Z < 0 ? 0 : Z) / BRICK;
							if (BX >= bricks || BY >= bricks || BZ >= bricks)
								continue;
							const size_t brick = ((size_t)BX * bricks + BY) * bricks + BZ;
							if (level->density[i])
								occupied[brick] = 1;
							if (level->flames[i])
								with_flames[brick] = 1;
						}
			}
}

/* The level's chunk once its bricks are compressed: the head, the blocks laid out, and the two indexes. */
static void level_chunk(const LevelBricks* job, const uint8_t* jumps, PackLevelHead* head, size_t block_bytes, Buffer* out) {
	const int bricks       = job->bricks;
	head->density_at       = pack_align(sizeof *head);
	head->flames_at        = pack_align(head->density_at + pack_slots_bytes(head->rows, (uint32_t)block_bytes));
	head->index_at         = pack_align(head->flames_at + pack_slots_bytes(head->flame_rows, 8));
	head->flame_index_at   = pack_align(head->index_at + pack_index_bytes(head->nb, head->index_rows));
	const size_t total     = head->flame_index_at + pack_flame_index_bytes(head->nb, head->index_rows);
	uint8_t*     chunk     = calloc(total, 1);
	memcpy(chunk, head, sizeof *head);
	lay_out_slots(job->blocks, head->bricks, head->rows, (int)block_bytes, chunk + head->density_at);
	lay_out_slots(job->flame_blocks, head->flame_bricks, head->flame_rows, 8, chunk + head->flames_at);
	uint8_t *index = chunk + head->index_at, *flame_index = chunk + head->flame_index_at;
	/* the empty bricks' jumps, then the occupied bricks' slots, smoke boxes, flames and densest points; the index is
	 * RGBA16, the flame index RGBA8 */
	for (int x = 0; x < bricks; ++x)
		for (int y = 0; y < bricks; ++y)
			for (int z = 0; z < bricks; ++z)
				put16(index + (((size_t)x * head->index_rows + y) * PACK_INDEX_ROW + z) * 8 + 6, jumps[((size_t)x * bricks + y) * bricks + z]);
	for (int i = 0; i < job->count; ++i) {
		const uint8_t* record = job->records + (size_t)i * 8;
		const size_t   texel  = ((size_t)record[0] * head->index_rows + record[1]) * PACK_INDEX_ROW + record[2];
		uint8_t*       entry  = index + texel * 8;
		entry[0] = (uint8_t)(i % PACK_ATLAS_SLOTS), entry[1] = record[5];
		entry[2] = (uint8_t)(i / PACK_ATLAS_SLOTS), entry[3] = record[6];
		entry[4] = 0, entry[5] = record[7];
		put16(entry + 6, 0x8000u | (job->flame_of[i] >= 0 ? 0x100u : 0u) | record[3]);
		uint8_t* flame_entry = flame_index + texel * 4;
		if (job->flame_of[i] >= 0)
			flame_entry[0] = (uint8_t)(job->flame_of[i] % PACK_ATLAS_SLOTS), flame_entry[1] = (uint8_t)(job->flame_of[i] / PACK_ATLAS_SLOTS);
		else
			flame_entry[0] = flame_entry[1] = flame_entry[2] = 255;
		flame_entry[3] = record[3];
	}
	buffer_add(out, chunk, total);
	free(chunk);
}

/* A level's chunk, unpacked (volume_pack.h): a PackLevelHead, the density blocks (BC4 at level 0, BC5 density then
 * temperature at the others) and the flame blocks laid out as rows of slots, the index and the flame index. Its rows of
 * slots go to *rows and *flame_rows. Returns 0 if the level has more bricks than an atlas layer holds. */
static int write_level(const Level* level, int index, Buffer* out, uint16_t* rows, uint16_t* flame_rows) {
	const int    n = level->n, bricks = (n + BRICK - 1) / BRICK;
	const size_t brick_count = (size_t)bricks * bricks * bricks;
	uint8_t*     occupied    = calloc(brick_count, 1);
	uint8_t*     with_flames = calloc(brick_count, 1);
	occupied_bricks(level, bricks, occupied, with_flames);
	/* the occupied bricks in Morton order */
	uint64_t* keys  = malloc(sizeof(uint64_t) * brick_count);
	int       count = 0;
	for (int b = 0; b < (int)brick_count; ++b)
		if (occupied[b])
			keys[count++] = (uint64_t)morton3((uint32_t)(b % bricks), (uint32_t)(b / bricks % bricks), (uint32_t)(b / (bricks * bricks))) << 32 | (uint32_t)b;
	qsort(keys, count, sizeof *keys, compare_keys);
	int* order    = malloc(sizeof(int) * (count ? count : 1));
	int* flame_of = malloc(sizeof(int) * (count ? count : 1));
	int  flames   = 0;
	for (int i = 0; i < count; ++i) {
		order[i]    = (int)(keys[i] & 0xffffffffu);
		flame_of[i] = with_flames[order[i]] ? flames++ : -1;
	}
	const size_t block_bytes = index == 0 ? 8 : 16;
	LevelBricks  job         = { level,    index, bricks, count, flames, order, flame_of, malloc((size_t)count * 8 + 1),
								 malloc((size_t)count * BLOCKS_PER_SLOT * block_bytes + 1), malloc((size_t)flames * BLOCKS_PER_SLOT * 8 + 1) };
	parallel_for(count, compress_brick, &job);
	uint8_t *distance = malloc(brick_count), *jumps = malloc(brick_count);
	brick_distances(occupied, bricks, distance);
	empty_jumps(level->density, level->n, bricks, occupied, distance, jumps);
	PackLevelHead head = { (uint32_t)count, (uint32_t)flames, (uint32_t)bricks };
	head.rows          = ((uint32_t)count + PACK_ATLAS_SLOTS - 1) / PACK_ATLAS_SLOTS;
	head.flame_rows    = ((uint32_t)flames + PACK_ATLAS_SLOTS - 1) / PACK_ATLAS_SLOTS;
	head.index_rows    = ((uint32_t)bricks + 1) & ~1u;
	const int fits     = head.rows <= PACK_ATLAS_SLOTS && bricks <= PACK_INDEX_ROW;
	if (!fits)
		fprintf(stderr, "level %d: %d bricks, more than an atlas layer's %d\n", index, count, PACK_ATLAS_SLOTS * PACK_ATLAS_SLOTS);
	else {
		level_chunk(&job, jumps, &head, block_bytes, out);
		*rows = (uint16_t)head.rows, *flame_rows = (uint16_t)head.flame_rows;
	}
	free(occupied), free(with_flames), free(keys), free(order), free(flame_of), free(job.records), free(job.blocks), free(job.flame_blocks);
	free(distance), free(jumps);
	return fits;
}

/* ---- Levels ---- */

/* A level in floats: the density over the frame's densest, the temperature's log coordinate, the flames over the
 * axis's top. */
typedef struct FloatLevel {
	int    n;
	float *density, *temperature, *flames;
} FloatLevel;

/* The temperature sharpened: the mean plus half its difference from a blur over one voxel that leaves out the voxels
 * no smoke reaches (`reach`). */
static void sharpen_temperature(FloatLevel* level, const float* reach) {
	const int    m     = level->n;
	const size_t count = (size_t)m * m * m;
	float*       masked = malloc(sizeof(float) * count);
	for (size_t o = 0; o < count; ++o)
		masked[o] = level->temperature[o] * reach[o];
	float* blurred_masked = gaussian_cube(masked, m, 1.0);
	float* blurred_reach  = gaussian_cube(reach, m, 1.0);
	for (size_t o = 0; o < count; ++o)
		if (reach[o] > 0) {
			const double blurred      = blurred_masked[o] / fmax(blurred_reach[o], 1e-6);
			const double value        = level->temperature[o] + 0.5 * (level->temperature[o] - blurred);
			level->temperature[o]     = (float)(value < 0 ? 0 : value > 1 ? 1 : value);
		}
	free(masked), free(blurred_masked), free(blurred_reach);
}

/* The next coarser level: the density and the flames the mean of 2 x 2 x 2 voxels; the temperature the mean over the
 * voxels with smoke, each counted equally; then, with `sharpen`, the temperature sharpened. */
static FloatLevel coarser(const FloatLevel* level, int sharpen) {
	const int    n = level->n, m = n / 2;
	const size_t count  = (size_t)m * m * m;
	FloatLevel   coarse = { m, malloc(sizeof(float) * count), malloc(sizeof(float) * count), malloc(sizeof(float) * count) };
	float*       reach  = malloc(sizeof(float) * count);
	for (int x = 0; x < m; ++x)
		for (int y = 0; y < m; ++y)
			for (int z = 0; z < m; ++z) {
				double density = 0, flames = 0, smoke_temperature = 0, smoke = 0, temperature = 0;
				for (int k = 0; k < 8; ++k) {
					const size_t i = ((size_t)(2 * x + (k >> 2)) * n + 2 * y + ((k >> 1) & 1)) * n + 2 * z + (k & 1);
					density += level->density[i], flames += level->flames[i], temperature += level->temperature[i];
					if (level->density[i] >= 0.5 / 255.0) /* smoke: a stored density that isn't 0 */
						smoke_temperature += level->temperature[i], smoke += 1;
				}
				const size_t o = ((size_t)x * m + y) * m + z;
				coarse.density[o] = (float)(density / 8), coarse.flames[o] = (float)(flames / 8);
				coarse.temperature[o] = (float)(smoke > 0 ? smoke_temperature / smoke : temperature / 8);
				reach[o]              = smoke > 0;
			}
	if (sharpen)
		sharpen_temperature(&coarse, reach);
	free(reach);
	return coarse;
}

static Level quantize(const FloatLevel* level) {
	const size_t count = (size_t)level->n * level->n * level->n;
	Level        out   = { level->n, malloc(count), malloc(count), malloc(count) };
	for (size_t i = 0; i < count; ++i)
		out.density[i] = to_byte(level->density[i]), out.temperature[i] = to_byte(level->temperature[i]), out.flames[i] = to_byte(level->flames[i]);
	return out;
}

static void free_float_level(FloatLevel* level) {
	free(level->density), free(level->temperature), free(level->flames);
}

/* ---- A frame's tables ---- */

/* The share of the box low..high's cross-section whose column lets through less than PACK_OPAQUE_TRANSMITTANCE, the
 * mean over the three axes: `density` in numpy order, `k` the extinction per unit of density and metre. */
static float opaque_share(const float* density, int n, const int low[3], const int high[3], double k, double voxel) {
	if (high[0] < low[0])
		return 0.0f;
	const double opaque_depth = -log(PACK_OPAQUE_TRANSMITTANCE);
	double       share        = 0.0;
	for (int axis = 0; axis < 3; ++axis) {
		const int a = (axis + 1) % 3, b = (axis + 2) % 3;
		long      opaque = 0, columns = 0;
		for (int i = low[a]; i <= high[a]; ++i)
			for (int j = low[b]; j <= high[b]; ++j) {
				double depth = 0.0;
				for (int t = low[axis]; t <= high[axis]; ++t) {
					int at[3];
					at[axis] = t, at[a] = i, at[b] = j;
					depth += density[((size_t)at[0] * n + at[1]) * n + at[2]];
				}
				opaque += depth * k * voxel >= opaque_depth;
				++columns;
			}
		share += columns ? (double)opaque / columns : 0.0;
	}
	return (float)(share / 3.0);
}

/* The Henyey-Greenstein phase function in floats, as the pack has always computed its lighting table. */
static float henyey_greenstein_float(float g, float c) {
	return (1.0f - g * g) / (4.0f * 3.14159265f * powf(1.0f + g * g - 2.0f * g * c, 1.5f));
}

/* A frame's tables and lighting table, as half floats (volume_pack.h). */
static void frame_tables(const FrameInfo* info, uint16_t* tables, uint16_t* lighting) {
	static const float shadow[SHADOW_STRENGTHS]  = { 0.0625f, 0.125f, 0.25f, 0.5f, 1.0f, 2.0f };
	static const float phase_g[PHASE_FUNCTIONS] = { -0.3f, 0.0f, 0.3f, 0.6f };
	/* rows 0-7 the fire per metre, 8-15 per unit of extinction (over the flames), 16-23 the albedo (over the density) */
	for (int iu = 0; iu < TABLE_TEMPERATURES; ++iu)
		for (int iv = 0; iv < 8; ++iv)
			for (int c = 0; c < 4; ++c) {
				tables[((size_t)iv * PACK_TABLE_W + iu) * 4 + c] = float_to_half(c < 3 ? info->fire[(iu * TABLE_FLAMES + iv) * 3 + c] : 0.0f);
				tables[((size_t)(8 + iv) * PACK_TABLE_W + iu) * 4 + c] =
					float_to_half(c < 3 ? info->fire[(TABLE_TEMPERATURES * TABLE_FLAMES + iu * TABLE_FLAMES + iv) * 3 + c] : 0.0f);
				tables[((size_t)(16 + iv) * PACK_TABLE_W + iu) * 4 + c] = float_to_half(c == 0 ? info->albedo[iu * TABLE_DENSITIES + iv] : 0.0f);
			}
	for (int j = 0; j < PACK_LUT_COS; ++j)
		for (int i = 0; i < PACK_LUT_TAU; ++i) {
			const float cosine = -1.0f + 2.0f * j / (PACK_LUT_COS - 1);
			const float s      = (float)i / (PACK_LUT_TAU - 1);
			const float depth  = PACK_LUT_TAU_MAX * s * s;
			for (int c = 0; c < 3; ++c) {
				double value = 0.0;
				for (int q = 0; q < PHASE_FUNCTIONS; ++q)
					for (int k = 0; k < SHADOW_STRENGTHS; ++k)
						value += info->light_mix[q * 6 + k] * henyey_greenstein_float(phase_g[q], cosine) * exp(-shadow[k] * info->light_alphas[c] * depth);
				lighting[((size_t)j * PACK_LUT_TAU + i) * 4 + c] = float_to_half((float)(value * info->light_tints[c]));
			}
			lighting[((size_t)j * PACK_LUT_TAU + i) * 4 + 3] = 0;
		}
}

/* zstd-compresses a chunk at the end of the file: level 19, the literals left uncompressed. The bytes zstd can't match
 * here are mostly the BC blocks' near-random indices, which Huffman coding barely shrinks, and decoding it is the slow
 * part of unpacking. On frame 30's levels 0 and 1 against level 9 with Huffman coding: 2.4% smaller and 22% faster to
 * unpack (pack version 3). Any zstd decoder reads it. */
static int write_chunk(FILE* file, const Buffer* buffer, PackChunk* chunk, int frame, int level, size_t* packed_total) {
	const size_t bound      = ZSTD_compressBound(buffer->size);
	void*        compressed = malloc(bound);
	ZSTD_CCtx*   context    = ZSTD_createCCtx();
	size_t       result     = context ? ZSTD_CCtx_setParameter(context, ZSTD_c_compressionLevel, 19) : (size_t)-1;
	if (context && !ZSTD_isError(result))
		result = ZSTD_CCtx_setParameter(context, ZSTD_c_literalCompressionMode, ZSTD_ps_disable);
	if (context && !ZSTD_isError(result))
		result = ZSTD_compress2(context, compressed, bound, buffer->bytes, buffer->size);
	ZSTD_freeCCtx(context);
	if (ZSTD_isError(result)) {
		fprintf(stderr, "zstd: %s\n", ZSTD_getErrorName(result));
		free(compressed);
		return 0;
	}
	chunk->offset = (uint64_t)ftell(file);
	chunk->packed = (uint32_t)result, chunk->size = (uint32_t)buffer->size;
	chunk->frame = (uint16_t)frame, chunk->level = (uint8_t)level, chunk->pad = 0;
	const int ok = fwrite(compressed, 1, result, file) == result;
	*packed_total += result;
	free(compressed);
	return ok;
}

/* ---- The pack ---- */

/* What the pack reads besides the frames: the grids' placement and the tables' axes. */
typedef struct PackInputs {
	float     origin[3], voxel;
	TableAxes axes;
} PackInputs;

static int read_pack_inputs(const PackJob* job, PackInputs* inputs) {
	char path[1024];
	snprintf(path, sizeof path, "%s/meta.json", job->grids_dir);
	char* meta = read_file(path, NULL);
	inputs->axes = (TableAxes)TABLE_AXES_DEFAULT;
	if (!meta || !read_table_axes(job->tables_dir, &inputs->axes)) {
		fprintf(stderr, "%s/meta.json or %s/axes.json: missing\n", job->grids_dir, job->tables_dir);
		free(meta);
		return 0;
	}
	for (int a = 0; a < 3; ++a)
		inputs->origin[a] = (float)json_number_at(meta, "origin", a);
	inputs->voxel = (float)json_number_at(meta, "voxel", 0);
	free(meta);
	if (inputs->axes.glow_albedo) {
		/* the glow and the light leave the albedo out of the glow */
		fprintf(stderr, "%s/axes.json: glow_albedo is 1, which the baker doesn't handle\n", job->tables_dir);
		return 0;
	}
	if (!(inputs->axes.temperature_top > 0) || !(inputs->axes.flames_top > 0) || !(inputs->axes.glow_m[0] > 0) || !(inputs->voxel > 0)) {
		fprintf(stderr, "%s/axes.json: missing axes\n", job->tables_dir);
		return 0;
	}
	return 1;
}

/* A frame's tables from volume_fit, into its FrameInfo; k into *k. Returns 0 with a message on stderr. */
static int read_frame_tables(const char* tables_dir, int frame, FrameInfo* info, double* k) {
	char   path[1024];
	double values[FIRE_ENTRIES * 3];
	snprintf(path, sizeof path, "%s/tables_f%03d.npz", tables_dir, frame);
	if (read_npz_array(path, "A", values, ALBEDO_ENTRIES) != ALBEDO_ENTRIES || read_npz_array(path, "k", k, 1) != 1) {
		fprintf(stderr, "%s: no tables\n", path);
		return 0;
	}
	for (int e = 0; e < ALBEDO_ENTRIES; ++e)
		info->albedo[e] = (float)values[e];
	snprintf(path, sizeof path, "%s/tables3_f%03d.npz", tables_dir, frame);
	if (read_npz_array(path, "fire_x", values, FIRE_ENTRIES * 3) != FIRE_ENTRIES * 3) {
		fprintf(stderr, "%s: no tables\n", path);
		return 0;
	}
	for (int e = 0; e < FIRE_ENTRIES * 3; ++e)
		info->fire[e] = (float)values[e];
	double mix[LIGHT_MIX_ENTRIES], tints[3], alphas[3];
	if (read_npz_array(path, "light_mix", mix, LIGHT_MIX_ENTRIES) != LIGHT_MIX_ENTRIES || read_npz_array(path, "light_tints", tints, 3) != 3 ||
		read_npz_array(path, "light_alphas", alphas, 3) != 3) {
		fprintf(stderr, "%s: no light model\n", path);
		return 0;
	}
	for (int e = 0; e < LIGHT_MIX_ENTRIES; ++e)
		info->light_mix[e] = (float)mix[e];
	for (int e = 0; e < 3; ++e)
		info->light_tints[e] = (float)tints[e], info->light_alphas[e] = (float)alphas[e];
	info->k = (float)*k;
	return 1;
}

/* Level 0 in floats, and the box of the voxels with smoke into info. */
static FloatLevel finest_level(float* const grids[3], int n, const TableAxes* axes, FrameInfo* info) {
	const size_t count = (size_t)n * n * n;
	FloatLevel   level = { n, malloc(sizeof(float) * count), malloc(sizeof(float) * count), malloc(sizeof(float) * count) };
	int          low[3] = { n, n, n }, high[3] = { -1, -1, -1 };
	for (size_t e = 0; e < count; ++e) {
		level.density[e]     = (float)(grids[0][e] / info->density_max);
		level.temperature[e] = (float)temperature_share(axes, grids[1][e]);
		level.flames[e]      = (float)fmin(fmax(grids[2][e] / axes->flames_top, 0.0), 1.0);
		if (level.density[e] >= 0.5 / 255.0) {
			const int at[3] = { (int)(e / ((size_t)n * n)), (int)(e / n % n), (int)(e % n) };
			for (int a = 0; a < 3; ++a)
				low[a] = at[a] < low[a] ? at[a] : low[a], high[a] = at[a] > high[a] ? at[a] : high[a];
		}
	}
	memcpy(info->box_lo, low, sizeof low);
	memcpy(info->box_hi, high, sizeof high);
	return level;
}

/* The glow: the flames' blurs weighted by the fit's colours, the mean of GLOW_FACTOR^3 voxels; RGB per texel, and its
 * brightest channel into info->glow_scale. */
static float* make_glow(float* const blurs[GLOW_BLURS], int n, FrameInfo* info) {
	const int size     = n / GLOW_FACTOR;
	float*    glow     = calloc((size_t)size * size * size * 3, sizeof(float));
	float     brightest = 0;
	for (int x = 0; x < size; ++x)
		for (int y = 0; y < size; ++y)
			for (int z = 0; z < size; ++z) {
				float rgb[3] = { 0, 0, 0 };
				for (int a = 0; a < GLOW_FACTOR; ++a)
					for (int b = 0; b < GLOW_FACTOR; ++b)
						for (int c = 0; c < GLOW_FACTOR; ++c) {
							const size_t e = ((size_t)(GLOW_FACTOR * x + a) * n + GLOW_FACTOR * y + b) * n + GLOW_FACTOR * z + c;
							for (int k = 0; k < GLOW_BLURS; ++k)
								for (int ch = 0; ch < 3; ++ch)
									rgb[ch] += blurs[k][e] * info->fire[(FIRE_ENTRIES - 3 + k) * 3 + ch];
						}
				float* out = glow + (((size_t)x * size + y) * size + z) * 3;
				for (int ch = 0; ch < 3; ++ch)
					out[ch] = rgb[ch] / (GLOW_FACTOR * GLOW_FACTOR * GLOW_FACTOR), brightest = fmaxf(brightest, out[ch]);
			}
	info->glow_scale = brightest > 0 ? brightest : 1.0f;
	return glow;
}

/* The glow's chunk, in BC7: the slices along x, one after another, make a 2D picture `size` wide (z) and size^2 tall
 * (x, then y). size is a multiple of 4, so no block crosses two slices. The alpha is 255, so the encoder spends no bits
 * on it. Then each slice's rows of blocks are padded to PACK_GLOW_ROW texels, and the slices to PACK_GLOW_TALL rows.
 * Returns 0 with a message on stderr. */
static int glow_chunk(const float* glow, int size, float scale, Buffer* out) {
	if (size % 4 || size > PACK_GLOW_ROW || size > PACK_GLOW_TALL) {
		fprintf(stderr, "the glow is %d texels, not a multiple of 4 up to %d\n", size, PACK_GLOW_TALL);
		return 0;
	}
	const size_t texels = (size_t)size * size * size;
	uint8_t*     bytes  = malloc(texels * 4);
	const size_t bc7    = bc7_codec_image_size(size, size * size);
	uint8_t*     blocks = malloc(bc7);
	for (size_t e = 0; e < texels; ++e) {
		for (int ch = 0; ch < 3; ++ch)
			bytes[e * 4 + ch] = to_byte(glow[e * 3 + ch] / scale);
		bytes[e * 4 + 3] = 255;
	}
	const int ok = bc7_codec_encode_image(blocks, bc7, bytes, size, size * size, BC7_QUALITY_UBER) == bc7;
	if (!ok)
		fprintf(stderr, "the glow's BC7 encoding failed\n");
	else {
		uint8_t*     padded = calloc(pack_glow_bytes((uint32_t)size), 1);
		const size_t row    = (size_t)size / 4 * 16; /* a row of blocks, unpadded */
		for (int x = 0; x < size; ++x)
			for (int by = 0; by < size / 4; ++by)
				memcpy(padded + ((size_t)x * (PACK_GLOW_TALL / 4) + by) * (PACK_GLOW_ROW / 4) * 16, blocks + ((size_t)x * (size / 4) + by) * row, row);
		buffer_add(out, padded, pack_glow_bytes((uint32_t)size));
		free(padded);
	}
	free(bytes), free(blocks);
	return ok;
}

/* The sizes written, for the PACK line. */
typedef struct PackSizes {
	size_t packed_level[LEVELS], raw_level[LEVELS], packed_frame, raw_frame;
} PackSizes;

/* The frame's levels, each its chunk. Returns 0 with a message on stderr. */
static int write_levels(FILE* file, FloatLevel finest, int frame, PackChunk* table, int* chunk, PackSizes* sizes) {
	FloatLevel current = finest;
	for (int index = 0; index < LEVELS; ++index) {
		Level    level = quantize(&current);
		Buffer   buffer = { 0 };
		uint16_t rows = 0, flame_rows = 0;
		if (current.n % 2 && index + 1 < LEVELS) {
			fprintf(stderr, "level %d is %d voxels, odd: the grids should be 208^3\n", index, current.n);
			return 0;
		}
		if (!write_level(&level, index, &buffer, &rows, &flame_rows) || !write_chunk(file, &buffer, &table[*chunk], frame, index, &sizes->packed_level[index]))
			return 0;
		table[*chunk].rows = rows, table[*chunk].flame_rows = flame_rows;
		++*chunk;
		sizes->raw_level[index] += buffer.size;
		free(buffer.bytes), free(level.density), free(level.temperature), free(level.flames);
		if (index + 1 < LEVELS) {
			FloatLevel next = coarser(&current, index == 0);
			free_float_level(&current);
			current = next;
		}
	}
	free_float_level(&current);
	return 1;
}

/* One frame of the pack: its tables chunk, its glow chunk and its levels. Returns 0 with a message on stderr. */
static int pack_frame(const PackJob* job, const PackInputs* inputs, int i, FILE* file, PackChunk* table, int* chunk, FrameInfo* info,
					  double light[3], int* grid, PackSizes* sizes) {
	static const char* const names[3] = { "density", "temperature", "flames" };
	char                     path[1024];
	float*                   grids[3];
	int                      n = 0;
	for (int k = 0; k < 3; ++k) {
		snprintf(path, sizeof path, "%s/f%03d_%s.npy", job->grids_dir, job->frames[i], names[k]);
		if (!(grids[k] = load_npy_cube(path, &n)))
			return 0;
	}
	*grid              = n;
	const size_t count = (size_t)n * n * n;
	double       k     = 0;
	if (!read_frame_tables(job->tables_dir, job->frames[i], info, &k))
		return 0;
	/* the cutoff: the box, the bricks, the levels and the light all follow from the density without that smoke */
	if (job->cutoff > 0.0)
		for (size_t e = 0; e < count; ++e)
			if (k * grids[0][e] < job->cutoff)
				grids[0][e] = 0.0f;
	double densest = 0;
	for (size_t e = 0; e < count; ++e)
		densest = fmax(densest, grids[0][e]);
	info->density_max     = (float)(densest > 0 ? densest : 1.0);
	FloatLevel finest     = finest_level(grids, n, &inputs->axes, info);
	info->opaque          = opaque_share(grids[0], n, info->box_lo, info->box_hi, k, inputs->voxel);
	float* blurs[GLOW_BLURS];
	for (int b = 0; b < GLOW_BLURS; ++b)
		blurs[b] = gaussian_cube(grids[2], n, inputs->axes.glow_m[b] / inputs->voxel);
	float* glow = make_glow(blurs, n, info);
	if (!frame_cast_light(grids, blurs, n, inputs->origin, inputs->voxel, k, info->fire, &inputs->axes, light)) {
		fprintf(stderr, "the light: the views' grid is wrong\n");
		return 0;
	}
	/* the tables chunk: FrameInfo, the tables and the lighting table */
	Buffer   buffer = { 0 };
	uint8_t* tables = calloc(pack_tables_chunk_bytes(), 1);
	memcpy(tables, info, sizeof *info);
	frame_tables(info, (uint16_t*)(tables + pack_tables_at()), (uint16_t*)(tables + pack_lut_at()));
	buffer_add(&buffer, tables, pack_tables_chunk_bytes());
	free(tables);
	if (!write_chunk(file, &buffer, &table[(*chunk)++], i, PACK_LEVEL_TABLES, &sizes->packed_frame))
		return 0;
	sizes->raw_frame += buffer.size;
	buffer.size = 0;
	if (!glow_chunk(glow, n / GLOW_FACTOR, info->glow_scale, &buffer) ||
		!write_chunk(file, &buffer, &table[(*chunk)++], i, PACK_LEVEL_GLOW, &sizes->packed_frame))
		return 0;
	sizes->raw_frame += buffer.size;
	free(buffer.bytes), free(glow);
	for (int b = 0; b < GLOW_BLURS; ++b)
		free(blurs[b]), free(grids[b]);
	return write_levels(file, finest, i, table, chunk, sizes);
}

/* NAME.yaml: what the game needs before it reads the chunks. */
static void write_pack_yaml(const PackJob* job, const PackInputs* inputs, int grid, const FrameInfo* infos, const double (*light)[3]) {
	char path[1024];
	snprintf(path, sizeof path, "%s/%s.yaml", job->out_dir, job->name);
	FILE* yaml = fopen(path, "w");
	if (!yaml)
		return;
	const TableAxes* axes = &inputs->axes;
	fprintf(yaml, "# %s: an explosion volume, written by volume_bake\n", job->name);
	fprintf(yaml, "frames: %d\nframe_seconds: %.9g\nvoxel: %.9g\ngrid: %d\nlevels: %d\nbrick: %d\nslot: %d\nglow_size: %d\n", job->count,
			1.0 / job->playback_fps, inputs->voxel, grid, LEVELS, BRICK, SLOT, grid / GLOW_FACTOR);
	fprintf(yaml, "origin: [%.9g, %.9g, %.9g]\n", inputs->origin[0], inputs->origin[1], inputs->origin[2]);
	fprintf(yaml, "axes:\n  temperature_offset: %.9g\n  temperature_top: %.9g\n  flames_top: %.9g\n  density_axis: %s\n  density_top: %.9g\n",
			axes->temperature_offset, axes->temperature_top, axes->flames_top, axes->density_over_asset ? "asset" : "frame", axes->density_top);
	fprintf(yaml, "  glow_m: [%.9g, %.9g, %.9g]\n", axes->glow_m[0], axes->glow_m[1], axes->glow_m[2]);
	char* look = job->look ? read_file(job->look, NULL) : NULL;
	if (look) {
		/* the colour treatment, as fitted: JSON is YAML too, so the file's text is the key's value */
		fprintf(yaml, "colour_treatment:\n");
		for (char* line = strtok(look, "\n"); line; line = strtok(NULL, "\n"))
			fprintf(yaml, "  %s\n", line);
		free(look);
	}
	fprintf(yaml, "frame:  # per frame: k, the densest voxel the densities are stored over, the glow's scale, the box of the voxels "
				  "with smoke (numpy axes, inclusive), the share of its cross-section that is opaque (FrameInfo)\n");
	for (int i = 0; i < job->count; ++i)
		fprintf(yaml, "  - {k: %.9g, density_max: %.9g, glow_scale: %.9g, box: [%d, %d, %d, %d, %d, %d], opaque: %.4f}\n", infos[i].k,
				infos[i].density_max, infos[i].glow_scale, infos[i].box_lo[0], infos[i].box_lo[1], infos[i].box_lo[2], infos[i].box_hi[0],
				infos[i].box_hi[1], infos[i].box_hi[2], infos[i].opaque);
	double peak = 0;
	for (int i = 0; i < job->count; ++i)
		for (int ch = 0; ch < 3; ++ch)
			peak = fmax(peak, light[i][ch]);
	fprintf(yaml, "light_peak_fit_units: %.9g  # the brightest channel of the light below, before the division\n", peak);
	fprintf(yaml, "light:  # per frame: the fire's light, linear RGB, over its brightest channel of any frame (volume_pack.c, "
				  "frame_cast_light)\n");
	for (int i = 0; i < job->count; ++i)
		fprintf(yaml, "  - [%.6g, %.6g, %.6g]\n", peak > 0 ? light[i][0] / peak : 0, peak > 0 ? light[i][1] / peak : 0,
				peak > 0 ? light[i][2] / peak : 0);
	fclose(yaml);
}

int volume_pack(const PackJob* job) {
	PackInputs inputs;
	if (!read_pack_inputs(job, &inputs))
		return 0;
	SDL_CreateDirectory(job->out_dir);
	char path[1024];
	snprintf(path, sizeof path, "%s/%s.volume", job->out_dir, job->name);
	FILE* file = fopen(path, "wb");
	if (!file) {
		fprintf(stderr, "%s: not written\n", path);
		return 0;
	}
	const int  chunks = job->count * (2 + LEVELS);
	PackHeader header = { "XWAVOL1", PACK_VERSION, (uint32_t)job->count, LEVELS, 0, BRICK, SLOT, 0, (uint32_t)chunks, inputs.voxel,
						  { inputs.origin[0], inputs.origin[1], inputs.origin[2] } };
	PackChunk* table = calloc(chunks, sizeof(PackChunk));
	FrameInfo* infos = calloc(job->count, sizeof(FrameInfo));
	double(*light)[3] = calloc(job->count, sizeof *light);
	/* the header and the table, written again at the end once they're known */
	fwrite(&header, sizeof header, 1, file);
	fwrite(table, sizeof(PackChunk), chunks, file);
	PackSizes sizes = { { 0 }, { 0 }, 0, 0 };
	int       chunk = 0, grid = 0;
	for (int i = 0; i < job->count; ++i) {
		const double start = now_s();
		if (!pack_frame(job, &inputs, i, file, table, &chunk, &infos[i], light[i], &grid, &sizes))
			return 0;
		printf("PACK frame %d (%.1f s)\n", job->frames[i], now_s() - start);
		fflush(stdout);
	}
	header.grid = (uint32_t)grid, header.glow_size = (uint32_t)(grid / GLOW_FACTOR);
	fseek(file, 0, SEEK_SET);
	fwrite(&header, sizeof header, 1, file);
	fwrite(table, sizeof(PackChunk), chunks, file);
	const int ok     = !fclose(file);
	size_t    packed = sizes.packed_frame;
	printf("PACK %s/%s.volume: frames' tables and glow %.1f MB (%.1f unpacked)", job->out_dir, job->name, sizes.packed_frame / 1e6,
		   sizes.raw_frame / 1e6);
	for (int level = 0; level < LEVELS; ++level) {
		printf(", level %d %.1f MB (%.1f)", level, sizes.packed_level[level] / 1e6, sizes.raw_level[level] / 1e6);
		packed += sizes.packed_level[level];
	}
	printf("; in all %.1f MB\n", packed / 1e6);
	write_pack_yaml(job, &inputs, grid, infos, (const double(*)[3])light);
	free(table), free(infos), free(light);
	return ok;
}
