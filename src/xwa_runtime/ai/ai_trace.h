#ifndef XWA_RUNTIME_AI_AI_TRACE_H
#define XWA_RUNTIME_AI_AI_TRACE_H

#ifdef __cplusplus
extern "C" {
#endif

/* Logs a plan change that comes from the orders of the flight group in
 * g_paiTraceFgName, in the log category "xwa.ai.trace". pai.c calls it for each
 * change. It is off by default: set g_paiTrace to 1 in a debugger. A release
 * build logs nothing. */
void XwaAiTrace_PlanChange(int orderId, int oldPlanId, int newPlanId);

#ifdef __cplusplus
}
#endif

#endif
