#!/usr/bin/env python3
"""Summary of the tier bench, 8v8 and 4v4 (Python 3, stdlib only).

  python summary.py [results_dir ...]

Reads every <game>/final.json and <game>/meta.txt under the given folders
(default: ./results). A folder may hold the games of several machines.

Score of a side = pillboxes it owns + bases it owns (owner = player number;
8v8: players 0-7 are team 1, 8-15 are team 2; 4v4: players 0-3 are team 1,
4-7 are team 2). A pillbox in a tank counts for the tank's owner. The team
size comes from "size" in meta.txt (games before Dec 4 have none: 8v8).

Per map and row: W-L-T of the CHANGED side (the team with the override)
against the other side. Row 00 (control) has no changed side: it shows
team 1 against team 2. A 4v4 map gets its own column (for example
"oil 4v4"); 8v8 games stay in the plain map column.

A second table splits each map and row by round and team size (round 1 =
games 1-10, round 2 = games 11-20, round 3 = Oil Rig games 101 and up,
round 4 = Chew Toy 96 (map key c96) games 101 and up, change place_r=2,
round 5 = Oil Rig 4v4 place_r=2, round 6 = Oil Rig 8v8 place_r=2). The
round comes from "round" in meta.txt when it is there. It shows W-L-T,
win % (W / games), the side split (W-L-T of the changed side when it is
team 1, and when it is team 2), the median end tick with game minutes
(6,000 ticks = 1 min), how many games hit the tick cap (end tick >=
ticklimit in meta.txt), and the wins-losses-ties of team 1 against team 2 (t1-t2). With -teamsides on
Chew Toy 96, team 1 starts on the top 8 starts and team 2 on the bottom 8.
On the control row (00), t1-t2 shows if one start side wins more with no
change. With -quitonwin a game
ends when one team holds all bases, so the end tick is the real game length;
the "reason" field of final.json can still say tick_limit.

Class of a row over the maps (W > L on a map = better, W < L = worse):
  KEEP  = better on at least one map, worse on none
  STUDY = better on one map, worse on another
  DROP  = better on none, worse on at least one
  EVEN  = better on none, worse on none
"""
import json
import os
import sys

MAP_ORDER = ["oil", "bob", "chew", "c96"]
ROW_NAMES = {
    "00": "control", "01": "dij_short=400:dij_long=25", "02": "scan_step=45",
    "03": "pp_spread=50", "04": "ttl_mult=4", "05": "eval_iv=5",
    "06": "wsim=false", "07": "place_r=2", "08": "tank_step=45",
    "09": "dbl_spread=25:dbl_split=50", "10": "pt2_eval=old",
    "11": "pt2_angle_step=2", "12": "capture_route=off",
}


def read_meta(path):
    meta = {}
    with open(path, errors="replace") as f:
        for line in f:
            if "=" in line:
                k, v = line.rstrip("\r\n").split("=", 1)
                meta[k] = v
    return meta


def team_of(owner, size):
    """Team 1 = players 0..size-1, team 2 = size..2*size-1, else 0."""
    try:
        o = int(owner)
    except (TypeError, ValueError):
        return 0
    if 0 <= o < size:
        return 1
    if size <= o < 2 * size:
        return 2
    return 0  # neutral


def scores(final, size):
    s = {1: 0, 2: 0}
    for key in ("pillboxes", "bases"):
        for item in final.get(key) or []:
            t = team_of(item.get("owner"), size)
            if t:
                s[t] += 1
    return s


def round_of(mkey, game):
    if mkey == "c96":
        return 4    # round 4: Chew Toy 96, place_r=2
    if game <= 10:
        return 1
    if game <= 20:
        return 2
    if game >= 101:
        return 3
    return 0


def median(xs):
    xs = sorted(xs)
    n = len(xs)
    if not n:
        return None
    return xs[n // 2] if n % 2 else (xs[n // 2 - 1] + xs[n // 2]) // 2


def find_games(roots):
    for root in roots:
        for dirpath, _dirs, files in os.walk(root):
            if "final.json" in files and "meta.txt" in files:
                yield dirpath


def main(argv):
    here = os.path.dirname(os.path.abspath(__file__))
    roots = argv[1:] or [os.path.join(here, "results")]
    cells = {}      # (map, row) -> [W, L, T]
    rcells = {}     # (map, row, round) -> {"wlt": [W, L, T], "ticks": [], "cap": n}
    seen = {}       # job -> dir, to catch the same game twice
    problems = []
    n = 0
    for gdir in sorted(find_games(roots)):
        meta = read_meta(os.path.join(gdir, "meta.txt"))
        job = meta.get("job", os.path.basename(gdir))
        if job in seen:
            problems.append("%s: same job also in %s; this copy not counted" % (gdir, seen[job]))
            continue
        try:
            with open(os.path.join(gdir, "final.json"), encoding="utf-8") as f:
                final = json.load(f)
        except (OSError, ValueError) as e:
            problems.append("%s: final.json unreadable (%s)" % (gdir, e))
            continue
        seen[job] = gdir
        mkey, row = meta.get("map", "?"), meta.get("row", "?")
        try:
            size = int(meta.get("size", "8"))
        except ValueError:
            size = 8
        mcol = mkey if size == 8 else "%s %dv%d" % (mkey, size, size)
        changed = int(meta.get("changed_team", "0") or 0)
        if row != "00" and changed not in (1, 2):
            problems.append("%s: row %s but changed_team=%s; not counted" % (gdir, row, changed))
            continue
        try:
            seen_n = int(meta.get("override_lines", str(size)))
        except ValueError:
            seen_n = size
        if row != "00" and seen_n < size:
            problems.append("%s: override seen on %d bots, want %d; not counted"
                            % (gdir, seen_n, size))
            continue
        s = scores(final, size)
        me = changed if changed in (1, 2) else 1   # control: team 1
        diff = s[me] - s[3 - me]
        c = cells.setdefault((mcol, row), [0, 0, 0])
        res = 0 if diff > 0 else 1 if diff < 0 else 2
        c[res] += 1
        try:
            rnd = int(meta["round"]) if meta.get("round") else \
                round_of(mkey, int(meta.get("game", "0")))
        except ValueError:
            rnd = 0
        rc = rcells.setdefault((mkey, size, row, rnd), {"wlt": [0, 0, 0], "ticks": [], "cap": 0,
                                                     "t12": [0, 0, 0],
                                                     "side": {1: [0, 0, 0], 2: [0, 0, 0]}})
        rc["wlt"][res] += 1
        if changed in (1, 2):
            rc["side"][changed][res] += 1
        d12 = s[1] - s[2]
        rc["t12"][0 if d12 > 0 else 1 if d12 < 0 else 2] += 1
        try:
            tick = int(final.get("tick"))
        except (TypeError, ValueError):
            tick = None
        if tick is not None:
            rc["ticks"].append(tick)
            try:
                cap = int(meta.get("ticklimit", "0"))
            except ValueError:
                cap = 0
            if cap and tick >= cap:
                rc["cap"] += 1
        n += 1

    mcols = {k[0] for k in cells}
    maps = []
    for m in MAP_ORDER:
        maps += sorted(c for c in mcols if c.split(" ")[0] == m)
    maps += sorted(mcols - set(maps))
    rows = sorted({k[1] for k in cells})
    print("Games read: %d" % n)
    print("W-L-T of the changed side (control: team 1 vs team 2). Score = pills + bases.\n")
    w = 28
    print("%-3s %-*s " % ("row", w, "change") + " ".join("%-10s" % m for m in maps) + " class")
    for row in rows:
        parts, better, worse = [], 0, 0
        for m in maps:
            c = cells.get((m, row))
            if c is None:
                parts.append("%-10s" % "-")
                continue
            parts.append("%-10s" % ("%d-%d-%d" % tuple(c)))
            if c[0] > c[1]:
                better += 1
            elif c[0] < c[1]:
                worse += 1
        if row == "00":
            cls = "(control)"
        elif better and not worse:
            cls = "KEEP"
        elif better and worse:
            cls = "STUDY"
        elif worse:
            cls = "DROP"
        else:
            cls = "EVEN"
        print("%-3s %-*s " % (row, w, ROW_NAMES.get(row, "?")) + " ".join(parts) + " " + cls)
    print("\nBy round and size: W-L-T of the changed side (control: team 1 vs"
          " team 2),\nwin% = W / games, side split = W-L-T of the changed"
          " side when it is team 1\n(chg=t1) and when it is team 2 (chg=t2),"
          " median end tick (game minutes),\ngames at the tick cap, and t1-t2"
          " = team 1 vs team 2 wins-losses-ties\n(c96: team 1 = top starts,"
          " team 2 = bottom starts).\n")
    print("%-5s %-4s %-3s %-14s %-5s %5s %-11s %-5s %-11s %-11s %-20s %-8s %s" % (
        "map", "size", "row", "change", "round", "games", "W-L-T", "win%",
        "chg=t1", "chg=t2", "median end tick", "at cap", "t1-t2"))
    morder = {m: i for i, m in enumerate(MAP_ORDER)}
    for (m, size, row, rnd) in sorted(
            rcells, key=lambda k: (morder.get(k[0], 99), k[0], k[3], k[1], k[2])):
        rc = rcells[(m, size, row, rnd)]
        games = sum(rc["wlt"])
        med = median(rc["ticks"])
        medtxt = "-" if med is None else "%d (%d min)" % (med, round(med / 6000.0))
        winp = "%.1f" % (100.0 * rc["wlt"][0] / games) if games else "-"
        sides = ["%d-%d-%d" % tuple(rc["side"][t]) if sum(rc["side"][t]) else "-"
                 for t in (1, 2)]
        print("%-5s %-4s %-3s %-14s %-5s %5d %-11s %-5s %-11s %-11s %-20s %-8s %s" % (
            m, "%dv%d" % (size, size), row, ROW_NAMES.get(row, "?")[:14],
            rnd or "?", games,
            "%d-%d-%d" % tuple(rc["wlt"]), winp, sides[0], sides[1], medtxt,
            "%d/%d" % (rc["cap"], len(rc["ticks"])), "%d-%d-%d" % tuple(rc["t12"])))
    if problems:
        print("\nProblems:")
        for p in problems:
            print("  " + p)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
