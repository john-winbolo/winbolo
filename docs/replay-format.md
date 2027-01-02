# WinBolo Replay (`.wbv`) Format

This document describes the recorded-game format that the **Log Viewer** plays
back. It is distinct from the per-session debug logging covered in
[logging.md](logging.md).

A `.wbv` file is a complete recording of a game: an initial world snapshot
followed by a tick-by-tick stream of events, with periodic re-snapshots. The
Log Viewer replays it by reconstructing the snapshot and applying each event to
the simulation.

## Container

A `.wbv` file is a standard **ZIP archive** (DEFLATE) whose main member is
named `log.dat`. Because it is ordinary ZIP, the payload can be extracted with
any unzip tool.

A logged round also carries `attribution.trk`
(`src/bolo/public/attribution_track.h`), and a round that ran scripts
carries `scripts.json`, described below. Both are written by `logStop`
after `log.dat` is closed. The track's multi-byte fields — the header's slot
and record counts, each record's tick and a damage record's amount — are
little-endian.

A round played on a map with ground heights also carries `heights.dat`,
described below. Ground heights are a build option (CMake `WINBOLO_HEIGHTS`,
off by default): a build without it writes no `heights.dat` and plays a
recording that has one flat.

Files are named `<timestamp>_<mapname>.wbv`, e.g.
`20260609t015459_DH-Oil_Rig.wbv`.

| Code path | Files |
|---|---|
| Writing | `src/bolo/log.c` (`logStart`, `logWriteSnapshot`, `logAddEvent`, `logWriteTick`) |
| Reading | `src/logviewer/blocks.c` (ZIP open + decompress), `src/logviewer/screen.c` (`lv_logLoad`, `lv_screenProcessLog`) |
| Constants | `src/bolo/public/log.h`, `src/logviewer/lv_log.h` |

### `scripts.json`

What the scripts of a scripted round were. The scenario host builds the
text at the end of a round boot that loaded its scripts and hands it to
the sim (`serverSimSetScenarioRecordText`); `logStop` writes it as this
member. A round that ran no script has no text, so a plain round's
archive has no `scripts.json` — including a plain round that follows a
scripted one on the same server, and a lobby-only log. Text over
`SCN_RECORD_TEXT_MAX` (256 KiB, `src/bolo/public/scripts_record.h`) is
not stored and so not written.

The log viewer reads the member when it opens the recording, alongside
`attribution.trk` (`src/logviewer/blocks.c`), into `LvScripts` on its state
(`src/logviewer/logviewer.h`). A member that is absent, over the cap, not
JSON or of another version leaves the viewer without one, and the recording
plays as it would have without it.

With Options → Regions on, the viewer outlines each of the member's `regions`
on the map with its name; a region a script defines while the round runs is
not in the member and is not drawn.

```json
{
  "version": 1,
  "map": "Survival.map",
  "mods_enabled": true,
  "rules": { "tank_reload_ticks": 8 },
  "regions": [ { "name": "keep", "x": 100, "y": 100, "w": 12, "h": 12,
                 "file": "Survival.map" } ],
  "scripts": [
    { "file": "Survival.map", "source": "map", "kind": "scenario",
      "manifest": { "...": "..." } },
    { "file": "NoLgmDeaths.scenario.lua", "source": "server", "kind": "mod",
      "manifest": { "...": "..." } }
  ]
}
```

| Key | Meaning |
|---|---|
| `version` | `1` |
| `map` | The committed map's file name |
| `mods_enabled` | Whether the lobby's mods switch was on |
| `rules` | The composed rules table the round opened on, keyed by rule name; a whole-number value is written as an integer |
| `regions` | The composed regions, each with `file`, the name of the script that declared it |
| `scripts` | One row per script in load order. Mods switched off did not run and are not listed |
| `scripts[].file` | The script's file name, not its path. A script packed into a map has the map's name |
| `scripts[].source` | `map` for the committed map's own script, `server` for a script from the server's scenarios directory |
| `scripts[].kind` | `mod` for a script whose manifest says `kind = "mod"`, otherwise `scenario` |
| `scripts[].manifest` | That script's own manifest as `manifest.json` writes it, rebuilt from the table the round loaded, so its `rules` are what that one file set |

### `heights.dat`

The ground heights of the map the round was played on
(`src/bolo/public/log_heights.h`): exactly 65,536 bytes, one a square, the
square at (x, y) at byte `x * 256 + y`, in units of an eighth of a wall. The
zip's own DEFLATE is the only compression. `logStop` writes it after
`log.dat` is closed, from the heights the sim holds then; a map's heights do
not change during a round. A round on a flat map has no member, so its
archive is the one it always was.

The log viewer reads the member when it opens the recording
(`lv_blocksGetHeights`, `src/logviewer/blocks.c`) and shades its map and its
game view with it the way the game shades its own
(`src/gui/sdl3/height_shade.h`). A recording without the member, or with one
of any other length, plays flat. A live stream has no zip and so no heights.
`log.dat` holds no heights and is the same bytes with or without the member.

## Header

The decompressed `log.dat` begins with a plaintext header, immediately followed
by the first `LOG_EVENT_SNAPSHOT` record.

| Field | Size | Notes                                                           |
|---|---|-----------------------------------------------------------------|
| Magic | 8 | Literal `WBOLOMOV`                                              |
| Version | 1 | `0`, `1`, `2`, or `3` (current)                                 |
| Map name | 1 + N | Length byte + UTF-8 name. The map loaded when the log opened; `log_MapName` (70) names the map the round is played on and replaces it |
| Game type | 1 | From `gameTypeGet()` — 1 open, 2 tournament, 3 strict, 4 scripted |
| Allow hidden mines | 1 | Boolean                                                         |
| AI type | 1 | `aiType` — whether brains are allowed, not a bot difficulty     |
| Password | 1 | Boolean (game is password-protected)                            |
| Max players | 1 | 1–16                                                            |
| Version major / minor / revision | 3 | `BOLO_VERSION_*`                                                |
| Server IP | 4 | Currently `0.0.0.0`                                             |
| Server port | 2 | Big-endian; currently `0`                                       |
| Game create time | 4 | Big-endian Unix timestamp; its low byte seeds the V0/V1 XOR key |
| WBN key | 32 | WinBolo.net game server key                                     |

## Records

After the header the body is a stream of records, each introduced by a 1-byte
opcode (`src/bolo/public/log.h`):

| Code | Name | Layout |
|---|---|---|
| 0 | `LOG_QUIT` | opcode only — end of stream |
| 1 | `LOG_NOEVENTS` | opcode + `count:u8` — advance 1–255 ticks with no events |
| 2 | `LOG_NOEVENTS_LONG` | opcode + `count:u16` (little-endian) — advance up to 65535 ticks |
| 3 | `LOG_EVENT` | opcode + `count:u8` + events |
| 4 | `LOG_EVENT_LONG` | opcode + `count:u16` (little-endian) + events |
| 5 | `LOG_EVENT_SNAPSHOT` | opcode + snapshot body (see below) |

### The end of a recording

Each server frame's events are written as one entry when the frame ends.
Events the server adds after that, between frames, wait for the next
frame's entry. When the log closes (`logStop`), the events still waiting,
followed by the events the round log's stop hook adds, are written as one
last `LOG_EVENT` entry, of the same form as any other, and then comes
`LOG_QUIT`. A log closed with no events waiting and none from the hook has
no such entry. A reader plays the last entry as one more 20 ms step. A
recording made by an older writer dropped the events still waiting, so its
last entry, when it has one, holds the stop hook's events alone. One of the
waiting events is the `log_Pause` of a game that is paused when its log
closes: a paused game writes no entry, so the record would otherwise not be
in the file. When the waiting events are more than one entry holds, as after
a long pause (see "`log_Pause` and `log_Resume` payloads"), they are written as
several such entries, in order, each one more 20 ms step.

## Events

Events live inside `LOG_EVENT` / `LOG_EVENT_LONG` blocks. From V2 on each
event is framed as:

```
[type:u8][payload_len:u16 big-endian][payload:payload_len bytes]
```

`type` is one of the `logitem` values (`src/bolo/public/log.h`). Strings inside
payloads use a Pascal form: a 1-byte length followed by that many bytes.

Selected event types (see the `logitem` enum for the complete list):

| Value | Name | Payload |
|---|---|---|
| 1 | `log_PlayerJoined` | flags + country + account flags + Pascal name |
| 2 | `log_PlayerQuit` | player |
| 3 | `log_PlayerLocation` | player + map x/y + packed pixel x/y + frame/boat nibbles |
| 4 | `log_LgmLocation` | LGM (man) position |
| 5 | `log_MapChange` | cell x, y, terrain type |
| 6 | `log_Shell` | shell  (position, direction, owner) |
| 7–17 | `log_Sound*` | sound x/y for each of 11 sound events |
| 18–20 | `log_Message*` | server / all-players / specific-players chat. A dedicated server with `-bothost-enforce-server-limit` writes a `log_MessageServer` line when it runs more bots than its own slots and no Bot Host can take one ("The server is running 6 bots but has room for only 3. Bots might play worse."), once each time it goes over |
| 21 | `log_ChangeName` | player + Pascal name |
| 22–24 | `log_Ally*` | alliance request / accept / leave |
| 25–26 | `log_BaseSet*` | base owner / stock (shells, mines, armour) |
| 27 | `log_PillSetOwner` | pillbox owner |
| 28 | `log_PillSetHealth` | Version-dependent. V3: pillbox index, then its armour — one byte each. V2 and earlier: one byte holding the index in the high nibble and the armour in the low. A reader must take the length from the file's version byte; reading two bytes from a V2 file eats the next event's type code |
| 29–30 | `log_PillSetPlace`, `log_PillSetInTank` | pillbox placement / in-tank |
| 31 | `log_SaveMap` | the host saved the map mid-game |
| 32–33 | `log_LostMan`, `log_KillPlayer` | man lost / player killed |
| 53 | `log_GameSettings` | Pascal-form blob of every lobby setting (below) |
| 54 | `log_Ping` | Smart ping: sender, kind, world x/y (below) |
| 55 | `log_TankSetStock` | Tank stocks: player, shells, mines, armour, trees (below) |
| 56 | `log_TankSetModifiers` | Per-tank modifiers: `player:u8`, then a Pascal blob of six bytes: speed, acceleration, turn, reload, damage dealt, damage taken, each a percent with 0 meaning classic. Speed goes up to 2000; when it is past 255 the speed byte holds 255 and the blob is eight bytes, the six followed by the whole speed as a big-endian `u16`. A speed that fits a byte always writes the six-byte blob. A reader consumes the blob by its length byte and applies it only when the length is 6 or 8; a reader that knows only the six skips an eight-byte record whole |
| 57 | `log_EntityChange` | One pillbox, base or start joined the map or left it (below) |
| 58 | `log_EntityMasks` | Which pillboxes, bases and starts are on the map (below) |
| 59 | `log_ServerText` | A server line a scenario wrote: `destTeam:u8` (0 = everyone), `destPlayer:u8` (0xFF = everyone), Pascal text |
| 60 | `log_GameTimeSet` | The round's game time after a scenario changed it: `frames:i32` big-endian, 20 ms each, the unit of the snapshot's game length. A recording made before this record carried frames holds 10 ms ticks here, twice the number, and nothing in the record tells the two apart, so a viewer shows double the time left for it |
| 61 | `log_RuleSet` | One simulation rule a scenario changed (below) |
| 62 | `log_ScnPanel` | One scenario panel's display list (below) |
| 63 | `log_ScnScore` | A scenario's score for one player or one team (below) |
| 64 | `log_ScnAnnounce` | An announcement a scenario put up (below) |
| 65 | `log_ScnMarker` | A scenario map marker (below) |
| 66 | `log_ScnHint` | An order a scenario gave one bot (below) |
| 67 | `log_ServerTick` | The server's game tick at this entry (below) |
| 68 | `log_ScnStatus` | A scenario's status line at the top of the view (below) |
| 69 | `log_VoiceEveryone` | Who a scenario sent the round's voice to: `on:u8`, 1 for every player and 0 for the talker's allies alone. Written when the value changes |
| 70 | `log_MapName` | Pascal-form name of the map the round is played on. Written when the round starts. A log that opens in the lobby writes its header before the host chooses the map, so the header can name the previous round's map; a reader shows this name in its place |
| 71 | `log_PlayerLag` | One player's network lag: RTT and the rewind the server used (below) |
| 72 | `log_OverrunStats` | The server's tick timing and each bot's overruns, as the console's overrun lines print them (below) |
| 73 | `log_BotHostData` | What the bot placement measured and chose for each host: probes, free CPU readings and decisions (below). Only with `-record-bothost-data` |
| 74 | `log_BuilderCheck` | What the server tested when a shell's blast came near a builder who was out, and what it found (below). In the `.wbv` only, never in the spectator stream |
| 75 | `log_SlowTick` | One server frame that took more than 20 ms, or started late, and the time of each of its parts (below) |
| 76 | `log_Pause` | A pause of the AI players or of the whole game began, or a single player game was stopped: what, who and why (below) |
| 77 | `log_Resume` | That pause ended: what, who, why and how long it lasted (below) |
| 78 | `log_PlayerAccount` | One seated player's account flags as the server holds them: signed in to WinBolo.net, Steam linked, bot (below). In the `.wbv` only, never in the spectator stream |

### `log_GameSettings` payload

The blob is a Pascal form like the name payloads — a 1-byte length followed by
that many bytes — but the bytes are binary and may contain `0x00`. The length is
18 today and the layout is append-only, so a reader takes the fields it knows
and skips the rest by the framed length. A shorter payload is an older writer:
a reader takes what is there and treats the bytes past the end as zero, which
is the value each later field had before it was recorded.

| Bytes | Field | Notes |
|---|---|---|
| 0 | View policies | 2 bits per category: pill 0–1, base 2–3, ally 4–5; bit 6 classic mode, bit 7 allies in trees. Same packing as `INFO_PACKET.view_policies` |
| 1–2 | Pill view decay | Big-endian seconds; meaningful only when the pill policy is `decay` |
| 3–4 | Base view decay | Big-endian seconds; same condition |
| 5–6 | Ally view decay | Big-endian seconds; same condition |
| 7 | Game type | `gameType` — 1 open, 2 tournament, 3 strict, 4 scripted |
| 8 | AI policy | `aiType` — 0 `aiNone`, 1 `aiYes`, 2 `aiYesAdvantage`, 3 `aiFull` |
| 9 | Flags | bit0 hidden mines, bit1 time limit on, bit2 auto-lock on game start, bit3 ranked, bit4 password set, bit5 allow new players, bit6 overview window is classic, bit7 line of sight is not off |
| 10–11 | Time minutes | Big-endian; meaningless when the time-limit bit is clear |
| 12–13 | Lobby locks, low half | Big-endian — bits 0–15 of the `LOBBY_LOCK_*` mask (`src/bolo/public/wire_limits.h`), which settings the host was allowed to change |
| 14–15 | Lobby locks, high half | Big-endian — bits 16–31 of the same mask. Absent in a recording older than the field, where it reads as zero |
| 16 | Settings flags | bit0 smart pings banned (`LOG_SETTINGS_FLAG_SMART_PINGS_OFF`); bit1 positional sound on (`LOG_SETTINGS_FLAG_POSITIONAL_SOUND`), where sounds tell each player which side they are on and a banded distance. Absent in a recording older than the byte, where it reads as zero — smart pings allowed and every sound centred, which is what those servers did |
| 17 | Pauses per player | `u8`, 0 to 3 (`SIM_PAUSES_PER_PLAYER_MAX`): how many times each human player could pause the game for everyone in one game. 0 means players could not pause. Absent in a recording older than the byte, where it reads as zero, which is what those servers allowed |

Bit 4 of the flags says only that a password is set; the password itself is
never recorded.

The flags byte at offset 9 is **full**. Bits 6 and 7 are one bit each because
the overview window and the line-of-sight mode have two values apiece today
(`OverviewWindow` and `LineOfSightMode` in `src/bolo/public/view_policy.h`); a
third value in either setting has nowhere to go in that byte. Byte 16 is where
a new flag belongs: it was added for smart pings, carries positional sound in
bit 1, and has six bits free.

The lock mask is carried **whole**, as a `uint32_t`, but in two pieces: bytes
12–13 hold its low half and bytes 14–15 its high half. The split is not a
layout choice so much as the history — the low half is as old as the event and
the high half was appended when `LOBBY_LOCK_SMART_PINGS` (`1u << 16`) became
the first lock above bit 15. Folding the mask into four contiguous bytes would
have made every reader written before that change misread a new recording, so
the old two bytes stay where they are and still mean what they always did.

The event is written by `src/server/server_dedicated_log.c` when the lobby opens,
when the round starts, and when a lobby edit changes any of these values, so a
recording seeked to the middle needs the earlier events to know the current
settings.

### `log_Ping` payload

A smart ping — the League-style pie-menu marker a player drops on the map for
their team. Six bytes, no Pascal string:

| Bytes | Field | Notes |
|---|---|---|
| 0 | Sender | Player slot |
| 1 | Kind | `PING_KIND_*` (`src/bolo/public/input_packet.h`) — 0 standard, 1 caution, 2 assist me, 3 attack, 4 on my way, 5 bot command |
| 2–3 | World X | Big-endian |
| 4–5 | World Y | Big-endian |

The position is in WORLD units — 256 per map square, the same units the tank
positions in a snapshot use — rather than a map square, so the marker lands
where the sender's cursor was rather than snapped to a tile.

In a live game a ping is delivered only to the sender's own team and allies;
the recording is not filtered that way, because a replay is watched from
outside and has no team to be on. The viewer draws every ping in the file, in
the kind's colour, for `PING_DISPLAY_MS` of playback time.

### `log_TankSetStock` payload

One tank's four stock values. Five bytes, no Pascal string:

| Bytes | Field | Notes |
|---|---|---|
| 0 | Player | Player slot |
| 1 | Shells | |
| 2 | Mines | |
| 3 | Armour | |
| 4 | Trees | |

Written by the same per-tick pass that writes `log_PlayerLocation`
(`serverSimLogTick`), and only when at least one of the four differs from the
last record written for that tank — so a tank whose stocks are unchanged costs
nothing, and there is at most one record per tank per tick. A recording written
before this event existed carries none; the reader then has only what the
snapshot player blocks give it.

### `log_EntityChange` payload

The map's pillbox, base and start lists are mutable mid-round. Three header
bytes and then the item's map record as a Pascal form — a 1-byte length
followed by that many binary bytes, which may contain `0x00`:

| Bytes | Field | Notes |
|---|---|---|
| 0 | Kind | 0 pillbox, 1 base, 2 start (`ENTITY_KIND_*`, `src/bolo/public/control_event.h`) |
| 1 | Index | The item's number in its list, counting from 0 |
| 2 | On the map | 1 the item has joined the map, 0 it has left it |
| 3 | Record length | 6 for a pillbox or a base, 3 for a start |
| 4.. | Record | The item's map data, below |

The record for a pillbox is x, y, owner, armour, speed, in-tank; for a base
x, y, owner, armour, shells, mines; for a start x, y, direction. A pillbox's
reload, cool-down and just-seen and a base's refuel time, base time and
just-stopped are the server's per-tick working state and are not in the
record — nothing rebuilds them from a recording.

A removal is a tombstone: the item's number and the list's count stay, so
every number above the removed one goes on meaning the same item, and the
record the removal carries is the one the item had as it went — enough for a
script or a reader to put it back. An add names the number the server's list
chose, which is the lowest removed slot or, failing that, one past the end;
the count rises to cover a number past it and the slots the gap opens up are
off the map.

The snapshot's pill, base and start blocks carry a count and a record each
and have nowhere to say which of them are on the map, so a reader keeps its
own flags across a snapshot: a number it already had keeps the flag these
records gave it, a number the blob has grown past the old count arrives on
the map, and a number the blob no longer reaches is off it. The flags a
snapshot cannot state come from the `log_EntityMasks` record after it. The
same event travels live as `CTRL_ENTITY_CHANGE`, carrying the identical
record.

### `log_EntityMasks` payload

Which indices are on the map. Six bytes, no Pascal string:

| Bytes | Field | Notes |
|---|---|---|
| 0–1 | Pillbox mask | Big-endian; bit i set means pillbox index i, counting from 0, is on the map |
| 2–3 | Base mask | Big-endian; same meaning for bases |
| 4–5 | Start mask | Big-endian; same meaning for starts |

Each list holds at most 16 items, so 16 bits covers every index a list can
name. A bit at or above a list's own count names no item and is ignored.
These are the same three masks `CTRL_ENTITY_SYNC` carries to a live client,
and the writer builds both from one function.

Written immediately after every snapshot, including the one a recording opens
with, as a one-event `LOG_EVENT` block. A snapshot restates every record and
every count but has nowhere to put the live flags, so without this a reader
starting at a snapshot — a fresh open, or a scrub back to one — would put
every item back on the map and keep it there. The record applies the flags and
nothing else: the counts and the records are the ones the snapshot installed,
and an index taken off the map keeps its record, so an index put back holds
the item it always held.

It is **not** written when every index within every count is on the map. That
is what loading a map produces and what a reader's own load assumes, so a
round that never takes an item off the map carries none of these records and
its bytes are unchanged.

### `log_RuleSet` payload

One number in the simulation's rules table — the per-simulation table of
gameplay values in `src/bolo/internal/sim_rules.h` — after a scenario changed
it. Two header bytes, then the value as a Pascal form: a 1-byte length
followed by that many binary bytes, which may contain `0x00`:

| Bytes | Field | Notes |
|---|---|---|
| 0–1 | Rule | Big-endian; the field's index in the table, counting from 0 in the order `SimRules` declares its fields (`ScnRuleIndex`, `src/bolo/scenario_api/scenario_defs.h`) |
| 2 | Value length | Always 8 |
| 3–10 | Value | Big-endian IEEE-754 binary64 of the value the field ended up holding |

The value is written as a double rather than as a scaled integer because the
table holds both kinds of field: most are `int32_t` and sixteen are `float`,
and one fixed width has to carry either. A double is exact for an `int32_t`
field across its whole range and for every value a `float` field can hold, so
the record states the number the rule actually took rather than a rounded
copy of it. The eight bytes are the double's bit pattern serialised most
significant first, so a host's own byte order does not reach the file.

The rules control event on the wire (`CTRL_SIM_RULES`) makes the same choice
for the same reason, in four bytes rather than eight: a float rule travels as
its own IEEE-754 bit pattern, most significant byte first, not as a
fixed-point scaling of it. Scaling a float rule would round it — an
acceleration allowed down to 0.01 comes back as 0.0117 at a ×256 scale, which
is not the number the server is simulating with.

The record carries the value **after** the write, not the value the scenario
asked for: a script that asks an integer rule for `3.7` leaves the field
holding `3`, and `3` is what a reader sees. A rule the scenario asked for and
was refused writes no record at all, because a refused change leaves the
table exactly as it was.

Written by the scenario funnel's set-rule arm
(`src/server/sim/server_sim_scenario.c`). The viewer collects every change
when it loads the recording, with the time playback reaches it, and shows each
rule's value at the playhead: the last change at or before it, else the value
`scripts.json` says the round opened on, else the classic value. A recording
with no `lgm_blast_shape` reads the classic value of the version in its
header: 0 before 2.2.2, else 2. A live spectator feed gets no server version,
so it reads this build's classic value, 2. A record
whose length is not 8, whose rule index names no rule or whose value is not
finite is consumed and ignored. A live feed has no file to walk, so there the
changes are collected as playback reaches them.

### `log_ScnPanel` payload

One scenario panel's display list, as the panel op published it. Every update
replaces the whole list, so a record states a panel's entire contents and a
reader needs no history:

| Bytes | Field | Notes |
|---|---|---|
| 0 | Panel id and owner | Low four bits: the panel id, always 0, the in-game square, which is the only panel there is. High four bits: which script of the round's list drew it, 0 for the first script and for engine calls (`SCN_PANEL_WIRE` in `scenario_panel.h`). A recording made before owners existed has 0 there throughout |
| 1 | `destTeam` | 0 = everyone, otherwise the team number the list was held to. Teams run 1–15 |
| 2 | `destPlayer` | 0xFF = everyone, otherwise the 0-based player slot the list was held to |
| 3–4 | List length | Big-endian; 0 for a list that cleared the panel |
| 5… | List | That many bytes of display-list primitives |

The length is a big-endian `u16` rather than a Pascal string's single byte
because a list runs to `SCN_PANEL_MAX` (1017) bytes, well past what one byte
counts. This is the longest record the format carries, and the constant every
single-event buffer is sized by (`LOG_EVENT_MAX_BYTES`,
`src/bolo/public/log.h`) is worked out from it.

The list's own bytes are the drawing primitives described in
`src/bolo/public/scenario_panel.h` — rectangles, lines, text, a player's name,
a sprite, a bar and a timer, each an opcode byte followed by fixed operands
with multi-byte fields big-endian. A reader hands them to `scnPanelParse`,
which is the one function every frontend validates a list with, so a malformed
list is refused identically wherever it arrives.

A text, name or timer at the large size is stored with a size byte of normal
and followed by a size mark: a rect with `x` 2 and every other operand 0.
A reader from before the large size draws that rect as nothing and the item at
normal size; `scnPanelParse` folds the mark back into the item before it.

Written by the scenario funnel's panel arm
(`src/server/sim/server_sim_scenario.c`), which parses a list before it
publishes one, so a list in a recording is one that parses. The viewer keeps
the list for its destination, checking it with `scnPanelParse` first, and
rebuilds every panel at the playhead after a seek. It shows whichever script
wrote to a destination last. A record whose low four bits are a panel id
other than 0, a destination out of range, a length past `SCN_PANEL_MAX` or a
list that does not parse is consumed and ignored.

### `log_ScnScore` payload

A scenario's own score for one player or one team. Two header bytes, then the
number and its label:

| Bytes | Field | Notes |
|---|---|---|
| 0 | Kind | 0 = a player's score, 1 = a team's (`ScnScoreKind`) |
| 1 | Target | Under the player kind, the 0-based player slot; under the team kind, the team number, which runs 1–15 |
| 2–5 | Score | Big-endian signed `int32` |
| 6 | Label length | 0–15 |
| 7… | Label | That many bytes, the label the scenario gave the row |

The label is capped one below its sixteen-byte field so that what is recorded
and what the control event's body carries are the same string: the field has
no room for a terminator past its last byte.

The record is broadcast in the same sense the control event is — the target
says whose score it is, not who was meant to see it — so there is no
destination pair here.

Written by the scenario funnel's score arm. The viewer keeps the score for its
slot or team and rebuilds the scores at the playhead after a seek. A record
with another kind, a target out of range or a label past 15 bytes is consumed
and ignored.

### `log_ScnAnnounce` payload

A big line a scenario put across the game view. Four header bytes, then the
line as a Pascal string, then a position when the script gave one:

| Bytes | Field | Notes |
|---|---|---|
| 0 | `destTeam` | 0 = everyone, otherwise the team number the line was held to. Teams run 1–15 |
| 1 | `destPlayer` | 0xFF = everyone, otherwise the 0-based player slot |
| 2–3 | Ticks | Big-endian; how long the line stays up |
| 4 | Text length | 0–128 for a line with no position; 1–125 for a line with a position |
| 5… | Text | That many bytes |
| after the text | Position x | Only for a line with a position: the centre of the line across the view, 0 = left edge, 254 = right edge, 127 = the middle |
| next | Position y | The same, down the view: 0 = top edge, 254 = bottom edge |

The two position bytes are written only for a line with a position, so a line
with none is recorded byte for byte as it was before positions existed, and
is drawn where announcements always go. A reader takes them when the framed
length has at least two bytes left after the text, and leaves anything after
them for the framed length to skip. A byte of 255 reads as 254. A viewer that
predates the position skips the two bytes by the framed length.

A text length of 0 is the clear: the scenario took the line down, and the
ticks alongside it were not read. A line with something in it is never
recorded with a tick count of 0 — the arm refuses that rather than putting a
line up for no time.

Written by the scenario funnel's announce arm. The viewer keeps the last line,
with the time it landed, until a clear replaces it, and rebuilds it at the
playhead after a seek. A record with a destination out of range or a text
past 128 bytes is consumed and ignored. Playback also posts each line to the
viewer's newswire once, whatever its destination, prefixed "[Team N]" or
"[name]" when it went to a team or a player; a clear posts nothing, and a
seek's rebuild posts nothing.

On the wire the line travels as `CTRL_SCN_ANNOUNCE`: the ticks as a
big-endian `u16`, then the text with no length byte, then for a line with a
position a 0x00 and the same two position bytes. A client that predates the
position reads the whole rest of the body as the text; the 0x00 ends the text
it draws, in the usual place. It refuses a body whose text part is longer
than 128 bytes, so a line with a position is held to 125 bytes of text.

### `log_ScnStatus` payload

A scenario's status line: one line at the top of the game view that stays up
until the scenario changes or clears it. Six header bytes, then the line as a
Pascal string:

| Bytes | Field | Notes |
|---|---|---|
| 0 | `destTeam` | 0 = everyone, otherwise the team number the line was held to. Teams run 1–15 |
| 1 | `destPlayer` | 0xFF = everyone, otherwise the 0-based player slot |
| 2–5 | Countdown end | Big-endian `u32`: the server tick (`log_ServerTick`'s clock) the countdown runs to. 0xFFFFFFFF = no countdown |
| 6 | Text length | 0–128 |
| 7… | Text | That many bytes |

A text length of 0 is the clear: the scenario took the line down for that
destination, and the countdown alongside it is 0xFFFFFFFF.

Written by the scenario funnel's status arm, only when the line changes: a
call that restates the line a destination already holds, with the same
countdown, writes nothing. The viewer keeps one line for each destination,
with the time it landed, and rebuilds them at the playhead after a seek. It
shows the followed player the latest of the lines to everyone, to that
player's team and to that player's slot, and draws the countdown against the
tick at the playhead. A record with a destination out of range or a text past
128 bytes is consumed and ignored. A viewer that predates the record skips it
by its framed length.

On the wire the same line travels as `CTRL_SCN_STATUS` on the control
channel: the countdown end as a big-endian `u32`, then the text with no
length byte, running to the end of the body or to a 0x00. Bytes after a 0x00
are room for later fields and a reader skips them. A client that predates the
event skips it as an unknown control type.

### `log_ScnMarker` payload

One scenario map marker, kept by id. Four header bytes, then the placement as
a Pascal form: a 1-byte length followed by that many binary bytes:

| Bytes | Field | Notes |
|---|---|---|
| 0 | Marker id | 0–15 |
| 1 | Kind | 0 = a map square, 1 = follow a player, 2 = clear the id (`ScnMarkerKind`) |
| 2 | `destTeam` | 0 = everyone, otherwise the team number. Teams run 1–15 |
| 3 | `destPlayer` | 0xFF = everyone, otherwise the 0-based player slot |
| 4 | Placement length | Always 4 |
| 5 | x | Map square, under the square kind |
| 6 | y | Map square, under the square kind |
| 7 | Slot | The 0-based player slot, under the follow kind |
| 8 | Colour | A palette index, 0–15 (`ScnPanelColour`) |

The clear kind reads none of the four placement bytes; they are written
whatever the kind so that every marker record is the same length.

Written by the scenario funnel's marker arm. The viewer keeps each marker by
id until a clear removes it — the record has no expiry — and rebuilds the
markers at the playhead after a seek. A record with an id past 15, a kind past
2, a destination out of range, a placement that is not four bytes, a colour
past 15 or a follow slot past the last slot is consumed and ignored. The
viewer draws the markers the followed player would see on its map — one to
everyone, one to that player's slot, or one to the team log_TeamSet last put
that slot on — a follow marker on its slot's tank while that tank is on the
map.

### `log_ScnHint` payload

One order a scenario gave one bot. The bot's seat, then the verb the order
led with as a Pascal string:

| Bytes | Field | Notes |
|---|---|---|
| 0 | Slot | The 0-based seat the hint was for |
| 1 | Verb length | 0–63 |
| 2… | Verb | That many bytes |

The rest of the hint's pairs are not recorded. What a key means is a contract
between the script and the brain it was written for, so nothing outside that
brain can read them; what a replay can say is which seat was given which
order, and that is what goes down.

Written by the scenario funnel's hint arm. The viewer consumes the record and
shows nothing for it.

### `log_ServerTick` payload

The server's game tick — `sim->tick`, a hundred a second and reset to 0 at
each round's start — for the entry the record sits in:

| Bytes | Field | Notes |
|---|---|---|
| 0–3 | Tick | Big-endian `u32` |

A scenario counts in this tick: a panel's timer target and an announcement's
arrival are both stated in it. Playback time is not, so without this record a
reader cannot tell what a timer read at a given moment.

Written by the server's per-tick log pass (`serverSimLogTick`,
`src/server/sim/server_sim_tick.c`) in a running round, queued just before
the tick's `logWriteTick`, so it lands in that tick's own `LOG_EVENT` block. It
is written at the round's first entry, at every entry where a snapshot was
written (`logSnapshotWrittenThisTick`), and at every entry whose tick is a
multiple of `FULL_SYNC_INTERVAL` (250) whether or not a snapshot was written
there. A tick that meets more than one of these still carries one record.
While the records of a long pause still wait to be written (`logHasBacklog`)
neither the periodic snapshot nor the interval's record is written: the
snapshot would come ahead of records older than it, and the record would be
written ticks after the tick it names.

The interval is for a live spectator of a server that is not recording to a
file. Such a server writes no snapshot into the stream it feeds spectators:
`logWriteSnapshot` returns before noting one when no `.wbv` is open, and the
spectator ring's keyframes do not note theirs. Without the interval that feed
would carry the round's first anchor and no other. On a recording server the
interval ticks are the ones the periodic snapshot is written at, so the
interval adds a record to a file only where that snapshot was skipped.

The server writes one entry every other game tick, and the decoder spends
20 ms on every record it reads, so playback time and entries drift apart: a
`LOG_NOEVENTS` run, a snapshot and the entity-mask block each cost playback
20 ms with no entry behind them. The viewer therefore counts entries rather
than milliseconds. At load it walks the file and counts, record by record:

| Record | Entries |
|---|---|
| `LOG_NOEVENTS` / `_LONG` of n | n, one on each waiting step |
| `LOG_EVENT` / `_LONG` | 1 |
| `LOG_EVENT_SNAPSHOT` | 0 |
| The block holding `log_EntityMasks` after a snapshot | 0 |
| The block of events a snapshot flushes ahead of itself | 0 |

The last row is the block `logWriteSnapshot` writes when its tick had queued
events before the snapshot; the tick itself is counted later, by
`logWriteTick`. It is the block straight before a snapshot, but so is the
previous tick's own block when the snapshot's tick had queued nothing, and the
two are written alike. The viewer counts it as a flush and lets the next
record settle it: two records say how many entries passed between them, and a
count one short means the block was the previous tick's. A block holding
`log_ServerTick` is never a flush.

Each record becomes an anchor, and the tick at any playback time is the last
anchor's tick plus two for every entry counted since it. Before the first
anchor the viewer counts back from it, and not below 0. A later record with a
lower tick starts a new round's run and is kept like any other. A record whose
length is not 4 is consumed and ignored.

A live feed has no file to walk. Its records come from the spectator ring,
one per entry, so each counts one — a keyframe snapshot included — and the
viewer counts them and collects the anchors as playback first reads them.

A recording made before this record existed has no anchors, and the viewer
falls back to playback time: `ms / 10`.

### `log_PlayerLag` payload

One player's network lag. Four bytes, no Pascal string:

| Bytes | Field | Notes |
|---|---|---|
| 0 | Player | Player slot |
| 1–2 | RTT | Big-endian `u16`, in ms. The server's measure of the round trip to that player's client (`pingMs`, `src/server/udp/udp_server_send.c`) |
| 3 | Rewind | `u8`, in 20 ms entries. The rewind computed from that player's last input, which a shell fired then would use (`serverSimComputeLagCompTicks`, `src/server/sim/server_sim_tick.c`), at most `LAG_COMP_MAX_TICKS` (14, 280 ms) |

The rewind is the age of the world that player's screen showed at their last
input, as the server measures it. The server computes it for every input, shot
or not, and rewinds the other tanks by that many entries when it tests a tank
shell fired with that input. A viewer that draws the
other tanks, builders and shells that many entries back from the present
shows the round about as that player saw it on their own screen.

Written by the server's per-tick log pass (`serverSimLogTick`,
`src/server/sim/server_sim_tick.c`) in a running round, after the snapshot and
the `log_ServerTick` record, so it lands in that tick's own `LOG_EVENT` block.
Each connected player gets a record (`serverSimLagLogStep`, which uses
`serverSimLagLogDue`):

- at the first entry after the player connects,
- at the round's first entry and at every entry where a snapshot was written,
- when `LAG_LOG_INTERVAL_TICKS` (100 ticks, 1 s) passed since the last record,
- when the RTT moved by `LAG_LOG_RTT_STEP_MS` (20 ms) or more, or the rewind
  by `LAG_LOG_REWIND_STEP` (2 entries) or more, since the last record. Such a
  change waits until `LAG_LOG_MIN_GAP_TICKS` (10 ticks, 5 entries) have
  passed since the last record, so a client that flaps its view tick gets at
  most one change record every 5 entries. A change inside that gap is not
  lost: at the gap's end the player's values then are written.

Bots are written the same way. Their RTT is 0, and their rewind is what the
server used for them, which is 0 or close to it.

A value stays in effect until the next record for the same player. A reader
takes the four bytes it knows and skips the rest by the framed length, so a
later version can add fields after these. A record shorter than four bytes is
consumed and ignored. A viewer made before this record skips it by its framed
length, the same as any other event it does not know.

### `log_OverrunStats` payload

The server's timing and the bots' overruns: the numbers the server's console
prints in its overrun lines (`serverSimPrintOverrunStats`,
`src/server/sim/server_sim_round.c`), and the same as the "info" command's
timing lines. Built and read by `overrunRecordEncode` and
`overrunRecordDecode` (`src/bolo/public/overrun_record.h`). Every multi-byte
field is big-endian. A time is a `u16` in tenths of a millisecond, so 1234 is
123.4 ms and 65535 (6553.5 ms) is the most it holds; a longer time is
written as 65535.

A 44-byte fixed part:

| Bytes | Field | Notes |
|---|---|---|
| 0 | Version | `u8`, 2 (1 before the bots' hosts were added). A later version adds its fields after the ones below |
| 1 | Flags | Bit 0: round end, written as the round's log closed. Bit 1: the round had bots, so bytes 21–42 hold values |
| 2–5 | Round frames | `u32`, running 20 ms server frames of the round so far. 1500 is 0:30, 3000 is 1:00 |
| 6–7 | Tick last | `u16` tenths of a ms. The server loop's last frame |
| 8–9 | Tick EWMA | `u16` tenths of a ms |
| 10–11 | Tick peak | `u16` tenths of a ms. The worst frame this round |
| 12–15 | Over budget | `u32`. Frames this round that took the budget or more |
| 16 | Budget | `u8`, whole ms. 20 |
| 17–18 | Simulation last | `u16` tenths of a ms. The two simulation steps of the last frame |
| 19–20 | Simulation EWMA | `u16` tenths of a ms |
| 21 | Workers | `u8`. Bot pool worker threads; 0 is a single thread |
| 22 | Active bots | `u8` |
| 23–24 | Target | `u16` tenths of a ms. The think target for one bot |
| 25–26 | Brain last | `u16` tenths of a ms. The bot pool's brain phase in the last frame |
| 27–28 | Brain EWMA | `u16` tenths of a ms |
| 29–30 | Brain peak | `u16` tenths of a ms. The worst single think in the pool this round |
| 31–32 | Bot prep last | `u16` tenths of a ms. The pool's work outside the brains |
| 33–34 | Bot prep EWMA | `u16` tenths of a ms |
| 35–38 | Total overruns | `u32`. Thinks over the target this round, all bots |
| 39–42 | Total thinks | `u32`. Thinks this round, all bots |
| 43 | Bot count | `u8`, 0 to 16. The bot parts that follow |

Then 13 bytes for each bot:

| Bytes | Field | Notes |
|---|---|---|
| 0 | Player | Player slot |
| 1–2 | Last | `u16` tenths of a ms. The bot's last think |
| 3–4 | Peak | `u16` tenths of a ms. Its worst think this round |
| 5–8 | Overruns | `u32`. Its thinks over the target this round |
| 9–12 | Thinks | `u32`. Its thinks this round |

A bot that has no brain has zeros in its part.

Version 2 then adds where each bot's brain ran. First one byte for each bot,
in the order of the bot parts:

| Value | Meaning |
|---|---|
| 0 | The server's own process |
| 1 to the host count | A Bot Host: its place in the host table below, from 1 |
| 255 | Not known (a Bot Host whose name the server did not have) |

Then the host table: a `u8` host count, 0 to 16, and for each host a `u8`
name length, 0 to 31, and that many bytes of the name, with no terminator.
The name is the one the lobby's Bot Host rows show; for the Bot Host inside
a player's client it is the player's name. Each host is in the table once,
in the order its first bot comes.

So a version 2 record is 45 bytes with no bots, 44 + 14 x bots + 1 with
every bot in the server's process, and at most 781 bytes (16 bots on 16
hosts with 31-byte names). A version 1 record is 44 bytes with no bots and
252 bytes with 16. A reader of a version 1 record, or of a version 2 record
whose host bytes or host table are cut short, has every host not known. A
host byte past the table reads as not known too.

The Log Viewer's Server timing table puts the bots of a version 2 record
under a header for each host: "Server:" for the bots in the server's process
first, then "Bot Host <name>:" for each host in the table's order, then
"Bot Host ?:" for bots whose host is not known. A record with no host known
for any bot (version 1) shows one list with no headers.

The same bytes, version 2 and on, are the body of the `CTRL_BOT_TIMING`
control event (`control_event.h`), which the server sends to every player and
spectator once a second while the game has bots, and once with no bots when
the last bot goes. Its roundFrames is 0 and its flags have no round end bit.
The client's System Info groups its bot rows the same way.

The counts and the peaks start again at each round start; the EWMA and last
values are the server's running ones. Writing a record resets nothing, so the
counts and peaks in each record cover the round from its start, not the 30
seconds since the record before. The change over that time is the difference
of the counts of two records next to each other.

Written by the server (`serverLifecycleReportOverrunStats`,
`src/server/server_lifecycle.c`) every 30 seconds of the round: at frame
1500 (0:30), 3000 (1:00), 4500 (1:30) and so on (`serverOverrunRecordDue`).
The console's overrun lines print less often, at 1:00 and then at every 5
minutes (`serverOverrunStatsDue`), and each of those frames also has a
record. A record is written after the frame's own time is recorded, so it
includes that frame, and it lands in the next entry of the log. The round
log's stop hook (`serverLifecycleLogRoundEndOverrunStats`, set with
`logSetStopHook`) writes one more, with the round-end flag, when the round's
log closes, so a round shorter than 30 seconds still has one. That record
is the last event of the last entry before `LOG_QUIT` (see "The end of a
recording" above). A log that closes without a round
having run since the last round-end record gets none. When the log closes
on a frame that is a multiple of 1500, the log holds two records with the
same frame count: the timed one, and the round-end one with the round-end
flag. A reader keeps both.

Only the hosts that tick through `serverInstanceTick` in
`src/server/server_lifecycle.c` write this record: WinBoloDS, and a game
hosted from the desktop, iOS or Android client. They also record through the
round log (`serverDedicatedLogInstall`), which sets the stop hook for the
round-end record. Two hosts write no overrun record at all. WinBoloHeadless
ticks its server through the local transport and opens and closes its log
itself (`src/headless/headless_main.c`). The browser build's
`serverInstanceTick` is a stub that runs `serverSimLocalTick` alone
(`src/wasm/server_stubs_wasm.c`), and its `serverLifecycleSetRoundLogHooks`
is a stub too.

A reader takes the fields it knows and skips the rest by the framed length. A
record shorter than 44 bytes, or with version 0, is consumed and ignored. A
viewer made before this record skips it by its framed length, the same as any
other event it does not know. `tools/wbv_overruns.py` prints a file's records
as text.

### `log_BotHostData` payload

What the server's bot placement measured and chose for each host
(`botHostOvrProbeAll` in `src/server/udp/udp_server_bothost.c`, the rules
in `botHostOverrunProbe` in `src/bolo/bot_host_link.c`). The payload is the
whole framed length; `src/bolo/public/bothost_record.h` encodes and decodes
it. Every multi-byte field is big-endian.

| Offset | Field | Meaning |
|-------:|-------|---------|
| 0 | `version:u8` | 3 (2 in logs made before dynamic slots, 1 before the overrun move by rate) |
| 1 | `kind:u8` | 1 HOST, 2 PROBE, 3 READING, 4 DECISION, 5 CPU |
| 2 | `host:u8` | 0 the server's own process, h + 1 Bot Host h |

Then, by kind (0xFF in a byte field: none):

- HOST: `player:u8` (the player whose own Bot Host it is, 0xFF for a listed
  host and the server), then the name as a length byte and its bytes. Written
  once per host per log, before its first probe.
- PROBE, once a second per host: `bots:u8`, `slots:u8`, `limit:u8` (0xFF: no
  lowered limit), `thinks:u16`, `overruns:u16`, `flags:u8` (bit 0: this
  probe is bad), `badProbes:u8`, `probes:u8` (the bad probes in the window
  and the probes in it; from version 2 `badProbes` is 0xFF), then from
  version 2 `windowRate:u16` (the host's rate, its overruns over its thinks
  in the window, in hundredths of a percent; 0xFFFF while not known). With
  the scaled wait (`-bothost-overrun-step-min-secs` below the step time),
  after a move or a raise the window is the probes since that change, so
  `windowRate` can be known with `probes` below the full window. From
  version 3 `ceiling:u8` and `start:u8` follow: the host's dynamic slots
  (`-bothost-dynamic-slots`), the most its live limit may reach and the limit
  a game starts at, 0xFF in both for a host with no dynamic slots. For a
  host with dynamic slots `slots` is its ceiling and `limit` its live limit.
- READING, each free CPU sample per host (default every 5 s): `free:u8`
  (0..100, 0xFF not known), `botCpu:u8` (the `CTRL_BOT_HOST_CPU` byte),
  `bots:u8`, `flags:u8` (bit 0: the bots thought; bit 1: bad).
- DECISION: `decision:u8` (1 trigger (version 1 only), 2 move, 3 cut,
  4 raise, 5 raise refused, 6 placement refused, 7 would move: the bot stays
  because of `-bothost-nomove`, 8 the spread offered a server bot to a Bot
  Host, 9 the spread moved a bot off a Bot Host, 10 no better host: the host
  is over the target rate but no bot may move, 11 hold: no place had a
  slot for the bot `seat`, so it was held (`host` is where it ran,
  `toHost` is 0xFF, the reason is "no room" and the free CPU check is that
  of the server), 12 resume: the held bot `seat` ran again on `toHost`,
  which had a slot (`host` is `toHost`, the reason is "room on the server"
  or "room on a Bot Host" and the free CPU check is that of `toHost`);
  only older servers wrote 11 and 12, as a server now holds no bot, 13
  dynamic raise: the live limit went up by up to
  `-bothost-raise-step` bots (the reason is "free CPU above the reserve"),
  14 start: a game starts at the host's start, 15 carry: a game starts at
  the limit the last game ended with (`-bothost-carry-limit`); 13 to 15 are
  version 3 only, and carry the change in `limitBefore` and `limitAfter`),
  `limitBefore:u8`, `limitAfter:u8`,
  `badProbes:u8`, `probes:u8`, `flags:u8` (bit 0: the one-bot cost is
  known; bit 1: the free CPU average is known; bit 2: the one-bot cost
  is the full-budget estimate), `predicted:s16` (the
  predicted free CPU in tenths of a percent), `cost:u16` and `freeAvg:u16`
  (tenths of a percent), `lowestClean:u8`, `highestBad:u8`, `seat:u8` (the
  bot that moved), `toHost:u8` (where it went, as `host`), then the reason
  as a length byte and its bytes. Decisions 8 and 9 carry the free CPU
  check of the host the bot goes to (`toHost`); the others carry that of
  `host`. Their reason is why the bot moved: "the server is over its
  slots" or "the Bot Host it leaves is over its slots" (`host` had more
  bots than its slots; older recordings say "over its slots" for both),
  "overrun rate" (the window rate of `host` was
  at or above the target rate), "low free CPU" (`host` failed the free CPU
  check for the bots it had), "low free CPU, batch" (one bot of a free CPU
  batch: `host` was short by several bots and gave them in one step; one
  decision 8 or 9 per bot, then a decision 3 with the same reason and the
  lowered limit; one target may take several bots of a batch, as many as
  its free slots and its free CPU room let it, and the free CPU check of
  each of its records counts the bots it took before that one), "lower
  lag" (`toHost`, another Bot Host, has much less lag than `host`), or "the
  spread" (the even spread of `-bothost-spread-even`, and every decision 8
  and 9 in logs made before these reasons). From version 2 the reason is
  followed by `srcRate:u16` and `dstRate:u16` (the window rates of `host`
  and `toHost` in hundredths of a percent, 0xFFFF none: a target with no
  bots has no rate), `moves:u8` (m,
  the bot's overrun moves in this game before this one), `rule:u8` (0 none,
  1 normal, 2 emergency, 3 trial), `staySecs:u16` (the seconds since the
  bot's last overrun move, or since it was first seen) and
  `needStaySecs:u16` (the stay the rule needed, 0 for the emergency rule),
  0xFFFF none. Decisions 2 and 7 of the overrun move fill all of them;
  decision 10 fills `srcRate` only; the others have none.
- CPU, each free CPU sample per host while the game runs: `shown:u32` (the
  per-bot CPU the lobby and the game show, in thousandths of a percent of
  that machine's CPU, 0xFFFFFFFF none), `source:u8` (0 none, 1 measured,
  2 last measured, 3 full budget), `budget:u32` (the full-budget estimate,
  same unit), `botCpu:u8`, `bots:u8`, `overrunTenths:u16` (the overrun rate
  since the last CPU record in tenths of a percent, 0xFFFF no thinks),
  `free:u8` and `slots:u8` (the host's effective slots).

Written only when WinBoloDS runs with `-record-bothost-data`, or a client
hosts with `Record Bot Host Data=Yes` in the `[SETTINGS]` section of its
preferences file. Without it the log holds none and its bytes are the same
as before this record. A reader takes the fields it knows and skips the rest
by the framed length; a record shorter than its kind's fields, of version 0
or of a kind it does not know is consumed and ignored. A reader made before
this record skips it by its framed length. The Log Viewer shows the records
in its Bot Hosts window.
### `log_BuilderCheck` payload

What the server tested when a shell's blast came near a builder, and what it
found: the builder's tested place, the rule, the rewind and the result. The
Log Viewer's "Server Check" picture draws it with Hit Boxes on. Built and read
by `builderCheckRecordEncode` and `builderCheckRecordDecode`
(`src/bolo/public/builder_check_record.h`). Every multi-byte field is a
big-endian `u16`. A place is in world units (a map square is 256), the same
numbers the server tested, with no rounding.

23 bytes:

| Bytes | Field | Notes |
|---|---|---|
| 0 | Version | `u8`, 1. A later version adds its fields after the ones below |
| 1 | Builder | `u8`, the builder's player slot |
| 2 | Shooter | `u8`, the shell's player slot; 255 for a pillbox's shell |
| 3 | Pillbox | `u8`, the pillbox index whose shell it was; 255 for none |
| 4 | Result | `u8`. 0 lives: tested, the blast did not catch him. 1 dies. 2 host refused: caught, and the host (a scenario's `can_die`) refused the death. 3 not tested: the shooter's screen showed no builder, or he was in a tank that could not be hit |
| 5 | Flags | Bit 0: the square rule (the blast's square is solid, or the shell hit the thing on it). Bit 1: the tested place is on the blast's square. Bit 2: the tested place is from the builder's history, as the shooter's screen had him. Bit 3: he was in his tank on the server. Bit 4: the shell hit a pillbox, wall, forest, boat, shore or bridge |
| 6 | Shape | `u8`, the `lgm_blast_shape` rule: the open-ground area (0 half-square circle, 1 Mac box, 2 Mac area) |
| 7 | Rewind | `u8`, game ticks the test went back. 0 is the present |
| 8 | Shell rewind | `u8`, the shell's own rewind, before the builder's one tick less (`shell_lgm_rewind.h`) |
| 9–10 | Blast X | `u16` world units |
| 11–12 | Blast Y | |
| 13–14 | Tested X | `u16`, where the server tested him |
| 15–16 | Tested Y | |
| 17–18 | Present X | `u16`, where he was on the server at that tick, before the test |
| 19–20 | Present Y | |
| 21–22 | Pill range | `u16` world units, the `pill_range` rule, which also caps the open-ground area |

Written by the server (`shellsLogBuilderCheck`, `src/bolo/shells.c`) while a
round log is recorded, once for each builder test of a shell that ended (a
hit or a shell that ran out), when the builder was out (out now, or out on
the shooter's screen) and his tested place or his present place is on the
blast's square or one of its eight neighbours. Mines and tank explosions write
none. It is written to the `.wbv` only: the spectator stream does not carry it,
so the network traffic is the same, and it changes nothing in the game.

A reader takes the fields it knows and skips the rest by the framed length. A
record shorter than 23 bytes, or with version 0, is consumed and ignored. A
viewer made before this record skips it by its framed length, the same as any
other event it does not know.

### `log_SlowTick` payload

One server frame that took more than its 20 ms, or that started late, and how
long each part of it took. A frame on time gets no record, so a round where
the server keeps up has none. Built and read by `slowTickRecordEncode` and
`slowTickRecordDecode` (`src/bolo/public/slow_tick_record.h`). Every
multi-byte field is big-endian. A time is in tenths of a millisecond, so 612
is 61.2 ms: a part is a `u16`, and 65535 (6553.5 ms) is the most it holds;
the total, the gap and the pause are `u32`.

34 bytes:

| Bytes | Field | Notes |
|---|---|---|
| 0 | Version | `u8`, 1. A later version adds its fields after the ones below |
| 1 | Flags | Bit 0, long: the frame took more than 20 ms. Bit 1, late: the frame started late (below). Both can be set |
| 2–5 | Tick | `u32`. The server's game tick when the frame started, on the clock `log_ServerTick` counts. A running frame runs two ticks, this one and the next |
| 6–9 | Total | `u32` tenths of a ms. The frame's whole time, start to end |
| 10–13 | Gap | `u32` tenths of a ms. From the start of the frame before to the start of this one. 20 ms on a server that keeps up; 0 for the server's first frame |
| 14–17 | Pause | `u32` tenths of a ms. From the end of the frame before to the start of this one: the time outside both frames |
| 18–19 | Network receive | `u16` tenths of a ms. Reading the players' packets and the work they queue |
| 20–21 | Lock wait | `u16` tenths of a ms. Waiting for the tick mutex that the console and other threads also take |
| 22–23 | Bots | `u16` tenths of a ms. The bots' think (`serverSimLocalBotTick`) |
| 24–25 | Simulation | `u16` tenths of a ms. The two simulation steps, less the scenario and the round log parts, which run inside them. Out of the running state, the lobby's one step |
| 26–27 | Scenario | `u16` tenths of a ms. The scenario script's hook (Lua mods) and the fill and roster work it queues |
| 28–29 | Recording | `u16` tenths of a ms. The round log's tick (`serverSimLogTick`: snapshots, records, the zip write) and the brain debug recording's block roll and disk check. Not in it: the brain debug block's close at game over and the round log's close at the end of the round, which are counted in Other |
| 30–31 | Network send | `u16` tenths of a ms. Sending the snapshots and the events; out of the running state, the timeout check and a game-start send |
| 32–33 | Other | `u16` tenths of a ms. The total less every part above: the mDNS and WinBolo.net work, the round's edges (game over, rotation, empty reset), the brain debug block's close at game over, the round log's close at the end of the round, the tracker and NAT work. 0 when the parts, each rounded on its own, add to more than the total |

The rule (`slowTickRecordReason`):

- Long when the total is more than 20 ms (`SLOW_TICK_LONG_MS`).
- Late when the gap is more than 40 ms (`SLOW_TICK_LATE_GAP_MS`, one missed
  slot) and the pause is more than 20 ms (`SLOW_TICK_LATE_PAUSE_MS`). The
  pause test is there because the frame straight after a long frame starts at
  once to catch up: its gap is the long frame's own time, which that frame's
  record already holds, and its pause is close to 0. A pause of more than one
  frame is time the server lost between frames, such as a host that stopped
  the process or a timer that slept too long.

Written by the server's tick (`serverInstanceTick`,
`src/server/server_lifecycle.c`) after the frame's end is measured, so the
record's own write is not in the time it reports. The frame's own entry of
the log is written during the frame, so the record lands in the next entry:
about 20 ms after the frame it is about. A reader goes by the tick field, not
by the entry. The frame that closes a recording therefore has its record in
the next recording, when one is open by then, or in no recording. Written in
every state while a round log is recording: in the lobby and the countdown
too. Not written with `-asap`, which runs the frames back-to-back with no
20 ms clock (`serverLifecycleSetSlowTickRecord`). A frame after a
single-player pause, and the first frame of a second game hosted in the same
process, have a gap and a pause of 0 (`serverLifecycleSlowTickForget`), so
the pause is not reported as a late start. The same hosts write it as `log_OverrunStats`:
WinBoloDS and a game hosted from the desktop, iOS or Android client.
WinBoloHeadless and the browser build write none. It is written to the `.wbv`
only: the spectator stream does not carry it, so the network traffic is the
same, and a live spectator's Log Viewer shows no overrun lines.

A reader takes the fields it knows and skips the rest by the framed length. A
record shorter than 34 bytes, or with version 0, is consumed and ignored. A
viewer made before this record skips it by its framed length, the same as any
other event it does not know, and a recording made before it has none.

The Log Viewer posts each record as an events panel line of its own kind,
"Server overruns" (`LV_EVK_OVERRUN`), so the events filter can hide them all,
and `Log Viewer.exe -dump` prints each one's fields as text.

### `log_Pause` and `log_Resume` payloads

A pause of the AI players or of the whole game, from the start of each pause
to its end. Built and read by `pauseRecordEncodePause`,
`pauseRecordEncodeResume`, `pauseRecordDecodePause` and
`pauseRecordDecodeResume` (`src/bolo/public/pause_record.h`).

`log_Pause`, 3 bytes:

| Bytes | Field | Notes |
|---|---|---|
| 0 | Target | `u8`, what was paused (below) |
| 1 | Who | `u8`, who paused it (below) |
| 2 | Reason | `u8`, why (below) |

`log_Resume`, 7 bytes:

| Bytes | Field | Notes |
|---|---|---|
| 0 | Target | `u8`, what was resumed |
| 1 | Who | `u8`, who ended the pause |
| 2 | Reason | `u8`, the cause that held the pause until it ended, or for a player's pause how it ended |
| 3–6 | Length | Big-endian `u32`, the wall time the pause lasted in ms, from its `log_Pause` to this record. 4294967295 is the most it holds |

Target (`SimPauseTarget`, `src/bolo/public/server_sim.h`):

| Value | Meaning |
|---|---|
| 0 | The AI players: the bots stop, the humans and the game go on |
| 1 | The whole game |

Who (`src/bolo/public/pause_state.h`):

| Value | Meaning |
|---|---|
| 0–15 | The player slot of a player who did it: in a `log_Pause`, the player who paused; in a `log_Resume`, the player who resumed |
| 254 | The server console or `-cmd-stdin` (`SIM_PAUSE_WHO_CONSOLE`) |
| 255 | Nobody: the server did it itself (`SIM_PAUSE_WHO_NONE`) |

Reason (`SimPauseReason`, `src/bolo/public/pause_state.h`):

| Value | Meaning |
|---|---|
| 1 | Manual: the server console or `-cmd-stdin`. Who is 254 |
| 2 | No human players: `-pausewhenempty` waits for one. Who is 255. A resume for this reason is a human player joining |
| 3 | A player's pause. In a `log_Pause`, who is the slot of the player who paused. In a `log_Resume`, a player's pause ended by a resume: who is the slot of the player who resumed, or 254 for the server console's `resumegame` or `-cmd-stdin`'s `resume_game`; who 255 means the game ended or left the running state during the pause, which then ended with no countdown |
| 4 | A player's pause reached its 2 minute limit. `log_Resume` only. Who is 255 |
| 5 | The player who paused left the game. `log_Resume` only. Who is 255 |
| 6 | Single player: the game client stopped its own game (the player's pause, the pause menu, Settings, a tutorial message, the save map dialog, the Steam overlay, a lost controller, the app in the background, or a hidden browser page). Target 1, who 255 |

0 is not written. A reader shows a value it does not know as a pause or a
resume with no more detail.

Written by the server (`refreshPause`, `src/server/sim/server_sim_pause.c`)
when the AI players' pause or the game pause comes on and when it goes off.
The game pause has three causes, a manual pause, a player's pause and the
wait for a human player, and is on while any of them is; a change from one
cause to another while the game stays paused writes no record. The reason of a
resume is the cause that held the pause just before it ended, named in that
order when more than one held it; for a player's pause it is how the pause
ended (3, 4 or 5). A player's pause ends with a 3 second countdown in which
the game stays paused, so its `log_Resume` is written when the countdown ends,
and its length includes the countdown. The game client writes the
single player pair (`serverSimNoteSoloFreeze`) when it stops its own server's
frames and when it starts them again; the server's pause state does not
change for it.

A paused game writes no entry, so a game pause's two records are written in
the same entry: the first entry after the resume. When a pause adds more
records than one entry holds, the rest wait in the order they were added and
are written in the entries of the first ticks after the resume, with no entry
added for them, so they play up to a few 20 ms ticks late, and no periodic
snapshot is written until they all are. A pause of the AI players
does not stop the game, so its two records are in entries apart in time, as
far apart as the pause was long. The length is wall time, measured with
`SDL_GetTicks`, not game time: a game pause stops the game clock, so the
length is the only record of how long it was. A pause does not change the
number of ticks recorded. Like any event written in a quiet stretch, though,
the records split a `LOG_NOEVENTS` run in two, and the Log Viewer spends one
20 ms playback step reading each `LOG_NOEVENTS` record, so each run they
split costs one more 20 ms step of playback. When a log closes during a
pause, the `log_Pause` is in the last entry (see "The end of a recording"),
and the file has no `log_Resume` for it.

Both are written to the `.wbv` and to the spectator stream. A reader takes
the fields it knows and skips the rest by the framed length; a record shorter
than its 3 or 7 bytes is consumed and ignored. A viewer made before these
records skips them by their framed length, the same as any other event it
does not know. The Log Viewer posts each as an events panel line of the game
kind (`LV_EVK_GAME`), and `Log Viewer.exe -dump` prints each one's fields.

### `log_PlayerAccount` payload

The account flags of the player in one seat, 2 bytes:

| Bytes | Field | Notes |
|---|---|---|
| 0 | Player | Player slot |
| 1 | Account flags | Bit 0: the server verified the player with WinBolo.net. Bit 1: their Steam account is linked. Bit 5: a bot. The other bits are 0 |

Every seated player has at least one in each recording, also when no flag is
set: it is written in the entry of the first tick after the player's
`log_PlayerJoined`, or after the log opened when they were seated already, and
again each time the flags change, in the lobby and in the round. A change after
the last tick is written as the log closes, and the flags of a player who
leaves are written before their `log_PlayerLeaving`. A join or a quit starts
the seat again, so the next player there has a record of their own.

The flags in `log_PlayerJoined` are the ones the seat had when the player took
it. WinBolo.net's answer comes later, so a clear bit 0 there does not say that
the player was not signed in; this record does. The flags are also taken away
when the server goes back to the lobby and given again once the player is
verified for the next game, so a lobby's recording can hold a 0 and then a 1
for a player who was signed in all along.

A recording with no `log_PlayerAccount` was made by a version that did not
write them. It is the same log version, and a reader that predates this record
skips it by its framed length, the same as any other event it does not know.

## Snapshot body

A `LOG_EVENT_SNAPSHOT` captures the full world state, used both for the
initial frame and for periodic resyncs:

| Field | Size | Notes |
|---|---|---|
| Start delay | 4 | Big-endian int32, 20 ms frames (50 a second) until game start |
| Game length | 4 | Big-endian int32, 20 ms frames (50 a second) the round has left; -1 for no time limit |
| Pills block | 1 + N | Length byte + pillbox network data |
| Bases block | 1 + N | Length byte + base network data |
| Starts block | 1 + N | Length byte + start-square network data |
| Map runs | variable | RLE terrain (below) |
| Player blocks | 16 × (1 + N) | One length-prefixed block per tank slot (`MAX_TANKS = 16`) |

### Map run-length encoding

The map is stored as a series of runs, terminated by a sentinel:

```
run:        [datalen:u8][y:u8][startx:u8][endx:u8][data: datalen-4 bytes]
terminator: [4][255][255][255]
```

`datalen` includes the 4-byte header. `y` is the row, `startx`..`endx` is the
half-open column range, and `data` holds packed terrain — one tile per nibble,
two tiles per byte. Decoded in `src/logviewer/bolo_map.c` (`lv_mapReadRuns`).

### Player block

Each block is `[dataLen:u8][payload:dataLen bytes]`. A block whose `dataLen` is
2 is a "slot not in use" stub — player number and a zero in-use byte, nothing
else. A slot in use carries:

| Bytes | Field | Notes |
|---|---|---|
| 0 | Player | Player slot |
| 1 | In use | 1 |
| 2–3 | Tank map x, y | |
| 4 | Tank pixel x/y | One per nibble |
| 5 | Tank frame | |
| 6 | On boat | |
| 7–8 | Man map x, y | (0,0) means the man is aboard |
| 9 | Man pixel x/y | One per nibble |
| 10 | Man frame | |
| 11… | Player name | Pascal form |
| … | Location | Pascal form |
| … | Alliances | `[count][count player slots]` |
| … | Tank stocks | Four bytes: shells, mines, armour, trees |

The four stock bytes are optional: `dataLen` delimits the block, so a reader
that runs out of block at the end of the alliance list is reading a recording
written before the stocks were carried and has no stock values for that tank —
which is what every recording made before this looks like. A reader must treat
their absence as "not present" rather than as a malformed block, and a slot with
no stocks reads as zero rather than as a guess.

## Versions

| Version | Notes |
|---|---|
| V0 (`0`) | Player-join events carry raw IP octets. Body XOR-encrypted. |
| V1 (`1`) | Join events carry country code + account flags (WBN / Steam / bot) instead of IP. Body XOR-encrypted. |
| V2 (`2`) | Plaintext; events gain the `[type][u16 len][payload]` framing. Payload shapes unchanged from V1. |
| V3 (`3`, current) | `log_PillSetHealth` carries the pillbox index and its armour in a byte each, where V2 and earlier packed the pair into one byte's nibbles. Every other payload, and the framing, unchanged from V2. |

V3 exists because that one record changed shape without changing its name: a
reader that takes two bytes from a V2 file reads the next event's type code as
the armour and loses the stream from there, and nothing in a V2 file says which
shape it holds. So the version byte says it instead, and a reader sizes the
record by the version the file states rather than by the writer it was built
alongside. The widening it follows is the pillbox armour's own: armour moved out
of a shared nibble and can now hold more than 15.

In V0/V1 the event stream is XOR-encrypted: the key starts at
`gmeCreateTime & 0xFF` and, after each event block, advances to the type code of
the last event processed. Snapshot opcodes and bodies are never XOR'd. V2 and V3
use no encryption (`blockKey = 0`). The Log Viewer reads all four versions.

## Playback sequence

1. Open the ZIP, locate `log.dat`, begin DEFLATE decompression.
2. Read and verify the `WBOLOMOV` magic, then the version byte.
3. Read the header fields; seed the XOR key (0 for V2 and V3).
4. Read the first `LOG_EVENT_SNAPSHOT` and reconstruct the initial world.
5. Loop on opcodes — `LOG_QUIT` stops; `LOG_NOEVENTS` / `LOG_NOEVENTS_LONG`
   advance ticks; `LOG_EVENT` / `LOG_EVENT_LONG` parse and apply events;
   `LOG_EVENT_SNAPSHOT` reloads the world.
