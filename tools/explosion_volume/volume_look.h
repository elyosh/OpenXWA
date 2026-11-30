/*
 * An explosion's look (its colour treatment): an exposure, a brightness curve and a saturation grade that make the
 * game's tone mapping (AgX punchy, without its highlight ramp) show the explosion as EmberGen's own display did. It's
 * fitted from the front camera's Render All in HDR (EmberGen's values) and its SDR layer in the same pictures
 * (EmberGen's display). volume_bake sixway fits it from the export and writes it into the flipbook;
 * volume_bake look writes it as a JSON file, which --look reads. The renderer applies it per asset
 * (aeron/src/scene/colour_treatment.c).
 */
#ifndef VOLUME_LOOK_H
#define VOLUME_LOOK_H

#include <stddef.h>
#include <stdio.h>

/* The renderer reads at most 32 points of the brightness curve (GRADE_POINTS in aeron/src/scene/colour_treatment.h). */
#define LOOK_GRADE_MAX 32
#define LOOK_BANDS 10
#define LOOK_RANKS 5

typedef struct VolumeLook {
	double exposure;
	int    grade_count;
	double log_in[LOOK_GRADE_MAX], log_out[LOOK_GRADE_MAX]; /* the brightness curve, over the luminance's log */
	double lum_centres[LOOK_BANDS];                         /* the saturation grade: its brightness bands (log) */
	double sat_centres[LOOK_BANDS][LOOK_RANKS];             /* each band's saturations */
	double factors[LOOK_BANDS][LOOK_RANKS];                 /* and the factor for each */
	int    frames;                                          /* how many frames it was fitted on */
	char   sdr_layer[256];                                  /* and the layer of EmberGen's display it used */
	double error_agx, error_look; /* the mean gap to EmberGen's display (0 to 1 per channel): AgX alone at the
									 * exposure, and with the whole look */
} VolumeLook;

/* Fits the look from `count` pixels: `hdr`, EmberGen's values, and `sdr`, EmberGen's display of the same pixels, as
 * stored (RGB each). Returns 1, or 0 with the reason in err. */
int volume_look_fit(const float* hdr, const float* sdr, size_t count, VolumeLook* look, char* err, size_t err_size);

/* Fits the look from an export's cam_front pictures: Render All and the layer with "SDR" in its name, on up to 20 frames
 * spread over the export, from their opaque pixels. Returns 1, or 0 with the reason in err. */
int volume_look_from_export(const char* export_dir, VolumeLook* look, char* err, size_t err_size);

/* Writes the look as JSON, each line after `indent`. JSON is also YAML, so it can be a YAML key's value. */
void volume_look_write(FILE* f, const VolumeLook* look, const char* indent);

/* volume_bake look EXPORT_DIR OUT_JSON */
int volume_look_main(int argc, char** argv);

#endif
