# wbvsummary: the recording-summary tool (src/logviewer/lv_summary.c).
#
# Shared by the top-level CMakeLists.txt and the standalone project beside
# this file, so both build the tool from the same list. Include it after the
# zlib/minizip and cJSON targets exist, then call
#   wbvsummary_add_target(<repo root> <git short hash>)
# wbvsummary_add_sources(<target> <repo root>) puts everything but main.c and
# write_outputs.c on another target: tests/fuzz/fuzz_summary.c is built that
# way.
#
# The tool is the log viewer's decoder with no window: the decode files, the
# few game files they call, and wbvsummary_host.c in place of everything that
# draws, plays or shows. No SDL, ImGui, curl, Steam, Lua, network or sound.
# wb_log.h's SDL names come from shim/SDL3/SDL_log.h, and every log call
# is compiled out.

function(wbvsummary_add_sources target repo_root)
    set(_src "${repo_root}/src")
    target_sources(${target} PRIVATE
        ${_src}/tools/wbvsummary/wbvsummary_host.c
        ${_src}/logviewer/lv_summary.c
        ${_src}/third_party/sha256/sha256.c
        # The decoder, as tests/fuzz/fuzz_replay.c links it.
        ${_src}/logviewer/screen.c
        ${_src}/logviewer/blocks.c
        ${_src}/logviewer/lv_attribution.c
        ${_src}/logviewer/lv_stats.c
        ${_src}/logviewer/snapshot.c
        ${_src}/logviewer/players.c
        ${_src}/logviewer/spec_seed_load.c
        ${_src}/logviewer/pillbox.c
        ${_src}/logviewer/bases.c
        ${_src}/logviewer/starts.c
        ${_src}/logviewer/shells.c
        ${_src}/logviewer/bolo_map.c
        ${_src}/logviewer/sounddist.c
        ${_src}/logviewer/allience.c
        ${_src}/logviewer/labels.c
        ${_src}/logviewer/util.c
        ${_src}/logviewer/global.c
        ${_src}/logviewer/game_settings_blob.c
        # The SDL-free mutex and DNS the web viewer uses.
        ${_src}/logviewer/wasm/clientmutex_wasm.c
        ${_src}/logviewer/wasm/dns_wasm.c
        # Game files the decoder calls: the rule table, the scenario panel,
        # the word filter, the round statistics, the tile joining, the
        # shell, tank and builder lists, and their allocator.
        ${_src}/bolo/sim_rules.c
        ${_src}/bolo/scenario_panel.c
        ${_src}/bolo/word_filter.c
        ${_src}/bolo/round_stats_derive.c
        ${_src}/bolo/screencalc.c
        ${_src}/bolo/screenbullet.c
        ${_src}/bolo/screentank.c
        ${_src}/bolo/screenlgm.c
        ${_src}/bolo/global.c
    )
    target_include_directories(${target} PRIVATE
        ${_src}/tools/wbvsummary/shim
        ${_src}
        ${_src}/logviewer
        ${cjson_SOURCE_DIR}
    )
    # The same include rules as the LogViewer (cmake/bolo_lib.cmake): the
    # sim's public headers for every file, and its internal ones for
    # sim_rules.c alone, which spells the classic values in the sim's own
    # constants (docs/architecture/include-rules.md, "Per-file T2 grants").
    bolo_apply_include_rules(${target} runtime_only)
    bolo_grant_internal_source_access(${target}
        ${_src}/bolo/sim_rules.c)
    target_compile_definitions(${target} PRIVATE
        WB_LOG_LEVEL=6
        WINBOLO_VERSION="${WINBOLO_VERSION}"
        WINBOLO_DISPLAY_VERSION="${WINBOLO_DISPLAY_VERSION}"
        BOLO_VERSION_MAJOR=${BOLO_VERSION_MAJOR}
        BOLO_VERSION_MINOR=${BOLO_VERSION_MINOR}
        BOLO_VERSION_REVISION=${BOLO_VERSION_REVISION}
    )
    if(NOT MSVC)
        target_compile_options(${target} PRIVATE -fstack-protector-strong)
        # _FORTIFY_SOURCE needs the optimiser; a Debug build leaves it out
        # rather than warn on every file.
        target_compile_definitions(${target} PRIVATE
            $<$<NOT:$<CONFIG:Debug>>:_FORTIFY_SOURCE=2>)
    endif()
    target_link_libraries(${target} PRIVATE minizip cjson)
    if(UNIX)
        target_link_libraries(${target} PRIVATE m)
    elseif(WIN32)
        target_link_libraries(${target} PRIVATE ws2_32)
    endif()
    if(WIN32)
        # src/logviewer/screen.c calls ntohs and ntohl
        target_link_libraries(${target} PRIVATE ws2_32)
    endif()
    # src/logviewer/screen.c calls ntohl/ntohs, which live in Winsock.
    if(WIN32)
        target_link_libraries(${target} PRIVATE ws2_32)
    endif()
endfunction()

function(wbvsummary_add_target repo_root git_hash)
    set(_src "${repo_root}/src")
    add_executable(wbvsummary ${_src}/tools/wbvsummary/main.c
                              ${_src}/tools/wbvsummary/write_outputs.c)
    wbvsummary_add_sources(wbvsummary "${repo_root}")
    # The commit goes on main.c alone, so a new commit recompiles one file.
    set_source_files_properties(${_src}/tools/wbvsummary/main.c
        TARGET_DIRECTORY wbvsummary
        PROPERTIES COMPILE_DEFINITIONS "WBVSUMMARY_GIT=\"${git_hash}\"")
endfunction()
