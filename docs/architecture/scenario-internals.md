# Scenario internals

How the sim, the scenario runtime in `src/scenario/` and the hosts
fit together. The scripting API a scenario author writes against is
in [SCENARIO_API.md](../SCENARIO_API.md).

## `src/bolo/scenario_api/`

Not a T2 grant, and it widens nothing — it is recorded here because
it is the other place `cmake/bolo_lib.cmake` decides who sees what,
and because it carries the same kind of condition its neighbours do.
The directory is a third peer beside `public/` and `internal/`, and
the `scenario_host` profile that reads it sees `public/` plus that
directory and no sim internals at all.

It holds the entry points a scenario changes the world through — the
op funnel, the policy vtable, the tick and state registrations — and
the POD types they take. Reads are ordinary T1 accessors on
`server_sim.h` and events are the control bus, so this is the whole
of the non-public scenario surface.

Scope: `scenario_defs.h` and `server_sim_scenario.h`. `sim_owner`
sees them to implement the funnel and `unittests` to drive it, and
because `server_sim_internal.h` includes `scenario_defs.h`, the other
three privileged profiles (`mapeditor`, `braintest`, `gym`) see the
directory too; they already see the whole tree. `gui` and
`runtime_only` do not, so a frontend translation unit that includes
the funnel header fails to compile. That is checked rather than
assumed: the CTest entry `include_rules.scenario_api_hidden_from_gui`
builds exactly such a translation unit under the `gui` profile and
expects the build to fail. One POD the funnel's payloads use,
`ScnTable`, lives in `public/scenario_table.h` rather than here,
because it is also the parameter of the public `serverSimCreateBot`;
a type a public call takes cannot live behind this door.

**Rests on** these being server-authoritative entry points, the same
footing the lifecycle start functions already have: a frontend that
wants to change the world sends a command, and a scenario is the one
caller whose intent is applied directly. Revisit it the moment a
second kind of caller needs the funnel, or a call in here becomes
something a frontend legitimately makes — at that point the calls
that qualify move to `public/` under the ordinary T1 rule and the
directory keeps only what is left.

**The one call that qualifies and stays.**
`scenarioCheckRulesFromClassic` takes no `ServerSim` — it is the
rules check the map editor makes holding a script and no round — so
the rule above would send it to `public/`. Its return type is what
keeps it here: it answers `ScnOpResult`, which is declared in
`scenario_defs.h`, and moving the declaration out would put a
`scenario_api/` type in the tier every target sees. It is the
`ScnTable` condition read the other way round — a type a public call
takes cannot live behind this door, and a call that answers a type
behind this door cannot move out in front of it.

**The consumer: `src/scenario/`.** `scenario_static` is the one
target under the `scenario_host` profile and the proof that the two
headers build against `public/` alone. Its shape follows from the
profile: every read a binding makes is a T1 accessor on
`server_sim.h`; every write goes through `serverSimApplyScenarioOp`,
except a round's rules table, which the boot writes whole through
`serverSimApplyScenarioRules` — the funnel's refusals, one check of
the set as `serverSimCheckScenarioRules` makes it, and nothing written
when that check fails;
events arrive through the ordinary subscriber bus; and the sim
reaches back into the host only through registered pointers
(`serverSimSetScenarioTick`, `serverSimSetScenarioRoundBoot`,
`serverSimSetScenarioRoundStart`, `serverSimSetScenarioMapChanged`,
`serverSimSetScenarioReload`, `serverSimSetScenarioMapScripted`,
`serverSimSetScriptUploadAccept`, and the policy vtable), because the
sim library cannot link the scenario library. Two things go the other
way as data instead, so the sim can act on them with the host gone.
The host hands over a
`ScnLobbyTemplate` by value and the sim seats and reconciles it
without calling out; it hands over the scenario's identity — the
source, the name, the file name, the description and the extra-teams
flag — through `serverSimSetScenarioIdentity`. The two are kept apart
because they have different lives: the template is re-read every time
a lobby is seated or reconciled, and the identity is only copied onto
the lobby-settings event. The frontend-facing header is
`scenario_host.h`, which includes `server_sim.h` and nothing from this
directory, so the dedicated server, the desktop host and the headless
runner attach a scenario without seeing the funnel.

**The sim and transport libraries do not call `src/scenario/`.** That
is the rule the registered pointers exist for, stated outright:
nothing in the sim or
transport libraries — `server_sim_static`, `server_static`, and
anything else linked into them — calls into `src/scenario/` or
includes a header from it; they reach the scenario library only
through the registered pointers above. The one file under
`src/server/` that does include one is `servermain.c`, and it is in
neither library: it is WinBoloDS's own `main`, built into that binary
alone, and a host on the same footing as `headless_main.c` and
`gamefront.c`, which attach the scenario host the way it does.

**The upload accept callback.** `serverSimSetScriptUploadAccept`
registers a `ScriptUploadAcceptFn` — `bool (*)(void *ctx, const char
*dir, const char *name, const uint8_t *bytes, uint32_t len,
ScriptUploadRefusal *why)` — which the transport calls through
`serverSimScriptUploadAccept` from `serverFinishScriptUpload` once a
script upload has arrived whole. It is a callback rather than a call
for the reason the lister is one: reading a package and running a
script are the scenario library's to do. The host's callback is
`scnUploadAccept` in `src/scenario/scenario_host.c`, registered by
`scenarioHostRegisterScenarioLister` with the sim as its context, and
it checks in this order: that scripts are on at all; that the name
ends in `.scenario` or `.lua`; and that no directory ahead of the
landing one in the listing's order holds a file of that name, asked
again of each directory with a stat because one may have been put
there since BEGIN asked the listing. Then it writes the bytes to a dot
file in the landing directory and reads them back the way the listing
would — a package's `manifest.json`, a loose script's table through
the stub VM — and refuses a file that will not read, one that asks for
a newer `api` than the server runs, one whose `kind` the server does
not know, and one bound to a map, which is sent as its map instead.
Only then is the dot file renamed over `<dir>/<name>`, in one step, so
a refusal or a failed write leaves nothing behind. A refusal fills
`why` with a `SCRIPT_REFUSE_*` code and its numbers, which the sender
is told in the DONE reply, and one line of text for the console. The
persist caps — how many files and how many bytes the persist directory
may hold — are not among those checks, and the callback never sees
them: they are the transport's, which holds them and enforces them at
BEGIN and again in `serverFinishScriptUpload` before the callback is
called, since another upload may have landed in between. With no
callback registered, BEGIN refuses a script with
`LOBBY_REJECT_UPLOAD_DISABLED` before a byte of it is sent, as it does
when the script upload policy is `OFF` or the sim holds no landing
directory (`udp_server_dispatch.c`).

**The landing directories are the sim's.** Where a script a player
uploads lands is decided once, by `serverInstanceResolveScriptDirs`,
which `serverInstanceStartup` calls first
(`src/server/server_lifecycle.c`): nowhere under `OFF`; under
`PERSIST` the configured directory, else `<map root>/Uploads/Scripts`;
under `ALLOW` the configured session directory, else
`<map root>/Uploads/Session-<port>`. The answer goes onto the sim
through `serverSimSetScriptUploadDir`, and again through
`serverSimSetScriptSessionDir` — but only on a host that takes remote
clients under `ALLOW`, and as `""` everywhere else, because the
welcome-screen sim runs startup too and on a desktop its map root is
inside the application bundle. The session directory is the one the
server empties, through `serverSimEmptyScriptSessionDir`: at startup,
at shutdown (`serverInstanceShutdown`) and at the lobby reset when the
last player leaves (`serverSimResetLobbyToDefaults`, which first takes
the session's files off the lobby's list). The policy and sharing
setters sit beside them on `server_sim.h` and are called from the same
startup: `serverSimSetScriptUploadPolicy` and
`serverSimSetScriptSharing`. The transport and the scenario host both
read `serverSimGetScriptUploadDir` — the transport at BEGIN and when an
upload finishes, the host when it lists the uploads directory, reads a
file out of it and loads a pick from it — and neither works the path
out for itself, so the directory a script is written to and the one it
is listed and played from cannot come apart.

**The script-directory change counter.**
`serverSimNoteScriptDirsChanged` bumps, and `serverSimScriptDirsGen`
reads, one count of the changes this process has made to a scripts
directory, declared in `public/server_sim.h` and defined in
`src/server/sim/server_sim_accessors.c` as an atomic. It is
process-wide because the cache it keeps honest is: the listing cache
in `scenario_host.c` — `SCN_DIR_CACHE_SLOTS` slots, one for each of
the `SCN_MOD_DIRS_MAX` directories a listing merges and one spare —
serves every sim in the process, from the tick thread and from a
desktop's UI thread alike. A slot is keyed on the directory's path,
its modify time, the count as it stood before the read, and the name,
modify time and size of every script file in it, and a slot whose
count is not the current one is read again. The count is in the key
because the kernel stamps a directory too coarsely to see a change
made straight after a read, and the server makes such changes itself.
So every writer of a scripts directory bumps the count once it has
written; a writer that does not leaves a listing that can go on
offering a file that is gone, or missing one that has arrived. The
writers today, by what they write:

- The sim: `serverSimEmptyScriptSessionDir`
  (`server_sim_accessors.c`), when emptying the session directory
  removed a file — at startup, at shutdown and at the last-player
  lobby reset.
- The scenario library, in `scenario_host.c`: `scnUploadAccept`, once
  an upload is renamed into the landing directory;
  `scenarioHostSaveLocalScript`, once "Save a copy" has put a server's
  script in `<prefpath>Mods`; and `scenarioHostPackLooseScript` twice,
  once for the `.scenario` it packs beside the loose script and once
  for the `.lua` it moves into `Mods/Sources`.
- The desktop's Workshop code: `workshopSyncRunWith` in
  `src/gui/sdl3/workshop_sync.c` at three points in
  `<prefpath>Workshop` — removing the old file of an item whose file
  changed its name, copying an item in, and removing the file of an
  item no longer subscribed — and `wsRecordId` in
  `src/gui/sdl3/dialogs/imgui_settings_workshop.cpp`, which writes a
  published item's Workshop id into the package that was sent.

The Workshop writers are `gui`-profile files, built into `WinBolo`, and
reach the counter the ordinary T1 way, by including `server_sim.h`;
nothing about the counter is behind `scenario_api/`.

**How a round start reaches the scenario.** A start makes exactly two
calls into it, both through `serverSimScenarioStartCall` in
`src/server/sim/server_sim_round.c`: the boot, before the start batch
picks a square or a tank is built, and the round-start call once the
world, the tanks and the roster are built and the state already reads
running. `src/scenario/scenario_host.c` answers them with
`scnRoundBootLocked` — a fresh Lua state, the chunk run again in it,
the table read again, then the rules — and `scnRoundSetupLocked`,
which is `on_setup`. Four things hold across both calls, and a fifth is
settled before either of them runs:

- The setup window is open. The funnel refuses every op while a start
  is in progress, and the window is what lets the ops through; the six
  roster ops are the exception and keep their refusal either way,
  because what that guard exists for is a roster edit re-entering the
  all-ready detector.
- The frame's game-event buffer is put back to what it held on entry.
  What a scenario arranges is the world the round begins in rather than
  something that happened in it, so it rides the opening snapshot's own
  tank, base and pill lists: sixteen bases dealt at setup arrive as
  sixteen owners with no captures in front of them.
- The map-change callback is installed. Only a running tick installs it
  otherwise, and a start is not one, so without this every terrain
  square a scenario writes would reach the server's own map and no
  client's.
- The stats funnel in `serverSimAddEvent` is skipped. The state reads
  running by the time the round-start call is made, so without this the
  same sixteen bases would be sixteen captures on a seat's record and
  sixteen lines on the round's timeline at tick 0.
- The round has already been put on the classic rules table. Both
  starts write it at the top, before the boot call, so a scenario's own
  rules go over a known table rather than over the last script's, and a
  round with none of its own to write — the round after a scripted
  round, and a round whose scenario failed to boot — plays classic.

#### A round's scripts

A round runs an ordered list of scripts rather than one: at most one
scenario — a script that may decide the round — and mods ahead of it
or behind it, `SCN_SCRIPTS_MAX` (ten, `scenario_host.h`) in all, which
a static assertion holds equal to the lobby's own list,
`LOBBY_SCRIPT_LIST_MAX`. The list is decided in `scnDecideScenario` in
`src/scenario/scenario_host.c`, which the sim reaches through the
map-changed pointer on a map commit and on a pick from the lobby's
list: the committed map's own script where the host's list names it,
or at the front where it does not and no pick decides the round, then
every pick in the order the host made them. A picked scenario replaces
the map's own, and with the lobby's mods setting off (`LST_MODS_OFF`)
no pick is loaded. `scnAttachFrom` then loads the whole list into one
Lua state — the whole list or none of it — and `scnComposeInto` adds
it up into the one `ScenarioManifest` every reader outside the library
is answered from. The declarative half — the name, the game type, the
lobby block, `fill_to_caps` — is copied from the base, the first entry
that decides the round or entry 0 when none does (`scnBaseIndex`).
`needs_bots` is not taken from the base alone: the composed manifest
needs bots when any script on the list sets it. A second script that decides the round, or a mod that names a game
type, declares a lobby block or asks for `fill_to_caps`, is refused by
file and key. The rest is merged in list order, and first wins for
rules: a rule two scripts both set keeps the earlier script's value,
the later one goes into the conflict log rather than the round, and so
the top of the list is where precedence is. Tags merge, regions are
appended with a bit each of their own, and triggers are concatenated.
The round boot composes the same list again from the scripts' bytes
(`scnRoundBootLocked`), and a reload composes into a table of its own
before it is seated.

The composite reaches the sim as data. `scnHandLobbyOver` fills a
`ScnLobbyTemplate` from the composite's lobby block — the base's, since
no other script may declare one — with the base game type read from
its `game` word, and hands it over by value through
`serverSimSetScenarioLobbyTemplate`, with the identity and the rules
the lobby shows beside it. The attach does that and so does a reload;
the round boot does not. From there the sim holds the template, and
the paths below seat and reconcile from it without calling out.

**What a scenario looks like from the lobby side.** None of it comes
through `server_sim.h`. The identity and the base game type ride the
scenario tail of `CTRL_LOBBY_SETTINGS`, which the codec writes only
when a scenario is attached, so a lobby with none puts exactly the
bytes on the wire it always did; a client reads them back through five
accessors on `client_sim.h` — `clientSimGetLobbyScenarioSource`,
`Name`, `FileName`, `Description` and `ExtraTeams` — while the base
game goes onto the client's own `GameSim`, where `gameTypeResolve`
reads it.

Two T1 calls on `server_sim.h` are the other half:
`serverSimScenarioSeatLobby` and `serverSimScenarioApplyLobbyRules`.
A template reaches a lobby by six paths, in three groups. The sim
reaches the calls itself at three points — a map being committed
(`serverSimApplyMapChange`, which seats through
`serverSimScenarioOnMapChanged`), a lobby resetting once the last
player leaves (`serverSimResetLobbyToDefaults`), and a startup that
skips the lobby (`serverSimApplyInstanceConfig`). A boot that opens a
lobby is none of the three, so a process booting onto a scripted map
makes the calls for itself, and all three hosts follow the same rule:
`gamefront.c`, `headless_main.c` and `servermain.c`. The last two paths
repeat the calls a map commit makes, because each hands over a
template the lobby has not seated yet: a pick from the lobby's script
list (`lobbyScenarioReselect` in `server_command_dispatch.c`), and a
reload while the server is in the lobby (`scenarioHostReload`, which
seats nothing mid-round and leaves the template for the reconcile at
the next return to the lobby).

The rules are applied before a startup that will start the round: the
round is built inside `serverInstanceStartup`, and a game type set after
it would never be asked for. A startup that skips the lobby then seats
the template itself, inside `serverSimApplyInstanceConfig`, between
writing the bot brain path and AI level the seating reads and starting
the round that builds a tank for each fielded seat. So the hosts seat
only on their lobby paths, and apply the rules on both: seating a second
time runs `serverSimScenarioClearSeats` first, which would empty those
seats and rebuild them inside a round already running, leaving them with
no tanks.

The scripts switch is process-wide and is set at every site that can
attach — `-noscenarios` on the dedicated server, `--noscenarios` on the
headless runner — and again whenever the desktop preference "Run map
scripts when hosting" changes, rather than once at startup, so the
preference is true of the process from the moment it moves rather than
from the next hosted game.

`scenarioHostSetUploadScriptsEnabled` is the narrower one beside it,
and it follows the script upload policy: on unless the policy is
`OFF`. It is set from the resolved policy at the same kind of sites —
`-scriptuploads` on the dedicated server (`servermain.c`),
`--scriptuploads` on the headless runner (`headless_main.c`), and on
the desktop at both places `gamefront.c` starts a server sim and
again whenever the "Script Upload Policy" preference changes
(`gameFrontSetHostingScriptUploadPolicy`) — and it decides whether a
map a client uploaded may bring a script. What tells an uploaded map
from an operator's own is its path and nothing else: the upload path
writes the bytes it was sent under their final name and stamps nothing
on the file, so the library asks `serverSimGetUploadsDir` — a T1
accessor answering what the virtual `Uploads` folder resolves to
— and compares that prefix.
The comparison levels separators and drops case, which can only call a
map an upload that is not one; the mistake the other way would run a
script the operator switched off.

#### What review holds

Two things the profile does not enforce, so review does. There is no
`include_rules` CTest entry proving `scenario_host` cannot see
`internal/` — only the `gui` direction is proved — so a stray internal
include in `src/scenario/` fails the build today but nothing would go
red if the profile were widened to admit it. And `scenario_static`
publishes its own directory to whatever links it, so a frontend target
that also links `lua_static` could include `scenario_lua.h`,
`scenario_events.h` or `scenario_sandbox.h`; those headers are the
library's and the unit tests' by intent — each names Lua types, which
is the line `scenario_host.h` stays the other side of — and a frontend
that reaches for one is reaching past `scenario_host.h` for a reason
that wants a T1 accessor instead. The map editor is the one frontend
that reads one of the three on purpose: `mapeditor_scenario_check.c`
includes `scenario_lua.h` for the `game.*` rows and
`mapeditor_scenario_fndesc.c` for the two function lists, which is the
linkage the editor's own exception in
[include-rules.md](include-rules.md#srcmapeditor-1) already settles.
It touches neither of the other two, and for every frontend but that
one the warning stands as written. `scenario_manifest.h` is the other
kind: it belongs to `scenario_io_static`, names no Lua type, and a map
editor or a log viewer is meant to include it.
