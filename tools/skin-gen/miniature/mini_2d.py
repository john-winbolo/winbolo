#!/usr/bin/env python3
"""Writes the Miniature skin's 2D map sprites: the Miniature 3D world seen from
straight above, so the classic view and the 3D view show the same world.

  mini_2d.py <skin folder> <work folder> [--pills=A|B|AB] [--only=name,...]
             [--lone-crater=sprite.png] [--look=1|0]

--only writes just the sprites named, of the plain ground and the crater
pieces, and reads no model pictures. --lone-crater makes the pieces craters
join with match that lone crater sprite (the skin's own crater@4x.png, to
keep it) and not the one made here.
--pills picks how a pillbox's sixteen armour levels are told apart (see
"pillboxes" below): A (the default) the 3D view's damage made bold, B a
gauge on the skirt, AB both.
--look=1 (the default) draws the map for reading at a glance rather than in
the 3D view's colours: near-black roads and dark paving, dark rough rubble,
walls brighter and edged in near black, a half wall as broken stumps of wall
over rubble, and a wide gun on the tanks (see "reading at a glance" below);
--look=0 keeps the 3D view's own colours for all of these. The 3D view is
not changed by any of it.

Reads <work>/cap/ (capture.py: the game's own 3D drawer, in the Miniature
skin, at Ultra quality, straight down, 128 pixels to a square),
<work>/hoods.txt (hoods: the neighbours each edge and join piece stands for,
checked against the game's screencalc.c) and sizes.txt beside this script
(the game's sprite sizes). Writes every map sprite the 2D view draws at its
native size and at @2x, @3x and @4x into the skin folder (no other file
there is touched), and prints the [MapPalette] the sprites make, also
written to <work>/mappalette.txt.

How each kind of sprite is made:
  surfaces   one square of a wide field of grass, swamp, rubble, river, deep
             sea, paving, asphalt, roof, made to repeat (the smooth part of
             its edges taken off, Moisan's periodic plus smooth split), so a
             field of one piece has no seam.
  edges      shores, verges, kerbs, rails, forest edges and building sides
             laid out by rule over those surfaces, from the neighbours the
             piece stands for; nothing crosses a square's side unless the
             neighbour on that side draws the same thing there.
  roads      asphalt, dirt verges and the centre line's dash by rule, at the
             widths the 3D view's roads have; the straight bridge is the 3D
             view's own square, made to repeat along the road, and the other
             bridges are laid out from its planks and rails.
  features   a crater and a shot building are the 3D view's own square,
             faded into the grass surface towards its sides.
  craters    the pieces craters join with: the lone crater's dish carried
             on to each side another crater is on (its middle line out to
             that side), as the 3D view joins craters into one hollow, with
             the grain of the 3D view's floor where five by five craters
             join; each closed side as the lone crater's.
  models     tanks, pillboxes, bases, boats, the mine, the builder, shells,
             explosions and the firs are the 3D view's models alone, drawn
             over dark and light backgrounds to find their outline, with a
             shadow cast to the south east as the 3D view's sun casts it.
"""
import os
import sys

import numpy as np
from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))
N = 128  # canvas pixels to a square

_args = [a for a in sys.argv[1:] if not a.startswith(('--pills=', '--only=', '--lone-crater=', '--look='))]
if len(_args) != 2:
    raise SystemExit('usage: mini_2d.py <skin folder> <work folder> [--pills=A|B|AB] [--only=name,...] '
                     '[--lone-crater=sprite.png] [--look=1|0]')
# --only: write just these sprites, from the plain ground and the crater
# pieces (no model pictures are read).
ONLY = None
# --lone-crater: the pieces craters join with are made to match this lone
# crater sprite (the skin's own, at its largest size) and not the one made
# here.
LONE_CRATER = None
# --look: the map for reading at a glance (1, the default) or in the 3D
# view's own colours (0).
LOOK = True
for _a in sys.argv[1:]:
    if _a.startswith('--look='):
        LOOK = _a.split('=', 1)[1] == '1'
    elif _a.startswith('--only='):
        ONLY = set(_a.split('=', 1)[1].split(','))
    elif _a.startswith('--lone-crater='):
        LONE_CRATER = _a.split('=', 1)[1]
OUT = _args[0]
WORK = _args[1]
CAP = os.path.join(WORK, 'cap')
os.makedirs(OUT, exist_ok=True)

# The 3D view's light travels east, down and south: shadows fall to the
# south east, this far per unit of height (scene3dViewFrameBase's lightDir).
SHADOW_EAST = 0.3501 / 0.8
SHADOW_SOUTH = 0.5 / 0.8

yy, xx = np.mgrid[0:N, 0:N]
U = (xx + 0.5) / N
V = (yy + 0.5) / N


def smooth(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0.0, 1.0)
    return t * t * (3 - 2 * t)


def load(path):
    return np.asarray(Image.open(path).convert('RGBA'), dtype=np.float32) / 255.0


def cap(name):
    return load(os.path.join(CAP, name))


def periodic(img):
    """Moisan's periodic component: the picture less the smooth part that
    makes its opposite sides differ, so it repeats with no seam."""
    out = np.empty_like(img)
    h, w = img.shape[:2]
    q = np.arange(h)[:, None]
    r = np.arange(w)[None, :]
    den = 2 * np.cos(2 * np.pi * q / h) + 2 * np.cos(2 * np.pi * r / w) - 4
    den[0, 0] = 1
    for c in range(img.shape[2]):
        u = img[..., c]
        v = np.zeros_like(u)
        v[0, :] += u[-1, :] - u[0, :]
        v[-1, :] += u[0, :] - u[-1, :]
        v[:, 0] += u[:, -1] - u[:, 0]
        v[:, -1] += u[:, 0] - u[:, -1]
        s = np.fft.fft2(v) / den
        s[0, 0] = 0
        out[..., c] = u - np.real(np.fft.ifft2(s))
    return np.clip(out, 0, 1)


def square(capname, i, j):
    """Square (i, j) of a ground capture (8 squares a side), RGB."""
    a = cap('ground_%s.png' % capname)
    return a[j * N:(j + 1) * N, i * N:(i + 1) * N, :3].copy()


def typical(capname, cols=range(8), rows=range(8)):
    """The square of a capture whose average is nearest the capture's own."""
    a = cap('ground_%s.png' % capname)[..., :3]
    means = {}
    for j in rows:
        for i in cols:
            means[(i, j)] = a[j * N:(j + 1) * N, i * N:(i + 1) * N].mean(axis=(0, 1))
    mid = np.median(np.array(list(means.values())), axis=0)
    best = min(means, key=lambda k: np.abs(means[k] - mid).sum())
    return best


def rng_noise(cells, seed):
    return np.random.default_rng(seed).random((cells, cells))


def sqn(u, v, cells, seed):
    """Value noise that repeats every square, `cells` lumps across."""
    t = rng_noise(cells, seed)
    x = u * cells
    y = v * cells
    ix = np.floor(x).astype(int)
    iy = np.floor(y).astype(int)
    fx = x - ix
    fy = y - iy
    fx = fx * fx * (3 - 2 * fx)
    fy = fy * fy * (3 - 2 * fy)
    x0 = ix % cells
    y0 = iy % cells
    x1 = (x0 + 1) % cells
    y1 = (y0 + 1) % cells
    a = t[y0, x0] * (1 - fx) + t[y0, x1] * fx
    b = t[y1, x0] * (1 - fx) + t[y1, x1] * fx
    return a * (1 - fy) + b * fy


def mix(a, b, t):
    if np.ndim(t) == 2:
        t = t[..., None]
    return a + (b - a) * t


def blur(m, r):
    """Two box blurs of radius r pixels, wrapping nothing."""
    if r < 1:
        return m
    k = 2 * r + 1
    for _ in range(2):
        p = np.pad(m, ((0, 0), (r, r)), mode='edge')
        c = np.cumsum(p, axis=1)
        c = np.concatenate([np.zeros((m.shape[0], 1)), c], axis=1)
        m = (c[:, k:] - c[:, :-k]) / k
        p = np.pad(m, ((r, r), (0, 0)), mode='edge')
        c = np.cumsum(p, axis=0)
        c = np.concatenate([np.zeros((1, m.shape[1])), c], axis=0)
        m = (c[k:, :] - c[:-k, :]) / k
    return m


# ---------------------------------------------------------------- reading at a glance

# --look: the classic view's own rule that a road is black, so roads,
# crossings and paving are near black and dark grey, not the colours of the
# 3D view's asphalt and pale slabs; rubble dark and rough; walls a brighter
# brick edged in near black; a half wall stumps of that brick, broken and
# edged, over rubble. What blocks a tank is bright and edged, what it drives
# on is dark or grass. The 3D view keeps its own colours.
ROAD2D = np.array([0.090, 0.092, 0.100])    # asphalt
PAVE2D = np.array([0.165, 0.160, 0.155])    # paving slabs (darker than the swamp)
RUBBLE_DARK = 0.62                          # what multiplies rubble's light
RUBBLE_ROUGH = 1.9                          # and how much more its lumps stand out
RUBBLE_GREY = 0.55                          # and how far towards grey it goes
ROOF_LIFT = 1.32                            # what multiplies a wall's roof and brick
EDGE2D = np.array([0.075, 0.065, 0.06])     # a wall's dark edge
EDGE_LINE = 0.05                            # its width along an open side, in squares

# ---------------------------------------------------------------- surfaces

T = {}
T['grass'] = periodic(square('grass', *typical('grass')))
T['swamp'] = periodic(square('swamp', *typical('swamp')))
T['rubble'] = periodic(square('rubble', *typical('rubble')))
T['river'] = periodic(square('river', *typical('river', range(2, 6), range(2, 6))))
T['deep'] = periodic(square('deep', *typical('deep', range(2, 6), range(2, 6))))
# Deep sea as the 3D view shows it from straight above: the skin's dark
# open sea (skin.ini's Sea, SeaShallow, SeaFar) already sets it well apart
# from a river's colour, so the 2D view needs no tint of its own.
T['paving'] = periodic(square('paving', *typical('paving', range(2, 6), range(2, 6))))
# a pitched roof running east and west, from the middle of a run
T['roof'] = periodic(square('pitched', 6, 3))

# the bridge across the one-wide river, made to repeat along the road
BRIDGE_H = periodic(square('bridge', 2, 4))

# the asphalt: the rows of a long straight road clear of its dashes and
# verges (the bridge capture's road, east of the bridge), stacked
_road = cap('ground_bridge.png')[4 * N:5 * N, 4 * N:5 * N, :3]
_rows = np.concatenate([_road[40:58], _road[74:94]], axis=0)
_am = ROAD2D if LOOK else _rows.mean(axis=(0, 1))
_specks = (np.random.default_rng(5).random((N, N)) > 0.985) * 0.25
T['asphalt'] = np.clip(_am[None, None, :] * (0.93 + 0.08 * sqn(U, V, 7, 11) + 0.05 * sqn(U, V, 23, 13)
                                              - _specks)[..., None], 0, 1)
DASH = np.array([0.62, 0.58, 0.50])  # the centre line's paint (palette LinePaint, as drawn)

# the forest floor: the deep forest's ground between the crowns
_f = cap('ground_forest.png')[..., :3]
_lum = _f.mean(axis=2)
_floor = _f[_lum < np.percentile(_lum, 50)].mean(axis=0) * 1.15
_g = T['grass']
T['floor'] = np.clip(_floor[None, None, :] * (_g / _g.mean(axis=(0, 1))) ** 0.6, 0, 1)


def flatten(t, keep=6):
    """The surface with its broad light and dark taken out (all but the
    lowest `keep` waves across a square), so that a field of it shows no
    square-by-square pattern."""
    out = np.empty_like(t)
    for c in range(3):
        f = np.fft.fft2(t[..., c])
        fy = np.fft.fftfreq(N)[:, None] * N
        fx = np.fft.fftfreq(N)[None, :] * N
        r = np.hypot(fx, fy)
        low = (r > 0) & (r < 1.5)
        f[low] *= 0.25
        out[..., c] = np.real(np.fft.ifft2(f))
    return np.clip(out, 0, 1)


for _k in ('grass', 'river', 'deep', 'floor', 'asphalt'):
    T[_k] = flatten(T[_k])

if LOOK:
    # rubble darker and rough all over: the capture's grit kept and made to
    # stand out, its one big lump (which at native size looked like a
    # stump of wall) taken out, and small stones and dark gaps by rule, so
    # it reads as broken ground at its smallest
    _m = T['rubble'].mean(axis=(0, 1))
    _lum = T['rubble'].mean(axis=2)
    _grit = T['rubble'] - blur(_lum, 8)[..., None] * (T['rubble'] / np.maximum(_lum, 1e-3)[..., None])
    _r = _m * RUBBLE_DARK + _grit * RUBBLE_ROUGH * RUBBLE_DARK
    _stone = smooth(0.62, 0.70, sqn(U, V, 9, 117))
    _r = _r * (1 + 0.45 * _stone - 0.30 * np.roll(_stone, (2, 2), axis=(0, 1)) * (1 - _stone))[..., None]
    # greyer, so its stones are not taken for the brick of a half wall
    _r = mix(_r, _r.mean(axis=2, keepdims=True).repeat(3, axis=2), RUBBLE_GREY)
    T['rubble'] = np.clip(_r * (1 - 0.40 * smooth(0.30, 0.18, sqn(U, V, 7, 113)))[..., None], 0, 1)


def paving_slabs():
    """Paving as the 3D view lays it: slabs four to a square each way,
    every other row half a slab along, each a little paler or darker, with a
    joint; the grain of the captured paving over it."""
    sx = U * 4
    sy = V * 4
    sx = sx + 0.5 * (np.floor(sy) % 2)
    cx = np.floor(sx) % 4
    cy = np.floor(sy) % 4
    wx = sx - np.floor(sx)
    wy = sy - np.floor(sy)
    e = np.minimum(np.minimum(wx, 1 - wx), np.minimum(wy, 1 - wy))
    joint = smooth(0.015, 0.05, e)
    tone = 0.92 + 0.16 * np.random.default_rng(67).random((4, 4))[cy.astype(int), cx.astype(int)]
    base = PAVE2D if LOOK else T['paving'].mean(axis=(0, 1))
    grain = T['paving'] / np.maximum(blur(T['paving'].mean(axis=2), 6)[..., None], 1e-3)
    grain = np.clip(grain, 0.8, 1.2)
    return np.clip(base[None, None, :] * (tone * (0.74 + 0.26 * joint))[..., None] * grain, 0, 1)


PAVING = paving_slabs()

# colours measured off the captures
BANK = np.array([0.22, 0.19, 0.14])        # the dark foot of a river's bank
VERGE = _road[20:36].mean(axis=(0, 1))   # the dirt beside a road
KERB = np.array([0.80, 0.78, 0.72])        # a paved field's pale kerb
RAIL = np.array([0.78, 0.76, 0.70])        # a bridge's rail
BRICK = np.array([0.549, 0.392, 0.314])    # the palette's Brick
BRICK_DARK = np.array([0.431, 0.314, 0.251])


def edge_dist(sides, u, v, inset=0.0, wob=0.0, rnd=0.0):
    """How far (u, v) is inside the square less a band along each side in
    `sides` (top, left, right, bottom), its outer corners rounded by rnd.
    The band wobbles by noise that depends only on the place along that side
    and repeats every square, so it runs on unbroken into the next square."""
    ins = [inset + wob * (sqn(u, 0.13 + 0 * v, 5, 41) - 0.5),
           inset + wob * (sqn(0.37 + 0 * u, v, 5, 47) - 0.5),
           inset + wob * (sqn(0.83 + 0 * u, v, 5, 53) - 0.5),
           inset + wob * (sqn(u, 0.61 + 0 * v, 5, 43) - 0.5)]
    d = np.full(u.shape, 1e3)
    if sides[0]:
        d = np.minimum(d, v - ins[0])
    if sides[3]:
        d = np.minimum(d, 1 - v - ins[3])
    if sides[1]:
        d = np.minimum(d, u - ins[1])
    if sides[2]:
        d = np.minimum(d, 1 - u - ins[2])
    if rnd > 0:
        for (a, b, right, low) in ((0, 1, 0, 0), (0, 2, 1, 0), (3, 1, 0, 1), (3, 2, 1, 1)):
            if not (sides[a] and sides[b]):
                continue
            cx = (1 - ins[2] - rnd) if right else (ins[1] + rnd)
            cy = (1 - ins[3] - rnd) if low else (ins[0] + rnd)
            inq = ((u > cx) if right else (u < cx)) & ((v > cy) if low else (v < cy))
            d = np.where(inq, np.minimum(d, rnd - np.hypot(u - cx, v - cy)), d)
    return d


# ---------------------------------------------------------------- models

def model(name):
    """A model capture, premultiplied RGBA, one square at N."""
    a = cap('model_%s.png' % name)
    a[..., :3] *= a[..., 3:4]
    return a


def shift(m, dx, dy):
    """m moved dx pixels east and dy south, nothing coming in."""
    out = np.zeros_like(m)
    h, w = m.shape[:2]
    dx = int(round(dx))
    dy = int(round(dy))
    xs, xd = (slice(0, w - dx), slice(dx, w)) if dx >= 0 else (slice(-dx, w), slice(0, w + dx))
    ys, yd = (slice(0, h - dy), slice(dy, h)) if dy >= 0 else (slice(-dy, h), slice(0, h + dy))
    out[yd, xd] = m[ys, xs]
    return out


def shadow_of(alpha, height, soft=3):
    """The shadow a thing of this outline and about this height casts on
    level ground, as a mask 0..1."""
    m = np.zeros_like(alpha)
    steps = 6
    for k in range(1, steps + 1):
        t = height * k / steps
        m = np.maximum(m, shift(alpha, SHADOW_EAST * t * N, SHADOW_SOUTH * t * N))
    return np.clip(blur(m, soft), 0, 1)


def over(dst, src):
    """Premultiplied src over premultiplied dst."""
    return src + dst * (1 - src[..., 3:4])


def opaque(rgb):
    return np.dstack([rgb, np.ones(rgb.shape[:2])])


def shade(dst, mask, strength):
    """Darkens an opaque canvas by a shadow mask."""
    out = dst.copy()
    out[..., :3] *= (1 - strength * mask)[..., None]
    return out


# ---------------------------------------------------------------- writing

SIZES = {}


def native_size(name):
    return SIZES.get(name, (16, 16))


written = []
means = {}


def put(name, canvas):
    """canvas: premultiplied RGBA at N to a square, the sprite's own size.
    Written at native size and @2x, @3x, @4x, each pixel the average of the
    canvas pixels under it."""
    if ONLY is not None and name not in ONLY:
        return
    w, h = native_size(name)
    cw, ch = w * N // 16, h * N // 16
    whole = canvas
    for d in (1, 2, 3, 4):
        canvas = whole(d) if callable(whole) else whole
        assert canvas.shape[0] == ch and canvas.shape[1] == cw, (name, canvas.shape, (cw, ch))
        ow, oh = w * d, h * d
        chans = []
        for c in range(4):
            im = Image.fromarray(canvas[..., c].astype(np.float32), 'F')
            chans.append(np.asarray(im.resize((ow, oh), Image.BOX)))
        pm = np.dstack(chans)
        a = np.clip(pm[..., 3], 0, 1)
        rgb = np.where(a[..., None] > 1e-4, pm[..., :3] / np.maximum(a, 1e-4)[..., None], 0)
        out = np.dstack([np.clip(rgb, 0, 1), a])
        out8 = (out * 255 + 0.5).astype(np.uint8)
        out8[out8[..., 3] == 0] = 0
        fn = '%s.png' % name if d == 1 else '%s@%dx.png' % (name, d)
        Image.fromarray(out8, 'RGBA').save(os.path.join(OUT, fn), optimize=True)
    written.append(name)


def note_mean(key, canvas):
    a = canvas[..., 3]
    means[key] = canvas[..., :3].sum(axis=(0, 1)) / max(a.sum(), 1e-6)


# ---------------------------------------------------------------- hoods

HOODS = {}
for line in open(os.path.join(WORK, 'hoods.txt')):
    kind, name, hood = line.split()
    HOODS[name] = (kind, hood)
SIDE_AT = (1, 3, 4, 6)  # top, left, right, bottom in a hood


# ---------------------------------------------------------------- plain ground

def feature(capname, i, j, band=0.16):
    """One square of the 3D view faded into the grass surface towards its
    sides."""
    f = square(capname, i, j)
    d = np.minimum(np.minimum(U, 1 - U), np.minimum(V, 1 - V))
    w = smooth(0.02, band, d)
    # hold the square's own grass to the surface's average first
    return mix(T['grass'], f, w)


def near_dist(mask, r):
    """How far each pixel is, in squares, from the nearest pixel where mask
    is set, up to r canvas pixels (r / N where none is nearer)."""
    h, w = mask.shape
    p = np.pad(mask, r)
    d = np.full(mask.shape, float(r))
    for dy in range(-r, r + 1):
        for dx in range(-r, r + 1):
            k = np.hypot(dx, dy)
            if k >= r:
                continue
            hit = p[r + dy:r + dy + h, r + dx:r + dx + w]
            d = np.where(hit & (k < d), k, d)
    return d / N


def half_wall():
    """--look: a half wall, rule-drawn. Four stumps of the walls' brick, a
    quarter square each, apart from each other with rubble between and round
    them, one knocked nearly flat; each bitten into along its sides by a
    ragged amount, edged in near black and casting its
    shadow, so that from above it reads as wall knocked down and not as a
    paler wall."""
    rng = np.random.default_rng(31)
    ground = T['rubble'].copy()
    stumps = np.zeros(U.shape, bool)
    fallen = 2
    for q in range(4):
        fx0 = 0.5 if q & 1 else 0.0
        fy0 = 0.5 if q & 2 else 0.0
        inner = 0.035 + 0.025 * rng.random()
        outer = 0.05
        x0 = fx0 + (inner if q & 1 else outer)
        x1 = fx0 + 0.5 - (outer if q & 1 else inner)
        y0 = fy0 + (inner if q & 2 else outer)
        y1 = fy0 + 0.5 - (outer if q & 2 else inner)
        if q == fallen:
            x0, x1, y0, y1 = x0 + 0.05, x1 - 0.06, y0 + 0.07, y1 - 0.04
        m = (U >= x0) & (U < x1) & (V >= y0) & (V < y1)
        stumps |= m
    # ragged sides
    bite = 0.075 * sqn(U, V, 7, 127) ** 1.3 + 0.02 * sqn(U, V, 23, 131)
    stumps &= near_dist(~stumps, int(0.10 * N)) >= bite
    # the walls' own roof, as lifted and a little lighter again (the top of a
    # broken wall catches the light), with courses of brick across it
    brick_top = T['roof'] * ROOF_LIFT * 1.18 * (0.84 + 0.16 * brick(U, V))[..., None]
    brick_top = brick_top * (0.92 + 0.16 * sqn(U, V, 5, 139))[..., None]
    a = stumps.astype(np.float32)
    sh = shadow_of(a, 0.22, 2)
    out = shade(opaque(ground), sh, 0.55)
    ring = near_dist(stumps, 6) < 0.024
    out[..., :3] = np.where((ring & ~stumps)[..., None], EDGE2D[None, None, :], out[..., :3])
    out[..., :3] = np.where(stumps[..., None], brick_top, out[..., :3])
    return np.clip(out[..., :3], 0, 1)


def write_plain():
    for name, key in (('grass', 'Grass'), ('swamp', 'Swamp'), ('rubble', 'Rubble')):
        c = opaque(T[name])
        put(name, c)
        note_mean(key, c)
    crater = opaque(feature('feat_a', 3, 4))
    put('crater', crater)
    note_mean('Crater', crater)
    put('crater_single', crater)
    shot = opaque(half_wall() if LOOK else feature('feat_c', 3, 4))
    put('shot_building', shot)
    note_mean('HalfBuilding', shot)


# ---------------------------------------------------------------- craters

# The capture of a five by five patch of craters (capture.py crater_field):
# the patch is squares 1..5 each way of it; (3, 3) is its middle.
CRATER_FIELD = 'crater_field'
FEATURE_BAND = 0.16   # feature()'s fade into the grass


def sample(img, u, v):
    """img (a square, N a side) at (u, v) in squares, bilinear."""
    n = img.shape[0]
    x = np.clip(u * n - 0.5, 0, n - 1.001)
    y = np.clip(v * n - 0.5, 0, n - 1.001)
    x0 = np.floor(x).astype(int)
    y0 = np.floor(y).astype(int)
    fx = (x - x0)[..., None]
    fy = (y - y0)[..., None]
    a = img[y0, x0] * (1 - fx) + img[y0, x0 + 1] * fx
    b = img[y0 + 1, x0] * (1 - fx) + img[y0 + 1, x0 + 1] * fx
    return a * (1 - fy) + b * fy


def lone_from_sprite(path):
    """A lone crater sprite already in the skin (its largest size), at N to
    a square: what the pieces are made to match when the lone crater is not
    made again."""
    im = Image.open(path).convert('RGB')
    im = im.resize((N, N), Image.BICUBIC)
    return np.clip(np.asarray(im, dtype=np.float32) / 255.0, 0, 1)


def crater_detail():
    """The grain of the 3D view's floor where craters join into one hollow:
    the middle of the five by five patch, made to repeat, as a factor about
    1 (its broad light and dark taken out)."""
    f = flatten(periodic(square(CRATER_FIELD, 3, 3)))
    lum = f.mean(axis=2)
    return np.clip(lum / np.maximum(blur(lum, 6), 1e-3), 0.8, 1.25)


CRATER_SIDES = ('top', 'left', 'right', 'bottom')   # edge_dist's order


def crater_piece(open_sides, lone, detail):
    """A crater piece open towards the sides in open_sides (a set of 'top',
    'left', 'right', 'bottom'), laid out by the lone crater's own dish, as
    the 3D view joins craters into one hollow: across each way the piece is
    closed in, the lone crater as it is; along each way it is open towards,
    the lone crater's middle line carried on to the side, so the next piece
    carries on the same dish. Where the dish is, the 3D view's joined floor
    gives it its grain; the lone crater's grass is the grass surface at the
    piece's own place, so a closed side meets the grass as the lone crater
    does."""
    open_u = ((U < 0.5) & ('left' in open_sides)) | ((U > 0.5) & ('right' in open_sides))
    open_v = ((V < 0.5) & ('top' in open_sides)) | ((V > 0.5) & ('bottom' in open_sides))
    ou = np.where(open_u, 0.5, U)
    ov = np.where(open_v, 0.5, V)
    # Carried on along a way, the dish is the lone crater's middle band
    # across that way averaged, not its one middle line, so that a crack
    # crossing the middle does not become a line the length of the hollow;
    # it goes over into the lone crater as it is within 0.2 of the middle.
    mid = slice(int(0.3 * N), int(0.7 * N))
    along_u = lone[:, mid].mean(axis=1, keepdims=True).repeat(N, axis=1)   # a function of v
    along_v = lone[mid, :].mean(axis=0, keepdims=True).repeat(N, axis=0)   # a function of u
    both = lone[mid, mid].mean(axis=(0, 1))[None, None, :] * np.ones_like(lone)
    au = np.where(open_u, 0.0, smooth(0.0, 0.2, np.abs(U - 0.5)))[..., None]
    av = np.where(open_v, 0.0, smooth(0.0, 0.2, np.abs(V - 0.5)))[..., None]
    dish = (au * av * sample(lone, ou, ov) + (1 - au) * av * sample(along_u, ou, ov) +
            au * (1 - av) * sample(along_v, ou, ov) + (1 - au) * (1 - av) * sample(both, ou, ov))
    # how much of the lone crater there is its 3D square rather than grass
    inside = smooth(0.02, FEATURE_BAND, np.minimum(np.minimum(ou, 1 - ou), np.minimum(ov, 1 - ov)))
    grass_there = sample(T['grass'], ou, ov)
    out = dish + (1 - inside)[..., None] * (T['grass'] - grass_there)
    out = out * (1 + (detail - 1) * inside)[..., None]
    if len(open_sides) < 4:
        closed = [s not in open_sides for s in CRATER_SIDES]
        e = edge_dist(closed, U, V)
        out = mix(T['grass'], out, smooth(0.0, 0.03, e))
    return np.clip(out, 0, 1)


def write_crater_pieces():
    """The pieces craters join with. LONE_CRATER (--lone-crater) names a
    lone crater sprite to match; without it they match the lone crater
    write_plain() makes."""
    if LONE_CRATER:
        lone = lone_from_sprite(LONE_CRATER)
    else:
        lone = feature('feat_a', 3, 4)
    detail = crater_detail()
    for name, (kind, hood) in HOODS.items():
        if kind != 'crater':
            continue
        open_sides = {s for s, k in zip(CRATER_SIDES, SIDE_AT) if hood[k] == 'C'}
        put(name, opaque(crater_piece(open_sides, lone, detail)))


# ---------------------------------------------------------------- water

SHORE_IN = 0.10   # where the waterline lies in from a land side
BANK_W = 0.045    # the dark foot of the bank


def shore(land_sides, water):
    """Water with its banks along the land sides, over grass."""
    e = edge_dist(land_sides, U, V, 0.0, 0.03, 0.30)
    out = water.copy()
    if any(land_sides):
        g = T['grass'] * (1 - 0.22 * smooth(SHORE_IN - 0.06, SHORE_IN, e))[..., None]
        bank = mix(g, BANK[None, None, :] * np.ones_like(g), smooth(SHORE_IN - 0.012, SHORE_IN + 0.004, e))
        rim = water * (1 - 0.25 * (1 - smooth(SHORE_IN + BANK_W, SHORE_IN + BANK_W + 0.06, e)))[..., None]
        out = np.where((e < SHORE_IN + BANK_W)[..., None], bank, rim)
        # soften the line between bank and water
        t = smooth(SHORE_IN + BANK_W - 0.01, SHORE_IN + BANK_W + 0.01, e)
        out = mix(bank, rim, t)
    return out


def land_sides(hood):
    return [hood[k] not in 'WDR' for k in SIDE_AT]


def write_water():
    for name, (kind, hood) in HOODS.items():
        if kind == 'river':
            c = opaque(shore(land_sides(hood), T['river']))
            put(name, c)
            if name == 'river_solid':
                note_mean('River', c)
        elif kind == 'sea':
            river = [hood[k] != 'D' for k in SIDE_AT]
            d = edge_dist(river, U, V, 0, 0, 0.30)
            t = np.where(d > 5, 1.0, smooth(0.0, 0.45, d))
            c = opaque(mix(T['river'], T['deep'], t))
            put(name, c)
            if name == 'deep_sea':
                note_mean('DeepSea', c)


def write_boats():
    for k in range(8):
        name = 'boat%d' % k
        kind, hood = HOODS[name]
        sides = land_sides(hood) if k != 1 else [False] * 4
        c = opaque(shore(sides, T['river']))
        m = model(name)
        c = shade(c, shadow_of(m[..., 3], 0.10, 2), 0.35)
        c = over(c, m)
        if k == 0:
            note_mean('Boat', m)
        put(name, c)


# ---------------------------------------------------------------- roads

ASPH = 0.24     # half the asphalt's width
VERGE_W = 0.36  # half the width of asphalt and verge together


def road_piece(hood):
    """A road square by rule: how far each pixel is from the road's middle
    line (an arm to each side the road goes on to, and the middle), asphalt
    near it, a dirt verge past that, grass beyond. A straight has its centre
    line's dash, as the 3D view's roads do; a junction has none."""
    road = [hood[k] == 'R' for k in SIDE_AT]
    north, west, east, south = road
    du = np.abs(U - 0.5)
    dv = np.abs(V - 0.5)
    d = np.maximum(du, dv)
    if east:
        d = np.where(U >= 0.5, np.minimum(d, dv), d)
    if west:
        d = np.where(U < 0.5, np.minimum(d, dv), d)
    if north:
        d = np.where(V < 0.5, np.minimum(d, du), d)
    if south:
        d = np.where(V >= 0.5, np.minimum(d, du), d)
    g = T['grass']
    tone = g / g.mean(axis=(0, 1))
    verge = VERGE[None, None, :] * tone
    out = mix(g, verge, smooth(VERGE_W + 0.015, VERGE_W - 0.015, d))
    lip = 1 - 0.18 * smooth(ASPH - 0.02, ASPH, d)
    asph = T['asphalt'] * lip[..., None]
    out = mix(out, asph, smooth(ASPH + 0.012, ASPH - 0.012, d))
    straight_h = east and west and not north and not south
    straight_v = north and south and not east and not west
    if straight_h:
        dash = (dv < 0.028) & (du < 0.22)
        out = np.where(dash[..., None], DASH[None, None, :] * (0.92 + 0.08 * sqn(U, V, 9, 3))[..., None], out)
    if straight_v:
        dash = (du < 0.028) & (dv < 0.22)
        out = np.where(dash[..., None], DASH[None, None, :] * (0.92 + 0.08 * sqn(U, V, 9, 3))[..., None], out)
    return out


def paved_piece(hood):
    road = [hood[k] == 'R' for k in SIDE_AT]
    water = [hood[k] == 'W' for k in SIDE_AT]
    kerb = [not road[s] and not water[s] for s in range(4)]
    KW = 0.05
    out = PAVING.copy()
    k = np.zeros(U.shape, bool)
    if kerb[0]:
        k |= V < KW
    if kerb[3]:
        k |= V > 1 - KW
    if kerb[1]:
        k |= U < KW
    if kerb[2]:
        k |= U > 1 - KW
    kc = KERB[None, None, :] * (0.92 + 0.08 * sqn(U, V, 9, 61))[..., None]
    return np.where(k[..., None], kc, out)


def bridge_piece(hood):
    road = [hood[k] == 'R' for k in SIDE_AT]
    north, west, east, south = road
    out = T['river'].copy()
    # a bank along each side the road comes from, outside the deck
    banks = [s for s in range(4) if road[s]]
    if road == [False, True, True, False]:
        return BRIDGE_H.copy()
    if road == [True, False, False, True]:
        return BRIDGE_H.transpose(1, 0, 2).copy()
    du = np.abs(U - 0.5)
    dv = np.abs(V - 0.5)
    DW = 0.235  # half the deck's width with its rails
    RW = 0.035  # a rail
    deck_h = BRIDGE_H
    deck_v = BRIDGE_H.transpose(1, 0, 2)
    in_e = (U >= 0.5 - DW) & east & (dv < DW)
    in_w = (U <= 0.5 + DW) & west & (dv < DW)
    in_n = (V <= 0.5 + DW) & north & (du < DW)
    in_s = (V >= 0.5 - DW) & south & (du < DW)
    in_h = in_e | in_w
    in_v = in_n | in_s
    box = (du < DW) & (dv < DW)
    deck = in_h | in_v | box
    # the deck's planks: across the way it runs
    plank = np.where((in_v & ~in_h)[..., None], deck_v, deck_h)
    plank = np.where((box & ~in_h & ~in_v)[..., None], deck_h, plank)
    # rails along every edge of the deck that has water past it
    inner = np.zeros(U.shape, bool)
    inner |= in_h & (dv < DW - RW)
    inner |= in_v & (du < DW - RW)
    inner |= box & (du < DW - RW) & (dv < DW - RW)
    rail = deck & ~inner
    # where the deck runs on into the next square there is no rail across it
    if east:
        rail &= ~((U > 0.5 + DW - RW) & (dv < DW - RW))
    if west:
        rail &= ~((U < 0.5 - DW + RW) & (dv < DW - RW))
    if north:
        rail &= ~((V < 0.5 - DW + RW) & (du < DW - RW))
    if south:
        rail &= ~((V > 0.5 + DW - RW) & (du < DW - RW))
    out = np.where(deck[..., None], plank, out)
    out = np.where(rail[..., None], RAIL[None, None, :] * np.ones_like(out), out)
    # the banks the road comes off: a dark line along that side outside the deck
    for s in banks:
        dist = [V, U, 1 - U, 1 - V][s]
        line = (dist < 0.03) & ~deck
        out = np.where(line[..., None], BANK[None, None, :] * np.ones_like(out), out)
    return out


def write_roads():
    for name, (kind, hood) in HOODS.items():
        if kind != 'road':
            continue
        if name.startswith('road_water'):
            c = bridge_piece(hood)
        elif name in ('road_solid',) or name.startswith('road_side') or name.endswith('_solid'):
            c = paved_piece(hood)
        else:
            c = road_piece(hood)
        put(name, opaque(c))
    means['Road'] = T['asphalt'].mean(axis=(0, 1))


# ---------------------------------------------------------------- buildings

FACADE = 0.16  # the brick front seen along an open south side
EAVE = 0.03


def brick(along, up):
    """Courses of bricks on an upright face, every other course half a brick
    along: along and up in squares."""
    bx = along * 6
    by = up * 14
    bx = bx + 0.5 * (np.floor(by) % 2)
    wx = bx - np.floor(bx)
    wy = by - np.floor(by)
    ex = np.minimum(wx, 1 - wx)
    ey = np.minimum(wy, 1 - wy)
    face = smooth(0.03, 0.07, ex) * smooth(0.06, 0.12, ey)
    tone = 0.9 + 0.2 * sqn((np.floor(bx) + 0.5) / 6 % 1, (np.floor(by) + 0.5) / 14 % 1, 6, 71)
    return 0.72 + (tone - 0.72) * face


def building_piece(hood):
    b = {k: hood[k] == 'X' for k in range(8)}
    open_n, open_w, open_e, open_s = (not b[1], not b[3], not b[4], not b[6])
    out = T['roof'].copy()
    # the ends of a roof that stop at an open side east or west: the gable's
    # brick edge, lit on the west, in shade on the east
    if open_w:
        m = U < 0.035
        out = np.where(m[..., None], (BRICK * 0.95)[None, None, :] * brick(V, U)[..., None], out)
    if open_e:
        m = U > 1 - 0.035
        out = np.where(m[..., None], (BRICK_DARK * 0.8)[None, None, :] * brick(V, U)[..., None], out)
    # the north eave: a darker lip
    if open_n:
        out = np.where((V < EAVE)[..., None], out * 0.6, out)
    # the south front: brick, in the shade of the sun in the north west,
    # under the eave's shadow, with a window here and there
    if open_s:
        up = (1 - V) / FACADE  # 0 at the foot, 1 under the eave
        f = (BRICK_DARK * 0.85)[None, None, :] * brick(U, 1 - V)[..., None]
        f = f * (1 - 0.35 * smooth(0.75, 1.0, up))[..., None]
        win = ((np.abs(((U * 4) % 1) - 0.5) < 0.13) & (up > 0.32) & (up < 0.78))
        f = np.where(win[..., None], np.array([0.17, 0.18, 0.19])[None, None, :] * np.ones_like(f), f)
        if open_w:
            f = np.where((U < 0.035)[..., None], f * 1.15, f)
        if open_e:
            f = np.where((U > 1 - 0.035)[..., None], f * 0.85, f)
        out = np.where((V > 1 - FACADE)[..., None], f, out)
        eave = (V > 1 - FACADE - EAVE) & (V <= 1 - FACADE)
        out = np.where(eave[..., None], out * 0.55, out)
    if LOOK:
        out = out * ROOF_LIFT
        out = np.where(wall_edge(b)[..., None], EDGE2D[None, None, :] * np.ones_like(out), out)
    return np.clip(out, 0, 1)


def wall_edge(b, w=EDGE_LINE):
    """--look: a wall's dark edge, along each open side and round an inside
    corner whose square across the corner is not building. b is the
    neighbours, by hood position, building or not."""
    m = np.zeros(U.shape, bool)
    if not b[1]:
        m |= V < w
    if not b[6]:
        m |= V > 1 - w
    if not b[3]:
        m |= U < w
    if not b[4]:
        m |= U > 1 - w
    for k, cu, cv in ((0, U < w, V < w), (2, U > 1 - w, V < w), (5, U < w, V > 1 - w), (7, U > 1 - w, V > 1 - w)):
        if not b[k]:
            m |= cu & cv
    return m


def write_buildings():
    for name, (kind, hood) in HOODS.items():
        if kind != 'building':
            continue
        c = opaque(building_piece(hood))
        put(name, c)
        if name == 'building_solid':
            note_mean('Building', c)


# ---------------------------------------------------------------- forest

# The firs: the 3D view's own, each square's set on a lattice that is the
# same in every square. A fir on the middle of a side is drawn by both
# squares, each its own half, and only where both are forest.
FIR_SCALE = 0.84
CROWN = 0.55  # a fir's crown across, at scale 1, in squares
LATTICE = [
    # (u, v, fir, scale, needs): needs is the sides that must be forest
    (0.50, 0.50, 1, 1.00, ()),
    (0.25, 0.25, 3, 0.86, ()),
    (0.75, 0.25, 6, 0.92, ()),
    (0.25, 0.75, 2, 0.95, ()),
    (0.75, 0.75, 9, 0.80, ()),
    (0.50, 0.00, 0, 0.90, (0,)),
    (0.00, 0.50, 4, 0.88, (1,)),
    (1.00, 0.50, 4, 0.88, (2,)),
    (0.50, 1.00, 0, 0.90, (3,)),
]


def fir_sprite(k, scale):
    """Fir k at its scale, premultiplied, centred on a 2N canvas."""
    m = model('fir%d' % k)
    s = int(round(N * FIR_SCALE * scale))
    chans = [np.asarray(Image.fromarray(m[..., c], 'F').resize((s, s), Image.BOX)) for c in range(4)]
    small = np.dstack(chans)
    out = np.zeros((2 * N, 2 * N, 4), np.float32)
    o = N - s // 2
    out[o:o + s, o:o + s] = small
    return out


def place(spr, u, v):
    """spr (2N canvas, centred) with its middle at (u, v) of the square."""
    ox = int(round(u * N)) - N
    oy = int(round(v * N)) - N
    full = np.zeros((N, N, 4), np.float32)
    x0, y0 = max(0, ox), max(0, oy)
    x1, y1 = min(N, ox + 2 * N), min(N, oy + 2 * N)
    full[y0:y1, x0:x1] = spr[y0 - oy:y1 - oy, x0 - ox:x1 - ox]
    return full


# --look: a wood as a mass of canopy. The game has only ten forest pieces
# and draws the full forest piece wherever a square has forest on three
# sides or on two opposite ones, so that piece makes most of a wood's
# outline as well as its middle. Its trees are many small firs at uneven
# places, each crown wholly inside the square, so that along an open side
# the wood ends in a row of crowns and not in trees cut in half; the round
# trees stand only in the pieces at the wood's ends and corners, so that no
# pale tree repeats in every square of the middle.
WOOD_FIRS = (0, 1, 2, 3, 5, 6, 7, 8)
WOOD_ROUND = (4, 9)


WOOD_CROSS = 0.22   # the most of a crown's width that may lie over a side
WOOD_CORNER = 0.12  # how far a crown over a side keeps from the corners
SEED_WOOD = 338


def wood_ok(u, v, c):
    """Whether a crown c across at (u, v) may stand in the full piece: wholly
    inside, or over one side by no more than WOOD_CROSS of its width and
    clear of the corners, so that a crown over a side is never near a
    neighbour's other sides."""
    r = c / 2
    over_sides = 0
    for d, along in ((u, v), (1 - u, v), (v, u), (1 - v, u)):
        if d >= r + 0.01:
            continue
        if r - d > WOOD_CROSS * c or along < r + WOOD_CORNER or along > 1 - r - WOOD_CORNER:
            return False
        over_sides += 1
    return over_sides <= 1


def wood_layout():
    """The full piece's trees, (u, v, fir, crown across), from a seeded
    scatter on a square that repeats (so the canopy runs on into the next
    square): bigger crowns first, then smaller ones in the gaps left."""
    rng = np.random.default_rng(SEED_WOOD)
    trees = []
    # the crowns over the sides first, so that the canopy runs on across
    # the sides between squares with no seam of bare floor
    for size, tries, seam in ((0.33, 300, True), (0.36, 500, False), (0.31, 800, False), (0.26, 1000, False),
                              (0.21, 1200, False), (0.17, 1500, False)):
        for _ in range(tries):
            c = size * (0.92 + 0.16 * rng.random())
            u, v = rng.random(), rng.random()
            if seam:
                d = c / 2 - WOOD_CROSS * c * rng.random()
                d = d if rng.random() < 0.5 else 1 - d
                if rng.random() < 0.5:
                    u = d
                else:
                    v = d
            if not wood_ok(u, v, c):
                continue
            ok = True
            for t in trees:
                du = abs(u - t[0]); du = min(du, 1 - du)
                dv = abs(v - t[1]); dv = min(dv, 1 - dv)
                if np.hypot(du, dv) < 0.80 * (c + t[3]) / 2:
                    ok = False
                    break
            if ok:
                trees.append((u, v, WOOD_FIRS[len(trees) % len(WOOD_FIRS)], c))
    return trees


def wood_sprite(k, c, tone=1.1):
    """Tree k with a crown c squares across, premultiplied, centred on a 2N
    canvas; a little lighter than captured, as the crowns now cover more of
    the darker floor."""
    m = model('fir%d' % k)
    s = int(round(N * c / CROWN))
    chans = [np.asarray(Image.fromarray(m[..., ch], 'F').resize((s, s), Image.BOX)) for ch in range(4)]
    small = np.dstack(chans)
    small[..., :3] *= tone
    out = np.zeros((2 * N, 2 * N, 4), np.float32)
    o = N - s // 2
    out[o:o + s, o:o + s] = small
    return out


def write_woods():
    layout = wood_layout()
    for name, (kind, hood) in HOODS.items():
        if kind != 'forest':
            continue
        forest = [hood[s] == 'F' for s in SIDE_AT]
        open_sides = [not f for f in forest]
        full = name == 'forest'
        if full:
            ground = opaque(T['floor'])
        else:
            # the end and corner pieces: the floor going to grass towards the
            # open sides, round at an outside corner
            d = edge_dist(open_sides, U, V, 0.02, 0.06, 0.40)
            ground = opaque(mix(T['grass'], T['floor'], np.where(d > 5, 1.0, smooth(0.04, 0.26, d))))
        trees = np.zeros((N, N, 4), np.float32)
        for (u, v, k, c) in layout:
            keep = True
            if not full:
                dd = edge_dist(open_sides, np.array([[u]]), np.array([[v]]), 0.02, 0.06, 0.40)[0, 0]
                keep = dd >= c / 2 + 0.04
            if keep:
                trees = over(trees, place(wood_sprite(k, c), u, v))
            # the part of the next square's crown that comes over a side
            # that is forest (a crown never comes over a side that is not)
            for s, (du, dv) in enumerate(((0, -1), (-1, 0), (1, 0), (0, 1))):
                cu, cv = u + du, v + dv
                r = c / 2
                if cu + r <= 0 or cu - r >= 1 or cv + r <= 0 or cv - r >= 1:
                    continue
                if forest[s]:
                    trees = over(trees, place(wood_sprite(k, c), cu, cv))
        if not full:
            # a round tree or two where the firs stop short of an open side,
            # a little darker than in the 3D view so it is not the brightest
            # thing in the wood
            nu = int(open_sides[2]) - int(open_sides[1])
            nv = int(open_sides[3]) - int(open_sides[0])
            u, v = (0.66, 0.62) if all(open_sides) else (0.5 + 0.20 * nu, 0.5 + 0.20 * nv)
            c = 0.38
            u = min(max(u, c / 2 + 0.03), 1 - c / 2 - 0.03)
            v = min(max(v, c / 2 + 0.03), 1 - c / 2 - 0.03)
            k = WOOD_ROUND[len(name) % 2]
            trees = over(place(wood_sprite(k, c, 1.0), u, v), trees)
        # the shadows, which fall to the south east, so also from the trees
        # of the squares to the north, west and north west where those are
        # forest (taken as the full piece's), so that a wood's shade runs on
        # across the sides between its squares
        P = N // 2
        caster = np.zeros((N + P, N + P), np.float32)
        caster[P:, P:] = trees[..., 3]
        north, west = forest[0], forest[1]
        for (du, dv, there) in ((0, -1, north), (-1, 0, west), (-1, -1, north and west)):
            if not there:
                continue
            for (u, v, k, c) in layout:
                cu, cv = u + du, v + dv
                if cu + c / 2 <= -P / N or cv + c / 2 <= -P / N or cu - c / 2 >= 0 and cv - c / 2 >= 0:
                    continue
                a = wood_sprite(k, c)[..., 3]
                ox = int(round(cu * N)) - N + P
                oy = int(round(cv * N)) - N + P
                x0, y0 = max(0, ox), max(0, oy)
                x1, y1 = min(N + P, ox + 2 * N), min(N + P, oy + 2 * N)
                if x1 > x0 and y1 > y0:
                    caster[y0:y1, x0:x1] = np.maximum(caster[y0:y1, x0:x1], a[y0 - oy:y1 - oy, x0 - ox:x1 - ox])
        sh = shadow_of(caster, 0.30, 3)[P:, P:]
        # faded out towards an open side, where the grass beyond has none
        sh *= np.where(full, 1.0, smooth(0.0, 0.10, edge_dist(open_sides, U, V)))
        c = shade(ground, sh, 0.45)
        c = over(c, trees)
        put(name, c)
        if full:
            note_mean('Forest', c)


def write_forests():
    if LOOK:
        write_woods()
        return
    sprites = {}
    for (u, v, k, sc, needs) in LATTICE:
        sprites[(k, sc)] = fir_sprite(k, sc)
    for name, (kind, hood) in HOODS.items():
        if kind != 'forest':
            continue
        forest = [hood[s] == 'F' for s in SIDE_AT]
        open_sides = [not f for f in forest]
        d = edge_dist(open_sides, U, V, 0, 0.02, 0.35)
        w = np.where(d > 5, 1.0, smooth(0.0, 0.30, d))
        ground = opaque(mix(T['grass'], T['floor'], w))
        trees = np.zeros((N, N, 4), np.float32)
        r = 0.5 * CROWN * FIR_SCALE
        for (u, v, k, sc, needs) in LATTICE:
            if needs and not all(forest[s] for s in needs):
                continue
            if not needs:
                # clear of every side that is not forest
                dd = edge_dist(open_sides, np.array([[u]]), np.array([[v]]))[0, 0]
                if dd < r * sc * 0.9:
                    continue
            trees = over(trees, place(sprites[(k, sc)], u, v))
        # the firs' shadows on the floor, faded out towards the sides so that
        # none stops short at a square's edge
        sh = shadow_of(trees[..., 3], 0.35, 3)
        edge = np.minimum(np.minimum(U, 1 - U), np.minimum(V, 1 - V))
        sh *= smooth(0.0, 0.08, edge)
        c = shade(ground, sh, 0.45)
        c = over(c, trees)
        put(name, c)
        if name == 'forest':
            note_mean('Forest', c)


# ---------------------------------------------------------------- standing things

def standing(m, height, strength=0.42, soft=3):
    """A model alone with its shadow drawn see-through black under it."""
    sh = shadow_of(m[..., 3], height, soft) * strength
    base = np.zeros_like(m)
    base[..., 3] = sh
    return over(base, m)


def outlined(m, r=3, strength=0.55):
    """A thin dark line round a model, so a tank stands out on grass the
    colour of its own paint."""
    a = m[..., 3]
    grown = a.copy()
    for dx in range(-r, r + 1):
        for dy in range(-r, r + 1):
            if dx * dx + dy * dy <= r * r:
                grown = np.maximum(grown, shift(a, dx, dy))
    ring = np.zeros_like(m)
    ring[..., :3] = 0.08 * grown[..., None] * strength
    ring[..., 3] = grown * strength
    return over(ring, m)


# The tanks' facing. From straight above the 3D view's tank is near enough
# the same shape front and back, and its barrel is narrower than a pixel of
# the smaller sprites, so at native size a tank could be read either way
# round. The sprites make the front plain: a lighter glacis, a darker engine
# deck with its exhaust at the back, and a longer, bolder gun with a muzzle.
GLACIS_LIFT = 0.28   # the front's light, added towards white
DECK_DARK = 0.52     # what multiplies the rear deck
EXHAUST_DARK = 0.32  # and the exhaust along the back edge
GUN = np.array([0.14, 0.14, 0.13])
MUZZLE = np.array([0.08, 0.08, 0.08])


def tank_axes(f):
    a = f * 22.5 * np.pi / 180
    ax, ay = np.sin(a), -np.cos(a)
    px, py = U - 0.5, V - 0.5
    along = px * ax + py * ay
    across = np.abs(px * ay - py * ax)
    return along, across


def facing(body, f):
    """The hull lighter at the front and darker at the back, by how far each
    pixel lies along the way the tank faces, measured against the hull's own
    length, so every heading is shaded alike. Colours keep their hue."""
    along, across = tank_axes(f)
    a = body[..., 3]
    solid = a > 0.5
    # the hull's ends: the 3D barrel is too thin to move these percentiles
    front = np.percentile(along[solid], 99)
    back = np.percentile(along[solid], 1)
    t = (along - back) / max(front - back, 1e-3)  # 0 at the back, 1 at the front
    out = body.copy()
    rgb = out[..., :3]  # premultiplied
    lift = GLACIS_LIFT * smooth(0.55, 0.80, t)
    rgb = rgb + (a[..., None] - rgb) * lift[..., None]
    deck = 1 - (1 - DECK_DARK) * smooth(0.46, 0.22, t)
    rgb = rgb * deck[..., None]
    exhaust = 1 - (1 - EXHAUST_DARK / DECK_DARK) * smooth(0.12, 0.05, t)
    rgb = rgb * exhaust[..., None]
    out[..., :3] = rgb
    return out


def with_barrel(body, f, d):
    """The tank with its gun drawn bold at density d, from the turret out to
    the sprite's edge, with a wider muzzle at its end: the 3D view's barrel
    is narrower than a pixel of the smaller sprites, and without it a tank's
    front and back look alike."""
    along, across = tank_axes(f)
    half = {1: 0.052, 2: 0.036}.get(d, 0.026)
    line = (along > 0.10) & (along < 0.495) & (across < half)
    tip = (along > 0.42) & (along < 0.495) & (across < half * 1.6)
    m = np.zeros_like(body)
    gun = np.where(tip[..., None], MUZZLE[None, None, :], GUN[None, None, :])
    shape = line | tip
    m[..., :3] = gun * shape[..., None]
    m[..., 3] = shape
    return over(body, m)


# --look: the gun as wide against the hull as the classic tank's (two pixels
# of a ten pixel hull at native size), pale with a near-black edge so that it
# shows on the hull, on grass and on a black road alike, from the turret's
# middle out past the front to the sprite's edge. The pale core is a whole
# number of pixels wide at every density (half widths in squares, by
# density); the edge is half a pixel at native size beyond the hull and a
# whole one over it (as the classic tank's turret is dark either side of its
# gun), a pixel or more above native size.
GUN_CORE = {1: 0.0625, 2: 0.03125, 3: 0.03125, 4: 0.03125}
GUN_EDGE = {1: 0.03125, 2: 0.03125, 3: 0.0208, 4: 0.0234}
GUN_PALE = np.array([0.78, 0.79, 0.80])
GUN_DARK = 0.06
GUN_FROM, GUN_TO = 0.0, 0.495


def wide_barrel(body, f, d, front):
    along, across = tank_axes(f)
    core, edge = GUN_CORE[d], GUN_EDGE[d]
    e = np.where((along < front) & (d == 1), 0.0625, edge)
    shape = (along >= GUN_FROM - e) & (along <= GUN_TO) & (across <= core + e)
    pale = (across < core) & (along > GUN_FROM) & (along < GUN_TO - edge)
    out = body.copy()
    col = np.where(pale[..., None], GUN_PALE[None, None, :], GUN_DARK)
    out[..., :3] = np.where(shape[..., None], col, out[..., :3])
    out[..., 3] = np.where(shape, 1.0, out[..., 3])
    return out


def hull_front(m, f):
    along, _ = tank_axes(f)
    return np.percentile(along[m[..., 3] > 0.5], 99)


def write_tanks():
    for side in ('self', 'good', 'evil'):
        for f in range(16):
            for kind in ('', 'boat'):
                name = 'tank_%s%s_%02d' % (side, kind, f)
                raw = model(name)
                m = facing(raw, f)
                body = standing(outlined(m), 0.22, 0.34)
                if LOOK:
                    # the hull's front from the tank alone, as on land
                    front = hull_front(model('tank_%s_%02d' % (side, f)), f)
                    put(name, lambda d, body=body, f=f, front=front: wide_barrel(body, f, d, front))
                else:
                    put(name, lambda d, body=body, f=f: with_barrel(body, f, d))


# ---------------------------------------------------------------- pillboxes

# A pillbox's sixteen pictures, armour 0 (dead) to 15 (whole), must each look
# plainly different at native size. The 3D view's own damage changes too
# little from one to the next seen from above, so the sprites add to it, one
# of two ways (--pills):
#   A  the 3D view's damage made bolder: from the whole pillbox, the roof's
#      eight panels broken one by one, each first cracked and darkened and
#      then gone to the burnt-out shell inside (the dead pillbox's own
#      picture, scorched), the concrete darker and greyer the weaker it is;
#      the team-coloured skirt stays.
#   B  a gauge on the team-coloured skirt that empties as the armour goes:
#      clockwise from north, the share of the ring still bright is the armour
#      left; the rest is dark. The 3D view's own damage is underneath.
#   AB both: A's damage first, then B's gauge on the skirt (A leaves the
#      skirt as it was, so the gauge reads the same at every level).
PILLS = 'A'
R_IN = 0.372      # the octagon distance where the skirt starts
R_OUT = 0.468     # and where it ends
# the order the panels go in, by octagon side (0 north, clockwise)
PANEL_ORDER = [0, 5, 2, 7, 4, 1, 6, 3]

_px, _py = U - 0.5, V - 0.5
OCT = np.maximum(np.maximum(np.abs(_px), np.abs(_py)), (np.abs(_px) + np.abs(_py)) / np.sqrt(2))
THETA = np.mod(np.arctan2(_px, -_py), 2 * np.pi)  # 0 north, clockwise
RAD = np.hypot(_px, _py)


def panel_mask(k):
    """Panel k of the roof (centred on octagon side k), soft at its seams."""
    centre = k * np.pi / 4
    off = np.abs(np.mod(THETA - centre + np.pi, 2 * np.pi) - np.pi)
    inside = smooth(np.pi / 8 + 0.03, np.pi / 8 - 0.03, off)
    return inside * smooth(R_IN + 0.006, R_IN - 0.006, OCT) * smooth(0.10, 0.125, RAD)


def pill_damage_a(whole, dead, armour):
    """Approach A: the whole pillbox's capture (premultiplied) broken by
    rule, dead the dead pillbox's capture. Every level starts from the same
    whole pillbox, so the only changes from one to the next are these, and
    each is plain: one more panel cracked, or that panel gone."""
    hits = 15 - armour
    if armour == 0:
        gone, cracked = 8, 0
    else:
        gone, cracked = hits // 2, hits % 2
    inner = smooth(R_IN + 0.006, R_IN - 0.006, OCT)
    out = whole.copy()
    # the concrete and the dome darker and greyer the weaker the pillbox is
    dim = 1 - 0.30 * (hits / 15.0) * inner
    lum = out[..., :3].mean(axis=2, keepdims=True)
    grey = (0.35 * hits / 15.0 * inner)[..., None]
    out[..., :3] = (out[..., :3] * (1 - grey) + lum * grey) * dim[..., None]
    # a panel gone: the burnt-out shell inside, scorched nearly black
    shell = dead.copy()
    soot = 0.30 + 0.10 * sqn(U, V, 9, 91)
    shell[..., :3] *= (soot * (1 - 0.30 * smooth(0.30, 0.05, RAD)))[..., None]
    for i in range(gone):
        w = panel_mask(PANEL_ORDER[i])[..., None]
        out = out * (1 - w) + shell * w
    if cracked:
        k = PANEL_ORDER[gone]
        w = panel_mask(k)
        # cracked: a little darker, split down its middle by a wide dark
        # crack, so it is neither whole nor gone
        centre = k * np.pi / 4
        off = np.mod(THETA - centre + np.pi, 2 * np.pi) - np.pi
        split = smooth(0.16, 0.10, np.abs(off + 0.10 * np.sin(RAD * 40))) * w
        out[..., :3] *= (1 - 0.15 * w - 0.75 * split)[..., None]
    if armour == 0:
        # dead: the dome gone with the rest
        w = (inner * smooth(0.13, 0.10, RAD))[..., None]
        out = out * (1 - w) + shell * w
    return out


def pill_gauge_b(m, armour):
    """Approach B: the skirt bright for the armour left, dark for the rest."""
    ring = smooth(R_IN - 0.004, R_IN + 0.010, OCT) * (m[..., 3] > 0.02)
    share = armour / 15.0
    # soft by about a canvas pixel along the ring
    t = THETA / (2 * np.pi)
    edge = 0.8 / (2 * np.pi * 0.42 * N)
    lit = smooth(share + edge, share - edge, t) if armour < 15 else np.ones_like(t)
    if armour == 0:
        lit = np.zeros_like(t)
    out = m.copy()
    a = out[..., 3:4]
    rgb = out[..., :3]
    bright = np.clip(rgb * 1.18 + 0.04 * a, 0, None)
    dark = rgb * 0.30
    gauge = mix(dark, bright, lit)
    out[..., :3] = mix(rgb, gauge, ring)
    return out


def pill_dead_look(whole, dead):
    """--look: a dead pillbox as the last step of the B gauge, not a hole.
    Built as armour 1 is (A's damage, then B's gauge) with the last roof
    panel gone too, so the skirt is the gauge's dark all the way round with
    nothing breaking it, and the team-coloured dome stays in the middle so
    the side still reads. The burnt roof between them a little darker than
    at armour 1 and split by a few cracks, so it reads as a ruined pillbox
    rather than a crater."""
    out = pill_damage_a(whole, dead, 1)
    shell = dead.copy()
    soot = 0.30 + 0.10 * sqn(U, V, 9, 91)
    shell[..., :3] *= (soot * (1 - 0.30 * smooth(0.30, 0.05, RAD)))[..., None]
    w = panel_mask(PANEL_ORDER[7])[..., None]
    out = out * (1 - w) + shell * w
    # the roof between the skirt and the dome: darker, with a few cracks
    inner = smooth(R_IN + 0.006, R_IN - 0.006, OCT)
    roof = inner * smooth(0.12, 0.15, RAD)
    crack = np.zeros_like(OCT)
    for k in (0.4, 2.3, 3.9, 5.4):
        off = np.mod(THETA - k - 0.10 * np.sin(RAD * 41 + 3 * k) + np.pi, 2 * np.pi) - np.pi
        crack = np.maximum(crack, smooth(0.016, 0.008, np.abs(np.sin(off)) * RAD) * (np.abs(off) < 1.0))
    out[..., :3] *= (1 - roof * (0.20 + 0.60 * crack))[..., None]
    out = pill_gauge_b(out, 0)
    # the dome as bright as the whole pillbox's, ringed in near black so it
    # stands off the dark roof
    out = pill_bright_dome(out, whole)
    ring = smooth(0.110, 0.122, RAD) * smooth(0.150, 0.138, RAD) * (out[..., 3] > 0.02)
    out[..., :3] = mix(out[..., :3], np.minimum(out[..., :3], 0.06 * out[..., 3:4]), ring[..., None])
    return out


def pill_bright_dome(m, whole):
    """--look: the team-coloured dome in the middle at the whole pillbox's
    brightness, whatever the armour; the skirt's gauge shows the health."""
    w = smooth(0.125, 0.105, RAD)[..., None]
    return m * (1 - w) + whole * w


def write_pills_bases():
    for side in ('good', 'evil'):
        dead = model('pillbox_%s_00' % side)
        whole = model('pillbox_%s_15' % side)
        for armour in range(16):
            name = 'pillbox_%s_%02d' % (side, armour)
            m = model(name)
            if LOOK and armour == 0:
                m = pill_dead_look(whole, dead)
            else:
                if PILLS in ('A', 'AB'):
                    m = pill_damage_a(whole, dead, armour)
                if PILLS in ('B', 'AB'):
                    m = pill_gauge_b(m, armour)
                if LOOK and armour < 15:
                    m = pill_bright_dome(m, whole)
            c = opaque(T['grass'])
            c = shade(c, shadow_of(m[..., 3], 0.30, 3), 0.45)
            c = over(c, m)
            put(name, c)
            if side == 'evil' and armour == 15:
                put('pillbox_evil15', c)
    for side in ('good', 'evil', 'neutral'):
        name = 'base_%s' % side
        m = model(name)
        c = opaque(T['grass'])
        c = shade(c, shadow_of(m[..., 3], 0.06, 2), 0.45)
        c = over(c, m)
        put(name, c)


def crop_box(m, w, h, cx, cy):
    """A w x h (native pixels) box of a model capture, its middle at canvas
    pixel (cx, cy)."""
    cw, ch = w * N // 16, h * N // 16
    x0 = int(round(cx - cw / 2))
    y0 = int(round(cy - ch / 2))
    return m[y0:y0 + ch, x0:x0 + cw].copy()


# --look: the builder drawn by hand, pixel by pixel at each size, filling
# the whole 3 x 4 box the game gives him as the classic skin's builder does
# (the 3D view's figure seen from above is a head and shoulders under two
# pixels across). A standing figure, front on: a cream helmet, an orange
# jacket and blue trousers, ringed in near black so he reads on grass, road,
# paving, rubble, forest and water alike. The three frames are the classic
# skin's walk: legs apart, then the left leg out, then the right.
#   K outline  H helmet  h helmet shade  F face, hands  J jacket
#   L jacket lit  j jacket shade  P trousers
BUILDER_PAL = {
    'K': (24, 20, 16), 'H': (238, 228, 200), 'h': (186, 172, 140), 'F': (226, 172, 130),
    'J': (240, 122, 36), 'L': (255, 172, 92), 'j': (178, 80, 24), 'P': (72, 98, 150),
}
_B4_TOP = ['....KKKK....',
           '...KHHHHK...',
           '..KHHHHHhK..',
           '..KKFFFFKK..',
           '...KFFFFK...',
           '.KKJJJJJJKK.',
           'KLLJJJJJJjjK',
           'KLJJJJJJJJjK',
           'KFKJJJJJJKFK',
           'KKKJJJJJjKKK',
           '..KPPPPPPK..',
           '..KPPKKPPK..']
_B3_TOP = ['...KKK...',
           '..KHHhK..',
           '.KHHHHhK.',
           '..KFFFK..',
           '.KKJJJKK.',
           'KLJJJJJjK',
           'KLJJJJJjK',
           'KFKJJJKFK',
           '.KKPPPKK.',
           '.KPPKPPK.']
_B2_TOP = ['.KHHK.',
           '.KFFK.',
           'KLJJjK',
           'KJJJJK',
           'KJJJjK',
           '.KPPK.']
BUILDER = {
    1: [['.H.', 'JJJ', '.P.', 'P.P'],
        ['.H.', 'JJJ', 'PP.', '..P'],
        ['.H.', 'JJJ', '.PP', 'P..']],
    2: [_B2_TOP + ['KPKKPK', 'KK..KK'],
        _B2_TOP + ['KPKPK.', 'KK.KK.'],
        _B2_TOP + ['.KPKPK', '.KK.KK']],
    3: [_B3_TOP + ['KPPK.KPPK', 'KKKK.KKKK'],
        _B3_TOP + ['KPPKKPPK.', 'KKK..KKK.'],
        _B3_TOP + ['.KPPKKPPK', '.KKK..KKK']],
    4: [_B4_TOP + ['.KPPK..KPPK.', '.KPPK..KPPK.', 'KKKKK..KKKKK', 'KKKKK..KKKKK'],
        _B4_TOP + ['.KPPK.KPPK..', '.KPPK.KPPK..', 'KKKKKKKKKK..', 'KKKKKKKKKK..'],
        _B4_TOP + ['..KPPK.KPPK.', '..KPPK.KPPK.', '..KKKKKKKKKK', '..KKKKKKKKKK']],
}


def save_png(name, d, out8):
    fn = '%s.png' % name if d == 1 else '%s@%dx.png' % (name, d)
    Image.fromarray(out8, 'RGBA').save(os.path.join(OUT, fn), optimize=True)


def put_pixels(name, rows_at, pal):
    """A sprite drawn pixel by pixel: rows_at(d) the rows of letters at
    density d, '.' see-through."""
    if ONLY is not None and name not in ONLY:
        return
    w, h = native_size(name)
    for d in (1, 2, 3, 4):
        rows = rows_at(d)
        assert len(rows) == h * d and all(len(r) == w * d for r in rows), (name, d)
        out8 = np.zeros((h * d, w * d, 4), np.uint8)
        for y, r in enumerate(rows):
            for x, ch in enumerate(r):
                if ch != '.':
                    out8[y, x] = pal[ch] + (255,)
        save_png(name, d, out8)
    written.append(name)


def zoom(m, k):
    """m (premultiplied, square) k times larger about its middle."""
    h, w = m.shape[:2]
    out = []
    for c in range(4):
        im = Image.fromarray(m[..., c].astype(np.float32), 'F')
        big = im.resize((int(round(w * k)), int(round(h * k))), Image.BICUBIC)
        x0 = (big.width - w) // 2
        y0 = (big.height - h) // 2
        out.append(np.asarray(big.crop((x0, y0, x0 + w, y0 + h))))
    return np.clip(np.dstack(out), 0, 1)


def dilate(mask, r):
    """mask grown by r pixels (a disc)."""
    out = mask.copy()
    ri = int(np.ceil(r))
    for dy in range(-ri, ri + 1):
        for dx in range(-ri, ri + 1):
            if dx * dx + dy * dy <= r * r + 1e-6:
                out = np.maximum(out, shift(mask, dx, dy))
    return out


# --look: the parachute as wide as the classic skin's (14 pixels of 16), and
# ringed in near black a pixel wide at every size.
CHUTE_ZOOM = 1.35


def chute_at(m, d):
    canopy = (m[..., 3] > 0.5).astype(np.float32)
    # a whole pixel or more, wherever the edge falls
    ring = np.clip(dilate(canopy, 1.5 * N / 16.0 / d) - canopy, 0, 1)
    k = np.array(BUILDER_PAL['K'], np.float32) / 255.0
    rim = np.zeros_like(m)
    rim[..., :3] = k * ring[..., None]
    rim[..., 3] = ring
    c = over(rim, m)
    # a lower shadow than the small chute's, so it stays inside the square
    return standing(c, 0.12, 0.30, 3)


def write_small():
    put('mine', standing(model('mine'), 0.04, 0.35, 2))
    if LOOK:
        for i in range(3):
            put_pixels('lgm_frame%d' % i, lambda d, i=i: BUILDER[d][i], BUILDER_PAL)
        chute = zoom(model('lgm_helicopter'), CHUTE_ZOOM)
        put('lgm_helicopter', lambda d: chute_at(chute, d))
    else:
        for i in range(3):
            name = 'lgm_frame%d' % i
            w, h = native_size(name)
            put(name, crop_box(standing(model(name), 0.12, 0.35, 1), w, h, N / 2, N / 2))
        put('lgm_helicopter', standing(model('lgm_helicopter'), 0.30, 0.30, 3))
    for d in range(16):
        name = 'shell_%02d' % d
        w, h = native_size(name)
        a = d * 22.5 * np.pi / 180
        dx, dy = np.sin(a), -np.cos(a)
        reach = 0.5 * (abs(dx) * w + abs(dy) * h) / 16
        shift_sq = reach - 0.17 * 0.85 - 0.01
        cx = N / 2 - dx * shift_sq * N
        cy = N / 2 - dy * shift_sq * N
        put(name, crop_box(model(name), w, h, cx, cy))
    for k in range(8):
        name = 'explosion%d' % (k + 1)
        m = model(name)
        r = np.hypot(U - 0.5, V - 0.5)
        m = m * smooth(0.5, 0.42, r)[..., None]
        put(name, m)


# ---------------------------------------------------------------- main

if __name__ == '__main__':
    for _a in sys.argv[1:]:
        if _a.startswith('--pills='):
            PILLS = _a.split('=', 1)[1].upper()
    assert PILLS in ('A', 'B', 'AB'), PILLS
    # the game's sprite sizes, from its table (sizes.txt: name w h)
    for line in open(os.path.join(HERE, 'sizes.txt')):
        n, w, h = line.split()
        SIZES[n] = (int(w), int(h))
    write_plain()
    write_crater_pieces()
    if ONLY is not None:
        print('mini_2d: wrote %s' % ' '.join(n for n in written if n in ONLY))
        raise SystemExit(0)
    write_water()
    write_boats()
    write_roads()
    write_buildings()
    write_forests()
    write_tanks()
    write_pills_bases()
    write_small()
    missing = [n for n in SIZES if n not in written]
    print('mini_2d: %d sprites, %d files; not written: %s' % (len(written), 4 * len(written), ' '.join(missing)))

    def hx(c):
        c = np.clip(c, 0, 1)
        return '#%02x%02x%02x' % tuple(int(x * 255 + 0.5) for x in c)
    with open(os.path.join(WORK, 'mappalette.txt'), 'w') as f:
        for k in ('Grass', 'Swamp', 'Rubble', 'Crater', 'Forest', 'Road', 'River', 'DeepSea', 'Boat',
                  'Building', 'HalfBuilding'):
            f.write('%s=%s\n' % (k, hx(means[k])))
    print(open(os.path.join(WORK, 'mappalette.txt')).read())
