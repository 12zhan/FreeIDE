add_executable(folio_cli_tests folio_cli.cpp ../src/cli.cpp)
target_compile_definitions(folio_cli_tests PRIVATE FREEIDE_APP_VERSION="${PROJECT_VERSION}")
target_compile_options(folio_cli_tests PRIVATE $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/utf-8>)
target_compile_features(folio_cli_tests PRIVATE cxx_std_20)
add_test(NAME folio.cli COMMAND folio_cli_tests)

if (TARGET HuxerUI::testing)
    add_executable(folio_appearance_tests folio_appearance.cpp
        ../src/appearance.cpp
        ../src/labels.cpp
        ../src/settings.cpp
        ../src/navigation_dialog.cpp
        ../src/plugin_install_ui.cpp
        ../src/shortcut_settings.cpp
        ../src/shortcuts.cpp
        ../src/syntax_highlight.cpp)
    huxerui_enable_codegen(folio_appearance_tests)
    huxerui_add_resources(folio_appearance_tests ROOT ../resources NAMESPACE app)
    _huxerui_append_resource_package_input(folio_appearance_tests "${HUXERUI_BUILTIN_RESOURCE_PACKAGE}")
    target_link_libraries(folio_appearance_tests PRIVATE SweetLine::sweetline_static HuxerUI::testing nlohmann_json::nlohmann_json)
    target_include_directories(folio_appearance_tests PRIVATE "${folio_syntax_include}")
    get_property(folio_appearance_resources TARGET folio_appearance_tests PROPERTY HUXERUI_RESOURCE_PACKAGE)
    add_test(NAME folio.appearance COMMAND folio_appearance_tests "${folio_appearance_resources}")

    include("${CMAKE_CURRENT_SOURCE_DIR}/../AppName.cmake")
    file(GLOB folio_preview_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../src/*.cpp")
    if (APPLE)
        enable_language(OBJCXX)
        list(APPEND folio_preview_sources ../src/browser_apple.mm)
    endif ()
    add_executable(folio_command_palette_tests folio_command_palette.cpp ${folio_preview_sources})
    target_compile_definitions(folio_command_palette_tests PRIVATE
        FREEIDE_APP_NAME="${FREEIDE_APP_NAME}" FREEIDE_APP_VERSION="${PROJECT_VERSION}")
    target_compile_options(folio_command_palette_tests PRIVATE $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/utf-8>)
    huxerui_enable_codegen(folio_command_palette_tests)
    huxerui_add_resources(folio_command_palette_tests ROOT ../resources NAMESPACE app)
    huxerui_use_library(folio_command_palette_tests TARGET HuxerUI::CodeEditor PATH "${freeide_codeeditor_source_dir}")
    target_link_libraries(folio_command_palette_tests PRIVATE SweetLine::sweetline_static HuxerUI::testing nlohmann_json::nlohmann_json)
    target_include_directories(folio_command_palette_tests PRIVATE "${folio_syntax_include}")
    if (APPLE)
        set_property(TARGET folio_command_palette_tests PROPERTY OBJCXX_STANDARD 20)
    elseif (WIN32)
        target_link_libraries(folio_command_palette_tests PRIVATE shell32)
    elseif (CMAKE_SYSTEM_NAME STREQUAL "Linux")
        find_package(PkgConfig REQUIRED)
        pkg_check_modules(FOLIO_GIO REQUIRED IMPORTED_TARGET gio-2.0)
        pkg_check_modules(FOLIO_GTK4 REQUIRED IMPORTED_TARGET gtk4>=4.14)
        target_link_libraries(folio_command_palette_tests PRIVATE PkgConfig::FOLIO_GIO PkgConfig::FOLIO_GTK4)
    endif ()
    get_property(folio_resources TARGET folio_command_palette_tests PROPERTY HUXERUI_RESOURCE_PACKAGE)
    add_test(NAME folio.command_palette COMMAND folio_command_palette_tests "${folio_resources}")
    if (FREEIDE_ENABLE_DESKTOP_PLUGINS)
        add_subdirectory(desktop)
    endif ()
    add_subdirectory(status)
    add_subdirectory(notifications)
else ()
    message(STATUS "FreeIDE UI tests require HuxerUI::testing")
endif ()
