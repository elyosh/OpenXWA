/*
 * numpy's file formats, as the explosion volume tools use them: grids as float16 cubes in .npy files (as
 * export_grids.py writes them), and volume_fit's tables as .npz archives of float64 arrays (numpy's np.savez, stored
 * without compression).
 */
#ifndef NUMPY_FILES_H
#define NUMPY_FILES_H

#include <stdint.h>

float    half_to_float(uint16_t half);
uint16_t float_to_half(float value);

/* A float16 .npy cube of shape (n, n, n), as floats, malloc'd. Returns NULL with a message on stderr if the file
 * can't be read or isn't such a cube. */
float* load_npy_cube(const char* path, int* n);

/* Writes a cube of n^3 floats as a float16 .npy file. Returns 0 if it can't be written. */
int write_npy_cube_f16(const char* path, const float* values, int n);

/* A float32 .npy file of any shape. Returns 0 if it can't be written. */
int write_npy_f32(const char* path, const float* values, int dimensions, const int* shape);

/* One array of an .npz archive: up to 2 dimensions (0 for a single number). */
typedef struct NpyArray {
	const char*   name; /* without ".npy" */
	const double* values;
	int           dimensions, shape[2];
} NpyArray;

/* Writes the arrays as an .npz archive of float64 arrays. Returns 0 if it can't be written. */
int write_npz(const char* path, const NpyArray* arrays, int count);

/* Reads the array `name` of an .npz archive stored without compression, float64 or float32, into up to `max` doubles.
 * Returns how many it read, or -1 without the file or the array. */
int read_npz_array(const char* path, const char* name, double* out, int max);

#endif
