/*
 * Six-way explosion flipbooks. A six-way flipbook stores, for each frame of an explosion seen from one side, how its
 * smoke responds to light from six directions, its fire, its opacity and where the smoke starts and ends along the
 * view, so the game can light a camera-facing sprite with the scene's sun, point lights and ambient light. This file
 * holds:
 *   volume_bake sixway: the flipbook, from EmberGen's VDBs and volume_fit's tables (below);
 *   volume_bake sixway-check: a baked frame's pages decoded, against its maps;
 *   volume_bake vdb-check: the VDB reader against Blender's export of the same grids;
 *   volume_bake sixway-codec: the prototype that chose how the maps are compressed (here).
 *
 * volume_bake sixway-codec: how a frame's maps survive compression, for three layouts of the textures.
 *
 * volume_bake sixway-codec MAPS_NPY VIEW_WIDTH OUT_NPY [LAYOUT]
 *   MAPS_NPY: a frame's maps from volume_fit --sixway (sixway_fFFF.npy, H x W x 33); VIEW_WIDTH: the view's width in
 *   metres (285 for explosion001). Builds the sprite's five textures from them, cropped to the smoke, compresses them
 *   in the given LAYOUT (A by default), decodes them back, and writes OUT_NPY: H x W x 15 float32, the decoded maps
 *   (0-5 the grey responses +X, -X, +Y, -Y, +Z, -Z; 6-8 the fire; 9 the opacity; 10-11 where the smoke starts and
 *   ends, z toward the viewer in metres; 12-14 the pixel's colour), zero outside the crop. Prints the crop.
 *
 * The textures, per frame:
 *   1, 2: BC6H, the grey responses (their luminance), three directions each;
 *   3: BC6H, the fire;
 *   4 and 5, by LAYOUT:
 *     A: BC7 with the opacity, and where the smoke starts and ends (z over half the view's width, from -1 to 1, as 0
 *        to 1); BC5 with the pixel's colour: red and blue over its luminance, from 0 to 2 as 0 to 1. Green follows
 *        from the luminance being 1: g = (1 - 0.2126 r - 0.0722 b) / 0.7152.
 *     B: as A, with start and end carried into the pixels without smoke from their neighbours with smoke, so the
 *        blocks along the smoke's edge don't hold a jump;
 *     C: as B, but the opacity goes with the colour: BC7 with the colour's red and blue and the opacity, and BC5 with
 *        start and end;
 *     D: as C, with the responses grouped by side: +X, +Y, +Z in one BC6H, -X, -Y, -Z in the other (A to C: +X, -X,
 *        +Y and -Y, +Z, -Z).
 * The pixel's colour is the six coloured responses added up, over their luminance (white where there's no light).
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bc5_codec.h"
#include "bc6h_codec.h"
#include "bc7_codec.h"
#include "ktx2_writer.h"
#include <zstd.h>
#include <SDL3/SDL.h>

#include "vdb_read.h"
#include "volume_common.h"
#include "volume_look.h"
#include "volume_model.h"
#include "volume_sixway_light.h"

#define BCDEC_IMPLEMENTATION
#include "../../aeron/third_party/bcdec/bcdec.h"

#define IN_CH 33
#define OUT_CH 15

static const float LUM[3] = { 0.2126f, 0.7152f, 0.0722f };

/* A float32 .npy of 3 dimensions. */
static float* load_npy3(const char* path, int shape[3]) {
	size_t size = 0;
	char*  data = read_file(path, &size);
	if (!data || size < 12 || memcmp(data, "\x93NUMPY", 6)) {
		free(data);
		return NULL;
	}
	const size_t hlen   = data[6] == 1 ? (size_t)(uint8_t)data[8] | (size_t)(uint8_t)data[9] << 8
										: (size_t)(uint8_t)data[8] | (size_t)(uint8_t)data[9] << 8 | (size_t)(uint8_t)data[10] << 16;
	const size_t offset = data[6] == 1 ? 10 + hlen : 12 + hlen;
	char         header[1024];
	snprintf(header, sizeof header, "%.*s", (int)(hlen < sizeof header - 1 ? hlen : sizeof header - 1), data + offset - hlen);
	const char* sh = strstr(header, "'shape': (");
	if (!strstr(header, "'<f4'") || strstr(header, "'fortran_order': True") || !sh ||
		sscanf(sh, "'shape': (%d, %d, %d)", &shape[0], &shape[1], &shape[2]) != 3 ||
		size < offset + (size_t)shape[0] * shape[1] * shape[2] * sizeof(float)) {
		free(data);
		return NULL;
	}
	const size_t count = (size_t)shape[0] * shape[1] * shape[2];
	float*       out   = malloc(count * sizeof(float));
	memcpy(out, data + offset, count * sizeof(float));
	free(data);
	return out;
}

static uint8_t to_u8(float v) {
	return (uint8_t)lrintf(fminf(fmaxf(v, 0.0f), 1.0f) * 255.0f);
}

int sixway_codec_main(int argc, char** argv) {
	if (argc != 5 && argc != 6) {
		fprintf(stderr, "usage: volume_bake sixway-codec MAPS_NPY VIEW_WIDTH OUT_NPY [A|B|C]\n");
		return 2;
	}
	const char layout = argc == 6 ? argv[5][0] : 'A';
	/* each direction's texture and channel */
	int tex_of[6], ch_of[6];
	for (int d = 0; d < 6; ++d) {
		tex_of[d] = layout == 'D' ? d % 2 : d / 3;
		ch_of[d]  = layout == 'D' ? d / 2 : d % 3;
	}
	int    shape[3];
	float* in = load_npy3(argv[2], shape);
	if (!in || shape[2] != IN_CH || shape[0] != shape[1]) {
		fprintf(stderr, "%s: not a frame's maps from volume_fit --sixway\n", argv[2]);
		return 1;
	}
	const int    H = shape[0];
	const double half_view = atof(argv[3]) / 2;
	if (!(half_view > 0)) {
		fprintf(stderr, "VIEW_WIDTH: the view's width in metres\n");
		return 2;
	}
	/* the crop: every pixel with smoke or fire, in whole 4 x 4 blocks */
	float fire_max = 0;
	for (size_t p = 0; p < (size_t)H * H; ++p) {
		const float* m = in + p * IN_CH;
		fire_max       = fmaxf(fire_max, m[0] * LUM[0] + m[1] * LUM[1] + m[2] * LUM[2]);
	}
	int x0 = H, y0 = H, x1 = -1, y1 = -1;
	for (int y = 0; y < H; ++y)
		for (int x = 0; x < H; ++x) {
			const float* m    = in + ((size_t)y * H + x) * IN_CH;
			const float  fire = m[0] * LUM[0] + m[1] * LUM[1] + m[2] * LUM[2];
			if (m[22] > 1.0f / 1024.0f || fire > 1e-5f * fire_max) {
				x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1;
				y0 = y < y0 ? y : y0, y1 = y > y1 ? y : y1;
			}
		}
	float* out = calloc((size_t)H * H * OUT_CH, sizeof(float));
	if (x1 < 0) {
		printf("CROP none: no smoke\n");
	} else {
		x0 &= ~3, y0 &= ~3;
		x1 = ((x1 + 4) & ~3) - 1, y1 = ((y1 + 4) & ~3) - 1;
		x1 = x1 < H ? x1 : H - 1, y1 = y1 < H ? y1 : H - 1;
		const int w = x1 - x0 + 1, h = y1 - y0 + 1;
		printf("CROP %d x %d at (%d, %d): %.1f%% of the square\n", w, h, x0, y0, 100.0 * w * h / ((double)H * H));
		float*   resp[2];
		float*   fire = malloc((size_t)w * h * 3 * sizeof(float));
		uint8_t* misc = malloc((size_t)w * h * 4);
		uint8_t* col  = malloc((size_t)w * h * 4);
		for (int t = 0; t < 2; ++t)
			resp[t] = malloc((size_t)w * h * 3 * sizeof(float));
		for (int y = 0; y < h; ++y)
			for (int x = 0; x < w; ++x) {
				const float* m = in + ((size_t)(y + y0) * H + x + x0) * IN_CH;
				const size_t p = (size_t)y * w + x;
				float        sum[3] = { 0, 0, 0 };
				for (int d = 0; d < 6; ++d) {
					const float* r = m + 3 + d * 3;
					resp[tex_of[d]][p * 3 + ch_of[d]] = r[0] * LUM[0] + r[1] * LUM[1] + r[2] * LUM[2];
					for (int c = 0; c < 3; ++c)
						sum[c] += r[c];
				}
				for (int c = 0; c < 3; ++c)
					fire[p * 3 + c] = m[c];
				const float l = sum[0] * LUM[0] + sum[1] * LUM[1] + sum[2] * LUM[2];
				col[p * 4 + 0] = to_u8(l > 0 ? sum[0] / l / 2 : 0.5f);
				col[p * 4 + 1] = to_u8(l > 0 ? sum[2] / l / 2 : 0.5f);
				col[p * 4 + 2] = 0, col[p * 4 + 3] = 255;
				misc[p * 4 + 0] = to_u8(m[22]);
				misc[p * 4 + 1] = to_u8((float)(m[23] / half_view * 0.5 + 0.5));
				misc[p * 4 + 2] = to_u8((float)(m[24] / half_view * 0.5 + 0.5));
				misc[p * 4 + 3] = 255;
			}
		if (layout != 'A') {
			/* start and end into the pixels without smoke: each pass gives an empty pixel the mean of its neighbours that
			 * have a value, until every pixel has one */
			uint8_t* has = malloc((size_t)w * h);
			uint8_t* next = malloc((size_t)w * h * 4);
			for (int y = 0; y < h; ++y)
				for (int x = 0; x < w; ++x)
					has[(size_t)y * w + x] = in[((size_t)(y + y0) * H + x + x0) * IN_CH + 22] > 0.01f;
			for (int pass = 0, left = 1; left && pass < 4 * (w + h); ++pass) {
				left = 0;
				memcpy(next, misc, (size_t)w * h * 4);
				uint8_t* got = calloc((size_t)w * h, 1);
				for (int y = 0; y < h; ++y)
					for (int x = 0; x < w; ++x) {
						const size_t p = (size_t)y * w + x;
						if (has[p])
							continue;
						int n = 0, s1 = 0, s2 = 0;
						for (int dy = -1; dy <= 1; ++dy)
							for (int dx = -1; dx <= 1; ++dx) {
								const int xx = x + dx, yy = y + dy;
								if (xx < 0 || yy < 0 || xx >= w || yy >= h || !has[(size_t)yy * w + xx])
									continue;
								const size_t q = (size_t)yy * w + xx;
								s1 += misc[q * 4 + 1], s2 += misc[q * 4 + 2], ++n;
							}
						if (n) {
							next[p * 4 + 1] = (uint8_t)((s1 + n / 2) / n), next[p * 4 + 2] = (uint8_t)((s2 + n / 2) / n);
							got[p] = 1;
						} else
							left = 1;
					}
				memcpy(misc, next, (size_t)w * h * 4);
				for (size_t p = 0; p < (size_t)w * h; ++p)
					has[p] |= got[p];
				free(got);
			}
			free(has);
			free(next);
		}
		if (layout == 'C' || layout == 'D') {
			/* BC7: the colour's red and blue, the opacity; BC5: start and end */
			for (size_t p = 0; p < (size_t)w * h; ++p) {
				const uint8_t r = col[p * 4 + 0], b = col[p * 4 + 1], o = misc[p * 4 + 0], s0 = misc[p * 4 + 1], e0 = misc[p * 4 + 2];
				misc[p * 4 + 0] = r, misc[p * 4 + 1] = b, misc[p * 4 + 2] = o, misc[p * 4 + 3] = 255;
				col[p * 4 + 0] = s0, col[p * 4 + 1] = e0;
			}
		}
		bc6h_codec_init();
		bc7_codec_init();
		const size_t bytes = bc7_codec_image_size(w, h);
		uint8_t*     blocks[5];
		for (int t = 0; t < 5; ++t)
			blocks[t] = malloc(bytes);
		int ok = bc6h_codec_encode_image(blocks[0], bytes, resp[0], w, h, BC6H_QUALITY_MED) == bytes &&
				 bc6h_codec_encode_image(blocks[1], bytes, resp[1], w, h, BC6H_QUALITY_MED) == bytes &&
				 bc6h_codec_encode_image(blocks[2], bytes, fire, w, h, BC6H_QUALITY_MED) == bytes &&
				 bc7_codec_encode_image(blocks[3], bytes, misc, w, h, BC7_QUALITY_MED) == bytes &&
				 bc5_codec_encode_image_from_rgba(blocks[4], bytes, col, w, h) == bytes;
		if (!ok) {
			fprintf(stderr, "the encoders failed\n");
			return 1;
		}
		/* the size of each texture, and with zstd at the KTX2 writer's level */
		{
			static const char* names[5] = { "responses 1", "responses 2", "fire", "colour and opacity", "start and end" };
			size_t              total = 0, total_z = 0;
			printf("SIZES");
			for (int t = 0; t < 5; ++t) {
				const size_t bound = ZSTD_compressBound(bytes);
				void*        z     = malloc(bound);
				const size_t zn    = ZSTD_compress(z, bound, blocks[t], bytes, KTX2_ZSTD_LEVEL_DEFAULT);
				free(z);
				total += bytes, total_z += zn;
				printf(" | %s %zu, zstd %zu", names[t], bytes, zn);
			}
			printf(" | all %zu, zstd %zu (%.2f)\n", total, total_z, (double)total_z / total);
		}
		/* decode, block by block */
		const int bw = w / 4, bh = h / 4;
		for (int by = 0; by < bh; ++by)
			for (int bx = 0; bx < bw; ++bx) {
				const size_t b = ((size_t)by * bw + bx) * 16;
				float        r0[48], r1[48], f[48];
				uint8_t      ms[64], cs[32];
				bcdec_bc6h_float(blocks[0] + b, r0, 4 * 3, 0);
				bcdec_bc6h_float(blocks[1] + b, r1, 4 * 3, 0);
				bcdec_bc6h_float(blocks[2] + b, f, 4 * 3, 0);
				bcdec_bc7(blocks[3] + b, ms, 4 * 4);
				bcdec_bc5(blocks[4] + b, cs, 4 * 2);
				for (int j = 0; j < 4; ++j)
					for (int i = 0; i < 4; ++i) {
						const int k = j * 4 + i;
						float*    o = out + ((size_t)(y0 + by * 4 + j) * H + x0 + bx * 4 + i) * OUT_CH;
						for (int dd = 0; dd < 6; ++dd)
							o[dd] = (tex_of[dd] ? r1 : r0)[k * 3 + ch_of[dd]];
						for (int c = 0; c < 3; ++c)
							o[6 + c] = f[k * 3 + c];
						/* the opacity, start, end, and the colour's red and blue, as stored by the layout */
						const int   c_layout = layout == 'C' || layout == 'D';
						const float opa = (c_layout ? ms[k * 4 + 2] : ms[k * 4 + 0]) / 255.0f;
						const float st  = (c_layout ? cs[k * 2 + 0] : ms[k * 4 + 1]) / 255.0f;
						const float en  = (c_layout ? cs[k * 2 + 1] : ms[k * 4 + 2]) / 255.0f;
						o[9]  = opa;
						o[10] = (float)((st - 0.5) * 2 * half_view);
						o[11] = (float)((en - 0.5) * 2 * half_view);
						const float r  = (c_layout ? ms[k * 4 + 0] : cs[k * 2 + 0]) / 255.0f * 2;
						const float bl = (c_layout ? ms[k * 4 + 1] : cs[k * 2 + 1]) / 255.0f * 2;
						o[12] = r, o[13] = (1.0f - LUM[0] * r - LUM[2] * bl) / LUM[1], o[14] = bl;
					}
			}
		for (int t = 0; t < 5; ++t)
			free(blocks[t]);
		free(resp[0]), free(resp[1]), free(fire), free(misc), free(col);
	}
	const int oshape[3] = { H, H, OUT_CH };
	const int ok        = write_npy_f32(argv[4], out, 3, oshape);
	free(in);
	free(out);
	return ok ? 0 : 1;
}

/* volume_bake vdb-check VDB GRIDS_DIR FRAME: the VDB reader against export_grids.py's grids of the same frame. */
int sixway_vdb_check_main(int argc, char** argv) {
	if (argc != 5) {
		fprintf(stderr, "usage: volume_bake vdb-check VDB GRIDS_DIR FRAME\n");
		return 2;
	}
	static const char* names[4] = { "density", "temperature", "flames", "velocity" };
	VdbDense           g[4];
	char               err[512];
	const int          lo[3] = { 0, 0, 0 }, size[3] = { 416, 416, 416 };
	const double       t0    = now_s();
	if (!vdb_read_dense(argv[2], names, 4, lo, size, g, err, sizeof err)) {
		fprintf(stderr, "%s\n", err);
		return 1;
	}
	printf("READ in %.2f s: voxel %g, index 0 at (%g, %g, %g), simulation time %g\n", now_s() - t0, g[0].voxel[0], g[0].translation[0],
		   g[0].translation[1], g[0].translation[2], g[0].simulation_time);
	int ok = 1;
	for (int k = 0; k < 3; ++k) {
		char path[1024];
		int  n = 0;
		snprintf(path, sizeof path, "%s/f%03d_%s.npy", argv[3], atoi(argv[4]), names[k]);
		float* ref = load_npy_cube(path, &n);
		if (!ref || n != 416) {
			fprintf(stderr, "%s: not a 416^3 grid\n", path);
			return 1;
		}
		double worst = 0, sum = 0;
		size_t differ = 0;
		for (size_t i = 0; i < (size_t)n * n * n; ++i) {
			const double d = fabs((double)g[k].values[i] - ref[i]);
			worst = d > worst ? d : worst, sum += fabs(ref[i]);
			differ += d > 0;
		}
		printf("%-12s %zu voxels differ, largest difference %g (grid's total %g)\n", names[k], differ, worst, sum);
		ok = ok && differ == 0;
		free(ref);
	}
	double vmax = 0;
	for (size_t i = 0; i < (size_t)416 * 416 * 416 * 3; ++i)
		vmax = fmax(vmax, fabs(g[3].values[i]));
	printf("velocity     largest component %g\n", vmax);
	for (int k = 0; k < 4; ++k)
		vdb_dense_free(&g[k]);
	return ok ? 0 : 1;
}

/* ---- volume_bake sixway: the six-way flipbook ----
 *
 * volume_bake sixway [options] EXPORT_DIR OUT_DIR NAME
 *   EXPORT_DIR: an EmberGen export made to the recipe in modding/explosions.md: cam_front (with an SDR layer of Render
 * All), cam_right and cam_left (<name>_<frame>.exr) and vdb (<name>_<frame>.vdb, with density and velocity), and
 * export.json (playback_fps, light_intensity if it isn't 100). Writes OUT_DIR/NAME_sixway.yaml and its pages,
 * OUT_DIR/NAME_<map>.ktx2. For an explosion effect, OUT_DIR is the mod's flight/effects/flipbooks.
 *   --look FILE: the look (the colour treatment, volume_bake look's JSON) to copy into the YAML file, instead of the
 * one fitted from cam_front's SDR layer (volume_look.c).
 *   --max-error E: store only the frames that the flows can't rebuild from their neighbours within E.
 *   --pixels N (512): the pictures' width; --width M: the width the pictures cover, in metres (by default, enough
 * for the smoke of every frame); --threads N (all cores); --frames FIRST-LAST: the frames stored (all);
 * --playback-fps N: the rate the frames play at, over export.json's; --dump FRAMES: also write these frames' maps
 * and flows as .npy into OUT_DIR, for checking.
 *
 * The cameras' framing and EmberGen's sharpening, measured on three frames (volume_sixway_light.c); every stored
 * frame's maps (the fire, opacity and albedo from the front camera, the six responses from the VDB and the
 * cameras' light) and the velocity seen from the front; the velocity's scale fitted on rebuilt frames, the flows,
 * and the pages (see part 3b). */

typedef struct SixFrame {
	int    number;
	double light[3]; /* the light the explosion casts (frame_light_full) */
	double time;   /* simulation seconds */
	float* test;   /* pix^2 x 2: the luminance under the test lights, and the alpha, for fitting the scale */
	float* vel;    /* pix^2 x 2: the velocity seen from above, in pixels per second of simulation (x right, y down) */
	float* flow;   /* pix^2 x 2: the motion to the next stored frame, in pixels */
	float* fire;   /* the fire over the frame's crop, RGB, or NULL without a crop */
	double fire_max; /* its brightest luminance */
} SixFrame;

static int cmp_int(const void* a, const void* b) {
	return *(const int*)a - *(const int*)b;
}

/* The frames of EXPORT_DIR/vdb: their numbers, sorted, and the files' prefix. */
static int list_vdb_frames(const char* dir, char* prefix, size_t prefix_size, int** numbers) {
	int    count = 0;
	char** names = SDL_GlobDirectory(dir, "*.vdb", 0, &count);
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
	qsort(*numbers, (size_t)n, sizeof(int), cmp_int);
	return n;
}

/* A separable Gaussian blur of a pix x pix image of `ch` channels, in place. */
typedef struct BlurRows {
	const float*  src;
	float*        dst;
	const double* kernel;
	int           pix, ch, radius, pass; /* pass 0 along x, 1 along y */
} BlurRows;

static void blur_row(void* ctx, int y, int thread) {
	(void)thread;
	const BlurRows* j = ctx;
	const int       pix = j->pix, ch = j->ch, radius = j->radius;
	for (int x = 0; x < pix; ++x)
		for (int c = 0; c < ch; ++c) {
			double acc = 0;
			for (int i = -radius; i <= radius; ++i) {
				const int xx = j->pass ? x : x + i, yy = j->pass ? y + i : y;
				if (xx >= 0 && yy >= 0 && xx < pix && yy < pix)
					acc += j->kernel[i + radius] * j->src[((size_t)yy * pix + xx) * ch + c];
			}
			j->dst[((size_t)y * pix + x) * ch + c] = (float)acc;
		}
}

static void blur_image(float* img, int pix, int ch, double sigma) {
	const int radius = (int)ceil(3 * sigma);
	double*   kernel = malloc(sizeof(double) * (size_t)(2 * radius + 1));
	double    sum    = 0;
	for (int i = -radius; i <= radius; ++i)
		sum += kernel[i + radius] = exp(-0.5 * i * i / (sigma * sigma));
	for (int i = 0; i <= 2 * radius; ++i)
		kernel[i] /= sum;
	float* tmp = malloc(sizeof(float) * (size_t)pix * pix * ch);
	for (int pass = 0; pass < 2; ++pass) {
		BlurRows j = { pass ? tmp : img, pass ? img : tmp, kernel, pix, ch, radius, pass };
		parallel_for(pix, blur_row, &j);
	}
	free(tmp);
	free(kernel);
}

/* The velocity seen from above, in pixels per second of simulation (x right, y down): per column, the velocity along
 * z weighted by what each voxel adds to the pixel (its opacity times the transmittance above it), then carried into
 * the pixels without smoke from their neighbours (a weighted blur over FILL_M metres). */
#define FILL_M 6.68
typedef struct ColumnJob {
	const VolumeGrids* g;
	const float*       vel;
	double             k;
	float*             col;
} ColumnJob;

/* One slab of columns: the velocity along z, weighted by what each voxel adds to the pixel. */
static void velocity_columns(void* ctx, int x, int thread) {
	(void)thread;
	const ColumnJob*   j = ctx;
	const VolumeGrids* g = j->g;
	const int          n = g->n;
	const float*       vel = j->vel;
	const double       k = j->k;
	float*             col = j->col;
	{
		for (int y = 0; y < n; ++y) {
			double through = 1, sx = 0, sy = 0, sw = 0;
			for (int z = n - 1; z >= 0; --z) {
				const size_t i = ((size_t)x * n + y) * n + z;
				const double a = 1.0 - exp(-k * g->d[i] * g->voxel), w = through * a;
				through *= 1.0 - a;
				sx += w * vel[i * 3 + 0], sy += w * vel[i * 3 + 1], sw += w;
			}
			float* c = col + ((size_t)x * n + y) * 3;
			c[0] = (float)sx, c[1] = (float)sy, c[2] = (float)sw;
		}
	}
}

static void project_velocity(const VolumeGrids* g, const float* vel, double k, int pix, double half, float* out) {
	const int n   = g->n;
	float*    col = calloc((size_t)n * n * 3, sizeof(float));
	ColumnJob cj  = { g, vel, k, col };
	parallel_for(n, velocity_columns, &cj);
	float* on = calloc((size_t)pix * pix * 3, sizeof(float));
	for (int r = 0; r < pix; ++r)
		for (int c = 0; c < pix; ++c) {
			const double gx = (((c + 0.5) / pix - 0.5) * 2 * half - g->origin[0]) / g->voxel;
			const double gy = (-((r + 0.5) / pix - 0.5) * 2 * half - g->origin[1]) / g->voxel;
			const int    x0 = (int)floor(gx), y0 = (int)floor(gy);
			const double fx = gx - x0, fy = gy - y0;
			float*       o  = on + ((size_t)r * pix + c) * 3;
			for (int j = 0; j < 4; ++j) {
				const int    x = x0 + (j & 1), y = y0 + (j >> 1);
				const double w = ((j & 1) ? fx : 1 - fx) * ((j >> 1) ? fy : 1 - fy);
				if (x < 0 || y < 0 || x >= n || y >= n)
					continue;
				for (int e = 0; e < 3; ++e)
					o[e] += (float)(w * col[((size_t)x * n + y) * 3 + e]);
			}
		}
	free(col);
	float* blur = malloc(sizeof(float) * (size_t)pix * pix * 3);
	memcpy(blur, on, sizeof(float) * (size_t)pix * pix * 3);
	const double px_per_m = pix / (2 * half);
	blur_image(blur, pix, 3, FILL_M * px_per_m);
	for (size_t p = 0; p < (size_t)pix * pix; ++p) {
		const float* a = on + p * 3;
		const float* b = blur + p * 3;
		const double keep = fmin(fmax(a[2] / 0.2, 0.0), 1.0);
		double       v[2] = { 0, 0 };
		if (b[2] > 1e-5)
			for (int e = 0; e < 2; ++e)
				v[e] = a[e] / fmax(a[2], 1e-6) * keep + b[e] / fmax(b[2], 1e-6) * (1 - keep);
		out[p * 2 + 0] = (float)(v[0] * px_per_m);
		out[p * 2 + 1] = (float)(-v[1] * px_per_m);
	}
	free(on);
	free(blur);
}

/* The test image for fitting the velocity's scale: the luminance of the fire and the smoke lit by a sun from the
 * right and behind and an ambient light, and the alpha (the colour aside). */
static void test_image(const float* maps, int pix, float* out) {
	static const double LW3[3] = { 0.2126, 0.7152, 0.0722 };
	/* the sun from (1, 0, -1): half +X, half -Z, in squares; the ambient light brighter on top */
	static const double sun[6] = { 0.5, 0, 0, 0, 0, 0.5 }, amb[6] = { 0.025, 0.025, 0.045, 0.005, 0.025, 0.025 };
	for (size_t p = 0; p < (size_t)pix * pix; ++p) {
		const float* m = maps + p * SIXWAY_MAP_CH;
		double       l = m[0] * LW3[0] + m[1] * LW3[1] + m[2] * LW3[2];
		for (int d = 0; d < 6; ++d) {
			const double grey = m[3 + d * 3] * LW3[0] + m[4 + d * 3] * LW3[1] + m[5 + d * 3] * LW3[2];
			l += grey * (sun[d] + amb[d]);
		}
		out[p * 2 + 0] = (float)l;
		out[p * 2 + 1] = m[22];
	}
}

/* img (pix^2 x 2) read at each pixel p + s * flow(p), bilinearly, 0 outside. */
static void warp2(const float* img, const float* flow, double s, int pix, float* out) {
	for (int y = 0; y < pix; ++y)
		for (int x = 0; x < pix; ++x) {
			const size_t p  = (size_t)y * pix + x;
			const double sx = x + s * flow[p * 2], sy = y + s * flow[p * 2 + 1];
			const int    x0 = (int)floor(sx), y0 = (int)floor(sy);
			const double fx = sx - x0, fy = sy - y0;
			double       acc[2] = { 0, 0 };
			for (int j = 0; j < 4; ++j) {
				const int    xx = x0 + (j & 1), yy = y0 + (j >> 1);
				const double w  = ((j & 1) ? fx : 1 - fx) * ((j >> 1) ? fy : 1 - fy);
				if (xx < 0 || yy < 0 || xx >= pix || yy >= pix)
					continue;
				acc[0] += w * img[((size_t)yy * pix + xx) * 2], acc[1] += w * img[((size_t)yy * pix + xx) * 2 + 1];
			}
			out[p * 2] = (float)acc[0], out[p * 2 + 1] = (float)acc[1];
		}
}

/* How far frame b (between a and c) is from a and c moved toward it along their mean velocity times scale:
 * the mean of |tone(luminance)| and |alpha| differences where either has smoke. */
static double rebuild_error(const SixFrame* a, const SixFrame* b, const SixFrame* c, double scale, int pix, float* tmp) {
	const size_t np = (size_t)pix * pix;
	float*       flow = tmp, *wa = tmp + np * 2, *wc = tmp + np * 4;
	const double dt   = c->time - a->time, s = (b->time - a->time) / dt;
	for (size_t p = 0; p < np * 2; ++p)
		flow[p] = (float)(0.5 * (a->vel[p] + c->vel[p]) * dt * scale);
	warp2(a->test, flow, -s, pix, wa);
	warp2(c->test, flow, 1 - s, pix, wc);
	double sum = 0;
	size_t count = 0;
	for (size_t p = 0; p < np; ++p) {
		const double l  = wa[p * 2] * (1 - s) + wc[p * 2] * s, al = wa[p * 2 + 1] * (1 - s) + wc[p * 2 + 1] * s;
		const double lr = b->test[p * 2], ar = b->test[p * 2 + 1];
		if (al < 0.01 && ar < 0.01)
			continue;
		sum += fabs(l / (1 + l) - lr / (1 + lr)) + fabs(al - ar);
		++count;
	}
	return count ? sum / count : 0;
}

/* ---- Part 3b: the pages ----
 *
 * Each frame's maps are cropped to the smoke (and its fire), with an empty border of GUTTER pixels, in steps of ALIGN
 * pixels, so the crop and its mips (LEVELS of them) start and end on 4 x 4 blocks at every level. Each crop is encoded
 * with its own mips, so crops never bleed into each other's, and its blocks are then copied into pages. The pages'
 * size is the power of two, from the pictures' width to PAGE_MAX, that takes the least GPU memory (pick_page), so a
 * small flipbook doesn't fill most of a large page with nothing. The maps:
 *   0, 1: BC6H, the grey responses (their luminance), +X, -X, +Y and -Y, +Z, -Z;
 *   2: BC6H, the fire, in crops of its own: around the pixels whose fire is over FIRE_VISIBLE of the explosion's
 *      brightest, in pages of their own, and none in a frame without such fire;
 *   3: BC7, the pixel's colour (red and blue over its luminance, 0 to 2 stored as 0 to 1; green follows from the
 *      luminance being 1) and the opacity;
 *   4: BC5, where the smoke starts and ends (z toward the viewer over half the pictures' width, -1 to 1 stored as 0
 *      to 1), carried into the pixels without smoke from their neighbours.
 * Each frame's flow to the next stored frame covers both frames' crops, at a quarter of the size, in pages of a
 * quarter of the size: BC5, the motion over FLOW_RANGE of the picture's width, -1 to 1 stored as 0 to 1, no mips. */
#define LEVELS 4
#define ALIGN 32
#define GUTTER 8
#define PAGE_MAX 1024
/* The most pages in one texture array: Vulkan only promises 256 layers. */
#define PAGES_MAX 256
#define FLOW_DIV 4
#define FLOW_RANGE 0.25
#define MAPS 5
/* Fire under this share of the explosion's brightest fire isn't kept: it doesn't show. */
#define FIRE_VISIBLE 1e-4
/* The cells a frame step draws (NAME_cells.bin): squares of CELL pixels where either frame has something, as it moves
 * along the flow over the step, grown by GROW pixels (the crops' gutter: what the coarsest level's filtering reads). */
#define CELL 16
#define GROW 8

/* Picks the frames to store: the first, then each time the farthest frame (at most MAX_SPAN later) such that every
 * frame between is rebuilt from the two, moved along their mean velocity times `scale`, within `max_error`
 * (rebuild_error), and the motion stays within the flow's range; the last. Marks them in keep[] and returns how many.
 * With `print`, prints each kept frame and the largest error of its span. */
#define MAX_SPAN 12
static int pick_frames(const SixFrame* frames, int nf, double scale, double max_error, int pix, float* tmp, uint8_t* keep, int print) {
	memset(keep, 0, (size_t)nf);
	keep[0] = 1;
	int kept = 1, k = 0;
	while (k < nf - 1) {
		int    next = k + 1;
		double next_err = 0;
		for (int j = k + 2; j < nf && j - k <= MAX_SPAN; ++j) {
			/* the motion over the span, against the flow's range */
			const double dt = frames[j].time - frames[k].time;
			double       motion = 0;
			for (size_t p = 0; p < (size_t)pix * pix; ++p) {
				const double mx = 0.5 * (frames[k].vel[p * 2] + frames[j].vel[p * 2]) * dt * scale;
				const double my = 0.5 * (frames[k].vel[p * 2 + 1] + frames[j].vel[p * 2 + 1]) * dt * scale;
				motion = fmax(motion, fmax(fabs(mx), fabs(my)));
			}
			if (motion > 0.9 * FLOW_RANGE * pix)
				break;
			double worst = 0;
			for (int m = k + 1; m < j && worst <= max_error; ++m)
				worst = fmax(worst, rebuild_error(&frames[k], &frames[m], &frames[j], scale, pix, tmp));
			if (worst > max_error)
				break;
			next = j, next_err = worst;
		}
		if (print)
			printf("KEEP frame %d, then %d (%d skipped, largest error %.4f)\n", frames[k].number, frames[next].number, next - k - 1, next_err);
		keep[next] = 1, ++kept, k = next;
	}
	return kept;
}

typedef struct Crop {
	int      x, y, w, h;          /* in the picture's pixels */
	int      page, px, py;        /* where it is in the pages */
	uint8_t* blocks[MAPS][LEVELS]; /* each map's encoded levels */
	size_t   bytes[MAPS][LEVELS];
} Crop;

static void downsample(const float* src, int w, int h, int ch, float* dst) {
	for (int y = 0; y < h / 2; ++y)
		for (int x = 0; x < w / 2; ++x)
			for (int c = 0; c < ch; ++c) {
				const float* a = src + ((size_t)(2 * y) * w + 2 * x) * ch + c;
				dst[((size_t)y * (w / 2) + x) * ch + c] = 0.25f * (a[0] + a[ch] + a[(size_t)w * ch] + a[(size_t)w * ch + ch]);
			}
}

/* The frame's crop: the box of the pixels with smoke or fire, grown by GUTTER and to steps of ALIGN. */
static int crop_rect(const float* maps, int pix, Crop* c) {
	static const double LW3[3] = { 0.2126, 0.7152, 0.0722 };
	double              fire_max = 0;
	for (size_t p = 0; p < (size_t)pix * pix; ++p)
		fire_max = fmax(fire_max, maps[p * SIXWAY_MAP_CH] * LW3[0] + maps[p * SIXWAY_MAP_CH + 1] * LW3[1] + maps[p * SIXWAY_MAP_CH + 2] * LW3[2]);
	int x0 = pix, y0 = pix, x1 = -1, y1 = -1;
	for (int y = 0; y < pix; ++y)
		for (int x = 0; x < pix; ++x) {
			const float* m    = maps + ((size_t)y * pix + x) * SIXWAY_MAP_CH;
			const double fire = m[0] * LW3[0] + m[1] * LW3[1] + m[2] * LW3[2];
			if (m[22] > 1.0f / 1024.0f || (fire_max > 0 && fire > 1e-5 * fire_max))
				x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1, y0 = y < y0 ? y : y0, y1 = y > y1 ? y : y1;
		}
	if (x1 < 0) {
		c->x = c->y = c->w = c->h = 0;
		return 0;
	}
	x0 = (x0 - GUTTER) / ALIGN * ALIGN, y0 = (y0 - GUTTER) / ALIGN * ALIGN;
	x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
	x1 = (x1 + GUTTER + ALIGN) / ALIGN * ALIGN, y1 = (y1 + GUTTER + ALIGN) / ALIGN * ALIGN;
	x1 = x1 > pix ? pix : x1, y1 = y1 > pix ? pix : y1;
	c->x = x0, c->y = y0, c->w = x1 - x0, c->h = y1 - y0;
	return 1;
}

/* The crop's five maps, with LEVELS mips each, encoded. half: half the pictures' width, in metres. */
static void encode_crop(const float* maps, int pix, double half, Crop* c) {
	static const double LW3[3] = { 0.2126, 0.7152, 0.0722 };
	enum { SRC = 15 }; /* grey responses 6, the responses' sum 3, fire 3, alpha, start, end */
	int    w = c->w, h = c->h;
	float* src = malloc(sizeof(float) * (size_t)w * h * SRC);
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x) {
			const float* m = maps + ((size_t)(y + c->y) * pix + x + c->x) * SIXWAY_MAP_CH;
			float*       o = src + ((size_t)y * w + x) * SRC;
			o[6] = o[7] = o[8] = 0.0f;
			for (int d = 0; d < 6; ++d) {
				const float* r = m + 3 + d * 3;
				o[d] = (float)(r[0] * LW3[0] + r[1] * LW3[1] + r[2] * LW3[2]);
				for (int ch = 0; ch < 3; ++ch)
					o[6 + ch] += r[ch];
			}
			for (int ch = 0; ch < 3; ++ch)
				o[9 + ch] = m[ch];
			o[12] = m[22], o[13] = m[23], o[14] = m[24];
		}
	/* start and end into the pixels without smoke: each pass gives an empty pixel the mean of its neighbours that
	 * have a value, until every pixel has one */
	uint8_t* has  = malloc((size_t)w * h);
	uint8_t* next = malloc((size_t)w * h);
	int      left = 0;
	for (size_t p = 0; p < (size_t)w * h; ++p)
		left += !(has[p] = src[p * SRC + 12] > 0.01f);
	for (int pass = 0; left && pass < w + h; ++pass) {
		memcpy(next, has, (size_t)w * h);
		for (int y = 0; y < h; ++y)
			for (int x = 0; x < w; ++x) {
				const size_t p = (size_t)y * w + x;
				if (has[p])
					continue;
				double s0 = 0, s1 = 0;
				int    k  = 0;
				for (int dy = -1; dy <= 1; ++dy)
					for (int dx = -1; dx <= 1; ++dx) {
						const int xx = x + dx, yy = y + dy;
						if (xx < 0 || yy < 0 || xx >= w || yy >= h || !has[(size_t)yy * w + xx])
							continue;
						s0 += src[((size_t)yy * w + xx) * SRC + 13], s1 += src[((size_t)yy * w + xx) * SRC + 14], ++k;
					}
				if (k) {
					src[p * SRC + 13] = (float)(s0 / k), src[p * SRC + 14] = (float)(s1 / k);
					next[p]           = 1;
					--left;
				}
			}
		memcpy(has, next, (size_t)w * h);
	}
	free(has);
	free(next);
	for (int L = 0; L < LEVELS; ++L) {
		const size_t np = (size_t)w * h;
		float*       t0 = malloc(sizeof(float) * np * 3);
		float*       t1 = malloc(sizeof(float) * np * 3);
		float*       t2 = malloc(sizeof(float) * np * 3);
		uint8_t*     t3 = malloc(np * 4);
		uint8_t*     t4 = malloc(np * 4);
		for (size_t p = 0; p < np; ++p) {
			const float* o = src + p * SRC;
			for (int ch = 0; ch < 3; ++ch)
				t0[p * 3 + ch] = o[ch], t1[p * 3 + ch] = o[3 + ch], t2[p * 3 + ch] = o[9 + ch];
			const double l = o[6] * LW3[0] + o[7] * LW3[1] + o[8] * LW3[2];
			t3[p * 4 + 0]  = (uint8_t)lrint(fmin(fmax(l > 0 ? o[6] / l / 2 : 0.5, 0.0), 1.0) * 255);
			t3[p * 4 + 1]  = (uint8_t)lrint(fmin(fmax(l > 0 ? o[8] / l / 2 : 0.5, 0.0), 1.0) * 255);
			t3[p * 4 + 2]  = (uint8_t)lrint(fmin(fmax(o[12], 0.0f), 1.0f) * 255);
			t3[p * 4 + 3]  = 255;
			t4[p * 4 + 0]  = (uint8_t)lrint(fmin(fmax(o[13] / half * 0.5 + 0.5, 0.0), 1.0) * 255);
			t4[p * 4 + 1]  = (uint8_t)lrint(fmin(fmax(o[14] / half * 0.5 + 0.5, 0.0), 1.0) * 255);
			t4[p * 4 + 2] = 0, t4[p * 4 + 3] = 255;
		}
		const size_t bytes = bc7_codec_image_size(w, h);
		for (int m = 0; m < MAPS; ++m)
			c->blocks[m][L] = malloc(bytes), c->bytes[m][L] = bytes;
		bc6h_codec_encode_image(c->blocks[0][L], bytes, t0, w, h, BC6H_QUALITY_MED);
		bc6h_codec_encode_image(c->blocks[1][L], bytes, t1, w, h, BC6H_QUALITY_MED);
		/* the fire has its own crops (encode_fire_crop) */
		bc7_codec_encode_image(c->blocks[3][L], bytes, t3, w, h, BC7_QUALITY_MED);
		bc5_codec_encode_image_from_rgba(c->blocks[4][L], bytes, t4, w, h);
		free(t0), free(t1), free(t2), free(t3), free(t4);
		if (L + 1 < LEVELS) {
			float* half_src = malloc(sizeof(float) * (np / 4) * SRC);
			downsample(src, w, h, SRC, half_src);
			free(src);
			src = half_src, w /= 2, h /= 2;
		}
	}
	free(src);
}

/* The fire crop of a frame: the box of its fire over `threshold` (luminance), grown by GUTTER and to steps of ALIGN,
 * encoded with LEVELS mips from `fire` (RGB over the frame's crop `c`). 0 without such fire. */
static int encode_fire_crop(const float* fire, const Crop* c, int pix, double threshold, Crop* out) {
	static const double LW3[3] = { 0.2126, 0.7152, 0.0722 };
	int                 x0 = pix, y0 = pix, x1 = -1, y1 = -1;
	for (int y = 0; y < c->h; ++y)
		for (int x = 0; x < c->w; ++x) {
			const float* f = fire + ((size_t)y * c->w + x) * 3;
			if (f[0] * LW3[0] + f[1] * LW3[1] + f[2] * LW3[2] > threshold) {
				const int px = c->x + x, py = c->y + y;
				x0 = px < x0 ? px : x0, x1 = px > x1 ? px : x1, y0 = py < y0 ? py : y0, y1 = py > y1 ? py : y1;
			}
		}
	memset(out, 0, sizeof *out);
	if (x1 < 0)
		return 0;
	x0 = (x0 - GUTTER) / ALIGN * ALIGN, y0 = (y0 - GUTTER) / ALIGN * ALIGN;
	x0 = x0 < 0 ? 0 : x0, y0 = y0 < 0 ? 0 : y0;
	x1 = (x1 + GUTTER + ALIGN) / ALIGN * ALIGN, y1 = (y1 + GUTTER + ALIGN) / ALIGN * ALIGN;
	x1 = x1 > pix ? pix : x1, y1 = y1 > pix ? pix : y1;
	out->x = x0, out->y = y0, out->w = x1 - x0, out->h = y1 - y0;
	int    w = out->w, h = out->h;
	float* src = calloc((size_t)w * h * 3, sizeof(float));
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x) {
			const int cx = x0 + x - c->x, cy = y0 + y - c->y;
			if (cx >= 0 && cy >= 0 && cx < c->w && cy < c->h)
				memcpy(src + ((size_t)y * w + x) * 3, fire + ((size_t)cy * c->w + cx) * 3, sizeof(float) * 3);
		}
	for (int L = 0; L < LEVELS; ++L) {
		const size_t bytes = bc7_codec_image_size(w, h);
		out->blocks[0][L]  = malloc(bytes), out->bytes[0][L] = bytes;
		bc6h_codec_encode_image(out->blocks[0][L], bytes, src, w, h, BC6H_QUALITY_MED);
		if (L + 1 < LEVELS) {
			float* half_src = malloc(sizeof(float) * (size_t)(w / 2) * (h / 2) * 3);
			downsample(src, w, h, 3, half_src);
			free(src);
			src = half_src, w /= 2, h /= 2;
		}
	}
	free(src);
	return 1;
}

/* A frame's content: what has smoke (opacity over 1/1024) or fire over `threshold`, grown by GROW pixels. */
static uint8_t* frame_content(const SixFrame* f, const Crop* c, int pix, double threshold) {
	static const double LW3[3] = { 0.2126, 0.7152, 0.0722 };
	uint8_t*            has = calloc((size_t)pix * pix, 1);
	uint8_t*            out = calloc((size_t)pix * pix, 1);
	for (size_t p = 0; p < (size_t)pix * pix; ++p)
		has[p] = f->test[p * 2 + 1] > 1.0f / 1024.0f;
	if (f->fire)
		for (int y = 0; y < c->h; ++y)
			for (int x = 0; x < c->w; ++x) {
				const float* v = f->fire + ((size_t)y * c->w + x) * 3;
				if (v[0] * LW3[0] + v[1] * LW3[1] + v[2] * LW3[2] > threshold)
					has[(size_t)(c->y + y) * pix + c->x + x] = 1;
			}
	/* grown: along x, then along y */
	uint8_t* row = calloc((size_t)pix * pix, 1);
	for (int y = 0; y < pix; ++y)
		for (int x = 0; x < pix; ++x)
			if (has[(size_t)y * pix + x])
				for (int d = x - GROW < 0 ? 0 : x - GROW; d <= x + GROW && d < pix; ++d)
					row[(size_t)y * pix + d] = 1;
	for (int y = 0; y < pix; ++y)
		for (int x = 0; x < pix; ++x)
			if (row[(size_t)y * pix + x])
				for (int d = y - GROW < 0 ? 0 : y - GROW; d <= y + GROW && d < pix; ++d)
					out[(size_t)d * pix + x] = 1;
	free(has), free(row);
	return out;
}

/* A frame step's cells, merged into rectangles (x0, y0, x1, y1 in cells, the ends excluded) appended to `rects`: the
 * cells where frame a (content `ca`) moved forward along `flow` by s, or frame b (`cb`, NULL for none) moved back by
 * 1 - s, has something for some s of the step, as the shader reads them. Returns the rectangles added. */
static int step_cells(const uint8_t* ca, const uint8_t* cb, const float* flow, int pix, uint8_t** rects, int* count, int* cap) {
	const int n = pix / CELL;
	uint8_t*  cell = calloc((size_t)n * n, 1);
	for (int y = 0; y < pix; ++y)
		for (int x = 0; x < pix; ++x) {
			uint8_t*  k = &cell[(size_t)(y / CELL) * n + x / CELL];
			const int steps = flow && cb ? 8 : 0;
			const float mx = flow ? flow[((size_t)y * pix + x) * 2] : 0.0f, my = flow ? flow[((size_t)y * pix + x) * 2 + 1] : 0.0f;
			for (int j = 0; j <= steps && !*k; ++j) {
				const float s  = steps ? (float)j / steps : 0.0f;
				const int   ax = (int)lrintf(x - s * mx), ay = (int)lrintf(y - s * my);
				if (ax >= 0 && ay >= 0 && ax < pix && ay < pix && ca[(size_t)ay * pix + ax])
					*k = 1;
				if (cb && steps) {
					const int bx = (int)lrintf(x + (1 - s) * mx), by = (int)lrintf(y + (1 - s) * my);
					if (bx >= 0 && by >= 0 && bx < pix && by < pix && cb[(size_t)by * pix + bx])
						*k = 1;
				}
			}
		}
	/* runs along each row; a run the row above had too extends its rectangle */
	int added = 0, open_first = *count, open_end = *count;
	for (int y = 0; y < n; ++y) {
		const int row_first = *count;
		for (int x = 0; x < n;) {
			if (!cell[(size_t)y * n + x]) {
				++x;
				continue;
			}
			int e = x;
			while (e < n && cell[(size_t)y * n + e])
				++e;
			int extended = 0;
			for (int r = open_first; r < open_end && !extended; ++r) {
				uint8_t* q = *rects + (size_t)r * 4;
				if (q[0] == x && q[2] == e && q[3] == y)
					q[3] = (uint8_t)(y + 1), extended = 1;
			}
			if (!extended) {
				if (*count == *cap) {
					*cap   = *cap ? *cap * 2 : 1024;
					*rects = realloc(*rects, (size_t)*cap * 4);
				}
				uint8_t* q = *rects + (size_t)*count * 4;
				q[0] = (uint8_t)x, q[1] = (uint8_t)y, q[2] = (uint8_t)e, q[3] = (uint8_t)(y + 1);
				++*count, ++added;
			}
			x = e;
		}
		/* the rectangles that can still grow: those that reach this row */
		(void)row_first;
		int keep = *count;
		for (int r = open_first; r < *count; ++r)
			if ((*rects)[(size_t)r * 4 + 3] == y + 1) {
				keep = r;
				break;
			}
		open_first = keep, open_end = *count;
	}
	free(cell);
	return added;
}

/* Shelf packing of rectangles (multiples of ALIGN) into pages of `page` pixels; returns the page count. */
static int pack_rects(int count, const int* ws, const int* hs, int page, int* pg, int* px, int* py) {
	int* order = malloc(sizeof(int) * (size_t)(count > 0 ? count : 1));
	for (int i = 0; i < count; ++i)
		order[i] = i;
	/* tallest first */
	for (int i = 1; i < count; ++i)
		for (int j = i; j > 0 && hs[order[j]] > hs[order[j - 1]]; --j) {
			const int t = order[j];
			order[j] = order[j - 1], order[j - 1] = t;
		}
	int pages = 0, cx = 0, cy = 0, shelf = 0;
	for (int k = 0; k < count; ++k) {
		const int i = order[k];
		if (ws[i] == 0) {
			pg[i] = -1, px[i] = py[i] = 0;
			continue;
		}
		if (!pages)
			pages = 1;
		if (cx + ws[i] > page)
			cx = 0, cy += shelf, shelf = 0;
		if (cy + hs[i] > page)
			++pages, cx = cy = shelf = 0;
		pg[i] = pages - 1, px[i] = cx, py[i] = cy;
		cx += ws[i];
		shelf = hs[i] > shelf ? hs[i] : shelf;
	}
	free(order);
	return pages;
}

/* GPUs store textures in tiles, so a page takes more memory than its pixels: on an Apple M4 Pro, a 128-pixel page with
 * its 4 levels takes 1.5 times its size, as its small levels share a 16 KB block. The layout is up to the driver and
 * the tiles go up to 64 KB elsewhere, so the pages are sized for the worst: each level rounded up to TILE bytes, the
 * levels smaller than that together in one tile. On a 128-pixel test bake, pages sized for no padding would take twice
 * the memory on such a GPU; sized for TILE, they take a fifth more than the best size on a GPU without padding. */
#define TILE 65536.0

/* The memory one page of a map takes, with `levels` levels: a byte per pixel (BC5, BC6H and BC7), padded as above. */
static double page_bytes(int size, int levels) {
	double tiles = 0, tail = 0;
	for (int L = 0; L < levels; ++L) {
		const double bytes = (double)(size >> L) * (size >> L);
		if (bytes >= TILE)
			tiles += ceil(bytes / TILE);
		else
			tail += bytes;
	}
	return (tiles + ceil(tail / TILE)) * TILE;
}

/* The pages' size that takes the least GPU memory (page_bytes) for the crops, the fire crops and the flows (sizes in
 * ws/hs, fws/fhs and lws/lhs, quarter-size for the flows): PAGE_MAX and the powers of two below it down to pix (or pix,
 * if larger), with at most PAGES_MAX pages in each map; the larger size when two take the same. On a 128-pixel test
 * bake, 512-pixel pages took less memory than the best size in steps of ALIGN (896) with the tiles' padding up to
 * 16 KB, and 2% more with 64 KB. The pages have LEVELS levels, the flows one. Each map has at least one page. */
static int pick_page(int count, int pix, const int* ws, const int* hs, const int* fws, const int* fhs, const int* lws,
					 const int* lhs, int* pg, int* px, int* py) {
	const int top  = pix > PAGE_MAX ? pix : PAGE_MAX;
	int       best = top;
	double    least = -1;
	for (int size = top; size >= pix; size /= 2) {
		const int pages = pack_rects(count, ws, hs, size, pg, px, py);
		const int fire  = pack_rects(count, fws, fhs, size, pg, px, py);
		const int flow  = pack_rects(count, lws, lhs, size / FLOW_DIV, pg, px, py);
		if (size != top && (pages > PAGES_MAX || fire > PAGES_MAX || flow > PAGES_MAX))
			continue;
		const double bytes = (4.0 * (pages > 0 ? pages : 1) + (fire > 0 ? fire : 1)) * page_bytes(size, LEVELS) +
							 (flow > 0 ? flow : 1) * page_bytes(size / FLOW_DIV, 1);
		if (least < 0 || bytes < least)
			least = bytes, best = size;
	}
	return best;
}

/* volume_bake.c's frame_light: the fire's light leaving the volume, over EmberGen's 18 views, weighted by solid angle. */
int volume_frame_light(double t_offset, double t_top, double f_top, float* const g[3], float* const blurs[3], int n,
					   const float origin[3], double voxel, double k, const float* fire, double pixel_m, double out[3]);

/* The light the explosion casts on its surroundings at this frame, as volume_bake pack computes it: the rays step a
 * voxel, as the fit's march does, since the fire multiplies fields that are read separately and the tables were fitted
 * at this resolution; on grids averaged to 1 m, the late frames' thin flames came out up to 28% too dark against
 * EmberGen. The pixels are 1 m apart: the light is a sum over them, and finer pixels would only cost more. */
#define LIGHT_PIXEL_M 1.0
static int frame_light_full(const VolumeGrids* g, const VolumeAxes* ax, const VolumeTables* t, double out[3]) {
	float fire[N_FIRE * 3];
	for (int e = 0; e < N_FIRE * 3; ++e)
		fire[e] = (float)t->fire[e];
	const float origin[3] = { (float)g->origin[0], (float)g->origin[1], (float)g->origin[2] };
	float*      grids[3]  = { g->d, g->t, g->f };
	float*      blurs[3]  = { g->glow[0], g->glow[1], g->glow[2] };
	return volume_frame_light(ax->temp_offset, ax->temp_top, ax->flame_top, grids, blurs, g->n, origin, g->voxel, t->k, fire, LIGHT_PIXEL_M, out);
}

/* At most this many VDB files are read at once: each read holds the whole file (360 MB for aerial_explosion_1_002's
 * frames) and its grid. */
#define READ_THREADS 6

/* A frame's smoke box for the framing: the voxels over 0.5/255 of the frame's densest. */
typedef struct FramingFrame {
	int    ok, size[3], blo[3], bhi[3];
	double origin[3], voxel;
	char   err[512];
} FramingFrame;

typedef struct FramingJob {
	const char *  vdb_dir, *prefix;
	const int*    numbers;
	int           size[3]; /* the grid's size, or 0, 0, 0 for its metadata's */
	FramingFrame* out;
} FramingJob;

static void framing_frame(void* ctx, int i, int thread) {
	(void)thread;
	static const char* dens_name[1] = { "density" };
	static const int   lo[3]        = { 0, 0, 0 };
	const FramingJob*  j            = ctx;
	FramingFrame*      f            = &j->out[i];
	char               path[1200];
	snprintf(path, sizeof path, "%s/%s%d.vdb", j->vdb_dir, j->prefix, j->numbers[i]);
	VdbDense d;
	if (!vdb_read_dense(path, dens_name, 1, lo, j->size, &d, f->err, sizeof f->err))
		return;
	memcpy(f->size, d.size, sizeof f->size);
	memcpy(f->origin, d.translation, sizeof f->origin);
	f->voxel = d.voxel[0];
	const size_t count = (size_t)d.size[0] * d.size[1] * d.size[2];
	const int    ny = d.size[1], nz = d.size[2];
	float        dmax = 0;
	for (size_t e = 0; e < count; ++e)
		dmax = fmaxf(dmax, d.values[e]);
	for (int a = 0; a < 3; ++a)
		f->blo[a] = d.size[a], f->bhi[a] = -1;
	for (size_t e = 0; e < count && dmax > 0; ++e)
		if (d.values[e] >= dmax * (0.5f / 255.0f)) {
			const int c[3] = { (int)(e / ((size_t)ny * nz)), (int)(e / nz % ny), (int)(e % nz) };
			for (int a = 0; a < 3; ++a)
				f->blo[a] = c[a] < f->blo[a] ? c[a] : f->blo[a], f->bhi[a] = c[a] > f->bhi[a] ? c[a] : f->bhi[a];
		}
	vdb_dense_free(&d);
	f->ok = 1;
}

/* the frames after the first */
static void framing_rest(void* ctx, int i, int thread) {
	framing_frame(ctx, i + 1, thread);
}

/* How long each step of the bake took, for its DONE line. */
typedef struct StepTimes {
	int         count;
	const char* name[12];
	double      seconds[12], mark;
} StepTimes;

static void step_end(StepTimes* t, const char* name) {
	const double now = now_s();
	if (t->count < 12)
		t->name[t->count] = name, t->seconds[t->count++] = now - t->mark;
	t->mark = now;
}

/* A frame's VDB, read on its own thread while the frame before is computed. There are two, used in turn, and each
 * keeps its grids' memory for its next frame. */
typedef struct FrameRead {
	char        path[1200];
	const int*  size;
	VdbDense    gd[4];
	int         ok;
	char        err[512];
	SDL_Thread* thread;
} FrameRead;

static int frame_read_main(void* ctx) {
	static const char* names[2] = { "density", "velocity" };
	static const int   lo[3]    = { 0, 0, 0 };
	FrameRead*         r        = ctx;
	r->ok = vdb_read_dense_reuse(r->path, names, 2, lo, r->size, r->gd, r->err, sizeof r->err);
	return 0;
}

static void frame_read_start(FrameRead* r, const char* vdb_dir, const char* prefix, int number, const int* size) {
	snprintf(r->path, sizeof r->path, "%s/%s%d.vdb", vdb_dir, prefix, number);
	r->size   = size;
	r->thread = SDL_CreateThread(frame_read_main, "vdb", r);
}

int sixway_bake_main(int argc, char** argv) {
	int         pix = 512, first = -1, last = -1;
	double      width = 0, playback_fps = 0;
	int         threads = SDL_GetNumLogicalCPUCores();
	const char* dump = NULL;
	double      max_error = 0; /* --max-error: store fewer frames (pick_frames) */
	const char* look = NULL;
	const char* pos[3];
	int npos = 0;
	for (int i = 2; i < argc; ++i) {
		const char* a = argv[i];
		if (!strcmp(a, "--pixels") && i + 1 < argc)
			pix = atoi(argv[++i]);
		else if (!strcmp(a, "--playback-fps") && i + 1 < argc)
			playback_fps = atof(argv[++i]);
		else if (!strcmp(a, "--width") && i + 1 < argc)
			width = atof(argv[++i]);
		else if (!strcmp(a, "--threads") && i + 1 < argc)
			threads = atoi(argv[++i]);
		else if (!strcmp(a, "--frames") && i + 1 < argc) {
			if (sscanf(argv[++i], "%d-%d", &first, &last) != 2) {
				fprintf(stderr, "--frames: FIRST-LAST\n");
				return 2;
			}
		} else if (!strcmp(a, "--dump") && i + 1 < argc)
			dump = argv[++i];
		else if (!strcmp(a, "--max-error") && i + 1 < argc)
			max_error = atof(argv[++i]);
		else if (!strcmp(a, "--look") && i + 1 < argc)
			look = argv[++i];
		else if (a[0] == '-' && a[1]) {
			fprintf(stderr, "%s: unknown option\n", a);
			return 2;
		} else if (npos < 3)
			pos[npos++] = a;
		else {
			fprintf(stderr, "%s: give EXPORT_DIR OUT_DIR NAME and nothing more\n", a);
			return 2;
		}
	}
	if (npos != 3 || pix < ALIGN || pix % ALIGN) {
		fprintf(stderr, "usage: volume_bake sixway [--pixels N] [--width M] [--threads N] [--frames FIRST-LAST] "
						"[--playback-fps N] [--look FILE] [--dump all] [--max-error E] EXPORT_DIR OUT_DIR NAME\n");
		return 2;
	}
	const char *export_dir = pos[0], *out_dir = pos[1], *name = pos[2];
	g_threads = threads < 1 ? 1 : threads > MAX_THREADS ? MAX_THREADS : threads;
	char        vdb_dir[1024], prefix[256], path[1200], err[512];
	snprintf(vdb_dir, sizeof vdb_dir, "%s/vdb", export_dir);
	int* numbers = NULL;
	int  all     = list_vdb_frames(vdb_dir, prefix, sizeof prefix, &numbers);
	int  nf      = 0;
	for (int i = 0; i < all; ++i)
		if (first < 0 || (numbers[i] >= first && numbers[i] <= last))
			numbers[nf++] = numbers[i];
	if (nf < 2) {
		fprintf(stderr, "%s: fewer than 2 frames\n", vdb_dir);
		return 1;
	}
	/* the export's facts: the rate its frames play at, and the light's intensity (100 unless it says otherwise) */
	double intensity = 100;
	{
		size_t sz = 0;
		snprintf(path, sizeof path, "%s/export.json", export_dir);
		char* ej = read_file(path, &sz);
		if (ej) {
			if (!(playback_fps > 0))
				playback_fps = json_number_at(ej, "playback_fps", 0);
			const double li = json_number_at(ej, "light_intensity", 0);
			if (li > 0)
				intensity = li;
			free(ej);
		}
	}
	if (!(playback_fps > 0)) {
		fprintf(stderr, "%s/export.json: no playback_fps, the rate the export plays its frames at (or --playback-fps N)\n", export_dir);
		return 1;
	}
	const double t_start = now_s();
	StepTimes    steps   = { 0 };
	steps.mark           = t_start;
	/* the look: --look's file, or fitted from the front camera's Render All and its SDR layer (volume_look.c) */
	VolumeLook fitted;
	if (!look) {
		char lerr[1024];
		if (!volume_look_from_export(export_dir, &fitted, lerr, sizeof lerr)) {
			fprintf(stderr, "%s\nThe look is fitted from cam_front's Render All exported with SDR too (see modding/explosions.md), "
							"or read from --look FILE\n",
					lerr);
			return 1;
		}
		printf("LOOK fitted on %d frames, from the layer \"%s\": exposure %.4f; the mean gap to EmberGen's display is %.4f "
			   "with the look, %.4f without it (%.1f s)\n",
			   fitted.frames, fitted.sdr_layer, fitted.exposure, fitted.error_look, fitted.error_agx, now_s() - t_start);
		step_end(&steps, "look");
	}
	SDL_CreateDirectory(out_dir);
	/* 1. the framing: the smoke's boxes over every frame (voxels over 0.5/255 of the frame's densest); the pictures show x
	 * (their right) and z (their top) */
	const int          lo[3] = { 0, 0, 0 };
	int                size[3] = { 0, 0, 0 }, n = 0;
	double             half = 0, box = 0, origin[3] = { 0, 0, 0 }, voxel = 0;
	/* each frame's smoke box's largest side, in metres: the size of the light the explosion casts, as the volume's
	 * (AeronVolumeEffect_Light) */
	double*            smoke_side = calloc((size_t)nf, sizeof(double));
	FramingFrame*      boxes      = calloc((size_t)nf, sizeof(FramingFrame));
	FramingJob         fj         = { vdb_dir, prefix, numbers, { 0, 0, 0 }, boxes };
	/* the first frame alone: the grid's size comes from its metadata (original_texture_resolution) */
	framing_frame(&fj, 0, 0);
	if (boxes[0].ok) {
		const int* s = boxes[0].size;
		if (s[0] != s[1] || s[1] != s[2]) {
			fprintf(stderr, "%s/%s%d.vdb: the grid isn't a cube (%d x %d x %d)\n", vdb_dir, prefix, numbers[0], s[0], s[1], s[2]);
			return 1;
		}
		n = s[0];
		size[0] = size[1] = size[2] = n;
		memcpy(fj.size, size, sizeof size);
		parallel_for_threads(nf - 1, READ_THREADS, framing_rest, &fj);
	}
	for (int i = 0; i < nf; ++i) {
		const FramingFrame* f = &boxes[i];
		if (!f->ok) {
			fprintf(stderr, "%s\n", f->err);
			return 1;
		}
		memcpy(origin, f->origin, sizeof origin);
		voxel = f->voxel;
		const int *blo = f->blo, *bhi = f->bhi;
		if (bhi[0] < 0)
			continue;
		for (int a = 0; a < 3; ++a) {
			smoke_side[i] = fmax(smoke_side[i], (bhi[a] - blo[a] + 1) * voxel);
			box = fmax(box, (bhi[a] - blo[a] + 1) * voxel);
			if (a != 1)
				half = fmax(half, fmax(fabs(origin[a] + (blo[a] - 1) * voxel), fabs(origin[a] + (bhi[a] + 1) * voxel)));
		}
	}
	free(boxes);
	if (width > 0)
		half = width / 2;
	printf("FRAMING %d frames: the pictures cover %.1f m, the largest smoke box is %.1f m, %d x %d pixels (%.2f s)\n", nf, 2 * half,
		   box, pix, pix, now_s() - t_start);
	fflush(stdout);
	step_end(&steps, "framing");
	/* 1b. the cameras' framing and EmberGen's sharpening, measured on three frames */
	const SixLightExport ex = { export_dir, prefix, intensity };
	SixLightCalib        cal;
	{
		const int cf[3] = { numbers[nf * 3 / 10], numbers[nf / 2], numbers[nf * 7 / 10] };
		if (!six_light_calibrate(&ex, cf, 3, &cal))
			return 1;
	}
	step_end(&steps, "calibration");
	/* 2. every frame: the maps, the test image, the velocity seen from the front */
	SixFrame*          frames = calloc((size_t)nf, sizeof(SixFrame));
	Crop*              crops  = calloc((size_t)nf, sizeof(Crop));
	bc6h_codec_init();
	bc7_codec_init();
	SixLightState      state;
	memset(&state, 0, sizeof state);
	/* the weights of the first frame with enough smoke to solve them, for the nearly empty frames before it */
	{
		int primed = 0;
		for (int i = 0; i < nf && !primed; ++i) {
			VdbDense    d;
			const int   lo0[3] = { 0, 0, 0 };
			const char* dn[1]  = { "density" };
			snprintf(path, sizeof path, "%s/%s%d.vdb", vdb_dir, prefix, numbers[i]);
			if (!vdb_read_dense(path, dn, 1, lo0, size, &d, err, sizeof err)) {
				fprintf(stderr, "%s\n", err);
				return 1;
			}
			double         unused[3];
			SixLightReport r;
			const int      got = six_light_frame(&ex, &cal, &state, numbers[i], d.values, n, voxel, origin, pix, half, NULL, unused, &r);
			vdb_dense_free(&d);
			if (!got)
				return 1;
			primed = got == 1;
			if (primed)
				printf("WEIGHTS for the first frames from frame %d, the first with enough smoke\n", numbers[i]);
		}
		if (!primed) {
			fprintf(stderr, "no frame has enough smoke in all three cameras to solve the light\n");
			return 1;
		}
	}
	step_end(&steps, "first weights");
	int                edge_frames = 0;
	float*             maps     = malloc(sizeof(float) * (size_t)pix * pix * SIXWAY_MAP_CH);
	FrameRead          reads[2];
	memset(reads, 0, sizeof reads);
	/* the grids turned to the six-way's axes, for the velocity seen from the front */
	float* const view_d = malloc(sizeof(float) * (size_t)n * n * n), *const view_v = malloc(sizeof(float) * (size_t)n * n * n * 3);
	frame_read_start(&reads[0], vdb_dir, prefix, numbers[0], size);
	for (int i = 0; i < nf; ++i) {
		const double t0 = now_s();
		/* this frame's grids, read while the frame before was computed; then the next frame's */
		FrameRead* cur = &reads[i % 2];
		SDL_WaitThread(cur->thread, NULL);
		if (!cur->thread || !cur->ok) {
			fprintf(stderr, "%s\n", cur->thread ? cur->err : "the VDB's reading thread didn't start");
			return 1;
		}
		if (i + 1 < nf)
			frame_read_start(&reads[(i + 1) % 2], vdb_dir, prefix, numbers[i + 1], size);
		VdbDense* gd = cur->gd;
		snprintf(path, sizeof path, "%s", cur->path);
		SixFrame*      f = &frames[i];
		SixLightReport rep;
		if (!six_light_frame(&ex, &cal, &state, numbers[i], gd[0].values, n, voxel, origin, pix, half, maps, f->light, &rep))
			return 1;
		edge_frames += rep.edge;
		f->number   = numbers[i];
		f->time     = gd[0].simulation_time;
		f->test     = malloc(sizeof(float) * (size_t)pix * pix * 2);
		f->vel      = malloc(sizeof(float) * (size_t)pix * pix * 2);
		test_image(maps, pix, f->test);
		if (crop_rect(maps, pix, &crops[i])) {
			encode_crop(maps, pix, half, &crops[i]);
			/* the fire over the crop, for its own crop once the explosion's brightest fire is known */
			const Crop* c = &crops[i];
			f->fire       = malloc(sizeof(float) * (size_t)c->w * c->h * 3);
			for (int y = 0; y < c->h; ++y)
				for (int x = 0; x < c->w; ++x) {
					const float* m = maps + ((size_t)(c->y + y) * pix + c->x + x) * SIXWAY_MAP_CH;
					float*       o = f->fire + ((size_t)y * c->w + x) * 3;
					o[0] = m[0], o[1] = m[1], o[2] = m[2];
					f->fire_max = fmax(f->fire_max, 0.2126 * m[0] + 0.7152 * m[1] + 0.0722 * m[2]);
				}
		}
		/* the velocity seen from the front: the grids turned to the six-way's axes, which project_velocity reads */
		{
			six_light_to_view(gd[0].values, n, 1, view_d);
			six_light_to_view(gd[1].values, n, 3, view_v);
			VolumeGrids g = { n, { origin[0], origin[2], -(origin[1] + (n - 1) * voxel) }, voxel, 0, view_d, NULL, NULL, { NULL } };
			project_velocity(&g, view_v, rep.k, pix, half, f->vel);
		}
		if (f->time < 0) {
			fprintf(stderr, "%s: no simulation_time in the grids' metadata\n", path);
			return 1;
		}
		if (dump && strstr(dump, "all")) {
			const int shape[3] = { pix, pix, SIXWAY_MAP_CH };
			snprintf(path, sizeof path, "%s/maps_f%03d.npy", out_dir, f->number);
			write_npy_f32(path, maps, 3, shape);
		}
		char solved[3][64];
		for (int a = 0; a < 3; ++a)
			if (rep.error[a] < 0)
				snprintf(solved[a], sizeof solved[a], "not solved");
			else
				snprintf(solved[a], sizeof solved[a], "%.1f%% (colour %.3f)", rep.error[a] * 100, rep.colour_error[a]);
		printf("FRAME %d: time %.4f s, crop %d x %d, k %.3f, alpha against the VDB %.4f, light error side-lit %s, front-lit %s, "
			   "backlit %s%s (%.1f s)\n",
			   f->number, f->time, crops[i].w, crops[i].h, rep.k, rep.alpha_corr, solved[0], solved[1], solved[2],
			   rep.edge ? ", smoke at a picture's edge" : "", now_s() - t0);
		fflush(stdout);
	}
	free(maps), free(view_d), free(view_v);
	for (int r = 0; r < 2; ++r)
		for (int g = 0; g < 2; ++g)
			vdb_dense_free(&reads[r].gd[g]);
	six_light_state_free(&state);
	step_end(&steps, "frames");
	if (edge_frames)
		printf("WARNING: smoke touches a camera picture's edge in %d frames: it's cut there; widen the cameras\n", edge_frames);
	/* 3. the velocity's scale: frames rebuilt from their neighbours, in the first fifth, where it moves most */
	float*       tmp = malloc(sizeof(float) * (size_t)pix * pix * 6);
	double       best = 1, best_err = INFINITY;
	const int    fit_last = 1 + (nf - 2) / 5 > 2 ? 1 + (nf - 2) / 5 : 2;
	double       scales[16];
	int          ns = 0;
	for (double sc = 0.5; sc <= 128; sc *= 2)
		scales[ns++] = sc;
	for (int round = 0; round < 2; ++round) {
		for (int si = 0; si < ns; ++si) {
			double e = 0;
			int    count = 0;
			for (int i = 1; i < fit_last && i + 1 < nf; i += 2, ++count)
				e += rebuild_error(&frames[i - 1], &frames[i], &frames[i + 1], scales[si], pix, tmp);
			e /= count > 0 ? count : 1;
			printf("SCALE %g: %.5f\n", scales[si], e);
			if (e < best_err)
				best_err = e, best = scales[si];
		}
		ns = 0;
		for (double k = 0.7; k < 1.45; k += 0.1)
			scales[ns++] = best * k;
	}
	printf("SCALE %g (the VDB's velocity over a second of simulation)\n", best);
	step_end(&steps, "velocity scale");
	/* 3b. which frames to store: all, or with --max-error only those the others can't be rebuilt without (pick_frames).
	 * The playback rate comes from the simulation's spacing, before any frame is left out. */
	const double sim_spacing = nf > 1 ? (frames[nf - 1].time - frames[0].time) / (nf - 1) : 0;
	if (max_error > 0 && nf > 2) {
		static const double tries[] = { 0.01, 0.02, 0.03, 0.05, 0.08, 0.12 };
		uint8_t*            keep    = malloc((size_t)nf);
		for (size_t t = 0; t < sizeof tries / sizeof tries[0]; ++t)
			printf("FRAMES with --max-error %g: %d of %d\n", tries[t], pick_frames(frames, nf, best, tries[t], pix, tmp, keep, 0), nf);
		const int kept = pick_frames(frames, nf, best, max_error, pix, tmp, keep, 1);
		/* only the kept frames from here on */
		int k = 0;
		for (int i = 0; i < nf; ++i) {
			if (!keep[i]) {
				free(frames[i].test), free(frames[i].vel), free(frames[i].fire);
				for (int m = 0; m < MAPS; ++m)
					for (int L = 0; L < LEVELS; ++L)
						free(crops[i].blocks[m][L]);
				continue;
			}
			frames[k] = frames[i], crops[k] = crops[i], smoke_side[k] = smoke_side[i];
			++k;
		}
		nf = k;
		free(keep);
		printf("FRAMES %d kept with --max-error %g\n", kept, max_error);
		step_end(&steps, "frame choice");
	}
	/* 4. the flows: each frame to the next stored one, along their mean velocity */
	for (int i = 0; i + 1 < nf; ++i) {
		SixFrame*    f  = &frames[i];
		const double dt = frames[i + 1].time - f->time;
		f->flow         = malloc(sizeof(float) * (size_t)pix * pix * 2);
		for (size_t p = 0; p < (size_t)pix * pix * 2; ++p)
			f->flow[p] = (float)(0.5 * (f->vel[p] + frames[i + 1].vel[p]) * dt * best);
		if (dump) {
			const int shape[3] = { pix, pix, 2 };
			snprintf(path, sizeof path, "%s/flow_f%03d.npy", out_dir, f->number);
			write_npy_f32(path, f->flow, 3, shape);
			snprintf(path, sizeof path, "%s/vel_f%03d.npy", out_dir, f->number);
			write_npy_f32(path, f->vel, 3, shape);
		}
	}
	free(tmp);
	/* 4b. the fire's crops, around what shows of it */
	double fire_peak = 0;
	for (int i = 0; i < nf; ++i)
		fire_peak = fmax(fire_peak, frames[i].fire_max);
	const double fire_threshold = FIRE_VISIBLE * fire_peak;
	Crop*        fires          = calloc((size_t)nf, sizeof(Crop));
	int          fire_frames    = 0;
	for (int i = 0; i < nf; ++i)
		if (frames[i].fire)
			fire_frames += encode_fire_crop(frames[i].fire, &crops[i], pix, fire_threshold, &fires[i]);
	printf("FIRE in %d of %d frames (over %.3g, %g of the brightest)\n", fire_frames, nf, fire_threshold, FIRE_VISIBLE);
	/* 4c. each frame step's cells */
	uint8_t* cell_rects = NULL;
	int      cell_count = 0, cell_cap = 0;
	int*     cell_first = calloc((size_t)nf, sizeof(int));
	int*     cell_n     = calloc((size_t)nf, sizeof(int));
	{
		uint8_t* content = crops[0].w ? frame_content(&frames[0], &crops[0], pix, fire_threshold) : NULL;
		double   share   = 0;
		for (int i = 0; i < nf; ++i) {
			uint8_t* next = i + 1 < nf && crops[i + 1].w ? frame_content(&frames[i + 1], &crops[i + 1], pix, fire_threshold) : NULL;
			cell_first[i] = cell_count;
			if (content || next) {
				uint8_t* empty = content ? NULL : calloc((size_t)pix * pix, 1);
				cell_n[i] = step_cells(content ? content : empty, next, i + 1 < nf ? frames[i].flow : NULL, pix, &cell_rects, &cell_count,
									   &cell_cap);
				free(empty);
			}
			for (int r = cell_first[i]; r < cell_count; ++r) {
				const uint8_t* q = cell_rects + (size_t)r * 4;
				share += (double)(q[2] - q[0]) * (q[3] - q[1]) * CELL * CELL / ((double)pix * pix);
			}
			free(content);
			content = next;
		}
		free(content);
		printf("CELLS %d rectangles, on average %.1f%% of the picture per step\n", cell_count, 100 * share / nf);
	}
	/* 5. the flows' crops: each covers both frames' crops, at a quarter of the size */
	Crop*        flows = calloc((size_t)nf, sizeof(Crop));
	const double range = FLOW_RANGE * pix;
	for (int i = 0; i + 1 < nf; ++i) {
		const Crop *a = &crops[i], *b = &crops[i + 1];
		if (!a->w && !b->w)
			continue;
		int x0 = a->w ? a->x : b->x, y0 = a->w ? a->y : b->y;
		int x1 = a->w ? a->x + a->w : b->x + b->w, y1 = a->w ? a->y + a->h : b->y + b->h;
		if (a->w && b->w) {
			x0 = b->x < x0 ? b->x : x0, y0 = b->y < y0 ? b->y : y0;
			x1 = b->x + b->w > x1 ? b->x + b->w : x1, y1 = b->y + b->h > y1 ? b->y + b->h : y1;
		}
		Crop* c = &flows[i];
		c->x = x0 / FLOW_DIV, c->y = y0 / FLOW_DIV, c->w = (x1 - x0) / FLOW_DIV, c->h = (y1 - y0) / FLOW_DIV;
		uint8_t* rgba = malloc((size_t)c->w * c->h * 4);
		for (int y = 0; y < c->h; ++y)
			for (int x = 0; x < c->w; ++x) {
				double v[2] = { 0, 0 };
				for (int dy = 0; dy < FLOW_DIV; ++dy)
					for (int dx = 0; dx < FLOW_DIV; ++dx) {
						const size_t q = ((size_t)((c->y + y) * FLOW_DIV + dy) * pix + (c->x + x) * FLOW_DIV + dx) * 2;
						v[0] += frames[i].flow[q], v[1] += frames[i].flow[q + 1];
					}
				uint8_t* o = rgba + ((size_t)y * c->w + x) * 4;
				for (int e = 0; e < 2; ++e)
					o[e] = (uint8_t)lrint(fmin(fmax(v[e] / (FLOW_DIV * FLOW_DIV) / range * 0.5 + 0.5, 0.0), 1.0) * 255);
				o[2] = 0, o[3] = 255;
			}
		const size_t bytes = bc5_codec_image_size(c->w, c->h);
		c->blocks[0][0] = malloc(bytes), c->bytes[0][0] = bytes;
		bc5_codec_encode_image_from_rgba(c->blocks[0][0], bytes, rgba, c->w, c->h);
		free(rgba);
	}
	step_end(&steps, "flows and crops");
	/* 6. the pages, of the size that takes the least memory */
	int *ws = malloc(sizeof(int) * (size_t)nf * 6), *hs = ws + nf, *fws = ws + 2 * nf, *fhs = ws + 3 * nf;
	int *lws = ws + 4 * nf, *lhs = ws + 5 * nf;
	int *pg = malloc(sizeof(int) * (size_t)nf), *px = malloc(sizeof(int) * (size_t)nf), *py = malloc(sizeof(int) * (size_t)nf);
	for (int i = 0; i < nf; ++i)
		ws[i] = crops[i].w, hs[i] = crops[i].h, fws[i] = fires[i].w, fhs[i] = fires[i].h, lws[i] = flows[i].w,
		lhs[i] = flows[i].h;
	const int page  = pick_page(nf, pix, ws, hs, fws, fhs, lws, lhs, pg, px, py);
	const int pages = pack_rects(nf, ws, hs, page, pg, px, py);
	for (int i = 0; i < nf; ++i)
		crops[i].page = pg[i], crops[i].px = px[i], crops[i].py = py[i];
	const int flow_pages = pack_rects(nf, lws, lhs, page / FLOW_DIV, pg, px, py);
	for (int i = 0; i < nf; ++i)
		flows[i].page = pg[i], flows[i].px = px[i], flows[i].py = py[i];
	int fire_pages = pack_rects(nf, fws, fhs, page, pg, px, py);
	for (int i = 0; i < nf; ++i)
		fires[i].page = fires[i].w ? pg[i] : -1, fires[i].px = px[i], fires[i].py = py[i];
	/* a texture array has at least one page */
	const int fire_layers = fire_pages > 0 ? fire_pages : 1;
	free(ws), free(pg), free(px), free(py);
	/* an empty block of each map: no light, no fire, the colour white, no opacity, start and end at the centre; for the
	 * flows, no motion */
	uint8_t empty[MAPS + 1][16];
	{
		float   zero[48] = { 0 };
		uint8_t mid[64];
		for (int p = 0; p < 16; ++p)
			mid[p * 4 + 0] = mid[p * 4 + 1] = 128, mid[p * 4 + 2] = 0, mid[p * 4 + 3] = 255;
		for (int m = 0; m < 3; ++m)
			bc6h_codec_encode_block(empty[m], zero, BC6H_QUALITY_MED);
		bc7_codec_encode_block(empty[3], mid, BC7_QUALITY_MED);
		bc5_codec_encode_block_from_rgba(empty[4], mid);
		bc5_codec_encode_block_from_rgba(empty[5], mid);
	}
	static const char* map_names[MAPS + 1] = { "responses_a", "responses_b", "fire", "colour", "depth", "flow" };
	size_t             gpu_bytes = 0, file_bytes = 0;
	for (int m = 0; m <= MAPS; ++m) {
		const int      is_flow = m == MAPS, is_fire = m == 2, side0 = is_flow ? page / FLOW_DIV : page, levels = is_flow ? 1 : LEVELS;
		const int      count   = is_flow ? flow_pages : is_fire ? fire_layers : pages;
		const Crop*    list    = is_flow ? flows : is_fire ? fires : crops;
		Ktx2WriteLevel lv[LEVELS];
		uint8_t*       data[LEVELS];
		if (count == 0)
			continue;
		for (int L = 0; L < levels; ++L) {
			const int    side = side0 >> L, bw = side / 4;
			const size_t per  = (size_t)bw * bw * 16;
			data[L]           = malloc(per * (size_t)count);
			for (size_t b = 0; b < (size_t)bw * bw * (size_t)count; ++b)
				memcpy(data[L] + b * 16, empty[m], 16);
			for (int i = 0; i < nf; ++i) {
				const Crop* c = &list[i];
				if (!c->w || c->page < 0)
					continue;
				const int      cbw = (c->w >> L) / 4, cbh = (c->h >> L) / 4, ox = (c->px >> L) / 4, oy = (c->py >> L) / 4;
				const uint8_t* src = c->blocks[is_flow || is_fire ? 0 : m][L];
				for (int by = 0; by < cbh; ++by)
					memcpy(data[L] + per * (size_t)c->page + ((size_t)(oy + by) * bw + ox) * 16, src + (size_t)by * cbw * 16, (size_t)cbw * 16);
			}
			lv[L] = (Ktx2WriteLevel) { side, side, data[L], per * (size_t)count };
			gpu_bytes += per * (size_t)count;
		}
		snprintf(path, sizeof path, "%s/%s_%s.ktx2", out_dir, name, map_names[m]);
		const int ok = m < 3	   ? write_ktx2_bc6h_levels(path, 1, count, lv, levels, true)
					   : m == 3 ? write_ktx2_bc7_levels(path, 1, count, lv, levels, KTX2_TF_LINEAR, true, KTX2_ALPHA_INDEPENDENT)
								: write_ktx2_bc5_levels(path, 1, count, lv, levels, true);
		for (int L = 0; L < levels; ++L)
			free(data[L]);
		if (!ok) {
			fprintf(stderr, "%s: not written\n", path);
			return 1;
		}
		size_t sz   = 0;
		char*  file = read_file(path, &sz);
		free(file);
		file_bytes += sz;
	}
	/* 7. the YAML file. The game only needs time as the explosion plays: EmberGen's export plays a frame every
	 * 1 / playback_fps seconds, so a second of simulation lasts 1 / (playback_fps * spacing) seconds, spacing the
	 * simulation time between the export's frames (every frame is stored, evenly spaced). The explosion lasts from its
	 * first frame to the end of its last, one more 1 / playback_fps. */
	const double export_fps = playback_fps;
	const double spacing    = sim_spacing;
	const double playback = spacing > 0 ? 1.0 / (export_fps * spacing) : 1.0;
	const double duration = (frames[nf - 1].time - frames[0].time) * playback + 1.0 / export_fps;
	snprintf(path, sizeof path, "%s/%s_sixway.yaml", out_dir, name);
	FILE* y = fopen(path, "w");
	if (!y) {
		fprintf(stderr, "%s: can't be written\n", path);
		return 1;
	}
	fprintf(y, "# %s: a six-way explosion flipbook, written by volume_bake sixway\n", name);
	fprintf(y, "pixels: %d  # the pictures' width and height\n", pix);
	fprintf(y, "picture_m: %.6g  # the width the pictures cover, in metres of the simulation, centred on its origin\n", 2 * half);
	fprintf(y, "box_m: %.6g  # the largest smoke box over the frames, in metres\n", box);
	fprintf(y, "duration_s: %.9g  # how long the explosion lasts as it plays, in seconds, to the end of its last frame\n", duration);
	fprintf(y,
			"fire_peak: %.9g  # the luminance of the brightest fire over all frames, in the units the fire "
			"is stored in\n",
			fire_peak);
	fprintf(y, "# the scale fitted for the VDB's velocity, already in the flows: %.6g\n", best);
	fprintf(y, "pages: {size: %d, count: %d, levels: %d}\n", page, pages, LEVELS);
	fprintf(y, "flow_pages: {size: %d, count: %d, range: %g}  # the motion, over range times the pictures' width\n", page / FLOW_DIV,
			flow_pages, FLOW_RANGE);
	fprintf(y, "fire_pages: {size: %d, count: %d, levels: %d}  # the fire's own crops, where it shows\n", page, fire_layers, LEVELS);
	fprintf(y, "maps: {");
	for (int m = 0; m <= MAPS; ++m)
		fprintf(y, "%s%s: %s_%s.ktx2", m ? ", " : "", map_names[m], name, map_names[m]);
	fprintf(y, ", cells: %s_cells.bin}\n", name);
	fprintf(y, "frames:  # when the frame shows, in seconds from the explosion's start; the largest side of the smoke's box, in metres (the size of the light the\n"
			   "  # explosion casts); the frame's page, its rectangle there (x, y, width, height) and where it starts in the\n"
			   "  # picture; its flow to the next frame: page, rectangle, start in the picture, at a quarter size; its fire's\n"
			   "  # page, rectangle and start, where it shows\n");
	for (int i = 0; i < nf; ++i) {
		const Crop *c = &crops[i], *fl = &flows[i];
		fprintf(y, "  - {time: %.9g, smoke_m: %.6g, page: %d, rect: [%d, %d, %d, %d], at: [%d, %d]", (frames[i].time - frames[0].time) * playback,
				smoke_side[i],
				c->w ? c->page : -1, c->px, c->py, c->w, c->h, c->x, c->y);
		if (fl->w)
			fprintf(y, ", flow_page: %d, flow_rect: [%d, %d, %d, %d], flow_at: [%d, %d]", fl->page, fl->px, fl->py, fl->w, fl->h, fl->x,
					fl->y);
		const Crop* fc = &fires[i];
		if (fc->w)
			fprintf(y, ", fire_page: %d, fire_rect: [%d, %d, %d, %d], fire_at: [%d, %d]", fc->page, fc->px, fc->py, fc->w, fc->h, fc->x,
					fc->y);
		fprintf(y, "}\n");
	}
	/* the light the explosion casts, per frame, over its brightest channel of any frame, as volume_bake pack writes it */
	double peak = 0;
	for (int i = 0; i < nf; ++i)
		for (int c = 0; c < 3; ++c)
			peak = fmax(peak, frames[i].light[c]);
	fprintf(y, "light_peak_fit_units: %.9g  # the brightest channel of any frame, before the division\n", peak);
	fprintf(y, "light:  # per frame: the fire's light, linear RGB, over its brightest channel of any frame\n");
	for (int i = 0; i < nf; ++i)
		fprintf(y, "  - [%.6g, %.6g, %.6g]\n", peak > 0 ? frames[i].light[0] / peak : 0, peak > 0 ? frames[i].light[1] / peak : 0,
				peak > 0 ? frames[i].light[2] / peak : 0);
	if (look) {
		size_t sz = 0;
		char*  lj = read_file(look, &sz);
		if (!lj) {
			fprintf(stderr, "%s: can't be read\n", look);
			return 1;
		}
		/* JSON is YAML too, so the file's text is the key's value */
		fprintf(y, "colour_treatment:\n");
		for (char* line = strtok(lj, "\n"); line; line = strtok(NULL, "\n"))
			fprintf(y, "  %s\n", line);
		free(lj);
	} else {
		fprintf(y, "colour_treatment:  # fitted from cam_front's layer \"%s\"\n", fitted.sdr_layer);
		volume_look_write(y, &fitted, "  ");
	}
	fclose(y);
	/* the cells (CELL above): "SIXCELL1", then little-endian uint32 values: the version, the cell's size in pixels, the
	 * cells across the picture, the frames and the rectangles; per frame its first rectangle and how many; then each
	 * rectangle as four bytes, x0, y0, x1, y1 in cells, the ends excluded */
	snprintf(path, sizeof path, "%s/%s_cells.bin", out_dir, name);
	FILE* cf = fopen(path, "wb");
	if (!cf) {
		fprintf(stderr, "%s: can't be written\n", path);
		return 1;
	}
	const uint32_t head[5] = { 1, CELL, (uint32_t)(pix / CELL), (uint32_t)nf, (uint32_t)cell_count };
	fwrite("SIXCELL1", 1, 8, cf);
	fwrite(head, sizeof head[0], 5, cf);
	for (int i = 0; i < nf; ++i) {
		const uint32_t fr[2] = { (uint32_t)cell_first[i], (uint32_t)cell_n[i] };
		fwrite(fr, sizeof fr[0], 2, cf);
	}
	fwrite(cell_rects, 4, (size_t)cell_count, cf);
	fclose(cf);
	free(cell_rects), free(cell_first), free(cell_n);
	printf("PAGES %d of %d pixels, %d flow pages of %d: %.1f MB on the GPU (up to %.1f MB with the tiles' padding), %.1f MB of "
		   "files\n",
		   pages, page, flow_pages, page / FLOW_DIV, gpu_bytes / 1e6,
		   ((4.0 * pages + fire_layers) * page_bytes(page, LEVELS) + flow_pages * page_bytes(page / FLOW_DIV, 1)) / 1e6,
		   file_bytes / 1e6);
	step_end(&steps, "pages and files");
	printf("DONE in %.1f s:", now_s() - t_start);
	for (int s = 0; s < steps.count; ++s)
		printf("%s %s %.1f s", s ? "," : "", steps.name[s], steps.seconds[s]);
	printf("\n");
	for (int i = 0; i < nf; ++i) {
		free(frames[i].test), free(frames[i].vel), free(frames[i].flow);
		for (int m = 0; m < MAPS; ++m)
			for (int L = 0; L < LEVELS; ++L)
				free(crops[i].blocks[m][L]), free(flows[i].blocks[m][L]);
	}
	free(frames);
	free(crops);
	free(flows);
	free(smoke_side);
	free(numbers);
	return 0;
}

/* volume_bake sixway-check OUT_DIR NAME FRAME_INDEX: a baked frame's pages, decoded at level 0, against the maps that
 * volume_bake sixway --dump all wrote for it (maps_fFFF.npy, FFF its frame number). */
#include "aeron/scene/ktx2_reader.h"

int sixway_check_main(int argc, char** argv) {
	static const double LW3[3] = { 0.2126, 0.7152, 0.0722 };
	if (argc != 5) {
		fprintf(stderr, "usage: volume_bake sixway-check OUT_DIR NAME FRAME_INDEX\n");
		return 2;
	}
	const char* dir = argv[2];
	const char* name = argv[3];
	const int   want = atoi(argv[4]);
	char        path[1200];
	size_t      size = 0;
	snprintf(path, sizeof path, "%s/%s_sixway.yaml", dir, name);
	char* yaml = read_file(path, &size);
	if (!yaml) {
		fprintf(stderr, "%s: can't be read\n", path);
		return 1;
	}
	double picture = 0;
	int    pix = 0, page = -1, rect[4], at[2], index = -1, fire_page = -1, fire_rect[4] = { 0 }, fire_at[2] = { 0 };
	double time = 0;
	for (char* line = strtok(yaml, "\n"); line; line = strtok(NULL, "\n")) {
		sscanf(line, "pixels: %d", &pix);
		sscanf(line, "picture_m: %lf", &picture);
		if (!strncmp(line, "  - {time:", 10) && ++index == want) {
			/* with or without smoke_m, which bakes before it didn't write */
			const char* rest = strstr(line, "page:");
			if (sscanf(line, "  - {time: %lf", &time) != 1 || !rest ||
				sscanf(rest, "page: %d, rect: [%d, %d, %d, %d], at: [%d, %d]", &page, &rect[0], &rect[1], &rect[2], &rect[3], &at[0], &at[1]) != 7)
				page = -2;
			/* the fire's own crop, where it shows */
			const char* fire = rest ? strstr(rest, "fire_page:") : NULL;
			if (fire && sscanf(fire, "fire_page: %d, fire_rect: [%d, %d, %d, %d], fire_at: [%d, %d]", &fire_page, &fire_rect[0], &fire_rect[1],
							   &fire_rect[2], &fire_rect[3], &fire_at[0], &fire_at[1]) != 7)
				page = -2;
		}
	}
	free(yaml);
	if (page < 0) {
		fprintf(stderr, "frame %d: %s\n", want, page == -2 ? "its line can't be read" : "not in the file, or without smoke");
		return 1;
	}
	/* the frame's number: the maps of the dump are named after it; it's the n-th maps_f*.npy */
	int    count = 0;
	char** names = SDL_GlobDirectory(dir, "maps_f*.npy", 0, &count);
	int*   nums  = malloc(sizeof(int) * (size_t)(count > 0 ? count : 1));
	for (int i = 0; i < count; ++i)
		nums[i] = atoi(names[i] + 6);
	SDL_free(names);
	qsort(nums, (size_t)count, sizeof(int), cmp_int);
	if (want >= count) {
		fprintf(stderr, "%s: no dumped maps for frame %d\n", dir, want);
		return 1;
	}
	int shape[3];
	snprintf(path, sizeof path, "%s/maps_f%03d.npy", dir, nums[want]);
	float* maps = load_npy3(path, shape);
	free(nums);
	if (!maps || shape[0] != pix || shape[2] != SIXWAY_MAP_CH) {
		fprintf(stderr, "%s: not the frame's maps\n", path);
		return 1;
	}
	static const char* map_names[5] = { "responses_a", "responses_b", "fire", "colour", "depth" };
	const int          w = rect[2], h = rect[3];
	float*             dec[5];
	for (int m = 0; m < 5; ++m) {
		snprintf(path, sizeof path, "%s/%s_%s.ktx2", dir, name, map_names[m]);
		Ktx2* k = ktx2_open(path);
		if (!k) {
			fprintf(stderr, "%s: can't be read\n", path);
			return 1;
		}
		dec[m] = calloc((size_t)w * h * 4, sizeof(float));
		/* the fire is read from its own crop, into the frame's: nothing outside it */
		const int  is_fire = m == 2;
		const int* r       = is_fire ? fire_rect : rect;
		if (is_fire && fire_page < 0) {
			ktx2_close(k);
			continue;
		}
		const Ktx2Level lv = ktx2_level_face(k, 0, is_fire ? fire_page : page);
		const int       bw = lv.width / 4;
		for (int by = 0; by < r[3] / 4; ++by)
			for (int bx = 0; bx < r[2] / 4; ++bx) {
				const uint8_t* block = lv.data + ((size_t)(r[1] / 4 + by) * bw + r[0] / 4 + bx) * 16;
				float          f[48];
				uint8_t        u[64];
				if (m < 3)
					bcdec_bc6h_float(block, f, 4 * 3, 0);
				else if (m == 3)
					bcdec_bc7(block, u, 4 * 4);
				else
					bcdec_bc5(block, u, 4 * 2);
				for (int j = 0; j < 4; ++j)
					for (int i = 0; i < 4; ++i) {
						/* where the texel is in the frame's crop */
						const int ox = is_fire ? fire_at[0] - at[0] + bx * 4 + i : bx * 4 + i;
						const int oy = is_fire ? fire_at[1] - at[1] + by * 4 + j : by * 4 + j;
						if (ox < 0 || oy < 0 || ox >= w || oy >= h)
							continue;
						float* o = dec[m] + ((size_t)oy * w + ox) * 4;
						for (int c = 0; c < 4; ++c)
							o[c] = m < 3 ? (c < 3 ? f[(j * 4 + i) * 3 + c] : 0) : m == 3 ? u[(j * 4 + i) * 4 + c] / 255.0f : (c < 2 ? u[(j * 4 + i) * 2 + c] / 255.0f : 0);
					}
			}
		ktx2_close(k);
	}
	/* against the maps, where the smoke is */
	double e_resp = 0, s_resp = 0, e_fire = 0, s_fire = 0, e_alpha = 0, e_z = 0, e_col = 0;
	size_t n = 0, nz = 0;
	for (int y = 0; y < h; ++y)
		for (int x = 0; x < w; ++x) {
			const float* m = maps + ((size_t)(y + at[1]) * pix + x + at[0]) * SIXWAY_MAP_CH;
			const size_t p = (size_t)y * w + x;
			if (m[22] <= 0.01f)
				continue;
			++n;
			double tot[3] = { 0, 0, 0 };
			for (int d = 0; d < 6; ++d) {
				const float* r    = m + 3 + d * 3;
				const double grey = r[0] * LW3[0] + r[1] * LW3[1] + r[2] * LW3[2];
				e_resp += fabs(dec[d / 3][p * 4 + d % 3] - grey), s_resp += grey;
				for (int c = 0; c < 3; ++c)
					tot[c] += r[c];
			}
			for (int c = 0; c < 3; ++c)
				e_fire += fabs(dec[2][p * 4 + c] - m[c]), s_fire += m[c];
			const double l = tot[0] * LW3[0] + tot[1] * LW3[1] + tot[2] * LW3[2];
			if (l > 0)
				e_col += fabs(dec[3][p * 4] * 2 - tot[0] / l) + fabs(dec[3][p * 4 + 1] * 2 - tot[2] / l);
			e_alpha += fabs(dec[3][p * 4 + 2] - m[22]);
			if (m[22] > 0.05f) {
				e_z += fabs((dec[4][p * 4] - 0.5) * picture - m[23]) + fabs((dec[4][p * 4 + 1] - 0.5) * picture - m[24]);
				nz += 2;
			}
		}
	printf("FRAME %d (time %.4f): page %d, %d x %d at (%d, %d) of the page, (%d, %d) of the picture; %zu pixels with smoke\n", want, time, page,
		   w, h, rect[0], rect[1], at[0], at[1], n);
	printf("  responses %.2f%%, fire %.2f%%, opacity %.2f / 255, colour %.4f, start and end %.2f m (mean differences)\n", 100 * e_resp / s_resp,
		   100 * e_fire / fmax(s_fire, 1e-30), 255 * e_alpha / fmax((double)n, 1), e_col / fmax(2.0 * n, 1), e_z / fmax((double)nz, 1));
	for (int m = 0; m < 5; ++m)
		free(dec[m]);
	free(maps);
	return 0;
}
