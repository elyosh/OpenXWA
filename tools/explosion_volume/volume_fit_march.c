/*
 * volume_fit's ray march (volume_fit.h): loads a frame's grids and views, and builds the equations of its tables.
 *
 * One ray per view pixel marches through the grids from the camera side, in steps of settings->step metres. Like the
 * game's march, each ray starts a random fraction of a step in; otherwise all rays would sample the voxels at the
 * same depths and the pattern would line up across the picture. Samples read the grids trilinearly. The pictures are
 * linear in the table entries, so each table is a least-squares problem: each pixel adds a row to the normal
 * equations, which every thread sums separately.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "exr_read.h"
#include "numpy_files.h"
#include "tool_threads.h"
#include "vdb_read.h"
#include "volume_fit.h"

static const double LUMINANCE[3] = { 0.2126, 0.7152, 0.0722 };
/* EmberGen passes read from each view: Emissive + Scattering, Albedo, Alpha and Render All. */
static const char* const VIEW_PASSES[8] = { "Emissive + Scattering.R", "Emissive + Scattering.G", "Emissive + Scattering.B", "Albedo.R",
											"Alpha.R",                 "Render All.R",            "Render All.G",            "Render All.B" };

/* ---- Grids ---- */

static double densest_of(const float* density, int n) {
	double densest = 0;
	for (size_t i = 0, count = (size_t)n * n * n; i < count; ++i)
		densest = fmax(densest, density[i]);
	return densest;
}

static int load_vdb_grids(const FitSettings* settings, const char* dir, int frame, FitGrids* grids) {
	static const char* names[3]  = { "density", "temperature", "flames" };
	static const int   origin[3] = { 0, 0, 0 };
	char               path[1024], err[512];
	VdbDense           read[3];
	snprintf(path, sizeof path, "%s/%s%d.vdb", dir, settings->vdb_prefix, frame);
	if (!vdb_read_dense(path, names, 3, origin, origin, read, err, sizeof err)) {
		fprintf(stderr, "%s\n", err);
		return 0;
	}
	if (read[0].size[0] != read[0].size[1] || read[0].size[1] != read[0].size[2]) {
		fprintf(stderr, "%s: the grid isn't a cube\n", path);
		for (int i = 0; i < 3; ++i)
			vdb_dense_free(&read[i]);
		return 0;
	}
	grids->n       = read[0].size[0];
	grids->density = read[0].values, grids->temperature = read[1].values, grids->flames = read[2].values;
	grids->densest = densest_of(grids->density, grids->n);
	return 1;
}

int load_grids(const FitSettings* settings, const char* dir, int frame, FitGrids* grids) {
	if (settings->vdb_prefix[0])
		return load_vdb_grids(settings, dir, frame, grids);
	static const char* names[3] = { "density", "temperature", "flames" };
	float**            out[3]   = { &grids->density, &grids->temperature, &grids->flames };
	for (int i = 0; i < 3; ++i) {
		char path[1024];
		int  n = 0;
		snprintf(path, sizeof path, "%s/f%03d_%s.npy", dir, frame, names[i]);
		*out[i] = load_npy_cube(path, &n);
		if (!*out[i] || (i && n != grids->n))
			return 0;
		grids->n = n;
	}
	grids->densest = densest_of(grids->density, grids->n);
	return 1;
}

void free_grids(FitGrids* grids) {
	free(grids->density), free(grids->temperature), free(grids->flames), free(grids->depth_x);
	grids->density = grids->temperature = grids->flames = grids->depth_x = NULL;
	for (int b = 0; b < GLOW_BLURS; ++b)
		free(grids->glow[b]), grids->glow[b] = NULL;
}

void light_grids(const FitSettings* settings, FitGrids* grids, double k) {
	const int    n     = grids->n;
	const size_t count = (size_t)n * n * n, nn = (size_t)n * n;
	grids->depth_x     = malloc(count * sizeof(float));
	for (size_t yz = 0; yz < nn; ++yz) {
		double sum = 0;
		for (int x = n - 1; x >= 0; --x) {
			const double extinction = grids->density[(size_t)x * nn + yz] * k * grids->voxel;
			sum += extinction;
			grids->depth_x[(size_t)x * nn + yz] = (float)(sum - 0.5 * extinction);
		}
	}
	for (int b = 0; b < GLOW_BLURS; ++b)
		grids->glow[b] = gaussian_cube(grids->flames, n, settings->axes.glow_m[b] / grids->voxel);
}

/* ---- Views ---- */

typedef struct ViewLoad {
	const FitSettings* settings;
	const char*        export_dir;
	const char*        prefix;
	int                frame;
	float*             views[VIEWS];
	int                failed;
} ViewLoad;

/* Loads one view, box-filtered down to settings->pixels. The light channels are Render All minus Emissive +
 * Scattering. */
static void load_view(void* context, int view, int thread) {
	(void)thread;
	ViewLoad* load = context;
	const int pixels = load->settings->pixels;
	char      path[1024], err[512];
	snprintf(path, sizeof path, "%s/view_%02d/%s%d.exr", load->export_dir, view, load->prefix, load->frame);
	float* passes[8];
	int    width = 0, height = 0;
	if (!exr_read_channels(path, 8, VIEW_PASSES, &width, &height, passes, err, sizeof err)) {
		fprintf(stderr, "%s\n", err);
		load->failed = 1;
		return;
	}
	if (width != height || width % pixels) {
		fprintf(stderr, "%s: %d x %d pixels, not a square multiple of %d\n", path, width, height, pixels);
		load->failed = 1;
	} else {
		const int step = width / pixels;
		float*    out  = calloc((size_t)pixels * pixels * VIEW_CHANNELS, sizeof(float));
		for (int r = 0; r < pixels; ++r)
			for (int c = 0; c < pixels; ++c) {
				double sums[8] = { 0 };
				for (int y = 0; y < step; ++y)
					for (int x = 0; x < step; ++x)
						for (int k = 0; k < 8; ++k)
							sums[k] += passes[k][(size_t)(r * step + y) * width + c * step + x];
				float* pixel = out + ((size_t)r * pixels + c) * VIEW_CHANNELS;
				for (int k = 0; k < 5; ++k)
					pixel[k] = (float)(sums[k] / (step * step));
				for (int k = 0; k < 3; ++k)
					pixel[VIEW_LIGHT + k] = (float)((sums[5 + k] - sums[k]) / (step * step));
			}
		load->views[view] = out;
	}
	for (int k = 0; k < 8; ++k)
		free(passes[k]);
}

int load_views(const FitSettings* settings, FitFrame* frame, const char* export_dir, const char* prefix) {
	ViewLoad load = { settings, export_dir, prefix, frame->number };
	parallel_for(VIEWS, load_view, &load);
	for (int v = 0; v < VIEWS; ++v)
		frame->views[v] = load.views[v];
	return !load.failed;
}

/* ---- Sums ---- */

/* Sums of one pass on one thread. */
typedef struct ThreadSums {
	double* extinctions; /* extinction pass: the k estimate of each pixel */
	size_t  extinction_count, extinction_capacity;
	long    pixels;
	double  albedo_matrix[ALBEDO_ENTRIES * ALBEDO_ENTRIES], albedo_target[ALBEDO_ENTRIES], albedo_energy;
	double  fire_matrix[FIRE_ENTRIES * FIRE_ENTRIES], fire_target[3][FIRE_ENTRIES], fire_energy[3];
	double  mix_matrix[LIGHT_MIX_ENTRIES * LIGHT_MIX_ENTRIES], mix_target[LIGHT_MIX_ENTRIES], mix_energy;
	double  tint_matrix[3][LIGHT_MIX_ENTRIES * LIGHT_MIX_ENTRIES], tint_target[3][LIGHT_MIX_ENTRIES], tint_energy[3];
} ThreadSums;

struct FitSums {
	ThreadSums* thread[MAX_THREADS];
};

FitSums* fit_sums_create(void) {
	FitSums* sums = calloc(1, sizeof *sums);
	for (int t = 0; t < g_threads; ++t)
		sums->thread[t] = calloc(1, sizeof(ThreadSums));
	return sums;
}

void fit_sums_free(FitSums* sums) {
	for (int t = 0; t < g_threads; ++t)
		if (sums->thread[t])
			free(sums->thread[t]->extinctions), free(sums->thread[t]);
	free(sums);
}

enum { PASS_EXTINCTION, PASS_ALBEDO, PASS_FIRE_AND_LIGHT };

static void clear_sums(FitSums* sums, int pass) {
	for (int t = 0; t < g_threads; ++t) {
		ThreadSums* s       = sums->thread[t];
		s->extinction_count = 0;
		s->pixels           = 0;
		if (pass == PASS_ALBEDO) {
			memset(s->albedo_matrix, 0, sizeof s->albedo_matrix);
			memset(s->albedo_target, 0, sizeof s->albedo_target);
			s->albedo_energy = 0;
		} else if (pass == PASS_FIRE_AND_LIGHT) {
			memset(s->fire_matrix, 0, sizeof s->fire_matrix);
			memset(s->fire_target, 0, sizeof s->fire_target);
			memset(s->fire_energy, 0, sizeof s->fire_energy);
			memset(s->mix_matrix, 0, sizeof s->mix_matrix);
			memset(s->mix_target, 0, sizeof s->mix_target);
			s->mix_energy = 0;
			memset(s->tint_matrix, 0, sizeof s->tint_matrix);
			memset(s->tint_target, 0, sizeof s->tint_target);
			memset(s->tint_energy, 0, sizeof s->tint_energy);
		}
	}
}

/* Sparse row of a table's equations: values in row[], at the indices index[0..count). */
typedef struct SparseRow {
	double row[FIRE_ENTRIES];
	int    index[FIRE_ENTRIES], count;
	char   used[FIRE_ENTRIES];
} SparseRow;

/* Adds `entry` to the row's index list if it isn't there yet. Callers add the values inline with `row[e] += a * b` so
 * the compiler fuses each multiply and add as it did when the fit was written, which keeps the tables bit-identical. */
static void sparse_use(SparseRow* sparse, int entry) {
	if (!sparse->used[entry])
		sparse->used[entry] = 1, sparse->index[sparse->count++] = entry;
}

/* Adds the row's outer product to the matrix (n x n) and the row times y to each channel's target, then clears the
 * row. */
static void add_sparse_row(double* matrix, int n, double* const* target, const double* y, int channels, SparseRow* sparse) {
	for (int a = 0; a < sparse->count; ++a) {
		const int    i     = sparse->index[a];
		const double value = sparse->row[i];
		for (int c = 0; c < channels; ++c)
			target[c][i] += value * y[c];
		double* matrix_row = matrix + (size_t)i * n;
		for (int b = 0; b < sparse->count; ++b)
			matrix_row[sparse->index[b]] += value * sparse->row[sparse->index[b]];
	}
	for (int a = 0; a < sparse->count; ++a)
		sparse->row[sparse->index[a]] = 0.0, sparse->used[sparse->index[a]] = 0;
	sparse->count = 0;
}

/* ---- Ray march ---- */

typedef struct March {
	const FitSettings* settings;
	const FitGrids*    grids;
	const FitFrame*    frame;
	FitSums*           sums;
	int                pass;
} March;

/* Returns whether a pixel is fitted: alpha over 0.01, or fire over the frame's threshold. */
static int pixel_counts(const float* pixel, float fire_threshold) {
	return pixel[VIEW_ALPHA] > 0.01f || fmaxf(pixel[VIEW_FIRE], fmaxf(pixel[VIEW_FIRE + 1], pixel[VIEW_FIRE + 2])) > fire_threshold;
}

/* Ray of one pixel: start point and random step offset. */
typedef struct Ray {
	double base[3], start_fraction;
} Ray;

static Ray pixel_ray(const March* march, int view, int r, int c) {
	const FitSettings* settings = march->settings;
	const int          pixels   = settings->pixels;
	const double       u        = ((c + 0.5) / pixels - 0.5) * 2 * settings->view_half;
	const double       v        = -((r + 0.5) / pixels - 0.5) * 2 * settings->view_half;
	Ray                ray;
	double             jitter[3];
	hash3((uint32_t)view + 7919u, (uint32_t)c, (uint32_t)r, jitter);
	ray.start_fraction = jitter[0];
	for (int a = 0; a < 3; ++a)
		ray.base[a] = u * settings->right[view][a] + v * settings->up[view][a];
	return ray;
}

/* Sets up the trilinear sample at step s of the ray. Returns 0 outside the grids. */
static int ray_sample(const March* march, int view, const Ray* ray, int s, Trilinear* sample, double* t) {
	const FitSettings* settings  = march->settings;
	const FitGrids*    grids     = march->grids;
	const double*      direction = settings->direction[view];
	const double       per_voxel = 1.0 / grids->voxel;
	*t                           = settings->ray_reach - (s + ray->start_fraction) * settings->step;
	trilinear_at(sample, grids->n, (ray->base[0] + *t * direction[0] - grids->origin[0]) * per_voxel,
				 (ray->base[1] + *t * direction[1] - grids->origin[1]) * per_voxel,
				 (ray->base[2] + *t * direction[2] - grids->origin[2]) * per_voxel);
	return sample->inside;
}

static int ray_steps(const FitSettings* settings) {
	return (int)ceil(2 * settings->ray_reach / settings->step - 1e-9);
}

/* Extinction pass: for each pixel with alpha between 0.05 and 0.95, stores -log(1 - alpha) divided by the density
 * integrated along the ray. */
static void extinction_pixel(const March* march, int view, int r, int c, const float* pixel, ThreadSums* sums) {
	const Ray ray      = pixel_ray(march, view, r, c);
	double    integral = 0;
	for (int s = 0; s < ray_steps(march->settings); ++s) {
		Trilinear sample;
		double    t;
		if (ray_sample(march, view, &ray, s, &sample, &t))
			integral += trilinear_read(&sample, march->grids->density, march->grids->n) * march->settings->step;
	}
	if (!(integral > 0))
		return;
	if (sums->extinction_count == sums->extinction_capacity) {
		sums->extinction_capacity = sums->extinction_capacity ? sums->extinction_capacity * 2 : 4096;
		sums->extinctions         = realloc(sums->extinctions, sums->extinction_capacity * sizeof(double));
	}
	sums->extinctions[sums->extinction_count++] = -log(1.0 - pixel[VIEW_ALPHA]) / integral;
}

/* Computes the weights of one sample in its pixel: the fire per metre (wl) and per unit of extinction (wd), each
 * times the transmittance in front of the sample. Returns 0 for a sample without smoke. */
typedef struct SampleWeights {
	double per_metre, per_extinction, temperature, density;
} SampleWeights;

static int sample_weights(const March* march, const Trilinear* sample, double* depth, SampleWeights* out) {
	const FitSettings* settings = march->settings;
	const FitGrids*    grids    = march->grids;
	const double       density  = trilinear_read(sample, grids->density, grids->n);
	const double       extinction = density * march->frame->k;
	*depth += extinction * settings->step;
	if (!(density > 1e-4))
		return 0;
	const double through = exp(-(*depth - 0.5 * extinction * settings->step));
	out->per_metre       = through * settings->step;
	out->per_extinction  = extinction * through * settings->step;
	out->temperature     = temperature_coordinate(&settings->axes, trilinear_read(sample, grids->temperature, grids->n));
	out->density         = density_coordinate(density / (settings->axes.density_over_asset ? settings->axes.density_top : grids->densest));
	return 1;
}

/* Albedo pass: adds a pixel's row of the albedo table. */
static void albedo_pixel(const March* march, int view, int r, int c, const float* pixel, ThreadSums* sums, SparseRow* row) {
	const Ray ray   = pixel_ray(march, view, r, c);
	double    depth = 0;
	for (int s = 0; s < ray_steps(march->settings); ++s) {
		Trilinear     sample;
		SampleWeights weights;
		double        t;
		if (!ray_sample(march, view, &ray, s, &sample, &t) || !sample_weights(march, &sample, &depth, &weights))
			continue;
		int    cells[4];
		double cell_weights[4];
		bilinear_cells(weights.temperature, weights.density, TABLE_TEMPERATURES, TABLE_DENSITIES, cells, cell_weights);
		for (int a = 0; a < 4; ++a) {
			sparse_use(row, cells[a]);
			row->row[cells[a]] += weights.per_extinction * cell_weights[a];
		}
	}
	sums->pixels++;
	const double y         = pixel[VIEW_ALBEDO];
	double*      target[1] = { sums->albedo_target };
	sums->albedo_energy += y * y;
	add_sparse_row(sums->albedo_matrix, ALBEDO_ENTRIES, target, &y, 1, row);
}

/* Light integrals along a ray, per shadow strength, at extinction factor 1 and at each channel's factor. */
typedef struct LightSums {
	double shadow[4][SHADOW_STRENGTHS];
} LightSums;

/* Fire and light pass: adds one sample to the fire row and to the light integrals, using the frame's albedo. */
static void fire_and_light_sample(const March* march, const Trilinear* sample, const SampleWeights* weights, SparseRow* row,
								  LightSums* light) {
	const FitSettings* settings = march->settings;
	const FitGrids*    grids    = march->grids;
	const FitFrame*    frame    = march->frame;
	int                cells[4];
	double             cell_weights[4];
	bilinear_cells(weights->temperature, weights->density, TABLE_TEMPERATURES, TABLE_DENSITIES, cells, cell_weights);
	double albedo = 0;
	for (int a = 0; a < 4; ++a)
		albedo += cell_weights[a] * frame->albedo[cells[a]];
	const double flames = flames_coordinate(&settings->axes, trilinear_read(sample, grids->flames, grids->n));
	bilinear_cells(weights->temperature, flames, TABLE_TEMPERATURES, TABLE_FLAMES, cells, cell_weights);
	for (int a = 0; a < 4; ++a) {
		const int per_metre = cells[a], per_extinction = TABLE_TEMPERATURES * TABLE_FLAMES + cells[a];
		sparse_use(row, per_metre);
		sparse_use(row, per_extinction);
		row->row[per_metre] += weights->per_metre * cell_weights[a];
		row->row[per_extinction] += weights->per_extinction * cell_weights[a];
	}
	for (int b = 0; b < GLOW_BLURS; ++b) {
		const int glow = 2 * TABLE_TEMPERATURES * TABLE_FLAMES + b;
		sparse_use(row, glow);
		row->row[glow] += weights->per_extinction * (settings->axes.glow_albedo ? albedo : 1.0) * trilinear_read(sample, grids->glow[b], grids->n);
	}
	const double depth_x = trilinear_read(sample, grids->depth_x, grids->n);
	for (int f = 0; f < 4; ++f)
		for (int j = 0; j < SHADOW_STRENGTHS; ++j)
			light->shadow[f][j] += weights->per_extinction * albedo *
								   exp(-SHADOW_STRENGTH[j] * EXTINCTION_FACTOR[settings->factor_index[f]] * depth_x);
}

/* Adds a light mix row (light integrals times phase functions) to a matrix, and the row times y to its target. */
static void add_mix_row(const double shadow[SHADOW_STRENGTHS], const double phase[PHASE_FUNCTIONS], double y, double* matrix,
						double* target, double* energy) {
	double mix[LIGHT_MIX_ENTRIES];
	for (int q = 0; q < PHASE_FUNCTIONS; ++q)
		for (int j = 0; j < SHADOW_STRENGTHS; ++j)
			mix[q * SHADOW_STRENGTHS + j] = shadow[j] * phase[q];
	*energy += y * y;
	for (int a = 0; a < LIGHT_MIX_ENTRIES; ++a) {
		target[a] += mix[a] * y;
		for (int b = 0; b < LIGHT_MIX_ENTRIES; ++b)
			matrix[a * LIGHT_MIX_ENTRIES + b] += mix[a] * mix[b];
	}
}

/* Fire and light pass for one pixel: adds its row of the fire tables, its light mix row (on the luminance, at
 * extinction factor 1) and its tint rows (per channel, at the channel's factor). */
static void fire_and_light_pixel(const March* march, int view, int r, int c, const float* pixel, const double phase[PHASE_FUNCTIONS],
								 ThreadSums* sums, SparseRow* row) {
	const Ray ray   = pixel_ray(march, view, r, c);
	double    depth = 0;
	LightSums light;
	memset(&light, 0, sizeof light);
	for (int s = 0; s < ray_steps(march->settings); ++s) {
		Trilinear     sample;
		SampleWeights weights;
		double        t;
		if (ray_sample(march, view, &ray, s, &sample, &t) && sample_weights(march, &sample, &depth, &weights))
			fire_and_light_sample(march, &sample, &weights, row, &light);
	}
	sums->pixels++;
	const double fire[3]   = { pixel[VIEW_FIRE], pixel[VIEW_FIRE + 1], pixel[VIEW_FIRE + 2] };
	double*      target[3] = { sums->fire_target[0], sums->fire_target[1], sums->fire_target[2] };
	for (int ch = 0; ch < 3; ++ch)
		sums->fire_energy[ch] += fire[ch] * fire[ch];
	add_sparse_row(sums->fire_matrix, FIRE_ENTRIES, target, fire, 3, row);
	const double luminance = pixel[VIEW_LIGHT] * LUMINANCE[0] + pixel[VIEW_LIGHT + 1] * LUMINANCE[1] + pixel[VIEW_LIGHT + 2] * LUMINANCE[2];
	add_mix_row(light.shadow[0], phase, luminance, sums->mix_matrix, sums->mix_target, &sums->mix_energy);
	for (int ch = 0; ch < 3; ++ch)
		add_mix_row(light.shadow[1 + ch], phase, pixel[VIEW_LIGHT + ch], sums->tint_matrix[ch], sums->tint_target[ch], &sums->tint_energy[ch]);
}

/* Runs a pass over one row of pixels; item / pixels is the view. */
static void march_row(void* context, int item, int thread) {
	const March*       march    = context;
	const FitSettings* settings = march->settings;
	const int          pixels   = settings->pixels;
	const int          view = item / pixels, r = item % pixels;
	const float*       picture = march->frame->views[view];
	ThreadSums*        sums    = march->sums->thread[thread];
	/* phase function values for this view, from the angle between the light direction (-X) and the camera */
	double phase[PHASE_FUNCTIONS];
	for (int q = 0; q < PHASE_FUNCTIONS; ++q)
		phase[q] = henyey_greenstein(PHASE_ASYMMETRY[q], -settings->direction[view][0]);
	SparseRow row;
	memset(&row, 0, sizeof row);
	for (int c = 0; c < pixels; ++c) {
		const float* pixel = picture + ((size_t)r * pixels + c) * VIEW_CHANNELS;
		if (march->pass == PASS_EXTINCTION) {
			if (pixel[VIEW_ALPHA] > 0.05f && pixel[VIEW_ALPHA] < 0.95f)
				extinction_pixel(march, view, r, c, pixel, sums);
			continue;
		}
		if (!pixel_counts(pixel, march->frame->fire_threshold))
			continue;
		if (march->pass == PASS_ALBEDO)
			albedo_pixel(march, view, r, c, pixel, sums, &row);
		else
			fire_and_light_pixel(march, view, r, c, pixel, phase, sums, &row);
	}
}

static void run_pass(const FitSettings* settings, const FitGrids* grids, const FitFrame* frame, FitSums* sums, int pass) {
	clear_sums(sums, pass);
	March march = { settings, grids, frame, sums, pass };
	parallel_for(VIEWS * settings->pixels, march_row, &march);
}

double measure_extinction(const FitSettings* settings, const FitGrids* grids, const FitFrame* frame, FitSums* sums) {
	run_pass(settings, grids, frame, sums, PASS_EXTINCTION);
	size_t count = 0;
	for (int t = 0; t < g_threads; ++t)
		count += sums->thread[t]->extinction_count;
	double* all = malloc(sizeof(double) * (count ? count : 1));
	count       = 0;
	for (int t = 0; t < g_threads; ++t) {
		memcpy(all + count, sums->thread[t]->extinctions, sizeof(double) * sums->thread[t]->extinction_count);
		count += sums->thread[t]->extinction_count;
	}
	const double k = median(all, count);
	free(all);
	return k;
}

void albedo_equations(const FitSettings* settings, const FitGrids* grids, FitFrame* frame, FitSums* sums) {
	run_pass(settings, grids, frame, sums, PASS_ALBEDO);
	for (int t = 0; t < g_threads; ++t) {
		const ThreadSums* s = sums->thread[t];
		frame->pixels += s->pixels;
		frame->albedo_energy += s->albedo_energy;
		for (int e = 0; e < ALBEDO_ENTRIES * ALBEDO_ENTRIES; ++e)
			frame->albedo_matrix[e] += s->albedo_matrix[e];
		for (int e = 0; e < ALBEDO_ENTRIES; ++e)
			frame->albedo_target[e] += s->albedo_target[e];
	}
	frame->albedo_scale = column_size(frame->albedo_matrix, ALBEDO_ENTRIES);
}

void fire_and_light_equations(const FitSettings* settings, const FitGrids* grids, FitFrame* frame, FitSums* sums) {
	run_pass(settings, grids, frame, sums, PASS_FIRE_AND_LIGHT);
	for (int t = 0; t < g_threads; ++t) {
		const ThreadSums* s = sums->thread[t];
		for (int e = 0; e < FIRE_ENTRIES * FIRE_ENTRIES; ++e)
			frame->fire_matrix[e] += s->fire_matrix[e];
		for (int ch = 0; ch < 3; ++ch) {
			frame->fire_energy[ch] += s->fire_energy[ch];
			frame->tint_energy[ch] += s->tint_energy[ch];
			for (int e = 0; e < FIRE_ENTRIES; ++e)
				frame->fire_target[ch][e] += s->fire_target[ch][e];
			for (int e = 0; e < LIGHT_MIX_ENTRIES; ++e)
				frame->tint_target[ch][e] += s->tint_target[ch][e];
			for (int e = 0; e < LIGHT_MIX_ENTRIES * LIGHT_MIX_ENTRIES; ++e)
				frame->tint_matrix[ch][e] += s->tint_matrix[ch][e];
		}
		for (int e = 0; e < LIGHT_MIX_ENTRIES * LIGHT_MIX_ENTRIES; ++e)
			frame->mix_matrix[e] += s->mix_matrix[e];
		for (int e = 0; e < LIGHT_MIX_ENTRIES; ++e)
			frame->mix_target[e] += s->mix_target[e];
		frame->mix_energy += s->mix_energy;
	}
	frame->fire_scale = column_size(frame->fire_matrix, FIRE_ENTRIES);
	frame->mix_scale  = column_size(frame->mix_matrix, LIGHT_MIX_ENTRIES);
}
