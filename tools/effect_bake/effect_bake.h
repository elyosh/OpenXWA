/*
 * effect_bake's commands. effect_bake.c parses the command line and calls them:
 *   sixway (sixway_bake.c): six-way flipbooks;
 *   sprite (sprite_bake.c): sprite flipbooks, from PNG files or an EmberGen export;
 *   grids (volume_grids.c), pack (volume_pack.c) and volume-flipbook (volume_flipbook.c): volumes.
 */
#ifndef EFFECT_BAKE_H
#define EFFECT_BAKE_H

#include "sixway_look.h"

/* Runs effect_bake sixway (argv[1] is "sixway"). Returns the exit code. */
int sixway_bake_main(int argc, char** argv);

/* Runs effect_bake sprite (argv[1] is "sprite"). Returns the exit code. */
int sprite_bake_main(int argc, char** argv);

/* Runs effect_bake volume-flipbook (argv[1] is "volume-flipbook"). Returns the exit code. */
int volume_flipbook_main(int argc, char** argv);

/* Downsamples the frames' 416^3 grids in SRC to 208^3 grids in OUT. Returns 1, or 0 after printing an error. */
int volume_grids(const char* src, const char* out, const int* frames, int count);

/* Default --cutoff: smoke thinner than this optical depth per metre is dropped from packs. */
#define PACK_DEFAULT_CUTOFF 0.0045

typedef struct PackJob {
	const char *grids_dir, *tables_dir, *out_dir, *name;
	const int*        frames;
	int               count;
	const SixwayLook* look; /* the look fitted from the export */
	double            playback_fps, cutoff;
} PackJob;

/* Writes OUT_DIR/NAME.volume and NAME.yaml. Returns 1, or 0 after printing an error. */
int volume_pack(const PackJob* job);

#endif
