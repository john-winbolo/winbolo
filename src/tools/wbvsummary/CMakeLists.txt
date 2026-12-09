###
# wbvsummary: describe a WinBolo recording (.wbv) as JSON.
#
# A project of its own that builds the tool and nothing else, so a build
# fetches only zlib and cJSON (no SDL3, ImGui, LuaJIT or onnxruntime).
# Usage, from the repository root:
#   cmake -B build-wbvsummary -S src/tools/wbvsummary -DCMAKE_BUILD_TYPE=Release
#   cmake --build build-wbvsummary
#
# WBVSUMMARY_FUZZ=ON (Clang only) also builds tests/fuzz/fuzz_summary.c
# under AddressSanitizer and UndefinedBehaviorSanitizer, without configuring
# the whole game for WB_FUZZ:
#   CC=clang cmake -B build-fuzz-summary -S src/tools/wbvsummary -DWBVSUMMARY_FUZZ=ON
#   cmake --build build-fuzz-summary --target fuzz_summary
# The top-level CMakeLists.txt builds the same target from the same list
# (wbvsummary.cmake) in a normal tree, and fuzz_summary under WB_FUZZ.
#

cmake_minimum_required(VERSION 3.20)

set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE INTERNAL "")
if(POLICY CMP0168)
    cmake_policy(SET CMP0168 NEW)
endif()

project(wbvsummary C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)

get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)

include(${REPO_ROOT}/cmake/bolo_version.cmake)
# bolo_apply_include_rules and bolo_grant_internal_source_access, which
# wbvsummary.cmake calls: variables and functions only, no targets.
include(${REPO_ROOT}/cmake/bolo_lib.cmake)

option(WBVSUMMARY_FUZZ "Also build the fuzz_summary libFuzzer target (Clang)" OFF)
if(WBVSUMMARY_FUZZ)
    if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR "WBVSUMMARY_FUZZ needs Clang: configure with CC=clang")
    endif()
    # Every file instrumented, the libraries too; only fuzz_summary links
    # libFuzzer's main.
    add_compile_options(-fsanitize=fuzzer-no-link,address,undefined
                        -fno-sanitize-recover=undefined -g -O1
                        -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()
set(WBVSUMMARY_GIT_HASH "" CACHE STRING
    "Commit printed by --version; empty takes it from git at configure time")
if(WBVSUMMARY_GIT_HASH STREQUAL "")
    set(_wbvsummary_git "${WINBOLO_GIT_HASH}")
else()
    set(_wbvsummary_git "${WBVSUMMARY_GIT_HASH}")
endif()

include(FetchContent)
# The same releases the top-level CMakeLists.txt pins.
FetchContent_Declare(zlib
    GIT_REPOSITORY https://github.com/madler/zlib.git
    GIT_TAG        v1.4
    GIT_SHALLOW    TRUE
    SYSTEM
    EXCLUDE_FROM_ALL
)
FetchContent_Declare(cjson
    GIT_REPOSITORY https://github.com/DaveGamble/cJSON.git
    GIT_TAG        v1.7.19
    GIT_SHALLOW    TRUE
    SYSTEM
    EXCLUDE_FROM_ALL
)

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZLIB_INSTALL OFF CACHE BOOL "" FORCE)
set(CJSON_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(ENABLE_CJSON_TEST OFF CACHE BOOL "" FORCE)
set(ENABLE_CJSON_INSTALL OFF CACHE BOOL "" FORCE)
set(ENABLE_CJSON_UNINSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(zlib cjson)
include(${REPO_ROOT}/cmake/bolo_zlib.cmake)
bolo_zlib_use_configured_zconf()

# minizip's reader only: the tool never writes a zip.
add_library(minizip STATIC
    ${zlib_SOURCE_DIR}/contrib/minizip/unzip.c
    ${zlib_SOURCE_DIR}/contrib/minizip/ioapi.c
)
target_include_directories(minizip SYSTEM PUBLIC ${zlib_SOURCE_DIR}/contrib/minizip)
target_link_libraries(minizip PUBLIC zlibstatic)

include(${CMAKE_CURRENT_SOURCE_DIR}/wbvsummary.cmake)
wbvsummary_add_target("${REPO_ROOT}" "${_wbvsummary_git}")

if(WBVSUMMARY_FUZZ)
    # The target builds its input zip in memory, so it takes minizip's
    # writer as well; the tool itself never links it.
    add_executable(fuzz_summary ${REPO_ROOT}/tests/fuzz/fuzz_summary.c
                   ${zlib_SOURCE_DIR}/contrib/minizip/zip.c)
    wbvsummary_add_sources(fuzz_summary "${REPO_ROOT}")
    target_link_options(fuzz_summary PRIVATE -fsanitize=fuzzer)
endif()
