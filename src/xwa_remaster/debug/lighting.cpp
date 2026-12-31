/*
 * Lighting menu: the classic light calibration, the probes and the captured
 * lighting, point lights, shadows, SSAO, the hangar, and the XWA rows of
 * Aeron's Environment window.
 */

#include "xwa_remaster/debug/debug_internal.h"
#include "xwa_remaster/debug_tools.h"

#include "xwa_remaster/captured_lighting.h"
#include "xwa_remaster/env_capture.h"
#include "xwa_remaster/environment.h"
#include "xwa_remaster/flight.h"
#include "xwa_remaster/scene_lights.h"
#include "xwa_remaster/ship.h"

#include "aeron/asset/opt_model.h"
#include "aeron/scene/environment.h"
#include "aeron/scene/scene3d.h"
#include "xwa_runtime/models/cockpit_lights.h"
#include "xwa_runtime/snapshot/snapshot.h"

#include <cmath>
#include <cstdio>
#include <cstring>

static const ImGuiColorEditFlags k_hdr_color = ImGuiColorEditFlags_Float | ImGuiColorEditFlags_HDR;

/* ---- Calibration ---------------------------------------------------------- */

static void xwa_window_calibration(void*) {
	float illuminance = XwaRemaster_ClassicLightIlluminance();
	if (ImGui::SliderFloat("Classic light illuminance", &illuminance, 0.0f, 2000.0f, "%.1f W/m^2",
						   ImGuiSliderFlags_Logarithmic)) {
		XwaRemaster_SetClassicLightIlluminance(illuminance);
	}
	ImGui::SetItemTooltip("For a classic light of brightness 1: the suns and the game's lights.\n"
						  "186 W/m^2 is the sun at the Earth's distance. Now %.0f lux.",
						  (double)(illuminance * AERON_SCENE_LUMENS_PER_WATT));
	float radiance = XwaRemaster_ClassicRadiance();
	if (ImGui::SliderFloat("Classic image radiance", &radiance, 0.0f, 1000.0f, "%.1f W/m^2/sr",
						   ImGuiSliderFlags_Logarithmic)) {
		XwaRemaster_SetClassicRadiance(radiance);
	}
	ImGui::SetItemTooltip("For a white pixel of the classic images: backdrops, lit texels, screens.\n"
						  "59.2 matches a white surface lit by 186 W/m^2. Now %.0f cd/m^2.",
						  (double)(radiance * AERON_SCENE_LUMENS_PER_WATT));
	float intensity_scale = XwaRemasterEnvironment_IntensityScale();
	if (ImGui::SliderFloat("Environment intensity", &intensity_scale, 0.0f,
						   (float)XWA_ENV_INTENSITY_SCALE_MAX, "%.3f", ImGuiSliderFlags_Logarithmic)) {
		XwaRemasterEnvironment_SetIntensityScale(intensity_scale);
	}
	ImGui::SetItemTooltip("Multiplies the environments' skies and the light they give. The\n"
						  "captured lighting is built again.");

	XwaShipPbrTuning tuning;
	XwaRemasterShip_GetPbrTuning(&tuning);
	if (ImGui::ColorEdit3("Ambient fill", tuning.ambient, k_hdr_color)) {
		XwaRemasterShip_SetPbrTuning(&tuning);
	}
	ImGui::SetItemTooltip("Radiance in W/m^2/sr, where no environment gives one.");
	float emissive_scale = AeronScene_EmissiveScale();
	if (ImGui::SliderFloat("Emissive scale", &emissive_scale, 0.25f, 32.0f, "%.2f",
						   ImGuiSliderFlags_Logarithmic)) {
		AeronScene_SetEmissiveScale(emissive_scale);
	}
	ImGui::SetItemTooltip("Scales all emitted light: lit texels, screens, lasers, glows, explosions.");

	if (XwaDebug_ResetButton()) {
		XwaShipPbrTuning defaults;
		XwaRemasterShip_GetPbrTuningDefault(&defaults);
		memcpy(tuning.ambient, defaults.ambient, sizeof tuning.ambient);
		XwaRemasterShip_SetPbrTuning(&tuning);
		XwaRemaster_SetClassicLightIlluminance(XwaRemaster_ClassicLightIlluminanceDefault());
		XwaRemaster_SetClassicRadiance(XwaRemaster_ClassicRadianceDefault());
		XwaRemasterEnvironment_SetIntensityScale(XwaRemasterEnvironment_IntensityScaleDefault());
	}
}

/* ---- Probes ----------------------------------------------------------------- */

static void xwa_window_probes(void*) {
	/* The two switches have no effect while the Video options' switch is
	   off. */
	const bool global_illumination = XwaRemasterFlight_GlobalIllumination() != 0;
	if (!global_illumination) {
		ImGui::TextDisabled("Global Illumination is off in the Video options.");
	}
	int probes = XwaRemasterFlight_Probes();
	ImGui::BeginDisabled(!global_illumination);
	if (XwaDebug_Checkbox("Probes", &probes)) {
		XwaRemasterFlight_SetProbes(probes);
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Off: the models' probes don't light the scene.");
	float probe_light = XwaRemasterFlight_ProbeLight();
	if (ImGui::SliderFloat("Probe light", &probe_light, 0.0f, AERON_SCENE_PROBE_LIGHT_MAX_SCALE, "%.2f")) {
		XwaRemasterFlight_SetProbeLight(probe_light);
	}
	ImGui::SetItemTooltip("Multiplies the light of every probe set: its diffuse light and its reflections.\n"
						  "For a hangar from the interior light bake, write the intensity it shows\n"
						  "below as light_strength in interior_light.yaml, and bake again.");
	ImGui::SameLine();
	if (XwaDebug_ResetButton("Reset##probe_light")) {
		XwaRemasterFlight_SetProbeLight(1.0f);
	}
	const XwaFlightProbeSetInfo* sets = nullptr;
	const uint32_t set_count = XwaRemasterFlight_ProbeSets(&sets);
	if (set_count == 0) {
		ImGui::TextDisabled("No probe sets.");
	}
	for (uint32_t i = 0; i < set_count; ++i) {
		ImGui::BulletText("%s, object %u: %u probes, %ux%ux%u grid, intensity %.2f, %.1f MiB", sets[i].model,
						  (unsigned)sets[i].slot, sets[i].probe_count, sets[i].grid_resolution[0],
						  sets[i].grid_resolution[1], sets[i].grid_resolution[2],
						  (double)(sets[i].intensity * probe_light),
						  (double)sets[i].bytes / (1024.0 * 1024.0));
	}

	int occlusion = XwaRemasterShip_ShipOcclusion();
	if (XwaDebug_Checkbox("Ship occlusion", &occlusion)) {
		XwaRemasterShip_SetShipOcclusion(occlusion);
	}
	ImGui::SetItemTooltip("Ships lose the probe light that they cover: the floor under and around\n"
						  "them, their landing gear, the ceiling's reflections.");
	int reflection = XwaRemasterShip_FloorReflection();
	if (XwaDebug_Checkbox("Floor reflection", &reflection)) {
		XwaRemasterShip_SetFloorReflection(reflection);
	}
	ImGui::SetItemTooltip("When the probes have a reflection plane, the floor reflects the ships on it.");
	ImGui::BeginDisabled(occlusion != 0);
	int all_sides = XwaRemasterShip_KeyShadowAllSides();
	if (XwaDebug_Checkbox("Shadow from all sides", &all_sides)) {
		XwaRemasterShip_SetKeyShadowAllSides(all_sides);
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Without ship occlusion: in the key light's shadow, surfaces lose the\n"
						  "ceiling's probe light whichever way they face. Off: only when they face\n"
						  "the light.");

	ImGui::SeparatorText("Cockpit light");
	XwaFlightCockpitLightParams light;
	XwaRemasterFlight_GetCockpitLight(&light);
	ImGui::BeginDisabled(!global_illumination);
	bool changed = XwaDebug_Checkbox("Cockpit light", &light.enabled);
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("The light that the screens and lamps of cockpits and gunner seats cast\n"
						  "around them, if the import baked it. The cockpit's walls also hide the\n"
						  "light from outside: the sky, its reflections and the ambient light.");
	changed |= ImGui::SliderFloat("Brightness", &light.brightness, 0.0f,
								  AERON_SCENE_EMISSIVE_LIGHT_MAX_STRENGTH, "%.2f");
	ImGui::SetItemTooltip("1 is physically correct for the screens and lamps as they are drawn.");
	if (changed) {
		XwaRemasterFlight_SetCockpitLight(&light);
	}
	if (XwaDebug_ResetButton("Reset##cockpit_light")) {
		XwaFlightCockpitLightParams defaults;
		XwaRemasterFlight_GetCockpitLightDefault(&defaults);
		XwaRemasterFlight_SetCockpitLight(&defaults);
	}
	AeronSceneEmissiveLightStats stats;
	XwaRemasterFlight_GetCockpitLightStats(&stats);
	static const char* const states[] = {
		"no cockpit with a baked light",
		"off (brightness 0)",
		"the bake holds no light",
		"failed (see the log)",
		"on",
	};
	const char* state = !light.enabled || !global_illumination         ? "off"
						: (unsigned)stats.state < IM_ARRAYSIZE(states) ? states[stats.state]
																	   : "?";
	if (stats.emitter_count == 0 && stats.width == 0) {
		ImGui::TextDisabled("%s", state);
	} else {
		ImGui::BulletText("%s: %u emitters, lightmap %u x %u, texels of %.2f cm, %.1f MiB", state,
						  stats.emitter_count, stats.width, stats.height, (double)stats.texel_size * 100.0,
						  (double)stats.bytes / (1024.0 * 1024.0));
	}

	ImGui::SeparatorText("Ship light");
	XwaFlightShipLightParams ship_light;
	XwaRemasterFlight_GetShipLight(&ship_light);
	ImGui::BeginDisabled(!global_illumination);
	bool ship_changed = XwaDebug_Checkbox("Ship light", &ship_light.enabled);
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("The light that a ship's windows and other lit surfaces cast on the ship\n"
						  "itself, if the import baked it. The hull also hides the light from\n"
						  "outside where it covers the sky, in place of SSAO.");
	ship_changed |= ImGui::SliderFloat("Brightness##ship_light", &ship_light.brightness, 0.0f,
									   AERON_SCENE_EMISSIVE_LIGHT_MAX_STRENGTH, "%.2f");
	ImGui::SetItemTooltip("1 is physically correct for the lit surfaces as they are drawn.");
	ship_changed |= ImGui::SliderInt("Levels of detail##ship_light", &ship_light.levels, 0,
									 XWA_FLIGHT_SHIP_LIGHT_MAX_LEVELS);
	ImGui::SetItemTooltip("The light stays on this many levels of detail below the full one. A ship\n"
						  "at a level past this is drawn without it, with SSAO.");
	if (ship_changed) {
		XwaRemasterFlight_SetShipLight(&ship_light);
	}
	if (XwaDebug_ResetButton("Reset##ship_light")) {
		XwaFlightShipLightParams defaults;
		XwaRemasterFlight_GetShipLightDefault(&defaults);
		XwaRemasterFlight_SetShipLight(&defaults);
	}
	if (!ship_light.enabled || !global_illumination) {
		ImGui::TextDisabled("off");
	} else {
		ImGui::BulletText("%d ships with a baked light in the last frame",
						  XwaRemasterFlight_ShipLightCount());
	}

	ImGui::SeparatorText("Captured lighting");
	XwaRemasterCapturedLightingInfo captured;
	XwaRemasterCapturedLighting_Info(&captured);
	if (!captured.enabled) {
		ImGui::TextDisabled("Off (environment_maps.captured_lighting.enabled).");
		return;
	}
	if (XwaDebug_BeginValues("captured")) {
		XwaDebug_Value("Cubes", "%s, %d px",
					   captured.failed               ? "failed (see the log)"
					   : captured.nothing_to_capture ? "not used: nothing to capture here"
					   : !captured.ready             ? "none"
					   : captured.current            ? "current"
					   : captured.applies            ? "out of date"
													 : "kept, but not used here",
					   captured.size);
		if (captured.ready) {
			XwaDebug_Value("Signature", "%016llx", (unsigned long long)captured.signature);
		}
		XwaDebug_Value("Builds", "%u", captured.build_count);
		XwaDebug_EndValues();
	}
}

/* ---- Point lights ------------------------------------------------------------ */

static void xwa_window_point_lights(void*) {
	XwaFlightPointLightParams p;
	XwaRemasterFlight_GetPointLights(&p);
	bool changed = XwaDebug_Checkbox("Enabled", &p.enabled);
	changed |= ImGui::SliderInt("Cluster depth slices", &p.cluster_depth_slices, 4, 64);
	changed |= XwaDebug_Checkbox("Merge distant spot lights", &p.merge_spot_lights);
	ImGui::SetItemTooltip("Spot lights close together that point the same way, such as a ship's\n"
						  "engines, are shaded as one light far from them.");
	changed |= ImGui::SliderFloat("Match distance", &p.match_distance_m, 1.0f, 200.0f, "%.1f m",
								  ImGuiSliderFlags_Logarithmic);
	ImGui::SetItemTooltip("The game's lights (lasers, explosions, engines) fall off with the square\n"
						  "of the distance, and are as bright as the classic lights at this distance.");
	changed |=
		ImGui::SliderFloat("Range scale", &p.range_scale, 0.25f, 8.0f, "%.2f", ImGuiSliderFlags_Logarithmic);
	ImGui::SetItemTooltip("Multiplies the distance where each light ends.");
	changed |= ImGui::SliderFloat("Cockpit explosion scale", &p.cockpit_explosion_light_scale, 0.0f, 1.0f,
								  "%.3f", ImGuiSliderFlags_Logarithmic);
	changed |= ImGui::SliderFloat("Cockpit explosion distance", &p.cockpit_explosion_distance_m, 0.0f, 20.0f,
								  "%.1f m");
	ImGui::SetItemTooltip("In the cockpit, the scale multiplies the lights of the effects this close\n"
						  "to the eye, such as an explosion and its sparks on the player's craft. It\n"
						  "goes back to 1 at twice the distance. The sparks and smoke in the cockpit\n"
						  "aren't dimmed.");
	changed |= XwaDebug_Checkbox("Model lights", &p.model_lights);
	ImGui::SetItemTooltip("The lights in the models, in candela, and the headlight.");
	changed |= ImGui::SliderFloat("Model light scale", &p.model_light_scale, 0.1f, 100.0f, "x%.2f",
								  ImGuiSliderFlags_Logarithmic);
	ImGui::SetItemTooltip("Multiplies the models' lights, but not the headlight.");
	if (ImGui::TreeNode("Cockpit lights")) {
		for (int slot = 0; slot < XWA_SNAP_COCKPIT_LIGHT_COUNT; slot++) {
			const char* name = XwaCockpitLights_Name(slot);
			changed |= ImGui::SliderFloat(name ? name : "?", &p.cockpit_lights[slot].power_w, 0.0f, 100000.0f,
										  "%.1f W", ImGuiSliderFlags_Logarithmic);
		}
		ImGui::TextDisabled("Used with model lights. A mod's power_w replaces them.");
		ImGui::TreePop();
	}
	if (XwaDebug_ResetButton()) {
		XwaRemasterFlight_GetPointLightsDefault(&p);
		changed = true;
	}
	if (changed) {
		XwaRemasterFlight_SetPointLights(&p);
	}

	XwaFlightPointLightStats stats;
	XwaRemasterFlight_GetPointLightStats(&stats);
	ImGui::Separator();
	if (XwaDebug_BeginValues("point_lights")) {
		XwaDebug_Value("Candidates", "%u: %u valid, %u invalid, %u overflow", stats.generated_count,
					   stats.valid_count, stats.invalid_count, stats.candidate_overflow_count);
		XwaDebug_Value("Game lights", "%u culled, %u dropped", stats.culled_count, stats.dropped_count);
		XwaDebug_Value("Model lights", "%u: %u culled, %u dropped", stats.model_count,
					   stats.model_culled_count, stats.model_dropped_count);
		XwaDebug_Value("Scene", "%u accepted, %u dropped", stats.scene.submitted_light_count,
					   stats.scene.dropped_light_count);
		XwaDebug_Value("Spot lights", "%u merged into %u", stats.scene.grouped_spot_light_count,
					   stats.scene.merged_spot_light_count);
		if (stats.scene.clustered_active) {
			XwaDebug_Value("Clusters", "tile %u, grid %ux%ux%u, %.1f MiB", stats.scene.effective_tile_size,
						   stats.scene.grid_x, stats.scene.grid_y, stats.scene.grid_z,
						   (double)stats.scene.allocated_buffer_bytes / (1024.0 * 1024.0));
		} else {
			XwaDebug_Value("Clusters", "none (no lights)");
		}
		XwaDebug_EndValues();
	}
}

/* ---- Shadows ------------------------------------------------------------------ */

static void xwa_window_shadows(void*) {
	XwaFlightShadowParams p;
	XwaRemasterFlight_GetShadows(&p);
	bool changed = XwaDebug_Checkbox("Enabled", &p.enabled);
	static const char* atlas_names[] = { "1024", "2048", "4096", "8192" };
	int atlas_index = p.atlas_size == 1024 ? 0 : (p.atlas_size == 2048 ? 1 : (p.atlas_size == 8192 ? 3 : 2));
	if (ImGui::Combo("Atlas size", &atlas_index, atlas_names, 4)) {
		p.atlas_size = 1024u << atlas_index;
		changed = true;
	}
	int cascade_count = (int)p.cascade_count;
	if (ImGui::SliderInt("Cascades", &cascade_count, 1, AERON_SCENE_SHADOW_MAX_CASCADES)) {
		p.cascade_count = (uint32_t)cascade_count;
		changed = true;
	}
	static const char* fit_names[] = { "Stable sphere", "Frustum rectangle", "Scene-dependent PSSM" };
	int fit_mode = (int)p.fit_mode;
	if (ImGui::Combo("Cascade fit", &fit_mode, fit_names, 3)) {
		p.fit_mode = (uint32_t)fit_mode;
		changed = true;
	}
	changed |= ImGui::SliderFloat("Maximum distance", &p.max_distance, 4096.0f, 1048576.0f, "%.0f",
								  ImGuiSliderFlags_Logarithmic);
	changed |= XwaDebug_Checkbox("Explicit splits", &p.explicit_splits);
	if (p.explicit_splits) {
		for (int split = 0; split < AERON_SCENE_SHADOW_MAX_CASCADES - 1; split++) {
			char label[24];
			snprintf(label, sizeof label, "Split %d", split + 1);
			const float lower = split == 0 ? 0.001f : p.split_positions[split - 1] + 0.001f;
			const float upper =
				split == AERON_SCENE_SHADOW_MAX_CASCADES - 2 ? 0.999f : p.split_positions[split + 1] - 0.001f;
			ImGui::BeginDisabled(split >= (int)p.cascade_count - 1);
			changed |= ImGui::SliderFloat(label, &p.split_positions[split], lower, upper, "%.3f");
			ImGui::EndDisabled();
		}
	} else {
		changed |= ImGui::SliderFloat("Split lambda", &p.split_lambda, 0.0f, 1.0f, "%.2f");
		ImGui::SetItemTooltip("0 splits the distance evenly, 1 logarithmically.");
	}
	changed |=
		ImGui::SliderFloat("Light angular radius", &p.light_angular_radius_degrees, 0.0f, 5.0f, "%.3f deg");
	ImGui::SetItemTooltip("The larger the light, the faster shadows get softer away from what\n"
						  "casts them.");
	changed |= ImGui::SliderFloat("Largest filter radius", &p.max_filter_radius, p.pcss_min_filter_radius,
								  16.0f, "%.2f texels");
	changed |= ImGui::SliderFloat("Smallest filter radius", &p.pcss_min_filter_radius, 0.5f,
								  p.max_filter_radius, "%.2f texels");
	changed |= ImGui::SliderFloat("Normal bias", &p.normal_bias_texels, 0.0f, 4.0f, "%.2f texels");
	changed |= ImGui::SliderFloat("Depth bias", &p.depth_bias_texels, 0.0f, 4.0f, "%.2f texels");
	changed |= ImGui::SliderFloat("Cascade transition", &p.transition_fraction, 0.0f, 0.5f, "%.2f");
	ImGui::SetItemTooltip("The share of each cascade that blends into the next.");
	changed |= ImGui::SliderFloat("Distance fade", &p.distance_fade_fraction, 0.0f, 0.5f, "%.2f");
	ImGui::SetItemTooltip("The share of the maximum distance over which the shadows fade out.");
	changed |=
		ImGui::SliderFloat("Cockpit tile distance", &p.receiver_local_near_distance_m, 0.0f, 4.0f, "%.2f m");
	ImGui::SetItemTooltip("How far from the camera the cockpit's finer shadow tile reaches. 0 turns\n"
						  "it off.");
	if (XwaDebug_ResetButton()) {
		XwaRemasterFlight_GetShadowsDefault(&p);
		changed = true;
	}
	if (changed) {
		XwaRemasterFlight_SetShadows(&p);
	}

	AeronSceneDirectionalShadowStats stats;
	XwaRemasterFlight_GetShadowStats(&stats);
	ImGui::Separator();
	if (!stats.active) {
		ImGui::TextDisabled("Inactive: off, no flight scene, or no key light.");
		return;
	}
	ImGui::Text("%u cascades in a %u atlas. %u candidates, %u shadow-only dropped.", stats.cascade_count,
				stats.atlas_size, stats.candidate_count, stats.dropped_shadow_only);
	if (ImGui::BeginTable("cascades", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
		ImGui::TableSetupColumn("Cascade");
		ImGui::TableSetupColumn("Range");
		ImGui::TableSetupColumn("Receivers, draws, triangles");
		ImGui::TableSetupColumn("Units per texel");
		ImGui::TableSetupColumn("Density");
		ImGui::TableHeadersRow();
		for (uint32_t c = 0; c < stats.cascade_count; c++) {
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::Text("%u", c);
			ImGui::TableNextColumn();
			ImGui::Text("%.0f to %.0f", stats.split_near[c], stats.split_far[c]);
			ImGui::TableNextColumn();
			ImGui::Text("%u, %u, %u", stats.receiver_count[c], stats.caster_count[c],
						stats.triangle_count[c]);
			ImGui::TableNextColumn();
			ImGui::Text("%.2f x %.2f", stats.world_units_per_texel_x[c], stats.world_units_per_texel_y[c]);
			ImGui::TableNextColumn();
			ImGui::Text("%.2fx", stats.texel_density_gain[c]);
		}
		ImGui::EndTable();
	}
	if (stats.receiver_local_active) {
		ImGui::Text("Cockpit tile %u: %u draws, %u triangles", stats.receiver_local_size,
					stats.receiver_local_caster_count, stats.receiver_local_triangle_count);
	}
}

/* ---- SSAO ---------------------------------------------------------------------- */

/* A view unit is an OPT unit: 1600/65536 m, about 2.4 cm. */
static const float k_metres_per_view_unit = 1600.0f / 65536.0f;

static bool xwa_slider_view_metres(const char* label, float* view_units, float min_m, float max_m) {
	float metres = *view_units * k_metres_per_view_unit;
	if (!ImGui::SliderFloat(label, &metres, min_m, max_m, "%.3f m", ImGuiSliderFlags_Logarithmic)) {
		return false;
	}
	*view_units = metres / k_metres_per_view_unit;
	return true;
}

static void xwa_window_ssao(void*) {
	XwaFlightSsaoParams p;
	XwaRemasterFlight_GetSsao(&p);
	bool changed = false;
	int quality = p.ssao_quality;
	ImGui::RadioButton("Off", &quality, 0);
	ImGui::SameLine();
	ImGui::RadioButton("Low", &quality, 1);
	ImGui::SameLine();
	ImGui::RadioButton("High", &quality, 2);
	if (quality != p.ssao_quality) {
		p.ssao_quality = quality;
		changed = true;
	}
	int method = p.ssao_method;
	ImGui::RadioButton("GTAO", &method, AERON_SCENE_SSAO_GTAO);
	ImGui::SameLine();
	ImGui::RadioButton("Hemisphere", &method, AERON_SCENE_SSAO_HEMISPHERE);
	if (method != p.ssao_method) {
		p.ssao_method = method;
		changed = true;
	}
	const bool gtao = p.ssao_method == AERON_SCENE_SSAO_GTAO;

	changed |= ImGui::SliderFloat("Intensity", &p.ssao_intensity, 0.0f, 1.0f, "%.2f");
	changed |= xwa_slider_view_metres("Radius", &p.ssao_radius_view, 0.02f, 100.0f);
	ImGui::BeginDisabled(gtao);
	changed |= xwa_slider_view_metres("Bias", &p.ssao_bias_view, 0.0f, 6.25f);
	ImGui::EndDisabled();
	ImGui::SetItemTooltip(gtao ? "Not used by GTAO."
							   : "Keeps surfaces from shading themselves. Keep it near 1/20 of the radius.");
	changed |= ImGui::SliderFloat("Power", &p.ssao_power, 0.25f, 4.0f, "%.2f");
	ImGui::SetItemTooltip("Raises the contrast.");
	changed |= ImGui::SliderFloat("Direct light weight", &p.ssao_direct, 0.0f, 1.0f, "%.2f");
	ImGui::SetItemTooltip("How much the AO also darkens the sun's direct light. 0 darkens only the\n"
						  "ambient light, which is physically correct.");

	ImGui::SeparatorText("Radius on screen");
	changed |= ImGui::SliderFloat("Smallest", &p.ssao_min_screen_frac, 0.0f, 0.05f, "%.4f");
	ImGui::SetItemTooltip("Raises the radius on far surfaces, as a share of half the screen's width.\n"
						  "0 turns it off.");
	changed |= ImGui::SliderFloat("Largest", &p.ssao_max_screen_frac, 0.0f, 1.0f, "%.4f");
	ImGui::SetItemTooltip("Caps the radius on near surfaces, as a share of half the screen's width.\n"
						  "0 turns it off.");
	ImGui::BeginDisabled(gtao);
	changed |= ImGui::SliderFloat("Jitter", &p.ssao_sample_jitter, 0.0f, 1.0f, "%.2f");
	ImGui::EndDisabled();
	ImGui::SetItemTooltip(gtao ? "Not used by GTAO."
							   : "Varies the radius from pixel to pixel. Too much adds grain.");

	if (XwaDebug_ResetButton()) {
		XwaRemasterFlight_GetSsaoDefault(&p);
		changed = true;
	}
	if (changed) {
		XwaRemasterFlight_SetSsao(&p);
	}
}

/* ---- Hangar ----------------------------------------------------------------------- */

static void xwa_window_hangar(void*) {
	XwaFlightHangarLightingParams p;
	XwaRemasterFlight_GetHangarLighting(&p);
	bool changed = XwaDebug_Checkbox("Ceiling light", &p.enabled);
	const XwaSnapshot* snap = XwaSnapshot_Current();
	const bool in_hangar = snap && snap->flight_camera_valid && snap->flight_camera.in_hangar;
	ImGui::SameLine();
	ImGui::TextDisabled(in_hangar && p.enabled ? "(in use)" : "(not in use)");

	ImGui::BeginDisabled(!p.enabled);
	changed |= ImGui::SliderFloat3("Direction", p.direction, -1.0f, 1.0f, "%.3f");
	ImGui::SetItemTooltip("From the surface toward the light.");
	changed |= ImGui::SliderFloat("Illuminance", &p.intensity, 0.0f, 2000.0f, "%.2f W/m^2",
								  ImGuiSliderFlags_Logarithmic);
	changed |= ImGui::ColorEdit3("Color", p.color, k_hdr_color);
	ImGui::SeparatorText("Ambient light");
	changed |= ImGui::SliderFloat("From the ceiling", &p.ambient_ceiling, 0.0f, 10.0f, "%.3f");
	changed |= ImGui::SliderFloat("From the walls", &p.ambient_sides, 0.0f, 10.0f, "%.3f");
	changed |= ImGui::SliderFloat("From the floor", &p.ambient_floor, 0.0f, 10.0f, "%.3f");
	ImGui::EndDisabled();

	if (XwaDebug_ResetButton()) {
		XwaRemasterFlight_GetHangarLightingDefault(&p);
		changed = true;
	}
	if (changed) {
		XwaRemasterFlight_SetHangarLighting(&p);
	}
}

/* ---- XWA rows of the Environment window ---------------------------------------------- */

/* Shows the altitude of the player's craft, to help choose the `altitude` of a
 * fog layer. It's measured along the layer's `up`, or along the world's +Z
 * when the fog has no layer. `fog` can be NULL. */
static void xwa_altitude_row(const AeronEnvironmentFog* fog) {
	const XwaSnapshot* snap = XwaSnapshot_Current();
	if (!snap || snap->scene_kind != XWA_SCENE_FLIGHT || !snap->flight_camera_valid ||
		snap->flight_camera.in_hangar) {
		return;
	}
	const XwaFlightCamera& cam = snap->flight_camera;
	const XwaFlightObject* craft = cam.player_obj_idx >= 0
									   ? XwaSnapshot_FlightObjectAtSlot(snap, (uint32_t)cam.player_obj_idx)
									   : nullptr;
	const int32_t* position = craft ? craft->world_pos : cam.world_pos;
	const AeronEnvironmentFogLayer* layer =
		fog && fog->enabled && fog->layer.side != AERON_ENV_FOG_LAYER_NONE ? &fog->layer : nullptr;
	static const float world_up[3] = { 0.0f, 0.0f, 1.0f };
	const float* up = layer ? layer->up : world_up;
	double altitude = 0.0;
	double length2 = 0.0;
	for (int axis = 0; axis < 3; axis++) {
		altitude += (double)position[axis] * (double)up[axis];
		length2 += (double)up[axis] * (double)up[axis];
	}
	altitude /= std::sqrt(length2) * (double)AERON_OPT_UNITS_PER_METER;
	if (layer) {
		const double past = layer->side == AERON_ENV_FOG_LAYER_ABOVE ? altitude - layer->altitude_m
																	 : layer->altitude_m - altitude;
		const double share = past / (double)layer->fade_m;
		ImGui::Text("Altitude: %.0f m, %.0f%% into the fog layer", altitude,
					100.0 * (share < 0.0   ? 0.0
							 : share > 1.0 ? 1.0
										   : share));
	} else {
		ImGui::Text("Altitude: %.0f m", altitude);
	}
	ImGui::SetItemTooltip("The altitude of the player's craft, along %s.\n"
						  "Use it to choose the altitude of a fog layer.",
						  layer ? "the layer's up" : "the world's +Z");
}

extern "C" void XwaRemasterDebugTools_EnvironmentRows(void* user) {
	(void)user;
	int authored = XwaRemasterEnvironment_AuthoredEnvironments();
	if (XwaDebug_Checkbox("Authored environments", &authored)) {
		XwaRemasterEnvironment_SetAuthoredEnvironments(authored);
	}
	ImGui::SetItemTooltip("Off: every region uses the classic path.");

	XwaEnvironmentSelection selection;
	char mission[128];
	if (XwaRemasterEnvironment_LastSelection(&selection, mission, sizeof mission)) {
		ImGui::Text("Mission: %s, region %u", mission[0] ? mission : "none", (unsigned)selection.region);
		char key[XWA_ENV_MISSION_KEY_MAX];
		if (mission[0] && XwaRemasterEnvironment_NormalizeMissionKey(mission, key, sizeof key)) {
			ImGui::Text("Manifest key: %s", key);
			ImGui::SetItemTooltip("The key of the mission's xwa.missions entry in the manifest.");
			ImGui::SameLine();
			if (ImGui::SmallButton("Copy")) {
				ImGui::SetClipboardText(key);
			}
			const char* prepared = XwaRemasterEnvironment_PreparedMissionKey();
			if (strcmp(prepared, key) != 0) {
				ImGui::Text("Prepared key: %s", prepared[0] ? prepared : "none");
			}
		}
		ImGui::Text("Selection: %s%s%s", XwaRemasterEnvironment_ModeName(selection.mode),
					selection.reference ? ", environment " : "",
					selection.reference ? selection.reference->environment : "");
		if (selection.fallback != XWA_ENV_FALLBACK_NONE) {
			ImGui::Text("Fallback: %s", XwaRemasterEnvironment_FallbackName(selection.fallback));
		}
		const AeronPreparedEnvironment* environment =
			selection.mode == XWA_ENV_MODE_AUTHORED
				? XwaRemasterEnvironment_RegionEnvironment(selection.region)
				: nullptr;
		xwa_altitude_row(environment ? &environment->settings.fog : nullptr);
		const XwaEnvironmentBackdropRule* backdrops = selection.backdrops;
		if (backdrops && backdrops->mode == XWA_ENV_BACKDROPS_KEEP) {
			ImGui::Text("Backdrops kept. Hidden: %s. Shown: %s.",
						backdrops->hide_all     ? "all"
						: backdrops->hide_count ? "a list"
												: "none",
						backdrops->show_all     ? "all"
						: backdrops->show_count ? "a list"
												: "none");
			ImGui::Text("Lights of the hidden backdrops: %s",
						backdrops->remove_hidden_lights ? "removed, except suns" : "kept");
			ImGui::Text("Backdrop lights other than suns: x %.2f", (double)backdrops->light_scale);
			ImGui::Text("Suns: %s", backdrops->replace_suns ? "the environment's" : "the mission's");
			ImGui::Text("Captured lighting: %s", backdrops->own_cubes ? "not used" : "used");
		}
	}

	ImGui::SeparatorText("Capture");
	static const int face_sizes[] = { 1024, 2048, 4096 };
	static int face_index = 1;
	static float sun_radius = XWA_ENV_CAPTURE_DEFAULT_SUN_RADIUS;
	ImGui::Combo("Face size", &face_index,
				 "1024\0"
				 "2048\0"
				 "4096\0");
	ImGui::SliderFloat("Sun angular radius", &sun_radius, 0.01f, 5.0f, "%.2f deg");
	const char* reason = nullptr;
	const bool available = XwaRemasterEnvCapture_Available(XwaSnapshot_Current(), &reason) != 0;
	const bool pending = XwaRemasterEnvCapture_Pending() != 0;
	ImGui::BeginDisabled(!available || pending);
	if (ImGui::Button(pending ? "Capture pending" : "Capture region")) {
		XwaRemasterEnvCapture_Request(face_sizes[face_index], sun_radius);
	}
	ImGui::EndDisabled();
	ImGui::SetItemTooltip("Saves the region's HD sky for environment_bake --capture. It runs on the\n"
						  "next HD flight frame.");
	if (!available && reason) {
		ImGui::SameLine();
		ImGui::TextDisabled("(%s)", reason);
	}
	const char* status = XwaRemasterEnvCapture_Status();
	if (status[0]) {
		ImGui::TextWrapped("Last capture: %s", status);
	}
}

void XwaDebugLighting_Register(void) {
	XwaDebug_AddWindow(XWA_DEBUG_MENU_LIGHTING, "Calibration", xwa_window_calibration, 440, 0);
	/* Aeron's Environment window, added now so that it is in the menu before
	 * the first flight creates the environment library. */
	AeronEnvironmentLibrary_RegisterDebugTool(nullptr, XwaRemasterDebugTools_EnvironmentRows, nullptr);
	XwaDebug_AddWindow(XWA_DEBUG_MENU_LIGHTING, "Probes", xwa_window_probes, 440, 0);
	XwaDebug_AddWindow(XWA_DEBUG_MENU_LIGHTING, "Point Lights", xwa_window_point_lights, 440, 0);
	XwaDebug_AddWindow(XWA_DEBUG_MENU_LIGHTING, "Shadows", xwa_window_shadows, 480, 0);
	XwaDebug_AddWindow(XWA_DEBUG_MENU_LIGHTING, "SSAO", xwa_window_ssao, 420, 0);
	XwaDebug_AddWindow(XWA_DEBUG_MENU_LIGHTING, "Hangar", xwa_window_hangar, 420, 0);
}
