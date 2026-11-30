/*
 * Internal header of volume_bake sixway, which bakes a six-way explosion flipbook from an EmberGen export made with
 * the recipe in modding/explosions.md.
 *
 * For each frame of an explosion seen from one side, a six-way flipbook stores how the smoke responds to light from
 * six directions, the fire, the opacity, and the depth range of the smoke along the view. The game uses it to light a
 * camera-facing sprite with the scene's sun, point lights and ambient light.
 *
 * The export has three cameras, all lit by a light at +X: cam_front (yaw 0, the flipbook's view, lit from the side),
 * cam_right (yaw 90, lit from the front) and cam_left (yaw -90, lit from behind). Each writes Render All, Emissive +
 * Scattering, Albedo and Six Point as 1024-pixel HDR EXR pictures. The export also has VDB files with the density and
 * the velocity, and export.json with the playback rate.
 *
 * Files:
 *   - sixway_bake.c: command line, framing (the smoke's bounding box over all frames), the frame loop, and the
 *     flipbook's YAML and cells files;
 *   - sixway_calibration.c: measures the camera framing and EmberGen's sharpening on three frames;
 *   - sixway_light.c: solves each frame's light against the three cameras, and makes its maps;
 *   - sixway_motion.c: front-view velocity, its scale, which frames to keep, and the flows between them;
 *   - sixway_pages.c: crops, compresses and packs the frames into pages, and writes them as KTX2 textures;
 *   - sixway_look.c: the colour treatment (sixway_look.h).
 */
#ifndef SIXWAY_H
#define SIXWAY_H

#include <math.h>
#include <stddef.h>
#include <stdint.h>

/* Size of EmberGen's pictures, in pixels. */
#define PICTURE_SIZE 1024

/* Cameras, in the order of CAMERA_FOLDERS. */
enum { CAMERA_FRONT, CAMERA_RIGHT, CAMERA_LEFT, CAMERAS };
extern const char* const CAMERA_FOLDERS[CAMERAS];

/* Channels of a frame's maps, per pixel. Six-way axes: +X is the picture's right (world +X), +Y its top (world +Z),
 * +Z toward the viewer (world -Y). */
enum {
	MAP_FIRE        = 0,  /* RGB */
	MAP_LIGHT       = 3,  /* response to light from +X, -X, +Y, -Y, +Z and -Z, RGB each */
	MAP_ALBEDO      = 21, /* smoke brightness: EmberGen's Albedo pass */
	MAP_ALPHA       = 22,
	MAP_DEPTH_START = 23, /* depth where the smoke starts and ends along the view, in metres toward the viewer */
	MAP_DEPTH_END   = 24,
	MAP_CHANNELS    = 25
};

/* Weights of the light model for each lighting angle: 6 shadow strengths, 2 ambient terms, and EmberGen's Six Point
 * channel. */
#define LIGHT_TERMS 9

/* Returns the index of voxel (x, y, z) in an n^3 grid in numpy order: x slowest, z fastest. */
static inline size_t grid_index(int n, int x, int y, int z) {
	return ((size_t)x * n + y) * n + z;
}

/* Computes the Catmull-Rom weights of 4 samples, for a point a fraction t past the second. */
static inline void catmull_rom_weights(double t, double w[4]) {
	const double t2 = t * t, t3 = t2 * t;
	w[0] = -0.5 * t3 + t2 - 0.5 * t;
	w[1] = 1.5 * t3 - 2.5 * t2 + 1.0;
	w[2] = -1.5 * t3 + 2.0 * t2 + 0.5 * t;
	w[3] = 0.5 * t3 - 0.5 * t2;
}

/* Returns value, or 0 if it isn't finite. Used on values read from EmberGen's pictures. */
static inline float finite_or_zero(float value) {
	return isfinite(value) ? value : 0.0f;
}

/* ---- Export ---- */

typedef struct SixwayExport {
	const char* dir;
	const char* prefix;          /* file name prefix before the frame number */
	double      light_intensity; /* light_intensity from export.json, 100 by default */
} SixwayExport;

/* ---- Calibration (sixway_calibration.c) ---- */

/* Values measured from the alpha: the picture width in metres, the picture centre along x, y and z, and the strength
 * of the unsharp mask (radius half a voxel) that gives the VDB's opacity the same fine detail as EmberGen's. */
typedef struct SixwayCalibration {
	double width, centre[3], sharpening;
} SixwayCalibration;

/* Measures the framing and the sharpening on the given frames (three, spread over the explosion), and prints the
 * results. Returns 0 after printing an error. */
int sixway_calibrate(const SixwayExport* export, const int* frames, int count, SixwayCalibration* calibration);

/* Finds the extinction k for which 1 - exp(-k column) best fits the alpha over `count` pixels, by least squares.
 * Returns the sum of squared errors. */
double sixway_fit_extinction(const float* column, const float* alpha, size_t count, double* k);

/* ---- Light (sixway_light.c) ---- */

typedef struct SixwayLightBuffers SixwayLightBuffers;

/* Light weights for each angle (side-lit, front-lit, backlit), from the last frame with enough smoke in that angle's
 * camera. Zero it before use; sixway_light_free frees its buffers. */
typedef struct SixwayLight {
	int    solved[3];
	double brightness[3][LIGHT_TERMS], colour[3][3][LIGHT_TERMS], tint[3][3];
	/* Each camera's albedo scale (sixway_albedo_scales), which its solves divide its albedo by in every frame; 1 for a
	 * side camera without an Albedo pass, whose solves take the albedo as 1. */
	double              albedo_scale[CAMERAS];
	int                 has_albedo[CAMERAS];
	SixwayLightBuffers* buffers; /* buffers reused from one frame to the next */
} SixwayLight;

void sixway_light_free(SixwayLight* light);

/* Measures each camera's albedo scale on the given frames (the calibration's): its Albedo pass over its alpha,
 * summed over the pixels with smoke. Every frame is solved and its maps made with these scales, so each angle's
 * weights always apply to the albedo they were solved with. Prints the scales. Returns 0 after printing an error. */
int sixway_albedo_scales(const SixwayExport* export, const int* frames, int count, SixwayLight* light);

/* Per-frame measurements for the bake's report. */
typedef struct SixwayFrameReport {
	double k;               /* extinction per unit of density and metre */
	double error[3];        /* per angle (side-lit, front-lit, backlit): sum |L - light| / sum L over pixels with
							 * alpha above 0.05; -1 if the camera has too little smoke to check */
	double colour_error[3]; /* per angle: mean red and blue error relative to the luminance, where the fire is weak */
	double alpha_match;     /* correlation of the VDB's opacity with the front camera's alpha */
	int    edge;            /* 1 if smoke touches the edge of a picture */
} SixwayFrameReport;

/* Grid of one frame, and the size and coverage of the flipbook pictures. */
typedef struct SixwayGrid {
	float* density; /* n^3, index 0 at origin; sharpened in place */
	int    n;
	double voxel, origin[3];
} SixwayGrid;

typedef struct SixwayPictures {
	int    pixels; /* picture width and height */
	double half;   /* half the width covered, in metres, centred on the grid's origin */
} SixwayPictures;

/* Solves the light weights for each angle whose camera has enough smoke (other angles keep their previous weights).
 * Then writes the frame's maps as seen from the front camera (pixels^2 x MAP_CHANNELS), and `cast`, the light the
 * explosion casts on its surroundings (the fire summed over the front picture, times each pixel's area). Returns 0
 * after printing an error. With maps NULL, only solves the weights, for the first frames: returns 1 once all three
 * angles are solved, and 2 if there's too little smoke. */
int sixway_light_frame(const SixwayExport* export, const SixwayCalibration* calibration, SixwayLight* light, int frame,
					   const SixwayGrid* grid, const SixwayPictures* pictures, float* maps, double cast[3],
					   SixwayFrameReport* report);

/* Rotates a grid from world axes to six-way axes: out[x][z][n-1-y] = in[x][y][z]. With 3 channels, the vector
 * components are rotated too, to (x, z, -y). The origin becomes (x, z, -(y + (n - 1) voxel)). */
void sixway_turn_to_view(const float* in, int n, int channels, float* out);

/* ---- Motion (sixway_motion.c) ---- */

/* Per-frame data the bake keeps after making the maps. */
typedef struct SixwayFrame {
	int    number;
	double cast[3];   /* light cast by the explosion */
	double time;      /* simulation time, in seconds */
	float* test;      /* pixels^2 x 2: luminance under test lights, and alpha, for fitting the velocity scale */
	float* velocity;  /* pixels^2 x 2: front-view velocity, in pixels per simulated second (x right,
					   * y down) */
	float* flow;      /* pixels^2 x 2: motion to the next stored frame, in pixels */
	float* fire;      /* fire over the frame's crop, RGB, or NULL without a crop */
	double fire_peak; /* brightest fire luminance */
} SixwayFrame;

/* Computes the front-view velocity from the velocity grid (3 floats per voxel) and the density grid, both already
 * rotated to six-way axes. k is the extinction. */
void sixway_front_velocity(const SixwayGrid* view_density, const float* view_velocity, double k, const SixwayPictures* pictures,
						   float* out);

/* Builds the frame's test image (SixwayFrame.test) from its maps. */
void sixway_test_image(const float* maps, int pixels, float* out);

/* Finds the velocity scale that best rebuilds frames from their neighbours, over the first fifth of the explosion,
 * where it moves most. Prints each scale tried. */
double sixway_fit_velocity_scale(const SixwayFrame* frames, int count, int pixels);

/* Largest motion over one step, as a fraction of the picture width. Flows are stored over this range. */
#define FLOW_RANGE 0.25

/* Picks the frames to keep for --max-error and marks them in keep[]. Keeps the first frame, then repeatedly the
 * farthest next frame (at most 12 later) such that every frame in between is rebuilt from the two within max_error,
 * and the motion stays within the flows' range. Returns the number kept. With `print`, prints each kept frame. */
int sixway_pick_frames(const SixwayFrame* frames, int count, double scale, double max_error, int pixels, uint8_t* keep, int print);

/* Computes each kept frame's flow to the next: the mean of their velocities, times the time between them, times
 * scale. */
void sixway_make_flows(SixwayFrame* frames, int count, double scale, int pixels);

/* ---- Pages (sixway_pages.c) ---- */

/* Textures: MAPS maps with LEVELS mip levels each, and the flows with one level. */
#define LEVELS 4
#define MAPS 5
enum { MAP_RESPONSES_A, MAP_RESPONSES_B, MAP_FIRE_PAGES, MAP_COLOUR, MAP_DEPTH };
/* Crops start and end on multiples of this, so every mip level starts and ends on 4 x 4 blocks. */
#define CROP_ALIGN 32
/* Flows are a quarter of the maps' size. */
#define FLOW_DIVISOR 4
/* Size in pixels of the square cells drawn for each frame step. */
#define CELL 16
/* Fire below this fraction of the explosion's brightest fire isn't stored, since it doesn't show. */
#define FIRE_VISIBLE 1e-4

/* Crop of a frame's picture, its compressed levels, and its place in the pages. */
typedef struct Crop {
	int      x, y, width, height;  /* in picture pixels */
	int      page, page_x, page_y; /* position in the pages; page -1 if not placed */
	uint8_t* blocks[MAPS][LEVELS]; /* compressed levels of each map */
} Crop;

/* Crops the frame around its smoke and fire, and compresses the crop. Returns 0 if there's nothing to show. `half` is
 * half the width the pictures cover, in metres. */
int sixway_crop_frame(const float* maps, int pixels, double half, Crop* crop);

/* Returns the frame's fire over its crop (malloc'd, RGB per pixel), and its brightest luminance. */
float* sixway_crop_fire(const float* maps, int pixels, const Crop* crop, double* peak);

/* Crops the fire brighter than `threshold` into its own crop, and compresses it. Returns 0 if there's no such fire. */
int sixway_crop_fire_pages(const float* fire, const Crop* crop, int pixels, double threshold, Crop* out);

/* Crops and compresses the flow from a frame to the next, over both frames' crops, at a quarter of the size. */
void sixway_crop_flow(const float* flow, const Crop* a, const Crop* b, int pixels, Crop* out);

/* Finds the cells each frame step must draw: those where either frame has smoke or fire as it moves along the flow
 * during the step. Merges them into rectangles (x0, y0, x1, y1 in cells, ends excluded, 4 bytes each). Stores each
 * frame's first rectangle and rectangle count in first[] and count[]. Returns the malloc'd rectangles, and their
 * number in *total. */
uint8_t* sixway_step_cells(const SixwayFrame* frames, const Crop* crops, int count, int pixels, double fire_threshold,
						   int* first, int* rectangles, int* total);

/* Page size, and the number of pages of each kind. */
typedef struct Pages {
	int size, maps, fire, flows;
} Pages;

/* Picks the page size that uses the least GPU memory, and places the crops, fire crops and flows. */
Pages sixway_place_pages(Crop* crops, Crop* fires, Crop* flows, int count, int pixels);

/* Returns the GPU memory the pages use, including tile padding on the worst-case GPU. */
double sixway_pages_padded_bytes(const Pages* pages);

/* Writes the textures OUT_DIR/NAME_<map>.ktx2, and adds their GPU size and file size to the totals. Returns 0 after
 * printing an error. */
int sixway_write_pages(const char* out_dir, const char* name, const Pages* pages, const Crop* crops, const Crop* fires,
					   const Crop* flows, int count, size_t* gpu_bytes, size_t* file_bytes);

void sixway_free_crop(Crop* crop);

#endif
