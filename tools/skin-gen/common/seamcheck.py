#!/usr/bin/env python3
"""seamcheck.py TILE_TEST_PNG SQUARE_PX: how hard each square's sides meet
their neighbours in a tile_test picture: the colour step across every square
side against the steps one pixel either side of it, inside the squares.
Prints the mean ratio and the share of sides where the step across is more
than twice the steps beside it (a seam). Run on a skin before and after a
change: the after must not be worse."""
import sys
import numpy as np
from PIL import Image
im = np.asarray(Image.open(sys.argv[1]).convert('RGB'), dtype=np.float32)
s = int(sys.argv[2])
h, w = im.shape[:2]
ratios = []
for axis in (0, 1):
    a = im if axis == 1 else im.transpose(1, 0, 2)
    n = a.shape[1]
    for x in range(s, n - 1, s):
        across = np.abs(a[:, x] - a[:, x - 1]).sum(axis=1)
        beside = (np.abs(a[:, x - 1] - a[:, x - 2]).sum(axis=1) + np.abs(a[:, x + 1] - a[:, x]).sum(axis=1)) / 2
        for y in range(0, a.shape[0] - s + 1, s):
            c = across[y:y + s].mean()
            b = beside[y:y + s].mean()
            ratios.append((c + 4) / (b + 4))
r = np.array(ratios)
print('%s: %d sides, mean step ratio %.3f, seams (>2x) %.2f%%' % (sys.argv[1].split('/')[-1], len(r), r.mean(), 100 * (r > 2).mean()))
