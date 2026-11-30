/*
 * Internal header of volume_fit, which fits an explosion volume's tables (volume_tables.h) to EmberGen renders of 18
 * views, over all frames together.
 *   - volume_fit.c: command line, asset axes, the fit's steps, and output files;
 *   - volume_fit_march.c: loads a frame's grids and views, and builds the equations by marching rays through the grids;
 *   - volume_fit_solve.c: non-negative least squares over a chain of frames.
 */
#ifndef VOLUME_FIT_H
#define VOLUME_FIT_H

#include <stdint.h>

#include "grid_math.h"
#include "volume_tables.h"

#define VIEWS OCTAHEDRAL_VIEWS
#define MAX_FRAMES 512

/* Channels stored per view pixel: Emissive + Scattering (RGB), the Albedo pass, the alpha, and the light (Render All
 * minus Emissive + Scattering, RGB). */
enum { VIEW_FIRE = 0, VIEW_ALBEDO = 3, VIEW_ALPHA = 4, VIEW_LIGHT = 5, VIEW_CHANNELS = 8 };

/* Candidate extinction factors of the light, per channel. */
#define EXTINCTION_FACTORS 5
extern const double EXTINCTION_FACTOR[EXTINCTION_FACTORS];

/* Fit settings, plus what was measured from the export and the asset. */
typedef struct FitSettings {
	int       pixels;                 /* view size used for the fit, in pixels (--resolution) */
	double    step;                   /* ray march step, in metres */
	double    smooth_fire, smooth_albedo, ridge, joint;
	double    view_half;              /* half the view width, in metres */
	double    ray_reach;              /* distance from the view centre where rays start and end, in metres */
	TableAxes axes;
	int       factor_index[4];        /* extinction factor 1 (for the light mix), then each channel's */
	double    direction[VIEWS][3], right[VIEWS][3], up[VIEWS][3];
	char      vdb_prefix[256];        /* VDB grids only: file name prefix before the frame number */
} FitSettings;

/* Grids of one frame, n^3 with index 0 at origin. The optical depth toward +X and the glow blurs are filled in when
 * the light is needed. */
typedef struct FitGrids {
	int    n;
	double origin[3], voxel, densest;
	float *density, *temperature, *flames, *depth_x, *glow[GLOW_BLURS];
} FitGrids;

/* Views, equations and tables of one frame. */
typedef struct FitFrame {
	int    number, has_explosion;
	double k;              /* extinction per unit of density and metre */
	float  fire_threshold; /* pixels are fitted if their alpha is over 0.01 or their fire over this */
	long   pixels;         /* number of fitted pixels */
	float* views[VIEWS];   /* pixels^2 x VIEW_CHANNELS each */
	/* normal equations of each table: A^T A, A^T y, y^T y, and the typical size of A's columns. The fire channels
	 * share one matrix. The light mix is fitted on the luminance at extinction factor 1, and the tints per channel at
	 * the channel's own factor. */
	double albedo_matrix[ALBEDO_ENTRIES * ALBEDO_ENTRIES], albedo_target[ALBEDO_ENTRIES], albedo_energy, albedo_scale;
	double fire_matrix[FIRE_ENTRIES * FIRE_ENTRIES], fire_target[3][FIRE_ENTRIES], fire_energy[3], fire_scale;
	double mix_matrix[LIGHT_MIX_ENTRIES * LIGHT_MIX_ENTRIES], mix_target[LIGHT_MIX_ENTRIES], mix_energy, mix_scale;
	double tint_matrix[3][LIGHT_MIX_ENTRIES * LIGHT_MIX_ENTRIES], tint_target[3][LIGHT_MIX_ENTRIES], tint_energy[3];
	/* fitted tables */
	double albedo[ALBEDO_ENTRIES], fire[FIRE_ENTRIES * 3], mix[LIGHT_MIX_ENTRIES], tints[3];
} FitFrame;

/* ---- volume_fit_march.c ---- */

/* Loads a frame's density, temperature and flames, from VDB files if settings->vdb_prefix is set, or else from .npy
 * grids. Returns 0 after printing an error. */
int load_grids(const FitSettings* settings, const char* dir, int frame, FitGrids* grids);
void free_grids(FitGrids* grids);

/* Computes the optical depth toward +X (the grids' first axis), including half of each voxel's own, and the glow
 * blurs. */
void light_grids(const FitSettings* settings, FitGrids* grids, double k);

/* Loads a frame's 18 views, box-filtered down to settings->pixels. Returns 0 after printing an error. */
int load_views(const FitSettings* settings, FitFrame* frame, const char* export_dir, const char* prefix);

/* Per-thread sums of the march passes. */
typedef struct FitSums FitSums;
FitSums* fit_sums_create(void);
void     fit_sums_free(FitSums* sums);

/* Estimates k as the median of -log(1 - alpha) divided by the density integrated along the ray, over pixels with
 * alpha between 0.05 and 0.95. Returns NAN if there are none. */
double measure_extinction(const FitSettings* settings, const FitGrids* grids, const FitFrame* frame, FitSums* sums);

/* Adds the albedo equations to the frame's. */
void albedo_equations(const FitSettings* settings, const FitGrids* grids, FitFrame* frame, FitSums* sums);

/* Adds the fire and light equations to the frame's, using its fitted albedo. Call light_grids first. */
void fire_and_light_equations(const FitSettings* settings, const FitGrids* grids, FitFrame* frame, FitSums* sums);

/* ---- volume_fit_solve.c ---- */

/* Builds R^T R (n x n), the smoothness penalty between neighbouring entries of `tables` tables of nu x nv entries
 * stored one after another. */
void smoothness_matrix(double* out, int n, int nu, int nv, int tables);

/* Returns the median of the non-zero column norms of a matrix. */
double column_size(const double* matrix, int n);

/* Returns the relative error sqrt(|A x - y|^2 / |y|^2), computed from the normal equations. */
double fit_error(const double* matrix, const double* target, double energy, const double* x, int n);

/* Minimises the sum over blocks of 1/2 x_i^T H_i x_i - g_i^T x_i + 1/2 coupling_i |x_i - x_i+1|^2, with x >= 0.
 * Returns 0 after printing an error. */
int joint_nonnegative(int blocks, int n, double* const* matrices, double* const* targets, const double* coupling, double** out);

/* Solves one table over the frames that have an explosion. Each frame gives its normal equations (matrices, targets)
 * and typical column size (scales). The regularisation is `smoothness` (or NULL) weighted by (smooth scale)^2, a ridge
 * of (ridge scale)^2, and a coupling between neighbouring frames of (joint sqrt(scale_i scale_i+1))^2. Returns 0 after
 * printing an error. */
int solve_table(int frames, int n, double* const* matrices, double* const* targets, const double* scales, const double* smoothness,
				double smooth, double ridge, double joint, double** out);

#endif
