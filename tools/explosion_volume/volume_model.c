/*
 * The explosion's fitted model, shared by volume_fit and volume_bake (volume_model.h).
 */
#include "volume_model.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "volume_common.h"

/* Each shadow strength is twice the previous one: shadow_sum reads them as one exp and its squares. */
const double SHADOW[NS] = { 0.0625, 0.125, 0.25, 0.5, 1.0, 2.0 };

/* The fitted mix of shadows at optical depth tm for extinction factor alpha: sum over j of per_shadow[j] times
 * exp(-SHADOW[j] alpha tm), with one exp, squared for each next strength. */
static inline double shadow_sum(const double per_shadow[NS], double alpha, double tm) {
	double e = exp(-SHADOW[0] * alpha * tm), sh = 0;
	for (int j = 0; j < NS; ++j, e *= e)
		sh += per_shadow[j] * e;
	return sh;
}
const double HG_G[NG]   = { -0.3, 0.0, 0.3, 0.6 };

int vm_read_axes(const char* dir, VolumeAxes* ax) {
	char   path[1024];
	size_t size = 0;
	snprintf(path, sizeof path, "%s/axes.json", dir);
	char* aj = read_file(path, &size);
	if (!aj)
		return 0;
	ax->temp_offset   = json_number_at(aj, "temperature_offset", 0);
	ax->temp_top      = json_number_at(aj, "temperature_top", 0);
	ax->flame_top     = json_number_at(aj, "flames_top", 0);
	ax->density_top   = json_number_at(aj, "density_top", 0);
	ax->density_asset = strstr(aj, "\"asset\"") != NULL;
	ax->glow_albedo   = json_number_at(aj, "glow_albedo", 0) > 0.5;
	for (int gi = 0; gi < NGLOW; ++gi)
		ax->glow_m[gi] = json_number_at(aj, "glow_m", gi);
	free(aj);
	return 1;
}

int vm_read_tables(const char* dir, int f, VolumeTables* t, VolumeAxes* ax) {
	char path[1024];
	snprintf(path, sizeof path, "%s/tables_f%03d.npz", dir, f);
	int ok = read_npz_array(path, "A", t->alb, N_ALB) == N_ALB && read_npz_array(path, "k", &t->k, 1) == 1;
	snprintf(path, sizeof path, "%s/tables3_f%03d.npz", dir, f);
	return ok && read_npz_array(path, "fire_x", t->fire, N_FIRE * 3) == N_FIRE * 3 &&
		   read_npz_array(path, "light_mix", t->mix, N_MIX) == N_MIX && read_npz_array(path, "light_tints", t->tints, 3) == 3 &&
		   read_npz_array(path, "light_alphas", ax->alphas, 3) == 3;
}

double vm_hg(double g, double c) {
	return (1 - g * g) / (4 * M_PI * pow(1 + g * g - 2 * g * c, 1.5));
}

double vm_temp_coord(const VolumeAxes* ax, double t) {
	const double c = log2(1.0 + fmax(t, 0.0) / ax->temp_offset) / log2(1.0 + ax->temp_top / ax->temp_offset);
	return fmin(fmax(c, 0.0), 1.0) * (NT - 1);
}

double vm_flame_coord(const VolumeAxes* ax, double f) {
	return fmin(fmax(f / ax->flame_top, 0.0), 1.0) * (NF - 1);
}

double vm_dens_coord(double d) {
	return fmin(fmax(d, 0.0), 1.0) * (ND - 1);
}

void vm_bilinear_cells(double u, double v, int nu, int nv, int cell[4], double w[4]) {
	int iu = (int)floor(u), iv = (int)floor(v);
	iu = iu > nu - 2 ? nu - 2 : iu;
	iv = iv > nv - 2 ? nv - 2 : iv;
	const double fu = u - iu, fv = v - iv;
	cell[0] = iu * nv + iv, w[0] = (1 - fu) * (1 - fv);
	cell[1] = (iu + 1) * nv + iv, w[1] = fu * (1 - fv);
	cell[2] = iu * nv + iv + 1, w[2] = (1 - fu) * fv;
	cell[3] = (iu + 1) * nv + iv + 1, w[3] = fu * fv;
}

void vm_grids_glow(VolumeGrids* g, const VolumeAxes* ax) {
	for (int gi = 0; gi < NGLOW; ++gi)
		g->glow[gi] = gaussian_cube(g->f, g->n, ax->glow_m[gi] / g->voxel);
}

void vm_grids_free(VolumeGrids* g) {
	free(g->d), free(g->t), free(g->f);
	g->d = g->t = g->f = NULL;
	for (int gi = 0; gi < NGLOW; ++gi)
		free(g->glow[gi]), g->glow[gi] = NULL;
}

void vm_tau_lattice(const VolumeGrids* g, double k, int sx, int sy, int sz, float* out) {
	const int    n   = g->n;
	const size_t nn  = (size_t)n * n;
	const double len = 0.5 * sqrt((double)(sx * sx + sy * sy + sz * sz)) * g->voxel * k;
	for (int a = 0; a < n; ++a) {
		const int x = sx > 0 ? n - 1 - a : a;
		for (int b = 0; b < n; ++b) {
			const int y = sy > 0 ? n - 1 - b : b;
			for (int c = 0; c < n; ++c) {
				const int    z  = sz > 0 ? n - 1 - c : c;
				const size_t i  = (size_t)x * nn + (size_t)y * n + z;
				double       v  = g->d[i] * len;
				const int    x2 = x + sx, y2 = y + sy, z2 = z + sz;
				if (x2 >= 0 && x2 < n && y2 >= 0 && y2 < n && z2 >= 0 && z2 < n) {
					const size_t j = (size_t)x2 * nn + (size_t)y2 * n + z2;
					v += g->d[j] * len + out[j];
				}
				out[i] = (float)v;
			}
		}
	}
}

void vm_per_shadow(const VolumeTables* t, double cosv, double out[NS]) {
	for (int j = 0; j < NS; ++j) {
		out[j] = 0;
		for (int q = 0; q < NG; ++q)
			out[j] += t->mix[q * NS + j] * vm_hg(HG_G[q], cosv);
	}
}

typedef struct PointTauCtx {
	const VolumeGrids* g;
	double             k, pos[3];
	float*             out;
	int                m;
} PointTauCtx;

static void point_tau_slab(void* vctx, int x, int thread) {
	(void)thread;
	const PointTauCtx* ctx = vctx;
	const VolumeGrids* g   = ctx->g;
	const int          m = ctx->m, n = g->n;
	const double       inv = 1.0 / g->voxel, step = g->voxel;
	for (int y = 0; y < m; ++y)
		for (int z = 0; z < m; ++z) {
			const int idx[3] = { x, y, z };
			double    p[3], dir[3], len = 0;
			for (int a = 0; a < 3; ++a) {
				p[a]   = g->origin[a] + (2 * idx[a] + 0.5) * g->voxel;
				dir[a] = ctx->pos[a] - p[a];
				len += dir[a] * dir[a];
			}
			len        = sqrt(len);
			double tau = 0;
			if (len > 1e-6) {
				const int ns = (int)(len / step);
				for (int s = 0; s < ns; ++s) {
					const double t = (s + 0.5) * step / len;
					Tri          tri;
					tri_at(&tri, n, (p[0] + t * dir[0] - g->origin[0]) * inv, (p[1] + t * dir[1] - g->origin[1]) * inv,
						   (p[2] + t * dir[2] - g->origin[2]) * inv);
					tau += tri_sample(&tri, g->d, n) * ctx->k * step;
				}
			}
			ctx->out[((size_t)x * m + y) * m + z] = (float)tau;
		}
}

void vm_point_tau(const VolumeGrids* g, double k, const double pos[3], float* out) {
	PointTauCtx ctx = { g, k, { pos[0], pos[1], pos[2] }, out, g->n / 2 };
	parallel_for(ctx.m, point_tau_slab, &ctx);
}

typedef struct MarchCtx6 {
	const VolumeGrids*  g;
	const VolumeAxes*   ax;
	const VolumeTables* t;
	const SixwayView*   view;
	int                 mode;
	const SixwayLight*  lights;
	int                 nlights;
	const SixwayPoint*  points;
	int                 npoints;
	float*              out;
} MarchCtx6;

#define MAX_LIGHTS 8
#define MAX_POINTS 8

static void march_row6(void* vctx, int r, int thread) {
	(void)thread;
	const MarchCtx6*    ctx  = vctx;
	const VolumeGrids*  g    = ctx->g;
	const VolumeAxes*   ax   = ctx->ax;
	const VolumeTables* tb   = ctx->t;
	const SixwayView*   view = ctx->view;
	const int           n = g->n, pix = view->pix, ns = (int)ceil(2 * view->reach / view->step - 1e-9);
	const double        step = view->step, k = tb->k, inv_vox = 1.0 / g->voxel;
	const double        d[3] = { 0, 0, 1 }, right[3] = { 1, 0, 0 }, up[3] = { 0, 1, 0 };
	const double        vv   = -((r + 0.5) / pix - 0.5) * 2 * view->half_width;
	const double        dtop = ax->density_asset ? ax->density_top : g->dmax;
	/* the game's point light unit: the fitted light without shadow, averaged over the directions */
	double fitted[3], mix_sum = 0;
	for (int e = 0; e < N_MIX; ++e)
		mix_sum += tb->mix[e];
	for (int ch = 0; ch < 3; ++ch)
		fitted[ch] = mix_sum * tb->tints[ch] / (4 * M_PI);
	const int per_px = ctx->mode == 0 ? SIXWAY_MAP_CH : ctx->mode == 1 ? ctx->nlights * 3 : ctx->npoints * 6;
	for (int c = 0; c < pix; ++c) {
		double       e3[3] = { 0 }, a3 = 0, alpha = 0, l[MAX_LIGHTS][3] = { { 0 } }, lp[MAX_POINTS][6] = { { 0 } };
		double       m0 = 0, m1 = 0, m2 = 0;
		const double u = ((c + 0.5) / pix - 0.5) * 2 * view->half_width;
		for (int ray = 0; ray < view->rays; ++ray) {
			double base[3], off_start[3], off_width[3], start_jitter[3];
			for (int a = 0; a < 3; ++a) {
				off_width[a] = view->offsets ? fmin(fmax(1.0 - fabs(d[a]) * inv_vox * 10.0, 0.0), 1.0) : 0.0;
				base[a]      = u * right[a] + vv * up[a];
			}
			hash3(7919u * (uint32_t)ray + 12u + view->seed, (uint32_t)r, (uint32_t)c, off_start);
			hash3(7919u * (uint32_t)ray + 13u + view->seed, (uint32_t)c, (uint32_t)r, start_jitter);
			const double t_start = view->offsets ? start_jitter[0] : 0.0;
			double       od      = 0;
			for (int s = 0; s < ns; ++s) {
				const double t = view->reach - (s + t_start) * step;
				double       off[3], pos[3];
				for (int a = 0; a < 3; ++a) {
					const double q = off_start[a] + s * 0.6180339887;
					off[a]         = (q - floor(q) - 0.5) * off_width[a];
					pos[a]         = base[a] + t * d[a];
				}
				Tri tri;
				tri_at(&tri, n, (pos[0] - g->origin[0]) * inv_vox + off[0], (pos[1] - g->origin[1]) * inv_vox + off[1],
					   (pos[2] - g->origin[2]) * inv_vox + off[2]);
				if (!tri.valid)
					continue;
				const double dens = tri_sample(&tri, g->d, n);
				const double sig  = dens * k;
				od += sig * step;
				if (!(dens > 1e-4))
					continue;
				const double Tc = exp(-(od - 0.5 * sig * step)), wl = Tc * step, wd = sig * Tc * step;
				const double tu = vm_temp_coord(ax, tri_sample(&tri, g->t, n)), dv = vm_dens_coord(dens / dtop);
				int          cells[4];
				double       w[4];
				vm_bilinear_cells(tu, dv, NT, ND, cells, w);
				double alb = 0;
				for (int a = 0; a < 4; ++a)
					alb += w[a] * tb->alb[cells[a]];
				if (ctx->mode == 0) {
					a3 += wd * alb;
					const double fv = vm_flame_coord(ax, tri_sample(&tri, g->f, n));
					int          fc[4];
					double       fw[4];
					vm_bilinear_cells(tu, fv, NT, NF, fc, fw);
					for (int a = 0; a < 4; ++a)
						for (int ch = 0; ch < 3; ++ch)
							e3[ch] += wl * fw[a] * tb->fire[fc[a] * 3 + ch] + wd * fw[a] * tb->fire[(NT * NF + fc[a]) * 3 + ch];
					for (int gi = 0; gi < NGLOW; ++gi) {
						const double gl = wd * (ax->glow_albedo ? alb : 1.0) * tri_sample(&tri, g->glow[gi], n);
						for (int ch = 0; ch < 3; ++ch)
							e3[ch] += gl * tb->fire[(2 * NT * NF + gi) * 3 + ch];
					}
					/* the optical depth's moments along the view, while the ray isn't opaque, as the game's layer */
					if (od < 3.912) {
						m0 += sig * step;
						m1 += sig * step * t;
						m2 += sig * step * t * t;
					}
				}
				if (ctx->mode != 2)
					for (int di = 0; di < ctx->nlights; ++di) {
						const double tm = tri_sample(&tri, ctx->lights[di].tau, n);
						for (int ch = 0; ch < 3; ++ch)
							l[di][ch] += wd * alb * shadow_sum(ctx->lights[di].per_shadow, ax->alphas[ch], tm) * tb->tints[ch];
					}
				if (ctx->mode == 2)
					for (int pi = 0; pi < ctx->npoints; ++pi) {
						const SixwayPoint* p = &ctx->points[pi];
						double             to[3], r2 = 0;
						for (int a = 0; a < 3; ++a)
							to[a] = p->pos[a] - pos[a], r2 += to[a] * to[a];
						const double rr = sqrt(r2), e = p->intensity / fmax(r2, p->r_min * p->r_min);
						const double cosv = rr > 1e-9 ? -(to[2] / rr) : 0.0;
						double       ps[NS];
						vm_per_shadow(tb, cosv, ps);
						Tri       pt;
						const int m = n / 2;
						tri_at(&pt, m, (pos[0] - g->origin[0] - 0.5 * g->voxel) / (2 * g->voxel),
							   (pos[1] - g->origin[1] - 0.5 * g->voxel) / (2 * g->voxel),
							   (pos[2] - g->origin[2] - 0.5 * g->voxel) / (2 * g->voxel));
						const double tm = pt.valid ? tri_sample(&pt, p->tau, m) : 0.0;
						for (int ch = 0; ch < 3; ++ch) {
							lp[pi][ch] += wd * alb * shadow_sum(ps, ax->alphas[ch], tm) * tb->tints[ch] * e;
							lp[pi][3 + ch] += wd * alb * fitted[ch] * e;
						}
					}
			}
			alpha += 1.0 - exp(-od);
		}
		const double inv_rays = 1.0 / view->rays;
		float*       o        = ctx->out + ((size_t)r * pix + c) * per_px;
		if (ctx->mode == 0) {
			for (int ch = 0; ch < 3; ++ch)
				o[ch] = (float)(e3[ch] * inv_rays);
			for (int di = 0; di < 6; ++di)
				for (int ch = 0; ch < 3; ++ch)
					o[3 + di * 3 + ch] = (float)(l[di][ch] * inv_rays);
			o[21] = (float)(a3 * inv_rays);
			o[22] = (float)(alpha * inv_rays);
			o[23] = o[24] = 0.0f;
			/* a uniform slab with the optical depth's mean and spread: from mean - sqrt(3) sd to mean + sqrt(3) sd */
			if (m0 > 1e-4) {
				const double mean = m1 / m0, sd = sqrt(fmax(m2 / m0 - mean * mean, 0.0)) * 1.7320508;
				o[23] = (float)(mean + sd), o[24] = (float)(mean - sd);
			}
		} else if (ctx->mode == 1) {
			for (int di = 0; di < ctx->nlights; ++di)
				for (int ch = 0; ch < 3; ++ch)
					o[di * 3 + ch] = (float)(l[di][ch] * inv_rays);
		} else {
			for (int pi = 0; pi < ctx->npoints; ++pi)
				for (int e = 0; e < 6; ++e)
					o[pi * 6 + e] = (float)(lp[pi][e] * inv_rays);
		}
	}
}

void vm_sixway_march(const VolumeGrids* g, const VolumeAxes* ax, const VolumeTables* t, const SixwayView* view, int mode,
					 const SixwayLight* lights, int nlights, const SixwayPoint* points, int npoints, float* out) {
	if (nlights > MAX_LIGHTS || npoints > MAX_POINTS) {
		fprintf(stderr, "vm_sixway_march: at most %d lights and %d points\n", MAX_LIGHTS, MAX_POINTS);
		return;
	}
	MarchCtx6 ctx = { g, ax, t, view, mode, lights, nlights, points, npoints, out };
	parallel_for(view->pix, march_row6, &ctx);
}

typedef struct TauJob {
	const VolumeGrids* g;
	double             k;
	const int (*dirs)[3];
	float** out;
} TauJob;

static void tau_item(void* vctx, int item, int thread) {
	(void)thread;
	const TauJob* j = vctx;
	vm_tau_lattice(j->g, j->k, j->dirs[item][0], j->dirs[item][1], j->dirs[item][2], j->out[item]);
}

void vm_sixway_maps(const VolumeGrids* g, const VolumeAxes* ax, const VolumeTables* t, const SixwayView* view, float* out) {
	static const int axes[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
	const size_t     count      = (size_t)g->n * g->n * g->n;
	SixwayLight      lights[6];
	float*           taus[6];
	/* the six directions' optical depths, side by side */
	for (int b = 0; b < 6; ++b)
		taus[b] = malloc(count * sizeof(float));
	TauJob job = { g, t->k, axes, taus };
	parallel_for(6, tau_item, &job);
	for (int b = 0; b < 6; ++b) {
		lights[b].tau = taus[b];
		/* the angle between the light's travel and the direction toward the camera (+Z) */
		vm_per_shadow(t, -(double)axes[b][2], lights[b].per_shadow);
	}
	vm_sixway_march(g, ax, t, view, 0, lights, 6, NULL, 0, out);
	for (int b = 0; b < 6; ++b)
		free(taus[b]);
}
