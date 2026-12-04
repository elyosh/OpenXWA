/*
 * Fitted tables of an explosion volume. volume_fit writes them for each frame, and effect_bake pack packs them for the
 * game. Each frame has:
 *   - k: extinction per unit of density and metre;
 *   - albedo: a table over temperature and density;
 *   - fire: two tables over temperature and flames (light per metre, and per unit of extinction), plus weights for the
 *     glow, which is the flames blurred over GLOW_BLURS distances;
 *   - smoke lighting: a mix of SHADOW_STRENGTHS shadow strengths and PHASE_FUNCTIONS Henyey-Greenstein phase functions,
 *     with a tint and an extinction factor per colour channel.
 * axes.json, next to the tables, describes how to read them (TableAxes).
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

/* Shadow strengths, each twice the previous one. */
extern const double SHADOW_STRENGTH[SHADOW_STRENGTHS];
/* Asymmetry parameter g of each phase function. */
extern const double PHASE_ASYMMETRY[PHASE_FUNCTIONS];

/* Axes of the tables, from axes.json. */
typedef struct TableAxes {
	double temperature_offset, temperature_top, flames_top, density_top;
	int    density_over_asset; /* 1: the albedo's density axis is relative to the asset's densest voxel; 0: to the frame's */
	int    glow_albedo;        /* 1: the glow is multiplied by the albedo (effect_bake pack refuses this) */
	double glow_m[GLOW_BLURS]; /* blur radius of each glow, in metres */
	double alphas[3];          /* extinction factor of the light, per channel */
} TableAxes;

#define TABLE_AXES_DEFAULT { 200.0, 0.0, 0.0, 0.0, 1, 0, { 0, 0, 0 }, { 0.9, 1.12, 1.25 } }

/* Reads DIR/axes.json into axes. Keys missing from the file keep their value. Returns 0 if the file can't be read. */
int read_table_axes(const char* dir, TableAxes* axes);

/* Henyey-Greenstein phase function with asymmetry g, at cosine c. */
double henyey_greenstein(double g, double c);

/* Table coordinates, from 0 to the number of entries - 1. The temperature axis is logarithmic; the flames and the
 * density (relative to its top) are linear. */
double temperature_coordinate(const TableAxes* axes, double temperature);
double flames_coordinate(const TableAxes* axes, double flames);
double density_coordinate(double density);

/* Finds the 4 cells around (u, v) in a row-major table of nu x nv entries, and their bilinear weights. */
void bilinear_cells(double u, double v, int nu, int nv, int cell[4], double weight[4]);

#endif
