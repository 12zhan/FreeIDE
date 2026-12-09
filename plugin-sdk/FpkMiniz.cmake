if (TARGET freeide_fpk_miniz)
    return()
endif ()

enable_language(C)
include(FetchContent)
FetchContent_Declare(freeide_fpk_miniz
    GIT_REPOSITORY https://github.com/richgel999/miniz.git
    GIT_TAG 77d0dce8627735138c51770d1799a1ef48f2117d # miniz 3.1.2
    # Build only the sources needed by the reader and avoid adding miniz's global options.
    SOURCE_SUBDIR freeide-source-only
)
set(FETCHCONTENT_SOURCE_DIR_FREEIDE_FPK_MINIZ "$ENV{FETCHCONTENT_SOURCE_DIR_FREEIDE_FPK_MINIZ}"
    CACHE PATH "Local checkout of the pinned miniz revision")
FetchContent_MakeAvailable(freeide_fpk_miniz)

add_library(freeide_fpk_miniz STATIC
    "${freeide_fpk_miniz_SOURCE_DIR}/miniz.c"
    "${freeide_fpk_miniz_SOURCE_DIR}/miniz_tinfl.c"
    "${freeide_fpk_miniz_SOURCE_DIR}/miniz_zip.c"
)
set_target_properties(freeide_fpk_miniz PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    C_VISIBILITY_PRESET hidden
    FREEIDE_MINIZ_LICENSE "${freeide_fpk_miniz_SOURCE_DIR}/LICENSE"
)
include(GenerateExportHeader)
generate_export_header(freeide_fpk_miniz BASE_NAME miniz
    EXPORT_FILE_NAME "${CMAKE_CURRENT_BINARY_DIR}/freeide-fpk-miniz/miniz_export.h")
target_include_directories(freeide_fpk_miniz SYSTEM PUBLIC
    "${freeide_fpk_miniz_SOURCE_DIR}"
    "${CMAKE_CURRENT_BINARY_DIR}/freeide-fpk-miniz"
)
target_compile_definitions(freeide_fpk_miniz PUBLIC
    MINIZ_NO_ARCHIVE_WRITING_APIS MINIZ_NO_STDIO MINIZ_NO_TIME MINIZ_NO_ZLIB_APIS
)
