/*
 * volume_bake sixway [options] EXPORT_DIR OUT_DIR NAME: a six-way explosion flipbook (sixway.h).
 *
 *   EXPORT_DIR: an EmberGen export made to the recipe in modding/explosions.md: cam_front, cam_right and cam_left
 *     (<name>_<frame>.exr), vdb (<name>_<frame>.vdb, with the density and the velocity), and export.json
 *     (playback_fps, and light_intensity if it isn't 100).
 *   Writes OUT_DIR/NAME_sixway.yaml, its textures OUT_DIR/NAME_<map>.ktx2 and its cells OUT_DIR/NAME_cells.bin. For an
 *   explosion effect, OUT_DIR is the mod's flight/effects/flipbooks.
 *   --pixels N (512): the pictures' width; --width M: the width the pictures cover, in metres (by default, enough for
 *   the smoke of every frame); --frames FIRST-LAST: the frames used (all); --playback-fps N: the rate the frames play at,
 *   over export.json's; --look FILE: the look, from volume_bake look, instead of fitting it from cam_front's SDR layer;
 *   --max-error E: store fewer frames, those the others can't be rebuilt without within E; --threads N (all cores).
 *
 * The steps: the look; the framing (the smoke's box over every frame); the calibration on three frames; the first
 * frames' weights; every frame's maps and velocity; the velocity's scale; with --max-error, which frames to store; the
 * flows; the crops and the pages; the YAML and cells files. Each step's time goes on the last line, DONE.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bc6h_codec.h"
#include "bc7_codec.h"
#include "sixway.h"
#include "sixway_look.h"
#include "tool_text.h"
#include "tool_threads.h"
#include "vdb_read.h"

/* At most this many VDB files are read at once: each read holds a frame's grids (about 300 MB at 416^3). */
#define READ_THREADS 6

static const char* const USAGE = "usage: volume_bake sixway [--pixels N] [--width M] [--threads N] [--frames FIRST-LAST] "
								 "[--playback-fps N] [--look FILE] [--max-error E] EXPORT_DIR OUT_DIR NAME\n";

typedef struct BakeOptions {
	int         pixels, first, last, threads;
	double      width, playback_fps, max_error;
	const char* look;
	const char *export_dir, *out_dir, *name;
} BakeOptions;

/* Returns 0, or the exit code for bad options. */
static int parse_options(int argc, char** argv, BakeOptions* options) {
	*options = (BakeOptions) { 512, -1, -1, SDL_GetNumLogicalCPUCores(), 0, 0, 0, NULL, NULL, NULL, NULL };
	const char* positional[3];
	int         count = 0;
	for (int i = 2; i < argc; ++i) {
		const char* arg = argv[i];
		if (!strcmp(arg, "--pixels") && i + 1 < argc)
			options->pixels = atoi(argv[++i]);
		else if (!strcmp(arg, "--playback-fps") && i + 1 < argc)
			options->playback_fps = atof(argv[++i]);
		else if (!strcmp(arg, "--width") && i + 1 < argc)
			options->width = atof(argv[++i]);
		else if (!strcmp(arg, "--threads") && i + 1 < argc)
			options->threads = atoi(argv[++i]);
		else if (!strcmp(arg, "--frames") && i + 1 < argc) {
			if (sscanf(argv[++i], "%d-%d", &options->first, &options->last) != 2) {
				fprintf(stderr, "--frames: FIRST-LAST\n");
				return 2;
			}
		} else if (!strcmp(arg, "--max-error") && i + 1 < argc)
			options->max_error = atof(argv[++i]);
		else if (!strcmp(arg, "--look") && i + 1 < argc)
			options->look = argv[++i];
		else if (arg[0] == '-' && arg[1]) {
			fprintf(stderr, "%s: unknown option\n", arg);
			return 2;
		} else if (count < 3)
			positional[count++] = arg;
		else {
			fprintf(stderr, "%s: give EXPORT_DIR OUT_DIR NAME and nothing more\n", arg);
			return 2;
		}
	}
	if (count != 3 || options->pixels < CROP_ALIGN || options->pixels % CROP_ALIGN) {
		fputs(USAGE, stderr);
		return 2;
	}
	options->export_dir = positional[0], options->out_dir = positional[1], options->name = positional[2];
	return 0;
}

/* How long each step of the bake took, for its DONE line. */
typedef struct StepTimes {
	int         count;
	const char* name[12];
	double      seconds[12], mark;
} StepTimes;

static void step_end(StepTimes* steps, const char* name) {
	const double now = now_s();
	if (steps->count < 12)
		steps->name[steps->count] = name, steps->seconds[steps->count++] = now - steps->mark;
	steps->mark = now;
}

static int compare_ints(const void* a, const void* b) {
	return *(const int*)a - *(const int*)b;
}

/* The frames of the export's vdb folder: their numbers, sorted, malloc'd, and the files' names before them. */
static int list_vdb_frames(const char* dir, char* prefix, size_t prefix_size, int** numbers) {
	int    count = 0;
	char** names = SDL_GlobDirectory(dir, "*.vdb", 0, &count);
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
	qsort(*numbers, (size_t)found, sizeof(int), compare_ints);
	return found;
}

/* export.json's facts: the rate the frames play at (unless given), and the light's intensity (100 unless it says
 * otherwise). */
static void read_export_facts(const char* export_dir, double* playback_fps, double* light_intensity) {
	char path[1200];
	snprintf(path, sizeof path, "%s/export.json", export_dir);
	char* json = read_file(path, NULL);
	if (!json)
		return;
	if (!(*playback_fps > 0))
		*playback_fps = json_number_at(json, "playback_fps", 0);
	const double intensity = json_number_at(json, "light_intensity", 0);
	if (intensity > 0)
		*light_intensity = intensity;
	free(json);
}

/* ---- The framing: the smoke's box over every frame ---- */

/* A frame's smoke box: the voxels over 0.5/255 of the frame's densest. */
typedef struct SmokeBox {
	int    ok, size[3], low[3], high[3]; /* high[0] -1 without smoke */
	double origin[3], voxel;
	char   err[512];
} SmokeBox;

typedef struct SmokeBoxes {
	const char *vdb_dir, *prefix;
	const int*  numbers;
	int         size[3]; /* the grid's size, or 0, 0, 0 for its metadata's */
	SmokeBox*   boxes;
} SmokeBoxes;

static void read_smoke_box(void* context, int i, int thread) {
	(void)thread;
	static const char* density_name[1] = { "density" };
	static const int   origin[3]       = { 0, 0, 0 };
	const SmokeBoxes*  job             = context;
	SmokeBox*          box             = &job->boxes[i];
	char               path[1200];
	snprintf(path, sizeof path, "%s/%s%d.vdb", job->vdb_dir, job->prefix, job->numbers[i]);
	VdbDense density;
	if (!vdb_read_dense(path, density_name, 1, origin, job->size, &density, box->err, sizeof box->err))
		return;
	memcpy(box->size, density.size, sizeof box->size);
	memcpy(box->origin, density.translation, sizeof box->origin);
	box->voxel         = density.voxel[0];
	const size_t count = (size_t)density.size[0] * density.size[1] * density.size[2];
	const int    ny = density.size[1], nz = density.size[2];
	float        densest = 0;
	for (size_t e = 0; e < count; ++e)
		densest = fmaxf(densest, density.values[e]);
	for (int a = 0; a < 3; ++a)
		box->low[a] = density.size[a], box->high[a] = -1;
	for (size_t e = 0; e < count && densest > 0; ++e)
		if (density.values[e] >= densest * (0.5f / 255.0f)) {
			const int at[3] = { (int)(e / ((size_t)ny * nz)), (int)(e / nz % ny), (int)(e % nz) };
			for (int a = 0; a < 3; ++a)
				box->low[a] = at[a] < box->low[a] ? at[a] : box->low[a], box->high[a] = at[a] > box->high[a] ? at[a] : box->high[a];
		}
	vdb_dense_free(&density);
	box->ok = 1;
}

static void read_later_smoke_box(void* context, int i, int thread) {
	read_smoke_box(context, i + 1, thread);
}

/* What the framing finds. */
typedef struct Framing {
	int     n;
	double  origin[3], voxel; /* the last frame's */
	double  half, largest_box;
	double* smoke_side; /* per frame: its smoke box's largest side, in metres: the size of the light it casts */
} Framing;

/* The pictures show x (their right) and z (their top): half their width reaches the farthest smoke along either.
 * Returns 0 with a message on stderr. */
static int frame_the_smoke(const char* vdb_dir, const char* prefix, const int* numbers, int count, Framing* framing) {
	SmokeBox*  boxes = calloc((size_t)count, sizeof(SmokeBox));
	SmokeBoxes job   = { vdb_dir, prefix, numbers, { 0, 0, 0 }, boxes };
	/* the first frame alone: the grid's size comes from its metadata (original_texture_resolution) */
	read_smoke_box(&job, 0, 0);
	if (boxes[0].ok) {
		const int* size = boxes[0].size;
		if (size[0] != size[1] || size[1] != size[2]) {
			fprintf(stderr, "%s/%s%d.vdb: the grid isn't a cube (%d x %d x %d)\n", vdb_dir, prefix, numbers[0], size[0], size[1], size[2]);
			free(boxes);
			return 0;
		}
		framing->n  = size[0];
		job.size[0] = job.size[1] = job.size[2] = framing->n;
		parallel_for_threads(count - 1, READ_THREADS, read_later_smoke_box, &job);
	}
	framing->smoke_side = calloc((size_t)count, sizeof(double));
	for (int i = 0; i < count; ++i) {
		const SmokeBox* box = &boxes[i];
		if (!box->ok) {
			fprintf(stderr, "%s\n", box->err);
			free(boxes);
			return 0;
		}
		memcpy(framing->origin, box->origin, sizeof framing->origin);
		framing->voxel = box->voxel;
		if (box->high[0] < 0)
			continue;
		for (int a = 0; a < 3; ++a) {
			const double side    = (box->high[a] - box->low[a] + 1) * framing->voxel;
			framing->smoke_side[i] = fmax(framing->smoke_side[i], side);
			framing->largest_box   = fmax(framing->largest_box, side);
			if (a != 1)
				framing->half = fmax(framing->half, fmax(fabs(framing->origin[a] + (box->low[a] - 1) * framing->voxel),
														 fabs(framing->origin[a] + (box->high[a] + 1) * framing->voxel)));
		}
	}
	free(boxes);
	return 1;
}

/* ---- The frames ---- */

/* What the frames have in common. */
typedef struct Bake {
	SixwayExport      export;
	SixwayCalibration calibration;
	SixwayLight       light;
	SixwayPictures    pictures;
	const char*       vdb_dir;
	const int*        numbers;
	int               n;
	double            origin[3], voxel;
} Bake;

/* The weights for the frames before the first with enough smoke in all three cameras: that frame's. Returns 0 with a
 * message on stderr. */
static int solve_first_weights(Bake* bake, int count) {
	for (int i = 0; i < count; ++i) {
		static const char* density_name[1] = { "density" };
		static const int   origin[3]       = { 0, 0, 0 };
		const int          size[3]         = { bake->n, bake->n, bake->n };
		char               path[1200], err[512];
		VdbDense           density;
		snprintf(path, sizeof path, "%s/%s%d.vdb", bake->vdb_dir, bake->export.prefix, bake->numbers[i]);
		if (!vdb_read_dense(path, density_name, 1, origin, size, &density, err, sizeof err)) {
			fprintf(stderr, "%s\n", err);
			return 0;
		}
		double            unused[3];
		SixwayFrameReport report;
		const SixwayGrid  grid   = { density.values, bake->n, bake->voxel, { bake->origin[0], bake->origin[1], bake->origin[2] } };
		const int         solved = sixway_light_frame(&bake->export, &bake->calibration, &bake->light, bake->numbers[i], &grid,
												   &bake->pictures, NULL, unused, &report);
		vdb_dense_free(&density);
		if (!solved)
			return 0;
		if (solved == 1) {
			printf("WEIGHTS for the first frames from frame %d, the first with enough smoke\n", bake->numbers[i]);
			return 1;
		}
	}
	fprintf(stderr, "no frame has enough smoke in all three cameras to solve the light\n");
	return 0;
}

/* A frame's VDB, read on its own thread while the frame before is computed. There are two, used in turn, and each
 * keeps its grids' memory for its next frame. */
typedef struct FrameRead {
	char        path[1200];
	const int*  size;
	VdbDense    grids[2]; /* the density and the velocity */
	int         ok;
	char        err[512];
	SDL_Thread* thread;
} FrameRead;

static int SDLCALL read_frame_grids(void* context) {
	static const char* names[2]  = { "density", "velocity" };
	static const int   origin[3] = { 0, 0, 0 };
	FrameRead*         read      = context;
	read->ok = vdb_read_dense_reuse(read->path, names, 2, origin, read->size, read->grids, read->err, sizeof read->err);
	return 0;
}

static void start_reading(FrameRead* read, const Bake* bake, int frame, const int* size) {
	snprintf(read->path, sizeof read->path, "%s/%s%d.vdb", bake->vdb_dir, bake->export.prefix, frame);
	read->size   = size;
	read->thread = SDL_CreateThread(read_frame_grids, "vdb", read);
}

/* The buffers of the frames' loop. */
typedef struct FrameBuffers {
	float*    maps;
	float *   view_density, *view_velocity; /* the grids turned to the six-way's axes */
	FrameRead reads[2];
} FrameBuffers;

static void print_frame(const SixwayFrame* frame, const Crop* crop, const SixwayFrameReport* report, double seconds) {
	char solved[3][64];
	for (int a = 0; a < 3; ++a)
		if (report->error[a] < 0)
			snprintf(solved[a], sizeof solved[a], "not solved");
		else
			snprintf(solved[a], sizeof solved[a], "%.1f%% (colour %.3f)", report->error[a] * 100, report->colour_error[a]);
	printf("FRAME %d: time %.4f s, crop %d x %d, k %.3f, alpha against the VDB %.4f, light error side-lit %s, front-lit %s, "
		   "backlit %s%s (%.1f s)\n",
		   frame->number, frame->time, crop->width, crop->height, report->k, report->alpha_match, solved[0], solved[1], solved[2],
		   report->edge ? ", smoke at a picture's edge" : "", seconds);
	fflush(stdout);
}

/* One frame, from its grids: its maps, test image, crop, fire and velocity. Returns 0 with a message on stderr. */
static int bake_frame(Bake* bake, const VdbDense* grids, const char* path, FrameBuffers* buffers, SixwayFrame* frame, Crop* crop,
					  SixwayFrameReport* report) {
	const int        n      = bake->n;
	const int        pixels = bake->pictures.pixels;
	const SixwayGrid grid   = { grids[0].values, n, bake->voxel, { bake->origin[0], bake->origin[1], bake->origin[2] } };
	if (!sixway_light_frame(&bake->export, &bake->calibration, &bake->light, frame->number, &grid, &bake->pictures, buffers->maps,
							frame->cast, report))
		return 0;
	frame->time     = grids[0].simulation_time;
	frame->test     = malloc(sizeof(float) * (size_t)pixels * pixels * 2);
	frame->velocity = malloc(sizeof(float) * (size_t)pixels * pixels * 2);
	sixway_test_image(buffers->maps, pixels, frame->test);
	/* the fire over the crop, for its own crop once the explosion's brightest fire is known */
	if (sixway_crop_frame(buffers->maps, pixels, bake->pictures.half, crop))
		frame->fire = sixway_crop_fire(buffers->maps, pixels, crop, &frame->fire_peak);
	/* the velocity seen from the front, from the grids turned to the six-way's axes */
	sixway_turn_to_view(grids[0].values, n, 1, buffers->view_density);
	sixway_turn_to_view(grids[1].values, n, 3, buffers->view_velocity);
	const SixwayGrid view = { buffers->view_density, n, bake->voxel, { bake->origin[0], bake->origin[2], -(bake->origin[1] + (n - 1) * bake->voxel) } };
	sixway_front_velocity(&view, buffers->view_velocity, report->k, &bake->pictures, frame->velocity);
	if (frame->time < 0) {
		fprintf(stderr, "%s: no simulation_time in the grids' metadata\n", path);
		return 0;
	}
	return 1;
}

/* Every frame, its VDB read while the one before is computed. Returns 0 with a message on stderr. */
static int bake_frames(Bake* bake, SixwayFrame* frames, Crop* crops, int count) {
	const int    n      = bake->n;
	const int    pixels = bake->pictures.pixels;
	const int    size[3] = { n, n, n };
	FrameBuffers buffers;
	memset(&buffers, 0, sizeof buffers);
	buffers.maps          = malloc(sizeof(float) * (size_t)pixels * pixels * MAP_CHANNELS);
	buffers.view_density  = malloc(sizeof(float) * (size_t)n * n * n);
	buffers.view_velocity = malloc(sizeof(float) * (size_t)n * n * n * 3);
	int ok = 1, edge_frames = 0;
	start_reading(&buffers.reads[0], bake, bake->numbers[0], size);
	for (int i = 0; i < count && ok; ++i) {
		const double start = now_s();
		FrameRead*   read  = &buffers.reads[i % 2];
		SDL_WaitThread(read->thread, NULL);
		if (!read->thread || !read->ok) {
			fprintf(stderr, "%s\n", read->thread ? read->err : "the VDB's reading thread didn't start");
			return 0;
		}
		if (i + 1 < count)
			start_reading(&buffers.reads[(i + 1) % 2], bake, bake->numbers[i + 1], size);
		SixwayFrameReport report;
		frames[i].number = bake->numbers[i];
		ok               = bake_frame(bake, read->grids, read->path, &buffers, &frames[i], &crops[i], &report);
		if (ok) {
			edge_frames += report.edge;
			print_frame(&frames[i], &crops[i], &report, now_s() - start);
		}
	}
	free(buffers.maps), free(buffers.view_density), free(buffers.view_velocity);
	for (int r = 0; r < 2; ++r)
		for (int g = 0; g < 2; ++g)
			vdb_dense_free(&buffers.reads[r].grids[g]);
	sixway_light_free(&bake->light);
	if (ok && edge_frames)
		printf("WARNING: smoke touches a camera picture's edge in %d frames: it's cut there; widen the cameras\n", edge_frames);
	return ok;
}

/* With --max-error: prints how many frames each error from 0.01 to 0.12 keeps, then keeps those of max_error, moved
 * to the front of the arrays. Returns how many. */
static int choose_frames(SixwayFrame* frames, Crop* crops, double* smoke_side, int count, double scale, double max_error, int pixels) {
	static const double tries[] = { 0.01, 0.02, 0.03, 0.05, 0.08, 0.12 };
	uint8_t*            keep    = malloc((size_t)count);
	for (size_t t = 0; t < sizeof tries / sizeof tries[0]; ++t)
		printf("FRAMES with --max-error %g: %d of %d\n", tries[t], sixway_pick_frames(frames, count, scale, tries[t], pixels, keep, 0),
			   count);
	const int kept = sixway_pick_frames(frames, count, scale, max_error, pixels, keep, 1);
	int       at   = 0;
	for (int i = 0; i < count; ++i) {
		if (!keep[i]) {
			free(frames[i].test), free(frames[i].velocity), free(frames[i].fire);
			sixway_free_crop(&crops[i]);
			continue;
		}
		frames[at] = frames[i], crops[at] = crops[i], smoke_side[at] = smoke_side[i];
		++at;
	}
	free(keep);
	printf("FRAMES %d kept with --max-error %g\n", kept, max_error);
	return at;
}

/* ---- The files ---- */

/* What the YAML file needs beyond the frames. */
typedef struct FlipbookFacts {
	const char*       name;
	int               pixels;
	double            half, largest_box, playback_fps, spacing, fire_peak, scale;
	Pages             pages;
	const char*       look;
	const SixwayLook* fitted;
} FlipbookFacts;

static void write_frame_entry(FILE* yaml, const SixwayFrame* frame, double start, double playback, double smoke_side, const Crop* crop,
							  const Crop* flow, const Crop* fire) {
	fprintf(yaml, "  - {time: %.9g, smoke_m: %.6g, page: %d, rect: [%d, %d, %d, %d], at: [%d, %d]", (frame->time - start) * playback,
			smoke_side, crop->width ? crop->page : -1, crop->page_x, crop->page_y, crop->width, crop->height, crop->x, crop->y);
	if (flow->width)
		fprintf(yaml, ", flow_page: %d, flow_rect: [%d, %d, %d, %d], flow_at: [%d, %d]", flow->page, flow->page_x, flow->page_y,
				flow->width, flow->height, flow->x, flow->y);
	if (fire->width)
		fprintf(yaml, ", fire_page: %d, fire_rect: [%d, %d, %d, %d], fire_at: [%d, %d]", fire->page, fire->page_x, fire->page_y,
				fire->width, fire->height, fire->x, fire->y);
	fprintf(yaml, "}\n");
}

/* The light the explosion casts, per frame, over its brightest channel of any frame, as volume_bake pack writes it. */
static void write_cast_light(FILE* yaml, const SixwayFrame* frames, int count) {
	double peak = 0;
	for (int i = 0; i < count; ++i)
		for (int c = 0; c < 3; ++c)
			peak = fmax(peak, frames[i].cast[c]);
	fprintf(yaml, "light_peak_fit_units: %.9g  # the brightest channel of any frame, before the division\n", peak);
	fprintf(yaml, "light:  # per frame: the fire's light, linear RGB, over its brightest channel of any frame\n");
	for (int i = 0; i < count; ++i)
		fprintf(yaml, "  - [%.6g, %.6g, %.6g]\n", peak > 0 ? frames[i].cast[0] / peak : 0, peak > 0 ? frames[i].cast[1] / peak : 0,
				peak > 0 ? frames[i].cast[2] / peak : 0);
}

/* The look: --look's file as it is (JSON is YAML too, so its text is the key's value), or the fitted one. */
static int write_look(FILE* yaml, const FlipbookFacts* facts) {
	if (!facts->look) {
		fprintf(yaml, "colour_treatment:  # fitted from cam_front's layer \"%s\"\n", facts->fitted->sdr_layer);
		sixway_look_write(yaml, facts->fitted, "  ");
		return 1;
	}
	char* json = read_file(facts->look, NULL);
	if (!json) {
		fprintf(stderr, "%s: can't be read\n", facts->look);
		return 0;
	}
	fprintf(yaml, "colour_treatment:\n");
	for (char* line = strtok(json, "\n"); line; line = strtok(NULL, "\n"))
		fprintf(yaml, "  %s\n", line);
	free(json);
	return 1;
}

/* NAME_sixway.yaml. The game only needs time as the explosion plays: EmberGen's export plays a frame every
 * 1 / playback_fps seconds, so a second of simulation lasts 1 / (playback_fps spacing) seconds, `spacing` the simulation
 * time between the export's frames. The explosion lasts from its first frame to the end of its last, one more
 * 1 / playback_fps. Returns 0 with a message on stderr. */
static int write_yaml(const char* out_dir, const FlipbookFacts* facts, const SixwayFrame* frames, const Crop* crops, const Crop* flows,
					  const Crop* fires, const double* smoke_side, int count) {
	static const char* const map_names[MAPS + 1] = { "responses_a", "responses_b", "fire", "colour", "depth", "flow" };
	const double             playback = facts->spacing > 0 ? 1.0 / (facts->playback_fps * facts->spacing) : 1.0;
	const double             duration = (frames[count - 1].time - frames[0].time) * playback + 1.0 / facts->playback_fps;
	const char*              name     = facts->name;
	const Pages*             pages    = &facts->pages;
	char                     path[1200];
	snprintf(path, sizeof path, "%s/%s_sixway.yaml", out_dir, name);
	FILE* yaml = fopen(path, "w");
	if (!yaml) {
		fprintf(stderr, "%s: can't be written\n", path);
		return 0;
	}
	fprintf(yaml, "# %s: a six-way explosion flipbook, written by volume_bake sixway\n", name);
	fprintf(yaml, "pixels: %d  # the pictures' width and height\n", facts->pixels);
	fprintf(yaml, "picture_m: %.6g  # the width the pictures cover, in metres of the simulation, centred on its origin\n", 2 * facts->half);
	fprintf(yaml, "box_m: %.6g  # the largest smoke box over the frames, in metres\n", facts->largest_box);
	fprintf(yaml, "duration_s: %.9g  # how long the explosion lasts as it plays, in seconds, to the end of its last frame\n", duration);
	fprintf(yaml, "fire_peak: %.9g  # the luminance of the brightest fire over all frames, in the units the fire is stored in\n",
			facts->fire_peak);
	fprintf(yaml, "# the scale fitted for the VDB's velocity, already in the flows: %.6g\n", facts->scale);
	fprintf(yaml, "pages: {size: %d, count: %d, levels: %d}\n", pages->size, pages->maps, LEVELS);
	fprintf(yaml, "flow_pages: {size: %d, count: %d, range: %g}  # the motion, over range times the pictures' width\n",
			pages->size / FLOW_DIVISOR, pages->flows, FLOW_RANGE);
	fprintf(yaml, "fire_pages: {size: %d, count: %d, levels: %d}  # the fire's own crops, where it shows\n", pages->size, pages->fire, LEVELS);
	fprintf(yaml, "maps: {");
	for (int map = 0; map <= MAPS; ++map)
		fprintf(yaml, "%s%s: %s_%s.ktx2", map ? ", " : "", map_names[map], name, map_names[map]);
	fprintf(yaml, ", cells: %s_cells.bin}\n", name);
	fprintf(yaml, "frames:  # when the frame shows, in seconds from the explosion's start; the largest side of the smoke's box, in metres (the size of the light the\n"
				  "  # explosion casts); the frame's page, its rectangle there (x, y, width, height) and where it starts in the\n"
				  "  # picture; its flow to the next frame: page, rectangle, start in the picture, at a quarter size; its fire's\n"
				  "  # page, rectangle and start, where it shows\n");
	for (int i = 0; i < count; ++i)
		write_frame_entry(yaml, &frames[i], frames[0].time, playback, smoke_side[i], &crops[i], &flows[i], &fires[i]);
	write_cast_light(yaml, frames, count);
	const int ok = write_look(yaml, facts);
	fclose(yaml);
	return ok;
}

/* NAME_cells.bin: "SIXCELL1", then little-endian uint32 values: the version, a cell's size in pixels, the cells across
 * the picture, the frames and the rectangles; per frame, its first rectangle and how many; then each rectangle as four
 * bytes, x0, y0, x1, y1 in cells, the ends excluded. Returns 0 with a message on stderr. */
static int write_cells(const char* out_dir, const char* name, int pixels, const int* first, const int* rectangles, int count,
					   const uint8_t* cells, int total) {
	char path[1200];
	snprintf(path, sizeof path, "%s/%s_cells.bin", out_dir, name);
	FILE* file = fopen(path, "wb");
	if (!file) {
		fprintf(stderr, "%s: can't be written\n", path);
		return 0;
	}
	const uint32_t head[5] = { 1, CELL, (uint32_t)(pixels / CELL), (uint32_t)count, (uint32_t)total };
	fwrite("SIXCELL1", 1, 8, file);
	fwrite(head, sizeof head[0], 5, file);
	for (int i = 0; i < count; ++i) {
		const uint32_t frame[2] = { (uint32_t)first[i], (uint32_t)rectangles[i] };
		fwrite(frame, sizeof frame[0], 2, file);
	}
	fwrite(cells, 4, (size_t)total, file);
	fclose(file);
	return 1;
}

/* ---- The command ---- */

/* The fire's crops, around the fire over FIRE_VISIBLE of the explosion's brightest. Returns that threshold, and the
 * brightest in *peak. */
static double crop_fires(const SixwayFrame* frames, const Crop* crops, Crop* fires, int count, int pixels, double* peak) {
	*peak = 0;
	for (int i = 0; i < count; ++i)
		*peak = fmax(*peak, frames[i].fire_peak);
	const double threshold = FIRE_VISIBLE * *peak;
	int          with_fire = 0;
	for (int i = 0; i < count; ++i)
		if (frames[i].fire)
			with_fire += sixway_crop_fire_pages(frames[i].fire, &crops[i], pixels, threshold, &fires[i]);
	printf("FIRE in %d of %d frames (over %.3g, %g of the brightest)\n", with_fire, count, threshold, FIRE_VISIBLE);
	return threshold;
}

/* Bakes the flipbook once the look and the export are known. Returns the exit code. */
static int bake(const BakeOptions* options, Bake* bake_state, const SixwayLook* fitted, StepTimes* steps, double start, int count) {
	const int pixels = options->pixels;
	Framing   framing;
	memset(&framing, 0, sizeof framing);
	if (!frame_the_smoke(bake_state->vdb_dir, bake_state->export.prefix, bake_state->numbers, count, &framing))
		return 1;
	if (options->width > 0)
		framing.half = options->width / 2;
	printf("FRAMING %d frames: the pictures cover %.1f m, the largest smoke box is %.1f m, %d x %d pixels (%.2f s)\n", count, 2 * framing.half,
		   framing.largest_box, pixels, pixels, now_s() - start);
	fflush(stdout);
	step_end(steps, "framing");
	bake_state->n        = framing.n;
	bake_state->voxel    = framing.voxel;
	bake_state->pictures = (SixwayPictures) { pixels, framing.half };
	memcpy(bake_state->origin, framing.origin, sizeof framing.origin);
	/* the cameras' framing and EmberGen's sharpening, on three frames */
	const int measured[3] = { bake_state->numbers[count * 3 / 10], bake_state->numbers[count / 2], bake_state->numbers[count * 7 / 10] };
	if (!sixway_calibrate(&bake_state->export, measured, 3, &bake_state->calibration))
		return 1;
	step_end(steps, "calibration");
	SixwayFrame* frames = calloc((size_t)count, sizeof(SixwayFrame));
	Crop*        crops  = calloc((size_t)count, sizeof(Crop));
	bc6h_codec_init();
	bc7_codec_init();
	if (!solve_first_weights(bake_state, count))
		return 1;
	step_end(steps, "first weights");
	if (!bake_frames(bake_state, frames, crops, count))
		return 1;
	step_end(steps, "frames");
	const double scale = sixway_fit_velocity_scale(frames, count, pixels);
	printf("SCALE %g (the VDB's velocity over a second of simulation)\n", scale);
	step_end(steps, "velocity scale");
	/* the playback rate comes from the simulation's spacing, before any frame is left out */
	const double spacing = count > 1 ? (frames[count - 1].time - frames[0].time) / (count - 1) : 0;
	if (options->max_error > 0 && count > 2) {
		count = choose_frames(frames, crops, framing.smoke_side, count, scale, options->max_error, pixels);
		step_end(steps, "frame choice");
	}
	sixway_make_flows(frames, count, scale, pixels);
	double     fire_peak;
	Crop*      fires          = calloc((size_t)count, sizeof(Crop));
	const double fire_threshold = crop_fires(frames, crops, fires, count, pixels, &fire_peak);
	int*       first          = calloc((size_t)count, sizeof(int));
	int*       rectangles     = calloc((size_t)count, sizeof(int));
	int        total          = 0;
	uint8_t*   cells          = sixway_step_cells(frames, crops, count, pixels, fire_threshold, first, rectangles, &total);
	double     share          = 0;
	for (int r = 0; r < total; ++r) {
		const uint8_t* rectangle = cells + (size_t)r * 4;
		share += (double)(rectangle[2] - rectangle[0]) * (rectangle[3] - rectangle[1]) * CELL * CELL / ((double)pixels * pixels);
	}
	printf("CELLS %d rectangles, on average %.1f%% of the picture per step\n", total, 100 * share / count);
	/* the flows' crops: each covers both frames' crops, at a quarter of the size */
	Crop* flows = calloc((size_t)count, sizeof(Crop));
	for (int i = 0; i + 1 < count; ++i)
		sixway_crop_flow(frames[i].flow, &crops[i], &crops[i + 1], pixels, &flows[i]);
	step_end(steps, "flows and crops");
	const Pages pages = sixway_place_pages(crops, fires, flows, count, pixels);
	size_t      gpu_bytes = 0, file_bytes = 0;
	if (!sixway_write_pages(options->out_dir, options->name, &pages, crops, fires, flows, count, &gpu_bytes, &file_bytes))
		return 1;
	const FlipbookFacts facts = { options->name, pixels, framing.half, framing.largest_box, options->playback_fps, spacing, fire_peak,
								  scale,         pages,  options->look, fitted };
	if (!write_yaml(options->out_dir, &facts, frames, crops, flows, fires, framing.smoke_side, count) ||
		!write_cells(options->out_dir, options->name, pixels, first, rectangles, count, cells, total))
		return 1;
	printf("PAGES %d of %d pixels, %d flow pages of %d: %.1f MB on the GPU (up to %.1f MB with the tiles' padding), %.1f MB of "
		   "files\n",
		   pages.maps, pages.size, pages.flows, pages.size / FLOW_DIVISOR, gpu_bytes / 1e6, sixway_pages_padded_bytes(&pages) / 1e6,
		   file_bytes / 1e6);
	step_end(steps, "pages and files");
	for (int i = 0; i < count; ++i) {
		free(frames[i].test), free(frames[i].velocity), free(frames[i].flow), free(frames[i].fire);
		sixway_free_crop(&crops[i]), sixway_free_crop(&fires[i]), sixway_free_crop(&flows[i]);
	}
	free(frames), free(crops), free(fires), free(flows), free(cells), free(first), free(rectangles), free(framing.smoke_side);
	return 0;
}

int sixway_bake_main(int argc, char** argv) {
	BakeOptions options;
	const int   bad = parse_options(argc, argv, &options);
	if (bad)
		return bad;
	g_threads = options.threads < 1 ? 1 : options.threads > MAX_THREADS ? MAX_THREADS : options.threads;
	char vdb_dir[1024], prefix[256];
	snprintf(vdb_dir, sizeof vdb_dir, "%s/vdb", options.export_dir);
	int*      numbers = NULL;
	const int all     = list_vdb_frames(vdb_dir, prefix, sizeof prefix, &numbers);
	int       count   = 0;
	for (int i = 0; i < all; ++i)
		if (options.first < 0 || (numbers[i] >= options.first && numbers[i] <= options.last))
			numbers[count++] = numbers[i];
	if (count < 2) {
		fprintf(stderr, "%s: fewer than 2 frames\n", vdb_dir);
		return 1;
	}
	double light_intensity = 100;
	read_export_facts(options.export_dir, &options.playback_fps, &light_intensity);
	if (!(options.playback_fps > 0)) {
		fprintf(stderr, "%s/export.json: no playback_fps, the rate the export plays its frames at (or --playback-fps N)\n",
				options.export_dir);
		return 1;
	}
	const double start = now_s();
	StepTimes    steps = { 0 };
	steps.mark         = start;
	SixwayLook fitted;
	if (!options.look) {
		char err[1024];
		if (!sixway_look_from_export(options.export_dir, &fitted, err, sizeof err)) {
			fprintf(stderr, "%s\nThe look is fitted from cam_front's Render All exported with SDR too (see modding/explosions.md), "
							"or read from --look FILE\n",
					err);
			return 1;
		}
		printf("LOOK fitted on %d frames, from the layer \"%s\": exposure %.4f; the mean gap to EmberGen's display is %.4f "
			   "with the look, %.4f without it (%.1f s)\n",
			   fitted.frames, fitted.sdr_layer, fitted.exposure, fitted.gap_look, fitted.gap_agx, now_s() - start);
		step_end(&steps, "look");
	}
	SDL_CreateDirectory(options.out_dir);
	Bake state;
	memset(&state, 0, sizeof state);
	state.export  = (SixwayExport) { options.export_dir, prefix, light_intensity };
	state.vdb_dir = vdb_dir;
	state.numbers = numbers;
	const int code = bake(&options, &state, &fitted, &steps, start, count);
	free(numbers);
	if (code)
		return code;
	printf("DONE in %.1f s:", now_s() - start);
	for (int s = 0; s < steps.count; ++s)
		printf("%s %s %.1f s", s ? "," : "", steps.name[s], steps.seconds[s]);
	printf("\n");
	return 0;
}
