#ifndef XWA_RUNTIME_RUNTIME_TEST_CRAFT_H
#define XWA_RUNTIME_RUNTIME_TEST_CRAFT_H

/* The effect editor's test craft (docs/effect_editor_plan.md, 10.3): a craft of any type, made while the
 * debug pause holds the game, so that effects can be tried on types that the mission doesn't have.
 *
 * It's a real craft of the game, in a craft slot of the camera's region, so it draws like any other. But
 * nothing in the game runs while it exists: it's made and removed while the game is paused, and a snapshot
 * capture shows it (XwaPort_CapturePausedFlight). It has no AI plan and doesn't move, and no outcome is
 * recorded for it. When the mission didn't load its model, the model is loaded and kept until the mission
 * ends. */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Whether a test craft can be of `objectType`: a type that lives in a craft slot and has a model, whose model
   definition no other loaded type uses. */
int XwaTestCraft_TypeAllowed(int objectType);
/* Makes a craft of `objectType` at `world` in region `region`, facing `forward` (a unit vector in the world),
   in place of the last test craft. It needs the debug pause. Returns the craft's slot, or -1 and the reason
   in `message`. */
int XwaTestCraft_Create(int objectType, int region, const int32_t world[3], const float forward[3],
						char* message, size_t message_size);
/* Removes the test craft, when there is one. */
void XwaTestCraft_Remove(void);
/* The test craft's slot, or -1 when there's none. */
int XwaTestCraft_Slot(void);

#ifdef __cplusplus
}
#endif

#endif
