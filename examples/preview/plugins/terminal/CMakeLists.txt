cmake_minimum_required(VERSION 3.24)
project(FreeIDETerminal VERSION 0.1.0 LANGUAGES C CXX)

set(HUXERUI_HOME "$ENV{HUXERUI_HOME}" CACHE PATH "HuxerUI SDK directory")
if (ANDROID)
    find_package(HuxerUI CONFIG REQUIRED PATHS "${HUXERUI_HOME}" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
elseif (WIN32 AND MSVC AND CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "x64")
    find_package(HuxerUI CONFIG REQUIRED COMPONENTS shared HINTS "${HUXERUI_HOME}")
else ()
    find_package(HuxerUI CONFIG REQUIRED HINTS "${HUXERUI_HOME}")
endif ()

set(FREEIDE_PLUGIN_SDK "" CACHE PATH "FreeIDE plugin SDK directory for the selected build configuration")
foreach (sdk_file IN ITEMS PluginKit.cmake freeide_side_panel.h freeide_project.h cpp-abi.txt LICENSE-Lib-PluginKit.txt pack_fpk.py)
    if (NOT EXISTS "${FREEIDE_PLUGIN_SDK}/${sdk_file}")
        message(FATAL_ERROR "Set FREEIDE_PLUGIN_SDK to the output of FreeIDE-plugin-sdk with ${sdk_file}")
    endif ()
endforeach ()
include("${FREEIDE_PLUGIN_SDK}/PluginKit.cmake")

include(FetchContent)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(FETCHCONTENT_SOURCE_DIR_HUXERUI_TERMINAL "$ENV{FETCHCONTENT_SOURCE_DIR_HUXERUI_TERMINAL}"
    CACHE PATH "Local checkout of the pinned Lib-Terminal revision")
FetchContent_Declare(huxerui_terminal
    GIT_REPOSITORY https://github.com/HuxerUI/Lib-Terminal.git
    GIT_TAG 2ec7d8e04df3abfd6549603da0dd2c8cdc3d9843
)
FetchContent_MakeAvailable(huxerui_terminal)

add_library(freeide-terminal MODULE panel.cpp)
target_compile_features(freeide-terminal PRIVATE cxx_std_20)
if (MSVC)
    target_compile_options(freeide-terminal PRIVATE /utf-8)
endif ()
target_link_libraries(freeide-terminal PRIVATE HuxerUI::Terminal)
if (ANDROID)
    target_link_options(freeide-terminal PRIVATE "LINKER:--exclude-libs,ALL")
endif ()
hpk_add_plugin(freeide-terminal MANIFEST plugin.json.in)
file(READ "${FREEIDE_PLUGIN_SDK}/cpp-abi.txt" freeide_plugin_abi)
string(STRIP "${freeide_plugin_abi}" freeide_plugin_abi)
target_compile_definitions(freeide-terminal PRIVATE "FREEIDE_EXPECTED_PLUGIN_ABI=\"${freeide_plugin_abi}\"")

get_target_property(package_directory freeide-terminal HPK_PACKAGE_DIRECTORY)
add_custom_target(freeide-terminal-notices
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${package_directory}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${FREEIDE_PLUGIN_SDK}/LICENSE-Lib-PluginKit.txt"
        "${package_directory}/LICENSE-Lib-PluginKit.txt"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${huxerui_terminal_SOURCE_DIR}/LICENSE"
        "${package_directory}/LICENSE.txt"
    VERBATIM)
add_dependencies(freeide-terminal-package freeide-terminal-notices)
