# Making a WinBolo skin

A skin replaces some or all of the game's artwork and sounds. You can replace
one tile or every one of them — anything you leave out falls back to the
built-in asset, so a skin that only recolours grass is a perfectly good skin.

This guide covers what every skin needs, and the art of the 2D view. Models and
everything else for the 3D view are in
[Making a 3D skin for WinBolo](SKINS_3D.md).

**Contents**

- [2D, 3D or both](#2d-3d-or-both)
- [Where skins live](#where-skins-live)
- [A skin is a folder or a zip](#a-skin-is-a-folder-or-a-zip)
- [The smallest possible skin](#the-smallest-possible-skin)
- [skin.ini](#skinini)
- [What you can replace](#what-you-can-replace): sprites, a whole sheet, the
  background, the map and window palettes, sounds
- [Sprite names and sizes](#sprite-names-and-sizes)
- [Higher resolution art](#higher-resolution-art)
- [SVG](#svg)
- [Rotating skins](#rotating-skins)
- [Sound names](#sound-names)
- [Checking a skin](#checking-a-skin)
- [Packaging a .wsf](#packaging-a-wsf)
- [Publishing to the Steam Workshop](#publishing-to-the-steam-workshop)
- [Which sprites move smoothly](#which-sprites-move-smoothly)
- [What a skin cannot change](#what-a-skin-cannot-change)
- [Troubleshooting](#troubleshooting)

## 2D, 3D or both

WinBolo has two views of the map: the 2D view, drawn with sprites, and the 3D
view, drawn with models. A skin can change either or both. The game's Skin list
shows which beside each skin's name:

| Label | What the skin has | What the other view shows |
|---|---|---|
| **2D** | Sprites, a sheet, a [gunsight](#the-2d-gunsight) or a background | The 3D view keeps its own built-in look |
| **3D** | Files in its `3d/` folder, or 3D settings in `skin.ini` | The 2D view shows the classic sprites |
| **2D + 3D** | Both | |

A skin with only sounds, or only a name, has no label. A `[MapPalette]` or
`[WindowPalette]` section alone does not make a skin "2D".

You do not have to say which kind your skin is: the game works it out from the
files and settings it finds.

The 3D side of a skin has a guide of its own,
[Making a 3D skin for WinBolo](SKINS_3D.md).

### Skins to learn from

These come with the game on Windows, macOS and Linux, in `data/skins` beside the
program (inside the application on macOS). Open one, look at how it is laid out,
and copy what you need:

| Skin | What it has | Worth looking at for |
|---|---|---|
| Classic Greyscale | 2D | A full set of sprites at the classic size |
| Miniature | 2D + 3D | Sprites at several resolutions, a full `[MapPalette]`, and a 3D look to match |
| Clean | 2D | Sprites drawn as the built-in 3D look seen from above |
| Classic 3D | 3D | A 3D skin with no sprites |
| Alien | 2D + 3D | A different world in both views |

The web client has only Miniature and Classic Greyscale, and the Android and
iOS versions come with no skins.

## Where skins live

Put skins in the `skins` folder under WinBolo's preferences directory:

| Platform | Path |
|---|---|
| Windows | `%APPDATA%\WinBolo\WinBolo\skins\` |
| macOS | `~/Library/Application Support/WinBolo/WinBolo/skins/` |
| Linux | `~/.local/share/WinBolo/WinBolo/skins/` |

The **Open skins folder** button on the **Skin** tab in Settings opens it
and creates it the first time.

Three other locations are also searched, in this order after the one above:
Steam Workshop installs, `data/skins/` beside the executable (for skins shipped
with the game), and `skins/` beside the executable (where WinBolo 1.x users kept
`.wsf` files). The preferences folder is the only location writable on every
platform — the others sit inside the application, which is read-only on macOS,
Steam and mobile installs.

The picker tags each skin with where it came from, and a skin you install is a
separate entry from a shipped one of the same name: both are listed. Within the
two user locations, the preferences folder wins over `skins/` beside the
executable for the same name, and within one folder a `mytheme/` directory wins
over a `mytheme.wsf` beside it.

## A skin is a folder or a zip

Both of these work, and the game reads them identically:

```
skins/mytheme/              skins/mytheme.wsf   (a zip; .zip works too)
    skin.ini                    skin.ini
    grass.png                   grass.png
    forest.png                  forest.png
    sounds/                     sounds/
        bubbles.wav                 bubbles.wav
    3d/                         3d/
        tank.glb                    tank.glb
```

If everything inside the zip sits under a single top-level folder, that folder is
stripped — so zipping the `mytheme` directory itself gives a working `.wsf`
without repacking.

Only the top level and the `sounds/` and `3d/` folders are read: your sprites,
background and `skin.ini` at the top level, sounds in `sounds/` (or at the top
level), and the 3D view's files in `3d/` (see
[Making a 3D skin](SKINS_3D.md#the-3d-folder)). Files in any other folder,
including a folder inside `sounds/` or `3d/`, are ignored, so
`sprites/grass.png` never matches `grass.png`.

## The smallest possible skin

```
skins/swampy/
    skin.ini
    grass.png
```

`skin.ini`:

```ini
[Skin]
Name=Swampy
Author=Your Name
Notes=Grass reads as swamp. That's the whole skin.
```

Pick it in Settings, on the **Skin** tab. It applies immediately.

## skin.ini

All keys are optional. Without the file the skin is listed under its folder or
file name.

```ini
[Skin]
Name=Display name in the skin picker
Author=Your name
Notes=Free text, shown under the picker
MaxPixelDensity=0
InGameRotate=0
RecommendedFilter=
WorkshopId=
WorkshopAuthor=
```

The game reads six more sections:

| Section | What it sets | Where to read |
|---|---|---|
| `[MapPalette]` | The 2D map's flat colours when it is drawn small | [The map palette](#the-map-palette) |
| `[WindowPalette]` | The bars, panels and text of the classic window | [The window palette](#the-window-palette) |
| `[Scene3d]` | The 3D world: its look, colours, light, sky and water | [The world's settings](SKINS_3D.md#the-worlds-settings) |
| `[Scene3dPalette]` | The 3D view's palette and its effects' colours | [The palette](SKINS_3D.md#the-palette) |
| `[Scene3dBuildings]` | How the 3D view lays out buildings | [Building pieces](SKINS_3D.md#building-pieces) |
| `[Scene3dCover]` | What grows on the 3D view's ground | [Ground cover](SKINS_3D.md#ground-cover) |

Any other section is ignored, so a skin may carry its own without the game
reading it. Put comments on a line of their own, starting with `;`. One after a
value becomes part of the value: `InGameRotate=1` is right, and
`Grass=#002806 ; dark` is not a colour the game can read.

- **`MaxPixelDensity`** — the finest multiple your SVG art is meant to be drawn
  at. `0` or absent means unlimited, which is right for genuine vector art. Set
  it to `1` if your SVGs are pixel-art rectangle grids that should stay chunky.
  It only caps SVGs; `@Nx` PNG files are never capped, because shipping the file
  is the statement.
- **`InGameRotate`** — see [Rotating skins](#rotating-skins).
- **`RecommendedFilter`** — which Texture filter setting suits your art:
  `nearest`, `linear` or `pixelart` (`pixel art` and `pixel-art` are accepted
  too). The game only shows it. It appears under your notes in the skin picker,
  and the entry you named is marked "(recommended)" in the Texture filter
  dropdown. Nothing is applied or preselected: the player's own Texture filter
  setting always wins, whatever you put here. Leave it out if you have no
  preference.
- **`WorkshopId`** — the Workshop item this skin was published as. Written by
  the game when you publish to Steam Workshop. Do not set it by hand.
- **`WorkshopAuthor`** — the SteamID of whoever published that item. Written by
  the game alongside `WorkshopId`. When a skin is passed on, it lets the game
  see that a later publish is from a different account and has to make its own
  item. Do not set it by hand.

## What you can replace

### Individual sprites

Drop in `<name>.png` or `<name>.svg` using the sprite names below. PNGs use their
own alpha channel for transparency. Draw each sprite at its native size — see
[Sprite names and sizes](#sprite-names-and-sizes).

### The 2D gunsight

To turn the diagonal sight into a plus sign, you only need one file.
Put a **17 × 17** PNG at the top level of a new skin folder.

```
skins/Orthogonal/
    crosshairs_17x17.png
```

The centre pixel (column 9, row 9) is the aim point. On a transparent
background, draw a white dot there and four short white arms along that row
and column. Leave a gap around the dot so you can see the target. A black
outline at 50% opacity helps the arms stand out on light ground.

Pick **Orthogonal** in **Settings → Skin**. Both the 2D view and the map overview
use the new sight immediately. If the PNG is missing, unreadable or the wrong
size, the game uses the built-in sight. The 3D sight stays the same.

The gunsight is separate from the sprite sheet. Only the exact filename above
is used, with no SVG or `@Nx` variants. The legacy 16 × 16 `gunsight` slot in
the sheet has no effect on the sight you see in play.

### A whole sheet

Instead of individual files you can supply the entire sprite sheet as one image,
the way WinBolo 1.x skins did. Name it `tiles.bmp`, `skin.bmp` or `skin32.bmp` —
all three are accepted, tried in that order.

The sheet must be an exact multiple of **496 × 176** on both axes: 496×176 for
1×, 992×352 for 2×, 1488×528 for 3×, up to 8×. A sheet at any other size is used
as if it were 1× and a warning goes in the log. Transparency in a sheet is the
green colour key `#00FF00`, not alpha.

The key carries a small tolerance: any pixel within 8 of `#00FF00` on every
channel counts as transparent, so an anti-aliased sheet does not keep a green
fringe around every sprite. Green you want to keep should sit further from pure
green than that.

The ten status icon slots under [Interface art](#interface-art) are the
exception — the key is never applied to them. Both the built-in sheet and 1.x
skins draw those icons *in* green on a black background, so green there is
treated as artwork and drawn as you left it. You therefore cannot use green as
a see-through background inside a status slot: draw those icons against the
black they sit on.

Individual files win over the sheet, so you can ship a sheet and override a few
sprites with separate PNGs.

### The background

`background.bmp`, or `screen.bmp` (the 1.x name). This is the panel artwork
around the play area. The stock one is 515 × 325 and it is drawn at that size
times the zoom level. A larger image is scaled to fit without smoothing, so it
only looks sharper at zoom 2 and above; at zoom 1 it is point-sampled down. The
Texture filter setting does not apply to the background.

### The map palette

Once a map is drawn too small for its sprites, the game stops drawing them: each
square becomes one flat colour, and tanks, pillboxes and bases become marker
shapes — a triangle pointing the way a tank faces, a disc for a pillbox, a square
for a base. That happens in the Map Overview and the full screen map below 1x
(the player can turn it off under Settings → Display → Map view), and always in
the map choosers, which draw a whole map in a thumbnail.

Your art is not involved at those sizes, so a skin sets the colours instead, in
a `[MapPalette]` section of `skin.ini`:

```ini
[MapPalette]
; the ground, one key per terrain
Grass=#002806
Swamp=#003933
Rubble=#303819
Crater=#292911
Forest=#045311
Road=#000000
River=#008c9c
DeepSea=#008a9e
Boat=#61848b
Building=#785e41
HalfBuilding=#56422c

; the shapes standing on it, one colour per side
MarkerSelf=#b4b4b4
MarkerGood=#58d858
MarkerEvil=#ff5d5d
MarkerNeutral=#f0b429

; the seventeen colours a player can be assigned
TeamGrey=#6f6f6f
TeamKhaki=#c8df00
TeamGreen=#18b510
TeamPink=#fd77ff
TeamYellow=#ffff31
TeamLightBlue=#008f9f
TeamOrange=#ffce00
TeamLightPurple=#bf00bf
TeamAqua=#00ffff
TeamLightGreen=#31ce31
TeamLightGrey=#a5a5a5
TeamRed=#bf0000
TeamBlue=#0000bd
TeamBrown=#808000
TeamLightPink=#ffc0c0
TeamPaleGreen=#96ff96
TeamPurple=#60127a
```

Those are the built-in values, so that block changes nothing — copy it and edit
the lines you care about.

- Every key is optional and stands on its own. Name three and you get those
  three with the built-in rest; leave the section out and you get the built-in
  set.
- `#rrggbb`, `rrggbb` and `0xrrggbb` are all accepted, upper or lower case. Key
  names are matched without regard to case.
- Exactly six hex digits. Anything else — three digits, eight, a colour name,
  an empty value — leaves that one key at its built-in colour and does not
  disturb the others. Nothing is reported, so check your spelling.
- `#000000` is black, not "unset". Setting a key to black is a thing you can
  do.
- One colour covers a whole terrain family, however the square is shaped: a
  river bend and a river straight are both `River`.
- `MarkerGood` and `MarkerEvil` colour a tank, a pillbox and a base alike, so a
  friendly tank parked on a friendly base is one colour. `MarkerNeutral` is
  bases only — a pillbox nobody owns takes `MarkerEvil`, because to everyone
  who can see it that is what it is.
- `MarkerSelf` is the viewer's own tank, where a view tells it apart from its
  allies. The game does not — in play your own tank is `MarkerGood` like every
  other friendly one — so this only shows up in the log viewer's ally-colour
  mode.
- The seventeen `Team*` keys are the colours a player can be assigned, named as
  the log viewer's Team Colours dialog names them. **The name says which slot,
  not what you have to put in it** — `TeamGrey` is the first slot, and setting
  it to blue is allowed, if confusing for anyone reading your file.

  Their built-in values are read off `tanks.bmp`, one per row, so a marker
  drawn in one of them is the colour of the tank it stands for. A skin that
  draws its own tanks gets its team tanks painted in these colours (see
  [Tanks](#tanks)), so the markers and the tanks match whatever you set.
  `TeamGrey` is the one to watch: grey is also the structural colour every
  built-in tank shares, so that row has no colour of its own to read.
- A pillbox draws the same whatever its health, and a square carrying a mine
  draws as the ground under it.

These colours are the map at a glance rather than the map in detail, so the
built-in set keeps the ground dark and low contrast and lets the markers carry
the eye. A set with loud ground will read as busy once pings, fog and markers
are drawn over it.

### The window palette

Most of the classic window is your `background.bmp` and your sprites, but a
few parts of its status column are drawn by the game in flat colours: the
stock bars, the fill under the three status panels, and the numbers and the
newswire text. A skin sets those in a `[WindowPalette]` section of
`skin.ini`:

```ini
[WindowPalette]
Bars=#00ff00
BarBoxes=#000000
Panels=#000000
Text=#c8c8c8
```

Those are the built-in values, so that block changes nothing — copy it and edit
the lines you care about.

- **`Bars`** — the tank's four stock bars (shells, mines, armour, trees) and
  the nearby base's three. The Log Viewer's Tank window draws its bars in it
  too.
- **`BarBoxes`** — the two boxes the bars stand in, where no bar covers them.
- **`Panels`** — the three status panels (bases, pillboxes, tanks) under their
  small pictures, the place left when a scenario takes a base or a pillbox
  off the map, and the box behind the builder's indicator at the top right.
  The small status pictures (`status_*`) are copied over this colour as they
  are, without blending, so a clear pixel in one does not show the panel
  through it: paint their background in the `Panels` colour.
- **`Text`** — the kills and deaths numbers, both newswire lines, and the
  pillbox and base numbers on the status panels when the player has them on.
  The fonts stay WinBolo's own.

The rules are those of [the map palette](#the-map-palette): every key is
optional and stands on its own, `#rrggbb`, `rrggbb` and `0xrrggbb` are accepted
in either case, key names are matched without regard to case, anything that is
not exactly six hex digits leaves that key at its built-in colour, and
`#000000` is black, not "unset".

The full screen map's panels are cut from the same drawing, so `Panels` and
`Text` follow the skin there too, inside frames the game draws in its own
greys. The touch layout keeps its own bars, frames and backings; only its
newswire and kills and deaths text take `Text`. The builder's indicator itself
(the white ring and arrow, and the orange disc while he is dead), the captions
drawn over the play area and the full screen map, and the menus and dialogs
stay WinBolo's own.

### 3D models, images and colours

These go in a `3d/` folder and the `[Scene3d...]` sections of `skin.ini`: see
[Making a 3D skin for WinBolo](SKINS_3D.md).

### Sounds

`sounds/<name>.wav`, or `<name>.wav` at the top level (the 1.x layout). Both are
searched, `sounds/` first.

A sound can have up to eleven files: `<name>_0.wav` through `<name>_9.wav`
beside `<name>.wav`, one of which is picked each time the sound plays. Gaps in
the numbering are fine. Whichever of those names your skin holds is the whole
pool for that sound, so the game's own file is not mixed in with yours, and a
file that will not decode is skipped while the rest of the pool still plays.
See [Sound names](#sound-names).

The six smart-ping sounds are the one exception to a sound needing a file: a
ping kind with no file of its own plays `ping_default.wav`, so a skin can
replace all six with one file or just one of them. See
[Ping sounds](#ping-sounds).

## Sprite names and sizes

There are **307** sprites. All are **16 × 16** except the 33 listed here:

| Sprite | Size |
|---|---|
| `indent_on`, `indent_off` | 54 × 54 |
| `indent_dot_on`, `indent_dot_off` | 6 × 6 |
| `status_*` (10 sprites) | 12 × 12 |
| `lgm_frame0`, `lgm_frame1`, `lgm_frame2` | 3 × 4 |
| `shell_00`, `_01`, `_07`, `_08`, `_09`, `_10`, `_15` | 3 × 4 |
| `shell_03`, `_04`, `_05`, `_11`, `_12`, `_13` | 4 × 3 |
| `shell_02`, `_06`, `_14` | 4 × 4 |

An image of the wrong size is scaled to fit without smoothing, and nothing is
logged about it, so check your sizes against this table yourself.

### Terrain

`grass`, `swamp`, `rubble`, `crater`, `crater_single`, `mine`, `shot_building`

`crater_above`, `crater_aboveleft`, `crater_aboveright`, `crater_below`,
`crater_bottomleft`, `crater_bottomright`, `crater_left`, `crater_right`,
`crater_horizontal`, `crater_vertical`, `crater_edge_above`,
`crater_edge_below`, `crater_edge_left`, `crater_edge_right`, `crater_middle`

Neighbouring craters join into one patch, and these are its pieces, each
named for the sides it opens onto (`crater_edge_above` sits on the top edge
of a patch and is closed above only). A side opens onto another crater, a
river, deep sea or a boat; every other terrain, road and bridges included,
closes it. A crater with every side closed draws as `crater`. A skin that
draws `crater` but not these pieces shows its `crater` on every crater
square, and these pieces are never cut from a whole sheet: name them as
files to draw them.

`forest`, `forest_above`, `forest_aboveleft`, `forest_aboveright`,
`forest_below`, `forest_bottomleft`, `forest_bottomright`, `forest_left`,
`forest_right`, `forest_single`

`deep_sea`, `deep_sea_corner1`–`4`, `deep_sea_side1`–`4`

`river_corner1`–`4`, `river_end1`–`4`, `river_oneside1`–`4`, `river_side1`–`2`,
`river_solid`, `river_surround`

`road_corner1`–`4`, `road_corner5_solid`–`road_corner8_solid`,
`road_crossroads`, `road_horizontal`, `road_vertical`, `road_side1`–`4`,
`road_solid`, `road_t1`–`4`, `road_water1`–`4`,
`road_water5_corner`–`road_water8_corner`, `road_water_horizontal`,
`road_water_vertical`, `road_water_lone`

`building_corner1`–`4`, `building_cross`, `building_horizontal`,
`building_vertical`, `building_horzend1`–`2`, `building_vertend1`–`2`,
`building_l1`–`4`, `building_most1`–`4`, `building_side1`–`4`,
`building_sidecorn1`–`16`, `building_single`, `building_solid`,
`building_t1`–`4`, `building_twist1`–`2`

`boat0`–`boat7`

### Tanks

Six groups of sixteen facings each, numbered `_00` (north) through `_15`,
turning clockwise:

`tank_self_00`–`15`, `tank_good_00`–`15`, `tank_evil_00`–`15`,
`tank_selfboat_00`–`15`, `tank_goodboat_00`–`15`, `tank_evilboat_00`–`15`

The log viewer can show every team in its own colour, from the `Team*` colours
below. With your tanks drawn, it makes each team's tank from yours: it takes
`tank_good` and `tank_evil` at the same facing, treats the pixels where the two
differ as the side colour, and paints those in the team's colour, keeping how
light or dark each one is. Everything the two share stays as you drew it. So
draw the ally and the enemy tank as the same tank with only the side colour
changed: anything else that differs between them (a scratch on one, a
different shadow) is painted in the team colour too. The boats are made the
same way from `tank_goodboat` and `tank_evilboat`.

### Bases and pillboxes

`base_good`, `base_evil`, `base_neutral`

`pillbox_good_00`–`15` and `pillbox_evil_00`–`15` — these sixteen are **armour
levels, not facings**, so they are never rotated. (`pillbox_evil15`, without the
second underscore, is a legacy duplicate that also exists.)

The log viewer's team colours make each team's pillboxes and bases from yours
the way it makes the tanks: it takes `pillbox_good_NN` and `pillbox_evil_NN` at
the same armour level (and `base_good` and `base_evil`), and paints the pixels
where the two differ in the team's colour, keeping how light or dark each one
is. The sixteen armour levels are shaded together, so a damaged pillbox drawn
darker stays darker. Draw the good and the evil one as the same picture with
only the side colour changed, as for the tanks. `base_neutral` is drawn as it
is, and a pillbox nobody owns is painted in the viewer's Neutral colour.

### Shells, explosions and the little green man

`shell_00`–`15` (sixteen directions, clockwise from north)

`explosion1`–`explosion8`

`lgm_frame0`, `lgm_frame1`, `lgm_frame2`, `lgm_helicopter`

### Interface art

These are drawn on the status panel and the build cursor rather than on the map:

`status_base_good`, `status_base_evil`, `status_base_neutral`,
`status_base_alliegood`, `status_dead`, `status_pill_neutral`,
`status_pill_evil`, `status_pill_tankgood`, `status_pill_tankallie`,
`status_pill_tankevil`

`indent_on`, `indent_off`, `indent_dot_on`, `indent_dot_off`,
`mouse_square`, `tank_icon`, `tank_transparent`, `static`

For the aiming mark, see [The 2D gunsight](#the-2d-gunsight).

Interface art is excluded from the coverage calculation described below, so a
skin that redraws every map tile but no interface art still counts as complete.

## Higher resolution art

Add `@Nx` to a filename to supply that sprite at N times its native size:

```
grass.png          16 x 16
grass@2x.png       32 x 32
grass@4x.png       64 x 64
tank_self_00@2x.png    32 x 32
shell_00@2x.png         6 x 8     (native is 3 x 4)
indent_on@2x.png      108 x 108   (native is 54 x 54)
```

`N` runs from 2 to 8. Note that density is relative to **each sprite's own**
native size, not to a fixed 16 pixels — the stock set is not uniformly 16 × 16.

You do not have to supply every sprite at every density. Mixing is fine, and the
**Tile detail** setting decides what the player gets:

- **Classic** — always the base size, upscaled without smoothing. Pixel art stays
  pixel art. This is the default.
- **Match to zoom** — one density for the whole sheet: the highest that every map
  sprite has, capped at the current zoom. Never mixes a crisp tank with a blocky
  road.
- **High detail** — the best density each sprite individually has. Partial
  coverage means mixed crispness, which is what shipping partial art asks for.

All three are greyed out when the active skin has nothing above its base size,
since they would then build the same thing. When only *some* of your sprites
have finer art, **Match to zoom** alone is greyed out: it needs a density every
sprite has, so it would build exactly Classic's tiles. Classic and High detail
stay available, and High detail is the one that uses the art you did supply.

For a chosen density the game looks for, in order: the exact `@Nx` file, the
nearest larger `@Mx` scaled down, your SVG rasterised at that size, the nearest
smaller `@Mx` scaled up, then the base-size chain. All of that is point-sampled,
as is a sheet coarser than the size being built — the artwork is pixel art and
stays crisp that way, which is what 1.x did too.

A whole sheet finer than the size being built is the one thing averaged rather
than point-sampled, weighted by each pixel's own alpha so the key colour cannot
bleed into an edge. That is the case when you ship a 2× sheet and the player is
at zoom 1, and it is what lets dithered art average to the tone you drew it to
make instead of collapsing to whichever pixels the sampling happened to land
on.

A whole sheet supplied at 2× or more counts as covering **every** sprite at that
density, so a single `skin32.bmp` at 992 × 352 gives you a complete 2× skin.

## SVG

A `.svg` is rasterised at whatever size is needed, so one file covers every
density. `MaxPixelDensity` caps how fine it will be drawn.

At base size SVG is tried before PNG for the same sprite name, so if you ship
both, the SVG wins. Above base size the order in the previous section applies:
an exact `@Nx` file, or the nearest larger `@Mx`, wins over the SVG.

## Rotating skins

If you set `InGameRotate=1`, you can ship only the north-facing `_00` sprite of a
tank group and the game will produce the other fifteen by rotating it when it
builds the sheet.

```ini
[Skin]
Name=One Tank
InGameRotate=1
```

```
skins/onetank/
    skin.ini
    tank_self_00.png
    tank_good_00.png
```

Rules:

- It applies to the six tank groups only. **Shells are not rotated** — their
  sprites change shape by direction (3 × 4 north, 4 × 3 east, 4 × 4 diagonal), so
  a rotated copy would not fit.
- A group is only rotated if **your skin** supplied its `_00`. If you leave a
  group out entirely it uses the built-in art untouched.
- **A facing you draw yourself always wins.** Ship `tank_self_04.png` alongside
  `tank_self_00.png` and that facing uses your file; the other fourteen are
  rotated.
- A skin that supplies a whole sheet is not rotated, because a sheet already
  contains all sixteen facings.
- Tanks turn in sixteen steps, the same as any other skin. Rotation saves you
  drawing fifteen sprites; it does not make the turn smoother.
- Rotated art benefits from **Texture filter** set to Linear or Pixel art —
  Nearest makes rotated edges shimmer.

## Sound names

Any of these can be replaced, at `sounds/<name>` or at the skin's top level:

```
big_explosion_far.wav      big_explosion_near.wav     bubbles.wav
farming_tree_far.wav       farming_tree_near.wav      hit_tank_far.wav
hit_tank_near.wav          hit_tank_self.wav          man_building_far.wav
man_building_near.wav      man_dying_far.wav          man_dying_near.wav
man_lay_mine_near.wav      mine_explosion_far.wav     mine_explosion_near.wav
shooting_far.wav           shooting_near.wav          shooting_self.wav
shot_building_far.wav      shot_building_near.wav     shot_tree_far.wav
shot_tree_near.wav         tank_sinking_far.wav       tank_sinking_near.wav
lobby_chat.wav             lobby_countdown.wav        lobby_game_start.wav
lobby_player_join.wav      lobby_player_leave.wav     lobby_ready.wav
lobby_unready.wav          ping_default.wav           ping_standard.wav
ping_caution.wav           ping_assist.wav            ping_attack.wav
ping_onmyway.wav           ping_botcommand.wav
```

`near` and `far` are the same event heard close by or at a distance.

### Ping sounds

A received smart ping plays the sound for its own kind — `ping_attack.wav` for
an Attack ping — and `ping_default.wav` when there is no file for that kind, in
your skin or in the game. The game itself ships only `ping_default.wav` and
`ping_caution.wav`, so out of the box four of the six kinds play the default
one.

That makes both of the obvious skins easy. Replace `ping_default.wav` alone and
every kind without its own file plays yours. Ship `ping_attack.wav` alone and
only the Attack ping changes, with the rest still on the game's default. Each
of the seven takes `_0` through `_9` variants like any other sound.

Mix ping files to the level you want them heard at: the game plays them as
authored, with no ping-specific gain, so a skin's ping is exactly as loud as its
file. The two the game ships peak at about half scale, which keeps a ping under
the shells and explosions it is heard against; a file mastered to full scale
will shout over the fight.

A file that will not decode, or an empty one, counts as no file: that kind falls
back rather than pinging silently. The log line below says how many kinds ended
up on the default.

### Variants

A sound can have more than one file, and one of them is picked each time that
sound plays. Beside `<name>.wav`, ship any of `<name>_0.wav` through
`<name>_9.wav`:

```
skins/mytheme/sounds/
    farming_tree_near_0.wav
    farming_tree_near_1.wav
    farming_tree_near_2.wav
```

- The pool for a sound is whichever of those eleven names your skin holds: the
  ten numbered ones plus the plain `<name>.wav`, which counts as a member like
  any other. Eleven is the most a sound can have.
- Gaps are fine — `_0`, `_1` and `_5` is a pool of three. `_10` and above are
  not part of the scheme and are ignored.
- Each file is looked for at `sounds/<file>` and then at the skin's top level,
  the same two places a single sound file is looked for.
- **One source wins the whole sound.** If your skin holds any file for a sound
  that decodes, your files are the pool and the game's own is not mixed in.
  Three chops of your own do not end up rotating with the stock one.
- A file that will not decode is dropped and the rest of the pool still plays.
  If none of your files for a sound decode, the game's own sound is used rather
  than silence.
- Names match case-insensitively, and nothing goes in `skin.ini`. A variant is
  found by its filename alone.
- Variants are a skin feature. The game's own set is one file per effect, so a
  sound you do not replace has a pool of one.
- The file that played last is never the one picked next. Two files therefore
  alternate; a larger pool is random, but never the same file twice running.

**No sound name ends in `_<digit>`**, and none will, so a numbered file is
always a variant and never a sound in its own right. Nothing in the list above
is shaped that way.

Give the files in a pool matching loudness and length. One that is louder or
longer than its neighbours is heard as a wobble on every shot rather than as
variety.

Two players hear different variants of the same event. The choice is made on
each machine as the sound plays rather than sent with the event, so both hear
the same shot but not the same recording of it.

## Checking a skin

`SkinCheck` reads a skin the way the game does and says what the game will make
of every file and setting, without starting the game. Build it with
`cmake --build <build> --target SkinCheck`, then give it one or more skin
folders or `.wsf` files:

```
SkinCheck [--json] [--strict] [--quiet] mytheme [other.wsf ...]
```

Each line is grouped by area (skin.ini, 2D art, craters, sounds, the 3D look,
each 3D model, trees, gulls and ducks, building pieces, ground cover, ground
and sky images, team colour, files never read) and starts with one word:

- **SUPPLIED**: the game uses the skin's file or setting.
- **MISSING**: the skin has none, so the game falls back to the built-in, and
  the line says which.
- **WARNING**: the game uses it, but changed: a value held to its range, a
  sprite scaled to fit, a model with no gun part, no gulls or ducks at all.
- **PROBLEM**: the game refuses or ignores it: an unknown key or section, a
  value it cannot read, a model it cannot load, a file it never opens.
- **NOTE**: a fact worth knowing, such as which gulls and ducks are drawn.

`--quiet` prints only warnings and problems, `--json` prints the same facts as
JSON, and `--strict` fails on warnings as well. The exit code is 0 when the
game takes the skin as it is, 1 when it refuses or ignores part of it, and 2
when the skin cannot be read at all. The checker only reads; it writes nothing
and needs no network or graphics card.

A skin with a misspelt key, a sheet sprite at the wrong size, a lone duck and
a misspelt file name:

```
$ SkinCheck --quiet mytheme
Skin: mytheme
  "My Theme" by Your Name

skin.ini
  PROBLEM   [Scene3d] Lok: line 6: not a key the game knows (did you mean Look?); the line is ignored

2D art
  WARNING   grass.png: 32x32, but the sprite is 16x16: the game point-samples it to fit

gulls and ducks
  PROBLEM   3d/duck.glb: refused: no ducks are drawn: they need 3d/duck_sitting.glb as well, which the skin does not have
  WARNING   rule: no gulls or ducks fly over this skin's water: give 3d/gull.glb, or 3d/duck.glb with 3d/duck_sitting.glb

files never read
  PROBLEM   forrest.png: never read: not a name the game looks for (did you mean forest.png?)

Summary: full 3D (2D art and 3D files); 5 supplied, 370 fall back to the built-in, 2 warnings, 3 problems
```

## Packaging a .wsf

A `.wsf` is a zip with a different extension. From the folder containing your
skin directory:

```
zip -r mytheme.wsf mytheme
```

Copy the result into the skins folder. Either a folder or a `.wsf` works, so
packaging is only for sharing.

Do not use Finder's **Compress** on macOS: it adds a `__MACOSX` folder beside
yours, so the archive no longer has a single top-level folder to strip and none
of your filenames match. Use the `zip` command above instead.

## Publishing to the Steam Workshop

Under Steam, a **Publish to Workshop...** button appears on the Skin row for a
skin in your own skins folder that loaded. The built-in art, Workshop skins and
skins that failed to load cannot be published.

The dialog's title defaults to `Name` and its description to `Notes` from
`skin.ini`. The preview image is rendered from the skin's own 2D art (its
tanks, a base, a pillbox and two terrain tiles); you cannot supply your own,
and the 3D models are not in it. What is uploaded is a `.wsf`: a folder skin is
zipped for you, with the files at its top level and in its `sounds/` and `3d/`
folders and nothing else, and an existing `.wsf` is uploaded as it is. A file
over 64 MB, and files past the 4,096th, are left out of a zip the game makes,
as they are ignored in any zip it reads.

After a successful publish the game writes `WorkshopId` and `WorkshopAuthor`
into your `skin.ini`. In a `.wsf` that means unpacking the archive and zipping
it again: the files at its top level and in `sounds/` and `3d/` come through,
their names lowercased, and a single folder wrapping everything is dropped.
Publishing again then offers **Update the item this skin came from**. That
option is preselected only when `WorkshopAuthor` matches the account you are
signed in with; a copy of someone else's skin defaults to **Publish as a new
item**.

Subscribed Workshop skins appear in the same picker tagged Workshop. One that
Steam has not finished downloading is listed greyed and cannot be picked until
it arrives.

## Which sprites move smoothly

The **Animation smoothness** setting can position sprites more finely than whole
game pixels. It has three modes:

- **Classic** — whole game pixels, as the game has always drawn. This is the
  default.
- **Match pixelation** — motion snaps to the size of one sheet texel on screen,
  a step between Classic and Smooth.
- **Smooth** — continuous motion, as fine as the screen allows.

A separate **Smooth shells** checkbox, shown in the Classic and Match
pixelation modes, moves shells smoothly on their own, since they are small and
fast and stepping shows on them most. Both settings are the player's; a skin
cannot set them.

A **Texture filter** setting chooses Nearest, Linear or Pixel art for the tile
sheet only. Nearest is the default. See `RecommendedFilter` above for how a
skin can suggest one.

Finer positioning only applies where the game has a finer position to use:

| Moves smoothly | Stays on whole pixels |
|---|---|
| Your own tank | Other players' tanks |
| Shells | Other players' little green men |
| Tank-explosion debris | Your own little green man |
| | Explosions (they do not move) |

Other players' positions arrive over the network already rounded to game pixels,
so there is nothing finer to draw with. This is a property of the game, not of
your skin, and no artwork changes it.

## What a skin cannot change

- Fonts, menu and dialog colours, and the lobby and settings interface. The
  colour of the classic window's numbers and newswire text is the skin's (see
  [The window palette](#the-window-palette)); the fonts are not.
- The builder's indicator at the top right of the classic window: its white
  ring and arrow, and the orange disc while he is dead.
- The frames the touch layout and the full screen map draw round their
  panels.
- The map overview's own layers — its fog, grid and labels.
- Anything about how the game plays. A skin is artwork and sound only.
- In the 3D view, what is listed under
  [What a 3D skin cannot change](SKINS_3D.md#what-a-3d-skin-cannot-change).

## Troubleshooting

Skins are loaded when you pick one and when the game starts. If something looks
wrong, the log records what was used. It is at `winbolo.log` in the same
preferences folder as the `skins` directory. For the 3D view's files, see
[When a file is refused](SKINS_3D.md#when-a-file-is-refused).

```
tileLoaderBuildSheet: scale=2, sheet=992x352, tile detail=classic, loaded 0 SVG, 289 PNG, 2 BMP fallback sprites; skin=user:mytheme: 0 SVG, 12 PNG, 4 @Nx, 0 sheet sprites from a density 1 sheet, 0 slots filled by rotation
```

It is one line in the log. Every sprite is counted exactly once, so the
built-in counts and the skin counts always add up to 307. Reading it:

- **`skin=none`** — your skin was not found or failed to open. Check it is in the
  right folder and that a `.wsf` is a valid zip.
- **`skin=` names your skin but every count is 0** — it opened, but no filename
  matched. Check spelling against the sprite list above; names are
  case-insensitive but must otherwise match exactly.
- **`from a density 1 sheet`** when you shipped a 2× or larger sheet — the
  dimensions are not an exact multiple of 496 × 176, so it was treated as 1×.
  A warning line just above names the file and its actual size. The same
  words appear when the skin has no sheet at all, so check the sheet sprite
  count beside it: 0 means no sheet was used.
- **`0 slots filled by rotation`** with `InGameRotate=1` — the skin did not supply
  a group's `_00`, or it supplies a whole sheet.

Sounds get a line of their own:

```
soundSetup: 34 effects, 12 from skin=user:mytheme, 7 with variants (max 4), 2 members unreadable, 1 fell back to the built-in, 4 ping kinds on the default sound
```

Reading it:

- **`34 effects`** — sounds with at least one file that plays. There are 38 in
  all, but six of those are the per-kind ping sounds, which are allowed to be
  missing (see [Ping sounds](#ping-sounds)); short of that, a smaller number
  means some sound has nothing to play at all, and a warning line just above
  names the file.
- **`12 from skin=`** — sounds whose pool came from your skin rather than from
  the game's own set. **`skin=none`** means no skin is loaded: either you have
  not picked one, or yours was not found or failed to open.
- **`7 with variants (max 4)`** — how many sounds have more than one file, and
  the largest pool of any sound. With no `_N` files anywhere this reads
  `0 with variants (max 1)`.
- **`2 members unreadable`** — individual files that would not decode, each with
  its own warning line naming it just above. This is how you find out that
  `farming_tree_near_5.wav` was never picked up.
- **`1 fell back to the built-in`** — sounds where your skin held files but none
  of them decoded, so the game's own sound is what plays.
- **`4 ping kinds on the default sound`** — ping kinds with no file of their
  own anywhere, which play `ping_default.wav`. A line just above names each
  one. Five is what the game on its own gives you, since it ships
  `ping_caution.wav` and nothing else per-kind; each sound your skin adds
  takes one off that count. A kind your skin meant to cover but which is
  still listed here has its file in the wrong place or under the wrong name.

The last two count different things. One bad file among several moves
`members unreadable` only, and the sound still works with one variant fewer. A
sound whose whole pool is bad moves both, and what you hear there is the game's
own audio rather than yours.

A skin that fails to load when you pick it leaves the previous one selected and
shows an error in the settings panel. At startup it is different: if the saved
skin cannot be opened (a `.wsf` on an unmounted drive, or a Workshop item still
downloading) the game uses the built-in art and says so only in the log. Your
choice is kept, and it applies again as soon as the files are there.

The Log Viewer opened on its own has no skin setting. It reads the skin and
the Tile detail chosen in the game when it starts, so a change made in the game
shows the next time the Log Viewer is opened. It finds a skin in the skins
folder above by itself. A Steam Workshop skin, or one kept beside the game, it
opens from where the game last loaded it, so the game has to have run once with
that skin chosen. Until then the Log Viewer draws the built-in art.
