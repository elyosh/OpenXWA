cmake_minimum_required(VERSION 3.20)

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Darwin"
        AND (NOT DEFINED CMAKE_SYSTEM_NAME OR CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        AND NOT CMAKE_OSX_DEPLOYMENT_TARGET)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "13.0" CACHE STRING
        "Oldest macOS version supported by the generated binaries" FORCE)
endif()

project(OpenXWA C CXX)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # glibc only declares POSIX functions such as strdup when asked to, and
    # the targets build without GNU extensions. C then takes them as functions
    # that return int, and cuts the pointers they return to 32 bits.
    add_compile_definitions(_DEFAULT_SOURCE)
endif()
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    # GCC before 14 only warns about these.
    add_compile_options($<$<COMPILE_LANGUAGE:C>:-Werror=implicit-function-declaration>
                        $<$<COMPILE_LANGUAGE:C>:-Werror=int-conversion>
                        $<$<COMPILE_LANGUAGE:C>:-Werror=incompatible-pointer-types>)
endif()
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang" AND NOT APPLE AND NOT WIN32)
    # A section per function and variable, so that the linker of the tools
    # can drop the code they don't use (aeron_drop_unused_code). The macOS
    # linker can drop single functions without it.
    add_compile_options(-ffunction-sections -fdata-sections)
endif()

# Emit compile_commands.json in every build dir so clangd/LSP can resolve flags.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Optional AddressSanitizer build. Reconfigure with -DXWA_ENABLE_ASAN=ON to
# instrument every target (libraries + executable). ASAN red-zones globals, so
# it catches out-of-bounds writes between adjacent arrays (e.g. the iMUSE
# g_imMixBuffer/g_imOutputStage mix stage) as well as heap/stack overruns and
# use-after-free, including on the SDL audio thread. Must be set before targets
# are defined so the flags propagate via add_compile_options/add_link_options.
option(XWA_ENABLE_ASAN "Build with AddressSanitizer" OFF)
if(XWA_ENABLE_ASAN)
    if(MSVC)
        add_compile_options(/fsanitize=address /Zi)
    else()
        add_compile_options(-fsanitize=address -fno-omit-frame-pointer -g)
        add_link_options(-fsanitize=address)
    endif()
    message(STATUS "AddressSanitizer enabled (XWA_ENABLE_ASAN=ON)")
endif()

# Aeron engine (window, GPU HAL, input, audio, VFS) — shared git submodule.
option(XWA_BUILD_TOOLS "Build OpenXWA and Aeron asset/developer tools" ON)
# The mod importer is built from the tool libraries, so it needs the tools.
include(CMakeDependentOption)
cmake_dependent_option(XWA_BUILD_MOD_IMPORTER "Build the mod importer into OpenXWA" ON "XWA_BUILD_TOOLS" OFF)
set(AERON_BUILD_TOOLS ${XWA_BUILD_TOOLS})
set(AERON_ENABLE_VIDEO ON)
set(AERON_HOST_TOOLS_ONLY OFF)
set(AERON_ENABLE_COMPAT ON)
# DirectPlay for the multiplayer games. The list of games comes from a lobby
# server.
set(AERON_ENABLE_DPLAY ON)
# The updater downloads new builds, and the mod importer downloads the
# models' baked light and texture corrections (tools/mod_importer/download.c).
set(AERON_ENABLE_HTTP ON)
# The updater is in every build, but only a build with XWA_UPDATE_CHANNEL
# uses it.
set(AERON_ENABLE_UPDATE ON)
# The debug overlay (Dear ImGui), in every build. The toggle_debug_overlay action shows it.
set(AERON_DEBUG_UI ON)
add_subdirectory(aeron)

add_library(xwa_2d_formats STATIC
    src/xwa_formats/xwa_2d/xwa_2d.c
    src/xwa_formats/xwa_2d/xwa_dat.c
    src/xwa_formats/xwa_2d/xwa_flc.c
    src/xwa_formats/xwa_2d/xwa_font.c
    src/xwa_formats/xwa_2d/xwa_frontend_image.c
)
target_include_directories(xwa_2d_formats PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/xwa_formats/xwa_2d)
target_link_libraries(xwa_2d_formats PUBLIC aeron_asset)
set_target_properties(xwa_2d_formats PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON C_EXTENSIONS OFF)
if(NOT MSVC)
    target_link_libraries(xwa_2d_formats PRIVATE m)
endif()

set(XWA_RECOVERED_SOURCES
    src/xwa/audio/cd_audio.c
    src/xwa/audio/fsfx.c
    src/xwa/audio/music.c
    src/xwa/audio/imuse/imhost.c
    src/xwa/audio/imuse/imcodec.c
    src/xwa/audio/imuse/imuse.c
    src/xwa/audio/imuse/immap.c
    src/xwa/audio/imuse/imgroup.c
    src/xwa/audio/imuse/implayer.c
    src/xwa/audio/imuse/imscript.c
    src/xwa/audio/imuse/imsound.c
    src/xwa/audio/sound.c
    src/xwa/render/std3d_device.c
    src/xwa/render/std3d_texture.c
    src/xwa/console/console.c
    src/xwa/config/game_config.c
    src/xwa/config/pilot.c
    src/xwa/assets/file_io.c
    src/xwa/assets/flight_model.c
    src/xwa/assets/linez.c
    src/xwa/assets/model_bounds.c
    src/xwa/assets/model_def.c
    src/xwa/assets/model_mesh.c
    src/xwa/assets/model_texture.c
    src/xwa/assets/object_type_info.c
    src/xwa/assets/object_type.c
    src/xwa/assets/opt_model.c
    src/xwa/assets/ship_list.c
    src/xwa/assets/sprite_resource.c
    src/xwa/assets/sprite_texture.c
    src/xwa/assets/string_table.c
    src/xwa/frontend/briefing_room.c
    src/xwa/frontend/briefing_script.c
    src/xwa/frontend/combat_sim_menu.c
    src/xwa/frontend/concourse.c
    src/xwa/frontend/cutscene.c
    src/xwa/frontend/family_transport_room.c
    src/xwa/frontend/frontend_bootstrap.c
    src/xwa/frontend/frontend_color.c
    src/xwa/frontend/frontend_cursor.c
    src/xwa/frontend/frontend_button.c
    src/xwa/frontend/frontend_display.c
    src/xwa/frontend/frontend_dialog.c
    src/xwa/frontend/frontend_draw.c
    src/xwa/frontend/frontend_escape.c
    src/xwa/frontend/frontend_file_list.c
    src/xwa/frontend/frontend_file_stream.c
    src/xwa/frontend/frontend_flight.c
    src/xwa/frontend/frontend_image.c
    src/xwa/frontend/frontend_input.c
    src/xwa/frontend/frontend_medals.c
    src/xwa/frontend/frontend_email.c
    src/xwa/frontend/frontend_mission.c
    src/xwa/frontend/frontend_mission_list.c
    src/xwa/frontend/frontend_mission_session.c
    src/xwa/frontend/frontend_resources.c
    src/xwa/frontend/frontend_scratch.c
    src/xwa/frontend/frontend_screen.c
    src/xwa/frontend/frontend_scrollbar.c
    src/xwa/frontend/frontend_sound.c
    src/xwa/frontend/frontend_state.c
    src/xwa/frontend/frontend_string.c
    src/xwa/frontend/frontend_text.c
    src/xwa/frontend/frontend_wave_stream.c
    src/xwa/frontend/film_room.c
    src/xwa/frontend/flight_loading.c
    src/xwa/frontend/mission_debrief.c
    src/xwa/frontend/mission_briefing.c
    src/xwa/frontend/mission_setup.c
    src/xwa/frontend/model_preview.c
    src/xwa/frontend/skirmish.c
    src/xwa/frontend/tech_library.c
    src/xwa/flight/ai/pai.c
    src/xwa/flight/ai/paifight.c
    src/xwa/flight/ai/paiman.c
    src/xwa/flight/ai/paiorder.c
    src/xwa/flight/ai/pai_plan.c
    src/xwa/flight/death_star.c
    src/xwa/flight/fediskio.c
    src/xwa/flight/film.c
    src/xwa/flight/flight.c
    src/xwa/flight/flight_display.c
    src/xwa/flight/flight_light.c
    src/xwa/flight/flight_map.c
    src/xwa/flight/flight_text.c
    src/xwa/flight/flight_view.c
    src/xwa/flight/hangar.c
    src/xwa/flight/hud/hud.c
    src/xwa/flight/mission/mission.c
    src/xwa/flight/object/collision.c
    src/xwa/flight/object/collision_opt.c
    src/xwa/flight/object/damage.c
    src/xwa/flight/object/debris.c
    src/xwa/flight/object/laser.c
    src/xwa/flight/object/object.c
    src/xwa/flight/object/static.c
    src/xwa/flight/player/player.c
    src/xwa/flight/starfield.c
    src/xwa/flight/user.c
    src/xwa/flight/yard.c
    src/xwa/input/dinput.c
    src/xwa/input/forcefeedback.c
    src/xwa/math/math2.c
    src/xwa/math/math3d.c
    src/xwa/math/scalar.c
    src/xwa/math/trig2.c
    src/xwa/movie/movie.c
    src/xwa/net/flight_net.c
    src/xwa/net/flight_sync.c
    src/xwa/net/frontend_net.c
    src/xwa/net/net.c
    src/xwa/net/net_reliable.c
    src/xwa/net/net_session.c
    src/xwa/render/effects.c
    src/xwa/render/engine_glow.c
    src/xwa/render/lens_flare.c
    src/xwa/render/render_clip.c
    src/xwa/render/render_quad.c
    src/xwa/render/render_scene_alloc.c
    src/xwa/render/render_scene_core.c
    src/xwa/render/render_scene_effects.c
    src/xwa/render/render_scene_faces.c
    src/xwa/render/render_scene_model.c
    src/xwa/render/render_scene_preview.c
    src/xwa/render/renderer.c
    src/xwa/render/renderer_std3d.c
    src/xwa/render/scene_billboard.c
    src/xwa/render/transfm2.c
    src/xwa/xwa_options.c
    src/xwa/util/color.c
    src/xwa/util/debug.c
    src/xwa/util/folded.c
    src/xwa/util/memory.c
    src/xwa/util/random.c
    src/xwa/util/string.c
    src/xwa/util/time.c
    src/xwa/util/win32.c
)

set(XWA_RUNTIME_SOURCES
    src/xwa_runtime/camera/camera_motion.c
    src/xwa_runtime/camera/camera_shadow.c
    src/xwa_runtime/camera/exterior_hud.c
    src/xwa_runtime/config/modern_camera_options.c
    src/xwa_runtime/config/modern_camera_shake_options.c
    src/xwa_runtime/config/modern_input_options.c
    src/xwa_runtime/config/modern_options_menu.c
    src/xwa_runtime/config/modern_pilot_profiles_screen.c
    src/xwa_runtime/config/modern_video_options.c
    src/xwa_runtime/config/game_config_load.c
    src/xwa_runtime/config/modern_audio_options.c
    src/xwa_runtime/config/modern_speed_effect_options.c
    src/xwa_runtime/config/modern_sun_options.c
    src/xwa_runtime/config/modern_target_readout_options.c
    src/xwa_runtime/config/option_section.c
    src/xwa_runtime/config/pilot_folder.c
    src/xwa_runtime/hooks/orientation_fixed.c
    src/xwa_runtime/hooks/orientation_hook.c
    src/xwa_runtime/frontend/briefing_text_times.c
    src/xwa_runtime/frontend/awards.c
    src/xwa_runtime/frontend/cbm_file.c
    src/xwa_runtime/frontend/modal_dialogs.c
    src/xwa_runtime/frontend/modal_screen.c
    src/xwa_runtime/frontend/options_datapad.c
    src/xwa_runtime/frontend/order_of_battle.c
    src/xwa_runtime/frontend/concourse_layout.c
    src/xwa_runtime/frontend/concourse_planet.c
    src/xwa_runtime/frontend/email_body.c
    src/xwa_runtime/frontend/file_list.c
    src/xwa_runtime/frontend/family_missions.c
    src/xwa_runtime/frontend/frontend_config.c
    src/xwa_runtime/frontend/frontend_fonts.c
    src/xwa_runtime/frontend/frontend_geometry.c
    src/xwa_runtime/frontend/frontend_screens.c
    src/xwa_runtime/frontend/frontend_video.c
    src/xwa_runtime/frontend/room_anims.c
    src/xwa_runtime/frontend/side_panels.c
    src/xwa_runtime/frontend/sprite_groups.c
    src/xwa_runtime/input/actions.c
    src/xwa_runtime/input/capture.c
    src/xwa_runtime/input/controller_options.c
    src/xwa_runtime/input/flight_controls.c
    src/xwa_runtime/input/input_bridge.c
    src/xwa_runtime/input/keyboard_mapping.c
    src/xwa_runtime/input/controller_mapping.c
    src/xwa_runtime/input/rumble_provider.c
    src/xwa_runtime/input/winmm_joystick_provider.c
    src/xwa_runtime/input/mouse_flight.c
    src/xwa_runtime/input/throttle_steps.c
    src/xwa_runtime/input/vr_stick.c
    src/xwa_runtime/input/vr_keyboard.c
    src/xwa_runtime/models/cockpit_eye.c
    src/xwa_runtime/models/cockpit_view.c
    src/xwa_runtime/models/craft_definitions.c
    src/xwa_runtime/models/collision_bvh.c
    src/xwa_runtime/collision/sweep_cull.c
    src/xwa_runtime/collision/turret_lof.c
    src/xwa_runtime/ai/ai_trace.c
    src/xwa_runtime/ai/turret_search.c
    src/xwa_runtime/models/geometry_textures.c
    src/xwa_runtime/models/craft_hud.c
    src/xwa_runtime/models/craft_weapons.c
    src/xwa_runtime/models/docking.c
    src/xwa_runtime/models/engine_glows.c
    src/xwa_runtime/models/surfaces.c
    src/xwa_runtime/models/articulation.c
    src/xwa_runtime/models/model_roles.c
    src/xwa_runtime/models/hangar_scene.c
    src/xwa_runtime/models/hangars.c
    src/xwa_runtime/models/headlights.c
    src/xwa_runtime/models/cockpit_lights.c
    src/xwa_runtime/models/vr_hands.c
    src/xwa_runtime/models/mission_backdrops.c
    src/xwa_runtime/models/mission_file.c
    src/xwa_runtime/models/mission_tie.c
    src/xwa_runtime/models/warhead_pools.c
    src/xwa_runtime/models/mission_settings.c
    src/xwa_runtime/models/model_settings.c
    src/xwa_runtime/models/model_swaps.c
    src/xwa_runtime/models/craft_names.c
    src/xwa_runtime/models/model_source.c
    src/xwa_runtime/models/object_limits.c
    src/xwa_runtime/models/hangar_crafts.c
    src/xwa_runtime/models/object_profiles.c
    src/xwa_runtime/models/shield_recharge.c
    src/xwa_runtime/models/craft_hyperspace.c
    src/xwa_runtime/models/component_strength.c
    src/xwa_runtime/models/gunner_seats.c
    src/xwa_runtime/models/skins.c
    src/xwa_runtime/models/stats_profiles.c
    src/xwa_runtime/models/tech_ratings.c
    src/xwa_runtime/models/turret_hardpoints.c
    src/xwa_runtime/models/turret_ignore.c
    src/xwa_runtime/models/weapon_models.c
    src/xwa_runtime/models/weapon_rates.c
    src/xwa_runtime/models/warhead_launchers.c
    src/xwa_runtime/models/warhead_lock.c
    src/xwa_runtime/models/ai_attack.c
    src/xwa_runtime/compat/bounded_text.c
    src/xwa_runtime/compat/crt_random.c
    src/xwa_runtime/compat/crt_string.c
    src/xwa_runtime/compat/file_vfs.c
    src/xwa_runtime/compat/projectile_tables.c
    src/xwa_runtime/compat/rank_tables.c
    src/xwa_runtime/compat/win32_api.c
    src/xwa_runtime/models/flight_config.c
    src/xwa_runtime/models/formations.c
    src/xwa_runtime/models/projectiles.c
    src/xwa_runtime/models/mod_files.c
    src/xwa_runtime/models/mag_pulse.c
    src/xwa_runtime/models/slam.c
    src/xwa_runtime/models/effect_keys.c
    src/xwa_runtime/models/effect_settings.c
    src/xwa_runtime/models/effect_records.c
    src/xwa_runtime/models/effects.c
    src/xwa_runtime/models/explosions.c
    src/xwa_runtime/models/units.c
    src/xwa_runtime/models/jamming.c
    src/xwa_runtime/models/names.c
    src/xwa_runtime/models/weapon_stats.c
    src/xwa_runtime/audio/sound_banks.c
    src/xwa_runtime/audio/mission_sounds.c
    src/xwa_runtime/audio/sound_slots.c
    src/xwa_runtime/audio/imuse_platform.c
    src/xwa_runtime/models/craft_sounds.c
    src/xwa_runtime/models/opt_native.c
    src/xwa_runtime/models/opt_synth.c
    src/xwa_runtime/models/mission_art.c
    src/xwa_runtime/render/hud_target_marker.c
    src/xwa_runtime/render/render_device.c
    src/xwa_runtime/render/render_state_presets.c
    src/xwa_runtime/net/coop_missions.c
    src/xwa_runtime/net/flight_checkpoint.c
    src/xwa_runtime/net/flight_checksum.c
    src/xwa_runtime/net/flight_frame.c
    src/xwa_runtime/net/flight_data.c
    src/xwa_runtime/net/flight_inputs.c
    src/xwa_runtime/net/flight_network.c
    src/xwa_runtime/net/flight_packets.c
    src/xwa_runtime/net/flight_resync.c
    src/xwa_runtime/net/network_browser.c
    src/xwa_runtime/net/mod_checksum.c
    src/xwa_runtime/net/network_metadata.c
    src/xwa_runtime/net/network_packets.c
    src/xwa_runtime/net/network_session.c
    src/xwa_runtime/net/network_task.c
    src/xwa_runtime/runtime/flight_pause_task.c
    src/xwa_runtime/runtime/flight_dialogs.c
    src/xwa_runtime/runtime/flight_modal.c
    src/xwa_runtime/runtime/flight_task.c
    src/xwa_runtime/runtime/frontend_launch.c
    src/xwa_runtime/runtime/frontend_task.c
    src/xwa_runtime/runtime/death_star_state.c
    src/xwa_runtime/runtime/fatal_error.c
    src/xwa_runtime/runtime/film_benchmark.c
    src/xwa_runtime/runtime/film_state.c
    src/xwa_runtime/runtime/original_film.c
    src/xwa_runtime/runtime/game_files.c
    src/xwa_runtime/runtime/movie_task.c
    src/xwa_runtime/runtime/craft_slots.c
    src/xwa_runtime/runtime/port.c
    src/xwa_runtime/runtime/object_list.c
    src/xwa_runtime/runtime/presentation.c
    src/xwa_runtime/runtime/proximity_targets.c
    src/xwa_runtime/runtime/test_craft.c
    src/xwa_runtime/telemetry/telemetry.c
    src/xwa_runtime/runtime/world_state.c
    src/xwa_runtime/snapshot/snapshot.c
    src/xwa_runtime/snapshot/snapshot_camera.c
    src/xwa_runtime/snapshot/snapshot_export.c
    src/xwa_runtime/snapshot/snapshot_flight_map.c
    src/xwa_runtime/snapshot/snapshot_hud.c
    src/xwa_runtime/text/game_strings.c
    src/xwa_runtime/text/tech_specs.c
    src/xwa_runtime/text/text_overrides.c
    src/xwa_runtime/timing/ai_lead.c
    src/xwa_runtime/timing/ai_turns.c
    src/xwa_runtime/timing/hangar_motion.c
    src/xwa_runtime/timing/high_rate_motion.c
    src/xwa_runtime/timing/host_clock.c
    src/xwa_runtime/timing/modern_flight_timing.c
    src/xwa_runtime/timing/particle_emission.c
    src/xwa_runtime/timing/object_movement.c
)

add_library(xwa_core ${XWA_RECOVERED_SOURCES} ${XWA_RUNTIME_SOURCES})
target_link_libraries(xwa_core PRIVATE aeron_cjson)
if(WIN32)
    target_link_libraries(xwa_core PRIVATE ws2_32)
endif()

# The recovered sources reproduce MSVC 5.0-era code, which reinterprets one
# struct pointer type as another (iMUSE passes ImStreamZone*/ImTrack* lists
# through the ImListNode* helpers, for example). That is strict-aliasing UB, and
# GCC acts on it: at -O3 it hoisted the ImStreamZone* list head out of the
# drain loops in implayer.c and emitted six infinite loops (ImDpSwitchStream
# hung the hangar transition on the Windows and Linux release builds). Keeping
# the original shapes means keeping the assumption, so opt the recovered
# translation units out of type-based alias analysis. Port, remaster, app and
# Aeron code is not covered and must stay strict-aliasing clean.
if(NOT MSVC)
    set_source_files_properties(${XWA_RECOVERED_SOURCES}
        PROPERTIES COMPILE_OPTIONS "-fno-strict-aliasing")
endif()

# Remaster driver — snapshot -> aeron_scene translation.
# Snapshot data is its semantic render input; narrow modern-adapter controls
# coordinate ownership of classic presentation layers.
add_library(xwa_remaster STATIC
    src/xwa_remaster/xwa_remaster.c
    src/xwa_remaster/cutscene.c
    src/xwa_remaster/frontend.c
    src/xwa_remaster/effects.c
    src/xwa_remaster/env_capture.c
    src/xwa_remaster/environment.c
    src/xwa_remaster/flight.c
    src/xwa_remaster/flight_map.c
    src/xwa_remaster/probe_outlines.c
    src/xwa_remaster/captured_lighting.c
    src/xwa_remaster/glow_marks.c
    src/xwa_remaster/hyperspace.c
    src/xwa_remaster/hud.c
    src/xwa_remaster/dynamic_cockpit.c
    src/xwa_remaster/hud_boxes.c
    src/xwa_remaster/hud_cmd.c
    src/xwa_remaster/hud_cmd_math.c
    src/xwa_remaster/hud_fixed.c
    src/xwa_remaster/hud_layout.c
    src/xwa_remaster/hud_planes.c
    src/xwa_remaster/hud_reproject_math.c
    src/xwa_remaster/hud_readout.c
    src/xwa_remaster/hud_text.c
    src/xwa_remaster/preview.c
    src/xwa_remaster/scene_lights.c
    src/xwa_remaster/ship.c
    src/xwa_remaster/skins.c
    src/xwa_remaster/opt_mesh.c
    src/xwa_remaster/original_2d.c
    src/xwa_remaster/sky_stars.c
    src/xwa_remaster/speed_effect.c
    src/xwa_remaster/suns.c
    src/xwa_remaster/billboard_roll.c
    src/xwa_remaster/effect_editor_mode.c
    src/xwa_remaster/effect_layers.c
    src/xwa_remaster/lit_explosions.c
    src/xwa_remaster/volume_explosions.c
    src/xwa_remaster/vr_hands.c
    src/xwa_remaster/cockpit_buttons.c
    src/xwa_remaster/menu_beam.c
    src/xwa_remaster/menu_hands.c
    src/xwa_remaster/vr_keyboard.c
    src/xwa_remaster/assets.c
    src/xwa_remaster/text.c
)
target_sources(xwa_remaster PRIVATE
    src/xwa_remaster/debug/cockpit.cpp
    src/xwa_remaster/debug/debug_tools.cpp
    src/xwa_remaster/debug/debug_view.cpp
    src/xwa_remaster/debug/diagnostics.cpp
    src/xwa_remaster/debug/display.cpp
    src/xwa_remaster/debug/effect_editor.cpp
    src/xwa_remaster/debug/effect_editor_assets.c
    src/xwa_remaster/debug/effect_editor_bars.cpp
    src/xwa_remaster/debug/effect_editor_doc.c
    src/xwa_remaster/debug/effect_editor_inspector.cpp
    src/xwa_remaster/debug/effect_editor_library.cpp
    src/xwa_remaster/debug/effect_editor_light.cpp
    src/xwa_remaster/debug/effect_editor_lists.cpp
    src/xwa_remaster/debug/effect_editor_preview.cpp
    src/xwa_remaster/debug/effect_editor_rule.cpp
    src/xwa_remaster/debug/effect_editor_rows.cpp
    src/xwa_remaster/debug/effect_editor_timeline.cpp
    src/xwa_remaster/debug/effect_editor_values.cpp
    src/xwa_remaster/debug/effect_editor_view.cpp
    src/xwa_remaster/debug/effect_editor_write.cpp
    src/xwa_remaster/debug/effects.cpp
    src/xwa_remaster/debug/image.cpp
    src/xwa_remaster/debug/lighting.cpp
    src/xwa_remaster/debug/models.cpp
    src/xwa_remaster/debug/widgets.cpp)
target_include_directories(xwa_remaster
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_link_libraries(xwa_remaster
    PUBLIC
        xwa_core
        aeron
        aeron_scene
        aeron_asset
        xwa_2d_formats
    PRIVATE
        # the BC7 encoder, for the original game's pictures in the effects' flat flipbooks
        imgbake
)

# OpenXWA-owned scene shaders use Aeron's cross-platform shader pipeline and
# land beside the shared runtime shaders so Aeron_CreateShader can resolve
# them by name on every backend.
aeron_compile_hlsl(XWA_SHADER_OUTPUTS ${CMAKE_BINARY_DIR}/shaders
	${CMAKE_CURRENT_SOURCE_DIR}/shaders/hyperspace_streak.vert.hlsl
	${CMAKE_CURRENT_SOURCE_DIR}/shaders/hyperspace_streak.frag.hlsl
	${CMAKE_CURRENT_SOURCE_DIR}/shaders/hyperspace_tunnel.vert.hlsl
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/hyperspace_tunnel.frag.hlsl
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/hyperspace_environment.comp.hlsl
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/hyperspace_warp_sky.frag.hlsl
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/hyperspace_warp.frag.hlsl
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky_stars.vert.hlsl
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky_stars.frag.hlsl
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/target_display_edges.frag.hlsl
    ${CMAKE_CURRENT_SOURCE_DIR}/shaders/hud_reproject.frag.hlsl
)
add_custom_target(xwa_shaders DEPENDS ${XWA_SHADER_OUTPUTS})
add_dependencies(xwa_remaster xwa_shaders)
add_dependencies(xwa_core xwa_shaders)

target_compile_definitions(xwa_core
    PUBLIC
        XWA_MODERN
)

target_include_directories(xwa_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(xwa_core
    PUBLIC
        aeron
        aeron_compat
        aeron_video
        aeron_flight_model
        aeron_collision
)

# The paths.* keys of config.yaml, the game data check and the mod list.
# It doesn't depend on the game's code.
set(XWA_INSTALL_SOURCES
    src/xwa_app/install_check.c
    src/xwa_app/install_paths.c
    src/xwa_app/mod_list.c
    src/xwa_app/mod_update.c
)
add_library(xwa_install STATIC ${XWA_INSTALL_SOURCES})
target_include_directories(xwa_install PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/src/xwa_app)
target_link_libraries(xwa_install PUBLIC aeron)

set(XWA_APP_SOURCES
    src/xwa_app/main.c
    src/xwa_app/controller_config.c
    src/xwa_app/host_config.c
    src/xwa_app/keyboard_config.c
    src/xwa_app/options/bindings_editor.c
    src/xwa_app/options/controller_page.c
    src/xwa_app/options/keyboard_page.c
    src/xwa_app/options/mods_page.c
    src/xwa_app/options/mouse_page.c
    src/xwa_app/options/video_page.c
    src/xwa_app/options/telemetry_page.c
    src/xwa_app/options/vr_tracking_page.c
    src/xwa_app/options/audio_page.c
    src/xwa_app/options/options_window.c
    src/xwa_app/options/updates_page.c
    src/xwa_app/setup.c
    src/xwa_app/pilot_notice_ui.c
    src/xwa_app/setup_ui.c
    src/xwa_app/ui.c
    src/xwa_app/update.c
)

add_executable(xwa ${XWA_APP_SOURCES})
set_target_properties(xwa PROPERTIES OUTPUT_NAME "OpenXWA")
add_dependencies(xwa aeron_shaders)

target_link_libraries(xwa
    PRIVATE
        xwa_core
        xwa_install
        xwa_remaster
)
target_include_directories(xwa PRIVATE
	${CMAKE_CURRENT_SOURCE_DIR}/src/xwa_app)

set(XWA_AERON_SCENE3D_DEFAULTS
    "${CMAKE_CURRENT_SOURCE_DIR}/aeron/config/scene3d_defaults.yaml")
# The mod importer reads the weights of aeron's networks (aeron/tools/cnn)
# from resources/aeron/networks.
set(XWA_AERON_NETWORKS)
if(XWA_BUILD_MOD_IMPORTER)
    get_property(XWA_AERON_NETWORKS GLOBAL PROPERTY AERON_NETWORK_FILES)
endif()

set(XWA_VERSION "0.0.0-dev" CACHE STRING "OpenXWA application version")
target_compile_definitions(xwa_core PRIVATE
    OPENXWA_VERSION="${XWA_VERSION}"
)
target_compile_definitions(xwa PRIVATE OPENXWA_VERSION="${XWA_VERSION}")
# What the updater needs to know about this build. The package builds set
# these values (packaging/). A build without a channel doesn't update itself.
set(XWA_UPDATE_CHANNEL "" CACHE STRING
    "The update channel that this build follows: stable, development, or empty")
set(XWA_BUILD_NUMBER 0 CACHE STRING
    "The number of commits up to the built commit (git rev-list --count HEAD). A newer build has a higher number")
set(XWA_UPDATE_TEST_KEY "" CACHE STRING
    "For tests: one more public key that the updater accepts for its feeds, as 96 hexadecimal digits")
if(NOT XWA_UPDATE_CHANNEL MATCHES "^(|stable|development)$")
    message(FATAL_ERROR "XWA_UPDATE_CHANNEL must be stable, development or empty")
endif()
if(NOT XWA_BUILD_NUMBER MATCHES "^[0-9]+$")
    message(FATAL_ERROR "XWA_BUILD_NUMBER must be a number")
endif()
if(NOT XWA_UPDATE_CHANNEL STREQUAL "" AND XWA_BUILD_NUMBER EQUAL 0)
    message(FATAL_ERROR "A build with XWA_UPDATE_CHANNEL needs its XWA_BUILD_NUMBER")
endif()
string(LENGTH "${XWA_UPDATE_TEST_KEY}" XWA_UPDATE_TEST_KEY_LENGTH)
if(NOT XWA_UPDATE_TEST_KEY STREQUAL "" AND
   (NOT XWA_UPDATE_TEST_KEY_LENGTH EQUAL 96 OR NOT XWA_UPDATE_TEST_KEY MATCHES "^[0-9a-fA-F]+$"))
    message(FATAL_ERROR "XWA_UPDATE_TEST_KEY must be 96 hexadecimal digits")
endif()
target_compile_definitions(xwa PRIVATE
    OPENXWA_UPDATE_CHANNEL="${XWA_UPDATE_CHANNEL}"
    OPENXWA_BUILD_NUMBER=${XWA_BUILD_NUMBER}
    OPENXWA_UPDATE_TEST_KEY="${XWA_UPDATE_TEST_KEY}"
)
# 1 when the Mods tab can import mods (src/xwa_app/options/mods_import.c).
target_compile_definitions(xwa PRIVATE XWA_HAS_MOD_IMPORT=$<BOOL:${XWA_BUILD_MOD_IMPORTER}>)

if(APPLE)
    set(XWA_MACOS_BUILD_VERSION "1" CACHE STRING
        "OpenXWA macOS bundle build version")
    if(NOT DEFINED XWA_MACOS_BUNDLE_IDENTIFIER)
        set(XWA_MACOS_BUNDLE_IDENTIFIER "org.openxwa.openxwa" CACHE STRING
            "OpenXWA macOS bundle identifier")
    elseif(XWA_MACOS_BUNDLE_IDENTIFIER STREQUAL "org.xwa-reimplementation.xwa")
        set(XWA_MACOS_BUNDLE_IDENTIFIER "org.openxwa.openxwa" CACHE STRING
            "OpenXWA macOS bundle identifier" FORCE)
    endif()
    set_property(CACHE XWA_MACOS_BUNDLE_IDENTIFIER PROPERTY HELPSTRING
        "OpenXWA macOS bundle identifier")

    set_target_properties(xwa PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/macos/Info.plist.in"
        MACOSX_BUNDLE_BUNDLE_NAME "OpenXWA"
        MACOSX_BUNDLE_GUI_IDENTIFIER "${XWA_MACOS_BUNDLE_IDENTIFIER}"
        INSTALL_RPATH "@executable_path/../Frameworks"
    )

    set(XWA_MACOS_ICON "${CMAKE_CURRENT_SOURCE_DIR}/cmake/macos/OpenXWA.icns")
    target_sources(xwa PRIVATE "${XWA_MACOS_ICON}")
    set_source_files_properties("${XWA_MACOS_ICON}" PROPERTIES
        MACOSX_PACKAGE_LOCATION Resources)

    set(XWA_MACOS_RESOURCE_FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/remaster/config.yaml"
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/remaster/interior_light.yaml"
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/remaster/opt_alpha_overrides.yaml")
    target_sources(xwa PRIVATE ${XWA_MACOS_RESOURCE_FILES})
    set_source_files_properties(${XWA_MACOS_RESOURCE_FILES} PROPERTIES
        HEADER_FILE_ONLY TRUE
        MACOSX_PACKAGE_LOCATION Resources/resources/remaster)

    set(XWA_MACOS_EFFECT_FILES "${CMAKE_CURRENT_SOURCE_DIR}/resources/remaster/effects/effects.yaml")
    target_sources(xwa PRIVATE ${XWA_MACOS_EFFECT_FILES})
    set_source_files_properties(${XWA_MACOS_EFFECT_FILES} PROPERTIES
        HEADER_FILE_ONLY TRUE
        MACOSX_PACKAGE_LOCATION Resources/resources/remaster/effects)

    target_sources(xwa PRIVATE "${XWA_AERON_SCENE3D_DEFAULTS}")
    set_source_files_properties("${XWA_AERON_SCENE3D_DEFAULTS}" PROPERTIES
        HEADER_FILE_ONLY TRUE
        MACOSX_PACKAGE_LOCATION Resources/resources/aeron)
    if(XWA_AERON_NETWORKS)
        target_sources(xwa PRIVATE ${XWA_AERON_NETWORKS})
        set_source_files_properties(${XWA_AERON_NETWORKS} PROPERTIES
            HEADER_FILE_ONLY TRUE
            MACOSX_PACKAGE_LOCATION Resources/resources/aeron/networks)
    endif()

    # The font of the OpenXWA Options window, and the fonts that the mod
    # importer gives the mods it makes.
    set(XWA_MACOS_FONT_FILES
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/assets/fonts/DejaVu-LICENSE.txt"
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/assets/fonts/DejaVuSans.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/assets/fonts/Inconsolata-Bold.ttf"
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/assets/fonts/Inconsolata-OFL.txt"
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/assets/fonts/menu.fnt"
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/assets/fonts/menu.ktx2")
    target_sources(xwa PRIVATE ${XWA_MACOS_FONT_FILES})
    set_source_files_properties(${XWA_MACOS_FONT_FILES} PROPERTIES
        HEADER_FILE_ONLY TRUE
        MACOSX_PACKAGE_LOCATION Resources/resources/assets/fonts)

    set(XWA_MACOS_SHADER_OUTPUTS ${AERON_SHADER_OUTPUTS} ${XWA_SHADER_OUTPUTS})
    target_sources(xwa PRIVATE ${XWA_MACOS_SHADER_OUTPUTS})
    set_source_files_properties(${XWA_MACOS_SHADER_OUTPUTS} PROPERTIES
        GENERATED TRUE
        MACOSX_PACKAGE_LOCATION Resources/shaders)

    add_custom_command(TARGET xwa POST_BUILD
        COMMAND ${CMAKE_COMMAND}
            "-DXWA_BUNDLE_CONTENT_DIR=$<TARGET_BUNDLE_CONTENT_DIR:xwa>"
            "-DXWA_SHADER_SOURCE_DIR=${CMAKE_BINARY_DIR}/shaders"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/macos/StageBundle.cmake"
        COMMENT "Staging OpenXWA macOS shaders"
        VERBATIM
    )

    install(TARGETS xwa BUNDLE DESTINATION .)

    set(XWA_MACOS_DEPENDENCY_DIRS)
    foreach(prefix IN LISTS CMAKE_PREFIX_PATH)
        list(APPEND XWA_MACOS_DEPENDENCY_DIRS "${prefix}/lib")
    endforeach()
    list(JOIN XWA_MACOS_DEPENDENCY_DIRS ";" XWA_MACOS_DEPENDENCY_DIRS)
    set(XWA_MACOS_FIXUP_BUNDLE "OpenXWA.app")
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/macos/FixupBundle.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/FixupMacBundle.cmake"
        @ONLY
    )
    install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/FixupMacBundle.cmake")
else()
    set(XWA_AERON_NETWORK_COPIES)
    foreach(file IN LISTS XWA_AERON_NETWORKS)
        get_filename_component(name "${file}" NAME)
        list(APPEND XWA_AERON_NETWORK_COPIES COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${file}" "$<TARGET_FILE_DIR:xwa>/resources/aeron/networks/${name}")
    endforeach()
    add_custom_target(xwa_aeron_resources
        COMMAND ${CMAKE_COMMAND} -E make_directory
            "$<TARGET_FILE_DIR:xwa>/resources/aeron/networks"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${XWA_AERON_SCENE3D_DEFAULTS}"
            "$<TARGET_FILE_DIR:xwa>/resources/aeron/scene3d_defaults.yaml"
        ${XWA_AERON_NETWORK_COPIES}
        DEPENDS "${XWA_AERON_SCENE3D_DEFAULTS}" ${XWA_AERON_NETWORKS}
        COMMENT "Staging Aeron's resources for OpenXWA"
        VERBATIM
    )
    add_dependencies(xwa xwa_aeron_resources)
    add_custom_command(TARGET xwa POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            ${CMAKE_CURRENT_SOURCE_DIR}/resources
            $<TARGET_FILE_DIR:xwa>/resources
        COMMENT "Staging OpenXWA application resources"
    )
endif()

if(WIN32)
    set_target_properties(xwa PROPERTIES WIN32_EXECUTABLE TRUE)

    # Executable icon and VERSIONINFO resource. FILEVERSION needs numeric
    # components; non-release versions such as 0.0.0-dev fall back to 0.0.0.
    enable_language(RC)
    if(XWA_VERSION MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)")
        set(XWA_VERSION_MAJOR ${CMAKE_MATCH_1})
        set(XWA_VERSION_MINOR ${CMAKE_MATCH_2})
        set(XWA_VERSION_PATCH ${CMAKE_MATCH_3})
    else()
        set(XWA_VERSION_MAJOR 0)
        set(XWA_VERSION_MINOR 0)
        set(XWA_VERSION_PATCH 0)
    endif()
    set(XWA_WINDOWS_ICON "${CMAKE_CURRENT_SOURCE_DIR}/cmake/windows/openxwa.ico")
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/windows/xwa.rc.in"
        "${CMAKE_CURRENT_BINARY_DIR}/xwa.rc"
        @ONLY)
    target_sources(xwa PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/xwa.rc")
endif()

if(XWA_BUILD_TOOLS)
    add_executable(mission_dump tools/mission_dump.c)
    target_include_directories(mission_dump PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src)

    # The bakes of xwa_asset_bake. The mod importer's art bakes use their
    # helpers.
    add_library(xwa_asset_bake_lib STATIC
        tools/xwa_asset_bake/bake_source.c
        tools/xwa_asset_bake/bake_flight_fonts.c
        tools/xwa_asset_bake/bake_fonts.c
        tools/xwa_asset_bake/bake_sprites.c
    )
    target_include_directories(xwa_asset_bake_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/xwa_asset_bake)
    target_link_libraries(xwa_asset_bake_lib PUBLIC xwa_2d_formats imgbake)

    add_executable(xwa_asset_bake tools/xwa_asset_bake/xwa_asset_bake.c)
    target_link_libraries(xwa_asset_bake PRIVATE xwa_asset_bake_lib)

    # Builds an atlas of 2D images from PNG files and image.yaml, for mod
    # authors.
    add_executable(xwa_image_cook tools/xwa_image_cook/xwa_image_cook.c)
    target_link_libraries(xwa_image_cook PRIVATE xwa_asset_bake_lib)
    aeron_drop_unused_code(xwa_image_cook)

    add_executable(imc_decode tools/imc_decode.c)
    target_link_libraries(imc_decode PRIVATE xwa_core)

    # Prints Markdown tables of the names that mod files use. It links the game
    # libraries because the name tables are there.
    add_executable(xwa_mod_tables tools/xwa_mod_tables.c)
    target_link_libraries(xwa_mod_tables PRIVATE xwa_core xwa_remaster)

    # Writes OpenXWA's stock effects,
    # resources/remaster/effects/effects.yaml, from the original
    # game's values: its image groups, its light law and its lens flare.
    add_executable(xwa_stock_effects tools/xwa_stock_effects.c)
    target_link_libraries(xwa_stock_effects PRIVATE xwa_core xwa_remaster xwa_asset_bake_lib)

endif()

if(XWA_BUILD_MOD_IMPORTER)
    # The mod importer's engine: it imports an XWA Upgrade installation into
    # a mod folder, in one process.
    add_library(xwa_mod_import_lib STATIC
        tools/mod_importer/authoring.c
        tools/mod_importer/bake_xwau.c
        tools/mod_importer/bake_xwau_flight.c
        tools/mod_importer/copies.c
        tools/mod_importer/download.c
        tools/mod_importer/effects.c
        tools/mod_importer/emissive_light.c
        tools/mod_importer/flipbook_effects.c
        tools/mod_importer/flipbooks.c
        tools/mod_importer/gpu_bc7.c
        tools/mod_importer/import.c
        tools/mod_importer/interior_light.c
        tools/mod_importer/light_export.c
        tools/mod_importer/light_phase.c
        tools/mod_importer/light_source.c
        tools/mod_importer/log.c
        tools/mod_importer/models.c
        tools/mod_importer/restore_textures.c
        tools/mod_importer/restored_export.c
        tools/mod_importer/restored_file.c
        tools/mod_importer/restored_set.c
        tools/mod_importer/reuse.c
        tools/mod_importer/ship_light.c
        tools/mod_importer/stock_formations.c
        tools/mod_importer/stock_keys.c
        tools/mod_importer/vr_hands.c
        tools/mod_importer/stock_model_defs.c
        tools/mod_importer/stock_projectiles.c
        tools/mod_importer/stock_tables.c
        # The importer's own copy of the game's craft and name tables. The
        # library is built without XWA_MODERN, so the tables keep their stock
        # sizes. stock_symbols.h renames their symbols so they don't clash
        # with the game's copy in xwa_core.
        tools/mod_importer/stock_names.c
        tools/mod_importer/stock_object_type.c
        tools/mod_importer/stock_object_type_info.c
    )
    target_include_directories(xwa_mod_import_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/tools/mod_importer)
    target_include_directories(xwa_mod_import_lib PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/aeron/third_party/xxhash)
    target_link_libraries(xwa_mod_import_lib
        PUBLIC aeron_tool_log xwau_files aeron_yaml_json aeron
        PRIVATE xwa_asset_bake_lib opt2gltf_tool xwau_import_lib aeron_gltf_cook_tool aeron_effect_library
            aeron_environment_bake_lib aeron_cjson aeron_flipbook_bake aeron_texture_restore_lib aeron_bcn_gpu aeron_envmap_gpu aeron_gltf_json
            aeron_http ${AERON_ZSTD})

    # The importer's command line. The tools package ships it
    # (packaging/tools/stage_tools.py).
    add_executable(xwa_mod_import tools/mod_importer/cli/main.c)
    target_link_libraries(xwa_mod_import PRIVATE xwa_mod_import_lib)
    set_target_properties(xwa_mod_import PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
    # Copy the networks' weights to networks/ beside the program, where it
    # finds them (cnn_network_path).
    add_dependencies(xwa_mod_import aeron_networks)
    # The program reads OpenXWA's fonts and remaster files from resources/
    # beside it. The game's build doesn't put them there on macOS, where
    # they go into the app bundle, and elsewhere only when the game is
    # built. So these two folders of resources/ are copied for the program.
    # The tools package ships the same two folders.
    file(GLOB_RECURSE XWA_MOD_IMPORT_RESOURCE_FILES CONFIGURE_DEPENDS
        RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/assets/fonts/*"
        "${CMAKE_CURRENT_SOURCE_DIR}/resources/remaster/*")
    set(XWA_MOD_IMPORT_RESOURCE_COPIES)
    foreach(file IN LISTS XWA_MOD_IMPORT_RESOURCE_FILES)
        get_filename_component(folder "${CMAKE_BINARY_DIR}/${file}" DIRECTORY)
        add_custom_command(
            OUTPUT "${CMAKE_BINARY_DIR}/${file}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${folder}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/${file}" "${CMAKE_BINARY_DIR}/${file}"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${file}"
            VERBATIM)
        list(APPEND XWA_MOD_IMPORT_RESOURCE_COPIES "${CMAKE_BINARY_DIR}/${file}")
    endforeach()
    add_custom_target(xwa_mod_import_resources DEPENDS ${XWA_MOD_IMPORT_RESOURCE_COPIES})
    add_dependencies(xwa_mod_import xwa_mod_import_resources)

    # The Mods tab of OpenXWA's options window, which imports mods.
    target_sources(xwa PRIVATE src/xwa_app/options/mods_import.c)
    target_link_libraries(xwa PRIVATE xwa_mod_import_lib)
endif()

# The simulation must give the same results on all computers. The compiler must
# not merge a multiplication and an addition, which rounds differently.
if(MSVC)
    target_compile_options(xwa_core PRIVATE /fp:precise)
else()
    target_compile_options(xwa_core PRIVATE -ffp-contract=off)
endif()

if(MSVC)
    target_compile_options(xwa_core PRIVATE /W4)
    target_compile_options(xwa PRIVATE /W4)
    target_compile_options(xwa_install PRIVATE /W4)
else()
    target_compile_options(xwa_core PRIVATE -Wall -Wextra -Wpedantic -Wno-deprecated-declarations -fno-common)
    target_compile_options(xwa PRIVATE -Wall -Wextra -Wpedantic -Wno-deprecated-declarations -fno-common)
    target_compile_options(xwa_install PRIVATE
        -Wall -Wextra -Wpedantic -Wno-deprecated-declarations -fno-common)
endif()
if(XWA_BUILD_TOOLS)
    if(MSVC)
        target_compile_options(mission_dump PRIVATE /W4)
        target_compile_options(imc_decode PRIVATE /W4)
    else()
        target_compile_options(mission_dump PRIVATE
            -Wall -Wextra -Wpedantic -Wno-deprecated-declarations -fno-common)
        target_compile_options(imc_decode PRIVATE
            -Wall -Wextra -Wpedantic -Wno-deprecated-declarations -fno-common)
    endif()
endif()
if(XWA_BUILD_MOD_IMPORTER)
    if(MSVC)
        target_compile_options(xwa_mod_import_lib PRIVATE /W4)
        target_compile_options(xwa_mod_import PRIVATE /W4)
    else()
        target_compile_options(xwa_mod_import_lib PRIVATE -Wall -Wextra -Wpedantic)
        target_compile_options(xwa_mod_import PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endif()

# Every C and C++ file of the project. The aeron submodule formats its own
# files with its aeron-format target, and its third_party folder keeps the
# upstream formatting. The .inc data tables are left as they are, and so are generated files.
file(GLOB_RECURSE XWA_FORMAT_FILES CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/src/*.c"
    "${CMAKE_SOURCE_DIR}/src/*.h"
    "${CMAKE_SOURCE_DIR}/src/*.cpp"
    "${CMAKE_SOURCE_DIR}/src/*.hpp"
    "${CMAKE_SOURCE_DIR}/tools/*.c"
    "${CMAKE_SOURCE_DIR}/tools/*.h"
    "${CMAKE_SOURCE_DIR}/tools/*.cpp"
    "${CMAKE_SOURCE_DIR}/tools/*.hpp"
)
# packaging/icons/icon_tools.py writes this file.
list(FILTER XWA_FORMAT_FILES EXCLUDE REGEX "/src/xwa_app/window_icon\\.h$")

find_program(CLANG_FORMAT clang-format)
if(CLANG_FORMAT)
    add_custom_target(format
        COMMAND ${CLANG_FORMAT} --Wno-error=unknown -i ${XWA_FORMAT_FILES}
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        COMMENT "Formatting C sources with clang-format"
    )

    add_custom_target(format-check
        COMMAND ${CLANG_FORMAT} --Wno-error=unknown --dry-run --Werror ${XWA_FORMAT_FILES}
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        COMMENT "Checking C source formatting"
    )
else()
    add_custom_target(format
        COMMAND ${CMAKE_COMMAND} -E echo "clang-format not found; cannot format sources"
    )

    add_custom_target(format-check
        COMMAND ${CMAKE_COMMAND} -E echo "clang-format not found; cannot check source formatting"
        COMMAND ${CMAKE_COMMAND} -E false
    )
endif()
