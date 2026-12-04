/*
 * effect_bake volume-flipbook [--pixels N] [--scene-capture PATH] [--sun X,Y,Z] [--ambient A] [--peak P]
 *                             [--work DIR] FOLDER NAME
 *
 * Bakes the flat flipbook of an explosion volume. An effect's volume layer draws it where the volume itself
 * isn't drawn (modding/effects.md). FOLDER is the mod's flight/effects/volumes, holding NAME.volume and
 * NAME.yaml. Writes FOLDER/NAME_flipbook.yaml and its pages, from pictures N pixels wide (512 by default).
 *
 * scene_capture (next to effect_bake by default) draws the volume alone, seen from far away along its z axis
 * so the view is nearly flat. It draws one picture per 64 ms, at the middle of the time it shows, for as long
 * as the volume lasts. Each picture covers the volume's extent (AeronVolumeEffect_Extent), centred on its
 * origin. Effects draw the flipbook at the size of the volume's largest smoke box, so the sprite and the
 * volume match.
 *
 * Each frame is drawn twice, over black and over white: the black picture is the premultiplied colour, and
 * the difference gives the alpha. The colour is divided by `peak`, sRGB-encoded and premultiplied. By default
 * `peak` is the 99.9th percentile of the lit pixels in the brightest frame; brighter pixels are clipped. The
 * flipbook stores the peak as volume_brightness, and in flight the game multiplies the sprites by it and by
 * the volume explosions' brightness, so they're as bright as the volume. The sun and the ambient light are
 * baked in. The sun is in camera space (x right, y up, z away from the camera), from the upper left on the
 * camera's side by default.
 *
 * Work files go to --work DIR, which must not exist, or else to a temporary folder that's removed afterwards.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#include "aeron/config_file.h"
#include "aeron/vfs.h"
#include "bake_sprites.h"
#include "effect_bake.h"

/* How long each flipbook picture shows, in seconds. */
#define FLIPBOOK_FRAME_SECONDS 0.064
/* Camera distance, in volume extents. The view is nearly flat (scene_capture needs a field of view of 1 degree). */
#define CAMERA_DISTANCE 50.0

typedef struct PackExtent {
	int    frames;
	double frame_seconds, extent, reach;
} PackExtent;

/* Writes the absolute path of `path` to out. Returns 0 on failure. */
static int absolute_path(const char* path, char* out, size_t size) {
#ifdef _WIN32
	return _fullpath(out, path, size) != NULL;
#else
	char resolved[4096];
	if (!realpath(path, resolved) || strlen(resolved) >= size)
		return 0;
	memcpy(out, resolved, strlen(resolved) + 1);
	return 1;
#endif
}

/* Creates a new temporary folder and writes its path. Returns 0 on failure. */
static int make_temporary_folder(char* path, size_t size) {
#ifdef _WIN32
	const char* tmp = getenv("TEMP");
	snprintf(path, size, "%s/volume_flipbook_%d", tmp && tmp[0] ? tmp : ".", (int)_getpid());
	return BakeSprites_MakeDirs(path);
#else
	const char* tmp = getenv("TMPDIR");
	snprintf(path, size, "%s/volume_flipbook_XXXXXX", tmp && tmp[0] ? tmp : "/tmp");
	return mkdtemp(path) != NULL;
#endif
}

static void remove_folder(const char* path) {
	char command[1200];
#ifdef _WIN32
	snprintf(command, sizeof command, "rmdir /s /q \"%s\"", path);
#else
	snprintf(command, sizeof command, "rm -rf \"%s\"", path);
#endif
	(void)system(command);
}

static int flipbook_error(const char* message, const char* detail) {
	fprintf(stderr, "volume-flipbook: %s%s%s\n", message, detail ? ": " : "", detail ? detail : "");
	return 0;
}

/* Prints why the command stops, and returns `code`. */
static int flipbook_exit(int code, const char* message, const char* detail) {
	flipbook_error(message, detail);
	return code;
}

/* Reads the pack's frame count and rate, and its extent as aeron measures it: the largest side of the frames' smoke
 * boxes, grown by a voxel on each side. Also sets `reach`, the farthest a box goes from the grid's centre along any
 * axis. */
static int read_pack_extent(const char* folder, const char* name, PackExtent* out) {
	AeronVfs*        vfs  = AeronVfs_Create(NULL);
	AeronConfigFile* file = NULL;
	AeronConfigError error;
	char             path[512];
	memset(&error, 0, sizeof error);
	snprintf(path, sizeof path, "%s.yaml", name);
	if (!vfs || !AeronVfs_SetRoot(vfs, AERON_VFS_ROOT_ASSET, folder) ||
		!AeronConfigFile_LoadYamlEx(vfs, AERON_VFS_ROOT_ASSET, path, &file, &error)) {
		AeronVfs_Destroy(vfs);
		return flipbook_error("the pack's YAML can't be read", path);
	}
	const AeronConfigNode* root   = AeronConfigFile_Root(file);
	const AeronConfigNode* frames = AeronConfigNode_MapGet(root, "frame");
	const int              grid   = (int)AeronConfigNode_Int(AeronConfigNode_MapGet(root, "grid"), 0);
	const double           voxel  = AeronConfigNode_Float(AeronConfigNode_MapGet(root, "voxel"), 0);
	out->frames                   = (int)AeronConfigNode_Int(AeronConfigNode_MapGet(root, "frames"), 0);
	out->frame_seconds            = AeronConfigNode_Float(AeronConfigNode_MapGet(root, "frame_seconds"), 0);
	out->extent = out->reach = 0;
	int ok = grid > 0 && voxel > 0 && out->frames > 0 && out->frame_seconds > 0 &&
			 (int)AeronConfigNode_SequenceCount(frames) == out->frames;
	for (int f = 0; ok && f < out->frames; ++f) {
		const AeronConfigNode* box = AeronConfigNode_MapGet(AeronConfigNode_SequenceGet(frames, (size_t)f), "box");
		if (AeronConfigNode_SequenceCount(box) != 6) {
			ok = 0;
			break;
		}
		int b[6];
		for (int k = 0; k < 6; ++k)
			b[k] = (int)AeronConfigNode_Int(AeronConfigNode_SequenceGet(box, (size_t)k), -1);
		if (b[3] < b[0])
			continue; /* no smoke */
		for (int a = 0; a < 3; ++a) {
			const int lo = b[a] - 1 > 0 ? b[a] - 1 : 0, hi = b[3 + a] + 2 < grid ? b[3 + a] + 2 : grid;
			out->extent  = fmax(out->extent, (hi - lo) * voxel);
			out->reach   = fmax(out->reach, fmax(0.5 * grid - lo, hi - 0.5 * grid) * voxel);
		}
	}
	AeronConfigFile_Destroy(file);
	AeronVfs_Destroy(vfs);
	return ok && out->extent > 0 ? 1 : flipbook_error("the YAML has no frames with smoke, or isn't a pack's YAML", path);
}

/* Draws the frames over `background` with scene_capture into `dir`. scene_capture runs in `work`, since it reads its
 * YAML and writes its pictures relative to the working folder. */
static int capture_frames(const char* scene_capture, const char* work, const char* folder, const char* name, const PackExtent* pack,
					  int game_frames, int pixels, const double sun[3], double ambient, double background, char* dir, size_t dir_size) {
	char base[32], yaml[1024], log[1024], command[4096], absolute[1024];
	snprintf(base, sizeof base, "%s_%d", background > 0 ? "white" : "black", pixels);
	snprintf(dir, dir_size, "%s/%s", work, base);
	snprintf(yaml, sizeof yaml, "%s.yaml", dir);
	snprintf(log, sizeof log, "%s.log", dir);
	if (!absolute_path(folder, absolute, sizeof absolute))
		return flipbook_error("the folder can't be found", folder);
	FILE* y = fopen(yaml, "w");
	if (!y)
		return flipbook_error("can't write", yaml);
	const double distance = CAMERA_DISTANCE * pack->extent;
	const double fov      = 2.0 * atan(0.5 * pack->extent / distance) * 180.0 / 3.14159265358979;
	/* time of the first picture, in pack frames: the middle of the first flipbook frame */
	const double start = 0.5 * FLIPBOOK_FRAME_SECONDS / pack->frame_seconds;
	fprintf(y,
			"# effect_bake volume-flipbook: %s alone, over a background of %g\n"
			"width: %d\nheight: %d\nframes: %d\nfps: %.9g\n"
			"pan_degrees_per_second: 0\npan_direction_degrees: 0\nshutter: 0\nquality: 0\nreference_samples: 0\n"
			"msaa_samples: 1\nvertical_fov_degrees: %.9g\noutput_dir: %s\n"
			"volume_effects:\n  alone: true\n  background: %g\n  resolution: 1\n  ambient: %.9g\n"
			"  sun: { direction: [%.9g, %.9g, %.9g], color: [1, 1, 1] }\n"
			"  explosions:\n"
			"    - { dir: \"%s\", name: %s, time: %.9g, position: [0, 0, %.9g], rotation: [1, 0, 0, 0], scale: 1, play: true }\n",
			name, background, pixels, pixels, game_frames, 1.0 / FLIPBOOK_FRAME_SECONDS, fov, base, background, ambient, sun[0],
			sun[1], sun[2], absolute, name, start, distance);
	if (fclose(y) != 0)
		return flipbook_error("can't write", yaml);
#ifdef _WIN32
	snprintf(command, sizeof command, "cd /d \"%s\" && \"%s\" %s.yaml > %s.log 2>&1", work, scene_capture, base, base);
#else
	snprintf(command, sizeof command, "cd \"%s\" && \"%s\" %s.yaml > %s.log 2>&1", work, scene_capture, base, base);
#endif
	if (system(command) != 0)
		return flipbook_error("scene_capture failed; see", log);
	return 1;
}

/* Reads one of scene_capture's PFM pictures, top row first. */
static float* read_pfm(const char* path, int pixels) {
	FILE* f = fopen(path, "rb");
	if (!f)
		return NULL;
	char   magic[3] = { 0 };
	int    w = 0, h = 0;
	double scale = 0;
	float* rgb   = NULL;
	if (fscanf(f, "%2s %d %d %lf", magic, &w, &h, &scale) == 4 && !strcmp(magic, "PF") && w == pixels && h == pixels &&
		scale < 0 && fgetc(f) != EOF) {
		const size_t row = (size_t)w * 3;
		rgb              = malloc(row * h * sizeof *rgb);
		for (int r = 0; rgb && r < h; ++r)
			if (fread(rgb + (size_t)(h - 1 - r) * row, sizeof *rgb, row, f) != row) {
				free(rgb);
				rgb = NULL;
			}
	}
	fclose(f);
	return rgb;
}

static int compare_floats(const void* a, const void* b) {
	const float x = *(const float*)a, y = *(const float*)b;
	return (x > y) - (x < y);
}

static uint8_t srgb_byte(double linear) {
	linear          = linear < 0 ? 0 : linear > 1 ? 1 : linear;
	const double s  = linear <= 0.0031308 ? 12.92 * linear : 1.055 * pow(linear, 1.0 / 2.4) - 0.055;
	return (uint8_t)lround(s * 255.0);
}

/* Combines the black and white captures into linear premultiplied RGBA frames, 4 floats per pixel. */
static float* combine_frames(const char* black, const char* white, int game_frames, int pixels) {
	const size_t n   = (size_t)pixels * pixels;
	float*       out = malloc(n * 4 * sizeof *out * (size_t)game_frames);
	for (int i = 0; out && i < game_frames; ++i) {
		char pb[1100], pw[1100];
		snprintf(pb, sizeof pb, "%s/frame_%03d_sharp.pfm", black, i);
		snprintf(pw, sizeof pw, "%s/frame_%03d_sharp.pfm", white, i);
		float *b = read_pfm(pb, pixels), *w = read_pfm(pw, pixels);
		if (!b || !w) {
			flipbook_error("a frame can't be read", !b ? pb : pw);
			free(b), free(w), free(out);
			return NULL;
		}
		float* o = out + (size_t)i * n * 4;
		for (size_t p = 0; p < n; ++p) {
			const double through = ((w[p * 3] - b[p * 3]) + (w[p * 3 + 1] - b[p * 3 + 1]) + (w[p * 3 + 2] - b[p * 3 + 2])) / 3.0;
			for (int c = 0; c < 3; ++c)
				o[p * 4 + c] = b[p * 3 + c] > 0 ? b[p * 3 + c] : 0;
			o[p * 4 + 3] = (float)(through < 0 ? 1 : through > 1 ? 0 : 1 - through);
		}
		free(b), free(w);
	}
	return out;
}

/* Returns the largest 99.9th percentile, over the frames, of the brightest channel of the lit pixels. */
static double brightness_peak(const float* frames, int game_frames, int pixels) {
	const size_t n    = (size_t)pixels * pixels;
	float*       lit  = malloc(n * sizeof *lit);
	double       peak = 0;
	for (int i = 0; lit && i < game_frames; ++i) {
		size_t       count = 0;
		const float* o     = frames + (size_t)i * n * 4;
		for (size_t p = 0; p < n; ++p) {
			const float v = fmaxf(fmaxf(o[p * 4], o[p * 4 + 1]), o[p * 4 + 2]);
			if (v > 1e-4f)
				lit[count++] = v;
		}
		if (!count)
			continue;
		qsort(lit, count, sizeof *lit, compare_floats);
		peak = fmax(peak, lit[(size_t)(0.999 * (double)(count - 1))]);
	}
	free(lit);
	return peak;
}

/* Writes FOLDER/NAME_flipbook.yaml and its pages. Each frame's size is its width in pixels; effects draw it at their
 * volume layer's size instead. */
static int write_flipbook(const char* folder, const char* name, const float* frames, int game_frames, int pixels,
							 double peak) {
	const size_t n   = (size_t)pixels * pixels;
	BakeFrame*   out = calloc((size_t)game_frames, sizeof *out);
	int          ok  = out != NULL;
	for (int i = 0; ok && i < game_frames; ++i) {
		BakeFrame* f = &out[i];
		f->rgba      = malloc(n * 4);
		ok           = f->rgba != NULL;
		f->w = f->h = pixels;
		f->has_id   = 1;
		f->id       = i;
		f->size[0] = f->size[1] = pixels;
		const float* o          = frames + (size_t)i * n * 4;
		for (size_t p = 0; ok && p < n; ++p) {
			for (int c = 0; c < 3; ++c)
				f->rgba[p * 4 + c] = srgb_byte(o[p * 4 + c] / peak);
			f->rgba[p * 4 + 3] = (uint8_t)lround(fmin(fmax(o[p * 4 + 3], 0), 1) * 255.0);
		}
	}
	char comment[320], extra[128], base[96];
	snprintf(comment, sizeof comment,
			 "# Flipbook of the explosion volume %s, written by effect_bake volume-flipbook. Colours are premultiplied. "
			 "Multiplied by\n"
			 "# volume_brightness, they give the volume's radiance.\n",
			 name);
	snprintf(extra, sizeof extra, "volume_brightness: %.9g\n", peak);
	snprintf(base, sizeof base, "%s_flipbook", name);
	const BakeSpriteOptions opt = {
		.write_ktx2 = true, .zstd = true, .bc7_quality = KTX2_BC7_QUALITY_MED, .group_filter = -1, .premultiplied = true
	};
	const BakeAtlasHeader header = { .comment = comment, .game_units = 1, .game_geometry = 1, .extra = extra };
	ok = ok && BakeSprites_PackAndWriteAtlas(&opt, folder, base, &header, out, game_frames);
	for (int i = 0; out && i < game_frames; ++i)
		free(out[i].rgba);
	free(out);
	return ok ? 1 : flipbook_error("the flipbook's atlas can't be written", base);
}

static int parse_vector(const char* s, double v[3]) {
	return sscanf(s, "%lf,%lf,%lf", &v[0], &v[1], &v[2]) == 3;
}

int volume_flipbook_main(int argc, char** argv) {
	char        scene_capture[1024], work[1024] = "";
	double      sun[3] = { -0.45, 0.55, -0.70 }, ambient = 0.0, peak = 0.0;
	const char* pos[2];
	int         npos = 0, keep = 0, pixels = 512;
	/* default: scene_capture next to this program */
	snprintf(scene_capture, sizeof scene_capture, "%s", argv[0]);
	char* slash = strrchr(scene_capture, '/');
	snprintf(slash ? slash + 1 : scene_capture, sizeof scene_capture - (size_t)(slash ? slash + 1 - scene_capture : 0),
			 "scene_capture");
	for (int i = 2; i < argc; ++i) {
		if (!strcmp(argv[i], "--scene-capture") && i + 1 < argc)
			snprintf(scene_capture, sizeof scene_capture, "%s", argv[++i]);
		else if (!strcmp(argv[i], "--pixels") && i + 1 < argc)
			pixels = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--sun") && i + 1 < argc) {
			if (!parse_vector(argv[++i], sun))
				return flipbook_exit(2, "--sun needs X,Y,Z", NULL);
		} else if (!strcmp(argv[i], "--ambient") && i + 1 < argc)
			ambient = atof(argv[++i]);
		else if (!strcmp(argv[i], "--peak") && i + 1 < argc)
			peak = atof(argv[++i]);
		else if (!strcmp(argv[i], "--work") && i + 1 < argc) {
			snprintf(work, sizeof work, "%s", argv[++i]);
			keep = 1;
		} else if (argv[i][0] == '-' && argv[i][1] == '-') {
			return flipbook_exit(2, "unknown option", argv[i]);
		} else if (npos < 2)
			pos[npos++] = argv[i];
		else
			return flipbook_exit(2, "expected only FOLDER NAME", argv[i]);
	}
	if (npos < 2)
		return flipbook_exit(2, "give FOLDER NAME", NULL);
	if (pixels < 4 || pixels > 2048)
		return flipbook_exit(2, "--pixels must be from 4 to 2048", NULL);
	const char* folder = pos[0];
	const char* name   = pos[1];
	char        program[1024];
	if (!absolute_path(scene_capture, program, sizeof program))
		return flipbook_exit(1, "scene_capture can't be found; give --scene-capture PATH", scene_capture);
	snprintf(scene_capture, sizeof scene_capture, "%s", program);
	PackExtent pack;
	if (!read_pack_extent(folder, name, &pack))
		return 1;
	if (pack.reach > 0.5 * pack.extent * 1.001)
		fprintf(stderr, "volume-flipbook: the smoke reaches %.0f%% past the sprite's edge, measured from the volume's centre, and is cut off there\n",
				100.0 * (pack.reach / (0.5 * pack.extent) - 1.0));
	const int game_frames = (int)ceil(pack.frames * pack.frame_seconds / FLIPBOOK_FRAME_SECONDS - 1e-6);
	if (game_frames < 1 || game_frames > 1024)
		return flipbook_exit(1, "the volume lasts too long: a flipbook holds at most 1024 pictures of 64 ms", NULL);
	if (!work[0] ? !make_temporary_folder(work, sizeof work) : !BakeSprites_MakeDirs(work))
		return flipbook_exit(1, "can't make the work folder", work);
	char   black[1100], white[1100];
	float* frames = NULL;
	int    ok     = capture_frames(scene_capture, work, folder, name, &pack, game_frames, pixels, sun, ambient, 0, black, sizeof black) &&
			 capture_frames(scene_capture, work, folder, name, &pack, game_frames, pixels, sun, ambient, 1, white, sizeof white) &&
			 (frames = combine_frames(black, white, game_frames, pixels)) != NULL;
	if (ok && !(peak > 0))
		peak = brightness_peak(frames, game_frames, pixels);
	if (ok && !(peak > 0))
		ok = flipbook_error("the volume is empty in every picture", NULL);
	ok = ok && write_flipbook(folder, name, frames, game_frames, pixels, peak);
	if (ok)
		printf("%s_flipbook: %d frames of %d px, volume_brightness %.4g\n", name, game_frames, pixels, peak);
	free(frames);
	if (!keep)
		remove_folder(work);
	else
		printf("work files kept in %s\n", work);
	return ok ? 0 : 1;
}
