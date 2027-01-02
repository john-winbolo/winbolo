# Recording summary format (wbvsummary)

`wbvsummary` (src/tools/wbvsummary, src/logviewer/lv_summary.c) reads one
`.wbv` recording and writes two JSON documents: `summary.json` and
`tracks.json`. This file is their contract. [TOOLS.md](TOOLS.md#wbvsummary)
covers the command line and the build.

Both documents are format **1** (`wbvsummary --format-version`). A change that
is not purely additive raises the number.

## Rules common to both

- UTF-8 JSON, keys in the order listed here. Compact (one line) by default,
  indented with `--pretty`. Each document ends with a newline.
- Deterministic: the same input and the same build give the same bytes. No
  time of the run, host, path or anything else from the machine.
- Integers only.
- Every time (`*_ms`) is playback milliseconds from the start of the file, the
  number the log viewer's scrubber shows, and a multiple of 20. Durations
  (`play_ms`, `paused_ms`, ...) are multiples of 20 too.
- Positions are map squares 0 to 255, x then y.
- A player is named by `pid`, the index of an entry in its round's `players`
  list. One entry is one stay by one player in one seat. A seat taken by
  someone with another name is a new entry; a player who leaves and comes
  back to the same seat under the same name keeps its entry (a `rejoin`
  event, and `left_ms` is the last leave). Statistics and events go to the
  entry in that seat at that moment.
- `-1` as an owner or actor is neutral or nobody. `null` is "the recording
  cannot say".
- Names are written as recorded, made valid UTF-8 (an invalid sequence
  becomes U+FFFD) with control characters (C0, DEL, C1) dropped. No word
  filter.

Neither document ever holds an IP address or part of one, a country code,
chat or server text, scenario announcements, spectator names, the server's
address or port, or the input's path. `tracks.json` holds no names or text
at all.

## summary.json

| Field | Type | Meaning |
|---|---|---|
| `format` | int | 1 |
| `tool` | object | `name` ("wbvsummary"), `version`, `git` (short commit) |
| `source` | object | below |
| `decode` | object | below |
| `settings` | object | below |
| `log` | object | `total_ms` (the log's length), `main_round` (index into `rounds` of the round with the most `play_ms`, the first of equals; null with no rounds) |
| `rounds` | list | one object per round, in file order; empty for a file that is only a lobby |

`source`: `log_version` (0 to 3), `game_version` ("2.2.2": the header's
version bytes), `wbn_key` (the header's WinBolo.net key when it is 32
lower-case hex characters, else ""), `created_unix` (the header's game create
time), `inflated_bytes` (the size of `log.dat` inflated), `attribution` (null,
or `{"version":N,"truncated":bool}` when `attribution.trk` was read),
`scripts` (bool: `scripts.json` was read).

`decode`: `status` ("ok" when the log was read to its `LOG_QUIT`, or holds
one but is too long to play to it (`time_capped`); "truncated" when it ended
early or went bad; everything up to that point is reported),
`stopped_ms` (where a truncated log stopped, else null), `warnings` (list of
the codes below, in this order).

| Warning | Meaning |
|---|---|
| `no_attribution` | the zip has no `attribution.trk`: every "track" field is null |
| `attribution_unsupported` | the zip has one but it could not be read (bad, oversized or an unknown version): treated as absent |
| `attribution_truncated` | the track says it stopped recording at its size cap |
| `attribution_empty` | the track holds no records: it is not used, and every "track" field is null |
| `attribution_unmatched` | the track has records but no round to go with: the log went back to the lobby before it ended (see "The track's round"); every "track" field is null |
| `clock_approx` | the track's ticks were put on the playback clock by the fallback (see `time.clock`) |
| `events_capped` | a round had more events than it lists (see "Size"); `events_truncated` says which |
| `ownership_capped` | a pillbox or base had more ownership changes than its list holds (see "Size") |
| `held_capped` | a `held` series had more rows than it lists (see "Size") |
| `kills_of_capped` | the players' `kills_of` lists had more than 20,000 entries between them; the rest are not listed |
| `terrain_capped` | `tracks.json` reached 50,000 map changes, or an older log's map had to be compared whole more than 1,000 times |
| `players_capped` | more than 1,024 stays in the file; later ones are not listed |
| `rounds_capped` | more than 64 rounds in the file; later ones are not listed |
| `time_capped` | the log is longer than the decoder plays (1,000 hours); nothing after that is reported |

`settings`, from the header and the last `log_GameSettings` before the main
round started (else the last in the file): `game_type` ("open",
"tournament", "strict", "scripted"), `hidden_mines` (bool), `ai` ("none",
"yes", "advantage", "full"), `password` (bool), `max_players` (int),
`time_limit_min` (int, or null when there is no limit or the recording has no
settings record), `ranked` (bool, or null without a settings record),
`scenario` (the scenario's file name from `scripts.json`, or null).

### A round

| Field | Type | Meaning |
|---|---|---|
| `n` | int | 1 for the first |
| `map` | object | `name` (the last `log_MapName` before the round, else the header's), `pills`, `bases`, `starts` (on the map at the round's start), `bounds` (`[x0, y0, x1, y1]`, the smallest box holding every square that is not deep sea and every pillbox not in a tank, base and start, as the viewer's first view finds it; null for an empty map), `canon_hash` (below) |
| `time` | object | below |
| `result` | object | `reason`, `winner_team` (int or null), `decided_ms` (int or null); see "The result" |
| `teams` | list | by team number: `team`, `players` (pids, ascending), `result` ("win", "loss", or null for every team when there is no winner), `pills_end`, `bases_end` (held by the team's members at the round's end: pillboxes on the map with armour, bases) |
| `players` | list | ordered by `joined_ms`, then seat; below |
| `ownership` | object | below |
| `held` | object | below |
| `events` | list | oldest first; below |
| `events_truncated` | bool | |
| `awards` | list | below; empty without a track |
| `highlights` | list | below; empty without a track |

A round starts at the first 20 ms step outside the lobby that holds the
round's world: the game start the log gives, or after a `log_LobbyExit` the
first snapshot after it. It ends at the step before a `log_LobbyEnter`,
before the server's tick goes back (a new round on a server that writes no
lobby records), or at the end of the log.

`time`: `start_ms`, `end_ms` (the round's span), `first_join_ms` and
`last_leave_ms` (the first and last moment any player, human or bot, was in
the round, or null), `play_ms` (time with at least one human player present
and the game not paused), `empty_ms` (time with no human present),
`paused_ms` (the whole game paused: the length each `log_Resume` gives, to
the nearest 20 ms, or the playback time between the pause and its resume if
that is longer; a paused server writes no entries, so a pause usually takes
no playback time at all), `clock` ("server_tick" when the recording's
`log_ServerTick` records put the track's ticks on the playback clock exactly,
"calibrated" when they are fitted through the first and last base captures
as the viewer does, "approx" for the fallback of 10 ms a tick from the game
start; for a round the track does not cover, "server_tick" or "approx" by
whether the recording has server ticks).

Team numbers are 1 to 16: one more than the colour of the player's alliance
group, which allies share. A player in no alliance is a team of one. A lobby
team is an alliance in game, so it comes out as one team number too.

### A player

| Field | Type | Meaning |
|---|---|---|
| `pid` | int | its index |
| `slot` | int | seat, 0 to 15 |
| `name` | string | the last name used in the stay |
| `bot` | bool | bit 5 of the seat's `log_PlayerAccount` records; in a recording without them the join record's bot flag, which a game that starts from a lobby loses, so a bot there reads as false |
| `account` | bool or null | signed in to WinBolo.net, from the `log_PlayerAccount` records of the player's stay in the seat, which starts at their join, in the round or in the lobby before it. True when one of them had bit 0 set, false when none had, and false for a bot. Null when the stay has no such record, as in every recording made before the record was added. There, a join record that has bit 0 set still gives true in a game of version 2.0.0 or later; one without it gives null, as the join is written before the check is done. A player who left and came back to the same seat is one entry: true when every stay is true, false when one is false |
| `joined_ms` | int | |
| `left_ms` | int or null | null when present at the round's end |
| `present_ms` | int | time in the round |
| `team` | int | team at the end of the stay |
| `stats` | object | below |

`stats`, every value an int or null. "Track" means from `attribution.trk`,
null without one.

| Field | Meaning | From |
|---|---|---|
| `kills` | tanks this player shot | track kill records (shell deaths with another tank as killer); else the recording's kill records |
| `deaths` | own tank lost | the same |
| `deaths_tank` ... `deaths_other` | deaths by cause | track; the mapping is below |
| `suicides` | own shell | track |
| `builders_lost` | own builder killed | `log_LostMan` (version 2 on), the builder's state (earlier) |
| `builder_kills` | other players' builders killed | track |
| `pill_captures`, `base_captures` | taken while neutral | ownership changes |
| `pill_steals`, `base_steals` | taken from a player on another team | ownership changes |
| `ally_captures` | taken from an ally | track |
| `pills_placed` | pillboxes put down from the tank | the pillbox leaving the tank |
| `pills_destroyed` | pillboxes shot to no armour | track |
| `pill_pickups` | pillboxes taken into the tank | the pillbox entering the tank |
| `trees_farmed`, `trees_wasted`, `mines_laid`, `shells_fired` | | track |
| `shell_hits` | damage records with source shell | track |
| `damage_tanks`, `damage_pills`, `damage_bases`, `damage_taken` | armour removed | track |
| `most_pills_dropped` | the most pillboxes dropped in one death | track |
| `distance` | map squares driven: world-unit distance between the tank's positions at successive steps, divided by 256, rounded down; a step of more than 8 squares (a respawn) is not counted | positions |
| `alive_ms` | time with a tank on the map | positions |
| `idle_ms` | time alive on one square, counted only in stretches of 30,000 ms or more | positions |
| `pills_end`, `bases_end` | held at the end of the stay (pillboxes on the map with armour) | ownership |
| `kills_of` | `[[victim_pid, count], ...]` by victim pid, no zero counts | track |

Death causes, from the track kill record's `deathCause` and killer:

| `deathCause` | Killer | Cause |
|---|---|---|
| `LAST_DEATH_BY_SHELL` (2) | another tank | `tank` |
| `LAST_DEATH_BY_SHELL` (2) | neutral (a pillbox's shell) | `pillbox` |
| `LAST_DEATH_BY_SHELL` (2) | the victim itself | `other` (and a suicide) |
| `LAST_DEATH_BY_MINES` (0) | | `mine` |
| `LAST_DEATH_BY_DEEPSEA` (1) | | `drown` |
| `LAST_DEATH_BY_SCRIPT` (3), anything else | | `other` |

### ownership

`pills`: by index, each `{"i", "x", "y", "changes": [[ms, owner_pid, state,
x, y], ...]}`, where `x`, `y` are where it first was and state is 0 on the
map, 1 carried in a tank, 2 on the map with no armour. The first change is
at `time.start_ms`, or when the pillbox first appears; then one each time the
owner, state or square changes. A pillbox a scenario takes off the map gets
`[ms, -1, 2, x, y]`. `bases`: the same with `[ms, owner_pid]`. Each list holds
its first changes, up to the limits under "Size".

### held

`teams`: the columns, team numbers ascending (every team in the round and any
that held something). `pills`, `bases`: `[ms, n_for_teams[0], ...,
n_neutral]` rows: one at `time.start_ms`, one each time a count changes, one
at `time.end_ms`. A carried pillbox and one with no armour count for nobody;
an owner's team is its team at that moment. A series longer than the limit
under "Size" is listed as rows spread evenly from its first to its last.

### events

Each has `ms` and `type`, then:

| `type` | Fields |
|---|---|
| `round_start`, `round_end` | |
| `join`, `rejoin`, `leave` | `a` |
| `team` | `a`, `team` |
| `kill` | `a` (killer pid or -1), `b` (victim pid), `x`, `y`, `cause` (as above, or null without a track), `carried` (pillboxes dropped, or null) |
| `builder_lost` | `a` (the builder's owner), `b` (killer pid or -1), `x`, `y` |
| `pill_capture`, `base_capture` | `a`, `i`, `x`, `y`, `from` (previous owner pid or -1), `class` ("neutral", "enemy", "ally") |
| `pill_pickup`, `pill_place` | `a`, `i`, `x`, `y` |
| `pill_destroyed` | `a` (pid from the track, or -1), `i`, `x`, `y` |
| `vote` | `kind` ("surrender", "lobby"), `a` (who started it, or -1), `passed` (bool); one event, at the vote's end |
| `pause`, `resume` | `a` (pid, or -1 for the console or nobody); the whole game only |

Events at the same `ms` come in this order: joins and team changes, kills,
builders, pauses, votes, pillboxes, bases, leaves. An ownership change a
record marks as a migration (an alliance merging, a player leaving) is not a
capture, and neither is two or more bases going to one owner in one step
(the game-over handover). With more events than `--max-events`, every
`round_start`, `round_end`, `join`, `rejoin`, `leave`, `team` and capture is
kept and the rest are thinned evenly.

### awards and highlights

`awards`, from `computeAwards` with bots included, in its order: `id`,
`pid` (the stay in the winning seat at the round's end), `subject_pid`
(Nemesis's victim, else null), `value`, `ratio` (true for `best_kd`,
`sharpshooter` and `survivor`, whose value is times 100). Award ids:
`most_kills`, `most_deaths`, `best_kd`, `most_base_captures`,
`most_pill_captures`, `nemesis`, `demolition`, `sharpshooter`, `warmonger`,
`survivor`, `engineer`, `sapper`, `fish_food`, `lgm_hunter`,
`cannon_fodder`, `lumberjack`, `wasteful`, `biggest_fumble`. Awards are
worked out per seat, so an award whose seat (or Nemesis's victim's seat) had
more than one player in the round is left out, and so is its `award`
highlight.

`highlights`, from `computeHighlights`, at most 12, in its order: `type`,
`start_ms`, `duration_ms`, `x`, `y`, `a`, `b` (pid or null), `award` (award
id for an `award` highlight, else null), `value`. Types: `award`,
`cluster_wipe`, `objective_steal`, `multi_lgm`, `fumble`, `rare_death`,
`pickup_spree`, `multi_capture`, `action_density`, `revenge`,
`breakthrough`, `turning_point` (`multi_capture` and `revenge` are never
produced today).

Both are for the round the track belongs to only; other rounds have empty
lists, and their track fields are null.

### The track's round

The server starts `attribution.trk` again at each round start, so the track
is the last round's, and only if that round was still going when the log
ended. A server writes one round to a file (a lobby and the round after it),
so this is the round there is. In a file that went back to the lobby before
it ended, the track is not used (`attribution_unmatched`). Each record goes to
the stay in its seat at its time: a player who left and came back has a stay
for each time, so what someone else did in the seat in between is theirs.

### The result

In order:

1. A surrender vote passed: `surrender`; the team that gave up is the vote's
   own team (the server's team number, which a vote started by the server or
   a script has too), as the team of the players on that server team, else
   the team of the player who started it; `winner_team` is the other team
   when exactly two teams were present at that moment, else null;
   `decided_ms` the vote's end.
2. One team holds every base on the map, at least two teams took part, and it
   stayed so to the round's end: `all_bases`, that team, `decided_ms` the
   step it became so (the game-over handover, when that is how).
3. The settings have a time limit and the round lasted it, from 2 s short of
   it to 30 s past it (a round that ran on longer, such as a server left
   running after the game ended, was not ended by it): `time_limit`, no
   winner, `decided_ms` the start plus the limit (the end, if that is
   sooner).
4. A scenario wrote team scores (`log_ScnScore`): `scenario`; `winner_team`
   is the top team when there is exactly one. The scores are by the server's
   team number (`log_TeamSet`), so the winner is the team of the players on
   that server team: those present at the end, else any the round had. Null
   when there are none or they are on more than one team.
5. Otherwise `none`.

The recording holds no record of the result itself.

### Size

`summary.json` stays under 8 MB with the default `--max-events`, whatever
the recording holds, by these limits on what it lists:

| | Main round | Every other round |
|---|---|---|
| `events` | `--max-events` (20,000) | 32, or `--max-events` if lower |
| `ownership` changes | 10,000 among all its pillboxes and bases, the same number each | 8 for each pillbox and base |
| `held` rows | 2,000 in each series | 32 in each series |
| `kills_of` entries | 20,000 among all its players | the same, for the track's round |

The track's round is the last round, and the main round is the one with the
most `play_ms`. A server writes one round to a file, so they are the same
round there. In a file put together by hand they can differ: the track's
round then has its track statistics, awards and highlights but is listed to
the "every other round" limits.

Before that, what is held while the log plays is limited over the whole
file: 1,000,000 events, 1,000,000 ownership changes (20,000 for one pillbox
or base) and 200,000 held rows (50,000 in one series). Players are limited to
1,024 and rounds to 64, as above.

### canon_hash

Lower-case hex SHA-256 of: the 65,536 terrain bytes row by row (y outer, x
inner), mined terrain as its unmined kind and boats as river; 0xFF; each
pillbox's x and y sorted by (y, x); 0xFF; each base's x and y sorted the same
way; 0xFF; each start's the same. For a round it is the map at
`time.start_ms` with every pillbox, base and start on it.

`wbvsummary --map <file.map>` writes one object to stdout: `format` (1),
`name` (always null: a map file holds no name), `pills`, `bases`, `starts`,
`bounds` and `canon_hash`, all as in a round's `map`, for the map as the
game holds it once loaded: moved to the middle (`mapCenter`), items in the mined border
removed, road under each base, the ground under each pillbox made passable
and unmined. So it equals the `canon_hash` of a round started from that
file. A file the game would refuse (a bad header, a count over 16, a run
that does not end on its last square) is refused (exit 2).

## tracks.json

Written for the main round only, unless `--no-tracks`, no `--out-dir`, or no
rounds.

| Field | Type | Meaning |
|---|---|---|
| `format` | int | 1 |
| `wbn_key` | string | as in the summary |
| `round` | int | the round's `n` |
| `start_ms` | int | the time of sample 0: `time.first_join_ms`, or `start_ms` when null |
| `sample_ms` | int | 1000, doubled until `samples` is at most 7,200 |
| `samples` | int | samples up to `time.last_leave_ms` |
| `map` | object | `bmap_b64`: the round's opening map as a version 1 `BMAPBOLO` file with every pillbox and base neutral, standard padded base64; `bounds`: as in the summary |
| `tanks` | list | by pid: `{"pid", "xy_b64"}`, `samples` pairs of bytes (map x, map y) at each sample time; 0, 0 when not present or with no tank on the map |
| `terrain` | list | `[ms, x, y, terrain]` for each map change from `start_ms` to `time.last_leave_ms`, oldest first, at most 50,000 |
| `terrain_truncated` | bool | |
