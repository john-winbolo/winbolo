#!/usr/bin/env python3
"""Post-match aggregates for the GoalHunter build design.

    python scripts/build_stats.py build/debug_sessions/<session> [bot ...]

Reads print2_bot<N>.log (-brain-debug). A finished block holds
print2_bot<N>.log.zst instead (older builds wrote .gz), or both: the
compressed part is read first. A .zst file needs the Python "zstandard"
package or the "zstd" program on PATH. Per bot and totals:
  * panic builds, and how many fired with NO enemy within 15, NO shell within
    3 and NO angry pill covering us (should be 0 -- the bug the design fixes)
  * offensive builds, vetoes (a veto with both distances > 8 = veto broken)
  * dispatches by trigger reason (vuln / imdanger / coverage / close)
  * give-ups by reason
  * spacing class at placement time (clear should dominate, orthogonal rare)
  * placement trips: set/ended by reason; harvest set / resumed / dropped by reason
"""
import re, sys, glob, os, gzip, io, shutil, subprocess
from collections import Counter, defaultdict

RE_T = re.compile(r"\bt=(\d+)")

def zst_text(p):
    """The text of a .zst log (zstd with a window of up to 128 MiB)."""
    try:
        import zstandard
    except ImportError:
        zstandard = None
    if zstandard is not None:
        with open(p, "rb") as f:
            d = zstandard.ZstdDecompressor(max_window_size=1 << 27)
            with d.stream_reader(f) as r:
                data = r.read()
    else:
        exe = shutil.which("zstd")
        if exe is None:
            sys.exit(p + ": reading a .zst log needs the Python 'zstandard' "
                     "package or the 'zstd' program")
        data = subprocess.run([exe, "-dc", "--long=27", p], check=True,
                              stdout=subprocess.PIPE).stdout
    return data.decode("utf-8", errors="replace")

def log_lines(path):
    """Lines of <path>.zst, <path>.gz, then <path>, whichever exist."""
    for p in (path + ".zst", path + ".gz", path):
        if not os.path.isfile(p):
            continue
        if p.endswith(".zst"):
            f = io.StringIO(zst_text(p))
        elif p.endswith(".gz"):
            f = gzip.open(p, "rt", encoding="utf-8", errors="replace")
        else:
            f = open(p, encoding="utf-8", errors="replace")
        with f:
            for line in f:
                yield line

def parse(path):
    st = defaultdict(Counter)
    last_scores = {}          # tick -> dict of imdanger facts
    for line in log_lines(path):
        msg = line.rstrip("\n").split("\t")[-1]
        msg = re.sub(r"^\[[\d.]+ms\] ", "", msg)
        m = RE_T.search(msg)
        t = int(m.group(1)) if m else None
        if msg.startswith("       imdanger="):
            # odds(... ; Ne Na Nskip), shells{..}(N near), expo{..}(pill_at=X)
            sh = re.search(r"shells\{[^}]*\}\((\d+) near\)", msg)
            od = re.search(r"; (\d+)e (\d+)a (\d+)skip", msg)
            ex = re.search(r"expo\{([+-][\d.]+)\}", msg)
            last_scores["cur"] = {
                "shells": int(sh.group(1)) if sh else 0,
                "enemies": int(od.group(1)) if od else 0,
                "expo": float(ex.group(1)) if ex else 0.0,
            }
        elif msg.startswith("BUILD_TRIGGER"):
            kind = re.search(r"kind=(\w+)", msg).group(1)
            st["build_trigger"][kind] += 1
            if kind == "panic":
                s = last_scores.get("cur", {})
                if s.get("enemies", 0) == 0 and s.get("shells", 0) == 0 and s.get("expo", 0.0) >= 0.0:
                    st["panic_no_threat"]["count"] += 1
                    st["panic_no_threat_ticks"][t] += 1
        elif msg.startswith("BUILD_VETO"):
            st["veto"]["offensive"] += 1
            ds = float(re.search(r"d_self=([\d.]+)", msg).group(1))
            de = float(re.search(r"d_enemy=([\d.]+)", msg).group(1))
            if ds > 8 or de > 8:
                st["veto_out_of_range"]["count"] += 1
        elif msg.startswith("DISPATCH t="):
            st["dispatch"][re.search(r"reason=(\w+)", msg).group(1)] += 1
        elif msg.startswith("PLACE_GIVEUP"):
            st["giveup"][re.search(r"reason=(\w+)", msg).group(1)] += 1
        elif msg.startswith("SPACING"):
            cls = re.search(r"class=(\w+)", msg).group(1)
            src = "emergency" if "(emergency search)" in msg else "guard_spot"
            st["spacing_" + src][cls] += 1
        elif msg.startswith("HARVEST_SET"):
            st["harvest"]["set"] += 1
        elif msg.startswith("HARVEST_RESUME"):
            st["harvest"]["resume"] += 1
        elif msg.startswith("HARVEST_DROP"):
            st["harvest_drop"][re.search(r"reason=(\w+)", msg).group(1)] += 1
        elif msg.startswith("PLACE_TRIP_SET"):
            st["trip_set"][re.search(r"origin=(\w+)", msg).group(1)] += 1
        elif msg.startswith("PLACE_TRIP_END"):
            st["trip_end"][re.search(r"reason=(\w+)", msg).group(1)] += 1
    return st

def show(name, st):
    print(f"== {name}")
    def row(label, c):
        if not c: print(f"  {label:<22} -"); return
        print(f"  {label:<22} " + "  ".join(f"{k}={v}" for k, v in sorted(c.items(), key=lambda kv: (-kv[1], str(kv[0])))))
    row("build triggers", st["build_trigger"])
    n = st["panic_no_threat"]["count"]
    print(f"  {'panic w/ no threat':<22} {n}" + (f"  ticks={sorted(st['panic_no_threat_ticks'])[:10]}" if n else "   (0 = good)"))
    row("offensive vetoes", st["veto"])
    print(f"  {'veto out of range':<22} {st['veto_out_of_range']['count']}   (0 = good)")
    row("dispatch by trigger", st["dispatch"])
    row("give-ups", st["giveup"])
    row("spacing guard-spot", st["spacing_guard_spot"])
    row("spacing emergency", st["spacing_emergency"])
    row("trips set (origin)", st["trip_set"])
    row("trips ended", st["trip_end"])
    row("harvest", st["harvest"])
    row("harvest drops", st["harvest_drop"])

def main():
    if len(sys.argv) < 2:
        print(__doc__); sys.exit(1)
    d = sys.argv[1]
    bots = sys.argv[2:]
    logs = sorted(set(glob.glob(os.path.join(d, "print2_bot*.log"))) |
                  {g[:-3] for g in glob.glob(os.path.join(d, "print2_bot*.log.gz"))} |
                  {g[:-4] for g in glob.glob(os.path.join(d, "print2_bot*.log.zst"))})
    if bots:
        logs = [l for l in logs if re.search(r"bot(\d+)\.log$", l).group(1) in bots]
    total = defaultdict(Counter)
    for l in logs:
        st = parse(l)
        show(os.path.basename(l), st)
        for k, c in st.items():
            total[k].update(c)
    if len(logs) > 1:
        show("TOTAL", total)

if __name__ == "__main__":
    main()
