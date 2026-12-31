#!/usr/bin/env python3
"""
Generate the rescue-round-own-pill arena map
(tests/scenario/maps/rescue_round_pill_{on,off}.map).

Open grass, x 106..146 and y 106..146 (midpoint 126, so mapRead's recenter
is a no-op). One deep-sea pond for the start at (126,140) and one base at
(130,140), neutral in the file (the script hands it to our bot).

In the middle, the 11x11 squares round the g47 standstill (hvm4 g47,
Bobs Country Bunker, p0, 16.8 min), copied from the map file and moved so
that the builder's square is (126,120):
  builder (126,120)  our pill (126,121)  tank (126,122)  our pill (127,122)
with forest all round. The pill squares are grass here: the script adds the
pills. The builder's square is forest, so the script can send him to cut it.

Usage: python tests/generate_rescue_round_pill_map.py <output.map>
"""
import struct
import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0] if "/" in __file__ else ".")
from generate_take_cover_map import encode_map_runs, MAP_SIZE, DEEP_SEA, GRASS  # noqa: E402

BUILDING, ROAD, FOREST = 0, 4, 5
PONDS = [(126, 140)]
BASES = [(130, 140, 0xFF, 90, 90, 90)]

# Bobs Country Bunker.map, file squares x 138..148, y 119..129. File (143,123)
# (game (141,127), the builder) lands on (126,120): arena = file + (-17, -3).
WINDOW = [
    "B=====.TTTT",
    "==...=.TTTT",
    "##...=.....",
    ".....======",
    ".TTT......T",
    "TTTTT@TTTTT",
    "TTTTT.TTTTT",
    "TTT....TTTT",
    "TTT##....TT",
    "...######.T",
    "#TTTTTT##..",
]
CODE = {"=": ROAD, ".": GRASS, "T": FOREST, "#": BUILDING, "@": GRASS, "B": GRASS}
BUILDER = (126, 120)


def main():
    out = sys.argv[1]
    t = [[DEEP_SEA] * MAP_SIZE for _ in range(MAP_SIZE)]
    for y in range(106, 147):
        for x in range(106, 147):
            t[y][x] = GRASS
    for j, row in enumerate(WINDOW):
        for i, ch in enumerate(row):
            t[116 + j][121 + i] = CODE[ch]
    t[BUILDER[1]][BUILDER[0]] = FOREST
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
