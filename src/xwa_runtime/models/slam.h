#ifndef XWA_RUNTIME_MODELS_SLAM_H
#define XWA_RUNTIME_MODELS_SLAM_H

/* The SLAM overdrive of a player's craft. The original game has the effects
 * of SLAM: more acceleration, twice the speed and a laser drain. But it has
 * no key that turns SLAM on. This module adds the key.
 *
 * Which craft have SLAM comes from the `slam` group of the craft's model
 * settings file:
 *   - equipped: the craft has SLAM;
 *   - enable_cost: the charge that each laser rack loses when SLAM turns on.
 *
 * The values belong to the model that the object type loads in the mission.
 * Everything here changes the simulation. */

#ifdef __cplusplus
extern "C" {
#endif

struct AeronConfigNode;

/* Drops the previous mission's values. Called by the model settings reader. */
void XwaSlam_ClearModelSettings(void);
/* Reads the `slam` group of `objectType`'s model settings file, or does
   nothing when `group` is NULL. `path` is the file, for the log. Called by
   the model settings reader. */
void XwaSlam_ReadModelSettings(unsigned int objectType, const char* path,
							   const struct AeronConfigNode* group);

/* Turns the SLAM of player `playerIdx`'s craft `objIdx` on or off, with a
   message and a sound for that player. Does nothing when `objIdx` is 0xffff.
   Turning SLAM on takes the model's cost from every laser rack, and needs a
   rack with more charge than that. In a craft without SLAM, it shows a
   message when the slam_not_equipped_message rule is on, and does nothing
   otherwise. */
void XwaSlam_Toggle(unsigned int playerIdx, unsigned int objIdx);

/* Returns the slot of the sound that plays when SLAM turns off. The game
   also plays it when it turns SLAM off because the lasers are empty. */
int XwaSlam_OffSound(void);

#ifdef __cplusplus
}
#endif

#endif
