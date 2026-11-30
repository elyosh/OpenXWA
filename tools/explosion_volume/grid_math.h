/*
 * Grid maths for the explosion volume tools: trilinear sampling, a Gaussian blur of a cube, hashed random numbers, a
 * median, and the 18 view directions of EmberGen's exports with their solid angles.
 *
 * Grids are cubes of n^3 floats in numpy order: x slowest, z fastest.
 */
#ifndef GRID_MATH_H
#define GRID_MATH_H

#include <stddef.h>
#include <stdint.h>

/* Trilinear sample of an n^3 grid: index of the first of the 8 voxels, and their weights. Samples outside the grid
 * read 0, like scipy's map_coordinates with order 1 and mode "constant". */
typedef struct Trilinear {
	size_t base;
	float  weight[8];
	int    inside;
} Trilinear;

/* Sets up a sample at (x, y, z), in voxels. */
static inline void trilinear_at(Trilinear* t, int n, double x, double y, double z) {
	if (x < 0 || y < 0 || z < 0 || x > n - 1 || y > n - 1 || z > n - 1) {
		t->inside = 0;
		return;
	}
	int ix = (int)x, iy = (int)y, iz = (int)z;
	ix = ix > n - 2 ? n - 2 : ix;
	iy = iy > n - 2 ? n - 2 : iy;
	iz = iz > n - 2 ? n - 2 : iz;
	const float fx = (float)(x - ix), fy = (float)(y - iy), fz = (float)(z - iz);
	t->base      = ((size_t)ix * n + iy) * n + iz;
	t->weight[0] = (1 - fx) * (1 - fy) * (1 - fz), t->weight[1] = (1 - fx) * (1 - fy) * fz;
	t->weight[2] = (1 - fx) * fy * (1 - fz), t->weight[3] = (1 - fx) * fy * fz;
	t->weight[4] = fx * (1 - fy) * (1 - fz), t->weight[5] = fx * (1 - fy) * fz;
	t->weight[6] = fx * fy * (1 - fz), t->weight[7] = fx * fy * fz;
	t->inside    = 1;
}

/* Returns the grid's value at the sample. */
static inline float trilinear_read(const Trilinear* t, const float* grid, int n) {
	if (!t->inside)
		return 0.0f;
	const size_t nn = (size_t)n * n, b = t->base;
	return t->weight[0] * grid[b] + t->weight[1] * grid[b + 1] + t->weight[2] * grid[b + n] + t->weight[3] * grid[b + n + 1] +
		   t->weight[4] * grid[b + nn] + t->weight[5] * grid[b + nn + 1] + t->weight[6] * grid[b + nn + n] +
		   t->weight[7] * grid[b + nn + n + 1];
}

/* Returns a malloc'd Gaussian blur of an n^3 cube, sigma in voxels, like scipy.ndimage.gaussian_filter with mode
 * "reflect" and truncate 4. */
float* gaussian_cube(const float* grid, int n, double sigma);

/* Hashes three integers into three numbers in [0, 1). */
void hash3(uint32_t a, uint32_t b, uint32_t c, double out[3]);

/* Returns the median of n values, sorting them. Returns NAN for n = 0. */
double median(double* values, size_t n);

/* Computes the 18 view directions of volume_fit's exports: the distinct directions of a 5 x 5 octahedral grid, in grid
 * order. Each points toward the camera and comes with the picture's right and up vectors. Returns 0 if the grid
 * doesn't give 18 directions. */
#define OCTAHEDRAL_VIEWS 18
int octahedral_views(double direction[OCTAHEDRAL_VIEWS][3], double right[OCTAHEDRAL_VIEWS][3], double up[OCTAHEDRAL_VIEWS][3]);

/* Computes each direction's solid angle as a fraction of the sphere: the fraction of evenly spread directions that
 * are closer to it than to any other. The weights add up to 1. */
void direction_weights(const double (*direction)[3], int count, double* weight);

#endif
