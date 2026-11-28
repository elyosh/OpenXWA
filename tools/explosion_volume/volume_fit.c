/*
 * volume_fit: the explosion volume's look, fitted to EmberGen's renders over all frames together.
 *
 * The C version of the study's fit (explosion_bakes/scripts/step0/volume_fit.py, volume_fit2.py and
 * volume_fit_joint.py), with the settings of the fly-by's tables. Per frame:
 *   - k, the extinction per density and metre, from the Alpha pass;
 *   - the albedo, a table over (temperature, density), against the Albedo pass;
 *   - the fire, two tables over (temperature, flames), emission per metre and per unit of extinction, plus the glow,
 *     the flames blurred over 2, 6 and 16 m, against Emissive + Scattering;
 *   - the smoke's lighting, a mix of 6 shadow strengths x 4 phase functions shared by the colour channels and fitted
 *     on the luminance, then a scale per channel at a fixed extinction factor, against Render All minus Emissive +
 *     Scattering (the export's light from +X).
 * The images are linear in the table entries, so each is a least-squares problem, solved non-negative with a
 * smoothness term between neighbouring table entries, a small pull toward 0, and a cost between neighbouring frames
 * (--joint): among answers that match the images about equally well, the solve picks ones close to their
 * neighbours, so the look doesn't jump between frames.
 *
 * Differences from the Python fit:
 *   - every pixel of the views' masks counts; the Python fit drew about 5000 per view at random;
 *   - each frame's equations are summed into their normal matrices while the rays are marched, instead of kept and
 *     factorised;
 *   - the joint solve uses the problem's shape: frames are tied to their neighbours only, so each solve of the
 *     non-negative least squares (block principal pivoting, as nnls_normal) goes once along the chain of frames, with
 *     dense factorisations per frame, instead of a sparse factorisation of the whole.
 *
 * volume_fit [options] GRIDS_DIR EXPORT_DIR OUT_DIR FRAMES   (volume_fit --help lists the options)
 *   GRIDS_DIR: EmberGen's VDBs (the export's vdb folder, <name>_<frame>.vdb), read with vdb_read.c, or export_grids.py's
 *     grids (fFFF_{density,temperature,flames}.npy, float16, and meta.json);
 *   EXPORT_DIR: EmberGen's export: view_VV/<name>_F.exr for the 18 views (multi-layer EXR with Emissive + Scattering,
 *     Albedo, Alpha and Render All), and export.json, the facts of the export the fit needs:
 *       {"view_width": 285, "light_direction": [1, 0, 0], "light_intensity": 100, "playback_fps": 24}
 *     the views' width in metres (orthographic), the direction toward the light (only +X for now), its intensity;
 *     playback_fps, the rate the frames play at, is for volume_bake pack, not the fit;
 *   FRAMES: "0-98:2" (first-last:stride) or "0,2,4".
 * Writes OUT_DIR/tables_fFFF.npz (A, k) and tables3_fFFF.npz (fire_x, light_mix, light_alphas, light_tints, k) per
 * frame, as volume_fit_joint.py's joint_<value>/ (gpu_flyby.py and volume_flyby.py read them), and OUT_DIR/axes.json:
 * what the tables' axes and the model's options are, which a renderer needs to read the tables as the fit did.
 *
 * Taken from the asset rather than fixed: the temperature and flames axes' tops (the 99.99th percentile over the
 * frames, of the voxels with smoke and of those with flames), how far rays go (the grids' corners), the glow's blurs
 * (2, 6 and 16 m on a 208 m domain, in proportion to the domain), and the pixels counted for the fire (a share of the
 * frame's brightest).
 */
#include <SDL3/SDL.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "exr_read.h"
#include "vdb_read.h"
#include "volume_common.h"
#include "volume_model.h"

/* ---- The model's constants (volume_fit.py, volume_fit2.py) ---- */


#define NALPHA 5          /* the light's extinction factors */
#define N_VIEWS OCTAHEDRAL_VIEWS
#define N_CH 8            /* per pixel: E+S RGB, albedo, alpha, light RGB */
#define MAX_FRAMES 512

/* the glow's blurs, as a share of the domain's width: 2, 6 and 16 m on explosion001's 208 m */
static const double GLOW_SHARE[NGLOW] = { 2.0 / 208.0, 6.0 / 208.0, 16.0 / 208.0 };
static const double ALPHAS[NALPHA]   = { 0.8, 0.9, 1.0, 1.12, 1.25 };
static const double LW[3]            = { 0.2126, 0.7152, 0.0722 };
static const char* const EXR_NAMES[] = { "Emissive + Scattering.R", "Emissive + Scattering.G", "Emissive + Scattering.B",
										 "Albedo.R", "Alpha.R", "Render All.R", "Render All.G", "Render All.B" };

/* ---- Settings ---- */

/* the views' size the fit compares at, after a box filter of EmberGen's images (--resolution) */
static int    g_pix  = 256;
static double g_step = 1.0, g_smooth_fire = 0.1, g_smooth_alb = 0.5, g_ridge = 0.01, g_joint = 1.0;
/* from the export and the asset (see the header) */
static double g_view_r, g_ray_reach;
/* how the tables are read: the temperature, flames and density axes, the glow's blurs, the model's options (the
 * albedo's density axis over the asset's densest voxel instead of the frame's; the glow multiplied by the albedo, as
 * the sun's light is), and the light's extinction factor per channel (volume_model.h) */
static VolumeAxes g_axes = VOLUME_AXES_DEFAULT;
/* Sample offsets, which the game had and no longer has (--offsets turns them on): along the axes a ray runs nearly
 * parallel to, each sample moves by up to half a voxel, spread evenly over the steps from a random start per pixel,
 * so trilinear filtering's kinks at the voxel layers average out along the ray. Without them, the fit's errors on
 * explosion001 were the same (albedo 14.1% against 14.0%, fire with glow 23.6% against 24.1%, light 16.6%). */
static int g_offsets = 0;
/* Drawing views (--render): rays per pixel, each with its own start (and offsets), averaged (--render-rays);
 * g_ray_seed tells them apart. */
static int      g_render_rays = 4;
static uint32_t g_ray_seed;

static int    g_alpha_index[4]; /* 0: the extinction factor 1 (the mix's), 1-3: each channel's */
/* the views the fit uses (all but --test-views) */
static int g_train[N_VIEWS], g_ntrain, g_is_test[N_VIEWS];

/* ---- Small helpers ---- */

/* ---- Views (impostor_geom.py) ---- */

static double g_view[N_VIEWS][3], g_right[N_VIEWS][3], g_up[N_VIEWS][3];

/* The views in the fit's order (impostor_geom.Grid(5)), and their right and up. */
static int make_views(void) {
	return octahedral_views(g_view, g_right, g_up);
}

static double hg(double g, double c) {
	return vm_hg(g, c);
}

/* ---- The volume of one frame ---- */

typedef struct Volume {
	int    n;
	double origin[3], voxel;
	float *d, *t, *f, *tau, *glow[NGLOW];
	double dmax;
} Volume;

static void volume_free(Volume* v) {
	free(v->d);
	free(v->t);
	free(v->f);
	free(v->tau);
	for (int g = 0; g < NGLOW; ++g)
		free(v->glow[g]);
	v->d = v->t = v->f = v->tau = NULL;
	for (int g = 0; g < NGLOW; ++g)
		v->glow[g] = NULL;
}

/* With GRIDS_DIR a folder of VDBs: their files' name before the frame's number (<name>_). */
static char g_vdb_prefix[256];

static int volume_load(Volume* v, const char* dir, int frame) {
	if (g_vdb_prefix[0]) {
		static const char* names[3] = { "density", "temperature", "flames" };
		static const int   zero[3]  = { 0, 0, 0 };
		char               path[1024], err[512];
		VdbDense           g[3];
		snprintf(path, sizeof path, "%s/%s%d.vdb", dir, g_vdb_prefix, frame);
		if (!vdb_read_dense(path, names, 3, zero, zero, g, err, sizeof err)) {
			fprintf(stderr, "%s\n", err);
			return 0;
		}
		if (g[0].size[0] != g[0].size[1] || g[0].size[1] != g[0].size[2]) {
			fprintf(stderr, "%s: the grid isn't a cube\n", path);
			for (int i = 0; i < 3; ++i)
				vdb_dense_free(&g[i]);
			return 0;
		}
		v->n = g[0].size[0];
		v->d = g[0].values, v->t = g[1].values, v->f = g[2].values;
		v->dmax = 0;
		for (size_t i = 0, c = (size_t)v->n * v->n * v->n; i < c; ++i)
			v->dmax = fmax(v->dmax, v->d[i]);
		return 1;
	}
	static const char* names[3] = { "density", "temperature", "flames" };
	float**            dst[3]   = { &v->d, &v->t, &v->f };
	for (int i = 0; i < 3; ++i) {
		char path[1024];
		int  n = 0;
		snprintf(path, sizeof path, "%s/f%03d_%s.npy", dir, frame, names[i]);
		*dst[i] = load_npy_cube(path, &n);
		if (!*dst[i] || (i && n != v->n))
			return 0;
		v->n = n;
	}
	v->dmax = 0;
	for (size_t i = 0, c = (size_t)v->n * v->n * v->n; i < c; ++i)
		v->dmax = fmax(v->dmax, v->d[i]);
	return 1;
}

/* ---- The views of one frame: 256 x 256 x N_CH, box-filtered from the EXRs ---- */

typedef struct ViewJob {
	const char* export_dir;
	const char* prefix;
	int         frame;
	float*      views[N_VIEWS];
	int         failed;
} ViewJob;

static void load_view(void* ctx, int v, int thread) {
	(void)thread;
	ViewJob* j = ctx;
	char     path[1024], err[512];
	snprintf(path, sizeof path, "%s/view_%02d/%s%d.exr", j->export_dir, v, j->prefix, j->frame);
	float* ch[8];
	int    w = 0, h = 0;
	if (!exr_read_channels(path, 8, EXR_NAMES, &w, &h, ch, err, sizeof err)) {
		fprintf(stderr, "%s\n", err);
		j->failed = 1;
		return;
	}
	if (w != h || w % g_pix) {
		fprintf(stderr, "%s: %d x %d, not a multiple of %d square\n", path, w, h, g_pix);
		j->failed = 1;
	} else {
		const int s   = w / g_pix;
		float*    out = calloc((size_t)g_pix * g_pix * N_CH, sizeof(float));
		for (int r = 0; r < g_pix; ++r)
			for (int c = 0; c < g_pix; ++c) {
				double acc[8] = { 0 };
				for (int y = 0; y < s; ++y)
					for (int x = 0; x < s; ++x)
						for (int k = 0; k < 8; ++k)
							acc[k] += ch[k][(size_t)(r * s + y) * w + c * s + x];
				float* o = out + ((size_t)r * g_pix + c) * N_CH;
				for (int k = 0; k < 5; ++k)
					o[k] = (float)(acc[k] / (s * s));
				for (int k = 0; k < 3; ++k) /* the light: Render All minus Emissive + Scattering */
					o[5 + k] = (float)((acc[5 + k] - acc[k]) / (s * s));
			}
		j->views[v] = out;
	}
	for (int k = 0; k < 8; ++k)
		free(ch[k]);
}

/* ---- The tables' coordinates (volume_fit.py) ---- */

static inline double temp_coord(double t) {
	return vm_temp_coord(&g_axes, t);
}
static inline double flame_coord(double f) {
	return vm_flame_coord(&g_axes, f);
}
static inline double dens_coord(double d) {
	return vm_dens_coord(d);
}
static inline void bilinear_cells(double u, double v, int nu, int nv, int cell[4], double w[4]) {
	vm_bilinear_cells(u, v, nu, nv, cell, w);
}

/* ---- Per frame: the equations, as normal matrices ---- */

typedef struct Frame {
	int    frame, active;
	double k;
	float  fire_threshold; /* a pixel counts if its alpha is over 0.01 or its fire over this */
	long   rows;
	float* views[N_VIEWS];
	/* the albedo: H = A^T A, g = A^T y, yy = y^T y */
	double Ha[N_ALB * N_ALB], ga[N_ALB], yya, refa;
	/* the fire (3 channels sharing H), the light mix (on the luminance, extinction factor 1), the tints (per channel,
	 * at its fixed extinction factor) */
	double Hf[N_FIRE * N_FIRE], gf[3][N_FIRE], yyf[3], reff;
	double Hm[N_MIX * N_MIX], gm[N_MIX], yym, refm;
	double Gt[3][N_MIX * N_MIX], ht[3][N_MIX], yt[3];
	/* the results */
	double alb[N_ALB], fire[N_FIRE * 3], mix[N_MIX], tints[3];
} Frame;

static Frame* g_frames[MAX_FRAMES];
static int    g_frame_count;

/* One thread's sums, added together after a pass. */
typedef struct Acc {
	double* ks;
	size_t  nks, cks;
	long    rows;
	double  Ha[N_ALB * N_ALB], ga[N_ALB], yya;
	double  Hf[N_FIRE * N_FIRE], gf[3][N_FIRE], yyf[3];
	double  Hm[N_MIX * N_MIX], gm[N_MIX], yym;
	double  Gt[3][N_MIX * N_MIX], ht[3][N_MIX], yt[3];
} Acc;

static Acc* g_acc[MAX_THREADS];

typedef struct MarchCtx {
	const Volume* vol;
	Frame*        fr;
	int           pass; /* 0: k's column integrals, 1: the albedo, 2: the fire and light, 3: drawing the views */
	const int*    views; /* the views marched, item / g_pix indexes it */
	float*        out[N_VIEWS]; /* pass 3: per view g_pix x g_pix x N_CH */
} MarchCtx;

static inline int pixel_selected(const float* px, float fire_threshold) {
	return px[4] > 0.01f || fmaxf(px[0], fmaxf(px[1], px[2])) > fire_threshold;
}

/* Adds a sparse row (values in row[], indices in idx[0..nnz)) to H, g (per channel) and clears it. */
static inline void add_row(double* H, int n, double* const* g, const double* y, int channels, double* row, const int* idx, int nnz) {
	for (int a = 0; a < nnz; ++a) {
		const int    i  = idx[a];
		const double ri = row[i];
		for (int c = 0; c < channels; ++c)
			g[c][i] += ri * y[c];
		double* Hi = H + (size_t)i * n;
		for (int b = 0; b < nnz; ++b)
			Hi[idx[b]] += ri * row[idx[b]];
	}
	for (int a = 0; a < nnz; ++a)
		row[idx[a]] = 0.0;
}

static void march_row(void* vctx, int item, int thread) {
	const MarchCtx* ctx  = vctx;
	const Volume*   vol  = ctx->vol;
	Frame*          fr   = ctx->fr;
	Acc*            acc  = g_acc[thread];
	const int       v    = ctx->views[item / g_pix], r = item % g_pix, n = vol->n;
	const float*    img  = fr->views[v];
	const int       ns   = (int)ceil(2 * g_ray_reach / g_step - 1e-9);
	const double    step = g_step, k = fr->k, inv_vox = 1.0 / vol->voxel;
	const double*   d    = g_view[v];
	const double    vv   = -((r + 0.5) / g_pix - 0.5) * 2 * g_view_r;
	/* the light's phase per function, for this view: the angle between the light's travel (-X) and the camera */
	double hgq[NG];
	for (int q = 0; q < NG; ++q)
		hgq[q] = hg(HG_G[q], -d[0]);
	/* pass 3: the light per shadow strength for this view, the fitted mix of phases applied */
	double per_shadow[NS] = { 0 };
	if (ctx->pass == 3)
		for (int j = 0; j < NS; ++j)
			for (int q = 0; q < NG; ++q)
				per_shadow[j] += fr->mix[q * NS + j] * hgq[q];
	double rowa[N_ALB] = { 0 }, rowf[N_FIRE] = { 0 };
	int    idxa[N_ALB], idxf[N_FIRE];
	char   marka[N_ALB], markf[N_FIRE];
	for (int c = 0; c < g_pix; ++c) {
		const float* px = img + ((size_t)r * g_pix + c) * N_CH;
		if (ctx->pass == 0) {
			if (!(px[4] > 0.05f && px[4] < 0.95f))
				continue;
		} else if (ctx->pass != 3 && !pixel_selected(px, fr->fire_threshold))
			continue;
		double e3[3] = { 0 }, a3 = 0, l3[3] = { 0 };
		const double u = ((c + 0.5) / g_pix - 0.5) * 2 * g_view_r;
		double       base[3], off_start[3], off_width[3];
		/* the offsets' width per grid axis: full where the ray crosses a voxel layer every 10 voxels or more, none where
		 * it crosses them more often, as volume_game_bricks.frag */
		for (int a = 0; a < 3; ++a)
			off_width[a] = g_offsets ? fmin(fmax(1.0 - fabs(d[a]) * inv_vox * 10.0, 0.0), 1.0) : 0.0;
		hash3((uint32_t)v + 7919u * g_ray_seed, (uint32_t)r, (uint32_t)c, off_start);
		/* the steps start a random fraction of a step in, per pixel, as the game's march does: without it, every ray
		 * samples the voxels at the same points along it, and the pattern lines up across the image */
		double start_jitter[3];
		hash3((uint32_t)v + 7919u + 104729u * g_ray_seed, (uint32_t)c, (uint32_t)r, start_jitter);
		const double t_start = start_jitter[0];
		for (int a = 0; a < 3; ++a)
			base[a] = u * g_right[v][a] + vv * g_up[v][a];
		double od = 0, integral = 0;
		int    nnza = 0, nnzf = 0;
		double la[4][NS];
		memset(la, 0, sizeof la);
		memset(marka, 0, sizeof marka);
		memset(markf, 0, sizeof markf);
		for (int s = 0; s < ns; ++s) {
			const double t = g_ray_reach - (s + t_start) * step;
			Tri          tri;
			double off[3];
			for (int a = 0; a < 3; ++a) {
				const double q = off_start[a] + s * 0.6180339887;
				off[a]         = (q - floor(q) - 0.5) * off_width[a];
			}
			tri_at(&tri, n, (base[0] + t * d[0] - vol->origin[0]) * inv_vox + off[0], (base[1] + t * d[1] - vol->origin[1]) * inv_vox + off[1],
				   (base[2] + t * d[2] - vol->origin[2]) * inv_vox + off[2]);
			if (!tri.valid)
				continue;
			const double dens = tri_sample(&tri, vol->d, n);
			if (ctx->pass == 0) {
				integral += dens * step;
				continue;
			}
			const double sig = dens * k;
			od += sig * step;
			if (!(dens > 1e-4))
				continue;
			const double Tc = exp(-(od - 0.5 * sig * step)), wl = Tc * step, wd = sig * Tc * step;
			const double tu = temp_coord(tri_sample(&tri, vol->t, n)), dv = dens_coord(dens / (g_axes.density_asset ? g_axes.density_top : vol->dmax));
			int          cells[4];
			double       w[4];
			bilinear_cells(tu, dv, NT, ND, cells, w);
			if (ctx->pass == 3) {
				/* drawing: the fire (tables and glow), the albedo, the light */
				double alb = 0;
				for (int a = 0; a < 4; ++a)
					alb += w[a] * fr->alb[cells[a]];
				a3 += wd * alb;
				const double fv3 = flame_coord(tri_sample(&tri, vol->f, n));
				int          fc[4];
				double       fw[4];
				bilinear_cells(tu, fv3, NT, NF, fc, fw);
				for (int a = 0; a < 4; ++a)
					for (int ch = 0; ch < 3; ++ch)
						e3[ch] += wl * fw[a] * fr->fire[fc[a] * 3 + ch] + wd * fw[a] * fr->fire[(NT * NF + fc[a]) * 3 + ch];
				for (int gi = 0; gi < NGLOW; ++gi) {
					const double gl = wd * (g_axes.glow_albedo ? alb : 1.0) * tri_sample(&tri, vol->glow[gi], n);
					for (int ch = 0; ch < 3; ++ch)
						e3[ch] += gl * fr->fire[(2 * NT * NF + gi) * 3 + ch];
				}
				const double tm3 = tri_sample(&tri, vol->tau, n);
				for (int ch = 0; ch < 3; ++ch) {
					double sh = 0;
					for (int j = 0; j < NS; ++j)
						sh += per_shadow[j] * exp(-SHADOW[j] * g_axes.alphas[ch] * tm3);
					l3[ch] += wd * alb * sh * fr->tints[ch];
				}
				continue;
			}
			if (ctx->pass == 1) {
				for (int a = 0; a < 4; ++a) {
					if (!marka[cells[a]])
						marka[cells[a]] = 1, idxa[nnza++] = cells[a];
					rowa[cells[a]] += wd * w[a];
				}
				continue;
			}
			/* pass 2: the fire with glow, and the light basis with the albedo of the joint fit */
			double alb = 0;
			for (int a = 0; a < 4; ++a)
				alb += w[a] * fr->alb[cells[a]];
			const double fv = flame_coord(tri_sample(&tri, vol->f, n));
			bilinear_cells(tu, fv, NT, NF, cells, w);
			for (int a = 0; a < 4; ++a) {
				const int cl = cells[a], cd = NT * NF + cells[a];
				if (!markf[cl])
					markf[cl] = 1, idxf[nnzf++] = cl;
				if (!markf[cd])
					markf[cd] = 1, idxf[nnzf++] = cd;
				rowf[cl] += wl * w[a];
				rowf[cd] += wd * w[a];
			}
			for (int gi = 0; gi < NGLOW; ++gi) {
				const int cg = 2 * NT * NF + gi;
				if (!markf[cg])
					markf[cg] = 1, idxf[nnzf++] = cg;
				rowf[cg] += wd * (g_axes.glow_albedo ? alb : 1.0) * tri_sample(&tri, vol->glow[gi], n);
			}
			const double tm = tri_sample(&tri, vol->tau, n);
			for (int ai = 0; ai < 4; ++ai)
				for (int j = 0; j < NS; ++j)
					la[ai][j] += wd * alb * exp(-SHADOW[j] * ALPHAS[g_alpha_index[ai]] * tm);
		}
		if (ctx->pass == 3) {
			float* o = ctx->out[v] + ((size_t)r * g_pix + c) * N_CH;
			for (int ch = 0; ch < 3; ++ch)
				o[ch] = (float)e3[ch], o[5 + ch] = (float)l3[ch];
			o[3] = (float)a3;
			o[4] = (float)(1.0 - exp(-od));
			continue;
		}
		if (ctx->pass == 0) {
			if (integral > 0) {
				if (acc->nks == acc->cks) {
					acc->cks = acc->cks ? acc->cks * 2 : 4096;
					acc->ks  = realloc(acc->ks, acc->cks * sizeof(double));
				}
				acc->ks[acc->nks++] = -log(1.0 - px[4]) / integral;
			}
			continue;
		}
		acc->rows++;
		if (ctx->pass == 1) {
			const double y   = px[3];
			double*      g[] = { acc->ga };
			acc->yya += y * y;
			add_row(acc->Ha, N_ALB, g, &y, 1, rowa, idxa, nnza);
			continue;
		}
		const double yf[3] = { px[0], px[1], px[2] };
		double*      gf[3] = { acc->gf[0], acc->gf[1], acc->gf[2] };
		for (int ch = 0; ch < 3; ++ch)
			acc->yyf[ch] += yf[ch] * yf[ch];
		add_row(acc->Hf, N_FIRE, gf, yf, 3, rowf, idxf, nnzf);
		/* the light: the mix on the luminance at extinction factor 1, the tints per channel at their own */
		double       lm[N_MIX];
		const double ylum = px[5] * LW[0] + px[6] * LW[1] + px[7] * LW[2];
		for (int q = 0; q < NG; ++q)
			for (int j = 0; j < NS; ++j)
				lm[q * NS + j] = la[0][j] * hgq[q];
		acc->yym += ylum * ylum;
		for (int a = 0; a < N_MIX; ++a) {
			acc->gm[a] += lm[a] * ylum;
			for (int b = 0; b < N_MIX; ++b)
				acc->Hm[a * N_MIX + b] += lm[a] * lm[b];
		}
		for (int ch = 0; ch < 3; ++ch) {
			const double y = px[5 + ch];
			for (int q = 0; q < NG; ++q)
				for (int j = 0; j < NS; ++j)
					lm[q * NS + j] = la[1 + ch][j] * hgq[q];
			acc->yt[ch] += y * y;
			for (int a = 0; a < N_MIX; ++a) {
				acc->ht[ch][a] += lm[a] * y;
				for (int b = 0; b < N_MIX; ++b)
					acc->Gt[ch][a * N_MIX + b] += lm[a] * lm[b];
			}
		}
	}
}

static void acc_reset(int pass) {
	for (int t = 0; t < g_threads; ++t) {
		Acc* a = g_acc[t];
		a->nks = 0;
		a->rows = 0;
		if (pass == 1) {
			memset(a->Ha, 0, sizeof a->Ha);
			memset(a->ga, 0, sizeof a->ga);
			a->yya = 0;
		} else if (pass == 2) {
			memset(a->Hf, 0, sizeof a->Hf);
			memset(a->gf, 0, sizeof a->gf);
			memset(a->yyf, 0, sizeof a->yyf);
			memset(a->Hm, 0, sizeof a->Hm);
			memset(a->gm, 0, sizeof a->gm);
			a->yym = 0;
			memset(a->Gt, 0, sizeof a->Gt);
			memset(a->ht, 0, sizeof a->ht);
			memset(a->yt, 0, sizeof a->yt);
		}
	}
}

/* The typical column size (solve2's ref): the median of the columns' norms that aren't 0. */
static double column_ref(const double* H, int n) {
	double norms[N_FIRE];
	int    c = 0;
	for (int i = 0; i < n; ++i)
		if (H[(size_t)i * n + i] > 0)
			norms[c++] = sqrt(H[(size_t)i * n + i]);
	return c ? median(norms, (size_t)c) : 1.0;
}

/* ---- The joint non-negative least squares over a chain of frames ----
 * min 1/2 x^T H x - g^T x, x >= 0, H block tridiagonal: per block i the n x n matrix Hb[i], between blocks i and i+1
 * -w2[i] times the identity. Block principal pivoting (Kim and Park, 2011), each step one solve along the chain. */

typedef struct Chain {
	int      nb, n;
	double** Hb; /* nb x (n x n), scaled */
	double** g;  /* nb x n, scaled */
	double*  w2; /* nb - 1 couplings */
	double** D;  /* the scaling: x = D x' */
	/* work */
	unsigned char* F;  /* nb x n: free */
	double**       L;  /* per block: the Cholesky factor of the Schur complement on the free set */
	int**          idx;
	int*           m;
	int            failed_block; /* the block whose factorisation failed, -1 */
} Chain;

/* In-place Cholesky of an m x m matrix (lower); 0 if not positive. */
static int cholesky(double* A, int m) {
	for (int j = 0; j < m; ++j) {
		double s = A[(size_t)j * m + j];
		for (int k = 0; k < j; ++k)
			s -= A[(size_t)j * m + k] * A[(size_t)j * m + k];
		if (!(s > 0))
			return 0;
		const double l = sqrt(s);
		A[(size_t)j * m + j] = l;
		for (int i = j + 1; i < m; ++i) {
			double t = A[(size_t)i * m + j];
			for (int k = 0; k < j; ++k)
				t -= A[(size_t)i * m + k] * A[(size_t)j * m + k];
			A[(size_t)i * m + j] = t / l;
		}
	}
	return 1;
}

static void chol_solve(const double* L, int m, double* b) {
	for (int i = 0; i < m; ++i) {
		double s = b[i];
		for (int k = 0; k < i; ++k)
			s -= L[(size_t)i * m + k] * b[k];
		b[i] = s / L[(size_t)i * m + i];
	}
	for (int i = m - 1; i >= 0; --i) {
		double s = b[i];
		for (int k = i + 1; k < m; ++k)
			s -= L[(size_t)k * m + i] * b[k];
		b[i] = s / L[(size_t)i * m + i];
	}
}

/* Solves H_FF x_F = g_F along the chain; x is 0 off the free set. Returns 0 if a factorisation fails. */
static int chain_solve(Chain* c, double** x) {
	const int nb = c->nb, n = c->n;
	double*   z  = malloc(sizeof(double) * n);
	double*   u  = malloc(sizeof(double) * n);
	double*   e  = malloc(sizeof(double) * n);
	int*      pos_prev = malloc(sizeof(int) * n); /* position in the previous block's free list, -1 if not free */
	int*      pos_cur  = malloc(sizeof(int) * n);
	int       ok       = 1;
	double**  zs       = malloc(sizeof(double*) * nb);
	for (int i = 0; i < nb && ok; ++i) {
		const unsigned char* F = c->F + (size_t)i * n;
		int                  m = 0;
		for (int j = 0; j < n; ++j) {
			pos_cur[j] = F[j] ? m : -1;
			if (F[j])
				c->idx[i][m++] = j;
		}
		c->m[i]   = m;
		double* S = c->L[i];
		for (int a = 0; a < m; ++a)
			for (int b = 0; b < m; ++b)
				S[(size_t)a * m + b] = c->Hb[i][(size_t)c->idx[i][a] * n + c->idx[i][b]];
		zs[i] = malloc(sizeof(double) * (m ? m : 1));
		for (int a = 0; a < m; ++a)
			zs[i][a] = c->g[i][c->idx[i][a]];
		if (i > 0 && m > 0 && c->m[i - 1] > 0) {
			/* S_i -= C^T S_{i-1}^-1 C and z_i -= C^T S_{i-1}^-1 z_{i-1}, C = -w2 D_{i-1} D_i on the shared free entries */
			const int mp = c->m[i - 1];
			for (int a = 0; a < mp; ++a)
				u[a] = zs[i - 1][a];
			chol_solve(c->L[i - 1], mp, u);
			for (int a = 0; a < m; ++a) {
				const int j  = c->idx[i][a];
				const int pa = pos_prev[j];
				if (pa < 0)
					continue;
				const double ca = c->w2[i - 1] * c->D[i - 1][j] * c->D[i][j];
				zs[i][a] += ca * u[pa];
				/* column pa of S_{i-1}^-1 */
				memset(e, 0, sizeof(double) * mp);
				e[pa] = 1.0;
				chol_solve(c->L[i - 1], mp, e);
				for (int b = 0; b < m; ++b) {
					const int jb = c->idx[i][b];
					const int pb = pos_prev[jb];
					if (pb < 0)
						continue;
					const double cb = c->w2[i - 1] * c->D[i - 1][jb] * c->D[i][jb];
					S[(size_t)b * m + a] -= cb * ca * e[pb];
				}
			}
		}
		if (m > 0 && !cholesky(S, m)) {
			/* nearly singular on this free set: retry with a slightly larger diagonal (the matrix is scaled to a
			 * diagonal of about 1), the Schur complement rebuilt from scratch */
			ok = 0;
			for (double jitter = 1e-12; jitter <= 1e-6 && !ok; jitter *= 100) {
				for (int a = 0; a < m; ++a)
					for (int b = 0; b < m; ++b)
						S[(size_t)a * m + b] = c->Hb[i][(size_t)c->idx[i][a] * n + c->idx[i][b]] + (a == b ? jitter : 0.0);
				if (i > 0 && c->m[i - 1] > 0) {
					const int mp = c->m[i - 1];
					for (int a = 0; a < m; ++a) {
						const int j  = c->idx[i][a];
						const int pa = pos_prev[j];
						if (pa < 0)
							continue;
						const double ca = c->w2[i - 1] * c->D[i - 1][j] * c->D[i][j];
						memset(e, 0, sizeof(double) * mp);
						e[pa] = 1.0;
						chol_solve(c->L[i - 1], mp, e);
						for (int b = 0; b < m; ++b) {
							const int jb = c->idx[i][b];
							const int pb = pos_prev[jb];
							if (pb < 0)
								continue;
							S[(size_t)b * m + a] -= c->w2[i - 1] * c->D[i - 1][jb] * c->D[i][jb] * ca * e[pb];
						}
					}
				}
				ok = cholesky(S, m);
			}
			if (!ok)
				c->failed_block = i;
		}
		memcpy(pos_prev, pos_cur, sizeof(int) * n);
	}
	/* back along the chain: x_i = S_i^-1 (z_i - C_i x_{i+1}) */
	for (int i = nb - 1; i >= 0 && ok; --i) {
		const int m = c->m[i];
		memset(x[i], 0, sizeof(double) * n);
		if (!m)
			continue;
		for (int a = 0; a < m; ++a) {
			z[a] = zs[i][a];
			if (i + 1 < nb) {
				const int j = c->idx[i][a];
				if (c->F[(size_t)(i + 1) * n + j])
					z[a] += c->w2[i] * c->D[i][j] * c->D[i + 1][j] * x[i + 1][j];
			}
		}
		chol_solve(c->L[i], m, z);
		for (int a = 0; a < m; ++a)
			x[i][c->idx[i][a]] = z[a];
	}
	for (int i = 0; i < nb; ++i)
		free(zs[i]);
	free(zs);
	free(z);
	free(u);
	free(e);
	free(pos_prev);
	free(pos_cur);
	return ok;
}

/* Block principal pivoting (Kim and Park, 2011) from the free set in c->F, at most max_steps steps. Returns 1 with
 * the solution in x when no entry is on the wrong side. */
static int bpp(Chain* c, const double* w2, double gmax, double** x, double** y, unsigned char* V, int max_steps, int* steps,
			   int* left) {
	const int    nb = c->nb, n = c->n;
	int          best = nb * n + 1, alpha = 3;
	const double tol_y = 1e-12 * fmax(gmax, 1e-300);
	for (*steps = 0; *steps < max_steps; ++*steps) {
		if (!chain_solve(c, x))
			return 0;
		double xmax = 0;
		for (int i = 0; i < nb; ++i)
			for (int j = 0; j < n; ++j)
				xmax = fmax(xmax, fabs(x[i][j]));
		const double tol_x = 1e-10 * fmax(xmax, 1e-300);
		/* y = H x - g on the bound entries */
		int nv = 0, last = -1;
		for (int i = 0; i < nb; ++i)
			for (int a = 0; a < n; ++a) {
				const size_t f = (size_t)i * n + a;
				double       s = -c->g[i][a];
				for (int b = 0; b < n; ++b)
					s += c->Hb[i][(size_t)a * n + b] * x[i][b];
				if (i > 0)
					s -= w2[i - 1] * c->D[i - 1][a] * c->D[i][a] * x[i - 1][a];
				if (i + 1 < nb)
					s -= w2[i] * c->D[i][a] * c->D[i + 1][a] * x[i + 1][a];
				y[i][a] = s;
				V[f]    = c->F[f] ? x[i][a] < -tol_x : s < -tol_y;
				if (V[f])
					++nv, last = (int)f;
			}
		*left = nv;
		if (!nv)
			return 1;
		if (nv < best) {
			best = nv, alpha = 3;
			for (size_t f = 0; f < (size_t)nb * n; ++f)
				c->F[f] ^= V[f];
		} else if (alpha > 0) {
			--alpha;
			for (size_t f = 0; f < (size_t)nb * n; ++f)
				c->F[f] ^= V[f];
		} else
			c->F[last] = !c->F[last];
	}
	return 0;
}

/* ADMM for min 1/2 x^T H x - g^T x, x >= 0, H the chain (scaled, diagonal about 1): x = (H + rho I)^-1 (g + rho (z - u)),
 * z = max(x + u, 0), u += x - z. H + rho I is factorised once along the chain. Returns the steps taken, 0 if the
 * factorisation failed; the answer in z. */
/* The chain's H + rho I factorised block by block (L) for admm; 0 if it fails. */
static int admm_factor(const Chain* c, double rho, double** L, double* const* cc, double* e) {
	const int nb = c->nb, n = c->n;
	for (int i = 0; i < nb; ++i) {
		memcpy(L[i], c->Hb[i], sizeof(double) * n * n);
		for (int j = 0; j < n; ++j)
			L[i][(size_t)j * n + j] += rho;
		if (i > 0)
			for (int a = 0; a < n; ++a) {
				/* S_i -= C S_{i-1}^-1 C, column a of S_{i-1}^-1 */
				memset(e, 0, sizeof(double) * n);
				e[a] = 1.0;
				chol_solve(L[i - 1], n, e);
				for (int b = 0; b < n; ++b)
					L[i][(size_t)b * n + a] -= cc[i - 1][b] * cc[i - 1][a] * e[b];
			}
		if (!cholesky(L[i], n))
			return 0;
	}
	return 1;
}

static int admm(Chain* c, const double* w2, double** z) {
	const int nb  = c->nb, n = c->n;
	double    rho = 1.0;
	double**  L   = malloc(sizeof(double*) * nb);
	double**  cc  = malloc(sizeof(double*) * nb); /* the coupling to the next block, per entry */
	double*   e   = malloc(sizeof(double) * n);
	double*   t   = malloc(sizeof(double) * n);
	for (int i = 0; i < nb; ++i) {
		L[i]  = malloc(sizeof(double) * n * n);
		cc[i] = calloc(n, sizeof(double));
		if (i + 1 < nb)
			for (int j = 0; j < n; ++j)
				cc[i][j] = w2[i] * c->D[i][j] * c->D[i + 1][j];
	}
	int ok = admm_factor(c, rho, L, cc, e);
	double** xx = malloc(sizeof(double*) * nb);
	double** u  = malloc(sizeof(double*) * nb);
	double** r  = malloc(sizeof(double*) * nb);
	for (int i = 0; i < nb; ++i) {
		xx[i] = malloc(sizeof(double) * n), u[i] = calloc(n, sizeof(double)), r[i] = malloc(sizeof(double) * n);
		memset(z[i], 0, sizeof(double) * n);
	}
	int it = 0;
	for (; ok && it < 20000; ++it) {
		/* forward along the chain */
		for (int i = 0; i < nb; ++i) {
			for (int j = 0; j < n; ++j)
				r[i][j] = c->g[i][j] + rho * (z[i][j] - u[i][j]);
			if (i > 0) {
				memcpy(t, r[i - 1], sizeof(double) * n);
				chol_solve(L[i - 1], n, t);
				for (int j = 0; j < n; ++j)
					r[i][j] += cc[i - 1][j] * t[j];
			}
		}
		/* back */
		for (int i = nb - 1; i >= 0; --i) {
			memcpy(xx[i], r[i], sizeof(double) * n);
			if (i + 1 < nb)
				for (int j = 0; j < n; ++j)
					xx[i][j] += cc[i][j] * xx[i + 1][j];
			chol_solve(L[i], n, xx[i]);
		}
		double pr = 0, du = 0, xn = 0, un = 0;
		for (int i = 0; i < nb; ++i)
			for (int j = 0; j < n; ++j) {
				const double zn = fmax(xx[i][j] + u[i][j], 0.0);
				du += (zn - z[i][j]) * (zn - z[i][j]);
				z[i][j] = zn;
				u[i][j] += xx[i][j] - zn;
				pr += (xx[i][j] - zn) * (xx[i][j] - zn);
				xn += zn * zn, un += u[i][j] * u[i][j];
			}
		const double tol = 1e-9 * sqrt((double)nb * n);
		if (sqrt(pr) < tol + 1e-7 * sqrt(xn) && rho * sqrt(du) < tol + 1e-7 * rho * sqrt(un))
			break;
		/* residual balancing: a step size that keeps the two residuals within a factor 10 of each other, refactorised */
		if (it % 25 == 24) {
			const double p2 = sqrt(pr), d2 = rho * sqrt(du);
			double       scale = p2 > 10 * d2 ? 2.0 : d2 > 10 * p2 ? 0.5 : 1.0;
			if (scale != 1.0) {
				rho *= scale;
				for (int i = 0; i < nb; ++i)
					for (int j = 0; j < n; ++j)
						u[i][j] /= scale;
				ok = admm_factor(c, rho, L, cc, e);
			}
		}
	}
	for (int i = 0; i < nb; ++i)
		free(L[i]), free(cc[i]), free(xx[i]), free(u[i]), free(r[i]);
	free(L), free(cc), free(xx), free(u), free(r), free(e), free(t);
	return ok ? it + 1 : 0;
}

/* min sum_i |data_i|^2 + regularisation, x >= 0: H_i (n x n, data and regularisation of block i), g_i, and w2[i] the
 * squared weight of (x_i - x_{i+1}). The result in x_out[i]. */
static int joint_nnls(int nb, int n, double* const* H, double* const* g, const double* w2, double** x_out) {
	Chain c = { nb, n };
	c.Hb    = malloc(sizeof(double*) * nb);
	c.g     = malloc(sizeof(double*) * nb);
	c.D     = malloc(sizeof(double*) * nb);
	c.L     = malloc(sizeof(double*) * nb);
	c.idx   = malloc(sizeof(int*) * nb);
	c.m     = calloc(nb, sizeof(int));
	c.w2    = (double*)w2;
	c.F     = malloc((size_t)nb * n);
	double  gmax = 0;
	double* trace_sum = calloc(1, sizeof(double));
	for (int i = 0; i < nb; ++i) {
		c.Hb[i]  = malloc(sizeof(double) * n * n);
		c.g[i]   = malloc(sizeof(double) * n);
		c.D[i]   = malloc(sizeof(double) * n);
		c.L[i]   = malloc(sizeof(double) * n * n);
		c.idx[i] = malloc(sizeof(int) * n);
		memcpy(c.Hb[i], H[i], sizeof(double) * n * n);
		const double couple = (i > 0 ? w2[i - 1] : 0) + (i + 1 < nb ? w2[i] : 0);
		for (int j = 0; j < n; ++j) {
			c.Hb[i][(size_t)j * n + j] += couple;
			*trace_sum += c.Hb[i][(size_t)j * n + j];
		}
	}
	/* a tiny diagonal so blocks without data or regularisation (the light mix's unused columns) stay solvable */
	const double tiny = 1e-13 * *trace_sum / ((double)nb * n);
	free(trace_sum);
	for (int i = 0; i < nb; ++i) {
		for (int j = 0; j < n; ++j) {
			c.Hb[i][(size_t)j * n + j] += tiny;
			c.D[i][j] = 1.0 / sqrt(c.Hb[i][(size_t)j * n + j]);
		}
		for (int a = 0; a < n; ++a)
			for (int b = 0; b < n; ++b)
				c.Hb[i][(size_t)a * n + b] *= c.D[i][a] * c.D[i][b];
		for (int j = 0; j < n; ++j) {
			c.g[i][j] = g[i][j] * c.D[i][j];
			gmax      = fmax(gmax, fabs(c.g[i][j]));
		}
	}
	double** x = malloc(sizeof(double*) * nb);
	double** y = malloc(sizeof(double*) * nb);
	for (int i = 0; i < nb; ++i)
		x[i] = malloc(sizeof(double) * n), y[i] = malloc(sizeof(double) * n);
	unsigned char* V = malloc((size_t)nb * n);
	c.failed_block   = -1;
	/* block principal pivoting from every entry free; on most problems it settles in a few steps */
	memset(c.F, 1, (size_t)nb * n);
	int          steps = 0, left = 0;
	const double t_bpp = now_s();
	int          ok    = bpp(&c, w2, gmax, x, y, V, 20, &steps, &left);
	if (!ok && c.failed_block < 0) {
		const double t_admm = now_s();
		/* it cycles: ADMM, which always converges, then pivoting again from its zero entries */
		double** z = malloc(sizeof(double*) * nb);
		for (int i = 0; i < nb; ++i)
			z[i] = malloc(sizeof(double) * n);
		const int iters = admm(&c, w2, z);
		for (int i = 0; i < nb; ++i)
			for (int j = 0; j < n; ++j)
				c.F[(size_t)i * n + j] = z[i][j] > 0;
		const double t_polish = now_s();
		int          steps2   = 0;
		ok                    = bpp(&c, w2, gmax, x, y, V, 30, &steps2, &left);
		printf("JOINT %d blocks of %d: pivoting cycled (%d steps, %.1f s), ADMM %d steps (%.1f s), pivoting from its answer %s in %d steps "
			   "(%.1f s)\n",
			   nb, n, steps, t_admm - t_bpp, iters, t_polish - t_admm, ok ? "settled" : "didn't settle", steps2, now_s() - t_polish);
		if (!ok && iters > 0) {
			/* ADMM's answer, within its tolerance */
			for (int i = 0; i < nb; ++i)
				memcpy(x[i], z[i], sizeof(double) * n);
			ok = 1;
			fprintf(stderr, "joint_nnls: pivoting cycled; ADMM's answer kept (%d steps; %d blocks of %d)\n", iters, nb, n);
		}
		for (int i = 0; i < nb; ++i)
			free(z[i]);
		free(z);
	}
	for (int i = 0; i < nb; ++i)
		for (int j = 0; j < n; ++j)
			x_out[i][j] = ok ? fmax(x[i][j], 0.0) * c.D[i][j] : 0.0;
	for (int i = 0; i < nb; ++i) {
		free(c.Hb[i]), free(c.g[i]), free(c.D[i]), free(c.L[i]), free(c.idx[i]), free(x[i]), free(y[i]);
	}
	free(c.Hb), free(c.g), free(c.D), free(c.L), free(c.idx), free(c.m), free(c.F), free(x), free(y), free(V);
	if (!ok && c.failed_block >= 0)
		fprintf(stderr, "joint_nnls: block %d of %d couldn't be factorised (%d unknowns each)\n", c.failed_block, nb, n);
	else if (!ok)
		fprintf(stderr, "joint_nnls: no solution (%d blocks of %d)\n", nb, n);
	return ok;
}

/* The smoothness between neighbouring entries of `blocks` nu x nv tables side by side (smooth_rows), as R^T R. */
static void smoothness(double* L, int n, int nu, int nv, int blocks) {
	memset(L, 0, sizeof(double) * n * n);
	for (int b = 0; b < blocks; ++b)
		for (int i = 0; i < nu; ++i)
			for (int j = 0; j < nv; ++j) {
				const int a = b * nu * nv + i * nv + j;
				for (int dd = 0; dd < 2; ++dd) {
					const int di = dd == 0, dj = dd == 1;
					if (i + di >= nu || j + dj >= nv)
						continue;
					const int c = b * nu * nv + (i + di) * nv + j + dj;
					L[(size_t)a * n + a] += 1, L[(size_t)c * n + c] += 1;
					L[(size_t)a * n + c] -= 1, L[(size_t)c * n + a] -= 1;
				}
			}
}

/* The relative error sqrt(|A x - y|^2 / |y|^2) from the normal equations. */
static double fit_error(const double* H, const double* g, double yy, const double* x, int n) {
	double q = yy;
	for (int a = 0; a < n; ++a) {
		double hx = 0;
		for (int b = 0; b < n; ++b)
			hx += H[(size_t)a * n + b] * x[b];
		q += x[a] * hx - 2 * g[a] * x[a];
	}
	return sqrt(fmax(q, 0.0) / fmax(yy, 1e-30));
}

/* Solves one table over the active frames: per frame H (data), g, ref; smoothness L (or NULL) times (smooth ref)^2,
 * ridge (ridge ref)^2, and the cost between neighbours (joint sqrt(ref_i ref_i+1))^2. */
static int solve_chain(int na, Frame* const* act, int n, const double* (*getH)(const Frame*), const double* (*getg)(const Frame*, int),
					   double (*getref)(const Frame*), int channel, const double* L, double smooth, double ridge,
					   double* (*out)(Frame*, int)) {
	double** H  = malloc(sizeof(double*) * na);
	double** g  = malloc(sizeof(double*) * na);
	double** x  = malloc(sizeof(double*) * na);
	double*  w2 = malloc(sizeof(double) * (na > 1 ? na - 1 : 1));
	for (int i = 0; i < na; ++i) {
		const double ref = getref(act[i]);
		H[i]             = malloc(sizeof(double) * n * n);
		memcpy(H[i], getH(act[i]), sizeof(double) * n * n);
		if (L && smooth > 0)
			for (size_t e = 0; e < (size_t)n * n; ++e)
				H[i][e] += smooth * smooth * ref * ref * L[e];
		if (ridge > 0)
			for (int j = 0; j < n; ++j)
				H[i][(size_t)j * n + j] += ridge * ridge * ref * ref;
		g[i] = (double*)getg(act[i], channel);
		x[i] = malloc(sizeof(double) * n);
		if (i + 1 < na)
			w2[i] = g_joint * g_joint * ref * getref(act[i + 1]);
	}
	const int ok = joint_nnls(na, n, H, g, w2, x);
	for (int i = 0; i < na; ++i) {
		double* dst = out(act[i], channel);
		for (int j = 0; j < n; ++j)
			dst[j] = x[i][j];
		free(H[i]), free(x[i]);
	}
	free(H), free(g), free(x), free(w2);
	return ok;
}

/* accessors */
static const double* get_Ha(const Frame* f) { return f->Ha; }
static const double* get_ga(const Frame* f, int c) { (void)c; return f->ga; }
static double        get_refa(const Frame* f) { return f->refa; }
static double*       out_alb(Frame* f, int c) { (void)c; return f->alb; }
static const double* get_Hf(const Frame* f) { return f->Hf; }
static const double* get_gf(const Frame* f, int c) { return f->gf[c]; }
static double        get_reff(const Frame* f) { return f->reff; }
static double        g_fire_tmp[MAX_FRAMES][N_FIRE];
static double*       out_fire_tmp(Frame* f, int c) {
    (void)c;
    for (int i = 0; i < g_frame_count; ++i)
        if (g_frames[i] == f)
            return g_fire_tmp[i];
    return g_fire_tmp[0];
}
static const double* get_Hm(const Frame* f) { return f->Hm; }
static const double* get_gm(const Frame* f, int c) { (void)c; return f->gm; }
static double        get_refm(const Frame* f) { return f->refm; }
static double*       out_mix(Frame* f, int c) { (void)c; return f->mix; }

/* ---- The passes ---- */

static int load_views(Frame* fr, const char* export_dir, const char* prefix) {
	ViewJob job = { export_dir, prefix, fr->frame };
	parallel_for(N_VIEWS, load_view, &job);
	for (int v = 0; v < N_VIEWS; ++v)
		fr->views[v] = job.views[v];
	return !job.failed;
}

static void run_pass(const Volume* vol, Frame* fr, int pass, const int* views, int count) {
	acc_reset(pass);
	MarchCtx ctx = { vol, fr, pass, views };
	parallel_for(count * g_pix, march_row, &ctx);
}

/* The optical depth toward +X (the grids' first axis), half of each voxel's own included, and the glow's blurs. */
static void volume_light(Volume* vol, double k) {
	const size_t count = (size_t)vol->n * vol->n * vol->n, nn = (size_t)vol->n * vol->n;
	vol->tau           = malloc(count * sizeof(float));
	for (size_t yz = 0; yz < nn; ++yz) {
		double acc = 0;
		for (int x = vol->n - 1; x >= 0; --x) {
			const double s = vol->d[(size_t)x * nn + yz] * k * vol->voxel;
			acc += s;
			vol->tau[(size_t)x * nn + yz] = (float)(acc - 0.5 * s);
		}
	}
	for (int gi = 0; gi < NGLOW; ++gi)
		vol->glow[gi] = gaussian_cube(vol->f, vol->n, g_axes.glow_m[gi] / vol->voxel);
}

/* ---- The six-way prototype (--sixway): the six-way flipbook's maps, and the references they were checked against ----
 *
 * Draws one view of a frame, the export's view from above (+Z, the view of today's flipbook), with the fit's model,
 * and writes what a six-way sprite would store and what to check it against:
 *   sixway_fFFF.npy: per pixel, the fire (3), the smoke's light from +X, -X, +Y, -Y, +Z, -Z (6 x RGB; +X is the
 *     image's right, +Y its top, +Z the viewer's side), the albedo along the ray (the game's model for point lights
 *     and ambient light), the alpha, where the smoke starts and ends along the view (z, toward the viewer, in metres),
 *     then EmberGen's own view: Emissive + Scattering (3), Albedo, Alpha, Render All minus Emissive + Scattering (3);
 *   sixref_fFFF.npy: the smoke's light (RGB) from each of the 34 directions of the grid's lines (the axes, the
 *     diagonals of the faces and of the cube, and 8 directions between them such as (2, 1, 0)), in six_dirs'
 *     order. Along the 8, the shadow reads one voxel every sqrt(5) voxels;
 *   sixpoint_fFFF.npy: per point light of six_points, the smoke's light drawn with the sun's model (shadowed through
 *     the smoke, with the phase) and with the game's model for point lights (the albedo times the fitted light,
 *     no shadow, no phase), RGB each;
 *   sixpoint_fFFF.json: the point lights' positions and intensities.
 * The light of a direction is in the fit's units: a light like the export's (intensity 100) gives the fit's light. */

#define SIX_CH 33
#define SIX_DIRS 34
#define SIX_POINTS 5
#define SIX_BATCH 6

static int g_sixway, g_sixway_maps_only;

/* The 34 directions: the axes first, in the maps' order, then the diagonals, then 8 between them. */
static int six_dirs(int s[SIX_DIRS][3]) {
	static const int axes[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
	int count = 0;
	for (int i = 0; i < 6; ++i)
		memcpy(s[count++], axes[i], sizeof axes[i]);
	for (int x = -1; x <= 1; ++x)
		for (int y = -1; y <= 1; ++y)
			for (int z = -1; z <= 1; ++z)
				if (abs(x) + abs(y) + abs(z) >= 2)
					s[count][0] = x, s[count][1] = y, s[count][2] = z, ++count;
	static const int between[8][3] = { { 2, 1, 0 }, { 1, 2, 0 }, { 2, 0, 1 }, { 2, 0, -1 },
									   { 0, 2, 1 }, { 0, 2, -1 }, { 1, 0, 2 }, { 1, 0, -2 } };
	for (int i = 0; i < 8; ++i)
		memcpy(s[count++], between[i], sizeof between[i]);
	return count;
}

/* The frame's maps, its 34 directions and its point lights (see the section's comment), with the shared model
 * (volume_model.c). */
static int six_frame(Volume* vol, const Frame* fr, const float* emb, const char* out_dir) {
	const int    n = vol->n;
	const size_t count = (size_t)n * n * n, npx = (size_t)g_pix * g_pix;
	char         path[1024];
	int          s[SIX_DIRS][3];
	six_dirs(s);
	const double t0 = now_s();
	VolumeGrids  g  = { n, { vol->origin[0], vol->origin[1], vol->origin[2] }, vol->voxel, vol->dmax, vol->d, vol->t, vol->f,
						{ vol->glow[0], vol->glow[1], vol->glow[2] } };
	VolumeTables t;
	t.k = fr->k;
	memcpy(t.alb, fr->alb, sizeof t.alb);
	memcpy(t.fire, fr->fire, sizeof t.fire);
	memcpy(t.mix, fr->mix, sizeof t.mix);
	memcpy(t.tints, fr->tints, sizeof t.tints);
	const SixwayView view = { g_pix, g_view_r, g_step, g_ray_reach, g_render_rays, g_offsets, 0 };
	/* the maps, with the six axes; then EmberGen's view from above beside them */
	float* part = malloc(npx * SIXWAY_MAP_CH * sizeof(float));
	vm_sixway_maps(&g, &g_axes, &t, &view, part);
	float* maps = calloc(npx * SIX_CH, sizeof(float));
	for (size_t p = 0; p < npx; ++p) {
		memcpy(maps + p * SIX_CH, part + p * SIXWAY_MAP_CH, SIXWAY_MAP_CH * sizeof(float));
		/* 25-27 Emissive + Scattering, 28 Albedo, 29 Alpha, 30-32 its light */
		for (int e = 0; e < N_CH && emb; ++e)
			maps[p * SIX_CH + SIXWAY_MAP_CH + e] = emb[p * N_CH + e];
	}
	free(part);
	int ok = 1;
	const int shape[3] = { g_pix, g_pix, SIX_CH };
	snprintf(path, sizeof path, "%s/sixway_f%03d.npy", out_dir, fr->frame);
	ok = write_npy_f32(path, maps, 3, shape);
	if (g_sixway_maps_only || !ok) {
		free(maps);
		printf("SIXWAY frame %d: maps (%.1f s)\n", fr->frame, now_s() - t0);
		fflush(stdout);
		return ok;
	}
	/* the 34 directions: the axes' light is the maps', the others in batches */
	float* refs = calloc(npx * SIX_DIRS * 3, sizeof(float));
	for (size_t p = 0; p < npx; ++p)
		for (int e = 0; e < 18; ++e)
			refs[p * SIX_DIRS * 3 + e] = maps[p * SIX_CH + 3 + e];
	float*      taus[SIX_BATCH];
	SixwayLight lights[SIX_BATCH];
	for (int b = 0; b < SIX_BATCH; ++b)
		taus[b] = malloc(count * sizeof(float));
	for (int first = 6; first < SIX_DIRS; first += SIX_BATCH) {
		const int nb = SIX_DIRS - first < SIX_BATCH ? SIX_DIRS - first : SIX_BATCH;
		for (int b = 0; b < nb; ++b) {
			const int*   q = s[first + b];
			const double l = sqrt((double)(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]));
			vm_tau_lattice(&g, t.k, q[0], q[1], q[2], taus[b]);
			lights[b].tau = taus[b];
			vm_per_shadow(&t, -(double)q[2] / l, lights[b].per_shadow);
		}
		float* lp = calloc(npx * nb * 3, sizeof(float));
		vm_sixway_march(&g, &g_axes, &t, &view, 1, lights, nb, NULL, 0, lp);
		for (size_t p = 0; p < npx; ++p)
			for (int e = 0; e < nb * 3; ++e)
				refs[p * SIX_DIRS * 3 + first * 3 + e] = lp[p * nb * 3 + e];
		free(lp);
	}
	for (int b = 0; b < SIX_BATCH; ++b)
		free(taus[b]);
	/* the point lights, around the frame's smoke box (density over 1% of its densest) */
	int lo[3] = { n, n, n }, hi[3] = { -1, -1, -1 };
	for (int x = 0; x < n; ++x)
		for (int y = 0; y < n; ++y)
			for (int z = 0; z < n; ++z)
				if (vol->d[((size_t)x * n + y) * n + z] > 0.01 * vol->dmax) {
					const int i[3] = { x, y, z };
					for (int a = 0; a < 3; ++a)
						lo[a] = i[a] < lo[a] ? i[a] : lo[a], hi[a] = i[a] > hi[a] ? i[a] : hi[a];
				}
	double centre[3], half = 0;
	for (int a = 0; a < 3; ++a) {
		centre[a] = vol->origin[a] + 0.5 * (lo[a] + hi[a]) * vol->voxel;
		half      = fmax(half, 0.5 * (hi[a] - lo[a]) * vol->voxel);
	}
	/* outside to the right, outside on the viewer's side, at the edge on the right, at the centre, behind */
	static const double where[SIX_POINTS][3] = { { 1.5, 0, 0 }, { 0, 0, 1.5 }, { 0.8, 0, 0 }, { 0, 0, 0 }, { 0, 0, -1.5 } };
	SixwayPoint         pts[SIX_POINTS];
	const int           m = n / 2;
	for (int pi = 0; pi < SIX_POINTS; ++pi) {
		SixwayPoint* p = &pts[pi];
		for (int a = 0; a < 3; ++a)
			p->pos[a] = centre[a] + where[pi][a] * half;
		/* as bright at the smoke box's centre as the sun, or for a light inside it, at the box's half size */
		const double dist = fmax(sqrt(where[pi][0] * where[pi][0] + where[pi][1] * where[pi][1] + where[pi][2] * where[pi][2]), 1.0) * half;
		p->intensity = dist * dist;
		p->r_min     = 0.05 * half;
		float* tau   = malloc((size_t)m * m * m * sizeof(float));
		vm_point_tau(&g, t.k, p->pos, tau);
		p->tau = tau;
	}
	float* pout = calloc(npx * SIX_POINTS * 6, sizeof(float));
	vm_sixway_march(&g, &g_axes, &t, &view, 2, NULL, 0, pts, SIX_POINTS, pout);
	for (int pi = 0; pi < SIX_POINTS; ++pi)
		free((void*)pts[pi].tau);
	const int rshape[4] = { g_pix, g_pix, SIX_DIRS, 3 };
	snprintf(path, sizeof path, "%s/sixref_f%03d.npy", out_dir, fr->frame);
	ok = ok && write_npy_f32(path, refs, 4, rshape);
	const int pshape[4] = { g_pix, g_pix, SIX_POINTS, 6 };
	snprintf(path, sizeof path, "%s/sixpoint_f%03d.npy", out_dir, fr->frame);
	ok = ok && write_npy_f32(path, pout, 4, pshape);
	snprintf(path, sizeof path, "%s/sixpoint_f%03d.json", out_dir, fr->frame);
	FILE* j = fopen(path, "w");
	if (j) {
		fprintf(j, "{\"centre\": [%.4f, %.4f, %.4f], \"half\": %.4f, \"points\": [", centre[0], centre[1], centre[2], half);
		for (int pi = 0; pi < SIX_POINTS; ++pi)
			fprintf(j, "%s{\"pos\": [%.4f, %.4f, %.4f], \"intensity\": %.6g, \"r_min\": %.4f}", pi ? ", " : "", pts[pi].pos[0],
					pts[pi].pos[1], pts[pi].pos[2], pts[pi].intensity, pts[pi].r_min);
		fprintf(j, "], \"dirs\": [");
		for (int di = 0; di < SIX_DIRS; ++di)
			fprintf(j, "%s[%d, %d, %d]", di ? ", " : "", s[di][0], s[di][1], s[di][2]);
		fprintf(j, "], \"view_width\": %.4f, \"k\": %.6g}\n", 2 * g_view_r, fr->k);
		fclose(j);
	} else
		ok = 0;
	free(maps);
	free(refs);
	free(pout);
	printf("SIXWAY frame %d: smoke box half %.1f m (%.1f s)\n", fr->frame, half, now_s() - t0);
	fflush(stdout);
	return ok;
}

/* Per view: sum |fit - EmberGen| / sum EmberGen on the luminance, where EmberGen's alpha is over 0.01. */
static double view_error(const float* ref, const float* fit, int which) {
	double num = 0, den = 0, tot = 0;
	for (size_t p = 0; p < (size_t)g_pix * g_pix; ++p) {
		const float* r = ref + p * N_CH;
		const float* x = fit + p * N_CH;
		if (!(r[4] > 0.01f))
			continue;
		double rv, xv;
		if (which == 3)
			rv = r[3], xv = x[3];
		else {
			rv = xv = 0;
			for (int ch = 0; ch < 3; ++ch) {
				/* 0: the fire, 5: the light, 8: both (Render All) */
				const double rr = which == 8 ? r[ch] + r[5 + ch] : r[which + ch];
				const double xx = which == 8 ? x[ch] + x[5 + ch] : x[which + ch];
				rv += LW[ch] * rr, xv += LW[ch] * xx;
			}
		}
		num += fabs(xv - rv), den += rv;
		for (int ch = 0; ch < 3; ++ch)
			tot += LW[ch] * (r[ch] + r[5 + ch]);
	}
	/* no error when the part compared holds under 0.1% of the view's light (no fire left, say) */
	return den > 1e-3 * tot && den > 0 ? num / den : NAN;
}

static const char* USAGE =
	"Usage: volume_fit [options] GRIDS_DIR EXPORT_DIR OUT_DIR FRAMES\n"
	"  GRIDS_DIR   EmberGen's VDBs (<name>_<frame>.vdb), or export_grids.py's grids (fFFF_{density,temperature,flames}.npy,\n"
	"              meta.json)\n"
	"  EXPORT_DIR  EmberGen's export: view_VV/<name>_F.exr and export.json\n"
	"  OUT_DIR     the tables (tables_fFFF.npz, tables3_fFFF.npz) and axes.json\n"
	"  FRAMES      0-98:2 (first-last:stride) or 0,2,4\n"
	"The fit (defaults: the settings of the study's fly-by):\n"
	"  --step M             the march step in metres (1)\n"
	"  --smooth X           the fire tables' smoothness (0.1)\n"
	"  --smooth-albedo X    the albedo table's smoothness (0.5)\n"
	"  --ridge X            the pull of every entry toward 0 (0.01)\n"
	"  --joint X            the cost between neighbouring frames (1)\n"
	"  --alphas A,B,C       the light's extinction factor per channel, each 0.8, 0.9, 1, 1.12 or 1.25 (0.9,1.12,1.25)\n"
	"  --density-axis W     the albedo's density axis over the densest voxel of the frame or of the asset (asset)\n"
	"  --glow-albedo        the glow multiplied by the albedo, as the sun's light is (no gain on explosion001)\n"
	"  --offsets            sample offsets in the march (the game no longer has them)\n"
	"  --render-rays N      drawing views: rays per pixel, each with its own start and offsets, averaged (4)\n"
	"  --temperature-top T  the temperature axis's top (the asset's 99.99th percentile)\n"
	"  --flames-top F       the flames axis's top (the asset's 99.99th percentile)\n"
	"Checks:\n"
	"  --test-views LIST    views left out of the fit, such as 12,8,2,14 (view 8 is the only one facing the light)\n"
	"  --render FRAMES      draw these frames' 18 views from the tables: the error per view against EmberGen's, and\n"
	"                       OUT_DIR/views_fFFF.npy for fit_views.py\n"
	"  --reference DIR      another fit's tables, measured on these equations\n"
	"  --sixway FRAMES      with --tables: the six-way prototype's maps and references for these frames, from above\n"
	"                       (the prototype of volume_bake sixway's maps, with references to check them)\n"
	"  --sixway-maps FRAMES as --sixway, the maps only\n"
	"  --tables DIR         no fit: draw --render's frames with these tables, read by their axes.json, or for older tables\n"
	"                       by --temperature-top, --flames-top and --density-axis\n"
	"  --density-scale-grids DIR  with --density-axis frame: each frame's densest voxel from these grids, as a renderer\n"
	"                       given DMAX_GRIDS does\n"
	"  --resolution N       the size the views are compared at: 256, or 512 or 1024 to see finer detail (256)\n"
	"  --threads N          (all cores)\n";

/* A histogram's value under which `share` of its samples are; bins of `width` from 0. */
static double histogram_quantile(const uint64_t* h, int bins, double width, double share) {
	uint64_t total = 0;
	for (int i = 0; i < bins; ++i)
		total += h[i];
	uint64_t acc = 0;
	for (int i = 0; i < bins; ++i) {
		acc += h[i];
		if ((double)acc >= share * (double)total)
			return (i + 1) * width;
	}
	return bins * width;
}

int main(int argc, char** argv) {
	const char *render_list = NULL, *reference = NULL, *test_views = NULL, *tables_dir = NULL, *scale_dir = NULL;
	double      temp_top = 0, flame_top = 0;
	int         threads = SDL_GetNumLogicalCPUCores();
	const char* pos[4];
	int         npos = 0;
	for (int i = 1; i < argc; ++i) {
		const char* a   = argv[i];
		const char* val = i + 1 < argc ? argv[i + 1] : NULL;
#define NEED_VALUE                                                    \
	if (!val) {                                                       \
		fprintf(stderr, "%s needs a value\n%s", a, USAGE);            \
		return 2;                                                     \
	}                                                                 \
	++i
		if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
			fputs(USAGE, stdout);
			return 0;
		} else if (!strcmp(a, "--step")) {
			NEED_VALUE;
			g_step = atof(val);
		} else if (!strcmp(a, "--smooth")) {
			NEED_VALUE;
			g_smooth_fire = atof(val);
		} else if (!strcmp(a, "--smooth-albedo")) {
			NEED_VALUE;
			g_smooth_alb = atof(val);
		} else if (!strcmp(a, "--ridge")) {
			NEED_VALUE;
			g_ridge = atof(val);
		} else if (!strcmp(a, "--joint")) {
			NEED_VALUE;
			g_joint = atof(val);
		} else if (!strcmp(a, "--alphas")) {
			NEED_VALUE;
			if (parse_list(val, g_axes.alphas, 3) != 3) {
				fprintf(stderr, "--alphas: three numbers, such as 0.9,1.12,1.25\n");
				return 2;
			}
		} else if (!strcmp(a, "--density-axis")) {
			NEED_VALUE;
			if (strcmp(val, "frame") && strcmp(val, "asset")) {
				fprintf(stderr, "--density-axis: frame or asset\n");
				return 2;
			}
			g_axes.density_asset = !strcmp(val, "asset");
		} else if (!strcmp(a, "--glow-albedo")) {
			g_axes.glow_albedo = 1;
		} else if (!strcmp(a, "--offsets")) {
			g_offsets = 1;
		} else if (!strcmp(a, "--render-rays")) {
			NEED_VALUE;
			g_render_rays = atoi(val);
			if (g_render_rays < 1 || g_render_rays > 64) {
				fprintf(stderr, "--render-rays: 1 to 64\n");
				return 2;
			}
		} else if (!strcmp(a, "--temperature-top")) {
			NEED_VALUE;
			temp_top = atof(val);
		} else if (!strcmp(a, "--flames-top")) {
			NEED_VALUE;
			flame_top = atof(val);
		} else if (!strcmp(a, "--test-views")) {
			NEED_VALUE;
			test_views = val;
		} else if (!strcmp(a, "--render")) {
			NEED_VALUE;
			render_list = val;
		} else if (!strcmp(a, "--sixway") || !strcmp(a, "--sixway-maps")) {
			NEED_VALUE;
			render_list        = val;
			g_sixway           = 1;
			g_sixway_maps_only = !strcmp(a, "--sixway-maps");
		} else if (!strcmp(a, "--tables")) {
			NEED_VALUE;
			tables_dir = val;
		} else if (!strcmp(a, "--density-scale-grids")) {
			NEED_VALUE;
			scale_dir = val;
		} else if (!strcmp(a, "--reference")) {
			NEED_VALUE;
			reference = val;
		} else if (!strcmp(a, "--resolution")) {
			NEED_VALUE;
			g_pix = atoi(val);
			if (g_pix < 16 || g_pix > 4096) {
				fprintf(stderr, "--resolution: 16 to 4096\n");
				return 2;
			}
		} else if (!strcmp(a, "--threads")) {
			NEED_VALUE;
			threads = atoi(val);
		} else if (a[0] == '-' && a[1] == '-') {
			fprintf(stderr, "unknown option %s\n%s", a, USAGE);
			return 2;
		} else if (npos < 4)
			pos[npos++] = a;
		else {
			fprintf(stderr, "too many arguments\n%s", USAGE);
			return 2;
		}
#undef NEED_VALUE
	}
	if (npos != 4 || !(g_step > 0)) {
		fputs(USAGE, stderr);
		return 2;
	}
	const char *grids_dir = pos[0], *export_dir = pos[1], *out_dir = pos[2];
	for (int ai = 0; ai < 4; ++ai) {
		const double want = ai == 0 ? 1.0 : g_axes.alphas[ai - 1];
		g_alpha_index[ai] = -1;
		for (int a = 0; a < NALPHA; ++a)
			if (fabs(ALPHAS[a] - want) < 1e-9)
				g_alpha_index[ai] = a;
		if (g_alpha_index[ai] < 0) {
			fprintf(stderr, "--alphas: %g isn't one of 0.8, 0.9, 1, 1.12, 1.25\n", want);
			return 2;
		}
	}
	g_threads = threads < 1 ? 1 : threads > MAX_THREADS ? MAX_THREADS : threads;
	if (test_views) {
		double v[N_VIEWS];
		const int n = parse_list(test_views, v, N_VIEWS);
		if (n < 0) {
			fprintf(stderr, "--test-views: view numbers, such as 12,8,2,14\n");
			return 2;
		}
		for (int i = 0; i < n; ++i)
			if (v[i] >= 0 && v[i] < N_VIEWS)
				g_is_test[(int)v[i]] = 1;
	}
	for (int v = 0; v < N_VIEWS; ++v)
		if (!g_is_test[v])
			g_train[g_ntrain++] = v;
	if (!g_ntrain) {
		fprintf(stderr, "--test-views leaves no view to fit\n");
		return 2;
	}
	if (!make_views()) {
		fprintf(stderr, "the view grid doesn't give 18 views\n");
		return 1;
	}
	/* frames */
	int frames[MAX_FRAMES], nf = 0, a0, a1, st;
	if (sscanf(pos[3], "%d-%d:%d", &a0, &a1, &st) == 3 && st > 0) {
		for (int f = a0; f <= a1 && nf < MAX_FRAMES; f += st)
			frames[nf++] = f;
	} else {
		double list[MAX_FRAMES];
		const int n = parse_list(pos[3], list, MAX_FRAMES);
		for (int i = 0; i < n; ++i)
			frames[nf++] = (int)list[i];
	}
	if (!nf) {
		fprintf(stderr, "no frames in \"%s\"\n", pos[3]);
		return 2;
	}
	/* the grids' placement */
	char   path[1024];
	size_t size = 0;
	snprintf(path, sizeof path, "%s/meta.json", grids_dir);
	char*  meta = read_file(path, &size);
	Volume vol  = { 0 };
	vol.origin[0] = meta ? json_number_at(meta, "origin", 0) : NAN;
	vol.origin[1] = meta ? json_number_at(meta, "origin", 1) : NAN;
	vol.origin[2] = meta ? json_number_at(meta, "origin", 2) : NAN;
	vol.voxel     = meta ? json_number_at(meta, "voxel", 0) : NAN;
	const int has_meta = meta != NULL;
	free(meta);
	if (!has_meta) {
		/* a folder of VDBs: the placement from the first one's density grid */
		int    count = 0;
		char** names = SDL_GlobDirectory(grids_dir, "*.vdb", 0, &count);
		if (names && count > 0) {
			const char* last = strrchr(names[0], '_');
			if (last) {
				snprintf(g_vdb_prefix, sizeof g_vdb_prefix, "%.*s", (int)(last - names[0] + 1), names[0]);
				static const char* dn[1] = { "density" };
				static const int   zero[3] = { 0, 0, 0 };
				char               err[512];
				VdbDense           d;
				snprintf(path, sizeof path, "%s/%s", grids_dir, names[0]);
				if (vdb_read_dense(path, dn, 1, zero, zero, &d, err, sizeof err)) {
					for (int a = 0; a < 3; ++a)
						vol.origin[a] = d.translation[a];
					vol.voxel = d.voxel[0];
					vdb_dense_free(&d);
				} else
					fprintf(stderr, "%s\n", err);
			}
		}
		SDL_free(names);
		snprintf(path, sizeof path, "%s (no meta.json, nor VDB files)", grids_dir);
	}
	if (!isfinite(vol.origin[0]) || !isfinite(vol.origin[1]) || !isfinite(vol.origin[2]) || !(vol.voxel > 0)) {
		fprintf(stderr, "%s: no origin or voxel\n", path);
		return 1;
	}
	/* the export's facts */
	snprintf(path, sizeof path, "%s/export.json", export_dir);
	char* ej = read_file(path, &size);
	if (!ej) {
		fprintf(stderr, "%s: missing. It holds the export's facts, such as\n"
						"  {\"view_width\": 285, \"light_direction\": [1, 0, 0], \"light_intensity\": 100}\n",
				path);
		return 1;
	}
	const double view_width = json_number_at(ej, "view_width", 0);
	const double ld[3] = { json_number_at(ej, "light_direction", 0), json_number_at(ej, "light_direction", 1),
						   json_number_at(ej, "light_direction", 2) };
	const double light_intensity = json_number_at(ej, "light_intensity", 0);
	free(ej);
	if (!(view_width > 0)) {
		fprintf(stderr, "%s: no view_width\n", path);
		return 1;
	}
	if (!(ld[0] > 0) || fabs(ld[1]) > 1e-9 || fabs(ld[2]) > 1e-9) {
		fprintf(stderr, "%s: light_direction must be [1, 0, 0] (toward +X) for now\n", path);
		return 1;
	}
	g_view_r = view_width / 2;
	/* the EXRs' name: view_00's files are <prefix><frame>.exr */
	snprintf(path, sizeof path, "%s/view_00", export_dir);
	int    globbed = 0;
	char** names   = SDL_GlobDirectory(path, "*.exr", 0, &globbed);
	char   prefix[512] = "";
	if (names && globbed > 0) {
		const char* last = strrchr(names[0], '_');
		if (last)
			snprintf(prefix, sizeof prefix, "%.*s", (int)(last - names[0] + 1), names[0]);
	}
	SDL_free(names);
	if (!prefix[0]) {
		fprintf(stderr, "%s: no <name>_<frame>.exr files\n", path);
		return 1;
	}
	/* the asset: its densest voxel, its temperature and flames axes, from every frame's grids */
	{
		enum { TBINS = 100000, FBINS = 100000 };
		const double tbin = 1.0, fbin = 0.001;
		uint64_t*    th = calloc(TBINS, sizeof(uint64_t));
		uint64_t*    fh = calloc(FBINS, sizeof(uint64_t));
		const double t0 = now_s();
		for (int i = 0; i < nf; ++i) {
			if (!volume_load(&vol, grids_dir, frames[i]))
				return 1;
			g_axes.density_top = fmax(g_axes.density_top, vol.dmax);
			const size_t count = (size_t)vol.n * vol.n * vol.n;
			for (size_t e = 0; e < count; ++e) {
				if (vol.dmax > 0 && vol.d[e] > 0.002 * vol.dmax) {
					const int b = (int)(fmax(vol.t[e], 0.0) / tbin);
					th[b < TBINS ? b : TBINS - 1]++;
				}
				if (vol.f[e] > 0) {
					const int b = (int)(vol.f[e] / fbin);
					fh[b < FBINS ? b : FBINS - 1]++;
				}
			}
			volume_free(&vol);
		}
		g_axes.temp_top  = temp_top > 0 ? temp_top : ceil(histogram_quantile(th, TBINS, tbin, 0.9999) / 10.0) * 10.0;
		g_axes.flame_top = flame_top > 0 ? flame_top : ceil(histogram_quantile(fh, FBINS, fbin, 0.9999) * 100.0) / 100.0;
		free(th);
		free(fh);
		if (!(g_axes.density_top > 0) || !(g_axes.temp_top > 0) || !(g_axes.flame_top > 0)) {
			fprintf(stderr, "the grids hold no smoke or no flames\n");
			return 1;
		}
		/* rays reach the grids' farthest corner from the views' centre (the origin), plus a voxel */
		g_ray_reach = 0;
		for (int c = 0; c < 8; ++c) {
			double d2 = 0;
			for (int a = 0; a < 3; ++a) {
				const double x = vol.origin[a] + ((c >> a) & 1 ? (vol.n - 1) * vol.voxel : 0.0);
				d2 += x * x;
			}
			g_ray_reach = fmax(g_ray_reach, sqrt(d2));
		}
		g_ray_reach += vol.voxel;
		for (int gi = 0; gi < NGLOW; ++gi)
			g_axes.glow_m[gi] = GLOW_SHARE[gi] * vol.n * vol.voxel;
		printf("ASSET densest %.3f, temperature axis to %.0f, flames axis to %.2f, rays reach %.1f m, glow blurs %.1f %.1f %.1f m, "
			   "views %.1f m wide, light intensity %g (%.1f s)\n",
			   g_axes.density_top, g_axes.temp_top, g_axes.flame_top, g_ray_reach, g_axes.glow_m[0], g_axes.glow_m[1], g_axes.glow_m[2], view_width, light_intensity,
			   now_s() - t0);
	}
	SDL_CreateDirectory(out_dir);
	for (int t = 0; t < g_threads; ++t)
		g_acc[t] = calloc(1, sizeof(Acc));
	printf("FIT %d frames, %d threads, step %.2f m, smoothness %.3g (fire) %.3g (albedo), ridge %.3g, joint %.3g, density axis over the %s's "
		   "densest, glow %s the albedo\n",
		   nf, g_threads, g_step, g_smooth_fire, g_smooth_alb, g_ridge, g_joint, g_axes.density_asset ? "asset" : "frame",
		   g_axes.glow_albedo ? "times" : "without");
	fflush(stdout);
	const double t_start = now_s();

	Frame* act[MAX_FRAMES];
	int    na = 0;
	if (tables_dir) {
		/* --tables: no fit; the frames of --render, with these tables, read by their axes.json if they have one */
		if (!render_list) {
			fprintf(stderr, "--tables needs --render or --sixway\n");
			return 2;
		}
		snprintf(path, sizeof path, "%s/axes.json", tables_dir);
		char* aj = read_file(path, &size);
		if (aj) {
			g_axes.temp_offset   = json_number_at(aj, "temperature_offset", 0);
			g_axes.temp_top      = json_number_at(aj, "temperature_top", 0);
			g_axes.flame_top     = json_number_at(aj, "flames_top", 0);
			g_axes.density_top   = json_number_at(aj, "density_top", 0);
			g_axes.density_asset = strstr(aj, "\"asset\"") != NULL;
			g_axes.glow_albedo   = json_number_at(aj, "glow_albedo", 0) > 0.5;
			for (int gi = 0; gi < NGLOW; ++gi)
				g_axes.glow_m[gi] = json_number_at(aj, "glow_m", gi);
			free(aj);
		}
		printf("TABLES %s, read with temperature axis to %.0f, flames axis to %.2f, density axis over the %s's densest%s\n", tables_dir,
			   g_axes.temp_top, g_axes.flame_top, g_axes.density_asset ? "asset" : "frame", scale_dir ? " (from the other grids)" : "");
		double list[MAX_FRAMES];
		const int nl = parse_list(render_list, list, MAX_FRAMES);
		for (int i = 0; i < nl; ++i) {
			Frame* fr = calloc(1, sizeof(Frame));
			fr->frame = (int)list[i];
			double k  = 0;
			snprintf(path, sizeof path, "%s/tables_f%03d.npz", tables_dir, fr->frame);
			int ok = read_npz_array(path, "A", fr->alb, N_ALB) == N_ALB && read_npz_array(path, "k", &k, 1) == 1;
			snprintf(path, sizeof path, "%s/tables3_f%03d.npz", tables_dir, fr->frame);
			ok = ok && read_npz_array(path, "fire_x", fr->fire, N_FIRE * 3) == N_FIRE * 3 &&
				 read_npz_array(path, "light_mix", fr->mix, N_MIX) == N_MIX && read_npz_array(path, "light_tints", fr->tints, 3) == 3 &&
				 read_npz_array(path, "light_alphas", g_axes.alphas, 3) == 3;
			if (!ok) {
				fprintf(stderr, "%s: no tables for frame %d\n", tables_dir, fr->frame);
				return 1;
			}
			fr->k      = k;
			fr->active = 1;
			if (!load_views(fr, export_dir, prefix))
				return 1;
			g_frames[g_frame_count++] = fr;
			act[na++]                 = fr;
		}
		goto draw;
	}
	/* 1. per frame: the views, k and the albedo's equations */
	for (int i = 0; i < nf; ++i) {
		const double t0 = now_s();
		Frame*       fr = calloc(1, sizeof(Frame));
		fr->frame       = frames[i];
		g_frames[g_frame_count++] = fr;
		if (!volume_load(&vol, grids_dir, fr->frame) || !load_views(fr, export_dir, prefix))
			return 1;
		const double t_load = now_s() - t0;
		/* the pixels counted: alpha over 0.01, or fire over 1e-4 of the frame's brightest (1e-3 in the Python fit) */
		float bright = 0;
		for (int v = 0; v < N_VIEWS; ++v)
			for (size_t p = 0; p < (size_t)g_pix * g_pix; ++p) {
				const float* px = fr->views[v] + p * N_CH;
				bright          = fmaxf(bright, fmaxf(px[0], fmaxf(px[1], px[2])));
			}
		fr->fire_threshold = bright > 0 ? 1e-4f * bright : 1e30f;
		run_pass(&vol, fr, 0, g_train, g_ntrain);
		size_t nks = 0;
		for (int t = 0; t < g_threads; ++t)
			nks += g_acc[t]->nks;
		double* ks = malloc(sizeof(double) * (nks ? nks : 1));
		nks        = 0;
		for (int t = 0; t < g_threads; ++t) {
			memcpy(ks + nks, g_acc[t]->ks, sizeof(double) * g_acc[t]->nks);
			nks += g_acc[t]->nks;
		}
		fr->k = median(ks, nks);
		free(ks);
		const int k_ok = isfinite(fr->k);
		run_pass(&vol, fr, 1, g_train, g_ntrain);
		for (int t = 0; t < g_threads; ++t) {
			const Acc* a = g_acc[t];
			fr->rows += a->rows;
			fr->yya += a->yya;
			for (int e = 0; e < N_ALB * N_ALB; ++e)
				fr->Ha[e] += a->Ha[e];
			for (int e = 0; e < N_ALB; ++e)
				fr->ga[e] += a->ga[e];
		}
		fr->refa   = column_ref(fr->Ha, N_ALB);
		fr->active = k_ok && fr->rows >= 200;
		volume_free(&vol);
		printf("FRAME %d: k %.3f, %ld pixels%s (views %.1f s, equations %.1f s)\n", fr->frame, fr->k, fr->rows, fr->active ? "" : ", empty",
			   t_load, now_s() - t0 - t_load);
		fflush(stdout);
	}
	double kk[MAX_FRAMES];
	for (int i = 0; i < nf; ++i)
		if (g_frames[i]->active)
			kk[na] = g_frames[i]->k, act[na++] = g_frames[i];
	if (!na) {
		fprintf(stderr, "no frame has an explosion\n");
		return 1;
	}
	/* frames without an explosion get the others' typical k (their tables are 0) */
	const double k_typical = median(kk, (size_t)na);
	for (int i = 0; i < nf; ++i)
		if (!g_frames[i]->active)
			g_frames[i]->k = k_typical;
	/* 2. the albedo, over the active frames together */
	static double La[N_ALB * N_ALB], Lf[N_FIRE * N_FIRE];
	smoothness(La, N_ALB, NT, ND, 1);
	smoothness(Lf, N_FIRE, NT, NF, 2);
	double t0 = now_s();
	if (!solve_chain(na, act, N_ALB, get_Ha, get_ga, get_refa, 0, La, g_smooth_alb, g_ridge, out_alb))
		return 1;
	printf("ALBEDO solved over %d frames (%.1f s)\n", na, now_s() - t0);
	fflush(stdout);

	/* 3. per active frame: the fire and light equations, with that albedo */
	for (int i = 0; i < na; ++i) {
		Frame* fr = act[i];
		t0        = now_s();
		if (!volume_load(&vol, grids_dir, fr->frame))
			return 1;
		volume_light(&vol, fr->k);
		run_pass(&vol, fr, 2, g_train, g_ntrain);
		for (int t = 0; t < g_threads; ++t) {
			const Acc* a = g_acc[t];
			for (int e = 0; e < N_FIRE * N_FIRE; ++e)
				fr->Hf[e] += a->Hf[e];
			for (int ch = 0; ch < 3; ++ch) {
				fr->yyf[ch] += a->yyf[ch];
				fr->yt[ch] += a->yt[ch];
				for (int e = 0; e < N_FIRE; ++e)
					fr->gf[ch][e] += a->gf[ch][e];
				for (int e = 0; e < N_MIX; ++e)
					fr->ht[ch][e] += a->ht[ch][e];
				for (int e = 0; e < N_MIX * N_MIX; ++e)
					fr->Gt[ch][e] += a->Gt[ch][e];
			}
			for (int e = 0; e < N_MIX * N_MIX; ++e)
				fr->Hm[e] += a->Hm[e];
			for (int e = 0; e < N_MIX; ++e)
				fr->gm[e] += a->gm[e];
			fr->yym += a->yym;
		}
		fr->reff = column_ref(fr->Hf, N_FIRE);
		fr->refm = column_ref(fr->Hm, N_MIX);
		volume_free(&vol);
		printf("FRAME %d: fire and light equations (%.1f s)\n", fr->frame, now_s() - t0);
		fflush(stdout);
	}
	/* 4. the fire per channel, the light mix, the tints */
	t0 = now_s();
	for (int ch = 0; ch < 3; ++ch) {
		if (!solve_chain(na, act, N_FIRE, get_Hf, get_gf, get_reff, ch, Lf, g_smooth_fire, g_ridge, out_fire_tmp))
			return 1;
		for (int i = 0; i < na; ++i) {
			const double* src = out_fire_tmp(act[i], 0);
			for (int j = 0; j < N_FIRE; ++j)
				act[i]->fire[j * 3 + ch] = src[j];
		}
	}
	if (!solve_chain(na, act, N_MIX, get_Hm, get_gm, get_refm, 0, NULL, 0.0, 0.0, out_mix))
		return 1;
	/* tints: per channel, |y - t p|^2 = a t^2 - 2 b t + yy, a = mix G mix, b = mix h, over the frames together */
	for (int ch = 0; ch < 3; ++ch) {
		double** H  = malloc(sizeof(double*) * na);
		double** g  = malloc(sizeof(double*) * na);
		double** x  = malloc(sizeof(double*) * na);
		double*  w2 = malloc(sizeof(double) * na);
		double*  sa = malloc(sizeof(double) * na);
		for (int i = 0; i < na; ++i) {
			double am = 0, bm = 0;
			for (int p = 0; p < N_MIX; ++p) {
				bm += act[i]->mix[p] * act[i]->ht[ch][p];
				for (int q = 0; q < N_MIX; ++q)
					am += act[i]->mix[p] * act[i]->Gt[ch][p * N_MIX + q] * act[i]->mix[q];
			}
			H[i] = malloc(sizeof(double)), g[i] = malloc(sizeof(double)), x[i] = malloc(sizeof(double));
			H[i][0] = fmax(am, 1e-30);
			g[i][0] = bm;
			sa[i]   = sqrt(H[i][0]);
		}
		for (int i = 0; i + 1 < na; ++i)
			w2[i] = g_joint * g_joint * sa[i] * sa[i + 1];
		if (!joint_nnls(na, 1, H, g, w2, x))
			return 1;
		for (int i = 0; i < na; ++i) {
			act[i]->tints[ch] = x[i][0];
			free(H[i]), free(g[i]), free(x[i]);
		}
		free(H), free(g), free(x), free(w2), free(sa);
	}
	printf("FIRE and LIGHT solved (%.1f s)\n", now_s() - t0);

	/* 5. errors on the fit pixels, and the tables */
	double ea = 0, ef = 0, el = 0;
	for (int i = 0; i < na; ++i) {
		Frame* f = act[i];
		ea += fit_error(f->Ha, f->ga, f->yya, f->alb, N_ALB);
		double num = 0, den = 0, xf[N_FIRE];
		for (int ch = 0; ch < 3; ++ch) {
			for (int j = 0; j < N_FIRE; ++j)
				xf[j] = f->fire[j * 3 + ch];
			const double e = fit_error(f->Hf, f->gf[ch], f->yyf[ch], xf, N_FIRE);
			num += e * e * f->yyf[ch], den += f->yyf[ch];
		}
		ef += sqrt(num / fmax(den, 1e-30));
		double ln = 0, ld = 0;
		for (int ch = 0; ch < 3; ++ch) {
			double am = 0, bm = 0;
			for (int p = 0; p < N_MIX; ++p) {
				bm += f->mix[p] * f->ht[ch][p];
				for (int q = 0; q < N_MIX; ++q)
					am += f->mix[p] * f->Gt[ch][p * N_MIX + q] * f->mix[q];
			}
			ln += f->tints[ch] * f->tints[ch] * am - 2 * f->tints[ch] * bm + f->yt[ch];
			ld += f->yt[ch];
		}
		el += sqrt(fmax(ln, 0.0) / fmax(ld, 1e-30));
	}
	printf("RESULTS over %d frames, error on the fit pixels: albedo %.1f%%, fire with glow %.1f%%, light %.1f%%\n", na, 100 * ea / na,
		   100 * ef / na, 100 * el / na);
	for (int i = 0; i < nf; ++i) {
		Frame* f = g_frames[i];
		if (!f->active) {
			memset(f->alb, 0, sizeof f->alb);
			memset(f->fire, 0, sizeof f->fire);
			memset(f->mix, 0, sizeof f->mix);
			memset(f->tints, 0, sizeof f->tints);
		}
		const NpyArray t1[2] = { { "A", f->alb, 1, { N_ALB } }, { "k", &f->k, 0, { 0 } } };
		const NpyArray t3[5] = { { "fire_x", f->fire, 2, { N_FIRE, 3 } }, { "light_mix", f->mix, 1, { N_MIX } },
								 { "light_alphas", g_axes.alphas, 1, { 3 } }, { "light_tints", f->tints, 1, { 3 } },
								 { "k", &f->k, 0, { 0 } } };
		snprintf(path, sizeof path, "%s/tables_f%03d.npz", out_dir, f->frame);
		int ok = write_npz(path, t1, 2);
		snprintf(path, sizeof path, "%s/tables3_f%03d.npz", out_dir, f->frame);
		ok = ok && write_npz(path, t3, 5);
		if (!ok) {
			fprintf(stderr, "%s: not written\n", path);
			return 1;
		}
	}
	/* axes.json: how a renderer reads these tables */
	snprintf(path, sizeof path, "%s/axes.json", out_dir);
	FILE* axes = fopen(path, "w");
	if (!axes) {
		fprintf(stderr, "%s: not written\n", path);
		return 1;
	}
	fprintf(axes,
			"{\n  \"temperature_offset\": %.9g,\n  \"temperature_top\": %.9g,\n  \"flames_top\": %.9g,\n"
			"  \"density_axis\": \"%s\",\n  \"density_top\": %.9g,\n  \"glow_m\": [%.9g, %.9g, %.9g],\n  \"glow_albedo\": %d\n}\n",
			g_axes.temp_offset, g_axes.temp_top, g_axes.flame_top, g_axes.density_asset ? "asset" : "frame", g_axes.density_top, g_axes.glow_m[0], g_axes.glow_m[1],
			g_axes.glow_m[2], g_axes.glow_albedo);
	fclose(axes);
draw:
	/* --sixway: the six-way prototype's maps and references, instead of --render's views */
	if (render_list && g_sixway) {
		int top = -1;
		for (int v = 0; v < N_VIEWS; ++v)
			if (g_view[v][2] > 0.999)
				top = v;
		for (int i = 0; i < na; ++i) {
			if (!volume_load(&vol, grids_dir, act[i]->frame))
				return 1;
			for (int gi = 0; gi < NGLOW; ++gi)
				vol.glow[gi] = gaussian_cube(vol.f, vol.n, g_axes.glow_m[gi] / vol.voxel);
			const int ok = six_frame(&vol, act[i], top >= 0 ? act[i]->views[top] : NULL, out_dir);
			volume_free(&vol);
			if (!ok) {
				fprintf(stderr, "%s: the six-way maps of frame %d weren't written\n", out_dir, act[i]->frame);
				return 1;
			}
		}
		render_list = NULL;
	}
	/* --render: the views drawn from the tables, against EmberGen's */
	if (render_list) {
		static const char* what[4]  = { "fire", "albedo", "light", "Render All" };
		static const int   which[4] = { 0, 3, 5, 8 };
		double             sum[2][4]  = { { 0 } };
		int                nsum[2][4] = { { 0 } };
		int                all[N_VIEWS];
		for (int v = 0; v < N_VIEWS; ++v)
			all[v] = v;
		for (const char* s = render_list; *s;) {
			char*     end;
			const int want = (int)strtol(s, &end, 10);
			if (end == s)
				break;
			s = end;
			if (*s == ',')
				++s;
			else if (*s)
				break;
			Frame* fr = NULL;
			for (int i = 0; i < na; ++i)
				if (act[i]->frame == want)
					fr = act[i];
			if (!fr) {
				fprintf(stderr, "--render: frame %d wasn't fitted or has no explosion\n", want);
				continue;
			}
			if (!volume_load(&vol, grids_dir, fr->frame))
				return 1;
			if (scale_dir) {
				/* each frame's densest voxel from other grids, as the fly-by's DMAX_GRIDS */
				int    sn = 0;
				float* sd;
				snprintf(path, sizeof path, "%s/f%03d_density.npy", scale_dir, fr->frame);
				if (!(sd = load_npy_cube(path, &sn)))
					return 1;
				vol.dmax = 0;
				for (size_t e = 0; e < (size_t)sn * sn * sn; ++e)
					vol.dmax = fmax(vol.dmax, sd[e]);
				free(sd);
			}
			volume_light(&vol, fr->k);
			const size_t per_view = (size_t)g_pix * g_pix * N_CH;
			float*       both     = calloc(2 * N_VIEWS * per_view, sizeof(float));
			MarchCtx     ctx      = { &vol, fr, 3, all };
			for (int v = 0; v < N_VIEWS; ++v) {
				memcpy(both + v * per_view, fr->views[v], per_view * sizeof(float));
				ctx.out[v] = both + (N_VIEWS + v) * per_view;
			}
			/* several rays per pixel, each with its own offsets, averaged */
			float* one = g_render_rays > 1 ? malloc(N_VIEWS * per_view * sizeof(float)) : NULL;
			for (int ray = 0; ray < g_render_rays; ++ray) {
				g_ray_seed = (uint32_t)ray;
				MarchCtx rc = ctx;
				for (int v = 0; v < N_VIEWS; ++v)
					rc.out[v] = one ? one + v * per_view : ctx.out[v];
				parallel_for(N_VIEWS * g_pix, march_row, &rc);
				if (one)
					for (int v = 0; v < N_VIEWS; ++v)
						for (size_t e = 0; e < per_view; ++e)
							ctx.out[v][e] += one[v * per_view + e] / g_render_rays;
			}
			free(one);
			g_ray_seed = 0;
			volume_free(&vol);
			printf("VIEWS frame %d, error per view (fire / albedo / light / Render All; * left out of the fit):", fr->frame);
			for (int v = 0; v < N_VIEWS; ++v) {
				double e[4];
				for (int w = 0; w < 4; ++w) {
					e[w] = view_error(fr->views[v], ctx.out[v], which[w]);
					if (isfinite(e[w]))
						sum[g_is_test[v]][w] += e[w], nsum[g_is_test[v]][w]++;
				}
				printf(" | v%d%s", v, g_is_test[v] ? "*" : "");
				for (int w = 0; w < 4; ++w)
					printf(isfinite(e[w]) ? "%s%.0f" : "%s-", w ? "/" : " ", 100 * e[w]);
				printf("%%");
			}
			printf("\n");
			const int shape[5] = { 2, N_VIEWS, g_pix, g_pix, N_CH };
			snprintf(path, sizeof path, "%s/views_f%03d.npy", out_dir, fr->frame);
			if (!write_npy_f32(path, both, 5, shape))
				fprintf(stderr, "%s: not written\n", path);
			free(both);
		}
		for (int t = 0; t < 2; ++t)
			if (nsum[t][3])
				printf("VIEWS mean over the drawn frames, %s: fire %.1f%%, albedo %.1f%%, light %.1f%%, Render All %.1f%%\n",
					   t ? "views left out" : "views fitted", 100 * sum[t][0] / fmax(nsum[t][0], 1), 100 * sum[t][1] / fmax(nsum[t][1], 1),
					   100 * sum[t][2] / fmax(nsum[t][2], 1), 100 * sum[t][3] / fmax(nsum[t][3], 1));
		(void)what;
	}
	/* --reference: another fit's tables, on these equations */
	const char* ref = reference;
	if (ref) {
		double ra = 0, rf = 0, rl = 0, da = 0, df = 0;
		int    nr = 0;
		for (int i = 0; i < na; ++i) {
			Frame* f = act[i];
			double A[N_ALB], fx[N_FIRE * 3], mx[N_MIX], tn[3];
			snprintf(path, sizeof path, "%s/tables_f%03d.npz", ref, f->frame);
			if (read_npz_array(path, "A", A, N_ALB) != N_ALB)
				continue;
			snprintf(path, sizeof path, "%s/tables3_f%03d.npz", ref, f->frame);
			if (read_npz_array(path, "fire_x", fx, N_FIRE * 3) != N_FIRE * 3 || read_npz_array(path, "light_mix", mx, N_MIX) != N_MIX ||
				read_npz_array(path, "light_tints", tn, 3) != 3)
				continue;
			++nr;
			ra += fit_error(f->Ha, f->ga, f->yya, A, N_ALB);
			double num = 0, den = 0, xf[N_FIRE], amax = 0, adiff = 0, fmaxv = 0, fdiff = 0;
			for (int ch = 0; ch < 3; ++ch) {
				for (int j = 0; j < N_FIRE; ++j)
					xf[j] = fx[j * 3 + ch];
				const double e = fit_error(f->Hf, f->gf[ch], f->yyf[ch], xf, N_FIRE);
				num += e * e * f->yyf[ch], den += f->yyf[ch];
			}
			rf += sqrt(num / fmax(den, 1e-30));
			double ln = 0, ld = 0;
			for (int ch = 0; ch < 3; ++ch) {
				double am = 0, bm = 0;
				for (int p = 0; p < N_MIX; ++p) {
					bm += mx[p] * f->ht[ch][p];
					for (int q = 0; q < N_MIX; ++q)
						am += mx[p] * f->Gt[ch][p * N_MIX + q] * mx[q];
				}
				ln += tn[ch] * tn[ch] * am - 2 * tn[ch] * bm + f->yt[ch];
				ld += f->yt[ch];
			}
			rl += sqrt(fmax(ln, 0.0) / fmax(ld, 1e-30));
			for (int j = 0; j < N_ALB; ++j)
				amax = fmax(amax, fabs(A[j])), adiff += fabs(A[j] - f->alb[j]);
			for (int j = 0; j < N_FIRE * 3; ++j)
				fmaxv = fmax(fmaxv, fabs(fx[j])), fdiff += fabs(fx[j] - f->fire[j]);
			double asum = 0, fsum = 0;
			for (int j = 0; j < N_ALB; ++j)
				asum += fabs(A[j]);
			for (int j = 0; j < N_FIRE * 3; ++j)
				fsum += fabs(fx[j]);
			da += adiff / fmax(asum, 1e-30), df += fdiff / fmax(fsum, 1e-30);
		}
		if (nr)
			printf("REFERENCE %s on these equations (%d frames): albedo %.1f%%, fire with glow %.1f%%, light %.1f%%; "
				   "table difference (sum |this - reference| / sum |reference|): albedo %.1f%%, fire %.1f%%\n",
				   ref, nr, 100 * ra / nr, 100 * rf / nr, 100 * rl / nr, 100 * da / nr, 100 * df / nr);
	}
	printf("FIT done (%.0f s)\n", now_s() - t_start);
	return 0;
}
