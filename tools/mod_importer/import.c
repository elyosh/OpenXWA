#include <ctype.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <SDL3/SDL_cpuinfo.h>
#include <SDL3/SDL_error.h>
#include <SDL3/SDL_filesystem.h>
#include <SDL3/SDL_stdinc.h>
#include <SDL3/SDL_time.h>

#include "aeron/sync.h"
#include "aeron/time.h"
#include "bake_xwau.h"
#include "bake_xwau_flight.h"
#include "bcn_gpu.h"
#include "cnn.h"
#include "compute_gpu.h"
#include "effect_library.h"
#include "emissive_light.h"
#include "env_bake.h"
#include "envmap.h"
#include "envmap_gpu.h"
#include "flipbooks.h"
#include "import_internal.h"
#include "ktx2_writer.h"
#include "material_checks.h"
#include "model_conversion.h"
#include "restored_set.h"
#include "stock_tables.h"
#include "texture_restore.h"
#include "xwa_app/mod_format.h"
#include "xwau_awards.h"
#include "xwau_config.h"
#include "xwau_craft.h"
#include "xwau_cube_faces.h"
#include "xwau_flight_settings.h"
#include "xwau_game_files.h"
#include "xwau_gunner_seats.h"
#include "xwau_hangars.h"
#include "xwau_hdr_cube.h"
#include "xwau_library.h"
#include "xwau_mission_files.h"
#include "xwau_missions.h"
#include "xwau_objects.h"
#include "xwau_skyboxes.h"
#include "xwau_sound_banks.h"
#include "xwau_text.h"

#define MOD_YAML_HEADER "# Made by the OpenXWA mod importer."
/* Name of the flight art step in import_hashes.json (reuse.c). */
#define FLIGHT_ART_STEP "flight art"

/* How long the phases take, in ms, for each unit of work. They were measured
 * on the TFTC-R and XWAU2025 imports. During an import, time_left_ms adjusts
 * them to the computer's speed. The import log shows each phase's estimate
 * next to its time.
 *
 * The download costs aren't measured. They assume a speed of 6 MiB/s, which is
 * about 50 Mbit/s. The real connection can be much faster or slower, so
 * time_left_ms corrects the costs of the light packs from the speed of the
 * first ones. */
enum {
	COST_TEXTURES_MS = 63,             /* texture restoration, per MB of the OPTs to convert */
	COST_TEXTURES_REUSED_MS = 2,       /* the same when an earlier import restored the textures */
	COST_TEXTURES_DOWNLOAD_MS = 30000, /* the whole phase downloads 190 MB */
	COST_MODEL_MS = 113,               /* models phase, per model */
	COST_EFFECTS_MS = 36,              /* effects phase, per model */
	COST_LIGHT_MS = 13500,             /* emissive light phase, per cockpit or gunner seat that is baked */
	COST_LIGHT_DOWNLOAD_MS = 2250,     /* the same when the light is downloaded: a pack of 13.5 MiB */
	COST_SKYBOX_MS = 1050,             /* per line of the skybox list (one sky or overlay) */
	COST_MENU_ART_MS = 30,             /* per MB of the .dat files of Frontres */
	COST_FLIGHT_ART_MS = 7,            /* per MB of the .dat files of Resdata, flipbooks included */
	COST_CRAFT_MS = 500,               /* the whole phase */
	COST_MISSIONS_MS = 4000,           /* the whole phase */
	COST_HANGARS_MS = 500,             /* the whole phase */
	COST_INTERIOR_MS = 4100,           /* interior light phase, per bay that is baked */
	COST_INTERIOR_DOWNLOAD_MS = 1270,  /* the same when the light is downloaded: a pack of 7.6 MiB */
	COST_COPIES_MS = 1500,             /* the whole phase */
	/* Interior light phase, per model that is lit as a whole. This lights more
	 * surfaces than the bay of a hangar. The pack is about 12 MiB. */
	COST_INTERIOR_WHOLE_MS = 18000,
	COST_INTERIOR_WHOLE_DOWNLOAD_MS = 1950,
	/* Ship light phase, per model that its name doesn't leave out. The
	 * bake's rate is an estimate from bakes of single XWAU2025 models. The
	 * download's rate is for a pack of 1.1 MiB, which is also an estimate.
	 * No import has measured them since the bake covers the small models
	 * and fills the largest lightmap. */
	COST_SHIP_MS = 4200,
	COST_SHIP_DOWNLOAD_MS = 180,
};

/* XwaModImport_Remaining gives no estimate before 10 seconds. */
#define REMAINING_MIN_US 10000000u

/* A phase's time left comes from its own speed once it is 5% done and has
   run for 10 seconds. */
#define OWN_SPEED_MIN_WEIGHT 50
#define OWN_SPEED_MIN_MS 10000.0

static const char* const kPhaseNames[XWA_MOD_IMPORT_PHASE_COUNT] = {
	[XWA_MOD_IMPORT_PREPARE] = "Preparing",
	[XWA_MOD_IMPORT_TEXTURES] = "Restoring 8-bit textures",
	[XWA_MOD_IMPORT_MODELS] = "Converting models",
	[XWA_MOD_IMPORT_EFFECTS] = "Converting effects",
	[XWA_MOD_IMPORT_EMISSIVE_LIGHT] = "Baking cockpit light",
	[XWA_MOD_IMPORT_CRAFT] = "Importing craft settings",
	[XWA_MOD_IMPORT_MISSIONS] = "Importing missions",
	[XWA_MOD_IMPORT_SKYBOXES] = "Converting skyboxes",
	[XWA_MOD_IMPORT_HANGARS] = "Importing hangars",
	[XWA_MOD_IMPORT_INTERIOR_LIGHT] = "Baking interior light",
	[XWA_MOD_IMPORT_SHIP_LIGHT] = "Baking ship light",
	[XWA_MOD_IMPORT_FRONTEND] = "Converting menu art",
	[XWA_MOD_IMPORT_FLIGHT] = "Converting flight art",
	[XWA_MOD_IMPORT_COPIES] = "Copying files",
	[XWA_MOD_IMPORT_FINISH] = "Finishing",
};

const char* XwaModImport_PhaseName(XwaModImportPhase phase) {
	return phase >= 0 && phase < XWA_MOD_IMPORT_PHASE_COUNT ? kPhaseNames[phase] : "";
}

/* The phases are in groups by what sets their speed. How fast a phase runs
 * compared to its cost predicts the same for the other phases of its group,
 * and not for the phases of another group.
 * - PACE_CPU: the phases that run on the CPU.
 * - PACE_LIGHT: the three light phases. Their speed is the connection's when
 *   the light is downloaded, and the GPU's when it is baked.
 * - PACE_NONE: the texture restoration. It downloads corrections or runs the
 *   network on the GPU, and is the only phase that does this work. */
enum { PACE_NONE = -1, PACE_CPU, PACE_LIGHT, PACE_COUNT };

static int phase_pace(int phase) {
	if (phase == XWA_MOD_IMPORT_TEXTURES)
		return PACE_NONE;
	if (phase == XWA_MOD_IMPORT_EMISSIVE_LIGHT || phase == XWA_MOD_IMPORT_INTERIOR_LIGHT ||
		phase == XWA_MOD_IMPORT_SHIP_LIGHT)
		return PACE_LIGHT;
	return PACE_CPU;
}

/* Returns the estimated time left, in ms, from the time since the import
 * started, or -1 before the costs are set. The costs of the phases still to
 * come are scaled by how fast the phases of their group ran so far compared
 * to their costs (phase_pace). So the first downloads of the cockpit light
 * also correct the cost of the interior light. Once the current phase is far
 * enough along, it uses its own speed. */
static double time_left_ms(XwaModImportProgress* progress, double elapsed_ms) {
	const int phase = Aeron_AtomicLoad(&progress->phase);
	double spent = elapsed_ms;
	double measured[PACE_COUNT] = { 0.0 }, estimated[PACE_COUNT] = { 0.0 };
	bool costs = false;
	for (int i = 0; i < XWA_MOD_IMPORT_PHASE_COUNT; ++i)
		costs |= Aeron_AtomicLoad(&progress->phase_cost[i]) > 0;
	/* The costs stay 0 until estimate_costs sets them, just before the first
	   slow phase. */
	if (!costs)
		return -1.0;
	for (int i = 0; i < phase; ++i) {
		const int ms = Aeron_AtomicLoad(&progress->phase_ms[i]);
		const int cost = Aeron_AtomicLoad(&progress->phase_cost[i]);
		const int pace = phase_pace(i);
		spent -= ms;
		if (pace != PACE_NONE && cost > 0) {
			measured[pace] += ms;
			estimated[pace] += cost;
		}
	}
	/* `spent` is the time in the current phase. */
	spent = spent > 0.0 ? spent : 0.0;
	const int weight = Aeron_AtomicLoad(&progress->weight);
	const double cost = Aeron_AtomicLoad(&progress->phase_cost[phase]);
	const double fraction = weight / 1000.0;
	const bool own_speed = weight >= OWN_SPEED_MIN_WEIGHT && spent >= OWN_SPEED_MIN_MS;
	const int pace = phase_pace(phase);
	if (own_speed && pace != PACE_NONE && cost > 0.0) {
		measured[pace] += spent;
		estimated[pace] += cost * fraction;
	}
	/* Before any phase of a group is measured, its costs are taken as they
	   are. */
	double scale[PACE_COUNT];
	for (int i = 0; i < PACE_COUNT; ++i)
		scale[i] = estimated[i] > 0.0 ? measured[i] / estimated[i] : 1.0;
	double left = own_speed ? spent * (1.0 - fraction) / fraction
							: cost * (1.0 - fraction) * (pace != PACE_NONE ? scale[pace] : 1.0);
	for (int i = phase + 1; i < XWA_MOD_IMPORT_PHASE_COUNT; ++i) {
		const int next = phase_pace(i);
		left += Aeron_AtomicLoad(&progress->phase_cost[i]) * (next != PACE_NONE ? scale[next] : 1.0);
	}
	return left;
}

int XwaModImport_Overall(XwaModImportProgress* progress, uint64_t elapsed_us) {
	if (Aeron_AtomicLoad(&progress->finished))
		return 1000;
	const double elapsed_ms = elapsed_us / 1000.0;
	const double left = time_left_ms(progress, elapsed_ms);
	int overall =
		left >= 0.0 && elapsed_ms + left > 0.0 ? (int)(1000.0 * elapsed_ms / (elapsed_ms + left)) : 0;
	/* When the estimate grows, the bar waits instead of going back. */
	if (overall < progress->overall_shown)
		overall = progress->overall_shown;
	progress->overall_shown = overall;
	return overall;
}

long long XwaModImport_Remaining(XwaModImportProgress* progress, uint64_t elapsed_us) {
	if (Aeron_AtomicLoad(&progress->finished))
		return 0;
	/* Early on, a few seconds of work give a poor estimate. */
	if (elapsed_us < REMAINING_MIN_US)
		return -1;
	const double left = time_left_ms(progress, elapsed_us / 1000.0);
	return left >= 0.0 ? (long long)(left * 1000.0) : -1;
}

/* ---- Shared helpers ----------------------------------------------------- */

bool Import_Cancelled(ImportContext* ctx) { return Aeron_AtomicLoad(&ctx->progress->cancel) != 0; }

bool Import_ShouldStop(ImportContext* ctx) {
	return Import_Cancelled(ctx) || Aeron_AtomicLoad(&ctx->progress->failures) != 0 || ReportFatalMessage();
}

static void end_phase(ImportContext* ctx) {
	const int phase = Aeron_AtomicLoad(&ctx->progress->phase);
	const uint64_t now = Aeron_NowUs();
	Aeron_AtomicAdd(&ctx->progress->phase_ms[phase], (int)((now - ctx->phase_start) / 1000));
	ctx->phase_start = now;
}

void Import_BeginPhase(ImportContext* ctx, XwaModImportPhase phase, int total) {
	end_phase(ctx);
	Aeron_AtomicStore(&ctx->progress->done, 0);
	Aeron_AtomicStore(&ctx->progress->total, total);
	Aeron_AtomicStore(&ctx->progress->weight, 0);
	Aeron_AtomicStore(&ctx->progress->phase, phase);
	ToolLog_Write(TOOL_LOG_INFO, "== %s", kPhaseNames[phase]);
}

void Import_Advance(ImportContext* ctx, int items, int weight) {
	const int done = Aeron_AtomicAdd(&ctx->progress->done, items) + items;
	const int total = Aeron_AtomicLoad(&ctx->progress->total);
	if (weight < 0)
		weight = total > 0 ? (int)((long long)done * 1000 / total) : 0;
	Aeron_AtomicStore(&ctx->progress->weight, weight < 1000 ? weight : 1000);
}

static void list_failed(ImportContext* ctx, const char* format, va_list args) {
	XwaModImportProgress* progress = ctx->progress;
	char text[1024];
	vsnprintf(text, sizeof text, format, args);
	char* copy = StrDup(text);
	char** grown = copy ? realloc(progress->failed, (progress->failed_count + 1) * sizeof *grown) : NULL;
	if (!grown) {
		free(copy);
		return;
	}
	progress->failed = grown;
	progress->failed[progress->failed_count++] = copy;
}

void Import_Failed(ImportContext* ctx, const char* format, ...) {
	va_list args;
	va_start(args, format);
	ToolLog_WriteV(TOOL_LOG_ERROR, format, args);
	va_end(args);
	va_start(args, format);
	list_failed(ctx, format, args);
	va_end(args);
	Aeron_AtomicAdd(&ctx->progress->failures, 1);
}

void Import_ListFailed(ImportContext* ctx, const char* format, ...) {
	va_list args;
	va_start(args, format);
	list_failed(ctx, format, args);
	va_end(args);
}

bool Import_CopyFile(const char* from, const char* to) {
	FILE* in = fopen(from, "rb");
	FILE* out = in ? fopen(to, "wb") : NULL;
	bool ok = out != NULL;
	enum { CHUNK = 1 << 20 };
	char* buffer = ok ? malloc(CHUNK) : NULL;
	ok = buffer != NULL;
	size_t length;
	while (ok && (length = fread(buffer, 1, CHUNK, in)) > 0)
		ok = fwrite(buffer, 1, length, out) == length;
	ok = ok && !ferror(in);
	free(buffer);
	if (in)
		fclose(in);
	if (out && fclose(out) != 0)
		ok = false;
	if (!ok && out)
		remove(to);
	return ok;
}

bool Import_Rename(const char* from, const char* to) { return rename(from, to) == 0; }

bool Import_FindNoCase(const char* dir, const char* name, bool want_dir, char* out, size_t cap) {
	if (!PathFormat(out, cap, "%s/%s", dir, name))
		return false;
	if (want_dir ? IsDir(out) : IsFile(out))
		return true;
	size_t count = 0;
	char** names = ListDir(dir, true, &count);
	bool found = false;
	for (size_t i = 0; !found && i < count; ++i)
		found = strcasecmp(names[i], name) == 0 && PathFormat(out, cap, "%s/%s", dir, names[i]) &&
				(want_dir ? IsDir(out) : IsFile(out));
	FreeList(names, count);
	if (!found)
		out[0] = '\0';
	return found;
}

/* ---- Detection and checks ----------------------------------------------- */

/* Line `number` (from 1) of the file `name` in folder `dir`, trimmed.
 * Returns false when it is missing or empty. */
static bool read_line(const char* dir, const char* name, int number, char* out, size_t cap) {
	char path[IMPORT_PATH_CAP];
	size_t size = 0;
	char* text = Import_FindNoCase(dir, name, false, path, sizeof path) ? ReadWholeFile(path, &size) : NULL;
	if (!text)
		return false;
	const char* line = text;
	if (strncmp(line, "\xEF\xBB\xBF", 3) == 0)
		line += 3;
	for (int i = 1; i < number && line; ++i) {
		line = strchr(line, '\n');
		line = line ? line + 1 : NULL;
	}
	size_t length = 0;
	if (line) {
		while (*line == ' ' || *line == '\t')
			++line;
		length = strcspn(line, "\r\n");
		while (length && isspace((unsigned char)line[length - 1]))
			--length;
		snprintf(out, cap, "%.*s", (int)length, line);
	}
	free(text);
	return length > 0;
}

/* The number of .opt files in the FlightModels folder of `dir`. */
static size_t count_opts(const char* dir) {
	char models[IMPORT_PATH_CAP];
	if (!Import_FindNoCase(dir, "FlightModels", true, models, sizeof models))
		return 0;
	size_t count = 0, opts = 0;
	char** names = ListDir(models, false, &count);
	for (size_t i = 0; i < count; ++i)
		opts += EndsWithNoCase(names[i], ".opt");
	FreeList(names, count);
	return opts;
}

/* Reads the name of a TFTC release, such as "TFTC Reimagined 1.4.0": the variant
 * from Modname.txt and the version from line 1 of Mod-version-TFTC-TFTC.txt,
 * "1.4.0.0", without its last ".0". */
static bool read_tftc_release_name(const char* dir, char* out, size_t cap) {
	char variant[128], version[64];
	if (!read_line(dir, "Mod-version-TFTC-TFTC.txt", 1, version, sizeof version) ||
		!read_line(dir, "Modname.txt", 1, variant, sizeof variant))
		return false;
	size_t dots = 0;
	for (const char* c = version; *c; ++c)
		dots += *c == '.';
	const size_t length = strlen(version);
	if (dots == 3 && length > 2 && strcmp(version + length - 2, ".0") == 0)
		version[length - 2] = '\0';
	snprintf(out, cap, "%s %s", variant, version);
	return true;
}

bool Import_HashVersion(const char* source, ImportHasher* hasher) {
	/* XwaModImport_Detect reads the name and the version from these
	   files. */
	static const char* const files[] = { "Modname.txt", "Mod-version-TFTC-TFTC.txt", "TFTCVersion.txt",
										 "mod-version-XWAU-XWAU.txt", "XWAUVersion.txt" };
	bool found = false;
	for (size_t i = 0; i < sizeof files / sizeof files[0]; ++i) {
		char path[IMPORT_PATH_CAP];
		const uint8_t has = Import_FindNoCase(source, files[i], false, path, sizeof path);
		ImportHasher_Add(hasher, &has, 1);
		if (has && !ImportHasher_AddFile(hasher, path))
			return false;
		found |= has;
	}
	return found;
}

bool XwaModImport_Detect(const char* source, XwaModImportInstall* info, char* error, size_t error_cap) {
	char path[IMPORT_PATH_CAP];
	memset(info, 0, sizeof *info);
	if (!source || !source[0] || !IsDir(source)) {
		snprintf(error, error_cap, "This folder doesn't exist.");
		return false;
	}
	info->models = count_opts(source);
	if (!Import_FindNoCase(source, "XWINGALLIANCE.EXE", false, path, sizeof path) || !info->models ||
		(!Import_FindNoCase(source, "Hooks.ini", false, path, sizeof path) &&
		 !Import_FindNoCase(source, "XWAUVersion.txt", false, path, sizeof path))) {
		snprintf(error, error_cap,
				 "This isn't an XWAU or TFTC installation. Choose the folder that has XWINGALLIANCE.EXE and "
				 "the FlightModels folder.");
		return false;
	}
	if (!read_tftc_release_name(source, info->name, sizeof info->name) &&
		!read_line(source, "TFTCVersion.txt", 2, info->name, sizeof info->name) &&
		!read_line(source, "mod-version-XWAU-XWAU.txt", 2, info->name, sizeof info->name) &&
		!read_line(source, "XWAUVersion.txt", 1, info->name, sizeof info->name)) {
		size_t length = strlen(source);
		while (length > 1 && (source[length - 1] == '/' || source[length - 1] == '\\'))
			--length;
		size_t start = length;
		while (start && source[start - 1] != '/' && source[start - 1] != '\\')
			--start;
		snprintf(info->name, sizeof info->name, "%.*s", (int)(length - start), source + start);
	}
	return true;
}

bool XwaModImport_ModFolder(const char* mods, const char* name, char* out, size_t cap) {
	char folder[256];
	LowerCopy(folder, sizeof folder, name);
	for (char* c = folder; *c; ++c)
		if (!isalnum((unsigned char)*c) && *c != '.' && *c != '-')
			*c = '-';
	/* Folders whose name starts with '.' hold the staging and trash folders
	   of the mods (mod_update.h). */
	if (folder[0] == '.')
		folder[0] = '-';
	const size_t end = strlen(mods);
	const bool separator = end && (mods[end - 1] == '/' || mods[end - 1] == '\\');
	return PathFormat(out, cap, "%s%s%s", mods, separator ? "" : "/", folder[0] ? folder : "mod");
}

typedef enum FolderState {
	FOLDER_EMPTY,    /* missing, or with only the files that the OS adds */
	FOLDER_IMPORTED, /* holds a mod made by the importer */
	FOLDER_OTHER,
} FolderState;

static FolderState folder_state(const char* dir) {
	char path[IMPORT_PATH_CAP];
	size_t count = 0;
	char** names = ListDir(dir, false, &count);
	bool empty = true;
	for (size_t i = 0; empty && i < count; ++i)
		empty = strcmp(names[i], ".DS_Store") == 0 || strcmp(names[i], "Thumbs.db") == 0 ||
				strcmp(names[i], "desktop.ini") == 0 || strncmp(names[i], "._", 2) == 0;
	FreeList(names, count);
	if (empty)
		return FOLDER_EMPTY;
	size_t size = 0;
	char* text = PathFormat(path, sizeof path, "%s/mod.yaml", dir) ? ReadWholeFile(path, &size) : NULL;
	bool ours = text && strncmp(text, MOD_YAML_HEADER, strlen(MOD_YAML_HEADER)) == 0 &&
				strchr("\r\n", text[strlen(MOD_YAML_HEADER)]);
	free(text);
	return ours ? FOLDER_IMPORTED : FOLDER_OTHER;
}

bool XwaModImport_IsImported(const char* dir) { return folder_state(dir) == FOLDER_IMPORTED; }

bool XwaModImport_Delete(const char* dir) {
	char path[IMPORT_PATH_CAP];
	if (folder_state(dir) != FOLDER_IMPORTED)
		return false;
	size_t count = 0;
	char** names = ListDir(dir, false, &count);
	bool ok = names != NULL;
	for (size_t i = 0; i < count; ++i)
		if (strcmp(names[i], "mod.yaml") != 0)
			ok = PathFormat(path, sizeof path, "%s/%s", dir, names[i]) && RemoveTree(path) && ok;
	FreeList(names, count);
	return ok && PathFormat(path, sizeof path, "%s/mod.yaml", dir) && remove(path) == 0 && RemoveTree(dir);
}

/* Whether `path` is `dir` or inside it. */
static bool inside(const char* path, const char* dir) {
	size_t length = strlen(dir);
	while (length > 1 && dir[length - 1] == '/')
		--length;
	return strncmp(path, dir, length) == 0 && (path[length] == '\0' || path[length] == '/');
}

/* Looks in the importer's resources/aeron/networks/ folder first, then beside
 * the program (cnn_network_path), where a build folder has it. */
bool Import_NetworkPath(const XwaModImportOptions* options, const char* name, char* out, size_t cap) {
	return (options->resources && PathFormat(out, cap, "%s/aeron/networks/%s", options->resources, name) &&
			IsFile(out)) ||
		   cnn_network_path(name, out, cap);
}

XwaModImportCheck XwaModImport_Check(const XwaModImportOptions* options, char* error, size_t error_cap) {
	XwaModImportInstall install;
	char path[IMPORT_PATH_CAP], detect[256];
	if (!XwaModImport_Detect(options->source, &install, detect, sizeof detect)) {
		snprintf(error, error_cap, "%s", detect);
		return XWA_MOD_IMPORT_CHECK_INVALID;
	}
	if (!options->game || !IsDir(options->game) ||
		!Import_FindNoCase(options->game, "FlightModels", true, path, sizeof path)) {
		snprintf(error, error_cap, "The game folder isn't an X-Wing Alliance folder.");
		return XWA_MOD_IMPORT_CHECK_INVALID;
	}
	if (!options->resources || !PathFormat(path, sizeof path, "%s/assets/fonts", options->resources) ||
		!IsDir(path)) {
		snprintf(error, error_cap,
				 "The importer's resources/assets/fonts folder is missing. Reinstall OpenXWA.");
		return XWA_MOD_IMPORT_CHECK_INVALID;
	}
	if (!PathFormat(path, sizeof path, "%s/remaster/effects/effects.yaml", options->resources) ||
		!IsFile(path)) {
		snprintf(
			error, error_cap,
			"The importer's resources/remaster/effects/effects.yaml file is missing. Reinstall OpenXWA.");
		return XWA_MOD_IMPORT_CHECK_INVALID;
	}
	if (options->bake_interior_light &&
		(!PathFormat(path, sizeof path, "%s/remaster/interior_light.yaml", options->resources) ||
		 !IsFile(path))) {
		snprintf(error, error_cap,
				 "The importer's resources/remaster/interior_light.yaml file is missing. Reinstall OpenXWA.");
		return XWA_MOD_IMPORT_CHECK_INVALID;
	}
	const bool denoiser =
		options->bake_cockpit_light || options->bake_interior_light || options->bake_ship_light;
	const char* const networks[] = { options->restore_textures ? TEXTURE_RESTORE_WEIGHTS : NULL,
									 denoiser ? AERON_EMISSIVE_LIGHT_DENOISER : NULL };
	for (size_t i = 0; i < sizeof networks / sizeof *networks; ++i) {
		if (networks[i] && !Import_NetworkPath(options, networks[i], path, sizeof path)) {
			snprintf(error, error_cap,
					 "The importer's resources/aeron/networks/%s file is missing. Reinstall OpenXWA.",
					 networks[i]);
			return XWA_MOD_IMPORT_CHECK_INVALID;
		}
	}
	if (!options->mod || !options->mod[0]) {
		snprintf(error, error_cap, "Choose a mod folder.");
		return XWA_MOD_IMPORT_CHECK_INVALID;
	}
	if (options->authoring &&
		(inside(options->authoring, options->mod) || inside(options->mod, options->authoring))) {
		snprintf(error, error_cap,
				 "The authoring folder and the mod folder must be separate: one can't be inside the other.");
		return XWA_MOD_IMPORT_CHECK_INVALID;
	}
	if (IsFile(options->mod)) {
		snprintf(error, error_cap, "The mod folder is a file. Choose a folder.");
		return XWA_MOD_IMPORT_CHECK_INVALID;
	}
	switch (folder_state(options->mod)) {
		case FOLDER_EMPTY:
			return XWA_MOD_IMPORT_CHECK_OK;
		case FOLDER_IMPORTED:
			if (options->replace)
				return XWA_MOD_IMPORT_CHECK_OK;
			snprintf(error, error_cap, "A mod with this name already exists. Importing replaces it.");
			return XWA_MOD_IMPORT_CHECK_REPLACE;
		case FOLDER_OTHER:
			break;
	}
	snprintf(error, error_cap, "The mods folder already has a folder with this name. Choose another name.");
	return XWA_MOD_IMPORT_CHECK_INVALID;
}

/* ---- Progress ----------------------------------------------------------- */

bool XwaModImport_ProgressInit(XwaModImportProgress* progress) {
	memset(progress, 0, sizeof *progress);
	progress->log = ImportLog_CreateRing();
	return progress->log != NULL;
}

void XwaModImport_ProgressFree(XwaModImportProgress* progress) {
	for (size_t i = 0; i < progress->failed_count; ++i)
		free(progress->failed[i]);
	free(progress->failed);
	for (size_t i = 0; i < progress->error_line_count; ++i)
		free(progress->error_lines[i]);
	free(progress->error_lines);
	ImportLog_FreeRing(progress->log);
	memset(progress, 0, sizeof *progress);
}

/* ---- Prepare ------------------------------------------------------------ */

/* Writes `text` as a YAML double-quoted string. */
static void yaml_quoted(FILE* f, const char* text) {
	fputc('"', f);
	for (const char* c = text; *c; ++c) {
		if (*c == '"' || *c == '\\')
			fputc('\\', f);
		if ((unsigned char)*c >= 0x20)
			fputc(*c, f);
	}
	fputc('"', f);
}

/* Returns whether a line of the mod.yaml `text` starts with `start`. */
static bool yaml_has_line(const char* text, const char* start) {
	const size_t length = strlen(start);
	for (const char* line = text; line; line = strchr(line, '\n')) {
		line += *line == '\n';
		if (strncmp(line, start, length) == 0)
			return true;
	}
	return false;
}

/* Sets the `campaign` and `pilots_were_shared` keys of the mod.yaml.
 *
 * A pilot file stores its progress by mission number. So a mod with its own
 * tour of duty gets a campaign name, and the game saves its pilots
 * separately from the stock game's. The name is made from line 1 of
 * Modname.txt, which has no version number, or from the mod's name when
 * that file is missing. Letters are put in lower case, each run of other
 * characters becomes '-', and the name is cut to 32 characters: "TFTC
 * Reimagined" gives "tftc-reimagined".
 *
 * `pilots_were_shared` makes the game tell the player how to keep a pilot
 * that they used before the mod had its own pilots. It is set when this
 * import replaces one made by the importer that has no campaign, or that
 * already has the key. The replaced import is in the mod folder when
 * `replace` is set, and in `previous` otherwise. */
static void find_campaign(ImportContext* ctx, bool replace) {
	const XwaModImportOptions* options = ctx->options;
	char name[256], path[IMPORT_PATH_CAP];
	ctx->campaign[0] = '\0';
	ctx->pilots_were_shared = false;
	if (XwauGameFiles_HasStockTour(options->source, options->game))
		return;
	if (!read_line(options->source, "Modname.txt", 1, name, sizeof name))
		snprintf(name, sizeof name, "%s", options->name ? options->name : "");
	size_t length = 0;
	for (const char* c = name; *c && length < sizeof ctx->campaign - 1; ++c) {
		const char lower = (char)tolower((unsigned char)*c);
		if ((lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9'))
			ctx->campaign[length++] = lower;
		else if (length && ctx->campaign[length - 1] != '-')
			ctx->campaign[length++] = '-';
	}
	while (length && ctx->campaign[length - 1] == '-')
		--length;
	ctx->campaign[length] = '\0';
	if (!length)
		snprintf(ctx->campaign, sizeof ctx->campaign, "mod");
	ToolLog_Write(TOOL_LOG_INFO,
				  "The mod has its own tour of duty, so it gets its own pilots (campaign \"%s\")",
				  ctx->campaign);

	const char* old = replace ? options->mod : options->previous;
	size_t size = 0;
	char* text = old && old[0] && PathFormat(path, sizeof path, "%s/mod.yaml", old)
					 ? ReadWholeFile(path, &size)
					 : NULL;
	if (text && strncmp(text, MOD_YAML_HEADER, strlen(MOD_YAML_HEADER)) == 0)
		ctx->pilots_were_shared =
			!yaml_has_line(text, "campaign:") || yaml_has_line(text, "pilots_were_shared: true");
	free(text);
}

static bool write_mod_yaml(ImportContext* ctx, bool complete) {
	const XwaModImportOptions* options = ctx->options;
	char path[IMPORT_PATH_CAP];
	SDL_Time now;
	SDL_DateTime date = { 0 };
	if (SDL_GetCurrentTime(&now))
		SDL_TimeToDateTime(now, &date, true);
	FILE* f = PathFormat(path, sizeof path, "%s/mod.yaml", options->mod) ? fopen(path, "w") : NULL;
	if (!f)
		return false;
	fprintf(f, MOD_YAML_HEADER "\nversion: %d\nname: ", XWA_MOD_FORMAT_VERSION);
	yaml_quoted(f, options->name && options->name[0] ? options->name : "Mod");
	if (ctx->campaign[0]) {
		fputs("\ncampaign: ", f);
		yaml_quoted(f, ctx->campaign);
	}
	fprintf(f, "\ncomplete: %s\nsource: ", complete ? "true" : "false");
	yaml_quoted(f, options->source);
	/* The Mods tab imports the mod again with the same folders. */
	if (options->authoring && options->authoring[0]) {
		fputs("\nauthoring: ", f);
		yaml_quoted(f, options->authoring);
	}
	fprintf(f, "\nimported: \"%04d-%02d-%02d\"\n", date.year, date.month, date.day);
	if (ctx->pilots_were_shared)
		fputs("pilots_were_shared: true\n", f);
	return fclose(f) == 0;
}

/* Returns whether `name` is in `names`, a NULL-terminated list. */
static bool is_listed(const char* name, const char* const* names) {
	while (*names && strcmp(*names, name) != 0)
		++names;
	return *names != NULL;
}

/* Deletes everything in `dir` except the entries named in `keep`, a
 * NULL-terminated list. */
static bool clear_folder(const char* dir, const char* const* keep) {
	size_t count = 0;
	char** names = ListDir(dir, false, &count);
	bool ok = true;
	for (size_t i = 0; i < count; ++i) {
		char path[IMPORT_PATH_CAP];
		if (!is_listed(names[i], keep))
			ok = PathFormat(path, sizeof path, "%s/%s", dir, names[i]) && RemoveTree(path) && ok;
	}
	FreeList(names, count);
	return ok;
}

/* What an import that doesn't finish leaves in <work> for the next import to
 * reuse: the mod that it replaced, and the textures that it restored. */
static const char* const kKeptWork[] = { "previous", IMPORT_RESTORED_FILE, IMPORT_RESTORED_STOPPED_FILE,
										 NULL };

/* Moves the files of the mod being replaced into <work>/previous, so that
 * the import can reuse them. They are deleted when the import completes.
 * mod.yaml stays in place, so the folder is still seen as an imported mod if
 * the import stops. If an earlier import stopped after moving its old mod
 * there, that old mod is kept, and the earlier import's own files are
 * deleted instead. Writes the folder's path to `previous`. */
static bool keep_old_mod(ImportContext* ctx, char* previous, size_t cap) {
	static const char* const stay[] = { ".import", "mod.yaml", NULL };
	const char* mod = ctx->options->mod;
	if (!PathFormat(previous, cap, "%s/previous", ctx->work))
		return false;
	if (IsDir(previous))
		return clear_folder(mod, stay) && clear_folder(ctx->work, kKeptWork);
	if (!clear_folder(ctx->work, kKeptWork) || !MakeDirs(previous))
		return false;
	size_t count = 0;
	char** names = ListDir(mod, false, &count);
	bool ok = true;
	for (size_t i = 0; ok && i < count; ++i) {
		char from[IMPORT_PATH_CAP], to[IMPORT_PATH_CAP];
		if (!is_listed(names[i], stay))
			ok = PathFormat(from, sizeof from, "%s/%s", mod, names[i]) &&
				 PathFormat(to, sizeof to, "%s/%s", previous, names[i]) && Import_Rename(from, to);
	}
	FreeList(names, count);
	return ok;
}

static bool prepare(ImportContext* ctx) {
	const XwaModImportOptions* options = ctx->options;
	char error[512], path[IMPORT_PATH_CAP];
	const XwaModImportCheck check = XwaModImport_Check(options, error, sizeof error);
	if (check != XWA_MOD_IMPORT_CHECK_OK) {
		Import_Failed(ctx, "%s", error);
		return false;
	}
	if (!PathFormat(ctx->work, sizeof ctx->work, "%s/.import", options->mod)) {
		Import_Failed(ctx, "The mod folder's path is too long.");
		return false;
	}
	char previous[IMPORT_PATH_CAP];
	const bool replace = folder_state(options->mod) == FOLDER_IMPORTED;
	/* This reads the old mod.yaml, so it runs before the file is replaced. */
	find_campaign(ctx, replace);
	if (replace) {
		ToolLog_Write(TOOL_LOG_INFO, "Replacing the mod in %s", options->mod);
		if (!keep_old_mod(ctx, previous, sizeof previous)) {
			Import_Failed(ctx, "The old mod in %s can't be replaced.", options->mod);
			return false;
		}
	}
	if (!MakeDirs(options->mod) || !write_mod_yaml(ctx, false)) {
		Import_Failed(ctx, "The mod folder %s can't be written to.", options->mod);
		return false;
	}
	if (!PathFormat(path, sizeof path, "%s/import.log", options->mod) ||
		!ImportLog_SetFile(ctx->progress, path))
		ToolLog_Write(TOOL_LOG_WARNING, "Can't write %s", path);
	if ((!replace && !RemoveTree(ctx->work)) || !MakeDirs(ctx->work)) {
		Import_Failed(ctx, "The folder %s can't be created.", ctx->work);
		return false;
	}
	if (!ImportReuse_Open(ctx, replace ? previous : NULL)) {
		Import_Failed(ctx, "The computer ran out of memory.");
		return false;
	}
	ToolLog_Write(TOOL_LOG_INFO, "Importing %s into %s", options->source, options->mod);
	return true;
}

/* ---- Effect libraries --------------------------------------------------- */

/* An authoring folder made before the surface effects had their own name
 * holds them as effects/effects.yaml. The file takes its new name with its
 * record, so a file that the user edited stays the user's. */
static void rename_old_surface_effects(ImportAuthoring* authoring) {
	char old_path[IMPORT_PATH_CAP], new_path[IMPORT_PATH_CAP];
	if (!PathFormat(old_path, sizeof old_path, "%s/effects/effects.yaml", authoring->folder) ||
		!PathFormat(new_path, sizeof new_path, "%s/effects/surface_effects.yaml", authoring->folder) ||
		!IsFile(old_path) || IsFile(new_path))
		return;
	if (!Import_Rename(old_path, new_path)) {
		ToolLog_Write(TOOL_LOG_WARNING, "Can't rename %s to surface_effects.yaml", old_path);
		return;
	}
	cJSON* recorded = cJSON_DetachItemFromObjectCaseSensitive(authoring->entries, "effects/effects.yaml");
	cJSON* file = recorded ? cJSON_DetachItemFromObjectCaseSensitive(recorded, "effects.yaml") : NULL;
	if (file) {
		cJSON_AddItemToObject(recorded, "surface_effects.yaml", file);
		ImportAuthoring_Set(authoring, "effects/surface_effects.yaml", recorded);
	} else {
		cJSON_Delete(recorded);
	}
	ImportAuthoring_Save(authoring);
	ToolLog_Write(TOOL_LOG_DETAIL, "effects/effects.yaml: renamed effects/surface_effects.yaml");
}

/* Places the library sources and surface_effects.yaml that were written
 * into <work>/effects in the authoring folder, except the ones that the
 * user changed there. */
static void place_libraries(ImportContext* ctx, ImportAuthoring* authoring) {
	char effects[IMPORT_PATH_CAP];
	size_t count = 0;
	char** names =
		PathFormat(effects, sizeof effects, "%s/effects", ctx->work) ? ListDir(effects, true, &count) : NULL;
	for (size_t i = 0; i < count; ++i) {
		char staged[IMPORT_PATH_CAP], rel[IMPORT_PATH_CAP];
		if (!PathFormat(staged, sizeof staged, "%s/%s", effects, names[i]) ||
			!PathFormat(rel, sizeof rel, "effects/%s", names[i]))
			continue;
		const ImportAuthoringState state = ImportAuthoring_State(authoring, rel);
		if (state == IMPORT_AUTHORING_EDITED)
			ToolLog_Write(TOOL_LOG_DETAIL, "%s: edited since its import, kept", rel);
		else if (state == IMPORT_AUTHORING_AUTHORED)
			ToolLog_Write(TOOL_LOG_DETAIL, "%s: not made by the importer, kept", rel);
		else {
			cJSON* files = ImportAuthoring_Place(authoring, staged, rel);
			if (files)
				ImportAuthoring_Set(authoring, rel, files);
			else
				Import_Failed(ctx, "%s can't be placed in the authoring folder.", rel);
		}
	}
	FreeList(names, count);
	ImportAuthoring_Save(authoring);
}

/* Builds the libraries from their sources in the authoring folder, after
 * writing there the ones that the imported models name. */
static void build_sources(ImportContext* ctx, ImportAuthoring* authoring, const char* out, size_t cooked) {
	const XwaModImportOptions* options = ctx->options;
	char sources[IMPORT_PATH_CAP], path[IMPORT_PATH_CAP], library[IMPORT_PATH_CAP];
	if (!PathFormat(sources, sizeof sources, "%s/effects", options->authoring))
		return;
	rename_old_surface_effects(authoring);
	/* Every model of the authoring folder is read, as it is the project that
	 * the mod comes from. */
	const char* const inputs[] = { options->authoring };
	if (!XwauLibrary_Rebuild(options->source, ctx->work, inputs, 1))
		Import_Failed(ctx, "The effect libraries can't be written.");
	else
		place_libraries(ctx, authoring);

	/* The authoring folder keeps the libraries of earlier imports, so they
	 * are built even when this import couldn't write its own. */
	size_t names_count = 0;
	char** names = ListDir(sources, true, &names_count);
	size_t libraries = 0;
	for (size_t i = 0; i < names_count; ++i)
		libraries += PathFormat(library, sizeof library, "%s/%s/%s.yaml", sources, names[i], names[i]) &&
					 IsFile(library);
	Aeron_AtomicStore(&ctx->progress->total, (int)(libraries + cooked));

	for (size_t i = 0; i < names_count && !Import_ShouldStop(ctx); ++i) {
		if (!PathFormat(library, sizeof library, "%s/%s/%s.yaml", sources, names[i], names[i]) ||
			!IsFile(library))
			continue;
		if (EffectLibrary_BuildLibrary(IMPORT_LIBRARY_TAG, library, NULL, out) == EFFECT_LIBRARY_FAILED)
			Import_Failed(ctx, "The effect library %s couldn't be built.", names[i]);
		Import_Advance(ctx, 1, -1);
	}
	FreeList(names, names_count);
	if (PathFormat(path, sizeof path, "%s/surface_effects.yaml", sources) && IsFile(path)) {
		char target[IMPORT_PATH_CAP];
		if (!PathFormat(target, sizeof target, "%s/surface_effects.yaml", out) ||
			!Import_CopyFile(path, target))
			Import_Failed(ctx, "%s can't be copied.", path);
	}
}

/* Builds the effect libraries, then checks the materials of every cooked
 * model against them. Without an authoring folder, the libraries are made
 * in memory from the cooked models and built directly into the mod. */
static void effects(ImportContext* ctx, ImportModel* models, size_t count, ImportAuthoring* authoring) {
	const XwaModImportOptions* options = ctx->options;
	char out[IMPORT_PATH_CAP];
	if (!PathFormat(out, sizeof out, "%s/flight/effects", options->mod) || !MakeDirs(out)) {
		Import_Failed(ctx, "The folder %s can't be created.", out);
		return;
	}
	size_t cooked = 0;
	for (size_t i = 0; i < count; ++i)
		cooked += models[i].cooked;
	if (authoring) {
		build_sources(ctx, authoring, out, cooked);
	} else {
		const char** inputs = calloc(count + 1, sizeof *inputs);
		size_t input_count = 0;
		for (size_t i = 0; inputs && i < count; ++i)
			if (models[i].glb)
				inputs[input_count++] = models[i].glb;
		if (inputs)
			ImportEffects_Build(ctx, inputs, input_count, out, cooked);
		else
			Import_Failed(ctx, "The computer ran out of memory.");
		free(inputs);
	}

	/* A model whose materials name what the libraries don't have isn't
	 * kept, as its cook would have failed. */
	for (size_t i = 0; i < count && !Import_ShouldStop(ctx); ++i) {
		ImportModel* model = &models[i];
		if (!model->cooked)
			continue;
		if (!aeron_gltf_cook_check_materials(model->glb, out, NULL)) {
			remove(model->glb);
			model->cooked = false;
			Import_Failed(ctx, "The model %s uses materials that the effect libraries don't have.",
						  model->key);
		}
		Import_Advance(ctx, 1, -1);
	}
}

/* ---- The other phases --------------------------------------------------- */

/* The craft settings, object and craft types, texts and sound banks. */
static void craft(ImportContext* ctx) {
	const XwaModImportOptions* options = ctx->options;
	char flight[IMPORT_PATH_CAP], strings[IMPORT_PATH_CAP], game_files[IMPORT_PATH_CAP];
	if (!PathFormat(flight, sizeof flight, "%s/flight", options->mod) ||
		!PathFormat(strings, sizeof strings, "%s/text/strings.yaml", options->mod) ||
		!PathFormat(game_files, sizeof game_files, "%s/game", options->mod))
		return;
	XwauGameTables* stock = ImportStockTables_Create(options->game);
	if (!stock) {
		Import_Failed(ctx, "The original game's ship lists couldn't be read.");
		return;
	}
	XwauGameTables* mod = XwauGameTables_Load(options->source);
	/* Rename the object types first, because every mod file uses their
	   names. */
	if (!XwauObjects_Rename(options->source, options->game, stock, mod, &ctx->names)) {
		XwauGameTables_Free(mod);
		XwauGameTables_Free(stock);
		Import_Failed(ctx, "The computer ran out of memory.");
		return;
	}
	XwauLines cockpits = { 0 };
	XwauTextIds moved = { 0 };
	bool ok = XwauCraft_Write(options->source, flight, &ctx->names, &ctx->stock_values, stock, &cockpits);
	ok = XwauObjects_Write(options->source, options->game, stock, mod, &ctx->names, flight, &moved) && ok;
	XwauGunnerSeats_CheckCockpits(options->source, flight, &cockpits);
	XwauGameTables_Free(mod);
	XwauGameTables_Free(stock);
	XwauLines_Free(&cockpits);
	ok = XwauText_Write(options->source, options->game, strings, &moved) && ok;
	ok = XwauSoundBanks_Write(options->source, &ctx->names, flight, game_files) && ok;
	XwauTextIds_Free(&moved);
	if (!ok)
		Import_Failed(ctx, "The craft settings couldn't be imported.");
}

/* The missions' files and settings, and the awards. Returns false when the
 * missions can't be loaded. */
static bool missions(ImportContext* ctx) {
	const XwaModImportOptions* options = ctx->options;
	char game_files[IMPORT_PATH_CAP], flight[IMPORT_PATH_CAP], awards[IMPORT_PATH_CAP], out[IMPORT_PATH_CAP];
	if (!PathFormat(game_files, sizeof game_files, "%s/game", options->mod) ||
		!PathFormat(flight, sizeof flight, "%s/flight/flight.yaml", options->mod) ||
		!PathFormat(awards, sizeof awards, "%s/frontend/awards.yaml", options->mod) ||
		!PathFormat(out, sizeof out, "%s/flight/missions", options->mod))
		return true;
	if (!XwauGameFiles_Copy(options->source, options->game, game_files) ||
		!XwauFlightSettings_Write(options->source, &ctx->names, &ctx->stock_values, flight) ||
		!XwauAwards_Write(options->source, awards)) {
		Import_Failed(ctx, "The mission files couldn't be imported.");
		return true;
	}
	XwauMissions* loaded = XwauMissions_Load(options->source, true);
	if (!loaded) {
		Import_Failed(ctx, "The missions can't be read.");
		return false;
	}
	const int design_scale[2] = { BAKE_XWAU_DESIGN_SCALE_X, BAKE_XWAU_DESIGN_SCALE_Y };
	const bool ok = XwauMissionFiles_Write(options->source, loaded, options->game, out, &ctx->names,
										   design_scale, &ctx->used_looks);
	XwauMissions_Free(loaded);
	if (!ok)
		Import_Failed(ctx, "The mission files couldn't be imported.");
	return true;
}

/* Writes the skyboxes' environments.yaml and the list of folders that the
 * skyboxes phase converts. It only reads the installation and the original
 * game, so it runs before the models phase, and the progress bar knows the
 * size of the skyboxes phase from the start. Returns false when there is no
 * list. */
static bool skybox_list(ImportContext* ctx) {
	const XwaModImportOptions* options = ctx->options;
	char environments[IMPORT_PATH_CAP], manifest[IMPORT_PATH_CAP], folders[IMPORT_PATH_CAP];
	if (!PathFormat(environments, sizeof environments, "%s/flight/environments", options->mod) ||
		!PathFormat(manifest, sizeof manifest, "%s/environments.yaml", environments) ||
		!PathFormat(folders, sizeof folders, "%s/skybox_folders.txt", ctx->work))
		return false;
	if (!MakeDirs(environments) || !XwauSkyboxes_Write(options->source, options->game, manifest, folders)) {
		Import_Failed(ctx, "The skybox list couldn't be imported.");
		return false;
	}
	return true;
}

/* Returns the number of lines of `text`. */
static int count_lines(const char* text) {
	int lines = 0;
	for (const char* c = text; c && *c; ++c)
		lines += *c == '\n';
	return lines;
}

/* Returns the bytes of the .dat files in folder `dir`, and in its subfolders
 * when `recursive` is true. */
static long long dat_bytes(const char* dir, bool recursive) {
	size_t count = 0;
	char** names = ListDir(dir, false, &count);
	long long bytes = 0;
	for (size_t i = 0; i < count; ++i) {
		char path[IMPORT_PATH_CAP];
		SDL_PathInfo info;
		if (!PathFormat(path, sizeof path, "%s/%s", dir, names[i]) || !SDL_GetPathInfo(path, &info))
			continue;
		const char* dot = strrchr(names[i], '.');
		if (info.type == SDL_PATHTYPE_DIRECTORY && recursive)
			bytes += dat_bytes(path, true);
		else if (info.type == SDL_PATHTYPE_FILE && dot && strcasecmp(dot, ".dat") == 0)
			bytes += (long long)info.size;
	}
	FreeList(names, count);
	return bytes;
}

/* Writes to `out` the step name of skybox list line `line`: "sky/" and the
 * line's last field, the texture folder. */
static bool sky_step(const char* line, size_t length, char* out, size_t cap) {
	size_t start = length;
	while (start && line[start - 1] != '\t')
		--start;
	return start && PathFormat(out, cap, "sky/%.*s", (int)(length - start), line + start);
}

/* Sets the estimated cost of each phase, from the models, the skybox list,
 * and the size of the art files. See the COST_ rates. The skies, the
 * overlays and the flight art that the previous import made cost nothing,
 * as they will probably be reused. The models cost nothing when they were
 * `reused`. A baked light costs nothing when the models were reused and the
 * previous import made it. Otherwise the estimate counts it as baked again,
 * because it isn't known in advance whether it can be reused. When an
 * earlier import left texture corrections, the estimate assumes that it has them
 * all. Otherwise it assumes that the server has them all, if the import can
 * download them.
 *
 * When the import downloads the light packs, a light costs a download, and
 * a bake otherwise. The estimate assumes that the server has every pack,
 * because the import only finds out when it has converted the models. */
static void estimate_costs(ImportContext* ctx, const ImportModel* models, size_t model_count, bool skyboxes,
						   bool reused) {
	const char* source = ctx->options->source;
	char path[IMPORT_PATH_CAP], step[IMPORT_PATH_CAP];
	int skybox_lines = 0;
	if (skyboxes && PathFormat(path, sizeof path, "%s/skybox_folders.txt", ctx->work)) {
		size_t size = 0;
		char* text = ReadWholeFile(path, &size);
		for (const char* line = text; line && *line;) {
			const char* end = strchr(line, '\n');
			const size_t length = end ? (size_t)(end - line) : strlen(line);
			skybox_lines += !sky_step(line, length, step, sizeof step) || !ImportReuse_Has(ctx, step);
			line = end ? end + 1 : NULL;
		}
		free(text);
	}
	const long long menu_mb =
		Xwau_FindDir(source, "Frontres", path, sizeof path) ? dat_bytes(path, true) / 1000000 : 0;
	const long long flight_mb =
		Xwau_FindDir(source, "Resdata", path, sizeof path) && !ImportReuse_Has(ctx, FLIGHT_ART_STEP)
			? dat_bytes(path, false) / 1000000
			: 0;
	long long opt_mb = 0;
	for (size_t i = 0; !reused && ctx->options->restore_textures && i < model_count; ++i)
		opt_mb += models[i].opt ? models[i].size : 0;
	opt_mb /= 1000000;
	const bool has_textures = opt_mb && ImportTextures_HasPrevious(ctx);
	long long textures_ms = opt_mb * (has_textures ? COST_TEXTURES_REUSED_MS : COST_TEXTURES_MS);
	if (opt_mb && !has_textures && RestoredSet_Enabled(ctx))
		textures_ms = COST_TEXTURES_DOWNLOAD_MS;
	long long lit_models = 0;
	for (size_t i = 0; ctx->options->bake_cockpit_light && i < model_count; ++i) {
		const char* key = models[i].key;
		if (ModelConversion_GetsEmissiveLight(key))
			lit_models +=
				!(reused && PathFormat(step, sizeof step, "light/%s", key) && ImportReuse_Has(ctx, step));
	}
	int bays = 0, whole_models = 0;
	if (ctx->options->bake_interior_light)
		ImportInteriorLight_Count(ctx, models, model_count, reused, &bays, &whole_models);
	const bool download = ImportLightSource_Enabled(ctx);
	const long long light_ms = download ? COST_LIGHT_DOWNLOAD_MS : COST_LIGHT_MS;
	const long long interior_ms = download ? COST_INTERIOR_DOWNLOAD_MS : COST_INTERIOR_MS;
	const long long whole_ms = download ? COST_INTERIOR_WHOLE_DOWNLOAD_MS : COST_INTERIOR_WHOLE_MS;
	const long long ships =
		ctx->options->bake_ship_light ? ImportShipLight_Count(ctx, models, model_count, reused) : 0;
	const long long ship_ms = download ? COST_SHIP_DOWNLOAD_MS : COST_SHIP_MS;
	const long long costs[XWA_MOD_IMPORT_PHASE_COUNT] = {
		[XWA_MOD_IMPORT_TEXTURES] = textures_ms,
		[XWA_MOD_IMPORT_MODELS] = reused ? 0 : (long long)model_count * COST_MODEL_MS,
		[XWA_MOD_IMPORT_EFFECTS] = (long long)model_count * COST_EFFECTS_MS,
		[XWA_MOD_IMPORT_EMISSIVE_LIGHT] = lit_models * light_ms,
		[XWA_MOD_IMPORT_CRAFT] = COST_CRAFT_MS,
		[XWA_MOD_IMPORT_MISSIONS] = COST_MISSIONS_MS,
		[XWA_MOD_IMPORT_SKYBOXES] = (long long)skybox_lines * COST_SKYBOX_MS,
		[XWA_MOD_IMPORT_HANGARS] = COST_HANGARS_MS,
		[XWA_MOD_IMPORT_INTERIOR_LIGHT] = bays * interior_ms + whole_models * whole_ms,
		/* A few ships have several lightmaps, one for each object profile that
		   the missions use. It makes 5 lightmaps for 4 ships on average. */
		[XWA_MOD_IMPORT_SHIP_LIGHT] = ships * ship_ms * 5 / 4,
		[XWA_MOD_IMPORT_FRONTEND] = menu_mb * COST_MENU_ART_MS,
		[XWA_MOD_IMPORT_FLIGHT] = flight_mb * COST_FLIGHT_ART_MS,
		[XWA_MOD_IMPORT_COPIES] = COST_COPIES_MS,
	};
	for (int i = 0; i < XWA_MOD_IMPORT_PHASE_COUNT; ++i)
		Aeron_AtomicStore(&ctx->progress->phase_cost[i], costs[i] < INT_MAX ? (int)costs[i] : INT_MAX);
}

enum { SKY_MAX_FACE_SIZE = 4096 };

/* Returns the face size of a baked sky or overlay: the largest power of two
 * that isn't larger than the source faces, up to SKY_MAX_FACE_SIZE. */
static int sky_face_size(int source_size) {
	int size = 16;
	while (size * 2 <= source_size && size < SKY_MAX_FACE_SIZE)
		size *= 2;
	return size;
}

/* Each line of the skybox list (xwau_skyboxes.h) has one of these kinds.
 * kSkyKinds has the names used in the list, and the files that each kind makes. */
typedef enum SkyKind { SKY_KIND_SKY, SKY_KIND_HDR_SKY, SKY_KIND_HDR_LIGHT, SKY_KIND_OVERLAY } SkyKind;

static const struct {
	const char* name;
	const char* files[3];
} kSkyKinds[] = {
	[SKY_KIND_SKY] = { "sky", { "sky.ktx2", "diffuse.ktx2", "specular.ktx2" } },
	[SKY_KIND_HDR_SKY] = { "hdr_sky", { "sky.ktx2" } },
	[SKY_KIND_HDR_LIGHT] = { "hdr_light", { "diffuse.ktx2", "specular.ktx2" } },
	[SKY_KIND_OVERLAY] = { "overlay", { "overlay.ktx2" } },
};

static bool sky_kind(const char* name, SkyKind* out) {
	for (size_t i = 0; i < sizeof kSkyKinds / sizeof kSkyKinds[0]; ++i) {
		if (strcmp(name, kSkyKinds[i].name) == 0) {
			*out = (SkyKind)i;
			return true;
		}
	}
	return false;
}

/* Hashes everything that changes the result of a line of the skybox list: its
 * image files, its kind, the environment name and SKY_BAKE_VERSION. Returns
 * false when the files aren't found. */
static bool sky_inputs(SkyKind kind, char* const fields[4], ImportHash* out) {
	char paths[6][XWAU_CUBE_FACE_PATH_MAX];
	const int count = kind == SKY_KIND_HDR_LIGHT ? 1 : 6;
	const bool found = kind == SKY_KIND_HDR_LIGHT
						   ? XwauHdrCube_LightPath(fields[1], paths[0], sizeof paths[0])
						   : XwauCubeFaces_Find(fields[1], paths);
	ImportHasher* hasher = found ? ImportHasher_Create() : NULL;
	if (!hasher)
		return false;
	const uint32_t numbers[] = { SKY_BAKE_VERSION, SKY_MAX_FACE_SIZE };
	ImportHasher_Add(hasher, numbers, sizeof numbers);
	ImportHasher_AddText(hasher, fields[0]);
	ImportHasher_AddText(hasher, fields[2]);
	bool ok = true;
	for (int i = 0; ok && i < count; ++i)
		ok = ImportHasher_AddFile(hasher, paths[i]);
	const ImportHash hash = ImportHasher_Finish(hasher);
	if (ok)
		*out = hash;
	return ok;
}

/* Records the files that a line of the skybox list made in the mod's texture
 * folder `folder`, so that the next import can reuse them. */
static void record_sky(ImportContext* ctx, const char* step, ImportHash inputs, const char* folder,
					   SkyKind kind) {
	char rel[3][IMPORT_PATH_CAP];
	const char* files[3];
	size_t count = 0;
	for (; count < 3 && kSkyKinds[kind].files[count]; ++count) {
		if (!PathFormat(rel[count], sizeof rel[count], "%s/%s", folder, kSkyKinds[kind].files[count]))
			return;
		files[count] = rel[count];
	}
	ImportReuse_Record(ctx, step, inputs, files, count, NULL);
}

typedef struct SkyGpu {
	AeronBcnGpu* encoder; /* is NULL when the CPU encodes the skies faster */
	ComputeGpu compute;   /* runs `envmap` */
	EnvmapGpu envmap;
	int jobs;
	char error[256]; /* stays empty until the GPU fails */
} SkyGpu;

static bool sky_gpu_result(SkyGpu* gpu, bool ok) {
	if (!ok && !gpu->error[0])
		SDL_strlcpy(gpu->error, SDL_GetError(), sizeof gpu->error);
	return ok;
}

static bool sky_gpu_open(const ImportContext* ctx, SkyGpu* gpu) {
	bool faster = false;
	if (!sky_gpu_result(gpu, (gpu->encoder = aeron_bcn_gpu_open(BCN_GPU_BC6H)) &&
								 ImportGpu_IsFaster(ctx, gpu->encoder, "BC6H", &faster)))
		return false;
	if (!faster) {
		aeron_bcn_gpu_close(gpu->encoder);
		gpu->encoder = NULL;
	}
	return sky_gpu_result(gpu, compute_gpu_open(&gpu->compute, envmap_gpu_formats()) &&
								   envmap_gpu_open(&gpu->envmap, &gpu->compute));
}

static void sky_gpu_close(SkyGpu* gpu) {
	envmap_gpu_close(&gpu->envmap);
	compute_gpu_close(&gpu->compute);
	aeron_bcn_gpu_close(gpu->encoder);
}

static bool encode_sky_on_gpu(void* context, const float* rgb, int size, int jobs, unsigned char* out) {
	SkyGpu* gpu = context;
	return sky_gpu_result(gpu, aeron_bcn_gpu_encode_bc6h_image(gpu->encoder, rgb, size, size, jobs, out));
}

static bool blur_sky_on_gpu(void* context, EnvCube* out, const EnvCube* src, unsigned count, int samples) {
	SkyGpu* gpu = context;
	return sky_gpu_result(gpu, envmap_gpu_ggx_prefilter(&gpu->envmap, out, src, count, samples, gpu->jobs));
}

/* Bakes one line of the skybox list into the folder `textures`. An overlay
 * doesn't need `gpu` to be open. */
static bool bake_sky(SkyKind kind, char* const fields[4], const char* textures, SkyGpu* gpu) {
	char out[3][IMPORT_PATH_CAP] = { "", "", "" };
	for (size_t i = 0; i < 3 && kSkyKinds[kind].files[i]; ++i)
		if (!PathFormat(out[i], sizeof out[i], "%s/%s", textures, kSkyKinds[kind].files[i]))
			return false;
	EnvBakeOptions bake;
	EnvBake_DefaultOptions(&bake);
	CubeFacePixels pixels = { .name = fields[1] };
	XwauCubeFaces faces = { 0 };
	XwauHdrLight light = { 0 };
	char err[1400];
	const bool read = kind == SKY_KIND_HDR_LIGHT ? XwauHdrCube_ReadLight(fields[1], &light, err, sizeof err)
												 : XwauCubeFaces_Read(fields[1], &faces, err, sizeof err);
	if (!read) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s", err);
		return false;
	}
	pixels.size = kind == SKY_KIND_HDR_LIGHT ? light.size : faces.size;
	for (int i = 0; i < 6; ++i) {
		pixels.rgba[i] = faces.rgba[i];
		pixels.rgb[i] = light.rgb[i];
	}
	bake.face_pixels = &pixels;
	switch (kind) {
		case SKY_KIND_SKY:
			bake.name = fields[2];
			bake.radiance_size = sky_face_size(pixels.size);
			bake.radiance_out = out[0];
			bake.diffuse_out = out[1];
			bake.specular_out = out[2];
			break;
		case SKY_KIND_HDR_SKY:
			bake.name = fields[2];
			bake.radiance_size = sky_face_size(pixels.size);
			bake.radiance_out = out[0];
			break;
		case SKY_KIND_HDR_LIGHT:
			bake.name = "hdr_light";
			if (bake.specular_size > light.size)
				bake.specular_size = light.size;
			bake.diffuse_out = out[0];
			bake.specular_out = out[1];
			break;
		case SKY_KIND_OVERLAY:
			bake.radiance_size = sky_face_size(pixels.size);
			bake.overlay_out = out[0];
			break;
	}
	EnvBakeResult result;
	if (kind == SKY_KIND_OVERLAY) {
		result = EnvBake_Overlay(&bake);
	} else {
		bake.jobs = gpu->jobs;
		if (gpu->encoder)
			bake.bc6h_encoder = (EnvBakeBc6hEncoder) { encode_sky_on_gpu, gpu, BCN_GPU_MIN_BLOCKS };
		bake.prefilter = blur_sky_on_gpu;
		bake.prefilter_context = gpu;
		result = EnvBake_Sky(&bake);
	}
	XwauCubeFaces_Free(&faces);
	XwauHdrCube_FreeLight(&light);
	return result == ENV_BAKE_OK;
}

/* Converts each line of the skybox list. Returns false when the GPU fails. */
static bool bake_skyboxes(ImportContext* ctx) {
	char path[IMPORT_PATH_CAP];
	size_t size = 0;
	char* text =
		PathFormat(path, sizeof path, "%s/skybox_folders.txt", ctx->work) ? ReadWholeFile(path, &size) : NULL;
	int baked = 0, reused = 0;
	/* The loop opens the GPU at the first sky that isn't reused. The overlays
	   stay on the CPU, because the GPU didn't make them faster. */
	SkyGpu gpu = { 0 };
	bool gpu_open = false;
	Aeron_AtomicStore(&ctx->progress->total, count_lines(text));
	const int jobs = ctx->cores < ENVMAP_MAX_JOBS ? ctx->cores : ENVMAP_MAX_JOBS;
	gpu.jobs = jobs;
	ktx2_set_zstd_threads(ctx->cores);
	for (char* line = text; line && *line && !gpu.error[0] && !Import_ShouldStop(ctx);) {
		char* end = strchr(line, '\n');
		if (end)
			*end = '\0';
		char* fields[4] = { line };
		for (int i = 1; i < 4 && fields[i - 1]; ++i) {
			fields[i] = strchr(fields[i - 1], '\t');
			if (fields[i])
				*fields[i]++ = '\0';
		}
		char textures[IMPORT_PATH_CAP];
		SkyKind kind;
		if (fields[3] && sky_kind(fields[0], &kind) &&
			PathFormat(textures, sizeof textures, "%s/%s", ctx->options->mod, fields[3]) &&
			MakeDirs(textures)) {
			char step[IMPORT_PATH_CAP];
			ImportHash inputs;
			const bool hashed =
				PathFormat(step, sizeof step, "sky/%s", fields[3]) && sky_inputs(kind, fields, &inputs);
			if (hashed && ImportReuse_Take(ctx, step, inputs, false)) {
				reused++;
				Import_Advance(ctx, 1, -1);
				line = end ? end + 1 : NULL;
				continue;
			}
			if (kind != SKY_KIND_OVERLAY && !gpu_open && !(gpu_open = sky_gpu_open(ctx, &gpu)))
				break;
			if (bake_sky(kind, fields, textures, &gpu)) {
				baked++;
				if (hashed)
					record_sky(ctx, step, inputs, fields[3], kind);
			} else {
				const char* folder = strrchr(fields[1], '/') ? strrchr(fields[1], '/') + 1 : fields[1];
				Import_Failed(ctx,
							  kind == SKY_KIND_OVERLAY ? "The overlay %s couldn't be converted."
													   : "The skybox %s couldn't be converted.",
							  folder);
			}
		} else if (line[0])
			Import_Failed(ctx, "The skybox list has a line that can't be read: \"%s\"", line);
		Import_Advance(ctx, 1, -1);
		line = end ? end + 1 : NULL;
	}
	ktx2_set_zstd_threads(1);
	free(text);
	sky_gpu_close(&gpu);
	if (gpu.error[0]) {
		Import_Failed(ctx, "The GPU can't convert the skyboxes: %s.", gpu.error);
		return false;
	}
	if (reused)
		ToolLog_Write(TOOL_LOG_INFO,
					  "Converted %d skies, sky lights and overlays, and reused %d from the previous import",
					  baked, reused);
	else
		ToolLog_Write(TOOL_LOG_INFO, "Converted %d skies, sky lights and overlays", baked);
	return true;
}

/* Sets how far the menu art or flight art phase is. */
static void bake_progress(void* user, int permille) { Import_Advance(user, 0, permille); }

static void bake_frontend(ImportContext* ctx) {
	BakeSpriteOptions sprites = { .out_root = ctx->options->mod,
								  .write_ktx2 = true,
								  .zstd = true,
								  .scale = true,
								  .bc7_quality = KTX2_BC7_QUALITY_MED,
								  .group_filter = -1 };
	const BakeXwauOptions options = { .sprites = &sprites,
									  .xwau_root = ctx->options->source,
									  .stock_root = ctx->options->game,
									  .progress = bake_progress,
									  .progress_user = ctx };
	BakeXwauStats stats = { 0 };
	ImportGpuBc7 bc7;
	if (!ImportGpuBc7_Begin(ctx, &bc7, "the menu art"))
		return;
	BakeSprites_BeginQueue(ctx->cores);
	const int baked = BakeXwau_RunFrontend(&options, &stats);
	stats.failures += BakeSprites_EndQueue();
	ImportGpuBc7_End(ctx, &bc7);
	const int ok = baked && stats.failures == 0;
	ToolLog_Write(
		TOOL_LOG_INFO,
		"Frontend art: %d atlases, %d HD frames, %d frames upscaled from standard images, %d files left "
		"to the original game's art, %d failures",
		stats.atlases, stats.hd_frames, stats.sd_frames, stats.unchanged, stats.failures);
	if (!ok)
		Import_Failed(ctx, "The menu art couldn't be converted.");
}

/* Computes the hash of the flight art's inputs outside the installation:
 * the stock effects file and FLIGHT_ART_BAKE_VERSION. reuse.c adds the
 * installation files that the flight art reads (ImportReuse_TrackInputs). */
static bool flight_inputs(const char* stock_effects, ImportHash* out) {
	ImportHasher* hasher = ImportHasher_Create();
	if (!hasher)
		return false;
	const uint32_t version = FLIGHT_ART_BAKE_VERSION;
	ImportHasher_Add(hasher, &version, sizeof version);
	const bool ok = ImportHasher_AddFile(hasher, stock_effects);
	const ImportHash hash = ImportHasher_Finish(hasher);
	if (ok)
		*out = hash;
	return ok;
}

/* Records the files that the flight art made, which are the mod's files
 * that are new since `before`. */
static void record_flight(ImportContext* ctx, ImportHash inputs_hash, const cJSON* before, cJSON* inputs) {
	char** files = NULL;
	size_t count = 0;
	if (!before || !inputs || !ImportReuse_NewFiles(ctx, before, &files, &count)) {
		cJSON_Delete(inputs);
		return;
	}
	ImportReuse_Record(ctx, FLIGHT_ART_STEP, inputs_hash, (const char* const*)files, count, inputs);
	FreeList(files, count);
}

static void bake_flight(ImportContext* ctx) {
	char stock_effects[IMPORT_PATH_CAP];
	int* animated = NULL;
	int animated_count = 0;
	if (!PathFormat(stock_effects, sizeof stock_effects, "%s/remaster/effects/effects.yaml",
					ctx->options->resources) ||
		!ImportFlipbooks_AnimatedGroups(stock_effects, &animated, &animated_count)) {
		Import_Failed(ctx, "The stock effects file %s can't be read.", stock_effects);
		return;
	}
	ImportHash inputs_hash;
	const bool hashed = flight_inputs(stock_effects, &inputs_hash);
	if (hashed && ImportReuse_Take(ctx, FLIGHT_ART_STEP, inputs_hash, true)) {
		free(animated);
		ToolLog_Write(TOOL_LOG_INFO, "Flight art: reused from the previous import");
		return;
	}
	ImportGpuBc7 bc7;
	if (!ImportGpuBc7_Begin(ctx, &bc7, "the flight art")) {
		free(animated);
		return;
	}
	cJSON* before = hashed ? ImportReuse_ListMod(ctx) : NULL;
	if (before)
		ImportReuse_TrackInputs(ctx);
	BakeSpriteOptions sprites = { .out_root = ctx->options->mod,
								  .write_ktx2 = true,
								  .zstd = true,
								  .scale = true,
								  .bc7_quality = KTX2_BC7_QUALITY_MED,
								  .group_filter = -1 };
	const BakeXwauFlightOptions options = { .sprites = &sprites,
											.xwau_root = ctx->options->source,
											.planet_max = 0,
											.threads = ctx->cores,
											.animated_groups = animated,
											.animated_group_count = animated_count,
											.progress = bake_progress,
											.progress_user = ctx };
	BakeXwauFlightStats stats = { 0 };
	BakeSprites_BeginQueue(ctx->cores);
	const int baked = BakeXwau_RunFlight(&options, &stats);
	stats.failures += BakeSprites_EndQueue();
	ImportGpuBc7_End(ctx, &bc7);
	cJSON* inputs = before ? ImportReuse_StopTracking(ctx) : NULL;
	free(animated);
	int ok = baked && stats.failures == 0;
	char effects[IMPORT_PATH_CAP];
	if (ok && stats.flipbook_group_count > 0 &&
		(!PathFormat(effects, sizeof effects, "%s/flight/effects/effects.yaml", ctx->options->mod) ||
		 !ImportFlipbooks_WriteEffects(stock_effects, effects, stats.flipbook_groups,
									   stats.flipbook_group_count)))
		ok = 0;
	free(stats.flipbook_groups);
	if (ok)
		record_flight(ctx, inputs_hash, before, inputs);
	else
		cJSON_Delete(inputs);
	cJSON_Delete(before);
	ToolLog_Write(TOOL_LOG_INFO,
				  "Flight art: %d atlases with %d images, %d flat flipbooks, %d mission art folders, %d "
				  "flight font tiers, %d failures",
				  stats.atlases, stats.images, stats.flipbooks, stats.mission_art, stats.font_tiers,
				  stats.failures);
	if (!ok)
		Import_Failed(ctx, "The flight art couldn't be converted.");
}

/* ---- The import --------------------------------------------------------- */

static void summary(ImportContext* ctx, XwaModImportResult result, uint64_t start) {
	XwaModImportProgress* progress = ctx->progress;
	const int seconds = (int)((Aeron_NowUs() - start) / 1000000);
	static const char* const results[] = { "Import finished", "Import cancelled", "Import stopped" };
	ToolLog_Write(TOOL_LOG_INFO, "%s in %dm %02ds: %d failures, %d warnings", results[result], seconds / 60,
				  seconds % 60, Aeron_AtomicLoad(&progress->failures), Aeron_AtomicLoad(&progress->warnings));
	for (int i = 0; i < XWA_MOD_IMPORT_PHASE_COUNT; ++i) {
		const int cost = Aeron_AtomicLoad(&progress->phase_cost[i]);
		const int ms = Aeron_AtomicLoad(&progress->phase_ms[i]);
		if (ms && cost)
			ToolLog_Write(TOOL_LOG_INFO, "  %s: %.1f s (estimated %.1f s)", kPhaseNames[i], ms / 1000.0,
						  cost / 1000.0);
		else if (ms)
			ToolLog_Write(TOOL_LOG_INFO, "  %s: %.1f s", kPhaseNames[i], ms / 1000.0);
	}
	if (progress->failed_count)
		ToolLog_Write(TOOL_LOG_INFO, "Failed:");
	for (size_t i = 0; i < progress->failed_count; ++i)
		ToolLog_Write(TOOL_LOG_INFO, "  %s", progress->failed[i]);
}

/* Reads the weights files of the networks that the options use. */
static bool read_networks(ImportContext* ctx) {
	const XwaModImportOptions* options = ctx->options;
	struct {
		bool used;
		const char* name;
		char** bytes;
		size_t* size;
	} const networks[] = {
		{ options->restore_textures, TEXTURE_RESTORE_WEIGHTS, &ctx->restore_weights,
		  &ctx->restore_weights_size },
		{ options->bake_cockpit_light || options->bake_interior_light || options->bake_ship_light,
		  AERON_EMISSIVE_LIGHT_DENOISER, &ctx->denoiser_weights, &ctx->denoiser_weights_size },
	};
	char path[IMPORT_PATH_CAP];
	for (size_t i = 0; i < sizeof networks / sizeof *networks; ++i) {
		if (!networks[i].used)
			continue;
		if (!Import_NetworkPath(options, networks[i].name, path, sizeof path) ||
			!(*networks[i].bytes = ReadWholeFile(path, networks[i].size))) {
			Import_Failed(ctx, "The network weights file %s can't be read. Reinstall OpenXWA.",
						  networks[i].name);
			return false;
		}
	}
	if (ctx->denoiser_weights)
		aeron_emissive_light_denoiser_hash(ctx->denoiser_weights, ctx->denoiser_weights_size,
										   ctx->denoiser_hash);
	return true;
}

/* Returns whether every model was converted and passed the material
 * check. */
static bool all_cooked(const ImportModel* models, size_t count) {
	for (size_t i = 0; i < count; ++i)
		if (!models[i].cooked)
			return false;
	return true;
}

/* Runs the phases, and returns how the import ended. */
static XwaModImportResult run_phases(ImportContext* ctx, ImportAuthoring* authoring) {
	const XwaModImportOptions* options = ctx->options;
	ImportModel* models = NULL;
	size_t count = 0;
	if (!prepare(ctx) || !read_networks(ctx) ||
		(options->authoring && !ImportAuthoring_Load(authoring, options->authoring)) ||
		!ImportModels_List(ctx, &models, &count))
		return XWA_MOD_IMPORT_STOPPED;
	if (options->restore_textures)
		ImportTextures_FindStopped(ctx);
	SetReportProgram("xwau");
	const bool skyboxes = skybox_list(ctx);
	if (Import_ShouldStop(ctx)) {
		ImportModels_Free(models, count);
		return XWA_MOD_IMPORT_STOPPED;
	}
	ImportHash models_hash = { 0 };
	const bool hashed = ImportModels_Hash(ctx, models, count, &models_hash);
	const bool reused = hashed && ImportModels_Reuse(ctx, models, count, models_hash);
	if (Import_ShouldStop(ctx)) {
		ImportModels_Free(models, count);
		return XWA_MOD_IMPORT_STOPPED;
	}
	estimate_costs(ctx, models, count, skyboxes, reused);

	/* Lists the mod's files before the models phase, to find the files that
	   the phase makes and record them for the next import. */
	cJSON* before = hashed && !reused ? ImportReuse_ListMod(ctx) : NULL;
	bool converted = true;
	if (!reused && options->restore_textures) {
		Import_BeginPhase(ctx, XWA_MOD_IMPORT_TEXTURES, 0);
		if (!ImportTextures_Run(ctx, models, count, options->authoring ? authoring : NULL, &ctx->restored)) {
			cJSON_Delete(before);
			ImportModels_Free(models, count);
			return XWA_MOD_IMPORT_STOPPED;
		}
	} else if (!reused) {
		ToolLog_Write(TOOL_LOG_INFO, "Texture restoration is turned off, so it was skipped.");
	}
	if (!reused) {
		Import_BeginPhase(ctx, XWA_MOD_IMPORT_MODELS, (int)count);
		converted = ImportModels_Run(ctx, models, count, options->authoring ? authoring : NULL);
		ImportTextures_Free(ctx->restored);
		ctx->restored = NULL;
	}
	char** made = NULL;
	size_t made_count = 0;
	const bool record = before && converted && all_cooked(models, count) &&
						ImportReuse_NewFiles(ctx, before, &made, &made_count);
	cJSON_Delete(before);
	for (size_t i = 0; i < count; ++i) {
		if (models[i].failed)
			Import_ListFailed(ctx, "The model %s couldn't be imported: %s.", models[i].key, models[i].failed);
		if (models[i].files) {
			char rel[IMPORT_PATH_CAP];
			if (PathFormat(rel, sizeof rel, "models/%s", models[i].key)) {
				ImportAuthoring_Set(authoring, rel, models[i].files);
				models[i].files = NULL;
			}
		}
	}
	if (options->authoring)
		ImportAuthoring_Save(authoring);
	if (converted && !Import_ShouldStop(ctx)) {
		Import_BeginPhase(ctx, XWA_MOD_IMPORT_EFFECTS, 0);
		effects(ctx, models, count, options->authoring ? authoring : NULL);
	}
	/* Record the models step before the light phases. They write into its
	   models, and update its record. */
	if (record && !Import_ShouldStop(ctx))
		ImportReuse_Record(ctx, MODELS_STEP, models_hash, (const char* const*)made, made_count, NULL);
	FreeList(made, made_count);
	if (converted && !Import_ShouldStop(ctx)) {
		if (options->bake_cockpit_light)
			Import_BeginPhase(ctx, XWA_MOD_IMPORT_EMISSIVE_LIGHT, 0);
		else
			ToolLog_Write(TOOL_LOG_INFO, "The cockpit light bake is turned off, so it was skipped.");
		ImportEmissiveLight_Run(ctx, models, count, reused);
	}
	ImportModels_Free(models, count);
	if (!converted)
		return XWA_MOD_IMPORT_STOPPED;

	SetReportProgram("xwau");
	if (!Import_ShouldStop(ctx)) {
		Import_BeginPhase(ctx, XWA_MOD_IMPORT_CRAFT, 0);
		craft(ctx);
	}
	if (!Import_ShouldStop(ctx)) {
		Import_BeginPhase(ctx, XWA_MOD_IMPORT_MISSIONS, 0);
		if (!missions(ctx))
			return XWA_MOD_IMPORT_STOPPED;
		ImportVrHands_Run(ctx);
	}
	if (!Import_ShouldStop(ctx)) {
		Import_BeginPhase(ctx, XWA_MOD_IMPORT_SKYBOXES, 0);
		if (skyboxes && !bake_skyboxes(ctx))
			return XWA_MOD_IMPORT_STOPPED;
	}
	if (!Import_ShouldStop(ctx)) {
		Import_BeginPhase(ctx, XWA_MOD_IMPORT_HANGARS, 0);
		XwauGameTables* stock = ImportStockTables_Create(options->game);
		if (!stock || !XwauHangars_Write(options->source, stock, &ctx->names, options->game, options->mod))
			Import_Failed(ctx, "The hangars couldn't be imported.");
		XwauGameTables_Free(stock);
	}
	if (!Import_ShouldStop(ctx)) {
		if (options->bake_interior_light)
			Import_BeginPhase(ctx, XWA_MOD_IMPORT_INTERIOR_LIGHT, 0);
		else
			ToolLog_Write(TOOL_LOG_INFO, "The interior light bake is turned off, so it was skipped.");
		ImportInteriorLight_Run(ctx, reused);
	}
	if (!Import_ShouldStop(ctx)) {
		if (options->bake_ship_light)
			Import_BeginPhase(ctx, XWA_MOD_IMPORT_SHIP_LIGHT, 0);
		else
			ToolLog_Write(TOOL_LOG_INFO, "The ship light bake is turned off, so it was skipped.");
		ImportShipLight_Run(ctx, reused);
	}
	if (!Import_ShouldStop(ctx)) {
		Import_BeginPhase(ctx, XWA_MOD_IMPORT_FRONTEND, 0);
		bake_frontend(ctx);
	}
	if (!Import_ShouldStop(ctx)) {
		Import_BeginPhase(ctx, XWA_MOD_IMPORT_FLIGHT, 0);
		bake_flight(ctx);
	}
	if (!Import_ShouldStop(ctx)) {
		Import_BeginPhase(ctx, XWA_MOD_IMPORT_COPIES, 0);
		ImportCopies_Run(ctx);
	}
	if (Import_ShouldStop(ctx))
		return XWA_MOD_IMPORT_STOPPED;
	Import_BeginPhase(ctx, XWA_MOD_IMPORT_FINISH, 0);
	if (options->restore_textures)
		ImportTextures_Keep(ctx);
	if (!ImportReuse_Save(ctx))
		ToolLog_Write(TOOL_LOG_WARNING, "Can't write the list of files that the next import can reuse");
	if (!write_mod_yaml(ctx, true)) {
		Import_Failed(ctx, "%s/mod.yaml can't be written.", options->mod);
		return XWA_MOD_IMPORT_STOPPED;
	}
	return XWA_MOD_IMPORT_OK;
}

XwaModImportResult XwaModImport_Run(const XwaModImportOptions* options, XwaModImportProgress* progress) {
	ImportContext ctx = {
		.options = options,
		.progress = progress,
		.light_downloads = { .what = "The baked light",
							 .without =
								 "The light will be baked on this computer for the rest of the import." },
	};
	ImportStockTables_Names(&ctx.names);
	ImportStockTables_Values(&ctx.stock_values);
	ImportAuthoring authoring = { 0 };
	const uint64_t start = Aeron_NowUs();
	ctx.phase_start = start;
	ctx.cores = SDL_GetNumLogicalCPUCores();
	if (ctx.cores < 1)
		ctx.cores = 1;
	ImportLog_Open(progress, options);
	ClearReportFatal();
	/* The installation and the game folder don't change during the import,
	   so each of their folders is read once. */
	Xwau_SetFolderCache(true);

	XwaModImportResult result = run_phases(&ctx, &authoring);
	if (ReportFatalMessage()) {
		Import_ListFailed(&ctx, "The mod can't be imported as it is: %s.", ReportFatalMessage());
		Aeron_AtomicAdd(&progress->failures, 1);
		result = XWA_MOD_IMPORT_STOPPED;
	}
	if (result == XWA_MOD_IMPORT_OK)
		Import_Advance(&ctx, 0, 1000);
	else if (result == XWA_MOD_IMPORT_STOPPED && Import_Cancelled(&ctx))
		result = XWA_MOD_IMPORT_CANCELLED;
	ImportReuse_Close(&ctx);
	Xwau_SetFolderCache(false);
	/* An import that doesn't finish keeps the mod that it replaced and the
	   textures that it restored, for the next import to reuse. */
	if (ctx.work[0] &&
		!(result == XWA_MOD_IMPORT_OK ? RemoveTree(ctx.work) : clear_folder(ctx.work, kKeptWork)))
		ToolLog_Write(TOOL_LOG_WARNING, "Can't delete %s", ctx.work);
	ImportAuthoring_Free(&authoring);
	free(ctx.restore_weights);
	free(ctx.denoiser_weights);
	XwauUsedLooks_Free(&ctx.used_looks);
	XwauObjects_FreeRenames(&ctx.names);
	end_phase(&ctx);
	ReportUnsupportedSummary();
	summary(&ctx, result, start);
	SetReportProgram(NULL);
	ImportLog_Close(progress);
	Aeron_AtomicStore(&progress->result, result);
	Aeron_AtomicStore(&progress->finished, 1);
	return result;
}
