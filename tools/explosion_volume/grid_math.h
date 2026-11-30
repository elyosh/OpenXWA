/*
 * Maths on the explosion's grids for the volume tools: trilinear reading, a Gaussian blur of a cube, random numbers
 * from a hash, a median, and the 18 views of EmberGen's exports with the share of the sphere each covers.
 *
 * The grids are cubes of n^3 floats in numpy's order: x slowest, z fastest.
 */
#ifndef GRID_MATH_H
#define GRID_MATH_H

#include <stddef.h>
#include <stdint.h>

/* A point's trilinear reading of an n^3 grid: the first of its 8 voxels and their weights. Outside the grid the
 * reading is 0 (scipy's map_coordinates, order 1, constant 0). */
typedef struct Trilinear {
	size_t base;
	float  weight[8];
	int    inside;
} Trilinear;

/* The reading at (x, y, z), in voxels. */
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

/* The grid's value at the reading. */
static inline float trilinear_read(const Trilinear* t, const float* grid, int n) {
	if (!t->inside)
		return 0.0f;
	const size_t nn = (size_t)n * n, b = t->base;
	return t->weight[0] * grid[b] + t->weight[1] * grid[b + 1] + t->weight[2] * grid[b + n] + t->weight[3] * grid[b + n + 1] +
		   t->weight[4] * grid[b + nn] + t->weight[5] * grid[b + nn + 1] + t->weight[6] * grid[b + nn + n] +
		   t->weight[7] * grid[b + nn + n + 1];
}

/* scipy.ndimage.gaussian_filter of an n^3 cube (mode "reflect", truncate 4), sigma in voxels; malloc'd. */
float* gaussian_cube(const float* grid, int n, double sigma);

/* Three numbers in [0, 1) from three integers. */
void hash3(uint32_t a, uint32_t b, uint32_t c, double out[3]);

/* The median of n values, which it sorts; NAN for none. */
double median(double* values, size_t n);

/* The views of EmberGen's exports for volume_fit: the 18 distinct directions of a 5 x 5 octahedral grid, in the grid's
 * order (the study's impostor_geom.Grid(5)), each toward the camera, with its picture's right and up. Returns 0 if the
 * grid doesn't give 18. */
#define OCTAHEDRAL_VIEWS 18
int octahedral_views(double direction[OCTAHEDRAL_VIEWS][3], double right[OCTAHEDRAL_VIEWS][3], double up[OCTAHEDRAL_VIEWS][3]);

/* Each direction's share of the sphere: the share of evenly spread directions closer to it than to any other. The
 * shares add up to 1. */
void direction_weights(const double (*direction)[3], int count, double* weight);

#endif
