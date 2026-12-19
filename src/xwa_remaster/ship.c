/* Shared craft-rendering policy — see xwa_remaster/ship.h. */

#include "xwa_remaster/ship.h"

#include "aeron/aeron.h"
#include "aeron/asset/flight_model.h"
#include "aeron/asset/opt_model.h"
#include "aeron/scene/billboard.h"
#include "xwa_remaster/color.h"
#include "xwa_remaster/glow_marks.h"
#include "xwa_remaster/opt_mesh.h"
#include "xwa_remaster/skins.h"
#include "xwa_runtime/models/model_source.h"
#include "xwa_runtime/models/render_model.h"
#include "xwa_runtime/models/surfaces.h"

#include <math.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- classic-lifetime HD assets ------------------------------------ */

typedef struct ShipMeshAsset {
	char key[XWA_SNAP_OPT_NAME_MAX];
	uint8_t source; /* XwaModelSource the simulation loaded */
	/* 1 when the mesh was converted from a game OPT as a projectile. Always
	   0 for a GLB, whose materials come from the file. */
	uint8_t projectile;
	AeronSceneMesh* mesh;
	int pending_new;
	/* This is NULL unless the GLB has skin variants or several ship lights
	   (xwa_remaster/skins.h). The hash tells which ones the mesh loaded. */
	XwaRemasterSkinModel* skin;
	uint64_t selection_hash;
} ShipMeshAsset;

typedef struct ShipDesiredAsset {
	char key[XWA_SNAP_OPT_NAME_MAX];
	uint8_t source;
	uint8_t projectile;
} ShipDesiredAsset;

static ShipMeshAsset s_meshes[XWA_SNAP_MAX_OPT_ASSETS];
static uint32_t s_mesh_count;
/* Counts the changes of s_meshes (XwaRemasterShip_MeshGeneration). */
static uint64_t s_mesh_generation;
/* s_meshes index + 1 for each key (0 for an empty slot), with linear
 * probing. It is rebuilt whenever s_meshes changes. Entries with the same
 * key are met in s_meshes order, as a scan of s_meshes would meet them. */
#define SHIP_MESH_LOOKUP_SIZE (2 * XWA_SNAP_MAX_OPT_ASSETS)
static uint16_t s_mesh_lookup[SHIP_MESH_LOOKUP_SIZE];

static uint32_t ship_mesh_lookup_slot(const char* key) {
	uint32_t hash = 2166136261u;
	for (size_t i = 0; key[i]; i++) {
		hash = (hash ^ (uint8_t)key[i]) * 16777619u;
	}
	return hash & (SHIP_MESH_LOOKUP_SIZE - 1);
}

static void ship_mesh_lookup_rebuild(void) {
	memset(s_mesh_lookup, 0, sizeof s_mesh_lookup);
	for (uint32_t i = 0; i < s_mesh_count; i++) {
		uint32_t slot = ship_mesh_lookup_slot(s_meshes[i].key);
		while (s_mesh_lookup[slot]) {
			slot = (slot + 1) & (SHIP_MESH_LOOKUP_SIZE - 1);
		}
		s_mesh_lookup[slot] = (uint16_t)(i + 1);
	}
}
static ShipMeshAsset s_pending_meshes[XWA_SNAP_MAX_OPT_ASSETS];
static uint32_t s_pending_mesh_count;
static uint64_t s_pending_generation = UINT64_MAX;
static uint64_t s_opt_asset_generation = UINT64_MAX;
static uint64_t s_skin_generation = UINT64_MAX;
static uint64_t s_pending_skin_generation = UINT64_MAX;
static uint64_t s_batch_skin_generation;
static uint64_t s_batch_generation;
static int s_batch_active;
static int s_batch_completes_generation;
static float s_opt_smooth_angle_degrees;
static float s_opt_emissive_strength;
static float s_opt_projectile_emissive_strength;
static float s_engine_emissive_strength;
static XwaShipPbrTuning g_pbr_tuning_default;
static XwaShipPbrTuning g_pbr_tuning;
/* The key light's shadow on the probe light from its side whichever way
 * surfaces face; debug inspector toggle, not persisted. */
static int g_key_shadow_all_sides = 1;
/* Ships inside the hangar's probe grid block the probe light on what they
 * cover (AeronScene_SetProbeOcclusion), instead of the key light shadow
 * removing it. Off by default, because it is expensive and does not yet
 * work in every scene. When off, the key light shadow darkens the probe
 * light under ships. Debug inspector toggle, not persisted. */
static int g_ship_occlusion = 0;
/* The hangar's floor reflects the hangar and the ships on it when its probes
 * have a reflection plane (AeronScene_SetPlanarReflection). The debug
 * inspector can turn this off, and the choice isn't saved. */
static int g_floor_reflection = 1;
static AeronEffectAtlas* s_effect_atlas;
/* surface_effects.yaml in the atlas (energy effects, animated blast marks), loaded
 * with the first mesh; NULL without it. */
static AeronEffectData* s_effect_data;
static int s_effect_data_tried;

static const AeronEffectData* ship_effect_data(AeronCommandBuffer* cmd) {
	if (!s_effect_data_tried && XwaRemasterShip_EffectAtlas()) {
		s_effect_data_tried = 1;
		s_effect_data = AeronEffectData_Load(s_effect_atlas, cmd);
	}
	return s_effect_data;
}

static void ship_set_failure(AeronCommandBuffer* cmd, const char* format, ...) {
	char message[512];
	va_list args;
	va_start(args, format);
	vsnprintf(message, sizeof message, format, args);
	va_end(args);
	Aeron_CommandBufferSetFailure(cmd, message);
}

void XwaRemasterShip_Configure(float opt_smooth_angle_degrees, float opt_emissive_strength,
							   float opt_projectile_emissive_strength, float engine_emissive_strength) {
	s_opt_smooth_angle_degrees = opt_smooth_angle_degrees;
	s_opt_emissive_strength = opt_emissive_strength;
	s_opt_projectile_emissive_strength = opt_projectile_emissive_strength;
	s_engine_emissive_strength = engine_emissive_strength;
}

static void ship_mesh_key(const char* name, char key[XWA_SNAP_OPT_NAME_MAX]) {
	size_t n = 0;
	if (!name) {
		key[0] = '\0';
		return;
	}
	while (name[n] && name[n] != '.' && n + 1 < XWA_SNAP_OPT_NAME_MAX) {
		char c = name[n];
		key[n] = (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
		n++;
	}
	key[n] = '\0';
}

/* The simulation's source decides the mesh: a GLB the simulation loaded is
 * the only valid render source for that key, and an OPT key never tries a
 * GLB. */
typedef struct ShipSelection {
	uint32_t variants[XWA_REMASTER_MAX_MARKINGS];
	uint32_t variant_count;
	uint32_t looks[XWA_REMASTER_MAX_LIGHT_LOOKS];
	uint32_t look_count;
	uint64_t hash;
} ShipSelection;

static void ship_select(const XwaRemasterSkinModel* skin, const XwaSnapshot* snapshot, ShipSelection* out) {
	out->variant_count = skin ? XwaRemasterSkins_MarkingsVariants(skin, snapshot, out->variants) : 0u;
	out->look_count =
		skin ? XwaRemasterSkins_LightLooks(skin, snapshot, out->variants, out->variant_count, out->looks)
			 : 0u;
	out->hash =
		XwaRemasterSkins_SelectionHash(out->variants, out->variant_count, out->looks, out->look_count);
}

/* Logs the ship lights that a mesh loads: "0" is the default one. */
static void ship_log_looks(const char* key, const ShipSelection* selection, uint32_t look_count) {
	char list[256] = "0";
	size_t used = 1;
	for (uint32_t i = 0; i < selection->look_count && used + 8 < sizeof list; i++) {
		used += (size_t)snprintf(list + used, sizeof list - used, ", %u", selection->looks[i]);
	}
	Aeron_LogInfo("xwa.remaster", "mesh: '%s' loads %u of its %u ship lights: %s", key,
				  selection->look_count + 1u, look_count, list);
}

static AeronSceneMesh* ship_mesh_load(AeronCommandBuffer* cmd, const char* key, uint8_t source,
									  uint8_t projectile, const XwaSnapshot* snapshot,
									  XwaRemasterSkinModel** out_skin, uint64_t* out_selection_hash) {
	char path[512];
	AeronFlightModel model;
	*out_skin = NULL;
	*out_selection_hash = 0;
	if (source == XWA_MODEL_SOURCE_GLB) {
		if (!XwaModelSource_GlbPath(key, path, sizeof path)) {
			Aeron_LogError("xwa.remaster", "mesh: GLB path too long for '%s'", key);
			ship_set_failure(cmd, "Ship model '%s': GLB path too long", key);
			return NULL;
		}
		/* The simulation parsed this GLB when it loaded the model; build from
		 * that parse. Only a rebuild after the parsed model was released (a
		 * renderer restart) reads the file again. */
		const AeronFlightModel* parsed = XwaRenderModel_Find(key);
		if (!parsed) {
			uint8_t* bytes = NULL;
			size_t size = 0;
			Aeron_LogVerbose("xwa.remaster", "mesh: '%s' has no parsed model; reading '%s'", key, path);
			if (!AeronVfs_ReadAll(Aeron_GetVfs(), AERON_VFS_ROOT_MOD, path, 0, &bytes, &size)) {
				Aeron_LogError("xwa.remaster", "mesh: cannot read GLB '%s'", path);
				ship_set_failure(cmd, "Ship model '%s': cannot read '%s'", key, path);
				return NULL;
			}
			const int built = Aeron_FlightModelBuildMemory(bytes, size, path, &model);
			free(bytes);
			if (!built) {
				Aeron_LogError("xwa.remaster", "mesh: GLB content invalid '%s'", path);
				ship_set_failure(cmd, "Ship model '%s': invalid GLB '%s'", key, path);
				return NULL;
			}
			XwaRenderModel_ResolveScreens(&model, path);
		}
		/* The mesh only loads the skin variants and ship lights that its
		 * objects use. */
		const AeronFlightModel* built = parsed ? parsed : &model;
		XwaRemasterSkinModel* skin = XwaRemasterSkins_Capture(built, key);
		ShipSelection selection;
		ship_select(skin, snapshot, &selection);
		*out_selection_hash = selection.hash;
		const uint32_t markings_count = selection.variant_count;
		if (built->light_look_count > 1) {
			ship_log_looks(key, &selection, built->light_look_count);
		}
		AeronSceneMeshCreateStatus create_status;
		const AeronSceneMeshVariants markings_set = { .variants = selection.variants,
													  .count = markings_count };
		AeronSceneMesh* mesh = AeronScene_MeshCreateEx(
			cmd,
			&(AeronSceneMeshCreateInfo) { .model = built,
										  .debug_name = key,
										  .variants = markings_count ? &markings_set : NULL,
										  .effect_atlas = XwaRemasterShip_EffectAtlas(),
										  .effect_data = ship_effect_data(cmd),
										  .light_looks = selection.looks,
										  .light_look_count = selection.look_count },
			&create_status);
		if (mesh && skin) {
			if (markings_count) {
				XwaRemasterSkins_NoteMesh(mesh, key, markings_count);
			}
			*out_skin = skin;
		} else {
			XwaRemasterSkins_Free(skin);
		}
		if (parsed) {
			if (mesh) {
				XwaRenderModel_Release(key);
			}
		} else {
			Aeron_FlightModelFree(&model);
		}
		if (!mesh) {
			Aeron_LogError("xwa.remaster", "mesh: GLB resource creation failed '%s' status=%d", path,
						   (int)create_status);
			ship_set_failure(cmd, "Ship model '%s': GLB resource creation failed for '%s' (status %d)", key,
							 path, (int)create_status);
			return NULL;
		}
		Aeron_LogVerbose("xwa.remaster", "mesh: '%s' source=GLB", key);
		return mesh;
	}

	/* The strengths are multiplied by the classic radiance when the mesh is
	 * built, so a later change of the radiance doesn't affect existing
	 * meshes. The original game draws projectiles at full brightness,
	 * whatever their palette, so the whole projectile model glows. */
	char opt_error[256];
	const float radiance = XwaRemaster_ClassicRadiance();
	if (!XwaRemasterOptMesh_Build(Aeron_GetVfs(), key, s_opt_smooth_angle_degrees,
								  s_opt_emissive_strength * radiance,
								  projectile ? s_opt_projectile_emissive_strength * radiance : 0.0f, &model,
								  opt_error, sizeof opt_error)) {
		Aeron_LogWarn("xwa.remaster", "mesh: OPT load failed '%s': %s", key, opt_error);
		ship_set_failure(cmd, "Ship model '%s': OPT load failed: %s", key, opt_error);
		return NULL;
	}
	AeronSceneMeshCreateStatus create_status;
	AeronSceneMesh* mesh = AeronScene_MeshCreate(cmd, &model, key, &create_status);
	Aeron_FlightModelFree(&model);
	if (!mesh) {
		Aeron_LogError("xwa.remaster", "mesh: OPT resource creation failed '%s' status=%d", key,
					   (int)create_status);
		ship_set_failure(cmd, "Ship model '%s': OPT resource creation failed (status %d)", key,
						 (int)create_status);
	} else {
		Aeron_LogVerbose("xwa.remaster",
						 "mesh: '%s' source=OPT smooth_angle=%.3g emissive_strength=%.3g projectile=%d", key,
						 (double)s_opt_smooth_angle_degrees,
						 (double)(projectile ? s_opt_projectile_emissive_strength : s_opt_emissive_strength),
						 (int)projectile);
	}
	return mesh;
}

int XwaRemasterShip_AssetsNeedSync(const XwaSnapshot* snapshot) {
	return snapshot && (snapshot->opt_asset_generation != s_opt_asset_generation ||
						snapshot->skin_generation != s_skin_generation);
}

static void ship_mesh_asset_destroy(ShipMeshAsset* asset) {
	if (asset && asset->mesh) {
		XwaRemasterGlowMarks_InvalidateMesh(asset->mesh);
		XwaRemasterSkins_ForgetMesh(asset->mesh);
		AeronScene_MeshDestroy(asset->mesh);
	}
	if (asset) {
		XwaRemasterSkins_Free(asset->skin);
	}
	if (asset) {
		memset(asset, 0, sizeof *asset);
	}
}

/* A reloaded GLB model whose mesh the registry already holds: the parse the
 * simulation kept for this renderer is not needed. */
static void ship_release_parsed_model(const ShipDesiredAsset* desired) {
	if (desired->source == XWA_MODEL_SOURCE_GLB) {
		XwaRenderModel_Release(desired->key);
	}
}

static void ship_pending_discard(void) {
	for (uint32_t i = 0; i < s_pending_mesh_count; i++) {
		if (s_pending_meshes[i].pending_new) {
			ship_mesh_asset_destroy(&s_pending_meshes[i]);
		}
	}
	memset(s_pending_meshes, 0, sizeof s_pending_meshes);
	s_pending_mesh_count = 0;
	s_pending_generation = UINT64_MAX;
	s_pending_skin_generation = UINT64_MAX;
}

static int ship_asset_is(const ShipMeshAsset* asset, const ShipDesiredAsset* desired) {
	return strcmp(asset->key, desired->key) == 0 && asset->source == desired->source &&
		   asset->projectile == desired->projectile;
}

/* Returns whether the mesh has the variants and ship lights that `snapshot`
 * needs. */
static int ship_asset_is_current(const ShipMeshAsset* asset, const XwaSnapshot* snapshot) {
	ShipSelection selection;
	if (!asset->skin) {
		return 1;
	}
	ship_select(asset->skin, snapshot, &selection);
	return selection.hash == asset->selection_hash;
}

/* The hangar, the cockpit and the exterior load after the mission's models,
 * while the meshes of those models are being created. This keeps the pending
 * meshes that don't need other variants or ship lights. Creating them again
 * would read their files again, because a parsed model is released once its
 * mesh exists. */
static void ship_pending_keep_current(const ShipDesiredAsset* desired, uint32_t desired_count,
									  const XwaSnapshot* snapshot) {
	uint32_t kept = 0;
	for (uint32_t i = 0; i < s_pending_mesh_count; i++) {
		ShipMeshAsset asset = s_pending_meshes[i];
		int keep = 0;
		for (uint32_t j = 0; j < desired_count && !keep; j++) {
			keep = ship_asset_is(&asset, &desired[j]);
		}
		if (keep && ship_asset_is_current(&asset, snapshot)) {
			s_pending_meshes[kept++] = asset;
		} else if (asset.pending_new) {
			ship_mesh_asset_destroy(&asset);
		}
	}
	memset(&s_pending_meshes[kept], 0, (s_pending_mesh_count - kept) * sizeof *s_pending_meshes);
	s_pending_mesh_count = kept;
}

XwaRemasterShipSyncResult XwaRemasterShip_SyncAssets(AeronCommandBuffer* cmd, const XwaSnapshot* snapshot,
													 uint64_t byte_budget, uint32_t copy_budget) {
	if (!cmd || !snapshot || !XwaRemasterShip_AssetsNeedSync(snapshot)) {
		return XWA_REMASTER_SHIP_SYNC_COMPLETE;
	}
	if (s_batch_active) {
		Aeron_LogError("xwa.remaster", "mesh asset synchronization started with an unfinished batch");
		ship_set_failure(cmd, "Ship model synchronization started with an unfinished batch");
		return XWA_REMASTER_SHIP_SYNC_FAILED;
	}

	ShipDesiredAsset desired[XWA_SNAP_MAX_OPT_ASSETS];
	uint32_t desired_count = 0;
	for (uint32_t i = 0; i < snapshot->opt_asset_count; i++) {
		char key[XWA_SNAP_OPT_NAME_MAX];
		ship_mesh_key(snapshot->opt_assets[i].name, key);
		if (!key[0]) {
			continue;
		}
		const uint8_t source = snapshot->opt_assets[i].source;
		/* The flag only matters when we convert a game OPT. */
		const uint8_t projectile = source == XWA_MODEL_SOURCE_OPT && snapshot->opt_assets[i].projectile;
		uint32_t found = desired_count;
		for (uint32_t j = 0; j < desired_count; j++) {
			if (strcmp(desired[j].key, key) == 0 && desired[j].source == source) {
				found = j;
				break;
			}
		}
		if (found < desired_count) {
			desired[found].projectile |= projectile;
			continue;
		}
		snprintf(desired[desired_count].key, sizeof desired[desired_count].key, "%s", key);
		desired[desired_count].source = source;
		desired[desired_count].projectile = projectile;
		desired_count++;
	}

	if (s_pending_generation != snapshot->opt_asset_generation ||
		s_pending_skin_generation != snapshot->skin_generation) {
		ship_pending_keep_current(desired, desired_count, snapshot);
		s_pending_generation = snapshot->opt_asset_generation;
		s_pending_skin_generation = snapshot->skin_generation;
	}

	s_batch_generation = snapshot->opt_asset_generation;
	s_batch_skin_generation = snapshot->skin_generation;
	s_batch_active = 1;
	s_batch_completes_generation = 1;

	for (uint32_t i = 0; i < desired_count; i++) {
		uint32_t found = s_pending_mesh_count;
		for (uint32_t j = 0; j < s_pending_mesh_count; j++) {
			if (ship_asset_is(&s_pending_meshes[j], &desired[i])) {
				found = j;
				break;
			}
		}
		if (found < s_pending_mesh_count) {
			ship_release_parsed_model(&desired[i]);
			continue;
		}
		if (s_pending_mesh_count >= XWA_SNAP_MAX_OPT_ASSETS) {
			Aeron_LogError("xwa.remaster", "mesh asset registry capacity exceeded");
			ship_set_failure(cmd, "Ship model asset registry capacity exceeded");
			return XWA_REMASTER_SHIP_SYNC_FAILED;
		}
		ShipMeshAsset* asset = &s_pending_meshes[s_pending_mesh_count];
		for (uint32_t j = 0; j < s_mesh_count; j++) {
			if (ship_asset_is(&s_meshes[j], &desired[i])) {
				if (!ship_asset_is_current(&s_meshes[j], snapshot)) {
					break;
				}
				*asset = s_meshes[j];
				asset->pending_new = 0;
				s_pending_mesh_count++;
				ship_release_parsed_model(&desired[i]);
				break;
			}
		}
		if (s_pending_mesh_count > found) {
			continue;
		}
		snprintf(asset->key, sizeof asset->key, "%s", desired[i].key);
		asset->source = desired[i].source;
		asset->projectile = desired[i].projectile;
		asset->mesh = ship_mesh_load(cmd, asset->key, asset->source, asset->projectile, snapshot,
									 &asset->skin, &asset->selection_hash);
		if (!asset->mesh) {
			memset(asset, 0, sizeof *asset);
			return XWA_REMASTER_SHIP_SYNC_FAILED;
		}
		asset->pending_new = 1;
		s_pending_mesh_count++;

		AeronCommandBufferUploadUsage usage;
		if (!Aeron_CommandBufferGetUploadUsage(cmd, &usage)) {
			ship_set_failure(cmd, "Could not query ship model upload usage");
			return XWA_REMASTER_SHIP_SYNC_FAILED;
		}
		if ((byte_budget && usage.staged_bytes >= byte_budget) ||
			(copy_budget && usage.copy_count >= copy_budget)) {
			for (uint32_t j = i + 1; j < desired_count; j++) {
				uint32_t pending = s_pending_mesh_count;
				for (uint32_t k = 0; k < s_pending_mesh_count; k++) {
					if (ship_asset_is(&s_pending_meshes[k], &desired[j])) {
						pending = k;
						break;
					}
				}
				if (pending == s_pending_mesh_count) {
					s_batch_completes_generation = 0;
					break;
				}
			}
			if (!s_batch_completes_generation) {
				return XWA_REMASTER_SHIP_SYNC_MORE;
			}
		}
	}

	return XWA_REMASTER_SHIP_SYNC_COMPLETE;
}

void XwaRemasterShip_CommitSyncBatch(void) {
	/* The batch's atlas growth copies are submitted. */
	AeronEffectAtlas_Commit(s_effect_atlas);
	if (!s_batch_active) {
		return;
	}
	if (s_batch_completes_generation) {
		for (uint32_t i = 0; i < s_mesh_count; i++) {
			int retained = 0;
			for (uint32_t j = 0; j < s_pending_mesh_count; j++) {
				if (s_meshes[i].mesh == s_pending_meshes[j].mesh) {
					retained = 1;
					break;
				}
			}
			if (!retained) {
				ship_mesh_asset_destroy(&s_meshes[i]);
			}
		}
		memset(s_meshes, 0, sizeof s_meshes);
		s_mesh_count = s_pending_mesh_count;
		for (uint32_t i = 0; i < s_pending_mesh_count; i++) {
			s_meshes[i] = s_pending_meshes[i];
			s_meshes[i].pending_new = 0;
		}
		ship_mesh_lookup_rebuild();
		memset(s_pending_meshes, 0, sizeof s_pending_meshes);
		s_pending_mesh_count = 0;
		s_pending_generation = UINT64_MAX;
		s_pending_skin_generation = UINT64_MAX;
		s_opt_asset_generation = s_batch_generation;
		s_skin_generation = s_batch_skin_generation;
		s_mesh_generation++;
		Aeron_LogDebug("xwa.remaster", "mesh assets: generation=%llu unique=%u",
					   (unsigned long long)s_opt_asset_generation, s_mesh_count);
	}
	s_batch_active = 0;
	s_batch_completes_generation = 0;
}

AeronSceneMesh* XwaRemasterShip_MeshForName(const char* name) {
	char key[XWA_SNAP_OPT_NAME_MAX];
	ship_mesh_key(name, key);
	for (uint32_t slot = ship_mesh_lookup_slot(key); s_mesh_lookup[slot];
		 slot = (slot + 1) & (SHIP_MESH_LOOKUP_SIZE - 1)) {
		const ShipMeshAsset* asset = &s_meshes[s_mesh_lookup[slot] - 1];
		if (strcmp(asset->key, key) == 0) {
			return asset->mesh;
		}
	}
	return NULL;
}

AeronEffectAtlas* XwaRemasterShip_EffectAtlas(void) {
	if (!s_effect_atlas) {
		s_effect_atlas = AeronEffectAtlas_Create(Aeron_GetVfs(), AERON_VFS_ROOT_MOD, "flight/effects");
	}
	return s_effect_atlas;
}

const AeronEffectData* XwaRemasterShip_EffectData(void) { return s_effect_data; }

uint64_t XwaRemasterShip_MeshGeneration(void) { return s_mesh_generation; }

uint32_t XwaRemasterShip_PrepareMeshes(AeronScene3D* scene, uint32_t* failed) {
	uint32_t prepared = 0;
	*failed = 0;
	for (uint32_t i = 0; i < s_mesh_count; i++) {
		if (!s_meshes[i].mesh) {
			continue;
		}
		prepared++;
		if (!AeronScene_PrepareMesh(scene, s_meshes[i].mesh, AERON_CULL_BACK)) {
			(*failed)++;
		}
	}
	return prepared;
}

void XwaRemasterShip_Shutdown(void) {
	ship_pending_discard();
	for (uint32_t i = 0; i < s_mesh_count; i++) {
		ship_mesh_asset_destroy(&s_meshes[i]);
	}
	memset(s_meshes, 0, sizeof s_meshes);
	s_mesh_count = 0;
	s_mesh_generation++;
	ship_mesh_lookup_rebuild();
	AeronEffectData_Destroy(s_effect_data);
	s_effect_data = NULL;
	s_effect_data_tried = 0;
	AeronEffectAtlas_Destroy(s_effect_atlas);
	s_effect_atlas = NULL;
	s_opt_asset_generation = UINT64_MAX;
	s_skin_generation = UINT64_MAX;
	s_batch_active = 0;
	s_batch_completes_generation = 0;
	memset(&g_pbr_tuning, 0, sizeof g_pbr_tuning);
	memset(&g_pbr_tuning_default, 0, sizeof g_pbr_tuning_default);
}

/* 0xAARRGGBB -> linear RGBA floats. */
static void ship_color(uint32_t argb, float out[4]) {
	out[0] = XwaRemaster_SrgbToLinear((float)((argb >> 16) & 0xffu) / 255.0f);
	out[1] = XwaRemaster_SrgbToLinear((float)((argb >> 8) & 0xffu) / 255.0f);
	out[2] = XwaRemaster_SrgbToLinear((float)(argb & 0xffu) / 255.0f);
	out[3] = (float)((argb >> 24) & 0xffu) / 255.0f;
}

/* FS b1 — mirrors cbuffer PbrLightFS (scene_pbr_lighting.hlsli). */
typedef struct PbrLightFS {
	float key_shadow_in_probes; /* nonzero: the key light is baked into the probes, so its shadow dims them */
	float key_probe_shadow;     /* fraction of the probe light that the key shadow removes */
	float debug_isolate_term;
	float key_shadow_facing; /* nonzero: the key shadow only as surfaces face the light */
	float reserved_xvt;      /* formerly the XvT flat-shading switch */
	float ssao_intensity;
	float ssao_power;
	float reserved_ssao_rt[2]; /* formerly the AO target size, which Aeron provides */
	float ssao_direct;
	float spec_geom_adapt;
	float _pad_tuning;
	float reserved_camera_pos[4];    /* unused: the shaders read the camera position from the scene */
	float directional_dir[3], _pad1; /* surface -> light */
	float sun_color[3], _pad2;
	float amb_pos_x[3], _pad3;
	float amb_neg_x[3], _pad4;
	float amb_pos_y[3], _pad5;
	float amb_neg_y[3], _pad6;
	float amb_pos_z[3], _pad7;
	float amb_neg_z[3], _pad8;
	/* Additional diffuse-only directionals (backdrop suns/planets;
	 * the classic sums plain Lambert per light). */
	float extra_dir[3][4];
	float extra_col[3][4];
	/* The ambient minimum (XwaShipAmbientCube.minimum): rgb, and the inverse
	 * of its luminance in w (0 when the minimum is 0). */
	float ambient_minimum[4];
	/* Reserved: the environment moved to Aeron's scene lighting block
	 * (AeronScene_SetPbrEnvironment). Left zero. */
	float reserved_environment[4][4];
} PbrLightFS;
typedef char PbrLightFSSizeCheck[sizeof(PbrLightFS) == 368 ? 1 : -1];

void XwaRemasterShip_GetPbrTuning(XwaShipPbrTuning* out) {
	if (out) {
		*out = g_pbr_tuning;
	}
}
void XwaRemasterShip_SetPbrTuning(const XwaShipPbrTuning* in) {
	if (in) {
		g_pbr_tuning = *in;
	}
}
void XwaRemasterShip_ConfigurePbrTuning(const XwaShipPbrTuning* in) {
	if (in) {
		g_pbr_tuning_default = *in;
		g_pbr_tuning = *in;
	}
}
int XwaRemasterShip_KeyShadowAllSides(void) { return g_key_shadow_all_sides; }

void XwaRemasterShip_SetKeyShadowAllSides(int enabled) { g_key_shadow_all_sides = enabled != 0; }

int XwaRemasterShip_ShipOcclusion(void) { return g_ship_occlusion; }

void XwaRemasterShip_SetShipOcclusion(int enabled) { g_ship_occlusion = enabled != 0; }

int XwaRemasterShip_FloorReflection(void) { return g_floor_reflection; }

void XwaRemasterShip_SetFloorReflection(int enabled) { g_floor_reflection = enabled != 0; }

void XwaRemasterShip_GetPbrTuningDefault(XwaShipPbrTuning* out) {
	if (out) {
		*out = g_pbr_tuning_default;
	}
}

void XwaRemasterShip_GetAmbientCube(XwaShipAmbientCube* out) {
	if (!out) {
		return;
	}
	for (int channel = 0; channel < 3; channel++) {
		const float ambient = g_pbr_tuning.ambient[channel];
		out->pos_x[channel] = out->neg_x[channel] = ambient;
		out->pos_y[channel] = out->neg_y[channel] = ambient;
		out->pos_z[channel] = out->neg_z[channel] = ambient;
		out->minimum[channel] = 0.0f;
	}
}

static float ship_directional_light_luminance(const XwaRemasterDirLight* light) {
	if (!light) {
		return 0.0f;
	}
	const float luminance = 0.2126f * light->color[0] + 0.7152f * light->color[1] + 0.0722f * light->color[2];
	return isfinite(luminance) && luminance > 0.0f ? luminance : 0.0f;
}

static int ship_directional_light_is_sun(const XwaRemasterDirLight* light) {
	return light && light->source_backdrop_object_type >= XWA_SNAP_TYPE_BACKDROP_SUN_FIRST &&
		   light->source_backdrop_object_type <= XWA_SNAP_TYPE_BACKDROP_SUN_LAST;
}

const XwaRemasterDirLight* XwaRemasterShip_SelectKeyDirectionalLight(const XwaRemasterDirLight* lights,
																	 uint32_t light_count) {
	if (!lights) {
		return NULL;
	}
	const uint32_t count = light_count > XWA_SNAP_MAX_DIR_LIGHTS ? XWA_SNAP_MAX_DIR_LIGHTS : light_count;
	const XwaRemasterDirLight* brightest = NULL;
	const XwaRemasterDirLight* brightest_sun = NULL;
	float brightest_luminance = 0.0f;
	float brightest_sun_luminance = 0.0f;
	for (uint32_t i = 0; i < count; i++) {
		const float luminance = ship_directional_light_luminance(&lights[i]);
		if (luminance > brightest_luminance) {
			brightest = &lights[i];
			brightest_luminance = luminance;
		}
		if (ship_directional_light_is_sun(&lights[i]) && luminance > brightest_sun_luminance) {
			brightest_sun = &lights[i];
			brightest_sun_luminance = luminance;
		}
	}
	return brightest_sun ? brightest_sun : brightest;
}

void XwaRemasterShip_SetPbrEnv(AeronScene3D* scene, const XwaRemasterDirLight* lights, uint32_t light_count,
							   int32_t key_index, const float cam_rows[9], const XwaShipAoParams* ao,
							   const XwaShipAmbientCube* ambient_cube,
							   const XwaShipEnvironmentMap* environment_map, float key_probe_shadow) {
	if (!scene) {
		return;
	}

	PbrLightFS env = { 0 };
	env.key_shadow_in_probes = key_probe_shadow >= 0.0f ? 1.0f : 0.0f;
	env.key_probe_shadow = fmaxf(key_probe_shadow, 0.0f);
	env.key_shadow_facing = g_key_shadow_all_sides ? 0.0f : 1.0f;
	AeronScene_SetProbeKeyShadow(scene, key_probe_shadow >= 0.0f && g_key_shadow_all_sides);
	AeronScene_SetProbeOcclusion(scene, key_probe_shadow >= 0.0f && g_ship_occlusion);
	AeronScene_SetPlanarReflection(scene, key_probe_shadow >= 0.0f && g_floor_reflection);
	env.debug_isolate_term = g_pbr_tuning.debug_isolate_term;
	if (ao) {
		env.ssao_intensity = ao->intensity;
		env.ssao_power = ao->power;
		env.ssao_direct = ao->direct;
	}
	/* Only the debug view shaders read spec_geom_adapt; the others always
	 * adapt the specular normal. */
	env.spec_geom_adapt = 1.0f;
	AeronScene_SetPbrDebugViews(scene, env.debug_isolate_term != 0.0f);
	AeronScene_SetPbrDebugMaterial(scene, g_pbr_tuning.debug_material_override != 0.0f,
								   g_pbr_tuning.debug_metallic, g_pbr_tuning.debug_roughness);
	/* XWA's models don't need the dark fill behind the gaps between faces. */
	AeronScene_SetBackfaceFill(scene, 0);

	/* HD relight: authored ambient fill (tuning.ambient, radiance) plus the
	 * directional lights' illuminance. The game state contributes the art
	 * direction (light directions, colors, relative intensities); the
	 * response curve belongs to the exposure and the present chain. */

	/* The fragment shader computes lighting in the space of the instances.
	 * For world-space instances, cam_rows is NULL and the light directions
	 * stay in world space. For eye-space instances (the preview and the CMD
	 * view), cam_rows are the world-to-eye rows, and the directions are
	 * rotated into eye space. */
	if (ambient_cube) {
		memcpy(env.amb_pos_x, ambient_cube->pos_x, sizeof env.amb_pos_x);
		memcpy(env.amb_neg_x, ambient_cube->neg_x, sizeof env.amb_neg_x);
		memcpy(env.amb_pos_y, ambient_cube->pos_y, sizeof env.amb_pos_y);
		memcpy(env.amb_neg_y, ambient_cube->neg_y, sizeof env.amb_neg_y);
		memcpy(env.amb_pos_z, ambient_cube->pos_z, sizeof env.amb_pos_z);
		memcpy(env.amb_neg_z, ambient_cube->neg_z, sizeof env.amb_neg_z);
		memcpy(env.ambient_minimum, ambient_cube->minimum, sizeof ambient_cube->minimum);
		const float luminance = 0.2126f * ambient_cube->minimum[0] + 0.7152f * ambient_cube->minimum[1] +
								0.0722f * ambient_cube->minimum[2];
		env.ambient_minimum[3] = luminance > 0.0f ? 1.0f / luminance : 0.0f;
	} else {
		for (int c = 0; c < 3; c++) {
			const float amb = g_pbr_tuning.ambient[c];
			env.amb_pos_x[c] = env.amb_neg_x[c] = amb;
			env.amb_pos_y[c] = env.amb_neg_y[c] = amb;
			env.amb_pos_z[c] = env.amb_neg_z[c] = amb;
		}
	}
	if (environment_map && environment_map->texture && environment_map->sampler &&
		isfinite(environment_map->strength) && environment_map->strength > 0.0f) {
		/* Basis vectors become the rows of the world-to-local matrix, in
		 * the space the instances were submitted in. */
		const float* const source_basis[3] = { environment_map->right, environment_map->up,
											   environment_map->forward };
		AeronScenePbrEnvironment environment;
		memset(&environment, 0, sizeof environment);
		environment.diffuse = environment_map->texture;
		environment.sampler = environment_map->sampler;
		environment.diffuse_strength = environment_map->strength;
		for (int basis = 0; basis < 3; basis++) {
			float* row_out = &environment.world_to_local[basis * 3];
			if (cam_rows) {
				for (int row = 0; row < 3; row++) {
					row_out[row] = cam_rows[row * 3 + 0] * source_basis[basis][0] +
								   cam_rows[row * 3 + 1] * source_basis[basis][1] +
								   cam_rows[row * 3 + 2] * source_basis[basis][2];
				}
			} else {
				memcpy(row_out, source_basis[basis], 3 * sizeof(float));
			}
		}
		AeronScene_SetPbrEnvironment(scene, &environment);
	}

	/* A backdrop sun is the key even when a planet has slightly greater
	 * intensity, unless the caller names the key (authored environments
	 * declare their primary). The classic sums plain Lambert per
	 * ADDITIONAL light, so the three brightest remaining lights feed
	 * diffuse-only extra slots. */
	const XwaRemasterDirLight* sorted[XWA_SNAP_MAX_DIR_LIGHTS];
	float sorted_luminance[XWA_SNAP_MAX_DIR_LIGHTS];
	const uint32_t n =
		!lights ? 0 : (light_count > XWA_SNAP_MAX_DIR_LIGHTS ? XWA_SNAP_MAX_DIR_LIGHTS : light_count);
	const XwaRemasterDirLight* key = key_index >= 0 && (uint32_t)key_index < n
										 ? &lights[key_index]
										 : XwaRemasterShip_SelectKeyDirectionalLight(lights, n);
	for (uint32_t i = 0; i < n; i++) {
		sorted[i] = &lights[i];
		sorted_luminance[i] = ship_directional_light_luminance(sorted[i]);
		for (uint32_t j = i; j > 0 && sorted_luminance[j] > sorted_luminance[j - 1]; j--) {
			const XwaRemasterDirLight* t = sorted[j];
			sorted[j] = sorted[j - 1];
			sorted[j - 1] = t;
			const float score = sorted_luminance[j];
			sorted_luminance[j] = sorted_luminance[j - 1];
			sorted_luminance[j - 1] = score;
		}
	}
	if (key) {
		uint32_t key_index = 0;
		while (key_index < n && sorted[key_index] != key) {
			key_index++;
		}
		for (; key_index > 0; key_index--) {
			sorted[key_index] = sorted[key_index - 1];
		}
		sorted[0] = key;
	}
	for (uint32_t li = 0; li < n && li < 4; li++) {
		const XwaRemasterDirLight* l = sorted[li];
		float d[3];
		if (cam_rows) {
			/* eye = (R0.w, R1.w, R2.w) — world->eye by the view's g_camMat. */
			for (int r = 0; r < 3; r++) {
				d[r] = cam_rows[r * 3 + 0] * l->world_dir[0] + cam_rows[r * 3 + 1] * l->world_dir[1] +
					   cam_rows[r * 3 + 2] * l->world_dir[2];
			}
		} else {
			memcpy(d, l->world_dir, sizeof d);
		}
		const float len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
		if (len > 0.0001f) {
			d[0] /= len;
			d[1] /= len;
			d[2] /= len;
		}
		if (li == 0) {
			memcpy(env.directional_dir, d, sizeof d);
			memcpy(env.sun_color, l->color, sizeof env.sun_color);
		} else {
			memcpy(env.extra_dir[li - 1], d, sizeof d);
			memcpy(env.extra_col[li - 1], l->color, 3 * sizeof(float));
		}
	}
	AeronScene_SetFrameUniformData(scene, AERON_SHADER_STAGE_FRAGMENT, 1, &env, sizeof env);
}

/* 3x4 affine helpers. */
static void ship_mat3x4_identity(float out[3][4]) {
	memset(out, 0, 12 * sizeof(float));
	out[0][0] = out[1][1] = out[2][2] = 1.0f;
}

/* Math3D_BuildAxisAngleMatrix's matrix, about `pivot`. Like the original,
 * it does not normalize the axis: an axis of length s turns the mesh by
 * about s times the angle. Some models rely on this, such as the landing
 * gear of CorellianTransport2. */
static void ship_mat3x4_rotation_about_pivot(float out[3][4], const float axis[3], const float pivot[3],
											 float angle) {
	const float ax = axis[0], ay = axis[1], az = axis[2];
	const float c = cosf(angle), s = sinf(angle), omc = 1.0f - c;
	out[0][0] = c + ax * ax * omc;
	out[0][1] = ax * ay * omc - az * s;
	out[0][2] = ax * az * omc + ay * s;
	out[1][0] = ay * ax * omc + az * s;
	out[1][1] = c + ay * ay * omc;
	out[1][2] = ay * az * omc - ax * s;
	out[2][0] = az * ax * omc - ay * s;
	out[2][1] = az * ay * omc + ax * s;
	out[2][2] = c + az * az * omc;
	for (int r = 0; r < 3; r++) {
		out[r][3] = pivot[r] - (out[r][0] * pivot[0] + out[r][1] * pivot[1] + out[r][2] * pivot[2]);
	}
}

/* Compose two affine transforms using the shader's row-major convention:
 * out(v) = lhs(rhs(v)). */
static void ship_mat3x4_mul(float out[3][4], const float lhs[3][4], const float rhs[3][4]) {
	float result[3][4];
	for (int r = 0; r < 3; r++) {
		for (int c = 0; c < 3; c++) {
			result[r][c] = lhs[r][0] * rhs[0][c] + lhs[r][1] * rhs[1][c] + lhs[r][2] * rhs[2][c];
		}
		result[r][3] = lhs[r][0] * rhs[0][3] + lhs[r][1] * rhs[1][3] + lhs[r][2] * rhs[2][3] + lhs[r][3];
	}
	memcpy(out, result, sizeof result);
}

/* Rows a mesh table fills: all the model's components, then its controls.
 * Craft state covers the first XWA_SNAP_MAX_MESH_SLOTS components. */
static uint32_t ship_table_rows(const AeronSceneMesh* mesh) { return mesh->row_count ? mesh->row_count : 1u; }

static uint32_t ship_state_components(const AeronSceneMesh* mesh) {
	const uint32_t components = mesh->component_count ? mesh->component_count : 1u;
	return components < XWA_SNAP_MAX_MESH_SLOTS ? components : XWA_SNAP_MAX_MESH_SLOTS;
}

/* The value that `controls` gives `control` (XwaRemasterCockpitControls),
 * or 0. */
static float ship_control_value(const AeronFlightControl* control,
								const XwaRemasterCockpitControls* controls) {
	static const char* const tags[] = { "cockpit.stick.x", "cockpit.stick.y", "cockpit.stick.roll",
										"cockpit.throttle", "cockpit.hyperspace" };
	const float values[] = { controls->stick[0], controls->stick[1], controls->stick[2], controls->throttle,
							 controls->hyperspace };
	for (uint32_t t = 0; t < control->tag_count; t++) {
		for (size_t k = 0; k < sizeof tags / sizeof tags[0]; k++) {
			if (strcmp(control->tags[t].name, tags[k]) == 0) {
				return values[k];
			}
		}
	}
	return 0.0f;
}

/* Fills the control rows of `out`, after its component rows: a control's
 * row is its parent's row times its motion at its value from `controls`
 * (at rest without them), and it takes its parent's lanes. Returns 1 when
 * a control moved. */
static int ship_mesh_table_controls(const AeronSceneMesh* mesh, const XwaRemasterCockpitControls* controls,
									AeronSceneMeshTable* out) {
	int moved = 0;
	for (uint32_t k = 0; k < mesh->control_count; k++) {
		const AeronFlightControl* control = &mesh->controls[k];
		const uint32_t row = mesh->component_count + k;
		const uint32_t parent = control->parent_row;
		const float value = controls ? ship_control_value(control, controls) : 0.0f;
		const float axis[3] = { control->axis.x, control->axis.y, control->axis.z };
		if (value != 0.0f && (control->slides || control->angle != 0.0f)) {
			float motion[3][4];
			if (control->slides) {
				ship_mat3x4_identity(motion);
				for (int r = 0; r < 3; r++) {
					motion[r][3] = value * axis[r];
				}
			} else {
				const float pivot[3] = { control->pivot.x, control->pivot.y, control->pivot.z };
				ship_mat3x4_rotation_about_pivot(motion, axis, pivot, value * control->angle);
			}
			ship_mat3x4_mul(out->rows[row], out->rows[parent], motion);
			moved = 1;
		} else {
			memcpy(out->rows[row], out->rows[parent], sizeof out->rows[row]);
		}
		out->visibility_packed[row >> 2][row & 3] = out->visibility_packed[parent >> 2][parent & 3];
		out->highlight_packed[row >> 2][row & 3] = out->highlight_packed[parent >> 2][parent & 3];
		out->markings_packed[row >> 2][row & 3] = out->markings_packed[parent >> 2][parent & 3];
		out->emissive_packed[row >> 2][row & 3] = out->emissive_packed[parent >> 2][parent & 3];
	}
	return moved;
}

void XwaRemasterShip_CockpitControls(const XwaSnapshot* snapshot, const XwaFlightObject* anchor,
									 XwaRemasterCockpitControls* out) {
	memset(out, 0, sizeof *out);
	if (!snapshot) {
		return;
	}
	for (int axis = 0; axis < 3; axis++) {
		const float value = (float)snapshot->cockpit.stick_axis[axis] / 127.0f;
		out->stick[axis] = value < -1.0f ? -1.0f : value;
	}
	if (anchor && anchor->has_craft) {
		out->throttle = (float)anchor->eg_throttle / 65535.0f;
	}
	const float ticks = (float)snapshot->hyperspace.phase_elapsed_ticks;
	switch (snapshot->hyperspace.phase) {
		case XWA_HYPERSPACE_OUTBOUND:
			out->hyperspace = fminf(1.0f, ticks / 550.0f);
			break;
		case XWA_HYPERSPACE_TUNNEL:
			out->hyperspace = 1.0f;
			break;
		case XWA_HYPERSPACE_INBOUND:
			out->hyperspace = fmaxf(0.0f, 1.0f - ticks / 190.0f);
			break;
		default:
			break;
	}
}

static int ship_bwing_bridge_component(const AeronSceneMesh* mesh, uint32_t components) {
	if (!mesh) {
		return -1;
	}
	for (uint32_t mi = 0; mi < components; mi++) {
		if (mesh->component_rot[mi].mesh_type == XWA_SNAP_MESH_BRIDGE) {
			return (int)mi;
		}
	}
	return -1;
}

static int ship_bwing_compensation(const AeronSceneMesh* mesh, const XwaFlightObject* f, uint32_t components,
								   float out[3][4]) {
	if (!f->bridge_aligned) {
		return 0;
	}
	const int bridge_component = ship_bwing_bridge_component(mesh, components);
	if (bridge_component < 0 || XwaFlightObject_MeshAngle(f, bridge_component) == 0) {
		return 0;
	}
	/* The classic B-Wing walker rotates every mesh root by the Bridge
	 * rotation around model -Y before applying that root's local rotation. */
	static const float axis[3] = { 0.0f, -1.0f, 0.0f };
	static const float pivot[3] = { 0.0f, 0.0f, 0.0f };
	const float angle =
		(float)XwaFlightObject_MeshAngle(f, bridge_component) * (-2.0f * 3.14159265358979323846f / 65536.0f);
	ship_mat3x4_rotation_about_pivot(out, axis, pivot, angle);
	return 1;
}

/* What ship_mesh_table_init writes for every component without `rows`,
 * built once. Copying it is much faster than filling a large table value by
 * value every frame. */
static AeronSceneMeshTable s_default_mesh_table;
static int s_default_mesh_table_ready;

/* Every component visible, unhighlighted, at full emissive, with `rows` (or the
 * identity when NULL) as its transform. */
static void ship_mesh_table_init(const AeronSceneMesh* mesh, const float (*rows)[4],
								 AeronSceneMeshTable* out) {
	const AeronSceneMeshTable* d = &s_default_mesh_table;
	if (!s_default_mesh_table_ready) {
		for (uint32_t mi = 0; mi < AERON_MAX_MESH_COMPONENTS; mi++) {
			ship_mat3x4_identity(s_default_mesh_table.rows[mi]);
			s_default_mesh_table.visibility_packed[mi >> 2][mi & 3] = 1.0f;
			s_default_mesh_table.highlight_packed[mi >> 2][mi & 3] = 0.0f;
			s_default_mesh_table.markings_packed[mi >> 2][mi & 3] = 0.0f;
			s_default_mesh_table.emissive_packed[mi >> 2][mi & 3] = 1.0f;
		}
		s_default_mesh_table_ready = 1;
	}
	const uint32_t count = ship_table_rows(mesh);
	out->component_count = count;
	if (rows) {
		for (uint32_t mi = 0; mi < count; mi++) {
			memcpy(out->rows[mi], rows, sizeof out->rows[mi]);
		}
	} else {
		memcpy(out->rows, d->rows, count * sizeof out->rows[0]);
	}
	/* Component mi is lane value [mi >> 2][mi & 3], float mi of each array. */
	memcpy(out->visibility_packed, d->visibility_packed, count * sizeof(float));
	memcpy(out->highlight_packed, d->highlight_packed, count * sizeof(float));
	memcpy(out->markings_packed, d->markings_packed, count * sizeof(float));
	memcpy(out->emissive_packed, d->emissive_packed, count * sizeof(float));
}

/* The tag groups of `mesh` that the `surfaces` rules in `rules` name. */
static uint32_t ship_rule_tag_groups(const AeronSceneMesh* mesh, const XwaFlightObject* f, uint32_t rules) {
	if (!mesh || !f || !rules) {
		return 0;
	}
	uint32_t groups = 0;
	for (unsigned rule = 0; rule < XWA_SURFACES_MAX_RULES; ++rule) {
		const char* tag = (rules >> rule) & 1u ? XwaSurfaces_RuleTag(f->object_type, rule) : NULL;
		for (uint32_t g = 0; tag && g < mesh->tag_groups.count; ++g) {
			if (strcmp(mesh->tag_groups.names[g].name, tag) == 0) {
				groups |= 1u << g;
			}
		}
	}
	return groups;
}

uint32_t XwaRemasterShip_HiddenTagGroups(const AeronSceneMesh* mesh, const XwaFlightObject* f) {
	return f ? ship_rule_tag_groups(mesh, f, f->surface_hidden_mask) : 0;
}

uint32_t XwaRemasterShip_DarkTagGroups(const AeronSceneMesh* mesh, const XwaFlightObject* f) {
	return f ? ship_rule_tag_groups(mesh, f, f->surface_dark_mask) : 0;
}

const AeronSceneMesh* XwaRemasterShip_MeshForLight(const AeronSceneMesh* mesh, const XwaFlightObject* f) {
	uint32_t hidden[8] = { 0 };
	if (mesh->look_count < 2) {
		return mesh;
	}
	for (uint32_t mi = 0; mi < f->mesh_count && mi < 256u; mi++) {
		if (f->component_state[mi] != 0) {
			hidden[mi / 32u] |= 1u << (mi % 32u);
		}
	}
	return AeronScene_MeshForLook(mesh, hidden, f->node_switch);
}

int XwaRemasterShip_NeedsMeshTable(const AeronSceneMesh* mesh, const XwaFlightObject* f) {
	/* An object without craft data has meshes when its profile hides some. */
	if (!mesh || !f || (!f->has_craft && f->mesh_count == 0)) {
		return 0;
	}
	const uint32_t components = ship_state_components(mesh);
	if (f->bridge_aligned) {
		const int bridge_component = ship_bwing_bridge_component(mesh, components);
		if (bridge_component >= 0 && XwaFlightObject_MeshAngle(f, bridge_component) != 0) {
			return 1;
		}
	}
	for (uint32_t mi = 0; mi < components; mi++) {
		if (XwaFlightObject_ComponentState(f, mi) != 0 ||
			(mesh->component_rot[mi].has_rotation && XwaFlightObject_MeshAngle(f, mi) != 0)) {
			return 1;
		}
	}
	return 0;
}

int XwaRemasterShip_BuildMeshTable(const AeronSceneMesh* mesh, const XwaFlightObject* f,
								   AeronSceneMeshTable* out) {
	if (!mesh || !f || !out || (!f->has_craft && f->mesh_count == 0)) {
		return 0;
	}
	const uint32_t components = ship_state_components(mesh);
	float bwing_compensation[3][4];
	const int has_bwing_compensation = ship_bwing_compensation(mesh, f, components, bwing_compensation);
	ship_mesh_table_init(mesh, has_bwing_compensation ? (const float (*)[4])bwing_compensation : NULL, out);
	int any = has_bwing_compensation;
	for (uint32_t mi = 0; mi < components; mi++) {
		/* Classic blown-off gate: the node walk SKIPS a mesh when
		 * componentState[ordinal-1] != 0 (render_scene_core). */
		if (XwaFlightObject_ComponentState(f, mi) != 0) {
			out->visibility_packed[mi >> 2][mi & 3] = 0.0f;
			any = 1;
			continue;
		}
		const AeronMeshRot* r = &mesh->component_rot[mi];
		if (!r->has_rotation || XwaFlightObject_MeshAngle(f, mi) == 0) {
			continue;
		}
		/* Classic: mesh.rotAngle = meshRotation[ordinal-1] * 2pi/256
		 * about the OPT rotation node's pivot/axis — but the classic
		 * chain NETS a rotation by -rotAngle on the vertices:
		 * Math3D_BuildAxisAngleMatrix stores R(angle)^T, ApplyRotation-
		 * Scale accumulates via MulMatrix3x3T, and the model->eye
		 * transform consumes viewOrient transposed (RotateVec3), an odd
		 * number of transposes. EngineGlow_MeshRotationAngleQ16's
		 * explicit -meshRotation corroborates. Our table is consumed
		 * straight (v' = R v), so negate here. mesh_angle carries
		 * meshRotation in 1/256 units. */
		const float angle =
			(float)XwaFlightObject_MeshAngle(f, mi) * (-2.0f * 3.14159265358979323846f / 65536.0f);
		float local_rotation[3][4];
		ship_mat3x4_rotation_about_pivot(local_rotation, r->axis, r->pivot, angle);
		if (has_bwing_compensation) {
			ship_mat3x4_mul(out->rows[mi], bwing_compensation, local_rotation);
		} else {
			memcpy(out->rows[mi], local_rotation, sizeof out->rows[mi]);
		}
		any = 1;
	}
	ship_mesh_table_controls(mesh, NULL, out);
	return any;
}

int XwaRemasterShip_BuildHiddenMeshTable(const AeronSceneMesh* mesh, const uint8_t* component_state,
										 uint32_t count, AeronSceneMeshTable* out) {
	if (!mesh || !component_state || !out) {
		return 0;
	}
	uint32_t components = ship_state_components(mesh);
	if (components > count) {
		components = count;
	}
	int any = 0;
	ship_mesh_table_init(mesh, NULL, out);
	for (uint32_t mi = 0; mi < components; mi++) {
		if (component_state[mi] != 0) {
			out->visibility_packed[mi >> 2][mi & 3] = 0.0f;
			any = 1;
		}
	}
	ship_mesh_table_controls(mesh, NULL, out);
	return any;
}

int XwaRemasterShip_BuildPreviousMeshTable(const AeronSceneMesh* mesh, const XwaFlightObject* current,
										   const XwaFlightObject* previous, AeronSceneMeshTable* out) {
	if (!mesh || !current || !previous || !out || !current->has_craft || !previous->has_craft ||
		current->object_type != previous->object_type) {
		return 0;
	}
	if (!current->bridge_aligned && !mesh->has_any_rotation) {
		return 0;
	}
	const uint32_t components = ship_state_components(mesh);
	if (current->bridge_aligned) {
		const int bridge_component = ship_bwing_bridge_component(mesh, components);
		/* Bridge rotation drives every root, independently of whether the
		 * Bridge mesh itself has a usable local rotation node. */
		if (bridge_component >= 0 && XwaFlightObject_MeshAngle(current, bridge_component) !=
										 XwaFlightObject_MeshAngle(previous, bridge_component)) {
			XwaRemasterShip_BuildMeshTable(mesh, previous, out);
			return 1;
		}
	}
	for (uint32_t mi = 0; mi < components; ++mi) {
		if (mesh->component_rot[mi].has_rotation &&
			XwaFlightObject_MeshAngle(current, mi) != XwaFlightObject_MeshAngle(previous, mi)) {
			/* BuildMeshTable always initializes out. Its zero return is expected
			 * when the previous pose is identity and the current pose is not. */
			XwaRemasterShip_BuildMeshTable(mesh, previous, out);
			return 1;
		}
	}
	return 0;
}

int XwaRemasterShip_BuildDebrisMeshTable(const AeronSceneMesh* mesh, const XwaFlightObject* f,
										 AeronSceneMeshTable* out) {
	if (!mesh || !f || !out) {
		return 0;
	}
	const uint32_t comp = (uint32_t)(f->type_specific_0 >> 1);
	/* Every component of the model is filled: the shader clamps a vertex's
	 * component into the table, so a shorter table would show other ones. */
	out->component_count = ship_table_rows(mesh);
	if (comp >= out->component_count) {
		return 0;
	}
	for (uint32_t mi = 0; mi < out->component_count; mi++) {
		ship_mat3x4_identity(out->rows[mi]);
		out->visibility_packed[mi >> 2][mi & 3] = mi == comp ? 1.0f : 0.0f;
		out->highlight_packed[mi >> 2][mi & 3] = 0.0f;
		out->markings_packed[mi >> 2][mi & 3] = 0.0f;
		out->emissive_packed[mi >> 2][mi & 3] = 1.0f;
	}
	if (f->spin_angle != 0) {
		/* Snapshots retain native OPT units; the mesh table acts on metres. */
		const float pivot[3] = {
			f->render_offset[0] * AERON_OPT_METERS_PER_UNIT,
			f->render_offset[1] * AERON_OPT_METERS_PER_UNIT,
			f->render_offset[2] * AERON_OPT_METERS_PER_UNIT,
		};
		/* The classic draw-site spin (render_scene_core debris block)
		 * runs the same BuildAxisAngleMatrix/MulMatrix3x3(T) chain as
		 * the rotary meshes, netting -angle on the vertices — negate
		 * for the straight-consumed table (see BuildMeshTable). It
		 * composes with the basis spin FVIEW_calcrotateorient already
		 * applied (the captured rows / Euler mirror include it) — the
		 * classic applies both. The spin axis uses the same model-space
		 * directions as the cooked mesh. */
		const float angle = (float)f->spin_angle * (-2.0f * 3.14159265358979323846f / 65536.0f);
		ship_mat3x4_rotation_about_pivot(out->rows[comp], f->spin_axis, pivot, angle);
	}
	ship_mesh_table_controls(mesh, NULL, out);
	return 1;
}

int XwaRemasterShip_BuildCockpitMeshTable(const AeronSceneMesh* mesh, const XwaCockpit* c,
										  const XwaFlightObject* anchor,
										  const XwaRemasterCockpitControls* controls,
										  AeronSceneMeshTable* out) {
	if (!mesh || !c || !anchor || !out || !anchor->has_craft) {
		return 0;
	}
	if (c->seat == 0) {
		/* The classic swaps only the model handle, then walks the cockpit
		 * OPT with the anchor ObjectRecord's live craft state. */
		const int any = XwaRemasterShip_BuildMeshTable(mesh, anchor, out);
		return ship_mesh_table_controls(mesh, controls, out) || any;
	}

	const uint32_t components = ship_state_components(mesh);
	float bwing_compensation[3][4];
	const int has_bwing_compensation = ship_bwing_compensation(mesh, anchor, components, bwing_compensation);
	out->component_count = ship_table_rows(mesh);
	for (uint32_t mi = 0; mi < out->component_count; mi++) {
		if (has_bwing_compensation) {
			memcpy(out->rows[mi], bwing_compensation, sizeof out->rows[mi]);
		} else {
			ship_mat3x4_identity(out->rows[mi]);
		}
		out->visibility_packed[mi >> 2][mi & 3] = 1.0f;
		out->highlight_packed[mi >> 2][mi & 3] = 0.0f;
		out->markings_packed[mi >> 2][mi & 3] = 0.0f;
		out->emissive_packed[mi >> 2][mi & 3] = 1.0f;
	}
	const float q16 = 2.0f * 3.14159265358979323846f / 65536.0f;
	int any = has_bwing_compensation;
	/* The classic node walk carries the beam rotation into subsequent
	 * gun meshes, and half of it into launcher meshes. */
	const AeronMeshRot* beam_rot = NULL;
	for (uint32_t mi = 0; mi < components; mi++) {
		if (XwaFlightObject_ComponentState(anchor, mi) != 0) {
			out->visibility_packed[mi >> 2][mi & 3] = 0.0f;
			any = 1;
			continue;
		}
		const AeronMeshRot* r = &mesh->component_rot[mi];
		if (!r->has_rotation) {
			continue;
		}
		if (r->mesh_type == XWA_SNAP_MESH_ROTARY_BEAM) {
			beam_rot = r;
			if (c->aim_angle_b != 0) {
				float local_rotation[3][4];
				ship_mat3x4_rotation_about_pivot(local_rotation, r->axis, r->pivot,
												 (float)c->aim_angle_b * q16);
				if (has_bwing_compensation) {
					ship_mat3x4_mul(out->rows[mi], bwing_compensation, local_rotation);
				} else {
					memcpy(out->rows[mi], local_rotation, sizeof out->rows[mi]);
				}
				any = 1;
			}
			continue;
		}

		if (r->mesh_type == XWA_SNAP_MESH_ROTARY_GUN_TURRET ||
			r->mesh_type == XWA_SNAP_MESH_ROTARY_LAUNCHER) {
			const int inherit_half = r->mesh_type == XWA_SNAP_MESH_ROTARY_LAUNCHER;
			const float inherited_angle =
				beam_rot ? (float)c->aim_angle_b * q16 * (inherit_half ? 0.5f : 1.0f) : 0.0f;
			float own[3][4];
			float local_rotation[3][4];
			ship_mat3x4_identity(own);
			if (c->aim_angle_a != 0) {
				ship_mat3x4_rotation_about_pivot(own, r->axis, r->pivot, (float)-c->aim_angle_a * q16);
			}
			if (inherited_angle != 0.0f) {
				float inherited[3][4];
				ship_mat3x4_rotation_about_pivot(inherited, beam_rot->axis, beam_rot->pivot, inherited_angle);
				ship_mat3x4_mul(local_rotation, inherited, own);
			} else if (c->aim_angle_a != 0) {
				memcpy(local_rotation, own, sizeof local_rotation);
			}
			if (c->aim_angle_a != 0 || inherited_angle != 0.0f) {
				if (has_bwing_compensation) {
					ship_mat3x4_mul(out->rows[mi], bwing_compensation, local_rotation);
				} else {
					memcpy(out->rows[mi], local_rotation, sizeof out->rows[mi]);
				}
				any = 1;
			}
		}
	}
	return ship_mesh_table_controls(mesh, controls, out) || any;
}

/* Whether two snapshots' entries of the same craft show different
 * componentState values. */
static int ship_component_states_differ(const XwaFlightObject* a, const XwaFlightObject* b) {
	return a->mesh_count != b->mesh_count ||
		   (a->mesh_count != 0 && memcmp(a->component_state, b->component_state, a->mesh_count) != 0);
}

int XwaRemasterShip_BuildPreviousCockpitMeshTable(
	const AeronSceneMesh* mesh, const XwaCockpit* current_cockpit, const XwaFlightObject* current_anchor,
	const XwaRemasterCockpitControls* current_controls, const XwaCockpit* previous_cockpit,
	const XwaFlightObject* previous_anchor, const XwaRemasterCockpitControls* previous_controls,
	AeronSceneMeshTable* out) {
	if (!mesh || !current_cockpit || !current_anchor || !previous_cockpit || !previous_anchor || !out ||
		!current_anchor->has_craft || !previous_anchor->has_craft ||
		current_anchor->object_type != previous_anchor->object_type ||
		current_cockpit->seat != previous_cockpit->seat) {
		return 0;
	}
	/* Moving controls need the previous pose for their motion vectors. */
	if (mesh->control_count != 0 && current_controls && previous_controls &&
		memcmp(current_controls, previous_controls, sizeof *current_controls) != 0) {
		XwaRemasterShip_BuildCockpitMeshTable(mesh, previous_cockpit, previous_anchor, previous_controls,
											  out);
		return 1;
	}

	if (current_cockpit->seat == 0) {
		if (ship_component_states_differ(current_anchor, previous_anchor)) {
			XwaRemasterShip_BuildCockpitMeshTable(mesh, previous_cockpit, previous_anchor, previous_controls,
												  out);
			return 1;
		}
		if (XwaRemasterShip_BuildPreviousMeshTable(mesh, current_anchor, previous_anchor, out)) {
			ship_mesh_table_controls(mesh, previous_controls, out);
			return 1;
		}
		return 0;
	}

	int changed = current_cockpit->aim_angle_a != previous_cockpit->aim_angle_a ||
				  current_cockpit->aim_angle_b != previous_cockpit->aim_angle_b ||
				  ship_component_states_differ(current_anchor, previous_anchor);
	if (!changed && current_anchor->bridge_aligned) {
		const uint32_t components = ship_state_components(mesh);
		const int bridge_component = ship_bwing_bridge_component(mesh, components);
		changed = bridge_component >= 0 && XwaFlightObject_MeshAngle(current_anchor, bridge_component) !=
											   XwaFlightObject_MeshAngle(previous_anchor, bridge_component);
	}
	if (!changed) {
		return 0;
	}

	/* The previous pose may be identity; the initialized table is still
	 * required when the current cockpit has just begun moving. */
	XwaRemasterShip_BuildCockpitMeshTable(mesh, previous_cockpit, previous_anchor, previous_controls, out);
	return 1;
}

/* The random number for the classic glow flicker. The original takes it from
 * GameRand2 when it draws the glows. The port draws from a snapshot and must
 * not change the game's random numbers, so it computes the number from the
 * craft's slot and the game time. A frame then looks the same every time it
 * is rendered. */
static uint32_t ship_flicker_rand(const XwaFlightObject* f, int32_t game_time_ticks) {
	uint32_t x = (uint32_t)f->slot * 0x9E3779B9u ^ (uint32_t)game_time_ticks * 0x85EBCA6Bu;
	x ^= x >> 16;
	x *= 0x7FEB352Du;
	x ^= x >> 15;
	x *= 0x846CA68Bu;
	x ^= x >> 16;
	return x;
}

float XwaRemasterShip_EngineGlowScale(const XwaFlightObject* f, int32_t game_time_ticks) {
	if (!f || !f->has_craft || !f->eg_output_scale || !f->eg_working) {
		return 0.0f;
	}
	if (!f->eg_slam && f->craft_state != XWA_SNAP_CRAFT_STATE_ENTERING_HYPERSPACE &&
		f->craft_state != XWA_SNAP_CRAFT_STATE_LEAVING_HYPERSPACE) {
		/* Power-margin formula (EngineGlow_RenderObjectGlows): margin =
		 * 16 - redirects, scaled by engineOutputScale and throttle,
		 * ~6% flicker, floor 0.35. */
		const int margin =
			16 - (int)f->eg_shield_redirect - (int)f->eg_laser_redirect - (int)f->eg_beam_level;
		const float redirect =
			(float)((double)margin * 0.0625 * ((double)f->eg_output_scale * 0.000015259022));
		float s = (float)((double)f->eg_throttle * 0.00001525902189669642 *
						  ((1.0 - (double)(ship_flicker_rand(f, game_time_ticks) & 0xf) * 0.0040000002) *
						   (double)redirect));
		if (s < 0.34999999f) {
			s = 0.34999999f;
		}
		return s;
	}
	/* Entering or leaving hyperspace, or SLAM on: speed-boost window over
	 * maxSpeedCache. */
	const double boost_window = (double)(4 * (3600 - (int)f->eg_max_speed));
	const double speed_delta = (double)((int)f->speed - (int)f->eg_max_speed);
	if (boost_window <= 0.0) {
		return 12.0f;
	}
	if (speed_delta <= boost_window) {
		return 1.0f - (float)(speed_delta / boost_window) * -11.0f;
	}
	return 12.0f;
}

void XwaRemasterShip_SubmitEngineGlows(AeronScene3D* scene, const AeronSceneMesh* mesh,
									   const float transform[16], float model_scale,
									   const AeronSceneMeshTable* table, const uint32_t* knockout_mask,
									   const uint32_t* hidden_mask, float scale, const float crows[9],
									   const float cam_pos[3], uint32_t view_mask, const XwaAssetRef* tex) {
	if (!scene || !mesh || !mesh->engine_glow_count || !transform || scale <= 0.0f ||
		s_engine_emissive_strength <= 0.0f || !tex || !tex->texture) {
		return;
	}
	const float k = model_scale > 0.0f ? model_scale : 1.0f;
	/* Classic corner UVs, RenderQuad_DrawGlow rim order; center UV is
	 * the sub-rect middle (scene derives center pos/UV as averages). */
	static const float rim_uv[4][2] = {
		{ 0.0f, 0.0f },
		{ 1.0f, 0.0f },
		{ 1.0f, 1.0f },
		{ 0.0f, 1.0f },
	};
	const float du = tex->u1 - tex->u0;
	const float dv = tex->v1 - tex->v0;

	for (uint32_t gi = 0; gi < mesh->engine_glow_count; gi++) {
		const AeronFlightEngineGlow* g = &mesh->engine_glows[gi];
		if (!g->enabled || (knockout_mask && gi < 256 && (knockout_mask[gi >> 5] & (1u << (gi & 31)))) ||
			(hidden_mask && gi < 256 && (hidden_mask[gi >> 5] & (1u << (gi & 31))))) {
			continue;
		}
		/* A glow is not drawn without its component (destroyed, or hidden
		 * by an object profile). */
		if (table && g->component_index < ship_table_rows(mesh) &&
			table->visibility_packed[g->component_index >> 2][g->component_index & 3] == 0.0f) {
			continue;
		}

		/* Emitter anchor + axes in model space, articulated by the
		 * instance's mesh table (the same affine the mesh's vertices
		 * get in the VS — glows follow their rotary mesh exactly). */
		float p[3] = { g->position.x, g->position.y, g->position.z };
		float ax_look[3] = { g->look.x, g->look.y, g->look.z };
		float ax_right[3] = { g->right.x, g->right.y, g->right.z };
		float ax_up[3] = { g->up.x, g->up.y, g->up.z };
		if (table && g->component_index < ship_table_rows(mesh)) {
			const float (*rw)[4] = table->rows[g->component_index];
			float tp[3], tv[3];
			for (int r = 0; r < 3; r++) {
				tp[r] = rw[r][0] * p[0] + rw[r][1] * p[1] + rw[r][2] * p[2] + rw[r][3];
			}
			memcpy(p, tp, sizeof tp);
			for (int r = 0; r < 3; r++)
				tv[r] = rw[r][0] * ax_look[0] + rw[r][1] * ax_look[1] + rw[r][2] * ax_look[2];
			memcpy(ax_look, tv, sizeof tv);
			for (int r = 0; r < 3; r++)
				tv[r] = rw[r][0] * ax_right[0] + rw[r][1] * ax_right[1] + rw[r][2] * ax_right[2];
			memcpy(ax_right, tv, sizeof tv);
			for (int r = 0; r < 3; r++)
				tv[r] = rw[r][0] * ax_up[0] + rw[r][1] * ax_up[1] + rw[r][2] * ax_up[2];
			memcpy(ax_up, tv, sizeof tv);
		}

		/* Model -> instance space (transform is fl_model_matrix layout:
		 * rows of the 3x4 are the space-axes' model components; scale k
		 * rides the matrix — axes divide it back out). */
		float sp[3], s_look[3], s_right[3], s_up[3];
		for (int r = 0; r < 3; r++) {
			sp[r] = transform[r * 4 + 0] * p[0] + transform[r * 4 + 1] * p[1] + transform[r * 4 + 2] * p[2] +
					transform[r * 4 + 3];
			s_look[r] = (transform[r * 4 + 0] * ax_look[0] + transform[r * 4 + 1] * ax_look[1] +
						 transform[r * 4 + 2] * ax_look[2]) /
						k;
			s_right[r] = (transform[r * 4 + 0] * ax_right[0] + transform[r * 4 + 1] * ax_right[1] +
						  transform[r * 4 + 2] * ax_right[2]) /
						 k;
			s_up[r] = (transform[r * 4 + 0] * ax_up[0] + transform[r * 4 + 1] * ax_up[1] +
					   transform[r * 4 + 2] * ax_up[2]) /
					  k;
		}

		/* Space -> view (identity camera when crows/cam_pos are NULL). */
		float c[3], look_v[3], right_v[3], up_v[3];
		if (crows && cam_pos) {
			const float d0 = sp[0] - cam_pos[0], d1 = sp[1] - cam_pos[1], d2 = sp[2] - cam_pos[2];
			for (int r = 0; r < 3; r++) {
				c[r] = crows[r * 3 + 0] * d0 + crows[r * 3 + 1] * d1 + crows[r * 3 + 2] * d2;
				look_v[r] = crows[r * 3 + 0] * s_look[0] + crows[r * 3 + 1] * s_look[1] +
							crows[r * 3 + 2] * s_look[2];
				right_v[r] = crows[r * 3 + 0] * s_right[0] + crows[r * 3 + 1] * s_right[1] +
							 crows[r * 3 + 2] * s_right[2];
				up_v[r] =
					crows[r * 3 + 0] * s_up[0] + crows[r * 3 + 1] * s_up[1] + crows[r * 3 + 2] * s_up[2];
			}
		} else {
			memcpy(c, sp, sizeof c);
			memcpy(look_v, s_look, sizeof look_v);
			memcpy(right_v, s_right, sizeof right_v);
			memcpy(up_v, s_up, sizeof up_v);
		}

		/* Classic culls (EngineGlow_BuildProjectedQuad): behind/at the
		 * eye plane, or projected size under a pixel (max dim x 256 /
		 * viewZ, the classic focal). Dims scale with the model. */
		const float dim_x = k * g->dimensions.x;
		const float dim_y = k * g->dimensions.y;
		const float dim_z = k * g->dimensions.z;
		if (c[2] < 1.0f) {
			continue;
		}
		float maxdim = dim_x > dim_y ? dim_x : dim_y;
		if (dim_z > maxdim) {
			maxdim = dim_z;
		}
		if (maxdim * 256.0f / c[2] < 1.0f) {
			continue;
		}

		/* Corner build — rect for elongated dims, view-aligned diamond
		 * for round ones (ratio in (0.85, 1.2)); the classic clamps the
		 * geometric scale at 0.8. */
		const float clamped = scale >= 0.80000001f ? 0.80000001f : scale;
		float corners[4][3];
		const float ratio = g->dimensions.y != 0.0f ? g->dimensions.x / g->dimensions.y : 1.0f;
		if (ratio <= 0.85000002f || ratio >= 1.2f) {
			/* Classic axis pairing (EngineGlow_BuildRectQuadCorners via
			 * BuildProjectedQuad's call: firstAxisView = the rotated
			 * RIGHT axis rides the `upAxisView` param with dims.x, the
			 * UP axis the `rightAxisView` param with dims.y). */
			const float as = dim_x * clamped * 0.5f;
			const float bs = dim_y * clamped * 0.5f;
			for (int r = 0; r < 3; r++) {
				const float a = right_v[r] * as;
				const float b = up_v[r] * bs;
				corners[0][r] = c[r] - a + b;
				corners[1][r] = c[r] + a + b;
				corners[2][r] = c[r] + a - b;
				corners[3][r] = c[r] - a - b;
			}
		} else {
			const float radius = clamped * dim_x * 1.415f * 0.5f;
			const float dot_f = right_v[0] * c[0] + right_v[1] * c[1] + right_v[2] * c[2];
			const float dot_s = up_v[0] * c[0] + up_v[1] * c[1] + up_v[2] * c[2];
			const float len = sqrtf(dot_f * dot_f + dot_s * dot_s);
			float major[3], minor[3];
			if (len == 0.0f) {
				memcpy(major, right_v, sizeof major);
				memcpy(minor, up_v, sizeof minor);
			} else {
				const float fw = dot_f / len;
				const float sw = dot_s / len;
				for (int r = 0; r < 3; r++) {
					major[r] = up_v[r] * sw + right_v[r] * fw;
					minor[r] = right_v[r] * sw - up_v[r] * fw;
				}
			}
			for (int r = 0; r < 3; r++) {
				corners[0][r] = c[r] + minor[r] * radius;
				corners[1][r] = c[r] + major[r] * radius;
				corners[2][r] = c[r] - minor[r] * radius;
				corners[3][r] = c[r] - major[r] * radius;
			}
		}

		/* Look-axis depth extrusion (EngineGlow_ExtrudeQuadAlongViewNormal):
		 * per corner, push along the look axis by the corner's depth
		 * delta from the center — the facing-dependent sign and the
		 * asymmetric gains reproduce the classic exactly (10000/32768
		 * on the negative side, scale x dim.z on the positive). */
		{
			const float center_dot = look_v[0] * c[0] + look_v[1] * c[1] + look_v[2] * c[2];
			const float pos_gain = scale * dim_z;
			for (int ci = 0; ci < 4; ci++) {
				const float z_delta = center_dot < 0.0f ? corners[ci][2] - c[2] : c[2] - corners[ci][2];
				const float gain = z_delta < 0.0f ? (10000.0f / 32768.0f) : pos_gain;
				for (int r = 0; r < 3; r++) {
					corners[ci][r] += look_v[r] * z_delta * gain;
				}
			}
		}

		/* Colors: flight-model glow colors are sRGB 0..1 (an OPT's
		 * 0xAARRGGBB, decoded) — linearize like every other classic color. The
		 * glow atlas is PREMULTIPLIED (imgbake KTX2 convention), so the
		 * PMA blend + tint RGB pre-scaled by tint alpha keep the
		 * classic straight-alpha modulate (straight blending crushed
		 * the soft glow rims by applying alpha twice). Emissive strength
		 * boosts HDR RGB without changing alpha coverage. */
		float core[4], outer[4];
		core[3] = g->core_rgba[3];
		outer[3] = g->outer_rgba[3];
		for (int ch = 0; ch < 3; ch++) {
			core[ch] = XwaRemaster_SrgbToLinear(g->core_rgba[ch]) * core[3] * s_engine_emissive_strength;
			outer[ch] = XwaRemaster_SrgbToLinear(g->outer_rgba[ch]) * outer[3] * s_engine_emissive_strength;
		}

		AeronSceneBillboardDesc d;
		memset(&d, 0, sizeof d);
		d.texture = tex->texture;
		d.blend = AERON_SCENE_BILLBOARD_BLEND_PMA;
		d.stage = AERON_SCENE_BILLBOARD_STAGE_OVERLAY;
		d.view_mask = view_mask;
		d.center_color = core;
		for (int v = 0; v < 4; v++) {
			/* View corners -> submission space (inverse of the camera
			 * rotation above; identity camera passes through). */
			if (crows && cam_pos) {
				for (int r = 0; r < 3; r++) {
					d.corners[v][r] = cam_pos[r] + crows[0 * 3 + r] * corners[v][0] +
									  crows[1 * 3 + r] * corners[v][1] + crows[2 * 3 + r] * corners[v][2];
				}
			} else {
				memcpy(d.corners[v], corners[v], sizeof d.corners[v]);
			}
			d.uv[v][0] = tex->u0 + rim_uv[v][0] * du;
			d.uv[v][1] = tex->v0 + rim_uv[v][1] * dv;
			memcpy(d.colors[v], outer, sizeof outer);
		}
		AeronScene_AddBillboard(scene, &d);
	}
}

int XwaRemasterShip_ScenePointLight(const XwaShipPointLight* light, float match_distance_m, float range_scale,
									float exposure, AeronSceneLight* out) {
	if (!light || !out || !(exposure > 0.0f)) {
		return 0;
	}
	/* The classic law lights a texture by 0.5 * c / d, as a classic
	 * directional light of brightness 0.5 * c / d would. Such a light gives
	 * an illuminance of G times its brightness (the classic light
	 * calibration), and a point light I / d^2: equal at the match distance D
	 * (world units) when I = 0.5 * c * D * G. */
	const float distance_m = light->match_distance_m > 0.0f ? light->match_distance_m : match_distance_m;
	const float scale = 0.5f * distance_m * AERON_OPT_UNITS_PER_METER * XwaRemaster_ClassicLightIlluminance();
	float peak = 0.0f;
	memset(out, 0, sizeof *out);
	for (int c = 0; c < 3; c++) {
		out->pos[c] = light->pos[c];
		out->half_axis[c] = light->half_axis[c];
		out->color[c] = light->color[c] * scale;
		if (out->color[c] > peak) {
			peak = out->color[c];
		}
	}
	out->radius = sqrtf(peak * exposure / AERON_SCENE_LIGHT_CUTOFF) * range_scale;
	out->source_radius = XWA_SHIP_POINT_LIGHT_RADIUS_M * AERON_OPT_UNITS_PER_METER;
	return peak > 0.0f && isfinite(peak) && out->radius > 0.0f && isfinite(out->radius) &&
		   isfinite(out->pos[0]) && isfinite(out->pos[1]) && isfinite(out->pos[2]);
}

uint32_t XwaRemasterShip_CollectEngineGlowPointLights(const AeronSceneMesh* mesh, const float transform[16],
													  const AeronSceneMeshTable* table,
													  const XwaFlightObject* f, XwaShipPointLight* out,
													  uint32_t max, uint32_t* dropped) {
	if (dropped) {
		*dropped = 0;
	}
	if (!mesh || !mesh->engine_glow_count || !transform || !f || (!out && max > 0)) {
		return 0;
	}
	/* Classic engineScale for the LIGHT law
	 * (FlightLight_AppendScenePointLightForObject's modelIndex branch):
	 * power margin x output scale only — no throttle term, no flicker,
	 * no floor (all of which belong to the glow SIZE law). */
	const float engine_scale = (float)(16 - f->eg_laser_redirect - f->eg_shield_redirect - f->eg_beam_level) *
							   0.0625f * ((float)f->eg_output_scale * 0.000015259022f);
	if (engine_scale <= 0.0f) {
		return 0;
	}

	uint32_t n = 0;
	for (uint32_t gi = 0; gi < mesh->engine_glow_count; gi++) {
		const AeronFlightEngineGlow* g = &mesh->engine_glows[gi];
		/* Classic gates: disabled emitters and small glows skip (raw
		 * OPT dims; only LARGE engines — capitals — light their hull).
		 * The classic light law does NOT consult damage knockouts. */
		const float dim_x = g->dimensions.x * AERON_OPT_UNITS_PER_METER;
		const float dim_y = g->dimensions.y * AERON_OPT_UNITS_PER_METER;
		const float dim_z = g->dimensions.z * AERON_OPT_UNITS_PER_METER;
		if (!g->enabled || (dim_x <= 2000.0f && dim_y <= 2000.0f)) {
			continue;
		}
		/* Nor while the model's `engine_glows` hides the glow. */
		if (gi < 256 && (f->eg_hidden_mask[gi >> 5] & (1u << (gi & 31)))) {
			continue;
		}
		/* Nor without its component (destroyed, or hidden by an object
		 * profile). */
		if (g->component_index < XWA_SNAP_MAX_MESH_SLOTS &&
			XwaFlightObject_ComponentState(f, g->component_index) != 0) {
			continue;
		}
		const float intensity = dim_z * engine_scale * 300.0f;
		if (intensity <= 0.0f) {
			continue;
		}
		if (n >= max) {
			if (dropped) {
				(*dropped)++;
			}
			continue;
		}

		/* Anchor: mesh-table articulation + instance transform (the
		 * same chain the glow quads use). */
		float p[3] = { g->position.x, g->position.y, g->position.z };
		if (table && g->component_index < ship_table_rows(mesh)) {
			const float (*rw)[4] = table->rows[g->component_index];
			float tp[3];
			for (int r = 0; r < 3; r++) {
				tp[r] = rw[r][0] * p[0] + rw[r][1] * p[1] + rw[r][2] * p[2] + rw[r][3];
			}
			memcpy(p, tp, sizeof tp);
		}
		XwaShipPointLight* l = &out[n++];
		memset(l, 0, sizeof *l);
		for (int r = 0; r < 3; r++) {
			l->pos[r] = transform[r * 4 + 0] * p[0] + transform[r * 4 + 1] * p[1] +
						transform[r * 4 + 2] * p[2] + transform[r * 4 + 3];
		}
		for (int c = 0; c < 3; c++) {
			l->color[c] = XwaRemaster_SrgbToLinear(g->core_rgba[c]) * intensity;
		}
	}
	return n;
}
