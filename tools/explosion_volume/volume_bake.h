/*
 * The commands of volume_bake, which volume_bake.c reads the command line for:
 *   sixway (sixway_bake.c) and look (sixway_look.c): six-way flipbooks;
 *   grids (volume_grids.c), pack (volume_pack.c) and flipbook (volume_flipbook.c): explosion volumes.
 */
#ifndef VOLUME_BAKE_H
#define VOLUME_BAKE_H

/* volume_bake sixway: argv[1] is "sixway". Returns the program's exit code. */
int sixway_bake_main(int argc, char** argv);

/* volume_bake flipbook: argv[1] is "flipbook". Returns the program's exit code. */
int volume_flipbook_main(int argc, char** argv);

/* The 208^3 grids of the given frames, from SRC's 416^3 ones into OUT. Returns 1, or 0 with a message on stderr. */
int volume_grids(const char* src, const char* out, const int* frames, int count);

/* The thinnest smoke a pack keeps by default, as an optical depth per metre (--cutoff). */
#define PACK_DEFAULT_CUTOFF 0.0045

typedef struct PackJob {
	const char *grids_dir, *tables_dir, *out_dir, *name;
	const int*  frames;
	int         count;
	const char* look;   /* the colour treatment's JSON file, or NULL */
	double      playback_fps, cutoff;
} PackJob;

/* OUT_DIR/NAME.volume and NAME.yaml. Returns 1, or 0 with a message on stderr. */
int volume_pack(const PackJob* job);

#endif
