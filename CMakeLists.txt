cmake_minimum_required(VERSION 3.28)

# Allow vendored dependencies with older cmake_minimum_required calls
set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE INTERNAL "")

# CMP0168 (CMake 3.30+): Use direct population for FetchContent instead of a
# sub-build.  The sub-build approach fails with the Xcode generator when
# cross-compiling for iOS because the populate target inherits iOS toolchain
# settings and cannot run the download scripts.
if(POLICY CMP0168)
    cmake_policy(SET CMP0168 NEW)
endif()

# Use vcpkg if installed at C:/vcpkg and no toolchain file was specified
if(NOT DEFINED CMAKE_TOOLCHAIN_FILE AND EXISTS "C:/vcpkg/scripts/buildsystems/vcpkg.cmake")
    set(CMAKE_TOOLCHAIN_FILE "C:/vcpkg/scripts/buildsystems/vcpkg.cmake" CACHE STRING "")
endif()

project(winbolo C)

include(${CMAKE_SOURCE_DIR}/cmake/bolo_lib.cmake)
include(${CMAKE_SOURCE_DIR}/cmake/bolo_heights.cmake)

# Enable Objective-C for macOS pinch-to-zoom support (not iOS)
if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    enable_language(OBJC)
endif()

# On macOS, ensure CMAKE_OSX_SYSROOT is set so that dependencies (e.g.
# crashpad) can find system .defs files under the SDK path instead of the
# non-existent /usr/include.
if(APPLE AND NOT CMAKE_OSX_SYSROOT)
    execute_process(
        COMMAND xcrun --show-sdk-path
        OUTPUT_VARIABLE CMAKE_OSX_SYSROOT
        OUTPUT_STRIP_TRAILING_WHITESPACE
    )
endif()

# Build universal2 on macOS so the same .app runs natively on Apple Silicon
# and Intel Macs. Override on the command line with -DCMAKE_OSX_ARCHITECTURES=arm64
# for a single-arch build. iOS sets its own architectures via the toolchain.
if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS" AND NOT CMAKE_OSX_ARCHITECTURES)
    # FORCE because CLion / some IDE configures write an empty cache entry
    # for CMAKE_OSX_ARCHITECTURES, which would otherwise block this default.
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "macOS build architectures" FORCE)
endif()

include(cmake/bolo_version.cmake)

# The commit hash and build date go only on the files that print them.
# Both values are read at configure time, and every edit to this file
# reconfigures. As target-wide defines they would change the compile command
# of every source in those targets, and MSBuild would recompile them all after
# nearly any commit. Here a new hash or date recompiles only the files listed
# below. Every target that compiles them is defined in this file, which is the
# scope a source file property has.
set_source_files_properties(
    src/gui/sdl3/dialogs/imgui_about.cpp
    src/logviewer/imgui/imgui_dialogs.cpp
    src/gui/sdl3/dialogs/imgui_bench3d.cpp
    PROPERTIES COMPILE_DEFINITIONS
    "WINBOLO_GIT_HASH=\"${WINBOLO_GIT_HASH}\";WINBOLO_BUILD_DATE=\"${WINBOLO_BUILD_DATE}\";WINBOLO_BUILD_YEAR=\"${WINBOLO_BUILD_YEAR}\""
)

# Global macOS bundle metadata. Set once here so every MACOSX_BUNDLE target
# (WinBolo, Log Viewer, Map Editor) picks up matching version/copyright keys
# in its Info.plist, and so the deployment target applies to all of them.
if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    # FORCE for the same reason as CMAKE_OSX_ARCHITECTURES above: CLion / some
    # IDE configures write an EMPTY cache entry for CMAKE_OSX_DEPLOYMENT_TARGET,
    # which without FORCE would win and leave the target unset. An unset target
    # makes clang default to the host SDK version (e.g. 26.x), baking minos 26.0
    # into the Mach-O load command so dyld refuses to launch on older macOS.
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version" FORCE)
    string(TIMESTAMP _WB_CURRENT_YEAR "%Y")
    # Marketing/human-facing strings carry the display suffix (e.g. "2.02a")
    # so Finder and the About panel match the rest of the UI. CFBundleVersion
    # is the build number macOS treats as monotonic, so keep it numeric.
    set(MACOSX_BUNDLE_SHORT_VERSION_STRING "${WINBOLO_DISPLAY_VERSION}")
    set(MACOSX_BUNDLE_BUNDLE_VERSION       "${WINBOLO_VERSION}")
    set(MACOSX_BUNDLE_LONG_VERSION_STRING  "${WINBOLO_DISPLAY_VERSION}")
    set(MACOSX_BUNDLE_COPYRIGHT            "Copyright 1998-${_WB_CURRENT_YEAR} John Morrison")
endif()

set(CMAKE_C_STANDARD 99)

# On Linux, embed $ORIGIN in RPATH so installed/dist binaries find .so files in
# the same directory, while keeping the default build-tree RPATH for development.
if(NOT WIN32 AND NOT APPLE)
    set(CMAKE_INSTALL_RPATH "$ORIGIN")
    set(CMAKE_BUILD_WITH_INSTALL_RPATH TRUE)
endif()
# On macOS (not iOS), use @executable_path so binaries find .dylib files next to them.
if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(CMAKE_INSTALL_RPATH "@executable_path")
    set(CMAKE_BUILD_WITH_INSTALL_RPATH TRUE)
endif()

# On Linux, libm is a separate library that must be linked explicitly.
# On macOS/iOS it is part of libSystem (always linked), so adding -lm is
# redundant and causes duplicate-library linker warnings.
if(UNIX AND NOT APPLE)
    set(MATH_LIB m)
else()
    set(MATH_LIB)
endif()

# ---------------------------------------------------------------------------
# Dependencies (FetchContent)
# ---------------------------------------------------------------------------

include(FetchContent)
FetchContent_Declare(
    sdl3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    # Must stay >= 3.4.12, which fixes a use-after-free in the audio-device
    # disconnect path (libsdl-org/SDL#14856, commits 39aff4c9 + 6a854e03): a
    # queued main-thread callback held a raw SDL_AudioDevice pointer, and a
    # stale run could free the device while its audio thread was still
    # converting stream data -> EXCEPTION_ACCESS_VIOLATION_READ in
    # SDL_Convert_S16_to_F32_SSE2 (Sentry crash on Windows, WinBolo 2.02).
    GIT_TAG        release-3.4.22
    GIT_SHALLOW    TRUE
    SYSTEM
    EXCLUDE_FROM_ALL
)
FetchContent_Declare(
    sdl3_ttf
    GIT_REPOSITORY https://github.com/libsdl-org/SDL_ttf.git
    GIT_TAG        release-3.2.2
    GIT_SHALLOW    TRUE
    SYSTEM
    EXCLUDE_FROM_ALL
)
# The docking branch (not master) because the log viewer sets
# ImGuiConfigFlags_DockingEnable, and sdl3imgui.cpp / imgui_lobby.cpp pass
# ImGuiWindowFlags_NoDocking — none of which exist on master. Pin to a release
# tag: tracking the branch head silently pulled a backend change that reset the
# SDL renderer's default sampler to LINEAR and put a dark grid through the map
# editor canvas.
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        v1.93.1-docking
    GIT_SHALLOW    TRUE
    SYSTEM
    EXCLUDE_FROM_ALL
)
FetchContent_Declare(
    lua
    GIT_REPOSITORY https://github.com/walterschell/Lua.git
    GIT_TAG        v5.4.7
    GIT_SHALLOW    TRUE
    SYSTEM
    EXCLUDE_FROM_ALL
)
FetchContent_Declare(
    zlib
    GIT_REPOSITORY https://github.com/madler/zlib.git
    GIT_TAG        v1.4
    GIT_SHALLOW    TRUE
    SYSTEM
    EXCLUDE_FROM_ALL
)
# zstd compresses brain-debug recordings (.btr). Static only, no programs,
# no tests, no legacy formats, no worker threads (the recorder compresses on
# the caller's thread; MT would also need pthreads on Emscripten).
FetchContent_Declare(
    zstd
    GIT_REPOSITORY https://github.com/facebook/zstd.git
    GIT_TAG        v1.5.7
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  build/cmake
    SYSTEM
    EXCLUDE_FROM_ALL
)
FetchContent_Declare(
    libmaxminddb
    GIT_REPOSITORY https://github.com/maxmind/libmaxminddb.git
    GIT_TAG        1.14.1
    GIT_SHALLOW    TRUE
    SYSTEM
    EXCLUDE_FROM_ALL
)
FetchContent_Declare(
    cjson
    GIT_REPOSITORY https://github.com/DaveGamble/cJSON.git
    GIT_TAG        v1.7.19
    GIT_SHALLOW    TRUE
    SYSTEM
    EXCLUDE_FROM_ALL
)
FetchContent_Declare(
    opus
    GIT_REPOSITORY https://github.com/xiph/opus.git
    GIT_TAG        v1.6.1
    GIT_SHALLOW    TRUE
    SYSTEM
    EXCLUDE_FROM_ALL
)
FetchContent_Declare(
    speexdsp
    GIT_REPOSITORY https://github.com/xiph/speexdsp.git
    # Pinned to a commit rather than a release: the newest tag (SpeexDSP-1.2.1)
    # ships autotools only, and the CMake build lives on main.  A commit hash
    # rules out GIT_SHALLOW, which needs a branch or tag name.
    GIT_TAG        ba75b509fb1c5940ea07fa2ba5552e44f3a3576b
    SYSTEM
    EXCLUDE_FROM_ALL
)
# curl is only built from source on Windows (uses Schannel for SSL).
# On Linux/macOS, the system libcurl is used via find_package().
if(WIN32)
    FetchContent_Declare(
        curl
        GIT_REPOSITORY https://github.com/curl/curl.git
        GIT_TAG        curl-8_23_0
        GIT_SHALLOW    TRUE
        SYSTEM
        EXCLUDE_FROM_ALL
    )
endif()

# Skip SDL test/example targets — we only need the library
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)

# iOS: only build static SDL libraries (shared libs require code signing
# and are not useful in an app bundle)
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_LIBC ON CACHE BOOL "" FORCE)

    # CMake's try_compile/check_symbol_exists probes each launch a full
    # xcodebuild invocation on the Xcode generator, making configure
    # extremely slow.  Temporarily switch probes to STATIC_LIBRARY mode
    # which uses a simple compile check instead, then restore after all
    # dependency fetches are done.
    set(_saved_try_compile_type "${CMAKE_TRY_COMPILE_TARGET_TYPE}")
    set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
endif()

# Fetch SDL first (needed by everything)
FetchContent_MakeAvailable(sdl3)

# SDL's Direct3D 12 GPU backend writes past its descriptor heaps when a draw's
# descriptors straddle the end of one (crash in the GPU driver under
# SDL_DrawGPUIndexedPrimitives). Patched here, at every configure, rather than
# as a PATCH_COMMAND, which runs only when the source is first fetched. See
# the script for the details.
execute_process(
    COMMAND ${CMAKE_COMMAND} -P
            ${CMAKE_SOURCE_DIR}/cmake/patches/sdl3_d3d12_descriptor_overflow.cmake
    WORKING_DIRECTORY ${sdl3_SOURCE_DIR}
    RESULT_VARIABLE _sdl3_patch_result)
if(NOT _sdl3_patch_result EQUAL 0)
    message(FATAL_ERROR "SDL3: the Direct3D 12 descriptor heap patch failed")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/cmake/patches/sdl3_d3d12_descriptor_overflow.cmake)

# SDL's Direct3D 12 GPU backend sets no limit on the frames queued for the
# display, so with vsync on the game answered the keys about two frames later
# than it did on SDL's Direct3D 11 renderer. Patched the same way. See the
# script for the details.
execute_process(
    COMMAND ${CMAKE_COMMAND} -P
            ${CMAKE_SOURCE_DIR}/cmake/patches/sdl3_d3d12_frame_latency.cmake
    WORKING_DIRECTORY ${sdl3_SOURCE_DIR}
    RESULT_VARIABLE _sdl3_patch_result)
if(NOT _sdl3_patch_result EQUAL 0)
    message(FATAL_ERROR "SDL3: the Direct3D 12 frame latency patch failed")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/cmake/patches/sdl3_d3d12_frame_latency.cmake)

# SDL's Direct3D 12 GPU backend frees its swapchain textures a second time
# after a failed resize (heap corruption on Windows), and uses a swapchain it
# no longer has after failing to make a new one. Patched the same way, after
# the frame latency patch, which it builds on. See the script for the details.
execute_process(
    COMMAND ${CMAKE_COMMAND} -P
            ${CMAKE_SOURCE_DIR}/cmake/patches/sdl3_d3d12_swapchain_failure.cmake
    WORKING_DIRECTORY ${sdl3_SOURCE_DIR}
    RESULT_VARIABLE _sdl3_patch_result)
if(NOT _sdl3_patch_result EQUAL 0)
    message(FATAL_ERROR "SDL3: the Direct3D 12 swapchain failure patch failed")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    ${CMAKE_SOURCE_DIR}/cmake/patches/sdl3_d3d12_swapchain_failure.cmake)

# Lua backend for the bot brains.
#   Default: LuaJIT (Lua 5.1) on every platform that can build it — LuaJIT source
#   is fetched (pinned by commit below) and built with its own native build
#   system (make / msvcbuild.bat) via ExternalProject at build time. The brains
#   are written in the Lua 5.1 subset (bit ops via bitcompat), so they run
#   unchanged on LuaJIT and PUC-Lua alike — no transpile step.
#   iOS runs LuaJIT too, with the compiler left out (LUAJIT_DISABLE_JIT): the
#   OS forbids writing code and running it, and the interpreter alone is
#   allowed and still well ahead of PUC-Lua.
#   Fallback: PUC-Lua 5.4 (static lib from FetchContent) where LuaJIT cannot run
#   — Emscripten/WASM (no backend) — and whenever -DWINBOLO_LUAJIT=OFF is passed.
# CAVEAT: LuaJIT's number model and table-iteration order differ from PUC-Lua
# 5.4, so bot behaviour is NOT guaranteed bit-identical across the two VMs, and
# cross-VM replay / winbolo.net determinism is not yet validated. Pass
# -DWINBOLO_LUAJIT=OFF for a PUC-Lua 5.4 build.
# lua_static / lua_internal are the stable target names the rest of the tree
# links against; under LuaJIT they wrap the built LuaJIT static lib and force-
# include the C-API compat shim (src/gui/sdl3/luajit_compat.h) into every
# Lua-touching TU.
# The pinned commit (WINBOLO_LUAJIT_LUAJIT_TAG) and the cross-build the
# Android and iOS clients use live in cmake/bolo_luajit.cmake, so the
# Android project, which has a CMake root of its own, reads the same pin.
include(cmake/bolo_luajit.cmake)

# Default ON everywhere LuaJIT can build; OFF where it cannot.
if(EMSCRIPTEN)
    set(_wbn_luajit_default OFF)
else()
    set(_wbn_luajit_default ON)
endif()
option(WINBOLO_LUAJIT "Run bot brains on LuaJIT (Lua 5.1); OFF uses PUC-Lua 5.4" ${_wbn_luajit_default})

# Hard guard: LuaJIT has no WASM backend, so fall back to PUC-Lua there even
# if the option was explicitly forced on. iOS is not in this guard: it
# builds LuaJIT's interpreter without the compiler (the iOS branch below).
if(WINBOLO_LUAJIT AND EMSCRIPTEN)
    message(WARNING "WINBOLO_LUAJIT is not supported on WASM; using PUC-Lua 5.4 instead.")
    set(WINBOLO_LUAJIT OFF)
endif()

# Measurement builds only: LUAJIT_SECURITY_PRNG=0 fixes LuaJIT's string-hash
# seed instead of drawing it from OS entropy at VM creation. With stock
# seeding, pairs() order over hash tables differs every run, which reorders
# the brains' /info broadcasts and eval scans and makes identical -seed games
# diverge (found 20260831: two same-seed runs split within 6 game-seconds,
# first observable diff being /info key order). Turn this ON for an A/B run
# and leave it off otherwise.
#
# OFF by default, and it should stay that way, for two reasons.
#
# It is not a free knob. The fixed seed is what a hash-flooding attack needs
# to be reproducible, and brains do hash attacker-controlled strings: human
# chat reaches a bot's inbox and GoalHunter parses it into table keys
# (ally_state.lua's slot.info[key] = value). The per-tick budget hook caps
# the damage at a killed think rather than a stalled server, so the exposure
# is small -- but it is not zero, and it is on a shipped client and a public
# dedicated server. LuaJIT's own lj_arch.h is explicit: "Important note to
# distro maintainers: DO NOT change the defaults for a regular distro build
# -- neither upwards, nor downwards!"
#
# And it is the wrong tool for the job. lj_prng.c says so at the branch this
# define selects: "BTW: This is NOT the way to get predictable table
# iteration, predictable trace generation, predictable bytecode generation,
# etc." A fixed seed makes pairs() order repeatable BETWEEN RUNS OF THE SAME
# BINARY and nothing more -- it is not stable across a LuaJIT upgrade, a
# rebuild with different flags, or a 32/64-bit change, so a reference
# baseline recorded under it is only comparable to runs from that same
# build. The durable fix is for the brain not to depend on pairs() order
# where that order is OBSERVABLE: iterate an array, or sort the keys, in
# those paths. Doing that would let this option be deleted.
#
# Costs nothing at runtime either way: lj_prng_seed_secure runs once per
# lua_newstate (lj_state.c) -- one entropy read per brain, not per think --
# and the hashing on the hot path is identical under both settings.
option(WINBOLO_LUAJIT_DETERMINISTIC
       "Fixed LuaJIT string-hash/PRNG seed for A/B measurement runs (insecure; see comment)" OFF)

if(WINBOLO_LUAJIT)
    include(ExternalProject)
    message(STATUS "WINBOLO_LUAJIT: building LuaJIT ${WINBOLO_LUAJIT_LUAJIT_TAG} from source (native build system)")
    if(WINBOLO_LUAJIT_DETERMINISTIC)
        # A warning, not a status line: this is now opt-in and it weakens the
        # VM. A release build should never print it.
        message(WARNING "WINBOLO_LUAJIT_DETERMINISTIC=ON: LUAJIT_SECURITY_PRNG=0 "
                        "(fixed string-hash seed). For A/B measurement runs only "
                        "-- do not ship a build with this set.")
    endif()

    # 1. LuaJIT source (no CMakeLists of its own — MakeAvailable only populates).
    # The two patches mend the macOS hardened-runtime (LUAJIT_ENABLE_OSX_HRT)
    # path, which only the macOS build compiles. iOS has no JIT and never
    # allocates mcode, so its checkout stays as upstream wrote it.
    set(_lj_patch "")
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
        set(_lj_patch
            # Fixes a void-function `return 0;` that breaks macOS hardened-runtime
            # (LUAJIT_ENABLE_OSX_HRT) builds — see the patch header for details.
            PATCH_COMMAND  ${CMAKE_COMMAND} -P
                           "${CMAKE_SOURCE_DIR}/cmake/patches/luajit_fix_osx_hrt_return.cmake"
            # Fixes a per-thread W^X leak in the same HRT path that SIGBUSes
            # bot worker threads (2.02 Sentry 24dae975) — see the patch header.
            COMMAND        ${CMAKE_COMMAND} -P
                           "${CMAKE_SOURCE_DIR}/cmake/patches/luajit_fix_osx_hrt_thread_leak.cmake")
    endif()
    FetchContent_Declare(luajit_src
        GIT_REPOSITORY https://github.com/LuaJIT/LuaJIT.git
        GIT_TAG        ${WINBOLO_LUAJIT_LUAJIT_TAG}
        # Deliberately NOT GIT_SHALLOW. Unlike every other dependency here,
        # LuaJIT is pinned to a raw commit SHA rather than a release tag.
        # GIT_SHALLOW makes FetchContent run `git clone --depth 1
        # --no-single-branch`, which fetches only each branch's TIP — so
        # checking out a pinned SHA works only while that SHA happens to be
        # the tip of v2.1. Upstream moving v2.1 forward then breaks every
        # clean build with "unable to read tree", while incremental builds
        # keep working off the cached _deps checkout and hide it. A full
        # clone is ~11MB and always contains the pin.
        ${_lj_patch})
    FetchContent_MakeAvailable(luajit_src)
    set(_lj_src "${luajit_src_SOURCE_DIR}")

    # 2. Build LuaJIT with its OWN build system (make / msvcbuild.bat). The CMake
    #    wrappers reimplement the DynASM buildvm host-tool bootstrap and mangle
    #    the arch-detection flags on some toolchains; LuaJIT's native build is the
    #    supported path. XCFLAGS=-fPIC so the static lib links into winbolo_gym.
    if(MSVC)
        set(_lj_lib "${_lj_src}/src/lua51.lib")
        string(JOIN " " _lj_msvc_cl ${BOLO_LUAJIT_LOCKDOWN_XCFLAGS})
        if(WINBOLO_LUAJIT_DETERMINISTIC)
            string(APPEND _lj_msvc_cl " /DLUAJIT_SECURITY_PRNG=0")
        endif()
        set(_lj_msvc_env "CL=${_lj_msvc_cl}")
        ExternalProject_Add(luajit_ext
            SOURCE_DIR        "${_lj_src}"
            BUILD_IN_SOURCE   TRUE
            CONFIGURE_COMMAND ""
            # cmd only searches the current directory for a bare command name
            # when NoDefaultCurrentDirectoryInExePath is unset. Some CI images
            # and hardened dev environments set it, and then `msvcbuild.bat`
            # fails with "is not recognized" even though chdir put us in the
            # directory containing it. Prefixing ".\" only fixes the batch file
            # itself -- msvcbuild.bat then invokes the host tools it just built
            # (minilua, buildvm) as bare names too, and those fail the same way
            # -- so unset the variable for the whole build step instead.
            # cl.exe appends the CL environment variable to every compile, so
            # the lockdown and determinism defines reach all of msvcbuild.bat's
            # compiles (the bat never sets CL itself) without patching LuaJIT
            # source. The one thing CL cannot reach is the `-D FFI` the bat
            # hands DynASM, which the first command takes out (see the patch
            # header).
            BUILD_COMMAND     ${CMAKE_COMMAND} -E chdir "${_lj_src}"
                              ${CMAKE_COMMAND} -P
                              "${CMAKE_SOURCE_DIR}/cmake/patches/luajit_msvc_no_ffi.cmake"
            COMMAND           ${CMAKE_COMMAND} -E env
                              --unset=NoDefaultCurrentDirectoryInExePath
                              ${_lj_msvc_env}
                              ${CMAKE_COMMAND} -E chdir "${_lj_src}/src"
                              cmd /c .\\msvcbuild.bat static
            INSTALL_COMMAND   ""
            BUILD_BYPRODUCTS  "${_lj_lib}")
        # msvcbuild.bat compiles every file on each run, so no clean is needed.
        bolo_luajit_rebuild_on_change(luajit_ext "${_lj_msvc_env}")
    elseif(CMAKE_SYSTEM_NAME STREQUAL "iOS")
        # iOS runs LuaJIT's interpreter alone: an App Store app may not write
        # code and then run it, so LUAJIT_DISABLE_JIT leaves the trace
        # compiler out and no mcode is ever allocated, which is why the
        # hardened-runtime define the macOS build adds below has no part
        # here. The library is cross-compiled by LuaJIT's own make through
        # cmake/bolo_luajit.cmake: TARGET_SYS=iOS picks the Mach-O assembler
        # syntax and the frame-pointer setting, and the SDK, the deployment
        # floor and the architecture travel in TARGET_FLAGS, one slice per
        # architecture, lipo'd as the macOS build does. Under the Xcode
        # generator the destination picks the device SDK or the Simulator's
        # when Xcode builds, not when CMake configures, so the build step
        # reads Xcode's SDKROOT, PLATFORM_NAME, ARCHS and
        # IPHONEOS_DEPLOYMENT_TARGET and runs on every build (returning at
        # once when they are what it last built for); the values below are
        # its fallbacks for a generator that exports none. The Makefile
        # reads no deployment variable for iOS (only MACOSX_DEPLOYMENT_TARGET,
        # for Darwin), so the floor is the -m*-version-min compiler flag.
        # The host tools are compiled by the macOS SDK's clang, named with
        # that SDK outright: the step runs inside Xcode's environment, where
        # a bare cc would follow SDKROOT to the iOS SDK and produce tools
        # this Mac cannot run.
        set(_lj_xcflags "-DLUAJIT_DISABLE_JIT")
        if(WINBOLO_LUAJIT_DETERMINISTIC)
            string(APPEND _lj_xcflags " -DLUAJIT_SECURITY_PRNG=0")
        endif()
        execute_process(COMMAND xcrun --sdk macosx --find clang
                        OUTPUT_VARIABLE _lj_clang
                        OUTPUT_STRIP_TRAILING_WHITESPACE)
        execute_process(COMMAND xcrun --sdk macosx --show-sdk-path
                        OUTPUT_VARIABLE _lj_host_sdk
                        OUTPUT_STRIP_TRAILING_WHITESPACE)
        execute_process(COMMAND xcrun --find ar
                        OUTPUT_VARIABLE _lj_ar
                        OUTPUT_STRIP_TRAILING_WHITESPACE)
        execute_process(COMMAND xcrun --find strip
                        OUTPUT_VARIABLE _lj_strip
                        OUTPUT_STRIP_TRAILING_WHITESPACE)
        if(NOT _lj_clang OR NOT _lj_host_sdk OR NOT _lj_ar OR NOT _lj_strip)
            message(FATAL_ERROR "LuaJIT for iOS: xcrun could not find clang, "
                                "ar, strip or the macOS SDK")
        endif()
        # CMAKE_OSX_SYSROOT is an SDK name (iphoneos, iphonesimulator) under
        # the Xcode generator and a path under the others.
        set(_lj_sdk "${CMAKE_OSX_SYSROOT}")
        if(NOT _lj_sdk)
            set(_lj_sdk iphoneos)
        endif()
        if(NOT IS_ABSOLUTE "${_lj_sdk}")
            execute_process(COMMAND xcrun --sdk "${_lj_sdk}" --show-sdk-path
                            OUTPUT_VARIABLE _lj_sdk
                            OUTPUT_STRIP_TRAILING_WHITESPACE)
        endif()
        if(_lj_sdk MATCHES "[Ss]imulator")
            set(_lj_min_flag "-mios-simulator-version-min")
        else()
            set(_lj_min_flag "-miphoneos-version-min")
        endif()
        set(_lj_min "${CMAKE_OSX_DEPLOYMENT_TARGET}")
        if(NOT _lj_min)
            set(_lj_min "15.0")
        endif()
        set(_lj_archs "${CMAKE_OSX_ARCHITECTURES}")
        if(NOT _lj_archs)
            set(_lj_archs arm64)
        endif()
        bolo_luajit_cross_build(luajit_ext
            SOURCE_DIR   "${_lj_src}"
            OUTPUT_DIR   "${CMAKE_BINARY_DIR}/luajit"
            HOST_CC      "${_lj_clang}" -isysroot "${_lj_host_sdk}"
            TARGET_CC    "${_lj_clang}"
            TARGET_AR    "${_lj_ar}"
            TARGET_STRIP "${_lj_strip}"
            TARGET_SYS   iOS
            TARGET_FLAGS -isysroot "${_lj_sdk}" "${_lj_min_flag}=${_lj_min}"
            XCFLAGS      "${_lj_xcflags}"
            ARCHES       ${_lj_archs}
            LIB_VAR      _lj_lib)
    else()
        string(JOIN " " _lj_xcflags -fPIC ${BOLO_LUAJIT_LOCKDOWN_XCFLAGS})
        if(WINBOLO_LUAJIT_DETERMINISTIC)
            string(APPEND _lj_xcflags " -DLUAJIT_SECURITY_PRNG=0")
        endif()
        if(APPLE)
            # Hardened runtime kills any process executing JIT-compiled code
            # from plain anonymous pages (SIGKILL "Code Signature Invalid").
            # LUAJIT_ENABLE_OSX_HRT makes LuaJIT allocate mcode with MAP_JIT +
            # pthread_jit_write_protect_np, which the runtime permits when the
            # app is signed with the com.apple.security.cs.allow-jit
            # entitlement (see src/gui/sdl3/platform/winbolo.entitlements).
            string(APPEND _lj_xcflags " -DLUAJIT_ENABLE_OSX_HRT")
        endif()
        set(_lj_make make -C "${_lj_src}" -j BUILDMODE=static "XCFLAGS=${_lj_xcflags}")
        if(APPLE)
            # LuaJIT's Makefile aborts on macOS unless MACOSX_DEPLOYMENT_TARGET
            # is exported (even for `make clean`), and each invocation emits a
            # single-arch library — so build one slice per entry in
            # CMAKE_OSX_ARCHITECTURES and lipo them into the fat archive the
            # universal link expects.
            set(_lj_env ${CMAKE_COMMAND} -E env
                "MACOSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}")
            set(_lj_lib "${_lj_src}/src/libluajit-fat.a")
            set(_lj_slices "")
            set(_lj_steps "")
            foreach(_lj_arch IN LISTS CMAKE_OSX_ARCHITECTURES)
                list(APPEND _lj_steps
                    COMMAND ${_lj_env} make -C "${_lj_src}" clean
                    COMMAND ${_lj_env} ${_lj_make} "TARGET_FLAGS=-arch ${_lj_arch}"
                    COMMAND ${CMAKE_COMMAND} -E copy
                            "${_lj_src}/src/libluajit.a"
                            "${_lj_src}/src/libluajit-${_lj_arch}.a")
                list(APPEND _lj_slices "${_lj_src}/src/libluajit-${_lj_arch}.a")
            endforeach()
            list(POP_FRONT _lj_steps)   # drop leading COMMAND keyword; the rest follows BUILD_COMMAND
            ExternalProject_Add(luajit_ext
                SOURCE_DIR        "${_lj_src}"
                BUILD_IN_SOURCE   TRUE
                CONFIGURE_COMMAND ""
                BUILD_COMMAND     ${_lj_steps}
                COMMAND           lipo -create ${_lj_slices} -output "${_lj_lib}"
                INSTALL_COMMAND   ""
                BUILD_BYPRODUCTS  "${_lj_lib}")
            bolo_luajit_rebuild_on_change(luajit_ext "${_lj_xcflags}")

            # The build step above runs once and is then held off by its stamp,
            # and everything it produces lives in the shared _deps source tree
            # (BUILD_IN_SOURCE) -- so if another build over this checkout
            # overwrites the fat archive with a single-arch one, nothing here
            # notices and every universal link fails on the missing arch. Check
            # it on every build and re-lipo from the slices already on disk.
            string(REPLACE ";" "|" _lj_archs_arg  "${CMAKE_OSX_ARCHITECTURES}")
            string(REPLACE ";" "|" _lj_slices_arg "${_lj_slices}")
            ExternalProject_Get_Property(luajit_ext STAMP_DIR)
            ExternalProject_Add_Step(luajit_ext verify_fat
                COMMENT   "Checking the universal LuaJIT archive"
                DEPENDEES build
                DEPENDERS install
                ALWAYS    TRUE
                COMMAND   ${CMAKE_COMMAND}
                          "-DLJ_FAT=${_lj_lib}"
                          "-DLJ_ARCHS=${_lj_archs_arg}"
                          "-DLJ_SLICES=${_lj_slices_arg}"
                          "-DLJ_STAMP_DIR=${STAMP_DIR}"
                          -P "${CMAKE_SOURCE_DIR}/cmake/luajit_fat_check.cmake")
        else()
            set(_lj_lib "${_lj_src}/src/libluajit.a")
            # The clean makes a rerun after a change of flags rebuild every
            # object; make alone would keep the ones it already has.
            ExternalProject_Add(luajit_ext
                SOURCE_DIR        "${_lj_src}"
                BUILD_IN_SOURCE   TRUE
                CONFIGURE_COMMAND ""
                BUILD_COMMAND     make -C "${_lj_src}" clean
                COMMAND           ${_lj_make}
                INSTALL_COMMAND   ""
                BUILD_BYPRODUCTS  "${_lj_lib}")
            bolo_luajit_rebuild_on_change(luajit_ext "${_lj_xcflags}")
        endif()
    endif()

    add_library(luajit_imported STATIC IMPORTED GLOBAL)
    set_target_properties(luajit_imported PROPERTIES IMPORTED_LOCATION "${_lj_lib}")
    add_dependencies(luajit_imported luajit_ext)

    # 3. Force-include the 5.4->5.1 C-API shim into every Lua-touching TU. The
    #    flag spelling is compiler-specific: MSVC uses /FI, GCC/Clang use -include.
    set(_wbn_ljshim "${CMAKE_SOURCE_DIR}/src/gui/sdl3/luajit_compat.h")
    if(MSVC)
        set(_wbn_ljforce "/FI${_wbn_ljshim}")
    else()
        set(_wbn_ljforce "-include" "${_wbn_ljshim}")
    endif()

    # 4. Present LuaJIT under the stable lua_static / lua_internal names so every
    #    existing `target_link_libraries(... lua_static ...)` inherits it. LuaJIT
    #    needs libdl/libm on Unix — pulled via ${CMAKE_DL_LIBS} + the m below.
    add_library(lua_static INTERFACE)
    target_link_libraries(lua_static INTERFACE luajit_imported ${CMAKE_DL_LIBS})
    if(NOT MSVC)
        target_link_libraries(lua_static INTERFACE m)
    endif()
    target_include_directories(lua_static INTERFACE "${_lj_src}/src")
    target_compile_definitions(lua_static INTERFACE WINBOLO_LUAJIT)
    target_compile_options(lua_static INTERFACE ${_wbn_ljforce})

    add_library(lua_internal INTERFACE)
    target_include_directories(lua_internal INTERFACE "${_lj_src}/src")
    target_compile_definitions(lua_internal INTERFACE WINBOLO_LUAJIT)
    target_compile_options(lua_internal INTERFACE ${_wbn_ljforce})
else()
    # Lua — only build the static library, skip interpreter/compiler/tests
    set(LUA_BUILD_BINARY OFF CACHE BOOL "" FORCE)
    set(LUA_BUILD_COMPILER OFF CACHE BOOL "" FORCE)
    set(LUA_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(lua)
    # lua_static must be built with -fPIC on Linux so it can link into shared libs (winbolo_gym)
    set_target_properties(lua_static PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
        target_compile_definitions(lua_internal INTERFACE LUA_USE_IOS)
    endif()
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    # iOS: vendored freetype, no harfbuzz (avoids CoreText linking issues)
    # Static only — shared libs require code signing in Xcode
    # Point SDL3_ttf's find_package(SDL3) at the in-tree build so it can
    # locate the static-only SDL3 we just built.
    set(SDL3_DIR "${sdl3_BINARY_DIR}" CACHE PATH "" FORCE)
    set(SDLTTF_VENDORED ON CACHE BOOL "" FORCE)
    set(SDLTTF_HARFBUZZ OFF CACHE BOOL "" FORCE)
    set(SDLTTF_SHARED OFF CACHE BOOL "" FORCE)
    set(SDLTTF_STATIC ON CACHE BOOL "" FORCE)
    # SDL3_ttf reads BUILD_SHARED_LIBS (not SDLTTF_SHARED) to decide whether
    # to look for SDL3::SDL3-shared.  Force it OFF so it uses the static SDL3.
    set(_saved_build_shared_libs "${BUILD_SHARED_LIBS}")
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    # zlib 1.4 builds a shared library, its tests (which join ctest) and
    # install rules unless told not to; only zlibstatic is linked.
    set(ZLIB_BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(ZLIB_BUILD_SHARED OFF CACHE BOOL "" FORCE)
    set(ZLIB_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(sdl3_ttf imgui zlib)
    set(BUILD_SHARED_LIBS "${_saved_build_shared_libs}" CACHE BOOL "" FORCE)
    # Restore try_compile mode now that all probing dependencies are fetched
    set(CMAKE_TRY_COMPILE_TARGET_TYPE "${_saved_try_compile_type}")
else()
    # MinGW (MSYS2): vendor freetype so we don't depend on vcpkg or system packages.
    # macOS: vendor freetype so a universal2 (arm64;x86_64) build doesn't link
    # against an arm64-only Homebrew libfreetype.dylib.
    if(MINGW OR APPLE)
        set(SDLTTF_VENDORED ON CACHE BOOL "" FORCE)
        set(SDLTTF_HARFBUZZ OFF CACHE BOOL "" FORCE)
    endif()
    # zlib 1.4 builds a shared library, its tests (which join ctest) and
    # install rules unless told not to; only zlibstatic is linked.
    set(ZLIB_BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(ZLIB_BUILD_SHARED OFF CACHE BOOL "" FORCE)
    set(ZLIB_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(sdl3_ttf imgui zlib)
endif()
include(cmake/bolo_zlib.cmake)
bolo_zlib_use_configured_zconf()

# zstd (static).  Same BUILD_SHARED_LIBS save/restore as above so the
# shared library is never configured.
set(_saved_build_shared_libs_zstd "${BUILD_SHARED_LIBS}")
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_STATIC ON CACHE BOOL "" FORCE)
set(ZSTD_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ZSTD_BUILD_CONTRIB OFF CACHE BOOL "" FORCE)
set(ZSTD_LEGACY_SUPPORT OFF CACHE BOOL "" FORCE)
set(ZSTD_MULTITHREAD_SUPPORT OFF CACHE BOOL "" FORCE)
set(ZSTD_PROGRAMS_LINK_SHARED OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(zstd)
set(BUILD_SHARED_LIBS "${_saved_build_shared_libs_zstd}" CACHE BOOL "" FORCE)
target_include_directories(libzstd_static SYSTEM INTERFACE "$<BUILD_INTERFACE:${zstd_SOURCE_DIR}/lib>")

# MinGW debug builds: HarfBuzz's single-file amalgamation overflows COFF debug
# section limits. Use -Wa,-mbig-obj so the assembler emits PE-COFF bigobj format.
if(MINGW AND TARGET harfbuzz)
    target_compile_options(harfbuzz PRIVATE -Wa,-mbig-obj)
endif()

# On Unix (non-iOS), shared libraries have a versioned filename (e.g. libSDL3_ttf.0.2.0.dylib)
# and a soname symlink (libSDL3_ttf.0.dylib).  Setting VERSION = SOVERSION makes the real
# filename match the soname so copies just work.
if(NOT WIN32 AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    foreach(_lib SDL3_ttf-shared SDL3-shared)
        if(TARGET ${_lib})
            get_target_property(_sover ${_lib} SOVERSION)
            if(NOT _sover STREQUAL "_sover-NOTFOUND")
                set_target_properties(${_lib} PROPERTIES VERSION "${_sover}")
            endif()
        endif()
    endforeach()
endif()

if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    # Build libmaxminddb as static to avoid needing a separate DLL
    set(BUILD_SHARED_LIBS_SAVE "${BUILD_SHARED_LIBS}")
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(MAXMINDDB_BUILD_BINARIES OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(libmaxminddb)
    set(BUILD_SHARED_LIBS "${BUILD_SHARED_LIBS_SAVE}" CACHE BOOL "" FORCE)

    # The country database libmaxminddb reads. Not in the repository: it is
    # downloaded into a per-user cache and copied into the build outputs.
    if(NOT EMSCRIPTEN)
        include(cmake/fetch_geoip.cmake)
    endif()
endif()

# libopus — voice codec, forced static.  Outside the guard above, as is
# SpeexDSP below: the iOS target builds voice chat as well.
set(BUILD_SHARED_LIBS_SAVE3 "${BUILD_SHARED_LIBS}")
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_SHARED_LIBRARY OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(opus)
set(BUILD_SHARED_LIBS "${BUILD_SHARED_LIBS_SAVE3}" CACHE BOOL "" FORCE)

# SpeexDSP — the acoustic echo canceller in the voice capture path, forced
# static.  Its CMake build declares no test or program targets, so there is
# nothing of that kind to switch off; the one option it does carry picks
# fixed- over floating-point arithmetic, and every platform we build for
# has an FPU.
set(BUILD_SHARED_LIBS_SAVE4 "${BUILD_SHARED_LIBS}")
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(USE_FIXED_POINT OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(speexdsp)
set(BUILD_SHARED_LIBS "${BUILD_SHARED_LIBS_SAVE4}" CACHE BOOL "" FORCE)

# cJSON — force static.  Outside the guard above: the iOS target compiles
# src/common/prefs_doc.c and src/bolo/lobby_bot_pools_json.c and links cjson.
set(BUILD_SHARED_LIBS_SAVE2 "${BUILD_SHARED_LIBS}")
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(CJSON_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(ENABLE_CJSON_TEST OFF CACHE BOOL "" FORCE)
set(ENABLE_CJSON_INSTALL OFF CACHE BOOL "" FORCE)
set(ENABLE_CJSON_UNINSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(cjson)
# cJSON enables -Werror which breaks on MinGW (isnan/isinf float-conversion warnings)
if(TARGET cjson AND MINGW)
    target_compile_options(cjson PRIVATE -Wno-error)
endif()
set(BUILD_SHARED_LIBS "${BUILD_SHARED_LIBS_SAVE2}" CACHE BOOL "" FORCE)

# minizip library from zlib's contrib/minizip.  Outside the guard above: zlib
# is fetched on iOS too, and the iOS client reads skin archives through it.
add_library(minizip STATIC
    ${zlib_SOURCE_DIR}/contrib/minizip/zip.c
    ${zlib_SOURCE_DIR}/contrib/minizip/unzip.c
    ${zlib_SOURCE_DIR}/contrib/minizip/ioapi.c
)
target_include_directories(minizip PUBLIC ${zlib_SOURCE_DIR}/contrib/minizip)
target_link_libraries(minizip PUBLIC zlibstatic)

# nanosvg — header-only SVG parser/rasterizer (vendored)
add_library(nanosvg STATIC src/third_party/nanosvg/nanosvg_impl.c)
target_include_directories(nanosvg SYSTEM PUBLIC src/third_party/nanosvg)
if(MSVC)
    target_compile_options(nanosvg PRIVATE /wd4201 /wd4244 /wd4267)
else()
    target_compile_options(nanosvg PRIVATE -Wno-unused-function)
endif()

# mdns — header-only mDNS/DNS-SD library (vendored, public domain). All
# functions are static inline, so no implementation TU: an INTERFACE lib
# carries only the include directory. The one consumer (mdns_advertise.c)
# applies -Wno-unused-function / /wd4505 locally for the static-inline noise.
add_library(mdns INTERFACE)
target_include_directories(mdns SYSTEM INTERFACE src/third_party/mdns)

# stb_image — header-only image loader (vendored)
add_library(stb_image STATIC src/third_party/stb/stb_image_impl.c)
target_include_directories(stb_image SYSTEM PUBLIC src/third_party/stb)
if(NOT MSVC)
    target_compile_options(stb_image PRIVATE -Wno-unused-function)
endif()

# ImGuiColorTextEdit — vendored text editor widget, used by the map editor's
# scenario script pane and the WinBolo build. Upstream leaves && unparenthesised
# inside || and keeps several bound-but-unread locals, so -Wall -Wextra is loud
# on a file we do not want to diverge from upstream. MSVC's equivalent
# suppressions are set alongside the WinBolo and MapEditor targets below.
# Source file properties are directory-scoped, so setting them once here covers
# every target in this file that compiles the widget.
if(NOT MSVC)
    set(WB_TEXTEDIT_WARN_FLAGS "-Wno-unused-variable")
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        string(APPEND WB_TEXTEDIT_WARN_FLAGS " -Wno-logical-op-parentheses")
    else()
        string(APPEND WB_TEXTEDIT_WARN_FLAGS " -Wno-parentheses")
    endif()
    set_source_files_properties(src/third_party/ImGuiColorTextEdit/TextEditor.cpp
        src/third_party/ImGuiColorTextEdit/LanguageDefinitions.cpp
        PROPERTIES COMPILE_FLAGS "${WB_TEXTEDIT_WARN_FLAGS}")
endif()

# utf8proc — Unicode normalization + property tables (vendored, MIT)
# Compiled as a static lib to avoid duplicating its ~2MB Unicode table
# across every target that links the bolo sources.
add_library(utf8proc STATIC src/third_party/utf8proc/utf8proc.c)
target_include_directories(utf8proc SYSTEM PUBLIC src/third_party/utf8proc)
target_compile_definitions(utf8proc PUBLIC UTF8PROC_STATIC=1)
set_target_properties(utf8proc PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(MSVC)
    target_compile_options(utf8proc PRIVATE /wd4244 /wd4267)
endif()

# CoreMark — EEMBC's CPU benchmark (vendored, Apache 2.0, upstream files
# unmodified; see src/third_party/coremark/WINBOLO_CHANGES.txt). WinBolo's own
# port in winbolo/ replaces CoreMark's port directories. It takes the same
# Release flags as the rest of the build (the compile options above), which
# the speed test's scores depend on. core_main.c is built for its iterate();
# its main is renamed so it does not clash with the program's own.
add_library(coremark STATIC
    src/third_party/coremark/core_list_join.c
    src/third_party/coremark/core_main.c
    src/third_party/coremark/core_matrix.c
    src/third_party/coremark/core_state.c
    src/third_party/coremark/core_util.c
    src/third_party/coremark/winbolo/core_portme.c)
target_include_directories(coremark SYSTEM PUBLIC
    src/third_party/coremark
    src/third_party/coremark/winbolo)
set_source_files_properties(src/third_party/coremark/core_main.c
    PROPERTIES COMPILE_DEFINITIONS "main=coremark_main")
set_target_properties(coremark PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(coremark PRIVATE SDL3::SDL3)
if(MSVC)
    target_compile_options(coremark PRIVATE /wd4244 /wd4267 /wd4204 /wd4206)
else()
    target_compile_options(coremark PRIVATE -w)
endif()

# The CPU speed test (-cputest) built on CoreMark, and the CPU facts that go
# with it (name, logical and physical cores).
# The stored result (cpu_speed.json, read with cJSON) and the background
# run live here too.
add_library(cpu_speed_test STATIC
    src/cpu_speed/cpu_speed_test.c
    src/cpu_speed/cpu_speed_store.c)
target_include_directories(cpu_speed_test PUBLIC src/cpu_speed)
target_include_directories(cpu_speed_test PRIVATE ${cjson_SOURCE_DIR})
set_target_properties(cpu_speed_test PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_link_libraries(cpu_speed_test PUBLIC coremark PRIVATE SDL3::SDL3 cjson)
if(WIN32)
    target_link_libraries(cpu_speed_test PRIVATE advapi32)
endif()

# ImGui backends library for SDL3 + SDL Renderer
add_library(imgui_backends STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer3.cpp
)
target_include_directories(imgui_backends PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
target_link_libraries(imgui_backends PUBLIC SDL3::SDL3)
# ImGui's debug tools are for Debug builds only. They show players a
# "Programmer error" box when two controls share an ID, and that box's Item
# Picker button stops the program with a breakpoint, which is a crash with no
# debugger attached. Releases are RelWithDebInfo, so that has them off too.
target_compile_definitions(imgui_backends PUBLIC
    $<$<NOT:$<CONFIG:Debug>>:IMGUI_DISABLE_DEBUG_TOOLS>)

# Enable C++ for ImGui
enable_language(CXX)
set(CMAKE_CXX_STANDARD 17)

# ---------------------------------------------------------------------------
# Compiler options
# ---------------------------------------------------------------------------

if(MSVC)
    # COMPILE_LANGUAGE guard prevents these C/C++ flags from being passed
    # to MASM (ml64.exe) for crashpad's .asm files.
    add_compile_options(
        $<$<COMPILE_LANGUAGE:C,CXX>:/WX> $<$<COMPILE_LANGUAGE:C,CXX>:/sdl> $<$<COMPILE_LANGUAGE:C,CXX>:/permissive->
        $<$<COMPILE_LANGUAGE:C,CXX>:/W4> $<$<COMPILE_LANGUAGE:C,CXX>:/external:W3>
        $<$<COMPILE_LANGUAGE:C,CXX>:/wd4005> $<$<COMPILE_LANGUAGE:C,CXX>:/wd4013>
        $<$<COMPILE_LANGUAGE:C,CXX>:/wd4018> $<$<COMPILE_LANGUAGE:C,CXX>:/wd4057>
        $<$<COMPILE_LANGUAGE:C,CXX>:/wd4100> $<$<COMPILE_LANGUAGE:C,CXX>:/wd4101>
        $<$<COMPILE_LANGUAGE:C,CXX>:/wd4127> $<$<COMPILE_LANGUAGE:C,CXX>:/wd4131>
        $<$<COMPILE_LANGUAGE:C,CXX>:/wd4132> $<$<COMPILE_LANGUAGE:C,CXX>:/wd4146>
        $<$<COMPILE_LANGUAGE:C,CXX>:/wd4152> $<$<COMPILE_LANGUAGE:C,CXX>:/wd4189>
        $<$<COMPILE_LANGUAGE:C,CXX>:/wd4244> $<$<COMPILE_LANGUAGE:C,CXX>:/wd4245>
        $<$<COMPILE_LANGUAGE:C,CXX>:/wd4295> $<$<COMPILE_LANGUAGE:C,CXX>:/wd4310>
        $<$<COMPILE_LANGUAGE:C,CXX>:/wd4456> $<$<COMPILE_LANGUAGE:C,CXX>:/wd4457>
        $<$<COMPILE_LANGUAGE:C,CXX>:/wd4459> $<$<COMPILE_LANGUAGE:C,CXX>:/wd4505>
        $<$<COMPILE_LANGUAGE:C,CXX>:/wd4554> $<$<COMPILE_LANGUAGE:C,CXX>:/wd4701>
        $<$<COMPILE_LANGUAGE:C,CXX>:/wd4702> $<$<COMPILE_LANGUAGE:C,CXX>:/wd4996>
        $<$<COMPILE_LANGUAGE:C,CXX>:/guard:cf> $<$<COMPILE_LANGUAGE:C,CXX>:/GL>
        # /RTC1 (Debug runtime checks) is incompatible with /fsanitize=address;
        # gate it off when ENABLE_ASAN is on so the two don't fight.
        $<$<AND:$<COMPILE_LANGUAGE:C,CXX>,$<CONFIG:Debug>,$<NOT:$<BOOL:${ENABLE_ASAN}>>>:/RTC1>
    )
    add_link_options(/GUARD:CF /INCREMENTAL:NO /LTCG)
else()
    add_compile_options(
        -Wall -Wextra
        -Wno-unused-parameter
        -Wno-sign-compare
        -Wno-implicit-fallthrough
    )
    # -Werror=undef makes an undefined macro in #if an error instead of a
    # silent 0, so a lobby source that tests one of the BOLO_* feature
    # macros without including lobby_internal.h fails to build. Set on
    # those sources rather than added above, because add_compile_options
    # is inherited by every target created later in this directory --
    # including the FetchContent dependencies, and libplum's log.c tests
    # an undefined RELEASE. Not set for MSVC: C4668 is forced to level 1
    # and fires throughout the Windows SDK headers, where /external:W3
    # cannot suppress it and the /WX above would make it fatal.
    #
    # The second option makes a function with external linkage and no
    # previous declaration an error, so every symbol the lobby's sources
    # share has to be declared in lobby_internal.h, and a definition cannot
    # lose its static without gaining a declaration. The spelling is not
    # interchangeable between the two compilers: Clang wants
    # -Wmissing-prototypes and uses -Wmissing-declarations for an unrelated
    # diagnostic (a declaration that declares nothing), while GCC wants
    # -Wmissing-declarations and rejects -Wmissing-prototypes outright in
    # C++.
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        set(LOBBY_MISSING_DECL_OPTION -Werror=missing-prototypes)
    else()
        set(LOBBY_MISSING_DECL_OPTION -Werror=missing-declarations)
    endif()
    set_source_files_properties(
        src/gui/sdl3/dialogs/imgui_lobby.cpp
        src/gui/sdl3/dialogs/lobby/lobby_assets.cpp
        src/gui/sdl3/dialogs/lobby/lobby_chat.cpp
        src/gui/sdl3/dialogs/lobby/lobby_chat_select.cpp
        src/gui/sdl3/dialogs/lobby/lobby_settings.cpp
        src/gui/sdl3/dialogs/lobby/lobby_settings_panel.cpp
        src/gui/sdl3/dialogs/lobby/lobby_status.cpp
        src/gui/sdl3/dialogs/lobby/lobby_players.cpp
        src/gui/sdl3/dialogs/lobby/lobby_map_preview.cpp
        src/gui/sdl3/dialogs/lobby/lobby_commands.cpp
        src/gui/sdl3/dialogs/lobby/lobby_recap.cpp
        src/gui/sdl3/dialogs/lobby/lobby_rating.cpp
        src/gui/sdl3/dialogs/lobby/lobby_reel.cpp
        src/gui/sdl3/dialogs/lobby/lobby_clip_gif.cpp
        src/gui/sdl3/dialogs/clip_gif_capture.cpp
        src/gui/sdl3/dialogs/clip_gif_gallery.cpp
        src/gui/sdl3/dialogs/lobby/lobby_chooser.cpp
        src/gui/sdl3/dialogs/lobby/lobby_scenario_chooser.cpp
        src/gui/sdl3/dialogs/lobby/lobby_wbn_maps.cpp
        src/gui/sdl3/wbn_map_source.cpp
        PROPERTIES COMPILE_OPTIONS "-Werror=undef;${LOBBY_MISSING_DECL_OPTION}"
    )
endif()

# ---------------------------------------------------------------------------
# AddressSanitizer (opt-in via -DENABLE_ASAN=ON)
#
# Instruments allocations to catch heap overflows, use-after-free, and
# stack/global overflows at the moment of the bad access. Slows the
# binary ~2-3x. On MinGW the runtime DLL (libasan*.dll, libssp*.dll)
# must be on PATH or next to the .exe. With MSVC, /RTC1 is incompatible;
# this block strips it from Debug when ASan is enabled.
# ---------------------------------------------------------------------------

option(ENABLE_ASAN "Build with AddressSanitizer instrumentation" OFF)
if(ENABLE_ASAN)
    if(MSVC)
        # /RTC1 is gated off above when ENABLE_ASAN is on so the two
        # don't conflict; just turn ASan on here.
        add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:/fsanitize=address>)
    else()
        add_compile_options(-fsanitize=address -fno-omit-frame-pointer)
        add_link_options(-fsanitize=address)
    endif()
    message(STATUS "AddressSanitizer ENABLED")
endif()

# ---------------------------------------------------------------------------
# Flat output directories (no /Debug, /Release subdirs under MSVC)
# ---------------------------------------------------------------------------

function(set_flat_output TARGET OUTDIR)
    set_target_properties(${TARGET} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${OUTDIR}"
        LIBRARY_OUTPUT_DIRECTORY "${OUTDIR}"
        ARCHIVE_OUTPUT_DIRECTORY "${OUTDIR}"
    )
    if(CMAKE_CONFIGURATION_TYPES)
        foreach(cfg ${CMAKE_CONFIGURATION_TYPES})
            string(TOUPPER "${cfg}" CFGU)
            set_target_properties(${TARGET} PROPERTIES
                RUNTIME_OUTPUT_DIRECTORY_${CFGU} "${OUTDIR}"
                LIBRARY_OUTPUT_DIRECTORY_${CFGU} "${OUTDIR}"
                ARCHIVE_OUTPUT_DIRECTORY_${CFGU} "${OUTDIR}"
            )
        endforeach()
    endif()
endfunction()

# ---------------------------------------------------------------------------
# Sentry crash reporting — optional.
# Set -DENABLE_SENTRY=OFF to skip entirely.
# Pass -DSENTRY_DSN="https://key@o0.ingest.sentry.io/0" to enable reporting.
#
# Declared here, above the platform split, because the iOS target reads
# HAVE_SENTRY_IOS / SENTRY_COCOA_XCFW inside that split and CMake is
# sequential.  The desktop sentry-native fetch stays below with the other
# desktop dependencies: it manipulates BUILD_SHARED_LIBS and SENTRY_BACKEND
# and must keep its position relative to them.  The iOS side is a plain
# download of a prebuilt xcframework, so it moves without side effects.
# ---------------------------------------------------------------------------
option(ENABLE_SENTRY "Enable Sentry crash reporting" ON)
set(SENTRY_DSN "" CACHE STRING "Sentry DSN for crash reporting")
set(HAVE_SENTRY FALSE)
set(HAVE_SENTRY_IOS FALSE)

# Sentry crash reporting — iOS (sentry-cocoa static xcframework).
# Requires CMake 3.28+ for xcframework support with the Xcode generator.
#
# SOURCE_DIR is pinned instead of taking the FetchContent default.
# Sentry.xcframework.zip holds a single top-level directory, which URL
# extraction strips, so the bundle's contents land directly in the
# destination directory.  target_link_libraries recognises an xcframework
# by the .xcframework suffix on the directory name, so the destination has
# to supply that name itself — with the default name the link step reports
# a missing Info.plist.
if(ENABLE_SENTRY AND CMAKE_SYSTEM_NAME STREQUAL "iOS")
    FetchContent_Declare(
        sentry_cocoa
        URL https://github.com/getsentry/sentry-cocoa/releases/download/9.36.1/Sentry.xcframework.zip
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        SOURCE_DIR "${CMAKE_BINARY_DIR}/_deps/Sentry.xcframework"
    )
    FetchContent_MakeAvailable(sentry_cocoa)
    set(SENTRY_COCOA_XCFW "${sentry_cocoa_SOURCE_DIR}")
    set(HAVE_SENTRY_IOS TRUE)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    if(HAVE_SENTRY_IOS)
        message(STATUS "Sentry crash reporting enabled (sentry-cocoa)")
    else()
        message(STATUS "Sentry crash reporting disabled")
    endif()
endif()

# libplum — automatic UPnP / NAT-PMP / PCP port mapping for hosted servers.
# When OFF, src/bolo/nat_portmap.c compiles to no-op stubs.
option(BOLO_PORTMAP "Enable UPnP/NAT-PMP automatic port mapping" ON)

# The Bot Host inside each client (bothost_embed.h) runs only the stock
# brains installed with the game. ON: it never takes brain code from a
# server. On a -bothost-code official server it runs the brains of its own
# install; on a custom one it runs a bot only when the server's brain is the
# same, file for file, as this install. Either way it takes only the init
# tokens on the list in bot_host_guard.h. OFF: a server may send its own
# brain code, and the player is asked on each join before any of it runs.
# The standalone WinBoloBotHost is not changed by this option.
option(WINBOLO_BOTHOST_OFFICIAL_ONLY
    "Client Bot Host runs only the brains installed with the game" ON)

# ON (the default): a Bot Host tells the server it takes bots that see the
# whole map (an AI level other than aiYes), and a player's built-in host
# runs them. The player's computer then receives the whole map for those
# bots, so a modified client could read it. OFF: the old rule; a bot that
# sees the whole map never runs on a player's computer. The server places
# such a bot on a player's host only when the host said yes, so a host
# built before this option (or with it OFF) never gets one.
option(WINBOLO_BOTHOST_ALLOW_FULL_MAP
    "Bot Hosts (also a player's built-in host) take bots that see the whole map" ON)

# The newswire message that says how many of the server's bots this computer
# runs (the Bot Host inside each client, bothost_embed.h). ON hides it; the
# host itself still runs.
option(WINBOLO_HIDE_CLIENT_BOT_HOST_MSG
    "Hide the newswire message of the client's own Bot Host" OFF)
# The whole Bot Hosts list in the lobby: every host's row and its slot
# box. ON hides it; the Max bots setting in
# Settings stays (0 runs no Bot Host on this computer), and System Info
# still shows each bot's host.
option(WINBOLO_HIDE_LOBBY_BOT_HOSTS
    "Hide the Bot Hosts list in the lobby (System Info keeps it)" OFF)

# The brains this build ships: every folder under brains/ with an init.lua
# or an opt/init.lua (cmake/brain_folders.cmake). No list names them, so a
# brain folder that a merge adds ships with the next build: the copy steps
# (winbolo_copy_brains) and the table below find it on their own. The
# CONFIGURE_DEPENDS glob makes a new or removed brain file configure again.
include(cmake/brain_folders.cmake)
file(GLOB_RECURSE WINBOLO_SHIPPED_BRAIN_FILES CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/brains/*/*")
# Not the *.md notes or the test scripts (WINBOLO_BRAIN_NOT_SHIPPED_REGEX).
list(FILTER WINBOLO_SHIPPED_BRAIN_FILES EXCLUDE REGEX
    "${WINBOLO_BRAIN_NOT_SHIPPED_REGEX}")

# Copy every shipped brain folder into dest (a Brains/ folder) after tgt is
# built, without the *.md notes or the test scripts.
function(winbolo_copy_brains tgt dest)
    add_custom_command(TARGET ${tgt} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${dest}"
        COMMAND ${CMAKE_COMMAND}
            -DSOURCE_DIR=${CMAKE_SOURCE_DIR}/brains
            -DDEST_DIR=${dest}
            -DALL_BRAINS=ON
            -P ${CMAKE_SOURCE_DIR}/cmake/copy_brains.cmake
        COMMENT "Copying the brains for ${tgt} into its Brains/ directory (excludes *.md and tests)"
        VERBATIM)
endfunction()

# The table of the brain files this build ships, with the SHA-256 of each,
# for a client built with WINBOLO_BOTHOST_OFFICIAL_ONLY: its Bot Host runs
# a brain only when the files in its Brains folder are these
# (brainSyncShippedCheck). Written again at build time when a brain file
# changes; the header changes only when a hash or a file name does.
set(WINBOLO_BRAIN_SHIPPED_DIR "${CMAKE_BINARY_DIR}/generated/brain_shipped")
add_custom_command(
    OUTPUT "${WINBOLO_BRAIN_SHIPPED_DIR}/brain_shipped_table.stamp"
    BYPRODUCTS "${WINBOLO_BRAIN_SHIPPED_DIR}/brain_shipped_table.h"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${WINBOLO_BRAIN_SHIPPED_DIR}"
    COMMAND ${CMAKE_COMMAND}
        -DBRAINS_DIR=${CMAKE_SOURCE_DIR}/brains
        -DOUT=${WINBOLO_BRAIN_SHIPPED_DIR}/brain_shipped_table.h
        -DSTAMP=${WINBOLO_BRAIN_SHIPPED_DIR}/brain_shipped_table.stamp
        -P ${CMAKE_SOURCE_DIR}/cmake/brain_shipped_table.cmake
    DEPENDS ${WINBOLO_SHIPPED_BRAIN_FILES}
        ${CMAKE_SOURCE_DIR}/cmake/brain_shipped_table.cmake
        ${CMAKE_SOURCE_DIR}/cmake/brain_folders.cmake
    COMMENT "Hashing the shipped brain files into brain_shipped_table.h"
    VERBATIM)
add_custom_target(winbolo_brain_shipped_table
    DEPENDS "${WINBOLO_BRAIN_SHIPPED_DIR}/brain_shipped_table.stamp")

# tgt compiles bothost_embed.c in an official-only build: the game and
# WinBoloHeadless, and WinBoloBotHost for the Bot Host child that the game
# starts with --official-only. bothost_embed.c then includes the table
# (WINBOLO_BRAIN_SHIPPED_TABLE), so the table is written before tgt
# compiles. The define is set on bothost_embed.c only.
function(winbolo_use_brain_shipped_table tgt)
    add_dependencies(${tgt} winbolo_brain_shipped_table)
    target_include_directories(${tgt} PRIVATE "${WINBOLO_BRAIN_SHIPPED_DIR}")
    set_source_files_properties(src/bothost/bothost_embed.c
        DIRECTORY ${CMAKE_SOURCE_DIR}
        TARGET_DIRECTORY ${tgt}
        PROPERTIES COMPILE_DEFINITIONS WINBOLO_BRAIN_SHIPPED_TABLE=1)
endfunction()

# Fetches libplum and sets HAVE_LIBPLUM. A macro so the fetched variables and
# HAVE_LIBPLUM land in the caller's scope. Called from both branches below
# rather than here: the desktop branch adds compile options first (the fuzz
# build's sanitizers) that plum must also get. Skipped on Emscripten (wasm),
# where the wrapper compiles to no-op stubs. Built static so no extra shared
# library ships.
macro(bolo_fetch_libplum)
    set(HAVE_LIBPLUM FALSE)
    if(BOLO_PORTMAP AND NOT EMSCRIPTEN)
        FetchContent_Declare(
            libplum
            GIT_REPOSITORY https://github.com/paullouisageneau/libplum.git
            GIT_TAG        v0.6.0
            GIT_SHALLOW    TRUE
            SYSTEM
            EXCLUDE_FROM_ALL
        )
        set(PLUM_NO_EXAMPLE         ON  CACHE INTERNAL "")
        set(PLUM_WARNINGS_AS_ERRORS OFF CACHE INTERNAL "")
        set(BUILD_SHARED_LIBS_SAVE_PLUM "${BUILD_SHARED_LIBS}")
        set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
        FetchContent_MakeAvailable(libplum)
        set(BUILD_SHARED_LIBS "${BUILD_SHARED_LIBS_SAVE_PLUM}" CACHE BOOL "" FORCE)
        # PIC so the static lib can also link into shared targets (winbolo_gym).
        if(TARGET plum)
            set_target_properties(plum PROPERTIES POSITION_INDEPENDENT_CODE ON)
            # libplum uses a zero-sized array (C4200) and assignments in
            # conditions (C4706, also diagnosed during LTCG). Allow these in
            # the dependency. Older Windows SDK headers also trigger C5105.
            # Keep this suppression private to plum for all MSVC generators,
            # including Ninja where the Visual Studio generator's
            # selected-SDK variable is unavailable.
            if(MSVC)
                target_compile_options(plum PRIVATE /wd4200 /wd4706 /wd5105)
            endif()
        endif()
        set(HAVE_LIBPLUM TRUE)
        message(STATUS "libplum enabled — automatic NAT port mapping")
    else()
        message(STATUS "libplum disabled — nat_portmap wrapper compiles to no-ops")
    endif()
endmacro()

# ===========================================================================
# Platform targets: iOS vs Desktop
# ===========================================================================

if(CMAKE_SYSTEM_NAME STREQUAL "iOS")

# ---------------------------------------------------------------------------
# WinBolo iOS Client
# ---------------------------------------------------------------------------

enable_language(OBJC)

set(IOS_INFO_PLIST "${CMAKE_SOURCE_DIR}/src/gui/ios/Info.plist")

# App icon asset catalog
set(IOS_ASSET_CATALOG "${CMAKE_SOURCE_DIR}/src/gui/ios/Assets.xcassets")

# Data files to bundle
# Data files that go into the data/ subdirectory of the bundle
set(IOS_DATA_BMP
    ${CMAKE_SOURCE_DIR}/data/background.bmp
    ${CMAKE_SOURCE_DIR}/data/skin.bmp
    ${CMAKE_SOURCE_DIR}/data/tile.bmp
    ${CMAKE_SOURCE_DIR}/data/tanks.bmp
    ${CMAKE_SOURCE_DIR}/data/boats.bmp
    ${CMAKE_SOURCE_DIR}/data/items.bmp
    ${CMAKE_SOURCE_DIR}/data/logo.bmp
    ${CMAKE_SOURCE_DIR}/data/base.bmp
    ${CMAKE_SOURCE_DIR}/data/pillbox.bmp
    # The built-in gunsight image and the themed bot names the
    # lobby's bot pools read; both are looked up as data/<name>.
    ${CMAKE_SOURCE_DIR}/data/crosshairs_17x17.png
    ${CMAKE_SOURCE_DIR}/data/bot_names.json
)
# The mods that ship with the build: scenario_host.c lists <base>/data/mods.
file(GLOB IOS_DATA_MODS "${CMAKE_SOURCE_DIR}/data/mods/*.lua")
# Country flags for the player list, drawn from the code the server sends.
file(GLOB IOS_DATA_FLAGS "${CMAKE_SOURCE_DIR}/data/flags/*.svg")
# Data files that go into the root of the bundle (next to the executable)
set(IOS_DATA_ROOT
    ${CMAKE_SOURCE_DIR}/data/smalllogo.bmp
    ${CMAKE_SOURCE_DIR}/data/smalllogo-transparent.png
    ${CMAKE_SOURCE_DIR}/data/button_practice.bmp
    ${CMAKE_SOURCE_DIR}/data/button_tcp.bmp
    ${CMAKE_SOURCE_DIR}/data/button_lan.bmp
    ${CMAKE_SOURCE_DIR}/data/button_internet.bmp
)
# Maps that go into the root (Everard Island for single-player)
set(IOS_DATA_ROOT_MAPS
    "${CMAKE_SOURCE_DIR}/data/maps/Everard Island.map"
)
file(GLOB IOS_DATA_FONT
    "${CMAKE_SOURCE_DIR}/data/fonts/*.ttf"
    "${CMAKE_SOURCE_DIR}/data/fonts/*.otf"
)
# A scripted map carries its scenario as a .lua beside it, so both go.
file(GLOB IOS_DATA_MAPS
    "${CMAKE_SOURCE_DIR}/data/maps/*.map"
    "${CMAKE_SOURCE_DIR}/data/maps/*.lua"
)
# The tutorials have a folder of their own, which the flat glob above does
# not reach: each tutorial map and the script beside it.
file(GLOB IOS_DATA_MAPS_TUTORIALS
    "${CMAKE_SOURCE_DIR}/data/maps/tutorials/*.map"
    "${CMAKE_SOURCE_DIR}/data/maps/tutorials/*.lua"
)
file(GLOB IOS_DATA_SOUNDS "${CMAKE_SOURCE_DIR}/data/sounds/*.wav")
file(GLOB IOS_DATA_SVG "${CMAKE_SOURCE_DIR}/data/svg/*.png" "${CMAKE_SOURCE_DIR}/data/svg/*.svg")
file(GLOB IOS_DATA_UI "${CMAKE_SOURCE_DIR}/data/ui/*.svg")
# The smart-ping glyphs sit in their own folder, so the flat data/ui glob
# above does not reach them.
file(GLOB IOS_DATA_UI_PING "${CMAKE_SOURCE_DIR}/data/ui/ping/*.svg")
file(GLOB IOS_LANG_FILES "${CMAKE_SOURCE_DIR}/data/lang/*.txt")
# About-box markdown docs that live at the repo root but ship in data/,
# with the licence and its additional permissions, which every copy of the
# program has to carry.
set(IOS_ABOUT_DOCS
    "${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
    "${CMAKE_SOURCE_DIR}/AUTHORS.md"
    "${CMAKE_SOURCE_DIR}/LICENSE"
    "${CMAKE_SOURCE_DIR}/LICENSE-EXCEPTION.md"
)

# Bolo engine sources that stay per-target (HAVE_STEAM-divergent).
# Everything else now lives in bolo_static (added via add_subdirectory
# below). iOS doesn't define HAVE_STEAM, so PLAYER_FLAG_STEAM_BUILD is
# never OR'd into selfFlags / clientHints by this TU.
set(IOS_BOLO_SOURCES
    src/bolo/transport_udp_client.c
)

# Build bolo_static for the iOS branch. iOS doesn't set HAVE_ONNXRUNTIME,
# so bolo_static here has the matching minimal feature set.
add_subdirectory(src/bolo)
add_subdirectory(src/server)
add_subdirectory(src/scenario_io)
add_subdirectory(src/scenario)
add_subdirectory(brains)

# Server sources needed for single-player mode
# server_sim.c + servermessages.c now come from server_sim_static;
# threads.c comes from threads_static.
set(IOS_SERVER_SOURCES
    # The port mapping wrapper: libplum when BOLO_PORTMAP is on (see the
    # libplum link below), its no-op half otherwise.
    src/bolo/nat_portmap.c
    src/mapeditor/mapgen_imgui.cpp
)



# GUI/support sources (reused from sdl3 — matches desktop CLIENT_SOURCES minus winbolo.c)
set(IOS_GUI_SOURCES
    src/gui/sdl3/clientmutex.c
    src/gui/sdl3/sdl3imgui.cpp
    src/gui/sdl3/players_panel.cpp
    src/gui/sdl3/dialogs/imgui_report_player.cpp
    src/gui/sdl3/scenario_panel_draw.cpp
    src/gui/sdl3/scenario_marker.c
    src/gui/sdl3/imgui_steam_nav.cpp
    src/gui/sdl3/sdl3imgui_tablet.cpp
    src/gui/sdl3/sdl3draw.c
    src/gui/sdl3/newswire_slide.c
    src/gui/sdl3/sdl3draw_status.c
    src/gui/sdl3/tank_label.c
    src/gui/sdl3/tank_label_live.c
    src/gui/sdl3/mapview.c
    src/gui/sdl3/mapview_overlay.c
    src/gui/sdl3/map_colours.c
    src/gui/sdl3/window_colours.c
    src/gui/sdl3/map_markers.c
    src/gui/sdl3/map_terrain.c
    src/gui/sdl3/sprite_positions.c
    src/gui/sdl3/tileloader.c
    src/gui/sdl3/skin_source.c
    src/gui/sdl3/skin_scene3d.c
    src/gui/sdl3/gfx_settings.c
    src/gui/sdl3/gfx_prefs.c
    src/gui/sdl3/sdl_bmp.c
    src/gui/sdl3/sound.c
    src/gui/sdl3/sound_variants.c
    src/gui/sdl3/sound_mix.c
    src/gui/sdl3/lang.c
    src/gui/sdl3/sim_rules_phrase.c
    src/gui/sdl3/luabrainshandler.c
    src/gui/sdl3/bg_game.c
    src/gui/sdl3/minimap_render.c
    src/gui/sdl3/ping_overlay.cpp
    src/gui/sdl3/ping_icons.c
    src/gui/sdl3/ping_marker.c
    src/gui/sdl3/ring_band.c
    src/gui/sdl3/flags.c
    src/gui/sdl3/dns_lookups.c
    src/gui/sdl3/input.c
    src/gui/sdl3/input_touch.c
    src/gui/sdl3/input_joystick.c
    src/gui/sdl3/input_gamepad.c
    src/gui/sdl3/glyphs.c
    src/gui/sdl3/build_cursor.c
    src/gui/sdl3/input_source.c
    src/gui/sdl3/tutorial_text.c
    src/gui/sdl3/tutorial_tokens.c
    src/gui/ui_mode.c
    src/gui/visibility_presets.c
    src/gui/scn_panel_prefs.c
    src/gui/sdl3/dialogs/imgui_welcome.cpp
    src/gui/sdl3/dialogs/imgui_mapchooser.cpp
    src/gui/sdl3/dialogs/imgui_udpsetup.cpp
    src/gui/sdl3/dialogs/imgui_gamebrowser.cpp
    src/gui/sdl3/dialogs/imgui_setname.cpp
    src/gui/sdl3/dialogs/imgui_trackersetup.cpp
    src/gui/sdl3/dialogs/imgui_winbolonet.cpp
    src/gui/sdl3/dialogs/imgui_messagebox.cpp
    src/gui/sdl3/dialogs/imgui_keycap.cpp
    src/gui/sdl3/dialogs/imgui_lobby.cpp
    src/gui/sdl3/dialogs/lobby/lobby_assets.cpp
    src/gui/sdl3/dialogs/lobby/lobby_chat.cpp
    src/gui/sdl3/dialogs/lobby/lobby_chat_select.cpp
    src/gui/sdl3/dialogs/lobby/lobby_settings.cpp
    src/gui/sdl3/dialogs/lobby/lobby_settings_panel.cpp
    src/gui/sdl3/dialogs/lobby/lobby_status.cpp
    src/gui/sdl3/dialogs/lobby/lobby_players.cpp
    src/gui/sdl3/dialogs/lobby/lobby_map_preview.cpp
    src/gui/sdl3/dialogs/lobby/lobby_commands.cpp
    src/gui/sdl3/dialogs/lobby/lobby_recap.cpp
    src/gui/sdl3/dialogs/lobby/lobby_reel.cpp
    src/gui/sdl3/dialogs/lobby/lobby_chooser.cpp
    src/gui/sdl3/dialogs/lobby/lobby_scenario_chooser.cpp
    src/gui/sdl3/dialogs/lobby/lobby_wbn_maps.cpp
    src/gui/sdl3/dialogs/imgui_settings.cpp
    src/gui/sdl3/dialogs/imgui_keysetup.cpp
    src/gui/sdl3/dialogs/imgui_deck_pause.cpp
    src/gui/sdl3/dialogs/imgui_tutorial_overlay.cpp
    src/gui/sdl3/dialogs/imgui_keyboard.cpp
    src/gui/sdl3/dialogs/imgui_quickchat.cpp
    src/gui/sdl3/dialogs/imgui_controller_prompt.cpp
    src/gui/sdl3/dialogs/imgui_controller_disconnect.cpp
    src/gui/sdl3/dialogs/imgui_onboarding.cpp
    src/gui/sdl3/dialogs/imgui_about.cpp
    src/gui/sdl3/dialogs/dialog_footer.cpp
    src/gui/sdl3/dialogs/imgui_nav_outline.cpp
    src/gui/sdl3/dialogs/dialog_quit.cpp
    src/gui/sdl3/map_preview_popup.cpp
    src/gui/sdl3/lobby_start_list.cpp
    src/gui/sdl3/map_preview_view.cpp
    src/gui/sdl3/map_preview_fetch.cpp
    src/gui/sdl3/local_map_index.c
    src/gui/sdl3/overview_camera.cpp
    src/gui/sdl3/overview_fog.cpp
    src/gui/sdl3/overview_hud_layout.cpp
    src/gui/sdl3/overview_view.cpp
    src/gui/sdl3/map_stars.cpp
    src/gui/sdl3/wbn_map_source.cpp
    src/gui/sdl3/wb_theme.cpp
)

# Shared mobile UI (touch input)
set(IOS_MOBILE_SOURCES
    src/gui/mobile/touch_input.c
)

# Lua brain scripts to bundle
file(GLOB IOS_BRAIN_SCRIPTS "${CMAKE_SOURCE_DIR}/brains/GoalHunter/*.lua")


add_executable(WinBoloIOS MACOSX_BUNDLE
    src/gui/ios/winbolo_ios.m
    src/gui/ios/ios_stubs.c
    # The pointer over the classic screen: which square a tap on the iPad
    # points at and builds on.
    src/gui/sdl3/cursor.c
    src/gui/ios/imgui_ios.cpp
    src/gui/sdl3/gamefront.c
    # The System Info window's graphics card rows: none on iOS.
    src/gui/sdl3/gpu_usage.c
    # The lobby and gamefront.c call the Bot Host inside the client; iOS
    # runs no bots, so it takes the stubs (bothost_embed.h).
    src/bothost/bothost_embed_stub.c
    # bothost_optout.c is the Max bots text the lobby reads and
    # saves; it has no system calls, so every client compiles it.
    src/bothost/bothost_optout.c
    src/client_frontend/client_frontend_connect.c
    src/client_frontend/client_frontend_tick.c
    src/client_frontend/client_frontend_cpu.c
    src/client_frontend/frame_pacing.c
    src/client_frontend/client_frontend_pause.c
    src/client_frontend/client_frontend_pause_control.c
    src/client_frontend/client_frontend_common.c
    src/client_frontend/client_frontend_sp.c
    src/client_frontend/mute_list.c
    src/client_frontend/mute_session.c
    # The address of WinBolo.net's report form for a player.
    src/client_frontend/report_link.c
    src/bolo/lobby_bot_pools_json.c
    src/gui/sdl3/dialog_backend.c
    # PNG writer for the map chooser's thumbnail cache (imgui_mapchooser.cpp).
    # The stb_image target compiles only the reader; the writer is a separate
    # impl TU each client adds for itself.
    src/third_party/stb/stb_image_write_impl.c
    ${IOS_BOLO_SOURCES}
    ${IOS_SERVER_SOURCES}
    ${IOS_GUI_SOURCES}
    ${IOS_MOBILE_SOURCES}
    ${IOS_INFO_PLIST}
    ${IOS_DATA_BMP}
    ${IOS_DATA_ROOT}
    ${IOS_DATA_ROOT_MAPS}
    ${IOS_DATA_MAPS}
    ${IOS_DATA_MAPS_TUTORIALS}
    ${IOS_DATA_MODS}
    ${IOS_DATA_FLAGS}
    ${IOS_DATA_FONT}
    ${IOS_BRAIN_SCRIPTS}
    ${IOS_DATA_SOUNDS}
    ${IOS_DATA_SVG}
    ${IOS_DATA_UI}
    ${IOS_DATA_UI_PING}
    ${IOS_LANG_FILES}
    ${IOS_ABOUT_DOCS}
    ${IOS_ASSET_CATALOG}
)

# Info.plist is used by CMake for bundle metadata, not compiled — mark as header
set_source_files_properties(${IOS_INFO_PLIST} PROPERTIES
    HEADER_FILE_ONLY TRUE
)

# Place data files in the app bundle
set_source_files_properties(${IOS_DATA_BMP} PROPERTIES
    MACOSX_PACKAGE_LOCATION "data"
)
set_source_files_properties(${IOS_DATA_FONT} PROPERTIES
    MACOSX_PACKAGE_LOCATION "data/fonts"
)
set_source_files_properties(${IOS_DATA_MAPS} PROPERTIES
    MACOSX_PACKAGE_LOCATION "data/maps"
)
set_source_files_properties(${IOS_DATA_MAPS_TUTORIALS} PROPERTIES
    MACOSX_PACKAGE_LOCATION "data/maps/tutorials"
)
set_source_files_properties(${IOS_DATA_MODS} PROPERTIES
    MACOSX_PACKAGE_LOCATION "data/mods"
)
set_source_files_properties(${IOS_DATA_FLAGS} PROPERTIES
    MACOSX_PACKAGE_LOCATION "data/flags"
)
set_source_files_properties(${IOS_BRAIN_SCRIPTS} PROPERTIES
    MACOSX_PACKAGE_LOCATION "Brains/GoalHunter"
)
set_source_files_properties(${IOS_DATA_SOUNDS} PROPERTIES
    MACOSX_PACKAGE_LOCATION "data/sounds"
)
set_source_files_properties(${IOS_DATA_SVG} PROPERTIES
    MACOSX_PACKAGE_LOCATION "data/svg"
)
set_source_files_properties(${IOS_DATA_UI} PROPERTIES
    MACOSX_PACKAGE_LOCATION "data/ui"
)
set_source_files_properties(${IOS_DATA_UI_PING} PROPERTIES
    MACOSX_PACKAGE_LOCATION "data/ui/ping"
)
set_source_files_properties(${IOS_LANG_FILES} PROPERTIES
    MACOSX_PACKAGE_LOCATION "data/lang"
)
set_source_files_properties(${IOS_ABOUT_DOCS} PROPERTIES
    MACOSX_PACKAGE_LOCATION "data"
)
set_source_files_properties(${IOS_DATA_ROOT} PROPERTIES
    MACOSX_PACKAGE_LOCATION ""
)
set_source_files_properties(${IOS_DATA_ROOT_MAPS} PROPERTIES
    MACOSX_PACKAGE_LOCATION ""
)
set_source_files_properties(${IOS_ASSET_CATALOG} PROPERTIES
    MACOSX_PACKAGE_LOCATION "Resources"
)

# Organize in Xcode sidebar
source_group("Resources" FILES ${IOS_INFO_PLIST} ${IOS_DATA_BMP} ${IOS_DATA_FONT} ${IOS_DATA_MAPS} ${IOS_DATA_MAPS_TUTORIALS} ${IOS_DATA_MODS} ${IOS_DATA_FLAGS} ${IOS_DATA_SOUNDS} ${IOS_DATA_SVG} ${IOS_DATA_UI} ${IOS_DATA_UI_PING})
source_group("Brains" FILES ${IOS_BRAIN_SCRIPTS})
source_group("Bolo Engine" FILES ${IOS_BOLO_SOURCES})
source_group("Server" FILES ${IOS_SERVER_SOURCES})
source_group("GUI" FILES ${IOS_GUI_SOURCES})
source_group("Mobile" FILES ${IOS_MOBILE_SOURCES})
source_group("iOS" FILES
    src/gui/ios/winbolo_ios.m
    src/gui/ios/ios_stubs.c
    src/gui/ios/imgui_ios.cpp
    src/gui/ios/gamefront_ios.c
)

set_target_properties(WinBoloIOS PROPERTIES
    MACOSX_BUNDLE_INFO_PLIST "${IOS_INFO_PLIST}"
    XCODE_ATTRIBUTE_IPHONEOS_DEPLOYMENT_TARGET "15.0"
    XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
    XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "com.winbolo.ios"
    XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME "AppIcon"
    XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_INCLUDE_ALL_APPICON_ASSETS "YES"
)

# The bundle's version, which CMake writes into Info.plist when it configures
# it (the ${MACOSX_BUNDLE_*} entries there). The App Store reads
# CFBundleShortVersionString as up to three numbers, so it takes
# WINBOLO_VERSION, not the display version, which may carry a suffix.
# CFBundleVersion, the build number, must rise with every upload of the same
# version: it is the count of commits on HEAD, which rises with each commit
# and is the same for every build of one commit. It is read when CMake
# configures, so configure again before building one to upload.
execute_process(
    COMMAND git rev-list --count HEAD
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    OUTPUT_VARIABLE IOS_BUILD_NUMBER
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
if(NOT IOS_BUILD_NUMBER MATCHES "^[0-9]+$")
    set(IOS_BUILD_NUMBER "1")
endif()
set_target_properties(WinBoloIOS PROPERTIES
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${WINBOLO_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${IOS_BUILD_NUMBER}"
)

# The privacy manifest the App Store asks for, at the root of the bundle.
# See the comments in the file for the calls each entry covers.
set(IOS_PRIVACY_MANIFEST "${CMAKE_SOURCE_DIR}/src/gui/ios/PrivacyInfo.xcprivacy")
target_sources(WinBoloIOS PRIVATE "${IOS_PRIVACY_MANIFEST}")
set_source_files_properties("${IOS_PRIVACY_MANIFEST}" PROPERTIES
    MACOSX_PACKAGE_LOCATION ""
)

target_include_directories(WinBoloIOS PRIVATE
    src/gui/sdl3
    src/gui/sdl3/dialogs
    src/gui
    src/gui/ios
    src/gui/mobile
    src/server
    src/mapeditor
    src/client_frontend
    src/third_party/imgui_markdown
    ${cjson_SOURCE_DIR}
)
bolo_apply_include_rules(WinBoloIOS gui)
# bg_game.c: same grant as the desktop target — the dev-mode lobby
# background assigns bot teams through server_sim_lifecycle.h.
bolo_grant_internal_source_access(WinBoloIOS
    src/bolo/transport_udp_client.c
    src/gui/sdl3/bg_game.c)

# server_static is the server runtime the desktop hosts with: the UDP server,
# server_lifecycle.c and geolookup.c (its stub half, as iOS has no
# maxminddb). Single player starts and ticks through the same lifecycle.
# Apple's linker resolves the server_static / server_sim_static cycle
# without a link group (see SERVER_LINK_GROUP below).
target_link_libraries(WinBoloIOS PRIVATE bolo_static scenario_static
    server_static server_sim_static server_round_log_static
    bot_brains_static threads_static)

# WinBolo.net for iOS: winbolonet_core with http_nsurl.m (NSURLSession) in
# place of http.c, since iOS has no libcurl, and winbolonet_client and
# winbolonet_server as on the desktop. server_static calls the server side;
# a LAN game and single player leave WinBolo.net off, so it registers
# nothing. The desktop defines these three libraries in the else() branch
# below, so the names do not collide. tweetnacl.c is in the library here
# because nothing else in WinBoloIOS signs.
add_library(winbolonet_core STATIC
    src/winbolonet/http_nsurl.m
    src/winbolonet/winbolonetthread.c
    src/winbolonet/winbolonetevents.c
    src/winbolonet/winbolonet_core.c
    src/winbolonet/wbn_bearer.c
    src/winbolonet/wbn_country_cache.c
    src/winbolonet/wbn_prefs_sync.c
    src/winbolonet/wbn_serverlist.c
    src/winbolonet/wbn_map.c
    src/third_party/tweetnacl/tweetnacl.c
)
set_source_files_properties(src/winbolonet/http_nsurl.m
    PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
# Third-party source: the Xcode defaults warn on its 64-to-32 bit narrowing
# and on its 16-byte constant written as a 16-character string. The MSVC
# desktop build turns off its warnings the same way.
set_source_files_properties(src/third_party/tweetnacl/tweetnacl.c
    PROPERTIES COMPILE_OPTIONS
    "-Wno-shorten-64-to-32;-Wno-unterminated-string-initialization")
target_include_directories(winbolonet_core PRIVATE
    ${cjson_SOURCE_DIR}
    src/third_party/tweetnacl
)
target_link_libraries(winbolonet_core PRIVATE SDL3::SDL3 "-framework Foundation")
# Tells http.h, and the code that links this library, that the transport is
# NSURLSession: http.h then declares httpGetUrlToMemory, which the news image
# cache uses in place of libcurl.
target_compile_definitions(winbolonet_core PUBLIC WBN_HTTP_NSURL=1)
bolo_apply_include_rules(winbolonet_core runtime_only)

add_library(winbolonet_client STATIC
    src/winbolonet/winbolonet_client.c
    src/winbolonet/wbn_game_search.c
    src/winbolonet/wbn_comments.cpp
    src/winbolonet/wbn_news.cpp
    src/winbolonet/wbn_news_parser.cpp
)
target_include_directories(winbolonet_client PRIVATE
    ${cjson_SOURCE_DIR}
)
target_link_libraries(winbolonet_client PRIVATE SDL3::SDL3)
bolo_apply_include_rules(winbolonet_client runtime_only)

add_library(winbolonet_server STATIC
    src/winbolonet/winbolonet_server.c
)
target_include_directories(winbolonet_server PRIVATE
    ${cjson_SOURCE_DIR}
)
target_link_libraries(winbolonet_server PRIVATE SDL3::SDL3)
target_compile_definitions(winbolonet_server PRIVATE
    # The "version" field of the server/register post.
    WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
    BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
    BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
    BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION}
)
bolo_apply_include_rules(winbolonet_server runtime_only)

target_link_libraries(WinBoloIOS PRIVATE winbolonet_server winbolonet_client
    winbolonet_core "-framework Foundation")

# libplum port mapping for an internet game hosted on iOS. Without the
# multicast entitlement only PCP and NAT-PMP can work (UPnP finds the router
# by SSDP multicast), and with no routing table on iOS libplum takes the
# router to be a.b.c.1 on the device's own subnet (net.c).
bolo_fetch_libplum()
if(HAVE_LIBPLUM)
    # Third-party source: the Xcode defaults warn on its ssize_t-to-int
    # narrowing, as they do on tweetnacl's above.
    target_compile_options(plum PRIVATE -Wno-shorten-64-to-32)
    target_compile_definitions(WinBoloIOS PRIVATE BOLO_PORTMAP)
    target_link_libraries(WinBoloIOS PRIVATE LibPlum::LibPlum)
endif()

# The WinBolo.net screens that need the libraries above: the news popup with
# its image cache, and the recap's stars and comments.
target_sources(WinBoloIOS PRIVATE
    src/gui/sdl3/dialogs/imgui_news.cpp
    src/gui/sdl3/news_image_cache.cpp
    src/gui/sdl3/news_image_budget.cpp
    src/gui/sdl3/dialogs/imgui_star_rating.cpp
    src/gui/sdl3/dialogs/lobby/lobby_rating.cpp
)

# GoalHunter's opt/ build: the same brain with its debug-only logging taken
# out, which luabrainshandler.c loads in place of the full source whenever
# brain debug mode is off. The desktop copies it with the rest of the brain
# folder (cmake/copy_brains.cmake); without it iOS ran the full source, which
# costs more per think.
file(GLOB IOS_BRAIN_OPT_SCRIPTS "${CMAKE_SOURCE_DIR}/brains/GoalHunter/opt/*.lua")
list(FILTER IOS_BRAIN_OPT_SCRIPTS EXCLUDE REGEX "${WINBOLO_BRAIN_NOT_SHIPPED_REGEX}")
target_sources(WinBoloIOS PRIVATE ${IOS_BRAIN_OPT_SCRIPTS})
set_source_files_properties(${IOS_BRAIN_OPT_SCRIPTS} PROPERTIES
    MACOSX_PACKAGE_LOCATION "Brains/GoalHunter/opt"
)
source_group("Brains/opt" FILES ${IOS_BRAIN_OPT_SCRIPTS})

# Touch handling every ImGui context needs on iOS: the keyboard without
# auto-capitalisation or autocorrect, and drag to scroll. Run from
# dialogDrawNavOutline, so it reaches every dialog and the in-game frame.
target_sources(WinBoloIOS PRIVATE src/gui/sdl3/dialogs/imgui_touch.cpp)
# The "Connecting to <host>..." screen gamefront.c shows while a join waits on
# the network. The desktop lists it in CLIENT_SOURCES.
target_sources(WinBoloIOS PRIVATE src/gui/sdl3/dialogs/imgui_connecting.cpp)
# The LAN search through the system's Bonjour API (see ios_discovery.m).
target_sources(WinBoloIOS PRIVATE src/gui/ios/ios_discovery.m)
set_source_files_properties(src/gui/ios/ios_discovery.m
    PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
# Which network the device is on (NWPathMonitor), for gamefront.c's warning
# before an Internet game is hosted on mobile data.
target_sources(WinBoloIOS PRIVATE src/gui/ios/ios_netpath.m)
set_source_files_properties(src/gui/ios/ios_netpath.m
    PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_link_libraries(WinBoloIOS PRIVATE SDL3::SDL3 SDL3_ttf::SDL3_ttf imgui_backends lua_static
    nanosvg stb_image utf8proc zlibstatic libzstd_static minizip cjson
    "-framework CoreText" "-framework CoreFoundation" "-framework CoreGraphics"
    "-framework AVFoundation"
    "-framework GameController"
    "-framework Network"
)

target_compile_options(WinBoloIOS PRIVATE -fcommon)
target_compile_definitions(WinBoloIOS PRIVATE
    HAVE_SCREEN_C=1
    __IPHONEOS__=1
    WINBOLO_VERSION="${WINBOLO_VERSION}"
    WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
    BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
    BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
    BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION}
)

if(HAVE_SENTRY_IOS)
    target_compile_definitions(WinBoloIOS PRIVATE HAVE_SENTRY=1)
    if(SENTRY_DSN)
        target_compile_definitions(WinBoloIOS PRIVATE SENTRY_DSN="${SENTRY_DSN}")
    endif()
    target_link_libraries(WinBoloIOS PRIVATE "${SENTRY_COCOA_XCFW}")
    # sentry-cocoa is a Swift framework and this target has no Swift of its
    # own, so Xcode never runs its Swift link step and the static
    # compatibility shim the framework's objects reference —
    # __swift_FORCE_LOAD_$_swiftCompatibility56 — is left unresolved.  It is
    # the only swiftCompatibility* the framework asks for; the ~29 other
    # Swift force-load symbols in it are the OS runtime, which resolves from
    # the SDK and needs no embedding (Swift 5 has shipped inside iOS since
    # 12.2, well below this target's 15.0 floor).
    #
    # The shim lives in the toolchain, one directory per SDK, so the search
    # path has to be expanded by Xcode rather than by CMake: $(PLATFORM_NAME)
    # resolves to iphoneos or iphonesimulator from the destination being
    # built, so a single configure serves a device and a simulator build.
    # Passed as link flags rather than through
    # XCODE_ATTRIBUTE_LIBRARY_SEARCH_PATHS because CMake already writes that
    # setting for this target — it is where the SDK's usr/lib/swift comes
    # from — and setting the attribute replaces that value instead of adding
    # to it, which would strand the OS runtime symbols instead.
    target_link_libraries(WinBoloIOS PRIVATE
        "-L$(TOOLCHAIN_DIR)/usr/lib/swift/$(PLATFORM_NAME)"
        "-lswiftCompatibility56")
    # winbolo_ios.m reaches the SDK through `@import Sentry`, which needs
    # Objective-C modules.  Set per-source rather than target-wide: the rest
    # of WinBoloIOS is C and C++ that has no reason to change how it
    # compiles.  A different source property from the internal-access grant
    # above, so the two do not overwrite each other.
    set_source_files_properties(src/gui/ios/winbolo_ios.m
        PROPERTIES COMPILE_OPTIONS "-fmodules")
endif()

# Voice chat: the shared runtime in src/client_frontend and the SDL3 device
# half in src/gui/sdl3/voice.c, which runs unchanged on iOS because it captures
# and plays through SDL audio streams.  The same definitions as the desktop
# WinBolo target, echo cancellation included: SDL's CoreAudio driver does not
# cancel echo, so voiceBackendOsCancelsEcho answers false here and Speex does
# the work, as it does on macOS.
target_sources(WinBoloIOS PRIVATE
    src/client_frontend/voice_core.c
    src/client_frontend/voice_client.c
    src/client_frontend/voice_aec.c
    src/gui/sdl3/voice.c
    src/gui/sdl3/voice_settings.c)
target_link_libraries(WinBoloIOS PRIVATE Opus::opus speexdsp)
target_compile_definitions(WinBoloIOS PRIVATE WINBOLO_VOICE=1 WINBOLO_VOICE_AEC=1)

# The lobby's replay reel and the rounds it plays. The log viewer's decoder,
# renderer and embedded reel host (lv_embed.c) are the set the web client
# links (src/wasm/CMakeLists.txt, LOGVIEWER_SOURCES, and its "Never add here"
# list applies here too), with the desktop's platform drivers in place of
# the wasm ones, except the dialogs, which have an iOS driver. The modal
# viewer, logviewer.c, is not built; the WinBolo.net log browser opens a game
# in the reel instead. Rounds are recorded by server_round_log_static,
# installed by gameFrontSetupServer for single player as on the desktop, with
# log.c from bolo_static.
set(IOS_LOGVIEWER_SOURCES
    src/logviewer/lv_embed.c
    src/logviewer/lv_embed_stubs.c
    # The scenario panels over the reel's picture (lv_scn_overlay.h).
    src/logviewer/lv_scn_overlay.cpp
    src/logviewer/blocks.c
    src/logviewer/lv_attribution.c
    src/logviewer/snapshot.c
    src/logviewer/screen.c
    src/logviewer/spec_seed_load.c
    src/logviewer/lv_spec_feed.c
    src/logviewer/players.c
    src/logviewer/shells.c
    src/logviewer/allience.c
    src/logviewer/pillbox.c
    src/logviewer/bases.c
    src/logviewer/bolo_map.c
    src/logviewer/starts.c
    src/logviewer/labels.c
    src/logviewer/messages.c
    src/logviewer/sounddist.c
    src/logviewer/global.c
    src/logviewer/util.c
    src/logviewer/draw.c
    # draw.c's way to the game's sprite drawers in mapview.c, which this
    # target already compiles for the game.
    src/logviewer/lv_mapdraw.c
    src/logviewer/game_view_stubs.c
    src/logviewer/clientmutex.c
    src/logviewer/dns.c
    src/logviewer/platform/platform_config.c
    # platform/platform_dialogs.c runs its file pickers through system() and
    # popen(), which iOS does not have.
    src/logviewer/ios/platform_dialogs_ios.c
)
target_sources(WinBoloIOS PRIVATE ${IOS_LOGVIEWER_SOURCES})
source_group("Log Viewer" FILES ${IOS_LOGVIEWER_SOURCES})
# After src/gui, so a GUI source's "tiles.h" / "positions.h" still resolves
# to its own; the log viewer's sources reach their copies through their own
# directory.
target_include_directories(WinBoloIOS PRIVATE
    src/logviewer
    src/logviewer/imgui
    src/logviewer/platform
)
target_link_libraries(WinBoloIOS PRIVATE server_round_log_static)
# The WinBolo.net log browser ("My Games" and the welcome screen's Log Viewer
# entry) and the screen that plays a game it downloads in the reel
# (src/gui/mobile/mobile_log_player.cpp, in place of the modal viewer; the
# mobile screens are shared with the Android client). Its star rating widget
# is already in the news and ratings block above.
target_sources(WinBoloIOS PRIVATE
    src/gui/sdl3/dialogs/imgui_wbn_browser.cpp
    src/gui/mobile/mobile_log_player.cpp
    # The live spectator feed in the reel, in place of the modal viewer's
    # spectatorRun.
    src/gui/mobile/mobile_spectator.cpp
    # The recordings on the phone, listed and played in the reel, in place
    # of the modal viewer's logViewerRun; the directories it lists and the
    # Copy to Files export are the iOS half, ios_recordings.cpp.
    src/gui/mobile/mobile_recordings.cpp
    src/gui/ios/ios_recordings.cpp
    # Files and game links the system hands over, kept until the welcome
    # screen runs, and the access to a file opened in place from another
    # provider.
    src/gui/ios/ios_drops.c
    src/gui/ios/ios_open_url.m
)
set_source_files_properties(src/gui/ios/ios_open_url.m
    PROPERTIES COMPILE_OPTIONS "-fobjc-arc")

# The map editor, opened from the welcome screen as on the desktop. The same
# sources as the desktop's CLIENT_SOURCES list, less mapgen_imgui.cpp (already
# above, for the lobby) and the macOS menu bar shim: iOS draws the editor's
# ImGui menu bar instead. The same three T2 grants as the desktop target.
set(IOS_MAPEDITOR_SOURCES
    src/mapeditor/mapeditor.c src/mapeditor/mapeditor_imgui.cpp
    src/mapeditor/mapeditor_undo.c src/mapeditor/mapeditor_validate.c
    src/mapeditor/mapeditor_symmetry.c src/mapeditor/mapeditor_text.c
    src/mapeditor/mapeditor_fonts.c src/mapeditor/mapeditor_stats.c
    src/mapeditor/mapeditor_image.c src/mapeditor/mapeditor_stamp.c
    src/mapeditor/mapeditor_export.c
    src/mapeditor/mapeditor_scenario.c src/mapeditor/mapeditor_scenario_form.c
    src/mapeditor/mapeditor_scenario_check.c src/mapeditor/mapeditor_scenario_pack.c
    src/mapeditor/mapeditor_scenario_imgui.cpp
    src/mapeditor/mapeditor_scenario_fndesc.c
    src/mapeditor/mapeditor_scenario_fnscan.c
    src/mapeditor/mapeditor_wbn_open.cpp
    # SDL has no file dialogs on iOS; the editor's open and save go through
    # the picker Android shares, with the Documents folder and the bundle's
    # maps as its iOS half.
    src/mapeditor/mapeditor_mobile_files.cpp
    src/mapeditor/mapeditor_ios_files.cpp
    src/third_party/ImGuiColorTextEdit/TextEditor.cpp
    src/third_party/ImGuiColorTextEdit/LanguageDefinitions.cpp
)
target_sources(WinBoloIOS PRIVATE ${IOS_MAPEDITOR_SOURCES})
# File > Open from WinBolo.net, as in the desktop's embedded editor.
target_compile_definitions(WinBoloIOS PRIVATE MAPEDITOR_WBN_OPEN=1)
source_group("Map Editor" FILES ${IOS_MAPEDITOR_SOURCES})
target_include_directories(WinBoloIOS PRIVATE src/third_party/ImGuiColorTextEdit)
# The recap's clips (Preview clip and Save clip) and the encoder's one
# implementation TU. The GIF is written into Documents (clip_gif_capture.cpp),
# as there is no save dialog.
target_sources(WinBoloIOS PRIVATE
    src/gui/sdl3/dialogs/lobby/lobby_clip_gif.cpp
    src/gui/sdl3/dialogs/clip_gif_capture.cpp
    src/third_party/msf_gif/msf_gif_impl.c
    # The GIF length rules the reel's length field and marker use. The GIF
    # gallery is not in the iOS build (BOLO_CLIP_GIF_GALLERY).
    src/gui/sdl3/dialogs/clip_gif_core.c)
bolo_grant_internal_source_access(WinBoloIOS
    src/mapeditor/mapeditor.c
    src/mapeditor/mapeditor_export.c
    src/mapeditor/mapeditor_validate.c)

target_sources(WinBoloIOS PRIVATE src/steam/steam_wrapper_stub.c)
target_sources(WinBoloIOS PRIVATE src/common/wb_log.c)
target_sources(WinBoloIOS PRIVATE src/common/md5.c)
target_sources(WinBoloIOS PRIVATE src/common/mp_diag_log.c)
target_sources(WinBoloIOS PRIVATE src/common/prefs.c)
target_sources(WinBoloIOS PRIVATE src/common/prefs_doc.c)
set_flat_output(WinBoloIOS "${CMAKE_BINARY_DIR}")

# Hide dependency targets from the Xcode project — only WinBoloIOS should
# appear as a buildable scheme.
foreach(_t
    SDL3-static SDL3_Headers SDL3_test
    SDL3_ttf-static
    freetype
    lua_static lua_internal
    imgui_backends
    nanosvg stb_image
)
    if(TARGET ${_t})
        set_target_properties(${_t} PROPERTIES EXCLUDE_FROM_ALL TRUE)
    endif()
endforeach()

else() # NOT iOS — Desktop targets (Windows, Linux, macOS)

# libcurl for WinBolo.net HTTP/HTTPS
if(WIN32)
    # Windows: build curl from source using Schannel (no OpenSSL needed)
    set(BUILD_SHARED_LIBS_SAVE_CURL "${BUILD_SHARED_LIBS}")
    set(BUILD_SHARED_LIBS ON CACHE BOOL "" FORCE)
    set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
    set(CURL_USE_SCHANNEL ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
    set(CURL_BROTLI OFF CACHE BOOL "" FORCE)
    set(CURL_ZSTD OFF CACHE BOOL "" FORCE)
    set(USE_NGHTTP2 OFF CACHE BOOL "" FORCE)
    set(USE_LIBIDN2 OFF CACHE BOOL "" FORCE)
    set(CURL_ZLIB OFF CACHE BOOL "" FORCE)
    set(CURL_USE_LIBSSH2 OFF CACHE BOOL "" FORCE)
    FetchContent_MakeAvailable(curl)
    set(BUILD_SHARED_LIBS "${BUILD_SHARED_LIBS_SAVE_CURL}" CACHE BOOL "" FORCE)
    # Provide the CURL::libcurl alias that the rest of the build expects
    if(NOT TARGET CURL::libcurl)
        add_library(CURL::libcurl ALIAS libcurl_shared)
    endif()
else()
    # Linux/macOS: use system-installed libcurl
    find_package(CURL REQUIRED)
endif()

find_package(OpenMP)

# Net-debug instrumentation: per-player sim-executed counters and the
# netdebug.* repro tests. OFF in every shipping build.
option(WB_NETDEBUG "Build net-debug instrumentation and netdebug tests" OFF)
if(WB_NETDEBUG)
    # Global, not per-target: the gated counters live inside struct
    # ServerSim, so every TU must agree on the struct layout — a partial
    # define would diverge struct sizes across libraries.
    add_compile_definitions(WB_NETDEBUG=1)
endif()

# Voice capture-chain recorder: WAV taps at each stage of the capture chain,
# the two CSVs, and the WAV injection path (src/client_frontend/voice_debug.c).
# OFF in every shipping build. The source is on the WinBolo target only; the
# iOS target also compiles voice_client.c but is configured in the iOS branch
# above, which never reads this option.
option(WB_VOICEDEBUG "Build the voice capture-chain recorder" OFF)
if(WB_VOICEDEBUG)
    add_compile_definitions(WB_VOICEDEBUG=1)
endif()

# Debug and automation environment switches (WINBOLO_DEBUG_* except
# WINBOLO_DEBUG_SKIN3D, which is for skin authors and is always read;
# WINBOLO_EDITOR_SCRIPT, WINBOLO_FRAME_DUMP), read through
# src/common/debug_switches.h. Left empty, Debug and RelWithDebInfo builds
# have them and Release and MinSizeRel builds do not; with a multi-config
# generator that is decided per configuration. ON or OFF sets it for every
# configuration.
set(WINBOLO_DEBUG_SWITCHES "" CACHE STRING
    "Read the debug environment switches: ON, OFF, or empty for Debug and RelWithDebInfo only")
set_property(CACHE WINBOLO_DEBUG_SWITCHES PROPERTY STRINGS "" "ON" "OFF")
if(WINBOLO_DEBUG_SWITCHES STREQUAL "")
    add_compile_definitions(
        $<$<CONFIG:Debug,RelWithDebInfo>:WINBOLO_DEBUG_SWITCHES>)
    if(CMAKE_CONFIGURATION_TYPES)
        message(STATUS "Debug switches: in the Debug and RelWithDebInfo configurations")
    elseif(CMAKE_BUILD_TYPE MATCHES "^(Debug|RelWithDebInfo)$")
        message(STATUS "Debug switches: ON (${CMAKE_BUILD_TYPE})")
    else()
        message(STATUS "Debug switches: OFF (${CMAKE_BUILD_TYPE})")
    endif()
elseif(WINBOLO_DEBUG_SWITCHES)
    add_compile_definitions(WINBOLO_DEBUG_SWITCHES)
    message(STATUS "Debug switches: ON")
else()
    message(STATUS "Debug switches: OFF")
endif()

# Fuzzing: libFuzzer targets over the wire parsers and the server packet
# dispatcher. Linux + Clang only. This is a DEDICATED
# build config, not mixed with a normal build: when ON, the whole build is
# instrumented with AddressSanitizer + libFuzzer coverage. Normal MSVC/GCC
# builds never set WB_FUZZ, so they are untouched. The WB_FUZZ define is
# global (not per-target) so server_static's transport_udp_server.c picks up
# the WB_FUZZ-gated dispatcher seam — same rationale as WB_NETDEBUG above.
# AFL++ is the fallback if requiring Clang is unwanted (see tests/fuzz/README.md).
option(WB_FUZZ "Build libFuzzer fuzz targets (Linux + Clang only)" OFF)
if(WB_FUZZ)
    if(NOT CMAKE_C_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR
            "WB_FUZZ requires Clang for -fsanitize=fuzzer,address. Configure a "
            "separate build dir with -DCMAKE_C_COMPILER=clang "
            "-DCMAKE_CXX_COMPILER=clang++, or use the AFL++ fallback documented "
            "in tests/fuzz/README.md.")
    endif()
    add_compile_definitions(WB_FUZZ=1)
    # Strip wb_log compile-time so the only thing on the fuzzer's stderr is
    # libFuzzer's own stats (exec count, coverage) — a multi-hour run's log
    # stays small and still reports the total runs. The [UDP SERVER] console
    # lines in the hot path are not stripped by this; the source leaves them
    # out under WB_FUZZ.
    set(WINBOLO_LOG_LEVEL "OFF" CACHE STRING "fuzz build strips wb_log" FORCE)
    # Instrument every TU for coverage + ASan; only the fuzz executables below
    # additionally link libFuzzer's main via -fsanitize=fuzzer.
    add_compile_options(-fsanitize=fuzzer-no-link,address -g -O1
                        -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address)
endif()

# wb_log compile-time level. Calls below this level expand to ((void)0)
# and are stripped by the compiler. Empty = wb_log.h decides (DEBUG in
# Debug builds, INFO in Release).
set(WINBOLO_LOG_LEVEL "" CACHE STRING
    "Compile-time log level for wb_log macros: TRACE/DEBUG/INFO/WARN/ERROR/OFF (empty = auto)")
set_property(CACHE WINBOLO_LOG_LEVEL PROPERTY STRINGS
    "" "TRACE" "DEBUG" "INFO" "WARN" "ERROR" "OFF")
if(WINBOLO_LOG_LEVEL)
    if(WINBOLO_LOG_LEVEL STREQUAL "TRACE")
        set(_WB_LOG_LEVEL_NUM 1)
    elseif(WINBOLO_LOG_LEVEL STREQUAL "DEBUG")
        set(_WB_LOG_LEVEL_NUM 2)
    elseif(WINBOLO_LOG_LEVEL STREQUAL "INFO")
        set(_WB_LOG_LEVEL_NUM 3)
    elseif(WINBOLO_LOG_LEVEL STREQUAL "WARN")
        set(_WB_LOG_LEVEL_NUM 4)
    elseif(WINBOLO_LOG_LEVEL STREQUAL "ERROR")
        set(_WB_LOG_LEVEL_NUM 5)
    elseif(WINBOLO_LOG_LEVEL STREQUAL "OFF")
        set(_WB_LOG_LEVEL_NUM 6)
    else()
        message(FATAL_ERROR
            "WINBOLO_LOG_LEVEL must be one of TRACE/DEBUG/INFO/WARN/ERROR/OFF (got '${WINBOLO_LOG_LEVEL}')")
    endif()
    add_compile_definitions(WB_LOG_LEVEL=${_WB_LOG_LEVEL_NUM})
    message(STATUS "wb_log: compile-time level = ${WINBOLO_LOG_LEVEL} (${_WB_LOG_LEVEL_NUM})")
else()
    message(STATUS "wb_log: compile-time level = auto (DEBUG in Debug builds, INFO in Release)")
endif()

# ONNX Runtime — optional dependency for ML brain inference
# Downloads prebuilt binaries via FetchContent when not already installed.
# Set -DENABLE_ONNXRUNTIME=OFF to skip entirely.
option(ENABLE_ONNXRUNTIME "Enable ONNX Runtime ML brain support" ON)
set(HAVE_ONNXRUNTIME FALSE)

if(ENABLE_ONNXRUNTIME AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    # Try system/vcpkg install first
    find_package(onnxruntime QUIET)
    if(onnxruntime_FOUND)
        set(HAVE_ONNXRUNTIME TRUE)
    else()
        find_library(ONNXRUNTIME_LIB onnxruntime)
        find_path(ONNXRUNTIME_INCLUDE onnxruntime_c_api.h PATH_SUFFIXES onnxruntime)
        if(ONNXRUNTIME_LIB AND ONNXRUNTIME_INCLUDE)
            set(HAVE_ONNXRUNTIME TRUE)
            add_library(onnxruntime::onnxruntime UNKNOWN IMPORTED)
            set_target_properties(onnxruntime::onnxruntime PROPERTIES
                IMPORTED_LOCATION "${ONNXRUNTIME_LIB}"
                INTERFACE_INCLUDE_DIRECTORIES "${ONNXRUNTIME_INCLUDE}"
            )
        endif()
    endif()

    # Fall back to downloading prebuilt release
    if(NOT HAVE_ONNXRUNTIME)
        set(_ORT_VERSION "1.22.0")
        if(WIN32)
            set(_ORT_URL "https://github.com/microsoft/onnxruntime/releases/download/v${_ORT_VERSION}/onnxruntime-win-x64-${_ORT_VERSION}.zip")
        elseif(APPLE)
            set(_ORT_URL "https://github.com/microsoft/onnxruntime/releases/download/v${_ORT_VERSION}/onnxruntime-osx-universal2-${_ORT_VERSION}.tgz")
        else()
            set(_ORT_URL "https://github.com/microsoft/onnxruntime/releases/download/v${_ORT_VERSION}/onnxruntime-linux-x64-${_ORT_VERSION}.tgz")
        endif()

        FetchContent_Declare(
            onnxruntime_prebuilt
            URL "${_ORT_URL}"
            DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        )
        FetchContent_MakeAvailable(onnxruntime_prebuilt)

        # The prebuilt library bundles about thirty components under
        # Apache, BSD and MIT licences, listed in its ThirdPartyNotices.txt.
        # Those licences require the text to ship with the binary, so the
        # file is copied beside THIRD_PARTY_NOTICES.md wherever the library
        # itself is shipped. A system or vcpkg install carries its own copy.
        if(EXISTS "${onnxruntime_prebuilt_SOURCE_DIR}/ThirdPartyNotices.txt")
            set(ONNXRUNTIME_NOTICES "${onnxruntime_prebuilt_SOURCE_DIR}/ThirdPartyNotices.txt" CACHE INTERNAL "")
        endif()

        # Find the shared library in the extracted directory
        if(WIN32)
            file(GLOB _ORT_DLL "${onnxruntime_prebuilt_SOURCE_DIR}/lib/onnxruntime.dll")
            file(GLOB _ORT_IMPLIB "${onnxruntime_prebuilt_SOURCE_DIR}/lib/onnxruntime.lib")
            if(_ORT_IMPLIB AND _ORT_DLL)
                add_library(onnxruntime::onnxruntime SHARED IMPORTED)
                set_target_properties(onnxruntime::onnxruntime PROPERTIES
                    IMPORTED_IMPLIB "${_ORT_IMPLIB}"
                    IMPORTED_LOCATION "${_ORT_DLL}"
                    INTERFACE_INCLUDE_DIRECTORIES "${onnxruntime_prebuilt_SOURCE_DIR}/include"
                )
                set(HAVE_ONNXRUNTIME TRUE)
                set(ONNXRUNTIME_DLL "${_ORT_DLL}" CACHE INTERNAL "")
            endif()
        else()
            file(GLOB _ORT_SO "${onnxruntime_prebuilt_SOURCE_DIR}/lib/libonnxruntime${CMAKE_SHARED_LIBRARY_SUFFIX}*")
            list(GET _ORT_SO 0 _ORT_SO_FIRST)
            if(_ORT_SO_FIRST)
                add_library(onnxruntime::onnxruntime SHARED IMPORTED)
                set_target_properties(onnxruntime::onnxruntime PROPERTIES
                    IMPORTED_LOCATION "${_ORT_SO_FIRST}"
                    IMPORTED_NO_SONAME TRUE
                    INTERFACE_INCLUDE_DIRECTORIES "${onnxruntime_prebuilt_SOURCE_DIR}/include"
                )
                set(HAVE_ONNXRUNTIME TRUE)
                set(ONNXRUNTIME_LIBDIR "${onnxruntime_prebuilt_SOURCE_DIR}/lib" CACHE INTERNAL "")
            endif()
        endif()
    endif()
endif()

if(HAVE_ONNXRUNTIME)
    message(STATUS "ONNX Runtime found — ML brain support enabled")
else()
    message(STATUS "ONNX Runtime not found — ML brain support disabled")
endif()

# Copies the ONNX Runtime shared library next to a target. bolo_static
# PUBLIC-links onnxruntime, so every binary that links bolo_static, directly
# or through server_sim_static, loads the library at startup and its $ORIGIN
# / @executable_path RPATH expects it beside the executable. Call this for
# each such target rather than relying on a sibling target's copy landing in
# the same directory: a single-target build then still starts. Does nothing
# when ONNX Runtime came from the system rather than FetchContent, and
# nothing without ONNX Runtime at all.
function(winbolo_stage_onnxruntime TARGET)
    if(NOT HAVE_ONNXRUNTIME)
        return()
    endif()
    if(WIN32 AND DEFINED ONNXRUNTIME_DLL)
        add_custom_command(TARGET ${TARGET} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ONNXRUNTIME_DLL}" "$<TARGET_FILE_DIR:${TARGET}>"
            COMMENT "Copying ONNX Runtime DLL to ${TARGET} output directory"
        )
    elseif(DEFINED ONNXRUNTIME_LIBDIR)
        file(GLOB _ort_libs "${ONNXRUNTIME_LIBDIR}/libonnxruntime*")
        foreach(_f ${_ort_libs})
            # Skip .dSYM bundles: they are directories, so copy_if_different
            # fails on them, and the debug symbols need not ship beside the
            # binary.
            if(_f MATCHES "\\.dSYM$")
                continue()
            endif()
            add_custom_command(TARGET ${TARGET} POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_f}" "$<TARGET_FILE_DIR:${TARGET}>"
            )
        endforeach()
    endif()
endfunction()

# Sentry crash reporting — sentry-native for desktop.  The ENABLE_SENTRY /
# SENTRY_DSN / HAVE_SENTRY* declarations, and the iOS sentry-cocoa download,
# live above the iOS/desktop split because the iOS target consumes them there.
if(ENABLE_SENTRY AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS" AND NOT EMSCRIPTEN)
    FetchContent_Declare(
        sentry
        GIT_REPOSITORY https://github.com/getsentry/sentry-native.git
        GIT_TAG        0.17.7
        GIT_SHALLOW    TRUE
        SYSTEM
        EXCLUDE_FROM_ALL
    )
    set(SENTRY_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    # Use the inproc backend on toolchains where crashpad's vendored
    # mini_chromium / libc++ headers don't compile cleanly:
    #   - MinGW / GCC 15: poor crashpad support upstream.
    #   - Apple / Xcode 26: stricter constexpr rules + <math.h> macro
    #     collisions inside libc++ headers (isnan / isfinite) hit
    #     crashpad TUs that include <format> / <cmath>. Upstream
    #     crashpad has not been updated for these yet.
    # src/common/sentry_nsexception.m depends on the inproc choice on
    # Apple: its on_crash hook does not run under crashpad on macOS, so
    # moving macOS to crashpad loses the NSException name in reports.
    if(MINGW OR APPLE)
        set(SENTRY_BACKEND "inproc" CACHE STRING "" FORCE)
    else()
        set(SENTRY_BACKEND "crashpad" CACHE STRING "" FORCE)
    endif()
    FetchContent_MakeAvailable(sentry)
    if(MSVC AND TARGET sentry)
        # The WinHTTP transport assigns in conditions; LTCG diagnoses C4706.
        target_compile_options(sentry PRIVATE /wd4706)
    endif()

    set(HAVE_SENTRY TRUE)
endif()

if(HAVE_SENTRY)
    message(STATUS "Sentry crash reporting enabled")
else()
    message(STATUS "Sentry crash reporting disabled")
endif()

# libplum — UPnP / NAT-PMP / PCP port mapping for hosted servers
# (bolo_fetch_libplum, defined before the iOS / desktop split).
bolo_fetch_libplum()

# ---------------------------------------------------------------------------
# bolo_static / server_sim_static / server_static — the bulk of the sim
# and the shared server-peer files. Added here so every desktop target
# below can link them. server_sim_static holds server_sim.c + servermessages.c;
# server_static (the dedicated-server runtime) PUBLIC-links it.
# Per-target conditional sources (transport_udp_client, nat_portmap,
# servermain, server_frontend_stubs, server_stubs) stay
# in their respective *_SOURCES lists.
# ---------------------------------------------------------------------------

add_subdirectory(src/bolo)
add_subdirectory(src/server)
add_subdirectory(src/scenario_io)
add_subdirectory(src/scenario)
add_subdirectory(brains)

# server_static and server_sim_static have a circular dependency that
# GNU ld resolves with --start-group/--end-group ($<LINK_GROUP:RESCAN>).
# server_round_log_static sits in the group too: the recorder calls the
# transport and the lifecycle in server_static, and servermain.c calls the
# recorder, so neither order resolves on one pass.
# MSVC's link.exe does multi-pass static-lib resolution natively, and
# Apple's ld doesn't support library groups at all -- both also reject
# $<LINK_GROUP> for the CXX link language, so emit plain library names
# there. Use this variable in target_link_libraries wherever these libs
# are linked together.
if(MSVC OR APPLE)
    set(SERVER_LINK_GROUP server_static server_sim_static server_round_log_static)
    set(SERVER_TEST_LINK_GROUP server_static_test server_sim_static server_round_log_static)
else()
    set(SERVER_LINK_GROUP "$<LINK_GROUP:RESCAN,server_static,server_sim_static,server_round_log_static>")
    set(SERVER_TEST_LINK_GROUP "$<LINK_GROUP:RESCAN,server_static_test,server_sim_static,server_round_log_static>")
endif()
# SERVER_TEST_LINK_GROUP is the same group with the test build of the server
# library (src/server/CMakeLists.txt): the one compiled with
# WB_ENABLE_NETIMPAIR=1, which WinBoloUnitTests links so its loopback harness
# can set the server's clock and count datagrams. Nothing shipped links it.

# ---------------------------------------------------------------------------
# winbolonet_core / winbolonet_server / winbolonet_client — three static
# libs replacing the inline winbolonet/* source lists. Binaries pick the
# subset they need via target_link_libraries.
# ---------------------------------------------------------------------------
add_library(winbolonet_core STATIC
    src/winbolonet/http.c
    src/winbolonet/winbolonetthread.c
    src/winbolonet/winbolonetevents.c
    src/winbolonet/winbolonet_core.c
    src/winbolonet/wbn_bearer.c
    src/winbolonet/wbn_country_cache.c
    src/winbolonet/wbn_prefs_sync.c
    src/winbolonet/wbn_serverlist.c
    src/winbolonet/wbn_map.c
)
target_include_directories(winbolonet_core PRIVATE
    ${cjson_SOURCE_DIR}
    src/third_party/tweetnacl
)
target_link_libraries(winbolonet_core PRIVATE SDL3::SDL3 CURL::libcurl)
bolo_apply_include_rules(winbolonet_core runtime_only)

add_library(winbolonet_server STATIC
    src/winbolonet/winbolonet_server.c
)
target_include_directories(winbolonet_server PRIVATE
    ${cjson_SOURCE_DIR}
)
target_link_libraries(winbolonet_server PRIVATE SDL3::SDL3)
target_compile_definitions(winbolonet_server PRIVATE
    # The "version" field of the server/register post.
    WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
    BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
    BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
    BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION}
)
bolo_apply_include_rules(winbolonet_server runtime_only)

add_library(winbolonet_client STATIC
    src/winbolonet/winbolonet_client.c
    src/winbolonet/wbn_game_search.c
    src/winbolonet/wbn_comments.cpp
    src/winbolonet/wbn_news.cpp
    src/winbolonet/wbn_news_parser.cpp
)
target_include_directories(winbolonet_client PRIVATE
    ${cjson_SOURCE_DIR}
)
target_link_libraries(winbolonet_client PRIVATE SDL3::SDL3)
bolo_apply_include_rules(winbolonet_client runtime_only)

# ---------------------------------------------------------------------------
# WinBolo Client (cross-platform: Windows, Linux, macOS)
# ---------------------------------------------------------------------------

set(CLIENT_SOURCES
    src/bolo/transport_udp_client.c
    src/bolo/nat_portmap.c
    # The host bot capacity of a game this client hosts, as WinBoloDS finds
    # its own: the lobby CPU speed test and the bot brain's answer.
    src/server/server_bot_capacity.c
    # The Bot Host inside the client: bothost_main.c built a second time.
    src/bothost/bothost_embed.c src/bothost/bothost_embed_service.c
    src/bothost/bothost_optout.c
    src/bothost/bothost_rec.c
    # The built-in Bot Host as a child process (bothost_child.h).
    src/bothost_child/bothost_child.c src/bothost_child/bothost_child_client.c
    src/bothost_child/bothost_child_win.c src/bothost_child/bothost_child_posix.c
    src/bothost_child/bothost_child_relay.c
    src/gui/ui_mode.c
    src/gui/visibility_presets.c
    src/gui/scn_panel_prefs.c
    src/gui/sdl3/clientmutex.c src/gui/sdl3/sdl3imgui.cpp src/gui/sdl3/players_panel.cpp src/gui/sdl3/dialogs/imgui_report_player.cpp src/gui/sdl3/imgui_steam_nav.cpp src/gui/sdl3/sdl3imgui_tablet.cpp src/gui/sdl3/luabrainshandler.c src/gui/sdl3/wb_theme.cpp
    # The scenario panel's display list, drawn with ImGui's own 2D calls.
    # Written against ImGui, public/scenario_panel.h and the tile lookup in
    # sprite_positions.c alone, so the log viewer and the wasm target can
    # compile it unchanged when their own slots are wired up.
    src/gui/sdl3/scenario_panel_draw.cpp
    # A scenario's map markers, drawn with the SDL renderer beside the smart
    # ping's. Its colours come out of the drawer above rather than a second
    # copy of the palette.
    src/gui/sdl3/scenario_marker.c
    src/gui/sdl3/cursor.c src/gui/sdl3/flags.c src/gui/sdl3/dns_lookups.c
    src/gui/sdl3/winbolo.c src/gui/sdl3/gamefront.c
    # The System Info window's graphics card figures from the operating
    # system: the reading thread, and each system's own way of asking
    # (each file builds to nothing elsewhere).
    src/gui/sdl3/gpu_usage.c src/gui/sdl3/gpu_usage_win.c
    src/gui/sdl3/gpu_usage_linux.c src/gui/sdl3/gpu_fdinfo.c
    # The Frame rate setting applied to the game's renderer: vsync on or off
    # and the wait between frames. Desktop game only.
    src/gui/sdl3/frame_limit.c
    src/client_frontend/client_frontend_connect.c
    src/client_frontend/client_frontend_tick.c
    src/client_frontend/client_frontend_cpu.c
    src/client_frontend/frame_pacing.c
    src/client_frontend/client_frontend_pause.c
    src/client_frontend/client_frontend_pause_control.c
    src/client_frontend/client_frontend_common.c
    src/client_frontend/client_frontend_sp.c
    # The saved mute list and its application to a game's players.
    src/client_frontend/mute_list.c
    src/client_frontend/mute_session.c
    # The address of WinBolo.net's report form for a player.
    src/client_frontend/report_link.c
    src/gui/sdl3/dialog_backend.c src/gui/sdl3/dialogs/imgui_welcome.cpp src/gui/sdl3/dialogs/imgui_mapchooser.cpp src/gui/sdl3/dialogs/imgui_udpsetup.cpp src/gui/sdl3/dialogs/imgui_gamebrowser.cpp src/gui/sdl3/dialogs/imgui_setname.cpp src/gui/sdl3/dialogs/imgui_trackersetup.cpp src/gui/sdl3/dialogs/imgui_winbolonet.cpp src/gui/sdl3/dialogs/imgui_messagebox.cpp src/gui/sdl3/dialogs/imgui_keycap.cpp src/gui/sdl3/dialogs/imgui_lobby.cpp src/gui/sdl3/dialogs/lobby/lobby_assets.cpp src/gui/sdl3/dialogs/lobby/lobby_chat.cpp src/gui/sdl3/dialogs/lobby/lobby_chat_select.cpp src/gui/sdl3/dialogs/lobby/lobby_settings.cpp src/gui/sdl3/dialogs/lobby/lobby_settings_panel.cpp src/gui/sdl3/dialogs/lobby/lobby_status.cpp src/gui/sdl3/dialogs/lobby/lobby_players.cpp src/gui/sdl3/dialogs/lobby/lobby_map_preview.cpp src/gui/sdl3/dialogs/lobby/lobby_commands.cpp src/gui/sdl3/dialogs/lobby/lobby_recap.cpp src/gui/sdl3/dialogs/lobby/lobby_rating.cpp src/gui/sdl3/dialogs/lobby/lobby_reel.cpp src/gui/sdl3/dialogs/lobby/lobby_clip_gif.cpp src/gui/sdl3/dialogs/clip_gif_capture.cpp src/gui/sdl3/dialogs/clip_gif_gallery.cpp src/gui/sdl3/dialogs/lobby/lobby_chooser.cpp src/gui/sdl3/dialogs/lobby/lobby_scenario_chooser.cpp src/gui/sdl3/dialogs/lobby/lobby_wbn_maps.cpp src/gui/sdl3/dialogs/imgui_settings.cpp src/gui/sdl3/dialogs/imgui_keysetup.cpp src/gui/sdl3/dialogs/imgui_deck_pause.cpp src/gui/sdl3/dialogs/imgui_tutorial_overlay.cpp src/gui/sdl3/dialogs/imgui_keyboard.cpp src/gui/sdl3/dialogs/imgui_quickchat.cpp src/gui/sdl3/dialogs/imgui_controller_prompt.cpp src/gui/sdl3/dialogs/imgui_controller_disconnect.cpp src/gui/sdl3/dialogs/imgui_onboarding.cpp src/gui/sdl3/dialogs/imgui_nav_outline.cpp src/gui/sdl3/dialogs/dialog_quit.cpp src/gui/sdl3/dialogs/imgui_wbn_browser.cpp src/gui/sdl3/dialogs/imgui_news.cpp src/gui/sdl3/dialogs/imgui_about.cpp src/gui/sdl3/dialogs/dialog_footer.cpp src/gui/sdl3/dialogs/imgui_connecting.cpp
    src/gui/sdl3/dialogs/imgui_star_rating.cpp
    src/gui/sdl3/map_preview_popup.cpp
    src/gui/sdl3/lobby_start_list.cpp
    src/gui/sdl3/map_preview_view.cpp
    src/gui/sdl3/map_preview_fetch.cpp
    # The .map files on this machine by md5, which map_preview_fetch.cpp
    # looks in before it asks WinBolo.net.
    src/gui/sdl3/local_map_index.c
    src/gui/sdl3/overview_camera.cpp
    src/gui/sdl3/overview_fog.cpp
    src/gui/sdl3/overview_hud_layout.cpp
    src/gui/sdl3/overview_view.cpp
    src/gui/sdl3/map_stars.cpp
    src/gui/sdl3/wbn_map_source.cpp
    src/gui/sdl3/news_image_cache.cpp
    src/gui/sdl3/news_image_budget.cpp
    # Copies subscribed Workshop items into <prefpath>Workshop. Desktop only:
    # winbolo.c, imgui_steam_nav.cpp and imgui_settings.cpp call it, and the
    # mobile and wasm builds leave those calls out rather than link it.
    src/gui/sdl3/workshop_sync.c
    # The Workshop publish window the skin picker opens. Desktop only for the
    # same reason: imgui_settings.cpp is also compiled for iOS, Android and
    # wasm, and leaves its calls into this out there.
    src/gui/sdl3/dialogs/workshop_publish_modal.cpp
    # The Workshop section of the Settings dialog, which opens that window
    # for mods, scenarios and scenario maps. Desktop only, the same way.
    src/gui/sdl3/dialogs/imgui_settings_workshop.cpp
    # The Settings dialog's Window group (windowed, full screen, or full
    # screen at a chosen resolution) and the kind of full screen set on the
    # game's window. Desktop only: imgui_settings.cpp, sdl3imgui.cpp and
    # gamefront.c leave their calls into these out on iOS, Android and wasm.
    src/gui/sdl3/display_mode.c
    src/gui/sdl3/display_mode_window.c
    src/gui/sdl3/dialogs/imgui_display_mode.cpp
    # Smart-ping pie menu and the markers for pings that have arrived.
    src/gui/sdl3/ping_overlay.cpp
    src/gui/sdl3/ping_icons.c
    src/gui/sdl3/ping_marker.c
    src/gui/sdl3/ring_band.c
    src/gui/sdl3/minimap_render.c
    src/gui/sdl3/bg_game.c src/gui/sdl3/mapview.c src/gui/sdl3/mapview_overlay.c src/gui/sdl3/map_colours.c src/gui/sdl3/map_markers.c src/gui/sdl3/map_terrain.c src/gui/sdl3/sprite_positions.c src/gui/sdl3/tileloader.c src/gui/sdl3/skin_source.c src/gui/sdl3/skin_scene3d.c src/gui/sdl3/skin_preview.c src/gui/sdl3/gfx_settings.c src/gui/sdl3/gfx_prefs.c src/gui/sdl3/sdl3draw.c src/gui/sdl3/newswire_slide.c src/gui/sdl3/sdl3draw_status.c src/gui/sdl3/window_colours.c src/gui/sdl3/tank_label.c src/gui/sdl3/tank_label_live.c src/gui/sdl3/sdl_bmp.c src/gui/sdl3/input.c src/gui/sdl3/input_touch.c src/gui/sdl3/input_joystick.c src/gui/sdl3/input_gamepad.c src/gui/sdl3/glyphs.c src/gui/sdl3/build_cursor.c src/gui/sdl3/input_source.c
    # Real bodies for the spectator_input.h seam: the embedded LogViewer's
    # spectatorRun reads the controller through it for overview pan/zoom. Reads
    # the singleton gamepad input_gamepad.c owns. The standalone LogViewer links
    # spectator_input_stub.c instead.
    src/gui/sdl3/spectator_input.c
    src/gui/sdl3/tutorial_text.c
    src/gui/sdl3/tutorial_tokens.c
    src/gui/sdl3/lang.c src/gui/sdl3/sim_rules_phrase.c
    src/gui/sdl3/sound.c src/gui/sdl3/sound_variants.c
    src/gui/sdl3/sound_mix.c
    src/client_frontend/voice_core.c
    src/client_frontend/voice_client.c
    src/gui/sdl3/voice.c
    src/gui/sdl3/voice_settings.c
    src/mapeditor/mapeditor.c src/mapeditor/mapeditor_imgui.cpp src/mapeditor/mapgen_imgui.cpp src/mapeditor/mapeditor_undo.c src/mapeditor/mapeditor_validate.c src/mapeditor/mapeditor_symmetry.c src/mapeditor/mapeditor_text.c src/mapeditor/mapeditor_fonts.c src/mapeditor/mapeditor_stats.c src/mapeditor/mapeditor_image.c src/mapeditor/mapeditor_stamp.c src/mapeditor/mapeditor_export.c
    # The scenario panel: the script buffer and the file handling in C, the
    # manifest its metadata, lobby and rules forms edit, the container that
    # manifest is read from and written back to, the panel that draws all four
    # views, and the vendored text editor widget the script view draws with.
    # LanguageDefinitions.cpp is where that widget keeps its Lua highlighting.
    src/mapeditor/mapeditor_scenario.c src/mapeditor/mapeditor_scenario_form.c src/mapeditor/mapeditor_scenario_check.c src/mapeditor/mapeditor_scenario_pack.c src/mapeditor/mapeditor_scenario_imgui.cpp
    src/mapeditor/mapeditor_scenario_fndesc.c
    src/mapeditor/mapeditor_scenario_fnscan.c
    src/third_party/ImGuiColorTextEdit/TextEditor.cpp
    src/third_party/ImGuiColorTextEdit/LanguageDefinitions.cpp
    # Embedded editor's "Open from WinBolo.net" dialog — client only, it
    # sits on the chooser + wbn_map_source stack the standalone MapEditor
    # doesn't link (see MAPEDITOR_WBN_OPEN below).
    src/mapeditor/mapeditor_wbn_open.cpp
    src/third_party/stb/stb_image_write_impl.c
    # GIF encoder for the recap's clip export. Client only — no other target
    # exports clips.
    src/third_party/msf_gif/msf_gif_impl.c
    # The clip GIF's length rules and the GIF gallery's metadata files
    # (tested by test_clip_gif_core.c), and the gallery's clipboard copy.
    src/gui/sdl3/dialogs/clip_gif_core.c
    src/gui/sdl3/dialogs/clip_gif_clipboard.c
    src/third_party/tweetnacl/tweetnacl.c
)


# BSD headers (compiled as .c but really just declarations)
file(GLOB BSD_SOURCES src/bsd/*.c)
list(APPEND CLIENT_SOURCES ${BSD_SOURCES})

# common/ utilities
file(GLOB COMMON_SOURCES src/common/*.c)
list(APPEND CLIENT_SOURCES ${COMMON_SOURCES})
if(NOT WIN32)
    list(FILTER CLIENT_SOURCES EXCLUDE REGEX ".*common/util\\.c$")
endif()

# Logviewer library sources (embedded in WinBolo, excludes standalone main.c)
set(LOGVIEWER_LIB_SOURCES
    src/logviewer/logviewer.c
    # The viewer's state as the classic view (game_view.c) reads it.
    src/logviewer/lv_game_view_access.c
    src/logviewer/lv_embed.c
    # The scenario panels over the reel's picture, and the playhead reads
    # the Scenario Panel window shares with them (lv_scn_overlay.h).
    src/logviewer/lv_scn_overlay.cpp
    # The map beside the sidebars and the first view of a log, which
    # logviewer.c shares with the web viewer (src/logviewer/wasm).
    src/logviewer/lv_host_dock.c
    # Alt+Enter in the viewer while it has the game's window: asks the game
    # for full screen. Client only; the standalone's body is in main.c.
    src/logviewer/lv_fullscreen_game.c
    src/logviewer/screen.c
    src/logviewer/draw.c
    src/logviewer/sound.c
    src/logviewer/players.c
    # Logviewer-world spectator seed orchestration (lv_specSeedLoad /
    # lv_specRecordPump): translates captured ring keyframe/forward records
    # into the decoder. Includes spectator_replay.h, now a dep-free public
    # seam, so it builds into the client like any other decode TU.
    src/logviewer/spec_seed_load.c
    # The spectator seed and record routing spectatorRun shares with the
    # embedded spectator.
    src/logviewer/lv_spec_feed.c
    src/logviewer/blocks.c
    src/logviewer/lv_attribution.c
    src/logviewer/lv_stats.c
    src/logviewer/shells.c
    src/logviewer/snapshot.c
    src/logviewer/allience.c
    src/logviewer/pillbox.c
    src/logviewer/bases.c
    src/logviewer/bolo_map.c
    src/logviewer/starts.c
    src/logviewer/sounddist.c
    src/logviewer/clientmutex.c
    src/logviewer/dns.c
    src/logviewer/util.c
    src/logviewer/global.c
    src/logviewer/labels.c
    src/logviewer/messages.c
    src/logviewer/game_settings_blob.c
    # The map File > Open map at this time in single player writes
    # (logviewer.c calls it).
    src/logviewer/lv_spmap.c
    src/logviewer/lv_event_list.c
    src/logviewer/imgui/imgui_context.cpp
    src/logviewer/imgui/imgui_main_menu.cpp
    src/logviewer/imgui/imgui_controls.cpp
    src/logviewer/imgui/imgui_game_info.cpp
    src/logviewer/imgui/imgui_events.cpp
    src/logviewer/imgui/imgui_event_overlay.cpp
    src/logviewer/imgui/imgui_item_info.cpp
    src/logviewer/imgui/imgui_dialogs.cpp
    src/logviewer/imgui/imgui_game_viewport.cpp
    src/logviewer/imgui/imgui_scenario_panel.cpp
    src/logviewer/imgui/imgui_dock.cpp
    src/logviewer/imgui/imgui_hud.cpp
    src/logviewer/imgui/imgui_overview.cpp
    src/logviewer/imgui/imgui_tank.cpp
    src/logviewer/imgui/imgui_chat.cpp
    src/logviewer/imgui/imgui_bothosts.cpp
    src/logviewer/imgui/imgui_lv_icons.cpp
    src/logviewer/imgui/imgui_game_view.cpp
    src/logviewer/imgui/imgui_comments.cpp
    src/logviewer/imgui/imgui_logviewer_menu.cpp
    # Action > Recording Mode and Windows > Clips. The GIF code and the gallery
    # it uses are in CLIENT_SOURCES already.
    src/logviewer/imgui/imgui_clip_gif.cpp
    src/logviewer/platform/platform_config.c
    src/logviewer/platform/platform_dialogs.c
    # The game view (the grave key in Watch a Log). It draws through the
    # client's own mapview.c and reaches the viewer's state through extern
    # declarations, so it includes no viewer header that clashes with the
    # game's. The iOS, Android and web clients link game_view_stubs.c instead.
    src/logviewer/game_view.c
    # draw.c's way to the client's sprite drawers in mapview.c, which draw.c
    # cannot include; on the game's side of the header line, as game_view.c is.
    src/logviewer/lv_mapdraw.c
)
list(APPEND CLIENT_SOURCES ${LOGVIEWER_LIB_SOURCES})

add_executable(WinBolo ${CLIENT_SOURCES})
# Bot-name pool JSON loader (cJSON). The core pool table + wire codec live
# in lobby_bot_pools.c inside bolo_static (no cJSON); only this file-loading
# helper, linked into the binaries that read a pool file, pulls in cJSON.
target_sources(WinBolo PRIVATE src/bolo/lobby_bot_pools_json.c)
target_compile_definitions(WinBolo PRIVATE
    HAVE_SCREEN_C=1
    # Gates the embedded map editor's File > Open from WinBolo.net entry in
    # the mapeditor TUs shared with the standalone MapEditor target.
    MAPEDITOR_WBN_OPEN=1
    WINBOLO_VERSION="${WINBOLO_VERSION}"
    WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
    BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
    BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
    BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION}
)

# macOS trackpad pinch-to-zoom support
if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    target_sources(WinBolo PRIVATE src/gui/sdl3/macos_pinch.m)
    target_sources(WinBolo PRIVATE src/gui/sdl3/platform/mac_menubar.mm)
    # Embedded Log Viewer reuses WinBolo's window — the LogViewer NSMenu
    # shim is linked in so gamefront.c can swap menu bars on entry/exit.
    target_sources(WinBolo PRIVATE src/logviewer/platform/mac_menubar.mm)
    # Same story for the embedded Map Editor entry from the welcome
    # screen — the editor swaps WinBolo's menu out and restores it on
    # exit via its own NSMenu shim.
    target_sources(WinBolo PRIVATE src/mapeditor/platform/mac_menubar.mm)
    target_link_libraries(WinBolo PRIVATE "-framework AppKit")
endif()

# macOS app bundle with icon
if(APPLE)
    set(WINBOLO_ICON "${CMAKE_SOURCE_DIR}/data/icons/winbolo.icns")
    if(EXISTS "${WINBOLO_ICON}")
        target_sources(WinBolo PRIVATE "${WINBOLO_ICON}")
        set_source_files_properties("${WINBOLO_ICON}" PROPERTIES
            MACOSX_PACKAGE_LOCATION "Resources")
        set_target_properties(WinBolo PROPERTIES
            MACOSX_BUNDLE TRUE
            MACOSX_BUNDLE_ICON_FILE "winbolo.icns"
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/src/gui/sdl3/platform/Info.plist.in"
            MACOSX_BUNDLE_GUI_IDENTIFIER "com.winbolo.macos"
            MACOSX_BUNDLE_BUNDLE_NAME "WinBolo")
    endif()
endif()

# Address Sanitizer — enable to diagnose heap corruption
if(MSVC AND ENABLE_ASAN)
    target_compile_options(WinBolo PRIVATE /fsanitize=address)
    target_link_options(WinBolo PRIVATE /fsanitize=address)
endif()

target_include_directories(WinBolo PRIVATE
    src/gui/sdl3
    src/gui/sdl3/dialogs
    src/gui
    src/server
    src/mapeditor
    src
    src/client_frontend
    src/logviewer
    src/logviewer/imgui
    src/logviewer/platform
    ${cjson_SOURCE_DIR}
    src/third_party/tweetnacl
    src/third_party/imgui_markdown
    # TextEditor.h for the map editor's scenario script pane.
    src/third_party/ImGuiColorTextEdit
)
bolo_apply_include_rules(WinBolo gui)
# bg_game.c: dev-mode lobby-background animation that assigns bot
# teams directly because the background loop has no ClientSim per
# bot. The write goes through a privatised setter; the clean
# endpoint is moving bot team-assignment into serverSimCreateBot,
# at which point the grant deletes.
bolo_grant_internal_source_access(WinBolo
    src/bolo/transport_udp_client.c
    src/bothost/bothost_embed.c
    src/bothost/bothost_rec.c
    src/gui/sdl3/bg_game.c
    src/mapeditor/mapeditor.c
    src/mapeditor/mapeditor_export.c
    src/mapeditor/mapeditor_validate.c)
target_include_directories(WinBolo PRIVATE src/bothost)
if(WINBOLO_BOTHOST_OFFICIAL_ONLY)
    target_compile_definitions(WinBolo PRIVATE
        WINBOLO_BOTHOST_OFFICIAL_ONLY=1)
    winbolo_use_brain_shipped_table(WinBolo)
endif()
if(WINBOLO_BOTHOST_ALLOW_FULL_MAP)
    target_compile_definitions(WinBolo PRIVATE
        WINBOLO_BOTHOST_ALLOW_FULL_MAP=1)
endif()
if(WINBOLO_HIDE_CLIENT_BOT_HOST_MSG)
    target_compile_definitions(WinBolo PRIVATE
        WINBOLO_HIDE_CLIENT_BOT_HOST_MSG=1)
endif()
if(WINBOLO_HIDE_LOBBY_BOT_HOSTS)
    target_compile_definitions(WinBolo PRIVATE
        WINBOLO_HIDE_LOBBY_BOT_HOSTS=1)
endif()

if(WIN32)
    target_sources(WinBolo PRIVATE
        src/res/winbolo.rc
    )
    set_target_properties(WinBolo PROPERTIES WIN32_EXECUTABLE TRUE)
    # pdh: the GPU Engine performance counters, and dxgi: the video memory
    # query, both for the System Info window's graphics card rows.
    # userenv: bothost_child_win.c (the AppContainer profile calls).
    target_link_libraries(WinBolo PRIVATE ws2_32 winmm user32 comctl32 dbghelp
                          pdh dxgi userenv)
    target_compile_options(WinBolo PRIVATE -fcommon)
    if(MSVC)
        target_link_options(WinBolo PRIVATE "/SUBSYSTEM:WINDOWS,10.0" "/MANIFEST:NO")
        # Suppress warnings in third-party sources that MSVC treats as errors
        set_source_files_properties(src/third_party/tweetnacl/tweetnacl.c
            PROPERTIES COMPILE_FLAGS "/wd4132 /wd4146 /wd4018 /wd4295")
        # The text editor widget counts in int and measures in size_t, so it
        # trips the conversion and signed/unsigned warnings throughout.
        set_source_files_properties(src/third_party/ImGuiColorTextEdit/TextEditor.cpp
            src/third_party/ImGuiColorTextEdit/LanguageDefinitions.cpp
            PROPERTIES COMPILE_FLAGS "/wd4018 /wd4244 /wd4245 /wd4267 /wd4389")
        # Suppress C4505 (unreferenced static function) in mapgen_imgui.cpp
        set_source_files_properties(src/mapeditor/mapgen_imgui.cpp
            PROPERTIES COMPILE_FLAGS "/wd4505")
    endif()
else()
    target_link_libraries(WinBolo PRIVATE ${MATH_LIB} pthread)
    target_compile_options(WinBolo PRIVATE -fcommon)
endif()


# IP-to-country geolocation (optional)
if(TARGET maxminddb)
    target_link_libraries(WinBolo PRIVATE maxminddb)
    target_compile_definitions(WinBolo PRIVATE HAVE_MAXMINDDB=1)
endif()

target_link_libraries(WinBolo PRIVATE
    SDL3::SDL3 SDL3_ttf::SDL3_ttf imgui_backends minizip lua_static CURL::libcurl
    nanosvg stb_image utf8proc cjson)

# The CPU speed test runs in the background when a game lobby first opens
# for each new version, and its stored result gives Brain.capacity its
# machine facts. WINBOLO_CPU_SPEED_TEST turns that code on in the lobby
# sources, which the Android, web and iOS targets also build without it.
target_link_libraries(WinBolo PRIVATE cpu_speed_test)
target_compile_definitions(WinBolo PRIVATE WINBOLO_CPU_SPEED_TEST=1)

# Voice capture/playback (src/gui/sdl3/voice.c + src/client_frontend/voice_core.c).
# WINBOLO_VOICE gates the settings-dialog controls, which also compile into
# targets that do not build the voice sources.
target_link_libraries(WinBolo PRIVATE Opus::opus)
target_compile_definitions(WinBolo PRIVATE WINBOLO_VOICE=1)

# Acoustic echo cancellation of remote voice out of the microphone
# (src/client_frontend/voice_aec.c).  This target only: the browser build uses
# getUserMedia's own canceller and never sees SpeexDSP, and the iOS target
# sets the same three lines in its own block.
target_sources(WinBolo PRIVATE src/client_frontend/voice_aec.c)
target_link_libraries(WinBolo PRIVATE speexdsp)
target_compile_definitions(WinBolo PRIVATE WINBOLO_VOICE_AEC=1)

# The capture-chain recorder (WB_VOICEDEBUG above). This target only: it is
# called from voice_client.c and winbolo.c, and the iOS target never defines
# WB_VOICEDEBUG.
if(WB_VOICEDEBUG)
    target_sources(WinBolo PRIVATE src/client_frontend/voice_debug.c)
endif()

# libplum NAT port mapping (optional)
if(HAVE_LIBPLUM)
    target_compile_definitions(WinBolo PRIVATE BOLO_PORTMAP)
    target_link_libraries(WinBolo PRIVATE LibPlum::LibPlum)
endif()

# bolo_static contains ml_brain.c unconditionally; when HAVE_ONNXRUNTIME
# is set the lib was compiled with the real path and PUBLIC-links
# onnxruntime, so consumers inherit the link without repeating it.
target_link_libraries(WinBolo PRIVATE
    bolo_static
    # Ahead of the server group: scenario_static calls the funnel and the
    # round-start registration, which the group provides.
    scenario_static
    ${SERVER_LINK_GROUP}
    bot_brains_static
    winbolonet_core
    winbolonet_server
    winbolonet_client)

# Sentry crash reporting (always compile — stubs when HAVE_SENTRY is off)
target_sources(WinBolo PRIVATE src/common/sentry_integration.c)
if(HAVE_SENTRY)
    target_compile_definitions(WinBolo PRIVATE HAVE_SENTRY=1)
    if(SENTRY_DSN)
        target_compile_definitions(WinBolo PRIVATE SENTRY_DSN="${SENTRY_DSN}")
    endif()
    target_link_libraries(WinBolo PRIVATE sentry::sentry)
    if(APPLE AND SENTRY_BACKEND STREQUAL "inproc")
        # Names uncaught NSExceptions in the crash event. Needs on_crash,
        # which sentry-native only runs for the inproc backend on macOS.
        target_sources(WinBolo PRIVATE src/common/sentry_nsexception.m)
        target_compile_definitions(WinBolo PRIVATE HAVE_SENTRY_NSEXCEPTION=1)
        target_link_libraries(WinBolo PRIVATE "-framework Foundation")
    endif()
endif()

# Steamworks SDK integration (optional)
set(STEAMWORKS_SDK_DIR "${CMAKE_SOURCE_DIR}/third_party/steamworks")
if(EXISTS "${STEAMWORKS_SDK_DIR}/public/steam/steam_api.h")
    if(APPLE)
        set(STEAM_RUNTIME_LIB "${STEAMWORKS_SDK_DIR}/redistributable_bin/osx/libsteam_api.dylib")
    elseif(WIN32)
        set(STEAM_RUNTIME_LIB "${STEAMWORKS_SDK_DIR}/redistributable_bin/win64/steam_api64.dll")
    else()
        set(STEAM_RUNTIME_LIB "${STEAMWORKS_SDK_DIR}/redistributable_bin/linux64/libsteam_api.so")
    endif()
    add_library(steam_api SHARED IMPORTED)
    set_target_properties(steam_api PROPERTIES
        IMPORTED_LOCATION "${STEAM_RUNTIME_LIB}"
        IMPORTED_IMPLIB "${STEAMWORKS_SDK_DIR}/redistributable_bin/win64/steam_api64.lib"
        INTERFACE_INCLUDE_DIRECTORIES "${STEAMWORKS_SDK_DIR}/public"
    )
    target_sources(WinBolo PRIVATE src/steam/steam_wrapper.cpp)
    target_compile_definitions(WinBolo PRIVATE HAVE_STEAM=1)
    target_link_libraries(WinBolo PRIVATE steam_api)
    message(STATUS "Steamworks SDK found — Steam integration enabled")
else()
    target_sources(WinBolo PRIVATE src/steam/steam_wrapper_stub.c)
    message(STATUS "Steamworks SDK not found — Steam integration disabled (stubs)")
endif()

# Copy data assets and brain scripts to the correct location.
# On macOS bundles, SDL_GetBasePath() returns Contents/Resources/, so assets go there.
# On Windows/Linux, they go next to the executable.
if(APPLE)
    set(WINBOLO_DATA_DIR "$<TARGET_FILE_DIR:WinBolo>/../Resources")
else()
    set(WINBOLO_DATA_DIR "$<TARGET_FILE_DIR:WinBolo>")
endif()

add_custom_command(TARGET WinBolo POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/data" "${WINBOLO_DATA_DIR}/data"
    COMMENT "Copying WinBolo data files to output directory"
)

# Ship the top-level docs (Third Party Notices, Authors) inside data/
# so the About box can find them via SDL_GetBasePath()/data/. The licence
# and its additional permissions go with them: the GPL requires every copy
# of the program to carry a copy of the licence, and on macOS data/ is inside
# the .app bundle, so the bundle carries its own.
add_custom_command(TARGET WinBolo POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
        "${WINBOLO_DATA_DIR}/data/THIRD_PARTY_NOTICES.md"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/AUTHORS.md"
        "${WINBOLO_DATA_DIR}/data/AUTHORS.md"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/LICENSE"
        "${WINBOLO_DATA_DIR}/data/LICENSE"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/LICENSE-EXCEPTION.md"
        "${WINBOLO_DATA_DIR}/data/LICENSE-EXCEPTION.md"
    COMMENT "Copying About-box markdown docs and the licence to data/"
)

winbolo_copy_brains(WinBolo "${WINBOLO_DATA_DIR}/Brains")

# Steam Input action manifest + per-controller binding files — Steam reads
# them from <install dir>/controller_config/ at runtime. Copy the whole
# directory so the per-controller .vdf files ship too (matches the dist
# target). Production also uploads to Steamworks; this local copy is the
# dev path.
add_custom_command(TARGET WinBolo POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/controller_config"
        "${WINBOLO_DATA_DIR}/controller_config"
    COMMENT "Copying Steam Input controller_config/ to output directory"
)

# Tutorial glyph atlases (Xelu CC0 packs).  Loaded on demand by
# glyphs.c relative to data/controller/<set>/.  Without this copy the
# tutorial dialogs would render every action token as a procedural
# keycap fallback.
add_custom_command(TARGET WinBolo POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/data/controller"
        "${WINBOLO_DATA_DIR}/data/controller"
    COMMENT "Copying controller glyph atlases to data/controller/"
)

# Copy shared libraries next to WinBolo executable (all platforms).
# FetchContent-built libs (SDL3, SDL3_ttf) are not picked up by TARGET_RUNTIME_DLLS.
add_custom_command(TARGET WinBolo POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:SDL3::SDL3>"         "$<TARGET_FILE_DIR:WinBolo>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:SDL3_ttf::SDL3_ttf>" "$<TARGET_FILE_DIR:WinBolo>"
    COMMENT "Copying SDL3 shared libraries to WinBolo output directory"
)
# Copy ONNX Runtime shared library if using FetchContent prebuilt
winbolo_stage_onnxruntime(WinBolo)
if(HAVE_ONNXRUNTIME AND DEFINED ONNXRUNTIME_NOTICES)
    # Its third-party notices go into data/ beside THIRD_PARTY_NOTICES.md,
    # which points to them.
    add_custom_command(TARGET WinBolo POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ONNXRUNTIME_NOTICES}"
            "${WINBOLO_DATA_DIR}/data/THIRD_PARTY_NOTICES-onnxruntime.txt"
        COMMENT "Copying ONNX Runtime third-party notices to data/"
    )
endif()
# Copy crashpad_handler next to WinBolo executable
if(HAVE_SENTRY AND TARGET crashpad_handler)
    add_custom_command(TARGET WinBolo POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:crashpad_handler>" "$<TARGET_FILE_DIR:WinBolo>"
        COMMENT "Copying crashpad_handler to WinBolo output directory"
    )
endif()
# Copy Steam runtime library and steam_appid.txt next to executable
if(EXISTS "${STEAMWORKS_SDK_DIR}/public/steam/steam_api.h")
    if(WIN32)
        add_custom_command(TARGET WinBolo POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${STEAMWORKS_SDK_DIR}/redistributable_bin/win64/steam_api64.dll"
                "$<TARGET_FILE_DIR:WinBolo>"
            COMMENT "Copying steam_api64.dll to WinBolo output directory"
        )
    elseif(APPLE)
        add_custom_command(TARGET WinBolo POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${STEAMWORKS_SDK_DIR}/redistributable_bin/osx/libsteam_api.dylib"
                "$<TARGET_FILE_DIR:WinBolo>"
            COMMENT "Copying libsteam_api.dylib to WinBolo bundle"
        )
    else()
        add_custom_command(TARGET WinBolo POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${STEAMWORKS_SDK_DIR}/redistributable_bin/linux64/libsteam_api.so"
                "$<TARGET_FILE_DIR:WinBolo>"
            COMMENT "Copying libsteam_api.so to WinBolo output directory"
        )
    endif()
    # On macOS, $<TARGET_FILE_DIR:WinBolo> is WinBolo.app/Contents/MacOS, so
    # copying steam_appid.txt there embeds it inside the signed bundle — it then
    # has to be stripped before signing/notarizing. Skip it on Apple; Steam
    # supplies the App ID via env when it launches the game. For local Mac dev
    # testing, drop a steam_appid.txt into the cwd by hand.
    if(NOT APPLE)
        add_custom_command(TARGET WinBolo POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${CMAKE_SOURCE_DIR}/steam_appid.txt"
                "$<TARGET_FILE_DIR:WinBolo>"
            COMMENT "Copying steam_appid.txt to WinBolo output directory"
        )
    endif()
endif()
# On Windows, also copy vcpkg / imported DLLs (curl, zlib, etc.)
if(WIN32 AND CMAKE_VERSION VERSION_GREATER_EQUAL "3.21")
    add_custom_command(TARGET WinBolo POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:WinBolo> "$<TARGET_FILE_DIR:WinBolo>"
        COMMAND_EXPAND_LISTS
        COMMENT "Copying runtime DLLs to WinBolo output directory"
    )
endif()
# MinGW: copy runtime DLLs (libwinpthread, libgcc, libstdc++) next to executables
if(MINGW)
    get_filename_component(_MINGW_BIN_DIR "${CMAKE_C_COMPILER}" DIRECTORY)
    foreach(_dll libwinpthread-1.dll libgcc_s_seh-1.dll libstdc++-6.dll)
        if(EXISTS "${_MINGW_BIN_DIR}/${_dll}")
            add_custom_command(TARGET WinBolo POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_if_different "${_MINGW_BIN_DIR}/${_dll}" "$<TARGET_FILE_DIR:WinBolo>"
                COMMENT "Copying ${_dll} to WinBolo output directory"
            )
        endif()
    endforeach()
endif()

# ---------------------------------------------------------------------------
# WinBoloDS Server (cross-platform: Windows, Linux, macOS)
# ---------------------------------------------------------------------------

set(SERVER_SOURCES
    src/bolo/transport_udp_client.c
    src/bolo/nat_portmap.c
    src/server/servermain.c
    # The -mod flags and -setting off the command line. Public headers
    # only, so it takes no grant below; the unit tests compile it too.
    src/server/server_args.c
    # The host bot capacity: -botcapacity, or the lobby CPU speed test.
    src/server/server_bot_capacity.c
    src/server/server_frontend_stubs.c
    src/gui/sdl3/luabrainshandler.c
    src/headless/cmd_stdin.c
    src/third_party/tweetnacl/tweetnacl.c
    # The server's bots in a sandboxed child Bot Host (ds_bot_child.h).
    src/server/ds_bot_child.c
    src/bothost_child/bothost_child.c src/bothost_child/bothost_child_client.c
    src/bothost_child/bothost_child_win.c src/bothost_child/bothost_child_posix.c
    src/bothost_child/bothost_child_relay.c
)


add_executable(WinBoloDS ${SERVER_SOURCES})
target_sources(WinBoloDS PRIVATE src/steam/steam_wrapper_stub.c
    src/bolo/lobby_bot_pools_json.c)
target_compile_definitions(WinBoloDS PRIVATE
    WINBOLO_VERSION="${WINBOLO_VERSION}"
    WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
    BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
    BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
    BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION}
)

target_include_directories(WinBoloDS PRIVATE
    src/gui/sdl3
    src/gui
    src/server
    src/mapeditor
    ${cjson_SOURCE_DIR}
    src/third_party/tweetnacl
)
bolo_apply_include_rules(WinBoloDS runtime_only)
bolo_grant_internal_source_access(WinBoloDS
    src/bolo/transport_udp_client.c
    src/server/servermain.c
    src/server/server_frontend_stubs.c
    src/server/ds_bot_child.c)
if(WINBOLO_BOTHOST_ALLOW_FULL_MAP)
    # The child's hello says the same (botHostChildBuildFullMap).
    target_compile_definitions(WinBoloDS PRIVATE
        WINBOLO_BOTHOST_ALLOW_FULL_MAP=1)
endif()

if(WIN32)
    target_sources(WinBoloDS PRIVATE
        src/gui/sdl3/lang.c
        src/res/winbolods.rc
    )
    # userenv: bothost_child_win.c (the AppContainer profile calls).
    target_link_libraries(WinBoloDS PRIVATE ws2_32 winmm shell32 userenv)
    target_compile_options(WinBoloDS PRIVATE -fcommon)
    if(MSVC)
        target_link_options(WinBoloDS PRIVATE "/SUBSYSTEM:CONSOLE,10.0")
    endif()
else()
    target_sources(WinBoloDS PRIVATE
        src/gui/sdl3/lang.c
    )
    target_link_libraries(WinBoloDS PRIVATE ${MATH_LIB} pthread)
    target_compile_options(WinBoloDS PRIVATE -fcommon)
endif()

if(TARGET maxminddb)
    target_link_libraries(WinBoloDS PRIVATE maxminddb)
    target_compile_definitions(WinBoloDS PRIVATE HAVE_MAXMINDDB=1)
endif()

target_link_libraries(WinBoloDS PRIVATE
    bolo_static
    # Ahead of the server group: scenario_static calls the funnel and the
    # round-start registration, which the group provides.
    scenario_static
    ${SERVER_LINK_GROUP}
    bot_brains_static
    winbolonet_core
    winbolonet_server
    winbolonet_client)
target_link_libraries(WinBoloDS PRIVATE minizip SDL3::SDL3 CURL::libcurl lua_static cjson utf8proc cpu_speed_test)

# libplum NAT port mapping (optional). nat_portmap.c stays per-target
# so its #ifdef BOLO_PORTMAP block compiles against this binary's view.
if(HAVE_LIBPLUM)
    target_compile_definitions(WinBoloDS PRIVATE BOLO_PORTMAP)
    target_link_libraries(WinBoloDS PRIVATE LibPlum::LibPlum)
endif()

# Sentry crash reporting (always compile — stubs when HAVE_SENTRY is off)
target_sources(WinBoloDS PRIVATE src/common/sentry_integration.c)
target_sources(WinBoloDS PRIVATE src/common/wb_log.c)
target_sources(WinBoloDS PRIVATE src/common/md5.c)
target_sources(WinBoloDS PRIVATE src/common/mp_diag_log.c)
target_sources(WinBoloDS PRIVATE src/common/prefs_doc.c)
target_sources(WinBoloDS PRIVATE src/common/prefs.c)
if(HAVE_SENTRY)
    target_compile_definitions(WinBoloDS PRIVATE HAVE_SENTRY=1)
    if(SENTRY_DSN)
        target_compile_definitions(WinBoloDS PRIVATE SENTRY_DSN="${SENTRY_DSN}")
    endif()
    target_link_libraries(WinBoloDS PRIVATE sentry::sentry)
    if(APPLE AND SENTRY_BACKEND STREQUAL "inproc")
        # Names uncaught NSExceptions in the crash event. Needs on_crash,
        # which sentry-native only runs for the inproc backend on macOS.
        target_sources(WinBoloDS PRIVATE src/common/sentry_nsexception.m)
        target_compile_definitions(WinBoloDS PRIVATE HAVE_SENTRY_NSEXCEPTION=1)
        target_link_libraries(WinBoloDS PRIVATE "-framework Foundation")
    endif()
endif()

# Copy the GeoIP database beside WinBoloDS (the server looks up each joining
# player's country) and beside WinBolo (the game browser looks up each LAN
# game it finds).
#
# This is a target of its own that both programs depend on, not a POST_BUILD
# step, because a POST_BUILD step only runs when its program relinks: a
# database downloaded after the programs were built would never be copied.
# A custom target runs on every build, and the copy does nothing when the
# file beside the program is already the same.
#
# The destinations are written out instead of using $<TARGET_FILE_DIR:...>,
# which would make this target depend on the programs that depend on it.
# Both programs are put in CMAKE_BINARY_DIR by set_flat_output below.
if(DEFINED WINBOLO_GEOIP_DB)
    set(_geoip_copy_cmds
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${WINBOLO_GEOIP_DB}"
            "-DDEST_DIR=${CMAKE_BINARY_DIR}/data"
            -P "${CMAKE_SOURCE_DIR}/cmake/copy_geoip.cmake")
    if(APPLE)
        # WinBolo.app reads its data from Contents/Resources.
        list(APPEND _geoip_copy_cmds
            COMMAND ${CMAKE_COMMAND}
                "-DSOURCE=${WINBOLO_GEOIP_DB}"
                "-DDEST_DIR=${CMAKE_BINARY_DIR}/WinBolo.app/Contents/Resources/data"
                -P "${CMAKE_SOURCE_DIR}/cmake/copy_geoip.cmake")
    endif()
    add_custom_target(winbolo_geoip_copy
        ${_geoip_copy_cmds}
        COMMENT "Copying the GeoIP database beside WinBolo and WinBoloDS"
        VERBATIM
    )
    add_dependencies(WinBolo winbolo_geoip_copy)
    add_dependencies(WinBoloDS winbolo_geoip_copy)
endif()

# Copy shared libraries next to WinBoloDS (all platforms)
add_custom_command(TARGET WinBoloDS POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:WinBoloDS>"
    COMMENT "Copying SDL3 shared library to WinBoloDS output directory"
)

# bolo_static PUBLIC-links onnxruntime, so WinBoloDS inherits the dylib
# dependency; without the copy, launching it fails at dyld load time with
# "Library not loaded: @rpath/libonnxruntime.*.dylib".
winbolo_stage_onnxruntime(WinBoloDS)

add_custom_command(TARGET WinBoloDS POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/data/lang" "$<TARGET_FILE_DIR:WinBoloDS>/data/lang"
    COMMENT "Copying WinBoloDS lang files to output directory"
)
# Default bot naming pools so a -bots server names its bots from the
# shipped themes without needing -botnames. (-botnames overrides this.)
add_custom_command(TARGET WinBoloDS POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/data/bot_names.json"
        "$<TARGET_FILE_DIR:WinBoloDS>/data/bot_names.json"
    COMMENT "Copying WinBoloDS default bot_names.json to output directory"
)
if(WIN32 AND CMAKE_VERSION VERSION_GREATER_EQUAL "3.21")
    add_custom_command(TARGET WinBoloDS POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:WinBoloDS> "$<TARGET_FILE_DIR:WinBoloDS>"
        COMMAND_EXPAND_LISTS
        COMMENT "Copying runtime DLLs to WinBoloDS output directory"
    )
endif()

# Copy crashpad_handler next to WinBoloDS executable
if(HAVE_SENTRY AND TARGET crashpad_handler)
    add_custom_command(TARGET WinBoloDS POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:crashpad_handler>" "$<TARGET_FILE_DIR:WinBoloDS>"
        COMMENT "Copying crashpad_handler to WinBoloDS output directory"
    )
endif()
# Copy Lua brain scripts to output Brains/ directory (server)
winbolo_copy_brains(WinBoloDS "$<TARGET_FILE_DIR:WinBoloDS>/Brains")

# ---------------------------------------------------------------------------
# LogViewer (cross-platform: Windows, Linux, macOS)
# ---------------------------------------------------------------------------

file(GLOB LOGVIEWER_SOURCES src/logviewer/*.c src/common/*.c)
# frame_fallback.c in src/common uses the refresh-rate rules in frame_pacing.c.
list(APPEND LOGVIEWER_SOURCES src/client_frontend/frame_pacing.c)
if(NOT WIN32)
    list(FILTER LOGVIEWER_SOURCES EXCLUDE REGEX ".*common/util\\.c$")
endif()
# bolo_shim.c and game_view.c are added explicitly via LOGVIEWER_IMGUI_SOURCES
# (Phases B and D). They include bolo headers directly and would conflict
# with logviewer/backend.h if pulled into a TU that also sees logviewer types.
list(FILTER LOGVIEWER_SOURCES EXCLUDE REGEX ".*logviewer/bolo_shim\\.c$")
list(FILTER LOGVIEWER_SOURCES EXCLUDE REGEX ".*logviewer/game_view\\.c$")
# lv_mapdraw.c is on the game's side of the header line, as game_view.c is,
# and is added by name beside it.
list(FILTER LOGVIEWER_SOURCES EXCLUDE REGEX ".*logviewer/lv_mapdraw\\.c$")
# game_view_stubs.c is the embedded-only stub set; standalone uses the
# real game_view.c via LOGVIEWER_IMGUI_SOURCES — drop the stubs from the
# glob so the standalone link doesn't see duplicate symbols.
list(FILTER LOGVIEWER_SOURCES EXCLUDE REGEX ".*logviewer/game_view_stubs\\.c$")
# lv_fullscreen_game.c is client-only: it calls the game's full screen
# command. The standalone has no game; its body of the function is in main.c.
list(FILTER LOGVIEWER_SOURCES EXCLUDE REGEX ".*logviewer/lv_fullscreen_game\\.c$")
# lv_summary.c is wbvsummary's (src/tools/wbvsummary/wbvsummary.cmake): the
# viewer calls none of it, and it needs the SHA-256 source the viewer does
# not compile, so with it in the glob the viewer does not link.
list(FILTER LOGVIEWER_SOURCES EXCLUDE REGEX ".*logviewer/lv_summary\\.c$")
# spectator_drain_stub.c is added explicitly to the LogViewer target below;
# drop it from the glob so it is listed once. It stubs the spectator_drain.h
# seam for the standalone (which carries spectatorRun but links no bolo sim).
list(FILTER LOGVIEWER_SOURCES EXCLUDE REGEX ".*logviewer/spectator_drain_stub\\.c$")
# spectator_input_stub.c is added explicitly to the LogViewer target below;
# drop it from the glob so it is listed once. It stubs the spectator_input.h
# seam for the standalone (which carries spectatorRun but links no gui-tier
# gamepad module); the WinBolo client links the real src/gui/sdl3/spectator_input.c.
list(FILTER LOGVIEWER_SOURCES EXCLUDE REGEX ".*logviewer/spectator_input_stub\\.c$")
# lv_embed_stubs.c is for programs that embed only the reel (iOS, the web
# client, WbvRender); the standalone viewer has the real bodies in logviewer.c and its
# ImGui panels, so the stubs would collide with them.
list(FILTER LOGVIEWER_SOURCES EXCLUDE REGEX ".*logviewer/lv_embed_stubs\\.c$")

set(LOGVIEWER_IMGUI_SOURCES
    src/logviewer/imgui/imgui_context.cpp
    src/logviewer/imgui/imgui_main_menu.cpp
    src/logviewer/imgui/imgui_controls.cpp
    src/logviewer/imgui/imgui_game_info.cpp
    src/logviewer/imgui/imgui_events.cpp
    src/logviewer/imgui/imgui_event_overlay.cpp
    src/logviewer/imgui/imgui_item_info.cpp
    src/logviewer/imgui/imgui_dialogs.cpp
    src/logviewer/imgui/imgui_game_viewport.cpp
    src/logviewer/imgui/imgui_scenario_panel.cpp
    # The playhead reads the Scenario Panel window shares with the
    # embedded reel (lv_scn_overlay.h); lv_embed.c, in the glob, calls it.
    src/logviewer/lv_scn_overlay.cpp
    src/logviewer/imgui/imgui_dock.cpp
    src/logviewer/imgui/imgui_hud.cpp
    src/logviewer/imgui/imgui_overview.cpp
    src/logviewer/imgui/imgui_tank.cpp
    src/logviewer/imgui/imgui_chat.cpp
    src/logviewer/imgui/imgui_bothosts.cpp
    src/logviewer/imgui/imgui_lv_icons.cpp
    src/logviewer/imgui/imgui_game_view.cpp
    src/logviewer/imgui/imgui_comments.cpp
    src/logviewer/imgui/imgui_logviewer_menu.cpp
    src/logviewer/imgui/imgui_clip_gif.cpp
    src/gui/sdl3/dialogs/imgui_nav_outline.cpp
    src/gui/sdl3/dialogs/dialog_quit.cpp
    src/gui/sdl3/mapview.c
    src/gui/sdl3/map_terrain.c
    src/gui/sdl3/sdl3draw_status.c
    src/gui/sdl3/tank_label.c
    src/logviewer/bolo_shim.c
    src/logviewer/game_view.c
    src/logviewer/lv_mapdraw.c
)

# Reuse the SDL3 main-game WBN browser dialog. LogViewer provides stubs for
# the few main-game-only symbols it pulls in (bg_game, gamefront token,
# imgui_winbolonet sign-in section). The dialog is *not* added to
# LOGVIEWER_LIB_SOURCES because the WinBolo client already links its own copy.
set(LOGVIEWER_WBN_BROWSER_SOURCES
    src/gui/sdl3/dialogs/imgui_wbn_browser.cpp
    src/gui/sdl3/dialogs/imgui_star_rating.cpp
    src/gui/sdl3/dialogs/dialog_footer.cpp
    src/gui/sdl3/dialogs/imgui_nav_outline.cpp
    src/gui/sdl3/dialogs/dialog_quit.cpp
    src/gui/sdl3/dialogs/imgui_keyboard.cpp
    src/logviewer/imgui/imgui_lv_browser_stubs.cpp
)

# Action > Recording Mode and Windows > Clips (imgui_clip_gif.cpp): the GIF
# encoder, the GIF rules and metadata files, the clipboard copy, Preview
# clip and Save clip with the progress window, and the gallery window. The
# game's replay uses the same files, which CLIENT_SOURCES also lists.
set(LOGVIEWER_CLIP_GIF_SOURCES
    src/third_party/msf_gif/msf_gif_impl.c
    src/gui/sdl3/dialogs/clip_gif_core.c
    src/gui/sdl3/dialogs/clip_gif_clipboard.c
    src/gui/sdl3/dialogs/clip_gif_capture.cpp
    src/gui/sdl3/dialogs/clip_gif_gallery.cpp
)

set(LOGVIEWER_PLATFORM_SOURCES
    src/logviewer/platform/platform_config.c
    src/logviewer/platform/platform_dialogs.c
)

# WinBolo.net HTTP client + Ed25519 signing — shared with the SDL3 client and
# servers. LogViewer uses it to fetch/post comments on logs that have a WBN key.
set(LOGVIEWER_WBN_SOURCES
    src/third_party/tweetnacl/tweetnacl.c
)

add_executable(LogViewer
    ${LOGVIEWER_SOURCES}
    ${LOGVIEWER_IMGUI_SOURCES}
    ${LOGVIEWER_PLATFORM_SOURCES}
    ${LOGVIEWER_WBN_SOURCES}
    ${LOGVIEWER_WBN_BROWSER_SOURCES}
    ${LOGVIEWER_CLIP_GIF_SOURCES}
    # Spectator replay translator: spec_seed_load.c calls specReplay* but the
    # standalone links no bolo sim, so compile the translator in directly. It
    # pulls only public bolo headers (spectator_replay.h / log.h / platform_net.h)
    # and no backend.h-conflicting type, so it builds under the runtime_only rules.
    src/bolo/spectator_replay.c
    # Shared round-stats derivation: roundStatsApplyRecord / computeAwards
    # rebuild a round's stats, awards, and notable timeline from the parsed
    # attribution track. Pure C over the public record/stats types (only
    # round_stats.h / attribution_track.h), so it compiles in directly like
    # spectator_replay.c — the standalone links no bolo sim.
    src/bolo/round_stats_derive.c
    # The game's tile joining and its shell, tank and builder lists, which
    # the viewer and the copy of mapview.c here both call, global.c for
    # the allocator the shell and builder lists' New / Dispose use, and
    # util_dir.c for the utilGetDir mapview.c and lv_mapdraw.c call. The
    # standalone links no bolo_static, so they compile in directly. Public
    # headers and libc only.
    src/bolo/screencalc.c
    src/bolo/screenbullet.c
    src/bolo/screentank.c
    src/bolo/screenlgm.c
    src/bolo/global.c
    src/bolo/util_dir.c
    # No-op stubs for the spectator_drain.h seam: logviewer.c carries
    # spectatorRun, but the standalone links no bolo sim (the real wrappers
    # live in client_sim.c / bolo_static for the WinBolo client) and never
    # spectates, so these resolve the seam symbols here.
    src/logviewer/spectator_drain_stub.c
    # No-op stubs for the spectator_input.h seam: the standalone links no
    # gui-tier gamepad module (the real bodies live in
    # src/gui/sdl3/spectator_input.c for the WinBolo client) and never
    # spectates, so these resolve the seam symbols here.
    src/logviewer/spectator_input_stub.c
    src/gui/sdl3/lang.c
    src/gui/sdl3/sim_rules_phrase.c
    # The viewer names a rule, phrases a change and parses a scenario panel.
    # The standalone links no bolo_static, so the rule tables and the panel
    # parser compile in directly. Both call nothing but libc.
    src/bolo/sim_rules.c
    src/bolo/scenario_panel.c
    # The offensive word filter the chat panel, the message window and the
    # tank labels call, and lang.c tells the language to. libc only; the
    # standalone links no bolo_static, so it compiles in directly.
    src/bolo/word_filter.c
    # The panel square's drawer, the game's own. It needs ImGui, the public
    # scenario_panel.h and sprite_positions.c below, and nothing else.
    src/gui/sdl3/scenario_panel_draw.cpp
    src/gui/sdl3/gamefront_stubs.c
    # The replay draws the same smart-ping glyphs the game does, out of the
    # same loose files.
    src/gui/sdl3/ping_icons.c
    src/gui/sdl3/ping_marker.c
    src/gui/sdl3/ring_band.c
    src/gui/sdl3/sdl_bmp.c
    src/gui/sdl3/sprite_positions.c
    src/gui/sdl3/tileloader.c
    src/gui/sdl3/skin_source.c
    src/gui/sdl3/skin_scene3d.c
    src/gui/sdl3/gfx_settings.c
    # The skin and Tile Detail the game chose, which main.c reads.
    src/gui/sdl3/gfx_prefs.c
    # The zoomed-out ground colours, which draw.c fills a square with below
    # 1x, and the shapes it draws on top of them. Plain SDL, the tile numbers
    # and ring_band.c, all of which this target already has.
    src/gui/sdl3/map_colours.c
    src/gui/sdl3/map_markers.c
    # The status column's colours, which sdl3draw_status.c draws the bars,
    # the panel fills and the numbers in. Plain SDL and skin_source.c.
    src/gui/sdl3/window_colours.c
    src/gui/ui_mode.c
    src/steam/steam_wrapper_stub.c
)
target_compile_definitions(LogViewer PRIVATE
    WINBOLO_VERSION="${WINBOLO_VERSION}"
    WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
    BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
    BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
    BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION}
    PREFERENCE_FILE="WinBolo.ini"
)

if(WIN32)
    target_sources(LogViewer PRIVATE src/logviewer/script1.rc)
endif()

set_target_properties(LogViewer PROPERTIES OUTPUT_NAME "Log Viewer")

if(WIN32)
    set_target_properties(LogViewer PROPERTIES WIN32_EXECUTABLE TRUE)
    if(MSVC)
        target_link_options(LogViewer PRIVATE "/SUBSYSTEM:WINDOWS,10.0" "/MANIFEST:NO")
    endif()
endif()

if(APPLE)
    set_target_properties(LogViewer PROPERTIES
        MACOSX_BUNDLE TRUE
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/src/logviewer/platform/Info.plist"
    )
    set(APP_ICON_ICNS "${CMAKE_SOURCE_DIR}/data/icons/logviewer.icns")
    if(EXISTS "${APP_ICON_ICNS}")
        target_sources(LogViewer PRIVATE "${APP_ICON_ICNS}")
        set_source_files_properties("${APP_ICON_ICNS}" PROPERTIES
            MACOSX_PACKAGE_LOCATION "Resources")
        set_target_properties(LogViewer PROPERTIES
            MACOSX_BUNDLE_ICON_FILE "logviewer.icns")
    endif()
endif()

target_include_directories(LogViewer PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/logviewer
    ${CMAKE_SOURCE_DIR}/src/logviewer/imgui
    ${CMAKE_SOURCE_DIR}/src/logviewer/platform
    ${CMAKE_SOURCE_DIR}/src/winbolonet
    ${CMAKE_SOURCE_DIR}/src/third_party/tweetnacl
    ${cjson_SOURCE_DIR}
)
bolo_apply_include_rules(LogViewer runtime_only)
# sim_rules.c spells the classic values in the sim's own constants, which
# live in internal/ headers.
bolo_grant_internal_source_access(LogViewer
    src/bolo/sim_rules.c)

target_link_libraries(LogViewer PRIVATE
    winbolonet_core
    winbolonet_client
    minizip SDL3::SDL3 SDL3_ttf::SDL3_ttf imgui_backends
    nanosvg stb_image CURL::libcurl cjson
)

if(WIN32)
    target_link_libraries(LogViewer PRIVATE ws2_32)
endif()
if(MATH_LIB)
    target_link_libraries(LogViewer PRIVATE ${MATH_LIB})
endif()

# macOS trackpad pinch-to-zoom support, plus native NSMenu shim for the
# standalone Log Viewer.app menu bar.
if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    target_sources(LogViewer PRIVATE src/gui/sdl3/macos_pinch.m)
    target_sources(LogViewer PRIVATE src/logviewer/platform/mac_menubar.mm)
    target_link_libraries(LogViewer PRIVATE "-framework AppKit")
endif()

# Copy shared libraries next to LogViewer (all platforms)
add_custom_command(TARGET LogViewer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:LogViewer>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:SDL3_ttf::SDL3_ttf>" "$<TARGET_FILE_DIR:LogViewer>"
    COMMENT "Copying SDL3 shared libraries to LogViewer output directory"
)

if(APPLE)
    add_custom_command(TARGET LogViewer POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/data"
            "$<TARGET_BUNDLE_CONTENT_DIR:LogViewer>/Resources/data"
        COMMENT "Copying data files into app bundle Resources"
    )
else()
    add_custom_command(TARGET LogViewer POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/data" "$<TARGET_FILE_DIR:LogViewer>/data"
        COMMENT "Copying LogViewer data files to output directory"
    )
endif()

# ---------------------------------------------------------------------------
# WbvRender — draws a round log (.wbv) to PNG frames or raw rgb24 on stdout,
# with no window, so ffmpeg can make video clips of a game. A console host
# for the log viewer's embedded reel (lv_embed.c): the decoder and the
# renderer are the reel's own, the same set the lobby recap and the web
# client link (IOS_LOGVIEWER_SOURCES above), so there is no second renderer.
# SDL runs on its dummy video driver with a software renderer; a director
# script with the 3D view runs on the offscreen driver with SDL's GPU
# renderer, and is drawn through the Log Viewer's own 3D view (the scene3d
# library, linked below where it is built).
# EXCLUDE_FROM_ALL: built on demand, never part of a normal build.
#   MSBuild build/WbvRender.vcxproj, then build/WbvRender.exe (docs/TOOLS.md)
# ---------------------------------------------------------------------------
# The shared helpers (prefs, logging, md5) the decoder reaches, as the
# LogViewer target globs them.
file(GLOB WBV_RENDER_COMMON_SOURCES src/common/*.c)
if(NOT WIN32)
    list(FILTER WBV_RENDER_COMMON_SOURCES EXCLUDE REGEX ".*common/util\\.c$")
endif()
add_executable(WbvRender EXCLUDE_FROM_ALL
    src/tools/wbv_render.c
    src/tools/wbv_render_args.c
    # Where the frames go (PNG files, raw frames on stdout, or ffmpeg started
    # here), and the pipe that feeds ffmpeg from a thread of its own.
    src/tools/wbv_render_out.c
    src/tools/wbv_render_pipe.c
    # -script: a director script's shots drawn through the reel, and the
    # script reader, camera and pixel work it shares (src/director).
    src/tools/wbv_render_script.c
    src/director/director_file.c
    src/director/director_camera.c
    src/director/director_pixels.c
    # A 3d shot's camera lines, read by the 3D benchmark's reader (with the
    # benchmark's plain figures it reaches).
    src/director/director_cam3d.c
    src/gui/sdl3/bench3d_play.c
    src/gui/sdl3/bench3d.c
    src/logviewer/lv_embed.c
    src/logviewer/lv_embed_shot.c
    # The 3D view for a script's 3d shots and changes (logviewer.h).
    src/logviewer/lv_embed_3d.c
    src/logviewer/lv_embed_stubs.c
    # The scenario panels over the reel's picture (lv_scn_overlay.h).
    src/logviewer/lv_scn_overlay.cpp
    src/logviewer/blocks.c
    src/logviewer/lv_attribution.c
    src/logviewer/snapshot.c
    src/logviewer/screen.c
    src/logviewer/spec_seed_load.c
    src/logviewer/lv_spec_feed.c
    src/logviewer/players.c
    src/logviewer/shells.c
    src/logviewer/allience.c
    src/logviewer/pillbox.c
    src/logviewer/bases.c
    src/logviewer/bolo_map.c
    src/logviewer/starts.c
    src/logviewer/labels.c
    src/logviewer/messages.c
    src/logviewer/sounddist.c
    src/logviewer/global.c
    src/logviewer/util.c
    src/logviewer/draw.c
    # draw.c's way to the game's sprite drawers in mapview.c.
    src/logviewer/lv_mapdraw.c
    # The classic view a script's view classic shots are drawn in (the
    # viewer's grave key): the game's window with its panels, and the camera
    # that follows a tank in it.
    src/logviewer/game_view.c
    src/logviewer/lv_game_view_access.c
    src/logviewer/imgui/imgui_game_view.cpp
    src/gui/sdl3/sdl3draw_status.c
    # Where the game's panels go round a map picture (a script's hud line).
    src/gui/sdl3/overview_hud_layout.cpp
    src/logviewer/clientmutex.c
    src/logviewer/dns.c
    src/logviewer/spectator_drain_stub.c
    src/logviewer/platform/platform_config.c
    src/logviewer/platform/platform_dialogs.c
    ${WBV_RENDER_COMMON_SOURCES}
    # The same helpers the standalone viewer compiles in for draw.c and the
    # decoder; see the LogViewer target above.
    src/bolo/spectator_replay.c
    src/bolo/round_stats_derive.c
    src/bolo/sim_rules.c
    src/bolo/scenario_panel.c
    # The game's tile joining and its shell, tank and builder lists, the
    # allocator their New / Dispose use, utilGetDir and the word filter, as
    # the LogViewer target compiles them in.
    src/bolo/screencalc.c
    src/bolo/screenbullet.c
    src/bolo/screentank.c
    src/bolo/screenlgm.c
    src/bolo/global.c
    src/bolo/util_dir.c
    src/bolo/word_filter.c
    src/gui/sdl3/lang.c
    src/gui/sdl3/sim_rules_phrase.c
    src/gui/sdl3/mapview.c
    # The ground of the map view, which draw.c draws through.
    src/gui/sdl3/map_terrain.c
    src/gui/sdl3/tank_label.c
    # frame_fallback.c in src/common uses the refresh-rate rules in frame_pacing.c.
    src/client_frontend/frame_pacing.c
    # The game's names that mapview.c and tank_label.c call, answered from
    # the replay, as in the standalone viewer.
    src/logviewer/bolo_shim.c
    src/gui/sdl3/gamefront_stubs.c
    # The scenario panel's colours, which the map markers are drawn in.
    src/gui/sdl3/scenario_panel_draw.cpp
    src/gui/sdl3/ping_icons.c
    src/gui/sdl3/ping_marker.c
    src/gui/sdl3/ring_band.c
    src/gui/sdl3/sdl_bmp.c
    src/gui/sdl3/sprite_positions.c
    src/gui/sdl3/tileloader.c
    src/gui/sdl3/skin_source.c
    src/gui/sdl3/skin_scene3d.c
    src/gui/sdl3/gfx_settings.c
    src/gui/sdl3/gfx_prefs.c
    src/gui/sdl3/map_colours.c
    src/gui/sdl3/map_markers.c
    src/gui/sdl3/window_colours.c
    src/gui/ui_mode.c
    src/steam/steam_wrapper_stub.c
    src/third_party/stb/stb_image_write_impl.c
)
target_compile_definitions(WbvRender PRIVATE
    WINBOLO_VERSION="${WINBOLO_VERSION}"
    WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
    BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
    BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
    BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION}
    PREFERENCE_FILE="WinBolo.ini"
)
target_include_directories(WbvRender PRIVATE
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/logviewer
    ${CMAKE_SOURCE_DIR}/src/logviewer/imgui
    ${CMAKE_SOURCE_DIR}/src/logviewer/platform
    ${CMAKE_SOURCE_DIR}/src/tools
    ${cjson_SOURCE_DIR}
)
bolo_apply_include_rules(WbvRender runtime_only)
bolo_grant_internal_source_access(WbvRender
    src/bolo/sim_rules.c)
target_link_libraries(WbvRender PRIVATE
    minizip SDL3::SDL3 SDL3_ttf::SDL3_ttf imgui_backends nanosvg stb_image cjson)
if(WIN32)
    target_link_libraries(WbvRender PRIVATE ws2_32)
endif()
if(MATH_LIB)
    target_link_libraries(WbvRender PRIVATE ${MATH_LIB})
endif()
# macOS: lv_embed.c calls macOSPinchZoomInit, so the pinch file and AppKit are
# linked as for LogViewer. The LogViewer menu bar shim (mac_menubar.mm) is not:
# it calls the standalone viewer's window and panel functions, which this
# target does not compile. lv_embed_stubs.c has a no-op
# lv_mac_menubar_uninstall in its place.
if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    target_sources(WbvRender PRIVATE src/gui/sdl3/macos_pinch.m)
    target_link_libraries(WbvRender PRIVATE "-framework AppKit")
endif()
set_flat_output(WbvRender "${CMAKE_BINARY_DIR}")
add_custom_command(TARGET WbvRender POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:WbvRender>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:SDL3_ttf::SDL3_ttf>" "$<TARGET_FILE_DIR:WbvRender>"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/data" "$<TARGET_FILE_DIR:WbvRender>/data"
    COMMENT "Copying SDL3 libraries and data files beside WbvRender"
)

# ---------------------------------------------------------------------------
# wbvsummary: a recording described as JSON, for WinBolo.net
# (docs/TOOLS.md). The log viewer's decoder with no window; links minizip
# and cJSON and nothing else. src/tools/wbvsummary/CMakeLists.txt builds the
# same target on its own.
# ---------------------------------------------------------------------------

if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    include(src/tools/wbvsummary/wbvsummary.cmake)
    wbvsummary_add_target("${CMAKE_SOURCE_DIR}" "${WINBOLO_GIT_HASH}")
endif()

# ---------------------------------------------------------------------------
# WinBoloHeadless (headless client for automated testing)
# ---------------------------------------------------------------------------

set(HEADLESS_SOURCES
    src/bolo/transport_udp_client.c
    src/bolo/nat_portmap.c
    src/gui/sdl3/clientmutex.c src/gui/sdl3/luabrainshandler.c
    src/gui/sdl3/lang.c
    src/gui/sdl3/dns_lookups.c
    src/headless/headless_main.c src/headless/headless_frontend.c
    src/headless/cmd_stdin.c
    # The Bot Host inside the client: bothost_main.c built a second time.
    src/bothost/bothost_embed.c src/bothost/bothost_embed_service.c
    src/bothost/bothost_optout.c
    src/bothost/bothost_rec.c
    # The built-in Bot Host as a child process (bothost_child.h).
    src/bothost_child/bothost_child.c src/bothost_child/bothost_child_client.c
    src/bothost_child/bothost_child_win.c src/bothost_child/bothost_child_posix.c
    src/bothost_child/bothost_child_relay.c
    src/third_party/tweetnacl/tweetnacl.c
)


# BSD headers
file(GLOB HEADLESS_BSD_SOURCES src/bsd/*.c)
list(APPEND HEADLESS_SOURCES ${HEADLESS_BSD_SOURCES})

# common/ utilities
file(GLOB HEADLESS_COMMON_SOURCES src/common/*.c)
list(APPEND HEADLESS_SOURCES ${HEADLESS_COMMON_SOURCES})
# frame_fallback.c in src/common uses the refresh-rate rules in frame_pacing.c.
list(APPEND HEADLESS_SOURCES src/client_frontend/frame_pacing.c)
if(NOT WIN32)
    list(FILTER HEADLESS_SOURCES EXCLUDE REGEX ".*common/util\\.c$")
endif()

add_executable(WinBoloHeadless ${HEADLESS_SOURCES})
target_sources(WinBoloHeadless PRIVATE src/steam/steam_wrapper_stub.c)
target_compile_definitions(WinBoloHeadless PRIVATE
    HAVE_SCREEN_C=1
    WINBOLO_VERSION="${WINBOLO_VERSION}"
    WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
    BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
    BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
    BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION}
)

target_include_directories(WinBoloHeadless PRIVATE
    src/gui/sdl3
    src/gui
    src/server
    src/headless
    src/mapeditor
    ${cjson_SOURCE_DIR}
    src/third_party/tweetnacl
)
bolo_apply_include_rules(WinBoloHeadless runtime_only)
bolo_grant_internal_source_access(WinBoloHeadless
    src/bolo/transport_udp_client.c
    src/bothost/bothost_embed.c
    src/bothost/bothost_rec.c)
target_include_directories(WinBoloHeadless PRIVATE src/bothost)
if(WINBOLO_BOTHOST_OFFICIAL_ONLY)
    target_compile_definitions(WinBoloHeadless PRIVATE
        WINBOLO_BOTHOST_OFFICIAL_ONLY=1)
    winbolo_use_brain_shipped_table(WinBoloHeadless)
endif()
if(WINBOLO_BOTHOST_ALLOW_FULL_MAP)
    target_compile_definitions(WinBoloHeadless PRIVATE
        WINBOLO_BOTHOST_ALLOW_FULL_MAP=1)
endif()
if(WINBOLO_HIDE_CLIENT_BOT_HOST_MSG)
    target_compile_definitions(WinBoloHeadless PRIVATE
        WINBOLO_HIDE_CLIENT_BOT_HOST_MSG=1)
endif()

if(WIN32)
    # userenv: bothost_child_win.c (the AppContainer profile calls).
    target_link_libraries(WinBoloHeadless PRIVATE ws2_32 winmm user32 userenv)
    target_compile_options(WinBoloHeadless PRIVATE -fcommon)
else()
    target_link_libraries(WinBoloHeadless PRIVATE ${MATH_LIB} pthread)
    target_compile_options(WinBoloHeadless PRIVATE -fcommon)
endif()

if(TARGET maxminddb)
    target_link_libraries(WinBoloHeadless PRIVATE maxminddb)
    target_compile_definitions(WinBoloHeadless PRIVATE HAVE_MAXMINDDB=1)
endif()

target_link_libraries(WinBoloHeadless PRIVATE
    bolo_static
    scenario_static
    ${SERVER_LINK_GROUP}
    bot_brains_static
    winbolonet_core
    winbolonet_server
    winbolonet_client)
target_link_libraries(WinBoloHeadless PRIVATE
    SDL3::SDL3 minizip lua_static CURL::libcurl cjson utf8proc cpu_speed_test)

# Sentry crash reporting (always compile — stubs when HAVE_SENTRY is off)
target_sources(WinBoloHeadless PRIVATE src/common/sentry_integration.c)
if(HAVE_SENTRY)
    target_compile_definitions(WinBoloHeadless PRIVATE HAVE_SENTRY=1)
    if(SENTRY_DSN)
        target_compile_definitions(WinBoloHeadless PRIVATE SENTRY_DSN="${SENTRY_DSN}")
    endif()
    target_link_libraries(WinBoloHeadless PRIVATE sentry::sentry)
    if(APPLE AND SENTRY_BACKEND STREQUAL "inproc")
        # Names uncaught NSExceptions in the crash event. Needs on_crash,
        # which sentry-native only runs for the inproc backend on macOS.
        target_sources(WinBoloHeadless PRIVATE src/common/sentry_nsexception.m)
        target_compile_definitions(WinBoloHeadless PRIVATE HAVE_SENTRY_NSEXCEPTION=1)
        target_link_libraries(WinBoloHeadless PRIVATE "-framework Foundation")
    endif()
endif()

# Copy shared libraries and brain scripts next to headless executable
add_custom_command(TARGET WinBoloHeadless POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:WinBoloHeadless>"
    COMMENT "Copying SDL3 shared library to WinBoloHeadless output directory"
)
winbolo_stage_onnxruntime(WinBoloHeadless)
winbolo_copy_brains(WinBoloHeadless "$<TARGET_FILE_DIR:WinBoloHeadless>/Brains")
add_custom_command(TARGET WinBoloHeadless POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/data/lang" "$<TARGET_FILE_DIR:WinBoloHeadless>/data/lang"
    COMMENT "Copying WinBoloHeadless lang files to output directory"
)
# Copy crashpad_handler next to WinBoloHeadless executable
if(HAVE_SENTRY AND TARGET crashpad_handler)
    add_custom_command(TARGET WinBoloHeadless POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:crashpad_handler>" "$<TARGET_FILE_DIR:WinBoloHeadless>"
        COMMENT "Copying crashpad_handler to WinBoloHeadless output directory"
    )
endif()

# ---------------------------------------------------------------------------
# WinBoloBotHost (runs a WinBoloDS server's bot brains on another machine)
# ---------------------------------------------------------------------------

set(BOTHOST_SOURCES
    src/bolo/transport_udp_client.c
    src/bolo/nat_portmap.c
    src/gui/sdl3/clientmutex.c src/gui/sdl3/luabrainshandler.c
    src/gui/sdl3/lang.c
    src/gui/sdl3/dns_lookups.c
    src/bothost/bothost_main.c src/headless/headless_frontend.c
    src/bothost/bothost_optout.c
    src/bothost/bothost_rec.c
    # --interactive: line splitting and command matching. The standalone
    # program only; the embed copies of bothost_main.c do not use it.
    src/bothost/bothost_console.c
    # --embed-child: the game's built-in Bot Host as a child process. It
    # runs the embed copy of bothost_main.c, as the game does
    # (bothost_child.h).
    src/bothost/bothost_embed.c
    src/bothost_child/bothost_child.c src/bothost_child/bothost_child_main.c
    src/third_party/tweetnacl/tweetnacl.c
)
file(GLOB BOTHOST_BSD_SOURCES src/bsd/*.c)
list(APPEND BOTHOST_SOURCES ${BOTHOST_BSD_SOURCES})
file(GLOB BOTHOST_COMMON_SOURCES src/common/*.c)
list(APPEND BOTHOST_SOURCES ${BOTHOST_COMMON_SOURCES})
if(NOT WIN32)
    list(FILTER BOTHOST_SOURCES EXCLUDE REGEX ".*common/util\\.c$")
endif()

# frame_fallback.c in src/common uses the refresh-rate rules in frame_pacing.c.
list(APPEND BOTHOST_SOURCES src/client_frontend/frame_pacing.c)
add_executable(WinBoloBotHost ${BOTHOST_SOURCES})
target_sources(WinBoloBotHost PRIVATE src/steam/steam_wrapper_stub.c)
if(WINBOLO_BOTHOST_OFFICIAL_ONLY)
    winbolo_use_brain_shipped_table(WinBoloBotHost)
endif()
if(WINBOLO_BOTHOST_ALLOW_FULL_MAP)
    target_compile_definitions(WinBoloBotHost PRIVATE
        WINBOLO_BOTHOST_ALLOW_FULL_MAP=1)
endif()
target_compile_definitions(WinBoloBotHost PRIVATE
    HAVE_SCREEN_C=1
    WINBOLO_VERSION="${WINBOLO_VERSION}"
    WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
    BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
    BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
    BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION}
)
target_include_directories(WinBoloBotHost PRIVATE
    src/gui/sdl3
    src/gui
    src/server
    src/headless
    src/bothost
    src/mapeditor
    ${cjson_SOURCE_DIR}
    src/third_party/tweetnacl
)
bolo_apply_include_rules(WinBoloBotHost runtime_only)
# The host drives bot ClientSims with the server's bot runner, so its main
# file reads bot and transport internals, as transport_udp_client.c does.
bolo_grant_internal_source_access(WinBoloBotHost
    src/bolo/transport_udp_client.c
    src/bothost/bothost_main.c
    src/bothost/bothost_embed.c
    src/bothost/bothost_rec.c)

if(WIN32)
    target_link_libraries(WinBoloBotHost PRIVATE ws2_32 winmm user32)
    target_compile_options(WinBoloBotHost PRIVATE -fcommon)
else()
    target_link_libraries(WinBoloBotHost PRIVATE ${MATH_LIB} pthread)
    target_compile_options(WinBoloBotHost PRIVATE -fcommon)
endif()
if(TARGET maxminddb)
    target_link_libraries(WinBoloBotHost PRIVATE maxminddb)
    target_compile_definitions(WinBoloBotHost PRIVATE HAVE_MAXMINDDB=1)
endif()
target_link_libraries(WinBoloBotHost PRIVATE
    bolo_static
    scenario_static
    ${SERVER_LINK_GROUP}
    bot_brains_static
    winbolonet_core
    winbolonet_server
    winbolonet_client)
target_link_libraries(WinBoloBotHost PRIVATE
    SDL3::SDL3 minizip lua_static CURL::libcurl cjson utf8proc cpu_speed_test)

target_sources(WinBoloBotHost PRIVATE src/common/sentry_integration.c)
# No crash reporting in the Windows Bot Host: with Sentry linked in,
# Bitdefender quarantines WinBoloBotHost.exe as Gen:Variant.Tedy (a
# heuristic match), and the builds without it are left alone.
if(HAVE_SENTRY AND NOT WIN32)
    target_compile_definitions(WinBoloBotHost PRIVATE HAVE_SENTRY=1)
    if(SENTRY_DSN)
        target_compile_definitions(WinBoloBotHost PRIVATE SENTRY_DSN="${SENTRY_DSN}")
    endif()
    target_link_libraries(WinBoloBotHost PRIVATE sentry::sentry)
endif()

add_custom_command(TARGET WinBoloBotHost POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:WinBoloBotHost>"
    COMMENT "Copying SDL3 shared library to WinBoloBotHost output directory"
)
winbolo_stage_onnxruntime(WinBoloBotHost)
winbolo_copy_brains(WinBoloBotHost "$<TARGET_FILE_DIR:WinBoloBotHost>/Brains")
add_custom_command(TARGET WinBoloBotHost POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/data/lang" "$<TARGET_FILE_DIR:WinBoloBotHost>/data/lang"
    COMMENT "Copying lang files to WinBoloBotHost output directory"
)
if(HAVE_SENTRY AND TARGET crashpad_handler)
    add_custom_command(TARGET WinBoloBotHost POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:crashpad_handler>" "$<TARGET_FILE_DIR:WinBoloBotHost>"
        COMMENT "Copying crashpad_handler to WinBoloBotHost output directory"
    )
endif()

# ---------------------------------------------------------------------------
# WinBoloGym shared library (C API for ML training)
# ---------------------------------------------------------------------------

set(GYM_SOURCES
    src/bolo/transport_udp_client.c
    src/bolo/nat_portmap.c
    src/gui/sdl3/clientmutex.c src/gui/sdl3/luabrainshandler.c
    src/gui/sdl3/lang.c
    src/gui/sdl3/dns_lookups.c
    src/headless/headless_frontend.c
    src/gym/winbolonet_stub.c
    src/gym/winbolo_gym.c
)


# BSD headers
file(GLOB GYM_BSD_SOURCES src/bsd/*.c)
list(APPEND GYM_SOURCES ${GYM_BSD_SOURCES})

# common/ utilities
file(GLOB GYM_COMMON_SOURCES src/common/*.c)
list(APPEND GYM_SOURCES ${GYM_COMMON_SOURCES})
# frame_fallback.c in src/common uses the refresh-rate rules in frame_pacing.c.
list(APPEND GYM_SOURCES src/client_frontend/frame_pacing.c)
if(NOT WIN32)
    list(FILTER GYM_SOURCES EXCLUDE REGEX ".*common/util\\.c$")
endif()

add_library(winbolo_gym SHARED ${GYM_SOURCES})
target_sources(winbolo_gym PRIVATE src/steam/steam_wrapper_stub.c)
target_compile_definitions(winbolo_gym PRIVATE
    HAVE_SCREEN_C=1
    WINBOLO_GYM_EXPORTS=1
    WINBOLO_VERSION="${WINBOLO_VERSION}"
    WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
    BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
    BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
    BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION}
)

target_include_directories(winbolo_gym PRIVATE
    src/gui/sdl3
    src/gui
    src/server
    src/headless
    src/mapeditor
    ${cjson_SOURCE_DIR}
    src/third_party/tweetnacl
)
bolo_apply_include_rules(winbolo_gym gym)

if(WIN32)
    target_link_libraries(winbolo_gym PRIVATE ws2_32 winmm user32)
    target_compile_options(winbolo_gym PRIVATE -fcommon)
else()
    target_link_libraries(winbolo_gym PRIVATE ${MATH_LIB} pthread)
    target_compile_options(winbolo_gym PRIVATE -fcommon)
endif()

if(TARGET maxminddb)
    target_link_libraries(winbolo_gym PRIVATE maxminddb)
    target_compile_definitions(winbolo_gym PRIVATE HAVE_MAXMINDDB=1)
endif()

target_link_libraries(winbolo_gym PRIVATE
    bolo_static
    ${SERVER_LINK_GROUP}
    bot_brains_static)
target_link_libraries(winbolo_gym PRIVATE
    SDL3::SDL3 minizip lua_static utf8proc cjson)

if(OpenMP_C_FOUND)
    target_link_libraries(winbolo_gym PRIVATE OpenMP::OpenMP_C)
endif()

set_target_properties(winbolo_gym PROPERTIES
    PUBLIC_HEADER src/gym/winbolo_gym.h
)

# Copy SDL3 and ONNX Runtime next to the gym library
add_custom_command(TARGET winbolo_gym POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:winbolo_gym>"
    COMMENT "Copying SDL3 shared library to winbolo_gym output directory"
)
winbolo_stage_onnxruntime(winbolo_gym)
add_custom_command(TARGET winbolo_gym POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/data/lang" "$<TARGET_FILE_DIR:winbolo_gym>/data/lang"
    COMMENT "Copying winbolo_gym lang files to output directory"
)

# Plays the gym through its public API and checks that real game events reach
# the observation (tests/gym/gym_events.c).
add_executable(WinBoloGymEvents tests/gym/gym_events.c)
target_include_directories(WinBoloGymEvents PRIVATE src/gym)
target_link_libraries(WinBoloGymEvents PRIVATE winbolo_gym)
add_test(NAME gym.events
         COMMAND $<TARGET_FILE:WinBoloGymEvents> ${CMAKE_SOURCE_DIR}/tests/test_arena.map
         WORKING_DIRECTORY $<TARGET_FILE_DIR:winbolo_gym>)
set_tests_properties(gym.events PROPERTIES TIMEOUT 120)

# ---------------------------------------------------------------------------
# lua_strip — generic tool: strips named call-statement patterns from Lua
# source files and syntax-checks the result via luaL_loadfile.
# Brains use this to produce a debug-free opt/ copy; see each brain's
# strip.bat / strip.sh for the per-bot invocation.
# ---------------------------------------------------------------------------
add_executable(lua_strip src/tools/lua_strip.c)
target_link_libraries(lua_strip PRIVATE lua_static)
if(WIN32)
    target_link_libraries(lua_strip PRIVATE winmm)
endif()

# ---------------------------------------------------------------------------
# brainrec_split — cuts one -braindebug session into smaller sessions that
# BrainTest can load one at a time. A long full-pool recording is gigabytes
# on disk, and btLoadSession materialises every frame, so loading a whole
# game can cost more RAM than the machine has; halving the frames halves it.
# Links brain_record_walk.c (the shared brainrec.btr frame walker) and
# brain_record_io.c (the .btr container) rather
# than bolo_static, so the tool doesn't drag in the sim, Lua or SDL's
# runtime — SDL3 is here for its filesystem calls and for the headers the
# format structs live behind.
# ---------------------------------------------------------------------------
add_executable(brainrec_split
    src/tools/brainrec_split.c
    src/bolo/brain_record_walk.c
    src/bolo/brain_record_io.c
    src/bolo/brain_value_pack.c
    src/bolo/pool_render_host.c)
bolo_apply_include_rules(brainrec_split runtime_only)
# lua_static: pool_render_host.c and brain_value_pack.c, for --render-pool (raw pool
# blocks to JSON).
target_link_libraries(brainrec_split PRIVATE SDL3::SDL3 zlibstatic libzstd_static lua_static)
if(WIN32)
    target_link_libraries(brainrec_split PRIVATE psapi)
endif()

# ---------------------------------------------------------------------------
# scene3d — the 3D view. scene3d_gpu.c is its drawer on the SDL3 GPU API and
# includes no sim header; the shaders it loads are committed as
# scene3d_shaders.inc (tools/build_scene3d_shaders.py regenerates them), so
# no shader compiler is needed here. Scene3dShot draws a built-in scene with
# no window and writes a PNG:
#   Scene3dShot --out shot.png --eye 4,7,13 --target 4,0,4
#   Scene3dShot --selftest
# ---------------------------------------------------------------------------
# The half with no GPU in it: mesh helpers, the ground and model builders,
# entity placements and the camera. Plain C over src/bolo/public headers and
# the C library, so the unit tests compile these files directly.
set(WINBOLO_SCENE3D_SOURCES
    src/gui/sdl3/scene3d/scene3d_mesh.c
    src/gui/sdl3/scene3d/scene3d_models.c
    src/gui/sdl3/scene3d/scene3d_ground.c
    src/gui/sdl3/scene3d/scene3d_entities.c
    src/gui/sdl3/scene3d/scene3d_camera.c
    src/gui/sdl3/scene3d/scene3d_inset.c
    src/gui/sdl3/scene3d/scene3d_compass.c
    src/gui/sdl3/scene3d/scene3d_handover.c
    src/gui/sdl3/scene3d/scene3d_overhead.c
    src/gui/sdl3/scene3d/scene3d_death_hold.c
    src/gui/sdl3/scene3d/scene3d_marks.c
    src/gui/sdl3/scene3d/scene3d_freecam.c
    src/gui/sdl3/scene3d/scene3d_window.c
    src/gui/sdl3/scene3d/scene3d_reveal.c
    src/gui/sdl3/scene3d/scene3d_flags.c
    src/gui/sdl3/scene3d/scene3d_swell.c
    src/gui/sdl3/scene3d/scene3d_tree_wind.c
    src/gui/sdl3/scene3d/scene3d_flood.c
    src/gui/sdl3/scene3d/scene3d_swamp.c
    src/gui/sdl3/scene3d/scene3d_settle.c
    src/gui/sdl3/scene3d/scene3d_overlay.c
    src/gui/sdl3/scene3d/scene3d_gltf.c
    src/gui/sdl3/scene3d/scene3d_skin.c
    src/gui/sdl3/scene3d/scene3d_skin_share.c
    src/gui/sdl3/scene3d/scene3d_look.c
    src/gui/sdl3/scene3d/scene3d_pieces.c
    src/gui/sdl3/scene3d/scene3d_chimney.c
    src/gui/sdl3/scene3d/scene3d_world_clock.c
    src/gui/sdl3/scene3d/scene3d_prep.c
    src/gui/sdl3/scene3d/scene3d_shared_table.c
    # A thing made on a thread of its own for the window's thread, and
    # what becomes of it when it is given up before it is made.
    src/gui/sdl3/scene3d/scene3d_maker.c
    src/gui/sdl3/scene3d/scene3d_detail.c
    # The drawer's choices that need no GPU: where its small uploads go, the
    # images a quality needs and when its device is lost.
    src/gui/sdl3/scene3d/scene3d_gpu_plain.c
    # The count of the video memory the 3D view asks for; its make and
    # release calls go to SDL, the rest is plain arithmetic.
    src/gui/sdl3/scene3d/scene3d_vram.c
    src/gui/sdl3/scene3d/scene3d_photo.c
)
# scene3d_view.c joins the two halves: it owns the drawer, the chunk meshes,
# the model table and the camera, and turns an overview snapshot into a
# texture. The client and the Log Viewer both draw through it.
set(SCENE3D_SOURCES
    src/gui/sdl3/scene3d/scene3d_gpu.c
    src/gui/sdl3/scene3d/scene3d_view.c
    src/gui/sdl3/scene3d/scene3d_view_snapshot.c
    ${WINBOLO_SCENE3D_SOURCES})
# Desktop only. This is already the desktop half of the file (the iOS targets
# are in the other), and the web and Android builds have CMake roots of their
# own; the test below is for a configure of this file with either toolchain.
if(NOT EMSCRIPTEN AND NOT ANDROID)
add_library(scene3d STATIC ${SCENE3D_SOURCES})
# The glTF reader (scene3d_gltf.c) parses its JSON chunk with cJSON and
# decodes a model's image with stb_image. PUBLIC, since Scene3dShot compiles
# WINBOLO_SCENE3D_SOURCES again itself. Its writer encodes an image with
# stb_image_write, whose impl TU each client adds for itself.
target_include_directories(scene3d PUBLIC src/gui/sdl3/scene3d
                           ${cjson_SOURCE_DIR}
                           PRIVATE src/gui/sdl3)
bolo_apply_include_rules(scene3d gui)
target_link_libraries(scene3d PUBLIC SDL3::SDL3 cjson stb_image)
if(TARGET WinBolo)
    target_link_libraries(WinBolo PRIVATE scene3d)
    target_compile_definitions(WinBolo PRIVATE WINBOLO_SCENE3D=1)
    # The menu's background game drawn through the same view.
    target_sources(WinBolo PRIVATE src/gui/sdl3/bg_game3d.c)
    # The 3D quality: the four levels or Custom, and Custom's values in the
    # preferences.
    target_sources(WinBolo PRIVATE src/gui/sdl3/view3d_detail.c)
    # A map preview's 3D picture (map_preview_view.cpp), its camera and the
    # one 2D/3D choice every preview shares.
    target_sources(WinBolo PRIVATE src/gui/sdl3/map_preview_3d.c
                   src/gui/sdl3/map_preview_build.c
                   src/gui/sdl3/map_preview_cam.c
                   src/gui/sdl3/map_preview_mode.c
                   src/gui/sdl3/map_preview_starts.c)
    # Each host's view takes its models from the active skin's model files.
    target_sources(WinBolo PRIVATE src/gui/sdl3/scene3d_skin_host.c)
    # The Settings window's 3D turntable of the skin highlighted in its Skin
    # row: the views, made on a thread of their own, and the row's widget.
    target_sources(WinBolo PRIVATE src/gui/sdl3/skin_turntable_plan.c
                   src/gui/sdl3/skin_turntable_3d.c
                   src/gui/sdl3/dialogs/settings_skin_turntable.cpp)
    # The benchmark opened from the foot of the Settings dialog's 3D tab: its
    # runs, which play the recorded game in data/benchmark through the
    # embedded Log Viewer or draw a fixed scene through a map preview's 3D
    # picture, its row and its window.
    target_sources(WinBolo PRIVATE src/gui/sdl3/bench3d.c
                   src/gui/sdl3/bench3d_play.c
                   src/gui/sdl3/bench3d_rec.c
                   src/gui/sdl3/bench3d_run.c
                   src/gui/sdl3/dialogs/imgui_bench3d.cpp)
    # The automatic 3D quality check: short runs of the benchmark that
    # choose the quality for the machine, its rules and its buttons and boxes.
    target_sources(WinBolo PRIVATE src/gui/sdl3/auto_quality.c
                   src/gui/sdl3/dialogs/imgui_autoq.cpp)
    # The frame-time graph over the game and in the benchmark: the ring of
    # frame times and its figures, and its drawing.
    target_sources(WinBolo PRIVATE src/gui/sdl3/frame_graph.c
                   src/gui/sdl3/dialogs/imgui_frame_graph.cpp)
    target_compile_definitions(WinBolo PRIVATE WINBOLO_FRAME_GRAPH=1)
    # "Watch a Log" is the viewer's own host (logviewer.c) run in the game's
    # window, so it draws a recording through the view as the standalone
    # viewer does.
    target_sources(WinBolo PRIVATE src/logviewer/game_view3d.c)
    target_compile_definitions(WinBolo PRIVATE LV_SCENE3D=1)
    # The map editor opened from the welcome screen has the standalone
    # editor's 3D preview (src/mapeditor/mapeditor_view3d.c), drawn on the
    # game's own renderer. mapeditor.c hands it the pillboxes and bases as
    # plain lists, so it sees public headers only.
    target_sources(WinBolo PRIVATE src/mapeditor/mapeditor_view3d.c
                   src/mapeditor/mapeditor_cam3d.c)
    target_compile_definitions(WinBolo PRIVATE MAPEDITOR_VIEW3D=1)
endif()
# The standalone Log Viewer draws a recording through the same view
# (src/logviewer/game_view3d.c). LV_SCENE3D marks the viewer code that calls
# it; the client's embedded copy of the viewer ("Watch a Log", above) is
# built with it too.
if(TARGET LogViewer)
    target_link_libraries(LogViewer PRIVATE scene3d)
    # view3d_setting_prefs.c: the game's 3D View setting and its key, read
    # from the preferences file, so F3 (or the key Key Setup gave it) and
    # the view the viewer opens in are the game's.
    target_sources(LogViewer PRIVATE src/gui/sdl3/scene3d_skin_host.c
                   src/gui/sdl3/view3d_setting_prefs.c
                   src/third_party/stb/stb_image_write_impl.c)
    target_compile_definitions(LogViewer PRIVATE LV_SCENE3D=1)
endif()
# WbvRender draws a director script's 3d shots and changes through the same
# view, on SDL's GPU renderer with no window (lv_embed_3d.c).
if(TARGET WbvRender)
    target_link_libraries(WbvRender PRIVATE scene3d)
    target_sources(WbvRender PRIVATE src/logviewer/game_view3d.c
                   src/gui/sdl3/scene3d_skin_host.c)
    target_compile_definitions(WbvRender PRIVATE LV_SCENE3D=1)
endif()
add_executable(Scene3dShot
    src/tools/scene3d_shot.c
    src/third_party/stb/stb_image_write_impl.c)
target_link_libraries(Scene3dShot PRIVATE scene3d nanosvg ${MATH_LIB})
add_custom_command(TARGET Scene3dShot POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_SOURCE_DIR}/data/tile.bmp
        $<TARGET_FILE_DIR:Scene3dShot>/data/tile.bmp)
endif() # NOT EMSCRIPTEN AND NOT ANDROID

# ---------------------------------------------------------------------------
# BrainTest (standalone brain debug viewer with overlays)
# ---------------------------------------------------------------------------

set(BRAINTEST_SOURCES
    src/bolo/transport_udp_client.c
    src/gui/sdl3/clientmutex.c src/gui/sdl3/luabrainshandler.c
    src/gui/sdl3/lang.c
    src/gui/sdl3/mapview.c src/gui/sdl3/sprite_positions.c src/gui/sdl3/tileloader.c src/gui/sdl3/skin_source.c src/gui/sdl3/skin_scene3d.c src/gui/sdl3/gfx_settings.c
    # map_terrain.c draws the ground of a map view; map_colours.c and
    # map_markers.c are the flat colours and marker shapes it draws when a
    # square is too small for its sprite, and ring_band.c is what a pillbox
    # disc is built from.
    src/gui/sdl3/map_terrain.c src/gui/sdl3/map_colours.c src/gui/sdl3/map_markers.c src/gui/sdl3/ring_band.c
    src/server/server_stubs.c
    src/braintest/braintest_lifecycle_stub.c
    src/braintest/braintest_main.c src/braintest/braintest_frontend.c
    src/braintest/braintest_viz_registry.c
    src/braintest/braintest_vizwindow.cpp
    src/braintest/braintest_loadbrowser.cpp
    src/braintest/braintest_loadbrowser_segment.c
    src/braintest/braintest_loadbrowser_rename.c
    src/braintest/braintest_session_ticks.c
    src/braintest/braintest_tank_dead.c
    src/bolo/brain_record_walk.c
    src/braintest/braintest_panel_registry.c
    src/braintest/braintest_panel_types.c
    src/braintest/braintest_panelwindow.cpp
    src/braintest/braintest_botwindow.cpp
    src/braintest/braintest_mainimgui.cpp
    src/braintest/braintest_shotsimpanel.cpp
    src/braintest/braintest_shotsim_poi_registry.c
    src/braintest/braintest_vizdetail_registry.c
    src/braintest/braintest_vizdetailwindow.cpp
    src/braintest/braintest_pillcontrib_registry.c
)

# Per-bot BrainTest panel modules. Each bot may ship its own set of
# C++ panel renderers under brains/<bot>/braintest_panels/*.cpp; they
# self-register via static initializers using panelTypeRegister().
# Glob is build-time — adding a new bot's panels needs a CMake re-run.
file(GLOB BRAINTEST_BOT_PANEL_SOURCES
    "${CMAKE_SOURCE_DIR}/brains/*/braintest_panels/*.cpp")
list(APPEND BRAINTEST_SOURCES ${BRAINTEST_BOT_PANEL_SOURCES})


# BSD headers
file(GLOB BRAINTEST_BSD_SOURCES src/bsd/*.c)
list(APPEND BRAINTEST_SOURCES ${BRAINTEST_BSD_SOURCES})

# common/ utilities
file(GLOB BRAINTEST_COMMON_SOURCES src/common/*.c)
list(APPEND BRAINTEST_SOURCES ${BRAINTEST_COMMON_SOURCES})
# frame_fallback.c in src/common uses the refresh-rate rules in frame_pacing.c.
list(APPEND BRAINTEST_SOURCES src/client_frontend/frame_pacing.c)
if(NOT WIN32)
    list(FILTER BRAINTEST_SOURCES EXCLUDE REGEX ".*common/util\\.c$")
endif()

add_executable(BrainTest ${BRAINTEST_SOURCES})
target_sources(BrainTest PRIVATE src/steam/steam_wrapper_stub.c)
target_compile_definitions(BrainTest PRIVATE
    HAVE_SCREEN_C=1
    WINBOLO_VERSION="${WINBOLO_VERSION}"
    WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
    BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
    BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
    BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION}
)

target_include_directories(BrainTest PRIVATE
    src/gui/sdl3
    src/gui
    src/server
    src/braintest
    src/mapeditor
    ${cjson_SOURCE_DIR}
)
bolo_apply_include_rules(BrainTest braintest)

# braintest_vizwindow.cpp uses Dear ImGui (SDL3 + SDL_Renderer
# backends). imgui_backends carries the headers + the impl libs.
target_link_libraries(BrainTest PRIVATE imgui_backends)

if(WIN32)
    target_link_libraries(BrainTest PRIVATE ws2_32 winmm user32 dbghelp)
    target_compile_options(BrainTest PRIVATE -fcommon)
else()
    target_link_libraries(BrainTest PRIVATE ${MATH_LIB} pthread)
    target_compile_options(BrainTest PRIVATE -fcommon)
endif()

target_link_libraries(BrainTest PRIVATE bolo_static server_sim_static bot_brains_static threads_static)
target_link_libraries(BrainTest PRIVATE
    SDL3::SDL3 minizip lua_static
    nanosvg stb_image utf8proc cjson
)

# Copy shared libraries and assets next to BrainTest executable
add_custom_command(TARGET BrainTest POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:BrainTest>"
    COMMENT "Copying SDL3 shared library to BrainTest output directory"
)
winbolo_stage_onnxruntime(BrainTest)
add_custom_command(TARGET BrainTest POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:BrainTest>/Brains"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/brains/GoalHunter"
        "$<TARGET_FILE_DIR:BrainTest>/Brains/GoalHunter"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/data" "$<TARGET_FILE_DIR:BrainTest>/data"
    COMMENT "Copying BrainTest data files to output directory"
)

# ---------------------------------------------------------------------------
# Bundle the dev-tool CLIs inside WinBolo.app (macOS)
# ---------------------------------------------------------------------------
# Drop the dedicated server, brain debugger, and headless client into
# Contents/MacOS/ next to the WinBolo binary so developers can run them
# straight from the signed bundle:
#     WinBolo.app/Contents/MacOS/WinBoloDS
#     WinBolo.app/Contents/MacOS/BrainTest
#     WinBolo.app/Contents/MacOS/WinBoloHeadless
# Because they live in Contents/MacOS/, SDL_GetBasePath() resolves to the
# bundle's Contents/Resources/ for them too, so they share WinBolo's bundled
# data/ and Brains/ — no separate asset copies needed. They load the
# SDL3/SDL3_ttf/onnxruntime dylibs already sitting next to WinBolo via the
# @executable_path rpath. `prepare.sh` signs them automatically: codesign
# --deep on the bundle recursively signs every nested Mach-O with the hardened
# runtime, which is all these terminal-launched tools need to notarize and run.
# This makes a WinBolo-only build also build the tools; turn it off with
# -DWINBOLO_BUNDLE_DEV_TOOLS=OFF for faster WinBolo iteration.

# The game's built-in Bot Host runs WinBoloBotHost as a child process
# (src/bothost_child). The game looks for it next to its own program: in
# the build folder on Windows and Linux, and in WinBolo.app/Contents/MacOS
# on macOS, for every build (not only with WINBOLO_BUNDLE_DEV_TOOLS).
# Web, Android and iOS have no built-in Bot Host (bothost_embed_stub.c), so
# none of this applies there.
if(TARGET WinBoloBotHost AND TARGET WinBolo)
    add_dependencies(WinBolo WinBoloBotHost)
endif()
if(TARGET WinBoloBotHost AND TARGET WinBoloHeadless)
    add_dependencies(WinBoloHeadless WinBoloBotHost)
endif()
# WinBoloDS runs its own bots in a WinBoloBotHost child next to it
# (src/server/ds_bot_child.h).
if(TARGET WinBoloBotHost AND TARGET WinBoloDS)
    add_dependencies(WinBoloDS WinBoloBotHost)
endif()
if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS" AND TARGET WinBolo
   AND TARGET WinBoloBotHost)
    add_custom_command(TARGET WinBolo POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:WinBoloBotHost>" "$<TARGET_FILE_DIR:WinBolo>"
        COMMENT "Bundling WinBoloBotHost into WinBolo.app/Contents/MacOS"
    )
endif()

option(WINBOLO_BUNDLE_DEV_TOOLS
    "Bundle WinBoloDS, BrainTest, and WinBoloHeadless inside WinBolo.app (macOS)" ON)
if(APPLE AND WINBOLO_BUNDLE_DEV_TOOLS)
    # Guarantee all tools are built before WinBolo's POST_BUILD copy runs.
    add_dependencies(WinBolo WinBoloDS BrainTest WinBoloHeadless)
    add_custom_command(TARGET WinBolo POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:WinBoloDS>" "$<TARGET_FILE_DIR:WinBolo>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:BrainTest>" "$<TARGET_FILE_DIR:WinBolo>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:WinBoloHeadless>" "$<TARGET_FILE_DIR:WinBolo>"
        COMMENT "Bundling WinBoloDS, BrainTest, and WinBoloHeadless into WinBolo.app/Contents/MacOS"
    )
endif()


# ---------------------------------------------------------------------------
# MapEditor (standalone map editor)
# ---------------------------------------------------------------------------

set(MAPEDITOR_SOURCES
    src/bolo/transport_udp_client.c
    src/gui/sdl3/clientmutex.c src/gui/sdl3/luabrainshandler.c
    src/gui/sdl3/minimap_render.c
    # The editor's own drawing uses minimap_render.c above; these three are
    # here for the map chooser it shares with the game (map_preview_view.cpp),
    # which draws pillbox and base marks. ring_band.c is what a disc is built
    # from.
    src/gui/sdl3/map_colours.c
    src/gui/sdl3/map_markers.c
    src/gui/sdl3/ring_band.c
    src/gui/sdl3/lang.c
    src/gui/sdl3/sim_rules_phrase.c
    src/gui/sdl3/gamefront_stubs.c
    src/gui/sdl3/mapview.c src/gui/sdl3/map_terrain.c src/gui/sdl3/sprite_positions.c src/gui/sdl3/tileloader.c src/gui/sdl3/skin_source.c src/gui/sdl3/skin_scene3d.c src/gui/sdl3/gfx_settings.c
    src/server/server_stubs.c
    src/mapeditor/mapeditor.c src/mapeditor/mapeditor_imgui.cpp src/mapeditor/mapgen_imgui.cpp src/mapeditor/mapeditor_undo.c src/mapeditor/mapeditor_validate.c src/mapeditor/mapeditor_symmetry.c src/mapeditor/mapeditor_text.c src/mapeditor/mapeditor_fonts.c src/mapeditor/mapeditor_stats.c src/mapeditor/mapeditor_image.c src/mapeditor/mapeditor_stamp.c src/mapeditor/mapeditor_export.c
    # The scenario panel: the script buffer and the file handling in C, the
    # manifest its metadata, lobby and rules forms edit, the container that
    # manifest is read from and written back to, the panel that draws all four
    # views, and the vendored text editor widget the script view draws with.
    # LanguageDefinitions.cpp is where that widget keeps its Lua highlighting.
    src/mapeditor/mapeditor_scenario.c src/mapeditor/mapeditor_scenario_form.c src/mapeditor/mapeditor_scenario_check.c src/mapeditor/mapeditor_scenario_pack.c src/mapeditor/mapeditor_scenario_imgui.cpp
    src/mapeditor/mapeditor_scenario_fndesc.c
    src/mapeditor/mapeditor_scenario_fnscan.c
    src/third_party/ImGuiColorTextEdit/TextEditor.cpp
    src/third_party/ImGuiColorTextEdit/LanguageDefinitions.cpp
    src/gui/sdl3/dialogs/dialog_footer.cpp
    src/gui/sdl3/dialogs/imgui_nav_outline.cpp
    src/gui/sdl3/dialogs/dialog_quit.cpp
    src/third_party/stb/stb_image_write_impl.c
    src/mapeditor/mapeditor_main.c
    src/braintest/braintest_frontend.c
    # File > Open from WinBolo.net: the map chooser wired to the WBN
    # catalogue (MAPEDITOR_WBN_OPEN). The chooser drags in the preview
    # popup, its claim-a-start list and the star cache; ui_mode.c's one
    # external call (inputSourceCurrent) is already in gamefront_stubs.c.
    # The WBN HTTP layer comes from winbolonet_core; tweetnacl.c is
    # compiled per consumer like the WinBolo client and LogViewer do.
    src/gui/sdl3/dialogs/imgui_mapchooser.cpp
    src/gui/sdl3/map_preview_view.cpp
    src/gui/sdl3/map_preview_popup.cpp
    src/gui/sdl3/lobby_start_list.cpp
    src/gui/ui_mode.c
    src/gui/sdl3/map_stars.cpp
    src/gui/sdl3/wbn_map_source.cpp
    src/mapeditor/mapeditor_wbn_open.cpp
    src/third_party/tweetnacl/tweetnacl.c
)

file(GLOB MAPEDITOR_BSD_SOURCES src/bsd/*.c)
list(APPEND MAPEDITOR_SOURCES ${MAPEDITOR_BSD_SOURCES})

file(GLOB MAPEDITOR_COMMON_SOURCES src/common/*.c)
list(APPEND MAPEDITOR_SOURCES ${MAPEDITOR_COMMON_SOURCES})
# frame_fallback.c in src/common uses the refresh-rate rules in frame_pacing.c.
list(APPEND MAPEDITOR_SOURCES src/client_frontend/frame_pacing.c)
if(NOT WIN32)
    list(FILTER MAPEDITOR_SOURCES EXCLUDE REGEX ".*common/util\\.c$")
endif()

add_executable(MapEditor ${MAPEDITOR_SOURCES})
target_sources(MapEditor PRIVATE src/steam/steam_wrapper_stub.c)
target_compile_definitions(MapEditor PRIVATE
    HAVE_SCREEN_C=1
    MAPEDITOR_WBN_OPEN=1
    WINBOLO_VERSION="${WINBOLO_VERSION}"
    WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
    BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
    BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
    BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION}
)

target_include_directories(MapEditor PRIVATE
    src/gui/sdl3
    src/gui
    src/server
    src/mapeditor
    ${cjson_SOURCE_DIR}
    # TextEditor.h for the scenario script pane.
    src/third_party/ImGuiColorTextEdit
)
bolo_apply_include_rules(MapEditor mapeditor)
# The editor's 3D preview of the map being edited
# (src/mapeditor/mapeditor_view3d.c). MAPEDITOR_VIEW3D marks the editor code
# that calls it. The client's embedded copy of the editor has it too (see the
# scene3d library above); the iOS build's does not.
if(TARGET scene3d)
    # view3d_setting_prefs.c: the game's 3D View setting and its key, as
    # for the LogViewer above.
    target_sources(MapEditor PRIVATE src/mapeditor/mapeditor_view3d.c
                   src/mapeditor/mapeditor_cam3d.c
                   src/gui/sdl3/view3d_detail.c
                   src/gui/sdl3/scene3d_skin_host.c
                   src/gui/sdl3/view3d_setting_prefs.c)
    target_link_libraries(MapEditor PRIVATE scene3d)
    target_compile_definitions(MapEditor PRIVATE MAPEDITOR_VIEW3D=1)
endif()

if(WIN32)
    target_sources(MapEditor PRIVATE src/res/mapeditor.rc)
    target_link_libraries(MapEditor PRIVATE ws2_32 winmm user32)
    target_compile_options(MapEditor PRIVATE -fcommon)
    if(MSVC)
        # Suppress warnings in third-party sources that MSVC treats as errors.
        # The text editor widget counts in int and measures in size_t, so it
        # trips the conversion and signed/unsigned warnings throughout.
        set_source_files_properties(src/third_party/ImGuiColorTextEdit/TextEditor.cpp
            src/third_party/ImGuiColorTextEdit/LanguageDefinitions.cpp
            PROPERTIES COMPILE_FLAGS "/wd4018 /wd4244 /wd4245 /wd4267 /wd4389")
    endif()
else()
    target_link_libraries(MapEditor PRIVATE ${MATH_LIB} pthread)
    target_compile_options(MapEditor PRIVATE -fcommon)
endif()

target_link_libraries(MapEditor PRIVATE
    bolo_static
    # Ahead of the server group: scenario_static calls the funnel and the
    # round-start registration, which the group provides. The editor links it
    # to check a script and to list game.* for completion; it boots no host.
    scenario_static
    server_sim_static bot_brains_static threads_static)
target_link_libraries(MapEditor PRIVATE
    winbolonet_core winbolonet_client
    SDL3::SDL3 SDL3_ttf::SDL3_ttf imgui_backends minizip lua_static
    nanosvg stb_image utf8proc cjson CURL::libcurl
)

# ---------------------------------------------------------------------------
# MakeTileTestMap — writes a small .map that puts the terrain-shape lookups in
# screencalc.c side by side (river ends around a bridge, the deep-sea
# shoreline, boats), so each can be eyeballed in the game or the editor.
# EXCLUDE_FROM_ALL: built on demand, never part of a normal build.
#   cmake --build build --target MakeTileTestMap && ./build/MakeTileTestMap
#
# The source lives under src/mapeditor/ rather than tools/ because it needs
# bolo's T2 map-data headers (bolo_map.h, starts.h, bases.h, pillbox.h) and
# the editor's map-render math — exactly the scope of the mapeditor
# privileged exception in docs/architecture/include-rules.md. tools/ is a
# public-only directory (T1+T3+T4); putting it there would have been a new,
# undocumented T2 exception. MAPEDITOR_SOURCES is an explicit list, not a
# glob, so this file's main() cannot leak into the MapEditor binary.
# ---------------------------------------------------------------------------
# test_stubs.c supplies the frontend / winbolonet / natPortMap link-time
# defaults, the same way it does for WinBoloUnitTests; transport_udp_client.c
# is per-target everywhere because of its HAVE_STEAM compile defs.
add_executable(MakeTileTestMap EXCLUDE_FROM_ALL
    src/mapeditor/tools/make_tile_test_map.c
    tests/unit/test_stubs.c
    src/bolo/transport_udp_client.c
    src/steam/steam_wrapper_stub.c
    src/common/md5.c
    src/common/mp_diag_log.c)
bolo_apply_include_rules(MakeTileTestMap mapeditor)
target_compile_definitions(MakeTileTestMap PRIVATE
    HAVE_SCREEN_C=1
    WINBOLO_VERSION="${WINBOLO_VERSION}"
    WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
    BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
    BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
    BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION})
# No bolo_grant_internal_source_access here: the mapeditor profile above
# already puts public/ + internal/ + the flat src/bolo/ on every TU in this
# target, so a per-file grant for transport_udp_client.c would grant nothing.
# MapEditor compiles the same file under the same profile without one.
target_include_directories(MakeTileTestMap PRIVATE
    src src/server src/gui src/gui/sdl3 src/client_frontend src/winbolonet
    ${cjson_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/tests/unit)
# Same link set WinBoloUnitTests uses — the map writer sits in bolo_static,
# whose TUs reach back into the server sim and the WinBolo.net client.
target_link_libraries(MakeTileTestMap PRIVATE
    bolo_static ${SERVER_LINK_GROUP} bot_brains_static threads_static
    winbolonet_core winbolonet_client winbolonet_server
    SDL3::SDL3 minizip lua_static nanosvg stb_image utf8proc cjson CURL::libcurl
    mdns)
target_compile_options(MakeTileTestMap PRIVATE -fcommon)
if(WIN32)
    target_link_libraries(MakeTileTestMap PRIVATE ws2_32 winmm user32)
else()
    target_link_libraries(MakeTileTestMap PRIVATE ${MATH_LIB} pthread)
endif()
set_flat_output(MakeTileTestMap "${CMAKE_BINARY_DIR}")

# macOS trackpad pinch-to-zoom support, plus native NSMenu shim for the
# Map Editor's menu bar (used by both the standalone MapEditor.app and
# the embedded entry from WinBolo's welcome screen).
if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    target_sources(MapEditor PRIVATE src/gui/sdl3/macos_pinch.m)
    target_sources(MapEditor PRIVATE src/mapeditor/platform/mac_menubar.mm)
    target_link_libraries(MapEditor PRIVATE "-framework AppKit")
endif()

# macOS app bundle with icon
if(APPLE)
    set(MAPEDITOR_ICON "${CMAKE_SOURCE_DIR}/data/icons/mapeditor.icns")
    if(EXISTS "${MAPEDITOR_ICON}")
        target_sources(MapEditor PRIVATE "${MAPEDITOR_ICON}")
        set_source_files_properties("${MAPEDITOR_ICON}" PROPERTIES
            MACOSX_PACKAGE_LOCATION "Resources")
        set_target_properties(MapEditor PROPERTIES
            MACOSX_BUNDLE TRUE
            MACOSX_BUNDLE_ICON_FILE "mapeditor.icns"
            MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/src/mapeditor/platform/Info.plist.in"
            MACOSX_BUNDLE_GUI_IDENTIFIER "com.winbolo.mapeditor"
            MACOSX_BUNDLE_BUNDLE_NAME "WinBolo Map Editor")
    endif()
endif()

# Copy shared libraries and assets next to MapEditor executable
add_custom_command(TARGET MapEditor POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:MapEditor>"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:SDL3_ttf::SDL3_ttf>" "$<TARGET_FILE_DIR:MapEditor>"
    COMMENT "Copying SDL3 and SDL3_ttf shared libraries to MapEditor output directory"
)

# bot_brains_static pulls in onnxruntime, so MapEditor inherits the
# dylib dependency; the .app bundle ships with the dylib next to the
# executable, or launching the standalone MapEditor.app fails at dyld
# load time with "Library not loaded: @rpath/libonnxruntime.*.dylib".
winbolo_stage_onnxruntime(MapEditor)
if(APPLE)
    add_custom_command(TARGET MapEditor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/data"
            "$<TARGET_BUNDLE_CONTENT_DIR:MapEditor>/Resources/data"
        COMMENT "Copying data files into MapEditor app bundle Resources"
    )
else()
    add_custom_command(TARGET MapEditor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            "${CMAKE_SOURCE_DIR}/data" "$<TARGET_FILE_DIR:MapEditor>/data"
        COMMENT "Copying MapEditor data files to output directory"
    )
endif()

# MinGW: statically link the GCC/C++ runtime so the executables don't need
# libgcc_s_seh-1.dll, libstdc++-6.dll, or libwinpthread-1.dll at runtime.
if(MINGW)
    foreach(_tgt WinBolo WinBoloDS LogViewer WinBoloHeadless WinBoloBotHost BrainTest MapEditor)
        if(TARGET ${_tgt})
            target_link_options(${_tgt} PRIVATE -static)
        endif()
    endforeach()
endif()

set_flat_output(LogViewer        "${CMAKE_BINARY_DIR}")
set_flat_output(WinBolo          "${CMAKE_BINARY_DIR}")
set_flat_output(WinBoloDS        "${CMAKE_BINARY_DIR}")
set_flat_output(WinBoloHeadless  "${CMAKE_BINARY_DIR}")
set_flat_output(WinBoloBotHost   "${CMAKE_BINARY_DIR}")
set_flat_output(BrainTest        "${CMAKE_BINARY_DIR}")
set_flat_output(MapEditor        "${CMAKE_BINARY_DIR}")
set_flat_output(winbolo_gym      "${CMAKE_BINARY_DIR}")

# ---------------------------------------------------------------------------
# Distribution zip  (cmake --build <dir> --target dist)
# ---------------------------------------------------------------------------

set(DIST_DIR "${CMAKE_BINARY_DIR}/dist/winbolo")
set(DIST_ZIP "${CMAKE_BINARY_DIR}/winbolo-dist.zip")
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/dist")

# The WinBolo POST_BUILD steps already copy ALL needed shared libraries
# (SDL3, SDL3_ttf, curl, zlib, etc.) into the flat build output
# directory (CMAKE_BINARY_DIR).  The dist target depends on WinBolo, so by
# the time it runs, every DLL / .so / .dylib is already sitting there.
# We use a helper cmake -P script to glob and copy them all into dist/.

# Crashpad handler must be inside the dist target's command sequence (before the
# zip step) so it ends up in the archive.  We build the COMMAND as a variable
# because if() cannot appear inside add_custom_target().
set(DIST_CRASHPAD_HANDLER_CMD "")
if(HAVE_SENTRY AND TARGET crashpad_handler)
    set(DIST_CRASHPAD_HANDLER_CMD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:crashpad_handler>" "${DIST_DIR}/")
endif()

# The prebuilt ONNX Runtime's own third-party notices travel with its
# library: beside THIRD_PARTY_NOTICES.md in data/ for the About box, and at
# the zip root where someone unpacking it will see them.
set(DIST_ORT_NOTICES_CMD "")
if(HAVE_ONNXRUNTIME AND DEFINED ONNXRUNTIME_NOTICES)
    set(DIST_ORT_NOTICES_CMD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ONNXRUNTIME_NOTICES}" "${DIST_DIR}/data/THIRD_PARTY_NOTICES-onnxruntime.txt"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${ONNXRUNTIME_NOTICES}" "${DIST_DIR}/THIRD_PARTY_NOTICES-onnxruntime.txt")
endif()

# Strip debug info from the staged Linux binaries before zipping.  Only Linux
# carries embedded DWARF in the ELF binaries; Windows keeps it in separate .pdb
# files and macOS in .dSYM bundles, so neither needs stripping here.  We strip
# the staged copies in DIST_DIR, never the build-tree originals, so the symbols
# uploaded to Sentry stay intact regardless of build/upload order.
set(DIST_STRIP_CMD "")
if(UNIX AND NOT APPLE AND CMAKE_STRIP)
    set(DIST_STRIP_CMD
        COMMAND "${CMAKE_STRIP}" "${DIST_DIR}/$<TARGET_FILE_NAME:WinBolo>"
        COMMAND "${CMAKE_STRIP}" "${DIST_DIR}/$<TARGET_FILE_NAME:WinBoloDS>"
        COMMAND "${CMAKE_STRIP}" "${DIST_DIR}/$<TARGET_FILE_NAME:WinBoloBotHost>"
        COMMAND "${CMAKE_STRIP}" "${DIST_DIR}/$<TARGET_FILE_NAME:LogViewer>"
        COMMAND "${CMAKE_STRIP}" "${DIST_DIR}/$<TARGET_FILE_NAME:MapEditor>"
        COMMAND "${CMAKE_STRIP}" "${DIST_DIR}/$<TARGET_FILE_NAME:BrainTest>")
     if(HAVE_SENTRY AND TARGET crashpad_handler)
        list(APPEND DIST_STRIP_CMD
            COMMAND "${CMAKE_STRIP}" "${DIST_DIR}/$<TARGET_FILE_NAME:crashpad_handler>")
    endif()
endif()

add_custom_target(dist
    DEPENDS WinBolo WinBoloDS WinBoloBotHost LogViewer MapEditor BrainTest
    COMMENT "Creating distribution zip ${DIST_ZIP}"

    COMMAND ${CMAKE_COMMAND} -E rm -rf "${DIST_DIR}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${DIST_DIR}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${DIST_DIR}/Brains"

    # Binaries
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:WinBolo>"   "${DIST_DIR}/"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:WinBoloDS>" "${DIST_DIR}/"
    # The game's built-in Bot Host and WinBoloDS both start WinBoloBotHost
    # from their own folder.
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:WinBoloBotHost>" "${DIST_DIR}/"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:LogViewer>" "${DIST_DIR}/"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:MapEditor>" "${DIST_DIR}/"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:BrainTest>" "${DIST_DIR}/"
    ${DIST_CRASHPAD_HANDLER_CMD}

    # Shared libraries — glob all DLLs / .so / .dylib from the build output
    # directory.  This picks up FetchContent libs AND vcpkg libs in one step.
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE_DIR=${CMAKE_BINARY_DIR}
        -DDEST_DIR=${DIST_DIR}
        -P ${CMAKE_SOURCE_DIR}/cmake/copy_shared_libs.cmake

    # Data assets (includes data/lang)
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/data" "${DIST_DIR}/data"

    # The GeoIP database, which a release must carry
    COMMAND ${CMAKE_COMMAND}
        "-DSOURCE=${WINBOLO_GEOIP_DB}"
        "-DDEST_DIR=${DIST_DIR}/data"
        -DREQUIRED=ON
        "-DMAX_AGE_DAYS=${WINBOLO_GEOIP_MAX_AGE_DAYS}"
        -P "${CMAKE_SOURCE_DIR}/cmake/copy_geoip.cmake"

    # Steam Input action manifest (Steam reads from controller_config/)
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_SOURCE_DIR}/controller_config" "${DIST_DIR}/controller_config"

    # About-box docs (Authors, Third Party Notices) ship inside data/ so the
    # About box can find them via SDL_GetBasePath()/data/.
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" "${DIST_DIR}/data/THIRD_PARTY_NOTICES.md"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_SOURCE_DIR}/AUTHORS.md" "${DIST_DIR}/data/AUTHORS.md"

    # The licence, its additional permissions and the third-party notices at
    # the root of the zip, where someone unpacking it will see them. The GPL
    # requires every copy of the program to carry a copy of the licence.
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_SOURCE_DIR}/LICENSE" "${DIST_DIR}/LICENSE"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_SOURCE_DIR}/LICENSE-EXCEPTION.md" "${DIST_DIR}/LICENSE-EXCEPTION.md"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md" "${DIST_DIR}/THIRD_PARTY_NOTICES.md"
    ${DIST_ORT_NOTICES_CMD}

    # Brain scripts (excludes *.md plan/roadmap notes and test scripts via
    # copy_brains.cmake)
    COMMAND ${CMAKE_COMMAND} -E make_directory "${DIST_DIR}/Brains"
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE_DIR=${CMAKE_SOURCE_DIR}/brains
        -DDEST_DIR=${DIST_DIR}/Brains
        -DALL_BRAINS=ON
        -P ${CMAKE_SOURCE_DIR}/cmake/copy_brains.cmake

    # Strip debug info from the staged Linux binaries (no-op on Win/macOS)
    ${DIST_STRIP_CMD}

    # Create zip (files at the archive root — no winbolo/ prefix).
    # chdir into DIST_DIR for the tar step only; the target's WORKING_DIRECTORY
    # has to stay at the parent because DIST_DIR is rm -rf'd above.
    COMMAND ${CMAKE_COMMAND} -E rm -f "${DIST_ZIP}"
    COMMAND ${CMAKE_COMMAND} -E chdir "${DIST_DIR}"
            ${CMAKE_COMMAND} -E tar "cf" "${DIST_ZIP}" --format=zip "."

    WORKING_DIRECTORY "${CMAKE_BINARY_DIR}/dist"
    BYPRODUCTS "${DIST_ZIP}"
    VERBATIM
)

# ---------------------------------------------------------------------------
# macOS code-signing + notarization + stapling
# (cmake --build <dir> --target sign_macos)
# ---------------------------------------------------------------------------
if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    add_custom_target(sign_macos
        COMMAND "${CMAKE_SOURCE_DIR}/scripts/sign_macos.sh" "${CMAKE_BINARY_DIR}"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        COMMENT "Sign + notarize + staple all .app bundles (requires Developer ID cert)"
        VERBATIM
        USES_TERMINAL
    )

    add_custom_target(package_macos
        COMMAND "${CMAKE_SOURCE_DIR}/scripts/package_macos.sh" "${CMAKE_BINARY_DIR}"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        DEPENDS sign_macos
        COMMENT "Bundle signed apps + WinBoloDS into a notarized DMG (requires create-dmg)"
        VERBATIM
        USES_TERMINAL
    )
endif()

enable_testing()

# ---------------------------------------------------------------------------
# warmup.* — pay each test binary's first-execution cost before anything timed
#
# macOS assesses a newly written executable the first time it runs, and the
# assessment is not cheap: a freshly linked WinBoloDS takes ~1.05s to reach
# -help with only ~0.04s of that on CPU, against ~0.50s once the result is
# cached. Every dylib it pulls in (SDL3, onnxruntime, sentry) is assessed on
# first load too.
#
# That lands squarely on the UDP baseline scenarios. tests/baseline/run.sh
# waits a fixed 0.5s for the DS to come up and then schedules client commands
# against server tick counts, so on the first run after a build the server is
# still being assessed when the clients connect and the commands land at the
# wrong ticks. The captures diverge, the run reports a broad set of failures,
# and rerunning the identical tree passes — which makes the failures look
# flaky rather than mechanical.
#
# Running each binary once with a flag that loads it and exits pays that cost
# outside any timed window. FIXTURES_SETUP makes CTest schedule these first
# and only once, including when a subset is selected with -R.
#
# WinBoloUnitTests takes --list, not --help: test_main.c only recognises
# --list and --test, and anything else falls through to running all 600-odd
# tests in one process — including the *_capture tests that are kept out of
# CTest precisely because they rewrite committed fixtures. Getting this flag
# wrong does not just make the fixture slow, it dirties the working tree.
#
# Not guarded on APPLE: the cost elsewhere is three sub-second process starts,
# it warms the page cache on every platform, and a binary too broken to print
# its own usage is worth catching before 600-odd tests try to use it.
#
# -nocrashreporting on the two that have it: both call sentryInit before they
# parse anything, so even `--help` would otherwise open the one per-user crash
# database every other process in the suite is also opening. Same reason
# tests/baseline/run.sh passes it to every DS and client it starts.
add_test(NAME warmup.headless  COMMAND $<TARGET_FILE:WinBoloHeadless> -nocrashreporting --help)
add_test(NAME warmup.ds        COMMAND $<TARGET_FILE:WinBoloDS> -nocrashreporting -help)
add_test(NAME warmup.unittests COMMAND $<TARGET_FILE:WinBoloUnitTests> --list)
set_tests_properties(warmup.headless warmup.ds warmup.unittests
                     PROPERTIES FIXTURES_SETUP warm_binaries TIMEOUT 60)

# Apple's compiler for its own GPUs has stopped on Metal shader source that
# tools/build_scene3d_shaders.py wrote without complaint: 2.3.0's 3D view
# could not be made on a Mac. Scene3dShot's self-test makes every pipeline of
# the 3D view on the Mac's own GPU, and SDL logs each one that could not be
# made, which fails the test. Run it after the shaders' MSL changes.
if(APPLE AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS" AND TARGET Scene3dShot)
    add_test(NAME scene3d_metal_pipelines
             COMMAND $<TARGET_FILE:Scene3dShot> --selftest
                     --out ${CMAKE_BINARY_DIR}/scene3d_metal_pipelines.png)
    set_tests_properties(scene3d_metal_pipelines PROPERTIES
        FAIL_REGULAR_EXPRESSION "scene3d: [a-z ]*(shader|pipeline)|smoke cannot be drawn"
        TIMEOUT 300)
endif()

# The brains a build ships are found with no list to edit: a brain folder
# added to brains/ is in the table of shipped files and in the copy step on
# the next run (cmake/brain_folders.cmake). A CMake script, no binary.
add_test(NAME brain_shipped_table_glob
         COMMAND ${CMAKE_COMMAND}
             -DSOURCE_DIR=${CMAKE_SOURCE_DIR}
             -DWORK_DIR=${CMAKE_BINARY_DIR}/brain_shipped_table_test
             -P ${CMAKE_SOURCE_DIR}/tests/cmake/brain_shipped_table_test.cmake)
set_tests_properties(brain_shipped_table_glob PROPERTIES TIMEOUT 60)

# Per-scenario CTest entries. Scenario names must stay in sync with the
# dispatch_scenario case in tests/baseline/run.sh. --fast scenarios have
# no shared state and parallelize freely. UDP scenarios take whatever
# port the OS hands their DS — run.sh launches it with -port 0 and reads the
# port back off its stderr — so they hold no RESOURCE_LOCK and all of them
# run concurrently.
#
# They used to pin a port per helper and lock the scenarios sharing it. That
# lock only held those scenarios apart from each other: it said nothing about
# the unit tests, whose loopback harness binds 127.0.0.1:0 dozens of times
# over a -j run and could be handed the very port a scenario was about to
# bind, nor about a second copy of the suite, which contended for all nine.
# An OS-assigned port has none of those problems and needs no lock, which
# also lets the two ~21 s lobby scenarios run side by side rather than in
# sequence.
set(_baseline_fast
    everard_island_1bot_idle
    everard_island_1bot_sit
    everard_island_1bot_drive
    everard_island_1bot_shoot
    everard_island_1bot_watch
    forest_rig_1bot_idle
    forest_rig_1bot_sit
    forest_rig_1bot_drive
    forest_rig_1bot_shoot
    forest_rig_1bot_watch
    slugfest_iv_1bot_idle
    slugfest_iv_1bot_sit
    slugfest_iv_1bot_drive
    slugfest_iv_1bot_shoot
    slugfest_iv_1bot_watch
    centralize_events_fast
    centralize_events_teams_fast
    centralize_events_alliance_fast
    centralize_events_name_change_fast
    centralize_events_map_skip_fast
    road_spit_shell_open
    road_spit_shell_strict
    road_spit_shell_tournament
    road_spit_mine_open
    road_spit_drown_open
    boat_bank_road_slow
    boat_bank_road_fast
    boat_bank_grass_slow
    boat_bank_grass_fast
    builder_yard_farm
    builder_yard_road
    builder_yard_building
    builder_yard_mine
    builder_yard_pill_place
    builder_yard_pill_repair
    base_yard_capture
    base_yard_refuel
    base_yard_steal
    pill_yard_capture
    pill_yard_anger
    grass_flat_growth
    wave_defense_fast
)
set(_baseline_udp
    ds_4bot_melee
    ds_2v2_team
    centralize_events_udp
    centralize_events_name_change_udp
    centralize_events_map_skip_udp
    centralize_events_alliance_leave_udp
    centralize_events_shutdown_udp
    centralize_events_alliance_2client_udp
    centralize_events_game_over_udp
    centralize_events_lobby_smoke_udp
    centralize_events_lobby_name_change_udp
    centralize_events_chat_unicast_3client_udp
    centralize_events_chat_alliance_3client_udp
    watch_road_capture_2client_udp
    wave_swap_udp
)

foreach(_name IN LISTS _baseline_fast)
    add_test(NAME baseline.${_name}
             COMMAND stdbuf -oL bash ${CMAKE_SOURCE_DIR}/tests/baseline/run.sh
                          --scenario ${_name}
                          $<TARGET_FILE:WinBoloHeadless>
                          $<TARGET_FILE:WinBoloDS>)
    set_tests_properties(baseline.${_name} PROPERTIES
                         TIMEOUT 60
                         FIXTURES_REQUIRED warm_binaries)
endforeach()

foreach(_name IN LISTS _baseline_udp)
    add_test(NAME baseline.${_name}
             COMMAND stdbuf -oL bash ${CMAKE_SOURCE_DIR}/tests/baseline/run.sh
                          --scenario ${_name}
                          $<TARGET_FILE:WinBoloHeadless>
                          $<TARGET_FILE:WinBoloDS>)
    set_tests_properties(baseline.${_name} PROPERTIES
                         TIMEOUT 60
                         FIXTURES_REQUIRED warm_binaries)
endforeach()

# Longer than the 60s the rest get. This entry plays a scenario out to its own
# end rather than stopping on a tick count, and then has to see the client off.
# The server is stopped by a "quit" line on its console rather than by a
# signal, and the shutdown that follows broadcasts CTRL_SERVER_SHUTDOWN, which
# is what the client leaves on about a second later. A client that does not
# get it leaves on a dead link instead, and that wait is CLIENT_TIMEOUT_TICKS
# of the client's own ticks, which stretches well past ten seconds on a machine
# busy running the rest of a -j suite. run.sh bounds its own waits at 110.5s in
# the worst case; this leaves room for it to report a failure with its logs
# rather than being killed mid-line, which prints nothing at all.
set_tests_properties(baseline.wave_swap_udp PROPERTIES TIMEOUT 150)

# ---------------------------------------------------------------------------
# WinBoloUnitTests — in-process tests of bolo_static / server_sim_static
# / server_static without the SDL3 GUI. Each test is a registered name
# dispatched from tests/unit/test_main.c; CTest entries below run them
# one at a time.
#
# Uses the `unittests` privileged include profile defined in
# cmake/bolo_lib.cmake; scope and expiry documented in
# docs/architecture/include-rules.md.
# ---------------------------------------------------------------------------
set(WINBOLO_UNITTESTS_SOURCES
    tests/unit/test_main.c
    tests/unit/test_stubs.c
    tests/unit/scratch_dir.c
    tests/unit/test_transport_local_passive_threads.c
    tests/unit/test_sp_subscriber_delivery.c
    tests/unit/test_active_sim_lifetime.c
    tests/unit/test_active_local_input_to_shot.c
    tests/unit/test_sp_shoot_through_timer.c
    tests/unit/test_sp_frame_queue.c
    tests/unit/test_prefs_roundtrip.c
    tests/unit/test_prefs_doc.c
    tests/unit/test_mute_list.c
    src/client_frontend/mute_list.c
    tests/unit/test_report_link.c
    src/client_frontend/report_link.c
    tests/unit/test_prefs_api.c
    tests/unit/test_prefs_merge.c
    src/common/prefs_doc.c
    src/common/prefs.c
    # The 3D View setting and its key as the LogViewer and MapEditor read them.
    tests/unit/test_view3d_setting.c
    src/gui/sdl3/view3d_setting_prefs.c
    # The 3D quality's values for each level and Custom, and Custom in the
    # preferences, with the file they test.
    tests/unit/test_view3d_detail.c
    src/gui/sdl3/view3d_detail.c
    # The web client's record of work the browser turned away, plain C with
    # nothing of WebGPU in it.
    tests/unit/test_web_gpu_refusal.c
    src/wasm/web_gpu_refusal.c
    tests/unit/test_join_running_phase.c
    tests/unit/test_lobby_control_variants.c
    tests/unit/test_command_codec_roundtrip.c
    tests/unit/test_lobby_claim_start_dispatch.c
    tests/unit/test_error_smoothing.c
    tests/unit/test_command_rejected_apply.c
    tests/unit/test_live_player_stats.c
    tests/unit/test_build_select_reset.c
    tests/unit/test_shell_death_event.c
    tests/unit/test_alliance_reset.c
    tests/unit/test_alliance_leave.c
    tests/unit/test_alliance_request.c
    tests/unit/test_team_sides.c
    tests/unit/test_round_start_owners.c
    tests/unit/test_lobby_add_bot_dispatch.c
    tests/unit/test_lobby_bot_config_memory.c
    tests/unit/test_command_queue_drain.c
    tests/unit/test_game_vote_control.c
    tests/unit/test_vote_surrender.c
    # All-bases win: one alliance holding every non-dead base ends the round on
    # the spot, announced and without starting a vote; a single dead base
    # (armour <= MIN_ARMOUR_CAPTURE, the X on the status pane) holds the round
    # open, which is the only comeback window there is.
    tests/unit/test_base_win_immediate.c
    # Game-over resolution: serverSimResolveGameOver maps returnToLobbyReason
    # to the returning lobby's message and the WinBolo.net win crediting — a
    # swept round names its winner, a passed vote credits nobody, a surrender
    # credits the opposing team, an abandoned round reports nothing.
    tests/unit/test_base_win_resolve.c
    # The returning lobby's win message: serverSimLocalOnReturnToLobby sends
    # it once to everyone and clears it, and an over-long one is cut on a
    # character boundary with "...".
    tests/unit/test_lobby_return_win_message.c
    # Surrender-vote privacy: the team-scoped CTRL_GAME_VOTE_STATE is withheld
    # from non-members on the wire, its newswire lines are suppressed on the
    # in-process bus, and a team-scoped (base-monopoly) back-to-lobby vote
    # stays public through both.
    tests/unit/test_vote_surrender_privacy.c
    tests/unit/test_round_stats.c
    tests/unit/test_mine_kill_event.c
    tests/unit/test_lv_stats_time.c
    tests/unit/test_attribution_track.c
    tests/unit/test_vote_toggle_modes.c
    tests/unit/test_vote_nolobby_disabled.c
    tests/unit/test_lobby_set_team_clamps.c
    # The scenario write door: the op funnel's prelude, the policy and
    # tick registrations beside it, and the flag that keeps the all-ready
    # detector out of a start already under way.
    tests/unit/test_scenario_funnel.c
    tests/unit/test_scenario_host.c
    # The validator: a script read in a stub VM and checked against the map,
    # the lobby template and the rule catalogue, without a round being run.
    tests/unit/test_scenario_validate.c
    # The WBSC container: a container written and read back through minizip's
    # memory I/O, the refusals a malformed buffer gets, the entry and brain
    # lists, and two containers open at the same time.
    tests/unit/test_scenario_package.c
    # manifest.json: the version 1 schema decoded into the same struct the
    # Lua reader fills, written back out with the keys this build does not
    # read still in it, and the comparison that holds a package's manifest
    # against the table its script declared.
    tests/unit/test_scenario_manifest_json.c
    # The Workshop item stamped into a .scenario package or a packed map
    # that already exists, with every other entry and unknown manifest key
    # kept, and a loose script and a plain map refused.
    tests/unit/test_scenario_workshop_id.c
    # Where a map file's map data ends: the measure over synthetic BMAPs, the
    # container found after one, the scripted tag a packed map gets, and the
    # lobby preview that stops at the end of the map.
    tests/unit/test_scenario_map_body.c
    # A scenario carried inside the map file: the container's script run in
    # place of a loose one, the loose script that overrides it, the manifest
    # handed to a script that declares no table of its own, and the refusal
    # one that restates it and disagrees gets.
    tests/unit/test_scenario_packed_map.c
    # A map's scenario written into the map: what the container holds, the
    # manifest derived from the script's own table, the second pack that
    # replaces the first, and the map with nothing to pack.
    tests/unit/test_scenario_pack.c
    # The brain a scenario names: the name a team writes reaching the seat as
    # that brain's init.lua, the name this server has not got falling back to
    # the server's own brain, the path refused where a name belongs, and the
    # two roster ops that resolve a name of their own.
    tests/unit/test_scenario_brain_name.c
    # The scenarios directory: a .scenario package listed from its manifest
    # with no Lua run, a loose .lua listed through the validator's stub VM,
    # what is skipped, and the list encoded into the SCENARIO_LIST_RSP shape
    # against committed golden bytes and decoded back.
    tests/unit/test_scenario_dir.c
    tests/unit/test_scenario_callbacks.c
    # The 2 s CPU speed test (a short run), its stored result, the
    # background run and its cancel, and the brain capacity answer: the
    # default, the clamp, the kept answers, a C brain, Brain.capacity through
    # a real Lua state, and the lobby's Add Bot rule.
    tests/unit/test_cpu_speed.c
    # Who wrote a script and when it last changed: both manifest readers,
    # the list trailer and the V3 details reply, and the shipped scripts.
    tests/unit/test_scenario_identity.c
    # A copy of one of the server's scripts, fetched by name over the
    # loopback transport, and each answer the server gives.
    tests/unit/test_script_fetch.c
    # A copy of a server's script saved to the player's own Mods
    # directory: the name check, the refusal to replace, and the write.
    tests/unit/test_script_save_local.c
    tests/unit/test_scenario_mod_dirs.c
    # Which scenario plays when a map and a mod both have a claim, and the
    # points the template is applied at.
    tests/unit/test_scenario_precedence.c
    # A round that plays more than one script at once: a map's own
    # scenario with mods behind it, what the composite carries from each,
    # the refusals a mod gets, and a reload of the whole list.
    tests/unit/test_scenario_compose.c
    # The panel's display list: the byte layout decoded from a hand-written
    # list, the refusal each malformed list gets, the caps at their edges,
    # and a decoded list written back out and parsed again.
    tests/unit/test_scenario_panel.c
    # The panel's rose, needle and needle_to: their bytes, refusals, and the
    # bearing and view-turning arithmetic the client draws them with.
    tests/unit/test_scenario_panel_arrow.c
    # The tablet UI's scenario panel square: its side and corner on a phone,
    # a tablet, and views too small for the full side.
    tests/unit/test_scenario_panel_slot.c
    # The four presentation control events: their body codecs against
    # hand-written bytes, the refusals a malformed body gets, and the
    # recipient filter the in-process subscriber applies before storing.
    tests/unit/test_scenario_presentation_codec.c
    # The four presentation ops: the panel list published, recorded, replayed
    # to a joiner and pared back to the everyone-addressed lists in the
    # spectator ring's snapshot, the one-update-per-tick key, every refusal,
    # and the score, announcement and marker arms.
    tests/unit/test_scenario_presentation_arms.c
    # The rules a scenario's own manifest sets, as the lobby's popup reads
    # them: the body codec against hand-written bytes and every refusal a
    # malformed body gets.
    tests/unit/test_scenario_rules_codec.c
    # The set published when a scenario attaches, emptied when one detaches,
    # and never written at all on a map that has never had one.
    tests/unit/test_scenario_rules_published.c
    # And the replay that hands the set to a client registering after the
    # attach, so a mid-lobby joiner reads what the host reads.
    tests/unit/test_scenario_rules_reaches_joiner.c
    # A set too big for one control segment: the fragments a full set
    # publishes, each encoded into a body the size the delivery path really
    # hands the encoder and read back into a client, plus what a reader holds
    # between two fragments and after a stream is cut short.
    tests/unit/test_scenario_rules_fragments.c
    # The bot hint: the flat table a scenario hands one bot, delivered into
    # that bot's brain VM as on_scenario_hint(table) — the fixture brain gets
    # it back whole, custom keys included — plus every refusal the arm
    # answers with and the record naming the seat and the verb.
    tests/unit/test_scenario_hint.c
    # The binding table: the game table a script reads the sim through, the
    # three index rules, what an absent entity reads as, and the bytes and
    # audiences the presentation rows build.
    tests/unit/test_scenario_lua.c
    # The state a scenario runs in: the names the whitelist takes and the
    # ones it keeps, the precompiled chunk the loader refuses, where a
    # script's print ends up, the memory cap it is refused at and the
    # instruction budget one call is cut off at.
    tests/unit/test_scenario_sandbox.c
    # One hostile script per known way out of the sandbox, each taken through
    # the real attach and tick and refused or switched off.
    tests/unit/test_scenario_hostile.c
    # The bus events the host queues and drains: the subscriber, the
    # fixed queue and the bounded drain at the end of each tick.
    tests/unit/test_scenario_events.c
    # What a drained event becomes: the hook written for it, the payload it
    # is handed, the mark saying whether the scenario caused the fact, and
    # the per-tick and round-end calls the drain makes beside them.
    tests/unit/test_scenario_hooks.c
    # What the host derives rather than hears: the timers a script sets, the
    # regions it names, and the enter and leave hooks the per-tick scan of
    # tank positions produces.
    tests/unit/test_scenario_derived.c
    # The function catalogue: one row per hook and per policy an author
    # writes, and the parameter list each row claims held against the
    # arguments the host pushes at the dispatch site.
    tests/unit/test_scenario_functions.c
    # The line the editor shows beside each of those functions, and the stub
    # it inserts for one that has not been written. The table renders through
    # langGetText, which test_stubs.c provides here, so the module compiles
    # in without lang.c.
    tests/unit/test_scenario_fndesc.c
    src/mapeditor/mapeditor_scenario_fndesc.c
    # Which of those functions a script has already written, read off its
    # text a line at a time. Plain C over a buffer that links no Lua, so it
    # compiles in here as it stands.
    tests/unit/test_scenario_fnscan.c
    src/mapeditor/mapeditor_scenario_fnscan.c
    # The scenario read surface: the roster, pill, base, start, tank and
    # builder accessors, the whole-map terrain copy and the fielded count.
    tests/unit/test_scenario_reads.c
    # The tank ops: the six arms, the refusals each one answers with, and the
    # records they leave through the functions a player's own action reaches.
    tests/unit/test_scenario_tank_arms.c
    # Where a dead tank's pills land: Mac Bolo's spiral round the tank, the
    # squares it passes over, the map edge, and a map built to have no room.
    tests/unit/test_tank_drop_pills.c
    # The spiral cursor in util.c: the ring order from a north start (pill
    # drops) and from a north-west corner (start scatter).
    tests/unit/test_util_spiral.c
    # The builder ops: the five arms, the refusals each one answers with, the
    # wood a dispatched order costs, and the loss a scripted death records.
    tests/unit/test_scenario_builder_arms.c
    # The pill and base ops: the six arms, the refusals each one answers with,
    # an empty slot as an owner, the drain a hand-over makes and the flag that
    # keeps the stock, and the records the five changes leave in a recording.
    tests/unit/test_scenario_pill_base_arms.c
    tests/unit/test_scenario_entity_arms.c
    # The map ops: the four arms, the refusals each one answers with, deep sea
    # as a terrain a script may write, one publish per square a fill changes,
    # the budget that carries an oversized fill over two ticks, the answer a
    # fill with no budget left gets, and the round start and lobby map swap
    # that drop a remainder rather than painting the map that replaced it.
    tests/unit/test_scenario_map_arms.c
    # The roster ops: the six arms, the refusals each one answers with, the
    # queue that paces a spawn and a removal one to a tick, the init table a
    # spawned bot's brain is created with, and the one quiet accept a spawn
    # onto a team publishes.
    tests/unit/test_scenario_roster_arms.c
    # The unfielded seat: what a seat held without a bot in it counts for, the
    # start sequence walking past it, the spawn that fields it and the removal
    # that gives it back, what that removal costs — one event, no resync — and
    # the byte that carries the seat to clients.
    # The lobby template: the engine seating a scenario's teams at a map
    # commit, reconciling them when a round comes back, re-seating them when
    # an emptied lobby resets, and leaving a preview and a plain map alone.
    tests/unit/test_lobby_template.c
    # Lobby bots on a scenario team held with fielded = false.
    tests/unit/test_lobby_held_team_bots.c
    # A lobby map change keeping the bots and the host's script list.
    tests/unit/test_lobby_map_keeps_bots.c
    tests/unit/test_survival_lobby_round.c
    # What a real client draws when a held seat is taken off the field: the
    # tank has to go with it, though the roster row stays.
    tests/unit/test_loopback_unfield_tank.c
    # Other tanks' full positions reaching the Smooth draw list.
    tests/unit/test_loopback_fine_tank.c
    # The scripted game type: the fourth value resolving through the base game
    # a scenario declared, at the loadout and at the start, and that value
    # going when the template does.
    tests/unit/test_scripted_game_type.c
    # What the lobby says about its scenario: the settings body with and
    # without one, the scripted game type a commit sets and gives back, and
    # the ranked and AI-policy settings a scenario does not go with.
    tests/unit/test_lobby_scenario_settings.c
    # What the sim tells WinBolo.net about the scripts a round runs: the
    # scenario, its cap and the mods, read off the stubbed lobby-info setter.
    tests/unit/test_wbn_lobby_info_scenario.c
    # The script bytes the reply to an info request carries after the
    # INFO_PACKET: the writer and the reader, each against literal bytes.
    tests/unit/test_info_script_tail.c
    # The host's server name and description: the sanitiser, the sim's
    # setters, and the bytes after the scripts in the info reply.
    tests/unit/test_server_text.c
    # The policy a server holds for scripts players send it: the word it is
    # set from, its byte on the lobby-settings event, and the sim's and the
    # client's copies.
    tests/unit/test_script_upload_policy.c
    tests/unit/test_unfielded_seat.c
    # What a wave costs: the brain, the ClientSim and the control subscription
    # behind a held seat, destroyed when the seat comes off the field and built
    # again when it goes back on, counted at the calls that do it.
    tests/unit/test_scenario_wave_cost.c
    # The comms ops: the five arms, the refusals each one answers with, who
    # sees a line held to a team or to one player, the sound that reaches a
    # listener wherever they stand, and the records the three lines leave in a
    # recording. Plus the two cases that keep the destination honest: the body
    # decoder addresses a rebuilt line to every recipient, and the in-process
    # filter reads 0xFF as everyone at a client that is not slot 0.
    tests/unit/test_scenario_comms_arms.c
    # Three shots = go there: the shell-expiry detector that turns three
    # full-range shells on one open square into an order line in every
    # allied bot's inbox — which squares count, the window, and the count
    # that starts again after one.
    tests/unit/test_three_shot_order.c
    # The flow ops: a scripted end to the round — its state, its reason, the
    # line it leaves the returning lobby and the WinBolo.net crediting it does
    # not do — and the game-time change, the four lengths it refuses, and the
    # new length on the sim, at a subscriber and in a recording.
    tests/unit/test_scenario_flow_arms.c
    # The round's time limit and start delay against real time: each loses
    # one a 20 ms frame, so a round set in minutes lasts that many minutes.
    tests/unit/test_game_time_limit.c
    # The rules op: the index list against the table it indexes, a rule
    # written and read back, a rate the op's double carries and an int32
    # could not, the value outside a row and the value that breaks a pair
    # with the table each of them leaves untouched, and the record a write
    # puts in a recording — its bytes on disk and both of the viewer's
    # readers over them.
    tests/unit/test_scenario_rule_arms.c
    # Voice to everyone: the op behind game.set_voice_everyone and the rule
    # the voice forward asks, with the points that turn it off again and
    # the refusal on a server with voice off.
    tests/unit/test_scenario_voice_everyone.c
    # fill_to_caps: a mod that raises a cap and asks for the map's pills and
    # bases to start at it rather than at the numbers the map file holds — a
    # base stock, a pill's armour, the same mod with the key left out, and
    # what the fill moved read back out of a recording.
    tests/unit/test_scenario_fill_caps.c
    # The six lifecycle and lobby policy pointers: the start a tank is given,
    # the base sweep, the team write in both lobby arms that make one, the
    # player cap, the loadout at all three places one is handed out, and the
    # death wait — each at its own call site under a policy answering the
    # opposite of classic, and once more with nothing registered.
    tests/unit/test_scenario_policy_lifecycle.c
    # The four combat policy pointers: the damage helper all three damage
    # paths go through, the build request, the pill and base captures, and the
    # five death sites — each under a policy answering the opposite of
    # classic, with the two kill ops shown to reach the death bodies without
    # asking, and once more with nothing registered.
    tests/unit/test_scenario_policy_combat.c
    # The same rows answered from a script instead: the host's lookup, the
    # words and indices a script is handed at each site, nil as the classic
    # answer, the op a policy may not issue while it is answering, and the
    # raise that counts toward the error limit.
    tests/unit/test_scenario_policy_lua.c
    # The can_ally policy at the alliance request and accept arms, against a
    # C policy and a script, and the game.allied read.
    tests/unit/test_scenario_can_ally.c
    # can_hit, pill_damage_scale, the pillbox and blast arguments of
    # damage_scale and can_die, and on_tank_hit, each answered from a script
    # at the engine's own site.
    tests/unit/test_scenario_friendly_fire.c
    # The in-process game-event channel: the second subscriber callback, and
    # the captures and builder death that reach it from GameSim callbacks
    # rather than from an event built in shared code, byte for byte as before.
    tests/unit/test_game_event_channel.c
    # The eight facts that had no game event: the spawn, the landing, the
    # pill placed, picked up and killed, the finished build, the mine laid
    # and the mine exploded — and the one of them that never leaves the host.
    tests/unit/test_game_events_new.c
    # The announce policy: the quiet byte on every fact that carries one,
    # the client line sites that read it, the vote line the server holds
    # back, and the same over a real loopback client.
    tests/unit/test_scenario_announce.c
    # The init table a bot is created with: one table per brain VM, an
    # empty one when the creator passed none, and the -bot-init [arg]
    # text that fills one.
    tests/unit/test_bot_init_table.c
    # New data for a bot already playing: game.bot_init's op, its refusals,
    # and the brain call that rebuilds BRAIN_INIT and rings Brain.on_init.
    tests/unit/test_scenario_bot_init.c
    # The map editor's scenario script file: the path a script takes beside a
    # map, which has to stay the path the server looks for, and the read and
    # write behind the pane's Save and Reload. The module under test is plain
    # C and draws nothing, so it is compiled in here directly.
    tests/unit/test_editor_script_file.c
    src/mapeditor/mapeditor_scenario.c
    # The manifest behind the scenario panel's metadata, lobby, rules, tags
    # and triggers forms: the rule list that never holds one rule twice, the
    # team numbers the template hands out, every bound, the tag accessors that
    # turn the editor's 0-based entity index into the manifest's 1-based entry,
    # and the trigger rows that are only ever made naming a hook, down to the
    # tests and actions inside one. Plain C that draws nothing, so it is
    # compiled in here the same way.
    tests/unit/test_editor_scenario_form.c
    src/mapeditor/mapeditor_scenario_form.c
    # Beside it: the editor's reach into the scenario runtime, which is where
    # the ops a trigger's actions are written against are read. The form asks
    # it for the op a new action names, and the vocabulary case holds its
    # answers against the registry itself. It runs no sim and draws nothing,
    # and the validator and the binding registry it calls are both already
    # linked here.
    src/mapeditor/mapeditor_scenario_check.c
    # The editor writing a scenario out: the chunk on to the map and the
    # standalone .scenario a mod is, both read back through the container
    # reader the server uses. Plain C over scenario_io, which this target
    # already links, so the module is compiled in here too.
    tests/unit/test_editor_scenario_pack.c
    src/mapeditor/mapeditor_scenario_pack.c
    # The per-tank modifier set: the op that writes it, the snapshot group
    # under the ninth presence bit, and when the values are cleared.
    tests/unit/test_tank_modifiers.c
    # The sites that read a modifier: the movement rates, the turn rate, the
    # reload helper, the damage helper, the boat-exit speed and the brain's
    # stop predictor.
    tests/unit/test_tank_modifier_sites.c
    # A tank drawn on a diagonal stepping both axes in the same frame.
    tests/unit/test_tank_diagonal_step.c
    # Leaving a boat needs the boat-exit speed on road and bases as on grass.
    tests/unit/test_boat_exit_road.c
    tests/unit/test_visible_turn_taps.c
    tests/unit/test_md5.c
    tests/unit/test_rand_save_restore.c
    tests/unit/test_net_opt_wire.c
    src/common/md5.c
    src/common/mp_diag_log.c
    tests/unit/test_ranked_lobby.c
    tests/unit/test_lobby_locks.c
    tests/unit/test_view_policy_settings.c
    tests/unit/test_classic_mode_settings.c
    tests/unit/test_allies_in_trees_settings.c
    # The positional-sound setting: apply, classic mode, lock and the
    # lobby-settings byte.
    tests/unit/test_positional_sound_settings.c
    # Pillboxes start at the normal fire rate unless the game keeps the
    # map's speeds.
    tests/unit/test_pills_start_calm.c
    tests/unit/test_lobby_mods_enabled.c
    # The dedicated server's -mod, -mod-required and -mod-locked: name
    # matching, the CMD_SET_SCRIPT_LIST refusals, the re-apply at each new
    # lobby, and the required flag on the wire.
    tests/unit/test_operator_mods.c
    src/server/server_args.c
    tests/unit/test_fog_settings.c
    # The named visibility sets the lobby offers, and the match that reads
    # a live set of settings back as one of them.
    tests/unit/test_visibility_presets.c
    src/gui/visibility_presets.c
    # The scenario panel pop-out row, yes/no words and lost-window rescue.
    tests/unit/test_scn_panel_prefs.c
    src/gui/scn_panel_prefs.c
    tests/unit/test_info_packet_view_policies.c
    tests/unit/test_upload_cap.c
    # The virtual "Workshop" folder in the map listing and the resolve.
    tests/unit/test_workshop_map_dir.c
    tests/unit/test_map_field_clamps.c
    tests/unit/test_map_reload_rollback.c
    tests/unit/test_map_read_memory.c
    tests/unit/test_upload_busy.c
    tests/unit/test_upload_filename_safe.c
    tests/unit/test_lobby_time_minutes_valid.c
    # Lobby settings the round then plays: the time limit and hidden mines.
    tests/unit/test_lobby_round_settings.c
    tests/unit/test_lobby_bot_name.c
    tests/unit/test_lobby_map_list_chunked.c
    # The lobby's reload request: who may ask, when, and what a lobby with
    # no scenario answers.
    tests/unit/test_lobby_reload_scenario.c
    # The lobby's ordered script list: the chunked control event, the
    # whole-list command, the dispatcher's gates and the client's reassembly.
    tests/unit/test_lobby_script_list.c
    # A script's own lobby settings: declaration, wire, game.setting, Survival.
    tests/unit/test_scenario_settings.c
    tests/unit/test_wbn_bearer_state.c
    tests/unit/test_wbn_rekey_codec.c
    tests/unit/test_wbn_news_parse.cpp
    # Unwrapping linked thumbnails in news bodies for imgui_markdown.
    tests/unit/test_wbn_news_markdown.cpp
    # The news image cache's size limit and which images it may evict.
    tests/unit/test_news_image_budget.cpp
    # The size the news window draws an image at (header-only maths).
    tests/unit/test_news_image_fit.cpp
    tests/unit/test_wbn_news_fetch.cpp
    tests/unit/test_wbn_country_cache.c
    tests/unit/test_wbn_prefs_sync.c
    tests/unit/test_wbn_serverlist.c
    tests/unit/test_wbn_map.c
    tests/unit/test_wbn_map_fetch_policy.c
    # The game finder's map preview: when a failed lookup is tried again
    # (header-only), and finding a .map file on this machine by md5.
    tests/unit/test_map_preview_fetch_policy.c
    tests/unit/test_local_map_index.c
    src/gui/sdl3/local_map_index.c
    tests/unit/test_brain_crash_log.c
    tests/unit/test_brain_binding_bounds.c
    tests/unit/test_brain_sandbox_hostile.c
    tests/unit/test_brain_push_rules.c
    tests/unit/test_bot_host_brain_ping.c
    tests/unit/test_brain_inbox.c
    tests/unit/test_brain_list_scan.c
    tests/unit/test_brain_list_texts.c
    tests/unit/test_unit_test_registry.c
    tests/unit/test_lobby_brain_docs_gate.c
    tests/unit/test_brain_modes.c
    tests/unit/test_brain_view_data.c
    tests/unit/test_bolo_rand.c
    tests/unit/test_pf_corner_cut.c
    tests/unit/test_pf_foot_boat_route.c
    tests/unit/test_pf_start_heading.c
    tests/unit/test_pf_route_keep.c
    tests/unit/test_pf_offchain_root.c
    tests/unit/test_pf_edge_cost_sync.c
    tests/unit/test_pf_influence_tail.c
    tests/unit/test_pf_cost_cap_enemy_view.c
    # Bench (does nothing unless WB_BENCH=1): the decoy-square blocker step.
    tests/unit/test_bench_decoy_step.c
    # GoalHunter shield scan: a pill on our own shell path blocks the aim.
    tests/unit/test_shield_outgoing_pill.c
    # GoalHunter shield scan: a friendly pill's cover by its health.
    tests/unit/test_shield_pill_cover.c
    # GoalHunter clear-aim test with the minimum clear lane, C next to Lua.
    tests/unit/test_gh_attack_lane_parity.c
    # GoalHunter STANDOFF_NO_WATER: the C shield scan rule and C sweep next to Lua.
    tests/unit/test_gh_standoff_water_parity.c
    # GoalHunter pill take v2 evaluator, C copy next to the Lua copy.
    tests/unit/test_gh_pt2_old_parity.c
    tests/unit/test_gh_pt2_v2_parity.c
    # The square jump math of the pill take v2 tank shot walk.
    tests/unit/test_gh_pt2_walk_jump.c
    # The reuse key of the pill take v2 tank shot walk.
    tests/unit/test_gh_pt2_walk_reuse.c
    # The square change ticks of that walk made by adds, not divisions.
    tests/unit/test_gh_pt2_walk_dda.c
    # The builder reach flood against the builder walk, on real maps.
    tests/unit/test_lgm_reach_flood.c
    # BrainTest Load Session next/prev-segment lookup. The finder is plain C
    # and ImGui-free precisely so it can be linked here; the rest of the
    # browser (braintest_loadbrowser.cpp) is not part of this target.
    tests/unit/test_loadbrowser_segment.c
    src/braintest/braintest_loadbrowser_segment.c
    # ... and the session-name grammar + rename planner that walk is built on
    # (braintest_loadbrowser_rename.c). Its apply step is the only part that
    # touches disk, so test_loadbrowser_rename.c exercises that against a
    # throwaway dir tree under the working directory.
    tests/unit/test_loadbrowser_rename.c
    src/braintest/braintest_loadbrowser_rename.c
    # -brain-debug recording blocks: the roll rule, the live / closed names
    # (read back through the Load Session parser above), the rename and the
    # player jsonl slice at close.
    tests/unit/test_braindbg_blocks.c
    # Relay 0x01 metadata-frame parser (platform-neutral; the consume site
    # is emscripten-only but the parse compiles everywhere).
    tests/unit/test_proxy_meta_parse.c
    # Shared client-frontend cores: the tick cadence (keys-half pump gated
    # on clientSimTransportTicksServer), the connect/landing wait and the
    # table of pause reasons and the state of the pause control. The core
    # sources compile here against the stubs in the test files;
    # client_frontend_common.c stays out (it drags the sdl3 draw layer).
    src/client_frontend/client_frontend_tick.c
    src/client_frontend/client_frontend_cpu.c
    src/client_frontend/frame_pacing.c
    src/client_frontend/client_frontend_pause.c
    src/client_frontend/client_frontend_pause_control.c
    src/client_frontend/client_frontend_connect.c
    tests/unit/test_client_frontend_tick.c
    # The CPU Usage rows of the System Info panel: the percentages of a
    # sample and the time a slice keeps once the slices inside it are out.
    tests/unit/test_client_frontend_cpu.c
    # The System Info panel's graphics card figures from the system: the
    # Linux fdinfo reader on sample text, its use figure, and which rows show.
    src/gui/sdl3/gpu_usage.c src/gui/sdl3/gpu_usage_win.c
    src/gui/sdl3/gpu_usage_linux.c src/gui/sdl3/gpu_fdinfo.c
    tests/unit/test_gpu_usage.c
    # The Frame rate setting's rules: the pref strings, vsync or the pacer.
    tests/unit/test_frame_pacing.c
    # The fallback wait of the desktop menu, dialog and tool loops.
    src/common/frame_fallback.c
    tests/unit/test_frame_fallback.c
    tests/unit/test_client_frontend_pause.c
    tests/unit/test_client_pause_control.c
    tests/unit/test_await_join.c
    tests/unit/test_net_impair.c
    tests/unit/test_srv_impair_peer.c
    tests/unit/test_lobby_runtime_fixes.c
    tests/unit/test_bot_chat_routing.c
    tests/unit/test_bot_ping.c
    tests/unit/test_bot_sim_reserve.c
    tests/unit/test_bot_host_tier.c
    tests/unit/test_bot_model_kill.c
    tests/unit/test_brain_internal_msg_routing.c
    tests/unit/test_bot_host.c
    # Bot Host brain sync: the manifest codec, the cache path checks and the
    # cache plan (held, copied from another version, to download).
    tests/unit/test_brain_sync.c
    tests/unit/test_brain_pack.c
    # The guards on the Bot Host inside a client: no brain code in official
    # mode, the init token list, unculled bots, asked uploads, salts and the
    # limited capacity question.
    tests/unit/test_bot_host_security.c
    # Bot Host link: the announce codec, the address lists and the allow
    # list a server and a Bot Host use to find each other.
    tests/unit/test_bot_host_link.c
    # The bot pool: HMAC-SHA256, the packet fixtures the tracker shares, the
    # join proof, the registration client, the host's set of servers, and a
    # live server's joins and announces.
    tests/unit/test_bot_host_pool.c
    tests/unit/test_bot_host_pool_join.c
    # The Hosting tab's Bot Hosts: the list check, the brain code word, the
    # plan a hosted game applies and the [HOSTING] keys.
    tests/unit/test_bothost_hosting.c
    tests/unit/test_bot_host_keep.c
    # A Bot Host that joins a game in progress: the lag rule of the keep
    # placement and System Info's hosts with no bot.
    tests/unit/test_bot_host_midgame.c
    # The lobby's wait for a Bot Host's brain files: no wait with no bot or
    # 0 slots, and no wait past 10 s with no progress.
    tests/unit/test_bot_host_sync_wait.c
    # The overrun check of the bot placement, the free CPU percent and the
    # log_BotHostData payload.
    tests/unit/test_bot_host_overrun.c
    # The lobby's CPU estimate per Bot Host row: the percent, the meter,
    # CTRL_BOT_HOST_CPU and the client's row.
    tests/unit/test_bot_host_cpu.c
    tests/unit/test_bot_host_machine.c
    # -bothostsonly: the room, the Add Bot refusal, the wait option and the
    # bot manager building no brain.
    tests/unit/test_no_local_bots.c
    tests/unit/test_brain_code_limit.c
    tests/unit/test_bothost_child_limits.c
    tests/unit/test_bothost_child_spawn.c
    # A Bot Host's slots: Max bots (0 runs no bot on this computer) and its
    # saved value, the 0-slot report, the server giving the bots back, and
    # the dynamic slots (the raise rule, the reserve, carry, KEEL, the
    # limits on the wire, the owner-only change).
    tests/unit/test_bot_host_optout.c
    src/bothost/bothost_optout.c
    # The built-in Bot Host as a child process: arguments, the line codec,
    # the restart counter, on Windows the job's limits, and the file
    # sandbox, the relay and the machine id lines, and the game side's
    # list of stopped children (bothost_child_client.c).
    tests/unit/test_bothost_child.c
    tests/unit/test_bot_lost_readd.c
    src/bothost_child/bothost_child.c src/bothost_child/bothost_child_client.c
    src/bothost_child/bothost_child_win.c src/bothost_child/bothost_child_posix.c
    src/bothost_child/bothost_child_relay.c
    tests/unit/test_subscriber_arm_orphans.c
    tests/unit/test_identity_survives_reset.c
    tests/unit/test_wbn_session_rotation.c
    tests/unit/test_maprotate_rotation.c
    tests/unit/test_autoclose_empty_server.c
    tests/unit/test_round_transition_tick.c
    # The result of a round, as WinBolo.net is told it in server/game_over:
    # the reason and the winning teams for every way a round ends, and the
    # list of every player's stays in the round, leavers included.
    tests/unit/test_game_result.c
    tests/unit/test_reauth_result.c
    tests/unit/test_wbn_deferred_join.c
    tests/unit/test_join_collision.c
    tests/unit/test_base_refuel_timers.c
    tests/unit/test_base_refuel_give.c
    tests/unit/test_lobby_reset_cleanup.c
    tests/unit/test_autolock_on_game_start.c
    tests/unit/test_lobby_transfer_host.c
    tests/unit/test_treegrow_no_sea.c
    tests/unit/test_treegrow_build_target.c
    tests/unit/test_pill_repair_load.c
    tests/unit/test_entity_lifecycle.c
    tests/unit/test_entity_event.c
    tests/unit/test_entity_sync.c
    tests/unit/test_entity_record.c
    tests/unit/test_brain_removed_items.c
    tests/unit/test_btr_container.c
    tests/unit/test_brainrec_split.c
    tests/unit/test_pool_render_host.c
    # The Load Session list's game length (BrainTest's tick-range lookup).
    tests/unit/test_session_ticks.c
    src/braintest/braintest_session_ticks.c
    # The rule that keeps a dead tank off BrainTest's playback map.
    tests/unit/test_braintest_tank_dead.c
    src/braintest/braintest_tank_dead.c
    tests/unit/test_starts_pick_incremental.c
    tests/unit/test_starts_assign_batch.c
    tests/unit/test_starts_open_ideal.c
    tests/unit/test_starts_border.c
    tests/unit/test_start_sides.c
    tests/unit/test_lobby_side_axis.c
    tests/unit/test_lobby_start_shared.c
    tests/unit/test_starts_scatter_separation.c
    tests/unit/test_starts_team_side.c
    tests/unit/test_lobby_team_side_dispatch.c
    tests/unit/test_lobby_default_sides.c
    tests/unit/test_starts_side_integration.c
    tests/unit/test_mod_lobby_starts.c
    tests/unit/test_input_redundancy.c
    tests/unit/test_input_rate_limit_trailer.c
    tests/unit/test_edge_send.c
    tests/unit/test_stall_advance.c
    tests/unit/test_turn_release.c
    tests/unit/test_base_stock_visibility.c
    tests/unit/test_base_half_tick.c
    tests/unit/test_base_death_prediction.c
    tests/unit/test_gunsight_reconciliation.c
    tests/unit/test_tank_alliance_unfielded.c
    tests/unit/test_tank_death_state.c
    tests/unit/test_tank_knockback.c
    tests/unit/test_wsim_hold_push.c
    tests/unit/test_wsim_dodge.c
    tests/unit/test_tank_mine_sweep.c
    tests/unit/test_tank_status_wire.c
    tests/unit/test_voice_flags.c
    tests/unit/test_voice_talking_codec.c
    tests/unit/test_voice_everyone_codec.c
    # game.popup: the body codec, the client's queue and the {QUICK_*}
    # tokens the popup text may carry.
    tests/unit/test_scenario_popup.c
    src/gui/sdl3/tutorial_tokens.c
    # The token parser against untrusted text: malformed braces, the split,
    # a cut inside a UTF-8 character, and a fixed seed of random input.
    tests/unit/test_tutorial_tokens_parse.c
    # The shipped tutorial's text: every language and input inside the
    # server's limits, valid UTF-8, and no brace that is not a key token.
    tests/unit/test_tutorial_text_check.c
    tests/unit/test_voice_talking_set.c
    # The rules event's body codec: every carried rule round-trips field by
    # field, rates a fixed-point scale could not carry survive, and the
    # body's bytes are pinned against a layout written out by hand.
    tests/unit/test_sim_rules_codec.c
    tests/unit/test_fx_viewport_cull.c
    tests/unit/test_sound_delivery.c
    # The Q8 left and right gains a sound's pan and dist turn into: never
    # above unity, centred at north and south, east and west mirrored, and
    # the near/far variant clientSoundDist picks on the SDIST_SOFT edge.
    tests/unit/test_sound_gains.c
    tests/unit/test_view_policy_rects.c
    tests/unit/test_tree_hide.c
    tests/unit/test_lgm_visibility.c
    tests/unit/test_lgm_draw_centre.c
    tests/unit/test_view_state.c
    tests/unit/test_view_target_codec.c
    tests/unit/test_control_event_names.c
    tests/unit/test_view_target_apply.c
    tests/unit/test_view_cycling.c
    tests/unit/test_pill_pos_current.c
    tests/unit/test_viewport_calc.c
    tests/unit/test_overview_map.c
    tests/unit/test_overview_view_policy.c
    tests/unit/test_overview_camera.cpp
    tests/unit/test_overview_fog.cpp
    # The fog of war look the player picks and the road outline one of them
    # draws. Both are header-only arithmetic (fog_look.h, fog_roads.h), so
    # only the test itself is added here; the setting store it also exercises
    # comes in with gfx_settings.c above.
    tests/unit/test_fog_roads.c
    # What Alt+Enter does in a game the server keeps in classic mode;
    # header-only logic (fullscreen_key.h).
    tests/unit/test_fullscreen_key.c
    # When Ctrl+, (Cmd+, on Apple) opens Settings; header-only logic
    # (settings_shortcut.h).
    tests/unit/test_settings_shortcut.c
    # What the lobby's Settings panel greys out and when it may open;
    # header-only logic (settings_locks.h).
    tests/unit/test_settings_locks.c
    # Which status panel draws wait for the frame (status_draw_hold.h) and
    # which slot of the text texture cache a string uses (text_cache_pick.h);
    # both header-only logic.
    tests/unit/test_status_draw_hold.c
    tests/unit/test_overview_hud_layout.cpp
    tests/unit/test_newswire_slide.c
    tests/unit/test_sight.c
    tests/unit/test_sight_shadow.c
    tests/unit/test_sight_shadow_overflow.c
    tests/unit/test_overview_snapshot.c
    tests/unit/test_mapview_sprite_scale.c
    tests/unit/test_mapview_overlay.c
    tests/unit/test_map_colours.c
    tests/unit/test_window_colours.c
    tests/unit/test_map_markers.c
    tests/unit/test_map_terrain.c
    tests/unit/test_mapview_tiles.c
    tests/unit/test_mapview_draw.c
    # Compiles tank_label.c and tank_label_live.c into itself, with voice on
    # as the game clients build them; see the file's header.
    tests/unit/test_tank_label.c
    tests/unit/test_stall_lockout_rebase.c
    # The catch-up loop behind a hitch, driven without a sim through
    # serverTickCatchUp (server_lifecycle.c, in with server_static).
    tests/unit/test_hitch_logged.c
    # wb_log_console: one operator line on stderr and in the log file.
    tests/unit/test_wb_log_console.c
    src/common/wb_log.c
    tests/unit/test_input_catchup.c
    tests/unit/test_input_tick_offset.c
    tests/unit/test_build_harvest_stale.c
    tests/unit/test_lgm_request_valid.c
    tests/unit/test_lgm_quit_pill.c
    tests/unit/test_lgm_start_offset.c
    tests/unit/test_lgm_absent_on_shooter_screen.c
    tests/unit/test_lgm_blast_dead_pill.c
    tests/unit/test_braindbg_round_dir.c
    tests/unit/test_jitter_buffer_grow.c
    tests/unit/test_shell_projection.c
    tests/unit/test_sim_rules.c
    tests/unit/test_obs_events.c
    # The rule list a frontend reads: the names, the classic value behind
    # each one, and what a value does to a rule against that default. The
    # phrase file renders that answer through langGetText, which
    # test_stubs.c provides here, so it compiles in without lang.c.
    tests/unit/test_sim_rules_describe.c
    src/gui/sdl3/sim_rules_phrase.c
    # shell_start_add in the pillbox aim solver's lead.
    tests/unit/test_pill_aim_start_add.c
    # pill_shell_cap and pill_max_shells_at_tank, driven through pillsUpdate.
    tests/unit/test_pill_shell_cap.c
    # pill_aim_iterations: a budget past 255 ends, and a budget of 1 aims at
    # the tank.
    tests/unit/test_pill_aim_budget.c
    # The range behind each rule, against the validator that refuses on it.
    tests/unit/test_sim_rules_range.c
    # A description id per rule, and the range in words. The phrase file above
    # carries the table both accessors read.
    tests/unit/test_sim_rules_desc.c
    tests/unit/test_screen_bullets_build.c
    tests/unit/test_ping_smoother.c
    tests/unit/test_client_timing.c
    tests/unit/test_interp_render.c
    tests/unit/test_interp_respawn_no_death_flash.c
    tests/unit/test_interp_no_stale_flash_after_gap.c
    tests/unit/test_snapshot_compaction.c
    tests/unit/test_log_roundtrip.c
    tests/unit/test_log_dir_path.c
    src/server/server_dedicated_log_path.c
    # Record-and-decode replay fixture and the case that uses it. The
    # fixture is two translation units because the sim headers and the
    # log-viewer headers cannot share one: replay_harness.c records a round
    # and diffs two captures, replay_harness_decode.c reads the .wbv back
    # through the production viewer. replay_harness.h carries the seam.
    tests/unit/replay_harness.c
    tests/unit/replay_harness_decode.c
    tests/unit/test_replay_roundtrip.c
    # Recordings older than the reader that opens them.
    tests/unit/test_replay_version_compat.c
    # The brain recorder's own version check.
    tests/unit/test_brainrec_version.c
    tests/unit/test_brain_record_host.c
    tests/unit/test_brainrec_session_map.c
    # The recorded Dijkstra box (brainrec v8).
    tests/unit/test_brainrec_dij.c
    # Loopback transport tests: real UDP client + server over localhost,
    # sharing the loopback_harness fixture.
    tests/unit/loopback_harness.c
    tests/unit/test_loopback_join.c
    tests/unit/test_loopback_join_loss.c
    tests/unit/test_loopback_lobby_running_loss.c
    tests/unit/test_loopback_quiet_lobby_control_loss.c
    tests/unit/test_loopback_command_liveness.c
    tests/unit/test_loopback_command_rejoin.c
    tests/unit/test_loopback_rejoin_keeps_flags.c
    tests/unit/test_loopback_channel.c
    # A server hitch and its catch-up burst, over an impaired path: the slot
    # it locks out has to start applying real inputs again and keep doing it.
    tests/unit/test_loopback_hitch.c
    tests/unit/test_prediction_slow_tank.c
    # A client-initiated quit while a peer is playing: the peer keeps its
    # session and its inputs keep applying.
    tests/unit/test_loopback_quit_keeps_peer.c
    tests/unit/test_loopback_join_accept_lost.c
    # One running tick's send loop: a raw-socket client past map download is
    # given more reliable game events than one channel frame holds, and every
    # one of them has to leave in that send.
    tests/unit/test_send_multi_frame.c
    # No datagram either end sends over a join, the map download and a minute
    # of play is larger than the send cap, UDP_MAX_SEND.
    tests/unit/test_send_cap.c
    # Joins over ::1, an IPv4 and an IPv6 client in one game, and a join on the
    # IPv4 fallback socket.
    tests/unit/test_loopback_v6.c
    # The server's replies leave from the address each datagram arrived on.
    tests/unit/test_reply_source.c
    # The same tick from the client's side: a burst of best-effort effect
    # events and a voice frame have to be applied at a real client, and a
    # quitting player's ownership burst has to reach the peer.
    tests/unit/test_best_effort_burst.c
    tests/unit/test_player_mute.c
    tests/unit/test_lock_channel.c
    tests/unit/test_loopback_preview.c
    tests/unit/test_loopback_brain_docs.c
    tests/unit/test_loopback_bot_pool.c
    tests/unit/test_loopback_download.c
    tests/unit/test_loopback_map_change.c
    tests/unit/test_loopback_entity_change.c
    # A scenario's changeover from a connected client: the pillbox a human
    # holds keeps its owner while a held seat is fielded and taken off again,
    # with no full sync in the middle to cover a migration.
    tests/unit/test_loopback_scenario_seat.c
    # A pillbox change whose update is lost on the wire: the next pill list
    # puts the client right, well before the next full sync.
    tests/unit/test_loopback_pill_list.c
    # A second player joining a lobby full of bots: the join replay's control
    # burst against the control channel's window.
    tests/unit/test_loopback_join_burst.c
    # The rules table over the wire: a mid-round change reaching a connected
    # client, a joiner arriving on the changed table, a server-only rule
    # publishing nothing, and a new table clamping what the client holds.
    tests/unit/test_loopback_sim_rules.c
    # A builder walled in behind his own tank while a pillbox shoots at it,
    # over a lagged link and a clean one.
    tests/unit/test_lgm_under_fire.c
    # The server rewinding a builder when a shell goes off near him.
    tests/unit/test_lgm_kill_rewind.c
    # The client's own check of the rules table before it keeps one.
    tests/unit/test_sim_rules_client_check.c
    # The sixteen pillbox pictures against a pill armour cap above 15.
    tests/unit/test_pill_armour_scale.c
    tests/unit/test_pill_base_anger.c
    tests/unit/test_loopback_map_cull.c
    tests/unit/test_sound_delivery_wire.c
    tests/unit/test_view_ally_loopback.c
    tests/unit/test_loopback_upload.c
    tests/unit/test_script_upload.c
    tests/unit/test_lobby_script_rows.c
    tests/unit/test_gate1_integration.c
    tests/unit/test_interp_jitter_e2e.c
    tests/unit/test_join_version_gate.c
    tests/unit/test_join_ask_rejoin.c
    tests/unit/test_join_locked_rejoin.c
    tests/unit/test_join_rate_limit.c
    # A password-protected server: the INFO ping flag, the incorrect-password
    # reject's langid at the client, and a join with the right password.
    tests/unit/test_loopback_password.c
    tests/unit/test_cookie_handshake.c
    tests/unit/test_map_amp_gate.c
    tests/unit/test_map_reask_throttle.c
    tests/unit/test_map_resync.c
    tests/unit/test_map_compress_roundtrip.c
    tests/unit/test_map_shadow.c
    tests/unit/test_resync_finalize.c
    tests/unit/test_conn_migration.c
    tests/unit/test_viewtick_rewind.c
    # mDNS discovery: unicast-loopback round-trip through the real advertiser
    # builder + browser parse path (no multicast socket).
    tests/unit/test_mdns_discovery.c
    tests/unit/test_mdns_view_txt.c
    # Wire-codec corpus: the tap sink, the fast differential test (reads
    # committed fixtures), and the on-demand capture generator (uses the
    # loopback harness above).
    tests/unit/wire_corpus.c
    tests/unit/test_wire_corpus.c
    tests/unit/test_wire_corpus_capture.c
    # ChannelMux reliability primitive: the off-socket loss/reorder/dup/
    # window/boundary matrix (two muxes + an in-test frame shuttle).
    tests/unit/test_channel_mux.c
    # Spectator delayed-stream ring buffer: segmentation across a game-tick
    # reset, keyframe-at-segment-start, mid-interval seek + forward replay,
    # segment isolation, previous-generation read, cold start and the
    # retention window boundary, all driven with synthetic byte payloads.
    tests/unit/test_spectator_ring.c
    # Spectator ring records without a .wbv log: a registered ring driven by the
    # normal serverSimTick (logWriteTick) populates and a delay-0 seek returns a
    # seed, with no logStart and no .wbv file — the real (non-recording) server
    # path that the logStart-based ring tests hid.
    tests/unit/test_spectator_ring_nolog.c
    # Spectator replay translator: ring keyframe / event-tick records ->
    # the LOG_*-marked plaintext byte stream + synthesized v2 header, proven
    # byte-for-byte and by decoding a real translated keyframe through
    # lv_screenLoadFromStream.
    tests/unit/test_spectator_replay.c
    # Spectator config plumbing: -maxspectators / -specdelay flow through
    # ServerInstanceConfig into the sim and back via the getters.
    tests/unit/test_spectator_config.c
    # Spectator JOIN handshake: a JOIN_FLAG_SPECTATOR join registers a tankless
    # viewer (slot 0xFF, no tank slot) under the maxSpectators cap.
    tests/unit/test_spectator_join.c
    # Spectator roster publish: the server broadcasts CTRL_SPECTATOR_SLOT to
    # player clients on spectator join/leave and catch-up-sends the roster to a
    # newly-joined player; verified through the real client apply path.
    tests/unit/test_spectator_roster_publish.c
    # CTRL_SPECTATOR_SLOT body-codec round-trip: encode/decode the per-spectator
    # roster event through the body tables, including the out-of-range rejection.
    tests/unit/test_spectator_slot_codec.c
    # CTRL_SPECTATOR_CHAT body-codec round-trip: encode/decode the spectator
    # lobby-chat event through the body tables, including the empty/max-length
    # messages and the out-of-range specIdx / msgLen-overrun rejections.
    tests/unit/test_spectator_chat_codec.c
    # CTRL_STATS_SEED body-codec round-trip: encode/decode the mid-round live
    # scoreboard seed through the body tables, including the full roster, the
    # zero-row minimum, and the truncated / bad-slot rejections and the clamp.
    tests/unit/test_stats_seed_codec.c
    # Spectator-chat routing: a published CTRL_SPECTATOR_CHAT reaches a player
    # bus subscriber and a live spectator (allowlist); broadcast CTRL_CHAT
    # reaches the spectator; team/unicast CTRL_CHAT does not.
    tests/unit/test_spectator_chat_routing.c
    # Spectator-chat replay emission: serverSimReceiveSpectatorChat writes a
    # log_SpectatorChat (specIdx + message) into the recording .wbv stream.
    tests/unit/test_spectator_chat_log.c
    # Lobby-chat catch-up buffer: broadcast + spectator chat captured in
    # lobby/countdown, cleared at game start, capped, and re-delivered by
    # serverSimReplayLobbyChat at the spectator drain-flip (fresh joins none).
    tests/unit/test_spectator_chat_catchup.c
    # Spectator connect — client side: the real client transport connecting with
    # the spectator flag lands in CLIENT_CONNECT_SPECTATING (tankless, awaiting
    # seed), consuming no tank slot and starting no map download.
    tests/unit/test_spectator_connect.c
    # Spectator live-lobby control intake — client side: a tankless spectator
    # (myPlayerNum 0, aliasing real slot 0) fed the allowlisted lobby control
    # bus populates its mirror without mis-attributing slot 0 to the viewer.
    tests/unit/test_spectator_client_lobby_intake.c
    # Spectator command isolation: a tankless viewer's broadcast chat is accepted
    # and round-trips into its lobby log, while its non-chat lobby/gameplay
    # commands have no server-state effect (client guards refuse to originate
    # them; the dispatcher guard rejects an out-of-range sender slot).
    tests/unit/test_spectator_command_reject.c
    # Spectator lobby read-only invariant: a tankless viewer fires every guarded
    # clientSimNetSend* mutation path and the seated lobby is wholly untouched —
    # the client-side send-suppression backstop (dialog rendering is human-tested).
    tests/unit/test_spectator_lobby_readonly.c
    # Spectator feed capture — client side: a real spectator client over loopback
    # captures the CHANNEL_BULK seed + ordered forward records into the ClientSim
    # feed (record header stripped, order preserved), exercising the ack-emitter
    # gate fix end-to-end.
    tests/unit/test_spectator_capture.c
    # Spectator replay-log events: serialize round-trip of the Joined/Left/Chat
    # kinds over the v2 framed .wbv stream, plus loopback emission of Joined on
    # a spectator join and Left on its timeout.
    tests/unit/test_spectator_log.c
    # Spectator seed transfer: a connected spectator on a recording-ring server
    # gets the delayed keyframe at head - delay armed as a BULK_KIND_SPEC_SEED
    # transfer whose blob is byte-equal to the ring keyframe at that delay.
    tests/unit/test_spectator_seed.c
    # Live-lobby spectator control bus: lobby subscribe + sync replay,
    # serverSpectatorDeliverControl allowlist, subscriber capacity, and the
    # spectator-roster enumerator + fan to live spectators.
    tests/unit/test_spectator_live_bus.c
    # Live↔delayed cutover for spectators: the anti-cheat boundary at game
    # start (a live spectator is unsubscribed before any running-state publish,
    # so it receives zero running control) and the drain-then-flip back to the
    # live lobby once the delayed game is fully watched.
    tests/unit/test_spectator_cutover.c
    # Dual-mode spectator session: the client live-lobby bit is seeded from the
    # accept mode byte, flips to delayed when the feed begins at game start, and
    # back to live when lobby control resumes after the delayed game drains.
    tests/unit/test_loopback_spectator_lobby.c
    # Bulk-transfer framing on CHANNEL_BULK: stream-header round-trip,
    # byte-identical blob reassembly under loss, header robustness,
    # pipelining and the send-side serializer guard.
    tests/unit/test_bulk_transfer.c
    # Round-log transfer: the BULK_KIND_ROUND_LOG stream header at the extremes
    # the transfer uses, the realignment a rejected stream must leave behind,
    # and the loopback refusal a server with no RoundLogSource answers with.
    tests/unit/test_round_log.c
    # Send-side overflow guards on channelStreamSend / bulkSenderBegin: a
    # wrap-prone length is rejected with no state change.
    tests/unit/test_overflow_guards.c
    # CTRL_CHANNEL_RESET: body-codec round-trip and the per-client game-start
    # baselines transportUdpServerOnGameStart sends across two fabricated slots.
    tests/unit/test_channel_reset.c
    tests/unit/test_packet_type_names.c
    # The punch address body (PACKET_PUNCH_*6) and the joiner's punch request,
    # the server's handling of both notify and probe-reply forms, and the
    # IPv6-only reachability status.
    tests/unit/test_punch_addr.c
    # Smart-ping pure headers — the chord packing and its exact-modifier
    # match rule, the pie's slice selection (dead zone and the wrap at the
    # top), and the off-screen edge marker on all four borders and at a
    # corner. No SDL window, no game.
    tests/unit/test_ping.c
    tests/unit/test_scenario_marker_ground.c
    # The CMD_PING arm in server_command_dispatch.c: its state and range
    # gates, the per-player rate limit, the GameEvent it builds, and the
    # team-only delivery predicate both snapshot filters share.
    tests/unit/test_ping_dispatch.c
    # The two pure curves the world marker is drawn from: the three-flash
    # blink in ping_kinds.h and the arrival ring's close/pulse in
    # ring_band.c. Both take a ping's age and nothing else.
    tests/unit/test_ping_marker_anim.c
    # ringAnimAt, for the test above. A leaf under the "Linked GUI sources"
    # rule in docs/architecture/testing.md: plain SDL, no ImGui, and it opens no
    # window, renderer or device of its own.
    src/gui/sdl3/ring_band.c
    # The log_GameSettings blob: the dedicated log's writer and the log
    # viewer's decode over the same bytes, old payload lengths included.
    tests/unit/test_game_settings_blob.c
    # Smart ping over the wire: the full client -> server -> client path on the
    # real loopback UDP transport, driven through serverInstanceTick so the
    # per-frame event-buffer clear that drops a networked ping is exercised.
    tests/unit/test_ping_network.c
    # Generated lang-name table: K_LANG_NAME_TABLE_SIZE vs the real array
    # length, strict bsearch sort order, and name round-trips — pins the
    # off-by-one that crashed resolveName's bsearch on startup.
    tests/unit/test_lang_name_table.c
    # Random map Size control and the Map Maker presets: Size bounds and
    # seed suffix, same map for the same seed, counts, bounds and reach.
    tests/unit/test_mapgen_maker.c
    # What a quit inside a dialog means, and where it goes. The same
    # decision is made in eleven dialog poll loops with nothing to check
    # that a new one makes it; telling a real close request from the one
    # the gamepad's B button forges is the difference between cancelling a
    # dialog and ending the application under the player.
    tests/unit/test_dialog_quit.c
    # dialogQuitClassify and the handler registration, for the test above. A
    # leaf under the "Linked GUI sources" rule in docs/architecture/testing.md:
    # plain SDL, no ImGui, and it opens no window, renderer or device.
    src/gui/sdl3/dialogs/dialog_quit.cpp
    # Bot difficulty plumbing: the "difficulty=<word>" BRAIN_INIT_ARG token
    # assembly (whole-token-or-nothing when the buffer is tight) and the
    # difficulty <-> word round trip -difficulty and the preference share.
    tests/unit/test_bot_init_arg.c
    # River tile lookup: ROAD must read as "the river continues" in all four
    # RIVER_END arms (a bridge on a river cross drew corner pieces).
    tests/unit/test_screencalc_river.c
    # The tank and builder lists: the log viewer's extra fields, set on the
    # entry added last, and the name cut to fit an entry.
    tests/unit/test_screen_lists.c
    tests/unit/test_client_type.c
    # A downloaded map's bases/pillboxes/starts are memcpy'd from the wire, so
    # the file-load setters' per-field clamps never run on that path.
    tests/unit/test_map_load_validate.c
    # The client's tank and lgm live at its slot index; a second JOIN_ACCEPT
    # with a different slot has to carry them across rather than read slot 0.
    tests/unit/test_client_slot_reassign.c
    tests/unit/test_wire_player_bounds.c
    tests/unit/test_control_overflow_disconnect.c
    # Mid-sim-frame player removal vs the arrays simRunHalfStep snapshots for
    # its world update — the high-ping kick crash (shellsUpdate NULL lgm slot).
    tests/unit/test_ping_kick_teardown.c
    # tkExplosionUpdate's lgm/tank index pairing over the compacted per-player
    # arrays, plus the small-explosion sweep's off-by-one.
    tests/unit/test_tkexp_lgm_pairing.c
    # A shell that hits a tank blows up at the hit tank's present position
    # plus the shell's offset from the rewound hit point, not at the shell,
    # which a lag-compensated test leaves behind the tank.
    tests/unit/test_tank_blast_at_tank.c
    # How the early own shell blast matches the server's explosion and sound
    # of the same shell (test_early_blast.c).
    tests/unit/test_early_blast.c
    # tank_hit_sets_off_mines: whether a shell that hits a tank sets off the
    # mines on its square.
    tests/unit/test_tank_hit_mines.c
    # man_dead_pill_terrain_speed: the builder's speed on the square of a
    # dead pillbox.
    tests/unit/test_man_dead_pill_speed.c
    # status_base_pick: the base whose stock the status panel and the 3D
    # view's stock bars show (test_status_base.c).
    tests/unit/test_status_base.c
    # The map editor's undo stack and symmetry operations, plain C over the
    # map struct, so they compile in here as they stand. The ground heights
    # cases (test_mapeditor_height.c, with WINBOLO_HEIGHTS) and the case for a
    # build without them (test_heights_off.c) both use them.
    src/mapeditor/mapeditor_undo.c
    src/mapeditor/mapeditor_symmetry.c
    # The brush stamp, the tools the 3D preview takes clicks for and what it
    # marks on the ground, header-only.
    tests/unit/test_mapeditor_brush.c
    # lgm_helicopter_speed: the parachute flies the rule's own speed on
    # every heading, and the rule takes a fraction.
    tests/unit/test_lgm_parachute_speed.c
    # lgm_blast_shape: the open-ground area round an explosion that kills a
    # builder.
    tests/unit/test_lgm_blast_shape.c
    tests/unit/test_teleport_clears_rewind.c
    tests/unit/test_shell_rewind_rules.c
    tests/unit/test_input_gate.c
    tests/unit/test_input_source.c
    src/gui/sdl3/input_source.c
    tests/unit/test_key_claims.c
    tests/unit/test_server_address_parse.c
    # The IPv4/IPv6 address type and resolver in bolo_addr.h, header-only.
    tests/unit/test_bolo_addr.c
    # The map chooser's "Scenarios only" row test, header-only.
    tests/unit/test_map_chooser_scenario_filter.c
    # The background game's map name test (tutorials never picked), header-only.
    tests/unit/test_bg_map_pick.c
    # When a scenario popup may open (the first look at the map), header-only.
    tests/unit/test_popup_first_look.c
    # Skin asset reads: a directory, a flat zip and a zip wrapped in one
    # top-level folder must resolve the same relative names to the same
    # bytes.
    tests/unit/test_skin_source.c
    # A skin's look of the 3D view's world: the palette, the named materials
    # and the view's blurs a skin may choose.
    tests/unit/test_skin_scene3d_look.c
    # A skin's buildings: its [Scene3dBuildings] rules and its building
    # pieces, read by the skin and taken by the ground.
    tests/unit/test_scene3d_pieces.c
    # A skin's ground cover: its [Scene3dCover] ways and its cover pieces,
    # taken by the ground, and the built-in cover built as pieces.
    tests/unit/test_scene3d_cover.c
    # The rest of a skin's world: its sky, its trees and its effects'
    # colours.
    tests/unit/test_scene3d_world_look.c
    src/gui/sdl3/skin_source.c
    src/gui/sdl3/skin_scene3d.c
    src/gui/sdl3/gfx_settings.c
    # The skin and Tile Detail read out of WinBolo.json.
    tests/unit/test_gfx_prefs.c
    src/gui/sdl3/gfx_prefs.c
    # Which densities a skin serves and what each Tile Detail mode picks.
    # Needs the tile loader itself, which no other unit test pulls in.
    tests/unit/test_skin_density.c
    src/gui/sdl3/tileloader.c
    # Crater tile lookup over all sixteen neighbour patterns and the sprite
    # slots the pieces draw from, and the Log Viewer's map giving the same
    # pieces.
    tests/unit/test_screencalc_crater.c
    tests/unit/test_lv_crater_pieces.c
    # The colour left under the built sheet's transparency, and the bleed
    # that takes it out. Runs on the real data/svg art beside the binary.
    tests/unit/test_sheet_bleed.c
    # The texel ring around a sprite slot: clean on the padded atlas the
    # sprite drawers sample, and what the packed sheet has there instead.
    tests/unit/test_sprite_atlas.c
    src/gui/sdl3/sdl_bmp.c
    # Which of <name>.wav and <name>_0.wav .. <name>_9.wav a source holds,
    # and the compaction that leaves the members which decoded contiguous.
    # Name arithmetic only: no audio device, and it opens no file.
    tests/unit/test_sound_variants.c
    src/gui/sdl3/sound_variants.c
    # The skin checker (tools/skin_check_core.c, which SkinCheck is built
    # from): its names held to the game's, and its verdicts on skins with
    # known faults.
    tests/unit/test_skin_check.c
    tools/skin_check_core.c
    # One slot's samples scaled by its left and right gains into the mix
    # accumulator, including a slot that resumes partway through a frame.
    # Integer arithmetic only: no audio device.
    tests/unit/test_sound_mix.c
    src/gui/sdl3/sound_mix.c
    # The Workshop sync over item folders a case builds: what a folder holds,
    # what is copied and indexed, and what is removed. The Steam calls are
    # replaced by a source table, and the stub wrapper links the rest.
    tests/unit/test_workshop_sync.c
    src/gui/sdl3/workshop_sync.c
    # What the Settings dialog's Workshop section reads and writes: a map's
    # packed scenario, a loose script packed for publishing, the sync's index
    # in id order, and the author on a local listing row.
    tests/unit/test_workshop_publish.c
    # The Bolo pascal-string reader in both places it is implemented —
    # src/bolo/util.c and the log viewer's own copy.
    tests/unit/test_pascal_string.c
    # Operator console command parsing, driven through ServerConsoleOps
    # with recording callbacks instead of a live server (server_console.c
    # itself comes in with server_static).
    tests/unit/test_server_console.c
    tests/unit/test_sim_pause.c
    # -pausewhenempty's new game after the empty time, through
    # serverInstanceTick with no network.
    tests/unit/test_pause_when_empty_reset.c
    tests/unit/test_pause_state_codec.c
    # The Pauses per player setting: the server's range, the lobby setting
    # and its byte to the client, and the recorded game settings; and a
    # player's own pause of the game under it.
    tests/unit/test_player_pause.c
    # The due rule of a queued -cmd-stdin line, which WinBoloDS and
    # WinBoloHeadless --server share: every line is due while the game is
    # paused.
    tests/unit/test_cmd_stdin.c
    src/headless/cmd_stdin.c
    # The T1 memory accessors on server_sim.h that the client's System Info
    # panel reads: the process figures, each bot's Lua heap and the world
    # list counts of a hosted sim.
    tests/unit/test_memory_info.c
    # Lua collection after the think, in the time left before the deadline
    # (src/bolo/brain_gc.c), on bare lua_States.
    tests/unit/test_brain_gc.c
    # Compiled standalone (libcurl-free) so the bearer-state, news-parser
    # and country-cache tests can link without dragging the rest of
    # winbolonet_core into the test binary. The test_stubs.c stubs cover
    # the other winbolonet_* functions; these TUs only add the bearer,
    # country-cache and parser surfaces.
    src/winbolonet/wbn_bearer.c
    src/winbolonet/wbn_country_cache.c
    src/winbolonet/wbn_news_parser.cpp
    # The overview's camera maths, its fog mask, the in-window HUD geometry
    # and the sprite placement arithmetic behind mapview.c's drawers, with
    # test_overview_camera.cpp / test_overview_fog.cpp /
    # test_overview_hud_layout.cpp / test_mapview_sprite_scale.c exercising
    # them directly. Like the other src/gui/sdl3 files in this target they
    # are leaves a test can call with no display attached: no ImGui, and no
    # window, renderer or device of their own. The overview's drawing half
    # (overview_view.cpp) stays out. They keep the gui profile's
    # public-only access rather than borrowing this target's T2;
    # docs/architecture/testing.md carries the rule a file has to
    # meet to be added here, and when the exception lapses.
    #
    # sprite_positions.c qualifies on the same footing as the other three:
    # its includes are the tile atlas coordinates, tilenum.h, global.h and the
    # GfxAnimSmoothness enum, and its functions are float arithmetic over
    # their arguments. It is the file the log viewer already links on its
    # own for the atlas table.
    src/gui/sdl3/overview_camera.cpp
    src/gui/sdl3/overview_fog.cpp
    src/gui/sdl3/overview_hud_layout.cpp
    src/gui/sdl3/sprite_positions.c
    # newswire_slide.c qualifies too: stdint and stdbool, and arithmetic on
    # the times it is given.
    src/gui/sdl3/newswire_slide.c
    # map_colours.c qualifies on the same footing: its includes are SDL3 for
    # the colour types, tilenum.h and global.h for the tile numbers, and
    # skin_source.h to read a skin's [MapPalette] — whose skin_source.c this
    # target already builds for its own tests — and its functions are a tile
    # number in and a colour out. test_map_colours.c drives it directly.
    src/gui/sdl3/map_colours.c
    # window_colours.c on the same footing: SDL3 for the colour type and
    # skin_source.h for a skin's [WindowPalette]. test_window_colours.c
    # drives it directly.
    src/gui/sdl3/window_colours.c
    # map_markers.c draws over those colours with plain SDL and ring_band.c,
    # which this target already has. test_map_markers.c asks it how far the
    # tank triangle reaches; nothing here draws one.
    src/gui/sdl3/map_markers.c
    # mapview.c and map_terrain.c qualify on the same footing as map_markers.c:
    # neither has a window, renderer or device of its own, and each draws
    # with the SDL_Renderer it is handed. map_terrain.c is the map views'
    # ground, drawn from the tile sheet or in the flat colours above, and
    # test_map_terrain.c draws it into a software renderer on a surface.
    # mapview.c's other calls are the screen lists and screencalc.c in
    # bolo_static, the ServerSim readers in the server library, and
    # gfx_settings.c, tileloader.c and sprite_positions.c, which this target
    # already builds.
    src/gui/sdl3/mapview.c
    src/gui/sdl3/map_terrain.c
    # news_image_budget.cpp qualifies too: it is the news image cache's
    # eviction rule over URLs, byte counts and frame numbers, with no SDL,
    # no ImGui and no textures. test_news_image_budget.cpp drives it.
    src/gui/sdl3/news_image_budget.cpp
    # The threaded news fetcher itself (not just the pure parser): the
    # free-during-fetch lifetime test drives its real worker thread. Its
    # network GET is reached through a test seam, so no libcurl is pulled in
    # (test_stubs.c owns the wbn_api_get link-time default).
    src/winbolonet/wbn_news.cpp
    src/winbolonet/wbn_prefs_sync.c
    src/winbolonet/wbn_serverlist.c
    src/winbolonet/wbn_map.c
    # transport_udp_client.c stays per-target because of HAVE_STEAM
    # gating (it's excluded from bolo_static for that reason). Linked
    # here without HAVE_STEAM so client_net.c's transportUdpClient*
    # references resolve — the tests never run the UDP code path.
    src/bolo/transport_udp_client.c
    # transport_udp_common.c is also compiled per-target so this target's
    # WB_WIRE_CORPUS_CAPTURE reaches its WIRE_CORPUS_TAP calls; bolo_static
    # ships it without the flag. This object provides every transport_udp_common
    # symbol, so bolo_static's copy is not pulled from the archive (no
    # duplicate symbols). The file references no bolo_static-only define, so the
    # per-target build is behaviourally identical bar the tap.
    src/bolo/transport_udp_common.c
    # server_stubs.c (transportUdpServer* / serverLifecycle* stubs)
    # is intentionally NOT linked here: server_static (linked below)
    # provides the real transport_udp_server.c and server_lifecycle.c
    # bodies, and stubbing them too would collide at link time. The
    # client-side hooks server_lifecycle.c still references but
    # server_static doesn't own (winbolonet* in src/winbolonet/,
    # natPortMap* in src/bolo/nat_portmap.c) stay stubbed in
    # test_stubs.c — acceptRemoteClients=false keeps them off the
    # tick-time call paths.
    # .wbv reader gate: load the committed v1/v2 fixtures through the
    # production log-viewer reader (test_wbv_reader.c), and the on-demand
    # writer-drive that (re)generates the v2 fixture (test_wbv_v2_capture.c).
    tests/unit/test_wbv_reader.c
    tests/unit/test_wbv_v2_capture.c
    # Recorded headless runs: each committed <name>.wbv is decoded through
    # the viewer and its summary compared with <name>.summary; the same
    # file holds the on-demand capture that rewrites those summaries.
    tests/unit/test_wbv_fixture_summaries.c
    # wbvsummary's summary.json and tracks.json against the committed goldens,
    # with the privacy, map hash, limit and truncation checks.
    tests/unit/test_wbv_summary_json.c
    # wbvsummary on hand-built recordings; it includes lv_summary.c to reach
    # its static functions, so lv_summary.c is not listed on its own.
    tests/unit/test_wbv_summary_cases.c
    # wbvsummary --map against the game's own map loader: a map file the
    # loader moves and takes items off must hash as the game's loaded map.
    tests/unit/test_wbv_summary_map_loader.c
    src/tools/wbvsummary/write_outputs.c
    tests/unit/test_attribution_reader.c
    # The formats' little-endian fields (byte_order.h), pinned through their
    # writers and readers.
    tests/unit/test_byte_order.c
    # Calibration anchor walk: synthetic v2 logs prove the highlight
    # clip-time fit resolves base cells from the log's own snapshots
    # (test_lv_calibration.c).
    tests/unit/test_lv_calibration.c
    # The lag view's shell owner matcher against the game's shell code
    # (test_lv_shell_owner.c).
    tests/unit/test_lv_shell_owner.c
    # The lag view's early blast toggle (test_lv_early_blast.c).
    tests/unit/test_lv_early_blast.c
    # The 3D view's tanks turning between recorded directions (test_lv_turn_track.c).
    tests/unit/test_lv_turn_track.c
    # The Server Check of the hit boxes (test_lv_server_check.c).
    tests/unit/test_lv_server_check.c
    # Log viewer snapshot index: time lookups and a ten-day log's worth of
    # entries (test_lv_snapshot_index.c).
    tests/unit/test_lv_snapshot_index.c
    # Log viewer load results pinned on the committed .wbv fixtures
    # (test_lv_load_walk.c).
    tests/unit/test_lv_load_walk.c
    # The Log Viewer's 3D view feed works its squares out again only when
    # they change (test_lv_scene_feed.c).
    tests/unit/test_lv_scene_feed.c
    # Log viewer events panel list: replays after a seek back and pinned
    # lines (test_lv_event_list.c).
    tests/unit/test_lv_event_list.c
    # The WinBolo.net game search's conditions, addresses and answers
    # (test_wbn_game_search.c).
    tests/unit/test_wbn_game_search.c
    # The focus outline's key rule: the first Enter, Space or arrow with the
    # outline hidden only shows it (test_nav_outline.cpp).
    tests/unit/test_nav_outline.cpp
    # The Settings window's rows: one x and width for every control, the
    # name ticking its box, the narrow stacked form and the up/down order
    # (test_settings_rows.cpp, header-only imgui_settings_rows.h).
    tests/unit/test_settings_rows.cpp
    # The random map options: no two controls share an ID in any language
    # (test_mapgen_imgui_ids.cpp).
    tests/unit/test_mapgen_imgui_ids.cpp
    # The Controller Disconnected box and the tutorial message come back after
    # another popup took their place (test_popup_reshow.cpp).
    tests/unit/test_popup_reshow.cpp
    # Selecting and copying the lobby chat history (test_lobby_chat_select.cpp).
    tests/unit/test_lobby_chat_select.cpp
    # The game browser's server version test (browser_version.h) and the
    # protocol bytes from WINBOLO_VERSION (test_browser_version.c).
    tests/unit/test_browser_version.c
    # Recap clip GIF length and timeline sync, and the GIF gallery's metadata
    # files and newest-first scan, the gallery text fill and the capped preview
    # decode (test_clip_gif_core.c).
    tests/unit/test_clip_gif_core.c
    # Replay camera range: the load's 127,127 default, a highlight jump, a
    # grid that grew and the raw setter all keep the view's far edge at 255
    # on a grid wider than half the map (test_lv_camera.c).
    tests/unit/test_lv_camera.c
    # On-demand generator for the committed real ring-seed fixture
    # (spectator_seed.bin): captures a ServerSim ring keyframe with no trailing
    # data for test_spec_seed_load_real (test_spectator_seed_capture.c).
    tests/unit/test_spectator_seed_capture.c
    # Blocks-level append-fed stream source: drives blocks.c's no-zip path.
    tests/unit/test_blocks_stream.c
    # Viewer-side decode of per-tank stocks: hand-built snapshot player blocks
    # (with and without the stock bytes) and a log_TankSetStock record, through
    # lv_specSeedLoad / lv_specRecordPump.
    tests/unit/test_lv_tank_stocks.c
    # The viewer reading a recording it cannot trust: item counts past the
    # arrays, an entity removal past the array, a server line to a slot past
    # the roster, a modifiers blob of the wrong length.
    tests/unit/test_lv_hostile_records.c
    # The rule names and the panel parser the standalone and wasm viewers
    # compile in: a rule's name from its index and back, and a two-primitive
    # list through scnPanelParse.
    tests/unit/test_lv_sim_rules_names.c
    # The scripted game type through the viewer: the .wbv header byte of a
    # recorded round, and byte 7 of a hand-written settings payload.
    tests/unit/test_lv_scripted_game_type.c
    # The scripts.json member a scripted round's recording carries, read
    # back with minizip, and the writer that builds it.
    tests/unit/test_scripts_record.c
    # The viewer reading that member into LvScripts. The scripted round it
    # reads is recorded by lv_scripts_fixture.c, on the sim side of the
    # two-world split replay_harness.h describes.
    tests/unit/test_lv_scripts_json.c
    tests/unit/lv_scripts_fixture.c
    # The viewer's rules at the playhead: rule changes collected at load,
    # LvRules after a seek, hostile records and the pill picture's cap.
    tests/unit/test_lv_rule_changes.c
    # The viewer's scenario panels, scores, announcement and markers at the
    # playhead: a hand-written log seeked both ways, hostile records, a
    # recorded scripted round and a plain one, the panel row a followed
    # player sees and each slot's team from log_TeamSet.
    tests/unit/test_lv_presentation.c
    # The server's game tick at the playhead: anchors from log_ServerTick and
    # the writer ticks counted between them, hostile records, an old
    # recording, a live feed and a recorded round.
    tests/unit/test_lv_server_tick.c
    # Where the viewer draws a declared region on the overview and the game
    # view (lv_region_rect.h, header only).
    tests/unit/test_lv_region_rect.c
    # How the viewer's window is shared between the map and the sidebars
    # (lv_dock_fit.h), and the text the sidebar layout is saved as
    # (lv_dock_layout.h). Both header only.
    tests/unit/test_lv_dock_fit.c
    # Where slot n of a status panel sits, the one sum the game's renderer
    # and the web Log Viewer both use (src/gui/status_grid.h, header only).
    tests/unit/test_status_grid.c
    # Which icon a slot of the viewer's HUD panel shows, how its three grids
    # are laid out, and its colour sums (lv_hud.h, header only).
    tests/unit/test_lv_hud.c
    # The viewer's tanks in a skin's own art: which pixels take a team's
    # colour (lv_tank_recolour.h, header only).
    tests/unit/test_lv_tank_recolour.c
    # The viewer's pillboxes and bases in a skin's own art: which columns
    # are the skin's and how a row of them is painted (lv_item_recolour.h,
    # header only).
    tests/unit/test_lv_item_recolour.c
    # The table of the viewer's Overview panel: which team's row a pillbox
    # or a base is counted in (lv_overview.h, header only).
    tests/unit/test_lv_overview.c
    # The viewer's Tank panel: which tank it shows and how tall a gauge is
    # drawn (lv_tank_status.h, header only).
    tests/unit/test_lv_tank_status.c
    # The bars the viewer draws over each tank: where they go, how full
    # they are and their colours (lv_tank_bars.h, header only).
    tests/unit/test_lv_tank_bars.c
    # The hit areas the viewer draws round each tank and each builder: the
    # engine's own rules (lv_hitbox.h and hit_rules.h, header only).
    tests/unit/test_lv_hitbox.c
    # The frames the viewer notes a shell's hit on a square or a pillbox's
    # death on, read from a recording's map changes and health records.
    tests/unit/test_lv_hitbox_stamps.c
    # The hit rules the engine and the log viewer share (hit_rules.h).
    tests/unit/test_hit_rules.c
    # A click on a tank on the viewer's map: which tank a point is on and
    # the mark round the selected one (lv_tank_pick.h, header only).
    tests/unit/test_lv_tank_pick.c
    # The viewer's aids for recording the screen: the lines Shift and a drag
    # draw on the map (lv_marks.h) and -size WxH (lv_window_size.h). Both
    # header only.
    tests/unit/test_lv_marks.c
    # A sidebar of the viewer whose unused part is clear: where its panels
    # go, the clear part, the map under it and the preference text
    # (lv_dock_clear.h, header only), and the arrangement a new user starts
    # with (lv_dock_default.h, header only).
    tests/unit/test_lv_dock_clear.c
    # The viewer's text dump of a recording around one tick (lv_dump.c): a
    # recorded round dumped with the production decoder.
    tests/unit/test_lv_dump.c
    # The map the viewer writes for a single-player game (lv_spmap.c): the
    # owner rules, and a recorded round read back with mapRead.
    tests/unit/test_lv_spmap.c
    # A pillbox a tank carries: the getter says so, and the single-player
    # map leaves it out (pillbox.c, lv_spmap.c).
    tests/unit/test_lv_pill_carried.c
    # The map place of a captured or stolen pillbox's line and of a lost
    # builder's line (pillbox.c, players.c).
    tests/unit/test_lv_event_places.c
    # The events panel's kind names and the search that places its "now"
    # divider (lv_event_kind.h, header only).
    tests/unit/test_lv_event_kind.c
    # The event markers of the viewer's seek slider: where a time is on the
    # slider, which markers become one, and the saved list of chosen kinds
    # (lv_event_overlay.h, header only).
    tests/unit/test_lv_event_overlay.c
    # Which parts of the viewer a frame of the overview draws, for a log
    # file and for a live feed (lv_panel_set.h, header only).
    tests/unit/test_lv_panel_set.c
    # The Chat panel: its fade by replay time and the lines it lists
    # (lv_chat_view.h, header only), and the chat parts of a line of the
    # events list (lv_event_list.c).
    tests/unit/test_lv_chat_view.c
    # The offensive word filter (src/bolo/word_filter.c, in bolo_static): the
    # matching rules, the languages, the generated table, the game's own
    # text in every translation, and the message window.
    tests/unit/test_word_filter.c
    # The viewer's playback times as text, to the hundredth of a second, and
    # the ring flashed on the map round an event's place (lv_time_fmt.h,
    # lv_event_flash.h, header only).
    tests/unit/test_lv_time_fmt.c
    # Where the viewer's map is when a log is first shown: the box round
    # everything that is not deep sea, and the zoom it is shown at
    # (lv_first_view.h, header only).
    tests/unit/test_lv_first_view.c
    # The lobby replay's view switch and who has its camera
    # (lobby_reel_view.h, header only).
    tests/unit/test_lobby_reel_view.c
    # The schedule of the animation of the viewer's Rewind and Fast Forward:
    # how many steps, the log time of each and which is due when
    # (lv_jump_anim.h, header only).
    tests/unit/test_lv_jump_anim.c
    # The base the viewer's Tank panel shows under the gauges: picked as
    # the game picks it, and its bars (lv_base_near.h, header only).
    tests/unit/test_lv_base_near.c
    # The builder marker over each tank on the viewer's map: where it goes,
    # the arrow's direction, the countdown and the table of the times a
    # builder was away (lv_builder_status.h, header only).
    tests/unit/test_lv_builder_status.c
    # The number of each pillbox on the viewer's map and in its tooltips:
    # which pillboxes have one, where it goes, the square under the mouse and
    # a list of numbers as text (lv_pill_numbers.h, header only).
    tests/unit/test_lv_pill_numbers.c
    # Where the items of the log viewer's Controls panel go
    # (lv_controls_layout.h, header only).
    tests/unit/test_lv_controls_layout.c
    # The file name the viewer's Save Log File offers: date, map, the people
    # by name and the bots as a count
    # (lv_save_name.h, header only).
    tests/unit/test_lv_save_name.c
    # File paths as UTF-8 on every system: what the viewer's file dialogs
    # give back and how the viewer opens it (lv_utf8_path.h, header only).
    tests/unit/test_lv_utf8_path.c
    # Where the round recap's "Spawn in log viewer" looks for the Log
    # Viewer, the name of the log copy it opens and the argument list
    # (logviewer_spawn.h, header only).
    tests/unit/test_logviewer_spawn.c
    # The quoting around text the macOS and Linux file dialogs give to the
    # shell and to AppleScript (lv_shell_quote.h, header only).
    tests/unit/test_lv_shell_quote.c
    # Stream-load decode path: feeds the v2 fixture's plaintext log.dat through
    # lv_screenLoadFromStream and asserts it decodes the same content the zip
    # reader does (reuses extractLogDat from test_log_roundtrip.c).
    tests/unit/test_stream_load.c
    # Feeds the same fixture through lv_screenStreamPump a record at a time
    # (with a caught-up pump) and matches a one-shot load to end-of-log.
    tests/unit/test_stream_pump.c
    # Spectator seed load: fabricates a ring-shaped seed from the v2 fixture's
    # snapshot body and runs it through lv_specSeedLoad (synthesize header ->
    # translate keyframe -> load), asserting the decode + the stashed control
    # slice.
    tests/unit/test_spec_seed_load.c
    # Real spectator seed load: loads the committed spectator_seed.bin (a real
    # ring seed, no trailing data) through lv_specSeedLoad and asserts TRUE —
    # reproduces the lv_processSnapshot over-read (test_spec_seed_load_real.c).
    tests/unit/test_spec_seed_load_real.c
    # Spectator forward-record pump: seeds the decoder from the v2 fixture's
    # snapshot, derives ring-shaped forward records from its event stream and
    # pumps them through lv_specRecordPump, asserting the decoder advances (same
    # end state), an empty tick is clean, and a keyframe re-syncs + refreshes the
    # control slice.
    tests/unit/test_spec_record_pump.c
    # Headless spectator seed integration: a running ServerSim with a registered
    # spectator ring (no logStart) delivers a seed over the loopback transport;
    # the client captures it and the production decode path loads it
    # (test_spectator_seed_integration.c).
    tests/unit/test_spectator_seed_integration.c
    # specSeedDecodeInfo decode: captures a real ring seed and asserts the
    # control-snapshot lobby-settings event decodes to the sim's map / settings,
    # plus the no-event negative path (test_spec_seed_decode_info.c).
    tests/unit/test_spec_seed_decode_info.c
    # Link-only no-op stubs for the host/render/window/message entry points
    # the decode subset below references but whose real bodies live in the
    # GUI TUs (logviewer.c, draw.c, messages.c) we do not link.
    tests/unit/test_logviewer_stubs.c
    # Log-viewer decode subset reachable from lv_screenLoadMapFromMemory:
    # screen.c + blocks.c plus the snapshot / players / world-object / map /
    # render-data-structure TUs they call. The GUI/render TUs (logviewer.c,
    # draw.c, sound.c, messages.c, game_view.c, bolo_shim.c, imgui/*) are
    # NOT linked — their referenced entry points are stubbed above.
    src/logviewer/screen.c
    src/logviewer/blocks.c
    src/logviewer/lv_attribution.c
    src/logviewer/lv_stats.c
    src/logviewer/snapshot.c
    src/logviewer/players.c
    # Logviewer-world spectator seed orchestration: raw ring keyframe seed ->
    # synthesized v2 header + translated snapshot -> lv_screenLoadFromStream.
    # Listed explicitly because this target uses its own decode-subset list
    # (not LOGVIEWER_LIB_SOURCES); spectator_replay.h is now a dep-free public
    # seam, so the runtime LOGVIEWER libs also link it on their own.
    src/logviewer/spec_seed_load.c
    src/logviewer/pillbox.c
    src/logviewer/bases.c
    src/logviewer/starts.c
    src/logviewer/shells.c
    src/logviewer/bolo_map.c
    src/logviewer/sounddist.c
    src/logviewer/allience.c
    src/logviewer/labels.c
    src/logviewer/util.c
    src/logviewer/global.c
    src/logviewer/clientmutex.c
    src/logviewer/dns.c
    # log_GameSettings blob decode. Plain C with no bolo or ImGui headers,
    # split out of imgui_game_info.cpp so test_game_settings_blob.c drives
    # the code the Game Information panel runs rather than a copy of it.
    src/logviewer/game_settings_blob.c
    # The text dump "Log Viewer.exe -dump" writes, for test_lv_dump.c.
    src/logviewer/lv_dump.c
    # The SHA-256 wbvsummary's map hash uses (lv_summary.c is compiled by
    # test_wbv_summary_cases.c, which includes it).
    src/third_party/sha256/sha256.c
    src/logviewer/lv_spmap.c
    # The events panel's line list. Plain C with no ImGui headers, split out
    # of imgui_events.cpp so test_lv_event_list.c drives the code the panel
    # runs.
    src/logviewer/lv_event_list.c
    # The WinBolo.net game search, for test_wbn_game_search.c.
    src/winbolonet/wbn_game_search.c
    # The focus outline, for test_nav_outline.cpp (needs imgui_backends).
    src/gui/sdl3/dialogs/imgui_nav_outline.cpp
    # The random map options, for test_mapgen_imgui_ids.cpp.
    src/mapeditor/mapgen_imgui.cpp
    # The Controller Disconnected box and the tutorial message, for
    # test_popup_reshow.cpp, which stubs what they call outside themselves.
    src/gui/sdl3/dialogs/imgui_controller_disconnect.cpp
    src/gui/sdl3/dialogs/imgui_tutorial_overlay.cpp
    # Selecting the lobby chat history, for test_lobby_chat_select.cpp.
    src/gui/sdl3/dialogs/lobby/lobby_chat_select.cpp
    # The recap clip GIF rules, for test_clip_gif_core.c.
    src/gui/sdl3/dialogs/clip_gif_core.c
    # The 3D view's files with no GPU in them (WINBOLO_SCENE3D_SOURCES, set
    # beside the scene3d library) and their tests.
    ${WINBOLO_SCENE3D_SOURCES}
    # The glTF writer's image (scene3d_gltf.c) is a PNG from stb_image_write.
    src/third_party/stb/stb_image_write_impl.c
    tests/unit/test_scene3d_mesh.c
    tests/unit/test_scene3d_ground.c
    tests/unit/test_scene3d_ground_builder.c
    tests/unit/test_scene3d_camera.c
    tests/unit/test_scene3d_handover.c
    tests/unit/test_scene3d_overhead.c
    tests/unit/test_scene3d_death_hold.c
    tests/unit/test_scene3d_marks.c
    tests/unit/test_scene3d_nothing_seen.c
    tests/unit/test_scene3d_prep.c
    tests/unit/test_scene3d_shared_table.c
    tests/unit/test_scene3d_maker.c
    tests/unit/test_scene3d_jpeg_scans.c
    tests/unit/test_scene3d_freecam.c
    tests/unit/test_scene3d_window.c
    tests/unit/test_scene3d_photo.c
    # A map preview's 3D camera and its 2D/3D choice, with the files they
    # test.
    tests/unit/test_map_preview_cam.c
    src/gui/sdl3/map_preview_cam.c
    # How fast a preview builds a new map's ground with only the menu round
    # it, with the file it tests.
    tests/unit/test_map_preview_build.c
    src/gui/sdl3/map_preview_build.c
    # The 3D benchmark's runs, figures, camera path, results text and
    # window's opening and closing, with the file they test.
    tests/unit/test_bench3d.c
    src/gui/sdl3/bench3d.c
    # The automatic 3D quality check's rules: which level is measured next
    # and chosen, when its first offer is made, and the last check in the
    # preferences, with the file they test.
    tests/unit/test_auto_quality.c
    src/gui/sdl3/auto_quality.c
    tests/unit/test_frame_graph.c
    src/gui/sdl3/frame_graph.c
    # The recorded game the benchmark plays: its description, the frames of
    # a run, the camera, what is played when it cannot be read, and two
    # passes over it through the viewer's reader, with the file they test.
    tests/unit/test_bench3d_play.c
    src/gui/sdl3/bench3d_play.c
    # The game window's full screen kind, the parts with no window: the
    # display mode list, its labels, the fall back at start, the prefs keys
    # and the Keep box's countdown, with the file they test.
    tests/unit/test_display_mode.c
    src/gui/sdl3/display_mode.c
    # The system's own dialogs over a full screen window: the decisions in
    # the header the dialogs go through (src/gui/sdl3/native_dialog.h).
    tests/unit/test_native_dialog.c
    # The map editor's 3D view's camera, with the file it tests.
    tests/unit/test_mapeditor_cam3d.c
    src/mapeditor/mapeditor_cam3d.c
    src/gui/sdl3/map_preview_mode.c
    # The tanks a map preview stands on the starts, and when its switch
    # shows the 3D picture being made.
    tests/unit/test_map_preview_starts.c
    src/gui/sdl3/map_preview_starts.c
    # The Settings window's skin turntable: which skin it shows and how, its
    # scene, and when it makes, draws and lets go of its views.
    tests/unit/test_skin_turntable.c
    src/gui/sdl3/skin_turntable_plan.c
    tests/unit/test_scene3d_pill_fire.c
    tests/unit/test_scene3d_entities.c
    tests/unit/test_scene3d_tank_halves.c
    tests/unit/test_scene3d_swamp.c
    tests/unit/test_scene3d_ground_events.c
    tests/unit/test_scene3d_inset.c
    tests/unit/test_scene3d_label_reach.c
    tests/unit/test_scene3d_chunk_reach.c
    tests/unit/test_scene3d_reveal.c
    tests/unit/test_scene3d_flags.c
    tests/unit/test_scene3d_tank_flag.c
    tests/unit/test_scene3d_swell.c
    tests/unit/test_scene3d_tree_wind.c
    tests/unit/test_scene3d_road_mines.c
    tests/unit/test_scene3d_mine_cross.c
    tests/unit/test_scene3d_flood.c
    tests/unit/test_scene3d_ground_last.c
    tests/unit/test_scene3d_water_rings.c
    tests/unit/test_scene3d_alive_craters.c
    tests/unit/test_scene3d_alive_splashes.c
    tests/unit/test_scene3d_alive_road.c
    tests/unit/test_scene3d_overlay.c
    tests/unit/test_scene3d_gltf.c
    tests/unit/test_scene3d_skin.c
    # The 3D views' skin host, for the skin a host chooses
    # (scene3dSkinHostChoose); test_scene3d_skin.c stands in for the two
    # calls it makes on a view.
    src/gui/sdl3/scene3d_skin_host.c
    tests/unit/test_scene3d_skin_trees.c
    tests/unit/test_scene3d_skin_share.c
    tests/unit/test_scene3d_look.c
    tests/unit/test_scene3d_surfaces.c
    tests/unit/test_scene3d_ground_look.c
    tests/unit/test_scene3d_sky.c
    tests/unit/test_scene3d_chimney.c
    tests/unit/test_scene3d_pause.c
    tests/unit/test_scene3d_hull.c
    tests/unit/test_scene3d_lean.c
    tests/unit/test_scene3d_settle.c
    tests/unit/test_scene3d_vram.c
    tests/unit/test_scene3d_gpu_plain.c
)

if(WB_NETDEBUG)
    list(APPEND WINBOLO_UNITTESTS_SOURCES tests/unit/test_netdebug_rig.c)
endif()

# The ground heights cases build only with WINBOLO_HEIGHTS; a build without
# it has one file of its own, for what it does with a map that has heights.
if(WINBOLO_HEIGHTS)
    list(APPEND WINBOLO_UNITTESTS_SOURCES
        # Ground heights: the map array, the file chunk, the compressed map
        # and the readers.
        tests/unit/test_map_height.c
        # height_slope_speed and height_step_block.
        tests/unit/test_height_rules.c
        # Heights from the lobby: the seed string and the lobby's map changes.
        tests/unit/test_height_lobby.c
        # The shading, contours and cliff marks of src/gui/sdl3/height_shade.h.
        tests/unit/test_height_shade.c
        # height_sight: line of sight over the ground.
        tests/unit/test_height_sight.c
        # The heights member of a recording, written and read back.
        tests/unit/test_height_recording.c
        # The generator's hills: ramps off every hilltop, and symmetry.
        tests/unit/test_height_mapgen.c
        # Heights too close to noise to send, and the bytes that tell two
        # maps apart.
        tests/unit/test_height_limits.c
        tests/unit/test_height_net.c
        # Ground heights in the map editor's undo, mirror and rotate.
        tests/unit/test_mapeditor_height.c
    )
else()
    list(APPEND WINBOLO_UNITTESTS_SOURCES
        # A map with heights read as flat, and kept whole by the Map Editor.
        tests/unit/test_heights_off.c
    )
endif()

add_executable(WinBoloUnitTests ${WINBOLO_UNITTESTS_SOURCES})
# WbvRender's command line and frame timing: plain C, no SDL.
target_sources(WinBoloUnitTests PRIVATE
    src/tools/wbv_render_args.c
    tests/unit/test_wbv_render_args.c)
set_source_files_properties(src/tools/wbv_render_args.c
    tests/unit/test_wbv_render_args.c
    TARGET_DIRECTORY WinBoloUnitTests
    PROPERTIES INCLUDE_DIRECTORIES "${CMAKE_SOURCE_DIR}/src/tools")
# The director script WbvRender's -script reads, its pixel work and its 3D
# camera: plain C, no SDL. The test reads each camera line again through the
# 3D benchmark's reader (bench3d_play.c, already in the tests, which
# director_cam3d.c reads the lines with too) and lays the game's panels out by
# overview_hud_layout.h.
target_sources(WinBoloUnitTests PRIVATE
    src/director/director_file.c
    src/director/director_pixels.c
    src/director/director_cam3d.c
    tests/unit/test_director_file.c)
set_source_files_properties(tests/unit/test_director_file.c
    TARGET_DIRECTORY WinBoloUnitTests
    PROPERTIES INCLUDE_DIRECTORIES
        "${CMAKE_SOURCE_DIR}/src/director;${CMAKE_SOURCE_DIR}/src/gui/sdl3")
# The bothost_child_* tests start WinBoloBotHost from the tests' folder.
if(TARGET WinBoloBotHost)
    add_dependencies(WinBoloUnitTests WinBoloBotHost)
endif()
# struct in6_pktinfo needs _GNU_SOURCE before the forced luajit_compat.h
# include; see the same setting in src/bolo/CMakeLists.txt.
if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    set_source_files_properties(src/bolo/transport_udp_common.c PROPERTIES
        COMPILE_DEFINITIONS _GNU_SOURCE)
endif()
target_sources(WinBoloUnitTests PRIVATE src/steam/steam_wrapper_stub.c
    src/bolo/lobby_bot_pools_json.c
    tests/unit/test_bot_name_pools.c
    src/client_frontend/voice_core.c
    tests/unit/test_voice_core.c
    tests/unit/test_voice_device.c
    tests/unit/test_voice_peak.c
    tests/unit/test_voice_jitter.c
    tests/unit/test_voice_jitter_loss.c
    tests/unit/test_voice_flood_cap.c
    tests/unit/test_voice_map_change.c
    src/bolo/voice_segment.c
    tests/unit/test_voice_segment.c
    src/bolo/voice_talker_select.c
    tests/unit/test_voice_talker_select.c
    # The Bot Host's recorder, for its upload and keep rules.
    src/bothost/bothost_rec.c
    tests/unit/test_bothost_rec.c
    # The commands of WinBoloBotHost --interactive.
    src/bothost/bothost_console.c
    tests/unit/test_bothost_console.c)
if(WINBOLO_BOTHOST_ALLOW_FULL_MAP)
    # The tests start the real WinBoloBotHost child, whose hello says this
    # value; botHostChildBuildFullMap here must say the same.
    target_compile_definitions(WinBoloUnitTests PRIVATE
        WINBOLO_BOTHOST_ALLOW_FULL_MAP=1)
endif()
target_compile_definitions(WinBoloUnitTests PRIVATE
    HAVE_SCREEN_C=1
    WINBOLO_VERSION="${WINBOLO_VERSION}"
    WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
    BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
    BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
    BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION}
    # Activate the network-impairment hooks for this target's compilation of
    # transport_udp_client.c (compiled per-target above), so the loopback
    # tests can drive a seeded lossy path via WB_NETIMPAIR. The server side
    # of the same flag comes from server_static_test, the test build of the
    # server library this target links (SERVER_TEST_LINK_GROUP); every
    # shipping target links server_static, which keeps WB_ENABLE_NETIMPAIR=0.
    WB_ENABLE_NETIMPAIR=1
    # The Linux test that runs the Bot Host child with the seccomp filter
    # and no Landlock (bothost_child_posix.c). Off in every shipped program.
    WB_BOTHOST_TEST_SECCOMP_ONLY=1
    # Compile the WIRE_CORPUS_TAP calls into this target's per-target
    # transport_udp_common.c (shipping builds leave them out), and point the
    # differential test at the committed fixture directory.
    WB_WIRE_CORPUS_CAPTURE=1
    WB_WIRE_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures/wire"
    WB_BOT_POOL_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures/bot_pool"
    # Root for every scratch file a test writes, under the BUILD dir rather
    # than the source tree or /tmp: two worktrees then cannot pick the same
    # path. scratch_dir.c adds a pid and the test name beneath it and sweeps
    # its own subtree at exit.
    WB_TEST_SCRATCH_DIR="${CMAKE_BINARY_DIR}/test-scratch"
    # Where a test that records a .wbv replay of its own run puts the file.
    # Unlike the scratch root above it is NOT swept at exit and carries no pid:
    # the whole point is that a person can open the last run in the LogViewer.
    WB_TEST_REPLAY_DIR="${CMAKE_BINARY_DIR}/replays"
    # Where a test that records a brain-debug session of its own run puts the
    # session dir. BrainTest's Load Session browser globs "debug_sessions/*"
    # relative to its working directory, and that is this same build dir, so a
    # session written here is one the browser lists. Like the replay dir it is
    # NOT swept at exit: the point is that a person can step through the run.
    WB_TEST_DEBUG_SESSION_DIR="${CMAKE_BINARY_DIR}/debug_sessions"
    # Committed v1 .wbv fixture directory: the reader gate loads from here and
    # the on-demand capture (re)writes spectator_v1.wbv into it.
    WB_WBV_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures/wbv"
    # Committed map fixtures: old copies of shipped maps with bad data.
    WB_MAP_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures/maps"
    # Committed mod fixtures: the Height Rules mod the ground height cases
    # attach, which is not one of the mods that ship in data/mods.
    WB_MODS_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures/mods"
    # Committed skin fixture directory: the parity test opens
    # <dir>/basic and zips it into the working directory at run time.
    WB_SKINS_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures/skins"
    # The maps the baseline runs play, and the scenario scripts that sit
    # beside them: the validator case reads one from here.
    WB_BASELINE_MAPS_DIR="${CMAKE_SOURCE_DIR}/tests/baseline/maps"
    # The shipped maps and their scripts: the Survival lobby-round case
    # starts a round on data/maps/Survival.map with the script beside it.
    WB_DATA_MAPS_DIR="${CMAKE_SOURCE_DIR}/data/maps"
    # The 3D benchmark's recorded game and its description, as shipped.
    WB_BENCH_DATA_DIR="${CMAKE_SOURCE_DIR}/data/benchmark"
    # Test-only maps that are not shipped: RespawnLoadoutTest keeps its
    # script beside it here, where the map finds it as a shipped map does.
    WB_SCENARIO_TEST_MAPS_DIR="${CMAKE_SOURCE_DIR}/tests/scenario/maps"
    # The scenario runtime's own sources. The trigger router is a .lua file
    # embedded in the binary by tools/embed_lua.py, which is run by hand, so
    # scenario_hooks_router_matches_source reads the .lua from here and holds
    # the embedded copy against it.
    WB_SCENARIO_SRC_DIR="${CMAKE_SOURCE_DIR}/src/scenario"
    # The repository root. unit_test_names_match_cmake reads THIS file and
    # tests/unit/test_main.c out of it and compares the two test rosters, so a
    # case added to one and not the other cannot go unnoticed.
    WB_REPO_ROOT_DIR="${CMAKE_SOURCE_DIR}"
)

# The shipped mods, staged beside the test binary rather than only beside
# WinBolo: run_scenario_dir_merges_shipped_mods lists data/mods under
# SDL_GetBasePath() the way the host does, so the directory has to be here
# whether or not the GUI has been built.
add_custom_command(TARGET WinBoloUnitTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_SOURCE_DIR}/data/mods"
        "$<TARGET_FILE_DIR:WinBoloUnitTests>/data/mods"
    COMMENT "Copying shipped mods to WinBoloUnitTests output directory"
)
# The test binary links bolo_static, so it loads ONNX Runtime at startup
# like the game does. Stage the library here so a tests-only build runs,
# rather than depending on WinBoloDS's copy of it into the same directory.
winbolo_stage_onnxruntime(WinBoloUnitTests)
# The same for SDL3_ttf, which test_tank_label.c links: WinBolo's copy of it
# lands in this directory only when WinBolo has been built.
add_custom_command(TARGET WinBoloUnitTests POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "$<TARGET_FILE:SDL3_ttf::SDL3_ttf>" "$<TARGET_FILE_DIR:WinBoloUnitTests>"
    COMMENT "Copying SDL3_ttf to WinBoloUnitTests output directory"
)

target_include_directories(WinBoloUnitTests PRIVATE
    src/gui/sdl3
    src/gui/sdl3/dialogs
    # skin_check.h, for test_skin_check.c.
    tools
    # gamefront.h / brainsHandler.h / clientmutex.h for the shared
    # client-frontend cores compiled into this target.
    src/gui
    src/client_frontend
    src/server
    src
    src/winbolonet
    # Headers for the log-viewer decode subset (backend.h, logviewer.h,
    # blocks.h, snapshot.h, lv_*.h) used by test_wbv_reader.c and the
    # linked src/logviewer/*.c decode TUs.
    src/logviewer
    # braintest_loadbrowser.h for the Load Session segment-walk test (the
    # finder TU compiled above); no other braintest source is linked here.
    src/braintest
    # mapeditor_scenario*.h for the scenario panel's non-drawing half — the
    # mapeditor_scenario_*.c TUs compiled above; no other mapeditor source
    # is linked here.
    src/mapeditor
    # bothost_rec.h for test_bothost_rec.c (bothost_rec.c compiled above).
    src/bothost
    ${CMAKE_SOURCE_DIR}/tests/unit
    ${cjson_SOURCE_DIR}
    # SDL_ttf.h, reached through sdl3draw.h by imgui_controller_disconnect.cpp.
    # Only its declarations are used, so the library itself is not linked.
    $<TARGET_PROPERTY:SDL3_ttf::SDL3_ttf,INTERFACE_INCLUDE_DIRECTORIES>
)
bolo_apply_include_rules(WinBoloUnitTests unittests)

target_link_libraries(WinBoloUnitTests PRIVATE
    bolo_static scenario_static ${SERVER_TEST_LINK_GROUP} bot_brains_static
    SDL3::SDL3 minizip lua_static cjson utf8proc cpu_speed_test
    # tileloader.c reads SVG through nanosvg and PNG through stb_image.
    nanosvg stb_image
    # mdns is header-only; linked for its include dir so test_mdns_discovery.c
    # sees mdns.h / mdns_records.h (bolo_static / server_static link it PRIVATE,
    # so the include dir doesn't propagate transitively).
    mdns
    # voice_core.c is compiled into this target for the codec round-trip test.
    Opus::opus
    # imgui_nav_outline.cpp, lobby_chat_select.cpp and their tests drive a real
    # ImGui context.
    imgui_backends
    # test_tank_label.c draws tank names with the game's face.
    SDL3_ttf::SDL3_ttf)

if(WIN32)
    # psapi: test_brainrec_split.c compiles the brainrec_split tool.
    # userenv: bothost_child_win.c (the AppContainer profile calls).
    target_link_libraries(WinBoloUnitTests PRIVATE ws2_32 winmm user32 pdh dxgi
                          psapi userenv)
    target_compile_options(WinBoloUnitTests PRIVATE -fcommon)
    # 8 MB stack, matching the Linux default.
    #
    # test_net_impair.c declares NetImpair as a stack LOCAL in five test
    # functions, and NetImpair is ~1.06 MB (queue[512] of 2048-byte packets,
    # net_impair.h). That overflows Windows' 1 MB default, so the runner died
    # at STATUS_STACK_OVERFLOW partway through `net_impair` -- and because the
    # test list in test_main.c is a static table walked in order, EVERY test
    # after that entry (100+ of them, including all the spectator and loopback
    # suites) silently never ran on Windows. It passed on Linux only because
    # the default stack there is already 8 MB.
    #
    # Raising the stack rather than making those locals `static` keeps each
    # test case's fixture genuinely fresh, which is the point of a stack local.
    if(MSVC)
        target_link_options(WinBoloUnitTests PRIVATE /STACK:8388608)
    else()
        target_link_options(WinBoloUnitTests PRIVATE -Wl,--stack,8388608)
    endif()
else()
    target_link_libraries(WinBoloUnitTests PRIVATE ${MATH_LIB} pthread)
    target_compile_options(WinBoloUnitTests PRIVATE -fcommon)
endif()

set_flat_output(WinBoloUnitTests "${CMAKE_BINARY_DIR}")

set(_unit_test_names
    md5_to_hex
    rand_save_restore
    pill_armour_intank_roundtrip
    base_event_classification
    transport_local_passive_threads
    sp_subscriber_delivery
    active_local_input_to_shot
    sp_shoot_through_timer
    sp_frame_queue_keeps_skipped_frame
    sp_local_map_repair
    sp_frame_queue_repairs_after_drop
    sp_frame_queue_resets_on_lobby
    sp_lobby_first_start_matches_second
    sp_lobby_start_is_silent
    sp_frame_queue_resets_on_map_change
    sp_frame_queue_keeps_departed_player_gone
    prefs_document_roundtrip
    prefs_keys_roundtrip
    prefs_view3d_roundtrip
    prefs_doc_roundtrip
    prefs_doc_defaults
    prefs_doc_special_chars
    prefs_doc_unknown_preserved
    prefs_doc_save_atomic
    mute_list_roundtrip
    mute_list_corrupt_file
    mute_list_cap
    mute_list_match_kinds
    mute_list_name_case
    report_link_example
    report_link_encoding
    report_link_server
    report_link_version
    report_link_length_cap
    report_link_time
    prefs_api_roundtrip
    prefs_api_defaults
    prefs_api_corrupt_backup
    prefs_api_debounce
    prefs_api_hold_writes
    prefs_api_shutdown_flush
    prefs_api_upload_excludes_local
    prefs_api_sync_dirty
    prefs_api_device_identity
    prefs_api_adopt_server
    prefs_api_mark_synced
    prefs_merge_game_then_viewer
    prefs_merge_viewer_then_game
    prefs_merge_fallback
    prefs_merge_one_write
    prefs_merge_reset_wins
    prefs_merge_idle_no_write
    prefs_merge_missing_retry
    prefs_merge_adopt_keeps_local
    view3d_setting_prefs_value
    view3d_setting_prefs_key
    view3d_detail_presets
    view3d_detail_of_quality
    view3d_detail_ground_pace
    web_gpu_refusal
    view3d_detail_prefs
    view3d_detail_custom_pick
    view3d_detail_focus_drawn
    view3d_detail_bench_custom
    view3d_detail_samples
    view3d_detail_wind_prefs
    view3d_detail_wind_not_custom
    join_running_phase_not_lobby
    lobby_settings_codec_and_apply
    lobby_settings_scenario_apply
    lobby_settings_scenario_unsafe_apply
    lobby_team_meta_codec_and_apply
    lobby_bot_config_codec_and_apply
    lobby_bot_brain_codec_and_apply
    lobby_brain_list_codec_and_apply
    lobby_brain_docs_chunk_codec_roundtrip
    lobby_brain_docs_chunk_len_is_exact
    lobby_brain_list_clears_stale_texts
    lobby_brain_announce_codec_and_apply
    lobby_brain_docs_put_follows_generation
    lobby_bot_pool_info_codec_and_apply
    lobby_chat_line_format_is_what_is_appended
    lobby_brain_docs_stay_out_of_the_control_snapshot
    lobby_brain_docs_reach_a_joining_subscriber
    lobby_brain_docs_refresh_moves_the_generation
    lobby_sync_complete_codec_roundtrip
    lobby_rating_posted_codec_roundtrip
    command_codec_roundtrip_variants
    command_codec_lobby_claim_start
    command_codec_rating_posted
    command_codec_view_state
    command_codec_view_cycle
    command_codec_ping
    lobby_claim_start_host_swaps_occupied
    lobby_claim_start_host_assign_onto_own
    lobby_claim_start_host_swap_into_none
    lobby_claim_start_non_host_occupied_rejected
    lobby_claim_start_non_host_other_slot_rejected
    lobby_claim_start_self_free_and_release
    lobby_claim_start_validation
    command_codec_cmdseq_slot
    command_codec_bounds_checks
    command_rejected_parks_name_codes
    command_rejected_ignores_other_slot
    command_rejected_clear_resets_both_fields
    live_stats_kill_credits_killer_and_victim
    live_stats_suicide_counts_death_only
    live_stats_lgm_loss_splits_victim_and_killer
    live_stats_captures_credit_new_owner
    live_stats_out_of_range_slot_ignored
    live_stats_cleared_on_running_phase
    build_select_reset_on_running_phase
    newswire_blanked_on_running_phase
    shell_death_codec_roundtrip
    shell_death_culls_matching_predicted_shell
    shell_death_rejected_culls_without_impact
    # A new bot's mode/difficulty rule (test_lobby_bot_config_memory.c): the
    # base, then the host's last MANUAL pick, remembered by key so it survives
    # a brain declaring a different list. Each case writes its own fixture
    # brain, brains/ut_bcm_<case>/ in the build directory, and deletes it
    # when it finishes, so these are safe under `ctest -j`.
    lobby_bot_config_memory_applies
    lobby_bot_config_memory_empty_is_noop
    lobby_bot_config_memory_unknown_key
    lobby_bot_config_memory_not_honoured
    lobby_bot_config_memory_manual_only
    lobby_bot_config_memory_new_lobby
    lobby_bot_config_memory_open_start
    lobby_bot_config_memory_type_change
    lobby_bot_config_memory_map_commit_type
    lobby_bot_config_memory_dispatch_mark
    lobby_bot_config_memory_saved_mode
    lobby_add_bot_rejects_empty_brain_path
    lobby_add_bot_rejects_ai_none
    lobby_add_bot_rejects_not_in_lobby
    lobby_add_bot_rejects_non_host_sender
    command_queue_first_submit_drains
    command_queue_second_submit_does_not_drain
    command_queue_ack_drains_pending_tail
    command_queue_ack_clearing_queue_skips_drain
    vote_surrender_rejects_unassigned_caller
    vote_surrender_starts_for_real_team_caller
    vote_surrender_rejects_three_active_teams
    vote_surrender_state_withheld_from_other_team
    vote_surrender_newswire_hidden_from_other_team
    vote_surrender_newswire_shown_to_own_team
    vote_back_to_lobby_newswire_stays_public
    vote_surrender_may_answer_rule
    base_win_ends_round_immediately
    base_win_dead_base_blocks_the_win
    base_win_fires_when_dead_base_regenerates
    base_win_quitonwin_with_lobby_returns_to_lobby
    base_win_nolobby_quitonwin_is_instant
    base_win_reports_the_winner
    manual_vote_countdown_survives_lost_base
    surrender_credits_the_opposing_team
    win_during_manual_countdown_resolves_as_vote
    abandoned_round_reports_nothing
    lobby_return_sends_win_message
    lobby_return_cuts_long_win_message
    round_stats_zeroed_on_fresh_sim
    round_stats_kill_basic
    round_stats_drown_not_suicide
    round_stats_suicide_shell
    round_stats_mine_death
    round_stats_trees_wasted_and_pills_dropped
    round_stats_capture_steal
    round_stats_base_capture_steal
    round_stats_lgm
    round_stats_lifecycle_reset
    round_stats_reset_clears_notables
    round_stats_notables_ordered
    round_stats_leaver_dropped
    round_stats_attribution_callbacks
    round_stats_direct_damage
    round_stats_mine_owner_api
    round_stats_mine_damage
    round_stats_leaver_clears_mines
    mine_kill_publishes_event
    mine_kill_on_boat_publishes_event
    mine_kill_own_mine_names_self
    mine_kill_explosion_size
    mine_blast_range
    awards_basic_winners
    awards_tiebreak
    awards_omission
    awards_floors
    awards_include_bots
    awards_subset_basic
    awards_subset_deterministic
    round_stats_codec_roundtrip
    round_stats_codec_worstcase
    round_stats_scenario_score_codec
    round_stats_codec_rejects_bad_key
    round_stats_build_summary
    round_stats_scenario_score_filled
    round_stats_group_rows
    round_stats_summary_highlights
    round_stats_client_ingest
    round_stats_track_records
    round_stats_track_cap
    round_stats_derive_equivalence
    highlights_cluster_wipe
    highlights_wipe_team_bonus
    highlights_wipe_team_at_death
    highlights_objective_steal
    highlights_award_anchor
    highlights_selection
    highlights_lead_in
    highlights_empty
    territory_shift_basic
    territory_shift_bounded
    round_stats_team_at
    territory_shift_follows_team
    highlights_turning_point
    territory_recent_damage
    highlights_front_collapse
    highlights_award_anchor_density
    highlights_time_spread
    highlights_multi_lgm
    highlights_fumble
    highlights_rare_death
    highlights_award_dedup
    highlights_pickup_spree
    highlights_action_density
    lv_stats_clip_time_format
    attribution_track_schema
    vote_toggle_standalone_no_does_nothing
    vote_toggle_invalid_mode_dropped
    vote_toggle_yes_opens_vote
    vote_toggle_no_during_running_records_answered
    lobby_set_team_clamps_max_tanks
    lobby_set_team_accepts_max_legal
    lobby_set_team_accepts_unassigned
    lobby_set_team_clamps_above_max
    ranked_flag_persists_with_one_player
    ranked_shape_gate
    lobby_lock_bit_lookup
    lobby_lock_rejects_settings
    lobby_lock_mask_roundtrip
    view_policy_defaults
    view_policy_apply_validates
    view_policy_lock_bits
    view_policy_lobby_reset
    classic_mode_defaults
    classic_mode_forces_views
    classic_mode_lock_bit
    classic_mode_lock_implied
    classic_mode_lock_blocks_dispatch
    classic_mode_lobby_reset
    allies_in_trees_defaults
    allies_in_trees_classic_mode
    positional_sound_defaults
    positional_sound_classic_mode
    positional_sound_lobby_event
    pills_start_calm_default
    pills_start_heated_lobby_option
    pills_start_heated_rule
    pills_start_heated_lobby_event
    pills_start_heated_map_change_resets
    pills_set_normal_speed_stops_cooldown
    lobby_mods_enabled_defaults
    lobby_mods_enabled_dispatch
    lobby_mods_enabled_codec
    operator_mods_resolve
    operator_mods_required
    operator_mods_locked
    operator_mods_reapply
    operator_mods_wire
    operator_mods_args
    operator_mods_evict
    operator_mods_lock_mask
    operator_mods_mods_off
    operator_mods_map_yield
    operator_mods_setting_short_name
    operator_mods_setting_reapply
    operator_mods_setting_locked
    operator_mods_setting_wire
    fog_settings_defaults
    fog_settings_classic_mode_preset
    fog_settings_lock_implied
    fog_settings_lobby_edits
    fog_settings_lobby_reset
    info_packet_view_policy_layout
    info_packet_view_policy_length_tier
    visibility_preset_round_trip
    visibility_preset_custom
    visibility_preset_ignores_decay
    visibility_preset_ignores_classic_mode
    visibility_preset_pref_words
    scn_panel_popout_row
    scn_panel_yes_no
    scn_panel_rescue
    scn_panel_prefs_sections
    scn_panel_layout_row
    scn_opacity_migration
    scn_text_popout_row
    client_scn_panel_owners
    scn_arm_panel_owners
    info_packet_preset_round_trip
    info_packet_absent_views_read_classic
    upload_cap_enforced
    map_field_clamps_evil
    map_field_clamps_passthrough
    map_field_clamps_angry_start
    map_field_clamps_no_sim
    map_reload_rollback
    map_read_memory_matches_file
    map_read_memory_handbuilt
    map_convert_file_to_compressed
    map_read_memory_rejects_garbage
    map_read_clears_mine_under_pill
    upload_busy_predicate
    upload_lost_ack_retry
    upload_timeout_releases_other_player
    upload_lost_done_retry
    upload_partial_timeout_retry
    upload_begin_without_trailer_refused
    upload_filename_safe
    upload_filename_safe_script
    lobby_bot_name_rejects_reserved_prefix
    lobby_bot_name_rejects_disallowed_char
    lobby_bot_name_rejects_collision
    lobby_bot_name_skip_does_not_bypass_validator_prefix
    lobby_bot_name_skip_does_not_bypass_validator_control
    lobby_bot_name_skip_excludes_self_from_uniqueness
    lobby_bot_name_accepts_clean_unique
    lobby_map_list_chunked
    lobby_map_list_scripted_golden
    lobby_map_list_scripted_mixed
    lobby_reload_scenario_needs_host
    lobby_reload_scenario_needs_lobby
    lobby_reload_scenario_no_scenario
    lobby_reload_scenario_calls_back
    lobby_reload_scenario_cooldown
    script_list_control_codec
    script_list_command_codec
    script_list_dispatch
    script_list_lists_once
    script_list_no_lister
    script_list_refuses_shape
    script_list_unreadies
    scenario_settings_blob
    scenario_settings_manifest_lua
    scenario_settings_manifest_json
    scenario_settings_server_clamp
    scenario_settings_codec
    scenario_settings_client_apply
    scenario_settings_game_setting
    scenario_settings_wire
    scenario_settings_survival_decl
    scenario_settings_survival_short
    scenario_settings_bool_blob
    scenario_settings_bool_manifest_lua
    scenario_settings_bool_manifest_json
    scenario_settings_bool_server
    scenario_settings_bool_game_setting
    scenario_settings_choice_blob
    scenario_settings_choice_manifest_lua
    scenario_settings_choice_manifest_json
    scenario_settings_choice_server
    scenario_settings_choice_game_setting
    script_list_client_apply
    lobby_map_search_chunked
    wbn_bearer_state
    wbn_rekey_codec
    wbn_news_parse
    wbn_news_markdown
    news_image_budget
    news_image_fit
    wbn_news_free_during_fetch
    wbn_country_cache
    wbn_prefs_parse_get
    wbn_prefs_parse_updatedat
    wbn_prefs_decide
    wbn_prefs_build_put_body
    wbn_serverlist_parse
    wbn_serverlist_players
    wbn_serverlist_motd
    wbn_serverlist_malformed
    wbn_serverlist_scripts
    wbn_serverlist_server_text
    wbn_serverlist_address6
    wbn_serverlist_pick_address
    wbn_serverlist_fetch_path
    wbn_map_parse
    wbn_map_fetch_policy
    map_preview_fetch_policy
    local_map_index
    brain_crash_log_writes_file
    brain_crash_log_falls_back_to_luaptr
    brain_push_rules_written_on_change
    bot_host_brain_ping_push
    bot_host_brain_ping_measured
    brain_push_rules_new_fields_reach_brain
    brain_wsim_lgm_arrive_leeway
    brain_bounds_tail_bad_steps
    brain_bounds_tail_bad_neutral
    brain_bounds_think_errors
    brain_bounds_wrapper_called_from_lua
    brain_bounds_kill_outside_think
    brain_bounds_host_globals_raw
    brain_bounds_on_init_metatable
    brain_crash_log_outside_think
    brain_bounds_deserialize_open
    brain_bounds_next_step_bad_start
    brain_bounds_shells_at_bad_tile
    brain_bounds_push_replaced_info
    brain_bounds_stamps_bad_tables
    brain_bounds_threat_range
    brain_crash_log_ignores_brain_globals
    brain_crash_log_file_note
    brain_crash_log_line_debug_flag
    brain_crash_log_line_unwritable
    brain_sandbox_hostile_native_preloads
    brain_sandbox_hostile_bytecode_init
    brain_sandbox_hostile_loaders_removed
    brain_sandbox_hostile_astar_log_removed
    brain_sandbox_hostile_file_jail
    brain_sandbox_hostile_off_map_terrain
    brain_sandbox_hostile_pack_encode
    brain_sandbox_hostile_pack_decode
    brain_sandbox_jit_limits
    brain_sandbox_luajit_no_ffi
    brain_msgh_budget_kill_no_traceback
    brain_msgh_real_error_keeps_traceback
    brain_inbox_push_peek_fifo
    brain_inbox_overflow_drops_oldest
    brain_inbox_legacy_drain_fifo
    brain_inbox_clear_resets
    brain_list_scan_path_resolves
    brain_list_texts_read
    brain_docs_compress_roundtrip
    unit_test_names_match_cmake
    server_options_doc_lists_every_option
    brain_modes_manifest_parses
    brain_modes_missing_falls_back
    brain_modes_malformed_lines_skipped
    brain_modes_counts_clamped
    brain_modes_open_default
    brain_modes_about
    brain_modes_standard_levels
    brain_modes_opt_path
    brain_modes_path_folder_first
    brain_view_data_edge_rect
    bot_init_arg_difficulty_token
    bot_init_arg_mode_tokens
    bot_lag_split_frames
    bot_init_arg_opt_brain_path
    bot_difficulty_names
    bolo_rand_golden_sequence
    pf_dijkstra_no_solid_corner_cut
    pf_astar_no_solid_corner_cut
    pf_costto_no_solid_corner_cut
    pf_cost_to_cap_best_node
    pf_cost_to_enemy_view
    pf_reach_flood
    pf_enemy_danger_union
    pf_foot_next_step_goes_to_boat
    pf_foot_stale_boat_root_keeps_route
    pf_start_heading_first_step_goes_ahead
    pf_start_heading_off_keeps_old_costs
    pf_route_keep_reprice_matches_slate
    pf_route_keep_check_values
    pf_offchain_lowest_g_not_root
    pf_offchain_chain_rank_not_root
    pf_offchain_dead_end_keeps_root
    pf_edge_sync_blocks_new_corner
    pf_edge_sync_prices_new_wall
    pf_edge_sync_matches_full_rebuild
    bench_decoy_step_first
    shield_outgoing_pill_blocks
    shield_pill_cover_walls
    gh_attack_lane_parity
    gh_standoff_water_parity
    gh_pt2_old_parity
    gh_pt2_v2_parity
    gh_pt2_walk_jump
    gh_pt2_walk_reuse
    gh_pt2_walk_dda
    lgm_reach_flood
    gh_pt2_bench
    pf_tail_reaches_radius_and_stops
    pf_tail_blocked_by_wall_and_sea
    pf_tail_neutral_zone_slows
    pf_tail_meeting_cancels_tie_to_hostile
    pf_tail_never_overwrites_a_stamp
    pf_tail_deep_margin_keeps_off_the_shore
    pf_tail_contact_makes_a_front_line
    loadbrowser_segment_walks_parts
    loadbrowser_segment_crosses_blocks
    loadbrowser_segment_no_neighbour
    loadbrowser_segment_path_forms
    loadbrowser_segment_labels
    loadbrowser_rename_splits_names
    loadbrowser_rename_family_plan
    loadbrowser_rename_rejections
    loadbrowser_rename_applies
    session_name_natural_sort
    session_ticks_recorder_note
    session_ticks_real_dirs
    braindbg_block_due
    braindbg_block_names
    braindbg_block_rename
    braindbg_block_slice_jsonl
    braintest_tank_status_dead
    braintest_tank_render_dead
    countdown_abort_publishes_phase
    lobby_auto_unready_clears_humans_keeps_bots
    mapdir_root_fallback
    bot_chat_send_to_human_lands_in_human_inbox
    bot_chat_send_to_other_bot_lands_in_recipient_inbox
    bot_chat_receive_from_human_lands_in_bot_inbox
    bot_chat_receive_from_other_bot_via_broadcast
    bot_chat_enemy_broadcast_is_not_an_order
    bot_chat_enemy_unicast_still_lands
    bot_chat_mid_round_bot_reads_server_alliances
    bot_ping_queue_becomes_cmd_ping_from_bot_slot
    bot_ping_rate_limit_drops_extras
    bot_ping_ignores_bad_slot
    bot_ping_ignores_a_slot_that_is_not_a_bot
    internal_msg_reaches_allied_bot
    bot_host_assign_codec
    bot_host_unassign_codec
    bot_host_table_codec
    bot_host_team_msg_codec
    bot_host_commands_codec
    bot_host_team_msg_fanout
    bot_host_ping_gap
    bot_host_remote_seat_stays_bot
    bot_host_child_lost_holds_seats
    bot_host_child_given_up_runs_in_process
    bot_host_held_seat_brakes
    bot_host_held_seat_brain_change
    bot_host_child_away_spread_no_server
    bot_host_child_away_move_holds
    bot_host_child_away_drop_holds
    bot_host_child_away_scenario_park
    bot_host_child_back_fallback_builds
    bot_host_held_seat_live_limit
    bot_host_wait_host_time_limit
    no_local_bots_room
    no_local_bots_capacity
    no_local_bots_wait_option
    no_local_bots_same_computer
    no_local_bots_add_bot_refused
    no_local_bots_runner_no_brain
    no_local_bots_wait_drop
    no_local_bots_wait_zero
    no_local_bots_game_start_never_placed
    no_local_bots_floor
    no_local_bots_bind_refused_waits
    no_local_bots_host_leaves_waits
    no_local_bots_off_unchanged
    no_local_bots_room_brain
    no_local_bots_room_dynamic
    bot_host_server_stop_takes_bots_back
    bot_host_hosted_game_takes_player_hosts
    bot_host_hosted_game_sends_player_ticket
    bot_host_lobby_lowered_slots_move_bound_bots
    bot_host_fit_info_kept_while_nothing_changes
    bot_host_fit_info_none_without_host
    bot_host_fit_info_built_again_on_each_change
    bot_host_bind_refused_when_subscribers_full
    bot_host_floor_counts_child_with_server
    bot_host_floor_counts_waiting_bots
    bot_host_held_bind_refused_leaves
    bot_host_salt_rounds_spaced
    bot_host_seat_quit_then_host_quit
    bot_host_ticket_again_on_brain_change
    bot_host_paused_bot_commands_dropped
    bot_host_lockstep_not_armed_in_game_pause
    bot_host_info_host_name
    bot_host_target_ms
    bot_host_embed_budget
    bot_host_sync_codec
    brain_sync_path_check
    brain_sync_manifest_codec
    brain_sync_cache_plan
    brain_sync_chunk
    brain_sync_shipped_match
    brain_sync_shipped_edited
    brain_sync_shipped_missing
    brain_sync_install_reads_once
    bot_host_manifest_wait
    brain_sync_crlf_hash
    brain_sync_crlf_table_agrees
    brain_sync_runtime_skip
    brain_sync_test_skip
    brain_sync_warn_once
    brain_pack_manifest_v2
    brain_pack_all_equal
    brain_pack_one_changed
    brain_pack_bad_hash
    brain_pack_old_peer
    brain_pack_session
    brain_pack_two_transfers
    brain_pack_progress_notes
    bot_host_official_no_files
    bot_host_token_allow_list
    bot_host_unculled_not_player
    bot_host_rec_upload_asked
    bot_host_salt_limit
    bot_host_child_bind_with_list
    brain_capacity_throwing_index
    bot_host_refused_takes_no_file
    brain_capacity_memory_limit
    bot_host_reset_limit
    bothost_child_args
    bothost_child_quote
    bothost_child_codec
    bothost_child_restart
    bothost_child_job_limits
    bothost_child_relay_codec
    bothost_child_sandbox_files
    bothost_child_sandbox_net
    bothost_child_relay
    bothost_child_relay_stop_with_frames_queued
    bothost_child_silent_child_is_ended
    bothost_child_stall_rule
    bothost_ds_child_unlinked_rule
    bot_lost_readd_lobby
    bot_lost_readd_seat_taken
    bot_lost_readd_rotation
    bot_lost_readd_name_taken
    bot_lost_readd_scenario_init
    bot_host_child_lost_scenario_seat
    bot_host_child_lost_readd_stays
    bothost_child_machine_id
    bothost_child_no_unsafe
    bothost_child_copy_tree
    bothost_child_fail_rule
    bothost_child_copy_wanted
    bothost_child_bundle_contents
    bothost_child_bundle_program_path_cleaned
    bothost_child_env_keep
    bothost_ds_child_where
    bothost_ds_child_first_lines
    bot_host_lockstep
    bot_host_lockstep_slow_seat_rests
    bothost_child_seccomp
    bothost_child_stdin_full
    bothost_child_dgram_ring
    bothost_child_get_line
    bothost_child_kill_reap
    bothost_child_log_no_link
    bothost_child_line_cap
    bothost_ds_child_idle_keep
    bot_host_brain_name_opt
    bot_host_link_announce_codec
    bot_host_link_addr_list
    bot_host_link_allow
    bot_pool_hmac_rfc4231
    bot_pool_fixtures
    bot_pool_join_proof
    bot_pool_damaged_input
    bot_pool_key_and_options
    bot_pool_client_register
    bot_pool_client_session
    bot_pool_server_set
    bot_pool_announce_limit
    bot_pool_join_paths
    bot_pool_announce_invite
    bot_pool_host_places
    bothost_hosting_settings
    bothost_hosting_prefs
    bot_host_slots_codec
    bot_host_place_spread
    bot_host_place_lag
    bot_host_place_server_cap
    bot_host_place_keep_server_first
    bot_host_place_keep_lopsided
    bot_host_place_keep_bad_source
    bot_host_place_keep_no_return
    bot_host_place_keep_oil_rig
    bot_host_place_keep_lag_join
    bot_host_sysinfo_empty_hosts
    bot_host_list_hidden_without_bots
    bot_host_sync_no_bots
    bot_host_sync_zero_slots
    bot_host_sync_stall
    bot_host_sync_new_gen
    bot_host_sync_packed_big_file
    bot_host_sync_slots_flap
    bot_host_sync_server_step
    bot_host_sync_late_back
    bot_host_place_keep_scaled_wait
    bot_host_place_keep_step_min_old
    bot_host_place_keep_free_batch
    bot_host_place_keep_batch_no_target
    bot_host_slot_floor
    bot_host_dyn_cap
    bot_host_place_keep_batch_off
    bot_host_place_keep_batch_server_room
    bot_host_place_keep_batch_no_reading
    bot_host_place_keep_batch_slot_limit
    bot_host_place_keep_batch_cpu_limit
    bot_host_enforce_over_warns
    bot_host_enforce_good_host
    bot_host_enforce_over_child_count
    bot_host_child_slots_cap
    bot_host_enforce_off_keeps_fall_back
    bot_host_overrun_window_rate
    bot_host_overrun_step_spacing
    bot_host_overrun_steady_moves_one
    bot_host_overrun_all_same_no_move
    bot_host_overrun_target_not_below
    bot_host_overrun_gain_per_move
    bot_host_overrun_stay_times
    bot_host_overrun_emergency
    bot_host_overrun_target_order
    bot_host_overrun_forced_no_m
    bot_host_overrun_nomove_blocks
    bot_host_overrun_server_fallback
    bot_host_overrun_raise_clean_evidence
    bot_host_overrun_no_raise_clean_too_free
    bot_host_overrun_no_raise_bad_reading
    bot_host_overrun_no_raise_no_free_data
    bot_host_overrun_new_game_reset
    bot_host_overrun_may_take
    bot_host_overrun_setup_not_charged
    bot_host_cpu_free_codec
    machine_cpu_proc_stat_steal
    bothost_record_roundtrip
    bot_host_nomove_no_move_running
    bot_host_nomove_fallback
    bot_host_nomove_lobby_places
    bot_host_nomove_would_move_record
    bot_host_cpu_percent
    bot_host_cpu_meter
    bot_host_cpu_codec
    bot_host_cpu_client_row
    bot_host_cpu_bot_format
    bot_host_cpu_bot_meter
    bot_host_cpu_bot_codec
    bot_host_cpu_budget
    bot_host_cpu_bot_client_row
    bot_host_lag_codec
    bot_host_rec_bytes_codec
    bot_host_rec_eta
    bot_host_brain_note_codec
    bot_host_release_brain_pick
    bot_host_install_only_offer
    bot_host_release_placement
    bot_host_release_default_brain_only
    bot_timing_codec
    bot_timing_client_copy
    bot_host_machine_addr
    machine_id_token
    machine_id_salt_repeat
    bot_host_machine_server_group
    bot_host_machine_client_group
    bot_host_machine_leader_leaves
    bot_host_game_bot_limit
    bot_host_slots_override
    bot_host_slots_arg_parse
    bot_host_machine_codec
    bot_host_machine_join_wait
    bot_host_same_server_codec
    bot_host_same_server_stop
    bot_host_optout_slots_codec
    bot_host_optout_give_back
    bot_host_optout_announce_free
    bot_host_dyn_move_keeps_limit
    bot_host_max_saved
    bot_host_max_zero_no_host
    bot_host_reserve_clamp
    bot_host_reserve_choice
    bot_host_dyn_raise_rule
    bot_host_dyn_under_reserve
    bot_host_dyn_carry
    bot_host_dyn_keel
    bot_host_dyn_pct_off
    bot_host_dyn_determinism
    bot_host_limits_codec
    bot_host_slot_owner_only
    bot_host_embed_server_ipv6
    internal_msg_skips_sender_self
    internal_msg_skips_non_allied_bot
    internal_msg_skips_inactive_bot_slot
    internal_msg_handles_oversized_body
    internal_msg_null_inputs_are_noop
    bot_sim_reserve_envelope_and_clamp
    bot_sim_reserve_auto_warmup_and_round_reset
    bot_host_tier_drop_hold
    bot_host_tier_raise_hold
    bot_host_tier_hold_band
    bot_host_tier_round_reset
    bot_host_tier_cheaper_equal_cost
    bot_host_tier_cheaper_real_savings
    bot_tier_player_pin_store
    bot_model_kill_decision_and_flag
    bot_model_kill_fixed_so_far
    alliance_request_flags_addressed
    alliance_request_ignores_other_slot
    phase_lobby_sets_inlobby
    phase_gameover_resets_in_game
    player_join_appends_lobby_chat
    player_join_self_does_not_announce
    player_leave_appends_lobby_chat
    lobby_settings_clears_balance_proposal
    reset_round_state_preserves_identity
    start_game_preserves_client_flags
    return_to_lobby_drops_wbn_keeps_identity
    wbn_lobby_update_deferred_during_rotation
    wbn_lobby_update_sends_when_not_rotating
    wbn_join_keyed_on_reauth
    wbn_join_anonymous_on_grace
    wbn_join_idempotent_reauth_no_double
    wbn_join_disconnect_drops
    wbn_join_rearm_per_session
    wbn_join_rekey_target_gate
    remove_player_clears_slot
    return_to_lobby_clears_phantom_slot
    last_human_leave_returns_to_lobby
    humanless_round_does_not_autoend
    host_departs_promotes_lowest_human
    nonhost_departs_keeps_host
    host_reassign_skips_bots
    lobby_reset_clears_host_slot
    transfer_host_promotes_target
    transfer_host_rejects_non_host_sender
    transfer_host_openhost_does_not_grant
    transfer_host_rejects_self
    transfer_host_rejects_unconnected
    transfer_host_rejects_bot_target
    firstjoinhost_promotes_over_bot
    firstjoinhost_off_leaves_host_alone
    firstjoinhost_second_joiner_does_not_displace
    log_roundtrip_basic
    log_roundtrip_snapshot_keeps_chain_synced
    log_roundtrip_lobby_snapshot_is_empty_world
    log_roundtrip_lobby_mode_drops_world_events
    log_roundtrip_map_name_at_round_start
    log_roundtrip_player_lag
    log_roundtrip_player_lag_recorded
    log_roundtrip_overrun_stats
    overrun_record_hosts
    overrun_record_v1_hosts
    overrun_record_host_place
    overrun_record_sections
    log_roundtrip_bothost_data
    bothost_record_off_writes_nothing
    log_roundtrip_builder_check
    log_roundtrip_overrun_stats_recorded
    log_roundtrip_overrun_stats_bots
    log_roundtrip_overrun_stats_every_30s
    server_lag_log_due
    server_lag_log_min_gap
    server_overrun_stats_due
    lv_player_lag_read
    lv_lag_track
    lv_lag_ring
    lv_lag_graph_window
    lv_lag_notice_recording
    lv_lag_notice
    lv_lag_rtt_back
    lv_lag_ring_back
    lv_lag_map_undo
    lv_lag_view_toggle
    lv_lag_screen_true
    lv_lag_feature_default_off
    lv_lag_view_draw
    lv_lag_view_own_shells
    lv_lag_view_first_picture
    lv_new_blast_steps
    lv_lgm_dot
    lv_lag_view_lost_owner
    lv_lag_view_shell_snapshot
    lv_lag_view_map
    lv_base_spots
    lv_shell_owner_recording
    lv_shell_owner_rules
    lv_shell_owner_real_flight
    lv_shell_owner_start
    lv_shell_owner_link
    lv_shell_owner_one_line
    lv_shell_owner_ids
    lv_early_blast_rules
    lv_early_blast_ended
    lv_early_blast_frames
    lv_early_blast_match
    lv_early_blast_square_hit
    lv_server_check_rule_version
    lv_server_check_estimate_6830
    lv_server_check_exact_record
    lv_server_check_label
    lv_server_check_recording
    lv_server_check_builder_killed
    lv_early_blast_hide
    lv_early_blast_same_place
    lv_early_blast_many_players
    lv_early_blast_watch_miss
    lv_turn_track_add
    lv_turn_track_crossings
    lv_turn_track_settle
    lv_turn_track_wrap
    lv_turn_track_turn_back
    lv_turn_track_respawn
    lv_turn_track_seek
    lv_turn_track_chase
    lv_lag_view_rename
    lv_overrun_read
    log_roundtrip_slow_tick
    slow_tick_record_rule
    slow_tick_forget
    slow_tick_paused_frame_no_record
    lv_slow_tick_read
    lv_bothost_read
    log_roundtrip_ping
    log_roundtrip_snapshot_tank_stocks
    log_roundtrip_tank_stock_record
    wbv_render_args_and_frame_ticks
    director_file_parse
    director_file_defaults
    director_file_bad
    director_file_frames
    director_file_3d
    director_file_map
    director_file_change
    director_file_text
    director_file_card
    director_file_window
    director_file_joins
    director_file_video
    director_file_shotvideo
    director_file_logs
    director_file_own
    director_file_skins
    director_file_hud
    director_pixels
    director_file_gpu
    director_cam3d
    director_change_place
    pause_record_codec
    log_roundtrip_pause_records
    log_pause_record_at_close
    log_pause_records_no_humans
    log_solo_freeze_records
    log_solo_freeze_record_at_close
    log_stop_keeps_pending_events
    log_pause_record_other_thread
    replay_roundtrip_world
    replay_roundtrip_base_migrate
    replay_roundtrip_base_damage
    replay_roundtrip_base_capture_stock
    replay_roundtrip_pill_health
    replay_v2_pill_health_nibble
    replay_v1_pill_health_nibble
    brainrec_version_rejects_old
    brainrec_host_merge_by_tick
    brainrec_host_merge_mid_block_move
    brainrec_host_merge_other_version_rebuilt_brain
    brainrec_host_merge_missing_block
    brainrec_host_merge_dir_keeps_raw
    brainrec_host_merge_verdict
    brainrec_host_merge_again_acks_merged
    brainrec_host_merge_replace_waits
    brainrec_host_ack_target_rejoined
    brainrec_host_upload_waits_for_game_end
    bothost_rec_upload_keeps_files
    bothost_rec_lowdisk_keeps_files
    bothost_rec_pool_raw_flag
    bothost_rec_hold_keeps_place
    bothost_rec_small_upload_done_after_bytes
    bothost_rec_clear_once_per_run
    bothost_console_split_lines
    bothost_console_overlong_line
    bothost_console_parse
    brainrec_host_path_checks
    brainrec_dir_lock_orders_merge_and_gzip
    brainrec_host_make_absolute
    brainrec_host_print2_gz
    brainrec_print2_zst_round_trip
    brainrec_print2_line_cap
    brainrec_host_rec_codec
    brainrec_host_legend_unclosed
    brainrec_host_upload_no_session
    brainrec_host_merge_dir_other_names
    brainrec_host_upload_file_cap
    brainrec_host_merge_many_files
    brainrec_host_merge_empty_name_is_a_name
    brainrec_host_upload_refused_at_once
    brainrec_host_upload_refused_on_low_disk
    brainrec_host_upload_only_placed_bots
    brainrec_print2_host_too_big
    brainrec_host_print2_only_placed_bots
    bot_host_machine_keeps_zero_without_answer
    bot_host_server_reserve_row
    brain_limit_open_loop_stopped
    brain_limit_chunk_pcall_loop_stopped
    brain_limit_jit_state_restored
    bothost_child_status_limits
    bothost_child_hello_limits
    bothost_child_frame_line
    bothost_child_brain_line
    bothost_child_relay_rate
    bothost_child_ipv4_only
    bothost_child_two_relays_frames
    bothost_child_spawn_missing_exe
    bothost_child_spawn_fast_exit_started
    bothost_child_spawn_nowait_status
    brainrec_session_map_roundtrip
    brainrec_dij_changed_only
    brainrec_dij_boat_layer
    brainrec_dij_reset_on_new_start
    brainrec_dij_keyframe_equals_replay
    brainrec_dij_old_file_loads
    brainrec_dij_danger_box
    brainrec_dij_src_heading
    lv_tank_stocks_from_snapshot
    lv_team_colours_from_snapshot
    lv_team_colours_events
    lv_tank_stocks_snapshot_without_tail
    lv_tank_stocks_from_record
    lv_hostile_item_counts
    lv_hostile_entity_remove_index
    lv_hostile_server_text_slot
    lv_hostile_modifiers_length
    lv_hostile_map_run_edge
    lv_hostile_frame_length
    wbv_reader_v1
    wbv_reader_v2
    attribution_reader_roundtrip
    attribution_reader_rejects_bad
    attribution_reader_old_wbv
    attribution_reader_clamps_slotcount
    byte_order_helpers
    byte_order_log_long_counts
    byte_order_log_long_counts_viewer
    byte_order_snapshot_base_time
    byte_order_compressed_map_base_time
    byte_order_attribution_member
    byte_order_info_packet
    byte_order_pathfinder_blob
    lv_walk_base_anchor_lobby_log
    lv_walk_base_anchor_opening_snapshot
    lv_walk_base_anchor_ordinal
    lv_hide_lobby_window_mapping
    lv_hide_lobby_no_lobby_fallback
    lv_hide_lobby_no_marker_anchor
    lv_hide_lobby_periodic_snapshot
    lv_kill_tally_seek
    lv_alive_seek
    lv_load_steps
    lv_fast_forward_waits
    lv_same_map_runs
    lv_event_list_replay
    lv_event_list_pinned
    wbn_game_search_query_params
    wbn_game_search_query_comma_names
    wbn_game_search_address_round_trip
    wbn_game_search_accounts
    wbn_game_search_parse_page
    wbn_game_search_parse_counts
    wbn_game_search_parse_empty_page
    wbn_game_search_parse_capped
    wbn_game_search_parse_400
    wbn_game_search_parse_429
    wbn_game_search_parse_503
    wbn_game_search_dates
    wbn_game_search_chips
    wbn_game_search_layout
    wbn_game_search_query_longest
    wbn_game_search_parse_untrusted
    nav_outline_first_enter_shows
    nav_outline_first_space_shows
    nav_outline_first_arrow_shows
    nav_outline_code_focus_enter_acts
    nav_outline_quiet_focus_hidden
    nav_outline_ctrl_enter_not_claimed
    nav_outline_alt_arrow_not_claimed
    nav_outline_first_home_end_shows
    nav_outline_first_page_keys_shows
    nav_outline_destroyed_context_forgets_focus
    settings_rows_controls_line_up
    settings_rows_name_click_toggles
    settings_rows_narrow_stacks
    settings_rows_nav_order
    settings_rows_group
    mapgen_imgui_ids_unique
    controller_disconnect_reshows_after_popup
    controller_disconnect_reconnect_while_replaced
    controller_disconnect_reconnect_as_replaced
    controller_disconnect_close_drops_for_next_game
    tutorial_overlay_reshows_after_popup
    tutorial_overlay_close_drops_waiting
    lobby_chat_select_wrapped_row
    lobby_chat_select_across_newline
    lobby_chat_select_multibyte
    lobby_chat_select_link_row
    lobby_chat_select_append_keeps
    lobby_chat_select_clear_drops
    lobby_chat_select_right_click_line
    lobby_chat_select_touch
    browser_version_parse
    version_protocol_bytes
    clip_gif_len_sync
    clip_gif_record_mode
    clip_gif_meta_roundtrip
    clip_gif_meta_bad
    clip_gif_gallery_scan
    clip_gif_text_fill
    clip_gif_preview_cap
    clip_gif_current_game
    clip_gif_delete
    clip_gif_frame_count
    clip_gif_centre_crop
    clip_gif_names
    clip_gif_frame_box
    clip_gif_frame_drag
    clip_gif_crop_from_frame
    clip_gif_blit_view
    clip_gif_mode_state
    clip_gif_preview_play
    clip_gif_choose_crop
    clip_gif_default_frame
    clip_gif_meta_begin
    clip_gif_span_place
    clip_gif_zoom_axis
    clip_gif_span_drag
    clip_gif_zoom_grow
    clip_gif_window_place
    clip_gif_span_move
    clip_gif_grip_box
    clip_gif_frame_scale
    lv_snapshot_index_lookup
    lv_snapshot_index_ten_days
    lv_load_walk_fixtures
    lv_scene_feed_still
    lv_scene_feed_changes
    lv_logged_name_from_join_event
    lv_game_settings_from_walk
    lv_game_settings_absent
    lv_map_name_from_walk
    lv_map_name_absent
    lv_map_name_long_header
    lv_camera_load_fits_wide_grid
    lv_camera_centre_on_cell_stays_on_map
    lv_camera_resize_and_set_offset_clamp
    lv_camera_mouse_centre_click_stays_on_map
    lv_camera_arrow_nudge_stays_on_map
    blocks_stream
    stream_load
    stream_pump
    spec_seed_load
    spec_seed_load_real
    spec_record_pump
    spec_seed_decode_info
    log_path_empty_uses_autobase
    log_path_explicit_file_verbatim
    log_path_explicit_file_keeps_single_wbv
    log_path_directory_autonames_inside
    log_path_directory_trailing_slash_no_double
    log_path_directory_arg_appends_wbv
    alliance_reset_codec_roundtrip
    alliance_reset_decoder_rejects_short
    alliance_reset_reapply_publishes_one_event
    alliance_reset_apply_rebuilds_alliances
    alliance_reset_bots_synced_after_inplace_start
    alliance_reset_bots_synced_after_countdown_start
    alliance_reset_apply_keeps_owners
    alliance_reset_changed_matrix_keeps_owners
    alliance_reset_set_team_leaves_old_team
    alliance_leave_no_ally_top_seat_empty
    alliance_leave_no_ally_top_seat_enemy
    alliance_leave_no_ally_leaver_is_top_seat
    alliance_leave_hands_to_ally
    alliance_leave_hands_to_top_seat_ally
    alliance_request_accept_without_request_refused
    alliance_request_then_accept_allies
    alliance_request_requester_replaced_refused
    alliance_request_ranked_accept_refused
    alliance_request_refused_in_lobby
    alliance_request_cleared_at_round_start
    alliance_request_client_drops_departed_requester
    team_sides_accept_merges_groups
    team_sides_clear_moves_no_owner
    team_sides_pill_fires_at_ex_ally
    team_sides_base_refuels_ally_only
    team_sides_allies_share_base_win
    team_sides_client_takes_slot_in_game
    team_sides_fold_at_return_to_lobby
    team_sides_surrender_after_defection
    team_sides_ping_after_leave
    team_sides_track_identity_after_defection
    team_sides_midgame_joiner_team
    team_sides_set_team_keeps_player_alliance
    team_sides_accept_moves_whole_team
    team_sides_accept_from_no_team
    team_sides_accept_same_side_says_nothing
    team_sides_leave_takes_free_team
    team_sides_leave_with_no_free_team
    team_sides_free_team_rules
    team_sides_team_chat_follows_sides
    team_sides_panels_follow_team
    team_sides_infection_puts_leaver_back
    team_sides_rejoin_is_a_joiner
    team_sides_rejoin_keeps_team
    team_sides_rejoin_keeps_team_no_pills
    team_sides_rejoin_solo_keeps_team
    team_sides_join_without_rejoin_is_new
    team_sides_rejoin_next_round_is_new
    team_sides_rejoin_can_ally_refused
    team_sides_rejoin_ranked_keeps_team
    team_sides_rejoin_full_table_drops_oldest
    team_sides_rejoin_team_waits_for_rejoiner
    team_sides_rejoin_all_numbers_held
    team_sides_rejoin_timed_out_frees_team
    team_sides_rejoin_age_counts_frames
    team_sides_rejoin_unsigned_restores_at_join
    team_sides_rejoin_signed_in_waits
    team_sides_rejoin_signed_in_restored
    team_sides_rejoin_signed_in_solo_keeps_team
    team_sides_rejoin_signed_in_moved_seat_kept
    team_sides_rejoin_signed_in_leave_clears
    team_sides_rejoin_signed_in_outlives_same_name_join
    team_sides_rejoin_signed_in_outlives_same_name_rejoin
    team_sides_rejoin_signed_in_keeps_address
    team_sides_rejoin_web_record_marked
    team_sides_rejoin_signed_in_name_taken_restored
    team_sides_rejoin_no_record_confirm_changes_nothing
    team_sides_joiner_slot_before_join
    team_sides_lobby_joiner_keeps_rule
    team_sides_lobby_drops_empty_teams
    team_sides_soccer_puts_leaver_back
    team_sides_round_log_teams
    team_sides_held_seat_allied_in_round
    team_sides_free_team_keeps_setup
    team_sides_free_team_keeps_lobby_side
    team_sides_accept_rebuilds_table
    team_sides_leave_rebuilds_table
    team_sides_bot_added_in_round_is_allied
    team_sides_table_write_is_caught
    round_start_owners_kept_with_lobby_team
    round_start_owners_kept_after_manual_alliance
    treegrow_never_plants_on_deep_sea
    treegrow_reset_clears_stale_target
    treegrow_skips_square_man_is_building_on
    treegrow_still_grows_when_man_not_building_there
    pill_repair_tops_up_from_arrival_armour
    pill_repair_short_load_spends_what_it_has
    pill_repair_full_load_covers_a_dead_pill
    entity_removed_pill_is_gone_from_gameplay
    entity_removed_base_is_gone_from_gameplay
    entity_removed_start_is_never_chosen
    entity_tournament_removed_start_is_never_chosen
    entity_tournament_neutral_share_counts_live_bases
    entity_add_reuses_lowest_removed_slot
    entity_add_refused_when_full
    entity_remove_refuses_already_removed
    entity_remove_keeps_indices_above
    entity_blob_load_marks_every_item_live
    entity_event_codec_roundtrip
    entity_event_client_adds_at_fresh_index
    entity_event_client_add_reuses_removed_slot
    entity_event_client_remove_keeps_the_slot
    entity_event_client_add_lands_on_the_server_index
    entity_event_removed_index_sends_no_delta
    entity_event_wire_corpus_fixture
    entity_event_client_refuses_out_of_range_index
    entity_sync_codec_roundtrip
    entity_sync_client_clears_the_holes
    entity_sync_client_restores_the_live
    entity_sync_mask_above_the_count_ignored
    entity_sync_loopback_join
    entity_sync_wire_corpus_fixture
    entity_record_round_trip_per_kind
    entity_record_viewer_across_a_snapshot
    entity_record_removed_and_restored_pill_replays
    entity_record_brain_rect_skips_a_removed_pill
    entity_record_lobby_add_republishes_counts
    entity_record_lobby_removal_replays
    entity_record_seek_lands_on_the_right_liveness
    brain_removed_items_info_masks
    brain_removed_items_recording_masks
    btr_zstd_recording_reads_back
    btr_zstd_skip_across_blocks
    btr_gzip_skip_past_2gib
    btr_zstd_cut_file_reads_its_prefix
    btr_block_logs_compress
    brainrec_split_cuts_brain_logs_by_engine_tick
    pool_render_raw_matches_old_json
    pool_render_json_and_bad_blocks
    starts_pick_cluster_nearest_teammate
    starts_pick_farthest_when_solo
    starts_pick_none_when_all_taken
    starts_pick_spreads_on_side
    starts_pick_unsided_takes_far_side
    starts_batch_reserved_lands_exact
    starts_batch_unreserved_avoids_reserved
    starts_batch_stale_reservation_falls_through
    starts_batch_duplicate_honors_first
    starts_batch_null_reservations_place_normally
    starts_batch_solo_random_seed
    starts_batch_teams_cluster_and_separate
    starts_batch_team_anchor_jitter_varies
    starts_open_ideal_friendly_pill_eligible
    starts_open_ideal_removed_pill_ignored
    starts_open_removed_start_never_chosen
    starts_border_start_dropped
    starts_border_all_border_kept
    starts_border_compressed_load_agrees
    starts_border_named_inactive_safe
    starts_border_harvard_yard
    pills_border_pill_dropped
    bases_border_base_dropped
    items_border_all_border_kept
    items_border_compressed_load_agrees
    items_border_game_ignores
    pills_border_old_tutorial
    start_side_mask_sectors
    start_side_mask_degenerate_bbox
    start_side_eligible_closed_mask
    lobby_side_axis_two_team_pair
    lobby_side_axis_pair_classification
    lobby_side_axis_click_targets
    lobby_start_shared_prefix_len
    lobby_start_shared_prefix_label
    lobby_start_shared_name_label
    lobby_start_shared_owner_fold
    starts_scatter_avoids_existing_tanks
    starts_scatter_falls_back_when_crowded
    starts_side_team_stays_on_its_side
    starts_side_overflow_rides_own_side
    starts_side_never_crosses_when_opposite_free
    starts_side_any_matches_legacy
    starts_side_reservation_beats_side
    starts_side_empty_side_falls_back
    starts_side_quota_capped_by_eligible
    starts_side_any_team_kept_off_chosen_side
    starts_side_spreads_across_corners
    starts_side_spread_balances_corners
    starts_side_spread_keeps_its_tier
    starts_side_spread_two_teams_one_side
    starts_side_spread_unsided_team_confined
    starts_side_unsided_team_takes_far_side
    starts_side_shared_side_anchor_stays_on_side
    lobby_team_side_clamps_and_rejects_non_host
    lobby_side_change_repicks_everyone
    lobby_unassign_and_team_side_claims
    lobby_map_change_releases_off_side
    lobby_non_host_off_side_claim_rejected
    lobby_any_team_claim_kept_off_chosen_side
    lobby_default_sides_on_startup
    lobby_default_sides_host_choice_survives
    lobby_default_sides_reapplied_when_empty
    lobby_default_sides_joiner_start_on_side
    lobby_default_sides_balance_repicks
    lobby_default_sides_ds_bot_batch_repicks
    lobby_default_sides_rename_keeps_fill
    lobby_default_sides_round_end_reset
    lobby_default_sides_reset_before_seating
    lobby_default_sides_solo_host_any_keeps_south
    lobby_default_sides_balance_keeps_hand_pick
    lobby_default_sides_shape_rule
    lobby_default_sides_map_shape
    lobby_default_sides_map_change
    lobby_default_sides_map_change_repeated
    lobby_default_sides_same_side_pick_kept
    lobby_ds_bot_team_naming_pools
    lobby_ds_bot_start_teams
    lobby_bot_default_team_on_add
    lobby_ds_bot_default_brain
    lobby_default_sides_nolobby_teamsides
    starts_side_end_to_end_four_v_twelve
    starts_side_region_sweep
    starts_side_unsided_kept_off_chosen_side
    starts_side_two_team_lobby_mirrors
    starts_side_team_change_repicks_stale
    mod_lobby_starts_mac_bolo_keeps_opposite_sides
    mac_bolo_settings_defaults_play_old_rules
    mac_bolo_settings_each_part_off
    mac_bolo_first_start_lobby_off_uses_mac_pick
    mac_bolo_spawn_starts_off_engine_picks
    mac_bolo_setting_changed_after_attach
    mac_bolo_setting_changed_between_rounds
    mac_bolo_spawn_pick_keeps_enemies_off
    choose_start_lobby_arg_hand_picked
    choose_start_lobby_arg_team_side
    choose_start_lobby_arg_nil_without_reservation
    choose_start_override_releases_reservation
    choose_start_override_onto_other_reservation
    choose_start_script_ignoring_lobby_unchanged
    input_redundancy
    input_rate_limit_keeps_trailer
    bases_closest_for_player
    base_stock_visibility
    base_half_tick_per_sim_sequence
    base_half_tick_other_sim_does_not_disturb
    base_refuel_partial_give_armour
    base_refuel_partial_give_shells_and_mines
    base_refuel_partial_give_classic_rules
    base_refuel_whole_give_unchanged
    base_armour_fog_of_war
    base_armour_reveal_in_range
    base_death_prediction_replay_tick
    base_death_prediction_authority
    gunsight_reconciliation
    tank_alliance_unfielded_shows_no_tank
    tank_alliance_unfielded_status_tile
    tank_damage_exact_armour_survives
    tank_damage_overkill_destroys
    tank_damage_partial_survives
    tank_destroyed_snapshot_round_trip
    tank_knockback_heading_symmetric
    tank_knockback_follows_shell_angle
    tank_knockback_speed_untouched
    tank_knockback_large_step
    tank_knockback_settles_to_zero
    tank_knockback_armour_paths
    tank_knockback_timing_drive
    tank_knockback_replaces_mines
    tank_knockback_rules_respawn
    tank_mine_sweep_follows_heading
    tank_knockback_mac_off_ignores_bonus
    wsim_hold_push_still
    wsim_hold_push_driving
    wsim_hold_push_brake
    wsim_hold_push_building
    wsim_hold_push_two_hits
    wsim_dodge_still
    wsim_dodge_moving
    wsim_dodge_two_hits
    wsim_dodge_pill
    wsim_dodge_pill_moving
    wsim_dodge_blast
    wsim_dodge_blast_back
    wsim_dodge_expiry
    wsim_dodge_stuck_bless
    wsim_dodge_margin
    wsim_dodge_pick_clean
    wsim_dodge_choose
    tank_status_wire_bits
    tank_status_wire_start_find_round_trip
    two_clients_full_sync_independent
    voice_flags_snapshot_masking
    voice_talking_codec
    voice_everyone_codec
    scenario_popup_codec
    scenario_popup_client_queue
    scenario_popup_round_over
    tutorial_tokens_quick_build
    scenario_status_tokens_expand
    tutorial_tokens_long_key_names
    tutorial_tokens_malformed
    tutorial_tokens_split
    tutorial_tokens_utf8_cut
    tutorial_tokens_random_input
    tutorial_text_fits
    tutorial_text_well_formed
    scenario_announce_waits_for_popup
    sim_rules_codec_roundtrip
    sim_rules_codec_golden
    voice_talking_stops_in_countdown
    voice_talking_clears_on_leave
    fx_viewport_cull
    viewport_floor
    sound_event_codec
    sound_delivery_builder
    sound_payload_shape
    sound_pan_dist_encoding
    sound_positional_off_centred
    sound_gains_table
    sound_gains_centre_unity
    sound_gains_never_above_unity
    sound_gains_mirror
    sound_dist_variant_by_band
    sound_positional_off_unity
    view_rects_default_baseline
    view_rects_always_base_ally
    view_rects_off
    view_rects_decay
    view_rects_dead_player
    view_pill_pos_current
    view_pill_pos_reveal
    view_pill_update_event_fogged
    view_pill_pos_bot_advantage
    view_pill_pos_allied
    view_pill_reveal_full_sync
    view_bot_ally_pill_sends_tank
    view_bot_ally_pill_decay_bypass
    view_bot_ally_pill_always_one_rect
    tree_hide_enemy
    tree_hide_ally_option
    lgm_visibility_tank_in_trees
    lgm_visibility_tank_visible
    view_state_key_grants_rect
    view_state_bad_claims_degrade
    view_state_invalidation
    view_state_lifecycle
    view_state_resend
    view_cycle_pick_order
    view_cycle_pick_policy
    view_cycle_pick_direction
    view_target_codec
    control_event_names
    view_target_apply
    view_cycle_bases
    view_cycle_base_direction
    view_cycle_allies
    view_cycle_ally_direction
    view_cycle_exits
    view_cycle_decay_skip
    view_cycle_eligible_mask
    view_cycle_ally_stub
    view_cycle_stale_pill
    view_cycle_moved_pill
    view_cycle_ally_follow
    view_cycle_ally_follow_clientsim
    pill_pos_current_lookups
    pill_pos_current_num_split
    pill_pos_current_duplicate_square
    pill_pos_current_snapshot_apply
    pill_pos_current_server_unchanged
    brain_pills_skip_moved_square
    pill_pos_current_moved_state
    pill_pos_current_carry_cycle
    viewport_calc_square_pure
    viewport_calc_pill_square_moved
    overview_regions
    overview_reveal
    overview_freeze_no_leak
    overview_pill_capture
    overview_reset
    overview_pill_under
    overview_pill_under_cleared
    overview_decay_mirror
    overview_decay_view_exit
    overview_policy_baseline
    overview_policy_pills_and_allies
    overview_policy_categories
    overview_policy_decay
    overview_loopback
    overview_camera
    overview_scroll
    overview_fog
    fog_style_looks
    fog_style_setting
    fog_road_edges
    fog_road_edge_masks
    fullscreen_key_action
    settings_shortcut
    settings_locks
    lobby_slot_follows_rename
    rename_own_capitals
    status_draw_hold
    text_cache_slot_pick
    overview_hud_layout
    newswire_slide
    sight
    sight_shadow
    sight_shadow_cost
    sight_shadow_overflow
    overview_dead_tank
    overview_entities
    overview_removed_item_has_no_region
    overview_gunsight
    tank_pos_dead
    overview_snapshot_mirror
    overview_snapshot_isolation
    overview_snapshot_filter
    overview_snapshot_generation
    overview_snapshot_own_fireball
    overview_snapshot_removed_item_has_no_label
    overview_snapshot_corner_keeps_self
    overview_snapshot_fogged_pill_keeps_number
    item_labels_not_found
    mapview_sprite_classic
    mapview_sprite_ladder
    mapview_sprite_shell_tip
    mapview_sprite_lgm_snap
    mapview_camera_split
    mapview_overlay_gunsight
    mapview_overlay_tank_label
    mapview_overlay_tank_label_smooth
    mapview_overlay_cursor
    mapview_overlay_item_labels
    map_colours_item_kind
    map_colours_terrain
    map_colours_markers
    map_colours_palette_key
    map_colours_team
    window_colours_skin
    map_markers_tank_reach
    map_terrain_sprite
    map_terrain_simple
    map_terrain_item
    mapview_tiles_zoom1
    mapview_tiles_zoom2_sheet1
    mapview_tiles_zoom2_sheet2
    mapview_tiles_zoom3_sheet1
    mapview_tiles_zoom3_sheet3
    mapview_tiles_zoom4_sheet1
    mapview_tiles_zoom4_sheet4
    mapview_draw_tanks_look
    mapview_draw_tanks_unchanged
    mapview_draw_tank_markers_look
    tank_label_facts_repeatable
    tank_label_facts_icons
    tank_label_facts_voice
    tank_label_facts_live
    stall_advances_processed_tick
    stall_bothost_stale_keys
    turn_release_no_overshoot
    turn_gap_preserves_ramp
    turn_long_gap_no_duplicate
    stall_mine_late_lays_once
    stall_mine_duplicate_not_relaid
    stall_fire_not_harvested
    stall_never_fires
    stall_brief_trough_no_advance
    stall_long_dry_advances
    stall_lockout_rebase
    stall_lockout_rebase_once_per_tick
    stall_recovery_no_gap_fill
    hitch_logged
    wb_log_console_no_init
    wb_log_console_file
    wb_log_console_off
    wb_log_console_long
    wb_log_console_off_sdl
    wb_log_shutdown_silent
    wb_log_console_libc_format
    input_catchup
    catchup_ignores_redundant_duplicates
    input_tick_offset_adopts_jump
    build_harvest_stale
    build_harvest_valid
    build_harvest_busy_queues
    lgm_request_valid
    lgm_request_quiet
    lgm_quit_drops_carried_pill
    lgm_unfield_drops_carried_pill
    position_history_lookup
    lgm_kill_absent_on_shooter_screen
    lgm_kill_rewound_position
    lgm_kill_pill_shell_present
    lgm_kill_short_history
    lgm_kill_seen_out_back_in_tank
    lgm_kill_seen_out_outside_blast
    lgm_kill_seen_out_pill_shell
    lgm_kill_seen_out_no_record
    lgm_kill_seen_out_already_dead
    lgm_kill_seen_out_tank_hit_blast
    lgm_kill_seen_out_dead_tank
    lgm_blast_dead_pill_edge
    lgm_blast_dead_pill_far_corner
    lgm_blast_live_pill_unchanged
    lgm_blast_pill_kill_shot
    lgm_blast_wall_rubble_shot
    lgm_blast_forest_shot
    lgm_blast_boat_shot
    lgm_blast_shore_shot
    lgm_blast_bridge_shot
    lgm_blast_road_open_ground
    lgm_blast_mined_bridge_shot
    lgm_blast_shell_runs_out_dead_pill
    lgm_blast_shell_hits_tank_dead_pill
    lgm_blast_tank_explosion_kills_pill
    lgm_start_offset
    braindbg_second_round_new_dir
    lgm_draw_own_matches_wire
    lgm_draw_centre_error_bounds
    jitter_buffer_grow
    shell_projection
    shell_projection_match
    sim_rules_classic_defaults
    sim_rules_validate_ranges
    sim_rules_copies_follow
    sim_rules_terrain_caps_follow
    sim_rules_river_cap_moves_drowning
    sim_rules_base_regen_seed_follows
    sim_rules_terrain_life_follows
    sim_rules_base_empties_without_wrapping
    sim_rules_pill_empties_without_wrapping
    sim_rules_pill_shell_damage_follows
    sim_rules_pill_angry_divisor_follows
    sim_rules_pill_massage_follows
    sim_rules_pill_aim_mac
    sim_rules_tank_collision_mac
    sim_rules_mac_halfway_heading
    sim_rules_tank_deep_sea_safe
    lgm_build_square_terrain_speed
    pill_aim_lead_follows_shell_start_add
    pill_shell_cap_off_is_no_limit
    pill_shell_cap_does_not_retarget
    pill_shell_cap_loses_shot_and_reloads
    pill_shell_cap_out_of_range_clears_just_seen
    pill_shell_cap_counts_same_update_shots
    pill_shell_cap_ignores_tank_shells
    pill_aim_budget_past_a_byte_ends
    pill_aim_budget_one_aims_at_tank
    sim_rules_tank_explosion_follows
    sim_rules_water_loss_follows
    sim_rules_pairs
    sim_rules_capture_threshold_moves
    sim_rules_builder_cost_follows
    sim_rules_are_classic
    sim_rules_obs_refuses_non_classic
    obs_events_every_type_classified
    obs_events_kills
    obs_events_hits
    obs_events_builders
    obs_events_sound_ids
    obs_events_pill_killed
    sim_rules_shell_flight_follows
    sim_rules_brain_shot_follows
    sim_rules_worldsim_pill_follows
    wsim_fix_drive_while_sliding
    wsim_fix_hit_damage
    wsim_fix_capture_exit
    wsim_own_pills_solid
    wsim_engaged_pill
    wsim_route_rejoin
    wsim_our_track
    wsim_real_speed
    sim_rules_boat_speed_follows
    sim_rules_obs_reload_follows
    sim_rules_describe_names
    sim_rules_describe_reload
    sim_rules_describe_ratios
    sim_rules_describe_units
    sim_rules_phrase
    sim_rules_range_every_rule
    sim_rules_range_matches_check
    sim_rules_range_paired
    sim_rules_desc_table
    sim_rules_desc_range_phrase
    screen_bullets_build
    ping_smoother
    lobby_ping_color
    client_timing
    interp_render
    interp_respawn_no_death_flash
    interp_no_stale_flash_after_gap
    snapshot_compaction
    edge_send_predicate
    error_smoothing
    shells_survive_cleared_lgm_slot
    ping_kick_defers_teardown
    ping_kick_clears_strikes_on_disconnect
    tkexp_lgm_pairing
    tank_blast_at_shell_place
    early_blast_place
    early_blast_claim_explosion
    early_blast_server_end
    early_blast_sound
    early_blast_sound_type_place
    early_blast_tank_in_forest
    early_blast_boat_grass_silent
    early_blast_timeout
    tank_blast_kill_at_shell_place
    tank_blast_zero_rewind_unchanged
    tank_blast_hit_decision_unchanged
    tank_blast_builder_on_shooter_screen
    tank_blast_builder_check_record
    tank_blast_absent_builder_lives
    tank_blast_builder_back_in_tank
    tank_blast_pill_shell_builder_now
    tank_blast_no_record_builder_now
    shell_blast_pill_hit_on_shooter_screen
    tank_hit_mines_rule_on_sets_off
    tank_hit_mines_rule_off_spares
    tank_hit_mines_rule_off_ground
    man_dead_pill_speed_road
    man_dead_pill_speed_terrain_rule
    man_dead_pill_speed_follows_road_rule
    man_dead_pill_walk_ticks
    man_dead_pill_walk_across_water
    man_dead_pill_lifted_waits_for_tank
    man_dead_pill_brain_walk
    mapedit_brush_footprint
    mapedit_brush_3d_tools
    mapedit_view3d_selection
    mapedit_view3d_pending
    mapedit_view3d_region_edge
    lgm_parachute_speed_same_on_every_heading
    lgm_parachute_speed_takes_a_fraction
    lgm_parachute_wide_step_lands
    lgm_parachute_moved_in_flight
    lgm_parachute_put_back_starts_exact
    lgm_blast_shape_half_square
    lgm_blast_shape_mac_box
    lgm_blast_shape_mac_area
    lgm_blast_shape_solid_square
    lgm_blast_shape_classic_matches_old
    lgm_blast_shape_pill_range
    lgm_blast_shape_classic_144
    lgm_blast_shape_for_version
    teleport_erases_tank_rewind_record
    teleport_shell_hits_new_place
    teleport_rewind_refills
    teleport_builder_rewind_record
    teleport_parachute_erases_builder_record
    slot_join_erases_tank_rewind_record
    slot_join_shell_hits_new_tank
    slot_join_rewind_refills
    slot_join_erases_builder_rewind_record
    slot_refield_erases_rewind_records
    shell_rewind_pill_shell_tank_present
    shell_rewind_tank_full_comp
    shell_rewind_builder_one_less
    loopback_join
    loopback_join_loss
    # The builder walled in behind his own tank under pillbox fire. The
    # lagged case was the bug report written as a test: it died every run
    # until pill shells stopped being rewound, and about one run in three
    # when he started 16 units out, before the offset first went to 64. At
    # 16 a hit can still kill him in his first 2 ticks out. The test now runs
    # on a fixed clock, so its order lands at the same tick every run, outside
    # that window. The nolag case is its control.
    lgm_wall_behind_tank_under_fire_lagged
    lgm_wall_behind_tank_under_fire_nolag
    loopback_password
    # The server rewinding a builder when a shell goes off near him: a lagged
    # shooter, its clean-link control, the rewind window's bound, and a pill
    # shell testing the man where he is, whatever his owner's lag.
    lgm_kill_rewind_lagged_shooter
    lgm_kill_rewind_nolag_control
    lgm_kill_rewind_bounded
    lgm_kill_rewind_pill_owner_lag
    loopback_lobby_running_loss
    loopback_quiet_lobby_control_loss
    loopback_command_liveness
    loopback_command_queued_behind_map_change
    loopback_command_submitted_during_rejoin
    loopback_map_change_keeps_own_flags
    loopback_channel
    loopback_hitch_recovers
    prediction_slow_tank_no_corrections
    loopback_quit_keeps_peer
    loopback_join_accept_lost_ready
    send_drains_channels_multi_frame
    send_cap_join_download_play
    send_cap_snapshot_keeps_bases_and_pills
    loopback_v6_join_download_disconnect
    loopback_mixed_family_one_server
    loopback_ipv4_fallback_socket
    reply_source_recv_reports_local_v6
    reply_source_recv_reports_local_v4_mapped
    reply_source_send_from_local
    reply_source_ipv4_socket
    reply_source_slot_stores_local
    best_effort_not_dropped
    effect_burst_not_starved_by_reliable
    post_game_segment_applied
    quit_burst_all_delivered
    player_mute_mask_roundtrip
    lock_channel
    loopback_map_preview
    loopback_map_preview_request_lost
    loopback_map_preview_request_gives_up
    loopback_map_preview_late_busy_kept
    loopback_brain_docs_fetch
    loopback_brain_docs_spectator
    lobby_bot_pool_join_sends_only_the_id
    loopback_bot_pool_fetch
    loopback_bot_pool_same_not_fetched
    bot_pool_refresh_retakes_catalogue
    bot_pool_label_team_picks_only_chosen
    loopback_bot_pool_survives_bulk_rebase
    bot_pool_ds_teams_skip_numbered_custom
    bot_pool_ds_teams_skip_numbered_default
    bot_pool_ds_start_names_from_pools
    bot_pool_ds_start_names_no_team
    bot_pool_lobby_team_meta_keeps_pool
    loopback_brain_docs_survives_bulk_rebase
    loopback_map_upload
    loopback_map_change_busy_lifts
    loopback_map_upload_list_after_rejoin
    upload_begin_golden
    script_upload_begin_refusals
    loopback_script_upload_at_cap
    loopback_script_upload_refused
    script_upload_client_refusals
    loopback_script_upload_lands_listed
    loopback_script_upload_package_listed
    loopback_script_upload_bound_refused
    loopback_script_upload_syntax_line
    script_upload_name_taken
    script_upload_persist_caps
    script_upload_accept_refusals
    script_upload_session_emptied
    script_upload_listing_sees_own_removal
    script_upload_reset_drops_session_picks
    loopback_script_upload_plays_next_round
    script_upload_list_source
    loopback_script_upload_source_on_wire
    loopback_script_upload_list_after_done
    lobby_script_rows_states_by_name
    lobby_script_rows_case_only_match
    lobby_script_rows_workshop_id_matches
    lobby_script_rows_workshop_id_differs
    lobby_script_rows_in_process
    lobby_script_rows_order
    lobby_script_rows_truncated
    scenario_local_scripts_listed
    loopback_download_join
    loopback_download_midgame
    loopback_resync
    loopback_map_change_clean
    loopback_map_change_loss
    loopback_join_accept_loss
    loopback_join_accept_loss_midgame
    gate1_viewtick_loopback
    gate1_host_noop
    interp_jitter_e2e
    join_version_gate
    join_ask_rejoin_live_record_asks
    join_ask_rejoin_without_flag_joins
    join_ask_rejoin_want_rejoin_joins
    join_ask_rejoin_no_record_joins
    join_ask_rejoin_timed_out_joins
    join_locked_rejoin_address_seats
    join_locked_rejoin_no_match_rejects
    join_locked_rejoin_wbn_sign_in_not_seated
    join_locked_rejoin_wbn_verified_seats
    join_locked_rejoin_wbn_fail_rejects
    join_locked_rejoin_wbn_other_name_rejects
    join_locked_rejoin_wbn_timeout_rejects
    join_locked_rejoin_ask_gets_question
    join_locked_rejoin_unlocked_unchanged
    join_locked_rejoin_web_record_no_address
    join_rate_limit
    join_rate_limit_ds_child
    join_rate_limit_v6_same_prefix
    join_rate_limit_v6_other_prefix
    cookie_handshake
    cookie_handshake_v6
    map_amp_gate
    map_reask_throttle
    map_resync_cut_and_deliver_once
    map_resync_duplicate_request_no_recut
    map_resync_send_gate_holds
    map_resync_stale_gen_rejected
    map_compress_roundtrip_stock
    map_compress_capacity_refuses
    map_compress_incompressible
    map_compress_rejects_damaged
    map_compress_roundtrip_mutated
    map_compress_rejects_null_handles
    map_checksum_ignores_mines
    map_resync_base_crater_converges
    map_pill_mine_cleared_on_load
    map_carried_pill_keeps_terrain
    map_shadow_tracks_real
    map_shadow_crc_matches
    map_shadow_blob_identical
    map_shadow_seed_lifecycle
    map_shadow_cull_withholds
    map_shadow_sweep_converges
    map_shadow_sweep_bounds
    map_shadow_round_start_capture
    map_shadow_join_seeds_round_start
    map_shadow_round_start_fallback
    pill_shadow_tracks_real
    pill_shadow_crc_matches
    pill_shadow_blob_identical
    pill_shadow_fullsync_move_matches
    pill_shadow_withheld_crc_matches
    pill_shadow_moved_terrain_resent
    pill_shadow_in_tank_terrain_kept
    pill_shadow_on_square_terrain_kept
    pill_shadow_moved_revealed_converges
    pill_shadow_moved_no_blob_terrain_kept
    loopback_map_cull
    loopback_map_cull_resync
    loopback_map_unculled_drop_heals
    console_bot_set
    sound_delivery_wire_cull
    sound_tier_playback
    view_ally_loopback
    resync_finalize_corrupt_keeps_gen
    resync_finalize_valid_advances_gen
    install_compressed_map_rejects_garbage
    resync_debounce_threshold
    conn_migration_rehome
    conn_migration_e2e
    viewtick_rewind
    viewtick_rewind_bot_host
    viewtick_displayed_tick
    wire_corpus
    channel_mux
    channel_mux_control_queues_past_window
    channel_mux_control_backlog_delivers_in_order
    channel_mux_control_backlog_full_refuses
    channel_mux_game_channel_still_refuses_at_window
    channel_mux_control_reset_clears_backlog
    channel_mux_bulk_wide
    channel_mux_wide_recv_held_segments_not_a_gap
    spectator_ring
    spectator_stream_has_pause_records
    spectator_ring_nolog
    spectator_ring_nolog_tick_anchors
    spectator_replay
    spectator_config
    spectator_delay_pref
    spectator_join
    spectator_roster_publish
    spectator_slot_codec
    spectator_chat_codec
    stats_seed_codec
    spectator_chat_routing
    spectator_chat_log
    spectator_chat_catchup
    spectator_connect
    spectator_client_lobby_intake
    spectator_command_reject
    spectator_lobby_readonly
    spectator_seed_integration
    spectator_capture
    spectator_log
    spectator_seed
    spectator_lobby_subscribe
    spectator_control_filter
    spectator_subscriber_capacity
    spectator_roster_to_spectators
    spectator_lobby_cutover
    loopback_spectator_lobby
    bulk_transfer
    round_log_header_roundtrip
    round_log_sink_rejection_realigns
    round_log_refused_when_unavailable
    overflow_guards
    channel_reset_codec_roundtrip
    channel_reset_two_slot_baselines
    packet_type_names
    punch_addr_codec
    punch_request_build
    punch_notify_dispatch
    punch_probe_reply_status
    ping_binding_encode_decode
    ping_binding_match
    ping_binding_direct
    ping_binding_format
    ping_pie_slices
    ping_surface_choice
    ping_edge_sides
    ping_edge_corner
    ping_edge_size_from_distance
    ping_edge_name_anchor
    ping_rect_inset
    scenario_marker_ground_place
    ping_event_wire
    ping_sound_fallback
    ping_name_truncate
    ping_dispatch_accepts_and_builds_event
    ping_dispatch_rejects_lobby
    ping_dispatch_rejects_empty_slot_and_out_of_range
    ping_dispatch_map_range_bound
    ping_dispatch_rejects_bad_kind
    ping_dispatch_rate_limit
    ping_dispatch_spam_30s_window
    ping_dispatch_new_round_clears_rate_limit
    ping_dispatch_smart_pings_off
    ping_reaches_team_only
    ping_mute_relay_skip
    ping_mute_client_mirror_cleared_on_leave
    ping_sender_name_empty_for_unused_slot
    ping_world_marker_alpha
    ring_anim_at
    game_settings_blob
    ping_network
    lang_name_table
    mapgen_size_bounds
    mapgen_legacy_seed_unchanged
    mapgen_maker_seed_roundtrip
    mapgen_maker_deterministic
    mapgen_maker_valid
    mapgen_size_all_types
    mapgen_maker_room_kinds
    mapgen_maker_hashes
    mapgen_maker_outline_set
    mapgen_maker_one_land
    mapgen_maker_style_levers
    mapgen_maker_style_seed_roundtrip
    mapgen_maker_style_same_map
    mapgen_maker_chew_toy_safe_bases
    mapgen_maker_deathhand_safe_bases
    mapgen_maker_diag_roads_join
    mapgen_maker_objects_symmetric
    dialog_quit
    screencalc_river_road_counts_as_water
    screencalc_river_arms_of_road_centred_cross
    screencalc_crater_patterns
    screencalc_crater_neighbour_kinds
    lv_crater_pieces_match_game
    screencalc_crater_sprites
    screen_lists_tank_look
    screen_lists_tank_name_cut
    screen_lists_lgm_slot
    mdns_discovery
    mdns_discovery_aaaa_only
    mdns_discovery_both_prefers_v4
    mdns_discovery_link_local_scope
    mdns_platform_pairs
    mdns_view_txt_roundtrip
    client_type_matches_platform
    client_type_name_round_trips
    map_load_clamps_base_fields
    map_load_clamps_pill_fields
    map_load_clamps_start_dir
    client_slot_reassign_carries_tank_and_lgm
    client_slot_reassign_same_slot_is_stable
    client_slot_reassign_back_to_zero
    players_oob_index_safe
    control_oob_player_dropped
    input_gate_taxonomy
    input_source_autoslow
    key_claims
    addrparse_host_only
    addrparse_host_port
    addrparse_scheme
    addrparse_trailing_path
    addrparse_whitespace
    addrparse_port_bounds
    addrparse_bad_port
    addrparse_empty
    addrparse_bracketed
    addrparse_bare_ipv6
    addrparse_ipv6_scope
    addrparse_ipv6_scheme
    addrparse_format_host_port
    addrparse_steam_connect
    boloaddr_roundtrip_v4
    boloaddr_roundtrip_v6
    boloaddr_link_local_scope
    boloaddr_mapped_key_equal
    boloaddr_scope_in_key
    boloaddr_prefix_key
    boloaddr_port_zero
    boloaddr_parse_rejects
    boloaddr_no_mapped_text
    boloaddr_classify
    boloaddr_from_sockaddr
    boloaddr_resolve_literals
    boloaddr_resolve_prefer_v4
    boloaddr_to_family
    boloaddr_any
    boloaddr_v4
    boloaddr_from_v4
    boloaddr_local_for_route
    mapchooser_scenario_filter
    bg_map_pick_skips_tutorials
    tutorial_maps_shipped_path
    tutorial_maps_popup_pauses
    tutorial_maps_script_has_popup
    tutorial_popup_first_look
    scenario_host_popup_nil_outside_tutorials
    scenario_host_popup_in_tutorial
    scenario_validate_popup_tutorial_only
    scenario_host_shipped_tutorial_rooted
    scenario_host_popup_unsafe_unreachable
    bot_pool_builtin_defaults
    bot_pool_install_and_clamp
    bot_pool_install_dedup_and_drop
    bot_pool_reset_restores_builtin
    bot_pool_pick_unique_and_overflow
    bot_pool_json_load_roundtrip
    bot_pool_json_missing_file_keeps_active
    bot_pool_wire_roundtrip
    bot_pool_wire_builtin_roundtrip
    bot_pool_wire_rejects_garbage
    proxy_meta_parse_roundtrip
    proxy_meta_parse_truncation_safe
    proxy_meta_parse_oversized_name
    proxy_meta_parse_prefs_clamps
    tick_core_active_local_no_double_step
    tick_core_passive_local_pumps_keys_half
    tick_core_lobby_preserves_parity
    transport_ticks_server_lifecycle
    local_join_slot_after_seated_bots
    client_front_pause_reasons_independent
    client_front_pause_repeat_reports_no_edge
    client_front_pause_outside_table_refused
    await_join_connected_immediate
    await_join_lobby_latch
    await_join_timeout_and_error
    md5_rfc1321_vectors
    md5_block_boundaries
    md5_streaming_matches_oneshot
    net_impair
    srv_impair_peer_lanonly
    lobby_time_minutes_valid
    lobby_time_limit_reaches_round
    lobby_time_limit_removed_reaches_round
    lobby_time_limit_empty_reset
    lobby_hidden_mines_client_follows
    lobby_hidden_mines_in_place_start
    lobby_hidden_mines_empty_reset
    control_overflow_defers_disconnect
    join_collision_verified_rejects_will_auth
    join_collision_verified_flag_irrelevant
    join_collision_unverified_will_auth_admits
    join_collision_unverified_no_auth_rejects
    claim_resolve_free_promotes
    claim_resolve_free_ignores_holder_flag
    claim_resolve_unverified_preempts
    claim_resolve_verified_keeps_temp
    base_timer_cleared_on_leave
    base_timer_not_inherited_next_round
    autolock_locks_on_start_inplace
    autolock_locks_on_start_wire
    autolock_join_blocked_after_start
    autolock_lobby_stays_open
    autolock_released_on_return_to_lobby
    no_autolock_stays_open_on_start
    round_transition_tick_does_not_block
    round_transition_during_rotation_deferred
    round_transition_worker_down_sends_inline
    round_transition_failed_register_no_announce
    round_transition_game_over_ahead_of_quit
    round_transition_worker_down_game_over_first
    round_transition_deferred_keeps_game_over
    round_transition_empty_reset_reports
    round_transition_empty_rotation_reports
    round_transition_closing_reports
    game_result_all_bases_alliance
    game_result_team_win
    game_result_surrender
    game_result_time_limit
    game_result_tick_limit
    game_result_vote_lobby
    game_result_limit_keeps_vote_reason
    game_result_abandoned
    game_result_scenario_winner
    game_result_scenario_no_winner
    game_result_bots_only
    game_result_no_lobby_reports
    game_result_server_empty_and_shutdown
    game_result_lobby_reports_nothing
    game_result_winner_on_no_team
    game_result_leave_and_rejoin_two_rows
    game_result_bot_removed_and_added
    game_result_stays_capped
    game_result_leave_after_end_not_a_leaver
    reauth_result_after_slot_reuse_discarded
    reauth_result_stamps_slot
    reauth_repeat_while_verify_out_refused
    reauth_result_outruns_grace_stamps_once
    reauth_result_failure_releases_anonymous_join
    reauth_result_lost_still_announces
    reauth_web_code_verified_off_tick
    reauth_web_code_after_slot_reuse_discarded
    reauth_web_code_guest_stamped
    reauth_web_code_key_stored_and_left
    reauth_web_guest_name_taken_suffixed
    reauth_web_guest_refused_name_keeps_join_name
    reauth_web_first_verify_failure_retries_soon
    reauth_web_account_renames_unverified_holder
    reauth_web_account_beside_verified_keyless
    reauth_web_code_clears_claim
    reauth_web_rename_refused
    reauth_web_keepalive_reverifies
    reauth_web_rotation_reverify_keys_join
    reauth_web_rotation_reverify_failure_unkeyed
    maprotate_restarts_round_and_rearms
    maprotate_boot_does_not_rotate_while_empty
    maprotate_gameover_is_not_terminal
    maprotate_vote_return_is_not_terminal
    maprotate_defers_wbn_update_until_key_rotated
    autoclose_boot_does_not_close_while_empty
    autoclose_closes_after_last_player_leaves
    autoclose_lobby_boot_waits_for_a_joiner
    autoclose_failed_bot_add_leaves_check_armed
    autoclose_human_leaves_bots_stay_closes
    autoclose_bots_only_never_closes
    autoclose_lobby_round_human_leaves_closes
    autoclose_lobby_round_ticks_to_lobby_closes
    autoclose_lobby_all_quit_in_hold_closes
    game_vote_state_codec_surrender_passed
    game_vote_state_codec_back_to_lobby
    game_vote_state_decoder_rejects_short
    server_text_codec_via_chat_wire
    vote_surrender_blocked_without_lobby
    vote_back_to_lobby_blocked_without_lobby
    lobby_add_bot_past_host_capacity
    server_bot_slots_codec
    server_bot_slots_not_a_setting
    server_bot_slots_locked
    server_bot_slots_floor
    lobby_bot_count_counts_only_connected_bots
    empty_return_to_lobby_removes_bots_and_unlocks
    bot_pool_wire_chunk_transport
    bot_pool_catalog_id
    bot_pool_label_one
    bot_pool_label_several_spaces_case
    bot_pool_label_unknown_falls_back
    bot_pool_label_mixed_known_unknown
    bot_pool_label_file_path_still_loads
    bot_pool_label_path_missing_not_label
    bot_pool_label_none_same_draws
    bot_pool_label_dir_not_file
    bot_pool_label_shipped_missing
    bot_pool_label_catalog_carries_filter
    bot_pool_label_unknown_cut_utf8
    voice_core_roundtrip
    voice_core_reset_matches_fresh
    voice_core_fade_apply
    voice_device_resolve
    voice_peak
    voice_segment_roundtrip
    voice_segment_rejects_malformed
    voice_jitter_ordering_and_plc
    voice_jitter_undecodable_run
    voice_jitter_fade_in_on_prime
    voice_jitter_fade_out_before_marker
    voice_jitter_fade_out_on_give_up
    voice_jitter_decoder_reset_on_unprime
    voice_jitter_under_loss
    voice_flood_cap_enforced
    voice_map_change_talker_kept
    voice_map_change_during_redownload
    voice_map_change_listener_kept
    voice_map_change_accept_lost
    voice_joiner_hears_before_map
    voice_return_to_lobby_kept
    voice_talker_select_ranks_recent
    voice_talker_select_bounds
    active_sim_armed_on_lobby_tick
    active_sim_cleared_on_cross_thread_destroy
    skin_source_dir_and_zip
    skin_active_vs_requested
    gfx_prefs_skin_and_tile_detail
    gfx_prefs_skin_path
    skin_workshop_id_roundtrip
    skin_map_palette
    skin_scene3d_keys
    skin_scene3d_values
    skin_scene3d_zip
    skin_scene3d_points
    skin_check_material_words
    skin_check_key_names
    skin_check_broken
    skin_crosshair
    skin_check_birds_rule
    skin_scene3d_palette
    scene3d_palette_built_in
    skin_scene3d_materials
    skin_source_3d_round_trip
    skin_source_3d_hostile
    skin_source_content
    skin_density_scan
    sheet_bleed_edges
    sheet_no_key_under_alpha
    bmp_sheet_no_key_under_alpha
    tile_atlas_scale_for
    sprite_atlas_isolated
    sprite_atlas_lookup
    sprite_atlas_packed_sheet_unsafe
    sound_variant_pool_names
    sound_variant_load_compaction
    sound_mix_unity_matches_plain_sum
    sound_mix_channel_parity_across_resume
    sound_mix_mono_device
    pascal_string_lengths
    pascal_string_viewer_copy_agrees
    pascal_string_roundtrip
    console_lock_unlock
    console_mem_report
    console_pause_commands
    sim_pause_manual_not_resumed_by_join
    sim_pause_command
    sim_pause_bots_no_budget_kill
    sim_pause_game_state_frozen
    sim_pause_recording_round_trip
    sim_pause_notice
    sim_pause_join_sync
    sim_pause_when_empty_starts_paused
    sim_pause_when_empty_off
    sim_pause_when_empty_lobby
    sim_pause_when_empty_manual
    sim_pause_when_empty_rejoin_keeps_game
    sim_pause_when_empty_no_human_ever
    sim_pause_when_empty_noemptyreset_pauses
    sim_pause_when_empty_check_off
    pause_when_empty_new_game
    pause_when_empty_new_game_maprotate
    autoclose_bots_quits_when_last_human_leaves
    autoclose_bots_only_never_quits
    pause_when_empty_autoclose_waits
    pause_when_empty_autoclose_rejoin_cancels
    pause_when_empty_autoclose_noemptyreset_quits
    pause_when_empty_maprotate_autoclose_rotates
    pause_when_empty_maprotate_noemptyreset_pauses
    sim_pause_determinism
    loopback_join_waiting_server
    loopback_spectator_does_not_start_waiting_game
    loopback_spectator_sees_game_pause
    loopback_spectator_joins_paused_game
    loopback_spectator_waiting_server
    loopback_spectator_live_lobby_pause
    loopback_spectator_bot_pause_not_repeated
    loopback_spectator_survives_long_pause
    loopback_spectator_survives_long_wait
    spec_drain_server_pause
    pause_note_lines
    cmd_stdin_line_due
    client_pause_state_apply
    loopback_game_pause_prediction
    loopback_join_paused_game
    loopback_pause_set_refused
    pause_event_codec_full
    player_pauses_setting_clamps
    player_pauses_lobby_setting
    player_pauses_zeroed_config_none
    player_pauses_hosting_value_carries
    player_pauses_hosting_pref
    player_pauses_settings_blob
    player_pause_count
    player_pause_setting_none
    player_pause_time_limit
    player_pause_other_resume
    player_pause_countdown_no_tick
    player_pause_cooldown
    player_pause_pauser_leaves
    player_pause_leave_clears_count
    player_pause_bot_refused
    player_pause_not_in_game
    player_pause_manual_holds
    player_pause_console_resume
    player_pause_records
    pause_records_many_fit
    pause_records_backlog_keeps_order
    pause_records_small_unchanged
    pause_records_stop_writes_backlog
    pause_records_no_snapshot_while_waiting
    player_pause_command_codec
    player_pause_command_dispatch
    player_pause_vote_passes_in_pause
    player_pause_vote_deadline_in_pause
    pause_event_fields
    pause_event_countdown_published
    pause_event_setting_zero_unchanged
    pause_event_join_sync
    pause_event_new_game_counts
    pause_event_spectator_countdown
    client_pause_state_applied
    client_pause_control_states
    client_frontend_cpu_percent
    client_frontend_cpu_figures
    client_frontend_cpu_exclusive
    client_frontend_cpu_window
    client_frontend_cpu_wait
    client_frontend_cpu_wait_slice
    gpu_fdinfo_parse
    gpu_fdinfo_usage
    gpu_fdinfo_sum
    gpu_usage_rows
    gpu_usage_engine_match
    gpu_usage_source_none
    gpu_usage_linux_samples
    frame_pacing_pref_parse
    frame_pacing_plan
    frame_pacing_deadline
    frame_pacing_vsync_broken
    frame_pacing_bg_every_n
    frame_fallback_vsync_untouched
    frame_fallback_short_run
    frame_fallback_retest
    frame_fallback_hidden
    frame_fallback_free_when_shown
    frame_fallback_rates
    cmd_stdin_player_pause_ops
    loopback_player_pause_two_clients
    loopback_player_pause_survives_time_limit
    loopback_player_pause_pauser_dropped
    loopback_player_pause_vote_to_lobby
    memreport_flags
    memreport_process_na
    memreport_deep_walk_cap
    memory_info_hosted_bots
    memory_info_no_bots
    memory_info_process_figures
    console_info_and_status
    console_savemap_path
    console_unknown_command_is_inert
    console_say_keeps_case
    console_kick_and_host
    console_kick_host_without_newline
    console_read_reports_eof
    console_read_timeout_then_eof
    wbv_fixture_summaries
    wbvsummary_goldens
    wbvsummary_determinism
    wbvsummary_privacy
    wbvsummary_map_hash
    wbvsummary_limits
    wbvsummary_truncated
    wbvsummary_rejects
    wbvsummary_track_round
    wbvsummary_seat_stays
    wbvsummary_account
    wbvsummary_seat_change_v1
    wbvsummary_map_scan
    wbvsummary_many_stays
    wbvsummary_scenario_winner
    wbvsummary_surrender_team
    wbvsummary_award_seats
    wbvsummary_clock_clamp
    wbvsummary_event_budget
    wbvsummary_time_limit
    wbvsummary_out_files
    wbvsummary_doc_size
    wbvsummary_time_capped
    wbvsummary_pill_kills
    wbvsummary_map_run_bounds
    wbvsummary_map_as_game_loads
    tank_diagonal_steps_both_axes
    tank_mod_speed_caps_on_road
    tank_mod_speed_river_still_moves
    tank_mod_speed_wide_on_river
    tank_mod_accel_doubles_ticks_to_cap
    tank_mod_accel_doubles_ticks_to_brake
    tank_mod_accel_halves_autoslow
    tank_mod_turn_halves_circle_ticks
    visible_turn_tap
    visible_turn_held_and_reset
    turn_tap_input_edges
    tank_mod_reload_fires_twice_as_often
    tank_mod_dealt_kills_in_half_the_hits
    tank_mod_taken_takes_more_hits
    tank_mod_mine_damage_scales_with_layer
    mine_damage_fatal_reduction
    tank_mod_neutral_owner_deals_classic
    tank_mod_boat_exit_at_half_speed
    boat_exit_slow_onto_road_held
    boat_exit_fast_onto_road_lands
    boat_exit_grass_unchanged
    boat_exit_parked_boat_pickup
    boat_exit_base_beside_water
    boat_exit_wall_held
    tank_mod_pill_leads_half_speed_boat
    tank_mod_predicted_stop_matches_engine
    tank_modifiers_op_writes_set
    tank_modifiers_op_refusals
    tank_modifiers_wire_roundtrip
    tank_modifiers_wide_speed
    tank_modifiers_survive_death
    tank_modifiers_cleared_at_create
    scenario_op_unknown_type_unsupported
    scenario_op_every_type_unsupported
    scenario_policy_register_replace_clear
    scenario_op_refused_in_policy
    scenario_op_refused_in_nested_policy
    scenario_op_refused_during_start
    scenario_tick_called_both_branches
    scenario_start_flag_set_during_start
    scenario_start_guard_blocks_reentry
    scenario_start_flag_cleared_after_start
    scenario_round_start_called_both_starts
    scenario_setup_window_admits_ops
    scenario_setup_window_roster_refused
    scenario_setup_window_shut_refuses_all
    scenario_setup_window_no_callback
    scenario_setup_window_holds_publish
    scenario_round_boot_before_tanks
    scenario_round_boot_publishes_rules_once
    scenario_setup_events_off_the_wire
    scenario_setup_terrain_raises_map_events
    scenario_setup_terrain_reaches_shadow
    scenario_round_start_clears_seat_holders
    scenario_funnel_ops_per_tick
    scenario_funnel_msgs_per_tick
    scenario_funnel_host_ops_uncounted
    scenario_funnel_prelude_refusal_uncounted
    scenario_funnel_set_tile_spends_tile_budget
    scenario_funnel_set_tile_resets_wall_damage
    scenario_read_roster_slot
    scenario_read_pill_info
    scenario_read_base_info
    scenario_read_start_info
    scenario_read_tank_info
    scenario_read_builder_info
    scenario_read_terrain_buffer
    scenario_read_num_fielded
    scenario_tank_set_stocks
    scenario_tank_kill
    scenario_tank_teleport
    scenario_tank_set_boat
    scenario_tank_set_speed
    scenario_tank_give_pill
    scenario_tank_drop_pill
    scenario_tank_arm_records
    scenario_tank_death_ticks_respawn
    tank_drop_pills_spiral_order
    tank_drop_pills_blocked
    tank_drop_pills_map_edge
    tank_drop_pills_hostile_map
    tank_drop_pills_no_room
    tank_drop_pills_quit_no_room
    tank_drop_pills_quit_map_event
    tank_drop_pills_no_room_other_tank
    lgm_drop_pill_spiral
    lgm_drop_pill_no_room
    util_spiral_north
    util_spiral_north_west
    util_spiral_rings
    scenario_lgm_dispatch
    scenario_lgm_recall
    scenario_lgm_kill
    scenario_lgm_kill_force
    scenario_lgm_parachute
    scenario_lgm_set_carried
    scenario_lgm_kill_record
    scenario_pill_set_owner
    scenario_pill_set_armour
    scenario_pill_set_speed
    scenario_pill_move
    scenario_base_set_owner
    scenario_base_owner_keep_stock
    scenario_base_set_stock
    scenario_pill_base_arm_records
    scenario_entity_add_pill
    scenario_entity_remove_pill
    scenario_removed_item_is_no_item
    scenario_entity_add_base
    scenario_entity_remove_base
    scenario_entity_add_start
    scenario_entity_remove_start
    scenario_entity_publish
    scenario_entity_add_out_null
    loopback_entity_change
    loopback_scenario_seat_keeps_pills
    loopback_pill_list_recovers_lost_update
    loopback_join_lobby_burst
    loopback_join_small_lobby
    pill_armour_scale_classic_cap
    pill_base_anger_radius
    pill_armour_scale_raised_cap
    pill_armour_scale_client_caps
    sim_rules_client_check_every_carried_field
    sim_rules_client_check_nan_and_inf
    sim_rules_client_check_attack_pair
    sim_rules_client_check_server_only_pair
    sim_rules_client_check_valid_applies
    loopback_sim_rules_change
    loopback_sim_rules_join
    loopback_sim_rules_reclamp
    loopback_sim_rules_agree
    scenario_map_set_tile
    scenario_map_fill_rect
    scenario_map_fill_paced
    scenario_map_fill_no_budget_refused
    scenario_map_fill_dropped_at_round_start
    scenario_map_fill_dropped_at_map_swap
    scenario_map_fill_respects_event_buffer
    scenario_map_place_mine
    scenario_map_remove_mine
    scenario_map_arm_records
    scenario_roster_spawn_refusals
    scenario_roster_spawn_lands
    scenario_roster_spawn_paced
    scenario_roster_team_during_add
    scenario_roster_spawn_allies_team
    scenario_roster_spawn_ally_is_quiet
    scenario_roster_spawn_no_team_allies_nothing
    scenario_roster_remove_bot
    scenario_roster_set_team
    scenario_lobby_add_bot
    scenario_lobby_remove_bot
    scenario_lobby_set_team
    scenario_roster_bots_seat_past_the_human_cap
    scenario_roster_spawn_named_start
    scenario_roster_spawn_loadout_named
    scenario_roster_spawn_loadout_without_policy
    scenario_roster_spawn_loadout_not_next_life
    lobby_template_map_commit_seats
    survival_lobby_round
    survival_lobby_round_full
    survival_lobby_round_ds_order
    survival_lobby_round_late_joiner
    survival_lobby_round_leaver_back
    loopback_unfield_tank
    loopback_fine_tank_position
    loopback_shell_drawn_cull
    lobby_template_return_reconciles
    lobby_template_return_unfields
    lobby_template_reset_reseats
    lobby_template_preview_is_inert
    lobby_template_plain_map_clears
    lobby_template_map_commit_drops_prior_bots
    lobby_template_caps_humans_only
    lobby_template_cap_seats_human_above_bots
    lobby_template_cap_refuses_extra_human
    lobby_template_cap_never_binds_bots
    lobby_template_cancel_keeps_trim
    lobby_template_cancel_same_template_keeps_edits
    lobby_template_cancel_keeps_empty_team
    lobby_template_cancel_chain_rolls_back
    lobby_template_commit_keeps_new_lobby
    lobby_template_cancel_restores_path_inmem
    lobby_template_cancel_restores_path_random
    lobby_template_seat_carries_init
    lobby_template_seat_carries_mode
    lobby_template_mode_unknown_key_kept
    lobby_template_no_mode_leaves_config
    lobby_template_seat_new_seat_base
    lobby_template_add_bot_takes_template
    lobby_held_add_bot_seats_held
    lobby_held_move_on_and_off
    lobby_held_all_fielded_unchanged
    lobby_map_keeps_bots_plain
    lobby_map_keeps_bots_scenario
    lobby_map_keeps_bots_map_own_row
    lobby_random_map_drops_map_own_script
    lobby_random_map_clears_map_md5
    lobby_cancel_file_preview_keeps_random_map
    lobby_map_rotate_holds_seats_again
    scenario_map_rotation_redecides
    lobby_script_keeps_bots_mod
    lobby_script_keeps_bots_swap
    scripted_game_type_loadout_follows_base
    scripted_game_type_no_base_is_strict
    scripted_game_type_strict_ignores_base
    scripted_game_type_start_follows_base
    scripted_game_type_plain_map_clears_base
    scripted_game_type_client_follows_settings
    lobby_scenario_settings_plain_bytes
    lobby_scenario_settings_scripted_bytes
    lobby_scenario_settings_roundtrip
    lobby_scenario_commit_sets_type
    lobby_scenario_reset_keeps_rules
    lobby_scenario_refuses_ranked
    lobby_scenario_refuses_ai_none
    lobby_scenario_no_bots_script_keeps_ai
    lobby_scenario_needs_bots_raises_and_gives_back
    lobby_scenario_ranked_give_back_clears_ai
    lobby_scenario_needs_bots_drop_gives_back
    lobby_scenario_needs_bots_snapshot_at_raise
    lobby_scenario_refuses_game_type
    lobby_scenario_boot_sets_type
    lobby_scenario_identity_strips_controls
    lobby_scenario_nolobby_boot_seats_template
    lobby_scenario_fixes_lobby_settings
    lobby_scenario_fixes_visibility
    lobby_scenario_fixes_classic_mode
    lobby_scenario_fix_wins_over_host_classic
    lobby_scenario_no_bots
    lobby_scenario_no_bots_then_needs_bots
    wbn_lobby_info_scenario
    info_script_tail_golden
    info_script_tail_read
    server_text_sanitize
    server_text_sim
    server_text_tail_golden
    server_text_tail_read
    script_upload_policy_resolve
    script_upload_policy_word
    script_upload_policy_codec
    script_upload_policy_event
    script_sharing_codec
    script_sharing_sim
    script_sharing_client
    unfielded_seat_counts
    unfielded_seat_is_empty
    unfielded_seat_all_ready
    unfielded_seat_start_skips_it
    unfielded_seat_spawn_fields_it
    unfielded_seat_survives_remove
    unfielded_seat_unfield_is_quiet
    unfielded_seat_unfield_keeps_sync
    unfielded_seat_spawn_keeps_alliances
    unfielded_seat_on_the_wire
    unfielded_seat_server_row_lists_held
    scenario_wave_cost_refield_resumes
    scenario_wave_cost_seats_swap_counts
    scenario_wave_cost_other_brain_rebuilds
    scenario_wave_cost_brain_case_rebuilds
    scenario_wave_cost_other_init_rebuilds
    scenario_wave_cost_round_end_releases
    scenario_wave_cost_all_parked_releases
    scenario_wave_cost_rotation_releases
    scenario_wave_cost_seat_leaving_releases
    scenario_wave_cost_destroy_releases
    scenario_wave_cost_countdown_warms_seats
    scenario_wave_cost_warm_is_one_a_frame
    scenario_wave_cost_warmed_field_is_free
    scenario_wave_cost_warmed_seat_takes_session_dir
    scenario_wave_cost_warm_skips_bad_brain
    scenario_wave_cost_failed_build_leaves_nothing
    scenario_wave_cost_abort_countdown_releases
    scenario_wave_cost_warmed_init_rebuilds
    scenario_wave_cost_bot_init_keeps_park
    scenario_wave_cost_template_init_warms
    scenario_wave_cost_all_ready_clears_skips
    scenario_comms_msg_all
    scenario_comms_msg_team
    scenario_comms_msg_player
    scenario_comms_sound
    scenario_comms_log
    scenario_comms_say
    three_shot_order_orders_allied_bots
    three_shot_order_ignores_closed_ground
    three_shot_order_needs_one_square
    three_shot_order_window_and_reset
    three_shot_order_needs_quiet_before
    three_shot_order_quiet_counts_hits
    three_shot_order_needs_quiet_after
    three_shot_order_quiet_after_sees_a_shell_still_flying
    three_shot_order_quiet_before_sees_a_shell_still_flying
    three_shot_order_uses_the_server_tick
    three_shot_order_server_tick_quiet_after
    three_shot_order_ignores_a_forged_fire_tick
    three_shot_order_rejects_off_map_squares
    three_shot_order_scenario_refuses_off_map
    scenario_comms_arm_records
    scenario_comms_decoder_dest_player
    scenario_comms_apply_non_zero_slot
    scenario_flow_end_round
    scenario_flow_end_round_resolve
    scenario_flow_end_round_refusals
    scenario_flow_set_game_time
    scenario_flow_set_game_time_refusals
    scenario_flow_arm_records
    game_time_limit_counts_frames
    game_time_start_delay_counts_frames
    game_time_lobby_minutes
    scenario_rule_index_matches_table
    scenario_rule_set
    scenario_rule_set_float
    scenario_rule_refusals
    scenario_rule_arm_records
    scenario_rule_clamps_world
    scenario_rule_clamp_records
    scenario_rules_whole_set_pair
    scenario_rules_whole_set_refused
    scenario_voice_everyone_default
    scenario_voice_everyone_on
    scenario_voice_everyone_resets
    scenario_voice_everyone_voice_off
    scenario_voice_everyone_publish
    scenario_voice_everyone_join
    scenario_voice_everyone_client
    scenario_voice_everyone_mic_bits
    scenario_fill_caps_raises_bases
    scenario_fill_caps_raises_pills
    scenario_fill_caps_off_changes_nothing
    scenario_fill_caps_records
    scenario_policy_choose_start
    scenario_policy_choose_start_out_of_range
    scenario_policy_allow_base_win
    scenario_policy_allow_extra_teams
    scenario_policy_team_set_extra_teams
    scenario_policy_max_players
    scenario_policy_spawn_loadout
    scenario_policy_can_respawn
    scenario_policy_null_is_classic
    scenario_policy_hostile_answers
    scenario_policy_named_start_outranks_choose_start
    scenario_policy_damage_scale
    scenario_policy_invulnerable_tank
    scenario_policy_protected_builder
    scenario_policy_protected_pill
    scenario_policy_can_build
    scenario_policy_can_capture
    scenario_policy_kill_ops_ignore_can_die
    scenario_policy_combat_null_is_classic
    scenario_policy_lua_allow_base_win
    scenario_policy_lua_can_respawn
    scenario_policy_lua_can_build
    scenario_policy_lua_can_capture
    scenario_policy_lua_announce
    scenario_policy_lua_can_die
    scenario_policy_lua_nil_is_classic
    scenario_policy_lua_op_in_policy
    scenario_policy_lua_error_counts
    scenario_policy_lua_choose_start
    scenario_policy_lua_spawn_loadout
    scenario_policy_lua_damage_scale
    scenario_policy_lua_value_classic
    scenario_policy_lua_value_error_counts
    scenario_policy_lua_value_in_policy
    scenario_can_ally_request
    scenario_can_ally_accept
    scenario_can_ally_script_not_asked
    scenario_can_ally_lua
    scenario_allied_read
    scenario_can_hit_tank
    scenario_can_hit_pill
    scenario_can_target
    scenario_pill_shell_names_pill
    scenario_pill_damage_scale
    scenario_blast_names_tank
    scenario_mine_names_layer
    scenario_on_tank_hit
    scenario_kill_credit
    scenario_kill_credit_none
    game_event_channel_base_captured
    game_event_channel_pill_captured
    game_event_channel_lgm_lost
    game_event_channel_control_only_subscriber
    game_event_channel_client_emits_nothing
    game_event_channel_blown_mine_forgotten
    game_event_channel_neutralised
    game_event_channel_capture_index_base
    game_event_channel_capture_wire_bytes
    game_event_channel_neutralised_no_client_line
    game_event_channel_capture_attribution
    game_event_channel_subscriber_count
    game_event_channel_same_owner_silent
    game_events_tank_spawned
    game_events_lgm_landed
    game_events_pill_placed
    game_events_pill_picked_up
    game_events_pill_killed
    game_events_built
    game_events_mine_laid
    game_events_mine_exploded
    game_events_mine_placed_is_local
    scenario_announce_null_policy_is_classic
    scenario_announce_policy_asked_per_kind
    scenario_announce_quiet_stamped_on_every_fact
    scenario_announce_client_lines_read_the_byte
    scenario_announce_wire_bytes
    scenario_announce_pill_line_written_once
    scenario_announce_vote_line_held
    scenario_announce_loopback_quiet_draws_no_line
    scenario_host_metadata
    scenario_host_rules_change_round
    scenario_host_syntax_error_line
    scenario_host_unknown_rule_key
    scenario_host_api_too_new
    scenario_host_no_script
    scenario_host_manifest_roundtrip
    scenario_host_trigger_manifest
    scenario_host_trigger_where_type
    scenario_host_trigger_action_no_op
    scenario_host_trigger_where_no_field
    scenario_host_trigger_text_cut
    scenario_host_trigger_array_hole
    scenario_host_trigger_no_when
    scenario_host_team_init_read
    scenario_host_seed_reproducible
    scenario_host_edit_after_attach
    scenario_host_reload_picks_up_edit
    scenario_host_reload_bad_syntax
    scenario_host_reload_bad_api
    scenario_host_reload_applies_nothing
    scenario_host_fresh_globals_per_round
    scenario_host_setup_in_window
    scenario_host_start_on_first_running_tick
    scenario_host_error_limit_boundary
    scenario_host_disabled_stops_hooks
    scenario_host_vm_lock_same_thread
    scenario_host_vm_lock_second_thread
    scenario_host_audit_human_lost
    scenario_host_failed_start_drops_manifest
    scenario_host_round_answers_its_own_start
    scenario_host_opening_tank_under_rules
    scenario_host_boot_failure_still_starts
    scenario_host_round_after_scenario_is_classic
    scenario_host_tag_follows_switch
    scenario_host_chunk_events_reach_hooks
    scenario_host_metatable_raises
    scenario_host_metatable_not_read
    scenario_host_hook_via_global_metatable
    scenario_host_script_env_is_its_own
    scenario_host_manifest_read_from_its_own_env
    scenario_host_manifest_reads_workshop
    scenario_host_errors_counted_per_script
    scenario_host_many_rules_all_applied
    scenario_host_rules_table_whole
    scenario_host_disabled_refuses_script
    scenario_host_disabled_plain_map
    scenario_host_enabled_again
    scenario_host_kind_word
    scenario_host_mod_load_refusals
    scenario_host_mod_round_op_raises
    scenario_validate_clean
    scenario_validate_api_too_new
    scenario_validate_lobby_shape
    scenario_validate_team_init_reported
    scenario_validate_unknown_rule
    scenario_validate_rule_out_of_range
    scenario_validate_rule_pair
    scenario_validate_tag_past_map
    scenario_validate_fifth_tag
    scenario_validate_region_off_map
    scenario_validate_bound_false_with_tags
    scenario_validate_syntax_error_line
    scenario_validate_lines_point_at_the_key
    scenario_validate_wave_defense
    scenario_validate_unknown_game
    scenario_validate_source_syntax_error
    scenario_validate_source_bad_key
    scenario_validate_source_matches_file
    scenario_validate_source_pushed_manifest
    scenario_validate_source_pushed_conflict
    scenario_validate_source_rule_range
    scenario_validate_source_pushed_triggers
    scenario_validate_trigger_caps
    scenario_validate_trigger_hook
    scenario_validate_trigger_field
    scenario_validate_trigger_operator
    scenario_validate_trigger_action
    scenario_validate_trigger_unknown_operator
    scenario_validate_trigger_action_field
    scenario_validate_trigger_call_args
    scenario_validate_trigger_call_no_name
    scenario_validate_trigger_field_team
    scenario_validate_trigger_announce_clear
    scenario_validate_trigger_arg_literal
    scenario_validate_rule_pair_key
    scenario_validate_rule_pair_mended
    scenario_validate_rule_pair_alone
    scenario_validate_needs_bots_missing
    scenario_validate_needs_bots_declared
    scenario_lua_every_row_answers
    scenario_lua_voice_everyone
    scenario_lua_lang
    scenario_lua_input
    scenario_lua_tutorial_done
    scenario_lua_op_arguments_match_the_doc
    scenario_lua_read_index_passes_through
    scenario_lua_op_index_subtracts_one
    scenario_lua_script_index_adds_one
    scenario_lua_absent_reads_are_nil
    scenario_lua_lobby_slot_team_pool
    scenario_lua_terrain_is_the_whole_map
    scenario_lua_shape_error_counts
    scenario_lua_rule_reads_the_table
    scenario_lua_tags_and_regions
    scenario_lua_refusals_in_round
    scenario_lua_refusals_in_lobby
    scenario_lua_op_index_reaches_the_payload
    scenario_lua_add_answers_its_index
    scenario_lua_queued_answers_queued
    scenario_lua_shape_raises_refusal_does_not
    scenario_lua_detail_carries_the_number
    scenario_lua_kill_lgm_force
    scenario_lua_teleport_start_refuses_bad_index
    scenario_lua_spawn_bot_refuses_bad_start
    scenario_lua_game_type_resolves_scripted
    scenario_lua_panel_builds_bytes
    scenario_lua_panel_words_and_numbers
    scenario_lua_panel_refusals
    scenario_lua_panel_large_size
    scenario_lua_panel_arrows
    scenario_lua_panel_arrow_refusals
    scenario_lua_presentation_targets
    scenario_lua_score_and_announce
    scenario_lua_announce_position
    scenario_lua_popup
    scenario_lua_wall_shots
    scenario_lua_acting_rows_refuse_a_check
    brain_gc_auto_leaves_collector
    brain_gc_slack_steps_in_free_time
    brain_gc_slack_no_free_time_no_steps
    brain_gc_slack_heap_limits
    brain_gc_slack_step_time
    scenario_sandbox_removed_names_are_nil
    scenario_sandbox_bytecode_chunk_refused
    scenario_sandbox_collectgarbage_stop_refused
    scenario_sandbox_print_reaches_the_console
    scenario_sandbox_memory_cap_refuses
    scenario_sandbox_state_survives_a_refusal
    scenario_sandbox_instruction_budget_cuts_a_loop
    scenario_sandbox_budget_is_per_call
    scenario_sandbox_state_survives_the_budget
    scenario_sandbox_budget_survives_a_nested_call
    scenario_sandbox_budget_survives_a_pcall
    scenario_sandbox_budget_survives_a_coroutine
    scenario_sandbox_os_date_refuses_a_bad_format
    scenario_sandbox_print_bounded_in_one_call
    scenario_sandbox_print_allowance_returns
    scenario_sandbox_string_cap_on_results
    scenario_sandbox_string_cap_on_subjects
    scenario_sandbox_tick_budget_cuts_a_drain
    scenario_sandbox_tick_budget_returns
    scenario_sandbox_tick_budget_survives_a_pcall
    scenario_sandbox_tick_budget_spares_on_end
    scenario_sandbox_tick_budget_switches_off
    scenario_sandbox_pattern_bomb_stopped
    scenario_sandbox_pattern_bomb_behind_pcall
    scenario_sandbox_pattern_results
    scenario_sandbox_pattern_charge_counts
    scenario_sandbox_interpreted_cost
    scenario_sandbox_tick_stats_recorded
    scenario_sandbox_unsafe_opens_full_library
    scenario_sandbox_unsafe_lifts_the_budgets
    scenario_sandbox_unsafe_loads_bytecode
    scenario_sandbox_unsafe_reaches_the_lobby
    scenario_hostile_endless_loop
    scenario_hostile_memory_bomb
    scenario_hostile_file_open
    scenario_hostile_process_call
    scenario_hostile_bytecode_chunk
    scenario_hostile_debug_call
    scenario_hostile_ffi_call
    scenario_hostile_string_bomb
    scenario_hostile_pattern_bomb
    scenario_hostile_string_metatable_rewrite
    scenario_hostile_op_flood
    scenario_hostile_message_flood
    scenario_hostile_hook_across_ticks
    scenario_hostile_loop_behind_pcall
    scenario_hostile_loop_behind_coroutine_resume
    scenario_hostile_print_forged_line
    scenario_events_queued_then_drained
    scenario_events_drain_reads_the_length_once
    scenario_events_queued_during_a_drain_waits
    scenario_events_overflow_boundary
    scenario_events_overflow_counts_errors
    scenario_events_no_scenario_delivers_nothing
    scenario_events_lobby_tick_drains
    scenario_events_control_reaches_the_queue
    scenario_events_both_channels_in_publish_order
    scenario_events_channel_says_which
    scenario_events_overflow_covers_both
    scenario_hooks_every_hook_from_its_event
    scenario_hooks_fire_one_tick_later
    scenario_hooks_scripted_both_ways
    scenario_hooks_spawn_drain_is_scripted
    scenario_hooks_team_changed_on_difference
    scenario_hooks_tick_and_end
    scenario_hooks_error_counts_and_disables
    scenario_hooks_trigger_runs_after_author
    scenario_hooks_trigger_table_form_handler
    scenario_hooks_trigger_stopped_by_false
    scenario_hooks_trigger_shadowed_base
    scenario_hooks_trigger_where_both_ways
    scenario_hooks_trigger_call_reaches_script
    scenario_hooks_router_matches_source
    scenario_hooks_trigger_team_from_owner
    scenario_hooks_trigger_tag_on_item
    scenario_hooks_trigger_tag_ne_and_eq
    scenario_hooks_trigger_region_holds_square
    scenario_hooks_trigger_unknown_operator
    scenario_hooks_trigger_on_policy_skipped
    scenario_derived_timer_fires_on_its_tick
    scenario_derived_timer_cancelled_and_stale
    scenario_derived_timer_limit_boundary
    scenario_derived_timers_die_with_the_round
    scenario_derived_region_enter_and_leave
    scenario_derived_define_region_adds_replaces_and_expires
    scenario_derived_region_loop_terminates
    scenario_derived_fixture_wins_without_on_tick
    scenario_functions_table
    scenario_functions_fields
    scenario_functions_match_dispatch
    scenario_fndesc_table
    scenario_fnstub_forms
    scenario_fnscan_forms
    scenario_fnscan_spellings
    scenario_package_round_trip
    scenario_package_bad_framing
    scenario_package_entry_names
    scenario_package_two_open
    scenario_package_entry_cap
    scenario_manifest_json_round_trip
    scenario_manifest_json_refusals
    scenario_manifest_agrees
    scenario_manifest_from_values
    scenario_manifest_json_team_init
    scenario_manifest_json_lobby_fixes
    scenario_manifest_json_number_range
    scenario_manifest_json_triggers
    scenario_manifest_json_trigger_operator
    scenario_manifest_json_trigger_where_type
    scenario_manifest_json_kind
    scenario_manifest_json_trigger_no_when
    scenario_manifest_json_trigger_action_no_op
    scenario_manifest_json_trigger_where_no_field
    scenario_manifest_json_trigger_text_cut
    scenario_manifest_workshop_keys
    scenario_manifest_agrees_workshop
    scenario_manifest_json_needs_bots
    scenario_io_set_workshop_id
    scenario_map_body_length
    scenario_map_find_container
    scenario_map_has_script_chunk
    scenario_map_preview_truncates
    scenario_map_preview_passes_plain_bytes
    scenario_map_body_use_local_compare
    scenario_map_has_script_cached
    scenario_packed_map_script_runs
    scenario_packed_map_loose_overrides
    scenario_packed_map_script_omits_table
    scenario_packed_map_table_disagrees
    scenario_packed_map_round_start_keeps_it
    scenario_packed_map_upload_switch
    scenario_packed_map_script_upload_policy
    scenario_packed_map_team_init
    scenario_pack_writes_container
    scenario_pack_manifest_agrees
    scenario_pack_replaces_trailer
    scenario_pack_refuses_unscripted
    scenario_pack_script_mod
    scenario_pack_script_refusals
    scenario_brain_name_resolves
    scenario_brain_name_missing
    scenario_brain_name_rejects_path
    scenario_brain_op_resolves
    scenario_brain_name_op_missing_refused
    scenario_brain_name_mode_falls_back
    scenario_brain_name_mode_no_brain
    scenario_dir_lists_package
    scenario_dir_lists_loose_script
    scenario_dir_skips_junk
    scenario_dir_skips_subdirectory
    scenario_dir_list_cached
    scenario_dir_list_cached_sees_edit
    scenario_dir_merges_shipped_mods
    scenario_dir_entry_roundtrip
    scenario_dir_chunk_not_in_flight
    cpu_speed_test_short
    cpu_speed_test_cancel
    cpu_speed_store_roundtrip
    cpu_speed_background
    cpu_speed_background_cancel
    brain_capacity_default_clamp
    brain_capacity_cache
    brain_capacity_c_brain
    brain_capacity_name_from_path
    brain_capacity_lua_fallback
    brain_capacity_less
    brain_capacity_add_state
    brain_capacity_parse_override
    host_bot_capacity
    scenario_callbacks_manifest
    scenario_callbacks_over_cap
    scenario_callbacks_json
    scenario_details_blob
    scenario_details_fetch_dir_mod
    scenario_details_fetch_survival
    scenario_details_fetch_soccer
    scenario_details_fetch_tutorial
    scenario_details_fetch_joust
    scenario_details_fetch_respawn_loadout
    scenario_details_fetch_mods
    scenario_details_fetch_not_found
    scenario_details_fetch_retry
    scenario_details_fetch_give_up
    scenario_details_override_order
    scenario_details_reload_map_script
    scenario_identity_clean
    scenario_identity_lua
    scenario_identity_json
    scenario_identity_blob
    scenario_identity_list_wire
    scenario_identity_details_fetch
    scenario_identity_details_extra
    scenario_identity_shipped
    script_fetch_req_golden
    script_fetch_found_lua
    script_fetch_found_package
    script_fetch_found_shipped
    script_fetch_not_found
    script_fetch_disabled
    script_fetch_too_large
    script_fetch_busy_retry
    script_fetch_give_up
    script_fetch_sink_bound
    script_fetch_stall_fails
    script_fetch_round_start_abort
    script_save_local_ok
    script_save_local_exists
    script_save_local_bad_name
    script_save_local_creates_dir
    scenario_mod_dirs_user_dir_offered
    scenario_mod_dirs_shipped_offered
    scenario_mod_dirs_configured_wins
    scenario_mod_dirs_user_beats_shipped
    scenario_mod_dirs_merged_and_sorted
    scenario_mod_dirs_same_dir_once
    scenario_mod_dirs_all_missing_is_quiet
    scenario_mod_dirs_attach_reads_shipped
    scenario_mod_dirs_workshop_precedence
    scenario_mod_dirs_workshop_local
    scenario_mod_dirs_workshop_upload_clash
    workshop_sync_classify
    workshop_sync_copies_and_indexes
    workshop_sync_removes_unsubscribed
    workshop_sync_unavailable_touches_nothing
    workshop_sync_name_clash
    workshop_sync_renamed_content
    workshop_sync_bumps_script_dirs_gen
    workshop_sync_disabled_item_left_alone
    workshop_sync_recovers_bad_index
    workshop_map_package_info
    workshop_pack_loose_script
    workshop_sync_index_rows
    local_rows_carry_author
    scenario_precedence_mod_over_map
    scenario_precedence_none_restores_map
    scenario_precedence_plain_map_keeps_mod
    scenario_precedence_template_seats
    scenario_precedence_reset_reapplies
    scenario_precedence_reload_reseats
    scenario_precedence_no_game_plays_strict
    scenario_precedence_open_game_plays_open
    scenario_precedence_reload_refuses_bound
    scenario_compose_map_and_mods
    scenario_compose_keeps_map_scenario
    scenario_compose_operator_mod_yields
    scenario_compose_mod_rules_load
    scenario_compose_region_clash_loads
    scenario_compose_reload_list
    scenario_compose_mod_guard
    scenario_compose_policy_mod_asked
    scenario_compose_policy_any_false
    scenario_compose_policy_damage_scale
    scenario_compose_policy_base_win
    scenario_compose_policy_first_answer
    scenario_compose_rules_first_wins
    scenario_compose_rules_keeps_earlier
    scenario_compose_region_own_first
    scenario_compose_region_borrowed
    scenario_compose_region_hook_own
    scenario_compose_conflicts_recorded
    scenario_compose_map_script_placed
    scenario_compose_library_copy_per_script
    scenario_compose_game_copy_per_script
    scenario_compose_game_nested_copy
    scenario_compose_compat_write_stays_local
    scenario_compose_pairs_game_complete
    scenario_compose_unsafe_keeps_sharing
    scenario_compose_off_map_script_too
    scenario_compose_no_mods
    scenario_compose_lobby_fixes_read
    scenario_compose_mod_fixes_refused
    scenario_compose_lobby_fixes_validate
    scenario_compose_off_map_alone_plain
    scenario_compose_off_plain_map_none
    scenario_compose_on_picks_replace_map
    scenario_compose_off_then_on
    scenario_compose_off_full_list_shows_all
    scenario_compose_commit_map_drops_picked
    scenario_compose_preview_cancel_keeps_picks
    scenario_compose_commit_off_keeps_picks
    scenario_compose_commit_mod_map_keeps_picks
    scenario_compose_commit_broken_map_keeps_picks
    scenario_compose_off_on_keeps_map_row_place
    scenario_compose_commit_no_lobby_keeps_picks
    scenario_compose_off_shortened_keeps_map_own
    scenario_compose_rotation_keeps_picks
    scenario_compose_round_start_closes_preview
    scenario_compose_drop_picked_scenarios
    scenario_compose_commit_map_keeps_operator_mod
    scenario_compose_commit_map_fixed_operator_mod
    scenario_compose_map_kind_cached
    scenario_compose_fallback_strict
    scenario_compose_mods_after_scenario_type
    scenario_compose_needs_bots_any_mod
    scenario_compose_needs_bots_scenario_and_mod
    scenario_compose_on_tick_bottom_first
    scenario_panel_parses_each_primitive
    scenario_panel_refuses_malformed
    scenario_panel_boundaries
    scenario_panel_roundtrip
    scenario_panel_large_size
    scenario_panel_timer_text
    scenario_panel_arrow_codec
    scenario_panel_arrow_maths
    scenario_announce_remaining
    scenario_announce_position
    scenario_text_fit
    scenario_text_layout
    scenario_text_tablet_band
    scenario_text_window_shown
    scenario_text_printed_recently
    scenario_text_save_place
    scenario_float_frame_shown
    scenario_float_pointer_on_handle
    scenario_panel_default_place
    scenario_text_beside_panel_place
    scenario_status_line
    scn_status_codec_and_client
    scn_announce_position_codec
    scn_announce_stack_client
    scn_arm_status_and_position
    scn_arm_status_overlap
    scenario_panel_slot_rect
    lv_rule_names_and_panel_parse
    lv_scripted_game_type_header
    lv_scripted_game_type_settings
    scripts_record_scripted_round
    scripts_record_plain_round
    scripts_record_scripted_then_plain
    scripts_record_detach_before_stop
    scripts_record_setter_cap
    scripts_record_json_write
    lv_scripts_json_scripted_round
    lv_scripts_json_plain_round
    lv_scripts_json_old_recording
    lv_scripts_json_malformed
    lv_scripts_json_wrong_version
    lv_scripts_json_hostile_values
    lv_scripts_json_over_cap
    lv_scripts_json_close_clears
    lv_scripts_json_blast_shape_by_version
    lv_rule_changes_collected
    lv_rule_changes_seek
    lv_rule_changes_plain_round
    lv_rule_changes_hostile
    lv_rule_changes_live_feed
    lv_rule_changes_armour_levels
    lv_rule_changes_live_same_tick
    lv_rule_changes_lgm_blast_shape_outside
    lv_presentation_seek
    lv_presentation_hostile
    lv_presentation_scripted_round
    lv_presentation_rebuild_many
    lv_presentation_plain_round
    lv_presentation_panel_choice
    lv_presentation_panel_owner
    lv_presentation_slot_team
    lv_presentation_announce_posts
    lv_presentation_status_line
    lv_presentation_announce_position
    lv_presentation_marker_visible
    lv_presentation_live_seek
    lv_presentation_live_fast_forward
    lv_presentation_live_hold
    lv_presentation_live_segment_reset_drops_hold
    lv_server_tick_recorded
    lv_server_tick_anchors
    lv_server_tick_hostile
    lv_server_tick_old_recording
    lv_server_tick_alternating
    lv_server_tick_live_feed
    lv_region_rect_placement
    lv_dock_fit_sums
    lv_zoom_big_sums
    lv_dock_fit_margins
    status_grid_slots
    lv_dock_layout_sides
    lv_dock_layout_tree
    lv_target_scale
    lv_terrain_cache
    lv_hud_sums
    lv_team_sprite_sums
    lv_team_colour_lookup
    lv_neutral_pill_grey
    lv_tank_recolour_sums
    lv_item_recolour_sums
    lv_overview_sums
    lv_overview_bots
    lv_overview_row_layout
    lv_overview_neutral_row
    lv_tank_status_sums
    lv_tank_bars_sums
    lv_hitbox_sums
    lv_hitbox_new_blast
    lv_hitbox_lgm_fit
    lv_hitbox_lgm_pick
    lv_hitbox_outline
    lv_hitbox_square_hit_by_version
    lv_hitbox_square_hit_stamps
    lv_hitbox_zone_from_version
    hit_rules_builder_matches_engine
    hit_rules_tank_matches_engine
    lv_tank_pick_sums
    lv_marks_fade
    lv_window_size_parse
    lv_map_double_click
    lv_name_header_sums
    lv_dock_clear_layout
    lv_dock_clear_rects
    lv_dock_clear_map
    lv_dock_clear_prefs
    lv_dock_clear_room_len
    lv_dock_default_layout
    lv_dump_recorded_round
    lv_spmap_owner_table
    lv_spmap_reads_back
    lv_pill_get_in_tank
    lv_spmap_carried_pill_left_out
    lv_event_kind_sums
    lv_event_click_pick
    lv_event_overlay_slider
    lv_event_overlay_clusters
    lv_event_overlay_tip_columns
    lv_event_overlay_tip_place
    lv_event_overlay_marker_size
    lv_event_overlay_choice
    lv_event_overlay_picture
    lv_event_overlay_no_sign
    lv_event_overlay_live_rebuild
    lv_panel_set_live
    lv_chat_view_fade
    lv_chat_view_visible
    lv_chat_view_parts
    word_filter_whole_words
    word_filter_languages
    word_filter_unspaced
    word_filter_setting
    word_filter_table_sorted_and_folded
    word_filter_game_text_unchanged
    word_filter_message_window
    lv_event_kinds_filter
    lv_event_kinds_prefs
    lv_event_marker
    lv_ping_store
    lv_ping_marker
    lv_ping_phase
    lv_dump_ping
    lv_dump_slow_tick
    lv_pause_event_lines
    lv_pause_line_player
    lv_spec_feed_stalled
    lv_spec_wait_message
    lv_time_fmt_sums
    lv_time_parse_sums
    lv_event_flash_sums
    lv_event_flash_arrow
    lv_event_centre_scroll
    lv_view_centre_scroll
    lv_first_view_box
    lv_first_view_zoom
    lv_first_view_place
    lobby_reel_view_choice
    lobby_reel_camera_used
    lobby_reel_camera_owner
    lobby_reel_view_switch_keeps_camera
    lv_event_jump_keeps_place_in_view
    lv_event_seek_exact
    lv_event_jump_view
    lv_event_pill_capture_place
    lv_event_builder_lost_place
    lv_builder_status_sums
    lv_builder_countdown
    lv_builder_dead_text
    lv_builder_away_text
    lv_builder_away_scan
    lv_builder_trips
    lv_builder_trips_scan
    lv_pill_numbers_sums
    lv_pill_numbers_list
    lv_pill_numbers_layout
    lv_pill_numbers_overview
    lv_pill_numbers_batched
    lv_controls_top_row
    lv_controls_bottom_row
    lv_controls_wheel_step
    lv_controls_fine_drag
    lv_play_toggle
    lv_zoom_percent
    lv_fullscreen_key
    lv_event_scan_returns_to_start
    lv_save_name_parts
    lv_save_name_bots
    lv_save_name_limits
    lv_save_name_long
    lv_save_name_roster
    lv_save_name_scan
    lv_utf8_path
    logviewer_spawn_paths
    logviewer_spawn_names
    lv_shell_quote
    lv_kill_tally_seek_back
    lv_alive_seek_back
    lv_death_time_seek_back
    lv_jump_targets
    lv_jump_anim_lands
    lv_jump_anim_steps
    lv_jump_anim_time
    lv_jump_anim_retarget
    lv_base_near_pick
    lv_base_near_range
    lv_base_near_bars
    lv_base_near_game_screen
    scn_presentation_codec_bodies
    scn_presentation_codec_refuses_short
    scn_presentation_decoder_sets_broadcast
    scn_presentation_client_filters
    scn_arm_panel_publishes_and_records
    scn_arm_panel_refusals
    scn_arm_panel_one_update_per_tick
    scn_arm_panel_replayed_to_joiner
    scn_arm_panel_snapshot_bounded
    scn_arm_score_announce_marker
    scn_arm_markers_scores_replayed_to_joiner
    scn_arm_markers_scores_snapshot
    scn_arm_markers_scores_reset
    scn_markers_scores_loopback_late_join
    scenario_rules_codec
    scenario_rules_published
    scenario_rules_reaches_joiner
    scenario_rules_fragments
    scenario_rules_fragments_partial
    scenario_hint_reaches_brain
    scenario_hint_refusals
    scenario_hint_records
    bot_init_table_two_bots_keep_own
    bot_init_table_empty_when_none
    bot_init_arg_text_to_table
    bot_init_cfg_tokens_all_count
    bot_init_name_key_taken
    scenario_bot_init_lands
    scenario_bot_init_refusals
    scenario_bot_init_parked_seat
    scenario_bot_init_round_reset
    scenario_bot_init_free_seat_spawn
    brain_on_init_update
    editor_script_path
    editor_script_round_trip
    editor_script_missing
    editor_script_over_cap
    editor_script_follows_save_as
    editor_form_init
    editor_form_rules
    editor_form_rules_full
    editor_form_teams
    editor_form_rule_change
    editor_form_tag_indices
    editor_form_tags
    editor_form_regions
    editor_form_dirty_flag
    editor_form_team_ids
    editor_form_triggers
    editor_form_triggers_full
    editor_form_trigger_rows
    editor_form_trigger_row_values
    editor_form_trigger_action_text
    editor_form_trigger_vocabulary
    editor_form_mod_hides_base_win
    editor_form_kind_line_survives_full_list
    editor_pack_mod_round_trip
    editor_pack_map_round_trip
    editor_pack_twice_identical
    editor_pack_refuses_unbound
    editor_pack_survives_map_save
    workshop_map_dir_offered_at_root
    workshop_map_dir_resolve
    workshop_map_dir_absent
    workshop_use_local_rel_path
    workshop_use_local
    # The 3D view's files with no GPU in them.
    scene3d_mesh_primitives
    scene3d_mesh_limits
    scene3d_base_square_pad
    scene3d_models
    scene3d_gltf_write
    scene3d_gltf_read_round_trip
    scene3d_gltf_read_team_colour
    scene3d_gltf_read_no_tag
    scene3d_gltf_read_blender
    scene3d_gltf_read_refuse
    scene3d_gltf_size_check
    scene3d_gltf_image_round_trip
    scene3d_gltf_image_uv_outside
    scene3d_gltf_image_transform
    scene3d_gltf_image_refuse
    scene3d_gltf_image_team
    scene3d_gltf_track_advance
    scene3d_gltf_size_effects
    scene3d_gltf_alpha_modes
    scene3d_gltf_maps_round_trip
    scene3d_gltf_maps_refuse
    scene3d_skin_models
    scene3d_skin_built_in
    scene3d_skin_refused
    scene3d_skin_pill_stages
    scene3d_skin_lean
    scene3d_skin_tank_boat
    scene3d_skin_turret_tank_only
    scene3d_skin_boat_deck
    scene3d_skin_drop
    scene3d_skin_byte_cap
    scene3d_skin_warm
    scene3d_skin_image_shared
    scene3d_skin_ground_images
    scene3d_skin_mesh_cache
    scene3d_skin_explosion_stages
    scene3d_skin_effects_sample
    scene3d_skin_image_same_id
    scene3d_skin_image_maps
    scene3d_skin_bird
    scene3d_skin_bird_refused
    scene3d_skin_bird_wings
    scene3d_skin_water_birds
    scene3d_skin_water_birds_hidden
    scene3d_skin_holds_3d
    scene3d_skin_host_choose
    scene3d_skin_trees_sample
    scene3d_skin_trees_forms
    scene3d_skin_trees_wrap
    scene3d_skin_trees_missing
    scene3d_skin_trees_limits
    scene3d_skin_trees_anchors
    scene3d_skin_trees_images
    scene3d_skin_trees_image_alpha
    scene3d_skin_trees_classes
    scene3d_skin_trees_settle
    scene3d_ground_tree_fill
    scene3d_skin_share_keys
    scene3d_skin_share_kept
    scene3d_skin_share_brief
    skin_turntable_targets
    skin_turntable_pieces
    skin_turntable_fast_scroll
    skin_turntable_unseen
    skin_turntable_shadow_side
    scene3d_skin_provider_drop
    skin_scene3d_buildings
    scene3d_pieces_skin
    scene3d_pieces_tris_limit
    scene3d_ground_pieces
    scene3d_ground_rules
    scene3d_chimney_share
    scene3d_chimney_steady
    scene3d_chimney_cap
    scene3d_chimney_look
    skin_scene3d_chimney_smoke
    scene3d_blast_light_levels
    scene3d_blast_light_pick
    scene3d_blast_light_fades
    scene3d_track_marks_life
    scene3d_track_marks_last
    scene3d_track_marks_cap
    scene3d_marks_mesh_most
    scene3d_shore_band_looks
    scene3d_shore_band_ground
    scene3d_world_clock_pause
    scene3d_world_clock_replay
    scene3d_hull_follows_travel
    scene3d_hull_per_model
    scene3d_hull_builtin_turrets
    scene3d_hull_turret_mark
    scene3d_hull_steady_turn
    scene3d_hull_tap
    scene3d_gltf_turret_node
    scene3d_gltf_turret_material
    scene3d_gltf_turret_none
    scene3d_gltf_turret_round_trip
    scene3d_world_clock_wrap
    scene3d_photo_kind
    scene3d_photo_pause
    scene3d_photo_limits
    scene3d_photo_step
    scene3d_photo_put_back
    scene3d_photo_file_name
    scene3d_photo_no_orders
    scene3d_photo_still
    scene3d_pause_effects
    scene3d_pause_no_gap
    scene3d_pause_ambient
    scene3d_lean_flat
    scene3d_lean_crater_rim
    scene3d_lean_crater_roll
    scene3d_lean_trench
    scene3d_lean_not_here
    scene3d_lean_gun
    scene3d_lean_muzzle
    scene3d_lean_pause
    scene3d_lean_pivot
    scene3d_settle_fit
    scene3d_settle_ease
    scene3d_settle_tops
    scene3d_settle_rubble_tops
    scene3d_settle_clear
    scene3d_settle_swamp
    scene3d_settle_rings
    scene3d_settle_swamp_rings
    scene3d_settle_rubble
    scene3d_ground_chimney_smoke
    scene3d_vram_texture_bytes
    scene3d_vram_formats
    scene3d_vram_balance
    scene3d_vram_targets
    scene3d_gpu_upload_stage
    scene3d_gpu_quality_needs
    scene3d_gpu_half_stages
    scene3d_gpu_lost_count
    scene3d_piece_parts
    scene3d_ground_capture
    skin_scene3d_cover
    scene3d_ground_cover
    scene3d_ground_marsh
    scene3d_cover_capture
    skin_scene3d_world
    scene3d_effects_palette
    scene3d_ground_world
    scene3d_ground_tiles
    scene3d_ground_bridge_posts
    scene3d_ground_pill_under
    scene3d_ground_counts
    scene3d_ground_winding
    scene3d_ground_remembered
    scene3d_ground_dirty
    scene3d_ground_dirty_rect
    scene3d_ground_dirty_wall_run
    scene3d_ground_builder
    scene3d_ground_builder_threads
    scene3d_ground_heights
    scene3d_ground_overlap
    scene3d_camera_matrices
    scene3d_camera_project
    scene3d_camera_pick
    scene3d_camera_rig
    scene3d_camera_off_tank
    scene3d_camera_choices
    scene3d_camera_bubble
    scene3d_camera_rig_hold
    scene3d_camera_rig_drive
    scene3d_camera_rig_reset
    view3d_layout_classic
    scene3d_camera_clouds_window
    scene3d_camera_manual
    scene3d_camera_manual_ease
    scene3d_camera_manual_wreck
    scene3d_camera_bubble_game
    view3d_wheel_press_pan
    scene3d_entities_heading
    scene3d_entities_lists
    scene3d_wreck_halves
    scene3d_wreck_split
    scene3d_tank_halves_follow
    scene3d_tank_halves_clock_wrap
    scene3d_tank_halves_step
    scene3d_camera_fire_follow
    scene3d_entities_motion
    scene3d_entities_false
    scene3d_entities_building
    scene3d_entities_aerial
    scene3d_entities_points
    scene3d_entities_birds
    scene3d_entities_ambient
    scene3d_entities_water_birds_hidden
    scene3d_entities_palette_per_state
    scene3d_swamp_pool_values
    scene3d_swamp_bubbles
    scene3d_swamp_bubbles_any_square
    scene3d_swamp_bubble_rate
    scene3d_entities_smoke
    scene3d_entities_own_smoke
    scene3d_entities_own_smoke_aim
    scene3d_entities_landing
    scene3d_entities_hover_landing
    scene3d_entities_pill_knock
    scene3d_entities_mine_laid
    scene3d_entities_pill_pickup
    scene3d_entities_pill_pickup_colour
    scene3d_entities_trees_grow
    scene3d_pill_fire_pairing
    scene3d_pill_fire_hit
    scene3d_pill_fire_limits
    scene3d_inset_size
    scene3d_inset_wedge
    scene3d_label_reach
    scene3d_chunk_reach
    scene3d_compass
    scene3d_handover
    scene3d_handover_set_seconds
    scene3d_overhead
    scene3d_death_hold
    scene3d_marks_build_square
    scene3d_marks_notice
    scene3d_marks_respawn
    scene3d_marks_ground_ring
    scene3d_marks_item_border
    scene3d_marks_voice_glyph
    scene3d_view_nothing_seen
    scene3d_prep_weights
    scene3d_prep_steps
    scene3d_prep_not_shown
    scene3d_prep_cancel
    scene3d_prep_ground
    scene3d_prep_presentation
    scene3d_prep_bar
    scene3d_prep_want
    scene3d_prep_slow
    scene3d_shared_table_one_build
    scene3d_shared_table_claim_first
    scene3d_shared_table_dropped
    scene3d_shared_table_failed
    scene3d_shared_table_kept
    scene3d_shared_table_lost
    scene3d_maker_take
    scene3d_maker_give_up_running
    scene3d_maker_give_up_done
    scene3d_maker_limit
    scene3d_maker_wait_all
    scene3d_jpeg_scans_ordinary
    scene3d_jpeg_scans_too_many
    scene3d_jpeg_scans_truncated
    scene3d_freecam
    scene3d_window
    map_preview_cam_fit
    map_preview_cam_reset
    map_preview_cam_drag_no_zoom
    map_preview_build_budget
    map_preview_build_threads
    bench3d_stats
    bench3d_plan
    bench3d_path
    bench3d_text
    bench3d_grouped
    bench3d_popup
    bench3d_check_length
    auto_quality_choice
    auto_quality_paced
    auto_quality_never_custom
    auto_quality_never_saved
    auto_quality_offer
    auto_quality_last
    auto_quality_ask
    auto_quality_put_back
    auto_quality_wanted_by_frame_rate
    frame_graph_ring
    frame_graph_stats
    frame_graph_scale
    frame_graph_spark
    frame_graph_key
    bench3d_play_parse
    bench3d_play_defaults
    bench3d_play_span
    bench3d_play_clock
    bench3d_play_camera
    bench3d_play_source
    bench3d_play_shipped
    bench3d_play_unreadable
    bench3d_play_same_events
    display_mode_fold
    display_mode_label
    display_mode_start_kind
    display_mode_prefs
    display_mode_keep_box
    display_mode_synced_choice
    native_dialog_hold
    native_dialog_after_close
    native_dialog_hint
    mapedit_cam3d_tilt
    mapedit_cam3d_zoom
    mapedit_cam3d_keys
    map_preview_mode_prefs
    map_preview_start_tanks
    map_preview_loading_spinner
    map_preview_edge_mines
    map_preview_label_place
    scene3d_reveal_settles
    scene3d_reveal_settle_outside
    scene3d_reveal_rates
    scene3d_reveal_spread
    scene3d_reveal_waits
    scene3d_reveal_texels
    scene3d_overlay_chunks
    scene3d_overlay_apply
    scene3d_overlay_marks
    scene3d_reveal_front
    scene3d_flags_timing
    scene3d_flags_changes
    scene3d_flags_again
    scene3d_flags_drop
    scene3d_flags_dead
    scene3d_flags_kept
    scene3d_models_tank_flag
    scene3d_entities_tank_flag
    scene3d_models_tank_picture
    scene3d_swell_water
    scene3d_swell_limits
    scene3d_swell_pose
    scene3d_swell_mark
    scene3d_swell_ultra_only
    scene3d_swell_mine
    scene3d_ground_road_mines
    scene3d_ground_mine_cross
    scene3d_swell_mark_sea
    scene3d_swell_sea_of
    scene3d_swell_sea_marks
    scene3d_tree_wind_moves
    scene3d_tree_wind_rests
    scene3d_tree_wind_limits
    scene3d_tree_wind_neighbours
    scene3d_tree_wind_wrap
    scene3d_flood_local
    scene3d_flood_sides
    scene3d_flood_times
    scene3d_flood_resume
    scene3d_entities_crater_floods
    scene3d_entities_water_rings
    scene3d_alive_crater_smoke
    scene3d_alive_splashes
    scene3d_alive_road_settle
    scene3d_ground_flood_chunks
    scene3d_ground_flood_threads
    scene3d_ground_flood_owns
    scene3d_ground_flood_lifts
    scene3d_ground_flood_copies
    scene3d_ground_crater_joins
    scene3d_ground_flood_fresh
    scene3d_ground_last_threads
    scene3d_ground_palette_threads
    scene3d_flood_wide
    scene3d_entities_flood_many
    scene3d_entities_road_source
    scene3d_entities_road_patterns
    scene3d_ground_wall_foot
    scene3d_ground_lit_by_drawer
    scene3d_ground_images_place
    scene3d_ground_images_none
    scene3d_look_built_in_sea
    scene3d_look_frame
    scene3d_look_points
    scene3d_ground_colours_same
    scene3d_ground_colours_skin
    scene3d_ground_surface_names
    skin_scene3d_repeats
    scene3d_ground_surfaces_none
    scene3d_ground_surfaces_marks
    scene3d_ground_surfaces_some
    scene3d_skin_ground_fit
    scene3d_skin_ground_read
    scene3d_skin_swamp_water
    scene3d_sky_keys
    scene3d_sky_look
    scene3d_sky_marks
    scene3d_sky_images
    scene3d_sky_blackout
    status_base_pick
)
# The ground heights cases, which only a build with WINBOLO_HEIGHTS has, and
# the cases only a build without it has. Both lists are named here whichever
# the build is, so unit_test_names_match below knows every name test_main.c
# spells; only the list this build compiles goes to CTest.
set(_unit_test_names_heights
    map_height_chunk_round_trip
    map_height_chunk_beside_scenario
    map_height_absent_reads_flat
    map_height_blob_round_trip
    map_height_local_join
    map_height_udp_join
    map_height_mapgen
    map_height_fixture
    height_rules_classic_inert
    height_rule_slope_speed
    height_rule_step_block
    height_rule_builder
    height_rule_pathfinder
    height_rule_reaches_client
    height_seed_round_trip
    height_lobby_random_map
    height_lobby_map_file
    height_lobby_map_upload
    height_rules_mod_round
    height_map_unsendable_refused
    height_map_identity
    height_lobby_file_then_flat_random
    height_shade_light
    height_shade_edges
    height_shade_pixel
    height_sight_rules
    height_sight_flat
    height_sight_ridge
    height_sight_valley
    height_sight_plateau
    height_round_change_udp
    height_round_change_udp_lossy
    height_hill_prediction_udp
    height_recording_hilly
    height_recording_flat
    height_mapgen_no_shut_in
    height_mapgen_symmetric
    mapedit_height_undo
    mapedit_height_flat
    mapedit_height_mirror
    mapedit_height_rotate
    mapedit_height_brushes
    mapedit_height_regenerate
)
set(_unit_test_names_no_heights
    heights_off_map_reads_flat
    heights_off_wire_reads_flat
    heights_off_seed_reads_flat
    heights_off_editor_keeps_heights
)
if(WINBOLO_HEIGHTS)
    list(APPEND _unit_test_names ${_unit_test_names_heights})
else()
    list(APPEND _unit_test_names ${_unit_test_names_no_heights})
endif()
# wire_corpus_capture is intentionally omitted: it runs a loopback session to
# regenerate fixtures and is invoked on demand via
# `WinBoloUnitTests --test wire_corpus_capture`, not under CTest.
# spectator_seed_capture is omitted for the same reason: it regenerates the
# committed spectator_seed.bin fixture on demand.
# wbv_v2_capture is omitted for the same reason: it (re)writes the committed
# spectator_v2.wbv fixture and is invoked on demand via
# `WinBoloUnitTests --test wbv_v2_capture`; CTest only runs wbv_reader_v1/v2.
# wbv_summary_capture is omitted for the same reason: it (re)writes the
# committed tests/fixtures/wbv/*.summary files that wbv_fixture_summaries
# compares against, via `WinBoloUnitTests --test wbv_summary_capture`.
# wbvsummary_capture is omitted for the same reason: it (re)writes the
# committed tests/fixtures/wbv/*.summary.json and *.tracks.json files that
# wbvsummary_goldens compares against.

# Writes the 3D view's models and a sample piece of map as OBJ files and as
# pictures from a software rasteriser, for looking at the meshes with no GPU.
# Built on request only: cmake --build <dir> --target Scene3dDump.
add_executable(Scene3dDump EXCLUDE_FROM_ALL
    tools/scene3d_dump.c ${WINBOLO_SCENE3D_SOURCES}
    src/third_party/stb/stb_image_write_impl.c)
target_include_directories(Scene3dDump PRIVATE src/gui/sdl3
                           ${cjson_SOURCE_DIR})
bolo_apply_include_rules(Scene3dDump gui)
target_link_libraries(Scene3dDump PRIVATE cjson stb_image SDL3::SDL3)
if(UNIX)
    target_link_libraries(Scene3dDump PRIVATE m)
endif()
# Writes the 3D view's built-in models as glTF binary files laid out as a
# sample skin folder, with no GPU and no window:
#   Scene3dExport [--all] <output directory>
# or the miniature look's buildings as a skin's building pieces and its
# ground cover as cover pieces, which is how data/skins/miniature/3d is made:
#   Scene3dExport --pieces <output directory>
# Built on request only: cmake --build <dir> --target Scene3dExport.
add_executable(Scene3dExport EXCLUDE_FROM_ALL
    src/tools/scene3d_export.c ${WINBOLO_SCENE3D_SOURCES}
    src/third_party/stb/stb_image_write_impl.c)
target_include_directories(Scene3dExport PRIVATE src/gui/sdl3
                           ${cjson_SOURCE_DIR})
bolo_apply_include_rules(Scene3dExport gui)
# The ground builder in the 3D view's sources uses SDL's threads.
target_link_libraries(Scene3dExport PRIVATE cjson stb_image SDL3::SDL3)
if(UNIX)
    target_link_libraries(Scene3dExport PRIVATE m)
endif()
# Reports what a skin supplies, what falls back to the built-in and what the
# game refuses or never reads, through the game's own skin code (the skin
# index and skin.ini parser, the 2D sheet builder and the 3D view's skin),
# with no GPU and no window:
#   SkinCheck <skin folder or .wsf/.zip>... [--json] [--strict] [--quiet]
# Built on request only: cmake --build <dir> --target SkinCheck.
set(WINBOLO_SKIN_CHECK_SOURCES
    tools/skin_check_core.c
    src/gui/sdl3/skin_source.c
    src/gui/sdl3/skin_scene3d.c
    src/gui/sdl3/tileloader.c
    src/gui/sdl3/gfx_settings.c
    src/gui/sdl3/sound_variants.c
    src/steam/steam_wrapper_stub.c)
add_executable(SkinCheck EXCLUDE_FROM_ALL
    tools/skin_check.c ${WINBOLO_SKIN_CHECK_SOURCES}
    ${WINBOLO_SCENE3D_SOURCES}
    src/third_party/stb/stb_image_write_impl.c)
target_include_directories(SkinCheck PRIVATE src/gui/sdl3
                           tools ${cjson_SOURCE_DIR})
bolo_apply_include_rules(SkinCheck gui)
target_link_libraries(SkinCheck PRIVATE cjson stb_image nanosvg minizip
                      SDL3::SDL3)
if(UNIX)
    target_link_libraries(SkinCheck PRIVATE m)
endif()
set_flat_output(SkinCheck "${CMAKE_BINARY_DIR}")
add_custom_command(TARGET SkinCheck POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:SDL3::SDL3>"
            "$<TARGET_FILE_DIR:SkinCheck>"
    COMMENT "Copying SDL3 shared library to SkinCheck output directory")
# The checker keeps its own copy of the sound names, which sound.c keeps in a
# static table: the two must name the same files in the same order.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${CMAKE_CURRENT_SOURCE_DIR}/src/gui/sdl3/sound.c"
             "${CMAKE_CURRENT_SOURCE_DIR}/tools/skin_check_core.c")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/src/gui/sdl3/sound.c"
     _sound_c_names REGEX "^[ \t]*\"[a-z_]+\\.wav\",")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/tools/skin_check_core.c"
     _skin_check_sound_names REGEX "^[ \t]*\"[a-z_]+\\.wav\",")
string(REGEX REPLACE "[ \t]*\"([a-z_]+\\.wav)\",[^;]*" "\\1" _sound_c_names
       "${_sound_c_names}")
string(REGEX REPLACE "[ \t]*\"([a-z_]+\\.wav)\",[^;]*" "\\1"
       _skin_check_sound_names "${_skin_check_sound_names}")
if(NOT _sound_c_names STREQUAL _skin_check_sound_names)
    message(FATAL_ERROR
        "tools/skin_check_core.c's sound names are not sound.c's soundFiles[]:\n"
        "  sound.c:      ${_sound_c_names}\n"
        "  skin_check:   ${_skin_check_sound_names}")
endif()
# Scene3dShot also draws a piece of map through the builders above, with
# tiles picked by the game's own neighbour rules, and reads a skin folder's
# [Scene3d] colours (--skin) with skin_scene3d.c.
# Its --skin is read as the game reads a skin, through the skin host and the
# skin reader (a folder, a .wsf or a .zip), which have no Steam Workshop
# here.
target_sources(Scene3dShot PRIVATE
    ${WINBOLO_SCENE3D_SOURCES}
    src/bolo/screencalc.c
    src/gui/sdl3/sprite_positions.c
    src/gui/sdl3/skin_scene3d.c
    src/gui/sdl3/skin_source.c
    src/gui/sdl3/scene3d_skin_host.c
    src/steam/steam_wrapper_stub.c)
target_link_libraries(Scene3dShot PRIVATE minizip)
target_include_directories(Scene3dShot PRIVATE src/gui/sdl3)
bolo_apply_include_rules(Scene3dShot gui)

# The skin generators in tools/skin-gen (tools/skin-gen/README.md says what
# each makes and how to run it). Off unless configured with
# -DWINBOLO_BUILD_SKIN_GEN=ON, so a normal build and the packages do not have
# them. The programs go in <build>/skin-gen; SkinGen builds them all:
#   SkinGenMiniature      mini_shot and hoods (the Miniature skin's sprites)
#   SkinGenClean          clean_skin (the Clean skin)
#   SkinGenClassicBlocky2 classic_blocky (the Classic (blocky) 2 skin)
#   SkinGenClassicSmooth  classic_smooth (the Classic (smooth) skin)
#   SkinGenClassic3d      classic_3d (the Classic 3D skin)
#   SkinGenAlien          alien_skin (the Alien skin)
#   SkinGenTileTest       tile_test, which lays a test map out of a skin's
#                         2D sprites
# They write files with POSIX calls, so they are built on Linux and macOS.
# No target here runs one. The skins they make that ship with the game are
# files in data/skins: tools/skin-gen/build_shipped_skins.sh writes Clean,
# Classic 3D and Alien again, and tools/skin-gen/miniature/build_skin.sh the
# Miniature skin's sprites.
option(WINBOLO_BUILD_SKIN_GEN "Build the skin generators in tools/skin-gen" OFF)
if(WINBOLO_BUILD_SKIN_GEN AND WIN32)
    message(WARNING "WINBOLO_BUILD_SKIN_GEN: the skin generators are built on Linux and macOS only")
elseif(WINBOLO_BUILD_SKIN_GEN AND TARGET Scene3dShot)
    set(_skin_gen_dir ${CMAKE_BINARY_DIR}/skin-gen)
    set(_skin_gen_includes src/third_party/stb src/gui/sdl3/scene3d
        src/gui/sdl3)
    # Draws a scene with no window, as Scene3dShot does, but through the
    # ground and model builders and the drawer directly rather than the
    # game's 3D view, with four more options for pictures taken straight
    # down (tools/skin-gen/miniature/mini_shot.c).
    add_executable(SkinGenMiniShot
        tools/skin-gen/miniature/mini_shot.c
        src/third_party/stb/stb_image_write_impl.c
        ${WINBOLO_SCENE3D_SOURCES}
        src/bolo/screencalc.c
        src/gui/sdl3/sprite_positions.c
        src/gui/sdl3/skin_scene3d.c)
    target_include_directories(SkinGenMiniShot PRIVATE src/tools
                               src/gui/sdl3)
    target_link_libraries(SkinGenMiniShot PRIVATE scene3d nanosvg ${MATH_LIB})
    # mini_shot reads data/tile.bmp from the folder it runs in.
    add_custom_command(TARGET SkinGenMiniShot POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_SOURCE_DIR}/data/tile.bmp ${_skin_gen_dir}/data/tile.bmp)
    add_executable(SkinGenHoods
        tools/skin-gen/miniature/hoods.c
        src/bolo/screencalc.c)
    add_executable(SkinGenClean
        tools/skin-gen/clean/clean_skin.c
        src/third_party/stb/stb_image_write_impl.c
        src/bolo/screencalc.c)
    add_executable(SkinGenClassicBlocky2
        tools/skin-gen/classic-blocky-2/classic_blocky.c
        src/third_party/stb/stb_image_write_impl.c
        src/bolo/screencalc.c)
    add_executable(SkinGenClassicSmooth
        tools/skin-gen/classic-smooth/classic_smooth.c
        src/third_party/stb/stb_image_write_impl.c)
    # The Classic 3D generator.
    add_executable(SkinGenClassic3d
        tools/skin-gen/classic-3d/classic_3d.c
        src/third_party/stb/stb_image_write_impl.c
        src/bolo/screencalc.c)
    # alien_skin.c includes the rest of tools/skin-gen/alien/*.c itself.
    add_executable(SkinGenAlien
        tools/skin-gen/alien/alien_skin.c
        src/third_party/stb/stb_image_write_impl.c
        src/bolo/screencalc.c)
    foreach(_t SkinGenClean SkinGenClassicBlocky2 SkinGenClassicSmooth
            SkinGenClassic3d SkinGenAlien)
        target_include_directories(${_t} PRIVATE ${_skin_gen_includes})
        target_link_libraries(${_t} PRIVATE scene3d ${MATH_LIB})
    endforeach()
    add_executable(SkinGenTileTest
        tools/skin-gen/common/tile_test.c
        src/third_party/stb/stb_image_write_impl.c
        src/bolo/screencalc.c)
    target_include_directories(SkinGenTileTest PRIVATE ${_skin_gen_includes})
    target_link_libraries(SkinGenTileTest PRIVATE stb_image ${MATH_LIB})
    # The build tree's own RPATH, so they find SDL3 where it was built. The
    # sim's public headers only, as for the game's own drawing code.
    foreach(_t SkinGenMiniShot SkinGenHoods SkinGenClean
            SkinGenClassicBlocky2 SkinGenClassicSmooth
            SkinGenClassic3d SkinGenAlien SkinGenTileTest)
        bolo_apply_include_rules(${_t} gui)
        set_target_properties(${_t} PROPERTIES
            RUNTIME_OUTPUT_DIRECTORY ${_skin_gen_dir}
            BUILD_WITH_INSTALL_RPATH FALSE)
    endforeach()
    # The generators keep helpers that some skins do not use, and build
    # file names in fixed-size buffers.
    foreach(_t SkinGenClean SkinGenClassicBlocky2 SkinGenClassicSmooth
            SkinGenClassic3d SkinGenAlien SkinGenTileTest
            SkinGenHoods)
        target_compile_options(${_t} PRIVATE -Wno-unused-function
                               -Wno-format-truncation)
    endforeach()
    set_target_properties(SkinGenMiniShot PROPERTIES OUTPUT_NAME mini_shot)
    set_target_properties(SkinGenHoods PROPERTIES OUTPUT_NAME hoods)
    set_target_properties(SkinGenClean PROPERTIES OUTPUT_NAME clean_skin)
    set_target_properties(SkinGenClassicBlocky2 PROPERTIES
                          OUTPUT_NAME classic_blocky)
    set_target_properties(SkinGenClassicSmooth PROPERTIES
                          OUTPUT_NAME classic_smooth)
    set_target_properties(SkinGenClassic3d PROPERTIES
                          OUTPUT_NAME classic_3d)
    set_target_properties(SkinGenAlien PROPERTIES OUTPUT_NAME alien_skin)
    set_target_properties(SkinGenTileTest PROPERTIES OUTPUT_NAME tile_test)
    add_custom_target(SkinGenMiniature DEPENDS SkinGenMiniShot SkinGenHoods)
    add_custom_target(SkinGen DEPENDS SkinGenMiniature SkinGenClean
                      SkinGenClassicBlocky2 SkinGenClassicSmooth
                      SkinGenClassic3d SkinGenAlien SkinGenTileTest)
endif()

# unit_test_names_match: every test registered in tests/unit/test_main.c
# must be in _unit_test_names, so CTest runs it. Left out on purpose: the
# fixture writers above (test_main.c s_fixtureWriters) and the netdebug_*
# tests, which the WB_NETDEBUG block further down registers, and whichever of
# the two ground heights lists this build does not compile. A test that is
# missing stops the configure with its name. The match ends at the comma
# after the name, so a registration wrapped onto two lines is read too.
set(_unit_test_on_demand
    wire_corpus_capture
    spectator_seed_capture
    wbv_v2_capture
    wbv_summary_capture
    wbvsummary_capture
)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/test_main.c")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/tests/unit/test_main.c"
     _unit_test_main_lines
     REGEX "^[ \t]*{[ \t]*\"[^\"]+\"[ \t]*,")
set(_unit_test_missing "")
foreach(_line IN LISTS _unit_test_main_lines)
    string(REGEX REPLACE "^[ \t]*{[ \t]*\"([^\"]+)\".*$" "\\1"
           _unit_test_main_name "${_line}")
    if(NOT _unit_test_main_name IN_LIST _unit_test_names
       AND NOT _unit_test_main_name IN_LIST _unit_test_on_demand
       AND NOT _unit_test_main_name IN_LIST _unit_test_names_heights
       AND NOT _unit_test_main_name IN_LIST _unit_test_names_no_heights
       AND NOT _unit_test_main_name MATCHES "^netdebug_")
        list(APPEND _unit_test_missing ${_unit_test_main_name})
    endif()
endforeach()
if(_unit_test_missing)
    list(JOIN _unit_test_missing ", " _unit_test_missing_text)
    message(FATAL_ERROR
            "unit_test_names_match: tests/unit/test_main.c registers tests "
            "that are not in _unit_test_names: ${_unit_test_missing_text}. "
            "Add each one to _unit_test_names in CMakeLists.txt.")
endif()

foreach(_name IN LISTS _unit_test_names)
    add_test(NAME unit.${_name}
             COMMAND $<TARGET_FILE:WinBoloUnitTests> --test ${_name})
    set_tests_properties(unit.${_name} PROPERTIES
                         TIMEOUT 60
                         FIXTURES_REQUIRED warm_binaries)
endforeach()
# These write the same script files in the working directory, so they take
# turns.
set_tests_properties(unit.scenario_host_popup_nil_outside_tutorials
                     unit.scenario_host_popup_in_tutorial
                     unit.scenario_host_popup_unsafe_unreachable
                     PROPERTIES RESOURCE_LOCK scnhost_popup_files)
# A 4 MiB package over the loopback bulk channel is a few thousand pumps of
# at least a millisecond each; give it room on a loaded machine.
set_tests_properties(unit.loopback_script_upload_at_cap PROPERTIES TIMEOUT 180)
# A player's pause run to its 2 minute limit is over 6000 pumps of two
# clients; the same room.
set_tests_properties(unit.loopback_player_pause_survives_time_limit
                     PROPERTIES TIMEOUT 180)
# Two clients through the lobby's start countdown, a player's pause, the
# return-to-lobby countdown and the game-over hold: about 1500 pumps.
set_tests_properties(unit.loopback_player_pause_vote_to_lobby
                     PROPERTIES TIMEOUT 120)
# A test that needs an input given on ask returns UT_SKIP_RC (test_harness.h)
# without it, which CTest then shows as skipped.
set_tests_properties(unit.lv_shell_owner_recording PROPERTIES SKIP_RETURN_CODE 77)
set_tests_properties(unit.lv_server_check_recording PROPERTIES SKIP_RETURN_CODE 77)
set_tests_properties(unit.lv_lag_notice_recording PROPERTIES SKIP_RETURN_CODE 77)
# The same for the cases that need an IPv6 loopback, a dual-stack socket or a
# loopback interface to scope a link-local address to, and for the /64
# rate-limit case when the machine stalled past a token refill: on a machine
# without them they check nothing, and must not read as passed.
set_tests_properties(
    unit.loopback_v6_join_download_disconnect
    unit.loopback_mixed_family_one_server
    unit.reply_source_recv_reports_local_v6
    unit.reply_source_recv_reports_local_v4_mapped
    unit.reply_source_send_from_local
    unit.reply_source_slot_stores_local
    unit.mdns_discovery_link_local_scope
    unit.join_rate_limit_v6_same_prefix
    PROPERTIES SKIP_RETURN_CODE 77)

# ---------------------------------------------------------------------------
# WinBoloWbnTests -- the WinBolo.net HTTP layer against a local TCP listener.
#
# Its own target rather than a case in WinBoloUnitTests: that binary links
# tests/unit/test_stubs.c, which stubs WinBolo.net out and links no libcurl,
# so nothing in it can show whether an HTTP call opened a connection or
# reused one. This target links the real http.c and winbolonetthread.c out of
# winbolonet_core, and its own main.
#
# The loose sources close the link rather than pulling in bolo_static:
# prefs.c / prefs_doc.c are the two preference calls http.c makes when no
# host override is set, global.c the New / Dispose allocator the thread queue
# uses, and tweetnacl.c the Ed25519 signing, compiled per consumer the same
# way LogViewer and the client do. winbolonet_server.c's one call back into
# the server, serverSimConsoleMessage, is stubbed in the harness.
#
# One binary, one case per run: each case owns a listener and the process-wide
# HTTP layer, so the name on the command line picks which one runs.
# ---------------------------------------------------------------------------
add_executable(WinBoloWbnTests
    # The listener the cases post at, and the runner that picks one by name.
    tests/wbn/wbn_test_harness.c
    tests/wbn/test_wbn_connection_reuse.c
    tests/wbn/test_wbn_leave_returns_at_once.c
    tests/wbn/test_wbn_worker_outlives_session.c
    tests/wbn/test_wbn_job_results.c
    tests/wbn/test_wbn_log_upload.c
    tests/wbn/test_wbn_key_at_fire_time.c
    tests/wbn/test_wbn_queue_cap.c
    tests/wbn/test_wbn_forced_update_full_queue.c
    tests/wbn/test_wbn_scenario_fields.c
    tests/wbn/test_wbn_join_code_reply.c
    tests/wbn/test_wbn_announce.c
    tests/wbn/test_wbn_map_lookup_restarts_http.c
    tests/wbn/test_wbn_stop_during_lookup.c
    tests/wbn/test_wbn_start_off_main_thread.c
    tests/wbn/test_wbn_game_over.c
    src/bolo/global.c
    src/common/prefs.c
    src/common/prefs_doc.c
    # http.c's and winbolonet_server.c's console lines (wb_log_console).
    src/common/wb_log.c
    src/third_party/tweetnacl/tweetnacl.c
)
target_include_directories(WinBoloWbnTests PRIVATE
    src
    src/winbolonet
    ${cjson_SOURCE_DIR}
    src/third_party/tweetnacl
)
bolo_apply_include_rules(WinBoloWbnTests runtime_only)
target_compile_definitions(WinBoloWbnTests PRIVATE
    # Root for the log the upload case writes, under the BUILD dir rather
    # than the source tree or /tmp, for the reason scratch_dir.c gives: two
    # worktrees then cannot pick the same path. The case adds a pid to the
    # file name and removes it when it is done.
    WB_TEST_SCRATCH_DIR="${CMAKE_BINARY_DIR}/test-scratch")
target_link_libraries(WinBoloWbnTests PRIVATE
    winbolonet_core winbolonet_server cjson CURL::libcurl SDL3::SDL3)
target_compile_options(WinBoloWbnTests PRIVATE -fcommon)
if(WIN32)
    target_link_libraries(WinBoloWbnTests PRIVATE ws2_32)
else()
    target_link_libraries(WinBoloWbnTests PRIVATE ${MATH_LIB} pthread)
endif()
set_flat_output(WinBoloWbnTests "${CMAKE_BINARY_DIR}")

add_test(NAME wbn.posts_share_connection
         COMMAND $<TARGET_FILE:WinBoloWbnTests> posts_share_connection)
set_tests_properties(wbn.posts_share_connection PROPERTIES TIMEOUT 60)

# Four posts against a listener that holds every answer 3s: about twelve
# seconds of draining, so this row gets more room than the one above.
add_test(NAME wbn.leave_returns_at_once
         COMMAND $<TARGET_FILE:WinBoloWbnTests> leave_returns_at_once)
set_tests_properties(wbn.leave_returns_at_once PROPERTIES TIMEOUT 180)

# A register, a queued post, a session boundary and a second queued post,
# none of them held: the same order of magnitude as the row above it.
add_test(NAME wbn.worker_outlives_session
         COMMAND $<TARGET_FILE:WinBoloWbnTests> worker_outlives_session)
set_tests_properties(wbn.worker_outlives_session PROPERTIES TIMEOUT 60)

# Three posts against a listener that holds every answer 3s, drained one at a
# time: about nine seconds, so this row gets the same room as the held one
# above it.
add_test(NAME wbn.job_result_returns
         COMMAND $<TARGET_FILE:WinBoloWbnTests> job_result_returns)
set_tests_properties(wbn.job_result_returns PROPERTIES TIMEOUT 180)

# One multipart upload against a listener that holds its answer 3s.
add_test(NAME wbn.log_upload_runs
         COMMAND $<TARGET_FILE:WinBoloWbnTests> log_upload_runs)
set_tests_properties(wbn.log_upload_runs PROPERTIES TIMEOUT 120)

# Two keyed posts against a listener that holds each answer 3s, the key
# swapped between them while the first is held: about six seconds.
add_test(NAME wbn.key_stamped_at_fire_time
         COMMAND $<TARGET_FILE:WinBoloWbnTests> key_stamped_at_fire_time)
set_tests_properties(wbn.key_stamped_at_fire_time PROPERTIES TIMEOUT 60)

# Seventy fire-and-forget posts against a listener that holds its one answer,
# then a register and a session quit with the queue full. The listener is
# stopped before the worker, so the queued posts fail their connect at once
# instead of being held: a few seconds in all.
add_test(NAME wbn.queue_cap_refuses_posts
         COMMAND $<TARGET_FILE:WinBoloWbnTests> queue_cap_refuses_posts)
set_tests_properties(wbn.queue_cap_refuses_posts PROPERTIES TIMEOUT 120)

# The queue filled as above, then a forced server/update and a session quit
# on top of it. The listener is stopped before the worker, so the queued
# posts fail their connect at once: a few seconds in all.
add_test(NAME wbn.forced_update_full_queue
         COMMAND $<TARGET_FILE:WinBoloWbnTests> forced_update_full_queue)
set_tests_properties(wbn.forced_update_full_queue PROPERTIES TIMEOUT 120)

# A register and four lobby_updates, none of them held, each body read for the
# scenario, cap and mod keys.
add_test(NAME wbn.scenario_fields
         COMMAND $<TARGET_FILE:WinBoloWbnTests> scenario_fields)
set_tests_properties(wbn.scenario_fields PROPERTIES TIMEOUT 60)

# What the server reads out of a client/verify_join_code reply: the key, a
# key too long for a slot, and a name cut at a whole character. No network.
add_test(NAME wbn.join_code_reply
         COMMAND $<TARGET_FILE:WinBoloWbnTests> join_code_reply)
set_tests_properties(wbn.join_code_reply PROPERTIES TIMEOUT 60)

# server/announce: the host rule and the per-request URL, which touch no
# network, then a hosted job against two listeners and a register followed by
# both announces against one. Nothing is held: a few seconds each at most.
add_test(NAME wbn.announce_hosts_rule
         COMMAND $<TARGET_FILE:WinBoloWbnTests> announce_hosts_rule)
set_tests_properties(wbn.announce_hosts_rule PROPERTIES TIMEOUT 30)
add_test(NAME wbn.api_url_for_host
         COMMAND $<TARGET_FILE:WinBoloWbnTests> api_url_for_host)
set_tests_properties(wbn.api_url_for_host PROPERTIES TIMEOUT 30)
add_test(NAME wbn.hosted_job_host
         COMMAND $<TARGET_FILE:WinBoloWbnTests> hosted_job_host)
set_tests_properties(wbn.hosted_job_host PROPERTIES TIMEOUT 60)
add_test(NAME wbn.announce_posts
         COMMAND $<TARGET_FILE:WinBoloWbnTests> announce_posts)
set_tests_properties(wbn.announce_posts PROPERTIES TIMEOUT 60)
# One map lookup after httpDestroy, the state the game finder posts in when a
# login check, a game or the WinBolo.net map browser ended last. No hold.
add_test(NAME wbn.map_lookup_restarts_http
         COMMAND $<TARGET_FILE:WinBoloWbnTests> map_lookup_restarts_http)
set_tests_properties(wbn.map_lookup_restarts_http PROPERTIES TIMEOUT 60)

# httpDestroy, and a whole start and stop, while a map lookup is held open by
# the listener: what joining or leaving a game does to a preview still on its
# way. One 1.5 s hold.
add_test(NAME wbn.stop_during_lookup
         COMMAND $<TARGET_FILE:WinBoloWbnTests> stop_during_lookup)
set_tests_properties(wbn.stop_during_lookup PROPERTIES TIMEOUT 60)

# httpCreate on a worker thread, as the sign-in check before a join makes it:
# the preferences are left alone. Nothing is sent.
add_test(NAME wbn.start_off_main_thread
         COMMAND $<TARGET_FILE:WinBoloWbnTests> start_off_main_thread)
set_tests_properties(wbn.start_off_main_thread PROPERTIES TIMEOUT 60)

# server/game_over. The first builds request bodies and reads them back with
# no network. The rest post a round's result and the session quit against one
# listener and read the order they arrived in: on the worker, on the calling
# thread with the worker gone, at shutdown, and across a rotation that waited
# for a register. Three of them have the listener answer the first
# server/game_over with a 500 and the last one with a 400. Nothing is held
# but one register for 300 ms.
add_test(NAME wbn.game_over_json
         COMMAND $<TARGET_FILE:WinBoloWbnTests> game_over_json)
set_tests_properties(wbn.game_over_json PROPERTIES TIMEOUT 30)
add_test(NAME wbn.game_over_before_quit_queued
         COMMAND $<TARGET_FILE:WinBoloWbnTests> game_over_before_quit_queued)
set_tests_properties(wbn.game_over_before_quit_queued PROPERTIES TIMEOUT 60)
add_test(NAME wbn.game_over_before_quit_on_caller
         COMMAND $<TARGET_FILE:WinBoloWbnTests> game_over_before_quit_on_caller)
set_tests_properties(wbn.game_over_before_quit_on_caller PROPERTIES TIMEOUT 60)
add_test(NAME wbn.game_over_before_quit_goodbye
         COMMAND $<TARGET_FILE:WinBoloWbnTests> game_over_before_quit_goodbye)
set_tests_properties(wbn.game_over_before_quit_goodbye PROPERTIES TIMEOUT 60)
add_test(NAME wbn.game_over_deferred_rotation
         COMMAND $<TARGET_FILE:WinBoloWbnTests> game_over_deferred_rotation)
set_tests_properties(wbn.game_over_deferred_rotation PROPERTIES TIMEOUT 60)
add_test(NAME wbn.game_over_refused_not_repeated
         COMMAND $<TARGET_FILE:WinBoloWbnTests> game_over_refused_not_repeated)
set_tests_properties(wbn.game_over_refused_not_repeated PROPERTIES TIMEOUT 60)
# A result still held when WinBolo.net is switched off (a register that got
# no reply, or a teardown with it already off) is dropped, and the quit of
# the next game registered in the same process carries no result.
add_test(NAME wbn.game_over_dropped_when_switched_off
         COMMAND $<TARGET_FILE:WinBoloWbnTests> game_over_dropped_when_switched_off)
set_tests_properties(wbn.game_over_dropped_when_switched_off PROPERTIES TIMEOUT 60)

# ---- Include-rule check: the scenario surface is invisible to a frontend --
# src/bolo/scenario_api/ is on the include path of scenario_host, sim_owner
# and unittests alone, so a gui translation unit that includes the funnel
# header must not compile. The target below is exactly that translation
# unit, built under the gui profile and kept out of the ordinary build; the
# test builds it and expects the build to fail. If the include rule is ever
# loosened, the build succeeds and the test goes red.
add_library(scenario_api_hidden_from_gui STATIC EXCLUDE_FROM_ALL
    tests/include_rules/scenario_api_under_gui.c)
bolo_apply_include_rules(scenario_api_hidden_from_gui gui)

add_test(NAME include_rules.scenario_api_hidden_from_gui
         COMMAND ${CMAKE_COMMAND} --build . --target scenario_api_hidden_from_gui
         WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
set_tests_properties(include_rules.scenario_api_hidden_from_gui PROPERTIES
                     TIMEOUT 120
                     WILL_FAIL TRUE)

# ---- Include-rule check: sim internals are invisible outside the sim ------
# For src/bolo/internal/. One file that includes tank.h by bare name is
# built under each profile that must not resolve it: gui, the desktop,
# mobile and web game clients; runtime_only, the dedicated server, the
# headless runner, the log viewer and the Bot Host; and scenario_host, the
# scenario runtime. The test passes only when the compiler reports that
# tank.h was not found, so a build that fails for another reason does not
# count. If a profile is widened to admit internal/, its test goes red.
foreach(_profile gui runtime_only scenario_host)
    add_library(internal_hidden_from_${_profile} STATIC EXCLUDE_FROM_ALL
        tests/include_rules/internal_header.c)
    bolo_apply_include_rules(internal_hidden_from_${_profile} ${_profile})
    add_test(NAME include_rules.internal_hidden_from_${_profile}
             COMMAND ${CMAKE_COMMAND} --build .
                     --target internal_hidden_from_${_profile}
             WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties(include_rules.internal_hidden_from_${_profile}
                         PROPERTIES TIMEOUT 120
                         PASS_REGULAR_EXPRESSION
                         "tank\\.h('|:) (file not found|No such file)")
endforeach()

# ---- Include-rule check: no internal header included by path --------------
# An include directory cannot stop "../bolo/internal/tank.h" written out by
# hand, so a script reads the sources for it. See the script for the list
# of includes that break the rule today.
add_test(NAME include_rules.no_internal_include_by_path
         COMMAND ${CMAKE_COMMAND} -DSOURCE_ROOT=${CMAKE_SOURCE_DIR}
                 -P ${CMAKE_SOURCE_DIR}/cmake/check_internal_include_paths.cmake)
set_tests_properties(include_rules.no_internal_include_by_path PROPERTIES
                     TIMEOUT 120)

if(WB_NETDEBUG)
    foreach(_name netdebug_commanded_vs_executed netdebug_overshoot_under_loss netdebug_mine_once_under_loss netdebug_error_offset_clamped)
        add_test(NAME netdebug.${_name}
                 COMMAND $<TARGET_FILE:WinBoloUnitTests> --test ${_name})
        set_tests_properties(netdebug.${_name} PROPERTIES
                             TIMEOUT 60
                             FIXTURES_REQUIRED warm_binaries)
    endforeach()
endif()

# ---- Fuzz targets (WB_FUZZ, Linux + Clang) -------------------------------
# Two libFuzzer executables and, for each, a corpus-replay ctest: the binary
# is run over its committed corpus + crash set with -runs=0 (load and execute
# each input once, no mutation), so it is bounded, deterministic, and fails
# the build on any regression. Open-ended discovery is a separate, non-ctest
# job — see tests/fuzz/run_discovery.sh.
if(WB_FUZZ)
    set(WB_FUZZ_CORPUS_DIR "${CMAKE_SOURCE_DIR}/tests/fuzz/corpus")
    set(WB_FUZZ_CRASH_DIR  "${CMAKE_SOURCE_DIR}/tests/fuzz/crashes")

    # Tier 1 — pure bounded wire codecs + command codec. bolo_static only.
    add_executable(fuzz_wire_codec tests/fuzz/fuzz_wire_codec.c)
    bolo_apply_include_rules(fuzz_wire_codec unittests)
    target_link_libraries(fuzz_wire_codec PRIVATE bolo_static SDL3::SDL3 ${MATH_LIB} pthread)
    # -fcommon: the bolo sources rely on tentative-definition merging that
    # Clang's default -fno-common would reject. Mirrors WinBoloUnitTests.
    target_compile_options(fuzz_wire_codec PRIVATE -fcommon)
    target_link_options(fuzz_wire_codec PRIVATE -fsanitize=fuzzer)
    set_flat_output(fuzz_wire_codec "${CMAKE_BINARY_DIR}")
    add_test(NAME fuzz.wire_codec
             COMMAND $<TARGET_FILE:fuzz_wire_codec> -runs=0
                     ${WB_FUZZ_CORPUS_DIR}/wire_codec ${WB_FUZZ_CRASH_DIR})
    set_tests_properties(fuzz.wire_codec PROPERTIES TIMEOUT 120)

    # The compressed-map loader. Every map that arrives over the network lands
    # in mapLoadCompressedMap: one zlib stream that inflates into the bases,
    # pillboxes and starts structs and then the terrain. The struct
    # region is copied wholesale, so the file-load setters' per-field clamps
    # never run on this route and basesValidate/pillsValidate/startsValidate
    # stand in for them. Links like join_accept: bolo_static alone leaves the
    # front-end and lang symbols the map path reaches undefined.
    add_executable(fuzz_map_load
        tests/fuzz/fuzz_map_load.c
        tests/unit/test_stubs.c
        src/steam/steam_wrapper_stub.c
        src/common/prefs_doc.c
        src/common/prefs.c
        src/common/md5.c
        src/common/mp_diag_log.c
        # The console lines of the server and client code linked here
        # (wb_log_console).
        src/common/wb_log.c
        src/server/server_dedicated_log_path.c
        src/winbolonet/wbn_bearer.c
        src/winbolonet/wbn_country_cache.c
        src/winbolonet/wbn_news_parser.cpp
        src/winbolonet/wbn_prefs_sync.c
        src/bolo/transport_udp_client.c)
    bolo_apply_include_rules(fuzz_map_load unittests)
    target_include_directories(fuzz_map_load PRIVATE
        src/gui/sdl3 src/server src src/winbolonet
        ${CMAKE_SOURCE_DIR}/tests/unit ${cjson_SOURCE_DIR})
    target_compile_definitions(fuzz_map_load PRIVATE
        HAVE_SCREEN_C=1
        WINBOLO_VERSION="${WINBOLO_VERSION}"
        WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
        BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
        BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
        BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION})
    target_link_libraries(fuzz_map_load PRIVATE
        bolo_static ${SERVER_LINK_GROUP} bot_brains_static
        SDL3::SDL3 minizip lua_static cjson utf8proc mdns ${MATH_LIB} pthread)
    target_compile_options(fuzz_map_load PRIVATE -fcommon)
    target_link_options(fuzz_map_load PRIVATE -fsanitize=fuzzer)
    set_flat_output(fuzz_map_load "${CMAKE_BINARY_DIR}")
    add_test(NAME fuzz.map_load
             COMMAND $<TARGET_FILE:fuzz_map_load> -runs=0
                     ${WB_FUZZ_CORPUS_DIR}/map_load ${WB_FUZZ_CRASH_DIR})
    set_tests_properties(fuzz.map_load PROPERTIES TIMEOUT 120)

    # The same loader, past the zlib gate. fuzz_map_load cannot reach a
    # successful load — a mutated zlib stream almost never passes its
    # checksum — so this one compresses fuzzer-chosen structs and terrain
    # with zlib, as the writer does, and hands the result to the real
    # mapLoadCompressedMap. Every input therefore loads, which is what
    # exercises the field clamps and the terrain the file format cannot
    # express.
    add_executable(fuzz_map_fields
        tests/fuzz/fuzz_map_fields.c
        tests/unit/test_stubs.c
        src/steam/steam_wrapper_stub.c
        src/common/prefs_doc.c
        src/common/prefs.c
        src/common/md5.c
        src/common/mp_diag_log.c
        # The console lines of the server and client code linked here
        # (wb_log_console).
        src/common/wb_log.c
        src/server/server_dedicated_log_path.c
        src/winbolonet/wbn_bearer.c
        src/winbolonet/wbn_country_cache.c
        src/winbolonet/wbn_news_parser.cpp
        src/winbolonet/wbn_prefs_sync.c
        src/bolo/transport_udp_client.c)
    bolo_apply_include_rules(fuzz_map_fields unittests)
    target_include_directories(fuzz_map_fields PRIVATE
        src/gui/sdl3 src/server src src/winbolonet
        ${CMAKE_SOURCE_DIR}/tests/unit ${cjson_SOURCE_DIR})
    target_compile_definitions(fuzz_map_fields PRIVATE
        HAVE_SCREEN_C=1
        WINBOLO_VERSION="${WINBOLO_VERSION}"
        WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
        BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
        BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
        BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION})
    target_link_libraries(fuzz_map_fields PRIVATE
        bolo_static ${SERVER_LINK_GROUP} bot_brains_static
        SDL3::SDL3 minizip lua_static cjson utf8proc mdns ${MATH_LIB} pthread)
    target_compile_options(fuzz_map_fields PRIVATE -fcommon)
    target_link_options(fuzz_map_fields PRIVATE -fsanitize=fuzzer)
    set_flat_output(fuzz_map_fields "${CMAKE_BINARY_DIR}")
    add_test(NAME fuzz.map_fields
             COMMAND $<TARGET_FILE:fuzz_map_fields> -runs=0
                     ${WB_FUZZ_CORPUS_DIR}/map_fields ${WB_FUZZ_CRASH_DIR})
    set_tests_properties(fuzz.map_fields PROPERTIES TIMEOUT 120)

    # The log viewer loading and playing a .wbv. The input is a plaintext
    # log.dat with an optional scripts.json in front of it; the target stores
    # both in a zip it builds in memory and hands it to
    # lv_screenLoadMapFromMemory, then plays, seeks back and reads the
    # results. Links like map_load, plus the log-viewer decode subset and the
    # link-only viewer stubs WinBoloUnitTests compiles for the same path.
    add_executable(fuzz_replay
        tests/fuzz/fuzz_replay.c
        tests/unit/test_stubs.c
        tests/unit/test_logviewer_stubs.c
        src/steam/steam_wrapper_stub.c
        src/common/prefs_doc.c
        src/common/prefs.c
        src/common/md5.c
        src/common/mp_diag_log.c
        # The console lines of the server and client code linked here
        # (wb_log_console).
        src/common/wb_log.c
        src/server/server_dedicated_log_path.c
        src/winbolonet/wbn_bearer.c
        src/winbolonet/wbn_country_cache.c
        src/winbolonet/wbn_news_parser.cpp
        src/winbolonet/wbn_prefs_sync.c
        src/bolo/transport_udp_client.c
        src/logviewer/screen.c
        src/logviewer/blocks.c
        src/logviewer/lv_attribution.c
        src/logviewer/lv_stats.c
        src/logviewer/snapshot.c
        src/logviewer/players.c
        src/logviewer/spec_seed_load.c
        src/logviewer/pillbox.c
        src/logviewer/bases.c
        src/logviewer/starts.c
        src/logviewer/shells.c
        src/logviewer/bolo_map.c
        src/logviewer/sounddist.c
        src/logviewer/allience.c
        src/logviewer/labels.c
        src/logviewer/util.c
        src/logviewer/global.c
        src/logviewer/clientmutex.c
        src/logviewer/dns.c
        src/logviewer/game_settings_blob.c)
    bolo_apply_include_rules(fuzz_replay unittests)
    target_include_directories(fuzz_replay PRIVATE
        src/gui/sdl3 src/server src src/winbolonet src/logviewer
        ${CMAKE_SOURCE_DIR}/tests/unit ${cjson_SOURCE_DIR})
    target_compile_definitions(fuzz_replay PRIVATE
        HAVE_SCREEN_C=1
        WINBOLO_VERSION="${WINBOLO_VERSION}"
        WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
        BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
        BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
        BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION})
    target_link_libraries(fuzz_replay PRIVATE
        bolo_static ${SERVER_LINK_GROUP} bot_brains_static
        SDL3::SDL3 minizip lua_static cjson utf8proc mdns ${MATH_LIB} pthread)
    target_compile_options(fuzz_replay PRIVATE -fcommon)
    target_link_options(fuzz_replay PRIVATE -fsanitize=fuzzer)
    set_flat_output(fuzz_replay "${CMAKE_BINARY_DIR}")
    add_test(NAME fuzz.replay
             COMMAND $<TARGET_FILE:fuzz_replay> -runs=0
                     ${WB_FUZZ_CORPUS_DIR}/replay ${WB_FUZZ_CRASH_DIR})
    set_tests_properties(fuzz.replay PROPERTIES TIMEOUT 120)

    # wbvsummary describing a .wbv (lvSummaryRun). The same input as
    # fuzz_replay, and seeded from its corpus, plus corpus/summary: inputs
    # that carry an attribution.trk, and map files for the tool's --map
    # (lvSummaryMapFile). Built from the tool's own source list
    # (wbvsummary.cmake), so it links what the tool links and nothing more:
    # no SDL, no bolo_static, no stubs.
    add_executable(fuzz_summary tests/fuzz/fuzz_summary.c)
    wbvsummary_add_sources(fuzz_summary "${CMAKE_SOURCE_DIR}")
    target_compile_options(fuzz_summary PRIVATE -fcommon)
    target_link_options(fuzz_summary PRIVATE -fsanitize=fuzzer)
    set_flat_output(fuzz_summary "${CMAKE_BINARY_DIR}")
    add_test(NAME fuzz.summary
             COMMAND $<TARGET_FILE:fuzz_summary> -runs=0
                     ${WB_FUZZ_CORPUS_DIR}/replay ${WB_FUZZ_CORPUS_DIR}/summary
                     ${WB_FUZZ_CRASH_DIR})
    set_tests_properties(fuzz.summary PROPERTIES TIMEOUT 120)

    # Tier 1 — the channel-mux frame parser (channelRecvFrame), the single
    # bounds-checked decode site the reliability rework collapsed every reliable
    # queue / carrier / chunker onto. bolo_static only, like the wire codecs.
    add_executable(fuzz_channel_frame tests/fuzz/fuzz_channel_frame.c)
    bolo_apply_include_rules(fuzz_channel_frame unittests)
    target_link_libraries(fuzz_channel_frame PRIVATE bolo_static SDL3::SDL3 ${MATH_LIB} pthread)
    target_compile_options(fuzz_channel_frame PRIVATE -fcommon)
    target_link_options(fuzz_channel_frame PRIVATE -fsanitize=fuzzer)
    set_flat_output(fuzz_channel_frame "${CMAKE_BINARY_DIR}")
    add_test(NAME fuzz.channel_frame
             COMMAND $<TARGET_FILE:fuzz_channel_frame> -runs=0
                     ${WB_FUZZ_CORPUS_DIR}/channel_frame ${WB_FUZZ_CRASH_DIR})
    set_tests_properties(fuzz.channel_frame PROPERTIES TIMEOUT 120)

    # Tier 1 — the voice segment parsers (voiceSegmentUnpackUp / UnpackDown),
    # the parse sites for everything carried on the best-effort CHANNEL_VOICE:
    # nothing upstream validates a voice segment, and the opus slice each parse
    # returns points into the caller's buffer. bolo_static only, like the wire
    # codecs.
    add_executable(fuzz_voice_segment tests/fuzz/fuzz_voice_segment.c)
    bolo_apply_include_rules(fuzz_voice_segment unittests)
    target_link_libraries(fuzz_voice_segment PRIVATE bolo_static SDL3::SDL3 ${MATH_LIB} pthread)
    target_compile_options(fuzz_voice_segment PRIVATE -fcommon)
    target_link_options(fuzz_voice_segment PRIVATE -fsanitize=fuzzer)
    set_flat_output(fuzz_voice_segment "${CMAKE_BINARY_DIR}")
    add_test(NAME fuzz.voice_segment
             COMMAND $<TARGET_FILE:fuzz_voice_segment> -runs=0
                     ${WB_FUZZ_CORPUS_DIR}/voice_segment ${WB_FUZZ_CRASH_DIR})
    set_tests_properties(fuzz.voice_segment PROPERTIES TIMEOUT 120)

    # Tier 1 — the key tokens in a scenario's popup, status line and
    # announcement (tutorialTokensSplit / tutorialTokensExpand): text from
    # whatever server the player joined, split and filled in on every
    # client. The parser alone, with no SDL and no renderer.
    add_executable(fuzz_tutorial_tokens
        tests/fuzz/fuzz_tutorial_tokens.c
        src/gui/sdl3/tutorial_tokens.c)
    bolo_apply_include_rules(fuzz_tutorial_tokens unittests)
    target_link_options(fuzz_tutorial_tokens PRIVATE -fsanitize=fuzzer)
    set_flat_output(fuzz_tutorial_tokens "${CMAKE_BINARY_DIR}")
    add_test(NAME fuzz.tutorial_tokens
             COMMAND $<TARGET_FILE:fuzz_tutorial_tokens> -runs=0
                     ${WB_FUZZ_CORPUS_DIR}/tutorial_tokens ${WB_FUZZ_CRASH_DIR})
    set_tests_properties(fuzz.tutorial_tokens PROPERTIES TIMEOUT 120)

    # The 3D view's glTF reader: a skin's .glb, which comes from Steam
    # Workshop, through the container, the JSON chunk (cJSON) and every
    # accessor, buffer view and node it names. Pure, no context; links the
    # 3D view's files with no GPU in them, as Scene3dExport does.
    add_executable(fuzz_gltf_read
        tests/fuzz/fuzz_gltf_read.c
        ${WINBOLO_SCENE3D_SOURCES}
        src/third_party/stb/stb_image_write_impl.c)
    target_include_directories(fuzz_gltf_read PRIVATE
        src/gui/sdl3 ${cjson_SOURCE_DIR})
    bolo_apply_include_rules(fuzz_gltf_read gui)
    target_link_libraries(fuzz_gltf_read PRIVATE cjson stb_image SDL3::SDL3
                          ${MATH_LIB})
    target_link_options(fuzz_gltf_read PRIVATE -fsanitize=fuzzer)
    set_flat_output(fuzz_gltf_read "${CMAKE_BINARY_DIR}")
    add_test(NAME fuzz.gltf_read
             COMMAND $<TARGET_FILE:fuzz_gltf_read> -runs=0
                     ${WB_FUZZ_CORPUS_DIR}/gltf_read ${WB_FUZZ_CRASH_DIR})
    set_tests_properties(fuzz.gltf_read PROPERTIES TIMEOUT 120)

    # Tier 1 — the bulk-transfer receive state machine (bulkParseStreamHeader +
    # bulkReceiverFeed), reassembling map download / resync / upload / preview
    # blobs off CHANNEL_BULK from wire-supplied, untrusted headers and bodies.
    # bolo_static only, like the wire codecs.
    add_executable(fuzz_bulk_transfer tests/fuzz/fuzz_bulk_transfer.c)
    bolo_apply_include_rules(fuzz_bulk_transfer unittests)
    target_link_libraries(fuzz_bulk_transfer PRIVATE bolo_static SDL3::SDL3 ${MATH_LIB} pthread)
    target_compile_options(fuzz_bulk_transfer PRIVATE -fcommon)
    target_link_options(fuzz_bulk_transfer PRIVATE -fsanitize=fuzzer)
    set_flat_output(fuzz_bulk_transfer "${CMAKE_BINARY_DIR}")
    add_test(NAME fuzz.bulk_transfer
             COMMAND $<TARGET_FILE:fuzz_bulk_transfer> -runs=0
                     ${WB_FUZZ_CORPUS_DIR}/bulk_transfer ${WB_FUZZ_CRASH_DIR})
    set_tests_properties(fuzz.bulk_transfer PROPERTIES TIMEOUT 120)

    # Tier 2 — full server dispatcher via the WB_FUZZ-gated seam. Links
    # server_static (which owns udp/udp_server_test_hooks.c, the file that
    # carries the seam).
    # test_stubs.c + the steam stub resolve the winbolonet / natPortMap /
    # frontend callbacks the server graph references but server_static doesn't
    # own — the same stub surface WinBoloUnitTests links.
    # The loose (non-library) sources WinBoloUnitTests compiles directly to
    # close the link: mpDiagLog, md5*, and the client transport
    # (transport_udp_client.c is NOT in bolo_static — client_sim/client_net in
    # the listen-server path reference it). Matching the unit-test set verbatim
    # keeps the link closure identical to a known-good target.
    add_executable(fuzz_server_dispatch
        tests/fuzz/fuzz_server_dispatch.c
        tests/unit/test_stubs.c
        src/steam/steam_wrapper_stub.c
        src/common/prefs_doc.c
        src/common/prefs.c
        src/common/md5.c
        src/common/mp_diag_log.c
        # The console lines of the server and client code linked here
        # (wb_log_console).
        src/common/wb_log.c
        src/server/server_dedicated_log_path.c
        src/winbolonet/wbn_bearer.c
        src/winbolonet/wbn_country_cache.c
        src/winbolonet/wbn_news_parser.cpp
        src/winbolonet/wbn_prefs_sync.c
        src/bolo/transport_udp_client.c)
    bolo_apply_include_rules(fuzz_server_dispatch unittests)
    # Same include set WinBoloUnitTests gives test_stubs.c (luabrainshandler.h
    # lives in src/gui/sdl3, etc.).
    target_include_directories(fuzz_server_dispatch PRIVATE
        src/gui/sdl3 src/server src src/winbolonet
        ${CMAKE_SOURCE_DIR}/tests/unit ${cjson_SOURCE_DIR})
    # Version/build defines the loose sources need (transport_udp_client.c
    # bakes BOLO_VERSION_* into its JOIN packet). Mirrors WinBoloUnitTests,
    # minus the test-only NETIMPAIR / wire-capture seams.
    target_compile_definitions(fuzz_server_dispatch PRIVATE
        HAVE_SCREEN_C=1
        WINBOLO_VERSION="${WINBOLO_VERSION}"
        WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
        BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
        BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
        BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION})
    target_link_libraries(fuzz_server_dispatch PRIVATE
        bolo_static ${SERVER_LINK_GROUP} bot_brains_static
        SDL3::SDL3 minizip lua_static cjson utf8proc mdns ${MATH_LIB} pthread)
    target_compile_options(fuzz_server_dispatch PRIVATE -fcommon)
    target_link_options(fuzz_server_dispatch PRIVATE -fsanitize=fuzzer)
    set_flat_output(fuzz_server_dispatch "${CMAKE_BINARY_DIR}")
    add_test(NAME fuzz.server_dispatch
             COMMAND $<TARGET_FILE:fuzz_server_dispatch> -runs=0
                     ${WB_FUZZ_CORPUS_DIR}/server_dispatch ${WB_FUZZ_CRASH_DIR})
    set_tests_properties(fuzz.server_dispatch PROPERTIES TIMEOUT 120)

    # Client snapshot target. Same link closure as the dispatcher (it drives
    # the client transport seam, which lives in transport_udp_client.c and
    # pulls the same client_sim / stub graph).
    add_executable(fuzz_client_snapshot
        tests/fuzz/fuzz_client_snapshot.c
        tests/unit/test_stubs.c
        src/steam/steam_wrapper_stub.c
        src/common/prefs_doc.c
        src/common/prefs.c
        src/common/md5.c
        src/common/mp_diag_log.c
        # The console lines of the server and client code linked here
        # (wb_log_console).
        src/common/wb_log.c
        src/server/server_dedicated_log_path.c
        src/winbolonet/wbn_bearer.c
        src/winbolonet/wbn_country_cache.c
        src/winbolonet/wbn_news_parser.cpp
        src/winbolonet/wbn_prefs_sync.c
        src/bolo/transport_udp_client.c)
    bolo_apply_include_rules(fuzz_client_snapshot unittests)
    target_include_directories(fuzz_client_snapshot PRIVATE
        src/gui/sdl3 src/server src src/winbolonet
        ${CMAKE_SOURCE_DIR}/tests/unit ${cjson_SOURCE_DIR})
    target_compile_definitions(fuzz_client_snapshot PRIVATE
        HAVE_SCREEN_C=1
        WINBOLO_VERSION="${WINBOLO_VERSION}"
        WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
        BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
        BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
        BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION})
    target_link_libraries(fuzz_client_snapshot PRIVATE
        bolo_static ${SERVER_LINK_GROUP} bot_brains_static
        SDL3::SDL3 minizip lua_static cjson utf8proc mdns ${MATH_LIB} pthread)
    target_compile_options(fuzz_client_snapshot PRIVATE -fcommon)
    target_link_options(fuzz_client_snapshot PRIVATE -fsanitize=fuzzer)
    set_flat_output(fuzz_client_snapshot "${CMAKE_BINARY_DIR}")
    add_test(NAME fuzz.client_snapshot
             COMMAND $<TARGET_FILE:fuzz_client_snapshot> -runs=0
                     ${WB_FUZZ_CORPUS_DIR}/client_snapshot ${WB_FUZZ_CRASH_DIR})
    set_tests_properties(fuzz.client_snapshot PROPERTIES TIMEOUT 120)

    # JOIN_ACCEPT target. Same link closure as the client snapshot target —
    # only the entry point differs (drives the join-handshake seam).
    add_executable(fuzz_join_accept
        tests/fuzz/fuzz_join_accept.c
        tests/unit/test_stubs.c
        src/steam/steam_wrapper_stub.c
        src/common/prefs_doc.c
        src/common/prefs.c
        src/common/md5.c
        src/common/mp_diag_log.c
        # The console lines of the server and client code linked here
        # (wb_log_console).
        src/common/wb_log.c
        src/server/server_dedicated_log_path.c
        src/winbolonet/wbn_bearer.c
        src/winbolonet/wbn_country_cache.c
        src/winbolonet/wbn_news_parser.cpp
        src/winbolonet/wbn_prefs_sync.c
        src/bolo/transport_udp_client.c)
    bolo_apply_include_rules(fuzz_join_accept unittests)
    target_include_directories(fuzz_join_accept PRIVATE
        src/gui/sdl3 src/server src src/winbolonet
        ${CMAKE_SOURCE_DIR}/tests/unit ${cjson_SOURCE_DIR})
    target_compile_definitions(fuzz_join_accept PRIVATE
        HAVE_SCREEN_C=1
        WINBOLO_VERSION="${WINBOLO_VERSION}"
        WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
        BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
        BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
        BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION})
    target_link_libraries(fuzz_join_accept PRIVATE
        bolo_static ${SERVER_LINK_GROUP} bot_brains_static
        SDL3::SDL3 minizip lua_static cjson utf8proc mdns ${MATH_LIB} pthread)
    target_compile_options(fuzz_join_accept PRIVATE -fcommon)
    target_link_options(fuzz_join_accept PRIVATE -fsanitize=fuzzer)
    set_flat_output(fuzz_join_accept "${CMAKE_BINARY_DIR}")
    add_test(NAME fuzz.join_accept
             COMMAND $<TARGET_FILE:fuzz_join_accept> -runs=0
                     ${WB_FUZZ_CORPUS_DIR}/join_accept ${WB_FUZZ_CRASH_DIR})
    set_tests_properties(fuzz.join_accept PROPERTIES TIMEOUT 120)

    # Stage the FetchContent-built shared libs next to the fuzz binaries so the
    # $ORIGIN RPATH resolves them at run time (these copies normally ride the
    # game/server targets, which a fuzz-only build doesn't produce). Mirrors
    # the WinBolo POST_BUILD copy. Every fuzz target links bolo_static, which
    # PUBLIC-links onnxruntime, so each gets that library too.
    add_custom_command(TARGET fuzz_wire_codec POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:fuzz_wire_codec>")
    add_custom_command(TARGET fuzz_channel_frame POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:fuzz_channel_frame>")
    add_custom_command(TARGET fuzz_bulk_transfer POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:fuzz_bulk_transfer>")
    add_custom_command(TARGET fuzz_server_dispatch POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:fuzz_server_dispatch>")
    add_custom_command(TARGET fuzz_client_snapshot POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:fuzz_client_snapshot>")
    add_custom_command(TARGET fuzz_join_accept POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:fuzz_join_accept>")
    add_custom_command(TARGET fuzz_replay POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:SDL3::SDL3>" "$<TARGET_FILE_DIR:fuzz_replay>")
    foreach(_fuzz_target
            fuzz_wire_codec fuzz_map_load fuzz_map_fields fuzz_replay
            fuzz_channel_frame fuzz_voice_segment fuzz_bulk_transfer
            fuzz_server_dispatch fuzz_client_snapshot fuzz_join_accept)
        winbolo_stage_onnxruntime(${_fuzz_target})
    endforeach()
endif()

endif() # iOS vs Desktop
