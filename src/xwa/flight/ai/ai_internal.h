#ifndef XWA_FLIGHT_AI_AI_INTERNAL_H
#define XWA_FLIGHT_AI_AI_INTERNAL_H

#include "xwa/flight/ai/pai.h"
#include "xwa/flight/ai/pai_plan.h"
#include "xwa/flight/ai/paifight.h"
#include "xwa/flight/ai/paiman.h"
#include "xwa/flight/ai/paiorder.h"

#include "xwa/assets/flight_model.h"
#include "xwa/assets/model_bounds.h"
#include "xwa/assets/model_def.h"
#include "xwa/assets/model_mesh.h"
#include "xwa/assets/object_type_info.h"
#include "xwa/audio/fsfx.h"
#include "xwa/audio/music.h"
#include "xwa/flight/flight.h"
#include "xwa/flight/flight_light.h"
#include "xwa/flight/hud/hud.h"
#include "xwa/flight/mission/mission.h"
#include "xwa/flight/object/collision.h"
#include "xwa/flight/object/laser.h"
#include "xwa/flight/object/object.h"
#include "xwa/flight/player/player.h"
#include "xwa/input/dinput.h"
#include "xwa/math/trig2.h"
#include "xwa/render/renderer.h"
#include "xwa/util/random.h"
#ifdef XWA_MODERN
#include "xwa_runtime/net/coop_missions.h"
#endif

#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

extern PaiManeuverFunc g_aiCourseOrderManeuverTable[41];
extern PaiManeuverFunc g_orderTable[66];

extern const unsigned int g_aiStillAttackLastAttackerRangeBySkill[4];
extern const unsigned int g_aiAttackerSearchRangeBySkill[4];
extern const unsigned int g_aiWarheadThreatRangeBySkill[4];
extern const uint8_t g_aiUnderAttackFrontManeuverChoices[4];
extern const uint8_t g_aiUnderAttackSideRearManeuverChoices[8];

/* These check whether the target of an AI order matches an object or a flight
 * group. In the port, an order on player 1's group also matches the wingmen
 * that a multiplayer mission adds. */
#ifdef XWA_MODERN
#define PAI_OBJECT_MATCHES_ORDER(objectIdx, targetType, target)                                              \
	XwaCoop_ObjectMatchesOrder(objectIdx, targetType, target)
#define PAI_OBJECT_MATCHES_CURRENT_ORDER(objectIdx, targetType, target)                                      \
	XwaCoop_ObjectMatchesCurrentOrder(objectIdx, targetType, target)
#define PAI_GROUP_MATCHES_ORDER(fgIdx, targetType, target)                                                   \
	XwaCoop_GroupMatchesOrder(fgIdx, targetType, target)
#else
#define PAI_OBJECT_MATCHES_ORDER(objectIdx, targetType, target)                                              \
	Mission_ObjectMatchesTriggerVariable(objectIdx, targetType, target)
#define PAI_OBJECT_MATCHES_CURRENT_ORDER(objectIdx, targetType, target)                                      \
	Mission_ObjectMatchesTriggerVariable(objectIdx, targetType, target)
#define PAI_GROUP_MATCHES_ORDER(fgIdx, targetType, target)                                                   \
	Mission_FlightGroupMatchesTriggerVariable(fgIdx, targetType, target)
#endif

uint8_t* pai_getplandataptrbyname(const char* planName);
void pai_SetFlightGroupFormation(int flightGroupIdx, int formationType, int separation);

#ifdef __cplusplus
}
#endif

#endif
