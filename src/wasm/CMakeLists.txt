###
# WinBolo Game Client WebAssembly Build
#
# Standalone CMake project — does not modify the main CMakeLists.txt.
# Usage:
#   cd winbolo
#   emcmake cmake -B build-wasm-game -S src/wasm
#   cmake --build build-wasm-game
#
# Output: build-wasm-game/winbolo.html, winbolo.js, winbolo.wasm, winbolo.data,
# plus js/relay.js and img/ copied from web/
#
# Serve locally with: python3 src/wasm/serve_isolated.py build-wasm-game
# The build uses threads, which need the COOP/COEP headers that
# python3 -m http.server cannot send.

cmake_minimum_required(VERSION 3.18)

set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE INTERNAL "")

project(WinBoloWasm C CXX)

set(CMAKE_C_STANDARD 99)
set(CMAKE_CXX_STANDARD 17)

# Repo root (2 levels up from this CMakeLists.txt: wasm/ -> src/ -> repo)
get_filename_component(REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(SRC_ROOT "${REPO_ROOT}/src")
set(DATA_DIR "${REPO_ROOT}/data")

include(${REPO_ROOT}/cmake/bolo_lib.cmake)
include(${REPO_ROOT}/cmake/bolo_heights.cmake)
include(${REPO_ROOT}/cmake/bolo_version.cmake)

# The WebGPU test and developer modes: the test triangle (?gpu0), the test
# scenes (?gpu1), Scene3dShot's pictures and the other ?gpu3d settings, and
# the shader test (?shadertest=1, webshader.html). Off, none of their code,
# data or page handling is built; the player's 3D view needs none of them.
option(WINBOLO_WEB_GPU_TESTS
       "Build the web client's WebGPU test pages and developer page parameters"
       OFF)

###
# Fetch dependencies (same versions as main build)
#

# Tell SDL3_ttf to build freetype from source
set(SDLTTF_VENDORED ON CACHE BOOL "" FORCE)

include(FetchContent)
FetchContent_Declare(sdl3
    GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
    GIT_TAG        release-3.4.22
)
FetchContent_Declare(sdl3_ttf
    GIT_REPOSITORY https://github.com/libsdl-org/SDL_ttf.git
    GIT_TAG        release-3.2.2
)
# The same release the desktop and iOS builds pin (CMakeLists.txt). The
# docking branch head moves, and a reconfigure that fetched a newer one
# dropped names the shared ImGui code still uses.
FetchContent_Declare(imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        v1.93.1-docking
    GIT_SHALLOW    TRUE
)
FetchContent_Declare(lua
    GIT_REPOSITORY https://github.com/walterschell/Lua.git
    GIT_TAG        v5.4.7
)
FetchContent_Declare(zlib
    GIT_REPOSITORY https://github.com/madler/zlib.git
    GIT_TAG        v1.4
)
FetchContent_Declare(cjson
    GIT_REPOSITORY https://github.com/DaveGamble/cJSON.git
    GIT_TAG        v1.7.19
    GIT_SHALLOW    TRUE
    SYSTEM
    EXCLUDE_FROM_ALL
)
FetchContent_Declare(opus
    GIT_REPOSITORY https://github.com/xiph/opus.git
    GIT_TAG        v1.6.1
    GIT_SHALLOW    TRUE
    SYSTEM
    EXCLUDE_FROM_ALL
)

# Disable all test/example targets from dependencies
# zlib 1.4 builds a shared library, its tests (which join ctest) and
# install rules unless told not to; only zlibstatic is linked.
set(ZLIB_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(ZLIB_BUILD_SHARED OFF CACHE BOOL "" FORCE)
set(ZLIB_INSTALL OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(CJSON_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(ENABLE_CJSON_TEST OFF CACHE BOOL "" FORCE)
set(ENABLE_CJSON_INSTALL OFF CACHE BOOL "" FORCE)
set(ENABLE_CJSON_UNINSTALL OFF CACHE BOOL "" FORCE)

# libopus — voice codec, static only (Emscripten has no shared libs anyway).
set(OPUS_BUILD_SHARED_LIBRARY OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
# Emscripten's toolchain reports CMAKE_SYSTEM_PROCESSOR=x86 (it advertises a
# 32-bit host so projects can detect bitness), which puts Opus on its x86
# branch: it probes for SSE/AVX intrinsics and, if it finds any, compiles the
# runtime CPU-detection path that calls cpuid. wasm has neither, so pin every
# x86 path off and take the plain C implementation.
set(OPUS_X86_MAY_HAVE_SSE OFF CACHE BOOL "" FORCE)
set(OPUS_X86_MAY_HAVE_SSE2 OFF CACHE BOOL "" FORCE)
set(OPUS_X86_MAY_HAVE_SSE4_1 OFF CACHE BOOL "" FORCE)
set(OPUS_X86_MAY_HAVE_AVX2 OFF CACHE BOOL "" FORCE)
set(OPUS_X86_PRESUME_SSE OFF CACHE BOOL "" FORCE)
set(OPUS_X86_PRESUME_SSE2 OFF CACHE BOOL "" FORCE)
set(OPUS_X86_PRESUME_SSE4_1 OFF CACHE BOOL "" FORCE)
set(OPUS_X86_PRESUME_AVX2 OFF CACHE BOOL "" FORCE)

# Bot brain thinks run on the bot worker pool's threads. Emscripten links
# shared memory only when every object is built with -pthread, so these come
# before the dependencies are added: SDL3, SDL3_ttf, ImGui, Lua, zlib, cJSON,
# Opus and every target below all compile with it.
set(SDL_PTHREADS ON CACHE BOOL "" FORCE)
add_compile_options(-pthread)
add_link_options(-pthread)

FetchContent_MakeAvailable(sdl3 sdl3_ttf imgui lua zlib cjson opus)
include(${REPO_ROOT}/cmake/bolo_zlib.cmake)
bolo_zlib_use_configured_zconf()

# zstd: bolo_static links libzstd_static (brain_record_io.c and brain_pack.c
# include zstd.h). The same release and switches as the root CMakeLists.txt:
# static only, no programs, no tests, no legacy formats, no worker threads.
FetchContent_Declare(zstd
    GIT_REPOSITORY https://github.com/facebook/zstd.git
    GIT_TAG        v1.5.7
    GIT_SHALLOW    TRUE
    SOURCE_SUBDIR  build/cmake
    SYSTEM
    EXCLUDE_FROM_ALL
)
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
target_include_directories(libzstd_static SYSTEM INTERFACE "$<BUILD_INTERFACE:${zstd_SOURCE_DIR}/lib>")

###
# nanosvg — header-only SVG parser/rasterizer (vendored)
#
add_library(nanosvg STATIC ${SRC_ROOT}/third_party/nanosvg/nanosvg_impl.c)
target_include_directories(nanosvg SYSTEM PUBLIC ${SRC_ROOT}/third_party/nanosvg)
target_compile_options(nanosvg PRIVATE -Wno-unused-function)

# stb_image — header-only image loader (vendored)
add_library(stb_image STATIC ${SRC_ROOT}/third_party/stb/stb_image_impl.c)
target_include_directories(stb_image SYSTEM PUBLIC ${SRC_ROOT}/third_party/stb)
target_compile_options(stb_image PRIVATE -Wno-unused-function)

# utf8proc — Unicode normalization + property tables (vendored, MIT)
add_library(utf8proc STATIC ${SRC_ROOT}/third_party/utf8proc/utf8proc.c)
target_include_directories(utf8proc SYSTEM PUBLIC ${SRC_ROOT}/third_party/utf8proc)
target_compile_definitions(utf8proc PUBLIC UTF8PROC_STATIC=1)

###
# minizip (from zlib contrib)
#
add_library(minizip STATIC
    ${zlib_SOURCE_DIR}/contrib/minizip/zip.c
    ${zlib_SOURCE_DIR}/contrib/minizip/unzip.c
    ${zlib_SOURCE_DIR}/contrib/minizip/ioapi.c
)
target_include_directories(minizip PUBLIC ${zlib_SOURCE_DIR}/contrib/minizip)
target_link_libraries(minizip PUBLIC zlibstatic)

###
# ImGui backends (SDL3 + SDL Renderer)
#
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
# ImGui's debug tools are for Debug builds only, as in the top-level
# CMakeLists.txt: their "Programmer error" box has an Item Picker button that
# stops the program with a breakpoint.
target_compile_definitions(imgui_backends PUBLIC
    $<$<NOT:$<CONFIG:Debug>>:IMGUI_DISABLE_DEBUG_TOOLS>)

###
# bolo_static — the bulk of the bolo source set as a single static lib.
# transport_udp_client.c stays per-target (HAVE_STEAM-divergent);
# nat_portmap.c isn't referenced by the wasm build.
#
add_subdirectory(${REPO_ROOT}/src/bolo ${CMAKE_BINARY_DIR}/bolo_static)
add_subdirectory(${REPO_ROOT}/src/server ${CMAKE_BINARY_DIR}/server_static)
# The scenario runtime, for a practice game's in-page server: it runs the mods
# in data/mods and the script beside a scripted map in data/maps, as desktop
# single player does. Its minizip, cJSON and Lua targets are declared above.
add_subdirectory(${REPO_ROOT}/src/scenario_io ${CMAKE_BINARY_DIR}/scenario_io_static)
add_subdirectory(${REPO_ROOT}/src/scenario ${CMAKE_BINARY_DIR}/scenario_static)
add_subdirectory(${REPO_ROOT}/brains ${CMAKE_BINARY_DIR}/bot_brains_static)

set(BOLO_SOURCES
    ${SRC_ROOT}/bolo/transport_udp_client.c
)

# Server modules (used by client too).
# server_sim.c + servermessages.c come from server_sim_static.
# threads.c (or threads_wasm.c here) comes from threads_static.
# server_static (the dedicated-server runtime: transport_udp_server.c,
# NAT/tracker/WBN bring-up) is NOT linked — the wasm client can't host.
# server_stubs.c + server_stubs_wasm.c cover the server-side symbols the
# shared sim/dialogs reference; serverInstanceStartup is a local-only stub
# in server_stubs_wasm.c, matching the iOS/Android/BrainTest clients.
# The round recorder comes from server_round_log_static: it records a
# practice game's rounds for the lobby's replay, as on desktop single player.
set(SERVER_SOURCES
    ${SRC_ROOT}/server/geolookup.c
    ${SRC_ROOT}/server/server_stubs.c
)

# Map editor sources reachable from shared dialogs (map chooser pulls in
# the procedural generator's imgui controls; mapgen.c/mapgen_maze.c come
# in via bolo_static).
set(MAPEDITOR_SOURCES
    ${SRC_ROOT}/mapeditor/mapgen_imgui.cpp
)

# WinBoloNet — replaced by a no-op stub (libcurl not available in Emscripten)
set(WBN_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/winbolonet_wasm.c)

# GUI sources (SDL3) — excluding files we replace (winbolo.c, gamefront.c, sound.c, netclient.c, clientmutex.c, dns_lookups.c)
set(GUI_SOURCES
    ${SRC_ROOT}/gui/ui_mode.c
    ${SRC_ROOT}/gui/visibility_presets.c
    ${SRC_ROOT}/gui/scn_panel_prefs.c
    ${SRC_ROOT}/gui/sdl3/sdl3imgui.cpp
    ${SRC_ROOT}/gui/sdl3/players_panel.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_report_player.cpp
    ${SRC_ROOT}/gui/sdl3/imgui_steam_nav.cpp
    ${SRC_ROOT}/gui/sdl3/sdl3imgui_tablet.cpp
    # The scenario panel's display list and a scenario's map markers.
    # sdl3imgui.cpp above calls the drawer, and sdl3draw.c and
    # overview_view.cpp below both call the marker, so this target needs
    # them to link whether or not it has a slot of its own to draw the
    # panel in yet.
    ${SRC_ROOT}/gui/sdl3/scenario_panel_draw.cpp
    ${SRC_ROOT}/gui/sdl3/scenario_marker.c
    ${SRC_ROOT}/gui/sdl3/luabrainshandler.c
    ${SRC_ROOT}/gui/sdl3/minimap_render.c
    ${SRC_ROOT}/gui/sdl3/cursor.c
    ${SRC_ROOT}/gui/sdl3/flags.c
    ${SRC_ROOT}/gui/sdl3/dialog_backend.c
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_welcome.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_mapchooser.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_udpsetup.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_gamebrowser.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_setname.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_trackersetup.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_winbolonet.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_messagebox.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_tutorial_overlay.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_keycap.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_nav_outline.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_lobby.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/lobby/lobby_assets.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/lobby/lobby_chat.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/lobby/lobby_chat_select.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/lobby/lobby_settings.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/lobby/lobby_settings_panel.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/lobby/lobby_status.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/lobby/lobby_players.cpp
    # lobby_players.cpp calls the Bot Host inside the client; the web client
    # runs no bots, so it takes the stubs (bothost_embed.h).
    ${SRC_ROOT}/bothost/bothost_embed_stub.c
    # bothost_optout.c is the Max bots text the lobby reads and
    # saves; it has no system calls, so every client compiles it.
    ${SRC_ROOT}/bothost/bothost_optout.c
    ${SRC_ROOT}/gui/sdl3/dialogs/lobby/lobby_map_preview.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/lobby/lobby_commands.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/lobby/lobby_recap.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/lobby/lobby_reel.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/lobby/lobby_chooser.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/lobby/lobby_scenario_chooser.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/lobby/lobby_wbn_maps.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_settings.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_keysetup.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_deck_pause.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_keyboard.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_quickchat.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/imgui_about.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/dialog_footer.cpp
    ${SRC_ROOT}/gui/sdl3/dialogs/dialog_quit.cpp
    ${SRC_ROOT}/gui/sdl3/map_preview_popup.cpp
    ${SRC_ROOT}/gui/sdl3/lobby_start_list.cpp
    ${SRC_ROOT}/gui/sdl3/map_preview_view.cpp
    ${SRC_ROOT}/gui/sdl3/overview_camera.cpp
    ${SRC_ROOT}/gui/sdl3/overview_fog.cpp
    ${SRC_ROOT}/gui/sdl3/overview_hud_layout.cpp
    ${SRC_ROOT}/gui/sdl3/hud_chat.cpp
    ${SRC_ROOT}/gui/sdl3/hud_chat_line.cpp
    ${SRC_ROOT}/gui/sdl3/overview_view.cpp
    ${SRC_ROOT}/gui/sdl3/wbn_map_source.cpp
    ${SRC_ROOT}/gui/sdl3/wb_theme.cpp
    ${SRC_ROOT}/gui/sdl3/bg_game.c
    ${SRC_ROOT}/gui/sdl3/mapview.c
    ${SRC_ROOT}/gui/sdl3/mapview_overlay.c
    # The colours a square is filled with once it is drawn too small for its
    # sprite, and the shapes drawn on top of them. minimap_render.c,
    # map_preview_view.cpp, overview_view.cpp and mapview_overlay.c above all
    # call into these. map_markers.c builds its disc from ring_band.c, which
    # this target already has.
    ${SRC_ROOT}/gui/sdl3/map_colours.c
    ${SRC_ROOT}/gui/sdl3/window_colours.c
    ${SRC_ROOT}/gui/sdl3/map_markers.c
    ${SRC_ROOT}/gui/sdl3/map_terrain.c
    ${SRC_ROOT}/gui/sdl3/sprite_positions.c
    ${SRC_ROOT}/gui/sdl3/tileloader.c
    ${SRC_ROOT}/gui/sdl3/skin_source.c
    ${SRC_ROOT}/gui/sdl3/skin_scene3d.c
    ${SRC_ROOT}/gui/sdl3/gfx_settings.c
    # The 3D quality and its Custom values in the preferences, read and
    # written under the desktop's keys (view3d_prefs.inc).
    ${SRC_ROOT}/gui/sdl3/view3d_detail.c
    ${SRC_ROOT}/gui/sdl3/sdl3draw.c
    ${SRC_ROOT}/gui/sdl3/newswire_slide.c
    ${SRC_ROOT}/gui/sdl3/sdl3draw_status.c
    ${SRC_ROOT}/gui/sdl3/tank_label.c
    ${SRC_ROOT}/gui/sdl3/tank_label_live.c
    ${SRC_ROOT}/gui/sdl3/sdl_bmp.c
    ${SRC_ROOT}/gui/sdl3/input.c
    ${SRC_ROOT}/gui/sdl3/input_touch.c
    ${SRC_ROOT}/gui/sdl3/input_joystick.c
    ${SRC_ROOT}/gui/sdl3/input_gamepad.c
    ${SRC_ROOT}/gui/sdl3/glyphs.c
    # Smart-ping pie menu and markers, and the icon loader they share with
    # the log viewer's replay draw. sdl3draw.c calls into both.
    ${SRC_ROOT}/gui/sdl3/ping_overlay.cpp
    ${SRC_ROOT}/gui/sdl3/ping_icons.c
    ${SRC_ROOT}/gui/sdl3/ping_marker.c
    ${SRC_ROOT}/gui/sdl3/ring_band.c
    ${SRC_ROOT}/gui/sdl3/build_cursor.c
    ${SRC_ROOT}/gui/sdl3/tutorial_text.c
    ${SRC_ROOT}/gui/sdl3/tutorial_tokens.c
    ${SRC_ROOT}/gui/sdl3/lang.c
    # The words the lobby's rules popup describes a rule's value in.
    ${SRC_ROOT}/gui/sdl3/sim_rules_phrase.c
)

# Log viewer sources — the .wbv decoder, its block-grid renderer and the
# embedded reel host (lv_embed.c). The modal viewer, the spectator host and
# every ImGui panel of the viewer's own are left out; lv_embed_stubs.c (listed
# below) resolves what the decoder still calls back into.
#
# Never add here:
#   logviewer.c, main.c   - the modal viewer / spectator host and the
#                           standalone entry point. lv_embed.c is the half of
#                           the host that every build needs; logviewer.c drags
#                           in the viewer's menus, dialogs and comments panel.
#   clientmutex.c, dns.c,
#   platform/platform_config.c,
#   platform/platform_dialogs.c
#                         - desktop drivers, replaced by the wasm variants
#                           under src/logviewer/wasm listed below.
#   bolo_shim.c           - maps bolo names onto lv_* bodies for the
#                           standalone viewer's copy of mapview.c; it would
#                           collide with src/bolo's own definitions here.
#   imgui_main_menu.cpp, imgui_dialogs.cpp, imgui_comments.cpp,
#   imgui_logviewer_menu.cpp
#                         - reach WinBolo.net through http.c, which carries a
#                           hard #error under Emscripten because it embeds the
#                           WBN signing key. Not ported, not stubbed into the
#                           UI: the web build has no comments panel.
#
# src/logviewer/wasm/clientmutex_wasm.c and dns_wasm.c do not collide with
# src/wasm/clientmutex_wasm.c and dns_wasm.c already in this target: the
# logviewer pair defines lv_clientMutex* / lv_dns*, the client pair defines
# clientMutex* / dnsLookups*. Nothing is shared between them.
set(LOGVIEWER_SOURCES
    # Host bring-up, replay driver and the embedded reel API
    ${SRC_ROOT}/logviewer/lv_embed.c
    # No-op bodies for the viewer surface the embed does not compile; shared
    # with the iOS client
    ${SRC_ROOT}/logviewer/lv_embed_stubs.c
    # The scenario panels over the reel's picture (lv_scn_overlay.h)
    ${SRC_ROOT}/logviewer/lv_scn_overlay.cpp
    # Log container: zip/zlib member access and the snapshot index
    ${SRC_ROOT}/logviewer/blocks.c
    ${SRC_ROOT}/logviewer/lv_attribution.c
    ${SRC_ROOT}/logviewer/snapshot.c
    # Decode + screen assembly
    ${SRC_ROOT}/logviewer/screen.c
    ${SRC_ROOT}/logviewer/spec_seed_load.c
    # The spectator seed and record routing lv_embed.c's embedded spectator
    # calls; nothing in the web client spectates, but lv_embed.c links it.
    ${SRC_ROOT}/logviewer/lv_spec_feed.c
    # Replayed world model
    ${SRC_ROOT}/logviewer/players.c
    ${SRC_ROOT}/logviewer/shells.c
    ${SRC_ROOT}/logviewer/allience.c
    ${SRC_ROOT}/logviewer/pillbox.c
    ${SRC_ROOT}/logviewer/bases.c
    ${SRC_ROOT}/logviewer/bolo_map.c
    ${SRC_ROOT}/logviewer/starts.c
    ${SRC_ROOT}/logviewer/labels.c
    ${SRC_ROOT}/logviewer/messages.c
    ${SRC_ROOT}/logviewer/sounddist.c
    ${SRC_ROOT}/logviewer/global.c
    ${SRC_ROOT}/logviewer/util.c
    # Tile renderer. game_view_stubs.c covers the standalone-only game view
    # that draw.c calls when LogViewerState::gameView is set — never in an
    # embed, which leaves it FALSE.
    ${SRC_ROOT}/logviewer/draw.c
    # draw.c's way to the game's sprite drawers in mapview.c, which this
    # target already compiles for the game.
    ${SRC_ROOT}/logviewer/lv_mapdraw.c
    ${SRC_ROOT}/logviewer/game_view_stubs.c
    # Platform drivers, wasm variants
    ${SRC_ROOT}/logviewer/wasm/clientmutex_wasm.c
    ${SRC_ROOT}/logviewer/wasm/dns_wasm.c
    ${SRC_ROOT}/logviewer/wasm/platform_config_wasm.c
    ${SRC_ROOT}/logviewer/wasm/platform_dialogs_wasm.c
)

# WASM replacement sources
set(WASM_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/main_wasm.c
    ${CMAKE_CURRENT_SOURCE_DIR}/gamefront_wasm.c
    ${CMAKE_CURRENT_SOURCE_DIR}/clientmutex_wasm.c
    ${CMAKE_CURRENT_SOURCE_DIR}/dns_wasm.c
    ${CMAKE_CURRENT_SOURCE_DIR}/server_stubs_wasm.c
    ${CMAKE_CURRENT_SOURCE_DIR}/gui_stubs_wasm.c
    ${CMAKE_CURRENT_SOURCE_DIR}/sound_wasm.c
    ${CMAKE_CURRENT_SOURCE_DIR}/prefs_bridge_wasm.c
    # The recap reel's WinBolo.net round-log source. http.c (libcurl + signing
    # key) stays excluded here too; this drives the page's fetch() instead, and
    # without suspending the C stack, since the reel polls it mid-frame.
    ${CMAKE_CURRENT_SOURCE_DIR}/round_log_fetch_wasm.c
    # The game finder's internet list: the page fetches /api/v1/games and the
    # finder polls for the reply each frame; wbn_serverlist.c parses it, with
    # its http.c fetch compiled out here.
    ${CMAKE_CURRENT_SOURCE_DIR}/finder_wasm.c
    # The page's WebGPU device, SDL's GPU functions on WebGPU (sdl_gpu_web.h)
    # and the page canvas they show on.
    ${CMAKE_CURRENT_SOURCE_DIR}/webgpu_device.c
    ${CMAKE_CURRENT_SOURCE_DIR}/sdl_gpu_web.c
    ${CMAKE_CURRENT_SOURCE_DIR}/web_gpu_refusal.c
    ${CMAKE_CURRENT_SOURCE_DIR}/webgpu_page.c
    # The 3D view the player switches on in a game (web3d.c) and what is
    # drawn over it (web3d_imgui.cpp), with its sources in SCENE3D_SOURCES
    # below.
    ${CMAKE_CURRENT_SOURCE_DIR}/web3d.c
    ${CMAKE_CURRENT_SOURCE_DIR}/web3d_imgui.cpp
    ${SRC_ROOT}/winbolonet/wbn_serverlist.c
    ${SRC_ROOT}/steam/steam_wrapper_stub.c
    ${SRC_ROOT}/common/sentry_integration.c
    ${SRC_ROOT}/common/wb_log.c
    ${SRC_ROOT}/common/md5.c
    ${SRC_ROOT}/common/mp_diag_log.c
    # Cloud-prefs sync: the document store and the pure decision/PUT-body
    # logic. http.c (libcurl + signing key) stays excluded — prefs_bridge_wasm.c
    # supplies the fetch()-backed transport instead.
    ${SRC_ROOT}/common/prefs.c
    ${SRC_ROOT}/common/prefs_doc.c
    ${SRC_ROOT}/winbolonet/wbn_prefs_sync.c
    # Shared client-frontend cores called by both desktop and web (the
    # connect/landing contract and the per-tick step live here so they cannot
    # drift per platform).
    ${SRC_ROOT}/client_frontend/client_frontend_connect.c
    ${SRC_ROOT}/client_frontend/client_frontend_tick.c
    ${SRC_ROOT}/client_frontend/client_frontend_cpu.c
    # The System Info window's graphics card rows: none on the web.
    ${SRC_ROOT}/gui/sdl3/gpu_usage.c
    ${SRC_ROOT}/client_frontend/frame_pacing.c
    ${SRC_ROOT}/client_frontend/client_frontend_pause.c
    ${SRC_ROOT}/client_frontend/client_frontend_pause_control.c
    ${SRC_ROOT}/client_frontend/client_frontend_common.c
    # The single-player lobby seeding the practice start shares with the
    # desktop's single-player start.
    ${SRC_ROOT}/client_frontend/client_frontend_sp.c
    # The saved mute list, kept in localStorage here, and its application
    # to a game's players.
    ${SRC_ROOT}/client_frontend/mute_list.c
    ${SRC_ROOT}/client_frontend/mute_session.c
    # The address of WinBolo.net's report form for a player.
    ${SRC_ROOT}/client_frontend/report_link.c
    # Voice: the Opus wrappers and the client voice runtime, shared with the
    # desktop build. voice_wasm.c is this platform's half of voice_backend.h,
    # standing in for gui/sdl3/voice.c.
    ${SRC_ROOT}/client_frontend/voice_core.c
    ${SRC_ROOT}/client_frontend/voice_client.c
    ${CMAKE_CURRENT_SOURCE_DIR}/voice_wasm.c
    # The windowSetVoice* / windowGetVoice* settings functions, one body for
    # the desktop, iOS and the web. WINBOLO_VOICE_AEC is not set here, so its
    # echo-cancel half stays out.
    ${SRC_ROOT}/gui/sdl3/voice_settings.c
)

# The 3D view: the files of the desktop's scene3d library (SCENE3D_SOURCES
# in the top CMakeLists.txt, which this project cannot read, so they are
# listed again here) except scene3d_marks.c, and two more at the end. They
# take sdl_gpu_web.h ahead of everything, and the WGSL shaders in place of
# the desktop's (SCENE3D_SHADERS_WGSL, scene3d_shaders_wgsl.inc).
set(SCENE3D_DIR ${SRC_ROOT}/gui/sdl3/scene3d)
set(SCENE3D_SOURCES
    ${SCENE3D_DIR}/scene3d_gpu.c
    ${SCENE3D_DIR}/scene3d_gpu_plain.c
    ${SCENE3D_DIR}/scene3d_view.c
    ${SCENE3D_DIR}/scene3d_view_snapshot.c
    ${SCENE3D_DIR}/scene3d_mesh.c
    ${SCENE3D_DIR}/scene3d_models.c
    ${SCENE3D_DIR}/scene3d_ground.c
    ${SCENE3D_DIR}/scene3d_entities.c
    ${SCENE3D_DIR}/scene3d_camera.c
    ${SCENE3D_DIR}/scene3d_inset.c
    ${SCENE3D_DIR}/scene3d_compass.c
    ${SCENE3D_DIR}/scene3d_handover.c
    ${SCENE3D_DIR}/scene3d_overhead.c
    ${SCENE3D_DIR}/scene3d_death_hold.c
    ${SCENE3D_DIR}/scene3d_window.c
    ${SCENE3D_DIR}/scene3d_freecam.c
    ${SCENE3D_DIR}/scene3d_reveal.c
    ${SCENE3D_DIR}/scene3d_flags.c
    ${SCENE3D_DIR}/scene3d_swell.c
    ${SCENE3D_DIR}/scene3d_tree_wind.c
    ${SCENE3D_DIR}/scene3d_flood.c
    ${SCENE3D_DIR}/scene3d_swamp.c
    ${SCENE3D_DIR}/scene3d_settle.c
    ${SCENE3D_DIR}/scene3d_overlay.c
    ${SCENE3D_DIR}/scene3d_gltf.c
    ${SCENE3D_DIR}/scene3d_skin.c
    ${SCENE3D_DIR}/scene3d_skin_share.c
    ${SCENE3D_DIR}/scene3d_look.c
    ${SCENE3D_DIR}/scene3d_pieces.c
    ${SCENE3D_DIR}/scene3d_chimney.c
    ${SCENE3D_DIR}/scene3d_world_clock.c
    ${SCENE3D_DIR}/scene3d_prep.c
    ${SCENE3D_DIR}/scene3d_shared_table.c
    ${SCENE3D_DIR}/scene3d_maker.c
    ${SCENE3D_DIR}/scene3d_detail.c
    ${SCENE3D_DIR}/scene3d_vram.c
    ${SCENE3D_DIR}/scene3d_photo.c
    # The skin's models for a view, as the desktop game's view has them.
    ${SRC_ROOT}/gui/sdl3/scene3d_skin_host.c
    # scene3d_gltf.c's writer, and Scene3dShot's pictures where it is built.
    ${SRC_ROOT}/third_party/stb/stb_image_write_impl.c
)

# The WebGPU test and developer modes (WINBOLO_WEB_GPU_TESTS above):
#   shadertest_wasm.c   the 3D view's shaders as GLSL ES 3.00 for the
#                       page's shader test (?shadertest=1, js/webshader.js)
#   webgpu_triangle.c   a test triangle under the game's canvas (?gpu0)
#   webgpu_test.c       test scenes drawn with SDL's GPU functions (?gpu1),
#                       with tests/sdl_gpu_web/gputest.c
#   scene3d_shot.c      Scene3dShot, which draws a fixed scene for comparing
#                       a picture with the desktop's (?gpu3d=shot:...;
#                       web3d.c calls its main, renamed)
set(WEB_GPU_TEST_SOURCES)
if(WINBOLO_WEB_GPU_TESTS)
    set(WEB_GPU_TEST_SOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/shadertest_wasm.c
        ${CMAKE_CURRENT_SOURCE_DIR}/webgpu_triangle.c
        ${CMAKE_CURRENT_SOURCE_DIR}/webgpu_test.c
        ${REPO_ROOT}/tests/sdl_gpu_web/gputest.c
        ${SRC_ROOT}/tools/scene3d_shot.c)
endif()

###
# Build the WASM executable
#
add_executable(winbolo
    ${BOLO_SOURCES}
    ${SERVER_SOURCES}
    ${WBN_SOURCES}
    ${GUI_SOURCES}
    ${MAPEDITOR_SOURCES}
    ${LOGVIEWER_SOURCES}
    ${WASM_SOURCES}
    ${SCENE3D_SOURCES}
    ${WEB_GPU_TEST_SOURCES}
)

target_include_directories(winbolo PRIVATE
    ${SRC_ROOT}/gui/sdl3
    ${SRC_ROOT}/gui/sdl3/dialogs
    ${SRC_ROOT}/gui
    ${SRC_ROOT}/server
    ${SRC_ROOT}/mapeditor
    ${SRC_ROOT}/winbolonet
    ${SRC_ROOT}/client_frontend
    ${cjson_SOURCE_DIR}
    ${SRC_ROOT}/third_party/imgui_markdown
    # Listed after src/gui so a GUI translation unit's "tiles.h" / "positions.h"
    # still resolves to its own; the log viewer's copies of those names reach
    # its TUs through the including file's own directory.
    ${SRC_ROOT}/logviewer
    ${SRC_ROOT}/logviewer/imgui
    ${SRC_ROOT}/logviewer/platform
)
bolo_apply_include_rules(winbolo gui)
# bg_game.c reaches into a privatised setTeam setter for the dev-mode
# lobby-background animation; mirror the main build's per-file grant.
# server_stubs_wasm.c's local-only serverInstanceStartup calls
# serverSimApplyInstanceConfig, declared in internal/server_sim_lifecycle.h.
bolo_grant_internal_source_access(winbolo
    ${SRC_ROOT}/bolo/transport_udp_client.c
    ${SRC_ROOT}/gui/sdl3/bg_game.c
    ${CMAKE_CURRENT_SOURCE_DIR}/server_stubs_wasm.c)

target_compile_definitions(winbolo PRIVATE
    _GNU_SOURCE
    USE_64WITH32
    HAVE_SCREEN_C=1
    WINBOLO_VERSION="${WINBOLO_VERSION}"
    WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
    WINBOLO_GIT_HASH="${WINBOLO_GIT_HASH}"
    WINBOLO_BUILD_DATE="${WINBOLO_BUILD_DATE}"
    WINBOLO_BUILD_YEAR="${WINBOLO_BUILD_YEAR}"
    BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
    BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
    BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION}
    # Lights up the settings dialog's voice block, which compiles into this
    # target too.
    WINBOLO_VOICE=1
    # The network-impairment hooks are for the loopback tests only; every
    # shipping target keeps them compiled out.
    WB_ENABLE_NETIMPAIR=0
)
target_compile_options(winbolo PRIVATE -Werror=undef -fno-common -include sys/types.h)
target_link_options(winbolo PRIVATE "LINKER:--allow-multiple-definition")
if(WINBOLO_WEB_GPU_TESTS)
    # The page parameters of the test and developer modes, read before the
    # game starts and replaces the page's address.
    target_compile_definitions(winbolo PRIVATE WINBOLO_WEB_GPU_TESTS=1)
    target_link_options(winbolo PRIVATE
        "SHELL:--pre-js ${CMAKE_CURRENT_SOURCE_DIR}/web_gpu_tests.js")
    set_property(TARGET winbolo APPEND PROPERTY
        LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/web_gpu_tests.js")
endif()

# WebGPU through Emscripten's emdawnwebgpu port (webgpu.h and its JS
# library), which the SDK fetches into its cache on first use. Only the
# files that include webgpu.h need its headers; the link takes its library.
# A file that calls SDL's GPU functions takes sdl_gpu_web.h ahead of
# everything else, which sends the calls to sdl_gpu_web.c.
set(_webgpu_port "--use-port=emdawnwebgpu:cpp_bindings=false")
set(_sdl_gpu_web "-include;${CMAKE_CURRENT_SOURCE_DIR}/sdl_gpu_web.h")
set_source_files_properties(
    ${CMAKE_CURRENT_SOURCE_DIR}/webgpu_device.c
    ${CMAKE_CURRENT_SOURCE_DIR}/webgpu_triangle.c
    ${CMAKE_CURRENT_SOURCE_DIR}/sdl_gpu_web.c
    ${CMAKE_CURRENT_SOURCE_DIR}/webgpu_page.c
    PROPERTIES COMPILE_OPTIONS "${_webgpu_port}")
set_source_files_properties(
    ${CMAKE_CURRENT_SOURCE_DIR}/webgpu_test.c
    ${REPO_ROOT}/tests/sdl_gpu_web/gputest.c
    PROPERTIES COMPILE_OPTIONS "${_webgpu_port};${_sdl_gpu_web}"
               INCLUDE_DIRECTORIES "${REPO_ROOT}/tests/sdl_gpu_web")
target_link_options(winbolo PRIVATE "${_webgpu_port}")
set_source_files_properties(${SCENE3D_SOURCES}
    PROPERTIES COMPILE_OPTIONS "${_webgpu_port};${_sdl_gpu_web}"
               COMPILE_DEFINITIONS "SCENE3D_SHADERS_WGSL=1"
               INCLUDE_DIRECTORIES "${SCENE3D_DIR};${CMAKE_CURRENT_SOURCE_DIR};${SRC_ROOT}/bolo/public;${SRC_ROOT}/third_party/stb")
# gui_stubs_wasm.c's stbi_write_png fails every write on purpose (the map
# chooser's thumbnails); Scene3dShot's pictures take the real one under a
# name of its own.
set_source_files_properties(${SRC_ROOT}/tools/scene3d_shot.c
    PROPERTIES COMPILE_OPTIONS "${_webgpu_port};${_sdl_gpu_web}"
               COMPILE_DEFINITIONS "SCENE3D_SHADERS_WGSL=1;main=scene3dShotMain;SDL_Quit=web3dShotQuit;stbi_write_png=web3dShotWritePng"
               INCLUDE_DIRECTORIES "${SCENE3D_DIR};${CMAKE_CURRENT_SOURCE_DIR};${SRC_ROOT}/bolo/public;${SRC_ROOT}/third_party/stb")
set_source_files_properties(${SRC_ROOT}/third_party/stb/stb_image_write_impl.c
    PROPERTIES COMPILE_DEFINITIONS "stbi_write_png=web3dShotWritePng")
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/web3d.c
    PROPERTIES COMPILE_OPTIONS "${_webgpu_port};${_sdl_gpu_web}"
               INCLUDE_DIRECTORIES "${SCENE3D_DIR};${SRC_ROOT}/bolo/public")

# The 3D view's GPU code compiled, unchanged, against sdl_gpu_web.h: a check
# that it builds for the web. Not linked into the game, and built only when
# asked for (make scene3d_gpu_web_check).
add_library(scene3d_gpu_web_check OBJECT EXCLUDE_FROM_ALL
    ${SRC_ROOT}/gui/sdl3/scene3d/scene3d_gpu.c
    ${SRC_ROOT}/gui/sdl3/scene3d/scene3d_vram.c)
target_include_directories(scene3d_gpu_web_check PRIVATE
    $<TARGET_PROPERTY:winbolo,INCLUDE_DIRECTORIES>)
target_compile_definitions(scene3d_gpu_web_check PRIVATE
    $<TARGET_PROPERTY:winbolo,COMPILE_DEFINITIONS>)
target_compile_options(scene3d_gpu_web_check PRIVATE
    -Werror=undef -fno-common "SHELL:-include sys/types.h" ${_webgpu_port}
    "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/sdl_gpu_web.h")
target_compile_definitions(scene3d_gpu_web_check PRIVATE SCENE3D_SHADERS_WGSL=1)
target_include_directories(scene3d_gpu_web_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(scene3d_gpu_web_check PRIVATE SDL3::SDL3 cjson)

# scenario_static ahead of server_sim_static: it calls the funnel and the
# round-start registration, which the server library provides.
# server_round_log_static records practice rounds; the transport and
# lifecycle calls it makes land on the stubs in server_stubs_wasm.c.
target_link_libraries(winbolo PRIVATE bolo_static scenario_static server_sim_static server_round_log_static bot_brains_static threads_static)
target_link_libraries(winbolo PRIVATE
    SDL3::SDL3
    SDL3_ttf::SDL3_ttf
    imgui_backends
    minizip
    lua_static
    nanosvg
    stb_image
    utf8proc
    cjson
    Opus::opus
)

###
# Emscripten-specific settings
#

# Copy map files with spaces to build dir with safe names
set(PRELOAD_DIR "${CMAKE_CURRENT_BINARY_DIR}/preload")
file(MAKE_DIRECTORY "${PRELOAD_DIR}")
file(COPY "${REPO_ROOT}/data/maps/Everard Island.map" DESTINATION "${PRELOAD_DIR}")
file(RENAME "${PRELOAD_DIR}/Everard Island.map" "${PRELOAD_DIR}/EverardIsland.map")

# ---------------------------------------------------------------------------
# CJK font subsetting. The bundled Noto Sans CJK + Sarasa Mono Slab fonts are
# ~163 MB uncompressed and dominate the preload. Subset them to the glyph
# ranges WinBolo can actually display — parsed straight out of imgui_draw.cpp
# so they track the FetchContent'd ImGui version — cutting that to ~19 MB.
#   * Noto (ImGui dialog font) is range-pinned: the atlas only bakes the
#     requested ranges, so subsetting it is lossless.
#   * Sarasa (in-game text, FreeType) renders arbitrary codepoints; we subset
#     it to the union of the three ranges, which only narrows in-game CJK
#     coverage to match what the lobby dialogs already cover.
# Needs Python 3 + fonttools. If either is missing we warn and fall back to
# preloading the full fonts, so the build still works.
# ---------------------------------------------------------------------------
find_package(Python3 COMPONENTS Interpreter QUIET)
set(_have_fonttools FALSE)
if(Python3_FOUND)
    execute_process(
        COMMAND ${Python3_EXECUTABLE} -c "import fontTools"
        RESULT_VARIABLE _ft_rv OUTPUT_QUIET ERROR_QUIET)
    if(_ft_rv EQUAL 0)
        set(_have_fonttools TRUE)
    endif()
endif()

set(_cjk_fonts
    NotoSansCJKjp-Regular.otf   NotoSansCJKkr-Regular.otf
    NotoSansCJKsc-Regular.otf   NotoSansCJKtc-Regular.otf
    SarasaMonoSlabJ-Regular.ttf SarasaMonoSlabK-Regular.ttf
    SarasaMonoSlabSC-Regular.ttf SarasaMonoSlabTC-Regular.ttf)

if(_have_fonttools)
    set(SUBSET_FONTS_DIR "${CMAKE_CURRENT_BINARY_DIR}/fonts_subset")
    set(SUBSET_STAMP     "${CMAKE_CURRENT_BINARY_DIR}/fonts_subset.stamp")
    set(SUBSET_SCRIPT    "${REPO_ROOT}/cmake/subset_cjk_fonts.py")

    set(_cjk_font_srcs)
    foreach(_f IN LISTS _cjk_fonts)
        list(APPEND _cjk_font_srcs "${DATA_DIR}/fonts/${_f}")
    endforeach()

    add_custom_command(
        OUTPUT ${SUBSET_STAMP}
        COMMAND ${Python3_EXECUTABLE} ${SUBSET_SCRIPT}
                --imgui-draw ${imgui_SOURCE_DIR}/imgui_draw.cpp
                --src-fonts ${DATA_DIR}/fonts
                --out ${SUBSET_FONTS_DIR}
        COMMAND ${CMAKE_COMMAND} -E touch ${SUBSET_STAMP}
        DEPENDS ${SUBSET_SCRIPT} ${imgui_SOURCE_DIR}/imgui_draw.cpp ${_cjk_font_srcs}
        COMMENT "Subsetting CJK fonts to ImGui glyph ranges (~163MB -> ~19MB)"
        VERBATIM)
    add_custom_target(subset_fonts DEPENDS ${SUBSET_STAMP})
    add_dependencies(winbolo subset_fonts)
    # Force a relink (which regenerates the preloaded .data) when the subset
    # fonts change but no object file did — e.g. a source font or ImGui bump.
    set_target_properties(winbolo PROPERTIES LINK_DEPENDS "${SUBSET_STAMP}")

    # Preload all of data/ EXCEPT the full CJK fonts, then layer the subset
    # versions over /data/fonts. --exclude-file matches the file's source path,
    # so listing the originals' exact paths strips only them; the subset dir
    # (a different path) is preloaded intact. Exact paths — no wildcards — so
    # the link command's shell can't glob them.
    set(WASM_DATA_PRELOAD "SHELL:--preload-file ${DATA_DIR}@/data")
    foreach(_f IN LISTS _cjk_fonts)
        list(APPEND WASM_DATA_PRELOAD
             "SHELL:--exclude-file ${DATA_DIR}/fonts/${_f}")
    endforeach()
    list(APPEND WASM_DATA_PRELOAD
         "SHELL:--preload-file ${SUBSET_FONTS_DIR}@/data/fonts")
else()
    message(WARNING
        "CJK font subsetting disabled (need Python 3 + fonttools: "
        "`pip install fonttools brotli`) — preloading the full ~163 MB fonts")
    set(WASM_DATA_PRELOAD "SHELL:--preload-file ${DATA_DIR}@/data")
endif()

# The skins tools/skin-gen/build_shipped_skins.sh writes stay out of the page's
# download. A folder's exact path strips the whole folder: the packager does
# not go into a folder an --exclude-file names.
foreach(_s clean classic-3d alien)
    list(APPEND WASM_DATA_PRELOAD "SHELL:--exclude-file ${DATA_DIR}/skins/${_s}")
endforeach()

# The functions the page calls into: the shader test's four only where the
# test is built (WINBOLO_WEB_GPU_TESTS).
set(_wasm_exports "'_main','_malloc','_free','_wbWasmWheel','_wbWasmResetHeldKeys','_wbWasmGuestNameCheck'")
if(WINBOLO_WEB_GPU_TESTS)
    string(APPEND _wasm_exports ",'_wbWasmShaderTestCount','_wbWasmShaderTestName','_wbWasmShaderTestStage','_wbWasmShaderTestSource'")
endif()

# Preload data files into the virtual filesystem
target_link_options(winbolo PRIVATE
    ${WASM_DATA_PRELOAD}
    "SHELL:--preload-file ${PRELOAD_DIR}/EverardIsland.map@/data/EverardIsland.map"
    "SHELL:--preload-file ${REPO_ROOT}/brains/GoalHunter@/Brains/GoalHunter"
    # The licence and its additional permissions, which every copy of the
    # program has to carry, and the About-box docs beside them in /data.
    "SHELL:--preload-file ${REPO_ROOT}/LICENSE@/data/LICENSE"
    "SHELL:--preload-file ${REPO_ROOT}/LICENSE-EXCEPTION.md@/data/LICENSE-EXCEPTION.md"
    "SHELL:--preload-file ${REPO_ROOT}/THIRD_PARTY_NOTICES.md@/data/THIRD_PARTY_NOTICES.md"
    "SHELL:--preload-file ${REPO_ROOT}/AUTHORS.md@/data/AUTHORS.md"
    # _malloc/_free + the string/value helpers are used by prefs_bridge_wasm.c's
    # EM_ASYNC_JS fetch transport to hand response bodies back to C.
    "SHELL:-sEXPORTED_FUNCTIONS=[${_wasm_exports}]"
    "SHELL:-sEXPORTED_RUNTIME_METHODS=['ccall','cwrap','lengthBytesUTF8','stringToUTF8','UTF8ToString','setValue']"
    -sALLOW_MEMORY_GROWTH=1
    "-sINITIAL_MEMORY=67108864"
    "-sSTACK_SIZE=1048576"
    "SHELL:--shell-file ${CMAKE_CURRENT_SOURCE_DIR}/shell.html"
    -sFORCE_FILESYSTEM=1
    -sASYNCIFY=1
    # Lua and the brain C code never wait on a frame or a fetch, but ASYNCIFY
    # instruments every function that makes an indirect call, which takes in
    # the whole Lua VM and slows every think. Only src/wasm and SDL's present
    # suspend, and no Lua binding reaches them.
    "SHELL:-sASYNCIFY_REMOVE=['lua*','brainPathfinder*','wsim_*','cpf_*']"
    # The menus nest deeper blocking loops (menu -> settings -> key setup)
    # than the default 4096-byte ASYNCIFY stack holds.
    "-sASYNCIFY_STACK_SIZE=65536"
    # Workers for the bot worker pool, started with the page so no pool
    # thread waits on the event loop to start. The expression is evaluated in
    # the page and sizes them by wasmStartBotPool's rule in main_wasm.c: one
    # fewer than the runners, which are one fewer than the cores, at most 16
    # runners (15 workers). A browser that reports no core count gets no
    # workers, which matches SDL's count of 1 there. Brain thinks run Lua on
    # them, so they get a bigger stack than Emscripten's default.
    "SHELL:-sPTHREAD_POOL_SIZE=Math.max(0,Math.min((navigator.hardwareConcurrency||1)-2,15))"
    # A thread beyond the started workers would be made only once the page's
    # thread returns to the browser, which the pool's dispatch, waiting on
    # that thread, never does: the first bot tick would hang. Refuse it
    # instead, so the pool create fails, logs, and thinks run on the page's
    # thread. Any new thread in this build must therefore be counted above.
    "-sPTHREAD_POOL_SIZE_STRICT=2"
    "-sDEFAULT_PTHREAD_STACK_SIZE=2097152"
    -lwebsocket.js
)

# --shell-file above is just a flag string to CMake — it does not parse the
# path out and register it as an input, so editing shell.html changes no
# object file and no tracked dependency, and the link is skipped. The build
# then succeeds while still emitting the previous winbolo.html, and the only
# symptom is a page whose behaviour does not match the source. Same reason
# the CJK subset stamp is a link dependency above; APPEND so it composes
# with that one instead of replacing it.
set_property(TARGET winbolo APPEND PROPERTY
             LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/shell.html")

set_target_properties(winbolo PROPERTIES
    SUFFIX ".html"
)

# The page's own files beside winbolo.html: the relay picker the shell loads
# from /js/relay.js, and the favicon, loading-screen logo and link-preview
# image under /img. They keep their paths under web/, so the build directory
# serves the same URLs the site does. One command per file, each depending
# on its source, so editing one re-copies it on the next build. The shader
# test's page and scripts only where the test is built.
set(WEB_FILES_SRC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/web")
set(_web_files js/relay.js img/favicon.png img/wb2-logo.png img/wb2-og.jpg)
if(WINBOLO_WEB_GPU_TESTS)
    list(APPEND _web_files js/webshader.js js/webshader_wgsl.js webshader.html)
endif()
set(_web_files_out)
foreach(_w IN LISTS _web_files)
    get_filename_component(_w_dir "${CMAKE_CURRENT_BINARY_DIR}/${_w}" DIRECTORY)
    add_custom_command(
        OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${_w}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${_w_dir}
        COMMAND ${CMAKE_COMMAND} -E copy ${WEB_FILES_SRC_DIR}/${_w}
                ${CMAKE_CURRENT_BINARY_DIR}/${_w}
        DEPENDS ${WEB_FILES_SRC_DIR}/${_w}
        COMMENT "Copying web/${_w}"
        VERBATIM)
    list(APPEND _web_files_out "${CMAKE_CURRENT_BINARY_DIR}/${_w}")
endforeach()
# The shader test's shaders for webshader.html, which runs the test on its
# own and may be opened as a file, so reads them from a script rather than
# from the game. Made from the same scene3d_shaders_gles.inc the game has.
# Neither the test page nor its scripts go in wasm-dist below.
if(WINBOLO_WEB_GPU_TESTS AND Python3_FOUND)
    set(_gles_inc "${SRC_ROOT}/gui/sdl3/scene3d/scene3d_shaders_gles.inc")
    set(_gles_js "${CMAKE_CURRENT_BINARY_DIR}/js/webshader_sources.js")
    add_custom_command(
        OUTPUT ${_gles_js}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/js
        COMMAND ${Python3_EXECUTABLE} ${REPO_ROOT}/tools/build_scene3d_shaders.py
                --gles-js ${_gles_js}
        DEPENDS ${_gles_inc} ${REPO_ROOT}/tools/build_scene3d_shaders.py
        COMMENT "Writing js/webshader_sources.js"
        VERBATIM)
    list(APPEND _web_files_out ${_gles_js})
endif()
add_custom_target(web_files DEPENDS ${_web_files_out})
add_dependencies(winbolo web_files)

# wasm-dist: precompressed web assets and licence files in wasm-dist.zip (see
# cmake/wasm_dist.cmake). The zip keeps the js/ and img/ paths; img/ goes in
# as it is, since PNG and JPEG are already compressed. CJK font subsetting
# brings the data file down to ~68 MB, small enough to brotli every asset at
# -q 11.
include(${REPO_ROOT}/cmake/wasm_dist.cmake)
set(_wasm_dist_images ${_web_files})
list(FILTER _wasm_dist_images INCLUDE REGEX "^img/")
bolo_add_wasm_dist(winbolo
    COMPRESS winbolo.html winbolo.js winbolo.wasm winbolo.data js/relay.js
    PLAIN    ${_wasm_dist_images})
