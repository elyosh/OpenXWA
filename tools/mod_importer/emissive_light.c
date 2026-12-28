/*
 * Bakes the emissive light of the cockpits and gunner seats: the light that
 * their lit surfaces (lit panels, blinking lights and screens) cast on them.
 * The bake runs on the cooked models whose root has the `emissiveLight` key,
 * which opt2gltf writes for these models.
 *
 * The bake writes into the models that the models step made. A model first
 * takes its light from the previous import, if the bake's key is the same
 * there. Otherwise it takes it from a light pack with that key
 * (light_source.c). Only a model with neither is baked. With the bake turned
 * off, the cockpits lose the light that came with reused models.
 *
 * Like the game, the bake needs a GPU, and the import stops without one.
 * light_phase.c runs the bakes, two models at a time.
 */

#include <stdlib.h>
#include <string.h>

#include "cook_model.h"
#include "emissive_light.h"
#include "gltf_json.h"
#include "import_internal.h"
#include "light_inputs.h"
#include "light_phase.h"

/* Sets the hints from the craft model of cockpit `key`: <name>.glb for
 * <name>cockpit. The craft model holds the pilot eye and the parts that a
 * profile can hide. Gunner seats get no hints. */
static void craft_hints(const char* models_dir, const char* key, AeronEmissiveLightHints* hints) {
	static const char ending[] = "cockpit";
	const size_t length = strlen(key);
	const size_t ending_length = sizeof ending - 1;
	char path[IMPORT_PATH_CAP];
	if (length <= ending_length || strcmp(key + length - ending_length, ending) != 0 ||
		!PathFormat(path, sizeof path, "%s/%.*s.glb", models_dir, (int)(length - ending_length), key) ||
		!IsFile(path))
		return;
	size_t size = 0;
	char* bytes = ReadWholeFile(path, &size);
	if (!bytes || !aeron_emissive_light_craft_hints((const uint8_t*)bytes, size, hints)) {
		memset(hints, 0, sizeof *hints);
		ToolLog_Write(TOOL_LOG_WARNING, "%s: the craft model %s doesn't load, so the bake has no eye", key,
					  path);
	}
	free(bytes);
}

/* Removes an old light from the model: one that came with the models that
 * the models step reused. */
static bool remove_light(LightPhase* phase, LightModel* m) {
	uint8_t* out = NULL;
	size_t out_size = 0;
	bool removed = false;
	char error[256];
	if (!aeron_gltf_cook_remove_emissive_light(m->bytes, m->size, &out, &out_size, &removed, error,
											   sizeof error)) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: its old emissive light can't be removed: %s", m->key, error);
		return false;
	}
	if (!removed) {
		free(out);
		return true;
	}
	ToolLog_Write(TOOL_LOG_DETAIL, "%s: removed the emissive light of the previous import", m->key);
	return LightPhase_WriteModel(phase, m, out, out_size);
}

/* Removes the model's old light when its pack says that it gets no light, as
 * after a bake that gave none. */
static bool pack_no_light(LightPhase* phase, LightModel* m, void* user) {
	(void)user;
	return remove_light(phase, m);
}

/* Gives a cockpit or gunner seat its light: from the previous import, else
 * from a light pack, else from a bake into its GLB. Logs a line about it.
 * `user` points to whether the bake is on. */
static LightResult light_cockpit(LightPhase* phase, LightModel* m, void* user) {
	if (!*(const bool*)user)
		return remove_light(phase, m) ? LIGHT_DONE : LIGHT_FAILED;
	ImportContext* ctx = LightPhase_Context(phase);
	const char* effects_dir = LightPhase_EffectsDir(phase);
	const char* key = m->key;
	AeronEmissiveLightHints hints;
	memset(&hints, 0, sizeof hints);
	craft_hints(LightPhase_ModelsDir(phase), key, &hints);
	uint64_t hash[2];
	LightInputs* light_inputs = light_inputs_open(m->bytes, m->size, effects_dir, NULL, NULL);
	const bool hashed = light_inputs && light_inputs_emissive_key(light_inputs, ctx->denoiser_hash, &hints,
																  NULL, false, hash);
	light_inputs_close(light_inputs);
	const ImportHash inputs = { hash[0], hash[1] };
	if (hashed)
		ToolLog_Write(TOOL_LOG_DETAIL, "%s: emissive light key %016llx%016llx", key,
					  (unsigned long long)hash[1], (unsigned long long)hash[0]);
	if (hashed && LightPhase_Reuse(phase, m, hash)) {
		ToolLog_Write(TOOL_LOG_INFO, "%s: emissive light reused from the previous import", key);
		return LIGHT_REUSED;
	}
	static const LightPackUse pack_use = {
		.no_light = pack_no_light,
		.no_light_text = "no surface gets light, so it has no emissive light",
	};
	if (hashed && LightPhase_UsePack(phase, m, hash, &pack_use))
		return LIGHT_DOWNLOADED;
	/* A cancel during the download leaves the model without a pack. It
	   must not start a bake, which can't be cancelled. */
	if (Import_ShouldStop(ctx))
		return LIGHT_DONE;
	AeronEmissiveLightGpu* gpu = LightPhase_Gpu(phase);
	if (!gpu) {
		ToolLog_Write(TOOL_LOG_ERROR, "%s: the GPU can't bake the cockpit light", key);
		return LIGHT_FAILED;
	}
	uint8_t* out = NULL;
	size_t out_size = 0;
	AeronEmissiveLightReport report;
	AeronEmissiveLightResult result =
		aeron_gltf_cook_emissive_light(m->bytes, m->size, effects_dir, &hints, NULL,
									   ctx->cores > 0 ? ctx->cores : 1, gpu, false, &out, &out_size, &report);
	/* When no surface gets light, the bake returns the model without its old
	   light. */
	if (out && !LightPhase_WriteModel(phase, m, out, out_size))
		result = AERON_EMISSIVE_LIGHT_FAILED;
	/* A step with no files records a model that gets no light. */
	const char* const files[] = { m->rel };
	if (hashed && result == AERON_EMISSIVE_LIGHT_BAKED)
		ImportReuse_Record(ctx, m->step, inputs, files, 1, NULL);
	else if (hashed && result == AERON_EMISSIVE_LIGHT_EMPTY)
		ImportReuse_Record(ctx, m->step, inputs, NULL, 0, NULL);
	if (result == AERON_EMISSIVE_LIGHT_BAKED && report.missing_frames)
		ToolLog_Write(TOOL_LOG_WARNING,
					  "%s: %u flipbook frames aren't in their effect library, so the bake used their "
					  "material's static emission for them",
					  key, report.missing_frames);
	const char* above = ToolLog_HeldMessages() ? ", with the messages above" : "";
	switch (result) {
		case AERON_EMISSIVE_LIGHT_BAKED:
			ToolLog_Write(TOOL_LOG_INFO,
						  "%s: emissive light baked in %.1f s%s%s: %u emitter%s, lightmap %u x %u, texels of "
						  "%.2f cm, block %.1f MiB",
						  key, report.seconds, report.surface_share < 0.0 ? " without an eye" : "", above,
						  report.emitters, report.emitters == 1 ? "" : "s", report.width, report.height,
						  100.0 * report.texel, report.block_size / 1048576.0);
			break;
		case AERON_EMISSIVE_LIGHT_EMPTY:
			ToolLog_Write(TOOL_LOG_INFO, "%s: no surface gets light, so it has no emissive light%s", key,
						  above);
			break;
		case AERON_EMISSIVE_LIGHT_NOT_WANTED:
			break;
		case AERON_EMISSIVE_LIGHT_FAILED:
			break;
	}
	return result == AERON_EMISSIVE_LIGHT_FAILED ? LIGHT_FAILED : LIGHT_BAKED;
}

void ImportEmissiveLight_Run(ImportContext* ctx, const ImportModel* models, size_t count,
							 bool models_reused) {
	bool bake = ctx->options->bake_cockpit_light;
	/* Without the bake, only reused models can have a light to remove. */
	if (!bake && !models_reused)
		return;
	const char** keys = calloc(count ? count : 1, sizeof *keys);
	if (!keys) {
		Import_Failed(ctx, "The emissive light can't be baked: the computer ran out of memory.");
		return;
	}
	size_t wanted = 0;
	for (size_t i = 0; i < count; ++i) {
		if (!models[i].cooked || !models[i].glb)
			continue;
		size_t size = 0;
		char* json = GltfJson_Read(models[i].glb, &size);
		if (json && aeron_emissive_light_wanted(json))
			keys[wanted++] = models[i].key;
		free(json);
	}
	/* Without the bake, the work is short and isn't a phase of its own. */
	const LightPhaseDesc desc = { .light = "emissive light",
								  .title = "Cockpit light",
								  .step_prefix = "light",
								  .bake = bake,
								  .models_reused = models_reused,
								  .light_model = light_cockpit,
								  .user = &bake };
	LightPhase_Run(ctx, &desc, keys, wanted);
	free(keys);
}
