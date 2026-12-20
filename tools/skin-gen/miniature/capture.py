#!/usr/bin/env python3
"""Draws everything the Miniature skin's 2D sprites are made from with the
game's own 3D drawer (mini_shot, a program like Scene3dShot that can also look
straight down with no perspective), in the Miniature skin, at Ultra quality,
lit as the game's view lights it, at 128 pixels to a map square.

  capture.py <build folder> <work folder>

mini_shot is <build folder>/skin-gen/mini_shot (the CMake target
SkinGenMiniShot); the skin drawn is the repository's data/skins/miniature;
the map is <work folder>/swatch.map (make_swatch.py writes it). Writes:

<work>/cap/model_<name>.png   each model alone, its own alpha: drawn twice,
                              over a dark and a light background, and the
                              two compared.
<work>/cap/ground_<name>.png  pieces of the swatch map, 8 squares a side,
                              and one of a copy of the skin with every lot a
                              pitched roof.

The pictures are drawn off screen (SDL_VIDEODRIVER=offscreen) on the Mesa
software Vulkan driver (lavapipe). MINI2D_WHAT=models,grounds,pitched picks
which of the three sets to draw (all three when unset). MINI2D_THREADS is
how many pictures are drawn at once (2 when unset), MINI2D_REPO the
repository whose data/skins/miniature is drawn, MINI2D_CWD the folder
mini_shot runs in (<build folder>/skin-gen when unset, where the build puts
a copy of data/tile.bmp; it needs data/tile.bmp there).
MINI2D_GROUNDS, a list of GROUNDS names, draws only those pieces of the map.

The drawer darkens the corners of its pictures, so only the middle half of
each picture is kept: every picture covers twice the ground it is cut from.
"""
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.environ.get('MINI2D_REPO') or os.path.normpath(os.path.join(HERE, '..', '..', '..'))
# How many pictures are drawn at once; each mini_shot takes 1.7 GB or more
# on the software driver.
THREADS = int(os.environ.get('MINI2D_THREADS', '2'))
if len(sys.argv) != 3:
    raise SystemExit('usage: capture.py <build folder> <work folder>')
BUILD = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
SHOT = os.path.join(BUILD, 'skin-gen', 'mini_shot')
# The folder mini_shot runs in: it reads data/tile.bmp there.
RUN_IN = os.environ.get('MINI2D_CWD') or os.path.join(BUILD, 'skin-gen')
SKIN = os.path.join(REPO, 'data', 'skins', 'miniature')
SWATCH = os.path.join(WORK, 'swatch.map')
CAP = os.path.join(WORK, 'cap')
PX = 128  # pixels to a square
PITCH = 1.5  # squares between two models' middles
SCRATCH = os.path.join(WORK, 'shots')
os.makedirs(CAP, exist_ok=True)
os.makedirs(SCRATCH, exist_ok=True)
EMPTY = os.path.join(SCRATCH, 'none.txt')
open(EMPTY, 'w').close()

ENV = dict(os.environ, VK_ICD_FILENAMES='/usr/share/vulkan/icd.d/lvp_icd.json',
           SDL_VIDEODRIVER='offscreen')
ENV.setdefault('MESA_SHADER_CACHE_DIR', os.path.join(WORK, 'mesa-cache'))

SELF = (226, 222, 204)
GOOD = (40, 184, 96)
EVIL = (214, 50, 40)
NEUTRAL = (236, 200, 56)
PLAIN = (214, 206, 186)


def shot(out, cx, cz, span, size, extra, skin=SKIN):
    """One picture straight down on (cx, cz), span squares across."""
    cmd = [SHOT, '--map', SWATCH,
           '--skin', skin, '--as-game', '--all-live', '--no-clouds', '--no-overhead', '--no-beams',
           '--no-grid', '--focus', '%d,%d' % (int(cx), int(cz)), '--eye', '%g,100,%g' % (cx, cz),
           '--target', '%g,0,%g' % (cx, cz), '--up', '0,0,-1', '--ortho', str(span), '--fog', '900,1000',
           '--size', '%dx%d' % (size, size), '--quality', 'ultra', '--focus-blur', 'off',
           '--flags', '0x38', '--time', '3', '--out', out] + extra
    r = subprocess.run(cmd, cwd=RUN_IN, env=ENV, capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout[-2000:], r.stderr[-2000:])
        raise SystemExit('mini_shot failed: ' + out)


def middle(path, keep):
    im = np.asarray(Image.open(path).convert('RGB'), dtype=np.float32) / 255.0
    n = im.shape[0]
    a = (n - keep) // 2
    return im[a:a + keep, a:a + keep]


# ---------------------------------------------------------------- models

# (name, kind, param, colour, heading degrees, scale, y)
MODELS = []
for side, col in (('self', SELF), ('good', GOOD), ('evil', EVIL)):
    for f in range(16):
        MODELS.append(('tank_%s_%02d' % (side, f), 0, 0, col, f * 22.5, 0.88, 0.0))
        MODELS.append(('tank_%sboat_%02d' % (side, f), 1, 0, col, f * 22.5, 0.88, 0.0))
for side, col in (('good', GOOD), ('evil', EVIL)):
    for armour in range(16):
        MODELS.append(('pillbox_%s_%02d' % (side, armour), 5, 15 - armour, col, 0, 1.0, 0.0))
for side, col in (('good', GOOD), ('evil', EVIL), ('neutral', NEUTRAL)):
    MODELS.append(('base_%s' % side, 6, 0, col, 0, 1.0, 0.0))
for k, hd in enumerate([0, 180, 90, 270, 45, 135, 225, 315]):
    MODELS.append(('boat%d' % k, 2, 0, PLAIN, hd, 0.92, 0.0))
MODELS.append(('mine', 8, 0, PLAIN, 0, 1.0, 0.0))
for i in range(3):
    MODELS.append(('lgm_frame%d' % i, 3, i, PLAIN, 0, 1.0, 0.0))
MODELS.append(('lgm_helicopter', 4, 0, PLAIN, 0, 1.0, 0.0))
for d in range(16):
    MODELS.append(('shell_%02d' % d, 9, 0, PLAIN, d * 22.5, 0.85, 0.0))
for k in range(8):
    MODELS.append(('explosion%d' % (k + 1), 10, k, PLAIN, 0, 0.60, 0.0))
for t in range(10):
    MODELS.append(('fir%d' % t, 100, t, PLAIN, 0, 1.0, 0.0))


def capture_models():
    per = 8  # cells a side in the kept middle
    origin = 64.0
    batches = [MODELS[i:i + per * per] for i in range(0, len(MODELS), per * per)]

    def run(bi):
        batch = batches[bi]
        lst = os.path.join(SCRATCH, 'models%d.txt' % bi)
        with open(lst, 'w') as f:
            for i, m in enumerate(batch):
                name, kind, param, col, hd, sc, y = m
                x = origin + (i % per) * PITCH + PITCH / 2
                z = origin + (i // per) * PITCH + PITCH / 2
                f.write('%d %d %d %d %d %g %g %g %g %g\n' % (kind, param, col[0], col[1], col[2], x, y, z, hd, sc))
        c = origin + per * PITCH / 2
        outs = []
        for key in ('40,40,40', '210,210,210'):
            out = os.path.join(SCRATCH, 'models%d_%s.png' % (bi, key.split(',')[0]))
            shot(out, c, c, per * PITCH * 2, int(per * PITCH * 2 * PX), ['--no-ground', '1', '--sprites', lst, '--key', key])
            outs.append(middle(out, int(per * PITCH * PX)))
        dark, light = outs
        bd = dark[2, 2].copy()
        bl = light[2, 2].copy()
        diff = (light - dark).mean(axis=2)
        span = float((bl - bd).mean())
        alpha = np.clip(1.0 - diff / span, 0.0, 1.0)
        alpha[alpha < 0.02] = 0.0
        a3 = alpha[..., None]
        colour = np.where(a3 > 0.004, (dark - (1 - a3) * bd) / np.maximum(a3, 1e-3), 0.0)
        colour = np.clip(colour, 0.0, 1.0)
        for i, m in enumerate(batch):
            x0 = int(((i % per) * PITCH + PITCH / 2 - 0.5) * PX)
            z0 = int(((i // per) * PITCH + PITCH / 2 - 0.5) * PX)
            rgba = np.dstack([colour[z0:z0 + PX, x0:x0 + PX], alpha[z0:z0 + PX, x0:x0 + PX]])
            Image.fromarray((rgba * 255 + 0.5).astype(np.uint8), 'RGBA').save(
                os.path.join(CAP, 'model_%s.png' % m[0]))
        print('models batch %d: %d' % (bi, len(batch)), flush=True)

    with ThreadPoolExecutor(THREADS) as ex:
        list(ex.map(run, range(len(batches))))


# ---------------------------------------------------------------- ground

OX = 90
# name: (map x of the piece's west edge, map z of its north edge), 8 squares a side
GROUNDS = {
    'grass': (6, 6), 'swamp': (24, 6), 'rubble': (42, 6), 'forest': (60, 6),
    'river': (6, 24), 'deep': (24, 24), 'paving': (42, 24),
    'feat_a': (0, 36), 'feat_b': (8, 36), 'feat_c': (16, 36), 'feat_d': (26, 36), 'feat_e': (34, 36),
    'road_a': (8, 45), 'road_b': (21, 45), 'bridge': (58, 44),
    # a five by five patch of craters (make_swatch.py), for the pieces
    # craters join with: its middle and the middle of each of its sides
    'crater_field': (2, 58),
}


def capture_grounds():
    def run(item):
        name, (mx, mz) = item
        out = os.path.join(SCRATCH, 'ground_%s.png' % name)
        cx, cz = OX + mx + 4, OX + mz + 4
        shot(out, cx, cz, 16, 16 * PX, ['--sprites', EMPTY])
        im = middle(out, 8 * PX)
        Image.fromarray((im * 255 + 0.5).astype(np.uint8)).save(os.path.join(CAP, 'ground_%s.png' % name))
        print('ground', name, flush=True)

    items = list(GROUNDS.items())
    only = os.environ.get('MINI2D_GROUNDS')
    if only:
        items = [it for it in items if it[0] in only.split(',')]
    with ThreadPoolExecutor(THREADS) as ex:
        list(ex.map(run, items))


def capture_pitched():
    """The buildings with every lot a pitched roof, from a copy of the skin."""
    skin = os.path.join(SCRATCH, 'skin-pitched')
    if not os.path.isdir(skin):
        subprocess.run(['cp', '-r', SKIN, skin], check=True)
        ini = os.path.join(skin, 'skin.ini')
        s = open(ini).read()
        for a, b in [('FlatRoofs=3', 'FlatRoofs=0'), ('TankRoofs=1', 'TankRoofs=0'),
                     ('PitchedRoofs=2', 'PitchedRoofs=16'), ('HutRoofs=2', 'HutRoofs=0'),
                     ('LotSizeMax=4', 'LotSizeMax=8'), ('Chimneys=3', 'Chimneys=0'),
                     ('RoofSlate=#6b7078', 'RoofSlate=#9a6c55')]:
            s = s.replace(a, b)
        open(ini, 'w').write(s)
    out = os.path.join(SCRATCH, 'ground_pitched.png')
    shot(out, OX + 64, OX + 28, 16, 16 * PX, ['--sprites', EMPTY], skin=skin)
    im = middle(out, 8 * PX)
    Image.fromarray((im * 255 + 0.5).astype(np.uint8)).save(os.path.join(CAP, 'ground_pitched.png'))
    print('ground pitched', flush=True)


if __name__ == '__main__':
    what = os.environ.get('MINI2D_WHAT', 'models,grounds,pitched').split(',')
    if 'models' in what:
        capture_models()
    if 'grounds' in what:
        capture_grounds()
    if 'pitched' in what:
        capture_pitched()
