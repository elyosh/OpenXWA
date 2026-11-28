#ifndef XWA_REMASTER_H
#define XWA_REMASTER_H

/*
 * XWA remaster driver — translates XwaSnapshot into aeron_scene
 * submissions composited over the classic layers.
 *
 * Reads snapshot data as its semantic render input. Narrow modern-adapter
 * controls coordinate ownership of classic presentation layers.
 *
 * Frontend records replay onto a persistent HD target. Asset identities
 * resolve to files in the mod folder or independently decoded original files.
 */

#include <stdint.h>

#include "aeron/render.h"
#include "xwa_remaster/captured_lighting.h"
#include "xwa_runtime/config/modern_video_options.h"

struct AeronInputSnapshot;

#ifdef __cplusplus
extern "C" {
#endif

/* A VR hand that doesn't move, for tests without a headset. */
typedef struct XwaRemasterStereoHand {
	int set;
	/* Position in metres from the head: right, up and forward. */
	float position_m[3];
	/* Yaw, pitch and roll in degrees. Positive is right, up and clockwise. */
	float angles_deg[3];
	/* One bit for each AeronVrHandButton. */
	unsigned buttons;
} XwaRemasterStereoHand;

typedef struct XwaRemasterInitOptions {
	float opt_smooth_angle_degrees;
	float opt_emissive_strength;
	float opt_projectile_emissive_strength;
	float engine_emissive_strength;
	int prefer_original_2d;
	int environment_maps_enabled;
	const char* environment_maps_manifest; /* relative to the mod folder */
	float environment_maps_sun_max_radiance;
	XwaRemasterCapturedLightingOptions captured_lighting;
	XwaModernVideoOptions video_options;
	unsigned int video_options_override_mask;
	/* A fixed size for the 3D render, in pixels (--render-size), or 0 to
	   follow the window. */
	int render_width;
	int render_height;
	/* --flight-views: 1 draws the flight scene as a surround setup for this
	   run, whatever the video options say, and 2 as the debug UI's stereo
	   view with the head looking straight ahead. 0 follows the options. */
	int flight_views;
	/* --head-pose: the test head's yaw, pitch and roll in degrees, then its
	   position in metres. Positive is right, up and clockwise, then right, up
	   and forward. With flight_views 2, it is the head of the stereo view.
	   Otherwise, when head_pose_set is nonzero, it moves the flight view. */
	float head_pose[6];
	int head_pose_set;
	/* --stereo-hand-left, --stereo-hand-right and --stereo-hand-buttons: the
	   VR hands of that stereo view. Index 0 is the left hand. */
	XwaRemasterStereoHand stereo_hands[2];
} XwaRemasterInitOptions;

/* Loads mandatory renderer resources and creates process-wide remaster state. */
int XwaRemaster_Init(const XwaRemasterInitOptions* options);

/* Applies host controls and selects the classic-flight rendering policy before
 * the recovered game tick. F2 toggles SPLIT without a fade; F5 fades between
 * CLASSIC and HD. Transitions needing classic output wait for a fresh frame. */
void XwaRemaster_BeginFrame(const struct AeronInputSnapshot* input);

/* Renders the current snapshot and submits the remaster overlay. Call after
 * XwaPort_Tick/XwaPort_PausedFrame and before Aeron_Present. */
void XwaRemaster_Frame(int32_t delta_us);

/* Measures the GPU time of the current flight snapshot for --film-benchmark:
 * renders it many times without presenting and logs the time per frame.
 * Call after Aeron_Present of a frame that rendered the snapshot. Leaves the
 * prepared presentation cleared, so the game quits afterwards. Returns 0 when
 * the frame can't be measured, with the reason in the log. */
int XwaRemaster_BenchmarkFlightFrames(void);

/* Captures the current flight snapshot for --film-capture. It renders the
 * snapshot once and writes in the user folder:
 * - `name`.png: the final image, with the HUD;
 * - with `hdr`, `name`.hdr: the image the tonemap receives, which is the
 *   scene with its bloom, multiplied by the exposure, without the HUD.
 * Call it after Aeron_Present of a frame that rendered the snapshot.
 * Afterwards, the prepared presentation holds the HDR image until the next
 * render. Returns 0 if the frame can't be captured, and logs the reason. */
int XwaRemaster_CaptureFlightFrame(const char* name, int hdr);

void XwaRemaster_Shutdown(void);

/* Debug-tool surface: desired HDR output (effective = desired AND the
 * display supports it). The swapchain flip is deferred to the next
 * XwaRemaster_BeginFrame boundary — reconfiguring mid-frame would rebuild
 * pipelines (including the debug overlay's own) while a frame is
 * still being recorded. */
void XwaRemaster_SetHdrDesired(int want);
int XwaRemaster_GetHdrDesired(void);
AeronSampleCount XwaRemaster_MsaaSampleCount(void);

/* Get and set the video options that the player can change in OpenXWA
 * Options. The flight renderer and its debug tools own the other renderer
 * settings. */
void XwaRemaster_GetVideoOptions(XwaModernVideoOptions* out);
void XwaRemaster_SetVideoOptions(const XwaModernVideoOptions* options);

/* The debug UI's stereo view: the flight scene drawn for the two eyes of a
 * headset, side by side in the window, to test the multi-view renderer
 * without a headset. The head's pose is set here, or follows the mouse. */
typedef struct XwaRemasterDebugStereo {
	int enabled;
	/* The head turns with the mouse: the window's centre looks straight
	 * ahead, and its edges look `mouse_yaw_deg` to the side and
	 * `mouse_pitch_deg` up or down. */
	int mouse_head;
	float mouse_yaw_deg;
	float mouse_pitch_deg;
	float ipd_m;
	/* The horizontal field of view of one eye. */
	float fov_deg;
	/* The head's pose when the mouse doesn't set it: degrees to the right,
	 * up, and rolled clockwise. */
	float yaw_deg;
	float pitch_deg;
	float roll_deg;
	/* The head's position from the seat, in metres: right, up, forward. */
	float position_m[3];
	/* While the stereo view is off, the head moves the flight view, as a head
	 * tracker does. */
	int flat_head;
} XwaRemasterDebugStereo;

/* Returns whether the film capture and benchmark must wait for a later host
 * frame: the last XwaRemaster_Frame could not render its frame yet (models
 * are still loading, or the headset gave no eye images), or the exposure
 * meter's values of the first render haven't come back from the GPU. */
int XwaRemaster_FrameWaits(void);

void XwaRemaster_GetDebugStereo(XwaRemasterDebugStereo* out);
void XwaRemaster_SetDebugStereo(const XwaRemasterDebugStereo* in);

#ifdef __cplusplus
}
#endif

#endif /* XWA_REMASTER_H */
