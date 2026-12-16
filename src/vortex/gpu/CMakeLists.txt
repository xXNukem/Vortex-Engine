add_library(vortex_gpu STATIC device.cpp presenter.cpp diagnostics.cpp)
add_library(Vortex::GPU ALIAS vortex_gpu)
set_target_properties(vortex_gpu PROPERTIES EXPORT_NAME GPU CXX_EXTENSIONS NO)
target_compile_features(vortex_gpu PUBLIC cxx_std_17)
target_link_libraries(vortex_gpu PUBLIC SDL3::SDL3)
target_include_directories(vortex_gpu PUBLIC
    "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../../../include>"
    "$<INSTALL_INTERFACE:include>")

target_sources(vortex_gpu PRIVATE perspective.cpp texture_upload.cpp overlay_pass.cpp prepared_span_scene.cpp scene_renderer.cpp walls.cpp planes.cpp sprites.cpp materials.cpp surface_effects.cpp postprocess.cpp)
target_link_libraries(vortex_gpu PUBLIC Vortex::CPU)
foreach(pass IN ITEMS perspective overlay walls horizontal prepared planes sprites paint postprocess)
    set(msl ${pass}.hlsl)
    if(pass STREQUAL horizontal OR pass STREQUAL prepared OR pass STREQUAL walls OR pass STREQUAL planes)
        set(msl ${pass}.metal)
    endif()
    vortex_embed_shader(TARGETS vortex_gpu HEADER ${pass}_shaders.h HLSL ${pass}.hlsl MSL ${msl})
endforeach()
