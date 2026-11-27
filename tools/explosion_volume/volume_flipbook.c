/*
 * volume_bake flipbook: an explosion volume's sprites, for the explosion groups a mod draws as volumes
 * (src/xwa_runtime/models/explosion_volumes.h).
 *
 * volume_bake flipbook [--pixels N] [--scene-capture PATH] [--sun X,Y,Z] [--ambient A] [--peak P] [--work DIR] FOLDER
 *                      NAME [GROUP:SCALE]...
 *   FOLDER holds the pack, NAME.volume and NAME.yaml: the mod's flight/explosions. Writes the volume's flipbook,
 *   FOLDER/NAME_flipbook.yaml and its pages, from images N pixels wide (512 by default). Each GROUP (2000 to 2006, or
 *   3000 for the hit sparks) is added to FOLDER/explosions.yaml with this volume and SCALE, its largest smoke box over
 *   the extent the game gives each explosion (3.5 keeps about the size of the classic sprites at 1080 lines); the
 *   groups already there are kept. Every group of the volume draws this one flipbook, so they share its pages.
 *
 * The frames are aeron's own pictures of the volume, drawn by scene_capture (beside volume_bake by default) with the
 * volume alone, seen from far away along its z axis so the view is nearly flat. One image per 64 ms frame of the
 * game, at the middle of the time it shows, as long as the volume (the game frees an explosion when its frames run
 * out). Each image covers the volume's extent (AeronVolumeEffect_Extent), centred on its origin: the game makes a
 * volume that size from its sprite's size, so the sprite and the volume match.
 *
 * Each frame is drawn twice, over black and over white: the black one is the premultiplied colour, and the
 * difference gives the alpha. The colour is stored over `peak` (by default the brightest frame's 99.9th percentile
 * of its lit pixels; brighter pixels are clipped), sRGB-encoded and premultiplied, and the flipbook's
 * volume_brightness is that peak: in flight, the game multiplies the sprites by it and by the volume explosions'
 * brightness, so they're as bright as the volume. The sun (in the camera's axes: x right, y up, z away from the
 * camera; by default from the upper left, on the camera's side) and the ambient light are baked in.
 *
 * Work files go to --work DIR, which must not exist, or to a temporary folder that's removed afterwards.
 */
#include "volume_flipbook.h"

#include "bake_sprites.h"
#include "tool_log.h"

#include "aeron/config_file.h"
#include "aeron/vfs.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

#define FB_GAME_FRAME_SECONDS 0.064 /* the game advances an explosion's frame every 16 ticks of 4 ms */
#define FB_MAX_GROUPS 8
#define FB_DISTANCE 50.0 /* the camera's distance, in extents: the view is nearly flat (scene_capture needs a field of view of 1 degree) */

typedef struct FbGroup {
	int    group;
	double scale;
} FbGroup;

typedef struct FbPack {
	int    frames;
	double frame_seconds, extent, reach;
} FbPack;

/* The absolute path of `path`. */
static int fb_absolute(const char* path, char* out, size_t size) {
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

/* A new temporary folder. */
static int fb_temp_folder(char* path, size_t size) {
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

static void fb_remove_folder(const char* path) {
	char command[1200];
#ifdef _WIN32
	snprintf(command, sizeof command, "rmdir /s /q \"%s\"", path);
#else
	snprintf(command, sizeof command, "rm -rf \"%s\"", path);
#endif
	(void)system(command);
}

static int fb_error(const char* message, const char* detail) {
	fprintf(stderr, "flipbook: %s%s%s\n", message, detail ? ": " : "", detail ? detail : "");
	return 0;
}

/* Says why the command stops, and returns its exit code. */
static int fb_exit(int code, const char* message, const char* detail) {
	fb_error(message, detail);
	return code;
}

/* The pack's frame count and rate, and its extent as aeron measures it: the largest side of the frames' boxes, a voxel
 * wider each way than the voxels with smoke. `reach`: how far from the grid's centre a box goes, along any axis. */
static int fb_read_pack(const char* folder, const char* name, FbPack* out) {
	AeronVfs*        vfs  = AeronVfs_Create(NULL);
	AeronConfigFile* file = NULL;
	AeronConfigError error;
	char             path[512];
	memset(&error, 0, sizeof error);
	snprintf(path, sizeof path, "%s.yaml", name);
	if (!vfs || !AeronVfs_SetRoot(vfs, AERON_VFS_ROOT_ASSET, folder) ||
		!AeronConfigFile_LoadYamlEx(vfs, AERON_VFS_ROOT_ASSET, path, &file, &error)) {
		AeronVfs_Destroy(vfs);
		return fb_error("the pack's YAML can't be read", path);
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
	return ok && out->extent > 0 ? 1 : fb_error("the pack's YAML has no frames with smoke, or isn't a pack's", path);
}

/* Draws the frames over `background` into `dir` with scene_capture, run in `work` (it reads its YAML and writes its
 * pictures there, relative to the working folder). */
static int fb_capture(const char* scene_capture, const char* work, const char* folder, const char* name, const FbPack* pack,
					  int game_frames, int pixels, const double sun[3], double ambient, double background, char* dir, size_t dir_size) {
	char base[32], yaml[1024], log[1024], command[4096], absolute[1024];
	snprintf(base, sizeof base, "%s_%d", background > 0 ? "white" : "black", pixels);
	snprintf(dir, dir_size, "%s/%s", work, base);
	snprintf(yaml, sizeof yaml, "%s.yaml", dir);
	snprintf(log, sizeof log, "%s.log", dir);
	if (!fb_absolute(folder, absolute, sizeof absolute))
		return fb_error("the folder can't be found", folder);
	FILE* y = fopen(yaml, "w");
	if (!y)
		return fb_error("can't write", yaml);
	const double distance = FB_DISTANCE * pack->extent;
	const double fov      = 2.0 * atan(0.5 * pack->extent / distance) * 180.0 / 3.14159265358979;
	/* the first image at the middle of the game's first frame, in the pack's frames */
	const double start = 0.5 * FB_GAME_FRAME_SECONDS / pack->frame_seconds;
	fprintf(y,
			"# volume_bake flipbook: %s alone, over a background of %g\n"
			"width: %d\nheight: %d\nframes: %d\nfps: %.9g\n"
			"pan_degrees_per_second: 0\npan_direction_degrees: 0\nshutter: 0\nquality: 0\nreference_samples: 0\n"
			"msaa_samples: 1\nvertical_fov_degrees: %.9g\noutput_dir: %s\n"
			"volume_effects:\n  alone: true\n  background: %g\n  resolution: 1\n  ambient: %.9g\n"
			"  sun: { direction: [%.9g, %.9g, %.9g], color: [1, 1, 1] }\n"
			"  explosions:\n"
			"    - { dir: \"%s\", name: %s, time: %.9g, position: [0, 0, %.9g], rotation: [1, 0, 0, 0], scale: 1, play: true }\n",
			name, background, pixels, pixels, game_frames, 1.0 / FB_GAME_FRAME_SECONDS, fov, base, background, ambient, sun[0],
			sun[1], sun[2], absolute, name, start, distance);
	if (fclose(y) != 0)
		return fb_error("can't write", yaml);
#ifdef _WIN32
	snprintf(command, sizeof command, "cd /d \"%s\" && \"%s\" %s.yaml > %s.log 2>&1", work, scene_capture, base, base);
#else
	snprintf(command, sizeof command, "cd \"%s\" && \"%s\" %s.yaml > %s.log 2>&1", work, scene_capture, base, base);
#endif
	if (system(command) != 0)
		return fb_error("scene_capture failed; see", log);
	return 1;
}

/* A PFM of scene_capture, top row first. */
static float* fb_read_pfm(const char* path, int pixels) {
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

static int fb_cmp_float(const void* a, const void* b) {
	const float x = *(const float*)a, y = *(const float*)b;
	return (x > y) - (x < y);
}

static uint8_t fb_srgb(double linear) {
	linear          = linear < 0 ? 0 : linear > 1 ? 1 : linear;
	const double s  = linear <= 0.0031308 ? 12.92 * linear : 1.055 * pow(linear, 1.0 / 2.4) - 0.055;
	return (uint8_t)lround(s * 255.0);
}

/* The frames of one size: premultiplied colour and alpha, linear, 4 floats a pixel. */
static float* fb_frames(const char* black, const char* white, int game_frames, int pixels) {
	const size_t n   = (size_t)pixels * pixels;
	float*       out = malloc(n * 4 * sizeof *out * (size_t)game_frames);
	for (int i = 0; out && i < game_frames; ++i) {
		char pb[1100], pw[1100];
		snprintf(pb, sizeof pb, "%s/frame_%03d_sharp.pfm", black, i);
		snprintf(pw, sizeof pw, "%s/frame_%03d_sharp.pfm", white, i);
		float *b = fb_read_pfm(pb, pixels), *w = fb_read_pfm(pw, pixels);
		if (!b || !w) {
			fb_error("a frame can't be read", !b ? pb : pw);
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

/* The brightest frame's 99.9th percentile of its lit pixels' brightest channel. */
static double fb_peak(const float* frames, int game_frames, int pixels) {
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
		qsort(lit, count, sizeof *lit, fb_cmp_float);
		peak = fmax(peak, lit[(size_t)(0.999 * (double)(count - 1))]);
	}
	free(lit);
	return peak;
}

/* Adds `groups` to FOLDER/explosions.yaml, each as {KEY: NAME, scale: S}, keeping the other groups there as they are
 * (volumes or six-way flipbooks). */
int VolumeExplosions_WriteGroups(const char* folder, const char* key, const char* name, const int* groups, const double* scales,
								 int count) {
	char             path[1100], line[8][160];
	int              kept = 0;
	AeronVfs*        vfs  = AeronVfs_Create(NULL);
	AeronConfigFile* file = NULL;
	AeronConfigError error;
	memset(&error, 0, sizeof error);
	if (vfs && AeronVfs_SetRoot(vfs, AERON_VFS_ROOT_ASSET, folder) &&
		AeronVfs_Exists(vfs, AERON_VFS_ROOT_ASSET, "explosions.yaml")) {
		if (!AeronConfigFile_LoadYamlEx(vfs, AERON_VFS_ROOT_ASSET, "explosions.yaml", &file, &error)) {
			AeronVfs_Destroy(vfs);
			return fb_error("the folder's explosions.yaml can't be read", error.message);
		}
		const AeronConfigNode* old = AeronConfigNode_MapGet(AeronConfigFile_Root(file), "groups");
		for (size_t i = 0; i < AeronConfigNode_MapCount(old) && kept < 8; ++i) {
			const int              group = atoi(AeronConfigNode_MapKeyAt(old, i));
			const AeronConfigNode* entry = AeronConfigNode_MapValueAt(old, i);
			int                    baked = 0;
			for (int g = 0; g < count; ++g)
				baked |= groups[g] == group;
			if (baked)
				continue;
			const char* kind = AeronConfigNode_MapGet(entry, "sixway") ? "sixway" : "volume";
			snprintf(line[kept], sizeof line[kept], "  %d: {%s: %s, scale: %g}\n", group, kind,
					 AeronConfigNode_String(AeronConfigNode_MapGet(entry, kind), "?"),
					 AeronConfigNode_Float(AeronConfigNode_MapGet(entry, "scale"), 0));
			++kept;
		}
		AeronConfigFile_Destroy(file);
	}
	AeronVfs_Destroy(vfs);
	snprintf(path, sizeof path, "%s/explosions.yaml", folder);
	FILE* y = fopen(path, "w");
	if (!y)
		return fb_error("can't write", path);
	fputs("# The explosion groups drawn as volumes or six-way flipbooks (src/xwa_runtime/models/explosion_volumes.h): each\n"
		  "# one's volume (its pack and flipbook, <volume>_flipbook.yaml, beside this file) or six-way flipbook\n"
		  "# (<name>_sixway.yaml), and its scale: the largest smoke box over the extent the game gives each explosion.\n"
		  "# Written by volume_bake flipbook and volume_bake sixway. A group left out keeps the mod's sprites.\n"
		  "groups:\n",
		  y);
	for (int i = 0; i < kept; ++i)
		fputs(line[i], y);
	for (int g = 0; g < count; ++g)
		fprintf(y, "  %d: {%s: %s, scale: %g}\n", groups[g], key, name, scales[g]);
	return fclose(y) == 0 ? 1 : fb_error("can't write", path);
}

/* Writes FOLDER/NAME_flipbook.yaml and its pages. Each frame's size is its width in pixels, for the map and the
 * targeting computer; in flight, the game draws it at each group's scale instead. */
static int fb_write_flipbook(const char* folder, const char* name, const float* frames, int game_frames, int pixels,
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
				f->rgba[p * 4 + c] = fb_srgb(o[p * 4 + c] / peak);
			f->rgba[p * 4 + 3] = (uint8_t)lround(fmin(fmax(o[p * 4 + 3], 0), 1) * 255.0);
		}
	}
	char comment[320], extra[128], base[96];
	snprintf(comment, sizeof comment,
			 "# The flipbook of the explosion volume %s, written by volume_bake flipbook: premultiplied colours, times\n"
			 "# volume_brightness the volume's radiance. Each group of explosions.yaml draws it at its own scale.\n",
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
	return ok ? 1 : fb_error("the flipbook's atlas can't be written", base);
}

static int fb_parse_vec3(const char* s, double v[3]) {
	return sscanf(s, "%lf,%lf,%lf", &v[0], &v[1], &v[2]) == 3;
}

int VolumeFlipbook_Main(int argc, char** argv) {
	char        scene_capture[1024], work[1024] = "";
	double      sun[3] = { -0.45, 0.55, -0.70 }, ambient = 0.0, peak = 0.0;
	const char* pos[2 + FB_MAX_GROUPS];
	int         npos = 0, keep = 0, pixels = 512;
	/* scene_capture beside this program */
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
			if (!fb_parse_vec3(argv[++i], sun))
				return fb_exit(2, "--sun is X,Y,Z", NULL);
		} else if (!strcmp(argv[i], "--ambient") && i + 1 < argc)
			ambient = atof(argv[++i]);
		else if (!strcmp(argv[i], "--peak") && i + 1 < argc)
			peak = atof(argv[++i]);
		else if (!strcmp(argv[i], "--work") && i + 1 < argc) {
			snprintf(work, sizeof work, "%s", argv[++i]);
			keep = 1;
		} else if (argv[i][0] == '-' && argv[i][1] == '-') {
			return fb_exit(2, "unknown option", argv[i]);
		} else if (npos < 2 + FB_MAX_GROUPS)
			pos[npos++] = argv[i];
		else
			return fb_exit(2, "too many groups", NULL);
	}
	if (npos < 2)
		return fb_exit(2, "give FOLDER NAME [GROUP:SCALE]...", NULL);
	if (pixels < 4 || pixels > 2048)
		return fb_exit(2, "--pixels is 4 to 2048", NULL);
	FbGroup groups[FB_MAX_GROUPS];
	int     count = 0;
	for (int i = 2; i < npos; ++i) {
		FbGroup* g = &groups[count++];
		char     end;
		if (sscanf(pos[i], "%d:%lf%c", &g->group, &g->scale, &end) != 2 ||
			!((g->group >= 2000 && g->group <= 2006) || g->group == 3000) || !(g->scale > 0 && g->scale <= 1000))
			return fb_exit(2, "a group is GROUP:SCALE, the group 2000 to 2006 or 3000, its scale above 0, at most 1000", pos[i]);
		for (int k = 0; k + 1 < count; ++k)
			if (groups[k].group == g->group)
				return fb_exit(2, "a group is given twice", pos[i]);
	}
	const char* folder = pos[0];
	const char* name   = pos[1];
	char        program[1024];
	if (!fb_absolute(scene_capture, program, sizeof program))
		return fb_exit(1, "scene_capture can't be found; give --scene-capture PATH", scene_capture);
	snprintf(scene_capture, sizeof scene_capture, "%s", program);
	FbPack pack;
	if (!fb_read_pack(folder, name, &pack))
		return 1;
	if (pack.reach > 0.5 * pack.extent * 1.001)
		fprintf(stderr, "flipbook: the smoke reaches %.0f%% past the sprite's edge from the volume's centre; it's cut there\n",
				100.0 * (pack.reach / (0.5 * pack.extent) - 1.0));
	const int game_frames = (int)ceil(pack.frames * pack.frame_seconds / FB_GAME_FRAME_SECONDS - 1e-6);
	if (game_frames < 1 || game_frames > 255)
		return fb_exit(1, "the volume lasts too long for the game's frame counter (255 frames of 64 ms)", NULL);
	if (!work[0] ? !fb_temp_folder(work, sizeof work) : !BakeSprites_MakeDirs(work))
		return fb_exit(1, "can't make the work folder", work);
	char   black[1100], white[1100];
	float* frames = NULL;
	int    ok     = fb_capture(scene_capture, work, folder, name, &pack, game_frames, pixels, sun, ambient, 0, black, sizeof black) &&
			 fb_capture(scene_capture, work, folder, name, &pack, game_frames, pixels, sun, ambient, 1, white, sizeof white) &&
			 (frames = fb_frames(black, white, game_frames, pixels)) != NULL;
	if (ok && !(peak > 0))
		peak = fb_peak(frames, game_frames, pixels);
	if (ok && !(peak > 0))
		ok = fb_error("the volume shows nothing", NULL);
	ok = ok && fb_write_flipbook(folder, name, frames, game_frames, pixels, peak);
	if (ok)
		printf("%s_flipbook: %d frames of %d px, volume_brightness %.4g\n", name, game_frames, pixels, peak);
	int    group_ids[8];
	double group_scales[8];
	for (int g = 0; g < count && g < 8; ++g)
		group_ids[g] = groups[g].group, group_scales[g] = groups[g].scale;
	ok = ok && (count == 0 || VolumeExplosions_WriteGroups(folder, "volume", name, group_ids, group_scales, count));
	for (int g = 0; ok && g < count; ++g)
		printf("group %d: %s, scale %g\n", groups[g].group, name, groups[g].scale);
	free(frames);
	if (!keep)
		fb_remove_folder(work);
	else
		printf("work files kept in %s\n", work);
	return ok ? 0 : 1;
}
