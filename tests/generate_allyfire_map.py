#!/usr/bin/env python3
"""
Generate the ally fire lane arena map (tests/scenario/maps/allyfire_a_*.map).

Open grass, x 106..146 and y 106..146 (midpoint 126, so mapRead's recenter
is a no-op). Two one-tile deep-sea ponds for the starts: (126,140) for our
bot and (120,140) for the stand-in human ally. One base at (130,140),
neutral in the file (the script hands it to our bot). No pillboxes: the
script adds them (tests/scenario/allyfire_a_on.scenario.lua).

Usage: python tests/generate_allyfire_map.py <output.map>
"""
import struct
import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0] if "/" in __file__ else ".")
from generate_take_cover_map import encode_map_runs, MAP_SIZE, DEEP_SEA, GRASS  # noqa: E402

PONDS = [(126, 140), (120, 140)]
BASES = [(130, 140, 0xFF, 90, 90, 90)]


def main():
    out = sys.argv[1]
    t = [[DEEP_SEA] * MAP_SIZE for _ in range(MAP_SIZE)]
    for y in range(106, 147):
        for x in range(106, 147):
            t[y][x] = GRASS
    for (x, y) in PONDS:
        t[y][x] = DEEP_SEA
    starts = [(x, y, 0) for (x, y) in PONDS]
    with open(out, "wb") as f:
        f.write(b"BMAPBOLO")
        f.write(struct.pack("BBBB", 1, 0, len(BASES), len(starts)))
        for b in BASES:
            f.write(struct.pack("BBBBBB", *b))
        for s in starts:
            f.write(struct.pack("BBB", *s))
        f.write(encode_map_runs(t))
    print("wrote", out)


if __name__ == "__main__":
    main()
