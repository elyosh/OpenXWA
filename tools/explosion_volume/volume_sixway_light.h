/*
 * The six-way flipbook's maps from an EmberGen export made to the recipe in modding/explosions.md, for volume_bake
 * sixway (volume_sixway.c). EmberGen's front camera gives the fire, the opacity and the smoke's brightness (Albedo);
 * the six responses come from the VDB's shadows, the light from all around and EmberGen's Six Point channels, with
 * weights solved against EmberGen's light in the three cameras, frame by frame.
 *
 * The bake calls six_light_calibrate once, then six_light_frame on every frame.
 */
#ifndef VOLUME_SIXWAY_LIGHT_H
#define VOLUME_SIXWAY_LIGHT_H

/* An export: its folder (cam_front, cam_right, cam_left and vdb), the files' names before the frame number, and the
 * light's intensity (export.json's light_intensity, 100 by default). */
typedef struct SixLightExport {
	const char* dir;
	const char* prefix;
	double      intensity;
} SixLightExport;

/* Measured from the alpha: the cameras' pictures' width in metres, the pictures' centres along x, y and z, and the
 * amount of the unsharp mask (half a voxel) that gives the VDB's opacity EmberGen's fine detail. */
typedef struct SixLightCalib {
	double width, centre[3], sharpen;
} SixLightCalib;

/* Measures the framing and the sharpening on the given frames (three, spread over the explosion). Prints what it
 * measured. Returns 1, or 0 with a message on stderr. */
int six_light_calibrate(const SixLightExport* ex, const int* frames, int count, SixLightCalib* cal);

#define SIX_LIGHT_TERMS 9

typedef struct SixLightWork SixLightWork;

/* The light's weights for each angle (side-lit, front-lit, backlit), from the last frame with enough smoke in that
 * angle's camera. Starts zeroed; six_light_state_free frees it. */
typedef struct SixLightState {
	int           solved[3];
	double        brightness[3][SIX_LIGHT_TERMS], colour[3][3][SIX_LIGHT_TERMS], tint[3][3];
	SixLightWork* work; /* the frames' buffers, kept from one frame to the next */
} SixLightState;

void six_light_state_free(SixLightState* state);

/* One frame's numbers, for the bake's report. */
typedef struct SixLightReport {
	double k;               /* the extinction per unit of density and metre */
	double error[3];        /* per angle (side-lit, front-lit, backlit), sum |L - light| / sum L where alpha > 0.05;
							 * -1 where the camera has too little smoke to check */
	double colour_error[3]; /* per angle, the mean gap in red and blue over the luminance, where the fire is weak */
	double alpha_corr;      /* the VDB's opacity against the front camera's alpha */
	int    edge;            /* 1 when smoke touches a picture's edge */
} SixLightReport;

/* One frame: solves its weights into state for each angle whose camera has enough smoke (an angle without keeps the
 * state's), then writes its maps: pix x pix x SIXWAY_MAP_CH (volume_model.h) over 2 half metres centred on the
 * grids' origin, seen from the front camera (-Y), in the six-way's axes: +X the picture's right (world +X), +Y its top
 * (world +Z), +Z toward the viewer (world -Y); depths in metres toward the viewer. density: the frame's grid (n^3,
 * numpy's [x][y][z], index 0 at origin), sharpened in place. light: the light the explosion casts (the fire, summed
 * over the front picture, times each pixel's area). Returns 1, or 0 with a message on stderr.
 * With maps NULL, it only solves the weights: returns 1 when all three angles are solved, 2 when there's too little
 * smoke, for the first frames, solved with a later frame's weights. */
int six_light_frame(const SixLightExport* ex, const SixLightCalib* cal, SixLightState* state, int number, float* density,
					int n, double voxel, const double origin[3], int pix, double half, float* maps, double light[3],
					SixLightReport* rep);

/* A grid turned from the world's axes to the six-way's: out[x][z][n-1-y] = in[x][y][z]; with 3 channels, a vector's
 * components too (x, z, -y). Its origin becomes (ox, oz, -(oy + (n - 1) voxel)). */
void six_light_to_view(const float* in, int n, int channels, float* out);

#endif
