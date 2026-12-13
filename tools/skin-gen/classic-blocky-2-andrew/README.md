# Classic (blocky) 2 Andrew skin generator

Makes "Classic (blocky) 2 Andrew", a 3D skin for WinBolo's 3D view made from the
classic 16x16 pixel art in `data/tile.bmp`: each classic sprite's pixels
stood up as blocks, a sixteenth of a square across, heights from one table
(`kH` in `classic_blocky_2_andrew.c`), trees as clusters of blocky green balls on
the forest tile's bright blocks (or, with `--trees=round`, upright crowns on
stumps as the smooth skin has them but broader and lower; with
`--trees=textured` or `--trees=tile`, balls or blocks wearing the forest
tile), the ground the
classic tiles enlarged sixteen times. It has no 2D sprites: the game keeps
its classic 2D art with the skin active. `skin.ini` names it
"Classic (blocky) 2 Andrew".

`classic_blocky_2_andrew.c` writes every model, the building pieces, the ground
images and `skin.ini` (76 files: `skin.ini` and 75 in `3d/`), reads each
model and piece back with the game's own reader and holds it to the game's
size rules, and prints "all files pass the size and tree rules" when they
all do (REFUSED for any that fails).

- The tank is the Classic (smooth) skin's. `tank.glb` and `wreck.glb` are
  made by `tankBody`, `buildTank` and `buildWreck`, copied from
  `../classic-smooth/classic_smooth.c` with the helpers they need (renamed
  with an s in front), so this generator builds on its own: tracks, hull,
  dark turret with the side's colour let into its top, gun; the wreck is
  that tank's own pieces knocked apart. `tank_boat.glb` is the block boat
  with the smooth tank on its deck (`BoatDeckHeight=0.0625`). `skin.ini`
  takes the smooth skin's tank keys (muzzle, exhaust and smoke places,
  `TankAerial=0`, so no tank flies a flag).
- Buildings slope as the classic building tiles draw them. The skin gives
  building pieces (`3d/build_*.glb`). A square of building in no 2x2 block
  (a lone building or a line one square thick) is one piece by which sides
  join on: `wall_post`, `wall_end`, `wall_straight`, `wall_corner`,
  `wall_t`, `wall_cross`, which are the classic single, end, straight, L, T
  and cross tiles: each pixel stands one sixteenth higher for each pixel it
  is from open ground, up to seven, so pyramids, hipped ends, ridges and
  valleys; black on the creases, the tiles' middle brown on the slopes, the
  filled block's chequer on the walls. A filled block's square takes
  `facade_bay` and `parapet_side` on its open sides and `corner_inner` at
  its inside corners; its top is the 3D view's own flat roof
  (`ground_roof.png`, the chequer) with two steps down to the eave all
  round, because the piece rules give a block's square no way to know which
  of its other sides join on (see the comment at "Buildings" in
  `classic_blocky_2_andrew.c`). `parapet_corner` is a hidden triangle (it must be
  given, or the 3D view puts its own parapet there).
  `[Scene3dBuildings] RoofProps=0` keeps vents off the flat roofs. Half
  buildings: `wreck_inside` and `wall_breach` are the classic shot building
  tile stood up as stumps.

## What it needs

A CMake build of this repository configured with
`-DWINBOLO_BUILD_SKIN_GEN=ON` (Linux; off by default). The program goes in
`<build>/skin-gen/classic_blocky_2_andrew` (target `SkinGenClassicBlocky2Andrew`), linked
against the `scene3d` library and `src/bolo/screencalc.c`. No GPU, Vulkan
driver or Python is needed to make the skin; `make_test_map.py` needs
Python 3 with Pillow.

## Running it

```
tools/skin-gen/classic-blocky-2-andrew/build_skin.sh <build folder> [skin folder]
```

builds the program and writes the skin from the repository's
`data/tile.bmp`, in under a second. With no skin folder the skin goes to
`<build folder>/skin-gen/out/classic-blocky-2-andrew`. The skin folder's
`skin.ini` and `3d/` are replaced. Or run the program itself:

```
<build>/skin-gen/classic_blocky_2_andrew <tile.bmp> <skin folder> [--slopes] [--trees=blocky|round|textured|tile]
```

`--slopes` writes the same skin with true sloped faces in place of steps,
for comparison only. `--trees` picks the tree style: `blocky` (the default)
or `round`, upright crowns on near-black stumps (`../common/round_tree.h`).

`maps/buildings.map` is a small map of building shapes (a lone building,
straight runs, an L, a T, a cross, a filled block with lines out of it, and
half buildings) for looking at the building pieces:

```
python3 tools/skin-gen/classic-blocky-2-andrew/make_test_map.py <out.map> <out.png>
```

writes it again, and the same map drawn in the classic 2D tiles.

To try the skin, copy the skin folder into the game's skins folder and pick
"Classic (blocky) 2 Andrew" in the skin picker, or start the game with
`WINBOLO_DEBUG_SKIN3D=<skin folder>`. `tools/skin-gen/README.md` says how
to check it with SkinCheck and Scene3dShot.

## In the game build

A Windows or Linux build of the game with `WINBOLO_BUILD_SKINS` on (the
default) builds this generator and writes the skin, with blocky trees, to
`<build>/skins/classic-blocky-2-andrew`, beside the game.
