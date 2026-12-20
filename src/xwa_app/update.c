#include "update.h"

#include "aeron/config_file.h"
#include "aeron/sync.h"
#include "aeron/time.h"
#include "host_config.h"
#include "install_paths.h"
#include "update_keys.h"
#include "xwa_runtime/runtime/port.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define LOG "xwa.update"
/* The game asks this address, followed by the channel's name, for the
   channel's feed. --update-feed gives another one for a test. */
#define FEED_URL "https://aeron.totallyopen.org/openxwa/update/1/"
/* The updater's own file in the user folder. */
#define STATE_PATH "update/state.yaml"
#define CHECK_INTERVAL_SECONDS 3600
#define CONFIRM_AFTER_US (30 * 1000000ull)

/* The channel that this build follows, or "" for a build that doesn't update
   itself, and the build's number. */
static const char k_channel[] = OPENXWA_UPDATE_CHANNEL;
static const int64_t k_build = OPENXWA_BUILD_NUMBER;

typedef enum JobKind { JOB_NONE, JOB_CHECK, JOB_CHECK_OTHER, JOB_STAGE } JobKind;

static struct {
	AeronUpdateConfig config;
	/* The keys that the build accepts for each channel's feed, with
	   `stable` at index 0 (channel_index). */
	uint8_t keys[2][4][AERON_UPDATE_KEY_SIZE];
	int key_count[2];
	AeronUpdateChannel channels[2];
	char feed_url[XWA_INSTALL_PATH_CAPACITY + 2];
	XwaRelaunchArgs args;
	XwaUpdateStatus status;
	char version_line[160];

	/* The user's answer to the check at startup (updates.check). */
	bool check_answered;
	bool check_at_startup;
	/* update/state.yaml: when the last check ran, the build that the player
	   chose to skip, and the highest build number that each channel's feed
	   gave. A feed with a lower number is an old feed served again. */
	int64_t last_check;
	int64_t skipped_build;
	int64_t seen[2];

	bool notice_due;
	uint64_t started_us;
	bool confirmed;

	/* The thread runs one job at a time. It writes `info`, `result` and
	   `done`, and the main thread reads them once `done` is set. */
	AeronThread* thread;
	JobKind job;
	/* Whether a notice tells the player about the build that the check finds. */
	bool job_notice;
	char job_channel[AERON_UPDATE_NAME_SIZE];
	AeronUpdateInfo job_info;
	AeronUpdateProgress progress;
	AeronUpdateResult result;
	volatile int done;
} s;

static bool follows_channel(void) { return k_channel[0] != '\0'; }

static int channel_index(const char* channel) { return strcmp(channel, "stable") == 0 ? 0 : 1; }

static void set_message(bool is_error, const char* text) {
	snprintf(s.status.message, sizeof s.status.message, "%s", text);
	s.status.message_is_error = is_error;
}

static bool parse_key(const char* hex, uint8_t key[AERON_UPDATE_KEY_SIZE]) {
	if (strlen(hex) != 2 * AERON_UPDATE_KEY_SIZE) {
		return false;
	}
	for (int i = 0; i < 2 * AERON_UPDATE_KEY_SIZE; i++) {
		const char* digits = "0123456789abcdef";
		const char* digit = strchr(digits, tolower((unsigned char)hex[i]));
		if (!digit) {
			return false;
		}
		key[i / 2] = (uint8_t)(key[i / 2] << 4 | (digit - digits));
	}
	return true;
}

/* Adds a key to those that the build accepts for a channel's feed. A key
 * that isn't set, or isn't 96 hexadecimal digits, adds nothing. */
static void accept_key(int channel, const char* hex) {
	if (parse_key(hex, s.keys[channel][s.key_count[channel]])) {
		s.key_count[channel]++;
	}
}

void XwaUpdate_Configure(const XwaLaunchOptions* launch, AeronConfig* config) {
	static const char* const names[2] = { "stable", "development" };
	char error[256];

	memset(&s.status, 0, sizeof s.status);
	s.status.build = k_build;
	if (k_build > 0) {
		snprintf(s.version_line, sizeof s.version_line, "OpenXWA %s (build %lld%s%s)", OPENXWA_VERSION,
				 (long long)k_build, follows_channel() ? ", " : "", k_channel);
	} else {
		snprintf(s.version_line, sizeof s.version_line, "OpenXWA %s", OPENXWA_VERSION);
	}
	/* With --resource-root, the game doesn't run the files of its install,
	   so replacing them would change nothing. */
	if (!follows_channel() || launch->resource_root[0]) {
		return;
	}
	/* The development key signs without an approval, so it must not be able
	   to give an update to the players of the stable releases. */
	s.key_count[0] = s.key_count[1] = 0;
	accept_key(0, XWA_UPDATE_KEY_STABLE);
	accept_key(0, XWA_UPDATE_KEY_BACKUP);
	accept_key(1, XWA_UPDATE_KEY_DEVELOPMENT);
	accept_key(1, XWA_UPDATE_KEY_STABLE);
	accept_key(1, XWA_UPDATE_KEY_BACKUP);
	/* A build made to test an update accepts its test key for both feeds. */
	accept_key(0, OPENXWA_UPDATE_TEST_KEY);
	accept_key(1, OPENXWA_UPDATE_TEST_KEY);
	/* Without a key for its own feed, the build can't read any update. */
	if (s.key_count[channel_index(k_channel)] == 0) {
		return;
	}
	snprintf(s.feed_url, sizeof s.feed_url, "%s", launch->update_feed[0] ? launch->update_feed : FEED_URL);
	if (s.feed_url[strlen(s.feed_url) - 1] != '/') {
		strcat(s.feed_url, "/");
	}
	for (int i = 0; i < 2; i++) {
		s.channels[i] = (AeronUpdateChannel) { names[i], s.keys[i], s.key_count[i] };
	}
	s.config.feed_url = s.feed_url;
	snprintf(s.config.build.channel, sizeof s.config.build.channel, "%s", k_channel);
	s.config.build.number = k_build;
	snprintf(s.config.build.version, sizeof s.config.build.version, "%s", OPENXWA_VERSION);
	s.config.build.config_version = XWA_CONFIG_VERSION;
	s.config.channels = s.channels;
	s.config.channel_count = 2;
	/* When Aeron_Init installs a build, it starts OpenXWA again with the
	   same options. */
	if (XwaLaunchOptions_RelaunchArgs(launch, 0, &s.args, error, sizeof error)) {
		s.config.args = s.args.args;
		s.config.arg_count = s.args.count;
	}
	config->update = &s.config;
	s.status.enabled = true;
}

/* ---- The settings file --------------------------------------------------- */

static bool copy_user_file(AeronVfs* vfs, const char* from, const char* to) {
	uint8_t* data = NULL;
	size_t size = 0;
	bool copied;

	if (!AeronVfs_ReadAll(vfs, AERON_VFS_ROOT_USER, from, 0, &data, &size)) {
		return false;
	}
	copied = AeronVfs_WriteAllAtomic(vfs, AERON_VFS_ROOT_USER, to, data, size) != 0;
	free(data);
	return copied;
}

/* Makes config.yaml a file that this build can read (see
 * XwaUpdate_PrepareSettings). */
static void prepare_config_file(AeronVfs* vfs) {
	AeronConfigFile* config = NULL;
	AeronConfigError error = { 0 };
	char copy[32];
	int64_t version;

	if (!AeronVfs_Exists(vfs, AERON_VFS_ROOT_USER, "config.yaml") ||
		!AeronConfigFile_LoadYamlEx(vfs, AERON_VFS_ROOT_USER, "config.yaml", &config, &error)) {
		return;
	}
	/* A file without a version is a version 1 file. */
	version = AeronConfigFile_GetInt(config, "version", 1);
	AeronConfigFile_Destroy(config);
	if (version < 1 || version == XWA_CONFIG_VERSION) {
		return;
	}
	snprintf(copy, sizeof copy, "config.v%lld.yaml", (long long)version);
	if (version < XWA_CONFIG_VERSION) {
		if (!copy_user_file(vfs, "config.yaml", copy)) {
			Aeron_LogWarn(LOG, "can't keep a copy of config.yaml as %s", copy);
		}
		return;
	}
	AeronVfs_Remove(vfs, AERON_VFS_ROOT_USER, copy);
	if (!AeronVfs_Rename(vfs, AERON_VFS_ROOT_USER, "config.yaml", copy)) {
		Aeron_LogWarn(LOG, "can't set aside config.yaml, which a newer OpenXWA wrote");
		return;
	}
	for (int older = XWA_CONFIG_VERSION; older >= 1; older--) {
		snprintf(copy, sizeof copy, "config.v%d.yaml", older);
		if (AeronVfs_Exists(vfs, AERON_VFS_ROOT_USER, copy) && copy_user_file(vfs, copy, "config.yaml")) {
			Aeron_LogInfo(LOG, "a newer OpenXWA wrote config.yaml, so the settings come from %s", copy);
			return;
		}
	}
	Aeron_LogInfo(LOG, "a newer OpenXWA wrote config.yaml, so the settings start from the defaults");
}

/* ---- The user's answer and the updater's own file ----------------------- */

static void load_answer(AeronVfs* vfs) {
	AeronConfigFile* config = NULL;
	AeronConfigError error = { 0 };
	const AeronConfigNode* node;

	if (!AeronVfs_Exists(vfs, AERON_VFS_ROOT_USER, "config.yaml") ||
		!AeronConfigFile_LoadYamlEx(vfs, AERON_VFS_ROOT_USER, "config.yaml", &config, &error)) {
		return;
	}
	node = AeronConfigFile_GetNode(config, "updates.check");
	if (node && AeronConfigNode_Type(node) == AERON_CONFIG_BOOL) {
		s.check_answered = true;
		s.check_at_startup = AeronConfigNode_Bool(node, 0) != 0;
	}
	AeronConfigFile_Destroy(config);
}

void XwaUpdate_PrepareSettings(AeronVfs* vfs) {
	if (!s.status.enabled) {
		return;
	}
	prepare_config_file(vfs);
	/* config.yaml is now the file that this build reads. */
	load_answer(vfs);
}

static void load_state(void) {
	AeronConfigFile* state = NULL;
	AeronConfigError error = { 0 };

	if (!AeronVfs_Exists(Aeron_GetVfs(), AERON_VFS_ROOT_USER, STATE_PATH) ||
		!AeronConfigFile_LoadYamlEx(Aeron_GetVfs(), AERON_VFS_ROOT_USER, STATE_PATH, &state, &error)) {
		return;
	}
	s.last_check = AeronConfigFile_GetInt(state, "last_check", 0);
	s.skipped_build = AeronConfigFile_GetInt(state, "skipped_build", 0);
	s.seen[0] = AeronConfigFile_GetInt(state, "seen.stable", 0);
	s.seen[1] = AeronConfigFile_GetInt(state, "seen.development", 0);
	AeronConfigFile_Destroy(state);
}

static void save_state(void) {
	AeronConfigFile* state = NULL;
	AeronConfigError error = { 0 };

	AeronVfs_CreateDirectory(Aeron_GetVfs(), AERON_VFS_ROOT_USER, "update");
	if (!AeronConfigFile_CreateMap(AERON_VFS_ROOT_USER, STATE_PATH, &state, &error) ||
		!AeronConfigFile_SetInt(state, "last_check", s.last_check, &error) ||
		!AeronConfigFile_SetInt(state, "skipped_build", s.skipped_build, &error) ||
		!AeronConfigFile_SetInt(state, "seen.stable", s.seen[0], &error) ||
		!AeronConfigFile_SetInt(state, "seen.development", s.seen[1], &error) ||
		!AeronConfigFile_SaveYaml(Aeron_GetVfs(), state, &error)) {
		Aeron_LogWarn(LOG, "can't save %s: %s", STATE_PATH, error.message);
	}
	AeronConfigFile_Destroy(state);
}

/* Reads which builds are staged and kept. It reads a file, so it runs only
 * when they can have changed. */
static void refresh_builds(void) {
	s.status.staged = AeronUpdate_Staged(&s.status.staged_build);
	s.status.has_previous = AeronUpdate_Previous(&s.status.previous);
}

/* ---- The thread --------------------------------------------------------- */

static int job_thread(void* user) {
	(void)user;
	if (s.job == JOB_STAGE) {
		s.result = AeronUpdate_Stage(&s.job_info, &s.progress);
	} else {
		s.result = AeronUpdate_Check(s.job_channel, &s.job_info, &s.progress);
	}
	Aeron_AtomicStore(&s.done, 1);
	return 0;
}

static void start_job(JobKind job, const char* channel, bool notice) {
	if (!s.status.enabled || s.thread) {
		return;
	}
	s.job = job;
	s.job_notice = notice;
	snprintf(s.job_channel, sizeof s.job_channel, "%s", channel);
	memset(&s.progress, 0, sizeof s.progress);
	s.done = 0;
	s.status.message[0] = '\0';
	s.status.download_by_hand = false;
	s.thread = Aeron_ThreadCreate("update", job_thread, NULL);
	if (!s.thread) {
		s.job = JOB_NONE;
		set_message(true, "OpenXWA couldn't start the check.");
		return;
	}
	s.status.job = job == JOB_STAGE ? XWA_UPDATE_DOWNLOADING : XWA_UPDATE_CHECKING;
}

/* Takes a feed that was read. Returns false for an old feed that a server
 * gave again. */
static bool accept_feed(const AeronUpdateInfo* info) {
	const int channel = channel_index(info->channel);
	if (info->build < s.seen[channel]) {
		Aeron_LogWarn(LOG, "the %s feed gives build %lld, older than build %lld that it gave before",
					  info->channel, (long long)info->build, (long long)s.seen[channel]);
		return false;
	}
	s.seen[channel] = info->build;
	return true;
}

static void finish_check(void) {
	const bool other = s.job == JOB_CHECK_OTHER;

	if (s.result == AERON_UPDATE_CANCELLED) {
		return;
	}
	if (s.result == AERON_UPDATE_FEED_TOO_NEW) {
		s.status.download_by_hand = true;
		set_message(false, "A new version is available. It must be downloaded by hand.");
		return;
	}
	if (s.result != AERON_UPDATE_OK) {
		set_message(true, "Couldn't check for updates.");
		return;
	}
	if (!other) {
		s.last_check = (int64_t)time(NULL);
	}
	const bool fresh = accept_feed(&s.job_info);
	save_state();
	if (other) {
		if (!fresh || !s.job_info.has_package) {
			set_message(true, "There is no build to switch to for this system.");
			return;
		}
		s.status.candidate = s.job_info;
		s.status.candidate_install = AeronUpdate_InstallStatus(&s.status.candidate);
		s.status.candidate_ready = true;
		return;
	}
	s.status.offered = false;
	if (!fresh || !s.job_info.has_package || s.job_info.build <= k_build) {
		set_message(false, "OpenXWA is up to date.");
		return;
	}
	if (s.status.staged && s.status.staged_build.number == s.job_info.build) {
		/* The tab already says that this build is ready to install. */
		return;
	}
	s.status.offered = true;
	s.status.info = s.job_info;
	s.status.install = AeronUpdate_InstallStatus(&s.status.info);
	Aeron_LogInfo(LOG, "%s (build %lld) is available", s.status.info.version, (long long)s.status.info.build);
	if (s.status.info.build != s.skipped_build) {
		XwaPort_SetUpdateAvailable(1);
		/* The tab shows the build after a check that the player asked for
		   there, so that check needs no notice. */
		s.notice_due = s.job_notice;
	}
}

static void finish_stage(void) {
	switch (s.result) {
		case AERON_UPDATE_OK:
			s.status.offered = false;
			break;
		case AERON_UPDATE_CANCELLED:
			break;
		case AERON_UPDATE_PACKAGE_GONE:
			s.status.offered = false;
			set_message(true, "A newer build was published. Check again.");
			break;
		case AERON_UPDATE_PACKAGE_DAMAGED:
			set_message(true, "The download is damaged. Try again.");
			break;
		case AERON_UPDATE_NO_MEMORY:
			set_message(true, "There isn't enough memory to unpack the update.");
			break;
		case AERON_UPDATE_WRITE_FAILED:
			set_message(true, "OpenXWA couldn't write the update. Check the free space on the drive.");
			break;
		case AERON_UPDATE_BUSY:
			set_message(true, "Another copy of OpenXWA is updating.");
			break;
		case AERON_UPDATE_CANT_INSTALL:
			s.status.install = AeronUpdate_InstallStatus(&s.status.info);
			break;
		default:
			set_message(true, "The download failed. Try again.");
			break;
	}
	refresh_builds();
	if (s.status.staged) {
		XwaPort_SetUpdateAvailable(0);
	}
}

/* ---- Called by main ------------------------------------------------------ */

void XwaUpdate_Start(bool check) {
	s.started_us = Aeron_NowUs();
	if (!s.status.enabled) {
		return;
	}
	load_state();
	refresh_builds();
	/* Only the time of the last check is kept, not the build that it found.
	   So when a newer build is known, the check runs at each start: without
	   it, a player who starts the game again soon wouldn't see the update. */
	const bool newer_known = s.seen[channel_index(k_channel)] > k_build;
	/* A last check in the future was saved while the computer's clock was
	   wrong. It counts as old, or no check would run until that time. */
	const int64_t now = (int64_t)time(NULL);
	const bool check_is_old = now < s.last_check || now - s.last_check > CHECK_INTERVAL_SECONDS;
	if (check && s.check_at_startup && (newer_known || check_is_old)) {
		start_job(JOB_CHECK, k_channel, true);
	}
}

void XwaUpdate_Frame(void) {
	if (!s.status.enabled) {
		return;
	}
	if (!s.confirmed && Aeron_NowUs() - s.started_us > CONFIRM_AFTER_US) {
		AeronUpdate_Confirm();
		s.confirmed = true;
	}
	if (!s.thread) {
		return;
	}
	if (s.job == JOB_STAGE && s.progress.total > 0) {
		/* The download is most of the wait, so the short steps after it show
		   a full meter. */
		s.status.progress = s.progress.phase == AERON_UPDATE_PHASE_DOWNLOAD
								? (float)s.progress.done / (float)s.progress.total
								: 1.0f;
	}
	if (!Aeron_AtomicLoad(&s.done)) {
		return;
	}
	Aeron_ThreadJoin(s.thread);
	s.thread = NULL;
	s.status.job = XWA_UPDATE_IDLE;
	s.status.progress = 0.0f;
	if (s.job == JOB_STAGE) {
		finish_stage();
	} else {
		finish_check();
	}
	s.job = JOB_NONE;
}

void XwaUpdate_Shutdown(bool clean_quit) {
	if (s.thread) {
		s.progress.cancel = 1;
		Aeron_ThreadJoin(s.thread);
		s.thread = NULL;
	}
	if (s.status.enabled && clean_quit && !s.confirmed) {
		AeronUpdate_Confirm();
	}
	s.status.enabled = false;
}

/* ---- Called by the tab and the notices ----------------------------------- */

const XwaUpdateStatus* XwaUpdate_Status(void) { return &s.status; }

const char* XwaUpdate_VersionLine(void) { return s.version_line; }

const char* XwaUpdate_OtherChannel(void) {
	return strcmp(k_channel, "stable") == 0 ? "development" : "stable";
}

bool XwaUpdate_CheckAnswered(void) { return s.check_answered; }

bool XwaUpdate_CheckAtStartup(void) { return s.check_at_startup; }

void XwaUpdate_SetCheckAtStartup(bool check) {
	char error[512];
	s.check_answered = true;
	s.check_at_startup = check;
	if (!XwaHostConfig_SaveSwitch(Aeron_GetVfs(), "updates.check", check, error, sizeof error)) {
		Aeron_LogWarn(LOG, "%s", error);
	}
}

bool XwaUpdate_TakeNotice(void) {
	const bool due = s.notice_due;
	s.notice_due = false;
	return due;
}

void XwaUpdate_CheckNow(bool notice) { start_job(JOB_CHECK, k_channel, notice); }

void XwaUpdate_CheckOtherChannel(void) {
	s.status.candidate_ready = false;
	start_job(JOB_CHECK_OTHER, XwaUpdate_OtherChannel(), false);
}

void XwaUpdate_DropCandidate(void) { s.status.candidate_ready = false; }

void XwaUpdate_Download(bool candidate) {
	if (s.thread) {
		return;
	}
	if (candidate) {
		/* The tab then shows the other channel's build as the one that
		   downloads. */
		s.status.info = s.status.candidate;
		s.status.install = s.status.candidate_install;
		s.status.offered = true;
		s.status.candidate_ready = false;
	}
	if (!s.status.offered || s.status.install != AERON_UPDATE_INSTALL_OK) {
		return;
	}
	s.job_info = s.status.info;
	start_job(JOB_STAGE, s.status.info.channel, false);
}

void XwaUpdate_Cancel(void) {
	if (s.thread) {
		s.progress.cancel = 1;
	}
}

void XwaUpdate_SkipOffered(void) {
	if (s.status.offered) {
		s.skipped_build = s.status.info.build;
		save_state();
		XwaPort_SetUpdateAvailable(0);
	}
}

void XwaUpdate_GoBack(void) {
	if (!s.status.enabled || s.thread) {
		return;
	}
	const AeronUpdateResult result = AeronUpdate_StagePrevious();
	if (result == AERON_UPDATE_OK) {
		/* The player left this build, so a check doesn't offer it again by
		   itself. */
		s.skipped_build = k_build;
		save_state();
		s.status.offered = false;
		s.status.message[0] = '\0';
	} else {
		set_message(true, result == AERON_UPDATE_BUSY ? "Another copy of OpenXWA is updating."
													  : "OpenXWA couldn't go back to the previous build.");
	}
	refresh_builds();
}
