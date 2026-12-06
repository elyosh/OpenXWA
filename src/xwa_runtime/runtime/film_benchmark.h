#ifndef XWA_RUNTIME_FILM_BENCHMARK_H
#define XWA_RUNTIME_FILM_BENCHMARK_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Plays a film from the command line and measures each host frame, to
   compare builds on a run that repeats (--play-film). Films replay the
   simulation from recorded inputs, so each playback runs the same battle.

   The game starts as with skipintro, plays the film as the film room does,
   and quits when the film ends, where the film room would play it again. It
   quits with exit code 0, or 1 when the film doesn't exist or there is no
   active pilot, or when the sound couldn't be recorded. While the film plays,
   each host frame gets a record. At the end, the log gets a summary of each
   measure, and the CSV file, when one is asked for, gets the records. */

/* Call before XwaPort_Init.
   - `filmName`: a film in the film folder of the user folder, with or
	 without .flm. Empty for a normal start.
   - `csvPath`: a CSV file in the user folder for the frame times, or empty.
   - `recordPath`: a WAV file in the user folder for the sound of the film,
	 from its first flight frame to its end, or empty.
   - `pauseAt`: the film time, in game ticks, where the film freezes
	 (--film-pause-at), or -1. The film fast-forwards to it.
   - `captureName`: when not empty, the frozen frame is saved to files with
	 this name in the user folder, then the game quits (--film-capture).
   - `frames`: with a capture, how many consecutive film steps to save from
	 the frozen one, each as <name>_NNNN (--film-frames); 0 for just the
	 frozen frame. After each capture the film plays one more step and
	 freezes again, so the frames are the film's steps however long the
	 captures take.
   - `measure`: measure the GPU time of the frozen frame, then quit
	 (--film-benchmark).
   - `stateHashPath`: a CSV file in the user folder for the hashes of the
	 game's state after each film step, or empty (--state-hash-out).
   When both a capture and a measurement are asked for, the capture runs
   first. */
void XwaFilmBenchmark_Configure(const char* filmName, const char* csvPath, const char* recordPath,
								int32_t pauseAt, const char* captureName, int frames, int measure,
								const char* stateHashPath);
int XwaFilmBenchmark_IsRequested(void);

/* --frame-times-out: times each host frame of the player's flights (not
   films), with the same measures as the film benchmark. When a flight ends,
   logs a summary and writes the records of all flights so far to `csvPath`,
   a CSV file in the user folder. */
void XwaFilmBenchmark_RecordFlightFrames(const char* csvPath);
/* Returns 1 when host frames are timed: while a film benchmark plays, or
   with --frame-times-out. */
int XwaFilmBenchmark_TimesFrames(void);
/* Call when the game quits. With --frame-times-out, writes the records of
   a flight that is still running. */
void XwaFilmBenchmark_Shutdown(void);

/* Call at the end of each simulation step. Counts the steps of each host
   frame for the frame records. With --state-hash-out, while the film plays,
   hashes the world state that multiplayer games send to resync
   (Flight_SerializeWorldState): the objects with their mobile objects and
   craft, the mission state, the random seed and the players. Two builds
   that simulate the same way give the same hashes for the same film. */
void XwaFilmBenchmark_NoteSimStep(void);

/* The first screen when a film is asked for: it starts the film's flight. */
int XwaFilmBenchmark_StartScreen(int frameCounter);
/* Whether the film benchmark's film is playing. A film then plays only
   once, instead of again from the start. */
int XwaFilmBenchmark_IsPlaying(void);
/* The flight ended. When it was the film's, logs the summary and asks the
   game to quit. */
void XwaFilmBenchmark_FlightEnded(void);
int XwaFilmBenchmark_ShouldQuit(void);
int XwaFilmBenchmark_ExitCode(void);

/* Freezing a film. A frozen film runs no film steps and commits no snapshots:
   the current and previous snapshots stay two consecutive film steps, and the
   remaster renders the current one on every host frame. */

/* Whether a film is playing in flight, from --play-film or the film room. */
int XwaFilmBenchmark_FilmPlaying(void);
/* The film time at the end of the last film step played, in game ticks. */
int32_t XwaFilmBenchmark_FilmTime(void);
/* The playing film's name, without its folder and extension. */
void XwaFilmBenchmark_FilmName(char* out, size_t size);
int XwaFilmBenchmark_IsFrozen(void);
/* Freezes the film after its next film step. */
void XwaFilmBenchmark_RequestFreeze(void);
void XwaFilmBenchmark_Resume(void);
/* Call after each snapshot commit of a flight frame. Freezes the film when
   its time reaches the target, or when a freeze was requested. */
void XwaFilmBenchmark_NoteFlightCommit(void);
/* Call after XwaFlightTask_Tick. Before the target, runs more film steps in
   this host frame. Returns 1 while the fast-forward runs: the host frame then
   commits no snapshot. */
int XwaFilmBenchmark_FastForward(void);
/* Whether --film-capture should capture now: the film is frozen and its
   frame was presented. XwaFilmBenchmark_CaptureName gives the file name, and
   XwaFilmBenchmark_CaptureWantsHdr whether the image before the tonemap is
   saved too (not for --film-frames). */
int XwaFilmBenchmark_CaptureDue(void);
const char* XwaFilmBenchmark_CaptureName(void);
int XwaFilmBenchmark_CaptureWantsHdr(void);
/* Call when the capture is done. With --film-frames, the film then plays
   its next step, until the count is reached. The game then quits, unless a
   measurement follows. The exit code is 1 if `ok` is 0. */
void XwaFilmBenchmark_CaptureDone(int ok);
/* Whether --film-benchmark should measure now: the film is frozen, its
   frame was presented, and any capture is done. */
int XwaFilmBenchmark_MeasurementDue(void);
/* The measurement ended; the game quits, with exit code 1 when `ok` is 0. */
void XwaFilmBenchmark_MeasurementDone(int ok);

/* The times of this host frame, in microseconds: the flight task's tick when
   it ran a flight frame (`flightFrameRan`), and the snapshot capture and
   commit when it ran. */
void XwaFilmBenchmark_NoteFlight(int flightFrameRan, uint64_t flightUs);
void XwaFilmBenchmark_NoteCapture(uint64_t captureUs);
/* Ends the host frame's record with Aeron_BeginFrame, the whole port tick,
   the remaster's frame, the present, and the whole host frame without the
   wait. */
void XwaFilmBenchmark_NoteHostFrame(uint64_t beginUs, uint64_t tickUs, uint64_t remasterUs,
									uint64_t presentUs, uint64_t hostFrameUs);

#ifdef __cplusplus
}
#endif

#endif
