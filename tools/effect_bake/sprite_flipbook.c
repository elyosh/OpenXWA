/*
 * Sprite flipbooks (sprite_flipbook.h): the pictures' crops, the frames to keep, the flows between them, and
 * the files.
 */
#include "sprite_flipbook.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bc5_codec.h"
#include "bc7_codec.h"
#include "ktx2_writer.h"
#include "optical_flow.h"
#include "srgb8.h"
#include "tool_text.h"
#include "tool_threads.h"

static const double LUMINANCE[3] = { 0.2126, 0.7152, 0.0722 };

int sprite_canvas_side(int side) { return (side + CROP_ALIGN - 1) / CROP_ALIGN * CROP_ALIGN; }

static int compare_floats(const void* a, const void* b) {
	const float x = *(const float*)a, y = *(const float*)b;
	return (x > y) - (x < y);
}

double sprite_brightness_peak(float* const* pictures, int count, size_t pixels) {
	float* lit = malloc(pixels * sizeof *lit);
	double peak = 0;
	for (int i = 0; lit && i < count; ++i) {
		size_t found = 0;
		const float* o = pictures[i];
		for (size_t p = 0; p < pixels; ++p) {
			const float v = fmaxf(fmaxf(o[p * 4], o[p * 4 + 1]), o[p * 4 + 2]);
			if (v > 1e-4f)
				lit[found++] = v;
		}
		if (!found)
			continue;
		qsort(lit, found, sizeof *lit, compare_floats);
		peak = fmax(peak, lit[(size_t)(0.999 * (double)(found - 1))]);
	}
	free(lit);
	return peak;
}

/* ---- Each picture: its test picture, its crop and its flow input ---- */

/* Scales a sw×sh picture of floats to dw×dh, no larger, by averaging the pixels each new pixel covers. */
static void shrink(const float* src, int sw, int sh, float* dst, int dw, int dh) {
	const double sx = (double)sw / dw, sy = (double)sh / dh;
	float* rows = malloc(sizeof(float) * (size_t)dw * sh);
	for (int y = 0; y < sh; ++y)
		for (int x = 0; x < dw; ++x) {
			const double x0 = x * sx, x1 = x0 + sx;
			double sum = 0.0;
			for (int k = (int)x0; k < sw && k < x1; ++k)
				sum += src[(size_t)y * sw + k] * (fmin(x1, k + 1.0) - fmax(x0, (double)k));
			rows[(size_t)y * dw + x] = (float)(sum / sx);
		}
	for (int y = 0; y < dh; ++y) {
		const double y0 = y * sy, y1 = y0 + sy;
		for (int x = 0; x < dw; ++x) {
			double sum = 0.0;
			for (int k = (int)y0; k < sh && k < y1; ++k)
				sum += rows[(size_t)k * dw + x] * (fmin(y1, k + 1.0) - fmax(y0, (double)k));
			dst[(size_t)y * dw + x] = (float)(sum / sy);
		}
	}
	free(rows);
}

/* What the bake keeps of each picture. */
typedef struct Frame {
	float* test; /* canvas × 2: the luminance and the opacity, for --max-error */
	float* luma; /* flow size: the luma of the picture as stored, 0 to 255 */
	Crop crop;
} Frame;

/* The bake's sizes and pictures. */
typedef struct Sprite {
	const SpriteBake* bake;
	int cw, ch; /* the canvas */
	int fw, fh; /* the size of the flows' input */
	Frame* frames;
} Sprite;

/* Makes picture i's test picture and flow input, and crops it to the pixels that show something once stored.
 */
static void prepare_frame(void* context, int i, int thread) {
	(void)thread;
	const Sprite* s = context;
	Frame* frame = &s->frames[i];
	const float* picture = s->bake->pictures[i];
	const size_t pixels = (size_t)s->cw * s->ch;
	float* luma = malloc(sizeof(float) * pixels);
	frame->test = malloc(sizeof(float) * pixels * 2);
	frame->luma = malloc(sizeof(float) * (size_t)s->fw * s->fh);
	/* the luminance as the game shows it, the stored colour times the brightness, so that faint but bright
	 * HDR smoke counts as much as it shows */
	const double brightness = s->bake->brightness > 0 ? s->bake->brightness : 1.0;
	int x0 = s->cw, y0 = s->ch, x1 = -1, y1 = -1;
	for (int y = 0; y < s->ch; ++y)
		for (int x = 0; x < s->cw; ++x) {
			const size_t p = (size_t)y * s->cw + x;
			const float* rgba = picture + p * 4;
			uint8_t c[3] = { linear_to_srgb8(rgba[0]), linear_to_srgb8(rgba[1]), linear_to_srgb8(rgba[2]) };
			const int shows = c[0] || c[1] || c[2] || byte_of_unit(rgba[3]);
			luma[p] = (float)(c[0] * LUMINANCE[0] + c[1] * LUMINANCE[1] + c[2] * LUMINANCE[2]);
			frame->test[p * 2] =
				(float)((rgba[0] * LUMINANCE[0] + rgba[1] * LUMINANCE[1] + rgba[2] * LUMINANCE[2]) *
						brightness);
			frame->test[p * 2 + 1] = rgba[3];
			if (shows)
				x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1, y0 = y < y0 ? y : y0, y1 = y > y1 ? y : y1;
		}
	memset(&frame->crop, 0, sizeof frame->crop);
	if (x1 >= 0)
		flipbook_align_crop(x0, y0, x1, y1, s->cw, s->ch, &frame->crop);
	shrink(luma, s->cw, s->ch, frame->luma, s->fw, s->fh);
	free(luma);
}

/* ---- Flows ---- */

/* Computes the flow from picture a to picture b at the flow size, in its pixels, with the consistency check.
 * Both pictures are stretched by the same factor so that the brighter reaches 255: fading pictures get dark,
 * and the flow needs contrast to follow. Leaves the flow at zero if it can't be computed. */
static void small_flow(const Sprite* s, int a, int b, float* flow) {
	const size_t n = (size_t)s->fw * s->fh;
	uint8_t* a8 = malloc(n * 2);
	uint8_t* b8 = a8 + n;
	float* back = malloc(sizeof(float) * n * 2);
	const float *la = s->frames[a].luma, *lb = s->frames[b].luma;
	float top = 1.0f;
	for (size_t p = 0; p < n; ++p)
		top = fmaxf(top, fmaxf(la[p], lb[p]));
	const float scale = 255.0f / top;
	for (size_t p = 0; p < n; ++p) {
		a8[p] = (uint8_t)fminf(lrintf(la[p] * scale), 255.0f);
		b8[p] = (uint8_t)fminf(lrintf(lb[p] * scale), 255.0f);
	}
	if (!optical_flow_compute(a8, b8, s->fw, s->fh, flow) ||
		!optical_flow_compute(b8, a8, s->fw, s->fh, back) ||
		!optical_flow_check_consistency(flow, back, s->fw, s->fh))
		memset(flow, 0, sizeof(float) * n * 2);
	free(a8), free(back);
}

/* Scales a flow at the flow size up to the canvas, in canvas pixels. */
static void flow_on_canvas(const Sprite* s, const float* small, float* flow) {
	const float sx = (float)s->cw / s->fw, sy = (float)s->ch / s->fh;
	for (int y = 0; y < s->ch; ++y) {
		const float fy = fminf(fmaxf((y + 0.5f) / sy - 0.5f, 0.0f), s->fh - 1.0f);
		const int y0 = (int)fy, y1 = y0 + 1 < s->fh ? y0 + 1 : y0;
		const float ty = fy - y0;
		for (int x = 0; x < s->cw; ++x) {
			const float fx = fminf(fmaxf((x + 0.5f) / sx - 0.5f, 0.0f), s->fw - 1.0f);
			const int x0 = (int)fx, x1 = x0 + 1 < s->fw ? x0 + 1 : x0;
			const float tx = fx - x0;
			for (int e = 0; e < 2; ++e) {
				const float top = small[((size_t)y0 * s->fw + x0) * 2 + e] * (1 - tx) +
								  small[((size_t)y0 * s->fw + x1) * 2 + e] * tx;
				const float bottom = small[((size_t)y1 * s->fw + x0) * 2 + e] * (1 - tx) +
									 small[((size_t)y1 * s->fw + x1) * 2 + e] * tx;
				flow[((size_t)y * s->cw + x) * 2 + e] = (top * (1 - ty) + bottom * ty) * (e ? sy : sx);
			}
		}
	}
}

/* The flow of a gap that --max-error tries, computed directly between its two pictures. */
static void gap_flow(void* context, int from, int to, float* flow) {
	const Sprite* s = context;
	float* small = malloc(sizeof(float) * (size_t)s->fw * s->fh * 2);
	small_flow(s, from, to, small);
	flow_on_canvas(s, small, flow);
	free(small);
}

/* The flows from each kept picture to the next, at the flow size. */
typedef struct KeptFlows {
	const Sprite* s;
	const int* kept;
	float** small;
} KeptFlows;

static void kept_flow(void* context, int i, int thread) {
	(void)thread;
	const KeptFlows* job = context;
	job->small[i] = malloc(sizeof(float) * (size_t)job->s->fw * job->s->fh * 2);
	small_flow(job->s, job->kept[i], job->kept[i + 1], job->small[i]);
}

/* Adds a flow crop's texels to the report: the largest motion, and how many texels are beyond the range. */
static void measure_flow(const float* flow, int width, const Crop* crop, double range, double* largest,
						 size_t* clamped, size_t* texels) {
	for (int y = 0; y < crop->height; ++y)
		for (int x = 0; x < crop->width; ++x) {
			double motion[2] = { 0, 0 };
			for (int dy = 0; dy < FLOW_DIVISOR; ++dy)
				for (int dx = 0; dx < FLOW_DIVISOR; ++dx) {
					const size_t q = ((size_t)((crop->y + y) * FLOW_DIVISOR + dy) * width +
									  (crop->x + x) * FLOW_DIVISOR + dx) *
									 2;
					motion[0] += flow[q], motion[1] += flow[q + 1];
				}
			const double m = fmax(fabs(motion[0]), fabs(motion[1])) / (FLOW_DIVISOR * FLOW_DIVISOR);
			*largest = fmax(*largest, m);
			*clamped += m > range;
			++*texels;
		}
}

/* ---- Colour ---- */

/* Halves a picture of 4 floats per pixel by averaging each 2 x 2 pixels. */
static void halve(const float* in, int width, int height, float* out) {
	for (int y = 0; y < height / 2; ++y)
		for (int x = 0; x < width / 2; ++x)
			for (int c = 0; c < 4; ++c) {
				const float* a = in + ((size_t)(2 * y) * width + 2 * x) * 4 + c;
				out[((size_t)y * (width / 2) + x) * 4 + c] =
					0.25f * (a[0] + a[4] + a[(size_t)width * 4] + a[(size_t)width * 4 + 4]);
			}
}

/* Compresses a crop of the picture into its LEVELS mip levels, each made from the linear colour of the one
 * above. */
static void compress_colour(const float* picture, int cw, Crop* crop) {
	int width = crop->width, height = crop->height;
	float* level = malloc(sizeof(float) * (size_t)width * height * 4);
	for (int y = 0; y < height; ++y)
		memcpy(level + (size_t)y * width * 4, picture + ((size_t)(crop->y + y) * cw + crop->x) * 4,
			   sizeof(float) * (size_t)width * 4);
	for (int l = 0; l < LEVELS; ++l) {
		uint8_t* rgba = malloc((size_t)width * height * 4);
		for (size_t p = 0; p < (size_t)width * height; ++p) {
			for (int c = 0; c < 3; ++c)
				rgba[p * 4 + c] = linear_to_srgb8(level[p * 4 + c]);
			rgba[p * 4 + 3] = byte_of_unit(level[p * 4 + 3]);
		}
		const size_t bytes = bc7_codec_image_size(width, height);
		crop->blocks[0][l] = malloc(bytes);
		bc7_codec_encode_image(crop->blocks[0][l], bytes, rgba, width, height, BC7_QUALITY_MED);
		free(rgba);
		if (l + 1 == LEVELS)
			break;
		float* halved = malloc(sizeof(float) * (size_t)(width / 2) * (height / 2) * 4);
		halve(level, width, height, halved);
		free(level);
		level = halved, width /= 2, height /= 2;
	}
	free(level);
}

/* ---- Files ---- */

/* Writes a texture array of `kind`'s pages: BC7 sRGB premultiplied colour, or BC5 flows. Adds its GPU size
 * and file size to the totals. Returns 0 after printing an error. */
static int write_pages(const char* path, const CropPages* kind, int count, int size, int flows,
					   size_t* gpu_bytes, size_t* file_bytes) {
	uint8_t empty[16], block[64];
	for (int p = 0; p < 16; ++p) {
		block[p * 4] = block[p * 4 + 1] = flows ? 128 : 0;
		block[p * 4 + 2] = 0;
		block[p * 4 + 3] = flows ? 255 : 0;
	}
	if (flows)
		bc5_codec_encode_block_from_rgba(empty, block);
	else
		bc7_codec_encode_block(empty, block, BC7_QUALITY_MED);
	const int side = size / kind->divisor;
	Ktx2WriteLevel written[LEVELS];
	uint8_t* data[LEVELS];
	for (int level = 0; level < kind->levels; ++level) {
		size_t bytes = 0;
		data[level] =
			flipbook_page_level(kind->crops, count, 0, kind->pages, side >> level, level, empty, &bytes);
		written[level] = (Ktx2WriteLevel) { side >> level, side >> level, data[level], bytes };
		*gpu_bytes += bytes;
	}
	const int ok = flows ? write_ktx2_bc5_levels(path, 1, kind->pages, written, kind->levels, true)
						 : write_ktx2_bc7_levels(path, 1, kind->pages, written, kind->levels, KTX2_TF_SRGB,
												 true, KTX2_ALPHA_PREMULTIPLIED);
	for (int level = 0; level < kind->levels; ++level)
		free(data[level]);
	if (!ok) {
		fprintf(stderr, "%s: can't be written\n", path);
		return 0;
	}
	size_t file_size = 0;
	free(read_file(path, &file_size));
	*file_bytes += file_size;
	return 1;
}

/* Writes BASE.yaml. */
static int write_yaml(const Sprite* s, const int* kept, int count, const Crop* colours, const Crop* flows,
					  int size, const CropPages* kinds, int has_flows) {
	const SpriteBake* bake = s->bake;
	char path[1200];
	snprintf(path, sizeof path, "%s/%s.yaml", bake->out_dir, bake->base);
	FILE* yaml = fopen(path, "w");
	if (!yaml) {
		fprintf(stderr, "%s: can't be written\n", path);
		return 0;
	}
	fprintf(yaml, "# %s\n", bake->comment);
	fprintf(yaml, "kind: sprite\n");
	fprintf(yaml, "pixels: [%d, %d]  # picture width and height\n", bake->width, bake->height);
	fprintf(yaml, "duration_s: %.9g  # playback duration in seconds, up to the end of the last frame\n",
			bake->duration);
	if (bake->brightness > 0)
		fprintf(yaml, "brightness: %.9g  # the colour is stored divided by this\n", bake->brightness);
	fprintf(yaml, "pages: {size: %d, count: %d, levels: %d}\n", size, kinds[0].pages, LEVELS);
	if (has_flows)
		fprintf(yaml,
				"flow_pages: {size: %d, count: %d, range: %g}  # motion is stored divided by range times the "
				"picture width\n",
				size / FLOW_DIVISOR, kinds[1].pages, FLOW_RANGE);
	fprintf(yaml, "maps: {colour: %s.ktx2", bake->base);
	if (has_flows)
		fprintf(yaml, ", flow: %s_flow.ktx2", bake->base);
	fprintf(yaml, "}\n");
	fprintf(yaml, "frames:  # per frame: time in seconds from the start; page, rectangle in the page (x, y, "
				  "width, height)\n"
				  "  # and position in the picture; flow to the next frame: page, rectangle and position, at "
				  "a quarter of\n"
				  "  # the size\n");
	for (int i = 0; i < count; ++i) {
		fprintf(yaml, "  - {time: %.9g", bake->times[kept[i]]);
		flipbook_write_crop(yaml, "", &colours[i]);
		if (has_flows && flows[i].width)
			flipbook_write_crop(yaml, "flow_", &flows[i]);
		fprintf(yaml, "}\n");
	}
	if (fclose(yaml) != 0) {
		fprintf(stderr, "%s: can't be written\n", path);
		return 0;
	}
	return 1;
}

/* ---- The bake ---- */

/* Picks the pictures to keep for --max-error, after printing how many each error from 0.01 to 0.12 would
 * keep. Writes their indices to kept[] and returns their number. */
static int choose_frames(const Sprite* s, int* kept) {
	static const double tries[] = { 0.01, 0.02, 0.03, 0.05, 0.08, 0.12 };
	const SpriteBake* bake = s->bake;
	FlipbookFrame* shared = malloc(sizeof(FlipbookFrame) * (size_t)bake->count);
	uint8_t* keep = malloc((size_t)bake->count);
	for (int i = 0; i < bake->count; ++i)
		shared[i] = (FlipbookFrame) { bake->times[i], s->frames[i].test };
	double* errors =
		flipbook_gap_errors(shared, bake->count, gap_flow, (void*)s, s->cw, s->ch, FLOW_RANGE * bake->width);
	for (size_t t = 0; t < sizeof tries / sizeof tries[0]; ++t)
		printf("FRAMES kept with --max-error %g: %d of %d\n", tries[t],
			   flipbook_pick_frames(errors, bake->numbers, bake->count, tries[t], keep, 0), bake->count);
	flipbook_pick_frames(errors, bake->numbers, bake->count, bake->max_error, keep, 1);
	int count = 0;
	for (int i = 0; i < bake->count; ++i)
		if (keep[i])
			kept[count++] = i;
	free(errors), free(keep), free(shared);
	return count;
}

int sprite_flipbook_write(const SpriteBake* bake, StepTimes* steps) {
	Sprite s = { bake, sprite_canvas_side(bake->width), sprite_canvas_side(bake->height), 0, 0, NULL };
	/* the flows' input: the canvas scaled to FLOW_SIDE on its longer side, or as it is when smaller */
	const int longer = s.cw > s.ch ? s.cw : s.ch;
	const double scale = longer > FLOW_SIDE ? (double)FLOW_SIDE / longer : 1.0;
	s.fw = (int)lround(s.cw * scale), s.fh = (int)lround(s.ch * scale);
	s.fw = s.fw < 8 ? 8 : s.fw, s.fh = s.fh < 8 ? 8 : s.fh;
	s.frames = calloc((size_t)bake->count, sizeof(Frame));
	parallel_for(bake->count, prepare_frame, &s);
	flipbook_step_end(steps, "crops");

	int* kept = malloc(sizeof(int) * (size_t)bake->count);
	int count = bake->count;
	for (int i = 0; i < count; ++i)
		kept[i] = i;
	if (bake->max_error > 0 && bake->count > 2) {
		count = choose_frames(&s, kept);
		flipbook_step_end(steps, "frame choice");
	}
	printf("FRAMES %d of %d kept\n", count, bake->count);

	/* the flows between the kept pictures, computed on all threads, then cropped */
	const int has_flows = count > 1;
	const double range = FLOW_RANGE * bake->width;
	Crop* colours = calloc((size_t)count, sizeof(Crop));
	Crop* flows = calloc((size_t)count, sizeof(Crop));
	for (int i = 0; i < count; ++i)
		colours[i] = s.frames[kept[i]].crop;
	if (has_flows) {
		float** small = calloc((size_t)count, sizeof(float*));
		KeptFlows job = { &s, kept, small };
		parallel_for(count - 1, kept_flow, &job);
		float* flow = malloc(sizeof(float) * (size_t)s.cw * s.ch * 2);
		double largest = 0;
		size_t clamped = 0, texels = 0;
		for (int i = 0; i + 1 < count; ++i) {
			flow_on_canvas(&s, small[i], flow);
			flipbook_crop_flow(flow, &colours[i], &colours[i + 1], s.cw, range, &flows[i]);
			measure_flow(flow, s.cw, &flows[i], range, &largest, &clamped, &texels);
			free(small[i]);
		}
		free(flow), free(small);
		printf("FLOW largest motion %.1f pixels, %.0f%% of the range; %.2f%% of the flow texels beyond the "
			   "range, clamped\n",
			   largest, 100.0 * largest / range, texels ? 100.0 * (double)clamped / (double)texels : 0.0);
		flipbook_step_end(steps, "flows");
	}

	/* the colour crops, compressed one after the other: the BC7 encoder runs on all threads */
	bc7_codec_init();
	int shown = 0;
	for (int i = 0; i < count; ++i)
		if (colours[i].width) {
			compress_colour(bake->pictures[kept[i]], s.cw, &colours[i]);
			++shown;
		}
	int ok = 1;
	if (!shown) {
		fprintf(stderr, "every picture is empty\n");
		ok = 0;
	}
	flipbook_step_end(steps, "colour");

	CropPages kinds[2] = { { colours, 1, LEVELS, 1.0, 0 }, { flows, FLOW_DIVISOR, 1, 1.0, 0 } };
	size_t gpu_bytes = 0, file_bytes = 0;
	int size = 0;
	if (ok) {
		size = flipbook_place_pages(kinds, has_flows ? 2 : 1, count, longer);
		char path[1200];
		snprintf(path, sizeof path, "%s/%s.ktx2", bake->out_dir, bake->base);
		ok = write_pages(path, &kinds[0], count, size, 0, &gpu_bytes, &file_bytes);
		if (ok && has_flows) {
			snprintf(path, sizeof path, "%s/%s_flow.ktx2", bake->out_dir, bake->base);
			ok = write_pages(path, &kinds[1], count, size, 1, &gpu_bytes, &file_bytes);
		}
		ok = ok && write_yaml(&s, kept, count, colours, flows, size, kinds, has_flows);
	}
	if (ok) {
		printf("PAGES %d pages of %d pixels", kinds[0].pages, size);
		if (has_flows)
			printf(", %d flow pages of %d", kinds[1].pages, size / FLOW_DIVISOR);
		printf(": %.1f MB on the GPU, %.1f MB of files\n", gpu_bytes / 1e6, file_bytes / 1e6);
		flipbook_step_end(steps, "pages and files");
	}
	for (int i = 0; i < count; ++i)
		flipbook_free_crop(&colours[i]), flipbook_free_crop(&flows[i]);
	for (int i = 0; i < bake->count; ++i)
		free(s.frames[i].test), free(s.frames[i].luma);
	free(colours), free(flows), free(kept), free(s.frames);
	return ok;
}
