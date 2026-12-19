#include "xwa_runtime/models/slam.h"

#include "aeron/config_file.h"
#include "aeron/log.h"
#include "xwa/assets/object_type.h"
#include "xwa/audio/fsfx.h"
#include "xwa/flight/hud/hud.h"
#include "xwa/flight/object/object.h"
#include "xwa_runtime/models/craft_sounds.h"
#include "xwa_runtime/models/mission_settings.h"
#include "xwa_runtime/models/model_settings.h"

#include <stdint.h>
#include <string.h>

/* The cost of a model that doesn't set it. */
#define SLAM_DEFAULT_COST 4
/* The sounds of the original game that play when the mod sets none: the
   Imperial hyperspace start, and the hyperspace end. */
#define SLAM_ON_SOUND 115
#define SLAM_OFF_SOUND 117
/* A laser rack holds at most 127 charge points. */
#define SLAM_MAX_COST 127

typedef struct SlamModel {
	uint8_t equipped;
	uint8_t hasCost;
	uint8_t cost;
} SlamModel;

static SlamModel s_models[OBJ_Count];

void XwaSlam_ClearModelSettings(void) { memset(s_models, 0, sizeof s_models); }

void XwaSlam_ReadModelSettings(unsigned int objectType, const char* path, const AeronConfigNode* group) {
	SlamModel* model;
	size_t index;

	if (objectType >= OBJ_Count || group == NULL) {
		return;
	}
	if (AeronConfigNode_Type(group) != AERON_CONFIG_MAP) {
		Aeron_LogWarn("xwa.models", "%s:%d: slam isn't a map. It is ignored", path,
					  AeronConfigNode_Line(group));
		return;
	}
	model = &s_models[objectType];
	for (index = 0; index < AeronConfigNode_MapCount(group); ++index) {
		const char* key = AeronConfigNode_MapKeyAt(group, index);
		const AeronConfigNode* child = AeronConfigNode_MapValueAt(group, index);

		if (strcmp(key, "equipped") == 0) {
			if (AeronConfigNode_Type(child) != AERON_CONFIG_BOOL) {
				Aeron_LogWarn("xwa.models", "%s:%d: slam.equipped must be true or false. It is ignored", path,
							  AeronConfigNode_Line(child));
				continue;
			}
			model->equipped = AeronConfigNode_Bool(child, 0) != 0;
		} else if (strcmp(key, "enable_cost") == 0) {
			int64_t cost;

			if (AeronConfigNode_Type(child) != AERON_CONFIG_INT ||
				(cost = AeronConfigNode_Int(child, -1)) < 0 || cost > SLAM_MAX_COST) {
				Aeron_LogWarn("xwa.models",
							  "%s:%d: slam.enable_cost must be a whole number from 0 to %d. It is ignored",
							  path, AeronConfigNode_Line(child), SLAM_MAX_COST);
				continue;
			}
			model->hasCost = 1;
			model->cost = (uint8_t)cost;
		} else {
			Aeron_LogWarn("xwa.models", "%s:%d: slam.%s isn't a setting. It is ignored", path,
						  AeronConfigNode_Line(child), key);
		}
	}
}

/* The values of the model that object `objIdx` loads, or NULL. */
static const SlamModel* Slam_Model(unsigned int objIdx) {
	const unsigned int objectType = g_objectTable[(uint16_t)objIdx].objectType;

	XwaModelSettings_Ensure(objectType);
	return objectType < OBJ_Count ? &s_models[objectType] : NULL;
}

int XwaSlam_OffSound(void) { return XwaCraftSounds_Interface(XWA_SOUND_BANK_OVERDRIVE_OFF, SLAM_OFF_SOUND); }

void XwaSlam_Toggle(unsigned int playerIdx, unsigned int objIdx) {
	const SlamModel* model;
	CraftData* craft;
	uint16_t slotIdx;
	int cost;
	int anyRackCharged;

	if (objIdx == 0xffffu || g_objectTable[(uint16_t)objIdx].mobj == NULL) {
		return;
	}
	craft = g_objectTable[(uint16_t)objIdx].mobj->pCraft;
	if (craft == NULL) {
		return;
	}
	model = Slam_Model(objIdx);
	if (model == NULL || !model->equipped) {
		craft->slamActive = 0;
		if (XwaMissionSettings_SlamNotEquippedMessage()) {
			msg_emitInFlightMessage(MSG_NOT_EQUIPPED_SLAM, (int)playerIdx);
		}
		return;
	}
	if (craft->slamActive != 0) {
		craft->slamActive = 0;
		msg_emitInFlightMessage(MSG_OVERDRIVE_OFF, (int)playerIdx);
		fsfx_PlaySound(XwaSlam_OffSound(), 0xffffu, playerIdx);
		return;
	}

	cost = model->hasCost ? model->cost : SLAM_DEFAULT_COST;
	anyRackCharged = 0;
	for (slotIdx = 0; slotIdx < craft->laserSlotCount; ++slotIdx) {
		if (craft->warheadData[slotIdx].laserCharge > cost) {
			anyRackCharged = 1;
			break;
		}
	}
	if (!anyRackCharged) {
		msg_emitInFlightMessage(MSG_OVERDRIVE_UNABLE, (int)playerIdx);
		return;
	}

	craft->slamActive = 1;
	for (slotIdx = 0; slotIdx < craft->laserSlotCount; ++slotIdx) {
		if (craft->warheadData[slotIdx].laserCharge > cost) {
			craft->warheadData[slotIdx].laserCharge =
				(uint8_t)(craft->warheadData[slotIdx].laserCharge - cost);
		} else {
			craft->warheadData[slotIdx].laserCharge = 0;
		}
	}
	msg_emitInFlightMessage(MSG_OVERDRIVE_ON, (int)playerIdx);
	fsfx_PlaySound(XwaCraftSounds_Interface(XWA_SOUND_BANK_OVERDRIVE_ON, SLAM_ON_SOUND), 0xffffu, playerIdx);
}
