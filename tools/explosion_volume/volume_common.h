/*
 * Helpers shared by the explosion volume tools (volume_fit, volume_bake): .npy and .npz files, threads, a Gaussian blur
 * of a cube, small parsing.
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

/* scipy.ndimage.gaussian_filter of an n^3 cube (mode "reflect", truncate 4); a malloc'd result. */
float* gaussian_cube(const float* src, int n, double sigma);

int    cmp_double(const void* a, const void* b);
/* Sorts v. */
double median(double* v, size_t n);
/* "a,b,c" into up to max numbers; returns the count, -1 on garbage. */
int parse_list(const char* s, double* out, int max);
/* A number after "key": in a small JSON text (the index-th of a list), or NAN. */
double json_number_at(const char* json, const char* key, int index);

#endif
