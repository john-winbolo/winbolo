# Making a 3D skin for WinBolo

The 3D view draws the map as a world you can look round: models for the tanks,
pillboxes, bases and trees, ground with hills and water, and a sky. A 3D skin
changes how that world looks. You can change one colour or replace nearly
everything; whatever you leave out keeps its built-in look.

This guide is about the 3D view only. For where skins live, 2D sprites, sounds,
packaging and publishing, see [Making a WinBolo skin](SKINS.md). One skin can
hold 2D art, 3D files or both.

**Contents**

- [How a 3D skin works](#how-a-3d-skin-works)
- [The smallest 3D skin](#the-smallest-3d-skin)
- [Starting from the game's own models](#starting-from-the-games-own-models)
- [Models](#models): files, size, part names, team colour, textures, effects,
  birds
- [Trees](#trees)
- [Building pieces](#building-pieces)
- [Ground images](#ground-images)
- [Ground cover](#ground-cover)
- [The world's settings](#the-worlds-settings): look, colours, water, sky, grid,
  [fog of war](#fog-of-war-how-fast-ground-lights-up-and-dims),
  [blur and the tilt-shift look](#blur-and-the-tilt-shift-look)
- [The palette](#the-palette)
- [Trying and checking a 3D skin](#trying-and-checking-a-3d-skin)
- [What a 3D skin cannot change](#what-a-3d-skin-cannot-change)
- [Key index](#key-index): every key, its range and what happens without it

## How a 3D skin works

A 3D skin is an ordinary skin folder with two more things in it: a folder named
`3d` for models and images, and some sections in `skin.ini` for colours and
settings. Each is optional. A skin with only settings works, and so does a
skin with only one model.

### What you can change

| What | With | Where to read |
| --- | --- | --- |
| The tank, boat, builder, pillboxes, base, mine, wreck, shell, explosion and birds | Model files in `3d/` | [Models](#models) |
| Trees | Model files in `3d/` | [Trees](#trees) |
| Buildings, walls, wrecks, rubble, river banks | Model files in `3d/` named `build_...`, and `[Scene3dBuildings]` | [Building pieces](#building-pieces) |
| Grass tufts, reeds, flowers, stones and other small things | Model files in `3d/` named `cover_...`, and `[Scene3dCover]` | [Ground cover](#ground-cover) |
| The pattern on grass, roads, walls, bridges and so on | Images in `3d/` named `ground_...` | [Ground images](#ground-images) |
| The sun and the moon | `3d/sky_north.png`, `3d/sky_south.png`, and `[Scene3d]` | [The sky](#the-sky) |
| The colours of the sky, light, haze, water, ground and buildings | `[Scene3d]` | [Colours](#colours) |
| The colours of smoke, fire, dust and splashes, and of the whole miniature look | `[Scene3dPalette]` | [The palette](#the-palette) |
| Where the light comes from, how deep water is, how roads and shores are laid, where the gun's flash appears, and more | `[Scene3d]` | [The world's settings](#the-worlds-settings) |

### The 3d folder

All of a skin's 3D files go directly in a folder named `3d` inside the skin,
beside `skin.ini`:

```
skins/mytheme/
    skin.ini              colours and settings
    3d/
        tank.glb          models
        boat.glb
        tree_0.glb        trees
        tree_0_far.glb
        build_wall_post.glb   building pieces
        cover_stone.glb   ground cover
        ground_grass.png  ground images
        ground_road.jpg
        sky_north.png     the marks in the sky
```

- Only files directly in `3d/` are read. A folder inside it, and anything in
  that folder, is ignored, so you can keep your working files there.
- File names in it are matched without regard to case. Name the folder
  itself `3d`, in lower case: in a skin folder on Linux, a folder named `3D`
  is not found.
- In a `.wsf` or `.zip` the folder is `3d/` inside the archive, as `sounds/`
  is. Zipping the whole skin folder keeps it.
- Every file is optional.

### The sections of skin.ini

| Section | What it sets |
| --- | --- |
| `[Scene3d]` | The world: which look, colours, light, sky, water, where things go on your models, and switches. |
| `[Scene3dPalette]` | The palette: effects colours in both looks, and every colour of the miniature look. |
| `[Scene3dBuildings]` | How buildings are laid out, and some of their details. |
| `[Scene3dCover]` | How much ground cover grows, how big, and where. |

Every key is optional and stands on its own: name three and you get those
three with the built-in rest. **Name only the keys you change.**

- **Key names and words** are matched without regard to case.
- **A colour** is `#rrggbb`, `rrggbb` or `0xrrggbb`, exactly six hex digits.
- **A number** is digits with an optional sign and point, such as `0.75` or
  `-0.2`. In every section but `[Scene3dPalette]`, a number outside the key's
  range is held to the nearest end of it.
- **A switch** is `On` or `Off`. Three keys take `1` or `0` instead:
  `TankAerial`, `TankExhaust`, and `PieceWeathering`, which takes either.
- **Comments** go on a line of their own, starting with `;`. Do not put
  one after a value: `Shadow=0.5 ; softer` does not read, and the key is
  ignored.
- **A value that does not read**, or an empty one, leaves that key as if you had
  not written it. The game says nothing about it, so check your spelling, or
  run [SkinCheck](#checking-with-skincheck), which does say.
- **A key written twice** in a section takes the last value that reads.

### When a file is missing or refused

- **Missing.** The built-in is drawn. A skin that gives only a tank has the
  game's own everything else. **Gulls and ducks are the one exception**: as soon
  as a skin has anything in `3d/`, or any 3D setting that changes the look, it
  has only the gulls and ducks it gives files for. See
  [Gulls and ducks](#gulls-and-ducks) for how to keep the game's own.
- **Refused.** A file that does not read, is too big or has too many triangles
  is not used. The built-in is drawn in its place, and the game's log names the
  file and says why. See [When a file is refused](#when-a-file-is-refused).
- **A few files work as a set**: the stages of the explosion, the two ducks,
  and `pill_00.glb` for all the pillbox stages. Each section below says so.

### The two built-in looks

`Look` in `[Scene3d]` picks what your skin starts from:

- **`Plain`**, the one you get with no `Look`: simple shapes in clear colours,
  flat-roofed buildings, round trees. The ground and buildings take the
  [colours](#colours) in `[Scene3d]`. The first key that changes anything
  turns off its clear, dark deep sea: see
  [the built-in deep sea](#the-built-in-deep-sea).
- **`Miniature`**: a painted tabletop model, with brick houses under pitched
  roofs, firs, beaches, marshes and thick ground cover. The ground and buildings
  take their colours from [the palette](#the-palette) in `[Scene3dPalette]`.

Models, trees, building pieces, ground cover and ground images can be used with
either.

### Quality levels

The player picks a quality in Settings, on the **3D Renderer** tab. The quality
never swaps your skin for another look. It only decides how much of it is drawn:

| Quality | What a skin maker should know |
| --- | --- |
| Low | No ground cover, no clouds in the sky, no glow round bright things, no blur. Fewer puffs of smoke and dust. Whole trees are drawn out to 8 squares, and their far crowns past that. |
| Medium | Adds post-processing (glow, clouds, darkened creases and the blur at the top and bottom of the picture), ground cover out to 11 squares, and the smaller events: crater smoke, boat splashes, a new road settling. Whole trees to 12 squares. |
| High | Adds birds, gulls, ducks, swamp bubbles and marsh reeds, light on the ground from explosions and guns, the wet band along shores, and a dead base's lowered flag. Ground cover to 16 squares and whole trees to 18. |
| Ultra | Adds the rich lighting (normal and finish maps, water that reflects the sky), the full effects (chimney smoke, flags that come down and go up, printed track marks, craters filling with water), boats that ride the swell, and the [focus blurs](#blur-and-the-tilt-shift-look) by distance. |
| Custom | The player sets each of these under **Quality details**. |

Where this guide says something is drawn "at Ultra" or "at High and up", a
player on Custom also gets it when they turn that detail on. Look at your skin
at Low and at Ultra before you share it.

### Skins to learn from

These come with the game on Windows, macOS and Linux, in `data/skins` beside the
program (inside the application on macOS). Open them and look at their
`skin.ini` and their files:

| Skin | What it has | Worth looking at for |
| --- | --- | --- |
| Miniature | 2D + 3D | `Look=Miniature`, a `skin.ini` with nearly the whole palette and the building rules written out, and the game's own building pieces, cover and trees as files |
| Classic 3D | 3D | Building pieces, ground images and the keys that lay roads, shores and craters as square tiles |
| Alien | 2D + 3D | A world with its own buildings, cover, trees, sky, birds and sprites |
| Classic Greyscale | 2D | 2D sprites only: see [Making a WinBolo skin](SKINS.md) |
| Clean | 2D | 2D sprites only, drawn as the built-in 3D look seen from above |

The web client has only Miniature and Classic Greyscale, and the Android and
iOS versions come with no skins.

Some skins are written by programs rather than by hand. Those programs are in
`tools/skin-gen` in the game's source code; see
[its README](../tools/skin-gen/README.md).

## The smallest 3D skin

Two steps, each of which you can see in the game.

**Step 1: an evening sky.** Make a folder `dusk` in your
[skins folder](SKINS.md#where-skins-live) with one file in it, `skin.ini`:

```ini
[Skin]
Name=Dusk
Author=Your Name
Notes=The same world at sunset.

[Scene3d]
; a warm haze, with a dark blue sky over it
Haze=#c98a6a
SkyTop=#2a2f55
; a dim orange sun, and a cool light from the sky
Sun=#b07a58
SkyLight=#6a6a80
; the light comes from the west, low down, so shadows are long
SunBearing=270
SunHeight=15
; and the sun in the sky stands in the west too
SkyMarkBearing=270
```

Pick **Dusk** in Settings, on the **Skin** tab, and start a game in the 3D
view. The sky is orange at the horizon and dark overhead, the sun stands low in
the west, and every tank and wall throws a long shadow to the east. The deep sea
is less clear than without the skin: add `WaterOpacity=0.75` and
`WaterAbsorption=4` to keep [the built-in one](#the-built-in-deep-sea).

**Step 2: a model.** Run `Scene3dExport` (see the next section) to get the
game's own models as files. Make a folder `3d` inside `dusk`, copy `tank.glb`
into it, change it in a 3D modelling program, and save it under the same name.
Copy `gull.glb`, `duck.glb` and `duck_sitting.glb` as well, or your skin has no
gulls and ducks:

```
skins/dusk/
    skin.ini
    3d/
        tank.glb
        gull.glb
        duck.glb
        duck_sitting.glb
```

Pick another skin and then Dusk again to have it read afresh. If your tank does
not appear, the log says why: see
[When a file is refused](#when-a-file-is-refused).

## Starting from the game's own models

The quickest start is to change the game's own models. A program called
`Scene3dExport` writes them as files under the names a skin uses. It is not part
of the game's download at present: build it from the game's source code with

```
cmake --build <build folder> --target Scene3dExport
```

| Command | What it writes |
| --- | --- |
| `Scene3dExport mytheme` | Every model a skin can replace, 50 files: `mytheme/3d/tank.glb`, `mytheme/3d/boat.glb` and the rest, with the plain look's four round trees. |
| `Scene3dExport --full mytheme` | The same, and the fuller models the miniature look is drawn with (tank, tank on a boat, boat, wreck, builder, pillboxes, base, mine and shell) in `mytheme/3d-full`. Copy the ones you want into `3d`. |
| `Scene3dExport --pieces mytheme` | The miniature look's building pieces (`build_*.glb`), ground cover (`cover_*.glb`) and ten trees (`tree_0.glb` to `tree_9.glb` with their far crowns) in `mytheme/3d`, and the plain look's round trees in `mytheme/3d-plain-trees`. |
| `Scene3dExport --all mytheme` | The same as the first, and every model that is not a skin's to replace (puffs, flames, scaffolding and so on) in `mytheme/3d-all`, to look at only. |

The models with a team colour are written in the 3D view's red, with their team
parts named, so a model you change still takes every side's colour (see
[Team colour](#team-colour)).

Model files are glTF binary files (`.glb`). Open one in a 3D modelling program
that reads and writes glTF binary, change it, and write it back out as glTF
binary under the same name.

### What to keep when you change a model

- **The units, the up direction and the facing.** One unit is one map
  square. Up is up (glTF's +y). A model faces north, which is glTF's -z, and
  east is +x. Everything stands on the ground at y = 0 with its middle at the
  origin, except the shell, the explosion, the bird, the gull and the flying
  duck, which are centred on the origin because they are drawn in the air. A
  tank on a boat, an empty boat and the duck sitting on the water have y = 0
  at the waterline. [Building pieces](#building-pieces) are the one other
  exception: their origin is the corner of a square.
- **The size.** See [The size rule](#the-size-rule).
- **The part names.** Each part's material name says what the part does: a
  track, the gun, a team-coloured hull. Keep the names the exported file has,
  and use them for parts you add. See [Part names](#part-names).

### What the game reads

The reader is made to take files written by Blender's glTF exporter as well as
its own. It takes:

- parts placed by nested objects, each moved, turned and scaled, including
  a mirror (the faces are turned back to face out);
- faces that share their corners, and faces that do not;
- vertex colours as numbers of any of the usual kinds, with or without
  alpha, or none at all (white);
- a material's base colour, which multiplies the vertex colour;
- material names with a number added at the end, such as `team.001`, and in
  any case;
- normals, or none (the faces' own are worked out);
- one image packed inside the file (see [Textures](#textures)), with a normal
  map and a finish map beside it (see
  [Normal maps and finish maps](#normal-maps-and-finish-maps)).

**It refuses** a file over 10 MB; a `.gltf` with separate files, or a `.glb`
whose data or image is in another file; anything but triangles; more than
65,536 vertices or 65,536 triangles; more than 256 parts drawn, 256 objects,
16 levels of nesting or 256 materials; any point more than 64 squares from
the origin; a file that draws nothing; and an extension the file says it
needs other than unlit materials (`KHR_materials_unlit`) and texture
transforms (`KHR_texture_transform`). Cameras, skeletons and morph targets in
the file are ignored.

## Models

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
| `base.glb` | A base. The built-in one has a low kerb round its square, posts at its corners, a flag, and a square pad in the owner's colour with a square pale middle. | The square pad is how a base is told from a round pillbox of the same colour from straight above: keep yours as easy to tell. |
| `mine.glb` | A mine. | |
| `wreck.glb` | What is left of a tank. | |
| `shell.glb` | A shell in flight, with its glow and its trail. | See [The shell and the explosion](#the-shell-and-the-explosion). |
| `explosion_0.glb` to `explosion_7.glb` | The explosion, first flash (0) to last smoke (7). | Taken or refused together: see [The shell and the explosion](#the-shell-and-the-explosion). |
| `bird.glb` | A bird, one of the flock that flies up out of a forest. | One model with its wings level: the game beats the wings. See [The bird](#the-bird). |
| `gull.glb` | A gull wheeling over the sea. | As `bird.glb`. Without it your skin has no gulls. See [Gulls and ducks](#gulls-and-ducks). |
| `duck.glb`, `duck_sitting.glb` | A duck flying, and a duck sitting on a river. | Taken or refused together: without both your skin has no ducks. See [Gulls and ducks](#gulls-and-ducks). |
| `tree_0.glb` to `tree_9.glb`, `tree_0_far.glb` to `tree_9_far.glb` | Up to ten kinds of tree, each whole and as its far crown. | Each kind stands on its own: see [Trees](#trees). |
| `build_<name>.glb` | A part of a building, a wall, a wreck or rubble. | Held to a size rule of their own: see [Building pieces](#building-pieces). |
| `cover_<kind>.glb` | Something small on the ground. | See [Ground cover](#ground-cover). |

A file the game cannot use is not drawn: the built-in model is drawn in its
place, and the log says which file and why (see
[When a file is refused](#when-a-file-is-refused)).

### The size rule

A model must be about the size of the built-in it replaces, so that it lines
up with the game's squares and does not hide what is beside it:

- It must lie within the built-in's box made larger by a quarter of the box's
  size each way (and by at least 0.02 of a square), so it may go below the
  ground only as far as that allows.
- It must be at least half the built-in's size along each of width, height
  and length. A base is the exception: it may be as low as you like.
- A `facing` part is measured as it turns: as wide and as deep as it reaches
  from the model's middle.
- The shell and each stage of the explosion are looser: see
  [The shell and the explosion](#the-shell-and-the-explosion). So are the bird,
  the gull and the ducks: see [The bird](#the-bird) and
  [Gulls and ducks](#gulls-and-ducks).
- Trees are measured against the bigger of two built-in trees: see
  [Trees](#trees). Building pieces and ground cover have limits of their own:
  see [How a piece is made](#how-a-piece-is-made) and
  [Ground cover](#ground-cover).

`Scene3dExport` writes the built-in models for you to measure against, and
[SkinCheck](#checking-with-skincheck) prints the size of each of your models
beside the built-in's. The built-in tank is 0.632 of a square wide, 0.4 tall,
and reaches 0.56 ahead of its middle (the gun) and 0.4 behind it; so a tank may
be up to 0.5 tall and reach 0.8 ahead and 0.64 behind. A tank on a boat put
together from `tank.glb` and `boat.glb` is held to the rule of the built-in tank
on its boat.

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

A tank's `gun` parts are raised together to point over the ground ahead of the
muzzle: a tank down in a crater or at the foot of a slope points its gun over
the rim. They turn about the back end of the gun parts, at the middle of their
height: put the back of the barrel where it meets the turret or the mantlet,
which may be inside it. They are never lowered below the line of the hull, and
raised at most 0.3 radians (about 17 degrees) from it, easing there over about a
tenth of a second. The flash as it fires and the shell's first moments are drawn
at the tip of the raised barrel, from `TankMuzzleHeight` and `TankMuzzleAhead`
(see [Where things go on your models](#where-things-go-on-your-models)), and the
shell eases onto its usual height a square past it.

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
- **No turret.** A model with neither faces the way the tank aims, with the
  setting on or off.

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
  than 3 MB and no more than 1024 pixels each way. A JPEG may have no more
  than 32 scans: an ordinary JPEG has one and a progressive one about ten,
  but each scan is decoded over the whole picture, so a file of thousands
  would take minutes. A second, different image in the same file is refused.
- It repeats: texture coordinates past 0 to 1 wrap round it.
- Only the first set of texture coordinates is read. A texture's offset,
  turn and scale (`KHR_texture_transform`) are applied.
- Keep images small: a tank covers a few hundred pixels of the screen at the
  closest the camera comes, so 256 or 512 pixels is plenty. All of a skin's
  model files, their images and maps and the models read from them share
  128 MB of the game's memory, and past that the game lets go of what it used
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

`BLEND` and `MASK` work on parts that do not move: they are ignored on a track,
a flag, a gun, white water, leaves and a bird's wings. Trees are always drawn
solid, whatever the file says, so a forest never shows what is in it.

**Textured tracks.** A track's links run round the loop of its side view, 12
links to a square. On a textured track the game slides the image along to
match: it measures, from the track's own triangles, how far the texture
coordinates move for each square round the loop, and moves the image by that
much as the links run. So lay the track's image along the loop at an even
rate, the same distance of image for each length of track all the way round.
A few faces where the loop joins up may break the rate; most of the track
must keep it.

### Normal maps and finish maps

Beside its image a model file may carry two more, which the game uses at
**Ultra** only (or on Custom with Lighting on). At every other quality the model
is drawn as if they were not there.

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

- Both must be packed inside the `.glb`, PNG or JPEG, no more than 3 MB each
  (a JPEG of no more than 32 scans, as the image), and **exactly the size of the image**, which must be there too: they are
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

When something bursts in a forest, a flock of birds may fly up out of it: four
to six birds, climbing away, wings beating seven times a second, and fading out
after three and a half seconds. It happens at High and up. `bird.glb` is every
bird of every flock. It is the forest's bird alone: the gulls and ducks about
the water are files of their own (see [Gulls and ducks](#gulls-and-ducks)), and
`bird.glb` does not stand in for them.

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

**A skin's 3D view has gulls and ducks only if the skin gives their models. A
skin that has anything in its `3d` folder, or any setting that changes the 3D
view's look, and gives no `gull.glb` has no gulls; one that does not give both
`duck.glb` and `duck_sitting.glb` has no ducks.** With no skin, and with a skin
of 2D art alone (no `3d` folder and no `[Scene3d]`, `[Scene3dPalette]`,
`[Scene3dBuildings]` or `[Scene3dCover]` keys, so its 3D view is the game's
own), the game's own gulls and ducks are drawn. To start from the game's own,
run `Scene3dExport` (see
[Starting from the game's own models](#starting-from-the-games-own-models)): it
writes `gull.glb`, `duck.glb` and `duck_sitting.glb` with the rest, which used
as they are look exactly as the built-in ones, and you can change their shapes
and colours from there.

At High and up a pair of gulls, now and then three, wheel high over open sea off
a coast, gliding with a flap now and then; and two to four ducks glide down onto
a calm stretch of river, sit there bobbing and turning slowly, and fly off when
a shell bursts or a tank comes near. The "birds" setting turns them off with the
forest's birds. Where, when and how many is the game's own; a skin decides only
what they look like.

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
  [Textures](#textures)). The palette's `FxGull` and `FxDuck` entries do not
  colour them. Name their parts `plain`, `unlit`, `glow`, `wing` or `wing_glow`;
  a part named `team` is drawn in the colour of no side, the 3D view's red, so
  leave it out, and the other kinds (`track`, `gun`, `flag` and the rest) have
  nothing to do on a bird.
- **Size.** Each is held to the bird's looser rule (see [The bird](#the-bird))
  against the game's own gull, flying duck or sitting duck. The built-in gull is
  0.40 of a square from wing tip to wing tip and the flying duck 0.22; a gull or
  a flying duck must lie within the box its built-in fills over its whole wing
  beat made larger by half its size each way, and be at least a quarter of its
  size, wings level, along each axis. The sitting duck does not beat, so it is
  held to its own box: within the built-in's box made larger by half each way,
  and at least a quarter of it. If a file is too big or too small the log says
  which way.
- **Triangles.** Up to six gulls and eight ducks are drawn at once. Keep each
  to a few hundred triangles; the built-in gull has 28, the flying duck 34
  and the sitting duck 40.

## Trees

A forest is drawn from up to ten kinds of tree. For each kind you give two
files: `tree_<n>.glb` (`n` from 0 to 9), the whole tree, drawn close to, and
`tree_<n>_far.glb`, its crown alone, which is drawn instead from further off
and casts the tree's shadow at every distance. The game makes two more forms
from the far crown itself: the crown on a plain trunk, for a forest's outer
row, and its top half, for a forest's middle.

- Each kind stands on its own. A forest picks among four kinds, or as many
  as your highest: with `tree_6.glb`, among seven. Every kind you leave out,
  or whose whole tree is refused, is the built-in one: the plain look's
  round tree, or in the miniature look (and with `Trees=Firs`) its fir or
  broadleaf. So a skin may give two trees and have the rest built in.
- A far crown that is missing or refused is made from the whole tree, where that
  has no more than 64 triangles, and is the built-in far crown of its kind
  otherwise. A far crown with no whole tree beside it is refused, and its kind
  is built in.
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
  broadleaves as `mytheme/3d/tree_0.glb` to `tree_9.glb` with their far crowns,
  named for the palette's colours and with each vertex's sway, to start from;
  the Miniature skin carries them. It also writes the plain look's four round
  trees into `mytheme/3d-plain-trees`.

### Which trees stand where

Two keys in `[Scene3d]` decide how forests are planted:

```ini
[Scene3d]
Trees=Firs
TreePlanting=Single
```

- `Trees`, `Plain` or `Firs`: which built-in tree stands for each kind of tree
  your skin does not give: the plain look's round trees, or the miniature look's
  firs, with the wood lying under them where you give none. Each look has its
  own without it.
- `TreePlanting`, `Mixed`, `Single` or `Tile`. `Mixed`, the one with no
  `TreePlanting`, stands two or three trees on a forest square, each put, sized,
  turned and picked among your kinds a little differently, and the middle of a
  big forest as crowns over shade. `Single` stands one tree, your first kind
  (`tree_0`), in the middle of every forest square, facing north at its own
  size, and the whole tree everywhere. A tree may reach the edges of its square.
  `Tile` is `Single`, but each square's tree is the kind its 2D forest tile
  picks from the squares round it: `tree_0` for the plain forest tile, and
  `tree_1` to `tree_9` for the edge tiles in this order: `forest_single`,
  `forest_br`, `forest_bl`, `forest_al`, `forest_ar`, `forest_above`,
  `forest_below`, `forest_left` and `forest_right` (the names of the
  [2D terrain sprites](SKINS.md#terrain)). A kind your skin does not give is
  `tree_0`, and a falling tree is `tree_0`.

## Building pieces

A building piece is a model for one part of a building, a wall, a wreck or a
heap of rubble. The game puts them together square by square, so a handful of
pieces draws every town on every map. Any piece you leave out is built by the
game, so a skin may give its roofs alone. Pieces are drawn in either look.

`Scene3dExport --pieces mytheme` writes the miniature look's own pieces to start
from.

### Which pieces there are

Each is a file `3d/build_<name>.glb`.

| Name | What it is | Colour class |
| --- | --- | --- |
| `facade_bay` | A side of a building over open ground, with no door. The plain look uses it for every side, as it has no doors. | wall |
| `facade_door` | A side of a building with a door. | wall |
| `corner_outer` | The corner of a building where both sides are open. The game has none of its own in the plain look. | wall |
| `corner_inner` | The corner where both sides join on to more building but the square across the corner is not building. The game has none of its own. | wall |
| `roof_flat_mid` | A flat roof's surface over the square. | roof |
| `parapet_side` | A parapet along one side of a flat roof. | stone |
| `parapet_corner` | A parapet's corner. | stone |
| `parapet_hip_w`, `parapet_hip_e` | `parapet_side` where the side at its west (or east) end is open too, so that a slope can be hipped at that outside corner. `parapet_side` is used where you give none. | stone |
| `roof_prop` | What stands on a flat roof square that has something on it: a vent, a water tank, a skylight. | roof |
| `roof_pitch_mid` | A pitched roof over the square, its ridge running east to west, without its gable ends. | roof |
| `roof_gable` | The gable at the north end of a ridge that runs north to south. | wall |
| `roof_chimney` | A chimney, on a roof whose ridge runs east to west. | wall |
| `wall_post`, `wall_end`, `wall_straight`, `wall_corner`, `wall_t`, `wall_cross` | One square of a wall, by the sides where it joins on to more: none; the south; east and west; south and east; east, west and south; all four. | wall |
| `wall_breach` | A half building in the line of a wall that runs east to west. | wall |
| `wreck_floor` | A half building's floor. | wall |
| `wreck_wall` | A half building's broken wall along an open side. | wall |
| `wreck_inside` | What lies inside a half building. In the plain look this is its four stumps. | wall |
| `spill_strip` | Broken brick spilled out past a wreck or at the foot of a breached wall. It is squeezed into the strip it lies in, its north edge the far one. | wall |
| `rubble_heap` | A rubble square. | wall |
| `rubble_wall` | A rubble square in the line of a wall that runs east to west. | wall |
| `shot_wall` | A whole half building in one model: see [A half building in one piece](#a-half-building-in-one-piece). | wall |
| `river_end1` to `river_end4`, `river_surround`, `river_side1`, `river_side2`, `river_oneside1` to `river_oneside4`, `river_corn1` to `river_corn4` | The land in the edge of the 2D river tile of that name: see [River pieces](#river-pieces). | wall |

**Variants.** Give up to nine more of the same piece as `build_<name>_2.glb` to
`build_<name>_10.glb`. Each square picks one by where it is, the same one every
time. They are counted from the first up to the first number that is missing, so
do not leave gaps.

### How a piece is made

- **It is made over one map square**, from 0 to 1 in x (east) and from 0 to 1
  in z (south). The origin is the square's north-west corner, not its middle.
  y is up from the ground the building stands on. Walls and eaves are 1 high.
- **It faces north.** A side of a building is the square's north side, a corner
  is its north-west corner, a wall runs east to west. The game turns it in
  quarter turns to where it goes. `shot_wall` and the river pieces are never
  turned.
- **It may reach a little past its square**: from -0.08 to 1.08 each way, and
  from -1 to 2 up. A `spill_strip` may run from -1 to 2 along z. A bigger piece
  is refused.
- **It may have at most 4096 triangles.** A piece is drawn on every square of
  its kind, and a building square takes up to 16 of them, so a piece with more
  is refused, as a tree with too many is. The largest piece in the skins that
  come with the game has 2,846.
- **What lies below 0 is a footing.** It is stretched down to the lowest ground
  round the square, so no gap shows on a slope. `spill_strip`, `rubble_heap` and
  `rubble_wall` are laid over the ground instead, each point its own height above
  the ground under it.
- **Parts are named** as on any model (see [Part names](#part-names)), with the
  extra words below.

### Colours of a piece

A part named for a colour class takes that colour of the building it is part of,
times the part's own vertex colour, so white is the class's colour itself. Write
the class where `team` would go: `masonry_wall`, `plain_stone`,
`plain_glass_light_20`.

| Class | In the miniature look | In the plain look |
| --- | --- | --- |
| `wall` | The building's brick or render | `Wall` |
| `foot` | The same as `wall` | `WallFoot` |
| `stone` | The stone of sills, copings and parapets | `WallTop` |
| `roof` | Its roof colour | `Roof` |
| `glass` | Its window glass | The palette's `Glass` |
| `door` | Its doors' paint | The palette's `DoorRed` |
| `ruin` | The same as `wall` | `HalfWall` |

- `team` on a piece means the piece's own class, the last column of the table
  above.
- A part in `masonry` named for `wall` also takes the building's wall material,
  which is plain on a rendered building.
- A part with no class keeps its own colours and the model's image.

### Words added to a part's name

They go after the colour, in any order, and before `_no_normal`.

| Word | What it does |
| --- | --- |
| `_rim` | For broken walls: the highest points at the piece's west edge (x = 0) and east edge (x = 1) move to the height of the broken top the next square has there, and the points between follow, so broken walls meet. Points under 0.12 stay where they are. Use it on `wreck_wall` and `wall_breach`. |
| `_parapet` | The part's points over 1.01 move up or down with the building's own parapet. Make the piece for a parapet 0.10 high. |
| `_if_<choice>`, `_not_<choice>` | The part is there only where the building made that choice, or did not. Add as many as you need. |
| `_weather_<word>` | How the miniature look weathers the part: see [Weathering](#weathering). |
| `_smoke` | On a `roof_chimney`: where its smoke comes from. See [Chimney smoke](#chimney-smoke). |

The choices:

| Choice | Where it holds |
| --- | --- |
| `win2` | Buildings with two windows to a side, not one |
| `course` | Buildings with a stone course between the storeys |
| `lintels` | Lintels over the windows |
| `quoins` | Quoins up the corners |
| `stains` | Stains under the sills |
| `render` | Walls in render, not brick |
| `pitched` | A pitched roof |
| `tanks` | A flat roof with water tanks |
| `huts` | A flat roof with huts over the stairs |
| `west_end`, `east_end` | A wreck's wall, or a breach, whose west or east end stands free |
| `west_whole`, `east_whole` | A breach whose neighbour at that end stands whole |
| `breach` | Spill at the foot of a breached wall, not past a wreck |

So `plain_glass_if_win2` is a window that is there only on two-window buildings,
and `plain_glass_not_win2` one for the rest.

### Weathering

The miniature look weathers its own buildings: grime from the foot, rain streaks,
moss, worn tiles. Your pieces are drawn clean unless you ask for the same:

```ini
[Scene3dBuildings]
PieceWeathering=On
PieceWeatheringAmount=0.6
```

With it on, each part is weathered as its `_weather_` word says: `wall`, `top`,
`stone`, `glass`, `frame`, `door`, `tiles`, `kit` (things on a roof), `fort` (a
wall one square thick), `breach`, `core` (the broken middle of a wall), `rubble`,
`roof`, or `none` for not at all. A part with no such word is weathered by its
colour class. A part with no class, and every part of a wreck, spill or rubble
with no word, is left as it is. `PieceWeatheringAmount` says how much of it
shows, from 0 to 1. Both only act in the miniature look.

### A half building in one piece

`3d/build_shot_wall.glb` is a whole half building (a shot building) over the
square from (0, 0) to (1, 1). Where you give it, the game uses it for every half
building, in a wall's line or not, in place of `wall_breach`, `wreck_floor`,
`wreck_wall`, `wreck_inside` and `spill_strip`. It is never turned, so north in
the model is always north on the map, and an image laid over its top shows from
above as a 2D tile does.

### River pieces

With [`WaterTile=On`](#square-tiles-roads-bridges-craters-and-water) you may
give a piece for each 2D river tile that has land in its edge: `river_end1` to
`river_end4`, `river_surround`, `river_side1`, `river_side2`, `river_oneside1` to
`river_oneside4` and `river_corn1` to `river_corn4`, named as the 2D tiles are
(see [the terrain sprites](SKINS.md#terrain)). Each is made over the square from
(0, 0) to (1, 1), with its top at 0 where the land's height is; what lies below 0
is stretched down to the bed under the water. It is never turned. The game stands
it on every river square drawn with that tile, so the land shows where the 2D
tile has it. Without `WaterTile=On` these files are not used.

### Bricks that run on from piece to piece

```ini
[Scene3d]
WallBricks=On
```

With `WallBricks=On`, a face of a piece whose texture coordinates have their u
at `512` or more is brick. The game lays the piece's image on that face by where
the face lies in the world, one square of the world to the whole image, so the
pattern runs on across pieces and round corners however the game turned each
piece.

- An upright face takes the image along it and down it. Walking round a building
  with the wall on the right, the image runs on, so two faces meeting at a corner
  carry one pattern on round it.
- A slope that looks south takes the image laid flat from above.
- Any other face marked as brick takes the place its u and v give, its u less
  `512`.
- With `WallBricks` off, every face takes the place it gives. As the image
  repeats, a marked face shows it at its u less 512, so give it a place that
  reads well either way.

### How buildings are laid out

The map says which squares are building. `[Scene3dBuildings]` says what the game
builds on them. These are the built-in values:

```ini
[Scene3dBuildings]
LotSizeMin=1
LotSizeMax=4
LotSplit=3
FlatRoofs=3
TankRoofs=1
PitchedRoofs=2
HutRoofs=2
WallRun=5
Storeys=2
Doors=3
Chimneys=3
RoofProps=4
RubbleSpill=0.15
RubbleAmount=1
```

The miniature look cuts every block of building into **lots**: groups of squares
that share their brick, roof and windows, so a block looks like a row of separate
houses.

| Key | Range | What it does |
| --- | --- | --- |
| `LotSizeMin`, `LotSizeMax` | 1 to 8 | The fewest and the most squares a lot runs each way. `LotSizeMin` is held to no more than `LotSizeMax`. |
| `LotSplit` | 1 to 16 | Between those, one row or column in this many starts a new lot. `1` makes lots as small as `LotSizeMin` allows. |
| `FlatRoofs`, `TankRoofs`, `PitchedRoofs`, `HutRoofs` | 0 to 16 | The shares of lots with a flat roof, a flat roof with water tanks, a pitched roof, and a flat roof with huts over the stairs. Each is a share of the four added up: with the built-in 3, 1, 2 and 2, two lots in eight have a pitched roof. All `0` is all flat. |
| `WallRun` | 2 to 9 | How many squares long a line of building one square thick must be to be drawn as a wall and not a row of houses. |
| `Storeys` | 1 to 4 | How many rows of windows a building has. Its height stays the same; the storeys share it. |
| `Doors` | 0 to 12 | One side in this many that looks over open ground has a door, and one in this many over a road. `0` for none. |
| `Chimneys` | 0 to 12 | One pitched roof square in this many has a chimney. `0` for none. |
| `RoofProps` | 0 to 8 | How many flat roof squares in eight have something standing on them. In the plain look `0` is none, `1` to `4` one square in five, and `5` to `8` two in five. |
| `RubbleSpill` | 0 to 0.45 | How far broken brick lies out past a wreck, in squares. |
| `RubbleAmount` | 0 to 3 | How many loose pieces lie on rubble and round wrecks, times the built-in number. |

These are whole numbers, rounded to the nearest, except `RubbleSpill` and
`RubbleAmount`. Most act in the miniature look only, as the plain look draws one
kind of building, with flat roofs and no doors or chimneys. In the plain look
`RoofProps` and `RubbleAmount` count, and `WallRun` and `RubbleSpill` count for
the wreck and rubble pieces you give.

### The edge and the tone of a flat roof

Along each open side of a flat roof there is a strip: the game's own buildings
stand a low parapet on it, and your parapet pieces (`build_parapet_side.glb` and
the rest) stand in it, with the roof itself lying inside.

```ini
[Scene3dBuildings]
RoofRim=0.12
RoofTones=1
```

- `RoofRim`, from `0.05` to `0.5`: how wide that strip is, as a share of a
  square. Built in, `0.12`. Your parapet pieces should draw their slope or wall
  across this same width, or the roof shows a gap or covers the piece. At Ultra
  the miniature look's dirt along a parapet stays at the built-in width.
- `RoofTones`, from `0` to `1`: the game's flat roofs change tone a little from
  one block of squares to the next. `1` is the built-in; `0` is one even
  colour, lighter or darker only by the light.

A parapet piece is not told what lies beyond its own side, so at an outside
corner the slopes of two sides cross. For a true hip there, give
`3d/build_parapet_hip_w.glb` and `3d/build_parapet_hip_e.glb`: the slope along
the north side, as `build_parapet_side.glb` is made, but hipped at its west (or
east) end.

### Chimney smoke

At Ultra some of the chimneys on pitched roofs let out a thin drift of pale
smoke, which rises slowly and is carried off the way the clouds drift, gone
within a square or two. The same chimneys always smoke, by default a quarter of
them, and only the twelve nearest the camera at once. The plain look builds no
chimneys, so it has none.

```ini
[Scene3dBuildings]
ChimneySmoke=0.25

[Scene3dPalette]
FxSmokeChimney=#c4beb6
```

- `ChimneySmoke`, 0 to 1: the share of the chimneys that smoke. `0` turns the
  smoke off, and `1` makes every chimney smoke. How many roofs have a chimney at
  all is `Chimneys`.
- `FxSmokeChimney`: the smoke's colour. It is drawn faint whatever the colour,
  so it never hides a tank.

If you give your own chimney, `3d/build_roof_chimney.glb`, say where its smoke
comes from with a part whose name ends in `_smoke`, as in `stone_smoke`: the smoke
rises from the middle of that part's highest points. Make it the chimney pot, or a
small part inside the flue. A chimney with no `_smoke` part smokes from the middle
of its own highest points, which is the top of the flue for a plain stack. If your
piece stands where a chimney would but is not one, such as a spire or an aerial,
set `ChimneySmoke=0`.

## Ground images

A skin can give the 3D view's painted ground an image for each of its
surfaces. Put the images directly in the skin's `3d/` folder, named
`ground_<name>.png` (or `.jpg`, where there is no `.png` of that name). Give
as many or as few as you like: a surface with no image keeps its built-in look.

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

### The colour rule

An image multiplies the colour the 3D view would have drawn there: the surface's
built-in colour, or the one your `[Scene3d]` section gives it, with all its
shading (the darker foot of a cliff or a wall, remembered ground's dimming).
White in your image keeps that colour exactly; darker darkens it. So:

- For a *pattern* over the colour (cracks, panel seams, speckle) draw your
  image in near-white and light greys, with the pattern darker. The colour
  keys go on choosing the colour, and a skin can recolour a pattern without
  touching the image.
- For an image in *its own colours*, set the colour (or colours) it
  multiplies to `#ffffff` in `[Scene3d]`. A dark colour left under a
  full-colour image darkens it.

### What an image replaces

The view's own pattern for that surface is not drawn over your image: the mottle
and grass tufts on ground, a swamp's mud, reeds and puddles, brick courses on
walls, slabs on paving, and the beds and cracks of rock. Everything else still
is: sunlight and shadow, the haze, remembered ground's dimming, the grid lines,
and on open ground the paler tint up hills, bare earth on steep slopes and the
faint contour lines. The road's centre line (`RoadLines`), the water, a roof's
vents and skylights, rubble's blocks, trees and a deep forest's shade keep their
built-in look.

### How an image is laid

By where it is in the world, so it carries on from one square to the next with
no seam, on flat ground and on slopes:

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

### How often an image repeats

`<Surface>Repeat` in `[Scene3d]` is how many squares one copy of the image
covers, each way: `GrassRepeat=3` lays one copy over three squares by three.
From `0.125` to `16`; a number outside that is held to the nearest end, and one
that does not read leaves the built-in. The built-in is two squares for the
ground that blends and for rock, so the image does not repeat with the map's
squares and draw their grid; one square for roads, paving, walls, roofs and a
bridge, which are built square by square and a storey tall, so a road's lanes
line up from square to square and a wall image covers one storey; and half a
square for half buildings, whose stumps are half a square across. Keep walls at
one square or a half, a quarter and so on, or their images will not meet round a
building's corners.

### The image files

- PNG or JPEG, no more than 3 MB; a JPEG of no more than 32 scans, as a
  model's image.
- Square, and a power of two across: 16, 32, 64, 128, 256, 512 or 1024 pixels.
  One that is not, or that does not read, is refused, the log says why, and
  that surface keeps its built-in look.
- Make it tile: its right edge runs on into its left and its bottom into its
  top.
- They are all drawn at one size: the largest you give, but no more than 512
  pixels, and halved again until all of them fit in 16 MB. That is sixteen
  images at 512, or every one of the twenty at 256. A smaller image is
  smoothed up to that size and a larger one averaged down, and the log says
  so. Give them all at one size to have them drawn as you made them.
- They are drawn solid: transparency is ignored.
- Painted ground only. With the player's setting "Classic tiles on the 3D
  ground" the ground wears your tile sheet, and these images are not used.
- There is no image for `Earth`: painted ground has no steps of bare earth.

### A swamp's water

At High and up the 3D view now and then brings a bubble up out of a swamp's
standing water: it swells, bursts and leaves a small ring spreading, in the
palette's `FxBubble`. It comes up only where the swamp is drawn as water, never
on its mud or reeds:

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
- "Classic tiles on the 3D ground" draws the tile sheet's swamp, of which nothing
  is known, so it has no bubbles either.

## Ground cover

The 3D view scatters small things over the ground, drawn only from close by and
not at all at Low: grass, tufts and flowers on grass, reeds in swamp, ferns,
moss and fallen wood in forests, weeds through rubble and along roads, stones,
and clods round craters. A skin can give a model for each kind, and say in a
`[Scene3dCover]` section how each grows. It grows on ground the skin paints with
its own images (see [Ground images](#ground-images)) as it does on the 3D view's
own.

### The kinds

Each kind's model is `3d/cover_<kind>.glb`, with up to nine more,
`cover_<kind>_2.glb` to `cover_<kind>_10.glb`, of which each place takes one by
a hash of where it is:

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

### How a cover model is made

Its foot is at the origin, where it stands on the ground: x east, z south, y up,
in squares. Make it the size in the table, the size the 3D view's own is on the
whole; each place scales it to the size the thing it stands in for has there,
and turns it any way. It may reach at most 0.45 from its foot each way, and
stand at most 0.30 tall, well under a tank, so that no cover can hide one; a
bigger file is refused (see [When a file is refused](#when-a-file-is-refused)),
and however big a place or `Size` makes it, it is drawn no taller than 0.30. Its
image, if it has one, is not used: it is drawn in its vertex colours.

It may have at most 256 triangles: dozens of them may stand on one square, so
a model with more is refused. The largest in the skins that come with the game
has 160.

**Swaying.** A part in the `tuft` material sways in the wind in the miniature
look; a part in any other material (`plain`, say) stands still, as stones and
logs do.

### Colours from where it stands

A part named for a class after its material takes that colour of the place it
stands, times its own vertex colour, so white is the colour itself:

- `low` the kind's darker colour there: the foot of a blade, a stone's
  underside, bark.
- `tip` its lighter one: a blade's tip, a stone's top, a flower's petals.
- `rise` low at the model's foot to tip at its top, by height.
- `inner` a third: a flower's middle, a log's cut ends.

`tuft_rise`, `plain_low` and `tuft_tip_light_20` are such names (a shade
works as it does on `team`). A part with no class keeps its own colours.
Grass takes the colours the ground has under it, which follow your
`Grass` colour and palette.

### How each kind grows

`[Scene3dCover]` has four entries for each kind, by its name with a capital
(`Grass`, `Tuft`, `Flower`, `Seed`, `Dock`, `Weed`, `Stone`, `Bush`, `Fern`,
`Reed`, `Tussock`, `Moss`, `Log`, `Stick`, `Clod`):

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
  ferns and sticks in forests; reeds and tussocks in swamp; moss in forests and
  on paving; logs in forests and swamp; clods round craters. On ground you
  add, a kind grows at places of its own, about as thickly as on its own
  ground times its density.

A number outside its range is held to it, and an entry that does not read,
or a ground list with a word that is not a ground, is left out. The quality
still decides whether any cover is drawn.

## The world's settings

Everything in this part is a key in `[Scene3d]`. How to write keys and values is
under [The sections of skin.ini](#the-sections-of-skinini).

### The look of the world

```ini
[Scene3d]
Look=Miniature
PaletteSky=Off
```

- `Look`, `Plain` or `Miniature`: which of the
  [two built-in looks](#the-two-built-in-looks) your skin starts from. Without
  it, `Plain`. The quality the player picks decides only how much of a look is
  drawn.
- `PaletteSky`, `On` or `Off`: whether the sky and the haze keep only the
  palette's `SkyColour` of their strength of colour, so that a strong blue does
  not stand apart from an earthy ground. Without it, on in the miniature look and
  off in the plain look.

Which trees stand in the forests, round or firs, is `Trees`: see
[Trees](#trees).

### Materials of the miniature look

The miniature look draws a pattern on each kind of surface: courses of brick,
tiles, felt, planks. Seven keys choose the pattern, and `Plain` turns it off:

| Key | Choices | The surface | Palette colours it is drawn in |
| --- | --- | --- | --- |
| `WallMaterial` | `Brick`, `Render`, `Plain` | A building's faces | `Brick`, `BrickDark`, `BrickBuff`, `BrickBurnt`, `Stone`, `Render` |
| `RoofMaterial` | `Tiles`, `Plain` | Pitched roofs | `RoofTerracotta`, `RoofSlate`, `BrickDark` |
| `FlatRoofMaterial` | `Felt`, `Plain` | Flat roofs | `Dust`, `RoofFelt`, `Concrete`, `Rubble` |
| `StoneMaterial` | `Stone`, `Plain` | Dressed stone and the tops of walls | `StoneLight`, `Concrete`, `Render` |
| `RoadMaterial` | `Asphalt`, `Plain` | Roads | `Asphalt`, `Oil`, `LinePaint`, `Dust` |
| `PavingMaterial` | `Slabs`, `Plain` | Paved squares | `Paving`, `PavingWarm`, `PavingCool` |
| `DeckMaterial` | `Planks`, `Plain` | A bridge's deck | `Wood`, `WoodPale`, `Steel`, `Rust` |

```ini
[Scene3d]
Look=Miniature
; white rendered houses with smooth roofs
WallMaterial=Render
RoofMaterial=Plain

[Scene3dPalette]
Brick=#e0dccf
BrickDark=#d2cdbf
BrickBuff=#e6e2d6
BrickBurnt=#c9c3b4
```

- The first choice of each is the built-in one, the one you get without the key.
- With `WallMaterial=Brick`, some lots are still rendered. With `Render` all are.
  The wall's colour is the lot's own either way, so recolour the brick
  entries of the palette, as above.
- These keys do nothing in the plain look, or on a surface you give a
  [ground image](#ground-images).
- They act on your building pieces only where
  [weathering](#weathering) is on.

### Colours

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

Those are the built-in values, written as near as six hex digits come. Do not
copy the whole block: a few built-in values are not whole hex steps, and
`SkyTop` and `SkyHorizon` are worked out from the haze when you leave them out.
**Name only the keys you change.**

In the miniature look the ground, the buildings and Ultra's water take their
colours from [the palette](#the-palette) instead, and these keys only tint them.
The sky, the light and the haze are set here in both looks.

**The sky, the light and the haze**

| Key | What it colours |
| --- | --- |
| `SkyTop` | The sky overhead. Left out, it is the haze made deeper and bluer, so it follows `Haze`. |
| `SkyHorizon` | The sky at the horizon, and the ground's far edge where nothing has been seen. Left out, it is `Haze`. |
| `Clouds` | The clouds, in the sky and drifting under a camera pulled far back. |
| `FarSea` | The sea beyond the map's edge, before the light falls on it. |
| `Sun` | Sunlight, on every face that looks towards the sun. Brighter than the built-in grey makes the world brighter. The sun's disc in the sky takes its colour from this unless `NorthMark` gives another (see [The sky](#the-sky)). |
| `SkyLight` | The light of the open sky, which every face gets, sunlit or not. Together with `Sun` it decides how bright the world is and how dark the shaded sides are. |
| `Shadow` | A number: how much of the sun a shadow takes away, from `0` (no shadows) to `1` (shadows get only `SkyLight`). Built in, `0.75`. |
| `Haze` | What the distance fades into. |
| `HazeDistance` | A number: how far off the haze lies, as a multiple of the built-in distance, from `0.25` (thick haze close in) to `1.5`. Built in, `1`. It stops at `1.5` because past that the edge of the drawn world would show through. |

**Water.** More keys for how water looks are under [Water](#water).

| Key | What it colours |
| --- | --- |
| `River` | River water, and the water under a boat or a bridge. |
| `DeepSea` | Deep sea water. |
| `Foam` | White water: along shores, round boats and tanks in water, and in wakes. |
| `Shore` | The sand along a shore. |
| `RiverBed` | The bed a river's shallow water is seen over. With `WaterTile=On`, its banks too. |
| `SeaBed` | The bed of deep sea. |

**The ground, buildings and bridges**

| Key | What it colours |
| --- | --- |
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
| `BasePad` | The ground a base stands on, not the square in the owner's colour, which is part of the base's model. |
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
- Ground drawn from the tile sheet (the player's setting "Classic tiles on the
  3D ground") takes its tops from your sprites instead. There the ground and
  water colours above apply only to what stands up from it (walls, half
  buildings, rubble blocks, the grass tufts, reeds and stones, and the faces
  between two levels: `Rock`, `RockFoot`, `Earth`) and to never-seen ground. The
  sky, light, haze, `Foam` (round boats and in wakes; the shore foam is painted
  water's) and `Remembered` keys apply in both.
- These colours do not touch the models (they have their own colours, and
  take the side's team colour) or the 2D map, minimap and panel, which are the
  [map palette](SKINS.md#the-map-palette) and your sprites.

### Water

These keys change how deep, clear and calm the water is. The numbers in squares
are map squares.

**How clear and how deep**

| Key | Range | Not given | What it does |
| --- | --- | --- | --- |
| `WaterOpacity` | 0.05 to 0.93 | 0.93 (0.75 in [the built-in deep sea](#the-built-in-deep-sea)) | How much of what lies under it the deepest see-through water hides. Shallower water hides less in step. |
| `SeaBedDepth` | 0.05 to 8 | 0.55 with `WaterTile=On`, else 0.27 | How far under its surface the deep sea's bed lies, in squares. |
| `RiverBedDepth` | 0.05 to 8 | 0.20 | The same for a river's bed. |
| `SeaDrop` | 0 to 1 | 0, one level | How far the deep sea's surface lies below a river's, in squares. |
| `WaterAbsorption` | 0.01 to 8 | Nothing darkens (4 in [the built-in deep sea](#the-built-in-deep-sea)) | How fast the deep sea's bed, and the dots under its surface, go towards `WaterAbyss` the deeper they lie, as light dies in water: by `1 - e^(-WaterAbsorption x depth)`, depth in squares. A crater's floor, a river's bed and a tank that lie as low do not. Shadows on the sea's bed fade out too, gone 1 square down. |
| `WaterAbyss` | colour | A dark navy | The colour `WaterAbsorption` goes to. It does nothing unless your `skin.ini` gives `WaterAbsorption`. |

#### The built-in deep sea

With no skin, the deep sea is clear and its bed goes dark: `WaterOpacity` is
`0.75`, `WaterAbsorption` is `4` and `WaterAbyss` is a dark navy. A skin whose
`[Scene3d]` changes nothing keeps that sea. No `[Scene3d]` at all changes
nothing, and neither do:

- `Look=Plain`;
- a [material](#materials-of-the-miniature-look) given the built-in's name;
- `FocusBlur`, `FocusBlurStrength`, `SightBlur` and `SightDim`, which only
  recommend settings to the player;
- anything outside `[Scene3d]`: your files and the other sections.

As soon as one key in `[Scene3d]` changes anything, even a colour of the sky, a
water key you leave out means `0.93` for `WaterOpacity` and no darkening for
`WaterAbsorption`. So a plain-look skin that changes something else and wants
the built-in sea gives both:

```ini
[Scene3d]
WaterOpacity=0.75
WaterAbsorption=4
```

Give one alone and the other is off. `WaterAbyss` can stay out: the dark navy
is what `WaterAbsorption` goes to without it.

**Ripples and blotches**

| Key | Range | Not given | What it does |
| --- | --- | --- | --- |
| `WaterRipples` | 0 to 1 | 1 | How much of the water's ripples, swell and the sun's glints on them show. `0` is a flat surface, at every quality. The water's depth, opacity and darkening stay as they are. |
| `WaterBlotches` | 0 to 1 | 1 | How much of the water's pale blotches show: its shading in soft patches, its pale patches, and at Ultra the banks and weed of the bed under it. The ripples, the sun's glints and the sky's reflection stay. |

**Dots on the deep sea.** The 2D deep sea tile has dots on it. The 3D view can
draw them too:

| Key | Range | Not given | What it does |
| --- | --- | --- | --- |
| `SeaDots` | colour | No dots | The dots' colour. They stand on the deep sea as small bumps, each where the 2D tile has its dot. A square beside land or river takes the dots of the corner or side tile the 2D view would show there. The same colour as `DeepSea` is also no dots. |
| `SeaDotsShallow`, `SeaDotsDeep` | 0 to 2.5 | At the surface | How far under the surface the dots lie, in squares. Each dot takes its own depth between the two, picked by its place, the same every time. With `SeaDotsShallow` alone, every dot lies at that depth; with `SeaDotsDeep` alone, between the surface and that depth. A dot under the water casts no shadow; the water over it mutes it (`WaterOpacity`), and depth darkens it (`WaterAbsorption`). |
| `SeaDotsFlat` | `On`, `Off` | `Off` | Paints the dots flat into the surface, each one pixel of the tile, with no sides and no shadow. They are lit, glint and reflect the sky as the water round them does. `SeaDotsShallow` and `SeaDotsDeep` are then not used. |

**A river's bed and banks.** These need
[`WaterTile=On`](#square-tiles-roads-bridges-craters-and-water):

| Key | Range | Not given | What it does |
| --- | --- | --- | --- |
| `RiverBedDark` | colour | A plain bed in `RiverBed` | Turns a river's bed and bank into dirt. Each sixteenth of a square is `RiverBed`, `RiverBedDark` or, here and there, a fleck of `RiverBedSpeck`, picked by its place. The dark lies in blocky blotches, and there is more of it the deeper the bed lies. Where the river meets the deep sea, the sea's part of the bed takes `SeaBed` in place of `RiverBed`. |
| `RiverBedSpeck` | colour | As `RiverBedDark` | The flecks. It does nothing without `RiverBedDark`. |
| `RiverAbsorption` | 0.01 to 8 | No darkening | With `RiverBedDark`: how fast the bed darkens under the river's surface, keeping its colour, by `e^(-RiverAbsorption x depth)`. The middle of the channel comes out darker than the shallows. |
| `RiverOpacity` | 0.05 to 1 | As `WaterOpacity`, which is `0.93` here if you leave that out too | With `RiverBedDark`: how much a river's deepest water hides. Its shallows are not paled. Past `0.93` the water goes solid all the way to its banks, and at `1` no bed shows at all. |
| `RiverEdge` | 0 to 1 | 0, none | With `RiverBedDark`: how much of the shore's light foam lies along a river's banks. |
| `RiverBankWet` | 0 to 1 | 1 | With `RiverBedDark`: how dark the wet bank is, above the water and for the first 0.04 of a square under it. `0` is not darkened. |
| `BankSteps` | 0 to 16 | 0, no steps | With `RiverBedDark`: how many steps a river's bed goes down in, a whole number. Each is darker than the one above, with a dark, ragged line where it drops. Only the colour steps; the ground's shape stays as `BankSlope` gives it. |
| `BankSlope` | 0.18 to 1 | A square foot, 0.18 out | How far from the land a bank runs down to its bed's full depth, in squares. It falls steeply first and then ever less steeply, as a worn channel does, so a river one square wide is deepest in its middle. The water over it is as deep as the bank, clear over the shallows. Without it, the water is as deep as its kind right up to the land. |

### The shore

At High and up the ground just above the water is drawn wet: a narrow, darker
band along every bank and beach, the sea's a little wider, a flooded crater's
and the sill of a crater beside water too. Its top wanders along the shore and
climbs and falls slowly, a wave every six seconds or so, each stretch of shore
at its own point in the wave. At High the line of foam along the shore comes out
and draws back with it; at Ultra the water's own waves do that already. Only
ground and swamp's edge are darkened: never a road, a bridge, a base, a pillbox,
a building or anything standing on the ground. Below High there is none of it.

The band is the ground's own colour, darkened, so it follows whatever `Grass`,
`CraterRim` and the other [ground colours](#colours) your skin names, and the
foam is `Foam`. Two entries in `[Scene3d]` change the rest:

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

Ground that your skin draws with its own images (`3d/ground_grass.png` and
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

- `HorizonSea`, `On` or `Off`: whether the sea below the horizon runs under the
  far map too and fades into the horizon over the same distance as the ground
  (`HazeDistance`). With no `HorizonSea` it does not. Give `Haze` the same
  colour as `SkyHorizon` with it, so the ground and the sea fade into the one
  colour.

### The sky

The sky tells a player which way they are facing. Two marks stand low over the
horizon, unless a skin moves them, low enough to show at the top of the picture
when the camera behind the tank faces their way: **the sun due north** and **a
pale moon due south**. The sky is a little **brighter towards the north** and
darker towards the south, so the west runs from dark to bright, and **the clouds
gather in the east**, with a bank of them low over the eastern horizon, leaving
the west clear. The light that shades the world and casts shadows comes from the
north-west, the sun's side of the sky, so shadows fall away from the sun.

You can move all of it. `SunBearing` and `SunHeight` set where the light comes
from, `SkyMarkBearing` turns the sun and the moon round the sky, and `SkyBearing`
turns the clouds and the brightening. The light and the sun's mark are separate
keys: turn both the same way, or shadows will not fall away from the sun.
Players use the sky to tell north, so say in your `Notes` if you move the sun.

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

### Images for the sun and the moon

`3d/sky_north.png` is drawn in place of the sun and `3d/sky_south.png` in place
of the moon: upright and facing the player, as wide as `NorthMarkSize` or
`SouthMarkSize` says, at the same place in the sky. Their transparency is kept,
so draw the mark on a clear background, and leave a clear edge a few pixels
wide: the outermost pixels are not drawn.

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

### Where things go on your models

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

### The flag on a tank's aerial

Every tank whose player's country is known flies that country's flag on its
aerial, in place of the pennant in the team colour, and a bot's tank flies
the bot chip. The tank's own colours show whose side it is on; the flag only
says who is driving it. A tank whose player's country is not known keeps the
pennant. The flag hangs from the aerial's tip, so it moves with
`TankAerialRight`, `TankAerialAhead` and `TankAerialFoot`, and a tank with
`TankAerial=0` has none. A player who turns off **Flags on tanks** in
Settings, on the **3D Renderer** tab, sees the pennant on every tank.

| Key | Built in | Range | What it does |
| --- | --- | --- | --- |
| `TankFlagScale` | 1 | 0.25 to 3 | How big the flag is drawn, times its built-in size: 0.17 squares long in the plain look, as tall as the pennant it replaces, and 0.092 in the miniature look, half as tall again as its pennant; each 3 high for every 4 long. |

```ini
[Scene3d]
; a flag a little smaller, for a skin whose tanks are small
TankFlagScale=0.8
```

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
owner's colour, and raises it again when the base comes back. At Ultra the flag
comes down and goes back up as it does when a base is taken; at High it is
simply down; below High it stays up. A base nobody holds keeps its flag up.
`BaseFlagDeadLowered` in `[Scene3d]`, `On` or `Off`, turns this on or off:

```ini
[Scene3d]
BaseFlagDeadLowered=Off
```

- `On`, the one with no `BaseFlagDeadLowered`: a dead base's flag is lowered.
- `Off`: a dead base's flag stays up, as a live one's does.

Your `base.glb` gets this the way it gets the flag coming down for a base
taken: by naming its flag as cloth (`flag` in [Part names](#part-names)).

### The grid

The player's "Faint grid on the ground" setting draws a faint line along the
edges of the map's squares. Three keys say how your skin takes it:

```ini
[Scene3d]
Grid=Light
WaterGrid=Off
RoofGrid=Off
```

- `Grid`, `On`, `Off` or `Light`: whether the grid is drawn with this skin.
  Without it, the player's setting decides.
  - `Off` leaves the grid out whatever the player's setting says.
  - `On` draws it whatever the setting says. Where the ground is dark the line is
    a little lighter than the ground, so it shows on black tarmac and black
    grass; on lighter ground it is the usual darker line. It is drawn as well
    on what lies on the ground in a forest (the shade under the crowns, and a
    tree model's own flat floor within a twentieth of a square of the ground).
  - `Light` leaves it to the player's setting, and draws it as `On` does when the
    setting has it on: for a skin whose ground is black, where the usual line
    would not show.
- `WaterGrid`, `On` or `Off`: whether the grid is drawn on rivers and the sea.
  Without it, it is. The miniature look never draws it on water.
- `RoofGrid`, `On` or `Off`: whether the grid is drawn on the level tops of what
  is built: flat roofs, the tops of walls and parapets, and every other plain
  level top with no image on it (a kerb, a building piece, the dark face over
  squares nobody has seen). Without it, it is. With `RoofGrid=Off` the ground and
  the water keep their grid, and with `Grid=On` as well so does what lies on the
  ground: a road's tarmac and its kerbs.

Photo mode with its markers hidden leaves the grid out either way. The developer
tool `Scene3dShot` draws the grid as the game does with the setting on; `--grid`
draws it even where the skin says `Off`, and `--no-grid` leaves it out.

### Square tiles: roads, bridges, craters and water

The 3D view softens the map: roads have grass verges, craters are round dishes,
shores blend into the water. These five keys, all `Off` unless you turn them
`On`, draw them square, as the 2D tiles are. The Classic 3D skin uses most of
them.

- `RoadTile`: a road square is asphalt to every edge, with no grass verge and no
  centre line of the game's own. The `ground_road` image carries the line, so
  give one with no kerb rows in it. A corner, a junction or a square by itself
  wears the `ground_road_solid` image, if you give one. A raised kerb, `Kerb`
  coloured, one sixteenth of a square wide, runs along every side that is not
  more road, with a post at a corner the road turns round where the square
  across is not road. A paved field is drawn as without it.
- `BridgePosts`: along each side of a bridge square over water stand three posts
  where the 2D tile has them, at pixels 0 to 2, 6 to 9 and 13 to 15, three pixels
  deep from the edge. Each is `BridgeRail` coloured with a black middle. Between
  them the water shows in the two outer rows, and the deck is asphalt from the
  third row, with no kerb and no long rail.
- `CraterTile`: a crater among land is a square pit. The land round it keeps its
  height right up to its square's edge, and the crater's side falls inside the
  crater's own square, within a little under a fifth of a square, to a flat bed.
  Craters side by side are one pit. A crater beside water, and one filling with
  water, keep the round shape.
- `WaterTile`: land beside water keeps its height, colour and image right up to
  its square's edge. The bank falls inside the water's own square, within a
  little under a fifth of a square. The bed and bank of a water square are one
  colour: `RiverBed` under river, `SeaBed` under deep sea, blended where they
  meet. No land colour or image runs into the water. Deep sea lies deeper: its
  bed is 0.55 of a square below the surface, in place of 0.27. Your
  [river pieces](#river-pieces) stand on river squares. The river bed keys under
  [Water](#water) need it too.
- `ShoreTile`: the square shore without the rest of `WaterTile`. Land beside
  water keeps its height right up to its square's edge, and the bank falls to the
  bed inside the water's own square, so a corner of land stays square. Where land
  lies on both sides of a water square's corner, the water's corner is rounded
  off as the 2D river tiles round it. A shore with a crater beside it, and the
  miniature look's beaches, are drawn as without it. `WaterTile=On` gives the
  square shore too, with a square bank foot in place of the rounded corners, so
  it does not need `ShoreTile`.

```ini
[Scene3d]
RoadTile=On
BridgePosts=On
CraterTile=On
ShoreTile=On
```

### Small things that happen in the world

The 3D view adds a few small things of its own when it sees the map change
or a tank move. None of them changes the game, and each is made only from
what the player is already shown. A skin may turn each off in `[Scene3d]`
with `On` or `Off`, and recolour it in `[Scene3dPalette]`. All but `BaseRise` are
`On` without a key:

```ini
[Scene3d]
CraterSmoke=Off
BoatSplash=Off
RoadSettle=Off
BuildWork=Off
PillPickUp=Off

[Scene3dPalette]
FxCraterSmoke=#bab2a6
FxRoadFresh=#1c1c20
```

- `CraterSmoke`, with `FxCraterSmoke`: when a square in sight becomes a crater
  it kicks up a little earth and dust (`FxBitsEarth`, `FxDust`) and then smokes
  thinly for about five seconds, fading. Craters that join side to side smoke as
  one, from the middle of the fresh ones, and no more than six places smoke at
  once. Medium and up. With a tank or the builder beside it the smoke is thinner
  still.
- `BoatSplash`: a tank seen to take a moored boat pushes off with rings
  and a little spray, and a boat it leaves on the water rocks with gentler
  rings. Each is made only when the tank's boat and the square are both
  seen to change. A tank with no boat that vanishes while standing in deep
  sea goes down where it was, with spray and rings, and no blast. The spray
  is `FxWake`. Medium and up; the sets of rings at High and up.
- `RoadSettle`, with `FxRoadFresh`: a square the builder is seen to turn into
  road is dark at first, as new surface is, and settles into the road's own
  colour in three and a half seconds while grit (`FxGrit`) rolls off its edges.
  Nothing shows before the square changes. Medium and up, six squares at once at
  most. A wall and a pillbox have their boarding, which this leaves as it was.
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

### Fog of war: how fast ground lights up and dims

Ground your side cannot see now is drawn dim and grey, and ground never seen is
dark. When a square comes into sight it brightens, and the light spreads out from
the tank or pillbox that sees it. When it goes out of sight it dims. One key sets
how fast all of that runs:

```ini
[Scene3d]
RevealSpeed=5
```

`RevealSpeed`, from `0.25` to `10`, is how many times as fast as the built-in. It
covers all three together:

| | At 1, the built-in | At 5 |
| --- | --- | --- |
| Brightening, as ground comes into sight | 0.7 seconds | 0.14 seconds |
| Dimming, as ground goes out of sight | 0.6 seconds | 0.12 seconds |
| The light spreading over newly seen ground | 10 squares a second | 50 squares a second |

There are no separate keys for the three. `RevealSpeed` changes only how the
ground is coloured. Tanks, shells and builders appear and vanish at the same
moment with every skin.

How the dimmed ground looks is two colours, `Remembered` and `Unseen`: see
[Colours](#colours).

### Blur and the tilt-shift look

Photographs of real towns can be made to look like tiny models by blurring
everything but a narrow strip. This is the tilt-shift effect, and the 3D view can
do it. Your skin **recommends** a blur, and how far ground out of sight is
dimmed:

```ini
[Scene3d]
FocusBlur=Band
FocusBlurStrength=1.5
SightBlur=0.5
SightDim=1
```

**It is only a recommendation.** The 3D view always draws the player's own dim
and blur settings, and picking your skin does not change them. Where a skin
names any of these keys, a button, **Use the skin's values**, shows in Settings
on the **3D Renderer** tab, under "Ground out of sight and focus". Pressing it
sets the player's settings to the ones your skin names, and leaves the others
alone. If your skin needs the blur to look right, say so in its `Notes`.

**`FocusBlur`** picks the kind:

| Word | What it looks like | Its name in Settings |
| --- | --- | --- |
| `TopAndBottom` | The top and the bottom of the picture are soft. It comes in as the camera rises and looks down, and there is none of it close behind the tank. This is the one every player starts with. | Top and bottom of the picture |
| `Off` | Everything is sharp. | Off |
| `Depth` | As through a camera focused on your tank: what is more than about 2 squares nearer or further than it goes soft, the near ground most, and the far ground and the sky too. | By distance from the tank |
| `Band` | The tilt-shift look: a sharp band runs across the picture through your tank, and the blur grows towards the top and the bottom. It works from straight above as well. | Band across the ground |
| `Close` | As `Depth` but about a third stronger, with the camera low. It weakens as the camera looks down, to nothing from straight above. | By distance, close in only |

Ground within 3 squares of the player's tank stays sharp with all of them, so a
blur does not hide a fight.

**`FocusBlurStrength`**, from `0` to `2`: how strong that blur is. `1` is its
built-in strength (100% in Settings) and `0` is none.

**`SightBlur`**, from `0` to `2`: how much ground your side cannot see now is
blurred. `1` is a little out of focus (100% in Settings), `2` twice that, and `0`
none, which is what every player starts with.

**`SightDim`**, from `0` to `1`: how much that ground is darkened, greyed and
cooled. `1` is the built-in dimming (100% in Settings), which is what every
player starts with, and `0` draws it in full colour, as if in sight. The player's
dimming is drawn at every quality.

The Miniature skin recommends `SightDim=1`, `SightBlur=1`, `FocusBlur=Depth` and
`FocusBlurStrength=0.5`.

**Which quality draws what:**

| Quality | Focus blur | Blur of ground out of sight |
| --- | --- | --- |
| Low | None | None |
| Medium, High | The player's strength, and their kind if it is `TopAndBottom` or `Off`. `Depth`, `Band` and `Close` are drawn as `TopAndBottom` | The player's setting |
| Ultra | The player's kind and strength | The player's setting |
| Custom | As Ultra, with Post-processing on. None with it off | The player's setting, with Post-processing on |

So try your recommendation at Ultra, and at Medium as well if it is `Depth`,
`Band` or `Close`. A blur goes well with the miniature look, but it works with
either look.

## The palette

`[Scene3dPalette]` names colours and numbers of the 3D view's palette, one entry
each, and leaves the rest built in:

```ini
[Scene3dPalette]
Grass=#5f6a3a
FxSmoke=#b0a0c0
```

- The effects, the marks on the ground and water colours count in **both** looks.
- The ground, buildings and trees count in the **miniature look**. The plain look
  takes those from `[Scene3d]`: see [Colours](#colours).
- The same name can be a key in both sections and mean two things: `Grass` in
  `[Scene3d]` is the plain look's grass, and `Grass` in `[Scene3dPalette]` the
  miniature look's. Check which section you are in.
- In the miniature look a ground, water or building colour in `[Scene3d]` is not
  ignored: it tints what the palette gives, by as much as it differs from its
  built-in value. Change the palette alone and leave those keys out, or the two
  add up.
- The Miniature skin's `skin.ini` has nearly all of these written out, ready to
  copy and change. Its water colours are its own; the rest are the built-in ones.

The built-in value of each entry is in the tables.

### Grass and earth

Used by the miniature look.

| Key | Built in | What it colours |
| --- | --- | --- |
| `Grass` | `#5f6a3a` | Grass, its middle tone |
| `GrassLight` | `#8a8a4e` | Grass, its highlights |
| `GrassShade` | `#414a2b` | Grass, its shade |
| `GrassDry` | `#a6965c` | Dry grass |
| `Soil` | `#5b4a36` | Earth |
| `SoilDark` | `#3b3127` | Dark earth and the forest floor |
| `Litter` | `#6e5a3e` | Fallen leaves |
| `Dust` | `#8a7556` | Dust, grit, trodden earth, and one of the four flat roof colours |
| `Sand` | `#ab9c7c` | A beach, and the sandy bed of the shallows |
| `Reed` | `#6a6a40` | Reeds and rushes |
| `SwampMud` | `#4a4636` | A swamp's mud |
| `SwampWater` | `#2c3029` | A swamp's standing water |
| `Burnt` | `#4a3e32` | Scorched earth |
| `Char` | `#26221e` | Charred earth, the middle of a crater |
| `Moss` | `#6e7442` | Moss, on the ground and on stone |
| `Ash` | `#968e80` | Ash and pale grit |

### Stone, roads and buildings

Used by the miniature look. `Glass` and `DoorRed` also colour the glass and door
parts of your [building pieces](#building-pieces) in the plain look.

| Key | Built in | What it colours |
| --- | --- | --- |
| `Stone` | `#7d7a72` | Stone and concrete |
| `StoneLight` | `#a29d92` | Washed stone: copings, sills, the stone along a roof |
| `Concrete` | `#8e8a80` | A base's pad, kerbs, some flat roofs |
| `Rubble` | `#7a7064` | Gravel and broken stone, some flat roofs |
| `Asphalt` | `#55534d` | A road |
| `Oil` | `#3a3834` | Stains on roads and slabs |
| `Paving` | `#807c74` | A paved square's slabs |
| `PavingWarm` | `#8e826e` | Its buff slabs |
| `PavingCool` | `#6e7070` | Its grey slabs |
| `LinePaint` | `#b3ab92` | A road's worn centre line |
| `Brick` | `#8c6450` | Brick |
| `BrickDark` | `#6e5040` | Darker brick, and some pitched roofs |
| `BrickBuff` | `#a08c6e` | Buff brick |
| `BrickBurnt` | `#5c4438` | Brick burnt dark |
| `Render` | `#b2a78f` | A rendered wall |
| `RoofTerracotta` | `#9a6c55` | Clay tiles |
| `RoofSlate` | `#6b7078` | Slate |
| `RoofFelt` | `#5e5c58` | A flat roof's felt |
| `Glass` | `#2e3236` | Window glass |
| `GlassGrey` | `#383c3c` | Window glass, greyer |
| `GlassDark` | `#222529` | Window glass, darker |
| `DoorRed` | `#623c32` | Painted doors |
| `DoorGreen` | `#3e4a3a` | Painted doors |
| `DoorBlue` | `#404854` | Painted doors |
| `Wood` | `#6e5a44` | Timber, bark, bridge planks, some doors |
| `WoodPale` | `#9a8c74` | Weathered planks |
| `Steel` | `#5e5f60` | Steel plate |
| `Rust` | `#7a5a44` | Rust, and the water tanks on roofs |

### Trees and plants

Used by the miniature look, and by any tree or tree file that names its parts
for these colours (see [Trees](#trees)).

| Key | Built in | What it colours |
| --- | --- | --- |
| `Leaf` | `#54603a` | Leaves |
| `LeafDark` | `#3b4630` | Conifer needles |
| `LeafLight` | `#78784a` | Young leaves |
| `LeafAutumn` | `#8c7a4e` | Turned leaves |
| `LeafRust` | `#84604a` | Turned leaves, redder |
| `FlowerPale` | `#c4bca6` | Small pale flowers |
| `FlowerYellow` | `#b4a266` | Small yellow flowers |
| `FlowerRed` | `#946854` | Small red flowers |

### Water colours

These draw water wherever the rich lighting is on: at Ultra, in both looks.
`SeaFar` is the sea beyond the map, where `[Scene3d]` gives no `FarSea`. The
`[Scene3d]` colours `River`, `DeepSea` and `Foam` still shift them.

| Key | Built in | What it colours |
| --- | --- | --- |
| `River` | `#484c3c` | A river, seen into |
| `RiverShallow` | `#686850` | A river over its shallows |
| `Sea` | `#3f5a5a` | The sea, seen into |
| `SeaShallow` | `#5d726a` | The sea over its shallows |
| `SeaFar` | `#3a5052` | The sea beyond the map |
| `Foam` | `#d6d2c6` | White water |

### Models and dust

| Key | Built in | What it colours |
| --- | --- | --- |
| `DustColour` | `#8a7556` | The dust a model, a wall or a trunk picks up where it meets the ground, in the miniature look |

### Explosions, flashes and fire

Used in both looks.

| Key | Built in | What it colours |
| --- | --- | --- |
| `FxFlash` | `#fffad6` | An explosion's flash |
| `FxFire` | `#ffa430` | Its fire |
| `FxEmber` | `#ce4c1e` | Its embers |
| `FxSmoke` | `#96908a` | Its smoke |
| `FxSoot` | `#4a4646` | Its soot |
| `FxDebris` | `#3a322c` | What it throws out |
| `FxRing` | `#ffecbe` | The ring that spreads from it |
| `FxMuzzleHot` | `#fffce0` | A gun's flash, its middle |
| `FxMuzzleWarm` | `#ffbe46` | A gun's flash, its edge |
| `FxFlameCore` | `#ffec96` | A fire's middle |
| `FxFlame` | `#ff9628` | Its flames |
| `FxFlameTip` | `#e8541a` | Their tips |
| `FxSparkHot` | `#fff6c8` | Sparks |
| `FxSparkWarm` | `#ffb03c` | Sparks as they cool |
| `FxHeat0` | `#601808` | Ultra: fire as it cools, the dullest red |
| `FxHeat1` | `#b0320e` | Ultra: the next step up |
| `FxHeat2` | `#ee641a` | Ultra: the next |
| `FxHeat3` | `#ff9a2e` | Ultra: the next |
| `FxHeat4` | `#ffd26e` | Ultra: the next |
| `FxHeat5` | `#fff8e4` | Ultra: the hottest, nearly white |
| `FxBlastDust` | `#9c866a` | Ultra: a blast's dust |
| `FxBlastDustOld` | `#8a7e70` | Ultra: the same as it settles |
| `FxBlastSmokeNew` | `#766050` | Ultra: a blast's new smoke |
| `FxBlastSmokeOld` | `#8e847a` | Ultra: its old smoke |
| `FxBlastSootDark` | `#3a322e` | Ultra: its soot |
| `FxBlastHalo` | `#ffdea0` | Ultra: the glow round it |
| `FxBlastRingHot` | `#ffd696` | Ultra: its ring while hot |
| `FxBlastRingDust` | `#c6b294` | Ultra: its ring of dust |
| `FxFlashCore` | `#fff8d6` | Ultra: a gun's flash, its middle |
| `FxFlashSheath` | `#ffb046` | Ultra: the sheath round that |
| `FxFlashBurst` | `#ff8828` | Ultra: the burst |
| `FxFlashJet` | `#ffce78` | Ultra: the jet forward |
| `FxFlashWhite` | `#fffdf4` | Ultra: its white heart |
| `FxFlashGlow` | `#ffba68` | Ultra: its glow on the ground |
| `FxFlashKicked` | `#b2a080` | Ultra: the dust it kicks up |
| `FxFireOuter` | `#e84e14` | Ultra: a fire's outside |
| `FxFireMiddle` | `#ff9c2e` | Ultra: a fire's middle |
| `FxFireCore` | `#ffeca8` | Ultra: a fire's core |
| `FxFireHalo` | `#ff822c` | Ultra: the glow round a fire |

### Smoke

Used in both looks.

| Key | Built in | What it colours |
| --- | --- | --- |
| `FxSmokeHang` | `#948e88` | Smoke left hanging |
| `FxSmokePill` | `#686462` | A damaged pillbox's smoke |
| `FxSmokePillDead` | `#0c0b0b` | A dead pillbox's smoke |
| `FxSmokeHurtPale` | `#c8c6c2` | The smoke of a tank a little hurt |
| `FxSmokeHurtGrey` | `#605c5a` | Of a tank badly hurt |
| `FxSmokeHurtBlack` | `#2e2c2b` | Of a tank nearly dead |
| `FxBlastSmoke` | `#8c8074` | A blast's smoke |
| `FxBlastSoot` | `#2e2a28` | A blast's soot |
| `FxGunSmoke` | `#cec6ba` | A gun's smoke |
| `FxBurnSmoke` | `#64584e` | A big blast's smoke |
| `FxExhaust` | `#3e3c3c` | A tank's exhaust |
| `FxBillowPale` | `#aca8a2` | A billow of smoke |
| `FxStreamer` | `#b0aaa4` | A big blast's streamers |
| `FxSmokeChimney` | `#c4beb6` | Ultra: chimney smoke (see [Chimney smoke](#chimney-smoke)) |
| `FxPillGunSmoke` | `#bab4aa` | Ultra: the puff out of a pillbox's slit as it fires |
| `FxCraterSmoke` | `#bab2a6` | The thin smoke off a fresh crater |

### Dust and bits thrown about

Used in both looks.

| Key | Built in | What it colours |
| --- | --- | --- |
| `FxDust` | `#b09c76` | Dust a tank or a shell throws up |
| `FxMud` | `#605a3e` | Mud thrown up in swamp |
| `FxGrit` | `#92887c` | Grit off rubble, craters and a road just laid |
| `FxDustRoad` | `#c8c0b0` | Dust off a road or rubble |
| `FxDustEarth` | `#b6a484` | Dust off grass |
| `FxDustFloor` | `#88765a` | Dust off a forest's floor |
| `FxBitsBrick` | `#96604a` | Bits of a wall |
| `FxBitsTimber` | `#b08c5c` | Bits of a tree |
| `FxBitsChips` | `#967042` | Wood chips |
| `FxBitsEarth` | `#685238` | Clods of earth |
| `FxBitsConcrete` | `#9c9890` | Bits of a pillbox or a road |
| `FxBitsMetal` | `#46423e` | Bits of a tank |
| `FxLeafGreen` | `#4c762e` | Leaves knocked off |
| `FxLeafAutumn` | `#a4702c` | Turned leaves knocked off |
| `FxChar` | `#221f1e` | A wreck's burnt black |
| `FxRoadFresh` | `#1c1c20` | The dark of a road just laid |
| `FxChuteCloth` | `#f2f0e6` | The builder's parachute as it falls in round him: its cloth. Match it to your `builder_chute.glb` |
| `FxChuteStripe` | `#e46430` | The stripes between |

### Splashes and wakes

Used in both looks.

| Key | Built in | What it colours |
| --- | --- | --- |
| `FxWake` | `#e8f0f6` | White water and spray off a boat |
| `FxWakeFoam` | `#ecf3f8` | Ultra: a wake's foam |
| `FxSpray` | `#eef6fc` | A splash's spray |
| `FxSplashFoam` | `#e8f2fa` | A splash's foam |
| `FxSplashSpray` | `#eef5fc` | Ultra: a splash's spray |
| `FxSplashMist` | `#e2ecf4` | Ultra: its mist |
| `FxRipple` | `#ecf4fa` | Rings spreading on water |
| `FxRippleTrough` | `#2c4a62` | The water between them |
| `FxBubble` | `#7c8070` | A bubble coming up in a swamp, and its ring (see [A swamp's water](#a-swamps-water)) |

### Marks on the ground

Used in both looks. See the note on track marks below the tables.

| Key | Built in | What it colours |
| --- | --- | --- |
| `TrackGrass` | `#342c1a` | Track marks on grass, below Ultra |
| `TrackSwamp` | `#242016` | In swamp, below Ultra |
| `TrackRubble` | `#423e3a` | On rubble and in craters, below Ultra |
| `Tread` | `#2c2416` | Ultra: the links pressed into the ground |
| `TreadFloor` | `#221c12` | Ultra: the same under trees |
| `TreadGrit` | `#3a3632` | Ultra: on rubble and in craters; also the streak of dust on a road |
| `TreadWet` | `#0e1411` | Ultra: filled with water in swamp |
| `Scorch` | `#2e2a26` | The scorch where a shell burst |
| `ScorchRich` | `#28211a` | Ultra: the same |

### Birds

The game's own gulls and ducks. They are never seen in a skin that sets them: a
skin with any 3D look of its own shows only the gulls and ducks it gives files
for, and those files keep their own colours (see
[Gulls and ducks](#gulls-and-ducks)).

| Key | Built in | What it colours |
| --- | --- | --- |
| `FxGull` | `#e2e4e0` | The game's own gull |
| `FxGullWing` | `#a4aaae` | Its wings |
| `FxDuck` | `#584e40` | The game's own duck |
| `FxDuckHead` | `#48463a` | Its head |

### The plain look's small things

Used by the plain look. Each also shifts with the `[Scene3d]` colour of what it
stands on: `Grass`, `Swamp`, `Rock`, `Roof`, `ForestFloor` or `Wall`.

| Key | Built in | What it colours |
| --- | --- | --- |
| `PlainTuftLow` | `#386a2c` | A grass tuft's foot |
| `PlainTuftTip` | `#9cc45c` | Its tips |
| `PlainReedLow` | `#546432` | A reed's foot |
| `PlainReedTip` | `#969654` | Its tips |
| `PlainStone` | `#8a867e` | A stone |
| `PlainPetalWhite` | `#f4f0e2` | White flowers |
| `PlainPetalYellow` | `#f0d660` | Yellow flowers |
| `PlainPetalMauve` | `#b096d6` | Mauve flowers |
| `PlainVent` | `#96948e` | A vent on a roof |
| `PlainSkylight` | `#68747c` | A skylight on a roof |
| `PlainPanel` | `#a08060` | A panel on a roof |
| `PlainFloor` | `#346832` | A forest's floor |
| `PlainBlockBrick` | `#966850` | Broken blocks on rubble: brick |
| `PlainBlockStone` | `#9c968e` | Broken blocks: stone |
| `PlainBlockDark` | `#766458` | Broken blocks: dark |
| `CliffLip` | `#e8e2c4` | The pale lip of a cliff |

### Shores

Used by the miniature look.

| Key | Built in | What it colours |
| --- | --- | --- |
| `RockFoam` | `#ffffff` | White water round a rock in the water |
| `ShoreRock` | `#a29d92` | The rocks along a shore |
| `ShoreRockCool` | `#7d7a72` | Their cooler side |

### The palette's numbers

These set how strong the miniature look's colours, light, dust and shine are.
The four `Water` numbers also act on Ultra's water in the plain look. Most are
shares from 0 to 1. Nothing holds them to a range, so change them a little at a
time. A number must be written as plain digits; `LightKey` and `LightFill` take
three numbers, red, green and blue, with commas between.

| Number | Built in | What it sets |
| --- | --- | --- |
| `Ceiling` | `0.45` | The strongest colour any scenery may have, 0 grey to 1 pure colour |
| `ValueTop` | `0.78` | The brightest any scenery colour may be |
| `ValueFloor` | `0.07` | The darkest it may be |
| `GreenTop` | `88.0` | The bluest a green may be, as a hue in degrees (60 yellow, 120 pure green) |
| `GreenKeep` | `0.4` | How much of what lies past `GreenTop` is kept |
| `WaterSky` | `0.42` | The least share of the sky water reflects, however steeply you look into it |
| `WaterSkyColour` | `0.6` | How much of the sky's colour that reflection keeps |
| `WaterGlint` | `0.6` | How strong the sun's glint on water is |
| `WaterCaps` | `1.0` | How strong the white flecks on open sea are |
| `FinishRough` | `0.8` | How matt everything but water is at least, 0 a mirror to 1 chalk |
| `FinishMetal` | `0.25` | The most any surface counts as bare metal |
| `FinishShine` | `0.45` | How much of its shine a surface shows |
| `FinishWet` | `0.55` | How much shine wet ground keeps |
| `DustModel` | `0.36` | How much of a model's foot takes `DustColour` |
| `DustModelHigh` | `0.12` | How high up a model that dust has faded out, in squares |
| `DustWall` | `0.38` | How much of the foot of a wall, a trunk or a rock takes `DustColour` |
| `DustWallHigh` | `0.14` | How high up that has faded out, in squares |
| `DustSpare` | `0.55` | A colour this strong or stronger, such as a team's, takes no dust |
| `LightShadow` | `0.16` | How much of the sun a shadow keeps, so that shadows are soft |
| `SkyColour` | `0.72` | How much of their strength of colour the sky and the haze keep (see `PaletteSky` in [The look of the world](#the-look-of-the-world)) |
| `GradeColour` | `-0.04` | How much strength of colour is added to the finished picture's middle tones; below 0 takes some away |
| `LightKey` | `1.1, 1.0, 0.84` | The sunlight's colour and strength |
| `LightFill` | `0.97, 0.99, 1.04` | The skylight's colour and strength |

**How long track marks last.** At High and up a tank's track marks last by the
ground they are on: minutes on grass, swamp, rubble and a crater's earth. A tank
on a road leaves a streak of dust that is gone in a few seconds. You change how
the marks look by naming their colours; how long they last and how many are kept
is the game's own.

**Light from explosions.** At High and up an explosion and a gun's flash light
the ground, the walls and whatever stands round them for as long as they show, and
at Ultra a fire and a hot shell do too. That light is the game's own warm colour
and nothing in a skin changes it.

## Trying and checking a 3D skin

### Picking it

Choose the skin in Settings, either in the **Skin** list on the **3D
Renderer** tab or on the **Skin** tab, where a small 3D view turns round the skin
you have marked in the list. Its 3D parts are used from the next picture the 3D
view draws. After you change a file, pick another skin and then yours again to
have it read again: picking the skin that is already chosen does nothing.

**In the 2D view too.** With the setting
[Use the 3D skin in the 2D view](SKINS.md#your-3d-skin-in-the-2d-view) on, the
2D view is drawn with your 3D skin from straight above, so look at your models
from there as well.

### Trying it without picking it

Set the environment variable `WINBOLO_DEBUG_SKIN3D` to a skin folder, or to a
`.wsf` or `.zip`, and start the game from there. Its 3D models, ground and sky
images and `[Scene3d...]` sections are used in place of the chosen skin's in
every 3D view: the game's, the menu's background game's, the Log Viewer's and
the map editor's. The 2D art and sounds stay the chosen skin's. It does not have
to be in the skins folder. For example, on Linux or macOS:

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

### Checking with SkinCheck

`SkinCheck` reads a skin the way the game does and lists every model, image and
key it uses, changes or refuses, without starting the game. It names misspelt
keys and values that do not read, which the game itself does not. See
[Checking a skin](SKINS.md#checking-a-skin) for how to build and run it.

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
one of the limits in [What the game reads](#what-the-game-reads) or
[Textures](#textures), its image does not read, or it is not the right size (see
[The size rule](#the-size-rule)). A refused tree leaves only its own kind built
in. A refused explosion stage leaves every stage built in, and a refused
`pill_00.glb` every pillbox stage. A building piece or ground cover model is
used up to the first of its numbered files that is missing or refused.

## What a 3D skin cannot change

- **How anything moves or plays.** A skin is how things look. A shell starts,
  flies and hits the same with every skin.
- **The shape of hills, bridges and cliffs.** You can change their colours and
  images, make roads, shores and craters square
  ([Square tiles](#square-tiles-roads-bridges-craters-and-water)), and set how
  deep the water is ([Water](#water)), but there is no model file for a bridge
  or a cliff.
- **How high a building is, and which squares are building.** Its shape on each
  square is yours: see [Building pieces](#building-pieces).
- **The shapes of the clouds and of the other effects**: dust, exhaust and smoke
  puffs, fire, splashes, rings on water, wakes, sparks, flying bits of wall and
  tree, the scaffolding round a building going up, and the beam of light over a
  base. You can change their colours ([The palette](#the-palette)), where some
  of them come from
  ([Where things go on your models](#where-things-go-on-your-models)), and turn
  some off
  ([Small things that happen in the world](#small-things-that-happen-in-the-world)).
  The shell, the explosion and the birds are models you can replace.
- **The aerial's own look.** You can move it or leave it off.
- **A sun that moves.** You choose where the light comes from and where the sun
  and the moon stand (`SunBearing`, `SunHeight`, `SkyMarkBearing` and the rest:
  see [The sky](#the-sky)), but they stay there.
- **The markers on the ground and the names over tanks**: the gunsight, the square
  under the cursor, the labels.
- **The colours the game gives each side.**
- **The player's settings.** Blur is only recommended
  ([Blur and the tilt-shift look](#blur-and-the-tilt-shift-look)), and the
  quality, the camera and the flags are the player's. `Grid` is the one setting
  a skin can decide.
- **Ground cover taller than 0.30 squares**, or so thick it would hide a tank: see
  [Ground cover](#ground-cover).

## Key index

Every key the 3D view reads from `skin.ini`. The key's name is a link to where
it is explained. "Not given" is what you get when you leave the key out. How to
write each kind of value is under
[The sections of skin.ini](#the-sections-of-skinini).

The `[Skin]` section (the name, author and notes) and the 2D sections are in
[Making a WinBolo skin](SKINS.md#skinini).

### The `[Scene3d]` section

| Key | Values | Not given |
| --- | --- | --- |
| [`SkyTop`](#colours) | colour | From `Haze`, deeper and bluer |
| [`SkyHorizon`](#colours) | colour | As `Haze` |
| [`Clouds`](#colours) | colour | `#ffffff` |
| [`FarSea`](#colours) | colour | `#1a478a` |
| [`Sun`](#colours) | colour | `#999999` |
| [`SkyLight`](#colours) | colour | `#808080` |
| [`Shadow`](#colours) | 0 to 1 | 0.75 |
| [`Haze`](#colours) | colour | `#9ebddb` |
| [`HazeDistance`](#colours) | 0.25 to 1.5 | 1 |
| [`River`](#colours) | colour | `#3a84ba` |
| [`DeepSea`](#colours) | colour | `#143a7c` |
| [`Foam`](#colours) | colour | `#ffffff` |
| [`Shore`](#colours) | colour | `#b8aa7a` |
| [`RiverBed`](#colours) | colour | `#687660` |
| [`SeaBed`](#colours) | colour | `#223654` |
| [`SeaDots`](#water) | colour | No dots |
| [`Grass`](#colours) | colour | `#689846` |
| [`Swamp`](#colours) | colour | `#5c7e5c` |
| [`Rubble`](#colours) | colour | `#847664` |
| [`Crater`](#colours) | colour | `#7c684c` |
| [`CraterFloor`](#colours) | colour | `#46382c` |
| [`CraterRim`](#colours) | colour | `#ac946c` |
| [`Road`](#colours) | colour | `#565a62` |
| [`RoadLines`](#colours) | colour | `#d6d0b6` |
| [`Paving`](#colours) | colour | `#74706a` |
| [`Kerb`](#colours) | colour | `#bab6aa` |
| [`BasePad`](#colours) | colour | `#aaa696` |
| [`ForestFloor`](#colours) | colour | `#3e6834` |
| [`ForestShade`](#colours) | colour | `#1a3a24` |
| [`Rock`](#colours) | colour | `#a89884` |
| [`RockFoot`](#colours) | colour | `#3e3834` |
| [`Earth`](#colours) | colour | `#745e44` |
| [`Wall`](#colours) | colour | `#ac7052` |
| [`WallFoot`](#colours) | colour | `#704e3e` |
| [`WallTop`](#colours) | colour | `#ccc0aa` |
| [`Roof`](#colours) | colour | `#c09c74` |
| [`HalfWall`](#colours) | colour | `#92644c` |
| [`HalfWallTop`](#colours) | colour | `#a8927c` |
| [`BridgeEdge`](#colours) | colour | `#a8a49a` |
| [`BridgeRail`](#colours) | colour | `#cec8ba` |
| [`BridgePier`](#colours) | colour | `#706c66` |
| [`Remembered`](#colours) | colour | `#969eb0` |
| [`Unseen`](#colours) | colour | `#2c323a` |
| [`GrassRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 2 |
| [`SwampRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 2 |
| [`RubbleRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 2 |
| [`CraterRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 2 |
| [`ForestFloorRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 2 |
| [`ShoreRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 2 |
| [`RockRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 2 |
| [`RoadRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 1 |
| [`PavingRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 1 |
| [`KerbRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 1 |
| [`BasePadRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 1 |
| [`WallRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 1 |
| [`WallTopRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 1 |
| [`RoofRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 1 |
| [`HalfWallRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 0.5 |
| [`HalfWallTopRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 0.5 |
| [`BridgeDeckRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 1 |
| [`BridgeRailRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 1 |
| [`BridgePierRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 1 |
| [`RoadSolidRepeat`](#how-often-an-image-repeats) | 0.125 to 16 | 1 |
| [`TankMuzzleHeight`](#where-things-go-on-your-models) | 0 to 0.6 | 0.34 |
| [`TankMuzzleAhead`](#where-things-go-on-your-models) | -0.8 to 0.8 | 0.5 |
| [`TankAerial`](#where-things-go-on-your-models) | `0` or `1` | 1 |
| [`TankAerialRight`](#where-things-go-on-your-models) | -0.5 to 0.5 | -0.13 |
| [`TankAerialAhead`](#where-things-go-on-your-models) | -0.8 to 0.8 | -0.29 |
| [`TankAerialFoot`](#where-things-go-on-your-models) | 0 to 0.6 | 0.295 |
| [`TankExhaust`](#where-things-go-on-your-models) | `0` or `1` | 1 |
| [`TankExhaustRight`](#where-things-go-on-your-models) | -0.5 to 0.5 | 0.11 |
| [`TankExhaustAhead`](#where-things-go-on-your-models) | -0.8 to 0.8 | -0.42 |
| [`TankExhaustHeight`](#where-things-go-on-your-models) | 0 to 0.6 | 0.34 |
| [`TankSmokeAhead`](#where-things-go-on-your-models) | -0.8 to 0.8 | -0.32 |
| [`TankSmokeHeight`](#where-things-go-on-your-models) | 0 to 0.6 | 0.34 |
| [`BoatDeckHeight`](#where-things-go-on-your-models) | 0 to 0.3 | 0.12 |
| [`BaseBeamFoot`](#where-things-go-on-your-models) | 0 to 1 | 0.03 |
| [`TankFlagScale`](#the-flag-on-a-tanks-aerial) | 0.25 to 3 | 1 |
| [`NorthMark`](#the-sky) | colour | The `Sun` colour, warmed; white for an image |
| [`NorthMarkSize`](#the-sky) | 0.5 to 12 | 2.4 |
| [`NorthMarkGlow`](#the-sky) | 0 to 3 | 0.35 |
| [`SouthMark`](#the-sky) | colour | About `#dbe5ff`; white for an image |
| [`SouthMarkSize`](#the-sky) | 0.5 to 12 | 2 |
| [`SouthMarkGlow`](#the-sky) | 0 to 3 | 0.25 |
| [`SkyMarkHeight`](#the-sky) | 1 to 85 | 2.6 |
| [`NorthMarkHeight`](#the-sky) | 1 to 85 | As `SkyMarkHeight` |
| [`SouthMarkHeight`](#the-sky) | 1 to 85 | As `SkyMarkHeight` |
| [`SkyBrightening`](#the-sky) | 0 to 0.5 | 0.15 |
| [`CloudsEast`](#the-sky) | 0 to 1 | 0.85 |
| [`CloudsSouth`](#the-sky) | 0 to 1 | 0 |
| [`SunBearing`](#the-sky) | 0 to 360 | 325, the north-west |
| [`SunHeight`](#the-sky) | 10 to 85 | 53 |
| [`SunCurve`](#the-sky) | 1 to 4 | 1 |
| [`SkyMarkBearing`](#the-sky) | 0 to 360 | 0, the sun due north |
| [`SkyBearing`](#the-sky) | 0 to 360 | 0 |
| [`Look`](#the-look-of-the-world) | `Plain`, `Miniature` | `Plain` |
| [`FocusBlur`](#blur-and-the-tilt-shift-look) | `TopAndBottom`, `Off`, `Depth`, `Band`, `Close` | Nothing is recommended |
| [`FocusBlurStrength`](#blur-and-the-tilt-shift-look) | 0 to 2 | Nothing is recommended |
| [`SightBlur`](#blur-and-the-tilt-shift-look) | 0 to 2 | Nothing is recommended |
| [`SightDim`](#blur-and-the-tilt-shift-look) | 0 to 1 | Nothing is recommended |
| [`WallMaterial`](#materials-of-the-miniature-look) | `Brick`, `Render`, `Plain` | `Brick` |
| [`RoofMaterial`](#materials-of-the-miniature-look) | `Tiles`, `Plain` | `Tiles` |
| [`FlatRoofMaterial`](#materials-of-the-miniature-look) | `Felt`, `Plain` | `Felt` |
| [`StoneMaterial`](#materials-of-the-miniature-look) | `Stone`, `Plain` | `Stone` |
| [`RoadMaterial`](#materials-of-the-miniature-look) | `Asphalt`, `Plain` | `Asphalt` |
| [`PavingMaterial`](#materials-of-the-miniature-look) | `Slabs`, `Plain` | `Slabs` |
| [`DeckMaterial`](#materials-of-the-miniature-look) | `Planks`, `Plain` | `Planks` |
| [`PaletteSky`](#the-look-of-the-world) | `On`, `Off` | On in the miniature look, off in the plain look |
| [`Trees`](#which-trees-stand-where) | `Plain`, `Firs` | `Firs` in the miniature look, `Plain` in the plain look |
| [`BuilderLanding`](#how-the-builder-lands) | `Canopy`, `Hover` | `Canopy` |
| [`BaseFlagDeadLowered`](#a-dead-bases-flag) | `On`, `Off` | `On` |
| [`CraterSmoke`](#small-things-that-happen-in-the-world) | `On`, `Off` | `On` |
| [`BoatSplash`](#small-things-that-happen-in-the-world) | `On`, `Off` | `On` |
| [`RoadSettle`](#small-things-that-happen-in-the-world) | `On`, `Off` | `On` |
| [`ShoreBand`](#the-shore) | `On`, `Off` | On in the plain look, off in the miniature look |
| [`ShoreBandStrength`](#the-shore) | 0 to 2 | 1 |
| [`SeaDotsShallow`](#water) | 0 to 2.5 | At the surface |
| [`SeaDotsDeep`](#water) | 0 to 2.5 | At the surface |
| [`WaterOpacity`](#water) | 0.05 to 0.93 | 0.93, or 0.75 with [`[Scene3d]` changing nothing](#the-built-in-deep-sea) |
| [`SeaBedDepth`](#water) | 0.05 to 8 | 0.55 with `WaterTile=On`, else 0.27 |
| [`RiverBedDepth`](#water) | 0.05 to 8 | 0.20 |
| [`SeaDrop`](#water) | 0 to 1 | 0 |
| [`WaterAbsorption`](#water) | 0.01 to 8 | Nothing darkens, or 4 with [`[Scene3d]` changing nothing](#the-built-in-deep-sea) |
| [`WaterAbyss`](#water) | colour | A dark navy, with `WaterAbsorption` |
| [`RiverBedDark`](#water) | colour | A plain bed in `RiverBed` |
| [`RiverBedSpeck`](#water) | colour | As `RiverBedDark` |
| [`RiverAbsorption`](#water) | 0.01 to 8 | No darkening |
| [`RiverOpacity`](#water) | 0.05 to 1 | As `WaterOpacity` (0.93 if that is left out) |
| [`RiverEdge`](#water) | 0 to 1 | 0 |
| [`RiverBankWet`](#water) | 0 to 1 | 1 |
| [`BankSteps`](#water) | 0 to 16 | 0 |
| [`BankSlope`](#water) | 0.18 to 1 | A square foot, 0.18 out |
| [`WaterRipples`](#water) | 0 to 1 | 1 |
| [`WaterBlotches`](#water) | 0 to 1 | 1 |
| [`WaterGrid`](#the-grid) | `On`, `Off` | `On` (never in the miniature look) |
| [`HorizonSea`](#the-sea-at-the-horizon) | `On`, `Off` | `Off` |
| [`RoofGrid`](#the-grid) | `On`, `Off` | `On` |
| [`Grid`](#the-grid) | `Off`, `On`, `Light` | The player's setting decides |
| [`RoadTile`](#square-tiles-roads-bridges-craters-and-water) | `On`, `Off` | `Off` |
| [`BridgePosts`](#square-tiles-roads-bridges-craters-and-water) | `On`, `Off` | `Off` |
| [`CraterTile`](#square-tiles-roads-bridges-craters-and-water) | `On`, `Off` | `Off` |
| [`WaterTile`](#square-tiles-roads-bridges-craters-and-water) | `On`, `Off` | `Off` |
| [`ShoreTile`](#square-tiles-roads-bridges-craters-and-water) | `On`, `Off` | `Off` |
| [`SeaDotsFlat`](#water) | `On`, `Off` | `Off` |
| [`WallBricks`](#bricks-that-run-on-from-piece-to-piece) | `On`, `Off` | `Off` |
| [`BuildWork`](#small-things-that-happen-in-the-world) | `On`, `Off` | `On` |
| [`TreePlanting`](#which-trees-stand-where) | `Mixed`, `Single`, `Tile` | `Mixed` |
| [`PillPickUp`](#small-things-that-happen-in-the-world) | `On`, `Off` | `On` |
| [`BaseRise`](#small-things-that-happen-in-the-world) | `On`, `Off` | `Off` |
| [`RevealSpeed`](#fog-of-war-how-fast-ground-lights-up-and-dims) | 0.25 to 10 | 1 |

### The `[Scene3dPalette]` section

Numbers here have no fixed range. The built-in value is used where a key is not
given.

| Key | Values | Not given |
| --- | --- | --- |
| [`Grass`](#grass-and-earth) | colour | `#5f6a3a` |
| [`GrassLight`](#grass-and-earth) | colour | `#8a8a4e` |
| [`GrassShade`](#grass-and-earth) | colour | `#414a2b` |
| [`GrassDry`](#grass-and-earth) | colour | `#a6965c` |
| [`Soil`](#grass-and-earth) | colour | `#5b4a36` |
| [`SoilDark`](#grass-and-earth) | colour | `#3b3127` |
| [`Litter`](#grass-and-earth) | colour | `#6e5a3e` |
| [`Dust`](#grass-and-earth) | colour | `#8a7556` |
| [`Sand`](#grass-and-earth) | colour | `#ab9c7c` |
| [`Reed`](#grass-and-earth) | colour | `#6a6a40` |
| [`SwampMud`](#grass-and-earth) | colour | `#4a4636` |
| [`SwampWater`](#grass-and-earth) | colour | `#2c3029` |
| [`Burnt`](#grass-and-earth) | colour | `#4a3e32` |
| [`Char`](#grass-and-earth) | colour | `#26221e` |
| [`Moss`](#grass-and-earth) | colour | `#6e7442` |
| [`Ash`](#grass-and-earth) | colour | `#968e80` |
| [`Stone`](#stone-roads-and-buildings) | colour | `#7d7a72` |
| [`StoneLight`](#stone-roads-and-buildings) | colour | `#a29d92` |
| [`Concrete`](#stone-roads-and-buildings) | colour | `#8e8a80` |
| [`Rubble`](#stone-roads-and-buildings) | colour | `#7a7064` |
| [`Asphalt`](#stone-roads-and-buildings) | colour | `#55534d` |
| [`Oil`](#stone-roads-and-buildings) | colour | `#3a3834` |
| [`Paving`](#stone-roads-and-buildings) | colour | `#807c74` |
| [`PavingWarm`](#stone-roads-and-buildings) | colour | `#8e826e` |
| [`PavingCool`](#stone-roads-and-buildings) | colour | `#6e7070` |
| [`LinePaint`](#stone-roads-and-buildings) | colour | `#b3ab92` |
| [`Brick`](#stone-roads-and-buildings) | colour | `#8c6450` |
| [`BrickDark`](#stone-roads-and-buildings) | colour | `#6e5040` |
| [`BrickBuff`](#stone-roads-and-buildings) | colour | `#a08c6e` |
| [`BrickBurnt`](#stone-roads-and-buildings) | colour | `#5c4438` |
| [`Render`](#stone-roads-and-buildings) | colour | `#b2a78f` |
| [`RoofTerracotta`](#stone-roads-and-buildings) | colour | `#9a6c55` |
| [`RoofSlate`](#stone-roads-and-buildings) | colour | `#6b7078` |
| [`RoofFelt`](#stone-roads-and-buildings) | colour | `#5e5c58` |
| [`Glass`](#stone-roads-and-buildings) | colour | `#2e3236` |
| [`GlassGrey`](#stone-roads-and-buildings) | colour | `#383c3c` |
| [`GlassDark`](#stone-roads-and-buildings) | colour | `#222529` |
| [`DoorRed`](#stone-roads-and-buildings) | colour | `#623c32` |
| [`DoorGreen`](#stone-roads-and-buildings) | colour | `#3e4a3a` |
| [`DoorBlue`](#stone-roads-and-buildings) | colour | `#404854` |
| [`Wood`](#stone-roads-and-buildings) | colour | `#6e5a44` |
| [`WoodPale`](#stone-roads-and-buildings) | colour | `#9a8c74` |
| [`Steel`](#stone-roads-and-buildings) | colour | `#5e5f60` |
| [`Rust`](#stone-roads-and-buildings) | colour | `#7a5a44` |
| [`Leaf`](#trees-and-plants) | colour | `#54603a` |
| [`LeafDark`](#trees-and-plants) | colour | `#3b4630` |
| [`LeafLight`](#trees-and-plants) | colour | `#78784a` |
| [`LeafAutumn`](#trees-and-plants) | colour | `#8c7a4e` |
| [`LeafRust`](#trees-and-plants) | colour | `#84604a` |
| [`FlowerPale`](#trees-and-plants) | colour | `#c4bca6` |
| [`FlowerYellow`](#trees-and-plants) | colour | `#b4a266` |
| [`FlowerRed`](#trees-and-plants) | colour | `#946854` |
| [`River`](#water-colours) | colour | `#484c3c` |
| [`RiverShallow`](#water-colours) | colour | `#686850` |
| [`Sea`](#water-colours) | colour | `#3f5a5a` |
| [`SeaShallow`](#water-colours) | colour | `#5d726a` |
| [`SeaFar`](#water-colours) | colour | `#3a5052` |
| [`Foam`](#water-colours) | colour | `#d6d2c6` |
| [`DustColour`](#models-and-dust) | colour | `#8a7556` |
| [`FxFlash`](#explosions-flashes-and-fire) | colour | `#fffad6` |
| [`FxFire`](#explosions-flashes-and-fire) | colour | `#ffa430` |
| [`FxEmber`](#explosions-flashes-and-fire) | colour | `#ce4c1e` |
| [`FxSmoke`](#explosions-flashes-and-fire) | colour | `#96908a` |
| [`FxSoot`](#explosions-flashes-and-fire) | colour | `#4a4646` |
| [`FxDebris`](#explosions-flashes-and-fire) | colour | `#3a322c` |
| [`FxRing`](#explosions-flashes-and-fire) | colour | `#ffecbe` |
| [`FxMuzzleHot`](#explosions-flashes-and-fire) | colour | `#fffce0` |
| [`FxMuzzleWarm`](#explosions-flashes-and-fire) | colour | `#ffbe46` |
| [`FxFlameCore`](#explosions-flashes-and-fire) | colour | `#ffec96` |
| [`FxFlame`](#explosions-flashes-and-fire) | colour | `#ff9628` |
| [`FxFlameTip`](#explosions-flashes-and-fire) | colour | `#e8541a` |
| [`FxSparkHot`](#explosions-flashes-and-fire) | colour | `#fff6c8` |
| [`FxSparkWarm`](#explosions-flashes-and-fire) | colour | `#ffb03c` |
| [`FxHeat0`](#explosions-flashes-and-fire) | colour | `#601808` |
| [`FxHeat1`](#explosions-flashes-and-fire) | colour | `#b0320e` |
| [`FxHeat2`](#explosions-flashes-and-fire) | colour | `#ee641a` |
| [`FxHeat3`](#explosions-flashes-and-fire) | colour | `#ff9a2e` |
| [`FxHeat4`](#explosions-flashes-and-fire) | colour | `#ffd26e` |
| [`FxHeat5`](#explosions-flashes-and-fire) | colour | `#fff8e4` |
| [`FxBlastDust`](#explosions-flashes-and-fire) | colour | `#9c866a` |
| [`FxBlastDustOld`](#explosions-flashes-and-fire) | colour | `#8a7e70` |
| [`FxBlastSmokeNew`](#explosions-flashes-and-fire) | colour | `#766050` |
| [`FxBlastSmokeOld`](#explosions-flashes-and-fire) | colour | `#8e847a` |
| [`FxBlastSootDark`](#explosions-flashes-and-fire) | colour | `#3a322e` |
| [`FxBlastHalo`](#explosions-flashes-and-fire) | colour | `#ffdea0` |
| [`FxBlastRingHot`](#explosions-flashes-and-fire) | colour | `#ffd696` |
| [`FxBlastRingDust`](#explosions-flashes-and-fire) | colour | `#c6b294` |
| [`FxFlashCore`](#explosions-flashes-and-fire) | colour | `#fff8d6` |
| [`FxFlashSheath`](#explosions-flashes-and-fire) | colour | `#ffb046` |
| [`FxFlashBurst`](#explosions-flashes-and-fire) | colour | `#ff8828` |
| [`FxFlashJet`](#explosions-flashes-and-fire) | colour | `#ffce78` |
| [`FxFlashWhite`](#explosions-flashes-and-fire) | colour | `#fffdf4` |
| [`FxFlashGlow`](#explosions-flashes-and-fire) | colour | `#ffba68` |
| [`FxFlashKicked`](#explosions-flashes-and-fire) | colour | `#b2a080` |
| [`FxFireOuter`](#explosions-flashes-and-fire) | colour | `#e84e14` |
| [`FxFireMiddle`](#explosions-flashes-and-fire) | colour | `#ff9c2e` |
| [`FxFireCore`](#explosions-flashes-and-fire) | colour | `#ffeca8` |
| [`FxFireHalo`](#explosions-flashes-and-fire) | colour | `#ff822c` |
| [`FxSmokeHang`](#smoke) | colour | `#948e88` |
| [`FxSmokePill`](#smoke) | colour | `#686462` |
| [`FxSmokePillDead`](#smoke) | colour | `#0c0b0b` |
| [`FxSmokeHurtPale`](#smoke) | colour | `#c8c6c2` |
| [`FxSmokeHurtGrey`](#smoke) | colour | `#605c5a` |
| [`FxSmokeHurtBlack`](#smoke) | colour | `#2e2c2b` |
| [`FxBlastSmoke`](#smoke) | colour | `#8c8074` |
| [`FxBlastSoot`](#smoke) | colour | `#2e2a28` |
| [`FxGunSmoke`](#smoke) | colour | `#cec6ba` |
| [`FxBurnSmoke`](#smoke) | colour | `#64584e` |
| [`FxExhaust`](#smoke) | colour | `#3e3c3c` |
| [`FxBillowPale`](#smoke) | colour | `#aca8a2` |
| [`FxStreamer`](#smoke) | colour | `#b0aaa4` |
| [`FxSmokeChimney`](#smoke) | colour | `#c4beb6` |
| [`FxPillGunSmoke`](#smoke) | colour | `#bab4aa` |
| [`FxCraterSmoke`](#smoke) | colour | `#bab2a6` |
| [`FxDust`](#dust-and-bits-thrown-about) | colour | `#b09c76` |
| [`FxMud`](#dust-and-bits-thrown-about) | colour | `#605a3e` |
| [`FxGrit`](#dust-and-bits-thrown-about) | colour | `#92887c` |
| [`FxDustRoad`](#dust-and-bits-thrown-about) | colour | `#c8c0b0` |
| [`FxDustEarth`](#dust-and-bits-thrown-about) | colour | `#b6a484` |
| [`FxDustFloor`](#dust-and-bits-thrown-about) | colour | `#88765a` |
| [`FxBitsBrick`](#dust-and-bits-thrown-about) | colour | `#96604a` |
| [`FxBitsTimber`](#dust-and-bits-thrown-about) | colour | `#b08c5c` |
| [`FxBitsChips`](#dust-and-bits-thrown-about) | colour | `#967042` |
| [`FxBitsEarth`](#dust-and-bits-thrown-about) | colour | `#685238` |
| [`FxBitsConcrete`](#dust-and-bits-thrown-about) | colour | `#9c9890` |
| [`FxBitsMetal`](#dust-and-bits-thrown-about) | colour | `#46423e` |
| [`FxLeafGreen`](#dust-and-bits-thrown-about) | colour | `#4c762e` |
| [`FxLeafAutumn`](#dust-and-bits-thrown-about) | colour | `#a4702c` |
| [`FxChar`](#dust-and-bits-thrown-about) | colour | `#221f1e` |
| [`FxRoadFresh`](#dust-and-bits-thrown-about) | colour | `#1c1c20` |
| [`FxChuteCloth`](#dust-and-bits-thrown-about) | colour | `#f2f0e6` |
| [`FxChuteStripe`](#dust-and-bits-thrown-about) | colour | `#e46430` |
| [`FxWake`](#splashes-and-wakes) | colour | `#e8f0f6` |
| [`FxWakeFoam`](#splashes-and-wakes) | colour | `#ecf3f8` |
| [`FxSpray`](#splashes-and-wakes) | colour | `#eef6fc` |
| [`FxSplashFoam`](#splashes-and-wakes) | colour | `#e8f2fa` |
| [`FxSplashSpray`](#splashes-and-wakes) | colour | `#eef5fc` |
| [`FxSplashMist`](#splashes-and-wakes) | colour | `#e2ecf4` |
| [`FxRipple`](#splashes-and-wakes) | colour | `#ecf4fa` |
| [`FxRippleTrough`](#splashes-and-wakes) | colour | `#2c4a62` |
| [`FxBubble`](#splashes-and-wakes) | colour | `#7c8070` |
| [`TrackGrass`](#marks-on-the-ground) | colour | `#342c1a` |
| [`TrackSwamp`](#marks-on-the-ground) | colour | `#242016` |
| [`TrackRubble`](#marks-on-the-ground) | colour | `#423e3a` |
| [`Tread`](#marks-on-the-ground) | colour | `#2c2416` |
| [`TreadFloor`](#marks-on-the-ground) | colour | `#221c12` |
| [`TreadGrit`](#marks-on-the-ground) | colour | `#3a3632` |
| [`TreadWet`](#marks-on-the-ground) | colour | `#0e1411` |
| [`Scorch`](#marks-on-the-ground) | colour | `#2e2a26` |
| [`ScorchRich`](#marks-on-the-ground) | colour | `#28211a` |
| [`FxGull`](#birds) | colour | `#e2e4e0` |
| [`FxGullWing`](#birds) | colour | `#a4aaae` |
| [`FxDuck`](#birds) | colour | `#584e40` |
| [`FxDuckHead`](#birds) | colour | `#48463a` |
| [`PlainTuftLow`](#the-plain-looks-small-things) | colour | `#386a2c` |
| [`PlainTuftTip`](#the-plain-looks-small-things) | colour | `#9cc45c` |
| [`PlainReedLow`](#the-plain-looks-small-things) | colour | `#546432` |
| [`PlainReedTip`](#the-plain-looks-small-things) | colour | `#969654` |
| [`PlainStone`](#the-plain-looks-small-things) | colour | `#8a867e` |
| [`PlainPetalWhite`](#the-plain-looks-small-things) | colour | `#f4f0e2` |
| [`PlainPetalYellow`](#the-plain-looks-small-things) | colour | `#f0d660` |
| [`PlainPetalMauve`](#the-plain-looks-small-things) | colour | `#b096d6` |
| [`PlainVent`](#the-plain-looks-small-things) | colour | `#96948e` |
| [`PlainSkylight`](#the-plain-looks-small-things) | colour | `#68747c` |
| [`PlainPanel`](#the-plain-looks-small-things) | colour | `#a08060` |
| [`PlainFloor`](#the-plain-looks-small-things) | colour | `#346832` |
| [`PlainBlockBrick`](#the-plain-looks-small-things) | colour | `#966850` |
| [`PlainBlockStone`](#the-plain-looks-small-things) | colour | `#9c968e` |
| [`PlainBlockDark`](#the-plain-looks-small-things) | colour | `#766458` |
| [`CliffLip`](#the-plain-looks-small-things) | colour | `#e8e2c4` |
| [`RockFoam`](#shores) | colour | `#ffffff` |
| [`ShoreRock`](#shores) | colour | `#a29d92` |
| [`ShoreRockCool`](#shores) | colour | `#7d7a72` |
| [`Ceiling`](#the-palettes-numbers) | number | `0.45` |
| [`ValueTop`](#the-palettes-numbers) | number | `0.78` |
| [`ValueFloor`](#the-palettes-numbers) | number | `0.07` |
| [`GreenTop`](#the-palettes-numbers) | number | `88.0` |
| [`GreenKeep`](#the-palettes-numbers) | number | `0.4` |
| [`WaterSky`](#the-palettes-numbers) | number | `0.42` |
| [`WaterSkyColour`](#the-palettes-numbers) | number | `0.6` |
| [`WaterGlint`](#the-palettes-numbers) | number | `0.6` |
| [`WaterCaps`](#the-palettes-numbers) | number | `1.0` |
| [`FinishRough`](#the-palettes-numbers) | number | `0.8` |
| [`FinishMetal`](#the-palettes-numbers) | number | `0.25` |
| [`FinishShine`](#the-palettes-numbers) | number | `0.45` |
| [`FinishWet`](#the-palettes-numbers) | number | `0.55` |
| [`DustModel`](#the-palettes-numbers) | number | `0.36` |
| [`DustModelHigh`](#the-palettes-numbers) | number | `0.12` |
| [`DustWall`](#the-palettes-numbers) | number | `0.38` |
| [`DustWallHigh`](#the-palettes-numbers) | number | `0.14` |
| [`DustSpare`](#the-palettes-numbers) | number | `0.55` |
| [`LightShadow`](#the-palettes-numbers) | number | `0.16` |
| [`SkyColour`](#the-palettes-numbers) | number | `0.72` |
| [`GradeColour`](#the-palettes-numbers) | number | `-0.04` |
| [`LightKey`](#the-palettes-numbers) | three numbers | `1.1, 1.0, 0.84` |
| [`LightFill`](#the-palettes-numbers) | three numbers | `0.97, 0.99, 1.04` |

### The `[Scene3dBuildings]` section

| Key | Values | Not given |
| --- | --- | --- |
| [`LotSizeMin`](#how-buildings-are-laid-out) | 1 to 8, whole | 1 |
| [`LotSizeMax`](#how-buildings-are-laid-out) | 1 to 8, whole | 4 |
| [`LotSplit`](#how-buildings-are-laid-out) | 1 to 16, whole | 3 |
| [`FlatRoofs`](#how-buildings-are-laid-out) | 0 to 16, whole | 3 |
| [`TankRoofs`](#how-buildings-are-laid-out) | 0 to 16, whole | 1 |
| [`PitchedRoofs`](#how-buildings-are-laid-out) | 0 to 16, whole | 2 |
| [`HutRoofs`](#how-buildings-are-laid-out) | 0 to 16, whole | 2 |
| [`WallRun`](#how-buildings-are-laid-out) | 2 to 9, whole | 5 |
| [`Storeys`](#how-buildings-are-laid-out) | 1 to 4, whole | 2 |
| [`Doors`](#how-buildings-are-laid-out) | 0 to 12, whole | 3 |
| [`Chimneys`](#how-buildings-are-laid-out) | 0 to 12, whole | 3 |
| [`RoofProps`](#how-buildings-are-laid-out) | 0 to 8, whole | 4 |
| [`RubbleSpill`](#how-buildings-are-laid-out) | 0 to 0.45 | 0.15 |
| [`RubbleAmount`](#how-buildings-are-laid-out) | 0 to 3 | 1 |
| [`PieceWeathering`](#weathering) | `On`, `Off` (or `1`, `0`) | `Off` |
| [`PieceWeatheringAmount`](#weathering) | 0 to 1 | 1 |
| [`ChimneySmoke`](#chimney-smoke) | 0 to 1 | 0.25 |
| [`RoofRim`](#the-edge-and-the-tone-of-a-flat-roof) | 0.05 to 0.5 | 0.12 |
| [`RoofTones`](#the-edge-and-the-tone-of-a-flat-roof) | 0 to 1 | 1 |

### The `[Scene3dCover]` section

Each kind has four keys. All are explained under
[How each kind grows](#how-each-kind-grows).

| Density, 0 to 3. Not given: 1 | Size, 0.25 to 2. Not given: 1 | Spread, 0 to 1.5. Not given: 1 | Grounds. Any of `Grass`, `Swamp`, `Forest`, `Rubble`, `Road`, `Crater`, `Paving`, or `None` | Grounds not given |
| --- | --- | --- | --- | --- |
| [`GrassDensity`](#how-each-kind-grows) | [`GrassSize`](#how-each-kind-grows) | [`GrassSpread`](#how-each-kind-grows) | [`GrassGrounds`](#how-each-kind-grows) | Grass |
| [`TuftDensity`](#how-each-kind-grows) | [`TuftSize`](#how-each-kind-grows) | [`TuftSpread`](#how-each-kind-grows) | [`TuftGrounds`](#how-each-kind-grows) | Grass |
| [`FlowerDensity`](#how-each-kind-grows) | [`FlowerSize`](#how-each-kind-grows) | [`FlowerSpread`](#how-each-kind-grows) | [`FlowerGrounds`](#how-each-kind-grows) | Grass |
| [`SeedDensity`](#how-each-kind-grows) | [`SeedSize`](#how-each-kind-grows) | [`SeedSpread`](#how-each-kind-grows) | [`SeedGrounds`](#how-each-kind-grows) | Grass |
| [`DockDensity`](#how-each-kind-grows) | [`DockSize`](#how-each-kind-grows) | [`DockSpread`](#how-each-kind-grows) | [`DockGrounds`](#how-each-kind-grows) | Grass |
| [`WeedDensity`](#how-each-kind-grows) | [`WeedSize`](#how-each-kind-grows) | [`WeedSpread`](#how-each-kind-grows) | [`WeedGrounds`](#how-each-kind-grows) | Rubble, Road, Paving |
| [`StoneDensity`](#how-each-kind-grows) | [`StoneSize`](#how-each-kind-grows) | [`StoneSpread`](#how-each-kind-grows) | [`StoneGrounds`](#how-each-kind-grows) | Grass, Forest, Road, Crater |
| [`BushDensity`](#how-each-kind-grows) | [`BushSize`](#how-each-kind-grows) | [`BushSpread`](#how-each-kind-grows) | [`BushGrounds`](#how-each-kind-grows) | Grass, Forest |
| [`FernDensity`](#how-each-kind-grows) | [`FernSize`](#how-each-kind-grows) | [`FernSpread`](#how-each-kind-grows) | [`FernGrounds`](#how-each-kind-grows) | Forest |
| [`ReedDensity`](#how-each-kind-grows) | [`ReedSize`](#how-each-kind-grows) | [`ReedSpread`](#how-each-kind-grows) | [`ReedGrounds`](#how-each-kind-grows) | Swamp |
| [`TussockDensity`](#how-each-kind-grows) | [`TussockSize`](#how-each-kind-grows) | [`TussockSpread`](#how-each-kind-grows) | [`TussockGrounds`](#how-each-kind-grows) | Swamp |
| [`MossDensity`](#how-each-kind-grows) | [`MossSize`](#how-each-kind-grows) | [`MossSpread`](#how-each-kind-grows) | [`MossGrounds`](#how-each-kind-grows) | Forest, Paving |
| [`LogDensity`](#how-each-kind-grows) | [`LogSize`](#how-each-kind-grows) | [`LogSpread`](#how-each-kind-grows) | [`LogGrounds`](#how-each-kind-grows) | Forest, Swamp |
| [`StickDensity`](#how-each-kind-grows) | [`StickSize`](#how-each-kind-grows) | [`StickSpread`](#how-each-kind-grows) | [`StickGrounds`](#how-each-kind-grows) | Forest |
| [`ClodDensity`](#how-each-kind-grows) | [`ClodSize`](#how-each-kind-grows) | [`ClodSpread`](#how-each-kind-grows) | [`ClodGrounds`](#how-each-kind-grows) | Crater |
