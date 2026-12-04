/*
 * numpy file formats used by the explosion volume tools: grids as float16 cubes in .npy files, and volume_fit's
 * tables as .npz archives of float64 arrays (np.savez, without compression).
 */
#ifndef NUMPY_FILES_H
#define NUMPY_FILES_H

#include <stdint.h>

float    half_to_float(uint16_t half);
uint16_t float_to_half(float value);

/* Reads a float16 .npy cube of shape (n, n, n) into a malloc'd float array. Prints an error and returns NULL if the
 * file can't be read or isn't such a cube. */
float* load_npy_cube(const char* path, int* n);

/* Writes n^3 floats as a float16 .npy cube. Returns 0 on failure. */
int write_npy_cube_f16(const char* path, const float* values, int n);

/* Array stored in an .npz archive, with up to 2 dimensions (0 for a scalar). */
typedef struct NpyArray {
	const char*   name; /* without ".npy" */
	const double* values;
	int           dimensions, shape[2];
} NpyArray;

/* Writes the arrays as an .npz archive of float64 arrays. Returns 0 on failure. */
int write_npz(const char* path, const NpyArray* arrays, int count);

/* Reads array `name`, float64 or float32, from an uncompressed .npz archive into up to `max` doubles. Returns the
 * number read, or -1 if the file or the array is missing. */
int read_npz_array(const char* path, const char* name, double* out, int max);

#endif
