#ifndef XWA_RUNTIME_MODELS_OBJECT_PROFILES_H
#define XWA_RUNTIME_MODELS_OBJECT_PROFILES_H

/* Object profiles: model variants that hide some of a model's components.
 *
 * A GLB replacement lists the components profile <name> hides in its
 * `hidden_by_profile.<name>` component set, which may name exterior or
 * cockpit components past its own. A mission selects a profile per flight
 * group in its mission file (flight/missions/<mission path>.yaml in the mod
 * folder); Apply hides the selected
 * profile's components by marking them destroyed at spawn. Objects without
 * craft data, such as projectiles, have no component states to change:
 * HideWithoutCraft gives the components to hide each time they are drawn.
 * The selections are read at mission load, never when an object spawns. */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct CraftData;
struct XwaFlightGroup;

/* Reads the selections of mission `missionPath` (for example
   "missions\1b1m5fg.tie") from flight/missions/missions/1b1m5fg.yaml in the mod folder,
   replacing the previous mission's. `flightGroups` is the loaded mission's
   first flight group, `stride` the distance between two of them and `count`
   their number: an entry whose flight group does not exist, or whose `name`
   or `craft` check does not match it, is ignored with a warning. A mission
   without a file selects nothing. */
void XwaObjectProfiles_LoadMission(const char* missionPath, const struct XwaFlightGroup* flightGroups,
								   size_t stride, int count);

/* Hides the components of the profile selected for this object: those
   carrying the profile's tag get componentHp 0 and componentState 4. The
   profile is flight group `flightGroupIdx`'s selection, else Skirmish in a
   quick start or skirmish when the model has it, else Default_<markings>; a
   profile that hides nothing falls back to Default. Flight group 0xFFFF
   selects nothing. No-op for stock models and a NULL craft. Reads no file.
   The model is the one in slot `objectType` of g_loadedModels. The model
   preview loads its model in slot 0, so it passes 0. */
void XwaObjectProfiles_Apply(uint16_t objectType, int flightGroupIdx, uint8_t markings,
							 struct CraftData* craft);

/* Finds the components that XwaObjectProfiles_Apply hides for the same
   arguments, without changing a craft. Bit c % 32 of hidden[c / 32] is
   component c. A stock model, or a model that isn't loaded, hides none. */
void XwaObjectProfiles_Hidden(uint16_t objectType, int flightGroupIdx, uint8_t markings, uint32_t hidden[8]);

/* Hides the components of an object without craft data, such as a
   projectile. For each component c below `count` that the object's profile
   hides, sets `states[c]` to 4. Returns 1 if it hides at least one
   component. The profile is the mission's object_profiles.weapons profile
   for objects of type `objectType` fired by craft of type `sourceType`,
   otherwise Skirmish in a quick start or skirmish if the model has it,
   otherwise Default. Returns 0 for stock models and for models that aren't
   loaded. Reads no file. */
int XwaObjectProfiles_HideWithoutCraft(uint16_t objectType, uint16_t sourceType, uint8_t* states, int count);

/* Shows every component, then hides those of profile `profile`. Used for
   hangar objects. A profile the model does not define hides nothing. No-op
   for stock models. */
void XwaObjectProfiles_ApplyNamed(uint16_t objectType, const char* profile, struct CraftData* craft);

#ifdef __cplusplus
}
#endif

#endif
