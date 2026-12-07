add_executable(vortex_gpu_demo main.cpp wall_demo.cpp)
target_link_libraries(vortex_gpu_demo PRIVATE Vortex::GPU)
vortex_embed_shader(TARGETS vortex_gpu_demo HEADER triangle_shader.h
    HLSL shaders/triangle.hlsl MSL shaders/triangle.metal)

option(VORTEX_TEST_GPU_EFFECTS "Run the native GPU effects image and upload comparisons (graphical desktop required)" OFF)
if(BUILD_TESTING AND VORTEX_TEST_GPU_EFFECTS)
    add_test(NAME vortex_gpu_fisheye COMMAND vortex_gpu_demo --verify-fisheye)
    add_test(NAME vortex_gpu_surface_effects COMMAND vortex_gpu_demo --verify-effects)
endif()

if(BUILD_TESTING AND VORTEX_TEST_GPU_EFFECTS)
    foreach(direction IN ITEMS vertical horizontal)
        set(test vortex_gpu_${direction}_spans)
        add_executable(${test}_test ${direction}_spans_test.cpp)
        target_link_libraries(${test}_test PRIVATE Vortex::GPU)
        add_test(NAME ${test} COMMAND ${test}_test)
    endforeach()
endif()
