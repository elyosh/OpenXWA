/*
 * The look's fit (volume_look.h). A port of look_match.py from the look study (explosion_bakes, step 0), with its
 * steps and numbers; its random samples are evenly spaced picks here. From pixels whose HDR values and EmberGen's
 * display of them are both known:
 *   1. the exposure at which the game's AgX comes closest to EmberGen's display (120 tries from 0.05 to 8);
 *   2. the brightness curve: for 39 bands of HDR luminance from 0.01 to 60 (with 200 pixels or more), the luminance at
 *      which AgX shows the band's own colours as bright as EmberGen does (the median); applied as a ratio on the colour,
 *      so the hue stays;
 *   3. the saturation grade: for 10 bands of the curved luminance and 5 ranks of saturation in each, the factor that
 *      gives AgX's display EmberGen's saturation at the same rank, so grey smoke stays grey and brown smoke stays brown;
 *      smoothed over 3 x 3 neighbours (in log), kept within 0.4 to 2.5. The renderer interpolates it in brightness and
 *      saturation, as steps showed as bands of colour.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "exr_read.h"
#include "volume_common.h"
#include "volume_look.h"

/* ---- the game's AgX punchy without its highlight ramp (aeron's present shader), then sRGB ---- */

static const double INSET[3][3]  = { { 0.842479062253094, 0.0784335999999992, 0.0792237451477643 },
									 { 0.0423282422610123, 0.878468636469772, 0.0784336 },
									 { 0.0423756549057051, 0.0784336, 0.879142973793104 } };
static const double OUTSET[3][3] = { { 1.19687900512017, -0.0980208811401368, -0.0990297440797205 },
									 { -0.0528968517574562, 1.15190312990417, -0.0989611768448433 },
									 { -0.0529716355144438, -0.0980434501171241, 1.15107367264116 } };
static const double LW[3]        = { 0.2126, 0.7152, 0.0722 };
#define MIN_EV -12.47393
#define MAX_EV 4.026069
#define PUNCHY_POWER 1.1
#define PUNCHY_SATURATION 1.3
#define EOTF 2.2

static double clamp01(double x) { return x < 0 ? 0 : x > 1 ? 1 : x; }

static double lum(const double c[3]) { return c[0] * LW[0] + c[1] * LW[1] + c[2] * LW[2]; }

static double agx_curve(double x) {
	const double x2 = x * x, x4 = x2 * x2;
	return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
}

/* What the screen shows for the scene colour `in`: AgX, then sRGB, 0 to 1 per channel. */
static void shown(const double in[3], double out[3]) {
	double a[3];
	for (int r = 0; r < 3; ++r) {
		double v = 0;
		for (int c = 0; c < 3; ++c)
			v += INSET[r][c] * fmax(in[c], 0.0);
		const double t = clamp01((log2(fmax(v, 1e-10)) - MIN_EV) / (MAX_EV - MIN_EV));
		a[r]           = pow(clamp01(agx_curve(t)), PUNCHY_POWER);
	}
	const double l = lum(a);
	for (int r = 0; r < 3; ++r)
		a[r] = l + PUNCHY_SATURATION * (a[r] - l);
	for (int r = 0; r < 3; ++r) {
		double v = 0;
		for (int c = 0; c < 3; ++c)
			v += OUTSET[r][c] * a[c];
		v      = clamp01(pow(fmax(v, 0.0), EOTF));
		out[r] = v <= 0.0031308 ? 12.92 * v : 1.055 * pow(v, 1 / 2.4) - 0.055;
	}
}

static double saturation(const double c[3]) {
	const double mx = fmax(c[0], fmax(c[1], c[2])), mn = fmin(c[0], fmin(c[1], c[2]));
	return (mx - mn) / fmax(mx, 1e-6);
}

/* The colour with its saturation times k around its luminance, less where a channel would go below 0. */
static void resaturate(const double in[3], double k, double out[3]) {
	const double l = lum(in);
	double       m = INFINITY;
	for (int c = 0; c < 3; ++c) {
		out[c] = l + k * (in[c] - l);
		if (in[c] - l < 0)
			m = fmin(m, l / fmax(l - in[c], 1e-9));
	}
	if (fmin(out[0], fmin(out[1], out[2])) < 0)
		for (int c = 0; c < 3; ++c)
			out[c] = l + fmin(k, m * 0.999) * (in[c] - l);
}

/* numpy's interp: x on the curve (xs increasing), the ends' values past them. */
static double interp(double x, const double* xs, const double* ys, int n) {
	if (x <= xs[0])
		return ys[0];
	if (x >= xs[n - 1])
		return ys[n - 1];
	int i = 0;
	while (x > xs[i + 1])
		++i;
	const double t = (x - xs[i]) / (xs[i + 1] - xs[i]);
	return ys[i] + t * (ys[i + 1] - ys[i]);
}

/* The look's brightness curve on a colour, with a slope of 1 past its ends. */
static void grade(const VolumeLook* look, const double in[3], double out[3]) {
	const double l = fmax(lum(in), 1e-6), x = log(l);
	const int    n = look->grade_count;
	double       y;
	if (x < look->log_in[0])
		y = look->log_out[0] + (x - look->log_in[0]);
	else if (x > look->log_in[n - 1])
		y = look->log_out[n - 1] + (x - look->log_in[n - 1]);
	else
		y = interp(x, look->log_in, look->log_out, n);
	const double s = exp(y) / l;
	for (int c = 0; c < 3; ++c)
		out[c] = in[c] * s;
}

/* The saturation factor of a colour after the brightness curve. */
static double factor(const VolumeLook* look, const double g[3]) {
	const double lg = log(fmax(lum(g), 1e-6)), s = saturation(g);
	double       idx[LOOK_BANDS];
	for (int i = 0; i < LOOK_BANDS; ++i)
		idx[i] = i;
	const double f  = interp(lg, look->lum_centres, idx, LOOK_BANDS);
	const int    i0 = (int)floor(f), i1 = i0 + 1 < LOOK_BANDS ? i0 + 1 : LOOK_BANDS - 1;
	const double t  = f - i0;
	return (1 - t) * interp(s, look->sat_centres[i0], look->factors[i0], LOOK_RANKS) +
		   t * interp(s, look->sat_centres[i1], look->factors[i1], LOOK_RANKS);
}

/* numpy's quantile (linear) of sorted values. */
static double quantile(const double* sorted, size_t n, double q) {
	const double p = q * (double)(n - 1);
	const size_t i = (size_t)floor(p);
	return i + 1 < n ? sorted[i] + (p - (double)i) * (sorted[i + 1] - sorted[i]) : sorted[n - 1];
}

/* ---- the fit ---- */

typedef struct Pix {
	double h[3], s[3];
} Pix;

int volume_look_fit(const float* hdr, const float* sdr, size_t count, VolumeLook* look, char* err, size_t err_size) {
	memset(look, 0, sizeof *look);
	if (count < 1000) {
		snprintf(err, err_size, "only %zu opaque pixels to fit the look on", count);
		return 0;
	}
	Pix* px = malloc(sizeof(Pix) * count);
	for (size_t p = 0; p < count; ++p)
		for (int c = 0; c < 3; ++c)
			px[p].h[c] = hdr[p * 3 + c], px[p].s[c] = sdr[p * 3 + c];
	double  out[3], tmp[3];
	double* work = malloc(sizeof(double) * (count > 3000 ? count : 3000));

	/* 1. the exposure, on 60000 pixels */
	{
		const size_t n    = count < 60000 ? count : 60000;
		double       best = INFINITY;
		for (int k = 0; k < 120; ++k) {
			const double e   = exp(log(0.05) + k * (log(8.0) - log(0.05)) / 119);
			double       sum = 0;
			for (size_t i = 0; i < n; ++i) {
				const Pix* q = &px[i * count / n];
				for (int c = 0; c < 3; ++c)
					tmp[c] = q->h[c] * e;
				shown(tmp, out);
				for (int c = 0; c < 3; ++c)
					sum += fabs(out[c] - q->s[c]);
			}
			if (sum / (3.0 * n) < best)
				best = sum / (3.0 * n), look->exposure = e;
		}
	}
	const double E = look->exposure;

	/* 2. the brightness curve, over 39 bands of HDR luminance */
	{
		const double lo_l = log(0.01), step = (log(60.0) - log(0.01)) / 39;
		size_t*      band_of = malloc(sizeof(size_t) * count);
		size_t       counts[39] = { 0 };
		for (size_t p = 0; p < count; ++p) {
			const double l = lum(px[p].h);
			int          b = l > 0 ? (int)floor((log(l) - lo_l) / step) : -1;
			band_of[p]     = b >= 0 && b < 39 ? (size_t)b : (size_t)-1;
			if (band_of[p] != (size_t)-1)
				++counts[b];
		}
		double gx[39], gy[39];
		int    ng  = 0;
		size_t* sel = malloc(sizeof(size_t) * count);
		for (int b = 0; b < 39; ++b) {
			if (counts[b] < 200)
				continue;
			size_t m = 0;
			for (size_t p = 0; p < count; ++p)
				if (band_of[p] == (size_t)b)
					sel[m++] = p;
			const size_t n = m < 3000 ? m : 3000;
			for (size_t i = 0; i < n; ++i)
				sel[i] = sel[i * m / n];
			for (size_t i = 0; i < n; ++i)
				work[i] = lum(px[sel[i]].s);
			const double target = median(work, n);
			double       lo = 1e-4, hi = 1e3;
			for (int it = 0; it < 50; ++it) {
				const double v = sqrt(lo * hi);
				for (size_t i = 0; i < n; ++i) {
					const Pix*   q = &px[sel[i]];
					const double l = lum(q->h);
					for (int c = 0; c < 3; ++c)
						tmp[c] = q->h[c] / l * v * E;
					shown(tmp, out);
					work[i] = lum(out);
				}
				if (median(work, n) < target)
					lo = v;
				else
					hi = v;
			}
			for (size_t i = 0; i < n; ++i)
				work[i] = lum(px[sel[i]].h);
			gx[ng] = log(median(work, n));
			gy[ng] = sqrt(lo * hi);
			++ng;
		}
		free(sel), free(band_of);
		if (ng < 2) {
			snprintf(err, err_size, "too few pixels in each band of brightness to fit the look");
			free(px), free(work);
			return 0;
		}
		for (int i = 1; i < ng; ++i)
			gy[i] = fmax(gy[i], gy[i - 1]);
		/* at most LOOK_GRADE_MAX points, spread over the curve, its ends kept */
		const int keep = ng < LOOK_GRADE_MAX ? ng : LOOK_GRADE_MAX;
		for (int i = 0; i < keep; ++i) {
			const int j       = keep > 1 ? (int)((long)i * (ng - 1) / (keep - 1)) : 0;
			look->log_in[i]  = gx[j];
			look->log_out[i] = log(gy[j]);
		}
		look->grade_count = keep;
	}

	/* 3. the saturation grade, over 10 bands of the curved luminance and 5 ranks of saturation */
	{
		double* G    = malloc(sizeof(double) * 3 * count);
		double* lg   = malloc(sizeof(double) * count);
		double* sin_ = malloc(sizeof(double) * count);
		double* sout = malloc(sizeof(double) * count);
		for (size_t p = 0; p < count; ++p) {
			grade(look, px[p].h, &G[p * 3]);
			lg[p]   = log(fmax(lum(&G[p * 3]), 1e-6));
			sin_[p] = saturation(&G[p * 3]);
			sout[p] = saturation(px[p].s);
		}
		double* sorted = malloc(sizeof(double) * count);
		memcpy(sorted, lg, sizeof(double) * count);
		qsort(sorted, count, sizeof(double), cmp_double);
		double edges[LOOK_BANDS + 1];
		for (int i = 0; i <= LOOK_BANDS; ++i)
			edges[i] = quantile(sorted, count, (double)i / LOOK_BANDS);
		size_t* inb  = malloc(sizeof(size_t) * count);
		double* bs   = malloc(sizeof(double) * count);
		double* bo   = malloc(sizeof(double) * count);
		double  k[LOOK_BANDS][LOOK_RANKS];
		for (int i = 0; i < LOOK_BANDS; ++i) {
			size_t m = 0;
			for (size_t p = 0; p < count; ++p)
				if (lg[p] >= edges[i] && lg[p] <= edges[i + 1])
					inb[m++] = p;
			for (size_t a = 0; a < m; ++a)
				work[a] = lg[inb[a]];
			look->lum_centres[i] = median(work, m);
			for (size_t a = 0; a < m; ++a)
				bs[a] = sin_[inb[a]], bo[a] = sout[inb[a]];
			qsort(bs, m, sizeof(double), cmp_double);
			qsort(bo, m, sizeof(double), cmp_double);
			for (int j = 0; j < LOOK_RANKS; ++j) {
				k[i][j]                 = 1;
				look->sat_centres[i][j] = 0;
				const double q0 = quantile(bs, m, (double)j / LOOK_RANKS), q1 = quantile(bs, m, (double)(j + 1) / LOOK_RANKS);
				size_t       sel[3000], n = 0, all = 0;
				for (size_t a = 0; a < m; ++a) {
					const double s = sin_[inb[a]];
					if (s >= q0 && s <= q1) {
						if (n < 3000)
							sel[n++] = inb[a];
						++all;
					}
				}
				if (all < 50)
					continue;
				for (size_t a = 0; a < n; ++a)
					work[a] = sin_[sel[a]];
				look->sat_centres[i][j] = median(work, n);
				/* EmberGen's saturation at the same rank, in the same band */
				const double target = quantile(bo, m, (j + 0.5) / LOOK_RANKS);
				double       lo = 0.3, hi = 4.0;
				for (int it = 0; it < 25; ++it) {
					const double f = sqrt(lo * hi);
					for (size_t a = 0; a < n; ++a) {
						resaturate(&G[sel[a] * 3], f, tmp);
						for (int c = 0; c < 3; ++c)
							tmp[c] *= E;
						shown(tmp, out);
						work[a] = saturation(out);
					}
					if (median(work, n) < target)
						lo = f;
					else
						hi = f;
				}
				k[i][j] = sqrt(lo * hi);
			}
		}
		/* smoothed: the mean of the 3 x 3 neighbours' logs, the edges repeated */
		for (int i = 0; i < LOOK_BANDS; ++i)
			for (int j = 0; j < LOOK_RANKS; ++j) {
				double sum = 0;
				for (int a = -1; a <= 1; ++a)
					for (int b = -1; b <= 1; ++b) {
						const int ii = i + a < 0 ? 0 : i + a >= LOOK_BANDS ? LOOK_BANDS - 1 : i + a;
						const int jj = j + b < 0 ? 0 : j + b >= LOOK_RANKS ? LOOK_RANKS - 1 : j + b;
						sum += log(fmin(fmax(k[ii][jj], 0.4), 2.5));
					}
				look->factors[i][j] = exp(sum / 9);
			}
		/* each band's saturations increase, for the interpolation */
		for (int i = 0; i < LOOK_BANDS; ++i) {
			double run = 0;
			for (int j = 0; j < LOOK_RANKS; ++j) {
				run                     = fmax(run, fmax(look->sat_centres[i][j], 1e-4));
				look->sat_centres[i][j] = run + j * 1e-6;
			}
		}
		free(G), free(lg), free(sin_), free(sout), free(sorted), free(inb), free(bs), free(bo);
	}

	/* how close it gets, over every pixel */
	double gap_agx = 0, gap_look = 0, g[3];
	for (size_t p = 0; p < count; ++p) {
		for (int c = 0; c < 3; ++c)
			tmp[c] = px[p].h[c] * E;
		shown(tmp, out);
		for (int c = 0; c < 3; ++c)
			gap_agx += fabs(out[c] - px[p].s[c]);
		grade(look, px[p].h, g);
		resaturate(g, factor(look, g), tmp);
		for (int c = 0; c < 3; ++c)
			tmp[c] *= E;
		shown(tmp, out);
		for (int c = 0; c < 3; ++c)
			gap_look += fabs(out[c] - px[p].s[c]);
	}
	look->error_agx  = gap_agx / (3.0 * count);
	look->error_look = gap_look / (3.0 * count);
	free(px), free(work);
	return 1;
}

/* ---- from an export ---- */

/* The frame numbers of a folder's EXR files (NAME_<frame>.exr), sorted, and the name before them. */
static int list_frames(const char* dir, char* prefix, size_t prefix_size, int** numbers) {
	int    count = 0;
	char** names = SDL_GlobDirectory(dir, "*.exr", 0, &count);
	int    n     = 0;
	*numbers     = malloc(sizeof(int) * (size_t)(count > 0 ? count : 1));
	prefix[0]    = 0;
	for (int i = 0; i < count; ++i) {
		const char* last = strrchr(names[i], '_');
		if (!last)
			continue;
		if (!prefix[0])
			snprintf(prefix, prefix_size, "%.*s", (int)(last - names[i] + 1), names[i]);
		(*numbers)[n++] = atoi(last + 1);
	}
	SDL_free(names);
	for (int i = 1; i < n; ++i)
		for (int j = i; j > 0 && (*numbers)[j] < (*numbers)[j - 1]; --j) {
			const int t      = (*numbers)[j];
			(*numbers)[j]     = (*numbers)[j - 1];
			(*numbers)[j - 1] = t;
		}
	return n;
}

/* Whether `s` holds `part`, whatever their case. */
static int has_part(const char* s, const char* part) {
	const size_t n = strlen(part);
	for (; *s; ++s)
		if (!SDL_strncasecmp(s, part, n))
			return 1;
	return 0;
}

/* The layer of cam_front's picture that holds EmberGen's display (its SDR output): the one with "SDR" in its name and
 * R, G and B channels, the one named after Render All if there are several. Returns 1 and its name, or 0 with the
 * layers found in err. */
static int find_sdr_layer(const char* path, char* layer, size_t layer_size, char* err, size_t err_size) {
	char**    names = NULL;
	const int count = exr_channel_names(path, &names, err, err_size);
	if (count < 0)
		return 0;
	int found = 0;
	layer[0]  = 0;
	for (int c = 0; c < count; ++c) {
		const char*  dot = strrchr(names[c], '.');
		const size_t len = dot ? (size_t)(dot - names[c]) : 0;
		char         l[256];
		if (!dot || strcmp(dot, ".R") || len >= sizeof l)
			continue;
		snprintf(l, sizeof l, "%.*s", (int)len, names[c]);
		if (!has_part(l, "SDR"))
			continue;
		int g = 0, b = 0;
		for (int d = 0; d < count; ++d)
			if (!strncmp(names[d], l, len) && names[d][len] == '.')
				g |= !strcmp(names[d] + len, ".G"), b |= !strcmp(names[d] + len, ".B");
		if (g && b && (!found || (has_part(l, "Render All") && !has_part(layer, "Render All"))))
			snprintf(layer, layer_size, "%s", l), found = 1;
	}
	if (!found) {
		size_t at = (size_t)snprintf(err, err_size, "%s: no SDR layer (EmberGen's display of Render All); its layers:", path);
		const char* last     = NULL;
		int         last_len = 0;
		for (int c = 0; c < count && at < err_size; ++c) {
			const char* dot = strrchr(names[c], '.');
			const int   len = dot ? (int)(dot - names[c]) : (int)strlen(names[c]);
			if (!last || last_len != len || strncmp(last, names[c], (size_t)len))
				at += (size_t)snprintf(err + at, err_size - at, "%s \"%.*s\"", last ? "," : "", len, names[c]);
			last = names[c], last_len = len;
		}
	}
	for (int c = 0; c < count; ++c)
		free(names[c]);
	free(names);
	return found;
}

typedef struct LookRead {
	const char* dir;
	const char* prefix;
	const char* const* channels; /* Render All's R, G, B and A, then the SDR layer's R, G and B */
	const int*  frames;
	float **    hdr, **sdr;      /* per frame: RGBA and RGB, row by row */
	int*        size;
	char        err[512];
	int         failed;
} LookRead;

static void read_frame(void* ctx, int i, int thread) {
	(void)thread;
	LookRead* r = ctx;
	char      path[1200], err[512];
	float*    ch[7];
	int       w = 0, h = 0;
	snprintf(path, sizeof path, "%s/cam_front/%s%d.exr", r->dir, r->prefix, r->frames[i]);
	if (!exr_read_channels(path, 7, r->channels, &w, &h, ch, err, sizeof err)) {
		snprintf(r->err, sizeof r->err, "%s", err), r->failed = 1;
		return;
	}
	r->size[i] = w * h;
	r->hdr[i]  = malloc(sizeof(float) * 4 * (size_t)w * h);
	r->sdr[i]  = malloc(sizeof(float) * 3 * (size_t)w * h);
	for (size_t p = 0; p < (size_t)w * h; ++p) {
		for (int c = 0; c < 4; ++c)
			r->hdr[i][p * 4 + c] = ch[c][p];
		for (int c = 0; c < 3; ++c)
			r->sdr[i][p * 3 + c] = ch[4 + c][p];
	}
	for (int c = 0; c < 7; ++c)
		free(ch[c]);
}

int volume_look_from_export(const char* export_dir, VolumeLook* look, char* err, size_t err_size) {
	char dir[1100], prefix[256], path[1400], layer[256];
	int* numbers = NULL;
	snprintf(dir, sizeof dir, "%s/cam_front", export_dir);
	const int all = list_frames(dir, prefix, sizeof prefix, &numbers);
	if (all < 1) {
		snprintf(err, err_size, "%s: no pictures to fit the look on", dir);
		free(numbers);
		return 0;
	}
	/* up to 20 frames, spread evenly */
	const int nf = all < 20 ? all : 20;
	int       frames[20];
	for (int i = 0; i < nf; ++i)
		frames[i] = numbers[(long)i * all / nf];
	free(numbers);
	snprintf(path, sizeof path, "%s/%s%d.exr", dir, prefix, frames[0]);
	if (!find_sdr_layer(path, layer, sizeof layer, err, err_size))
		return 0;
	char        names[3][300];
	const char* channels[7] = { "Render All.R", "Render All.G", "Render All.B", "Render All.A", names[0], names[1], names[2] };
	for (int c = 0; c < 3; ++c)
		snprintf(names[c], sizeof names[c], "%s.%c", layer, "RGB"[c]);
	float *  hdr[20] = { 0 }, *sdr[20] = { 0 };
	int      size[20] = { 0 };
	LookRead r       = { export_dir, prefix, channels, frames, hdr, sdr, size, "", 0 };
	parallel_for(nf, read_frame, &r);
	int ok = !r.failed;
	if (!ok)
		snprintf(err, err_size, "%s", r.err);
	/* the opaque pixels, frame after frame */
	size_t count = 0;
	for (int i = 0; ok && i < nf; ++i)
		for (int p = 0; p < size[i]; ++p)
			count += hdr[i][(size_t)p * 4 + 3] > 0.98f;
	float *h = NULL, *s = NULL;
	if (ok) {
		h            = malloc(sizeof(float) * 3 * (count ? count : 1));
		s            = malloc(sizeof(float) * 3 * (count ? count : 1));
		size_t m     = 0;
		for (int i = 0; i < nf; ++i)
			for (int p = 0; p < size[i]; ++p)
				if (hdr[i][(size_t)p * 4 + 3] > 0.98f) {
					for (int c = 0; c < 3; ++c)
						h[m * 3 + c] = hdr[i][(size_t)p * 4 + c], s[m * 3 + c] = sdr[i][(size_t)p * 3 + c];
					++m;
				}
		ok = volume_look_fit(h, s, count, look, err, err_size);
		look->frames = nf;
		snprintf(look->sdr_layer, sizeof look->sdr_layer, "%s", layer);
	}
	for (int i = 0; i < nf; ++i)
		free(hdr[i]), free(sdr[i]);
	free(h), free(s);
	return ok;
}

/* ---- the JSON ---- */

static void write_list(FILE* f, const double* v, int n) {
	fputc('[', f);
	for (int i = 0; i < n; ++i)
		fprintf(f, "%s%.10g", i ? ", " : "", v[i]);
	fputc(']', f);
}

void volume_look_write(FILE* f, const VolumeLook* look, const char* indent) {
	fprintf(f, "%s{\n", indent);
	fprintf(f, "%s \"exposure\": %.10g,\n", indent, look->exposure);
	fprintf(f, "%s \"agx\": {\"punchy_power\": %g, \"punchy_saturation\": %g, \"eotf\": %g, \"highlight_ramp\": false},\n", indent,
			PUNCHY_POWER, PUNCHY_SATURATION, EOTF);
	fprintf(f, "%s \"luminance_grade\": {\n%s  \"log_in\": ", indent, indent);
	write_list(f, look->log_in, look->grade_count);
	fprintf(f, ",\n%s  \"log_out\": ", indent);
	write_list(f, look->log_out, look->grade_count);
	fprintf(f, ",\n%s  \"outside\": \"slope 1 in log beyond the ends\"\n%s },\n", indent, indent);
	fprintf(f, "%s \"saturation_grade\": {\n%s  \"log_lum_centres\": ", indent, indent);
	write_list(f, look->lum_centres, LOOK_BANDS);
	fprintf(f, ",\n%s  \"sat_centres\": [", indent);
	for (int i = 0; i < LOOK_BANDS; ++i) {
		fprintf(f, "%s", i ? ", " : "");
		write_list(f, look->sat_centres[i], LOOK_RANKS);
	}
	fprintf(f, "],\n%s  \"factors\": [", indent);
	for (int i = 0; i < LOOK_BANDS; ++i) {
		fprintf(f, "%s", i ? ", " : "");
		write_list(f, look->factors[i], LOOK_RANKS);
	}
	fprintf(f, "],\n%s  \"luminance_weights\": ", indent);
	write_list(f, LW, 3);
	fprintf(f, "\n%s }\n%s}\n", indent, indent);
}

int volume_look_main(int argc, char** argv) {
	if (argc != 4) {
		fprintf(stderr, "usage: volume_bake look EXPORT_DIR OUT_JSON\n");
		return 2;
	}
	g_threads = SDL_GetNumLogicalCPUCores();
	g_threads = g_threads < 1 ? 1 : g_threads > MAX_THREADS ? MAX_THREADS : g_threads;
	VolumeLook   look;
	char         err[600];
	const double t0 = now_s();
	if (!volume_look_from_export(argv[2], &look, err, sizeof err)) {
		fprintf(stderr, "%s\n", err);
		return 1;
	}
	FILE* f = fopen(argv[3], "w");
	if (!f) {
		fprintf(stderr, "%s: can't be written\n", argv[3]);
		return 1;
	}
	volume_look_write(f, &look, "");
	fclose(f);
	printf("LOOK fitted on %d frames, from the layer \"%s\": exposure %.4f; the mean gap to EmberGen's display is %.4f "
		   "with the look, %.4f without it (%.1f s)\n",
		   look.frames, look.sdr_layer, look.exposure, look.error_look, look.error_agx, now_s() - t0);
	return 0;
}
