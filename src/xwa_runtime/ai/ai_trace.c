#include "xwa_runtime/ai/ai_trace.h"

#ifndef NDEBUG
#include "aeron/log.h"
#include "xwa/flight/ai/ai_internal.h"

#include <string.h>

static int g_paiTrace = 0;
static const char* g_paiTraceFgName = "Selu";
#endif

void XwaAiTrace_PlanChange(int orderId, int oldPlanId, int newPlanId) {
#ifndef NDEBUG
	int flightGroupIdx = g_paiContext.curOrderCoord.flightGroupIdx;

	if (!g_paiTrace || strcmp(g_missionFlightGroups[flightGroupIdx].fg.name, g_paiTraceFgName) != 0) {
		return;
	}
	Aeron_LogTrace("xwa.ai.trace", "TRANSITION fg=%d(%s) obj=%u order=%d '%s' -> '%s'", flightGroupIdx,
				   g_missionFlightGroups[flightGroupIdx].fg.name, (unsigned)g_paiContext.aiObjIdx, orderId,
				   g_planTable[oldPlanId].name, g_planTable[newPlanId].name);
#else
	(void)orderId;
	(void)oldPlanId;
	(void)newPlanId;
#endif
}
