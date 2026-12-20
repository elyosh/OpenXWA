#ifndef XWA_APP_UPDATE_H
#define XWA_APP_UPDATE_H

/*
 * How OpenXWA updates itself, with aeron's updater (aeron/update.h).
 *
 * A build that follows a channel reads the channel's feed, downloads the
 * build that the feed offers and stages it. Aeron installs the staged build
 * when OpenXWA quits. A build without a channel only shows its version.
 *
 * This file holds what the Updates tab and the notices show
 * (options/updates_page.c). The feed check and the download run on a
 * thread. Every function here is called from the main thread.
 */

#include "aeron/aeron.h"
#include "aeron/update.h"
#include "setup.h"

#include <stdbool.h>
#include <stdint.h>

typedef enum XwaUpdateJob {
	XWA_UPDATE_IDLE,
	XWA_UPDATE_CHECKING,
	XWA_UPDATE_DOWNLOADING,
} XwaUpdateJob;

typedef struct XwaUpdateStatus {
	/* The build follows a channel, so it can check for updates. */
	bool enabled;
	/* The number of the build that runs. A newer build has a higher
	   number. */
	int64_t build;
	XwaUpdateJob job;
	/* How far the download is, from 0 to 1. */
	float progress;
	/* The result of the last check or download, or "". */
	char message[160];
	bool message_is_error;
	/* The new build can't be read by this build's updater, so the player
	   downloads it by hand. */
	bool download_by_hand;
	/* `info` describes a newer build of this build's channel. */
	bool offered;
	AeronUpdateInfo info;
	/* Whether this computer can install `info`. */
	AeronUpdateInstallStatus install;
	/* The player asked for the other channel, and `candidate` is its build.
	   It waits for the player's confirmation. */
	bool candidate_ready;
	AeronUpdateInfo candidate;
	AeronUpdateInstallStatus candidate_install;
	/* A build is staged, and is installed when OpenXWA quits. */
	bool staged;
	AeronUpdateBuild staged_build;
	/* The build that was installed before this one is kept, and the player
	   can go back to it. */
	bool has_previous;
	AeronUpdateBuild previous;
} XwaUpdateStatus;

/* Call before Aeron_Init. It sets config->update when the build follows a
 * channel. */
void XwaUpdate_Configure(const XwaLaunchOptions* launch, AeronConfig* config);
/* Call after Aeron_Init has made the VFS and before the game reads
 * config.yaml. A build refuses a config.yaml that a newer build wrote. So a
 * build that is about to raise the file's version keeps a copy first, as
 * config.v<version>.yaml. A build that finds a newer file sets it aside and
 * takes the newest copy that it can read. Without a copy, the game starts
 * with its default settings.
 *
 * It then reads the player's answer about the check at startup, so the setup
 * dialog can ask a player who hasn't answered (XwaUpdate_CheckAnswered). */
void XwaUpdate_PrepareSettings(AeronVfs* vfs);
/* Call once the game has started. With `check`, it checks for an update
 * when the player allowed it and the last check is more than one hour
 * old. */
void XwaUpdate_Start(bool check);
/* Call each frame. It takes the results of the thread, and confirms a new
 * build once it has run for 30 seconds. */
void XwaUpdate_Frame(void);
/* Stops a check or a download. `clean_quit` confirms a new build that ran
 * for less than 30 seconds. */
void XwaUpdate_Shutdown(bool clean_quit);

const XwaUpdateStatus* XwaUpdate_Status(void);
/* The line that names this build, such as
 * "OpenXWA 0.0.18 (build 1490, stable)". */
const char* XwaUpdate_VersionLine(void);
/* The channel that the Switch button offers: "development" for a stable
 * build, and "stable" for a development build. */
const char* XwaUpdate_OtherChannel(void);

/* What the check at startup sends, for the player who decides whether to
 * allow it. */
#define XWA_UPDATE_CHECK_PRIVACY                                                                             \
	"The check downloads a small file from aeron.totallyopen.org and github.com. It sends nothing about "    \
	"you or your computer, but these servers see your IP address."

/* Whether the player has answered the question about the check at startup,
 * and the answer. Both are known once XwaUpdate_PrepareSettings has run. */
bool XwaUpdate_CheckAnswered(void);
bool XwaUpdate_CheckAtStartup(void);
/* Saves the answer. */
void XwaUpdate_SetCheckAtStartup(bool check);

/* Whether a check found a build that a notice must tell the player about.
 * It is true once for each such check. */
bool XwaUpdate_TakeNotice(void);

/* Checks now, whatever the setting. With `notice`, a notice tells the player
 * about a new build. The Updates tab shows the result itself and passes false. */
void XwaUpdate_CheckNow(bool notice);
/* Reads the feed of the other channel. `candidate_ready` follows. */
void XwaUpdate_CheckOtherChannel(void);
void XwaUpdate_DropCandidate(void);
/* Downloads and stages the offered build, or the other channel's build. */
void XwaUpdate_Download(bool candidate);
/* Stops a check or a download. */
void XwaUpdate_Cancel(void);
/* Doesn't tell the player about the offered build again. Check Now still
 * shows it. */
void XwaUpdate_SkipOffered(void);
/* Stages the previous build. */
void XwaUpdate_GoBack(void);

#endif
