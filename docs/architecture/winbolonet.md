# WinBolo.net subsystem

The WinBolo.net (WBN) integration is split across three sibling
static libraries under `src/winbolonet/`. They share a directory on
disk but each library covers a different surface and a different
link set, so binaries pick the subset they need.

### What each library is for

**`winbolonet_core`** owns the shared HTTP transport (libcurl
wrapper in `http.c`; NSURLSession in `http_nsurl.m` on iOS; Java's
`HttpURLConnection` through JNI in `http_jni.c` on Android), the
async event-delivery queue, WBN key storage, and the in-memory server
bearer-token state (`wbn_bearer.c` holds the `server_token` returned
by `POST server/register` and the `Authorization: Bearer`
setter/clearer/accessor that `http.c` reads). It reads its own
settings, such as `[WINBOLO.NET] Host`, through the shared preferences
module (`common/prefs.h`), whose file each binary loads at startup.
`http.c` is not the only file that calls libcurl: the news popup's
image cache, `src/gui/sdl3/news_image_cache.cpp`, fetches images from
full URLs with libcurl directly on the desktop, and on iOS and Android
goes through `httpGetUrlToMemory`, which `http_nsurl.m` and `http_jni.c`
provide.
`winbolonet_core` is the hard dependency of the other two libraries
and is linked into every binary that talks to WBN.

**`winbolonet_server`** is the tracker-reporting surface a server
runtime calls: `server/register` at boot, `server/announce` after each
successful register (see "Server addresses" below), per-tick `server/update`,
lobby and map status updates, teams and balance, client verify,
and leave on shutdown. It depends on `winbolonet_core`. Linked into
binaries that run a server.

**`winbolonet_client`** is the surface UI frontends call to sign in
(`winbolonetAuthLogin`, `winbolonetAuthSteam`,
`winbolonetAuthValidate`), to exchange the API token for a
short-lived server-scoped `player_key`
(`winbolonetClientJoinSession`, called from the transport on
JOIN / rejoin / re-auth — see "Cross-tier dependency" below),
and to fetch user-facing data (`wbn_comments`). It depends on
`winbolonet_core`. A stored token is checked with
`winbolonetAuthValidateEx`, which also says whether WinBolo.net
answered and turned the token down; a frontend clears the token only
then, so a check that got no answer does not sign the player out.
Linked into binaries with a UI, plus WinBoloDS and WinBoloHeadless — those two pull it solely to
satisfy `winbolonetClientJoinSession`, which the per-target
`transport_udp_client.c` references unconditionally (see
"Cross-tier dependency" below). The stub-set binaries
(wasm / braintest / mapeditor / unit-tests / gym)
resolve the same symbol with a no-op stub.

### Per-binary link sets

| Binary | core | server | client | Notes |
|---|---|---|---|---|
| `WinBolo` (SDL3) | yes | yes | yes | Hosts SP server in-process |
| `WinBoloDS` | yes | yes | yes¹ | |
| `WinBoloHeadless` | yes | yes | yes¹ | SP via `cmd_stdin` |
| `LogViewer` | yes | — | yes | Replay UI uses `http.c` + comments |
| `WinBoloIOS` | yes² | yes | yes | Hosts SP, LAN and Internet games in-process |
| Android `main` | yes³ | yes | yes | Hosts SP, LAN and Internet games in-process |

¹ DS and Headless link `winbolonet_client` only to satisfy
`winbolonetClientJoinSession`, which `transport_udp_client.c`
references unconditionally. That TU is per-target (see
[Per-file T2 grants](include-rules.md#per-file-t2-grants)) so the symbol must resolve in every binary
that compiles it. Neither binary calls the auth functions —
there is no UI to invoke them — so `winbolonetAuthLogin`,
`winbolonetAuthSteam`, and `winbolonetAuthValidate` are dead
code in these builds. See "Cross-tier dependency" below.
| `BrainTest`, `MapEditor`, `WinBoloUnitTests`, wasm, `Gym` | — | — | — | Stubbed. Each platform-class group has its own stub file: `wasm/winbolonet_wasm.c` and `gym/winbolonet_stub.c`. Gym's lives in its own file because gym links `server_static`, which references the lifecycle-driven WBN surface (`winbolonetEndSession`, `winbolonetBeginSession`, `winbolonetSendLobbyStatus`) the other stub sets don't carry. `bolo/log.c`'s `winboloNetGetServerKey` call is satisfied by every stub, returning an empty string. |

² iOS has no libcurl, so its `winbolonet_core` is built with
`http_nsurl.m` (NSURLSession) in place of `http.c`. It implements
every function in `http.h` with the same return values, headers,
signature and bearer rules; the differences NSURLSession forces are
listed at the top of that file. `winbolonet_server` and
`winbolonet_client` are built from the same sources as on the desktop.

³ Android has no libcurl either, so its `winbolonet_core` is built with
`http_jni.c` in place of `http.c`, which implements `http.h` over Java's
`HttpURLConnection` (`WinBoloHttp.java` in the Android project) with
the same return values, headers, signature, bearer and redirect rules;
the response streams back to C through four natives, so the buffer,
file, ceiling and progress live in C as in `http_nsurl.m`.
`winbolonet_server` and `winbolonet_client` are built from the same
sources as on the desktop.

**Gym caveat.** Gym is an offline ML training harness with no
business phoning home. It inherits the `server_static` runtime,
which contains calls into `winbolonet_server` from `server_sim.c`
and `server_lifecycle.c`, so the WBN surface has to resolve. Every
such call is gated by `winbolonetIsRunning()`, which gym never
sets TRUE, so they were always no-ops at runtime — the same
situation as a dedicated server started with `-nowinbolonet`. Gym
historically linked the real `winbolonet_core` + `winbolonet_server`
libraries to satisfy the symbol surface; it now resolves the
surface through `src/gym/winbolonet_stub.c` instead, dropping
the libcurl, cjson, and tweetnacl dependencies it never exercised.

### The worker and its jobs

Nothing on the server tick posts to WinBolo.net. `winbolonetthread.c`
runs one worker for the life of the process (created after the first
`server/register`, drained rather than destroyed at a round boundary,
so its pooled connection carries across rounds), and every post is a
job on its queue: an endpoint, a body, whether the bearer is attached,
a host (empty for the configured one; only
`winbolonetThreadAddHostedServerRequest` sets it, for a post that goes
to another WinBolo.net name), and a **kind** — `WBN_JOB_NONE` for a post nobody reads the reply to,
`WBN_JOB_REGISTER`, `WBN_JOB_VERIFY`, `WBN_JOB_UPLOAD`. A kinded job is
queued with `winbolonetThreadAddJob`, which returns a **job id** unique
for the process, and its reply is held until the tick collects it:
`serverInstanceTick` calls `winbolonetThreadDrainResults`, which hands
each result to `serverLifecycleWbnResult` on the tick thread. That
handler owns the register; it passes a verify to the server transport,
which matches it to the slot and connection the re-auth captured, by
job id. A `WBN_JOB_NONE` job answers TRUE or FALSE at the queue
instead: FALSE means the worker is not running, or that its waiting
queue already holds `WBN_WAITING_NONE_MAX` fire-and-forget posts, and
the caller sends the post itself or drops it.

The cap counts and refuses `WBN_JOB_NONE` posts alone. A register, a
verify, an upload and a round's result carry a kind and are never
refused, and neither
are the two posts queued through `winbolonetThreadAddSessionRequest`:
the round transition's `server/quit` and the forced `server/update`
flush the tick sends just before it. Both of those have a caller that
posts on the tick thread when the queue says no, so counting them
against the cap would put an HTTP post in the game loop rather than
keep one out of it.

A body that names the session leaves `server_key` out and is queued
through `winbolonetThreadAddServerKeyedRequest`; the worker stamps the
key that is current when the job **fires**. A round transition swaps
the key on the tick between a post being queued and it going out, and
a post that named the old session was refused.

The round transition is three jobs in one order —
`server/quit`, the round-log upload, `server/register` — queued by
`serverLifecycleQueueRotation` at each of the three sites that end a
round, with the round's result ahead of them when there is one (see
"The round's result" below). Everything that needs the new key (the
lobby update held dirty, the rekey broadcast to every participating
client, the lock re-send)
waits for the register's completion handler, not for the tick that
queued it. Only one register may be outstanding: a round that ends
while one is out marks the rotation deferred, and the handler runs it
against the key it has just installed.

#### The round's result: `server/game_over`

When a round ends the server tells WinBolo.net how: why it ended, which
teams won, what each team held, and every stay of every player who was
in the round, the ones who left before the end included. WinBolo.net
works a game's result out when the session's `server/quit` arrives and
refuses a result after it, so the result has to go first.

The sim builds it and the WinBolo.net module sends it:

- `server/sim/server_sim_result.c` keeps the round's list of stays
  (`ServerSim.roundStays`, at most `ROUND_STAYS_MAX`): a row is opened
  for each connected seat when the round starts and for each join
  during it, and closed when the seat is cleared. The key WinBolo.net
  issued a leaver is copied into the row by `serverSimRoundStayKeepKey`
  just before `winboloNetClientLeaveGame` empties it.
  `serverSimBuildGameResult` fills a `WbnGameResult` and
  `serverSimReportGameOver` hands it over, once a round.
- The reason is `returnToLobbyReason`, which every ending now sets:
  the time limit and the two limits of ticks have reasons of their own,
  and the endings that pass no game-over edge — an empty server
  resetting or rotating, and the server closing
  (`serverInstanceReportClosingRound`) — report with
  `RETURN_REASON_SERVER_EMPTY` and `RETURN_REASON_SHUTDOWN`.
- `winbolonetServerSetGameOver` turns the result into JSON and holds
  it. Nothing is posted there. The three functions that post
  `server/quit` send the held body first: `winbolonetQueueEndSession`
  queues a `WBN_JOB_GAME_OVER` job ahead of the quit,
  `winbolonetEndSession` and `winbolonetGoodbye` post it on their own
  thread. A rotation deferred behind an outstanding register leaves the
  body held until its quit is queued. If that register fails,
  WinBolo.net is switched off and the held body is dropped
  (`winbolonetServerDropGameOver`), as it is in `winbolonetDestroy`: a
  body kept past that point would be posted at the quit of the next
  game hosted in the same process, under that game's key.
- On the worker the post is tried once more, at once, when it gets no
  reply or a 5xx status. On the calling thread it is tried once more
  after a 5xx only: that caller is the host leaving a game or the
  server's tick, and each try at an unreachable WinBolo.net holds it
  for the connect time. Neither tries again after a 4xx. The post's
  failure does not hold the quit back.
- In a name, a brain's name and a scenario's line, a byte that is not
  well-formed UTF-8 is sent as `?`, so one bad name cannot have the
  whole body refused.

Two limits. A round that ends before the register queued by the round
before it has answered reports every `player_key` as null: the quit
before it emptied the keys, and the new ones are issued when that
register answers. And a scenario can name a winning team nobody had a
stay on; that team is in `winner_teams` with no row in `teams`.

The `WIN` events of `server/update` are still sent.

One verify per slot: the re-auth handler refuses a second
`client/verify` for a slot while its first is outstanding. The packet
that carries a re-auth bypasses the command-sequence dedup, and the
worker posts one job at a time, so without that rule one client could
put a verify per datagram ahead of the register every other slot is
waiting on.

### Server addresses

**An address WinBolo.net stores comes from a connection, never from a
request body.** No body the game sends names the server's own address. To
give WinBolo.net both addresses of a dual-stack server, the server sends
`POST server/announce` with the body `{}` once to a name that has only an A
record and once to a name that has only an AAAA record. Each request can only
arrive over its own family, and WinBolo.net records the address it arrived
from as the session's address of that family.

`winbolonetServerAnnounce` (`winbolonet_server.c`) queues the two posts,
IPv4 first, as fire-and-forget jobs through
`winbolonetThreadAddHostedServerRequest`, with the bearer attached. A post
that is refused or fails is logged at debug level and not retried; the next
register sends it again. It is called at the three places in
`src/server/server_lifecycle.c` where a register has succeeded and its bearer
is installed, because a session registered at any one of them would
otherwise never be announced:

- `serverInstanceStartup`, after `winbolonetCreateServer` registers the first
  session. That register is synchronous and never reaches the result handler.
- `serverLifecycleWbnResult`, after a queued round-transition register is
  applied and after `serverLifecycleRegisterTail`, so a session the deferred
  rotation quits at once is not announced.
- `serverLifecycleQueueRotation`, after the synchronous
  `winbolonetBeginSession` it falls back to when the worker refuses the quit.
  With no worker running the two posts are refused there as well.

At the last two the announces are queued after
`serverLifecycleRegisterTail`'s own posts. The worker sends one post at a
time, and an announce to a family whose route drops packets waits out its
connect time, so it must not be ahead of the lobby update and the rekey. A
post with a host of its own gets a connect time of
`WBN_HOSTED_CONNECT_TIMEOUT_S` (2 seconds) rather than the 5 seconds every
other post gets.

**Which names.** With a command-line host override there is no announce,
whatever `Host4` and `Host6` say: they come from the preferences file, and
the session's bearer goes only to the host the command line chose. Without
one, `winbolonetAnnounceHosts` decides for each family:
`[WINBOLO.NET] Host4` or `Host6` when set; otherwise, when the host in use is
the default one (no command-line override, and `Host` empty or giving the
same API URL as `WBN_DEFAULT_HOST`), `WBN_DEFAULT_HOST4`
(`wbn4.winbolo.net`) or `WBN_DEFAULT_HOST6` (`wbn6.winbolo.net`); otherwise
none. A server with a custom host and neither key set sends no announce.
`httpCreate` reads `Host4` and `Host6` beside `Host` in all three HTTP
backends, and `httpGetHostSettings` hands them out.

**The per-request host.** `wbn_api_post_server` takes a host as its first
argument in all three backends (`http.c`, `http_nsurl.m`, `http_jni.c`).
NULL or empty uses the configured host; any other value is turned into a base
URL by the rules `Host` follows (`httpApiUrlForHost`). A request with a host
logs a transport failure at debug level, because an announce to a family the
machine has no route for is expected to fail. No backend sets an address
family on the connection: the name decides it.

**The game list.** `wbnFetchServerList` asks for `games?v6=1` on the desktop,
iOS and Android; the web client fetches the list itself
(`finder_wasm.c`) without it, because its sockets are IPv4 only. A row may
then carry `address6`, which the game keeps only when it is a bare IPv6
literal another player can reach: not bracketed, not IPv4-mapped, not
link-local, loopback or unspecified. `wbnServerListPickAddress` chooses the
address a row is pinged and joined at: `address` when this machine has an
IPv4 route, else `address6` when it has an IPv6 route, else `address` (a name
or an IPv4 address can still be reached through NAT64). A row with nothing
this machine can reach is not shown. The game browser asks for the two routes
once per fetch with `boloAddrLocalForRoute`.

### Recipe — adding a new WBN endpoint

Two shapes, depending on which side of the tracker the new endpoint
lives on.

**Client-side fetcher** — a UI frontend wants user-facing data from
the tracker. Modelled on `wbn_comments`:

1. Pick `winbolonet_client` as home. Add `wbn_<name>.{cpp,h}`
   alongside `wbn_comments.{cpp,h}`.
2. Use the established async surface: an `std::atomic<bool> done`,
   an `std::mutex` guarding the result struct, and four entry
   points — `wbn_<name>_start` (kicks off a worker thread),
   `wbn_<name>_done` (poll), `wbn_<name>_result` (collect once
   done), `wbn_<name>_free` (release). The worker issues the
   request via `wbn_api_get` from `winbolonet_core`.
3. Call from a UI frontend (e.g. an ImGui dialog under
   `src/gui/sdl3/dialogs/` or `src/logviewer/imgui/`). The frontend
   includes `winbolonet_client.h`.

**Server-tracker endpoint** — the sim runtime wants to report
something authoritative to the tracker. Modelled on
`winbolonetServerUpdate`:

1. Add the function to `winbolonet_server.c`, following the
   existing `winbolonetServer*` naming and shape: build a `cJSON`
   body, call `wbn_api_call_server` from `winbolonet_core`
   (which attaches the `Authorization: Bearer <server_token>`
   header), parse the response. Use the `_server` variant
   whenever a bearer has been minted — everything except
   bootstrap calls that run before or instead of one.
   `server/register` (and the round-boundary re-register inside
   `winbolonetBeginSession`) use plain `wbn_api_call` because
   that call is what mints the bearer in the first place;
   `client/verify` uses plain `wbn_api_call` because the WBN API
   defines it as unauthenticated. The endpoint prefix is not the
   discriminator (e.g. `client/leave` uses the `_server` variant —
   the server is the caller). A post that has to reach a WinBolo.net
   name other than the configured host passes that name as
   `wbn_api_post_server`'s host, or is queued with
   `winbolonetThreadAddHostedServerRequest`, as `server/announce` is;
   every other call passes NULL.
2. Declare it on `winbolonet_server.h`.
3. Call it from the appropriate server-side site (`server_sim.c`,
   `server_lifecycle.c`, `transport_udp_server.c`, `servermain.c`),
   gated by `winbolonetIsRunning()`.

### Auth invariants

Three rules that, if violated, regress to bugs this subsystem was
restructured to fix. They belong in this doc for the same reason
"do not include T2 from outside `src/bolo/`" does — invariants
that bound the design.

**Two-token rule.** The WBN API token never appears on the wire
between a client and a game server. The API token is the
long-lived credential, stored in prefs by `winbolonetAuthLogin` /
`winbolonetAuthSteam`. Frontends pass it only to
`winbolonet_client` (the auth functions). The transport calls
`winbolonetClientJoinSession(apiToken, serverKey, ...)` to mint a
short-lived `player_key` scoped to one server's session; only the
`player_key` crosses the wire, in the JOIN packet's `wbnJoinKey`
field or in `PACKET_WBN_REAUTH`. Servers validate the
`player_key` via `winboloNetVerifyClientKey` against WBN; servers
never call any function that takes an API token. A hostile or
compromised game server therefore cannot replay a credential
elsewhere or impersonate the user against WBN — the wire only
ever carries a capability scoped to that server.

**Server bearer-token rule.** The `server_token` returned by
`POST server/register` lives only in process memory inside
`winbolonet_core` (`wbn_bearer.c`). Never logged, never persisted
(not even to the INI prefs), never reaches a UI surface,
discarded on every session rollover —
`winbolonetEndSession` clears it immediately after the
`server/quit` POST, and `winbolonetDestroy(TRUE)` clears it on
shutdown. The next `register` call mints a fresh pair.
Authenticated calls go through `wbn_api_call_server` /
`wbn_api_post_server` (or `httpSendLogFile` for the multipart
log upload), which are the only sanctioned paths that attach the
header — the bootstrap calls that run before a bearer exists
(`server/register` itself, and `client/verify`, which WBN
defines as unauthenticated) use plain `wbn_api_call`.
`server/announce` goes through `wbn_api_post_server` too, with its
own host; the worker attaches the bearer when the post fires, and the
announce's log lines name the host and never the token. The narrow
accessor `winboloNetGetServerToken` is declared in
`wbn_bearer.h`, not on the general `winbolonet_core.h` surface —
its only legitimate callers are `http.c`'s server-scoped call
variants and the log upload, and the same two in `http_nsurl.m`
on iOS.

**Lobby re-keying contract.** WBN issues a fresh `server_key`
for every pre-game / game cycle. When a server's
round-end `winbolonetEndSession` / `winbolonetBeginSession`
pair completes successfully, the lifecycle code broadcasts
`PACKET_WBN_REKEY` to every WBN-participating remote client, carrying the new `server_key` zero-padded into the
65-byte `wbnJoinKey`-shaped wire envelope (same encode/decode
helpers in `bolo/wbn_key_codec.c`, by design — the uniform shape
is intentional). On receipt, each client stores the new key and
the existing lobby-snapshot re-auth path mints a fresh
`player_key` via `winbolonetClientJoinSession` and ships it in
`PACKET_WBN_REAUTH`. A single-target variant of the same packet
fires once per new join, immediately after `JOIN_ACCEPT`, so a
freshly-connected client learns the current `server_key` without
it ever riding the JOIN wire — JOIN starts anonymous (empty
`wbnJoinKey`) and the slot becomes WBN-verified on the next
snapshot tick. Both call sites are gated on
`winbolonetIsRunning()` so non-WBN servers pay nothing.

A web client is the exception to the re-auth half. It cannot mint a
`player_key`; it presents the join code WinBolo.net gave it, once, in
the `PACKET_WBN_REAUTH` that follows its first `PACKET_WBN_REKEY`.
The server keeps that code and verifies it itself
(`client/verify_join_code`, on the WinBolo.net worker): when the code
arrives, every `WBN_WEB_REVERIFY_TICKS` (10 minutes) so the code does
not expire, and after each session rotation. The first reply that
succeeds gives the slot its name, country and, for an account, the
verified flag; every reply that succeeds gives the slot's
`player_key` for the current game. The rotation broadcast sends
`PACKET_WBN_REKEY` to every connected web client, guest or account,
so the page can keep its `/join/<key>` address current, and the web
client does not re-auth on it. A reply of 404 ends the verifies for
that connection; any other failure changes nothing on the slot and
is tried again at the next interval. The code is in
`src/server/udp/udp_server_wbn.c`.

`PACKET_WBN_REKEY` sits alongside the existing wire-only
exceptions (JOIN_ACCEPT, PONG):
per-client reliability with no in-process audience. Routing through
`ControlEvent` would put a WBN-specific concept on the sim's T1
surface where nothing else in the sim references it.

### Cross-tier dependency: `transport_udp_client.c` → `winbolonet_client`

Today `src/winbolonet/` depends on `src/bolo/` via T1
(`server_sim.h`), and nothing in `src/bolo/` reaches back. The
client-side two-token flow introduces one explicit exception:
`src/bolo/transport_udp_client.c` includes
`../winbolonet/winbolonet_client.h` to call
`winbolonetClientJoinSession` during JOIN, rejoin, and
lobby-snapshot re-auth. It is the single chokepoint that owns
the client-side join handshake on behalf of every UI frontend —
without the edge, every frontend would have to duplicate
call-WBN-then-pass-key-to-netSetup. So `transport_udp_client.c`
gets the allowance; nothing else in `src/bolo/` does.

The transitive consequence: every binary linking `bolo_static`
must resolve `winbolonetClientJoinSession`. WBN-aware binaries
(WinBolo, WinBoloDS, WinBoloHeadless) get the real
implementation from `winbolonet_client`, and so do WinBoloIOS and
Android `main`; stub-set binaries (wasm, braintest, mapeditor,
unit-tests, gym) get a no-op stub returning failure. Same pattern as
`winboloNetGetServerKey` already follows.

### What not to do

- **Do not `#include "winbolonet_server.h"` from a UI translation
  unit** (`src/gui/sdl3/dialogs/*`, `gamefront.c`, etc.).
  `winbolonet_server` is a sim-runtime surface. If a UI file
  thinks it needs it, the answer is either a T1 sim accessor or
  surfacing the data through `winbolonet_client` (which is what
  `wbn_comments` already does).
- **Do not `#include "winbolonet_client.h"` from server-side TUs**
  (`src/server/*`). Server code has no API token and no business
  signing in as a user. The one allowed crossover inside
  `src/bolo/` is `transport_udp_client.c`, which owns the
  client-side join handshake on behalf of every UI frontend (see
  "Cross-tier dependency" above). Other sim TUs — everything else
  in `src/bolo/`, everything in `src/server/` — do not include
  `_client.h`.
- **Do not pass the API token to any `winbolonet_server` function.**
  The API token's only legitimate destinations are the
  `winbolonet_client` auth/join functions
  (`winbolonetAuthLogin`, `winbolonetAuthSteam`,
  `winbolonetAuthValidate`, `winbolonetClientJoinSession`). From
  anywhere else it should already have been exchanged for a
  `player_key`. A wire field carrying a credential into a game
  server is the bug the two-token rule above exists to prevent.
