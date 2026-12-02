# 8v8 tier bench

## Quick start: paste these into Claude Code

You do not need to read the rest of this file. Open Claude Code (or another
coding agent) in the root of this repository on each machine, and paste these
prompts one at a time. Change `<N>` to the machine number: 1, 2 or 3. Give
each machine a different number.

**1. Build** (once per machine; the first configure can take an hour)

```
Check out the git branch jm-8v8-tierbench and pull it. Then build the
WinBoloDS target in Release, exactly as bench/tierbench/README.md says
under "Build" (use the Linux or the Windows commands for this machine).
If a tool or package is missing, tell me the install command and wait
for my yes. When it is done, tell me the path of the WinBoloDS binary
and check that Brains/GoalHunter/init.lua is next to it.
```

**2. Timing test and slot count** (about 30 minutes)

```
Read bench/tierbench/README.md. From bench/tierbench, run one test game:
python run_bench.py --one oil_r00_g01 --out results_test
Run it in the background and tell me how far it is every 10 minutes.
When it ends, tell me how many minutes it took and the overrun figure
("total overruns" in its stdout.txt). Then tell me how many slots this
machine should use: the most slots that keep overruns below 0.5% and leave
the CPU less than about 80% busy. Use the README's "How many slots" table
as the starting point. Do not start the full bench yet.
```

**3. Start the bench**

```
From bench/tierbench, start the bench for machine <N> with the slot count
you found. Linux: nohup ./run_bench.sh <slots> <N> > runner.out 2>&1 &
Windows: start "bench" run_bench.cmd <slots> <N>
It must keep running when you close this session. Then check the first
game's stdout.txt after 15 minutes and tell me the overrun figure. If it
is above 0.5%, stop the runner (Linux: kill <pid of run_bench.py>, one time;
Windows: one Ctrl-C in its window) and start it again with one
slot less. Games that are done are kept.
```

**4. Check progress** (any time)

```
In bench/tierbench, read results/runner_machine<N>.log. Tell me how many
games are done out of 130, how many are running, the average minutes per
game, the time left at that rate, and any game that ended with no
final.json or with overruns above 0.5%.
```

**5. Send the results back** (when all 130 are done, or when asked)

```
From bench/tierbench, run:  python run_bench.py --pack --machine <N>
Tell me the path and size of results_machine<N>.zip. Do not include
replays or snap.jsonl.
```

Then send `results_machine<N>.zip` to Andrew.

If the machine must be used for something else, stop the runner as in
prompt 3 (one interrupt). It stops cleanly. Running prompt 3 again later continues
where it stopped.

---

This bench tests the GoalHunter bot tier levers, one at a time.

Each game has 16 bots in two teams of 8 (players 0-7 are team 1, players 8-15
are team 2). All bots play at tier 10. In a game with a change, one team gets
one field of its tier row changed (`cfg=BENCH_ROW_OVERRIDE`). Odd games
change team 2. Even games change team 1. This puts the change on each start
side equally.

- 13 rows: row 00 is the control (no change), rows 01-12 each change one lever.
- 10 games for each row on each map.
- 3 maps: `DH-Oil Rig.map`, `Bob's Country Bunker rev. 1.1.map`,
  `Chew Toy 3.map` (all in `data/maps`).
- 13 x 10 x 3 = 390 games. `jobs.txt` lists them all.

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

The three machines share the 390 games. Machine 1 plays the jobs whose
index mod 3 is 0, machine 2 the ones with 1, machine 3 the ones with 2.
Each machine gets 130 games. No game is played twice.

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

`<machine>` is 1, 2 or 3. Give each machine a different number.
`<slots>` is how many games the machine plays at the same time.

Each game goes in `results/<job>/` (for example `results/oil_r03_g04/`), with
`cmdline.txt`, `meta.txt`, `commit.txt`, `final.json`, `stdout.txt`,
`stderr.txt`, `snap.jsonl` and a replay. `results/runner_machine<N>.log`
has one line for each game start and end.

To test one game first:

```
python run_bench.py --one oil_r00_g01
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
| `--ticks N` | 240000 | game length in ticks (100 ticks = 1 s, so 40 min) |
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
three machines). For each map and row it shows W-L-T (wins, losses, ties)
of the changed team. The score of a team is the pillboxes plus the bases it
owns at the end. Row 00 shows team 1 against team 2.

The class of a row:

- KEEP: better (W > L) on one map or more, and worse (W < L) on none.
- STUDY: better on one map and worse on another.
- DROP: better on none and worse on one map or more.
- EVEN: better on none and worse on none.
