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

include(FetchContent)

function(freeide_resolve_editor_source editor name default_path repository commit output_variable)
    set(source_option "FOLIO_${editor}_SOURCE_DIR")
    set(fetch_option "FOLIO_FETCH_${editor}")
    set(${source_option} "" CACHE PATH "Source checkout of ${name}")
    set(${fetch_option} "" CACHE BOOL "Fetch FreeIDE's pinned ${name} source")

    # The HuxerUI CLI discovers the mobile library graph in a separate CMake
    # configure. Environment variables can supply the same choices to both.
    set(source_dir "${${source_option}}")
    if (source_dir STREQUAL "")
        set(source_dir "$ENV{${source_option}}")
    endif ()
    set(fetch_source "${${fetch_option}}")
    if (fetch_source STREQUAL "")
        set(fetch_source "$ENV{${fetch_option}}")
    endif ()

    if (source_dir STREQUAL "")
        if (fetch_source)
            string(TOLOWER "freeide_${editor}" content_name)
            # Populate first so the iOS simdutf override can run before
            # HuxerUI adds the source directory and registers it in the graph.
            FetchContent_Declare(${content_name}
                    GIT_REPOSITORY "${repository}"
                    GIT_TAG "${commit}"
                    GIT_SUBMODULES "${ARGN}"
                    GIT_SUBMODULES_RECURSE TRUE
                    SOURCE_SUBDIR _freeide_source_only
            )
            FetchContent_MakeAvailable(${content_name})
            FetchContent_GetProperties(${content_name} SOURCE_DIR source_dir)
        else ()
            set(source_dir "${default_path}")
        endif ()
    endif ()

    cmake_path(ABSOLUTE_PATH source_dir BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE)
    file(REAL_PATH "${source_dir}" source_dir)
    if (NOT EXISTS "${source_dir}/CMakeLists.txt")
        set(source_hint "Set ${source_option} to a checkout or enable ${fetch_option}.")
        if (editor STREQUAL "CODEEDITOR")
            string(APPEND source_hint " For the in-repository default, initialize submodules recursively.")
        endif ()
        message(FATAL_ERROR "${name} source checkout not found at '${source_dir}'. ${source_hint}")
    endif ()
    set(${output_variable} "${source_dir}" PARENT_SCOPE)
endfunction()

# Switch this pin to upstream Lib-RichEditor once it includes the custom syntax
# API and the Windows SweetLine profile fix used by FreeIDE.
freeide_resolve_editor_source(RICHEDITOR Lib-RichEditor "../.."
        https://github.com/Free-IDE/FreeIDE.git 0da85d53117bca2f12f43399e41225c0706a21af
        freeide_richeditor_source_dir)
freeide_resolve_editor_source(CODEEDITOR Lib-CodeEditor "../../third_party/Lib-CodeEditor"
        https://github.com/HuxerUI/Lib-CodeEditor.git 4e67fd0c33a927f49727f22b90b02862ddd7d3ab
        freeide_codeeditor_source_dir 3dparty/SweetEditor 3dparty/SweetLine)
if (NOT EXISTS "${freeide_codeeditor_source_dir}/3dparty/SweetEditor/CMakeLists.txt")
    message(FATAL_ERROR "Lib-CodeEditor at '${freeide_codeeditor_source_dir}' is missing SweetEditor. "
            "Run git submodule update --init --recursive in the Lib-CodeEditor checkout.")
endif ()

huxerui_use_library(${PROJECT_NAME}
        TARGET HuxerUI::RichEditor
        PATH "${freeide_richeditor_source_dir}"
)

if (IOS AND NOT HUXERUI_LIBRARY_GRAPH_ONLY AND NOT TARGET SweetEditor3p::Simdutf)
    # Xcode passes an SDK path such as iPhoneSimulator26.2.sdk. The pinned
    # SweetEditor compares that path case-sensitively and would pick the device archive.
    string(TOLOWER "${CMAKE_OSX_SYSROOT}" folio_ios_sdk)
    set(folio_simdutf_arch "${CMAKE_OSX_ARCHITECTURES}")
    if (folio_ios_sdk MATCHES "iphonesimulator")
        set(folio_simdutf_arch "simulator-${folio_simdutf_arch}")
    endif ()
    set(folio_simdutf_dir "${freeide_codeeditor_source_dir}/3dparty/SweetEditor/3dparty/simdutf")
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
        PATH "${freeide_codeeditor_source_dir}"
)

# The Android shell's library graph is configured without the Android toolchain.
if (WIN32 OR ANDROID OR HUXERUI_LIBRARY_GRAPH_ONLY)
    include(plugin-sdk/PluginKitHost.cmake)
endif ()

if(NOT HUXERUI_LIBRARY_GRAPH_ONLY)
    target_compile_definitions(${PROJECT_NAME} PRIVATE FREEIDE_APP_VERSION="${PROJECT_VERSION}")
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
