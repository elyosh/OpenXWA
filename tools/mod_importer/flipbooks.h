#ifndef XWA_MOD_IMPORT_FLIPBOOKS_H
#define XWA_MOD_IMPORT_FLIPBOOKS_H

/* The sprite flipbooks that the importer bakes from the image groups that
 * OpenXWA's stock effects animate, with aeron's sprite flipbook writer
 * (sprite_flipbook.h). The effects blend a flipbook's pictures along their
 * motion, while an image group's pictures jump from one to the next. */

#include <stdint.h>

/* The rate of every flipbook that the importer bakes: a picture every
 * 64 ms, the original game's animation step. */
#define IMPORT_FLIPBOOK_FPS 15.625
/* The most flipbooks of a group: its own, and one per alternative set. */
#define IMPORT_FLIPBOOK_MAX 6

/* A group that the flight art baked into sprite flipbooks. */
typedef struct ImportFlipbookGroup {
	int group;
	int images; /* its images: its own flipbook lasts images × 64 ms */
	int count;  /* its flipbooks: its own, then its sets' */
	/* their names in the effects, such as group_2000 and group_2000_alt1 */
	char names[IMPORT_FLIPBOOK_MAX][32];
} ImportFlipbookGroup;

/* Lists the image groups that a sprite layer or a particle look of the stock
 * effects file `path` plays over time: a layer with frames_per_s above 0 or
 * with duration_ms, and a look whose play isn't {frames_per_s: 0}. Sets
 * *groups to a malloc'd list in increasing order. Returns 0 after logging
 * an error. */
int ImportFlipbooks_AnimatedGroups(const char* path, int** groups, int* count);

/* Writes the mod's effects file `path`: the emitters and effects of the
 * stock effects file `stock_path` that play one of the `count` groups over
 * time, changed to play its flipbooks at the same speed. They keep their
 * names, so they replace the stock ones. A layer of a group with
 * alternative sets becomes a layer of variants, one per flipbook with the
 * same weight. Returns 0 after logging an error. */
int ImportFlipbooks_WriteEffects(const char* stock_path, const char* path, const ImportFlipbookGroup* groups,
								 int count);

/* Returns whether only the effects show image group `group`: at least one
 * stock object type uses it, and XwaEffectTypes_OnlyEffectsShow is true for
 * every type that uses it. The game's flight view then never loads the
 * group. */
int ImportFlipbooks_OnlyEffectsShow(int group);

/* A picture of a flipbook: `width` × `height` pixels of 8-bit sRGB with
 * straight alpha, shown at `to_width` × `to_height`. */
typedef struct ImportFlipbookPicture {
	const uint8_t* rgba;
	int width, height;
	int to_width, to_height;
} ImportFlipbookPicture;

/* Bakes <dir>/<name>.yaml and its pages from `count` pictures, a picture
 * every 64 ms, keeping the pictures that the default --max-error of
 * effect_bake keeps. The flipbook is as wide as the widest picture and as
 * tall as the tallest, at their `to` sizes, and each picture is centred on
 * it, resized when its `to` size differs from its own. `comment` is the YAML
 * file's first line. Runs on `threads` threads. Writes one detail line to
 * the log, or the errors. Returns 0 after an error. */
int ImportFlipbooks_Bake(const char* dir, const char* name, const char* comment,
						 const ImportFlipbookPicture* pictures, int count, int threads);

#endif
