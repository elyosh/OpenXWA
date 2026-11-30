/*
 * A small reader of OpenVDB files, for EmberGen's exports (vdb_read.h).
 *
 * The layout follows OpenVDB's io (Archive::readGrid, Tree, RootNode, InternalNode and LeafNode's readTopology and
 * readBuffers, io::readCompressedValues), for file version 222 and later:
 *   header: magic, file version, library version, whether grid offsets follow, UUID, file metadata, grid count;
 *   each grid: its descriptor (name, type, instance parent, three offsets), its compression flags, metadata,
 *   transform, then its tree's topology (root, internal nodes with their masks and tile values, leaves' masks), then
 *   its buffers (each leaf's values), in the same order.
 * Every node's values start with one byte that says how they're stored; without compression, it's always "all the
 * values, no mask" (6), and then the values follow, as halves when the type ends in _HalfFloat.
 */
#include "vdb_read.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "numpy_files.h"

#ifdef _WIN32
#define vdb_fseek _fseeki64
#define vdb_ftell _ftelli64
#else
#define vdb_fseek fseeko
#define vdb_ftell ftello
#endif

#define VDB_MAGIC 0x56444220LL
#define FILE_VERSION_NODE_MASK_COMPRESSION 222
#define FILE_VERSION_GRID_INSTANCING 216
#define NO_MASK_AND_ALL_VALS 6
/* the file is read in pieces of this size, in order */
#define READ_PIECE ((size_t)8 << 20)

/* The file, read as the parse goes: p holds the whole file's size, each byte at its offset, but only the parts the
 * parse takes are read into it. skip() passes over bytes without reading them (the values of the grids that aren't
 * asked for), so their memory is never touched either. */
typedef struct Reader {
	uint8_t* p;
	size_t   size, at;
	FILE*    file;
	size_t   loaded, file_at; /* p holds the file up to loaded (but for what was skipped); the file's position */
	char*    err;
	size_t   err_size;
	int      failed;
} Reader;

static int fail(Reader* r, const char* what) {
	if (!r->failed)
		snprintf(r->err, r->err_size, "%s (at byte %zu)", what, r->at);
	r->failed = 1;
	return 0;
}

/* Reads the file up to end at least, from where the parse is when it skipped past what was read. */
static int load(Reader* r, size_t end) {
	if (end <= r->loaded)
		return 1;
	const size_t from = r->loaded > r->at ? r->loaded : r->at;
	size_t       to   = from + READ_PIECE > end ? from + READ_PIECE : end;
	to                = to < r->size ? to : r->size;
	if (r->file_at != from && vdb_fseek(r->file, (long long)from, SEEK_SET) != 0)
		return fail(r, "the file can't be read");
	if (fread(r->p + from, 1, to - from, r->file) != to - from)
		return fail(r, "the file can't be read");
	r->loaded = r->file_at = to;
	return 1;
}

static const uint8_t* take(Reader* r, size_t n) {
	if (r->failed || r->size - r->at < n) {
		fail(r, "the file ends too early");
		return NULL;
	}
	if (!load(r, r->at + n))
		return NULL;
	const uint8_t* q = r->p + r->at;
	r->at += n;
	return q;
}

/* Passes over n bytes without reading them. */
static int skip(Reader* r, size_t n) {
	if (r->failed || r->size - r->at < n)
		return fail(r, "the file ends too early");
	r->at += n;
	return 1;
}

static uint32_t read_u32(Reader* r) {
	const uint8_t* q = take(r, 4);
	uint32_t       v = 0;
	if (q)
		memcpy(&v, q, 4);
	return v;
}

static int64_t read_i64(Reader* r) {
	const uint8_t* q = take(r, 8);
	int64_t        v = 0;
	if (q)
		memcpy(&v, q, 8);
	return v;
}

/* A string: its length, then its bytes, copied into out (cut to out_size - 1). */
static int read_string(Reader* r, char* out, size_t out_size) {
	const uint32_t n = read_u32(r);
	const uint8_t* q = take(r, n);
	if (!q)
		return 0;
	const size_t k = n < out_size - 1 ? n : out_size - 1;
	memcpy(out, q, k);
	out[k] = 0;
	return 1;
}

/* One grid being read: its value layout, and where its dense copy goes (NULL to only read past it). */
typedef struct GridRead {
	int       channels, half;
	float     background[3];
	VdbDense* dense;
	/* the leaves' origins, in the order of the topology, for the buffers */
	int (*leaves)[3];
	size_t leaf_count, leaf_capacity;
} GridRead;

/* Writes value v over the index box origin .. origin + extent - 1, clipped to the dense box. */
static void fill_box(GridRead* g, const int origin[3], int extent, const float* v) {
	VdbDense* d = g->dense;
	if (!d)
		return;
	int a[3], b[3];
	for (int t = 0; t < 3; ++t) {
		a[t] = origin[t] > d->lo[t] ? origin[t] : d->lo[t];
		b[t] = origin[t] + extent < d->lo[t] + d->size[t] ? origin[t] + extent : d->lo[t] + d->size[t];
		if (b[t] <= a[t])
			return;
	}
	for (int x = a[0]; x < b[0]; ++x)
		for (int y = a[1]; y < b[1]; ++y)
			for (int z = a[2]; z < b[2]; ++z) {
				float* o = d->values + ((((size_t)(x - d->lo[0]) * d->size[1] + (y - d->lo[1])) * d->size[2]) + (z - d->lo[2])) * g->channels;
				for (int c = 0; c < g->channels; ++c)
					o[c] = v[c];
			}
}

/* A value in full precision (the root's background and tiles). */
static int full_value(Reader* r, const GridRead* g, float* v) {
	const uint8_t* q = take(r, (size_t)g->channels * 4);
	if (!q)
		return 0;
	memcpy(v, q, (size_t)g->channels * 4);
	return 1;
}

/* A node's values (io::readCompressedValues without compression): the storage byte, then count values. */
static const uint8_t* node_values(Reader* r, const GridRead* g, size_t count) {
	const uint8_t* m = take(r, 1);
	if (!m)
		return NULL;
	if (*m != NO_MASK_AND_ALL_VALS) {
		char what[96];
		snprintf(what, sizeof what, "a node's values are stored in a way this reader doesn't handle (%d)", *m);
		fail(r, what);
		return NULL;
	}
	return take(r, count * g->channels * (g->half ? 2 : 4));
}

static void value_at(const GridRead* g, const uint8_t* values, size_t i, float* v) {
	for (int c = 0; c < g->channels; ++c) {
		const size_t k = i * g->channels + c;
		if (g->half) {
			uint16_t h;
			memcpy(&h, values + k * 2, 2);
			v[c] = half_to_float(h);
		} else
			memcpy(&v[c], values + k * 4, 4);
	}
}

/* An internal node's topology: level 2 (32^3 children of 128^3) or 1 (16^3 children of 8^3, leaves). */
static int internal_topology(Reader* r, GridRead* g, const int origin[3], int level) {
	const int    log2 = level == 2 ? 5 : 4, child_log2 = level == 2 ? 7 : 3;
	const size_t n = (size_t)1 << (3 * log2), mask_bytes = n / 8;
	const uint8_t* child_mask = take(r, mask_bytes);
	if (!child_mask || !take(r, mask_bytes)) /* then the value mask */
		return 0;
	const uint8_t* values = node_values(r, g, n);
	if (!values)
		return 0;
	/* the tiles: every value without a child (a grid that isn't read only needs the structure) */
	for (size_t i = 0; i < n && g->dense; ++i) {
		if (child_mask[i >> 3] >> (i & 7) & 1)
			continue;
		float     v[3];
		const int at[3] = { origin[0] + (int)(i >> (2 * log2) << child_log2), origin[1] + (int)((i >> log2 & ((1u << log2) - 1)) << child_log2),
							origin[2] + (int)((i & ((1u << log2) - 1)) << child_log2) };
		value_at(g, values, i, v);
		fill_box(g, at, 1 << child_log2, v);
	}
	for (size_t i = 0; i < n; ++i) {
		if (!(child_mask[i >> 3] >> (i & 7) & 1))
			continue;
		const int at[3] = { origin[0] + (int)(i >> (2 * log2) << child_log2), origin[1] + (int)((i >> log2 & ((1u << log2) - 1)) << child_log2),
							origin[2] + (int)((i & ((1u << log2) - 1)) << child_log2) };
		if (level == 2) {
			if (!internal_topology(r, g, at, 1))
				return 0;
		} else {
			/* a leaf's topology is its value mask; its values come with the buffers */
			if (!take(r, 64))
				return 0;
			if (g->leaf_count == g->leaf_capacity) {
				g->leaf_capacity = g->leaf_capacity ? g->leaf_capacity * 2 : 4096;
				g->leaves   = realloc(g->leaves, g->leaf_capacity * sizeof *g->leaves);
			}
			memcpy(g->leaves[g->leaf_count++], at, sizeof at);
		}
	}
	return 1;
}

/* The grid's transform: the voxel's size and the world position of index 0, for the maps that only scale and
 * translate. */
static int transform(Reader* r, VdbDense* out) {
	char type[64];
	if (!read_string(r, type, sizeof type))
		return 0;
	double v[6][3];
	int    vectors = 0, has_translation = 0, has_scale = 0;
	if (!strcmp(type, "ScaleTranslateMap") || !strcmp(type, "UniformScaleTranslateMap"))
		vectors = 6, has_translation = 1, has_scale = 1;
	else if (!strcmp(type, "ScaleMap") || !strcmp(type, "UniformScaleMap"))
		vectors = 5, has_scale = 1;
	else if (!strcmp(type, "TranslationMap"))
		vectors = 1, has_translation = 1;
	else {
		char what[128];
		snprintf(what, sizeof what, "a transform this reader doesn't handle (%s)", type);
		return fail(r, what);
	}
	for (int i = 0; i < vectors; ++i) {
		const uint8_t* q = take(r, 24);
		if (!q)
			return 0;
		memcpy(v[i], q, 24);
	}
	/* ScaleTranslateMap: translation, scale, voxel size, ...; ScaleMap: scale, voxel size, ... */
	for (int t = 0; t < 3; ++t) {
		if (out) {
			out->translation[t] = has_translation ? v[0][t] : 0.0;
			out->voxel[t]       = has_scale ? v[has_translation ? 2 : 1][t] : 1.0;
		}
	}
	return 1;
}

/* One grid, after its descriptor: into g->dense if it's set. */
static int read_grid(Reader* r, GridRead* g, uint32_t version) {
	if (version >= FILE_VERSION_NODE_MASK_COMPRESSION && read_u32(r) != 0)
		return fail(r, "a compressed grid (zip, Blosc or masked values): this reader only reads uncompressed ones");
	/* the grid's metadata */
	const uint32_t metas = read_u32(r);
	for (uint32_t i = 0; i < metas && !r->failed; ++i) {
		char           key[128], type[64];
		read_string(r, key, sizeof key);
		read_string(r, type, sizeof type);
		const uint32_t n = read_u32(r);
		const uint8_t* q = take(r, n);
		if (q && g->dense && !strcmp(key, "original_texture_resolution") && !strcmp(type, "vec3i") && n == 12 && !g->dense->size[0])
			memcpy(g->dense->size, q, 12);
		if (q && g->dense && !strcmp(key, "simulation_time")) {
			if (!strcmp(type, "float") && n == 4) {
				float f;
				memcpy(&f, q, 4);
				g->dense->simulation_time = f;
			} else if (!strcmp(type, "double") && n == 8)
				memcpy(&g->dense->simulation_time, q, 8);
		}
	}
	if (r->failed || !transform(r, g->dense))
		return 0;
	if (g->dense) {
		VdbDense*  d = g->dense;
		const int* s = d->size;
		if (s[0] <= 0 || s[1] <= 0 || s[2] <= 0)
			return fail(r, "no box to read: none given, and no original_texture_resolution in the grid's metadata");
		const size_t need = (size_t)s[0] * s[1] * s[2] * g->channels;
		if (d->capacity < need) {
			free(d->values);
			d->values   = malloc(need * sizeof(float));
			d->capacity = d->values ? need : 0;
			if (!d->values)
				return fail(r, "out of memory");
		}
	}
	/* the topology: the buffer count, then the root */
	if ((int32_t)read_u32(r) != 1)
		return fail(r, "a tree with more than one buffer");
	if (!full_value(r, g, g->background))
		return 0;
	if (g->dense)
		for (size_t i = 0, n = (size_t)g->dense->size[0] * g->dense->size[1] * g->dense->size[2]; i < n; ++i)
			for (int c = 0; c < g->channels; ++c)
				g->dense->values[i * g->channels + c] = g->background[c];
	const uint32_t tiles = read_u32(r), children = read_u32(r);
	for (uint32_t i = 0; i < tiles && !r->failed; ++i) {
		int   at[3];
		float v[3];
		for (int t = 0; t < 3; ++t)
			at[t] = (int32_t)read_u32(r);
		full_value(r, g, v);
		take(r, 1); /* active */
		fill_box(g, at, 4096, v);
	}
	for (uint32_t i = 0; i < children && !r->failed; ++i) {
		int at[3];
		for (int t = 0; t < 3; ++t)
			at[t] = (int32_t)read_u32(r);
		if (!internal_topology(r, g, at, 2))
			return 0;
	}
	/* the buffers: each leaf's value mask again, then its values. A grid that isn't read is passed over whole, without
	 * touching its bytes, so the mapped file doesn't read them from the disk: each leaf's buffer has the same size
	 * without compression. */
	if (!g->dense) {
		const size_t leaf_bytes = 64 + 1 + (size_t)512 * g->channels * (g->half ? 2 : 4);
		return skip(r, leaf_bytes * g->leaf_count);
	}
	for (size_t li = 0; li < g->leaf_count && !r->failed; ++li) {
		if (!take(r, 64))
			return 0;
		const uint8_t* values = node_values(r, g, 512);
		if (!values)
			return 0;
		VdbDense* d = g->dense;
		if (!d)
			continue;
		const int* o = g->leaves[li];
		for (int i = 0; i < 512; ++i) {
			const int x = o[0] + (i >> 6), y = o[1] + (i >> 3 & 7), z = o[2] + (i & 7);
			if (x < d->lo[0] || y < d->lo[1] || z < d->lo[2] || x >= d->lo[0] + d->size[0] || y >= d->lo[1] + d->size[1] ||
				z >= d->lo[2] + d->size[2])
				continue;
			value_at(g, values, (size_t)i, d->values + ((((size_t)(x - d->lo[0]) * d->size[1] + (y - d->lo[1])) * d->size[2]) + (z - d->lo[2])) * g->channels);
		}
	}
	return !r->failed;
}

int vdb_read_dense(const char* path, const char* const* names, int count, const int lo[3], const int size[3], VdbDense* out,
				   char* err, size_t err_size) {
	memset(out, 0, sizeof *out * (size_t)count);
	return vdb_read_dense_reuse(path, names, count, lo, size, out, err, err_size);
}

int vdb_read_dense_reuse(const char* path, const char* const* names, int count, const int lo[3], const int size[3],
						 VdbDense* out, char* err, size_t err_size) {
	FILE*     file      = fopen(path, "rb");
	long long file_size = -1;
	if (file && vdb_fseek(file, 0, SEEK_END) == 0)
		file_size = (long long)vdb_ftell(file);
	uint8_t* data = file && file_size > 0 && vdb_fseek(file, 0, SEEK_SET) == 0 ? malloc((size_t)file_size) : NULL;
	if (!data) {
		if (file)
			fclose(file);
		snprintf(err, err_size, "%s: can't be read", path);
		return 0;
	}
	setvbuf(file, NULL, _IONBF, 0); /* the pieces are large: read straight into data */
	Reader r = { data, (size_t)file_size, 0, file, 0, 0, err, err_size, 0 };
	/* everything but the values, kept for this read */
	for (int k = 0; k < count; ++k) {
		float* const values   = out[k].values;
		const size_t capacity = out[k].capacity;
		memset(&out[k], 0, sizeof out[k]);
		out[k].values = values, out[k].capacity = capacity;
	}
	int found = 0;
	if (read_i64(&r) != VDB_MAGIC)
		fail(&r, "not a VDB file");
	const uint32_t version = read_u32(&r);
	if (!r.failed && version < FILE_VERSION_NODE_MASK_COMPRESSION)
		fail(&r, "a VDB file older than version 222");
	read_u32(&r), read_u32(&r); /* the library's version */
	const uint8_t* offsets = take(&r, 1);
	if (offsets && *offsets)
		fail(&r, "a VDB file with grid offsets: this reader only reads grids written one after another, as EmberGen does");
	take(&r, 36); /* the UUID */
	const uint32_t metas = read_u32(&r);
	for (uint32_t i = 0; i < metas && !r.failed; ++i) {
		char key[128], type[64];
		read_string(&r, key, sizeof key);
		read_string(&r, type, sizeof type);
		take(&r, read_u32(&r));
	}
	const uint32_t grids = read_u32(&r);
	for (uint32_t gi = 0; gi < grids && !r.failed; ++gi) {
		char name[128], type[128], parent[128] = "";
		read_string(&r, name, sizeof name);
		read_string(&r, type, sizeof type);
		if (version >= FILE_VERSION_GRID_INSTANCING)
			read_string(&r, parent, sizeof parent);
		read_i64(&r), read_i64(&r), read_i64(&r); /* the offsets, unused without the table */
		if (r.failed)
			break;
		char* cut = strchr(name, '\x1e'); /* a repeated name's suffix */
		if (cut)
			*cut = 0;
		GridRead g = { 0 };
		if (!strncmp(type, "Tree_float_5_4_3", 16))
			g.channels = 1;
		else if (!strncmp(type, "Tree_vec3s_5_4_3", 16))
			g.channels = 3;
		else {
			char what[192];
			snprintf(what, sizeof what, "grid %s is a %s: this reader only reads float and vec3s grids of the 5_4_3 layout", name, type);
			fail(&r, what);
			break;
		}
		g.half = strstr(type, "_HalfFloat") != NULL;
		for (int k = 0; k < count; ++k)
			if (!strcmp(names[k], name) && !out[k].name[0]) {
				VdbDense* d = &out[k];
				snprintf(d->name, sizeof d->name, "%s", name);
				d->channels        = g.channels;
				d->simulation_time = -1.0;
				memcpy(d->lo, lo, sizeof d->lo);
				memcpy(d->size, size, sizeof d->size);
				g.dense = d; /* its values once its size is known (read_grid) */
				++found;
				break;
			}
		if (parent[0] && version >= FILE_VERSION_GRID_INSTANCING) {
			fail(&r, "an instanced grid: this reader only reads grids that hold their own tree");
			break;
		}
		read_grid(&r, &g, version);
		free(g.leaves);
	}
	fclose(file);
	free(data);
	if (!r.failed && found < count)
		for (int k = 0; k < count; ++k)
			if (!out[k].name[0]) {
				snprintf(err, err_size, "%s: no grid called %s", path, names[k]);
				r.failed = 1;
				break;
			}
	if (r.failed) {
		for (int k = 0; k < count; ++k)
			vdb_dense_free(&out[k]);
		if (strncmp(err, path, strlen(path))) {
			char msg[512];
			snprintf(msg, sizeof msg, "%s: %s", path, err);
			snprintf(err, err_size, "%s", msg);
		}
		return 0;
	}
	return 1;
}

void vdb_dense_free(VdbDense* d) {
	free(d->values);
	d->values   = NULL;
	d->capacity = 0;
}
