/* File, JSON and command-line parsing helpers used by the explosion tools. */
#ifndef TOOL_TEXT_H
#define TOOL_TEXT_H

#include <stddef.h>

/* Reads a whole file into a malloc'd buffer ending with a 0, and stores its size in *size if size isn't NULL. Returns
 * NULL if the file can't be read. */
char* read_file(const char* path, size_t* size);

/* Returns the number after "key": in a small JSON text, or element `index` of the list after it. Returns NAN if it
 * isn't there. */
double json_number_at(const char* json, const char* key, int index);

/* Parses "a,b,c" into up to max numbers. Returns how many, or -1 on anything else. */
int parse_list(const char* text, double* out, int max);

/* Parses frames given as FIRST-LAST:STEP (0-99:1) or as a list (0,2,4), up to max frames. Returns how many. */
int parse_frames(const char* text, int* frames, int max);

#endif
