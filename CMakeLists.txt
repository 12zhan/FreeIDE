cmake_minimum_required(VERSION 3.24)

# CMake initializes Apple deployment defaults during the first project() call.
# Explicit settings and toolchains retain ownership of their target platform.
if (CMAKE_HOST_APPLE AND (NOT CMAKE_SYSTEM_NAME OR CMAKE_SYSTEM_NAME STREQUAL "Darwin")
        AND NOT CMAKE_TOOLCHAIN_FILE AND "$ENV{CMAKE_TOOLCHAIN_FILE}" STREQUAL ""
        AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET AND "$ENV{MACOSX_DEPLOYMENT_TARGET}" STREQUAL "")
    set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS deployment target")
endif ()

project(FreeIDE VERSION 0.2.0 LANGUAGES NONE)

option(FREEIDE_BUILD_TESTS "Build FreeIDE C++ tests" OFF)
# Linux desktop hosting is opt-in until its SDK/ABI is published for plugins.
option(FREEIDE_ENABLE_DESKTOP_PLUGINS "Enable experimental Linux desktop plugin hosting" OFF)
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

freeide_resolve_editor_source(CODEEDITOR Lib-CodeEditor "third_party/Lib-CodeEditor"
        https://github.com/HuxerUI/Lib-CodeEditor.git 4e67fd0c33a927f49727f22b90b02862ddd7d3ab
        freeide_codeeditor_source_dir 3dparty/SweetEditor 3dparty/SweetLine)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/CodeEditorModalInput.cmake")
if (NOT EXISTS "${freeide_codeeditor_source_dir}/3dparty/SweetEditor/CMakeLists.txt")
    message(FATAL_ERROR "Lib-CodeEditor at '${freeide_codeeditor_source_dir}' is missing SweetEditor. "
            "Run git submodule update --init --recursive in the Lib-CodeEditor checkout.")
endif ()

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

# Resolve the same pinned source during native builds and Android graph discovery.
# The environment override also reaches the SDK CLI's separate graph configure.
set(FREEIDE_TERMINAL_SOURCE_DIR "" CACHE PATH "Source checkout of Lib-Terminal")
set(freeide_terminal_source_dir "${FREEIDE_TERMINAL_SOURCE_DIR}")
if (freeide_terminal_source_dir STREQUAL "")
    set(freeide_terminal_source_dir "$ENV{FREEIDE_TERMINAL_SOURCE_DIR}")
endif ()
if (freeide_terminal_source_dir STREQUAL "")
    FetchContent_Declare(freeide_terminal
        GIT_REPOSITORY https://github.com/HuxerUI/Lib-Terminal.git
        GIT_TAG cbf4c36288f20bdf699c7521f146c715a5f88e2b
        SOURCE_SUBDIR _freeide_source_only
    )
    FetchContent_MakeAvailable(freeide_terminal)
    FetchContent_GetProperties(freeide_terminal SOURCE_DIR freeide_terminal_source_dir)
endif ()
cmake_path(ABSOLUTE_PATH freeide_terminal_source_dir BASE_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" NORMALIZE)
if (NOT EXISTS "${freeide_terminal_source_dir}/CMakeLists.txt")
    message(FATAL_ERROR "Lib-Terminal source checkout not found at '${freeide_terminal_source_dir}'. "
        "Set FREEIDE_TERMINAL_SOURCE_DIR to a checkout of the pinned revision.")
endif ()
huxerui_use_library(${PROJECT_NAME}
    TARGET HuxerUI::Terminal
    PATH "${freeide_terminal_source_dir}"
)

if (NOT HUXERUI_LIBRARY_GRAPH_ONLY)
    # Use the SweetLine source pinned by Lib-CodeEditor.
    set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
    set(SWEETLINE_BUILD_STATIC ON)
    set(SWEETLINE_BUILD_SHARED OFF)
    set(SWEETLINE_BUILD_TESTS OFF)
    set(SWEETLINE_BUILD_ANDROID_JNI OFF)
    set(SWEETLINE_BUILD_APPLE_FRAMEWORK OFF)
    set(SWEETLINE_BUILD_WASM_EMBIND OFF)
    if (IOS AND NOT TARGET SweetLine3p::Oniguruma)
        # Xcode SDK paths use iPhoneSimulator; upstream tests for lowercase simulator.
        set(freeide_onig_arch "${CMAKE_OSX_ARCHITECTURES}")
        if (folio_ios_sdk MATCHES "iphonesimulator")
            set(freeide_onig_arch "simulator-${freeide_onig_arch}")
        endif ()
        set(freeide_onig_dir "${freeide_codeeditor_source_dir}/3dparty/SweetLine/3dparty/oniguruma")
        set(freeide_onig_archive "${freeide_onig_dir}/lib/ios/${freeide_onig_arch}/release/libonig.a")
        if (NOT EXISTS "${freeide_onig_archive}")
            message(FATAL_ERROR "Missing Oniguruma archive for ${CMAKE_OSX_SYSROOT}: ${freeide_onig_archive}")
        endif ()
        add_library(freeide_ios_oniguruma STATIC IMPORTED GLOBAL)
        set_target_properties(freeide_ios_oniguruma PROPERTIES
            IMPORTED_LOCATION "${freeide_onig_archive}"
            INTERFACE_INCLUDE_DIRECTORIES "${freeide_onig_dir}/include"
            INTERFACE_COMPILE_DEFINITIONS "ONIG_STATIC=ON")
        add_library(SweetLine3p::Oniguruma ALIAS freeide_ios_oniguruma)
    endif ()
    include("${freeide_codeeditor_source_dir}/cmake/CodeEditorVendor.cmake")
    codeeditor_add_vendor("${freeide_codeeditor_source_dir}/3dparty/SweetLine" "${CMAKE_BINARY_DIR}/sweetline")

    FetchContent_Declare(nlohmann_json
        URL https://codeload.github.com/nlohmann/json/tar.gz/refs/tags/v3.12.0
        URL_HASH SHA256=4b92eb0c06d10683f7447ce9406cb97cd4b453be18d7279320f7b2f025c10187
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(nlohmann_json)
endif ()

# Embed the bundled SweetLine profiles so syntax highlighting works without
# filesystem access at runtime. Byte arrays avoid compiler string-literal length
# limits (MSVC C2026) and preserve the profile bytes independently of source encoding.
set(folio_syntax_include "${CMAKE_CURRENT_BINARY_DIR}/freeide-syntax-include")
set(profile_data "")
set(profiles "")
string(REPEAT "[0-9a-f][0-9a-f]" 16 byte_row)
foreach (language IN ITEMS "c|C" "cpp|C++" "csharp|C#" "css|CSS" "go|Go" "html|HTML" "java|Java"
        "javascript|JavaScript" "json|JSON" "kotlin|Kotlin" "python|Python" "rust|Rust" "shell|Shell"
        "sql|SQL" "swift|Swift" "typescript|TypeScript" "yaml|YAML")
    string(REPLACE "|" ";" language "${language}")
    list(GET language 0 id)
    list(GET language 1 label)
    set(profile "${id}")
    if (id STREQUAL "json")
        set(profile json-sweetline)
    endif ()
    set(path "${freeide_codeeditor_source_dir}/3dparty/SweetLine/syntaxes/${profile}.json")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(READ "${path}" syntax HEX)
    string(REGEX REPLACE "(${byte_row})" "\\1\n    " syntax "${syntax}")
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "'\\\\x\\1', " syntax "${syntax}")
    string(APPEND profile_data "constexpr char syntax_${id}[]{\n    ${syntax}'\\0'\n};\n")
    string(APPEND profiles
            "    {{\"${id}\", \"${label}\"}, {syntax_${id}, sizeof(syntax_${id}) - 1}},\n")
endforeach ()
file(CONFIGURE OUTPUT "${folio_syntax_include}/freeide_syntax_profiles.inc"
        CONTENT "@profile_data@\nconstexpr SyntaxProfile profiles[]{\n@profiles@};\n" @ONLY)

# The Android shell's library graph is configured without the Android toolchain.
if (WIN32 OR ANDROID OR HUXERUI_LIBRARY_GRAPH_ONLY OR
        (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND FREEIDE_ENABLE_DESKTOP_PLUGINS))
    include(plugin-sdk/PluginKitHost.cmake)
endif ()

if(NOT HUXERUI_LIBRARY_GRAPH_ONLY)
    # Built-in plugins consume the public interfaces directly, independent of
    # optional dynamic PluginKit hosting and its SDK export target.
    add_subdirectory(plugins/terminal)
    target_link_libraries(${PROJECT_NAME} PRIVATE freeide_builtin_terminal)
    target_compile_definitions(${PROJECT_NAME} PRIVATE FREEIDE_HAS_BUILTIN_TERMINAL=1)
    target_compile_definitions(${PROJECT_NAME} PRIVATE FREEIDE_APP_VERSION="${PROJECT_VERSION}")
    target_compile_options(${PROJECT_NAME} PRIVATE $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/bigobj>)
    target_link_libraries(${PROJECT_NAME} PRIVATE nlohmann_json::nlohmann_json SweetLine::sweetline_static)
    target_include_directories(${PROJECT_NAME} PRIVATE "${folio_syntax_include}")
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
                "\"$<TARGET_FILE:SweetEditor::sweeteditor_static>\"\n\"$<TARGET_FILE:SweetLine::sweetline_static>\"\n-liconv\n")
    endif ()
endif()

if (FREEIDE_BUILD_TESTS AND NOT HUXERUI_LIBRARY_GRAPH_ONLY)
    enable_testing()
    add_subdirectory(tests)
endif ()
