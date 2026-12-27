#include "xwa_runtime/net/flight_data.h"

#include "aeron/aeron.h"
#include "aeron/collision/hash.h"
#include "aeron/log.h"
#include "xwa/assets/model_mesh.h"
#include "xwa/assets/object_type.h"
#include "xwa/assets/opt_model.h"
#include "xwa/assets/ship_list.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/net/flight_net.h"
#include "xwa/net/net_packets.h"
#include "xwa/net/net_session.h"
#include "xwa/util/memory.h"
#include "xwa_runtime/frontend/modal_dialogs.h"
#include "xwa_runtime/models/names.h"
#include "xwa_runtime/models/opt_synth.h"
#include "xwa_runtime/net/mod_checksum.h"
#include "xwa_runtime/runtime/port.h"

#include <stdio.h>
#include <string.h>

enum {
	TEAMS = 10,
	/* The flight only reads the first three goals of a team. */
	TEAM_GOALS = 3,
	MESSAGES = 64,
	FACES_ON_STACK = 128,
	/* A face of an OPT file has the numbers of its 4 vertices, edges, texture
	 * coordinates and vertex normals. */
	OPT_FACE_INTS = 16,
	HEADER_WORDS = 3,
	MODELS_PER_PACKET = (sizeof(g_flightNetScratchPacket) / 4 - HEADER_WORDS) / 2,
	NO_DIFFERENCE = -1,
	MISSION_DIFFERENCE = -2,
};

static struct {
	uint32_t mission;
	/* The first object type whose model is different, or one of the values
	 * above. */
	int different;
} s_data = { 0, NO_DIFFERENCE };

static uint64_t FlightData_HashText(uint64_t hash, const char* text) {
	return Aeron_Xxh64(text, strlen(text), hash);
}

/* Only the vertices and the plane of a face matter to the flight. */
static uint64_t FlightData_HashFaces(uint64_t hash, const OptimizedPolyObject* model, const OptNode* node) {
	const XwaOptSynthMesh* mesh = OptSynth_FindMeshForNode(model, node);
	const uint32_t count = mesh != NULL ? mesh->faceCount : (uint32_t)node->param1;
	const int32_t* indices = mesh == NULL ? (const int32_t*)node->param2 + 1 : NULL;
	const Vec3f* normals = mesh == NULL ? (const Vec3f*)&indices[OPT_FACE_INTS * count] : NULL;
	AeronOptFace faces[FACES_ON_STACK];
	uint32_t used = 0;

	for (uint32_t i = 0; i < count; ++i) {
		if (mesh != NULL) {
			faces[used] = mesh->faces[mesh->authoredOrder[i]];
		} else {
			memcpy(faces[used].vertex_index, &indices[OPT_FACE_INTS * i], sizeof(faces[used].vertex_index));
			memcpy(faces[used].normal, &normals[i], sizeof(faces[used].normal));
		}
		if (++used == FACES_ON_STACK || i + 1 == count) {
			hash = Aeron_Xxh64(faces, used * sizeof(faces[0]), hash);
			used = 0;
		}
	}
	return hash;
}

/* What the flight reads from a node and the nodes below it. Textures, texture
 * coordinates, vertex normals and engine glows only change the picture. */
static uint64_t FlightData_HashNode(uint64_t hash, const OptimizedPolyObject* model, const OptNode* node) {
	size_t size = 0;

	if (node == NULL) {
		return hash;
	}
	switch (node->nodeType) {
		case OPT_FACEDATA:
		case OPT_FACEDATA_15:
		case OPT_FACEDATA_16:
		case OPT_FACEDATA_17:
			hash = FlightData_HashFaces(hash + 1, model, node);
			break;
		case OPT_MESHVERTS:
			size = (size_t)node->param1 * sizeof(Vec3f);
			break;
		case OPT_HARDPOINT:
			size = sizeof(OptHardpoint);
			break;
		case OPT_ROTSCALE:
			size = sizeof(OptRotationScale);
			break;
		case OPT_MESHDESC:
			size = sizeof(MeshDescriptor);
			break;
		default:
			break;
	}
	if (size != 0) {
		hash = Aeron_Xxh64(node->param2, size, hash + (uint64_t)node->nodeType);
	}
	for (int i = 0; i < node->childCount; ++i) {
		hash = FlightData_HashNode(hash, model, node->pChildren[i]);
	}
	return hash;
}

/* What a `.glb` model has in addition: its moving parts, and the names of its
 * parts and of their sets. */
static uint64_t FlightData_HashParts(uint64_t hash, const XwaOptSynthData* synth) {
	for (uint32_t i = 0; i < synth->meshCount; ++i) {
		hash = Aeron_Xxh64(&i, sizeof(i), hash);
		for (uint32_t tag = 0; tag < synth->meshes[i].tagCount; ++tag) {
			hash = FlightData_HashText(hash, synth->meshes[i].tags[tag].name);
		}
	}
	for (uint32_t i = 0; i < synth->articulationCount; ++i) {
		const XwaOptArticulation* part = &synth->articulations[i];
		const int32_t values[] = { part->group, part->behavior,   part->component,
								   part->speed, part->speed_back, part->angle };

		hash = Aeron_Xxh64(values, sizeof(values), FlightData_HashText(hash, part->groupName));
	}
	for (uint32_t i = 0; i < synth->articulationSettingCount; ++i) {
		const AeronFlightArticulationSetting* setting = &synth->articulationSettings[i];

		hash = Aeron_Xxh64(&setting->value, sizeof(setting->value), FlightData_HashText(hash, setting->name));
	}
	for (uint32_t i = 0; i < synth->componentSetCount; ++i) {
		const AeronFlightComponentSet* set = &synth->componentSets[i];

		hash = Aeron_Xxh64(set->members, sizeof(set->members), FlightData_HashText(hash, set->name));
	}
	return hash;
}

static uint32_t FlightData_HashModel(int objectType) {
	const uint16_t handle = g_loadedModels[objectType];
	OptimizedPolyObject* model = (OptimizedPolyObject*)Memory_LockHandle(handle);
	const XwaOptSynthData* synth;
	uint64_t hash = 0;

	OptModel_AdjustOptimizedPolyObjectPointers(model);
	for (int i = 0; i < model->rootNodeCount; ++i) {
		hash = FlightData_HashNode(hash + 1, model, model->rootNodes[i]);
	}
	synth = OptSynth_GetModelData(model);
	if (synth != NULL) {
		hash = FlightData_HashParts(hash, synth);
	}
	Memory_UnlockHandle(handle);
	return (uint32_t)(hash >> 32);
}

#define CLEAR_TEXT(field) memset(field, 0, sizeof(field))

/* The mission without its texts. The game translates them, and it writes the
 * texts of a skirmish in the player's language. */
static uint64_t FlightData_HashMission(void) {
	XwaMissionHeader header = g_missionHeader;
	uint64_t hash;

	CLEAR_TEXT(header.body.iffNames);
	for (int i = 0; i < (int)(sizeof(header.body.regions) / sizeof(header.body.regions[0])); ++i) {
		CLEAR_TEXT(header.body.regions[i].name);
	}
	for (int i = 0; i < (int)(sizeof(header.body.globalCargos) / sizeof(header.body.globalCargos[0])); ++i) {
		CLEAR_TEXT(header.body.globalCargos[i].name);
	}
	for (int i = 0; i < (int)(sizeof(header.body.globalGroups) / sizeof(header.body.globalGroups[0])); ++i) {
		CLEAR_TEXT(header.body.globalGroups[i].name);
		CLEAR_TEXT(header.body.globalGroups[i].specialCargo);
	}
	for (int i = 0; i < (int)(sizeof(header.body.globalUnits) / sizeof(header.body.globalUnits[0])); ++i) {
		CLEAR_TEXT(header.body.globalUnits[i].name);
		CLEAR_TEXT(header.body.globalUnits[i].specialCargo);
	}
	hash = Aeron_Xxh64(&header, sizeof(header), 0);
	for (int i = 0; i < (int16_t)g_missionHeader.numFlightGroups; ++i) {
		XwaFlightGroup group = g_missionFlightGroups[i].fg;

		CLEAR_TEXT(group.name);
		CLEAR_TEXT(group.cargo);
		CLEAR_TEXT(group.specialCargo);
		CLEAR_TEXT(group.craftRole);
		hash = Aeron_Xxh64(&group, sizeof(group), hash);
	}
	for (int i = 0; i < MESSAGES; ++i) {
		XwaMessage message = g_missionMessages[i];

		/* The mission doesn't use a message without a text. */
		if (message.message[0] != '\0') {
			CLEAR_TEXT(message.message);
			hash = Aeron_Xxh64(&message, sizeof(message), hash + (uint64_t)i);
		}
	}
	for (int team = 0; team < TEAMS; ++team) {
		XwaTeam values = g_missionTeams[team];

		CLEAR_TEXT(values.name);
		CLEAR_TEXT(values.endOfMissionMessages);
		hash = Aeron_Xxh64(&values, sizeof(values), hash);
		for (int i = 0; i < TEAM_GOALS; ++i) {
			XwaGlobalGoal goal = g_missionGlobalGoals[team][i];

			CLEAR_TEXT(goal.name);
			hash = Aeron_Xxh64(&goal, sizeof(goal), hash);
		}
	}
	return hash;
}

void XwaFlightData_ReadMission(const char* missionPath) {
	uint64_t hashes[2];

	s_data.different = NO_DIFFERENCE;
	if (g_flightPlayerCount <= 1) {
		return;
	}
	hashes[0] = FlightData_HashMission();
	hashes[1] = XwaModChecksum_MissionSettings(missionPath);
	s_data.mission = (uint32_t)(Aeron_Xxh64(hashes, sizeof(hashes), 0) >> 32);
	Aeron_LogInfo("xwa.network", "mission checksum %08x: values=%08x, settings of the mod=%08x",
				  s_data.mission, (unsigned)(hashes[0] >> 32), (unsigned)(hashes[1] >> 32));
}

static void FlightData_SendModels(uint32_t count) {
	g_flightNetScratchPacket[0] = NET_PACKET_DATA_CHECKSUMS;
	g_flightNetScratchPacket[1] = s_data.mission;
	g_flightNetScratchPacket[2] = count;
	NetSession_BroadcastPacketToPlayers(g_flightNetScratchPacket, (int)(HEADER_WORDS + 2 * count) * 4);
}

void XwaFlightData_Send(void) {
	const uint64_t start = Aeron_NowUs();
	uint32_t total = 0;
	uint32_t count = 0;

	for (int type = 0; type < XWA_LOADED_MODEL_COUNT; ++type) {
		if (g_loadedModels[type] == 0) {
			continue;
		}
		g_flightNetScratchPacket[HEADER_WORDS + 2 * count] = (uint32_t)type;
		g_flightNetScratchPacket[HEADER_WORDS + 2 * count + 1] = FlightData_HashModel(type);
		++total;
		if (++count == MODELS_PER_PACKET) {
			FlightData_SendModels(count);
			count = 0;
		}
	}
	/* The mission's checksum also has to arrive when there is no model. */
	if (count != 0 || total == 0) {
		FlightData_SendModels(count);
	}
	Aeron_LogInfo("xwa.network", "sent the checksums of the mission and %u models, calculated in %.1f ms",
				  total, (double)(Aeron_NowUs() - start) / 1000.0);
}

void XwaFlightData_HandlePacket(const uint32_t* packet, int size) {
	if (size < HEADER_WORDS * 4 || packet[2] > MODELS_PER_PACKET ||
		size < (int)(HEADER_WORDS + 2 * packet[2]) * 4) {
		return;
	}
	if (packet[1] != s_data.mission && s_data.different != MISSION_DIFFERENCE) {
		Aeron_LogWarn("xwa.network", "the mission is different: %08x here, %08x on the host", s_data.mission,
					  packet[1]);
		s_data.different = MISSION_DIFFERENCE;
	}
	for (uint32_t i = 0; i < packet[2]; ++i) {
		const uint32_t type = packet[HEADER_WORDS + 2 * i];
		const uint32_t expected = packet[HEADER_WORDS + 2 * i + 1];
		uint32_t checksum;

		/* With the same mission, both computers load the same models for the
		 * flight. A model that only one of them has is for its own view. */
		if (type >= XWA_LOADED_MODEL_COUNT || g_loadedModels[type] == 0) {
			continue;
		}
		checksum = FlightData_HashModel((int)type);
		if (checksum != expected) {
			Aeron_LogWarn("xwa.network",
						  "the model of %s (type %u) is different: %08x here, %08x on the host",
						  XwaNames_Name(&g_xwaObjectTypeNames, (int)type), type, checksum, expected);
			if (s_data.different == NO_DIFFERENCE) {
				s_data.different = (int)type;
			}
		}
	}
}

int XwaFlightData_IsDifferent(void) { return s_data.different != NO_DIFFERENCE; }

/* The name that the menus show for a craft, or the name of the object type. */
static const char* FlightData_ModelName(int objectType) {
	const char* name;

	for (int i = 0; g_shipList != NULL && i < g_shipCount; ++i) {
		const int craftType = g_shipList[i].craftType;

		if (craftType > 0 && craftType < XWA_CRAFT_TYPE_TO_OBJECT_TYPE_COUNT &&
			g_objectTypeTables.craftTypeToObjectType[craftType] == objectType) {
			return g_shipList[i].name;
		}
	}
	name = XwaNames_Name(&g_xwaObjectTypeNames, objectType);
	return name != NULL ? name : "?";
}

void XwaFlightData_ShowDifference(void) {
	const int different = s_data.different;

	s_data.different = NO_DIFFERENCE;
	if (different == MISSION_DIFFERENCE) {
		XwaModalDialog_ShowMessage("Your mission file is different from the host's.", NULL, NULL);
	} else if (different != NO_DIFFERENCE) {
		char line[300];

		snprintf(line, sizeof(line), "Your model of the %s", FlightData_ModelName(different));
		XwaModalDialog_ShowMessage(line, "is different from the host's.",
								   XwaPort_ModName()[0] != '\0' ? "Import the mod again." : NULL);
	}
}
