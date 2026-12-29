# Frontends

Writing or changing a frontend: the callbacks, the platform
drivers, the renderer's lifetime and thread, the macOS menu bar and
the standalone dialogs.

## Writing a new frontend

A frontend is any binary outside `src/bolo/` that drives a `ClientSim`
or `ServerSim` through the public T1 API. Existing frontends are
`src/gui/sdl3/` (desktop), `src/android/` and `src/gui/ios/` (mobile),
`src/wasm/` (web), `src/headless/` (no UI), `src/braintest/` (dev
tool), `src/logviewer/` (replay viewer), and the dedicated-server
binary built from `src/server/`. Note: the dedicated-server binary
is not a pure T1-only frontend — `servermain.c` and
`server_frontend_stubs.c` are per-target sim runtime with T2 access
via per-file grant. (`server_dedicated_log.c`, formerly in that set,
now takes T2 through `server_round_log_static`'s `sim_owner` profile
instead, in the dedicated server and the web client alike.)
See [`src/server/`](include-rules.md#srcserver) and [Per-file T2 grants](include-rules.md#per-file-t2-grants).

### Client

A client frontend implements a set of `frontEnd*` callbacks declared
in `frontend.h` and drives a `ClientSim` through its per-tick API.

**Callbacks you must implement.** The sim calls these to push state
out — they are free functions linked statically against the sim, one
implementation per frontend binary. A minimal set:

- `frontEndDrawMainScreen` — main viewport render, called once per game tick
- `frontEndUpdateTankStatusBars` / `frontEndUpdateBaseStatusBars` — HUD updates
- `frontEndPlaySound` — sound effects from in-game events
- `frontEndStatusTank` / `frontEndStatusBase` / `frontEndStatusPillbox` — alliance and capture changes
- `frontEndSetPlayer` / `frontEndClearPlayer` — lobby roster updates
- `frontEndMessages` / `frontEndKillsDeaths` / `frontEndGameOver` — message and state updates
- `frontEndManStatus` / `frontEndManClear` — LGM (builder) state
- `frontEndRedrawAll` / `frontEndSetActiveClientSim` — UI bookkeeping

A headless frontend stubs them as empty functions; see
`src/headless/headless_frontend.c`. A real rendering frontend
implements `frontEndDrawMainScreen` against the per-frame view
buffers (`screen *`, `screenTanks *`, `screenBullets *`, `screenLgm *`)
the sim passes in.

**Setting up a client and connecting.** The complete frontend setup
for any game — SP, LAN host, LAN join, internet host, internet join —
is alloc-create-set-active-connect:

```c
ClientSim *cs = clientSimAlloc();
clientSimCreate(cs);
frontEndSetActiveClientSim(cs);
```

`clientSimAlloc` heap-allocates and zero-initialises. `clientSimCreate`
prepares the ClientSim for a connect call; game settings (gameType,
hiddenMines, startDelay, gameLength) install later via setters driven
by the connect handshake — the frontend never threads them through
construction. `frontEndSetActiveClientSim` must run **before** the
connect call: sync-replay fires `frontEndSetPlayer` /
`frontEndUpdateTankStatusBars` from inside the connect body and those
hooks look at the active-sim pointer to dispatch.

Then connect, either to an in-process ServerSim (single-player or
host-with-self):

```c
clientSimConnectLocalPassive(cs, serverSim,
                             playerName,
                             winbolonetGetCountryCode(),
                             clientType, clientFlags);
/* clientSimConnectLocal (active) for headless / gym — same shape,
 * but the local transport's tick also drives serverSimTick. Passive
 * leaves that to the host's timer thread. */
```

…or to a remote server via UDP (LAN, or internet via tracker — see
`client_net.h`):

```c
clientSimConnectUdp(cs, serverAddr, serverPort,
                   playerName,
                   winbolonetGetCountryCode(),
                   password, wbnApiToken, wbnServerKey,
                   wantRejoin,
                   trackerAddr, trackerPort);
```

The connect call does everything the frontend used to drive by hand:
picks the slot, installs the map blob the server sends, registers the
auto-subscriber so control events fan into the ClientSim, creates the
local tank, and applies the first snapshot. The frontend never sees
the map bytes, never picks a slot, never stamps a country code — it
supplies a `fallbackCountry` (cached from WBN) so the server has
something to fall back to when GeoIP can't resolve the joiner's IP,
and that's the only piece of identity the frontend hands over.

Post-conditions of `clientSimConnectLocal{,Passive}` are **synchronous**:
on successful return the map is installed, the local tank exists in
the assigned slot, the initial snapshot has been applied,
`clientSimGetConnectState(cs) == CLIENT_CONNECT_CONNECTED`. Post-
conditions of `clientSimConnectUdp` are **asynchronous**: transport is
bound and `JOIN_REQUEST` is queued; `clientSimGetConnectState(cs) ==
CLIENT_CONNECT_JOINING`. The remaining state arrives over subsequent
`clientSimNetTick` calls — frontends observe progress via
`clientSimGetConnectState` / `clientSimGetMapDownloadPercent` /
`clientSimIsInLobby` / `clientSimIsMapDownloadComplete`. No additional
install call is required; the transport drives the map install
internally on `CTRL_GAME_PHASE` transition or on no-lobby
`MAP_DOWNLOAD` completion.

On failure, the connect call writes a localised rejection reason into
the ClientSim that the frontend reads via
`clientSimGetConnectErrorReason(cs)`. One error-handling path covers
SP, LAN host, LAN join, internet host, and internet join.

**Ticking.** Alternating cadence — keys on odd ticks, full game on
even ticks. From `src/headless/headless_main.c`:

```c
InputPacket pkt;
clientBuildInputPacket(cs, &pkt, button, isShoot, isMine, isBrain,
                       isGameTick, playerNum, tick);

if (isGameTick) {
    clientSimGameTick(cs, &pkt, isBrain);
} else {
    clientSimKeysTick(cs, &pkt);
}

clientSimNetSendInput(cs, &pkt);   /* push to server or local sim */
clientSimNetTick(cs);              /* pull snapshot back */

if (isGameTick) {
    clientSimDisplayTick(cs, isBrain);
    /* eventually calls back into frontEndDrawMainScreen */
}
```

Lobby and chat actions go through dedicated send wrappers in
`client_net.h` — `clientSimNetSendChat`, `clientSimNetSendReady`,
`clientSimNetSendTeamSet`, `clientSimNetSendAllianceRequest`, etc.
Each wrapper builds a `ClientCommand` and submits it through
`clientSimSubmitCommand`, which routes to the reliable UDP carrier
or to `serverSimApplyCommand` under the mutex for in-process
clients. Never build wire packets directly; that's a T2 violation.
See [Adding a new client→server command](adding-a-feature.md#adding-a-new-clientserver-command) for the recipe.

**Tearing down.**

```c
clientSimDisconnect(cs);
clientSimDestroy(cs);   /* frees the ClientSim allocation itself */
```

`clientSimDestroy` is safe on NULL.

### Platform variants: share the logic, fork only the driver

The same client ships on several platforms — desktop (`src/gui/sdl3/`),
web (`src/wasm/`), and mobile (`src/android/`, `src/gui/ios/`). They differ
only in the *driver*: the mechanism that decides **when** to tick and
how to block or pump. Desktop ticks from an SDL timer thread; web ticks
from a blocking loop in `main` that waits on each browser animation
frame through ASYNCIFY, with a wall-clock accumulator (no threads, no
`SDL_AddTimer`); iOS ticks from the platform's frame callback; Android
ticks from a blocking loop in `main` with a wall-clock accumulator, as the
web does, which keeps running while the activity is paused so a hosted
game's client stays ticking. Everything else — the sim-driving *logic* —
is identical across platforms and must be **shared and called, never
copied per platform.**

**The rule.** A platform variant supplies its driver and its
genuinely platform-specific rendering. It does **not** re-implement the
tick cadence, the connect/landing sequence, or the sim-state-guarded
`frontEnd*` bodies. Those are the contract, and the contract has one
implementation that every platform calls. This is the same discipline
as `threads_static`: `threads.c` on every platform, `threads_wasm.c`
substituted under Emscripten, one symbol surface, callers unchanged
(`src/server/CMakeLists.txt`).

**The hazard this prevents.** When a new platform is brought up by
copying a peer frontend's tick loop or connect body wholesale and then
trimming the platform-specific parts, the copy is correct *the day it
is made* — and silently drifts every time the original gains a step.
The dropped step is not greppable (the function still exists, still
compiles, still mostly works), so category audits — "is every callback
registered?", "is any body an empty stub?" — miss it. Only a
line-by-line diff against the source of truth finds a body that dropped
a step mid-logic. Sharing the body removes the diff target entirely.

**The shared cores — call them, do not re-derive them.** They live in
`src/client_frontend/` (see its row in the directory table) and compile
into each frontend target rather than as a separate library:

- **The tick cadence** — `client_frontend_tick.c`
  (`clientFrontRunTickStep`). The alternating keys/game step, plus the
  lobby/countdown branch (tick the transport only — do not run a game
  tick in lobby), the gunsight-adjust consume into `pkt.flags`, and the
  keys-half transport pump gated on `clientSimTransportTicksServer` (an
  active local transport advances the server inside `tick()`, so a
  second pump would double-step the sim; passive-local and UDP clients
  keep the pump for snapshot-latency and event-sampling reasons).
  Canonical shape: the tick block under "Ticking" above
  (`src/headless/headless_main.c`). A frontend that owns a human at the
  wheel adds the lobby branch and gunsight consume the headless example
  omits; those additions belong in the shared core, not in each
  platform's copy.
- **The connect/landing sequence** — `client_frontend_connect.c`
  (`clientFrontAwaitJoin`). After `clientSimConnectUdp` the
  state is asynchronous: poll `clientSimNetTick` while
  `clientSimGetConnectState` is `JOINING`/`DOWNLOADING_MAP`, **break as
  soon as `clientSimIsInLobby`** (lobby-enabled servers deliver
  `CTRL_LOBBY_SETTINGS` before the map, so `inLobby` latches true while
  the connect state is still `DOWNLOADING_MAP`), and accept the join
  when `state == CLIENT_CONNECT_CONNECTED` **or** `clientSimIsInLobby`.
  A landing check that only accepts `CONNECTED` hangs every lobby join
  until timeout. See the connect post-conditions above.
  `clientFrontAwaitJoinStep` is one pass of the same wait, for a driver
  that draws while it waits (the iOS Connecting screen);
  `clientFrontAwaitJoin` is that step in a loop.
- **The sim-state-guarded `frontEnd*` bodies** —
  `client_frontend_common.c`. Several callbacks carry
  guard logic that is part of the contract, not cosmetics:
  `frontEndRedrawAll` skips the game-frame blit when `!clientSimIsRunning`
  or `clientSimIsInLobby` (so a mid-lobby roster update does not stomp
  the lobby UI); the status/draw callbacks drop stale-sim events via the
  active-`ClientSim` guard, whose test is `clientFrontIsActiveUiSim`
  (`client_frontend_common.h`) so the callbacks a driver keeps for itself
  make the same one; the settings toggles persist through
  `gameFrontSaveCurrentPrefs`. These guards belong in shared code so a
  platform cannot silently omit one.
- **The voice settings** — `src/gui/sdl3/voice_settings.c` holds the one
  body of the `windowSetVoice*` / `windowGetVoice*` functions the dialogs
  and `gamefront.c` call. Not in `src/client_frontend/` because it sits
  with the SDL3 status renderer that holds the tank-label microphone
  setting (`sdl3draw_status.c`); the desktop, iOS and web targets all
  compile it.
- **The newswire slide** — `src/gui/sdl3/newswire_slide.c`, through
  `sdl3DrawNewswireSlideStep` in `sdl3draw.c`: when a newswire that hides
  itself is on screen (the hold after the last message, the slide, the
  auto-hide setting). The desktop's full screen map and the touch layout
  draw from one slide, and the touch layout's newswire lines are drawn by
  the classic newswire's own helper in `sdl3draw_status.c`, in its
  fixed-width face. A platform's newswire calls these rather than timing
  or drawing its own. Android compiles them with `sdl3draw.c`.
- **The single-player lobby seeding** — `client_frontend_sp.c`
  (`clientFrontSeedBot`). One bot into one lobby slot: its mode and
  difficulty resolved through `serverSimResolveNewBotConfig` and written
  into the slot before the bot is made, so the brain loads with them; the
  bot created; the lobby's Bot Code dropdown pointed at the brain it runs;
  its team sent through the player's `ClientSim`. The single-player
  start in `gamefront.c`, which the desktop and iOS share, calls it per
  configured bot and the web's practice start once, for its one enemy
  bot.
- **The local server tick sequence** — `serverSimLocalTick` in
  `src/server/sim/server_sim_lifecycle_local.c`. Not a client core but the
  same rule: the order and conditions of the lobby and round steps a
  locally hosted server runs each tick (bot tick, sim tick, the game-over,
  game-start, countdown and return-to-lobby edges, the slot heartbeat and
  the bot-config publishes) have one body. The dedicated server's
  `serverInstanceTick` calls it with its network work in the hooks it
  takes and after the edge it returns, and the desktop and iOS clients
  reach it through that same `serverInstanceTick` in `server_static`;
  the web client's `server_stubs_wasm.c` calls it with no hooks.

When adding or maintaining a platform variant, the review question is
not "does it compile and mostly run?" but "does it call the shared core,
or does it hold its own copy that can drift?" A copy is a latent bug.

### Server

A server frontend creates a `ServerSim`, manages player slots, drives
the per-tick sim, and (for non-local servers) speaks the wire
protocol to remote clients.

**Creating a server.**

```c
ServerSim *sim = serverSimCreate("maps/everard.map", gameType,
                                 hiddenMines, startDelay, gameLen);
/* Variants:
 *   serverSimCreateCompressed   — in-memory map blob
 *   serverSimCreateRandomMap    — procedural map generation
 */
```

**Startup config.** `serverInstanceStartup` is the single entry point
that takes a `ServerInstanceConfig` and applies every cfg field
(lobbyEnabled / skipLobby / emptyResetEnabled / hasPassword /
botBrainPath / botAiType / autoLockOnGameStart / ranked / openHost /
serverLocks / viewPlayer / uploadPolicy / maxPlayers / …) onto the
sim, plus drives the UDP transport / WBN / tracker / NAT-portmap
bring-up when `cfg.acceptRemoteClients` is true.

```c
ServerInstanceConfig cfg;
memset(&cfg, 0, sizeof(cfg));
cfg.acceptRemoteClients = true;            /* false for SP, gym, braintest, bg_game */
cfg.lobbyEnabled        = true;            /* mutually exclusive with skipLobby */
cfg.emptyResetEnabled   = true;
cfg.hasPassword         = (password[0] != '\0');
cfg.botBrainPath        = "brains/GoalHunter/init.lua";
cfg.botAiType           = aiFull;
cfg.udpPort             = port;
/* …other transport / WBN / tracker fields… */

serverInstanceStartup(sim, &cfg);
```

For headless callers that don't run the UDP / WBN stack (gym,
braintest, bg_game, headless `--fast`), pass `cfg.acceptRemoteClients
= false` and `cfg.skipLobby = true` to enter running state directly.

**Player management.** Players join through the connect path on the
**client** side — `clientSimConnectLocal{,Passive}` calls
`serverSimLocalJoin` internally for in-process joins;
`clientSimConnectUdp` queues `PACKET_JOIN_REQUEST`, which the UDP
server handler turns into a join. Frontends never call into the
server's join machinery directly. Bots flow through a separate
publish path:

```c
serverSimRemovePlayer(sim, playerNum);
serverSimCreateBot(sim, playerNum, brainPath, "Name", aiFull,
                   gameType, hiddenMines);
```

The bot pool is process-global — call `serverSimBotPoolInit` once at
startup; multiple ServerSims share it.

**Lobby → running transition.** Driven by the all-ready detector
inside `serverSimLobbyCheckAllReady`, fired from the `CMD_READY` arm
of `serverSimApplyCommand` (`src/server/server_command_dispatch.c`)
after a ready-toggle. Every client — UDP, SP-host, bot — reaches the
same arm via `clientSimSubmitCommand`. The detector always enters
the countdown state, and `serverSimStartGame` runs when the countdown
expires. Single player and multiplayer, first round and later rounds,
all start this way.
The countdown is five seconds on a server that accepts remote
clients and 20 ticks on a server that does not (single player, the
browser game); only the length differs. The single player lobby shows no
countdown text and plays no countdown sound for it.

`serverSimStartGameInPlace` starts a round on the loaded world with no
countdown and no world reset. No game path calls it; unit tests use it
to start a round on a world they have set up by hand.

The detector entry points are private to `src/server/` — frontends
never call `serverSimStartGame` directly; they fire
`clientSimNetSendReady(cs, true)` and the server side decides what to
do with that signal.

**Ticking.**

```c
serverSimApplyInput(sim, &inputPacket);   /* buffer one client's input */
serverSimTick(sim);                       /* advance world */
serverSimBotTick(sim, aiYes);             /* run brains */
/* Build and broadcast snapshots through the transport */
```

**Pausing.** `src/server/sim/server_sim_pause.c` holds the server's
pause of the bots and of the whole game. A game pause has three causes:
the manual pause from the server console or its own `-cmd-stdin`, the
wait for a human player (`-pausewhenempty`), and a player's own pause.
`serverSimLocalTick` runs `serverSimPauseFrame` once a frame in every
state, and while the game is paused runs `serverSimPausedGameFrame` in
place of the bot tick and the sim tick, while the caller's network work
goes on.
The in-game votes go on in a paused game: `serverSimPausedGameFrame`
runs `serverSimGameVoteTick` once a frame and takes two a frame off a
passed vote's `returnToLobbyTicks`, as the two half-steps of a running
frame would. When that reaches 0 it ends a player's pause
(`serverSimPauseEndForGameOver`) and enters game over, and
`serverSimLocalTick` runs the same game-over edge as after a running
tick, so the game ends without a resume. A manual pause stays on.
A player asks with `CMD_PLAYER_PAUSE` (packet 238), which the dispatcher
hands to `serverSimPlayerPause`; it is apart from `CMD_PAUSE_SET`, which
the server refuses from every player. The player's pause is kept in
`pause.timeout`. Its timers (the 2 minute limit, the 30 seconds before
another player may resume, the 3 second countdown that ends it with the
game still paused, and the 60 second cooldown after it) are counted in
server frames in `serverSimPauseFrame`, not in game ticks, since a
paused game runs no tick. Each player's count of pauses is kept by
player slot and set to zero when that slot's player leaves
(`serverSimPauseNotePlayerLeft`, from `serverSimRemovePlayer`), so the
next player in the slot, or the same player joining again, has every
pause, and `serverSimResetGameWorld` clears the counts at the start of
every game and the return to the lobby.
Clients are told the state by `CTRL_PAUSE_STATE`, whose body is
`8 + MAX_TANKS` bytes: the flags, the reason, who, the seconds the
player's pause has left (2 bytes), the countdown, the cooldown, the
Pauses per player setting, then one pauses-left byte per player slot,
so one broadcast event serves every receiver. `publishPauseState`
publishes it on a change of the flags, of the reason or who while a
pause is on, of the countdown or the cooldown starting or ending, of
the setting, or of any player's count, and checks after each pause
change and once a frame; the seconds are not a change, because the
client counts them down from the event's arrival. The join sync sends
it while a pause is on or while the setting is above none. On the
client, `clientFrontPauseControl` (`src/client_frontend/`) is the one
function that decides what the pause controls show.

**Subscribers — control event delivery.** Servers fan out
`ControlEvent`s (alliance changes, player joins, phase transitions,
etc.) to registered subscribers:

```c
SubscriberHandle h = serverSimRegisterSubscriber(sim, deliverCb, ctx);
/* later */
serverSimUnregisterSubscriber(sim, h);
```

For in-process single-player, register a `ClientSim` directly with
the convenience helper:

```c
serverSimRegisterClientSubscriber(sim, cs);
```

**Tearing down.**

```c
serverSimDestroy(sim);   /* frees the ServerSim allocation itself */
```

`serverSimDestroy` is safe on NULL. Unlike pre-protectcore code, the
caller must NOT call `free(sim)` afterward — `serverSimDestroy` owns
the deallocation.

## Renderer / window lifetime

The SDL3 desktop client creates its window and renderer exactly once, at
startup (`sdl3DrawSetup`), and keeps both for the process lifetime. The
Steam overlay installs its Metal-layer hook against that renderer when it
is created, so the renderer must not be destroyed and recreated at
runtime — doing so invalidates the overlay's hook and crashes on some
macOS versions.

The same holds for the pop-out windows (Players, Map Overview, the info
windows, scenario panels), each of which has a renderer of its own. A
pop-out's window and renderer are created the first time it is opened and
then kept: closing it hides it, and the end of a game (`sdl3ImguiCleanup`)
hides it and frees only its textures. They are destroyed at process exit by
`sdl3ImguiDestroyPopOuts`, called from `sdl3DrawCleanup`.

Zoom changes and skin changes therefore reconfigure the existing renderer
in place rather than recreating it:

- **Zoom** — `sdl3DrawReconfigureZoom` rebuilds every zoom-dependent
  resource (tile atlas, fonts, status caches, man-status render target,
  and game render target) against the live renderer.
- **Skin** — `sdl3DrawReloadTiles` rebuilds the tile atlas and the 2D
  gunsight. The pop-out map overview uses the tile generation to refresh
  both textures on its own renderer.

Neither path may call `sdl3DrawCleanup` + `sdl3DrawSetup`, which destroy
and recreate the window/renderer. Those two remain the building blocks for
process start/shutdown and for any future OS-driven surface or device-loss
recovery — which would key off a device-lost event, never a user-initiated
zoom or skin change. As a guard, `sdl3DrawCleanup` asserts (via
`sdl3DrawSetReconfigureGuard`) that it is never entered while an in-place
zoom/skin reconfigure is in progress.

## Renderer thread ownership (SDL3 desktop)

The SDL renderer — and the Metal/GL command queue behind it — is **not**
safe to touch from two threads at once. All GPU work must run on the thread
that created the renderer (the main/render thread). This matters because the
hosted server tick does **not** run on the main thread: `serverInstanceTick`
fires from SDL's timer thread (`hostedServerTimerCb`), and the sim, while
applying that tick, calls back into `frontEnd*` callbacks. If one of those
callbacks draws, it races the main thread's `SDL_RenderPresent` and segfaults
inside the GPU driver — a real, historically-shipped crash.

**Rule: a `frontEnd*` callback reachable from the sim must never issue
renderer calls directly.** It caches the state it was handed; the main
thread's per-frame render pass repaints from that cache (or straight from sim
state). Concretely:

- **Icon panels** (bases/pills/tanks) — the callback does nothing; the
  per-frame `sdl3DrawMainScreen` repaints every icon from `clientSimGet*Alliance`.
- **Resource bars, man-status, kills/deaths, newswire text** — the callback
  is *cache-only* (`sdl3DrawStatus*Bars`, `sdl3DrawSetManStatus`,
  `sdl3DrawKillsDeaths`, `sdl3DrawMessages` all just store values). The
  render-thread pass rebuilds the textures / draws the text from cache each
  frame (`sdl3RenderTankBarsTex`/`BaseBarsTex`, `sdl3RenderManStatusTex` inside
  `sdl3RenderStatusPanels`; `sdl3RenderCachedText`).
- **Full redraw** (`frontEndRedrawAll`) — reachable from the tick via
  `playersSetPlayer`; it early-returns off the render thread since the main
  loop already repaints every frame. Legacy WM_PAINT relic, not needed under
  the SDL3 per-frame loop.

The lock order in `clientmutex.c` (threads mutex outer, client mutex inner)
serializes the tick against `clientRenderFrame`, but **`SDL_RenderPresent`
runs outside the lock** (it must, or every tick would stall on vsync), so
serialization alone does not make off-thread draws safe — they must not
happen at all.

**Guard / regression net:** `sdl3DrawOnRenderThread()` records the renderer's
creating thread and is `SDL_assert`ed at every GPU choke point
(`sdl3RenderStatusPanels`, `sdl3RenderCachedText`, the texture rebuilds). Any
future callback that draws off-thread trips the assert immediately in dev
builds. When adding a new `frontEnd*` callback that needs to show something,
cache + let the per-frame pass draw it; do not call `sdl3Draw*`/`SDL_Render*`
from the callback. (ImGui-panel data written from callbacks — e.g. the player
list — is read on the main thread and must likewise treat its shared state as
cross-thread.)

## macOS native menu bar

The SDL3 desktop client renders **two** menu bars on macOS:

- The cross-platform ImGui menu bar inside the game window — built
  once per frame by `renderMenuBar()` in `src/gui/sdl3/sdl3imgui.cpp`.
  This is what every other platform (Windows, Linux, wasm) sees.
- The macOS-native `NSMenu` attached to `NSApp.mainMenu` — built once
  at startup by `mac_menubar_install()` in
  `src/gui/sdl3/platform/mac_menubar.mm` and refreshed per-frame by
  `mac_menubar_refresh()`. macOS users expect a real menu bar at the
  top of the screen; the ImGui in-window bar remains available too.

The two bars are independent UI surfaces over the same underlying
sim. Both call into the same T1 client API
(`clientSimNetSend*`, `clientSimSet*`, `windowMenu*_toggle`,
sim-side actions). Neither bar reaches into sim internals.

### Contract — both bars in lockstep

**A user-facing menu item must exist in both bars, or a deliberate
exception must be documented in the code.** A macOS user with the
native menu bar focused and a Linux user with the ImGui bar must be
able to reach the same actions. The two surfaces today have a small
set of intentional differences:

- App > Preferences (⌘,) replaces the in-window WinBolo > Settings
  entry on macOS — the platform convention.
- Send Message, which opens the chat line on the game screen's HUD
  (`hud_chat.h`), uses ⇧⌘M on the native bar (⌘M is reserved for
  Window > Minimize on macOS) and ⌘M in the in-window bar on iPad.
  Everywhere, Key Setup binds three keys to it as well (`kiMessage`): by
  default Enter opens the line to the allies (to all when there are none),
  Shift+Enter opens it to all, and Ctrl+M opens it to whoever was chosen
  last, as the menu item does. A player who already uses the main Enter for
  something else keeps it, and both Enter keys start unbound.
- The dynamic per-player roster row in the in-window Players menu is
  not replicated natively. The Players Panel window owns that
  surface; the native menu has only the static action items.
- Window > Enter Full Screen (⌃⌘F) has no in-window twin. It sits with
  Minimize / Zoom / Bring All To Front, which are AppKit window
  commands, by macOS convention. It is not a divergence in behaviour:
  it calls `sdl3ImguiToggleFullScreen`, the same command Alt+Enter
  makes, which in a game is the full screen map that File > Overview
  in Window drives in both bars, and outside one is the app full
  screen flag.
- In the Log Viewer, the View menu's player lag view item has no native
  twin. It is there only while the "Player Lag View" setting is on. The
  Tank panel's check box turns the same view on and off on every
  platform. The comment after the Tank Builder Status item in
  `src/logviewer/platform/mac_menubar.mm` names this exception.

Add new exceptions sparingly and only with a justification — every
diverged item is a future asymmetric-UI bug.

### State flow

The native menu's per-frame state is a **snapshot push** from the
ImGui frontend, not a pull from the sim:

```
sdl3imgui.cpp (per frame, inside renderMenuBar context)
  populateMacMenuState(&mms, cs)           // gather flags from cs + UI globals
    ↓
  mac_menubar_refresh(&mms)                // apply to cached NSMenuItem pointers
```

`MacMenuState` (in `src/gui/sdl3/platform/mac_menubar.h`) is a POD
mirror of every checkmark, enable flag, dynamic title, and per-slot
roster field the native bar needs. Producer (`populateMacMenuState`
in `sdl3imgui.cpp`) and consumer (`mac_menubar_refresh` in
`mac_menubar.mm`) communicate only through this struct — neither
pulls anything live from `ClientSim` outside that producer call.

Pre-computing the gating flags GUI-side keeps the native consumer
free of sim state and ensures the two bars enable/disable items
under identical predicates: any `if (...)` that decides whether an
ImGui `MenuItem` is enabled has a corresponding field on
`MacMenuState` that drives `[NSMenuItem setEnabled:]`.

### Recipe — adding a new menu item

1. **Localize the label and tooltip.** Add `STR_*` ids per the
   [Localization](localization.md) file; the native bar reads the same
   `langGetText(STR_*)` via the `LANG_STR(id)` macro in
   `mac_menubar.mm`.
2. **Add it to the ImGui bar** in `renderMenuBar()`
   (`src/gui/sdl3/sdl3imgui.cpp`). Call a T1 send wrapper for the
   action — never build wire packets or call sim internals.
3. **Add it to the native bar** in `mac_menubar_install()`
   (`src/gui/sdl3/platform/mac_menubar.mm`):
   - Cache the `NSMenuItem *` in a `static` so the refresh can
     reach it.
   - Add a selector declaration and matching `- (void)onFoo:`
     method on `WBMenuBridge`. The method forwards to the same T1
     entry the ImGui handler called.
   - If the parent menu uses `setAutoenablesItems:NO` (the WinBolo
     and Players menus do), the refresh must explicitly drive
     `setEnabled:` — otherwise the item stays whatever it was at
     construction.
4. **Mirror enable / checkmark gating.** Extend `MacMenuState` with
   the predicate the ImGui code already computes. Set it in
   `populateMacMenuState` and consume it in `mac_menubar_refresh`.
   Don't recompute predicates inside the refresh — that's how the
   two bars drift.
5. **For items that need a `ClientSim`,** route through `g_clientSim`
   (the cached pointer set by `mac_menubar_set_clientsim`). NULL is
   acceptable during startup; handlers must early-return on NULL.

### Other platform native shells

`src/logviewer/platform/mac_menubar.{h,mm}` and
`src/mapeditor/platform/mac_menubar.{h,mm}` are the same pattern for
the LogViewer and MapEditor binaries — each has its own bridge,
its own state struct, and its own refresh. They share the
`LANG_STR()` convention with the SDL3 client. The mobile clients
(`src/gui/ios/`, `src/android/`) and the wasm build don't have a system
menu bar; they ship only the ImGui in-window bar.

## Standalone ImGui dialogs — controller navigation and quit

Every blocking dialog under `src/gui/sdl3/dialogs/` (welcome, lobby,
settings, keysetup, onboarding, …) creates its **own** ImGui context and
runs its **own** SDL event loop. Two things therefore have to be wired
up per dialog rather than inherited: the controller, because the context
is per-dialog, and the quit, because the event loop is. Missing any of
them silently breaks that dialog with no compile error.

Controller navigation needs two separate paths enabled, and missing
either one breaks the pad on that dialog:

- **Path B — native SDL gamepad** (non-Steam launches). The ImGui SDL3
  backend turns raw gamepad events into nav, but only when
  `ImGuiConfigFlags_NavEnableGamepad` is set on the context.
- **Path A — Steam Input** (Steam / Steam Deck launches). Steam
  intercepts the pad so the backend never sees it; the
  `imguiSteamNav*` bridge (`src/gui/sdl3/imgui_steam_nav.h`) injects
  keyboard-nav events instead, and only works if its per-frame helpers
  are called.

### Contract — every standalone dialog must

1. Set **both** nav flags on its context, right after creating it:
   ```c
   io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
   io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
   ```
2. `#include "../imgui_steam_nav.h"`.
3. Call the bridge **once per frame, immediately after
   `ImGui::NewFrame()`**:
   ```c
   imguiSteamNavActivateMenuSet();
   imguiSteamNavFeedCurrentContext();
   ```
   `imguiSteamNavFeedCurrentContext()` is a no-op when Steam Input has
   no active controller, so it is safe on every platform.

A dialog that re-creates its context mid-loop (e.g. `imgui_settings.cpp`
after launching the key-setup dialog) must re-apply the flags on the new
context, but the per-frame helpers already cover it since the loop calls
them every frame.

`src/gui/sdl3/dialogs/imgui_keysetup.cpp` is the canonical reference —
copy its context setup and per-frame preamble when adding a dialog.
The iOS Connecting screen (`imgui_connecting.cpp`) follows the same
contract.

On iOS, `dialogDrawNavOutline` (`imgui_nav_outline.cpp`), which every
dialog calls once a frame before `ImGui::Render()`, also runs the
shared touch handling in `imgui_touch.cpp`: the on-screen keyboard
without auto-capitalisation or autocorrect, and dragging a finger to
scroll. A dialog gets both by calling the nav outline as the contract
already asks.

### Contract — every standalone dialog must also end the application

A quit reaches whichever loop is running and stops there. Read as
"close me" — which is what every dialog did before — Cmd+Q in the game
browser closed the browser and left the player on the menu. So the
poll loop has to recognise one and end the loop:

```c
if (dialogHandleQuitEvent(window, &ev)) { /* dialog's own close path */ }
```

`dialogHandleQuitEvent` (`imgui_dialog_utils.h`) wraps
`dialogQuitClassify` in `dialogs/dialog_quit.cpp`, which is where the
decision actually lives. Three points it is easy to get wrong:

- **A quit is not a cancel.** Cmd+Q, Alt+F4 and the window's close box
  end the application. The gamepad's B button reaches the loop as a
  close request `dialogHandleGamepadCancelEvent` forged, carrying
  `DIALOG_CLOSE_IS_GAMEPAD_CANCEL` in `window.data1`, and only closes
  the dialog. Call the gamepad helper **before** the quit check so the
  marker is on the event by the time it is classified.
- **The dialogs do not call `windowSetQuitting` themselves.** They are
  linked into the standalone Log Viewer and Map Editor too, which have
  no application loop, and the direct call breaks the `LogViewer` link.
  The host registers what a quit means — `winbolo.c` calls
  `dialogSetQuitHandler(windowSetQuitting)` at startup — and with
  nothing registered a quit just closes the dialog.
- **Closing a dialog is not the application ending.** A dialog closes
  on a quit the same way it closes on Cancel, so the front end asks
  `windowIsQuitting()` rather than reading the dialog's result.
  `gameFrontDialogs()` asks once per turn of its state machine and
  stops unwinding. `windowIsQuitting()` reads `quitRequested`, not
  `winboloQuit`: the game loop sets `winboloQuit` TRUE on the way in as
  its default answer, so it cannot say whether the player asked for
  anything.

A screen that owns the window for a while rather than being one of
these dialogs — the embedded map editor, log viewer and spectator —
runs its own loop and cannot see the host's flag. Each separates
leaving from quitting and reports which happened
(`mapEditorAppQuitRequested()`, `logViewerAppQuitRequested()`), and the
`gameFrontDialogs()` case that ran it hands the answer to
`windowSetQuitting()`. A run that can raise such a flag must clear it
on entry, or the next caller to ask inherits someone else's quit.
