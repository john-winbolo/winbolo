#!/usr/bin/env python3
"""Summary of the 8v8 tier bench (Python 3, stdlib only).

  python summary.py [results_dir ...]

Reads every <game>/final.json and <game>/meta.txt under the given folders
(default: ./results). A folder may hold the games of several machines.

Score of a side = pillboxes it owns + bases it owns (owner = player number;
players 0-7 are team 1, 8-15 are team 2). A pillbox in a tank counts for
the tank's owner.

Per map and row: W-L-T of the CHANGED side (the team with the override)
against the other side. Row 00 (control) has no changed side: it shows
team 1 against team 2.

Class of a row over the maps (W > L on a map = better, W < L = worse):
  KEEP  = better on at least one map, worse on none
  STUDY = better on one map, worse on another
  DROP  = better on none, worse on at least one
  EVEN  = better on none, worse on none
"""
import json
import os
import sys

MAP_ORDER = ["oil", "bob", "chew"]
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


def team_of(owner):
    try:
        o = int(owner)
    except (TypeError, ValueError):
        return 0
    if 0 <= o <= 7:
        return 1
    if 8 <= o <= 15:
        return 2
    return 0  # neutral


def scores(final):
    s = {1: 0, 2: 0}
    for key in ("pillboxes", "bases"):
        for item in final.get(key) or []:
            t = team_of(item.get("owner"))
            if t:
                s[t] += 1
    return s


def find_games(roots):
    for root in roots:
        for dirpath, _dirs, files in os.walk(root):
            if "final.json" in files and "meta.txt" in files:
                yield dirpath


def main(argv):
    here = os.path.dirname(os.path.abspath(__file__))
    roots = argv[1:] or [os.path.join(here, "results")]
    cells = {}      # (map, row) -> [W, L, T]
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
            with open(os.path.join(gdir, "final.json")) as f:
                final = json.load(f)
        except (OSError, ValueError) as e:
            problems.append("%s: final.json unreadable (%s)" % (gdir, e))
            continue
        seen[job] = gdir
        mkey, row = meta.get("map", "?"), meta.get("row", "?")
        changed = int(meta.get("changed_team", "0") or 0)
        if row != "00" and changed not in (1, 2):
            problems.append("%s: row %s but changed_team=%s; not counted" % (gdir, row, changed))
            continue
        try:
            seen_n = int(meta.get("override_lines", "8"))
        except ValueError:
            seen_n = 8
        if row != "00" and seen_n < 8:
            problems.append("%s: override seen on %d bots, want 8; not counted" % (gdir, seen_n))
            continue
        s = scores(final)
        me = changed if changed in (1, 2) else 1   # control: team 1
        diff = s[me] - s[3 - me]
        c = cells.setdefault((mkey, row), [0, 0, 0])
        c[0 if diff > 0 else 1 if diff < 0 else 2] += 1
        n += 1

    maps = [m for m in MAP_ORDER if any(k[0] == m for k in cells)]
    maps += sorted({k[0] for k in cells} - set(MAP_ORDER))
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
    if problems:
        print("\nProblems:")
        for p in problems:
            print("  " + p)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
