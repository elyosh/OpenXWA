#ifndef XWA_RUNTIME_NET_FLIGHT_INPUTS_H
#define XWA_RUNTIME_NET_FLIGHT_INPUTS_H

/* The controls of the players in a multiplayer flight. Each player has one
 * input per step, in g_inputHistory. An input's `valid` is one of
 * XwaFlightInputState, as in the original. On the host, `applied` is 1 until
 * the input is in a world message. */

#include "xwa/flight/flight.h"
#include "xwa_runtime/runtime/state_cursor.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum XwaFlightInputState {
	XWA_FLIGHT_INPUT_CONFIRMED = 0, /* came in a world message: the same on all computers */
	XWA_FLIGHT_INPUT_REAL = 1,      /* came from the player, but isn't confirmed yet */
	XWA_FLIGHT_INPUT_PREDICTED = 2
} XwaFlightInputState;

/* An input in a packet:
 *   i32 tick, u16 key (bits 0-8), fire (bit 9), roll (bit 10) and throttle present (bit 11), i8 axes[3],
 *   u16 throttle */
enum { XWA_FLIGHT_INPUT_WIRE_SIZE = 11 };

/* Forgets the last controls of all players. Call it when a flight starts. */
void XwaFlightInputs_Reset(void);

void XwaFlightInputs_Put(XwaStateCursor* cursor, int tick, const FlightInputFrameRecord* input);
/* Returns 0 if the tick can't be the tick of a step. */
int XwaFlightInputs_Get(XwaStateCursor* cursor, int* tick, FlightInputFrameRecord* input);

/* Both return 0 when the player's history is full. */
int XwaFlightInputs_AddReal(int player, int tick, const FlightInputFrameRecord* input);
int XwaFlightInputs_AddConfirmed(int player, int tick, const FlightInputFrameRecord* input);
int XwaFlightInputs_Has(int player, int tick);

/* Call it after the confirmed world is restored: removes the predicted inputs
 * and those that this world already used. */
void XwaFlightInputs_Restore(void);
/* Gives an input for the step that ends at `tick` to each player whose real
 * one hasn't arrived. It has the player's last axes and roll key, but no key
 * press, shot or throttle change: these must not happen twice. */
void XwaFlightInputs_Predict(int tick);

#ifdef __cplusplus
}
#endif

#endif
