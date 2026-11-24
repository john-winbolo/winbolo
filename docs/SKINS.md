# Making a WinBolo skin

A skin replaces some or all of the game's artwork and sounds. You can replace
one tile or every one of them — anything you leave out falls back to the
built-in asset, so a skin that only recolours grass is a perfectly good skin.

## Where skins live

Put skins in the `skins` folder under WinBolo's preferences directory:

| Platform | Path |
|---|---|
| Windows | `%APPDATA%\WinBolo\WinBolo\skins\` |
| macOS | `~/Library/Application Support/WinBolo/WinBolo/skins/` |
| Linux | `~/.local/share/WinBolo/WinBolo/skins/` |

The **Open skins folder** button in Settings → Display & Sound → Skin opens it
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
```

If everything inside the zip sits under a single top-level folder, that folder is
stripped — so zipping the `mytheme` directory itself gives a working `.wsf`
without repacking.

Only the top level and the `sounds/` folder are read. Files in any other
subfolder are ignored, so `sprites/grass.png` never matches `grass.png`.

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

Pick it in Settings → Display & Sound → Skin. It applies immediately.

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

Two more sections are described further down: `[MapPalette]` under
[The map palette](#the-map-palette), and `[Scene3d]` under
[The 3D view's colours](#the-3d-views-colours). Any other section is ignored,
so a skin may carry its own without the game reading it.

- **`MaxPixelDensity`** — the finest multiple your SVG art is meant to be drawn
  at. `0` or absent means unlimited, which is right for genuine vector art. Set
  it to `1` if your SVGs are pixel-art rectangle grids that should stay chunky.
  It only caps SVGs; `@Nx` PNG files are never capped, because shipping the file
  is the statement.
- **`InGameRotate`** — see [Rotating skins](#rotating-skins).
- **`RecommendedFilter`** — which Texture filter setting suits your art:
  `nearest`, `linear` or `pixelart` (`pixel art` and `pixel-art` are accepted
  too). The game only shows it. It appears under
  your notes in the skin picker, and the entry you named is marked
  "(recommended)" in the Texture filter dropdown. Nothing is applied or
  preselected: the player's own Texture filter setting always wins, whatever
  you put here. Leave it out if you have no preference.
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
  drawn in one of them is the colour of the tank it stands for. **If you
  repaint the tanks, set these to match**, or a player's marker and their tank
  will be different colours. If you leave the tank art alone, leave these
  alone. `TeamGrey` is the one to watch: grey is also the structural colour
  every tank shares, so that row has no colour of its own to read.
- A pillbox draws the same whatever its health, and a square carrying a mine
  draws as the ground under it.

These colours are the map at a glance rather than the map in detail, so the
built-in set keeps the ground dark and low contrast and lets the markers carry
the eye. A set with loud ground will read as busy once pings, fog and markers
are drawn over it.

### The 3D view's colours

The 3D view draws its world in colours of its own: the sky, the light, the
haze, the water, the ground and the buildings. None of it comes from your
sprites, so a skin sets these in a `[Scene3d]` section of `skin.ini`. Leave the
section out and the 3D view looks as it always does.

```ini
[Scene3d]
; the sky
SkyTop=#4884f9
SkyHorizon=#9ebddb
Clouds=#ffffff
FarSea=#1a478a

; the light
Sun=#999999
SkyLight=#808080
Shadow=0.75

; the haze
Haze=#9ebddb
HazeDistance=1

; water
River=#3a84ba
DeepSea=#143a7c
Foam=#ffffff
Shore=#b8aa7a
RiverBed=#687660
SeaBed=#223654

; the ground, one key per terrain
Grass=#689846
Swamp=#5c7e5c
Rubble=#847664
Crater=#7c684c
CraterFloor=#46382c
CraterRim=#ac946c
Road=#565a62
RoadLines=#d6d0b6
Paving=#74706a
Kerb=#bab6aa
BasePad=#aaa696
ForestFloor=#3e6834
ForestShade=#1a3a24
Rock=#a89884
RockFoot=#3e3834
Earth=#745e44

; buildings and bridges
Wall=#ac7052
WallFoot=#704e3e
WallTop=#ccc0aa
Roof=#c09c74
HalfWall=#92644c
HalfWallTop=#a8927c
BridgeEdge=#a8a49a
BridgeRail=#cec8ba
BridgePier=#706c66

; what is out of sight
Remembered=#969eb0
Unseen=#2c323a
```

Those are the built-in values, written as near as six hex digits come. Unlike
the map palette, the block is a guide and not a no-op: a few built-in values
are not whole hex steps, and `SkyTop` and `SkyHorizon` are worked out from
the haze when you leave them out. **Name only the keys you change.**

| Key | What it colours |
| --- | --- |
| `SkyTop` | The sky overhead. Left out, it is the haze made deeper and bluer, so it follows `Haze`. |
| `SkyHorizon` | The sky at the horizon, and the ground's far edge where nothing has been seen. Left out, it is `Haze`. |
| `Clouds` | The clouds, in the sky and drifting under a camera pulled far back. |
| `FarSea` | The sea beyond the map's edge, before the light falls on it. |
| `Sun` | Sunlight, on every face that looks towards the sun. Brighter than the built-in grey makes the world brighter. |
| `SkyLight` | The light of the open sky, which every face gets, sunlit or not. Together with `Sun` it decides how bright the world is and how dark the shaded sides are. |
| `Shadow` | How much of the sun a shadow takes away, from `0` (no shadows) to `1` (shadows get only `SkyLight`). Built in, `0.75`. |
| `Haze` | What the distance fades into. |
| `HazeDistance` | How far off the haze lies, as a multiple of the built-in distance, from `0.25` (thick haze close in) to `1.5`. Built in, `1`. It stops at `1.5` because past that the edge of the drawn world would show through. |
| `River` | River water, and the water under a boat or a bridge. |
| `DeepSea` | Deep sea water. |
| `Foam` | White water: along shores, round boats and tanks in water, and in wakes. |
| `Shore` | The sand along a shore. |
| `RiverBed` | The bed a river's shallow water is seen over. |
| `SeaBed` | The bed of deep sea. |
| `Grass` | Grass, and the tufts that grow in it close to. |
| `Swamp` | Swamp, and its reeds. The 3D view adds its own dull purple cast and puddles over this colour. |
| `Rubble` | The ground of a rubble square. The blocks of broken wall on it follow `Wall`. |
| `Crater` | The ground round a crater. |
| `CraterFloor` | The scorched middle of a crater. |
| `CraterRim` | The ring of thrown-up earth round it. |
| `Road` | Road, and the deck of a bridge. |
| `RoadLines` | The line down a road's middle. |
| `Paving` | A paved field, where roads fill a block. |
| `Kerb` | The kerb where paving meets open ground. |
| `BasePad` | The pad a base stands on. |
| `ForestFloor` | The ground under a forest's edge. |
| `ForestShade` | The shade under a deep forest's crowns. |
| `Rock` | A cliff's face, and the stones at its foot. |
| `RockFoot` | The dark band at the foot of a cliff. |
| `Earth` | A bare step between two levels of ground too low to be a cliff. |
| `Wall` | A building's walls. |
| `WallFoot` | The darker course where a wall meets the ground, and the same course at the foot of a half building. |
| `WallTop` | The cap along the top of a wall. |
| `Roof` | A building's roof, and the vents and skylights on it. |
| `HalfWall` | The sides of a half building's broken stumps. |
| `HalfWallTop` | Their broken tops. |
| `BridgeEdge` | A bridge's kerbs. |
| `BridgeRail` | Its rails. |
| `BridgePier` | Its piers and its underside. |
| `Remembered` | What multiplies the colour of ground out of sight, which also loses most of its colour. `#ffffff` draws remembered ground as if it were in sight. |
| `Unseen` | The dark face over ground never seen. |

- Every key is optional and stands on its own. Colours are written as for the
  map palette: `#rrggbb`, `rrggbb` or `0xrrggbb`, exactly six hex digits, key
  names matched without regard to case. A colour that does not read leaves
  that key built in.
- `Shadow` and `HazeDistance` are numbers. One outside its range is held to the
  nearest end of it; one that does not read leaves the key built in.
- The world's light falls on all of it. Purple grass under teal sunlight is not
  purple on screen, and a dark `Sun` and `SkyLight` darken every colour you
  chose.
- The 3D view adds its own patterns over these colours — mottling on the
  ground, courses of brick on walls, ripples and glints on water, paler ground
  up hills and bare earth on slopes — so a colour is the middle of what is
  drawn, not every pixel of it. An image of your own can take the place of
  a surface's pattern: see [The 3D view's ground images](#the-3d-views-ground-images).
- Ground drawn from the tile sheet (the 3D view's classic tiles setting) takes
  its tops from your sprites instead. There the ground and water colours above
  apply only to what stands up from it — walls, half buildings,
  rubble blocks, the grass tufts, reeds and stones, and the faces between two
  levels (`Rock`, `RockFoot`, `Earth`) — and to never-seen ground. The sky,
  light, haze, `Foam` (round boats and in wakes; the shore foam is painted
  water's) and `Remembered` keys apply in both.
- Not set here: tanks, pillboxes, bases, boats, mines, trees, the shell in
  flight and the explosion are models, which a skin replaces with its own
  files (see [The 3D view's models](#the-3d-views-models)); the other effects
  (smoke, fire, splashes, sparks) are always the view's own; the colours the
  game gives players' tanks and bases are theirs; and the 2D map, minimap and
  HUD are the map palette and your sprites.

### The 3D view's ground images

Beside its colours, a skin can give the 3D view's painted ground an image for
each of its surfaces: grass, roads, walls, a bridge's deck and so on. Put the
images directly in the skin's `3d/` folder, named `ground_<name>.png` (or
`.jpg`, where there is no `.png` of that name). Give as many or as few as you
like: a surface with no image is drawn exactly as it always is.

| File | What it covers | The colour it multiplies | Repeat key | Built in |
| --- | --- | --- | --- | --- |
| `ground_grass.png` | Grass, a road's verge, and the ground under pillboxes | `Grass` | `GrassRepeat` | 2 |
| `ground_swamp.png` | Swamp | `Swamp` | `SwampRepeat` | 2 |
| `ground_rubble.png` | The ground of a rubble square | `Rubble` | `RubbleRepeat` | 2 |
| `ground_crater.png` | A crater, its dish and the ground round it | `Crater`, `CraterRim`, `CraterFloor` | `CraterRepeat` | 2 |
| `ground_forest_floor.png` | The ground at a forest's edge | `ForestFloor` | `ForestFloorRepeat` | 2 |
| `ground_shore.png` | The sand along a shore and the bed under rivers and the sea | `Shore`, `RiverBed`, `SeaBed` | `ShoreRepeat` | 2 |
| `ground_rock.png` | Ground too steep to be anything but rock: a cliff | `Rock`, `RockFoot` | `RockRepeat` | 2 |
| `ground_road.png` | A road's asphalt | `Road` | `RoadRepeat` | 1 |
| `ground_paving.png` | A paved field, where roads fill a block | `Paving` | `PavingRepeat` | 1 |
| `ground_kerb.png` | A paved field's kerb | `Kerb` | `KerbRepeat` | 1 |
| `ground_base_pad.png` | The pad a base stands on | `BasePad` | `BasePadRepeat` | 1 |
| `ground_wall.png` | A building's walls, foot course and all | `Wall`, `WallFoot` | `WallRepeat` | 1 |
| `ground_wall_top.png` | The cap along a wall's top, a roof's parapet, and the top of a wall one square thick | `WallTop` | `WallTopRepeat` | 1 |
| `ground_roof.png` | A building's roof | `Roof` | `RoofRepeat` | 1 |
| `ground_half_wall.png` | The sides of a half building's broken stumps | `HalfWall`, `WallFoot` | `HalfWallRepeat` | 0.5 |
| `ground_half_wall_top.png` | Their broken tops | `HalfWallTop` | `HalfWallTopRepeat` | 0.5 |
| `ground_bridge_deck.png` | A bridge's top, its asphalt and its kerbs | `Road`, `BridgeEdge` | `BridgeDeckRepeat` | 1 |
| `ground_bridge_rail.png` | A bridge's rails | `BridgeRail` | `BridgeRailRepeat` | 1 |
| `ground_bridge_pier.png` | A bridge's piers, and the sides and underside of its slab | `BridgePier` | `BridgePierRepeat` | 1 |

```ini
[Scene3d]
; ground_grass.png covers three squares before it repeats, and the
; road image is drawn in its own colours
GrassRepeat=3
Road=#ffffff
```

**The colour rule.** An image multiplies the colour the 3D view would have
drawn there: the surface's built-in colour, or the one your `[Scene3d]`
section gives it, with all its shading (the darker foot of a cliff or a wall,
remembered ground's dimming). White in your image keeps that colour exactly;
darker darkens it. So:

- For a *pattern* over the colour — cracks, panel seams, speckle — draw your
  image in near-white and light greys, with the pattern darker. The colour
  keys go on choosing the colour, and a skin can recolour a pattern without
  touching the image.
- For an image in *its own colours*, set the colour (or colours) it
  multiplies to `#ffffff` in `[Scene3d]`. A dark colour left under a
  full-colour image darkens it.

**What the image replaces.** The view's own pattern for that surface is not
drawn over your image: the mottle and grass tufts on ground, a swamp's mud,
reeds and puddles, brick courses on walls, slabs on paving, and the beds and
cracks of rock. Everything else still is: sunlight and shadow, the haze,
remembered ground's dimming, the grid lines, and on open ground the paler
tint up hills, bare earth on steep slopes and the faint contour lines. The
road's centre line (`RoadLines`), the water, a roof's vents and skylights,
rubble's blocks, trees and a deep forest's shade keep their built-in look.

**How it is laid.** By where it is in the world, so it carries on from one
square to the next with no seam, on flat ground and on slopes:

- On the ground and on tops, it lies flat with the image's top to the north,
  as the map is drawn. A road's image is turned a quarter where the road runs
  north to south, and so is a bridge's deck, so that the image's left to
  right runs along a straight road whichever way it goes; on corners,
  junctions and paved fields it lies with its top to the north.
- On walls, it stands upright, left to right as you face the wall, with the
  image's top edge at the top of the wall, so the courses of a street line up
  whatever the ground does under it. A half building's image hangs from where
  a whole stump's top would be. At a repeat of one square (or a half, or a
  quarter) the image meets itself round every corner of a building.
- On a cliff, whose faces lean every way, it is mixed between lying flat and
  standing upright by how much each face leans, so there is no line where one
  gives over to the other.
- Grass, swamp, rubble, crater, forest floor and shore run into each other
  softly, as their colours do: across the squares beside one another, each
  square's image fades into its neighbour's, half and half at the edge
  between them. A square of any of those whose neighbour has no image fades
  into the view's own pattern for it. Everything else (roads, paving, walls,
  a bridge) has a hard edge, as its colour does.
- Far off, smaller copies of the image are drawn, so it does not shimmer.

**How often it repeats.** `<Surface>Repeat` in `[Scene3d]` is how many squares
one copy of the image covers, each way: `GrassRepeat=3` lays one copy over
three squares by three. From `0.125` to `16`; a number outside that is held
to the nearest end, and one that does not read leaves the built-in. The
built-in is two squares for the ground that blends and for rock, so the
image does not repeat with the map's squares and draw their grid; one square
for roads, paving, walls, roofs and a bridge, which are built square by square
and a storey tall, so a road's lanes line up from square to square and a wall
image covers one storey; and half a square for half buildings, whose stumps
are half a square across. Keep walls at one square or a half, a quarter and
so on, or their images will not meet round a building's corners.

**The images themselves.**

- PNG or JPEG, no more than 3 MB.
- Square, and a power of two across: 16, 32, 64, 128, 256, 512 or 1024 pixels.
  One that is not, or that does not read, is refused, the log says why, and
  that surface keeps its built-in look.
- Make it tile: its right edge runs on into its left and its bottom into its
  top.
- They are all drawn at one size: the largest you give, but no more than 512
  pixels, and halved again until all of them fit in 16 MB. That is sixteen
  images at 512, or every one of the nineteen at 256. A smaller image is
  smoothed up to that size and a larger one averaged down, and the log says
  so. Give them all at one size to have them drawn as you made them.
- They are drawn solid: transparency is ignored.
- Painted ground only. With the 3D view's classic tiles setting the ground
  wears your tile sheet, and these images are not used.
- There is no image for `Earth`: painted ground has no steps of bare earth.

### The 3D view's models

A skin can replace the 3D view's models with its own, as glTF binary files
(`.glb`, which Blender exports) in the skin's `3d/` folder. A model with no
file, or whose file is refused, is drawn built in, and the log says why.

The game can write its own models out as a starting point:
`Scene3dExport <folder>` writes every one a skin may replace to
`<folder>/3d/`, each under the name the skin uses. Open one in Blender,
change it, and export it again as glTF binary.

| Files | What they are |
| --- | --- |
| `tank.glb`, `tank_boat.glb`, `boat.glb` | A tank, a tank on a boat, an empty boat |
| `builder_stand.glb`, `builder_walk_a.glb`, `builder_walk_b.glb`, `builder_work_a.glb`, `builder_work_b.glb`, `builder_chute.glb` | The builder's poses, and the builder under its parachute |
| `pill_00.glb` .. `pill_15.glb` | A pillbox, whole (00) to dead (15) |
| `base.glb`, `mine.glb`, `wreck.glb` | A base, a mine, what is left of a tank |
| `shell.glb` | A shell in flight, with its glow and its trail |
| `explosion_0.glb` .. `explosion_7.glb` | The explosion, first flash (0) to last smoke (7) |
| `tree_0.glb` .. `tree_3.glb`, `tree_0_far.glb` .. `tree_3_far.glb` | The trees, each whole and as its far crown |

**Space.** One unit is one map square, y is up and the model faces north,
glTF's -z (east is +x). A model stands on y = 0 at its origin, except the
shell and the explosion, which are placed in the air (below).

**Parts.** Each part's material name says what it is: `plain`, `unlit`,
`glow` (drawn brighter than its colour whatever the light, with a glow round
it, as fire is), `facing` (a flat shape drawn in its x and y that turns to
face the eye, as the view's puffs of smoke do), `facing_glow` (the same,
glowing), `water`, `ground`, `track_left`, `track_right`, `flag`, `gun`,
`leaves` and others; `team` and its shades take the owner's colour. A name
the game does not know is `plain`. A part may carry one image, the same one
for every textured part of the file, which multiplies its colour.

**See-through.** A vertex colour's alpha under 1 makes its triangles
see-through. A textured part's image alpha does what its material's
`alphaMode` says:

| `alphaMode` | What the image's alpha does |
| --- | --- |
| `OPAQUE`, or none | Nothing on a solid part; on a part whose vertices are see-through it multiplies theirs, as it always has. |
| `BLEND` | The part is see-through, its alpha the image's times its vertex colour's. |
| `MASK` | Where the image's alpha times the vertex colour's is under `alphaCutoff` (0.5 where it names none), the part is cut away; the rest is solid, casts a shadow with the same holes, and hides what is behind it. |

`BLEND` and `MASK` work on parts that do not move: they are ignored on a
track, a flag, a gun, white water and leaves. Trees are always drawn solid,
whatever the file says, so a forest never shows what is in it.

**Size.** A model must be about the size of the built-in it replaces: within
the built-in's box grown by a quarter of its size each way, and at least half
its size along each axis. The shell and the explosion are looser (below).
A `facing` part is measured as it turns: as wide and as deep as it reaches
from the model's middle.

#### The shell and the explosion

`shell.glb` replaces the whole of the built-in shell, its case, the glow at
its tail and its trail of smoke: draw all of them in the one model. It
points north (-z), its origin is the middle of the shell, and its trail runs
south (+z) behind it, a square or so long in the built-in. The game places
the origin where the shell is, 0.34 of a square above the ground, about the
height of a tank's muzzle, and turns it to the way it flies in sixteenths of
a turn, clockwise seen from above.

The explosion is eight files, one for each of its stages, each shown for one
of the game's frames: `explosion_0.glb` is the first flash, `explosion_7.glb`
the last of the smoke. Each is placed with its origin 0.25 of a square above
the ground where the shell burst (the ground is 0.24 under the origin), never
turned. The stages go together:

- `explosion_0.glb` must be there for any stage to be yours.
- A stage with no file uses the nearest lower stage that has one, so three
  files, `explosion_0`, `explosion_3` and `explosion_6`, give an explosion of
  three looks.
- If any stage's file is refused, every stage is drawn built in, so an
  explosion never changes its style part way through, and the log names the
  file and why.

How big a burst looks is a matter of style, so the shell and each stage may
reach out half again the built-in's size each way: within the built-in's box
(that stage's, for an explosion) grown by half its size each way, and at
least a quarter of its size along each axis. `Scene3dExport` writes the
built-in shell and stages for you to measure against.

A painted burst that faces the eye is the easy way to draw an explosion:
a square in x and y with a `facing_glow` material, an image with alpha and
`alphaMode` `BLEND`, growing and fading from stage to stage by its size and
its vertex colour's alpha. Paint every stage from one image: stages whose
images are the very same, pixel for pixel, are drawn as one texture, and a
busy fight costs a draw or two for all of them. Parts named `glow` glow as
the built-in fire does, textured or not. The explosion casts no shadow.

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

### Bases and pillboxes

`base_good`, `base_evil`, `base_neutral`

`pillbox_good_00`–`15` and `pillbox_evil_00`–`15` — these sixteen are **armour
levels, not facings**, so they are never rotated. (`pillbox_evil15`, without the
second underscore, is a legacy duplicate that also exists.)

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

`indent_on`, `indent_off`, `indent_dot_on`, `indent_dot_off`, `gunsight`,
`mouse_square`, `tank_icon`, `tank_transparent`, `static`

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
`skin.ini`. The preview image is rendered from the skin's own art; you cannot
supply your own. What is uploaded is a `.wsf`: a folder skin is zipped for you,
and an existing `.wsf` is rebuilt with the `skin.ini` change below. In either
case the archive entries are flattened to the top level (plus `sounds/`) and
lowercased.

After a successful publish the game writes `WorkshopId` and `WorkshopAuthor`
into your `skin.ini`, so publishing again offers **Update the item this skin
came from**. That option is preselected only when `WorkshopAuthor` matches the
account you are signed in with; a copy of someone else's skin defaults to
**Publish as a new item**.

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

- Fonts, menu and dialog colours, and the lobby and settings interface.
- The map overview's own layers — its fog, grid and labels.
- Anything about how the game plays. A skin is artwork and sound only.

## Troubleshooting

Skins are loaded when you pick one and when the game starts. If something looks
wrong, the log records what was used. It is at `winbolo.log` in the same
preferences folder as the `skins` directory.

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
