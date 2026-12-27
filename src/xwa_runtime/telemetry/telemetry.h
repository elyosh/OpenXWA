#ifndef XWA_RUNTIME_TELEMETRY_H
#define XWA_RUNTIME_TELEMETRY_H

typedef struct XwaTelemetryOptions {
	int enabled;
	int continuous;
	int json;
	int port;
	char server[80];
} XwaTelemetryOptions;

/* Configuration is read at startup. The socket is opened on the first flight tick. */
void XwaTelemetry_Configure(const XwaTelemetryOptions* options);
void XwaTelemetry_Tick(void);
void XwaTelemetry_TickHangar(void);
void XwaTelemetry_Shutdown(void);

#endif
