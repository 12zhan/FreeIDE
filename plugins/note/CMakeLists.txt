cmake_minimum_required(VERSION 3.24)
project(FreeIDENotePlugin VERSION 0.1.0 LANGUAGES CXX)

if (NOT WIN32 OR NOT MSVC OR NOT CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
    message(FATAL_ERROR "The FreeIDE native plugin example requires Windows x64 with the MSVC ABI")
endif ()

set(HUXERUI_HOME "$ENV{HUXERUI_HOME}" CACHE PATH "HuxerUI SDK directory")
find_package(HuxerUI CONFIG REQUIRED COMPONENTS shared HINTS "${HUXERUI_HOME}")

set(FREEIDE_PLUGIN_SDK "" CACHE PATH "FreeIDE plugin SDK directory for the selected build configuration")
if (NOT EXISTS "${FREEIDE_PLUGIN_SDK}/PluginKit.cmake"
        OR NOT EXISTS "${FREEIDE_PLUGIN_SDK}/freeide_file_handler.h"
        OR NOT EXISTS "${FREEIDE_PLUGIN_SDK}/cpp-abi.txt"
        OR NOT EXISTS "${FREEIDE_PLUGIN_SDK}/LICENSE-Lib-PluginKit.txt")
    message(FATAL_ERROR "Set FREEIDE_PLUGIN_SDK to the output of the FreeIDE-plugin-sdk target")
endif ()
include("${FREEIDE_PLUGIN_SDK}/PluginKit.cmake")

add_library(freeide-note MODULE note.cpp)
hpk_add_plugin(freeide-note MANIFEST plugin.json.in)
file(READ "${FREEIDE_PLUGIN_SDK}/cpp-abi.txt" freeide_plugin_abi)
target_compile_definitions(freeide-note PRIVATE "FREEIDE_EXPECTED_PLUGIN_ABI=\"${freeide_plugin_abi}\"")

get_target_property(package_directory freeide-note HPK_PACKAGE_DIRECTORY)
add_custom_command(OUTPUT "${package_directory}/LICENSE-Lib-PluginKit.txt"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${package_directory}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${FREEIDE_PLUGIN_SDK}/LICENSE-Lib-PluginKit.txt"
        "${package_directory}/LICENSE-Lib-PluginKit.txt"
    DEPENDS "${FREEIDE_PLUGIN_SDK}/LICENSE-Lib-PluginKit.txt"
    VERBATIM)
add_custom_target(freeide-note-license DEPENDS "${package_directory}/LICENSE-Lib-PluginKit.txt")
add_dependencies(freeide-note-package freeide-note-license)
