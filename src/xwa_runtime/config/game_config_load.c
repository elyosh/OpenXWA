#include "xwa_runtime/config/game_config_load.h"

#include "xwa/config/game_config.h"
#include "xwa/input/forcefeedback.h"

#include "xwa_runtime/config/modern_audio_options.h"
#include "xwa_runtime/config/modern_input_options.h"
#include "xwa_runtime/config/pilot_folder.h"
#include "xwa_runtime/input/rumble_provider.h"

#include <string.h>

/* The `lastpilot` value of config.cfg while a mod with its own pilots runs.
 * All mods share config.cfg, so Config_Write writes this value back and not
 * the name of the mod's pilot. */
static char s_sharedLastPilotName[sizeof(g_gameConfig.lastPilotName)];

void XwaGameConfig_Load(void) {
	static XwaModernInputOptions options;

	Config_Load();

	g_gameConfig.use3dHardware[0] = 1;
	g_gameConfig.use3dHardware[1] = 1;
	/* 3D sound places each sound at its source and moves it with the source
	   while it plays. The audio options of OpenXWA Options build on it. */
	g_gameConfig.sound3dEnabled = (uint8_t)XwaModernAudioOptions_Sound3D();
	/* Modern computers can play the most sounds at once, in high quality. */
	g_gameConfig.numberOfSfx = 32;
	g_gameConfig.sfxQuality = 1;

	XwaModernInputOptions_Get(&options);
	XwaGameConfig_ApplyInputOptions(&options);

	/* A mod with its own pilots loads its last pilot from its campaign folder
	   instead of config.cfg (pilot_folder.h). */
	if (XwaPilotFolder_IsOwn()) {
		memcpy(s_sharedLastPilotName, g_gameConfig.lastPilotName, sizeof(s_sharedLastPilotName));
		XwaPilotFolder_ReadLastPilot(g_gameConfig.lastPilotName, sizeof(g_gameConfig.lastPilotName));
	}
}

void XwaGameConfig_ApplyInputOptions(const XwaModernInputOptions* options) {
	static int previousRumbleEnabled;
	static int previousRumbleStrength;
	static int configured;
	int reconfigureRumble;

	if (!options) {
		return;
	}
	/* The controllers are read by XwaFlightControls, so the joystick table,
	   rudder and flip settings are not used in flight. Only the force-feedback
	   settings come from here. */
	reconfigureRumble = configured && previousRumbleEnabled != options->rumble_enabled;
	g_gameConfig.ffEnabled = (uint8_t)options->rumble_enabled;
	g_gameConfig.ffStrength = (uint8_t)options->rumble_strength;
	g_gameConfig.ffCenter = 0;
	if (configured && previousRumbleStrength != options->rumble_strength && !reconfigureRumble) {
		ForceFeedback_SetStrength(1250u * (unsigned int)options->rumble_strength);
	}
	previousRumbleEnabled = options->rumble_enabled;
	previousRumbleStrength = options->rumble_strength;
	configured = 1;
	if (reconfigureRumble) {
		XwaRumble_ReconfigureForceFeedback();
	}
}

const char* XwaGameConfig_SaveLastPilot(const char* name) {
	XwaPilotFolder_WriteLastPilot(name);
	return XwaPilotFolder_IsOwn() ? s_sharedLastPilotName : name;
}
