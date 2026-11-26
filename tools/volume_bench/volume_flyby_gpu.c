/*
 * volume_flyby_gpu: draws the explosion fly-by of
 * explosion_bakes/scripts/step0/volume_flyby.py on the GPU, with the same
 * march and the same fitted look (volume_flyby.frag).
 *
 * explosion_bakes/scripts/step0/gpu_flyby.py writes one params_FFFF.bin per
 * video frame (camera, march, fitted tables), runs this tool, then applies
 * the look to its images and encodes the video.
 *
 * Per frame, on the CPU, as volume_flyby.py does:
 *   - the grids (density, temperature, flames) from export_grids.py's numpy
 *     files;
 *   - the optical depth toward +X (the grid's first axis);
 *   - the flames blurred over 2, 6 and 16 m, as scipy's gaussian_filter
 *     (reflected edges, 4 sigmas).
 * The grids are uploaded as R16F 3D textures, and the frame is drawn into an
 * RGBA16F target (the format Aeron reads back) and written as FFFF.rgbf
 * (float32 RGB, rows from the top).
 *
 * Usage: volume_flyby_gpu GRIDS_DIR PARAMS_DIR OUT_DIR WIDTH HEIGHT
 * Settings, in the environment:
 *   FLYBY_ONLY=30       only that frame;
 *   FLYBY_SHADER=game   the game version (volume_game.frag) instead of the
 *                       reference, drawn at FLYBY_SCALE of the output size
 *                       (0.5 by default) and scaled up;
 *   FLYBY_LAYOUT=bricks the game version on bricks in BC4 / BC5 atlases
 *                       (volume_game_bricks.frag) instead of a dense RGBA8
 *                       volume;
 *   FLYBY_LIGHT_RES=64  force the light volume's size;
 *   FLYBY_GLOW=52u8     how the glow is stored (see Game);
 *   FLYBY_THIN_TAU=0.4  longer steps in thin bricks (volume_game_bricks.frag),
 *                       0.4 by default, 0 for none;
 *   FLYBY_TIME=1        time the game version's GPU work per frame;
 *   FLYBY_SCENES=1      also time volume_bench's four scenes (one to 20
 *                       explosions) with the frame; FLYBY_SKIP=light, march
 *                       or both leaves parts out; FLYBY_CAPTURE=<scene>
 *                       draws that scene for 20 s first, for a GPU capture;
 *   FLYBY_INTERP=<dir>  with the bricks: each odd frame made from the frames
 *                       before and after it, moved along flow_estimate.py's
 *                       flow in <dir> (FLYBY_INTERP=zero: no motion), and
 *                       FLYBY_INTERP_MODE=build (the default:
 *                       volume_game_bricks_mid.comp builds it), fade (the
 *                       march cross-fades both, volume_game_bricks_fade.frag)
 *                       or auto (cross-fade the explosions narrower than
 *                       FLYBY_FADE_BELOW of the screen, 0.25 by default);
 *                       FLYBY_INTERP_S=0.5 the time between them; with
 *                       FLYBY_SCENES=1, the plan's display frames are timed
 *                       (SPLIT lines); FLYBY_DEBUG=1 prints each explosion's
 *                       levels and choice;
 *   FLYBY_STAGE_PARAMS=<dir>  every simulation frame's parameter files, for
 *                       scene explosions at their own stages (each its own
 *                       frames and tables); FLYBY_STAGES=same puts them all
 *                       at explosion 0's stage, each with its own data, and
 *                       FLYBY_STAGES=shared all reading one copy;
 *   FLYBY_RENDER_SCENE=dozen  the frame's image is that scene, without
 *                       timing; FLYBY_RENDER_GROUP=k, FLYBY_RENDER_GROUPS=n
 *                       keep its explosions i with i % n == k
 *                       (scene_video.py);
 *   FLYBY_DUMP=<dir>    each stored frame's bricks as an asset would hold
 *                       them, to measure their size on disk.
 */

#include "aeron/main.h"
#include "aeron/aeron.h"

#include "volume_pack.h"
#include <zstd.h>
#define BCDEC_STATIC
/* rounded, as the GPU decodes them; the default truncates, which lowers every value by about 0.4 */
#define BCDEC_BC4BC5_PRECISE
#define BCDEC_IMPLEMENTATION
#include "bcdec.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TABLE_ENTRIES 387
#define GLOWS 3
#define THREADS 12
#define PARAM_FLOATS (52 + TABLE_ENTRIES * 4)

/* The tables' axes and the glow's blurs: the study's fixed ones, or volume_fit's axes.json (FLYBY_AXES, set by
 * gpu_flyby.py when the tables have one). */
static float g_glow_m[GLOWS] = { 2.0f, 6.0f, 16.0f };
static float g_temp_offset = 200.0f, g_temp_top = 9000.0f, g_flames_top = 2.8f;

typedef struct FlybyUniforms {
	float camera_pos[4], camera_right[4], camera_up[4], camera_forward[4];
	float viewport[4], grid[4], march[4], volume[4];
	float mix[6][4];
	float tints[4], alphas[4], axes[4];
} FlybyUniforms;

/* The parameters of one video frame, as gpu_flyby.py writes them. */
typedef struct Params {
	float pos[3], forward[3], right[3], up[3];
	float k, density_max, t0, steps, step, grid_frame, has_volume, tan_half;
	float mix[24], tints[3], alphas[3], pad[2];
	float tables[TABLE_ENTRIES][4];
} Params;

_Static_assert(sizeof(Params) == PARAM_FLOATS * 4, "Params matches gpu_flyby.py's layout");

static void* read_file(const char* path, size_t* size) {
	void* data = SDL_LoadFile(path, size);
	if (!data)
		fprintf(stderr, "Cannot read %s\n", path);
	return data;
}

static float json_number(const char* json, const char* key, int index) {
	const char* p = strstr(json, key);
	if (!p)
		return NAN;
	p += strlen(key);
	while (*p == ' ' || *p == ':' || *p == '[' || *p == '"')
		++p;
	for (int i = 0; i < index; ++i) {
		p = strchr(p, ',');
		if (!p)
			return NAN;
		++p;
	}
	return (float)atof(p);
}

static float half_to_float(uint16_t h) {
	uint32_t sign = (h >> 15) & 1, exp = (h >> 10) & 31, mant = h & 1023;
	float    v    = exp == 0 ? ldexpf((float)mant, -24) : exp == 31 ? 65504.0f : ldexpf((float)(mant | 1024), (int)exp - 25);
	return sign ? -v : v;
}

/* Round to nearest; values too large for a half become its largest value. */
static uint16_t float_to_half(float f) {
	uint32_t x;
	memcpy(&x, &f, 4);
	uint32_t sign = (x >> 16) & 0x8000u;
	float    a    = fabsf(f);
	if (!(a < 65504.0f))
		return (uint16_t)(sign | 0x7bffu);
	if (a < 6.103515625e-05f) /* a subnormal half */
		return (uint16_t)(sign | (uint32_t)lrintf(a * 16777216.0f));
	memcpy(&x, &a, 4);
	uint32_t e = (x >> 23) - 127 + 15, m = x & 0x7fffffu;
	uint32_t h = (e << 10) | (m >> 13);
	uint32_t rest = m & 0x1fffu;
	if (rest > 0x1000u || (rest == 0x1000u && (h & 1)))
		++h;
	return (uint16_t)(sign | h);
}

/* A numpy file of float16 values, shape (n, n, n), C order, as float32. */
static float* load_npy_f16(const char* path, int* n_out) {
	size_t   size = 0;
	uint8_t* data = read_file(path, &size);
	if (!data)
		return NULL;
	float* out = NULL;
	if (size > 12 && !memcmp(data, "\x93NUMPY", 6)) {
		size_t header_len = data[6] == 1 ? (size_t)(data[8] | data[9] << 8) : (size_t)(data[8] | data[9] << 8 | data[10] << 16 | (size_t)data[11] << 24);
		size_t start      = data[6] == 1 ? 10 + header_len : 12 + header_len;
		char   header[512] = { 0 };
		memcpy(header, data + (data[6] == 1 ? 10 : 12), header_len < sizeof header - 1 ? header_len : sizeof header - 1);
		int         n = 0, n1 = 0, n2 = 0;
		const char* shape = strstr(header, "'shape': (");
		if (strstr(header, "'<f2'") && strstr(header, "'fortran_order': False") && shape &&
			sscanf(shape, "'shape': (%d, %d, %d)", &n, &n1, &n2) == 3 && n == n1 && n == n2 && n > 1 &&
			start + (size_t)n * n * n * 2 <= size) {
			size_t          count = (size_t)n * n * n;
			const uint16_t* src   = (const uint16_t*)(data + start);
			out                   = malloc(count * sizeof(float));
			for (size_t i = 0; out && i < count; ++i)
				out[i] = half_to_float(src[i]);
			*n_out = n;
		} else
			fprintf(stderr, "%s: not a float16 (n, n, n) array\n", path);
	}
	SDL_free(data);
	return out;
}

/* One axis of a Gaussian blur over lines [line0, line1) of an n^3 grid. */
typedef struct BlurJob {
	const float* in;
	float*       out;
	const float* kernel;
	int          n, axis, radius, line0, line1;
} BlurJob;

static int blur_lines(void* arg) {
	const BlurJob* j      = arg;
	const int      n      = j->n;
	const size_t   stride = j->axis == 0 ? (size_t)n * n : j->axis == 1 ? (size_t)n : 1;
	float*         line   = malloc(sizeof(float) * (n + 2 * j->radius));
	if (!line)
		return 0;
	for (int l = j->line0; l < j->line1; ++l) {
		/* the line's first voxel: the two other axes are l / n and l % n */
		int    a = l / n, b = l % n;
		size_t base = j->axis == 0 ? (size_t)a * n + b : j->axis == 1 ? (size_t)a * n * n + b : ((size_t)a * n + b) * n;
		for (int i = -j->radius; i < n + j->radius; ++i) {
			/* scipy's "reflect": d c b a | a b c d | d c b a */
			int s = i;
			while (s < 0 || s >= n)
				s = s < 0 ? -s - 1 : 2 * n - s - 1;
			line[i + j->radius] = j->in[base + (size_t)s * stride];
		}
		for (int i = 0; i < n; ++i) {
			double acc = 0.0;
			for (int t = 0; t <= 2 * j->radius; ++t)
				acc += (double)j->kernel[t] * line[i + t];
			j->out[base + (size_t)i * stride] = (float)acc;
		}
	}
	free(line);
	return 1;
}

/* scipy.ndimage.gaussian_filter(in, sigma) with its defaults, into out (tmp: one more grid). */
static int gaussian_filter(const float* in, float* out, float* tmp, int n, float sigma) {
	int    radius = (int)(4.0f * sigma + 0.5f);
	float* kernel = malloc(sizeof(float) * (2 * radius + 1));
	if (!kernel)
		return 0;
	double sum = 0.0;
	for (int i = -radius; i <= radius; ++i)
		sum += exp(-0.5 * i * i / ((double)sigma * sigma));
	for (int i = -radius; i <= radius; ++i)
		kernel[i + radius] = (float)(exp(-0.5 * i * i / ((double)sigma * sigma)) / sum);
	const float* src[3] = { in, out, tmp };
	float*       dst[3] = { out, tmp, out };
	int          ok     = 1;
	for (int axis = 0; axis < 3 && ok; ++axis) {
		BlurJob     jobs[THREADS];
		SDL_Thread* threads[THREADS];
		int         lines = n * n;
		for (int t = 0; t < THREADS; ++t) {
			jobs[t]    = (BlurJob) { src[axis], dst[axis], kernel, n, axis, radius, lines * t / THREADS, lines * (t + 1) / THREADS };
			threads[t] = SDL_CreateThread(blur_lines, "blur", &jobs[t]);
		}
		for (int t = 0; t < THREADS; ++t) {
			int result = 0;
			if (threads[t])
				SDL_WaitThread(threads[t], &result);
			ok = ok && threads[t] && result;
		}
	}
	free(kernel);
	return ok;
}

static int upload_grid(AeronTexture* texture, const float* grid, int n, uint16_t* scratch) {
	const size_t count = (size_t)n * n * n;
	for (size_t i = 0; i < count; ++i)
		scratch[i] = float_to_half(grid[i]);
	const size_t slice = (size_t)n * n * 2;
	for (int z = 0; z < n; z += 8) {
		int depth = n - z < 8 ? n - z : 8;
		if (!Aeron_UploadTextureData(&(AeronTextureUploadDesc) { .texture = texture, .width = n, .height = n,
																 .raw_data = (const uint8_t*)scratch + slice * z,
																 .raw_size = (uint32_t)(slice * depth), .z = z, .depth = depth }))
			return 0;
	}
	return 1;
}

enum { G_DENSITY, G_TEMPERATURE, G_FLAMES, G_TAU, G_GLOW0, G_GRIDS = G_GLOW0 + GLOWS };


/* ---- The game version (FLYBY_SHADER=game): volume_game.frag and volume_game_light.comp. ---- */

#define BRICK_VOXELS 4
#define LUT_TAU 64
#define LUT_COS 32
#define LUT_TAU_MAX 96.0f
#define GAME_FRAMES_IN_FLIGHT 3

typedef struct GameUniforms {
	float camera_tex[4], camera_right[4], camera_up[4], camera_forward[4];
	float viewport[4], density_min[4], density_max[4], march[4], bricks[4], to_light[4];
	float light_centre[4], light_x[4], light_y[4], light_z[4];
} GameUniforms;

typedef struct GameLightUniforms {
	float density_min[4], density_max[4], centre[4], half_size[4], axis_x[4], axis_y[4], axis_z[4], params[4];
} GameLightUniforms;

/* Bricks of BRICK^3 voxels stored as SLOT^3 texels (one-voxel border), in atlases of ATLAS_SLOTS^3 slots. */
#define BRICK 10
#define SLOT 12
#define ATLAS_SLOTS 20
#define ATLAS_TEXELS (ATLAS_SLOTS * SLOT)
/* the stored atlases are ATLAS_SLOTS x ATLAS_SLOTS x STORED_SLOTS_W slots: deeper than wide, for the stored frames of a
 * scene's explosions (at most 2040 texels deep) */
#define STORED_SLOTS_W 170
#define STORED_DEPTH (STORED_SLOTS_W * SLOT)

typedef struct BrickUniforms {
	float camera_tex[4], camera_right[4], camera_up[4], camera_forward[4];
	float viewport[4], density_min[4], density_max[4], march[4], level[4], atlas[4], to_light[4];
	float light_origin[4], light_x[4], light_y[4], light_z[4], index_scale[4], thin[4], tables[4];
	/* FLYBY_TEMP_COARSE: the temperature from the next coarser level (volume_game_bricks.frag's temp_level) */
	float temp_level[4];
} BrickUniforms;

/* One explosion's light volume, for volume_game_bricks_light.comp (its LightJob). */
typedef struct LightJob {
	float density_min[4], density_max[4], centre[4], half_size[4], axis_x[4], axis_y[4], axis_z[4], params[4], level[4];
	float atlas_offset[4], glow_b[4], scale[4], fade[4], point_lights[4], point_params[4];
} LightJob;

/* FLYBY_POINT_TEST: synthetic point lights, as the shader reads them (aeron's PbrPointLight, in the explosion's texture
 * coordinates), POINT_LIGHTS_PER_JOB for each explosion. */
typedef struct PointLightGPU {
	float position_range[4], color[4], half_axis[4], direction[4];
} PointLightGPU;
#define POINT_LIGHTS_PER_JOB 8

/* FLYBY_INTERP: a frame built between two stored frames, A and B, by volume_game_bricks_mid.comp. */
#define MID_LEVELS 8
#define MID_MAX_BRICKS 32768
/* the built frames' atlases: four times the stored atlases' depth, as each explosion of a scene builds its own bricks */
#define MID_ATLAS_SLOTS_W (4 * ATLAS_SLOTS)

/* One brick to build (the shader's MidBrick): its position in its level and the level; its slot in the output
 * atlases and its flame slot (u | v << 8 | w << 16, MID_NO_FLAMES for none). */
#define MID_NO_FLAMES 0xffffffffu
typedef struct MidBrick {
	uint32_t brick[4], slot[4];
} MidBrick;

/* volume_game_bricks_fade.frag's uniforms: the march's, then the cross-fade's weights (A's and B's density over the
 * blend's largest, and s). */
typedef struct FadeUniforms {
	BrickUniforms bu;
	float         fade[4];
} FadeUniforms;

/* The stored atlases hold several stored frames at once, each a region: its bricks anywhere in the atlases, its index
 * and flame index at region * index_w along x, its glow in tile `region` of the glow atlas (GLOW_TILES x 1 x GLOW_TILES
 * tiles). A scene's explosions each have their own frames (2 regions each), and their own rows in the tables'
 * textures (TABLE_BLOCKS blocks of 24 and 32 rows). */
#define MAX_REGIONS 40
#define GLOW_TILES 7
#define TABLE_BLOCKS 20
/* what a draw or light job shows */
enum { SHOW_STORED, SHOW_BUILT, SHOW_FADE };

typedef struct MidUniforms {
	float weights[4], atlas[4], index_scale[4], count[4], levels[MID_LEVELS][4];
} MidUniforms;

typedef struct BatchLightUniforms {
	float atlas[4], index_scale[4], count[4];
} BatchLightUniforms;

/* The light atlas: LIGHT_ATLAS_SIZE^2 x LIGHT_ATLAS_DEPTH cells, volumes packed in slabs of their own size. */
#define LIGHT_ATLAS_SIZE 128
#define LIGHT_ATLAS_DEPTH 512
#define MAX_JOBS 32

typedef struct BrickLightUniforms {
	float density_min[4], density_max[4], centre[4], half_size[4], axis_x[4], axis_y[4], axis_z[4], params[4], level[4], atlas[4];
	float index_scale[4];
} BrickLightUniforms;

#define SCENE_MAX 20

/* One explosion of a scene: its uniforms, light volume and scissor. */
typedef struct SceneDraw {
	/* fade: a frame between two stored frames drawn as a cross-fade (fu) rather than built */
	int                fade;
	float              fraction;
	FadeUniforms       fu;
	GameUniforms       u;
	GameLightUniforms  lu;
	BrickUniforms      bu;
	BrickLightUniforms blu;
	int                light_index, light_res;
	AeronTexture*      light;
	AeronRectI         rect;
} SceneDraw;

typedef struct Game {
	AeronShader *          fs, *up_fs;
	AeronGraphicsPipeline *pipe, *up_pipe;
	AeronComputePipeline*  light_pipe;
	AeronSampler *         trilinear, *linear, *point;
	AeronTexture *         volume, *glow, *distance, *tables, *lut, *light[4];
	AeronRenderTarget *    internal, *output;
	int                    iw, ih, ow, oh, n, mips, nb, light_index, light_res;
	uint8_t*               vol_data;
	uint8_t*               glow_data;
	float*                 glow_float;
	/* FLYBY_GLOW: 52u8 (the default: a quarter of the size, RGBA8 over the frame's largest value, glow_scale), 26u8
	 * (an eighth), or 104f16, 52f16, 26f16 (RGBA16F) */
	int                    glow_factor, glow_u8, glow_size;
	float                  glow_scale;
	uint8_t*               dist_data;
	float                  box_min[3], box_max[3];
	GameUniforms           u;
	GameLightUniforms      lu;
	/* FLYBY_LAYOUT=bricks: the bricked BC4 / BC5 layout (volume_game_bricks.frag) */
	int                    bricks;
	AeronShader*           bricks_fs;
	AeronGraphicsPipeline* bricks_pipe;
	AeronComputePipeline*  bricks_light_pipe;
	/* atlas_dt: BC5 density and temperature, every occupied brick; atlas_fl: BC4 flames, only the bricks with
	 * flames, at their own slots, given by flame_index */
	AeronTexture *         atlas_dt, *atlas_fl, *index, *flame_index;
	/* atlas_d4: the density alone in BC4, the first half of each of atlas_dt's BC5 blocks, at the same places (for
	 * FLYBY_TEMP_COARSE=2, the finest level storing only the density) */
	AeronTexture*          atlas_d4;
	uint8_t*               atlas_d4_bc;
	/* FLYBY_TEMP_L1=<dir>: the coarser level's temperature (lsq_temperature.py's f{F}_temp1.npy, (n/2)^3 on the tables'
	 * log scale) for the frame being baked, in place of the mean; temp_l1_n its size */
	float*                 temp_l1;
	int                    temp_l1_n;
	int                    levels, level_n[8], level_nb[8], level_offset[8], index_w, slots_used, atlas_depth_used;
	int                    flame_slots_used, flame_depth_used;
	int                    level_slots[8], level_flame_slots[8];
	uint8_t *              index_data, *flame_index_data, *atlas_dt8, *atlas_fl8, *atlas_dt_bc, *atlas_fl_bc;
	BrickUniforms          bu;
	BrickLightUniforms     blu;
	/* FLYBY_SCENES=1: several explosions per frame, blended "over" with a scissor each */
	AeronGraphicsPipeline *scene_pipe, *scene_bricks_pipe;
	AeronTexture*          scene_light[4][SCENE_MAX];
	/* the bricked layout's light volumes: one atlas, one dispatch */
	AeronTexture*          light_atlas;
	AeronBuffer*           jobs_buffer;
	LightJob               jobs[MAX_JOBS];
	int                    job_count;
	AeronBuffer*           point_lights_buffer;
	SceneDraw              draws[SCENE_MAX];
	int                    draw_count;
	/* FLYBY_INTERP: odd frames built from the frames before and after (A and B, both in the stored atlases: A's
	 * slots first) by volume_game_bricks_mid.comp, into mid_dt (RG8) and mid_fl (R8). Each explosion's bricks have
	 * their own copy of the index layout in mid_index, at index_w * explosion along x. */
	int                    interp, mid_active;
	/* the region game_bake and game_bake_bricks write, the first level they bake, the slots used by all regions */
	int                    region, first_level, slot_total, flame_total, slot_max_w, flame_max_w;
	uint8_t *              region_index[MAX_REGIONS], *region_flame[MAX_REGIONS];
	float                  region_box[MAX_REGIONS][2][3], region_dmax[MAX_REGIONS], region_glow[MAX_REGIONS];
	/* the tables' textures for every explosion (TABLE_BLOCKS), and the block game_prepare writes */
	AeronTexture *         tables_atlas, *lut_atlas;
	int                    table_block;
	/* per explosion of a scene: what it shows (SHOW_STORED, or its frame between two stored frames) */
	int                    show[SCENE_MAX];
	const char*            flow_dir;
	AeronComputePipeline*  mid_pipe;
	AeronTexture *         velocity, *mid_dt, *mid_fl, *mid_index, *mid_flame_index;
	AeronBuffer*           mid_buffer;
	uint8_t *              mid_index_data, *mid_flame_index_data, *vel_data;
	/* the velocity (A to B, texture coordinates), vel_n^3 x 3 floats, u fastest */
	float*                 vel;
	int                    vel_n;
	float                  vel_scale, mid_s, dmax_a, dmax_b, dmax_mid, glow_scale_a, glow_scale_b;
	float                  box_a[2][3], box_b[2][3];
	/* per stored frame of explosion 0's pair (regions 0 and 1) and level, per brick (texture order): the box of its
	 * voxels with density, then of its
	 * voxels with flames, in voxels inside the brick (lo u, v, w, then hi), lo 255 for none */
	uint8_t*               boxes[2][MID_LEVELS];
	MidBrick               mid_bricks[MID_MAX_BRICKS];
	int                    mid_count, mid_slots, mid_flame_slots;
	MidUniforms            mu;
	double                 mid_plan_ms, mid_bake_ms;
	/* FLYBY_RENDER_SCENE: the frame's image, drawn from a scene (game_run_scenes) */
	uint16_t*              render_pixels;
	/* per level, the bricks of the built frame (mid_bake) */
	uint8_t*               mid_plan[MID_LEVELS];
	/* frames A and B before BC, per level (numpy order, z fastest): density and flames, 8 bits each, from
	 * level_voxels[L] on; for mid_bake's exact densest points */
	uint8_t*               stored8[2];
	size_t                 level_voxels[MID_LEVELS];
	/* mid_build: the build pass runs, on the first mid_part bricks; for scenes, draws_a and jobs_a show frame A */
	int                    mid_build, mid_part, job_count_a;
	SceneDraw              draws_a[SCENE_MAX];
	/* FLYBY_INTERP_MODE: 0 build every frame between two stored frames, 1 cross-fade them in the march
	 * (volume_game_bricks_fade.frag), 2 cross-fade the explosions narrower than fade_below of the screen; fade_w: A's and
	 * B's weights, s; screen_fraction: game_prepare's explosion width over the screen's; fade_single, fu: the fly-by's
	 * explosion cross-faded */
	int                    interp_mode, fade_single;
	float                  fade_below, fade_w[3], screen_fraction;
	FadeUniforms           fu;
	AeronShader*           fade_fs;
	AeronGraphicsPipeline *fade_pipe, *scene_fade_pipe;
	LightJob               jobs_a[MAX_JOBS];
	float                  box_mid[2][3];
} Game;

/* FLYBY_SLOT_ORDER=raster (see slot_place) */
static int g_slot_raster;

static int create_game(Game* g, AeronShader* vs, AeronSampler* linear, AeronSampler* point, AeronRenderTarget* output, int ow, int oh,
					   float scale) {
	memset(g, 0, sizeof *g);
	g->ow = ow;
	g->oh = oh;
	g->iw = (int)(ow * scale + 0.5f);
	g->ih = (int)(oh * scale + 0.5f);
	g->linear = linear;
	g->point  = point;
	g->output = output;
	g->fs     = Aeron_CreateShader(&(AeronShaderDesc) { .name = "volume_game.frag", .stage = AERON_SHADER_STAGE_FRAGMENT,
														.sampler_count = 5, .uniform_buffer_count = 1 });
	g->up_fs  = Aeron_CreateShader(&(AeronShaderDesc) { .name = "volume_bench_upsample.frag", .stage = AERON_SHADER_STAGE_FRAGMENT,
														.sampler_count = 1, .uniform_buffer_count = 1 });
	if (!g->fs || !g->up_fs)
		return 0;
	g->pipe       = Aeron_CreateGraphicsPipeline(&(AeronGraphicsPipelineDesc) {
			  .vertex_shader = vs, .fragment_shader = g->fs, .primitive_type = AERON_PRIMITIVE_TRIANGLES,
			  .cull_mode = AERON_CULL_NONE, .color_format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT });
	g->up_pipe    = Aeron_CreateGraphicsPipeline(&(AeronGraphicsPipelineDesc) {
			   .vertex_shader = vs, .fragment_shader = g->up_fs, .primitive_type = AERON_PRIMITIVE_TRIANGLES,
			   .cull_mode = AERON_CULL_NONE, .color_format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT });
	g->light_pipe = Aeron_CreateComputePipeline(&(AeronComputePipelineDesc) {
		.name = "volume_game_light.comp", .sampler_count = 2, .readwrite_storage_texture_count = 1, .uniform_buffer_count = 1,
		.thread_count_x = 8, .thread_count_y = 8, .thread_count_z = 1 });
	g->trilinear  = Aeron_CreateSampler(&(AeronSamplerDesc) { .min_filter = AERON_FILTER_LINEAR, .mag_filter = AERON_FILTER_LINEAR,
															  .mip_filter = AERON_FILTER_LINEAR, .address_u = AERON_ADDRESS_CLAMP_TO_EDGE,
															  .address_v = AERON_ADDRESS_CLAMP_TO_EDGE,
															  .address_w = AERON_ADDRESS_CLAMP_TO_EDGE, .max_lod = 16.0f });
	g->tables     = Aeron_CreateTexture(&(AeronTextureDesc) { .width = 16, .height = 24, .mip_count = 1,
															  .format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT,
															  .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
															  .debug_name = "game tables" });
	g->lut        = Aeron_CreateTexture(&(AeronTextureDesc) { .width = LUT_TAU, .height = LUT_COS, .mip_count = 1,
															  .format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT,
															  .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
															  .debug_name = "game light table" });
	/* light volumes of 128^3, 64^3, 32^3 and 16^3 */
	for (int r = 0; r < 4; ++r) {
		int res     = 128 >> r;
		g->light[r] = Aeron_CreateTexture(&(AeronTextureDesc) { .width = res, .height = res, .depth = res, .mip_count = 1,
																.format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT,
																.usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_COMPUTE_STORAGE_WRITE,
																.debug_name = "game light volume" });
		if (!g->light[r])
			return 0;
	}
	g_slot_raster      = getenv("FLYBY_SLOT_ORDER") && !strcmp(getenv("FLYBY_SLOT_ORDER"), "raster");
	const char* layout = getenv("FLYBY_LAYOUT");
	g->bricks          = layout && !strcmp(layout, "bricks");
	if (g->bricks) {
		g->bricks_fs         = Aeron_CreateShader(&(AeronShaderDesc) { .name = "volume_game_bricks.frag", .stage = AERON_SHADER_STAGE_FRAGMENT,
																	   .sampler_count = 8, .uniform_buffer_count = 1 });
		g->bricks_pipe       = g->bricks_fs ? Aeron_CreateGraphicsPipeline(&(AeronGraphicsPipelineDesc) {
													  .vertex_shader = vs, .fragment_shader = g->bricks_fs, .primitive_type = AERON_PRIMITIVE_TRIANGLES,
													  .cull_mode = AERON_CULL_NONE, .color_format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT })
												: NULL;
		g->bricks_light_pipe = Aeron_CreateComputePipeline(&(AeronComputePipelineDesc) {
			.name = "volume_game_bricks_light.comp", .sampler_count = 8, .readonly_storage_buffer_count = 2,
			.readwrite_storage_texture_count = 1, .uniform_buffer_count = 1,
			.thread_count_x = 8, .thread_count_y = 8, .thread_count_z = 1 });
		g->atlas_dt          = Aeron_CreateTexture(&(AeronTextureDesc) { .width = ATLAS_TEXELS, .height = ATLAS_TEXELS, .depth = STORED_DEPTH,
																		 .mip_count = 1, .format = AERON_TEXTURE_FORMAT_BC5_RG_UNORM,
																		 .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																		 .debug_name = "brick atlas density and temperature" });
		g->atlas_fl          = Aeron_CreateTexture(&(AeronTextureDesc) { .width = ATLAS_TEXELS, .height = ATLAS_TEXELS, .depth = STORED_DEPTH,
																		 .mip_count = 1, .format = AERON_TEXTURE_FORMAT_BC4_R_UNORM,
																		 .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																		 .debug_name = "brick atlas flames" });
		g->atlas_d4          = Aeron_CreateTexture(&(AeronTextureDesc) { .width = ATLAS_TEXELS, .height = ATLAS_TEXELS, .depth = STORED_DEPTH,
																		 .mip_count = 1, .format = AERON_TEXTURE_FORMAT_BC4_R_UNORM,
																		 .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																		 .debug_name = "brick atlas density alone" });
		const size_t texels  = (size_t)ATLAS_TEXELS * ATLAS_TEXELS * STORED_DEPTH;
		g->atlas_d4_bc       = malloc(texels / 2);
		g->atlas_dt8         = calloc(texels * 2, 1);
		g->atlas_fl8         = calloc(texels, 1);
		g->atlas_dt_bc       = malloc(texels);
		g->atlas_fl_bc       = malloc(texels / 2);
		g->light_atlas = Aeron_CreateTexture(&(AeronTextureDesc) { .width = LIGHT_ATLAS_SIZE, .height = LIGHT_ATLAS_SIZE,
																	.depth = LIGHT_ATLAS_DEPTH, .mip_count = 1,
																	.format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT,
																	.usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_COMPUTE_STORAGE_WRITE,
																	.debug_name = "light atlas" });
		g->jobs_buffer = Aeron_CreateBuffer(&(AeronBufferDesc) { .size = sizeof g->jobs, .usage = AERON_BUFFER_USAGE_COMPUTE_STORAGE_READ,
																  .memory_usage = AERON_MEMORY_USAGE_GPU_ONLY, .debug_name = "light jobs" });
		g->tables_atlas = Aeron_CreateTexture(&(AeronTextureDesc) { .width = 16, .height = 24 * TABLE_BLOCKS, .mip_count = 1,
																	 .format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT,
																	 .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																	 .debug_name = "every explosion's tables" });
		g->lut_atlas    = Aeron_CreateTexture(&(AeronTextureDesc) { .width = LUT_TAU, .height = LUT_COS * TABLE_BLOCKS, .mip_count = 1,
																	 .format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT,
																	 .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																	 .debug_name = "every explosion's light table" });
		g->point_lights_buffer = Aeron_CreateBuffer(&(AeronBufferDesc) {
			.size = sizeof(PointLightGPU) * MAX_JOBS * POINT_LIGHTS_PER_JOB, .usage = AERON_BUFFER_USAGE_COMPUTE_STORAGE_READ,
			.memory_usage = AERON_MEMORY_USAGE_GPU_ONLY, .debug_name = "point lights" });
		if (!g->tables_atlas || !g->lut_atlas || !g->point_lights_buffer)
			return 0;
		if (!g->bricks_pipe || !g->bricks_light_pipe || !g->atlas_dt || !g->atlas_fl || !g->atlas_d4 || !g->atlas_d4_bc || !g->atlas_dt8 || !g->atlas_fl8 ||
			!g->atlas_dt_bc || !g->atlas_fl_bc || !g->light_atlas || !g->jobs_buffer)
			return 0;
		/* FLYBY_INTERP=<dir>: odd frames built from their neighbours, moved along the flow in <dir>
		 * (flow_estimate.py's flow_fAAA_{x,y,z}.npy), or FLYBY_INTERP=zero: no motion, a cross-fade */
		const char* interp = getenv("FLYBY_INTERP");
		if (interp && *interp) {
			g->interp   = 1;
			g->flow_dir = strcmp(interp, "zero") ? interp : NULL;
			/* FLYBY_INTERP_MODE=build (the default), fade, or auto: cross-fade the explosions narrower than FLYBY_FADE_BELOW
			 * of the screen (0.25 by default), build the others */
			const char* mode = getenv("FLYBY_INTERP_MODE");
			g->interp_mode   = mode && !strcmp(mode, "fade") ? 1 : mode && !strcmp(mode, "auto") ? 2 : 0;
			g->fade_below    = getenv("FLYBY_FADE_BELOW") ? (float)atof(getenv("FLYBY_FADE_BELOW")) : 0.25f;
			g->fade_fs       = Aeron_CreateShader(&(AeronShaderDesc) { .name = "volume_game_bricks_fade.frag", .stage = AERON_SHADER_STAGE_FRAGMENT,
																	   .sampler_count = 9, .uniform_buffer_count = 1 });
			if (!g->fade_fs)
				return 0;
			g->fade_pipe       = Aeron_CreateGraphicsPipeline(&(AeronGraphicsPipelineDesc) {
					  .vertex_shader = vs, .fragment_shader = g->fade_fs, .primitive_type = AERON_PRIMITIVE_TRIANGLES,
					  .cull_mode = AERON_CULL_NONE, .color_format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT });
			g->scene_fade_pipe = Aeron_CreateGraphicsPipeline(&(AeronGraphicsPipelineDesc) {
				.vertex_shader = vs, .fragment_shader = g->fade_fs, .primitive_type = AERON_PRIMITIVE_TRIANGLES, .cull_mode = AERON_CULL_NONE,
				.color_format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT,
				.blend = { .enabled = 1, .src_color = AERON_BLEND_ONE, .dst_color = AERON_BLEND_ONE_MINUS_SRC_ALPHA, .color_op = AERON_BLEND_OP_ADD,
						   .src_alpha = AERON_BLEND_ONE, .dst_alpha = AERON_BLEND_ONE_MINUS_SRC_ALPHA, .alpha_op = AERON_BLEND_OP_ADD } });
			if (!g->fade_pipe || !g->scene_fade_pipe)
				return 0;
			const uint32_t storage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_COMPUTE_STORAGE_WRITE;
			if (!Aeron_TextureFormatSupported(AERON_TEXTURE_FORMAT_R8G8_UNORM, storage) ||
				!Aeron_TextureFormatSupported(AERON_TEXTURE_FORMAT_R8_UNORM, storage)) {
				fprintf(stderr, "RG8 or R8 can't be written by compute shaders here\n");
				return 0;
			}
			g->mid_pipe   = Aeron_CreateComputePipeline(&(AeronComputePipelineDesc) {
				  .name = "volume_game_bricks_mid.comp", .sampler_count = 7, .readonly_storage_buffer_count = 1,
				  .readwrite_storage_texture_count = 2, .uniform_buffer_count = 1, .thread_count_x = 4, .thread_count_y = 4,
				  .thread_count_z = 4 });
			g->mid_dt     = Aeron_CreateTexture(&(AeronTextureDesc) { .width = ATLAS_TEXELS, .height = ATLAS_TEXELS, .depth = MID_ATLAS_SLOTS_W * SLOT,
																	   .mip_count = 1, .format = AERON_TEXTURE_FORMAT_R8G8_UNORM, .usage = storage,
																	   .debug_name = "built frame density and temperature" });
			g->mid_fl     = Aeron_CreateTexture(&(AeronTextureDesc) { .width = ATLAS_TEXELS, .height = ATLAS_TEXELS, .depth = MID_ATLAS_SLOTS_W * SLOT,
																	   .mip_count = 1, .format = AERON_TEXTURE_FORMAT_R8_UNORM, .usage = storage,
																	   .debug_name = "built frame flames" });
			g->mid_buffer = Aeron_CreateBuffer(&(AeronBufferDesc) { .size = sizeof g->mid_bricks, .usage = AERON_BUFFER_USAGE_COMPUTE_STORAGE_READ,
																	 .memory_usage = AERON_MEMORY_USAGE_GPU_ONLY, .debug_name = "built bricks" });
			if (!g->mid_pipe || !g->mid_dt || !g->mid_fl || !g->mid_buffer)
				return 0;
		}
	}
	/* Premultiplied "over", so overlapping explosions blend as in a game. */
	const AeronBlendStateDesc over = { .enabled = 1, .src_color = AERON_BLEND_ONE, .dst_color = AERON_BLEND_ONE_MINUS_SRC_ALPHA,
									   .color_op = AERON_BLEND_OP_ADD, .src_alpha = AERON_BLEND_ONE,
									   .dst_alpha = AERON_BLEND_ONE_MINUS_SRC_ALPHA, .alpha_op = AERON_BLEND_OP_ADD };
	g->scene_pipe        = Aeron_CreateGraphicsPipeline(&(AeronGraphicsPipelineDesc) {
			   .vertex_shader = vs, .fragment_shader = g->fs, .primitive_type = AERON_PRIMITIVE_TRIANGLES,
			   .cull_mode = AERON_CULL_NONE, .color_format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT, .blend = over });
	if (g->bricks)
		g->scene_bricks_pipe = Aeron_CreateGraphicsPipeline(&(AeronGraphicsPipelineDesc) {
			.vertex_shader = vs, .fragment_shader = g->bricks_fs, .primitive_type = AERON_PRIMITIVE_TRIANGLES,
			.cull_mode = AERON_CULL_NONE, .color_format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT, .blend = over });
	if (!g->scene_pipe || (g->bricks && !g->scene_bricks_pipe))
		return 0;
	g->internal = Aeron_CreateRenderTarget(&(AeronRenderTargetDesc) { .width = g->iw, .height = g->ih,
																	  .format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT,
																	  .debug_name = "game explosion" });
	return g->pipe && g->up_pipe && g->light_pipe && g->trilinear && g->tables && g->lut && g->internal;
}

static void destroy_game(Game* g) {
	AeronTexture* textures[] = { g->volume, g->glow, g->distance, g->tables, g->lut, g->light[0], g->light[1], g->light[2], g->light[3] };
	for (size_t i = 0; i < sizeof textures / sizeof textures[0]; ++i)
		Aeron_DestroyTexture(textures[i]);
	Aeron_DestroyRenderTarget(g->internal);
	Aeron_DestroySampler(g->trilinear);
	Aeron_DestroyGraphicsPipeline(g->pipe);
	Aeron_DestroyGraphicsPipeline(g->up_pipe);
	Aeron_DestroyComputePipeline(g->light_pipe);
	Aeron_DestroyShader(g->fs);
	Aeron_DestroyShader(g->up_fs);
	Aeron_DestroyTexture(g->atlas_dt);
	Aeron_DestroyTexture(g->atlas_fl);
	Aeron_DestroyTexture(g->atlas_d4);
	Aeron_DestroyTexture(g->index);
	Aeron_DestroyTexture(g->flame_index);
	Aeron_DestroyTexture(g->light_atlas);
	Aeron_DestroyBuffer(g->jobs_buffer);
	Aeron_DestroyGraphicsPipeline(g->bricks_pipe);
	Aeron_DestroyGraphicsPipeline(g->scene_pipe);
	Aeron_DestroyGraphicsPipeline(g->scene_bricks_pipe);
	for (int r = 0; r < 4; ++r)
		for (int i = 0; i < SCENE_MAX; ++i)
			Aeron_DestroyTexture(g->scene_light[r][i]);
	Aeron_DestroyComputePipeline(g->bricks_light_pipe);
	Aeron_DestroyShader(g->bricks_fs);
	AeronTexture* mid_textures[] = { g->velocity, g->mid_dt, g->mid_fl, g->mid_index, g->mid_flame_index, g->tables_atlas, g->lut_atlas };
	for (size_t i = 0; i < sizeof mid_textures / sizeof mid_textures[0]; ++i)
		Aeron_DestroyTexture(mid_textures[i]);
	Aeron_DestroyBuffer(g->mid_buffer);
	Aeron_DestroyBuffer(g->point_lights_buffer);
	Aeron_DestroyGraphicsPipeline(g->fade_pipe);
	Aeron_DestroyGraphicsPipeline(g->scene_fade_pipe);
	Aeron_DestroyShader(g->fade_fs);
	Aeron_DestroyComputePipeline(g->mid_pipe);
	for (int r = 0; r < MAX_REGIONS; ++r) {
		free(g->region_index[r]);
		free(g->region_flame[r]);
	}
	free(g->mid_index_data);
	free(g->mid_flame_index_data);
	free(g->vel_data);
	free(g->vel);
	for (int k = 0; k < 2; ++k)
		for (int L = 0; L < MID_LEVELS; ++L)
			free(g->boxes[k][L]);
	for (int L = 0; L < MID_LEVELS; ++L)
		free(g->mid_plan[L]);
	free(g->stored8[0]);
	free(g->stored8[1]);
	free(g->index_data);
	free(g->flame_index_data);
	free(g->atlas_dt8);
	free(g->atlas_fl8);
	free(g->atlas_dt_bc);
	free(g->atlas_fl_bc);
	free(g->atlas_d4_bc);
	free(g->vol_data);
	free(g->glow_data);
	free(g->glow_float);
	free(g->dist_data);
}

static int upload_3d(AeronTexture* texture, int mip, int res, int bytes_per_texel, const uint8_t* data) {
	const size_t slice = (size_t)res * res * bytes_per_texel;
	for (int z = 0; z < res; z += 8) {
		int depth = res - z < 8 ? res - z : 8;
		if (!Aeron_UploadTextureData(&(AeronTextureUploadDesc) { .texture = texture, .mip_level = mip, .width = res, .height = res,
																 .raw_data = data + slice * z, .raw_size = (uint32_t)(slice * depth),
																 .z = z, .depth = depth }))
			return 0;
	}
	return 1;
}

static int upload_3d_box(AeronTexture* texture, int w, int h, int d, int bytes_per_texel, const uint8_t* data) {
	return Aeron_UploadTextureData(&(AeronTextureUploadDesc) { .texture = texture, .width = w, .height = h,
															   .raw_data = data, .raw_size = (uint32_t)((size_t)w * h * d * bytes_per_texel),
															   .z = 0, .depth = d });
}

static int upload_3d_box_x(AeronTexture* texture, int x, int w, int h, int d, int bytes_per_texel, const uint8_t* data) {
	return Aeron_UploadTextureData(&(AeronTextureUploadDesc) { .texture = texture, .x = x, .width = w, .height = h,
															   .raw_data = data, .raw_size = (uint32_t)((size_t)w * h * d * bytes_per_texel),
															   .z = 0, .depth = d });
}

static uint8_t to_unorm8(float x) {
	return (uint8_t)(fminf(fmaxf(x, 0.0f), 1.0f) * 255.0f + 0.5f);
}

/* What the game would bake per frame: the RGBA8 volume with mips, the glow at half size and the brick distance
 * field, from the grids and the frame's glow weights (rgb per blur). Also the box of the density. */
/* ---- FLYBY_PACK: drawing from a volume_bake pack instead of the grids ----
 * The pack's levels are decoded back to the 8-bit levels game_bake makes from the grids (bcdec), and its glow and
 * densest voxel used as they are; the bricks and atlases are then made as from the grids. A check that the pack holds
 * what the drawing needs: the game will place the pack's blocks in its atlases directly. */
static uint8_t*          g_pack_data;
static const PackHeader* g_pack;
static const PackChunk*  g_pack_chunks;
static int               g_pack_frame = -1; /* the frame bake_region is baking from the pack, -1 from the grids */

static int pack_open(const char* path) {
	size_t size = 0;
	g_pack_data = read_file(path, &size);
	if (!g_pack_data || size < sizeof(PackHeader)) {
		fprintf(stderr, "%s: not read\n", path);
		return 0;
	}
	g_pack = (const PackHeader*)g_pack_data;
	/* versions 1 and 2 only: version 3 stores the bricks in the GPU's copy layout, which this program doesn't read */
	if (memcmp(g_pack->magic, "XWAVOL1", 8) || g_pack->version < 1 || g_pack->version > 2 ||
		sizeof(PackHeader) + (size_t)g_pack->chunk_count * sizeof(PackChunk) > size) {
		fprintf(stderr, "%s: not a version 1 or 2 explosion volume\n", path);
		return 0;
	}
	g_pack_chunks = (const PackChunk*)(g_pack_data + sizeof(PackHeader));
	printf("PACK %s: %u frames, %u levels, %u^3, %u chunks\n", path, g_pack->frames, g_pack->levels, g_pack->grid, g_pack->chunk_count);
	return 1;
}

/* A chunk, unpacked (malloc'd), or NULL. */
static uint8_t* pack_chunk(int frame, int level, size_t* size) {
	for (uint32_t c = 0; c < g_pack->chunk_count; ++c) {
		const PackChunk* ch = &g_pack_chunks[c];
		if (ch->frame != frame || ch->level != (level < 0 ? 255 : level))
			continue;
		uint8_t*     out = malloc(ch->size ? ch->size : 1);
		const size_t z   = ZSTD_decompress(out, ch->size, g_pack_data + ch->offset, ch->packed);
		if (ZSTD_isError(z) || z != ch->size) {
			fprintf(stderr, "pack: frame %d level %d: %s\n", frame, level, ZSTD_isError(z) ? ZSTD_getErrorName(z) : "wrong size");
			free(out);
			return NULL;
		}
		*size = ch->size;
		return out;
	}
	fprintf(stderr, "pack: no chunk for frame %d level %d\n", frame, level);
	return NULL;
}

static int pack_frame_info(int frame, FrameInfo* info) {
	size_t   size = 0;
	uint8_t* c    = pack_chunk(frame, -1, &size);
	if (!c || size < sizeof *info) {
		free(c);
		return 0;
	}
	memcpy(info, c, sizeof *info);
	free(c);
	return 1;
}

/* One slot's blocks decoded into the level's voxels (its 10^3 inside, the border dropped): channel `ch` of
 * vol_data (4 bytes per voxel), from BC4 blocks, or channels ch and ch + 1 from BC5 ones. */
static void pack_decode_slot(uint8_t* vol, int m, int bx, int by, int bz, const uint8_t* blocks, int bc5, int ch) {
	for (int w = 0; w < 12; ++w)
		for (int bv = 0; bv < 3; ++bv)
			for (int bu = 0; bu < 3; ++bu) {
				const uint8_t* blk = blocks + ((w * 3 + bv) * 3 + bu) * (bc5 ? 16 : 8);
				uint8_t        tex[32];
				if (bc5)
					bcdec_bc5(blk, tex, 8, 0);
				else
					bcdec_bc4(blk, tex, 4, 0);
				for (int y = 0; y < 4; ++y)
					for (int x = 0; x < 4; ++x) {
						const int u = bu * 4 + x, v = bv * 4 + y;
						if (u < 1 || u > 10 || v < 1 || v > 10 || w < 1 || w > 10)
							continue;
						const int X = bx * 10 + w - 1, Y = by * 10 + v - 1, Z = bz * 10 + u - 1;
						if (X >= m || Y >= m || Z >= m)
							continue;
						uint8_t* o = vol + (((size_t)X * m + Y) * m + Z) * 4;
						if (bc5)
							o[ch] = tex[(y * 4 + x) * 2], o[ch + 1] = tex[(y * 4 + x) * 2 + 1];
						else
							o[ch] = tex[y * 4 + x];
					}
			}
}

/* game_bake's 8-bit levels and glow, from the pack's frame. */
static int pack_fill(Game* g, int frame, int n) {
	FrameInfo info;
	size_t    size = 0;
	uint8_t*  fc   = pack_chunk(frame, -1, &size);
	const size_t glow_bytes = (size_t)g->glow_size * g->glow_size * g->glow_size * (g_pack->version == 1 ? 4 : 1);
	if (!fc || size < sizeof info + glow_bytes || g->glow_size % 4 || (int)g_pack->grid != n || (int)g_pack->glow_size != g->glow_size ||
		!g->glow_u8 || g->mips > (int)g_pack->levels) {
		fprintf(stderr, "pack: frame %d doesn't match the drawing's grid, glow (FLYBY_GLOW=52u8) or levels\n", frame);
		free(fc);
		return 0;
	}
	memcpy(&info, fc, sizeof info);
	const int h = g->glow_size;
	if (g_pack->version == 1) /* RGBA8 */
		memcpy(g->glow_data, fc + sizeof info, (size_t)h * h * h * 4);
	else { /* BC7: the slices along x make an image h wide and h * h tall */
		const uint8_t* blk = fc + sizeof info;
		for (int r = 0; r < h * h; r += 4)
			for (int c = 0; c < h; c += 4, blk += 16)
				bcdec_bc7(blk, g->glow_data + ((size_t)r * h + c) * 4, h * 4);
		for (size_t e = 0; e < (size_t)h * h * h; ++e)
			g->glow_data[e * 4 + 3] = 0;
	}
	g->glow_scale = info.glow_scale;
	free(fc);
	size_t offset = 0;
	int    m      = n;
	for (int L = 0; L < g->mips; ++L) {
		uint8_t* vol = g->vol_data + offset;
		memset(vol, 0, (size_t)m * m * m * 4);
		uint8_t* lc = pack_chunk(frame, L, &size);
		if (!lc)
			return 0;
		uint32_t head[4];
		memcpy(head, lc, sizeof head);
		const uint32_t count = head[0], flames = head[1];
		const uint8_t* rec    = lc + sizeof head;
		const uint8_t* blocks = rec + (size_t)count * 8;
		const size_t   bsize  = L == 0 ? 8 : 16;
		const uint8_t* fblk   = blocks + (size_t)count * PACK_BLOCKS_PER_SLOT * bsize;
		uint32_t       fi     = 0;
		for (uint32_t i = 0; i < count; ++i) {
			const uint8_t* r = rec + (size_t)i * 8;
			pack_decode_slot(vol, m, r[0], r[1], r[2], blocks + (size_t)i * PACK_BLOCKS_PER_SLOT * bsize, L > 0, 0);
			if (r[4] && fi < flames)
				pack_decode_slot(vol, m, r[0], r[1], r[2], fblk + (size_t)(fi++) * PACK_BLOCKS_PER_SLOT * 8, 0, 2);
		}
		free(lc);
		offset += (size_t)m * m * m * 4;
		m /= 2;
	}
	return 1;
}

static int game_bake(Game* g, float* const grid[], int n, float density_max, const float glow_weights[GLOWS][4]) {
	const size_t count = (size_t)n * n * n;
	if (!g->volume) {
		g->n    = n;
		g->nb   = n / BRICK_VOXELS;
		size_t total = 0;
		for (int m = n; m >= 13; m /= 2) {
			total += (size_t)m * m * m * 4;
			g->mips++;
			if (m % 2)
				break;
		}
		g->vol_data  = malloc(total);
		const char* glow_mode = getenv("FLYBY_GLOW") ? getenv("FLYBY_GLOW") : "52u8";
		g->glow_factor        = glow_mode && !strncmp(glow_mode, "26", 2) ? 8 : glow_mode && !strncmp(glow_mode, "52", 2) ? 4 : 2;
		g->glow_u8            = glow_mode && strstr(glow_mode, "u8") != NULL;
		g->glow_size          = n / g->glow_factor;
		g->glow_data          = malloc((size_t)g->glow_size * g->glow_size * g->glow_size * 8);
		g->glow_float         = malloc((size_t)g->glow_size * g->glow_size * g->glow_size * 3 * sizeof(float));
		g->dist_data = malloc((size_t)g->nb * g->nb * g->nb);
		g->volume    = Aeron_CreateTexture(&(AeronTextureDesc) { .width = n, .height = n, .depth = n, .mip_count = g->mips,
																 .format = AERON_TEXTURE_FORMAT_RGBA8_UNORM,
																 .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																 .debug_name = "game volume" });
		/* with bricks, every stored frame's glow in one atlas, tile `region` each */
		const int tiles = g->bricks ? GLOW_TILES : 1;
		g->glow      = Aeron_CreateTexture(&(AeronTextureDesc) { .width = g->glow_size * tiles, .height = g->glow_size, .depth = g->glow_size * tiles,
																 .mip_count = 1,
																 .format = g->glow_u8 ? AERON_TEXTURE_FORMAT_RGBA8_UNORM : AERON_TEXTURE_FORMAT_RGBA16_FLOAT,
																 .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																 .debug_name = "game glow" });
		g->distance  = Aeron_CreateTexture(&(AeronTextureDesc) { .width = g->nb, .height = g->nb, .depth = g->nb, .mip_count = 1,
																 .format = AERON_TEXTURE_FORMAT_R8_UNORM,
																 .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																 .debug_name = "game brick distance" });
		if (!g->vol_data || !g->glow_data || !g->glow_float || !g->dist_data || !g->volume || !g->glow || !g->distance || n % BRICK_VOXELS)
			return 0;
	}
	if (n != g->n)
		return 0;
	/* level 0, then each mip the mean of 8 texels */
	const float tlog = log2f(1.0f + g_temp_top / g_temp_offset);
	int         lo[3] = { n, n, n }, hi[3] = { -1, -1, -1 };
	/* FLYBY_PACK: every level and the glow from the pack's frame instead (pack_fill), the box from its level 0 */
	if (g_pack_frame >= 0) {
		if (!pack_fill(g, g_pack_frame, n))
			return 0;
		for (size_t i = 0; i < count; ++i)
			if (g->vol_data[i * 4] > 1) {
				int c[3] = { (int)(i / ((size_t)n * n)), (int)(i / n % n), (int)(i % n) };
				for (int a = 0; a < 3; ++a) {
					lo[a] = c[a] < lo[a] ? c[a] : lo[a];
					hi[a] = c[a] > hi[a] ? c[a] : hi[a];
				}
			}
	}
	for (size_t i = 0; i < count && g_pack_frame < 0; ++i) {
		float d               = grid[G_DENSITY][i] / density_max;
		g->vol_data[i * 4]     = to_unorm8(d);
		g->vol_data[i * 4 + 1] = to_unorm8(log2f(1.0f + fmaxf(grid[G_TEMPERATURE][i], 0.0f) / g_temp_offset) / tlog);
		g->vol_data[i * 4 + 2] = to_unorm8(grid[G_FLAMES][i] / g_flames_top);
		g->vol_data[i * 4 + 3] = 0;
		if (d > 1.0f / 255.0f) {
			int c[3] = { (int)(i / ((size_t)n * n)), (int)(i / n % n), (int)(i % n) };
			for (int a = 0; a < 3; ++a) {
				lo[a] = c[a] < lo[a] ? c[a] : lo[a];
				hi[a] = c[a] > hi[a] ? c[a] : hi[a];
			}
		}
	}
	if (hi[0] < 0)
		return 0;
	/* the box in texture coordinates (u = numpy z, v = y, w = x), one voxel of margin */
	for (int a = 0; a < 3; ++a) {
		g->box_min[2 - a] = fmaxf(0.0f, (float)(lo[a] - 1) / n);
		g->box_max[2 - a] = fminf(1.0f, (float)(hi[a] + 2) / n);
	}
	size_t offset = 0;
	int    m      = n;
	/* FLYBY_TEMP_WEIGHTED=1: each coarser level's temperature is the mean weighted by the density, so the cold voxels
	 * next to the smoke, which the march never reads, don't cool it (a plain mean cools the smoke by about 2 of the
	 * tables' 16 temperature steps). FLYBY_TEMP_WEIGHTED=2: the mean over the voxels with smoke (stored density not 0),
	 * each counted equally, since weighting by the density gives thin smoke the dense smoke's higher temperature. */
	const int temp_weighted = getenv("FLYBY_TEMP_WEIGHTED") ? atoi(getenv("FLYBY_TEMP_WEIGHTED")) : 0;
	for (int level = 1; level < g->mips && g_pack_frame < 0; ++level) {
		const uint8_t* src  = g->vol_data + offset;
		uint8_t*       dst  = g->vol_data + offset + (size_t)m * m * m * 4;
		int            half = m / 2;
		for (int x = 0; x < half; ++x)
			for (int y = 0; y < half; ++y)
				for (int z = 0; z < half; ++z)
					for (int c = 0; c < 4; ++c) {
						int sum = 0, wsum = 0, wtotal = 0;
						for (int k = 0; k < 8; ++k) {
							const size_t s = ((((size_t)(2 * x + (k >> 2)) * m + 2 * y + ((k >> 1) & 1)) * m) + 2 * z + (k & 1)) * 4;
							sum += src[s + c];
							const int w = temp_weighted == 2 ? (src[s] > 0) : src[s];
							wsum += w * src[s + c];
							wtotal += w;
						}
						dst[(((size_t)x * half + y) * half + z) * 4 + c] =
							c == 1 && temp_weighted && wtotal > 0 ? (uint8_t)((wsum + wtotal / 2) / wtotal) : (uint8_t)((sum + 4) / 8);
					}
		/* the coarser level's temperature solved in the bake, before the levels below are made from it */
		if (level == 1 && g->temp_l1 && g->temp_l1_n == half)
			for (size_t i = 0; i < (size_t)half * half * half; ++i)
				dst[i * 4 + 1] = to_unorm8(g->temp_l1[i]);
		offset += (size_t)m * m * m * 4;
		m = half;
	}
	/* the glow: the three blurs with the frame's weights, the mean of glow_factor^3 voxels */
	const int h = g->glow_size, fct = g->glow_factor;
	float     glow_max = 0.0f;
	for (int x = 0; x < h && g_pack_frame < 0; ++x)
		for (int y = 0; y < h; ++y)
			for (int z = 0; z < h; ++z) {
				float rgb[3] = { 0, 0, 0 };
				for (int a = 0; a < fct; ++a)
					for (int b2 = 0; b2 < fct; ++b2)
						for (int c2 = 0; c2 < fct; ++c2) {
							size_t i = ((size_t)(fct * x + a) * n + fct * y + b2) * n + fct * z + c2;
							for (int b = 0; b < GLOWS; ++b)
								for (int c = 0; c < 3; ++c)
									rgb[c] += grid[G_GLOW0 + b][i] * glow_weights[b][c];
						}
				float* t = g->glow_float + (((size_t)x * h + y) * h + z) * 3;
				for (int c = 0; c < 3; ++c) {
					t[c]     = rgb[c] / (float)(fct * fct * fct);
					glow_max = fmaxf(glow_max, t[c]);
				}
			}
	if (g_pack_frame < 0)
		g->glow_scale = g->glow_u8 ? (glow_max > 0.0f ? glow_max : 1.0f) : 1.0f;
	for (size_t i = 0; i < (size_t)h * h * h && g_pack_frame < 0; ++i)
		for (int c = 0; c < 4; ++c) {
			float v = c < 3 ? g->glow_float[i * 3 + c] : 0.0f;
			if (g->glow_u8)
				g->glow_data[i * 4 + c] = to_unorm8(v / g->glow_scale);
			else
				((uint16_t*)g->glow_data)[i * 4 + c] = float_to_half(v);
		}
	/* FLYBY_DUMP_LEVELS=file: the 8-bit levels as baked (a test, to compare the grid and pack paths) */
	if (getenv("FLYBY_DUMP_LEVELS")) {
		FILE* df = fopen(getenv("FLYBY_DUMP_LEVELS"), "wb");
		if (df) {
			size_t total = 0;
			for (int L = 0, mm = n; L < g->mips; ++L, mm /= 2)
				total += (size_t)mm * mm * mm * 4;
			fwrite(g->vol_data, 1, total, df);
			fwrite(g->glow_data, 1, (size_t)h * h * h * 4, df);
			fclose(df);
		}
	}
	/* the brick distance field, as volbench_data2.py: occupied bricks grown by one, then the Chebyshev distance */
	const int nb = g->nb;
	uint8_t*  occ = calloc((size_t)nb * nb * nb, 1);
	uint8_t*  cur = calloc((size_t)nb * nb * nb, 1);
	if (!occ || !cur) {
		free(occ);
		free(cur);
		return 0;
	}
	for (size_t i = 0; i < count; ++i)
		if (g->vol_data[i * 4] > 0 && (grid ? grid[G_DENSITY][i] / density_max > 1.0f / 255.0f : g->vol_data[i * 4] > 1)) {
			int x = (int)(i / ((size_t)n * n)) / BRICK_VOXELS, y = (int)(i / n % n) / BRICK_VOXELS, z = (int)(i % n) / BRICK_VOXELS;
			occ[((size_t)x * nb + y) * nb + z] = 1;
		}
	for (int pass = 0; pass < 255; ++pass) {
		/* pass 0 grows the occupied bricks by one; pass r > 0 marks the bricks at distance r */
		int any_left = 0;
		memcpy(cur, occ, (size_t)nb * nb * nb);
		for (int x = 0; x < nb; ++x)
			for (int y = 0; y < nb; ++y)
				for (int z = 0; z < nb; ++z) {
					size_t i = ((size_t)x * nb + y) * nb + z;
					if (cur[i])
						continue;
					for (int dx = -1; dx <= 1 && !occ[i]; ++dx)
						for (int dy = -1; dy <= 1 && !occ[i]; ++dy)
							for (int dz = -1; dz <= 1 && !occ[i]; ++dz) {
								int a = x + dx, b = y + dy, c = z + dz;
								if (a >= 0 && b >= 0 && c >= 0 && a < nb && b < nb && c < nb && cur[((size_t)a * nb + b) * nb + c])
									occ[i] = (uint8_t)(pass + 1);
							}
					any_left |= !occ[i];
				}
		if (!any_left)
			break;
	}
	/* occ: 1 for the occupied bricks and the ring around them (pass 0), k for the ring k bricks away; the distance
	 * is 0 for the grown bricks, then one more per ring */
	for (size_t i = 0; i < (size_t)nb * nb * nb; ++i)
		g->dist_data[i] = occ[i] == 0 ? 255 : (uint8_t)(occ[i] - 1);
	free(occ);
	free(cur);
	offset = 0;
	m      = n;
	int ok = 1;
	for (int level = 0; level < g->mips && ok; ++level) {
		ok = upload_3d(g->volume, level, m, 4, g->vol_data + offset);
		offset += (size_t)m * m * m * 4;
		m /= 2;
	}
	if (ok && g->bricks) {
		/* this region's tile of the glow atlas */
		const int bpt = g->glow_u8 ? 4 : 8, tx = g->region % GLOW_TILES, tz = g->region / GLOW_TILES;
		ok = Aeron_UploadTextureData(&(AeronTextureUploadDesc) { .texture = g->glow, .x = tx * h, .width = h, .height = h, .raw_data = g->glow_data,
																  .raw_size = (uint32_t)((size_t)h * h * h * bpt), .z = tz * h, .depth = h });
		return ok && upload_3d(g->distance, 0, nb, 1, g->dist_data);
	}
	return ok && upload_3d(g->glow, 0, h, g->glow_u8 ? 4 : 8, g->glow_data) &&
		   upload_3d(g->distance, 0, nb, 1, g->dist_data);
}


/* One BC4 block from 16 values (rows of 4): both modes (8 levels between the endpoints, or 6 levels plus exact 0
 * and 255), keeping the one with the smaller error, as volume_bc.py. */
static void bc4_block(const uint8_t v[16], uint8_t out[8]) {
	int lo = 255, hi = 0, ilo = 255, ihi = 0;
	for (int i = 0; i < 16; ++i) {
		lo = v[i] < lo ? v[i] : lo;
		hi = v[i] > hi ? v[i] : hi;
		if (v[i] > 0 && v[i] < 255) {
			ilo = v[i] < ilo ? v[i] : ilo;
			ihi = v[i] > ihi ? v[i] : ihi;
		}
	}
	uint8_t best[16] = { 0 }, idx[16];
	long    best_err = -1;
	int     best_r0 = 0, best_r1 = 0;
	for (int mode = 0; mode < 2; ++mode) {
		float pal[8];
		int   r0, r1;
		if (mode == 0) {
			if (hi <= lo)
				continue;
			/* r0 > r1: 8 levels */
			r0 = hi;
			r1 = lo;
			pal[0] = (float)r0;
			pal[1] = (float)r1;
			for (int i = 2; i < 8; ++i)
				pal[i] = ((8 - i) * r0 + (i - 1) * r1) / 7.0f;
		} else {
			/* r0 <= r1: 6 levels, then 0 and 255 */
			r0 = ilo <= ihi ? ilo : 0;
			r1 = ilo <= ihi ? ihi : 0;
			pal[0] = (float)r0;
			pal[1] = (float)r1;
			for (int i = 2; i < 6; ++i)
				pal[i] = ((6 - i) * r0 + (i - 1) * r1) / 5.0f;
			pal[6] = 0.0f;
			pal[7] = 255.0f;
		}
		long err = 0;
		for (int i = 0; i < 16; ++i) {
			float bd = 1e9f;
			for (int k = 0; k < 8; ++k) {
				float d = fabsf(pal[k] - v[i]);
				if (d < bd) {
					bd     = d;
					idx[i] = (uint8_t)k;
				}
			}
			err += (long)(bd * bd + 0.5f);
		}
		if (best_err < 0 || err < best_err) {
			best_err = err;
			best_r0  = r0;
			best_r1  = r1;
			memcpy(best, idx, 16);
		}
	}
	uint64_t bits = 0;
	for (int i = 0; i < 16; ++i)
		bits |= (uint64_t)best[i] << (3 * i);
	out[0] = (uint8_t)best_r0;
	out[1] = (uint8_t)best_r1;
	for (int i = 0; i < 6; ++i)
		out[2 + i] = (uint8_t)(bits >> (8 * i));
}

/* BC4 (channels = 1) or BC5 (2) of `slices` slices of a size^3 texture of interleaved 8-bit channels. */
static void bc_encode(const uint8_t* src, int channels, int size, int slices, uint8_t* dst) {
	const int blocks = size / 4;
	for (int z = 0; z < slices; ++z)
		for (int by = 0; by < blocks; ++by)
			for (int bx = 0; bx < blocks; ++bx) {
				uint8_t* out = dst + (((size_t)z * blocks + by) * blocks + bx) * 8 * channels;
				for (int c = 0; c < channels; ++c) {
					uint8_t v[16];
					for (int y = 0; y < 4; ++y)
						for (int x = 0; x < 4; ++x)
							v[y * 4 + x] = src[((((size_t)z * size) + by * 4 + y) * size + bx * 4 + x) * channels + c];
					bc4_block(v, out + 8 * c);
				}
			}
}

static int upload_bc(AeronTexture* texture, int size, int slices, int block_bytes, const uint8_t* data) {
	const size_t slice = (size_t)(size / 4) * (size / 4) * block_bytes;
	for (int z = 0; z < slices; z += 8) {
		int depth = slices - z < 8 ? slices - z : 8;
		if (!Aeron_UploadTextureData(&(AeronTextureUploadDesc) { .texture = texture, .width = size, .height = size,
																 .raw_data = data + slice * z, .raw_size = (uint32_t)(slice * depth),
																 .z = z, .depth = depth }))
			return 0;
	}
	return 1;
}


/* The march's mapping from texture coordinates to the light atlas, for a light volume of res cells whose block starts at
 * texel `offset`: lc = dot(p - centre, axis / size) + 0.5 in 0..1 across the density's box, then the texel
 * offset + 0.5 + lc (res - 1), so the box's faces land on the centres of the block's outer cells. Folded into three
 * rows and a constant, so a step costs three dot products. u holds the light volume's centre and axes / size. */
static void bricks_light_map(BrickUniforms* bu, const GameUniforms* u, const float offset[3], float res) {
	const float  scale[3] = { 1.0f / LIGHT_ATLAS_SIZE, 1.0f / LIGHT_ATLAS_SIZE, 1.0f / LIGHT_ATLAS_DEPTH };
	const float* axes[3]  = { u->light_x, u->light_y, u->light_z };
	float*       rows[3]  = { bu->light_x, bu->light_y, bu->light_z };
	for (int i = 0; i < 3; ++i) {
		float dot_centre = 0.0f;
		for (int a = 0; a < 3; ++a) {
			rows[i][a] = axes[i][a] * (res - 1.0f) * scale[i];
			dot_centre += u->light_centre[a] * rows[i][a];
		}
		rows[i][3]          = 0.0f;
		bu->light_origin[i] = scale[i] * (offset[i] + 0.5f * res) - dot_centre;
	}
	bu->light_origin[3] = 0.0f;
}

/* Where bricks go in the atlases (FLYBY_SLOT_ORDER). By default, bricks that are neighbours in space stay close in
 * memory, so rays crossing them read nearby texels: each level's bricks are taken along a Morton curve (z-order:
 * the bits of u, v, w interleaved), and consecutive slots follow a Morton curve through the atlas, inside blocks of
 * 4 x 4 x 4 slots. FLYBY_SLOT_ORDER=raster: bricks in raster order, slots row by row. */
/* The bits of x, y, z interleaved: x in bit 0, y in bit 1, z in bit 2, and so on. */
static uint32_t morton3(uint32_t x, uint32_t y, uint32_t z) {
	uint32_t code = 0;
	for (int b = 0; b < 10; ++b)
		code |= ((x >> b) & 1u) << (3 * b) | ((y >> b) & 1u) << (3 * b + 1) | ((z >> b) & 1u) << (3 * b + 2);
	return code;
}

/* Slot `slot`'s position in an atlas of ATLAS_SLOTS x ATLAS_SLOTS x depth slots. */
static void slot_place(int slot, int out[3]) {
	const int A = ATLAS_SLOTS;
	if (g_slot_raster) {
		out[0] = slot % A;
		out[1] = slot / A % A;
		out[2] = slot / (A * A);
		return;
	}
	const int block = slot / 64, k = slot % 64, per_row = A / 4;
	const int base[3] = { block % per_row * 4, block / per_row % per_row * 4, block / (per_row * per_row) * 4 };
	for (int a = 0; a < 3; ++a)
		out[a] = base[a] + ((k >> a) & 1) + ((k >> (a + 3)) & 1) * 2;
}

/* The slots an atlas of ATLAS_SLOTS x ATLAS_SLOTS x depth slots holds (whole blocks of 4 deep for the Morton order). */
static int slot_capacity(int depth) {
	return ATLAS_SLOTS * ATLAS_SLOTS * (g_slot_raster ? depth : depth / 4 * 4);
}

static int cmp_code(const void* a, const void* b) {
	const uint64_t x = *(const uint64_t*)a, y = *(const uint64_t*)b;
	return (x > y) - (x < y);
}

/* The order bricks of an nb^3 level are taken in (texture order indices, u fastest): Morton, or raster. Kept per nb. */
static const int* brick_order(int nb) {
	static int* orders[64];
	if (nb <= 0 || nb >= 64)
		return NULL;
	if (!orders[nb]) {
		const int count = nb * nb * nb;
		uint64_t* keyed = malloc(sizeof *keyed * count);
		orders[nb]      = malloc(sizeof(int) * count);
		if (!keyed || !orders[nb]) {
			free(keyed);
			free(orders[nb]);
			orders[nb] = NULL;
			return NULL;
		}
		for (int i = 0; i < count; ++i) {
			const int u = i % nb, v = i / nb % nb, w = i / (nb * nb);
			keyed[i]    = (uint64_t)(g_slot_raster ? (uint32_t)i : morton3(u, v, w)) << 32 | (uint32_t)i;
		}
		qsort(keyed, count, sizeof *keyed, cmp_code);
		for (int i = 0; i < count; ++i)
			orders[nb][i] = (int)(keyed[i] & 0xffffffffu);
		free(keyed);
	}
	return orders[nb];
}

/* The Chebyshev distance in bricks from each empty brick of an nb^3 level to the nearest occupied one (occ), 255 past
 * 254; 0 for the occupied bricks. */
static int brick_distances(const uint8_t* occ, int nb, uint8_t* out) {
	uint8_t* dist = malloc((size_t)nb * nb * nb);
	if (!dist)
		return 0;
	for (size_t i = 0; i < (size_t)nb * nb * nb; ++i)
		dist[i] = occ[i] ? 0 : 255;
	for (int r = 1; r < 255; ++r) {
		int changed = 0;
		for (int w = 0; w < nb; ++w)
			for (int v = 0; v < nb; ++v)
				for (int u = 0; u < nb; ++u) {
					size_t i = ((size_t)w * nb + v) * nb + u;
					if (dist[i] != 255)
						continue;
					for (int a = -1; a <= 1 && dist[i] == 255; ++a)
						for (int b = -1; b <= 1 && dist[i] == 255; ++b)
							for (int c = -1; c <= 1 && dist[i] == 255; ++c) {
								int W2 = w + a, V2 = v + b, U2 = u + c;
								if (W2 >= 0 && V2 >= 0 && U2 >= 0 && W2 < nb && V2 < nb && U2 < nb &&
									dist[((size_t)W2 * nb + V2) * nb + U2] == r - 1) {
									dist[i] = (uint8_t)r;
									changed = 1;
								}
							}
				}
		if (!changed)
			break;
	}
	memcpy(out, dist, (size_t)nb * nb * nb);
	free(dist);
	return 1;
}

/* The bricked layout from the dense volume's mip levels (game_bake's vol_data), as region g->region of the stored
 * atlases: per level from g->first_level on, the occupied bricks with a one-voxel border into the 8-bit atlases, after
 * the slots already used (g->slot_total), and the region's index with slots and distances, uploaded at once. The
 * atlases are encoded and uploaded by bricks_upload_atlases, once every region is baked. */
static int game_bake_bricks(Game* g) {
	if (!g->index) {
		g->levels  = g->mips;
		g->index_w = 0;
		for (int L = 0; L < g->levels; ++L) {
			g->level_n[L]      = g->n >> L;
			g->level_nb[L]     = (g->level_n[L] + BRICK - 1) / BRICK;
			g->level_offset[L] = g->index_w;
			g->index_w += g->level_nb[L];
		}
		g->flame_index      = Aeron_CreateTexture(&(AeronTextureDesc) { .width = g->index_w * MAX_REGIONS, .height = g->level_nb[0], .depth = g->level_nb[0],
																		.mip_count = 1, .format = AERON_TEXTURE_FORMAT_RGBA8_UNORM,
																		.usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																		.debug_name = "brick flame index" });
		g->index      = Aeron_CreateTexture(&(AeronTextureDesc) { .width = g->index_w * MAX_REGIONS, .height = g->level_nb[0], .depth = g->level_nb[0],
																  .mip_count = 1, .format = AERON_TEXTURE_FORMAT_RGBA8_UNORM,
																  .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																  .debug_name = "brick index" });
		if (!g->index || !g->flame_index)
			return 0;
		if (g->interp) {
			const AeronTextureDesc mid = { .width = g->index_w * SCENE_MAX, .height = g->level_nb[0], .depth = g->level_nb[0], .mip_count = 1,
										   .format = AERON_TEXTURE_FORMAT_RGBA8_UNORM,
										   .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST, .debug_name = "built brick index" };
			const size_t bytes      = (size_t)g->index_w * g->level_nb[0] * g->level_nb[0] * 4;
			g->mid_index            = Aeron_CreateTexture(&mid);
			g->mid_flame_index      = Aeron_CreateTexture(&mid);
			g->mid_index_data       = malloc(bytes * SCENE_MAX);
			g->mid_flame_index_data = malloc(bytes * SCENE_MAX);
			if (!g->mid_index || !g->mid_flame_index || !g->mid_index_data || !g->mid_flame_index_data)
				return 0;
		}
	}
	const int    region = g->region;
	const size_t bytes  = (size_t)g->index_w * g->level_nb[0] * g->level_nb[0] * 4;
	if (region < 0 || region >= MAX_REGIONS)
		return 0;
	if (!g->region_index[region] && !((g->region_index[region] = malloc(bytes)) && (g->region_flame[region] = malloc(bytes))))
		return 0;
	uint8_t* const index_data       = g->region_index[region];
	uint8_t* const flame_index_data = g->region_flame[region];
	g->index_data                   = g->region_index[0];
	g->flame_index_data             = g->region_flame[0];
	const int nb0 = g->level_nb[0], iw = g->index_w, A = ATLAS_SLOTS, AT = ATLAS_TEXELS, AW = STORED_SLOTS_W;
	memset(index_data, 0, (size_t)iw * nb0 * nb0 * 4);
	memset(flame_index_data, 0, (size_t)iw * nb0 * nb0 * 4);
	const int slot_base = g->slot_total, flame_base = g->flame_total;
	int       flame_slot = flame_base, flame_max_w = 0;
	memset(g->level_slots, 0, sizeof g->level_slots);
	memset(g->level_flame_slots, 0, sizeof g->level_flame_slots);
	int    slot = slot_base, max_w = 0;
	size_t offset = 0;
	for (int L = 0; L < g->levels; ++L) {
		const int      m = g->level_n[L], nb = g->level_nb[L];
		const uint8_t* vol = g->vol_data + offset;
		uint8_t*       occ = calloc((size_t)nb * nb * nb, 1);
		if (!occ)
			return 0;
		if (L < g->first_level) {
			/* not baked: empty, so nothing reads it by mistake */
			for (int w = 0; w < nb; ++w)
				for (int v = 0; v < nb; ++v)
					for (int u = 0; u < nb; ++u)
						index_data[((((size_t)w * nb0 + v) * iw) + g->level_offset[L] + u) * 4 + 3] = 255;
			free(occ);
			offset += (size_t)m * m * m * 4;
			continue;
		}
		if (g->interp && region < 2 && L < MID_LEVELS) {
			/* for building the frame between regions 0 and 1 (explosion 0's pair): the 8-bit density and flames, and the
			 * box of each brick's voxels with density */
			const int k = region;
			if (L == g->first_level) {
				size_t total = 0;
				for (int L2 = 0; L2 < g->levels && L2 < MID_LEVELS; ++L2) {
					g->level_voxels[L2] = total;
					total += (size_t)g->level_n[L2] * g->level_n[L2] * g->level_n[L2];
				}
				if (!g->stored8[k] && !(g->stored8[k] = malloc(total * 2))) {
					free(occ);
					return 0;
				}
			}
			uint8_t* s8 = g->stored8[k] + g->level_voxels[L] * 2;
			for (size_t i = 0; i < (size_t)m * m * m; ++i) {
				s8[i * 2]     = vol[i * 4];
				s8[i * 2 + 1] = vol[i * 4 + 2];
			}
			if (!g->boxes[k][L] && !(g->boxes[k][L] = malloc((size_t)nb * nb * nb * 12))) {
				free(occ);
				return 0;
			}
			uint8_t* boxes = g->boxes[k][L];
			for (size_t i = 0; i < (size_t)nb * nb * nb * 2; ++i) {
				boxes[i * 6] = boxes[i * 6 + 1] = boxes[i * 6 + 2] = 255;
				boxes[i * 6 + 3] = boxes[i * 6 + 4] = boxes[i * 6 + 5] = 0;
			}
			for (int X = 0; X < m; ++X)
				for (int Y = 0; Y < m; ++Y)
					for (int Z = 0; Z < m; ++Z) {
						const uint8_t* t = vol + (((size_t)X * m + Y) * m + Z) * 4;
						const int      c[3] = { Z % BRICK, Y % BRICK, X % BRICK };
						for (int which = 0; which < 2; ++which) {
							if (!t[which ? 2 : 0])
								continue;
							uint8_t* box = boxes + ((((size_t)(X / BRICK) * nb) + Y / BRICK) * nb + Z / BRICK) * 12 + which * 6;
							for (int a = 0; a < 3; ++a) {
								box[a]     = c[a] < box[a] ? (uint8_t)c[a] : box[a];
								box[3 + a] = c[a] > box[3 + a] ? (uint8_t)c[a] : box[3 + a];
							}
						}
					}
		}
		/* bricks in brick_order (texture order indices: u = numpy z, v = y, w = x); a brick is occupied if any voxel of its
		 * stored region is */
		const int* order = brick_order(nb);
		if (!order) {
			free(occ);
			return 0;
		}
		for (int oi = 0; oi < nb * nb * nb; ++oi) {
					const int bu = order[oi] % nb, bv = order[oi] / nb % nb, bw = order[oi] / (nb * nb);
					int     any = 0, flames = 0;
					uint8_t brick_flames[SLOT * SLOT * SLOT], brick_density[SLOT * SLOT * SLOT];
					for (int lw = 0; lw < SLOT && !any; ++lw)
						for (int lv = 0; lv < SLOT && !any; ++lv)
							for (int lu = 0; lu < SLOT && !any; ++lu) {
								int X = bw * BRICK - 1 + lw, Y = bv * BRICK - 1 + lv, Z = bu * BRICK - 1 + lu;
								X = X < 0 ? 0 : X >= m ? m - 1 : X;
								Y = Y < 0 ? 0 : Y >= m ? m - 1 : Y;
								Z = Z < 0 ? 0 : Z >= m ? m - 1 : Z;
								any = vol[(((size_t)X * m + Y) * m + Z) * 4] > 0;
							}
					occ[((size_t)bw * nb + bv) * nb + bu] = (uint8_t)any;
					if (!any)
						continue;
					++g->level_slots[L];
					if (slot >= slot_capacity(AW)) {
						free(occ);
						fprintf(stderr, "The brick atlas is full\n");
						return 0;
					}
					int place[3];
					slot_place(slot, place);
					const int su = place[0], sv = place[1], sw = place[2];
					max_w        = sw > max_w ? sw : max_w;
					++slot;
					uint8_t* e = index_data + ((((size_t)bw * nb0 + bv) * iw) + g->level_offset[L] + bu) * 4;
					e[0] = (uint8_t)su;
					e[1] = (uint8_t)sv;
					e[2] = (uint8_t)sw;
					e[3] = 0;
					for (int lw = 0; lw < SLOT; ++lw)
						for (int lv = 0; lv < SLOT; ++lv)
							for (int lu = 0; lu < SLOT; ++lu) {
								int X = bw * BRICK - 1 + lw, Y = bv * BRICK - 1 + lv, Z = bu * BRICK - 1 + lu;
								X = X < 0 ? 0 : X >= m ? m - 1 : X;
								Y = Y < 0 ? 0 : Y >= m ? m - 1 : Y;
								Z = Z < 0 ? 0 : Z >= m ? m - 1 : Z;
								const uint8_t* t   = vol + (((size_t)X * m + Y) * m + Z) * 4;
								size_t         dst = ((size_t)(sw * SLOT + lw) * AT + sv * SLOT + lv) * AT + su * SLOT + lu;
								g->atlas_dt8[dst * 2]     = t[0];
								g->atlas_dt8[dst * 2 + 1] = t[1];
								brick_flames[(lw * SLOT + lv) * SLOT + lu] = t[2];
								brick_density[(lw * SLOT + lv) * SLOT + lu] = t[0];
								flames |= t[2] > 0;
							}
					g->level_flame_slots[L] += flames;
					/* the brick's densest point, stored region included (rgb: no flames until a slot is given) */
					uint8_t densest = 0;
					for (int i2 = 0; i2 < SLOT * SLOT * SLOT; ++i2)
						densest = brick_density[i2] > densest ? brick_density[i2] : densest;
					uint8_t* info = flame_index_data + ((((size_t)bw * nb0 + bv) * iw) + g->level_offset[L] + bu) * 4;
					info[0] = info[1] = info[2] = 255;
					info[3]                     = densest;
					if (flames) {
						/* the flames get their own slot; a brick without flames has none, and reads 0 */
						if (flame_slot >= slot_capacity(AW)) {
							free(occ);
							fprintf(stderr, "The flame atlas is full\n");
							return 0;
						}
						int fplace[3];
						slot_place(flame_slot, fplace);
						const int fu = fplace[0], fv = fplace[1], fw = fplace[2];
						flame_max_w  = fw > flame_max_w ? fw : flame_max_w;
						++flame_slot;
						uint8_t* fe = flame_index_data + ((((size_t)bw * nb0 + bv) * iw) + g->level_offset[L] + bu) * 4;
						fe[0] = (uint8_t)fu;
						fe[1] = (uint8_t)fv;
						fe[2] = (uint8_t)fw;
						for (int lw = 0; lw < SLOT; ++lw)
							for (int lv = 0; lv < SLOT; ++lv)
								for (int lu = 0; lu < SLOT; ++lu)
									g->atlas_fl8[((size_t)(fw * SLOT + lw) * AT + fv * SLOT + lv) * AT + fu * SLOT + lu] =
										brick_flames[(lw * SLOT + lv) * SLOT + lu];
					}
				}
		/* the empty bricks: the Chebyshev distance in bricks to the nearest occupied one of this level */
		uint8_t* dist = malloc((size_t)nb * nb * nb);
		if (!dist || !brick_distances(occ, nb, dist)) {
			free(dist);
			free(occ);
			return 0;
		}
		for (int w = 0; w < nb; ++w)
			for (int v = 0; v < nb; ++v)
				for (int u = 0; u < nb; ++u)
					if (!occ[((size_t)w * nb + v) * nb + u])
						index_data[((((size_t)w * nb0 + v) * iw) + g->level_offset[L] + u) * 4 + 3] =
							dist[((size_t)w * nb + v) * nb + u];
		free(dist);
		free(occ);
		offset += (size_t)m * m * m * 4;
	}
	/* this frame's counts, the slots used so far, and its region of the indexes */
	g->slots_used       = slot - slot_base;
	g->flame_slots_used = flame_slot - flame_base;
	g->slot_total       = slot;
	g->flame_total      = flame_slot;
	g->slot_max_w       = max_w > g->slot_max_w ? max_w : g->slot_max_w;
	g->flame_max_w      = flame_max_w > g->flame_max_w ? flame_max_w : g->flame_max_w;
	(void)AT;
	return upload_3d_box_x(g->index, region * iw, iw, nb0, nb0, 4, index_data) &&
		   upload_3d_box_x(g->flame_index, region * iw, iw, nb0, nb0, 4, flame_index_data);
}

/* Starts baking a new set of regions. */
static void regions_reset(Game* g) {
	g->slot_total = g->flame_total = 0;
	g->slot_max_w = g->flame_max_w = 0;
}

/* The stored atlases, once every region is baked: BC5 and BC4, as deep as the slots used. */
static int bricks_upload_atlases(Game* g) {
	const int A = ATLAS_SLOTS, AT = ATLAS_TEXELS;
	(void)A;
	g->atlas_depth_used = g->slot_total ? (g->slot_max_w + 1) * SLOT : 0;
	g->flame_depth_used = g->flame_total ? (g->flame_max_w + 1) * SLOT : 0;
	bc_encode(g->atlas_dt8, 2, AT, g->atlas_depth_used, g->atlas_dt_bc);
	bc_encode(g->atlas_fl8, 1, AT, g->flame_depth_used, g->atlas_fl_bc);
	/* the density alone: each BC5 block is two BC4 blocks, the density first */
	const size_t blocks = (size_t)(AT / 4) * (AT / 4) * g->atlas_depth_used;
	for (size_t i = 0; i < blocks; ++i)
		memcpy(g->atlas_d4_bc + 8 * i, g->atlas_dt_bc + 16 * i, 8);
	return upload_bc(g->atlas_dt, AT, g->atlas_depth_used, 16, g->atlas_dt_bc) &&
		   (!g->atlas_depth_used || upload_bc(g->atlas_d4, AT, g->atlas_depth_used, 8, g->atlas_d4_bc)) &&
		   (!g->flame_depth_used || upload_bc(g->atlas_fl, AT, g->flame_depth_used, 8, g->atlas_fl_bc));
}

static float hg(float g, float c) {
	return (1.0f - g * g) / (4.0f * 3.14159265f * powf(1.0f + g * g - 2.0f * g * c, 1.5f));
}

/* The frame's tables and lighting table, and the uniforms of the light pass and the march. */
static int game_prepare(Game* g, const Params* p, const float origin[3], float voxel) {
	static const float shadow[6] = { 0.0625f, 0.125f, 0.25f, 0.5f, 1.0f, 2.0f };
	static const float phase_g[4] = { -0.3f, 0.0f, 0.3f, 0.6f };
	uint16_t           tab[24][16][4];
	memset(tab, 0, sizeof tab);
	for (int iu = 0; iu < 16; ++iu)
		for (int iv = 0; iv < 8; ++iv)
			for (int c = 0; c < 4; ++c) {
				tab[iv][iu][c]      = float_to_half(c < 3 ? p->tables[iu * 8 + iv][c] : 0.0f);
				tab[8 + iv][iu][c]  = float_to_half(c < 3 ? p->tables[128 + iu * 8 + iv][c] : 0.0f);
				tab[16 + iv][iu][c] = float_to_half(c == 0 ? p->tables[259 + iu * 8 + iv][0] : 0.0f);
			}
	uint16_t lut[LUT_COS][LUT_TAU][4];
	for (int j = 0; j < LUT_COS; ++j)
		for (int i = 0; i < LUT_TAU; ++i) {
			float cosv = -1.0f + 2.0f * j / (LUT_COS - 1);
			float s    = (float)i / (LUT_TAU - 1);
			float tau  = LUT_TAU_MAX * s * s;
			for (int c = 0; c < 3; ++c) {
				double v = 0.0;
				for (int q = 0; q < 4; ++q)
					for (int k = 0; k < 6; ++k)
						v += p->mix[q * 6 + k] * hg(phase_g[q], cosv) * exp(-shadow[k] * p->alphas[c] * tau);
				lut[j][i][c] = float_to_half((float)(v * p->tints[c]));
			}
			lut[j][i][3] = 0;
		}
	/* with bricks, into this explosion's block of the shared tables (g->table_block) */
	const int block = g->bricks ? g->table_block : 0;
	if (!Aeron_UploadTextureData(&(AeronTextureUploadDesc) { .texture = g->bricks ? g->tables_atlas : g->tables, .y = 24 * block, .width = 16,
															 .height = 24, .raw_data = tab, .raw_size = sizeof tab }) ||
		!Aeron_UploadTextureData(&(AeronTextureUploadDesc) { .texture = g->bricks ? g->lut_atlas : g->lut, .y = LUT_COS * block,
															 .width = LUT_TAU, .height = LUT_COS, .raw_data = lut, .raw_size = sizeof lut }))
		return 0;

	const int   n         = g->n;
	const float size_m    = n * voxel;
	float       extent    = 0.0f;
	float       centre[3] = { 0 };
	for (int a = 0; a < 3; ++a) {
		extent = fmaxf(extent, (g->box_max[a] - g->box_min[a]) * size_m);
		/* texture axis a is world axis 2 - a */
		centre[2 - a] = origin[2 - a] + (0.5f * (g->box_min[a] + g->box_max[a]) * n - 0.5f) * voxel;
	}
	const float dx = p->pos[0] - centre[0], dy = p->pos[1] - centre[1], dz = p->pos[2] - centre[2];
	const float dist     = sqrtf(dx * dx + dy * dy + dz * dz);
	/* the level of detail: one step per pixel's width at the explosion's centre, at least one voxel */
	const float pixel    = 2.0f * dist * p->tan_half / g->iw;
	const float lod      = fminf(fmaxf(0.0f, log2f(pixel / voxel)), (float)(g->mips - 1));
	const float dt       = voxel * exp2f(lod);
	const float brick_m  = BRICK_VOXELS * voxel;
	const float fraction = 0.5f * extent / (dist * p->tan_half);
	/* 128^3 above 40% of the screen's width, 64^3 above 12%, 32^3 below (FLYBY_LIGHT_RES forces one) */
	g->light_index       = fraction > 0.4f ? 0 : fraction > 0.12f ? 1 : 2;
	const char* force    = getenv("FLYBY_LIGHT_RES");
	if (force)
		g->light_index = atoi(force) >= 128 ? 0 : atoi(force) >= 64 ? 1 : atoi(force) >= 32 ? 2 : 3;
	g->light_res = 128 >> g->light_index;
	/* The light volume: laid out along the light, each axis covering the box as seen along it. The light comes
	 * from +X in the world, the texture's w, so it travels along -w; the other two axes are the texture's u and v. */
	const float axes[3][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, -1 } };
	float       half[3], box_centre[3];
	for (int a = 0; a < 3; ++a)
		box_centre[a] = 0.5f * (g->box_min[a] + g->box_max[a]);
	for (int i = 0; i < 3; ++i) {
		half[i] = 0.0f;
		for (int a = 0; a < 3; ++a)
			half[i] += fabsf(axes[i][a]) * 0.5f * (g->box_max[a] - g->box_min[a]);
	}
	const float cell_z = 2.0f * half[2] * size_m / g->light_res;
	const float cell_m = fmaxf(fmaxf(half[0], half[1]), half[2]) * 2.0f * size_m / g->light_res;
	g->lu              = (GameLightUniforms) {
					 .density_min = { g->box_min[0], g->box_min[1], g->box_min[2], 0 },
					 .density_max = { g->box_max[0], g->box_max[1], g->box_max[2], 0 },
					 .centre      = { box_centre[0], box_centre[1], box_centre[2], 0 },
					 .half_size   = { half[0], half[1], half[2], 0 },
					 .axis_x      = { axes[0][0], axes[0][1], axes[0][2], 0 },
					 .axis_y      = { axes[1][0], axes[1][1], axes[1][2], 0 },
					 .axis_z      = { axes[2][0], axes[2][1], axes[2][2], 0 },
					 .params      = { p->k * p->density_max * cell_z, fmaxf(0.0f, log2f(cell_m / voxel)), (float)g->light_res, g->glow_scale },
	};
	const float ty = p->tan_half * g->ih / g->iw;
	g->u           = (GameUniforms) {
				  .camera_tex     = { ((p->pos[2] - origin[2]) / voxel + 0.5f) / n, ((p->pos[1] - origin[1]) / voxel + 0.5f) / n,
									  ((p->pos[0] - origin[0]) / voxel + 0.5f) / n, 0 },
				  .camera_right   = { p->right[0] * p->tan_half, p->right[1] * p->tan_half, p->right[2] * p->tan_half, 0 },
				  .camera_up      = { p->up[0] * ty, p->up[1] * ty, p->up[2] * ty, 0 },
				  .camera_forward = { p->forward[0], p->forward[1], p->forward[2], 0 },
				  .viewport       = { 2.0f / g->iw, 2.0f / g->ih, 0, 0 },
				  .density_min    = { g->box_min[0], g->box_min[1], g->box_min[2], 0 },
				  .density_max    = { g->box_max[0], g->box_max[1], g->box_max[2], 0 },
				  .march          = { dt, p->k * p->density_max, lod, fminf(ceilf(brick_m / dt), 64.0f) },
				  .bricks         = { (float)g->nb, brick_m, 1.0f / size_m, LUT_TAU_MAX },
				  .to_light       = { 1, 0, 0, 0 },
				  .light_centre   = { box_centre[0], box_centre[1], box_centre[2], 0 },
				  .light_x        = { axes[0][0] / (2 * half[0]), axes[0][1] / (2 * half[0]), axes[0][2] / (2 * half[0]), 0 },
				  .light_y        = { axes[1][0] / (2 * half[1]), axes[1][1] / (2 * half[1]), axes[1][2] / (2 * half[1]), 0 },
				  .light_z        = { axes[2][0] / (2 * half[2]), axes[2][1] / (2 * half[2]), axes[2][2] / (2 * half[2]), 0 },
	};
	if (g->bricks) {
		/* whole levels: the bricks of one level, steps of its voxel */
		const int   L      = (int)fminf(fmaxf(roundf(lod), 0.0f), (float)(g->levels - 1));
		const int   LL     = (int)fminf(fmaxf(roundf(log2f(cell_m / voxel)), 0.0f), (float)(g->levels - 1));
		if (getenv("FLYBY_DEBUG") && !strcmp(getenv("FLYBY_DEBUG"), "levels"))
			printf("LEVELS march %d, light pass %d (light volume %d^3, cells %.2f m, voxels %.2f m)\n", L, LL, g->light_res, cell_m, voxel);
		const float scale  = exp2f((float)L);
		const float inv_at = 1.0f / ATLAS_TEXELS;
		g->screen_fraction = fraction;
		g->bu              = (BrickUniforms) { .march  = { voxel * scale, p->k * p->density_max, 1.0f / size_m, LUT_TAU_MAX },
											   .level  = { (float)g->level_n[L], (float)g->level_nb[L], (float)g->level_offset[L],
														   BRICK * voxel * (float)(n / g->level_n[L]) },
											   .atlas  = { inv_at, inv_at, 1.0f / STORED_DEPTH, 0 } };
		memcpy(g->bu.camera_tex, g->u.camera_tex, sizeof(float) * 4 * 7);
		memcpy(g->bu.to_light, g->u.to_light, sizeof(float) * 4 * 5);
		g->u.march[0] = g->bu.march[0];
		g->u.march[2] = (float)L;
		g->blu        = (BrickLightUniforms) { .level = { (float)g->level_n[LL], (float)g->level_nb[LL], (float)g->level_offset[LL], 0 },
											   .atlas = { inv_at, inv_at, 1.0f / STORED_DEPTH, 0 } };
		memcpy(&g->blu, &g->lu, sizeof g->lu);
		const float index_scale[4] = { 1.0f / (g->index_w * MAX_REGIONS), 1.0f / g->level_nb[0], 1.0f / g->level_nb[0], 0 };
		const float tables[4]      = { 1.0f / (24 * TABLE_BLOCKS), 24.0f * block, 1.0f / (LUT_COS * TABLE_BLOCKS), (float)(LUT_COS * block) };
		memcpy(g->bu.tables, tables, sizeof tables);
		memcpy(g->bu.index_scale, index_scale, sizeof index_scale);
		memcpy(g->blu.index_scale, index_scale, sizeof index_scale);
		/* FLYBY_THIN_TAU: longer steps in thin bricks (see volume_game_bricks.frag's thin); 0.4 by default (judged
		 * on the fly-by), 0: off */
		g->bu.thin[0] = getenv("FLYBY_THIN_TAU") ? (float)atof(getenv("FLYBY_THIN_TAU")) : 0.4f;
		/* FLYBY_JITTER: the width of the march's sample offsets along the axes a ray runs along, in voxels (see
		 * volume_game_bricks.frag's thin.z); 0 by default */
		g->bu.thin[2] = getenv("FLYBY_JITTER") ? fminf((float)atof(getenv("FLYBY_JITTER")), 1.0f) : 0.0f;
		/* FLYBY_TEMP_COARSE: the finest level storing only the density, the temperature read from the next level. 1: the
		 * temperature from there, the density still from the BC5 atlas; 2: the density from the BC4 atlas alone. Only
		 * at the finest level, the one that would store it so. */
		if (L == 0 && L + 1 < g->levels) {
			const char* tc    = getenv("FLYBY_TEMP_COARSE");
			const float tl[4] = { (float)g->level_n[L + 1], (float)g->level_nb[L + 1], (float)(g->level_offset[L + 1] - g->level_offset[L]),
								  tc ? (float)atoi(tc) : 0.0f };
			memcpy(g->bu.temp_level, tl, sizeof tl);
		}
		/* the light pass's cells sit on the box's faces and between them: res - 1 intervals */
		g->blu.params[0] = p->k * p->density_max * 2.0f * half[2] * size_m / (g->light_res - 1);
		/* by default one explosion, its light volume at the start of the atlas (game_single_job); scenes place each */
		const float origin0[3] = { 0, 0, 0 };
		bricks_light_map(&g->bu, &g->u, origin0, (float)g->light_res);
	}
	return 1;
}

/* The light pass, the march at the reduced size and the scaling up to the output; `empty` only clears and scales
 * up, to subtract from the timings. */

/* The bricked layout's light pass: every job in one dispatch, written into the light atlas. */
static int game_record_bricks_light(Game* g, AeronCommandBuffer* cmd) {
	AeronComputeTextureBinding write = { g->light_atlas, 0, 0, 1 };
	AeronComputePass*          cp    = Aeron_BeginComputePass(&(AeronComputePassDesc) {
					 .command_buffer = cmd, .write_textures = &write, .write_texture_count = 1, .debug_label = "light volumes" });
	if (!cp)
		return 0;
	/* the atlases' width and height and the indexes' height and depth are the same for every job; each job has the
	 * rest (job_sources) */
	const float        inv_at = 1.0f / ATLAS_TEXELS, inv_nb = 1.0f / g->level_nb[0];
	BatchLightUniforms u      = { .atlas = { inv_at, inv_at, 0, 0 }, .index_scale = { 0, inv_nb, inv_nb, 0 },
								  .count = { (float)g->job_count, (float)g->glow_size, (float)GLOW_TILES, 1.0f / (24 * TABLE_BLOCKS) } };
	/* the built frames (if any) as t0 and t1; the stored frames, their index bound twice; the glow atlas, twice */
	const int built = g->interp && g->mid_dt && g->mid_index;
	Aeron_BindComputePipeline(cp, g->bricks_light_pipe);
	Aeron_BindComputeTextureSampler(cp, 0, built ? g->mid_dt : g->atlas_dt, g->linear);
	Aeron_BindComputeTextureSampler(cp, 1, built ? g->mid_index : g->index, g->point);
	Aeron_BindComputeTextureSampler(cp, 2, g->glow, g->linear);
	Aeron_BindComputeTextureSampler(cp, 3, g->glow, g->linear);
	Aeron_BindComputeTextureSampler(cp, 4, g->atlas_dt, g->linear);
	Aeron_BindComputeTextureSampler(cp, 5, g->index, g->point);
	Aeron_BindComputeTextureSampler(cp, 6, g->index, g->point);
	Aeron_BindComputeTextureSampler(cp, 7, g->tables_atlas, g->linear);
	Aeron_BindComputeStorageBuffer(cp, 0, g->jobs_buffer);
	Aeron_BindComputeStorageBuffer(cp, 1, g->point_lights_buffer);
	Aeron_BindComputeUniformData(cp, 0, &u, sizeof u);
	Aeron_DispatchCompute(cp, LIGHT_ATLAS_SIZE / 8, LIGHT_ATLAS_SIZE / 8, (uint32_t)g->job_count);
	Aeron_EndComputePass(cp);
	return 1;
}

/* What a light job reads (SHOW_STORED, SHOW_BUILT or SHOW_FADE): the built frames' atlas and index, or the stored
 * frame in region ra (a cross-fade: ra and rb, with g->fade_w); its glow is region ra's, and rb's for a frame between
 * two, with B's glow scale in glow_b. */
static void job_sources(const Game* g, LightJob* job, int show, int ra, int rb) {
	const int built = show == SHOW_BUILT;
	job->scale[0]   = built ? 1.0f / (MID_ATLAS_SLOTS_W * SLOT) : 1.0f / STORED_DEPTH;
	job->scale[1]   = built ? 1.0f / (g->index_w * SCENE_MAX) : 1.0f / (g->index_w * MAX_REGIONS);
	job->scale[2]   = (float)ra;
	job->scale[3]   = (float)rb;
	job->fade[0]    = show == SHOW_FADE ? g->fade_w[0] : 0.0f;
	job->fade[1]    = show == SHOW_FADE ? g->fade_w[1] : 0.0f;
	job->fade[2]    = show == SHOW_BUILT ? 0.0f : show == SHOW_FADE ? 1.0f : 2.0f;
	job->fade[3]    = (float)((rb - ra) * g->index_w);
	job->glow_b[0]  = show == SHOW_STORED ? 0.0f : g->mid_s * g->glow_scale_b;
	memset(job->point_lights, 0, sizeof job->point_lights);
	memset(job->point_params, 0, sizeof job->point_params);
}

/* The job of the one explosion game_prepare set up, at the start of the light atlas. */
static void game_single_job(Game* g) {
	memcpy(&g->jobs[0], &g->blu, sizeof(float) * 4 * 9);
	const float la[4] = { 0, 0, 0, (float)g->light_res };
	memcpy(g->jobs[0].atlas_offset, la, sizeof la);
	job_sources(g, &g->jobs[0], !g->mid_active ? SHOW_STORED : g->fade_single ? SHOW_FADE : SHOW_BUILT, 0, g->mid_active ? 1 : 0);
	g->job_count = 1;
}

static int game_upload_jobs(Game* g) {
	return Aeron_UploadBufferData(g->jobs_buffer, 0, g->jobs, (uint32_t)(sizeof(LightJob) * g->job_count));
}


/* ---- FLYBY_INTERP: a frame built between two stored frames (volume_game_bricks_mid.comp) ---- */

/* The velocity from frame a to frame a + 2: flow_estimate.py's flow_fAAA_{x,y,z}.npy (vel_n^3, numpy axes, in voxels
 * of the n^3 grid), or none (FLYBY_INTERP=zero). Kept as floats for mid_plan, uploaded as RGBA8 (v / vel_scale * 0.5
 * + 0.5, in texture coordinates). */
static int mid_load_velocity(Game* g, int a) {
	float* comp[3] = { 0 };
	int    vn      = g->glow_size, ok = 1;
	if (g->flow_dir) {
		const char* axes = "xyz";
		for (int i = 0; i < 3 && ok; ++i) {
			char path[1024];
			snprintf(path, sizeof path, "%s/flow_f%03d_%c.npy", g->flow_dir, a, axes[i]);
			int cn  = 0;
			comp[i] = load_npy_f16(path, &cn);
			ok      = comp[i] && (i == 0 || cn == vn);
			vn      = cn;
		}
	}
	if (ok && (!g->vel || vn != g->vel_n)) {
		free(g->vel);
		free(g->vel_data);
		Aeron_DestroyTexture(g->velocity);
		g->vel_n    = vn;
		g->vel      = malloc((size_t)vn * vn * vn * 3 * sizeof(float));
		g->vel_data = malloc((size_t)vn * vn * vn * 4);
		g->velocity = Aeron_CreateTexture(&(AeronTextureDesc) { .width = vn, .height = vn, .depth = vn, .mip_count = 1,
																.format = AERON_TEXTURE_FORMAT_RGBA8_UNORM,
																.usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																.debug_name = "velocity" });
		ok = g->vel && g->vel_data && g->velocity;
	}
	const size_t count = (size_t)vn * vn * vn;
	float        top   = 0.0f;
	for (size_t i = 0; ok && i < count; ++i) {
		/* texture u, v, w are numpy z, y, x */
		for (int c = 0; c < 3; ++c) {
			g->vel[i * 3 + c] = comp[0] ? comp[2 - c][i] / g->n : 0.0f;
			top               = fmaxf(top, fabsf(g->vel[i * 3 + c]));
		}
	}
	g->vel_scale = top > 0.0f ? top : 1e-6f;
	for (size_t i = 0; ok && i < count; ++i) {
		for (int c = 0; c < 3; ++c)
			g->vel_data[i * 4 + c] = to_unorm8(g->vel[i * 3 + c] / g->vel_scale * 0.5f + 0.5f);
		g->vel_data[i * 4 + 3] = 0;
	}
	for (int i = 0; i < 3; ++i)
		free(comp[i]);
	if (!ok)
		fprintf(stderr, "Cannot read the flow from frame %d in %s\n", a, g->flow_dir);
	return ok && upload_3d(g->velocity, 0, vn, 4, g->vel_data);
}

/* Starts the built bricks of a frame: no explosion's yet. */
static void mid_begin(Game* g) {
	const size_t bytes = (size_t)g->index_w * SCENE_MAX * g->level_nb[0] * g->level_nb[0] * 4;
	memset(g->mid_index_data, 0, bytes);
	memset(g->mid_flame_index_data, 0, bytes);
	g->mid_count = g->mid_slots = g->mid_flame_slots = 0;
	g->mid_plan_ms                                  = 0.0;
}

/* The level of g->level_n with m voxels per axis. */
static int level_of(const Game* g, float m) {
	for (int L = 0; L < g->levels; ++L)
		if ((float)g->level_n[L] == m)
			return L;
	return 0;
}

/* Density and flames (0..1) of an 8-bit level of m^3 voxels (numpy order, 2 channels) at level-voxel position pv (u, v,
 * w; voxel centres at i + 0.5), trilinear with the edges clamped, as the GPU samples the stored bricks. */
static void level_sample(const uint8_t* level, int m, const float pv[3], float out[2]) {
	int   i0[3];
	float f[3];
	for (int a = 0; a < 3; ++a) {
		const float x  = pv[a] - 0.5f, fl = floorf(x);
		i0[a]          = (int)fl;
		f[a]           = x - fl;
	}
	out[0] = out[1] = 0.0f;
	for (int corner = 0; corner < 8; ++corner) {
		float  w   = 1.0f;
		size_t idx = 0;
		for (int a = 2; a >= 0; --a) {
			const int bit = corner >> a & 1;
			int       i   = i0[a] + bit;
			i             = i < 0 ? 0 : i >= m ? m - 1 : i;
			w *= bit ? f[a] : 1.0f - f[a];
			idx = idx * m + i;
		}
		out[0] += w * level[idx * 2];
		out[1] += w * level[idx * 2 + 1];
	}
	out[0] /= 255.0f;
	out[1] /= 255.0f;
}

/* The velocity at texture coordinates p, as the GPU reads g->velocity (RGBA8, trilinear, edges clamped). */
static void velocity_at(const Game* g, const float p[3], float v[3]) {
	const int vn = g->vel_n;
	int       i0[3];
	float     f[3];
	for (int a = 0; a < 3; ++a) {
		const float x = p[a] * vn - 0.5f, fl = floorf(x);
		i0[a]         = (int)fl;
		f[a]          = x - fl;
	}
	v[0] = v[1] = v[2] = 0.0f;
	for (int corner = 0; corner < 8; ++corner) {
		float  w   = 1.0f;
		size_t idx = 0;
		for (int a = 2; a >= 0; --a) {
			const int bit = corner >> a & 1;
			int       i   = i0[a] + bit;
			i             = i < 0 ? 0 : i >= vn ? vn - 1 : i;
			w *= bit ? f[a] : 1.0f - f[a];
			idx = idx * vn + i;
		}
		for (int c = 0; c < 3; ++c)
			v[c] += w * (g->vel_data[idx * 4 + c] / 255.0f * 2.0f - 1.0f) * g->vel_scale;
	}
}

/* The bricks of the frame between A and B at time mid_s, per level: every brick that A, moved forward by s v, or B,
 * moved back by (1 - s) v, can bring anything into. A brick's velocity range is that of the velocity cells over it; its
 * texels read the stored frames over its region moved by that range, and it is kept if those voxels reach the box of
 * the voxels with density of a stored brick (g->boxes, recorded at the bake: counting whole stored bricks kept every
 * neighbour of an occupied brick, through the border, about twice the bricks). It has flames if those voxels reach a
 * stored brick's box of voxels with flames, and as its densest point the densest of the stored bricks reached.
 * This depends only on the pair of stored frames and s, so it belongs to the bake: g->mid_plan[L], per brick of level L
 * (texture order), 3 bytes: flags (1 kept, 2 flames), its densest point over the built frame's largest (u8), and for
 * the others the distance in bricks to the nearest kept one. */
static int mid_bake(Game* g) {
	const uint64_t t0  = SDL_GetPerformanceCounter();
	const int      nb0 = g->level_nb[0], iw = g->index_w, vn = g->vel_n;
	const float    s   = g->mid_s;
	for (int L = 0; L < g->levels && L < MID_LEVELS; ++L) {
		const int m = g->level_n[L], nb = g->level_nb[L];
		if (!g->mid_plan[L] && !(g->mid_plan[L] = malloc((size_t)nb * nb * nb * 3)))
			return 0;
		if (L < g->first_level) {
			/* not baked: nothing to build there */
			for (size_t i = 0; i < (size_t)nb * nb * nb; ++i) {
				g->mid_plan[L][i * 3]     = 0;
				g->mid_plan[L][i * 3 + 1] = 0;
				g->mid_plan[L][i * 3 + 2] = 255;
			}
			continue;
		}
		uint8_t*  occ = calloc((size_t)nb * nb * nb, 1);
		uint8_t*  dist = malloc((size_t)nb * nb * nb);
		if (!occ || !dist || !g->mid_plan[L]) {
			free(occ);
			free(dist);
			return 0;
		}
		uint8_t* plan = g->mid_plan[L];
		for (int bw = 0; bw < nb; ++bw)
			for (int bv = 0; bv < nb; ++bv)
				for (int bu = 0; bu < nb; ++bu) {
					const int b[3] = { bu, bv, bw };
					/* the brick's stored region in level voxels, its border included */
					float lo[3], hi[3], vmin[3] = { 1e9f, 1e9f, 1e9f }, vmax[3] = { -1e9f, -1e9f, -1e9f };
					int   c0[3], c1[3];
					for (int a = 0; a < 3; ++a) {
						lo[a] = (float)(b[a] * BRICK - 1);
						hi[a] = (float)(b[a] * BRICK + BRICK + 1);
						c0[a] = (int)floorf(lo[a] / m * vn - 0.5f);
						c1[a] = (int)ceilf(hi[a] / m * vn - 0.5f);
						c0[a] = c0[a] < 0 ? 0 : c0[a] >= vn ? vn - 1 : c0[a];
						c1[a] = c1[a] < 0 ? 0 : c1[a] >= vn ? vn - 1 : c1[a];
					}
					for (int w = c0[2]; w <= c1[2]; ++w)
						for (int v = c0[1]; v <= c1[1]; ++v)
							for (int u = c0[0]; u <= c1[0]; ++u) {
								const float* vel = g->vel + (((size_t)w * vn + v) * vn + u) * 3;
								for (int a = 0; a < 3; ++a) {
									vmin[a] = fminf(vmin[a], vel[a]);
									vmax[a] = fmaxf(vmax[a], vel[a]);
								}
							}
					int   any = 0, flames = 0;
					float densest = 0.0f;
					for (int k = 0; k < 2; ++k) {
						/* A is read at p - s v, B at p + (1 - s) v: the brick's texel centres (b * BRICK - 0.5 to
						 * b * BRICK + BRICK + 0.5) moved by that, then the voxels their filtering reads */
						const float    f     = k ? 1.0f - s : -s;
						const uint8_t* boxes = g->boxes[k][L];
						const uint8_t* fidx  = g->region_flame[k];
						const float    dmax  = k ? g->dmax_b : g->dmax_a;
						int            v0[3], v1[3];
						for (int a = 0; a < 3; ++a) {
							float slo = lo[a] + 0.5f + fminf(f * vmin[a], f * vmax[a]) * m;
							float shi = hi[a] - 0.5f + fmaxf(f * vmin[a], f * vmax[a]) * m;
							v0[a]     = (int)floorf(slo - 0.5f);
							v1[a]     = (int)ceilf(shi - 0.5f);
							v0[a]     = v0[a] < 0 ? 0 : v0[a] >= m ? m - 1 : v0[a];
							v1[a]     = v1[a] < 0 ? 0 : v1[a] >= m ? m - 1 : v1[a];
						}
						/* the stored bricks over those voxels whose voxels with density they reach */
						for (int w = v0[2] / BRICK; w <= v1[2] / BRICK; ++w)
							for (int v = v0[1] / BRICK; v <= v1[1] / BRICK; ++v)
								for (int u = v0[0] / BRICK; u <= v1[0] / BRICK; ++u) {
									const uint8_t* box = boxes + ((((size_t)w * nb) + v) * nb + u) * 12;
									const int      o[3] = { u * BRICK, v * BRICK, w * BRICK };
									int            hit[2];
									for (int which = 0; which < 2; ++which) {
										const uint8_t* bx = box + which * 6;
										hit[which]        = bx[0] != 255;
										for (int a = 0; a < 3 && hit[which]; ++a)
											hit[which] = o[a] + bx[a] <= v1[a] && o[a] + bx[3 + a] >= v0[a];
									}
									if (!hit[0])
										continue;
									const size_t si = ((((size_t)w * nb0 + v) * iw) + g->level_offset[L] + u) * 4;
									any             = 1;
									densest         = fmaxf(densest, fidx[si + 3] / 255.0f * dmax);
									flames |= hit[1];
								}
					}
					uint8_t* cell = plan + (((size_t)bw * nb + bv) * nb + bu) * 3;
					occ[((size_t)bw * nb + bv) * nb + bu] = (uint8_t)any;
					cell[0] = (uint8_t)(any | (any && flames ? 2 : 0));
					cell[1] = (uint8_t)fminf(255.0f, ceilf(densest / g->dmax_mid * 255.0f));
				}
		/* The kept bricks built here as the GPU pass will build them, from the 8-bit frames before BC: each gets its
		 * real densest point (the stored bricks around it overestimate it, and fewer bricks then get longer steps),
		 * bricks that come out empty are dropped, and the flames are known exactly. */
		const float    wa = (1.0f - s) * g->dmax_a / g->dmax_mid, wb = s * g->dmax_b / g->dmax_mid;
		const uint8_t* fa = g->stored8[0] + g->level_voxels[L] * 2;
		const uint8_t* fb = g->stored8[1] + g->level_voxels[L] * 2;
		for (int bw = 0; bw < nb; ++bw)
			for (int bv = 0; bv < nb; ++bv)
				for (int bu = 0; bu < nb; ++bu) {
					uint8_t* cell = plan + (((size_t)bw * nb + bv) * nb + bu) * 3;
					if (!(cell[0] & 1))
						continue;
					float     top_d = 0.0f, top_f = 0.0f;
					const int b[3] = { bu, bv, bw };
					for (int lw = 0; lw < SLOT; ++lw)
						for (int lv = 0; lv < SLOT; ++lv)
							for (int lu = 0; lu < SLOT; ++lu) {
								const int l[3] = { lu, lv, lw };
								float     p[3], v[3], pa[3], pb[3];
								for (int a = 0; a < 3; ++a) {
									int X = b[a] * BRICK - 1 + l[a];
									X     = X < 0 ? 0 : X >= m ? m - 1 : X;
									p[a]  = (X + 0.5f) / m;
								}
								velocity_at(g, p, v);
								for (int a = 0; a < 3; ++a) {
									pa[a] = (p[a] - s * v[a]) * m;
									pb[a] = (p[a] + (1.0f - s) * v[a]) * m;
								}
								float da[2], db[2];
								level_sample(fa, m, pa, da);
								level_sample(fb, m, pb, db);
								top_d = fmaxf(top_d, wa * da[0] + wb * db[0]);
								top_f = fmaxf(top_f, (1.0f - s) * da[1] + s * db[1]);
							}
					/* as the pass stores them, in 8 bits */
					if (top_d * 255.0f < 0.5f) {
						cell[0]                               = 0;
						occ[((size_t)bw * nb + bv) * nb + bu] = 0;
						continue;
					}
					cell[0] = (uint8_t)(1 | (top_f * 255.0f >= 0.5f ? 2 : 0));
					cell[1] = (uint8_t)fminf(255.0f, ceilf(top_d * 255.0f));
				}
		int ok = brick_distances(occ, nb, dist);
		for (size_t i = 0; ok && i < (size_t)nb * nb * nb; ++i)
			plan[i * 3 + 2] = dist[i];
		free(occ);
		free(dist);
		if (!ok)
			return 0;
	}
	g->mid_bake_ms = (SDL_GetPerformanceCounter() - t0) * 1000.0 / SDL_GetPerformanceFrequency();
	return 1;
}

/* Explosion e's share of the built frame, at run time: the baked bricks of the levels the march and the light pass
 * read (game_prepare's g->bu and g->blu) get slots in the output atlases, in explosion e's part of the built indexes.
 * Then the uniforms of explosion e point at them. */
static int mid_explosion(Game* g, int e, int ra, int rb) {
	const uint64_t t0  = SDL_GetPerformanceCounter();
	const int      nb0 = g->level_nb[0], iw = g->index_w, miw = iw * SCENE_MAX, AS = ATLAS_SLOTS;
	const int      levels[2] = { level_of(g, g->bu.level[0]), level_of(g, g->blu.level[0]) };
	for (int li = 0; li < 2; ++li) {
		const int L = levels[li];
		if (li == 1 && L == levels[0])
			break;
		const int      nb    = g->level_nb[L];
		const uint8_t* plan  = g->mid_plan[L];
		const int*     order = brick_order(nb);
		if (!order)
			return 0;
		for (int oi = 0; oi < nb * nb * nb; ++oi) {
					const int bu = order[oi] % nb, bv = order[oi] / nb % nb, bw = order[oi] / (nb * nb);
					const uint8_t* cell = plan + (((size_t)bw * nb + bv) * nb + bu) * 3;
					const size_t   at   = ((((size_t)bw * nb0 + bv) * miw) + e * iw + g->level_offset[L] + bu) * 4;
					uint8_t*       ie   = g->mid_index_data + at;
					uint8_t*       fe   = g->mid_flame_index_data + at;
					if (!(cell[0] & 1)) {
						ie[3] = cell[2];
						continue;
					}
					if (g->mid_slots >= slot_capacity(MID_ATLAS_SLOTS_W) || g->mid_flame_slots >= slot_capacity(MID_ATLAS_SLOTS_W) ||
						g->mid_count >= MID_MAX_BRICKS) {
						fprintf(stderr, "The built frame's atlases are full\n");
						return 0;
					}
					const int slot = g->mid_slots++;
					int place[3];
					slot_place(slot, place);
					ie[0] = (uint8_t)place[0];
					ie[1] = (uint8_t)place[1];
					ie[2] = (uint8_t)place[2];
					ie[3] = 0;
					fe[0] = fe[1] = fe[2] = 255;
					fe[3]               = cell[1];
					uint32_t flame_slot = MID_NO_FLAMES;
					if (cell[0] & 2) {
						const int fs = g->mid_flame_slots++;
						int fplace[3];
						slot_place(fs, fplace);
						fe[0] = (uint8_t)fplace[0];
						fe[1] = (uint8_t)fplace[1];
						fe[2] = (uint8_t)fplace[2];
						flame_slot   = (uint32_t)fe[0] | (uint32_t)fe[1] << 8 | (uint32_t)fe[2] << 16;
					}
					g->mid_bricks[g->mid_count++] = (MidBrick) { { (uint32_t)bu, (uint32_t)bv, (uint32_t)bw, (uint32_t)(L | ra << 8 | rb << 16) },
																 { ie[0], ie[1], ie[2], flame_slot } };
				}
	}
	/* explosion e reads its part of the built indexes and the built atlases; the light pass blends both glows */
	const float index_scale[4] = { 1.0f / miw, 1.0f / nb0, 1.0f / nb0, 0 };
	g->bu.atlas[2]             = 1.0f / (MID_ATLAS_SLOTS_W * SLOT);
	g->blu.atlas[2]            = 1.0f / (MID_ATLAS_SLOTS_W * SLOT);
	g->bu.level[2]             = (float)(e * iw + g->level_offset[levels[0]]);
	g->blu.level[2]            = (float)(e * iw + g->level_offset[levels[1]]);
	memcpy(g->bu.index_scale, index_scale, sizeof index_scale);
	memcpy(g->blu.index_scale, index_scale, sizeof index_scale);
	g->blu.params[3] = (1.0f - g->mid_s) * g->glow_scale_a;
	g->mid_plan_ms += (SDL_GetPerformanceCounter() - t0) * 1000.0 / SDL_GetPerformanceFrequency();
	return 1;
}

/* Explosion e of a frame between stored frames in regions ra and rb (pair_setup done), after game_prepare: drawn as a
 * cross-fade of the stored frames (FLYBY_INTERP_MODE) into *fu and *fade, or given built bricks. Only explosion 0, whose
 * pair is in regions 0 and 1 with a velocity, can be built. */
static int mid_or_fade(Game* g, int e, int ra, int rb, int* fade, FadeUniforms* fu) {
	*fade = g->interp_mode == 1 || (g->interp_mode == 2 && g->screen_fraction < g->fade_below);
	if (getenv("FLYBY_DEBUG"))
		printf("DEBUG explosion %d: march level %d, light level %d, %.3f of the screen wide, regions %d and %d, %s\n", e,
			   level_of(g, g->bu.level[0]), level_of(g, g->blu.level[0]), g->screen_fraction, ra, rb, *fade ? "cross-faded" : "built");
	g->blu.params[3] = (1.0f - g->mid_s) * g->glow_scale_a;
	if (!*fade) {
		if (ra != 0 || rb != 1) {
			fprintf(stderr, "Only explosion 0 can be built (explosion %d)\n", e);
			return 0;
		}
		return mid_explosion(g, e, ra, rb);
	}
	g->bu.level[2] += ra * g->index_w;
	g->blu.level[2] += ra * g->index_w;
	fu->bu           = g->bu;
	const float w[4] = { g->fade_w[0], g->fade_w[1], g->fade_w[2], (float)((rb - ra) * g->index_w) };
	memcpy(fu->fade, w, sizeof w);
	return 1;
}

/* The frame between stored frames in regions ra and rb: their largest densities, glow scales and boxes; the box of the
 * frame between them, grown by `grow` (the largest move, for a built frame); the cross-fade's weights. */
static void pair_setup(Game* g, int ra, int rb, float grow) {
	g->dmax_a       = g->region_dmax[ra];
	g->dmax_b       = g->region_dmax[rb];
	g->glow_scale_a = g->region_glow[ra];
	g->glow_scale_b = g->region_glow[rb];
	memcpy(g->box_a, g->region_box[ra], sizeof g->box_a);
	memcpy(g->box_b, g->region_box[rb], sizeof g->box_b);
	for (int a = 0; a < 3; ++a) {
		g->box_mid[0][a] = fmaxf(0.0f, fminf(g->box_a[0][a], g->box_b[0][a]) - grow);
		g->box_mid[1][a] = fminf(1.0f, fmaxf(g->box_a[1][a], g->box_b[1][a]) + grow);
	}
	/* The blend's largest density, the scale of its stored density: the tables look the density up over the frame's
	 * largest, as they were fitted per frame, so the blend's is the blend of the two (exact at s = 0 and 1; the larger
	 * of the two shifted the lookups whenever B was denser). The blend can't be denser, so 8 bits still hold it. */
	g->dmax_mid  = (1.0f - g->mid_s) * g->dmax_a + g->mid_s * g->dmax_b;
	g->fade_w[0] = (1.0f - g->mid_s) * g->dmax_a / g->dmax_mid;
	g->fade_w[1] = g->mid_s * g->dmax_b / g->dmax_mid;
	g->fade_w[2] = g->mid_s;
}

/* The built bricks' list, indexes and uniforms, once every explosion's are planned. */
static int mid_upload(Game* g) {
	const float s = g->mid_s, inv_at = 1.0f / ATLAS_TEXELS;
	g->mu         = (MidUniforms) { .weights     = { (1.0f - s) * g->dmax_a / g->dmax_mid, s * g->dmax_b / g->dmax_mid, s, g->vel_scale },
									.atlas       = { inv_at, inv_at, 1.0f / STORED_DEPTH, 0 },
									.index_scale = { 1.0f / (g->index_w * MAX_REGIONS), 1.0f / g->level_nb[0], 1.0f / g->level_nb[0], 0 },
									.count       = { (float)g->mid_count, (float)g->index_w, 0, 0 } };
	for (int L = 0; L < g->levels && L < MID_LEVELS; ++L) {
		const float lv[4] = { (float)g->level_n[L], (float)g->level_nb[L], (float)g->level_offset[L], 0 };
		memcpy(g->mu.levels[L], lv, sizeof lv);
	}
	const int miw = g->index_w * SCENE_MAX, nb0 = g->level_nb[0];
	return upload_3d_box(g->mid_index, miw, nb0, nb0, 4, g->mid_index_data) &&
		   upload_3d_box(g->mid_flame_index, miw, nb0, nb0, 4, g->mid_flame_index_data) &&
		   (!g->mid_count || Aeron_UploadBufferData(g->mid_buffer, 0, g->mid_bricks, (uint32_t)(sizeof(MidBrick) * g->mid_count)));
}

/* The pass that builds the frame: one thread per texel of each built brick's slot. */
static int game_record_mid(Game* g, AeronCommandBuffer* cmd) {
	/* mid_part: only the first bricks, a share of the build */
	const int bricks = g->mid_part > 0 && g->mid_part < g->mid_count ? g->mid_part : g->mid_count;
	if (!bricks)
		return 1;
	MidUniforms mu = g->mu;
	mu.count[0]    = (float)bricks;
	/* no cycling: a built frame made in shares over several display frames must stay in the same textures */
	AeronComputeTextureBinding write[2] = { { g->mid_dt, 0, 0, 0 }, { g->mid_fl, 0, 0, 0 } };
	AeronComputePass*          cp       = Aeron_BeginComputePass(&(AeronComputePassDesc) {
		 .command_buffer = cmd, .write_textures = write, .write_texture_count = 2, .debug_label = "built frame" });
	if (!cp)
		return 0;
	Aeron_BindComputePipeline(cp, g->mid_pipe);
	Aeron_BindComputeTextureSampler(cp, 0, g->atlas_dt, g->linear);
	Aeron_BindComputeTextureSampler(cp, 1, g->atlas_fl, g->linear);
	Aeron_BindComputeTextureSampler(cp, 2, g->index, g->point);
	Aeron_BindComputeTextureSampler(cp, 3, g->index, g->point);
	Aeron_BindComputeTextureSampler(cp, 4, g->flame_index, g->point);
	Aeron_BindComputeTextureSampler(cp, 5, g->flame_index, g->point);
	Aeron_BindComputeTextureSampler(cp, 6, g->velocity, g->linear);
	Aeron_BindComputeStorageBuffer(cp, 0, g->mid_buffer);
	Aeron_BindComputeUniformData(cp, 0, &mu, sizeof mu);
	Aeron_DispatchCompute(cp, 3, 3, (uint32_t)bricks * 3);
	Aeron_EndComputePass(cp);
	return 1;
}


static int    game_record_scene(Game* g, AeronCommandBuffer* cmd);
static double game_time(Game* g, int frames, int empty);

/* The bricked march's pipeline and textures for what is shown: a stored frame, a built frame or a cross-fade. */
static void bind_bricks_march(Game* g, AeronRenderPass* pass, int show, int scene) {
	const int built = show == SHOW_BUILT, fade = show == SHOW_FADE;
	Aeron_BindGraphicsPipeline(pass, fade ? (scene ? g->scene_fade_pipe : g->fade_pipe) : scene ? g->scene_bricks_pipe : g->bricks_pipe);
	Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 0, built ? g->mid_dt : g->atlas_dt, g->linear);
	Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 1, built ? g->mid_fl : g->atlas_fl, g->linear);
	Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 2, built ? g->mid_index : g->index, g->point);
	Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 3, built ? g->mid_flame_index : g->flame_index, g->point);
	Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 4, g->light_atlas, g->linear);
	Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 5, g->tables_atlas, g->linear);
	Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 6, g->lut_atlas, g->linear);
	if (!fade)
		Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 7, g->atlas_d4, g->linear);
	if (fade) {
		Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 7, g->index, g->point);
		Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 8, g->flame_index, g->point);
	}
}

static int game_record(Game* g, AeronCommandBuffer* cmd, int empty) {
	if (!empty && g->draw_count > 0)
		return game_record_scene(g, cmd);
	if (!empty && g->bricks) {
		if ((g->mid_build && !game_record_mid(g, cmd)) || !game_record_bricks_light(g, cmd))
			return 0;
	} else if (!empty) {
		AeronComputeTextureBinding write = { g->light[g->light_index], 0, 0, 1 };
		AeronComputePass*          cp    = Aeron_BeginComputePass(&(AeronComputePassDesc) {
						 .command_buffer = cmd, .write_textures = &write, .write_texture_count = 1, .debug_label = "game light volume" });
		if (!cp)
			return 0;
		if (g->bricks) {
			Aeron_BindComputePipeline(cp, g->bricks_light_pipe);
			Aeron_BindComputeTextureSampler(cp, 0, g->atlas_dt, g->linear);
			Aeron_BindComputeTextureSampler(cp, 1, g->index, g->point);
			Aeron_BindComputeTextureSampler(cp, 2, g->glow, g->linear);
			Aeron_BindComputeUniformData(cp, 0, &g->blu, sizeof g->blu);
		} else {
			Aeron_BindComputePipeline(cp, g->light_pipe);
			Aeron_BindComputeTextureSampler(cp, 0, g->volume, g->trilinear);
			Aeron_BindComputeTextureSampler(cp, 1, g->glow, g->linear);
			Aeron_BindComputeUniformData(cp, 0, &g->lu, sizeof g->lu);
		}
		Aeron_DispatchCompute(cp, (uint32_t)(g->light_res + 7) / 8, (uint32_t)(g->light_res + 7) / 8, 1);
		Aeron_EndComputePass(cp);
	}
	AeronRenderPass* pass = Aeron_BeginRenderPass(&(AeronRenderPassDesc) {
		.color_target = g->internal, .viewport = { 0, 0, g->iw, g->ih }, .clear_color = 1, .command_buffer = cmd,
		.debug_label = "game explosion" });
	if (!pass)
		return 0;
	if (!empty && g->bricks) {
		const int show = !g->mid_active ? SHOW_STORED : g->fade_single ? SHOW_FADE : SHOW_BUILT;
		bind_bricks_march(g, pass, show, 0);
		if (show == SHOW_FADE)
			Aeron_BindUniformData(pass, AERON_SHADER_STAGE_FRAGMENT, 0, &g->fu, sizeof g->fu);
		else
			Aeron_BindUniformData(pass, AERON_SHADER_STAGE_FRAGMENT, 0, &g->bu, sizeof g->bu);
		Aeron_Draw(pass, 3, 0);
	} else if (!empty) {
		Aeron_BindGraphicsPipeline(pass, g->pipe);
		Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 0, g->volume, g->trilinear);
		Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 1, g->distance, g->point);
		Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 2, g->light[g->light_index], g->linear);
		Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 3, g->tables, g->linear);
		Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 4, g->lut, g->linear);
		Aeron_BindUniformData(pass, AERON_SHADER_STAGE_FRAGMENT, 0, &g->u, sizeof g->u);
		Aeron_Draw(pass, 3, 0);
	}
	Aeron_EndRenderPass(pass);
	pass = Aeron_BeginRenderPass(&(AeronRenderPassDesc) { .color_target = g->output, .viewport = { 0, 0, g->ow, g->oh }, .discard_color = 1,
														  .command_buffer = cmd, .debug_label = "game scale up" });
	if (!pass)
		return 0;
	Aeron_BindGraphicsPipeline(pass, g->up_pipe);
	Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 0, Aeron_RenderTargetGetTexture(g->internal), g->linear);
	float texel[4] = { 1.0f / g->ow, 1.0f / g->oh, 0, 0 };
	Aeron_BindUniformData(pass, AERON_SHADER_STAGE_FRAGMENT, 0, texel, sizeof texel);
	Aeron_Draw(pass, 3, 0);
	Aeron_EndRenderPass(pass);
	return 1;
}


static int game_scale_up(Game* g, AeronCommandBuffer* cmd) {
	AeronRenderPass* pass = Aeron_BeginRenderPass(&(AeronRenderPassDesc) {
		.color_target = g->output, .viewport = { 0, 0, g->ow, g->oh }, .discard_color = 1, .command_buffer = cmd, .debug_label = "game scale up" });
	if (!pass)
		return 0;
	Aeron_BindGraphicsPipeline(pass, g->up_pipe);
	Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 0, Aeron_RenderTargetGetTexture(g->internal), g->linear);
	float texel[4] = { 1.0f / g->ow, 1.0f / g->oh, 0, 0 };
	Aeron_BindUniformData(pass, AERON_SHADER_STAGE_FRAGMENT, 0, texel, sizeof texel);
	Aeron_Draw(pass, 3, 0);
	Aeron_EndRenderPass(pass);
	return 1;
}

/* Every explosion of the scene: a light pass each, then one render pass with a scissor and blending each. */
static int game_record_scene(Game* g, AeronCommandBuffer* cmd) {
	/* FLYBY_SKIP=light or march leaves that part out, to see where the time goes */
	const char* skip       = getenv("FLYBY_SKIP");
	const int   skip_light = skip && (!strcmp(skip, "light") || !strcmp(skip, "both"));
	const int   skip_march = skip && (!strcmp(skip, "march") || !strcmp(skip, "both"));
	/* FLYBY_SKIP=mid leaves out only the pass that builds a frame between two (the march then reads what's there) */
	const int   skip_mid   = skip && !strcmp(skip, "mid");
	if (g->mid_build && !skip_light && !skip_mid && !game_record_mid(g, cmd))
		return 0;
	if (g->bricks && !skip_light && !game_record_bricks_light(g, cmd))
		return 0;
	for (int i = 0; i < g->draw_count && !skip_light && !g->bricks; ++i) {
		const SceneDraw*           d     = &g->draws[i];
		AeronComputeTextureBinding write = { d->light, 0, 0, 1 };
		AeronComputePass*          cp    = Aeron_BeginComputePass(&(AeronComputePassDesc) {
						 .command_buffer = cmd, .write_textures = &write, .write_texture_count = 1, .debug_label = "scene light volume" });
		if (!cp)
			return 0;
		if (g->bricks) {
			Aeron_BindComputePipeline(cp, g->bricks_light_pipe);
			Aeron_BindComputeTextureSampler(cp, 0, g->atlas_dt, g->linear);
			Aeron_BindComputeTextureSampler(cp, 1, g->index, g->point);
			Aeron_BindComputeTextureSampler(cp, 2, g->glow, g->linear);
			Aeron_BindComputeUniformData(cp, 0, &d->blu, sizeof d->blu);
		} else {
			Aeron_BindComputePipeline(cp, g->light_pipe);
			Aeron_BindComputeTextureSampler(cp, 0, g->volume, g->trilinear);
			Aeron_BindComputeTextureSampler(cp, 1, g->glow, g->linear);
			Aeron_BindComputeUniformData(cp, 0, &d->lu, sizeof d->lu);
		}
		Aeron_DispatchCompute(cp, (uint32_t)(d->light_res + 7) / 8, (uint32_t)(d->light_res + 7) / 8, 1);
		Aeron_EndComputePass(cp);
	}
	AeronRenderPass* pass = Aeron_BeginRenderPass(&(AeronRenderPassDesc) {
		.color_target = g->internal, .viewport = { 0, 0, g->iw, g->ih }, .clear_color = 1, .command_buffer = cmd,
		.debug_label = "scene explosions" });
	if (!pass)
		return 0;
	int bound = -1;
	if (g->bricks) {
		/* bound per draw below: a built or stored frame, or a cross-fade */
	} else {
		Aeron_BindGraphicsPipeline(pass, g->scene_pipe);
		Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 0, g->volume, g->trilinear);
		Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 1, g->distance, g->point);
		Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 3, g->tables, g->linear);
		Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 4, g->lut, g->linear);
	}
	for (int i = 0; i < g->draw_count; ++i) {
		/* each explosion's stored frame (draws_a), or its frame between two (draws) */
		const int        between = g->mid_active && g->show[i];
		const SceneDraw* d       = g->mid_active && !between ? &g->draws_a[i] : &g->draws[i];
		if (d->rect.width <= 0 || d->rect.height <= 0 || skip_march)
			continue;
		Aeron_SetScissor(pass, &d->rect);
		if (g->bricks) {
			const int show = !between ? SHOW_STORED : d->fade ? SHOW_FADE : SHOW_BUILT;
			if (show != bound) {
				bind_bricks_march(g, pass, show, 1);
				bound = show;
			}
			if (show == SHOW_FADE)
				Aeron_BindUniformData(pass, AERON_SHADER_STAGE_FRAGMENT, 0, &d->fu, sizeof d->fu);
			else
				Aeron_BindUniformData(pass, AERON_SHADER_STAGE_FRAGMENT, 0, &d->bu, sizeof d->bu);
		} else {
			Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 2, d->light, g->linear);
			Aeron_BindUniformData(pass, AERON_SHADER_STAGE_FRAGMENT, 0, &d->u, sizeof d->u);
		}
		Aeron_Draw(pass, 3, 0);
	}
	Aeron_EndRenderPass(pass);
	return game_scale_up(g, cmd);
}


static int cmp_double(const void* a, const void* b) {
	double x = *(const double*)a, y = *(const double*)b;
	return (x > y) - (x < y);
}

/* The GPU time of the explosions in ms: the frame's time less an empty frame's (clear and scale up), each the median
 * of 5 runs of 30 frames after at least 250 ms of warm-up. Apple GPUs raise their clock under sustained load, and
 * short runs measured at a lower clock made the explosions look up to twice as slow. */
static double game_measure(Game* g, double* empty_out) {
	double result[2];
	for (int e = 1; e >= 0; --e) {
		const uint64_t start = SDL_GetPerformanceCounter();
		for (int i = 0; i < 100 && (SDL_GetPerformanceCounter() - start) * 1000.0 / SDL_GetPerformanceFrequency() < 250.0; ++i)
			if (game_time(g, 10, e) < 0)
				return -1.0;
		double samples[5];
		for (int i = 0; i < 5; ++i)
			if ((samples[i] = game_time(g, 30, e)) < 0)
				return -1.0;
		qsort(samples, 5, sizeof samples[0], cmp_double);
		result[e] = samples[2];
	}
	if (empty_out)
		*empty_out = result[1];
	return result[0] - result[1];
}

/* The screen rectangle, in the internal target, of a box (camera-space centre, half sizes) seen from a camera at
 * the origin looking down +z, tan_x wide, as volume_bench's screen_rect. */
static AeronRectI scene_rect(const float c[3], const float half[3], int w, int h, float tan_x, float tan_y) {
	float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
	for (int i = 0; i < 8; ++i) {
		float x = c[0] + (i & 1 ? half[0] : -half[0]);
		float y = c[1] + (i & 2 ? half[1] : -half[1]);
		float z = c[2] + (i & 4 ? half[2] : -half[2]);
		if (z <= 1.0f)
			return (AeronRectI) { 0, 0, w, h };
		float nx = x / z / tan_x, ny = y / z / tan_y;
		x0 = fminf(x0, nx);
		x1 = fmaxf(x1, nx);
		y0 = fminf(y0, ny);
		y1 = fmaxf(y1, ny);
	}
	int px0 = (int)floorf((x0 * 0.5f + 0.5f) * w), px1 = (int)ceilf((x1 * 0.5f + 0.5f) * w);
	int py0 = (int)floorf((0.5f - y1 * 0.5f) * h), py1 = (int)ceilf((0.5f - y0 * 0.5f) * h);
	px0 = px0 < 0 ? 0 : px0;
	py0 = py0 < 0 ? 0 : py0;
	px1 = px1 > w ? w : px1;
	py1 = py1 > h ? h : py1;
	return (AeronRectI) { px0, py0, px1 - px0, py1 - py0 };
}

/* Scene sc's explosions, in camera space (the camera at the origin looking down +z, 90 degrees wide), for a domain of
 * half size half_size; returns how many. */
static int scene_positions(int sc, float half_size, float tan_y, float pos[SCENE_MAX][3]) {
	int count = 0;
	if (sc == 0) {
		pos[0][0] = 0, pos[0][1] = 0, pos[0][2] = 1.5f * 142.5f;
		count     = 1;
	} else if (sc == 1) {
		pos[0][0] = 0, pos[0][1] = 0, pos[0][2] = 150.0f;
		count     = 1;
	} else if (sc == 2) {
		const float d = half_size / 0.2f;
		for (int i = 0; i < 6; ++i) {
			pos[i][0] = (-0.6f + 0.6f * (i % 3)) * d;
			pos[i][1] = (i < 3 ? 0.4f : -0.4f) * tan_y * d;
			pos[i][2] = d;
		}
		count = 6;
	} else if (sc == 3) {
		const float d = half_size / 0.05f;
		for (int i = 0; i < 20; ++i) {
			pos[i][0] = (-0.8f + 0.4f * (i % 5)) * d;
			pos[i][1] = (-0.6f + 0.4f * (i / 5)) * tan_y * d;
			pos[i][2] = d;
		}
		count = 20;
	} else {
		/* a dozen small explosions, 4 x 3, each about a tenth of the screen wide */
		const float d = half_size / 0.09f;
		for (int i = 0; i < 12; ++i) {
			pos[i][0] = (-0.75f + 0.5f * (i % 4)) * d;
			pos[i][1] = (-0.55f + 0.55f * (i / 4)) * tan_y * d;
			pos[i][2] = d;
		}
		count = 12;
	}
	return count;
}

/* What each explosion of a scene shows for configuration c: 0 its stored frame A, 1-4 the same while 1 / 1, 2, 3 or 5
 * of explosion 0's built frame is made, 5 its frame between A and B, 6 half the explosions each (the odd ones
 * between); the light jobs to match. */
static int scene_config(Game* g, int c, int count, const LightJob* jobs_mid, const LightJob* jobs_a) {
	static const int shares[4] = { 1, 2, 3, 5 };
	g->mid_build               = c >= 1 && c <= 4;
	g->mid_part                = g->mid_build ? (g->mid_count + shares[c - 1] - 1) / shares[c - 1] : 0;
	for (int i = 0; i < count; ++i) {
		g->show[i] = g->interp && (c == 5 || (c == 6 && i % 2));
		g->jobs[i] = g->show[i] ? jobs_mid[i] : jobs_a[i];
	}
	return game_upload_jobs(g);
}

/* What bake_region needs to load a stored frame. */
typedef struct Loader {
	const char* grids_dir;
	/* the parameter files (fitted tables) of every simulation frame, for scene explosions at other stages */
	const char* stage_params;
	float**     grid;
	int*        n;
	float**     tmp;
	uint16_t**  scratch;
	float       voxel;
} Loader;

static int load_frame(const char* dir, int frame, float* grid[], int* n, float** tmp, uint16_t** scratch, float voxel);

/* Simulation frame `frame`'s parameter file from dir into *out; 0 if there is none. */
static int load_params(const char* dir, int frame, Params* out) {
	char path[1024];
	snprintf(path, sizeof path, "%s/params_%04d.bin", dir, frame);
	size_t  size = 0;
	Params* p    = dir ? SDL_LoadFile(path, &size) : NULL;
	if (p && size == sizeof(Params))
		memcpy(out, p, sizeof *out);
	int ok = p && size == sizeof(Params);
	SDL_free(p);
	return ok;
}

/* Stored frame `frame` baked into region r of the stored atlases, its levels from first_level on, its glow with the
 * weights of parameters p; the region's box, largest density and glow scale kept. */
static int bake_region(Game* g, const Loader* ld, const Params* p, int frame, int r, int first_level) {
	float weights[GLOWS][4];
	for (int b = 0; b < GLOWS; ++b)
		for (int c = 0; c < 4; ++c)
			weights[b][c] = p->tables[256 + b][c];
	if (g_pack) {
		/* FLYBY_PACK: the frame from the pack */
		FrameInfo info;
		if (!pack_frame_info(frame, &info))
			return 0;
		if (!(info.density_max > 0.0f) || info.box_hi[0] < info.box_lo[0]) {
			fprintf(stderr, "Frame %d has no density\n", frame);
			return 0;
		}
		*ld->n         = (int)g_pack->grid;
		g->region      = r;
		g->first_level = first_level;
		g_pack_frame   = frame;
		const int ok   = game_bake(g, NULL, *ld->n, info.density_max, weights) && game_bake_bricks(g);
		g_pack_frame   = -1;
		if (!ok) {
			fprintf(stderr, "Scene setup failed (line %d)\n", __LINE__);
			return 0;
		}
		memcpy(g->region_box[r][0], g->box_min, sizeof g->box_min);
		memcpy(g->region_box[r][1], g->box_max, sizeof g->box_max);
		g->region_dmax[r] = info.density_max;
		g->region_glow[r] = g->glow_scale;
		return 1;
	}
	if (!load_frame(ld->grids_dir, frame, ld->grid, ld->n, ld->tmp, ld->scratch, ld->voxel)) {
		fprintf(stderr, "Scene setup failed (line %d)\n", __LINE__);
		return 0;
	}
	free(g->temp_l1);
	g->temp_l1   = NULL;
	g->temp_l1_n = 0;
	if (getenv("FLYBY_TEMP_L1")) {
		char path[1024];
		snprintf(path, sizeof path, "%s/f%03d_temp1.npy", getenv("FLYBY_TEMP_L1"), frame);
		g->temp_l1 = load_npy_f16(path, &g->temp_l1_n);
		if (!g->temp_l1 || g->temp_l1_n != *ld->n / 2) {
			fprintf(stderr, "%s: missing or not %d^3\n", path, *ld->n / 2);
			return 0;
		}
	}
	const size_t count = (size_t)*ld->n * *ld->n * *ld->n;
	float        dmax  = 0.0f;
	for (size_t i = 0; i < count; ++i)
		dmax = fmaxf(dmax, ld->grid[G_DENSITY][i]);
	if (!(dmax > 0.0f)) {
		fprintf(stderr, "Frame %d has no density\n", frame);
		return 0;
	}
	g->region      = r;
	g->first_level = first_level;
	if (!game_bake(g, ld->grid, *ld->n, dmax, weights) || !game_bake_bricks(g)) {
		fprintf(stderr, "Scene setup failed (line %d)\n", __LINE__);
		return 0;
	}
	memcpy(g->region_box[r][0], g->box_min, sizeof g->box_min);
	memcpy(g->region_box[r][1], g->box_max, sizeof g->box_max);
	g->region_dmax[r] = dmax;
	g->region_glow[r] = g->glow_scale;
	return 1;
}

/* volume_bench's scenes, with the camera at the origin looking down +z, 90 degrees wide, each explosion's domain
 * centred at the given point. Each explosion is at its own stage: an odd simulation frame f_i spread over the
 * explosion's life (explosion 0 at `frame`), drawn from its stored frames f_i - 1 (A, region 2i) and, with
 * FLYBY_INTERP, f_i + 1 (B, region 2i + 1), with f_i's fitted tables (FLYBY_STAGE_PARAMS: a folder of every frame's
 * parameter files) in its own rows of the tables' textures. Explosion 0's frame between its two can be built (its
 * velocity is loaded); the others are cross-faded. Then the time of each (light passes, march, scale up), less an
 * empty frame. */
static int game_run_scenes(Game* g, const Loader* ld, const Params* p, const float origin[3], float voxel, int frame) {
	if (!g->bricks) {
		fprintf(stderr, "The scenes need FLYBY_LAYOUT=bricks\n");
		return 0;
	}
	const float tan_y = (float)g->ih / g->iw;
	float       pos[SCENE_MAX][3];
	const char* names[5] = { "close", "very_close", "medium6", "small20", "dozen" };
	/* FLYBY_RENDER_SCENE=<scene>: only draw that scene as the frame's image, no timing; FLYBY_RENDER_GROUP=k and
	 * FLYBY_RENDER_GROUPS=n keep only its explosions i with i % n == k */
	const char* render = getenv("FLYBY_RENDER_SCENE");
	const int   groups = getenv("FLYBY_RENDER_GROUPS") ? atoi(getenv("FLYBY_RENDER_GROUPS")) : 1;
	const int   group  = getenv("FLYBY_RENDER_GROUP") ? atoi(getenv("FLYBY_RENDER_GROUP")) : 0;
	const int   interp = g->interp;
	/* FLYBY_SCENE_LIST=close,dozen: only those scenes */
	const char* scene_list = getenv("FLYBY_SCENE_LIST");
	for (int sc = 0; sc < 5; ++sc) {
		if (render && strcmp(render, names[sc]))
			continue;
		if (scene_list) {
			char key[32];
			snprintf(key, sizeof key, ",%s,", names[sc]);
			char list[256];
			snprintf(list, sizeof list, ",%s,", scene_list);
			if (!strstr(list, key))
				continue;
		}
		/* the explosions kept (FLYBY_RENDER_GROUP), placed once the first frame is loaded (the domain's size) */
		const int all = scene_positions(sc, 1.0f, tan_y, pos);
		int       idx[SCENE_MAX], count = 0;
		for (int i = 0; i < all; ++i)
			if (!render || (groups > 0 && i % groups == group))
				idx[count++] = i;
		/* each explosion's stage and stored frames; small explosions only need levels 1 and coarser */
		const uint64_t t_bake      = SDL_GetPerformanceCounter();
		const int      first_level = sc >= 3 ? 1 : 0;
		const int      base        = ((frame | 1) - 3) / 2;
		/* FLYBY_STAGES=same: every explosion at explosion 0's stage, each with its own copy of the data; shared: the
		 * same, all reading one copy (as explosions of one asset at the same stage could); by default each its own */
		const char*    stages      = getenv("FLYBY_STAGES") ? getenv("FLYBY_STAGES") : "";
		const int      same        = !strcmp(stages, "same") || !strcmp(stages, "shared"), shared = !strcmp(stages, "shared");
		int            stage[SCENE_MAX], reg_a[SCENE_MAX], reg_b[SCENE_MAX];
		Params         prm[SCENE_MAX];
		regions_reset(g);
		for (int i = 0; i < count; ++i) {
			stage[i] = 3 + 2 * ((base + (same ? 0 : 7 * i)) % 48);
			reg_a[i] = shared ? 0 : 2 * i;
			reg_b[i] = shared ? 1 : 2 * i + 1;
			if (!load_params(ld->stage_params, stage[i], &prm[i]))
				prm[i] = *p;
			if (shared && i > 0)
				continue;
			if (!bake_region(g, ld, &prm[i], stage[i] - 1, reg_a[i], first_level) ||
				(interp && !bake_region(g, ld, &prm[i], stage[i] + 1, reg_b[i], first_level))) {
				fprintf(stderr, "Scene setup failed (line %d)\n", __LINE__);
				return 0;
			}
		}
		if (!bricks_upload_atlases(g)) {
			fprintf(stderr, "Scene setup failed (line %d)\n", __LINE__);
			return 0;
		}
		float grow = 0.0f;
		if (interp) {
			if (!mid_load_velocity(g, stage[0] - 1)) {
				fprintf(stderr, "Scene setup failed (line %d)\n", __LINE__);
				return 0;
			}
			grow = g->vel_scale * fmaxf(g->mid_s, 1.0f - g->mid_s);
			pair_setup(g, 0, 1, grow);
			if (g->interp_mode != 1 && !mid_bake(g)) {
				fprintf(stderr, "Scene setup failed (line %d)\n", __LINE__);
				return 0;
			}
		}
		const double bake_s = (SDL_GetPerformanceCounter() - t_bake) / (double)SDL_GetPerformanceFrequency();
		float placed[SCENE_MAX][3];
		scene_positions(sc, 0.5f * g->n * voxel, tan_y, placed);
		for (int i = 0; i < count; ++i)
			memcpy(pos[i], placed[idx[i]], sizeof pos[i]);
		const float  centre[3] = { origin[0] + 0.5f * (g->n - 1) * voxel, origin[1] + 0.5f * (g->n - 1) * voxel,
								   origin[2] + 0.5f * (g->n - 1) * voxel };
		/* view 0: each explosion's stored frame A (draws_a, jobs_a; without FLYBY_INTERP, draws and jobs); view 1:
		 * its frame between A and B (draws, jobs_mid) */
		LightJob jobs_mid[MAX_JOBS];
		for (int view = render && interp ? 1 : 0; view < (interp ? 2 : 1); ++view) {
			g->draw_count = 0;
			if (view)
				mid_begin(g);
			int slab_z[4] = { 0 }, slab_used[4] = { 0 }, atlas_top = 0;
			for (int i = 0; i < count; ++i) {
				const int ra = reg_a[i], rb = reg_b[i];
				Params    q  = prm[i];
				for (int a = 0; a < 3; ++a)
					q.pos[a] = centre[a] - pos[i][a];
				const float fwd[3] = { 0, 0, 1 }, right[3] = { 1, 0, 0 }, up[3] = { 0, 1, 0 };
				memcpy(q.forward, fwd, sizeof fwd);
				memcpy(q.right, right, sizeof right);
				memcpy(q.up, up, sizeof up);
				q.tan_half = 1.0f;
				if (view) {
					pair_setup(g, ra, rb, i == 0 ? grow : 0.0f);
					memcpy(g->box_min, g->box_mid[0], sizeof g->box_min);
					memcpy(g->box_max, g->box_mid[1], sizeof g->box_max);
					q.density_max = g->dmax_mid;
				} else {
					memcpy(g->box_min, g->region_box[ra][0], sizeof g->box_min);
					memcpy(g->box_max, g->region_box[ra][1], sizeof g->box_max);
					g->glow_scale = g->region_glow[ra];
					q.density_max = g->region_dmax[ra];
				}
				g->table_block = i;
				if (!game_prepare(g, &q, origin, voxel)) {
					fprintf(stderr, "Scene setup failed (line %d)\n", __LINE__);
					return 0;
				}
				SceneDraw* d = &g->draws[g->draw_count++];
				d->fade      = 0;
				d->fraction  = g->screen_fraction;
				if (!view) {
					g->bu.level[2] += ra * g->index_w;
					g->blu.level[2] += ra * g->index_w;
				} else if (!mid_or_fade(g, i, ra, rb, &d->fade, &d->fu)) {
					fprintf(stderr, "Scene setup failed (line %d)\n", __LINE__);
					return 0;
				}
				d->u           = g->u;
				d->lu          = g->lu;
				d->bu          = g->bu;
				d->blu         = g->blu;
				d->light_index = g->light_index;
				d->light_res   = g->light_res;
				/* the light volume's block in the atlas: each size has its own slabs, as deep as the volume, filled row
				 * by row; a new slab starts where the last one ended */
				const int res = d->light_res, per_row = LIGHT_ATLAS_SIZE / res, c = d->light_index;
				if (slab_used[c] == 0 || slab_used[c] == per_row * per_row) {
					slab_z[c]    = atlas_top;
					slab_used[c] = 0;
					atlas_top += res;
				}
				const int k = slab_used[c]++;
				if (atlas_top > LIGHT_ATLAS_DEPTH || i >= MAX_JOBS) {
					fprintf(stderr, "The light atlas is full: explosion %d, light volume %d^3, %d cells deep used\n", i, res, atlas_top);
					for (int e = 0; e <= i; ++e)
						fprintf(stderr, "  explosion %d: %.3f of the screen wide, light %d^3\n", e, g->draws[e].fraction, g->draws[e].light_res);
					return 0;
				}
				const float la[4] = { (float)(k % per_row * res), (float)(k / per_row * res), (float)slab_z[c], (float)res };
				bricks_light_map(&d->bu, &d->u, la, (float)res);
				if (d->fade)
					d->fu.bu = d->bu;
				LightJob* job = view ? &jobs_mid[i] : &g->jobs[i];
				memcpy(job, &d->blu, sizeof(float) * 4 * 9);
				memcpy(job->atlas_offset, la, sizeof la);
				job_sources(g, job, !view ? SHOW_STORED : d->fade ? SHOW_FADE : SHOW_BUILT, ra, view ? rb : ra);
				/* the density's box in camera space: texture axis a is world axis 2 - a */
				float cc[3], half[3];
				for (int a = 0; a < 3; ++a) {
					const int w = 2 - a;
					cc[w]       = origin[w] + (0.5f * (g->box_min[a] + g->box_max[a]) * g->n - 0.5f) * voxel - q.pos[w];
					half[w]     = 0.5f * (g->box_max[a] - g->box_min[a]) * g->n * voxel;
				}
				d->rect = scene_rect(cc, half, g->iw, g->ih, 1.0f, tan_y);
			}
			if (!view) {
				memcpy(g->draws_a, g->draws, sizeof g->draws);
				memcpy(g->jobs_a, g->jobs, sizeof g->jobs);
			}
		}
		g->job_count   = count;
		g->job_count_a = count;
		g->mid_active  = interp;
		/* explosion 0's pair again, for the build pass's weights */
		if (interp) {
			pair_setup(g, 0, 1, grow);
			if (!mid_upload(g)) {
				fprintf(stderr, "Scene setup failed (line %d)\n", __LINE__);
				return 0;
			}
		}
		/* (scene_config) */
		static const int shares[4] = { 1, 2, 3, 5 };
		LightJob         jobs_a[MAX_JOBS];
		memcpy(jobs_a, g->jobs_a, sizeof jobs_a);
		int set_config_ok = 1;
		if (render) {
			/* every frame between two stored frames made and shown at once */
			set_config_ok = scene_config(g, interp ? 5 : 0, count, jobs_mid, jobs_a);
			g->mid_build            = interp;
			AeronCommandBuffer* cmd = set_config_ok ? Aeron_AcquireCommandBuffer() : NULL;
			int                 ok  = cmd && game_record(g, cmd, 0);
			if (!ok && cmd)
				Aeron_CancelCommandBuffer(cmd);
			ok = ok && Aeron_SubmitCommandBuffer(cmd) &&
				 Aeron_ReadRenderTargetRawPixels(g->output, g->render_pixels, (size_t)g->ow * g->oh * 8, (size_t)g->ow * 8);
			Aeron_WaitForGpuIdle();
			g->draw_count = 0;
			return ok;
		}
		/* FLYBY_CAPTURE=<scene>: say so, then draw that scene for 20 s, for a GPU capture (docs/gpu_traces.md) */
		const char* capture = getenv("FLYBY_CAPTURE");
		if (capture && !strcmp(capture, names[sc])) {
			set_config_ok = scene_config(g, interp ? 6 : 0, count, jobs_mid, jobs_a);
			printf("CAPTURE READY %s\n", names[sc]);
			fflush(stdout);
			const uint64_t start = SDL_GetPerformanceCounter();
			while ((SDL_GetPerformanceCounter() - start) / (double)SDL_GetPerformanceFrequency() < 20.0)
				if (game_time(g, 10, 0) < 0) {
					fprintf(stderr, "Scene setup failed (line %d)\n", __LINE__);
					return 0;
				}
			printf("CAPTURE DONE\n");
			fflush(stdout);
		}
		/* FLYBY_POINT_TEST=1 (without FLYBY_INTERP): the cost of point lights on the smoke. Each explosion gets
		 * POINT_LIGHTS_PER_JOB lights around and inside it (the corners of a cube at 60% of its box's half
		 * diagonal, reaching twice that far), and the cases below are timed in turn, like the configurations.
		 * FLYBY_POINT_TEST=offsets: the same, for the march's sample offsets (thin.z) off and on. */
		if (getenv("FLYBY_POINT_TEST") && !interp) {
			/* lights, steps toward them, the extra read, the offsets' width */
			static const int point_cases[][5]  = { { 0, 0, 0, 0, 0 }, { 1, 0, 0, 0, 0 }, { 4, 0, 0, 0, 0 }, { 8, 0, 0, 0, 0 },
												   { 1, 6, 0, 0, 0 }, { 4, 6, 0, 0, 0 }, { 8, 6, 0, 0, 0 }, { 0, 0, 1, 0, 0 } };
			static const int offset_cases[][5] = { { 0, 0, 0, 0, 0 }, { 0, 0, 0, 1, 0 }, { 0, 0, 0, 2, 0 } };   /* 2: on every axis, a cost test */
			/* FLYBY_POINT_TEST=temperature: the temperature read from the next coarser level, off and on (with offsets) */
			static const int temp_cases[][5]   = { { 0, 0, 0, 1, 0 }, { 0, 0, 0, 1, 1 }, { 0, 0, 0, 1, 2 } };
			const int        temperature       = !strcmp(getenv("FLYBY_POINT_TEST"), "temperature");
			const int        offsets           = !strcmp(getenv("FLYBY_POINT_TEST"), "offsets");
			const int(*cases)[5] = temperature ? temp_cases : offsets ? offset_cases : point_cases;
			const int ncases     = temperature ? 3 : offsets ? (int)(sizeof offset_cases / sizeof offset_cases[0]) : (int)(sizeof point_cases / sizeof point_cases[0]);
			PointLightGPU    lights[MAX_JOBS * POINT_LIGHTS_PER_JOB];
			const float      size_m     = g->n * voxel;
			memset(lights, 0, sizeof lights);
			for (int i = 0; i < count; ++i) {
				const float* lo = g->region_box[reg_a[i]][0];
				const float* hi = g->region_box[reg_a[i]][1];
				float        c[3], h = 0.0f;
				for (int a = 0; a < 3; ++a) {
					c[a] = 0.5f * (lo[a] + hi[a]);
					h += 0.25f * (hi[a] - lo[a]) * (hi[a] - lo[a]);
				}
				h = sqrtf(h);
				for (int k = 0; k < POINT_LIGHTS_PER_JOB; ++k) {
					PointLightGPU* l     = &lights[i * POINT_LIGHTS_PER_JOB + k];
					const float    dir[3] = { (k & 1) ? 0.577f : -0.577f, (k & 2) ? 0.577f : -0.577f, (k & 4) ? 0.577f : -0.577f };
					const float    range = 2.0f * h * size_m;
					for (int a = 0; a < 3; ++a)
						l->position_range[a] = c[a] + 0.6f * h * dir[a];
					l->position_range[3] = 1.0f / (range * range);
					l->color[0] = 5000.0f, l->color[1] = 4000.0f, l->color[2] = 3000.0f, l->color[3] = 2.0f;
				}
			}
			if (!Aeron_UploadBufferData(g->point_lights_buffer, 0, lights, (uint32_t)(sizeof lights[0] * count * POINT_LIGHTS_PER_JOB)))
				return 0;
			double point_rounds[8][5], point_empty[5];
			set_config_ok = scene_config(g, 0, count, jobs_mid, jobs_a);
			const uint64_t t0 = SDL_GetPerformanceCounter();
			for (int i = 0; i < 50 && (SDL_GetPerformanceCounter() - t0) * 1000.0 / SDL_GetPerformanceFrequency() < 250.0; ++i)
				if (!set_config_ok || game_time(g, 10, 0) < 0)
					return 0;
			for (int r = 0; r < 5; ++r)
				if ((point_empty[r] = game_time(g, 20, 1)) < 0)
					return 0;
			qsort(point_empty, 5, sizeof point_empty[0], cmp_double);
			for (int r = 0; r < 5; ++r)
				for (int c = 0; c < ncases; ++c) {
					for (int i = 0; i < count; ++i) {
						LightJob* job       = &g->jobs[i];
						const SceneDraw* d  = &g->draws[i];
						const float cell_m  = 2.0f * fmaxf(fmaxf(d->blu.half_size[0], d->blu.half_size[1]), d->blu.half_size[2]) * size_m /
											 (float)(d->light_res - 1);
						const float pl[4]   = { (float)(i * POINT_LIGHTS_PER_JOB), (float)cases[c][0], size_m, (float)cases[c][1] };
						const float pp[4]   = { prm[i].k * g->region_dmax[reg_a[i]], 1.0f, 24.0f * i, 0.25f * cell_m * cell_m };
						memcpy(job->point_lights, pl, sizeof pl);
						memcpy(job->point_params, pp, sizeof pp);
						g->draws[i].bu.thin[1] = (float)cases[c][2];
						g->draws[i].bu.thin[2] = (float)cases[c][3];
						/* only where the finest level is drawn (temp_level filled in) */
						g->draws[i].bu.temp_level[3] = g->draws[i].bu.temp_level[0] > 0.0f ? (float)cases[c][4] : 0.0f;
					}
					if (!game_upload_jobs(g) || (point_rounds[c][r] = game_time(g, 20, 0)) < 0)
						return 0;
				}
			printf("POINT frame %d %-10s (%d explosions, light volumes %d^3):", frame, names[sc], count, g->draws[0].light_res);
			for (int c = 0; c < ncases; ++c) {
				qsort(point_rounds[c], 5, sizeof point_rounds[c][0], cmp_double);
				printf(" | %d lights, %d steps%s%s %.3f %.3f", cases[c][0], cases[c][1], cases[c][2] ? ", extra read" : "",
					   cases[c][3] == 2 ? ", offsets everywhere" : cases[c][3] ? (cases[c][4] == 2 ? ", offsets, BC4 density and coarse temperature" : cases[c][4] ? ", offsets, coarse temperature" : ", offsets") : "", point_rounds[c][2] - point_empty[2], point_rounds[c][3] - point_rounds[c][1]);
			}
			printf("\n");
			fflush(stdout);
			for (int i = 0; i < count; ++i)
				g->draws[i].bu.thin[1] = 0.0f, g->draws[i].bu.thin[2] = g->bu.thin[2], g->draws[i].bu.temp_level[3] = g->bu.temp_level[3];
			set_config_ok = scene_config(g, 0, count, jobs_mid, jobs_a);
		}
		/* Kept short, so the GPU doesn't heat up: one warm-up and one empty frame for the scene, then the
		 * configurations in turn, 5 rounds of 20 frames each; per configuration the median round, and the spread of the
		 * middle three. */
		const int configs = interp ? 7 : 1;
		double    split_ms[7][2] = { { 0 } }, rounds[7][5], empty_rounds[5], empty = 0.0;
		set_config_ok = scene_config(g, 0, count, jobs_mid, jobs_a);
		const uint64_t start = SDL_GetPerformanceCounter();
		for (int i = 0; i < 50 && (SDL_GetPerformanceCounter() - start) * 1000.0 / SDL_GetPerformanceFrequency() < 250.0; ++i)
			if (!set_config_ok || game_time(g, 10, 0) < 0) {
				fprintf(stderr, "Scene setup failed (line %d)\n", __LINE__);
				return 0;
			}
		for (int r = 0; r < 5; ++r)
			if ((empty_rounds[r] = game_time(g, 20, 1)) < 0) {
				fprintf(stderr, "Scene setup failed (line %d)\n", __LINE__);
				return 0;
			}
		qsort(empty_rounds, 5, sizeof empty_rounds[0], cmp_double);
		empty = empty_rounds[2];
		for (int r = 0; r < 5; ++r)
			for (int c = 0; c < configs; ++c) {
				set_config_ok = scene_config(g, c, count, jobs_mid, jobs_a);
				if (!set_config_ok || (rounds[c][r] = game_time(g, 20, 0)) < 0) {
					fprintf(stderr, "Scene setup failed (line %d)\n", __LINE__);
					return 0;
				}
			}
		for (int c = 0; c < configs; ++c) {
			qsort(rounds[c], 5, sizeof rounds[c][0], cmp_double);
			split_ms[c][0] = rounds[c][2] - empty;
			split_ms[c][1] = rounds[c][3] - rounds[c][1];
		}
		printf("SCENE frame %d %-10s %dx%d (%d explosions, frames", frame, names[sc], g->iw, g->ih, count);
		for (int i = 0; i < count; ++i)
			printf(" %d", stage[i]);
		printf(", baked in %.1f s): %.3f ms for the explosions' stored frames (empty frame %.3f); light volumes", bake_s, split_ms[0][0],
			   empty);
		for (int i = 0; i < count; ++i)
			printf(" %d", g->draws[i].light_res);
		printf(", steps of %.2f m\n", g->draws[0].bu.march[0]);
		if (interp) {
			int faded = 0;
			for (int i = 0; i < count; ++i)
				faded += g->draws[i].fade;
			/* ms for the explosions (the empty frame subtracted), then the spread of the middle three rounds */
			printf("SPLIT frame %d %-10s (%d of %d cross-faded, explosion 0 %.2f of the screen wide): stored A %.3f %.3f", frame,
				   names[sc], faded, count, g->draws[0].fraction, split_ms[0][0], split_ms[0][1]);
			for (int k = 0; k < 4; ++k)
				printf(" | A + 1/%d of the build %.3f %.3f", shares[k], split_ms[1 + k][0], split_ms[1 + k][1]);
			printf(" | built %.3f %.3f | mixed %.3f %.3f | %d bricks, %d with flames, baked in %.1f ms, slots handed out in %.3f ms\n",
				   split_ms[5][0], split_ms[5][1], split_ms[6][0], split_ms[6][1], g->mid_count, g->mid_flame_slots, g->mid_bake_ms,
				   g->mid_plan_ms);
		}
		fflush(stdout);
	}
	g->draw_count = 0;
	return 1;
}

/* Milliseconds per frame over `frames` frames with GAME_FRAMES_IN_FLIGHT in flight (wall-clock, limited by the
 * GPU, as volume_bench). */
static double game_time(Game* g, int frames, int empty) {
	AeronGpuFence* pending[GAME_FRAMES_IN_FLIGHT] = { 0 };
	const uint64_t start                           = SDL_GetPerformanceCounter();
	int            ok                              = 1;
	for (int f = 0; f < frames && ok; ++f) {
		Aeron_PumpEvents();
		AeronGpuFence** slot = &pending[f % GAME_FRAMES_IN_FLIGHT];
		if (*slot) {
			ok = Aeron_WaitForGpuFence(*slot);
			Aeron_ReleaseGpuFence(*slot);
			*slot = NULL;
		}
		AeronCommandBuffer* cmd = Aeron_AcquireCommandBuffer();
		if (!cmd || !game_record(g, cmd, empty)) {
			if (cmd)
				Aeron_CancelCommandBuffer(cmd);
			ok = 0;
			break;
		}
		*slot = Aeron_SubmitCommandBufferAndAcquireFence(cmd);
		ok    = *slot != NULL;
	}
	for (int i = 0; i < GAME_FRAMES_IN_FLIGHT; ++i)
		if (pending[i]) {
			ok = Aeron_WaitForGpuFence(pending[i]) && ok;
			Aeron_ReleaseGpuFence(pending[i]);
		}
	const double ms = (SDL_GetPerformanceCounter() - start) * 1000.0 / SDL_GetPerformanceFrequency();
	return ok ? ms / frames : -1.0;
}

/* FLYBY_DUMP=<dir>: a stored frame as the asset would hold it, to measure its size on disk: <dir>/fFFF_bc5.bin (the
 * BC5 blocks brick by brick, in slot order: 12 slices of 3 x 3 blocks each), fFFF_bc4.bin (the flame bricks' BC4
 * blocks, the same way), fFFF_index.bin (the index, then the flame index) and fFFF_glow.bin (frames with flames). */
static int game_dump_bricks(const Game* g, const char* dir, int frame) {
	const int   blocks = ATLAS_TEXELS / 4, AS = ATLAS_SLOTS;
	const char* names[4] = { "bc5", "bc4", "index", "glow" };
	int         ok       = 1;
	for (int part = 0; part < 4 && ok; ++part) {
		if (part == 3 && !g->flame_slots_used)
			break;
		char path[1024];
		snprintf(path, sizeof path, "%s/f%03d_%s.bin", dir, frame, names[part]);
		FILE* out = fopen(path, "wb");
		ok        = out != NULL;
		if (part < 2) {
			const int      count = part ? g->flame_slots_used : g->slots_used, bytes = part ? 8 : 16;
			const uint8_t* bc    = part ? g->atlas_fl_bc : g->atlas_dt_bc;
			for (int slot = 0; slot < count && ok; ++slot) {
				int place[3];
				slot_place(slot, place);
				const int su = place[0], sv = place[1], sw = place[2];
				for (int z = sw * SLOT; z < sw * SLOT + SLOT && ok; ++z)
					for (int by = sv * 3; by < sv * 3 + 3 && ok; ++by)
						ok = fwrite(bc + (((size_t)z * blocks + by) * blocks + su * 3) * bytes, bytes, 3, out) == 3;
			}
		} else if (part == 2) {
			const size_t size = (size_t)g->index_w * g->level_nb[0] * g->level_nb[0] * 4;
			ok = fwrite(g->index_data, 1, size, out) == size && fwrite(g->flame_index_data, 1, size, out) == size;
		} else {
			const size_t size = (size_t)g->glow_size * g->glow_size * g->glow_size * (g->glow_u8 ? 4 : 8);
			ok                = fwrite(g->glow_data, 1, size, out) == size;
		}
		if (out)
			ok = !fclose(out) && ok;
	}
	return ok;
}

/* Frame `frame`'s grids (density, temperature, flames) into grid[], and the flames blurred for the glow; tmp and
 * scratch are made at the first frame's size. */
static int load_frame(const char* dir, int frame, float* grid[], int* n, float** tmp, uint16_t** scratch, float voxel) {
	static const char* names[3] = { "density", "temperature", "flames" };
	char               path[1024];
	int                ok = 1;
	for (int g = 0; g < 3 && ok; ++g) {
		int gn = 0;
		snprintf(path, sizeof path, "%s/f%03d_%s.npy", dir, frame, names[g]);
		free(grid[g]);
		grid[g] = load_npy_f16(path, &gn);
		ok      = grid[g] && (*n == 0 || gn == *n);
		*n      = gn;
	}
	const size_t count = (size_t)*n * *n * *n;
	for (int g = G_TAU; g < G_GRIDS && ok; ++g)
		if (!grid[g])
			ok = (grid[g] = malloc(count * sizeof(float))) != NULL;
	if (ok && !*tmp)
		ok = (*tmp = malloc(count * sizeof(float))) && (*scratch = malloc(count * 2));
	float flames_max = 0.0f;
	for (size_t i = 0; ok && i < count; ++i)
		flames_max = fmaxf(flames_max, grid[G_FLAMES][i]);
	for (int g = 0; g < GLOWS && ok; ++g) {
		if (flames_max > 0.0f)
			ok = gaussian_filter(grid[G_FLAMES], grid[G_GLOW0 + g], *tmp, *n, g_glow_m[g] / voxel);
		else
			memset(grid[G_GLOW0 + g], 0, count * sizeof(float));
	}
	return ok;
}

int main(int argc, char** argv) {
	if (argc != 6) {
		fprintf(stderr, "Usage: volume_flyby_gpu GRIDS_DIR PARAMS_DIR OUT_DIR WIDTH HEIGHT\n");
		return 2;
	}
	const char* grids_dir  = argv[1];
	const char* params_dir = argv[2];
	const char* out_dir    = argv[3];
	const int   W = atoi(argv[4]), H = atoi(argv[5]);
	if (W <= 0 || H <= 0 || W > 8192 || H > 8192)
		return 2;
	SDL_CreateDirectory(out_dir);

	char   path[1024];
	size_t size = 0;
	snprintf(path, sizeof path, "%s/meta.json", grids_dir);
	char* meta = read_file(path, &size);
	if (!meta)
		return 1;
	const float origin[3] = { json_number(meta, "\"origin\"", 0), json_number(meta, "\"origin\"", 1), json_number(meta, "\"origin\"", 2) };
	if (getenv("FLYBY_PACK") && !pack_open(getenv("FLYBY_PACK")))
		return 1;
	if (getenv("FLYBY_AXES")) {
		size_t axes_size = 0;
		char*  axes      = read_file(getenv("FLYBY_AXES"), &axes_size);
		if (!axes) {
			fprintf(stderr, "FLYBY_AXES %s: not read\n", getenv("FLYBY_AXES"));
			return 1;
		}
		g_temp_offset = json_number(axes, "\"temperature_offset\"", 0);
		g_temp_top    = json_number(axes, "\"temperature_top\"", 0);
		g_flames_top  = json_number(axes, "\"flames_top\"", 0);
		for (int g = 0; g < GLOWS; ++g)
			g_glow_m[g] = json_number(axes, "\"glow_m\"", g);
		const float glow_albedo = json_number(axes, "\"glow_albedo\"", 0);
		SDL_free(axes);
		if (!(g_temp_offset > 0) || !(g_temp_top > 0) || !(g_flames_top > 0) || !(g_glow_m[0] > 0) || !(g_glow_m[2] > 0)) {
			fprintf(stderr, "FLYBY_AXES: missing values\n");
			return 1;
		}
		if (glow_albedo > 0.5f) {
			fprintf(stderr, "FLYBY_AXES: tables fitted with the glow times the albedo, which the shaders don't draw\n");
			return 1;
		}
		printf("AXES temperature to %.0f (offset %.0f), flames to %.2f, glow blurs %.1f %.1f %.1f m\n", g_temp_top, g_temp_offset,
			   g_flames_top, g_glow_m[0], g_glow_m[1], g_glow_m[2]);
	}
	const float voxel     = json_number(meta, "\"voxel\"", 0);
	SDL_free(meta);
	if (!(voxel > 0)) {
		fprintf(stderr, "meta.json: no voxel size\n");
		return 1;
	}

	AeronConfig startup = { .org_name = "OpenXWA", .app_name = "VolumeFlybyGpu", .window_title = "volume fly-by",
							.window_width = 640, .window_height = 360, .window_hidden = 1, .logical_width = W,
							.logical_height = H, .shader_path = VOLUME_BENCH_SHADER_DIR };
	SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
	if (!Aeron_Init(&startup))
		return 1;

	AeronShader* vs = Aeron_CreateShader(&(AeronShaderDesc) { .name = "fullscreen.vert", .stage = AERON_SHADER_STAGE_VERTEX });
	AeronShader* fs = Aeron_CreateShader(&(AeronShaderDesc) { .name = "volume_flyby.frag", .stage = AERON_SHADER_STAGE_FRAGMENT,
															  .sampler_count = 8, .uniform_buffer_count = 1 });
	AeronGraphicsPipeline* pipe = vs && fs ? Aeron_CreateGraphicsPipeline(&(AeronGraphicsPipelineDesc) {
												 .vertex_shader = vs, .fragment_shader = fs, .primitive_type = AERON_PRIMITIVE_TRIANGLES,
												 .cull_mode = AERON_CULL_NONE, .color_format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT })
										   : NULL;
	AeronSampler* linear = Aeron_CreateSampler(&(AeronSamplerDesc) { .min_filter = AERON_FILTER_LINEAR, .mag_filter = AERON_FILTER_LINEAR,
																	 .mip_filter = AERON_FILTER_NEAREST, .address_u = AERON_ADDRESS_CLAMP_TO_EDGE,
																	 .address_v = AERON_ADDRESS_CLAMP_TO_EDGE,
																	 .address_w = AERON_ADDRESS_CLAMP_TO_EDGE, .max_lod = 0.0f });
	AeronSampler* point = Aeron_CreateSampler(&(AeronSamplerDesc) { .min_filter = AERON_FILTER_NEAREST, .mag_filter = AERON_FILTER_NEAREST,
																	.mip_filter = AERON_FILTER_NEAREST, .address_u = AERON_ADDRESS_CLAMP_TO_EDGE,
																	.address_v = AERON_ADDRESS_CLAMP_TO_EDGE,
																	.address_w = AERON_ADDRESS_CLAMP_TO_EDGE, .max_lod = 0.0f });
	AeronTexture* tables = Aeron_CreateTexture(&(AeronTextureDesc) { .width = TABLE_ENTRIES, .height = 1, .mip_count = 1,
																	 .format = AERON_TEXTURE_FORMAT_RGBA32_FLOAT,
																	 .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																	 .debug_name = "fly-by tables" });
	AeronRenderTarget* target = Aeron_CreateRenderTarget(&(AeronRenderTargetDesc) { .width = W, .height = H,
																					.format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT,
																					.debug_name = "fly-by frame" });
	int ok = pipe && linear && point && tables && target;
	/* FLYBY_SHADER=game: the game version, drawn at FLYBY_SCALE of the output size (0.5 by default) and scaled up;
	 * FLYBY_TIME=1 also times its GPU work per frame. */
	const char* shader    = getenv("FLYBY_SHADER");
	const int   game_mode = shader && !strcmp(shader, "game");
	const char* scale_env = getenv("FLYBY_SCALE");
	const int   timing    = getenv("FLYBY_TIME") && !strcmp(getenv("FLYBY_TIME"), "1");
	static Game game; /* large: the built bricks' list */
	if (ok && game_mode)
		ok = create_game(&game, vs, linear, point, target, W, H, scale_env ? (float)atof(scale_env) : 0.5f);
	double empty_ms = -1.0;

	if (!ok)
		fprintf(stderr, "Cannot create the pipeline or textures: %s\n", Aeron_RenderLastError());

	/* The grids' textures are made once, at the first frame's size, and reused: textures destroyed between frames
	 * broke later command buffers in volume_bench. */
	AeronTexture* grid_tex[G_GRIDS] = { 0 };
	float*        grid[G_GRIDS]     = { 0 };
	float*        tmp               = NULL;
	uint16_t*     scratch           = NULL;
	int           n                 = 0;
	uint16_t*     pixels            = malloc((size_t)W * H * 8);
	float*        rgb               = malloc((size_t)W * H * 12);
	ok                              = ok && pixels && rgb;

	const char* only = getenv("FLYBY_ONLY");
	int         drawn = 0;
	for (int f = only ? atoi(only) : 0; ok && f < 10000; ++f) {
		snprintf(path, sizeof path, "%s/params_%04d.bin", params_dir, f);
		size_t  psize = 0;
		Params* p     = SDL_LoadFile(path, &psize);
		if (!p)
			break;
		if (psize != sizeof(Params)) {
			fprintf(stderr, "%s: %zu bytes, expected %zu\n", path, psize, sizeof(Params));
			SDL_free(p);
			ok = 0;
			break;
		}
		const uint64_t t_start = SDL_GetPerformanceCounter();
		memset(pixels, 0, (size_t)W * H * 8);
		if (p->has_volume > 0.5f) {
			/* FLYBY_INTERP: an odd frame is built from the frames before and after it, which the game block loads */
			const int gf  = (int)p->grid_frame;
			int       mid = 0;
			if (game_mode && game.interp && game.bricks && gf % 2 && gf >= 3) {
				snprintf(path, sizeof path, "%s/f%03d_density.npy", grids_dir, gf + 1);
				mid = SDL_GetPathInfo(path, NULL);
			}
			/* the game version loads its frames itself (bake_region) */
			if (!game_mode)
				ok = load_frame(grids_dir, gf, grid, &n, &tmp, &scratch, voxel);
			for (int g = 0; g < G_GRIDS && ok && !game_mode; ++g)
				if (!grid_tex[g])
					ok = (grid_tex[g] = Aeron_CreateTexture(&(AeronTextureDesc) { .width = n, .height = n, .depth = n, .mip_count = 1,
																				 .format = AERON_TEXTURE_FORMAT_R16_FLOAT,
																				 .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																				 .debug_name = "fly-by grid" })) != NULL;
			if (ok && !game_mode) {
				/* the optical depth toward +X, half of each voxel's own included */
				const float s_scale = p->k * voxel;
				for (int yz = 0; yz < n * n; ++yz) {
					double acc = 0.0;
					for (int x = n - 1; x >= 0; --x) {
						float s = grid[G_DENSITY][(size_t)x * n * n + yz] * s_scale;
						acc += s;
						grid[G_TAU][(size_t)x * n * n + yz] = (float)(acc - 0.5 * s);
					}
				}
			}
			double game_ms = -1.0;
			if (ok && game_mode) {
				Loader      ld           = { grids_dir, getenv("FLYBY_STAGE_PARAMS") ? getenv("FLYBY_STAGE_PARAMS") : params_dir,
											 grid, &n, &tmp, &scratch, voxel };
				const char* render_scene = getenv("FLYBY_RENDER_SCENE");
				/* FLYBY_INTERP_S: another time between two stored frames, for checks (0 must draw frame A) */
				game.mid_s         = getenv("FLYBY_INTERP_S") ? (float)atof(getenv("FLYBY_INTERP_S")) : 0.5f;
				game.render_pixels = pixels;
				if (ok && (getenv("FLYBY_SCENES") || render_scene))
					ok = game_run_scenes(&game, &ld, p, origin, voxel, gf);
				if (ok && !render_scene) {
					/* The fly-by's explosion: frame gf in region 0, or with FLYBY_INTERP for an odd frame, gf - 1 and gf + 1
					 * in regions 0 and 1 and the frame between them, with the tables of frame gf (in a game, the tables of
					 * the stored frames blended). */
					Params q        = *p;
					game.mid_active = game.mid_build = mid;
					game.mid_part = game.fade_single = 0;
					game.draw_count                  = 0;
					game.table_block                 = 0;
					regions_reset(&game);
					ok = bake_region(&game, &ld, p, mid ? gf - 1 : gf, 0, 0) && (!mid || bake_region(&game, &ld, p, gf + 1, 1, 0)) &&
						 bricks_upload_atlases(&game);
					if (ok && !mid && getenv("FLYBY_DUMP"))
						ok = game_dump_bricks(&game, getenv("FLYBY_DUMP"), gf);
					if (ok && mid) {
						ok = mid_load_velocity(&game, gf - 1);
						pair_setup(&game, 0, 1, game.vel_scale * fmaxf(game.mid_s, 1.0f - game.mid_s));
						/* the built frame's bricks per level, as the bake would store them for this pair */
						ok = ok && mid_bake(&game);
						memcpy(game.box_min, game.box_mid[0], sizeof game.box_min);
						memcpy(game.box_max, game.box_mid[1], sizeof game.box_max);
						q.density_max = game.dmax_mid;
					} else
						q.density_max = game.region_dmax[0];
					ok = ok && game_prepare(&game, &q, origin, voxel);
					/* the albedo table's density coordinate is the density over the densest value the fit used
					 * (the params', gpu_flyby.py's DMAX_GRIDS), not over this grid's own, which it's stored in */
					if (ok && !mid && p->density_max > 0.0f)
						game.bu.thin[3] = game.region_dmax[0] / p->density_max;
					if (ok && mid) {
						mid_begin(&game);
						ok = mid_or_fade(&game, 0, 0, 1, &game.fade_single, &game.fu) && mid_upload(&game);
					}
					if (ok) {
						game_single_job(&game);
						ok = game_upload_jobs(&game);
					}
					AeronCommandBuffer* cmd = ok ? Aeron_AcquireCommandBuffer() : NULL;
					ok                      = cmd && game_record(&game, cmd, 0);
					if (!ok && cmd)
						Aeron_CancelCommandBuffer(cmd);
					ok = ok && Aeron_SubmitCommandBuffer(cmd);
					ok = ok && Aeron_ReadRenderTargetRawPixels(target, pixels, (size_t)W * H * 8, (size_t)W * 8);
					Aeron_WaitForGpuIdle();
					if (ok && timing) {
						game_ms = game_measure(&game, &empty_ms);
						ok      = game_ms > -0.5;
					}
					if (ok && mid)
						printf("MID %d: built from frames %d and %d at s %.2f, %s: %d bricks, %d with flames, %.2f MB uncompressed (RG8 %.2f, "
							   "R8 flames %.2f), baked in %.1f ms, slots handed out in %.3f ms\n",
							   f, gf - 1, gf + 1, game.mid_s, game.fade_single ? "cross-faded in the march"
																	: game.flow_dir   ? "moved along the flow"
																					  : "cross-faded",
							   game.mid_count, game.mid_flame_slots, (game.mid_slots * 2.0 + game.mid_flame_slots) * SLOT * SLOT * SLOT / 1e6,
							   game.mid_slots * 2.0 * SLOT * SLOT * SLOT / 1e6, game.mid_flame_slots * 1.0 * SLOT * SLOT * SLOT / 1e6,
							   game.mid_bake_ms, game.mid_plan_ms);
					if (ok && !mid) {
						const double bricks_b = game.slots_used * SLOT * SLOT * SLOT * 1.0, flames_b = game.flame_slots_used * SLOT * SLOT * SLOT * 0.5;
						const double index_b  = 2.0 * game.index_w * game.level_nb[0] * game.level_nb[0] * 4.0;
						const double glow_b   = game.flame_slots_used ? (double)game.glow_size * game.glow_size * game.glow_size * (game.glow_u8 ? 4 : 8) : 0.0;
						printf("BRICKS %d: %d bricks, %d with flames, %.2f MB (BC5 density and temperature %.2f, BC4 flames %.2f, indexes %.2f, "
							   "glow %.2f); per level (with flames):",
							   f, game.slots_used, game.flame_slots_used, (bricks_b + flames_b + index_b + glow_b) / 1e6, bricks_b / 1e6,
							   flames_b / 1e6, index_b / 1e6, glow_b / 1e6);
						for (int L = 0; L < game.levels; ++L)
							printf(" %d (%d)", game.level_slots[L], game.level_flame_slots[L]);
						printf("\n");
					}
					if (ok)
						printf("GAME %d: lod %.2f, step %.2f m, light %d^3%s", f, game.u.march[2], game.u.march[0], game.light_res, timing ? "" : "\n");
					if (ok && timing)
						printf(", %.3f ms (light pass + march + scale up, less %.3f ms for an empty frame)\n", game_ms, empty_ms);
				}
			}
			if (!game_mode) {
				for (int g = 0; g < G_GRIDS && ok; ++g)
					ok = upload_grid(grid_tex[g], grid[g], n, scratch);
				ok = ok && Aeron_UploadTextureData(&(AeronTextureUploadDesc) { .texture = tables, .width = TABLE_ENTRIES, .height = 1,
																			   .raw_data = p->tables, .raw_size = sizeof p->tables });
				FlybyUniforms u = {
					.camera_pos     = { p->pos[0], p->pos[1], p->pos[2], 0 },
					.camera_right   = { p->right[0] * p->tan_half, p->right[1] * p->tan_half, p->right[2] * p->tan_half, 0 },
					.camera_up      = { p->up[0] * p->tan_half * H / W, p->up[1] * p->tan_half * H / W, p->up[2] * p->tan_half * H / W, 0 },
					.camera_forward = { p->forward[0], p->forward[1], p->forward[2], 0 },
					.viewport       = { 2.0f / W, 2.0f / H, 0, 0 },
					.grid           = { origin[0], origin[1], origin[2], voxel },
					.march          = { p->t0, p->step, p->steps, p->k },
					/* w: FLYBY_JITTER, each sample moved by a random offset of up to that many voxels along each axis */
					.volume         = { (float)n, p->density_max, 1.0f / n, getenv("FLYBY_JITTER") ? (float)atof(getenv("FLYBY_JITTER")) : 0.0f },
					.axes           = { g_temp_offset, 1.0f / log2f(1.0f + g_temp_top / g_temp_offset), 1.0f / g_flames_top, 0 },
					.tints          = { p->tints[0], p->tints[1], p->tints[2], 0 },
					.alphas         = { p->alphas[0], p->alphas[1], p->alphas[2], 0 },
				};
				memcpy(u.mix, p->mix, sizeof p->mix);
				AeronCommandBuffer* cmd  = ok ? Aeron_AcquireCommandBuffer() : NULL;
				AeronRenderPass*    pass = cmd ? Aeron_BeginRenderPass(&(AeronRenderPassDesc) {
													 .color_target = target, .viewport = { 0, 0, W, H }, .clear_color = 1,
													 .command_buffer = cmd, .debug_label = "fly-by" })
											   : NULL;
				ok = pass != NULL;
				if (ok) {
					Aeron_BindGraphicsPipeline(pass, pipe);
					for (int g = 0; g < G_GRIDS; ++g)
						Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, g, grid_tex[g], linear);
					Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 7, tables, point);
					Aeron_BindUniformData(pass, AERON_SHADER_STAGE_FRAGMENT, 0, &u, sizeof u);
					Aeron_Draw(pass, 3, 0);
					Aeron_EndRenderPass(pass);
					ok = Aeron_SubmitCommandBuffer(cmd);
				} else if (cmd)
					Aeron_CancelCommandBuffer(cmd);
				ok = ok && Aeron_ReadRenderTargetRawPixels(target, pixels, (size_t)W * H * 8, (size_t)W * 8);
				Aeron_WaitForGpuIdle();
			}
		}
		for (size_t i = 0; ok && i < (size_t)W * H; ++i)
			for (int c = 0; c < 3; ++c)
				rgb[i * 3 + c] = half_to_float(pixels[i * 4 + c]);
		snprintf(path, sizeof path, "%s/%04d.rgbf", out_dir, f);
		FILE* out = ok ? fopen(path, "wb") : NULL;
		ok        = out && fwrite(rgb, 12, (size_t)W * H, out) == (size_t)W * H;
		if (out)
			ok = !fclose(out) && ok;
		SDL_free(p);
		if (ok) {
			++drawn;
			printf("FRAME %d (%.2f s)\n", f, (SDL_GetPerformanceCounter() - t_start) / (double)SDL_GetPerformanceFrequency());
			fflush(stdout);
		}
		if (only)
			break;
	}
	if (!ok)
		fprintf(stderr, "Failed: %s\n", Aeron_RenderLastError());

	for (int g = 0; g < G_GRIDS; ++g) {
		Aeron_DestroyTexture(grid_tex[g]);
		free(grid[g]);
	}
	free(tmp);
	free(scratch);
	free(pixels);
	free(rgb);
	Aeron_DestroyRenderTarget(target);
	Aeron_DestroyTexture(tables);
	Aeron_DestroySampler(linear);
	Aeron_DestroySampler(point);
	Aeron_DestroyGraphicsPipeline(pipe);
	Aeron_DestroyShader(fs);
	Aeron_DestroyShader(vs);
	Aeron_Shutdown();
	printf("FLYBY GPU done: %d frames\n", drawn);
	return ok ? 0 : 1;
}
