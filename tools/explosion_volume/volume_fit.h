/*
 * volume_fit: an explosion volume's tables (volume_tables.h), fitted to EmberGen's pictures of 18 views over all the
 * frames together. Shared by its files:
 *   - volume_fit.c: the command, the asset's axes, the order of the work, and the files it writes;
 *   - volume_fit_march.c: a frame's grids and views, and the equations, built by marching rays through the grids;
 *   - volume_fit_solve.c: the non-negative least squares over a chain of frames.
 */
#ifndef VOLUME_FIT_H
#define VOLUME_FIT_H

#include <stdint.h>

#include "grid_math.h"
#include "volume_tables.h"

#define VIEWS OCTAHEDRAL_VIEWS
#define MAX_FRAMES 512

/* A view's pixel: EmberGen's Emissive + Scattering (RGB), the Albedo pass, the alpha, and the light (Render All minus
 * Emissive + Scattering, RGB). */
enum { VIEW_FIRE = 0, VIEW_ALBEDO = 3, VIEW_ALPHA = 4, VIEW_LIGHT = 5, VIEW_CHANNELS = 8 };

/* The light's extinction factors a channel can have. */
#define EXTINCTION_FACTORS 5
extern const double EXTINCTION_FACTOR[EXTINCTION_FACTORS];

/* The fit's settings, and what it took from the export and the asset. */
typedef struct FitSettings {
	int       pixels;                 /* the views' size it compares at (--resolution) */
	double    step;                   /* the march's step, in metres */
	double    smooth_fire, smooth_albedo, ridge, joint;
	double    view_half;              /* half the views' width, in metres */
	double    ray_reach;              /* how far from the views' centre the rays start and end, in metres */
	TableAxes axes;
	int       factor_index[4];        /* the extinction factor 1 (the light mix's), then each channel's */
	double    direction[VIEWS][3], right[VIEWS][3], up[VIEWS][3];
	char      vdb_prefix[256];        /* with VDB grids: their files' names before the frame's number */
} FitSettings;

/* A frame's grids, n^3, index 0 at origin; the optical depth toward +X and the glow's blurs once the light is needed. */
typedef struct FitGrids {
	int    n;
	double origin[3], voxel, densest;
	float *density, *temperature, *flames, *depth_x, *glow[GLOW_BLURS];
} FitGrids;

/* One frame: its views, its equations and its tables. */
typedef struct FitFrame {
	int    number, has_explosion;
	double k;              /* the extinction per unit of density and metre */
	float  fire_threshold; /* a pixel counts if its alpha is over 0.01 or its fire over this */
	long   pixels;         /* the pixels counted */
	float* views[VIEWS];   /* pixels^2 x VIEW_CHANNELS each */
	/* each table's normal equations: A^T A, A^T y, y^T y, and the typical size of A's columns. The fire's channels
	 * share the matrix; the light's mix is fitted on the luminance at extinction factor 1, its tints per channel at
	 * the channel's own factor. */
	double albedo_matrix[ALBEDO_ENTRIES * ALBEDO_ENTRIES], albedo_target[ALBEDO_ENTRIES], albedo_energy, albedo_scale;
	double fire_matrix[FIRE_ENTRIES * FIRE_ENTRIES], fire_target[3][FIRE_ENTRIES], fire_energy[3], fire_scale;
	double mix_matrix[LIGHT_MIX_ENTRIES * LIGHT_MIX_ENTRIES], mix_target[LIGHT_MIX_ENTRIES], mix_energy, mix_scale;
	double tint_matrix[3][LIGHT_MIX_ENTRIES * LIGHT_MIX_ENTRIES], tint_target[3][LIGHT_MIX_ENTRIES], tint_energy[3];
	/* the tables */
	double albedo[ALBEDO_ENTRIES], fire[FIRE_ENTRIES * 3], mix[LIGHT_MIX_ENTRIES], tints[3];
} FitFrame;

/* ---- volume_fit_march.c ---- */

/* Reads a frame's density, temperature and flames: from GRIDS_DIR's VDBs (settings->vdb_prefix set) or from
 * export_grids.py's .npy files. Returns 0 with a message on stderr. */
int load_grids(const FitSettings* settings, const char* dir, int frame, FitGrids* grids);
void free_grids(FitGrids* grids);

/* The optical depth toward +X (the grids' first axis), half of each voxel's own included, and the glow's blurs. */
void light_grids(const FitSettings* settings, FitGrids* grids, double k);

/* Reads a frame's 18 views, averaged down to settings->pixels. Returns 0 with a message on stderr. */
int load_views(const FitSettings* settings, FitFrame* frame, const char* export_dir, const char* prefix);

/* The per-thread sums of the march's passes. */
typedef struct FitSums FitSums;
FitSums* fit_sums_create(void);
void     fit_sums_free(FitSums* sums);

/* k, from the pixels whose alpha is between 0.05 and 0.95: the median of -log(1 - alpha) over the density along the
 * ray. NAN without such pixels. */
double measure_extinction(const FitSettings* settings, const FitGrids* grids, const FitFrame* frame, FitSums* sums);

/* The albedo's equations, added to the frame's. */
void albedo_equations(const FitSettings* settings, const FitGrids* grids, FitFrame* frame, FitSums* sums);

/* The fire's and the light's equations, with the frame's albedo, added to the frame's. light_grids first. */
void fire_and_light_equations(const FitSettings* settings, const FitGrids* grids, FitFrame* frame, FitSums* sums);

/* ---- volume_fit_solve.c ---- */

/* The smoothness between neighbouring entries of `tables` tables of nu x nv entries side by side, as R^T R: n x n. */
void smoothness_matrix(double* out, int n, int nu, int nv, int tables);

/* The typical size of a matrix's columns: the median of the norms that aren't 0. */
double column_size(const double* matrix, int n);

/* The relative error sqrt(|A x - y|^2 / |y|^2) from the normal equations. */
double fit_error(const double* matrix, const double* target, double energy, const double* x, int n);

/* min sum over the blocks of 1/2 x_i^T H_i x_i - g_i^T x_i + 1/2 coupling_i |x_i - x_i+1|^2, x >= 0. Returns 0 with a
 * message on stderr. */
int joint_nonnegative(int blocks, int n, double* const* matrices, double* const* targets, const double* coupling, double** out);

/* Solves one table over the frames with an explosion: per frame its normal equations (matrices, targets) and the
 * typical size of its columns (scales); `smoothness` (or NULL) times (smooth scale)^2, a ridge of (ridge scale)^2, and a
 * cost between neighbours of (joint sqrt(scale_i scale_i+1))^2. Returns 0 with a message on stderr. */
int solve_table(int frames, int n, double* const* matrices, double* const* targets, const double* scales, const double* smoothness,
				double smooth, double ridge, double joint, double** out);

#endif
