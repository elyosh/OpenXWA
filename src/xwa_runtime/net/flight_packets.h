#ifndef XWA_RUNTIME_NET_FLIGHT_PACKETS_H
#define XWA_RUNTIME_NET_FLIGHT_PACKETS_H

/* The packets of a running multiplayer flight. They replace
 * FlightNet_ProcessIncomingPackets @ 0x4EC4A0 and the sending in
 * FlightNet_SampleAndSendInput @ 0x4ED7F0.
 *
 * As in the original's "async" mode, a client sends its inputs only to the
 * host. Every XWA_FLIGHT_WORLD_TICKS the host sends the confirmed inputs of
 * all players: a world message. Each computer, the host too, then runs the
 * same steps with the same inputs. The host broadcasts it, so it also receives
 * it itself.
 *
 * Input batch (NET_PACKET_INPUT_BATCH):
 *   u32 type, u32 count, then the inputs (flight_inputs.h)
 * World message (NET_PACKET_WORLD_MESSAGE), in one or more parts:
 *   u32 type, i32 tick, u8 part, u8 last part, u8 departed players (one bit each), u8 count, then for each
 *   input: u8 player and the input */

#include "xwa/flight/flight.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The time between two world messages. A step length must divide it. */
enum { XWA_FLIGHT_WORLD_TICKS = 8 };

typedef struct XwaFlightWorldInput {
	int player;
	int tick;
	FlightInputFrameRecord input;
} XwaFlightWorldInput;

typedef struct XwaFlightWorldMessage {
	int tick;
	/* One bit per player that left the flight. All computers remove the player
	 * in the same step. */
	unsigned int departed;
	int count;
	XwaFlightWorldInput inputs[XWA_INPUT_HISTORY_PLAYER_COUNT * XWA_INPUT_HISTORY_FRAME_COUNT];
} XwaFlightWorldMessage;

/* Call it when the clocks start. */
void XwaFlightPackets_Begin(void);

/* Reads packets until a world message is complete. Returns NULL if no packets
 * are left. The message is valid until the next call. */
const XwaFlightWorldMessage* XwaFlightPackets_Read(void);
/* Host: sends the next world message if it is time for it. Returns 0 if not. */
int XwaFlightPackets_SendWorldMessage(void);

/* Client: adds an input of the local player to the next batch. */
void XwaFlightPackets_QueueInput(int tick, const FlightInputFrameRecord* input);
/* Client: sends the batch if it is time for it, and measures the delay to the
 * host from time to time. */
void XwaFlightPackets_SendInputs(void);

#ifdef __cplusplus
}
#endif

#endif
