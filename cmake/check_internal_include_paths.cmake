# Include-rule check: nothing outside src/bolo/ names an internal header
# directory in an #include.
#
# The include profiles in bolo_lib.cmake keep src/bolo/internal/ and
# src/bolo/scenario_api/ off a frontend's include path, but an include
# directory cannot stop a path written out by hand:
#
#     #include "../bolo/internal/tank.h"
#
# resolves from any file, whatever the target's profile. A target that is
# allowed those headers already has the directory on its path and includes
# them by bare name, so no file outside src/bolo/ has a reason to write the
# path. This script reads every source file and fails on one that does.
#
# Run by the CTest entry include_rules.no_internal_include_by_path:
#
#     cmake -DSOURCE_ROOT=<repo> -P cmake/check_internal_include_paths.cmake
#
# KNOWN is the list of includes that break the rule today, as
# "<file>|<header>". The check passes them and fails on anything else, so
# the list can only get shorter: take an entry off when its file is fixed,
# and do not add one. docs/ARCHITECTURE.md, "Exceptions", carries the same
# list.

# A -P script starts with no policies set, and CMake before 4.0 then reads
# IN_LIST as a plain word, not an operator. Take the policies of the
# version the top-level CMakeLists.txt asks for.
cmake_minimum_required(VERSION 3.28)

if(NOT SOURCE_ROOT)
    message(FATAL_ERROR "pass -DSOURCE_ROOT=<repo root>")
endif()

set(KNOWN
    "src/headless/headless_main.c|server_sim_lifecycle.h")

set(_files)
foreach(_dir src brains tests tools android/app/src)
    foreach(_ext c cpp h hpp inc m mm)
        file(GLOB_RECURSE _found
             LIST_DIRECTORIES false
             RELATIVE "${SOURCE_ROOT}"
             "${SOURCE_ROOT}/${_dir}/*.${_ext}")
        list(APPEND _files ${_found})
    endforeach()
endforeach()

set(_pattern
    "#[ \t]*include[ \t]*[<\"][^<>\"]*(internal|scenario_api)/[^<>\"/]+[>\"]")

set(_bad)
set(_seen_known)
foreach(_file IN LISTS _files)
    # src/bolo/ owns both directories.
    if(_file MATCHES "^src/bolo/")
        continue()
    endif()
    file(STRINGS "${SOURCE_ROOT}/${_file}" _lines REGEX "${_pattern}")
    foreach(_line IN LISTS _lines)
        # Only a path that climbs into the sim's directories counts: another
        # directory may have an internal/ of its own.
        if(NOT _line MATCHES "[<\"][^<>\"]*(bolo/internal|bolo/scenario_api|\\.\\./internal|\\.\\./scenario_api)/([^<>\"/]+)[>\"]")
            continue()
        endif()
        set(_entry "${_file}|${CMAKE_MATCH_2}")
        if(_entry IN_LIST KNOWN)
            list(APPEND _seen_known "${_entry}")
        else()
            list(APPEND _bad "  ${_file}: ${_line}")
        endif()
    endforeach()
endforeach()

set(_stale)
foreach(_entry IN LISTS KNOWN)
    if(NOT _entry IN_LIST _seen_known)
        list(APPEND _stale "  ${_entry}")
    endif()
endforeach()

if(_bad)
    list(JOIN _bad "\n" _text)
    message(FATAL_ERROR
        "These files include a sim-internal header by path:\n${_text}\n"
        "Add a T1 accessor to src/bolo/public/ instead "
        "(docs/architecture/adding-a-feature.md).")
endif()

if(_stale)
    list(JOIN _stale "\n" _text)
    message(FATAL_ERROR
        "These KNOWN entries no longer match an include:\n${_text}\n"
        "Take them off the list in cmake/check_internal_include_paths.cmake "
        "and out of the Exceptions table in docs/ARCHITECTURE.md.")
endif()

list(LENGTH _files _count)
message(STATUS "include paths checked in ${_count} files")
