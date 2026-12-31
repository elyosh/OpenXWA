#include "xwa_runtime/config/modern_mission_skip_options.h"

static const XwaOptionKey g_missionSkipOptionKeys[] = {
	XWA_OPTION_SWITCH(XwaModernMissionSkipOptions, enabled),
};

static XwaModernMissionSkipOptions g_shipped, g_mod, g_player;

static XwaOptionSection g_section = {
	.name = "unlimited_mission_skips",
	.mod_file = NULL,
	.log_channel = "xwa.config",
	.keys = g_missionSkipOptionKeys,
	.key_count = sizeof g_missionSkipOptionKeys / sizeof g_missionSkipOptionKeys[0],
	.size = sizeof(XwaModernMissionSkipOptions),
	.shipped = &g_shipped,
	.mod = &g_mod,
	.player = &g_player,
};

XwaOptionSection* XwaModernMissionSkipOptions_Section(void) { return &g_section; }

int XwaModernMissionSkipOptions_Unlimited(void) {
	XwaModernMissionSkipOptions options;

	XwaOptionSection_Get(&g_section, &options);
	return options.enabled;
}
