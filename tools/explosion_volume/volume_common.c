/*
 * Helpers shared by the explosion volume tools (volume_common.h).
 */
#include "volume_common.h"

#include <SDL3/SDL.h>

#include <math.h>
#include <stdlib.h>
#include <string.h>

int g_threads = 1;

uint16_t float_to_half(float f) {
	uint32_t x;
	memcpy(&x, &f, 4);
	const uint32_t sign = (x >> 16) & 0x8000;
	int            exp  = (int)((x >> 23) & 0xff) - 127 + 15;
	uint32_t       mant = x & 0x7fffff;
	if (((x >> 23) & 0xff) == 0xff)
		return (uint16_t)(sign | 0x7c00 | (mant ? 0x200 : 0));
	if (exp >= 31)
		return (uint16_t)(sign | 0x7c00);
	if (exp <= 0) {
		if (exp < -10)
			return (uint16_t)sign;
		mant |= 0x800000;
		const int      shift = 14 - exp;
		uint32_t       h     = mant >> shift;
		const uint32_t rem = mant & ((1u << shift) - 1), half = 1u << (shift - 1);
		if (rem > half || (rem == half && (h & 1)))
			++h;
		return (uint16_t)(sign | h);
	}
	uint32_t       h   = (uint32_t)exp << 10 | mant >> 13;
	const uint32_t rem = mant & 0x1fff;
	if (rem > 0x1000 || (rem == 0x1000 && (h & 1)))
		++h; /* may carry into the exponent, which is the right rounding */
	return (uint16_t)(sign | h);
}

int write_npy_cube_f16(const char* path, const float* data, int n) {
	char header[128];
	int  len = snprintf(header, sizeof header, "{'descr': '<f2', 'fortran_order': False, 'shape': (%d, %d, %d), }", n, n, n);
	while ((10 + len + 1) % 64)
		header[len++] = ' ';
	header[len++] = '\n';
	FILE* f = fopen(path, "wb");
	if (!f)
		return 0;
	fwrite("\x93NUMPY\x01\x00", 1, 8, f);
	fputc(len & 0xff, f);
	fputc(len >> 8, f);
	fwrite(header, 1, (size_t)len, f);
	const size_t count = (size_t)n * n * n;
	uint16_t*    buf   = malloc(count * 2);
	if (!buf) {
		fclose(f);
		return 0;
	}
	for (size_t i = 0; i < count; ++i)
		buf[i] = float_to_half(data[i]);
	fwrite(buf, 2, count, f);
	free(buf);
	return !fclose(f);
}

double now_s(void) {
	return (double)SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency();
}

float half_to_float(uint16_t h) {
	const uint32_t sign = (uint32_t)(h & 0x8000) << 16, exp = (h >> 10) & 0x1f, mant = h & 0x3ff;
	uint32_t       bits;
	if (exp == 0) {
		if (!mant)
			bits = sign;
		else {
			int e = -1;
			uint32_t m = mant;
			do {
				++e;
				m <<= 1;
			} while (!(m & 0x400));
			bits = sign | ((uint32_t)(127 - 15 - e) << 23) | ((m & 0x3ff) << 13);
		}
	} else if (exp == 31)
		bits = sign | 0x7f800000 | (mant << 13);
	else
		bits = sign | ((exp + 127 - 15) << 23) | (mant << 13);
	float f;
	memcpy(&f, &bits, 4);
	return f;
}

char* read_file(const char* path, size_t* size) {
	FILE* f = fopen(path, "rb");
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	char* data = n >= 0 ? malloc((size_t)n + 1) : NULL;
	if (data && fread(data, 1, (size_t)n, f) != (size_t)n) {
		free(data);
		data = NULL;
	}
	fclose(f);
	if (data) {
		data[n] = 0;
		if (size)
			*size = (size_t)n;
	}
	return data;
}

/* A float16 .npy of shape (n, n, n), as export_grids.py writes it, as floats. */
float* load_npy_cube(const char* path, int* n_out) {
	size_t size = 0;
	char*  data = read_file(path, &size);
	if (!data)
		return NULL;
	float* out = NULL;
	if (size > 10 && !memcmp(data, "\x93NUMPY", 6)) {
		const int    major  = (unsigned char)data[6];
		const size_t hlen   = major == 1 ? (size_t)((unsigned char)data[8] | (unsigned char)data[9] << 8)
										 : (size_t)((unsigned char)data[8] | (unsigned char)data[9] << 8 | (unsigned char)data[10] << 16 |
													(size_t)(unsigned char)data[11] << 24);
		const size_t start  = (major == 1 ? 10 : 12) + hlen;
		const char*  header = data + (major == 1 ? 10 : 12);
		const char*  shape  = strstr(header, "'shape': (");
		int          a = 0, b = 0, c = 0;
		if (strstr(header, "'<f2'") && strstr(header, "'fortran_order': False") && shape &&
			sscanf(shape, "'shape': (%d, %d, %d)", &a, &b, &c) == 3 && a == b && b == c && a > 1 &&
			start + (size_t)a * a * a * 2 <= size) {
			const size_t count = (size_t)a * a * a;
			out                = malloc(count * sizeof(float));
			for (size_t i = 0; out && i < count; ++i) {
				uint16_t h;
				memcpy(&h, data + start + 2 * i, 2);
				out[i] = half_to_float(h);
			}
			*n_out = a;
		}
	}
	if (!out)
		fprintf(stderr, "%s: not a float16 cube .npy\n", path);
	free(data);
	return out;
}

/* ---- .npz writing and reading (numpy's np.savez: a zip of .npy files, stored) ---- */

static uint32_t crc32_of(const unsigned char* p, size_t n) {
	static uint32_t table[256];
	static int      ready = 0;
	if (!ready) {
		for (uint32_t i = 0; i < 256; ++i) {
			uint32_t c = i;
			for (int k = 0; k < 8; ++k)
				c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
			table[i] = c;
		}
		ready = 1;
	}
	uint32_t c = 0xffffffffu;
	for (size_t i = 0; i < n; ++i)
		c = table[(c ^ p[i]) & 0xff] ^ (c >> 8);
	return c ^ 0xffffffffu;
}


static void put16(FILE* f, unsigned v) {
	fputc(v & 0xff, f);
	fputc((v >> 8) & 0xff, f);
}
static void put32(FILE* f, uint32_t v) {
	put16(f, v & 0xffff);
	put16(f, v >> 16);
}

int write_npz(const char* path, const NpyArray* arrays, int count) {
	FILE* f = fopen(path, "wb");
	if (!f)
		return 0;
	uint32_t       offsets[8], crcs[8], sizes[8];
	unsigned char* blobs[8];
	for (int a = 0; a < count; ++a) {
		char header[256], shape[64];
		if (arrays[a].ndim == 0)
			snprintf(shape, sizeof shape, "()");
		else if (arrays[a].ndim == 1)
			snprintf(shape, sizeof shape, "(%d,)", arrays[a].shape[0]);
		else
			snprintf(shape, sizeof shape, "(%d, %d)", arrays[a].shape[0], arrays[a].shape[1]);
		int len = snprintf(header, sizeof header, "{'descr': '<f8', 'fortran_order': False, 'shape': %s, }", shape);
		while ((10 + len + 1) % 64)
			header[len++] = ' ';
		header[len++] = '\n';
		const size_t elems = arrays[a].ndim == 0 ? 1 : arrays[a].ndim == 1 ? (size_t)arrays[a].shape[0]
																			: (size_t)arrays[a].shape[0] * arrays[a].shape[1];
		const size_t total = 10 + (size_t)len + elems * 8;
		unsigned char* blob = malloc(total);
		memcpy(blob, "\x93NUMPY\x01\x00", 8);
		blob[8] = (unsigned char)(len & 0xff);
		blob[9] = (unsigned char)(len >> 8);
		memcpy(blob + 10, header, (size_t)len);
		memcpy(blob + 10 + len, arrays[a].data, elems * 8);
		blobs[a]   = blob;
		sizes[a]   = (uint32_t)total;
		crcs[a]    = crc32_of(blob, total);
		offsets[a] = (uint32_t)ftell(f);
		char name[64];
		snprintf(name, sizeof name, "%s.npy", arrays[a].name);
		put32(f, 0x04034b50);
		put16(f, 20);
		put16(f, 0);
		put16(f, 0);
		put16(f, 0);
		put16(f, 0x21);
		put32(f, crcs[a]);
		put32(f, sizes[a]);
		put32(f, sizes[a]);
		put16(f, (unsigned)strlen(name));
		put16(f, 0);
		fwrite(name, 1, strlen(name), f);
		fwrite(blob, 1, total, f);
	}
	const uint32_t cd = (uint32_t)ftell(f);
	for (int a = 0; a < count; ++a) {
		char name[64];
		snprintf(name, sizeof name, "%s.npy", arrays[a].name);
		put32(f, 0x02014b50);
		put16(f, 20);
		put16(f, 20);
		put16(f, 0);
		put16(f, 0);
		put16(f, 0);
		put16(f, 0x21);
		put32(f, crcs[a]);
		put32(f, sizes[a]);
		put32(f, sizes[a]);
		put16(f, (unsigned)strlen(name));
		put16(f, 0);
		put16(f, 0);
		put16(f, 0);
		put16(f, 0);
		put32(f, 0);
		put32(f, offsets[a]);
		fwrite(name, 1, strlen(name), f);
		free(blobs[a]);
	}
	const uint32_t cd_size = (uint32_t)ftell(f) - cd;
	put32(f, 0x06054b50);
	put16(f, 0);
	put16(f, 0);
	put16(f, (unsigned)count);
	put16(f, (unsigned)count);
	put32(f, cd_size);
	put32(f, cd);
	put16(f, 0);
	return !fclose(f);
}

/* One array of a stored .npz, as doubles (float64 or float32), up to `max` values; returns the count, -1 if missing. */
int read_npz_array(const char* path, const char* name, double* out, int max) {
	size_t size = 0;
	char*  data = read_file(path, &size);
	if (!data)
		return -1;
	char want[64];
	snprintf(want, sizeof want, "%s.npy", name);
	int    result = -1;
	size_t p      = 0;
	while (p + 30 <= size && !memcmp(data + p, "PK\x03\x04", 4)) {
		const unsigned char* h       = (const unsigned char*)data + p;
		const unsigned       method  = h[8] | h[9] << 8;
		uint64_t             csize   = h[18] | h[19] << 8 | h[20] << 16 | (uint32_t)h[21] << 24;
		const unsigned       nlen    = h[26] | h[27] << 8, xlen = h[28] | h[29] << 8;
		const char*          ename   = data + p + 30;
		const size_t         payload = p + 30 + nlen + xlen;
		if (csize == 0xffffffffu) {
			/* ZIP64 (numpy writes its .npz so): the sizes are in the extra field 0x0001, uncompressed then compressed */
			for (size_t e = p + 30 + nlen; e + 4 <= payload;) {
				const unsigned char* x  = (const unsigned char*)data + e;
				const unsigned       id = x[0] | x[1] << 8, len = x[2] | x[3] << 8;
				if (id == 1 && len >= 16) {
					csize = 0;
					for (int b = 7; b >= 0; --b)
						csize = csize << 8 | x[4 + 8 + b];
					break;
				}
				e += 4 + len;
			}
		}
		if (nlen == strlen(want) && !memcmp(ename, want, nlen) && method == 0 && payload + 10 <= size) {
			const char*  npy   = data + payload;
			const size_t hlen  = (unsigned char)npy[8] | (unsigned char)npy[9] << 8;
			const char*  hdr   = npy + 10;
			const int    is64  = strstr(hdr, "'<f8'") != NULL && strstr(hdr, "'<f8'") < hdr + hlen;
			const int    is32  = strstr(hdr, "'<f4'") != NULL && strstr(hdr, "'<f4'") < hdr + hlen;
			const size_t bytes = csize - 10 - hlen;
			const int    n     = (int)(bytes / (is64 ? 8 : 4));
			if ((is64 || is32) && n <= max) {
				for (int i = 0; i < n; ++i) {
					if (is64)
						memcpy(&out[i], hdr + hlen + 8 * (size_t)i, 8);
					else {
						float v;
						memcpy(&v, hdr + hlen + 4 * (size_t)i, 4);
						out[i] = v;
					}
				}
				result = n;
			}
			break;
		}
		p = payload + csize;
	}
	free(data);
	return result;
}

/* ---- Threads: a parallel loop over items, each thread with its index ---- */

typedef struct Pool {
	ItemFunc      func;
	void*         ctx;
	int           count, chunk;
	SDL_AtomicInt next;
} Pool;
typedef struct PoolThread {
	Pool* pool;
	int   index;
} PoolThread;

/* The threads take the items a chunk at a time: one at a time, the shared counter cost more than small items. */
static int SDLCALL pool_main(void* user) {
	PoolThread* t = user;
	for (;;) {
		const int first = SDL_AddAtomicInt(&t->pool->next, t->pool->chunk);
		if (first >= t->pool->count)
			break;
		const int end = first + t->pool->chunk < t->pool->count ? first + t->pool->chunk : t->pool->count;
		for (int item = first; item < end; ++item)
			t->pool->func(t->pool->ctx, item, t->index);
	}
	return 0;
}

void parallel_for(int count, ItemFunc func, void* ctx) {
	parallel_for_threads(count, g_threads, func, ctx);
}

void parallel_for_threads(int count, int max_threads, ItemFunc func, void* ctx) {
	max_threads = max_threads < 1 ? 1 : max_threads > MAX_THREADS ? MAX_THREADS : max_threads;
	const int n = max_threads < count ? max_threads : count;
	/* about 8 chunks per thread, so the threads still finish together */
	Pool pool = { func, ctx, count, n > 0 && count / (8 * n) > 1 ? count / (8 * n) : 1 };
	SDL_SetAtomicInt(&pool.next, 0);
	PoolThread  args[MAX_THREADS];
	SDL_Thread* threads[MAX_THREADS];
	for (int i = 1; i < n; ++i) {
		args[i]    = (PoolThread) { &pool, i };
		threads[i] = SDL_CreateThread(pool_main, "fit", &args[i]);
	}
	args[0] = (PoolThread) { &pool, 0 };
	pool_main(&args[0]);
	for (int i = 1; i < n; ++i)
		SDL_WaitThread(threads[i], NULL);
}


/* scipy.ndimage.gaussian_filter of a cube (mode "reflect", truncate 4), one axis at a time. */
typedef struct BlurJob {
	const float* src;
	float*       dst;
	int          n, axis, radius;
	const float* kernel;
	float*       lines; /* per thread: a line with its mirrored edges, n + 2 radius floats */
} BlurJob;

/* One line of the grid along the job's axis. It's first copied, with its mirrored edges, into the thread's buffer, so
 * the sum reads contiguous memory without checking the edges, in the same order as before (k from -radius to radius),
 * so the result is the same to the bit. A line of zeros blurs to zeros. */
static void blur_line(void* ctx, int item, int thread) {
	const BlurJob* j = ctx;
	const int      n = j->n, r = j->radius;
	const size_t   stride = j->axis == 0 ? (size_t)n * n : j->axis == 1 ? (size_t)n : 1;
	/* item: the line's position on the two other axes */
	const int    a = item / n, b = item % n;
	const size_t base = j->axis == 0 ? (size_t)a * n + b : j->axis == 1 ? (size_t)a * n * n + b : ((size_t)a * n + b) * n;
	float*       line = j->lines + (size_t)thread * (n + 2 * r);
	int          any  = 0;
	for (int i = -r; i < n + r; ++i) {
		int m = i;
		while (m < 0 || m >= n)
			m = m < 0 ? -m - 1 : 2 * n - m - 1;
		const float v = j->src[base + (size_t)m * stride];
		line[i + r]   = v;
		any |= v != 0.0f;
	}
	if (!any) {
		for (int i = 0; i < n; ++i)
			j->dst[base + (size_t)i * stride] = 0.0f;
		return;
	}
	for (int i = 0; i < n; ++i) {
		const float* p = line + i;
		float        s = 0.0f;
		for (int k = 0; k <= 2 * r; ++k)
			s += j->kernel[k] * p[k];
		j->dst[base + (size_t)i * stride] = s;
	}
}

static float* gaussian_cube_exact(const float* src, int n, double sigma);

typedef struct ScaleJob {
	const float* src;
	float*       dst;
	int          n, f;
} ScaleJob;

/* One slab of coarse voxels: the mean of its f^3 fine voxels. */
static void average_slab(void* ctx, int cx, int thread) {
	(void)thread;
	const ScaleJob* j = ctx;
	const int       n = j->n, f = j->f, m = n / f;
	const float     inv = 1.0f / (float)(f * f * f);
	for (int x = cx * f; x < (cx + 1) * f; ++x)
		for (int y = 0; y < n; ++y)
			for (int z = 0; z < n; ++z)
				j->dst[((size_t)cx * m + y / f) * m + z / f] += j->src[((size_t)x * n + y) * n + z] * inv;
}

/* One slab of fine voxels, read trilinearly from the coarse grid: fine voxel i is at coarse coordinate
 * (i - (f - 1) / 2) / f, clamped to the coarse grid. */
static void interpolate_slab(void* ctx, int x, int thread) {
	(void)thread;
	const ScaleJob* j = ctx;
	const int       n = j->n, f = j->f, m = n / f;
	for (int y = 0; y < n; ++y)
		for (int z = 0; z < n; ++z) {
			Tri          t;
			const double c[3] = { fmin(fmax((x - 0.5 * (f - 1)) / f, 0.0), m - 1.0), fmin(fmax((y - 0.5 * (f - 1)) / f, 0.0), m - 1.0),
								  fmin(fmax((z - 0.5 * (f - 1)) / f, 0.0), m - 1.0) };
			tri_at(&t, m, c[0], c[1], c[2]);
			j->dst[((size_t)x * n + y) * n + z] = tri_sample(&t, j->src, m);
		}
}

/* A wide blur is computed on the grid averaged over f^3 voxels, f the largest power of two up to sigma / 4 that
 * divides n, then read back trilinearly. Averaging over f voxels adds a variance of (f^2 - 1) / 12 voxels^2, and the
 * linear reading back about f^2 / 6, so the coarse blur is narrowed to keep the total sigma. With at least 4 coarse
 * voxels per sigma, the result is within a fraction of a percent of the exact blur, for f^3 times fewer voxels and
 * f times shorter kernels; near the grid's faces the mirrored edges differ a little. */
float* gaussian_cube(const float* src, int n, double sigma) {
	int f = 1;
	while (sigma / (2 * f) >= 4.0 && n % (2 * f) == 0)
		f *= 2;
	if (f == 1)
		return gaussian_cube_exact(src, n, sigma);
	const int    m      = n / f;
	const double coarse = sqrt(fmax(sigma * sigma - (f * f - 1) / 12.0 - f * f / 6.0, 0.25)) / f;
	float*       small  = calloc((size_t)m * m * m, sizeof(float));
	ScaleJob     down   = { src, small, n, f };
	parallel_for(m, average_slab, &down);
	float* blurred = gaussian_cube_exact(small, m, coarse);
	free(small);
	float*   out = malloc(sizeof(float) * (size_t)n * n * n);
	ScaleJob up  = { blurred, out, n, f };
	parallel_for(n, interpolate_slab, &up);
	free(blurred);
	return out;
}

static float* gaussian_cube_exact(const float* src, int n, double sigma) {
	const int radius = (int)(4.0 * sigma + 0.5);
	float*    kernel = malloc(sizeof(float) * (2 * radius + 1));
	double    sum    = 0;
	for (int k = -radius; k <= radius; ++k)
		sum += exp(-0.5 * k * k / (sigma * sigma));
	for (int k = -radius; k <= radius; ++k)
		kernel[k + radius] = (float)(exp(-0.5 * k * k / (sigma * sigma)) / sum);
	const size_t count = (size_t)n * n * n;
	float *      a = malloc(count * sizeof(float)), *b = malloc(count * sizeof(float));
	float*       lines = malloc(sizeof(float) * (size_t)MAX_THREADS * (n + 2 * radius));
	const float* in    = src;
	float*       out   = a;
	for (int axis = 0; axis < 3; ++axis) {
		BlurJob job = { in, out, n, axis, radius, kernel, lines };
		parallel_for(n * n, blur_line, &job);
		in  = out;
		out = out == a ? b : a;
	}
	free(lines);
	free(kernel);
	free(out); /* the buffer not holding the result */
	return (float*)in;
}


int cmp_double(const void* a, const void* b) {
	const double x = *(const double*)a, y = *(const double*)b;
	return x < y ? -1 : x > y;
}

double median(double* v, size_t n) {
	if (!n)
		return NAN;
	qsort(v, n, sizeof *v, cmp_double);
	return n % 2 ? v[n / 2] : 0.5 * (v[n / 2 - 1] + v[n / 2]);
}


/* A float32 .npy of any shape. */
int write_npy_f32(const char* path, const float* data, int ndim, const int* shape) {
	char   header[256], dims[128] = "";
	size_t count = 1;
	for (int i = 0; i < ndim; ++i) {
		char d[24];
		snprintf(d, sizeof d, "%d, ", shape[i]);
		strcat(dims, d);
		count *= (size_t)shape[i];
	}
	dims[strlen(dims) - 2] = 0;
	int len = snprintf(header, sizeof header, "{'descr': '<f4', 'fortran_order': False, 'shape': (%s), }", dims);
	while ((10 + len + 1) % 64)
		header[len++] = ' ';
	header[len++] = '\n';
	FILE* f = fopen(path, "wb");
	if (!f)
		return 0;
	fwrite("\x93NUMPY\x01\x00", 1, 8, f);
	fputc(len & 0xff, f);
	fputc(len >> 8, f);
	fwrite(header, 1, (size_t)len, f);
	fwrite(data, sizeof(float), count, f);
	return !fclose(f);
}


/* "a,b,c" into up to max numbers; returns the count, -1 on garbage. */
int parse_list(const char* s, double* out, int max) {
	int n = 0;
	while (*s) {
		char* end;
		const double v = strtod(s, &end);
		if (end == s || n == max)
			return -1;
		out[n++] = v;
		s = end;
		if (*s == ',')
			++s;
		else if (*s)
			return -1;
	}
	return n;
}

/* A number after "key": in a small JSON text, or NAN. */
double json_number_at(const char* json, const char* key, int index) {
	char want[64];
	snprintf(want, sizeof want, "\"%s\"", key);
	const char* p = strstr(json, want);
	if (!p)
		return NAN;
	p = strchr(p + strlen(want), ':');
	if (!p)
		return NAN;
	++p;
	while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
		++p;
	if (*p == '[') {
		++p;
		for (int i = 0; i < index; ++i) {
			p = strchr(p, ',');
			if (!p)
				return NAN;
			++p;
		}
	} else if (index)
		return NAN;
	char*        end;
	const double v = strtod(p, &end);
	return end == p ? NAN : v;
}


void hash3(uint32_t a, uint32_t b, uint32_t c, double out[3]) {
	uint32_t v[3] = { a * 1664525u + 1013904223u, b * 1664525u + 1013904223u, c * 1664525u + 1013904223u };
	for (int r = 0; r < 2; ++r) {
		v[0] += v[1] * v[2], v[1] += v[2] * v[0], v[2] += v[0] * v[1];
		for (int i = 0; i < 3; ++i)
			v[i] ^= v[i] >> 16;
	}
	for (int i = 0; i < 3; ++i)
		out[i] = v[i] * (1.0 / 4294967296.0);
}

static void normalize3(double v[3]) {
	const double n = sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
	v[0] /= n, v[1] /= n, v[2] /= n;
}

static void cross3(const double a[3], const double b[3], double out[3]) {
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

int octahedral_views(double dir[OCTAHEDRAL_VIEWS][3], double right[OCTAHEDRAL_VIEWS][3], double up[OCTAHEDRAL_VIEWS][3]) {
	int count = 0;
	for (int j = 0; j < 5; ++j)
		for (int i = 0; i < 5; ++i) {
			double u = -1 + 2 * i / 4.0, v = -1 + 2 * j / 4.0, d[3] = { u, v, 1.0 - fabs(u) - fabs(v) };
			if (d[2] < 0) {
				const double sx = d[0] >= 0 ? 1.0 : -1.0, sy = d[1] >= 0 ? 1.0 : -1.0;
				d[0] = (1.0 - fabs(v)) * sx;
				d[1] = (1.0 - fabs(u)) * sy;
			}
			normalize3(d);
			int seen = 0;
			for (int k = 0; k < count && !seen; ++k)
				seen = (d[0] - dir[k][0]) * (d[0] - dir[k][0]) + (d[1] - dir[k][1]) * (d[1] - dir[k][1]) +
							   (d[2] - dir[k][2]) * (d[2] - dir[k][2]) <
					   1e-12;
			if (seen)
				continue;
			if (count == OCTAHEDRAL_VIEWS)
				return 0;
			memcpy(dir[count], d, sizeof d);
			const double up_ref[3] = { 0, 0, fabs(d[2]) < 0.999 ? 1.0 : 0.0 };
			const double up_alt[3] = { 0, 1, 0 };
			cross3(fabs(d[2]) < 0.999 ? up_ref : up_alt, d, right[count]);
			normalize3(right[count]);
			cross3(d, right[count], up[count]);
			++count;
		}
	return count == OCTAHEDRAL_VIEWS;
}

void direction_weights(const double (*dir)[3], int count, double* weight) {
	/* 200 000 directions on a Fibonacci sphere */
	const int N = 200000;
	for (int d = 0; d < count; ++d)
		weight[d] = 0;
	for (int i = 0; i < N; ++i) {
		const double z = 1 - (2 * i + 1.0) / N, r = sqrt(1 - z * z), a = i * 2.399963229728653;
		const double p[3] = { r * cos(a), r * sin(a), z };
		int          best = 0;
		double       best_dot = -2;
		for (int d = 0; d < count; ++d) {
			const double dot = p[0] * dir[d][0] + p[1] * dir[d][1] + p[2] * dir[d][2];
			if (dot > best_dot)
				best_dot = dot, best = d;
		}
		weight[best] += 1.0 / N;
	}
}
