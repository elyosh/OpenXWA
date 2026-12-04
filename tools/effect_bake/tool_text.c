/* File, JSON and command-line parsing helpers (tool_text.h). */
#include "tool_text.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char* read_file(const char* path, size_t* size) {
	FILE* file = fopen(path, "rb");
	if (!file)
		return NULL;
	fseek(file, 0, SEEK_END);
	const long length = ftell(file);
	fseek(file, 0, SEEK_SET);
	char* data = length >= 0 ? malloc((size_t)length + 1) : NULL;
	if (data && fread(data, 1, (size_t)length, file) != (size_t)length) {
		free(data);
		data = NULL;
	}
	fclose(file);
	if (data) {
		data[length] = 0;
		if (size)
			*size = (size_t)length;
	}
	return data;
}

double json_number_at(const char* json, const char* key, int index) {
	char quoted[64];
	snprintf(quoted, sizeof quoted, "\"%s\"", key);
	const char* at = strstr(json, quoted);
	if (!at)
		return NAN;
	at = strchr(at + strlen(quoted), ':');
	if (!at)
		return NAN;
	++at;
	while (*at == ' ' || *at == '\t' || *at == '\n' || *at == '\r')
		++at;
	if (*at == '[') {
		++at;
		for (int i = 0; i < index; ++i) {
			at = strchr(at, ',');
			if (!at)
				return NAN;
			++at;
		}
	} else if (index)
		return NAN;
	char*        end;
	const double value = strtod(at, &end);
	return end == at ? NAN : value;
}

int parse_list(const char* text, double* out, int max) {
	int count = 0;
	while (*text) {
		char*        end;
		const double value = strtod(text, &end);
		if (end == text || count == max)
			return -1;
		out[count++] = value;
		text         = end;
		if (*text == ',')
			++text;
		else if (*text)
			return -1;
	}
	return count;
}

int parse_frames(const char* text, int* frames, int max) {
	int first, last, step, count = 0;
	if (sscanf(text, "%d-%d:%d", &first, &last, &step) == 3 && step > 0) {
		for (int frame = first; frame <= last && count < max; frame += step)
			frames[count++] = frame;
		return count;
	}
	double    list[1024];
	const int listed = parse_list(text, list, max < 1024 ? max : 1024);
	for (int i = 0; i < listed; ++i)
		frames[count++] = (int)list[i];
	return count;
}
