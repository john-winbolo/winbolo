#!/usr/bin/env python3
"""Writes hive.map, a small Bolo map for close pictures of the buildings:
an L-shaped block (an inside corner), a block with a wall running out of it
(a house beside a duct) and a T, a lone house and a short row, a big block
with half buildings along its edge, and a wall broken by a half building and
rubble. Squares from (OX, OY). make_hive_map.py out.map"""
import sys

W = 30
OX, OY = 110, 110
g = [['.'] * W for _ in range(W)]


def paint(x, y, rows):
    for j, r in enumerate(rows):
        for i, c in enumerate(r):
            if c != ' ':
                g[y + j][x + i] = c


paint(3, 3, ["xxxxxx",
             "xxxxxx",
             "xxxxxx",
             "xxx",
             "xxx",
             "xxx"])
paint(12, 3, ["xxxxxxxxx",
              "xx    x",
              "      x",
              "      x",
              "      x",
              "      x"])
g[4][23] = 'x'
paint(23, 7, ["xx"])
paint(10, 10, ["xxhxx",
               "xxxxx",
               "xxxxh",
               "xxxxx"])
paint(3, 16, ["xxxhxuxx"])
for x in range(2, 28):
    g[14][x] = 'r'
for y in range(2, 28):
    g[y][9] = 'r'
pills = []
bases = []
start = (16, 15)


def code(c):
    return {'x': 0, 'w': 1, 's': 2, 'c': 3, 'r': 4, 'f': 5, 'u': 6, '.': 7, 'h': 8, 'b': 9}[c]


out = bytearray(b'BMAPBOLO')
out += bytes([1, len(pills), len(bases), 1])
out += bytes([OX + start[0], OY + start[1], 0])
for y in range(W):
    x0 = 0
    span = [code(c) for c in g[y]]
    nib = []
    for k in range(0, len(span), 8):
        part = span[k:k + 8]
        nib.append(len(part) - 1)
        nib += part
    if len(nib) % 2:
        nib.append(0)
    data = bytes((nib[i] << 4) | nib[i + 1] for i in range(0, len(nib), 2))
    out += bytes([len(data) + 4, OY + y, OX + x0, OX + W]) + data
out += bytes([4, 0xff, 0xff, 0xff])
open(sys.argv[1], 'wb').write(out)
for r in g:
    print(''.join(r))
