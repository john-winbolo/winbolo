# Classic (smooth) skin generator

Makes "Classic (smooth)", a 3D skin for WinBolo's 3D view: the classic
16x16 sprites (`data/tile.bmp`) read as plain low-poly solids, flat-shaded,
untextured, round things eight-sided, top edges chamfered, every colour a
pixel colour of the sheet. It has no 2D sprites: the game keeps its classic
2D art with the skin active.

`classic_smooth.c` writes every model, the ground images and `skin.ini`
(65 files: `skin.ini` and 64 in `3d/`). It reads each model back and holds
it to the game's size, tree-triangle and tree-cover rules, and prints
"all files pass the size and tree rules" when they all do.

## What it needs

A CMake build of this repository configured with
`-DWINBOLO_BUILD_SKIN_GEN=ON` (Linux; off by default). The program goes in
`<build>/skin-gen/classic_smooth` (target `SkinGenClassicSmooth`), linked
against the `scene3d` library. No GPU, Vulkan driver or Python is needed.

## Running it

```
tools/skin-gen/classic-smooth/build_skin.sh <build folder> [skin folder]
```

builds the program and writes the skin, in under a second. With no skin
folder the skin goes to `<build folder>/skin-gen/out/classic-smooth`. The
skin folder's `skin.ini` and `3d/` are replaced. Or run the program itself:

```
<build>/skin-gen/classic_smooth <skin folder>
```

To try it, copy the skin folder into the game's skins folder and pick
"Classic (smooth)" in the skin picker, or start the game with
`WINBOLO_DEBUG_SKIN3D=<skin folder>`. `tools/skin-gen/README.md` says how to
check it with SkinCheck and Scene3dShot.
