#ifndef XWA_REMASTER_FLIGHT_H
#define XWA_REMASTER_FLIGHT_H

/*
 * Flight-scene HD driver: renders the captured flight frame —
 * craft/static/projectile OPT models, the
 * player cockpit, region backdrops, queued billboards and engine
 * glows — as a full-frame AeronScene3D-class pass, replicating the
 * classic pipeline's transforms exactly:
 *
 *   - object->eye basis mirrors FVIEW_ComputeObjectViewMatrix: the
 *     object matrix rows are (side, up, -fwd) and the compose reads
 *     them in (R0, R2, R1) order against the camera rows;
 *   - projection preserves the captured classic vertical framing and
 *     center offsets, then derives horizontal field of view from the
 *     renderer's full output aspect (vertical-constant / Hor+);
 *   - backdrop quads and glow fans replay engine-resolved geometry;
 *     billboards unproject their captured screen placement through
 *     the same focal, with the classic (tex_dim*size)>>9 extents.
 *
 * Consumes xwa_snapshot.h channels + the shared craft policy
 * (ship.c) and asset resolver only.
 */

#include "aeron/render.h"
#include "aeron/scene/scene3d.h"
#include "aeron/scene/settings.h"
#include "aeron/scene/view_rig.h"
#include "aeron/vfs.h"
#include "aeron/xr.h"
#include "xwa_remaster/assets.h"
#include "xwa_remaster/environment.h"
#include "xwa_remaster/lit_explosions.h"
#include "xwa_runtime/snapshot/snapshot.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Common scene settings are loaded from Aeron's Scene3D defaults, then mutated
 * live by the debug inspector or user menu. Distances are native view units. */
typedef AeronSceneSsaoSettings XwaFlightSsaoParams;

int XwaRemasterFlight_InitConfig(AeronVfs* vfs);
/* Returns the required shipped presentation baseline loaded by InitConfig. */
void XwaRemasterFlight_GetPresentationDefaults(AeronSampleCount* msaa_samples, int* hdr_output);
void XwaRemasterFlight_GetSsao(XwaFlightSsaoParams* out);
void XwaRemasterFlight_SetSsao(const XwaFlightSsaoParams* in);
void XwaRemasterFlight_GetSsaoDefault(XwaFlightSsaoParams* out);

typedef AeronSceneShadowSettings XwaFlightShadowParams;

/* Debug override of objects' material animation state (debug tools): when
 * enabled, the player's target (or every object) shows these values. */
typedef struct XwaFlightMaterialAnimOverride {
	int enabled;
	int all_objects;
	uint32_t damage_stage; /* 0-3 */
	uint32_t energy;       /* 0-3 */
	uint32_t state_mask;
} XwaFlightMaterialAnimOverride;
void XwaRemasterFlight_GetMaterialAnimOverride(XwaFlightMaterialAnimOverride* out);
void XwaRemasterFlight_SetMaterialAnimOverride(const XwaFlightMaterialAnimOverride* in);
/* The player's material states this frame, bit per AERON_ANIM_STATE_*. */
uint32_t XwaRemasterFlight_GetPlayerMaterialStates(void);

void XwaRemasterFlight_GetShadows(XwaFlightShadowParams* out);
void XwaRemasterFlight_SetShadows(const XwaFlightShadowParams* in);
void XwaRemasterFlight_GetShadowsDefault(XwaFlightShadowParams* out);
void XwaRemasterFlight_GetShadowAtlasDebug(int* enabled, int* cascade);
void XwaRemasterFlight_SetShadowAtlasDebug(int enabled, int cascade);
void XwaRemasterFlight_GetShadowStats(AeronSceneDirectionalShadowStats* out);

/* The Global Illumination switch of the Video options
 * (`global_illumination.enabled` in remaster/config.yaml). When it is off,
 * no probe set is placed, and no cockpit and no ship takes its baked light,
 * as with the Probes, Cockpit light and Ship light debug switches all
 * off. */
int XwaRemasterFlight_GlobalIllumination(void);
void XwaRemasterFlight_SetGlobalIllumination(int enabled);

/* Debug switches. The Probes switch turns model probes on or off (on by
 * default). When it is off, no probe set is placed. The ShowProbes switch
 * draws the probe outlines (off by default). */
void XwaRemasterFlight_SetProbes(int enabled);
int XwaRemasterFlight_Probes(void);
void XwaRemasterFlight_SetShowProbes(int show);
int XwaRemasterFlight_ShowProbes(void);

/* Debug control: multiplies the light of every probe set, 1 by default
 * (AeronScene_SetProbeLight). */
void XwaRemasterFlight_SetProbeLight(float scale);
float XwaRemasterFlight_ProbeLight(void);

/* A probe set placed by the last flight frame, for the debug rows. It is a
 * copy, so it stays valid after the model's mesh is released. */
typedef struct XwaFlightProbeSetInfo {
	char model[64];
	uint16_t slot; /* the owner object's slot */
	uint32_t probe_count;
	uint32_t grid_resolution[3];
	float intensity; /* the set's own, without the probe light scale */
	uint64_t bytes;
} XwaFlightProbeSetInfo;

uint32_t XwaRemasterFlight_ProbeSets(const XwaFlightProbeSetInfo** out);

/* Artificial ceiling light used only during the enclosed hangar scene.
 * Direction follows XwaDirLight's surface-to-light world convention. */
typedef struct XwaFlightHangarLightingParams {
	int enabled;
	float direction[3];
	float intensity;
	float color[3]; /* sRGB directional-light color */
	float ambient_ceiling;
	float ambient_sides;
	float ambient_floor;
} XwaFlightHangarLightingParams;

void XwaRemasterFlight_GetHangarLighting(XwaFlightHangarLightingParams* out);
void XwaRemasterFlight_SetHangarLighting(const XwaFlightHangarLightingParams* in);
void XwaRemasterFlight_GetHangarLightingDefault(XwaFlightHangarLightingParams* out);

/* Camera exposure (remaster/config.yaml `exposure:` mapping + the debug
 * inspector). Fixed, the image is exposed at ev100 - compensation. Metered,
 * the flight scene meters it from its image (AeronScene_SetAutoExposure). */
typedef struct XwaFlightExposureParams {
	int metered;
	float ev100;        /* fixed mode, and the anchor of partial metering */
	float compensation; /* EV added to brightness */
	float metering;     /* 0 = ev100, 1 = the metered EV */
	float min_ev100;
	float max_ev100;
	float brighten_speed; /* per second, when the scene gets darker */
	float darken_speed;   /* per second, when the scene gets brighter */
	float low_percent;
	float high_percent;
	float sky_weight;
	float near_weight;   /* geometry nearer than near_distance: the cockpit */
	float near_distance; /* metres */
	float edge_weight;
	int max_channel; /* meter the largest of r, g and b instead of luminance */
	int freeze;      /* keep the current EV; debug only, not in the file */
} XwaFlightExposureParams;

void XwaRemasterFlight_GetExposure(XwaFlightExposureParams* out);
void XwaRemasterFlight_SetExposure(const XwaFlightExposureParams* in);
void XwaRemasterFlight_GetExposureDefault(XwaFlightExposureParams* out);
/* The exposure the tonemap applies to scene values
 * (AeronScenePresent_ExposureFromEv100): the fixed one, or the newest the
 * meter read back. 1 before the configuration loads. */
float XwaRemasterFlight_Exposure(void);
/* XwaLitExplosions_SetFixedLight with the current settings. */
void XwaRemasterFlight_SetFixedExplosionLight(AeronScene3D* scene, const float world_to_view[9]);
/* Logs how many instances and triangles the last frame drew at each level
 * of detail (the film benchmark). */
void XwaRemasterFlight_LogLodStats(void);
/* Logs counts for the last flight render: the instances, shadow casters,
 * lights and billboards of the scene, then the instances drawn and the draw
 * calls of each view. */
void XwaRemasterFlight_LogFrameStats(void);
/* The debug view drawn in place of the flight image
 * (AeronScenePresentDebugView): the image, false colour, or the meter's
 * weights. Debug only, not in the settings. */
int XwaRemasterFlight_PresentDebugView(void);
void XwaRemasterFlight_SetPresentDebugView(int view);
/* The flight scene's newest metering; 0 when there is none. */
int XwaRemasterFlight_GetExposureReadout(AeronSceneExposureReadout* out);
/* Returns whether the exposure is metered and the meter's values of the
 * first render haven't come back from the GPU yet. They take two presented
 * frames. Until then XwaRemasterFlight_Exposure gives the fixed exposure,
 * which is not the one the frame was drawn with. */
int XwaRemasterFlight_ExposureReadoutPending(void);
/* The fixed exposure of a view lit by its own lights (the CMD display, the
 * model preview): its brightest directional light metered as incident
 * light, EV100 = log2(E * 100 / 250) with E in lux, minus the compensation.
 * Without a light, ev100 - compensation. */
struct XwaRemasterDirLight;
float XwaRemasterFlight_LightMeterExposure(const struct XwaRemasterDirLight* lights, uint32_t count);

/* The default values of a cockpit light, from
 * point_lights.cockpit_lights. The light is a Blender point light of
 * `power_w` watts, at `position_m` from the seat's eye along the craft's
 * axes (X right, Y up, Z forward). `color` is linear. When `has_color` is 0,
 * the light uses the game's colour. Each key that the mod's
 * cockpit_lights section sets replaces the value here
 * (XwaCockpitLight.mod_*). */
typedef struct XwaFlightCockpitLight {
	float position_m[3];
	int has_color;
	float color[3];
	float power_w; /* 0 turns the light off */
} XwaFlightCockpitLight;

/* The default headlight, from point_lights.headlights. It is a Blender
 * area light of `power_w` watts, at `position_m` from the seat's eye along
 * the craft's axes (X right, Y up, Z forward), pointing along the nose.
 * `color` is linear. `angle_degrees` is where the cone ends, from the nose;
 * 0 for a one-sided light. Each key that the mod's headlights section sets
 * replaces the value here (XwaHeadlight.mod_*). */
typedef struct XwaFlightHeadlight {
	float position_m[3];
	float color[3];
	float power_w; /* 0 turns the light off */
	float angle_degrees;
} XwaFlightHeadlight;

/* Point-light knobs (remaster/config.yaml `point_lights:` mapping + the debug
 * inspector). The classic SOURCE laws fix each light's color and classic
 * intensity; the scene evaluates them as physical sphere lights as bright
 * as the classic law at match_distance_m (XwaRemasterShip_ScenePointLight). */
typedef struct XwaFlightPointLightParams {
	int enabled;
	int cluster_depth_slices;
	int cluster_debug;
	/* Shade spot lights that point the same way close together, such as a
	 * ship's engines, as one light far from them
	 * (AeronSceneClusteredLightDesc.merge_spot_lights). */
	int merge_spot_lights;
	float match_distance_m; /* metres at which a light is as bright as the classic law */
	float range_scale;      /* multiplies the derived falloff range */
	/* While the cockpit is drawn, the light of an explosion up to
	 * cockpit_explosion_distance_m from the eye is multiplied by
	 * cockpit_explosion_light_scale. From there to twice that distance,
	 * the scale goes back up to 1. These are the explosions of hits on the
	 * player's craft, whose lights would wash out the cockpit. */
	float cockpit_explosion_light_scale;
	float cockpit_explosion_distance_m;
	int model_lights; /* lights authored in models, and the headlight */
	/* Multiplies the lights authored in models, to find a calibration by
	 * eye; debug only, not in the settings. 1 by default. */
	float model_light_scale;
	/* The cockpit lights, by slot. They are only used when
	 * model_lights is on. When it is off, the game's own lights are used. */
	XwaFlightCockpitLight cockpit_lights[XWA_SNAP_COCKPIT_LIGHT_COUNT];
	/* Only used when model_lights is on. */
	XwaFlightHeadlight headlight;
} XwaFlightPointLightParams;

/* The game's light candidates, the models' lights, and those of both whose
 * reach misses the view (culled) or that rank below the scene's capacity
 * (dropped); the rest are submitted. */
typedef struct XwaFlightPointLightStats {
	uint32_t generated_count;
	uint32_t valid_count;
	uint32_t invalid_count;
	uint32_t candidate_overflow_count;
	uint32_t model_count;
	uint32_t culled_count, model_culled_count;
	uint32_t dropped_count, model_dropped_count;
	AeronSceneClusteredLightStats scene;
} XwaFlightPointLightStats;

/* The light of an emitter of particles (XWA_EFFECT_POINT_LIGHT_PARTICLES) at
 * `pos`, in scene units, times `scale`. Returns -1 when model lights are off
 * and the original game's light must be drawn instead, 0 when it gives no
 * light, and 1 when `out` holds it. */
struct XwaEffectPointLight;
int XwaRemasterFlight_EmitterLight(const struct XwaEffectPointLight* light, const float pos[3], float scale,
								   float exposure, AeronSceneLight* out);

void XwaRemasterFlight_GetPointLights(XwaFlightPointLightParams* out);
void XwaRemasterFlight_SetPointLights(const XwaFlightPointLightParams* in);
void XwaRemasterFlight_GetPointLightsDefault(XwaFlightPointLightParams* out);
void XwaRemasterFlight_GetPointLightStats(XwaFlightPointLightStats* out);

/* The light that the screens and lamps of cockpits and gunner seats cast
 * around them (`cockpit_light:` in remaster/config.yaml). The debug UI can
 * change it while the game runs. */
typedef struct XwaFlightCockpitLightParams {
	int enabled;
	float brightness; /* 0 to AERON_SCENE_EMISSIVE_LIGHT_MAX_STRENGTH */
} XwaFlightCockpitLightParams;

void XwaRemasterFlight_GetCockpitLight(XwaFlightCockpitLightParams* out);
void XwaRemasterFlight_SetCockpitLight(const XwaFlightCockpitLightParams* in);
void XwaRemasterFlight_GetCockpitLightDefault(XwaFlightCockpitLightParams* out);
/* The cockpit light in the last flight frame. */
void XwaRemasterFlight_GetCockpitLightStats(AeronSceneEmissiveLightStats* out);

/* The light that a ship's lit surfaces, such as its windows, cast on the
 * ship itself (`ship_light:` in remaster/config.yaml). Only the models
 * whose import baked that light have it. The debug UI can change it while
 * the game runs. */
typedef struct XwaFlightShipLightParams {
	int enabled;
	float brightness; /* 0 to AERON_SCENE_EMISSIVE_LIGHT_MAX_STRENGTH */
	/* The light stays on this many levels of detail below the full one,
	 * from 0 to XWA_FLIGHT_SHIP_LIGHT_MAX_LEVELS. */
	int levels;
} XwaFlightShipLightParams;

/* The bake gives the light to the two levels of detail that keep the full
 * level's vertices. The last level, for a ship a few pixels across, has
 * none. */
#define XWA_FLIGHT_SHIP_LIGHT_MAX_LEVELS 2

void XwaRemasterFlight_GetShipLight(XwaFlightShipLightParams* out);
void XwaRemasterFlight_SetShipLight(const XwaFlightShipLightParams* in);
void XwaRemasterFlight_GetShipLightDefault(XwaFlightShipLightParams* out);
/* The number of instances that took a ship light in the last flight
 * frame. */
int XwaRemasterFlight_ShipLightCount(void);

/* Mesh-texture filtering shared by the base-color, normal,
 * metallic-roughness and emissive atlases. Loaded from remaster/config.yaml's
 * `texture_filtering:` mapping and live-editable in the debug UI. */
typedef struct XwaFlightTextureFilteringParams {
	int anisotropic;
	float max_anisotropy;
} XwaFlightTextureFilteringParams;

/* Settings for far laser bolts (`projectiles:` in remaster/config.yaml).
 * The debug UI can change them while the game runs. */
typedef struct XwaFlightProjectileParams {
	/* Bolts thinner than this on screen, in render pixels, are drawn this
	 * wide, with their light spread over the wider strip
	 * (AeronScene_SetEmissionMinWidth). 0 is off. */
	float min_width_px;
	/* Bolts thinner than this on screen, in pixels of a 1080-line view,
	 * are dimmed by (width / fade_width_px)^fade_power
	 * (AeronScene_SetEmissionFade). 0 is off. */
	float fade_width_px;
	float fade_power;
	/* How bright projectiles are drawn, and how much light the bloom gets
	 * from them, as multiples of their converted emission
	 * (AeronScene_SetEmissionLight). */
	float emission_scale;
	float bloom_scale;
	/* Debug only, not in the config: draw projectiles at bloom_scale, so
	 * that their bloom comes from the scene, as for any other light, and
	 * not from the bloom draw of AeronScene_DrawEmissionBloom. */
	int bloom_from_scene;
} XwaFlightProjectileParams;

/* Levels of detail (debug UI): model_lod.max_error, in pixels of a
 * 1080-line view, and the tint by level (AeronScene_SetLodTint). Edits
 * aren't saved. */
typedef struct XwaFlightLodParams {
	float max_error;
	int tint;
} XwaFlightLodParams;

void XwaRemasterFlight_GetLod(XwaFlightLodParams* out);
void XwaRemasterFlight_SetLod(const XwaFlightLodParams* in);

/* Volume explosions (volume_explosions.h): whether the volume layers of the
 * effects are drawn as volumes (effects.volume_explosions), and a
 * scale on their size (effects.volume_explosion_size). Edits aren't saved. */
typedef struct XwaFlightVolumeExplosionParams {
	int enabled;
	float size;
} XwaFlightVolumeExplosionParams;

void XwaRemasterFlight_GetVolumeExplosions(XwaFlightVolumeExplosionParams* out);
void XwaRemasterFlight_SetVolumeExplosions(const XwaFlightVolumeExplosionParams* in);
void XwaRemasterFlight_GetVolumeExplosionsDefault(XwaFlightVolumeExplosionParams* out);

/* For the debug UI. Edits aren't saved. */
void XwaRemasterFlight_GetLitExplosions(XwaLitExplosionParams* out);
void XwaRemasterFlight_SetLitExplosions(const XwaLitExplosionParams* in);
void XwaRemasterFlight_GetLitExplosionsDefault(XwaLitExplosionParams* out);

void XwaRemasterFlight_GetProjectiles(XwaFlightProjectileParams* out);
void XwaRemasterFlight_SetProjectiles(const XwaFlightProjectileParams* in);
void XwaRemasterFlight_GetProjectilesDefault(XwaFlightProjectileParams* out);

void XwaRemasterFlight_GetTextureFiltering(XwaFlightTextureFilteringParams* out);
void XwaRemasterFlight_SetTextureFiltering(const XwaFlightTextureFilteringParams* in);
void XwaRemasterFlight_GetTextureFilteringDefault(XwaFlightTextureFilteringParams* out);

/* Motion-blur knobs (remaster/config.yaml `motion_blur:` mapping + the debug
 * inspector) — the TIE set. Velocity derives from the prev/curr
 * snapshot pair and is normalized to XWA's original 32 ms logical
 * flight frame; the scene owns the velocity prepass + reconstruct. */
typedef struct XwaFlightMotionBlurParams {
	int quality;         /* 0 = off, 1 = low, 2 = high */
	float shutter;       /* fraction of the original logical frame (0.5 = 180deg) */
	int camera_blur;     /* fold camera rotation/translation into velocity */
	int pause_keep_blur; /* keep blurring while the sim is paused */
	int velocity_viz;    /* false-color velocity debug overlay */
} XwaFlightMotionBlurParams;

/* The bloom draws with bloom.intensity times the player's bloom amount
 * (video.bloom_amount, 1 by default). The amount also scales the glow of
 * projectiles, because their extra bloom light goes into the same bloom
 * image. The debug inspector changes the intensity. */
float XwaRemasterFlight_BloomAmount(void);
void XwaRemasterFlight_SetBloomAmount(float amount);
float XwaRemasterFlight_BloomIntensity(void);
void XwaRemasterFlight_SetBloomIntensity(float intensity);

void XwaRemasterFlight_GetMotionBlur(XwaFlightMotionBlurParams* out);
void XwaRemasterFlight_SetMotionBlur(const XwaFlightMotionBlurParams* in);

/* Procedural hyperspace-tunnel settings loaded from remaster/config.yaml and
 * live-editable through the debug inspector. The preview override affects
 * rendering only; it never changes the captured flight simulation state. */
typedef struct XwaFlightHyperspaceTunnelParams {
	float travel_speed;
	float rotation_speed;
	float noise_scale;
	float brightness;
	float highlight_strength;
	float focal_length;
	float twist;
	float cap_radius;
	float cap_falloff;
	float mesh_ambient_strength;
	float mesh_environment_roughness;
	float mesh_key_strength;
	float dark_color[3];
	float body_color[3];
	float highlight_color[3];
	float cap_color[3];
} XwaFlightHyperspaceTunnelParams;

void XwaRemasterFlight_GetHyperspaceTunnel(XwaFlightHyperspaceTunnelParams* out);
void XwaRemasterFlight_SetHyperspaceTunnel(const XwaFlightHyperspaceTunnelParams* in);
void XwaRemasterFlight_GetHyperspaceTunnelDefault(XwaFlightHyperspaceTunnelParams* out);

/* Star streaks of the hyperspace entry and exit (docs/hd_hyperspace_jump.md),
 * loaded from the `hyperspace_jump` section of remaster/config.yaml and
 * live-editable through the debug inspector. */
typedef struct XwaFlightHyperspaceJumpParams {
	int star_count;
	float streak_brightness;
	float whiteout_brightness;
	float brightness_range;
	float streak_width_px;
	float width_from_brightness;
	float width_variation;
	float head_widening;
	float radial_widening;
	float tail_taper;
	float head_taper;
	float taper_variation;
	float glow_strength;
	float glow_width;
	float tail_brightness;
	float tail_color[3];
	float stretch_scale;
	float white_fade_seconds;
	float tunnel_entry_brightness;
	float tunnel_settle_seconds;
	float mesh_light_strength;
	float mesh_light_start;
	float mesh_light_curve;
	float tint[3];
	/* The scene warp (docs/hd_hyperspace_jump.md, Scene warp). */
	float warp_start;
	float warp_end;
	float warp_curve;
	float warp_distance_m;
	float warp_sky_zoom;
	float warp_smear;
	float warp_sky_highlights;
	float warp_reveal_softness;
	int warp_taps;
	int warp_sky_taps;
	/* 1: the sky passes run at half the output resolution. */
	int warp_sky_half_resolution;
	/* 0: the exit plays the entry backward. 1: the exit carries on forward,
	   so the streaks shrink toward the camera and the scene comes in toward
	   it. */
	int exit_forward;
} XwaFlightHyperspaceJumpParams;

void XwaRemasterFlight_GetHyperspaceJump(XwaFlightHyperspaceJumpParams* out);
void XwaRemasterFlight_SetHyperspaceJump(const XwaFlightHyperspaceJumpParams* in);
void XwaRemasterFlight_GetHyperspaceJumpDefault(XwaFlightHyperspaceJumpParams* out);

/* The camera in the player's hyperspace jump (docs/hd_hyperspace_jump.md,
 * Camera). The normal jump uses the `hyperspace_camera` section of
 * remaster/config.yaml. A look has its own `camera` group. The look's shake
 * gradually replaces the normal one between its shake_start and shake_full,
 * and its jolt replaces the normal one. Fractions of the tunnel go from 0,
 * when the tunnel appears, to 1, when it ends. */
typedef struct XwaFlightHyperspaceCameraParams {
	/* The camera shake in the tunnel. The cockpit moves with the camera.
	   These are how far the camera turns at full strength, in degrees, how
	   fast it shakes (1 is the normal speed), when the shake starts and when
	   it reaches full strength. */
	float shake_degrees;
	float shake_speed;
	float shake_start;
	float shake_full;
	/* The number of kicks per second. */
	float kick_rate;
	/* The jolt when the craft comes out of hyperspace. These are how far the
	   camera turns at the jolt's peak, in degrees, how long after the start
	   of the exit the jolt hits, and how fast it settles, in seconds. */
	float jolt_degrees;
	float jolt_delay;
	float jolt_time;
} XwaFlightHyperspaceCameraParams;

void XwaRemasterFlight_GetHyperspaceCamera(XwaFlightHyperspaceCameraParams* out);
void XwaRemasterFlight_SetHyperspaceCamera(const XwaFlightHyperspaceCameraParams* in);
void XwaRemasterFlight_GetHyperspaceCameraDefault(XwaFlightHyperspaceCameraParams* out);

/* Other looks of the player's jump, loaded from the `hyperspace_looks`
 * section of remaster/config.yaml and live-editable through the debug
 * inspector. A mission picks a look for jumps to a given region. In the
 * tunnel, the look's colours spread from the far end of the tunnel toward the
 * camera, behind an uneven glowing edge. The exit uses the look's colours,
 * and the start of the jump looks normal. In the tunnel, the look's camera
 * shake gradually replaces the normal one. At the exit, its jolt replaces the
 * normal one. */
#define XWA_FLIGHT_HYPERSPACE_LOOKS_MAX 8
#define XWA_FLIGHT_HYPERSPACE_LOOK_NAME_MAX 32

typedef struct XwaFlightHyperspaceLookParams {
	/* The tunnel's colours where the look has spread, as in
	   XwaFlightHyperspaceTunnelParams. */
	float dark_color[3];
	float body_color[3];
	float highlight_color[3];
	float cap_color[3];
	/* The edge of the area that the look's colours have reached: its colour,
	   its thickness, how far its bumps reach ahead, how many bumps there are,
	   and how much they twist. */
	float edge_color[3];
	float edge_width;
	float front_noise;
	float front_noise_scale;
	float front_warp;
	/* The colours of the streaks when the player comes out of hyperspace, as
	   in XwaFlightHyperspaceJumpParams. */
	float tint[3];
	float tail_color[3];
	/* When the look's colours start to spread and when they fill the tunnel,
	   as fractions of the time in the tunnel: 0 when the tunnel appears, 1
	   when it ends. */
	float blend_start;
	float blend_end;
	XwaFlightHyperspaceCameraParams camera;
} XwaFlightHyperspaceLookParams;

int XwaRemasterFlight_HyperspaceLookCount(void);
/* The name of look `index`, or NULL. */
const char* XwaRemasterFlight_HyperspaceLookName(int index);
/* The index of the look named `name`, or -1. */
int XwaRemasterFlight_FindHyperspaceLook(const char* name);
void XwaRemasterFlight_GetHyperspaceLook(int index, XwaFlightHyperspaceLookParams* out);
void XwaRemasterFlight_SetHyperspaceLook(int index, const XwaFlightHyperspaceLookParams* in);
void XwaRemasterFlight_GetHyperspaceLookDefault(int index, XwaFlightHyperspaceLookParams* out);

/* The debug preview of hyperspace. It replaces what the flight scene shows,
 * never the simulation state. Map mode and real hyperspace come first. */
typedef enum XwaFlightHyperspacePreview {
	XWA_FLIGHT_HYPERSPACE_PREVIEW_OFF = 0,
	XWA_FLIGHT_HYPERSPACE_PREVIEW_TUNNEL = 1,     /* the tunnel alone */
	XWA_FLIGHT_HYPERSPACE_PREVIEW_JUMP_CYCLE = 2, /* entry, tunnel, exit, normal flight, on a loop */
} XwaFlightHyperspacePreview;

void XwaRemasterFlight_SetHyperspacePreview(XwaFlightHyperspacePreview mode);
XwaFlightHyperspacePreview XwaRemasterFlight_GetHyperspacePreview(void);
/* Playback speed of the preview, 0.05 to 1. */
void XwaRemasterFlight_SetHyperspacePreviewSpeed(float speed);
float XwaRemasterFlight_GetHyperspacePreviewSpeed(void);
/* The look that the preview draws, or -1 for the normal look. */
void XwaRemasterFlight_SetHyperspacePreviewLook(int index);
int XwaRemasterFlight_GetHyperspacePreviewLook(void);
/* How far through the tunnel the tunnel preview is, from 0 to 1. That
   preview never ends, so this sets how far the look has spread and how strong
   the camera shake is. */
void XwaRemasterFlight_SetHyperspacePreviewLookBlend(float blend);
float XwaRemasterFlight_GetHyperspacePreviewLookBlend(void);

/* What the scene warp shows during the entry and the exit. The debug views
 * replace the image. */
typedef enum XwaFlightHyperspaceWarpView {
	XWA_FLIGHT_HYPERSPACE_WARP_VIEW_IMAGE = 0,
	XWA_FLIGHT_HYPERSPACE_WARP_VIEW_KEEP_MASK = 1, /* the keep mask in red over the image */
	XWA_FLIGHT_HYPERSPACE_WARP_VIEW_SKY = 2,       /* the warped sky alone */
	XWA_FLIGHT_HYPERSPACE_WARP_VIEW_REVEAL = 3,    /* the black reveal as grey levels */
	XWA_FLIGHT_HYPERSPACE_WARP_VIEW_COUNT = 4,
} XwaFlightHyperspaceWarpView;

void XwaRemasterFlight_SetHyperspaceWarpView(XwaFlightHyperspaceWarpView view);
XwaFlightHyperspaceWarpView XwaRemasterFlight_GetHyperspaceWarpView(void);

/* FSR controls exposed by the debug inspector. The user menu persists only
 * the mode; sharpness and debug visualization remain session-only. */
typedef struct XwaFlightTemporalParams {
	AeronTemporalMode mode;
	float sharpness;
	int debug_view;
} XwaFlightTemporalParams;

typedef struct XwaFlightTemporalStats {
	int render_width;
	int render_height;
	int output_width;
	int output_height;
	int history_reset_active;
	uint32_t history_reset_consecutive_frames;
	char history_reset_reasons[512];
	int profile_available;
	AeronTemporalProfileInfo profile;
} XwaFlightTemporalStats;

/* presentation.cockpit_fov_min_aspect, for the debug UI. */
float XwaRemasterFlight_GetCockpitFovMinAspect(void);
void XwaRemasterFlight_SetCockpitFovMinAspect(float aspect);
/* presentation.debug_stereo_ipd_m and debug_stereo_fov_deg: the distance
 * between the eyes and the horizontal field of view of the debug UI's
 * stereo view. */
void XwaRemasterFlight_GetDebugStereoDefaults(float* ipd_m, float* fov_deg);

void XwaRemasterFlight_GetTemporal(XwaFlightTemporalParams* out);
void XwaRemasterFlight_SetTemporal(const XwaFlightTemporalParams* in);
void XwaRemasterFlight_GetTemporalStats(XwaFlightTemporalStats* out);

/* Renderer-owned main-flight view. HUD layouts never participate in its
 * construction. The captured classic projection supplies vertical framing;
 * the active viewport aspect supplies the horizontal field of view. */
struct XwaRemasterHudPlanes;

typedef struct XwaRemasterFlightView {
	AeronSceneCamera camera;
	float view_proj[16];
	int32_t origin_world[3];
	AeronRectI viewport;
	/* Viewport pixels per classic screen pixel. */
	float classic_pixel_scale;
	/* Viewport pixels per classic pixel of a projected size, such as a
	 * particle's. It is smaller than classic_pixel_scale when the view is
	 * wider than the classic projection (presentation.cockpit_fov_min_aspect). */
	float projection_pixel_scale;
	/* Nonzero for a view of a view rig: its projection is the rig's, not
	 * the game's. */
	uint8_t rig_view;
	/* Nonzero when the view turns with the player's head, so it doesn't
	 * look where the game camera looks. */
	uint8_t head_tracked;
	/* For a headset's HUD view, which is larger than what one eye sees.
	 * `arrow_rect` is the part of the view that both eyes see, in the
	 * view's pixels. When it isn't empty, the arrow to a target out of view
	 * is placed from it and not from the edge of the view: the arrow is on
	 * the rectangle scaled by `arrow_position` about its centre, and it
	 * shows when the target is outside the rectangle scaled by
	 * `arrow_view`. */
	AeronRectI arrow_rect;
	float arrow_position;
	float arrow_view;
	/* For the seat's HUD view of a headset: the planes that the HUD's markers
	 * are drawn on (hud_planes.h). NULL draws the HUD flat. */
	const struct XwaRemasterHudPlanes* hud_planes;
} XwaRemasterFlightView;

int XwaRemasterFlight_BuildView(const XwaFlightCamera* camera, int target_w, int target_h,
								XwaRemasterFlightView* out);
/* The main view of the last frame: the one the world was drawn from, in the render target's pixels. Returns 0
 * when the last frame didn't draw the world, as on the map or in the hyperspace tunnel. */
int XwaRemasterFlight_GetMainView(XwaRemasterFlightView* out);
/* The ray from `view`'s camera through pixel (x, y) of its render target: the camera's place in the game's
 * world, and the ray's unit direction in the world's axes. */
int XwaRemasterFlight_PixelRay(const XwaRemasterFlightView* view, float x, float y, double origin_world[3],
							   float direction[3]);
/* The effect editor is open: the HUD and the cockpit aren't drawn, nor the speed effect. */
void XwaRemasterFlight_SetEditorHides(int hide);
/* While the editor is open: its camera is outside the craft the game camera sits in, which then shows, with
 * its exterior model, as in the external view. */
void XwaRemasterFlight_SetEditorShowsCraft(int show);
/* The editor's camera jumped: the upscaler's history starts again on the next frame. */
void XwaRemasterFlight_ResetUpscalerHistory(void);
/* The game camera's view of the last frame, which a head pose moves: the seat. Returns 0 when the last frame
 * didn't draw the world. */
int XwaRemasterFlight_GetSeatView(XwaRemasterFlightView* out);
int XwaRemasterFlight_ProjectLocal(const XwaRemasterFlightView* view, const float local[3], float* out_x,
								   float* out_y, float* out_depth);
int XwaRemasterFlight_ProjectWorldI32(const XwaRemasterFlightView* view, const int32_t world[3], float* out_x,
									  float* out_y, float* out_depth);
int XwaRemasterFlight_ProjectView(const XwaRemasterFlightView* view, const float eye[3], float* out_x,
								  float* out_y);
/* Writes the position of a world point in the view's eye space: X right, Y
 * down, Z forward. */
void XwaRemasterFlight_WorldToEyeI32(const XwaRemasterFlightView* view, const int32_t world[3],
									 float out_eye[3]);
/* Clips an eye-space segment to the near plane (moving the endpoint behind
 * it) and projects both ends; returns 0 when it lies wholly behind. */
int XwaRemasterFlight_ClipProjectLine(const XwaRemasterFlightView* view, float a[3], float b[3], float* ax,
									  float* ay, float* bx, float* by);

/* Reproduce SceneBillboard_QueueObjectTextured's base-size arithmetic,
 * including its late int16_t queue-store / uint16_t reload.  The source
 * instance extent itself remains the engine's full 32-bit value. */
uint16_t XwaRemasterFlight_ClassicBillboardBaseSize(int32_t instance_extent, int object_type, int max_bounds);

/* Snapshot-pose helpers shared by scene instances and world-linked HUD elements.
 * Matrices accept model positions in metres with OPT axes and produce render-local
 * positions in native XWA units. Origin and camera delta also use native XWA units.
 * AtOrigin includes object translation; ForCameraDelta returns only the basis
 * and metre-to-native scale, with optional projectile roll alignment. */
int XwaRemasterFlight_ObjectModelMatrixAtOrigin(const XwaFlightObject* object, const int32_t origin_world[3],
												float out[16]);
int XwaRemasterFlight_ObjectModelMatrixForCameraDelta(const XwaFlightObject* object,
													  const float camera_minus_object[3], int roll_align,
													  float out[16]);

/* Transform a model-space point in native OPT units through a mesh instance's
 * row-major affine matrix (model metres -> scene units). Works with both the
 * flight render-local and PiP eye-local transforms; translation is not rescaled. */
/* The matrix that AeronDrawList_RenderPlanes wants for a view of a rig, for
 * drawings placed in metres around the rig's origin and not in the flight
 * scene: the points are in the rig's space with Y and Z negated, which is
 * the eye space of a seat at the origin. `width` and `height` are the
 * view's size in pixels. */
/* The scene camera of a view of a rig whose seat is at the scene's origin
 * and looks along the scene's eye axes: for a small scene around the
 * player, outside flight. `units_per_meter` is the scene's unit. `out_rows`,
 * when given, gets the camera's world-to-eye rows. */
void XwaRemasterFlight_RigViewCamera(const AeronRigView* view, int width, int height, float units_per_meter,
									 float near_z, AeronSceneCamera* out, float out_rows[9]);
void XwaRemasterFlight_RigViewPlaneRows(const AeronRigView* view, int width, int height, float out[12]);

void XwaRemasterFlight_TransformOptPoint(const float model_meters_to_scene[16], const float point_opt[3],
										 float out_scene[3]);

/* One-shot process assets prepared by the first flight loading snapshot.
 * PrepareProcessAssets requires no open GPU render pass. */
int XwaRemasterFlight_ProcessAssetsNeedPrepare(void);
int XwaRemasterFlight_PrepareProcessAssets(AeronCommandBuffer* cmd, XwaRemasterAssets* assets);
void XwaRemasterFlight_CommitProcessAssets(void);

/* ---- environment capture support (env_capture.c) ----------------------
 * The capture renders the HD sky into its own scenes with the flight
 * module's sky configuration and backdrop derivation. Capture cameras sit
 * at the render-local origin; the sky is translation independent. */

/* Backdrop selection for XwaRemasterFlight_CaptureBackdrops: every
 * record except backdrop suns, or one record index (>= 0). */
#define XWA_FLIGHT_CAPTURE_BACKDROPS_NO_SUNS (-2)

struct XwaRemasterSkyStars;

typedef struct XwaFlightCaptureSky {
	float exposure;
	float star_brightness;
	float star_density;
	float star_grid;
} XwaFlightCaptureSky;

/* The starfield settings the flight frame draws with outside authored mode. */
void XwaRemasterFlight_CaptureSkyInfo(XwaFlightCaptureSky* out);

/* A square perspective capture camera with half-angle tangent `half_tan`
 * and world-space view axes (unit, right x down = forward), and the
 * world->view rows re-derived from its quaternion, as the flight frame
 * does. Returns 0 for an invalid basis. */
int XwaRemasterFlight_CaptureCamera(const float right[3], const float down[3], const float forward[3],
									float half_tan, int size, AeronSceneCamera* camera, float crows[9]);

/* After AeronScene_Begin: draws the sky into `scene`. With `sky`, it is
 * that environment's sky without its overlay, and `stars` may be NULL.
 * Otherwise it is the starfield drawn with `stars` (the scene's
 * BEFORE_OPAQUE hook), with the classic-pixel dot geometry scaled by
 * `star_upscale`. Returns 0 on failure. */
int XwaRemasterFlight_CaptureSetSky(AeronScene3D* scene, struct XwaRemasterSkyStars* stars,
									const XwaSnapshot* snap, const AeronPreparedEnvironment* sky,
									float star_upscale);

/* Whether backdrop record `index` is hidden: by the game, or by `hide`, the
 * region's hide and show rules (NULL for none). */
int XwaRemasterFlight_CaptureBackdropHidden(const XwaSnapshot* snap, XwaRemasterAssets* assets,
											uint32_t index, const XwaEnvironmentBackdropRule* hide);

/* Derives the region's backdrop quads for the capture camera rows `crows`
 * and, when `scene` is not NULL, submits them as SKY billboards. Backdrops
 * that `hide` hides (the region's rules; NULL for none) are left out. Axis
 * quads are kept by their own direction instead of the camera hemisphere.
 * `out_max_tan` receives the largest |x| / z or |y| / z over the quad
 * corners, or a negative value when a corner is not in front of the
 * camera. Returns the quad count. */
uint32_t XwaRemasterFlight_CaptureBackdrops(AeronScene3D* scene, const float crows[9],
											const XwaSnapshot* snap, XwaRemasterAssets* assets, int filter,
											const XwaEnvironmentBackdropRule* hide, float* out_max_tan);

/* Sets the views that the flight scene is rendered into, from the next
 * XwaRemasterFlight_Render on. With NULL, or a rig of one view, there is one
 * view that fills the target: the game camera. Otherwise the game camera is
 * the rig's origin, each view is drawn into its rectangle of the target, and
 * the HUD is drawn in the primary view. Views replace the temporal
 * upscaler and the direct presentation, which need a single view. The map
 * and the hyperspace tunnel are still drawn as one view, in the primary
 * view's rectangle. */
void XwaRemasterFlight_SetViewRig(const AeronViewRig* rig);

/* Gives the head's pose for the next XwaRemasterFlight_Render, in the space
 * of the seat, which is the game camera: X right, Y up, -Z forward, in
 * metres. The view is then the seat's view moved and turned by the pose,
 * with the game's own projection. The cockpit stays on the seat, and the HUD
 * stays flat on the screen. NULL removes the pose. It is ignored with a view
 * rig and for the map. */
void XwaRemasterFlight_SetHeadPose(const AeronViewPose* pose);

/* For a headset: gives each view of the rig its own target, such as an eye
 * image, for the next XwaRemasterFlight_Render. `targets` has one target of
 * the view size for each view. The views are then tone mapped into these
 * targets and not into the composed presentation, motion blur and the
 * hyperspace camera shake are off, and the map is drawn in the middle of the
 * composed presentation. The HUD is then drawn in every view, as two
 * groups: one on planes in 3D and one on a panel in the cockpit (hud.h).
 * `head_units_per_meter` is the number of scene units that one metre of the
 * player's head movement covers; the panel's distance uses it. Call it after
 * XwaRemasterFlight_SetViewRig, which removes the targets. NULL removes them
 * too. */
void XwaRemasterFlight_SetViewTargets(AeronRenderTarget* const* targets, float head_units_per_meter);
/* For a headset: how large the cockpit panel that shows the HUD looks. At 1 it
 * covers the HUD's view as seen from the seat. The panel's distance doesn't
 * change. Values of 0 or less are ignored. */
void XwaRemasterFlight_SetHudPanelScale(float scale);
/* For a headset, after XwaRemasterFlight_SetViewTargets: gives each view's
 * hidden area, the part of the eye image that the lens never shows, and its
 * visible area, the rest (AeronXrAreaMesh). The scene shades no pixel under
 * the hidden area, and the full-screen passes only draw the visible area.
 * Each array has one entry for each view of the rig, and the meshes must
 * stay valid until the next render. NULL removes them, and so does
 * XwaRemasterFlight_SetViewRig. */
void XwaRemasterFlight_SetViewAreas(const AeronXrAreaMesh* hidden, const AeronXrAreaMesh* visible);
/* Returns whether the last XwaRemasterFlight_Render drew the views into
 * their own targets. It is 0 for the map, which is in the texture that the
 * render returned. */
int XwaRemasterFlight_ViewTargetsRendered(void);
/* After a render into the views' own targets: asks Aeron to draw the view
 * that was rendered last into the window, as the headset's mirror. */
int XwaRemasterFlight_SubmitViewMirror(void);

/* Writes the number of views of the rig, and the size of one view. Without
 * a rig, the count is 1 and the size is the one of the last render. */
void XwaRemasterFlight_GetViewLayout(int* count, int* width, int* height);

/* Returns whether the current full-frame output can use Aeron's direct
 * swapchain render layer at the requested dimensions. */
int XwaRemasterFlight_CanDirectPresent(int target_w, int target_h);

/* Render the snapshot's flight scene into the internal HDR target and prepare
 * either direct or composed presentation. Returns a borrowed persistent texture
 * used to track frame availability. `cmd` must have no open pass. */
AeronTexture* XwaRemasterFlight_Render(AeronCommandBuffer* cmd, const XwaSnapshot* snap,
									   XwaRemasterAssets* assets, int target_w, int target_h,
									   int direct_present);

/* Re-record only the presentation stage when a persistent flight frame changes
 * between direct and texture-layer composition. */
AeronTexture* XwaRemasterFlight_ResolvePresentation(AeronCommandBuffer* cmd, int direct_present);

/* Returns the RGBA16F target of the composed presentation, or NULL before
 * the first render. After XwaRemasterFlight_Render with direct_present 0,
 * it holds the final image, with the HUD. */
AeronRenderTarget* XwaRemasterFlight_ComposedTarget(void);

/* Call after XwaRemasterFlight_Render. Records the rendered frame as the
 * tonemap receives it into the target of the composed presentation: the
 * scene with its bloom, multiplied by the exposure, without the HUD. The
 * target then holds this image instead of the final image, until the next
 * render. Returns 0 if there is no rendered frame. It also returns 0 with a
 * view rig, because the scene then only holds its last view. */
int XwaRemasterFlight_RecordBeforeTonemap(AeronCommandBuffer* cmd);

/* For a view rig. While enabled, XwaRemasterFlight_Render composes each view
 * before the tonemap and without the HUD. The composed target then holds
 * the image that XwaRemasterFlight_RecordBeforeTonemap gives for one view. */
void XwaRemasterFlight_SetComposeBeforeTonemap(int enabled);

/* Queues the prepared direct frame into Aeron's swapchain pass. */
int XwaRemasterFlight_SubmitDirectPresentation(void);

/* Returns whether the current persistent frame was prepared for direct output. */
int XwaRemasterFlight_DirectPresentationReady(void);

/* Invalidates temporal state after a period in which flight frames were not
 * rendered. The next frame starts fresh FSR and motion-blur timing history. */
void XwaRemasterFlight_InvalidateHistory(void);

void XwaRemasterFlight_Shutdown(void);

#ifdef __cplusplus
}
#endif

#endif /* XWA_REMASTER_FLIGHT_H */
