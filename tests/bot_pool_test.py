#!/usr/bin/env python3
"""
The bot pool end to end: servers and Bot Hosts that know only the tracker's
address and the pool's key find each other, and the bots of the servers run
on the hosts.

WHAT RUNS
    Everything is on 127.0.0.1, and nothing here contacts the Internet
    tracker or WinBolo.net (-notracker -nowinbolonet on every server; the
    only tracker is the one this test starts).

    One tracker (the Go tracker, --tracker-bin) with a pool key file.
    Servers A and B (WinBoloDS -botpool, bots, no -bothostkey and no
    -bothosts), one WinBoloHeadless player in each so that each wants its
    bots run. Bot Hosts H1 and H2 (WinBoloBotHost --pool, no --servers), on
    two different --listen ports: the tracker keeps one host per address and
    listen port. Later a third server C, and a host with a wrong key.

    Each program runs in a folder of its own under --out, with its settings
    folder there too. Servers end with their console "quit"; every other
    program is stopped by its process id.

CHECKS (one PASS/FAIL line each)
    1. pool:     both servers and both hosts register, each host connects to
                 each server with the pool's proof, and bots think on the
                 pool's hosts in both games.
    2. tracker:  the tracker is stopped for a while in the middle of the
                 games: no bot moves, no host goes and the hosts keep their
                 servers. After it starts again (with nothing remembered)
                 all four members register again.
    3. host:     H1 is killed (no goodbye). Its bots go back to their
                 servers, and from there they go to H2, which has room
                 (at least one: a bot that carries a pillbox or has its
                 builder out does not move until it does not). H1 is
                 started again and both servers take it again. (A bot that
                 runs well where it is does not move, so the bots H1 gets
                 after that are those of checks 4 and 6.)
    4. server:   server B quits and starts again on the same port. Both
                 hosts connect to the new B and bots think on them there.
    5. wrongkey: a host with another key registers nowhere, and when it is
                 pointed straight at server A (--servers) its join is
                 refused.
    6. later:    server C joins the pool long after the hosts started. Both
                 hosts find it through the tracker and run its bots, the
                 H1 that was started again too.
    7. both:     a host that names server A in --servers as well, with a
                 --key that A does not have, joins A with the pool's proof.
    8. leave:    a host that runs bots of server C is stopped (it says
                 goodbye). Its bots go back to C, and from there at least
                 one goes to another host, as in check 3.

Usage: python tests/bot_pool_test.py --tracker-bin PATH [--build DIR]
           [--port N] [--out DIR] [--bots N]
    --tracker-bin  the tracker program built from the tracker repository
                   (go build ./cmd/tracker). Without it, or when the file is
                   not there, the test is skipped: it prints SKIP and exits 0.
    --port         the first of 30 UDP/TCP ports the test uses (default 52400)
Exit 0 when every check passes. The logs stay in --out (default: a folder
bot_pool_<time> under the system temp folder).
"""
import argparse
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

try:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
except (AttributeError, ValueError):        # pragma: no cover
    pass

HERE = Path(__file__).resolve().parent
REPO = HERE.parent
SRC_MAP = REPO / "data" / "maps" / "Everard Island.map"

# Made for this test only; no real pool uses it.
POOL_KEY = "bot-pool-test-key-not-a-real-one"
WRONG_KEY = "bot-pool-test-key-that-is-wrong"

OFFER_RE = re.compile(r'\[bothost\] bot (\d+) "([^"]*)" offered to Bot Host "([^"]*)"')
THINK_RE = re.compile(r'\[bothost\] bot (\d+) "([^"]*)" now thinks on Bot Host '
                      r'"([^"]*)" \(game tick (\d+)\)')
BACK_RE = re.compile(r'\[bothost\] bot (\d+) "([^"]*)" back in-process from Bot '
                     r'Host "([^"]*)" \((.*), game tick (\d+)\)')
HOST_GONE_RE = re.compile(r'\[bothost\] Bot Host "([^"]*)" at \S+ gone \((.*)\)')
POOL_JOIN_RE = re.compile(r'\[bothost\] Bot Host "([^"]*)" connected from \S+ '
                          r'with \d+ slots \(bot pool\)')
SERVER_REG = "[botpool] registered with the bot pool"
HOST_REG = "[bothost] registered with the bot pool"

HOSTS = ("pool-h1", "pool-h2")


def find_exe(build_dir, name):
    for c in (build_dir / (name + ".exe"), build_dir / name,
              build_dir / "Release" / (name + ".exe")):
        if c.exists():
            return c
    return None


class Proc:
    """One program this test started, with its log file."""

    def __init__(self, label, cmd, cwd, env, stdin=subprocess.DEVNULL):
        self.label = label
        self.log = cwd / "out.txt"
        self.f = open(self.log, "ab")
        self.p = subprocess.Popen(cmd, cwd=str(cwd), env=env, stdin=stdin,
                                  stdout=self.f, stderr=subprocess.STDOUT)

    def text(self):
        try:
            return self.log.read_text(encoding="utf-8", errors="replace")
        except OSError:
            return ""

    def running(self):
        return self.p.poll() is None

    def stop(self, how="term", wait=15):
        """Stop this process (and only this one) by its process id."""
        if self.p.poll() is None:
            try:
                if how == "quit":
                    self.p.stdin.write(b"quit\n")
                    self.p.stdin.flush()
                elif how == "kill":
                    self.p.kill()
                else:
                    self.p.terminate()
            except OSError:
                pass
            try:
                self.p.wait(timeout=wait)
            except subprocess.TimeoutExpired:
                self.p.kill()
                try:
                    self.p.wait(timeout=10)
                except subprocess.TimeoutExpired:
                    print("  NOTE: %s (pid %d) did not end" % (self.label, self.p.pid))
        try:
            self.f.close()
        except OSError:
            pass


class Run:
    def __init__(self, a, exes):
        self.out = a.out
        self.port = a.port
        self.bots = a.bots
        self.exes = exes
        self.build = a.build
        self.tracker_bin = a.tracker_bin
        self.procs = []
        self.t0 = time.time()
        self.tracker_addr = "127.0.0.1:%d" % self.port
        self.mapdir = self.out / "maps"
        self.mapdir.mkdir(parents=True, exist_ok=True)
        shutil.copy(SRC_MAP, self.mapdir / SRC_MAP.name)
        self.keys = self.out / "pool_keys.txt"
        self.keys.write_text("1 %s\n" % POOL_KEY, encoding="utf-8")
        self.keyfile = self.out / "pool_key.txt"
        self.keyfile.write_text(POOL_KEY + "\n", encoding="utf-8")
        self.brain = None
        for c in (self.build / "Brains" / "GoalHunter" / "init.lua",
                  REPO / "Brains" / "GoalHunter" / "init.lua"):
            if c.exists():
                self.brain = c
                break

    def now(self):
        return time.time() - self.t0

    def say(self, msg):
        print("  %5.1f s: %s" % (self.now(), msg))

    def folder(self, name):
        d = self.out / name
        d.mkdir(parents=True, exist_ok=True)
        return d

    def env(self, name):
        """Each program keeps its settings under its own folder."""
        e = dict(os.environ)
        home = self.folder(name) / "home"
        home.mkdir(exist_ok=True)
        e["XDG_DATA_HOME"] = str(home)
        e["XDG_CONFIG_HOME"] = str(home)
        e["APPDATA"] = str(home)
        e["LOCALAPPDATA"] = str(home)
        # Every host here is on the server's computer. A server gives such
        # a host no slots, so this test switch makes each count as another
        # computer.
        e["WINBOLO_BOTHOST_TEST_OTHER_COMPUTER"] = "1"
        # A debug build stops in SDL's assertion window when a bot's
        # command queue fills (transportUdpClientSubmitCommand), which it
        # does in the seconds after a server quits and before the host
        # gives that server up. A release build drops the command and goes
        # on; this makes a debug build do the same.
        e.setdefault("SDL_ASSERT", "ignore")
        return e

    def add(self, proc):
        self.procs.append(proc)
        return proc

    def start_tracker(self):
        d = self.folder("tracker")
        p = self.port
        cmd = [str(self.tracker_bin),
               "-udp", self.tracker_addr,
               "-tcp", "127.0.0.1:%d" % (p + 1),
               "-interesting", "127.0.0.1:%d" % (p + 2),
               "-http", "127.0.0.1:%d" % (p + 3),
               "-pool-keys", str(self.keys)]
        self.say("the tracker starts on %s" % self.tracker_addr)
        return self.add(Proc("tracker", cmd, d, dict(os.environ)))

    def start_server(self, name, port):
        d = self.folder(name)
        cmd = [str(self.exes["ds"]), "-mapdir", str(self.mapdir), "-maprotate",
               "-port", str(port), "-gametype", "open",
               "-bots", str(self.bots), "-ai", "yes",
               "-notracker", "-nowinbolonet", "-threads", "4",
               "-noemptyreset", "-noplayerbothosts",
               # The server has no bot slots of its own, so its bots go to
               # the pool's hosts when there are any, and run on the server
               # past its slots when there is none.
               "-botcapacity", "0",
               "-botpool", self.tracker_addr,
               "-botpoolkey", "@" + str(self.keyfile),
               "-botpoolregion", "test"]
        if self.brain is not None:
            cmd += ["-brain", str(self.brain)]
        self.say("server %s starts on port %d" % (name, port))
        return self.add(Proc(name, cmd, d, self.env(name),
                             stdin=subprocess.PIPE))

    def start_host(self, name, listen, key=POOL_KEY, servers=None,
                   server_key=None):
        d = self.folder(name)
        cmd = [str(self.exes["host"]),
               "--pool", self.tracker_addr, "--pool-key", key,
               "--listen", str(listen), "--name", name, "--slots", "8",
               "--region", "test", "--cachedir", str(d / "cache")]
        if servers:
            cmd += ["--servers", servers]
        if server_key:
            cmd += ["--key", server_key]
        self.say("Bot Host %s starts, listening on port %d" % (name, listen))
        return self.add(Proc(name, cmd, d, self.env(name)))

    def start_player(self, label, name, port):
        d = self.folder(label)
        cmd = [str(self.exes["hl"]), "--server", "127.0.0.1", "--port",
               str(port), "--name", name, "--ai", "no",
               "--bothost-slots", "0", "--bothost-cache", str(d / "cache")]
        self.say("player %s joins the server on port %d" % (name, port))
        return self.add(Proc(label, cmd, d, self.env(label)))

    def wait_for(self, what, pred, timeout):
        end = time.time() + timeout
        while time.time() < end:
            if pred():
                return True
            time.sleep(0.5)
        self.say("timed out waiting for %s" % what)
        return False

    def stop_all(self):
        # Hosts and players first, then the servers (console quit), then
        # the tracker.
        order = [p for p in self.procs if p.label.startswith(("pool-", "wrong"))]
        order += [p for p in self.procs if p.label.startswith("player")]
        for p in order:
            p.stop("term")
        for p in self.procs:
            if p.label.startswith("server"):
                p.stop("quit", wait=30)
        for p in self.procs:
            p.stop("term")


def events(text):
    out = []
    for line in text.splitlines():
        for kind, rx in (("offer", OFFER_RE), ("think", THINK_RE),
                         ("back", BACK_RE), ("gone", HOST_GONE_RE),
                         ("join", POOL_JOIN_RE)):
            m = rx.search(line)
            if m:
                out.append((kind, m.groups()))
                break
    return out


def locations(text):
    """Where each bot's brain runs after the events in text."""
    where = {}
    for k, g in events(text):
        if k == "offer":
            where[int(g[0])] = "offered to " + g[2]
        elif k == "think":
            where[int(g[0])] = g[2]
        elif k == "back":
            where[int(g[0])] = "server"
    return where


def bots_on(text, host):
    return sorted(b for b, h in locations(text).items() if h == host)


def pool_joins(text):
    return set(g[0] for k, g in events(text) if k == "join")


def quiet(run, servers, secs, limit):
    """Wait until no bot has moved on any of the servers for secs."""
    end = time.time() + limit
    last = [len(events(s.text())) for s in servers]
    since = time.time()
    while time.time() < end:
        time.sleep(1)
        cur = [len(events(s.text())) for s in servers]
        if cur != last:
            last = cur
            since = time.time()
        elif time.time() - since >= secs:
            return True
    return False


def run_checks(run):
    results = []
    pa, pb, pc = run.port + 10, run.port + 11, run.port + 12
    l1, l2, lw = run.port + 20, run.port + 21, run.port + 22

    tracker = run.start_tracker()
    time.sleep(1)
    if not tracker.running():
        print("  the tracker did not start; see %s" % tracker.log)
        return [("pool", False)]
    sa = run.start_server("serverA", pa)
    sb = run.start_server("serverB", pb)
    h1 = run.start_host(HOSTS[0], l1)
    h2 = run.start_host(HOSTS[1], l2)
    time.sleep(3)
    run.start_player("playerA", "PA", pa)
    run.start_player("playerB", "PB", pb)

    # 1. pool
    ok = run.wait_for("both servers and both hosts to register",
                      lambda: SERVER_REG in sa.text() and SERVER_REG in sb.text()
                      and HOST_REG in h1.text() and HOST_REG in h2.text(), 40)
    ok = run.wait_for("each host to join each server with the pool's proof",
                      lambda: pool_joins(sa.text()) >= set(HOSTS)
                      and pool_joins(sb.text()) >= set(HOSTS), 60) and ok

    def bots_placed(texts):
        used = set()
        for t in texts:
            mine = set(h for h in locations(t).values() if h in HOSTS)
            if not mine:
                return False
            used |= mine
        return used >= set(HOSTS)
    ok = run.wait_for("bots to think on the pool's hosts in both games",
                      lambda: bots_placed([sa.text(), sb.text()]), 60) and ok
    for s in (sa, sb):
        t = s.text()
        run.say("%s: pool hosts joined %s; bots on %s" % (
            s.label, sorted(pool_joins(t)),
            ", ".join("%s %s" % (h, bots_on(t, h)) for h in HOSTS)))
    no_key = all(POOL_KEY not in p.text() for p in run.procs)
    if not no_key:
        print("  the pool key is in a log")
    results.append(("pool", bool(ok and no_key)))

    # 2. tracker: stopped in the middle of the games
    quiet(run, (sa, sb), 15, 90)
    mark = {p.label: len(p.text()) for p in (sa, sb, h1, h2)}
    before = {s.label: locations(s.text()) for s in (sa, sb)}
    run.say("the tracker is stopped")
    tracker.stop("term")
    time.sleep(40)
    moved = []
    for s in (sa, sb):
        moved += ["%s: %s %s" % (s.label, k, g)
                  for k, g in events(s.text()[mark[s.label]:])
                  if k in ("offer", "back", "gone")]
    same = all(locations(s.text()) == before[s.label] for s in (sa, sb))
    alive = all(p.running() for p in (sa, sb, h1, h2))
    kept = all("left the bot pool" not in h.text()[mark[h.label]:] for h in (h1, h2))
    run.say("40 s with no tracker: bot moves %s; the same places: %s; all "
            "four still run: %s; the hosts kept their servers: %s" %
            (moved or "none", same, alive, kept))
    tracker = run.start_tracker()
    again = run.wait_for(
        "all four to register with the new tracker",
        lambda: all((SERVER_REG if p in (sa, sb) else HOST_REG)
                    in p.text()[mark[p.label]:] for p in (sa, sb, h1, h2)), 150)
    time.sleep(5)
    same_after = all(locations(s.text()) == before[s.label] for s in (sa, sb))
    run.say("registered again: %s; bots still in the same places: %s" %
            (again, same_after))
    results.append(("tracker", bool(not moved and same and alive and kept
                                    and again and same_after)))

    # 3. host: H1 is killed, then started again
    quiet(run, (sa, sb), 10, 60)
    mark = {s.label: len(s.text()) for s in (sa, sb)}
    had = {s.label: bots_on(s.text(), HOSTS[0]) for s in (sa, sb)}
    run.say("%s is killed; it ran bots %s" % (HOSTS[0], had))
    h1.stop("kill")

    def h1_gone():
        for s in (sa, sb):
            t = s.text()[mark[s.label]:]
            if not any(k == "gone" and g[0] == HOSTS[0] for k, g in events(t)):
                return False
            if bots_on(s.text(), HOSTS[0]):
                return False
        return True
    gone = run.wait_for("both servers to see %s gone" % HOSTS[0], h1_gone, 45)
    backs = {}
    for s in (sa, sb):
        t = s.text()[mark[s.label]:]
        backs[s.label] = sorted(int(g[0]) for k, g in events(t)
                                if k == "back" and g[2] == HOSTS[0])
    came_back = all(set(backs[s.label]) >= set(had[s.label]) for s in (sa, sb)) \
        and any(had.values())
    run.say("bots back on their servers from %s: %s" % (HOSTS[0], backs))
    on_h2 = run.wait_for(
        "a bot of %s to think on %s" % (HOSTS[0], HOSTS[1]),
        lambda: any(set(bots_on(s.text(), HOSTS[1])) & set(had[s.label])
                    for s in (sa, sb)), 120)
    mark = {s.label: len(s.text()) for s in (sa, sb)}
    h1 = run.start_host(HOSTS[0], l1)
    used = run.wait_for(
        "both servers to take the new %s" % HOSTS[0],
        lambda: all(HOSTS[0] in pool_joins(s.text()[mark[s.label]:])
                    for s in (sa, sb)), 90)
    results.append(("host", bool(gone and came_back and on_h2
                                 and used)))

    # 4. server: B quits and starts again on the same port
    run.say("server B quits")
    sb.stop("quit", wait=30)
    for p in run.procs:
        if p.label == "playerB":
            p.stop("term")
    left = "left the bot pool" in sb.text()
    time.sleep(3)
    old_len = len(sb.text())
    sb = run.start_server("serverB", pb)
    time.sleep(3)
    run.start_player("playerB2", "PB", pb)

    def b_again():
        t = sb.text()[old_len:]
        return pool_joins(t) >= set(HOSTS) and \
            any(h in HOSTS for h in locations(t).values())
    b_ok = run.wait_for("both hosts to join the new server B and run its bots",
                        b_again, 120)
    t = sb.text()[old_len:]
    run.say("new server B: pool hosts joined %s; bots on %s; the old one "
            "said goodbye to the pool: %s" % (
                sorted(pool_joins(t)),
                ", ".join("%s %s" % (h, bots_on(t, h)) for h in HOSTS), left))
    results.append(("server", bool(b_ok and left)))

    # 5. wrongkey
    mark_a = len(sa.text())
    hw = run.start_host("wrong-key-host", lw, key=WRONG_KEY,
                        servers="127.0.0.1:%d" % pa)
    time.sleep(25)
    ta = sa.text()[mark_a:]
    not_reg = HOST_REG not in hw.text()
    not_in = "wrong-key-host" not in pool_joins(sa.text()) and \
        not re.search(r'Bot Host "wrong-key-host" connected', sa.text())
    refused = "refused" in ta or "refused" in hw.text() or \
        "rejected" in hw.text()
    seen_by_tracker = 'name=wrong-key-host' in tracker.text()
    run.say("the host with the wrong key: registered %s; in the tracker's "
            "log as a member %s; connected to server A %s; a refusal logged "
            "%s" % (not not_reg, seen_by_tracker, not not_in, refused))
    hw.stop("term")
    results.append(("wrongkey", bool(not_reg and not_in and refused
                                     and not seen_by_tracker)))

    # 6. later: a third server
    sc = run.start_server("serverC", pc)
    time.sleep(3)
    run.start_player("playerC", "PC", pc)
    c_ok = run.wait_for(
        "both hosts to find server C and run its bots",
        lambda: pool_joins(sc.text()) >= set(HOSTS)
        and set(locations(sc.text()).values()) >= set(HOSTS), 120)
    t = sc.text()
    found = all(("127.0.0.1:%d added" % pc) in h.text() for h in (h1, h2))
    run.say("server C: pool hosts joined %s; bots on %s; both hosts added it "
            "from the tracker's list: %s" % (
                sorted(pool_joins(t)),
                ", ".join("%s %s" % (h, bots_on(t, h)) for h in HOSTS), found))
    results.append(("later", bool(c_ok and found)))

    # 7. both: the same server from --servers and from the pool
    run.start_host("pool-both", run.port + 23,
                   servers="127.0.0.1:%d" % pa, server_key="not-the-key-of-a")
    both = run.wait_for("the host with --servers and --pool to join server A",
                        lambda: "pool-both" in pool_joins(sa.text()), 45)
    results.append(("both", bool(both)))

    # 8. leave: a host that runs bots of server C says goodbye
    quiet(run, (sc,), 10, 60)
    gone_host = max((h1, h2), key=lambda h: len(bots_on(sc.text(), h.label)))
    had_c = bots_on(sc.text(), gone_host.label)
    run.say("%s is stopped; it ran bots %s of server C" %
            (gone_host.label, had_c))
    gone_host.stop("term")

    def moved_on():
        where = locations(sc.text())
        return any(where[b] not in ("server", gone_host.label)
                   and not where[b].startswith("offered") for b in had_c)
    left_ok = run.wait_for("one of those bots to think on another host",
                           moved_on, 120)
    run.say("now on %s" % {b: locations(sc.text()).get(b) for b in had_c})
    results.append(("leave", bool(had_c and left_ok)))
    return results


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--tracker-bin", type=Path, default=None)
    ap.add_argument("--build", type=Path, default=REPO / "linux-build")
    ap.add_argument("--port", type=int, default=52400)
    ap.add_argument("--out", type=Path, default=None)
    ap.add_argument("--bots", type=int, default=4)
    a = ap.parse_args()

    if a.tracker_bin is None or not a.tracker_bin.exists():
        print("SKIP: no tracker program (--tracker-bin PATH, built from the "
              "tracker repository with: go build ./cmd/tracker)")
        return 0
    a.tracker_bin = a.tracker_bin.resolve()
    a.build = a.build.resolve()
    exes = {"ds": find_exe(a.build, "WinBoloDS"),
            "host": find_exe(a.build, "WinBoloBotHost"),
            "hl": find_exe(a.build, "WinBoloHeadless")}
    missing = [k for k, v in exes.items() if v is None]
    if missing:
        print("FAIL: not built in %s: %s" % (a.build, ", ".join(missing)))
        return 1
    if a.out is None:
        a.out = Path(tempfile.gettempdir()) / time.strftime("bot_pool_%Y%m%d_%H%M%S")
    a.out = a.out.resolve()
    a.out.mkdir(parents=True, exist_ok=True)

    run = Run(a, exes)
    if run.brain is None:
        print("FAIL: no Brains/GoalHunter/init.lua in %s" % a.build)
        return 1
    print("bot pool test: ports %d..%d, logs in %s" % (a.port, a.port + 29, a.out))
    results = []
    try:
        results = run_checks(run)
    finally:
        run.stop_all()

    print()
    allok = True
    for name, ok in results:
        print("%s: %s" % ("PASS" if ok else "FAIL", name))
        allok = allok and ok
    print("logs: %s" % a.out)
    return 0 if allok and len(results) == 8 else 1


if __name__ == "__main__":
    sys.exit(main())
