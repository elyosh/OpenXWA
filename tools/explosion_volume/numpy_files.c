/*
 * numpy's file formats (numpy_files.h).
 *
 * An .npy file is a magic string, a version, the length of a text header, the header (a Python dict with the type, the
 * order and the shape, padded with spaces so that the data starts at a multiple of 64 bytes) and the data. An .npz
 * archive is a zip file of .npy files.
 */
#include "numpy_files.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "tool_text.h"

/* At most this many arrays in an .npz archive that write_npz writes. */
#define NPZ_MAX_ARRAYS 8

uint16_t float_to_half(float value) {
	uint32_t bits;
	memcpy(&bits, &value, 4);
	const uint32_t sign     = (bits >> 16) & 0x8000;
	const int      exponent = (int)((bits >> 23) & 0xff) - 127 + 15;
	uint32_t       mantissa = bits & 0x7fffff;
	if (((bits >> 23) & 0xff) == 0xff) /* infinity or NaN */
		return (uint16_t)(sign | 0x7c00 | (mantissa ? 0x200 : 0));
	if (exponent >= 31) /* too large: infinity */
		return (uint16_t)(sign | 0x7c00);
	if (exponent <= 0) {
		/* a subnormal half, or 0 */
		if (exponent < -10)
			return (uint16_t)sign;
		mantissa |= 0x800000;
		const int      shift     = 14 - exponent;
		uint32_t       half      = mantissa >> shift;
		const uint32_t remainder = mantissa & ((1u << shift) - 1), midpoint = 1u << (shift - 1);
		if (remainder > midpoint || (remainder == midpoint && (half & 1)))
			++half;
		return (uint16_t)(sign | half);
	}
	uint32_t       half      = (uint32_t)exponent << 10 | mantissa >> 13;
	const uint32_t remainder = mantissa & 0x1fff;
	/* rounded to the nearest, ties to even; a carry into the exponent is the right rounding */
	if (remainder > 0x1000 || (remainder == 0x1000 && (half & 1)))
		++half;
	return (uint16_t)(sign | half);
}

float half_to_float(uint16_t half) {
	const uint32_t sign = (uint32_t)(half & 0x8000) << 16, exponent = (half >> 10) & 0x1f, mantissa = half & 0x3ff;
	uint32_t       bits;
	if (exponent == 0 && !mantissa)
		bits = sign;
	else if (exponent == 0) {
		/* a subnormal half is a normal float: shift the mantissa until its leading 1 is out */
		int      shifts = -1;
		uint32_t m      = mantissa;
		do {
			++shifts;
			m <<= 1;
		} while (!(m & 0x400));
		bits = sign | ((uint32_t)(127 - 15 - shifts) << 23) | ((m & 0x3ff) << 13);
	} else if (exponent == 31)
		bits = sign | 0x7f800000 | (mantissa << 13);
	else
		bits = sign | ((exponent + 127 - 15) << 23) | (mantissa << 13);
	float value;
	memcpy(&value, &bits, 4);
	return value;
}

/* The text header of an .npy file of type `type` (such as '<f2') and shape `shape` (such as "(3, 3, 3)"), padded so
 * that the data starts at a multiple of 64 bytes, newline included. Returns its length. */
static int npy_header(char* out, size_t size, const char* type, const char* shape) {
	int length = snprintf(out, size, "{'descr': '%s', 'fortran_order': False, 'shape': %s, }", type, shape);
	while ((10 + length + 1) % 64)
		out[length++] = ' ';
	out[length++] = '\n';
	return length;
}

/* An .npy file's first bytes: the magic string, version 1.0, and the header's length. */
static void npy_prefix(uint8_t out[10], int header_length) {
	memcpy(out, "\x93NUMPY\x01\x00", 8);
	out[8] = (uint8_t)(header_length & 0xff);
	out[9] = (uint8_t)(header_length >> 8);
}

static int write_npy(const char* path, const char* type, const char* shape, const void* data, size_t bytes) {
	char    header[256];
	uint8_t prefix[10];
	const int length = npy_header(header, sizeof header, type, shape);
	npy_prefix(prefix, length);
	FILE* file = fopen(path, "wb");
	if (!file)
		return 0;
	fwrite(prefix, 1, sizeof prefix, file);
	fwrite(header, 1, (size_t)length, file);
	fwrite(data, 1, bytes, file);
	return !fclose(file);
}

int write_npy_cube_f16(const char* path, const float* values, int n) {
	const size_t count  = (size_t)n * n * n;
	uint16_t*    halves = malloc(count * 2);
	if (!halves)
		return 0;
	for (size_t i = 0; i < count; ++i)
		halves[i] = float_to_half(values[i]);
	char shape[64];
	snprintf(shape, sizeof shape, "(%d, %d, %d)", n, n, n);
	const int ok = write_npy(path, "<f2", shape, halves, count * 2);
	free(halves);
	return ok;
}

int write_npy_f32(const char* path, const float* values, int dimensions, const int* shape) {
	char   text[128] = "(";
	size_t count     = 1;
	for (int i = 0; i < dimensions; ++i) {
		char size[24];
		snprintf(size, sizeof size, i ? ", %d" : "%d", shape[i]);
		strcat(text, size);
		count *= (size_t)shape[i];
	}
	strcat(text, ")");
	return write_npy(path, "<f4", text, values, count * sizeof(float));
}

float* load_npy_cube(const char* path, int* n) {
	size_t size = 0;
	char*  data = read_file(path, &size);
	if (!data)
		return NULL;
	float* out = NULL;
	if (size > 10 && !memcmp(data, "\x93NUMPY", 6)) {
		const int    major         = (unsigned char)data[6];
		const size_t header_length = major == 1 ? (size_t)((unsigned char)data[8] | (unsigned char)data[9] << 8)
												: (size_t)((unsigned char)data[8] | (unsigned char)data[9] << 8 |
														   (unsigned char)data[10] << 16 | (size_t)(unsigned char)data[11] << 24);
		const char*  header        = data + (major == 1 ? 10 : 12);
		const size_t start         = (major == 1 ? 10 : 12) + header_length;
		const char*  shape         = strstr(header, "'shape': (");
		int          a = 0, b = 0, c = 0;
		if (strstr(header, "'<f2'") && strstr(header, "'fortran_order': False") && shape &&
			sscanf(shape, "'shape': (%d, %d, %d)", &a, &b, &c) == 3 && a == b && b == c && a > 1 &&
			start + (size_t)a * a * a * 2 <= size) {
			const size_t count = (size_t)a * a * a;
			out                = malloc(count * sizeof(float));
			for (size_t i = 0; out && i < count; ++i) {
				uint16_t half;
				memcpy(&half, data + start + 2 * i, 2);
				out[i] = half_to_float(half);
			}
			*n = a;
		}
	}
	if (!out)
		fprintf(stderr, "%s: not a float16 cube .npy\n", path);
	free(data);
	return out;
}

/* ---- .npz archives ---- */

static uint32_t crc32_of(const uint8_t* bytes, size_t count) {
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
	uint32_t crc = 0xffffffffu;
	for (size_t i = 0; i < count; ++i)
		crc = table[(crc ^ bytes[i]) & 0xff] ^ (crc >> 8);
	return crc ^ 0xffffffffu;
}

static void put16(FILE* file, unsigned value) {
	fputc(value & 0xff, file);
	fputc((value >> 8) & 0xff, file);
}

static void put32(FILE* file, uint32_t value) {
	put16(file, value & 0xffff);
	put16(file, value >> 16);
}

/* One array as a whole .npy file in memory, malloc'd; its size in *size. */
static uint8_t* npz_member(const NpyArray* array, size_t* size) {
	char shape[64], header[256];
	if (array->dimensions == 0)
		snprintf(shape, sizeof shape, "()");
	else if (array->dimensions == 1)
		snprintf(shape, sizeof shape, "(%d,)", array->shape[0]);
	else
		snprintf(shape, sizeof shape, "(%d, %d)", array->shape[0], array->shape[1]);
	const int    length = npy_header(header, sizeof header, "<f8", shape);
	const size_t count  = array->dimensions == 0   ? 1
						  : array->dimensions == 1 ? (size_t)array->shape[0]
												   : (size_t)array->shape[0] * array->shape[1];
	*size               = 10 + (size_t)length + count * 8;
	uint8_t* member     = malloc(*size);
	npy_prefix(member, length);
	memcpy(member + 10, header, (size_t)length);
	memcpy(member + 10 + length, array->values, count * 8);
	return member;
}

/* A zip entry's fields from the version needed to the name's length, shared by its local header and its entry in the
 * central directory: stored (no compression), dated 1 January 1980. */
static void put_entry_fields(FILE* file, uint32_t crc, uint32_t size, const char* name) {
	put16(file, 20); /* version 2.0 */
	put16(file, 0);  /* flags */
	put16(file, 0);  /* stored */
	put16(file, 0);  /* time */
	put16(file, 0x21);
	put32(file, crc);
	put32(file, size); /* compressed */
	put32(file, size);
	put16(file, (unsigned)strlen(name));
	put16(file, 0); /* extra field */
}

int write_npz(const char* path, const NpyArray* arrays, int count) {
	if (count > NPZ_MAX_ARRAYS)
		return 0;
	FILE* file = fopen(path, "wb");
	if (!file)
		return 0;
	uint32_t offsets[NPZ_MAX_ARRAYS], crcs[NPZ_MAX_ARRAYS], sizes[NPZ_MAX_ARRAYS];
	char     names[NPZ_MAX_ARRAYS][64];
	for (int a = 0; a < count; ++a) {
		size_t   size   = 0;
		uint8_t* member = npz_member(&arrays[a], &size);
		snprintf(names[a], sizeof names[a], "%s.npy", arrays[a].name);
		sizes[a]   = (uint32_t)size;
		crcs[a]    = crc32_of(member, size);
		offsets[a] = (uint32_t)ftell(file);
		put32(file, 0x04034b50); /* a local file header */
		put_entry_fields(file, crcs[a], sizes[a], names[a]);
		fwrite(names[a], 1, strlen(names[a]), file);
		fwrite(member, 1, size, file);
		free(member);
	}
	const uint32_t directory = (uint32_t)ftell(file);
	for (int a = 0; a < count; ++a) {
		put32(file, 0x02014b50); /* a central directory entry */
		put16(file, 20);         /* made by version 2.0 */
		put_entry_fields(file, crcs[a], sizes[a], names[a]);
		put16(file, 0); /* comment */
		put16(file, 0); /* disk */
		put16(file, 0); /* internal attributes */
		put32(file, 0); /* external attributes */
		put32(file, offsets[a]);
		fwrite(names[a], 1, strlen(names[a]), file);
	}
	const uint32_t directory_size = (uint32_t)ftell(file) - directory;
	put32(file, 0x06054b50); /* the end of the central directory */
	put16(file, 0);
	put16(file, 0);
	put16(file, (unsigned)count);
	put16(file, (unsigned)count);
	put32(file, directory_size);
	put32(file, directory);
	put16(file, 0);
	return !fclose(file);
}

/* A zip entry's compressed size from its ZIP64 extra field (id 1: the uncompressed size, then the compressed one, 8
 * bytes each), which numpy writes. Returns `fallback` without it. */
static uint64_t zip64_compressed_size(const uint8_t* extra, size_t length, uint64_t fallback) {
	for (size_t at = 0; at + 4 <= length;) {
		const uint8_t* field = extra + at;
		const unsigned id = field[0] | field[1] << 8, field_length = field[2] | field[3] << 8;
		if (id == 1 && field_length >= 16) {
			uint64_t size = 0;
			for (int b = 7; b >= 0; --b)
				size = size << 8 | field[4 + 8 + b];
			return size;
		}
		at += 4 + field_length;
	}
	return fallback;
}

/* Reads the float64 or float32 values of the .npy file at `npy` into out; returns their count, or -1 for another
 * type or more than max. */
static int read_npy_values(const char* npy, uint64_t size, double* out, int max) {
	const size_t header_length = (unsigned char)npy[8] | (unsigned char)npy[9] << 8;
	const char*  header        = npy + 10;
	const char*  f8            = strstr(header, "'<f8'");
	const char*  f4            = strstr(header, "'<f4'");
	const int    is_f8         = f8 && f8 < header + header_length;
	const int    is_f4         = f4 && f4 < header + header_length;
	const size_t bytes         = size - 10 - header_length;
	const int    count         = (int)(bytes / (is_f8 ? 8 : 4));
	if ((!is_f8 && !is_f4) || count > max)
		return -1;
	const char* data = header + header_length;
	for (int i = 0; i < count; ++i) {
		if (is_f8)
			memcpy(&out[i], data + 8 * (size_t)i, 8);
		else {
			float value;
			memcpy(&value, data + 4 * (size_t)i, 4);
			out[i] = value;
		}
	}
	return count;
}

int read_npz_array(const char* path, const char* name, double* out, int max) {
	size_t size = 0;
	char*  data = read_file(path, &size);
	if (!data)
		return -1;
	char wanted[64];
	snprintf(wanted, sizeof wanted, "%s.npy", name);
	int    result = -1;
	size_t at     = 0;
	/* the local file headers, one after another */
	while (at + 30 <= size && !memcmp(data + at, "PK\x03\x04", 4)) {
		const uint8_t* header       = (const uint8_t*)data + at;
		const unsigned method       = header[8] | header[9] << 8;
		uint64_t       stored_size  = header[18] | header[19] << 8 | header[20] << 16 | (uint32_t)header[21] << 24;
		const unsigned name_length  = header[26] | header[27] << 8, extra_length = header[28] | header[29] << 8;
		const char*    entry_name   = data + at + 30;
		const size_t   payload      = at + 30 + name_length + extra_length;
		if (stored_size == 0xffffffffu)
			stored_size = zip64_compressed_size(header + 30 + name_length, extra_length, stored_size);
		if (name_length == strlen(wanted) && !memcmp(entry_name, wanted, name_length) && method == 0 && payload + 10 <= size) {
			result = read_npy_values(data + payload, stored_size, out, max);
			break;
		}
		at = payload + stored_size;
	}
	free(data);
	return result;
}
