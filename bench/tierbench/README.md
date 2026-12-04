# Tier bench (8v8 and 4v4)

## Start here (agent: read this first)

The current job is rounds 5 and 6: `place_r=2` on DH-Oil Rig, 400 games
at 4v4 and 400 games at 8v8. Do one of these, then stop reading:

- This machine has run the bench before (`bench/tierbench/results/` has
  games, or a runner is running): do the prompt in "Round 5-6 (Dec 4)"
  below.
- This machine has never run the bench: do the prompt in "Quick start"
  below. It builds the server and runs the round 5-6 jobs.

The machine number `<N>` is in the user's message. If it is not, ask for it.
The other sections are for reference only. Do not run old rounds.

## Quick start: one prompt for Claude Code

You do not need to read the rest of this file. On each machine, open Claude
Code (or another coding agent) in the root of this repository and paste the
prompt below. Change `<N>` to the machine number first: 1, 2, 3 or 4. Give each
machine a different number.

```
Run the 8v8 bot bench on this machine as machine <N> of 4. Do all of these
steps in order without stopping to ask me, except before you install a
package (then show me the command and wait for my yes).

1. Check out git branch jm-8v8-tierbench and pull it.
2. Build the WinBoloDS target in Release exactly as
   bench/tierbench/README.md says under "Build" (Linux or Windows
   commands, whichever this machine is). Check that
   Brains/GoalHunter/init.lua is next to the WinBoloDS binary.
3. From bench/tierbench, run one timing game in the background:
   python run_bench.py --one oil8_r07_g101 --out results_test
   Wait for it to end. Note its minutes and the "total overruns" figure in
   results_test/oil8_r07_g101/stdout.txt.
4. Pick the slot count: start from the README's "How many slots" table.
   Use fewer if the timing game's overruns were above 0.5%. Use one more
   only if overruns were near 0% and the CPU was less than 60% busy.
5. Start the full bench so it keeps running after this session ends.
   Linux: nohup ./run_bench.sh <slots> <N> > runner.out 2>&1 &
   Windows: start "bench" run_bench.cmd <slots> <N>
6. Wait 15 minutes. Read the overrun figure of the running games. If it is
   above 0.5%, stop the runner (Linux: kill <pid of run_bench.py>;
   Windows: one Ctrl-C in its window), wait for it to end, and start it
   again with one slot less. Games that are done are kept.
7. Tell me: the build path, the timing game minutes and overruns, the slot
   count, the estimated time for all of this machine's games, and how to stop and
   restart the bench.
```

After every finished game, the runner updates
`bench/tierbench/results_machine<N>.zip`. It holds every game done so far,
so you can send it to Andrew at any time, while the bench keeps running.
Send it again later for more games; the new zip replaces the old one.

To check progress later, ask Claude Code: "In bench/tierbench, read
results/runner_machine<N>.log and tell me games done, games left and time left."

To stop the bench, stop the runner as in step 6. To continue later, run the
step 5 command again; it skips games that are done.

## Round 5-6 (Dec 4): one prompt per machine

Goal: in 2v2 games on DH Oil Rig Corners, `place_r=2` (row 07) won
240-157-3 (60%, p about 0.00003). Rounds 5 and 6 check if this win carries
over to 4v4 and 8v8 games. If it does, Andrew will trust that other knobs
that win in 2v2 also win in bigger games.

`place_r` is the search radius for the place where a bot puts a pillbox.
Tier 10 uses 12 tiles. `place_r=2` uses 2 tiles.

- Round 5: 4v4 (8 bots), on `DH-Oil Rig.map`, games 101-500 (400 games).
  Job names start with `oil4_` (for example `oil4_r07_g101`).
- Round 6: 8v8 (16 bots), on `DH-Oil Rig.map`, games 101-500 (400 games).
  Job names start with `oil8_` (for example `oil8_r07_g101`).

That is 800 games. All games use row 07. There are no control games. Odd
games change team 2. Even games change team 1. The map, the change and the
game settings are the same as round 3 (`-teamsides`, `-quitonwin`, cap
480,000 ticks = 80 min of game time). Only the team size changes.

The 4v4 and 8v8 jobs alternate in the list: 2 games of 4v4, then 2 games
of 8v8. If the bench stops early, it has about the same number of games of
each size.

Rounds 3 and 4 are no longer in the list. Their finished games stay in
`results/`.

Each machine has 200 jobs: 100 of 4v4 and 100 of 8v8. A 4v4 game has 8
bots, so it uses less CPU than an 8v8 game. Do not change the slot count.

Paste this on each machine, with the same `<N>` it had before:

```
Run rounds 5 and 6 of the bot bench on this machine (machine <N> of 4).
Do all steps without asking me.
1. Do not stop the bench runner if it is running. Do not stop a game.
   Run git pull on branch jm-8v8-tierbench. The running runner keeps its
   old job list. It does not see the new one.
2. Wait until the running runner ends by itself. Check
   results/runner_machine<N>.log for the line "all slots done". If no
   runner is running, go to step 3.
3. Do not rebuild if only files in bench/tierbench changed. If git says
   files under src/ changed, rebuild as bench/tierbench/README.md says
   under "Build".
4. In bench/tierbench, start the bench with the same slot count as before
   and the same machine number <N>. It must keep running after this
   session ends.
   Linux: nohup ./run_bench.sh <slots> <N> > runner.out 2>&1 &
   Windows: start "bench" run_bench.cmd <slots> <N>
5. Wait 2 minutes. Read results/runner_machine<N>.log. Check that the
   last start line says "machine <N> of 4" and 200 jobs. Check that the
   new games are "start oil4_..." and "start oil8_..." lines.
6. When the first oil4 game ends, check its "end" line. It must not say
   "WARNING: override seen on". An oil4 game needs the change on 4 bots.
   An oil8 game needs it on 8 bots.
7. Let the bench run until all 200 jobs on this machine are done. The log
   then says "all games done".
8. Run: python summary.py results
   (On Windows, use py -3 if python is not found.)
9. Tell me, for 4v4 and for 8v8 (rows "oil 4v4 07" and "oil 8v8 07" of
   the "By round and size" table):
   - W-L-T of the changed team,
   - win % of the changed team,
   - the side split: W-L-T of the changed team when it is team 1
     (chg=t1) and when it is team 2 (chg=t2).
   Also send results_machine<N>.zip to Andrew.
The round 1 to 4 results stay in results/. Do not delete them.
```

## Round 4 (Dec 3): one prompt per machine

Round 4 tests one change: `place_r=2`. This is the search radius for the
place where a bot puts a pillbox. Tier 10 uses 12 tiles. `place_r=2` uses
2 tiles. In 2v2 games on Oil Rig, `place_r=2` won 59% of its games
(p 0.001). Round 4 checks if this win is also true in 8v8 games.

Round 4 uses a new map: `Chew Toy 96.map` (in `data/maps`). It has 16
starts, 4 in each corner. The runner uses `-teamsides`, so team 1 starts
on the top 8 starts and team 2 starts on the bottom 8 starts. Round 4
plays 450 games:

- Row 07 (`place_r=2`): games 101-500, 400 games.
- Row 00 (control, no change): games 101-150, 50 games.

As in round 3, 2 control games come after every 16 row 07 games. Odd
games change team 2 (bottom). Even games change team 1 (top). Each
machine gets the same number of odd and even games. The control games
also show if the top or the bottom side wins more with no change.

Round 3 is not finished. The round 3 jobs stay in the list, before the
round 4 jobs. After the restart, each machine first plays its round 3
games that are not started. Then it plays its round 4 games. Round 4 job
names start with `c96_` (for example `c96_r07_g101`). Round 3 job names
start with `oil_`.

The game cap does not change: 480,000 ticks (80 min of game time). A game
ends sooner when one team holds all 16 bases (`-quitonwin`).

Each machine now has 224 jobs in all (machine 1 has 228): 112 round 3
jobs and 112 round 4 jobs (machine 1: 114 and 114).

Paste this on each machine, with the same `<N>` it had before:

```
Update the 8v8 bot bench on this machine (machine <N> of 4) to round 4
and leave it running. Do all steps without asking me.
1. In bench/tierbench, stop the bench runner if it is running.
   Linux: kill <pid of run_bench.py>, one time only.
   Windows: push Ctrl-C one time in its window.
   Wait until the runner and all its WinBoloDS games have ended.
   The games that were running go back in the queue. Finished games stay.
2. Run git pull on branch jm-8v8-tierbench. Do not rebuild if only files
   in bench/tierbench changed. If git says files under src/ changed,
   rebuild as bench/tierbench/README.md says under "Build". Check that
   data/maps/Chew Toy 96.map is there.
3. Start the bench again with the same slot count as before and the same
   machine number <N>. It must keep running after this session ends.
   Linux: nohup ./run_bench.sh <slots> <N> > runner.out 2>&1 &
   Windows: start "bench" run_bench.cmd <slots> <N>
4. Wait 2 minutes. Read results/runner_machine<N>.log. Check that the
   last start line says "machine <N> of 4" and 224 jobs (machine 1 has
   228). Check that games started. If round 3 games are left on this
   machine, the new start lines must be "start oil_..." lines. No
   "start c96_..." line may come before the last oil game starts.
5. Tell me: the oil games left and the c96 games left for this machine,
   and the estimated time left. For the time, use the minutes per game
   of the last finished games in the log and divide by the slot count.
   Each "end" line shows the end tick and game minutes, for example
   "tick=201999 (34 min)". Chew Toy 96 games can be longer or shorter
   than Oil Rig games. Check the time again after the first c96 games end.
The round 1, 2 and 3 results stay in results/. Do not delete them.
results_machine<N>.zip also holds the round 4 games; send it any time.
```

## Round 3 (Dec 3): one prompt per machine

Round 3 is one focused test. In rounds 1 and 2, row 08 (`tank_step=45`) won
only about 36% of its games on DH-Oil Rig (5-9). That is too few games to be
sure. Round 3 checks if this loss is real. It plays 450 games, all on
`DH-Oil Rig.map`:

- Row 08 (`tank_step=45`): games 101-500, 400 games.
- Row 00 (control, no change): games 101-150, 50 games.

The control games are spread through the list: 2 control games after every
16 row 08 games. If you stop early, you still have control games.

Odd games change team 2 (players 8-15). Even games change team 1 (players
0-7). Each machine gets the same number of odd and even games, so each
machine tests the change on both teams.

Each game now ends when one team holds all 16 bases (`-quitonwin`). If no
team does that, the game stops at the cap of 480,000 ticks (80 min of game
time). Before, every game ran to 240,000 ticks (40 min).

The results of rounds 1 and 2 stay in `results/`. The runner keeps them.
`results_machine<N>.zip` keeps the old games and adds the round 3 games.

Paste this on each machine, with the same `<N>` it had before:

```
Update the 8v8 bot bench on this machine (machine <N> of 4) to round 3
and leave it running. Do all steps without asking me.
1. In bench/tierbench, stop the bench runner if it is running.
   Linux: kill <pid of run_bench.py>, one time only.
   Windows: push Ctrl-C one time in its window.
   Wait until the runner and all its WinBoloDS games have ended.
2. Run git pull on branch jm-8v8-tierbench. Do not rebuild if only files
   in bench/tierbench changed. The -quitonwin flag is already in the
   WinBoloDS you built. If git says files under src/ changed, rebuild as
   bench/tierbench/README.md says under "Build".
3. Start the bench again with the same slot count as before and the same
   machine number <N>. It must keep running after this session ends.
   Linux: nohup ./run_bench.sh <slots> <N> > runner.out 2>&1 &
   Windows: start "bench" run_bench.cmd <slots> <N>
4. Wait 2 minutes. Read results/runner_machine<N>.log. Check that the
   last start line says "machine <N> of 4" and about 112 jobs (machine 1
   has 114). Check that games started ("start oil_r08_g..." lines).
5. Tell me: the games left for this machine, and the estimated time left.
   For the time, use the minutes per game of the last finished games in
   the log and divide by the slot count. Note: round 3 games can be
   longer than before (cap 80 min of game time, not 40 min), but many
   end early when one team holds all bases. Each "end" line in the log
   shows the end tick and game minutes, for example
   "tick=201999 (34 min)".
The round 1 and 2 results stay in results/. Do not delete them.
results_machine<N>.zip now also holds the round 3 games; send it any time.
```

## Round 2 (Dec 3): one prompt per machine

Round 2 drops the rows that lost or made no difference (01 dij, 06 wsim,
09 dbl, 10 pt2_eval) and plays games 11-20 of the other 9 rows. Games
already done are kept and not played again. Paste this on each machine,
with the same `<N>` it had before:

```
Update the 8v8 bot bench on this machine (machine <N> of 4) to round 2
and leave it running. Do all steps without asking me.
1. In bench/tierbench, stop the running bench runner if there is one
   (Linux: kill <pid of run_bench.py>, one time; Windows: one Ctrl-C in its
   window) and wait until it and all its WinBoloDS games have ended.
2. git pull on branch jm-8v8-tierbench. No rebuild is needed (only the
   bench scripts changed); if git says WinBoloDS sources changed, rebuild
   as the README says under "Build".
3. Start the bench again with the same slot count as before, so it keeps
   running after this session ends:
   Linux: nohup ./run_bench.sh <slots> <N> > runner.out 2>&1 &
   Windows: start "bench" run_bench.cmd <slots> <N>
4. Wait 2 minutes. Check that results/runner_machine<N>.log shows
   "machine <N> of 4" with the new job count and that games started.
   Tell me the games left for this machine and the time left at the
   last minutes-per-game rate.
```

As before, `results_machine<N>.zip` updates after every game; send it any
time.

---

This bench tests the GoalHunter bot tier levers, one at a time. The text
below describes rounds 1 and 2. For the current rounds (5 and 6), see
"Round 5-6" above. Rounds 3 and 4 are no longer in the list.

Each game has 16 bots in two teams of 8 (players 0-7 are team 1, players 8-15
are team 2). All bots play at tier 10. In a game with a change, one team gets
one field of its tier row changed (`cfg=BENCH_ROW_OVERRIDE`). Odd games
change team 2. Even games change team 1. This puts the change on each start
side equally.

- 13 rows: row 00 is the control (no change), rows 01-12 each change one lever.
- 10 games for each row on each map.
- 3 maps: `DH-Oil Rig.map`, `Bob's Country Bunker rev. 1.1.map`,
  `Chew Toy 3.map` (all in `data/maps`).
- Round 1: 13 x 10 x 3 = 390 games. Round 2 added games 11-20 of 9 rows.

| row | change |
|-----|--------|
| 00 | control (no change) |
| 01 | dij_short=400:dij_long=25 |
| 02 | scan_step=45 |
| 03 | pp_spread=50 |
| 04 | ttl_mult=4 |
| 05 | eval_iv=5 |
| 06 | wsim=false |
| 07 | place_r=2 |
| 08 | tank_step=45 |
| 09 | dbl_spread=25:dbl_split=50 |
| 10 | pt2_eval=old |
| 11 | pt2_angle_step=2 |
| 12 | capture_route=off |

jobs.txt has 800 jobs, all on DH-Oil Rig, all row 07 (`place_r=2`), no
control games. Rounds 5 and 6 have 400 jobs each, in turn (2 jobs of
round 5, then 2 jobs of round 6). Round 5 is 4v4 (job names `oil4_...`,
idx 3000-3399). Round 6 is 8v8 (`oil8_...`, idx 4000-4399). A machine
plays its jobs in the order of jobs.txt. Four machines share them.
Machine M plays the jobs whose (index // 2) mod 4 is M-1. Each pair of
jobs is one odd and one even game of the same row, so each machine gets
the change on team 1 and team 2 equally.
No game is played twice.

## What you need

- Linux (for example Ubuntu 22.04+ or Mint 21+) or Windows 10/11.
- Git and CMake 3.28 or newer.
- Linux: a C compiler and make: `sudo apt install build-essential git cmake
  libcurl4-openssl-dev libssl-dev python3` (newer CMake: `pip install cmake`).
- Windows: Visual Studio 2022 with C++.
- Python 3.8 or newer. It uses only the standard library.

## Build

From the repository root, on branch `jm-8v8-tierbench`.

Linux (no screen needed; this builds the server only):

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release   -DSDL_UNIX_CONSOLE_BUILD=ON -DBUILD_SHARED_LIBS=OFF   -DWINBOLO_LUAJIT=ON -DWINBOLO_LUAJIT_DETERMINISTIC=OFF   -DENABLE_SENTRY=OFF -DENABLE_ONNXRUNTIME=OFF   -DSDLTTF_VENDORED=ON -DSDLTTF_HARFBUZZ=OFF -DSDLTTF_PLUTOSVG=OFF
cmake --build build --target WinBoloDS -j$(nproc)
```

Windows:

```
cmake -B build -DWINBOLO_LUAJIT=ON -DWINBOLO_LUAJIT_DETERMINISTIC=OFF
cmake --build build --config Release --target WinBoloDS
```

The first configure downloads the libraries and can take a long time.

After the build, find `WinBoloDS.exe` (on Linux, `WinBoloDS`). The runner
looks in `build/Release` and then in `build`. The build copies the bot
scripts to a `Brains/GoalHunter` folder next to the exe. Make sure that
`Brains/GoalHunter/init.lua` is there.

If the exe is in another place, give `--ds <path to exe>`.

## Run

Windows (in `cmd`, from `bench\tierbench`):

```
run_bench.cmd <slots> <machine>
run_bench.cmd 2 1
```

Linux, macOS or Git Bash (from `bench/tierbench`):

```
./run_bench.sh <slots> <machine>
./run_bench.sh 2 1
```

`<machine>` is 1, 2, 3 or 4. Give each machine a different number.
`<slots>` is how many games the machine plays at the same time.

Each game goes in `results/<job>/` (for example `results/oil_r08_g101/`), with
`cmdline.txt`, `meta.txt`, `commit.txt`, `final.json`, `stdout.txt`,
`stderr.txt`, `snap.jsonl` and a replay. `results/runner_machine<N>.log`
has one line for each game start and end. The end line shows the end tick
and the game minutes, for example `tick=201999 (34 min)`.

To test one game first:

```
python run_bench.py --one oil8_r07_g101
```

### Stop and continue

Push Ctrl-C one time. The runner tells each game to quit and waits. The
stopped games are not counted and go back in the queue. To continue, start
the same command again. Games that are done are not played again.

A game that ends with no `final.json` (for example a crash) stays done.
To play it again, delete `results/claims/<job>` and start the runner again.

### Other options

| option | default | what it does |
|--------|---------|--------------|
| `--ds PATH` | `build/Release/WinBoloDS.exe` | the server exe |
| `--brain PATH` | `Brains/GoalHunter/init.lua` next to the exe | the bot |
| `--out DIR` | `results` | where the games go |
| `--threads N` | 12 | `-threads` for each game |
| `--port-base P` | 27600 | slot N uses UDP port P+N |
| `--ticks N` | 480000 | game cap in ticks (100 ticks = 1 s, so 80 min); a game ends sooner when one team holds all bases |
| `--max-hours H` | 8 | tell a game to quit after H hours |

## How many slots

A game has 16 bots. Each bot must finish its think in its time each tick
(16 ms). If the CPU is too busy, bots run late and the results are not
good. So use fewer slots, not more.

Start with these, and check them on the first games:

| CPU | cores / threads | slots |
|-----|-----------------|-------|
| Ryzen 9 9900X | 12 / 24 | 2 |
| i7-13700 | 16 (8P + 8E) / 24 | 2 |
| i9-10900 | 10 / 20 | 1 |

How to check: open `results/<job>/stdout.txt` of a running game. Every few
minutes it writes an "Overrun stats" block. Find the line with
`total overruns=a/b (x%)`. The runner log also writes this figure at the end
of each game. Keep it below 0.5%. If it is higher, use one slot less. If it
stays near 0% with the CPU less than 60% busy, you can try one slot more.

`stderr.txt` also has one `[mem ...]` line every minute (memory and tick).

Do not use the machine for other heavy work during the bench.

## Send the results back

We need these files from each game folder in `results/`: `final.json`,
`meta.txt`, `cmdline.txt` and `stdout.txt` (`stdout.txt` has the overrun
figures). We also need `results/runner_machine<N>.log`.

This command makes the zip, with one folder for each game
(Windows: `py -3` in place of `python` if needed):

```
python run_bench.py --pack --machine 1
```

It writes `bench/tierbench/results_machine1.zip`. Send that file back. Do
not send the replays (`*.wbv`) or `snap.jsonl` unless we ask; they are big.

## Summary

```
python summary.py results
```

You can give more than one folder (for example the unzipped results of all
four machines). For each map and row it shows W-L-T (wins, losses, ties)
of the changed team. The score of a team is the pillboxes plus the bases it
owns at the end. Row 00 shows team 1 against team 2.

4v4 games get their own map column (for example `oil 4v4`). 8v8 games
stay in the plain map column.

A second table shows each map and row by round and team size (round 3 =
Oil Rig games 101 and up, round 4 = Chew Toy 96 games, map name `c96`,
round 5 = Oil Rig 4v4, round 6 = Oil Rig 8v8): W-L-T, the
median end tick with game minutes (6,000 ticks = 1 min), the number of
games that hit the tick cap, and `t1-t2`. `t1-t2` is the wins, losses and
ties of team 1 against team 2. On Chew Toy 96, team 1 is the top side and
team 2 is the bottom side. On the control row (00), `t1-t2` shows if one
side wins more with no change.

The class of a row:

- KEEP: better (W > L) on one map or more, and worse (W < L) on none.
- STUDY: better on one map and worse on another.
- DROP: better on none and worse on one map or more.
- EVEN: better on none and worse on none.
