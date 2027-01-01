add_library(vortex_gpu STATIC device.cpp presenter.cpp diagnostics.cpp)
add_library(Vortex::GPU ALIAS vortex_gpu)
set_target_properties(vortex_gpu PROPERTIES EXPORT_NAME GPU CXX_EXTENSIONS NO)
target_compile_features(vortex_gpu PUBLIC cxx_std_17)
target_link_libraries(vortex_gpu PUBLIC SDL3::SDL3)
target_include_directories(vortex_gpu PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../../../include>"
    "$<INSTALL_INTERFACE:include>")

target_sources(vortex_gpu PRIVATE column_target.cpp perspective.cpp texture_upload.cpp overlay_pass.cpp prepared_span_scene.cpp scene_renderer.cpp walls.cpp planes.cpp sprites.cpp materials.cpp surface_effects.cpp postprocess.cpp)
target_link_libraries(vortex_gpu PUBLIC Vortex::CPU)
# The indexed resolve and the RGBA passes share both material responses.
set(response_source "${CMAKE_CURRENT_SOURCE_DIR}/light_response.inc")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${response_source}")
file(READ "${response_source}" response)
foreach(pass IN ITEMS overlay sprites)
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/${pass}.hlsl")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${source}")
    file(READ "${source}" shader)
    set(combined "${CMAKE_CURRENT_BINARY_DIR}/${pass}.hlsl")
    file(CONFIGURE OUTPUT "${combined}" CONTENT "@response@\n@shader@" @ONLY)
    vortex_embed_shader(TARGETS vortex_gpu HEADER ${pass}_shaders.h HLSL "${combined}" MSL "${combined}")
endforeach()
foreach(pass IN ITEMS perspective walls horizontal prepared planes paint postprocess)
    set(msl ${pass}.hlsl)
    if(pass STREQUAL horizontal OR pass STREQUAL prepared OR pass STREQUAL walls OR pass STREQUAL planes)
        set(msl ${pass}.metal)
    endif()
    vortex_embed_shader(TARGETS vortex_gpu HEADER ${pass}_shaders.h HLSL ${pass}.hlsl MSL ${msl})
endforeach()

# Keep the ordinary shaders and column layout unchanged. Generate the
# storage-buffer variants from exactly the same projection and texel code.
foreach(pass IN ITEMS walls planes paint)
    foreach(lang IN ITEMS hlsl metal)
        if(pass STREQUAL paint)
            set(source "${CMAKE_CURRENT_SOURCE_DIR}/paint.hlsl")
            set(prefix "#define VORTEX_PAINT 1")
        else()
            set(source "${CMAKE_CURRENT_SOURCE_DIR}/${pass}.${lang}")
            set(prefix "")
        endif()
        set(common "${CMAKE_CURRENT_SOURCE_DIR}/ray_lighting.inc")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${common}" "${source}")
        file(READ "${common}" lighting)
        file(READ "${source}" shader)
        file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/lit_${pass}.${lang}"
            CONTENT "@prefix@\n@response@\n@lighting@\n@shader@" @ONLY)
    endforeach()
    vortex_embed_shader(TARGETS vortex_gpu HEADER lit_${pass}_shaders.h
        HLSL "${CMAKE_CURRENT_BINARY_DIR}/lit_${pass}.hlsl"
        MSL "${CMAKE_CURRENT_BINARY_DIR}/lit_${pass}.metal")
endforeach()
