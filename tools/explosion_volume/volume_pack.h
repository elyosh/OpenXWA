/*
 * An explosion volume's pack, NAME.volume (docs/explosion_volume_plan.md, "The pack"), as volume_bake writes it: a
 * PackHeader, chunk_count PackChunk, then the chunks, each zstd-compressed on its own (little endian).
 *
 * The frame's chunk (level 255): FrameInfo, then the glow, glow_size^3 texels times FrameInfo.glow_scale, in BC7 (8 bits
 * per colour; version 1 packs held RGBA8): the slices along numpy x, one after the other, each glow_size / 4 rows of
 * blocks along y of glow_size / 4 blocks along z (a 4 x 4 block: 4 rows along y of 4 texels along z). Its alpha is 255
 * and unused; it could hold a baked ambient occlusion (docs/explosion_volume_plan.md, 6.2).
 *
 * A level's chunk (level 0 .. levels - 1, grid >> level voxels per axis, nb = ceil(that / brick) bricks per axis):
 *   uint32 brick_count, flame_count, nb, 0;
 *   brick_count records of 8 bytes: the brick's x, y, z (numpy axes), the densest 8-bit density of its slot, 1 if it
 *     has flames, 3 zero bytes; in Morton order;
 *   their blocks, PACK_BLOCKS_PER_SLOT per brick: BC4 density at level 0, BC5 (density's BC4 block, then the
 *     temperature's) at the others;
 *   the flame bricks' BC4 blocks, PACK_BLOCKS_PER_SLOT each, in the same order;
 *   nb^3 bytes: per brick (numpy order), 0 if occupied, else the Chebyshev distance in bricks to the nearest occupied
 *     one (255 past 254).
 * A slot is the brick's slot^3 texels, its voxels with a one-voxel border clamped to the level; its blocks are 4 x 4
 * texels, per slice (along x) 3 x 3 blocks in rows along y, z fastest within a block.
 *
 * Stored values: density over FrameInfo.density_max, the temperature on the tables' log scale (NAME.yaml's axes),
 * flames over the flames axis's top, all 8-bit.
 */
#ifndef VOLUME_PACK_H
#define VOLUME_PACK_H

#include <stdint.h>

#define PACK_VERSION 2         /* 2: the glow in BC7 */
#define PACK_BLOCKS_PER_SLOT 108 /* 12 slices of 3 x 3 blocks of 4 x 4 texels */
#define PACK_FIRE 259            /* volume_fit's fire_x entries per colour */
#define PACK_ALBEDO 128
#define PACK_MIX 24

typedef struct PackHeader {
	char     magic[8]; /* "XWAVOL1" */
	uint32_t version;  /* PACK_VERSION */
	uint32_t frames, levels, grid, brick, slot, glow_size, chunk_count;
	float    voxel, origin[3];
} PackHeader;

typedef struct PackChunk {
	uint64_t offset;       /* from the file's start */
	uint32_t packed, size; /* zstd-compressed and unpacked bytes */
	uint16_t frame;        /* its index in the pack (0 .. frames - 1) */
	uint8_t  level;        /* 0 .. levels - 1, or 255 for the frame's own chunk */
	uint8_t  pad;
} PackChunk;

typedef struct FrameInfo {
	float   k;           /* extinction per unit of density and metre */
	float   density_max; /* the stored densities are over this (the frame's densest voxel) */
	float   glow_scale;
	float   pad;
	int32_t box_lo[3], box_hi[3];   /* the voxels with smoke, numpy axes, inclusive; box_hi < box_lo when empty */
	float   fire[PACK_FIRE * 3];    /* volume_fit's fire_x: per colour, the fire per metre and per extinction tables, the glow's weights */
	float   albedo[PACK_ALBEDO];
	float   light_mix[PACK_MIX];
	float   light_tints[3], light_alphas[3];
} FrameInfo;

#endif
