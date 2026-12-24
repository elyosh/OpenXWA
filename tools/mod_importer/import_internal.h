#ifndef XWA_MOD_IMPORT_INTERNAL_H
#define XWA_MOD_IMPORT_INTERNAL_H

/* What the parts of the import engine share. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cJSON.h"
#include "import.h"
#include "opt.h"
#include "util.h"
#include "xwau_game_tables.h"
#include "xwau_mission_files.h"
#include "xwau_names.h"

#define IMPORT_PATH_CAP 4096
#define IMPORT_KEY_CAP 256
/* How the messages of the effect library builder start. */
#define IMPORT_LIBRARY_TAG "[aeron_gltf_cook] library"

struct AeronBcnGpu; /* bcn_gpu.h */
typedef struct ImportReuse ImportReuse;

/* Tracks the downloads of one kind of file (download.c). */
typedef struct ImportDownloads {
	const char* what;      /* starts a message, such as "The baked light" */
	const char* without;   /* says in a sentence what the import does without these files */
	volatile int stopped;  /* is set when the import stops asking the server */
	volatile int failures; /* counts the failures in a row */
} ImportDownloads;

typedef struct ImportRestored ImportRestored;

/* Which processor encodes the large BC7 textures. */
typedef enum ImportBc7Processor {
	IMPORT_BC7_NOT_MEASURED,
	IMPORT_BC7_GPU,
	IMPORT_BC7_CPU,
} ImportBc7Processor;

/* One import. */
typedef struct ImportContext {
	const XwaModImportOptions* options;
	XwaModImportProgress* progress;
	char work[IMPORT_PATH_CAP]; /* <mod>/.import */
	/* `campaign` is written to mod.yaml. It is "" when the mod has the stock
	   game's tour of duty. */
	char campaign[33];
	/* This is set when this import has its own pilots and replaces one that
	   used the stock game's pilots. */
	bool pilots_were_shared;
	int cores;
	uint64_t phase_start; /* in microseconds */
	/* The game's names. The craft phase adds the mod's object type
	   renames. */
	XwauNames names;
	/* Stock values. The writers only write values that differ from them. */
	XwauStockValues stock_values;
	/* The missions phase lists the object profiles that the missions pick.
	   The ship light phase bakes a light for each of them. */
	XwauUsedLooks used_looks;
	ImportReuse* reuse; /* reuse.c */
	/* Holds the restored 8-bit textures for the models phase
	   (restore_textures.c). NULL when there are none. */
	ImportRestored* restored;
	/* Hold the weights files of the networks that the options use (cnn.h).
	   The import reads them at the start. NULL when the option is off. */
	char* restore_weights;
	size_t restore_weights_size;
	char* denoiser_weights;
	size_t denoiser_weights_size;
	/* Hashes the denoiser's weights, for the keys of the light bakes. */
	uint64_t denoiser_hash[2];
	ImportDownloads light_downloads; /* tracks the light packs (light_source.c) */
	/* The faster processor for BC7. The first ImportGpuBc7_Begin measures it. */
	ImportBc7Processor bc7_processor;
} ImportContext;

/* Whether the import was cancelled. */
bool Import_Cancelled(ImportContext* ctx);

/* Whether the import should stop: it was cancelled, something failed, or a
   ReportFatal was made. */
bool Import_ShouldStop(ImportContext* ctx);

/* Starts a phase with `total` items (0: no count). */
void Import_BeginPhase(ImportContext* ctx, XwaModImportPhase phase, int total);

/* Counts `items` more items done, and sets how far the phase is, from 0 to
 * 1000. A negative `weight` takes it from the item count. */
void Import_Advance(ImportContext* ctx, int items, int weight);

/* Counts a failure and logs it as an error. The import stops at the next
 * check, as the mod would be broken. The text is also listed in the summary.
 * Only the thread that runs the import calls it. */
UTIL_PRINTF(2, 3) void Import_Failed(ImportContext* ctx, const char* format, ...);

/* Lists a failure that a worker already counted and logged. */
UTIL_PRINTF(2, 3) void Import_ListFailed(ImportContext* ctx, const char* format, ...);

/* Copies file `from` to `to`, replacing it. Reports a failure. */
bool Import_CopyFile(const char* from, const char* to);

/* Moves `from` to `to`, which must not exist. */
bool Import_Rename(const char* from, const char* to);

/* Finds the entry `name` of folder `dir` in any case. Returns false when the
 * folder has no such file (`want_dir` false) or folder (`want_dir` true). */
bool Import_FindNoCase(const char* dir, const char* name, bool want_dir, char* out, size_t cap);

/* ---- The log ------------------------------------------------------------ */

XwaModImportLogRing* ImportLog_CreateRing(void);
void ImportLog_FreeRing(XwaModImportLogRing* ring);

/* Sends the tool log, and what the calling thread and the threads it starts
 * log through SDL, to the ring and to the echo callback of the options. Call
 * it and ImportLog_Close on the same thread. */
void ImportLog_Open(XwaModImportProgress* progress, const XwaModImportOptions* options);
/* Also writes the log to file `path`. */
bool ImportLog_SetFile(XwaModImportProgress* progress, const char* path);
void ImportLog_Close(XwaModImportProgress* progress);

/* ---- The authoring folder ----------------------------------------------- */

/* The manifest of an authoring folder, import.json. For each entry that the
 * importer wrote (models/<key>, effects/<library>, effects/surface_effects.yaml), it
 * lists the entry's files with their size and modification time. */
typedef struct ImportAuthoring {
	char folder[IMPORT_PATH_CAP];
	cJSON* entries; /* rel -> { file: [size, time in microseconds] } */
} ImportAuthoring;

typedef enum ImportAuthoringState {
	IMPORT_AUTHORING_MISSING,  /* the entry isn't there: import it */
	IMPORT_AUTHORING_IMPORTED, /* as the importer wrote it: replace it */
	IMPORT_AUTHORING_EDITED,   /* changed since the importer wrote it: keep it */
	IMPORT_AUTHORING_AUTHORED, /* the importer didn't write it: keep it */
} ImportAuthoringState;

/* Reads <folder>/import.json, or starts an empty manifest. */
bool ImportAuthoring_Load(ImportAuthoring* authoring, const char* folder);
void ImportAuthoring_Free(ImportAuthoring* authoring);

/* The state of entry `rel`. Only reads the manifest, so workers can call it
 * at the same time. */
ImportAuthoringState ImportAuthoring_State(const ImportAuthoring* authoring, const char* rel);

/* Replaces entry `rel` with the file or folder `staged`, and returns the list
 * of its files for ImportAuthoring_Set. Returns NULL on failure, reported. */
cJSON* ImportAuthoring_Place(const ImportAuthoring* authoring, const char* staged, const char* rel);

/* Records the files of entry `rel`, which takes `files`. */
void ImportAuthoring_Set(ImportAuthoring* authoring, const char* rel, cJSON* files);

/* Writes <folder>/import.json. */
bool ImportAuthoring_Save(const ImportAuthoring* authoring);

/* Whether a file is left out of an entry: the folder files of the OS, and
 * the swap, lock and backup files of editors. */
bool ImportAuthoring_Ignored(const char* name);

/* ---- Reusing the previous import (reuse.c) ------------------------------ */

/* A hash of a step's inputs. */
typedef struct ImportHash {
	uint64_t low, high;
} ImportHash;

typedef struct ImportHasher ImportHasher;

/* Returns NULL when out of memory. */
ImportHasher* ImportHasher_Create(void);
void ImportHasher_Add(ImportHasher* hasher, const void* bytes, size_t size);
/* Adds `text` with its terminating zero, so that two texts in a row can't
 * hash like one. */
void ImportHasher_AddText(ImportHasher* hasher, const char* text);
/* Adds the size and contents of `path`, or a size of -1 if the file doesn't
 * exist. Returns false on a read error. */
bool ImportHasher_AddFile(ImportHasher* hasher, const char* path);
/* Returns the hash, and frees the hasher. */
ImportHash ImportHasher_Finish(ImportHasher* hasher);

/* Adds to `hasher` the files that give the installation's name and
 * version, such as mod-version-XWAU-XWAU.txt (import.c). Returns false if
 * the installation has none of them, or on a read error. */
bool Import_HashVersion(const char* source, ImportHasher* hasher);

/* Reads the import_hashes.json of the previous imports: the one in
 * XwaModImportOptions.previous, and the one in `kept`, the folder that holds
 * the mod that this import replaces in its own folder (or NULL). Returns
 * false when out of memory. */
bool ImportReuse_Open(ImportContext* ctx, const char* kept);
void ImportReuse_Close(ImportContext* ctx);

/* Reads the import_hashes.json of the mod in `folder`. Returns its JSON,
 * which the caller deletes, and sets *steps to its steps. Returns NULL when
 * the folder has no list that this version can read. */
cJSON* ImportReuse_ReadList(const char* folder, const cJSON** steps);
/* Returns whether file `path` still has the size and time in `record`, a
 * value of a step's `files`. */
bool ImportReuse_FileUnchanged(const char* path, const cJSON* record);

/* Returns whether a previous import made `step`, which means the step will
 * probably be reused. Used to estimate the phases' costs. */
bool ImportReuse_Has(ImportContext* ctx, const char* step);

/* If a previous import made `step` from inputs with hash `hash`, and the
 * files it made haven't changed since, copies or moves these files into the
 * mod and returns true. With `tracked`, the installation files that the step
 * read last time are hashed again and combined with `hash` first. Can be
 * called from several threads at once. */
bool ImportReuse_Take(ImportContext* ctx, const char* step, ImportHash hash, bool tracked);

/* Like ImportReuse_Take, but leaves the files where they are and records
 * nothing. Sets `path` to where the previous import has `file` (a path in
 * the mod), or to "" when the step didn't make that file. Can be called from
 * several threads at once. */
bool ImportReuse_Find(ImportContext* ctx, const char* step, ImportHash hash, const char* file, char* path,
					  size_t cap);

/* Records that `step` made `files` (paths in the mod) from inputs with hash
 * `hash`. When `inputs` isn't NULL, it is the list from
 * ImportReuse_StopTracking: the hash of these files is combined with `hash`,
 * and the function takes ownership of the list. Can be called from several
 * threads at once. */
void ImportReuse_Record(ImportContext* ctx, const char* step, ImportHash hash, const char* const* files,
						size_t count, cJSON* inputs);

/* Like ImportReuse_Take, for a step whose files another step already put in
 * the mod, such as the interior light of a hangar whose model the models
 * step reused. If a previous import made `step` from inputs with hash
 * `hash`, keeps its record with the files' new size and time, and returns
 * true. The files aren't copied or moved. Sets *has_files, which may be
 * NULL, to whether the step made any file. Can be called from several
 * threads at once. */
bool ImportReuse_KeepSame(ImportContext* ctx, const char* step, ImportHash hash, bool* has_files);

/* Updates the size and time of `file` (a path in the mod) in this import's
 * steps that made it, after a later step changed it. For example, the
 * interior light bake writes into the hangar models that the models step
 * made. A step whose file is gone is dropped. Can be called from several
 * threads at once. */
void ImportReuse_FileChanged(ImportContext* ctx, const char* file);

/* Writes this import's steps to <mod>/import_hashes.json. */
bool ImportReuse_Save(ImportContext* ctx);

/* Starts listing the files and folders that Xwau_FindFile and Xwau_FindDir
 * look up in the installation, for a step that doesn't know its inputs in
 * advance. */
void ImportReuse_TrackInputs(ImportContext* ctx);
/* Stops listing them, and returns the list for ImportReuse_Record, or NULL
 * when the step also looked up files outside the installation. */
cJSON* ImportReuse_StopTracking(ImportContext* ctx);

/* Returns the mod's files with their size and modification time, to pass
 * to ImportReuse_NewFiles after a step. Returns NULL when out of memory. */
cJSON* ImportReuse_ListMod(ImportContext* ctx);
/* Sets `*names` to the files that are new since `before`. The caller frees
 * them with FreeList. Returns false if a file in `before` changed: the step
 * then changed a file made by an earlier step, and reusing the step would
 * put back the old version of that file. */
bool ImportReuse_NewFiles(ImportContext* ctx, const cJSON* before, char*** names, size_t* count);

/* ---- The phases --------------------------------------------------------- */

/* A model to import. */
typedef struct ImportModel {
	char key[IMPORT_KEY_CAP];  /* the lower-case name of the model */
	char base[IMPORT_KEY_CAP]; /* the OPT's name, without its extension */
	char* opt;                 /* NULL for a model that only the authoring folder has */
	long long size;            /* the OPT's size */
	bool cooked;
	ImportAuthoringState state;
	cJSON* files; /* the files that the worker placed in the authoring folder */
	char* glb;    /* is the path of the cooked model in the mod, once cooked */
	char* failed; /* why it failed, or NULL */
	double seconds;
} ImportModel;

/* Lists the models of the installation and, with an authoring folder, the
 * other models there, sorted by key. Stops the import when it returns
 * false. */
bool ImportModels_List(ImportContext* ctx, ImportModel** models, size_t* count);
void ImportModels_Free(ImportModel* models, size_t count);

/* Names the models step in import_hashes.json. The step covers the models
 * with their restored textures, but not their baked light. */
#define MODELS_STEP "models"

/* Hashes everything that the models are made from:
 * - the version numbers of the code that makes them (MODEL_CONVERSION_VERSION,
 *   GLTF_COOK_VERSION and TEXTURE_RESTORE_VERSION), and those of the effect
 *   libraries, which are in the models' source hash;
 * - the installation's version files;
 * - the options that change the models;
 * - the weights of the texture restoration's network;
 * - the name, size and modification time of each OPT.
 * Don't add the version of a light bake here: raising it would then convert
 * every model again. The light bakes have their own steps.
 * Returns false when the models can't be reused: with an authoring folder,
 * or when the installation has no version files. */
bool ImportModels_Hash(ImportContext* ctx, const ImportModel* models, size_t count, ImportHash* out);

/* Reuses the GLBs of the previous import if its models step has the hash
 * `hash`. The GLBs still have the baked light of that import, which the light
 * phases then keep, replace or remove. Marks the models as cooked. Returns
 * whether it reused them. */
bool ImportModels_Reuse(ImportContext* ctx, ImportModel* models, size_t count, ImportHash hash);

/* Finds the weights file `name` of a network. */
bool Import_NetworkPath(const XwaModImportOptions* options, const char* name, char* out, size_t cap);

/* Gets `file` from the address `base`, which is a server or a folder
 * (download.c). Returns its bytes, which the caller frees, or NULL when it can't
 * get them. The messages call the file `name`. Several threads can call it at
 * the same time. */
uint8_t* ImportDownload_Get(ImportContext* ctx, ImportDownloads* downloads, const char* base,
							const char* file, size_t max_size, const char* name, size_t* size);

/* Names the file that holds the restored 8-bit textures, for the next import
 * to reuse (restore_textures.c). The import writes it in its work folder, and
 * moves it to the mod folder when it completes. */
#define IMPORT_RESTORED_FILE "restored_textures.bin"
/* Names the same file of an earlier import that stopped, in the work
 * folder. */
#define IMPORT_RESTORED_STOPPED_FILE "restored_textures.stopped.bin"

/* The functions below that take the context need the network's weights
 * (ctx->restore_weights), so only call them when the restoration is on. */

/* Puts aside the file that an import that stopped left in the work folder, so
 * that this import can read it while it writes its own. */
void ImportTextures_FindStopped(ImportContext* ctx);
/* Returns whether an earlier import left results that this one can use. Used
 * to estimate the phase's cost. */
bool ImportTextures_HasPrevious(const ImportContext* ctx);
/* Puts the results in the mod folder, for the next import. They are this
 * import's, or the previous import's when the models step was reused. Logs a
 * warning when it fails, because the mod works without them. */
void ImportTextures_Keep(ImportContext* ctx);

/* Gets the restored 8-bit textures of the models that the models phase
 * converts (restore_textures.c), and sets `*out` to the results. Sets the phase's total to these models.
 * Returns false when the import has to stop, such as when the GPU can't run the network. */
bool ImportTextures_Run(ImportContext* ctx, const ImportModel* models, size_t count,
						const ImportAuthoring* authoring, ImportRestored** out);
/* Replaces the colors of an 8-bit texture that OptGltf_DecodeTexture just
 * decoded with the restored colors in `context`, an ImportRestored
 * (OptGltfRestore). Several threads can call it at the same time. */
bool ImportTextures_Restore(void* context, const opt_texture_t* t, uint8_t* rgba);
/* Frees the results of ImportTextures_Run. Their file stays. */
void ImportTextures_Free(ImportRestored* restored);

/* Measures whether the GPU encodes faster than the CPU, and logs both speeds
 * after `format`, the name of the encoder's texture format. An integrated GPU
 * can be slower than the CPU. Returns false when the GPU fails, with the reason
 * in SDL_GetError. */
bool ImportGpu_IsFaster(const ImportContext* ctx, struct AeronBcnGpu* gpu, const char* format, bool* faster);

/* This makes the GPU compress the large BC7 textures of an import step, when it
 * is faster than the CPU. The CPU still compresses the small ones. */
typedef struct ImportGpuBc7 {
	struct AeronBcnGpu* gpu; /* is NULL when the CPU compresses every texture */
	const char* textures;    /* names the textures in the error message */
	volatile int failures;   /* counts the GPU calls that failed */
	char error[256];         /* says why the first call failed */
} ImportGpuBc7;

/* Makes bc7_codec use the GPU until ImportGpuBc7_End, unless the CPU is faster.
 * The first call of an import measures the speeds, which takes a fraction of a
 * second. When the GPU can't be opened or fails, this calls Import_Failed and
 * returns false. Only call it on the thread that runs the import, while no other
 * thread is encoding. */
bool ImportGpuBc7_Begin(ImportContext* ctx, ImportGpuBc7* bc7, const char* textures);
/* Any thread can call this. */
bool ImportGpuBc7_HasFailed(ImportGpuBc7* bc7);
/* When a GPU call failed, this calls Import_Failed and returns false. It does
 * nothing when the GPU isn't used, or when ImportGpuBc7_Begin failed or wasn't
 * called. */
bool ImportGpuBc7_End(ImportContext* ctx, ImportGpuBc7* bc7);

/* Converts and cooks the models on the workers. When ctx->restored is set,
 * the 8-bit textures get their restored colors. Returns false when the
 * import has to stop. */
bool ImportModels_Run(ImportContext* ctx, ImportModel* models, size_t count,
					  const ImportAuthoring* authoring);

/* Makes in memory the effect libraries that the cooked models `glbs` name,
 * and builds them into the folder `out` on worker threads. Sets the phase's
 * total to the number of libraries plus `checks`. Reports failures. */
void ImportEffects_Build(ImportContext* ctx, const char* const* glbs, size_t count, const char* out,
						 size_t checks);

/* Returns whether the import looks for light packs: the option is on and an
 * address is set (light_source.c). */
bool ImportLightSource_Enabled(const ImportContext* ctx);

/* Returns the bytes of the light pack with this key, which the caller
 * frees, or NULL when there is none: the option is off, no address is set,
 * the folder or the server doesn't have the pack, or the download failed
 * (light_source.c). `model` names the model in the messages. Can be called
 * from several threads at once. */
uint8_t* ImportLightSource_Get(ImportContext* ctx, const char* model, const uint64_t key[2], size_t* size);

/* Gives the cooked models whose root asks for it their emissive light
 * (emissive_light.c): from the previous import, else from a light pack,
 * else from a bake. `models_reused` is true when the models step reused the
 * previous import's models, which still have that import's light. With the
 * bake turned off, the function only removes this old light. Sets the
 * phase's total to these models. A model whose light can't be baked is a
 * failure. */
void ImportEmissiveLight_Run(ImportContext* ctx, const ImportModel* models, size_t count, bool models_reused);

/* Bakes the interior light of the hangar models that flight/hangars.yaml
 * names, of the stock hangar, and of the tunnel models that
 * resources/remaster/interior_light.yaml lists (interior_light.c). A model's
 * step reuses the previous import's bake when its inputs haven't changed.
 * `models_reused` is true when the models step reused the previous import's
 * models, which still have that import's bake. With the bake turned off,
 * the function only removes these old bakes. It sets the phase's total to
 * the number of these models. It reports a failure when the bake can't run
 * at all, such as without a GPU, or when a model's light can't be baked. A
 * hangar with no bay, or a model with no lit surface, is not a failure: it
 * gets no interior light. */
void ImportInteriorLight_Run(ImportContext* ctx, bool models_reused);

/* Counts the tunnel models in `models` that this import must light, for the
 * time estimate. A model is a tunnel when the settings file lists it. With
 * `models_reused`, a tunnel that has a step from the previous import doesn't
 * count. Returns 0 when the settings file can't be read.
 * ImportInteriorLight_Run reports that error. */
int ImportInteriorLight_TunnelCount(ImportContext* ctx, const ImportModel* models, size_t count,
									bool models_reused);

/* Lists the models of ImportInteriorLight_Run, sorted, once the hangars
 * phase has run. The caller frees the list with FreeList. Reports a
 * failure, with `light` as the name of the light that can't be baked. */
bool ImportInteriorLight_ListModels(ImportContext* ctx, const char* light, char*** keys, size_t* count);

/* Returns whether a model with this name is probably a hangar. The time
 * estimate uses it, because the hangars phase names the hangar models
 * after the estimate: they are the models named <ship>hangar, the stock
 * hangar and the family base. */
bool ImportInteriorLight_NameIsHangar(const char* key);

/* Bakes the ship light of the mod's flight models that are large enough,
 * and aren't cockpits, hangars, tunnels or parts of the Death Star's
 * interior (ship_light.c). A model's step reuses the previous import's bake
 * when its inputs haven't changed. `models_reused` is true when the models
 * step reused the previous import's models, which still have that import's
 * bake. A model that doesn't get the bake loses that old bake, and with the
 * bake turned off the function only removes the old bakes. It sets the
 * phase's total to the number of models that it bakes or changes. A model
 * with no lit surface, or one that is too large for a lightmap, is not a
 * failure: it gets no ship light. */
void ImportShipLight_Run(ImportContext* ctx, bool models_reused);

/* Counts the models in `models` that ImportShipLight_Run may bake, for the
 * time estimate. It goes by their names, because their sizes aren't known
 * before they are converted. With `models_reused`, it returns 0 when the
 * previous import has a ship light step for one of them. */
int ImportShipLight_Count(ImportContext* ctx, const ImportModel* models, size_t count, bool models_reused);

/* Copies the videos, sounds, movies and fonts that the mod's files name. */
void ImportCopies_Run(ImportContext* ctx);

/* Converts XWAU's VR gloves into the mod's glove models, and adds the
 * `vr_hands` section to the mod's flight settings, which must already be
 * written (vr_hands.c). It does nothing for an installation without
 * gloves. */
void ImportVrHands_Run(ImportContext* ctx);

#endif /* XWA_MOD_IMPORT_INTERNAL_H */
