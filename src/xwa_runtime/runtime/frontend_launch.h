#ifndef XWA_RUNTIME_FRONTEND_LAUNCH_H
#define XWA_RUNTIME_FRONTEND_LAUNCH_H

/* Starts a flight from the frontend, and returns to the frontend after it.
 *
 * In the original, FrontendFlight_LaunchSession @ 0x5710F0 does both, and Flight_Main runs the whole flight
 * in between. Here the flight runs over many ticks, so the function is split in two: XwaPort_Tick calls
 * XwaFrontendLaunch_Begin after the frontend tick that asked for the flight, and XwaFrontendLaunch_Complete
 * when the flight has ended. */

#ifdef __cplusplus
extern "C" {
#endif

/* The modern build of FrontendFlight_LaunchSession. Asks for a flight on the first frame of the screen. */
int XwaFrontendLaunch_Request(int frameCounter);
int XwaFrontendLaunch_IsPending(void);
/* Starts the requested flight. Returns 0 when it can't start. */
int XwaFrontendLaunch_Begin(void);
/* `flightResult` is the value that Flight_Main returns in the original. */
void XwaFrontendLaunch_Complete(int flightResult);

#ifdef __cplusplus
}
#endif

#endif
