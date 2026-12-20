# Terrain: what each client holds

## Remembered terrain: `OverviewMap`, never `brainMap`

**For remembered terrain, read `OverviewMap` — never `brainMap`.**
Two map-shaped arrays hang off a `ClientSim` and only one of them
answers "what has this player seen?".

`clientSimGetOverviewMap` returns the fog memory: for each square,
the tile it carried the last time the local player could see it,
plus the regions they can see this instant. It stores the *drawn*
tile — alliance-correct pillboxes and bases, mines only where the
client knows one — and freezes a square when it leaves view. The
memory is seeded from the map when it lands (the terrain is in the
map file every client holds — for a client that joined a running
game, the terrain as the round started; see "Per-client terrain"),
so every square reads dimmed from the first frame; entities stay
gated on the live regions, and a seeded square freezes like any
other until the player can see it. The one exception is the
player's own fireball after their tank has died: its entry stays in
the snapshot's list wherever it flies, because the view follows it
as the classic screen centres on it, and it shows the player nothing
they could not already see.

Which regions are live follows the server's view policies rather
than the client's own idea of what it may watch: the tank's own
block, plus a block on each viewable pillbox, allied base and
allied tank whose category the server allows. A category set to
`off` contributes none. Under `key`, watching an item takes the
tank's own block away for as long as it lasts — one view at a
time, the way the classic screen leaves the tank behind while the
player is in an item view. That is the map choosing what to draw,
not what it holds: the server sends the recipient's own tank screen
whatever it is watching, because the client predicts its tank
against the ground round it. Under `decay` a
region also carries a brightness — full while its proximity clock
is inside the window, ramping down over the last
`VIEW_DECAY_FADE_SECS` seconds of it, and gone once the clock runs
out, at which point the squares under it freeze the way any region
leaving view does. So the fog never shows as live a square the
server is not feeding.

`clientSimGetBrainMap` returns the terrain array brains reason
over, and it is not a record of anything the player saw. It holds
raw map bytes rather than tiles; `viewport.c` writes every square
the viewport passes over into it; `screenBrainMapFillFromMap`
fills it from the entire map for bots; and `mapSetPos` refreshes
a square on the server sim whenever the terrain there changes,
whoever can or cannot see it. Drawing from it would show ground
the player cannot currently see: for the local host and for bots
it carries terrain changes made anywhere on the map, and a bot's
copy is filled from the whole map outright. A client on the wire
is the narrower case — the server withholds the changes outside
its viewports, so what never arrived cannot be in `brainMap`
either — but the rule is the same one either way, and
`OverviewMap` is the array that answers the question being asked.

The two are deliberately not unified. Pointing brains at the fog
memory would change how bots play, which is a gameplay decision
and not a refactor.

## Per-client terrain

The server does not send every terrain change to every client. It keeps, per
slot, a copy of the terrain that client is supposed to have —
`clientKnownMap[MAX_TANKS]` in `ServerSim` — and every question of the form
"what map does this client hold?" is answered from that copy rather than from
the live map.

**What writes the copy.** A slot the UDP transport has marked culled
(`shadowCulledSlots`, set when the transport takes the slot and cleared when it
goes) has each map event tested against that client's viewport set — the same
rects `serverSimBuildViewports` produces for entity culling: the tank's own
screen plus a screen for each pillbox, base and allied tank its view policies
allow, plus, while a `key` category is granting the item the client reports
watching, that item's screen beside them. An event inside the rects is queued on
`CHANNEL_MAP` as before *and* its new terrain byte written into that slot's
copy. An event outside them is skipped and the copy keeps the old byte — that
staleness is the record of what the client is owed. The write is tied to the
enqueue, not to the test, so a queue-full drop also leaves the copy stale and
heals the same way. In-process clients — the local host player and bots — are
never marked culled: they take every change, and their copy tracks the live
map. The one gap is a tick that produces more than `MAX_MAP_EVENTS` terrain
changes: the overflow never reaches any copy, and since each client's checksum
is taken over its own copy, the two ends still agree and nothing asks for a
resync. It takes a pathological tick to reach, and no normal round comes near
it.

**How ground fills in as a client drives into it.** There is no "this client
entered an area" event; the disagreement itself is the trigger.
`serverSimShadowSweep` compares a slot's copy against the live map *inside that
slot's current rects* and turns each differing square into an
`EVENT_MAP_CHANGE` on that client's queue, advancing the copy as it emits. It
runs on a slot-staggered `MAP_SWEEP_STRIDE` cadence (each slot comes up every
five frames) and emits at most `MAP_SWEEP_MAX_EVENTS` a sweep, and never more
than the queue has room for, so driving into long-changed ground cannot crowd
out live changes; whatever is left over is still a difference and goes out on a
following sweep. The sweep is held off while a resync is in flight, since that
transfer carries the whole copy anyway.

**The checksum is taken over the copy.** `hdr.mapChecksum` is stamped on each
client's own full-sync tick from `mapCalcChecksum` over
`clientKnownMap[slot]`, not over the live map. This is what keeps a culled
client out of a resync loop: it legitimately does not hold the live map, so
hashing the live map would give it a mismatch it could never clear — three
mismatches ask for a resync, the resync would deliver a map that still does not
hash to the live one, and the client would keep asking until it hit
`MAP_RESYNC_MAX_ATTEMPTS` and disconnected. Hashing what the client was
actually sent makes the two ends agree by construction once the sweep has
caught up. The recording paths (`noCull`) have no client copy behind them and
hash the live map.

**Resync and join read the copy too.** A resync blob is built by
`serverSimGetCompressedMapFor(sim, slot, …)`, which serialises that slot's copy
alongside the current (public) pill/base/start structs — streaming the live map
there would hand a client exactly the ground it was culled out of. A wire client
joining a game already running is re-seeded from the round-start copy of the
terrain (`serverSimShadowSeedRoundStart`) and its download blob comes from that
same copy, so arriving — or leaving and rejoining — tells it nothing about what
has happened since the round began; it is paid the differences by the sweep as
its viewports cover the ground. A lobby or countdown joiner keeps the current
map, which nothing has changed yet.

**Building the blob also writes the copy, in one case.** The blob puts each
pillbox on the square the slot holds for it, and `mapLoadCompressedMap` turns a
wall, half-wall, river or deep sea under a pillbox on the map into road and
takes the mine off a mined square. When the pillbox has left that square out of
the slot's sight, the terrain there is real and the client loses it, while
`mapCalcChecksum` treats the square as road on both ends, so the checksums
agree. `serverSimGetCompressedMapFor` therefore writes the loader's result into
the slot's copy for every such pillbox, so the copy says what the client holds
after the load and the sweep sends the live terrain once the square is in view.
A pillbox in a tank and a pillbox still on its square are left alone, and the
copy is put back if no blob is produced.
