/*
 * Calibration of a six-way export (sixway.h): measures the camera framing and how EmberGen renders the smoke, from the
 * front and right cameras' alpha on three frames.
 *
 *   - Framing: the picture width and centre. The VDB density summed along each camera's view gives an opacity
 *     1 - exp(-k sum). A golden-section search finds the width and centre where it best matches the alpha, fitting k
 *     at each try.
 *   - Sharpening: EmberGen's raymarch sharpens the density. Bisection finds the strength of an unsharp mask (radius
 *     half a voxel) that gives the front view's opacity the same fine detail as the alpha.
 *
 * The three frames are measured in parallel, one per thread, and the bake uses the means.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "exr_read.h"
#include "sixway.h"
#include "tool_threads.h"
#include "vdb_read.h"

/* Picture size used for the calibration: EmberGen's, halved. */
#define CALIBRATION_SIZE 512

/* ---- Density columns along a camera's view ---- */

/* Density of a frame summed along a camera's view: n x n columns indexed [right][up] in grid voxels, with the grid's
 * origin along the picture's right and up axes. */
typedef struct ColumnPicture {
	const float* columns;
	int          n;
	double       voxel, origin_right, origin_up;
} ColumnPicture;

/* Framing of a camera's picture: width in metres, and centre along the picture's right and up axes. */
typedef struct Framing {
	double width, centre_right, centre_up;
} Framing;

/* Samples the columns at the centres of CALIBRATION_SIZE^2 pixels of a picture framed as `framing`. Samples
 * bilinearly, or with `cubic`, with Catmull-Rom at twice the size and then a 2 x 2 average. */
static void sample_columns(const ColumnPicture* picture, const Framing* framing, int cubic, float* out) {
	const int scale = cubic ? 2 : 1, size = CALIBRATION_SIZE * scale, n = picture->n;
	for (size_t q = 0; q < (size_t)CALIBRATION_SIZE * CALIBRATION_SIZE; ++q)
		out[q] = 0;
	for (int py = 0; py < size; ++py) {
		const double up = ((size / 2.0 - (py + 0.5)) * framing->width / size + framing->centre_up - picture->origin_up) / picture->voxel;
		const int    up0 = (int)floor(up);
		double       up_weights[4];
		if (cubic)
			catmull_rom_weights(up - up0, up_weights);
		for (int px = 0; px < size; ++px) {
			const double right = (((px + 0.5) - size / 2.0) * framing->width / size + framing->centre_right - picture->origin_right) /
								 picture->voxel;
			const int right0 = (int)floor(right);
			double    value  = 0;
			if (cubic) {
				double right_weights[4];
				catmull_rom_weights(right - right0, right_weights);
				for (int i = 0; i < 4; ++i)
					for (int k = 0; k < 4; ++k) {
						const int r = right0 - 1 + i, u = up0 - 1 + k;
						if (r >= 0 && u >= 0 && r < n && u < n)
							value += right_weights[i] * up_weights[k] * picture->columns[(size_t)r * n + u];
					}
			} else {
				const double fr = right - right0, fu = up - up0;
				for (int k = 0; k < 4; ++k) {
					const int r = right0 + (k & 1), u = up0 + (k >> 1);
					if (r >= 0 && u >= 0 && r < n && u < n)
						value += ((k & 1) ? fr : 1 - fr) * ((k >> 1) ? fu : 1 - fu) * picture->columns[(size_t)r * n + u];
				}
			}
			out[(size_t)(py / scale) * CALIBRATION_SIZE + px / scale] += (float)(fmax(value, 0.0) / (scale * scale));
		}
	}
}

/* Pixels where both the column and the alpha are 0 add exactly 0 to the error (exp(-k 0) is 1), so they're skipped.
 * Most of a picture has no smoke. */
double sixway_fit_extinction(const float* column, const float* alpha, size_t count, double* k) {
	float* pairs = malloc(sizeof(float) * 2 * (count ? count : 1));
	size_t kept  = 0;
	for (size_t q = 0; q < count; ++q)
		if (column[q] != 0.0f || alpha[q] != 0.0f)
			pairs[2 * kept] = column[q], pairs[2 * kept + 1] = alpha[q], ++kept;
	/* golden-section search over k from 0.3 to 20 */
	double low = 0.3, high = 20, error1 = 0, error2 = 0;
	for (int step = 0; step < 30; ++step) {
		const double k1 = low + (high - low) * 0.382, k2 = low + (high - low) * 0.618;
		error1 = error2 = 0;
		for (size_t i = 0; i < kept; ++i) {
			const float  c = pairs[2 * i], a = pairs[2 * i + 1];
			const double through1 = c != 0.0f ? exp(-k1 * c) : 1.0, through2 = c != 0.0f ? exp(-k2 * c) : 1.0;
			const double miss1 = 1 - through1 - a, miss2 = 1 - through2 - a;
			error1 += miss1 * miss1, error2 += miss2 * miss2;
		}
		if (error1 < error2)
			high = k2;
		else
			low = k1;
	}
	free(pairs);
	*k = 0.5 * (low + high);
	return fmin(error1, error2);
}

/* Blurs a picture in place with a Gaussian of `sigma` pixels, treating the outside as 0. */
static void blur_picture(float* picture, int width, int height, double sigma) {
	const int radius = (int)ceil(3 * sigma);
	double    kernel[64], sum = 0;
	for (int j = -radius; j <= radius; ++j)
		sum += kernel[j + radius] = exp(-0.5 * j * j / (sigma * sigma));
	for (int j = 0; j <= 2 * radius; ++j)
		kernel[j] /= sum;
	float* along_x = malloc(sizeof(float) * (size_t)width * height);
	for (int y = 0; y < height; ++y)
		for (int x = 0; x < width; ++x) {
			double value = 0;
			for (int j = -radius; j <= radius; ++j)
				if (x + j >= 0 && x + j < width)
					value += kernel[j + radius] * picture[(size_t)y * width + x + j];
			along_x[(size_t)y * width + x] = (float)value;
		}
	for (int y = 0; y < height; ++y)
		for (int x = 0; x < width; ++x) {
			double value = 0;
			for (int j = -radius; j <= radius; ++j)
				if (y + j >= 0 && y + j < height)
					value += kernel[j + radius] * along_x[(size_t)(y + j) * width + x];
			picture[(size_t)y * width + x] = (float)value;
		}
	free(along_x);
}

/* Measures fine detail: the mean of |picture - picture blurred over 1.5 pixels| where the alpha is over 0.3. */
static double fine_detail(const float* picture, const float* alpha) {
	float* blurred = malloc(sizeof(float) * CALIBRATION_SIZE * CALIBRATION_SIZE);
	memcpy(blurred, picture, sizeof(float) * CALIBRATION_SIZE * CALIBRATION_SIZE);
	blur_picture(blurred, CALIBRATION_SIZE, CALIBRATION_SIZE, 1.5);
	double sum   = 0;
	size_t count = 0;
	for (size_t q = 0; q < (size_t)CALIBRATION_SIZE * CALIBRATION_SIZE; ++q)
		if (alpha[q] > 0.3f)
			sum += fabs(picture[q] - blurred[q]), ++count;
	free(blurred);
	return count ? sum / count : 0;
}

/* ---- Framing ---- */

/* Framing search state for one camera: its columns and its alpha. */
typedef struct FramingSearch {
	const ColumnPicture* picture;
	const float*         alpha;
	Framing              framing;
	float*               sampled; /* CALIBRATION_SIZE^2 */
} FramingSearch;

/* Returns the error between the alpha and the opacity of the columns with this framing, fitting k. */
static double framing_error(FramingSearch* search) {
	double k;
	sample_columns(search->picture, &search->framing, 0, search->sampled);
	return sixway_fit_extinction(search->sampled, search->alpha, (size_t)CALIBRATION_SIZE * CALIBRATION_SIZE, &k);
}

/* Golden-section search of one framing value (`value`, inside search->framing) from low to high. */
static void golden_search(double* value, double low, double high, FramingSearch* search) {
	for (int step = 0; step < 18; ++step) {
		const double try1 = low + (high - low) * 0.382, try2 = low + (high - low) * 0.618;
		*value             = try1;
		const double error1 = framing_error(search);
		*value              = try2;
		const double error2 = framing_error(search);
		if (error1 < error2)
			high = try2;
		else
			low = try1;
	}
	*value = 0.5 * (low + high);
}

/* Guesses the front camera's framing by matching the alpha's bounding box in pixels to the VDB opacity's bounding
 * box in metres. Returns 0 if either has no smoke. */
static int first_framing(const ColumnPicture* picture, const float* alpha, Framing* framing) {
	const int n   = picture->n;
	int       px0 = CALIBRATION_SIZE, px1 = -1, py0 = CALIBRATION_SIZE, py1 = -1, x0 = n, x1 = -1, z0 = n, z1 = -1;
	for (int y = 0; y < CALIBRATION_SIZE; ++y)
		for (int x = 0; x < CALIBRATION_SIZE; ++x)
			if (alpha[(size_t)y * CALIBRATION_SIZE + x] > 0.05f)
				px0 = x < px0 ? x : px0, px1 = x > px1 ? x : px1, py0 = y < py0 ? y : py0, py1 = y > py1 ? y : py1;
	for (int x = 0; x < n; ++x)
		for (int z = 0; z < n; ++z)
			if (1 - exp(-3.0 * picture->columns[(size_t)x * n + z]) > 0.05)
				x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1, z0 = z < z0 ? z : z0, z1 = z > z1 ? z : z1;
	if (px1 < 0 || x1 < 0)
		return 0;
	const double voxel = picture->voxel;
	framing->width = 0.5 * ((x1 - x0 + 1) * voxel / (px1 - px0 + 1) + (z1 - z0 + 1) * voxel / (py1 - py0 + 1)) * CALIBRATION_SIZE;
	framing->centre_right = picture->origin_right + 0.5 * (x0 + x1) * voxel -
							((px0 + px1 + 1) / 2.0 - CALIBRATION_SIZE / 2.0) * framing->width / CALIBRATION_SIZE;
	framing->centre_up = picture->origin_up + 0.5 * (z0 + z1) * voxel -
						 (CALIBRATION_SIZE / 2.0 - (py0 + py1 + 1) / 2.0) * framing->width / CALIBRATION_SIZE;
	return 1;
}

/* Searches the front camera's width and centre in 4 rounds, each over a narrower range. */
static void search_front(FramingSearch* search) {
	double width_span = 0.1 * search->framing.width, centre_span = 0.05 * search->framing.width;
	for (int round = 0; round < 4; ++round, width_span *= 0.3, centre_span *= 0.3) {
		const double width = search->framing.width, right = search->framing.centre_right, up = search->framing.centre_up;
		golden_search(&search->framing.width, width - width_span, width + width_span, search);
		golden_search(&search->framing.centre_right, right - centre_span, right + centre_span, search);
		golden_search(&search->framing.centre_up, up - centre_span, up + centre_span, search);
	}
}

/* Searches the right camera's centre along y (its right axis is +y), keeping the front camera's width and height. */
static void search_right(FramingSearch* search) {
	double span = 0.05 * search->framing.width;
	for (int round = 0; round < 4; ++round, span *= 0.3) {
		const double centre = search->framing.centre_right;
		golden_search(&search->framing.centre_right, centre - span, centre + span, search);
	}
}

/* Returns the correlation between the opacity (with k fitted) and the alpha, over pixels where either has smoke. */
static double alpha_correlation(const ColumnPicture* picture, const Framing* framing, const float* alpha, float* sampled) {
	double k;
	sample_columns(picture, framing, 0, sampled);
	sixway_fit_extinction(sampled, alpha, (size_t)CALIBRATION_SIZE * CALIBRATION_SIZE, &k);
	double sum_o = 0, sum_a = 0, sum_oo = 0, sum_aa = 0, sum_oa = 0;
	size_t count = 0;
	for (size_t q = 0; q < (size_t)CALIBRATION_SIZE * CALIBRATION_SIZE; ++q) {
		const double opacity = 1 - exp(-k * sampled[q]), a = alpha[q];
		if (opacity > 0.01 || a > 0.01)
			sum_o += opacity, sum_a += a, sum_oo += opacity * opacity, sum_aa += a * a, sum_oa += opacity * a, ++count;
	}
	const double variance_o = sum_oo - sum_o * sum_o / count, variance_a = sum_aa - sum_a * sum_a / count;
	return count > 1 && variance_o > 0 && variance_a > 0 ? (sum_oa - sum_o * sum_a / count) / sqrt(variance_o * variance_a) : 0;
}

/* Finds by bisection the unsharp mask strength, from 0 to 4, that gives the front view's opacity the same fine detail
 * as the alpha. Returns 0 if the view is already as sharp as EmberGen's. */
static double find_sharpening(const ColumnPicture* picture, const Framing* framing, const float* alpha, float* sampled) {
	const int    n         = picture->n;
	const size_t count     = (size_t)n * n;
	float*       blurred   = malloc(sizeof(float) * count);
	float*       sharpened = malloc(sizeof(float) * count);
	memcpy(blurred, picture->columns, sizeof(float) * count);
	blur_picture(blurred, n, n, 0.5);
	ColumnPicture sharp = *picture;
	sharp.columns       = sharpened;
	const double wanted = fine_detail(alpha, alpha);
	double       low = 0, high = 4, amount = 0, k;
	for (int step = 0; step < 14; ++step) {
		const double a = step == 0 ? 0 : 0.5 * (low + high);
		for (size_t q = 0; q < count; ++q)
			sharpened[q] = fmaxf(0.0f, (float)(picture->columns[q] + a * (picture->columns[q] - blurred[q])));
		sample_columns(&sharp, framing, 1, sampled);
		sixway_fit_extinction(sampled, alpha, (size_t)CALIBRATION_SIZE * CALIBRATION_SIZE, &k);
		for (size_t q = 0; q < (size_t)CALIBRATION_SIZE * CALIBRATION_SIZE; ++q)
			sampled[q] = (float)(1 - exp(-k * sampled[q]));
		const double detail = fine_detail(sampled, alpha);
		if (step == 0) {
			if (detail >= wanted)
				break;
			continue;
		}
		if (detail < wanted)
			low = a;
		else
			high = a;
		amount = 0.5 * (low + high);
	}
	free(blurred), free(sharpened);
	return amount;
}

/* ---- Per-frame measurement ---- */

/* Reads a camera's alpha at CALIBRATION_SIZE, averaging 2 x 2 EmberGen pixels. */
static int read_alpha(const SixwayExport* export, int camera, int frame, float* alpha, char* err, size_t err_size) {
	char        path[1200];
	const char* channel[1] = { "Render All.A" };
	float*      full       = NULL;
	int         width = 0, height = 0;
	snprintf(path, sizeof path, "%s/%s/%s%d.exr", export->dir, CAMERA_FOLDERS[camera], export->prefix, frame);
	if (!exr_read_channels(path, 1, channel, &width, &height, &full, err, err_size))
		return 0;
	if (width != PICTURE_SIZE || height != PICTURE_SIZE) {
		snprintf(err, err_size, "%s: the pictures must be %d x %d pixels", path, PICTURE_SIZE, PICTURE_SIZE);
		free(full);
		return 0;
	}
	for (size_t q = 0; q < (size_t)CALIBRATION_SIZE * CALIBRATION_SIZE; ++q)
		alpha[q] = 0;
	for (int y = 0; y < PICTURE_SIZE; ++y)
		for (int x = 0; x < PICTURE_SIZE; ++x)
			alpha[(size_t)(y / 2) * CALIBRATION_SIZE + x / 2] += finite_or_zero(full[(size_t)y * PICTURE_SIZE + x]) * 0.25f;
	free(full);
	return 1;
}

/* Measurements of one frame. */
typedef struct CalibrationFrame {
	const SixwayExport* export;
	int                 frame, ok;
	double              width, centre[3], sharpening, alpha_rms, correlation;
	char                err[1024];
} CalibrationFrame;

/* Sums the density along the front camera's view (along y: front[x][z]) and the right camera's (along x:
 * right[y][z]), in density times metres. */
static void sum_columns(const VdbDense* density, float* front, float* right) {
	const int    n     = density->size[0];
	const double voxel = density->voxel[0];
	for (int x = 0; x < n; ++x)
		for (int y = 0; y < n; ++y)
			for (int z = 0; z < n; ++z) {
				const float v = density->values[grid_index(n, x, y, z)] * (float)voxel;
				front[(size_t)x * n + z] += v, right[(size_t)y * n + z] += v;
			}
}

/* Measures one frame from its VDB density and the front and right cameras' alpha. */
static void measure_frame(CalibrationFrame* result, const VdbDense* density, const float* front_alpha, const float* right_alpha,
						  float* sampled) {
	const int    n            = density->size[0];
	float*       front_sums   = calloc((size_t)n * n, sizeof(float));
	float*       right_sums   = calloc((size_t)n * n, sizeof(float));
	sum_columns(density, front_sums, right_sums);
	const ColumnPicture front = { front_sums, n, density->voxel[0], density->translation[0], density->translation[2] };
	const ColumnPicture right = { right_sums, n, density->voxel[0], density->translation[1], density->translation[2] };
	FramingSearch       front_search = { &front, front_alpha, { 0, 0, 0 }, sampled };
	if (!first_framing(&front, front_alpha, &front_search.framing)) {
		snprintf(result->err, sizeof result->err, "frame %d: no smoke to measure the framing", result->frame);
		free(front_sums), free(right_sums);
		return;
	}
	search_front(&front_search);
	const Framing* framing      = &front_search.framing;
	FramingSearch  right_search = { &right, right_alpha, { framing->width, 0, framing->centre_up }, sampled };
	search_right(&right_search);
	const double front_error = framing_error(&front_search);
	/* how well the VDB's opacity matches the alpha; the bake stops below 0.98 */
	const double correlation = alpha_correlation(&front, framing, front_alpha, sampled);
	if (correlation < 0.98) {
		snprintf(result->err, sizeof result->err,
				 "frame %d: the VDB's opacity matches the front camera's alpha poorly (correlation %.3f, under 0.98). Check that "
				 "the cameras are level, at yaw 0, 90 and -90, and that the VDB and the pictures come from the same export",
				 result->frame, correlation);
		free(front_sums), free(right_sums);
		return;
	}
	result->sharpening = find_sharpening(&front, framing, front_alpha, sampled);
	result->width      = framing->width;
	result->centre[0] = framing->centre_right, result->centre[1] = right_search.framing.centre_right;
	result->centre[2]   = framing->centre_up;
	result->alpha_rms   = sqrt(front_error / ((double)CALIBRATION_SIZE * CALIBRATION_SIZE));
	result->correlation = correlation;
	result->ok          = 1;
	free(front_sums), free(right_sums);
}

static void calibrate_frame(void* context, int item, int thread) {
	(void)thread;
	CalibrationFrame* result = (CalibrationFrame*)context + item;
	char              path[1200];
	snprintf(path, sizeof path, "%s/vdb/%s%d.vdb", result->export->dir, result->export->prefix, result->frame);
	VdbDense          density;
	const char*       names[1] = { "density" };
	const int         origin[3] = { 0, 0, 0 }, size[3] = { 0, 0, 0 };
	if (!vdb_read_dense(path, names, 1, origin, size, &density, result->err, sizeof result->err))
		return;
	const size_t pixels      = (size_t)CALIBRATION_SIZE * CALIBRATION_SIZE;
	float*       front_alpha = malloc(sizeof(float) * pixels);
	float*       right_alpha = malloc(sizeof(float) * pixels);
	float*       sampled     = malloc(sizeof(float) * pixels);
	if (read_alpha(result->export, CAMERA_FRONT, result->frame, front_alpha, result->err, sizeof result->err) &&
		read_alpha(result->export, CAMERA_RIGHT, result->frame, right_alpha, result->err, sizeof result->err))
		measure_frame(result, &density, front_alpha, right_alpha, sampled);
	free(front_alpha), free(right_alpha), free(sampled);
	vdb_dense_free(&density);
}

int sixway_calibrate(const SixwayExport* export, const int* frames, int count, SixwayCalibration* calibration) {
	CalibrationFrame* results = calloc((size_t)count, sizeof *results);
	for (int i = 0; i < count; ++i)
		results[i].export = export, results[i].frame = frames[i];
	parallel_for(count, calibrate_frame, results);
	double sum_width = 0, sum_centre[3] = { 0, 0, 0 }, sum_sharpening = 0, narrowest = 1e30, widest = 0;
	for (int i = 0; i < count; ++i) {
		const CalibrationFrame* r = &results[i];
		if (!r->ok) {
			fprintf(stderr, "%s\n", r->err);
			free(results);
			return 0;
		}
		printf("CALIBRATION frame %d: width %.3f m, centre %.3f %.3f %.3f m (alpha rms %.4f, correlation %.4f), sharpening %.3f\n",
			   r->frame, r->width, r->centre[0], r->centre[1], r->centre[2], r->alpha_rms, r->correlation, r->sharpening);
		sum_width += r->width, sum_sharpening += r->sharpening;
		for (int a = 0; a < 3; ++a)
			sum_centre[a] += r->centre[a];
		narrowest = fmin(narrowest, r->width), widest = fmax(widest, r->width);
	}
	free(results);
	calibration->width = sum_width / count, calibration->sharpening = sum_sharpening / count;
	for (int a = 0; a < 3; ++a)
		calibration->centre[a] = sum_centre[a] / count;
	printf("CALIBRATION: width %.3f m (frames agree within %.3f%%), centre %.3f %.3f %.3f m, sharpening %.3f\n", calibration->width,
		   100 * (widest - narrowest) / calibration->width, calibration->centre[0], calibration->centre[1], calibration->centre[2],
		   calibration->sharpening);
	if ((widest - narrowest) / calibration->width > 0.01) {
		fprintf(stderr, "the frames disagree on the cameras' width by more than 1%%, so the VDB doesn't line up with the pictures\n");
		return 0;
	}
	fflush(stdout);
	return 1;
}
