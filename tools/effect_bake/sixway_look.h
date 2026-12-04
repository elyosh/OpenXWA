/*
 * Look of a six-way flipbook: the colour treatment that makes the game show the explosion as EmberGen's viewport did.
 * It's an exposure, a brightness curve and a saturation grade, applied before the game's AgX. The renderer applies it
 * per flipbook (aeron/src/scene/colour_treatment.c).
 *
 * The look is fitted from cam_front's pictures, which contain Render All twice: in HDR, and as EmberGen displayed it
 * (the SDR layer). effect_bake sixway fits it and writes it into the flipbook's YAML file, and effect_bake pack into the
 * volume's.
 */
#ifndef SIXWAY_LOOK_H
#define SIXWAY_LOOK_H

#include <stddef.h>
#include <stdio.h>

/* Most brightness curve points the renderer reads (GRADE_POINTS in aeron/src/scene/colour_treatment.h). */
#define LOOK_CURVE_MAX 32
/* Brightness bands of the saturation grade, and saturation levels within each band. */
#define LOOK_BANDS 10
#define LOOK_RANKS 5

typedef struct SixwayLook {
	double exposure;
	/* brightness curve: log luminance in and out */
	int    curve_points;
	double curve_in[LOOK_CURVE_MAX], curve_out[LOOK_CURVE_MAX];
	/* saturation grade: log luminance of each band, and the saturation and factor of each level */
	double band_luminance[LOOK_BANDS];
	double band_saturation[LOOK_BANDS][LOOK_RANKS];
	double band_factor[LOOK_BANDS][LOOK_RANKS];
	/* fit report: the frames used, the SDR layer's name, and the mean error against EmberGen's display (0 to 1 per
	 * channel) with AgX and the exposure alone, and with the whole look */
	int    frames;
	char   sdr_layer[256];
	double gap_agx, gap_look;
} SixwayLook;

/* Fits the look to `count` pixels: `hdr` holds EmberGen's values and `sdr` how it displayed them, 3 floats per pixel.
 * Returns 1, or 0 with the reason in err. */
int sixway_look_fit(const float* hdr, const float* sdr, size_t count, SixwayLook* look, char* err, size_t err_size);

/* Fits the look to the opaque pixels of up to 20 cam_front pictures spread over the export. Returns 1, or 0 with the
 * reason in err, such as a picture without an SDR layer. */
int sixway_look_from_export(const char* export_dir, SixwayLook* look, char* err, size_t err_size);

/* Applies the look to a scene colour, as the renderer does before its AgX: the brightness curve, the saturation
 * grade, then the exposure. */
void sixway_look_apply(const SixwayLook* look, const double in[3], double out[3]);

/* Lists the frame numbers of a folder's EXR files (NAME_<frame>.exr), sorted, and writes the name's prefix before
 * the number. Returns their count, with the numbers in a malloc'd array. */
int sixway_list_frames(const char* dir, char* prefix, size_t prefix_size, int** numbers);

/* Writes the look as JSON, each line prefixed with `indent`. JSON is valid YAML, so it can be a YAML key's value. */
void sixway_look_write(FILE* file, const SixwayLook* look, const char* indent);


#endif
