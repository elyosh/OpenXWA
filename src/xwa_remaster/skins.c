#include "xwa_remaster/skins.h"

#include "aeron/asset/flight_light_look.h"
#include "aeron/log.h"
#include "xwa_runtime/models/model_source.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Modern port module; no original counterpart. */

struct XwaRemasterSkinModel {
	char key[XWA_SNAP_OPT_NAME_MAX];
	char glb[XWA_SNAP_SKIN_NAME_MAX]; /* GLB name the mission selections use */
	uint32_t variant_count;
	char** variant_names;
	AeronGltfModel markings; /* the markings list only (Aeron_GltfMarkingsVariant) */
	/* `looks` has what each ship light was baked for, and component_areas has
	 * the surface of each component. look_count is 0 when the model has a
	 * single ship light. */
	uint32_t look_count;
	AeronFlightLook* looks;
	uint32_t component_count;
	float* component_areas;
};

/* Skinned meshes, for the miss log. */
#define SKINS_MAX_MESHES 256
typedef struct SkinsMesh {
	const AeronSceneMesh* mesh;
	char key[XWA_SNAP_OPT_NAME_MAX];
	uint32_t markings_count;
	int miss_logged;
} SkinsMesh;
static SkinsMesh s_meshes[SKINS_MAX_MESHES];

static char* skins_copy(const char* s) {
	const size_t n = strlen(s) + 1;
	char* copy = (char*)malloc(n);
	if (copy) {
		memcpy(copy, s, n);
	}
	return copy;
}

void XwaRemasterSkins_Free(XwaRemasterSkinModel* skin) {
	if (!skin) {
		return;
	}
	for (uint32_t v = 0; skin->variant_names && v < skin->variant_count; v++) {
		free(skin->variant_names[v]);
	}
	free(skin->variant_names);
	free(skin->markings.markings);
	free(skin->looks);
	free(skin->component_areas);
	free(skin);
}

XwaRemasterSkinModel* XwaRemasterSkins_Capture(const AeronFlightModel* flight_model, const char* key) {
	if (!flight_model || (flight_model->render.variant_count == 0 && flight_model->light_look_count < 2)) {
		return NULL;
	}
	const AeronGltfModel* model = &flight_model->render;
	XwaRemasterSkinModel* skin = (XwaRemasterSkinModel*)calloc(1, sizeof *skin);
	if (!skin) {
		return NULL;
	}
	snprintf(skin->key, sizeof skin->key, "%s", key);
	/* The GLB name: flight/models/<glb>.glb. */
	char path[512];
	if (XwaModelSource_GlbPath(key, path, sizeof path)) {
		const char* base = strrchr(path, '/');
		snprintf(skin->glb, sizeof skin->glb, "%s", base ? base + 1 : path);
		char* dot = strrchr(skin->glb, '.');
		if (dot) {
			*dot = '\0';
		}
	}
	if (flight_model->light_look_count > 1) {
		skin->look_count = flight_model->light_look_count;
		skin->component_count = flight_model->component_count;
		skin->looks = malloc(skin->look_count * sizeof *skin->looks);
		skin->component_areas = malloc(skin->component_count * sizeof *skin->component_areas);
		if (!skin->looks || !skin->component_areas) {
			XwaRemasterSkins_Free(skin);
			return NULL;
		}
		for (uint32_t look = 0; look < skin->look_count; look++) {
			skin->looks[look] = flight_model->light_looks[look].look;
		}
		Aeron_FlightComponentAreas(model, skin->component_areas, skin->component_count);
	}
	if (model->variant_count == 0) {
		return skin;
	}
	skin->variant_count = model->variant_count;
	skin->variant_names = (char**)calloc(model->variant_count, sizeof *skin->variant_names);
	skin->markings.markings_count = model->markings_count;
	skin->markings.markings =
		(uint32_t*)calloc(model->markings_count ? model->markings_count : 1, sizeof *skin->markings.markings);
	if (!skin->variant_names || !skin->markings.markings) {
		XwaRemasterSkins_Free(skin);
		return NULL;
	}
	for (uint32_t v = 0; v < model->variant_count; v++) {
		if (model->variant_names[v] && !(skin->variant_names[v] = skins_copy(model->variant_names[v]))) {
			XwaRemasterSkins_Free(skin);
			return NULL;
		}
	}
	memcpy(skin->markings.markings, model->markings, model->markings_count * sizeof *model->markings);
	return skin;
}

static uint32_t skins_variant(const XwaRemasterSkinModel* skin, const char* name) {
	for (uint32_t v = 0; v < skin->variant_count; v++) {
		if (skin->variant_names[v] && strcmp(skin->variant_names[v], name) == 0) {
			return v;
		}
	}
	return AERON_GLTF_NO_VARIANT;
}

uint32_t XwaRemasterSkins_MarkingsVariants(const XwaRemasterSkinModel* skin, const XwaSnapshot* snapshot,
										   uint32_t variants[XWA_REMASTER_MAX_MARKINGS]) {
	uint8_t used[XWA_REMASTER_MAX_MARKINGS] = { 0 };
	int highest = -1;
	if (skin->variant_count == 0) {
		return 0;
	}
	for (uint32_t i = 0; i < snapshot->skin_use_count; i++) {
		const XwaSkinUse* use = &snapshot->skin_uses[i];
		if (strcmp(use->key, skin->key) != 0) {
			continue;
		}
		/* Every value: the list's entries, the last repeating past them. */
		const int last = use->all_markings
							 ? (skin->markings.markings_count ? (int)skin->markings.markings_count - 1 : 0)
							 : use->markings;
		for (int m = use->all_markings ? 0 : last; m <= last; m++) {
			used[m] = 1;
		}
		highest = last > highest ? last : highest;
	}
	/* A model no object is known to use shows markings 0, which objects
	   start with. */
	if (highest < 0) {
		used[0] = 1;
		highest = 0;
	}
	for (int m = 0; m <= highest; m++) {
		variants[m] = AERON_GLTF_NO_VARIANT;
		if (!used[m]) {
			continue;
		}
		const uint32_t fallback = Aeron_GltfMarkingsVariant(&skin->markings, (uint32_t)m);
		uint32_t variant = fallback;
		for (uint32_t i = 0; i < snapshot->skin_selection_count; i++) {
			const XwaSkinSelection* selection = &snapshot->skin_selections[i];
			if (selection->markings != m || strcmp(selection->model, skin->glb) != 0) {
				continue;
			}
			/* An empty selection: the own materials. */
			variant = selection->variant[0] ? skins_variant(skin, selection->variant) : AERON_GLTF_NO_VARIANT;
			if (selection->variant[0] && variant == AERON_GLTF_NO_VARIANT) {
				Aeron_LogWarn("xwa.remaster",
							  "skins: '%s' has no variant '%s' (markings %d); using its default", skin->glb,
							  selection->variant, m);
				variant = fallback;
			}
			break;
		}
		variants[m] = variant;
	}
	return (uint32_t)(highest + 1);
}

/* Adds `look` to the sorted list `looks`, unless it is already there.
 * Returns the new count. */
static uint32_t skins_add_look(uint32_t looks[XWA_REMASTER_MAX_LIGHT_LOOKS], uint32_t count, uint32_t look) {
	uint32_t at = 0;
	while (at < count && looks[at] < look) {
		at++;
	}
	if ((at < count && looks[at] == look) || count == XWA_REMASTER_MAX_LIGHT_LOOKS) {
		return count;
	}
	memmove(&looks[at + 1], &looks[at], (count - at) * sizeof *looks);
	looks[at] = look;
	return count + 1;
}

uint32_t XwaRemasterSkins_LightLooks(const XwaRemasterSkinModel* skin, const XwaSnapshot* snapshot,
									 const uint32_t* variants, uint32_t variant_count,
									 uint32_t looks[XWA_REMASTER_MAX_LIGHT_LOOKS]) {
	uint32_t count = 0;
	if (skin->look_count < 2) {
		return 0;
	}
	for (uint32_t i = 0; i < snapshot->skin_use_count; i++) {
		const XwaSkinUse* use = &snapshot->skin_uses[i];
		if (!use->in_flight || strcmp(use->key, skin->key) != 0) {
			continue;
		}
		/* A use of every markings value can show any entry of `variants`. */
		const uint32_t first = use->all_markings ? 0 : use->markings;
		const uint32_t last = use->all_markings && variant_count ? variant_count - 1 : first;
		for (uint32_t m = first; m <= last; m++) {
			const uint32_t variant = m < variant_count ? variants[m] : AERON_GLTF_NO_VARIANT;
			const uint32_t look =
				Aeron_FlightNearestLook(skin->looks, skin->look_count, skin->component_areas,
										skin->component_count, use->hidden, variant);
			if (look != 0) {
				count = skins_add_look(looks, count, look);
			}
		}
	}
	return count;
}

static uint64_t skins_hash(uint64_t hash, const uint32_t* values, uint32_t count) {
	hash ^= count;
	for (uint32_t i = 0; i < count; i++) {
		hash = (hash ^ values[i]) * 1099511628211ull;
	}
	return hash * 1099511628211ull;
}

uint64_t XwaRemasterSkins_SelectionHash(const uint32_t* variants, uint32_t variant_count,
										const uint32_t* looks, uint32_t look_count) {
	return skins_hash(skins_hash(14695981039346656037ull, variants, variant_count), looks, look_count);
}

void XwaRemasterSkins_NoteMesh(const AeronSceneMesh* mesh, const char* key, uint32_t markings_count) {
	for (uint32_t i = 0; i < SKINS_MAX_MESHES; i++) {
		if (!s_meshes[i].mesh) {
			s_meshes[i].mesh = mesh;
			snprintf(s_meshes[i].key, sizeof s_meshes[i].key, "%s", key);
			s_meshes[i].markings_count = markings_count;
			s_meshes[i].miss_logged = 0;
			return;
		}
	}
}

void XwaRemasterSkins_ForgetMesh(const AeronSceneMesh* mesh) {
	for (uint32_t i = 0; mesh && i < SKINS_MAX_MESHES; i++) {
		if (s_meshes[i].mesh == mesh) {
			memset(&s_meshes[i], 0, sizeof s_meshes[i]);
		}
	}
}

void XwaRemasterSkins_CheckMarkings(const AeronSceneMesh* mesh, uint32_t markings) {
	/* A mesh with skins was created for markings 0 to variant_rows - 1, and
	   a mesh without skins has variant_count 0. So only a miss needs the
	   table, for the model name and the flag that logs it once. */
	if (!mesh || mesh->variant_count == 0 || markings < mesh->variant_rows) {
		return;
	}
	for (uint32_t i = 0; i < SKINS_MAX_MESHES; i++) {
		SkinsMesh* entry = &s_meshes[i];
		if (entry->mesh == mesh) {
			if (markings >= entry->markings_count && !entry->miss_logged) {
				entry->miss_logged = 1;
				Aeron_LogWarn("xwa.remaster", "skins: '%s' shown with markings %u but loaded for 0..%u",
							  entry->key, markings, entry->markings_count - 1u);
			}
			return;
		}
	}
}
