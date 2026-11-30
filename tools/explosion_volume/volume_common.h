/*
 * Helpers shared by the explosion volume tools (volume_fit, volume_bake): .npy and .npz files, threads, a Gaussian blur
 * of a cube, small parsing, the views' directions and trilinear sampling.
 */
#ifndef VOLUME_COMMON_H
#define VOLUME_COMMON_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define MAX_THREADS 64

/* The threads parallel_for uses (1 to MAX_THREADS); the tools set it from --threads. */
extern int g_threads;

double now_s(void);
float  half_to_float(uint16_t h);
uint16_t float_to_half(float f);

/* A whole file, 0-terminated; malloc'd. */
char* read_file(const char* path, size_t* size);

/* A float16 .npy of shape (n, n, n), as floats (malloc'd); NULL with a message otherwise. */
float* load_npy_cube(const char* path, int* n_out);
/* A float32 .npy of any shape. */
int write_npy_f32(const char* path, const float* data, int ndim, const int* shape);
/* A cube as a float16 .npy (n, n, n), as export_grids.py writes them. */
int write_npy_cube_f16(const char* path, const float* data, int n);

typedef struct NpyArray {
	const char*   name;  /* without .npy */
	const double* data;
	int           ndim, shape[2];
} NpyArray;

/* A .npz of float64 arrays, as numpy's np.savez (stored). */
int write_npz(const char* path, const NpyArray* arrays, int count);
/* One array of a stored .npz, as doubles (float64 or float32), up to `max` values; returns the count, -1 if missing. */
int read_npz_array(const char* path, const char* name, double* out, int max);

typedef void (*ItemFunc)(void* ctx, int item, int thread);
/* func(ctx, item, thread) for every item in [0, count), on g_threads threads. */
void parallel_for(int count, ItemFunc func, void* ctx);
/* The same on at most `threads` threads: for items that each hold much memory, such as whole files. */
void parallel_for_threads(int count, int threads, ItemFunc func, void* ctx);

/* scipy.ndimage.gaussian_filter of an n^3 cube (mode "reflect", truncate 4); a malloc'd result. */
float* gaussian_cube(const float* src, int n, double sigma);

int    cmp_double(const void* a, const void* b);
/* Sorts v. */
double median(double* v, size_t n);
/* "a,b,c" into up to max numbers; returns the count, -1 on garbage. */
int parse_list(const char* s, double* out, int max);
/* A number after "key": in a small JSON text (the index-th of a list), or NAN. */
double json_number_at(const char* json, const char* key, int index);

/* Three numbers in [0, 1) from three integers. */
void hash3(uint32_t a, uint32_t b, uint32_t c, double out[3]);

/* The views of EmberGen's exports and of the impostors: the 18 distinct directions of a 5 x 5 octahedral grid, in
 * grid order (impostor_geom.Grid(5)), toward the camera, each with its image's right and up. Returns 0 if the grid
 * doesn't give 18. */
#define OCTAHEDRAL_VIEWS 18
int octahedral_views(double dir[OCTAHEDRAL_VIEWS][3], double right[OCTAHEDRAL_VIEWS][3], double up[OCTAHEDRAL_VIEWS][3]);
/* Each direction's solid angle, as a share of the sphere: the share of evenly spread directions that are closer to
 * it than to any other. The weights add up to 1. */
void direction_weights(const double (*dir)[3], int count, double* weight);

/* The trilinear weights of a point in voxel coordinates of an n^3 grid, 0 outside it (scipy's map_coordinates,
 * order 1, constant 0). */
typedef struct Tri {
	size_t base;
	float  w[8];
	int    valid;
} Tri;

static inline void tri_at(Tri* t, int n, double x, double y, double z) {
	if (x < 0 || y < 0 || z < 0 || x > n - 1 || y > n - 1 || z > n - 1) {
		t->valid = 0;
		return;
	}
	int ix = (int)x, iy = (int)y, iz = (int)z;
	ix = ix > n - 2 ? n - 2 : ix;
	iy = iy > n - 2 ? n - 2 : iy;
	iz = iz > n - 2 ? n - 2 : iz;
	const float fx = (float)(x - ix), fy = (float)(y - iy), fz = (float)(z - iz);
	t->base = ((size_t)ix * n + iy) * n + iz;
	t->w[0] = (1 - fx) * (1 - fy) * (1 - fz), t->w[1] = (1 - fx) * (1 - fy) * fz;
	t->w[2] = (1 - fx) * fy * (1 - fz), t->w[3] = (1 - fx) * fy * fz;
	t->w[4] = fx * (1 - fy) * (1 - fz), t->w[5] = fx * (1 - fy) * fz;
	t->w[6] = fx * fy * (1 - fz), t->w[7] = fx * fy * fz;
	t->valid = 1;
}

static inline float tri_sample(const Tri* t, const float* a, int n) {
	if (!t->valid)
		return 0.0f;
	const size_t nn = (size_t)n * n, b = t->base;
	return t->w[0] * a[b] + t->w[1] * a[b + 1] + t->w[2] * a[b + n] + t->w[3] * a[b + n + 1] + t->w[4] * a[b + nn] +
		   t->w[5] * a[b + nn + 1] + t->w[6] * a[b + nn + n] + t->w[7] * a[b + nn + n + 1];
}

#endif
