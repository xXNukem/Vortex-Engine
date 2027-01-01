add_executable(vortex_animation animation.cpp)
target_link_libraries(vortex_animation PRIVATE Vortex::CPU)
set_target_properties(vortex_animation PROPERTIES CXX_EXTENSIONS NO)
add_test(NAME vortex_animation COMMAND vortex_animation)

add_executable(vortex_particle_visuals particle_visuals.cpp)
target_link_libraries(vortex_particle_visuals PRIVATE Vortex::CPU)
set_target_properties(vortex_particle_visuals PROPERTIES CXX_EXTENSIONS NO)
add_test(NAME vortex_particle_visuals COMMAND vortex_particle_visuals)

add_executable(vortex_effect_attachments effect_attachments.cpp)
target_link_libraries(vortex_effect_attachments PRIVATE Vortex::CPU)
set_target_properties(vortex_effect_attachments PROPERTIES CXX_EXTENSIONS NO)
add_test(NAME vortex_effect_attachments COMMAND vortex_effect_attachments)

add_executable(vortex_paint_atlas_v9 paint_atlas_v9.cpp)
target_link_libraries(vortex_paint_atlas_v9 PRIVATE Vortex::CPU)
set_target_properties(vortex_paint_atlas_v9 PROPERTIES CXX_EXTENSIONS NO)
add_test(NAME vortex_paint_atlas_v9 COMMAND vortex_paint_atlas_v9)

add_executable(vortex_gore_v8_regressions gore_v8_regressions.cpp)
target_link_libraries(vortex_gore_v8_regressions PRIVATE Vortex::CPU)
set_target_properties(vortex_gore_v8_regressions PROPERTIES CXX_EXTENSIONS NO)
add_test(NAME vortex_gore_v8_regressions COMMAND vortex_gore_v8_regressions)

add_executable(vortex_stain_accumulation stain_accumulation.cpp)
target_link_libraries(vortex_stain_accumulation PRIVATE Vortex::CPU)
set_target_properties(vortex_stain_accumulation PROPERTIES CXX_EXTENSIONS NO)
add_test(NAME vortex_stain_accumulation COMMAND vortex_stain_accumulation)

add_executable(vortex_particle_profiles particle_profiles.cpp)
target_link_libraries(vortex_particle_profiles PRIVATE Vortex::CPU)
set_target_properties(vortex_particle_profiles PROPERTIES CXX_EXTENSIONS NO)
add_test(NAME vortex_particle_profiles COMMAND vortex_particle_profiles)

add_executable(vortex_impact_response impact_response.cpp)
target_link_libraries(vortex_impact_response PRIVATE Vortex::CPU)
set_target_properties(vortex_impact_response PROPERTIES CXX_EXTENSIONS NO)
add_test(NAME vortex_impact_response COMMAND vortex_impact_response)

add_executable(vortex_effect_system effect_system.cpp)
target_link_libraries(vortex_effect_system PRIVATE Vortex::CPU)
set_target_properties(vortex_effect_system PROPERTIES CXX_EXTENSIONS NO)
add_test(NAME vortex_effect_system COMMAND vortex_effect_system)

add_executable(vortex_cpu_decals decal_renderer.cpp)
target_link_libraries(vortex_cpu_decals PRIVATE Vortex::CPU)
set_target_properties(vortex_cpu_decals PROPERTIES CXX_EXTENSIONS NO)
add_test(NAME vortex_cpu_decals COMMAND vortex_cpu_decals)

# These tests use standard assertions as their oracles. Keep them enabled
# for optimized builds without changing compilation of the engine itself.
foreach(test IN ITEMS vortex_particle_visuals vortex_effect_attachments vortex_paint_atlas_v9
                      vortex_gore_v8_regressions vortex_stain_accumulation vortex_impact_response
                      vortex_effect_system vortex_cpu_decals vortex_particle_profiles)
    if(MSVC)
        target_compile_options(${test} PRIVATE /UNDEBUG)
    else()
        target_compile_options(${test} PRIVATE -UNDEBUG)
    endif()
endforeach()

add_executable(vortex_masked_walls masked_walls.cpp)
target_link_libraries(vortex_masked_walls PRIVATE Vortex::CPU)
set_target_properties(vortex_masked_walls PROPERTIES CXX_EXTENSIONS NO)
add_test(NAME vortex_masked_walls COMMAND vortex_masked_walls)

add_executable(vortex_cpu_scene cpu_scene.cpp region_scene.cpp)
target_link_libraries(vortex_cpu_scene PRIVATE Vortex::CPU)
set_target_properties(vortex_cpu_scene PROPERTIES CXX_EXTENSIONS NO)
add_test(NAME vortex_cpu_scene COMMAND vortex_cpu_scene)

add_executable(vortex_sn76489_test sn76489.cpp)
target_link_libraries(vortex_sn76489_test PRIVATE Vortex::Audio)
set_target_properties(vortex_sn76489_test PROPERTIES CXX_EXTENSIONS NO)
add_test(NAME vortex_sn76489 COMMAND vortex_sn76489_test)

add_executable(vortex_audio_consumer audio_consumer.cpp)
target_link_libraries(vortex_audio_consumer PRIVATE Vortex::Audio)
set_target_properties(vortex_audio_consumer PROPERTIES CXX_EXTENSIONS NO)
add_test(NAME vortex_audio_consumer COMMAND vortex_audio_consumer)

if(VORTEX_ENABLE_FM)
    add_executable(vortex_opn2_test opn2.cpp)
    target_link_libraries(vortex_opn2_test PRIVATE Vortex::Audio)
    set_target_properties(vortex_opn2_test PROPERTIES CXX_EXTENSIONS NO)
    add_test(NAME vortex_opn2 COMMAND vortex_opn2_test)
    add_executable(vortex_fm_test fm.cpp)
    target_link_libraries(vortex_fm_test PRIVATE Vortex::Audio)
    set_target_properties(vortex_fm_test PROPERTIES CXX_EXTENSIONS NO)
    add_test(NAME vortex_fm COMMAND vortex_fm_test)
endif()

if(TARGET Vortex::AudioSDL)
    add_executable(vortex_audio_sdl_tests audio_sdl.cpp)
    target_link_libraries(vortex_audio_sdl_tests PRIVATE Vortex::AudioSDL)
    set_target_properties(vortex_audio_sdl_tests PROPERTIES CXX_EXTENSIONS NO)
    add_test(NAME vortex_audio_sdl COMMAND vortex_audio_sdl_tests)
endif()

if(TARGET Vortex::InputSDL)
    add_executable(vortex_event_state event_state.cpp)
    target_link_libraries(vortex_event_state PRIVATE Vortex::InputSDL)
    add_test(NAME vortex_event_state COMMAND vortex_event_state)
    set_tests_properties(vortex_event_state PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(vortex_input_sdl_tests input_sdl.cpp)
    target_link_libraries(vortex_input_sdl_tests PRIVATE Vortex::InputSDL)
    set_target_properties(vortex_input_sdl_tests PROPERTIES CXX_EXTENSIONS NO)
    add_test(NAME vortex_input_sdl COMMAND vortex_input_sdl_tests)
    set_tests_properties(vortex_input_sdl PROPERTIES SKIP_RETURN_CODE 77)
endif()

option(VORTEX_BUILD_RENDER_BENCHMARK "Build the standalone CPU render benchmark" OFF)
if(VORTEX_BUILD_RENDER_BENCHMARK)
    foreach(target vortex_render_benchmark vortex_render_profile)
        add_executable(${target} render_benchmark.cpp)
        target_link_libraries(${target} PRIVATE Vortex::CPU)
        set_target_properties(${target} PROPERTIES CXX_EXTENSIONS NO)
    endforeach()
    target_sources(vortex_render_profile PRIVATE
        ../../src/vortex/render/first_person/scene_renderer.cpp
        ../../src/vortex/render/first_person/sprites/sprite_renderer.cpp)
    target_include_directories(vortex_render_profile PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_compile_definitions(vortex_render_profile PRIVATE VORTEX_RENDER_PROFILE)
endif()

add_executable(vortex_decal_multithread decal_multithread.cpp)
target_link_libraries(vortex_decal_multithread PRIVATE Vortex::CPU)
add_test(NAME vortex_decal_multithread COMMAND vortex_decal_multithread)

add_executable(vortex_grid_planes grid_planes.cpp)
target_link_libraries(vortex_grid_planes PRIVATE Vortex::CPU)
add_test(NAME vortex_grid_planes COMMAND vortex_grid_planes)

add_executable(vortex_grid_traversal grid_traversal.cpp)
target_link_libraries(vortex_grid_traversal PRIVATE Vortex::CPU)
add_test(NAME vortex_grid_traversal COMMAND vortex_grid_traversal)

add_executable(vortex_vertical_spans vertical_spans.cpp)
target_link_libraries(vortex_vertical_spans PRIVATE Vortex::CPU)
add_test(NAME vortex_vertical_spans COMMAND vortex_vertical_spans)

add_executable(vortex_sprite_sampling sprite_sampling.cpp)
target_link_libraries(vortex_sprite_sampling PRIVATE Vortex::CPU)
add_test(NAME vortex_sprite_sampling COMMAND vortex_sprite_sampling)

add_executable(vortex_core_geometry core_geometry.cpp plane_regions.cpp subdivision.cpp planar_faces.cpp)
target_link_libraries(vortex_core_geometry PRIVATE Vortex::CPU)
add_test(NAME vortex_core_geometry COMMAND vortex_core_geometry)

if(TARGET SDL3::SDL3)
    add_test(NAME vortex_parent_sdl COMMAND ${CMAKE_COMMAND}
        -S "${CMAKE_CURRENT_SOURCE_DIR}/parent_sdl" -B "${CMAKE_CURRENT_BINARY_DIR}/parent_sdl"
        "-DSDL3_DIR=${SDL3_DIR}")
endif()

add_executable(vortex_subsystem_contracts subsystem_contracts.cpp)
target_link_libraries(vortex_subsystem_contracts PRIVATE Vortex::CPU)
add_test(NAME vortex_subsystem_contracts COMMAND vortex_subsystem_contracts)

add_executable(vortex_stepped_column stepped_column.cpp)
target_link_libraries(vortex_stepped_column PRIVATE Vortex::CPU)
add_test(NAME vortex_stepped_column COMMAND vortex_stepped_column)

if(TARGET Vortex::GPU)
    add_executable(vortex_column_target column_target.cpp)
    target_link_libraries(vortex_column_target PRIVATE Vortex::GPU)
    if(TARGET Vortex::PresentationSDL AND SDL3_VERSION VERSION_GREATER_EQUAL 3.4)
        target_compile_definitions(vortex_column_target PRIVATE TEST_FRAME_LAYERS)
        target_link_libraries(vortex_column_target PRIVATE Vortex::PresentationSDL)
    endif()
    add_test(NAME vortex_column_target COMMAND vortex_column_target)
    set_tests_properties(vortex_column_target PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(vortex_copy_pass copy_pass.cpp)
    target_link_libraries(vortex_copy_pass PRIVATE Vortex::Core SDL3::SDL3)
    add_test(NAME vortex_copy_pass COMMAND vortex_copy_pass)
    set_tests_properties(vortex_copy_pass PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(vortex_scene_residency scene_residency.cpp)
    target_link_libraries(vortex_scene_residency PRIVATE Vortex::GPU)
    get_target_property(vortex_test_sdl_type SDL3::SDL3 TYPE)
    if(APPLE AND vortex_test_sdl_type STREQUAL "SHARED_LIBRARY")
        target_sources(vortex_scene_residency PRIVATE overlay_faults.cpp)
        target_compile_definitions(vortex_scene_residency PRIVATE VORTEX_TEST_OVERLAY_FAULTS)
    endif()
    add_test(NAME vortex_scene_residency COMMAND vortex_scene_residency)
    add_test(NAME vortex_postprocess_inputs COMMAND vortex_scene_residency --postprocess-inputs)
    add_test(NAME vortex_software_window COMMAND vortex_scene_residency --software-window)
    set_tests_properties(vortex_software_window PROPERTIES ENVIRONMENT "SDL_VIDEO_DRIVER=dummy" SKIP_RETURN_CODE 77)
    set_tests_properties(vortex_scene_residency PROPERTIES SKIP_RETURN_CODE 77)
endif()

if(TARGET Vortex::PresentationSDL)
    add_executable(vortex_presentation_sdl_tests presentation_sdl.cpp)
    target_link_libraries(vortex_presentation_sdl_tests PRIVATE Vortex::PresentationSDL Vortex::Core)
    add_test(NAME vortex_presentation_sdl COMMAND vortex_presentation_sdl_tests)

    add_executable(vortex_display_sdl display_sdl.cpp)
    target_link_libraries(vortex_display_sdl PRIVATE Vortex::PresentationSDL)
    add_test(NAME vortex_display_sdl COMMAND vortex_display_sdl)
    set_tests_properties(vortex_display_sdl PROPERTIES SKIP_RETURN_CODE 77)

    add_executable(vortex_sdl_flat_view sdl_flat_view.cpp)
    target_link_libraries(vortex_sdl_flat_view PRIVATE Vortex::CPU Vortex::PresentationSDL)
    add_test(NAME vortex_sdl_flat_view COMMAND vortex_sdl_flat_view)
endif()

add_executable(vortex_projected_segment projected_segment.cpp)
target_link_libraries(vortex_projected_segment PRIVATE Vortex::CPU)
add_test(NAME vortex_projected_segment COMMAND vortex_projected_segment)

add_executable(vortex_sliding_opening sliding_opening.cpp)
target_link_libraries(vortex_sliding_opening PRIVATE Vortex::Core)
add_test(NAME vortex_sliding_opening COMMAND vortex_sliding_opening)

add_executable(vortex_integer_line integer_line.cpp)
target_link_libraries(vortex_integer_line PRIVATE Vortex::Core)
add_test(NAME vortex_integer_line COMMAND vortex_integer_line)

add_executable(vortex_simulation_mechanisms simulation_mechanisms.cpp)
target_link_libraries(vortex_simulation_mechanisms PRIVATE Vortex::Core)
add_test(NAME vortex_simulation_mechanisms COMMAND vortex_simulation_mechanisms)

foreach(system indexed_runs timeline pointer indexed_text display_layout map_view overlay_frame indexed_page)
    add_executable(vortex_${system} ${system}.cpp)
    target_link_libraries(vortex_${system} PRIVATE Vortex::Core)
    set_target_properties(vortex_${system} PROPERTIES CXX_EXTENSIONS NO)
    add_test(NAME vortex_${system} COMMAND vortex_${system})
endforeach()

foreach(system mechanisms light_field opening_system actor_system flight_system ray_world scene_resources tabulated_walls)
    add_executable(vortex_${system} ${system}.cpp)
    target_link_libraries(vortex_${system} PRIVATE Vortex::CPU)
    set_target_properties(vortex_${system} PROPERTIES CXX_EXTENSIONS NO)
    add_test(NAME vortex_${system} COMMAND vortex_${system})
endforeach()

add_executable(vortex_vertical_regions vertical_regions.cpp)
target_link_libraries(vortex_vertical_regions PRIVATE Vortex::CPU)
set_target_properties(vortex_vertical_regions PROPERTIES CXX_EXTENSIONS NO)
add_test(NAME vortex_vertical_regions COMMAND vortex_vertical_regions)

add_executable(vortex_block_stream block_stream.cpp)
target_link_libraries(vortex_block_stream PRIVATE Vortex::Audio Vortex::Core)
add_test(NAME vortex_block_stream COMMAND vortex_block_stream)
add_executable(vortex_world_queries world_queries.cpp)
target_link_libraries(vortex_world_queries PRIVATE Vortex::Core)
add_test(NAME vortex_world_queries COMMAND vortex_world_queries)
vortex_add_level_provider(synthetic_source ../../examples/inspect/synthetic.cpp)
vortex_add_level_inspector(vortex_inspector synthetic_source)
add_test(NAME vortex_inspector COMMAND vortex_inspector synthetic all)
add_executable(vortex_indexed_patches indexed_patches.cpp)
target_link_libraries(vortex_indexed_patches PRIVATE Vortex::Core)
add_test(NAME vortex_indexed_patches COMMAND vortex_indexed_patches)

if(VORTEX_BUILD_RENDER_BENCHMARK)
    add_executable(vortex_lighting_benchmark lighting_bench.cpp)
    target_link_libraries(vortex_lighting_benchmark PRIVATE Vortex::CPU)
endif()

add_executable(vortex_lighting lighting.cpp)
target_link_libraries(vortex_lighting PRIVATE Vortex::CPU)
add_test(NAME vortex_lighting COMMAND vortex_lighting)
add_executable(vortex_continuity continuous_lighting.cpp)
target_link_libraries(vortex_continuity PRIVATE Vortex::CPU)
add_test(NAME vortex_continuity COMMAND vortex_continuity)

add_executable(vortex_perspective perspective.cpp)
target_link_libraries(vortex_perspective PRIVATE Vortex::CPU)
add_test(NAME vortex_perspective COMMAND vortex_perspective)

add_executable(vortex_leaf_faces leaf_faces.cpp)
target_link_libraries(vortex_leaf_faces PRIVATE Vortex::CPU)
add_test(NAME vortex_leaf_faces COMMAND vortex_leaf_faces)

add_executable(vortex_walk_space walk_space.cpp)
target_link_libraries(vortex_walk_space PRIVATE Vortex::Core)
add_test(NAME vortex_walk_space COMMAND vortex_walk_space)
# The exact-field reference evaluates each multiplication separately.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(vortex_leaf_faces PRIVATE -ffp-contract=off)
endif()

add_executable(vortex_runtime runtime.cpp)
target_link_libraries(vortex_runtime PRIVATE Vortex::CPU)
add_test(NAME vortex_runtime COMMAND vortex_runtime)

add_executable(vortex_ray_lighting ray_lighting.cpp)
target_link_libraries(vortex_ray_lighting PRIVATE Vortex::CPU)
add_test(NAME vortex_ray_lighting COMMAND vortex_ray_lighting)
add_executable(vortex_grid_ray grid_ray.cpp)
target_link_libraries(vortex_grid_ray PRIVATE Vortex::CPU)
add_test(NAME vortex_grid_ray COMMAND vortex_grid_ray)

add_executable(vortex_stepped_grid stepped_grid.cpp)
target_link_libraries(vortex_stepped_grid PRIVATE Vortex::CPU)
add_test(NAME vortex_stepped_grid COMMAND vortex_stepped_grid)

add_executable(vortex_grid_visibility grid_visibility.cpp)
target_link_libraries(vortex_grid_visibility PRIVATE Vortex::CPU)
add_test(NAME vortex_grid_visibility COMMAND vortex_grid_visibility)
