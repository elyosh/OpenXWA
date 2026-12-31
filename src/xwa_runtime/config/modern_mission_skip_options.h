#ifndef XWA_RUNTIME_MODERN_MISSION_SKIP_OPTIONS_H
#define XWA_RUNTIME_MODERN_MISSION_SKIP_OPTIONS_H

#include "xwa_runtime/config/option_section.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The unlimited mission skips option. After a failed Tour of Duty mission,
 * the "Skip This Mission" button of the debriefing skips the mission. The
 * original game gives each pilot 3 skips. With this option on, a pilot can
 * skip any number of missions, and the skips that the pilot has left don't
 * go down.
 * The option is read from the `unlimited_mission_skips` section of the
 * shipped remaster/config.yaml and the player's config.yaml. The shipped file
 * turns it on. The General page of the datapad's options turns it on or
 * off. */
typedef struct XwaModernMissionSkipOptions {
	int enabled;
} XwaModernMissionSkipOptions;

XwaOptionSection* XwaModernMissionSkipOptions_Section(void);
/* Returns 1 when the option is on. */
int XwaModernMissionSkipOptions_Unlimited(void);

#ifdef __cplusplus
}
#endif

#endif
