## Handoff: review fixes for #652 (work in progress)

Commit 2c2e2328f on client-bot-hosts. Nothing else is pending locally.

**Build and test state**
- BrainTest builds with these changes.
- The other targets (Headless, DS, UnitTests, BotHost, WinBolo) have not finished a build since the last fix. The earlier build failed only on `udp_server_bothost.c(2747): error C2371: 'botSeatGivenBack': redefinition`. The commit adds a forward declaration for it near the top of the file. Headless then compiled with 0 errors before the build was stopped for low memory on my machine.
- No unit or baseline test has been run on this commit.

**Per finding**

| # | State |
|---|---|
| 1 | Stale. origin/main c17ea0bdc is already in the branch, and `git merge-tree` is clean. |
| 2 | Done. The three tests include client_sim_control.h. |
| 3 | Done, not rerun. 24 centralize_events baselines regenerated. centralize_events_udp kept failing because the Bot Host CPU, CPU_BOT and LAG rows come on a wall-clock timer, so `tests/baseline/run.sh` now drops those rows before comparing. |
| 4 | Not started (117 keys x 16 language files). |
| 5 | No change, on purpose. Everyone playing with bots accepts that hosting another team's bot could expose that team's map if a client's memory is hacked; that is fine for these games. The PR description will name the enemy-team case next to the full-map note. |
| 6, 17 | Done. Upload totals kept per host connection, a disk floor, and 64-bit block byte counts on the wire (`bHi`, sent only when not 0). |
| 7, 18 | Done. BrainTest checks blob lengths (16 MiB) and object counts. |
| 8 | Done. Smaller legend, record and zstd window limits; at most 64 open files. |
| 9 | Done. Bot Host rows and bot timing go on the sim bus; bot connections are filtered out. |
| 10 | Done. The merge fills only the uploading host's slots. |
| 11 | Done. A read error fails the merge unless the input is at its end. |
| 12 | Done. At most 3 give-backs per seat per game (`botSeatGivenBack`). |
| 13 | Done. One line when the ignored-address table is full, then nothing more. |
| 14 | Done. After the first time-limit stop the hook fires on every instruction, so pcall cannot keep a loop alive. |
| 15 | Done, not compiled. `luaBrainInstanceCreateLimited`: top-level code runs with the JIT off, under the time limit and the host's stop flag. |
| 16 | Not started. Next look: `bothost_main.c:2253` (what the host does once `botHostSaltLimitTake` refuses) and `bot_host_guard.c:226`. |
| 19 | Part done: a 16 GiB cap on total decompressed bytes in the merge. The Log Viewer compare (`lv_bothost.h:83-87`) is not started. |

**New limit values (change any you don't like)**
- Upload: 3 GiB and 4096 files per block (was 4 GiB); 6 GiB and 8192 files per connection.
- Disk floor: 50 GiB free, checked every 64 MiB.
- BrainTest blob: 16 MiB.
- Host legend 4 MiB (was 16), host record 16 MiB (was 64), zstd window 32 MiB (was 128).
- Merge: at most 64 open files, 16 GiB decompressed in total.
- Give-backs: 3 per seat per game.
- Brain top-level code: 10 s (`BOT_HOST_BRAIN_CHUNK_BUDGET_MS`, same as the capacity budget).

**Next steps**
1. Finish the build and fix any compile errors.
2. Run the touched unit tests and the 16 baseline tests.
3. Do 4, 16 and the Log Viewer part of 19.
