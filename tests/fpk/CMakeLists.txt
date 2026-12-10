cmake_minimum_required(VERSION 3.24)
if (CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    project(FreeIDEFpkTests LANGUAGES C CXX)
    enable_testing()
endif ()

set(preview "${CMAKE_CURRENT_LIST_DIR}/../..")
include("${preview}/plugin-sdk/FpkMiniz.cmake")
add_executable(folio_fpk_tests archive.cpp "${preview}/src/fpk_archive.cpp")
target_include_directories(folio_fpk_tests PRIVATE "${preview}/src")
target_compile_features(folio_fpk_tests PRIVATE cxx_std_20)
target_compile_definitions(folio_fpk_tests PRIVATE FREEIDE_HAS_PLUGINKIT=1)
if (NOT TARGET nlohmann_json::nlohmann_json)
    include(FetchContent)
    FetchContent_Declare(nlohmann_json
        URL https://codeload.github.com/nlohmann/json/tar.gz/refs/tags/v3.12.0
        URL_HASH SHA256=4b92eb0c06d10683f7447ce9406cb97cd4b453be18d7279320f7b2f025c10187
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_MakeAvailable(nlohmann_json)
endif ()
target_link_libraries(folio_fpk_tests PRIVATE freeide_fpk_miniz nlohmann_json::nlohmann_json)
add_test(NAME folio.fpk COMMAND folio_fpk_tests)
