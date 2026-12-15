# Diorama skin generator

Makes "Diorama", a skin whose map sprites are the 3D view's built-in
look seen from straight above. It writes `skin.ini` (`[Skin]` and
`[MapPalette]`, plus a `[Scene3d]` section that only darkens the deep sea)
and the 303 map sprites the 2D view draws, each at native
size and at `@2x`, `@3x` and `@4x`, and one 3D model, `3d/base.glb` (1,214
files, about 3 MB). The 3D view otherwise keeps its built-in look with the
skin active, but for the gulls and ducks: a skin with 3D parts of its own has
them only if it gives their models. The `[Scene3d]` keys are
`WaterAbsorption=4` and `WaterOpacity=0.75`: the sea is a little clearer
and the sea bed under it fades to navy with depth. The skin is not part of this repository.

A base has a square pad and a square pale middle where the built-in base has
round ones, in the sprites and in `3d/base.glb`, so that a base and a pillbox
in the same colour are told apart by shape. Both are made from the built-in
base by `squareBase` in `builtin_2d.c`; the rest of the base, its flag
included, is the built-in one's.

`builtin_2d.c` draws the game's own built-in meshes (`scene3dModel*` from
the `scene3d` library) from straight above with a small rasteriser of its
own, lit and shaded by the 3D view's rules, and draws the ground by rule
from the ground builder's colours (`scene3dGroundColoursBuiltIn`) and sizes
and the shader's surface patterns, on noise that repeats every map square so
each piece meets its neighbours. It links `src/bolo/screencalc.c` and checks
that every edge piece's neighbours make the game draw that piece; it exits 1
if any does not. No GPU and no window are used.

The pieces craters join with (`crater_above` ... `crater_middle`) are the
lone crater's painted dish opened towards each side another crater is on:
there the dish runs on at its full depth and in its earth's colour to the
square's side, so the next piece carries on the same hollow.

## What it needs

A CMake build of this repository configured with
`-DWINBOLO_BUILD_SKIN_GEN=ON` (Linux; off by default, so a normal build and
the packages do not have these programs). The programs go in
`<build>/skin-gen`:

- `builtin_2d` (target `SkinGenDiorama`), linked against `scene3d`.
- `tile_test` (target `SkinGenTileTest`, from `../common`), for checking.

`cmake --build <build> --target SkinGen` builds both, with the other
generators' programs. No GPU and no Vulkan driver are needed. The checking
scripts in `../common` need Python 3 with
Pillow (and numpy for `seamcheck.py`).

## Running it

```
tools/skin-gen/diorama/build_skin.sh <build folder> [skin folder] [--pills=A|B|AB|0] [--facing=1|0] [--look=1|0]
```

builds `builtin_2d`, empties the skin folder's PNGs, `skin.ini` and
`3d/base.glb`, and writes the skin there, in about five seconds. With no skin folder the skin
goes to `<build folder>/skin-gen/out/diorama`. It will not write into the
repository's `data/skins`. Or run the program itself:

```
<build>/skin-gen/builtin_2d <skin folder> [--pills=A|B|AB|0] [--facing=1|0] [--look=1|0]
```

To use the skin, copy the folder into the game's skins folder and pick
"Diorama" in the skin picker; Tile detail "High detail" or "Match to zoom"
uses the `@Nx` art.

Options:

- `--pills` picks how a pillbox's sixteen armour levels are told apart:
  - `A` (the program's default): the damage made bold. The eight wall
    pieces go in the 3D view's order, each first cracked (scorched dark,
    black crack) then gone (a burnt-out hole); standing pieces are darker
    the weaker the pillbox is. Footing and cap keep the team colour.
  - `B`: a gauge on the footing, bright clockwise from north for the armour
    left, dark for the rest; the model's own damage unchanged. `skin.ini`'s
    Name is "Diorama (health marker)" and its Notes say so.
  - `AB` (the default of `build_skin.sh`, and how the skin in use is made):
    both, with Name "Diorama".
  - `0`: the model's own damage only.
- `--facing=1` (the default) draws the tanks with a lighter front, a darker
  rear deck and exhaust and a bold gun with a wider muzzle, drawn at each
  density on its own; `--facing=0` draws the tanks as the model is.
- `--look=1` (the default) draws the map for reading at a glance:
  near-black roads, crossings and bridge decks, paving a little lighter than
  the road, dark rough rubble, every wall square the same roof and parapet
  edged in near black (a line of wall the same as a block), woods as a
  canopy scattered over a repeating square with crowns running on across
  the sides between squares, half walls as broken stumps of the wall's stone
  over rubble, a larger builder and parachute, and a wide pale gun with a
  near-black edge on every tank. `--look=0` keeps the 3D view's own colours
  for all of these. The 3D view is not touched either way.

## Checking a skin

```
<build>/skin-gen/tile_test <skin folder> <density 1-4> <out.png> [map.txt]
python3 tools/skin-gen/common/seamcheck.py <out.png> <16 x density>
python3 tools/skin-gen/common/contact2d.py sheet <skin folder> <out.png> grey|grass [density]
python3 tools/skin-gen/common/contact2d.py zoom <skin folder> <out.png> <scale> <sprite name>...
```

`tile_test` lays a made-up map (or a map text file) out of the skin's
sprites with each square's piece chosen by `screencalc.c`, as the 2D view
does, and says which pieces it never reached. `seamcheck.py` measures how
hard square sides meet in that picture. `contact2d.py` makes contact sheets.
