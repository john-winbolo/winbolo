# Skin generators

The programs here write skins from code. Each folder makes one skin; its own
README says in detail what it draws and every option it takes. This page says
what each one makes, what it needs, and how to build, run, install and check
it from a fresh checkout.

| Folder | Makes | Kind of skin | Output | Time |
| --- | --- | --- | --- | --- |
| `miniature` | the 2D map sprites of the built-in Miniature skin (`data/skins/miniature`) | 2D sprites of a 3D look | 1,212 PNGs | about 8 minutes |
| `clean` | Clean (`data/skins/clean`) | 2D only: the built-in 3D look seen from above | 1,213 files | about 5 seconds |
| `classic-smooth` | Classic (smooth) | 3D only: the classic sprites as plain low-poly solids | 65 files | under a second |
| `classic-blocky-2` | Classic (blocky) 2 | 3D only: the classic sprites' pixels stood up as blocks | 76 files | under a second |
| `classic-3d` | Classic 3D (`data/skins/classic-3d`) | 3D only: the classic tiles as blocks, with the Classic (smooth) tank and sloping buildings | 79 files | under a second |
| `alien` | Alien (`data/skins/alien`) | 2D and 3D: an alien world with its own buildings, cover, trees, sky, birds and sprites | 1,319 files | about 4 seconds |
| `common` | no skin: `tile_test`, `seamcheck.py` and `contact2d.py`, for checking a skin's 2D sprites | | | |

Miniature, Clean, Classic 3D and Alien ship with the game, as the files in
`data/skins`. Classic (smooth) and Classic (blocky) 2 are not part of this
repository; the generators are how to make them.

## What you need

- Linux (the generators were made and checked on Ubuntu under WSL2). They
  write files with POSIX calls, so CMake builds them on Linux and macOS
  only; the Miniature generator also needs Mesa's software Vulkan driver,
  which is a Linux package.
- Everything a normal Linux build of WinBolo needs (see
  `docs/BUILDING.md`): a C compiler, CMake 3.28 or later, and the libraries
  listed there. Ninja is optional.
- For the Miniature generator only:
  - Mesa's software Vulkan driver, lavapipe. It must be at
    `/usr/share/vulkan/icd.d/lvp_icd.json` (on Debian and Ubuntu the package
    is `mesa-vulkan-drivers`). Nothing is shown on screen.
  - Python 3 with numpy and Pillow (`python3-numpy` and `python3-pil`, or
    `pip install numpy pillow`).
  - About 3 GB of free memory for each picture drawn at once.
- For the checks in `common`: Python 3 with Pillow (and numpy for
  `seamcheck.py`).

The Clean, Classic and Alien generators draw with no GPU and need no
Python.

## Building

From the top of the checkout:

```
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DWINBOLO_BUILD_SKIN_GEN=ON
cmake --build build --target SkinGen
```

`WINBOLO_BUILD_SKIN_GEN` is off by default, so a normal build and the
packages do not have these programs. With it on, the programs go in
`build/skin-gen`. `SkinGen` builds them all; one generator's own target
builds just its programs:

| Target | Programs in `build/skin-gen` |
| --- | --- |
| `SkinGenMiniature` | `mini_shot`, `hoods` (and `data/tile.bmp`, which `mini_shot` reads) |
| `SkinGenClean` | `clean_skin` |
| `SkinGenClassicSmooth` | `classic_smooth` |
| `SkinGenClassicBlocky2` | `classic_blocky` |
| `SkinGenClassic3d` | `classic_3d` |
| `SkinGenAlien` | `alien_skin` |
| `SkinGenTileTest` | `tile_test` |

Each generator's `build_skin.sh` builds its own target before it runs, so
the second command above is only needed to build them all at once. The
skins in this folder were checked against a Release build.

## Running

Each generator has a `build_skin.sh` taking the build folder and, if you
want, the folder to write the skin to. With no folder given, the skin goes
to `build/skin-gen/out/<folder name>`:

```
tools/skin-gen/miniature/build_skin.sh build
tools/skin-gen/clean/build_skin.sh build
tools/skin-gen/classic-smooth/build_skin.sh build
tools/skin-gen/classic-blocky-2/build_skin.sh build
tools/skin-gen/classic-3d/build_skin.sh build
tools/skin-gen/alien/build_skin.sh build
```

writes `build/skin-gen/out/miniature`, `build/skin-gen/out/clean`,
`build/skin-gen/out/classic-smooth`, `build/skin-gen/out/classic-blocky-2`,
`build/skin-gen/out/classic-3d` and `build/skin-gen/out/alien`. A folder
given as the second argument is written instead; the Clean, Classic and Alien
scripts refuse a folder inside the repository's `data/skins`.

The Miniature generator's script can write into the repository: its default
output is a fresh copy of `data/skins/miniature` with the sprites
written again, and

```
tools/skin-gen/miniature/build_skin.sh build data/skins/miniature
```

writes the repository's own sprites in place (`skin.ini` and `3d/` are left
as they are). It draws hundreds of pictures with the game's 3D drawer on the
software driver, two at a time by default; on a machine with less than 8 GB
free, run it with `MINI2D_THREADS=1`. Its work files go in
`build/skin-gen/miniature-work`.

The Clean script also takes `--pills=A|B|AB|0`, `--facing=1|0` and
`--look=1|0`, and the Miniature script `--pills=A|B|AB`; the defaults make
the skins as they are used. See each folder's README.

### The skins that ship with the game

```
tools/skin-gen/build_shipped_skins.sh build
```

builds the Clean, Classic 3D and Alien generators and writes
`data/skins/clean`, `data/skins/classic-3d` and `data/skins/alien` again, each
folder replaced whole. No build runs it. Run it by hand, from a Release
build, after changing one of those generators, `data/tile.bmp`, or a built-in
3D model or colour they draw from, and commit the files that changed. The
output is the same on every run. A second argument names another folder to
write the three in, to compare with what is there. They are copied with the
rest of `data/` into every desktop build and package; the web client leaves
them out of its download (`src/wasm/CMakeLists.txt`).

## Trying a skin in the game

Copy the skin's folder into the `skins` folder under WinBolo's preferences
folder (Settings, Display & Sound, Skin, **Open skins folder** opens it):

| Platform | Skins folder |
| --- | --- |
| Windows | `%APPDATA%\WinBolo\WinBolo\skins\` |
| macOS | `~/Library/Application Support/WinBolo/WinBolo/skins/` |
| Linux | `~/.local/share/WinBolo/WinBolo/skins/` |

for example

```
cp -r build/skin-gen/out/alien ~/.local/share/WinBolo/WinBolo/skins/
```

and pick it in the skin picker in Settings. A copy of the Miniature skin has
the same name as the built-in one; both are listed, the copy tagged as
installed. For the 3D skins (Classic (smooth), Classic (blocky) 2 and
Alien) you can also start the game with `WINBOLO_DEBUG_SKIN3D=<skin folder>`,
which draws the 3D view with that skin's models whatever skin is chosen.
`docs/SKINS.md` says more about where skins live, and `docs/SKINS_3D.md` about the 3D files.

## Checking a skin

`SkinCheck` reads a skin through the game's own skin code, with no GPU and no
window, and says what the skin supplies, what falls back to the built-in
look, and what the game would refuse or never read:

```
cmake --build build --target SkinCheck
build/SkinCheck build/skin-gen/out/alien
```

It ends with a summary line; "0 problems" means the game takes every file.
For these skins it gives:

- Clean: "2D only; 339 supplied, 67 fall back to the built-in, 0 warnings,
  0 problems".
- Classic 3D: "3D only; 189 supplied, 59 fall back, 9 warnings, 0 problems".
- Classic (smooth): "3D only; 131 supplied, 31 fall back, 7 warnings,
  0 problems". The warnings are the builder having no team-coloured part
  (six models) and no gulls or ducks; both are how the skin is made.
- Classic (blocky) 2: "3D only; 151 supplied, 44 fall back, 9 warnings,
  0 problems": the same, and the base having no flag part and the tank boat
  no bow wave part.
- Alien: "full 3D; 772 supplied, 65 fall back, 0 warnings, 0 problems".
- Miniature: "full 3D; 727 supplied, 64 fall back, 0 warnings, 0 problems",
  the same as the committed `data/skins/miniature`.

`Scene3dShot` draws a still of the 3D view with a skin, with no window,
through the same software Vulkan driver the Miniature generator uses:

```
cmake --build build --target Scene3dShot
VK_ICD_FILENAMES=/usr/share/vulkan/icd.d/lvp_icd.json SDL_VIDEODRIVER=offscreen \
    build/Scene3dShot --scene sample --time 3 --skin build/skin-gen/out/alien --out alien.png
```

Run it from the build folder or the top of the checkout (it reads
`data/tile.bmp`). `--scene models` stands every model in rows, `--map <file>`
draws a map file (the Classic (blocky) 2 and Alien folders each have a small
map of building shapes in `maps/`), `--quality low|medium|high|ultra` picks
the 3D quality, and `--slide 1` looks straight down. Each Scene3dShot takes
2 to 3 GB of memory on the software driver; run one at a time.

For the 2D sprites (Miniature, Clean, Alien), the programs in `common`
lay a test map out of a skin's sprites as the 2D view does and make contact
sheets:

```
build/skin-gen/tile_test <skin folder> <density 1-4> <out.png> [map.txt]
python3 tools/skin-gen/common/seamcheck.py <out.png> <16 x density>
python3 tools/skin-gen/common/contact2d.py sheet <skin folder> <out.png> grey|grass [density]
python3 tools/skin-gen/common/contact2d.py zoom <skin folder> <out.png> <scale> <sprite name>...
```

`tile_test` says which pieces its map never reached; `seamcheck.py`
measures how hard the sides of squares meet in its picture.
