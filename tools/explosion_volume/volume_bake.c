/*
 * volume_bake: an explosion volume's data from EmberGen's grids and volume_fit's tables.
 *
 * volume_bake flipbook ...: the sprites of the explosion groups drawn as a volume (volume_flipbook.c).
 *
 * volume_bake grids [--threads N] SRC_DIR OUT_DIR FRAMES
 *   The 208^3 grids, by least squares (the study's lsq_downsample.py): from the simulation's 416^3 grids (SRC_DIR,
 *   export_grids.py's fFFF_{density,temperature,flames}.npy and meta.json), the values whose trilinear reading at the
 *   416^3 voxel centres is closest to the 416^3 grid. Density and flames are kept non-negative (projected gradient with
 *   momentum, FISTA, 40 steps from the mean of 2 x 2 x 2 voxels); the temperature, which is smooth, is the plain
 *   solution clamped to the 416^3 grid's range. Writes OUT_DIR/fFFF_*.npy (float16) and meta.json, as
 *   export_grids.py --half does, for volume_fit and the pack. FRAMES: 0-99:1 or 0,2,4.
 *
 * volume_bake pack [--threads N] [--look LOOK_JSON] [--cutoff C] (--export EXPORT_DIR | --playback-fps N) GRIDS_DIR
 *                  TABLES_DIR OUT_DIR NAME FRAMES
 *   The pack: from the 208^3 grids (volume_bake grids) and volume_fit's
 *   tables and axes.json, OUT_DIR/NAME.volume and OUT_DIR/NAME.yaml. The smoke thinner than the cutoff C (an optical
 *   depth per metre, the fit's k times the density; DEFAULT_CUTOFF, or --cutoff C, 0 to keep all of it) is dropped
 *   before anything else is made from the grids. The rate the frames play at, in frames per
 *   second, is the export's "playback_fps" in EXPORT_DIR/export.json, or --playback-fps (which wins over it); NAME.yaml
 *   holds it as frame_seconds, how long each stored frame is shown. Per frame:
 *   - the coarser levels (104, 52, 26, 13 voxels): density and flames the mean of 2 x 2 x 2 voxels; the temperature, on
 *     the tables' log scale, the mean over the voxels with smoke, each counted equally; the first coarser level's
 *     temperature sharpened (the mean plus half its difference from a blur over one voxel that leaves out the voxels
 *     no smoke reaches), since the finest level reads its temperature from there;
 *   - per level, the occupied bricks (10^3 voxels, stored as 12^3 texels with a one-voxel border) in Morton order:
 *     density in BC4 at the finest level, density and temperature in BC5 at the others, flames in BC4 for the bricks
 *     with flames; each brick's densest point and smoke box, and how far a ray can jump past each empty brick;
 *   - the glow: the flames blurred over the fit's three distances, weighted by the fit's colours, at 52^3 in BC7 (8 bits
 *     per colour over the frame's brightest, the alpha unused);
 *   - the fit's tables;
 *   - the light the explosion casts on its surroundings: the fire seen from the 18 views of EmberGen's exports, summed over each view's
 *     pixels and weighted by the views' solid angles, then divided by the brightest channel of any frame (NAME.yaml's
 *     light, linear RGB, peak 1).
 *   Per frame, its tables are one zstd chunk, its glow another and each of its levels another, so a renderer reads,
 *   unpacks and uploads only the levels it draws. Everything is stored in the layout the GPU copies it in (the bricks
 *   as rows of atlas slots, the indexes with the bricks' slots, the rows padded as D3D12 wants), so a renderer copies
 *   an unpacked chunk into a staging buffer as it is and uploads from there.
 *   The file: a header, a table of the chunks, then the chunks (aeron/scene/volume_pack.h).
 *
 * The reading along one axis touches two neighbouring voxels (a 416 voxel centre is a quarter of a voxel from a 208
 * one: 3/4 of the nearer, 1/4 of the other), so every operator is applied a line of voxels at a time, and the normal
 * matrix along an axis is tridiagonal.
 */
#include "volume_common.h"
#include "volume_flipbook.h"
#include "volume_pack.h"

#include "bc7_codec.h"

#include <SDL3/SDL.h>
#define ZSTD_STATIC_LINKING_ONLY /* ZSTD_c_literalCompressionMode */
#include <zstd.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The thinnest smoke the pack keeps, as an optical depth per metre (--cutoff). The baker stores each frame's density
 * relative to its densest voxel, so without a fixed cutoff a fading explosion keeps smoke too thin to see, and the
 * march crosses the large box it fills. At 0.0045, the late frames look nearly the same and are much cheaper to march
 * (from 3 s on, a quarter to three quarters of the work). */
#define DEFAULT_CUTOFF 0.0045

/* ---- The reading along one axis: an n-long line from an m-long one (n = 2 m) ---- */

typedef struct Reading {
	int     n, m;
	int*    ja;  /* per fine voxel: its two coarse voxels and their weights */
	int*    jb;
	double* wa;
	double* wb;
	double* d;   /* U^T U: its diagonal and the entries beside it (j, j + 1) */
	double* e;
	double* ld;  /* its LDL^T factorisation, for the plain solution */
	double* ll;
	double  lmax; /* its largest eigenvalue */
} Reading;

static Reading reading_make(int n) {
	Reading r = { n, n / 2 };
	const int m = r.m;
	r.ja = malloc(sizeof(int) * n), r.jb = malloc(sizeof(int) * n);
	r.wa = malloc(sizeof(double) * n), r.wb = malloc(sizeof(double) * n);
	r.d = calloc(m, sizeof(double)), r.e = calloc(m, sizeof(double));
	r.ld = malloc(sizeof(double) * m), r.ll = malloc(sizeof(double) * m);
	for (int i = 0; i < n; ++i) {
		const double x  = i / 2.0 - 0.25; /* the fine voxel's centre in coarse voxels */
		const int    j0 = (int)floor(x);
		const double w  = x - j0;
		r.ja[i] = j0 < 0 ? 0 : j0 > m - 1 ? m - 1 : j0;
		r.jb[i] = j0 + 1 < 0 ? 0 : j0 + 1 > m - 1 ? m - 1 : j0 + 1;
		r.wa[i] = 1.0 - w, r.wb[i] = w;
		if (r.ja[i] == r.jb[i])
			r.d[r.ja[i]] += 1.0;
		else {
			const int lo = r.ja[i] < r.jb[i] ? r.ja[i] : r.jb[i];
			r.d[r.ja[i]] += r.wa[i] * r.wa[i], r.d[r.jb[i]] += r.wb[i] * r.wb[i];
			r.e[lo] += r.wa[i] * r.wb[i];
		}
	}
	/* LDL^T of the tridiagonal U^T U */
	r.ld[0] = r.d[0];
	for (int j = 1; j < m; ++j) {
		r.ll[j - 1] = r.e[j - 1] / r.ld[j - 1];
		r.ld[j]     = r.d[j] - r.ll[j - 1] * r.e[j - 1];
	}
	/* the largest eigenvalue, by power iteration */
	double* v = malloc(sizeof(double) * m);
	double* w = malloc(sizeof(double) * m);
	for (int j = 0; j < m; ++j)
		v[j] = 1.0 + 0.01 * (j % 7);
	double lambda = 0;
	for (int it = 0; it < 3000; ++it) {
		double norm = 0;
		for (int j = 0; j < m; ++j) {
			w[j] = r.d[j] * v[j] + (j > 0 ? r.e[j - 1] * v[j - 1] : 0) + (j + 1 < m ? r.e[j] * v[j + 1] : 0);
			norm += w[j] * w[j];
		}
		norm = sqrt(norm);
		double dot = 0;
		for (int j = 0; j < m; ++j)
			dot += v[j] * w[j], v[j] = w[j] / norm;
		lambda = norm;
		(void)dot;
	}
	r.lmax = lambda;
	free(v), free(w);
	return r;
}

/* Line operators: in (stride-free) to out. */
typedef void (*LineOp)(const Reading* r, const double* in, double* out);

/* U^T: n -> m */
static void op_ut(const Reading* r, const double* in, double* out) {
	memset(out, 0, sizeof(double) * r->m);
	for (int i = 0; i < r->n; ++i)
		out[r->ja[i]] += r->wa[i] * in[i], out[r->jb[i]] += r->wb[i] * in[i];
}

/* U^T U: m -> m */
static void op_utu(const Reading* r, const double* in, double* out) {
	const int m = r->m;
	for (int j = 0; j < m; ++j)
		out[j] = r->d[j] * in[j] + (j > 0 ? r->e[j - 1] * in[j - 1] : 0) + (j + 1 < m ? r->e[j] * in[j + 1] : 0);
}

/* the plain least squares, (U^T U)^-1 U^T: n -> m */
static void op_solve(const Reading* r, const double* in, double* out) {
	const int m = r->m;
	op_ut(r, in, out);
	for (int j = 1; j < m; ++j)
		out[j] -= r->ll[j - 1] * out[j - 1];
	for (int j = 0; j < m; ++j)
		out[j] /= r->ld[j];
	for (int j = m - 2; j >= 0; --j)
		out[j] -= r->ll[j] * out[j + 1];
}

/* An operator along one axis of a 3D array of shape s (axis 0 slowest); the result has s[axis] = out_len. */
typedef struct AxisJob {
	const Reading* r;
	LineOp         op;
	const double*  src;
	double*        dst;
	int            s[3], axis, out_len;
} AxisJob;

static void axis_line(void* ctx, int item, int thread) {
	(void)thread;
	const AxisJob* j  = ctx;
	const int      a  = j->axis, in_len = j->s[a];
	int            o[2], k = 0, od[2];
	for (int ax = 0; ax < 3; ++ax)
		if (ax != a)
			od[k] = j->s[ax], o[k++] = ax;
	const int p0 = item / od[1], p1 = item % od[1];
	/* strides in the source and the destination */
	int ds[3] = { j->s[0], j->s[1], j->s[2] };
	ds[a]     = j->out_len;
	const size_t s_str[3] = { (size_t)j->s[1] * j->s[2], (size_t)j->s[2], 1 };
	const size_t d_str[3] = { (size_t)ds[1] * ds[2], (size_t)ds[2], 1 };
	const size_t s_base = (size_t)p0 * s_str[o[0]] + (size_t)p1 * s_str[o[1]];
	const size_t d_base = (size_t)p0 * d_str[o[0]] + (size_t)p1 * d_str[o[1]];
	double       in[4096], out[4096];
	for (int i = 0; i < in_len; ++i)
		in[i] = j->src[s_base + (size_t)i * s_str[a]];
	j->op(j->r, in, out);
	for (int i = 0; i < j->out_len; ++i)
		j->dst[d_base + (size_t)i * d_str[a]] = out[i];
}

/* op along axis `axis` of src (shape s, updated to the result's); a malloc'd result. */
static double* along(const Reading* r, LineOp op, const double* src, int s[3], int axis, int out_len) {
	int ds[3] = { s[0], s[1], s[2] };
	ds[axis]  = out_len;
	double* dst = malloc(sizeof(double) * (size_t)ds[0] * ds[1] * ds[2]);
	AxisJob job = { r, op, src, dst, { s[0], s[1], s[2] }, axis, out_len };
	int     lines = 1;
	for (int ax = 0; ax < 3; ++ax)
		if (ax != axis)
			lines *= s[ax];
	parallel_for(lines, axis_line, &job);
	memcpy(s, ds, sizeof ds);
	return dst;
}

/* op on every axis in turn (each changing that axis's length from in_len to out_len). */
static double* along_all(const Reading* r, LineOp op, const double* src, int s[3], int out_len) {
	double* cur = (double*)src;
	for (int axis = 0; axis < 3; ++axis) {
		double* next = along(r, op, cur, s, axis, out_len);
		if (cur != src)
			free(cur);
		cur = next;
	}
	return cur;
}

/* ---- The least-squares grids ---- */

/* The mean of 2 x 2 x 2 voxels: the start of the non-negative solve. */
static double* box_mean(const double* a, int n) {
	const int m = n / 2;
	double*   out = malloc(sizeof(double) * (size_t)m * m * m);
	for (int x = 0; x < m; ++x)
		for (int y = 0; y < m; ++y)
			for (int z = 0; z < m; ++z) {
				double s = 0;
				for (int k = 0; k < 8; ++k)
					s += a[((size_t)(2 * x + (k >> 2)) * n + 2 * y + ((k >> 1) & 1)) * n + 2 * z + (k & 1)];
				out[((size_t)x * m + y) * m + z] = s / 8;
			}
	return out;
}

static double* lsq_nonneg(const Reading* r, const double* a, int n) {
	const int    m     = n / 2;
	const size_t count = (size_t)m * m * m;
	double       amax  = 0;
	for (size_t i = 0, c = (size_t)n * n * n; i < c; ++i)
		amax = fmax(amax, a[i]);
	double* x = box_mean(a, n);
	if (!(amax > 0))
		return x;
	int     s[3] = { n, n, n };
	double* uta  = along_all(r, op_ut, a, s, m);
	double* y    = malloc(sizeof(double) * count);
	memcpy(y, x, sizeof(double) * count);
	const double step = 1.0 / (r->lmax * r->lmax * r->lmax);
	double       t    = 1.0;
	for (int it = 0; it < 40; ++it) {
		int     sm[3] = { m, m, m };
		double* hy    = along_all(r, op_utu, y, sm, m);
		const double t_new = 0.5 * (1.0 + sqrt(1.0 + 4.0 * t * t));
		const double mom   = (t - 1.0) / t_new;
		for (size_t i = 0; i < count; ++i) {
			const double xn = fmax(y[i] - step * (hy[i] - uta[i]), 0.0);
			y[i]            = xn + mom * (xn - x[i]);
			x[i]            = xn;
		}
		t = t_new;
		free(hy);
	}
	free(uta), free(y);
	return x;
}

static double* lsq_plain_clamped(const Reading* r, const double* a, int n) {
	double lo = INFINITY, hi = -INFINITY;
	for (size_t i = 0, c = (size_t)n * n * n; i < c; ++i)
		lo = fmin(lo, a[i]), hi = fmax(hi, a[i]);
	int     s[3] = { n, n, n };
	double* x    = along_all(r, op_solve, a, s, n / 2);
	for (size_t i = 0, c = (size_t)(n / 2) * (n / 2) * (n / 2); i < c; ++i)
		x[i] = fmin(fmax(x[i], lo), hi);
	return x;
}

static int bake_grids(const char* src, const char* out, const int* frames, int nf) {
	char   path[1024];
	size_t size = 0;
	snprintf(path, sizeof path, "%s/meta.json", src);
	char* meta = read_file(path, &size);
	if (!meta) {
		fprintf(stderr, "%s: missing\n", path);
		return 0;
	}
	const double origin[3] = { json_number_at(meta, "origin", 0), json_number_at(meta, "origin", 1), json_number_at(meta, "origin", 2) };
	const double voxel     = json_number_at(meta, "voxel", 0);
	free(meta);
	if (!(voxel > 0) || !isfinite(origin[0])) {
		fprintf(stderr, "%s: no origin or voxel\n", path);
		return 0;
	}
	SDL_CreateDirectory(out);
	/* the coarse voxel 0's centre is half a fine voxel past the fine voxel 0's */
	snprintf(path, sizeof path, "%s/meta.json", out);
	FILE* f = fopen(path, "w");
	if (!f)
		return 0;
	fprintf(f, "{\"origin\": [%.9g, %.9g, %.9g], \"voxel\": %.9g}", origin[0] + voxel / 2, origin[1] + voxel / 2, origin[2] + voxel / 2,
			2 * voxel);
	fclose(f);
	static const char* names[3] = { "density", "temperature", "flames" };
	Reading            r        = { 0 };
	for (int i = 0; i < nf; ++i) {
		const double t0 = now_s();
		for (int g = 0; g < 3; ++g) {
			int n = 0;
			snprintf(path, sizeof path, "%s/f%03d_%s.npy", src, frames[i], names[g]);
			float* a32 = load_npy_cube(path, &n);
			if (!a32)
				return 0;
			if (n % 2 || n > 4096) {
				fprintf(stderr, "%s: %d voxels per axis, not even\n", path, n);
				return 0;
			}
			if (r.n != n)
				r = reading_make(n);
			const size_t count = (size_t)n * n * n;
			double*      a     = malloc(sizeof(double) * count);
			for (size_t e = 0; e < count; ++e)
				a[e] = a32[e];
			free(a32);
			double*      x = g == 1 ? lsq_plain_clamped(&r, a, n) : lsq_nonneg(&r, a, n);
			const int    m = n / 2;
			const size_t mc = (size_t)m * m * m;
			float*       x32 = malloc(sizeof(float) * mc);
			for (size_t e = 0; e < mc; ++e)
				x32[e] = (float)x[e];
			snprintf(path, sizeof path, "%s/f%03d_%s.npy", out, frames[i], names[g]);
			const int ok = write_npy_cube_f16(path, x32, m);
			free(a), free(x), free(x32);
			if (!ok) {
				fprintf(stderr, "%s: not written\n", path);
				return 0;
			}
		}
		printf("GRIDS frame %d (%.1f s)\n", frames[i], now_s() - t0);
		fflush(stdout);
	}
	return 1;
}

/* ---- The pack ---- */

#define BRICK 10
#define SLOT 12
#define LEVELS 5        /* 208, 104, 52, 26, 13 voxels */
#define GLOW_FACTOR 4   /* the glow: the mean of 4^3 voxels, 52^3 for 208^3 */
#define N_FIRE PACK_FIRE
#define N_ALB PACK_ALBEDO
#define N_MIX PACK_MIX
#define BLOCKS_PER_SLOT PACK_BLOCKS_PER_SLOT




/* One BC4 block from 16 values (rows of 4): both modes (8 levels between the endpoints, or 6 levels plus exact 0 and
 * 255), keeping the one with the smaller error; the test program's encoder (volume_flyby_gpu.c), so sizes match the
 * study's. */
static void bc4_block(const uint8_t v[16], uint8_t out[8]) {
	int lo = 255, hi = 0, ilo = 255, ihi = 0;
	for (int i = 0; i < 16; ++i) {
		lo = v[i] < lo ? v[i] : lo;
		hi = v[i] > hi ? v[i] : hi;
		if (v[i] > 0 && v[i] < 255) {
			ilo = v[i] < ilo ? v[i] : ilo;
			ihi = v[i] > ihi ? v[i] : ihi;
		}
	}
	uint8_t best[16] = { 0 }, idx[16];
	long    best_err = -1;
	int     best_r0 = 0, best_r1 = 0;
	for (int mode = 0; mode < 2; ++mode) {
		float pal[8];
		int   r0, r1;
		if (mode == 0) {
			if (hi <= lo)
				continue;
			r0 = hi, r1 = lo;
			pal[0] = (float)r0, pal[1] = (float)r1;
			for (int i = 2; i < 8; ++i)
				pal[i] = ((8 - i) * r0 + (i - 1) * r1) / 7.0f;
		} else {
			r0 = ilo <= ihi ? ilo : 0;
			r1 = ilo <= ihi ? ihi : 0;
			pal[0] = (float)r0, pal[1] = (float)r1;
			for (int i = 2; i < 6; ++i)
				pal[i] = ((6 - i) * r0 + (i - 1) * r1) / 5.0f;
			pal[6] = 0.0f, pal[7] = 255.0f;
		}
		long err = 0;
		for (int i = 0; i < 16; ++i) {
			float bd = 1e9f;
			for (int k = 0; k < 8; ++k) {
				const float d = fabsf(pal[k] - v[i]);
				if (d < bd)
					bd = d, idx[i] = (uint8_t)k;
			}
			err += (long)(bd * bd + 0.5f);
		}
		if (best_err < 0 || err < best_err)
			best_err = err, best_r0 = r0, best_r1 = r1, memcpy(best, idx, 16);
	}
	uint64_t bits = 0;
	for (int i = 0; i < 16; ++i)
		bits |= (uint64_t)best[i] << (3 * i);
	out[0] = (uint8_t)best_r0, out[1] = (uint8_t)best_r1;
	for (int i = 0; i < 6; ++i)
		out[2 + i] = (uint8_t)(bits >> (8 * i));
}

static uint8_t to_u8(double x) {
	x = x < 0 ? 0 : x > 1 ? 1 : x;
	return (uint8_t)(x * 255.0 + 0.5);
}

static uint32_t morton3(uint32_t x, uint32_t y, uint32_t z) {
	uint32_t code = 0;
	for (int b = 0; b < 10; ++b)
		code |= ((x >> b) & 1u) << (3 * b) | ((y >> b) & 1u) << (3 * b + 1) | ((z >> b) & 1u) << (3 * b + 2);
	return code;
}

static int cmp_u64(const void* a, const void* b) {
	const uint64_t x = *(const uint64_t*)a, y = *(const uint64_t*)b;
	return (x > y) - (x < y);
}

/* One level of a frame, 8-bit: density, temperature (on the tables' log scale), flames. */
typedef struct Level {
	int      n;
	uint8_t *d, *t, *f;
} Level;

/* The temperature on the tables' log scale (0 to 1). */
static double g_t_offset, g_t_top, g_f_top;
static double temp_coord(double t) {
	const double c = log2(1.0 + fmax(t, 0.0) / g_t_offset) / log2(1.0 + g_t_top / g_t_offset);
	return c < 0 ? 0 : c > 1 ? 1 : c;
}

/* ---- The explosion's light ----
 *
 * The light that leaves the volume toward a direction is what an orthographic view from there sees, summed over its
 * pixels: the fire along each ray, each point dimmed by the smoke between it and the camera. The light curve is that
 * sum over the 18 views of EmberGen's exports, each weighted by its solid angle. So fire buried in dense smoke counts
 * for little, as it does for a ship nearby.
 *
 * The rays sample the grids as volume_fit's march draws the fire: trilinearly, at steps of one voxel, with the game's
 * sample offsets. On explosion001 the sum is within 0.2% of the fit's own views summed the same way, and within 3%
 * of EmberGen's Emissive + Scattering views. Summing the voxels
 * instead, without rays, was 14% too bright at frame 20 and 60% too bright by frame 40: the fire per extinction and
 * the glow multiply fields that are read separately, and for thin flames the product of the voxels' values is larger
 * than the product of their trilinear readings. */

#define FIRE_NT 16 /* the fire tables: 16 temperature by 8 flames entries (volume_fit's NT, NF) */
#define FIRE_NF 8
_Static_assert(2 * FIRE_NT * FIRE_NF + 3 == PACK_FIRE, "the fire tables' size");

typedef struct LightJob {
	int          n, npx;
	const float *d, *t, *f, *glow[3];
	const float* fire;
	double       k, voxel, reach, origin[3], centre[3];
	int          lo[3], hi[3]; /* the voxels a reading of the density reaches, inclusive */
	double       dir[OCTAHEDRAL_VIEWS][3], right[OCTAHEDRAL_VIEWS][3], up[OCTAHEDRAL_VIEWS][3];
	double (*rows)[3];         /* per view and row of pixels: the row's fire, RGB */
} LightJob;

/* One row of one view's pixels, one ray per pixel (a voxel wide), from the camera's side through the grid. */
static void light_row(void* ctx, int item, int thread) {
	(void)thread;
	LightJob*     j = ctx;
	const int     v = item / j->npx, r = item % j->npx, n = j->n;
	const double* d = j->dir[v];
	const double  step = j->voxel, inv = 1.0 / j->voxel, k = j->k;
	const double  vv = -((r + 0.5) / j->npx - 0.5) * 2 * j->reach;
	double        sum[3] = { 0, 0, 0 };
	for (int c = 0; c < j->npx; ++c) {
		const double u = ((c + 0.5) / j->npx - 0.5) * 2 * j->reach;
		double       x0[3], dx[3];
		for (int a = 0; a < 3; ++a)
			x0[a] = (j->centre[a] + u * j->right[v][a] + vv * j->up[v][a] - j->origin[a]) * inv, dx[a] = d[a] * inv;
		/* the ray's span inside the box the density reaches: t along d, in metres from the grid's centre plane */
		double tmin = -j->reach, tmax = j->reach;
		for (int a = 0; a < 3 && tmin <= tmax; ++a) {
			if (fabs(dx[a]) < 1e-12) {
				if (x0[a] < j->lo[a] || x0[a] > j->hi[a])
					tmin = 1, tmax = 0;
				continue;
			}
			double t0 = (j->lo[a] - x0[a]) / dx[a], t1 = (j->hi[a] - x0[a]) / dx[a];
			if (t0 > t1) {
				const double tt = t0;
				t0 = t1, t1 = tt;
			}
			tmin = fmax(tmin, t0), tmax = fmin(tmax, t1);
		}
		if (tmin > tmax)
			continue;
		/* the steps start a random fraction of a step in, as in the fit's march (its march_row) */
		double jitter[3];
		hash3((uint32_t)v + 7919u, (uint32_t)c, (uint32_t)r, jitter);
		int s = (int)ceil((j->reach - tmax) / step - jitter[0]);
		s = s < 0 ? 0 : s;
		double od = 0;
		for (;; ++s) {
			const double t = j->reach - (s + jitter[0]) * step;
			if (t < tmin || od > 20) /* past the box, or the rest is dimmed by over e^20 */
				break;
			Tri tri;
			tri_at(&tri, n, x0[0] + t * dx[0], x0[1] + t * dx[1], x0[2] + t * dx[2]);
			if (!tri.valid)
				continue;
			const double dens = tri_sample(&tri, j->d, n), sig = dens * k;
			od += sig * step;
			if (!(dens > 1e-4))
				continue;
			const double tc = exp(-(od - 0.5 * sig * step)), wl = tc * step, wd = sig * tc * step;
			const double tu = temp_coord(tri_sample(&tri, j->t, n)) * (FIRE_NT - 1);
			const double fv = fmin(fmax(tri_sample(&tri, j->f, n) / g_f_top, 0.0), 1.0) * (FIRE_NF - 1);
			int          iu = (int)tu, iv = (int)fv;
			iu = iu > FIRE_NT - 2 ? FIRE_NT - 2 : iu;
			iv = iv > FIRE_NF - 2 ? FIRE_NF - 2 : iv;
			const double fu = tu - iu, fw = fv - iv;
			const int    cell[4] = { iu * FIRE_NF + iv, (iu + 1) * FIRE_NF + iv, iu * FIRE_NF + iv + 1, (iu + 1) * FIRE_NF + iv + 1 };
			const double w[4]    = { (1 - fu) * (1 - fw), fu * (1 - fw), (1 - fu) * fw, fu * fw };
			double       glow[3];
			for (int gi = 0; gi < 3; ++gi)
				glow[gi] = wd * tri_sample(&tri, j->glow[gi], n);
			for (int ch = 0; ch < 3; ++ch) {
				double e = 0;
				for (int q = 0; q < 4; ++q)
					e += w[q] * (wl * j->fire[cell[q] * 3 + ch] + wd * j->fire[(FIRE_NT * FIRE_NF + cell[q]) * 3 + ch]);
				for (int gi = 0; gi < 3; ++gi)
					e += glow[gi] * j->fire[(2 * FIRE_NT * FIRE_NF + gi) * 3 + ch];
				sum[ch] += e;
			}
		}
	}
	for (int ch = 0; ch < 3; ++ch)
		j->rows[item][ch] = sum[ch];
}

/* The light of one frame: the 18 views' fire, each summed over its pixels (times their area), weighted by solid
 * angle. g: density, temperature and flames; blurs: the flames blurred over the fit's three distances. */
static int frame_light(float* const g[3], float* const blurs[3], int n, const float origin[3], double voxel, double k,
					   const float* fire, double pixel_m, double out[3]) {
	static LightJob job;
	static double   weight[OCTAHEDRAL_VIEWS];
	if (!octahedral_views(job.dir, job.right, job.up))
		return 0;
	direction_weights((const double(*)[3])job.dir, OCTAHEDRAL_VIEWS, weight);
	const size_t count = (size_t)n * n * n;
	int          lo[3] = { n, n, n }, hi[3] = { -1, -1, -1 };
	for (size_t e = 0; e < count; ++e)
		if (g[0][e] > 0) {
			const int c[3] = { (int)(e / ((size_t)n * n)), (int)(e / n % n), (int)(e % n) };
			for (int a = 0; a < 3; ++a)
				lo[a] = c[a] < lo[a] ? c[a] : lo[a], hi[a] = c[a] > hi[a] ? c[a] : hi[a];
		}
	out[0] = out[1] = out[2] = 0;
	if (hi[0] < 0)
		return 1;
	job.n = n, job.d = g[0], job.t = g[1], job.f = g[2], job.fire = fire, job.k = k, job.voxel = voxel;
	for (int gi = 0; gi < 3; ++gi)
		job.glow[gi] = blurs[gi];
	for (int a = 0; a < 3; ++a) {
		/* a trilinear reading reaches one voxel past the last with smoke; a voxel more of margin */
		job.lo[a] = lo[a] > 1 ? lo[a] - 2 : 0, job.hi[a] = hi[a] < n - 2 ? hi[a] + 2 : n - 1;
		job.origin[a] = origin[a], job.centre[a] = origin[a] + 0.5 * (n - 1) * voxel;
	}
	job.reach = 0.5 * (n - 1) * voxel * sqrt(3.0) + voxel;
	job.npx   = (int)ceil(2 * job.reach / (pixel_m > 0 ? pixel_m : voxel));
	job.rows  = calloc((size_t)OCTAHEDRAL_VIEWS * job.npx, sizeof *job.rows);
	parallel_for(OCTAHEDRAL_VIEWS * job.npx, light_row, &job);
	const double area = (2 * job.reach / job.npx) * (2 * job.reach / job.npx);
	for (int v = 0; v < OCTAHEDRAL_VIEWS; ++v)
		for (int r = 0; r < job.npx; ++r)
			for (int ch = 0; ch < 3; ++ch)
				out[ch] += weight[v] * area * job.rows[(size_t)v * job.npx + r][ch];
	free(job.rows);
	return 1;
}

/* frame_light for volume_bake sixway (volume_sixway.c): the tables' temperature and flames axes given, fire in the
 * fit's layout, pixels pixel_m wide (the rays still step a voxel). */
int volume_frame_light(double t_offset, double t_top, double f_top, float* const g[3], float* const blurs[3], int n,
					   const float origin[3], double voxel, double k, const float* fire, double pixel_m, double out[3]) {
	g_t_offset = t_offset, g_t_top = t_top, g_f_top = f_top;
	return frame_light(g, blurs, n, origin, voxel, k, fire, pixel_m, out);
}

/* A growable byte buffer. */
typedef struct Buf {
	uint8_t* p;
	size_t   n, cap;
} Buf;
static void buf_put(Buf* b, const void* data, size_t n) {
	if (b->n + n > b->cap) {
		b->cap = (b->n + n) * 2 + 4096;
		b->p   = realloc(b->p, b->cap);
	}
	memcpy(b->p + b->n, data, n);
	b->n += n;
}

/* The Chebyshev distance in bricks from each empty brick to the nearest occupied one (0 for the occupied, 255 past
 * 254), as the test program's brick_distances. */
static void brick_distances(const uint8_t* occ, int nb, uint8_t* dist) {
	const size_t count = (size_t)nb * nb * nb;
	for (size_t i = 0; i < count; ++i)
		dist[i] = occ[i] ? 0 : 255;
	for (int r = 1; r < 255; ++r) {
		int changed = 0;
		for (int x = 0; x < nb; ++x)
			for (int y = 0; y < nb; ++y)
				for (int z = 0; z < nb; ++z) {
					const size_t i = ((size_t)x * nb + y) * nb + z;
					if (dist[i] != 255)
						continue;
					for (int a = -1; a <= 1 && dist[i] == 255; ++a)
						for (int b = -1; b <= 1 && dist[i] == 255; ++b)
							for (int c = -1; c <= 1 && dist[i] == 255; ++c) {
								const int X = x + a, Y = y + b, Z = z + c;
								if (X >= 0 && Y >= 0 && Z >= 0 && X < nb && Y < nb && Z < nb && dist[((size_t)X * nb + Y) * nb + Z] == r - 1) {
									dist[i] = (uint8_t)r;
									changed = 1;
								}
							}
				}
		if (!changed)
			break;
	}
}

/* What the index stores for each empty brick: 1 + how many voxels a ray can go past the brick's far side before a
 * sample could read smoke (255 past 254); 0 for the occupied bricks. A sample reads the voxels whose centres are less
 * than a voxel away along each axis (trilinear filtering), so the ray must stay a voxel away from every voxel with
 * smoke, and the march adds a tenth of a voxel to each jump. The
 * voxels with smoke are taken as the box around those of each brick, which can only shorten the distance. The jump
 * is never shorter than the one `dist` (brick_distances) gives: past the bricks it guarantees empty. */
static void empty_jumps(const uint8_t* d, int n, int nb, const uint8_t* occ, const uint8_t* dist, uint8_t* out) {
	const size_t nbc = (size_t)nb * nb * nb;
	int (*box)[6]    = malloc(sizeof *box * nbc); /* per brick: the smallest x, y, z of its voxels with smoke, then the largest */
	for (size_t i = 0; i < nbc; ++i)
		box[i][0] = box[i][1] = box[i][2] = n, box[i][3] = box[i][4] = box[i][5] = -1;
	for (int x = 0; x < n; ++x)
		for (int y = 0; y < n; ++y)
			for (int z = 0; z < n; ++z) {
				if (!d[((size_t)x * n + y) * n + z])
					continue;
				int*      b = box[((size_t)(x / BRICK) * nb + y / BRICK) * nb + z / BRICK];
				const int v[3] = { x, y, z };
				for (int a = 0; a < 3; ++a)
					b[a] = v[a] < b[a] ? v[a] : b[a], b[3 + a] = v[a] > b[3 + a] ? v[a] : b[3 + a];
			}
	for (int bx = 0; bx < nb; ++bx)
		for (int by = 0; by < nb; ++by)
			for (int bz = 0; bz < nb; ++bz) {
				const size_t i = ((size_t)bx * nb + by) * nb + bz;
				if (occ[i]) {
					out[i] = 0;
					continue;
				}
				/* the nearest box with smoke, in rings of bricks around this one: the ring of the first box found
				 * and the next can hold the nearest; past them, every box is farther */
				const int b[3]  = { bx, by, bz };
				double    best  = INFINITY;
				int       found = -1;
				for (int r = 1; r < nb && (found < 0 || r <= found + 1); ++r)
					for (int X = bx - r; X <= bx + r; ++X)
						for (int Y = by - r; Y <= by + r; ++Y)
							for (int Z = bz - r; Z <= bz + r; ++Z) {
								if (X < 0 || Y < 0 || Z < 0 || X >= nb || Y >= nb || Z >= nb ||
									(abs(X - bx) < r && abs(Y - by) < r && abs(Z - bz) < r))
									continue;
								const int* s = box[((size_t)X * nb + Y) * nb + Z];
								if (s[3] < 0)
									continue;
								/* the Chebyshev distance from this brick to the box's voxel centres */
								double gap = 0;
								for (int a = 0; a < 3; ++a) {
									const double lo = b[a] * BRICK, hi = lo + BRICK;
									gap = fmax(gap, fmax(lo - (s[3 + a] + 0.5), (s[a] + 0.5) - hi));
								}
								best  = fmin(best, gap);
								found = found < 0 ? r : found;
							}
				const double voxels = isinf(best) ? 254 : floor(best - 1.1);
				const int    before = dist[i] >= 255 ? 254 : BRICK * (dist[i] - 1);
				int          jump   = voxels > before ? (int)voxels : before;
				jump                = jump > 254 ? 254 : jump < 0 ? 0 : jump;
				out[i]              = (uint8_t)(jump + 1);
			}
	free(box);
}

/* A brick's 12^3 texels of one 8-bit channel, border included and clamped to the level; texture order (u = numpy z
 * fastest, then v = y, slices w = x). */
static void brick_texels(const uint8_t* g, int n, int bx, int by, int bz, uint8_t out[SLOT * SLOT * SLOT]) {
	for (int w = 0; w < SLOT; ++w)
		for (int v = 0; v < SLOT; ++v)
			for (int u = 0; u < SLOT; ++u) {
				int X = bx * BRICK - 1 + w, Y = by * BRICK - 1 + v, Z = bz * BRICK - 1 + u;
				X = X < 0 ? 0 : X >= n ? n - 1 : X;
				Y = Y < 0 ? 0 : Y >= n ? n - 1 : Y;
				Z = Z < 0 ? 0 : Z >= n ? n - 1 : Z;
				out[(w * SLOT + v) * SLOT + u] = g[((size_t)X * n + Y) * n + Z];
			}
}

/* A slot's BC4 blocks (BLOCKS_PER_SLOT x 8 bytes): per slice, 3 x 3 blocks, rows of blocks along v. */
static void slot_bc4(const uint8_t tex[SLOT * SLOT * SLOT], uint8_t* out) {
	for (int w = 0; w < SLOT; ++w)
		for (int by = 0; by < 3; ++by)
			for (int bx = 0; bx < 3; ++bx) {
				uint8_t v[16];
				for (int y = 0; y < 4; ++y)
					for (int x = 0; x < 4; ++x)
						v[y * 4 + x] = tex[(w * SLOT + by * 4 + y) * SLOT + bx * 4 + x];
				bc4_block(v, out + ((w * 3 + by) * 3 + bx) * 8);
			}
}

/* Which of a BC4 block's 16 values decode to more than 0, as a GPU decodes them: a value between the endpoints is 0
 * only when its weighted sum of them is. */
static void bc4_nonzero(const uint8_t b[8], uint8_t nonzero[16]) {
	const int r0 = b[0], r1 = b[1];
	uint64_t  bits = 0;
	for (int k = 0; k < 6; ++k)
		bits |= (uint64_t)b[2 + k] << (8 * k);
	for (int i = 0; i < 16; ++i) {
		const int k = (int)(bits >> (3 * i) & 7);
		int       v;
		if (k < 2)
			v = k == 0 ? r0 : r1;
		else if (r0 > r1)
			v = (8 - k) * r0 + (k - 1) * r1;
		else
			v = k == 6 ? 0 : k == 7 ? 255 : (6 - k) * r0 + (k - 1) * r1;
		nonzero[i] = v > 0;
	}
}

/* A brick's smoke box (volume_pack.h's index): the points of the brick from which a sample can read smoke, from its
 * slot's density blocks as the GPU decodes them (BLOCKS_PER_SLOT blocks, `stride` bytes apart, the density's BC4
 * block first). A sample reads the texels whose centres are less than a voxel away along each axis (trilinear
 * filtering). Per texture axis u, v, w: the box's start in bits
 * 0-3 and its end in bits 4-7, in voxels from the brick's first face; start 10 and end 0 when no texel has smoke. */
static void slot_smoke_box(const uint8_t* blocks, int stride, uint8_t box[3]) {
	int lo[3] = { SLOT, SLOT, SLOT }, hi[3] = { -1, -1, -1 }; /* the texels with smoke, per axis */
	for (int w = 0; w < SLOT; ++w)
		for (int by = 0; by < 3; ++by)
			for (int bx = 0; bx < 3; ++bx) {
				uint8_t nz[16];
				bc4_nonzero(blocks + (size_t)((w * 3 + by) * 3 + bx) * stride, nz);
				for (int y = 0; y < 4; ++y)
					for (int x = 0; x < 4; ++x) {
						if (!nz[y * 4 + x])
							continue;
						const int s[3] = { bx * 4 + x, by * 4 + y, w };
						for (int a = 0; a < 3; ++a)
							lo[a] = s[a] < lo[a] ? s[a] : lo[a], hi[a] = s[a] > hi[a] ? s[a] : hi[a];
					}
			}
	for (int a = 0; a < 3; ++a) {
		/* texel s is the brick's voxel s - 1, its centre s - 0.5 voxels from the first face: the points less than
		 * a voxel from it are between s - 1.5 and s + 0.5, in whole voxels s - 2 to s + 1 */
		int start = hi[a] < 0 ? BRICK : lo[a] - 2, end = hi[a] < 0 ? 0 : hi[a] + 1;
		start     = start < 0 ? 0 : start > BRICK ? BRICK : start;
		end       = end < 0 ? 0 : end > BRICK ? BRICK : end;
		box[a]    = (uint8_t)(start | end << 4);
	}
}

/* Little-endian 16 bits. */
static void put16(uint8_t* p, unsigned v) {
	p[0] = (uint8_t)(v & 255u), p[1] = (uint8_t)(v >> 8 & 255u);
}

typedef struct LevelJob {
	const Level*    lv;
	int             level, nb, count, flame_count;
	const int*      order;      /* the occupied bricks, Morton order (brick index x * nb^2 + y * nb + z) */
	const int*      flame_of;   /* per occupied brick, its index among those with flames, -1 */
	uint8_t*        records;    /* 8 bytes per occupied brick: x, y, z, the densest point, flames, the smoke box (u, v, w) */
	uint8_t*        blocks;     /* density (and temperature) blocks */
	uint8_t*        flame_blocks;
} LevelJob;

static void level_brick(void* ctx, int i, int thread) {
	(void)thread;
	const LevelJob* j  = ctx;
	const Level*    lv = j->lv;
	const int       b = j->order[i], nb = j->nb;
	const int       bx = b / (nb * nb), by = b / nb % nb, bz = b % nb;
	uint8_t         d[SLOT * SLOT * SLOT], t[SLOT * SLOT * SLOT], f[SLOT * SLOT * SLOT];
	brick_texels(lv->d, lv->n, bx, by, bz, d);
	uint8_t densest = 0;
	for (int e = 0; e < SLOT * SLOT * SLOT; ++e)
		densest = d[e] > densest ? d[e] : densest;
	uint8_t* rec = j->records + (size_t)i * 8;
	rec[0] = (uint8_t)bx, rec[1] = (uint8_t)by, rec[2] = (uint8_t)bz, rec[3] = densest;
	rec[4] = j->flame_of[i] >= 0;
	if (j->level == 0)
		slot_bc4(d, j->blocks + (size_t)i * BLOCKS_PER_SLOT * 8);
	else {
		/* BC5: per block, density's BC4 then temperature's */
		brick_texels(lv->t, lv->n, bx, by, bz, t);
		uint8_t bd[BLOCKS_PER_SLOT * 8], bt[BLOCKS_PER_SLOT * 8];
		slot_bc4(d, bd);
		slot_bc4(t, bt);
		uint8_t* out = j->blocks + (size_t)i * BLOCKS_PER_SLOT * 16;
		for (int k = 0; k < BLOCKS_PER_SLOT; ++k)
			memcpy(out + k * 16, bd + k * 8, 8), memcpy(out + k * 16 + 8, bt + k * 8, 8);
	}
	/* the smoke box, from the density as the GPU decodes it */
	if (j->level == 0)
		slot_smoke_box(j->blocks + (size_t)i * BLOCKS_PER_SLOT * 8, 8, rec + 5);
	else
		slot_smoke_box(j->blocks + (size_t)i * BLOCKS_PER_SLOT * 16, 16, rec + 5);
	if (j->flame_of[i] >= 0) {
		brick_texels(lv->f, lv->n, bx, by, bz, f);
		slot_bc4(f, j->flame_blocks + (size_t)j->flame_of[i] * BLOCKS_PER_SLOT * 8);
	}
}

/* n bricks' blocks (BLOCKS_PER_SLOT x bytes each, one brick after the other) laid out as the pack stores them: brick i
 * at column i % PACK_ATLAS_SLOTS and row i / PACK_ATLAS_SLOTS, slice by slice (volume_pack.h). out holds
 * pack_slots_bytes(rows, bytes) bytes, zeroed. */
static void slots_layout(const uint8_t* src, uint32_t n, uint32_t rows, int bytes, uint8_t* out) {
	const size_t bpr = PACK_ATLAS_SLOTS * 3, bh = (size_t)rows * 3; /* blocks per row, rows of blocks per slice */
	for (uint32_t i = 0; i < n; ++i) {
		const size_t   sx = i % PACK_ATLAS_SLOTS, sy = i / PACK_ATLAS_SLOTS;
		const uint8_t* b  = src + (size_t)i * BLOCKS_PER_SLOT * bytes;
		for (int w = 0; w < SLOT; ++w)
			for (int r = 0; r < 3; ++r)
				memcpy(out + (((size_t)w * bh + sy * 3 + r) * bpr + sx * 3) * bytes, b + ((size_t)(w * 3 + r) * 3) * bytes, (size_t)3 * bytes);
	}
}

/* A level's chunk, unpacked (volume_pack.h): a PackLevelHead, the density blocks (BC4 at level 0, BC5 density then
 * temperature at the others) and the flame blocks laid out as rows of slots, the index and the flame index. Its rows
 * of slots go in *rows and *flame_rows. 0 if the level has more bricks than an atlas layer holds. */
static int write_level(const Level* lv, int level, Buf* out, uint16_t* rows_out, uint16_t* flame_rows_out) {
	const int    n = lv->n, nb = (n + BRICK - 1) / BRICK;
	const size_t nbc = (size_t)nb * nb * nb;
	uint8_t*     occ = calloc(nbc, 1);
	uint8_t*     fl  = calloc(nbc, 1);
	/* occupied: any 8-bit density in the brick's 12^3 texels; with flames: any 8-bit flames there */
	for (int x = 0; x < n; ++x)
		for (int y = 0; y < n; ++y)
			for (int z = 0; z < n; ++z) {
				const size_t i = ((size_t)x * n + y) * n + z;
				if (!lv->d[i] && !lv->f[i])
					continue;
				for (int a = -1; a <= 1; ++a)
					for (int b = -1; b <= 1; ++b)
						for (int c = -1; c <= 1; ++c) {
							const int X = x + a, Y = y + b, Z = z + c;
							if (X < -1 || Y < -1 || Z < -1)
								continue;
							/* the bricks whose border holds this voxel */
							const int BX = (X < 0 ? 0 : X) / BRICK, BY = (Y < 0 ? 0 : Y) / BRICK, BZ = (Z < 0 ? 0 : Z) / BRICK;
							if (BX >= nb || BY >= nb || BZ >= nb)
								continue;
							const size_t bi = ((size_t)BX * nb + BY) * nb + BZ;
							if (lv->d[i])
								occ[bi] = 1;
							if (lv->f[i])
								fl[bi] = 1;
						}
			}
	uint64_t* keyed = malloc(sizeof(uint64_t) * nbc);
	int       count = 0;
	for (int b = 0; b < (int)nbc; ++b)
		if (occ[b])
			keyed[count++] = (uint64_t)morton3((uint32_t)(b % nb), (uint32_t)(b / nb % nb), (uint32_t)(b / (nb * nb))) << 32 | (uint32_t)b;
	qsort(keyed, count, sizeof *keyed, cmp_u64);
	int* order    = malloc(sizeof(int) * (count ? count : 1));
	int* flame_of = malloc(sizeof(int) * (count ? count : 1));
	int  flames   = 0;
	for (int i = 0; i < count; ++i) {
		order[i]    = (int)(keyed[i] & 0xffffffffu);
		flame_of[i] = fl[order[i]] ? flames++ : -1;
	}
	const size_t bytes = level == 0 ? 8 : 16;
	LevelJob     job   = { lv, level, nb, count, flames, order, flame_of, malloc((size_t)count * 8 + 1),
						   malloc((size_t)count * BLOCKS_PER_SLOT * bytes + 1), malloc((size_t)flames * BLOCKS_PER_SLOT * 8 + 1) };
	parallel_for(count, level_brick, &job);
	uint8_t* dist = malloc(nbc), *jumps = malloc(nbc);
	brick_distances(occ, nb, dist);
	empty_jumps(lv->d, lv->n, nb, occ, dist, jumps);
	PackLevelHead head = { (uint32_t)count, (uint32_t)flames, (uint32_t)nb };
	head.rows          = ((uint32_t)count + PACK_ATLAS_SLOTS - 1) / PACK_ATLAS_SLOTS;
	head.flame_rows    = ((uint32_t)flames + PACK_ATLAS_SLOTS - 1) / PACK_ATLAS_SLOTS;
	head.index_rows    = ((uint32_t)nb + 1) & ~1u;
	const int ok       = head.rows <= PACK_ATLAS_SLOTS && nb <= PACK_INDEX_ROW;
	if (!ok)
		fprintf(stderr, "level %d: %d bricks, more than an atlas layer's %d\n", level, count, PACK_ATLAS_SLOTS * PACK_ATLAS_SLOTS);
	else {
		head.density_at     = pack_align(sizeof head);
		head.flames_at      = pack_align(head.density_at + pack_slots_bytes(head.rows, (uint32_t)bytes));
		head.index_at       = pack_align(head.flames_at + pack_slots_bytes(head.flame_rows, 8));
		head.flame_index_at = pack_align(head.index_at + pack_index_bytes(head.nb, head.index_rows));
		const size_t total  = head.flame_index_at + pack_flame_index_bytes(head.nb, head.index_rows);
		uint8_t*     chunk  = calloc(total, 1);
		memcpy(chunk, &head, sizeof head);
		slots_layout(job.blocks, head.bricks, head.rows, (int)bytes, chunk + head.density_at);
		slots_layout(job.flame_blocks, head.flame_bricks, head.flame_rows, 8, chunk + head.flames_at);
		uint8_t* index = chunk + head.index_at, *flame_index = chunk + head.flame_index_at;
		/* the empty bricks' jumps, then the occupied bricks' slots, smoke boxes, flames and densest points; the index
		 * is RGBA16, the flame index RGBA8 */
		for (int x = 0; x < nb; ++x)
			for (int y = 0; y < nb; ++y)
				for (int z = 0; z < nb; ++z)
					put16(index + (((size_t)x * head.index_rows + y) * PACK_INDEX_ROW + z) * 8 + 6, jumps[((size_t)x * nb + y) * nb + z]);
		for (int i = 0; i < count; ++i) {
			const uint8_t* r     = job.records + (size_t)i * 8;
			const size_t   texel = ((size_t)r[0] * head.index_rows + r[1]) * PACK_INDEX_ROW + r[2];
			uint8_t*       e     = index + texel * 8;
			e[0] = (uint8_t)(i % PACK_ATLAS_SLOTS), e[1] = r[5];
			e[2] = (uint8_t)(i / PACK_ATLAS_SLOTS), e[3] = r[6];
			e[4] = 0, e[5] = r[7];
			put16(e + 6, 0x8000u | (flame_of[i] >= 0 ? 0x100u : 0u) | r[3]);
			uint8_t* fe = flame_index + texel * 4;
			if (flame_of[i] >= 0)
				fe[0] = (uint8_t)(flame_of[i] % PACK_ATLAS_SLOTS), fe[1] = (uint8_t)(flame_of[i] / PACK_ATLAS_SLOTS);
			else
				fe[0] = fe[1] = fe[2] = 255;
			fe[3] = r[3];
		}
		buf_put(out, chunk, total);
		free(chunk);
		*rows_out = (uint16_t)head.rows, *flame_rows_out = (uint16_t)head.flame_rows;
	}
	free(occ), free(fl), free(keyed), free(order), free(flame_of), free(job.records), free(job.blocks), free(job.flame_blocks), free(dist), free(jumps);
	return ok;
}

/* The next coarser level: density and flames the mean of 2 x 2 x 2 voxels; the temperature the mean over the voxels
 * with smoke, each counted equally (on the log scale); `sharpen`: then the mean plus half its difference from a blur
 * over one voxel that leaves out the voxels no smoke reaches. In float, from the finer level's float values. */
typedef struct LevelF {
	int    n;
	float *d, *t, *f; /* density over the frame's densest, the temperature's log coordinate, flames over the axis's top */
} LevelF;

static LevelF coarser(const LevelF* a, int sharpen) {
	const int n = a->n, m = n / 2;
	LevelF    c = { m, malloc(sizeof(float) * (size_t)m * m * m), malloc(sizeof(float) * (size_t)m * m * m),
				  malloc(sizeof(float) * (size_t)m * m * m) };
	float*    reach = malloc(sizeof(float) * (size_t)m * m * m);
	for (int x = 0; x < m; ++x)
		for (int y = 0; y < m; ++y)
			for (int z = 0; z < m; ++z) {
				double sd = 0, sf = 0, st = 0, tw = 0, tall = 0;
				for (int k = 0; k < 8; ++k) {
					const size_t i = ((size_t)(2 * x + (k >> 2)) * n + 2 * y + ((k >> 1) & 1)) * n + 2 * z + (k & 1);
					sd += a->d[i], sf += a->f[i], tall += a->t[i];
					if (a->d[i] >= 0.5 / 255.0) /* smoke: a stored density that isn't 0 */
						st += a->t[i], tw += 1;
				}
				const size_t o = ((size_t)x * m + y) * m + z;
				c.d[o]         = (float)(sd / 8), c.f[o] = (float)(sf / 8);
				c.t[o]         = (float)(tw > 0 ? st / tw : tall / 8);
				reach[o]       = tw > 0;
			}
	if (sharpen) {
		float* masked = malloc(sizeof(float) * (size_t)m * m * m);
		for (size_t o = 0; o < (size_t)m * m * m; ++o)
			masked[o] = c.t[o] * reach[o];
		float* bm = gaussian_cube(masked, m, 1.0);
		float* br = gaussian_cube(reach, m, 1.0);
		for (size_t o = 0; o < (size_t)m * m * m; ++o)
			if (reach[o] > 0) {
				const double blurred = bm[o] / fmax(br[o], 1e-6);
				const double v       = c.t[o] + 0.5 * (c.t[o] - blurred);
				c.t[o]               = (float)(v < 0 ? 0 : v > 1 ? 1 : v);
			}
		free(masked), free(bm), free(br);
	}
	free(reach);
	return c;
}

static Level quantize(const LevelF* a) {
	const size_t c = (size_t)a->n * a->n * a->n;
	Level        l = { a->n, malloc(c), malloc(c), malloc(c) };
	for (size_t i = 0; i < c; ++i)
		l.d[i] = to_u8(a->d[i]), l.t[i] = to_u8(a->t[i]), l.f[i] = to_u8(a->f[i]);
	return l;
}

/* volume_fit's model: the fire tables are 16 temperatures by 8 flames, the albedo 16 by 8 densities */
#define FIT_NT 16
#define FIT_NF 8
#define FIT_ND 8

static float hg(float g, float c) {
	return (1.0f - g * g) / (4.0f * 3.14159265f * powf(1.0f + g * g - 2.0f * g * c, 1.5f));
}

/* A frame's tables and lighting table, as half floats (volume_pack.h). */
/* The share of the box lo..hi's cross-section whose column lets through less than PACK_OPAQUE_TRANSMITTANCE, the
 * mean over the three axes: `d` the density (numpy order), `k` the extinction per unit of density and metre. */
static float frame_opaque(const float* d, int n, const int lo[3], const int hi[3], double k, double voxel) {
	if (hi[0] < lo[0])
		return 0.0f;
	const double opaque_tau = -log(PACK_OPAQUE_TRANSMITTANCE);
	double       share      = 0.0;
	for (int axis = 0; axis < 3; ++axis) {
		const int a = (axis + 1) % 3, b = (axis + 2) % 3;
		long      opaque = 0, columns = 0;
		for (int i = lo[a]; i <= hi[a]; ++i)
			for (int j = lo[b]; j <= hi[b]; ++j) {
				double tau = 0.0;
				for (int t = lo[axis]; t <= hi[axis]; ++t) {
					int c[3];
					c[axis] = t, c[a] = i, c[b] = j;
					tau += d[((size_t)c[0] * n + c[1]) * n + c[2]];
				}
				opaque += tau * k * voxel >= opaque_tau;
				++columns;
			}
		share += columns ? (double)opaque / columns : 0.0;
	}
	return (float)(share / 3.0);
}

static void frame_tables(const FrameInfo* info, uint16_t* tables, uint16_t* lut) {
	static const float shadow[6]  = { 0.0625f, 0.125f, 0.25f, 0.5f, 1.0f, 2.0f };
	static const float phase_g[4] = { -0.3f, 0.0f, 0.3f, 0.6f };
	/* rows 0-7 the fire per metre, 8-15 per extinction (over flames), 16-23 the albedo (over density) */
	for (int iu = 0; iu < FIT_NT; ++iu)
		for (int iv = 0; iv < 8; ++iv)
			for (int c = 0; c < 4; ++c) {
				tables[((size_t)iv * PACK_TABLE_W + iu) * 4 + c] = float_to_half(c < 3 ? info->fire[(iu * FIT_NF + iv) * 3 + c] : 0.0f);
				tables[((size_t)(8 + iv) * PACK_TABLE_W + iu) * 4 + c] =
					float_to_half(c < 3 ? info->fire[(FIT_NT * FIT_NF + iu * FIT_NF + iv) * 3 + c] : 0.0f);
				tables[((size_t)(16 + iv) * PACK_TABLE_W + iu) * 4 + c] = float_to_half(c == 0 ? info->albedo[iu * FIT_ND + iv] : 0.0f);
			}
	for (int j = 0; j < PACK_LUT_COS; ++j)
		for (int i = 0; i < PACK_LUT_TAU; ++i) {
			const float cosv = -1.0f + 2.0f * j / (PACK_LUT_COS - 1);
			const float s    = (float)i / (PACK_LUT_TAU - 1);
			const float tau  = PACK_LUT_TAU_MAX * s * s;
			for (int c = 0; c < 3; ++c) {
				double v = 0.0;
				for (int q = 0; q < 4; ++q)
					for (int k = 0; k < 6; ++k)
						v += info->light_mix[q * 6 + k] * hg(phase_g[q], cosv) * exp(-shadow[k] * info->light_alphas[c] * tau);
				lut[((size_t)j * PACK_LUT_TAU + i) * 4 + c] = float_to_half((float)(v * info->light_tints[c]));
			}
			lut[((size_t)j * PACK_LUT_TAU + i) * 4 + 3] = 0;
		}
}

/* zstd-compresses buf as a chunk at the end of the file: level 19, with the literals left uncompressed. The bytes
 * zstd can't match here are mostly the BC blocks' near-random indices, which Huffman coding barely shrinks, and
 * decoding it is the slow part of unpacking. On frame 30's levels 0 and 1 against level 9 with Huffman coding: 2.4%
 * smaller and 22% faster to unpack (pack version 3). Any zstd decoder reads it. */
static int write_chunk(FILE* f, const Buf* b, PackChunk* chunk, int frame, int level, size_t* packed_total) {
	const size_t bound = ZSTD_compressBound(b->n);
	void*        dst   = malloc(bound);
	ZSTD_CCtx*   cctx  = ZSTD_createCCtx();
	size_t       z     = cctx ? ZSTD_CCtx_setParameter(cctx, ZSTD_c_compressionLevel, 19) : (size_t)-1;
	if (cctx && !ZSTD_isError(z))
		z = ZSTD_CCtx_setParameter(cctx, ZSTD_c_literalCompressionMode, ZSTD_ps_disable);
	if (cctx && !ZSTD_isError(z))
		z = ZSTD_compress2(cctx, dst, bound, b->p, b->n);
	ZSTD_freeCCtx(cctx);
	if (ZSTD_isError(z)) {
		fprintf(stderr, "zstd: %s\n", ZSTD_getErrorName(z));
		free(dst);
		return 0;
	}
	chunk->offset = (uint64_t)ftell(f);
	chunk->packed = (uint32_t)z, chunk->size = (uint32_t)b->n;
	chunk->frame = (uint16_t)frame, chunk->level = (uint8_t)level, chunk->pad = 0;
	const int ok = fwrite(dst, 1, z, f) == z;
	*packed_total += z;
	free(dst);
	return ok;
}

static int bake_pack(const char* grids_dir, const char* tables_dir, const char* out_dir, const char* name, const int* frames, int nf,
					 const char* look, double playback_fps, double cutoff) {
	char   path[1024];
	size_t size = 0;
	/* the grids' placement, the tables' axes */
	snprintf(path, sizeof path, "%s/meta.json", grids_dir);
	char* meta = read_file(path, &size);
	snprintf(path, sizeof path, "%s/axes.json", tables_dir);
	char* axes = read_file(path, &size);
	if (!meta || !axes) {
		fprintf(stderr, "%s/meta.json or %s/axes.json: missing\n", grids_dir, tables_dir);
		return 0;
	}
	const float origin[3] = { (float)json_number_at(meta, "origin", 0), (float)json_number_at(meta, "origin", 1),
							  (float)json_number_at(meta, "origin", 2) };
	const float voxel     = (float)json_number_at(meta, "voxel", 0);
	g_t_offset            = json_number_at(axes, "temperature_offset", 0);
	g_t_top               = json_number_at(axes, "temperature_top", 0);
	g_f_top               = json_number_at(axes, "flames_top", 0);
	double glow_m[3];
	for (int k = 0; k < 3; ++k)
		glow_m[k] = json_number_at(axes, "glow_m", k);
	const int density_asset = strstr(axes, "\"asset\"") != NULL;
	const double density_top = json_number_at(axes, "density_top", 0);
	free(meta);
	if (json_number_at(axes, "glow_albedo", 0) == 1) {
		/* the glow and the light below leave the albedo out of the glow */
		fprintf(stderr, "%s/axes.json: glow_albedo is 1, which the baker doesn't handle\n", tables_dir);
		free(axes);
		return 0;
	}
	if (!(g_t_top > 0) || !(g_f_top > 0) || !(glow_m[0] > 0) || !(voxel > 0)) {
		fprintf(stderr, "%s: missing axes\n", path);
		return 0;
	}
	SDL_CreateDirectory(out_dir);
	snprintf(path, sizeof path, "%s/%s.volume", out_dir, name);
	FILE* f = fopen(path, "wb");
	if (!f) {
		fprintf(stderr, "%s: not written\n", path);
		free(axes);
		return 0;
	}
	const int   chunks = nf * (2 + LEVELS);
	PackHeader  header = { "XWAVOL1", PACK_VERSION, (uint32_t)nf, LEVELS, 0, BRICK, SLOT, 0, (uint32_t)chunks, voxel,
						   { origin[0], origin[1], origin[2] } };
	PackChunk*  table  = calloc(chunks, sizeof(PackChunk));
	FrameInfo*  infos  = calloc(nf, sizeof(FrameInfo));
	double(*light)[3]  = calloc(nf, sizeof *light);
	fwrite(&header, sizeof header, 1, f);
	fwrite(table, sizeof(PackChunk), chunks, f);
	size_t       packed_level[LEVELS] = { 0 }, raw_level[LEVELS] = { 0 }, packed_frame = 0, raw_frame = 0;
	int          ci   = 0, grid = 0, glow_size = 0;
	static const char* names[3] = { "density", "temperature", "flames" };
	for (int i = 0; i < nf; ++i) {
		const double t0 = now_s();
		float*       g[3];
		int          n = 0;
		for (int k = 0; k < 3; ++k) {
			snprintf(path, sizeof path, "%s/f%03d_%s.npy", grids_dir, frames[i], names[k]);
			if (!(g[k] = load_npy_cube(path, &n)))
				return 0;
		}
		grid = n, glow_size = n / GLOW_FACTOR;
		const size_t count = (size_t)n * n * n;
		FrameInfo*   info  = &infos[i];
		/* the fit's tables */
		double k_frame = 0, tmp[N_FIRE * 3];
		snprintf(path, sizeof path, "%s/tables_f%03d.npz", tables_dir, frames[i]);
		if (read_npz_array(path, "A", tmp, N_ALB) != N_ALB || read_npz_array(path, "k", &k_frame, 1) != 1) {
			fprintf(stderr, "%s: no tables\n", path);
			return 0;
		}
		for (int e = 0; e < N_ALB; ++e)
			info->albedo[e] = (float)tmp[e];
		/* the cutoff: the box, the bricks, the levels and the light all follow from the density without that smoke */
		if (cutoff > 0.0)
			for (size_t e = 0; e < count; ++e)
				if (k_frame * g[0][e] < cutoff)
					g[0][e] = 0.0f;
		snprintf(path, sizeof path, "%s/tables3_f%03d.npz", tables_dir, frames[i]);
		if (read_npz_array(path, "fire_x", tmp, N_FIRE * 3) != N_FIRE * 3) {
			fprintf(stderr, "%s: no tables\n", path);
			return 0;
		}
		for (int e = 0; e < N_FIRE * 3; ++e)
			info->fire[e] = (float)tmp[e];
		double mix[N_MIX], tints[3], alphas[3];
		if (read_npz_array(path, "light_mix", mix, N_MIX) != N_MIX || read_npz_array(path, "light_tints", tints, 3) != 3 ||
			read_npz_array(path, "light_alphas", alphas, 3) != 3) {
			fprintf(stderr, "%s: no light model\n", path);
			return 0;
		}
		for (int e = 0; e < N_MIX; ++e)
			info->light_mix[e] = (float)mix[e];
		for (int e = 0; e < 3; ++e)
			info->light_tints[e] = (float)tints[e], info->light_alphas[e] = (float)alphas[e];
		info->k = (float)k_frame;
		/* level 0 in float: density over the frame's densest, the temperature's log coordinate, flames over the axis */
		double dmax = 0;
		for (size_t e = 0; e < count; ++e)
			dmax = fmax(dmax, g[0][e]);
		info->density_max = (float)(dmax > 0 ? dmax : 1.0);
		(void)density_asset, (void)density_top; /* a renderer reads the albedo at density / density_top (axes.json) */
		LevelF lf = { n, malloc(sizeof(float) * count), malloc(sizeof(float) * count), malloc(sizeof(float) * count) };
		int    lo[3] = { n, n, n }, hi[3] = { -1, -1, -1 };
		for (size_t e = 0; e < count; ++e) {
			lf.d[e] = (float)(g[0][e] / info->density_max);
			lf.t[e] = (float)temp_coord(g[1][e]);
			lf.f[e] = (float)fmin(fmax(g[2][e] / g_f_top, 0.0), 1.0);
			if (lf.d[e] >= 0.5 / 255.0) {
				const int c[3] = { (int)(e / ((size_t)n * n)), (int)(e / n % n), (int)(e % n) };
				for (int a = 0; a < 3; ++a)
					lo[a] = c[a] < lo[a] ? c[a] : lo[a], hi[a] = c[a] > hi[a] ? c[a] : hi[a];
			}
		}
		memcpy(info->box_lo, lo, sizeof lo);
		memcpy(info->box_hi, hi, sizeof hi);
		info->opaque = frame_opaque(g[0], n, lo, hi, k_frame, voxel);
		/* the glow: the flames blurred over the fit's distances, weighted by its colours, the mean of 4^3 voxels */
		float* blurs[3];
		for (int k = 0; k < 3; ++k)
			blurs[k] = gaussian_cube(g[2], n, glow_m[k] / voxel);
		const int h = glow_size;
		float*    glow = calloc((size_t)h * h * h * 3, sizeof(float));
		float     gmax = 0;
		for (int x = 0; x < h; ++x)
			for (int y = 0; y < h; ++y)
				for (int z = 0; z < h; ++z) {
					float rgb[3] = { 0, 0, 0 };
					for (int a = 0; a < GLOW_FACTOR; ++a)
						for (int b = 0; b < GLOW_FACTOR; ++b)
							for (int c = 0; c < GLOW_FACTOR; ++c) {
								const size_t e = ((size_t)(GLOW_FACTOR * x + a) * n + GLOW_FACTOR * y + b) * n + GLOW_FACTOR * z + c;
								for (int k = 0; k < 3; ++k)
									for (int ch = 0; ch < 3; ++ch)
										rgb[ch] += blurs[k][e] * info->fire[(N_FIRE - 3 + k) * 3 + ch];
							}
					float* o = glow + (((size_t)x * h + y) * h + z) * 3;
					for (int ch = 0; ch < 3; ++ch)
						o[ch] = rgb[ch] / (GLOW_FACTOR * GLOW_FACTOR * GLOW_FACTOR), gmax = fmaxf(gmax, o[ch]);
				}
		info->glow_scale = gmax > 0 ? gmax : 1.0f;
		if (!frame_light(g, blurs, n, origin, voxel, k_frame, info->fire, 0.0, light[i])) {
			fprintf(stderr, "the light: the views' grid is wrong\n");
			return 0;
		}
		/* the frame's tables chunk: FrameInfo, the tables and the lighting table */
		Buf fb = { 0 };
		{
			uint8_t* tc = calloc(pack_tables_chunk_bytes(), 1);
			memcpy(tc, info, sizeof *info);
			frame_tables(info, (uint16_t*)(tc + pack_tables_at()), (uint16_t*)(tc + pack_lut_at()));
			buf_put(&fb, tc, pack_tables_chunk_bytes());
			free(tc);
		}
		if (!write_chunk(f, &fb, &table[ci++], i, PACK_LEVEL_TABLES, &packed_frame))
			return 0;
		raw_frame += fb.n;
		fb.n = 0;
		/* The glow, in BC7: the slices along x, one after the other, make a 2D image h wide (z) and h * h tall (x, then
		 * y). h is a multiple of 4, so no block crosses two slices. Alpha is 255, so the encoder spends no bits on it.
		 * Then each slice's rows of blocks padded to PACK_GLOW_ROW texels, and the slices to PACK_GLOW_TALL rows. */
		if (h % 4 || h > PACK_GLOW_ROW || h > PACK_GLOW_TALL) {
			fprintf(stderr, "the glow is %d texels, not a multiple of 4 up to %d\n", h, PACK_GLOW_TALL);
			return 0;
		}
		uint8_t*     glow8 = malloc((size_t)h * h * h * 4);
		const size_t bc7   = bc7_codec_image_size(h, h * h);
		uint8_t*     glow7 = malloc(bc7);
		for (size_t e = 0; e < (size_t)h * h * h; ++e) {
			for (int ch = 0; ch < 3; ++ch)
				glow8[e * 4 + ch] = to_u8(glow[e * 3 + ch] / info->glow_scale);
			glow8[e * 4 + 3] = 255;
		}
		if (bc7_codec_encode_image(glow7, bc7, glow8, h, h * h, BC7_QUALITY_UBER) != bc7) {
			fprintf(stderr, "the glow's BC7 encoding failed\n");
			return 0;
		}
		{
			uint8_t*     gp  = calloc(pack_glow_bytes((uint32_t)h), 1);
			const size_t row = (size_t)h / 4 * 16; /* a row of blocks, unpadded */
			for (int x = 0; x < h; ++x)
				for (int by = 0; by < h / 4; ++by)
					memcpy(gp + ((size_t)x * (PACK_GLOW_TALL / 4) + by) * (PACK_GLOW_ROW / 4) * 16, glow7 + ((size_t)x * (h / 4) + by) * row, row);
			buf_put(&fb, gp, pack_glow_bytes((uint32_t)h));
			free(gp);
		}
		if (!write_chunk(f, &fb, &table[ci++], i, PACK_LEVEL_GLOW, &packed_frame))
			return 0;
		raw_frame += fb.n;
		free(fb.p), free(glow8), free(glow7), free(glow);
		for (int k = 0; k < 3; ++k)
			free(blurs[k]), free(g[k]);
		/* the levels */
		LevelF cur = lf;
		for (int L = 0; L < LEVELS; ++L) {
			Level q  = quantize(&cur);
			Buf   lb = { 0 };
			if (cur.n % 2 && L + 1 < LEVELS) {
				fprintf(stderr, "level %d is %d voxels, odd: the grids should be 208^3\n", L, cur.n);
				return 0;
			}
			uint16_t rows = 0, flame_rows = 0;
			if (!write_level(&q, L, &lb, &rows, &flame_rows) || !write_chunk(f, &lb, &table[ci], i, L, &packed_level[L]))
				return 0;
			table[ci].rows = rows, table[ci].flame_rows = flame_rows;
			++ci;
			raw_level[L] += lb.n;
			free(lb.p), free(q.d), free(q.t), free(q.f);
			if (L + 1 < LEVELS) {
				LevelF next = coarser(&cur, L == 0);
				free(cur.d), free(cur.t), free(cur.f);
				cur = next;
			}
		}
		free(cur.d), free(cur.t), free(cur.f);
		printf("PACK frame %d (%.1f s)\n", frames[i], now_s() - t0);
		fflush(stdout);
	}
	header.grid = (uint32_t)grid, header.glow_size = (uint32_t)glow_size;
	fseek(f, 0, SEEK_SET);
	fwrite(&header, sizeof header, 1, f);
	fwrite(table, sizeof(PackChunk), chunks, f);
	const int ok = !fclose(f);
	size_t packed = packed_frame;
	printf("PACK %s/%s.volume: frames' tables and glow %.1f MB (%.1f unpacked)", out_dir, name, packed_frame / 1e6, raw_frame / 1e6);
	for (int L = 0; L < LEVELS; ++L) {
		printf(", level %d %.1f MB (%.1f)", L, packed_level[L] / 1e6, raw_level[L] / 1e6);
		packed += packed_level[L];
	}
	printf("; in all %.1f MB\n", packed / 1e6);
	/* NAME.yaml: what the game needs before reading the chunks */
	snprintf(path, sizeof path, "%s/%s.yaml", out_dir, name);
	FILE* y = fopen(path, "w");
	if (y) {
		fprintf(y, "# %s: an explosion volume, written by volume_bake\n", name);
		fprintf(y, "frames: %d\nframe_seconds: %.9g\nvoxel: %.9g\ngrid: %d\nlevels: %d\nbrick: %d\nslot: %d\nglow_size: %d\n", nf, 1.0 / playback_fps,
				voxel, grid, LEVELS, BRICK, SLOT, glow_size);
		fprintf(y, "origin: [%.9g, %.9g, %.9g]\n", origin[0], origin[1], origin[2]);
		fprintf(y, "axes:\n  temperature_offset: %.9g\n  temperature_top: %.9g\n  flames_top: %.9g\n  density_axis: %s\n  density_top: %.9g\n",
				g_t_offset, g_t_top, g_f_top, density_asset ? "asset" : "frame", density_top);
		fprintf(y, "  glow_m: [%.9g, %.9g, %.9g]\n", glow_m[0], glow_m[1], glow_m[2]);
		if (look) {
			char* lj = read_file(look, &size);
			if (lj) {
				/* the colour treatment's parameters, as fitted (look/look_params.json): JSON is YAML too, so the
				 * file's text is the key's value */
				fprintf(y, "colour_treatment:\n");
				for (char* line = strtok(lj, "\n"); line; line = strtok(NULL, "\n"))
					fprintf(y, "  %s\n", line);
				free(lj);
			}
		}
		fprintf(y, "frame:  # per frame: k, the densest voxel the densities are stored over, the glow's scale, the box of the voxels "
				   "with smoke (numpy axes, inclusive), the share of its cross-section that is opaque (FrameInfo)\n");
		for (int i = 0; i < nf; ++i)
			fprintf(y, "  - {k: %.9g, density_max: %.9g, glow_scale: %.9g, box: [%d, %d, %d, %d, %d, %d], opaque: %.4f}\n", infos[i].k,
					infos[i].density_max, infos[i].glow_scale, infos[i].box_lo[0], infos[i].box_lo[1], infos[i].box_lo[2], infos[i].box_hi[0],
					infos[i].box_hi[1], infos[i].box_hi[2], infos[i].opaque);
		double peak = 0;
		for (int i = 0; i < nf; ++i)
			for (int ch = 0; ch < 3; ++ch)
				peak = fmax(peak, light[i][ch]);
		fprintf(y, "light_peak_fit_units: %.9g  # the brightest channel of the light below, before the division\n", peak);
		fprintf(y, "light:  # per frame: the fire's light, linear RGB, over its brightest channel of any frame (volume_bake.c, "
				   "frame_light)\n");
		for (int i = 0; i < nf; ++i)
			fprintf(y, "  - [%.6g, %.6g, %.6g]\n", peak > 0 ? light[i][0] / peak : 0, peak > 0 ? light[i][1] / peak : 0,
					peak > 0 ? light[i][2] / peak : 0);
		fclose(y);
	}
	free(table), free(infos), free(light), free(axes);
	return ok;
}

/* ---- main ---- */

static const char* USAGE =
	"Usage: volume_bake sixway [--pixels N] [--max-error E] [--look FILE] [--playback-fps N] [--width M] [--threads N]\n"
	"                        [--frames FIRST-LAST] EXPORT_DIR OUT_DIR NAME\n"
	"       volume_bake look EXPORT_DIR OUT_JSON\n"
	"       volume_bake grids [--threads N] SRC_DIR OUT_DIR FRAMES\n"
	"       volume_bake flipbook [--pixels N] [--scene-capture PATH] [--sun X,Y,Z] [--ambient A] [--peak P]\n"
	"                        [--work DIR] FOLDER NAME\n"
	"       volume_bake pack [--threads N] [--look LOOK_JSON] [--cutoff C] (--export EXPORT_DIR |\n"
	"                        --playback-fps N) GRIDS_DIR TABLES_DIR OUT_DIR NAME FRAMES\n"
	"  sixway: a six-way flipbook, OUT_DIR/NAME_sixway.yaml and its textures, from an EmberGen export made\n"
	"         to the recipe in modding/explosions.md. Its look is fitted from cam_front's Render All and\n"
	"         its SDR layer, or read from --look FILE.\n"
	"  look:  the look fitted from an export's cam_front pictures, written to OUT_JSON, for --look.\n"
	"  grids: the 208^3 grids by least squares from the 416^3 ones (export_grids.py's), for volume_fit and\n"
	"         the pack.\n"
	"  pack:  OUT_DIR/NAME.volume and NAME.yaml from the 208^3 grids and volume_fit's tables (TABLES_DIR, "
	"with\n"
	"         its axes.json); --look adds the colour treatment's parameters to NAME.yaml. The frames' "
	"playback\n"
	"         rate: \"playback_fps\" in EXPORT_DIR/export.json, or --playback-fps N, which wins over it.\n"
	"         --cutoff C drops the smoke thinner than C, an optical depth per metre (the fit's k times the\n"
	"         density); 0.0045 by default, 0 keeps all of it.\n"
	"  flipbook: the flat flipbook of the volume FOLDER/NAME (FOLDER: the mod's flight/effects/volumes),\n"
	"         FOLDER/NAME_flipbook.yaml, from N-pixel images (512). An effect's volume layer draws it where\n"
	"         the volume isn't drawn.\n"
	"  FRAMES: 0-99:1 (first-last:stride) or 0,2,4.\n";

static int parse_frames(const char* s, int* frames, int max) {
	int a0, a1, st, n = 0;
	if (sscanf(s, "%d-%d:%d", &a0, &a1, &st) == 3 && st > 0) {
		for (int f = a0; f <= a1 && n < max; f += st)
			frames[n++] = f;
		return n;
	}
	double    list[1024];
	const int c = parse_list(s, list, max < 1024 ? max : 1024);
	for (int i = 0; i < c; ++i)
		frames[n++] = (int)list[i];
	return n;
}

/* volume_sixway.c: the six-way flipbook (volume_bake sixway) and its checks */
int sixway_codec_main(int argc, char** argv);
int sixway_vdb_check_main(int argc, char** argv);
int sixway_bake_main(int argc, char** argv);
int sixway_check_main(int argc, char** argv);
/* volume_look.c: an explosion's look (volume_bake look) */
int volume_look_main(int argc, char** argv);

int main(int argc, char** argv) {
	if (argc < 2 || !strcmp(argv[1], "--help") || !strcmp(argv[1], "-h")) {
		fputs(USAGE, argc < 2 ? stderr : stdout);
		return argc < 2 ? 2 : 0;
	}
	if (!strcmp(argv[1], "sixway-codec"))
		return sixway_codec_main(argc, argv);
	if (!strcmp(argv[1], "sixway"))
		return sixway_bake_main(argc, argv);
	if (!strcmp(argv[1], "look"))
		return volume_look_main(argc, argv);
	if (!strcmp(argv[1], "sixway-check"))
		return sixway_check_main(argc, argv);
	if (!strcmp(argv[1], "vdb-check"))
		return sixway_vdb_check_main(argc, argv);
	if (!strcmp(argv[1], "flipbook"))
		return VolumeFlipbook_Main(argc, argv);
	int         threads = SDL_GetNumLogicalCPUCores();
	const char* look    = NULL;
	const char* export_dir = NULL;
	double      playback_fps = NAN;
	double      cutoff       = DEFAULT_CUTOFF;
	const char* pos[8];
	int         npos = 0;
	for (int i = 2; i < argc; ++i) {
		if (!strcmp(argv[i], "--threads") && i + 1 < argc)
			threads = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--look") && i + 1 < argc)
			look = argv[++i];
		else if (!strcmp(argv[i], "--export") && i + 1 < argc)
			export_dir = argv[++i];
		else if (!strcmp(argv[i], "--playback-fps") && i + 1 < argc)
			playback_fps = atof(argv[++i]);
		else if (!strcmp(argv[i], "--cutoff") && i + 1 < argc)
			cutoff = atof(argv[++i]);
		else if (argv[i][0] == '-' && argv[i][1] == '-') {
			fprintf(stderr, "unknown option %s\n%s", argv[i], USAGE);
			return 2;
		} else if (npos < 8)
			pos[npos++] = argv[i];
	}
	g_threads = threads < 1 ? 1 : threads > MAX_THREADS ? MAX_THREADS : threads;
	bc7_codec_init();
	bc7_codec_set_max_threads((unsigned)g_threads);
	if (!strcmp(argv[1], "grids") && npos == 3) {
		static int frames[4096];
		const int  nf = parse_frames(pos[2], frames, 4096);
		if (nf <= 0) {
			fprintf(stderr, "no frames in \"%s\"\n", pos[2]);
			return 2;
		}
		const double t0 = now_s();
		if (!bake_grids(pos[0], pos[1], frames, nf))
			return 1;
		printf("GRIDS done, %d frames (%.0f s)\n", nf, now_s() - t0);
		return 0;
	}
	if (!strcmp(argv[1], "pack") && npos == 5) {
		static int frames[4096];
		const int  nf = parse_frames(pos[4], frames, 4096);
		if (nf <= 0 || nf > 65535) {
			fprintf(stderr, "no frames in \"%s\"\n", pos[4]);
			return 2;
		}
		if (isnan(playback_fps) && export_dir) {
			char path[1024];
			snprintf(path, sizeof path, "%s/export.json", export_dir);
			char* meta = read_file(path, NULL);
			if (!meta) {
				fprintf(stderr, "%s: can't read it\n", path);
				return 1;
			}
			playback_fps = json_number_at(meta, "playback_fps", 0);
			free(meta);
			if (isnan(playback_fps)) {
				fprintf(stderr, "%s: no \"playback_fps\" (the rate the frames play at, in frames per second)\n", path);
				return 1;
			}
		}
		if (isnan(playback_fps) || playback_fps <= 0) {
			fprintf(stderr, "pack: the playback rate is missing or not positive: give --export EXPORT_DIR (its export.json's "
							"\"playback_fps\") or --playback-fps N\n");
			return 2;
		}
		const double t0 = now_s();
		if (!bake_pack(pos[0], pos[1], pos[2], pos[3], frames, nf, look, playback_fps, cutoff))
			return 1;
		printf("PACK done, %d frames (%.0f s)\n", nf, now_s() - t0);
		return 0;
	}
	fputs(USAGE, stderr);
	return 2;
}
