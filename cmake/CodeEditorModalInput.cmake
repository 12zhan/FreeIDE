# Build the modal-input API from a pinned snapshot, never from a modified checkout.
# Keep the upstream directory name and HuxerUIProject.cmake so mobile graph names
# and the ordinary desktop target names stay identical to Lib-CodeEditor.
find_package(Git REQUIRED)
set(freeide_editor_base "4e67fd0c33a927f49727f22b90b02862ddd7d3ab")
set(freeide_editor_patch "${CMAKE_CURRENT_LIST_DIR}/patches/codeeditor-modal-input.patch")
execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse HEAD
    WORKING_DIRECTORY "${freeide_codeeditor_source_dir}"
    OUTPUT_VARIABLE freeide_editor_head OUTPUT_STRIP_TRAILING_WHITESPACE
    COMMAND_ERROR_IS_FATAL ANY)
if (NOT freeide_editor_head STREQUAL freeide_editor_base)
    message(FATAL_ERROR "FreeIDE's CodeEditor patch requires ${freeide_editor_base}; "
        "'${freeide_codeeditor_source_dir}' is at ${freeide_editor_head}.")
endif ()
execute_process(COMMAND "${GIT_EXECUTABLE}" submodule status --recursive
    WORKING_DIRECTORY "${freeide_codeeditor_source_dir}"
    OUTPUT_VARIABLE freeide_editor_submodules COMMAND_ERROR_IS_FATAL ANY)
if (freeide_editor_submodules MATCHES "(^|\n)[-+U]")
    message(FATAL_ERROR "CodeEditor submodules must match the pinned base. "
        "Run git submodule update --init --recursive in '${freeide_codeeditor_source_dir}'.")
endif ()
file(SHA256 "${freeide_editor_patch}" freeide_editor_patch_sha)
file(SHA256 "${CMAKE_CURRENT_LIST_FILE}" freeide_editor_helper_sha)
# Include the source path because the vendor link must follow a changed checkout.
string(SHA256 freeide_editor_key
    "${freeide_editor_base}|${freeide_editor_patch_sha}|${freeide_editor_helper_sha}|${freeide_codeeditor_source_dir}")
set(freeide_editor_copy "${CMAKE_BINARY_DIR}/freeide-codeeditor/${freeide_editor_key}/Lib-CodeEditor")
set(freeide_editor_stamp "${freeide_editor_copy}/.freeide-patch")
# An in-repository build must not let git apply discover the enclosing FreeIDE
# repository: Git otherwise skips paths relative to that repository's subdirectory.
cmake_path(GET freeide_editor_copy PARENT_PATH freeide_editor_apply_ceiling)
set(freeide_editor_apply "${CMAKE_COMMAND}" -E env --unset=GIT_DIR --unset=GIT_WORK_TREE
    --unset=GIT_INDEX_FILE "GIT_CEILING_DIRECTORIES=${freeide_editor_apply_ceiling}" "${GIT_EXECUTABLE}" apply)
if (NOT EXISTS "${freeide_editor_stamp}")
    # Only this exact private staging directory may be replaced after an interrupted configure.
    cmake_path(ABSOLUTE_PATH freeide_editor_copy NORMALIZE OUTPUT_VARIABLE freeide_editor_copy_absolute)
    cmake_path(ABSOLUTE_PATH CMAKE_BINARY_DIR NORMALIZE OUTPUT_VARIABLE freeide_editor_binary_absolute)
    if (NOT freeide_editor_copy_absolute STREQUAL
            "${freeide_editor_binary_absolute}/freeide-codeeditor/${freeide_editor_key}/Lib-CodeEditor"
            OR IS_SYMLINK "${freeide_editor_copy}")
        message(FATAL_ERROR "Unsafe CodeEditor staging path: ${freeide_editor_copy}")
    endif ()
    file(REMOVE_RECURSE "${freeide_editor_copy}")
    file(MAKE_DIRECTORY "${freeide_editor_copy}")
    set(freeide_editor_archive "${freeide_editor_copy}/base.tar")
    execute_process(COMMAND "${GIT_EXECUTABLE}" archive --format=tar
        "--output=${freeide_editor_archive}" "${freeide_editor_base}"
        CMakeLists.txt HuxerUIProject.cmake cmake include src tests
        WORKING_DIRECTORY "${freeide_codeeditor_source_dir}" COMMAND_ERROR_IS_FATAL ANY)
    file(ARCHIVE_EXTRACT INPUT "${freeide_editor_archive}" DESTINATION "${freeide_editor_copy}")
    file(REMOVE "${freeide_editor_archive}")
    # Vendor CMake builds out of tree. A link shares only the unchanged dependency
    # sources/profiles, avoiding a large copy. Native Windows may deny symlinks.
    file(CREATE_LINK "${freeide_codeeditor_source_dir}/3dparty"
        "${freeide_editor_copy}/3dparty" SYMBOLIC COPY_ON_ERROR)
    execute_process(COMMAND ${freeide_editor_apply} --check --whitespace=error "${freeide_editor_patch}"
        WORKING_DIRECTORY "${freeide_editor_copy}" COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND ${freeide_editor_apply} --whitespace=error "${freeide_editor_patch}"
        WORKING_DIRECTORY "${freeide_editor_copy}" COMMAND_ERROR_IS_FATAL ANY)
    file(WRITE "${freeide_editor_stamp}" "${freeide_editor_base}\n${freeide_editor_patch_sha}\n")
endif ()
# Detect incomplete or externally changed patch files instead of silently skipping them.
execute_process(COMMAND ${freeide_editor_apply} --reverse --check "${freeide_editor_patch}"
    WORKING_DIRECTORY "${freeide_editor_copy}" COMMAND_ERROR_IS_FATAL ANY)
set(freeide_codeeditor_source_dir "${freeide_editor_copy}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${freeide_editor_patch}")
