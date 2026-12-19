#include "xwa_runtime/models/model_settings.h"

#include "aeron/config_file.h"
#include "aeron/log.h"
#include "xwa/assets/object_type.h"
#include "xwa/frontend/frontend_mission.h"
#include "xwa_runtime/models/ai_attack.h"
#include "xwa_runtime/models/cockpit_view.h"
#include "xwa_runtime/models/component_strength.h"
#include "xwa_runtime/models/craft_hud.h"
#include "xwa_runtime/models/craft_hyperspace.h"
#include "xwa_runtime/models/craft_sounds.h"
#include "xwa_runtime/models/craft_weapons.h"
#include "xwa_runtime/models/docking.h"
#include "xwa_runtime/models/effects.h"
#include "xwa_runtime/models/engine_glows.h"
#include "xwa_runtime/models/gunner_seats.h"
#include "xwa_runtime/models/jamming.h"
#include "xwa_runtime/models/mag_pulse.h"
#include "xwa_runtime/models/mod_files.h"
#include "xwa_runtime/models/model_source.h"
#include "xwa_runtime/models/model_swaps.h"
#include "xwa_runtime/models/shield_recharge.h"
#include "xwa_runtime/models/slam.h"
#include "xwa_runtime/models/stats_profiles.h"
#include "xwa_runtime/models/surfaces.h"
#include "xwa_runtime/models/turret_ignore.h"
#include "xwa_runtime/models/warhead_lock.h"
#include "xwa_runtime/models/weapon_models.h"
#include "xwa_runtime/models/weapon_rates.h"
#include "xwa_runtime/models/weapon_stats.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* One module's group of keys in the model settings files. */
typedef struct ModelSettingsGroup {
	const char* key;
	/* Drops the previous mission's values. */
	void (*clear)(void);
	/* Reads the group of `objectType`'s model. `group` is NULL when the file
	   doesn't have the group. */
	void (*read)(unsigned int objectType, const char* path, const AeronConfigNode* group);
} ModelSettingsGroup;

static const ModelSettingsGroup s_groups[] = {
	{ "hud", XwaCraftHud_ClearModelSettings, XwaCraftHud_ReadModelSettings },
	{ "engine_glows", XwaEngineGlows_ClearModelSettings, XwaEngineGlows_ReadModelSettings },
	{ "surfaces", XwaSurfaces_ClearModelSettings, XwaSurfaces_ReadModelSettings },
	{ "weapons", XwaCraftWeapons_ClearModelSettings, XwaCraftWeapons_ReadModelSettings },
	{ "weapons", XwaWeaponRates_ClearModelSettings, XwaWeaponRates_ReadModelSettings },
	{ "weapons", XwaWeaponStats_ClearModelSettings, XwaWeaponStats_ReadModelSettings },
	{ "weapons", XwaTurretIgnore_ClearModelSettings, XwaTurretIgnore_ReadModelSettings },
	{ "weapons", XwaWeaponModels_ClearModelSettings, XwaWeaponModels_ReadModelSettings },
	{ "stats_profiles", XwaStatsProfiles_ClearModelSettings, XwaStatsProfiles_ReadModelSettings },
	{ "shield", XwaShieldRecharge_ClearModelSettings, XwaShieldRecharge_ReadModelSettings },
	{ "sound", XwaCraftSounds_ClearModelSettings, XwaCraftSounds_ReadModelSettings },
	{ "component_strength", XwaComponentStrength_ClearModelSettings, XwaComponentStrength_ReadModelSettings },
	{ "gunner_seats", XwaGunnerSeats_ClearModelSettings, XwaGunnerSeats_ReadModelSettings },
	{ "warhead_lock", XwaWarheadLock_ClearModelSettings, XwaWarheadLock_ReadModelSettings },
	{ "jamming", XwaJamming_ClearModelSettings, XwaJamming_ReadModelSettings },
	{ "hyperspace", XwaCraftHyperspace_ClearModelSettings, XwaCraftHyperspace_ReadModelSettings },
	{ "docking", XwaDocking_ClearModelSettings, XwaDocking_ReadModelSettings },
	{ "ai_attack", XwaAiAttack_ClearModelSettings, XwaAiAttack_ReadModelSettings },
	{ "mag_pulse", XwaMagPulse_ClearModelSettings, XwaMagPulse_ReadModelSettings },
	{ "slam", XwaSlam_ClearModelSettings, XwaSlam_ReadModelSettings },
	{ "cockpit_view", XwaCockpitView_ClearModelSettings, XwaCockpitView_ReadModelSettings },
	{ "effects", XwaEffects_ClearModelSettings, XwaEffects_ReadModelSettings },
};

/* A model file that this mission has looked for. `file` is NULL when the
   model has no file, or when the file has errors. */
typedef struct ModelSettingsFile {
	char key[XWA_MODEL_SOURCE_KEY_MAX];
	AeronConfigFile* file;
} ModelSettingsFile;

static uint8_t s_read[OBJ_Count];
/* XwaModelSwaps_State when the values were last dropped. */
static int s_swapState;
static ModelSettingsFile* s_files;
static size_t s_fileCount;
static size_t s_fileCapacity;

static void ModelSettings_Path(const char* key, char* path, size_t pathSize) {
	snprintf(path, pathSize, "flight/models/%s.yaml", key);
}

/* Loads a model settings file. Returns NULL when the file is missing, or
   when it can't be read, which stops the game. An empty file sets
   nothing. */
static AeronConfigFile* ModelSettings_LoadFile(const char* path) {
	AeronConfigFile* file = NULL;

	XwaModFiles_Load(path, 1, &file);
	return file;
}

/* Returns the parsed file of model `key`, loading it the first time this
   mission asks for it. Returns NULL when the model has no usable file. */
static const AeronConfigFile* ModelSettings_File(const char* key) {
	char path[XWA_MODEL_SOURCE_KEY_MAX + 32];
	ModelSettingsFile* entry;
	size_t index;

	for (index = 0; index < s_fileCount; ++index) {
		if (strcmp(s_files[index].key, key) == 0) {
			return s_files[index].file;
		}
	}
	if (s_fileCount == s_fileCapacity) {
		const size_t capacity = s_fileCapacity != 0 ? s_fileCapacity * 2 : 32;
		ModelSettingsFile* files = (ModelSettingsFile*)realloc(s_files, capacity * sizeof *files);

		if (files == NULL) {
			return NULL;
		}
		s_files = files;
		s_fileCapacity = capacity;
	}
	ModelSettings_Path(key, path, sizeof path);
	entry = &s_files[s_fileCount++];
	strcpy(entry->key, key);
	entry->file = ModelSettings_LoadFile(path);
	return entry->file;
}

/* Reads `objectType`'s settings. Returns 1 when its model has a file. */
static int ModelSettings_Read(unsigned int objectType) {
	char key[XWA_MODEL_SOURCE_KEY_MAX];
	char path[XWA_MODEL_SOURCE_KEY_MAX + 32];
	const AeronConfigFile* file;
	const AeronConfigNode* root;
	size_t index;

	s_read[objectType] = 1;
	/* The model that the type loads in this mission: a swap's target has its
	   own settings. */
	if (!XwaModelSwaps_TypeKey(objectType, key)) {
		return 0;
	}
	file = ModelSettings_File(key);
	if (file == NULL) {
		return 0;
	}
	ModelSettings_Path(key, path, sizeof path);
	root = AeronConfigFile_Root(file);
	for (index = 0; index < sizeof s_groups / sizeof s_groups[0]; ++index) {
		s_groups[index].read(objectType, path, AeronConfigNode_MapGet(root, s_groups[index].key));
	}
	return 1;
}

static void ModelSettings_Clear(void) {
	size_t index;

	for (index = 0; index < s_fileCount; ++index) {
		AeronConfigFile_Destroy(s_files[index].file);
	}
	s_fileCount = 0;
	memset(s_read, 0, sizeof s_read);
	for (index = 0; index < sizeof s_groups / sizeof s_groups[0]; ++index) {
		s_groups[index].clear();
	}
}

void XwaModelSettings_ReadGroupAgain(const char* key) {
	char modelKey[XWA_MODEL_SOURCE_KEY_MAX];
	char path[XWA_MODEL_SOURCE_KEY_MAX + 32];
	unsigned int objectType;
	size_t index;

	for (index = 0; index < sizeof s_groups / sizeof s_groups[0]; ++index) {
		if (strcmp(s_groups[index].key, key) == 0) {
			s_groups[index].clear();
		}
	}
	for (objectType = 0; objectType < OBJ_Count; ++objectType) {
		const AeronConfigFile* file;

		if (!s_read[objectType] || !XwaModelSwaps_TypeKey(objectType, modelKey)) {
			continue;
		}
		file = ModelSettings_File(modelKey);
		if (file == NULL) {
			continue;
		}
		ModelSettings_Path(modelKey, path, sizeof path);
		for (index = 0; index < sizeof s_groups / sizeof s_groups[0]; ++index) {
			if (strcmp(s_groups[index].key, key) == 0) {
				s_groups[index].read(objectType, path,
									 AeronConfigNode_MapGet(AeronConfigFile_Root(file), key));
			}
		}
	}
}

void XwaModelSettings_LoadMission(const struct XwaFlightGroup* flightGroups, size_t stride, int count) {
	int index;
	int typeCount = 0;

	ModelSettings_Clear();
	s_swapState = XwaModelSwaps_State();
	for (index = 0; index < count; ++index) {
		const struct XwaFlightGroup* fg =
			(const struct XwaFlightGroup*)((const unsigned char*)flightGroups + (size_t)index * stride);
		const unsigned int objectType = fg->craftType < XWA_CRAFT_TYPE_TO_OBJECT_TYPE_COUNT
											? g_objectTypeTables.craftTypeToObjectType[fg->craftType]
											: OBJ_None;

		if (objectType >= OBJ_Count || s_read[objectType]) {
			continue;
		}
		typeCount += ModelSettings_Read(objectType);
	}
	if (typeCount != 0) {
		Aeron_LogInfo("xwa.models", "flight/models: settings for %d of the mission's object types",
					  typeCount);
	}
}

void XwaModelSettings_Ensure(unsigned int objectType) {
	const int swapState = XwaModelSwaps_State();

	/* In the frontend, each mission has its own swaps, and the tech room has
	   none, so an object type's model can change. */
	if (swapState != s_swapState) {
		ModelSettings_Clear();
		s_swapState = swapState;
	}
	if (objectType < OBJ_Count && !s_read[objectType]) {
		ModelSettings_Read(objectType);
	}
}
