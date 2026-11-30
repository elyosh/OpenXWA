/*
 * A small reader of OpenVDB files, for EmberGen's exports: it reads grids into dense arrays, without OpenVDB.
 *
 * It reads only what EmberGen 1.2.13 writes: file version 222 or later, grids written one after another, no
 * compression (no zip, no Blosc, no masked inactive values), float or vec3s trees of the standard 5_4_3 layout, in
 * half or full floats, and transforms that only scale and translate. Anything else is refused with an error that says
 * what. Each grid's simulation_time comes from its metadata (EmberGen writes it).
 */
#ifndef VDB_READ_H
#define VDB_READ_H

#include <stddef.h>

typedef struct VdbDense {
	char   name[64];
	int    channels;           /* 1 for a float grid, 3 for vec3s */
	int    lo[3], size[3];     /* the index box read: lo to lo + size - 1 */
	float* values;             /* size[0] x size[1] x size[2] x channels, x slowest, as numpy's [x, y, z] */
	double voxel[3];           /* the voxel's size in world units */
	double translation[3];     /* the world position of index (0, 0, 0) */
	double simulation_time;    /* from the grid's metadata, -1 without it */
	size_t capacity;           /* the floats values holds */
} VdbDense;

/* Reads the grids called names[0..count-1] from the VDB file at path into out[0..count-1], over the index box
 * lo .. lo + size - 1 (voxels outside the grid's tree get its background). With size 0, 0, 0, the box is the grid's
 * original_texture_resolution from lo (EmberGen writes it). Returns 1, or 0 with a message in err.
 * Only the grids asked for are read whole: of the others, only the tree's structure, not the values. */
int vdb_read_dense(const char* path, const char* const* names, int count, const int lo[3], const int size[3], VdbDense* out,
				   char* err, size_t err_size);

/* The same, into the values of an earlier read of out (or zeroed out), allocated again only when too small. */
int vdb_read_dense_reuse(const char* path, const char* const* names, int count, const int lo[3], const int size[3],
						 VdbDense* out, char* err, size_t err_size);

void vdb_dense_free(VdbDense* d);

#endif
