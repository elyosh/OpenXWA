#ifndef XWA_RUNTIME_MODELS_EXPLOSIONS_H
#define XWA_RUNTIME_MODELS_EXPLOSIONS_H

/* How explosions behave, from the `explosions` section of flight/flight.yaml:
 *   - destroyed_objects.stop_ms: a craft, debris or rubble that blows up
 *     becomes its explosion (collide_ConvertObjectToExplosion), which keeps
 *     the object's speed until it ends. With stop_ms, the explosion slows
 *     down evenly and stops after that time; 0 stops it at once.
 *
 * Everything here changes the simulation. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Reads the `explosions` section of flight/flight.yaml. Called once at
   startup. */
void XwaExplosions_Init(void);

/* Returns 1, and the ticks into `ticks`, when the explosion of a destroyed
   craft, debris or rubble slows down to a stop; 0 when it keeps the
   object's speed, as in the original game. */
int XwaExplosions_DestroyedObjectStopTicks(uint16_t* ticks);

#ifdef __cplusplus
}
#endif

#endif
