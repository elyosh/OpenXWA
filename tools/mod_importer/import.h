#ifndef XWA_MOD_IMPORT_H
#define XWA_MOD_IMPORT_H

/*
 * The mod importer's engine. It imports an XWA Upgrade installation, such as
 * XWAU or a TFTC release, into an OpenXWA mod folder, in one process.
 *
 * The import runs in phases on the calling thread. The models are converted
 * and cooked by a pool of worker threads. The messages of the tool libraries,
 * and everything that the import's threads log through SDL, go to
 * <mod>/import.log, to the log lines of the progress, and to the `echo`
 * callback when there is one. A program that doesn't call Aeron_Init calls
 * Aeron_LogInstallOutput first, or the SDL lines go to its own log.
 *
 * The import stops at the first failure. The importer writes a mod.yaml with
 * the mod format version (xwa_app/mod_format.h) and `complete: false` at the
 * start, and sets `complete: true` when every phase has run. The game doesn't
 * use a mod that isn't complete. The importer only replaces a folder that
 * isn't empty when its mod.yaml comes from the importer and `replace` is
 * set. The work files go in <mod>/.import/, which is deleted at the end.
 *
 * The slow steps reuse the previous import's files when their inputs
 * haven't changed (reuse.c). The previous import is either `previous` or the
 * mod that the import replaces in its own folder. That mod is moved to
 * <mod>/.import/previous until the import completes. The restored 8-bit
 * textures are kept apart, in <mod>/restored_textures.bin, so that an import
 * that converts the models again doesn't have to restore them again
 * (restore_textures.c).
 *
 * With an authoring folder ("Keep authoring files"), the glTF models and the
 * effect library sources are kept there for editing, and the mod is cooked
 * from them. An entry that the user edited since the last import, or that
 * the importer didn't write, is kept as it is.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "tool_log.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct XwaModImportOptions {
	const char* source;       /* the XWA Upgrade installation */
	const char* game;         /* the original game's data folder */
	const char* mod;          /* the mod folder */
	const char* name;         /* the mod's name, for mod.yaml */
	const char* authoring;    /* the authoring folder, or NULL */
	const char* resources;    /* OpenXWA's resource folder, which holds assets/fonts */
	bool replace;             /* replace a mod folder that the importer made */
	const char* previous;     /* an earlier import of the mod in another folder, or NULL */
	bool bake_cockpit_light;  /* bake the light from cockpit screens and lamps (slow) */
	bool bake_interior_light; /* bake the light of hangars and other interiors from their lit surfaces */
	bool bake_ship_light;     /* bake the light and the sky occlusion of the ships' hulls */
	bool restore_textures;    /* restore the colors of the models' 8-bit textures */
	/* Download texture corrections from `textures_url`, and only run the network
	   on the textures that have none there (restored_set.h). */
	bool download_textures;
	const char* textures_url; /* points to a server or a folder (download.c), or is NULL */
	/* Use the light packs in `light_url` instead of baking, for the models
	   that have one there (light_source.c). */
	bool download_light;
	const char* light_url;   /* the folder that holds the light packs, or NULL */
	int jobs;                /* models converted at once; 0: half the CPU cores */
	int zstd_level;          /* of the models' textures; 0: the cook's default */
	const char* const* only; /* only import these models (lower-case keys) */
	size_t only_count;
	/* Receives each log line as it is written, from any thread. It must not
	   log: it is called while the log's lock is held. */
	ToolLogSink echo;
	void* echo_user;
} XwaModImportOptions;

typedef enum XwaModImportPhase {
	XWA_MOD_IMPORT_PREPARE,
	XWA_MOD_IMPORT_TEXTURES,
	XWA_MOD_IMPORT_MODELS,
	XWA_MOD_IMPORT_EFFECTS,
	XWA_MOD_IMPORT_EMISSIVE_LIGHT,
	XWA_MOD_IMPORT_CRAFT,
	XWA_MOD_IMPORT_MISSIONS,
	XWA_MOD_IMPORT_SKYBOXES,
	XWA_MOD_IMPORT_HANGARS,
	XWA_MOD_IMPORT_INTERIOR_LIGHT,
	XWA_MOD_IMPORT_SHIP_LIGHT,
	XWA_MOD_IMPORT_FRONTEND,
	XWA_MOD_IMPORT_FLIGHT,
	XWA_MOD_IMPORT_COPIES,
	XWA_MOD_IMPORT_FINISH,
	XWA_MOD_IMPORT_PHASE_COUNT,
} XwaModImportPhase;

typedef enum XwaModImportResult {
	XWA_MOD_IMPORT_OK,        /* every phase ran with no failure */
	XWA_MOD_IMPORT_CANCELLED, /* stopped by `cancel` */
	XWA_MOD_IMPORT_STOPPED,   /* stopped by a failure */
} XwaModImportResult;

typedef struct XwaModImportLogRing XwaModImportLogRing;

/* The state of an import, shared with the threads that follow it. The ints
 * are read with Aeron_AtomicLoad. Set `cancel` with Aeron_AtomicStore to stop
 * the import. The rest is only valid once `finished` is set. */
typedef struct XwaModImportProgress {
	volatile int cancel;
	volatile int phase;  /* XwaModImportPhase */
	volatile int done;   /* items done in the phase */
	volatile int total;  /* items in the phase; 0 when it has no count */
	volatile int weight; /* how far the phase is, from 0 to 1000 */
	volatile int failures;
	volatile int warnings;
	volatile int errors;
	volatile int finished;
	volatile int result; /* XwaModImportResult */
	/* How long each phase should take, in ms, estimated before the models
	   phase starts. It doesn't change after that. */
	volatile int phase_cost[XWA_MOD_IMPORT_PHASE_COUNT];
	volatile int phase_ms[XWA_MOD_IMPORT_PHASE_COUNT]; /* how long each finished phase took */
	/* The last value of XwaModImport_Overall. Only that call uses it. */
	int overall_shown;
	char** failed; /* what failed, one line each */
	size_t failed_count;
	char** error_lines; /* the first error lines of the log, in order */
	size_t error_line_count;
	XwaModImportLogRing* log;
} XwaModImportProgress;

/* What XwaModImport_Detect finds in an installation. */
typedef struct XwaModImportInstall {
	char name[256]; /* the name of the mod that it holds */
	size_t models;  /* its .opt files in FlightModels */
} XwaModImportInstall;

typedef enum XwaModImportCheck {
	XWA_MOD_IMPORT_CHECK_OK,
	XWA_MOD_IMPORT_CHECK_REPLACE, /* the mod folder has a mod made by the importer, and `replace` isn't set */
	XWA_MOD_IMPORT_CHECK_INVALID,
} XwaModImportCheck;

/* Whether `source` is an XWA Upgrade installation: XWINGALLIANCE.EXE at its
 * top, FlightModels/ with at least one .opt, and Hooks.ini or
 * XWAUVersion.txt. Fills `info`, or writes the reason into `error`. */
bool XwaModImport_Detect(const char* source, XwaModImportInstall* info, char* error, size_t error_cap);

/* The folder of the mod `name` in the mods folder `mods`: <mods>/<name>, with
 * the name in lower case and other characters than letters, digits, '.' and
 * '-' replaced by '-'. A '.' at the start is replaced by '-' too: those
 * folders hold the staging and trash folders of the mods. */
bool XwaModImport_ModFolder(const char* mods, const char* name, char* out, size_t cap);

/* Whether folder `dir` holds a mod that the importer made. */
bool XwaModImport_IsImported(const char* dir);

/* Deletes folder `dir` if it holds a mod that the importer made. Returns
 * false when it doesn't, or when some files can't be deleted. mod.yaml is
 * deleted last, so a folder that is only partly deleted is still a mod that
 * can be deleted again, or replaced by an import. */
bool XwaModImport_Delete(const char* dir);

/* Checks the options before an import. Writes the reason into `error` when
 * it doesn't return XWA_MOD_IMPORT_CHECK_OK. */
XwaModImportCheck XwaModImport_Check(const XwaModImportOptions* options, char* error, size_t error_cap);

/* Sets up and frees a progress. */
bool XwaModImport_ProgressInit(XwaModImportProgress* progress);
void XwaModImport_ProgressFree(XwaModImportProgress* progress);

/* Runs the import. Sets `progress->finished` at the end, and returns the
 * result. */
XwaModImportResult XwaModImport_Run(const XwaModImportOptions* options, XwaModImportProgress* progress);

/* The overall progress, from 0 to 1000: the time since the import started,
 * divided by that time plus the estimated time left. It never goes back.
 * Call it from one thread only. */
int XwaModImport_Overall(XwaModImportProgress* progress, uint64_t elapsed_us);

/* The estimated time left, in microseconds, from the time since the import
 * started. It starts from the estimated cost of each phase, and corrects them
 * with how fast the phases run on this computer. Returns -1 when it is too
 * early for an estimate. */
long long XwaModImport_Remaining(XwaModImportProgress* progress, uint64_t elapsed_us);

/* The phase's name for a progress line, such as "Converting models". */
const char* XwaModImport_PhaseName(XwaModImportPhase phase);

/* Calls `fn` for each log line kept since line number `*next`, then sets
 * `*next` past the last one. The progress keeps the last 2,000 lines. Can be
 * called from any thread during the import. `fn` must not log: it is called
 * while the log's lock is held, and a line logged by an import thread waits
 * for that lock. */
void XwaModImport_ReadLog(XwaModImportProgress* progress, unsigned long long* next, ToolLogSink fn,
						  void* user);

/* Exports the light packs of the mod in folder `mod`, which an import made,
 * into `folder`, to publish them: one file per light bake, named after the
 * bake's key, and a list of them (light_export.c). It runs no
 * import and no bake. A pack that is already in `folder` is kept. With
 * `only`, it exports the packs of these models (lower-case keys) and writes
 * no list. Messages go to the tool log. Returns false when a pack couldn't
 * be written. */
bool XwaModImport_ExportLight(const char* mod, const char* folder, const char* const* only,
							  size_t only_count);

/* Adds the texture corrections of the imported mod `mod` to the set in
 * `folder`, to publish them (restored_set.h). `resources` is OpenXWA's resource
 * folder. Writes its messages to the tool log. Returns false when the export
 * fails. */
bool XwaModImport_ExportTextures(const char* mod, const char* folder, const char* resources);

#ifdef __cplusplus
}
#endif

#endif /* XWA_MOD_IMPORT_H */
