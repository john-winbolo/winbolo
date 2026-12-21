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
 *Name:          Scene3D Models
 *Filename:      scene3d_models.h
 *Purpose:
 *  Low-poly models of the things on the map, made in code:
 *  untextured, coloured by vertex, sized in map squares.
 *
 *  Every builder appends to the mesh it is given and leaves
 *  what is already there alone. A model stands on y = 0 at
 *  the origin and faces north (-Z); the caller places it
 *  with a model matrix or scene3dMeshAppendAt. The shell and
 *  the explosion are centred on the origin instead, since
 *  they are placed in the air.
 *********************************************************/

#ifndef SCENE3D_MODELS_H
#define SCENE3D_MODELS_H

#include <stdbool.h>
#include <stdint.h>

#include "scene3d_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The palette (scene3d_palette.h) the effects are built in: the
 * explosions, flashes, fire, splashes, sparks, ripples and bow waves, at
 * every quality and in both looks. NULL is the built-in one, which they are
 * built in until it is given. Models built before keep their colours, so a
 * view that gives another builds its effects again. */
struct Scene3dPalette;
void scene3dModelSetPalette(const struct Scene3dPalette *palette);

typedef enum Scene3dModelKind {
  SCENE3D_MODEL_TANK = 0,      /* param: 0 level, or a lean from
                                  scene3dModelTankLeanParam */
  SCENE3D_MODEL_TANK_BOAT,     /* a tank riding a boat; y = 0 is the waterline */
  SCENE3D_MODEL_BOAT,          /* an empty boat; y = 0 is the waterline */
  SCENE3D_MODEL_BUILDER,       /* param: SCENE3D_BUILDER_* pose */
  SCENE3D_MODEL_BUILDER_CHUTE, /* the builder under a parachute */
  SCENE3D_MODEL_PILL,          /* param: damage 0 (whole) .. 15 (dead) */
  SCENE3D_MODEL_BASE,
  SCENE3D_MODEL_TREE,          /* param: variant, any value */
  SCENE3D_MODEL_MINE,
  SCENE3D_MODEL_SHELL,
  SCENE3D_MODEL_EXPLOSION,     /* param: stage 0 (first) .. 7 (last) */
  SCENE3D_MODEL_PUFF,          /* smoke, dust or spray in the colour given.
                                  param: stage 0 (new) ..
                                  SCENE3D_PUFF_STAGES - 1 (nearly gone),
                                  plus SCENE3D_PUFF_SOFT at ultra quality */
  SCENE3D_MODEL_MUZZLE_FLASH,  /* param: stage 0 (just fired) ..
                                  SCENE3D_MUZZLE_FLASH_STAGES - 1 */
  SCENE3D_MODEL_SPLASH,        /* a shell landing in water; y = 0 is the
                                  surface. param: stage as an explosion's */
  SCENE3D_MODEL_FLAME,         /* a tongue of fire standing on y = 0, which
                                  glows. param: 0 .. SCENE3D_FLAME_STAGES - 1,
                                  shown in turn to make it flicker */
  SCENE3D_MODEL_DEBRIS,        /* bits thrown up from the origin in the
                                  colour given. param: stage 0 (just thrown)
                                  .. SCENE3D_DEBRIS_STAGES - 1 (landed) */
  SCENE3D_MODEL_RIPPLE,        /* a ring of white water spreading, y = 0
                                  the surface, its outer edge about a
                                  square from the origin: the caller
                                  scales it as it spreads. param: stage 0
                                  .. SCENE3D_RIPPLE_STAGES - 1, as it
                                  fades, plus SCENE3D_RIPPLE_GENTLE for a
                                  fainter one */
  SCENE3D_MODEL_WRECK,         /* what is left of a tank. param: 0 whole,
                                  or SCENE3D_WRECK_HULL and
                                  SCENE3D_WRECK_TOP for the two halves a
                                  tank that blew up with a fireball breaks
                                  into */
  SCENE3D_MODEL_SCAFFOLD,      /* boarding round something being built.
                                  param: SCENE3D_SCAFFOLD_* bits */
  SCENE3D_MODEL_SPARKS,        /* sparks off a hammer, which glow. param:
                                  stage 0 (struck) ..
                                  SCENE3D_SPARK_STAGES - 1 */
  SCENE3D_MODEL_AERIAL,        /* a piece of a tank's aerial. param: see
                                  scene3dModelAerial */
  SCENE3D_MODEL_BIRD,          /* a small bird in flight, centred on the
                                  origin. param: see scene3dModelBird */
  SCENE3D_MODEL_COUNT
} Scene3dModelKind;

#define SCENE3D_TANK_LENGTH        0.8f  /* hull, front to back */
#define SCENE3D_TANK_WIDTH         0.62f
#define SCENE3D_TANK_HEIGHT        0.40f /* to the turret roof */
#define SCENE3D_TANK_MUZZLE_HEIGHT 0.34f /* the barrel's centre line */
#define SCENE3D_BOAT_DECK_HEIGHT   0.12f /* where a tank stands on a boat */
#define SCENE3D_PILL_HEIGHT        0.5f  /* an undamaged pillbox's wall */
#define SCENE3D_PILL_DAMAGE_MAX    15
#define SCENE3D_TREE_VARIANTS      4
/* The most kinds of tree a forest may have: the built-in four, or a skin's
 * trees up to ten, each of the rest built in (scene3d_skin.h, Trees). */
#define SCENE3D_TREE_SLOTS         10
#define SCENE3D_EXPLOSION_STAGES   8
#define SCENE3D_PUFF_STAGES        6
#define SCENE3D_MUZZLE_FLASH_STAGES 3
#define SCENE3D_FLAME_STAGES       4
#define SCENE3D_DEBRIS_STAGES      6
#define SCENE3D_RIPPLE_STAGES      16
#define SCENE3D_RIPPLE_GENTLE      SCENE3D_RIPPLE_STAGES
#define SCENE3D_RIPPLE_PARAMS      (2 * SCENE3D_RIPPLE_STAGES)
/* A bubble swelling up out of a swamp's standing water before it bursts:
 * a low dome a unit across, y = 0 the surface, which the caller scales.
 * param SCENE3D_RIPPLE_BUBBLE plus its stage, 0 (just showing) ..
 * SCENE3D_BUBBLE_STAGES - 1 (full, about to burst). */
#define SCENE3D_BUBBLE_STAGES      4
#define SCENE3D_RIPPLE_BUBBLE      SCENE3D_RIPPLE_PARAMS
#define SCENE3D_SPARK_STAGES       3
#define SCENE3D_BIRD_FLAPS         4 /* wing beat: up, level, down, level */
#define SCENE3D_BIRD_FADES         4 /* solid, then thinner and thinner */
#define SCENE3D_BIRD_PARAMS        (SCENE3D_BIRD_FLAPS * SCENE3D_BIRD_FADES)
/* The bird's param for the bird as a skin's file has it: see
 * scene3dModelBird. */
#define SCENE3D_BIRD_REST          SCENE3D_BIRD_PARAMS
/* The birds about the water, each a run of params on from the rest bird:
 * a gull (pale, its wings grey) and a duck (brown, its head darker), each
 * flying by beat and fade as the forest's bird is, and a duck sitting on
 * the water with its wings folded. */
#define SCENE3D_BIRD_GULL          (SCENE3D_BIRD_REST + 1)
#define SCENE3D_BIRD_DUCK          (SCENE3D_BIRD_GULL + SCENE3D_BIRD_PARAMS)
#define SCENE3D_BIRD_SITTING       (SCENE3D_BIRD_DUCK + SCENE3D_BIRD_PARAMS)
/* The gull and the flying duck as a skin's files have them (gull.glb and
 * duck.glb), as SCENE3D_BIRD_REST is the forest's bird: solid, wings level
 * and named. The sitting duck's file (duck_sitting.glb) is
 * SCENE3D_BIRD_SITTING itself. */
#define SCENE3D_BIRD_GULL_REST     (SCENE3D_BIRD_SITTING + 1)
#define SCENE3D_BIRD_DUCK_REST     (SCENE3D_BIRD_GULL_REST + 1)
#define SCENE3D_BIRD_ALL_PARAMS    (SCENE3D_BIRD_DUCK_REST + 1)
/* Scaffold params. A course is a ring of boards SCENE3D_SCAFFOLD_COURSE tall
 * standing on y = 0, SCENE3D_SCAFFOLD_HALF out from the middle each way (a
 * whole square and a little over, round a wall); with SCENE3D_SCAFFOLD_SMALL
 * it is SCENE3D_SCAFFOLD_SMALL_HALF, round a pillbox. SCENE3D_SCAFFOLD_SHADE
 * is a course of darker boards, so that courses stacked one on another can be
 * told apart. SCENE3D_SCAFFOLD_TOP is the boarded top laid over the courses
 * instead: SCENE3D_SCAFFOLD_DECK thick, with a post standing up at each
 * corner; with SCENE3D_SCAFFOLD_SMALL it is the posts alone, so that a
 * pillbox shows from above. */
#define SCENE3D_SCAFFOLD_SHADE      1
#define SCENE3D_SCAFFOLD_TOP        2
#define SCENE3D_SCAFFOLD_SMALL      4
#define SCENE3D_SCAFFOLD_PARAMS     8
#define SCENE3D_SCAFFOLD_COURSE     0.125f
#define SCENE3D_SCAFFOLD_DECK       0.03f
#define SCENE3D_SCAFFOLD_HALF       0.53f
#define SCENE3D_SCAFFOLD_SMALL_HALF 0.42f
/* A builder on foot. */
#define SCENE3D_BUILDER_STAND      0
#define SCENE3D_BUILDER_WALK_A     1 /* left foot forward */
#define SCENE3D_BUILDER_WALK_B     2 /* right foot forward */
#define SCENE3D_BUILDER_WORK_A     3 /* hammer up */
#define SCENE3D_BUILDER_WORK_B     4 /* hammer down */
#define SCENE3D_BUILDER_POSES      5
/* How a builder comes down to the ground (BuilderLanding in a skin's
 * [Scene3d], scene3dEntitiesSetLandingIn): under his parachute, or on a
 * craft that hovers down, sets him on the ground and rises away. */
#define SCENE3D_LANDING_CANOPY     0
#define SCENE3D_LANDING_HOVER      1
/* The small things that happen in the world which a skin may turn off in
 * its [Scene3d], a bit each (scene3dEntitiesSetAliveOffIn): a fresh
 * crater's smoke (CraterSmoke), and the splashes of a boat taken or left
 * and of a tank going down in deep water (BoatSplash), and a road just
 * laid settling (RoadSettle). */
#define SCENE3D_ALIVE_CRATER_SMOKE 0x01u
#define SCENE3D_ALIVE_SPLASHES     0x02u
#define SCENE3D_ALIVE_ROAD_SETTLE  0x04u
#define SCENE3D_ALIVE_BUILD_WORK   0x08u
#define SCENE3D_ALIVE_PILL_PICKUP  0x10u
/* SCENE3D_MODEL_BUILDER_CHUTE's params: 0 is the builder in the air, under
 * his parachute or on the craft he rides; SCENE3D_LANDER + fade is the
 * craft with nobody on it, rising away once it has set him down, `fade`
 * from 0, solid, to SCENE3D_LANDER_FADES - 1, nearly gone
 * (scene3dModelLanderAlpha). A skin gives that craft as builder_lander.glb,
 * or without one its builder_chute.glb is drawn for it; the built-in is the
 * parachute. */
#define SCENE3D_LANDER             1
#define SCENE3D_LANDER_FADES       6
/* A tank model can be built already leaning, for a drawer that places models
 * by position and heading alone: SCENE3D_TANK_LEAN_LEVELS steps of
 * SCENE3D_TANK_LEAN_STEP radians each way of level, in pitch and in roll. */
#define SCENE3D_TANK_LEAN_LEVELS   5
#define SCENE3D_TANK_LEAN_STEP     0.17f

/* Hull, two tracks with guards over them, an engine deck with two exhaust
 * pipes, a turret with a hatch and a fixed barrel pointing the way the tank
 * faces. The tracks are SCENE3D_MATERIAL_TRACK and the barrel
 * SCENE3D_MATERIAL_GUN, which a draw's motion moves (scene3dMatSetAnim). team colours the
 * hull and turret, and the track guards are a paler shade of it so the tank
 * stands out from above. */
bool scene3dModelTank(Scene3dMesh *out, const uint8_t team[4]);

/* A wooden hull with its bow to the north, a gunwale and a stern bench. */
bool scene3dModelBoat(Scene3dMesh *out);

/* The boat with the tank standing on its deck, and the white water it
 * pushes up when it is under way (SCENE3D_MATERIAL_BOW_WAVE). */
bool scene3dModelTankOnBoat(Scene3dMesh *out, const uint8_t team[4]);

/* A small standing figure in a yellow hard hat, its body in the team colour.
 * With parachute it hangs under a canopy, feet still at y = 0. */
bool scene3dModelBuilder(Scene3dMesh *out, const uint8_t team[4],
                         bool parachute);

/* The same in one of the SCENE3D_BUILDER_* poses, facing north. A pose out
 * of range, or any pose under a parachute, is standing. */
bool scene3dModelBuilderPose(Scene3dMesh *out, const uint8_t team[4],
                             bool parachute, int pose);

/* An eight-sided pillbox with a firing slit in each compass face, on a wide
 * footing in the owner's colour and under a cap in it. damage runs 0 to
 * SCENE3D_PILL_DAMAGE_MAX: the wall's eight pieces fall one after another to
 * stumps, so the pieces still standing show the armour left and a dead
 * pillbox is a ring of stumps; the wall scorches and the cap sinks and
 * shrinks. Both the footing and the cap are there at every step, so the
 * owner can be read from straight above. */
bool scene3dModelPill(Scene3dMesh *out, const uint8_t colour[4], int damage);

/* A base: a kerb round the square, four corner posts topped in the owner's
 * colour, a wide flat square in that colour with a square pale middle, which
 * tells it from a round pillbox seen from above, and a flag.
 * Everything a tank drives over is under 0.05 high. */
bool scene3dModelBase(Scene3dMesh *out, const uint8_t colour[4]);

/* Where the top of a base's flagpole is, from the middle of the base on
 * level ground. */
#define SCENE3D_BASE_POLE_X   (-0.41f)
#define SCENE3D_BASE_POLE_Z   (-0.41f)
#define SCENE3D_BASE_POLE_TOP 0.95f

/* How far above the ground at the middle of a base its beam's foot is: just
 * inside the top of the pale middle of the pad. */
#define SCENE3D_BEAM_FOOT 0.03f

/* The beam of light over a base, which shows where the base is over the walls
 * round it. It rises SCENE3D_BEAM_HEIGHT from the origin, and is three
 * upright faces crossed at 60 degrees round the y axis, none of them along x
 * or z. Each face is clear at its two edges and SCENE3D_BEAM_ALPHA times
 * strength (0..1) down its middle, fading to clear at the top. Every vertex
 * is see-through and has no normal, so the beam is drawn unlit in colour's
 * red, green and blue (colour's alpha is not read), casts no shadow and is
 * blended with the smoke. Nothing is built at a strength of 0 or less. */
#define SCENE3D_BEAM_HEIGHT     5.0f
#define SCENE3D_BEAM_HALF_WIDTH 0.16f
#define SCENE3D_BEAM_ALPHA      0.34f
bool scene3dModelBeam(Scene3dMesh *out, const uint8_t colour[4],
                      float strength);

/* How strongly a base's beam is drawn, 0 (not at all) to 1, for a base
 * `distance` squares from what the camera follows and a camera at `slide`
 * (0 chase .. 1 straight down). Full from SCENE3D_BEAM_NEAR_FULL out to
 * SCENE3D_BEAM_FULL_RANGE and none past SCENE3D_BEAM_RANGE; none within
 * SCENE3D_BEAM_NEAR_GONE, so the base the tank is on is not hidden behind
 * its own beam; and, from SCENE3D_BEAM_SLIDE_FULL, less the higher the
 * camera, gone at SCENE3D_BEAM_SLIDE_GONE. Each fade is smoothed at both
 * ends. */
#define SCENE3D_BEAM_NEAR_GONE  1.5f
#define SCENE3D_BEAM_NEAR_FULL  4.0f
#define SCENE3D_BEAM_FULL_RANGE 12.0f
#define SCENE3D_BEAM_RANGE      20.0f
#define SCENE3D_BEAM_SLIDE_FULL 0.30f
#define SCENE3D_BEAM_SLIDE_GONE 0.90f
float scene3dBeamStrength(float distance, float slide);

/* The same for a picture of a whole map, such as a map preview, where a beam
 * stands over every base however far off it is: full up to
 * SCENE3D_BEAM_MAP_SLIDE_FULL and gone by straight down, where a beam is
 * seen end on. */
#define SCENE3D_BEAM_MAP_SLIDE_FULL 0.85f
float scene3dBeamMapStrength(float slide);

/* How many times as wide and as tall as it is built a beam is drawn in such
 * a picture, for a base where a square is `square` of the picture's height
 * across: never smaller than it is built, and no less than
 * SCENE3D_BEAM_MAP_WIDE of the picture's height wide at its foot and
 * SCENE3D_BEAM_MAP_TALL of it tall seen from the side, so a beam over a map
 * seen from far off is still a beam, on a screen of any size. */
#define SCENE3D_BEAM_MAP_WIDE 0.020f
#define SCENE3D_BEAM_MAP_TALL 0.18f
void scene3dBeamMapScale(float square, float *wide, float *tall);

/* The strengths a caller that keeps a table of built beams builds them at:
 * a strength is rounded to the nearest of SCENE3D_BEAM_STEPS even steps, and
 * step 0 is no beam. */
#define SCENE3D_BEAM_STEPS 8
int scene3dBeamStep(float strength);

/* One tree. variant picks the shape (round crown, fir, wide low crown, tall
 * narrow crown) and wraps past SCENE3D_TREE_VARIANTS. A tree is under a
 * wall's height and its crown starts about where a tank's turret roof is, so
 * a forest covers a tank from above and still shows it from behind. */
bool scene3dModelTree(Scene3dMesh *out, unsigned variant);

/* The same tree as it is drawn far off and as it casts its shadow: its
 * crown alone, in ten faces, a little inside the whole tree's. */
bool scene3dModelTreeFar(Scene3dMesh *out, unsigned variant);

/* That crown on a plain trunk of three faces: a tree in a forest's outermost
 * row, which from a low camera would otherwise hang over the ground once
 * the whole tree is no longer drawn. */
bool scene3dModelTreeFarTrunk(Scene3dMesh *out, unsigned variant);

/* The top half of that crown alone, five faces from its widest ring up: a
 * tree in the middle of a forest, where nothing below the ring shows. */
bool scene3dModelTreeTop(Scene3dMesh *out, unsigned variant);

/* The trunk under scene3dModelTreeFarTrunk's crown alone: three faces from
 * the ground that come to a point `top` up, inside the whole tree's trunk,
 * turned as that variant's crown is, swaying and standing in for leaves
 * (SCENE3D_MATERIAL_LEAVES_FAR) as the crown does. The built-in crowns all
 * start SCENE3D_TREE_CROWN_FOOT up and their trunk goes to
 * SCENE3D_TREE_TRUNK_TOP, into the crown, where it ends unseen. */
#define SCENE3D_TREE_CROWN_FOOT 0.33f
#define SCENE3D_TREE_TRUNK_TOP  0.55f
bool scene3dModelTreeTrunk(Scene3dMesh *out, unsigned variant, float top);

bool scene3dModelMine(Scene3dMesh *out);

/* A shell pointing north, centred on the origin, with a bright glow at its
 * tail and a see-through trail of smoke a square long behind it. */
bool scene3dModelShell(Scene3dMesh *out);

/* A burst centred on the origin, a quarter of a square above the ground.
 * stage 0 is the small bright first frame; the fire and its spikes, which
 * glow whatever the light, are biggest at 2 and 3; a ring of light runs out
 * along the ground and bits are thrown up and fall back; by 7 only thinning
 * smoke is left. */
bool scene3dModelExplosion(Scene3dMesh *out, int stage);

/* The fuller explosion drawn at ultra quality, built in place of the one
 * above when an explosion's param is SCENE3D_BLAST_PARAM(form, variant,
 * stage): a white-hot flash far brighter than white, a fireball of soft
 * overlapping lobes that cools from white through yellow and orange to dark
 * red and turns into a column of dark smoke rising above it, dust rolling
 * out low, and a ring running out along the ground a quarter of a square
 * under the origin. Every lobe and wisp is a soft lobe (Soft lobes, below):
 * the fire's ring of lobes is laid out in a picture that turns to face the
 * eye round the origin, and what climbs, the fire's rise, the column of
 * smoke and the dust, is lifted straight up the world. variant (0 ..
 * SCENE3D_BLAST_VARIANTS - 1) lays the lobes out another way; form is
 * SCENE3D_BLAST_SHELL, or SCENE3D_BLAST_BIG for a tank blowing up: more
 * lobes, a flash that lasts longer and a taller, blacker column. Every
 * triangle is see-through. The entity builder places these params only
 * where the explosion is the built-in one (scene3dEntitiesSetSkinBurstsIn):
 * a skin's explosion is placed by its stage as at any other quality. */
#define SCENE3D_BLAST_SHELL    0
#define SCENE3D_BLAST_BIG      1
#define SCENE3D_BLAST_FORMS    2
#define SCENE3D_BLAST_VARIANTS 3
#define SCENE3D_BLAST_PARAM(form, variant, stage)                    \
  (SCENE3D_EXPLOSION_STAGES +                                        \
   ((form) * SCENE3D_BLAST_VARIANTS + (variant)) *                   \
       SCENE3D_EXPLOSION_STAGES +                                    \
   (stage))
#define SCENE3D_BLAST_PARAMS \
  (SCENE3D_EXPLOSION_STAGES * (1 + SCENE3D_BLAST_FORMS * SCENE3D_BLAST_VARIANTS))
bool scene3dModelBlast(Scene3dMesh *out, int form, int variant, int stage);

/* What an explosion at ultra quality throws, beside the blast above and
 * built as SCENE3D_MODEL_DEBRIS with the param SCENE3D_THROWN_PARAM(form,
 * stage), stage being the explosion's: sparks that fly out on arcs and
 * cool from white to red as they fall, glowing where they land, and chunks
 * in `colour` (what was hit) thrown up and coming down. Its origin is the
 * explosion's, a quarter of a square over the ground, where everything that
 * comes down stops. SCENE3D_THROWN_SOFT is earth: more clods, few sparks;
 * SCENE3D_THROWN_HARD brick or concrete: chips and a spray of sparks;
 * SCENE3D_THROWN_BIG a tank: everything, further, with embers rising. Every
 * triangle is see-through. */
#define SCENE3D_THROWN_SOFT  0
#define SCENE3D_THROWN_HARD  1
#define SCENE3D_THROWN_BIG   2
#define SCENE3D_THROWN_FORMS 3
#define SCENE3D_THROWN_PARAM(form, stage) \
  (SCENE3D_DEBRIS_STAGES + (form) * SCENE3D_EXPLOSION_STAGES + (stage))
#define SCENE3D_THROWN_PARAMS \
  (SCENE3D_DEBRIS_STAGES + SCENE3D_THROWN_FORMS * SCENE3D_EXPLOSION_STAGES)
bool scene3dModelThrown(Scene3dMesh *out, const uint8_t colour[4], int form,
                        int stage);

/* The fuller versions of the shell, the muzzle flash, the splash, the flame
 * and the sparks drawn at ultra quality, each built by its kind with these
 * params:
 *   shell         SCENE3D_SHELL_HOT: glowing hot, a bright tracer behind it
 *                 and a thinner trail of smoke. A skin's shell.glb is drawn
 *                 for it as for 0.
 *   muzzle flash  SCENE3D_FLASH_FULL + stage: a long hard-edged tongue of
 *                 white-yellow fire straight ahead far brighter than white,
 *                 in an orange sheath, a ragged orange burst round the
 *                 muzzle, a jet out of each side of the muzzle brake and a
 *                 white heart.
 *   splash        SCENE3D_SPLASH_FULL + stage, and SCENE3D_SPLASH_BIG +
 *                 stage for a tank going down: a column of soft spray, a
 *                 crown of water and drops thrown out on arcs.
 *   flame         SCENE3D_FLAME_FULL + stage: three tongues one inside
 *                 another, soft at their tips, over a glow.
 *   sparks        SCENE3D_EMBERS + phase (0 .. SCENE3D_EMBER_PHASES - 1):
 *                 embers rising from a fire on y = 0 and fading as they
 *                 climb, shown in turn. */
#define SCENE3D_SHELL_HOT    1
#define SCENE3D_FLASH_FULL   SCENE3D_MUZZLE_FLASH_STAGES
#define SCENE3D_SPLASH_FULL  SCENE3D_EXPLOSION_STAGES
#define SCENE3D_SPLASH_BIG   (2 * SCENE3D_EXPLOSION_STAGES)
#define SCENE3D_FLAME_FULL   SCENE3D_FLAME_STAGES
#define SCENE3D_EMBERS       SCENE3D_SPARK_STAGES
#define SCENE3D_EMBER_PHASES 6

/* At ultra quality a puff of smoke is built soft, as the lobes below, with
 * the param SCENE3D_PUFF_SOFT + stage. */
#define SCENE3D_PUFF_SOFT    SCENE3D_PUFF_STAGES
/* And dust thrown up by tracks at ultra quality, SCENE3D_PUFF_DUST + stage:
 * three soft lobes side by side, low and wide, which stay thick for longer
 * and spread as they thin. */
#define SCENE3D_PUFF_DUST    (2 * SCENE3D_PUFF_STAGES)

/* What a blast leaves burning at ultra quality, which the entity builder
 * places and ages itself after the game's explosion has gone:
 *   puff         SCENE3D_PUFF_FIRE + stage (0 .. SCENE3D_FIRE_STAGES - 1),
 *                in the colour of the smoke it turns into: a billow of fire
 *                about a radius of 1 round the origin, five soft lobes that
 *                cool with the stage from white-yellow through orange to deep
 *                red, the outer ones first, each turning to smoke round a
 *                last ember, all smoke at the last stage.
 *                SCENE3D_PUFF_BILLOW + stage (0 .. SCENE3D_BILLOW_STAGES - 1)
 *                in any colour: a billow of smoke the same size, four soft
 *                lobes that thin, spread and pale with the stage. The last
 *                stage of a billow of fire is as thick as the billow of smoke
 *                at SCENE3D_BILLOW_AFTER_FIRE, which takes over from it.
 *                SCENE3D_PUFF_FIRE_THIN + stage: the billow of fire at that
 *                stage see-through, every lobe SCENE3D_FIRE_THIN_ALPHA times
 *                as thick, which is drawn near the player's own tank.
 *   explosion   SCENE3D_BLAST_HEART + stage (0 .. 7): the glowing heart of a
 *                blast still burning, about a radius of 1, cooling and
 *                thinning with the stage. Its params run on from the blast's,
 *                a whole number of SCENE3D_EXPLOSION_STAGES on, so that its
 *                stage is its param's as an explosion's is.
 *   debris       SCENE3D_STREAMERS + stage (0 .. SCENE3D_STREAMER_STAGES - 1,
 *                SCENE3D_STREAMER_STEP seconds a stage): eleven bright
 *                streamers flung out of a big blast on arcs, each burning out
 *                in its own time and leaving a thin line of smoke, nothing
 *                under SCENE3D_STREAMER_GROUND.
 *   muzzle flash SCENE3D_FLASH_GROUND + stage (0 ..
 *                SCENE3D_FLASH_GROUND_STAGES - 1): the flash a gun throws on
 *                the ground under it, standing on y = 0, and dust kicked up.
 *                Its params start one on from a whole number of
 *                SCENE3D_MUZZLE_FLASH_STAGES, so that the light of each
 *                stage is that of a muzzle flash's second and third. */
#define SCENE3D_PUFF_FIRE            (3 * SCENE3D_PUFF_STAGES)
#define SCENE3D_FIRE_STAGES          10
#define SCENE3D_PUFF_BILLOW          (SCENE3D_PUFF_FIRE + SCENE3D_FIRE_STAGES)
#define SCENE3D_BILLOW_STAGES        10
#define SCENE3D_BILLOW_AFTER_FIRE    2
#define SCENE3D_PUFF_FIRE_THIN       (SCENE3D_PUFF_BILLOW + SCENE3D_BILLOW_STAGES)
#define SCENE3D_FIRE_THIN_ALPHA      0.15f
#define SCENE3D_BLAST_HEART          SCENE3D_BLAST_PARAMS
#define SCENE3D_STREAMERS            (SCENE3D_LEAVES + SCENE3D_LEAF_PHASES)
#define SCENE3D_STREAMER_STAGES      20
#define SCENE3D_STREAMER_STEP        0.12f
#define SCENE3D_STREAMER_GROUND      (-0.25f)
#define SCENE3D_FLASH_GROUND         (SCENE3D_FLASH_FULL + SCENE3D_MUZZLE_FLASH_STAGES + 1)
#define SCENE3D_FLASH_GROUND_STAGES  2

/* At ultra quality a tree that falls is one of the ground builder's own
 * trees (scene3dGroundFelledModel in scene3d_ground.h): SCENE3D_MODEL_TREE
 * with the param SCENE3D_TREE_FELLED + which, which is 0 ..
 * SCENE3D_FELLED_COUNT - 1. A skin's trees stand in for it as for any
 * variant. */
#define SCENE3D_TREE_FELLED  64

/* Leaves in the air at ultra quality: a dozen small leaves in `colour`
 * scattered round the origin, each tipped its own way, built as
 * SCENE3D_MODEL_DEBRIS with the param SCENE3D_LEAVES + phase (0 ..
 * SCENE3D_LEAF_PHASES - 1), each phase with every leaf turned on a little
 * further, so that shown in turn they flutter. */
#define SCENE3D_LEAVES       SCENE3D_THROWN_PARAMS
#define SCENE3D_LEAF_PHASES  4

/* A builder's parachute coming down round him as he lands: its canopy,
 * built as SCENE3D_MODEL_DEBRIS with the param SCENE3D_CANOPY + stage (0 ..
 * SCENE3D_CANOPY_STAGES - 1), from the dome it is in the air (stage 0, as
 * the builder under his parachute has it) to a sheet of cloth lying in
 * folds on the ground behind him (the last), its skirt round y = 0 and
 * falling towards +z, which is behind a builder facing north. Its gores are
 * the palette's FxChuteCloth and FxChuteStripe. Its params run on from the
 * streamers'. */
#define SCENE3D_CANOPY        (SCENE3D_STREAMERS + SCENE3D_STREAMER_STAGES)
#define SCENE3D_CANOPY_STAGES 6

/* A piece knocked off the top of a pillbox's wall as its armour goes down:
 * a broken block of it in `colour`, SCENE3D_MODEL_DEBRIS with the param
 * SCENE3D_PILL_CHUNK, its foot on y = 0 and its outer face, the wall's
 * outside, facing north (-z). SCENE3D_PILL_CHUNK_HEIGHT tall at a scale of
 * 1. */
#define SCENE3D_PILL_CHUNK        (SCENE3D_CANOPY + SCENE3D_CANOPY_STAGES)
#define SCENE3D_PILL_CHUNK_HEIGHT 0.16f

/* Soft lobes. Every lobe of smoke, dust, spray and fire in the fuller
 * effects of ultra quality (the blast, the muzzle flash, the splash, the
 * flame's glow, the hot shell's glow and the soft puff) is a shape of its
 * own material, which the drawer turns to face the eye round its own middle
 * and the fragment shader shades as a ball: a round body with a billowing
 * edge that churns slowly, smoke lit from the sun's side and darker
 * underneath, fire glowing from inside, and the whole faded out where it
 * meets anything solid so that no hard line shows there. Its vertices hold:
 *   pos     the lobe's middle in the shape's own picture plane, as
 *           SCENE3D_MATERIAL_FACING has it: x across, y up the picture, z
 *           towards the eye, turned round the draw's origin
 *   uv      uv[0] SCENE3D_UV_NONE; uv[1] how far the middle is lifted
 *           straight up in the world on top of that, so a column of smoke
 *           climbs upward seen from any side and from above
 *   normal  x and y the corner across and up the lobe in its radii, z the
 *           radius
 *   tag     SCENE3D_MATERIAL_SOFT and, carried, a number 0..1 that keeps
 *           its billows unlike its neighbours', plus SCENE3D_SOFT_GLOW
 *           where it glows
 *   alpha   the same at every corner: how thick the lobe is at its middle
 * Every vertex of a lobe says the same but its corner. The drawer's batch
 * places a lobe where it is drawn and names it SCENE3D_MATERIAL_SOFT_PLACED,
 * which the vertex shader then leaves where it is. */
#define SCENE3D_MATERIAL_SOFT        20.0f
#define SCENE3D_MATERIAL_SOFT_PLACED 21.0f
#define SCENE3D_SOFT_GLOW            4.0f

/* A small see-through cloud centred on the origin in `colour`, which grows
 * and thins with its stage: smoke, dust, spray. */
bool scene3dModelPuff(Scene3dMesh *out, const uint8_t colour[4], int stage);

/* The flash at a gun's muzzle: at the origin, pointing north, glowing. It
 * shrinks and fades with its stage. */
bool scene3dModelMuzzleFlash(Scene3dMesh *out, int stage);

/* A shell landing in water: a column of spray, drops and a patch of white
 * water spreading round them, with y = 0 at the surface. Stages as an
 * explosion's. */
bool scene3dModelSplash(Scene3dMesh *out, int stage);

/* A tongue of fire, the bits a wall or a tree throws up when it is hit,
 * rings on water and a burnt-out tank: see Scene3dModelKind. */
bool scene3dModelFlame(Scene3dMesh *out, int stage);
bool scene3dModelDebris(Scene3dMesh *out, const uint8_t colour[4], int stage);

/* A parachute's canopy coming down, SCENE3D_CANOPY's stage 0 .. 
 * SCENE3D_CANOPY_STAGES - 1. */
bool scene3dModelCanopy(Scene3dMesh *out, int stage);

/* The SCENE3D_PILL_CHUNK piece. */
bool scene3dModelPillChunk(Scene3dMesh *out, const uint8_t colour[4]);

/* How high piece `piece` (0..7) of a pillbox's wall stands when the pillbox
 * is `hurt`, 0 whole to 1 dead, as the built-in pillboxes draw it: the
 * pieces go one at a time, each down to a stump. Piece i lies between the
 * corners at 22.5 + 45 i and 67.5 + 45 i degrees round from +x towards +z,
 * SCENE3D_PILL_WALL_RADIUS out. */
float scene3dModelPillWallTop(int piece, float hurt);
#define SCENE3D_PILL_WALL_RADIUS 0.37f
bool scene3dModelRipple(Scene3dMesh *out, int param);
bool scene3dModelWreck(Scene3dMesh *out);

/* A wreck broken in two: the hull left where the tank blew up, and the top
 * half thrown off with the fireball, centred on the origin so that it turns
 * about its own middle. The built-in wrecks are built from their parts, the
 * hull and running gear one half and the turret and its gun the other,
 * each closed where it was on the other; a skin's wreck file is cut across
 * (scene3dModelWreckSplit). */
#define SCENE3D_WRECK_HULL 1
#define SCENE3D_WRECK_TOP  2
/* How far up from the wreck's origin the middle of its top half stands
 * before it is thrown, near enough for every wreck. */
#define SCENE3D_WRECK_TOP_LIFT 0.27f
/* Half the built-in top half's height: how high its middle lies over the
 * ground it has come down on. */
#define SCENE3D_WRECK_TOP_REST 0.05f
/* The share of a wreck file's height, from its lowest point, that it is
 * cut across at: what is above goes with the fireball. */
#define SCENE3D_WRECK_CUT_SHARE 0.5f
/* `part` of the wreck: 0 whole, or SCENE3D_WRECK_HULL or SCENE3D_WRECK_TOP. */
bool scene3dModelWreckPart(Scene3dMesh *out, int part);
/* Turns a whole wreck, the vertices from firstVert and triangles from
 * firstIndex of out, into `part` of it: each triangle goes to the top half
 * where its middle is above SCENE3D_WRECK_CUT_SHARE of the way up the
 * wreck and to the hull otherwise, and the top half is centred on the
 * origin. The holes the cut leaves, under the top half and over the hull,
 * are closed in SCENE3D_WRECK_CUT_RGBA, the inside of a burnt-out tank;
 * any the file had already are left as they were. Part 0 leaves it whole.
 * False where the part has nothing in it. */
#define SCENE3D_WRECK_CUT_RGBA { 30, 27, 26, 255 }
bool scene3dModelWreckSplit(Scene3dMesh *out, uint32_t firstVert,
                            uint32_t firstIndex, int part);

/* Boarding round a wall or a pillbox while it is being built: a course of
 * boards, or the top (boarded for a wall, open for a pillbox), as
 * SCENE3D_MODEL_SCAFFOLD's param says. */
bool scene3dModelScaffold(Scene3dMesh *out, int param);

/* A few short sparks flying out and up from the origin, glowing, which fly
 * further and fade with their stage. */
bool scene3dModelSparks(Scene3dMesh *out, int stage);

/* A tank's aerial: a thin whip standing on the back of the hull, with a
 * pennant in the team colour near its top so that the tank can be found over
 * a wall. It is drawn as SCENE3D_AERIAL_PIECES pieces stacked one on another,
 * each turned a little further than the one under it, so that it bends along
 * its length (scene3dEntityAerialIn in scene3d_entities.h places them).
 *
 * Where it stands on the hull, from the tank's middle on the ground: to the
 * left of the engine deck and on its top. Its tip is SCENE3D_AERIAL_TOP over
 * the ground for another player's tank, which shows the pennant over a wall
 * (SCENE3D_WALL_HEIGHT), and SCENE3D_AERIAL_TOP_OWN for the player's own,
 * which is kept low so that it does not stand in the chase camera's way. */
#define SCENE3D_AERIAL_X         (-0.13f)
#define SCENE3D_AERIAL_Z         0.29f
#define SCENE3D_AERIAL_FOOT      0.295f
#define SCENE3D_AERIAL_TOP       1.25f
#define SCENE3D_AERIAL_TOP_OWN   0.80f
#define SCENE3D_AERIAL_PIECES    3
/* The pennant: a strip of cloth that streams back from the whip, its top
 * SCENE3D_AERIAL_PENNANT_DROP under the tip, SCENE3D_AERIAL_PENNANT_LONG
 * long and SCENE3D_AERIAL_PENNANT_TALL tall where it meets the whip, coming
 * to a point at its end. */
#define SCENE3D_AERIAL_PENNANT_DROP 0.02f
#define SCENE3D_AERIAL_PENNANT_LONG 0.26f
#define SCENE3D_AERIAL_PENNANT_TALL 0.13f
/* param is a piece, 0 (the foot, with its mount) up to
 * SCENE3D_AERIAL_PIECES - 1 (the tip, with the pennant), plus
 * SCENE3D_AERIAL_PIECES for the player's own shorter aerial. Each piece
 * stands on the origin and is scene3dModelAerialPieceLength tall; only the
 * top one reads team. With SCENE3D_MODEL_FULL added (the miniature look) it is
 * a thinner whip with a small ball at its tip and a smaller pennant, in the
 * same colour and waved the same way, its pieces as long. */
#define SCENE3D_AERIAL_PARAMS    (2 * SCENE3D_AERIAL_PIECES)
/* A tank that flies its player's picture (a country's flag, or a bot's chip)
 * has the flag in place of the pennant: its top piece is built with
 * SCENE3D_AERIAL_BARE added to its param, without the pennant, and the flag
 * is a model of its own, SCENE3D_AERIAL_FLAG, which the drawer draws with
 * the player's picture as its texture (scene3dEntityAerialFlag in
 * scene3d_entities.h places it). The flag is a rectangle of cloth in the
 * pictures' shape, SCENE3D_TANK_PICTURE_W by _H, the edge it hangs from on
 * z = 0 and its top edge on y = 0, to be hung SCENE3D_AERIAL_PENNANT_DROP
 * under the tip, streaming back (south) in strips that the drawer waves as
 * cloth; SCENE3D_AERIAL_FLAG_LONG long, or SCENE3D_AERIAL_FLAG_FULL_LONG with
 * SCENE3D_MODEL_FULL added, whose top is a little lower, under the tip's
 * ball as the miniature pennant's is. Its vertices are white
 * and carry the picture's coordinates: u from 0 where it meets the whip to 1
 * at its end, v from 0 at its top to 1 at its foot, each kept half a pixel in
 * from the picture's edge. Seen from the tank's left the picture reads the
 * right way round, as a flag does from the side its staff is on the left. */
#define SCENE3D_AERIAL_BARE      8
#define SCENE3D_AERIAL_FLAG      16
/* The flag is hung turned SCENE3D_AERIAL_FLAG_TURN radians off straight
 * back, its end out to the tank's left, so that a camera behind the tank
 * sees its face and not its edge. */
#define SCENE3D_AERIAL_FLAG_TURN      0.6f
#define SCENE3D_AERIAL_FLAG_LONG      0.17f /* as tall as the pennant at the whip */
#define SCENE3D_AERIAL_FLAG_FULL_LONG 0.092f /* 1.5 times as tall as the miniature pennant */
/* The picture a flag is made for: 4 by 3, as the country flags are, and a
 * size that halves evenly down to 4 by 3 pixels, so that it is drawn steady
 * from far off (scene3dGpuTextureCreateModel). */
#define SCENE3D_TANK_PICTURE_W   128
#define SCENE3D_TANK_PICTURE_H   96
bool scene3dModelAerial(Scene3dMesh *out, const uint8_t team[4], int param);
float scene3dModelAerialPieceLength(bool own);

/* A picture for a tank's flag, SCENE3D_TANK_PICTURE_W by _H pixels of R, G,
 * B, A into out: src (srcW by srcH pixels of R, G, B, A, srcPitch bytes a
 * row, top row first) made as big as fits and laid in the middle over
 * backing, with what it leaves uncovered backing and every pixel solid. A
 * country's flag, which is the picture's shape, covers it all; a bot's chip,
 * which is square, leaves backing either side. Smooth: each pixel of out is
 * read from src between its four nearest pixels. False, out untouched, for
 * no src or a size under 1. */
bool scene3dTankPictureCompose(const uint8_t *src, int srcW, int srcH,
                               int srcPitch, const uint8_t backing[3],
                               uint8_t *out);

/* The points of a tank, a boat and a base that the view puts things at: the
 * built-in models' (scene3dFixedPointsBuiltIn), or a skin's where its
 * [Scene3d] section says where they are on its own models (scene3d_look.h).
 * Each is in squares, in the model's own space as it stands on the ground at
 * its middle facing north: x to the east (its right), y up and z to the south
 * (behind it). They move only what is drawn, never where the game has a thing
 * or what it hits. */
typedef struct Scene3dFixedPoints {
  float muzzleHeight; /* the barrel's centre line: the muzzle flash, and how
                         high over the ground a shell in flight is drawn */
  float muzzleAhead;  /* how far ahead of the middle the muzzle is */
  float aerialX;     /* the aerial's foot */
  float aerialZ;
  float aerialFoot;
  float exhaustX;     /* each exhaust pipe, this far either side */
  float exhaustZ;
  float exhaustHeight;
  float smokeZ;       /* where a damaged tank's smoke rises from */
  float smokeHeight;
  float boatDeck;     /* how far over a boat's waterline a tank on it stands */
  float beamFoot;     /* how far over the middle of a base its beam starts */
  float flagScale;    /* how big a tank's flag is drawn, times the look's own
                         (SCENE3D_AERIAL_FLAG): 1 built in; 0 or less is 1 */
  bool  aerial;       /* the tank has an aerial */
  bool  exhaust;      /* the tank puffs exhaust */
  /* The point the tank's barrel turns about as it is raised: the back end
     of its gun parts, on their middle line (scene3dMeshGunPivot). gunTurns
     is false for a tank with no gun part, whose barrel is never raised. */
  bool  gunTurns;
  float gunPivotHeight;
  float gunPivotAhead;
  /* How high the middle of a wreck's top half lies over the ground once
     it has come down there: half its height (scene3dSkinTopRest). 0 or
     less is SCENE3D_WRECK_TOP_REST. */
  float topRest;
} Scene3dFixedPoints;

/* The built-in models' points: SCENE3D_TANK_MUZZLE_HEIGHT, the aerial's
 * SCENE3D_AERIAL_X, _Z and _FOOT, SCENE3D_BOAT_DECK_HEIGHT, SCENE3D_BEAM_FOOT
 * and the rest. Written field by field, so a struct that was zeroed first
 * keeps its padding zero. */
#define SCENE3D_MUZZLE_AHEAD    0.50f /* the muzzle, ahead of the middle */
#define SCENE3D_EXHAUST_X      0.11f /* the two pipes at the back of the */
#define SCENE3D_EXHAUST_Z       0.42f /* engine deck */
#define SCENE3D_EXHAUST_HEIGHT  0.34f
#define SCENE3D_HURT_SMOKE_Z    0.32f /* the engine deck behind the turret */
#define SCENE3D_HURT_SMOKE_HEIGHT 0.34f
#define SCENE3D_GUN_PIVOT_AHEAD 0.215f /* the built-in barrel's back end, at
                                          the mantlet's face */
void scene3dFixedPointsBuiltIn(Scene3dFixedPoints *out);

/* Where a model's gun parts (SCENE3D_MATERIAL_GUN) turn about as the barrel
 * is raised: the back end of those parts, which is the furthest of them
 * towards +z (behind the model's middle), at the middle of their height. In
 * the model's own space: up, and ahead of the middle (-z), as
 * Scene3dFixedPoints has them. False, the two left alone, for a mesh with no
 * gun part. */
bool scene3dMeshGunPivot(const Scene3dMesh *mesh, float *height, float *ahead);

/* Whether a model has a turret (SCENE3D_TURRET_MARK): parts that turn, with
 * its gun parts, apart from its hull to where the tank aims. If so, the point
 * they turn about, x and z in the model's own space, in pivot[0] and
 * pivot[1] where pivot is not NULL: the first turret vertex's. */
bool scene3dMeshTurret(const Scene3dMesh *mesh, float pivot[2]);

/* Takes the turret mark off every vertex from firstVert on, which keeps its
 * material: for a model other than a tank. */
void scene3dMeshTurretOff(Scene3dMesh *mesh, uint32_t firstVert);

/* A small dark bird flying north: a body and two wings, about a quarter of a
 * square from wing tip to wing tip. param is the wing beat (0 ..
 * SCENE3D_BIRD_FLAPS - 1) plus SCENE3D_BIRD_FLAPS times how far it has
 * faded (0, solid, .. SCENE3D_BIRD_FADES - 1). SCENE3D_BIRD_REST is the
 * bird as Scene3dExport writes it for a skin: solid, its wings level, and
 * every vertex of the wings named SCENE3D_MATERIAL_WING in its tag, carrying
 * SCENE3D_MATERIAL_PLAIN. Raised by scene3dModelBirdRaise(flap) about their
 * roots as a skin's bird is (scene3dSkinPoseBird), the rest bird's wings are
 * the built-in's at that beat. From SCENE3D_BIRD_GULL and
 * SCENE3D_BIRD_DUCK, the same beats and fades of a gull, half as big again
 * with longer, narrower wings, pale with grey wings, and of a duck, plump,
 * plain brown with a head a shade darker; SCENE3D_BIRD_SITTING is the duck
 * on the water, y = 0 its waterline, wings folded along its back.
 * SCENE3D_BIRD_GULL_REST and SCENE3D_BIRD_DUCK_REST are the gull and the
 * flying duck as SCENE3D_BIRD_REST is the forest's bird. Any other param is
 * 0. */
bool scene3dModelBird(Scene3dMesh *out, int param);

/* How far the bird's wings are raised at beat `flap`, in radians: up is
 * more than 0. A flap out of range is 0's. */
float scene3dModelBirdRaise(int flap);

/* The alpha of a bird `fade` steps faded: 255 at 0, and less at each step to
 * SCENE3D_BIRD_FADES - 1. A fade out of range is the nearest there is. */
int scene3dModelBirdAlpha(int fade);

/* The alpha of a builder's craft `fade` steps faded as it rises away
 * (SCENE3D_LANDER): 255 at 0, and less at each step to
 * SCENE3D_LANDER_FADES - 1. A fade out of range is the nearest there is. */
int scene3dModelLanderAlpha(int fade);

/* Every vertex of `out` from `first` on drawn see-through, its alpha times
 * alpha / 255. 255 changes nothing. */
void scene3dModelFadeFrom(Scene3dMesh *out, uint32_t first, int alpha);

/* The fuller tank, tank on a boat and wreck of the miniature look
 * (SCENE3D_STYLE_MINIATURE) where no skin gives them, and the other fuller
 * models below. The tank is the same vehicle in the same box, with the same
 * fixed points (scene3dFixedPointsBuiltIn), as scene3dModelTank: a low hull of
 * bevelled plates with a sloped glacis, guards over the tracks with boxes and
 * tools on them, an engine deck with raised grilles, silencers and fuel drums
 * at the back; a cast turret with a mantlet, a round barrel with a fume
 * extractor and a muzzle brake, a domed cupola, a roof gun and smoke
 * dischargers; six road wheels a side, an idler, a toothed sprocket and return
 * rollers inside a track of treads that runs round them as the built-in's does.
 * Hull and turret wear a camouflage of darker and paler patches of the team
 * colour. The wreck is that tank burnt out, a track thrown and the turret blown
 * off askew.
 *
 * They are built by kind with SCENE3D_MODEL_FULL added to the param the
 * plain model takes (a tank's lean, a pillbox's damage, a builder's pose,
 * the shell's SCENE3D_SHELL_HOT, or 0): scene3dModelFullParam gives the
 * param to build in a look, and scene3dModelPlainParam takes it back
 * off, for a skin's model, which is the same in every look. The plain
 * models stay what a skin's models are measured against
 * (scene3dGltfSizeCheck). SCENE3D_MODEL_FULL_ONE_SHADE added as well builds
 * the hull and turret in their shades with no camouflage, which a skin's
 * file can hold (each triangle of a part in one shade of the team colour):
 * Scene3dExport --full writes them so. */
#define SCENE3D_MODEL_FULL 64
#define SCENE3D_MODEL_FULL_ONE_SHADE 128
bool scene3dModelTankFull(Scene3dMesh *out, const uint8_t team[4]);
bool scene3dModelTankOnBoatFull(Scene3dMesh *out, const uint8_t team[4]);
bool scene3dModelWreckFull(Scene3dMesh *out);
/* The fuller wreck's `part`, as scene3dModelWreckPart. */
bool scene3dModelWreckFullPart(Scene3dMesh *out, int part);

/* The fuller pillbox, base, boat, mine, shell and builder of the miniature
 * look where no skin gives them, each in the box and with the fixed
 * points of its plain model, built by kind with SCENE3D_MODEL_FULL added to
 * its param as the tank is. Every one is weathered by vertex colour:
 * concrete stained, streaked and chipped, steel worn, dust low down; with
 * SCENE3D_MODEL_FULL_ONE_SHADE the parts in the owner's or team colour are
 * left in one shade each, as a skin's file holds them.
 *   pillbox  a low concrete casemate with a thick roof slab, battered walls,
 *            steel-framed embrasures with guns in the four compass faces, a
 *            steel cupola in the owner's colour, an apron whose edge and a
 *            curb round the roof are in it, and sandbags. damage breaks it up
 *            piece by piece in the plain pillbox's order: cracks, wall
 *            sections down to stumps with bent bars, roof slabs fallen in,
 *            the cupola tipped and then gone, rubble and scorch, to a low
 *            ruin. The apron's edge lasts to the end.
 *   base     a concrete pad with a kerb and joints, a square and markings in
 *            the owner's colour, bollards, a fuel tank stood on end, a pump
 *            and hose, ammunition boxes and jerrycans, and the flagpole and
 *            its waving flag at SCENE3D_BASE_POLE_*. The props stand in the
 *            corners, clear of the fuller tank turning on the spot in the
 *            middle of the pad.
 *   boat     a steel landing craft with a bow ramp, an open well deck with
 *            tread strips at SCENE3D_BOAT_DECK_HEIGHT, frames, bollards and a
 *            rubbing strake. The fuller tank on a boat rides it.
 *   mine     a ribbed anti-tank mine half buried in turned earth, over the
 *            plain mine's cross.
 *   shell    a round with a driving band and an ogive nose, and the plain or
 *            hot shell's glow, tracer and smoke behind it.
 *   builder  an engineer in a helmet in the team colour, a vest, a pack and
 *            boots, his limbs jointed at elbow and knee, in every pose; under
 *            a gored canopy whose cords run to his shoulders. */
bool scene3dModelPillFull(Scene3dMesh *out, const uint8_t colour[4],
                          int damage, bool oneShade);
bool scene3dModelBaseFull(Scene3dMesh *out, const uint8_t colour[4],
                          bool oneShade);
bool scene3dModelBoatFull(Scene3dMesh *out);
bool scene3dModelMineFull(Scene3dMesh *out);
bool scene3dModelShellFull(Scene3dMesh *out, bool hot);
bool scene3dModelBuilderFull(Scene3dMesh *out, const uint8_t team[4],
                             bool parachute, int pose, bool oneShade);
/* Whether a kind has a fuller model in the miniature look. */
bool scene3dModelHasFull(Scene3dModelKind kind);
int scene3dModelFullParam(Scene3dModelKind kind, int param, bool miniature);
int scene3dModelPlainParam(Scene3dModelKind kind, int param);

/* The tank turned nose up by `pitch` radians and right side down by `roll`,
 * about the middle of the ground under it. */
bool scene3dModelTankLeaning(Scene3dMesh *out, const uint8_t team[4],
                             float pitch, float roll);
/* The param that builds SCENE3D_MODEL_TANK leaning nearest to this, 0 for
 * level, and the lean a param stands for. */
int scene3dModelTankLeanParam(float pitch, float roll);
void scene3dModelTankLeanOfParam(int param, float *pitch, float *roll);
/* The turn that leans a model facing north: nose up by pitch, right side
 * down by roll. Column-major. */
void scene3dModelLeanMatrix(float out[16], float pitch, float roll);

/* Any of the above by kind, for a drawer that keeps a table of built
 * models. param is the kind's argument where it has one; colour is the team
 * or owner colour where it takes one, and NULL is mid grey. */
bool scene3dModelBuild(Scene3dMesh *out, Scene3dModelKind kind, int param,
                       const uint8_t colour[4]);

#ifdef __cplusplus
}
#endif

#endif /* SCENE3D_MODELS_H */
