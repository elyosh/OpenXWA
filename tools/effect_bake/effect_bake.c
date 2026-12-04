/* effect_bake: bakes effect assets for the game: six-way flipbooks from EmberGen exports, sprite flipbooks from PNG
   files or EmberGen exports, volumes, and the volumes' sprite flipbooks. Commands are listed in effect_bake.h. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>

#include "bc7_codec.h"
#include "sixway_look.h"
#include "tool_text.h"
#include "tool_threads.h"
#include "effect_bake.h"

/* Most frames the grids and pack commands accept. */
#define MAX_FRAMES 4096

static const char* const USAGE =
	"Usage: effect_bake sixway [--pixels N] [--max-error E] [--playback-fps N] [--width M] [--threads N]\n"
	"                        [--frames FIRST-LAST] EXPORT_DIR OUT_DIR NAME\n"
	"       effect_bake sprite [--fps N] [--pixels W] [--max-error E] [--frames FIRST-LAST] [--threads N]\n"
	"                        SOURCE OUT_DIR NAME\n"
	"       effect_bake grids [--threads N] SRC_DIR OUT_DIR FRAMES\n"
	"       effect_bake pack [--threads N] [--cutoff C] [--playback-fps N] --export EXPORT_DIR GRIDS_DIR\n"
	"                        TABLES_DIR OUT_DIR NAME FRAMES\n"
	"       effect_bake volume-flipbook [--pixels N] [--scene-capture PATH] [--sun X,Y,Z] [--ambient A]\n"
	"                        [--peak P] [--work DIR] FOLDER NAME\n"
	"  sixway:          bakes a six-way flipbook (OUT_DIR/NAME_sixway.yaml and its textures) from an\n"
	"                   EmberGen export made with the recipe in modding/effects.md. The look is fitted\n"
	"                   from cam_front's Render All and SDR layers.\n"
	"  sprite:          bakes a sprite flipbook (OUT_DIR/NAME_sprite.yaml and its textures) from a\n"
	"                   folder of PNG files of the same size, played in name order at --fps N, or\n"
	"                   from cam_front of an EmberGen export made with the six-way recipe. --pixels W\n"
	"                   sets the width: PNGs keep theirs, EmberGen's pictures become 512. --frames\n"
	"                   picks the PNG files at these positions, from 0, or these EmberGen frames.\n"
	"  grids:           downsamples 416^3 .npy grids to 208^3 by least squares, for volume_fit and pack.\n"
	"  pack:            writes OUT_DIR/NAME.volume and NAME.yaml from the 208^3 grids and volume_fit's\n"
	"                   tables (TABLES_DIR, with axes.json). The look is fitted from EXPORT_DIR's\n"
	"                   cam_front pictures, as in the six-way recipe. The playback rate is --playback-fps\n"
	"                   N, or else \"playback_fps\" in EXPORT_DIR/export.json. --cutoff C drops smoke\n"
	"                   thinner than C, an optical depth per metre (the fit's k times the density): 0.0045\n"
	"                   by default, 0 keeps everything.\n"
	"  volume-flipbook: bakes the sprite flipbook FOLDER/NAME_flipbook.yaml of the volume FOLDER/NAME\n"
	"                   (FOLDER is the mod's flight/effects/volumes) from N-pixel pictures (512). An\n"
	"                   effect's volume layer draws it where the volume itself isn't drawn.\n"
	"  --max-error E:   sixway and sprite keep only the frames needed to rebuild the others within E:\n"
	"                   0.03 by default, 0 keeps every frame.\n"
	"  FRAMES:          0-99:1 (first-last:step) or 0,2,4.\n";

/* Options of the grids and pack commands. */
typedef struct VolumeOptions {
	int         threads;
	const char* export_dir;
	double      playback_fps, cutoff;
	const char* positional[8];
	int         count;
} VolumeOptions;

static int parse_volume_options(int argc, char** argv, VolumeOptions* options) {
	*options = (VolumeOptions) { SDL_GetNumLogicalCPUCores(), NULL, NAN, PACK_DEFAULT_CUTOFF };
	for (int i = 2; i < argc; ++i) {
		if (!strcmp(argv[i], "--threads") && i + 1 < argc)
			options->threads = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--export") && i + 1 < argc)
			options->export_dir = argv[++i];
		else if (!strcmp(argv[i], "--playback-fps") && i + 1 < argc)
			options->playback_fps = atof(argv[++i]);
		else if (!strcmp(argv[i], "--cutoff") && i + 1 < argc)
			options->cutoff = atof(argv[++i]);
		else if (argv[i][0] == '-' && argv[i][1] == '-') {
			fprintf(stderr, "unknown option %s\n%s", argv[i], USAGE);
			return 0;
		} else if (options->count < 8)
			options->positional[options->count++] = argv[i];
	}
	return 1;
}

static int grids_main(const VolumeOptions* options) {
	static int frames[MAX_FRAMES];
	const int  count = parse_frames(options->positional[2], frames, MAX_FRAMES);
	if (count <= 0) {
		fprintf(stderr, "no frames in \"%s\"\n", options->positional[2]);
		return 2;
	}
	const double start = now_s();
	if (!volume_grids(options->positional[0], options->positional[1], frames, count))
		return 1;
	printf("GRIDS done, %d frames (%.0f s)\n", count, now_s() - start);
	return 0;
}

/* Gets the playback rate from --playback-fps, or else from export.json's playback_fps. Returns 0, or an exit code
 * after printing an error. */
static int playback_rate(const VolumeOptions* options, double* playback_fps) {
	*playback_fps = options->playback_fps;
	if (isnan(*playback_fps)) {
		char path[1024];
		snprintf(path, sizeof path, "%s/export.json", options->export_dir);
		char* json = read_file(path, NULL);
		if (!json) {
			fprintf(stderr, "%s: can't be read\n", path);
			return 1;
		}
		*playback_fps = json_number_at(json, "playback_fps", 0);
		free(json);
		if (isnan(*playback_fps)) {
			fprintf(stderr, "%s: no \"playback_fps\" (playback rate in frames per second)\n", path);
			return 1;
		}
	}
	if (!(*playback_fps > 0)) {
		fprintf(stderr, "pack: the playback rate must be positive\n");
		return 2;
	}
	return 0;
}

static int pack_main(const VolumeOptions* options) {
	static int frames[MAX_FRAMES];
	const int  count = parse_frames(options->positional[4], frames, MAX_FRAMES);
	if (count <= 0 || count > 65535) {
		fprintf(stderr, "no frames in \"%s\"\n", options->positional[4]);
		return 2;
	}
	if (!options->export_dir) {
		fprintf(stderr, "pack: give --export EXPORT_DIR, an export with cam_front's pictures to fit the look from\n");
		return 2;
	}
	SixwayLook look;
	PackJob    job = { options->positional[0], options->positional[1], options->positional[2], options->positional[3], frames, count,
					   &look, 0, options->cutoff };
	const int  bad = playback_rate(options, &job.playback_fps);
	if (bad)
		return bad;
	const double start = now_s();
	char         err[1024];
	if (!sixway_look_from_export(options->export_dir, &look, err, sizeof err)) {
		fprintf(stderr, "%s\nTo fit the look, export cam_front's Render All in HDR and SDR, as for a six-way flipbook\n", err);
		return 1;
	}
	printf("LOOK fitted on %d frames from layer \"%s\": exposure %.4f, mean error against EmberGen's display %.4f "
		   "with the look and %.4f without\n",
		   look.frames, look.sdr_layer, look.exposure, look.gap_look, look.gap_agx);
	if (!volume_pack(&job))
		return 1;
	printf("PACK done, %d frames (%.0f s)\n", count, now_s() - start);
	return 0;
}

int main(int argc, char** argv) {
	if (argc < 2 || !strcmp(argv[1], "--help") || !strcmp(argv[1], "-h")) {
		fputs(USAGE, argc < 2 ? stderr : stdout);
		return argc < 2 ? 2 : 0;
	}
	if (!strcmp(argv[1], "sixway"))
		return sixway_bake_main(argc, argv);
	if (!strcmp(argv[1], "sprite"))
		return sprite_bake_main(argc, argv);
	if (!strcmp(argv[1], "volume-flipbook"))
		return volume_flipbook_main(argc, argv);
	VolumeOptions options;
	if (!parse_volume_options(argc, argv, &options))
		return 2;
	g_threads = options.threads < 1 ? 1 : options.threads > MAX_THREADS ? MAX_THREADS : options.threads;
	bc7_codec_init();
	bc7_codec_set_max_threads((unsigned)g_threads);
	if (!strcmp(argv[1], "grids") && options.count == 3)
		return grids_main(&options);
	if (!strcmp(argv[1], "pack") && options.count == 5)
		return pack_main(&options);
	fputs(USAGE, stderr);
	return 2;
}
