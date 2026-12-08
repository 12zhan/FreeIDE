cmake_minimum_required(VERSION 3.20)

# CMake initializes Apple deployment defaults during the first project() call.
# Explicit settings and toolchains retain ownership of their target platform.
if (CMAKE_HOST_APPLE AND (NOT CMAKE_SYSTEM_NAME OR CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        AND NOT CMAKE_TOOLCHAIN_FILE AND "$ENV{CMAKE_TOOLCHAIN_FILE}" STREQUAL ""
        AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET AND "$ENV{MACOSX_DEPLOYMENT_TARGET}" STREQUAL "")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS deployment target")
endif ()

project(FreeIDE VERSION 0.1.0 LANGUAGES NONE)

include("${CMAKE_CURRENT_SOURCE_DIR}/HuxerUIProject.cmake")
if (HUXERUI_PROJECT_PLAN_ONLY)
    return()
endif ()

if (MSVC)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/utf-8>)
endif ()

file(GLOB_RECURSE APP_SOURCE_FILES CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cc"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cxx"
)
if (NOT HUXERUI_LIBRARY_GRAPH_ONLY)
    if (APPLE)
        enable_language(OBJCXX)
        list(APPEND APP_SOURCE_FILES "${CMAKE_CURRENT_SOURCE_DIR}/src/browser_apple.mm")
    endif ()
    if (WIN32)
        list(APPEND APP_SOURCE_FILES "${CMAKE_CURRENT_SOURCE_DIR}/platform/windows/main.cpp")
    elseif (APPLE AND NOT IOS)
        list(APPEND APP_SOURCE_FILES "${CMAKE_CURRENT_SOURCE_DIR}/platform/macos/main.cpp")
    elseif (CMAKE_SYSTEM_NAME STREQUAL "Linux")
        list(APPEND APP_SOURCE_FILES "${CMAKE_CURRENT_SOURCE_DIR}/platform/linux/main.cpp")
    endif ()
endif ()

huxerui_add_app(${PROJECT_NAME}
        SOURCES
            ${APP_SOURCE_FILES}
        RESOURCES
            resources
        RESOURCE_NAMESPACE
            app
        ${HUXERUI_APP_RESOURCE_OUTPUT_ARGUMENTS}
        BUNDLE_NAME
            "${FREEIDE_APP_NAME}"
        BUNDLE_IDENTIFIER
            "com.xiaoa.freeide"
)

huxerui_configure_project_app(${PROJECT_NAME})

huxerui_use_library(${PROJECT_NAME}
        TARGET HuxerUI::RichEditor
        PATH "${CMAKE_CURRENT_SOURCE_DIR}/../.."
)

set(FOLIO_CODEEDITOR_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/Lib-CodeEditor"
        CACHE PATH "Source checkout of Lib-CodeEditor")
if (IOS AND NOT HUXERUI_LIBRARY_GRAPH_ONLY AND NOT TARGET SweetEditor3p::Simdutf)
    # Xcode passes an SDK path such as iPhoneSimulator26.2.sdk. The pinned
    # SweetEditor compares that path case-sensitively and would pick the device archive.
    string(TOLOWER "${CMAKE_OSX_SYSROOT}" folio_ios_sdk)
    set(folio_simdutf_arch "${CMAKE_OSX_ARCHITECTURES}")
    if (folio_ios_sdk MATCHES "iphonesimulator")
        set(folio_simdutf_arch "simulator-${folio_simdutf_arch}")
    endif ()
    set(folio_simdutf_dir "${FOLIO_CODEEDITOR_SOURCE_DIR}/3dparty/SweetEditor/3dparty/simdutf")
    set(folio_simdutf_archive "${folio_simdutf_dir}/lib/ios/${folio_simdutf_arch}/release/libsimdutf.a")
    if (NOT EXISTS "${folio_simdutf_archive}")
        message(FATAL_ERROR "Missing simdutf archive for ${CMAKE_OSX_SYSROOT}: ${folio_simdutf_archive}")
    endif ()
    add_library(freeide_ios_simdutf STATIC IMPORTED GLOBAL)
    set_target_properties(freeide_ios_simdutf PROPERTIES
            IMPORTED_LOCATION "${folio_simdutf_archive}"
            INTERFACE_INCLUDE_DIRECTORIES "${folio_simdutf_dir}/include;${folio_simdutf_dir}/include/simdutf")
    add_library(SweetEditor3p::Simdutf ALIAS freeide_ios_simdutf)
endif ()
huxerui_use_library(${PROJECT_NAME}
        TARGET HuxerUI::CodeEditor
        PATH "${FOLIO_CODEEDITOR_SOURCE_DIR}"
)

# The Android shell's library graph is configured without the Android toolchain.
if (WIN32 OR ANDROID OR CMAKE_SYSTEM_NAME STREQUAL "Linux" OR HUXERUI_LIBRARY_GRAPH_ONLY)
    include(plugin-sdk/PluginKitHost.cmake)
endif ()

if(NOT HUXERUI_LIBRARY_GRAPH_ONLY)
    target_compile_options(${PROJECT_NAME} PRIVATE $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/bigobj>)
    target_link_libraries(${PROJECT_NAME} PRIVATE nlohmann_json::nlohmann_json)
    if (APPLE)
        set_property(TARGET ${PROJECT_NAME} PROPERTY OBJCXX_STANDARD 20)
    elseif (WIN32)
        target_compile_definitions(${PROJECT_NAME} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
        target_link_libraries(${PROJECT_NAME} PRIVATE shell32)
    elseif (CMAKE_SYSTEM_NAME STREQUAL "Linux")
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(FOLIO_GIO REQUIRED IMPORTED_TARGET gio-2.0)
        pkg_check_modules(FOLIO_GTK4 REQUIRED IMPORTED_TARGET gtk4>=4.14)
        target_link_libraries(${PROJECT_NAME} PRIVATE PkgConfig::FOLIO_GIO PkgConfig::FOLIO_GTK4)
    endif ()
    if (IOS)
        # HuxerUI's iOS core collects registered HuxerUI libraries. Xcode also
        # needs the ordinary CMake archives used by those libraries.
        file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/huxerui-ios/${PROJECT_NAME}/dependencies.rsp" CONTENT
                "\"$<TARGET_FILE:SweetEditor::sweeteditor_static>\"\n\"$<TARGET_FILE:HuxerUI::Markdown>\"\n\"$<TARGET_FILE:SweetLine::sweetline_static>\"\n\"$<TARGET_FILE:onig>\"\n-liconv\n")
    endif ()
    include(math/renderer.cmake)
endif()
