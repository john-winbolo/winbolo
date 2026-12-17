# Adding a feature

Recipes for the four usual changes: a T1 accessor, a feature that
crosses input, sim and rendering, a server event, and a
client→server command.

## Adding a new capability that needs sim internals

When a client outside `src/bolo/` legitimately needs something that
today only lives in T2, the fix is **always** to add a T1 accessor:

1. Add the function signature to `client_sim.h` or `server_sim.h`
   (whichever side owns the state).
2. Implement it in `src/bolo/` against the internal structs.
3. Call it from the client. Do not add the T2 header to the
   client's include line.

If the new accessor would expose a T2 struct by value, forward-declare
it as opaque in the T1 header and add getter/setter functions for
the fields the client actually needs. Opacity is what makes T1 a
real boundary instead of a documentation convention.

The same goes for a platform that has to do part of a sim-side job its
own way. LAN discovery is the example: iOS lets an app send raw mDNS
only with Apple's multicast entitlement, so `src/bolo/public/discovery.h`
has a door for the platform rather than an iOS branch in
`src/bolo/discovery_mdns.c`. `discoverySetMdnsBrowser` hands discovery a
browser that `discoveryFindMdnsGamesAsync` runs in place of the raw
socket, `discoveryMdnsAbortRequested` lets that browser see a cancelled
search, and `discoveryServerFromMdns` reads what it resolved with the
same TXT key schema the raw browser uses. `src/gui/ios/ios_discovery.m`,
which browses through the system's Bonjour API, is the one user; the
other targets never set a browser. Android has no such ban: its Wi-Fi
driver only drops incoming multicast until an app holds a
`WifiManager.MulticastLock`, which `WinBoloActivity` acquires at startup
and releases on destroy, so the Android client runs the raw socket
browser and advertiser unchanged and sets neither door. Hosting has the
matching door:
`mdnsAdvertiseSetPlatform` in `src/server/mdns_advertise.h` takes an
`MdnsPlatformAdvertiser` (`start`, `update`, `stop`), which
`ios_discovery.m` fills so a hosted game is registered through Bonjour
instead of the raw socket. The calls come from the server tick, under
the threads mutex.

## Adding a feature end-to-end

A feature that touches input, sim state, and rendering crosses several
layers. The layering rule is the same as for accessors — frontends do
not reach into sim internals — so a multi-layer feature is usually a
small piece of code in each layer rather than one big change in one
file.

The general shape:

1. **Sim logic** lives in `src/bolo/`. State changes, world updates,
   server-side authority, network reception — all internal. The
   `.c` and T2 `.h` for this code live alongside the existing sim
   modules.
2. **Public surface** lives in `src/bolo/public/`. Anything a
   frontend needs to call (to send a request) or read (to render
   state) gets a T1 declaration. If the feature is network-visible,
   the send wrapper lives in `client_net.h`; if it's a pure read,
   it lives in `client_sim.h` or `server_sim.h`.
3. **Frontend** lives in `src/gui/sdl3/` or the platform binary.
   It calls the T1 send wrapper for outgoing actions and consumes
   either a `frontEnd*` callback or a T1 accessor for incoming
   state. It never includes T2 headers, builds wire packets, or
   mutates sim state directly.

**Worked example — adding a chat message.**

| Layer | Where the code goes |
|---|---|
| GUI input | `src/gui/sdl3/` — chat dialog calls `clientSimNetSendChat(cs, dst, msg)` |
| T1 send wrapper | `client_net.h` declares `clientSimNetSendChat`; `client_net.c` builds a `ClientCommand` and calls `clientSimSubmitCommand` |
| Submit | UDP: enqueue in the per-connection command queue; eager-send a `PACKET_COMMAND_TICK`. Local: hand `&cmd` to `serverSimApplyCommand` under the mutex |
| Server reception (UDP) | `serverProcessPacket`'s `case PACKET_COMMAND_TICK:` loop decodes each entry via `commandCodecDecode`, dedupes by `cmdSeq`, calls `serverSimApplyCommand`, and unicasts back a `PACKET_COMMAND_ACK` |
| Dispatcher | `applyCommandInner`'s `case CMD_CHAT:` arm in `src/server/server_command_dispatch.c` validates, mutates state, publishes `CTRL_CHAT` via `serverSimPublishControl` |
| Server fanout — in-process | The publish reaches local ClientSims, bots, host UI, replay log |
| Server fanout — wire | The per-client UDP subscriber encodes `CTRL_CHAT` via the control codec and unicasts `PACKET_CHAT_BROADCAST` to each remote client |
| Client reception — in-process | Local subscriber's `deliverCb` calls `clientSimApplyControl`; its `CTRL_CHAT` case hands the message off to `frontEndMessages` |
| Client reception — remote | UDP client decodes `PACKET_CHAT_BROADCAST`, builds a `ControlEvent`, calls `clientSimApplyControl` — same final path |
| Render | Each frontend's `frontEndMessages` implementation paints the chat line |

The two "Server fanout" rows are both required. Skipping the in-process
publish breaks SP-with-bots (the bots never hear the chat). Skipping
the wire broadcast breaks networked play (remote clients never hear
it). Either failure is the asymmetric-runtime bug class. See
"Adding a new server event" below for the recipe.

The same shape applies to any feature with a server-side authority
step: input → T1 send → wire → server validation → control event →
client subscribers → frontend callback. Variants:

- **Local-only UI changes** (e.g. camera zoom): skip the network leg —
  the frontend mutates its own state and calls a T1 setter if any sim
  state is involved (`clientSimSetXOffset`, etc.).
- **Pure read** (e.g. a HUD that shows tank velocity): no input/send
  step. Add a T1 getter (`clientSimGetTankVelocity`) and call it from
  the renderer.
- **Server-driven state with no client input** (e.g. round timer): no
  send leg. The server publishes a `ControlEvent`; clients receive it
  through their subscriber callback and update.

**What never changes.** A feature that adds a render path also adds
implementations to every frontend binary that ships it — `src/gui/sdl3/`,
`src/android/`, `src/gui/ios/`, `src/wasm/`, `src/headless/` (stub),
`src/braintest/` (stub), `src/server/` (stub). If you add a
`frontEnd*` callback to `frontend.h`, every backend that links the
sim must provide an implementation (even an empty one) or the link
fails. Use that as the cue: if linkage breaks on the headless or
server stub, you've extended the frontend surface and need to add
the stub.

## Adding a new server event

A server event is anything authoritative the server decides happens
in the world — a player joined, an alliance changed, the game phase
advanced, the map was swapped. Every such event must reach **every**
audience that participates in the sim:

- In-process consumers: local `ClientSim`s in single-player, bots in
  the same process, host-side UI surfaces, replay log writers.
- Remote network clients: every UDP-connected `ClientSim` that has
  joined the server.

**Both audiences always have to see the same events.** A bot in a
single-player game and a remote player in a UDP-connected game are
the same kind of consumer from the sim's point of view — they each
have a `ClientSim` driving rendering, decisions, and state. If one
audience sees an event the other doesn't, that's the asymmetric-
runtime bug class this architecture exists to prevent: features that
work over the network but break in SP, or work in SP but break under
network play, because the broken side never got told.

### One publish, fanned out by subscribers

Server-authoritative state changes flow through one call:
`serverSimPublishControl(sim, &evt)` (defined in
`src/server/sim/server_sim_control.c`). The implementation walks the registered
subscriber array and invokes each `deliverCb`. Two kinds of
subscribers are attached:

- **In-process subscribers** for every local `ClientSim` (SP humans,
  bots in the same process), host-side UI surfaces, and replay log
  writers. They consume the event directly.
- **A per-client subscriber** registered by the UDP transport in its
  join handler — `udpClientDeliverControl` in
  `src/server/transport_udp_server.c`, one per connected remote
  client. Its deliver callback runs the event through a per-variant
  codec encoder (`src/bolo/transport_control_codec.c`) that produces
  the wire bytes, then unicasts them to that one client.

A single publish therefore reaches every audience by construction: a
publish that reaches one audience reaches the other by definition,
and the asymmetric-runtime bug class is closed.

This removes the easy mistake, not compile-time enforcement. The old
`transportUdpServerBroadcast*` helpers are gone, so the easy copy-
paste pattern that produced asymmetric runtimes no longer exists.
But `udpSendTo`, `packHeader`, and the `PACKET_*` constants are
still reachable inside `transport_udp_server.c`; a contributor could
still hand-roll a wire-only broadcast. The documented recipe just
makes it obvious why they shouldn't. This is structurally weaker
than the include-tier compile-error enforcement that `src/bolo/`'s
public/internal split provides.

### Where new wire-format code lives

| Packet kind | Lives in |
| --- | --- |
| Backed by a `ControlEventType` variant (state changes — joins, leaves, alliances, chat, lobby, phases, balance, shutdown) | `src/bolo/transport_control_codec.c` (encoder + decoder) |
| Fixed-layout binary message (per-tick snapshots) | field list in `src/bolo/internal/wire_messages.h` + a `DEFINE_WIRE_CODEC[_MASKED]` line in `src/bolo/transport_udp_common.c` — see "Fixed-layout wire messages" below |
| Bulk byte transfer (map preview / download / resync / scenario details / script copy) | streamed on `CHANNEL_BULK` behind a bulk-transfer stream header — `src/bolo/bulk_transfer.c`. Download and resync blobs are built per recipient; the scenario details reply (`BULK_KIND_SCENARIO_DETAILS`) carries one script file's rules and callbacks blob, its settings block and its author and updated time; the script copy reply (`BULK_KIND_SCRIPT_PACKAGE`) carries a status byte and then one script file's raw bytes for a player to keep; the brain docs reply (`BULK_KIND_BRAIN_DOCS`) carries a status byte and then one brain's `commands.txt` zlib-compressed, with the docs generation in the header's `gen` |
| Per-client handshake / reliability (JOIN_ACCEPT, JOIN_REJECT, PONG) | Server: `src/server/udp/udp_server_join.c` builds JOIN_ACCEPT and JOIN_REJECT, `src/server/udp/udp_server_spectator.c` builds a spectator's JOIN_ACCEPT, and `src/server/udp/udp_server_send.c` builds PONG; all of them go out through `srvSendTo` in `src/server/transport_udp_server.c`. Client: `src/bolo/transport_udp_client.c` reads all three. A refused name change has no packet of its own: it is a `CTRL_COMMAND_REJECTED` control event, in the first row |
| Punch address body (packets 232 to 234) | `packPunchAddr`, `unpackPunchAddr` and `buildPunchRequest` in `src/bolo/transport_udp_common.c`; the packet numbers and the body layout in `src/bolo/internal/netpacks.h`. See [Hole punching over IPv6](networking.md#hole-punching-over-ipv6) |

These rows say where each payload is *defined*; **how** it is reliably
carried is [the channel-mux reliability
layer](networking.md#the-channel-mux-reliability-layer): control events on
`CHANNEL_CONTROL`, terrain-change events on `CHANNEL_MAP`, per-tick game
events on `CHANNEL_GAME`, and bulk blobs on `CHANNEL_BULK`.

### Fixed-layout wire messages — the field-list codec

Fixed binary structs on the wire — the per-tick snapshots (`TankSnapshot`,
`ShellSnapshot`, `TkExplosionSnapshot`, `BaseSnapshot`, `PillSnapshot`) — are
**declared once as a field list and their codec is generated**, not
hand-numbered. (Control-event and client-command payloads are a different layer:
they keep their own codecs in `transport_control_codec.c` /
`transport_command_codec.c`, described above. Bulk byte transfers — map preview,
download, resync — are a third layer: they stream on `CHANNEL_BULK` behind the
`bulk_transfer.c` stream header, not a fixed-layout field list.)

The machinery lives in `src/bolo/internal/wire_codec.h`; the field lists in
`src/bolo/internal/wire_messages.h`; the instantiations sit next to each other in
`src/bolo/transport_udp_common.c`. A field list is a one-line-per-field X-macro,
in wire order:

```c
#define SHELL_SNAPSHOT_FIELDS(F) \
    F(U16, worldX) F(U16, worldY) F(U8, angle) F(U8, owner) F(U8, length)
```

and a single line emits `packShellSnapshot` / `unpackShellSnapshot`:

```c
DEFINE_WIRE_CODEC(ShellSnapshot, "shell_snapshot", SHELL_SNAPSHOT_FIELDS)
```

From that one list the machinery generates pack, unpack, and the wire size
(`WIRE_SIZE_OF`), so **encoder and decoder cannot drift**, offsets are computed
rather than counted, and every generated `unpack` carries a per-field `avail`
bounds check (it returns 0 on a short/hostile buffer). Field types are `U8`,
`U16`, `U32`, big-endian via the existing `packU16`/`packU32` helpers.

Two forms:

- **Flat** — `DEFINE_WIRE_CODEC(Name, "label", FIELDS)` for a fixed field list.
- **Presence-bitmask** — `DEFINE_WIRE_CODEC_MASKED(Name, "label", stubField,
  stubFlag, FIELDS)` for omit-zero messages. The list uses `F(type, name)` for
  always-present core fields, `FMASK()` to mark the mask byte's wire slot, and
  `FGROUP(bit, type, name)` for fields sent only when their group bit is set
  (the bit is set iff any field carrying it is non-zero; absent groups decode
  back to 0). `stubField`/`stubFlag` give the 1-byte stub short-circuit.
  `TankSnapshot` is the worked example.

**What stays hand-written (the honest boundary):** variable-length records
(length-prefixed strings, count-driven loops) and stream reassembly. For a
count-driven message you generate the *fixed leaf record* and leave the
surrounding loop and length validation hand-rolled; a sized byte blob (a map)
rides `CHANNEL_BULK` and is reassembled by `bulk_transfer.c`, not a field list.
Don't try to express a length-prefixed string or a repeat count in a field list.

**Verification — the byte-identity net.** `tests/unit/test_wire_corpus.c` is a
differential test: generated pack/unpack must round-trip and be **byte-identical
to committed golden fixtures** (`tests/fixtures/wire/*.hex`) captured from a
scripted loopback session (the `wire_corpus_capture` test regenerates them).
Presence-bitmask messages additionally diff against a reference oracle across
every group combination. An unintended wire change fails this test — it is the
only source of truth for "byte-identical".

#### Recipe — adding or changing a fixed-layout message

1. **Edit the field list** in `wire_messages.h` (add/reorder a field, in wire
   order). For a brand-new message, add the struct + `pack`/`unpack` prototypes
   to the internal header and one `DEFINE_WIRE_CODEC[_MASKED]` line in
   `transport_udp_common.c`; call sites use `packName`/`unpackName` directly.
2. **Re-run `test_wire_corpus`.** For an existing message a layout change is
   expected to fail the golden until you intend it; for a new message, run
   `wire_corpus_capture` once to write the golden fixture, commit it, and add a
   `check_*` (round-trip + boundary, and the oracle path if masked).
3. Never hand-count byte offsets for these messages, and never let pack and
   unpack become two separately-maintained functions again.

### Recipe — adding a new event type

1. **Define the event.** Add a variant to `ControlEventType` in
   `src/bolo/public/control_event.h`, **before the
   `CTRL_EVENT_TYPE_COUNT` sentinel, which must stay last**, and the
   corresponding union member to `ControlEvent.u`. If a typed populate
   helper makes call sites cleaner, add a `serverSimFill<Name>Event`
   function on `server_sim.h`.

2. **Define the wire form.** Add `encode<Name>Body` and
   `decode<Name>Body` in `src/bolo/transport_control_codec.c` and
   register them in `s_bodyEncoders[]` and `s_bodyDecoders[]`, both
   keyed by `ControlEventType`. That is the whole of it for a new
   event: the reliable carrier calls these through
   `transportControlCodecBodyEncoder` / `…BodyDecoder`, which is how
   every control event on `CHANNEL_CONTROL` is carried.

   **Do not add to `s_encoders[]` or `transportControlCodecDecoder`.**
   Those are the pre-channel-mux full-packet path, keyed by wire packet
   type, and they exist only for the events that still have a legacy
   `PACKET_*` type. `transportControlCodecEncoder` — the accessor for
   `s_encoders[]` — has no callers outside the codec file itself.
   Every event added since the carrier landed is body-only:
   `CTRL_VIEW_TARGET`, `CTRL_SPECTATOR_CHAT`, `CTRL_ROUND_RATING_POSTED`,
   `CTRL_STATS_SEED`, `CTRL_VOICE_TALKING`, `CTRL_VOICE_EVERYONE`,
   `CTRL_PAUSE_STATE`.

   The encoder receives a per-recipient `UdpServerClient *recipient`.
   **Ignore it** — mark the function `/* recipient: safe — ignored. */`
   and `(void)recipient;`, as its neighbours do. The codec is
   recipient-agnostic by design: the bytes are identical for every
   recipient and per-recipient filtering belongs in
   `udpClientDeliverControl` (`CTRL_ALLIANCE_REQUEST`'s target check
   lives there). A payload computed per recipient breaks the caching
   and retransmission the carrier does on those bytes.

3. **Publish from the server-side handler:**
   ```c
   ControlEvent evt;
   memset(&evt, 0, sizeof(evt));
   evt.type = CTRL_<NAME>;
   /* fill evt.u.<name> ... */
   serverSimPublishControl(sim, &evt);
   ```
   That is the entire server-side change. The per-client UDP
   subscribers fan out to remote clients via the codec encoder; the
   in-process subscribers receive it via the bus walk.

4. **Receive on the client.** Wire decoders in
   `src/bolo/transport_udp_client.c` build a `ControlEvent` and call
   `clientSimApplyControl(cs, &evt)`. Add a case for the new variant
   in `clientSimApplyControl` (`src/bolo/client_sim_control.c`) —
   the dispatcher covers SP, bots, and network in one place.

5. **Register it everywhere else.** Steps 1–4 make the event work;
   these make it debuggable, and each is easy to miss:

   - `controlEventTypeName` in `src/bolo/transport_control_codec.c` —
     the one name table. The MP diag log on both sides and the headless
     `--log-events` output read it. Without a case the event logs as
     `<unknown>`, and the `control_event_names` unit test fails.
   - `src/headless/headless_main.c` — if the payload is worth seeing,
     a case in the event logger.

   The reliable way to find the rest is to sweep an existing event of a
   similar shape: `rg -n "CTRL_ALLIANCE_RESET" src` names every site one
   bitmap-carrying event touches. Some sites are deliberate non-entries
   — `serverSpectatorDeliverControl`'s allowlist is drop-by-default, so
   adding an event there is a decision about what spectators may see,
   not a registration. The allowlist is not the only way an event
   reaches a spectator: a spectator is a bus subscriber only in the
   lobby and its countdown, and in a running game it is fed the
   delayed ring and is not a subscriber. State that must reach a
   spectator at once in every state is sent directly on the
   spectator's own `CHANNEL_CONTROL` by the spectator service in
   `src/server/udp/udp_server_spectator.c`, as the pause state is
   (`serverSpectatorSendPauseState`), which keeps per-spectator "last
   sent" state so it is sent once per change (of the flags, the reason,
   who, or whether a player's pause countdown is running, so a
   spectator also learns when a countdown starts), and sends the pause
   state again every 2 seconds while the whole game is paused. A paused
   game sends a spectator nothing else, so that repeat is the sign of
   life that keeps the connection and the viewer's stalled-feed watchdog
   working. Players are sent the pause state once per change and never
   on a timer; "Pausing" under [Server](frontends.md#server) lists what counts as a
   change.

6. **Add a body-codec round-trip test.** One file per event, following
   `tests/unit/test_view_target_codec.c`: resolve the functions through
   `transportControlCodecBodyEncoder` / `…BodyDecoder` the way the live
   path does, encode, decode, and assert the payload survives. Cover the
   boundaries the field can lose — the top bit of a bitmap, an empty
   value, a short body being rejected.

   **A new test file registers in four places**, all required:
   `tests/unit/test_harness.h` (the `run_<name>` declaration), the
   `s_tests[]` table in `tests/unit/test_main.c`, `WINBOLO_UNITTESTS_SOURCES`
   in `CMakeLists.txt`, and `_unit_test_names` in `CMakeLists.txt`. Miss
   the fourth and the build is green while the case never runs.

7. **Send wrapper (if client-originated).** A client-originated event
   means there's a corresponding `CMD_*` command. See "Adding a new
   client→server command" below for the recipe. Briefly: add a
   `clientSimNetSend<Name>` wrapper on `client_net.h` that builds a
   `ClientCommand` and calls `clientSimSubmitCommand(cs, &cmd)`. The
   dispatcher arm in `server_command_dispatch.c` runs the authority
   check, mutates state, and publishes the `ControlEvent`. Frontends
   call the wrapper; never build wire packets or `ClientCommand`
   values in `src/gui/` or any non-bolo directory.

### Client-side dispatcher rule

Wire decoders in `src/bolo/transport_udp_client.c` never mutate
`ClientSim` state directly and never call `frontEnd*` callbacks
directly — they build a `ControlEvent` and route through
`clientSimApplyControl`. Subscribers, not decoders, are where an
event is routed onward to UI, brains, or other sinks. The chat-
rendering migration is the precedent: `CTRL_CHAT` flows through the
codec, and every subscriber that wants to render or log chat sees
the same event whether it arrives from the network, an SP send, or
a bot.

Display side effects that are inherently transport-aware — the
`PACKET_CHAT_BROADCAST` localized-langid render, the
`PACKET_PLAYER_LEFT` lobby-chat line, the `PACKET_ALLIANCE_UPDATE`
request-dialog popup — stay in the wire-client branch around the
codec call, because they depend on state (peer player records,
current dialog, render targets) that only exists in the network-
client runtime. The bus publish reaches subscribers; the wire branch
handles the transport-aware display.

For single-player and bots the same funnel holds via
`serverSimDeliverToClientSim` (in `src/server/sim/server_sim_control.c`) and the
bot manager's deliver callback — both end in
`clientSimApplyControl`. SP, bots, and network converge on one
funnel.

### Load-bearing wire-only exceptions

Two categories of packet stay wire-only by design; the single-
publish recipe does not apply to them:

- **Per-tick world snapshots.** Tank positions, shells, and per-tick
  deltas live in the snapshot module, not the codec. A snapshot now
  carries only world state plus a trailing **channel frame** for the
  channel-mux reliability layer — the reliable game / map / control
  event tails it once carried are all gone. Those events ride
  `CHANNEL_GAME` / `CHANNEL_MAP` / `CHANNEL_CONTROL`, including the
  server lock/unlock notice (the last off-per-tick game event), which
  moved off the snapshot tail onto `CHANNEL_GAME`. See [The channel-mux
  reliability layer](networking.md#the-channel-mux-reliability-layer).
- **Per-client handshake and reliability.** `JOIN_ACCEPT`,
  `JOIN_REJECT`, `NAME_CHANGE_REJECT`, and `PONG` are point-to-point
  transport mechanics. The compressed map is not one of these: join
  download and resync stream on `CHANNEL_BULK` via `bulk_transfer.c`
  (see [The channel-mux reliability
  layer](networking.md#the-channel-mux-reliability-layer)), not a bespoke
  `MAP_DOWNLOAD`/`MAP_ACK` pair. The one reliable carrier that still
  has its own packet pair is the client→server command **up-leg**:
  `PACKET_COMMAND_TICK` (client → server) and `PACKET_COMMAND_ACK`
  (server → client, unicast) drain the per-connection `ClientCommand`
  queue; each entry carries a client-assigned `cmdSeq` for dedupe and
  reject correlation (see "Adding a new client→server command" below).
  The server→client control **down-leg** that used to pair with it
  (`PACKET_CONTROL_TICK`/`PACKET_CONTROL_ACK`) is retired — control
  events ride `CHANNEL_CONTROL` on the channel mux instead.

The player roster is **not** a wire-only exception: `CTRL_PLAYER_JOIN` /
`CTRL_PLAYER_LEFT` ride `CHANNEL_CONTROL` like every other control event
(carrying the full alliance bitmap, covering humans and bots, surviving
the game-start boundary), and the join sync replay re-announces every
in-use slot to a new subscriber. There is no separate roster packet.

### Compatibility rules

Builds with different version numbers cannot play together, so the
network format does not have to stay compatible from one version to
the next. It is not frozen: later versions add features and change it.

How that is enforced: a client sends its version number once, in its
JOIN request, and the server refuses the join unless the number is
exactly its own (`serverHandleJoinRequest` in
`src/server/udp/udp_server_join.c`). A spectator joins the same way.
Ordinary game packets do not carry a version; their 8-byte header is
`'W'` `'B'`, the packet type, one unused byte and a 4-byte sequence
number. The original `'Bolo'` header, which had the version in every
packet, is left only on the server-info query. The version number is
the numeric `WINBOLO_VERSION` in `cmake/bolo_version.cmake`; a display
suffix such as "2.2.0a" is not part of it.

What this allows: between releases, a packet's layout may be changed
in place, a packet or event may be removed, and numbers may be reused.
Every release is given a new version number, so players on an older
release are turned away at the join and never see the new format.

The one thing to watch: a build made from main keeps the last
release's version number until the next release sets a new one. Such
a build and the released game will accept each other's join, and they
are not compatible. Do not run a build from main on a server that
players of the released game can reach.

What goes wrong if the two are mixed anyway:

- A new control event added at the end of `ControlEventType` is skipped
  by a client that does not know it. One added in the middle changes
  the number of every event after it, and a client without the change
  reads those as different events.
- A new command sent to a server that does not know it is not just
  ignored: the server stops accepting every later command from that
  client. `PACKET_PAUSE_SET` is an example of such a command.
- A new packet type that is not a command is ignored by a server that
  does not know it, and nothing answers it.

Recordings are different. A recording is kept and opened by later
versions of the Log Viewer, and a viewer made before a record skips it
by its framed length, so the recording format does stay readable.
`docs/replay-format.md` describes it.

## Adding a new client→server command

The mirror image of "Adding a new server event." Up-leg commands
flow through one funnel — `clientSimSubmitCommand(cs, &cmd)` —
regardless of transport. UDP enqueues into a per-connection reliable
carrier; local hands the command directly to the dispatcher under
the mutex. The same dispatcher arm runs in both cases, so SP-host
and UDP cannot disagree on apply.

### The flow

```
clientSimNetSend<Name>(cs, ...)             ← T1 wrapper, called by GUI
  └─ build ClientCommand cmd { .type = CMD_<NAME>, .u.<name> = {...} }
     clientSimSubmitCommand(cs, &cmd)
        ├─ UDP   → transportUdpClientSubmitCommand → ClientCommandQueue
        │         ↓ eager-send / 80ms retransmit
        │         PACKET_COMMAND_TICK ────────────→ server
        │         PACKET_COMMAND_ACK  ←────────────
        │
        └─ local → threadsWaitForMutex
                   serverSimApplyCommand(sim, mySlot, &cmd)
                   threadsReleaseMutex
```

Both arms end at `serverSimApplyCommand` in
`src/server/server_command_dispatch.c`. The dispatcher is the single
authority site — no per-transport mirror to drift.

### Dispatcher contract

`CmdResult serverSimApplyCommand(ServerSim *sim, int senderSlot, const ClientCommand *cmd)`:

- **Mutex.** Caller holds `threadsMutex` (asserted in debug). UDP
  server callers are already on the server-tick thread which holds
  it. Local callers (SP-host, bots on a passive transport) wrap the
  call in `threadsWaitForMutex()` / `threadsReleaseMutex()` —
  `clientSimSubmitCommand` already does this for them.
- **Sender attribution.** `senderSlot` is authoritative — for UDP
  it comes from `serverFindClient(fromAddr)`; for local it comes
  from `clientSimGetMyPlayerNum(cs)`. Wire payloads never carry an
  attributing playerNum.
- **State guards live in the arm**, not the dispatcher prelude. Most
  lobby commands assert `serverSimIsLobbyEnabled(sim) && serverSimGetState(sim) == serverStateLobby`;
  game-time commands assert their own state; `CMD_WBN_REAUTH` asserts
  `serverSimGetRanked(sim)`. `CMD_BALANCE_*` is host-only
  (`senderSlot == 0`) + lobby-state but does not require ranked — a
  non-ranked host can still ask WBN to skill-balance the teams.
- **Tail effects stay with the arm**, not the dispatcher. Each arm
  runs its own `serverSimPublish*`, `logAddEvent`, etc. in the same
  order the original handler did.
- **Reject publishing.** On any non-`CMD_OK` return the dispatcher
  wrapper publishes
  `CTRL_COMMAND_REJECTED { origCmdSeq, origCmdType, reasonCode, origSlot }`
  via `serverSimPublishControl` — the unified reject channel for
  client UI feedback.

### Wire carrier

- `PACKET_COMMAND_TICK` (client → server): `[header 8][count 1][for each: entryLen u16, codecPacket entryLen bytes]`.
  Each `codecPacket` is a `commandCodecEncode` output with the
  inner-entry header carrying the per-command packet number (e.g.
  `PACKET_LOBBY_TEAM_SET`) as the type tag and a 4-byte `cmdSeq`
  in the slot immediately after the header.
- `PACKET_COMMAND_ACK` (server → client, unicast): `[header 8][highestProcessedCmdSeq u32]`.
  Emitted at the end of every received `PACKET_COMMAND_TICK` —
  carries the highest contiguously processed `cmdSeq`. The client
  uses it to advance the queue head past acked entries.
- **Send timing: eager-then-coalesce.** Each `clientSimSubmitCommand`
  triggers an immediate `PACKET_COMMAND_TICK` if the queue was
  previously empty. Subsequent submits within the same tick window
  coalesce into the next outgoing frame.
- **Retransmit.** The transport tick re-drains the unacked window
  if the head entry's last send was more than ~80ms ago.
- **Dedupe.** Server's `inboundCmdSeq` is the highest contiguously
  applied `cmdSeq` per client. Entries at or below it are skipped;
  out-of-order arrivals wait for the missing-gap retransmit.

### Reject UX

`CTRL_COMMAND_REJECTED` is broadcast through the same control bus
the down-leg uses, but with two per-recipient filters:

- The UDP per-client subscriber `udpClientDeliverControl` skips
  delivery when `evt->u.commandRejected.origSlot != client->playerNum`,
  matching the `CTRL_ALLIANCE_REQUEST` precedent. The codec stays
  recipient-agnostic; the filter lives at the bus layer.
- `clientSimApplyControl`'s `CTRL_COMMAND_REJECTED` arm filters by
  `origSlot == clientSimGetMyPlayerNum(cs)` before mutating the
  reject toast state. In-process subscribers receive every published
  event, but only the originator's slot reacts.

The reject is informational. The UI correlates by `origCmdSeq` and
dismisses when the rejected command's effect was undone by a later
successful submit — "most recent reject wins" is wrong because
rejects can land after newer state mutations.

Each `CMD_REJECT_*` code renders its own toast line, so the code a
dispatcher arm picks is what the sender reads. `CMD_REJECT_SCENARIO`
says the setting is fixed by the map's scenario, and is what the
lobby-setting path answers for the three a scenario holds: any game-type
change, ranked on, and the no-bots AI policy. `CMD_REJECT_COOLDOWN` says
to try again in a moment, and is what a per-sim rate limit answers —
the lobby scenario reload allows one a second.

A command that has already told the sender why returns `CMD_OK` instead
of a reject, so the sender is not told twice. The reload arm in
`src/server/server_command_dispatch.c` is the worked example: it sends a
`CTRL_SERVER_TEXT` addressed to the asking slot either way — saying what
a reload changed when it worked, and carrying the error with the file and
line when it did not — and then returns `CMD_OK`, because a reject code
on top would add a second toast saying only that something was wrong. Its
rate limit is the one place it does return a reject, and that one has
nothing else to say.

### Recipe — adding a new command

1. **Define the variant.** Add `CMD_<NAME>` to `ClientCommandType` in
   `src/bolo/public/client_command.h` plus a payload struct in the
   union (`u.<name>`). Variable-length payloads use fixed-size
   in-union buffers sized to `PACKET_MAX_*`.
2. **Add the codec pair.** In `src/bolo/transport_command_codec.c`,
   add `commandEncode<Name>` and `commandDecode<Name>` next to the
   existing variants, then register in the `commandCodecEncode` /
   `commandCodecDecode` dispatch tables. The encoder stamps a
   `PACKET_*` number as the inner-entry tag, and every variant carries
   its own: no number is shared between two commands, so a new command
   normally means a new number rather than reusing one.
3. **Register the packet number.** The new `PACKET_*` goes in
   `src/bolo/internal/netpacks.h` beside the others in its block, then
   into `PACKET_NAME_TABLE` in `src/bolo/transport_udp_common.c` so the
   diagnostic logs name it instead of printing `UNKNOWN`, then into the
   independent copy of that table at the top of
   `tests/unit/test_packet_type_names.c`. The test holds the two copies
   against each other, so a number added to the production table and
   left out of the test's copy fails `packet_type_names`.
4. **Add the dispatcher arm.** New `case CMD_<NAME>:` in
   `applyCommandInner` (`src/server/server_command_dispatch.c`).
   Owns state guards, authority checks (`lobbyClientMayEdit`, slot
   bounds), mutation, downstream publishes (`serverSimPublish*`),
   logging. Returns `CMD_OK` or a `CMD_REJECT_*` code.
5. **Add the send wrapper.** New `clientSimNetSend<Name>` in
   `src/bolo/client_net.c` — five lines: NULL/transport guard, build
   `ClientCommand`, fill `u.<name>`, call `clientSimSubmitCommand`.
   Public declaration in `client_net.h`. The wrapper has no
   transport branch; `clientSimSubmitCommand` owns the fanout.

That is the whole change. Frontends call `clientSimNetSend<Name>`;
nothing else.

### Bespoke channels (when to skip the bus)

A handful of helpers stay on their direct UDP path because they
don't fit fire-and-apply:

- `clientSimNetSendInput` — every-frame, snapshot-ACK paired.
- `clientSimNetSendLobbyMapListRequest` / `…SearchRequest` /
  `…MapPreviewRequest` — request / paginated-or-streamed-response. The
  preview variant streams a map's raw bytes back
  (`PACKET_LOBBY_MAP_PREVIEW_BEGIN/_CHUNK/_ERR`) for the chooser to
  rasterise client-side; it applies nothing to sim state, so it can't
  ride the command bus.
- `PACKET_LOBBY_SCENARIO_DETAILS_REQ` — sent by the transport tick
  from the ClientSim's WANTED slots, not by a `clientSimNetSend*`
  wrapper. It is a read-only request for one script file's details
  blob; the reply streams on `CHANNEL_BULK`
  (`BULK_KIND_SCENARIO_DETAILS`) and applies nothing to sim state,
  the same shape as the map preview.
- `PACKET_LOBBY_BRAIN_DOCS_REQ` — the same shape again, sent by the
  transport tick for a brain the docs dialog marked WANTED
  (`clientSimLobbyBrainDocsWant`). The reply streams on `CHANNEL_BULK`
  (`BULK_KIND_BRAIN_DOCS`) as one brain's `commands.txt`,
  zlib-compressed, and is taken only when its generation is the one
  the brain's `CTRL_LOBBY_BRAIN_ANNOUNCE` named.
- `clientSimNetSendLobbyScriptFetch` — a request for a copy of one of
  the server's script files (`PACKET_LOBBY_SCRIPT_FETCH_REQ`), for the
  player to keep in their own Mods directory. The reply streams on
  `CHANNEL_BULK` (`BULK_KIND_SCRIPT_PACKAGE`) as a status byte and the
  file's raw bytes, and applies nothing to sim state; the lobby polls
  `clientSimGetScriptFetchState` and takes the bytes with
  `clientSimTakeScriptFetch`. The server matches the name against its
  cached directory listing and never opens it as a path.
- `clientSimNetSendLobbyMapUploadBytes` / `…MapUseLocal` — large
  payload or chunked upload that doesn't fit fire-and-apply.
- `clientSimNetSendWbnReauth` — synchronous WBN tracker round-trip
  to mint a fresh playerKey before sending; the helper's work
  happens between the join-state guard and the codec encode.

These keep a direct send in `transport_udp_client.c` — a per-command
`transportUdpClientSend*` helper for the ones a wrapper sends, and for
the details request `udpClientSendScnDetailsReq`, which the transport
tick calls for each WANTED slot — and a matching direct-receive
`case PACKET_*:` arm in `serverProcessPacket`, which lives in
`src/server/udp/udp_server_dispatch.c`. They are not under
the asymmetric-runtime invariant the rest of the up-leg enforces,
and adding more of them re-opens the bug class — only add to this
list when fire-and-apply genuinely doesn't fit.
