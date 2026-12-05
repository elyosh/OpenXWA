#include "xwa_runtime/runtime/film_benchmark.h"

#include "aeron/aeron.h"
#include "aeron/audio.h"
#include "aeron/collision/hash.h"
#include "aeron/log.h"
#include "aeron/time.h"
#include "aeron/vfs.h"
#include "xwa/assets/file_io.h"
#include "xwa/audio/fsfx.h"
#include "xwa/audio/sound.h"
#include "xwa/flight/flight.h"
#include "xwa/frontend/flight_loading.h"
#include "xwa/frontend/frontend_flight.h"
#include "xwa/frontend/frontend_mission_session.h"
#include "xwa/frontend/frontend_net.h"
#include "xwa/frontend/frontend_screen.h"
#include "xwa/frontend/mission_setup.h"
#include "xwa/render/renderer.h"
#include "xwa/util/time.h"
#include "xwa_runtime/runtime/flight_task.h"
#include "xwa_runtime/snapshot/snapshot.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Modern port module; no original counterpart. */

extern int g_currentCdDisk;

#define FILM_BENCHMARK_NONE UINT32_MAX
/* The fast-forward stops this long before the target, in film time (2 s), so
   that the last steps play at normal speed and the renderer's state settles
   as in normal playback: auto exposure, temporal history, the models of ships
   that arrived. */
#define FILM_FAST_FORWARD_LEAD_TICKS 500
/* The host time spent on film steps in one host frame of the fast-forward,
   so that the window stays responsive. */
#define FILM_FAST_FORWARD_SLICE_US 30000u

typedef enum FilmBenchmarkState {
	FILM_BENCHMARK_OFF,
	FILM_BENCHMARK_WAITING, /* the start screen didn't run yet */
	FILM_BENCHMARK_PLAYING,
	FILM_BENCHMARK_DONE,
	FILM_BENCHMARK_FAILED,
} FilmBenchmarkState;

/* One host frame while the film plays. FILM_BENCHMARK_NONE: not measured in
   that frame. The film time is the recorded time of the last step played; it
   doesn't depend on the host's timing. */
typedef struct FilmBenchmarkRecord {
	int32_t filmTime;
	uint32_t beginUs; /* Aeron_BeginFrame */
	uint32_t tickUs;  /* the whole port tick, with the flight frame and the capture */
	uint32_t flightUs;
	uint32_t captureUs;
	uint32_t remasterUs;
	uint32_t presentUs;
	uint32_t acquireUs; /* the present's wait for the swapchain image */
	uint32_t gpuBusy;   /* 1: the GPU work before this present wasn't done at the vsync */
	uint32_t hostFrameUs;
} FilmBenchmarkRecord;

static FilmBenchmarkState s_state;
static char s_filmPath[300];
static char s_csvPath[1024];
static FilmBenchmarkRecord* s_records;
static size_t s_recordCount;
static size_t s_recordCapacity;
static uint32_t s_pendingFlightUs = FILM_BENCHMARK_NONE;
static uint32_t s_pendingCaptureUs = FILM_BENCHMARK_NONE;

/* The film time to freeze at (-1 for none), the file name for the capture
   of the frozen frame (empty for none), and whether to measure the frozen
   frame. */
static int32_t s_pauseAt = -1;
static char s_captureName[1024];
static int s_captured;
/* --film-frames: how many film steps to capture (0: just the frozen frame),
   how many are done, the current one's file name, and the film time of the
   first. */
static int s_frames;
static int s_frameIndex;
static char s_frameName[1100];
static int32_t s_firstFrameTime;
static int s_measure;
static int s_measured;
static int s_frozen;
static int s_freezeRequested;
static uint32_t s_frozenFramesPresented;
static int s_fastForwarding;
/* The fast-forward ran in this host frame, so its record isn't kept. */
static int s_fastForwardFrame;
/* Flight commits since the film started, up to 2. */
static uint32_t s_flightCommits;
static int s_lastCommitValid;
static int32_t s_lastCommitFilmTime;
/* --record-audio: the WAV file in the user folder, whether the recording
   started, and whether it failed. */
static char s_recordPath[1024];
static int s_recording;
static int s_recordFailed;

/* --state-hash-out: the hashes of one film step. The game time at the end of
   the step, then the XXH64 of each part of the serialized world state (see
   FlightWorldStateSections), and of all of it. */
typedef struct FilmStateHashRecord {
	int32_t gameTime;
	uint64_t objects;
	uint64_t mission;
	uint64_t players;
	uint64_t extension;
	uint64_t all;
} FilmStateHashRecord;

static char s_stateHashPath[1024];
static FilmStateHashRecord* s_stateHashes;
static size_t s_stateHashCount;
static size_t s_stateHashCapacity;
/* The serialized world state of the current step. */
static uint8_t* s_stateBuffer;
static size_t s_stateBufferSize;

static uint32_t FilmBenchmark_Clamp(uint64_t us) {
	return us < FILM_BENCHMARK_NONE ? (uint32_t)us : FILM_BENCHMARK_NONE - 1;
}

void XwaFilmBenchmark_Configure(const char* filmName, const char* csvPath, const char* recordPath,
								int32_t pauseAt, const char* captureName, int frames, int measure,
								const char* stateHashPath) {
	const size_t length = filmName != NULL ? strlen(filmName) : 0;
	const int hasExtension = length >= 4 && (strcmp(filmName + length - 4, ".flm") == 0 ||
											 strcmp(filmName + length - 4, ".FLM") == 0);

	s_state = FILM_BENCHMARK_OFF;
	s_filmPath[0] = '\0';
	s_csvPath[0] = '\0';
	snprintf(s_recordPath, sizeof s_recordPath, "%s", recordPath != NULL ? recordPath : "");
	s_recording = 0;
	s_recordFailed = 0;
	s_pauseAt = pauseAt >= 0 ? pauseAt : -1;
	snprintf(s_captureName, sizeof s_captureName, "%s", captureName != NULL ? captureName : "");
	s_frames = frames > 0 ? frames : 0;
	s_frameIndex = 0;
	s_measure = measure != 0;
	snprintf(s_stateHashPath, sizeof s_stateHashPath, "%s", stateHashPath != NULL ? stateHashPath : "");
	if (length == 0) {
		return;
	}
	snprintf(s_filmPath, sizeof s_filmPath, "film\\%s%s", filmName, hasExtension ? "" : ".flm");
	if (csvPath != NULL) {
		snprintf(s_csvPath, sizeof s_csvPath, "%s", csvPath);
	}
	s_state = FILM_BENCHMARK_WAITING;
}

int XwaFilmBenchmark_IsRequested(void) { return s_state != FILM_BENCHMARK_OFF; }

int XwaFilmBenchmark_IsPlaying(void) { return s_state == FILM_BENCHMARK_PLAYING; }

static void FilmBenchmark_Fail(const char* reason) {
	Aeron_LogError("xwa.benchmark", "film benchmark: %s: %s", s_filmPath, reason);
	s_state = FILM_BENCHMARK_FAILED;
}

/* Does what FilmRoom_Update does for a selected film. */
int XwaFilmBenchmark_StartScreen(int frameCounter) {
	XwaFile* filmFile;
	int16_t requiredDisk;

	if (frameCounter != 0 || s_state != FILM_BENCHMARK_WAITING) {
		return 0;
	}
	if (!g_pilotData.name[0]) {
		FilmBenchmark_Fail("there is no active pilot");
		return 0;
	}
	filmFile = File_Open(AERON_VFS_ROOT_USER, s_filmPath, "rb");
	if (filmFile == NULL) {
		FilmBenchmark_Fail("the film doesn't exist");
		return 0;
	}
	File_ReadWord(filmFile, &requiredDisk);
	File_Close(filmFile);

	strcpy(g_filmFilePath, s_filmPath);
	if ((uint16_t)requiredDisk < 2) {
		g_currentCdDisk = (uint16_t)requiredDisk;
	}
	strcpy(g_mpRoster[0].name, g_pilotData.name);
	g_mpRoster[0].playerId = 1;
	g_mpRoster[0].rating = g_pilotData.pilotRating;
	g_frontendMissionSessionMode = FRONTEND_MISSION_SESSION_SINGLEPLAYER;
	g_pilotData.campaignMode = 0;
	g_unusedFrontendMissionLaunchPrepared = 1;
	s_state = FILM_BENCHMARK_PLAYING;
	Aeron_LogInfo("xwa.benchmark", "film benchmark: playing %s", s_filmPath);
	FrontendScreen_SetCallbacks(FlightLoading_GetReadyScreen, NULL);
	return 0;
}

void XwaFilmBenchmark_NoteFlight(int flightFrameRan, uint64_t flightUs) {
	s_pendingFlightUs = flightFrameRan ? FilmBenchmark_Clamp(flightUs) : FILM_BENCHMARK_NONE;
}

void XwaFilmBenchmark_NoteCapture(uint64_t captureUs) { s_pendingCaptureUs = FilmBenchmark_Clamp(captureUs); }

void XwaFilmBenchmark_NoteSimStep(void) {
	FlightWorldStateSections sections;
	FilmStateHashRecord* record;
	size_t size;

	if (!s_stateHashPath[0] || s_state != FILM_BENCHMARK_PLAYING || g_filmPlaybackMode != 2) {
		return;
	}
	if (s_stateHashCount == s_stateHashCapacity) {
		const size_t capacity = s_stateHashCapacity != 0 ? s_stateHashCapacity * 2 : 4096;
		FilmStateHashRecord* records = realloc(s_stateHashes, capacity * sizeof *records);

		if (records == NULL) {
			FilmBenchmark_Fail("out of memory for the state hashes");
			return;
		}
		s_stateHashes = records;
		s_stateHashCapacity = capacity;
	}
	size = Flight_SerializeWorldState(s_stateBuffer, s_stateBufferSize, &sections);
	if (size > s_stateBufferSize) {
		/* The state grew: serialize it again in a buffer of its size. */
		uint8_t* buffer = realloc(s_stateBuffer, size);

		if (buffer == NULL) {
			FilmBenchmark_Fail("out of memory for the state hashes");
			return;
		}
		s_stateBuffer = buffer;
		s_stateBufferSize = size;
		size = Flight_SerializeWorldState(s_stateBuffer, s_stateBufferSize, &sections);
	}
	record = &s_stateHashes[s_stateHashCount++];
	record->gameTime = g_gameTime;
	record->objects = Aeron_Xxh64(s_stateBuffer, sections.objectsEnd, 0);
	record->mission = Aeron_Xxh64(s_stateBuffer + sections.objectsEnd, sections.missionEnd - sections.objectsEnd, 0);
	record->players = Aeron_Xxh64(s_stateBuffer + sections.missionEnd, sections.playersEnd - sections.missionEnd, 0);
	record->extension = Aeron_Xxh64(s_stateBuffer + sections.playersEnd, size - sections.playersEnd, 0);
	record->all = Aeron_Xxh64(s_stateBuffer, size, 0);
}

void XwaFilmBenchmark_NoteHostFrame(uint64_t beginUs, uint64_t tickUs, uint64_t remasterUs,
									uint64_t presentUs, uint64_t hostFrameUs) {
	FilmBenchmarkRecord* record;
	AeronPacingStats pacing;
	const int fastForwardFrame = s_fastForwardFrame;

	s_fastForwardFrame = 0;
	if (s_frozen && s_frozenFramesPresented < UINT32_MAX) {
		++s_frozenFramesPresented;
	}
	/* Frozen frames and fast-forward frames aren't film playback. */
	if (s_frozen || fastForwardFrame) {
		s_pendingFlightUs = FILM_BENCHMARK_NONE;
		s_pendingCaptureUs = FILM_BENCHMARK_NONE;
		return;
	}
	/* Only the frames of the film itself, not its loading. */
	if (s_state != FILM_BENCHMARK_PLAYING || !XwaFlightTask_IsActive() || g_filmPlaybackMode != 2) {
		s_pendingFlightUs = FILM_BENCHMARK_NONE;
		s_pendingCaptureUs = FILM_BENCHMARK_NONE;
		return;
	}
	if (s_recordCount == s_recordCapacity) {
		const size_t capacity = s_recordCapacity != 0 ? s_recordCapacity * 2 : 4096;
		FilmBenchmarkRecord* records = realloc(s_records, capacity * sizeof *records);

		if (records == NULL) {
			return;
		}
		s_records = records;
		s_recordCapacity = capacity;
	}
	record = &s_records[s_recordCount++];
	record->filmTime = g_filmStepInputTimestamp;
	record->beginUs = FilmBenchmark_Clamp(beginUs);
	record->tickUs = FilmBenchmark_Clamp(tickUs);
	record->flightUs = s_pendingFlightUs;
	record->captureUs = s_pendingCaptureUs;
	record->remasterUs = FilmBenchmark_Clamp(remasterUs);
	record->presentUs = FilmBenchmark_Clamp(presentUs);
	Aeron_GetPacingStats(&pacing);
	record->acquireUs = pacing.last_acquire_wait_us;
	record->gpuBusy = pacing.last_gpu_busy != 0;
	record->hostFrameUs = FilmBenchmark_Clamp(hostFrameUs);
	s_pendingFlightUs = FILM_BENCHMARK_NONE;
	s_pendingCaptureUs = FILM_BENCHMARK_NONE;
}

static int FilmBenchmark_CompareU32(const void* a, const void* b) {
	const uint32_t x = *(const uint32_t*)a;
	const uint32_t y = *(const uint32_t*)b;

	return x < y ? -1 : x > y;
}

/* Logs the frame count, median, 95th percentile and worst case of one
   measure, `offset` in the records. */
static void FilmBenchmark_LogMeasure(const char* name, size_t offset) {
	uint32_t* values = malloc((s_recordCount != 0 ? s_recordCount : 1) * sizeof *values);
	size_t count = 0;
	size_t i;

	if (values == NULL) {
		return;
	}
	for (i = 0; i < s_recordCount; ++i) {
		uint32_t value;

		memcpy(&value, (const uint8_t*)&s_records[i] + offset, sizeof value);
		if (value != FILM_BENCHMARK_NONE) {
			values[count++] = value;
		}
	}
	if (count == 0) {
		Aeron_LogInfo("xwa.benchmark", "film benchmark: %s: no frames", name);
	} else {
		qsort(values, count, sizeof *values, FilmBenchmark_CompareU32);
		Aeron_LogInfo(
			"xwa.benchmark",
			"film benchmark: %s: %zu frames, median %.3f ms, 95th percentile %.3f ms, worst %.3f ms", name,
			count, values[count / 2] / 1000.0, values[(count - 1) * 95 / 100] / 1000.0,
			values[count - 1] / 1000.0);
	}
	free(values);
}

static void FilmBenchmark_AppendValue(char* line, size_t size, uint32_t value) {
	const size_t used = strlen(line);

	if (value == FILM_BENCHMARK_NONE) {
		snprintf(line + used, size - used, ",");
	} else {
		snprintf(line + used, size - used, ",%u", (unsigned int)value);
	}
}

static void FilmBenchmark_WriteCsv(void) {
	static const char header[] = "frame,film_time,begin_us,tick_us,flight_us,capture_us,remaster_us,present_"
								 "us,acquire_us,gpu_busy,host_frame_us\n";
	char* text;
	size_t used;
	size_t i;

	/* At most 11 characters per value, 11 values, separators and a newline. */
	text = malloc(sizeof header + s_recordCount * 136);
	if (text == NULL) {
		Aeron_LogError("xwa.benchmark", "film benchmark: %s: out of memory", s_csvPath);
		return;
	}
	memcpy(text, header, sizeof header);
	used = sizeof header - 1;
	for (i = 0; i < s_recordCount; ++i) {
		const FilmBenchmarkRecord* record = &s_records[i];
		char line[136];

		snprintf(line, sizeof line, "%zu,%d", i, (int)record->filmTime);
		FilmBenchmark_AppendValue(line, sizeof line, record->beginUs);
		FilmBenchmark_AppendValue(line, sizeof line, record->tickUs);
		FilmBenchmark_AppendValue(line, sizeof line, record->flightUs);
		FilmBenchmark_AppendValue(line, sizeof line, record->captureUs);
		FilmBenchmark_AppendValue(line, sizeof line, record->remasterUs);
		FilmBenchmark_AppendValue(line, sizeof line, record->presentUs);
		FilmBenchmark_AppendValue(line, sizeof line, record->acquireUs);
		FilmBenchmark_AppendValue(line, sizeof line, record->gpuBusy);
		FilmBenchmark_AppendValue(line, sizeof line, record->hostFrameUs);
		used += (size_t)snprintf(text + used, sizeof line, "%s\n", line);
	}
	if (AeronVfs_WriteAllAtomic(Aeron_GetVfs(), AERON_VFS_ROOT_USER, s_csvPath, text, used)) {
		Aeron_LogInfo("xwa.benchmark", "film benchmark: wrote %s", s_csvPath);
	} else {
		Aeron_LogError("xwa.benchmark", "film benchmark: could not write %s", s_csvPath);
	}
	free(text);
}

/* Logs one hash for the whole run, and writes the hashes of each step to the
   --state-hash-out file. */
static void FilmBenchmark_WriteStateHashes(void) {
	static const char header[] = "step,game_time,objects,mission,players,extension,all\n";
	uint64_t* stepHashes;
	char* text;
	size_t used;
	size_t i;

	if (s_stateHashCount == 0) {
		Aeron_LogError("xwa.benchmark", "film benchmark: no film step was hashed");
		return;
	}
	stepHashes = malloc(s_stateHashCount * sizeof *stepHashes);
	/* At most 10 characters for the step, 11 for the time, 16 for each hash,
	   separators and a newline. */
	text = malloc(sizeof header + s_stateHashCount * 112);
	if (stepHashes == NULL || text == NULL) {
		Aeron_LogError("xwa.benchmark", "film benchmark: %s: out of memory", s_stateHashPath);
		free(stepHashes);
		free(text);
		return;
	}
	memcpy(text, header, sizeof header);
	used = sizeof header - 1;
	for (i = 0; i < s_stateHashCount; ++i) {
		const FilmStateHashRecord* record = &s_stateHashes[i];

		stepHashes[i] = record->all;
		used += (size_t)snprintf(text + used, 112, "%zu,%d,%016llx,%016llx,%016llx,%016llx,%016llx\n", i,
								 (int)record->gameTime, (unsigned long long)record->objects,
								 (unsigned long long)record->mission, (unsigned long long)record->players,
								 (unsigned long long)record->extension, (unsigned long long)record->all);
	}
	Aeron_LogInfo("xwa.benchmark", "film benchmark: state hash of %zu film steps, game time %d to %d: %016llx",
				  s_stateHashCount, (int)s_stateHashes[0].gameTime,
				  (int)s_stateHashes[s_stateHashCount - 1].gameTime,
				  (unsigned long long)Aeron_Xxh64(stepHashes, s_stateHashCount * sizeof *stepHashes, 0));
	if (AeronVfs_WriteAllAtomic(Aeron_GetVfs(), AERON_VFS_ROOT_USER, s_stateHashPath, text, used)) {
		Aeron_LogInfo("xwa.benchmark", "film benchmark: wrote %s", s_stateHashPath);
	} else {
		Aeron_LogError("xwa.benchmark", "film benchmark: could not write %s", s_stateHashPath);
	}
	free(stepHashes);
	free(text);
}

static void FilmBenchmark_FreeStateHashes(void) {
	free(s_stateHashes);
	s_stateHashes = NULL;
	s_stateHashCount = 0;
	s_stateHashCapacity = 0;
	free(s_stateBuffer);
	s_stateBuffer = NULL;
	s_stateBufferSize = 0;
}

void XwaFilmBenchmark_FlightEnded(void) {
	s_frozen = 0;
	s_freezeRequested = 0;
	s_flightCommits = 0;
	s_lastCommitValid = 0;
	if (s_state != FILM_BENCHMARK_PLAYING) {
		return;
	}
	s_state = FILM_BENCHMARK_DONE;
	if (s_pauseAt >= 0) {
		Aeron_LogError("xwa.benchmark", "film benchmark: %s: the film ended before film time %d", s_filmPath,
					   (int)s_pauseAt);
		s_state = FILM_BENCHMARK_FAILED;
	}
	if (s_recordCount != 0) {
		Aeron_LogInfo("xwa.benchmark", "film benchmark: %s: film time %d to %d", s_filmPath,
					  (int)s_records[0].filmTime, (int)s_records[s_recordCount - 1].filmTime);
	}
	FilmBenchmark_LogMeasure("flight frame", offsetof(FilmBenchmarkRecord, flightUs));
	FilmBenchmark_LogMeasure("snapshot capture", offsetof(FilmBenchmarkRecord, captureUs));
	FilmBenchmark_LogMeasure("remaster frame", offsetof(FilmBenchmarkRecord, remasterUs));
	FilmBenchmark_LogMeasure("present", offsetof(FilmBenchmarkRecord, presentUs));
	FilmBenchmark_LogMeasure("host frame", offsetof(FilmBenchmarkRecord, hostFrameUs));
	if (s_csvPath[0]) {
		FilmBenchmark_WriteCsv();
	}
	if (s_stateHashPath[0]) {
		FilmBenchmark_WriteStateHashes();
	}
	FilmBenchmark_FreeStateHashes();
	if (s_recording) {
		s_recordFailed |= !Aeron_AudioRecordStop();
		s_recording = 0;
	}
	if (s_recordFailed) {
		s_state = FILM_BENCHMARK_FAILED;
	}
	free(s_records);
	s_records = NULL;
	s_recordCount = 0;
	s_recordCapacity = 0;
}

int XwaFilmBenchmark_ShouldQuit(void) {
	return s_state == FILM_BENCHMARK_DONE || s_state == FILM_BENCHMARK_FAILED;
}

int XwaFilmBenchmark_ExitCode(void) { return s_state == FILM_BENCHMARK_FAILED ? 1 : 0; }

int XwaFilmBenchmark_FilmPlaying(void) {
	return XwaFlightTask_IsActive() && !XwaFlightTask_IsComplete() && g_filmPlaybackMode == 2;
}

int32_t XwaFilmBenchmark_FilmTime(void) { return g_filmStepInputTimestamp; }

void XwaFilmBenchmark_FilmName(char* out, size_t size) {
	const char* name = g_filmFilePath;
	const char* slash;
	size_t length;

	if (out == NULL || size == 0) {
		return;
	}
	slash = strrchr(name, '\\');
	if (slash != NULL) {
		name = slash + 1;
	}
	length = strlen(name);
	if (length >= 4 && (strcmp(name + length - 4, ".flm") == 0 || strcmp(name + length - 4, ".FLM") == 0)) {
		length -= 4;
	}
	if (length >= size) {
		length = size - 1;
	}
	memcpy(out, name, length);
	out[length] = '\0';
}

int XwaFilmBenchmark_IsFrozen(void) { return s_frozen; }

void XwaFilmBenchmark_RequestFreeze(void) {
	if (!s_frozen && XwaFilmBenchmark_FilmPlaying()) {
		s_freezeRequested = 1;
	}
}

void XwaFilmBenchmark_Resume(void) {
	if (s_frozen) {
		Aeron_LogInfo("xwa.benchmark", "film benchmark: resumed at %d", (int)g_filmStepInputTimestamp);
	}
	s_frozen = 0;
	s_freezeRequested = 0;
}

void XwaFilmBenchmark_NoteFlightCommit(void) {
	const XwaSnapshot* previous = XwaSnapshot_Previous();
	const int32_t filmTime = g_filmStepInputTimestamp;

	if (!XwaFilmBenchmark_FilmPlaying()) {
		s_flightCommits = 0;
		s_lastCommitValid = 0;
		return;
	}
	if (s_flightCommits < 2) {
		++s_flightCommits;
	}
	/* The recording starts with the film's first flight frame, after the
	   mission has loaded. */
	if (s_recordPath[0] && !s_recording && s_state == FILM_BENCHMARK_PLAYING) {
		s_recording = 1;
		s_recordFailed = !Aeron_AudioRecordStart(Aeron_GetVfs(), AERON_VFS_ROOT_USER, s_recordPath);
	}
	/* The renderer takes the motion vectors from the previous snapshot, so it
	   must hold the film step before the current one. */
	if (!s_frozen && (s_freezeRequested || (s_pauseAt >= 0 && filmTime >= s_pauseAt)) && s_lastCommitValid &&
		filmTime != s_lastCommitFilmTime && previous != NULL && previous->scene_kind == XWA_SCENE_FLIGHT &&
		previous->flight_camera_valid) {
		s_frozen = 1;
		s_freezeRequested = 0;
		s_pauseAt = -1;
		s_frozenFramesPresented = 0;
		Aeron_LogInfo("xwa.benchmark", "film benchmark: frozen at %d", (int)filmTime);
	}
	s_lastCommitFilmTime = filmTime;
	s_lastCommitValid = 1;
}

/* The fast-forward starts once the HD renderer drew the film's first flight
   frames, so that classic presentation is already suppressed. */
static int FilmBenchmark_FastForwardWanted(void) {
	return s_pauseAt >= 0 && !s_frozen && s_flightCommits >= 2 && XwaFilmBenchmark_FilmPlaying() &&
		   g_filmStepInputTimestamp < s_pauseAt - FILM_FAST_FORWARD_LEAD_TICKS;
}

int XwaFilmBenchmark_FastForward(void) {
	if (FilmBenchmark_FastForwardWanted()) {
		const uint64_t endUs = Aeron_NowUs() + FILM_FAST_FORWARD_SLICE_US;

		if (!s_fastForwarding) {
			s_fastForwarding = 1;
			/* Silent, but the mixer keeps running: the sounds of the skipped
			   steps end and free their slots instead of all playing at the end. */
			Aeron_AudioSetMasterGain(0.0f);
			Aeron_LogInfo("xwa.benchmark", "film benchmark: fast-forwarding from %d to %d",
						  (int)g_filmStepInputTimestamp, (int)(s_pauseAt - FILM_FAST_FORWARD_LEAD_TICKS));
		}
		while (Aeron_NowUs() < endUs && FilmBenchmark_FastForwardWanted() && XwaFlightTask_RunFrameNow()) {
		}
	}
	if (s_fastForwarding) {
		s_fastForwardFrame = 1;
		if (!FilmBenchmark_FastForwardWanted()) {
			s_fastForwarding = 0;
			if (XwaFilmBenchmark_FilmPlaying()) {
				XwaFlightTask_EndFilmFastForward();
			}
			Sound_StopAllInstances();
			while (!fsfx_IsVoiceQueueEmpty()) {
				fsfx_RemoveVoiceQueueEntryChain(0);
			}
			Aeron_AudioSetMasterGain(1.0f);
			Aeron_LogInfo("xwa.benchmark", "film benchmark: fast-forward ended at %d",
						  (int)g_filmStepInputTimestamp);
		}
	}
	return s_fastForwarding;
}

int XwaFilmBenchmark_CaptureDue(void) {
	return s_captureName[0] != '\0' && !s_captured && s_frozen && s_frozenFramesPresented != 0;
}

const char* XwaFilmBenchmark_CaptureName(void) {
	if (!s_frames) {
		return s_captureName;
	}
	snprintf(s_frameName, sizeof s_frameName, "%s_%04d", s_captureName, s_frameIndex);
	return s_frameName;
}

int XwaFilmBenchmark_CaptureWantsHdr(void) { return !s_frames; }

void XwaFilmBenchmark_CaptureDone(int ok) {
	if (s_state != FILM_BENCHMARK_PLAYING) {
		s_captured = 1;
		return;
	}
	if (!ok) {
		s_captured = 1;
		FilmBenchmark_Fail("the capture failed");
		return;
	}
	if (s_frames) {
		if (s_frameIndex == 0) {
			s_firstFrameTime = g_filmStepInputTimestamp;
		}
		if (++s_frameIndex < s_frames) {
			/* the next step: the film freezes again once it has played it */
			s_frozen = 0;
			s_freezeRequested = 1;
			return;
		}
		Aeron_LogInfo("xwa.benchmark", "film benchmark: captured %d film steps, film time %d to %d", s_frameIndex,
					  (int)s_firstFrameTime, (int)g_filmStepInputTimestamp);
	}
	s_captured = 1;
	if (!s_measure) {
		s_state = FILM_BENCHMARK_DONE;
	}
}

int XwaFilmBenchmark_MeasurementDue(void) {
	return s_measure && !s_measured && s_frozen && s_frozenFramesPresented != 0 &&
		   (s_captureName[0] == '\0' || s_captured);
}

void XwaFilmBenchmark_MeasurementDone(int ok) {
	s_measured = 1;
	if (s_state != FILM_BENCHMARK_PLAYING) {
		return;
	}
	if (ok) {
		s_state = FILM_BENCHMARK_DONE;
	} else {
		FilmBenchmark_Fail("the measurement failed");
	}
}
