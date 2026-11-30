/*
 * The look of a six-way flipbook: the colour treatment that makes the game show the explosion as EmberGen's viewport
 * did. It's an exposure, a brightness curve and a saturation grade, applied before the game's AgX. The renderer applies
 * it per flipbook (aeron/src/scene/colour_treatment.c).
 *
 * The look is fitted from cam_front's pictures, which hold Render All twice: in HDR, and as EmberGen showed it (its
 * SDR layer). volume_bake sixway fits it and writes it into the flipbook's YAML file; volume_bake look writes it to a
 * JSON file, which volume_bake sixway --look reads.
 */
#ifndef SIXWAY_LOOK_H
#define SIXWAY_LOOK_H

#include <stddef.h>
#include <stdio.h>

/* The renderer reads at most 32 points of the brightness curve (GRADE_POINTS in aeron/src/scene/colour_treatment.h). */
#define LOOK_CURVE_MAX 32
/* The saturation grade's bands of brightness, and its ranks of saturation in each band. */
#define LOOK_BANDS 10
#define LOOK_RANKS 5

typedef struct SixwayLook {
	double exposure;
	/* the brightness curve: the luminance's log in, and out */
	int    curve_points;
	double curve_in[LOOK_CURVE_MAX], curve_out[LOOK_CURVE_MAX];
	/* the saturation grade: each band's luminance (its log), and its ranks' saturations and their factors */
	double band_luminance[LOOK_BANDS];
	double band_saturation[LOOK_BANDS][LOOK_RANKS];
	double band_factor[LOOK_BANDS][LOOK_RANKS];
	/* how it was fitted: the frames, the SDR layer's name, and the mean gap to EmberGen's display (0 to 1 per
	 * channel) with AgX alone at the exposure and with the whole look */
	int    frames;
	char   sdr_layer[256];
	double gap_agx, gap_look;
} SixwayLook;

/* Fits the look to `count` pixels: `hdr`, EmberGen's values, and `sdr`, its display of them as stored, 3 floats each.
 * Returns 1, or 0 with the reason in err. */
int sixway_look_fit(const float* hdr, const float* sdr, size_t count, SixwayLook* look, char* err, size_t err_size);

/* Fits the look to an export's cam_front pictures: the opaque pixels of up to 20 frames spread over the export.
 * Returns 1, or 0 with the reason in err, such as a picture without an SDR layer. */
int sixway_look_from_export(const char* export_dir, SixwayLook* look, char* err, size_t err_size);

/* Writes the look as JSON, each line after `indent`. JSON is also YAML, so it can be a YAML key's value. */
void sixway_look_write(FILE* file, const SixwayLook* look, const char* indent);

/* volume_bake look EXPORT_DIR OUT_JSON. Returns the program's exit code. */
int sixway_look_main(int argc, char** argv);

#endif
