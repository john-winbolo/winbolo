#!/usr/bin/env python3
"""
Generate the blitz standoff safety arenas (HELM, Andrew Dec 8 2026):

  tests/scenario/maps/blitz_safety_S1.map  commander gives a blitz up: no safe standoff
  tests/scenario/maps/blitz_safety_S2.map  re-check on the way: an enemy tank comes near
  tests/scenario/maps/blitz_safety_S3.map  a soldier with no safe spot leaves the blitz
  tests/scenario/maps/blitz_safety_S4.map  a wall stops the cover pill's shell: blitz goes on

The scenario scripts (tests/scenario/blitz_safety_S*.scenario.lua) read the
pills' squares off the map at run time, so only this file holds the layout.

THE SHAPE (all scenes). Deep sea everywhere except:
  - the PAD, grass, x = PAD_X0..PAD_X1, where our two tanks start. Two
    one-square deep-sea ponds on it are the start squares (starts.c wants a
    deep-sea start); the script puts the tanks on grass and fills the ponds.
    Our base (full stock) is on the pad, far from the action.
  - a BRIDGE of grass, three squares wide, from the pad east to the target
    pill's island.
  - the ISLAND, a grass disc of radius ISLAND_R round the target pill T.
    Standoff spots off land are not used (STANDOFF_NO_WATER), so the island
    is the whole set of places a tank can shoot T from.
  - the enemy's own pad, far east, where the enemy tank starts and stays in
    its boat (it only owns the pills; the S2 and S3 scripts move it).
Map pill 1 is always T. The y extent is 126 +- 7, so the loader's recenter
(bolo_map.c: only when both x and y are off centre) leaves the map alone.

THE SCENES (squares relative to T):
  S1  two cover pills, Q1 (0,-2) and Q2 (+2,0), island radius 7. Every
      island square 3.5 to 7.5 from any of the three pills is in fire range
      (8) of another of them with a clear shot, so no pill of the three has a
      safe standoff (tools model in the arena notes).
  S2  T alone, island radius 7 (the script moves the enemy tank in).
  S3  the S4 layout. The commander's west standoff for T is behind the wall
      (safe); the clash rule keeps the soldier off the squares beside it, and
      every other square in reach of T is in Q1's or Q2's fire with a clear
      shot, so the soldier finds no safe spot and leaves.
  S4  S1 plus a 2x2 wall WNW of T that stops Q1's and Q2's shells to the
      squares just west of T: T has safe standoffs again.

Run from the repository root:
    python tests/generate_blitz_safety_maps.py
"""
import math
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from generate_lgm_wallshot_map import encode_map_runs  # noqa: E402

GRASS = 7
BUILDING = 0
MAP_SIZE = 256
NOBODY = 0xFF

T = (140, 126)            # the target pill
CY = 126
PAD_X0, PAD_X1 = 104, 114
PAD_HALF = 6              # pad rows CY-6..CY+6
PONDS = [(106, 123), (106, 129)]
OUR_BASE = (109, 126, NOBODY, 90, 40, 40)
FOE_PAD = (170, 126)      # enemy start pond in the middle of a 3x3 pad
ISLAND_R = 7

SCENES = {
    "S1": dict(cover=[(0, -2), (2, 0)], walls=[]),
    "S2": dict(cover=[], walls=[]),
    "S3": None,               # the S4 layout (filled in below)
    # S4: a wall west-north-west of T. Q1 (0,-2) and Q2 (+2,0) cannot shell
    # the squares behind it; T itself still can (the wall is off T's line to
    # the west standoffs).
    "S4": dict(cover=[(0, -2), (2, 0)],
               walls=[(-2, -3), (-2, -2), (-3, -2), (-3, -3)]),
}
SCENES["S3"] = SCENES["S4"]


def build(scene):
    cfg = SCENES[scene]
    t = [[None] * MAP_SIZE for _ in range(MAP_SIZE)]
    for y in range(CY - PAD_HALF, CY + PAD_HALF + 1):
        for x in range(PAD_X0, PAD_X1 + 1):
            t[y][x] = GRASS
    for y in range(CY - 1, CY + 2):
        for x in range(PAD_X1, T[0]):
            t[y][x] = GRASS
    for y in range(T[1] - ISLAND_R, T[1] + ISLAND_R + 1):
        for x in range(T[0] - ISLAND_R, T[0] + ISLAND_R + 1):
            if math.hypot(x - T[0], y - T[1]) <= ISLAND_R + 0.01:
                t[y][x] = GRASS
    for y in range(FOE_PAD[1] - 1, FOE_PAD[1] + 2):
        for x in range(FOE_PAD[0] - 1, FOE_PAD[0] + 2):
            t[y][x] = GRASS
    for dx, dy in cfg["walls"]:
        t[T[1] + dy][T[0] + dx] = BUILDING
    for px, py in PONDS + [FOE_PAD]:
        t[py][px] = None
    # owner nobody, armour 15, speed 50; the script hands them to the enemy
    pills = [(T[0], T[1], NOBODY, 15, 50)]
    for dx, dy in cfg["cover"]:
        pills.append((T[0] + dx, T[1] + dy, NOBODY, 15, 50))
    bases = [OUR_BASE]
    starts = [(PONDS[0][0], PONDS[0][1], 4), (PONDS[1][0], PONDS[1][1], 4),
              (FOE_PAD[0], FOE_PAD[1], 12)]
    out = bytearray(b"BMAPBOLO")
    out += struct.pack("BBBB", 1, len(pills), len(bases), len(starts))
    for p in pills:
        out += struct.pack("BBBBB", *p)
    for b in bases:
        out += struct.pack("BBBBBB", *b)
    for s in starts:
        out += struct.pack("BBB", *s)
    out += encode_map_runs(t)
    ys = [y for y in range(MAP_SIZE) for x in range(MAP_SIZE) if t[y][x] is not None]
    assert (min(ys) + max(ys)) // 2 == CY, "y extent off centre: the loader would move the map"
    return bytes(out)


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    for scene in sorted(SCENES):
        path = os.path.join(here, "scenario", "maps", "blitz_safety_%s.map" % scene)
        with open(path, "wb") as f:
            f.write(build(scene))
        print("wrote", path)


if __name__ == "__main__":
    main()
