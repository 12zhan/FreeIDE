add_executable(folly_status_bar_tests ../status_bar.cpp
    ../../src/status_bar.cpp
    ../../src/appearance.cpp
    ../../src/labels.cpp
    ../../src/settings.cpp
    ../../src/navigation_dialog.cpp
    ../../src/plugin_install_ui.cpp
    ../../src/shortcut_settings.cpp
    ../../src/shortcuts.cpp
    ../../src/syntax_highlight.cpp)
huxerui_enable_codegen(folly_status_bar_tests)
huxerui_add_resources(folly_status_bar_tests ROOT ../../resources NAMESPACE app)
# Menus with submenus need the framework's chevron asset as well as application assets.
_huxerui_append_resource_package_input(folly_status_bar_tests "${HUXERUI_BUILTIN_RESOURCE_PACKAGE}")
target_link_libraries(folly_status_bar_tests PRIVATE SweetLine::sweetline_static HuxerUI::testing nlohmann_json::nlohmann_json)
target_include_directories(folly_status_bar_tests PRIVATE "${folio_syntax_include}")
get_property(folio_status_resources TARGET folly_status_bar_tests PROPERTY HUXERUI_RESOURCE_PACKAGE)
add_test(NAME folio.status_bar COMMAND folly_status_bar_tests "${folio_status_resources}")
