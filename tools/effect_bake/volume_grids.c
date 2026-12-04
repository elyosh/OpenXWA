/*
 * effect_bake grids [--threads N] SRC_DIR OUT_DIR FRAMES
 *
 * Downsamples an explosion's 416^3 simulation grids to 208^3 by least squares. SRC_DIR holds the float16 grids
 * fFFF_{density,temperature,flames}.npy and a meta.json that gives their origin and voxel size. Writes the 208^3 grids
 * and their meta.json to OUT_DIR in the same format, for volume_fit and effect_bake pack.
 *
 * Each coarse grid is the one whose trilinear sampling at the fine voxel centres is closest to the fine grid. A fine
 * voxel centre is a quarter of a voxel from a coarse one, so sampling along one axis takes 3/4 of the nearer coarse
 * voxel and 1/4 of the other. Every operator therefore works on one line of voxels at a time, and the normal matrix
 * along an axis is tridiagonal. Density and flames are kept non-negative (projected gradient with momentum, FISTA, 40
 * steps starting from the 2 x 2 x 2 mean). Temperature is smooth, so it uses the plain solution, clamped to the fine
 * grid's range.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "numpy_files.h"
#include "tool_text.h"
#include "tool_threads.h"
#include "effect_bake.h"

/* ---- Sampling along one axis: a fine line of n voxels from a coarse line of m = n / 2 ---- */

typedef struct Reading {
	int     fine, coarse;
	int *   first, *second;                 /* per fine voxel: the two coarse voxels it samples */
	double *first_weight, *second_weight;   /* and their weights */
	double *diagonal, *beside;              /* U^T U: diagonal and off-diagonal (j, j + 1) entries */
	double *factor_diagonal, *factor_lower; /* LDL^T factorisation of U^T U, for the plain solution */
	double  largest_eigenvalue;
} Reading;

/* Returns the largest eigenvalue of U^T U, by power iteration. */
static double largest_eigenvalue(const Reading* r) {
	const int m      = r->coarse;
	double*   v      = malloc(sizeof(double) * m);
	double*   w      = malloc(sizeof(double) * m);
	double    lambda = 0;
	for (int j = 0; j < m; ++j)
		v[j] = 1.0 + 0.01 * (j % 7);
	for (int step = 0; step < 3000; ++step) {
		double norm = 0;
		for (int j = 0; j < m; ++j) {
			w[j] = r->diagonal[j] * v[j] + (j > 0 ? r->beside[j - 1] * v[j - 1] : 0) + (j + 1 < m ? r->beside[j] * v[j + 1] : 0);
			norm += w[j] * w[j];
		}
		norm = sqrt(norm);
		for (int j = 0; j < m; ++j)
			v[j] = w[j] / norm;
		lambda = norm;
	}
	free(v), free(w);
	return lambda;
}

static Reading make_reading(int fine) {
	Reading r = { fine, fine / 2 };
	const int m = r.coarse;
	r.first = malloc(sizeof(int) * fine), r.second = malloc(sizeof(int) * fine);
	r.first_weight = malloc(sizeof(double) * fine), r.second_weight = malloc(sizeof(double) * fine);
	r.diagonal = calloc(m, sizeof(double)), r.beside = calloc(m, sizeof(double));
	r.factor_diagonal = malloc(sizeof(double) * m), r.factor_lower = malloc(sizeof(double) * m);
	for (int i = 0; i < fine; ++i) {
		const double x  = i / 2.0 - 0.25; /* fine voxel centre, in coarse voxels */
		const int    j0 = (int)floor(x);
		const double w  = x - j0;
		r.first[i]  = j0 < 0 ? 0 : j0 > m - 1 ? m - 1 : j0;
		r.second[i] = j0 + 1 < 0 ? 0 : j0 + 1 > m - 1 ? m - 1 : j0 + 1;
		r.first_weight[i] = 1.0 - w, r.second_weight[i] = w;
		if (r.first[i] == r.second[i])
			r.diagonal[r.first[i]] += 1.0;
		else {
			const int lower = r.first[i] < r.second[i] ? r.first[i] : r.second[i];
			r.diagonal[r.first[i]] += r.first_weight[i] * r.first_weight[i], r.diagonal[r.second[i]] += r.second_weight[i] * r.second_weight[i];
			r.beside[lower] += r.first_weight[i] * r.second_weight[i];
		}
	}
	/* LDL^T of the tridiagonal U^T U */
	r.factor_diagonal[0] = r.diagonal[0];
	for (int j = 1; j < m; ++j) {
		r.factor_lower[j - 1] = r.beside[j - 1] / r.factor_diagonal[j - 1];
		r.factor_diagonal[j]  = r.diagonal[j] - r.factor_lower[j - 1] * r.beside[j - 1];
	}
	r.largest_eigenvalue = largest_eigenvalue(&r);
	return r;
}

static void free_reading(Reading* r) {
	free(r->first), free(r->second), free(r->first_weight), free(r->second_weight), free(r->diagonal), free(r->beside);
	free(r->factor_diagonal), free(r->factor_lower);
}

/* Operator applied to one line, from `in` to `out`. */
typedef void (*LineOperator)(const Reading* r, const double* in, double* out);

/* Applies U^T: fine to coarse. */
static void transpose_reading(const Reading* r, const double* in, double* out) {
	memset(out, 0, sizeof(double) * r->coarse);
	for (int i = 0; i < r->fine; ++i)
		out[r->first[i]] += r->first_weight[i] * in[i], out[r->second[i]] += r->second_weight[i] * in[i];
}

/* Applies U^T U: coarse to coarse. */
static void normal_reading(const Reading* r, const double* in, double* out) {
	const int m = r->coarse;
	for (int j = 0; j < m; ++j)
		out[j] = r->diagonal[j] * in[j] + (j > 0 ? r->beside[j - 1] * in[j - 1] : 0) + (j + 1 < m ? r->beside[j] * in[j + 1] : 0);
}

/* Applies the plain least squares (U^T U)^-1 U^T: fine to coarse. */
static void solve_reading(const Reading* r, const double* in, double* out) {
	const int m = r->coarse;
	transpose_reading(r, in, out);
	for (int j = 1; j < m; ++j)
		out[j] -= r->factor_lower[j - 1] * out[j - 1];
	for (int j = 0; j < m; ++j)
		out[j] /= r->factor_diagonal[j];
	for (int j = m - 2; j >= 0; --j)
		out[j] -= r->factor_lower[j] * out[j + 1];
}

/* Operator applied along one axis of a 3D array of shape `shape` (axis 0 slowest). The result has length out_length
 * on that axis. */
typedef struct AxisJob {
	const Reading* reading;
	LineOperator   apply;
	const double*  in;
	double*        out;
	int            shape[3], axis, out_length;
} AxisJob;

static void axis_line(void* context, int item, int thread) {
	(void)thread;
	const AxisJob* job = context;
	const int      axis = job->axis, in_length = job->shape[axis];
	int            other[2], other_length[2], k = 0;
	for (int a = 0; a < 3; ++a)
		if (a != axis)
			other_length[k] = job->shape[a], other[k++] = a;
	const int p0 = item / other_length[1], p1 = item % other_length[1];
	int       out_shape[3] = { job->shape[0], job->shape[1], job->shape[2] };
	out_shape[axis]        = job->out_length;
	const size_t in_stride[3]  = { (size_t)job->shape[1] * job->shape[2], (size_t)job->shape[2], 1 };
	const size_t out_stride[3] = { (size_t)out_shape[1] * out_shape[2], (size_t)out_shape[2], 1 };
	const size_t in_first      = (size_t)p0 * in_stride[other[0]] + (size_t)p1 * in_stride[other[1]];
	const size_t out_first     = (size_t)p0 * out_stride[other[0]] + (size_t)p1 * out_stride[other[1]];
	double       in[4096], out[4096];
	for (int i = 0; i < in_length; ++i)
		in[i] = job->in[in_first + (size_t)i * in_stride[axis]];
	job->apply(job->reading, in, out);
	for (int i = 0; i < job->out_length; ++i)
		job->out[out_first + (size_t)i * out_stride[axis]] = out[i];
}

/* Applies the operator along axis `axis` of `in`, and updates shape. Returns the malloc'd result. */
static double* along_axis(const Reading* reading, LineOperator apply, const double* in, int shape[3], int axis, int out_length) {
	int out_shape[3] = { shape[0], shape[1], shape[2] };
	out_shape[axis]  = out_length;
	double* out      = malloc(sizeof(double) * (size_t)out_shape[0] * out_shape[1] * out_shape[2]);
	AxisJob job      = { reading, apply, in, out, { shape[0], shape[1], shape[2] }, axis, out_length };
	int     lines    = 1;
	for (int a = 0; a < 3; ++a)
		if (a != axis)
			lines *= shape[a];
	parallel_for(lines, axis_line, &job);
	memcpy(shape, out_shape, sizeof out_shape);
	return out;
}

/* Applies the operator along each axis in turn, each changing that axis's length to out_length. */
static double* along_every_axis(const Reading* reading, LineOperator apply, const double* in, int shape[3], int out_length) {
	double* current = (double*)in;
	for (int axis = 0; axis < 3; ++axis) {
		double* next = along_axis(reading, apply, current, shape, axis, out_length);
		if (current != in)
			free(current);
		current = next;
	}
	return current;
}

/* ---- Coarse grids ---- */

/* Returns the 2 x 2 x 2 mean of a grid, the starting point of the non-negative solve. */
static double* box_mean(const double* grid, int n) {
	const int m   = n / 2;
	double*   out = malloc(sizeof(double) * (size_t)m * m * m);
	for (int x = 0; x < m; ++x)
		for (int y = 0; y < m; ++y)
			for (int z = 0; z < m; ++z) {
				double sum = 0;
				for (int k = 0; k < 8; ++k)
					sum += grid[((size_t)(2 * x + (k >> 2)) * n + 2 * y + ((k >> 1) & 1)) * n + 2 * z + (k & 1)];
				out[((size_t)x * m + y) * m + z] = sum / 8;
			}
	return out;
}

/* Solves the non-negative least squares with 40 steps of projected gradient with momentum (FISTA). */
static double* solve_nonnegative(const Reading* reading, const double* grid, int n) {
	const int    m     = n / 2;
	const size_t count = (size_t)m * m * m;
	double       largest = 0;
	for (size_t i = 0, all = (size_t)n * n * n; i < all; ++i)
		largest = fmax(largest, grid[i]);
	double* x = box_mean(grid, n);
	if (!(largest > 0))
		return x;
	int     shape[3]   = { n, n, n };
	double* transposed = along_every_axis(reading, transpose_reading, grid, shape, m);
	double* y          = malloc(sizeof(double) * count);
	memcpy(y, x, sizeof(double) * count);
	const double step = 1.0 / (reading->largest_eigenvalue * reading->largest_eigenvalue * reading->largest_eigenvalue);
	double       t    = 1.0;
	for (int iteration = 0; iteration < 40; ++iteration) {
		int          coarse_shape[3] = { m, m, m };
		double*      normal          = along_every_axis(reading, normal_reading, y, coarse_shape, m);
		const double t_next          = 0.5 * (1.0 + sqrt(1.0 + 4.0 * t * t));
		const double momentum        = (t - 1.0) / t_next;
		for (size_t i = 0; i < count; ++i) {
			const double next = fmax(y[i] - step * (normal[i] - transposed[i]), 0.0);
			y[i]              = next + momentum * (next - x[i]);
			x[i]              = next;
		}
		t = t_next;
		free(normal);
	}
	free(transposed), free(y);
	return x;
}

/* Solves the plain least squares, clamped to the fine grid's range. */
static double* solve_plain(const Reading* reading, const double* grid, int n) {
	double lowest = INFINITY, highest = -INFINITY;
	for (size_t i = 0, all = (size_t)n * n * n; i < all; ++i)
		lowest = fmin(lowest, grid[i]), highest = fmax(highest, grid[i]);
	int     shape[3] = { n, n, n };
	double* x        = along_every_axis(reading, solve_reading, grid, shape, n / 2);
	for (size_t i = 0, all = (size_t)(n / 2) * (n / 2) * (n / 2); i < all; ++i)
		x[i] = fmin(fmax(x[i], lowest), highest);
	return x;
}

/* Writes the coarse grids' meta.json from the fine grids' one. Coarse voxel 0 is centred half a fine voxel past fine
 * voxel 0. Returns 0 after printing an error. */
static int write_coarse_meta(const char* src, const char* out) {
	char path[1024];
	snprintf(path, sizeof path, "%s/meta.json", src);
	char* meta = read_file(path, NULL);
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
	snprintf(path, sizeof path, "%s/meta.json", out);
	FILE* file = fopen(path, "w");
	if (!file)
		return 0;
	fprintf(file, "{\"origin\": [%.9g, %.9g, %.9g], \"voxel\": %.9g}", origin[0] + voxel / 2, origin[1] + voxel / 2, origin[2] + voxel / 2,
			2 * voxel);
	fclose(file);
	return 1;
}

/* Downsamples one grid of one frame: the plain solution for the temperature, the non-negative one for the others.
 * Returns 0 after printing an error. */
static int coarsen_grid(const char* src, const char* out, int frame, int which, Reading* reading) {
	static const char* const names[3] = { "density", "temperature", "flames" };
	char                     path[1024];
	int                      n = 0;
	snprintf(path, sizeof path, "%s/f%03d_%s.npy", src, frame, names[which]);
	float* fine = load_npy_cube(path, &n);
	if (!fine)
		return 0;
	if (n % 2 || n > 4096) {
		fprintf(stderr, "%s: %d voxels per axis, which isn't even\n", path, n);
		free(fine);
		return 0;
	}
	if (reading->fine != n) {
		free_reading(reading);
		*reading = make_reading(n);
	}
	const size_t count = (size_t)n * n * n;
	double*      grid  = malloc(sizeof(double) * count);
	for (size_t e = 0; e < count; ++e)
		grid[e] = fine[e];
	free(fine);
	double*      coarse = which == 1 ? solve_plain(reading, grid, n) : solve_nonnegative(reading, grid, n);
	const int    m      = n / 2;
	const size_t coarse_count = (size_t)m * m * m;
	float*       values = malloc(sizeof(float) * coarse_count);
	for (size_t e = 0; e < coarse_count; ++e)
		values[e] = (float)coarse[e];
	snprintf(path, sizeof path, "%s/f%03d_%s.npy", out, frame, names[which]);
	const int ok = write_npy_cube_f16(path, values, m);
	free(grid), free(coarse), free(values);
	if (!ok)
		fprintf(stderr, "%s: can't be written\n", path);
	return ok;
}

int volume_grids(const char* src, const char* out, const int* frames, int count) {
	if (!write_coarse_meta(src, out))
		return 0;
	Reading reading;
	memset(&reading, 0, sizeof reading);
	for (int i = 0; i < count; ++i) {
		const double start = now_s();
		for (int which = 0; which < 3; ++which)
			if (!coarsen_grid(src, out, frames[i], which, &reading)) {
				free_reading(&reading);
				return 0;
			}
		printf("GRIDS frame %d (%.1f s)\n", frames[i], now_s() - start);
		fflush(stdout);
	}
	free_reading(&reading);
	return 1;
}
