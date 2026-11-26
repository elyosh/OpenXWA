/*
 * volume_bench: how long the GPU takes to draw explosions at 4K, as volumes
 * and as impostors.
 *
 * Step 0 of the explosion work (docs/explosion_impostor_plan.md, item 5).
 *
 * Volumes use real EmberGen density, exported by
 * explosion_bakes/scripts/step0/volbench_data2.py. Each frame of each
 * explosion:
 *   - a compute pass writes its light volume (volume_bench_light.comp): the
 *     sun's light through the smoke times the albedo, at 64^3, 32^3 or 16^3
 *     by the explosion's size on screen;
 *   - the fragment shader (volume_bench_march.frag) marches the frame's box
 *     with brick skipping, at the level of detail of its size on screen;
 *   - a smaller target is scaled up to 3840 x 2160 (bilinear).
 * Impostors use a stand-in shader with the planned shader's 22 texture reads
 * (volume_bench_impostor.frag), on placeholder BC7 and BC5 data of the
 * planned sizes, at full size.
 *
 * Scenes, with the camera at the origin looking down +z, 90 degrees wide:
 *   - close: one explosion 1.5 R from the camera, as at the fly-by's close pass;
 *   - very_close: one explosion whose front is 46 m away, filling the screen;
 *   - medium6: 6 explosions, each about 20% of the screen's width;
 *   - small20: 20 explosions, each about 5% of the screen's width.
 *
 * The time of a run is the time per frame with 3 frames in flight, less the
 * time of the same frame with nothing drawn. SDL GPU has no timestamps, so
 * this is wall-clock time of a loop limited by the GPU. Each measure warms up
 * for at least WARMUP_MS, then takes the median of SAMPLE_COUNT runs.
 * VB_ONLY=impostor measures only the impostor's scenes, each less an empty
 * frame measured right before it.
 *
 * Usage: volume_bench DATA_DIR OUT_DIR
 */

#include "aeron/main.h"
#include "aeron/aeron.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define OUT_W 3840
#define OUT_H 2160
#define MAX_EXPLOSIONS 20
#define FRAMES_IN_FLIGHT 3
#define SAMPLE_FRAMES 30
#define SAMPLE_COUNT 5
#define WARMUP_MS 250.0

/* EmberGen's domain: 416 voxels of 0.5 m. */
#define HALF_SIZE 104.0f
/* Extinction per unit of density and metre, from the step 0 fits. */
#define DENSITY_K 2.11f
#define BRICKS 52
#define TAN_X 1.0f
#define TAN_Y ((float)OUT_H / (float)OUT_W)

/* The impostor's placeholder textures. */
#define IMP_PAGE 2048
#define IMP_LAYERS 12
#define IMP_FLOW 512
#define IMP_TILE 384

typedef struct Explosion {
	float x, y, z;
} Explosion;

typedef struct Scene {
	const char* name;
	int         count;
	Explosion   explosions[MAX_EXPLOSIONS];
} Scene;

typedef struct MarchUniforms {
	float camera_pos[4], camera_right[4], camera_up[4], camera_forward[4];
	float viewport[4], box[4], density_min[4], density_max[4], march[4], bricks[4];
} MarchUniforms;

typedef struct LightUniforms {
	float density_min[4], density_max[4], sun_step[4], params[4], sun[4];
} LightUniforms;

typedef struct ImpostorUniforms {
	float camera_pos[4], camera_right[4], camera_up[4], camera_forward[4];
	float viewport[4], sphere[4], view_dir[3][4], tile[3][4], layer[3][4], sun[4];
} ImpostorUniforms;

typedef struct Volume {
	AeronTexture* density;
	AeronTexture* distance;
	int           res, mips;
	float         density_max, box_min[3], box_max[3], radius;
} Volume;

typedef struct Bench {
	AeronShader *          fullscreen_vs, *march_fs, *upsample_fs, *impostor_fs;
	AeronGraphicsPipeline *march_pipe, *upsample_pipe, *impostor_pipe;
	AeronComputePipeline*  light_pipe;
	AeronSampler *         linear, *point, *trilinear;
	AeronTexture*          fire_table;
	AeronTexture *         imp_fire, *imp_light, *imp_light2, *imp_flow, *scene_depth;
	AeronRenderTarget*     output;
	AeronRenderTarget*     scaled[3];
	int                    scaled_w[3], scaled_h[3];
	/* Light volumes at 64^3, 32^3 and 16^3, made once: textures destroyed between runs broke later
	 * command buffers without any error. */
	AeronTexture*          lights[3][MAX_EXPLOSIONS];
	AeronTexture**         light;
} Bench;

static const float g_scales[3] = { 1.0f, 0.5f, 0.25f };
static const float g_sun[3]    = { 0.5f, 0.7f, 0.5f };

static void* read_file(const char* path, size_t expected) {
	size_t size = 0;
	void*  data = SDL_LoadFile(path, &size);
	if (!data || (expected && size != expected)) {
		fprintf(stderr, "Cannot read %s (%zu bytes, expected %zu)\n", path, size, expected);
		SDL_free(data);
		return NULL;
	}
	return data;
}

/* Uploads `res`^3 texels of one mip level in slabs, so one transfer stays small. */
static int upload_3d(AeronTexture* texture, int mip, int res, int bytes_per_texel, const uint8_t* data) {
	const size_t slice = (size_t)res * res * bytes_per_texel;
	for (int z = 0; z < res; z += 8) {
		int depth = res - z < 8 ? res - z : 8;
		if (!Aeron_UploadTextureData(&(AeronTextureUploadDesc) { .texture = texture, .mip_level = mip, .width = res,
																 .height = res, .raw_data = data + slice * z,
																 .raw_size = (uint32_t)(slice * depth), .z = z, .depth = depth }))
			return 0;
	}
	return 1;
}

static float json_number(const char* json, const char* key, int index) {
	const char* p = strstr(json, key);
	if (!p)
		return NAN;
	p += strlen(key);
	while (*p == ' ' || *p == ':' || *p == '[')
		++p;
	for (int i = 0; i < index; ++i) {
		p = strchr(p, ',');
		if (!p)
			return NAN;
		++p;
	}
	return (float)atof(p);
}

static int load_volume(const char* dir, int frame, int res, Volume* v) {
	char path[1024];
	memset(v, 0, sizeof *v);
	v->res = res;
	snprintf(path, sizeof path, "%s/box_f%03d.json", dir, frame);
	char* json = read_file(path, 0);
	if (!json)
		return 0;
	v->density_max = json_number(json, "\"density_max\"", 0);
	v->radius      = json_number(json, "\"radius_m\"", 0);
	for (int i = 0; i < 3; ++i) {
		v->box_min[i] = json_number(json, "\"box_min\"", i);
		v->box_max[i] = json_number(json, "\"box_max\"", i);
	}
	SDL_free(json);

	size_t total = 0;
	for (int n = res; n >= 13; n /= 2) {
		total += (size_t)n * n * n * 2;
		v->mips++;
		if (n % 2)
			break;
	}
	snprintf(path, sizeof path, "%s/dens_f%03d_%d.rg8", dir, frame, res);
	uint8_t* density = read_file(path, total);
	snprintf(path, sizeof path, "%s/dist_f%03d_%d.r8", dir, frame, res);
	uint8_t* distance = read_file(path, BRICKS * BRICKS * BRICKS);
	int      ok       = density && distance;
	if (ok) {
		v->density  = Aeron_CreateTexture(&(AeronTextureDesc) { .width = res, .height = res, .depth = res, .mip_count = v->mips,
															   .format = AERON_TEXTURE_FORMAT_R8G8_UNORM,
															   .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
															   .debug_name = "volume density" });
		v->distance = Aeron_CreateTexture(&(AeronTextureDesc) { .width = BRICKS, .height = BRICKS, .depth = BRICKS, .mip_count = 1,
																.format = AERON_TEXTURE_FORMAT_R8_UNORM,
																.usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																.debug_name = "volume brick distance" });
		ok          = v->density && v->distance && upload_3d(v->distance, 0, BRICKS, 1, distance);
		size_t offset = 0;
		int    n      = res;
		for (int m = 0; m < v->mips && ok; ++m, n /= 2) {
			ok = upload_3d(v->density, m, n, 2, density + offset);
			offset += (size_t)n * n * n * 2;
		}
	}
	SDL_free(density);
	SDL_free(distance);
	return ok;
}

static void free_volume(Volume* v) {
	Aeron_DestroyTexture(v->density);
	Aeron_DestroyTexture(v->distance);
	memset(v, 0, sizeof *v);
}

static AeronTexture* make_texture_2d(int w, int h, int layers, AeronTextureFormat format, size_t layer_bytes, const char* name) {
	AeronTexture* texture = Aeron_CreateTexture(&(AeronTextureDesc) { .width = w, .height = h, .layer_count = layers, .mip_count = 1,
																	  .format = format,
																	  .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																	  .debug_name = name });
	if (!texture)
		return NULL;
	uint8_t* data = malloc(layer_bytes);
	if (!data)
		return NULL;
	uint32_t state = 12345u;
	for (size_t i = 0; i < layer_bytes; ++i) {
		state   = state * 1664525u + 1013904223u;
		data[i] = (uint8_t)(state >> 24);
	}
	int ok = 1;
	for (int l = 0; l < (layers ? layers : 1) && ok; ++l)
		ok = Aeron_UploadTextureData(&(AeronTextureUploadDesc) { .texture = texture, .width = w, .height = h, .raw_data = data,
																 .raw_size = (uint32_t)layer_bytes, .layer = l });
	free(data);
	if (!ok) {
		Aeron_DestroyTexture(texture);
		return NULL;
	}
	return texture;
}

/* A stand-in fire colour over the temperature / 3000: nothing below about 1000, then dark red, orange and
 * yellow-white at the hottest. */
static AeronTexture* make_fire_table(void) {
	static uint8_t pixels[256 * 4];
	for (int x = 0; x < 256; ++x) {
		float e        = fmaxf(0.0f, (x / 255.0f - 0.33f) / 0.67f);
		pixels[x * 4]     = (uint8_t)fminf(255.0f, 255.0f * e);
		pixels[x * 4 + 1] = (uint8_t)fminf(255.0f, 255.0f * e * e * 0.7f);
		pixels[x * 4 + 2] = (uint8_t)fminf(255.0f, 255.0f * e * e * e * 0.4f);
		pixels[x * 4 + 3] = 255;
	}
	AeronTexture* texture = Aeron_CreateTexture(&(AeronTextureDesc) { .width = 256, .height = 1, .mip_count = 1,
																	  .format = AERON_TEXTURE_FORMAT_RGBA8_UNORM,
																	  .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																	  .debug_name = "fire table" });
	if (texture && !Aeron_UploadTextureData(&(AeronTextureUploadDesc) { .texture = texture, .width = 256, .height = 1,
																	   .raw_data = pixels, .raw_size = sizeof pixels })) {
		Aeron_DestroyTexture(texture);
		return NULL;
	}
	return texture;
}

static AeronSampler* make_sampler(AeronFilter filter, int mips) {
	return Aeron_CreateSampler(&(AeronSamplerDesc) { .min_filter = filter, .mag_filter = filter, .mip_filter = filter,
													 .address_u = AERON_ADDRESS_CLAMP_TO_EDGE, .address_v = AERON_ADDRESS_CLAMP_TO_EDGE,
													 .address_w = AERON_ADDRESS_CLAMP_TO_EDGE, .max_lod = mips ? 16.0f : 0.0f });
}

static int create_lights(Bench* b);

static int create_bench(Bench* b) {
	memset(b, 0, sizeof *b);
	b->fullscreen_vs = Aeron_CreateShader(&(AeronShaderDesc) { .name = "fullscreen.vert", .stage = AERON_SHADER_STAGE_VERTEX });
	b->march_fs      = Aeron_CreateShader(&(AeronShaderDesc) { .name = "volume_bench_march.frag", .stage = AERON_SHADER_STAGE_FRAGMENT,
															   .sampler_count = 4, .uniform_buffer_count = 1 });
	b->upsample_fs   = Aeron_CreateShader(&(AeronShaderDesc) { .name = "volume_bench_upsample.frag", .stage = AERON_SHADER_STAGE_FRAGMENT,
															   .sampler_count = 1, .uniform_buffer_count = 1 });
	b->impostor_fs   = Aeron_CreateShader(&(AeronShaderDesc) { .name = "volume_bench_impostor.frag", .stage = AERON_SHADER_STAGE_FRAGMENT,
															   .sampler_count = 5, .uniform_buffer_count = 1 });
	if (!b->fullscreen_vs || !b->march_fs || !b->upsample_fs || !b->impostor_fs)
		return 0;
	/* Premultiplied "over", so overlapping explosions blend as in a game. */
	const AeronBlendStateDesc over = { .enabled = 1, .src_color = AERON_BLEND_ONE, .dst_color = AERON_BLEND_ONE_MINUS_SRC_ALPHA,
									   .color_op = AERON_BLEND_OP_ADD, .src_alpha = AERON_BLEND_ONE,
									   .dst_alpha = AERON_BLEND_ONE_MINUS_SRC_ALPHA, .alpha_op = AERON_BLEND_OP_ADD };
	b->march_pipe    = Aeron_CreateGraphicsPipeline(&(AeronGraphicsPipelineDesc) {
		   .vertex_shader = b->fullscreen_vs, .fragment_shader = b->march_fs, .primitive_type = AERON_PRIMITIVE_TRIANGLES,
		   .cull_mode = AERON_CULL_NONE, .color_format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT, .blend = over });
	b->impostor_pipe = Aeron_CreateGraphicsPipeline(&(AeronGraphicsPipelineDesc) {
		.vertex_shader = b->fullscreen_vs, .fragment_shader = b->impostor_fs, .primitive_type = AERON_PRIMITIVE_TRIANGLES,
		.cull_mode = AERON_CULL_NONE, .color_format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT, .blend = over });
	b->upsample_pipe = Aeron_CreateGraphicsPipeline(&(AeronGraphicsPipelineDesc) {
		.vertex_shader = b->fullscreen_vs, .fragment_shader = b->upsample_fs, .primitive_type = AERON_PRIMITIVE_TRIANGLES,
		.cull_mode = AERON_CULL_NONE, .color_format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT });
	b->light_pipe = Aeron_CreateComputePipeline(&(AeronComputePipelineDesc) {
		.name = "volume_bench_light.comp", .sampler_count = 1, .readwrite_storage_texture_count = 1, .uniform_buffer_count = 1,
		.thread_count_x = 4, .thread_count_y = 4, .thread_count_z = 4 });
	b->linear     = make_sampler(AERON_FILTER_LINEAR, 0);
	b->trilinear  = make_sampler(AERON_FILTER_LINEAR, 1);
	b->point      = make_sampler(AERON_FILTER_NEAREST, 0);
	b->fire_table = make_fire_table();
	b->imp_fire   = make_texture_2d(IMP_PAGE, IMP_PAGE, IMP_LAYERS, AERON_TEXTURE_FORMAT_BC7_RGBA_UNORM, (size_t)IMP_PAGE * IMP_PAGE, "impostor fire");
	b->imp_light  = make_texture_2d(IMP_PAGE / 2, IMP_PAGE / 2, IMP_LAYERS, AERON_TEXTURE_FORMAT_BC7_RGBA_UNORM, (size_t)IMP_PAGE * IMP_PAGE / 4, "impostor light");
	b->imp_light2 = make_texture_2d(IMP_PAGE / 2, IMP_PAGE / 2, IMP_LAYERS, AERON_TEXTURE_FORMAT_BC7_RGBA_UNORM, (size_t)IMP_PAGE * IMP_PAGE / 4, "impostor light2");
	b->imp_flow   = make_texture_2d(IMP_FLOW, IMP_FLOW, IMP_LAYERS, AERON_TEXTURE_FORMAT_BC5_RG_UNORM, (size_t)IMP_FLOW * IMP_FLOW, "impostor flow");
	b->scene_depth = Aeron_CreateTexture(&(AeronTextureDesc) { .width = OUT_W, .height = OUT_H, .mip_count = 1, .format = AERON_TEXTURE_FORMAT_R32_FLOAT,
															   .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_COLOR_TARGET,
															   .debug_name = "scene depth stand-in" });
	b->output     = Aeron_CreateRenderTarget(&(AeronRenderTargetDesc) { .width = OUT_W, .height = OUT_H,
																		.format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT, .debug_name = "output" });
	for (int i = 0; i < 3; ++i) {
		b->scaled_w[i] = (int)(OUT_W * g_scales[i]);
		b->scaled_h[i] = (int)(OUT_H * g_scales[i]);
		b->scaled[i]   = i == 0 ? b->output
								: Aeron_CreateRenderTarget(&(AeronRenderTargetDesc) { .width = b->scaled_w[i], .height = b->scaled_h[i],
																					  .format = AERON_TEXTURE_FORMAT_RGBA16_FLOAT,
																					  .debug_name = "scaled" });
	}
	return create_lights(b) && b->march_pipe && b->impostor_pipe && b->upsample_pipe && b->light_pipe && b->linear && b->trilinear && b->point &&
		   b->fire_table && b->imp_fire && b->imp_light && b->imp_light2 && b->imp_flow && b->scene_depth && b->output &&
		   b->scaled[1] && b->scaled[2];
}

static void free_lights(Bench* b) {
	for (int r = 0; r < 3; ++r)
		for (int i = 0; i < MAX_EXPLOSIONS; ++i) {
			Aeron_DestroyTexture(b->lights[r][i]);
			b->lights[r][i] = NULL;
		}
}

static int create_lights(Bench* b) {
	for (int r = 0; r < 3; ++r)
		for (int i = 0; i < MAX_EXPLOSIONS; ++i) {
			int res          = 64 >> r;
			b->lights[r][i] = Aeron_CreateTexture(&(AeronTextureDesc) { .width = res, .height = res, .depth = res, .mip_count = 1,
																		 .format = AERON_TEXTURE_FORMAT_RGBA8_UNORM,
																		 .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_COMPUTE_STORAGE_WRITE,
																		 .debug_name = "light volume" });
			if (!b->lights[r][i])
				return 0;
		}
	return 1;
}

/* Selects the light volumes of size `res`. */
static int make_lights(Bench* b, int res) {
	b->light = b->lights[res == 64 ? 0 : res == 32 ? 1 : 2];
	return 1;
}

static void destroy_bench(Bench* b) {
	free_lights(b);
	for (int i = 1; i < 3; ++i)
		Aeron_DestroyRenderTarget(b->scaled[i]);
	Aeron_DestroyRenderTarget(b->output);
	AeronTexture* textures[] = { b->fire_table, b->imp_fire, b->imp_light, b->imp_light2, b->imp_flow, b->scene_depth };
	for (size_t i = 0; i < sizeof textures / sizeof textures[0]; ++i)
		Aeron_DestroyTexture(textures[i]);
	Aeron_DestroySampler(b->linear);
	Aeron_DestroySampler(b->trilinear);
	Aeron_DestroySampler(b->point);
	Aeron_DestroyGraphicsPipeline(b->march_pipe);
	Aeron_DestroyGraphicsPipeline(b->impostor_pipe);
	Aeron_DestroyGraphicsPipeline(b->upsample_pipe);
	Aeron_DestroyComputePipeline(b->light_pipe);
	Aeron_DestroyShader(b->fullscreen_vs);
	Aeron_DestroyShader(b->march_fs);
	Aeron_DestroyShader(b->upsample_fs);
	Aeron_DestroyShader(b->impostor_fs);
}

/* The screen rectangle of a box (centre, half sizes) in a w x h target, from its 8 corners. */
static AeronRectI screen_rect(const float c[3], const float half[3], int w, int h) {
	float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
	for (int i = 0; i < 8; ++i) {
		float x = c[0] + (i & 1 ? half[0] : -half[0]);
		float y = c[1] + (i & 2 ? half[1] : -half[1]);
		float z = c[2] + (i & 4 ? half[2] : -half[2]);
		if (z <= 1.0f)
			return (AeronRectI) { 0, 0, w, h };
		float nx = x / z / TAN_X, ny = y / z / TAN_Y;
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

typedef enum Method { METHOD_NONE, METHOD_VOLUME, METHOD_LIGHT_ONLY, METHOD_IMPOSTOR } Method;

typedef struct Run {
	Method        method;
	const Scene*  scene;
	const Volume* volume;
	int           scale;
} Run;

/* The explosion's size on screen, as a fraction of the screen's width. */
static float screen_fraction(const Explosion* e, float radius) {
	float d = sqrtf(e->x * e->x + e->y * e->y + e->z * e->z);
	return radius / (d * TAN_X);
}

static int light_res_for(const Scene* s, const Volume* v) {
	float f = screen_fraction(&s->explosions[0], v->radius);
	return f > 0.4f ? 64 : f > 0.12f ? 32 : 16;
}

/* The light volumes of every explosion of the run, then the march. */
static int record_volume(Bench* b, const Run* r, AeronCommandBuffer* cmd, AeronRenderPass* pass_unused) {
	(void)pass_unused;
	const Volume* v      = r->volume;
	const int     res    = light_res_for(r->scene, v);
	const float   voxel  = 2.0f * HALF_SIZE / v->res;
	float         extent = 0;
	for (int a = 0; a < 3; ++a)
		extent = fmaxf(extent, v->box_max[a] - v->box_min[a]);
	if (!make_lights(b, res))
		return 0;
	/* One step per light cell, through the density level closest to that size. */
	const float step_m = 2.0f * HALF_SIZE * extent / res;
	const float lod    = fmaxf(0.0f, log2f(step_m / voxel));
	LightUniforms lu   = {
		  .density_min = { v->box_min[0], v->box_min[1], v->box_min[2], 0 },
		  .density_max = { v->box_max[0], v->box_max[1], v->box_max[2], 0 },
		  .sun_step    = { g_sun[0] * step_m / (2 * HALF_SIZE), g_sun[1] * step_m / (2 * HALF_SIZE), g_sun[2] * step_m / (2 * HALF_SIZE),
						   ceilf(1.8f * 2 * HALF_SIZE / step_m) },
		  .params      = { DENSITY_K * v->density_max * step_m, lod, (float)res, 0.1f },
		  .sun         = { 0.5f, 0.48f, 0.45f, 0 },
	};
	/* g_sun has length 1 only roughly; the step is about step_m either way. */
	/* One pass per explosion: a pass declares the textures it writes, and their count is limited. */
	for (int i = 0; i < r->scene->count; ++i) {
		AeronComputeTextureBinding write = { b->light[i], 0, 0, 1 };
		AeronComputePass*          cp    = Aeron_BeginComputePass(&(AeronComputePassDesc) {
						 .command_buffer = cmd, .write_textures = &write, .write_texture_count = 1, .debug_label = "light volume" });
		if (!cp)
			return 0;
		Aeron_BindComputePipeline(cp, b->light_pipe);
		Aeron_BindComputeTextureSampler(cp, 0, v->density, b->trilinear);
		Aeron_BindComputeUniformData(cp, 0, &lu, sizeof lu);
		Aeron_DispatchCompute(cp, (uint32_t)res / 4, (uint32_t)res / 4, (uint32_t)res / 4);
		Aeron_EndComputePass(cp);
	}
	return 1;
}

static void march_explosions(Bench* b, const Run* r, AeronRenderPass* pass) {
	const Volume* v     = r->volume;
	const int     s     = r->scale;
	const float   voxel = 2.0f * HALF_SIZE / v->res;
	Aeron_BindGraphicsPipeline(pass, b->march_pipe);
	Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 1, v->distance, b->point);
	Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 3, b->fire_table, b->linear);
	for (int i = 0; i < r->scene->count; ++i) {
		const Explosion* e = &r->scene->explosions[i];
		float            c[3], half[3];
		for (int a = 0; a < 3; ++a) {
			float mn = (v->box_min[a] - 0.5f) * 2 * HALF_SIZE, mx = (v->box_max[a] - 0.5f) * 2 * HALF_SIZE;
			c[a]     = (&e->x)[a] + 0.5f * (mn + mx);
			half[a]  = 0.5f * (mx - mn);
		}
		AeronRectI rect = screen_rect(c, half, b->scaled_w[s], b->scaled_h[s]);
		if (rect.width <= 0 || rect.height <= 0)
			continue;
		/* The level of detail: one step per pixel's width at the explosion's centre, at least one voxel. */
		float d     = sqrtf(e->x * e->x + e->y * e->y + e->z * e->z);
		float pixel = 2.0f * d * TAN_X / b->scaled_w[s];
		float lod   = fminf(fmaxf(0.0f, log2f(pixel / voxel)), (float)(v->mips - 1));
		float dt    = voxel * exp2f(lod);
		float brick = 2.0f * HALF_SIZE / BRICKS;
		Aeron_SetScissor(pass, &rect);
		Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 0, v->density, b->trilinear);
		Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 2, b->light[i], b->linear);
		MarchUniforms u = {
			.camera_pos     = { 0, 0, 0, 0 },
			.camera_right   = { TAN_X, 0, 0, 0 },
			.camera_up      = { 0, TAN_Y, 0, 0 },
			.camera_forward = { 0, 0, 1, 0 },
			.viewport       = { 2.0f / b->scaled_w[s], 2.0f / b->scaled_h[s], 0, 0 },
			.box            = { e->x, e->y, e->z, HALF_SIZE },
			.density_min    = { v->box_min[0], v->box_min[1], v->box_min[2], 0 },
			.density_max    = { v->box_max[0], v->box_max[1], v->box_max[2], 0 },
			.march          = { dt, DENSITY_K * v->density_max, lod, fminf(ceilf(brick / dt), 64.0f) },
			.bricks         = { (float)BRICKS, brick, 3.0f, 0 },
		};
		Aeron_BindUniformData(pass, AERON_SHADER_STAGE_FRAGMENT, 0, &u, sizeof u);
		Aeron_Draw(pass, 3, 0);
	}
}

static void draw_impostors(Bench* b, const Run* r, AeronRenderPass* pass) {
	Aeron_BindGraphicsPipeline(pass, b->impostor_pipe);
	Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 0, b->imp_fire, b->linear);
	Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 1, b->imp_light, b->linear);
	Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 2, b->imp_light2, b->linear);
	Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 3, b->imp_flow, b->linear);
	Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 4, b->scene_depth, b->point);
	const float radius = r->volume->radius;
	const float tile   = (float)IMP_TILE / IMP_PAGE;
	for (int i = 0; i < r->scene->count; ++i) {
		const Explosion* e    = &r->scene->explosions[i];
		const float      c[3] = { e->x, e->y, e->z }, half[3] = { radius, radius, radius };
		AeronRectI       rect = screen_rect(c, half, OUT_W, OUT_H);
		if (rect.width <= 0 || rect.height <= 0)
			continue;
		Aeron_SetScissor(pass, &rect);
		ImpostorUniforms u = {
			.camera_pos     = { 0, 0, 0, 0 },
			.camera_right   = { TAN_X, 0, 0, 0 },
			.camera_up      = { 0, TAN_Y, 0, 0 },
			.camera_forward = { 0, 0, 1, 0 },
			.viewport       = { 2.0f / OUT_W, 2.0f / OUT_H, 1.0f / OUT_W, 1.0f / OUT_H },
			.sphere         = { e->x, e->y, e->z, radius },
			.view_dir       = { { 0, 0, -1, 0 }, { 0.7071f, 0, -0.7071f, 0 }, { 0, 0.7071f, -0.7071f, 0 } },
			/* Tiles in different places and pages, as packed tiles would be. */
			.tile           = { { 0.03f, 0.05f, 0.41f, 0.22f }, { 0.62f, 0.12f, 0.20f, 0.71f }, { 0.35f, 0.58f, 0.77f, 0.40f } },
			.layer          = { { 1, 2, 3, tile }, { 4, 6, 3, tile }, { 7, 9, 3, tile } },
			.sun            = { g_sun[0], g_sun[1], g_sun[2], 0.4f },
		};
		Aeron_BindUniformData(pass, AERON_SHADER_STAGE_FRAGMENT, 0, &u, sizeof u);
		Aeron_Draw(pass, 3, 0);
	}
}

static int record(Bench* b, const Run* r, AeronCommandBuffer* cmd) {
	const int s = r->method == METHOD_IMPOSTOR ? 0 : r->scale;
	if ((r->method == METHOD_VOLUME || r->method == METHOD_LIGHT_ONLY) && !record_volume(b, r, cmd, NULL))
		return 0;
	AeronRenderPass* pass = Aeron_BeginRenderPass(&(AeronRenderPassDesc) {
		.color_target = b->scaled[s], .viewport = { 0, 0, b->scaled_w[s], b->scaled_h[s] }, .clear_color = 1,
		.command_buffer = cmd, .debug_label = "explosions" });
	if (!pass)
		return 0;
	if (r->method == METHOD_VOLUME)
		march_explosions(b, r, pass);
	else if (r->method == METHOD_IMPOSTOR)
		draw_impostors(b, r, pass);
	Aeron_EndRenderPass(pass);
	if (s == 0)
		return 1;
	pass = Aeron_BeginRenderPass(&(AeronRenderPassDesc) { .color_target = b->output, .viewport = { 0, 0, OUT_W, OUT_H },
														  .discard_color = 1, .command_buffer = cmd, .debug_label = "scale up" });
	if (!pass)
		return 0;
	Aeron_BindGraphicsPipeline(pass, b->upsample_pipe);
	Aeron_BindTextureSampler(pass, AERON_SHADER_STAGE_FRAGMENT, 0, Aeron_RenderTargetGetTexture(b->scaled[s]), b->linear);
	float texel[4] = { 1.0f / OUT_W, 1.0f / OUT_H, 0, 0 };
	Aeron_BindUniformData(pass, AERON_SHADER_STAGE_FRAGMENT, 0, texel, sizeof texel);
	Aeron_Draw(pass, 3, 0);
	Aeron_EndRenderPass(pass);
	return 1;
}

/* Milliseconds per frame over `frames` frames, with FRAMES_IN_FLIGHT in flight. */
static double time_frames(Bench* b, const Run* r, int frames) {
	AeronGpuFence* pending[FRAMES_IN_FLIGHT] = { 0 };
	const uint64_t start                      = SDL_GetPerformanceCounter();
	int            ok                         = 1;
	for (int f = 0; f < frames && ok; ++f) {
		Aeron_PumpEvents();
		AeronGpuFence** slot = &pending[f % FRAMES_IN_FLIGHT];
		if (*slot) {
			ok = Aeron_WaitForGpuFence(*slot);
			Aeron_ReleaseGpuFence(*slot);
			*slot = NULL;
		}
		AeronCommandBuffer* cmd = Aeron_AcquireCommandBuffer();
		if (!cmd || !record(b, r, cmd)) {
			if (cmd)
				Aeron_CancelCommandBuffer(cmd);
			ok = 0;
			break;
		}
		*slot = Aeron_SubmitCommandBufferAndAcquireFence(cmd);
		ok    = *slot != NULL;
	}
	for (int i = 0; i < FRAMES_IN_FLIGHT; ++i)
		if (pending[i]) {
			ok = Aeron_WaitForGpuFence(pending[i]) && ok;
			Aeron_ReleaseGpuFence(pending[i]);
		}
	const double ms = (SDL_GetPerformanceCounter() - start) * 1000.0 / SDL_GetPerformanceFrequency();
	return ok ? ms / frames : -1.0;
}

static int cmp_double(const void* a, const void* b) {
	double x = *(const double*)a, y = *(const double*)b;
	return (x > y) - (x < y);
}

/* The median of SAMPLE_COUNT runs of SAMPLE_FRAMES frames, after at least WARMUP_MS of warm-up: Apple GPUs raise
 * their clock under sustained load, and the first version's 20 frames of warm-up measured some runs at a lower
 * clock. */
static double measure(Bench* b, const Run* r) {
	double         samples[SAMPLE_COUNT];
	const uint64_t start = SDL_GetPerformanceCounter();
	for (int i = 0; i < 200 && (SDL_GetPerformanceCounter() - start) * 1000.0 / SDL_GetPerformanceFrequency() < WARMUP_MS; ++i)
		if (time_frames(b, r, 10) < 0)
			return -1.0;
	for (int i = 0; i < SAMPLE_COUNT; ++i)
		if ((samples[i] = time_frames(b, r, SAMPLE_FRAMES)) < 0)
			return -1.0;
	qsort(samples, SAMPLE_COUNT, sizeof samples[0], cmp_double);
	return samples[SAMPLE_COUNT / 2];
}

/* A run's time less an empty frame at the same scale measured right before, so both run at the same GPU clock. */
static double measure_less_empty(Bench* b, const Run* r, double* empty_out) {
	Run          none  = { .method = METHOD_NONE, .scale = r->method == METHOD_IMPOSTOR ? 0 : r->scale };
	const double empty = measure(b, &none);
	const double ms    = empty < 0 ? -1.0 : measure(b, r);
	if (empty_out)
		*empty_out = empty;
	return ms < 0 ? -1.0 : ms - empty;
}

static float half_to_float(uint16_t h) {
	uint32_t sign = (h >> 15) & 1, exp = (h >> 10) & 31, mant = h & 1023;
	float    v    = exp == 0 ? ldexpf((float)mant, -24) : exp == 31 ? 65504.0f : ldexpf((float)(mant | 1024), (int)exp - 25);
	return sign ? -v : v;
}

/* One frame of the run, tonemapped (exposure, x / (1 + x), then gamma 2.2) into a PNG. */
static void save_png(Bench* b, const Run* r, const char* path) {
	AeronCommandBuffer* cmd = Aeron_AcquireCommandBuffer();
	if (!cmd)
		return;
	if (!record(b, r, cmd) || !Aeron_SubmitCommandBuffer(cmd))
		return;
	/* VB_EXPOSURE scales the image before the curve (0.3 by default, so the fire isn't washed out to white). */
	const char*  e        = getenv("VB_EXPOSURE");
	const float  exposure = e ? (float)atof(e) : 0.3f;
	const size_t pitch    = (size_t)OUT_W * 8;
	uint16_t*    raw      = malloc(pitch * OUT_H);
	uint8_t*     rgb   = malloc((size_t)OUT_W * OUT_H * 3);
	if (raw && rgb && Aeron_ReadRenderTargetRawPixels(b->output, raw, pitch * OUT_H, pitch)) {
		for (size_t i = 0; i < (size_t)OUT_W * OUT_H; ++i)
			for (int c = 0; c < 3; ++c) {
				float x        = half_to_float(raw[i * 4 + c]) * exposure;
				x              = x / (1.0f + x);
				rgb[i * 3 + c] = (uint8_t)(powf(x > 0 ? x : 0, 1.0f / 2.2f) * 255.0f + 0.5f);
			}
		stbi_write_png(path, OUT_W, OUT_H, 3, rgb, OUT_W * 3);
	}
	free(raw);
	free(rgb);
}

static void make_scenes(Scene scenes[4]) {
	scenes[0] = (Scene) { .name = "close", .count = 1, .explosions = { { 0, 0, 1.5f * 142.5f } } };
	scenes[1] = (Scene) { .name = "very_close", .count = 1, .explosions = { { 0, 0, 150.0f } } };
	scenes[2] = (Scene) { .name = "medium6", .count = 6 };
	for (int i = 0; i < 6; ++i) {
		const float d           = HALF_SIZE / 0.2f;
		scenes[2].explosions[i] = (Explosion) { (-0.6f + 0.6f * (i % 3)) * d, (i < 3 ? 0.4f : -0.4f) * TAN_Y * d, d };
	}
	scenes[3] = (Scene) { .name = "small20", .count = 20 };
	for (int i = 0; i < 20; ++i) {
		const float d           = HALF_SIZE / 0.05f;
		scenes[3].explosions[i] = (Explosion) { (-0.8f + 0.4f * (i % 5)) * d, (-0.6f + 0.4f * (i / 5)) * TAN_Y * d, d };
	}
}

static FILE* g_results;

static void report(const char* line) {
	fputs(line, g_results);
	fflush(g_results);
	fputs(line, stdout);
	fflush(stdout);
}

int main(int argc, char** argv) {
	if (argc != 3) {
		fprintf(stderr, "Usage: volume_bench DATA_DIR OUT_DIR\n");
		return 2;
	}
	const char* data = argv[1];
	const char* out  = argv[2];
	SDL_CreateDirectory(out);
	AeronConfig startup = { .org_name = "OpenXWA", .app_name = "VolumeBench", .window_title = "volume bench",
							.window_width = 640, .window_height = 360, .window_hidden = 1, .logical_width = OUT_W,
							.logical_height = OUT_H, .shader_path = VOLUME_BENCH_SHADER_DIR };
	SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
	if (!Aeron_Init(&startup))
		return 1;
	Bench b;
	int   ok = create_bench(&b);
	if (!ok)
		fprintf(stderr, "Cannot create the pipelines or textures: %s\n", Aeron_RenderLastError());
	Scene scenes[4];
	make_scenes(scenes);
	char path[1024], line[256];
	snprintf(path, sizeof path, "%s/results.txt", out);
	g_results = ok ? fopen(path, "w") : NULL;
	ok        = ok && g_results;

	/* VB_SINGLE=scene:frame:size:scale runs 10 frames of one volume run, saves one image and stops. */
	const char* single = getenv("VB_SINGLE");
	if (ok && single) {
		char name[32] = { 0 };
		int  frame = 0, size = 0, scale = 0, sc = -1;
		if (sscanf(single, "%31[^:]:%d:%d:%d", name, &frame, &size, &scale) != 4 || scale < 0 || scale > 2) {
			fprintf(stderr, "VB_SINGLE: scene:frame:size:scale\n");
			ok = 0;
		}
		for (int i = 0; i < 4 && ok; ++i)
			if (!strcmp(name, scenes[i].name))
				sc = i;
		Volume v;
		ok = ok && sc >= 0 && load_volume(data, frame, size, &v);
		if (ok) {
			Run    r  = { .method = METHOD_VOLUME, .scene = &scenes[sc], .volume = &v, .scale = scale };
			double ms = time_frames(&b, &r, 10);
			snprintf(line, sizeof line, "SINGLE %s frame %d %d^3 scale %.2f: %.3f ms per frame\n", name, frame, size, g_scales[scale], ms);
			report(line);
			snprintf(path, sizeof path, "%s/single_%s_f%03d_%d_scale%d.png", out, name, frame, size, scale);
			save_png(&b, &r, path);
			Aeron_WaitForGpuIdle();
			free_volume(&v);
		}
		fclose(g_results);
		destroy_bench(&b);
		Aeron_Shutdown();
		return ok ? 0 : 1;
	}

	/* VB_ONLY=impostor: only the impostor's scenes (its placeholder data doesn't depend on the volume; frame 30 at
	 * 208^3 gives the explosion's radius) */
	const char* only = getenv("VB_ONLY");
	if (ok && only && !strcmp(only, "impostor")) {
		Volume v;
		ok = load_volume(data, 30, 208, &v);
		for (int sc = 0; sc < 4 && ok; ++sc) {
			Run    r     = { .method = METHOD_IMPOSTOR, .scene = &scenes[sc], .volume = &v, .scale = 0 };
			double empty = 0, ms = measure_less_empty(&b, &r, &empty);
			ok           = ms > -0.5;
			snprintf(line, sizeof line, "IMPOSTOR %-10s scale 1.00: %.3f ms for the explosions (empty frame %.3f)\n", scenes[sc].name, ms, empty);
			if (ok)
				report(line);
		}
		if (ok) {
			Aeron_WaitForGpuIdle();
			free_volume(&v);
		}
		fclose(g_results);
		destroy_bench(&b);
		Aeron_Shutdown();
		return ok ? 0 : 1;
	}

	double empty[3];
	for (int s = 0; s < 3 && ok; ++s) {
		Run r    = { .method = METHOD_NONE, .scale = s };
		empty[s] = measure(&b, &r);
		ok       = empty[s] >= 0;
		snprintf(line, sizeof line, "EMPTY scale %.2f: %.3f ms per frame\n", g_scales[s], empty[s]);
		if (ok)
			report(line);
	}
	const int frames[2] = { 30, 60 };
	const int sizes[2]  = { 416, 208 };
	for (int fi = 0; fi < 2 && ok; ++fi)
		for (int si = 0; si < 2 && ok; ++si) {
			Volume v;
			if (!load_volume(data, frames[fi], sizes[si], &v)) {
				ok = 0;
				break;
			}
			for (int sc = 0; sc < 4 && ok; ++sc) {
				/* The impostor doesn't depend on the volume: once per scene, at full size. */
				if (fi == 0 && si == 0) {
					Run    r  = { .method = METHOD_IMPOSTOR, .scene = &scenes[sc], .volume = &v, .scale = 0 };
					double ms = measure(&b, &r);
					ok        = ms >= 0;
					snprintf(line, sizeof line, "IMPOSTOR %-10s scale 1.00: %.3f ms for the explosions\n", scenes[sc].name, ms - empty[0]);
					if (ok)
						report(line);
				}
				if (si == 1) {
					Run    r  = { .method = METHOD_LIGHT_ONLY, .scene = &scenes[sc], .volume = &v, .scale = 0 };
					double ms = measure(&b, &r);
					ok        = ms >= 0;
					snprintf(line, sizeof line, "LIGHT VOLUMES frame %d %-10s (%d^3 each): %.3f ms\n", frames[fi], scenes[sc].name,
							 light_res_for(&scenes[sc], &v), ms - empty[0]);
					if (ok)
						report(line);
				}
				for (int s = 0; s < 3 && ok; ++s) {
					Run    r  = { .method = METHOD_VOLUME, .scene = &scenes[sc], .volume = &v, .scale = s };
					double ms = measure(&b, &r);
					ok        = ms >= 0;
					snprintf(line, sizeof line, "VOLUME frame %d %d^3 %-10s scale %.2f: %.3f ms for the explosions (lights included)\n",
							 frames[fi], sizes[si], scenes[sc].name, g_scales[s], ms - empty[s]);
					if (ok)
						report(line);
					if (ok && s < 2 && si == 1) {
						snprintf(path, sizeof path, "%s/f%03d_%d_%s_scale%d.png", out, frames[fi], sizes[si], scenes[sc].name, s);
						save_png(&b, &r, path);
					}
				}
			}
			Aeron_WaitForGpuIdle();
			free_volume(&v);
		}
	if (g_results)
		fclose(g_results);
	destroy_bench(&b);
	Aeron_Shutdown();
	return ok ? 0 : 1;
}
