#ifndef XWA_RUNTIME_MODELS_MODEL_ROLES_H
#define XWA_RUNTIME_MODELS_MODEL_ROLES_H

/* Component roles: recovered code that reaches a model's component by a fixed
 * number names it through XWA_MODEL_ROLE instead. A stock model keeps the
 * stock number; a GLB replacement supplies the component through a
 * `<model>.<part>` tag, so its layout is free. The synthesizer warns about a
 * replacement that lacks a role, which then resolves to the stock number.
 *
 * Recovered sources include this header in every build. Outside XWA_MODERN
 * the macro is the stock number, so the original code is unchanged. */

#include "xwa/assets/object_type.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum XwaModelRole {
	/* Platform1..5: components hidden when the flight group mounts a beam
	   weapon (any beam), and those also hidden for jamming and decoy beams.
	   Sets; a platform may tag any number of components, including none. */
	XWA_ROLE_PLATFORM_HIDDEN_BY_BEAM,
	XWA_ROLE_PLATFORM_HIDDEN_BY_JAMMING_DECOY,
	/* Hangar props animated by the hangar and family-base scenes. */
	XWA_ROLE_HANGARCRANE_ARM,
	XWA_ROLE_HANGARDROID_NOD,
	XWA_ROLE_HANGARDROID2_SWING,
	XWA_ROLE_HANGARDROID2_SPIN,
	XWA_ROLE_WORKDROID1_SPIN,
	XWA_ROLE_WORKDROID1_TURN,
	XWA_ROLE_WORKDROID1_NOD_1,
	XWA_ROLE_WORKDROID1_NOD_2,
	/* AccelRing2/3: the core the proving-grounds course has the player
	   destroy (target box, hit filter, speed boost, reset). */
	XWA_ROLE_ACCELRING_CORE,
	/* Compactor: its four doors, in order; door 2 decides when it is fully
	   open or closed, and door n keeps stock open limit n. */
	XWA_ROLE_COMPACTOR_DOOR_1,
	XWA_ROLE_COMPACTOR_DOOR_2,
	XWA_ROLE_COMPACTOR_DOOR_3,
	XWA_ROLE_COMPACTOR_DOOR_4,
	/* Centrifuge: the spinning part and the door of each of its three
	   mechanisms, numbered by mechanism. */
	XWA_ROLE_CENTRIFUGE_SPIN_1,
	XWA_ROLE_CENTRIFUGE_SPIN_2,
	XWA_ROLE_CENTRIFUGE_SPIN_3,
	XWA_ROLE_CENTRIFUGE_DOOR_1,
	XWA_ROLE_CENTRIFUGE_DOOR_2,
	XWA_ROLE_CENTRIFUGE_DOOR_3,
	/* SmeltingRoom: six turrets in firing order (turret n fires from weapon
	   hardpoint n), the two power components that silence turrets 1-3 and
	   4-6 when destroyed, and the only component the proving-grounds
	   turbolaser can hit. */
	XWA_ROLE_SMELTINGROOM_TURRET_1,
	XWA_ROLE_SMELTINGROOM_TURRET_2,
	XWA_ROLE_SMELTINGROOM_TURRET_3,
	XWA_ROLE_SMELTINGROOM_TURRET_4,
	XWA_ROLE_SMELTINGROOM_TURRET_5,
	XWA_ROLE_SMELTINGROOM_TURRET_6,
	XWA_ROLE_SMELTINGROOM_POWER_1,
	XWA_ROLE_SMELTINGROOM_POWER_2,
	XWA_ROLE_SMELTINGROOM_TARGET,
	/* DSReactorCore: the power regenerator, which must be destroyed before
	   the reactor can be damaged, and the reactor, whose destruction starts
	   the Death Star destruction sequence. */
	XWA_ROLE_DSREACTORCORE_REGENERATOR,
	XWA_ROLE_DSREACTORCORE_REACTOR,
	XWA_MODEL_ROLE_COUNT
} XwaModelRole;

#ifdef XWA_MODERN
/* Returns `stockComponent` for a stock model. For a replacement, returns the
   first component that carries the role's tag, or `stockComponent` when none
   does. */
int XwaModelRole_Resolve(unsigned short objectType, XwaModelRole role, int stockComponent);
/* Nonzero when `objectType`'s loaded model is a GLB replacement. */
int XwaModelRole_IsReplacement(unsigned short objectType);
/* For a replacement, writes the components carrying a set role to
   `components` (at most `capacity`) and returns how many there are. */
int XwaModelRole_Collect(unsigned short objectType, XwaModelRole role, int* components, int capacity);
/* For a replacement, writes the components carrying tag `tagName` to
   `components` (at most `capacity`) and returns how many there are. */
int XwaModelRole_CollectTag(unsigned short objectType, const char* tagName, int* components, int capacity);
/* Returns the part tag of `role`, such as "compactor.door.1", or NULL when
   `role` isn't a role. */
const char* XwaModelRole_Tag(XwaModelRole role);
/* Returns the keys of the models that use `role`, as a NULL-terminated
   list. The list is empty when `role` isn't a role. */
const char* const* XwaModelRole_Models(XwaModelRole role);
/* Returns whether a model can tag any number of parts with `role`. When it
   returns 0, a model tags exactly one part. */
int XwaModelRole_IsSet(XwaModelRole role);
#define XWA_MODEL_ROLE(objectType, role, stockComponent)                                                     \
	XwaModelRole_Resolve((unsigned short)(objectType), (role), (stockComponent))

struct AeronFlightModel;
/* Warns when replacement `key` doesn't tag exactly one component with each of
   its single roles. It never rejects the model: a missing role resolves to the
   stock component number. Always returns 1; `reason` is unused. */
int XwaModelRole_Validate(const char* key, const struct AeronFlightModel* model, char* reason,
						  unsigned int reasonSize);
/* The number of weapon slots a model def keeps: 120 for GLB replacements,
   and the original 16 for stock OPTs. 17 stock OPTs have more than 16 weapon
   hardpoints and rely on that cut. */
#define XWA_MODEL_WEAPON_SLOT_LIMIT(objectType)                                                              \
	(XwaModelRole_IsReplacement((unsigned short)(objectType)) ? XWA_CRAFT_WEAPON_SLOT_COUNT                  \
															  : XWA_STOCK_WEAPON_SLOT_COUNT)
/* Whether a model def keeps the whole position of each weapon hardpoint:
   yes for GLB replacements. Stock OPTs keep the original 16 bits, which hold
   at most 800 m from the model's origin. */
#define XWA_MODEL_WIDE_HARDPOINTS(objectType) XwaModelRole_IsReplacement((unsigned short)(objectType))
#else
#define XWA_MODEL_ROLE(objectType, role, stockComponent) (stockComponent)
#define XWA_MODEL_WEAPON_SLOT_LIMIT(objectType) 16
#define XWA_MODEL_WIDE_HARDPOINTS(objectType) 0
#endif

/* The component of a SmeltingRoom turret, from its stock component (3 to 8). */
#define SMELTINGROOM_TURRET(stockMesh)                                                                       \
	XWA_MODEL_ROLE(OBJ_SmeltingRoom, (XwaModelRole)(XWA_ROLE_SMELTINGROOM_TURRET_1 + (stockMesh) - 3),       \
				   (stockMesh))

/* The components of the animated hangar props. */
#define HANGARCRANE_ARM                                                                                      \
	XWA_MODEL_ROLE(g_objectTable[g_hangarCraneObjIdx].objectType, XWA_ROLE_HANGARCRANE_ARM, 0)
#define HANGARDROID_NOD(objectIdx)                                                                           \
	XWA_MODEL_ROLE(g_objectTable[objectIdx].objectType, XWA_ROLE_HANGARDROID_NOD, 3)
#define HANGARDROID2_SWING(objectIdx)                                                                        \
	XWA_MODEL_ROLE(g_objectTable[objectIdx].objectType, XWA_ROLE_HANGARDROID2_SWING, 1)
#define HANGARDROID2_SPIN(objectIdx)                                                                         \
	XWA_MODEL_ROLE(g_objectTable[objectIdx].objectType, XWA_ROLE_HANGARDROID2_SPIN, 2)
#define WORKDROID1_SPIN(objectIdx)                                                                           \
	XWA_MODEL_ROLE(g_objectTable[objectIdx].objectType, XWA_ROLE_WORKDROID1_SPIN, 0)
#define WORKDROID1_TURN(objectIdx)                                                                           \
	XWA_MODEL_ROLE(g_objectTable[objectIdx].objectType, XWA_ROLE_WORKDROID1_TURN, 3)
#define WORKDROID1_NOD_1(objectIdx)                                                                          \
	XWA_MODEL_ROLE(g_objectTable[objectIdx].objectType, XWA_ROLE_WORKDROID1_NOD_1, 4)
#define WORKDROID1_NOD_2(objectIdx)                                                                          \
	XWA_MODEL_ROLE(g_objectTable[objectIdx].objectType, XWA_ROLE_WORKDROID1_NOD_2, 6)

#ifdef __cplusplus
}
#endif

#endif
