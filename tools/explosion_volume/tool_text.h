/*
 * Files and text for the explosion tools: whole files, numbers in small JSON files, and lists of numbers and frames
 * given on the command line.
 */
#ifndef TOOL_TEXT_H
#define TOOL_TEXT_H

#include <stddef.h>

/* A whole file, with a 0 after it, malloc'd; its size in *size if size isn't NULL. NULL if it can't be read. */
char* read_file(const char* path, size_t* size);

/* The number after "key": in a small JSON text, or the index-th number of the list after it. NAN without it. */
double json_number_at(const char* json, const char* key, int index);

/* "a,b,c" into up to max numbers. Returns how many, or -1 for anything else. */
int parse_list(const char* text, double* out, int max);

/* Frames given as FIRST-LAST:STEP (0-99:1) or as a list (0,2,4), into up to max frames. Returns how many. */
int parse_frames(const char* text, int* frames, int max);

#endif
