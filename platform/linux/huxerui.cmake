function(huxerui_configure_linux_project_package target_name install_component)
    if (NOT HUXERUI_PACKAGE)
        return()
    endif ()

    set(package_directory usr)
    if (HUXERUI_LINUX_SYSTEM_PACKAGE)
        set(package_directory usr/lib/freeide)
    endif ()

    install(TARGETS ${target_name}
            RUNTIME DESTINATION "${package_directory}/bin"
            COMPONENT "${install_component}"
    )
    _huxerui_install_runtime_dependencies(${target_name} "${install_component}"
            "${package_directory}" "bin/$<TARGET_FILE_NAME:${target_name}>"
    )
    get_target_property(HUXERUI_LINUX_APP_RESOURCES
            ${target_name}
            HUXERUI_RESOURCE_PACKAGE
    )
    if (HUXERUI_LINUX_APP_RESOURCES
            AND NOT HUXERUI_LINUX_APP_RESOURCES MATCHES "-NOTFOUND$")
        install(DIRECTORY "${HUXERUI_LINUX_APP_RESOURCES}/"
                DESTINATION "${package_directory}/bin/${target_name}.resources"
                COMPONENT "${install_component}"
        )
    endif ()
    if (HUXERUI_LINUX_SYSTEM_PACKAGE)
        file(READ "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/package/${target_name}.desktop.in" desktop_entry)
        string(REGEX REPLACE "(^|\n)Exec=[^\n]*" "\\1Exec=/${package_directory}/bin/$<TARGET_FILE_NAME:${target_name}>"
                desktop_entry "${desktop_entry}")
        string(REGEX REPLACE "(^|\n)Icon=[^\n]*" "\\1Icon=freeide" desktop_entry "${desktop_entry}")
        string(CONFIGURE "${desktop_entry}" desktop_entry @ONLY)
        set(installed_entry "${CMAKE_CURRENT_BINARY_DIR}/huxerui-package/$<CONFIG>/freeide.desktop")
        file(GENERATE OUTPUT "${installed_entry}" CONTENT "${desktop_entry}")
        install(FILES "${installed_entry}" DESTINATION usr/share/applications COMPONENT "${install_component}")
        install(FILES "${FREEIDE_APP_ICON}" DESTINATION usr/share/icons/hicolor/scalable/apps
                RENAME freeide.svg COMPONENT "${install_component}")
        file(CONFIGURE OUTPUT "${CMAKE_BINARY_DIR}/huxerui-package/LinuxCPack.cmake" CONTENT [=[
set(CPACK_PACKAGE_NAME "freeide")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "FreeIDE")
set(CPACK_PACKAGE_DESCRIPTION "FreeIDE code editor")
set(CPACK_PACKAGING_INSTALL_PREFIX "/")
set(CPACK_PACKAGE_RELOCATABLE OFF)
set(CPACK_PACKAGE_CONTACT "FreeIDE contributors")
# Skia loads GLES dynamically; ELF dependency scanning cannot infer this library.
set(CPACK_DEBIAN_PACKAGE_DEPENDS "libgtk-4-1 (>= 4.14), librsvg2-common, libgles2")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_RELEASE "1")
set(CPACK_RPM_PACKAGE_RELEASE "1")
set(CPACK_RPM_PACKAGE_REQUIRES "gtk4 >= 4.14, libGLESv2.so.2()(64bit)")
set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
        /usr/share/applications /usr/share/icons /usr/share/icons/hicolor
        /usr/share/icons/hicolor/scalable /usr/share/icons/hicolor/scalable/apps)
set(HUXERUI_PACKAGE_APP_DIRECTORY "@package_directory@")
set(CPACK_PRE_BUILD_SCRIPTS "@CMAKE_CURRENT_FUNCTION_LIST_DIR@/package/rpm_dependencies.cmake")
]=] @ONLY)
        # An extracted app carries the notices at its root. The monorepo keeps
        # them at the repository root.
        set(notice_directory "${CMAKE_CURRENT_SOURCE_DIR}")
        if (NOT EXISTS "${notice_directory}/LICENSE" OR NOT EXISTS "${notice_directory}/THIRD_PARTY_NOTICES")
            set(notice_directory "${CMAKE_CURRENT_SOURCE_DIR}/../..")
        endif ()
        if (NOT EXISTS "${notice_directory}/LICENSE" OR NOT EXISTS "${notice_directory}/THIRD_PARTY_NOTICES")
            message(FATAL_ERROR "Linux system packages require LICENSE and THIRD_PARTY_NOTICES in the extracted FreeIDE app root")
        endif ()
        install(FILES "${notice_directory}/LICENSE" "${notice_directory}/THIRD_PARTY_NOTICES"
                DESTINATION usr/share/doc/freeide COMPONENT "${install_component}")
        return()
    endif ()

    set(app_run "${CMAKE_CURRENT_BINARY_DIR}/huxerui-platform/linux/AppRun")
    configure_file("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/package/AppRun" "${app_run}" @ONLY NEWLINE_STYLE UNIX)
    install(PROGRAMS "${app_run}"
            DESTINATION .
            COMPONENT "${install_component}"
    )
    set(desktop_entry "${CMAKE_CURRENT_BINARY_DIR}/huxerui-platform/linux/${target_name}.desktop")
    configure_file("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/package/${target_name}.desktop.in"
            "${desktop_entry}" @ONLY)
    install(FILES "${desktop_entry}"
            DESTINATION .
            COMPONENT "${install_component}"
    )
    install(FILES "${FREEIDE_APP_ICON}"
            DESTINATION .
            RENAME "${target_name}.svg"
            COMPONENT "${install_component}"
    )
endfunction()
