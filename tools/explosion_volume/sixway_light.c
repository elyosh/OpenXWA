/*
 * Light and maps of a six-way frame (sixway.h).
 *
 * For each frame:
 *   - sharpens the density by the calibrated amount, and measures k, the extinction, from the front camera's alpha;
 *   - computes each voxel's optical depth toward each of the six axes, and the ambient light: exp(-m depth) averaged
 *     over the six axes, for m = 0.25 and 1;
 *   - renders each camera's view of the smoke lit from +X as separate terms: 6 shadow strengths (exp(-s depth), s from
 *     1/16 to 2) and the 2 ambient terms, each weighted by what the voxel shows (its opacity times the transmittance in
 *     front of it), plus EmberGen's Six Point channel for +X. Each term is multiplied by the smoke brightness (Albedo
 *     pass divided by alpha), over the camera's albedo scale. The scale is measured once for the export, on the
 *     calibration frames (sixway_albedo_scales), so the weights of every frame apply to the same albedo, and the
 *     maps can give each angle's weights the albedo they were solved with. The term weights are solved against
 *     EmberGen's light (Render All minus Emissive +
 *     Scattering) in two stages. First the brightness, over all pixels, with less weight on pixels with brighter fire,
 *     since the two passes contain slightly different fire. Then the colour per channel, over the pixels with weak
 *     fire, with each weight pulled toward the frame's overall colour, so terms these pixels don't constrain keep it;
 *   - renders the front view lit from each of the six-way axes, using the weights of the matching angle: the front
 *     camera's for the four side lights, the right camera's for light from the viewer's side, and the left camera's
 *     for light from behind.
 * Views march along grid lines, one sample per voxel, and are resampled at the picture pixels with Catmull-Rom
 * interpolation.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "exr_read.h"
#include "sixway.h"
#include "tool_threads.h"

/* Picture size for the solves: EmberGen's pictures averaged over 4 x 4 pixels. */
#define SOLVE_SIZE 256
/* Terms of a camera view: 6 shadow strengths and 2 ambient terms. */
#define CAMERA_TERMS 8
/* Terms of the front view: 6 lights times 6 shadow strengths, 2 ambient terms, and 3 moments of the optical depth
 * along the view. */
#define FRONT_TERMS (6 * 6 + 2 + 3)
#define FRONT_AROUND 36
#define FRONT_MOMENTS 38
#define MAX_TERMS 12
/* Strength of the pull of each colour weight toward the frame's overall colour, relative to the term's weight over
 * all pixels (tuned on game_explosion_1-AM and aerial_explosion_1_002). */
#define COLOUR_PULL 0.01
/* Weakest shadow strength; each next one is twice as strong, up to 2. */
#define WEAKEST_SHADOW 0.0625
/* A view ray stops when its transmittance falls below VIEW_OPAQUE. The depth moments stop when the optical depth
 * reaches DEPTH_OPAQUE (2% transmittance). */
#define VIEW_OPAQUE 1e-6
#define DEPTH_OPAQUE 3.912

const char* const CAMERA_FOLDERS[CAMERAS] = { "cam_front", "cam_right", "cam_left" };

/* Values of m for the ambient terms, exp(-m depth) averaged over the six axes. */
static const double AROUND_STRENGTHS[2] = { 0.25, 1.0 };
/* Grid axis and sign of each camera picture's right. */
static const int CAMERA_RIGHT_AXIS[CAMERAS] = { 0, 1, 1 }, CAMERA_RIGHT_SIGN[CAMERAS] = { 1, 1, -1 };
/* For each six-way response (+X, -X, +Y, -Y, +Z, -Z): the world axis the light comes from (0 +x, 1 -x, 2 +y, 3 -y,
 * 4 +z, 5 -z), the angle whose weights it uses (0 side, 1 front-lit, 2 backlit), and the front picture's Six Point
 * channel (index into CAMERA_CHANNELS). */
static const int RESPONSE_LIGHT_AXIS[6] = { 0, 1, 4, 5, 3, 2 }, RESPONSE_ANGLE[6] = { 0, 0, 0, 0, 1, 2 };
static const int RESPONSE_SIX_POINT[6] = { 7, 10, 9, 11, 13, 12 };
static const double LUMINANCE[3]       = { 0.2126, 0.7152, 0.0722 };

/* Camera channels. The front camera reads all 14; the side cameras read the first 9, or 8 without Albedo. */
enum { CHANNEL_EMISSIVE = 0, CHANNEL_RENDER_ALL = 3, CHANNEL_ALPHA = 6, CHANNEL_SIX_POINT_X = 7, CHANNEL_ALBEDO = 8 };
static const char* const CAMERA_CHANNELS[14] = { "Emissive + Scattering.R", "Emissive + Scattering.G", "Emissive + Scattering.B",
												 "Render All.R",            "Render All.G",            "Render All.B",
												 "Render All.A",            "Six Point 1 (TLR).B",     "Albedo.R",
												 "Six Point 1 (TLR).R",     "Six Point 1 (TLR).G",     "Six Point 2 (BBF).R",
												 "Six Point 2 (BBF).G",     "Six Point 2 (BBF).B" };

/* ---- Grid passes ----
 *
 * The passes read memory in order. Each item is one plane of the grid (an x plane, or a y plane for lines along x).
 * Lines along the slow axes are processed one row of z at a time, with a running value per z. Each line's arithmetic
 * and order of operations are the same as when processed alone. */

typedef struct GridPass {
	int          n, axis, toward_end; /* toward_end: 1 toward the axis's end, -1 toward its start */
	const float* kernel;
	int          radius;
	double       amount;
	float *      in, *out;  /* blur: input and output; depths: extinction and depths */
	float*       around[2]; /* ambient light */
	int          first;     /* 1 for the first axis, whose depths write the ambient light instead of adding to it */
} GridPass;

/* Blurs plane x (all y and z) along pass->axis, with taps from -radius to radius clipped to the grid. */
static void blur_plane(void* context, int x, int thread) {
	(void)thread;
	const GridPass* pass = context;
	const int       n = pass->n, radius = pass->radius;
	double          sums[2048];
	for (int y = 0; y < n; ++y) {
		float* out = pass->out + grid_index(n, x, y, 0);
		if (pass->axis == 2) {
			const float* line = pass->in + grid_index(n, x, y, 0);
			for (int z = 0; z < n; ++z) {
				double sum = 0;
				for (int k = -radius; k <= radius; ++k)
					if (z + k >= 0 && z + k < n)
						sum += pass->kernel[k + radius] * line[z + k];
				out[z] = (float)sum;
			}
			continue;
		}
		for (int z = 0; z < n; ++z)
			sums[z] = 0;
		for (int k = -radius; k <= radius; ++k) {
			const int xx = pass->axis == 0 ? x + k : x, yy = pass->axis == 1 ? y + k : y;
			if (xx < 0 || xx >= n || yy < 0 || yy >= n)
				continue;
			const float* row    = pass->in + grid_index(n, xx, yy, 0);
			const float  weight = pass->kernel[k + radius];
			for (int z = 0; z < n; ++z)
				sums[z] += weight * row[z];
		}
		for (int z = 0; z < n; ++z)
			out[z] = (float)sums[z];
	}
}

/* Last sharpening step on plane x: density (pass->out) + amount (density - blurred density in pass->in), clamped at
 * 0. */
static void sharpen_plane(void* context, int x, int thread) {
	(void)thread;
	const GridPass* pass    = context;
	const size_t    nn      = (size_t)pass->n * pass->n;
	float*          density = pass->out + (size_t)x * nn;
	const float*    blurred = pass->in + (size_t)x * nn;
	for (size_t q = 0; q < nn; ++q)
		density[q] = fmaxf(0.0f, (float)(density[q] + pass->amount * (density[q] - blurred[q])));
}

/* Sharpens the density in place: density + amount (density - Gaussian blur over sigma voxels), clamped at 0, which
 * matches the sharpening measured in EmberGen's raymarch. a and b are scratch grids. */
static void sharpen_grid(float* density, int n, double amount, double sigma, float* a, float* b) {
	if (!(amount > 0))
		return;
	float     kernel[64];
	const int radius = (int)ceil(3 * sigma);
	double    sum    = 0;
	for (int k = -radius; k <= radius; ++k)
		sum += kernel[k + radius] = (float)exp(-0.5 * k * k / (sigma * sigma));
	for (int k = 0; k <= 2 * radius; ++k)
		kernel[k] = (float)(kernel[k] / sum);
	/* blur density into b along x, b into a along y, a into b along z */
	GridPass pass = { n, 0, 0, kernel, radius, amount, density, b, { NULL, NULL }, 0 };
	parallel_for(n, blur_plane, &pass);
	pass.axis = 1, pass.in = b, pass.out = a;
	parallel_for(n, blur_plane, &pass);
	pass.axis = 2, pass.in = a, pass.out = b;
	parallel_for(n, blur_plane, &pass);
	pass.in = b, pass.out = density;
	parallel_for(n, sharpen_plane, &pass);
}

/* Adds one axis's share of the ambient light at voxel q, once its depth toward that axis is known. exp(-m 0) is 1.
 * The first axis writes instead of adding, since the buffers are reused from frame to frame (and 0 + v is v, so the
 * result is the same). */
static void add_around(const GridPass* pass, size_t q) {
	const float depth = pass->out[q];
	for (int m = 0; m < 2; ++m) {
		const float share  = (float)((depth != 0.0f ? exp(-AROUND_STRENGTHS[m] * depth) : 1.0) / 6.0);
		pass->around[m][q] = pass->first ? share : pass->around[m][q] + share;
	}
}

/* Computes the optical depth toward pass->axis's end (pass->toward_end) of every voxel in plane `item` (an x plane
 * for axes y and z, a y plane for axis x), including half of the voxel's own, then its ambient light share. */
static void depth_plane(void* context, int item, int thread) {
	(void)thread;
	const GridPass* pass = context;
	const int       n    = pass->n;
	if (pass->axis == 2) {
		for (int y = 0; y < n; ++y) {
			double sum = 0;
			for (int s = 0; s < n; ++s) {
				const size_t q = grid_index(n, item, y, pass->toward_end > 0 ? n - 1 - s : s);
				pass->out[q]   = (float)(sum + 0.5 * pass->in[q]);
				sum += pass->in[q];
				add_around(pass, q);
			}
		}
		return;
	}
	double sums[2048];
	for (int z = 0; z < n; ++z)
		sums[z] = 0;
	for (int s = 0; s < n; ++s) {
		const int    i     = pass->toward_end > 0 ? n - 1 - s : s;
		const size_t first = pass->axis == 0 ? grid_index(n, i, item, 0) : grid_index(n, item, i, 0);
		for (int z = 0; z < n; ++z) {
			const size_t q = first + z;
			pass->out[q]   = (float)(sums[z] + 0.5 * pass->in[q]);
			sums[z] += pass->in[q];
			add_around(pass, q);
		}
	}
}

/* Computes per voxel the extinction (k density voxel), the optical depths toward the six axes (+x, -x, +y, -y, +z,
 * -z) and the ambient light. */
typedef struct VoxelTerms {
	float *extinction, *depth[6], *around[2];
} VoxelTerms;

typedef struct ExtinctionPass {
	const float* density;
	float*       extinction;
	int          n;
	double       k, voxel;
} ExtinctionPass;

static void extinction_plane(void* context, int x, int thread) {
	(void)thread;
	const ExtinctionPass* pass = context;
	const size_t          nn   = (size_t)pass->n * pass->n;
	for (size_t q = (size_t)x * nn; q < (size_t)(x + 1) * nn; ++q)
		pass->extinction[q] = (float)(pass->k * pass->density[q] * pass->voxel);
}

static void voxel_terms(const float* density, int n, double voxel, double k, VoxelTerms* terms) {
	ExtinctionPass extinction = { density, terms->extinction, n, k, voxel };
	parallel_for(n, extinction_plane, &extinction);
	for (int d = 0; d < 6; ++d) {
		GridPass pass = { n, d / 2, d % 2 ? -1 : 1, NULL, 0, 0, terms->extinction, terms->depth[d], { terms->around[0], terms->around[1] }, d == 0 };
		parallel_for(n, depth_plane, &pass);
	}
}

/* ---- Views: marches along grid lines ---- */

typedef struct LightMarch {
	int          n, camera;
	VoxelTerms   terms;
	double       origin_y, voxel;
	float*       out;
} LightMarch;

/* Marches one column of a camera's view lit from +X, giving its CAMERA_TERMS terms, indexed [picture right axis][z]. */
static void camera_column(void* context, int item, int thread) {
	(void)thread;
	const LightMarch* march = context;
	const int         n = march->n, right = item / n, z = item % n;
	double            sums[CAMERA_TERMS] = { 0 }, through = 1;
	for (int s = 0; s < n; ++s) {
		const size_t q       = march->camera == CAMERA_FRONT   ? grid_index(n, right, s, z)
							   : march->camera == CAMERA_RIGHT ? grid_index(n, n - 1 - s, right, z)
															   : grid_index(n, s, right, z);
		const double opacity = 1.0 - exp(-march->terms.extinction[q]), shown = through * opacity;
		if (shown > 0) {
			/* shadow strengths: one exp, squared for each stronger one */
			double shadow = exp(-WEAKEST_SHADOW * march->terms.depth[0][q]);
			for (int k = 0; k < 6; ++k, shadow *= shadow)
				sums[k] += shown * shadow;
			sums[6] += shown * march->terms.around[0][q], sums[7] += shown * march->terms.around[1][q];
		}
		through *= 1.0 - opacity;
		if (through < VIEW_OPAQUE)
			break;
	}
	float* out = march->out + (size_t)item * CAMERA_TERMS;
	for (int b = 0; b < CAMERA_TERMS; ++b)
		out[b] = (float)sums[b];
}

/* Marches one column of the front view (from -y), lit from each of the six-way axes. Also sums the depth moments
 * along the view (toward the viewer, world -y) while the ray isn't opaque: weight, mean and spread. */
static void front_column(void* context, int item, int thread) {
	(void)thread;
	const LightMarch* march = context;
	const int         n = march->n, x = item / n, z = item % n;
	double            sums[FRONT_TERMS] = { 0 }, through = 1, depth = 0;
	for (int s = 0; s < n; ++s) {
		const size_t q          = grid_index(n, x, s, z);
		const double extinction = march->terms.extinction[q], opacity = 1.0 - exp(-extinction), shown = through * opacity;
		depth += extinction;
		if (shown > 0) {
			for (int r = 0; r < 6; ++r) {
				double shadow = exp(-WEAKEST_SHADOW * march->terms.depth[RESPONSE_LIGHT_AXIS[r]][q]);
				for (int k = 0; k < 6; ++k, shadow *= shadow)
					sums[r * 6 + k] += shown * shadow;
			}
			sums[FRONT_AROUND] += shown * march->terms.around[0][q], sums[FRONT_AROUND + 1] += shown * march->terms.around[1][q];
		}
		if (extinction > 0 && depth < DEPTH_OPAQUE) {
			const double t = -(march->origin_y + s * march->voxel);
			sums[FRONT_MOMENTS] += extinction, sums[FRONT_MOMENTS + 1] += extinction * t;
			sums[FRONT_MOMENTS + 2] += extinction * t * t;
		}
		through *= 1.0 - opacity;
		if (through < VIEW_OPAQUE && depth >= DEPTH_OPAQUE)
			break;
	}
	float* out = march->out + (size_t)item * FRONT_TERMS;
	for (int b = 0; b < FRONT_TERMS; ++b)
		out[b] = (float)sums[b];
}

/* ---- Pictures ---- */

/* Resamples a view's columns (n x n x channels, [right][z]) with Catmull-Rom into a picture of `size` pixels over
 * `width` metres, centred at (centre_right, centre_up), with `samples`^2 samples per pixel. */
typedef struct ColumnResample {
	const float* columns;
	int          n, channels, right_sign, size, samples;
	double       width, centre_right, centre_up, origin_right, origin_up, voxel;
	float*       out; /* size x size x channels */
} ColumnResample;

static void resample_columns_row(void* context, int py, int thread) {
	(void)thread;
	const ColumnResample* r = context;
	const int             n = r->n, channels = r->channels, samples = r->samples, fine = r->size * samples;
	double                sums[64];
	for (int px = 0; px < r->size; ++px) {
		for (int c = 0; c < channels; ++c)
			sums[c] = 0;
		for (int sy = 0; sy < samples; ++sy)
			for (int sx = 0; sx < samples; ++sx) {
				const double up = ((fine / 2.0 - (py * samples + sy + 0.5)) * r->width / fine + r->centre_up - r->origin_up) / r->voxel;
				const double right = (((px * samples + sx + 0.5) - fine / 2.0) * r->width / fine * r->right_sign + r->centre_right -
									  r->origin_right) /
									 r->voxel;
				const int up0 = (int)floor(up), right0 = (int)floor(right);
				double    up_weights[4], right_weights[4];
				catmull_rom_weights(up - up0, up_weights), catmull_rom_weights(right - right0, right_weights);
				for (int a = 0; a < 4; ++a) {
					const int column_right = right0 - 1 + a;
					if (column_right < 0 || column_right >= n)
						continue;
					for (int b = 0; b < 4; ++b) {
						const int column_up = up0 - 1 + b;
						if (column_up < 0 || column_up >= n)
							continue;
						const float* column = r->columns + ((size_t)column_right * n + column_up) * channels;
						const double weight = right_weights[a] * up_weights[b];
						for (int c = 0; c < channels; ++c)
							sums[c] += weight * column[c];
					}
				}
			}
		float* out = r->out + ((size_t)py * r->size + px) * channels;
		for (int c = 0; c < channels; ++c)
			out[c] = (float)(sums[c] / (samples * samples));
	}
}

/* Resamples a camera picture (PICTURE_SIZE^2 x channels, `width` metres wide, centred at (centre_x, centre_z))
 * bilinearly at the flipbook's pixels: `size` pixels over 2 half metres, centred on the origin, with `samples`^2
 * samples per pixel. */
typedef struct PictureResample {
	const float* picture;
	int          channels, size, samples;
	double       width, centre_x, centre_z, half;
	float*       out;
} PictureResample;

static void resample_picture_row(void* context, int py, int thread) {
	(void)thread;
	const PictureResample* r = context;
	const int              channels = r->channels, samples = r->samples, fine = r->size * samples;
	double                 sums[16];
	for (int px = 0; px < r->size; ++px) {
		for (int c = 0; c < channels; ++c)
			sums[c] = 0;
		for (int sy = 0; sy < samples; ++sy)
			for (int sx = 0; sx < samples; ++sx) {
				const double x       = ((px * samples + sx + 0.5) / fine - 0.5) * 2 * r->half;
				const double z       = -((py * samples + sy + 0.5) / fine - 0.5) * 2 * r->half;
				const double picture_x = (x - r->centre_x) / r->width * PICTURE_SIZE + PICTURE_SIZE / 2.0 - 0.5;
				const double picture_y = PICTURE_SIZE / 2.0 - (z - r->centre_z) / r->width * PICTURE_SIZE - 0.5;
				const int    x0 = (int)floor(picture_x), y0 = (int)floor(picture_y);
				const double fx = picture_x - x0, fy = picture_y - y0;
				for (int k = 0; k < 4; ++k) {
					const int xx = x0 + (k & 1), yy = y0 + (k >> 1);
					if (xx < 0 || yy < 0 || xx >= PICTURE_SIZE || yy >= PICTURE_SIZE)
						continue;
					const double weight = ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fy : 1 - fy);
					const float* pixel  = r->picture + ((size_t)yy * PICTURE_SIZE + xx) * channels;
					for (int c = 0; c < channels; ++c)
						sums[c] += weight * pixel[c];
				}
			}
		float* out = r->out + ((size_t)py * r->size + px) * channels;
		for (int c = 0; c < channels; ++c)
			out[c] = (float)(sums[c] / (samples * samples));
	}
}

/* Box-filters a PICTURE_SIZE^2 x channels picture down to size x size. Returns the malloc'd result. */
static float* shrink_picture(const float* picture, int channels, int size) {
	const int step = PICTURE_SIZE / size;
	float*    out  = calloc((size_t)size * size * channels, sizeof(float));
	for (int y = 0; y < PICTURE_SIZE; ++y)
		for (int x = 0; x < PICTURE_SIZE; ++x)
			for (int c = 0; c < channels; ++c)
				out[((size_t)(y / step) * size + x / step) * channels + c] += picture[((size_t)y * PICTURE_SIZE + x) * channels + c];
	for (size_t i = 0; i < (size_t)size * size * channels; ++i)
		out[i] /= (float)(step * step);
	return out;
}

/* ---- Non-negative least squares on the normal equations G x = h (Lawson-Hanson), m <= MAX_TERMS ---- */

/* Solves G_PP z_P = h_P on the passive set P by Gaussian elimination with partial pivoting, with z = 0 outside P.
 * Returns the size of P, and its indices in passive_index. */
static int solve_passive(const double* G, const double* h, int m, const int* passive, double* z, int* passive_index) {
	double A[MAX_TERMS * MAX_TERMS], b[MAX_TERMS];
	int    k = 0;
	for (int i = 0; i < m; ++i)
		if (passive[i])
			passive_index[k++] = i;
	for (int i = 0; i < k; ++i) {
		for (int j = 0; j < k; ++j)
			A[i * k + j] = G[passive_index[i] * m + passive_index[j]] + (i == j ? 1e-12 * G[passive_index[i] * m + passive_index[i]] : 0);
		b[i] = h[passive_index[i]];
	}
	for (int c = 0; c < k; ++c) {
		int pivot = c;
		for (int r = c + 1; r < k; ++r)
			if (fabs(A[r * k + c]) > fabs(A[pivot * k + c]))
				pivot = r;
		for (int j = 0; j < k; ++j) {
			const double swap = A[c * k + j];
			A[c * k + j] = A[pivot * k + j], A[pivot * k + j] = swap;
		}
		const double swap = b[c];
		b[c] = b[pivot], b[pivot] = swap;
		for (int r = c + 1; r < k; ++r) {
			const double factor = A[r * k + c] / (A[c * k + c] != 0 ? A[c * k + c] : 1e-300);
			for (int j = c; j < k; ++j)
				A[r * k + j] -= factor * A[c * k + j];
			b[r] -= factor * b[c];
		}
	}
	for (int c = k - 1; c >= 0; --c) {
		double sum = b[c];
		for (int j = c + 1; j < k; ++j)
			sum -= A[c * k + j] * b[j];
		b[c] = sum / (A[c * k + c] != 0 ? A[c * k + c] : 1e-300);
	}
	for (int i = 0; i < m; ++i)
		z[i] = 0;
	for (int i = 0; i < k; ++i)
		z[passive_index[i]] = b[i];
	return k;
}

static void solve_nonnegative(const double* G, const double* h, int m, double* x) {
	int    passive[MAX_TERMS] = { 0 };
	double z[MAX_TERMS], gradient[MAX_TERMS];
	for (int i = 0; i < m; ++i)
		x[i] = 0;
	for (int outer = 0; outer < 3 * m + 10; ++outer) {
		/* the term with the largest gradient joins the passive set */
		int best = -1;
		for (int i = 0; i < m; ++i) {
			gradient[i] = h[i];
			for (int j = 0; j < m; ++j)
				gradient[i] -= G[i * m + j] * x[j];
			if (!passive[i] && gradient[i] > 1e-12 * (fabs(h[i]) + 1e-30) && (best < 0 || gradient[i] > gradient[best]))
				best = i;
		}
		if (best < 0)
			break;
		passive[best] = 1;
		for (int inner = 0; inner < 3 * m + 10; ++inner) {
			int       passive_index[MAX_TERMS];
			const int k        = solve_passive(G, h, m, passive, z, passive_index);
			int       positive = 1;
			for (int i = 0; i < k; ++i)
				if (z[passive_index[i]] <= 0)
					positive = 0;
			if (positive) {
				for (int i = 0; i < m; ++i)
					x[i] = z[i];
				break;
			}
			/* step toward z as far as all passive terms stay positive, and drop those that reach 0 */
			double alpha = 1;
			for (int i = 0; i < k; ++i) {
				const int j = passive_index[i];
				if (z[j] <= 0) {
					const double a = x[j] / (x[j] - z[j] + 1e-300);
					if (a < alpha)
						alpha = a;
				}
			}
			for (int i = 0; i < m; ++i) {
				x[i] += alpha * (z[i] - x[i]);
				if (passive[i] && x[i] <= 1e-15)
					passive[i] = 0, x[i] = 0;
			}
		}
	}
}

/* ---- Solve of one camera angle ---- */

/* Channels per pixel of a solve picture at SOLVE_SIZE: the camera terms, then fire (RGB), light (RGB), alpha, Six
 * Point for +X, and albedo divided by alpha. */
enum {
	SOLVE_FIRE      = CAMERA_TERMS,
	SOLVE_LIGHT     = CAMERA_TERMS + 3,
	SOLVE_ALPHA     = CAMERA_TERMS + 6,
	SOLVE_SIX_POINT = CAMERA_TERMS + 7,
	SOLVE_ALBEDO    = CAMERA_TERMS + 8,
	SOLVE_CHANNELS  = CAMERA_TERMS + 9
};

/* Normal equations of one angle. */
typedef struct AngleEquations {
	double brightness_matrix[MAX_TERMS * MAX_TERMS], brightness_target[MAX_TERMS]; /* over all pixels */
	double colour_matrix[MAX_TERMS * MAX_TERMS], colour_target[3][MAX_TERMS];      /* over pixels with weak fire */
	double tint[3], albedo_scale, median_light;
} AngleEquations;

static int compare_doubles(const void* a, const void* b) {
	const double x = *(const double*)a, y = *(const double*)b;
	return x < y ? -1 : x > y;
}

static double luminance_of(const float* rgb) {
	return LUMINANCE[0] * rgb[0] + LUMINANCE[1] * rgb[1] + LUMINANCE[2] * rgb[2];
}

/* Computes the median light of the pixels with smoke. Returns 0 if fewer than 200 pixels have smoke. */
static int angle_median_light(const float* picture, AngleEquations* equations) {
	const size_t pixels = (size_t)SOLVE_SIZE * SOLVE_SIZE;
	double*      lights = malloc(sizeof(double) * pixels);
	size_t       lit    = 0;
	for (size_t q = 0; q < pixels; ++q) {
		const float* p = picture + q * SOLVE_CHANNELS;
		if (p[SOLVE_ALPHA] > 0.05f)
			lights[lit++] = luminance_of(p + SOLVE_LIGHT);
	}
	if (lit < 200) {
		free(lights);
		return 0;
	}
	qsort(lights, lit, sizeof(double), compare_doubles);
	equations->median_light = fmax(lights[lit / 2], 1e-6);
	free(lights);
	return 1;
}

/* Builds one camera's equations, with its albedo divided by `albedo_scale`: the brightness over all pixels, with
 * less weight on pixels with brighter fire, and the colour over pixels with weak fire (under 0.3 times the frame's
 * median light). Returns 0 without enough smoke (200 pixels at SOLVE_SIZE). */
static int angle_equations(const float* picture, double albedo_scale, AngleEquations* equations) {
	memset(equations, 0, sizeof *equations);
	equations->albedo_scale = albedo_scale;
	if (!angle_median_light(picture, equations))
		return 0;
	const double median = equations->median_light;
	const int    m      = LIGHT_TERMS;
	double       row[MAX_TERMS], tint_sum[3] = { 0, 0, 0 }, tint_light = 0;
	for (size_t q = 0; q < (size_t)SOLVE_SIZE * SOLVE_SIZE; ++q) {
		const float* p = picture + q * SOLVE_CHANNELS;
		if (p[SOLVE_ALPHA] <= 0.05f)
			continue;
		const double fire = luminance_of(p + SOLVE_FIRE), light = luminance_of(p + SOLVE_LIGHT);
		const double weight = 1.0 / ((0.05 * median) * (0.05 * median) + (0.02 * fire) * (0.02 * fire));
		const double albedo = p[SOLVE_ALBEDO] / albedo_scale;
		for (int j = 0; j < CAMERA_TERMS; ++j)
			row[j] = p[j] * albedo;
		row[CAMERA_TERMS] = p[SOLVE_SIX_POINT] * albedo;
		for (int i = 0; i < m; ++i) {
			equations->brightness_target[i] += weight * row[i] * light;
			for (int j = 0; j < m; ++j)
				equations->brightness_matrix[i * m + j] += weight * row[i] * row[j];
		}
		if (!(fire < 0.3 * median))
			continue;
		for (int c = 0; c < 3; ++c)
			tint_sum[c] += p[SOLVE_LIGHT + c];
		tint_light += light;
		for (int i = 0; i < m; ++i) {
			for (int c = 0; c < 3; ++c)
				equations->colour_target[c][i] += weight * row[i] * p[SOLVE_LIGHT + c];
			for (int j = 0; j < m; ++j)
				equations->colour_matrix[i * m + j] += weight * row[i] * row[j];
		}
	}
	for (int c = 0; c < 3; ++c)
		equations->tint[c] = tint_light > 0 ? tint_sum[c] / tint_light : 1.0;
	return 1;
}

/* Computes an angle's errors with these weights: sum |L - light| / sum L, and the mean colour error where the fire is
 * weak. */
static void angle_errors(const float* picture, const AngleEquations* equations, const double* brightness,
						 const double (*colour)[LIGHT_TERMS], double* error, double* colour_error) {
	const double median = equations->median_light, albedo_scale = equations->albedo_scale;
	double       missed = 0, total = 0, colour_gap = 0;
	size_t       coloured = 0;
	for (size_t q = 0; q < (size_t)SOLVE_SIZE * SOLVE_SIZE; ++q) {
		const float* p = picture + q * SOLVE_CHANNELS;
		if (p[SOLVE_ALPHA] <= 0.05f)
			continue;
		const double fire = luminance_of(p + SOLVE_FIRE), light = luminance_of(p + SOLVE_LIGHT);
		const double albedo = p[SOLVE_ALBEDO] / albedo_scale;
		double       model = 0, model_rgb[3] = { 0, 0, 0 };
		for (int j = 0; j < LIGHT_TERMS; ++j) {
			const double term = (j < CAMERA_TERMS ? p[j] : p[SOLVE_SIX_POINT]) * albedo;
			model += brightness[j] * term;
			for (int c = 0; c < 3; ++c)
				model_rgb[c] += colour[c][j] * term;
		}
		missed += fabs(light - model), total += light;
		const double model_light = LUMINANCE[0] * model_rgb[0] + LUMINANCE[1] * model_rgb[1] + LUMINANCE[2] * model_rgb[2];
		if (fire < 0.3 * median && light > 0.1 * median && model_light > 0)
			colour_gap += 0.5 * (fabs(model_rgb[0] / model_light - p[SOLVE_LIGHT] / light) +
								 fabs(model_rgb[2] / model_light - p[SOLVE_LIGHT + 2] / light)),
				++coloured;
	}
	*error        = total > 0 ? missed / total : 0;
	*colour_error = coloured ? colour_gap / coloured : 0;
}

/* Solves an angle's weights: first the brightness, then the colour per channel. Each colour weight is pulled toward
 * the frame's overall colour (the brightness weight times the tint where the fire is weak), with a strength of
 * COLOUR_PULL times the term's weight over all pixels. */
static void solve_angle(const AngleEquations* equations, double brightness[LIGHT_TERMS], double colour[3][LIGHT_TERMS]) {
	const int m = LIGHT_TERMS;
	solve_nonnegative(equations->brightness_matrix, equations->brightness_target, m, brightness);
	for (int c = 0; c < 3; ++c) {
		double G[MAX_TERMS * MAX_TERMS], h[MAX_TERMS];
		for (int i = 0; i < m; ++i) {
			const double pull = COLOUR_PULL * equations->brightness_matrix[i * m + i];
			for (int j = 0; j < m; ++j)
				G[i * m + j] = equations->colour_matrix[i * m + j];
			G[i * m + i] += pull;
			h[i] = equations->colour_target[c][i] + pull * brightness[i] * equations->tint[c];
		}
		solve_nonnegative(G, h, m, colour[c]);
	}
}

/* ---- Frame buffers ---- */

/* Buffers reused from one frame to the next: 11 grids of n^3 floats (3.2 GB at 416^3) and the pictures. Allocating
 * them for every frame costs the time to release the memory and clear it again. */
struct SixwayLightBuffers {
	int        n, pixels;
	float*     scratch[2]; /* sharpening scratch grids */
	VoxelTerms terms;
	float*     columns;        /* n^2 x FRONT_TERMS: view columns */
	float*     front_sums;     /* n^2: density summed along the front view */
	float*     front_columns;  /* PICTURE_SIZE^2: those sums resampled at the front camera's pixels */
	float*     solve_picture;  /* PICTURE_SIZE^2 x SOLVE_CHANNELS */
	float*     camera_terms;   /* PICTURE_SIZE^2 x CAMERA_TERMS */
	float*     front_passes;   /* PICTURE_SIZE^2 x 11: front camera fire, alpha, albedo and Six Point */
	float*     front_view;     /* pixels^2 x FRONT_TERMS */
	float*     front_resample; /* pixels^2 x 11 */
};

static void free_buffers(SixwayLightBuffers* b) {
	if (!b)
		return;
	free(b->scratch[0]), free(b->scratch[1]), free(b->terms.extinction), free(b->terms.around[0]), free(b->terms.around[1]);
	for (int d = 0; d < 6; ++d)
		free(b->terms.depth[d]);
	free(b->columns), free(b->front_sums), free(b->front_columns), free(b->solve_picture), free(b->camera_terms);
	free(b->front_passes), free(b->front_view), free(b->front_resample);
	free(b);
}

static SixwayLightBuffers* buffers_for(SixwayLight* light, int n, int pixels) {
	SixwayLightBuffers* b = light->buffers;
	if (b && b->n == n && b->pixels == pixels)
		return b;
	free_buffers(b);
	b                 = calloc(1, sizeof *b);
	const size_t grid = (size_t)n * n * n * sizeof(float), picture = (size_t)PICTURE_SIZE * PICTURE_SIZE * sizeof(float);
	b->n = n, b->pixels = pixels;
	b->scratch[0] = malloc(grid), b->scratch[1] = malloc(grid);
	b->terms.extinction = malloc(grid), b->terms.around[0] = malloc(grid), b->terms.around[1] = malloc(grid);
	for (int d = 0; d < 6; ++d)
		b->terms.depth[d] = malloc(grid);
	b->columns        = malloc(sizeof(float) * (size_t)n * n * FRONT_TERMS);
	b->front_sums     = malloc(sizeof(float) * (size_t)n * n);
	b->front_columns  = malloc(picture);
	b->solve_picture  = malloc(picture * SOLVE_CHANNELS);
	b->camera_terms   = malloc(picture * CAMERA_TERMS);
	b->front_passes   = malloc(picture * 11);
	b->front_view     = malloc(sizeof(float) * (size_t)pixels * pixels * FRONT_TERMS);
	b->front_resample = malloc(sizeof(float) * (size_t)pixels * pixels * 11);
	light->buffers    = b;
	return b;
}

void sixway_light_free(SixwayLight* light) {
	free_buffers(light->buffers);
	light->buffers = NULL;
}

/* ---- Camera pictures ---- */

typedef struct CameraPictures {
	const SixwayExport* export;
	int                 frame;
	float*              channel[CAMERAS][14];
	int                 has_albedo[CAMERAS], ok[CAMERAS];
	char                err[CAMERAS][512];
} CameraPictures;

static void read_camera(void* context, int camera, int thread) {
	(void)thread;
	CameraPictures* pictures = context;
	char            path[1200];
	int             width = 0, height = 0;
	snprintf(path, sizeof path, "%s/%s/%s%d.exr", pictures->export->dir, CAMERA_FOLDERS[camera], pictures->export->prefix,
			 pictures->frame);
	const int wanted = camera == CAMERA_FRONT ? 14 : 9;
	float**   out    = pictures->channel[camera];
	char*     err    = pictures->err[camera];
	int       ok     = exr_read_channels(path, wanted, CAMERA_CHANNELS, &width, &height, out, err, sizeof pictures->err[camera]);
	pictures->has_albedo[camera] = ok;
	if (!ok && camera != CAMERA_FRONT) /* side camera without Albedo */
		ok = exr_read_channels(path, 8, CAMERA_CHANNELS, &width, &height, out, err, sizeof pictures->err[camera]);
	if (ok && (width != PICTURE_SIZE || height != PICTURE_SIZE)) {
		snprintf(err, sizeof pictures->err[camera], "%s: the pictures must be %d x %d pixels", path, PICTURE_SIZE, PICTURE_SIZE);
		ok = 0;
	}
	pictures->ok[camera] = ok;
	if (ok)
		for (int c = 0; c < (pictures->has_albedo[camera] ? wanted : 8); ++c)
			for (size_t q = 0; q < (size_t)PICTURE_SIZE * PICTURE_SIZE; ++q)
				out[c][q] = finite_or_zero(out[c][q]);
}

static void free_cameras(CameraPictures* pictures) {
	for (int camera = 0; camera < CAMERAS; ++camera)
		for (int c = 0; c < 14; ++c)
			free(pictures->channel[camera][c]);
}

int sixway_albedo_scales(const SixwayExport* export, const int* frames, int count, SixwayLight* light) {
	double albedo_sum[CAMERAS] = { 0, 0, 0 }, alpha_sum[CAMERAS] = { 0, 0, 0 };
	for (int i = 0; i < count; ++i) {
		CameraPictures pictures;
		memset(&pictures, 0, sizeof pictures);
		pictures.export = export, pictures.frame = frames[i];
		parallel_for(CAMERAS, read_camera, &pictures);
		for (int camera = 0; camera < CAMERAS; ++camera) {
			const char* problem = !pictures.ok[camera] ? pictures.err[camera]
								: i > 0 && pictures.has_albedo[camera] != light->has_albedo[camera]
									? "the cameras' Albedo passes differ from one calibration frame to the next"
									: NULL;
			if (problem) {
				fprintf(stderr, "%s\n", problem);
				free_cameras(&pictures);
				return 0;
			}
			light->has_albedo[camera] = pictures.has_albedo[camera];
			if (!light->has_albedo[camera])
				continue;
			const float *alpha = pictures.channel[camera][CHANNEL_ALPHA], *albedo = pictures.channel[camera][CHANNEL_ALBEDO];
			for (size_t q = 0; q < (size_t)PICTURE_SIZE * PICTURE_SIZE; ++q)
				if (alpha[q] > 0.05f)
					albedo_sum[camera] += albedo[q], alpha_sum[camera] += alpha[q];
		}
		free_cameras(&pictures);
	}
	printf("ALBEDO scales:");
	for (int camera = 0; camera < CAMERAS; ++camera) {
		if (!light->has_albedo[camera]) {
			light->albedo_scale[camera] = 1;
			printf(" %s none (no Albedo pass)", CAMERA_FOLDERS[camera]);
			continue;
		}
		if (!(albedo_sum[camera] > 0 && alpha_sum[camera] > 0)) {
			printf("\n");
			fprintf(stderr, "%s: the Albedo pass is empty where there is smoke on the calibration frames\n", CAMERA_FOLDERS[camera]);
			return 0;
		}
		light->albedo_scale[camera] = albedo_sum[camera] / alpha_sum[camera];
		printf(" %s %.6f", CAMERA_FOLDERS[camera], light->albedo_scale[camera]);
	}
	printf("\n");
	fflush(stdout);
	return 1;
}

/* Returns whether smoke touches the edge of any camera picture: alpha over 0.02 in its two outer rows or columns. */
static int smoke_at_edge(const CameraPictures* pictures) {
	for (int camera = 0; camera < CAMERAS; ++camera) {
		const float* alpha = pictures->channel[camera][CHANNEL_ALPHA];
		for (int i = 0; i < PICTURE_SIZE; ++i)
			for (int e = 0; e < 2; ++e)
				if (alpha[(size_t)e * PICTURE_SIZE + i] > 0.02f || alpha[(size_t)(PICTURE_SIZE - 1 - e) * PICTURE_SIZE + i] > 0.02f ||
					alpha[(size_t)i * PICTURE_SIZE + e] > 0.02f || alpha[(size_t)i * PICTURE_SIZE + PICTURE_SIZE - 1 - e] > 0.02f)
					return 1;
	}
	return 0;
}

/* ---- Extinction, from the front camera's alpha ---- */

/* Resamples the density summed along the front view (sums[x][z]) bilinearly at the front camera's pixels (out). */
typedef struct FrontColumns {
	const float* density;
	int          n;
	double       voxel;
	float*       sums;
	double       width, centre[2], origin[2]; /* picture width and centre, and grid origin, along x and z */
	float*       out;
} FrontColumns;

static void sum_front_plane(void* context, int x, int thread) {
	(void)thread;
	const FrontColumns* front = context;
	const int           n     = front->n;
	float*              sums  = front->sums + (size_t)x * n;
	for (int y = 0; y < n; ++y)
		for (int z = 0; z < n; ++z)
			sums[z] += front->density[grid_index(n, x, y, z)] * (float)front->voxel;
}

static void front_columns_row(void* context, int py, int thread) {
	(void)thread;
	const FrontColumns* front = context;
	const int           n     = front->n;
	const double        width = front->width, voxel = front->voxel;
	for (int px = 0; px < PICTURE_SIZE; ++px) {
		const double gx = (((px + 0.5) - PICTURE_SIZE / 2.0) * width / PICTURE_SIZE + front->centre[0] - front->origin[0]) / voxel;
		const double gz = ((PICTURE_SIZE / 2.0 - (py + 0.5)) * width / PICTURE_SIZE + front->centre[1] - front->origin[1]) / voxel;
		const int    x0 = (int)floor(gx), z0 = (int)floor(gz);
		const double fx = gx - x0, fz = gz - z0;
		double       value = 0;
		for (int k = 0; k < 4; ++k) {
			const int xx = x0 + (k & 1), zz = z0 + (k >> 1);
			if (xx >= 0 && zz >= 0 && xx < n && zz < n)
				value += ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fz : 1 - fz) * front->sums[(size_t)xx * n + zz];
		}
		front->out[(size_t)py * PICTURE_SIZE + px] = (float)value;
	}
}

/* Fits k to the front camera's alpha, and reports how well the opacity then matches it (the correlation over pixels
 * where either has smoke). */
static void measure_extinction(const SixwayGrid* grid, const SixwayCalibration* calibration, const float* alpha,
							   SixwayLightBuffers* buffers, SixwayFrameReport* report) {
	const int n = grid->n;
	memset(buffers->front_sums, 0, sizeof(float) * (size_t)n * n);
	FrontColumns front = { grid->density, n, grid->voxel, buffers->front_sums, calibration->width,
						   { calibration->centre[0], calibration->centre[2] }, { grid->origin[0], grid->origin[2] },
						   buffers->front_columns };
	parallel_for(n, sum_front_plane, &front);
	parallel_for(PICTURE_SIZE, front_columns_row, &front);
	const float* columns = buffers->front_columns;
	sixway_fit_extinction(columns, alpha, (size_t)PICTURE_SIZE * PICTURE_SIZE, &report->k);
	double sum_o = 0, sum_a = 0, sum_oo = 0, sum_aa = 0, sum_oa = 0;
	size_t count = 0;
	for (size_t q = 0; q < (size_t)PICTURE_SIZE * PICTURE_SIZE; ++q) {
		const double opacity = 1 - exp(-report->k * columns[q]), a = alpha[q];
		if (opacity > 0.01 || a > 0.01)
			sum_o += opacity, sum_a += a, sum_oo += opacity * opacity, sum_aa += a * a, sum_oa += opacity * a, ++count;
	}
	if (count > 1) {
		const double variance_o = sum_oo - sum_o * sum_o / count, variance_a = sum_aa - sum_a * sum_a / count;
		report->alpha_match = variance_o > 0 && variance_a > 0 ? (sum_oa - sum_o * sum_a / count) / sqrt(variance_o * variance_a) : 0;
	}
}

/* ---- Frame ---- */

/* Builds a camera's solve picture: the view terms resampled at its pixels, next to its passes. */
static void camera_solve_picture(const CameraPictures* pictures, int camera, const LightMarch* march, const SixwayGrid* grid,
								 const SixwayCalibration* calibration, SixwayLightBuffers* buffers) {
	const int      n          = grid->n;
	const int      right_axis = CAMERA_RIGHT_AXIS[camera];
	ColumnResample resample   = { buffers->columns,
								  n,
								  CAMERA_TERMS,
								  CAMERA_RIGHT_SIGN[camera],
								  PICTURE_SIZE,
								  1,
								  calibration->width,
								  calibration->centre[right_axis],
								  calibration->centre[2],
								  grid->origin[right_axis],
								  grid->origin[2],
								  grid->voxel,
								  buffers->camera_terms };
	parallel_for(n * n, camera_column, (void*)march);
	parallel_for(PICTURE_SIZE, resample_columns_row, &resample);
	float* const* channel = pictures->channel[camera];
	for (size_t q = 0; q < (size_t)PICTURE_SIZE * PICTURE_SIZE; ++q) {
		float* out = buffers->solve_picture + q * SOLVE_CHANNELS;
		for (int j = 0; j < CAMERA_TERMS; ++j)
			out[j] = buffers->camera_terms[q * CAMERA_TERMS + j];
		for (int c = 0; c < 3; ++c) {
			out[SOLVE_FIRE + c]  = channel[CHANNEL_EMISSIVE + c][q];
			out[SOLVE_LIGHT + c] = channel[CHANNEL_RENDER_ALL + c][q] - channel[CHANNEL_EMISSIVE + c][q];
		}
		out[SOLVE_ALPHA] = channel[CHANNEL_ALPHA][q], out[SOLVE_SIX_POINT] = channel[CHANNEL_SIX_POINT_X][q];
		out[SOLVE_ALBEDO] = !pictures->has_albedo[camera]       ? 1.0f
							: channel[CHANNEL_ALPHA][q] > 1e-3f ? channel[CHANNEL_ALBEDO][q] / channel[CHANNEL_ALPHA][q]
																: 0.0f;
	}
}

/* Solves the angle of each camera that has enough smoke, with the camera's albedo scale. */
static void solve_cameras(const CameraPictures* pictures, LightMarch* march, const SixwayGrid* grid,
						  const SixwayCalibration* calibration, SixwayLightBuffers* buffers, SixwayLight* light,
						  SixwayFrameReport* report) {
	for (int camera = 0; camera < CAMERAS; ++camera) {
		march->camera = camera, march->out = buffers->columns;
		camera_solve_picture(pictures, camera, march, grid, calibration, buffers);
		float*         picture = shrink_picture(buffers->solve_picture, SOLVE_CHANNELS, SOLVE_SIZE);
		AngleEquations equations;
		if (angle_equations(picture, light->albedo_scale[camera], &equations)) {
			solve_angle(&equations, light->brightness[camera], light->colour[camera]);
			memcpy(light->tint[camera], equations.tint, sizeof equations.tint);
			light->solved[camera] = 1;
			angle_errors(picture, &equations, light->brightness[camera], (const double(*)[LIGHT_TERMS])light->colour[camera],
						 &report->error[camera], &report->colour_error[camera]);
		} else
			report->error[camera] = report->colour_error[camera] = -1;
		free(picture);
	}
}

/* Resamples the front camera's passes at the flipbook's pixels: fire (RGB), alpha, albedo and the six Six Point
 * channels. */
static void front_passes(const CameraPictures* pictures, const SixwayCalibration* calibration, const SixwayPictures* flipbook,
						 SixwayLightBuffers* buffers) {
	float* const* channel = pictures->channel[CAMERA_FRONT];
	for (size_t q = 0; q < (size_t)PICTURE_SIZE * PICTURE_SIZE; ++q) {
		float* out = buffers->front_passes + q * 11;
		out[0] = channel[CHANNEL_EMISSIVE][q], out[1] = channel[CHANNEL_EMISSIVE + 1][q], out[2] = channel[CHANNEL_EMISSIVE + 2][q];
		out[3] = channel[CHANNEL_ALPHA][q], out[4] = channel[CHANNEL_ALBEDO][q];
		for (int r = 0; r < 6; ++r)
			out[5 + r] = channel[RESPONSE_SIX_POINT[r]][q];
	}
	const double    pixel_m  = 2 * flipbook->half / flipbook->pixels;
	const int       samples  = (int)fmax(1.0, ceil(pixel_m / (calibration->width / PICTURE_SIZE)));
	PictureResample resample = { buffers->front_passes, 11, flipbook->pixels, samples, calibration->width, calibration->centre[0],
								 calibration->centre[2], flipbook->half, buffers->front_resample };
	parallel_for(flipbook->pixels, resample_picture_row, &resample);
}

/* Renders the front view and resamples it at the flipbook's pixels. */
static void front_view(LightMarch* march, const SixwayGrid* grid, const SixwayPictures* flipbook, SixwayLightBuffers* buffers) {
	march->out = buffers->columns;
	parallel_for(grid->n * grid->n, front_column, march);
	const double   pixel_m  = 2 * flipbook->half / flipbook->pixels;
	const int      samples  = (int)fmax(1.0, ceil(pixel_m / grid->voxel));
	ColumnResample resample = { buffers->columns, grid->n,         FRONT_TERMS, 1, flipbook->pixels, samples, 2 * flipbook->half, 0, 0,
								grid->origin[0],  grid->origin[2], grid->voxel, buffers->front_view };
	parallel_for(flipbook->pixels, resample_columns_row, &resample);
}

/* Computes one pixel's maps from the front view terms and the front camera passes, using each angle's weights. Each
 * angle's weights get the front camera's albedo over the scale they were solved with: their camera's, or for a side
 * camera without an Albedo pass, whose solves took the albedo as 1, the front camera's. */
static void pixel_maps(const float* view, const float* passes, const SixwayLight* light, double light_scale, float* maps) {
	const double alpha = passes[3], smoke_brightness = alpha > 1e-3 ? passes[4] / alpha : 0.0;
	maps[MAP_FIRE] = passes[0], maps[MAP_FIRE + 1] = passes[1], maps[MAP_FIRE + 2] = passes[2];
	for (int r = 0; r < 6; ++r) {
		const int    angle  = RESPONSE_ANGLE[r];
		const double albedo = smoke_brightness / light->albedo_scale[light->has_albedo[angle] ? angle : CAMERA_FRONT];
		double       brightness = 0, rgb[3] = { 0, 0, 0 };
		for (int j = 0; j < LIGHT_TERMS; ++j) {
			const double term = (j < 6 ? view[r * 6 + j] : j < CAMERA_TERMS ? view[FRONT_AROUND + j - 6] : passes[5 + r]) * albedo;
			brightness += light->brightness[angle][j] * term;
			for (int c = 0; c < 3; ++c)
				rgb[c] += light->colour[angle][c][j] * term;
		}
		const double rgb_light = LUMINANCE[0] * rgb[0] + LUMINANCE[1] * rgb[1] + LUMINANCE[2] * rgb[2];
		for (int c = 0; c < 3; ++c)
			maps[MAP_LIGHT + r * 3 + c] = (float)(fmax(brightness, 0.0) * light_scale * (rgb_light > 0 ? rgb[c] / rgb_light : light->tint[angle][c]));
	}
	maps[MAP_ALBEDO] = passes[4], maps[MAP_ALPHA] = (float)alpha;
	maps[MAP_DEPTH_START] = maps[MAP_DEPTH_END] = 0.0f;
	const double weight = view[FRONT_MOMENTS];
	if (weight > 1e-4) {
		/* depth range of a uniform slab with the same mean and spread of optical depth, as in the volume march */
		const double mean = view[FRONT_MOMENTS + 1] / weight;
		const double half = sqrt(fmax(view[FRONT_MOMENTS + 2] / weight - mean * mean, 0.0)) * 1.7320508;
		maps[MAP_DEPTH_START] = (float)(mean + half), maps[MAP_DEPTH_END] = (float)(mean - half);
	}
}

int sixway_light_frame(const SixwayExport* export, const SixwayCalibration* calibration, SixwayLight* light, int frame,
					   const SixwayGrid* grid, const SixwayPictures* flipbook, float* maps, double cast[3],
					   SixwayFrameReport* report) {
	memset(report, 0, sizeof *report);
	const int           n       = grid->n;
	SixwayLightBuffers* buffers = buffers_for(light, n, flipbook->pixels);
	sharpen_grid(grid->density, n, calibration->sharpening, 0.5, buffers->scratch[0], buffers->scratch[1]);
	CameraPictures pictures;
	memset(&pictures, 0, sizeof pictures);
	pictures.export = export, pictures.frame = frame;
	parallel_for(CAMERAS, read_camera, &pictures);
	for (int camera = 0; camera < CAMERAS; ++camera)
		if (!pictures.ok[camera]) {
			fprintf(stderr, "%s\n", pictures.err[camera]);
			free_cameras(&pictures);
			return 0;
		}
	for (int camera = 0; camera < CAMERAS; ++camera)
		if (pictures.has_albedo[camera] != light->has_albedo[camera]) {
			fprintf(stderr, "frame %d: %s %s an Albedo pass, unlike on the calibration frames\n", frame, CAMERA_FOLDERS[camera],
					pictures.has_albedo[camera] ? "has" : "has no");
			free_cameras(&pictures);
			return 0;
		}
	report->edge = smoke_at_edge(&pictures);
	measure_extinction(grid, calibration, pictures.channel[CAMERA_FRONT][CHANNEL_ALPHA], buffers, report);
	voxel_terms(grid->density, n, grid->voxel, report->k, &buffers->terms);
	LightMarch march = { n, 0, buffers->terms, grid->origin[1], grid->voxel, NULL };
	solve_cameras(&pictures, &march, grid, calibration, buffers, light, report);
	const int all_solved = light->solved[0] && light->solved[1] && light->solved[2];
	if (!maps || !all_solved) {
		/* only solving the first frames' weights, or not enough smoke yet */
		free_cameras(&pictures);
		if (!all_solved && maps)
			fprintf(stderr, "frame %d: too little smoke to solve the light, and no earlier frame was solved\n", frame);
		return all_solved ? 1 : maps ? 0 : 2;
	}
	front_view(&march, grid, flipbook, buffers);
	front_passes(&pictures, calibration, flipbook, buffers);
	const double light_scale = export->light_intensity > 0 ? 100.0 / export->light_intensity : 1.0;
	for (size_t p = 0; p < (size_t)flipbook->pixels * flipbook->pixels; ++p)
		pixel_maps(buffers->front_view + p * FRONT_TERMS, buffers->front_resample + p * 11, light, light_scale,
				   maps + p * MAP_CHANNELS);
	/* cast light: the fire summed over the front picture, times the pixel area */
	cast[0] = cast[1] = cast[2] = 0;
	const double area = (calibration->width / PICTURE_SIZE) * (calibration->width / PICTURE_SIZE);
	for (size_t q = 0; q < (size_t)PICTURE_SIZE * PICTURE_SIZE; ++q)
		for (int c = 0; c < 3; ++c)
			cast[c] += pictures.channel[CAMERA_FRONT][CHANNEL_EMISSIVE + c][q] * area;
	free_cameras(&pictures);
	return 1;
}

/* ---- Rotation to six-way axes ---- */

typedef struct ViewTurn {
	const float* in;
	int          n, channels;
	float*       out;
} ViewTurn;

/* Rotates plane x in 32 x 32 tiles (y, z), so both reads and writes stay in the cache. */
static void turn_plane(void* context, int x, int thread) {
	(void)thread;
	const ViewTurn* turn = context;
	const int       n = turn->n, channels = turn->channels;
	for (int y0 = 0; y0 < n; y0 += 32)
		for (int z0 = 0; z0 < n; z0 += 32)
			for (int z = z0; z < z0 + 32 && z < n; ++z)
				for (int y = y0; y < y0 + 32 && y < n; ++y) {
					const float* in  = turn->in + grid_index(n, x, y, z) * channels;
					float*       out = turn->out + grid_index(n, x, z, n - 1 - y) * channels;
					if (channels == 3)
						out[0] = in[0], out[1] = in[2], out[2] = -in[1];
					else
						out[0] = in[0];
				}
}

void sixway_turn_to_view(const float* in, int n, int channels, float* out) {
	ViewTurn turn = { in, n, channels, out };
	parallel_for(n, turn_plane, &turn);
}
