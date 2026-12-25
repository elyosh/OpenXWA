#ifndef XWA_RUNTIME_FLIGHT_DIALOGS_H
#define XWA_RUNTIME_FLIGHT_DIALOGS_H

#ifdef __cplusplus
extern "C" {
#endif

/* What the flight and the hangar do before and after their dialogs: the
 * options and the film name prompt.
 *
 * In the original, the dialog runs its own loop, and the code after it runs
 * when the player closes it. Here a dialog stays open over several ticks
 * (flight_modal.h), so these functions start the dialog, and finish its work
 * on the tick it closes. */

/* Opens the options of the flight, or runs one more step of them. Returns 1
   while they are open. Returns 0 when they closed, or when they can't be
   opened, as in multiplayer or while a film plays. */
int XwaFlightDialogs_RunFlightOptions(unsigned int playerIdx);
/* Whether the options of the flight are open. */
int XwaFlightDialogs_IsFlightOptionsPending(void);
/* While the options are open, runs one more step of them and returns 1.
   Returns 0 when they aren't open. Flight timing resumes only after they
   close. */
int XwaFlightDialogs_ContinueFlightOptions(void);

/* The same for the options of the hangar. */
int XwaFlightDialogs_RunHangarOptions(void);
int XwaFlightDialogs_IsHangarOptionsPending(void);
int XwaFlightDialogs_ContinueHangarOptions(void);

/* The code that saves a film waits for the name prompt to close. What it does
   then depends on why the recording stopped. */
typedef enum XwaFlightFilmSave {
	XWA_FLIGHT_FILM_SAVE_NONE = 0,
	XWA_FLIGHT_FILM_SAVE_STOP_KEY,
	XWA_FLIGHT_FILM_SAVE_MISSION_END,
} XwaFlightFilmSave;

void XwaFlightDialogs_BeginFilmSave(XwaFlightFilmSave save);
int XwaFlightDialogs_IsFilmSavePending(void);
/* While the film name prompt of a stopped recording is open, runs one more
   step of it and returns 1. It also returns 1 on the tick it closes. Returns
   0 when no film is being saved. */
int XwaFlightDialogs_ContinueFilmSave(void);

#ifdef __cplusplus
}
#endif

#endif
