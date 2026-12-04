/*
 * Motion of a six-way flipbook (sixway.h): the front-view velocity, the scale that turns the VDB velocity into motion
 * between frames, the frames to keep for --max-error, and the flows along which the game moves frames to blend them.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sixway.h"
#include "tool_threads.h"

/* Blur radius in metres used to give pixels without smoke the velocity of nearby pixels with smoke. */
#define FILL_M 6.68

static const double LUMINANCE[3] = { 0.2126, 0.7152, 0.0722 };

/* ---- Front-view velocity ---- */

/* Blurs a pixels^2 picture of `channels` channels with a separable Gaussian, treating the outside as 0. */
typedef struct BlurRows {
	const float*  in;
	float*        out;
	const double* kernel;
	int           pixels, channels, radius, along_y;
} BlurRows;

static void blur_row(void* context, int y, int thread) {
	(void)thread;
	const BlurRows* blur   = context;
	const int       pixels = blur->pixels, channels = blur->channels, radius = blur->radius;
	for (int x = 0; x < pixels; ++x)
		for (int c = 0; c < channels; ++c) {
			double sum = 0;
			for (int i = -radius; i <= radius; ++i) {
				const int xx = blur->along_y ? x : x + i, yy = blur->along_y ? y + i : y;
				if (xx >= 0 && yy >= 0 && xx < pixels && yy < pixels)
					sum += blur->kernel[i + radius] * blur->in[((size_t)yy * pixels + xx) * channels + c];
			}
			blur->out[((size_t)y * pixels + x) * channels + c] = (float)sum;
		}
}

static void blur_picture(float* picture, int pixels, int channels, double sigma) {
	const int radius = (int)ceil(3 * sigma);
	double*   kernel = malloc(sizeof(double) * (size_t)(2 * radius + 1));
	double    sum    = 0;
	for (int i = -radius; i <= radius; ++i)
		sum += kernel[i + radius] = exp(-0.5 * i * i / (sigma * sigma));
	for (int i = 0; i <= 2 * radius; ++i)
		kernel[i] /= sum;
	float* along_x = malloc(sizeof(float) * (size_t)pixels * pixels * channels);
	for (int along_y = 0; along_y < 2; ++along_y) {
		BlurRows blur = { along_y ? along_x : picture, along_y ? picture : along_x, kernel, pixels, channels, radius, along_y };
		parallel_for(pixels, blur_row, &blur);
	}
	free(along_x);
	free(kernel);
}

/* Averages the velocity along each view column (z, toward the viewer), weighting each voxel by what it adds to the
 * pixel: its opacity times the transmittance in front of it. Stores the weighted x and y and the sum of weights per
 * column. */
typedef struct VelocityColumns {
	const SixwayGrid* grid;
	const float*      velocity;
	double            k;
	float*            columns;
} VelocityColumns;

static void velocity_plane(void* context, int x, int thread) {
	(void)thread;
	const VelocityColumns* job  = context;
	const SixwayGrid*      grid = job->grid;
	const int              n    = grid->n;
	for (int y = 0; y < n; ++y) {
		double through = 1, sum_x = 0, sum_y = 0, sum_weight = 0;
		for (int z = n - 1; z >= 0; --z) {
			const size_t i       = grid_index(n, x, y, z);
			const double opacity = 1.0 - exp(-job->k * grid->density[i] * grid->voxel), weight = through * opacity;
			through *= 1.0 - opacity;
			sum_x += weight * job->velocity[i * 3 + 0], sum_y += weight * job->velocity[i * 3 + 1], sum_weight += weight;
		}
		float* column = job->columns + ((size_t)x * n + y) * 3;
		column[0] = (float)sum_x, column[1] = (float)sum_y, column[2] = (float)sum_weight;
	}
}

/* Resamples the columns bilinearly at the picture pixels. */
static void columns_at_pixels(const SixwayGrid* grid, const float* columns, const SixwayPictures* pictures, float* out) {
	const int n = grid->n, pixels = pictures->pixels;
	for (int r = 0; r < pixels; ++r)
		for (int c = 0; c < pixels; ++c) {
			const double gx = (((c + 0.5) / pixels - 0.5) * 2 * pictures->half - grid->origin[0]) / grid->voxel;
			const double gy = (-((r + 0.5) / pixels - 0.5) * 2 * pictures->half - grid->origin[1]) / grid->voxel;
			const int    x0 = (int)floor(gx), y0 = (int)floor(gy);
			const double fx = gx - x0, fy = gy - y0;
			float*       o  = out + ((size_t)r * pixels + c) * 3;
			for (int j = 0; j < 4; ++j) {
				const int    x = x0 + (j & 1), y = y0 + (j >> 1);
				const double weight = ((j & 1) ? fx : 1 - fx) * ((j >> 1) ? fy : 1 - fy);
				if (x < 0 || y < 0 || x >= n || y >= n)
					continue;
				for (int e = 0; e < 3; ++e)
					o[e] += (float)(weight * columns[((size_t)x * n + y) * 3 + e]);
			}
		}
}

void sixway_front_velocity(const SixwayGrid* view_density, const float* view_velocity, double k, const SixwayPictures* pictures,
						   float* out) {
	const int       n       = view_density->n, pixels = pictures->pixels;
	float*          columns = calloc((size_t)n * n * 3, sizeof(float));
	VelocityColumns job     = { view_density, view_velocity, k, columns };
	parallel_for(n, velocity_plane, &job);
	float* sharp = calloc((size_t)pixels * pixels * 3, sizeof(float));
	columns_at_pixels(view_density, columns, pictures, sharp);
	free(columns);
	float* blurred = malloc(sizeof(float) * (size_t)pixels * pixels * 3);
	memcpy(blurred, sharp, sizeof(float) * (size_t)pixels * pixels * 3);
	const double pixels_per_m = pixels / (2 * pictures->half);
	blur_picture(blurred, pixels, 3, FILL_M * pixels_per_m);
	/* pixels with little smoke take their velocity from the blur */
	for (size_t p = 0; p < (size_t)pixels * pixels; ++p) {
		const float* a        = sharp + p * 3;
		const float* b        = blurred + p * 3;
		const double keep     = fmin(fmax(a[2] / 0.2, 0.0), 1.0);
		double       velocity[2] = { 0, 0 };
		if (b[2] > 1e-5)
			for (int e = 0; e < 2; ++e)
				velocity[e] = a[e] / fmax(a[2], 1e-6) * keep + b[e] / fmax(b[2], 1e-6) * (1 - keep);
		out[p * 2 + 0] = (float)(velocity[0] * pixels_per_m);
		out[p * 2 + 1] = (float)(-velocity[1] * pixels_per_m);
	}
	free(sharp);
	free(blurred);
}

/* ---- Rebuilding frames from their neighbours ---- */

/* Computes a test image: the luminance of the fire and of the smoke lit by a sun from the right and behind plus an
 * ambient light, and the alpha. The colour is ignored. */
void sixway_test_image(const float* maps, int pixels, float* out) {
	/* sun from (1, 0, -1): half +X and half -Z in squared weights; ambient light brighter on top */
	static const double sun[6] = { 0.5, 0, 0, 0, 0, 0.5 }, ambient[6] = { 0.025, 0.025, 0.045, 0.005, 0.025, 0.025 };
	for (size_t p = 0; p < (size_t)pixels * pixels; ++p) {
		const float* m = maps + p * MAP_CHANNELS;
		double       l = m[MAP_FIRE] * LUMINANCE[0] + m[MAP_FIRE + 1] * LUMINANCE[1] + m[MAP_FIRE + 2] * LUMINANCE[2];
		for (int d = 0; d < 6; ++d) {
			const float* rgb  = m + MAP_LIGHT + d * 3;
			const double grey = rgb[0] * LUMINANCE[0] + rgb[1] * LUMINANCE[1] + rgb[2] * LUMINANCE[2];
			l += grey * (sun[d] + ambient[d]);
		}
		out[p * 2 + 0] = (float)l;
		out[p * 2 + 1] = m[MAP_ALPHA];
	}
}

/* The frame as the shared code sees it. */
static FlipbookFrame as_flipbook_frame(const SixwayFrame* frame) {
	const FlipbookFrame f = { frame->time, frame->test };
	return f;
}

/* Writes the motion from frame a to frame c, a later one: the mean of their velocities, times the time between them,
 * times `scale`. */
static void velocity_flow(const SixwayFrame* a, const SixwayFrame* c, double scale, int pixels, float* flow) {
	const double span = c->time - a->time;
	for (size_t p = 0; p < (size_t)pixels * pixels * 2; ++p)
		flow[p] = (float)(0.5 * (a->velocity[p] + c->velocity[p]) * span * scale);
}

/* Returns the error of rebuilding frame b from its neighbours a and c along their velocity flow. `scratch` holds
 * pixels^2 x 6 floats. */
static double rebuild_error(const SixwayFrame* a, const SixwayFrame* b, const SixwayFrame* c, double scale, int pixels, float* scratch) {
	const FlipbookFrame fa = as_flipbook_frame(a), fb = as_flipbook_frame(b), fc = as_flipbook_frame(c);
	velocity_flow(a, c, scale, pixels, scratch);
	return flipbook_rebuild_error(&fa, &fb, &fc, scratch, pixels, pixels, scratch + (size_t)pixels * pixels * 2);
}

/* Returns the mean error of rebuilding every other frame of the first fifth from its neighbours at `scale`. */
static double scale_error(const SixwayFrame* frames, int count, int pixels, double scale, float* scratch) {
	const int last = 1 + (count - 2) / 5 > 2 ? 1 + (count - 2) / 5 : 2;
	double    sum  = 0;
	int       tried = 0;
	for (int i = 1; i < last && i + 1 < count; i += 2, ++tried)
		sum += rebuild_error(&frames[i - 1], &frames[i], &frames[i + 1], scale, pixels, scratch);
	return sum / (tried > 0 ? tried : 1);
}

/* tries powers of two from 0.5 to 128, then 0.7 to 1.4 times the best one */
double sixway_fit_velocity_scale(const SixwayFrame* frames, int count, int pixels) {
	float* scratch    = malloc(sizeof(float) * (size_t)pixels * pixels * 6);
	double best       = 1, best_error = INFINITY;
	double scales[16];
	int    scale_count = 0;
	for (double scale = 0.5; scale <= 128; scale *= 2)
		scales[scale_count++] = scale;
	for (int round = 0; round < 2; ++round) {
		for (int i = 0; i < scale_count; ++i) {
			const double error = scale_error(frames, count, pixels, scales[i], scratch);
			printf("SCALE %g: %.5f\n", scales[i], error);
			if (error < best_error)
				best_error = error, best = scales[i];
		}
		scale_count = 0;
		for (double factor = 0.7; factor < 1.45; factor += 0.1)
			scales[scale_count++] = best * factor;
	}
	free(scratch);
	return best;
}

/* ---- Frames to keep ---- */

/* The velocity flows of the gaps that frame picking tries. */
typedef struct VelocityGaps {
	const SixwayFrame* frames;
	double             scale;
	int                pixels;
} VelocityGaps;

static void velocity_gap(void* context, int from, int to, float* flow) {
	const VelocityGaps* gaps = context;
	velocity_flow(&gaps->frames[from], &gaps->frames[to], gaps->scale, gaps->pixels, flow);
}

double* sixway_gap_errors(const SixwayFrame* frames, int count, double scale, int pixels) {
	FlipbookFrame* shared = malloc(sizeof(FlipbookFrame) * (size_t)count);
	for (int i = 0; i < count; ++i)
		shared[i] = as_flipbook_frame(&frames[i]);
	VelocityGaps  gaps   = { frames, scale, pixels };
	double* const errors = flipbook_gap_errors(shared, count, velocity_gap, &gaps, pixels, pixels, FLOW_RANGE * pixels);
	free(shared);
	return errors;
}

void sixway_make_flows(SixwayFrame* frames, int count, double scale, int pixels) {
	for (int i = 0; i + 1 < count; ++i) {
		frames[i].flow = malloc(sizeof(float) * (size_t)pixels * pixels * 2);
		velocity_flow(&frames[i], &frames[i + 1], scale, pixels, frames[i].flow);
	}
}
