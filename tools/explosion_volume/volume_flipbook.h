#ifndef VOLUME_FLIPBOOK_H
#define VOLUME_FLIPBOOK_H

/* volume_bake flipbook (volume_flipbook.c): argv[1] is "flipbook". Returns the program's exit code. */
int VolumeFlipbook_Main(int argc, char** argv);

/* Adds `groups` (2000 to 2006, or 3000) to FOLDER/explosions.yaml, each as {KEY: NAME, scale: S}, KEY "volume" or
 * "sixway", keeping the file's other groups. Returns 0 after printing the error. */
int VolumeExplosions_WriteGroups(const char* folder, const char* key, const char* name, const int* groups, const double* scales,
								 int count);

#endif
