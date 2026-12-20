# Miniature skin generator

Makes the 2D map sprites of the built-in Miniature skin
(`data/skins/miniature`): the Miniature 3D world seen from straight above, so
the classic 2D view and the 3D view show the same world. Everything is drawn
with the game's own 3D drawer, so the colours, materials, grading and
lighting are the skin's.

It writes the 303 map sprites the 2D view draws (tanks, tanks on boats,
pillboxes, bases, boats, the mine, the builder, shells, explosions and every
ground, edge, join and crater piece), each at native size and at `@2x`, `@3x`
and `@4x`: 1,212 PNG files.

## What makes which file in data/skins/miniature

| Files | Made by |
| --- | --- |
| the 1,212 `*.png` beside `skin.ini` | this generator (`build_skin.sh`, `--pills=AB`) |
| the `3d/*.glb` (building pieces, ground cover, firs) | `Scene3dExport --pieces <folder>`, which writes them to `<folder>/3d` (see below) |
| `skin.ini` | written by hand; its `[MapPalette]` ground colours are the ones `mini_2d.py` prints |

## What it needs

- A CMake build of this repository configured with
  `-DWINBOLO_BUILD_SKIN_GEN=ON` (Linux; it is off by default, so a normal
  build and the packages do not have these programs). The programs go in
  `<build>/skin-gen` (target `SkinGenMiniature` builds both):
  - `mini_shot` (target `SkinGenMiniShot`): `mini_shot.c`, a copy of
    Scene3dShot (`src/tools/scene3d_shot.c`) from when it built its own
    ground and models and drew them with `scene3d_gpu`, with four more
    options: `--ortho W` (straight down, no perspective, W squares across),
    `--sprites FILE` (models from a list: kind, param, colour, place,
    heading, scale), `--no-ground 1` and `--key r,g,b` (that colour where
    nothing is drawn). It links the `scene3d` library. The build copies
    `data/tile.bmp` to `<build>/skin-gen/data/tile.bmp`, where it reads it.
  - `hoods` (target `SkinGenHoods`): the neighbours each edge and join piece
    stands for, checked against the game's `src/bolo/screencalc.c`; writes
    `hoods.txt` and fails if any piece would not be the one the game draws.
  - `tile_test` (target `SkinGenTileTest`, from `../common`), for checking.
- The Mesa software Vulkan driver (lavapipe,
  `/usr/share/vulkan/icd.d/lvp_icd.json`). Nothing is shown on screen: the
  pictures are drawn with `SDL_VIDEODRIVER=offscreen`. The game itself is
  not run.
- Python 3 with numpy and Pillow (made with Python 3.12, numpy 2.4 and
  Pillow 12.2).

## Running it

```
tools/skin-gen/miniature/build_skin.sh <build folder> [skin folder] [--pills=A|B|AB]
```

With no skin folder it makes `<build folder>/skin-gen/out/miniature`: a
fresh copy of `data/skins/miniature` with every sprite written again, which
can be installed and tried as it is. Given a skin folder, only its sprites
are written; `skin.ini` and `3d/` are left as they are. To write the
repository's own sprites, give `data/skins/miniature`. `--pills=AB` is the
default here and is how the committed skin is made.

It takes about eight minutes on lavapipe with one picture drawn at a time
(`MINI2D_THREADS=1`), nearly all of it in `capture.py`. The sprites follow
the 3D view as it is when they are made, so after a change to the drawer,
the models or the ground builder a fresh run can differ from the committed
sprites; compare before committing them.

What runs, all writing into `<build>/skin-gen/miniature-work` except the
last:

1. `hoods > hoods.txt`.
2. `make_swatch.py swatch.map`: a map of wide fields of each ground, of
   craters and shot buildings, of roads and of rivers with a bridge, for the
   ground pictures.
3. `capture.py <build> <work>`: runs `mini_shot` in `<build>/skin-gen` and
   draws, at Ultra quality and 128 pixels to a map square, each model alone
   over a dark and over a light background (the two give its outline),
   pieces of the swatch map, and one piece of a copy of the skin with every
   lot a pitched roof. The skin drawn is the repository's
   `data/skins/miniature`. The drawer darkens the corners of a picture, so
   only the middle half is kept. The pictures go in `<work>/cap`. Setting
   `MINI2D_WHAT` to any of `models,grounds,pitched` draws only those sets.
4. `mini_2d.py <skin> <work> [--pills=...] --lone-crater=...`: the sprites.
   One square of each wide field made to repeat (Moisan's periodic plus
   smooth split); shores, verges, kerbs, bridges, forest edges and building
   fronts laid out by rule over those surfaces, so every piece meets its
   neighbours; craters and the shot building the 3D view's own square faded
   into the grass; the models with a shadow cast to the south east; the
   tanks with a lighter front, a darker rear deck and a gun drawn at least a
   pixel wide. The pieces craters join with (`crater_above` ...
   `crater_middle`) are the lone crater's dish carried on to each side
   another crater is on, as the 3D view joins craters into one hollow, with
   the grain of the 3D view's floor where five by five craters join. The
   lone crater they match is the skin's own `crater@4x.png`, copied before
   anything is written, so the lone crater stays as it is. `sizes.txt` is
   the game's sprite sizes. It prints the `[MapPalette]` ground colours
   (each the average of that ground's sprite) and writes them to
   `<work>/mappalette.txt`; copy any that change into `skin.ini` by hand.

`mini_2d.py` also takes `--only=name,...` (write just those sprites, of the
plain ground and the crater pieces, reading no model pictures) and
`--look=1|0`. `--look=1` (the default) draws the map for reading at a
glance: near-black roads and crossings, dark paving, dark rough grey rubble,
walls a brighter brick edged in near black, half walls as broken stumps of
that brick over rubble, woods as a canopy of small firs over a repeating
square that runs on across squares, a larger builder and parachute, a
bright team dot on every pillbox, and a wide pale gun with a near-black edge
on every tank. `--look=0` keeps the 3D view's own colours for all of these.

`capture.py` reads `MINI2D_THREADS` (pictures drawn at once, 2 when unset;
each `mini_shot` takes 1.7 GB or more on the software driver, so use 1 on a
machine with less than 8 GB free), `MINI2D_GROUNDS` (draw only these pieces
of the map), `MINI2D_REPO` and `MINI2D_CWD` (the repository whose skin is
drawn, and the folder `mini_shot` runs in, which needs `data/tile.bmp`).

`--pills` picks how a pillbox's sixteen armour levels are told apart: `A`
(the script's own default) the roof's panels cracked and then gone, `B` a
gauge on the team-coloured skirt, bright clockwise from north for the share
left, `AB` both.

## The 3D files

`data/skins/miniature/3d` is not made here. It is the miniature look's
buildings, ground cover and firs exported as a skin's pieces:

```
cmake --build <build> --target Scene3dExport
LD_LIBRARY_PATH=<build>/_deps/sdl3-build <build>/Scene3dExport --pieces <folder>
```

writes them to `<folder>/3d` (and the plain look's round trees, which the
skin does not use, to `<folder>/3d-plain-trees`). `LD_LIBRARY_PATH` is only
needed when SDL3's library is not beside the program.

## Checking a skin

From `../common`, with the programs above:

```
<build>/skin-gen/tile_test <skin folder> <density 1-4> <out.png> [map.txt]
python3 tools/skin-gen/common/seamcheck.py <out.png> <16 x density>
python3 tools/skin-gen/common/contact2d.py sheet <skin folder> <out.png> grey|grass [density]
python3 tools/skin-gen/common/contact2d.py zoom <skin folder> <out.png> <scale> <sprite name>...
```

`tile_test` lays a made-up map (or a map text file) out of the skin's
sprites with each square's piece chosen by `screencalc.c`, as the 2D view
does, and says which pieces it never reached. `seamcheck.py` measures how
hard square sides meet in that picture; run it before and after a change,
and the after must not be worse. `contact2d.py` makes contact sheets.

## When the 3D view changes

`mini_shot.c` is a copy, kept whole: Scene3dShot now draws through the
game's 3D view (`scene3d_view.h`) and has none of the code the four options
are built on. `mini_shot.c` still builds against the `scene3d` library as it
is, so a change to the drawer, the materials or the builders shows in the
sprites the next time they are made. A change to the library's functions
that `mini_shot.c` calls has to be made in `mini_shot.c` too. The code
marked `mini_shot` is the four options, the model list reader and the
printed light.
