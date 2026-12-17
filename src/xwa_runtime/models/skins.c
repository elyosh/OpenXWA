#include "xwa_runtime/models/skins.h"

#include "aeron/config_file.h"
#include "aeron/log.h"
#include "xwa/assets/object_type.h"
#include "xwa/assets/opt_model.h"
#include "xwa/frontend/frontend_mission.h"
#include "xwa_runtime/models/mission_file.h"
#include "xwa_runtime/models/model_source.h"
#include "xwa_runtime/models/object_profiles.h"
#include "xwa_runtime/runtime/flight_task.h"
#include "xwa_runtime/snapshot/snapshot.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Modern port module; no original counterpart. */

/* g_missionFlightGroups and FrontendMission.flightGroups hold 192. */
#define SKINS_FLIGHT_GROUPS 192
/* A mission can give 512 single craft their own markings, and each can be a
   use. The other places are for the uses that the game registers. */
#define SKINS_USES 768

typedef struct SkinsFlightGroup {
	uint16_t objectType;
	uint8_t markings;
	uint8_t player;
	uint8_t playerCraft; /* the player's craft number in the wave */
	/* The markings of the player's own craft, when the mission gives them
	   (XwaSkins_UseCraftMarkings), or -1. */
	int16_t playerMarkings;
} SkinsFlightGroup;

/* Tells that objects of `objectType` show `markings`, or every markings value
   when `all` is set. They belong to flight group `flightGroup`, or to none
   when it is -1. */
typedef struct SkinsUse {
	uint16_t objectType;
	int16_t flightGroup;
	uint8_t markings;
	uint8_t all;
} SkinsUse;

static XwaSkinSelection s_selections[XWA_SNAP_MAX_SKIN_SELECTIONS];
static uint32_t s_selectionCount;
static SkinsFlightGroup s_flightGroups[SKINS_FLIGHT_GROUPS];
static int s_flightGroupCount;
static SkinsUse s_uses[SKINS_USES];
static int s_useCount;
static int s_usesFullLogged;
static uint64_t s_generation;
/* What the last capture held, to tell when it changes. */
static XwaSkinSelection s_capturedSelections[XWA_SNAP_MAX_SKIN_SELECTIONS];
static uint32_t s_capturedSelectionCount;
static XwaSkinUse s_capturedUses[XWA_SNAP_MAX_SKIN_USES];
static uint32_t s_capturedUseCount;
static int s_captured;
/* The (object type, markings) pairs Skins_Registered accepts, as
   objectType * 512 + markings, or objectType * 512 + 256 for a use of every
   markings value. Each is stored + 1, with linear probing. The set is
   rebuilt on the next lookup after the flight groups or uses change. */
#define SKINS_REGISTERED_SIZE 2048
static uint32_t s_registered[SKINS_REGISTERED_SIZE];
static int s_registeredDirty = 1;
/* The uses added to the snapshot being captured: skin_uses index + 1, with
   linear probing, cleared at the start of each capture. */
#define SKINS_USE_TABLE_SIZE (2 * XWA_SNAP_MAX_SKIN_USES)
static uint16_t s_useTable[SKINS_USE_TABLE_SIZE];
/* The capture builds the lists again only when something they come from
   changes. s_listDirty is set when this module's own data changes. The other
   inputs are compared with the values that the last build used: the model
   names (through the snapshot's OPT asset generation), the cockpit of the
   player's seat, and the previews. */
static int s_listDirty = 1;
static uint64_t s_builtOptGeneration;
static char s_builtCockpit[40];
typedef struct SkinsPreview {
	char name[sizeof((XwaModelPreview*)0)->opt_name];
	int32_t markings;
} SkinsPreview;
static uint32_t s_builtPreviewCount;
static SkinsPreview s_builtPreviews[XWA_SNAP_MAX_MODEL_PREVIEWS];
/* The flight frames run when Skins_RegisterShown last ran. */
static uint32_t s_shownFrames;

void XwaSkins_LoadMission(const char* missionPath) {
	char path[300];
	AeronConfigFile* config = NULL;
	const AeronConfigNode* models;
	size_t model;

	s_selectionCount = 0;
	s_flightGroupCount = 0;
	s_useCount = 0;
	s_registeredDirty = 1;
	s_listDirty = 1;
	s_usesFullLogged = 0;
	if (missionPath == NULL || XwaMissionFile_Load(missionPath, &config, path, sizeof path) <= 0) {
		return;
	}
	models = AeronConfigNode_MapGet(AeronConfigFile_Root(config), "skins");
	if (models != NULL && AeronConfigNode_Type(models) != AERON_CONFIG_MAP) {
		Aeron_LogError("xwa.models", "%s: 'skins' is not a map of models", path);
		models = NULL;
	}
	for (model = 0; models != NULL && model < AeronConfigNode_MapCount(models); ++model) {
		const char* name = AeronConfigNode_MapKeyAt(models, model);
		const AeronConfigNode* markings = AeronConfigNode_MapValueAt(models, model);
		size_t entry;

		if (AeronConfigNode_Type(markings) != AERON_CONFIG_MAP) {
			Aeron_LogWarn("xwa.models", "%s: skins of '%s' are not a map of markings values; ignored", path,
						  name);
			continue;
		}
		for (entry = 0; entry < AeronConfigNode_MapCount(markings); ++entry) {
			const char* key = AeronConfigNode_MapKeyAt(markings, entry);
			const AeronConfigNode* node = AeronConfigNode_MapValueAt(markings, entry);
			/* null: the model's own materials. */
			const char* variant =
				AeronConfigNode_Type(node) == AERON_CONFIG_NULL ? "" : AeronConfigNode_String(node, NULL);
			char* end = NULL;
			const long value = key != NULL ? strtol(key, &end, 10) : -1;
			XwaSkinSelection* selection;

			if (key == NULL || end == key || *end != '\0' || value < 0 || value > 255 || variant == NULL ||
				strlen(name) >= sizeof selection->model || strlen(variant) >= sizeof selection->variant) {
				Aeron_LogWarn("xwa.models",
							  "%s: skin '%s' of '%s' is not a markings value and a variant name or null; "
							  "ignored",
							  path, key != NULL ? key : "", name);
				continue;
			}
			if (s_selectionCount == XWA_SNAP_MAX_SKIN_SELECTIONS) {
				Aeron_LogWarn("xwa.models", "%s: more than %d skin selections; the rest are ignored", path,
							  XWA_SNAP_MAX_SKIN_SELECTIONS);
				break;
			}
			/* Zeroed, as the change check compares every byte. */
			selection = &s_selections[s_selectionCount++];
			memset(selection, 0, sizeof *selection);
			snprintf(selection->model, sizeof selection->model, "%s", name);
			snprintf(selection->variant, sizeof selection->variant, "%s", variant);
			selection->markings = (uint8_t)value;
		}
	}
	AeronConfigFile_Destroy(config);
	Aeron_LogInfo("xwa.models", "%s: %u skin selections", path, s_selectionCount);
}

void XwaSkins_SetFlightGroups(const struct XwaFlightGroup* flightGroups, size_t stride, int count) {
	int index;

	s_flightGroupCount = 0;
	s_registeredDirty = 1;
	s_listDirty = 1;
	for (index = 0; index < count && index < SKINS_FLIGHT_GROUPS; ++index) {
		const struct XwaFlightGroup* fg =
			(const struct XwaFlightGroup*)((const unsigned char*)flightGroups + (size_t)index * stride);
		SkinsFlightGroup* group = &s_flightGroups[s_flightGroupCount++];

		group->objectType = g_objectTypeTables.craftTypeToObjectType[fg->craftType];
		group->markings = fg->markings;
		group->player = fg->playerNumber != 0;
		group->playerCraft = fg->playerCraft;
		group->playerMarkings = -1;
	}
}

/* Whether objects of `objectType` showing `markings` are registered: by a
   flight group or a use. */
static uint32_t Skins_RegisteredSlot(uint32_t key) {
	return (key * 2654435761u) & (SKINS_REGISTERED_SIZE - 1);
}

static void Skins_RegisteredInsert(uint32_t key) {
	uint32_t slot = Skins_RegisteredSlot(key);

	while (s_registered[slot]) {
		if (s_registered[slot] == key + 1) {
			return;
		}
		slot = (slot + 1) & (SKINS_REGISTERED_SIZE - 1);
	}
	s_registered[slot] = key + 1;
}

static int Skins_RegisteredHas(uint32_t key) {
	uint32_t slot = Skins_RegisteredSlot(key);

	while (s_registered[slot]) {
		if (s_registered[slot] == key + 1) {
			return 1;
		}
		slot = (slot + 1) & (SKINS_REGISTERED_SIZE - 1);
	}
	return 0;
}

static int Skins_Registered(uint16_t objectType, int markings) {
	const uint32_t base = (uint32_t)objectType * 512u;
	int index;

	if (s_registeredDirty) {
		memset(s_registered, 0, sizeof s_registered);
		for (index = 0; index < s_flightGroupCount; ++index) {
			Skins_RegisteredInsert((uint32_t)s_flightGroups[index].objectType * 512u +
								   s_flightGroups[index].markings);
		}
		for (index = 0; index < s_useCount; ++index) {
			Skins_RegisteredInsert((uint32_t)s_uses[index].objectType * 512u +
								   (s_uses[index].all ? 256u : s_uses[index].markings));
		}
		s_registeredDirty = 0;
	}
	/* Flight groups and single uses hold markings 0 to 255 only. */
	if (markings >= 0 && markings <= 255 && Skins_RegisteredHas(base + (uint32_t)markings)) {
		return 1;
	}
	return Skins_RegisteredHas(base + 256u);
}

/* Logs once per mission that a list of uses is full. */
static void Skins_LogUsesFull(int capacity) {
	if (!s_usesFullLogged) {
		s_usesFullLogged = 1;
		Aeron_LogWarn("xwa.models", "skins: more than %d markings uses; the rest are ignored", capacity);
	}
}

static void Skins_Register(uint16_t objectType, int flightGroup, int markings, int all) {
	int index;

	for (index = 0; index < s_useCount; ++index) {
		if (s_uses[index].objectType == objectType && s_uses[index].flightGroup == flightGroup &&
			s_uses[index].all == all && s_uses[index].markings == markings) {
			return;
		}
	}
	if (s_useCount == SKINS_USES) {
		Skins_LogUsesFull(SKINS_USES);
		return;
	}
	s_uses[s_useCount].objectType = objectType;
	s_uses[s_useCount].flightGroup = (int16_t)flightGroup;
	s_uses[s_useCount].markings = (uint8_t)markings;
	s_uses[s_useCount++].all = (uint8_t)(all != 0);
	s_registeredDirty = 1;
	s_listDirty = 1;
}

void XwaSkins_UseMarkings(uint16_t objectType, int markings) {
	if (markings >= 0 && markings <= 255) {
		Skins_Register(objectType, -1, markings, 0);
	}
}

void XwaSkins_UseAllMarkings(uint16_t objectType) { Skins_Register(objectType, -1, 0, 1); }

void XwaSkins_UseCraftMarkings(int flightGroupIdx, int craft, int markings) {
	SkinsFlightGroup* group;

	if (flightGroupIdx < 0 || flightGroupIdx >= s_flightGroupCount || markings < 0 || markings > 255) {
		return;
	}
	group = &s_flightGroups[flightGroupIdx];
	Skins_Register(group->objectType, flightGroupIdx, markings, 0);
	if (group->player && group->playerCraft == craft) {
		group->playerMarkings = (int16_t)markings;
		s_listDirty = 1;
	}
}

/* Whether the model loaded as `name` is a GLB. */
static int Skins_IsGlb(const XwaSnapshot* snapshot, const char* name) {
	char key[XWA_MODEL_SOURCE_KEY_MAX];
	char asset[XWA_MODEL_SOURCE_KEY_MAX];
	uint32_t index;

	if (name == NULL || !XwaModelSource_NormalizeKey(name, key)) {
		return 0;
	}
	for (index = 0; index < snapshot->opt_asset_count; ++index) {
		if (snapshot->opt_assets[index].source == XWA_MODEL_SOURCE_GLB &&
			XwaModelSource_NormalizeKey(snapshot->opt_assets[index].name, asset) && strcmp(asset, key) == 0) {
			return 1;
		}
	}
	return 0;
}

/* The safety net: registers the markings of every object shown, so that
   one nothing registered loads its look (its mesh is created again). */
static void Skins_RegisterShown(const XwaSnapshot* snapshot) {
	uint32_t index;

	if (snapshot->scene_kind != XWA_SCENE_FLIGHT) {
		return;
	}
	for (index = 0; index < snapshot->flight_object_count; ++index) {
		const XwaFlightObject* object = &snapshot->flight_objects[index];
		/* A debris chunk draws its source's model with its markings. */
		const uint16_t objectType = object->object_type == XWA_SNAP_TYPE_DEBRIS_CHUNK
										? object->source_object_type
										: object->object_type;

		if (!object->has_mobj || Skins_Registered(objectType, object->node_switch)) {
			continue;
		}
		Skins_Register(objectType, -1, object->node_switch, 0);
		if (Skins_IsGlb(snapshot, XwaSnapshotExport_ModelName(objectType))) {
			Aeron_LogInfo("xwa.models", "skins: '%s' is shown with markings %u, which was not registered",
						  XwaSnapshotExport_ModelName(objectType), (unsigned)object->node_switch);
		}
	}
}

/* Adds the use of `markings` (or every value) by the model loaded as `name`,
   unless it is already in the list. `hidden` has the components that the
   objects' profile hides. It is NULL for objects that are never drawn with a
   ship light. */
static void Skins_AddUse(XwaSnapshot* snapshot, const char* name, int markings, int all,
						 const uint32_t hidden[8]) {
	static const uint32_t none[8];
	const int inFlight = hidden != NULL;
	XwaSkinUse* added;
	char key[XWA_MODEL_SOURCE_KEY_MAX];
	uint32_t hash = 2166136261u;
	uint32_t slot;
	size_t index;

	if (name == NULL || markings < 0 || markings > 255 || !XwaModelSource_NormalizeKey(name, key)) {
		return;
	}
	for (index = 0; key[index]; ++index) {
		hash = (hash ^ (uint8_t)key[index]) * 16777619u;
	}
	hash = (hash ^ (uint32_t)markings) * 16777619u;
	hash = (hash ^ (uint32_t)all) * 16777619u;
	if (!inFlight) {
		hidden = none;
	}
	for (index = 0; index < 8; ++index) {
		hash = (hash ^ hidden[index]) * 16777619u;
	}
	/* Only the low bits choose the slot. Without this, high component numbers
	   wouldn't change them. */
	hash ^= hash >> 16;
	for (slot = hash & (SKINS_USE_TABLE_SIZE - 1); s_useTable[slot];
		 slot = (slot + 1) & (SKINS_USE_TABLE_SIZE - 1)) {
		const XwaSkinUse* use = &snapshot->skin_uses[s_useTable[slot] - 1];

		if (use->markings == markings && use->all_markings == all && use->in_flight == inFlight &&
			memcmp(use->hidden, hidden, sizeof use->hidden) == 0 && strcmp(use->key, key) == 0) {
			return;
		}
	}
	if (snapshot->skin_use_count == XWA_SNAP_MAX_SKIN_USES) {
		Skins_LogUsesFull(XWA_SNAP_MAX_SKIN_USES);
		return;
	}
	added = &snapshot->skin_uses[snapshot->skin_use_count++];
	s_useTable[slot] = (uint16_t)snapshot->skin_use_count;
	/* Zeroed, as the change check compares every byte. */
	memset(added, 0, sizeof *added);
	snprintf(added->key, sizeof added->key, "%s", key);
	added->markings = (uint8_t)markings;
	added->all_markings = (uint8_t)(all != 0);
	added->in_flight = (uint8_t)inFlight;
	memcpy(added->hidden, hidden, sizeof added->hidden);
}

/* Whether the selections and uses differ from the last capture, byte for
   byte, and if so keeps a copy of them. The first capture always counts as
   a change. */
static int Skins_CaptureChanged(const XwaSnapshot* snapshot) {
	const size_t selections = snapshot->skin_selection_count * sizeof snapshot->skin_selections[0];
	const size_t uses = snapshot->skin_use_count * sizeof snapshot->skin_uses[0];

	if (s_captured && snapshot->skin_selection_count == s_capturedSelectionCount &&
		snapshot->skin_use_count == s_capturedUseCount &&
		memcmp(snapshot->skin_selections, s_capturedSelections, selections) == 0 &&
		memcmp(snapshot->skin_uses, s_capturedUses, uses) == 0) {
		return 0;
	}
	memcpy(s_capturedSelections, snapshot->skin_selections, selections);
	memcpy(s_capturedUses, snapshot->skin_uses, uses);
	s_capturedSelectionCount = snapshot->skin_selection_count;
	s_capturedUseCount = snapshot->skin_use_count;
	s_captured = 1;
	return 1;
}

/* Whether an input of the lists that this module doesn't own has changed
   since the last build, and if so remembers its new value. */
static int Skins_InputsChanged(const XwaSnapshot* snapshot) {
	int changed = 0;
	uint32_t preview;

	if (snapshot->opt_asset_generation != s_builtOptGeneration) {
		s_builtOptGeneration = snapshot->opt_asset_generation;
		changed = 1;
	}
	if (strcmp(snapshot->cockpit.model_name, s_builtCockpit) != 0) {
		snprintf(s_builtCockpit, sizeof s_builtCockpit, "%s", snapshot->cockpit.model_name);
		changed = 1;
	}
	for (preview = 0; !changed && preview < snapshot->model_preview_count; ++preview) {
		changed = snapshot->model_previews[preview].node_switch_index != s_builtPreviews[preview].markings ||
				  strcmp(snapshot->model_previews[preview].opt_name, s_builtPreviews[preview].name) != 0;
	}
	if (changed || snapshot->model_preview_count != s_builtPreviewCount) {
		s_builtPreviewCount = snapshot->model_preview_count;
		for (preview = 0; preview < snapshot->model_preview_count; ++preview) {
			snprintf(s_builtPreviews[preview].name, sizeof s_builtPreviews[preview].name, "%s",
					 snapshot->model_previews[preview].opt_name);
			s_builtPreviews[preview].markings = snapshot->model_previews[preview].node_switch_index;
		}
		changed = 1;
	}
	return changed;
}

/* Adds the uses of the player's cockpit and exterior. The exterior hides the
   same components as the craft. The names come from the loaded models, because
   the snapshot doesn't have them before the flight starts, and the meshes
   would then be created twice. In a gunner seat, the snapshot's cockpit is
   the one of that seat. */
static void Skins_AddPlayerUses(XwaSnapshot* snapshot, int markings, const uint32_t hidden[8]) {
	Skins_AddUse(snapshot, XwaSnapshotExport_OptHandleName(g_cockpitModel), markings, 0, NULL);
	Skins_AddUse(snapshot, snapshot->cockpit.model_name, markings, 0, NULL);
	Skins_AddUse(snapshot, XwaSnapshotExport_OptHandleName(g_exteriorModel), markings, 0, hidden);
}

/* Builds the selections and uses of the snapshot. */
static void Skins_BuildLists(XwaSnapshot* snapshot) {
	uint32_t hidden[8];
	int index;
	uint32_t preview;

	memcpy(snapshot->skin_selections, s_selections, s_selectionCount * sizeof s_selections[0]);
	snapshot->skin_selection_count = s_selectionCount;
	snapshot->skin_use_count = 0;
	memset(s_useTable, 0, sizeof s_useTable);
	for (index = 0; index < s_flightGroupCount; ++index) {
		const SkinsFlightGroup* group = &s_flightGroups[index];

		XwaObjectProfiles_Hidden(group->objectType, index, group->markings, hidden);
		Skins_AddUse(snapshot, XwaSnapshotExport_ModelName(group->objectType), group->markings, 0, hidden);
		/* The player's craft shows the flight group's markings, or those that
		   the mission gives it. */
		if (group->player) {
			Skins_AddPlayerUses(snapshot, group->markings, hidden);
			if (group->playerMarkings >= 0) {
				Skins_AddPlayerUses(snapshot, group->playerMarkings, hidden);
			}
		}
	}
	for (index = 0; index < s_useCount; ++index) {
		/* The game picks a craft's profile before it gives the craft its own
		   markings, so the profile depends on the flight group's markings. */
		const int group = s_uses[index].flightGroup;

		XwaObjectProfiles_Hidden(s_uses[index].objectType, group,
								 group >= 0 ? s_flightGroups[group].markings : s_uses[index].markings,
								 hidden);
		Skins_AddUse(snapshot, XwaSnapshotExport_ModelName(s_uses[index].objectType), s_uses[index].markings,
					 s_uses[index].all, hidden);
	}
	for (preview = 0; preview < snapshot->model_preview_count; ++preview) {
		Skins_AddUse(snapshot, snapshot->model_previews[preview].opt_name,
					 snapshot->model_previews[preview].node_switch_index, 0, NULL);
	}
}

void XwaSkins_Capture(XwaSnapshot* snapshot) {
	const uint32_t frames = XwaFlightTask_FramesRun();

	/* Objects only change their markings when the simulation runs, and a
	   new mission is loaded with s_listDirty set. */
	if (s_listDirty || frames != s_shownFrames) {
		s_shownFrames = frames;
		Skins_RegisterShown(snapshot);
	}
	/* Skins_InputsChanged runs first, so that it always remembers the
	   values that the build uses. */
	if (Skins_InputsChanged(snapshot) || s_listDirty || !s_captured) {
		s_listDirty = 0;
		Skins_BuildLists(snapshot);
		if (Skins_CaptureChanged(snapshot)) {
			++s_generation;
		}
	} else {
		/* Each commit writes to another snapshot slot, so the slot gets the
		   lists of the last build. */
		memcpy(snapshot->skin_selections, s_capturedSelections,
			   s_capturedSelectionCount * sizeof s_capturedSelections[0]);
		snapshot->skin_selection_count = s_capturedSelectionCount;
		memcpy(snapshot->skin_uses, s_capturedUses, s_capturedUseCount * sizeof s_capturedUses[0]);
		snapshot->skin_use_count = s_capturedUseCount;
	}
	snapshot->skin_generation = s_generation;
}
