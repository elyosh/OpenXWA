/*
 * The look of a six-way flipbook (sixway_look.h). A port of look_match.py from the look study (explosion_bakes, step 0)
 * with its steps and numbers; where it drew random samples, this takes evenly spaced ones. From pixels whose HDR
 * values and EmberGen's display of them are both known, it fits:
 *   1. the exposure at which the game's AgX comes closest to EmberGen's display (120 tries from 0.05 to 8);
 *   2. the brightness curve: for 39 bands of HDR luminance from 0.01 to 60 that hold 200 pixels or more, the luminance
 *      at which AgX shows the band's colours as bright as EmberGen does (their median). The renderer applies it as a
 *      ratio on the colour, so the hue stays;
 *   3. the saturation grade: for 10 bands of the luminance after the curve, and 5 ranks of saturation in each, the
 *      factor that gives AgX's display EmberGen's saturation at the same rank, so grey smoke stays grey and brown
 *      smoke stays brown. The factors are smoothed over their 3 x 3 neighbours (in log) and kept within 0.4 to 2.5.
 *      The renderer interpolates them over brightness and saturation, since steps showed as bands of colour.
 */
#include "sixway_look.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "exr_read.h"
#include "grid_math.h"
#include "tool_threads.h"

/* ---- The game's AgX "punchy", without its highlight ramp (aeron's present shader), then sRGB ---- */

static const double AGX_INSET[3][3]  = { { 0.842479062253094, 0.0784335999999992, 0.0792237451477643 },
										 { 0.0423282422610123, 0.878468636469772, 0.0784336 },
										 { 0.0423756549057051, 0.0784336, 0.879142973793104 } };
static const double AGX_OUTSET[3][3] = { { 1.19687900512017, -0.0980208811401368, -0.0990297440797205 },
										 { -0.0528968517574562, 1.15190312990417, -0.0989611768448433 },
										 { -0.0529716355144438, -0.0980434501171241, 1.15107367264116 } };
static const double LUMINANCE[3]     = { 0.2126, 0.7152, 0.0722 };
#define AGX_MIN_EV -12.47393
#define AGX_MAX_EV 4.026069
#define PUNCHY_POWER 1.1
#define PUNCHY_SATURATION 1.3
#define DISPLAY_GAMMA 2.2

/* The fit's opaque pixels: alpha over this. */
#define OPAQUE_ALPHA 0.98f
/* The frames the fit reads, at most. */
#define LOOK_FRAMES 20

static double clamp01(double x) {
	return x < 0 ? 0 : x > 1 ? 1 : x;
}

static double luminance(const double rgb[3]) {
	return rgb[0] * LUMINANCE[0] + rgb[1] * LUMINANCE[1] + rgb[2] * LUMINANCE[2];
}

static double agx_curve(double x) {
	const double x2 = x * x, x4 = x2 * x2;
	return 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
}

/* What the screen shows for the scene colour `in`: AgX, then sRGB, 0 to 1 per channel. */
static void shown(const double in[3], double out[3]) {
	double agx[3];
	for (int r = 0; r < 3; ++r) {
		double v = 0;
		for (int c = 0; c < 3; ++c)
			v += AGX_INSET[r][c] * fmax(in[c], 0.0);
		const double t = clamp01((log2(fmax(v, 1e-10)) - AGX_MIN_EV) / (AGX_MAX_EV - AGX_MIN_EV));
		agx[r]         = pow(clamp01(agx_curve(t)), PUNCHY_POWER);
	}
	const double l = luminance(agx);
	for (int r = 0; r < 3; ++r)
		agx[r] = l + PUNCHY_SATURATION * (agx[r] - l);
	for (int r = 0; r < 3; ++r) {
		double v = 0;
		for (int c = 0; c < 3; ++c)
			v += AGX_OUTSET[r][c] * agx[c];
		v      = clamp01(pow(fmax(v, 0.0), DISPLAY_GAMMA));
		out[r] = v <= 0.0031308 ? 12.92 * v : 1.055 * pow(v, 1 / 2.4) - 0.055;
	}
}

/* ---- The look on a colour, as the renderer applies it ---- */

static double saturation(const double rgb[3]) {
	const double highest = fmax(rgb[0], fmax(rgb[1], rgb[2])), lowest = fmin(rgb[0], fmin(rgb[1], rgb[2]));
	return (highest - lowest) / fmax(highest, 1e-6);
}

/* The colour with its saturation times `factor` around its luminance, less where a channel would go below 0. */
static void resaturate(const double in[3], double factor, double out[3]) {
	const double l     = luminance(in);
	double       limit = INFINITY;
	for (int c = 0; c < 3; ++c) {
		out[c] = l + factor * (in[c] - l);
		if (in[c] - l < 0)
			limit = fmin(limit, l / fmax(l - in[c], 1e-9));
	}
	if (fmin(out[0], fmin(out[1], out[2])) < 0)
		for (int c = 0; c < 3; ++c)
			out[c] = l + fmin(factor, limit * 0.999) * (in[c] - l);
}

/* numpy's interp: x on the curve (xs increasing), the ends' values past them. */
static double interpolate(double x, const double* xs, const double* ys, int n) {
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

/* The look's brightness curve on a colour, with a slope of 1 (in log) past its ends. */
static void apply_curve(const SixwayLook* look, const double in[3], double out[3]) {
	const double l = fmax(luminance(in), 1e-6), x = log(l);
	const int    n = look->curve_points;
	double       y;
	if (x < look->curve_in[0])
		y = look->curve_out[0] + (x - look->curve_in[0]);
	else if (x > look->curve_in[n - 1])
		y = look->curve_out[n - 1] + (x - look->curve_in[n - 1]);
	else
		y = interpolate(x, look->curve_in, look->curve_out, n);
	const double scale = exp(y) / l;
	for (int c = 0; c < 3; ++c)
		out[c] = in[c] * scale;
}

/* The saturation factor of a colour after the brightness curve. */
static double saturation_factor(const SixwayLook* look, const double curved[3]) {
	const double log_luminance = log(fmax(luminance(curved), 1e-6)), s = saturation(curved);
	double       band_index[LOOK_BANDS];
	for (int i = 0; i < LOOK_BANDS; ++i)
		band_index[i] = i;
	const double band  = interpolate(log_luminance, look->band_luminance, band_index, LOOK_BANDS);
	const int    lower = (int)floor(band), upper = lower + 1 < LOOK_BANDS ? lower + 1 : LOOK_BANDS - 1;
	const double t     = band - lower;
	return (1 - t) * interpolate(s, look->band_saturation[lower], look->band_factor[lower], LOOK_RANKS) +
		   t * interpolate(s, look->band_saturation[upper], look->band_factor[upper], LOOK_RANKS);
}

/* ---- The fit ---- */

typedef struct LookPixel {
	double hdr[3], sdr[3];
} LookPixel;

static int compare_doubles(const void* a, const void* b) {
	const double x = *(const double*)a, y = *(const double*)b;
	return x < y ? -1 : x > y;
}

/* numpy's quantile (linear) of sorted values. */
static double quantile(const double* sorted, size_t n, double q) {
	const double at = q * (double)(n - 1);
	const size_t i  = (size_t)floor(at);
	return i + 1 < n ? sorted[i] + (at - (double)i) * (sorted[i + 1] - sorted[i]) : sorted[n - 1];
}

/* 1. The exposure at which AgX's display is closest to EmberGen's, on up to 60000 pixels. */
static double fit_exposure(const LookPixel* pixels, size_t count) {
	const size_t samples  = count < 60000 ? count : 60000;
	double       best_gap = INFINITY, exposure = 0;
	for (int k = 0; k < 120; ++k) {
		const double e   = exp(log(0.05) + k * (log(8.0) - log(0.05)) / 119);
		double       gap = 0;
		for (size_t i = 0; i < samples; ++i) {
			const LookPixel* p = &pixels[i * count / samples];
			double           scene[3], display[3];
			for (int c = 0; c < 3; ++c)
				scene[c] = p->hdr[c] * e;
			shown(scene, display);
			for (int c = 0; c < 3; ++c)
				gap += fabs(display[c] - p->sdr[c]);
		}
		if (gap / (3.0 * samples) < best_gap)
			best_gap = gap / (3.0 * samples), exposure = e;
	}
	return exposure;
}

#define CURVE_BANDS 39

/* The luminance at which AgX shows these pixels' colours (`picked`, n of them) as bright as EmberGen does, in median.
 * `work` holds n doubles. */
static double band_luminance_out(const LookPixel* pixels, const size_t* picked, size_t n, double exposure, double* work) {
	for (size_t i = 0; i < n; ++i)
		work[i] = luminance(pixels[picked[i]].sdr);
	const double target = median(work, n);
	double       low = 1e-4, high = 1e3;
	for (int step = 0; step < 50; ++step) {
		const double v = sqrt(low * high);
		for (size_t i = 0; i < n; ++i) {
			const LookPixel* p = &pixels[picked[i]];
			const double     l = luminance(p->hdr);
			double           scene[3], display[3];
			for (int c = 0; c < 3; ++c)
				scene[c] = p->hdr[c] / l * v * exposure;
			shown(scene, display);
			work[i] = luminance(display);
		}
		if (median(work, n) < target)
			low = v;
		else
			high = v;
	}
	return sqrt(low * high);
}

/* 2. The brightness curve, over 39 bands of HDR luminance. Returns 0 with fewer than 2 bands of 200 pixels. */
static int fit_curve(const LookPixel* pixels, size_t count, SixwayLook* look, double* work) {
	const double low = log(0.01), width = (log(60.0) - log(0.01)) / CURVE_BANDS;
	size_t*      band_of = malloc(sizeof(size_t) * count);
	size_t       in_band[CURVE_BANDS] = { 0 };
	for (size_t p = 0; p < count; ++p) {
		const double l    = luminance(pixels[p].hdr);
		const int    band = l > 0 ? (int)floor((log(l) - low) / width) : -1;
		band_of[p]        = band >= 0 && band < CURVE_BANDS ? (size_t)band : (size_t)-1;
		if (band_of[p] != (size_t)-1)
			++in_band[band];
	}
	double  curve_in[CURVE_BANDS], curve_out[CURVE_BANDS];
	int     points = 0;
	size_t* picked = malloc(sizeof(size_t) * count);
	for (int band = 0; band < CURVE_BANDS; ++band) {
		if (in_band[band] < 200)
			continue;
		size_t m = 0;
		for (size_t p = 0; p < count; ++p)
			if (band_of[p] == (size_t)band)
				picked[m++] = p;
		/* at most 3000, evenly spaced */
		const size_t n = m < 3000 ? m : 3000;
		for (size_t i = 0; i < n; ++i)
			picked[i] = picked[i * m / n];
		curve_out[points] = band_luminance_out(pixels, picked, n, look->exposure, work);
		for (size_t i = 0; i < n; ++i)
			work[i] = luminance(pixels[picked[i]].hdr);
		curve_in[points] = log(median(work, n));
		++points;
	}
	free(picked), free(band_of);
	if (points < 2)
		return 0;
	/* the curve never goes down */
	for (int i = 1; i < points; ++i)
		curve_out[i] = fmax(curve_out[i], curve_out[i - 1]);
	/* at most LOOK_CURVE_MAX points, spread over the curve, its ends kept */
	const int kept = points < LOOK_CURVE_MAX ? points : LOOK_CURVE_MAX;
	for (int i = 0; i < kept; ++i) {
		const int from     = kept > 1 ? (int)((long)i * (points - 1) / (kept - 1)) : 0;
		look->curve_in[i]  = curve_in[from];
		look->curve_out[i] = log(curve_out[from]);
	}
	look->curve_points = kept;
	return 1;
}

/* The pixels after the brightness curve, which the saturation grade is fitted on. */
typedef struct CurvedPixels {
	double* rgb;           /* 3 per pixel */
	double* log_luminance; /* the luminance's log */
	double* saturation;
	double* sdr_saturation; /* EmberGen's display's */
} CurvedPixels;

/* The factor that gives AgX's display of the pixels `picked` (n of them) EmberGen's saturation `target`, in median.
 * `work` holds n doubles. */
static double rank_factor(const CurvedPixels* curved, const size_t* picked, size_t n, double target, double exposure, double* work) {
	double low = 0.3, high = 4.0;
	for (int step = 0; step < 25; ++step) {
		const double f = sqrt(low * high);
		for (size_t a = 0; a < n; ++a) {
			double scene[3], display[3];
			resaturate(&curved->rgb[picked[a] * 3], f, scene);
			for (int c = 0; c < 3; ++c)
				scene[c] *= exposure;
			shown(scene, display);
			work[a] = saturation(display);
		}
		if (median(work, n) < target)
			low = f;
		else
			high = f;
	}
	return sqrt(low * high);
}

/* One band of the saturation grade: its luminance, and its ranks' saturations and factors (1 for a rank of fewer than
 * 50 pixels). `in_band`: its m pixels. */
static void fit_band(const CurvedPixels* curved, const size_t* in_band, size_t m, double exposure, SixwayLook* look, int band,
					 double factors[LOOK_RANKS], double* work, double* sorted_in, double* sorted_out) {
	for (size_t a = 0; a < m; ++a)
		work[a] = curved->log_luminance[in_band[a]];
	look->band_luminance[band] = median(work, m);
	for (size_t a = 0; a < m; ++a)
		sorted_in[a] = curved->saturation[in_band[a]], sorted_out[a] = curved->sdr_saturation[in_band[a]];
	qsort(sorted_in, m, sizeof(double), compare_doubles);
	qsort(sorted_out, m, sizeof(double), compare_doubles);
	for (int rank = 0; rank < LOOK_RANKS; ++rank) {
		factors[rank]                     = 1;
		look->band_saturation[band][rank] = 0;
		const double low  = quantile(sorted_in, m, (double)rank / LOOK_RANKS);
		const double high = quantile(sorted_in, m, (double)(rank + 1) / LOOK_RANKS);
		size_t       picked[3000], n = 0, all = 0;
		for (size_t a = 0; a < m; ++a) {
			const double s = curved->saturation[in_band[a]];
			if (s >= low && s <= high) {
				if (n < 3000)
					picked[n++] = in_band[a];
				++all;
			}
		}
		if (all < 50)
			continue;
		for (size_t a = 0; a < n; ++a)
			work[a] = curved->saturation[picked[a]];
		look->band_saturation[band][rank] = median(work, n);
		/* EmberGen's saturation at the same rank, in the same band */
		const double target = quantile(sorted_out, m, (rank + 0.5) / LOOK_RANKS);
		factors[rank]       = rank_factor(curved, picked, n, target, exposure, work);
	}
}

/* The factors smoothed: the mean of their 3 x 3 neighbours' logs (the edges repeated), each kept within 0.4 to 2.5. */
static void smooth_factors(const double factors[LOOK_BANDS][LOOK_RANKS], SixwayLook* look) {
	for (int i = 0; i < LOOK_BANDS; ++i)
		for (int j = 0; j < LOOK_RANKS; ++j) {
			double sum = 0;
			for (int a = -1; a <= 1; ++a)
				for (int b = -1; b <= 1; ++b) {
					const int band = i + a < 0 ? 0 : i + a >= LOOK_BANDS ? LOOK_BANDS - 1 : i + a;
					const int rank = j + b < 0 ? 0 : j + b >= LOOK_RANKS ? LOOK_RANKS - 1 : j + b;
					sum += log(fmin(fmax(factors[band][rank], 0.4), 2.5));
				}
			look->band_factor[i][j] = exp(sum / 9);
		}
}

/* 3. The saturation grade, over 10 bands of the luminance after the curve and 5 ranks of saturation. */
static void fit_saturation(const LookPixel* pixels, size_t count, SixwayLook* look, double* work) {
	CurvedPixels curved = { malloc(sizeof(double) * 3 * count), malloc(sizeof(double) * count), malloc(sizeof(double) * count),
							malloc(sizeof(double) * count) };
	for (size_t p = 0; p < count; ++p) {
		apply_curve(look, pixels[p].hdr, &curved.rgb[p * 3]);
		curved.log_luminance[p]  = log(fmax(luminance(&curved.rgb[p * 3]), 1e-6));
		curved.saturation[p]     = saturation(&curved.rgb[p * 3]);
		curved.sdr_saturation[p] = saturation(pixels[p].sdr);
	}
	/* the bands: quantiles of the luminance */
	double* sorted = malloc(sizeof(double) * count);
	memcpy(sorted, curved.log_luminance, sizeof(double) * count);
	qsort(sorted, count, sizeof(double), compare_doubles);
	double edges[LOOK_BANDS + 1];
	for (int i = 0; i <= LOOK_BANDS; ++i)
		edges[i] = quantile(sorted, count, (double)i / LOOK_BANDS);
	size_t* in_band    = malloc(sizeof(size_t) * count);
	double* sorted_in  = malloc(sizeof(double) * count);
	double* sorted_out = malloc(sizeof(double) * count);
	double  factors[LOOK_BANDS][LOOK_RANKS];
	for (int band = 0; band < LOOK_BANDS; ++band) {
		size_t m = 0;
		for (size_t p = 0; p < count; ++p)
			if (curved.log_luminance[p] >= edges[band] && curved.log_luminance[p] <= edges[band + 1])
				in_band[m++] = p;
		fit_band(&curved, in_band, m, look->exposure, look, band, factors[band], work, sorted_in, sorted_out);
	}
	smooth_factors((const double(*)[LOOK_RANKS])factors, look);
	/* each band's saturations increase, for the interpolation */
	for (int band = 0; band < LOOK_BANDS; ++band) {
		double highest = 0;
		for (int rank = 0; rank < LOOK_RANKS; ++rank) {
			highest                           = fmax(highest, fmax(look->band_saturation[band][rank], 1e-4));
			look->band_saturation[band][rank] = highest + rank * 1e-6;
		}
	}
	free(curved.rgb), free(curved.log_luminance), free(curved.saturation), free(curved.sdr_saturation);
	free(sorted), free(in_band), free(sorted_in), free(sorted_out);
}

/* How close the display gets to EmberGen's over every pixel, with AgX alone and with the look. */
static void measure_gaps(const LookPixel* pixels, size_t count, SixwayLook* look) {
	double gap_agx = 0, gap_look = 0;
	for (size_t p = 0; p < count; ++p) {
		double scene[3], display[3], curved[3];
		for (int c = 0; c < 3; ++c)
			scene[c] = pixels[p].hdr[c] * look->exposure;
		shown(scene, display);
		for (int c = 0; c < 3; ++c)
			gap_agx += fabs(display[c] - pixels[p].sdr[c]);
		apply_curve(look, pixels[p].hdr, curved);
		resaturate(curved, saturation_factor(look, curved), scene);
		for (int c = 0; c < 3; ++c)
			scene[c] *= look->exposure;
		shown(scene, display);
		for (int c = 0; c < 3; ++c)
			gap_look += fabs(display[c] - pixels[p].sdr[c]);
	}
	look->gap_agx  = gap_agx / (3.0 * count);
	look->gap_look = gap_look / (3.0 * count);
}

int sixway_look_fit(const float* hdr, const float* sdr, size_t count, SixwayLook* look, char* err, size_t err_size) {
	memset(look, 0, sizeof *look);
	if (count < 1000) {
		snprintf(err, err_size, "only %zu opaque pixels to fit the look on", count);
		return 0;
	}
	LookPixel* pixels = malloc(sizeof(LookPixel) * count);
	for (size_t p = 0; p < count; ++p)
		for (int c = 0; c < 3; ++c)
			pixels[p].hdr[c] = hdr[p * 3 + c], pixels[p].sdr[c] = sdr[p * 3 + c];
	double* work   = malloc(sizeof(double) * (count > 3000 ? count : 3000));
	look->exposure = fit_exposure(pixels, count);
	const int ok   = fit_curve(pixels, count, look, work);
	if (!ok)
		snprintf(err, err_size, "too few pixels in each band of brightness to fit the look");
	else {
		fit_saturation(pixels, count, look, work);
		measure_gaps(pixels, count, look);
	}
	free(pixels), free(work);
	return ok;
}

/* ---- From an export ---- */

/* The frame numbers of a folder's EXR files (NAME_<frame>.exr), sorted, and the name before them. */
static int list_frames(const char* dir, char* prefix, size_t prefix_size, int** numbers) {
	int    count = 0;
	char** names = SDL_GlobDirectory(dir, "*.exr", 0, &count);
	int    found = 0;
	*numbers     = malloc(sizeof(int) * (size_t)(count > 0 ? count : 1));
	prefix[0]    = 0;
	for (int i = 0; i < count; ++i) {
		const char* last = strrchr(names[i], '_');
		if (!last)
			continue;
		if (!prefix[0])
			snprintf(prefix, prefix_size, "%.*s", (int)(last - names[i] + 1), names[i]);
		(*numbers)[found++] = atoi(last + 1);
	}
	SDL_free(names);
	for (int i = 1; i < found; ++i)
		for (int j = i; j > 0 && (*numbers)[j] < (*numbers)[j - 1]; --j) {
			const int swap    = (*numbers)[j];
			(*numbers)[j]     = (*numbers)[j - 1];
			(*numbers)[j - 1] = swap;
		}
	return found;
}

/* Whether `text` holds `part`, in any case. */
static int has_part(const char* text, const char* part) {
	const size_t length = strlen(part);
	for (; *text; ++text)
		if (!SDL_strncasecmp(text, part, length))
			return 1;
	return 0;
}

/* Whether the channels hold `layer`.G and `layer`.B. */
static int has_green_and_blue(char* const* channels, int count, const char* layer) {
	const size_t length = strlen(layer);
	int          green = 0, blue = 0;
	for (int c = 0; c < count; ++c)
		if (!strncmp(channels[c], layer, length) && channels[c][length] == '.')
			green |= !strcmp(channels[c] + length, ".G"), blue |= !strcmp(channels[c] + length, ".B");
	return green && blue;
}

/* The reason for no SDR layer: the picture's layers, each named once. */
static void list_layers(const char* path, char* const* channels, int count, char* err, size_t err_size) {
	size_t      at          = (size_t)snprintf(err, err_size, "%s: no SDR layer (EmberGen's display of Render All); its layers:", path);
	const char* last        = NULL;
	int         last_length = 0;
	for (int c = 0; c < count && at < err_size; ++c) {
		const char* dot    = strrchr(channels[c], '.');
		const int   length = dot ? (int)(dot - channels[c]) : (int)strlen(channels[c]);
		if (!last || last_length != length || strncmp(last, channels[c], (size_t)length))
			at += (size_t)snprintf(err + at, err_size - at, "%s \"%.*s\"", last ? "," : "", length, channels[c]);
		last = channels[c], last_length = length;
	}
}

/* The layer of cam_front's picture that holds EmberGen's display (its SDR output): one with "SDR" in its name and R,
 * G and B channels, preferring one named after Render All. Returns 1 and its name, or 0 with the layers found in err.
 */
static int find_sdr_layer(const char* path, char* layer, size_t layer_size, char* err, size_t err_size) {
	char**    channels = NULL;
	const int count    = exr_channel_names(path, &channels, err, err_size);
	if (count < 0)
		return 0;
	int found = 0;
	layer[0]  = 0;
	for (int c = 0; c < count; ++c) {
		const char*  dot    = strrchr(channels[c], '.');
		const size_t length = dot ? (size_t)(dot - channels[c]) : 0;
		char         name[256];
		if (!dot || strcmp(dot, ".R") || length >= sizeof name)
			continue;
		snprintf(name, sizeof name, "%.*s", (int)length, channels[c]);
		const int better = !found || (has_part(name, "Render All") && !has_part(layer, "Render All"));
		if (has_part(name, "SDR") && has_green_and_blue(channels, count, name) && better)
			snprintf(layer, layer_size, "%s", name), found = 1;
	}
	if (!found)
		list_layers(path, channels, count, err, err_size);
	for (int c = 0; c < count; ++c)
		free(channels[c]);
	free(channels);
	return found;
}

/* The pictures of the fit's frames, read at the same time. */
typedef struct LookFrames {
	const char*        export_dir;
	const char*        prefix;
	const char* const* channels; /* Render All's R, G, B and A, then the SDR layer's R, G and B */
	const int*         numbers;
	float**            hdr; /* per frame: RGBA per pixel, row by row */
	float**            sdr; /* RGB per pixel */
	int*               pixels;
	char               err[512];
	int                failed;
} LookFrames;

static void read_look_frame(void* context, int i, int thread) {
	(void)thread;
	LookFrames* frames = context;
	char        path[1200], err[512];
	float*      planes[7];
	int         width = 0, height = 0;
	snprintf(path, sizeof path, "%s/cam_front/%s%d.exr", frames->export_dir, frames->prefix, frames->numbers[i]);
	if (!exr_read_channels(path, 7, frames->channels, &width, &height, planes, err, sizeof err)) {
		snprintf(frames->err, sizeof frames->err, "%s", err), frames->failed = 1;
		return;
	}
	const size_t pixels = (size_t)width * height;
	frames->pixels[i]   = width * height;
	frames->hdr[i]      = malloc(sizeof(float) * 4 * pixels);
	frames->sdr[i]      = malloc(sizeof(float) * 3 * pixels);
	for (size_t p = 0; p < pixels; ++p) {
		for (int c = 0; c < 4; ++c)
			frames->hdr[i][p * 4 + c] = planes[c][p];
		for (int c = 0; c < 3; ++c)
			frames->sdr[i][p * 3 + c] = planes[4 + c][p];
	}
	for (int c = 0; c < 7; ++c)
		free(planes[c]);
}

/* The opaque pixels of every frame, one frame after another, as the fit takes them; returns their count. */
static size_t opaque_pixels(const LookFrames* frames, int count, float** hdr, float** sdr) {
	size_t opaque = 0;
	for (int i = 0; i < count; ++i)
		for (int p = 0; p < frames->pixels[i]; ++p)
			opaque += frames->hdr[i][(size_t)p * 4 + 3] > OPAQUE_ALPHA;
	*hdr       = malloc(sizeof(float) * 3 * (opaque ? opaque : 1));
	*sdr       = malloc(sizeof(float) * 3 * (opaque ? opaque : 1));
	size_t out = 0;
	for (int i = 0; i < count; ++i)
		for (int p = 0; p < frames->pixels[i]; ++p) {
			if (!(frames->hdr[i][(size_t)p * 4 + 3] > OPAQUE_ALPHA))
				continue;
			for (int c = 0; c < 3; ++c)
				(*hdr)[out * 3 + c] = frames->hdr[i][(size_t)p * 4 + c], (*sdr)[out * 3 + c] = frames->sdr[i][(size_t)p * 3 + c];
			++out;
		}
	return opaque;
}

int sixway_look_from_export(const char* export_dir, SixwayLook* look, char* err, size_t err_size) {
	char dir[1100], prefix[256], path[1400], layer[256];
	int* numbers = NULL;
	snprintf(dir, sizeof dir, "%s/cam_front", export_dir);
	const int all = list_frames(dir, prefix, sizeof prefix, &numbers);
	if (all < 1) {
		snprintf(err, err_size, "%s: no pictures to fit the look on", dir);
		free(numbers);
		return 0;
	}
	/* up to LOOK_FRAMES frames, spread evenly */
	const int count = all < LOOK_FRAMES ? all : LOOK_FRAMES;
	int       picked[LOOK_FRAMES];
	for (int i = 0; i < count; ++i)
		picked[i] = numbers[(long)i * all / count];
	free(numbers);
	snprintf(path, sizeof path, "%s/%s%d.exr", dir, prefix, picked[0]);
	if (!find_sdr_layer(path, layer, sizeof layer, err, err_size))
		return 0;
	char        sdr_channels[3][300];
	const char* channels[7] = { "Render All.R", "Render All.G", "Render All.B", "Render All.A",
								sdr_channels[0], sdr_channels[1], sdr_channels[2] };
	for (int c = 0; c < 3; ++c)
		snprintf(sdr_channels[c], sizeof sdr_channels[c], "%s.%c", layer, "RGB"[c]);
	float*     hdr[LOOK_FRAMES] = { 0 };
	float*     sdr[LOOK_FRAMES] = { 0 };
	int        pixels[LOOK_FRAMES] = { 0 };
	LookFrames frames = { export_dir, prefix, channels, picked, hdr, sdr, pixels, "", 0 };
	parallel_for(count, read_look_frame, &frames);
	int ok = !frames.failed;
	if (!ok)
		snprintf(err, err_size, "%s", frames.err);
	float *opaque_hdr = NULL, *opaque_sdr = NULL;
	if (ok) {
		const size_t opaque = opaque_pixels(&frames, count, &opaque_hdr, &opaque_sdr);
		ok                  = sixway_look_fit(opaque_hdr, opaque_sdr, opaque, look, err, err_size);
		look->frames        = count;
		snprintf(look->sdr_layer, sizeof look->sdr_layer, "%s", layer);
	}
	for (int i = 0; i < count; ++i)
		free(hdr[i]), free(sdr[i]);
	free(opaque_hdr), free(opaque_sdr);
	return ok;
}

/* ---- The JSON file ---- */

static void write_list(FILE* file, const double* values, int count) {
	fputc('[', file);
	for (int i = 0; i < count; ++i)
		fprintf(file, "%s%.10g", i ? ", " : "", values[i]);
	fputc(']', file);
}

void sixway_look_write(FILE* file, const SixwayLook* look, const char* indent) {
	fprintf(file, "%s{\n", indent);
	fprintf(file, "%s \"exposure\": %.10g,\n", indent, look->exposure);
	fprintf(file, "%s \"agx\": {\"punchy_power\": %g, \"punchy_saturation\": %g, \"eotf\": %g, \"highlight_ramp\": false},\n", indent,
			PUNCHY_POWER, PUNCHY_SATURATION, DISPLAY_GAMMA);
	fprintf(file, "%s \"luminance_grade\": {\n%s  \"log_in\": ", indent, indent);
	write_list(file, look->curve_in, look->curve_points);
	fprintf(file, ",\n%s  \"log_out\": ", indent);
	write_list(file, look->curve_out, look->curve_points);
	fprintf(file, ",\n%s  \"outside\": \"slope 1 in log beyond the ends\"\n%s },\n", indent, indent);
	fprintf(file, "%s \"saturation_grade\": {\n%s  \"log_lum_centres\": ", indent, indent);
	write_list(file, look->band_luminance, LOOK_BANDS);
	fprintf(file, ",\n%s  \"sat_centres\": [", indent);
	for (int i = 0; i < LOOK_BANDS; ++i) {
		fprintf(file, "%s", i ? ", " : "");
		write_list(file, look->band_saturation[i], LOOK_RANKS);
	}
	fprintf(file, "],\n%s  \"factors\": [", indent);
	for (int i = 0; i < LOOK_BANDS; ++i) {
		fprintf(file, "%s", i ? ", " : "");
		write_list(file, look->band_factor[i], LOOK_RANKS);
	}
	fprintf(file, "],\n%s  \"luminance_weights\": ", indent);
	write_list(file, LUMINANCE, 3);
	fprintf(file, "\n%s }\n%s}\n", indent, indent);
}

int sixway_look_main(int argc, char** argv) {
	if (argc != 4) {
		fprintf(stderr, "usage: volume_bake look EXPORT_DIR OUT_JSON\n");
		return 2;
	}
	g_threads = SDL_GetNumLogicalCPUCores();
	g_threads = g_threads < 1 ? 1 : g_threads > MAX_THREADS ? MAX_THREADS : g_threads;
	SixwayLook   look;
	char         err[600];
	const double start = now_s();
	if (!sixway_look_from_export(argv[2], &look, err, sizeof err)) {
		fprintf(stderr, "%s\n", err);
		return 1;
	}
	FILE* file = fopen(argv[3], "w");
	if (!file) {
		fprintf(stderr, "%s: can't be written\n", argv[3]);
		return 1;
	}
	sixway_look_write(file, &look, "");
	fclose(file);
	printf("LOOK fitted on %d frames, from the layer \"%s\": exposure %.4f; the mean gap to EmberGen's display is %.4f "
		   "with the look, %.4f without it (%.1f s)\n",
		   look.frames, look.sdr_layer, look.exposure, look.gap_look, look.gap_agx, now_s() - start);
	return 0;
}
