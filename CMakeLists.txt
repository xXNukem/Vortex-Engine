cmake_minimum_required(VERSION 3.21)

project(VortexEngine
    VERSION 0.1.0
    LANGUAGES CXX
)

option(VORTEX_ENABLE_SDL3 "Build the SDL3 audio, input and presentation backends" ON)

option(VORTEX_ENABLE_FM "Include YM3812 and OPN2 synthesis in Audio" OFF)

option(VORTEX_ENABLE_GPU "Build the SDL3 GPU backend and prototype" OFF)

if(VORTEX_ENABLE_SDL3)
    find_package(SDL3 CONFIG REQUIRED)
endif()

include(CTest)

include(cmake/VortexShaders.cmake)
include(cmake/VortexInspector.cmake)
add_subdirectory(src/vortex)

if(VORTEX_ENABLE_GPU)
    find_package(SDL3 3.2 CONFIG REQUIRED)
    add_subdirectory(src/vortex/gpu)
    option(VORTEX_BUILD_GPU_DEMO "Build the standalone textured triangle" ON)
    if(VORTEX_BUILD_GPU_DEMO)
        add_subdirectory(examples/gpu)
    endif()
endif()

if(BUILD_TESTING)
    add_subdirectory(tests/vortex)
endif()

# The source fingerprint distinguishes local builds that share a version or Git HEAD.
file(GLOB_RECURSE vortex_inputs CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
    "include/vortex/*" "src/vortex/*" "cmake/*")
list(APPEND vortex_inputs "CMakeLists.txt" "docs/architecture-contract.md")
list(SORT vortex_inputs)
set(vortex_manifest "")
foreach(input IN LISTS vortex_inputs)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/${input}")
    file(SHA256 "${CMAKE_CURRENT_SOURCE_DIR}/${input}" input_hash)
    string(APPEND vortex_manifest "${input_hash}  ${input}\n")
endforeach()
string(SHA256 VORTEX_SOURCE_FINGERPRINT "${vortex_manifest}")
set_property(TARGET vortex_cpu PROPERTY VORTEX_SOURCE_FINGERPRINT "${VORTEX_SOURCE_FINGERPRINT}")
# CONFIGURE supplies the last newline. Keep the installed bytes identical
# to the LF-delimited string hashed above, including on Windows.
string(REGEX REPLACE "\n$" "" vortex_manifest_body "${vortex_manifest}")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/VortexSourceManifest.txt"
    CONTENT "@vortex_manifest_body@" @ONLY NEWLINE_STYLE UNIX)
# Source consumers need the same identity even when installation is disabled.
vortex_toolchain_id(VORTEX_TOOLCHAIN)
set(VORTEX_VARIANT "version=${PROJECT_VERSION}|api=2|abi=5|${VORTEX_TOOLCHAIN}|cpu=1")
foreach(cap GPU FM SDL3)
    if(VORTEX_ENABLE_${cap})
        string(APPEND VORTEX_VARIANT "|${cap}=1")
    else()
        string(APPEND VORTEX_VARIANT "|${cap}=0")
    endif()
endforeach()
set_target_properties(vortex_core PROPERTIES
    VORTEX_SOURCE_FINGERPRINT "${VORTEX_SOURCE_FINGERPRINT}"
    VORTEX_VARIANT "${VORTEX_VARIANT}" VORTEX_TOOLCHAIN "${VORTEX_TOOLCHAIN}")
set(Vortex_SOURCE_FINGERPRINT "${VORTEX_SOURCE_FINGERPRINT}")
set(Vortex_VARIANT "${VORTEX_VARIANT}")

option(VORTEX_INSTALL "Install the Vortex libraries, headers and CMake package" ON)
if(NOT VORTEX_INSTALL)
    return()
endif()

# Installable Vortex Engine package.
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set_target_properties(vortex_cpu PROPERTIES EXPORT_NAME CPU)
set_target_properties(vortex_audio PROPERTIES EXPORT_NAME Audio)

set(VORTEX_HAS_AUDIO_SDL OFF)
set(VORTEX_HAS_INPUT_SDL OFF)
foreach(component Core CPU Audio GPU AudioSDL InputSDL PresentationSDL)
    if(TARGET Vortex::${component})
        get_target_property(target Vortex::${component} ALIASED_TARGET)
        set_target_properties(${target} PROPERTIES EXPORT_NAME ${component})
        install(TARGETS ${target} EXPORT Vortex${component}Targets
            ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
            LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
        if(NOT component STREQUAL "Core")
            # Hash the installed static archive, after any platform install rules.
            install(CODE "
                set(product \"\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_LIBDIR}/$<TARGET_FILE_NAME:${target}>\")
                set(identity \"${VORTEX_SOURCE_FINGERPRINT}|${VORTEX_VARIANT}|$<CONFIG>\")
                include(\"${CMAKE_CURRENT_SOURCE_DIR}/cmake/VortexProducts.cmake\")
            ")
        endif()
        install(EXPORT Vortex${component}Targets NAMESPACE Vortex::
            DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/Vortex)
    endif()
endforeach()
if(TARGET vortex_audio_sdl)
    set(VORTEX_HAS_AUDIO_SDL ON)
endif()
set(VORTEX_HAS_PRESENTATION_SDL OFF)
if(TARGET vortex_presentation_sdl)
    set(VORTEX_HAS_PRESENTATION_SDL ON)
endif()
if(TARGET vortex_input_sdl)
    set(VORTEX_HAS_INPUT_SDL ON)
endif()

if(VORTEX_ENABLE_FM)
    install(FILES licenses/ymfm.txt DESTINATION "${CMAKE_INSTALL_DATADIR}/Vortex/licenses")
endif()

install(DIRECTORY include/vortex/
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/vortex
    FILES_MATCHING
        PATTERN "*.h"
        PATTERN "*.hpp"
        PATTERN "*.tpp"
)

install(FILES docs/architecture-contract.md "${CMAKE_CURRENT_BINARY_DIR}/VortexSourceManifest.txt"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/Vortex")

configure_package_config_file(
    cmake/VortexConfig.cmake.in
    "${CMAKE_CURRENT_BINARY_DIR}/VortexConfig.cmake"
    PATH_VARS CMAKE_INSTALL_DATADIR
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/Vortex
)

write_basic_package_version_file(
    "${CMAKE_CURRENT_BINARY_DIR}/VortexConfigVersion.cmake"
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMinorVersion
)

install(FILES
    cmake/VortexShaders.cmake cmake/VortexEmbedBytes.cmake
    cmake/VortexInspector.cmake cmake/VortexProducts.cmake cmake/inspect_level.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/VortexConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/VortexConfigVersion.cmake"
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/Vortex
)

if(BUILD_TESTING AND PROJECT_IS_TOP_LEVEL)
    find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
    add_test(NAME vortex_room_isolation COMMAND "${Python3_EXECUTABLE}"
        -B "${PROJECT_SOURCE_DIR}/tools/test_check_room.py")
    set_tests_properties(vortex_room_isolation PROPERTIES LABELS portable)
    add_test(NAME vortex_installed_room COMMAND "${Python3_EXECUTABLE}"
        "${PROJECT_SOURCE_DIR}/tools/check_room.py" --engine-build "${PROJECT_BINARY_DIR}" --config "$<CONFIG>")
    set_tests_properties(vortex_installed_room PROPERTIES LABELS portable)
    if(TARGET Vortex::InputSDL)
        add_test(NAME vortex_installed_room_input COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/tools/check_room.py" --engine-build "${PROJECT_BINARY_DIR}" --config "$<CONFIG>" --sdl)
        set_tests_properties(vortex_installed_room_input PROPERTIES LABELS input)
    endif()
    if(APPLE AND VORTEX_ENABLE_GPU)
        add_test(NAME vortex_installed_room_metal COMMAND "${Python3_EXECUTABLE}"
            "${PROJECT_SOURCE_DIR}/tools/check_room.py" --engine-build "${PROJECT_BINARY_DIR}" --config "$<CONFIG>" --metal)
        set_tests_properties(vortex_installed_room_metal PROPERTIES LABELS metal)
    endif()
endif()
