#include "options/options_window.h"

#include "options/audio_page.h"
#include "options/controller_page.h"
#include "options/keyboard_page.h"
#include "options/mods_page.h"
#include "options/mouse_page.h"
#include "options/telemetry_page.h"
#include "options/updates_page.h"
#include "options/video_page.h"
#include "options/vr_tracking_page.h"
#include "xwa_runtime/config/modern_audio_options.h"
#include "xwa_runtime/config/modern_input_options.h"
#include "xwa_runtime/config/modern_video_options.h"
#include "xwa_runtime/config/option_section.h"
#include "xwa_runtime/input/capture.h"
#include "xwa_runtime/input/controller_mapping.h"
#include "xwa_runtime/runtime/port.h"
#include <stdio.h>
#include <string.h>

typedef void (*XwaOptionsPageFn)(AeronUiContext* ui, const AeronInputSnapshot* input);

enum {
	OPTIONS_PAGE_VIDEO,
	OPTIONS_PAGE_AUDIO,
	OPTIONS_PAGE_CONTROLLER,
	OPTIONS_PAGE_KEYBOARD,
	OPTIONS_PAGE_MOUSE,
	OPTIONS_PAGE_VR_TRACKING,
	OPTIONS_PAGE_TELEMETRY,
	OPTIONS_PAGE_MODS,
	OPTIONS_PAGE_UPDATES,
	OPTIONS_PAGE_COUNT
};

/* A message for the player in a small window, with an OK button or with
 * buttons that the player chooses from. */
typedef struct XwaOptionsNotice {
	char title[96];
	char text[640];
	const char* buttons[3];
	int button_count;
	void (*on_button)(int button);
} XwaOptionsNotice;

enum { OPTIONS_NOTICE_MAX = 4 };

static struct {
	AeronUiContext* ui;
	XwaOptionsPageFn pages[OPTIONS_PAGE_COUNT];
	bool open, close_requested, close_forced, captures_controller, ready;
	/* The notices that wait for the player. The first one is shown. */
	XwaOptionsNotice notices[OPTIONS_NOTICE_MAX];
	int notice_count;
	int page;
	char error[1024];
	XwaControllerSettings controller;
	XwaKeyboardSettings keyboard;
	XwaTelemetryPage telemetry;
} g_window;

static void XwaOptionsWindow_DrawController(AeronUiContext* ui, const AeronInputSnapshot* input) {
	XwaControllerSettings_Draw(&g_window.controller, ui, input);
}

static void XwaOptionsWindow_DrawKeyboard(AeronUiContext* ui, const AeronInputSnapshot* input) {
	(void)input;
	XwaKeyboardSettings_Draw(&g_window.keyboard, ui);
}

static void XwaOptionsWindow_DrawMods(AeronUiContext* ui, const AeronInputSnapshot* input) {
	(void)ui;
	(void)input;
	XwaModsPage_Draw();
}

static void XwaOptionsWindow_DrawTelemetry(AeronUiContext* ui, const AeronInputSnapshot* input) {
	(void)input;
	XwaTelemetryPage_Draw(&g_window.telemetry, ui);
}

bool XwaOptionsWindow_Init(XwaAppUi* ui, XwaTelemetryOptions* telemetry, char* error, size_t capacity) {
	memset(&g_window, 0, sizeof g_window);
	g_window.ui = XwaAppUi_Context(ui);
	g_window.pages[OPTIONS_PAGE_VIDEO] = XwaVideoPage_Draw;
	g_window.pages[OPTIONS_PAGE_AUDIO] = XwaAudioPage_Draw;
	g_window.pages[OPTIONS_PAGE_CONTROLLER] = XwaOptionsWindow_DrawController;
	g_window.pages[OPTIONS_PAGE_KEYBOARD] = XwaOptionsWindow_DrawKeyboard;
	g_window.pages[OPTIONS_PAGE_MOUSE] = XwaMousePage_Draw;
	g_window.pages[OPTIONS_PAGE_VR_TRACKING] = XwaVrTrackingPage_Draw;
	g_window.pages[OPTIONS_PAGE_TELEMETRY] = XwaOptionsWindow_DrawTelemetry;
	g_window.pages[OPTIONS_PAGE_MODS] = XwaOptionsWindow_DrawMods;
	g_window.pages[OPTIONS_PAGE_UPDATES] = XwaUpdatesPage_Draw;
	XwaTelemetryPage_Open(&g_window.telemetry, telemetry);
	g_window.ready = g_window.ui != NULL;
	if (!g_window.ready && error && capacity)
		snprintf(error, capacity, "the options window has no UI context");
	return g_window.ready;
}

/* Saves the options that apply at once: the mouse, video and audio options
   and the camera and HUD switches. */
static bool XwaOptionsWindow_FlushApplied(char* error, size_t capacity) {
	if (!XwaModernInputOptions_FlushWithError(error, capacity) ||
		!XwaModernVideoOptions_FlushWithError(error, capacity) ||
		!XwaModernAudioOptions_FlushWithError(error, capacity))
		return false;
	if (!XwaOptionSection_FlushAll()) {
		snprintf(error, capacity, "Could not save the camera and HUD switches. See the log for details.");
		return false;
	}
	if (g_window.open && !XwaTelemetryPage_Flush(&g_window.telemetry, error, capacity))
		return false;
	return true;
}

float XwaOptionsWindow_ScrollHeight(void) {
	const AeronUiTheme* theme = AeronUi_GetTheme(g_window.ui);
	/* Leaves room below the scroll area for the tab's bottom edge, the
	   separator, the Close button and the gaps between them. */
	float footer = 4.0f + 9.0f + theme->row_height + 3.0f * theme->item_spacing;
	const char* busy = XwaModsPage_BusyMessage();
	if (g_window.error[0])
		footer += AeronUi_MeasureHelpHeight(g_window.ui, g_window.error, 0.0f) + theme->item_spacing;
	if (busy)
		footer += AeronUi_MeasureHelpHeight(g_window.ui, busy, 0.0f) + theme->item_spacing;
	float height = AeronUi_AvailableHeight(g_window.ui) - footer;
	return height > 0.0f ? height : 1.0f;
}

void XwaOptionsWindow_FlushForExit(void) {
	if (!g_window.ready)
		return;
	char error[1024];
	if (g_window.open) {
		if (!XwaKeyboardSettings_Commit(&g_window.keyboard, error, sizeof error))
			Aeron_LogError("xwa.options", "%s", error);
		if (!XwaControllerSettings_Commit(&g_window.controller, error, sizeof error))
			Aeron_LogError("xwa.options", "%s", error);
	}
	if (!XwaOptionsWindow_FlushApplied(error, sizeof error))
		Aeron_LogError("xwa.options", "%s", error);
}

void XwaOptionsWindow_Shutdown(void) {
	XwaModsPage_Shutdown();
	XwaKeyboardSettings_CancelCapture(&g_window.keyboard, g_window.ui);
	if (g_window.ui)
		AeronUi_CancelControllerCapture(g_window.ui);
	if (g_window.open)
		XwaPort_SetOptionsWindowOpen(0);
	memset(&g_window, 0, sizeof g_window);
}

bool XwaOptionsWindow_Open(void) { return g_window.open; }

bool XwaOptionsWindow_CapturesKeyboard(void) {
	return g_window.open && AeronUi_KeyboardCaptureActive(g_window.ui);
}

bool XwaOptionsWindow_EditsText(void) { return g_window.open && AeronUi_TextEditActive(g_window.ui); }

bool XwaOptionsWindow_CapturesController(void) { return g_window.open && g_window.captures_controller; }

void XwaOptionsWindow_Show(void) {
	if (g_window.ui && !g_window.open) {
		static XwaModernInputOptions options;
		XwaModernInputOptions_Get(&options);
		g_window.open = true;
		XwaControllerSettings_Open(&g_window.controller, &options);
		XwaKeyboardSettings_Open(&g_window.keyboard, &options);
		XwaTelemetryPage_Open(&g_window.telemetry, g_window.telemetry.applied);
		g_window.error[0] = 0;
		XwaInput_SetCaptured(true);
		XwaPort_SetOptionsWindowOpen(1);
		Aeron_SetHostCursorVisible(1);
		if (g_window.page == OPTIONS_PAGE_MODS)
			XwaModsPage_Open();
	}
}

/* The window stays open while the Mods tab imports or deletes a mod. */
void XwaOptionsWindow_RequestClose(void) {
	if (g_window.open && !XwaModsPage_Busy())
		g_window.close_requested = true;
}

bool XwaOptionsWindow_CloseRequested(void) { return g_window.close_requested; }

void XwaOptionsWindow_CompleteClose(void) {
	XwaKeyboardSettings_CancelCapture(&g_window.keyboard, g_window.ui);
	XwaControllerSettings_CancelCapture(&g_window.controller, g_window.ui);
	AeronUi_CancelControllerCapture(g_window.ui);
	g_window.open = g_window.close_requested = g_window.close_forced = g_window.captures_controller = false;
	XwaPort_SetOptionsWindowOpen(g_window.notice_count > 0);
}

void XwaOptionsWindow_ReportError(const char* error) {
	snprintf(g_window.error, sizeof g_window.error, "%s", error);
	g_window.close_requested = false;
}

/* Adds a notice and returns it, or NULL when there is no room for it. */
static XwaOptionsNotice* XwaOptionsWindow_AddNotice(const char* title) {
	if (!g_window.ui || g_window.notice_count >= OPTIONS_NOTICE_MAX)
		return NULL;
	XwaOptionsNotice* notice = &g_window.notices[g_window.notice_count++];
	memset(notice, 0, sizeof *notice);
	snprintf(notice->title, sizeof notice->title, "%s", title);
	notice->buttons[0] = "OK";
	notice->button_count = 1;
	XwaInput_SetCaptured(true);
	/* The game cursor is hidden as for the window. */
	XwaPort_SetOptionsWindowOpen(1);
	Aeron_SetHostCursorVisible(1);
	return notice;
}

void XwaOptionsWindow_ShowControllerResetNotice(void) {
	XwaOptionsNotice* notice = XwaOptionsWindow_AddNotice("Controller Settings Reset");
	if (notice)
		snprintf(notice->text, sizeof notice->text,
				 "Controller support was improved, and your controller settings were reset. Gamepads "
				 "work right away with the default controls. To use a joystick, set it up again in "
				 "OpenXWA Options.");
}

void XwaOptionsWindow_ShowVrStartNotice(const char* reason) {
	XwaOptionsNotice* notice = XwaOptionsWindow_AddNotice("VR Could Not Start");
	if (notice)
		snprintf(notice->text, sizeof notice->text, "VR could not start: %s.", reason);
}

void XwaOptionsWindow_ShowChoiceNotice(const char* title, const char* text, const char* const* buttons,
									   int count, void (*on_button)(int button)) {
	XwaOptionsNotice* notice = XwaOptionsWindow_AddNotice(title);
	if (!notice)
		return;
	snprintf(notice->text, sizeof notice->text, "%s", text);
	notice->button_count = count < 3 ? count : 3;
	for (int i = 0; i < notice->button_count; i++)
		notice->buttons[i] = buttons[i];
	notice->on_button = on_button;
}

void XwaOptionsWindow_ShowUpdates(void) {
	g_window.page = OPTIONS_PAGE_UPDATES;
	XwaOptionsWindow_Show();
}

void XwaOptionsWindow_ShowMods(void) {
	g_window.page = OPTIONS_PAGE_MODS;
	XwaOptionsWindow_Show();
}

/* Closes the notice that is shown. The next one shows in its place. */
static void XwaOptionsWindow_CloseNotice(void) {
	if (g_window.notice_count <= 0)
		return;
	g_window.notice_count--;
	memmove(&g_window.notices[0], &g_window.notices[1],
			(size_t)g_window.notice_count * sizeof g_window.notices[0]);
	if (!g_window.notice_count && !g_window.open)
		XwaPort_SetOptionsWindowOpen(0);
}

static void XwaOptionsWindow_DrawNotice(const AeronInputSnapshot* input, float seconds) {
	const XwaOptionsNotice* notice = &g_window.notices[0];
	void (*const on_button)(int button) = notice->on_button;
	int pressed = -1;
	AeronUi_BeginFrame(g_window.ui, &(AeronUiFrameDesc) { .input = input, .dt_seconds = seconds });
	if (AeronUi_BeginWindow(g_window.ui, notice->title,
							&(AeronUiWindowDesc) { .width_ref = 720, .centered = 1 })) {
		AeronUi_Help(g_window.ui, notice->text);
		AeronUi_Spacer(g_window.ui, 12.0f);
		if (notice->button_count > 1)
			AeronUi_BeginColumns(g_window.ui, notice->button_count, NULL);
		for (int i = 0; i < notice->button_count; i++) {
			if (i)
				AeronUi_NextColumn(g_window.ui);
			if (AeronUi_Button(g_window.ui, notice->buttons[i]))
				pressed = i;
		}
		if (notice->button_count > 1)
			AeronUi_EndColumns(g_window.ui);
		AeronUi_EndWindow(g_window.ui);
	}
	AeronUiOutput output = AeronUi_EndFrame(g_window.ui);
	if (pressed >= 0 || output.cancel_pressed)
		XwaOptionsWindow_CloseNotice();
	AeronUi_Submit(g_window.ui);
	/* After the notice is closed and drawn, since the answer can open the
	   window or show another notice. */
	if (pressed >= 0 && on_button)
		on_button(pressed);
}

void XwaOptionsWindow_Frame(const AeronInputSnapshot* input, float seconds) {
	if (!input)
		return;
	if (!g_window.open) {
		if (g_window.notice_count > 0)
			XwaOptionsWindow_DrawNotice(input, seconds);
		return;
	}
	const char* pages[] = { "Video", "Audio", "Controller", "Keyboard", "Mouse", XwaVrTrackingPage_Title(),
							"Telemetry", "Mods", "Updates" };
	/* AeronUi scales by the picture's height / 1080, so the width it has in
	   reference pixels depends on the picture's shape: 1920 at 16:9, 1440 at
	   4:3. The picture has the shape of the logical frame: it fills the
	   window, or in VR the virtual screen. */
	float width = 1200.0f;
	int logical_width = 0;
	int logical_height = 0;
	if (Aeron_GetLogicalSize(&logical_width, &logical_height)) {
		const float available = 1080.0f * (float)logical_width / (float)logical_height - 80.0f;
		if (available < width)
			width = available;
	}
	XwaModsPage_Update();
	AeronUi_BeginFrame(g_window.ui, &(AeronUiFrameDesc) { .input = input, .dt_seconds = seconds });
	if (AeronUi_BeginWindow(g_window.ui, "OpenXWA Options",
							&(AeronUiWindowDesc) { .width_ref = width, .height_ref = 1000, .centered = 1 })) {
		const int previous_page = g_window.page;
		AeronUi_BeginTabBar(g_window.ui, "pages", pages, OPTIONS_PAGE_COUNT, &g_window.page);
		if (g_window.page != previous_page && g_window.page == OPTIONS_PAGE_MODS)
			XwaModsPage_Open();
		if (g_window.page != OPTIONS_PAGE_CONTROLLER) {
			XwaControllerSettings_CancelCapture(&g_window.controller, g_window.ui);
			g_window.controller.editor.binding_modal_open = 0;
			g_window.controller.restore_modal_open = 0;
		}
		if (g_window.page != OPTIONS_PAGE_KEYBOARD)
			XwaKeyboardSettings_CancelCapture(&g_window.keyboard, g_window.ui);
		if (g_window.pages[g_window.page])
			g_window.pages[g_window.page](g_window.ui, input);
		AeronUi_EndTabBar(g_window.ui);
		if (g_window.error[0])
			AeronUi_Error(g_window.ui, g_window.error);
		const char* busy = XwaModsPage_BusyMessage();
		if (busy)
			AeronUi_Help(g_window.ui, busy);
		AeronUi_Separator(g_window.ui);
		if (AeronUi_ButtonEnabled(g_window.ui, "Close", busy == NULL))
			XwaOptionsWindow_RequestClose();
		if (g_window.page == OPTIONS_PAGE_CONTROLLER)
			XwaControllerSettings_DrawModals(&g_window.controller, g_window.ui, input);
		if (g_window.page == OPTIONS_PAGE_KEYBOARD)
			XwaKeyboardSettings_DrawModals(&g_window.keyboard, g_window.ui);
		if (g_window.page == OPTIONS_PAGE_UPDATES)
			XwaUpdatesPage_DrawModals(g_window.ui);
		/* Whatever the tab, as quitting can open one, and the Updates tab
		   has the Mods tab's restart button. */
		XwaModsPage_DrawModals();
		AeronUi_EndWindow(g_window.ui);
	}
	AeronUiOutput output = AeronUi_EndFrame(g_window.ui);
	g_window.captures_controller = output.capture_all != 0;
	if (output.cancel_pressed)
		XwaOptionsWindow_RequestClose();
	AeronUi_Submit(g_window.ui);
}

bool XwaOptionsWindow_BeginFrame(const AeronInputSnapshot* input) {
	bool was_showing = g_window.open || g_window.notice_count > 0;
	if (g_window.open)
		XwaControllerSettings_Discover(&g_window.controller, g_window.ui, input,
									   XwaModernInputOptions_ControllerDefaults());
	XwaControllerMapping_ApplyPending();
	/* The datapad closed under the window. */
	if (XwaPort_ConsumeOptionsWindowCloseRequest() && g_window.open) {
		g_window.close_requested = true;
		g_window.close_forced = true;
	}
	/* A forced close waits for the Mods tab: an import is cancelled, a delete
	   ends. */
	if (g_window.close_requested && g_window.close_forced && XwaModsPage_Busy())
		XwaModsPage_CancelImport();
	else if (g_window.close_requested) {
		char error[1024];
		if (XwaControllerSettings_Commit(&g_window.controller, error, sizeof error) &&
			XwaKeyboardSettings_Commit(&g_window.keyboard, error, sizeof error) &&
			XwaOptionsWindow_FlushApplied(error, sizeof error))
			XwaOptionsWindow_CompleteClose();
		else if (g_window.close_forced) {
			Aeron_LogError("xwa.options", "%s", error);
			XwaOptionsWindow_CompleteClose();
		} else
			XwaOptionsWindow_ReportError(error);
	}
	XwaInput_BeginCaptureFrame(input, was_showing || g_window.open || g_window.notice_count > 0 || !input ||
										  !input->has_focus);
	XwaControllerMapping_Update(input);
	return false;
}

bool XwaOptionsWindow_ConsumeRuntimeRequest(void) {
	if (!XwaPort_ConsumeOptionsWindowRequest())
		return false;
	bool was_open = g_window.open;
	XwaOptionsWindow_Show();
	return !was_open && g_window.open;
}
