/*
 * The explosion's fitted model (volume_fit's tables), shared by volume_fit and volume_bake.
 *
 * Per frame, the fit's tables give: k, the extinction per unit of density and metre; the albedo over temperature and
 * density; the fire, two tables over temperature and flames (light per metre, and per unit of extinction) and the
 * glow's weights; the smoke's lighting, a mix of NS shadow strengths and NG Henyey-Greenstein phases, and a tint per
 * colour channel, each channel with its own extinction factor (the axes' alphas). axes.json, beside the tables, says
 * how they're read (VolumeAxes).
 *
 * The six-way march (volume_bake sixway) draws one frame seen from above (+Z), orthographic: per pixel
 * the fire, the smoke's light from each of the six axes, the alpha, and where the smoke starts and ends along the
 * view. Its steps, sample offsets and weights are volume_fit's drawing pass's.
 */
#ifndef VOLUME_MODEL_H
#define VOLUME_MODEL_H

#include <stdint.h>

#define NT 16           /* the tables' temperature entries */
#define NF 8            /* flames entries */
#define ND 8            /* density entries */
#define NS 6            /* shadow strengths */
#define NG 4            /* phase functions */
#define NGLOW 3         /* glow blurs */
#define N_ALB (NT * ND) /* 128 */
#define N_FIRE (2 * NT * NF + NGLOW)
#define N_MIX (NG * NS) /* 24 */

extern const double SHADOW[NS];
extern const double HG_G[NG];

/* How the tables are read (axes.json). */
typedef struct VolumeAxes {
	double temp_offset, temp_top, flame_top, density_top;
	int    density_asset; /* the albedo's density axis over the asset's densest voxel (1) or the frame's (0) */
	int    glow_albedo;   /* the glow multiplied by the albedo */
	double glow_m[NGLOW]; /* the glow's blurs, in metres */
	double alphas[3];     /* the light's extinction factor per channel */
} VolumeAxes;

#define VOLUME_AXES_DEFAULT { 200.0, 0.0, 0.0, 0.0, 1, 0, { 0, 0, 0 }, { 0.9, 1.12, 1.25 } }

/* One frame's tables. */
typedef struct VolumeTables {
	double k;
	double alb[N_ALB], fire[N_FIRE * 3], mix[N_MIX], tints[3];
} VolumeTables;

/* Reads DIR/axes.json into ax (keeping ax's values for the keys it doesn't have). Returns 0 without the file. */
int vm_read_axes(const char* dir, VolumeAxes* ax);
/* Reads frame f's tables (DIR/tables_fFFF.npz and tables3_fFFF.npz); the channels' extinction factors go to ax. */
int vm_read_tables(const char* dir, int f, VolumeTables* t, VolumeAxes* ax);

double vm_hg(double g, double c);
double vm_temp_coord(const VolumeAxes* ax, double t);
double vm_flame_coord(const VolumeAxes* ax, double f);
double vm_dens_coord(double d);
/* The 4 cells around (u, v) of a nu x nv table stored row by row, and their weights. */
void vm_bilinear_cells(double u, double v, int nu, int nv, int cell[4], double w[4]);

/* A frame's grids, n^3, numpy's [x, y, z]; index 0 at origin; glow: the flames blurred over the axes' glow_m. */
typedef struct VolumeGrids {
	int    n;
	double origin[3], voxel, dmax;
	float *d, *t, *f, *glow[NGLOW];
} VolumeGrids;

/* The glow's blurs from the flames. */
void vm_grids_glow(VolumeGrids* g, const VolumeAxes* ax);
void vm_grids_free(VolumeGrids* g);

/* The optical depth toward a light along the grid's lines through each voxel, in steps of (sx, sy, sz) voxels, half
 * of the voxel's own included. Exact along the axes, and the diagonals; between them, one voxel every few. */
void vm_tau_lattice(const VolumeGrids* g, double k, int sx, int sy, int sz, float* out);
/* The fitted mix of phases for a light at cos = cosv between its travel and the direction toward the camera. */
void vm_per_shadow(const VolumeTables* t, double cosv, double out[NS]);
/* A point light's optical depth grid: from the centre of each 2 x 2 x 2 voxels toward pos, (n / 2)^3. */
void vm_point_tau(const VolumeGrids* g, double k, const double pos[3], float* out);

/* The view: pix x pix pixels over 2 half_width metres, centred on the grids' world origin, seen from +Z. */
typedef struct SixwayView {
	int      pix;
	double   half_width, step, reach; /* reach: where rays start and end, from the centre, in metres */
	int      rays, offsets;           /* rays per pixel, averaged; the game's sample offsets */
	uint32_t seed;
} SixwayView;

/* A light along a direction (toward the light), for vm_sixway_march's references. */
typedef struct SixwayLight {
	const float* tau;
	double       per_shadow[NS];
} SixwayLight;

typedef struct SixwayPoint {
	double       pos[3], intensity, r_min;
	const float* tau; /* vm_point_tau's */
} SixwayPoint;

/* The maps' channels: 0-2 the fire, 3-20 the light from +X, -X, +Y, -Y, +Z, -Z (RGB each; +X the image's right,
 * +Y its top, +Z the viewer's side), 21 the albedo along the ray, 22 alpha, 23-24 where the smoke starts and ends
 * (z toward the viewer, metres, from the optical depth's mean and spread over the part that isn't opaque). */
#define SIXWAY_MAP_CH 25

/* Marches the view. mode 0: the maps (lights: the six axes, in the maps' order), out pix^2 x SIXWAY_MAP_CH; mode 1:
 * only the light from each of `lights` (RGB), out pix^2 x 3 nlights; mode 2: per point light, the light shadowed
 * with the phase (RGB) and the game's volumes' point light model (the albedo times the fitted light, RGB), out
 * pix^2 x 6 npoints. */
void vm_sixway_march(const VolumeGrids* g, const VolumeAxes* ax, const VolumeTables* t, const SixwayView* view, int mode,
					 const SixwayLight* lights, int nlights, const SixwayPoint* points, int npoints, float* out);

/* Mode 0 with the six axes' optical depths computed here (6 grids of n^3 floats while it runs). */
void vm_sixway_maps(const VolumeGrids* g, const VolumeAxes* ax, const VolumeTables* t, const SixwayView* view, float* out);

#endif
