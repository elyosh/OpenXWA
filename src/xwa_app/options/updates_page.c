#include "options/updates_page.h"

#include "aeron/aeron.h"
#include "install_paths.h"
#include "options/mods_page.h"
#include "options/options_window.h"
#include "update.h"
#include "xwa_runtime/runtime/port.h"

#include <stdio.h>
#include <string.h>

#define DOWNLOAD_PAGE "https://github.com/elyosh/OpenXWA/releases"
/* What the check sends, for the player who decides whether to allow it. */
#define CHECK_PRIVACY                                                                                        \
	"The check downloads a small file from aeron.totallyopen.org and github.com. It sends nothing about "    \
	"you or your computer, but these servers see your IP address."

static struct {
	int back_open;
	int switch_open;
	bool asked;
} g_page;

static const char* channel_title(const char* channel) {
	return strcmp(channel, "stable") == 0 ? "Stable Releases" : "Development Builds";
}

/* Why this computer can't install the build, or NULL when it can. */
static const char* install_problem(AeronUpdateInstallStatus status, const AeronUpdateInfo* info, char* text,
								   size_t capacity) {
	switch (status) {
		case AERON_UPDATE_INSTALL_OK:
			return NULL;
		case AERON_UPDATE_INSTALL_CANT_WRITE:
			return "OpenXWA can't write to its folder. Move it to a folder you own, or download the new "
				   "version.";
		case AERON_UPDATE_INSTALL_NOT_MOVED:
			return "Move OpenXWA to the Applications folder, then start it again.";
		case AERON_UPDATE_INSTALL_SYSTEM_TOO_OLD:
#if defined(_WIN32)
			snprintf(text, capacity, "OpenXWA %s needs Windows %s or later.", info->version,
					 info->package.min_os);
#elif defined(__APPLE__)
			snprintf(text, capacity, "OpenXWA %s needs macOS %s or later.", info->version,
					 info->package.min_os);
#else
			snprintf(text, capacity, "OpenXWA %s needs glibc %s or later.", info->version,
					 info->package.min_os);
#endif
			return text;
		case AERON_UPDATE_INSTALL_UPDATER_TOO_OLD:
			return "This version must be downloaded by hand.";
		default:
			return "This copy of OpenXWA doesn't update itself.";
	}
}

static void download_page_button(AeronUiContext* ui) {
	AeronUi_BeginColumns(ui, 4, NULL);
	if (AeronUi_Button(ui, "Download Page"))
		Aeron_OpenUrl(DOWNLOAD_PAGE);
	AeronUi_EndColumns(ui);
}

/* The build that a check found, or the one that downloads. */
static void draw_offer(AeronUiContext* ui, const XwaUpdateStatus* status) {
	const AeronUpdateInfo* info = &status->info;
	char text[256];

	snprintf(text, sizeof text, "OpenXWA %s Is Available", info->version);
	AeronUi_Header(ui, text);
	for (int i = 0; i < info->note_count; i++) {
		snprintf(text, sizeof text, "- %s", info->notes[i]);
		AeronUi_Help(ui, text);
	}
	const char* problem = install_problem(status->install, info, text, sizeof text);
	if (problem) {
		AeronUi_Error(ui, problem);
	} else if (status->job == XWA_UPDATE_DOWNLOADING) {
		AeronUi_PercentageMeter(ui, "Downloading", status->progress);
	}
	AeronUi_BeginColumns(ui, 4, NULL);
	if (problem) {
		if (AeronUi_Button(ui, "Download Page"))
			Aeron_OpenUrl(DOWNLOAD_PAGE);
	} else if (status->job == XWA_UPDATE_DOWNLOADING) {
		if (AeronUi_Button(ui, "Cancel"))
			XwaUpdate_Cancel();
	} else if (AeronUi_ButtonEnabled(ui, "Update", status->job == XWA_UPDATE_IDLE)) {
		XwaUpdate_Download(false);
	}
	AeronUi_NextColumn(ui);
	if (info->notes_url[0] && AeronUi_Button(ui, "Release Notes"))
		Aeron_OpenUrl(info->notes_url);
	AeronUi_EndColumns(ui);
}

void XwaUpdatesPage_Draw(AeronUiContext* ui, const AeronInputSnapshot* input) {
	const XwaUpdateStatus* status = XwaUpdate_Status();
	const bool idle = status->job == XWA_UPDATE_IDLE;
	char text[256];

	(void)input;
	if (!AeronUi_BeginScroll(ui, "Update settings", XwaOptionsWindow_ScrollHeight()))
		return;
	AeronUi_Label(ui, XwaUpdate_VersionLine());
	if (!status->enabled) {
		AeronUi_Help(ui, "This copy of OpenXWA doesn't update itself.");
		download_page_button(ui);
		AeronUi_EndScroll(ui);
		return;
	}

	int check = XwaUpdate_CheckAtStartup();
	if (AeronUi_Toggle(ui, "Check for Updates at Startup", &check))
		XwaUpdate_SetCheckAtStartup(check != 0);
	AeronUi_Help(ui, CHECK_PRIVACY);
	AeronUi_BeginColumns(ui, 4, NULL);
	if (AeronUi_ButtonEnabled(ui, "Check Now", idle))
		XwaUpdate_CheckNow(false);
	AeronUi_EndColumns(ui);
	if (status->job == XWA_UPDATE_CHECKING)
		AeronUi_Help(ui, "Checking...");
	else if (status->message[0] && status->message_is_error)
		AeronUi_Error(ui, status->message);
	else if (status->message[0])
		AeronUi_Help(ui, status->message);
	if (status->download_by_hand)
		download_page_button(ui);

	if (status->offered)
		draw_offer(ui, status);

	if (status->staged) {
		AeronUi_Header(ui, "Ready to Install");
		snprintf(text, sizeof text, "OpenXWA %s is ready. It will be installed when you quit the game.",
				 status->staged_build.version);
		AeronUi_Help(ui, text);
		XwaModsPage_RestartButton();
	}

	AeronUi_Header(ui, "Other Versions");
	AeronUi_BeginColumns(ui, 2, NULL);
	if (status->has_previous) {
		snprintf(text, sizeof text, "Go Back to %s...", status->previous.version);
		if (AeronUi_ButtonEnabled(ui, text, idle))
			g_page.back_open = 1;
		AeronUi_NextColumn(ui);
	}
	snprintf(text, sizeof text, "Switch to %s...", channel_title(XwaUpdate_OtherChannel()));
	if (AeronUi_ButtonEnabled(ui, text, idle))
		XwaUpdate_CheckOtherChannel();
	AeronUi_EndColumns(ui);
	/* The feed of the other channel was read, so the player can confirm. */
	if (status->candidate_ready && !g_page.switch_open)
		g_page.switch_open = 1;
	AeronUi_EndScroll(ui);
}

/* What the player loses by installing an older build. */
static void draw_older_build_warnings(AeronUiContext* ui, int config_version) {
	AeronUi_Help(ui, "It is an older version. A mod that this version imported shows as Too New there, and "
					 "must be imported again.");
	if (config_version > 0 && config_version < XWA_CONFIG_VERSION)
		AeronUi_Help(ui, "The settings that you changed since that version are lost.");
}

void XwaUpdatesPage_DrawModals(AeronUiContext* ui) {
	const XwaUpdateStatus* status = XwaUpdate_Status();
	const AeronUiWindowDesc desc = { .width_ref = 900.0f, .centered = 1 };
	char text[256];

	if (g_page.back_open && AeronUi_BeginModal(ui, "Go Back", &g_page.back_open, &desc)) {
		snprintf(text, sizeof text, "This installs OpenXWA %s again when you quit OpenXWA.",
				 status->previous.version);
		AeronUi_Help(ui, text);
		if (status->previous.number < status->build)
			draw_older_build_warnings(ui, status->previous.config_version);
		AeronUi_Spacer(ui, 12.0f);
		AeronUi_BeginColumns(ui, 2, NULL);
		if (AeronUi_Button(ui, "Cancel"))
			g_page.back_open = 0;
		AeronUi_NextColumn(ui);
		if (AeronUi_ButtonEnabled(ui, "Go Back", status->has_previous && status->job == XWA_UPDATE_IDLE)) {
			g_page.back_open = 0;
			XwaUpdate_GoBack();
		}
		AeronUi_EndColumns(ui);
		AeronUi_EndModal(ui);
	}

	if (g_page.switch_open && !status->candidate_ready) {
		g_page.switch_open = 0;
	} else if (g_page.switch_open) {
		const AeronUpdateInfo* info = &status->candidate;
		snprintf(text, sizeof text, "Switch to %s", channel_title(info->channel));
		if (AeronUi_BeginModal(ui, text, &g_page.switch_open, &desc)) {
			snprintf(text, sizeof text,
					 "This downloads OpenXWA %s and installs it when you quit OpenXWA. OpenXWA then "
					 "follows the %s.",
					 info->version,
					 strcmp(info->channel, "stable") == 0 ? "stable releases" : "development builds");
			AeronUi_Help(ui, text);
			if (strcmp(info->channel, "development") == 0)
				AeronUi_Help(ui, "Development builds change after every commit and may have new bugs.");
			if (info->build < status->build)
				draw_older_build_warnings(ui, info->package.config_version);
			const char* problem = install_problem(status->candidate_install, info, text, sizeof text);
			if (problem)
				AeronUi_Error(ui, problem);
			AeronUi_Spacer(ui, 12.0f);
			AeronUi_BeginColumns(ui, 2, NULL);
			if (AeronUi_Button(ui, "Cancel"))
				g_page.switch_open = 0;
			AeronUi_NextColumn(ui);
			if (AeronUi_ButtonEnabled(ui, "Switch", !problem && status->job == XWA_UPDATE_IDLE)) {
				g_page.switch_open = 0;
				XwaUpdate_Download(true);
			}
			AeronUi_EndColumns(ui);
			AeronUi_EndModal(ui);
		}
		/* Cancel, Escape and the modal's close box all drop the build. */
		if (!g_page.switch_open && status->candidate_ready)
			XwaUpdate_DropCandidate();
	}
}

/* ---- Notices ------------------------------------------------------------- */

static void answer_check(int button) {
	XwaUpdate_SetCheckAtStartup(button == 0);
	if (button == 0)
		XwaUpdate_CheckNow(true);
}

static void answer_offer(int button) {
	if (button == 0)
		XwaOptionsWindow_ShowUpdates();
	else if (button == 2)
		XwaUpdate_SkipOffered();
}

void XwaUpdatesPage_Frame(void) {
	const XwaUpdateStatus* status = XwaUpdate_Status();
	static bool offer_waits;

	if (!status->enabled)
		return;
	if (!g_page.asked && !XwaUpdate_CheckAnswered()) {
		static const char* const buttons[] = { "Check for Updates", "Don't Check" };
		XwaOptionsWindow_ShowChoiceNotice(
			"Check for Updates?",
			"OpenXWA can check for a new version each time it starts.\n\n" CHECK_PRIVACY
			"\n\nYou can change this later in OpenXWA Options, on the Updates tab.",
			buttons, 2, answer_check);
	}
	g_page.asked = true;

	offer_waits = offer_waits || XwaUpdate_TakeNotice();
	/* The notice waits for the end of a mission or of a network game. */
	if (offer_waits && status->offered && !XwaPort_InFlight() && !XwaPort_InNetworkSession() &&
		!XwaOptionsWindow_Open()) {
		static const char* const buttons[] = { "Update", "Later", "Skip This Version" };
		char title[96];
		char text[512] = "";
		const AeronUpdateInfo* info = &status->info;

		offer_waits = false;
		snprintf(title, sizeof title, "OpenXWA %s Is Available", info->version);
		for (int i = 0; i < info->note_count && i < 3; i++) {
			const size_t used = strlen(text);
			snprintf(text + used, sizeof text - used, "%s- %s", i ? "\n" : "", info->notes[i]);
		}
		if (!text[0])
			snprintf(text, sizeof text, "You can install it from OpenXWA Options, on the Updates tab.");
		XwaOptionsWindow_ShowChoiceNotice(title, text, buttons, 3, answer_offer);
	}
}
