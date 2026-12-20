# Alien skin generator

Makes the "Alien" skin: a full skin for both views, an alien world on a
purple ground. `skin.ini` says `Look=Miniature`, and every part of that
world is the skin's own. It writes 1,319 files (about 9 MB: `skin.ini`,
166 in `3d/` and 1,152 sprites):

- `skin.ini` with `[Skin]`, `[Scene3d]` (colours, fixed points, four sky
  keys, `BuilderLanding=Hover`), `[MapPalette]`, `[Scene3dPalette]` (ground,
  habitats, water, shores, every effect and smoke colour, a glossier finish,
  a cool key light), `[Scene3dBuildings]` and `[Scene3dCover]`.
- `3d/`: every model a skin can replace but `tank_boat.glb` (the game puts
  that together from `tank.glb` and `boat.glb`), the ground images, and:
  - the buildings as pieces (`build_*.glb`), grown shells: each square's
    side a lobe pinched into a groove where it meets the next, domes and
    tube halls for roofs, fat segmented ducts for walls, broken shells for
    wrecks (`alien_hive.c`);
  - all fifteen kinds of ground cover as alien growths (`cover_*.glb`) and
    trees 4 to 9 with their far crowns (`alien_world.c`);
  - the two sky marks, twin suns to the north and a ringed planet to the
    south (`alien_sky.c`);
  - the flyer in the birds' place (`bird.glb`), and the gull and the ducks
    (`gull.glb`, `duck.glb`, `duck_sitting.glb`, `alien_waterbirds.c`);
  - the builder riding a small flying saucer (`builder_chute.glb`, and the
    empty saucer `builder_lander.glb`), and a mine with the yellow cross
    every other skin's mine has.
- 288 map sprites of the 2D view beside `skin.ini`, each at native size
  and at `@2x`, `@3x` and `@4x`, drawn from the same meshes, ground images
  and colours (`alien_2d.c`). It links the game's `src/bolo/screencalc.c`
  and checks every edge piece's neighbours make the game draw that piece.

Every model is read back after it is written and held to the game's size
rule, and the trees to their triangle and cover limits; it prints "all
files pass the size and tree rules" when they all do. A far crown wider than
the game allows for its tree is drawn in towards the trunk until it fits,
and says so ("drawn in").

`alien_skin.c` is the program; it includes `alien_2d.c`, `alien_sky.c`,
`alien_world.c` (which includes `alien_hive.c`) and `alien_waterbirds.c`.
CMake builds only `alien_skin.c`.

## What it needs

A CMake build of this repository configured with
`-DWINBOLO_BUILD_SKIN_GEN=ON` (Linux; off by default). The program goes in
`<build>/skin-gen/alien_skin` (target `SkinGenAlien`), linked against the
`scene3d` library and `src/bolo/screencalc.c`. No GPU, Vulkan driver or
Python is needed to make the skin.

## Running it

```
tools/skin-gen/alien/build_skin.sh <build folder> [skin folder]
```

builds the program and writes the skin, in about four seconds. With no
skin folder the skin goes to `<build folder>/skin-gen/out/alien`. The skin
folder's `skin.ini` and `3d/` are replaced and its sprites written over. Or
run the program itself:

```
<build>/skin-gen/alien_skin <skin folder>
```

`ALIEN_WATERBIRDS_ONLY=1` (with either) writes only `3d/gull.glb`,
`3d/duck.glb` and `3d/duck_sitting.glb`, to add to an Alien skin made
without them; `build_skin.sh` then leaves the rest of the folder alone.

`maps/hive.map` is a small map of building shapes for looking at the
pieces close to: an L-shaped block (an inside corner), a block with a wall
running out of it and a T, a lone house and a short row, a big block with
half buildings along its edge, and a wall broken by a half building and
rubble. `python3 tools/skin-gen/alien/make_hive_map.py <out.map>` writes it
again.

The skin ships with the game as the files in `data/skins/alien`;
`../build_shipped_skins.sh` writes them again. To try one written elsewhere,
copy the skin folder into the game's skins folder and pick "Alien" in the
skin picker, or start the game with
`WINBOLO_DEBUG_SKIN3D=<skin folder>`. `tools/skin-gen/README.md` says how
to check it with SkinCheck, Scene3dShot and `../common`'s 2D checks.
