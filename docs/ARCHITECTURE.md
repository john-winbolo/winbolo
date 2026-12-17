# WinBolo Architecture

This file is the rules: what code may reach what, and what every change
has to respect. It is short on purpose. How to do a particular job is in
a file of its own under [`architecture/`](architecture/) — find the job
in "Where to read next" and read that file as well as this one.

## The one rule

**Code outside `src/bolo/` reaches the simulation only through the
headers in `src/bolo/public/`.** `ClientSim` and `ServerSim` are opaque
handles; everything about a game is read and changed by calling a
function on one of them.

The bug this prevents is a feature that works in one binary and silently
fails in another. Before the rule, the desktop client read sim state
directly, and a feature written that way did nothing on the dedicated
server, the headless runner, the gym, the mobile clients or the web
client, because those binaries did not run the desktop's code. A feature
that goes through `public/` runs the same code in every binary.

## The header tiers

| Tier | What it is | Where | Examples |
|---|---|---|---|
| **T1** | The sim's public API. Opaque handles, no struct access. | `src/bolo/public/` | `server_sim.h`, `client_sim.h`, `client_net.h` |
| **T2** | Sim internals: state structs, wire protocol, sub-systems. | `src/bolo/internal/` | `game_sim.h`, `tank.h`, `players.h`, `netpacks.h`, `transport_udp.h` |
| **T3** | Per-frame data the sim publishes for drawing, and the `frontEnd*` callbacks. | `src/bolo/public/` | `frontend.h`, `client_render.h`, `screentank.h`, `viewport_types.h` |
| **T4** | Plain types and constants. | `src/bolo/public/` | `types.h`, `global.h`, `game_limits.h`, `bolo_addr.h` |

The build knows two directories, not four tiers: `public/` (T1, T3, T4)
and `internal/` (T2). T3 and T4 are names for what a public header is
for. A third directory, `src/bolo/scenario_api/`, holds the calls a
scenario script changes the world through; only the scenario runtime,
the sim and the directories with an exception (below) see it.

## Who sees what

Each target gets its include path from one function,
`bolo_apply_include_rules(target, profile)` in `cmake/bolo_lib.cmake`.

| Code | Sees | Why |
|---|---|---|
| `src/bolo/`, `src/server/` libraries, `brains/` | `public/` + `internal/` + `scenario_api/` | They are the sim. |
| `src/scenario/` | `public/` + `scenario_api/` | The scenario runtime. No sim internals. |
| Every frontend and tool: `src/gui/`, `src/gui/ios/`, `src/android/`, `src/wasm/`, `src/client_frontend/`, `src/headless/`, `src/logviewer/`, `src/winbolonet/`, `src/scenario_io/`, `src/bothost/`, `src/bothost_child/`, `src/cpu_speed/`, `tests/`, `tools/` | `public/` | The one rule. Some targets hold per-file grants; see Exceptions. |
| `src/mapeditor/`, `src/braintest/`, `src/gym/`, `tests/unit/` | `public/` + `internal/` + `scenario_api/` | Exceptions, below. |

What each directory is for, and the notes that go with it, are in
[architecture/include-rules.md](architecture/include-rules.md).

## What code outside the sim must do

1. **Reach the sim through T1 only.** Construct, drive and query it
   through `client_sim.h` and `server_sim.h`. Do not assume struct
   layout.
2. **Need something T1 does not offer? Add a T1 accessor.** Declare it
   in `client_sim.h` or `server_sim.h`, implement it in `src/bolo/`,
   call it. Never add an internal header to a frontend's includes. If
   the accessor would return an internal struct, keep the struct opaque
   and add getters for the fields needed.
3. **Send, do not write.** A frontend that wants to change the game
   calls a send wrapper in `client_net.h` (`clientSimNetSendChat` and
   its neighbours). The wrapper builds a command and the server applies
   it. A frontend never builds a packet and never writes sim state.
4. **Treat T3 data as read-only.** The sim fills it; a renderer draws
   it.
5. **For terrain the player remembers, read `clientSimGetOverviewMap`,
   never `clientSimGetBrainMap`.** The second is what bots reason over
   and holds ground the player has not seen. See
   [architecture/terrain.md](architecture/terrain.md).

## Rules that hold in every change

These are one line each here. The file named has the reason and the
detail.

- **A server event is published once and reaches every kind of
  listener.** A change published to in-process listeners but not to the
  wire breaks network games; the reverse breaks single player with
  bots. [adding-a-feature.md](architecture/adding-a-feature.md)
- **A new `frontEnd*` callback needs a body in every binary that links
  the sim** — desktop, iOS, Android, web, headless, BrainTest and the
  dedicated server — even if the body is empty.
  [frontends.md](architecture/frontends.md)
- **A `frontEnd*` callback never draws.** On the desktop the sim calls
  it from the timer thread. It stores what it was given and the main
  thread draws from that. [frontends.md](architecture/frontends.md)
- **The window and renderer are created once and kept.** Zoom and skin
  changes rebuild resources against the live renderer.
  [frontends.md](architecture/frontends.md)
- **Platforms share the logic and differ only in the driver.** Code
  every client runs goes in `src/client_frontend/` or `src/gui/sdl3/`,
  not in one platform's directory.
  [frontends.md](architecture/frontends.md)
- **Text a player reads comes from the string table.** No English
  literals in UI code. Text the dedicated server prints for its
  operator stays English and does not use the table.
  [localization.md](architecture/localization.md)

## Exceptions

This is the whole list. Each one rests on a fact about that code; when
the fact stops being true the exception ends and the code goes back
under the one rule. The reasons and scopes are in
[architecture/include-rules.md](architecture/include-rules.md).

| What | Gets | Rests on |
|---|---|---|
| `src/mapeditor/` | T2, for map-data structures | The editor never runs a sim. |
| `src/braintest/` | T2, for bot brain inspection | It is a developer tool and the only reader of those getters. |
| `src/gym/` | T2, for observations and rewards | It is not shipped to players. |
| `tests/unit/` and the fuzz targets | T2, to assert on state the sim keeps | They are not shipped and do not run beside the game. |
| Per-file grants (`bolo_grant_internal_source_access`) | T2 for one source file in a public-only target | The file is the sim's own code that has to be compiled per target: `transport_udp_client.c`, `sim_rules.c`, a `main()`, a stub for a sim function, the embedded map editor's files, `bg_game.c`, the dedicated server's `ds_bot_child.c`. |
| Per-file grants for the Bot Host (`bothost_main.c`, `bothost_embed.c`, `bothost_rec.c`) | T2, for the bot runner and transport internals | It is not a frontend: it draws nothing, runs only its own bots, and the server takes only their keys. |

A frontend file that needs T2 is never a reason for a new grant. Add a
T1 accessor.

One include breaks the rule today and is not an exception:
`src/headless/headless_main.c` includes
`../bolo/internal/server_sim_lifecycle.h` by path, for lobby and
lifecycle functions that have no T1 form. It is listed in
`cmake/check_internal_include_paths.cmake` so that the check passes; do
not copy it, and take it off that list when it is fixed.

`src/bolo/scenario_api/` is not an exception. It gives the scenario
runtime less than a privileged directory gets, not more: `public/` plus
the scenario entry points, and no internals.

## How the rules are checked

There is no CI; these run in the local build and `ctest`.

| Rule | Check |
|---|---|
| A public-only target cannot include a T2 header | The build: `internal/` is not on its include path. |
| The `gui`, `runtime_only` and `scenario_host` profiles stay that narrow | `ctest -R include_rules.internal_hidden_from` builds a file that includes `tank.h` under each and expects the compiler not to find it. |
| A frontend cannot see `scenario_api/` | `ctest -R include_rules.scenario_api_hidden_from_gui` |
| No file outside `src/bolo/` includes an internal header by path | `ctest -R include_rules.no_internal_include_by_path` |
| Everything else in this file | Review. |

"T3 is for code that draws" is a description, not a checked rule: the
sim's own files fill the T3 lists, and every binary that links the sim
includes `frontend.h` to implement its callbacks.

## Where to read next

| You are | Read |
|---|---|
| Adding a T1 accessor, a feature that crosses input, sim and drawing, a server event, a client→server command, or a wire message | [architecture/adding-a-feature.md](architecture/adding-a-feature.md) |
| Adding or changing UI text, or a translation | [architecture/localization.md](architecture/localization.md) |
| Writing or changing a frontend, a `frontEnd*` callback, a platform driver, the macOS menu bar or a standalone dialog | [architecture/frontends.md](architecture/frontends.md) |
| Changing sockets, addresses, LAN discovery, hole punching or reliable delivery | [architecture/networking.md](architecture/networking.md) |
| Changing what terrain a client is sent or remembers | [architecture/terrain.md](architecture/terrain.md) |
| Calling WinBolo.net, or changing which binary links which WinBolo.net library | [architecture/winbolonet.md](architecture/winbolonet.md) |
| Changing how the sim, the scenario runtime and the hosts fit together | [architecture/scenario-internals.md](architecture/scenario-internals.md) |
| Linking a renderer file into the unit tests | [architecture/testing.md](architecture/testing.md) |
| Asking for an exception, a per-file grant, or what one directory may include | [architecture/include-rules.md](architecture/include-rules.md) |

Some comments in the source cite a section by name and give this file as
its place. Those sections are here:

| Section | File |
|---|---|
| Who may include what; Privileged exceptions; Adding a new exception; Per-file T2 grants; Layout on disk | [include-rules.md](architecture/include-rules.md) |
| Writing a new frontend; Platform variants; Renderer / window lifetime; Renderer thread ownership; macOS native menu bar; Standalone ImGui dialogs | [frontends.md](architecture/frontends.md) |
| Adding a new capability that needs sim internals; Adding a feature end-to-end; Worked example — adding a chat message; Adding a new server event; Load-bearing wire-only exceptions; Adding a new client→server command | [adding-a-feature.md](architecture/adding-a-feature.md) |
| The channel-mux reliability layer; Networking: addresses and sockets | [networking.md](architecture/networking.md) |
| Per-client terrain | [terrain.md](architecture/terrain.md) |
| Localization | [localization.md](architecture/localization.md) |
| WinBolo.net subsystem | [winbolonet.md](architecture/winbolonet.md) |
| Linked GUI sources | [testing.md](architecture/testing.md) |
| `src/bolo/scenario_api/` | [scenario-internals.md](architecture/scenario-internals.md) |

## What belongs in these files

These files are useful only while they are short enough to read before a
change. To keep them that way:

- **Write a rule, its reason, and how it is checked.** That is what a
  reader cannot get from the code.
- **Do not list what the build already lists.** Which files a target
  compiles, which functions a header declares and which binaries link a
  library are in `CMakeLists.txt` and the headers. A note about one of
  them goes in a comment beside it, where a change to the list is a
  change to the note.
- **Do not count.** "The twenty-seven files" is wrong the day a
  twenty-eighth is added.
- **Do not describe how a feature works here.** A mechanism is
  documented in the header that declares it. A doc file gets a
  paragraph only when the mechanism sets a rule other code has to
  follow.
- **A new exception goes in the table above in one row**, with what it
  rests on, and nowhere else in this file.
- **Prefer a check to a sentence.** A rule "upheld by review" that
  could be a `ctest` entry should be one.
