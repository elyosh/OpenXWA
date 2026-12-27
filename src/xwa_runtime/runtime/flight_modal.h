#ifndef XWA_RUNTIME_FLIGHT_MODAL_H
#define XWA_RUNTIME_FLIGHT_MODAL_H

/* The frontend dialogs that open during a flight: the options and the film name prompt.
 *
 * In the original, FlightDisplay_RunRestrictedOptionsModal and FlightFilm_RunNamePrompt only return when the
 * dialog closes. Here a dialog stays open over several ticks: XwaPort_Tick runs its frames with
 * XwaFlightModal_Pump, and the flight calls the two functions again until they return the result. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

int XwaFlightModal_RunRestrictedOptions(void);
char* XwaFlightModal_RunFilmNamePrompt(void);

int XwaFlightModal_IsActive(void);
/* Runs one frame of the open dialog. Returns 1 when it has closed, or when none is open. */
int XwaFlightModal_Pump(void);
uint64_t XwaFlightModal_NextWakeDelayUs(void);
/* Closes the dialog. Does nothing when none is open. */
void XwaFlightModal_DetachSurfaces(void);

#ifdef __cplusplus
}
#endif

#endif
