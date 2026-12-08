set(folio_formula_source ../examples/preview/src/formula.cpp)
add_executable(richeditor_core_tests core.cpp ${folio_formula_source})
target_link_libraries(richeditor_core_tests PRIVATE HuxerUI::RichEditor)
add_test(NAME richeditor.core COMMAND richeditor_core_tests)

add_executable(folio_cli_tests folio_cli.cpp ../examples/preview/src/cli.cpp ${folio_formula_source})
target_compile_definitions(folio_cli_tests PRIVATE FREEIDE_APP_VERSION="${PROJECT_VERSION}")
target_compile_options(folio_cli_tests PRIVATE $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/utf-8>)
target_link_libraries(folio_cli_tests PRIVATE HuxerUI::RichEditor)
add_test(NAME folio.cli COMMAND folio_cli_tests)

add_subdirectory(fpk)

if (TARGET HuxerUI::testing)
    add_executable(richeditor_ui_tests ui.cpp ${folio_formula_source})
    target_link_libraries(richeditor_ui_tests PRIVATE HuxerUI::RichEditor HuxerUI::testing)
    add_test(NAME richeditor.ui COMMAND richeditor_ui_tests)

    add_executable(folio_appearance_tests folio_appearance.cpp
        ../examples/preview/src/appearance.cpp
        ../examples/preview/src/labels.cpp
        ../examples/preview/src/settings.cpp
        ../examples/preview/src/navigation_dialog.cpp
        ../examples/preview/src/plugin_install_ui.cpp
        ../examples/preview/src/shortcut_settings.cpp
        ../examples/preview/src/shortcuts.cpp)
    huxerui_enable_codegen(folio_appearance_tests)
    huxerui_add_resources(folio_appearance_tests ROOT ../examples/preview/resources NAMESPACE app)
    target_link_libraries(folio_appearance_tests PRIVATE HuxerUI::RichEditor HuxerUI::testing nlohmann_json::nlohmann_json)
    get_property(folio_appearance_resources TARGET folio_appearance_tests PROPERTY HUXERUI_RESOURCE_PACKAGE)
    add_test(NAME folio.appearance COMMAND folio_appearance_tests "${folio_appearance_resources}")

    include("${CMAKE_CURRENT_SOURCE_DIR}/../examples/preview/AppName.cmake")
    file(GLOB folio_preview_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../examples/preview/src/*.cpp")
    if (APPLE)
        enable_language(OBJCXX)
        list(APPEND folio_preview_sources ../examples/preview/src/browser_apple.mm)
    endif ()
    add_executable(folio_command_palette_tests folio_command_palette.cpp ${folio_preview_sources})
    target_compile_definitions(folio_command_palette_tests PRIVATE
        FREEIDE_APP_NAME="${FREEIDE_APP_NAME}" FREEIDE_APP_VERSION="${PROJECT_VERSION}")
    target_compile_options(folio_command_palette_tests PRIVATE $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/utf-8>)
    huxerui_enable_codegen(folio_command_palette_tests)
    huxerui_add_resources(folio_command_palette_tests ROOT ../examples/preview/resources NAMESPACE app)
    set(FOLIO_CODEEDITOR_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/Lib-CodeEditor"
        CACHE PATH "Source checkout of Lib-CodeEditor")
    huxerui_use_library(folio_command_palette_tests TARGET HuxerUI::CodeEditor PATH "${FOLIO_CODEEDITOR_SOURCE_DIR}")
    target_link_libraries(folio_command_palette_tests PRIVATE HuxerUI::RichEditor HuxerUI::testing nlohmann_json::nlohmann_json)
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
else ()
    message(STATUS "Lib-RichEditor mounted tests require HuxerUI::testing")
endif ()
