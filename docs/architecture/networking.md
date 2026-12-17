# Networking

The channel mux that carries reliable data over UDP, and the
address, resolver and socket rules.

## The channel-mux reliability layer

Reliable, ordered delivery over UDP is provided by one primitive — a **channel
mux** (`src/bolo/internal/channel_mux.h`, `src/bolo/channel_mux.c`) — in place of
the several hand-rolled reliable queues, a standalone control-event carrier, and
three bespoke bulk chunkers that preceded it. The mux is built and tested
**entirely off-socket**: it turns logical sends into byte frames and consumes byte
frames back into messages; the transport only shuttles those frames. It owns no
socket.

**Five channels, three flavors.** Each channel is an independent substream with
its own sequence space, so loss on one never stalls another (head-of-line
blocking is per-channel):

| id | channel | flavor | carries |
| --- | --- | --- | --- |
| 0 | `CHANNEL_GAME` | message | reliable must-arrive game events: kills, mine reveals, pill and base captures, server / assistant / LGM-lost text |
| 1 | `CHANNEL_MAP` | message | terrain-change events (`EVENT_MAP_CHANGE`), per recipient — a client on the wire is sent only the changes inside its own viewports; in-process clients take every change (see [Per-client terrain](terrain.md#per-client-terrain)) |
| 2 | `CHANNEL_CONTROL` | message | lobby / chat / alliance / phase control events |
| 3 | `CHANNEL_BULK` | stream | map preview / upload / download / resync blobs |
| 4 | `CHANNEL_GAME_EFFECT` | best-effort | ephemeral game events: sounds, explosions, and pill/base state deltas |

A **message** channel delivers each `channelSend` as one whole logical message, in
order, exactly once. A **stream** channel (`channelStreamSend`) appends to a byte
stream the core splits into segments and the receiver concatenates in order — this
is the bulk-transfer fragmentation layer, so no separate chunker exists.

A **best-effort** channel (`channelSendBestEffort` / `channelReceiveBestEffort`) is
fire-and-forget: a segment is delivered on arrival with no ack, no retransmit, and
no in-order wait. It drops a stale or duplicate seq (anything at or below the
highest already delivered) and, when its ring overflows, drops the *oldest* pending
segment to make room rather than disconnecting the slot — a high-rate effect stream
must never stall the connection. This is a separate send/receive core, not an
`if (reliable)` branch on the reliable readers. The backstop for a dropped state
delta (a pill/base update) is the list a snapshot carries, built for its
recipient with the same fog as the delta, which restores the authoritative state
regardless of which deltas were lost. A player's snapshot carries the pill list
every `PILL_LIST_INTERVAL` (100 ms, every fifth snapshot). The base list goes
out with the full sync, every `FULL_SYNC_INTERVAL` (2.5 s), which carries the
pill list too and adds the map checksum. Bots take both lists on the full sync
only.

**Per-channel sizing.** Each channel sizes its send/receive rings to its own
traffic rather than one uniform pair (`channel_mux.h`): the game channel is deep
with tiny segments (window 512 × 16 B), map likewise (128 × 16 B), control
is shallow with large segments (64 × 1024 B — one control event, e.g. the full
brain list, maps to one segment and one datagram), and bulk is a
bandwidth-delay-product
window of stream segments (96 × 256 B). The best-effort game-effect channel is
64 × 16 B — sized to one tick's burst of effect events plus margin, not to
retransmit depth, since nothing is ever held for resend. The whole mux is a plain
value type — the rings are embedded, no heap allocation. The largest part of it
is the control channel's backlog (340 KiB, see below), which takes a mux from
about 270 KiB to about 610 KiB, and the 48 on a server (16 players, 32
spectators) from about 13 MiB to about 29 MiB.

**One reliability core** serves both reliable flavors (message and stream):
cumulative ack ("received everything below `ackedSeq`"), full-tail-resend on a
per-channel retransmit timeout (RTO derived from the ping RTT), window-bounded so a
resend re-sends at most one window, and a receive-side reorder buffer so a
jitter-reordered early segment is held and delivered in order rather than dropped.
Each ack record also carries `highestSeen`: an exclusive upper bound on what the
receiver has buffered on that channel when a segment below that bound is missing,
and `ackedSeq` otherwise (segments that have arrived in order and are waiting for
the application to take them are not a gap). When `highestSeen > ackedSeq` a segment past
the in-order point is missing, so the sender rewinds and retransmits its unacked
tail immediately (~1 RTT) — a NAK fast-retransmit — instead of waiting out the RTO,
which stays as the backstop. A caught-up channel sends nothing — no steady-state
storm. Window overflow without acks is a stuck or malicious peer and disconnects
the slot; it is never a silent drop. The control channel is the one exception to
the window being the limit: a join's sync replay puts more control events on a
joiner's channel in one tick than the 64-deep window holds, so a control send that
finds the window full (or others already waiting) goes into a bounded backlog
behind it (`CHANNEL_CONTROL_BACKLOG`, sized for the largest replay the caps
allow) and moves into the window as acks free room. For that channel the
disconnect comes when the backlog is full. This core drives only the reliable channels;
the best-effort channel is never acked and has no retransmit or NAK.

**How frames ride datagrams.** One shared channel-frame codec — an ack list (each
record `channelId` + `ackedSeq` + `highestSeen`) then a segment list — is carried
three ways, never as a phase fork: appended as a
**trailer** after a per-tick snapshot (server → client) or after an `InputPacket`
(client → server), or as a standalone `PACKET_CHANNEL` when no primary packet is
due. The receiver recovers the frame as the bytes past the primary packet's parsed
end. `channelRecvFrame` is the single bounds-checked parse site (the fuzz target).
Because the carrier is per-datagram packing, not a logic branch, control events
flow identically whether or not snapshots are running — the lobby-vs-running
duality the old `PACKET_CONTROL_TICK`/`PACKET_CONTROL_ACK` carrier needed is gone.

**Game-boundary and mid-transfer resets (`CTRL_CHANNEL_RESET`).** Channel sequence
spaces are monotonic — they never restart at 1. At game start the server drops the
previous game's undelivered game/map tails by advancing the *send* baseline on
channels 0 and 1 (`channelResetSend`: `ackedSeq = nextSeq`, low seqs are never
reused) and ships a per-client `CTRL_CHANNEL_RESET` on the persistent control
channel carrying those baselines; the client adopts them (`channelResetExpected`)
so a previous-game straggler dedups away. The same event re-bases `CHANNEL_BULK`
when a lobby map change restarts an in-flight download. Map resync additionally
carries a generation (`resyncGen`) so a terrain change tagged older than the
installed map is dropped once a fresh blob lands.

**Bulk transfers (`src/bolo/bulk_transfer.c`).** A sized blob (a map) rides
`CHANNEL_BULK` behind a small app-level stream header (`kind`, `gen`, `totalSize`,
`path`). `BulkSender` feeds the header+blob into the channel's staging buffer as
the window drains, serialized so two transfers never interleave on one peer's
stream; `BulkReceiver` reassembles header-then-body from the in-order fragments and
hands the parsed header to a **recipient-agnostic sink** that decides where the
blob lands and what to do on completion — so preview, upload, download, and resync
(`BULK_KIND_*`) all ride the one machinery.

The *contents* of a map download or resync blob are not shared between clients:
each is built for the one slot it is going to, from that slot's own copy of the
terrain (`serverSimGetCompressedMapFor`), so a client is never streamed ground it
was culled out of. See [Per-client terrain](terrain.md#per-client-terrain). A lobby map preview and a lobby map
change are lobby-wide and do serialise the live map.

A join download is pull-started: the server arms it at `JOIN_ACCEPT` but streams
only after the client's `PACKET_MAP_DL_READY` confirms its receive buffers exist,
so the stream head can never race the accept that sizes them. The client re-sends
the READY if the stream never starts or stalls outright, and the server answers a
re-ask with a full restart behind a `CHANNEL_BULK` re-base — the recovery for a
transfer whose bytes the channel has already acked but the receiver could not
keep (e.g. its framing was reset mid-body). The restart recompresses that slot's
own copy and re-sends `JOIN_ACCEPT` first, because the client drops a stream whose
header size disagrees with the size its accept carried.

**Off-socket testability.** Because the reliability burden lives behind a pure
byte-buffer seam, the whole loss / reorder / dup matrix is a unit test with no
sockets or threads: `tests/unit/test_channel_mux.c` drives two `ChannelMux`
instances through a seeded loss/reorder/dup shuttle, and
`tests/unit/test_bulk_transfer.c` does the same for stream reassembly. The live UDP
transport is a thin adapter over this seam (it still binds a real socket; the
loopback harness exercises that end-to-end in-process). New reliable wire code
therefore lands on this layer — a new control event in `transport_control_codec.c`
on `CHANNEL_CONTROL`, a new transfer in `bulk_transfer.c` on `CHANNEL_BULK` — not
in a hand-rolled socket send. (The reliability logic was extracted into these small
off-socket modules rather than shrinking `transport_udp_server.c`, which stayed
large as per-client mux/bulk wiring moved in.)

## Networking: addresses and sockets

The game reaches its peers over IPv4 and IPv6. The rules below say how a
peer address is stored, turned into text, looked up and sent to, so that new
network code handles both families the way the existing code does. The
address type is `src/bolo/public/bolo_addr.h`; the socket helpers are in
`src/bolo/transport_udp_common.c`, declared in
`src/bolo/internal/transport_udp_internal.h`.

### One address type

**`BoloAddr` is the only type a peer address is stored in or passed as.** It
is a `sockaddr_storage` and a length, and a length of 0 means no address.
`bolo_addr.h` is a header-only T4 leaf: it includes `platform_net.h` and C
standard headers and nothing else, so the LogViewer binaries, which link no
`bolo_static`, can use it as well (`src/logviewer/dns.c` does).

**It is the only place that knows about IPv4-mapped addresses and scope
ids.** On a dual-stack socket an IPv4 peer arrives as `::ffff:a.b.c.d`; on an
IPv4 socket the same peer arrives as plain IPv4. The helpers treat the two as
one address:

- Compare with `boloAddrEqual` (host and port), `boloAddrSameHost` (host
  only) or the keys below, never with `memcmp` on the `sockaddr`. A mapped
  IPv4 address and the same plain IPv4 address are equal.
- Write text with `boloAddrFormat` (`1.2.3.4:27500`, `[2001:db8::1]:27500`)
  or `boloAddrFormatHost` (the host alone, with no brackets). A mapped address
  prints as plain IPv4, so `::ffff:` never appears on screen or in a log.
- A link-local IPv6 address keeps its scope id. The scope id takes part in
  comparisons and prints as a `%scope` suffix (`fe80::1%en0`).

`boloAddrKey` is 21 bytes: the family, the address and, for a link-local
address only, the scope id. The port is not part of it. `boloAddrPrefixKey`
is the same key with the last 8 bytes of an IPv6 address zeroed, so every
address in one /64 gives one key. The join rate limiter
(`serverJoinRateLimitAllow`, `src/server/udp/udp_server_join.c`) keys its
buckets on the prefix key, because one home connection holds a whole /64 and
could otherwise walk addresses as it walks ports. The join cookie
(`serverCookieCompute`, the same file) uses the whole-address key, because it
proves the joiner receives at exactly that address.

For the 4-byte address fields of the older wire packets, `boloAddrV4` reads
the IPv4 address of a plain or mapped address and `boloAddrFromV4` builds an
address from one.

### One resolver

**`bolo_resolve_addr` in `bolo_addr.h` is the only place a host string that
may be a name becomes a `BoloAddr`.** `boloAddrParse` reads numeric text
(brackets, port and `%scope` included) and never looks a name up. What the
resolver does:

- Off Apple platforms a numeric host is parsed and used as written; only a
  name reaches `getaddrinfo`.
- On macOS and iOS every host, an IPv4 literal included, goes through
  `getaddrinfo` with `AF_UNSPEC` and `AI_DEFAULT`. On an IPv6-only network
  with NAT64 that call is what turns `1.2.3.4` into the synthesised IPv6
  address the gateway forwards; parsing the literal directly would give an
  IPv4 address with no route.
- A lookup that fails with `AI_ADDRCONFIG` set is tried once more without it,
  because `AI_ADDRCONFIG` can fail `localhost` on a machine with no network
  interface up.

The family hint picks among the results: the first of the hinted family, else
the first of the other. **Every game lookup passes `BOLO_RESOLVE_PREFER`**
(`AF_INET`), so a name with both A and AAAA records resolves to IPv4: every
server released before IPv6 support listens on IPv4 only, and the client does
not try a second address after a failed join. A name with no IPv4 address
falls back to its IPv6 one, which is the case on an IPv6-only network.

The one exception is a lookup whose datagram must reach the tracker over
IPv6. `udpClientSendPunchRequest` (`src/bolo/transport_udp_client.c`) for an
IPv6 target, and `trackerAddrs` (`src/server/udp/udp_server_tracker.c`)
for the host's second keepalive and probe, pass `AF_INET6`, then check that
the result is an IPv6 address that is not IPv4-mapped and send nothing when
it is not (the hint falls back to IPv4 when the tracker's name has no IPv6
address).

The game browser's country lookup and reverse lookup
(`src/gui/sdl3/dialogs/imgui_gamebrowser.cpp`) call `getaddrinfo` themselves
to produce text; neither produces an address anything is sent to.

### Dual-stack sockets

**`createUdpSocket` opens one socket for both families.** It opens
`AF_INET6` and clears `IPV6_V6ONLY` before any bind (Windows sets it by
default and Linux follows the `bindv6only` sysctl), so IPv4 peers reach the
socket as mapped addresses. When the IPv6 open fails or the option cannot be
cleared, as on a machine with no IPv6 stack, it opens `AF_INET` instead. It
returns the family it opened, and each owner keeps that family beside the
socket (`sockFamily` in the client transport's context and in `udpServer`)
and passes it to every send.

**`udpSendTo(sock, sockFamily, ...)` converts the destination to the
socket's family** with `boloAddrToFamily`: an IPv4 destination on an IPv6
socket goes out as a mapped address. An IPv6 destination on an IPv4 socket
cannot be sent; it is refused with an error in the log, for the first five
refusals and then one in every thousand, so a peer the game keeps sending to
cannot fill the log.

The web build never opens an IPv6 socket: it sends through Emscripten's IPv4
socket emulation, and `udpOpenDualStackSocket` returns no socket there.

What stays IPv4 only by design:

- The LAN broadcast search (`discoveryFindBroadcastGamesAsync`,
  `src/bolo/discovery.c`), because IPv6 has no broadcast. mDNS finds IPv6
  hosts on a LAN instead (see "LAN discovery" below).
- The 4-byte address fields of the older protocol: `GAMEID.serveraddress` in
  the info packet, which stays zero when the server's public address is IPv6
  so the finder uses the datagram's source, and the bodies of packets 153,
  154 and 157.
- Port mapping on the router through libplum (`src/bolo/nat_portmap.c`). An
  IPv6 host behind a router firewall is reached through the tracker instead
  (see "Hole punching over IPv6" below).

### The reply-source rule

**The server replies to a peer from the local address that peer's datagrams
arrive on.** A server socket bound to the any address leaves the source of
each reply to the operating system. On a host with more than one address of a
family, such as an IPv6 host with a stable and a temporary address, the
system can pick one the peer never sent to, and a router firewall in front of
the joiner drops a reply from an address the joiner did not contact.

- `udpEnableRecvLocalAddr` asks the server socket, before it is bound, to
  report each datagram's destination address (`IPV6_RECVPKTINFO` or
  `IPV6_PKTINFO`, and `IP_PKTINFO` or `IP_RECVDSTADDR`, by platform). A
  platform that refuses is logged once as a warning and the socket works as
  before.
- `udpRecvFromLocal` returns that address with each datagram, with port 0. A
  destination that cannot be sent from (unspecified, multicast, or the IPv4
  limited broadcast) is returned as an empty address.
- `udpSendToFrom` names a local address as a datagram's source. A send with a
  source that fails for any reason but a full socket buffer is sent once more
  without it, and the first such failure in the process is logged as a
  warning. A source the platform has no control message for is left out the
  same way.

Each client slot (`UdpServerClient.localAddr`) and each spectator slot stores
the local address its join arrived on, written at join through
`srvRxLocalAddrFor`. A client slot's is written again, with its address, when
a NAT rebind moves the slot to a new address by its connection id
(`serverHandleInput`, `src/server/udp/udp_server_send.c`).

`srvSendTo` in `src/server/transport_udp_server.c`, which every server send
to a peer goes through, picks the source in `srvReplySource` by three rules:

1. A reply to the datagram being handled goes out from the address that
   datagram was sent to. This covers a peer that has no slot yet. The rule is
   skipped when the datagram came with no local address, so a slot's stored
   one still applies.
2. Otherwise, a connected client's or spectator's stored local address.
3. Otherwise none, and the system picks.

**`srvSendToNoSource` is for sends that run outside the server mutex.** The
tracker update, the keepalive, the probe and the punch bursts
(`src/server/udp/udp_server_tracker.c`) run on the tick outside the mutex and
never go to a peer that holds a slot. `srvSendTo`'s lookup reads the client
and spectator tables, which another thread may change under the mutex, so
these sends skip it and let the system pick the source. A new send of that
kind must use `srvSendToNoSource`.

### The send cap

**`UDP_MAX_SEND` (1232) is the most any sender may put in one datagram, to
any peer.** IPv6 routers never fragment, and 1280 bytes is the smallest MTU
every IPv6 path has to carry; less the 40-byte IPv6 header and the 8-byte UDP
header, that leaves 1232 bytes. IPv4 peers get the same cap, so there is one
send path. `UDP_MAX_PAYLOAD` (1400) is the size of every receive buffer. It
is larger so that a datagram from a peer built to 1400, the cap senders were
held to before, is still read whole.

**A snapshot over the cap leaves out shells and tank explosions, never a
base or a pill.** The fullest snapshot the tables allow is 1385 bytes.
`udpServerPackSnapshotEntries` (`src/server/udp/udp_server_send.c`) sets
aside the room every base and pill needs before it packs the tanks, shells
and tank explosions, so what does not fit is shells first and tank
explosions after them. A client keeps the owner and armour it last heard for
a base or pill a snapshot leaves out, while a shell or an explosion left out
is sent again, or is over, a tick later. Every tank always fits. The order
of the entries on the wire is unchanged. The unit case
`send_cap_snapshot_keeps_bases_and_pills` packs the fullest tables against
the cap.

A new sender budgets against `UDP_MAX_SEND`, never against the size of the
buffer it builds in. `COMMAND_MAX_SEND_BYTES` (1221,
`src/bolo/internal/transport_command_codec.h`) is the largest encoded command
one `PACKET_COMMAND_TICK` can carry under the cap: 1232 less the 8-byte
header, the count byte and the 2-byte entry length. Only
`CMD_SET_SCRIPT_LIST` can pass it, since its fields allow 1293 bytes. Its
encoder refuses such a list, and `clientSimNetSendSetScriptList`
(`src/bolo/client_net.c`) runs the encoder before queueing and drops a list
that fails, because a command the queue can never send would hold every later
command behind it.

The unit case `send_cap_join_download_play` (`tests/unit/test_send_cap.c`)
joins a server over loopback, takes the map download and plays one minute of
game time, then checks that the largest datagram either side sent is at most
`UDP_MAX_SEND`. The counter it reads, `udpTestLargestSend`, exists only in
builds with `WB_ENABLE_NETIMPAIR`.

### Text forms

**An IPv6 address written with a port is in brackets:**
`[2001:db8::1]:27500`. In the client, `parseServerAddressPaste` and
`formatServerAddressHostPort` in
`src/gui/sdl3/dialogs/server_address_parse.h` are the one reader and the one
writer of `host:port` text. The reader takes `host`, `host:port`, `[v6]`,
`[v6]:port`, a bare IPv6 literal (two or more colons and no brackets, read
whole with no port) and any of these behind a scheme such as `winbolo://`.
The join dialog, `winbolo://` links (`gameFrontSetAddressFromWebLink`,
`src/gui/sdl3/gamefront.c`), the in-game join prompt and the web client's
`server=` parameter all go through it. The writer brackets a host that
contains a colon, and `formatSteamConnectString` writes the Steam rich
presence `connect` value with it, so a friend's client reads the value back
with the same reader.

**A link-local, loopback or unspecified address is never published to Steam
or shown as the address to give another player.** `formatSteamConnectString`
refuses such a numeric host (a host name is always allowed).
`guiServerDisplayAddress` (`src/gui/sdl3/dialogs/imgui_server_address.h`)
replaces a LAN host's loopback self-join with the address this machine routes
from, IPv4 first, from `boloAddrLocalForRoute`, which never returns a
loopback or link-local address; the loopback address stays only when the
machine has no route in either family. An unspecified address is not shown.

### LAN discovery

**mDNS carries A and AAAA records.** The server's answer
(`mdnsAdvertiseBuildRecords`, `src/server/mdns_records.h`) has an A record
when the host has an IPv4 LAN address and an AAAA record when it has an IPv6
one. The instance name is `WinBolo-<a>-<b>-<c>-<d>-<port>` from the IPv4
address when there is one, and `WinBolo-v6-<last 8 hex digits of the IPv6
address>-<port>` on a host with only IPv6. The advertised IPv6 address
(`mdnsFindLocalAddr6`, `src/server/mdns_advertise.c`) is a global or
unique-local one over a link-local one on the same interface; on a LAN with no
router a link-local address is all there is, and it is taken. A host with an
IPv4 LAN address takes its IPv6 address only from the interface the IPv4
address is on, and sends no AAAA record when that interface has none: an
address on another interface would send a browser somewhere it cannot reach
on this LAN.

**The browser prefers IPv4.** `discoveryMdnsFillServer`
(`src/bolo/discovery_mdns.c`) takes the A address, else the AAAA address, else
the datagram's source. An AAAA record carries no scope, so a link-local AAAA
takes the scope id of the datagram's source, the interface the answer arrived
on, and is ignored when that is not known. A global AAAA is kept over a
link-local one in the same answer.

**The vendored `mdns.h` joins ff02::fb on the default interface**
(`mdns_socket_setup_ipv6` uses interface 0), which leaves the interface to the
system. On POSIX systems the game's code sets the interface after the library
has opened the socket: the advertiser joins the group again on the interface
its AAAA address belongs to and sets `IPV6_MULTICAST_IF` to it, and the
browser sends its query once on each IPv6 interface. When the system refuses
the interface 0 join (a LAN with only link-local addresses can have no IPv6
route to choose by), the advertiser and the browser bind the socket and make
it non-blocking themselves, as the library would have done. The advertiser's
IPv6 socket sets `IPV6_V6ONLY`, so it does not answer each IPv4 query a second
time.

Known limits in the code:

- On Windows the IPv6 address to advertise comes only from the routing table
  (`boloAddrLocalForRoute`, never link-local), and the group join and the
  query use interface 0, so a Windows host with no IPv4 address and no router
  does not advertise over IPv6. Listing the interfaces there needs
  `GetAdaptersAddresses` and the IP Helper library, which the code does not
  link.
- The iOS browser (`iosDiscoveryParseInstance`, `src/gui/ios/ios_discovery.m`)
  reads the server's address from the dotted-quad instance name, so it does
  not list a host named `WinBolo-v6-...`.

### Hole punching over IPv6

A host behind a router firewall is reached through the tracker: the joiner
asks the tracker, the tracker tells the host, and the host sends five 1-byte
datagrams to the joiner so the router lets the joiner's join in. Packets 153,
154 and 157 carry a 4-byte IPv4 address and stay for IPv4 targets. Packets
232 to 234 carry an address of either family:

| Packet | Direction | Body |
| --- | --- | --- |
| `PACKET_PUNCH_REQUEST6` (232) | joiner to tracker, over IPv6 | the host's address; the tracker takes the joiner's from the datagram's source |
| `PACKET_PUNCH_NOTIFY6` (233) | tracker to host | the joiner's address as the tracker saw it |
| `PACKET_PUNCH_PROBE_REPLY6` (234) | tracker to host | the answer to a `PACKET_PUNCH_PROBE_REQUEST` (156) that arrived over IPv6: the host's address as the tracker saw it |

The body is 19 bytes after the 8-byte header, `[family 1][address 16][port 2,
big endian]`: family 6 fills all 16 address bytes, and family 4 puts an IPv4
address in the first 4 and zeros in the rest. No scope id is carried, so a
link-local address is never sent. `packPunchAddr` and `unpackPunchAddr`
(`src/bolo/transport_udp_common.c`) are the only writer and reader:
`packPunchAddr` writes a plain or mapped IPv4 address as family 4 and writes
nothing for an empty, unspecified, loopback or link-local address, and
`unpackPunchAddr` refuses a short body, another family and an unspecified
address.

**The joiner reaches the tracker over the target's family.**
`buildPunchRequest` writes packet 153 for a plain or mapped IPv4 target and
232 for an IPv6 one, and nothing for a loopback, link-local or unspecified
target. The tracker learns the joiner's address from the request's source,
and the host's burst toward the joiner leaves from the host's own address, so
for an IPv6 host the tracker has to see the joiner's IPv6 address.
`udpClientSendPunchRequest` therefore sends a 232 only from a dual-stack
socket and only to the tracker's IPv6 address, and sends nothing when the
tracker's name has none.

**The host sends its keepalive and its probe to the tracker over both
families.** `transportUdpServerSendNatKeepalive` and
`transportUdpServerSendPunchProbe` send to the address `BOLO_RESOLVE_PREFER`
gives and, when that is IPv4, the socket is dual stack, the machine has an
IPv6 route and the tracker's name has an IPv6 address, a second time to the
tracker's IPv6 address. The tracker can push a notify or a probe reply to the
host only over a path the host has opened, so both paths are kept open. The
tracker's two addresses are looked up at most once a minute (`trackerAddrs`
keeps them), because these sends run on the server tick and a name lookup
can block. The host drops a 154 or a 233 that names an unspecified, loopback
or link-local address. A 234 with an
IPv6 address is recorded apart from the IPv4 result
(`serverInstanceRecordProbeReply6`); when no IPv4 path was found and that
probe answered, the port-mapping status the lobby shows is
`SERVER_PORTMAP_IPV6_OK` (`src/server/server_lifecycle.h`) in place of
`SERVER_PORTMAP_FAILED`, with the IPv6 address the tracker saw as its
external address.

The packet numbers and the body layout must match the tracker's own header
(`tracker/udp.h`).
