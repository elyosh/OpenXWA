#ifndef XWA_APP_OPTIONS_TELEMETRY_PAGE_H
#define XWA_APP_OPTIONS_TELEMETRY_PAGE_H

#include "aeron/scene/ui.h"
#include "xwa_runtime/telemetry/telemetry.h"

typedef struct XwaTelemetryPage {
	XwaTelemetryOptions* applied;
	XwaTelemetryOptions draft;
	char port[16];
} XwaTelemetryPage;

void XwaTelemetryPage_Open(XwaTelemetryPage* page, XwaTelemetryOptions* applied);
void XwaTelemetryPage_Draw(XwaTelemetryPage* page, AeronUiContext* ui);
int XwaTelemetryPage_Flush(XwaTelemetryPage* page, char* error, size_t capacity);

#endif
