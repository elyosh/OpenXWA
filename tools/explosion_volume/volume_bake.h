/*
 * volume_bake's commands. volume_bake.c parses the command line and calls them:
 *   sixway (sixway_bake.c) and look (sixway_look.c): six-way flipbooks;
 *   grids (volume_grids.c), pack (volume_pack.c) and flipbook (volume_flipbook.c): explosion volumes.
 */
#ifndef VOLUME_BAKE_H
#define VOLUME_BAKE_H

/* Runs volume_bake sixway (argv[1] is "sixway"). Returns the exit code. */
int sixway_bake_main(int argc, char** argv);

/* Runs volume_bake flipbook (argv[1] is "flipbook"). Returns the exit code. */
int volume_flipbook_main(int argc, char** argv);

/* Downsamples the frames' 416^3 grids in SRC to 208^3 grids in OUT. Returns 1, or 0 after printing an error. */
int volume_grids(const char* src, const char* out, const int* frames, int count);

/* Default --cutoff: smoke thinner than this optical depth per metre is dropped from packs. */
#define PACK_DEFAULT_CUTOFF 0.0045

typedef struct PackJob {
	const char *grids_dir, *tables_dir, *out_dir, *name;
	const int*  frames;
	int         count;
	const char* look;   /* colour treatment JSON file, or NULL */
	double      playback_fps, cutoff;
} PackJob;

/* Writes OUT_DIR/NAME.volume and NAME.yaml. Returns 1, or 0 after printing an error. */
int volume_pack(const PackJob* job);

#endif
