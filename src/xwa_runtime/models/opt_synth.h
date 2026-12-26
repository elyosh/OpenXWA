#ifndef XWA_RUNTIME_MODELS_OPT_SYNTH_H
#define XWA_RUNTIME_MODELS_OPT_SYNTH_H

/* Modern port: builds an OPT payload image for a GLB replacement model
 * (flight/models/<key>.glb in the mod folder). The image is what
 * OptModel_LoadHandle would have read from an OPT file, except that the LOD 0
 * FaceData of each mesh is a stub with no faces. The faces, their BVH and the
 * component tags stay in XwaOptSynthData, keyed by the payload offset of the
 * stub. */

#include "aeron/asset/flight_model.h"
#include "aeron/asset/opt_payload.h"
#include "aeron/asset/opt_sim_model.h"
#include "aeron/collision/face_bvh.h"
#include "xwa/assets/object_type.h"
#include "xwa/assets/opt_model.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct NativeOptimizedPolyObject;

/* The modern CraftData carries XWA_CRAFT_MESH_SLOT_COUNT components and keeps
   the animated-texture frame and wreck flame state in its own field (the
   original's componentState[49]), so a model may use every component. */
enum { XWA_OPT_SYNTH_MAX_COMPONENTS = XWA_CRAFT_MESH_SLOT_COUNT };

typedef struct XwaOptSynthMesh {
	uint32_t stubFaceDataOffset; /* payload offset of the stub FaceData node */
	uint32_t faceCount;
	const AeronOptFace* faces; /* OPT frame and units, in the BVH's leaf order */
	const AeronFaceBvh* bvh;   /* OPT units; NULL without faces */
	/* Authored face a is faces[authoredOrder[a]]; NULL without faces. */
	const uint32_t* authoredOrder;
	uint32_t tagCount;
	const AeronFlightTag* tags;
} XwaOptSynthMesh;

/* The articulation groups that move in the simulation. The simulation looks
   for them on every step, so they are numbers. The other groups
   (`cargo_clamps.*`, `variant.*` and unknown names) are only compared by
   name. */
typedef enum XwaArticulationGroup {
	XWA_ARTICULATION_GROUP_OTHER,
	XWA_ARTICULATION_GROUP_SFOILS,
	XWA_ARTICULATION_GROUP_LANDING_GEAR,
	XWA_ARTICULATION_GROUP_HANGAR_DOORS,
	XWA_ARTICULATION_GROUP_HATCHES,
	XWA_ARTICULATION_GROUP_WARHEADS_BAY,
	XWA_ARTICULATION_GROUP_CREW,
	XWA_ARTICULATION_GROUP_HANGAR_DROID
} XwaArticulationGroup;

typedef enum XwaArticulationBehavior {
	XWA_ARTICULATION_BEHAVIOR_OTHER, /* an unknown name */
	XWA_ARTICULATION_BEHAVIOR_NONE,  /* no name */
	XWA_ARTICULATION_BEHAVIOR_SWING,
	XWA_ARTICULATION_BEHAVIOR_RANDOM,
	XWA_ARTICULATION_BEHAVIOR_RANDOM_PAUSE,
	XWA_ARTICULATION_BEHAVIOR_NOD,
	XWA_ARTICULATION_BEHAVIOR_SPIN
} XwaArticulationBehavior;

/* An AeronFlightArticulation with its group and behavior as numbers. */
typedef struct XwaOptArticulation {
	uint8_t group;    /* XwaArticulationGroup */
	uint8_t behavior; /* XwaArticulationBehavior */
	uint8_t component;
	uint8_t speed;
	uint8_t speed_back;
	int16_t angle;
	char groupName[AERON_FLIGHT_TAG_MAX];
} XwaOptArticulation;

typedef struct XwaOptSynthData {
	char key[64];
	uint32_t meshCount;
	XwaOptSynthMesh* meshes;     /* in component order, ascending stub offsets */
	AeronOptSimModel simulation; /* owns faces and BVHs */
	AeronFlightTag* tagStorage;  /* owns every mesh's tags */
	/* Articulations and their settings; an
	   articulation's component may be past meshCount (cockpit, exterior). */
	uint32_t articulationCount;
	XwaOptArticulation* articulations;
	uint32_t articulationSettingCount;
	AeronFlightArticulationSetting* articulationSettings;
	/* Named component sets (object profiles); members may be past meshCount. */
	uint32_t componentSetCount;
	AeronFlightComponentSet* componentSets;
	/* The sets `collision.off` (components that nothing collides with) and
	   `targetable` (the only components the player can target), or NULL. They
	   point into componentSets. */
	const AeronFlightComponentSet* noCollision;
	const AeronFlightComponentSet* targetable;
	/* The vertical field of view of the camera on the Cockpit (type 31)
	   hardpoint, in radians, or 0. */
	float cockpitVerticalFov;
	/* The GLB is parsed once: after the simulation data is built, the parsed
	   model keeps what the HD renderer needs until it has built its mesh. */
	int hasRenderModel;
	AeronFlightModel renderModel;
	struct XwaOptSynthData* nextLive; /* loaded replacements, for XwaRenderModel_Find */
} XwaOptSynthData;

void OptSynth_Free(XwaOptSynthData* synth);

/* The number of the articulation group `name`. */
XwaArticulationGroup OptSynth_ArticulationGroup(const char* name);

/* OptModel_LoadFileToHandle for a GLB replacement: builds the payload for
   `fileName`'s key and loads it into a temporary native handle, setting the
   load-buffer globals as the file path does. `*outVersion` is 5. */
uint16_t OptSynth_LoadToHandle(const char* fileName, int* outVersion);
/* Texture processing deletes byte ranges ahead of the stubs, so the offsets
   the synthesizer recorded are stale once OptModel_LoadHandle has processed
   the model. Records each mesh's final stub payload offset (nothing moves
   bytes afterwards). Returns 0 if the processed layout no longer has one
   FaceData stub per mesh in ascending order. */
int OptSynth_RekeyStubs(struct NativeOptimizedPolyObject* native);

/* Per-model queries; all are safe on stock models. */
int OptSynth_IsSynthesized(const OptimizedPolyObject* model);
const XwaOptSynthData* OptSynth_GetModelData(const OptimizedPolyObject* model);
/* Side data for the stub FaceData node `faceDataNode`, or NULL. */
const XwaOptSynthMesh* OptSynth_FindMeshForNode(const OptimizedPolyObject* model,
												const OptNode* faceDataNode);
/* First component (mesh ordinal - 1) carrying `tag`, or -1. */
int OptSynth_FindModelComponentByTag(const OptimizedPolyObject* model, const char* tag);
/* The model's component set `name`, or NULL. */
const AeronFlightComponentSet* OptSynth_FindComponentSet(const OptimizedPolyObject* model, const char* name);
/* Returns 0 when the model's `collision.off` set lists component `mesh`
   (0-based), so that nothing collides with it, else 1. */
int OptSynth_MeshCollides(const OptimizedPolyObject* model, int mesh);
/* Returns 0 when the model that `objectType` loaded has a `targetable` set
   that doesn't list component `mesh` (0-based), so that the player can't
   target it, else 1. */
int OptSynth_TypeMeshTargetable(unsigned int objectType, int mesh);
/* Returns 0 when component `mesh` of object `objIdx` can't be the aim point of
   a new target: it isn't drawn (destroyed, or hidden by an object profile), or
   the model's `targetable` set doesn't list it. Else 1. */
int OptSynth_ObjectMeshTargetable(unsigned int objIdx, unsigned int mesh);
/* The vertical field of view, in radians, of the camera on the Cockpit
   hardpoint of the model that `objectType` loaded, or 0 when it has none. */
float OptSynth_TypeCockpitVerticalFov(unsigned int objectType);
/* The model's articulation setting `name`, or `fallback` when it has none. */
int32_t OptSynth_GetArticulationSetting(const OptimizedPolyObject* model, const char* name, int32_t fallback);

#ifdef __cplusplus
}
#endif

#endif
