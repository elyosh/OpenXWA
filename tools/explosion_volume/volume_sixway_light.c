/*
 * The six-way flipbook's maps from an EmberGen export made to the recipe in modding/explosions.md (see
 * volume_sixway_light.h). The export has three level orthographic cameras: cam_front (yaw 0, the flipbook's view, lit
 * from the side by the light at +X), cam_right (yaw 90, front-lit) and cam_left (yaw -90, backlit), with Render All,
 * Emissive + Scattering, Albedo and Six Point (world space) in HDR EXR at 1024 px, and a VDB with the density.
 *
 * Per frame:
 *   - the density is sharpened as EmberGen's raymarch sharpening was measured (six_light_calibrate), and k is
 *     measured from the front camera's alpha;
 *   - each voxel's optical depth toward each of the six axes, and the light from all around: exp(-m tau) averaged
 *     over the six, for m = 0.25 and 1;
 *   - for each camera, its view of the smoke lit from +X: 6 shadow strengths (exp(-s tau), s = 1/16 to 2) and the 2
 *     all-round terms, each weighted by what the voxel shows (its opacity times the transmittance in front of it),
 *     plus EmberGen's Six Point channel for +X, all times the smoke's brightness (the Albedo pass over the alpha);
 *     their weights are solved against EmberGen's light (Render All minus Emissive + Scattering): the brightness over
 *     all the pixels, each counting less the brighter its fire (the two passes hold slightly different fire), the
 *     colour per channel over the pixels whose fire is weak, each weight pulled toward the frame's single colour so
 *     a term those pixels don't constrain keeps it;
 *   - the front view lit from each of the six-way's axes with the weights of its angle: the four side lights the
 *     front camera's, the light from the viewer's side the right camera's, the light from behind the left camera's.
 * The views march along the grid's lines, one sample per voxel, and are read at the pictures' pixels with cubic
 * (Catmull-Rom) interpolation.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "exr_read.h"
#include "vdb_read.h"
#include "volume_common.h"
#include "volume_model.h"
#include "volume_sixway_light.h"

#define PIC 1024 /* EmberGen's pictures */
#define FIT 256  /* the solves' pictures */
#define CP 512   /* the calibration's pictures */
#define NV 8     /* a view's VDB terms: 6 shadow strengths, 2 all-round */
#define NVIEW (6 * 6 + 2 + 3) /* the front view: 6 lights x 6 strengths, 2 all-round, the depth's 3 moments */
#define MAXT 12
/* how strongly each colour weight is pulled toward the frame's single colour, against the term's weight over all the
 * pixels (0.01: measured on game_explosion_1-AM and aerial_explosion_1_002) */
#define COLOUR_PULL 0.01

static const double OCC_M[2] = { 0.25, 1.0 };
static const char*  CAM[3]   = { "cam_front", "cam_right", "cam_left" };
/* each camera's image-right grid axis and its sign */
static const int CAM_RAX[3] = { 0, 1, 1 }, CAM_RSG[3] = { 1, 1, -1 };
/* the six-way's responses (+X, -X, +Y, -Y, +Z, -Z): the world direction the light comes from (0 +x, 1 -x, 2 +y, 3 -y,
 * 4 +z, 5 -z), the angle whose weights they use (0 side, 1 front-lit, 2 backlit), and the front picture's Six Point
 * channel (in the front camera's read order, below) */
static const int RESP_DIR[6] = { 0, 1, 4, 5, 3, 2 }, RESP_ANGLE[6] = { 0, 0, 0, 0, 1, 2 }, RESP_SP[6] = { 7, 10, 9, 11, 13, 12 };
static const double LW[3] = { 0.2126, 0.7152, 0.0722 };
/* the front camera's channels; the side cameras read the first 9 (or 8 without Albedo) */
static const char* const PASS[14] = { "Emissive + Scattering.R", "Emissive + Scattering.G", "Emissive + Scattering.B",
									  "Render All.R", "Render All.G", "Render All.B", "Render All.A", "Six Point 1 (TLR).B",
									  "Albedo.R", "Six Point 1 (TLR).R", "Six Point 1 (TLR).G", "Six Point 2 (BBF).R",
									  "Six Point 2 (BBF).G", "Six Point 2 (BBF).B" };

static size_t at(int n, int x, int y, int z) {
	return ((size_t)x * n + y) * n + z;
}

static float clean(float v) {
	return isfinite(v) ? v : 0.0f;
}

static int cmp_dbl(const void* a, const void* b) {
	const double x = *(const double*)a, y = *(const double*)b;
	return x < y ? -1 : x > y;
}

/* Catmull-Rom weights for the fraction t. */
static void cr_weights(double t, double w[4]) {
	const double t2 = t * t, t3 = t2 * t;
	w[0] = -0.5 * t3 + t2 - 0.5 * t;
	w[1] = 1.5 * t3 - 2.5 * t2 + 1.0;
	w[2] = -1.5 * t3 + 2.0 * t2 + 0.5 * t;
	w[3] = 0.5 * t3 - 0.5 * t2;
}

/* ---- Per voxel: the sharpening, the optical depths, the light from all around ---- */

/* The grid passes go through memory in order: each job item is a plane of the grid (x, or y for the lines along x),
 * and the lines along the slow axes are handled a row of z at a time, with a running value per z. Along each line,
 * the arithmetic and its order are the line's own. */
typedef struct GridJob {
	int          n, axis, sign;
	const float* kernel;
	int          radius;
	double       amount;
	float *      a, *b; /* blur: a in, b out; tau: a the extinction, b the depths */
	float*       occ[2];
	int          first; /* tau: the first axis, which writes the light from all around instead of adding to it */
} GridJob;

/* The blur along job->axis of plane x (all y and z): the taps from -radius to radius inside the grid. */
static void blur_plane(void* p, int x, int thread) {
	(void)thread;
	const GridJob* j = p;
	const int      n = j->n, r = j->radius;
	double         s[2048];
	for (int y = 0; y < n; ++y) {
		float* out = j->b + at(n, x, y, 0);
		if (j->axis == 2) {
			const float* line = j->a + at(n, x, y, 0);
			for (int z = 0; z < n; ++z) {
				double v = 0;
				for (int k = -r; k <= r; ++k)
					if (z + k >= 0 && z + k < n)
						v += j->kernel[k + r] * line[z + k];
				out[z] = (float)v;
			}
			continue;
		}
		for (int z = 0; z < n; ++z)
			s[z] = 0;
		for (int k = -r; k <= r; ++k) {
			const int xx = j->axis == 0 ? x + k : x, yy = j->axis == 1 ? y + k : y;
			if (xx < 0 || xx >= n || yy < 0 || yy >= n)
				continue;
			const float* row = j->a + at(n, xx, yy, 0);
			const float  w   = j->kernel[k + r];
			for (int z = 0; z < n; ++z)
				s[z] += w * row[z];
		}
		for (int z = 0; z < n; ++z)
			out[z] = (float)s[z];
	}
}

/* The sharpening's last step on plane x: d (job->b) + amount (d - the blurred grid, job->a), at least 0. */
static void sharpen_plane(void* p, int x, int thread) {
	(void)thread;
	const GridJob* j  = p;
	const size_t   nn = (size_t)j->n * j->n;
	float*         d  = j->b + (size_t)x * nn;
	const float*   a  = j->a + (size_t)x * nn;
	for (size_t q = 0; q < nn; ++q)
		d[q] = fmaxf(0.0f, (float)(d[q] + j->amount * (d[q] - a[q])));
}

/* The light from all around at voxel q, once its depth toward one more axis is known. exp(-m 0) is 1. The first axis
 * writes it: the buffers are kept from frame to frame, and 0 + v is v. */
static void occ_add(const GridJob* j, size_t q) {
	const float t = j->b[q];
	for (int m = 0; m < 2; ++m) {
		const float v = (float)((t != 0.0f ? exp(-OCC_M[m] * t) : 1.0) / 6.0);
		j->occ[m][q]  = j->first ? v : j->occ[m][q] + v;
	}
}

/* The optical depth toward job->axis's end (job->sign) of every voxel in plane `item` (x for axes 1 and 2, y for
 * axis 0), then the light from all around. */
static void tau_plane(void* p, int item, int thread) {
	(void)thread;
	const GridJob* j = p;
	const int      n = j->n;
	if (j->axis == 2) {
		for (int y = 0; y < n; ++y) {
			double acc = 0;
			for (int s = 0; s < n; ++s) {
				const size_t q = at(n, item, y, j->sign > 0 ? n - 1 - s : s);
				j->b[q]        = (float)(acc + 0.5 * j->a[q]);
				acc += j->a[q];
				occ_add(j, q);
			}
		}
		return;
	}
	double acc[2048];
	for (int z = 0; z < n; ++z)
		acc[z] = 0;
	for (int s = 0; s < n; ++s) {
		const int    i  = j->sign > 0 ? n - 1 - s : s;
		const size_t q0 = j->axis == 0 ? at(n, i, item, 0) : at(n, item, i, 0);
		for (int z = 0; z < n; ++z) {
			const size_t q = q0 + z;
			j->b[q]        = (float)(acc[z] + 0.5 * j->a[q]);
			acc[z] += j->a[q];
			occ_add(j, q);
		}
	}
}

/* Sharpens the density in place: d + amount (d - gaussian(d, sigma voxels)), at least 0. a and b: two grids of
 * scratch. */
static void sharpen_grid(float* d, int n, double amount, double sigma, float* a, float* b) {
	if (!(amount > 0))
		return;
	float        kernel[64];
	const int    r  = (int)ceil(3 * sigma);
	double       ks = 0;
	for (int k = -r; k <= r; ++k)
		ks += kernel[k + r] = (float)exp(-0.5 * k * k / (sigma * sigma));
	for (int k = 0; k <= 2 * r; ++k)
		kernel[k] = (float)(kernel[k] / ks);
	/* d into b along x, b into a along y, a into b along z */
	GridJob j = { n, 0, 0, kernel, r, amount, d, b, { NULL, NULL } };
	j.axis    = 0;
	parallel_for(n, blur_plane, &j);
	j.axis = 1, j.a = b, j.b = a;
	parallel_for(n, blur_plane, &j);
	j.axis = 2, j.a = a, j.b = b;
	parallel_for(n, blur_plane, &j);
	j.a = b, j.b = d;
	parallel_for(n, sharpen_plane, &j);
}

/* ---- The views: marches along the grid's lines ---- */

typedef struct MarchJob {
	int          n, cam;
	const float *sig, *tau[6], *occ[2];
	double       t0y, voxel;
	float*       out;
} MarchJob;

/* One column of camera job->cam lit from +X: the 8 VDB terms, indexed [image-right axis][z]. */
static void solve_column(void* p, int item, int thread) {
	(void)thread;
	MarchJob* j = p;
	const int n = j->n, r = item / n, z = item % n;
	double    acc[NV] = { 0 }, T = 1;
	for (int s = 0; s < n; ++s) {
		const size_t q = j->cam == 0 ? at(n, r, s, z) : j->cam == 1 ? at(n, n - 1 - s, r, z) : at(n, s, r, z);
		const double a = 1.0 - exp(-j->sig[q]), w = T * a;
		if (w > 0) {
			double e = exp(-SHADOW[0] * j->tau[0][q]);
			for (int k = 0; k < 6; ++k, e *= e)
				acc[k] += w * e;
			acc[6] += w * j->occ[0][q], acc[7] += w * j->occ[1][q];
		}
		T *= 1.0 - a;
		if (T < 1e-6)
			break;
	}
	float* o = j->out + (size_t)item * NV;
	for (int b = 0; b < NV; ++b)
		o[b] = (float)acc[b];
}

/* One column of the front view (from -y), lit from each of the six-way's axes, with the depth's moments: the optical
 * depth's weight, mean and spread along the view (toward the viewer, world -y), while the ray isn't opaque. */
static void view_column(void* p, int item, int thread) {
	(void)thread;
	MarchJob* j = p;
	const int n = j->n, x = item / n, z = item % n;
	double    acc[NVIEW] = { 0 }, T = 1, od = 0;
	for (int s = 0; s < n; ++s) {
		const size_t q   = at(n, x, s, z);
		const double sig = j->sig[q], a = 1.0 - exp(-sig), w = T * a;
		od += sig;
		if (w > 0) {
			for (int r = 0; r < 6; ++r) {
				double e = exp(-SHADOW[0] * j->tau[RESP_DIR[r]][q]);
				for (int k = 0; k < 6; ++k, e *= e)
					acc[r * 6 + k] += w * e;
			}
			acc[36] += w * j->occ[0][q], acc[37] += w * j->occ[1][q];
		}
		if (sig > 0 && od < 3.912) {
			const double t = -(j->t0y + s * j->voxel);
			acc[38] += sig, acc[39] += sig * t, acc[40] += sig * t * t;
		}
		T *= 1.0 - a;
		if (T < 1e-6 && od >= 3.912)
			break;
	}
	float* o = j->out + (size_t)item * NVIEW;
	for (int b = 0; b < NVIEW; ++b)
		o[b] = (float)acc[b];
}

/* ---- Reading the column images at pictures' pixels ---- */

typedef struct ReadJob {
	const float* cols; /* n x n x ch, [r][z] */
	int          n, ch, rsg, size, ss;
	double       width, cr, cz, t0r, t0z, voxel; /* the picture: width metres, centred at (cr, cz) */
	float*       out;                           /* size x size x ch */
} ReadJob;

static void read_row(void* p, int py, int thread) {
	(void)thread;
	ReadJob*  j = p;
	const int n = j->n, ch = j->ch, ss = j->ss, S = j->size * ss;
	double    acc[64];
	for (int px = 0; px < j->size; ++px) {
		for (int c = 0; c < ch; ++c)
			acc[c] = 0;
		for (int sy = 0; sy < ss; ++sy)
			for (int sx = 0; sx < ss; ++sx) {
				const double gz = ((S / 2.0 - (py * ss + sy + 0.5)) * j->width / S + j->cz - j->t0z) / j->voxel;
				const double gr = (((px * ss + sx + 0.5) - S / 2.0) * j->width / S * j->rsg + j->cr - j->t0r) / j->voxel;
				const int    z0 = (int)floor(gz), r0 = (int)floor(gr);
				double       wz[4], wr[4];
				cr_weights(gz - z0, wz), cr_weights(gr - r0, wr);
				for (int a = 0; a < 4; ++a) {
					const int rr = r0 - 1 + a;
					if (rr < 0 || rr >= n)
						continue;
					for (int b = 0; b < 4; ++b) {
						const int zz = z0 - 1 + b;
						if (zz < 0 || zz >= n)
							continue;
						const float* src = j->cols + ((size_t)rr * n + zz) * ch;
						const double w   = wr[a] * wz[b];
						for (int c = 0; c < ch; ++c)
							acc[c] += w * src[c];
					}
				}
			}
		float* o = j->out + ((size_t)py * j->size + px) * ch;
		for (int c = 0; c < ch; ++c)
			o[c] = (float)(acc[c] / (ss * ss));
	}
}

/* A camera's picture (PIC x PIC x ch, centred at (cr, cz), width metres) read bilinearly at a picture of size pixels
 * over 2 half metres centred on the origin, ss x ss samples per pixel. */
typedef struct ExrJob {
	const float* img;
	int          ch, size, ss;
	double       width, cr, cz, half;
	float*       out;
} ExrJob;

static void exr_row(void* p, int py, int thread) {
	(void)thread;
	ExrJob*   j = p;
	const int ch = j->ch, ss = j->ss, S = j->size * ss;
	double    acc[16];
	for (int px = 0; px < j->size; ++px) {
		for (int c = 0; c < ch; ++c)
			acc[c] = 0;
		for (int sy = 0; sy < ss; ++sy)
			for (int sx = 0; sx < ss; ++sx) {
				const double X  = ((px * ss + sx + 0.5) / S - 0.5) * 2 * j->half;
				const double Z  = -((py * ss + sy + 0.5) / S - 0.5) * 2 * j->half;
				const double ex = (X - j->cr) / j->width * PIC + PIC / 2.0 - 0.5;
				const double ey = PIC / 2.0 - (Z - j->cz) / j->width * PIC - 0.5;
				const int    x0 = (int)floor(ex), y0 = (int)floor(ey);
				const double fx = ex - x0, fy = ey - y0;
				for (int k = 0; k < 4; ++k) {
					const int xx = x0 + (k & 1), yy = y0 + (k >> 1);
					if (xx < 0 || yy < 0 || xx >= PIC || yy >= PIC)
						continue;
					const double w   = ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fy : 1 - fy);
					const float* src = j->img + ((size_t)yy * PIC + xx) * ch;
					for (int c = 0; c < ch; ++c)
						acc[c] += w * src[c];
				}
			}
		float* o = j->out + ((size_t)py * j->size + px) * ch;
		for (int c = 0; c < ch; ++c)
			o[c] = (float)(acc[c] / (ss * ss));
	}
}

/* Box filter a PIC x PIC x ch image down to size x size. */
static float* box_down(const float* in, int ch, int size) {
	const int s   = PIC / size;
	float*    out = calloc((size_t)size * size * ch, sizeof(float));
	for (int y = 0; y < PIC; ++y)
		for (int x = 0; x < PIC; ++x)
			for (int c = 0; c < ch; ++c)
				out[((size_t)(y / s) * size + x / s) * ch + c] += in[((size_t)y * PIC + x) * ch + c];
	for (size_t i = 0; i < (size_t)size * size * ch; ++i)
		out[i] /= (float)(s * s);
	return out;
}

/* ---- Non-negative least squares on the normal equations G x = h (Lawson-Hanson), m <= MAXT ---- */

static void nnls_normal(const double* G, const double* h, int m, double* x) {
	int    passive[MAXT] = { 0 };
	double z[MAXT], w[MAXT];
	for (int i = 0; i < m; ++i)
		x[i] = 0;
	for (int outer = 0; outer < 3 * m + 10; ++outer) {
		int best = -1;
		for (int i = 0; i < m; ++i) {
			w[i] = h[i];
			for (int j = 0; j < m; ++j)
				w[i] -= G[i * m + j] * x[j];
			if (!passive[i] && w[i] > 1e-12 * (fabs(h[i]) + 1e-30) && (best < 0 || w[i] > w[best]))
				best = i;
		}
		if (best < 0)
			break;
		passive[best] = 1;
		for (int inner = 0; inner < 3 * m + 10; ++inner) {
			int    idx[MAXT], k = 0;
			double A[MAXT * MAXT], b[MAXT];
			for (int i = 0; i < m; ++i)
				if (passive[i])
					idx[k++] = i;
			for (int i = 0; i < k; ++i) {
				for (int j = 0; j < k; ++j)
					A[i * k + j] = G[idx[i] * m + idx[j]] + (i == j ? 1e-12 * G[idx[i] * m + idx[i]] : 0);
				b[i] = h[idx[i]];
			}
			for (int c = 0; c < k; ++c) {
				int piv = c;
				for (int r = c + 1; r < k; ++r)
					if (fabs(A[r * k + c]) > fabs(A[piv * k + c]))
						piv = r;
				for (int j = 0; j < k; ++j) {
					const double t = A[c * k + j];
					A[c * k + j] = A[piv * k + j], A[piv * k + j] = t;
				}
				const double tb = b[c];
				b[c] = b[piv], b[piv] = tb;
				for (int r = c + 1; r < k; ++r) {
					const double f = A[r * k + c] / (A[c * k + c] != 0 ? A[c * k + c] : 1e-300);
					for (int j = c; j < k; ++j)
						A[r * k + j] -= f * A[c * k + j];
					b[r] -= f * b[c];
				}
			}
			for (int c = k - 1; c >= 0; --c) {
				double s = b[c];
				for (int j = c + 1; j < k; ++j)
					s -= A[c * k + j] * b[j];
				b[c] = s / (A[c * k + c] != 0 ? A[c * k + c] : 1e-300);
			}
			int all_pos = 1;
			for (int i = 0; i < m; ++i)
				z[i] = 0;
			for (int i = 0; i < k; ++i) {
				z[idx[i]] = b[i];
				if (b[i] <= 0)
					all_pos = 0;
			}
			if (all_pos) {
				for (int i = 0; i < m; ++i)
					x[i] = z[i];
				break;
			}
			double alpha = 1;
			for (int i = 0; i < k; ++i) {
				const int j = idx[i];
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

/* ---- Calibration: the framing and the sharpening, from the alpha ---- */

static void blur2d(float* img, int w, int h, double sigma) {
	const int r = (int)ceil(3 * sigma);
	double    k[64], ks = 0;
	for (int j = -r; j <= r; ++j)
		ks += k[j + r] = exp(-0.5 * j * j / (sigma * sigma));
	for (int j = 0; j <= 2 * r; ++j)
		k[j] /= ks;
	float* t = malloc(sizeof(float) * (size_t)w * h);
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x) {
			double s = 0;
			for (int j = -r; j <= r; ++j)
				if (x + j >= 0 && x + j < w)
					s += k[j + r] * img[(size_t)y * w + x + j];
			t[(size_t)y * w + x] = (float)s;
		}
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x) {
			double s = 0;
			for (int j = -r; j <= r; ++j)
				if (y + j >= 0 && y + j < h)
					s += k[j + r] * t[(size_t)(y + j) * w + x];
			img[(size_t)y * w + x] = (float)s;
		}
	free(t);
}

/* The column image I (n x n, [r][z]) at CP x CP pixels' centres of a picture W wide centred at (oh, oz); cubic:
 * Catmull-Rom at 2x then a box, else bilinear. */
static void sample_cols(const float* I, int n, double vox, double t0r, double t0z, int rsg, double W, double oh, double oz,
						int cubic, float* out) {
	const int s = cubic ? 2 : 1, P = CP * s;
	for (size_t q = 0; q < (size_t)CP * CP; ++q)
		out[q] = 0;
	for (int py = 0; py < P; ++py) {
		const double gz = ((P / 2.0 - (py + 0.5)) * W / P + oz - t0z) / vox;
		const int    z0 = (int)floor(gz);
		double       wz[4];
		if (cubic)
			cr_weights(gz - z0, wz);
		for (int px = 0; px < P; ++px) {
			const double gr = (((px + 0.5) - P / 2.0) * W / P * rsg + oh - t0r) / vox;
			const int    r0 = (int)floor(gr);
			double       v  = 0;
			if (cubic) {
				double wr[4];
				cr_weights(gr - r0, wr);
				for (int i = 0; i < 4; ++i)
					for (int k = 0; k < 4; ++k) {
						const int rr = r0 - 1 + i, zz = z0 - 1 + k;
						if (rr >= 0 && zz >= 0 && rr < n && zz < n)
							v += wr[i] * wz[k] * I[(size_t)rr * n + zz];
					}
			} else {
				const double fr = gr - r0, fz = gz - z0;
				for (int k = 0; k < 4; ++k) {
					const int rr = r0 + (k & 1), zz = z0 + (k >> 1);
					if (rr >= 0 && zz >= 0 && rr < n && zz < n)
						v += ((k & 1) ? fr : 1 - fr) * ((k >> 1) ? fz : 1 - fz) * I[(size_t)rr * n + zz];
				}
			}
			out[(size_t)(py / s) * CP + px / s] += (float)(fmax(v, 0.0) / (s * s));
		}
	}
}

/* The best k for 1 - exp(-k P) against A over n values, and the squared error. The values where both P and A are 0
 * add exactly 0 to the errors, so they're left out, and exp(-k 0) is 1: most of a picture has no smoke. */
static double fit_k(const float* P, const float* A, size_t count, double* kout) {
	float* pa = malloc(sizeof(float) * 2 * (count ? count : 1));
	size_t m  = 0;
	for (size_t q = 0; q < count; ++q)
		if (P[q] != 0.0f || A[q] != 0.0f)
			pa[2 * m] = P[q], pa[2 * m + 1] = A[q], ++m;
	double lo = 0.3, hi = 20, e1 = 0, e2 = 0;
	for (int it = 0; it < 30; ++it) {
		const double m1 = lo + (hi - lo) * 0.382, m2 = lo + (hi - lo) * 0.618;
		e1 = e2 = 0;
		for (size_t i = 0; i < m; ++i) {
			const float  p = pa[2 * i], a = pa[2 * i + 1];
			const double x1 = p != 0.0f ? exp(-m1 * p) : 1.0, x2 = p != 0.0f ? exp(-m2 * p) : 1.0;
			const double r1 = 1 - x1 - a, r2 = 1 - x2 - a;
			e1 += r1 * r1, e2 += r2 * r2;
		}
		if (e1 < e2)
			hi = m2;
		else
			lo = m1;
	}
	free(pa);
	*kout = 0.5 * (lo + hi);
	return fmin(e1, e2);
}

/* Fine detail: the mean of |img - its 1.5-pixel blur| where A > 0.3. */
static double detail_of(const float* img, const float* A) {
	float* b = malloc(sizeof(float) * CP * CP);
	memcpy(b, img, sizeof(float) * CP * CP);
	blur2d(b, CP, CP, 1.5);
	double s = 0;
	size_t c = 0;
	for (size_t q = 0; q < (size_t)CP * CP; ++q)
		if (A[q] > 0.3f)
			s += fabs(img[q] - b[q]), ++c;
	free(b);
	return c ? s / c : 0;
}

typedef struct GeomCtx {
	const float *I, *A;
	int          n, rsg;
	double       vox, t0r, t0z, W, oh, oz;
	float*       P;
} GeomCtx;

static double geom_err(GeomCtx* g) {
	double k;
	sample_cols(g->I, g->n, g->vox, g->t0r, g->t0z, g->rsg, g->W, g->oh, g->oz, 0, g->P);
	return fit_k(g->P, g->A, (size_t)CP * CP, &k);
}

/* A golden section on *x within [lo, hi]. */
static void golden(double* x, double lo, double hi, GeomCtx* g) {
	for (int it = 0; it < 18; ++it) {
		const double m1 = lo + (hi - lo) * 0.382, m2 = lo + (hi - lo) * 0.618;
		*x = m1;
		const double e1 = geom_err(g);
		*x = m2;
		const double e2 = geom_err(g);
		if (e1 < e2)
			hi = m2;
		else
			lo = m1;
	}
	*x = 0.5 * (lo + hi);
}

static int read_alpha_cp(const SixLightExport* ex, int cam, int f, float* A, char* err, size_t err_size) {
	char        path[1200];
	const char* ch[1] = { "Render All.A" };
	float*      a     = NULL;
	int         w = 0, h = 0;
	snprintf(path, sizeof path, "%s/%s/%s%d.exr", ex->dir, CAM[cam], ex->prefix, f);
	if (!exr_read_channels(path, 1, ch, &w, &h, &a, err, err_size))
		return 0;
	if (w != PIC || h != PIC) {
		snprintf(err, err_size, "%s: the pictures must be %d x %d pixels", path, PIC, PIC);
		free(a);
		return 0;
	}
	for (size_t q = 0; q < (size_t)CP * CP; ++q)
		A[q] = 0;
	for (int y = 0; y < PIC; ++y)
		for (int x = 0; x < PIC; ++x)
			A[(size_t)(y / 2) * CP + x / 2] += clean(a[(size_t)y * PIC + x]) * 0.25f;
	free(a);
	return 1;
}

/* One frame's calibration, on its own thread: the frames are measured at the same time. */
typedef struct CalibFrame {
	const SixLightExport* ex;
	int                   frame, ok;
	double                W, centre[3], sharpen, rms, corr;
	char                  err[1024];
} CalibFrame;

static void calibrate_frame(void* p, int item, int thread) {
	(void)thread;
	CalibFrame* const           c  = (CalibFrame*)p + item;
	const SixLightExport* const ex = c->ex;
	const int                   f  = c->frame;
	char                        path[1200];
	{
		snprintf(path, sizeof path, "%s/vdb/%s%d.vdb", ex->dir, ex->prefix, f);
		VdbDense    dd;
		const char* names[1] = { "density" };
		int         lo[3] = { 0, 0, 0 }, size[3] = { 0, 0, 0 };
		if (!vdb_read_dense(path, names, 1, lo, size, &dd, c->err, sizeof c->err))
			return;
		const int    n = dd.size[0];
		const double vox = dd.voxel[0];
		float *      If = calloc((size_t)n * n, sizeof(float)), *Ir = calloc((size_t)n * n, sizeof(float));
		for (int x = 0; x < n; ++x)
			for (int y = 0; y < n; ++y)
				for (int z = 0; z < n; ++z) {
					const float v = dd.values[at(n, x, y, z)] * (float)vox;
					If[(size_t)x * n + z] += v, Ir[(size_t)y * n + z] += v;
				}
		float *Af = malloc(sizeof(float) * CP * CP), *Ar = malloc(sizeof(float) * CP * CP), *P = malloc(sizeof(float) * CP * CP);
		if (!read_alpha_cp(ex, 0, f, Af, c->err, sizeof c->err) || !read_alpha_cp(ex, 1, f, Ar, c->err, sizeof c->err))
			return;
		/* a first guess from the extents: the alpha's box in pixels, the VDB's opacity box in metres */
		int px0 = CP, px1 = -1, py0 = CP, py1 = -1, x0 = n, x1 = -1, z0 = n, z1 = -1;
		for (int y = 0; y < CP; ++y)
			for (int x = 0; x < CP; ++x)
				if (Af[(size_t)y * CP + x] > 0.05f)
					px0 = x < px0 ? x : px0, px1 = x > px1 ? x : px1, py0 = y < py0 ? y : py0, py1 = y > py1 ? y : py1;
		for (int x = 0; x < n; ++x)
			for (int z = 0; z < n; ++z)
				if (1 - exp(-3.0 * If[(size_t)x * n + z]) > 0.05)
					x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1, z0 = z < z0 ? z : z0, z1 = z > z1 ? z : z1;
		if (px1 < 0 || x1 < 0) {
			snprintf(c->err, sizeof c->err, "frame %d: no smoke to measure the framing on", f);
			return;
		}
		GeomCtx g = { If, Af, n, 1, vox, dd.translation[0], dd.translation[2], 0, 0, 0, P };
		g.W  = 0.5 * ((x1 - x0 + 1) * vox / (px1 - px0 + 1) + (z1 - z0 + 1) * vox / (py1 - py0 + 1)) * CP;
		g.oh = dd.translation[0] + 0.5 * (x0 + x1) * vox - ((px0 + px1 + 1) / 2.0 - CP / 2.0) * g.W / CP;
		g.oz = dd.translation[2] + 0.5 * (z0 + z1) * vox - (CP / 2.0 - (py0 + py1 + 1) / 2.0) * g.W / CP;
		double spanW = 0.1 * g.W, spanO = 0.05 * g.W;
		for (int round = 0; round < 4; ++round, spanW *= 0.3, spanO *= 0.3) {
			const double W0 = g.W, h0 = g.oh, zc = g.oz;
			golden(&g.W, W0 - spanW, W0 + spanW, &g);
			golden(&g.oh, h0 - spanO, h0 + spanO, &g);
			golden(&g.oz, zc - spanO, zc + spanO, &g);
		}
		/* the right camera's centre along y (its right is +y), with the width and z found */
		GeomCtx gr = { Ir, Ar, n, 1, vox, dd.translation[1], dd.translation[2], g.W, 0, g.oz, P };
		double  spanY = 0.05 * g.W;
		for (int round = 0; round < 4; ++round, spanY *= 0.3) {
			const double yc = gr.oh;
			golden(&gr.oh, yc - spanY, yc + spanY, &gr);
		}
		const double err_f = geom_err(&g);
		/* how well the VDB's opacity matches the alpha there: the bake stops below 0.98 */
		double corr = 0;
		{
			double kc;
			sample_cols(If, n, vox, dd.translation[0], dd.translation[2], 1, g.W, g.oh, g.oz, 0, P);
			fit_k(P, Af, (size_t)CP * CP, &kc);
			double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
			size_t c  = 0;
			for (size_t q = 0; q < (size_t)CP * CP; ++q) {
				const double o = 1 - exp(-kc * P[q]), a = Af[q];
				if (o > 0.01 || a > 0.01)
					sa += o, sb += a, saa += o * o, sbb += a * a, sab += o * a, ++c;
			}
			const double va = saa - sa * sa / c, vb = sbb - sb * sb / c;
			corr = c > 1 && va > 0 && vb > 0 ? (sab - sa * sb / c) / sqrt(va * vb) : 0;
		}
		if (corr < 0.98) {
			snprintf(c->err, sizeof c->err,
					 "frame %d: the VDB's opacity matches the front camera's alpha poorly (correlation %.3f, under 0.98): check that "
					 "the cameras are level, at yaw 0, 90 and -90, and that the VDB and the pictures come from one export",
					 f, corr);
			return;
		}
		/* the sharpening: the amount that gives the front view's opacity the alpha's fine detail */
		float* Ib = malloc(sizeof(float) * (size_t)n * n);
		float* Is = malloc(sizeof(float) * (size_t)n * n);
		memcpy(Ib, If, sizeof(float) * (size_t)n * n);
		blur2d(Ib, n, n, 0.5);
		const double DA = detail_of(Af, Af);
		double       alo = 0, ahi = 4, amount = 0, k;
		for (int it = 0; it < 14; ++it) {
			const double a = it == 0 ? 0 : 0.5 * (alo + ahi);
			for (size_t q = 0; q < (size_t)n * n; ++q)
				Is[q] = fmaxf(0.0f, (float)(If[q] + a * (If[q] - Ib[q])));
			sample_cols(Is, n, vox, dd.translation[0], dd.translation[2], 1, g.W, g.oh, g.oz, 1, P);
			fit_k(P, Af, (size_t)CP * CP, &k);
			for (size_t q = 0; q < (size_t)CP * CP; ++q)
				P[q] = (float)(1 - exp(-k * P[q]));
			const double D = detail_of(P, Af);
			if (it == 0) {
				if (D >= DA)
					break; /* as sharp as EmberGen's already */
				continue;
			}
			if (D < DA)
				alo = a;
			else
				ahi = a;
			amount = 0.5 * (alo + ahi);
		}
		c->W = g.W, c->centre[0] = g.oh, c->centre[1] = gr.oh, c->centre[2] = g.oz;
		c->rms = sqrt(err_f / ((double)CP * CP)), c->corr = corr, c->sharpen = amount, c->ok = 1;
		free(If), free(Ir), free(Af), free(Ar), free(P), free(Ib), free(Is);
		vdb_dense_free(&dd);
	}
}

int six_light_calibrate(const SixLightExport* ex, const int* frames, int count, SixLightCalib* cal) {
	CalibFrame* cf = calloc((size_t)count, sizeof *cf);
	for (int fi = 0; fi < count; ++fi)
		cf[fi].ex = ex, cf[fi].frame = frames[fi];
	parallel_for(count, calibrate_frame, cf);
	double sW = 0, so[3] = { 0, 0, 0 }, ssh = 0, wmin = 1e30, wmax = 0;
	for (int fi = 0; fi < count; ++fi) {
		const CalibFrame* c = &cf[fi];
		if (!c->ok) {
			fprintf(stderr, "%s\n", c->err);
			free(cf);
			return 0;
		}
		printf("CALIBRATION frame %d: width %.3f m, centre %.3f %.3f %.3f m (alpha rms %.4f, correlation %.4f), sharpening %.3f\n",
			   c->frame, c->W, c->centre[0], c->centre[1], c->centre[2], c->rms, c->corr, c->sharpen);
		sW += c->W, so[0] += c->centre[0], so[1] += c->centre[1], so[2] += c->centre[2], ssh += c->sharpen;
		wmin = fmin(wmin, c->W), wmax = fmax(wmax, c->W);
	}
	free(cf);
	cal->width = sW / count, cal->sharpen = ssh / count;
	for (int a = 0; a < 3; ++a)
		cal->centre[a] = so[a] / count;
	printf("CALIBRATION: width %.3f m (frames within %.3f%%), centre %.3f %.3f %.3f m, sharpening %.3f\n", cal->width,
		   100 * (wmax - wmin) / cal->width, cal->centre[0], cal->centre[1], cal->centre[2], cal->sharpen);
	if ((wmax - wmin) / cal->width > 0.01) {
		fprintf(stderr, "the frames disagree on the cameras' width by more than 1%%: the VDB doesn't line up with the pictures\n");
		return 0;
	}
	fflush(stdout);
	return 1;
}

/* ---- One frame ---- */

typedef struct ExrRead {
	const SixLightExport* ex;
	int                   number;
	float*                ch[3][14];
	int                   has_albedo[3], ok[3];
	char                  err[3][512];
} ExrRead;

static void exr_read_cam(void* p, int cam, int thread) {
	(void)thread;
	ExrRead* r = p;
	char     path[1200];
	int      w = 0, h = 0;
	snprintf(path, sizeof path, "%s/%s/%s%d.exr", r->ex->dir, CAM[cam], r->ex->prefix, r->number);
	const int want = cam == 0 ? 14 : 9;
	r->ok[cam]     = exr_read_channels(path, want, PASS, &w, &h, r->ch[cam], r->err[cam], sizeof r->err[cam]);
	r->has_albedo[cam] = r->ok[cam];
	if (!r->ok[cam] && cam != 0) /* a side camera without Albedo */
		r->ok[cam] = exr_read_channels(path, 8, PASS, &w, &h, r->ch[cam], r->err[cam], sizeof r->err[cam]);
	if (r->ok[cam] && (w != PIC || h != PIC)) {
		snprintf(r->err[cam], sizeof r->err[cam], "%s: the pictures must be %d x %d pixels", path, PIC, PIC);
		r->ok[cam] = 0;
	}
	if (r->ok[cam])
		for (int c = 0; c < (r->has_albedo[cam] ? want : 8); ++c)
			for (size_t q = 0; q < (size_t)PIC * PIC; ++q)
				r->ch[cam][c][q] = clean(r->ch[cam][c][q]);
}

/* A solve's picture at FIT px, per pixel: the NV VDB terms, then fire RGB, light RGB, alpha, Six Point for +X, and the
 * albedo over the alpha. */
#define PICCH (NV + 9)

/* One camera's least-squares sums. */
typedef struct AngleSums {
	double G[MAXT * MAXT], h[MAXT];      /* the brightness, over all the pixels */
	double Gw[MAXT * MAXT], hw[3][MAXT]; /* the colour, where the fire is weak */
	double tint[3], alb_mean, Lmed;
} AngleSums;

/* One camera's sums: the brightness over all the pixels, each counting less the brighter its fire; the colour over
 * the pixels whose fire is weak (under 0.3 times the frame's median light). Returns 0 without enough smoke (200
 * pixels at FIT px). */
static int accumulate_angle(const float* pic, AngleSums* s) {
	memset(s, 0, sizeof *s);
	const size_t np = (size_t)FIT * FIT;
	double*      Lv = malloc(sizeof(double) * np);
	size_t       nm = 0, alb_n = 0;
	double       alb_sum = 0;
	for (size_t q = 0; q < np; ++q) {
		const float* p = pic + q * PICCH + NV;
		if (p[6] > 0.05f)
			Lv[nm++] = LW[0] * p[3] + LW[1] * p[4] + LW[2] * p[5];
		if (p[6] > 0.3f)
			alb_sum += p[8], ++alb_n;
	}
	if (nm < 200) {
		free(Lv);
		return 0;
	}
	qsort(Lv, nm, sizeof(double), cmp_dbl);
	const double Lmed = fmax(Lv[nm / 2], 1e-6), alb_mean = alb_n && alb_sum > 0 ? alb_sum / alb_n : 1;
	free(Lv);
	s->Lmed = Lmed, s->alb_mean = alb_mean;
	const int m = SIX_LIGHT_TERMS;
	double    row[MAXT], ct[3] = { 0, 0, 0 }, ctl = 0;
	for (size_t q = 0; q < np; ++q) {
		const float* t = pic + q * PICCH;
		const float* p = t + NV;
		if (p[6] <= 0.05f)
			continue;
		const double F = LW[0] * p[0] + LW[1] * p[1] + LW[2] * p[2], L = LW[0] * p[3] + LW[1] * p[4] + LW[2] * p[5];
		const double wgt = 1.0 / ((0.05 * Lmed) * (0.05 * Lmed) + (0.02 * F) * (0.02 * F)), alb = p[8] / alb_mean;
		for (int j = 0; j < NV; ++j)
			row[j] = t[j] * alb;
		row[NV] = p[7] * alb;
		for (int i = 0; i < m; ++i) {
			s->h[i] += wgt * row[i] * L;
			for (int j = 0; j < m; ++j)
				s->G[i * m + j] += wgt * row[i] * row[j];
		}
		if (F < 0.3 * Lmed) {
			for (int c = 0; c < 3; ++c)
				ct[c] += p[3 + c];
			ctl += L;
			for (int i = 0; i < m; ++i) {
				for (int c = 0; c < 3; ++c)
					s->hw[c][i] += wgt * row[i] * p[3 + c];
				for (int j = 0; j < m; ++j)
					s->Gw[i * m + j] += wgt * row[i] * row[j];
			}
		}
	}
	for (int c = 0; c < 3; ++c)
		s->tint[c] = ctl > 0 ? ct[c] / ctl : 1.0;
	return 1;
}

/* An angle's errors with the given weights: sum |L - light| / sum L, and the colour's mean gap where the fire is weak. */
static void errors_angle(const float* pic, const AngleSums* s, const double* xl, const double (*xc)[SIX_LIGHT_TERMS],
						 double* error, double* colour_error) {
	const double Lmed = s->Lmed, alb_mean = s->alb_mean;
	double       se = 0, sl = 0, ce = 0;
	size_t       cn = 0;
	for (size_t q = 0; q < (size_t)FIT * FIT; ++q) {
		const float* t = pic + q * PICCH;
		const float* p = t + NV;
		if (p[6] <= 0.05f)
			continue;
		const double F = LW[0] * p[0] + LW[1] * p[1] + LW[2] * p[2], L = LW[0] * p[3] + LW[1] * p[4] + LW[2] * p[5];
		const double alb = p[8] / alb_mean;
		double       V = 0, C[3] = { 0, 0, 0 };
		for (int j = 0; j < SIX_LIGHT_TERMS; ++j) {
			const double v = (j < NV ? t[j] : p[7]) * alb;
			V += xl[j] * v;
			for (int c = 0; c < 3; ++c)
				C[c] += xc[c][j] * v;
		}
		se += fabs(L - V), sl += L;
		const double Cl = LW[0] * C[0] + LW[1] * C[1] + LW[2] * C[2];
		if (F < 0.3 * Lmed && L > 0.1 * Lmed && Cl > 0)
			ce += 0.5 * (fabs(C[0] / Cl - p[3] / L) + fabs(C[2] / Cl - p[5] / L)), ++cn;
	}
	*error        = sl > 0 ? se / sl : 0;
	*colour_error = cn ? ce / cn : 0;
}

/* An angle's weights: the brightness, then the colour per channel, each colour weight pulled toward the frame's single
 * colour (the brightness weight times the colour where the fire is weak) by COLOUR_PULL times the term's weight over
 * all the pixels. */
static void solve_angle(const AngleSums* s, double xl[SIX_LIGHT_TERMS], double xc[3][SIX_LIGHT_TERMS]) {
	const int m = SIX_LIGHT_TERMS;
	nnls_normal(s->G, s->h, m, xl);
	for (int c = 0; c < 3; ++c) {
		double G[MAXT * MAXT], h[MAXT];
		for (int i = 0; i < m; ++i) {
			for (int j = 0; j < m; ++j)
				G[i * m + j] = s->Gw[i * m + j];
			G[i * m + i] += COLOUR_PULL * s->G[i * m + i];
			h[i] = s->hw[c][i] + COLOUR_PULL * s->G[i * m + i] * xl[i] * s->tint[c];
		}
		nnls_normal(G, h, m, xc[c]);
	}
}

/* Per voxel: the extinction, the optical depths toward the six axes, and the light from all around. */
typedef struct VoxelTerms {
	float *sig, *tau[6], *occ[2];
} VoxelTerms;

typedef struct SigmaJob {
	const float* density;
	float*       sig;
	int          n;
	double       k, voxel;
} SigmaJob;

static void sigma_plane(void* p, int x, int thread) {
	(void)thread;
	const SigmaJob* j  = p;
	const size_t    nn = (size_t)j->n * j->n;
	for (size_t q = (size_t)x * nn; q < (size_t)(x + 1) * nn; ++q)
		j->sig[q] = (float)(j->k * j->density[q] * j->voxel);
}

/* Into v's grids, n^3 each. */
static void voxel_terms(const float* density, int n, double voxel, double k, VoxelTerms* v) {
	SigmaJob sj = { density, v->sig, n, k, voxel };
	parallel_for(n, sigma_plane, &sj);
	for (int d = 0; d < 6; ++d) {
		GridJob j = { n, d / 2, d % 2 ? -1 : 1, NULL, 0, 0, v->sig, v->tau[d], { v->occ[0], v->occ[1] }, d == 0 };
		parallel_for(n, tau_plane, &j);
	}
}

/* A frame's buffers, kept from one frame to the next: 11 grids of n^3 floats (3.2 GB at 416^3) and the pictures. Freed
 * and allocated again for every frame, they cost the time to give the memory back and to clear it again. */
struct SixLightWork {
	int        n, pix;
	float*     scratch[2]; /* the sharpening's */
	VoxelTerms vox;
	float *    cols, *alpha_cols, *P, *fine, *terms, *fimg, *vt, *fv;
};

static void work_free(SixLightWork* w) {
	if (!w)
		return;
	free(w->scratch[0]), free(w->scratch[1]), free(w->vox.sig), free(w->vox.occ[0]), free(w->vox.occ[1]);
	for (int d = 0; d < 6; ++d)
		free(w->vox.tau[d]);
	free(w->cols), free(w->alpha_cols), free(w->P), free(w->fine), free(w->terms), free(w->fimg), free(w->vt), free(w->fv);
	free(w);
}

static SixLightWork* work_for(SixLightState* state, int n, int pix) {
	SixLightWork* w = state->work;
	if (w && w->n == n && w->pix == pix)
		return w;
	work_free(w);
	w                   = calloc(1, sizeof *w);
	const size_t grid   = (size_t)n * n * n * sizeof(float);
	w->n = n, w->pix = pix;
	w->scratch[0] = malloc(grid), w->scratch[1] = malloc(grid);
	w->vox.sig = malloc(grid), w->vox.occ[0] = malloc(grid), w->vox.occ[1] = malloc(grid);
	for (int d = 0; d < 6; ++d)
		w->vox.tau[d] = malloc(grid);
	w->cols       = malloc(sizeof(float) * (size_t)n * n * NVIEW);
	w->alpha_cols = malloc(sizeof(float) * (size_t)n * n);
	w->P          = malloc(sizeof(float) * PIC * PIC);
	w->fine       = malloc(sizeof(float) * PIC * PIC * PICCH);
	w->terms      = malloc(sizeof(float) * PIC * PIC * NV);
	w->fimg       = malloc(sizeof(float) * PIC * PIC * 11);
	w->vt         = malloc(sizeof(float) * (size_t)pix * pix * NVIEW);
	w->fv         = malloc(sizeof(float) * (size_t)pix * pix * 11);
	state->work   = w;
	return w;
}

void six_light_state_free(SixLightState* state) {
	work_free(state->work);
	state->work = NULL;
}

/* The front view's density, summed along y (cols, [x][z]), read bilinearly at the front camera's pixels (P). */
typedef struct AlphaJob {
	const float* density;
	int          n;
	double       voxel;
	float*       cols;
	double       width, centre[2], origin[2]; /* the picture's width and centre, the grid's origin: x and z */
	float*       P;
} AlphaJob;

static void alpha_columns(void* p, int x, int thread) {
	(void)thread;
	const AlphaJob* j = p;
	const int       n = j->n;
	float*          c = j->cols + (size_t)x * n;
	for (int y = 0; y < n; ++y)
		for (int z = 0; z < n; ++z)
			c[z] += j->density[at(n, x, y, z)] * (float)j->voxel;
}

static void alpha_row(void* p, int py, int thread) {
	(void)thread;
	const AlphaJob* j = p;
	const int       n = j->n;
	const double    W = j->width, voxel = j->voxel;
	for (int px = 0; px < PIC; ++px) {
		const double gx = (((px + 0.5) - PIC / 2.0) * W / PIC + j->centre[0] - j->origin[0]) / voxel;
		const double gz = ((PIC / 2.0 - (py + 0.5)) * W / PIC + j->centre[1] - j->origin[1]) / voxel;
		const int    x0 = (int)floor(gx), z0 = (int)floor(gz);
		const double fx = gx - x0, fz = gz - z0;
		double       v = 0;
		for (int k = 0; k < 4; ++k) {
			const int xx = x0 + (k & 1), zz = z0 + (k >> 1);
			if (xx >= 0 && zz >= 0 && xx < n && zz < n)
				v += ((k & 1) ? fx : 1 - fx) * ((k >> 1) ? fz : 1 - fz) * j->cols[(size_t)xx * n + zz];
		}
		j->P[(size_t)py * PIC + px] = (float)v;
	}
}

int six_light_frame(const SixLightExport* ex, const SixLightCalib* cal, SixLightState* state, int number, float* density,
					int n, double voxel, const double origin[3], int pix, double half, float* maps, double light[3],
					SixLightReport* rep) {
	memset(rep, 0, sizeof *rep);
	SixLightWork* w = work_for(state, n, pix);
	sharpen_grid(density, n, cal->sharpen, 0.5, w->scratch[0], w->scratch[1]);
	/* the cameras' pictures */
	ExrRead rd;
	memset(&rd, 0, sizeof rd);
	rd.ex = ex, rd.number = number;
	parallel_for(3, exr_read_cam, &rd);
	for (int cam = 0; cam < 3; ++cam)
		if (!rd.ok[cam]) {
			fprintf(stderr, "%s\n", rd.err[cam]);
			return 0;
		}
	const double W = cal->width;
	/* smoke touching a picture's edge */
	for (int cam = 0; cam < 3; ++cam) {
		const float* A = rd.ch[cam][6];
		for (int i = 0; i < PIC && !rep->edge; ++i)
			for (int e = 0; e < 2; ++e)
				if (A[(size_t)e * PIC + i] > 0.02f || A[(size_t)(PIC - 1 - e) * PIC + i] > 0.02f ||
					A[(size_t)i * PIC + e] > 0.02f || A[(size_t)i * PIC + PIC - 1 - e] > 0.02f)
					rep->edge = 1;
	}
	/* k from the front camera's alpha: the density summed along y, read bilinearly at its pixels */
	{
		float* cs = w->alpha_cols;
		float* P  = w->P;
		memset(cs, 0, sizeof(float) * (size_t)n * n);
		AlphaJob aj = { density, n, voxel, cs, W, { cal->centre[0], cal->centre[2] }, { origin[0], origin[2] }, P };
		parallel_for(n, alpha_columns, &aj);
		parallel_for(PIC, alpha_row, &aj);
		fit_k(P, rd.ch[0][6], (size_t)PIC * PIC, &rep->k);
		/* the opacity against the alpha, where either has smoke */
		double sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0;
		size_t c  = 0;
		for (size_t q = 0; q < (size_t)PIC * PIC; ++q) {
			const double o = 1 - exp(-rep->k * P[q]), a = rd.ch[0][6][q];
			if (o > 0.01 || a > 0.01)
				sa += o, sb += a, saa += o * o, sbb += a * a, sab += o * a, ++c;
		}
		if (c > 1) {
			const double va = saa - sa * sa / c, vb = sbb - sb * sb / c;
			rep->alpha_corr = va > 0 && vb > 0 ? (sab - sa * sb / c) / sqrt(va * vb) : 0;
		}
	}
	/* per voxel: the extinction, the optical depths toward the six axes, the light from all around */
	const VoxelTerms vox = w->vox;
	voxel_terms(density, n, voxel, rep->k, &w->vox);
	MarchJob mj = { n, 0, vox.sig, { vox.tau[0], vox.tau[1], vox.tau[2], vox.tau[3], vox.tau[4], vox.tau[5] }, { vox.occ[0], vox.occ[1] },
					origin[1], voxel, NULL };
	/* ---- the solves: each camera lit from +X, its VDB terms against EmberGen's passes at FIT px ---- */
	float* cols      = w->cols;
	float* fine      = w->fine;
	double alb_front = 1;
	for (int cam = 0; cam < 3; ++cam) {
		mj.cam = cam, mj.out = cols;
		parallel_for(n * n, solve_column, &mj);
		const int rax = CAM_RAX[cam];
		float*    terms = w->terms;
		ReadJob   rj    = { cols, n, NV, CAM_RSG[cam], PIC, 1, W, cal->centre[rax], cal->centre[2], origin[rax], origin[2], voxel, terms };
		parallel_for(PIC, read_row, &rj);
		for (size_t q = 0; q < (size_t)PIC * PIC; ++q) {
			float* o = fine + q * PICCH;
			for (int j = 0; j < NV; ++j)
				o[j] = terms[q * NV + j];
			o += NV;
			for (int c = 0; c < 3; ++c)
				o[c] = rd.ch[cam][c][q], o[3 + c] = rd.ch[cam][3 + c][q] - rd.ch[cam][c][q];
			o[6] = rd.ch[cam][6][q], o[7] = rd.ch[cam][7][q];
			o[8] = !rd.has_albedo[cam] ? 1.0f : rd.ch[cam][6][q] > 1e-3f ? rd.ch[cam][8][q] / rd.ch[cam][6][q] : 0.0f;
		}
		float*    pic = box_down(fine, PICCH, FIT);
		AngleSums s;
		if (accumulate_angle(pic, &s)) {
			solve_angle(&s, state->brightness[cam], state->colour[cam]);
			memcpy(state->tint[cam], s.tint, sizeof s.tint);
			state->solved[cam] = 1;
			errors_angle(pic, &s, state->brightness[cam], (const double(*)[SIX_LIGHT_TERMS])state->colour[cam], &rep->error[cam],
						 &rep->colour_error[cam]);
			if (cam == 0)
				alb_front = s.alb_mean;
		} else
			rep->error[cam] = rep->colour_error[cam] = -1;
		free(pic);
	}
	int all_solved = 1;
	for (int a = 0; a < 3; ++a)
		all_solved &= state->solved[a];
	if (!maps || !all_solved) { /* only solving (the first frames' weights), or not enough smoke yet */
		for (int cam = 0; cam < 3; ++cam)
			for (int c = 0; c < 14; ++c)
				free(rd.ch[cam][c]);
		if (!all_solved && maps)
			fprintf(stderr, "frame %d: too little smoke to solve its light, and no frame before it was solved\n", number);
		return all_solved ? 1 : maps ? 0 : 2;
	}
	/* ---- the front view, lit from each of the six-way's axes ---- */
	mj.out = cols;
	parallel_for(n * n, view_column, &mj);
	const double px_m = 2 * half / pix;
	float*       vt   = w->vt;
	{
		const int ss = (int)fmax(1.0, ceil(px_m / voxel));
		ReadJob   rj = { cols, n, NVIEW, 1, pix, ss, 2 * half, 0, 0, origin[0], origin[2], voxel, vt };
		parallel_for(pix, read_row, &rj);
	}
	/* the front camera's passes at the flipbook's pixels: fire RGB, alpha, albedo, the six Six Point channels */
	float* fimg = w->fimg;
	for (size_t q = 0; q < (size_t)PIC * PIC; ++q) {
		float* o = fimg + q * 11;
		o[0] = rd.ch[0][0][q], o[1] = rd.ch[0][1][q], o[2] = rd.ch[0][2][q], o[3] = rd.ch[0][6][q], o[4] = rd.ch[0][8][q];
		for (int r = 0; r < 6; ++r)
			o[5 + r] = rd.ch[0][RESP_SP[r]][q];
	}
	float* fv = w->fv;
	{
		const int ss = (int)fmax(1.0, ceil(px_m / (W / PIC)));
		ExrJob    ej = { fimg, 11, pix, ss, W, cal->centre[0], cal->centre[2], half, fv };
		parallel_for(pix, exr_row, &ej);
	}
	const double scale = ex->intensity > 0 ? 100.0 / ex->intensity : 1.0;
	for (size_t p = 0; p < (size_t)pix * pix; ++p) {
		const float* v = vt + p * NVIEW;
		const float* e = fv + p * 11;
		float*       m = maps + p * SIXWAY_MAP_CH;
		const double A = e[3], alb = A > 1e-3 ? e[4] / A / alb_front : 0.0;
		m[0] = e[0], m[1] = e[1], m[2] = e[2];
		for (int r = 0; r < 6; ++r) {
			const int a = RESP_ANGLE[r];
			double    V = 0, C[3] = { 0, 0, 0 };
			for (int j = 0; j < SIX_LIGHT_TERMS; ++j) {
				const double t = (j < 6 ? v[r * 6 + j] : j < NV ? v[36 + j - 6] : e[5 + r]) * alb;
				V += state->brightness[a][j] * t;
				for (int c = 0; c < 3; ++c)
					C[c] += state->colour[a][c][j] * t;
			}
			const double Cl = LW[0] * C[0] + LW[1] * C[1] + LW[2] * C[2];
			for (int c = 0; c < 3; ++c)
				m[3 + r * 3 + c] = (float)(fmax(V, 0.0) * scale * (Cl > 0 ? C[c] / Cl : state->tint[a][c]));
		}
		m[21] = e[4], m[22] = (float)A;
		m[23] = m[24] = 0.0f;
		const double m0 = v[38];
		if (m0 > 1e-4) { /* a uniform slab with the optical depth's mean and spread, as the volume's march */
			const double mean = v[39] / m0, sd = sqrt(fmax(v[40] / m0 - mean * mean, 0.0)) * 1.7320508;
			m[23] = (float)(mean + sd), m[24] = (float)(mean - sd);
		}
	}
	/* the light the explosion casts: the fire over the front picture, times each pixel's area */
	light[0] = light[1] = light[2] = 0;
	const double area = (W / PIC) * (W / PIC);
	for (size_t q = 0; q < (size_t)PIC * PIC; ++q)
		for (int c = 0; c < 3; ++c)
			light[c] += rd.ch[0][c][q] * area;
	for (int cam = 0; cam < 3; ++cam)
		for (int c = 0; c < 14; ++c)
			free(rd.ch[cam][c]);
	return 1;
}

typedef struct ViewJob {
	const float* in;
	int          n, channels;
	float*       out;
} ViewJob;

/* Plane x, in tiles of 32 x 32 (y, z): the reads and the writes then both stay in the cache. */
static void to_view_plane(void* p, int x, int thread) {
	(void)thread;
	const ViewJob* j = p;
	const int      n = j->n, channels = j->channels;
	for (int y0 = 0; y0 < n; y0 += 32)
		for (int z0 = 0; z0 < n; z0 += 32)
			for (int z = z0; z < z0 + 32 && z < n; ++z)
				for (int y = y0; y < y0 + 32 && y < n; ++y) {
					const float* s = j->in + at(n, x, y, z) * channels;
					float*       o = j->out + at(n, x, z, n - 1 - y) * channels;
					if (channels == 3)
						o[0] = s[0], o[1] = s[2], o[2] = -s[1];
					else
						o[0] = s[0];
				}
}

void six_light_to_view(const float* in, int n, int channels, float* out) {
	ViewJob j = { in, n, channels, out };
	parallel_for(n, to_view_plane, &j);
}
