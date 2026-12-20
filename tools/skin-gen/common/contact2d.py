#!/usr/bin/env python3
"""Contact sheets of a skin's 2D sprites. Plain PIL.

contact2d.py sheet SKIN OUT.png BACKGROUND [density]
    every sprite the skin holds, grouped, names under them, on BACKGROUND
    ("grey" or "grass": the skin's own grass tile repeated)
contact2d.py zoom SKIN OUT.png SCALE name name ...
    the named sprites at 1x, blown up SCALE times without smoothing, beside
    the @4x file blown up SCALE/4 times
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFont

GROUPS = [
    ("tanks", ["tank_self_", "tank_good_", "tank_evil_"]),
    ("tanks on boats", ["tank_selfboat_", "tank_goodboat_", "tank_evilboat_"]),
    ("pillboxes", ["pillbox_good_", "pillbox_evil_", "pillbox_evil15"]),
    ("bases, boats, mine, builder", ["base_", "boat", "mine", "lgm_"]),
    ("shells and explosions", ["shell_", "explosion"]),
    ("plain ground", ["grass", "swamp", "rubble", "crater", "shot_building"]),
    ("forest", ["forest"]),
    ("river and deep sea", ["river_", "deep_sea"]),
    ("road", ["road_"]),
    ("buildings", ["building_"]),
]


def font(size):
    for f in ("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
              "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf"):
        if os.path.exists(f):
            return ImageFont.truetype(f, size)
    return ImageFont.load_default()


def names(skin):
    out = []
    for n in sorted(os.listdir(skin)):
        if n.endswith(".png") and "@" not in n:
            out.append(n[:-4])
    return out


def sortkey(n):
    import re
    parts = re.split(r"(\d+)", n)
    return [int(p) if p.isdigit() else p for p in parts]


def sheet(skin, out, bg, density=4):
    all_names = names(skin)
    used = set()
    grouped = []
    for title, prefixes in GROUPS:
        g = [n for n in all_names if any(n.startswith(p) for p in prefixes) and n not in used]
        g.sort(key=sortkey)
        used.update(g)
        grouped.append((title, g))
    rest = [n for n in all_names if n not in used]
    if rest:
        grouped.append(("other", rest))
    cell = 16 * density
    cw, ch, cols = cell + 70, cell + 18, 16
    f, ft = font(10), font(16)
    rows = sum((len(g) + cols - 1) // cols for _, g in grouped)
    W = cols * cw + 16
    H = rows * ch + len(grouped) * 26 + 16
    img = Image.new("RGB", (W, H), (128, 128, 128))
    if bg == "grass":
        tile = Image.open(f"{skin}/grass@{density}x.png").convert("RGB")
        for y in range(0, H, tile.height):
            for x in range(0, W, tile.width):
                img.paste(tile, (x, y))
    d = ImageDraw.Draw(img)
    y = 8
    textc = (255, 255, 255) if bg == "grass" else (0, 0, 0)
    for title, g in grouped:
        d.rectangle((8, y, 8 + d.textlength(title, font=ft) + 8, y + 20), fill=(20, 20, 26))
        d.text((12, y + 1), title, fill=(240, 240, 240), font=ft)
        y += 26
        for i, n in enumerate(g):
            x = 8 + (i % cols) * cw
            yy = y + (i // cols) * ch
            p = f"{skin}/{n}@{density}x.png"
            if not os.path.exists(p):
                p = f"{skin}/{n}.png"
            s = Image.open(p).convert("RGBA")
            img.paste(s, (x + (cell - s.width) // 2, yy + (cell - s.height) // 2), s)
            label = n.replace("building_", "b_").replace("road_", "r_")
            tw = d.textlength(label, font=f)
            d.rectangle((x - 1, yy + cell + 1, x + tw + 1, yy + cell + 13), fill=(20, 20, 26))
            d.text((x, yy + cell + 1), label, fill=(235, 235, 240), font=f)
        y += ((len(g) + cols - 1) // cols) * ch
    img.save(out)


def zoom(skin, out, scale, wanted):
    f = font(14)
    cells = []
    for n in wanted:
        a = Image.open(f"{skin}/{n}.png").convert("RGBA")
        b = Image.open(f"{skin}/{n}@4x.png").convert("RGBA")
        a = a.resize((a.width * scale, a.height * scale), Image.NEAREST)
        b = b.resize((b.width * scale // 4, b.height * scale // 4), Image.NEAREST)
        w = a.width + b.width + 12
        h = max(a.height, b.height) + 22
        c = Image.new("RGB", (w, h), (128, 128, 128))
        c.paste(a, (0, 22), a)
        c.paste(b, (a.width + 12, 22), b)
        ImageDraw.Draw(c).text((2, 2), n + "  (1x | @4x)", fill=(0, 0, 0), font=f)
        cells.append(c)
    cols = 4
    cw = max(c.width for c in cells) + 8
    chh = max(c.height for c in cells) + 8
    rows = (len(cells) + cols - 1) // cols
    img = Image.new("RGB", (cw * min(cols, len(cells)), chh * rows), (90, 90, 96))
    for i, c in enumerate(cells):
        img.paste(c, ((i % cols) * cw, (i // cols) * chh))
    img.save(out)


if __name__ == "__main__":
    if sys.argv[1] == "sheet":
        sheet(sys.argv[2], sys.argv[3], sys.argv[4], int(sys.argv[5]) if len(sys.argv) > 5 else 4)
    else:
        zoom(sys.argv[2], sys.argv[3], int(sys.argv[4]), sys.argv[5:])
