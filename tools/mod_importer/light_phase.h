/*
 * The code that the importer's light phases share (light_phase.c). A light
 * phase gives a list of models their baked light: the cockpit light
 * (emissive_light.c), the interior light (interior_light.c) or the ship
 * light (ship_light.c).
 *
 * The phases run after the models step is recorded, and write into the
 * models that it made. A new version of a bake then only bakes the light
 * again, and doesn't convert the models again.
 *
 * A phase gives LightPhase_Run its models and one function that lights one
 * model. LightPhase_Run runs that function on two models at a time: while
 * one bake uses the GPU, the other runs the steps that need only the CPU.
 * Each worker holds back its messages until its model is done, then writes
 * them just before that model's line.
 */

#ifndef XWA_MOD_IMPORT_LIGHT_PHASE_H
#define XWA_MOD_IMPORT_LIGHT_PHASE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "emissive_light.h"
#include "import_internal.h"

typedef struct LightPhase LightPhase;

/* Holds one model that a phase lights. */
typedef struct LightModel {
	const char* key;
	int index;                  /* the model's place in the phase's list */
	char path[IMPORT_PATH_CAP]; /* the GLB */
	char rel[IMPORT_PATH_CAP];  /* the GLB's path in the mod */
	char step[IMPORT_PATH_CAP]; /* the step's name in import_hashes.json */
	/* The GLB's bytes. LightPhase_WriteModel replaces them. */
	uint8_t* bytes;
	size_t size;
} LightModel;

/* What a phase's function did with a model. The last three are counted in
 * the phase's summary line. */
typedef enum LightResult {
	LIGHT_FAILED,
	/* The model is done, and isn't counted: for example the import was
	   cancelled, or the model only lost an old bake. */
	LIGHT_DONE,
	LIGHT_REUSED,     /* from the previous import */
	LIGHT_DOWNLOADED, /* from a light pack */
	LIGHT_BAKED,
} LightResult;

typedef struct LightPhaseDesc {
	/* The light's name in the messages, such as "interior light". */
	const char* light;
	/* The start of the summary line, such as "Interior light". */
	const char* title;
	/* A model's step is "<step_prefix>/<key>". */
	const char* step_prefix;
	/* False when the phase only removes old bakes. It then runs on one
	   thread and isn't a phase of the progress: it sets no total, doesn't
	   advance and writes no summary line. */
	bool bake;
	/* The models step reused the previous import's models, which still have
	   that import's light. */
	bool models_reused;
	/* A model in the list that the mod doesn't have is skipped. Otherwise
	   it is a failure. */
	bool missing_ok;
	/* Lights one model, whose bytes are read. It logs the model's line. The
	   calling thread holds back its messages. After LIGHT_FAILED, the helper
	   reports the failure to the import. */
	LightResult (*light_model)(LightPhase* phase, LightModel* model, void* user);
	void* user;
} LightPhaseDesc;

/* Lights the models `keys`. Returns false when the phase couldn't run or
 * when a model failed. The import then has the failure. */
bool LightPhase_Run(ImportContext* ctx, const LightPhaseDesc* desc, const char* const* keys, size_t count);

ImportContext* LightPhase_Context(const LightPhase* phase);
/* The mod's flight/models and flight/effects folders. */
const char* LightPhase_ModelsDir(const LightPhase* phase);
const char* LightPhase_EffectsDir(const LightPhase* phase);

/* Returns the GPU of the bakes, and opens it at the first call, so that a
 * phase whose light all comes from the previous import or from packs opens
 * none. Returns NULL when it can't be opened. The tool log then has the
 * reason. */
AeronEmissiveLightGpu* LightPhase_Gpu(LightPhase* phase);

/* Reuses the light that the previous import gave the model, if that bake
 * had the key `key`. Returns whether it did. When the model was converted
 * again, only the light comes from the previous import's file. The rest of
 * the file can be different with the same key, such as the textures after
 * the texture restoration was turned on or off. */
bool LightPhase_Reuse(LightPhase* phase, LightModel* model, const uint64_t key[2]);

typedef enum LightPackResult {
	LIGHT_PACK_MISSING,
	LIGHT_PACK_EMPTY, /* the bake gave no light */
	LIGHT_PACK_FOUND,
} LightPackResult;

/* Makes the light pack of the bake that the previous import recorded as
 * `step`, if that bake had the key `key`. The caller frees *pack, and records
 * the step. */
LightPackResult LightPhase_PreviousPack(LightPhase* phase, const LightModel* model, const char* step,
										const uint64_t key[2], uint8_t** pack, size_t* pack_size);

/* Writes `bytes` as the model's file, and makes them the model's bytes. It
 * also updates the file's records in the steps that made it. It takes
 * `bytes`, and frees them after a failure, which it logs. */
bool LightPhase_WriteModel(LightPhase* phase, LightModel* model, uint8_t* bytes, size_t size);

/* What a phase does with a light pack, beyond attaching it. */
typedef struct LightPackUse {
	/* Changes the model that got the pack's light, or NULL. It sets *out to
	   the new bytes, or leaves it NULL when nothing changes. After a
	   failure it writes the reason in `error`, and the pack is refused. */
	bool (*adjust)(void* user, const uint8_t* bytes, size_t size, uint8_t** out, size_t* out_size,
				   char* error, size_t error_cap);
	/* Called for a pack that says that the model gets no light, or NULL.
	   Returns false after an error, which it logs. */
	bool (*no_light)(LightPhase* phase, LightModel* model, void* user);
	/* The line for such a pack, without the model's name, such as "it gets
	   no interior light". */
	const char* no_light_text;
	void* user;
} LightPackUse;

/* Gives the model the light of the pack for the bake `key`, if there is
 * such a pack, records the model's step and logs the model's line. Returns
 * false when there is no pack, or when it can't be used: the model is then
 * baked. */
bool LightPhase_UsePack(LightPhase* phase, LightModel* model, const uint64_t key[2], const LightPackUse* use);

#endif
