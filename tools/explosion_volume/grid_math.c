/*
 * Maths on the explosion's grids (grid_math.h).
 */
#include "grid_math.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "tool_threads.h"

/* ---- The Gaussian blur of a cube ---- */

/* A blur along one axis of the cube: src into dst. */
typedef struct AxisBlur {
	const float* src;
	float*       dst;
	int          n, axis, radius;
	const float* kernel;
	float*       lines; /* per thread: one line with its mirrored ends, n + 2 radius floats */
} AxisBlur;

/* One line of the cube along the blur's axis; item: the line's place on the two other axes. The line is first copied
 * with its mirrored ends into the thread's buffer, so the sum reads memory in order without checking the ends. A line
 * of zeros blurs to zeros. */
static void blur_line(void* context, int item, int thread) {
	const AxisBlur* blur = context;
	const int       n = blur->n, radius = blur->radius;
	const size_t    stride = blur->axis == 0 ? (size_t)n * n : blur->axis == 1 ? (size_t)n : 1;
	const int       a = item / n, b = item % n;
	const size_t    first  = blur->axis == 0   ? (size_t)a * n + b
							 : blur->axis == 1 ? (size_t)a * n * n + b
											   : ((size_t)a * n + b) * n;
	float*          line   = blur->lines + (size_t)thread * (n + 2 * radius);
	int             any    = 0;
	for (int i = -radius; i < n + radius; ++i) {
		int mirrored = i;
		while (mirrored < 0 || mirrored >= n)
			mirrored = mirrored < 0 ? -mirrored - 1 : 2 * n - mirrored - 1;
		const float value = blur->src[first + (size_t)mirrored * stride];
		line[i + radius]  = value;
		any |= value != 0.0f;
	}
	if (!any) {
		for (int i = 0; i < n; ++i)
			blur->dst[first + (size_t)i * stride] = 0.0f;
		return;
	}
	for (int i = 0; i < n; ++i) {
		const float* taps = line + i;
		float        sum  = 0.0f;
		for (int k = 0; k <= 2 * radius; ++k)
			sum += blur->kernel[k] * taps[k];
		blur->dst[first + (size_t)i * stride] = sum;
	}
}

/* The blur at full resolution, one axis after another. */
static float* gaussian_cube_exact(const float* grid, int n, double sigma) {
	const int radius = (int)(4.0 * sigma + 0.5);
	float*    kernel = malloc(sizeof(float) * (2 * radius + 1));
	double    sum    = 0;
	for (int k = -radius; k <= radius; ++k)
		sum += exp(-0.5 * k * k / (sigma * sigma));
	for (int k = -radius; k <= radius; ++k)
		kernel[k + radius] = (float)(exp(-0.5 * k * k / (sigma * sigma)) / sum);
	const size_t count = (size_t)n * n * n;
	float *      a = malloc(count * sizeof(float)), *b = malloc(count * sizeof(float));
	float*       lines = malloc(sizeof(float) * (size_t)MAX_THREADS * (n + 2 * radius));
	const float* in    = grid;
	float*       out   = a;
	for (int axis = 0; axis < 3; ++axis) {
		AxisBlur blur = { in, out, n, axis, radius, kernel, lines };
		parallel_for(n * n, blur_line, &blur);
		in  = out;
		out = out == a ? b : a;
	}
	free(lines);
	free(kernel);
	free(out); /* the buffer that doesn't hold the result */
	return (float*)in;
}

/* A change of resolution by a factor of `factor` between a fine n^3 grid and a coarse one. */
typedef struct Rescale {
	const float* src;
	float*       dst;
	int          n, factor;
} Rescale;

/* One slab of coarse voxels: the mean of the factor^3 fine voxels of each. */
static void average_slab(void* context, int coarse_x, int thread) {
	(void)thread;
	const Rescale* r = context;
	const int      n = r->n, f = r->factor, m = n / f;
	const float    share = 1.0f / (float)(f * f * f);
	for (int x = coarse_x * f; x < (coarse_x + 1) * f; ++x)
		for (int y = 0; y < n; ++y)
			for (int z = 0; z < n; ++z)
				r->dst[((size_t)coarse_x * m + y / f) * m + z / f] += r->src[((size_t)x * n + y) * n + z] * share;
}

/* One slab of fine voxels, read trilinearly from the coarse grid: fine voxel i is at coarse coordinate
 * (i - (factor - 1) / 2) / factor, kept inside the coarse grid. */
static void interpolate_slab(void* context, int x, int thread) {
	(void)thread;
	const Rescale* r = context;
	const int      n = r->n, f = r->factor, m = n / f;
	for (int y = 0; y < n; ++y)
		for (int z = 0; z < n; ++z) {
			Trilinear    t;
			const double at[3] = { fmin(fmax((x - 0.5 * (f - 1)) / f, 0.0), m - 1.0), fmin(fmax((y - 0.5 * (f - 1)) / f, 0.0), m - 1.0),
								   fmin(fmax((z - 0.5 * (f - 1)) / f, 0.0), m - 1.0) };
			trilinear_at(&t, m, at[0], at[1], at[2]);
			r->dst[((size_t)x * n + y) * n + z] = trilinear_read(&t, r->src, m);
		}
}

/* A wide blur is made on the grid averaged over f^3 voxels, f the largest power of two up to sigma / 4 that divides
 * n, then read back trilinearly. Averaging over f voxels adds a variance of (f^2 - 1) / 12 voxels^2, and reading back
 * about f^2 / 6, so the coarse blur is narrower to keep the same total. With at least 4 coarse voxels per sigma, the
 * result is within a fraction of a percent of the exact blur, for f^3 times fewer voxels and f times shorter kernels;
 * near the grid's faces, the mirrored ends differ a little. */
float* gaussian_cube(const float* grid, int n, double sigma) {
	int factor = 1;
	while (sigma / (2 * factor) >= 4.0 && n % (2 * factor) == 0)
		factor *= 2;
	if (factor == 1)
		return gaussian_cube_exact(grid, n, sigma);
	const int    m      = n / factor;
	const double coarse = sqrt(fmax(sigma * sigma - (factor * factor - 1) / 12.0 - factor * factor / 6.0, 0.25)) / factor;
	float*       small  = calloc((size_t)m * m * m, sizeof(float));
	Rescale      down   = { grid, small, n, factor };
	parallel_for(m, average_slab, &down);
	float* blurred = gaussian_cube_exact(small, m, coarse);
	free(small);
	float*  out = malloc(sizeof(float) * (size_t)n * n * n);
	Rescale up  = { blurred, out, n, factor };
	parallel_for(n, interpolate_slab, &up);
	free(blurred);
	return out;
}

/* ---- Numbers ---- */

void hash3(uint32_t a, uint32_t b, uint32_t c, double out[3]) {
	uint32_t v[3] = { a * 1664525u + 1013904223u, b * 1664525u + 1013904223u, c * 1664525u + 1013904223u };
	for (int round = 0; round < 2; ++round) {
		v[0] += v[1] * v[2], v[1] += v[2] * v[0], v[2] += v[0] * v[1];
		for (int i = 0; i < 3; ++i)
			v[i] ^= v[i] >> 16;
	}
	for (int i = 0; i < 3; ++i)
		out[i] = v[i] * (1.0 / 4294967296.0);
}

static int compare_doubles(const void* a, const void* b) {
	const double x = *(const double*)a, y = *(const double*)b;
	return x < y ? -1 : x > y;
}

double median(double* values, size_t n) {
	if (!n)
		return NAN;
	qsort(values, n, sizeof *values, compare_doubles);
	return n % 2 ? values[n / 2] : 0.5 * (values[n / 2 - 1] + values[n / 2]);
}

/* ---- Views ---- */

static void normalize3(double v[3]) {
	const double length = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	v[0] /= length, v[1] /= length, v[2] /= length;
}

static void cross3(const double a[3], const double b[3], double out[3]) {
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

/* The direction of the octahedral grid's cell (i, j), of 5 x 5: the lower half of the octahedron folds out to the
 * corners. */
static void octahedral_direction(int i, int j, double d[3]) {
	const double u = -1 + 2 * i / 4.0, v = -1 + 2 * j / 4.0;
	d[0] = u, d[1] = v, d[2] = 1.0 - fabs(u) - fabs(v);
	if (d[2] < 0) {
		const double sx = d[0] >= 0 ? 1.0 : -1.0, sy = d[1] >= 0 ? 1.0 : -1.0;
		d[0] = (1.0 - fabs(v)) * sx;
		d[1] = (1.0 - fabs(u)) * sy;
	}
	normalize3(d);
}

static int seen_before(double (*direction)[3], int count, const double d[3]) {
	for (int k = 0; k < count; ++k) {
		const double dx = d[0] - direction[k][0], dy = d[1] - direction[k][1], dz = d[2] - direction[k][2];
		if (dx * dx + dy * dy + dz * dz < 1e-12)
			return 1;
	}
	return 0;
}

int octahedral_views(double direction[OCTAHEDRAL_VIEWS][3], double right[OCTAHEDRAL_VIEWS][3], double up[OCTAHEDRAL_VIEWS][3]) {
	int count = 0;
	for (int j = 0; j < 5; ++j)
		for (int i = 0; i < 5; ++i) {
			double d[3];
			octahedral_direction(i, j, d);
			if (seen_before(direction, count, d))
				continue;
			if (count == OCTAHEDRAL_VIEWS)
				return 0;
			memcpy(direction[count], d, sizeof d);
			/* the picture's up is toward +Z, or +Y for the views along Z */
			const double toward_z[3] = { 0, 0, fabs(d[2]) < 0.999 ? 1.0 : 0.0 };
			const double toward_y[3] = { 0, 1, 0 };
			cross3(fabs(d[2]) < 0.999 ? toward_z : toward_y, d, right[count]);
			normalize3(right[count]);
			cross3(d, right[count], up[count]);
			++count;
		}
	return count == OCTAHEDRAL_VIEWS;
}

void direction_weights(const double (*direction)[3], int count, double* weight) {
	/* 200 000 directions spread evenly on a Fibonacci sphere */
	const int samples = 200000;
	for (int d = 0; d < count; ++d)
		weight[d] = 0;
	for (int i = 0; i < samples; ++i) {
		const double z = 1 - (2 * i + 1.0) / samples, r = sqrt(1 - z * z), angle = i * 2.399963229728653;
		const double p[3]    = { r * cos(angle), r * sin(angle), z };
		int          closest = 0;
		double       best    = -2;
		for (int d = 0; d < count; ++d) {
			const double dot = p[0] * direction[d][0] + p[1] * direction[d][1] + p[2] * direction[d][2];
			if (dot > best)
				best = dot, closest = d;
		}
		weight[closest] += 1.0 / samples;
	}
}
