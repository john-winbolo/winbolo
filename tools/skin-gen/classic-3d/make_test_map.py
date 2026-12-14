#!/usr/bin/env python3
"""make_test_map.py out.map out.png: a small Bolo map of building shapes for
the buildings' pictures, and the same map drawn in the classic 2D tiles.

  x building, h half building, r road, . grass; square (0,0) of the drawing
  is map square (OX, OY).

The map: a lone building; a straight run each way; an L; a T; a cross; a
filled 3x3 block, with a line running out of the middle of its east side
and one running west out of its north west square in line with its north
side; two more half buildings in a line (where the 3D view breaks a wall)
and alone, and one against the block's south side.

The picture draws each square as the 2D view does: building squares by
screencalc.c's building rule (screenCalcBuilding, ported below), half
buildings, grass and road from data/tile.bmp, 16 pixels to a square, then
enlarged."""
import sys
from PIL import Image

W, H = 32, 24
OX, OY = 110, 110
g = [['.'] * W for _ in range(H)]


def paint(x, y, rows):
    for j, r in enumerate(rows):
        for i, c in enumerate(r):
            if c != ' ':
                g[y + j][x + i] = c


paint(3, 3, ["x"])                                   # lone
paint(6, 3, ["xxxxx"])                               # straight east-west
paint(3, 6, ["x", "x", "x", "x", "x"])               # straight north-south
paint(13, 3, ["xxxxx", "x", "x", "x"])               # L
paint(21, 3, ["xxxxx", "  x", "  x", "  x"])         # T
paint(7, 13, ["  x", "  x", "xxxxx", "  x", "  x"])  # cross
paint(16, 13, ["xxx", "xxx", "xxx"])                 # filled block
paint(19, 14, ["xxx"])                               # line out of its east side
paint(13, 13, ["xxx"])                               # line west from its north west square
paint(17, 16, ["h"])                                 # half building against its south side
paint(24, 13, ["h"])                                 # a lone half building
paint(23, 18, ["xxhxx"])                             # a line broken by a half building
for x in range(1, W - 1):
    g[21][x] = 'r'
start = (16, 20)

CODE = {'x': 0, 'r': 4, '.': 7, 'h': 8}

out = bytearray(b'BMAPBOLO')
out += bytes([1, 0, 0, 1])
out += bytes([OX + start[0], OY + start[1], 0])
for y in range(H):
    span = [CODE[c] for c in g[y]]
    nib = []
    for k in range(0, len(span), 8):
        part = span[k:k + 8]
        nib.append(len(part) - 1)
        nib += part
    if len(nib) % 2:
        nib.append(0)
    data = bytes((nib[i] << 4) | nib[i + 1] for i in range(0, len(nib), 2))
    out += bytes([len(data) + 4, OY + y, OX, OX + W]) + data
out += bytes([4, 0xff, 0xff, 0xff])
open(sys.argv[1], 'wb').write(out)

# ---- the classic 2D tiles ----
import os
TILE_BMP = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', '..', 'data', 'tile.bmp')
sheet = Image.open(TILE_BMP).convert('RGB')
T = 16
# tiles.h places, in squares of the sheet
BUILD = {
    'SINGLE': (6, 1), 'HORZ': (11, 1), 'VERT': (12, 1), 'HORZEND1': (13, 1), 'HORZEND2': (14, 1),
    'VERTEND1': (15, 1), 'VERTEND2': (16, 1), 'SOLID': (17, 1), 'CORNER1': (18, 1), 'CORNER2': (19, 1),
    'CORNER3': (20, 1), 'CORNER4': (21, 1), 'L1': (22, 1), 'L2': (23, 1), 'L3': (24, 1), 'L4': (25, 1),
    'T1': (26, 1), 'T2': (27, 1), 'T3': (28, 1), 'T4': (29, 1), 'CROSS': (30, 1),
    'SIDE1': (0, 2), 'SIDE2': (1, 2), 'SIDE3': (2, 2), 'SIDE4': (3, 2),
    'TWIST1': (20, 2), 'TWIST2': (21, 2), 'MOST1': (22, 2), 'MOST2': (23, 2), 'MOST3': (24, 2), 'MOST4': (25, 2),
}
for k in range(1, 17):
    BUILD['SIDECORN%d' % k] = (3 + k, 2)
HALF = (8, 1)
GRASS = (2, 1)
ROAD_HORZ = (0, 0)


def bld(x, y):
    if x < 0 or y < 0 or x >= W or y >= H:
        return False
    return g[y][x] in 'xh'   # half buildings count as building (screencalc.c)


def calc(x, y):
    aL, a, aR = bld(x - 1, y - 1), bld(x, y - 1), bld(x + 1, y - 1)
    l, r = bld(x - 1, y), bld(x + 1, y)
    bL, b, bR = bld(x - 1, y + 1), bld(x, y + 1), bld(x + 1, y + 1)
    if aL and a and aR and l and r and bL and b and bR: return 'SOLID'
    if r and a and b and l and not aR and not aL and not bR and not bL: return 'CROSS'
    if r and a and b and l and not aR and not aL and not bR and bL: return 'MOST1'
    if r and a and b and l and not aR and aL and not bR and not bL: return 'MOST2'
    if r and a and b and l and not aR and not aL and bR and not bL: return 'MOST3'
    if r and a and b and l and aR and not aL and not bR and not bL: return 'MOST4'
    if aL and a and l and r and bL and b and bR: return 'SIDECORN13'
    if a and aR and l and r and bL and b and bR: return 'SIDECORN14'
    if aL and a and aR and l and r and bL and b: return 'SIDECORN15'
    if aL and a and aR and l and r and b and bR: return 'SIDECORN16'
    if l and r and a and b and aR and bL and not aL and not bR: return 'TWIST1'
    if l and r and a and b and bR and aL and not aR and not bL: return 'TWIST2'
    if a and l and r and b and bR and aR: return 'SIDECORN5'
    if a and l and r and b and bL and aL: return 'SIDECORN6'
    if a and l and r and b and bL and bR: return 'SIDECORN7'
    if a and l and r and b and aL and aR: return 'SIDECORN8'
    if a and b and l and not r and bL and not aL: return 'SIDECORN9'
    if a and b and r and bR and not l and not aR: return 'SIDECORN10'
    if a and b and r and aR and not bR: return 'SIDECORN11'
    if a and b and l and aL and not bL: return 'SIDECORN12'
    if r and a and l and not b and not aL and not aR: return 'T1'
    if r and b and l and not bL and not bR: return 'T2'
    if r and a and b and not aR and not bR: return 'T3'
    if b and a and l and not aL and not bL: return 'T4'
    if l and r and a and aR and not aL: return 'SIDECORN1'
    if l and r and a and aL and not aR: return 'SIDECORN2'
    if l and r and b and bL and not bR: return 'SIDECORN3'
    if l and r and b and not a and bR and not bL: return 'SIDECORN4'
    if r and a and b: return 'SIDE1'
    if l and a and b: return 'SIDE2'
    if r and l and b: return 'SIDE3'
    if r and a and l: return 'SIDE4'
    if r and b and bR: return 'CORNER1'
    if l and b and bL: return 'CORNER2'
    if r and a and aR: return 'CORNER3'
    if l and a and aL: return 'CORNER4'
    if r and b: return 'L1'
    if l and b: return 'L2'
    if r and a: return 'L3'
    if l and a: return 'L4'
    if l and r: return 'HORZ'
    if a and b: return 'VERT'
    if r: return 'HORZEND1'
    if l: return 'HORZEND2'
    if b: return 'VERTEND1'
    if a: return 'VERTEND2'
    return 'SINGLE'


img = Image.new('RGB', (W * T, H * T))
for y in range(H):
    for x in range(W):
        c = g[y][x]
        tile = GRASS if c == '.' else ROAD_HORZ if c == 'r' else HALF if c == 'h' else BUILD[calc(x, y)]
        img.paste(sheet.crop((tile[0] * T, tile[1] * T, tile[0] * T + T, tile[1] * T + T)), (x * T, y * T))
img = img.resize((W * 40, H * 40), Image.NEAREST)
img.save(sys.argv[2])
for r in g:
    print(''.join(r))
