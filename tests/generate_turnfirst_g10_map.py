#!/usr/bin/env python3
"""
Generate the FAST_APPROACH_TURN_FIRST arena map
(tests/scenario/maps/turnfirst_g10_{off,on}.map).

Open grass, x 106..146 and y 106..146 (midpoint 126, so mapRead's recenter
is a no-op). One deep-sea pond for the start at (126,140). No pills and no
bases in the file: the script adds the one pill.

In the north, the Oil Rig squares x 107..139, y 107..125 round pill #2
(128,113) as they were in hvm8 g10 at engine tick 5500 (brain t=2750, p1
right after its swerve), copied from that session's brainrec.btr with
gh_util_tests/tools/btr_state.py, at the same coordinates. '.' is outside
the Oil Rig (deep sea there).

Usage: python tests/generate_turnfirst_g10_map.py <output.map> [<output.map> ...]
"""
import struct
import sys

sys.path.insert(0, __file__.rsplit("/", 1)[0] if "/" in __file__ else ".")
from generate_take_cover_map import encode_map_runs, MAP_SIZE, DEEP_SEA, GRASS  # noqa: E402

PONDS = [(126, 140)]
X0, Y0 = 107, 107
# Terrain codes in hex (4 road, 5 forest, 6 rubble, 7 grass, 0 building,
# 8 shot building); '.' deep sea.
WINDOW = [
    "......555555555555505555555555555",
    "......555555577555505555555555577",
    "......574755555755505555555557477",
    "......444475555777557557555554444",
    ".....4444444444444444444444444444",
    "....44444444444444444444444444444",
    "555444444444444664444444444444444",
    "557444444444444444577444444444444",
    "554444444444444444555444444444444",
    "555444444444444444755444444444444",
    "555744444444444444555444444444444",
    "555544444444444444755444444444444",
    "555544444444444444555444444444440",
    "555544444444444444555444444444448",
    "555544444444444444555444444444446",
    "555544444444444444555444444444444",
    "555544444444444444555444444444444",
    "555544444444444440444044444444444",
    "555544455555555554444455555555554",
]


def main():
    t = [[DEEP_SEA] * MAP_SIZE for _ in range(MAP_SIZE)]
    for y in range(106, 147):
        for x in range(106, 147):
            t[y][x] = GRASS
    for j, row in enumerate(WINDOW):
        for i, ch in enumerate(row):
            t[Y0 + j][X0 + i] = DEEP_SEA if ch == "." else int(ch, 16)
    for (x, y) in PONDS:
        t[y][x] = DEEP_SEA
    starts = [(x, y, 0) for (x, y) in PONDS]
    data = bytearray(b"BMAPBOLO")
    data += struct.pack("BBBB", 1, 0, 0, len(starts))
    for s in starts:
        data += struct.pack("BBB", *s)
    data += encode_map_runs(t)
    for out in sys.argv[1:]:
        with open(out, "wb") as f:
            f.write(data)
        print("wrote", out, len(data))


if __name__ == "__main__":
    main()
