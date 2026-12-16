# A provider is an ordinary static library. Its C++ namespace matches its
# target name. Keep native dependencies private to the data adapter.
function(vortex_add_level_provider name source)
    add_library(${name} STATIC "${source}")
    target_link_libraries(${name} PUBLIC Vortex::Core PRIVATE ${ARGN})
    set_target_properties(${name} PROPERTIES CXX_EXTENSIONS OFF)
endfunction()

# Generate only the link table. The client source is identical for a single
# provider, multiple providers or application-supplied imported targets.
function(vortex_add_level_inspector target)
    if(ARGC LESS 2)
        message(FATAL_ERROR "At least one level provider is required")
    endif()
    set(declarations "")
    set(entries "")
    foreach(provider IN LISTS ARGN)
        if(NOT TARGET "${provider}" OR NOT provider MATCHES "^[A-Za-z_][A-Za-z_0-9]*$")
            message(FATAL_ERROR "Expected a provider target with a C++ identifier")
        endif()
        string(APPEND declarations "namespace ${provider} { vortex::world::OpenLevelSource open; }\n")
        string(APPEND entries "    {\"${provider}\", &${provider}::open},\n")
    endforeach()
    set(registry "${CMAKE_CURRENT_BINARY_DIR}/${target}_registry")
    file(GENERATE OUTPUT "${registry}/providers.h"
        CONTENT "#pragma once\n#include <vortex/world/provider.h>\n${declarations}constexpr vortex::world::Provider providers[]{\n${entries}};\n")
    add_executable(${target} "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/inspect_level.cpp")
    target_include_directories(${target} PRIVATE "${registry}")
    target_link_libraries(${target} PRIVATE Vortex::Core ${ARGN})
    set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
endfunction()
