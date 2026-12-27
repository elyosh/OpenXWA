#include "options/telemetry_page.h"

#include "aeron/aeron.h"
#include "host_config.h"
#include "options/options_window.h"

#include <stdio.h>
#include <string.h>

void XwaTelemetryPage_Open(XwaTelemetryPage* page, XwaTelemetryOptions* applied) {
	page->applied = applied;
	page->draft = *applied;
	snprintf(page->port, sizeof page->port, "%d", applied->port);
}

void XwaTelemetryPage_Draw(XwaTelemetryPage* page, AeronUiContext* ui) {
	static const char* const formats[] = { "JSON", "Simplified" };
	if (!AeronUi_BeginScroll(ui, "Telemetry settings", XwaOptionsWindow_ScrollHeight()))
		return;
	AeronUi_Header(ui, "XWAU Telemetry");
	AeronUi_Toggle(ui, "Enable Telemetry", &page->draft.enabled);
	AeronUi_Toggle(ui, "Continuous Telemetry", &page->draft.continuous);
	AeronUi_InputText(ui, "Server IPv4", page->draft.server, sizeof page->draft.server, AERON_UI_INPUT_TEXT_NONE);
	AeronUi_InputText(ui, "UDP Port", page->port, sizeof page->port, AERON_UI_INPUT_TEXT_NONE);
	int format = page->draft.json ? 0 : 1;
	if (AeronUi_Selector(ui, "Format", &format, formats, 2))
		page->draft.json = format == 0;
	AeronUi_Help(ui, "Sends flight telemetry over UDP to the selected IPv4 address and port. "
					 "SimHub can listen on the default port 20777.");
	AeronUi_EndScroll(ui);
}

int XwaTelemetryPage_Flush(XwaTelemetryPage* page, char* error, size_t capacity) {
	XwaTelemetryOptions next = page->draft;
	int port = 0;
	if (!page->port[0]) goto invalid_port;
	for (const char* p = page->port; *p; ++p) {
		if (*p < '0' || *p > '9') goto invalid_port;
		port = port * 10 + (*p - '0');
		if (port > 65535) goto invalid_port;
	}
	next.port = port;
	if (!XwaHostConfig_ValidateTelemetryOptions(&next, error, capacity))
		return 0;
	if (next.enabled == page->applied->enabled && next.continuous == page->applied->continuous &&
		next.json == page->applied->json && next.port == page->applied->port &&
		strcmp(next.server, page->applied->server) == 0)
		return 1;
	if (!XwaHostConfig_SaveTelemetryOptions(Aeron_GetVfs(), &next, error, capacity))
		return 0;
	*page->applied = next;
	XwaTelemetry_Configure(page->applied);
	return 1;

invalid_port:
	if (error && capacity) snprintf(error, capacity, "UDP Port must be between 1 and 65535.");
	return 0;
}
