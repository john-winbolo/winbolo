#!/usr/bin/env python3
"""Writes swatch.map: wide fields of each ground the Miniature skin's 2D
sprites take their surfaces from, for mini_shot to draw from straight above.
make_swatch.py out.map  (prints the layout; origin OX, OY)

  grass      x 2..17   y 2..17      swamp     x 20..35  y 2..17
  rubble     x 38..53  y 2..17      forest    x 56..71  y 2..17
  river      x 2..17   y 20..35     deep sea  x 21..34  y 21..34 (river ring)
  road field x 38..53  y 20..35     buildings x 56..71  y 20..35
  craters and shot buildings, single and in groups, along y 39..44
  a two-wide road and a one-wide road across grass, y 47..55
  river two wide and one wide, with a bridge, x 56..71 y 39..55
  a five by five patch of craters, x 3..7 y 59..63, for the pieces
  craters join with
"""
import struct
import sys

W = 76
OX, OY = 90, 90
g = [['.'] * W for _ in range(W)]


def fill(x0, y0, x1, y1, c):
    for y in range(y0, y1 + 1):
        for x in range(x0, x1 + 1):
            g[y][x] = c


fill(20, 2, 35, 17, 's')
fill(38, 2, 53, 17, 'u')
fill(56, 2, 71, 17, 'f')
fill(2, 20, 17, 35, 'w')
fill(20, 20, 35, 35, 'w')
fill(21, 21, 34, 34, 'd')
fill(38, 20, 53, 35, 'r')
fill(56, 20, 71, 35, 'x')
# single features on grass
for i, c in enumerate("chcchh"):
    g[40][3 + 4 * i] = c
fill(28, 39, 30, 41, 'c')
fill(33, 39, 35, 41, 'h')
fill(38, 39, 41, 41, 'u')
# roads
for x in range(2, 50):
    g[48][x] = 'r'
for x in range(2, 50):
    g[52][x] = 'r'
    g[53][x] = 'r'
for y in range(45, 58):
    g[y][25] = 'r'
# a patch of craters joined into one hollow
fill(3, 59, 7, 63, 'c')
# rivers with a bridge
for y in range(39, 58):
    g[y][60] = 'w'
    g[y][66] = 'w'
    g[y][67] = 'w'
for x in range(56, 72):
    g[48][x] = 'r'


def code(c):
    return {'x': 0, 'w': 1, 's': 2, 'c': 3, 'r': 4, 'f': 5, 'u': 6, '.': 7, 'h': 8, 'b': 9}[c]


pills, bases = [], []
start = (10, 10)
out = bytearray(b'BMAPBOLO')
out += bytes([1, len(pills), len(bases), 1])
out += bytes([OX + start[0], OY + start[1], 0])
for y in range(W):
    x = 0
    while x < W:
        if g[y][x] == 'd':
            x += 1
            continue
        x0 = x
        while x < W and g[y][x] != 'd':
            x += 1
        span = [code(c) for c in g[y][x0:x]]
        nib = []
        for k in range(0, len(span), 8):
            part = span[k:k + 8]
            nib.append(len(part) - 1)
            nib += part
        if len(nib) % 2:
            nib.append(0)
        data = bytes((nib[i] << 4) | nib[i + 1] for i in range(0, len(nib), 2))
        out += bytes([len(data) + 4, OY + y, OX + x0, OX + x]) + data
out += bytes([4, 0xff, 0xff, 0xff])
open(sys.argv[1], 'wb').write(out)
for r in g:
    print(''.join(r))
