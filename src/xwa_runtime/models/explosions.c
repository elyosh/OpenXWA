#include "xwa_runtime/models/explosions.h"

#include "aeron/config_file.h"
#include "aeron/log.h"
#include "xwa_runtime/models/flight_config.h"
#include "xwa_runtime/models/units.h"

#include <stdint.h>
#include <string.h>

/* Modern port module; no original counterpart. */

/* The explosion's slowdown counts its ticks in 16 bits. */
#define EXPLOSIONS_MAX_TICKS 65535

/* The values of flight.yaml. */
static uint8_t s_hasStop;
static uint16_t s_stopTicks;

static void Explosions_ReadDestroyedObjects(const AeronConfigNode* group) {
	size_t index;

	if (AeronConfigNode_Type(group) != AERON_CONFIG_MAP) {
		Aeron_LogWarn("xwa.models", "%s:%d: explosions.destroyed_objects isn't a map. It is ignored",
					  XWA_FLIGHT_CONFIG_PATH, AeronConfigNode_Line(group));
		return;
	}
	for (index = 0; index < AeronConfigNode_MapCount(group); ++index) {
		const char* key = AeronConfigNode_MapKeyAt(group, index);
		const AeronConfigNode* child = AeronConfigNode_MapValueAt(group, index);
		int32_t ticks;

		if (strcmp(key, "stop_ms") != 0) {
			Aeron_LogWarn("xwa.models", "%s:%d: explosions.destroyed_objects.%s isn't a setting. It is ignored",
						  XWA_FLIGHT_CONFIG_PATH, AeronConfigNode_Line(child), key);
		} else if (!XwaUnits_Read(child, XWA_UNIT_MILLISECONDS, 0, EXPLOSIONS_MAX_TICKS, &ticks)) {
			Aeron_LogWarn("xwa.models",
						  "%s:%d: explosions.destroyed_objects.stop_ms must be a number of milliseconds from 0 "
						  "to %.0f. It is ignored",
						  XWA_FLIGHT_CONFIG_PATH, AeronConfigNode_Line(child),
						  XwaUnits_FromGame(XWA_UNIT_MILLISECONDS, (double)EXPLOSIONS_MAX_TICKS));
		} else {
			s_hasStop = 1;
			s_stopTicks = (uint16_t)ticks;
		}
	}
}

void XwaExplosions_Init(void) {
	const AeronConfigNode* section = AeronConfigNode_MapGet(XwaFlightConfig_Root(), "explosions");
	size_t index;

	s_hasStop = 0;
	s_stopTicks = 0;
	if (section != NULL && AeronConfigNode_Type(section) != AERON_CONFIG_MAP) {
		Aeron_LogWarn("xwa.models", "%s:%d: explosions isn't a map. It is ignored", XWA_FLIGHT_CONFIG_PATH,
					  AeronConfigNode_Line(section));
		section = NULL;
	}
	for (index = 0; index < AeronConfigNode_MapCount(section); ++index) {
		const char* key = AeronConfigNode_MapKeyAt(section, index);
		const AeronConfigNode* child = AeronConfigNode_MapValueAt(section, index);

		if (strcmp(key, "destroyed_objects") == 0) {
			Explosions_ReadDestroyedObjects(child);
		} else {
			Aeron_LogWarn("xwa.models", "%s:%d: explosions.%s isn't a setting. It is ignored",
						  XWA_FLIGHT_CONFIG_PATH, AeronConfigNode_Line(child), key);
		}
	}
}

int XwaExplosions_DestroyedObjectStopTicks(uint16_t* ticks) {
	if (s_hasStop) {
		*ticks = s_stopTicks;
	}
	return s_hasStop;
}
