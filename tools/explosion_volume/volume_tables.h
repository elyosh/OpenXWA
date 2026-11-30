/*
 * An explosion volume's fitted tables: what volume_fit writes for each frame, and volume_bake pack packs for the game.
 *
 * Per frame:
 *   - k, the extinction per unit of density and metre;
 *   - the albedo, a table over temperature and density;
 *   - the fire: two tables over temperature and flames (the light per metre, and per unit of extinction), and the
 *     weights of the glow, the flames blurred over GLOW_BLURS distances;
 *   - the smoke's lighting: a mix of SHADOW_STRENGTHS shadow strengths and PHASE_FUNCTIONS Henyey-Greenstein phase
 *     functions, and a tint per colour channel, each channel with its own extinction factor.
 * axes.json, beside the tables, says how they're read (TableAxes).
 */
#ifndef VOLUME_TABLES_H
#define VOLUME_TABLES_H

#define TABLE_TEMPERATURES 16
#define TABLE_FLAMES 8
#define TABLE_DENSITIES 8
#define SHADOW_STRENGTHS 6
#define PHASE_FUNCTIONS 4
#define GLOW_BLURS 3
#define ALBEDO_ENTRIES (TABLE_TEMPERATURES * TABLE_DENSITIES)
#define FIRE_ENTRIES (2 * TABLE_TEMPERATURES * TABLE_FLAMES + GLOW_BLURS)
#define LIGHT_MIX_ENTRIES (PHASE_FUNCTIONS * SHADOW_STRENGTHS)

/* The shadow strengths: each is twice the one before. */
extern const double SHADOW_STRENGTH[SHADOW_STRENGTHS];
/* The phase functions' asymmetry. */
extern const double PHASE_ASYMMETRY[PHASE_FUNCTIONS];

/* How the tables are read (axes.json). */
typedef struct TableAxes {
	double temperature_offset, temperature_top, flames_top, density_top;
	int    density_over_asset; /* the albedo's density axis over the asset's densest voxel (1) or the frame's (0) */
	int    glow_albedo;        /* the glow multiplied by the albedo (volume_bake pack refuses it) */
	double glow_m[GLOW_BLURS]; /* the glow's blurs, in metres */
	double alphas[3];          /* the light's extinction factor per channel */
} TableAxes;

#define TABLE_AXES_DEFAULT { 200.0, 0.0, 0.0, 0.0, 1, 0, { 0, 0, 0 }, { 0.9, 1.12, 1.25 } }

/* Reads DIR/axes.json into axes, keeping axes' values for the keys it doesn't have. Returns 0 without the file. */
int read_table_axes(const char* dir, TableAxes* axes);

/* The Henyey-Greenstein phase function of asymmetry g at the cosine c. */
double henyey_greenstein(double g, double c);

/* The tables' coordinates, from 0 to their entries - 1: the temperature on a log scale, the flames and the density
 * (over its top) on linear ones. */
double temperature_coordinate(const TableAxes* axes, double temperature);
double flames_coordinate(const TableAxes* axes, double flames);
double density_coordinate(double density);

/* The 4 cells around (u, v) of a table of nu x nv entries stored row by row, and their weights. */
void bilinear_cells(double u, double v, int nu, int nv, int cell[4], double weight[4]);

#endif
