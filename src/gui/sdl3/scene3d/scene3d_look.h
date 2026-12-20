/*
 * Copyright (c) 1998-2026 John Morrison.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

/*********************************************************
 *Name:          Scene3D Look
 *Filename:      scene3d_look.h
 *Purpose:
 *  The colours of the 3D view's world as a skin gives them
 *  in its skin.ini's [Scene3d] section (skin_scene3d.h):
 *  the sky, the light, the haze, the water and the ground.
 *  A look is made from a skin's section, is handed to a
 *  view whole (scene3dViewSetLook), and is put into each
 *  frame and into the ground builder's colours. A look made
 *  from nothing is the built-in one.
 *
 *  Each colour a skin names replaces one the 3D view
 *  decides for itself:
 *    SkyTop      the sky overhead; built in, the haze's
 *                colour made deeper and bluer
 *    SkyHorizon  the sky at the horizon; built in, the haze
 *    Clouds      the clouds; built in, white
 *    FarSea      the sea beyond the map, before the light;
 *                built in, SCENE3D_FAR_SEA_*
 *    Sun, SkyLight, Haze, Shadow and HazeDistance are the
 *                frame's light, ambient light, haze colour,
 *                shadow strength and how far the haze lies,
 *                which the view and each tool set themselves
 *    Foam        multiplies white water; built in, white
 *    Remembered  multiplies remembered ground; built in,
 *                SCENE3D_REMEMBERED_*
 *  and the rest are the ground builder's
 *  (Scene3dGroundColours in scene3d_ground.h). A look also
 *  says how many squares each of the skin's ground images
 *  covers (GrassRepeat and the rest), which the view hands
 *  its drawer with the images, and where on the skin's
 *  models things are put (TankMuzzleHeight and the rest:
 *  Scene3dFixedPoints in scene3d_models.h):
 *    TankMuzzleHeight, TankMuzzleAhead
 *                the muzzle flash; the height is also the
 *                height a shell in flight is drawn at
 *    TankAerial, TankAerialRight, TankAerialAhead,
 *    TankAerialFoot
 *                whether the tank has an aerial and where
 *                its foot is; the aerial keeps its length
 *    TankExhaust, TankExhaustRight, TankExhaustAhead,
 *    TankExhaustHeight
 *                whether the tank puffs exhaust and where
 *                its two pipes are
 *    TankSmokeAhead, TankSmokeHeight
 *                where a damaged tank's smoke rises
 *    BoatDeckHeight
 *                where a tank stands on a boat: tank.glb
 *                put on boat.glb, and the aerial, flash and
 *                smoke of a tank on a boat
 *    BaseBeamFoot
 *                where the beam of light over a base starts
 *    TankFlagScale
 *                how big the flag on a tank's aerial is,
 *                times the look's own
 *  Ahead is minus the model's z. And the sky's way round
 *  (Scene3dGpuFrame.skyFlags), each in place of the
 *  drawer's SCENE3D_SKY_* built-in:
 *    NorthMark, SouthMark
 *                the colour of the mark due north (the sun)
 *                and due south (the moon), or what
 *                multiplies a skin's image for it
 *    NorthMarkSize, SouthMarkSize, NorthMarkGlow,
 *    SouthMarkGlow, SkyMarkHeight, NorthMarkHeight,
 *    SouthMarkHeight
 *                how wide each looks, its glow, how high
 *                both stand and how high each stands
 *    SkyBrightening, CloudsEast
 *                the sky brighter to the north and darker
 *                to the south, and the clouds gathered in
 *                the east
 *  And the look of the world (Look, SCENE3D_STYLE_* in
 *  scene3d_gpu.h): Plain, the built-in, or Miniature, the
 *  painted tabletop model. The quality only decides how much
 *  of a look is drawn. And two choices a look makes that a
 *  skin may make the other way:
 *    PaletteSky  On holds the sky and the haze to the
 *                palette's SkyColour (SCENE3D_FRAME_SKY_HELD),
 *                as the miniature look does; Off does not, in
 *                either look (SCENE3D_FRAME_SKY_FREE)
 *    Trees       Plain, the plain look's round trees, or Firs,
 *                the miniature look's (SCENE3D_TREES_* in
 *                scene3d_ground.h)
 *  And BaseFlagDeadLowered: On, the built-in, lowers a dead
 *  base's flag in its owner's colour until the base comes
 *  back (scene3d_flags.h); Off leaves it up.
 *
 *  No GPU in it, so the unit tests and the tools build it.
 *********************************************************/

#ifndef SCENE3D_LOOK_H
#define SCENE3D_LOOK_H

#include <stdbool.h>
#include <stdint.h>

#include "scene3d_ground.h"
#include "scene3d_gpu.h"
#include "scene3d_models.h"
#include "scene3d_pieces.h"

#ifdef __cplusplus
extern "C" {
#endif

struct SkinScene3d;

typedef struct Scene3dLook {
  /* The SCENE3D_FRAME_* colour flags it sets in a frame, and the colours that
   * go with them, 0..1. */
  uint32_t frameFlags;
  /* The skin's say over the grid (Grid): 1 drawn whatever the player's
   * setting, -1 never drawn, 0 the player's setting. The view does not apply
   * it; its owner does, with scene3dLookGrid. */
  int32_t  grid;
  float    skyTop[3];
  float    skyHorizon[3];
  float    cloudColour[3];
  float    farSea[3];
  float    foamColour[3];
  float    rememberedTint[3];
  /* How much the deepest see-through water hides (WaterOpacity):
   * SCENE3D_LOOK_WATER_OPACITY in the built-in look, and 0, for
   * SCENE3D_WATER_OPACITY, where a skin's section does not give it. */
  float    waterOpacity;
  /* What lies under the deep sea's surface goes towards waterAbyss with
   * depth, waterAbsorption per square (WaterAbsorption, WaterAbyss):
   * SCENE3D_LOOK_WATER_ABSORPTION in the built-in look, and 0, for none,
   * where a skin's section does not give it. */
  float    waterAbsorption;
  float    waterAbyss[3];
  /* A river's bed of dirt (RiverBedDark, RiverBedSpeck): the dark and the
   * fleck, 0..1, where ground.riverDirt says there is one; and how fast the
   * bed darkens, e^-k per square, under a river's surface (RiverAbsorption),
   * 0 for not at all. */
  float    riverBedDark[3];
  float    riverBedSpeck[3];
  float    riverAbsorption;
  /* How much a river's deepest water over a bed of dirt hides
   * (RiverOpacity), 0 for as waterOpacity. */
  float    riverOpacity;
  /* How much less of the water's ripples, glints and blotches show
   * (1 less WaterRipples): 0 as built in, 1 flat. */
  float    waterFlat;
  /* 1 less WaterBlotches: 0 as built in, 1 no blotches. */
  float    waterUnblotched;
  /* RiverEdge; 1 less RiverBankWet; BankSteps. Each 0 as built in. */
  float    riverEdge;
  float    riverBankDry;
  float    riverBankSteps;
  /* The frame's own light, haze and shadow, each put in only when it is
   * given. */
  bool  haveSun, haveSkyLight, haveHaze, haveShadow, haveHazeDistance;
  float sun[3];        /* the frame's lightColour */
  float skyLight[3];   /* its ambient */
  float haze[3];       /* its fogColour and clearColour */
  float shadow;        /* its shadowStrength, 0..1 */
  float hazeDistance;  /* how far its haze lies, times the frame's own */
  /* The ground's colours, the built-in set where the skin names none, and
   * whether they differ from what the ground is built with on its own: where
   * the skin names any, and in the built-in look, whose ground marks what
   * lies under the deep sea (seaBedMark). */
  bool                 haveGround;
  Scene3dGroundColours ground;
  /* How many squares one copy of each surface's image covers
   * (Scene3dGroundSurface), where the skin says; 0 for the built-in
   * scene3dGroundSurfaceRepeat. */
  float                repeat[SCENE3D_SURFACE_COUNT];
  /* Where things are put on the tank, the boat and the base: the built-in
   * models' points, but for those the skin names (TankMuzzleHeight and the
   * rest), which the view hands its entity builder, its skin's models and
   * its base beams. */
  Scene3dFixedPoints   points;
  /* The sky's marks and way round (NorthMark and the rest): the
   * SCENE3D_SKY_* flags it sets in a frame and the values that go with
   * them, as Scene3dGpuFrame has them. */
  uint32_t             skyFlags;
  float                markColour[2][3];
  float                markSize[2];
  float                markGlow[2];
  float                markHeight;
  float                markHeights[2]; /* NorthMarkHeight, SouthMarkHeight */
  float                skyBrightening;
  float                cloudsEast;
  float                cloudsSouth;
  float                markBearing;    /* SkyMarkBearing */
  float                skyBearing;     /* SkyBearing */
  /* SunBearing: the way round the light comes from, when haveSunBearing. */
  bool                 haveSunBearing;
  float                sunBearing;
  /* SunHeight: how high the light comes from, in degrees, when
   * haveSunHeight. */
  bool                 haveSunHeight;
  float                sunHeight;
  /* SunCurve: how sharply the sun's light changes with the way a face
   * looks, when haveSunCurve (Scene3dGpuFrame's sunCurve). */
  bool                 haveSunCurve;
  float                sunCurve;
  /* The look of the world (Look): SCENE3D_STYLE_*, which the view hands
   * its frames, its ground and its models. */
  uint32_t             style;
  /* The miniature look's palette: the built-in one but for the entries the
   * skin's [Scene3dPalette] names, and whether it names any. */
  bool                 havePalette;
  Scene3dPalette       palette;
  /* The miniature look's material for each slot (SCENE3D_MATSLOT_* in
   * scene3d_types.h, WallMaterial and the rest), 0 the built-in. */
  uint8_t              materials[SCENE3D_MATSLOTS];
  /* The rules its buildings are laid out by: the built-in ones but for the
   * entries the skin's [Scene3dBuildings] names, and whether those differ
   * from the built-in. */
  bool                 haveBuildings;
  Scene3dBuildings     buildings;
  /* How its ground cover grows: the built-in ways but for the entries the
   * skin's [Scene3dCover] names, and whether those differ from the
   * built-in. */
  bool                 haveCover;
  Scene3dCover         cover;
  /* Which built-in trees stand in its forests (Trees): SCENE3D_TREES_*, the
   * look's own for SCENE3D_TREES_OWN. */
  uint8_t              trees;
  /* How a builder lands (BuilderLanding): SCENE3D_LANDING_*, which the view
   * hands its entity builder. */
  uint8_t              landing;
  /* A dead base's flag stays up (BaseFlagDeadLowered Off); false, the
   * built-in, lowers it while the base is dead (scene3d_flags.h). */
  bool                 deadFlagsUp;
  /* The small things that happen in the world which the skin turns off
   * (CraterSmoke, BoatSplash, RoadSettle, BuildWork or PillPickUp Off): SCENE3D_ALIVE_* bits,
   * which the view hands its entity builder (scene3dEntitiesSetAliveOffIn).
   * 0, the built-in, turns none off. */
  uint32_t             aliveOff;
  /* A tank on a base rides up on the base model's top (BaseRise On), as it
   * does on the pieces lying on rubble; false, the built-in, keeps it on
   * the ground. The view hands it its entity builder
   * (scene3dEntitiesSetBaseRiseIn). */
  bool                 baseRise;
  /* The wet band and the foam along a shore (ShoreBand): SCENE3D_SHORE_BAND_*,
   * the look's own for SCENE3D_SHORE_BAND_OWN; and how strong they are
   * (ShoreBandStrength), 0 for the built-in 1. scene3dLookShoreBand reads
   * both. */
  uint8_t              shoreBand;
  float                shoreBandStrength;
  /* How many times as fast the ground brightens and dims as it comes into
   * and goes out of sight (RevealSpeed), 0 for the built-in 1. The view
   * runs its reveal's clock that much faster (scene3dRevealStep). */
  float                revealSpeed;
  /* One tree in the middle of every forest square (TreePlanting Single):
   * the view gives the ground and the entity builder its skin's tree slots
   * with SCENE3D_TREE_SINGLE (scene3d_ground.h). */
  bool                 treeSingle;
  /* With treeSingle, each square's tree the kind its 2D forest tile picks
   * (TreePlanting Tile): SCENE3D_TREE_BY_TILE as well. */
  bool                 treeByTile;
} Scene3dLook;

#define SCENE3D_SHORE_BAND_OWN 0
#define SCENE3D_SHORE_BAND_OFF 1
#define SCENE3D_SHORE_BAND_ON  2

/* The wet band and the foam that comes and goes along a shore: how strong a
 * frame of this look draws them at a quality (SCENE3D_QUALITY_*), 0 for not
 * at all, up to 2. The one place that says where they are drawn: at high and
 * ultra quality (with a Custom quality's values, scene3dLookShoreBandOfDetail),
 * in the plain look unless the skin's ShoreBand says Off and
 * in the miniature look only where it says On, as strong as its
 * ShoreBandStrength says (1 where it says nothing). A NULL look is the
 * built-in one. The ground is built for them where this is not 0
 * (scene3dGroundSeenSetShoreBand) and the frame is told how strong
 * (shoreBand in Scene3dGpuFrame). */
float scene3dLookShoreBand(const Scene3dLook *look, uint32_t quality);
/* The same for a quality's values (scene3d_detail.h): a band with the
 * swelling water or with high effects and up. */
struct Scene3dDetail;
float scene3dLookShoreBandOfDetail(const Scene3dLook *look,
                                   const struct Scene3dDetail *detail);

/* The bearing the light comes from, in degrees clockwise from north: north
 * west by north, near the sun's mark due north, with enough of it from the
 * west that a box's sides are not lit alike. The light keeps its height. */
#define SCENE3D_LIGHT_BEARING 325.0f

/* The direction a light travels that comes from bearing (degrees clockwise
 * from north) and falls `down` for each `across` it goes level. */
void scene3dLookLightDir(float bearing, float across, float down,
                         float out[3]);

/* Where a mark in the sky is (SCENE3D_SKY_NORTH or _SOUTH, scene3d_gpu.h)
 * standing height degrees over the horizon: way, unit, from the eye towards
 * it, due north or due south whatever else is given; right, level and unit,
 * across it to the right as an eye facing it sees it; and up, unit, square
 * to both, the way its top is. */
void scene3dLookSkyMarkWay(int mark, float height, float way[3],
                           float right[3], float up[3]);

/* The same, with both marks turned bearing degrees clockwise round the sky
 * (SkyMarkBearing): the north mark then stands that way round from north,
 * the south mark opposite it. 0 is scene3dLookSkyMarkWay. */
void scene3dLookSkyMarkWayAt(int mark, float height, float bearing,
                             float way[3], float right[3], float up[3]);

/* The built-in look's deep sea: how much its deepest water hides, as a
 * skin's WaterOpacity says it, and how fast what lies under it darkens with
 * depth, as WaterAbsorption does. They are the built-in look's alone. A skin
 * whose [Scene3d] section changes the look but does not give them has
 * SCENE3D_WATER_OPACITY and no darkening. */
#define SCENE3D_LOOK_WATER_OPACITY    0.75f
#define SCENE3D_LOOK_WATER_ABSORPTION 4.0f

/* The look with no skin. */
void scene3dLookBuiltIn(Scene3dLook *look);

/* The look a skin's [Scene3d] section gives. NULL, and a section that
 * changes nothing, is scene3dLookBuiltIn. */
void scene3dLookFromSkin(Scene3dLook *look, const struct SkinScene3d *skin);

/* Puts a skin's [Scene3dPalette] section into a look: the built-in palette
 * with each entry the section names in its place. NULL, or a section that
 * names nothing, leaves the built-in palette. */
struct SkinScene3dPalette;
void scene3dLookSetPalette(Scene3dLook *look,
                           const struct SkinScene3dPalette *skin);

/* Puts a skin's [Scene3dBuildings] section into a look: the built-in rules
 * with each entry the section names in their place, held to their ranges.
 * NULL, or a section that names nothing, leaves the built-in rules. */
struct SkinScene3dBuildings;
void scene3dLookSetBuildings(Scene3dLook *look,
                             const struct SkinScene3dBuildings *skin);

/* The rules a look lays its buildings out by, NULL for the built-in ones. */
const Scene3dBuildings *scene3dLookBuildings(const Scene3dLook *look);

/* Puts a skin's [Scene3dCover] section into a look: the built-in ways with
 * each entry the section names in their place, held to their ranges. NULL,
 * or a section that names nothing, leaves the built-in ways. */
struct SkinScene3dCover;
void scene3dLookSetCover(Scene3dLook *look,
                         const struct SkinScene3dCover *skin);

/* How a look's ground cover grows, NULL for the built-in ways. */
const Scene3dCover *scene3dLookCover(const Scene3dLook *look);

/* The palette a look draws in, NULL for the built-in one. */
const Scene3dPalette *scene3dLookPalette(const Scene3dLook *look);

/* Whether a look changes nothing. */
bool scene3dLookIsBuiltIn(const Scene3dLook *look);

/* Whether two looks are the same. */
bool scene3dLookSame(const Scene3dLook *a, const Scene3dLook *b);

/* The ground's colours to build with, NULL for the built-in set. */
const Scene3dGroundColours *scene3dLookGround(const Scene3dLook *look);

/* How many squares one copy of a surface's image covers: the skin's
 * <Surface>Repeat, or the built-in. A NULL look is the built-in; 0 for no
 * surface. */
float scene3dLookRepeat(const Scene3dLook *look, int surface);

/* Whether the grid is drawn with this look, where the player's own setting
 * is `setting`: the skin's Grid where it gives one, the setting where not. */
bool scene3dLookGrid(const Scene3dLook *look, bool setting);

/* Puts a look into a frame that has been filled in as it would be without
 * one: the colours it gives, and in place of the frame's own, the light, the
 * ambient light, the haze's colour (as the clear colour too) and the shadow's
 * strength. A frame's haze is pushed out or drawn in about hazeFrom, the
 * distance from the eye at which the frame measures its haze from: the
 * eye's own distance from what it looks at for the view, which keeps a frame
 * from above as clear of haze as it was. A shadow of 0 is no shadows. A NULL
 * look changes nothing. */
void scene3dLookFrame(const Scene3dLook *look, Scene3dGpuFrame *frame,
                      float hazeFrom);

/* Turns a frame into the black of a player waiting to come back, whom
 * nothing of the world is drawn for: no light, no haze, and the clear colour
 * black where nothing is drawn, with no sky, sun, moon, stars, clouds or sea
 * beyond the map, so the whole picture is black at once, as the ground goes.
 * Called after the look is put in, so a skin's sky goes too. */
void scene3dLookBlackout(Scene3dGpuFrame *frame);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_LOOK_H */
