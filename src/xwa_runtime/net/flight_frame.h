#ifndef XWA_RUNTIME_NET_FLIGHT_FRAME_H
#define XWA_RUNTIME_NET_FLIGHT_FRAME_H

/* One frame of a multiplayer flight, without the drawing. It replaces the
 * simulation part of the original's multiplayer loop (Flight_MainLoop
 * @ 0x50FCB0) and FlightSync_ApplyWorldMessagePacket @ 0x4F8A40.
 *
 * There are two worlds in the same memory. The confirmed world (time
 * g_serverTickTime) only runs with the inputs of the host's world messages, so
 * it is the same on all computers. The world that is drawn (time g_gameTime)
 * continues from it with the local player's inputs and with predicted inputs
 * for the others. When a world message arrives, the confirmed world is
 * restored, runs the steps of the message and is saved, and then the
 * prediction starts again from there.
 *
 * All this can take longer than a frame of the display. So the work stops
 * after a part of it, and continues in the next frame. */

#ifdef __cplusplus
extern "C" {
#endif

typedef enum XwaFlightFrameResult {
	XWA_FLIGHT_FRAME_DRAW,        /* the world advanced */
	XWA_FLIGHT_FRAME_UNCHANGED,   /* no step was due */
	XWA_FLIGHT_FRAME_UNFINISHED,  /* call it again as soon as possible; the world can't be drawn now */
	XWA_FLIGHT_FRAME_HOST_SILENT, /* client: the host's world messages stopped */
	XWA_FLIGHT_FRAME_END          /* the mission ended, or the local player left it */
} XwaFlightFrameResult;

/* Call it when the clocks start. */
void XwaFlightFrame_Begin(void);
XwaFlightFrameResult XwaFlightFrame_Run(void);

/* Reads the packets and advances the confirmed world, but doesn't predict.
 * Returns 0 if work is left for the next frame. */
int XwaFlightFrame_Confirm(void);

/* For a flight that ends by a packet or a lost connection: goes back to the
 * confirmed world, and the local player has left. The debriefing takes its
 * results from the world, and predicted steps can count a kill that never
 * happened. */
void XwaFlightFrame_DropPrediction(void);

/* Whether a predicted step is running now. These steps run again with each
 * message of the host, so they must not create effects that aren't part of the
 * saved world: particles, sparks, burn marks, trails. The confirmed step
 * creates them, together with the damage and the sound of the hit.
 * g_flightSimSideEffectsSuppressed can't be used for this, because it stays set
 * during the drawing, which also creates particles and marks. */
int XwaFlightFrame_InPredictedStep(void);

#ifdef __cplusplus
}
#endif

#endif
