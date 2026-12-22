# Include rules: per-directory notes, exceptions and grants

The rules themselves are in [ARCHITECTURE.md](../ARCHITECTURE.md).
This file holds the detail behind them: what each directory may
include and why, the exceptions with what each rests on, the
per-file grants, and the layout on disk.

## Per-directory notes

### `src/bolo/`

Allowed tiers: T1 + T2 + T3 + T4

Owns T2; contributes to all tiers.

### `src/bolo/scenario_api/`

Allowed tiers: T1 + T4

A third header directory beside `public/` and `internal/`. Holds the scenario write funnel (`serverSimApplyScenarioOp`), the policy vtable and tick registrations, and the POD types those calls take. Read by the `scenario_host` profile (the scenario runtime), by `sim_owner` to implement the funnel, and by `unittests` to drive it; nothing else sees it. Not in `public/` because these are server-authoritative entry points on the same footing as the lifecycle start functions — a frontend that wants to change the world sends a command, and a scenario is the one caller whose intent is applied to the sim directly. See "Privileged exceptions".

### `src/scenario/`

Allowed tiers: T1 + T4 + `scenario_api/`

The scenario runtime, `scenario_static`, the one target built under the `scenario_host` profile. Finds the Lua file beside a map, boots the VM, parses the `scenario` table and the triggers in it — a trigger being data rather than code: a hook to run on, a list of tests and a list of actions — marshals `game.*` calls onto the funnel and T1 reads, queues bus events and drains them into hooks, runs those triggers through a router written in Lua, and checks a script for `-validate`. The router is `src/scenario/scenario_triggers.lua`, turned into `src/scenario/scenario_triggers.inc` by `tools/embed_lua.py`, which is run by hand and its output committed so the build needs no Python; the unit case `scenario_hooks_router_matches_source` is what holds the two together. It loads as a second chunk into the state the author's script has already run in rather than being concatenated on to it, so the author's file keeps its own line numbers in an error. The library also holds the function catalogue the editor is written from — one row per hook and per policy, with the parameters each takes. Sees `public/` plus `scenario_api/` and nothing in `internal/` or `src/server/`; a binding that needs sim state it cannot read gets a T1 accessor, never an include. Links `lua_static` PRIVATE. Frontends see only `scenario_host.h` (attach, detach, follow the map, is-active, name, description, script path, reload, last error, the scripts switch `scenarioHostSetEnabled` and the narrower `scenarioHostSetUploadScriptsEnabled` beside it, the unsafe-scripts switch `scenarioHostSetUnsafeScripts` and its reader `scenarioHostUnsafeScripts`, the data folder `scenarioHostSetDataRoot` and the one test for a shipped tutorial's script `scenarioHostScriptIsShippedTutorial` (a script directly in `<data folder>/maps/tutorials`, both paths made canonical; the rule it feeds, `TUTORIAL_MAPS_SCRIPT_POPUPS` and `tutorialMapsScriptHasPopup`, is in `src/bolo/public/tutorial_scripts.h`, which the client's `src/gui/sdl3/tutorial_maps.h` includes), the map-has-script question `scenarioHostMapHasScript`, `scenarioHostRegisterMapScripted`, which hands that question to a sim so its map lister can ask it, `scenarioHostMapCarriesScript`, the same question less its scripts-on test — whether a script is beside the map or packed into it, whether or not this process would run it — which the menu's background game asks so it leaves scenario maps out however scripts are set, `scenarioHostRegisterScenarioLister`, which hands a sim the directory lister, the details reader and the accept callback for scripts players upload, the two reads of this computer's own Mods directory that need no sim at all, `scenarioHostListLocalScripts` and `scenarioHostLocalScriptPath`, which the lobby's Mods chooser uses to offer a file the server does not have, and the one write to it, `scenarioHostSaveLocalScript`, which puts a copy of a server's script there through a temporary file and never replaces a file already present, `scenarioHostWorkshopDir`, which names the Workshop directory beside Mods that the Workshop sync writes and the listings read, `scenarioHostMapPackageInfo`, which reads the name, description and Workshop id of the scenario packed into a map file without running it, and `scenarioHostPackLooseScript`, which packs a loose script in Mods into a `.scenario` for publishing, keeping a Workshop id the old package carried, and moves the `.lua` into `Mods/Sources`), which includes `server_sim.h` alone and names no `scenario_api/` type, so a `gui`-profile file can include it. Both of those are the rule a call added here has to satisfy, not just a description of the calls there now: `server_sim.h` and the C standard headers are the whole of what this header may include, and every parameter and return type has to be a plain type, `ServerSim` / `ScenarioHost`, or a type `server_sim.h` itself declares (the local listing fills `ServerScenarioEntry`, the same row the sim's own enumerate answers with). A call that would need a `scenario_api/` type in its signature belongs behind the funnel instead. Links `scenario_io_static` PUBLIC and holds no file format of its own: the container, `manifest.json` and the chunk written on to a map are that library's, and `scenario_pack.c` here is the half that has to validate a script first. Linked into every binary that hosts a `ServerSim` from a map file: WinBoloDS, WinBoloHeadless, WinBolo, WinBoloIOS, Android `main`, the web client `winbolo` (its practice game hosts a server in the page, and runs the mods in `data/mods` and the script beside a scripted map through it), and WinBoloUnitTests. Not gym, braintest or the log viewer. MapEditor links it too, and is the one binary that links it without hosting anything: the scenario panel calls ten things here — `scenarioValidateSource` to check the script in its pane, `scenarioLuaRows` for the `game.*` completion list and for the ops a trigger's actions are written against, `scenarioLuaOpIsScalar` and `scenarioLuaOpIsAction` to ask what one of those ops takes and whether it changes anything, `scenarioLuaFunctions` and `scenarioLuaFnFields` for the function catalogue and the payload fields each of its rows reaches, `scenarioLuaOpDecidesRound` and `scenarioLuaFnDecidesRound` to ask whether one op, or one function, is the kind that ends a round, `scenarioLuaRoundDeciderAt` to walk that same list of ops for the sentence the panel writes when a file says mod, and `scnScriptPath` for where a script sits beside a map — and nothing else in this library. It also expands `SCN_HOOK_LIST` and `SCN_POLICY_LIST` at compile time, which is a reach of a different kind and not a call: the editor's own description table is pasted out of those two lists, so a hook or a policy added to either without a line of its own does not compile. It creates no `ServerSim`, attaches no host and ticks nothing — the check loads a script's top level once in a Lua state of its own against a stub `game` table, and is handed a NULL sim, which leaves out the one check that reads a map. The rules are checked either way: with no sim they go to `scenarioCheckRulesFromClassic`, and a rule's bounds belong to the field it is declared in rather than to a round, so the answer an editor gets is the answer the server gives. The tags are the check that genuinely reads a map, because it asks how many pills, bases and starts this one carries. On MapEditor's link line it sits ahead of the server group for the same reason it does everywhere else.

### `src/scenario_io/`

Allowed tiers: T1 only

A scenario's files, `scenario_io_static`, built under the `runtime_only` profile. Reads and writes the WBSC container a scenario ships in and the `manifest.json` inside it, from a byte buffer rather than a path, and writes that container on to a map file. It also writes the `scripts.json` text a round's recording carries (`scnRecordJsonWrite`), from a plain description the scenario host fills at round boot, so the host needs no cJSON of its own. Holds the shape the two halves share: `ScenarioManifest`, the two enums a trigger's values and operators are stored as — `ScnTrigValueKind`, which says whether a value is a number, a string, a bool or the name of a payload field read when the trigger fires, and `ScnTrigCompare`, the seven tests plus the unknown that a word matching none of them reads as — the one table of operator names both readers resolve a file's spelling through, `scnManifestTrigOpName` out of it and `scnManifestTrigOpFrom` into it, so the JSON decoder and the script reader cannot drift apart over which word means which test, and the issue list a check fills. `ScnManifestRegion` carries two fields beside its rectangle that are runtime only — `owner` and `bit` — which `manifest.json` neither reads nor writes: the round's composer and `game.define_region` fill them while a round runs, so a package is the same bytes on disk and on the wire whether or not the server that wrote it knew about them, and a manifest that was never composed carries a bit of zero throughout. They stay in the struct rather than moving to a runtime-side type. No Lua, no `scenario_api/`, no `internal/` — it sees `public/` and nothing else, and it reads no sim state, so nothing here can depend on a round being in progress. `scenario_static` links it PUBLIC, so the binaries that host a `ServerSim` get it without naming it. The log viewer is expected to link it directly and nothing else from `src/scenario/`: it reads a scenario's files and never starts a round. The map editor reads and writes those files on the same footing, and also links `scenario_static` for the ten calls named under [`src/scenario/`](#srcscenario) — still without starting a round.

### `src/gui/`

Allowed tiers: T1 + T3 + T4

The desktop renderer. Cannot reach into sim internals.

### `src/mapeditor/`

Allowed tiers: T1 + T2 + T3 + T4

Privileged exception (see below) — full T2 access for map-data editing.

### `src/braintest/`

Allowed tiers: T1 + T2 + T3 + T4

Privileged exception (see below) — dev visualisation tool, not shipped to players.

### `src/gym/`

Allowed tiers: T1 + T2 + T3 + T4

Privileged exception (see below) — ML training harness, not shipped in player builds.

### `brains/`

Allowed tiers: T1 + T2 + T3 + T4

Builds `bot_brains_static` (bot brain implementations — GoalHunter, ONNX backends). Compiles under the `sim_owner` profile because brain evaluation reads sim state directly. Not a frontend; every binary that ships bots links the same `bot_brains_static`, so the asymmetric-runtime bug class doesn't apply. Bots should only operate on what the engine provides them and communication via other bots, never directly accessing data from another bot on the same server.

### `src/server/`

Allowed tiers: T1 + T2 + T3 + T4

Co-owner of the sim alongside `src/bolo/`. Most files compile via four libraries: `server_sim_static` (sim core: `server_sim.c`, `server_command_dispatch.c` and `servermessages.c` in this directory, plus the per-concern translation units under `src/server/sim/` that `server_sim.c` has been split into); `server_static` (dedicated-server runtime on top of it: `transport_udp_server.c`, `server_lifecycle.c`, `geolookup.c`, plus the per-concern translation units under `src/server/udp/` that `transport_udp_server.c` has been split into, plus `server_round_log_static` and `threads_static` PUBLIC-linked; `server_static_test` is the same source list compiled once more with `WB_ENABLE_NETIMPAIR=1`, linked by WinBoloUnitTests alone, so the loopback harness's server clock and lockstep datagram counts exist in no shipping server); `server_round_log_static` (the round recorder: `server_dedicated_log.c`, `server_dedicated_log_settings.c`, `server_dedicated_log_path.c`, on its own so the web client can link it without the UDP server and lifecycle it stubs); and `threads_static` (the SDL-mutex thread manager — `threads.c` on every platform except Emscripten, where `threads_wasm.c` substitutes no-ops with the same symbol surface: only the page's thread takes the server mutex there, and the bot worker threads never do). `threads_static` is consumed by every binary that ticks a sim, not only the dedicated server: in-process single-player builds (wasm winbolo, WinBoloUnitTests) link it directly; the four dedicated-server binaries get it transitively through `server_static`, and WinBoloIOS and android `main` link it both ways. Three more files are per-target sim runtime that ship inside WinBoloDS with T2 access via `bolo_grant_internal_source_access`: `servermain.c` (owns the dedicated-server `main()` and module globals), `server_frontend_stubs.c` (stubs the T2 callbacks bolo's sim TUs expect when there is no UI) and `ds_bot_child.c` (starts the server's own sandboxed Bot Host child; it calls `transportUdpServerDsChildBegin`, `transportUdpServerDsChildEnd`, `transportUdpServerDsChildLost`, `transportUdpServerDsChildGiveUp`, `transportUdpServerDsChildConnected` and `transportUdpServerGetLockstepWaitMs` from `transport_udp.h` to give the child its join secret, to drop it, to lose it for a game, to stop wanting the child once it will not start again, to see whether it is still linked and to print the lockstep wait, and `botManagerGameStarts` from `bot_manager.h` to count the child's restarts in each game and to wait for the next game). A fourth per-target file, `server_args.c` (the `-mod` switches and `-setting` off the command line), includes public headers only, so it takes no grant; WinBoloDS and WinBoloUnitTests each compile it. A fifth, `server_bot_capacity.c` (the server's bot slots: `-botcapacity`, or the lobby's CPU speed test and the brain's capacity answer), is compiled by WinBoloDS and by WinBolo (for a game the client hosts) and takes no grant either: it includes the public `brain_capacity.h`, the `cpu_speed_test` headers, `threads.h` and `luabrainshandler.h`, and nothing in `internal/`. The replay-log subscriber `server_dedicated_log.c` (with its `server_dedicated_log_path.c` name helper and `server_dedicated_log_settings.c`) is `server_round_log_static` above — built under the `sim_owner` profile, so it keeps its T2 access at the target level rather than through a per-file grant in every binary that links it, the web client's practice game and the iOS client's single-player game included. It carries private state instead of reaching servermain globals, and is installed against the ServerSim bus by each host: `servermain.c` for WinBoloDS and `gameFrontSetupServer` for client-hosted games (the SDL3, iOS and Android clients link `server_static` to host). See "Per-file T2 grants" below for the mechanism.

### `src/headless/`

Allowed tiers: T1 + T3 + T4

The headless runner. Not the same access as `src/server/` above: WinBoloHeadless is built under the `runtime_only` profile (`cmake/bolo_lib.cmake`), which puts `src/bolo/public/` on the include path and nothing else, so this directory has the desktop client's reach rather than the server's T2. Two things sit outside that. The target's per-file T2 grants are for `src/bolo/transport_udp_client.c`, which is bolo's own translation unit compiled per-target, and for `src/bothost/bothost_embed.c` and `src/bothost/bothost_rec.c`, the Bot Host inside the client; none of them is in this directory. And `headless_main.c` includes `../bolo/internal/server_sim_lifecycle.h` by relative path, which include directories cannot stop; a new reach into `internal/` from here wants a T1 accessor instead.

### `src/bothost/`

Allowed tiers: T1 + T3 + T4, plus per-file T2 grants

The Bot Host: it runs a server's bot brains on another computer and sends their moves to the server. `bothost_main.c` is the whole host and the `main()` of `WinBoloBotHost`, which is built under the `runtime_only` profile. The same file is built a second time inside the client as the Bot Host inside a WinBolo client: `bothost_embed.c` defines `WINBOLO_BOTHOST_EMBED` and includes `bothost_main.c`, and WinBolo, WinBoloHeadless and WinBoloBotHost compile it (WinBoloBotHost for its `--embed-child` mode, under the same per-file T2 grant as the other two, in the `bolo_grant_internal_source_access` call of the `WinBoloBotHost` target). `bothost_rec.c` keeps the host's brain recordings and sends them to the server. `bothost_embed.c`, `bothost_main.c` and `bothost_rec.c` take per-file T2 grants (see "Per-file T2 grants"). `bothost_embed_service.c` (the lobby's calls into the host: start, stop, the player's Max slots) and `bothost_optout.c` (Max slots and the offer) include public headers only and take no grant. `bothost_console.c` (the line splitting and command matching of `--interactive`) includes no bolo header and takes no grant; it is built into WinBoloBotHost and the unit tests only, not into the Bot Host inside a client. `bothost_embed_stub.c` gives the same `bothost_embed.h` functions as no-ops for the clients that run no bots: WinBoloIOS, Android `main` and the web client. A binary compiles `bothost_embed.c` or `bothost_embed_stub.c`, never both.

### `src/bothost_child/`

Allowed tiers: T1 + T4, no grant

The game's built-in Bot Host as a child process (`WinBoloBotHost --embed-child`). `bothost_child.c` holds the parts with no system calls: the child's arguments, the line codec (status, hello, ticket, machine id lines), the relay frames, the restart counter and the copy of the program for the sandbox. `bothost_child_client.c` is the game's side (start, poll, stop, the machine id and CPU lines, the sandbox's paths), `bothost_child_relay.c` passes the sandboxed child's datagrams to the server and back, `bothost_child_win.c` and `bothost_child_posix.c` start the child in its limits (a job object; RLIMIT_AS and nice) and in its file sandbox (an AppContainer; Landlock and seccomp on Linux), and `bothost_child_main.c` is the child's own `main` inside WinBoloBotHost (on macOS it enters its sandbox there). None of them includes a `src/bolo/internal/` header, so none takes a grant: they include public headers (the socket hooks of `src/bolo/public/udp_socket_hooks.h` among them), and `bothost_child.c` and `bothost_child_main.c` also include the Bot Host's own T1 headers (`bothost_embed.h`, `bothost_optout.h`). `bothost_child_main.c`, the child's `main`, also includes `../gui/lang.h`, `../gui/clientmutex.h`, `../common/wb_log.h` and the Lua brain handler's `luabrainshandler.h` from `src/gui/sdl3/`, as the client's own `main` does. They are compiled under the `gui` and `runtime_only` profiles. Desktop only: the web, Android and iOS clients take `bothost_embed_stub.c` and none of these files.

### `src/cpu_speed/`

Allowed tiers: T1 + T4

The CPU speed test (`-cputest`) built on CoreMark (`src/third_party/coremark`), the CPU facts that go with it, and the stored result `cpu_speed.json`. It is the `cpu_speed_test` library, which reads no sim state. WinBolo, WinBoloDS, WinBoloHeadless, WinBoloBotHost and WinBoloUnitTests link it. WinBolo turns its lobby code on with `WINBOLO_CPU_SPEED_TEST`; the clients that do not link it (WinBoloIOS, Android `main`, the web client) build that code out.

### `src/wasm/`

Allowed tiers: T1 + T3 + T4

Web build of the desktop client — shares the `src/gui/sdl3/` ImGui UI and the shared sim-driving cores, forking only the driver: a blocking loop in `main` that waits on each browser animation frame through ASYNCIFY, in place of the SDL timer thread. The sim, the draw and the menus all run on the page's thread; bot brain thinks run on the bot worker pool's threads, as on desktop, which is why the build links with `-pthread` and the page must be cross-origin isolated. The menu and its dialogs run their own blocking loops on that same stack between games. Its practice game hosts a `ServerSim` in the page, ticked from that loop through `serverInstanceTick` in `server_stubs_wasm.c`, which runs the shared `serverSimLocalTick` sequence (see "Per-file T2 grants"), and records its rounds through `server_round_log_static`. See [Platform variants: share the logic, fork only the driver](frontends.md#platform-variants-share-the-logic-fork-only-the-driver).

### `src/android/`

Allowed tiers: T1 + T3 + T4

Mobile renderer; uses T3 like `src/gui/`. The Android client's driver, which shares the `src/gui/sdl3/` ImGui UI and the shared sim-driving cores and keeps only what is Android's own: `main_android.c` is a blocking loop with a wall-clock accumulator in place of the SDL timer thread, which at startup extracts the APK's data and brain trees into the app's files directory and makes it the working directory, so the shared code's relative `data/...` opens work as they do on the desktop; an SDL event watch on the lifecycle events keeps a hosted game's client ticking, without drawing, while the activity is in the background; and the JNI bridges to the Java side of the Android project: the WinBolo.net HTTP transport (`WinBoloHttp`, called from `src/winbolonet/http_jni.c`), the network kind for the mobile-data warning (`WinBoloNet`, `android_netpath.c`), the share sheet a recording or a clip GIF leaves the phone through (`android_share.c`), the phone-or-tablet class and the keyboard's height (`android_device.c`), the link or recording another app hands over (`android_drops.c`), and the microphone permission (`android_voice.c`). `android_frontend.c` keeps the `window*` set and the `frontEnd*` callbacks that draw. See [Platform variants](frontends.md#platform-variants-share-the-logic-fork-only-the-driver).

### `src/gui/ios/`

Allowed tiers: T1 + T3 + T4

Mobile renderer; uses T3 like `src/gui/`.

### `src/client_frontend/`

Allowed tiers: T1 + T3 + T4

The shared sim-driving cores every client platform calls instead of keeping its own copy: `client_frontend_tick.c` (the alternating keys/game tick step), `client_frontend_connect.c` (the post-connect join/landing wait, as the blocking `clientFrontAwaitJoin` and the per-call `clientFrontAwaitJoinStep` it loops over), `client_frontend_common.c` (the sim-state-guarded `frontEnd*` bodies, the active-sim test `clientFrontIsActiveUiSim` that each driver's guarded callbacks make first, `clientFrontSaveMapAutoNamed` for a player with no file dialog, both declared in `client_frontend_common.h`), `client_frontend_sp.c` (the single-player lobby seeding), `client_frontend_pause.c` (the table of reasons a single player game is paused, with no display, sound or server dependency, so the unit tests link it and the web's page loop reads it), `client_frontend_pause_control.c` (`clientFrontPauseControl`, the one function that decides whether the player's pause control is hidden, greyed or enabled, and whether it pauses or resumes; the pause key, its shortcut, the Pause Game item in both menu bars and the pause note's Resume button all read it, so they cannot disagree), `client_frontend_cpu.c` (the CPU Usage rows of the System Info panel: each driver's main loop marks its drawing, simulation and brain work as slices and calls `clientFrontCpuSample` once per pass, and the panel reads the last second's percentages with `clientFrontCpuGet`), `frame_pacing.c` (the Frame rate setting's rules: which way each choice paces, the pacer's deadline, the pref strings; no SDL, so the unit tests link it), `mute_list.c` (the saved list of muted and blocked players and its `MuteList.json` text: plain data with no display, sound or network dependency, so the unit tests link it), `mute_session.c` (where that list is stored on each platform, and `muteSessionSync`, which each GUI frame calls to set every player slot's chat, voice and ping mutes from the list). The voice runtime (`voice_*.c`) lives here too and is compiled by the targets that build voice. Not a library — the sources compile directly inside each frontend target (WinBolo, WinBoloIOS, android `main` and wasm `winbolo` take all eight cores) under that target's `gui` profile, so they see only `public/`. See [Platform variants: share the logic, fork only the driver](frontends.md#platform-variants-share-the-logic-fork-only-the-driver).

### `src/logviewer/`

Allowed tiers: T1 + T3 + T4

Replays recorded games; uses T3 for the playback render path. The standalone `LogViewer`, the wasm log viewer and the `WbvRender` tool compile `src/bolo/sim_rules.c` from source under a per-file T2 grant, since none of them links `bolo_static`; that is the sim's own file rather than anything in this directory (see "Per-file T2 grants"). All three also compile `src/bolo/screencalc.c`, `screenbullet.c`, `screentank.c`, `screenlgm.c`, `global.c` and `util_dir.c` from source, the game's tile joining, its shell, tank and builder lists, the allocator those lists use and `utilGetDir`, the 16-step facing of an angle, which `mapview.c` and `lv_mapdraw.c` call; these include public headers only and take no grant. `wbvsummary` (`src/tools/wbvsummary/`, the recording-summary tool WinBolo.net runs) and its fuzz target `fuzz_summary` are the decoder with no window and no `bolo_static` either: `src/tools/wbvsummary/wbvsummary.cmake` puts both under the `runtime_only` profile and gives them the same per-file grant for `sim_rules.c`, in the main tree and in the tool's standalone project alike. The lobby's replay reel is the embedded host `lv_embed.c`, which the web client, WinBoloIOS and Android `main` compile with the decoder and renderer but without the modal viewer `logviewer.c`; `lv_embed_stubs.c` stubs what the left-out viewer would provide, for all three and for `WbvRender`. `WbvRender` links the classic view `game_view.c` as well, for a director script's classic shots, with the viewer state it reads from `lv_game_view_access.c` (shared with `logviewer.c`'s builds) rather than from `logviewer.c`. The mobile clients drive the viewer's dialogs through a driver of their own in place of the desktop one that shells out, `src/logviewer/ios/platform_dialogs_ios.c` and `src/logviewer/android/platform_dialogs_android.c`, play a game the WinBolo.net log browser downloads, or a recording on the phone, in the reel through the shared mobile screens `src/gui/mobile/mobile_log_player.cpp` and `mobile_recordings.cpp`, and watch a server's live delayed feed in the reel through `src/gui/mobile/mobile_spectator.cpp`. The recordings screen's platform half, behind `mobile_recordings_platform.h`, is `src/gui/ios/ios_recordings.cpp` on iOS (Documents and its Inbox, Copy to Files) and `src/android/android_recordings.c` on Android (the preferences directory and its incoming subdirectory, the share sheet). What a spectator host does with that feed's seed and records — load the seed, re-seed on a new segment, refresh the roster and phase on a keyframe, move the live head — is `lv_spec_feed.c`, the one body the modal viewer's `spectatorRun` (`logviewer.c`) and the embedded spectator in `lv_embed.c` both call. Those mobile screens reach the reel through `src/gui/sdl3/dialogs/lobby/lobby_reel.h`, the reel's public header, and not through the lobby's own `lobby_internal.h`, which includes it. The standalone `LogViewer` also draws a recording through the 3D view (`src/gui/sdl3/scene3d/`, linked as the `scene3d` library and marked in the viewer's code by `LV_SCENE3D`): `game_view3d.c` is its host, on the game's side of the type names as `game_view.c` is, and `screen.c` hands it the replayed world as plain bytes (`lv_scene_feed.h`), which it lays out as an `OverviewMap` and the three screen lists for `scene3dViewRenderParts`. The viewer creates its renderer through `src/gui/sdl3/gpu_renderer.h`, the function the client uses, and the 3D view is offered only where that gave SDL's GPU 2D renderer. The desktop client builds its embedded copy of the viewer ("Watch a Log") and the lobby reel with `LV_SCENE3D` too; the wasm log viewer and the reel in the web, iOS and Android clients are built without it and stay 2D.

### `src/director/`

Allowed tiers: none (includes nothing from `src/bolo/`)

The director script: its reader (`director_file.c`), the map camera a script's `mapcam` lines describe (`director_camera.c`) and the pixel work on a picture after the view is read back (`director_pixels.c`). Plain C with no window and no game state: a host tells the camera where the tanks are and draws what it gives, so the same code serves `WbvRender -script` (`src/tools/wbv_render_script.c`, through the embedded reel's `lv_embed_shot.c`) and any other host. `director_file.c` reads `scene3d_handover.h` from `src/gui/sdl3/scene3d/` for the 3D change's default length, and `director_pixels.c` reads `overview_hud_layout.h` from `src/gui/sdl3/` for the game's panels' layout; both by relative path, constants and types only.

### `src/winbolonet/winbolonet_core/`

Allowed tiers: T1 + T4

Shared HTTP, async event queue, WBN key storage. Includes `server_sim.h` (T1) only. Linked by every WBN-aware binary.

### `src/winbolonet/winbolonet_server/`

Allowed tiers: T1 + T4

Server tracker calls (`server/register`, `server/update`, lobby/map/teams/balance). Linked by binaries that run a server: WinBoloDS, WinBoloHeadless, SDL3 client (SP host), WinBoloIOS (SP, LAN and Internet host), Android `main` (SP host, and host of games other players join).

### `src/winbolonet/winbolonet_client/`

Allowed tiers: T4

User auth, comments. Linked by binaries with a UI: SDL3 client, LogViewer, WinBoloIOS, Android `main`.

### `tests/unit/`

Allowed tiers: T1 + T2 + T3 + T4

Privileged exception (see below) — in-process tests of bolo internals. Not shipped to players. Also links twenty-seven leaf `src/gui/sdl3` files and the one ImGui file `dialogs/imgui_nav_outline.cpp`, which keep public-only access rather than borrowing this directory's T2 — see [Linked GUI sources](testing.md#linked-gui-sources) for the list and the rule a file has to meet.

### `tests/`, `tools/`

Allowed tiers: T1 + T3 + T4 (by default)

Public-only. A test that needs T2 goes in `tests/unit/`, which has the `unittests` profile.

## Privileged exceptions

Four non-bolo directories are permitted to include T2 headers
today. Each has its own CMake profile in `cmake/bolo_lib.cmake`,
a scoped justification, and a written note of what it rests on.

Nothing here is time-limited, and nothing removes itself. Each
exception was granted because some fact about that directory is
true — it never ticks a sim, it is not shipped, it has one
consumer — and the **Rests on** line names that fact. If the fact
stops being true the reason for the exception has gone with it,
and the directory goes back under the ordinary rule. Whoever
makes that change is the one who has to notice: the build will
not complain, so a stale entry here is a lie about the codebase
rather than a broken compile.

### `src/mapeditor/`

The map editor edits `.map` files and does not run the simulation.
The bug class this architecture prevents is *asymmetric runtime*
behaviour; mapeditor has no runtime to be asymmetric with. It *may*
render a preview that disagrees with how the game later renders
the same map — that is a preview-accuracy concern, not a runtime-
asymmetry concern.

Scope: map-data structures (`bolo_map.h`, `pillbox.h`, `bases.h`,
`starts.h`, and friends) plus the map-render math it needs for
the editor preview.

The same scope covers the non-shipping map generators under
`src/mapeditor/tools/` — currently `make_tile_test_map.c`, the
`MakeTileTestMap` target (`EXCLUDE_FROM_ALL`, see
[TOOLS.md](../TOOLS.md#maketiletestmap)). They write `.map` files
through the same map-data headers and never tick a sim, so they
sit inside the editor's exception rather than needing one of
their own. They belong here and not in `tools/`, which is a
public-only directory — see the `tests/`, `tools/` notes under
[Per-directory notes](#per-directory-notes).

**Rests on** the editor never ticking the world. Remove this the
moment anyone adds in-editor playtest, live preview against a
running sim, or any other path that runs the sim from the editor:
at that point mapeditor joins the T1+T3+T4 group and the map-data
access moves behind T1 accessors.

The editor links `scenario_static` to check the script in its
scenario panel, to list the `game.*` calls for completion, and to
read the function catalogue and the op signatures behind its
trigger and function panes — ten calls, named in the
[`src/scenario/`](#srcscenario) notes — and that does not disturb any of the
above. The check makes no `ServerSim`: it is handed NULL where one
would go, which is why the one check that reads a map — the tag
check, which asks how many pills, bases and starts the map
carries — does not run in the editor and the panel says so. A
check that wanted it would have to build a sim, and that is the
in-editor playtest this exception is written against — so it is
not a thing to add quietly here.

### `src/braintest/`

BrainTest is a dev visualisation tool for inspecting bot brain
state. It is not shipped to players, only used internally for
bot development. The asymmetric-runtime bug class does not apply
because it is the only consumer of these introspection getters
and no production code path depends on them.

Scope: brain introspection (`bot_manager.h`, `brain_pathfinder.h`,
`brain_overlay.h`, `braincore.h`, `control_event.h`).

**Rests on** BrainTest being the only consumer of these getters.
Remove this the moment a second one needs the same access — at
which point the right answer is to deep-copy the introspected
state into POD types on a public header.

### `src/gym/`

The winbolo_gym ML training harness extracts observation and
reward signals from a running sim for reinforcement-learning
rollouts. It is an offline training tool, not shipped to players
in this form.

Scope: `GameSim` layout (`game_sim.h`) and the per-substruct
headers (`players.h`, `tank.h`, `shells.h`, `lgm.h`, etc.) used
for observation and reward extraction, plus two headers that keep
the gym's events and sounds the same as a game's:

- `obs_builder.h`, for `obsBuildEventsFrom` and `obsEventIsRead`.
  The gym and the in-game ML brain turn game events into the
  observation's events and sounds through that one function, so
  the gym holds no event switch of its own. `obsEventIsRead` is
  also the list the gym copies events off the server's queue by.
- `server_sim_internal.h`, for `SoundPick`, `soundPickOffer` and
  `soundEventIsSound`. The gym picks the agent's sounds with the
  same per-recipient pick the snapshot builder and the UDP drain
  use, so it hears what a bot in a game hears.

A new event type has to be given an answer in `obsEventIsRead`
and `EVENT_LAST` in `input_packet.h` moved to it; the unit test
`obs_events_every_type_classified` fails until both are done.

**Rests on** gym not being shipped to players. Remove this the
moment it ships in any player-facing distribution: at that point
the observation builder migrates onto the snapshot APIs the GUI
clients already use, and gym drops back to the standard
public-only access.

### `tests/unit/`

The `WinBoloUnitTests` binary asserts on in-process invariants
that have no T1 expression: wire-codec and channel-mux byte
layouts, per-client snapshot and terrain-copy state, client-side
view and overview bookkeeping, passive transport queue mechanics
under cross-thread access, subscriber-side ClientSim state after a
control-event publish. It is not shipped to players, has a single
consumer (CTest), and is not a runtime peer of the GUI / server /
mobile / wasm clients, so the asymmetric-runtime bug class does
not apply. The fuzz targets in the root `CMakeLists.txt` build under
the same `unittests` profile and on the same footing: they are not
shipped either.

Scope: broad, and deliberately so — a test asserts on the state
the code actually keeps. In practice it reaches the sim state
structs (`game_sim.h`, `players.h`, `tank.h`, `pillbox.h`,
`bases.h`, `shells.h`, `mines.h`, `lgm.h`, `starts.h`,
`allience.h`, `bolo_map.h`), both sim internals
(`client_sim_internal.h`, `server_sim_internal.h` and the
`server_sim_*` helper headers), the wire and transport layer
(`transport.h`, `transport_udp.h`, `transport_udp_internal.h`,
`channel_mux.h`, `bulk_transfer.h`, `netpacks.h`, `wire_codec.h`,
`wire_messages.h`, the control and command codecs;
`transport_udp_server_internal.h` for the per-slot upload reservation
and its expiry, which the loopback upload timeout tests drive with a
synthetic clock and which no T1 call reports), the client's
view and render internals (`viewport.h`, `overview_map.h`,
`interpolation.h`, `scroll.h`, `messages.h`), and the bot and
brain headers (`bot_manager.h`, `braincore.h`,
`brain_pathfinder.h`).

**Rests on** the binary not being a runtime peer: not shipped in a
player-facing distribution, and no consumer beyond CTest. Remove
this if either stops being true — at that point it is a peer like
any other and the bug class applies to it.

**Kept honest by** review of the scope list, not by that condition,
which is not expected to fire. The list above is the part that can
rot: it reached its present size by being appended to, a header at
a time, while the sentence describing it stayed still. So it is
read at each release — every T2 include a new T1 accessor has made
unnecessary comes off, and nothing goes on without a line saying
what it observes that T1 cannot. A list that grows across two
releases with nothing coming off means the review has stopped, and
the grant needs re-arguing rather than extending.

### Adding a new exception

A new exception requires the same structure: a directory with its
own CMake profile, a documented scope (which T2 headers and why),
and a written note of what it rests on — the fact about that
directory which makes the asymmetric-runtime bug class not apply,
stated so that when the fact changes the exception goes with it.
Without that, the default answer is "add a T1 accessor".

## Per-file T2 grants

The five privileged profiles above (`sim_owner`, `mapeditor`,
`braintest`, `gym`, `unittests`) grant T2 access at the directory/target level;
`scenario_host` grants none and so plays no part in this mechanism.
A finer-grained mechanism — `bolo_grant_internal_source_access` in
`cmake/bolo_lib.cmake` — grants T2 access at the individual source-
file level inside a target that is otherwise locked to `public/`. It
hands the file the same include path `sim_owner` has, scenario
surface included, so a granted file and a `server_sim_static` file
resolve the same headers.

It exists because some sim source files have to compile per-target
rather than join `bolo_static` or `server_static`. The reasons fall
into four categories.

**Compile-def divergence.** A TU has `#ifdef HAVE_STEAM` (or another
target-specific switch) and its gated code paths can't be archive-
dropped — every binary's view of the symbol surface must match its
own defines. Files in this category:

- `src/bolo/transport_udp_client.c` — `HAVE_STEAM` flips the
  `PLAYER_FLAG_STEAM_BUILD` bit in the JOIN_REQUEST path. Granted in
  WinBolo, WinBoloIOS, WinBoloDS, WinBoloHeadless, WinBoloBotHost,
  Android `main` and the web client.

**Per-target globals, `main()`, or target-specific stubs.** A TU
owns target-specific globals or the binary's entry point, or stubs a
sim-internal function whose production body lives in a static archive
the target deliberately doesn't link:

- `src/server/servermain.c` — the dedicated-server `main()` and the
  module globals it owns.
- `src/server/server_frontend_stubs.c` — stubs the T2 callbacks
  bolo's sim TUs expect when there is no UI. Stubbing a T2 function
  requires its signature visible.
- `src/server/ds_bot_child.c` — WinBoloDS only. It starts the server's
  own sandboxed Bot Host child. It calls the T2
  `transportUdpServerDsChildBegin`, `transportUdpServerDsChildEnd`,
  `transportUdpServerDsChildLost` and `transportUdpServerDsChildGiveUp`
  in `transport_udp.h` to give the child its join secret, to drop the
  child when it ends (its bots then wait for a Bot Host), to make the
  bots still waiting leave a game the child is lost for, and to tell the
  server it no longer wants the child (its bots then run in the
  server's process); it reads `transportUdpServerDsChildConnected` to
  end a child that stays unlinked and
  `transportUdpServerGetLockstepWaitMs` (also `transport_udp.h`) for
  its start line, and calls `botManagerGameStarts` in `bot_manager.h`
  so that each game has its own count of the child's restarts, and to
  wait for the next game after the child was lost.
- `src/braintest/braintest_lifecycle_stub.c` — not a per-file grant:
  BrainTest's whole target is built under the `braintest` profile, which
  gives every file T2. It is listed here because it has the same shape
  as the stubs around it. BrainTest deliberately
  omits `server_static`'s transport/WBN/maxmind chain, so the real
  `serverInstanceStartup` body in `server_lifecycle.c` isn't on its
  link line. The stub is a thin wrapper that forwards to
  `serverSimApplyInstanceConfig` (which lives in `server_sim_static`,
  reachable by both call paths) and stubs `serverInstanceTick` /
  `serverInstanceShutdown` as no-ops.
- `src/wasm/server_stubs_wasm.c` — the same shape for the web client,
  which links `server_sim_static` but not `server_static`. Its
  `serverInstanceStartup` forwards to `serverSimApplyInstanceConfig`,
  and its `serverInstanceTick` is not a no-op: the practice game's
  server is ticked from the page's loop, so it calls
  `serverSimLocalTick`, the lobby and round sequence the dedicated
  server's tick runs, declared in `internal/server_sim_lifecycle.h`.
  The grant covers those two declarations; the stub reaches no sim
  state of its own.
- The embedded map editor TUs in WinBolo, WinBoloIOS and Android `main`
  (`src/mapeditor/mapeditor.c`, `mapeditor_export.c`,
  `mapeditor_validate.c`) — sim-co-owner files from the editor that
  need T2 access regardless of which binary they're compiled into.

**Frontend sim-driver without per-actor ClientSim.** A frontend that
drives an in-process ServerSim with bots but doesn't allocate a
ClientSim per bot, so the wire-wrapper migration that routes SP-host
lobby mutations through the local transport doesn't apply.

- `src/gui/sdl3/bg_game.c` — the lobby-background animation. Mutates
  `lobbyPlayers[].teamNumber` via `serverSimSetTeamBatch` (paired with
  `serverSimReapplyTeamAlliances` after the batch) because there's no
  ClientSim per bot to call `clientSimNetSendTeamSet` on. The grant is
  bounded to that team-setter pair; the rendering helpers read
  `viewPlayer` via a parameter threaded from the render entry point,
  not via the sim's `viewPlayer` field, so they don't need privileged
  access.

**Sim leaf file in a binary without `bolo_static`.** A sim TU with no
calls into the rest of the sim, compiled from source into a binary
that links no `bolo_static`:

- `src/bolo/sim_rules.c` in the standalone `LogViewer`, the wasm
  log viewer and the `WbvRender` tool (`src/tools/wbv_render.c`, a
  console host for the viewer's reel) — the viewers name rules and phrase changes from its
  tables. It calls nothing but libc; its internal includes are there
  for the classic constants. `wbvsummary` and `fuzz_summary` compile
  the same decoder files and take the same grant
  (`src/tools/wbvsummary/wbvsummary.cmake`).

**A bot runner outside the server.** The Bot Host drives bot
ClientSims with the server's own bot runner, so it reads the bot and
transport internals, as `transport_udp_client.c` does. Three files
take a grant, each in the binaries that compile it:

- `src/bothost/bothost_main.c` in `WinBoloBotHost` — the standalone
  host and its `main()`.
- `src/bothost/bothost_embed.c` in WinBolo, WinBoloHeadless and
  `WinBoloBotHost` — the Bot Host inside a client, which
  `WinBoloBotHost` also compiles for its `--embed-child` mode. It
  defines `WINBOLO_BOTHOST_EMBED` and includes `bothost_main.c`, so it
  needs the same grant as that file. `bothost_main.c` is therefore
  compiled twice inside `WinBoloBotHost`: once as itself, with `main()`
  and the argument parsing, and once through `bothost_embed.c`, without
  them and with `botHostEmbedStart` and `botHostEmbedStop`. Every name in
  `bothost_main.c` is `static`, so the two copies share nothing.
- `src/bothost/bothost_rec.c` in `WinBoloBotHost`, WinBolo and
  WinBoloHeadless — the host's brain recordings, which read the bots'
  goal information through `bot_manager.h`.

The internal headers `bothost_main.c` includes, and so its embed copy
too, all from `src/bolo/internal/`: `tank.h`, `messages.h`,
`braincore.h`, `bot_manager.h`, `bot_worker_pool.h`, `channel_mux.h`,
`bulk_transfer.h`, `brain_sync.h`, `brain_pack.h`, `bot_host_link.h`,
`client_sim_internal.h`, `transport_control_codec.h`, `transport_udp.h`,
`transport_udp_internal.h`, `bot_host_guard.h`, `bot_host_pool.h` and
`bot_pool_resolver.h`. `bothost_rec.c` includes one, `bot_manager.h`.
The other files in `src/bothost/` include public headers only.

The concern behind the rule against new T2 exceptions does not apply
to these grants. The asymmetric-runtime
bug class is a frontend that writes the sim state behind its own copy of
the world, so that copy drifts from every other client's. The Bot Host is
not a frontend: it draws nothing and has no player's view. The ClientSims
it reads and writes are its own bots' ClientSims, built from the server's
snapshots as any client's are, and nothing of their state goes back to the
server. The server takes only the bots' keys, as it takes a player's, and
its own sim stays the authority. A fault in the host can make its bots
play badly; it cannot make any player's world differ from the server's.
The scope is bounded by the grant call of each target, which names these
files.

This is not a third tier of privileged exception. The grants are a
CMake-level workaround for archive packaging, not an architectural
relaxation: the files are sim co-owner code that happens to be
per-target. The asymmetric-runtime bug class doesn't apply because each
binary compiles its own copy of a granted file, no copy is shared
between binaries, and its T2 use is internal to the sim it co-owns.
Most granted files are compiled once in a binary; `bothost_main.c` is
compiled twice inside `WinBoloBotHost` (above), and the two copies share
no names.

**When NOT to use it.** If a *frontend* TU needs T2 — that's the bug
class this architecture exists to prevent. Add a T1 accessor instead.
Recent example: `src/headless/headless_main.c`'s `--cmd-stdin`
`--fast` dispatch used to be granted access; the fix was to add
`serverSimAcceptAlliance` / `serverSimLeaveAlliance` /
`serverSimSetPlayerName` to `server_sim.h`. If a TU could just join
`bolo_static` or `server_static`, do that instead.

## Layout on disk

The compile-time boundary is **two-tier**: `public/` (open to
external targets) vs `internal/` (sim-only, plus privileged
exceptions). The T3/T4 distinction inside `public/` is
documentation, not a separate directory.

```
src/bolo/public/       — T1 + T3 + T4 headers
src/bolo/internal/     — T2 headers
src/bolo/scenario_api/ — the scenario write and policy surface
src/bolo/              — sim .c files only (no headers)
src/scenario/          — the scenario runtime; public/ + scenario_api/
                         on its path, nothing in internal/
src/scenario_io/       — a scenario's files (container, manifest.json,
                         the chunk on a map); public/ alone on its path
```

Those are the source directories. The scripts a server plays also come
from directories that exist only at run time. Players' uploads land in
`Uploads/Scripts` (persist) and `Uploads/Session-<port>` (allow) under
a dedicated server's map root, and in `<prefpath>uploads/Scripts` and
`<prefpath>uploads/Session` on a desktop host; the sim holds whichever
one the policy picked (see
[scenario-internals.md](scenario-internals.md)). A player's own mods, and the copies "Save a copy" makes,
are in `<prefpath>Mods`, and Steam Workshop items are copied into
`<prefpath>Workshop`. What each directory may hold, the order a
listing merges them in and the flags that move them are in
`SCENARIO_API.md`, under [Uploads](../SCENARIO_API.md#uploads),
[Mods](../SCENARIO_API.md#mods) and
[The Steam Workshop](../SCENARIO_API.md#the-steam-workshop).

External targets get `src/bolo/public/` on their include path —
that single directory contains T1, T3, and T4 headers, so any
target with `public/` on its path can see all three. The four
privileged profiles (`mapeditor`, `braintest`, `gym`, `unittests`)
additionally get `internal/` and the flat `src/bolo/` directory.
`scenario_api/` is not part of either group: `scenario_host` gets
`public/` plus that directory, and the privileged profiles get it as
well so the funnel can be implemented and tested.
`src/bolo/`'s own target (`sim_owner` profile) has all three on
its include path
so internal-to-bolo includes can stay short (`#include "tank.h"`,
not `#include "internal/tank.h"`).

The single point of policy for include paths is
`cmake/bolo_lib.cmake`'s `bolo_apply_include_rules(target, profile)`
helper. Every target in the tree — desktop, iOS, Android, wasm,
server, headless, logviewer, gym, braintest, mapeditor, the scenario
runtime — is wired through it.
