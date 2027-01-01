find_package(Threads REQUIRED)

add_library(vortex_core INTERFACE)
add_library(Vortex::Core ALIAS vortex_core)
target_include_directories(vortex_core INTERFACE
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../../include>"
    "$<INSTALL_INTERFACE:include>")
target_compile_features(vortex_core INTERFACE cxx_std_17)

add_library(vortex_cpu STATIC
    effects/effect_system.cpp
    effects/particle_visuals.cpp
    effects/impact_response.cpp
    effects/stain_accumulation.cpp
    render/worker_pool.cpp
    render/lighting.cpp
    render/first_person/ray_lighting.cpp
    render/first_person/scene_renderer.cpp
    render/first_person/perspective.cpp
    render/first_person/indexed_grid.cpp
    render/first_person/decals/decal_renderer.cpp
    render/first_person/decals/perspective_paint.cpp
    render/first_person/raycast/tabulated_projection.cpp
    render/first_person/raycast/projected_segment.cpp
    render/first_person/raycast/grid_traversal.cpp
    render/first_person/raycast/raycast.cpp
    render/first_person/walls/wall_raster.cpp
    render/first_person/walls/tabulated_walls.cpp
    render/first_person/walls/vertical_spans.cpp
    render/first_person/postprocess/fisheye_effect.cpp
    render/first_person/planes/plane_renderer.cpp
    render/first_person/planes/plane_regions.cpp
    render/first_person/planes/grid_planes.cpp
    render/first_person/planes/plane_material.cpp
    render/first_person/sprites/indexed_actors.cpp
    render/first_person/sprites/indexed_billboards.cpp
    render/first_person/sprites/sprite_renderer.cpp)
add_library(Vortex::CPU ALIAS vortex_cpu)

target_link_libraries(vortex_cpu PUBLIC Vortex::Core PRIVATE Threads::Threads)
target_compile_features(vortex_cpu PUBLIC cxx_std_17)
set_target_properties(vortex_cpu PROPERTIES CXX_EXTENSIONS NO)

add_library(vortex_audio STATIC audio/mixer.cpp audio/sn76489.cpp)
target_compile_definitions(vortex_audio PUBLIC VORTEX_HAS_SN76489=1)
add_library(Vortex::Audio ALIAS vortex_audio)
target_include_directories(vortex_audio PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../../include>"
    "$<INSTALL_INTERFACE:include>")
target_compile_features(vortex_audio PUBLIC cxx_std_17)
set_target_properties(vortex_audio PROPERTIES CXX_EXTENSIONS NO)

if(VORTEX_ENABLE_FM)
    include(FetchContent)
    # OPL, OPN and their link dependencies. Keep the
    # upstream objects inside the existing Audio archive, including installs.
    if(POLICY CMP0135)
        cmake_policy(SET CMP0135 NEW)
    endif()
    FetchContent_Declare(ymfm
        URL https://codeload.github.com/aaronsgiles/ymfm/tar.gz/7c14828549bcfc0fde5347aa32518eb25386d68b
        URL_HASH SHA256=d7d4d005bbf0b26ee00eae20609db08b5775e9071e1f47e79e1f1d0d53e10460)
    FetchContent_MakeAvailable(ymfm)
    set(ymfm_sources
        "${ymfm_SOURCE_DIR}/src/ymfm_opl.cpp"
        "${ymfm_SOURCE_DIR}/src/ymfm_opn.cpp"
        "${ymfm_SOURCE_DIR}/src/ymfm_ssg.cpp"
        "${ymfm_SOURCE_DIR}/src/ymfm_adpcm.cpp"
        "${ymfm_SOURCE_DIR}/src/ymfm_pcm.cpp")
    target_sources(vortex_audio PRIVATE audio/fm.cpp audio/opn2.cpp ${ymfm_sources})
    target_include_directories(vortex_audio SYSTEM PRIVATE "${ymfm_SOURCE_DIR}/src")
    target_compile_definitions(vortex_audio PUBLIC VORTEX_HAS_FM=1 VORTEX_HAS_OPN2=1)
    target_link_libraries(vortex_audio PUBLIC Vortex::Core)
endif()

if(VORTEX_ENABLE_SDL3 AND TARGET SDL3::SDL3)
    add_library(vortex_presentation_sdl STATIC platform/sdl_presentation.cpp platform/frame_layers.cpp)
    add_library(Vortex::PresentationSDL ALIAS vortex_presentation_sdl)
    if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        enable_language(OBJCXX)
        target_sources(vortex_presentation_sdl PRIVATE platform/metal_drawables.mm)
        set_target_properties(vortex_presentation_sdl PROPERTIES OBJCXX_STANDARD 17 OBJCXX_STANDARD_REQUIRED YES)
        target_link_libraries(vortex_presentation_sdl PRIVATE "-framework QuartzCore")
    endif()
    target_include_directories(vortex_presentation_sdl PUBLIC "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../../include>" "$<INSTALL_INTERFACE:include>")
    target_compile_features(vortex_presentation_sdl PUBLIC cxx_std_17)
    target_link_libraries(vortex_presentation_sdl PUBLIC SDL3::SDL3 vortex_core)
    add_library(vortex_audio_sdl STATIC audio/sdl_player.cpp)
    add_library(Vortex::AudioSDL ALIAS vortex_audio_sdl)
    target_link_libraries(vortex_audio_sdl PUBLIC Vortex::Audio SDL3::SDL3)
    set_target_properties(vortex_audio_sdl PROPERTIES CXX_EXTENSIONS NO)

    add_library(vortex_input_sdl STATIC input/sdl_input.cpp)
    add_library(Vortex::InputSDL ALIAS vortex_input_sdl)
    target_include_directories(vortex_input_sdl PUBLIC
        "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../../include>"
        "$<INSTALL_INTERFACE:include>")
    target_link_libraries(vortex_input_sdl PUBLIC vortex_core SDL3::SDL3)
    if(APPLE)
        target_link_libraries(vortex_input_sdl PRIVATE "-framework CoreGraphics")
    endif()
    target_compile_features(vortex_input_sdl PUBLIC cxx_std_17)
    set_target_properties(vortex_input_sdl PROPERTIES CXX_EXTENSIONS NO)
endif()
