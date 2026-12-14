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
    3d/                         3d/
        tank.glb                    tank.glb
```

If everything inside the zip sits under a single top-level folder, that folder is
stripped — so zipping the `mytheme` directory itself gives a working `.wsf`
without repacking.

Only the top level and the `sounds/` and `3d/` folders are read: your
sprites, background and `skin.ini` at the top level, sounds in `sounds/` (or at
the top level), and the 3D view's files in `3d/` (see
[The 3D view](#the-3d-view)). Files in any other folder, including a folder
inside `sounds/` or `3d/`, are ignored, so `sprites/grass.png` never matches
`grass.png`.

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

Three more sections are described further down: `[MapPalette]` under
[The map palette](#the-map-palette), `[WindowPalette]` under
[The window palette](#the-window-palette), and `[Scene3d]` under
[The [Scene3d] section](#the-scene3d-section). Any other section is ignored,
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

Models, ground images, the world's colours and where things go on your
models, in a `3d/` folder and a `[Scene3d]` section of `skin.ini`: see
[The 3D view](#the-3d-view).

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

## The 3D view

The 3D view draws the map as a world you can look round: models for the
tanks, pillboxes, bases and trees, ground with hills and water, a sky. None of
it comes from your sprites. A skin changes it with its own files in a `3d/`
folder and with a `[Scene3d]` section in `skin.ini`. Leave both out and the
3D view looks as it always does. A skin may have 3D parts and no 2D art at
all, or the other way round.

### What a 3D skin can change

- **Models.** The tank, the tank on a boat, the empty boat, the builder's
  poses, the pillbox at each stage of damage, the base, the mine, the wreck of
  a tank, the trees, the shell in flight, the explosion, the birds that
  fly up out of a forest, and the gulls and ducks about the water. See
  [The model files](#the-model-files).
- **Ground images.** An image for each painted surface: grass, roads, walls,
  a bridge and so on. See [Ground images](#ground-images).
- **Colours.** The sky, the light, the haze, the water, the ground and the
  buildings. See [Colours](#colours).
- **The sky's way round.** The sun due north and the moon due south (their
  look, or an image of your own for each), how the sky brightens from south to
  north, and how the clouds gather in the east. See
  [The sky's way round](#the-skys-way-round).
- **Ground cover.** The small things on the ground, grass, tufts, flowers,
  reeds, stones, bushes, ferns, moss, logs and the like: a model of your own
  for each kind, and how much of each grows, how big, how spread out and on
  which ground. See [Ground cover](#ground-cover).
- **Where things go on your models.** Where the muzzle flash, the aerial, the
  exhaust and a damaged tank's smoke come from, how high a tank stands on a
  boat, and where a base's beam of light starts. See
  [Where things go on your models](#where-things-go-on-your-models).

Everything else is the 3D view's own: see
[What a 3D skin cannot change](#what-a-3d-skin-cannot-change).

### The 3d folder

All of a skin's 3D files go directly in a folder named `3d` inside the skin,
beside `skin.ini`:

```
skins/mytheme/
    skin.ini              the [Scene3d] section
    3d/
        tank.glb          models
        boat.glb
        tree_0.glb
        tree_0_far.glb
        ground_grass.png  ground images
        ground_road.jpg
        sky_north.png     the marks in the sky
        sky_south.png
```

- Only files directly in `3d/` are read. A folder inside it, and anything in
  that folder, is ignored, so you can keep your working files there.
- File names in it are matched without regard to case. Name the folder
  itself `3d`, in lower case: in a skin folder on Linux, a folder named `3D`
  is not found.
- In a `.wsf` or `.zip` the folder is `3d/` inside the archive, as `sounds/`
  is. Zipping the whole skin folder keeps it.
- Every file is optional. A model or image you leave out is drawn built in.

### Starting from the game's own models

The quickest start is to change the game's own models. A program called
`Scene3dExport` writes every model a skin can replace as a file under the
name the skin uses:

```
Scene3dExport mytheme
```

writes `mytheme/3d/tank.glb`, `mytheme/3d/boat.glb` and the rest, 50 files in
all. It is not part of the game's download at present: it is built from the
game's source code, with `cmake --build <build folder> --target
Scene3dExport`. The models with a team colour are written in the 3D view's
red, with their team parts named, so a model you change still takes every
side's colour (see [Team colour](#team-colour)).

Programs that write whole skins from code (Miniature's 2D sprites, Diorama, Classic (smooth), Classic (blocky) 2 and Alien) are in `tools/skin-gen`; see [its README](../tools/skin-gen/README.md).

Model files are glTF binary files (`.glb`). Open one in a 3D modelling program
that reads and writes glTF binary, change it, and write it back out as glTF
binary under the same name.

**What the game reads.** The reader is made to take files written by
Blender's glTF exporter as well as its own. It takes:

- parts placed by nested objects, each moved, turned and scaled, including
  a mirror (the faces are turned back to face out);
- faces that share their corners, and faces that do not;
- vertex colours as numbers of any of the usual kinds, with or without
  alpha, or none at all (white);
- a material's base colour, which multiplies the vertex colour;
- material names with a number added at the end, such as `team.001`, and in
  any case;
- normals, or none (the faces' own are worked out);
- one image packed inside the file (see [Textures](#textures)), with a
  normal map and a finish map beside it (see
  [Normal maps and finish maps](#normal-maps-and-finish-maps)).

It refuses: a file over 10 MB; a `.gltf` with separate files, or a `.glb`
whose data or image is in another file; anything but triangles; more than
65,536 vertices or 65,536 triangles; more than 256 parts drawn, 256 objects,
16 levels of nesting or 64 materials; any point more than 64 squares from
the origin; a file that draws nothing; and an extension the file says it
needs other than unlit materials (`KHR_materials_unlit`) and texture
transforms (`KHR_texture_transform`). Cameras, skeletons and morph targets in
the file are ignored.

**What to keep when you change a model.**

- **The units, the up direction and the facing.** One unit is one map
  square. Up is up (glTF's +y). A model faces north, which is glTF's -z, and
  east is +x. Everything stands on the ground at y = 0 with its middle at the
  origin, except the shell, the explosion, the bird, the gull and the flying
  duck, which are centred on the origin because they are drawn in the air. A
  tank on a boat, an empty boat and the duck sitting on the water have y = 0
  at the waterline.
- **The size.** See [The size rule](#the-size-rule).
- **The part names.** Each part's material name says what the part does: a
  track, the gun, a team-coloured hull. Keep the names the exported file has,
  and use them for parts you add. See [Part names](#part-names).

### The model files

| File | Replaces | Rules |
| --- | --- | --- |
| `tank.glb` | A tank on land. The game leans it on slopes and in craters itself, and raises its gun. | Name the barrel's parts `gun` for it to be raised (see [The gun](#the-gun)). Put the turret in a node named `turret` for it to turn (see [The turret](#the-turret)). |
| `tank_boat.glb` | A tank on a boat, with the boat. | Without it, the game puts `tank.glb` on `boat.glb` where the skin has both, `BoatDeckHeight` up (see [Where things go on your models](#where-things-go-on-your-models)), with the built-in white water at the bow; that tank is drawn with `tank.glb`'s image and the boat in its vertex colours. With neither, it is built in. |
| `boat.glb` | An empty boat. | |
| `builder_stand.glb`, `builder_walk_a.glb`, `builder_walk_b.glb`, `builder_work_a.glb`, `builder_work_b.glb` | The builder standing, walking (left foot, then right foot forward) and at work (hammer up, then down). | Each pose is its own file: one you leave out is the built-in pose. Give all five, or none. |
| `builder_chute.glb` | The builder under his parachute, or on the craft he rides down (see [How the builder lands](#how-the-builder-lands)). | |
| `builder_lander.glb` | The craft with nobody on it, rising away once it has set the builder down. | Only drawn with `BuilderLanding=Hover`; without it, `builder_chute.glb` is drawn for it. In `builder_chute.glb`'s place and box. |
| `pill_00.glb` to `pill_15.glb` | A pillbox, whole (00) to dead (15). | `pill_00.glb` must be there for any stage to be yours. A stage with no file uses the nearest lower stage that has one. |
| `base.glb` | A base. | |
| `mine.glb` | A mine. | |
| `wreck.glb` | What is left of a tank. | |
| `shell.glb` | A shell in flight, with its glow and its trail. | See [The shell and the explosion](#the-shell-and-the-explosion). |
| `explosion_0.glb` to `explosion_7.glb` | The explosion, first flash (0) to last smoke (7). | Taken or refused together: see [The shell and the explosion](#the-shell-and-the-explosion). |
| `bird.glb` | A bird, one of the flock that flies up out of a forest. | One model with its wings level: the game beats the wings. See [The bird](#the-bird). |
| `gull.glb` | A gull wheeling over the sea. | As `bird.glb`. Without it your skin has no gulls. See [Gulls and ducks](#gulls-and-ducks). |
| `duck.glb`, `duck_sitting.glb` | A duck flying, and a duck sitting on a river. | Taken or refused together: without both your skin has no ducks. See [Gulls and ducks](#gulls-and-ducks). |
| `tree_0.glb` to `tree_3.glb`, `tree_0_far.glb` to `tree_3_far.glb` | The four kinds of tree, each whole and as its far crown. | Taken or refused together: see [Trees](#trees). |

A file the game cannot use is not drawn: the built-in model is drawn in its
place, and the log says which file and why (see
[When a file is refused](#when-a-file-is-refused)).

### Part names

A part's material name is `<kind>`, or `<kind>_<colour>` for a part in a
shade of the team colour. A name the game does not know is `plain`.

| Kind | What the part does |
| --- | --- |
| `plain` | An ordinary surface, lit by the sun and the sky. It may be left out before a colour: `team` is a plain part in the team colour. |
| `unlit` | Drawn in its own colour whatever the light, with no shading. |
| `glow` | Drawn brighter than its colour whatever the light, with a glow round it, as fire is. |
| `track_left`, `track_right` | A tank's left (-x) or right (+x) track. Its links run round as the tank drives. A part named just `track` is split into the two by which side of x = 0 each point is on. |
| `gun` | Slides back when the gun fires, and is raised to point over the ground ahead: see [The gun](#the-gun). |
| `turret` | A tank's turret, drawn as `plain`, where the model has no node named `turret`: see [The turret](#the-turret). `turret_team` and its shades are the same in the team colour. |
| `seam` | A thin tube along an edge, drawn as a line: its points lie round the tube's middle, each normal pointing out from it. Lit as `plain`. Far off, where the tube would be thinner than about a pixel, it is drawn about a pixel wide, so it never fades away. The Classic 3D skin's black lines along its walls' and roofs' edges are `seam` parts. |
| `flag` | Waves as cloth, more the further a point is from the pole it hangs on, which the game finds from the rest of the model: the base's flag. |
| `bow_wave` | White water that shows only while a boat is under way. |
| `foam` | White water lying on the surface, broken into drifting patches. |
| `facing` | A flat shape, drawn in its x and y, that turns to face the eye, as the view's puffs of smoke do. |
| `facing_glow` | The same, glowing. |
| `wing` | A bird's wing: the game raises and lowers it as the bird, the gull or the flying duck flies (see [The bird](#the-bird)). Drawn as `plain`. On any other model, the sitting duck among them, it is `plain` and does not move. |
| `wing_glow` | The same, glowing as `glow` does. |
| `leaves`, `leaves_far` | Sway in the wind: a tree's leaves, and its far crown's. A tree's parts are made these whatever they are named (see [Trees](#trees)). |
| `water`, `ground`, `masonry`, `swamp`, `rock`, `paving`, `canopy`, `tuft` | The 3D view's own surfaces, which its ground is made of. They are read, but they are meant for the ground: on a model, use `plain`. |

The exported files have one more kind of name, `<kind>_no_normal`, on a few
parts the game lights without a direction. Keep it where you find it.

### The gun

A tank's `gun` parts are raised together to point over the ground ahead of
the muzzle: a tank down in a crater or at the foot of a slope points its gun
over the rim. They turn about the back end of the gun parts, at the middle
of their height: put the back of the barrel where it meets the turret or
the mantlet, which may be inside it. They are never lowered below the line
of the hull, and raised at most 0.3 radians (about 17 degrees) from it,
easing there over about a tenth of a second. The flash
as it fires and the shell's first moments are drawn at the tip of the
raised barrel, from `TankMuzzleHeight` and `TankMuzzleAhead` (see
[Where things go on your models](#where-things-go-on-your-models)), and
the shell eases onto its usual height a square past it.

A tank with no `gun` part is not raised: its flash and shell start at the
muzzle point, leaned with the tank. A tank on a boat never raises its gun.

### The turret

With the player's 3D setting **Hull follows travel direction** on, a tank's
hull faces the way it moves, one of 16 directions, and its turret turns on
the hull to the exact way it aims. Only a tank whose model has a turret is
drawn this way.

- **A node named `turret`.** Everything in the node and under it turns,
  each part keeping its own material. It turns about the model's up axis
  through the node's own origin, so put the node's origin at the middle of
  the turret ring. The name is read as part names are: any case, with
  Blender's `.001` and the like left off. The exported files of a tank with
  a turret have this node. Give a model one such node: with more than one,
  everything in any of them turns about the first one's origin.
- **Or parts named `turret`.** Where nothing is in a node named `turret`,
  the parts named `turret` (or `turret_team` and its shades) turn instead,
  about the middle of their spread across the ground. A node named `turret`
  with nothing in it gives the point they turn about in place of that
  middle. Where a node named `turret` has parts in it, a part named `turret`
  outside it does not turn.
- **The gun turns with it** wherever its `gun` parts are, inside the node
  or not, since the shell leaves the way the tank aims.
- **No turret.** A model with neither is drawn as before, facing the way the
  tank aims, with the setting on or off.

`tank.glb` and `tank_boat.glb` are each read for their own turret: a skin
whose `tank_boat.glb` has none draws its tank on a boat facing the aim, and
its tank on land with a turning turret. Where the game puts `tank.glb` on
`boat.glb`, the turret is `tank.glb`'s and the boat does not turn with it.
The middle a turret turns about is kept in 128ths of a square, within half
a square of the model's origin; one put further out is moved in to that. In
any model but these two a node or a part named `turret` turns nothing.

### Team colour

A part named `team`, or `<kind>_team`, is drawn in the colour the game gives
the thing's side: your own tank, a friend's and an enemy's each have one, and
a pillbox's or a base's owner has one (a base nobody holds is yellow). Its own
vertex colour and base colour are not used, only its alpha. The exported files
are in the 3D view's red.

A shade of the team colour is the colour moved part of the way to white or to
black:

- `team_light_34` is the team colour moved 0.34 of the way to white.
- `team_dark_20` is the team colour moved 0.20 of the way to black.
- Two digits are hundredths. A third, after another underscore, is
  thousandths: `team_dark_06_5` is 0.065 of the way.
- A kind goes before it: `flag_team` is a waving flag in the team colour.

The built-in tank's hull and turret are `team`, its track guards a paler
shade, so a tank's side shows from above.

### Textures

A model file may carry one image, which every textured part of the file
shares and which multiplies each part's colour: white in the image keeps the
part's colour, grey darkens it. On a team-coloured part, white is the team
colour itself.

- The image must be packed inside the `.glb`, as a PNG or a JPEG, no more
  than 3 MB and no more than 1024 pixels each way. A second, different image
  in the same file is refused.
- It repeats: texture coordinates past 0 to 1 wrap round it.
- Only the first set of texture coordinates is read. A texture's offset,
  turn and scale (`KHR_texture_transform`) are applied.
- Keep images small: a tank covers a few hundred pixels of the screen at the
  closest the camera comes, so 256 or 512 pixels is plenty. All of a skin's
  model files, their images and maps and the models read from them share
  40 MB of the game's memory, and past that the game lets go of what it used
  least.
- Files whose images are the very same, pixel for pixel, share one texture.
  Painting the eight stages of the explosion from one image costs one
  texture, not eight.
- White water (`bow_wave` and `foam`) is never textured.

**See-through.** A vertex colour's alpha under 1 makes its triangles
see-through. A textured part's image alpha does what its material's
`alphaMode` says:

| `alphaMode` | What the image's alpha does |
| --- | --- |
| `OPAQUE`, or none | Nothing on a solid part; on a part whose vertices are see-through, it multiplies their alpha. |
| `BLEND` | The part is see-through, its alpha the image's times its vertex colour's. |
| `MASK` | Where the image's alpha times the vertex colour's is under `alphaCutoff` (0.5 where it names none), the part is cut away; the rest is solid, casts a shadow with the same holes, and hides what is behind it. |

`BLEND` and `MASK` work on parts that do not move: they are ignored on a
track, a flag, a gun, white water, leaves and a bird's wings. Trees are always drawn solid,
whatever the file says, so a forest never shows what is in it.

**Textured tracks.** A track's links run round the loop of its side view, 12
links to a square. On a textured track the game slides the image along to
match: it measures, from the track's own triangles, how far the texture
coordinates move for each square round the loop, and moves the image by that
much as the links run. So lay the track's image along the loop at an even
rate, the same distance of image for each length of track all the way round.
A few faces where the loop joins up may break the rate; most of the track
must keep it.

### Normal maps and finish maps

Beside its image a model file may carry two more, which the game uses at the
**Ultra** quality setting only. At every other setting the model is drawn as
if they were not there.

- A **normal map** gives the surface small bumps and dents the light picks
  out: rivets, panel lines, weld seams, raised plates, tread. The faces stay
  flat; only the light changes, so a rivet is lit on the side the sun is on
  whichever way the tank turns.
- A **finish map** says how shiny each point is and whether it is bare metal:
  polished steel, matt rubber, glossy paint, dull grime, each where you paint
  it.

They are the material fields any glTF exporter writes, Blender's included:

| Field | Image | What its pixels mean |
| --- | --- | --- |
| `normalTexture` | The normal map | Red: how far the surface leans along the image's left to right (0 full left, 128 none, 255 full right). Green: how far it leans **up the image**, towards the top row (0 down, 255 up). Blue: how much it faces straight out (255 for a flat surface). This is the usual "OpenGL" way round, the one glTF and Blender use; a map made the "DirectX" way has its green upside down and its bumps look dented: flip the green channel. `scale` multiplies the lean, 1 where the material names none. |
| `pbrMetallicRoughness.metallicRoughnessTexture` | The finish map | Green: how rough, 0 a mirror to 255 chalk. Blue: how much is bare metal, 0 paint, stone or rubber to 255 bare metal. Red and alpha are not read, so a map with ambient occlusion in its red works as it is. `roughnessFactor` and `metallicFactor` multiply green and blue. |

- Both must be packed inside the `.glb`, PNG or JPEG, no more than 3 MB each,
  and **exactly the size of the image**, which must be there too: they are
  laid over the model by the same texture coordinates. A material with a
  normal map and no base colour image (`baseColorTexture`) is checked but
  draws without it, as its part has no texture coordinates to lay it by.
- Like the image, one normal map and one finish map serve every textured
  part of the file. Name them in every textured part's material; a second,
  different normal map or finish map in one file is refused, as is one map
  named with two different `scale`s, or two different `metallicFactor`s or
  `roughnessFactor`s.
- A map must be laid as the image is: the same first set of texture
  coordinates, and the same `KHR_texture_transform` if any.
- Mirrored parts work: lay the left side of a tank over the same part of the
  image as the right and the bumps face the right way on both.
- Where a file has a finish map, the game uses it in place of its own guess
  at a part's finish from its colour, and adds none of its own wear: the
  scuffs, seams and chipped paint are yours to paint. A part with no finish
  map keeps the game's guess and wear.
- `metallicFactor` and `roughnessFactor` are read only in a material with a
  finish map. Without one they change nothing, so the 0 and 1 an exporter
  writes by default are harmless. To give a whole model one finish, use a
  finish map of a single colour.
- A file with both maps holds three images, so a 1024 pixel model takes
  12 MB of memory once read; 512 pixels is still plenty for a tank.

### The size rule

A model must be about the size of the built-in it replaces, so that it lines
up with the game's squares and does not hide what is beside it:

- It must lie within the built-in's box made larger by a quarter of the box's
  size each way (and by at least 0.02 of a square), so it may go below the
  ground only as far as that allows.
- It must be at least half the built-in's size along each of width, height
  and length.
- A `facing` part is measured as it turns: as wide and as deep as it reaches
  from the model's middle.
- The shell and each stage of the explosion are looser: see
  [The shell and the explosion](#the-shell-and-the-explosion). So are the
  bird, the gull and the ducks: see [The bird](#the-bird) and
  [Gulls and ducks](#gulls-and-ducks).

`Scene3dExport` writes the built-in models for you to measure against. The
built-in tank is 0.632 of a square wide, 0.4 tall, and reaches 0.56 ahead of
its middle (the gun) and 0.4 behind it; so a tank may be up to 0.5 tall and
reach 0.8 ahead and 0.64 behind. A tank on a boat put together from
`tank.glb` and `boat.glb` is held to the rule of the built-in tank on its
boat.

### Trees

A forest is drawn from up to ten kinds of tree. For each kind you give two
files: `tree_<n>.glb` (`n` from 0 to 9), the whole tree, drawn close to, and
`tree_<n>_far.glb`, its crown alone, which is drawn instead from further off
and casts the tree's shadow at every distance. The game makes two more forms
from the far crown itself: the crown on a plain trunk, for a forest's outer
row, and its top half, for a forest's middle. The names are the ones skins
have always used, so a skin made for four kinds of tree still loads as it
did.

- Each kind stands on its own. A forest picks among four kinds, or as many
  as your highest: with `tree_6.glb`, among seven. Every kind you leave out,
  or whose whole tree is refused, is the built-in one: the plain look's
  round tree, or in the miniature look (and with `Trees=Firs`) its fir or
  broadleaf. So a skin may give two trees and have the rest built in.
- A far crown that is missing or refused is made from the whole tree, where
  that has no more than 64 triangles, and is the built-in far crown of its
  kind otherwise. A far crown with no whole tree beside it is
  refused, and its kind is built in.
- A whole tree may have at most 256 triangles, a far crown at most 128:
  about as many as the miniature look's own, whose far crowns keep every
  tier or ball of leaves, the trunk and a broadleaf's limbs. A forest plants
  thousands of trees.
- As a whole tree nears the distance where only its far crown is drawn, it
  shrinks to a point inside the crown, so a far crown unlike its whole tree
  takes over with no jump. A whole tree whose every vertex carries 4 more
  than its sway in `_TAG`'s second number settles instead: it shrinks only
  to nine tenths of its size, for a far crown that is the same tree with
  fewer faces and a little inside it, so that the tree keeps its outline.
  Such a tree stands in a forest's roof, on its rim and in its middle
  alike, as its far crown without the parts named for `wood` and
  `woodpale`, since nothing stands under a roof. The mark is dropped where
  the far crown is missing or refused and the built-in one stands in.
  `Scene3dExport` marks its firs and broadleaves so.
- Seen from straight above, the whole tree and the far crown must each cover
  at least four fifths of what the built-in round tree or fir of the same
  kind covers, whichever covers less, so a forest still hides a tank in it.
- Each file is held to the size rule against the bigger of the built-in
  round tree and fir of its own kind: a tree may stand as tall as a fir.
  A tree at least nine tenths of a square wide both ways, as one tree to a
  square (`TreePlanting=Single`) may be, may also be as low as you like.
- A part named for a tree's colour class in place of `team` takes that
  colour of the palette (see [The palette](#the-palette)), times the part's
  own colour: `leafdark`, `leaf`, `leaflight`, `wood` and `woodpale` are
  `LeafDark`, `Leaf`, `LeafLight`, `Wood` and `WoodPale`, and a shade works as
  it does on `team` (`leaves_leafdark_light_10`).
- Every part of a whole tree sways as `leaves` and every part of a far crown
  as `leaves_far`, whatever it is named: a part made to sway keeps its own
  sway, and any other sways by its height as the built-in trees do. Every
  vertex and every pixel of a tree is made solid. The log remarks once on a
  whole tree with parts named `leaves_far`, a far crown with parts named
  `leaves`, and a file with see-through vertices or a see-through image.
- The far crown and the forms made from it are drawn with the whole tree's
  image only where `tree_<n>_far.glb` carries the very same image; otherwise
  they are drawn in their vertex colours, and the log says so once.
- A tree from your files falls whole when its square is shot down, in either
  look. A built-in fir snaps off over a stump; a built-in round tree falls
  whole.
- `Scene3dExport --pieces mytheme` writes the miniature look's firs and
  broadleaves as `mytheme/3d/tree_0.glb` to `tree_9.glb` with their far
  crowns, named for the palette's colours and with each vertex's sway, to
  start from; the Miniature skin carries them. It
  writes the plain look's four round trees into `mytheme/3d-plain-trees`.

### The shell and the explosion

`shell.glb` replaces the whole of the built-in shell, its case, the glow at
its tail and its trail of smoke: draw all of them in the one model. It
points north (-z), its origin is the middle of the shell, and its trail runs
south (+z) behind it, a square or so long in the built-in. The game places
the origin where the shell is, at the height of a tank's muzzle (0.34 of a
square above the ground, or your `TankMuzzleHeight`), and turns it to the way
it flies in sixteenths of a turn, clockwise seen from above.

The explosion is eight files, one for each of its stages, each shown for one
of the game's frames: `explosion_0.glb` is the first flash, `explosion_7.glb`
the last of the smoke. Each is placed with its origin 0.25 of a square above
the ground where the shell burst, so the ground is at y = -0.25 in the file,
and is never turned. The stages go together:

- `explosion_0.glb` must be there for any stage to be yours.
- A stage with no file uses the nearest lower stage that has one, so three
  files, `explosion_0`, `explosion_3` and `explosion_6`, give an explosion of
  three looks.
- If any stage's file is refused, every stage is drawn built in, so an
  explosion never changes its style part way through, and the log names the
  file and why.

How big a burst looks is a matter of style, so the shell and each stage may
reach out half again the built-in's size each way: within the built-in's box
(that stage's, for an explosion) made larger by half its size each way, and
at least a quarter of its size along each axis.

A painted burst that faces the eye is the easy way to draw an explosion:
a square in x and y with a `facing_glow` material, an image with alpha and
`alphaMode` `BLEND`, growing and fading from stage to stage by its size and
its vertex colour's alpha. Paint every stage from one image, so the stages
share one texture. Parts named `glow` glow as the built-in fire does,
textured or not. The explosion casts no shadow.

### The bird

When something bursts in a forest, a flock of birds may fly up out of it:
four to six birds, climbing away, wings beating seven times a second, and
fading out after three and a half seconds. It happens at the high and ultra
quality settings only. `bird.glb` is every bird of every flock. It is the
forest's bird alone: the gulls and ducks about the water are files of their
own (see [Gulls and ducks](#gulls-and-ducks)), and `bird.glb` does not stand
in for them.

- **One file, wings level.** Draw the bird flying north (-z), centred on the
  origin, with its wings spread out level to each side. Name the wings' parts
  `wing`, or `wing_glow` for a wing that glows; anything on a wing that
  should beat with it, such as a stripe or a spot, is named the same. In
  Blender that is the material's name; object names do not matter.
- **How the wings beat.** Each side's wings (the side by which side of x = 0
  each point is on) turn about a line running from nose to tail through
  that side's innermost wing point, so put that point where the wing meets
  the body. A point a distance d out from that line goes d × sin(a) up and
  comes in to d × cos(a) out, where a is the beat: up 0.8 of a radian (46°),
  up 0.15, down 0.45 and up 0.1, round and round. The wing's thickness stays
  upright, so draw wings thin. Everything not named `wing` or `wing_glow`
  stays where it is. A bird with no wing parts is drawn as it is, and the log
  says so once.
- **Fading.** At the end of its flight the game makes the whole bird
  see-through in three steps, whatever its colours.
- **Size.** The built-in bird is tiny, a quarter of a square from wing tip
  to wing tip and very flat, so the ordinary size rule would leave no room
  for a bird of any other shape. The bird is held to the shell's looser rule
  instead, against two boxes: it must lie within the box the built-in bird
  fills over its whole wing beat (0.26 of a square wide, 0.144 tall, 0.14
  long) made larger by half its size each way, and be at least a quarter of
  the built-in's size, wings level, along each axis. So a bird may be up to
  0.52 wide, reach from 0.127 below its middle to 0.161 above it and from
  0.145 ahead of it to 0.135 behind, and must be at least 0.065 wide. These
  are the file as it lies: with its wings raised it reaches higher.
- It is drawn many times at once, so keep it to a few hundred triangles.
- `Scene3dExport` writes the built-in bird as `bird.glb`, wings level and
  named `wing`: used as it is, it is drawn exactly as the built-in.

### Gulls and ducks

**A skin's 3D view has gulls and ducks only if the skin gives their models.
A skin that has anything in its `3d` folder, or a `[Scene3d]` look of its own,
and gives no `gull.glb` has no gulls; one that does not give both
`duck.glb` and `duck_sitting.glb` has no ducks.** With no skin, and with a
skin of 2D art alone (no `3d` folder and no `[Scene3d]`, `[Scene3dPalette]`,
`[Scene3dBuildings]` or `[Scene3dCover]` keys, so its 3D view is the game's
own), the game's own gulls and ducks are drawn. To start from the game's own,
run `Scene3dExport` (see
[Starting from the game's own models](#starting-from-the-games-own-models)):
it writes `gull.glb`, `duck.glb` and `duck_sitting.glb` with the rest, which
used as they are look exactly as the built-in ones, and you can change their
shapes and colours from there.

At the high and ultra quality settings a pair of gulls, now and then three,
wheel high over open sea off a coast, gliding with a flap now and then; and
two to four ducks glide down onto a calm stretch of river, sit there bobbing
and turning slowly, and fly off when a shell bursts or a tank comes near.
The "birds" setting turns them off with the forest's birds. Where, when and
how many is the game's own; a skin decides only what they look like.

- **The files.** `gull.glb` is the gull and `duck.glb` the duck flying,
  each one model drawn for every gull or flying duck, as `bird.glb` is for
  the forest's birds. `duck_sitting.glb` is the duck on the water.
- **The two ducks go together.** A skin gives both duck files or neither.
  If one is missing or refused, your skin has no ducks, and the log says of
  the other why it is not drawn. A gull needs only `gull.glb`.
- **Flying: as `bird.glb`.** Draw the gull or the duck flying north (-z),
  centred on the origin, with its wings spread out level to each side, and
  name the wings' parts `wing`, or `wing_glow` for a wing that glows. The
  game beats the wings as it beats a bird's (see [The bird](#the-bird)):
  each side turns about a line from nose to tail through its innermost wing
  point, so put that point where the wing meets the body; up 0.8 of a
  radian, up 0.15, down 0.45 and up 0.1, round and round. A gull beats
  slower than the forest's bird and glides most of the time; a duck beats
  fast. Everything not named `wing` or `wing_glow` stays where it is. A file
  with no wing parts is drawn as it is, and the log says so once.
- **Fading.** As gulls come and go, and as ducks fly off, the game makes the
  whole model see-through in three steps, whatever its colours.
- **Sitting: as it is.** Draw `duck_sitting.glb` facing north (-z), its
  middle at the origin, with y = 0 the waterline: the part below y = 0 is
  under the water. The game does not beat it: a part named `wing` on it is
  drawn as `plain` where it is, so fold the wings along the back. The game
  bobs it a little on the water, drifts it, and turns it slowly round.
- **Colours.** Each is drawn in its own colours: its vertex colours, its
  materials' base colours and its image, as any other model (see
  [Textures](#textures)). The 3D view's palette does not colour them. Name
  their parts `plain`, `unlit`, `glow`, `wing` or `wing_glow`; a part
  named `team` is drawn in the colour of no side, the 3D view's red, so
  leave it out, and the other kinds (`track`, `gun`, `flag` and the rest)
  have nothing to do on a bird.
- **Size.** Each is held to the bird's looser rule (see
  [The bird](#the-bird)) against the game's own gull, flying duck or sitting
  duck. The built-in gull is 0.40 of a square from wing tip to wing tip and
  the flying duck 0.22; a gull or a flying duck must lie within the box its
  built-in fills over its whole wing beat made larger by half its size each
  way, and be at least a quarter of its size, wings level, along each axis.
  The sitting duck does not beat, so it is held to its own box: within the
  built-in's box made larger by half each way, and at least a quarter of it.
  If a file is too big or too small the log says which way.
- **Triangles.** Up to six gulls and eight ducks are drawn at once. Keep each
  to a few hundred triangles; the built-in gull has 28, the flying duck 34
  and the sitting duck 40.

### Ground images

A skin can give the 3D view's painted ground an image for each of its
surfaces. Put the images directly in the skin's `3d/` folder, named
`ground_<name>.png` (or `.jpg`, where there is no `.png` of that name). Give
as many or as few as you like: a surface with no image is drawn exactly as it
always is.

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
| `ground_road_solid.png` | A road's asphalt where the 2D view draws one block with no centre line: a square in a two by two block of road, or a square by itself. With none, `ground_road.png` is drawn there | `Road` | `RoadSolidRepeat` | 1 |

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

- For a *pattern* over the colour (cracks, panel seams, speckle) draw your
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

**A swamp's water.** At High and Ultra quality the 3D view now and then
brings a bubble up out of a swamp's standing water: it swells, bursts and
leaves a small ring spreading. It comes up only where the swamp is drawn
as water, never on its mud or reeds:

- With no `ground_swamp.png`, the swamp is the view's own, in the built-in
  look or the miniature one (`Look=Miniature`, as the Miniature skin has
  it). The view knows where it drew the pools, so a skin needs nothing.
- With a `ground_swamp.png`, the view cannot tell water from mud in your
  picture. Give `3d/ground_swamp_water.png` beside it: a mask laid exactly
  as your swamp image is (same repeat, `SwampRepeat`, top to the north), white
  where your image shows open water and black where it shows ground. It need
  not be the same size as the image; the same rules apply (square, a power
  of two, 16 to 1024 pixels). Draw the white a little inside the water's
  edge: a bubble's ring reaches a twelfth of a square round it, and only
  places with water all round are used. On a square whose white is too
  small for that, the ring is drawn smaller, down to a thirtieth of a square
  round, so a small pool still bubbles. Only nearly white (85% or more)
  counts as water. Near the edge of a swamp, where your image fades into
  the next square's, the water counts for less, as it shows less.
- A skin with `ground_swamp.png` and no mask has no bubbles at all.
- The classic tiles setting draws the tile sheet's swamp, of which nothing
  is known, so it has no bubbles either.

### Ground cover

The 3D view scatters small things over the ground, drawn only from close by
and not at all at the lowest quality: grass, tufts and flowers on grass, reeds
in swamp, ferns, moss and fallen wood in forests, weeds through rubble and
along roads, stones, and clods round craters. A skin can give a model for
each kind, and say in a `[Scene3dCover]` section how each grows. It grows
on ground the skin paints with its own images (see
[Ground images](#ground-images)) as it does on the 3D view's own.

**The kinds.** Each kind's model is `3d/cover_<kind>.glb`, with up to nine
more, `cover_<kind>_2.glb` to `cover_<kind>_10.glb`, of which each place takes
one by a hash of where it is:

| Kind | What the 3D view puts there | Made at |
|------|-----------------------------|---------|
| `grass` | a clump of fine blades | 0.145 tall |
| `tuft` | a coarse tuft | 0.0775 tall |
| `flower` | a few flowers on thin stems | 0.075 tall |
| `seed` | a stalk gone to seed | 0.235 tall |
| `dock` | a broad-leaved weed lying flat | 0.065 radius |
| `weed` | a clump of weeds | 0.075 tall |
| `stone` | a stone | 0.0455 radius |
| `bush` | a low bush | 0.07 radius |
| `fern` | a fern | 0.085 tall |
| `reed` | a clump of reeds | 0.20 tall |
| `tussock` | a tussock | 0.08 radius |
| `moss` | a cushion of moss | 0.09 radius |
| `log` | a fallen log | 0.18, half its length |
| `stick` | a stick | 0.08, half its length |
| `clod` | a clod of earth | 0.0345 radius |

A kind you give no model for is drawn built in. `Scene3dExport --pieces
mytheme` writes the 3D view's own as `mytheme/3d/cover_*.glb` to start from.

**How a cover model is made.** Its foot is at the origin, where it stands on
the ground: x east, z south, y up, in squares. Make it the size in the table,
the size the 3D view's own is on the whole; each place scales it to the size
the thing it stands in for has there, and turns it any way. It may reach at
most 0.45 from its foot each way, and stand at most 0.30 tall, well under a
tank, so that no cover can hide one; a bigger file is refused (see
[When a file is refused](#when-a-file-is-refused)), and however big a place
or `Size` makes it, it is drawn no taller than 0.30. Its image, if it has
one, is not used: it is drawn in its vertex colours.

**Swaying.** A part in the `tuft` material sways in the wind in the miniature
look; a part in any other material (`plain`, say) stands still, as stones and
logs do.

**Colours from where it stands.** A part named for a class after its
material takes that colour of the place it stands, times its own vertex
colour, so white is the colour itself:

- `low` the kind's darker colour there: the foot of a blade, a stone's
  underside, bark.
- `tip` its lighter one: a blade's tip, a stone's top, a flower's petals.
- `rise` low at the model's foot to tip at its top, by height.
- `inner` a third: a flower's middle, a log's cut ends.

`tuft_rise`, `plain_low` and `tuft_tip_light_20` are such names (a shade
works as it does on `team`). A part with no class keeps its own colours.
Grass takes the colours the ground has under it, which follow your
`Grass` colour and palette.

**How each kind grows.** `[Scene3dCover]` has four entries for each kind, by
its name with a capital (`Grass`, `Tuft`, `Flower`, `Seed`, `Dock`, `Weed`,
`Stone`, `Bush`, `Fern`, `Reed`, `Tussock`, `Moss`, `Log`, `Stick`,
`Clod`):

```ini
[Scene3dCover]
ReedDensity=2
ReedGrounds=Swamp, Grass
StoneSize=1.5
BushSpread=0.5
MossGrounds=None
```

- `<Kind>Density`, 0 to 3, 1 built in: how many, times the built-in number.
  Where several stand on a square there are that many times as many; where
  one stands now and then it stands that many times as often. 0 is none.
- `<Kind>Size`, 0.25 to 2, 1 built in: how big, times the built-in size,
  never taller than 0.30.
- `<Kind>Spread`, 0 to 1.5, 1 built in: how far from the middle of its square
  each stands, times the built-in. 0 gathers them in the middle.
- `<Kind>Grounds`: the ground it grows on, any of `Grass`, `Swamp`, `Forest`,
  `Rubble`, `Road`, `Crater` and `Paving` (a paved square of road in the
  miniature look) apart by commas or spaces, or `None`. Built in, each grows
  where the 3D view puts it: grass, tufts, flowers, seed stalks and docks on
  grass; weeds on rubble, along roads and on paving; stones on grass, in
  forests, along roads and round craters; bushes on grass and in forests;
  ferns, sticks in forests; reeds and tussocks in swamp; moss in forests and
  on paving; logs in forests and swamp; clods round craters. On ground you
  add, a kind grows at places of its own, about as thickly as on its own
  ground times its density.

A number outside its range is held to it, and an entry that does not read,
or a ground list with a word that is not a ground, is left out. The quality
still decides whether any cover is drawn.

### The [Scene3d] section

`skin.ini`'s `[Scene3d]` section holds the 3D view's colours, how often each
ground image repeats, where things go on your models, and the sky's way
round. Every key is
optional and stands on its own: name three and you get those three with the
built-in rest. Key names are matched without regard to case.

- A colour is written as for the map palette: `#rrggbb`, `rrggbb` or
  `0xrrggbb`, exactly six hex digits. One that does not read leaves that key
  built in.
- A number is digits with an optional sign and point, such as `0.75` or
  `-0.2`. One outside the key's range is held to the nearest end of it; one
  that does not read, or an empty value, leaves the key built in.
- Nothing is reported about a key that did not read, so check your spelling.
  The log does say how many keys the section set.

#### Colours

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
| `Sun` | Sunlight, on every face that looks towards the sun. Brighter than the built-in grey makes the world brighter. The sun's disc in the sky takes its colour from this unless `NorthMark` gives another. |
| `SkyLight` | The light of the open sky, which every face gets, sunlit or not. Together with `Sun` it decides how bright the world is and how dark the shaded sides are. |
| `Shadow` | A number: how much of the sun a shadow takes away, from `0` (no shadows) to `1` (shadows get only `SkyLight`). Built in, `0.75`. |
| `Haze` | What the distance fades into. |
| `HazeDistance` | A number: how far off the haze lies, as a multiple of the built-in distance, from `0.25` (thick haze close in) to `1.5`. Built in, `1`. It stops at `1.5` because past that the edge of the drawn world would show through. |
| `River` | River water, and the water under a boat or a bridge. |
| `DeepSea` | Deep sea water. |
| `Foam` | White water: along shores, round boats and tanks in water, and in wakes. |
| `Shore` | The sand along a shore. |
| `RiverBed` | The bed a river's shallow water is seen over. |
| `SeaBed` | The bed of deep sea. |
| `SeaDots` | The dots of the 2D deep sea tile, laid on deep sea as small bumps standing out of the water, each where the tile has its dot. A square beside land or river takes the dots of the corner or side tile the 2D view would show there. Not given, or the same as `DeepSea`: no dots. |
| `SeaDotsShallow`, `SeaDotsDeep` | Numbers, not colours: how far under the water's surface the `SeaDots` lie, in squares, from `0` to `2.5`. Each dot takes its own depth between the two, picked by its place, the same every time. A dot under the water is one pixel of the tile across and as flat as a dot at the surface. It casts no shadow; the water drawn over it mutes it (`WaterOpacity`), and depth darkens it (`WaterAbsorption`). Not given: the dots stand at the surface. |
| `SeaDotsFlat` | `On` or `Off`: whether the `SeaDots` are painted flat into the deep sea's surface, each one pixel of the tile, with no sides and no shadow. They are lit, glint and reflect the sky as the water round them does. `SeaDotsShallow` and `SeaDotsDeep` are then not used. Not given: `Off`. |
| `WaterOpacity` | A number, not a colour: how much of what lies under it the deepest see-through water hides, from `0.05` to `0.93`. Shallower water hides less in step. Not given: `0.93`. |
| `SeaBedDepth`, `RiverBedDepth` | Numbers, not colours: how far under its surface the deep sea's bed and a river's bed lie, in squares, from `0.05` to `8`. Not given: `0.55` for the deep sea with `WaterTile=On`, `0.27` without, and `0.20` for a river. |
| `SeaDrop` | A number, not a colour: how far the deep sea's surface lies below a river's, in squares, from `0` to `1`. Not given: `0`, one level. |
| `WaterAbsorption`, `WaterAbyss` | A number and a colour: the deep sea's bed and the dots under the deep sea's surface go towards `WaterAbyss` the deeper they lie, as light dies in water, by `1 - e^(-WaterAbsorption x depth)`, depth in squares. A crater's floor, a river's bed and a tank that lie as low do not; `WaterAbsorption` from `0.01` to `8`. Shadows there fade out too, gone 1 square down. `WaterAbyss` not given: a dark navy. Not given: nothing darkens. |
| `RiverBedDark`, `RiverBedSpeck` | Colours. With `WaterTile=On`, a river's bed and its bank are dirt: each 1/16 of a square is `RiverBed`, `RiverBedDark` or, here and there, a fleck of `RiverBedSpeck`, picked by its place, the same every time. The dark lies in blocky blotches, and there is more of it the deeper the bed lies. Finer than a pixel, the cells blend to their average. `RiverBedSpeck` not given: `RiverBedDark`. Where the river meets the deep sea, the deep sea's bed takes `SeaBed` in place of `RiverBed`. The bank above the water and the first 0.04 of a square under it are wet and dark (`RiverBankWet`), and the river has no foam along its banks unless `RiverEdge` gives some, so the water's edge shows no pale line. Set both to `RiverBed` for a plain bed with no pattern. Not given: the bed is `RiverBed` alone, as before. |
| `RiverAbsorption` | A number, not a colour: with `RiverBedDark`, how fast a river's bed darkens under the river's surface, keeping its colour, by `e^(-RiverAbsorption x depth)`, depth in squares, from `0.01` to `8`. The channel's middle comes out darker than the shallows by its banks. Not given: no darkening. |
| `RiverOpacity` | A number, not a colour: with `RiverBedDark`, how much a river's deepest water hides, as `WaterOpacity` does for the rest, from `0.05` to `1`. Its shallows are not paled. Past `0.93` the water goes solid all the way to its banks, and at `1` no bed shows at all. Not given: as `WaterOpacity`. |
| `RiverEdge` | A number, not a colour: with `RiverBedDark`, how much of the shore's light foam lies along a river's banks, from `0` to `1`. Not given: `0`, none. |
| `RiverBankWet` | A number, not a colour: with `RiverBedDark`, how dark the wet bank above a river's water and just under it is, from `0` (not darkened) to `1`. Not given: `1`. |
| `BankSteps` | A number, not a colour: with `RiverBedDark`, how many steps a river's bed goes down in, from `0` to `16`. Each step is darker than the one above, with a dark line where it drops. Its edges are ragged by the sixteenth of a square. The ground's shape stays as `BankSlope` gives it. Not given: `0`, no steps. |
| `BankSlope` | A number, not a colour: with `WaterTile=On`, how far from the land a bank runs down to its bed's full depth, in squares, from `0.18` to `1`. The bank falls steeply first and then ever less steeply, as a worn channel does, so a river one square wide is deepest in its middle. The water over it is as deep as it is, clear over the shallows. Not given: the bank's foot is square, `0.18` out, and the water is as deep as its kind right up to the land. |
| `WaterRipples` | A number, not a colour: how much of the water's ripples, swell and the sun's glints on them show, from `0` (a flat surface, at every quality) to `1`. The water's depth, opacity and darkening stay as they are. Not given: `1`, as built in. |
| `WaterBlotches` | A number, not a colour: how much of the water's pale blotches show, from `0` (none) to `1`: its shading in soft patches and its pale patches, and at ultra quality the banks and weed of the bed under it. The ripples, the sun's glints and the sky's reflection stay. Not given: `1`, as built in. |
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

- The world's light falls on all of it. Purple grass under teal sunlight is not
  purple on screen, and a dark `Sun` and `SkyLight` darken every colour you
  chose.
- The 3D view adds its own patterns over these colours (mottling on the
  ground, courses of brick on walls, ripples and glints on water, paler ground
  up hills and bare earth on slopes), so a colour is the middle of what is
  drawn, not every pixel of it. An image of your own can take the place of a
  surface's pattern: see [Ground images](#ground-images).
- Ground drawn from the tile sheet (the 3D view's classic tiles setting) takes
  its tops from your sprites instead. There the ground and water colours above
  apply only to what stands up from it (walls, half buildings, rubble blocks,
  the grass tufts, reeds and stones, and the faces between two levels: `Rock`,
  `RockFoot`, `Earth`) and to never-seen ground. The sky, light, haze, `Foam`
  (round boats and in wakes; the shore foam is painted water's) and
  `Remembered` keys apply in both.
- These colours do not touch the models (they have their own colours, and
  take the side's team colour) or the 2D map, minimap and panel, which are the
  map palette and your sprites.

#### Repeats

`GrassRepeat` and the other `<Surface>Repeat` keys say how many squares one
copy of each ground image covers: see [Ground images](#ground-images).

#### Where things go on your models

The 3D view puts some things at fixed points of the tank, the boat and the
base: the flash at the gun's muzzle, the aerial on the engine deck, puffs of
exhaust from two pipes at the back, smoke from a damaged tank, a tank on the
boat's deck, and the beam of light that rises over a base. The built-in
models have these points where the table's middle column says. A model of
another shape needs them somewhere else: a tank whose gun is low at the front,
one with no engine deck for an aerial, a raft whose deck is higher than a
boat's. These keys say where they are on your models.

All are in squares, measured in the model's own space as it stands, from the
middle of the ground under it:

- **Height** is up from the ground (y).
- **Ahead** is forward from the middle (glTF's -z). Behind the middle is a
  negative number.
- **Right** is to the model's right (glTF's +x). Left is a negative number.

| Key | Built in | Range | What it places |
| --- | --- | --- | --- |
| `TankMuzzleHeight` | 0.34 | 0 to 0.6 | The middle of the gun's muzzle: the flash as it fires. A shell in flight is drawn at this height too. Both move with the gun as it is raised (see [The gun](#the-gun)). |
| `TankMuzzleAhead` | 0.5 | -0.8 to 0.8 | How far ahead of the middle the muzzle is. |
| `TankAerial` | 1 | 0 or 1 | `0` for a tank with no aerial: none is drawn. |
| `TankAerialRight` | -0.13 | -0.5 to 0.5 | The foot of the aerial. The aerial keeps its own length, so its tip moves with its foot. |
| `TankAerialAhead` | -0.29 | -0.8 to 0.8 | |
| `TankAerialFoot` | 0.295 | 0 to 0.6 | |
| `TankExhaust` | 1 | 0 or 1 | `0` for a tank that puffs no exhaust. |
| `TankExhaustRight` | 0.11 | -0.5 to 0.5 | The two exhaust pipes, this far either side of the middle (a negative number is the same as the positive one). |
| `TankExhaustAhead` | -0.42 | -0.8 to 0.8 | |
| `TankExhaustHeight` | 0.34 | 0 to 0.6 | |
| `TankSmokeAhead` | -0.32 | -0.8 to 0.8 | Where a damaged tank's smoke rises from. |
| `TankSmokeHeight` | 0.34 | 0 to 0.6 | |
| `BoatDeckHeight` | 0.12 | 0 to 0.3 | How far above the waterline a tank on a boat stands: `tank.glb` put on `boat.glb`, and that tank's aerial, muzzle flash and smoke, and the wreck of a tank lost on a boat. With `tank_boat.glb`, say where the tank in it stands. |
| `BaseBeamFoot` | 0.03 | 0 to 1 | How far above the ground at the middle of a base its beam of light starts. |

```ini
[Scene3d]
; a tank 1.2 times as tall as the built-in and 0.1 further forward,
; and a boat lifted 0.05 clear of the water
TankMuzzleHeight=0.408
TankMuzzleAhead=0.6
TankAerialAhead=-0.19
TankAerialFoot=0.354
TankExhaustAhead=-0.32
TankExhaustHeight=0.408
TankSmokeAhead=-0.22
TankSmokeHeight=0.408
BoatDeckHeight=0.17
```

- A key you leave out keeps its built-in point, so set every point your model
  moves.
- The ranges are the room the size rule leaves a model: a tank may be at most
  0.5 tall, so a point higher than 0.6 could never be on it.
- `0` or `1` keys: anything from `0.5` up counts as `1`.
- On a boat the tank's points are `BoatDeckHeight` higher.
- These keys only move what is drawn. Where a shell really starts, where it
  goes and what it hits are the game's, the same in every skin.
- The points are used whether your model was used or refused, so if the log
  says your `tank.glb` was refused, the built-in tank is drawn with your
  points.

#### The flag on a tank's aerial

Every tank whose player's country is known flies that country's flag on its
aerial, in place of the pennant in the team colour, and a bot's tank flies
the bot chip. The tank's own colours show whose side it is on; the flag only
says who is driving it. A tank whose player's country is not known keeps the
pennant. The flag hangs from the aerial's tip, so it moves with
`TankAerialRight`, `TankAerialAhead` and `TankAerialFoot`, and a tank with
`TankAerial=0` has none. A player who turns off **Flags on tanks** in
Settings, **3D Renderer**, sees the pennant on every tank.

| Key | Built in | Range | What it does |
| --- | --- | --- | --- |
| `TankFlagScale` | 1 | 0.25 to 3 | How big the flag is drawn, times its built-in size: 0.17 squares long in the plain look, as tall as the pennant it replaces, and 0.092 in the miniature look, half as tall again as its pennant; each 3 high for every 4 long. |

```ini
[Scene3d]
; a flag a little smaller, for a skin whose tanks are small
TankFlagScale=0.8
```

#### The sky's way round

The sky tells a player which way they are facing. Two marks stand low over
the horizon, low enough to show at the top of the picture when the camera
behind the tank faces their way: **the sun due north** and **a pale moon due
south**. The sky is a little **brighter towards the north** and darker towards
the south, so the west runs from dark to bright, and **the clouds gather in
the east**, with a bank of them low over the eastern horizon, leaving the west
clear. The light that shades the world and casts shadows comes from the
north-west, the sun's side of the sky, so shadows fall away from the sun.

A skin can turn the marks round the sky with `SkyMarkBearing`; without it,
north is always north. It can change how they look, and how strong the
brightening and the gathering are:

| Key | Built in | Range | What it changes |
| --- | --- | --- | --- |
| `NorthMark` | The `Sun` colour, warmed | colour | The sun's disc, or what multiplies `sky_north.png` (built in, white for an image). |
| `NorthMarkSize` | 2.4 | 0.5 to 12 | How wide the north mark looks, in degrees. |
| `NorthMarkGlow` | 0.35 | 0 to 3 | The glow round it, in its colour. `0` for none. |
| `SouthMark` | about `#dbe5ff` | colour | The moon, or what multiplies `sky_south.png` (built in, white for an image). |
| `SouthMarkSize` | 2.0 | 0.5 to 12 | How wide the south mark looks, in degrees. |
| `SouthMarkGlow` | 0.25 | 0 to 3 | The glow round it. |
| `SkyMarkHeight` | 2.6 | 1 to 85 | How far above the horizon both marks stand, in degrees. The camera behind the tank sees only about five degrees above the horizon: a mark much higher than the built-in is seen only when the player tips the camera up. |
| `NorthMarkHeight` | `SkyMarkHeight` | 1 to 85 | How far above the horizon the north mark stands, in degrees, in place of `SkyMarkHeight`. It moves the sun and the glint on the water with it; the light on the world stays as it is. Give it the same value as `SunHeight`, and `SkyMarkBearing` the same as `SunBearing`, and the sun stands in the sky just where the light comes from. |
| `SouthMarkHeight` | `SkyMarkHeight` | 1 to 85 | How far above the horizon the south mark stands, in degrees, in place of `SkyMarkHeight`. |
| `SkyBrightening` | 0.15 | 0 to 0.5 | How much brighter the sky and the haze are looking due north, and darker due south, as a part of their colour: `0.15` is 15%. `0` turns it off. The haze over the far ground follows the sky, so the ground meets the sky behind it in every direction. |
| `CloudsEast` | 0.85 | 0 to 1 | How strongly the clouds gather in the east. `0` spreads them evenly round the sky, with no bank low in the east; `1` leaves none outside the east. Clouds are never drawn over the marks. |
| `CloudsSouth` | 0 | 0 to 1 | How far the south-cloud layout takes the place of the sky's own clouds. In it the north is clear, the south is all white cloud, the east has no clouds but fades smoothly from white in the south to the sky's colour in the north, and the west is the sky's colour with more and more clouds the further south. The ways round are the world's. Each side changes evenly all the way round from north to south. The south mark is drawn under the cloud: round it the cloud thins and breaks, so it is seen through thin cloud and in the gaps. `0` is the built-in sky. |
| `SunBearing` | 325 | 0 to 360 | The way round the sky the light comes from, in degrees clockwise from north, so shadows fall away from it. The built-in is north-west; `0` puts the light with a sun due north. |
| `SunHeight` | 53 | 10 to 85 | How high over the horizon the light comes from, in degrees: low for long shadows and slopes lit very differently by side, high for short shadows and slopes lit nearly alike. Works with or without `SunBearing`. It moves only the light, not the sun's mark in the sky (`NorthMarkHeight` does that). |
| `SunCurve` | 1 | 1 to 4 | How sharply the sun's light changes with the way a face looks. `1` is plain light. Above it, a face turned towards the sun gets more light than level ground, and a face turned away gets less, while level ground keeps its own light. So slopes and walls lit from the sun's side stand out brighter, as a pixel bevel draws them. It is the sun's share raised to this power, measured against level ground's. |
| `SkyMarkBearing` | 0 | 0 to 360 | Turns both marks round the sky: the north mark (the sun) stands this many degrees clockwise from north, and the south mark opposite it. The glint on the water follows the sun. `90` with `SunBearing=90` puts the sun and its light in the east. |
| `SkyBearing` | 0 | 0 to 360 | Turns the sky's own layout round: its clouds, the bank of cloud low in the east, the `CloudsSouth` layout and the `SkyBrightening` sweep, with the haze over the far ground and the sky mirrored in water. What the built-in sky has due north then stands this many degrees clockwise from north, so `90` puts the clear north of `CloudsSouth=1` in the east. The marks do not turn with it: `SkyMarkBearing` turns them. Left out, the layout is the built-in one. |

```ini
[Scene3d]
; a red sun twice the size, standing higher, with no glow; a stronger sweep
; from a dark south to a bright north
NorthMark=#ff6040
NorthMarkSize=5
NorthMarkGlow=0
SkyMarkHeight=4
SkyBrightening=0.3
```

**Images for the marks.** `3d/sky_north.png` is drawn in place of the sun and
`3d/sky_south.png` in place of the moon: upright and facing the player, as
wide as `NorthMarkSize` or `SouthMarkSize` says, at the same place in the
sky. Their transparency is kept, so draw the mark on a clear background, and
leave a clear edge a few pixels wide: the outermost pixels are not drawn.

- PNG only, no more than 3 MB.
- Square, and a power of two across, from 16 to 1024 pixels. A larger one
  than 256 is halved down to 256, and the log says so.
- One that is not, or that does not read, is refused, the log says why, and
  the built-in mark is drawn:

```
3D view (game): skin sky image 3d/sky_south.png refused: the image is not square; the built-in mark is drawn
```

- The mark's glow is still drawn round an image, in the `NorthMark` or
  `SouthMark` colour; set `NorthMarkGlow=0` or `SouthMarkGlow=0` for none.

### The look of the world

`Look` in `[Scene3d]` picks one of the 3D view's two built-in looks: `Plain`,
the one it has always had and the one with no `Look`, or `Miniature`, a
painted tabletop model with brick houses, firs and ground cover. The quality
the player picks decides only how much of a look is drawn. Two of the choices
a look makes for itself a skin may make the other way:

```ini
[Scene3d]
Look=Plain
PaletteSky=On
Trees=Firs
```

- `PaletteSky`, `On` or `Off`: whether the sky and the haze keep only the
  palette's `SkyColour` of their colour, so that a strong blue does not stand
  apart from an earthy ground. The miniature look does this and the plain
  look does not; `On` asks for it in the plain look and `Off` turns it off in
  the miniature look.
- `Trees`, `Plain` or `Firs`: which built-in tree stands for each kind of
  tree your skin does not give (see [Trees](#trees)): the plain look's round
  trees, or the miniature look's firs, with the wood lying under them where
  you give none. Each look has its own without it.
- `TreePlanting`, `Mixed`, `Single` or `Tile`: `Mixed`, the one with no
  `TreePlanting`, stands two or three trees on a forest square, each put,
  sized, turned and picked among your kinds a little differently, and the
  middle of a big forest as crowns over shade. `Single` stands one tree, your
  first kind (`tree_0`), in the middle of every forest square, facing north
  at its own size, and the whole tree everywhere. A tree may reach the edges
  of its square. `Tile` is `Single`, but each square's tree is the kind its
  2D forest tile picks from the squares round it: `tree_0` for the plain
  forest tile, and `tree_1` to `tree_9` for the edge tiles in `tilenum.h`'s
  order, `FOREST_SINGLE`, `FOREST_BR`, `FOREST_BL`, `FOREST_AL`,
  `FOREST_AR`, `FOREST_ABOVE`, `FOREST_BELOW`, `FOREST_LEFT` and
  `FOREST_RIGHT`. A kind your skin does not give is `tree_0`, and a falling
  tree is `tree_0`.

### How the builder lands

`BuilderLanding` in `[Scene3d]` says how the builder comes down to the
ground, `Canopy` or `Hover`:

```ini
[Scene3d]
BuilderLanding=Hover
```

- `Canopy`, the one with no `BuilderLanding`: he flies in under his
  parachute, which swings, comes down the last of the way under it, and it
  falls in round him and sinks away, in the palette's `FxChuteCloth` and
  `FxChuteStripe`.
- `Hover`: `builder_chute.glb` is a craft he rides. It flies level with a
  gentle bob and tip, carries him down to the ground, and sets him there with
  a ring of dust and a ring of light round his feet; then, empty, it hovers
  over him a moment and rises away, fading, in about a second. It is drawn
  rising away as `builder_lander.glb`, the same craft with nobody on it, in
  the same place and box; without one, `builder_chute.glb` is drawn for it.

The builder's feet are at the model's origin in both files, so the craft
stands over him as it would over his head (a parachute's canopy stands
there too).

### A dead base's flag

While a base someone holds is dead (its armour gone, the cross in the base
status), the 3D view draws its flag at the foot of its pole, still in the
owner's colour, and raises it again when the base comes back. At ultra
quality the flag comes down and goes back up as it does when a base is
taken; at high it is simply down; below high it stays up. A base nobody
holds keeps its flag up. `BaseFlagDeadLowered` in `[Scene3d]`, `On` or
`Off`, turns this on or off:

```ini
[Scene3d]
BaseFlagDeadLowered=Off
```

- `On`, the one with no `BaseFlagDeadLowered`: a dead base's flag is lowered.
- `Off`: a dead base's flag stays up, as a live one's does.

Your `base.glb` gets this the way it gets the flag coming down for a base
taken: by naming its flag as cloth (`flag` in [Part names](#part-names)).

### The shore

At High and Ultra quality the ground just above the water is drawn wet: a
narrow, darker band along every bank and beach, the sea's a little wider, a
flooded crater's and the sill of a crater beside water too. Its top wanders
along the shore and climbs and falls slowly, a wave every six seconds or
so, each stretch of shore at its own point in the wave. At High the line of
foam along the shore comes out and draws back with it; at Ultra the water's
own waves already do. Only ground and swamp's edge are darkened: never a
road, a bridge, a base, a pillbox, a building or anything standing on the
ground. Below High there is none of it.

The band is the ground's own colour, darkened, so it follows whatever
`Grass`, `CraterRim` and the other [ground colours](#the-scene3d-section)
your skin names, and the foam is `Foam`. Two entries in `[Scene3d]`
change the rest:

```ini
[Scene3d]
ShoreBand=On
ShoreBandStrength=1.0
```

- `ShoreBand`, `On` or `Off`: whether the band is drawn and the foam comes
  and goes. With no `ShoreBand` the plain look has it and the miniature look
  does not: the miniature look draws beaches, banks and wet sand of its own,
  and `On` there adds this band on top of them.
- `ShoreBandStrength`, from `0` to `2`: how strong both are. `1` is the
  built-in; less is fainter; more makes the wet ground darker still and the
  foam reach further; `0` is the same as `Off`.

Ground that your skin draws with its own images (`3d/ground/grass.png` and
the rest) gets no band, and neither does ground drawn from the tile sheet.

### The sea at the horizon

Below the horizon the sky draws the sea running out to it. By default,
inside the map, past where the map is drawn, it draws the colour of the
sky's horizon alone, and outside the map a sea that fades into the horizon
more slowly than the ground fades into `Haze`. With a `Haze` that differs
from `SkyHorizon`, that shows as bands: the far ground in the haze's
colour, then a strip of the horizon's colour, then a bluer sea. A skin can
have the sea run on under the far map as well, hazed just as the ground is:

```ini
[Scene3d]
Haze=#6cb4ff
SkyHorizon=#6cb4ff
HorizonSea=On
```

- `HorizonSea`, `On` or `Off`: whether the sea below the horizon runs
  under the far map too and fades into the horizon over the same distance
  as the ground (`HazeDistance`). With no `HorizonSea` it does not, as
  before. Give `Haze` the same colour as `SkyHorizon` with it, so the
  ground and the sea fade into the one colour.

### The grid on water

The player's "Faint grid on the ground" setting draws a faint line along the
edges of the map's squares. In the plain look it is drawn on water too. A
skin whose water should show no edges at all can keep the line off it:

```ini
[Scene3d]
WaterGrid=Off
```

- `WaterGrid`, `On` or `Off`: whether the grid is drawn on a river and the
  sea. With no `WaterGrid` it is, as before. The miniature look never draws
  it on water. It changes nothing where the player has the grid off.

A skin can keep the line off what is built as well, so that a flat roof
is one even colour:

```ini
[Scene3d]
RoofGrid=Off
```

- `RoofGrid`, `On` or `Off`: whether the grid is drawn on the level tops of
  what is built: flat roofs, the tops of walls and parapets, and every other
  plain level top with no image on it (a kerb, a skin's building pieces, the
  dark face over squares nobody has seen). With no `RoofGrid` it is, as
  before. The ground and the water keep it (see `WaterGrid` for water).
  With `Grid=On` (below), so does what lies on the ground: a road's tarmac
  and its kerbs.

A skin can also turn the grid on, or off, for everyone who plays with it:

```ini
[Scene3d]
Grid=On
```

- `Grid`, `On`, `Off` or `Light`: whether the grid is drawn with this
  skin, whatever the player's "Faint grid on the ground" setting says. With no `Grid` the
  player's setting decides, as before. Photo mode with its markers hidden
  leaves the grid out either way. `On` also draws the line a little lighter
  than the ground where the ground is dark, so it shows on black tarmac and
  black grass, where the usual darker line cannot; on lighter ground it is
  the usual darker line. It is drawn as well on what lies on the ground in
  a forest (the shade under the crowns, and a tree model's own flat floor
  within a twentieth of a square of the ground), and, with `RoofGrid=Off`,
  on a road's tarmac and kerbs. `WaterGrid` and `RoofGrid` still keep it
  off water and built tops. `Light` leaves it to the player's setting, as
  with no `Grid`, and draws it as `On` does when the setting has it on: for
  a skin whose ground is black, where the usual line would not show.
  Scene3dShot draws the grid as the game does with the setting on: `--grid`
  draws it even where the skin says `Off`, and `--no-grid` leaves it out.

### Roads laid as the 2D tiles

A skin can lay its roads as the 2D view lays the road tiles:

```ini
[Scene3d]
RoadTile=On
```

- `RoadTile`, `On` or `Off`: with `On`, a road square is asphalt to every
  edge, with no grass verge and no centre line of the 3D view's own: the
  `road` image carries the line, so give one with no kerb rows in it. A
  corner, a junction or a square by itself wears the `road_solid` image,
  if the skin gives one. A raised kerb, `Kerb` coloured, one sixteenth of
  a square wide, runs along every side that is not more road, with a
  post at a corner the road turns round where the square across is not
  road. A paved field is drawn as before. With no `RoadTile`, or `Off`,
  roads are as before.

A skin can also give a bridge the 2D tile's rail of posts:

```ini
[Scene3d]
BridgePosts=On
```

- `BridgePosts`, `On` or `Off`: with `On`, along each side of a bridge
  square over water stand three posts where the 2D tile has them, at
  pixels 0 to 2, 6 to 9 and 13 to 15, three pixels deep from the edge.
  Each is `BridgeRail` coloured with a black middle. Between them the
  water shows in the two outer rows, and the deck is asphalt from the
  third row, with no kerb and no long rail. With no `BridgePosts`, or
  `Off`, bridges are as before.

A skin can also give a crater the 2D tile's square edge:

```ini
[Scene3d]
CraterTile=On
```

- `CraterTile`, `On` or `Off`: with `On`, a crater among land is a square
  pit. The land round it keeps its height right up to its square's edge,
  and the crater's side falls inside the crater's own square, within a
  little under a fifth of a square, to a flat bed. Craters side by side
  are one pit. A crater beside water, and one filling with water, is as
  before. With no `CraterTile`, or `Off`, a crater is a round dish whose
  side spreads onto the land round it.

A skin can also give water the 2D tiles' square edge and a bed of its own:

```ini
[Scene3d]
WaterTile=On
```

- `WaterTile`, `On` or `Off`: with `On`, land beside water keeps its
  height, colour and image right up to its square's edge. The bank falls
  inside the water's own square, within a little under a fifth of a
  square, as a crater's side does with `CraterTile`. The bed and bank of
  a water square are one colour: `RiverBed` under river, `SeaBed` under
  deep sea, blended where they meet. No land colour or image runs into the
  water. Deep sea lies deeper: its bed is 0.55 of a square below the
  water's surface, in place of 0.27. A skin's river pieces (above) stand
  on river squares.
  With no `WaterTile`, or `Off`, water is as before.

A skin can also give every shore the 2D tiles' square edge without the rest
of `WaterTile`:

```ini
[Scene3d]
ShoreTile=On
```

- `ShoreTile`, `On` or `Off`: with `On`, land beside water keeps its
  height right up to its square's edge, and the bank falls to the bed
  inside the water's own square, within a little under a fifth of a
  square, so a corner of land stays square. Where land lies on both sides
  of a water square's corner, the water's corner is rounded off as the 2D
  river tiles round it. A shore with a crater beside it, and the Miniature
  look's beaches, are as before. `WaterTile=On` gives the square shore
  too, with its own square bank foot in place of the rounded corners, so
  it does not need `ShoreTile`. With no `ShoreTile`, or `Off`, land and
  water blend into each other across the shore as before.

A skin's building pieces can also wear bricks that run on from one piece
to the next:

```ini
[Scene3d]
WallBricks=On
```

- `WallBricks`, `On` or `Off`: with `On`, a building piece's face whose
  vertices have their u at `512` or more is brick. The 3D view lays the
  piece's image on that face by where the face lies in the world, one
  square of the world to the whole image, so the pattern runs on across
  pieces and round corners however the game turned each piece. An upright
  face takes the image along it and down it; walking round a building
  with the wall on the right, the image runs on, so two faces meeting at
  a corner carry one pattern on round it. A slope that looks south takes
  the image laid flat from above, as the 2D tiles chequer only that
  slope. Any other face marked as brick takes the place its u and v give,
  its u less `512`. With no `WallBricks`, or `Off`, every face takes the
  place it gives, and as the image repeats, a marked face shows it at its
  u less 512: give it a place that reads well either way.

### The rim of a flat roof

Along each open side of a flat roof there is a strip: the 3D view's own
buildings stand a low parapet on it, and a skin's parapet pieces
(`build_parapet_side.glb` and the rest) stand in it, with the roof itself
lying inside. A skin whose pieces need a wider or narrower strip, such as a
bevel as wide as a classic building tile's, can change it:

```ini
[Scene3dBuildings]
RoofRim=0.12
```

- `RoofRim`, from `0.05` to `0.5`: how wide the strip is, as a share of a
  square. With no `RoofRim` it is `0.12`, as before. A skin's parapet pieces
  should draw their slope or wall across this same width, or the roof shows
  a gap or covers the piece. At ultra quality the miniature look's dirt along
  a parapet stays at the built-in width.

The 3D view's flat roofs change tone a little from one block of squares
to the next. A skin whose roofs should be one even colour, lighter or
darker only by the light, can turn that down:

```ini
[Scene3dBuildings]
RoofTones=0
```

- `RoofTones`, from `0` to `1`: how strong the tones are; `0` is one even
  colour. With no `RoofTones` it is `1`, as before.

A parapet piece is not told what lies beyond its own side, so at an outside
corner the two sides' slopes cross. A skin that wants a true hip there gives
`3d/build_parapet_hip_w.glb` and `3d/build_parapet_hip_e.glb`: the slope
along the north side, as `build_parapet_side.glb` is made, but hipped at its
west (or east) end. The 3D view uses one in place of `build_parapet_side.glb`
wherever the side at that end of the slope is open too. A skin without them
looks as before.

A skin may give `3d/build_shot_wall.glb`: a whole half building (shot
building), made over the square from (0, 0) to (1, 1). Where it is given,
the 3D view uses it for every half building, in a wall's line or not, in
place of `wall_breach`, `wreck_floor`, `wreck_wall`, `wreck_inside` and
`spill_strip`. It is never turned, so north in the model is always north on
the map, and an image laid over its top shows from above as the 2D tile
does. A skin without it looks as before.

With `WaterTile=On` (below) a skin may give a piece for each river tile
that has land in its edge: `3d/build_river_end1.glb` to `river_end4`,
`river_surround`, `river_side1`, `river_side2`, `river_oneside1` to
`river_oneside4` and `river_corn1` to `river_corn4`, named as the 2D tiles
are. Each is made over the square from (0, 0) to (1, 1), with its top at 0
where the land's height is; what lies below 0 is stretched down to the bed
under the water. It is never turned. The 3D view stands it on every river
square drawn with that tile, so the land shows where the 2D tile has it.

### Chimney smoke

At ultra quality some of the chimneys on the miniature look's pitched roofs
let out a thin drift of pale smoke, which rises slowly and is carried off the
way the clouds drift, gone within a square or two. A chimney smokes or not by
where it stands, so the same ones always do; by default a quarter of them.
Only the twelve smoking chimneys nearest the camera are drawn smoking at
once. Below ultra quality, and in the plain look, which builds no chimneys,
there is none. A skin may change two things:

```ini
[Scene3dBuildings]
ChimneySmoke=0.25

[Scene3dPalette]
FxSmokeChimney=#c4beb6
```

- `ChimneySmoke`, 0 to 1: the share of the chimneys that smoke. 0 turns the
  smoke off, and 1 makes every chimney smoke. How many roofs have a chimney at
  all is `Chimneys`, one pitched roof square in that many.
- `FxSmokeChimney`: the smoke's colour (see [The palette](#the-palette)). It
  is drawn faint whatever the colour, so it never hides a tank.

A skin that gives its own chimney, `3d/build_roof_chimney.glb` (a building
piece written by `Scene3dExport --pieces`), says where its smoke comes from
with a part whose name ends in `_smoke`, as in `stone_smoke`: the smoke rises
from the middle of that part's highest points. Make it the chimney pot, or a
small part inside the flue. A chimney with no `_smoke` part smokes from the
middle of its own highest points, which is the top of the flue for a plain
stack. A piece that stands where a chimney would but is not one, such as a
spire or an aerial, should set `ChimneySmoke=0`.

### Small things that happen in the world

The 3D view adds a few small things of its own when it sees the map change
or a tank move. None of them changes the game, and each is made only from
what the player is already shown. A skin may turn each off in `[Scene3d]`
with `On` or `Off`, and recolour it in `[Scene3dPalette]`:

```ini
[Scene3d]
CraterSmoke=Off
BoatSplash=Off
RoadSettle=Off
BuildWork=Off
PillPickUp=Off
RevealSpeed=5

[Scene3dPalette]
FxCraterSmoke=#bab2a6
FxRoadFresh=#1c1c20
```

- `CraterSmoke`, with `FxCraterSmoke`: when a square in sight becomes a
  crater it kicks up a little earth and dust (`FxBitsEarth`, `FxDust`) and
  then smokes thinly for about five seconds, fading. Craters that join side
  to side smoke as one, from the middle of the fresh ones, and no more than
  six places smoke at once. Medium quality and up; with a tank or the
  builder beside it the smoke is thinner still.
- `BoatSplash`: a tank seen to take a moored boat pushes off with rings
  and a little spray, and a boat it leaves on the water rocks with gentler
  rings. Each is made only when the tank's boat and the square are both
  seen to change. A tank with no boat that vanishes while standing in deep
  sea goes down where it was, with spray and rings, and no blast. The spray
  is `FxWake`. Medium quality and up; the sets of rings at high and ultra.
- `RoadSettle`, with `FxRoadFresh`: a square the builder is seen to turn
  into road is dark at first, as new surface is, and settles into the
  road's own colour in three and a half seconds while grit (`FxGrit`) rolls
  off its edges. Nothing shows before the square changes. Medium quality
  and up, six squares at once at most. A wall and a pillbox have their
  boarding, which this leaves as it was.
- `BuildWork`: the builder's work as he does it. A wall or a pillbox he
  puts down is boarded round while it goes up, building throws up dust or
  ripples, a new road settles (as `RoadSettle`), and the trees of a forest
  square that is cut down fall and shed leaves. `Off` shows what he builds
  or cuts as it now is the moment the square changes, with none of this.
  It also stops the fall of trees shot down. The game is the same either
  way.
- `PillPickUp`: a dead pillbox a tank picks up shrinks away towards the
  tank. `Off` has it gone the moment it is picked up.
- `BaseRise`, the other way round, is `Off` unless a skin turns it `On`:
  a tank on a base then rides up on the base model's top, tilting over its
  steps as it does on the pieces lying on rubble. It only changes how the
  tank is drawn: it drives as fast as ever. Painted ground only.
- `RevealSpeed`, from `0.25` to `10`: how many times as fast ground coming
  into sight brightens and ground going out of it dims, and how fast the
  light runs out across newly seen ground. `1` is the built-in: 0.7 seconds
  in, 0.6 seconds out and 10 squares a second.

### The palette

`[Scene3dPalette]` names colours and numbers of the 3D view's palette, one
entry each, and leaves the rest built in: `Grass=#5f6a3a`. The Miniature
skin's `skin.ini` lists every entry with its built-in value, which is the
place to start. Most are the miniature look's ground, buildings, trees and
water; these are drawn in both looks, at every quality:

- **Effects.** Explosions, flashes, fire and sparks (`FxFlash`, `FxFire`,
  `FxEmber`, `FxSmoke`, `FxSoot`, `FxDebris`, `FxRing`, `FxMuzzleHot`,
  `FxMuzzleWarm`, `FxFlame`, `FxFlameCore`, `FxFlameTip`, `FxSparkHot`,
  `FxSparkWarm`, and at ultra quality `FxHeat0` to `FxHeat5`, the run from
  dull red to white that fire cools along, `FxBlast...`, `FxFlash...` and
  `FxFire...`); smoke (`FxSmokeHang`, `FxSmokePill`, `FxSmokePillDead`,
  `FxSmokeHurtPale`, `FxSmokeHurtGrey`, `FxSmokeHurtBlack`, `FxBlastSmoke`,
  `FxBlastSoot`, `FxGunSmoke`, `FxBurnSmoke`, `FxExhaust`, `FxBillowPale`,
  `FxStreamer`, the chimneys' `FxSmokeChimney`, a fresh crater's
  `FxCraterSmoke`, and at ultra quality the
  puff out of a pillbox's slit as it fires, `FxPillGunSmoke`); dust and what is thrown (`FxDust`, `FxMud`, `FxGrit`,
  `FxDustRoad`, `FxDustEarth`, `FxDustFloor`, `FxBits...`, `FxLeafGreen`,
  `FxLeafAutumn`, `FxChar`); a builder's parachute falling in round him as
  he lands (`FxChuteCloth`, `FxChuteStripe`, its cloth and the stripes
  between, which a skin whose `builder_chute.glb` is of other colours names
  to match it); water (`FxWake`, `FxWakeFoam`, `FxSpray`,
  `FxSplashFoam`, `FxSplashSpray`, `FxSplashMist`, `FxRipple`,
  `FxRippleTrough`); and the marks left on the ground (`TrackGrass`,
  `TrackSwamp`, `TrackRubble`, `Tread`, `TreadFloor`, `TreadGrit`,
  `TreadWet`, `Scorch`, `ScorchRich`). At High and Ultra quality a tank's
  track marks last by the ground they are on, minutes on grass, swamp,
  rubble and a crater's earth, and a tank on a road leaves a streak of dust
  that is gone in a few seconds. Below Ultra the marks on grass are
  `TrackGrass`, in swamp `TrackSwamp`, and on rubble and in a crater
  `TrackRubble`; at Ultra the prints are `Tread`, `TreadFloor` under trees,
  `TreadWet` in swamp and `TreadGrit` on rubble and in a crater. The dust on
  a road is `TreadGrit` at both. A skin changes how the marks look by
  naming those colours; how long they last and how many are kept is the
  game's own.
  At High and Ultra quality an explosion and a gun's flash light the ground,
  the walls and whatever stands round them for as long as they show, and at
  Ultra a fire and a hot shell do too. The light is the game's own warm
  colour and nothing in a skin changes it.
- **The plain look's small things and bits.** Tufts, reeds, stones and
  flowers (`PlainTuftLow`, `PlainTuftTip`, `PlainReedLow`, `PlainReedTip`,
  `PlainStone`, `PlainPetalWhite`, `PlainPetalYellow`, `PlainPetalMauve`),
  what stands on roofs (`PlainVent`, `PlainSkylight`, `PlainPanel`), a
  forest's floor (`PlainFloor`), broken blocks on rubble (`PlainBlockBrick`,
  `PlainBlockStone`, `PlainBlockDark`) and the pale lip of a cliff
  (`CliffLip`). Each goes with the plain look's colour of what it stands on,
  which `[Scene3d]` sets (`Grass`, `Swamp`, `Rock`, `Wall`).
- **Shores.** White water round a rock (`RockFoam`) and the rocks along a
  shore (`ShoreRock`, `ShoreRockCool`).

### Trying a 3D skin

**Pick it.** Choose the skin in Settings, either in the **Skin** list at the
top of the **3D Renderer** tab or on the **Skin** tab. Its 3D
parts are used from the next picture the 3D view draws. After you change a
file, pick another skin and then yours again to have it read again: picking
the skin that is already chosen does nothing.

**Try it without picking it.** Set the environment variable
`WINBOLO_DEBUG_SKIN3D` to a skin folder, or to a `.wsf` or `.zip`, and start
the game from there. Its 3D models, ground and sky images and `[Scene3d]` section are
used in place of the chosen skin's in every 3D view: the game's, the menu's
background game's, the Log Viewer's and the map editor's. The 2D art and
sounds stay the chosen skin's. It does not have to be in the skins folder. For
example, on Linux or macOS:

```
WINBOLO_DEBUG_SKIN3D=/home/me/mytheme ./WinBolo
```

and on Windows, in a command prompt:

```
set WINBOLO_DEBUG_SKIN3D=C:\skins\mytheme
WinBolo.exe
```

The folder is read the first time a 3D view draws and kept: after changing a
file, quit and start again. A name that does not open as a skin leaves the
built-in models and colours, and the log says so.

### When a file is refused

A model file the game cannot use is not drawn; the built-in model is drawn in
its place. The same goes for a ground image, whose surface keeps its built-in
look. Each time a skin is read, the log says what was used and what was not,
one line for each file:

```
3D view (game): skin model 3d/tank.glb used
3D view (game): skin model 3d/pill_03.glb refused: it stands taller than the built-in model allows
3D view (game): skin ground image 3d/ground_road.png refused: the image is not square; that surface keeps the built-in look
3D view (game): 9 keys from the skin's [Scene3d]
```

The game writes its log to `winbolo.log`, in the same preferences folder as
the `skins` folder; the Log Viewer writes `logviewer.log`. Besides lines for
files that were refused, the log remarks on a file that was used but changed
as it was read (a tree made solid, a ground image scaled to the others'
size), and on an image that is not drawn (the boat's image on a tank on a
boat put together from `tank.glb` and `boat.glb`).

Reasons a model is refused: it does not read as a glTF binary file, it is over
one of the limits in
[Starting from the game's own models](#starting-from-the-games-own-models) or
[Textures](#textures), its image does not read, or it is not the right size
(see [The size rule](#the-size-rule)). A refused tree file leaves every
tree built in, and a refused explosion stage every stage; a refused
`pill_00.glb` leaves every pillbox stage built in.

### What a 3D skin cannot change

- The other effects: dust, exhaust and smoke puffs, fire, splashes, rings on
  water, wakes, sparks, flying bits of wall and tree, the scaffolding round a
  building going up and the beam of light over a base. Only their colours
  (see [The palette](#the-palette)) and where some of them come from (see
  [Where things go on your models](#where-things-go-on-your-models)).
- The aerial's own look: a skin can move it or leave it off.
- The shape of the ground and of buildings, walls, bridges and water: only
  their colours and images.
- The sky's and the clouds' shapes, which way the marks in the sky stand
  (the sun always due north, the moon due south), the light's direction, the
  markers drawn on the ground (the gunsight, the square under the cursor) and
  the names over tanks.
- The colours the game gives each side.
- Ground cover taller than 0.30 squares, or so thick it would hide a tank:
  see [Ground cover](#ground-cover).
- How anything moves or plays. A skin is how things look.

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
Publishing again then offers **Update the item this skin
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

- Fonts, menu and dialog colours, and the lobby and settings interface. The
  colour of the classic window's numbers and newswire text is the skin's (see
  [The window palette](#the-window-palette)); the fonts are not.
- The builder's indicator at the top right of the classic window: its white
  ring and arrow, and the orange disc while he is dead.
- The frames the touch layout and the full screen map draw round their
  panels.
- The map overview's own layers — its fog, grid and labels.
- Anything about how the game plays. A skin is artwork and sound only.
- In the 3D view, the effects and shapes listed under
  [What a 3D skin cannot change](#what-a-3d-skin-cannot-change).

## Troubleshooting

Skins are loaded when you pick one and when the game starts. If something looks
wrong, the log records what was used. It is at `winbolo.log` in the same
preferences folder as the `skins` directory. For the 3D view's files, see
[When a file is refused](#when-a-file-is-refused).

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
