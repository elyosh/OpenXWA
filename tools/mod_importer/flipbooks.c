/* The importer's sprite flipbooks (flipbooks.h). */
#include "stock_symbols.h"

#include "flipbooks.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sprite_flipbook.h"
#include "tool_log.h"
#include "tool_threads.h"
#include "xwa/assets/object_type_info.h"
#include "xwa_remaster/effect_types.h"

int ImportFlipbooks_OnlyEffectsShow(int group) {
	int found = 0;
	for (int type = 1; type < OBJ_Count; ++type) {
		if (g_objectTypes[type].textureGroup != group)
			continue;
		if (!XwaEffectTypes_OnlyEffectsShow(type))
			return 0;
		found = 1;
	}
	return found;
}

/* ---- Baking ---- */

/* The writer's report, kept for the flipbook's log line: how many pictures
 * it kept, and its pages. */
typedef struct BakeReport {
	const char* name;
	int kept;
	char pages[256];
} BakeReport;

static void bake_report(void* context, int error, const char* line) {
	BakeReport* report = (BakeReport*)context;
	int kept, count;
	if (error)
		ToolLog_Write(TOOL_LOG_ERROR, "flipbook %s: %s", report->name, line);
	else if (sscanf(line, "FRAMES %d of %d kept", &kept, &count) == 2)
		report->kept = kept;
	else if (strncmp(line, "PAGES ", 6) == 0)
		snprintf(report->pages, sizeof report->pages, "%s", line + 6);
}

int ImportFlipbooks_Bake(const char* dir, const char* name, const char* comment,
						 const ImportFlipbookPicture* pictures, int count, int threads) {
	const double start = now_s();
	int width = 1, height = 1;
	for (int i = 0; i < count; ++i) {
		width = pictures[i].to_width > width ? pictures[i].to_width : width;
		height = pictures[i].to_height > height ? pictures[i].to_height : height;
	}
	const int canvas_width = sprite_canvas_side(width);
	const size_t canvas = (size_t)canvas_width * sprite_canvas_side(height);
	float** placed = (float**)calloc((size_t)count, sizeof *placed);
	double* times = (double*)malloc((size_t)count * sizeof *times);
	int* numbers = (int*)malloc((size_t)count * sizeof *numbers);
	int ok = count > 0 && placed && times && numbers;
	for (int i = 0; ok && i < count; ++i) {
		const ImportFlipbookPicture* picture = &pictures[i];
		const size_t pixels = (size_t)picture->width * picture->height;
		float* linear = (float*)malloc(pixels * 4 * sizeof *linear);
		placed[i] = (float*)calloc(canvas * 4, sizeof *placed[i]);
		ok = linear && placed[i];
		if (ok) {
			sprite_linear_from_srgb8(picture->rgba, pixels, linear);
			sprite_place_picture(linear, picture->width, picture->height, placed[i], canvas_width,
								 (width - picture->to_width) / 2, (height - picture->to_height) / 2,
								 picture->to_width, picture->to_height);
		}
		free(linear);
		times[i] = i / IMPORT_FLIPBOOK_FPS;
		numbers[i] = i;
	}
	if (!ok)
		ToolLog_Write(TOOL_LOG_ERROR, "flipbook %s: out of memory", name);

	g_threads = threads < 1 ? 1 : threads > MAX_THREADS ? MAX_THREADS : threads;
	BakeReport report = { name, 0, "" };
	StepTimes steps = { 0 };
	steps.mark = now_s();
	const SpriteBake bake = { .out_dir = dir,
							  .base = name,
							  .comment = comment,
							  .width = width,
							  .height = height,
							  .count = count,
							  .pictures = placed,
							  .times = times,
							  .numbers = numbers,
							  .duration = count / IMPORT_FLIPBOOK_FPS,
							  .max_error = DEFAULT_MAX_ERROR,
							  .report = bake_report,
							  .report_context = &report };
	ok = ok && sprite_flipbook_write(&bake, &steps);
	if (ok)
		ToolLog_Write(TOOL_LOG_DETAIL, "flipbook %s: %d of %d pictures kept, %s, in %.1f s", name,
					  report.kept, count, report.pages, now_s() - start);
	for (int i = 0; placed && i < count; ++i)
		free(placed[i]);
	free(placed);
	free(times);
	free(numbers);
	return ok;
}
