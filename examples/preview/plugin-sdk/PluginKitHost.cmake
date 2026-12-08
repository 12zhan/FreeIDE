if (CMAKE_VERSION VERSION_LESS 3.24)
    message(FATAL_ERROR "FreeIDE's plugin integration requires CMake 3.24 or later")
endif ()

include(FetchContent)
FetchContent_Declare(freeide_pluginkit
    GIT_REPOSITORY https://github.com/HuxerUI/Lib-PluginKit.git
    GIT_TAG e33d3c2605a36565aea6474e2133b129ef48c77b
)
# The SDK CLI configures the Android library graph and Gradle configures the NDK
# build separately. Allow both to use the same offline checkout.
set(FETCHCONTENT_SOURCE_DIR_FREEIDE_PLUGINKIT "$ENV{FETCHCONTENT_SOURCE_DIR_FREEIDE_PLUGINKIT}"
    CACHE PATH "Local checkout of the pinned Lib-PluginKit revision")
set(HPK_BUILD_GENERATOR OFF CACHE BOOL "Build the PluginKit contract generator" FORCE)
FetchContent_MakeAvailable(freeide_pluginkit)
# Register the Android Java module in HuxerUI's library graph. The Gradle shell
# includes that module along with the Java halves of the other HuxerUI libraries.
if (ANDROID OR HUXERUI_LIBRARY_GRAPH_ONLY)
    huxerui_use_library(FreeIDE TARGET HuxerUI::PluginKit)
endif ()
if (HUXERUI_LIBRARY_GRAPH_ONLY)
    return()
endif ()

if (ANDROID)
    hpk_use_runtime(FreeIDE)
    # FreeIDE publishes only handwritten contracts. Compile upstream's ABI probe
    # with the NDK and extract its stamp without building or running native hpk.
    add_executable(hpk-abi-stamp EXCLUDE_FROM_ALL "${freeide_pluginkit_SOURCE_DIR}/src/abi_stamp.cpp")
    target_link_libraries(hpk-abi-stamp PRIVATE HuxerUI::PluginKit)
    _hpk_set_abi(hpk-abi-stamp)
else ()
    # The desktop project also defines a worker and developer tools.
    set_property(DIRECTORY "${freeide_pluginkit_SOURCE_DIR}" PROPERTY EXCLUDE_FROM_ALL TRUE)
    target_link_libraries(FreeIDE PRIVATE HuxerUI::PluginKit)
    if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
        set_target_properties(FreeIDE PROPERTIES ENABLE_EXPORTS ON)
    endif ()
endif ()
if (CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND MSVC
        AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 19
        AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 20)
    # clang-cl 19 crashes during optimization of PluginKit's upgrade coroutine.
    set_property(SOURCE "${freeide_pluginkit_SOURCE_DIR}/src/manager.cpp"
        TARGET_DIRECTORY huxerui_pluginkit APPEND PROPERTY COMPILE_OPTIONS /Od)
endif ()

_hpk_package_target(pluginkit_package_target)
target_compile_definitions(FreeIDE PRIVATE
    FREEIDE_HAS_PLUGINKIT=1
    FREEIDE_PLUGINKIT_PACKAGE_TARGET="${pluginkit_package_target}")
target_include_directories(FreeIDE PRIVATE "${CMAKE_CURRENT_LIST_DIR}")

include("${CMAKE_CURRENT_LIST_DIR}/FpkMiniz.cmake")
target_link_libraries(FreeIDE PRIVATE freeide_fpk_miniz)
get_target_property(fpk_miniz_license freeide_fpk_miniz FREEIDE_MINIZ_LICENSE)

set(pluginkit_license "${freeide_pluginkit_SOURCE_DIR}/LICENSE")
if (WIN32)
    add_custom_command(TARGET FreeIDE POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:HuxerUI::huxerui>" "$<TARGET_FILE_DIR:FreeIDE>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${pluginkit_license}"
            "$<TARGET_FILE_DIR:FreeIDE>/LICENSE-Lib-PluginKit.txt"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${fpk_miniz_license}"
            "$<TARGET_FILE_DIR:FreeIDE>/LICENSE-miniz.txt"
        VERBATIM)
endif ()
if (HUXERUI_PACKAGE AND (WIN32 OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    set(plugin_notice_directory .)
    if (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND HUXERUI_LINUX_SYSTEM_PACKAGE)
        set(plugin_notice_directory usr/share/doc/freeide)
    endif ()
    get_target_property(app_install_component FreeIDE HUXERUI_APPLICATION_INSTALL_COMPONENT)
    install(FILES "${pluginkit_license}" DESTINATION "${plugin_notice_directory}"
        RENAME LICENSE-Lib-PluginKit.txt COMPONENT "${app_install_component}")
    install(FILES "${fpk_miniz_license}" DESTINATION "${plugin_notice_directory}"
        RENAME LICENSE-miniz.txt COMPONENT "${app_install_component}")
    if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
        install(FILES "${CMAKE_CURRENT_LIST_DIR}/../platform/linux/package/LICENSE-OpenSSL.txt"
            DESTINATION "${plugin_notice_directory}" COMPONENT "${app_install_component}")
    endif ()
endif ()

# The public SDK needs only the in-process headers and ABI stamp. When cross-
# compiling, extract the ABI from the target binary built from upstream's stamp
# source instead of running it, so the target compiler still determines the ABI.
set(sdk_directory "${CMAKE_CURRENT_BINARY_DIR}/plugin-sdk/FreeIDE/$<CONFIG>")
if (CMAKE_CROSSCOMPILING)
    set(stamp_script "${CMAKE_CURRENT_LIST_DIR}/ReadPluginKitAbi.cmake")
    set(stamp_command "${CMAKE_COMMAND}" "-DABI_BINARY=$<TARGET_FILE:hpk-abi-stamp>"
        "-DABI_OUTPUT=${sdk_directory}/cpp-abi.txt" "-DABI_ANDROID=${ANDROID}" -P "${stamp_script}")
    set(stamp_inputs "${stamp_script}")
else ()
    set(stamp_command "$<TARGET_FILE:hpk-abi-stamp>" "${sdk_directory}/cpp-abi.txt")
endif ()
add_custom_command(OUTPUT "${sdk_directory}/cpp-abi.txt"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${sdk_directory}"
    COMMAND ${stamp_command}
    DEPENDS hpk-abi-stamp ${stamp_inputs}
    VERBATIM)
if (ANDROID)
    set(runtime_sdk_commands
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${sdk_directory}/runtime/${ANDROID_ABI}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:hpk_runtime>"
            "${sdk_directory}/runtime/${ANDROID_ABI}/libhpk_runtime.so"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${freeide_pluginkit_SOURCE_DIR}/cmake/PluginKitAndroid.cmake"
            "${sdk_directory}/PluginKitAndroid.cmake")
endif ()
add_custom_target(FreeIDE-plugin-sdk
    ${runtime_sdk_commands}
    COMMAND "${CMAKE_COMMAND}" -E copy_directory "${freeide_pluginkit_SOURCE_DIR}/include/huxerui"
        "${sdk_directory}/huxerui"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${freeide_pluginkit_SOURCE_DIR}/cmake/PluginKit.cmake"
        "${CMAKE_CURRENT_LIST_DIR}/freeide_contract_identity.h"
        "${CMAKE_CURRENT_LIST_DIR}/freeide_file_handler.h"
        "${CMAKE_CURRENT_LIST_DIR}/freeide_icon_theme.h"
        "${CMAKE_CURRENT_LIST_DIR}/freeide_side_panel.h"
        "${CMAKE_CURRENT_LIST_DIR}/freeide_project.h"
        "${CMAKE_CURRENT_LIST_DIR}/pack_fpk.py" "${sdk_directory}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${pluginkit_license}"
        "${sdk_directory}/LICENSE-Lib-PluginKit.txt"
    DEPENDS "${sdk_directory}/cpp-abi.txt"
    VERBATIM)
