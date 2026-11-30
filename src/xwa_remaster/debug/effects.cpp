/*
 * Effects menu: the hyperspace jump and tunnel, far laser bolts, and
 * explosions: why the game made them, the effect preview, and the volume
 * explosions.
 */

#include "xwa_remaster/debug/debug_internal.h"

#include "aeron/scene/volume_effect.h"
#include "xwa_remaster/explosion_layers.h"
#include "xwa_remaster/flight.h"
#include "xwa_remaster/volume_explosions.h"
#include "xwa_runtime/models/explosion_effects.h"
#include "xwa_runtime/snapshot/snapshot.h"

#include <stdio.h>
#include <string.h>

static const ImGuiColorEditFlags k_hdr_color = ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR;

/* ---- Hyperspace ------------------------------------------------------------ */

/* The sliders of a hyperspace camera: hyperspace_camera, or the camera of a
 * look. Returns true when one changed. */
static bool xwa_hyperspace_camera_sliders(XwaFlightHyperspaceCameraParams* c) {
	bool changed = false;
	changed |= ImGui::SliderFloat("Shake", &c->shake_degrees, 0.0f, 10.0f, "%.2f deg");
	ImGui::SetItemTooltip("The camera and the cockpit shake together in the tunnel.");
	changed |= ImGui::SliderFloat("Shake speed", &c->shake_speed, 0.0f, 4.0f, "%.2f");
	changed |= ImGui::SliderFloat("Shake start", &c->shake_start, 0.0f, 1.0f, "%.2f");
	ImGui::SetItemTooltip("When the shake starts, as a share of the time in the tunnel.");
	changed |= ImGui::SliderFloat("Shake full", &c->shake_full, 0.0f, 1.0f, "%.2f");
	ImGui::SetItemTooltip("When the shake is at full strength, as a share of the time in the tunnel.");
	changed |= ImGui::SliderFloat("Kicks per second", &c->kick_rate, 0.0f, 8.0f, "%.2f");
	ImGui::SetItemTooltip("Kicks go up to twice the shake.");
	changed |= ImGui::SliderFloat("Exit jolt", &c->jolt_degrees, 0.0f, 20.0f, "%.2f deg");
	ImGui::SetItemTooltip("The jolt when the craft comes out of hyperspace.");
	changed |= ImGui::SliderFloat("Jolt delay", &c->jolt_delay, 0.0f, 0.5f, "%.3f s");
	changed |= ImGui::SliderFloat("Jolt time", &c->jolt_time, 0.05f, 0.8f, "%.3f s");
	if (c->jolt_degrees > 0.0f && c->jolt_delay + 3.0f * c->jolt_time > 1.0f) {
		ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.2f, 1.0f),
						   "The exit lasts 1 s, so the end of the jolt is cut short.");
	}
	return changed;
}

static void xwa_hyperspace_preview(void) {
	static const char* const modes[] = { "Off", "Tunnel", "Jump cycle" };
	int preview = (int)XwaRemasterFlight_GetHyperspacePreview();
	if (ImGui::Combo("Preview", &preview, modes, IM_ARRAYSIZE(modes))) {
		XwaRemasterFlight_SetHyperspacePreview((XwaFlightHyperspacePreview)preview);
	}
	ImGui::SetItemTooltip("Draws hyperspace in place of the flight scene, without changing the\n"
						  "simulation. The jump cycle plays the entry, the tunnel and the exit, then\n"
						  "1 s of normal flight. The map and a real jump take over the preview.");
	float speed = XwaRemasterFlight_GetHyperspacePreviewSpeed();
	if (ImGui::SliderFloat("Preview speed", &speed, 0.05f, 1.0f, "%.2f")) {
		XwaRemasterFlight_SetHyperspacePreviewSpeed(speed);
	}
	float tunnel_time = XwaRemasterFlight_GetHyperspacePreviewLookBlend();
	if (ImGui::SliderFloat("Time in the tunnel", &tunnel_time, 0.0f, 1.0f, "%.2f")) {
		XwaRemasterFlight_SetHyperspacePreviewLookBlend(tunnel_time);
	}
	ImGui::SetItemTooltip("The tunnel preview never ends, so this sets how far through the tunnel it\n"
						  "is: 0 when the tunnel appears, 1 when it ends. It sets the shake and how\n"
						  "far a look's colors have spread.");
}

static void xwa_hyperspace_tunnel_tab(void) {
	XwaFlightHyperspaceTunnelParams p;
	XwaRemasterFlight_GetHyperspaceTunnel(&p);
	bool changed = false;
	changed |= ImGui::SliderFloat("Travel speed", &p.travel_speed, 0.01f, 64.0f, "%.2f",
								  ImGuiSliderFlags_Logarithmic);
	changed |= ImGui::SliderFloat("Rotation speed", &p.rotation_speed, -8.0f, 8.0f, "%.3f");
	changed |=
		ImGui::SliderFloat("Noise scale", &p.noise_scale, 0.125f, 8.0f, "%.3f", ImGuiSliderFlags_Logarithmic);
	changed |= ImGui::SliderFloat("Brightness", &p.brightness, 0.0f, 8.0f, "%.2f");
	changed |= ImGui::SliderFloat("Highlight strength", &p.highlight_strength, 0.0f, 8.0f, "%.2f");
	ImGui::SetItemTooltip("Scales the bright highlights, the cap's light, and their bloom.");
	changed |= ImGui::SliderFloat("Focal length", &p.focal_length, 0.25f, 4.0f, "%.3f");
	ImGui::SetItemTooltip("Longer makes the opening look narrower.");
	changed |= ImGui::SliderFloat("Twist", &p.twist, -2.0f, 2.0f, "%.3f");
	changed |=
		ImGui::SliderFloat("Cap radius", &p.cap_radius, 0.001f, 1.0f, "%.4f", ImGuiSliderFlags_Logarithmic);
	ImGui::SetItemTooltip("The radius of the cap's full-strength core.");
	changed |=
		ImGui::SliderFloat("Cap falloff", &p.cap_falloff, 0.1f, 64.0f, "%.2f", ImGuiSliderFlags_Logarithmic);
	ImGui::SetItemTooltip("How fast the cap's halo fades.");
	changed |= ImGui::ColorEdit3("Dark color", p.dark_color, k_hdr_color);
	changed |= ImGui::ColorEdit3("Body color", p.body_color, k_hdr_color);
	changed |= ImGui::ColorEdit3("Highlight color", p.highlight_color, k_hdr_color);
	changed |= ImGui::ColorEdit3("Cap color", p.cap_color, k_hdr_color);
	ImGui::SeparatorText("Light on the cockpit");
	changed |= ImGui::SliderFloat("Ambient", &p.mesh_ambient_strength, 0.0f, 4.0f, "%.2f");
	ImGui::SetItemTooltip("The tunnel's diffuse light.");
	changed |= ImGui::SliderFloat("Roughness", &p.mesh_environment_roughness, 0.0f, 1.0f, "%.2f");
	ImGui::SetItemTooltip("How blurred the tunnel's light is: 0 is sharp, 1 is diffuse.");
	changed |= ImGui::SliderFloat("Key", &p.mesh_key_strength, 0.0f, 4.0f, "%.2f");
	ImGui::SetItemTooltip("The directional light in the cap's color, with its highlights.");
	if (XwaDebug_ResetButton()) {
		XwaRemasterFlight_GetHyperspaceTunnelDefault(&p);
		changed = true;
	}
	if (changed) {
		XwaRemasterFlight_SetHyperspaceTunnel(&p);
	}
}

static void xwa_hyperspace_jump_tab(void) {
	XwaFlightHyperspaceJumpParams j;
	XwaRemasterFlight_GetHyperspaceJump(&j);
	bool changed = false;
	changed |=
		ImGui::SliderInt("Star count", &j.star_count, 1000, 262144, "%d", ImGuiSliderFlags_Logarithmic);
	changed |= ImGui::SliderFloat("Streak brightness", &j.streak_brightness, 0.0f, 16.0f, "%.2f",
								  ImGuiSliderFlags_Logarithmic);
	changed |= ImGui::SliderFloat("White-out brightness", &j.whiteout_brightness, 1.0f, 128.0f, "%.1f",
								  ImGuiSliderFlags_Logarithmic);
	ImGui::SetItemTooltip("Multiplies the streaks at the peak of the entry.");
	changed |= ImGui::SliderFloat("Brightness range", &j.brightness_range, 1.0f, 1000.0f, "%.1f",
								  ImGuiSliderFlags_Logarithmic);
	ImGui::SetItemTooltip("The brightest star divided by the faintest.");
	changed |= ImGui::SliderFloat("Streak width", &j.streak_width_px, 0.5f, 8.0f, "%.2f px");
	ImGui::SetItemTooltip("In pixels of a 1080-line view.");
	changed |= ImGui::SliderFloat("Width from brightness", &j.width_from_brightness, 0.0f, 1.0f, "%.2f");
	ImGui::SetItemTooltip("0: every streak has the same width. 1: the width follows the brightness.");
	changed |= ImGui::SliderFloat("Width variation", &j.width_variation, 1.0f, 4.0f, "%.2f");
	ImGui::SetItemTooltip("A random width factor, from 1/x to x.");
	changed |= ImGui::SliderFloat("Head widening", &j.head_widening, 1.0f, 16.0f, "%.2f");
	ImGui::SetItemTooltip("The largest width factor from perspective and radial widening together.");
	changed |= ImGui::SliderFloat("Radial widening", &j.radial_widening, 0.0f, 4.0f, "%.2f");
	ImGui::SetItemTooltip("Widens the streaks away from the vanishing point.");
	changed |= ImGui::SliderFloat("Tail taper", &j.tail_taper, 0.0f, 1.0f, "%.2f");
	ImGui::SetItemTooltip("The tapers fade the ends of a streak, over shares of its length.");
	changed |= ImGui::SliderFloat("Head taper", &j.head_taper, 0.0f, 1.0f, "%.2f");
	changed |= ImGui::SliderFloat("Taper variation", &j.taper_variation, 0.0f, 1.0f, "%.2f");
	changed |= ImGui::SliderFloat("Glow strength", &j.glow_strength, 0.0f, 1.0f, "%.2f");
	changed |= ImGui::SliderFloat("Glow width", &j.glow_width, 1.0f, 16.0f, "%.2f");
	ImGui::SetItemTooltip("The soft glow around each streak, in streak widths.");
	changed |= ImGui::SliderFloat("Tail brightness", &j.tail_brightness, 0.0f, 1.0f, "%.2f");
	ImGui::SetItemTooltip("Streaks go from the tail's brightness and color to the head's.");
	changed |= ImGui::ColorEdit3("Tail color", j.tail_color, k_hdr_color);
	changed |= ImGui::ColorEdit3("Streak tint", j.tint, k_hdr_color);
	changed |= ImGui::SliderFloat("Stretch scale", &j.stretch_scale, 0.25f, 4.0f, "%.2f",
								  ImGuiSliderFlags_Logarithmic);
	changed |= ImGui::SliderFloat("White fade", &j.white_fade_seconds, 0.05f, 0.5f, "%.3f s");
	changed |= ImGui::SliderFloat("Tunnel entry brightness", &j.tunnel_entry_brightness, 1.0f, 16.0f, "%.2f");
	changed |= ImGui::SliderFloat("Tunnel settle", &j.tunnel_settle_seconds, 0.05f, 2.0f, "%.2f s");
	changed |= XwaDebug_Checkbox("Forward exit", &j.exit_forward);
	ImGui::SetItemTooltip("On exit, the streaks shrink toward the camera and the scene comes toward\n"
						  "it. Off: the entry plays backward.");

	ImGui::SeparatorText("Light on the cockpit");
	changed |= ImGui::SliderFloat("Strength", &j.mesh_light_strength, 0.0f, 16.0f, "%.2f",
								  ImGuiSliderFlags_Logarithmic);
	ImGui::SetItemTooltip("The streaks' light at the white peak, in white classic pixels.");
	changed |= ImGui::SliderFloat("Start", &j.mesh_light_start, 0.0f, 2.0f, "%.2f s");
	changed |=
		ImGui::SliderFloat("Curve", &j.mesh_light_curve, 0.25f, 8.0f, "%.2f", ImGuiSliderFlags_Logarithmic);
	ImGui::SetItemTooltip("The exponent of the rise from the start to the peak. 1 is straight,\n"
						  "higher rises later.");

	ImGui::SeparatorText("Scene warp");
	ImGui::TextDisabled("(?)");
	ImGui::SetItemTooltip("From the start to the end, the world moves toward the camera, the sky\n"
						  "zooms in, and black opens from the vanishing point.");
	changed |= ImGui::SliderFloat("Warp start", &j.warp_start, 0.0f, 2.0f, "%.2f s");
	changed |= ImGui::SliderFloat("Warp end", &j.warp_end, 0.2f, 2.5f, "%.2f s");
	changed |=
		ImGui::SliderFloat("Warp curve", &j.warp_curve, 0.25f, 8.0f, "%.2f", ImGuiSliderFlags_Logarithmic);
	changed |= ImGui::SliderFloat("World distance", &j.warp_distance_m, 0.0f, 200000.0f, "%.0f m",
								  ImGuiSliderFlags_Logarithmic);
	changed |=
		ImGui::SliderFloat("Sky zoom", &j.warp_sky_zoom, 1.0f, 16.0f, "%.2f", ImGuiSliderFlags_Logarithmic);
	changed |= ImGui::SliderFloat("Smear", &j.warp_smear, 0.05f, 1.0f, "%.2f");
	ImGui::SetItemTooltip("The length of the trails, as a share of the movement.");
	changed |= ImGui::SliderFloat("Sky highlights", &j.warp_sky_highlights, 1.0f, 3.0f, "%.2f");
	ImGui::SetItemTooltip("Keeps the stars bright in their trails.");
	changed |= ImGui::SliderFloat("Reveal softness", &j.warp_reveal_softness, 0.25f, 2.0f, "%.2f");
	ImGui::SetItemTooltip("The width of the black's soft edge.");
	changed |= ImGui::SliderInt("World taps", &j.warp_taps, 8, 64);
	changed |= ImGui::SliderInt("Sky taps per pass", &j.warp_sky_taps, 4, 16);
	changed |= XwaDebug_Checkbox("Sky at half resolution", &j.warp_sky_half_resolution);

	if (XwaDebug_ResetButton()) {
		XwaRemasterFlight_GetHyperspaceJumpDefault(&j);
		changed = true;
	}
	if (changed) {
		XwaRemasterFlight_SetHyperspaceJump(&j);
	}
}

static void xwa_hyperspace_camera_tab(void) {
	XwaFlightHyperspaceCameraParams camera;
	XwaRemasterFlight_GetHyperspaceCamera(&camera);
	ImGui::TextDisabled("The camera of the normal jump. Each look has its own.");
	ImGui::PushID("hyperspace_camera");
	bool changed = xwa_hyperspace_camera_sliders(&camera);
	if (XwaDebug_ResetButton()) {
		XwaRemasterFlight_GetHyperspaceCameraDefault(&camera);
		changed = true;
	}
	ImGui::PopID();
	if (changed) {
		XwaRemasterFlight_SetHyperspaceCamera(&camera);
	}
}

static void xwa_hyperspace_looks_tab(void) {
	const int look_count = XwaRemasterFlight_HyperspaceLookCount();
	static int edited = 0;
	if (look_count <= 0) {
		ImGui::TextDisabled("remaster/config.yaml has no hyperspace looks.");
		return;
	}
	if (edited >= look_count) {
		edited = 0;
	}
	if (ImGui::BeginCombo("Look", XwaRemasterFlight_HyperspaceLookName(edited))) {
		for (int i = 0; i < look_count; i++) {
			if (ImGui::Selectable(XwaRemasterFlight_HyperspaceLookName(i), i == edited)) {
				edited = i;
			}
		}
		ImGui::EndCombo();
	}
	bool preview_look = XwaRemasterFlight_GetHyperspacePreviewLook() == edited;
	if (ImGui::Checkbox("Preview this look", &preview_look)) {
		XwaRemasterFlight_SetHyperspacePreviewLook(preview_look ? edited : -1);
	}

	XwaFlightHyperspaceLookParams look;
	XwaRemasterFlight_GetHyperspaceLook(edited, &look);
	bool changed = false;
	ImGui::SeparatorText("Tunnel");
	ImGui::TextDisabled("(?)");
	ImGui::SetItemTooltip("The tunnel's colors where the look has spread.");
	changed |= ImGui::ColorEdit3("Dark color", look.dark_color, k_hdr_color);
	changed |= ImGui::ColorEdit3("Body color", look.body_color, k_hdr_color);
	changed |= ImGui::ColorEdit3("Highlight color", look.highlight_color, k_hdr_color);
	changed |= ImGui::ColorEdit3("Cap color", look.cap_color, k_hdr_color);
	changed |= ImGui::SliderFloat("Spread start", &look.blend_start, 0.0f, 1.0f, "%.2f");
	ImGui::SetItemTooltip("When the look starts to spread, as a share of the time in the tunnel.");
	changed |= ImGui::SliderFloat("Spread end", &look.blend_end, 0.0f, 1.0f, "%.2f");
	ImGui::SetItemTooltip("When the look fills the tunnel, as a share of the time in the tunnel.");

	ImGui::SeparatorText("Edge");
	ImGui::TextDisabled("(?)");
	ImGui::SetItemTooltip("The thin glowing line at the edge of the area where the look has spread.");
	changed |= ImGui::ColorEdit3("Edge color", look.edge_color, k_hdr_color);
	changed |=
		ImGui::SliderFloat("Thickness", &look.edge_width, 0.01f, 4.0f, "%.3f", ImGuiSliderFlags_Logarithmic);
	changed |= ImGui::SliderFloat("Unevenness", &look.front_noise, 0.0f, 8.0f, "%.2f");
	ImGui::SetItemTooltip("How far the edge's bumps reach ahead.");
	changed |= ImGui::SliderFloat("Bump count", &look.front_noise_scale, 0.05f, 16.0f, "%.2f",
								  ImGuiSliderFlags_Logarithmic);
	ImGui::SetItemTooltip("Higher gives more, smaller bumps.");
	changed |= ImGui::SliderFloat("Curl", &look.front_warp, 0.0f, 4.0f, "%.2f");
	ImGui::SetItemTooltip("How much the bumps twist.");

	ImGui::SeparatorText("Exit streaks");
	changed |= ImGui::ColorEdit3("Tint", look.tint, k_hdr_color);
	changed |= ImGui::ColorEdit3("Tail color", look.tail_color, k_hdr_color);

	ImGui::SeparatorText("Camera");
	ImGui::TextDisabled("(?)");
	ImGui::SetItemTooltip("The look's shake replaces the normal one between its start and full, and\n"
						  "its jolt replaces the normal one.");
	ImGui::PushID("look_camera");
	changed |= xwa_hyperspace_camera_sliders(&look.camera);
	ImGui::PopID();

	if (XwaDebug_ResetButton()) {
		XwaRemasterFlight_GetHyperspaceLookDefault(edited, &look);
		changed = true;
	}
	if (changed) {
		XwaRemasterFlight_SetHyperspaceLook(edited, &look);
	}
}

static void xwa_window_hyperspace(void*) {
	xwa_hyperspace_preview();
	if (ImGui::BeginTabBar("hyperspace")) {
		if (ImGui::BeginTabItem("Tunnel")) {
			xwa_hyperspace_tunnel_tab();
			ImGui::EndTabItem();
		}
		if (ImGui::BeginTabItem("Jump")) {
			xwa_hyperspace_jump_tab();
			ImGui::EndTabItem();
		}
		if (ImGui::BeginTabItem("Camera")) {
			xwa_hyperspace_camera_tab();
			ImGui::EndTabItem();
		}
		if (ImGui::BeginTabItem("Looks")) {
			xwa_hyperspace_looks_tab();
			ImGui::EndTabItem();
		}
		ImGui::EndTabBar();
	}
}

static void xwa_hyperspace_closed(void*) {
	XwaRemasterFlight_SetHyperspacePreview(XWA_FLIGHT_HYPERSPACE_PREVIEW_OFF);
}

/* ---- Laser bolts -------------------------------------------------------------- */

static void xwa_window_laser_bolts(void*) {
	XwaFlightProjectileParams p;
	XwaRemasterFlight_GetProjectiles(&p);
	bool changed = false;
	changed |= ImGui::SliderFloat("Minimum width", &p.min_width_px, 0.0f, 4.0f, "%.2f px");
	ImGui::SetItemTooltip("Thinner bolts are drawn this wide, as a steady line. 0 turns it off.");
	changed |= ImGui::SliderFloat("Fade below width", &p.fade_width_px, 0.0f, 16.0f, "%.1f px");
	ImGui::SetItemTooltip("Thinner bolts get dimmer. In pixels of a 1080-line view. 0 turns it off.");
	changed |= ImGui::SliderFloat("Fade power", &p.fade_power, 0.0f, 3.0f, "%.2f");
	changed |= ImGui::SliderFloat("Emission scale", &p.emission_scale, 0.0f, 1.0f, "%.4f",
								  ImGuiSliderFlags_Logarithmic);
	ImGui::SetItemTooltip("How bright the bolts are drawn.");
	changed |=
		ImGui::SliderFloat("Bloom scale", &p.bloom_scale, 0.0f, 4.0f, "%.3f", ImGuiSliderFlags_Logarithmic);
	ImGui::SetItemTooltip("How much light the bloom gets from the bolts.");
	changed |= XwaDebug_Checkbox("Bloom from the scene", &p.bloom_from_scene);
	ImGui::SetItemTooltip("Draws the bolts at the bloom scale, so their bloom comes from the scene\n"
						  "like any other light's, with no bloom draw of their own.");
	if (XwaDebug_ResetButton()) {
		XwaRemasterFlight_GetProjectilesDefault(&p);
		changed = true;
	}
	if (changed) {
		XwaRemasterFlight_SetProjectiles(&p);
	}
}

/* ---- Explosions ------------------------------------------------------------- */

/* The game's records of its explosions and particle effects (effect_records.h): the explosions of the
 * camera's region with their cause, and the counts of the unplaced explosions and the particle requests since
 * the window opened. */
static uint32_t s_unplaced_seen[XWA_EXPLOSION_CAUSE_COUNT];
static uint32_t s_requests_seen[XWA_PARTICLE_SITE_COUNT];
static const XwaSnapshot* s_last_counted;

static void xwa_explosions_closed(void*) {
	memset(s_unplaced_seen, 0, sizeof s_unplaced_seen);
	memset(s_requests_seen, 0, sizeof s_requests_seen);
	s_last_counted = nullptr;
}

static void xwa_explosion_causes(const XwaSnapshot* snap) {
	if (snap != s_last_counted) {
		s_last_counted = snap;
		for (uint32_t i = 0; i < snap->unplaced_explosion_count; i++) {
			const uint8_t cause = snap->unplaced_explosions[i].record.cause;
			s_unplaced_seen[cause < XWA_EXPLOSION_CAUSE_COUNT ? cause : 0]++;
		}
		for (uint32_t i = 0; i < snap->particle_request_count; i++) {
			const uint8_t site = snap->particle_requests[i].site;
			s_requests_seen[site < XWA_PARTICLE_SITE_COUNT ? site : 0]++;
		}
	}
	uint32_t by_cause[XWA_EXPLOSION_CAUSE_COUNT] = {};
	uint32_t explosions = 0;
	for (uint32_t i = 0; i < snap->flight_object_count; i++) {
		const XwaFlightObject* o = &snap->flight_objects[i];
		if (o->genus == XWA_SNAP_GENUS_EXPLOSION) {
			const uint8_t cause = o->explosion != nullptr ? o->explosion->cause : 0;
			explosions++;
			by_cause[cause < XWA_EXPLOSION_CAUSE_COUNT ? cause : 0]++;
		}
	}
	ImGui::Text("%u explosions in the camera's region; tick %u", explosions, snap->effect_tick);
	{
		int effects = 0, lingering = 0, items = 0, dropped = 0;
		XwaExplosionLayers_Counts(&effects, &lingering, &items, &dropped);
		ImGui::Text("%d effects drawn, %d lingering; %d sprites and shockwaves; %d copies dropped", effects,
					lingering, items, dropped);
		ImGui::SetItemTooltip(
			"Effects: the explosion effects (explosion_effects.yaml) being drawn.\n"
			"Lingering: effects still playing after their explosion ended.\n"
			"Sprites and shockwaves: what the effects drew this frame.\n"
			"Copies dropped: copies left out since the flight started, because a limit was reached.");
		ImGui::Text("%d dying craft with a dying effect", XwaExplosionLayers_SequenceCount());
		ImGui::SetItemTooltip(
			"Craft whose dying rule gives them an effect: its layers on the craft, and the\n"
			"effects of its while_dying entries.");
	}
	if (by_cause[0] != 0) {
		ImGui::TextColored(ImVec4(1.0f, 0.75f, 0.2f, 1.0f), "%u without a cause", by_cause[0]);
		ImGui::SetItemTooltip("Made by a site that writes no record: a spawn site is missing.");
	}
	if (ImGui::BeginTable("explosion_causes", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
		ImGui::TableSetupColumn("Cause");
		ImGui::TableSetupColumn("Now");
		ImGui::TableSetupColumn("Dropped");
		ImGui::TableHeadersRow();
		for (int c = 1; c < XWA_EXPLOSION_CAUSE_COUNT; c++) {
			if (by_cause[c] == 0 && s_unplaced_seen[c] == 0) {
				continue;
			}
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::TextUnformatted(XwaExplosionCause_Name(c));
			ImGui::TableNextColumn();
			ImGui::Text("%u", by_cause[c]);
			ImGui::TableNextColumn();
			ImGui::Text("%u", s_unplaced_seen[c]);
		}
		ImGui::EndTable();
	}
	ImGui::SetItemTooltip("Dropped: explosions that the game didn't make because it had no free slot, since this\n"
						  "window opened.");
	if (ImGui::TreeNode("Particle requests since the window opened")) {
		for (int site = 1; site < XWA_PARTICLE_SITE_COUNT; site++) {
			if (s_requests_seen[site] != 0) {
				ImGui::BulletText("%s: %u", XwaParticleSite_Name(site), s_requests_seen[site]);
			}
		}
		ImGui::TreePop();
	}
	if (ImGui::TreeNode("Explosions")) {
		if (ImGui::BeginTable("explosion_list", 10,
							  ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit |
								  ImGuiTableFlags_ScrollY,
							  ImVec2(0.0f, 240.0f))) {
			ImGui::TableSetupScrollFreeze(0, 1);
			ImGui::TableSetupColumn("Slot");
			ImGui::TableSetupColumn("Type");
			ImGui::TableSetupColumn("Cause");
			ImGui::TableSetupColumn("Age");
			/* empty when the explosion ends after the last image of its image group */
			ImGui::TableSetupColumn("Lifetime");
			ImGui::TableSetupColumn("Source");
			ImGui::TableSetupColumn("Weapon");
			ImGui::TableSetupColumn("Mesh");
			ImGui::TableSetupColumn("Effect");
			ImGui::TableSetupColumn("Rule");
			ImGui::TableHeadersRow();
			for (uint32_t i = 0; i < snap->flight_object_count; i++) {
				const XwaFlightObject* o = &snap->flight_objects[i];
				if (o->genus != XWA_SNAP_GENUS_EXPLOSION) {
					continue;
				}
				const XwaExplosionRecord* r = o->explosion;
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::Text("%u", o->slot);
				ImGui::TableNextColumn();
				ImGui::Text("%u", o->object_type);
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(XwaExplosionCause_Name(r != nullptr ? r->cause : 0));
				if (r == nullptr) {
					continue;
				}
				ImGui::TableNextColumn();
				ImGui::Text("%u ms", 4u * (snap->effect_tick - r->start_tick));
				ImGui::TableNextColumn();
				if (r->lifetime_ticks != 0) {
					ImGui::Text("%u ms", 4u * r->lifetime_ticks);
				}
				ImGui::TableNextColumn();
				if (r->source_type != 0) {
					ImGui::Text("%u", r->source_type);
				}
				ImGui::TableNextColumn();
				if (r->weapon_type != 0) {
					ImGui::Text("%u", r->weapon_type);
				}
				ImGui::TableNextColumn();
				if (r->component != XWA_EFFECT_RECORD_NO_MESH) {
					ImGui::Text("%u", r->component);
				}
				/* the effect that the rules picked, its variant, and which entry of the rule picked it */
				ImGui::TableNextColumn();
				const XwaExplosionEffect* e = XwaExplosionEffects_Effect(r->effect);
				if (r->effect == XWA_EXPLOSION_EFFECT_HIDDEN) {
					ImGui::TextUnformatted("none");
				} else if (e != nullptr) {
					ImGui::Text(e->variant_count > 1 ? "%s (%u)" : "%s", e->name, r->variant + 1u);
				}
				ImGui::TableNextColumn();
				const XwaExplosionPick pick = XwaExplosionEffects_Pick(r, o->slot);
				static const char* const kRuleEntryNames[] = { "", "default", "genus", "type", "weapon" };
				const int entry = pick.rule_entry & ~(XWA_EXPLOSION_RULE_SHIELDED | XWA_EXPLOSION_RULE_MODEL);
				if (entry != XWA_EXPLOSION_RULE_NONE) {
					ImGui::Text("%s%s%s", pick.rule_entry & XWA_EXPLOSION_RULE_MODEL ? "model " : "",
								pick.rule_entry & XWA_EXPLOSION_RULE_SHIELDED ? "shielded " : "",
								kRuleEntryNames[entry]);
				}
			}
			ImGui::EndTable();
		}
		ImGui::TreePop();
	}
}

/* The effect previewed in front of the camera (XwaExplosionLayers_SpawnPreview). The effect is kept by name,
 * since a reload can change the indices. */
static char s_preview_effect[XWA_EFFECT_NAME_MAX];
static XwaExplosionPreview s_preview = { 0, 0, 20.0f, 150.0f, 0, 1.0f };
static float s_preview_speed = 1.0f;
static bool s_preview_frozen = false;

static void xwa_explosion_preview(void) {
	int index = XwaExplosionEffects_Find(s_preview_effect);
	const XwaExplosionEffect* effect = XwaExplosionEffects_Effect(index);
	if (ImGui::BeginCombo("Effect", effect != nullptr ? effect->name : "")) {
		for (int i = 0; i < XwaExplosionEffects_Count(); i++) {
			const XwaExplosionEffect* e = XwaExplosionEffects_Effect(i);
			/* an effect with only while_dying entries has nothing of its own to show */
			if (e->variant_count < 1) {
				continue;
			}
			if (ImGui::Selectable(e->name, i == index)) {
				snprintf(s_preview_effect, sizeof s_preview_effect, "%s", e->name);
				s_preview.variant = 0;
				index = i;
				effect = e;
			}
		}
		ImGui::EndCombo();
	}
	if (effect != nullptr && effect->variant_count > 1) {
		int variant = s_preview.variant + 1;
		if (ImGui::SliderInt("Variant", &variant, 1, effect->variant_count)) {
			s_preview.variant = variant - 1;
		}
	}
	ImGui::SliderFloat("Source length (m)", &s_preview.source_m, 1.0f, 2000.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
	ImGui::SliderFloat("Distance (m)", &s_preview.distance_m, 10.0f, 5000.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
	bool new_seed = s_preview.new_seed != 0;
	if (ImGui::Checkbox("New seed each time", &new_seed)) {
		s_preview.new_seed = new_seed;
		XwaExplosionLayers_SetPreviewNewSeed(new_seed);
	}
	bool speed_changed =
		ImGui::SliderFloat("Speed", &s_preview_speed, 0.05f, 4.0f, "%.2f", ImGuiSliderFlags_Logarithmic);
	speed_changed |= ImGui::Checkbox("Freeze", &s_preview_frozen);
	s_preview.speed = s_preview_frozen ? 0.0f : s_preview_speed;
	if (speed_changed) {
		XwaExplosionLayers_SetPreviewSpeed(s_preview.speed);
	}
	ImGui::BeginDisabled(effect == nullptr);
	if (ImGui::Button("Spawn")) {
		s_preview.effect = index;
		XwaExplosionLayers_SpawnPreview(&s_preview);
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(!XwaExplosionLayers_PreviewShowing());
	if (ImGui::Button("Stop")) {
		XwaExplosionLayers_StopPreview();
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(XwaExplosionLayers_ReloadPending() != 0);
	if (ImGui::Button("Reload")) {
		XwaExplosionLayers_RequestReload();
	}
	ImGui::EndDisabled();
	const char* message = "";
	const int problems = XwaExplosionLayers_ReloadProblems(&message);
	if (problems != 0 && message[0] != '\0') {
		ImGui::PushStyleColor(ImGuiCol_Text, problems < 0 ? ImVec4(1.0f, 0.4f, 0.4f, 1.0f) : ImVec4(1.0f, 0.75f, 0.2f, 1.0f));
		ImGui::TextWrapped("%s", message);
		ImGui::PopStyleColor();
	}
}

/* The test particles (XwaExplosionLayers_StartParticles), at the preview's distance and on its clock. The
 * flipbook is kept by name, since a reload can change the indices. */
static char s_particle_flipbook[XWA_EFFECT_NAME_MAX];
static XwaParticlePreview s_particles = { 0, 40.0f, 3.0f, 5.0f, 30.0f, 5.0f, 20.0f, 150.0f };

static void xwa_particle_preview(void) {
	int index = -1;
	for (int i = 0; i < XwaExplosionEffects_SixwayCount(); i++) {
		if (strcmp(XwaExplosionEffects_SixwayAt(i), s_particle_flipbook) == 0) {
			index = i;
		}
	}
	if (ImGui::BeginCombo("Flipbook", index >= 0 ? s_particle_flipbook : "")) {
		for (int i = 0; i < XwaExplosionEffects_SixwayCount(); i++) {
			const char* name = XwaExplosionEffects_SixwayAt(i);
			if (ImGui::Selectable(name, i == index)) {
				snprintf(s_particle_flipbook, sizeof s_particle_flipbook, "%s", name);
				index = i;
			}
		}
		ImGui::EndCombo();
	}
	ImGui::SliderFloat("Rate (per s)", &s_particles.rate_per_s, 1.0f, 2000.0f, "%.0f", ImGuiSliderFlags_Logarithmic);
	ImGui::SliderFloat("Lifetime (s)", &s_particles.lifetime_s, 0.2f, 20.0f, "%.1f", ImGuiSliderFlags_Logarithmic);
	ImGui::SliderFloat("Launch speed (m/s)", &s_particles.speed_m_per_s, 0.0f, 200.0f, "%.1f");
	ImGui::SliderFloat("Cone (degrees)", &s_particles.cone_degrees, 0.0f, 180.0f, "%.0f");
	float size[2] = { s_particles.size_start_m, s_particles.size_end_m };
	if (ImGui::SliderFloat2("Size at birth, at death (m)", size, 0.1f, 500.0f, "%.1f", ImGuiSliderFlags_Logarithmic)) {
		s_particles.size_start_m = size[0];
		s_particles.size_end_m = size[1];
	}
	ImGui::BeginDisabled(index < 0);
	if (ImGui::Button("Emit")) {
		s_particles.flipbook = index;
		s_particles.distance_m = s_preview.distance_m;
		XwaExplosionLayers_SetPreviewSpeed(s_preview.speed);
		XwaExplosionLayers_StartParticles(&s_particles);
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	const int alive = XwaExplosionLayers_ParticleCount();
	ImGui::BeginDisabled(alive < 0);
	if (ImGui::Button("Stop##particles")) {
		XwaExplosionLayers_StopParticles();
	}
	ImGui::EndDisabled();
	if (alive >= 0) {
		ImGui::SameLine();
		ImGui::Text("%d alive", alive);
	}
}

static void xwa_window_explosions(void*) {
	const XwaSnapshot* snap = XwaSnapshot_Current();
	if (ImGui::CollapsingHeader("Causes", ImGuiTreeNodeFlags_DefaultOpen)) {
		if (snap != nullptr && snap->scene_kind == XWA_SCENE_FLIGHT && snap->flight_slot_count != 0) {
			xwa_explosion_causes(snap);
		} else {
			ImGui::TextDisabled("Not in flight.");
		}
	}
	if (snap != nullptr && snap->scene_kind == XWA_SCENE_FLIGHT && ImGui::CollapsingHeader("Preview")) {
		xwa_explosion_preview();
		ImGui::SeparatorText("Particles");
		xwa_particle_preview();
	}
	if (!ImGui::CollapsingHeader("Volume explosions")) {
		return;
	}
	XwaFlightVolumeExplosionParams p;
	XwaRemasterFlight_GetVolumeExplosions(&p);
	bool changed = XwaDebug_Checkbox("Volume explosions", &p.enabled);
	ImGui::SetItemTooltip("Draws the volume layers of the explosion effects as volumes.\n"
						  "Off, they draw their fallback. Only the drawing changes.");
	changed |= ImGui::SliderFloat("Size", &p.size, 0.25f, 4.0f, "%.2f", ImGuiSliderFlags_Logarithmic);
	ImGui::SetItemTooltip("Scales the volumes. At 1, they have the size that their layer gives them.");
	ImGui::SeparatorText("Brightness and light");
	changed |= ImGui::SliderFloat("Authored look at EV100", &p.authored_ev100, 9.0f, 20.0f, "%.2f");
	ImGui::SetItemTooltip("At this exposure, the explosions look as their author made them: their fire,\n"
						  "their lit smoke and their light on ships. Higher makes them brighter.\n"
						  "15 is the game's usual sunlit exposure.");
	changed |= ImGui::SliderFloat("Smoke lighting", &p.smoke_lighting, 0.01f, 100.0f, "%.3f", ImGuiSliderFlags_Logarithmic);
	ImGui::SetItemTooltip("How brightly lights brighten the smoke: 1 lights it with the key light as it was baked.\n"
						  "The sun, the point lights and the ambient light keep their proportions.");
	changed |= ImGui::SliderFloat("Explosion light", &p.light, 0.0f, 4.0f, "%.2f");
	ImGui::SetItemTooltip("Their light on ships relative to their fire as drawn: 1 matches the fire.");
	ImGui::SeparatorText("Light on the smoke (checks)");
	changed |= ImGui::SliderFloat("Sun", &p.sun, 0.0f, 2.0f, "%.2f");
	ImGui::SetItemTooltip("The key light, which counts as the light the volumes were baked under.");
	changed |= ImGui::SliderFloat("Point lights", &p.point_lights, 0.0f, 2.0f, "%.2f");
	ImGui::SetItemTooltip(
		"The scene's point lights (ship lights, bolts, other explosions), relative to the key light.\n"
		"An effect's own light doesn't light its smoke.");
	changed |= ImGui::SliderFloat("Ambient", &p.ambient, 0.0f, 2.0f, "%.2f");
	ImGui::SetItemTooltip("The environment's light, relative to the key light.");
	{
		float sun[3] = { 0.0f, 0.0f, 0.0f }, fitted = 0.0f;
		XwaVolumeExplosions_Lighting(sun, &fitted);
		ImGui::TextDisabled("Key light %.3g %.3g %.3g W/m2; fitted light %.3g W/m2", sun[0], sun[1], sun[2], fitted);
	}
	if (XwaDebug_ResetButton()) {
		XwaRemasterFlight_GetVolumeExplosionsDefault(&p);
		changed = true;
	}
	if (changed) {
		XwaRemasterFlight_SetVolumeExplosions(&p);
	}
	const int assets = XwaVolumeExplosions_AssetCount();
	if (!assets) {
		ImGui::TextDisabled("The explosion effects use no volumes.");
		return;
	}
	ImGui::SeparatorText("Volumes");
	for (int i = 0; i < assets; i++) {
		ImGui::BulletText("%s", XwaVolumeExplosions_AssetName(i));
	}
	int volumes = 0, fallbacks = 0;
	XwaVolumeExplosions_FrameCounts(&volumes, &fallbacks);
	ImGui::Text("This frame: %d volumes", volumes);
	ImGui::Text("Drawn as their fallback (over %d): %d", AERON_SCENE_MAX_VOLUME_EFFECTS, fallbacks);
	ImGui::SeparatorText("Streaming");
	AeronVolumeEffectStreamingStats st;
	AeronVolumeEffect_GetStreamingStats(&st);
	static const char* const atlases[2] = { "Level 0 density and flames", "Level 1 density and temperature" };
	for (int a = 0; a < 2; a++) {
		const float used = st.rows[a] ? (float)st.rows_used[a] / (float)st.rows[a] : 0.0f;
		char label[64];
		snprintf(label, sizeof label, "%d / %d rows", st.rows_used[a], st.rows[a]);
		ImGui::ProgressBar(used, ImVec2(160.0f, 0.0f), label);
		ImGui::SameLine();
		ImGui::TextUnformatted(atlases[a]);
	}
	ImGui::Text("Index regions: %d / %d", st.regions_used, st.regions);
	ImGui::Text("Levels on the GPU: %d, waiting: %d", st.resident, st.waiting);
	ImGui::Text("Copied this frame: %u copies, %.2f MB", st.copies, st.copied_bytes / 1e6);
	ImGui::Text("Since the start: %llu overflows, %llu late, %.0f MB copied", (unsigned long long)st.overflows,
				(unsigned long long)st.late, st.copied_total / 1e6);
	ImGui::SetItemTooltip("Overflows: levels that didn't fit in the pool (drawn coarser meanwhile).\n"
						  "Late: explosions shown on the frame before, as the next one wasn't on the GPU yet.");
}

void XwaDebugEffects_Register(void) {
	XwaDebug_AddWindow(XWA_DEBUG_MENU_EFFECTS, "Hyperspace", xwa_window_hyperspace, 460, 640,
					   xwa_hyperspace_closed);
	XwaDebug_AddWindow(XWA_DEBUG_MENU_EFFECTS, "Laser Bolts", xwa_window_laser_bolts, 400, 0);
	XwaDebug_AddWindow(XWA_DEBUG_MENU_EFFECTS, "Explosions", xwa_window_explosions, 440, 0,
					   xwa_explosions_closed);
}
