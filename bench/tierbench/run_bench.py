#!/usr/bin/env python3
"""8v8 tier bench queue and per-game runner (Python 3.8+, stdlib only).

One game = one WinBoloDS process, 16 GoalHunter bots, all on tier 10.
On a row with an override, one team (8 bots) gets one tier field changed
with cfg=BENCH_ROW_OVERRIDE. Odd games change team 2, even games team 1.

The 390 jobs are in jobs.txt. Three machines split them: machine M of 3
runs the jobs whose index mod 3 is M-1. Each slot is one game at a time.
A slot claims a job by making the folder claims/<job> (an atomic mkdir),
so two slots never run the same job, and a restart skips claimed jobs.

Usage:
  python run_bench.py --slots 2 --machine 1 --of 3
  python run_bench.py --one oil_r00_g01          (one game, for a test)
  python run_bench.py --write-jobs               (make jobs.txt again)
See README.md for all options.
"""
import argparse
import hashlib
import os
import platform
import re
import shlex
import signal
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.normpath(os.path.join(HERE, "..", ".."))

MAPS = [
    ("oil", "DH-Oil Rig.map"),
    ("bob", "Bob's Country Bunker rev. 1.1.map"),
    ("chew", "Chew Toy 3.map"),
]
ROWS = [
    ("00", ""),  # control: no override
    ("01", "dij_short=400:dij_long=25"),
    ("02", "scan_step=45"),
    ("03", "pp_spread=50"),
    ("04", "ttl_mult=4"),
    ("05", "eval_iv=5"),
    ("06", "wsim=false"),
    ("07", "place_r=2"),
    ("08", "tank_step=45"),
    ("09", "dbl_spread=25:dbl_split=50"),
    ("10", "pt2_eval=old"),
    ("11", "pt2_angle_step=2"),
    ("12", "capture_route=off"),
]
GAMES = 10
# The -bot-init pairs that put the change on a team: (bot ids, player list).
# The DS keeps each -bot-init [..] pair in a 64-byte value (63 characters).
# "BENCH_ROW_OVERRIDE=" uses 19, so the override value may be 44 at most;
# a longer value is dropped and the game would run as a control. Team 2's
# player list is long, so team 2 gets two pairs of 4 bots each. Bots that
# no pair names use the -brain path with no change.
TEAM_PAIRS = {
    1: [("0-15", "p0+1+2+3+4+5+6+7")],
    2: [("8-11", "p8+9+10+11"), ("12-15", "p12+13+14+15")],
}
MAX_OVERRIDE = 44

JOBS_FILE = os.path.join(HERE, "jobs.txt")
JOBS_HEADER = "# idx\tjob\tmap\trow\tgame\tchanged_team\tchange"


# Round 2 (Dec 3): the clear losers and the rows even in both benches are
# out; the rest get games 11-20 on each map. Round 1 jobs keep their old
# index, so each machine keeps its old share and skips games it has done.
ROUND2_ROWS = {"00", "02", "03", "04", "05", "07", "08", "11", "12"}
ROUND2_GAMES = 20


def make_jobs():
    """Round 1 jobs (index order map, row, game) of the rows still in, then
    round 2 games 11-20 of those rows, numbered from 390."""
    jobs = []
    n = 0
    for gs, ge in ((1, GAMES), (GAMES + 1, ROUND2_GAMES)):
        for mkey, _ in MAPS:
            for row, val in ROWS:
                for g in range(gs, ge + 1):
                    idx = n
                    n += 1
                    if row not in ROUND2_ROWS:
                        continue
                    team = (2 if g % 2 == 1 else 1) if val else 0
                    jobs.append({
                        "idx": idx, "job": "%s_r%s_g%02d" % (mkey, row, g),
                        "map": mkey, "row": row, "game": g,
                        "changed_team": team, "override": val,
                    })
    return jobs


def write_jobs():
    with open(JOBS_FILE, "w", newline="\n") as f:
        f.write(JOBS_HEADER + "\n")
        for j in make_jobs():
            f.write("%d\t%s\t%s\t%s\t%d\t%d\t%s\n" % (
                j["idx"], j["job"], j["map"], j["row"], j["game"],
                j["changed_team"], j["override"] or "-"))
    print("wrote %s" % JOBS_FILE)


def read_jobs():
    jobs = []
    with open(JOBS_FILE) as f:
        for line in f:
            line = line.rstrip("\r\n")
            if not line or line.startswith("#"):
                continue
            idx, job, mkey, row, game, team, ov = line.split("\t")
            jobs.append({"idx": int(idx), "job": job, "map": mkey, "row": row,
                         "game": int(game), "changed_team": int(team),
                         "override": "" if ov == "-" else ov})
    return jobs


def default_ds():
    exe = "WinBoloDS.exe" if os.name == "nt" else "WinBoloDS"
    for sub in ("build/Release", "build", "build/bin/Release", "build/bin"):
        p = os.path.join(REPO, sub, exe)
        if os.path.isfile(p):
            return p
    return os.path.join(REPO, "build", "Release", exe)


def quote_cmd(cmd):
    if os.name == "nt":
        return subprocess.list2cmdline(cmd)
    return " ".join(shlex.quote(c) for c in cmd)


def sha256_of(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def git_info():
    out = []
    for args in (["rev-parse", "HEAD"], ["status", "--short", "-uno"]):
        try:
            r = subprocess.run(["git", "-C", REPO] + args, capture_output=True,
                               text=True, timeout=60)
            out.append(r.stdout.strip() or "(clean)")
        except Exception as e:  # git not on PATH
            out.append("git failed: %s" % e)
    return out


def override_pairs(job):
    """[(bot ids, BENCH_ROW_OVERRIDE value)] for the job; [] for control."""
    if not job["override"]:
        return []
    out = []
    for ids, plist in TEAM_PAIRS[job["changed_team"]]:
        val = plist + ":" + job["override"]
        if len(val) > MAX_OVERRIDE:
            raise ValueError("%s: override '%s' is %d characters, the DS keeps %d"
                             % (job["job"], val, len(val), MAX_OVERRIDE))
        out.append((ids, val))
    return out


def build_cmd(job, a, port):
    brain = a.brain
    cmd = [a.ds, "-map", os.path.join(a.maps, dict(MAPS)[job["map"]]),
           "-gametype", "tournament", "-ai", "yesfull", "-nolobby", "-teamsides",
           "-notracker", "-nowinbolonet", "-dontsendlog",
           "-bots", "16", "-teams", "8,8", "-threads", str(a.threads),
           "-brain", brain,
           "-log", ".", "-snapjson", "snap.jsonl", "-snapinterval", "50",
           "-finaljson", "final.json",
           "-port", str(port), "-asap", "-memreport", "1",
           "-ticklimit", str(a.ticks)]
    for p in range(16):
        cmd += ["-brain-tier-player", "%d:10" % p]
    pairs = override_pairs(job)
    if pairs:
        cmd += ["-bot-init", ",".join(
            "%s=%s[cfg=BENCH_ROW_OVERRIDE=%s]" % (ids, brain, val)
            for ids, val in pairs)]
    return cmd


def count_override_lines(gdir):
    n = 0
    for name in ("stdout.txt", "stderr.txt"):
        try:
            with open(os.path.join(gdir, name), errors="replace") as f:
                for line in f:
                    if "[bench_row] player" in line:
                        n += 1
        except OSError:
            pass
    return n


def last_overrun(gdir):
    """The last 'total overruns=a/b (x%)' figure in stdout.txt, or ''."""
    last = ""
    try:
        with open(os.path.join(gdir, "stdout.txt"), errors="replace") as f:
            for line in f:
                m = re.search(r"total overruns=(\d+/\d+ \([\d.]+%\))", line)
                if m:
                    last = m.group(1)
    except OSError:
        pass
    return last


RUNNING = {}          # job -> Popen, so Ctrl-C can send "quit"
RUNNING_LOCK = threading.Lock()
STOP = threading.Event()


def run_game(job, a, slot, port, log):
    """Run one game in out/<job>. Answers True when final.json is written."""
    gdir = os.path.join(a.out, job["job"])
    os.makedirs(gdir, exist_ok=True)
    cmd = build_cmd(job, a, port)
    with open(os.path.join(gdir, "cmdline.txt"), "w") as f:
        f.write(quote_cmd(cmd) + "\n")
    head, status = git_info()
    with open(os.path.join(gdir, "commit.txt"), "w") as f:
        f.write("%s\n%s\nds=%s\nds_sha256=%s\n" % (head, status, a.ds, sha256_of(a.ds)))
    meta = [
        ("job", job["job"]), ("idx", job["idx"]), ("map", job["map"]),
        ("map_file", dict(MAPS)[job["map"]]), ("row", job["row"]),
        ("game", job["game"]), ("changed_team", job["changed_team"]),
        ("override", job["override"] or "-"),
        ("bot_init", " ".join("%s=%s" % p for p in override_pairs(job)) or "-"),
        ("machine", "%d/%d" % (a.machine, a.of)), ("slot", slot),
        ("port", port), ("threads", a.threads), ("ticklimit", a.ticks),
        ("cpu", platform.processor() or platform.machine()),
        ("cpu_count", os.cpu_count()), ("os", platform.platform()),
        ("start", time.strftime("%Y-%m-%d %H:%M:%S")),
    ]
    for name in ("final.json", "ds.exited"):
        try:
            os.remove(os.path.join(gdir, name))
        except OSError:
            pass
    t0 = time.time()
    log("slot %d port %d: start %s" % (slot, port, job["job"]))
    # stdin stays an open pipe for the whole game: the DS quits when its
    # console input ends. To stop a game early we write "quit" to it.
    with open(os.path.join(gdir, "stdout.txt"), "w") as so, \
         open(os.path.join(gdir, "stderr.txt"), "w") as se:
        # Own process group: a Ctrl-C in the console goes to this runner
        # only, and the runner stops each game with "quit".
        if os.name == "nt":
            extra = {"creationflags": subprocess.CREATE_NEW_PROCESS_GROUP}
        else:
            extra = {"start_new_session": True}
        proc = subprocess.Popen(cmd, cwd=gdir, stdin=subprocess.PIPE,
                                stdout=so, stderr=se, **extra)
        with RUNNING_LOCK:
            RUNNING[job["job"]] = proc
        quit_sent = False
        while True:
            try:
                rc = proc.wait(timeout=5)
                break
            except subprocess.TimeoutExpired:
                pass
            over = a.max_hours > 0 and time.time() - t0 > a.max_hours * 3600
            if (over or STOP.is_set()) and not quit_sent:
                why = "time limit" if over else "stop asked"
                log("slot %d: %s, sending quit to %s" % (slot, why, job["job"]))
                send_quit(proc)
                quit_sent = True
        with RUNNING_LOCK:
            RUNNING.pop(job["job"], None)
        try:
            proc.stdin.close()
        except OSError:
            pass
    secs = int(time.time() - t0)
    final = os.path.join(gdir, "final.json")
    if quit_sent and os.path.isfile(final):
        # A game we stopped is not a result; keep the file under another name.
        os.replace(final, os.path.join(gdir, "final_stopped.json"))
    ok = os.path.isfile(final)
    seen = count_override_lines(gdir)
    meta += [("end", time.strftime("%Y-%m-%d %H:%M:%S")), ("seconds", secs),
             ("exit", rc), ("final_json", "yes" if ok else "no"),
             ("override_lines", seen), ("overruns", last_overrun(gdir) or "-")]
    with open(os.path.join(gdir, "meta.txt"), "w") as f:
        for k, v in meta:
            f.write("%s=%s\n" % (k, v))
    with open(os.path.join(gdir, "ds.exited"), "w") as f:
        f.write("exit=%s seconds=%d\n" % (rc, secs))
    warn = ""
    if job["override"] and seen < 8:
        warn = "  WARNING: override seen on %d bots, want 8" % seen
    log("slot %d: end %s exit=%s %dm%02ds final.json=%s overruns=%s%s" % (
        slot, job["job"], rc, secs // 60, secs % 60, "yes" if ok else "NO",
        last_overrun(gdir) or "-", warn))
    return ok


def send_quit(proc):
    try:
        proc.stdin.write(b"quit\n")
        proc.stdin.flush()
    except OSError:
        pass


PACK_FILES = ("final.json", "meta.txt", "cmdline.txt", "stdout.txt")


PACK_LOCK = threading.Lock()


def pack(out, machine):
    """Zip the result files of every FINISHED game folder in `out` (one with
    final.json), keeping folders. Writes a temp file and renames it, so the
    zip on disk is always complete and can be sent at any time."""
    with PACK_LOCK:
        _pack(out, machine)


def _pack(out, machine):
    import zipfile
    zpath = os.path.join(out, "..", "results_machine%d.zip" % machine)
    zpath = os.path.abspath(zpath)
    tmp = zpath + ".tmp"
    n = 0
    with zipfile.ZipFile(tmp, "w", zipfile.ZIP_DEFLATED) as z:
        for name in sorted(os.listdir(out)):
            gdir = os.path.join(out, name)
            if name.startswith("runner_machine") and name.endswith(".log"):
                z.write(gdir, name)
            if not os.path.isdir(gdir) or name == "claims":
                continue
            if not os.path.isfile(os.path.join(gdir, "final.json")):
                continue  # running, stopped or crashed: not a result
            n += 1
            for f in PACK_FILES:
                p = os.path.join(gdir, f)
                if os.path.isfile(p):
                    z.write(p, name + "/" + f)
    os.replace(tmp, zpath)
    print("wrote %s (%d games with final.json)" % (zpath, n))


def claim(a, job):
    try:
        os.makedirs(os.path.join(a.out, "claims"), exist_ok=True)
        os.mkdir(os.path.join(a.out, "claims", job["job"]))
        return True
    except FileExistsError:
        return False


def _stop_signal(signum, frame):
    raise KeyboardInterrupt


def main():
    # A nohup background job starts with SIGINT ignored, so "kill <pid>"
    # (SIGTERM) and "kill -INT <pid>" both stop the runner cleanly.
    signal.signal(signal.SIGINT, _stop_signal)
    if hasattr(signal, "SIGTERM"):
        signal.signal(signal.SIGTERM, _stop_signal)
    ap = argparse.ArgumentParser(description="8v8 tier bench runner")
    ap.add_argument("--slots", type=int, default=1, help="games at the same time")
    ap.add_argument("--machine", type=int, default=1, help="this machine: 1, 2 or 3")
    ap.add_argument("--of", type=int, default=3, help="number of machines")
    ap.add_argument("--one", help="run only this job name (ignores claims)")
    ap.add_argument("--write-jobs", action="store_true", help="write jobs.txt and stop")
    ap.add_argument("--ds", default=os.environ.get("WINBOLO_DS") or default_ds())
    ap.add_argument("--brain", default=os.environ.get("WINBOLO_BRAIN"),
                    help="init.lua (default: Brains/GoalHunter/init.lua next to the DS)")
    ap.add_argument("--maps", default=os.path.join(REPO, "data", "maps"))
    ap.add_argument("--out", default=os.path.join(HERE, "results"))
    ap.add_argument("--port-base", type=int, default=27600,
                    help="slot N uses port-base + N")
    ap.add_argument("--threads", type=int, default=12, help="-threads per game")
    ap.add_argument("--ticks", type=int, default=240000,
                    help="-ticklimit (100 ticks = 1 s; 240000 = 40 min game)")
    ap.add_argument("--max-hours", type=float, default=8.0,
                    help="send quit to a game after this many hours (0 = never)")
    ap.add_argument("--pack", action="store_true",
                    help="zip the results to send back and stop")
    a = ap.parse_args()

    if a.pack:
        pack(os.path.abspath(a.out), a.machine)
        return 0
    if a.write_jobs:
        write_jobs()
        return 0
    write_jobs()  # always current with ROUND2_ROWS
    a.ds = os.path.abspath(a.ds)
    if not a.brain:
        a.brain = os.path.join(os.path.dirname(a.ds), "Brains", "GoalHunter", "init.lua")
    a.brain = os.path.abspath(a.brain)
    a.maps = os.path.abspath(a.maps)
    a.out = os.path.abspath(a.out)
    for what, p in (("DS", a.ds), ("brain", a.brain), ("maps folder", a.maps)):
        if not os.path.exists(p):
            print("ERROR: %s not found: %s" % (what, p))
            return 2
    for _, mf in MAPS:
        if not os.path.isfile(os.path.join(a.maps, mf)):
            print("ERROR: map not found: %s" % os.path.join(a.maps, mf))
            return 2
    if not (1 <= a.machine <= a.of):
        print("ERROR: --machine must be 1..%d" % a.of)
        return 2
    os.makedirs(a.out, exist_ok=True)
    log_path = os.path.join(a.out, "runner_machine%d.log" % a.machine)
    log_lock = threading.Lock()

    def log(msg):
        line = "%s %s" % (time.strftime("%H:%M:%S"), msg)
        with log_lock:
            print(line, flush=True)
            with open(log_path, "a") as f:
                f.write(line + "\n")

    jobs = read_jobs()
    for j in jobs:
        override_pairs(j)   # stops here if any override is too long
    if a.one:
        js = [j for j in jobs if j["job"] == a.one]
        if not js:
            print("ERROR: no job named %s in jobs.txt" % a.one)
            return 2
        return 0 if run_game(js[0], a, 1, a.port_base + 1, log) else 1

    mine = [j for j in jobs if j["idx"] % a.of == a.machine - 1]
    # Claim order: game number first, so a run stopped early still has
    # every map and row about equally.
    mine.sort(key=lambda j: (j["game"], j["map"] != "oil", j["map"], j["row"]))
    log("machine %d of %d: %d jobs, %d slots, ds=%s brain=%s out=%s" % (
        a.machine, a.of, len(mine), a.slots, a.ds, a.brain, a.out))

    queue_lock = threading.Lock()
    pos = [0]

    def next_job():
        with queue_lock:
            while pos[0] < len(mine) and not STOP.is_set():
                j = mine[pos[0]]
                pos[0] += 1
                if claim(a, j):
                    return j
        return None

    def slot_loop(slot):
        port = a.port_base + slot
        while not STOP.is_set():
            j = next_job()
            if j is None:
                break
            ok = run_game(j, a, slot, port, log)
            if ok:
                # Keep the zip up to date, so partial results can be sent.
                try:
                    pack(a.out, a.machine)
                except Exception as e:
                    log("pack failed: %s" % e)
            if not ok and STOP.is_set():
                # Stopped by Ctrl-C: free the job so the next run plays it.
                try:
                    os.rmdir(os.path.join(a.out, "claims", j["job"]))
                except OSError:
                    pass
        log("slot %d: no more jobs" % slot)

    threads = []
    for s in range(1, a.slots + 1):
        t = threading.Thread(target=slot_loop, args=(s,), daemon=True)
        t.start()
        threads.append(t)
        time.sleep(2)
    try:
        while any(t.is_alive() for t in threads):
            time.sleep(1)
    except KeyboardInterrupt:
        log("Ctrl-C: sending quit to running games; wait for them to end")
        STOP.set()
        with RUNNING_LOCK:
            for p in RUNNING.values():
                send_quit(p)
        for t in threads:
            t.join()
    log("all slots done")
    if not STOP.is_set():
        # Queue finished (not stopped): final zip to send back.
        try:
            pack(a.out, a.machine)
            log("all games done; send results_machine%d.zip to Andrew" % a.machine)
        except Exception as e:  # keep the games even if the zip fails
            log("pack failed: %s" % e)
    return 0


if __name__ == "__main__":
    sys.exit(main())
