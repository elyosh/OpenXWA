/*
 * volume_stream_bench: the cost of streaming an explosion volume's pack, as the game would.
 *
 * A game drawing at 60 Hz, paced in real time, shows close explosions playing the pack at its rate (frame_seconds in
 * NAME.yaml beside NAME.volume, or --playback-fps).
 * As soon as an explosion shows frame f, worker threads unpack frame f + 1's chunks (the frame's own, levels 0 and 1:
 * what a close explosion draws and its light pass reads); every display frame, the render thread uploads whatever has
 * been unpacked into the atlases (the stored atlases' BC4 density, BC5 density and temperature, BC4 flames, and the
 * glow, in BC7), in one batch, brick by brick (each brick's blocks are already a 12^3 region of the atlas) or as whole slabs
 * of the atlas (the bricks rearranged on the CPU first). A frame not uploaded when it's due is counted as late.
 *
 * Measured: the workers' CPU time, the render thread's CPU time per display frame (building and recording the
 * uploads), the GPU's time for the copies (submitted with a fence and waited on, outside the CPU time), the data rate,
 * the late frames.
 *
 * volume_stream_bench PACK [--explosions N] [--in-step] [--slabs | --slabs-render] [--workers W] [--seconds S]
 *                     [--playback-fps N]
 *   --explosions N: N close explosions (1); --in-step: all start on the same frame (else spread over the explosion's
 *   life); --slabs: upload whole layers of the atlas instead of bricks, the bricks put in the layers' layout by the
 *   workers; --slabs-render: the same, done on the render thread; --workers W: unpacking threads (1); --seconds S: 4;
 *   --playback-fps N: play the frames at N per second instead of the pack's rate; --pad-layers: with --slabs, upload
 *   each level's last layer whole, empty rows included; --staging: as --slabs, but the workers lay the blocks out
 *   straight into staging buffers the render thread mapped, which it then copies from (Aeron_MapStagingBuffer), with
 *   rows and offsets aligned as D3D12 wants.
 * A version 3 pack is already in that layout (aeron/scene/volume_pack.h): with --staging, the workers unpack each
 * chunk straight into its staging buffer and only add the slots' layer to the indexes. With an older pack, they unpack
 * it, lay the blocks out into the staging buffer and build the indexes from the bricks' records, as the game would.
 * In both cases the render thread copies the same things: the blocks, the flames, both indexes and the glow. A
 * version 3 pack only runs with --staging.
 * Run it under `taskpolicy -c background` on a Mac for its efficiency cores, as a stand-in for a slower CPU.
 */
#include "aeron/main.h" /* SDL_main on platforms that need it */
#include "aeron/aeron.h"
#include "volume_common.h"
#include "volume_pack.h"

#include <SDL3/SDL.h>
#include <zstd.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_EXPLOSIONS 16
/* atlas: slots per side, as a version 3 pack lays its bricks out (768 texels), so a row of blocks is 1536 bytes in
 * BC4 and 3072 in BC5, multiples of 256 as D3D12 wants for copies (see Aeron_UploadTextureFromStagingCmd), and a
 * slice of any number of rows of slots a multiple of 512. A level's bricks always fit in one layer. */
#define AS PACK_ATLAS_SLOTS
#define AD 16 /* slot layers (192 texels deep) */
/* The glow, in BC7: per slice, GLOW_ROW texels per row in the staging buffer (16 blocks, 256 bytes) and GLOW_TALL rows
 * (14 rows of blocks), so a slice is 3584 bytes, a multiple of 512, as D3D12 wants for copies of several slices. The
 * glow's tiles in its texture are GLOW_TALL texels tall too, since D3D12 also wants the rows per slice to be the copy's
 * height: the last 4 rows are empty. */
#define GLOW_ROW PACK_GLOW_ROW
#define GLOW_TALL PACK_GLOW_TALL
#define GLOW_SLICE (GLOW_ROW / 4 * 16 * (GLOW_TALL / 4))
/* A version 1 pack, for comparison: its glow in RGBA8, GLOW_ROW texels of 4 bytes per row, the tiles 52 tall. */
static int g_glow_rgba8;
#define SLOT_TEXELS 12
#define BLOCKS PACK_BLOCKS_PER_SLOT

static uint8_t*          g_data;
static const PackHeader* g_head;
static const PackChunk*  g_chunks;
static int               g_v3; /* a version 3 pack */
static int               g_index16; /* a version 5 pack: the index in RGBA16 */
/* the levels' bricks per axis, their first texel in a region of the index, and its width */
static int g_level_nb[8], g_level_offset[8], g_index_w;

static const PackChunk* find_chunk(int frame, int level) {
	for (uint32_t c = 0; c < g_head->chunk_count; ++c)
		if (g_chunks[c].frame == frame && g_chunks[c].level == level)
			return &g_chunks[c];
	return NULL;
}

/* ---- the workers: a queue of chunks to unpack ---- */

typedef struct Job {
	int      explosion, frame, level; /* level 255: the frame's own chunk */
	uint8_t* out;
	size_t   size;
	double   ms;
	uint8_t* layers[2]; /* --slabs: the density and flame blocks in the atlas's layer layout, made by the worker */
	int      layer_count[2];
	int      last_rows[2]; /* the last layer's rows of slots (the others have AS) */
	/* --staging: the buffer the worker lays the blocks out in (or unpacks a version 3 chunk into), mapped by the
	 * render thread; where the flame blocks and the indexes start in it, and the indexes' rows per slice */
	AeronStagingBuffer* stage;
	uint8_t*            mapped;
	uint32_t            flames_at, index_at, flame_index_at, index_rows;
	/* --staging: the atlas layers the render thread gave the level's density and flames when it asked for it, and
	 * the level's rows of slots of each */
	int layer[2], rows[2];
	uint32_t density_at;
} Job;

#define MAX_JOBS 1024
static Job           g_jobs[MAX_JOBS];
static int           g_job_head, g_job_tail, g_done_head; /* queue [head, tail); done: [done_head, ...) finished in order of pickup */
static int           g_done[MAX_JOBS], g_done_count;
static SDL_Mutex*    g_lock;
static SDL_Condition* g_wake;
static int           g_quit;
static double        g_worker_ms;

/* 0: bricks, 1: slabs made on the workers, 2: slabs made on the render thread, 3: slabs made on the workers straight
 * into staging buffers */
static int g_slabs;
static int g_pad_layers; /* --pad-layers: the last layer uploaded whole, not only its rows with bricks */

/* one row of slots of a layer, all its slices, in bytes */
static size_t row_bytes_of(int bytes) {
	return (size_t)(AS * 3) * 3 * SLOT_TEXELS * bytes;
}

/* The layers' size for n bricks: count layers, the last with last_rows rows of slots. Each layer is AS rows, but the
 * last only its rows with bricks (all AS with --pad-layers), so the upload has no empty rows. */
static size_t layers_size(uint32_t n, int bytes, int* count, int* last_rows) {
	const int per_layer = AS * AS;
	*count              = (int)((n + per_layer - 1) / per_layer);
	const uint32_t in_last = n - (uint32_t)(*count > 0 ? *count - 1 : 0) * per_layer;
	if (!n) {
		*last_rows = 0;
		return 0;
	}
	*last_rows = g_pad_layers ? AS : (int)((in_last + AS - 1) / AS);
	return ((size_t)(*count > 0 ? *count - 1 : 0) * AS + *last_rows) * row_bytes_of(bytes);
}

/* n bricks' blocks (bytes per block) laid out into mem (layers_size bytes, zeroed): brick b of a layer is slot
 * (b % AS, b / AS) */
static void layers_into(uint8_t* mem, const uint8_t* src, uint32_t n, int bytes, int count, int last_rows) {
	const int    per_layer = AS * AS, bpr = AS * 3; /* blocks per row of the layer */
	const size_t row_bytes = row_bytes_of(bytes);
	for (uint32_t i = 0; i < n; ++i) {
		const int      L = (int)(i / per_layer), sx = (int)(i % per_layer) % AS, sy = (int)(i % per_layer) / AS;
		const int      rows = L == count - 1 ? last_rows : AS, bh = rows * 3; /* block rows per slice */
		uint8_t*       l    = mem + (size_t)L * AS * row_bytes;
		const uint8_t* b    = src + (size_t)i * BLOCKS * bytes;
		for (int w = 0; w < SLOT_TEXELS; ++w)
			for (int r = 0; r < 3; ++r)
				memcpy(l + (((size_t)w * bh + sy * 3 + r) * bpr + sx * 3) * bytes, b + ((size_t)(w * 3 + r) * 3) * bytes, (size_t)3 * bytes);
	}
}

/* --staging: free staging buffers, all g_stage_size bytes */
static AeronStagingBuffer* g_stage_free[MAX_JOBS];
static int                 g_stage_free_count;
static uint32_t            g_stage_size;

/* --staging, a pack before version 3: the level's index and flame index built from the bricks' records and the empty
 * bricks' distances, with the slots' layer, as the game would. They're built in ordinary memory, laid out as a version
 * 3 pack stores them, then written into the staging buffer from `end` on, once and in order. */
static void job_index_v2(Job* job, const uint32_t head[4], uint32_t end) {
	const uint32_t n = head[0], nf = head[1], nb = head[2];
	const int      bytes = job->level == 0 ? 8 : 16;
	const uint8_t* rec   = job->out + 16;
	const uint8_t* dist  = rec + (size_t)n * 8 + (size_t)n * BLOCKS * bytes + (size_t)nf * BLOCKS * 8;
	job->index_rows      = (nb + 1) & ~1u;
	const uint32_t ib = pack_flame_index_bytes(nb, job->index_rows), fia = pack_align(ib); /* both RGBA8 */
	job->index_at       = pack_align(end);
	job->flame_index_at = job->index_at + fia;
	if (job->flame_index_at + ib > g_stage_size) {
		fprintf(stderr, "staging buffer too small for frame %d level %d's indexes\n", job->frame, job->level);
		abort();
	}
	uint8_t* local = calloc(fia + ib, 1);
	uint8_t *index = local, *fidx = local + fia;
	for (uint32_t x = 0; x < nb; ++x)
		for (uint32_t y = 0; y < nb; ++y)
			for (uint32_t z = 0; z < nb; ++z)
				index[(((size_t)x * job->index_rows + y) * PACK_INDEX_ROW + z) * 4 + 3] = dist[((size_t)x * nb + y) * nb + z];
	uint32_t fi = 0;
	for (uint32_t i = 0; i < n; ++i) {
		const uint8_t* r  = rec + (size_t)i * 8;
		const size_t   at = (((size_t)r[0] * job->index_rows + r[1]) * PACK_INDEX_ROW + r[2]) * 4;
		index[at] = (uint8_t)(i % AS), index[at + 1] = (uint8_t)(i / AS), index[at + 2] = (uint8_t)job->layer[0], index[at + 3] = 0;
		if (r[4])
			fidx[at] = (uint8_t)(fi % AS), fidx[at + 1] = (uint8_t)(fi / AS), fidx[at + 2] = (uint8_t)job->layer[1], ++fi;
		else
			fidx[at] = fidx[at + 1] = fidx[at + 2] = 255;
		fidx[at + 3] = r[3];
	}
	memcpy(job->mapped + job->index_at, local, fia + ib);
	free(local);
}

/* --staging, a version 3 pack: the chunk unpacked into ordinary memory, a level's indexes given the slots' layer (the
 * level starts at row 0 of it here), then the whole chunk written into the staging buffer once, in order. Unpacking
 * straight into the staging buffer made the worker about 7 times slower on an M4 Pro: zstd reads back what it has
 * written, and staging memory is slow to read. */
static void job_unpack_v3(Job* job, const PackChunk* c) {
	job->size = 0;
	if (c->size > g_stage_size)
		return;
	uint8_t*     local = malloc(c->size ? c->size : 1);
	const size_t z     = ZSTD_decompress(local, c->size, g_data + c->offset, c->packed);
	if (ZSTD_isError(z) || z != c->size || (job->level < PACK_LEVEL_TABLES && c->size < sizeof(PackLevelHead))) {
		free(local);
		return;
	}
	if (job->level < PACK_LEVEL_TABLES) {
		const PackLevelHead* h  = (const PackLevelHead*)local;
		const uint32_t       nb = h->nb, ir = h->index_rows;
		uint8_t *            index = local + h->index_at, *fidx = local + h->flame_index_at;
		for (uint32_t x = 0; x < nb; ++x)
			for (uint32_t y = 0; y < nb; ++y)
				for (uint32_t zz = 0; zz < nb; ++zz) {
					const size_t e = ((size_t)x * ir + y) * PACK_INDEX_ROW + zz;
					/* version 5: the index's texels are 8 bytes, an occupied brick's alpha 0x8000 and more, its layer in
					 * b's low byte; before, 4 bytes, alpha 0 */
					const int occupied = g_index16 ? (index[e * 8 + 7] & 0x80) != 0 : index[e * 4 + 3] == 0;
					if (occupied) {
						index[g_index16 ? e * 8 + 4 : e * 4 + 2] = (uint8_t)job->layer[0];
						if (fidx[e * 4] != 255)
							fidx[e * 4 + 2] = (uint8_t)job->layer[1];
					}
				}
		job->rows[0] = (int)h->rows, job->rows[1] = (int)h->flame_rows, job->index_rows = ir;
		job->density_at = h->density_at, job->flames_at = h->flames_at, job->index_at = h->index_at, job->flame_index_at = h->flame_index_at;
	}
	memcpy(job->mapped, local, c->size);
	job->size = c->size;
	free(local);
}

static void job_layers(Job* job) {
	uint32_t head[4];
	memcpy(head, job->out, sizeof head);
	const int      bytes  = job->level == 0 ? 8 : 16;
	const uint8_t* blk[2] = { job->out + sizeof head + (size_t)head[0] * 8, NULL };
	blk[1]                = blk[0] + (size_t)head[0] * BLOCKS * bytes;
	for (int part = 0; part < 2; ++part) {
		const int    b    = part ? 8 : bytes;
		const size_t size = layers_size(head[part], b, &job->layer_count[part], &job->last_rows[part]);
		uint8_t*     mem;
		if (g_slabs == 3) {
			/* straight into the staging buffer: the density at 0, the flames after it at a multiple of 512 */
			if (!part)
				job->flames_at = (uint32_t)((size + 511) & ~(size_t)511);
			if ((part ? job->flames_at : 0) + size > g_stage_size) {
				fprintf(stderr, "staging buffer too small: frame %d level %d part %d needs %zu at %u, has %u (bricks %u, flames %u)\n",
						job->frame, job->level, part, size, part ? job->flames_at : 0, g_stage_size, head[0], head[1]);
				abort();
			}
			mem = job->mapped + (part ? job->flames_at : 0);
			memset(mem, 0, size);
		} else
			mem = job->layers[part] = calloc(size ? size : 1, 1);
		if (mem)
			layers_into(mem, blk[part], head[part], b, job->layer_count[part], job->last_rows[part]);
		job->rows[part] = job->layer_count[part] ? job->last_rows[part] : 0;
		if (g_slabs == 3 && part)
			job_index_v2(job, head, job->flames_at + (uint32_t)size);
	}
}

/* --staging: the glow's BC7 blocks in the staging buffer, GLOW_ROW texels per row and GLOW_TALL rows per slice */
static void job_glow(Job* job, int glow) {
	const uint8_t* src  = job->out + sizeof(FrameInfo);
	const size_t   row  = (size_t)glow / 4 * 16; /* a row of blocks in the pack */
	if (g_glow_rgba8) {
		if (job->size < sizeof(FrameInfo) + (size_t)glow * glow * glow * 4)
			return;
		for (int r = 0; r < glow * glow; ++r) {
			memcpy(job->mapped + (size_t)r * GLOW_ROW * 4, src + (size_t)r * glow * 4, (size_t)glow * 4);
			memset(job->mapped + (size_t)r * GLOW_ROW * 4 + glow * 4, 0, (size_t)(GLOW_ROW - glow) * 4);
		}
		return;
	}
	memset(job->mapped, 0, (size_t)GLOW_SLICE * glow);
	if (job->size < sizeof(FrameInfo) + (size_t)glow * glow * glow)
		return;
	for (int x = 0; x < glow; ++x)
		for (int r = 0; r < glow / 4; ++r)
			memcpy(job->mapped + (size_t)x * GLOW_SLICE + (size_t)r * (GLOW_ROW / 4 * 16), src + ((size_t)x * (glow / 4) + r) * row, row);
}

static int SDLCALL worker_main(void* user) {
	(void)user;
	for (;;) {
		SDL_LockMutex(g_lock);
		while (g_job_head == g_job_tail && !g_quit)
			SDL_WaitCondition(g_wake, g_lock);
		if (g_quit) {
			SDL_UnlockMutex(g_lock);
			return 0;
		}
		const int j = g_job_head++ % MAX_JOBS;
		SDL_UnlockMutex(g_lock);
		Job*             job = &g_jobs[j];
		const double     t0  = now_s();
		const PackChunk* c   = find_chunk(job->frame, job->level);
		job->out             = c && !g_v3 ? malloc(c->size) : NULL;
		job->size            = 0;
		if (c && g_v3)
			job_unpack_v3(job, c);
		else if (c && job->out) {
			const size_t z = ZSTD_decompress(job->out, c->size, g_data + c->offset, c->packed);
			job->size      = ZSTD_isError(z) ? 0 : z;
		}
		job->layers[0] = job->layers[1] = NULL;
		if (!g_v3 && job->size && job->level != 255 && (g_slabs == 1 || g_slabs == 3))
			job_layers(job);
		if (!g_v3 && job->size && job->level == 255 && g_slabs == 3)
			job_glow(job, (int)g_head->glow_size);
		job->ms = (now_s() - t0) * 1000.0;
		SDL_LockMutex(g_lock);
		g_worker_ms += job->ms;
		g_done[g_done_count++ % MAX_JOBS] = j;
		SDL_UnlockMutex(g_lock);
	}
}


static void queue_job(int explosion, int frame, int level) {
	AeronStagingBuffer* stage  = NULL;
	uint8_t*            mapped = NULL;
	if (g_slabs == 3) {
		/* mapped here, on the render thread; the worker writes through the pointer */
		stage  = g_stage_free_count ? g_stage_free[--g_stage_free_count] : Aeron_CreateStagingBuffer(g_stage_size, "explosion frame");
		mapped = stage ? Aeron_MapStagingBuffer(stage) : NULL;
		if (!mapped) {
			fprintf(stderr, "staging buffer: %s\n", Aeron_RenderLastError());
			exit(1);
		}
	}
	/* --staging: the level's atlas layers, given now so the worker can put them in the indexes */
	static int next_layer[3];
	int        layer[2] = { 0, 0 };
	if (g_slabs == 3 && level < PACK_LEVEL_TABLES)
		layer[0] = next_layer[level == 0 ? 0 : 1]++ % AD, layer[1] = next_layer[2]++ % AD;
	SDL_LockMutex(g_lock);
	g_jobs[g_job_tail % MAX_JOBS] = (Job) { .explosion = explosion, .frame = frame, .level = level, .stage = stage, .mapped = mapped,
											 .layer = { layer[0], layer[1] } };
	++g_job_tail;
	SDL_SignalCondition(g_wake);
	SDL_UnlockMutex(g_lock);
}

/* ---- the atlases: slots handed out in a ring ---- */

typedef struct Atlas {
	AeronTexture* tex;
	int           next; /* the next slot (slabs: always a whole layer's start) */
	int           bytes; /* per block */
} Atlas;

static void slot_xyz(int slot, int* x, int* y, int* z) {
	slot %= AS * AS * AD;
	*x = slot % AS, *y = slot / AS % AS, *z = slot / (AS * AS);
}

int main(int argc, char** argv) {
	const char* pack     = NULL;
	int         nexp     = 1, in_step = 0, workers = 1;
	double      seconds  = 4.0, playback_fps = 0.0;
	for (int i = 1; i < argc; ++i) {
		if (!strcmp(argv[i], "--explosions") && i + 1 < argc)
			nexp = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--in-step"))
			in_step = 1;
		else if (!strcmp(argv[i], "--slabs"))
			g_slabs = 1;
		else if (!strcmp(argv[i], "--slabs-render"))
			g_slabs = 2;
		else if (!strcmp(argv[i], "--staging"))
			g_slabs = 3;
		else if (!strcmp(argv[i], "--pad-layers"))
			g_pad_layers = 1;
		else if (!strcmp(argv[i], "--workers") && i + 1 < argc)
			workers = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--seconds") && i + 1 < argc)
			seconds = atof(argv[++i]);
		else if (!strcmp(argv[i], "--playback-fps") && i + 1 < argc)
			playback_fps = atof(argv[++i]);
		else if (argv[i][0] != '-')
			pack = argv[i];
		else {
			fprintf(stderr, "unknown option %s\n", argv[i]);
			return 2;
		}
	}
	if (!pack || nexp < 1 || nexp > MAX_EXPLOSIONS || workers < 1 || workers > 16) {
		fprintf(stderr, "Usage: volume_stream_bench PACK [--explosions N] [--in-step] [--slabs | --slabs-render | --staging] [--workers W] [--seconds S] [--playback-fps N] [--pad-layers]\n");
		return 2;
	}
	size_t size = 0;
	g_data      = (uint8_t*)read_file(pack, &size);
	if (!g_data || size < sizeof(PackHeader) || memcmp(((const PackHeader*)g_data)->magic, "XWAVOL1", 8) ||
		((const PackHeader*)g_data)->version < 1 || ((const PackHeader*)g_data)->version > PACK_VERSION || ((const PackHeader*)g_data)->glow_size % 4 ||
		((const PackHeader*)g_data)->glow_size > GLOW_ROW || ((const PackHeader*)g_data)->glow_size > GLOW_TALL) {
		fprintf(stderr, "%s: not a version 1 to %d pack, or its glow isn't 4 to %d texels in steps of 4\n", pack, PACK_VERSION, GLOW_TALL);
		return 1;
	}
	g_head   = (const PackHeader*)g_data;
	g_chunks = (const PackChunk*)(g_data + sizeof(PackHeader));
	g_v3     = g_head->version >= 3;
	g_index16 = g_head->version >= 5;
	if (g_v3 && g_slabs != 3) {
		fprintf(stderr, "%s: a version 3 pack runs only with --staging\n", pack);
		return 1;
	}
	if (g_head->levels > 8 || g_head->brick != 10 || g_head->slot != SLOT_TEXELS) {
		fprintf(stderr, "%s: unexpected levels or bricks\n", pack);
		return 1;
	}
	for (uint32_t L = 0; L < g_head->levels; ++L) {
		g_level_nb[L]     = (int)(((g_head->grid >> L) + g_head->brick - 1) / g_head->brick);
		g_level_offset[L] = g_index_w;
		g_index_w += g_level_nb[L];
	}
	const int nb0 = g_level_nb[0];
	if (playback_fps <= 0.0) {
		/* the pack's rate: frame_seconds in NAME.yaml, beside NAME.volume */
		char         yaml[1024];
		const size_t len = strlen(pack);
		snprintf(yaml, sizeof yaml, "%.*s.yaml", (int)(len > 7 && !strcmp(pack + len - 7, ".volume") ? len - 7 : len), pack);
		char*       text = read_file(yaml, NULL);
		const char* line = text ? strstr(text, "\nframe_seconds:") : NULL;
		if (line && atof(line + 15) > 0.0)
			playback_fps = 1.0 / atof(line + 15);
		free(text);
		if (playback_fps <= 0.0) {
			fprintf(stderr, "%s: no frame_seconds; give --playback-fps N\n", yaml);
			return 1;
		}
	}

	AeronConfig startup = { .org_name = "OpenXWA", .app_name = "VolumeStreamBench", .window_title = "volume stream bench",
							.window_width = 320, .window_height = 180, .window_hidden = 1, .logical_width = 320, .logical_height = 180,
							.shader_path = "shaders" /* aeron needs one; this program draws nothing */ };
	SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP, "1");
	if (!Aeron_Init(&startup))
		return 1;
	const int glow = (int)g_head->glow_size;
	Atlas     atl[3];
	const AeronTextureFormat fmt[3] = { AERON_TEXTURE_FORMAT_BC4_R_UNORM, AERON_TEXTURE_FORMAT_BC5_RG_UNORM, AERON_TEXTURE_FORMAT_BC4_R_UNORM };
	const char*              names[3] = { "density alone (level 0)", "density and temperature", "flames" };
	for (int a = 0; a < 3; ++a) {
		atl[a] = (Atlas) { Aeron_CreateTexture(&(AeronTextureDesc) { .width = AS * SLOT_TEXELS, .height = AS * SLOT_TEXELS,
																	 .depth = AD * SLOT_TEXELS, .mip_count = 1, .format = fmt[a],
																	 .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																	 .debug_name = names[a] }),
						   0, a == 1 ? 16 : 8 };
		if (!atl[a].tex)
			return 1;
	}
	g_glow_rgba8           = g_head->version == 1;
	const uint32_t glow_staged = g_glow_rgba8 ? (uint32_t)(GLOW_ROW * 4 * glow * glow) : (uint32_t)(GLOW_SLICE * glow);
	AeronTexture*  glow_tex    = Aeron_CreateTexture(&(AeronTextureDesc) { .width = glow * MAX_EXPLOSIONS, .height = g_glow_rgba8 ? glow : GLOW_TALL,
																		.depth = glow * 2, .mip_count = 1,
																		.format = g_glow_rgba8 ? AERON_TEXTURE_FORMAT_RGBA8_UNORM : AERON_TEXTURE_FORMAT_BC7_RGBA_UNORM,
																		.usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																		.debug_name = "glow" });
	if (!glow_tex)
		return 1;
	/* --staging: the index and flame index, a region per explosion and frame (two frames each), rows per slice made
	 * even as a version 3 pack stores them */
	AeronTexture* index_tex[2];
	for (int part = 0; part < 2; ++part)
		if (!(index_tex[part] = Aeron_CreateTexture(&(AeronTextureDesc) { .width = g_index_w * MAX_EXPLOSIONS, .height = (nb0 + 1) & ~1,
																		  .depth = nb0 * 2, .mip_count = 1,
																		  .format = part == 0 && g_index16 ? AERON_TEXTURE_FORMAT_RGBA16_UNORM : AERON_TEXTURE_FORMAT_RGBA8_UNORM,
																		  .usage = AERON_TEXTURE_USAGE_SAMPLED | AERON_TEXTURE_USAGE_TRANSFER_DST,
																		  .debug_name = part ? "flame index" : "index" })))
			return 1;
	/* --staging: one buffer per job, big enough for any chunk of levels 0 and 1 (a version 3 chunk as it is; an older
	 * one laid out: at most the chunk's size, plus a row of slots of padding per part, the indexes and the
	 * alignment) or the glow */
	const uint32_t index_room = 2 * pack_align(pack_index_bytes((uint32_t)nb0, (uint32_t)((nb0 + 1) & ~1))) + 2048;
	for (uint32_t c = 0; c < g_head->chunk_count; ++c)
		if (g_chunks[c].level <= 1 && g_chunks[c].size + 2 * row_bytes_of(16) + index_room > g_stage_size)
			g_stage_size = (uint32_t)(g_chunks[c].size + 2 * row_bytes_of(16) + index_room);
	if (glow_staged > g_stage_size)
		g_stage_size = glow_staged;
	if (g_slabs == 3)
		for (int i = 0; i < 6 * nexp; ++i)
			if (!(g_stage_free[g_stage_free_count++] = Aeron_CreateStagingBuffer(g_stage_size, "explosion frame"))) {
				fprintf(stderr, "staging buffer: %s\n", Aeron_RenderLastError());
				return 1;
			}
	g_lock = SDL_CreateMutex();
	g_wake = SDL_CreateCondition();
	SDL_Thread* threads[16];
	for (int w = 0; w < workers; ++w)
		threads[w] = SDL_CreateThread(worker_main, "unpack", NULL);

	/* per explosion: its first frame, the last frame asked for and the last one uploaded */
	const int frames = (int)g_head->frames;
	int       start[MAX_EXPLOSIONS], asked[MAX_EXPLOSIONS], ready[MAX_EXPLOSIONS], parts[MAX_EXPLOSIONS], prev[MAX_EXPLOSIONS];
	for (int e = 0; e < nexp; ++e) {
		start[e] = in_step ? 2 : 2 + e * (frames - 4) / nexp;
		asked[e] = ready[e] = prev[e] = -1;
		parts[e] = 0;
	}
	const int display_frames = (int)(seconds * 60.0);
	double*   cpu_ms         = calloc(display_frames, sizeof(double));
	double*   gpu_ms         = calloc(display_frames, sizeof(double));
	double    bytes_total    = 0, uploaded = 0;
	double    split_ms[3]    = { 0, 0, 0 }; /* the render thread's: acquiring the command buffer, the batch (copies into the upload buffer and the copy pass), submitting */
	long      late = 0, regions = 0;
	const double t_begin     = now_s();
	const double worker0     = g_worker_ms;
	for (int d = 0; d < display_frames; ++d) {
		const double deadline = t_begin + (d + 1) / 60.0;
		/* each explosion's frame now, looping over frames 2 to the last. A frame is late when it's due and not
		 * uploaded by the end of this display frame's uploads, as the game uploads before drawing (the first one,
		 * asked for on display frame 0, isn't counted). The next frame is asked for as soon as the one asked
		 * before is uploaded. */
		int          shown[MAX_EXPLOSIONS], due[MAX_EXPLOSIONS];
		const double t0 = now_s(); /* the render thread's time, from asking for frames (--staging maps a buffer per job) */
		for (int e = 0; e < nexp; ++e) {
			shown[e] = start[e] + (int)floor(d / 60.0 * playback_fps);
			shown[e] = 2 + (shown[e] - 2) % (frames - 2);
			due[e]   = shown[e] != prev[e] && prev[e] >= 0;
			prev[e]  = shown[e];
			const int want = d == 0 ? shown[e] : shown[e] + 1 > frames - 1 ? 2 : shown[e] + 1;
			if (asked[e] != want && ready[e] == asked[e]) {
				queue_job(e, want, 255), queue_job(e, want, 0), queue_job(e, want, 1);
				asked[e] = want, parts[e] = 0;
			}
		}
		/* the render thread: upload whatever is unpacked */
		SDL_LockMutex(g_lock);
		int done[MAX_JOBS], nd = 0;
		while (g_done_head < g_done_count)
			done[nd++] = g_done[g_done_head++ % MAX_JOBS];
		SDL_UnlockMutex(g_lock);
		AeronTextureUploadDesc* up = NULL;
		int                     nup = 0, cap = 0;
		/* --staging: the copies */
		static AeronStagedTextureCopy sc[MAX_JOBS * 4];
		int                           nsc = 0;
		for (int k = 0; k < nd; ++k) {
			Job* job = &g_jobs[done[k]];
			if (!job->size)
				continue;
			bytes_total += job->size;
			if (g_slabs == 3) {
				/* the worker wrote the blocks into the staging buffer: unmap it, then copy from it */
				Aeron_UnmapStagingBuffer(job->stage);
				if (job->level == 255) {
					sc[nsc++] = (AeronStagedTextureCopy) { .buffer = job->stage, .texture = glow_tex, .x = glow * job->explosion, .z = glow * (job->frame % 2),
														   .width = glow, .height = g_glow_rgba8 ? glow : GLOW_TALL, .depth = glow,
														   .row_length = GLOW_ROW, .rows_per_slice = g_glow_rgba8 ? 0 : GLOW_TALL };
					uploaded += glow_staged;
				} else {
					/* the level's density and flames: rows of slots into their layer (one each: a level fits in one),
					 * then its index and flame index into the explosion's region for this frame */
					for (int part = 0; part < 2; ++part) {
						Atlas* at = part ? &atl[2] : &atl[job->level == 0 ? 0 : 1];
						if (!job->rows[part])
							continue;
						if (!g_v3 && job->layer_count[part] != 1) {
							fprintf(stderr, "frame %d level %d: more bricks than an atlas layer holds\n", job->frame, job->level);
							return 1;
						}
						sc[nsc++] = (AeronStagedTextureCopy) { .buffer = job->stage, .texture = at->tex, .z = job->layer[part] * SLOT_TEXELS,
															   .width = AS * SLOT_TEXELS, .height = job->rows[part] * SLOT_TEXELS, .depth = SLOT_TEXELS,
															   .offset = part ? job->flames_at : job->density_at };
						uploaded += job->rows[part] * row_bytes_of(at->bytes);
					}
					const int nb = g_level_nb[job->level];
					for (int part = 0; part < 2; ++part) {
						sc[nsc++] = (AeronStagedTextureCopy) { .buffer = job->stage, .texture = index_tex[part],
															   .x = g_index_w * job->explosion + g_level_offset[job->level], .z = nb0 * (job->frame % 2),
															   .width = nb, .height = (int)job->index_rows, .depth = nb,
															   .offset = part ? job->flame_index_at : job->index_at, .row_length = PACK_INDEX_ROW,
															   .rows_per_slice = job->index_rows };
						uploaded += part == 0 && g_index16 ? pack_index_bytes((uint32_t)nb, job->index_rows)
															 : pack_flame_index_bytes((uint32_t)nb, job->index_rows);
					}
				}
			} else if (job->level == 255) {
				if (nup + 1 > cap)
					cap = (nup + 1) * 2, up = realloc(up, sizeof *up * cap);
				uploaded += (double)glow * glow * glow * (g_glow_rgba8 ? 4 : 1);
				up[nup++] = (AeronTextureUploadDesc) { .texture = glow_tex, .x = glow * job->explosion, .width = glow, .height = glow,
														.raw_data = job->out + sizeof(FrameInfo), .raw_size = (uint32_t)(glow * glow * glow * (g_glow_rgba8 ? 4 : 1)),
														.z = glow * (job->frame % 2), .depth = glow };
			} else {
				uint32_t head[4];
				memcpy(head, job->out, sizeof head);
				const uint32_t count = head[0], flames = head[1];
				const uint8_t* rec   = job->out + sizeof head;
				Atlas*         dens  = &atl[job->level == 0 ? 0 : 1];
				const uint8_t* blk   = rec + (size_t)count * 8;
				const uint8_t* fblk  = blk + (size_t)count * BLOCKS * dens->bytes;
				for (int part = 0; part < 2; ++part) {
					Atlas*         at  = part ? &atl[2] : dens;
					const uint32_t n   = part ? flames : count;
					const uint8_t* src = part ? fblk : blk;
					if (!n)
						continue;
					if (!g_slabs) {
						uploaded += (double)n * BLOCKS * at->bytes;
						/* each brick's blocks are a 12^3 region of the atlas: one upload each */
						if (nup + (int)n > cap)
							cap = (nup + (int)n) * 2, up = realloc(up, sizeof *up * cap);
						for (uint32_t b = 0; b < n; ++b) {
							int x, y, z;
							slot_xyz(at->next++, &x, &y, &z);
							up[nup++] = (AeronTextureUploadDesc) { .texture = at->tex, .x = x * SLOT_TEXELS, .y = y * SLOT_TEXELS,
																	.width = SLOT_TEXELS, .height = SLOT_TEXELS,
																	.raw_data = src + (size_t)b * BLOCKS * at->bytes,
																	.raw_size = (uint32_t)(BLOCKS * at->bytes), .z = z * SLOT_TEXELS,
																	.depth = SLOT_TEXELS };
						}
					} else {
						/* whole layers of slots, one upload per layer: the bricks put in the layers' layout by the
						 * worker (--slabs) or here (--slabs-render) */
						if (g_slabs == 2 && !part)
							job_layers(job);
						const size_t row_bytes = row_bytes_of(at->bytes);
						at->next               = (at->next + AS * AS - 1) / (AS * AS) * (AS * AS);
						for (int l = 0; l < job->layer_count[part]; ++l) {
							const int rows = l == job->layer_count[part] - 1 ? job->last_rows[part] : AS;
							int       x, y, z;
							slot_xyz(at->next, &x, &y, &z);
							at->next += AS * AS;
							if (nup + 1 > cap)
								cap = (nup + 1) * 2, up = realloc(up, sizeof *up * cap);
							up[nup++] = (AeronTextureUploadDesc) { .texture = at->tex, .width = AS * SLOT_TEXELS, .height = rows * SLOT_TEXELS,
																	.raw_data = job->layers[part] + (size_t)l * AS * row_bytes,
																	.raw_size = (uint32_t)(rows * row_bytes), .z = z * SLOT_TEXELS, .depth = SLOT_TEXELS };
							uploaded += rows * row_bytes;
						}
					}
				}
			}
			if (++parts[job->explosion] == 3 && job->frame == asked[job->explosion])
				ready[job->explosion] = job->frame;
		}
		for (int e = 0; e < nexp; ++e)
			late += due[e] && ready[e] != shown[e];
		AeronGpuFence* fence = NULL;
		if (nup || nsc) {
			const double        ta  = now_s();
			AeronCommandBuffer* cmd = Aeron_AcquireCommandBuffer();
			const double        tb  = now_s();
			if (!cmd || (nup && !Aeron_UploadTextureBatchCmd(cmd, up, (uint32_t)nup))) {
				fprintf(stderr, "upload failed: %s\n", Aeron_RenderLastError());
				return 1;
			}
			if (nsc && !Aeron_UploadTextureFromStagingCmd(cmd, sc, (uint32_t)nsc)) {
				fprintf(stderr, "staged upload failed: %s\n", Aeron_RenderLastError());
				return 1;
			}
			nup += nsc;
			const double tc = now_s();
			fence           = Aeron_SubmitCommandBufferAndAcquireFence(cmd);
			const double td = now_s();
			split_ms[0] += (tb - ta) * 1000.0, split_ms[1] += (tc - tb) * 1000.0, split_ms[2] += (td - tc) * 1000.0;
			regions += nup;
		}
		cpu_ms[d] = (now_s() - t0) * 1000.0;
		if (fence) {
			const double tg = now_s();
			Aeron_WaitForGpuFence(fence);
			Aeron_ReleaseGpuFence(fence);
			gpu_ms[d] = (now_s() - tg) * 1000.0;
		}
		for (int k = 0; k < nd; ++k) {
			Job* job = &g_jobs[done[k]];
			free(job->out), free(job->layers[0]), free(job->layers[1]);
			if (job->stage) {
				/* back to the pool; mapping it again gives fresh memory while the GPU may still read this */
				Aeron_UnmapStagingBuffer(job->stage);
				g_stage_free[g_stage_free_count++] = job->stage;
			}
		}
		free(up);
		while (now_s() < deadline)
			SDL_Delay(0);
	}
	const double elapsed = now_s() - t_begin;
	SDL_LockMutex(g_lock);
	g_quit = 1;
	SDL_BroadcastCondition(g_wake);
	const double worker = g_worker_ms - worker0;
	SDL_UnlockMutex(g_lock);
	for (int w = 0; w < workers; ++w)
		SDL_WaitThread(threads[w], NULL);
	double csum = 0, cmax = 0, gsum = 0, gmax = 0, gmax_later = 0;
	int    nz   = 0, gmax_at = 0;
	for (int d = 1; d < display_frames; ++d) {
		csum += cpu_ms[d], cmax = fmax(cmax, cpu_ms[d]);
		gsum += gpu_ms[d];
		if (gpu_ms[d] > gmax)
			gmax = gpu_ms[d], gmax_at = d;
		if (d >= 30)
			gmax_later = fmax(gmax_later, gpu_ms[d]);
		nz += cpu_ms[d] > 0.05;
	}
	qsort(cpu_ms + 1, display_frames - 1, sizeof(double), cmp_double);
	printf("PACK version %u\n", g_head->version);
	printf("STREAM %d explosion%s %s, %s, %d worker%s, %.3g frames per second, %.1f s: unpacked %.0f MB/s, uploaded %.0f MB/s; workers busy %.0f%% of one core; render thread "
		   "%.3f ms per display frame on average, 99th percentile %.3f, largest %.3f (%d of %d display frames upload); GPU copies "
		   "%.3f ms per display frame on average, largest %.3f (display frame %d; from the 30th on %.3f); %ld regions; %ld late\n",
		   nexp, nexp > 1 ? "s" : "", in_step ? "in step" : "at different stages", g_slabs == 3 ? "slabs made on the workers into staging buffers" : g_slabs == 1 ? "slabs made on the workers" : g_slabs ? "slabs made on the render thread" : "bricks", workers, workers > 1 ? "s" : "",
		   playback_fps, elapsed, bytes_total / 1e6 / elapsed, uploaded / 1e6 / elapsed, worker / (elapsed * 1000.0) * 100.0, csum / (display_frames - 1),
		   cpu_ms[1 + (int)(0.99 * (display_frames - 2))], cmax, nz, display_frames - 1, gsum / (display_frames - 1), gmax, gmax_at, gmax_later, regions, late);
	printf("RENDER THREAD per display frame: acquiring %.3f ms, the upload batch %.3f ms, submitting %.3f ms, the rest %.3f ms\n",
		   split_ms[0] / display_frames, split_ms[1] / display_frames, split_ms[2] / display_frames,
		   csum / (display_frames - 1) - (split_ms[0] + split_ms[1] + split_ms[2]) / display_frames);
	free(cpu_ms), free(gpu_ms);
	while (g_stage_free_count)
		Aeron_DestroyStagingBuffer(g_stage_free[--g_stage_free_count]);
	for (int a = 0; a < 3; ++a)
		Aeron_DestroyTexture(atl[a].tex);
	Aeron_DestroyTexture(glow_tex);
	Aeron_DestroyTexture(index_tex[0]), Aeron_DestroyTexture(index_tex[1]);
	Aeron_Shutdown();
	return 0;
}
