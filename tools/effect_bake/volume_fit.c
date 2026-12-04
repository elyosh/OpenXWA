/*
 * volume_fit [options] GRIDS_DIR EXPORT_DIR OUT_DIR FRAMES
 *
 * Fits an explosion volume's tables (volume_tables.h) to EmberGen renders of 18 views, over all frames together.
 * For each frame it fits:
 *   - k, the extinction per unit of density and metre, against the Alpha pass;
 *   - the albedo table over temperature and density, against the Albedo pass;
 *   - the fire: two tables over temperature and flames (light per metre and per unit of extinction) and the glow (the
 *     flames blurred over 2, 6 and 16 m), against Emissive + Scattering;
 *   - the smoke lighting, against Render All minus Emissive + Scattering (the export's light comes from +X). The mix of
 *     6 shadow strengths and 4 phase functions is shared by the colour channels and fitted on the luminance; then each
 *     channel gets a tint at a fixed extinction factor.
 * Each table is solved non-negative, with a smoothness term between neighbouring entries, a small ridge, and a
 * coupling between neighbouring frames (volume_fit_solve.c).
 *
 * Every pixel of the views is used, and the equations are summed into normal matrices while the rays march.
 *
 *   GRIDS_DIR: EmberGen VDBs (the export's vdb folder, <name>_<frame>.vdb), or float16 .npy grids
 *     (fFFF_{density,temperature,flames}.npy) with a meta.json that gives their origin and voxel size;
 *   EXPORT_DIR: view_VV/<name>_F.exr for the 18 views (Emissive + Scattering, Albedo, Alpha and Render All), and
 *     export.json: {"view_width": 285, "light_direction": [1, 0, 0], "light_intensity": 100, "playback_fps": 24}, with
 *     the orthographic view width in metres, the direction toward the light (only +X is supported), its intensity, and
 *     the playback rate (for effect_bake pack);
 *   FRAMES: 0-98:2 (first-last:step) or 0,2,4.
 * Writes OUT_DIR/tables_fFFF.npz (A, k) and tables3_fFFF.npz (fire_x, light_mix, light_alphas, light_tints, k) per
 * frame, and OUT_DIR/axes.json, which tells renderers how to read the tables.
 *
 * Measured from the asset instead of fixed: the tops of the temperature and flames axes (99.99th percentile, over all
 * frames, of the voxels with smoke and of those with flames), the ray length (from the grid corners), the glow blurs
 * (2, 6 and 16 m on a 208 m domain, scaled to the domain), and the fire threshold for fitted pixels (relative to the
 * frame's brightest).
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "numpy_files.h"
#include "tool_text.h"
#include "tool_threads.h"
#include "vdb_read.h"
#include "volume_fit.h"

const double EXTINCTION_FACTOR[EXTINCTION_FACTORS] = { 0.8, 0.9, 1.0, 1.12, 1.25 };

/* Glow blurs as a fraction of the domain width: 2, 6 and 16 m on explosion001's 208 m. */
static const double GLOW_SHARE[GLOW_BLURS] = { 2.0 / 208.0, 6.0 / 208.0, 16.0 / 208.0 };

static const char* const USAGE =
	"Usage: volume_fit [options] GRIDS_DIR EXPORT_DIR OUT_DIR FRAMES\n"
	"  GRIDS_DIR   EmberGen VDBs (<name>_<frame>.vdb), or float16 .npy grids (fFFF_{density,temperature,flames}.npy\n"
	"              and meta.json)\n"
	"  EXPORT_DIR  EmberGen export: view_VV/<name>_F.exr and export.json\n"
	"  OUT_DIR     output tables (tables_fFFF.npz, tables3_fFFF.npz) and axes.json\n"
	"  FRAMES      0-98:2 (first-last:step) or 0,2,4\n"
	"Fit options:\n"
	"  --step M             ray march step in metres (1)\n"
	"  --smooth X           smoothness of the fire tables (0.1)\n"
	"  --smooth-albedo X    smoothness of the albedo table (0.5)\n"
	"  --ridge X            ridge pulling every entry toward 0 (0.01)\n"
	"  --joint X            coupling between neighbouring frames (1)\n"
	"  --alphas A,B,C       light extinction factor per channel, each 0.8, 0.9, 1, 1.12 or 1.25 (0.9,1.12,1.25)\n"
	"  --temperature-top T  top of the temperature axis (default: the asset's 99.99th percentile)\n"
	"  --flames-top F       top of the flames axis (default: the asset's 99.99th percentile)\n"
	"  --resolution N       view size used for the fit, in pixels (256)\n"
	"  --threads N          (all cores)\n";

typedef struct FitOptions {
	double      temperature_top, flames_top;
	int         threads;
	const char *grids_dir, *export_dir, *out_dir, *frames;
} FitOptions;

/* Parses the command line into settings. Returns 0, or an exit code after printing an error. */
static int parse_options(int argc, char** argv, FitSettings* settings, FitOptions* options) {
	const char* positional[4];
	int         count = 0;
	for (int i = 1; i < argc; ++i) {
		const char* arg   = argv[i];
		const char* value = i + 1 < argc ? argv[i + 1] : NULL;
		if (!strcmp(arg, "--help") || !strcmp(arg, "-h")) {
			fputs(USAGE, stdout);
			return -1;
		}
		if (arg[0] == '-' && arg[1] == '-' && !value) {
			fprintf(stderr, "%s needs a value\n%s", arg, USAGE);
			return 2;
		}
		if (!strcmp(arg, "--step"))
			settings->step = atof(value);
		else if (!strcmp(arg, "--smooth"))
			settings->smooth_fire = atof(value);
		else if (!strcmp(arg, "--smooth-albedo"))
			settings->smooth_albedo = atof(value);
		else if (!strcmp(arg, "--ridge"))
			settings->ridge = atof(value);
		else if (!strcmp(arg, "--joint"))
			settings->joint = atof(value);
		else if (!strcmp(arg, "--alphas")) {
			if (parse_list(value, settings->axes.alphas, 3) != 3) {
				fprintf(stderr, "--alphas needs three numbers, such as 0.9,1.12,1.25\n");
				return 2;
			}
		} else if (!strcmp(arg, "--temperature-top"))
			options->temperature_top = atof(value);
		else if (!strcmp(arg, "--flames-top"))
			options->flames_top = atof(value);
		else if (!strcmp(arg, "--resolution")) {
			settings->pixels = atoi(value);
			if (settings->pixels < 16 || settings->pixels > 4096) {
				fprintf(stderr, "--resolution must be from 16 to 4096\n");
				return 2;
			}
		} else if (!strcmp(arg, "--threads"))
			options->threads = atoi(value);
		else if (arg[0] == '-' && arg[1] == '-') {
			fprintf(stderr, "unknown option %s\n%s", arg, USAGE);
			return 2;
		} else if (count < 4) {
			positional[count++] = arg;
			continue;
		} else {
			fprintf(stderr, "too many arguments\n%s", USAGE);
			return 2;
		}
		++i; /* option value */
	}
	if (count != 4 || !(settings->step > 0)) {
		fputs(USAGE, stderr);
		return 2;
	}
	options->grids_dir = positional[0], options->export_dir = positional[1], options->out_dir = positional[2];
	options->frames = positional[3];
	/* extinction factor 1 (for the light mix), then each channel's */
	for (int f = 0; f < 4; ++f) {
		const double wanted          = f == 0 ? 1.0 : settings->axes.alphas[f - 1];
		settings->factor_index[f] = -1;
		for (int a = 0; a < EXTINCTION_FACTORS; ++a)
			if (fabs(EXTINCTION_FACTOR[a] - wanted) < 1e-9)
				settings->factor_index[f] = a;
		if (settings->factor_index[f] < 0) {
			fprintf(stderr, "--alphas: %g isn't one of 0.8, 0.9, 1, 1.12, 1.25\n", wanted);
			return 2;
		}
	}
	return 0;
}

/* ---- Export and asset ---- */

/* Reads the grids' position and voxel size from meta.json, or from the first VDB's density grid. Returns 0 after
 * printing an error. */
static int grids_placement(const char* grids_dir, FitSettings* settings, FitGrids* grids) {
	char  path[1024];
	snprintf(path, sizeof path, "%s/meta.json", grids_dir);
	char* meta = read_file(path, NULL);
	for (int a = 0; a < 3; ++a)
		grids->origin[a] = meta ? json_number_at(meta, "origin", a) : NAN;
	grids->voxel = meta ? json_number_at(meta, "voxel", 0) : NAN;
	if (meta)
		free(meta);
	else {
		int    count = 0;
		char** names = SDL_GlobDirectory(grids_dir, "*.vdb", 0, &count);
		if (names && count > 0) {
			const char* last = strrchr(names[0], '_');
			if (last) {
				static const char* density_name[1] = { "density" };
				static const int   origin[3]       = { 0, 0, 0 };
				char               err[512];
				VdbDense           density;
				snprintf(settings->vdb_prefix, sizeof settings->vdb_prefix, "%.*s", (int)(last - names[0] + 1), names[0]);
				snprintf(path, sizeof path, "%s/%s", grids_dir, names[0]);
				if (vdb_read_dense(path, density_name, 1, origin, origin, &density, err, sizeof err)) {
					for (int a = 0; a < 3; ++a)
						grids->origin[a] = density.translation[a];
					grids->voxel = density.voxel[0];
					vdb_dense_free(&density);
				} else
					fprintf(stderr, "%s\n", err);
			}
		}
		SDL_free(names);
		snprintf(path, sizeof path, "%s (no meta.json or VDB files)", grids_dir);
	}
	if (!isfinite(grids->origin[0]) || !isfinite(grids->origin[1]) || !isfinite(grids->origin[2]) || !(grids->voxel > 0)) {
		fprintf(stderr, "%s: no origin or voxel\n", path);
		return 0;
	}
	return 1;
}

/* Reads the view width and the light from export.json. The light must come from +X. Returns 0 after printing an
 * error. */
static int export_facts(const char* export_dir, double* view_width, double* light_intensity) {
	char path[1024];
	snprintf(path, sizeof path, "%s/export.json", export_dir);
	char* json = read_file(path, NULL);
	if (!json) {
		fprintf(stderr, "%s: missing. It describes the export, for example:\n"
						"  {\"view_width\": 285, \"light_direction\": [1, 0, 0], \"light_intensity\": 100}\n",
				path);
		return 0;
	}
	*view_width                = json_number_at(json, "view_width", 0);
	const double direction[3] = { json_number_at(json, "light_direction", 0), json_number_at(json, "light_direction", 1),
								  json_number_at(json, "light_direction", 2) };
	*light_intensity           = json_number_at(json, "light_intensity", 0);
	free(json);
	if (!(*view_width > 0)) {
		fprintf(stderr, "%s: no view_width\n", path);
		return 0;
	}
	if (!(direction[0] > 0) || fabs(direction[1]) > 1e-9 || fabs(direction[2]) > 1e-9) {
		fprintf(stderr, "%s: light_direction must be [1, 0, 0] (toward +X) for now\n", path);
		return 0;
	}
	return 1;
}

/* Finds the EXR file name prefix in view_00, so that pictures are named <prefix><frame>.exr. Returns 0 after printing
 * an error. */
static int pictures_prefix(const char* export_dir, char* prefix, size_t size) {
	char path[1024];
	snprintf(path, sizeof path, "%s/view_00", export_dir);
	int    count = 0;
	char** names = SDL_GlobDirectory(path, "*.exr", 0, &count);
	prefix[0]    = 0;
	if (names && count > 0) {
		const char* last = strrchr(names[0], '_');
		if (last)
			snprintf(prefix, size, "%.*s", (int)(last - names[0] + 1), names[0]);
	}
	SDL_free(names);
	if (!prefix[0])
		fprintf(stderr, "%s: no <name>_<frame>.exr files\n", path);
	return prefix[0] != 0;
}

/* Returns the `share` quantile of a histogram whose bins are `width` wide, starting at 0. */
static double histogram_quantile(const uint64_t* histogram, int bins, double width, double share) {
	uint64_t total = 0;
	for (int i = 0; i < bins; ++i)
		total += histogram[i];
	uint64_t below = 0;
	for (int i = 0; i < bins; ++i) {
		below += histogram[i];
		if ((double)below >= share * (double)total)
			return (i + 1) * width;
	}
	return bins * width;
}

/* Measures the asset's axes over all frames: the densest voxel, and the tops of the temperature and flames axes
 * (99.99th percentile of the voxels with smoke, and of those with flames). Then sets the ray length and the glow
 * blurs. Returns 0 after printing an error. */
static int asset_axes(FitSettings* settings, FitGrids* grids, const FitOptions* options, const int* frames, int count) {
	enum { TEMPERATURE_BINS = 100000, FLAMES_BINS = 100000 };
	const double temperature_bin = 1.0, flames_bin = 0.001;
	uint64_t*    temperatures    = calloc(TEMPERATURE_BINS, sizeof(uint64_t));
	uint64_t*    flames          = calloc(FLAMES_BINS, sizeof(uint64_t));
	for (int i = 0; i < count; ++i) {
		if (!load_grids(settings, options->grids_dir, frames[i], grids))
			return 0;
		settings->axes.density_top = fmax(settings->axes.density_top, grids->densest);
		for (size_t e = 0, all = (size_t)grids->n * grids->n * grids->n; e < all; ++e) {
			if (grids->densest > 0 && grids->density[e] > 0.002 * grids->densest) {
				const int bin = (int)(fmax(grids->temperature[e], 0.0) / temperature_bin);
				temperatures[bin < TEMPERATURE_BINS ? bin : TEMPERATURE_BINS - 1]++;
			}
			if (grids->flames[e] > 0) {
				const int bin = (int)(grids->flames[e] / flames_bin);
				flames[bin < FLAMES_BINS ? bin : FLAMES_BINS - 1]++;
			}
		}
		free_grids(grids);
	}
	TableAxes* axes       = &settings->axes;
	axes->temperature_top = options->temperature_top > 0
								? options->temperature_top
								: ceil(histogram_quantile(temperatures, TEMPERATURE_BINS, temperature_bin, 0.9999) / 10.0) * 10.0;
	axes->flames_top = options->flames_top > 0 ? options->flames_top : ceil(histogram_quantile(flames, FLAMES_BINS, flames_bin, 0.9999) * 100.0) / 100.0;
	free(temperatures);
	free(flames);
	if (!(axes->density_top > 0) || !(axes->temperature_top > 0) || !(axes->flames_top > 0)) {
		fprintf(stderr, "the grids have no smoke or no flames\n");
		return 0;
	}
	/* rays reach one voxel past the grid corner farthest from the view centre (the origin) */
	settings->ray_reach = 0;
	for (int corner = 0; corner < 8; ++corner) {
		double squared = 0;
		for (int a = 0; a < 3; ++a) {
			const double x = grids->origin[a] + ((corner >> a) & 1 ? (grids->n - 1) * grids->voxel : 0.0);
			squared += x * x;
		}
		settings->ray_reach = fmax(settings->ray_reach, sqrt(squared));
	}
	settings->ray_reach += grids->voxel;
	for (int b = 0; b < GLOW_BLURS; ++b)
		axes->glow_m[b] = GLOW_SHARE[b] * grids->n * grids->voxel;
	return 1;
}

/* ---- Fit ---- */

/* Loads a frame's views, estimates k and builds the albedo equations. Returns 0 after printing an error. */
static int prepare_frame(const FitSettings* settings, const FitOptions* options, const char* prefix, FitGrids* grids, FitSums* sums,
						 FitFrame* frame) {
	const double start = now_s();
	if (!load_grids(settings, options->grids_dir, frame->number, grids) || !load_views(settings, frame, options->export_dir, prefix))
		return 0;
	const double loading = now_s() - start;
	/* fit pixels with alpha over 0.01, or fire over 1e-4 of the frame's brightest */
	float brightest = 0;
	for (int v = 0; v < VIEWS; ++v)
		for (size_t p = 0; p < (size_t)settings->pixels * settings->pixels; ++p) {
			const float* pixel = frame->views[v] + p * VIEW_CHANNELS;
			brightest          = fmaxf(brightest, fmaxf(pixel[VIEW_FIRE], fmaxf(pixel[VIEW_FIRE + 1], pixel[VIEW_FIRE + 2])));
		}
	frame->fire_threshold = brightest > 0 ? 1e-4f * brightest : 1e30f;
	frame->k              = measure_extinction(settings, grids, frame, sums);
	albedo_equations(settings, grids, frame, sums);
	frame->has_explosion = isfinite(frame->k) && frame->pixels >= 200;
	free_grids(grids);
	printf("FRAME %d: k %.3f, %ld pixels%s (views %.1f s, equations %.1f s)\n", frame->number, frame->k, frame->pixels,
		   frame->has_explosion ? "" : ", empty", loading, now_s() - start - loading);
	fflush(stdout);
	return 1;
}

/* Solves the fire tables per channel and the light mix over the frames that have an explosion. Returns 0 after
 * printing an error. */
static int solve_fire_and_light(const FitSettings* settings, FitFrame* const* frames, int count, const double* fire_smoothness) {
	double** matrices = malloc(sizeof(double*) * count);
	double** targets  = malloc(sizeof(double*) * count);
	double** channel  = malloc(sizeof(double*) * count);
	double** mixes    = malloc(sizeof(double*) * count);
	double*  scales   = malloc(sizeof(double) * count);
	int      ok       = 1;
	for (int i = 0; i < count; ++i)
		channel[i] = malloc(sizeof(double) * FIRE_ENTRIES), mixes[i] = frames[i]->mix;
	for (int ch = 0; ch < 3 && ok; ++ch) {
		for (int i = 0; i < count; ++i)
			matrices[i] = frames[i]->fire_matrix, targets[i] = frames[i]->fire_target[ch], scales[i] = frames[i]->fire_scale;
		ok = solve_table(count, FIRE_ENTRIES, matrices, targets, scales, fire_smoothness, settings->smooth_fire, settings->ridge,
						 settings->joint, channel);
		for (int i = 0; i < count && ok; ++i)
			for (int j = 0; j < FIRE_ENTRIES; ++j)
				frames[i]->fire[j * 3 + ch] = channel[i][j];
	}
	for (int i = 0; i < count; ++i)
		matrices[i] = frames[i]->mix_matrix, targets[i] = frames[i]->mix_target, scales[i] = frames[i]->mix_scale;
	if (ok)
		ok = solve_table(count, LIGHT_MIX_ENTRIES, matrices, targets, scales, NULL, 0.0, 0.0, settings->joint, mixes);
	for (int i = 0; i < count; ++i)
		free(channel[i]);
	free(matrices), free(targets), free(channel), free(mixes), free(scales);
	return ok;
}

/* Scalar normal equation of a tint t for one frame: |y - t p|^2 = a t^2 - 2 b t + y^T y, where p is the light
 * computed with the frame's mix. */
static void tint_equation(const FitFrame* frame, int ch, double* a, double* b) {
	*a = 0, *b = 0;
	for (int p = 0; p < LIGHT_MIX_ENTRIES; ++p) {
		*b += frame->mix[p] * frame->tint_target[ch][p];
		for (int q = 0; q < LIGHT_MIX_ENTRIES; ++q)
			*a += frame->mix[p] * frame->tint_matrix[ch][p * LIGHT_MIX_ENTRIES + q] * frame->mix[q];
	}
}

/* Solves the tint of each channel over all frames together. Returns 0 after printing an error. */
static int solve_tints(const FitSettings* settings, FitFrame* const* frames, int count) {
	for (int ch = 0; ch < 3; ++ch) {
		double** matrices = malloc(sizeof(double*) * count);
		double** targets  = malloc(sizeof(double*) * count);
		double** out      = malloc(sizeof(double*) * count);
		double*  coupling = malloc(sizeof(double) * count);
		double*  sizes    = malloc(sizeof(double) * count);
		for (int i = 0; i < count; ++i) {
			double a, b;
			tint_equation(frames[i], ch, &a, &b);
			matrices[i] = malloc(sizeof(double)), targets[i] = malloc(sizeof(double)), out[i] = malloc(sizeof(double));
			matrices[i][0] = fmax(a, 1e-30);
			targets[i][0]  = b;
			sizes[i]       = sqrt(matrices[i][0]);
		}
		for (int i = 0; i + 1 < count; ++i)
			coupling[i] = settings->joint * settings->joint * sizes[i] * sizes[i + 1];
		const int ok = joint_nonnegative(count, 1, matrices, targets, coupling, out);
		for (int i = 0; i < count; ++i) {
			if (ok)
				frames[i]->tints[ch] = out[i][0];
			free(matrices[i]), free(targets[i]), free(out[i]);
		}
		free(matrices), free(targets), free(out), free(coupling), free(sizes);
		if (!ok)
			return 0;
	}
	return 1;
}

/* Prints the mean fit errors over the frames that have an explosion. */
static void print_results(FitFrame* const* frames, int count) {
	double albedo = 0, fire = 0, light = 0;
	for (int i = 0; i < count; ++i) {
		const FitFrame* f = frames[i];
		albedo += fit_error(f->albedo_matrix, f->albedo_target, f->albedo_energy, f->albedo, ALBEDO_ENTRIES);
		double weighted = 0, energy = 0, channel[FIRE_ENTRIES];
		for (int ch = 0; ch < 3; ++ch) {
			for (int j = 0; j < FIRE_ENTRIES; ++j)
				channel[j] = f->fire[j * 3 + ch];
			const double error = fit_error(f->fire_matrix, f->fire_target[ch], f->fire_energy[ch], channel, FIRE_ENTRIES);
			weighted += error * error * f->fire_energy[ch], energy += f->fire_energy[ch];
		}
		fire += sqrt(weighted / fmax(energy, 1e-30));
		double missed = 0, total = 0;
		for (int ch = 0; ch < 3; ++ch) {
			double a, b;
			tint_equation(f, ch, &a, &b);
			missed += f->tints[ch] * f->tints[ch] * a - 2 * f->tints[ch] * b + f->tint_energy[ch];
			total += f->tint_energy[ch];
		}
		light += sqrt(fmax(missed, 0.0) / fmax(total, 1e-30));
	}
	printf("RESULTS over %d frames, error on the fitted pixels: albedo %.1f%%, fire with glow %.1f%%, light %.1f%%\n", count,
		   100 * albedo / count, 100 * fire / count, 100 * light / count);
}

/* Writes tables_fFFF.npz and tables3_fFFF.npz for every frame (all zeros for frames without an explosion), and
 * axes.json. Returns 0 after printing an error. */
static int write_tables(const char* out_dir, const FitSettings* settings, FitFrame* const* frames, int count) {
	char path[1024];
	for (int i = 0; i < count; ++i) {
		FitFrame* f = frames[i];
		if (!f->has_explosion) {
			memset(f->albedo, 0, sizeof f->albedo);
			memset(f->fire, 0, sizeof f->fire);
			memset(f->mix, 0, sizeof f->mix);
			memset(f->tints, 0, sizeof f->tints);
		}
		const NpyArray tables[2]  = { { "A", f->albedo, 1, { ALBEDO_ENTRIES } }, { "k", &f->k, 0, { 0 } } };
		const NpyArray tables3[5] = { { "fire_x", f->fire, 2, { FIRE_ENTRIES, 3 } },
									  { "light_mix", f->mix, 1, { LIGHT_MIX_ENTRIES } },
									  { "light_alphas", settings->axes.alphas, 1, { 3 } },
									  { "light_tints", f->tints, 1, { 3 } },
									  { "k", &f->k, 0, { 0 } } };
		snprintf(path, sizeof path, "%s/tables_f%03d.npz", out_dir, f->number);
		int ok = write_npz(path, tables, 2);
		snprintf(path, sizeof path, "%s/tables3_f%03d.npz", out_dir, f->number);
		ok = ok && write_npz(path, tables3, 5);
		if (!ok) {
			fprintf(stderr, "%s: can't be written\n", path);
			return 0;
		}
	}
	const TableAxes* axes = &settings->axes;
	snprintf(path, sizeof path, "%s/axes.json", out_dir);
	FILE* file = fopen(path, "w");
	if (!file) {
		fprintf(stderr, "%s: can't be written\n", path);
		return 0;
	}
	fprintf(file,
			"{\n  \"temperature_offset\": %.9g,\n  \"temperature_top\": %.9g,\n  \"flames_top\": %.9g,\n"
			"  \"density_axis\": \"%s\",\n  \"density_top\": %.9g,\n  \"glow_m\": [%.9g, %.9g, %.9g],\n  \"glow_albedo\": %d\n}\n",
			axes->temperature_offset, axes->temperature_top, axes->flames_top, axes->density_over_asset ? "asset" : "frame",
			axes->density_top, axes->glow_m[0], axes->glow_m[1], axes->glow_m[2], axes->glow_albedo);
	fclose(file);
	return 1;
}

/* Runs the fit. Returns the exit code. */
static int fit(FitSettings* settings, const FitOptions* options, FitGrids* grids, const char* prefix, const int* numbers, int count) {
	FitSums*   sums   = fit_sums_create();
	FitFrame** frames = calloc((size_t)count, sizeof(FitFrame*));
	FitFrame*  active[MAX_FRAMES];
	double     active_k[MAX_FRAMES];
	int        active_count = 0;
	/* views, k and albedo equations of each frame */
	for (int i = 0; i < count; ++i) {
		frames[i]         = calloc(1, sizeof(FitFrame));
		frames[i]->number = numbers[i];
		if (!prepare_frame(settings, options, prefix, grids, sums, frames[i]))
			return 1;
	}
	for (int i = 0; i < count; ++i)
		if (frames[i]->has_explosion)
			active_k[active_count] = frames[i]->k, active[active_count++] = frames[i];
	if (!active_count) {
		fprintf(stderr, "no frame has an explosion\n");
		return 1;
	}
	/* frames without an explosion get the median k of the others; their tables stay zero */
	const double typical_k = median(active_k, (size_t)active_count);
	for (int i = 0; i < count; ++i)
		if (!frames[i]->has_explosion)
			frames[i]->k = typical_k;

	double* albedo_smoothness = malloc(sizeof(double) * ALBEDO_ENTRIES * ALBEDO_ENTRIES);
	double* fire_smoothness   = malloc(sizeof(double) * FIRE_ENTRIES * FIRE_ENTRIES);
	smoothness_matrix(albedo_smoothness, ALBEDO_ENTRIES, TABLE_TEMPERATURES, TABLE_DENSITIES, 1);
	smoothness_matrix(fire_smoothness, FIRE_ENTRIES, TABLE_TEMPERATURES, TABLE_FLAMES, 2);
	double   start    = now_s();
	double** matrices = malloc(sizeof(double*) * active_count);
	double** targets  = malloc(sizeof(double*) * active_count);
	double** albedos  = malloc(sizeof(double*) * active_count);
	double*  scales   = malloc(sizeof(double) * active_count);
	for (int i = 0; i < active_count; ++i)
		matrices[i] = active[i]->albedo_matrix, targets[i] = active[i]->albedo_target, albedos[i] = active[i]->albedo,
		scales[i] = active[i]->albedo_scale;
	const int albedo_ok = solve_table(active_count, ALBEDO_ENTRIES, matrices, targets, scales, albedo_smoothness, settings->smooth_albedo,
									  settings->ridge, settings->joint, albedos);
	free(matrices), free(targets), free(albedos), free(scales);
	if (!albedo_ok)
		return 1;
	printf("ALBEDO solved over %d frames (%.1f s)\n", active_count, now_s() - start);
	fflush(stdout);
	/* fire and light equations depend on the fitted albedo */
	for (int i = 0; i < active_count; ++i) {
		start = now_s();
		if (!load_grids(settings, options->grids_dir, active[i]->number, grids))
			return 1;
		light_grids(settings, grids, active[i]->k);
		fire_and_light_equations(settings, grids, active[i], sums);
		free_grids(grids);
		printf("FRAME %d: fire and light equations (%.1f s)\n", active[i]->number, now_s() - start);
		fflush(stdout);
	}

	start = now_s();
	if (!solve_fire_and_light(settings, active, active_count, fire_smoothness) || !solve_tints(settings, active, active_count))
		return 1;
	printf("FIRE and LIGHT solved (%.1f s)\n", now_s() - start);

	print_results(active, active_count);
	const int ok = write_tables(options->out_dir, settings, frames, count);
	for (int i = 0; i < count; ++i) {
		for (int v = 0; v < VIEWS; ++v)
			free(frames[i]->views[v]);
		free(frames[i]);
	}
	free(frames), free(albedo_smoothness), free(fire_smoothness);
	fit_sums_free(sums);
	return ok ? 0 : 1;
}

int main(int argc, char** argv) {
	FitSettings settings = { 256, 1.0, 0.1, 0.5, 0.01, 1.0, 0, 0, TABLE_AXES_DEFAULT };
	FitOptions  options  = { 0, 0, SDL_GetNumLogicalCPUCores() };
	const int   bad      = parse_options(argc, argv, &settings, &options);
	if (bad)
		return bad < 0 ? 0 : bad;
	g_threads = options.threads < 1 ? 1 : options.threads > MAX_THREADS ? MAX_THREADS : options.threads;
	if (!octahedral_views(settings.direction, settings.right, settings.up)) {
		fprintf(stderr, "the view grid doesn't give 18 views\n");
		return 1;
	}
	int       numbers[MAX_FRAMES];
	const int count = parse_frames(options.frames, numbers, MAX_FRAMES);
	if (!count) {
		fprintf(stderr, "no frames in \"%s\"\n", options.frames);
		return 2;
	}
	FitGrids grids;
	memset(&grids, 0, sizeof grids);
	double view_width = 0, light_intensity = 0;
	char   prefix[512];
	if (!grids_placement(options.grids_dir, &settings, &grids) || !export_facts(options.export_dir, &view_width, &light_intensity))
		return 1;
	settings.view_half = view_width / 2;
	if (!pictures_prefix(options.export_dir, prefix, sizeof prefix))
		return 1;
	const double start = now_s();
	if (!asset_axes(&settings, &grids, &options, numbers, count))
		return 1;
	const TableAxes* axes = &settings.axes;
	printf("ASSET densest voxel %.3f, temperature axis top %.0f, flames axis top %.2f, ray reach %.1f m, glow blurs %.1f %.1f %.1f m, "
		   "views %.1f m wide, light intensity %g (%.1f s)\n",
		   axes->density_top, axes->temperature_top, axes->flames_top, settings.ray_reach, axes->glow_m[0], axes->glow_m[1],
		   axes->glow_m[2], view_width, light_intensity, now_s() - start);
	SDL_CreateDirectory(options.out_dir);
	printf("FIT %d frames, %d threads, step %.2f m, smoothness %.3g (fire) %.3g (albedo), ridge %.3g, joint %.3g, density axis relative to "
		   "the %s's densest voxel, glow %s albedo\n",
		   count, g_threads, settings.step, settings.smooth_fire, settings.smooth_albedo, settings.ridge, settings.joint,
		   axes->density_over_asset ? "asset" : "frame", axes->glow_albedo ? "times" : "without");
	fflush(stdout);
	const double fit_start = now_s();
	const int    code      = fit(&settings, &options, &grids, prefix, numbers, count);
	if (!code)
		printf("FIT done (%.0f s)\n", now_s() - fit_start);
	return code;
}
