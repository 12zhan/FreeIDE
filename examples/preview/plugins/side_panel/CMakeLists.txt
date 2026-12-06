cmake_minimum_required(VERSION 3.24)
project(FreeIDESidePanelPlugin VERSION 0.1.0 LANGUAGES CXX)

set(HUXERUI_HOME "$ENV{HUXERUI_HOME}" CACHE PATH "HuxerUI SDK directory")
if (ANDROID)
    find_package(HuxerUI CONFIG REQUIRED PATHS "${HUXERUI_HOME}" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
elseif (WIN32 AND MSVC AND CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
    find_package(HuxerUI CONFIG REQUIRED COMPONENTS shared HINTS "${HUXERUI_HOME}")
else ()
    message(FATAL_ERROR "This FreeIDE plugin package requires Android or Windows x64 with the MSVC ABI")
endif ()

set(FREEIDE_PLUGIN_SDK "" CACHE PATH "FreeIDE plugin SDK directory for the selected build configuration")
foreach (sdk_file IN ITEMS PluginKit.cmake freeide_side_panel.h cpp-abi.txt LICENSE-Lib-PluginKit.txt)
    if (NOT EXISTS "${FREEIDE_PLUGIN_SDK}/${sdk_file}")
        message(FATAL_ERROR "Set FREEIDE_PLUGIN_SDK to the output of FreeIDE-plugin-sdk with ${sdk_file}")
    endif ()
endforeach ()
include("${FREEIDE_PLUGIN_SDK}/PluginKit.cmake")

add_library(freeide-side-panel MODULE side_panel.cpp)
hpk_add_plugin(freeide-side-panel MANIFEST plugin.json.in)
file(READ "${FREEIDE_PLUGIN_SDK}/cpp-abi.txt" freeide_plugin_abi)
target_compile_definitions(freeide-side-panel PRIVATE "FREEIDE_EXPECTED_PLUGIN_ABI=\"${freeide_plugin_abi}\"")

get_target_property(package_directory freeide-side-panel HPK_PACKAGE_DIRECTORY)
add_custom_command(OUTPUT "${package_directory}/LICENSE-Lib-PluginKit.txt"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${package_directory}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${FREEIDE_PLUGIN_SDK}/LICENSE-Lib-PluginKit.txt"
        "${package_directory}/LICENSE-Lib-PluginKit.txt"
    DEPENDS "${FREEIDE_PLUGIN_SDK}/LICENSE-Lib-PluginKit.txt"
    VERBATIM)
add_custom_target(freeide-side-panel-license DEPENDS "${package_directory}/LICENSE-Lib-PluginKit.txt")
add_dependencies(freeide-side-panel-package freeide-side-panel-license)
