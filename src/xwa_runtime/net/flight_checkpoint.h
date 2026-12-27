#ifndef XWA_RUNTIME_FLIGHT_CHECKPOINT_H
#define XWA_RUNTIME_FLIGHT_CHECKPOINT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The port's state in the world that a multiplayer flight saves after each confirmed step. The simulation
   goes back to this world, so it must hold everything that changes the next steps. The original's world state
   (world_state.h) doesn't have the state of the port's own rules and of its short steps, so the image has a
   block with it after the world state:
	 u8 magic[4] 'XWCP', the block of XwaFilmState_PutShared, the block of XwaModernFlightTiming_PutState, the
	 block of XwaHighRateMotion_PutState, u32 size of the world state.
   Values that only change what this computer shows aren't in it, such as impact marks and particles. */

/* Returns whether the current flight's world images have the block: those with several players. A film's
   world state doesn't. */
int XwaFlightCheckpoint_IsUsed(void);

/* The most bytes that XwaFlightCheckpoint_Append adds. */
size_t XwaFlightCheckpoint_Maximum(void);
/* Adds the block to the image, which holds a world state of `worldSize` bytes. Returns the image's size. */
size_t XwaFlightCheckpoint_Append(uint8_t* image, size_t worldSize, size_t capacity);
/* Where the last added block is in the image, and the records of the explosions in it. All 0 if the block
   didn't fit. */
typedef struct XwaFlightCheckpointLayout {
	size_t start;
	size_t explosionsStart;
	size_t explosionsEnd;
	size_t end;
} XwaFlightCheckpointLayout;
const XwaFlightCheckpointLayout* XwaFlightCheckpoint_Layout(void);
/* Restores the state from the block of the image. Call it after the world state is restored. */
void XwaFlightCheckpoint_Restore(uint8_t* image, size_t size);

#ifdef __cplusplus
}
#endif

#endif
