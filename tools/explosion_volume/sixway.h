/*
 * The six-way bake, volume_bake sixway: a six-way explosion flipbook from an EmberGen export made to the recipe in
 * modding/explosions.md.
 *
 * A six-way flipbook stores, for each frame of an explosion seen from one side, how its smoke responds to light from
 * six directions, its fire, its opacity and where the smoke starts and ends along the view. The game then lights a
 * camera-facing sprite with the scene's sun, point lights and ambient light.
 *
 * The export has three cameras: cam_front (yaw 0, the flipbook's view, lit from the side by the light at +X),
 * cam_right (yaw 90, lit from the front) and cam_left (yaw -90, lit from behind). Each writes Render All, Emissive +
 * Scattering, Albedo and Six Point in HDR EXR pictures of 1024 pixels. The export also has the VDBs, with the density
 * and the velocity, and export.json with the rate the frames play at.
 *
 * The bake's steps and their files:
 *   - sixway_bake.c: the command, the framing (the smoke's box over every frame), the frames one after another, and the
 *     flipbook's YAML and cells files;
 *   - sixway_calibration.c: the cameras' framing and EmberGen's sharpening, measured on three frames;
 *   - sixway_light.c: each frame's light, solved against the three cameras, and its maps;
 *   - sixway_motion.c: the velocity seen from the front, its scale, which frames to store, and the flows between them;
 *   - sixway_pages.c: the frames cropped, compressed and packed into pages, written as KTX2 textures;
 *   - sixway_look.c: the look (sixway_look.h).
 */
#ifndef SIXWAY_H
#define SIXWAY_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>

/* EmberGen's pictures are this many pixels wide and tall. */
#define PICTURE_SIZE 1024

/* The cameras, in the order of their folders' names (CAMERA_FOLDERS). */
enum { CAMERA_FRONT, CAMERA_RIGHT, CAMERA_LEFT, CAMERAS };
extern const char* const CAMERA_FOLDERS[CAMERAS];

/* A frame's maps, per pixel. The six-way's axes: +X is the picture's right (world +X), +Y its top (world +Z), +Z
 * toward the viewer (world -Y). */
enum {
	MAP_FIRE        = 0,  /* RGB */
	MAP_LIGHT       = 3,  /* the light from +X, -X, +Y, -Y, +Z and -Z, RGB each */
	MAP_ALBEDO      = 21, /* the smoke's brightness: EmberGen's Albedo pass */
	MAP_ALPHA       = 22,
	MAP_DEPTH_START = 23, /* where the smoke starts and ends along the view, in metres toward the viewer */
	MAP_DEPTH_END   = 24,
	MAP_CHANNELS    = 25
};

/* The weights of the light's model for each angle: 6 shadow strengths, 2 terms for the light from all around, and
 * EmberGen's Six Point channel. */
#define LIGHT_TERMS 9

/* The index of voxel (x, y, z) of an n^3 grid in numpy's order: x slowest, z fastest. */
static inline size_t grid_index(int n, int x, int y, int z) {
	return ((size_t)x * n + y) * n + z;
}

/* The Catmull-Rom weights of the 4 samples around a point a fraction t past the second. */
static inline void catmull_rom_weights(double t, double w[4]) {
	const double t2 = t * t, t3 = t2 * t;
	w[0] = -0.5 * t3 + t2 - 0.5 * t;
	w[1] = 1.5 * t3 - 2.5 * t2 + 1.0;
	w[2] = -1.5 * t3 + 2.0 * t2 + 0.5 * t;
	w[3] = 0.5 * t3 - 0.5 * t2;
}

/* A value from EmberGen's pictures, 0 where it isn't a finite number. */
static inline float finite_or_zero(float value) {
	return isfinite(value) ? value : 0.0f;
}

/* ---- The export ---- */

typedef struct SixwayExport {
	const char* dir;
	const char* prefix;          /* the files' names before the frame's number */
	double      light_intensity; /* export.json's light_intensity, 100 by default */
} SixwayExport;

/* ---- The calibration (sixway_calibration.c) ---- */

/* Measured from the alpha: the width of the cameras' pictures in metres, their centres along x, y and z, and the
 * amount of the unsharp mask (over half a voxel) that gives the VDB's opacity EmberGen's fine detail. */
typedef struct SixwayCalibration {
	double width, centre[3], sharpening;
} SixwayCalibration;

/* Measures the framing and the sharpening on the given frames (three, spread over the explosion), at the same time,
 * and prints what it measured. Returns 1, or 0 with a message on stderr. */
int sixway_calibrate(const SixwayExport* export, const int* frames, int count, SixwayCalibration* calibration);

/* The extinction k for which 1 - exp(-k column) is closest to the alpha over `count` pixels, in squares. Returns the
 * sum of the squared errors. */
double sixway_fit_extinction(const float* column, const float* alpha, size_t count, double* k);

/* ---- The light (sixway_light.c) ---- */

typedef struct SixwayLightBuffers SixwayLightBuffers;

/* The light's weights for each angle (side-lit, front-lit, backlit), from the last frame with enough smoke in that
 * angle's camera. Starts zeroed; sixway_light_free frees its buffers. */
typedef struct SixwayLight {
	int                 solved[3];
	double              brightness[3][LIGHT_TERMS], colour[3][3][LIGHT_TERMS], tint[3][3];
	SixwayLightBuffers* buffers; /* the frames' buffers, kept from one frame to the next */
} SixwayLight;

void sixway_light_free(SixwayLight* light);

/* One frame's numbers, for the bake's report. */
typedef struct SixwayFrameReport {
	double k;               /* the extinction per unit of density and metre */
	double error[3];        /* per angle (side-lit, front-lit, backlit), sum |L - light| / sum L where the alpha is
							 * over 0.05; -1 where the camera has too little smoke to check */
	double colour_error[3]; /* per angle, the mean gap in red and blue over the luminance, where the fire is weak */
	double alpha_match;     /* the correlation of the VDB's opacity with the front camera's alpha */
	int    edge;            /* 1 when smoke touches a picture's edge */
} SixwayFrameReport;

/* The grid of one frame, and the flipbook's pictures. */
typedef struct SixwayGrid {
	float* density; /* n^3, index 0 at origin; sharpened in place */
	int    n;
	double voxel, origin[3];
} SixwayGrid;

typedef struct SixwayPictures {
	int    pixels; /* their width and height */
	double half;   /* half the width they cover, in metres, centred on the grid's origin */
} SixwayPictures;

/* One frame: solves its weights for each angle whose camera has enough smoke (an angle without keeps the last ones),
 * then writes its maps, pixels^2 x MAP_CHANNELS, seen from the front camera, and `cast`, the light the explosion casts
 * on its surroundings (the fire summed over the front picture, times each pixel's area). Returns 1, or 0 with a message
 * on stderr. With maps NULL it only solves the weights, for the first frames: it returns 1 when all three angles are
 * solved, and 2 when there's too little smoke. */
int sixway_light_frame(const SixwayExport* export, const SixwayCalibration* calibration, SixwayLight* light, int frame,
					   const SixwayGrid* grid, const SixwayPictures* pictures, float* maps, double cast[3],
					   SixwayFrameReport* report);

/* A grid turned from the world's axes to the six-way's: out[x][z][n-1-y] = in[x][y][z]; with 3 channels, a vector's
 * components too, (x, z, -y). Its origin becomes (x, z, -(y + (n - 1) voxel)). */
void sixway_turn_to_view(const float* in, int n, int channels, float* out);

/* ---- The motion (sixway_motion.c) ---- */

/* What the bake keeps of a frame once its maps are made. */
typedef struct SixwayFrame {
	int    number;
	double cast[3];   /* the light the explosion casts */
	double time;      /* in seconds of the simulation */
	float* test;      /* pixels^2 x 2: the luminance under test lights, and the alpha, for fitting the velocity's scale */
	float* velocity;  /* pixels^2 x 2: the velocity seen from the front, in pixels per second of simulation (x right,
					   * y down) */
	float* flow;      /* pixels^2 x 2: the motion to the next stored frame, in pixels */
	float* fire;      /* the fire over the frame's crop, RGB, or NULL without a crop */
	double fire_peak; /* the fire's brightest luminance */
} SixwayFrame;

/* The velocity seen from the front: the velocity grid (3 per voxel) and the density, both turned to the six-way's
 * axes, with the density's origin there; k the extinction. */
void sixway_front_velocity(const SixwayGrid* view_density, const float* view_velocity, double k, const SixwayPictures* pictures,
						   float* out);

/* The frame's test image (SixwayFrame.test) from its maps. */
void sixway_test_image(const float* maps, int pixels, float* out);

/* The velocity's scale that best rebuilds frames from their neighbours, in the first fifth of the explosion, where it
 * moves most. Prints each scale tried. */
double sixway_fit_velocity_scale(const SixwayFrame* frames, int count, int pixels);

/* The motion over a step may cover at most this share of the pictures' width: the flows store it over this range. */
#define FLOW_RANGE 0.25

/* Picks the frames to store with --max-error, and marks them in keep[]: the first, then each time the farthest frame
 * (at most 12 later) such that every frame between is rebuilt from the two within max_error, and the motion stays
 * within the flows' range. Returns how many. With `print`, prints each kept frame. */
int sixway_pick_frames(const SixwayFrame* frames, int count, double scale, double max_error, int pixels, uint8_t* keep, int print);

/* Each stored frame's flow to the next: their mean velocity over the time between, times scale. */
void sixway_make_flows(SixwayFrame* frames, int count, double scale, int pixels);

/* ---- The pages (sixway_pages.c) ---- */

/* The textures: the maps (MAPS of them, with LEVELS levels each) and the flows, one level. */
#define LEVELS 4
#define MAPS 5
enum { MAP_RESPONSES_A, MAP_RESPONSES_B, MAP_FIRE_PAGES, MAP_COLOUR, MAP_DEPTH };
/* The crops start and end on multiples of this, so their levels start and end on 4 x 4 blocks. */
#define CROP_ALIGN 32
/* The flows are a quarter of the maps' size. */
#define FLOW_DIVISOR 4
/* The cells a frame step draws are squares of CELL pixels. */
#define CELL 16
/* Fire under this share of the explosion's brightest fire isn't kept: it doesn't show. */
#define FIRE_VISIBLE 1e-4

/* A crop of a frame's picture and its compressed levels, and where it goes in the pages. */
typedef struct Crop {
	int      x, y, width, height;  /* in the picture's pixels */
	int      page, page_x, page_y; /* where it is in the pages; page -1 for none */
	uint8_t* blocks[MAPS][LEVELS]; /* each map's compressed levels */
} Crop;

/* The frame's crop around its smoke and fire, compressed. Returns 0 for a frame with nothing to show. `half`: half
 * the width the pictures cover, in metres. */
int sixway_crop_frame(const float* maps, int pixels, double half, Crop* crop);

/* The fire of a frame over its crop (RGB per pixel, malloc'd), and its brightest luminance. */
float* sixway_crop_fire(const float* maps, int pixels, const Crop* crop, double* peak);

/* The fire's crop: around the fire over `threshold`, compressed in a crop of its own. Returns 0 without such fire. */
int sixway_crop_fire_pages(const float* fire, const Crop* crop, int pixels, double threshold, Crop* out);

/* The flow's crop between a frame and the next: over both frames' crops, a quarter of the size, compressed. */
void sixway_crop_flow(const float* flow, const Crop* a, const Crop* b, int pixels, Crop* out);

/* The cells each frame step draws, merged into rectangles (x0, y0, x1, y1 in cells, the ends excluded, 4 bytes each):
 * where either frame has smoke or fire, as it moves along the flow over the step. Per frame, the first rectangle and
 * how many in first[] and count[]. Returns the rectangles, malloc'd, and their number in *total. */
uint8_t* sixway_step_cells(const SixwayFrame* frames, const Crop* crops, int count, int pixels, double fire_threshold,
						   int* first, int* rectangles, int* total);

/* The pages: their size, and the count of each map's. */
typedef struct Pages {
	int size, maps, fire, flows;
} Pages;

/* Picks the pages' size that takes the least GPU memory, and places the crops, the fire crops and the flows in them. */
Pages sixway_place_pages(Crop* crops, Crop* fires, Crop* flows, int count, int pixels);

/* The memory the pages take on the GPU, with the padding of its tiles counted for the worst GPU. */
double sixway_pages_padded_bytes(const Pages* pages);

/* Writes the textures OUT_DIR/NAME_<map>.ktx2. Returns 1, or 0 with a message on stderr; adds the data's size on the
 * GPU and the files' size. */
int sixway_write_pages(const char* out_dir, const char* name, const Pages* pages, const Crop* crops, const Crop* fires,
					   const Crop* flows, int count, size_t* gpu_bytes, size_t* file_bytes);

void sixway_free_crop(Crop* crop);

#endif
